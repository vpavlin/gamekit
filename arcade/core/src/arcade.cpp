#include "arcade.h"
#include "claim.h"
#include "score.h"
#include <curl/curl.h>
#include <sodium.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>

using nlohmann::json;

namespace arcade {

namespace {
int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
size_t collect(char* p, size_t s, size_t n, void* ud) {
    auto* out = static_cast<std::string*>(ud);
    if (out->size() + s * n > (4u << 20)) return 0;   // a directory is far smaller than 4 MiB
    out->append(p, s * n);
    return s * n;
}
bool fetch(const std::string& url, std::string& out, std::string& why) {
    CURL* c = curl_easy_init();
    if (!c) { why = "curl"; return false; }
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, collect);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &out);
    curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, 20000L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    const CURLcode rc = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(c);
    if (rc != CURLE_OK) { why = curl_easy_strerror(rc); return false; }
    if (code != 200) { why = "HTTP " + std::to_string(code); return false; }
    return true;
}
}

std::string verifyIndex(const json& doc, const std::string& keyHex) {
    if (!doc.is_object() || !doc.contains("index") || !doc["index"].is_object() || !doc.contains("sig") || !doc["sig"].is_string())
        return "not a signed directory";
    if (doc.value("key", std::string()) != keyHex) return "signed by another key";
    std::vector<unsigned char> key, sig;
    if (!gk::fromHex(keyHex, key) || key.size() != 32 || !gk::fromHex(doc["sig"].get<std::string>(), sig) || sig.size() != 64) return "bad key or signature";
    const json& idx = doc["index"];
    if (idx.value("t", std::string()) != "gamekit-arcade-index" || idx.value("v", 0) != 1 || !idx.contains("games") || !idx["games"].is_array())
        return "not a gamekit-arcade-index v1";
    const std::string body = "gamekit-arcade/v1\n" + idx.dump();
    if (crypto_sign_verify_detached(sig.data(), (const unsigned char*)body.data(), body.size(), key.data()) != 0) return "signature verification failed";
    return "";
}

Arcade::Arcade(Config cfg) : cfg_(std::move(cfg)) {
    worker_ = std::thread([this] { run(); });
}

Arcade::~Arcade() {
    stop_ = true;
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
    std::lock_guard<std::mutex> l(m_);
    boards_.clear();
    boardKeys_.clear();
}

std::string Arcade::dir() const {
    return cfg_.dataDir ? cfg_.dataDir() : std::string();
}

// Takes a verified directory if it's newer than the one in use; keeps it on disk.
bool Arcade::adopt(const json& doc, const std::string& source, bool persist) {
    const std::string why = verifyIndex(doc, cfg_.indexKeyHex);
    if (!why.empty()) return false;
    {
        std::lock_guard<std::mutex> l(m_);
        if (!index_.is_null() && doc["index"].value("seq", (int64_t)0) <= index_.value("seq", (int64_t)0)) return false;
        index_ = doc["index"];
        source_ = source;
    }
    const std::string d = dir();
    if (persist && !d.empty()) {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::create_directories(d, ec);
        const fs::path tmp = fs::path(d) / "index.json.tmp";
        { std::ofstream o(tmp); o << doc.dump(); }
        fs::rename(tmp, fs::path(d) / "index.json", ec);
    }
    return true;
}

// A board for every listed game not yet followed. Scores are checked by the game's WASM
// verifier for the rules they name (only the rules the directory lists count).
void Arcade::startBoards() {
    std::lock_guard<std::mutex> l(m_);
    const std::string d = dir();
    if (!store_) store_ = std::make_unique<gk::VerifierStore>(d.empty() ? std::string() : (std::filesystem::path(d) / "verifiers").string());
    gk::BeaconLookup lookup = cfg_.lookup ? cfg_.lookup : gk::BeaconLookup([src = cfg_.beacon](uint64_t id, gk::Beacon& out, std::string& w, bool& un) {
        return gk::beaconById(src, id, out, w, un);
    });
    for (const auto& g : index_.value("games", json::array())) {
        const std::string id = g.value("id", std::string());
        if (id.empty() || !cfg_.transport) continue;
        // A board checks scores against the directory's rules for its game: when a new directory changes
        // them (a new rules version, a verifier, the score), the board is made again, or it would keep
        // refusing the new version's scores until a restart.
        const std::string key = g.value("rules", json::array()).dump() + g.value("score", json::object()).dump();
        if (boards_.count(id) && boardKeys_[id] == key) continue;
        boards_.erase(id);   // the old one stops (and saves) before the new one reads the same directory
        boardKeys_[id] = key;
        const json rules = g.value("rules", json::array());
        gk::VerifierStore* store = store_.get();
        auto verify = [id, rules, store, lookup](const json& msg) -> json {
            const int v = msg.is_object() ? msg.value("rules", 0) : 0;
            for (const auto& r : rules) {
                if (r.value("version", -1) != v) continue;
                std::string why;
                auto w = store->get(r.value("verifierSha256", std::string()), r.value("verifierUrl", std::string()), why);
                if (!w) return {{"ok", false}, {"reason", "verifier: " + why}, {"retry", true}};
                gk::Pow pow;
                if (r.contains("pow") && r["pow"].is_object()) { pow.bits = r["pow"].value("bits", pow.bits); pow.memKiB = r["pow"].value("memKiB", pow.memKiB); }
                gk::Verifier verifier = gk::wasmVerifier(w);
                // Verifiers built before scores (Skyway rules 1-3) report ticks and won, no score:
                // for a "fastest win" game the directory says the score is a won run's ticks.
                if (r.value("scoreFromTicks", false))
                    verifier = [base = verifier](const std::string& s, const json& p, const std::vector<unsigned char>& b, std::vector<gk::Digest>& d) {
                        json out = base(s, p, b, d);
                        if (out.is_object() && out.value("ok", false) && !out.contains("score")) {
                            if (!out.value("won", false)) return json{{"ok", false}, {"reason", "not a win"}};
                            out["score"] = out.value("ticks", (int64_t)-1);
                        }
                        return out;
                    };
                return gk::verifyScoreWith(id, v, verifier, r.value("params", json::object()), pow, msg, lookup);
            }
            return {{"ok", false}, {"reason", "rules " + std::to_string(v) + " aren't on the Arcade's list for " + id}};
        };
        const json sc = g.value("score", json::object());
        boards_[id] = std::make_unique<gk::Board>(id, sc.value("lowerIsBetter", false), sc.value("unit", std::string("points")), verify,
                                                  cfg_.transport(), d.empty() ? std::string() : (std::filesystem::path(d) / "boards" / id).string());
    }
}

void Arcade::run() {
    // Start with what's here: the cache, else the built-in copy.
    const std::string d = dir();
    if (!d.empty()) {
        std::ifstream in(std::filesystem::path(d) / "index.json");
        if (in) adopt(json::parse(std::string(std::istreambuf_iterator<char>(in), {}), nullptr, false), "cache", false);
    }
    adopt(json::parse(cfg_.builtinIndex, nullptr, false), "built in", false);
    startBoards();
    int64_t nextFetch = 0;
    while (!stop_) {
        if (nowMs() >= nextFetch || refreshNow_) {
            refreshNow_ = false;
            for (const auto& url : cfg_.indexUrls) {
                std::string body, why;
                if (!fetch(url, body, why)) continue;
                if (adopt(json::parse(body, nullptr, false), url, true)) startBoards();
                std::lock_guard<std::mutex> l(m_);
                fetchedMs_ = nowMs();
                break;
            }
            nextFetch = nowMs() + cfg_.refreshEveryMs;
        }
        std::unique_lock<std::mutex> l(m_);
        cv_.wait_for(l, std::chrono::seconds(5), [this] { return stop_ || refreshNow_; });
    }
}

json Arcade::games() {
    json idx, out = json::array();
    std::string source;
    int64_t fetched;
    {
        std::lock_guard<std::mutex> l(m_);
        idx = index_;
        source = source_;
        fetched = fetchedMs_;
    }
    // Asked before the worker has read any directory (right after the module loads).
    if (!idx.is_object()) return {{"ok", true}, {"seq", 0}, {"source", ""}, {"fetched", 0}, {"loading", true}, {"games", out}};
    for (auto g : idx.value("games", json::array())) {
        const std::string id = g.value("id", std::string());
        g.erase("rules");   // the view doesn't need the verifiers
        json b = leaderboard(id, 5);
        g["board"] = {{"status", b.value("status", std::string("none"))}, {"count", b.value("count", 0)}, {"top", b.value("entries", json::array())},
                      {"checked", b.value("checked", 0)}, {"refused", b.value("refused", 0)}};
        out.push_back(g);
    }
    return {{"ok", true}, {"seq", idx.value("seq", 0)}, {"source", source}, {"fetched", fetched}, {"games", out},
            {"proposeLink", idx.contains("proposeLink") && idx["proposeLink"].is_string() ? idx["proposeLink"] : json("")},
            {"proposeForm", idx.contains("proposeForm") && idx["proposeForm"].is_string() ? idx["proposeForm"] : json("")}};
}

json Arcade::leaderboard(const std::string& id, int n) {
    std::lock_guard<std::mutex> l(m_);
    auto it = boards_.find(id);
    if (it == boards_.end()) return {{"ok", true}, {"game", id}, {"status", "none"}, {"entries", json::array()}, {"count", 0}};
    json b = it->second->list(n);
    b["ok"] = true;
    b["game"] = id;
    return b;
}

json Arcade::shot(const std::string& id) {
    std::lock_guard<std::mutex> l(m_);
    std::string s;
    if (index_.is_object() && index_.contains("shots") && index_["shots"].is_object() && index_["shots"].contains(id) && index_["shots"][id].is_string())
        s = index_["shots"][id].get<std::string>();
    return {{"ok", true}, {"game", id}, {"shot", s}};
}

Lobby& Arcade::lobby() {
    std::lock_guard<std::mutex> l(lobbyMu_);
    if (!lobby_) lobby_ = std::make_unique<Lobby>(cfg_.transport ? cfg_.transport() : nullptr, dir());
    return *lobby_;
}

json Arcade::refresh() {
    refreshNow_ = true;
    cv_.notify_all();
    std::lock_guard<std::mutex> l(m_);
    return {{"ok", true}, {"seq", index_.is_object() ? index_.value("seq", 0) : 0}, {"source", source_}};
}

}
