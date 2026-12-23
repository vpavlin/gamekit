#include "libp2p_node.h"
extern "C" {
#include "libp2p.h"
}
#include <arpa/inet.h>
#include <future>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

using nlohmann::json;
namespace gk::rt {

namespace {
// The address this machine goes out with. The library can turn "all addresses" into real ones, but on a server with
// tunnels it came up empty, and then there's nothing to advertise. Nothing is sent: connecting a UDP socket only asks the routes.
std::string outgoing() {
    const int s = socket(AF_INET, SOCK_DGRAM, 0); if (s < 0) return ""; sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(53); inet_pton(AF_INET, "1.1.1.1", &a.sin_addr); char b[INET_ADDRSTRLEN] = ""; socklen_t n = sizeof a;
    if (connect(s, (sockaddr*)&a, sizeof a) == 0 && getsockname(s, (sockaddr*)&a, &n) == 0 && a.sin_addr.s_addr) inet_ntop(AF_INET, &a.sin_addr, b, sizeof b); close(s); return b;
}
struct Reply { bool ok = false; std::string error; json value; LibP2PCtx* ctx = nullptr; };
// A reply may come long after we stopped waiting (or never): the box outlives us and frees itself.
struct Box { std::promise<Reply> p; };
std::string b64(const NimFfiBytes& b) {
    static const char* d = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; std::string o; uint32_t a = 0; int n = 0;
    for (size_t i = 0; b.data && i < b.len; i++) { a = a << 8 | b.data[i]; n += 8; while (n >= 6) { n -= 6; o += d[a >> n & 63]; } }
    if (n) o += d[a << (6 - n) & 63];
    while (o.size() % 4) o += '=';
    return o;
}
void done(void* ud, Reply r) { auto* b = (Box*)ud; try { b->p.set_value(std::move(r)); } catch (...) {} delete b; }
Reply base(int ec, const char* em) { Reply r; r.ok = ec == 0; if (!r.ok) r.error = em && *em ? em : "error " + std::to_string(ec); return r; }
void onBool(int ec, const bool*, const char* em, void* ud) { done(ud, base(ec, em)); }
void onCreate(int ec, LibP2PCtx* c, const char* em, void* ud) { Reply r = base(ec, em); r.ctx = c; done(ud, std::move(r)); }
void onRecords(int ec, const ExtendedRecordsResponse* v, const char* em, void* ud) {
    Reply r = base(ec, em); r.value = json::array();
    if (r.ok && v && v->records.data) for (size_t i = 0; i < v->records.len; i++) {
        const auto& e = v->records.data[i]; json s = json::array();
        for (size_t k = 0; e.services.data && k < e.services.len; k++) s.push_back({{"id", e.services.data[k].id.data ? e.services.data[k].id.data : ""}, {"data", b64(e.services.data[k].data)}});
        r.value.push_back({{"peerId", e.peerId.data ? e.peerId.data : ""}, {"services", s}});
    }
    done(ud, std::move(r));
}
struct P2p {
    bool server; LibP2PCtx* ctx = nullptr; std::string made;
    explicit P2p(bool s) : server(s) {}
    ~P2p() { if (ctx) { wait([&](void* b) { return libp2p_ctx_stop(ctx, onBool, b); }, 4000); libp2p_ctx_destroy(ctx); } }
    template <class F> Reply wait(F f, int ms) {
        auto* b = new Box; auto fut = b->p.get_future(); const int rc = f((void*)b);
        if (rc != 0 && fut.wait_for(std::chrono::seconds(0)) != std::future_status::ready) { delete b; Reply r; r.error = "the library refused (" + std::to_string(rc) + ")"; return r; }
        if (fut.wait_for(std::chrono::milliseconds(ms)) != std::future_status::ready) { Reply r; r.error = "timeout"; return r; }
        return fut.get();
    }
    Reply create(const json& c) {
        Libp2pConfig g; memset(&g, 0, sizeof g); g.logLevel = LOG_LEVEL_FATAL; g.mountKad = true; g.serviceDiscovery.mount = true; g.serviceDiscovery.mode = server ? SERVICE_DISCOVERY_MODE_SERVER : SERVICE_DISCOVERY_MODE_CLIENT; g.serviceDiscovery.disableXprPublishing = !server;
        g.muxer = MUXER_TYPE_MPLEX; g.transports = TRANSPORT_TCP; g.maxConnections = 200; g.maxIn = 60; g.maxOut = 140; g.maxConnsPerPeer = 2;
        std::vector<std::string> keep; keep.reserve(200); auto str = [&](const std::string& s) { keep.push_back(s); return nimffi_str(keep.back().c_str()); };
        std::string at = c["addrs"][0].get<std::string>(); if (const size_t z = at.find("/0.0.0.0/"); z != std::string::npos) if (const std::string me = outgoing(); !me.empty()) at.replace(z + 1, 7, me);
        NimFfiStr listen = str(at); g.addrs.data = &listen; g.addrs.len = 1; g.dnsResolver = str("1.1.1.1:53"); g.natExplicitIp = str("");
        std::vector<NimFfiStr> ad; std::vector<BootstrapNode> bn; ad.reserve(64); for (const auto& b : c["bootstrapNodes"]) { if (bn.size() >= 60) break; ad.push_back(str(b["addrs"][0].get<std::string>())); BootstrapNode n; n.peerId = str(b["peerId"].get<std::string>()); n.multiaddrs.data = &ad.back(); n.multiaddrs.len = 1; bn.push_back(n); }
        g.bootstrapNodes.data = bn.data(); g.bootstrapNodes.len = bn.size();
        Reply r = wait([&](void* b) { return libp2p_ctx_create(&g, onCreate, b); }, 15000); ctx = r.ctx; return r;
    }
};
}

Discovery::Call libp2pNode(bool server) {
    auto n = std::make_shared<P2p>(server);
    return [n](const std::string& m, const json& a, int ms) -> json {
        Reply r; auto bytes = [](const std::string& s) { NimFfiBytes b; b.data = (uint8_t*)s.data(); b.len = s.size(); return b; };
        if (m == "createNode") { if (n->ctx) r.error = "already created"; else r = n->create(json::parse(a[0].get<std::string>())); }
        else if (!n->ctx) r.error = "no node";
        else if (m == "start") r = n->wait([&](void* b) { return libp2p_ctx_start(n->ctx, onBool, b); }, ms);
        else if (m == "discoRegisterInterest") { const std::string s = a[0]; r = n->wait([&](void* b) { return libp2p_ctx_service_disco_register_interest(n->ctx, nimffi_str(s.c_str()), onBool, b); }, ms); }
        else if (m == "discoStopAdvertising") { const std::string s = a[0]; r = n->wait([&](void* b) { return libp2p_ctx_service_disco_stop_advertising(n->ctx, nimffi_str(s.c_str()), onBool, b); }, ms); }
        else if (m == "discoStartAdvertising") { const std::string s = a[0], d = a[1]; StartAdvertisingRequest q; memset(&q, 0, sizeof q); q.serviceId = nimffi_str(s.c_str()); q.serviceData = bytes(d); r = n->wait([&](void* b) { return libp2p_ctx_service_disco_start_advertising(n->ctx, &q, onBool, b); }, ms); }
        else if (m == "discoLookup") { const std::string s = a[0]; LookupRequest q; memset(&q, 0, sizeof q); q.serviceId = nimffi_str(s.c_str()); q.timeoutMs = 60000; r = n->wait([&](void* b) { return libp2p_ctx_service_disco_lookup(n->ctx, &q, onRecords, b); }, 65000); }
        else r.error = "unknown call " + m;
        return {{"success", r.ok}, {"value", r.value}, {"error", r.error}};
    };
}

}
