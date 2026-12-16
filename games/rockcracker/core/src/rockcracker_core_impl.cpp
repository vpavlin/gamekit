#include "rockcracker_core_impl.h"
#include "rockcracker_host.h"
#include "delivery_scores.h"
#include "rln_claim.h"

// Every method is gk::Host's (shared by all gamekit games) or the game's own, registered in
// rockcracker_host.cpp; the module only forwards.
struct RockcrackerCorePrivate { std::unique_ptr<gk::Host> host; };

RockcrackerCoreImpl::RockcrackerCoreImpl() : d(new RockcrackerCorePrivate) {
    // The leaderboard: scores travel on this Basecamp's Logos Delivery node; the board and the
    // nickname live in this module's own data.
    d->host = rockcracker::makeHost([this] { return instancePersistencePath(); }, [] { return gk::deliveryTransport("rockcracker_core"); },
                               [] { return std::make_unique<gk::RlnClaim>("rockcracker_core", gk::ClaimTarget::fromEnv("ROCKCRACKER")); });
}
RockcrackerCoreImpl::~RockcrackerCoreImpl() { delete d; }

std::string RockcrackerCoreImpl::snapshot() { return d->host->snapshot(); }
std::string RockcrackerCoreImpl::newGame(const std::string& optionsJson) { return d->host->newGame(optionsJson); }
std::string RockcrackerCoreImpl::frame(const std::string& gameId, const std::string& inputJson) { return d->host->frame(gameId, inputJson); }
std::string RockcrackerCoreImpl::abandon(const std::string& gameId) { return d->host->abandon(gameId); }
std::string RockcrackerCoreImpl::record(const std::string& gameId) { return d->host->record(gameId); }
std::string RockcrackerCoreImpl::checkRecord(const std::string& seedHex, const std::string& recordJson) { return d->host->checkRecord(seedHex, recordJson); }
std::string RockcrackerCoreImpl::produce_auth(const std::string& requestJson) { return d->host->produceAuth(requestJson); }
std::string RockcrackerCoreImpl::verify_auth(const std::string& requestJson) { return d->host->verifyAuth(requestJson); }
std::string RockcrackerCoreImpl::postScore(const std::string& gameId) { return d->host->postScore(gameId); }
std::string RockcrackerCoreImpl::leaderboard() { return d->host->leaderboard(10); }
std::string RockcrackerCoreImpl::nickname() { return d->host->nickname(); }
std::string RockcrackerCoreImpl::setNickname(const std::string& name) { return d->host->setNickname(name); }
std::string RockcrackerCoreImpl::claim(const std::string& gameId) { return d->host->claim(gameId); }
std::string RockcrackerCoreImpl::claimStatus(const std::string& gameId) { return d->host->claimStatus(gameId); }