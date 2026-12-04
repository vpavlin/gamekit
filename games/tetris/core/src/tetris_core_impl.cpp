#include "tetris_core_impl.h"
#include "tetris_host.h"
#include "delivery_scores.h"
#include "rln_claim.h"

// Every method is gk::Host's (shared by all gamekit games) or the game's own, registered in
// tetris_host.cpp; the module only forwards.
struct TetrisCorePrivate { std::unique_ptr<gk::Host> host; };

TetrisCoreImpl::TetrisCoreImpl() : d(new TetrisCorePrivate) {
    // The leaderboard: scores travel on this Basecamp's Logos Delivery node; the board and the
    // nickname live in this module's own data.
    d->host = tetris::makeHost([this] { return instancePersistencePath(); }, [] { return gk::deliveryTransport("tetris_core"); },
                               [] { return std::make_unique<gk::RlnClaim>("tetris_core", gk::ClaimTarget::fromEnv("TETRIS")); });
}
TetrisCoreImpl::~TetrisCoreImpl() { delete d; }

std::string TetrisCoreImpl::snapshot() { return d->host->snapshot(); }
std::string TetrisCoreImpl::newGame(const std::string& optionsJson) { return d->host->newGame(optionsJson); }
std::string TetrisCoreImpl::frame(const std::string& gameId, const std::string& inputJson) { return d->host->frame(gameId, inputJson); }
std::string TetrisCoreImpl::abandon(const std::string& gameId) { return d->host->abandon(gameId); }
std::string TetrisCoreImpl::record(const std::string& gameId) { return d->host->record(gameId); }
std::string TetrisCoreImpl::checkRecord(const std::string& seedHex, const std::string& recordJson) { return d->host->checkRecord(seedHex, recordJson); }
std::string TetrisCoreImpl::produce_auth(const std::string& requestJson) { return d->host->produceAuth(requestJson); }
std::string TetrisCoreImpl::verify_auth(const std::string& requestJson) { return d->host->verifyAuth(requestJson); }
std::string TetrisCoreImpl::postScore(const std::string& gameId) { return d->host->postScore(gameId); }
std::string TetrisCoreImpl::leaderboard() { return d->host->leaderboard(10); }
std::string TetrisCoreImpl::nickname() { return d->host->nickname(); }
std::string TetrisCoreImpl::setNickname(const std::string& name) { return d->host->setNickname(name); }
std::string TetrisCoreImpl::claim(const std::string& gameId) { return d->host->claim(gameId); }
std::string TetrisCoreImpl::claimStatus(const std::string& gameId) { return d->host->claimStatus(gameId); }
