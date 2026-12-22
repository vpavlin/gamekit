#pragma once

#include <string>
#include "logos_module_context.h"

struct OhmageddonCorePrivate;

/**
 * OhmageddonCoreImpl - the arena shooter behind the Ohmageddon view: matches between players over
 * gamekit's real-time network (gk::rt): direct when their networks allow, through a relay when not.
 *
 * Module glue rules: every public method returns a JSON string, no default arguments.
 */
class OhmageddonCoreImpl : public LogosModuleContext
{
public:
    OhmageddonCoreImpl();
    ~OhmageddonCoreImpl() override;

    // The menu: open matches, relays, this player's name, the relay switch, and the state we're in.
    std::string lobby();

    // Host, join, leave, chat, settings: see Game::command.
    std::string command(const std::string& commandJson);

    // One frame: this player's hands in, the picture out. See Game::frame.
    std::string frame(const std::string& inputJson);

private:
    OhmageddonCorePrivate* d;
};
