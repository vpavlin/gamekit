#include "stackfall_core_impl.h"
#include "stackfall_host.h"
#include "delivery_scores.h"
#include "rln_claim.h"

// Every method is gk::Host's (shared by all gamekit games) or the game's own, registered in
// stackfall_host.cpp; the module only forwards.
struct StackfallCorePrivate { std::unique_ptr<gk::Host> host; };

StackfallCoreImpl::StackfallCoreImpl() : d(new StackfallCorePrivate) {
    // The leaderboard: scores travel on this Basecamp's Logos Delivery node; the board and the
    // nickname live in this module's own data.
    d->host = stackfall::makeHost([this] { return instancePersistencePath(); }, [] { return gk::deliveryTransport("stackfall_core"); },
                               [] { return std::make_unique<gk::RlnClaim>("stackfall_core", gk::ClaimTarget::fromEnv("STACKFALL")); });
}
StackfallCoreImpl::~StackfallCoreImpl() { delete d; }

std::string StackfallCoreImpl::snapshot() { return d->host->snapshot(); }
std::string StackfallCoreImpl::newGame(const std::string& optionsJson) { return d->host->newGame(optionsJson); }
std::string StackfallCoreImpl::frame(const std::string& gameId, const std::string& inputJson) { return d->host->frame(gameId, inputJson); }
std::string StackfallCoreImpl::abandon(const std::string& gameId) { return d->host->abandon(gameId); }
std::string StackfallCoreImpl::record(const std::string& gameId) { return d->host->record(gameId); }
std::string StackfallCoreImpl::checkRecord(const std::string& seedHex, const std::string& recordJson) { return d->host->checkRecord(seedHex, recordJson); }
std::string StackfallCoreImpl::produce_auth(const std::string& requestJson) { return d->host->produceAuth(requestJson); }
std::string StackfallCoreImpl::verify_auth(const std::string& requestJson) { return d->host->verifyAuth(requestJson); }
std::string StackfallCoreImpl::postScore(const std::string& gameId) { return d->host->postScore(gameId); }
std::string StackfallCoreImpl::leaderboard() { return d->host->leaderboard(10); }
std::string StackfallCoreImpl::nickname() { return d->host->nickname(); }
std::string StackfallCoreImpl::setNickname(const std::string& name) { return d->host->setNickname(name); }
std::string StackfallCoreImpl::claim(const std::string& gameId) { return d->host->claim(gameId); }
std::string StackfallCoreImpl::claimStatus(const std::string& gameId) { return d->host->claimStatus(gameId); }
