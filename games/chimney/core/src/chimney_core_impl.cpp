#include "chimney_core_impl.h"
#include "chimney_host.h"
#include "delivery_scores.h"
#include "rln_claim.h"

// Every method is gk::Host's (shared by all gamekit games) or the game's own, registered in
// chimney_host.cpp; the module only forwards.
struct ChimneyCorePrivate { std::unique_ptr<gk::Host> host; };

ChimneyCoreImpl::ChimneyCoreImpl() : d(new ChimneyCorePrivate) {
    // The leaderboard: scores travel on this Basecamp's Logos Delivery node; the board and the
    // nickname live in this module's own data.
    d->host = chimney::makeHost([this] { return instancePersistencePath(); }, [] { return gk::deliveryTransport("chimney_core"); },
                               [] { return std::make_unique<gk::RlnClaim>("chimney_core", gk::ClaimTarget::fromEnv("CHIMNEY")); });
}
ChimneyCoreImpl::~ChimneyCoreImpl() { delete d; }

std::string ChimneyCoreImpl::snapshot() { return d->host->snapshot(); }
std::string ChimneyCoreImpl::newGame(const std::string& optionsJson) { return d->host->newGame(optionsJson); }
std::string ChimneyCoreImpl::frame(const std::string& gameId, const std::string& inputJson) { return d->host->frame(gameId, inputJson); }
std::string ChimneyCoreImpl::abandon(const std::string& gameId) { return d->host->abandon(gameId); }
std::string ChimneyCoreImpl::record(const std::string& gameId) { return d->host->record(gameId); }
std::string ChimneyCoreImpl::checkRecord(const std::string& seedHex, const std::string& recordJson) { return d->host->checkRecord(seedHex, recordJson); }
std::string ChimneyCoreImpl::produce_auth(const std::string& requestJson) { return d->host->produceAuth(requestJson); }
std::string ChimneyCoreImpl::verify_auth(const std::string& requestJson) { return d->host->verifyAuth(requestJson); }
std::string ChimneyCoreImpl::postScore(const std::string& gameId) { return d->host->postScore(gameId); }
std::string ChimneyCoreImpl::leaderboard() { return d->host->leaderboard(10); }
std::string ChimneyCoreImpl::nickname() { return d->host->nickname(); }
std::string ChimneyCoreImpl::setNickname(const std::string& name) { return d->host->setNickname(name); }
std::string ChimneyCoreImpl::claim(const std::string& gameId) { return d->host->claim(gameId); }
std::string ChimneyCoreImpl::claimStatus(const std::string& gameId) { return d->host->claimStatus(gameId); }
