{
  description = "Basecamp Battleship: pure-QML Basecamp view over the basecamp_battleship_core module";

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder/0.3.1";
    # The core this view is built and tested with; pinned to the commit that adds the game (the
    # pin lags this line by one commit, as the sibling games do). Locally: --override-input.
    basecamp_battleship_core.url = "github:vpavlin/gamekit/9caf403c717a83e9b692fcf554f9ba4859963db8?dir=games/basecamp-battleship/core";
    basecamp_battleship_core.inputs.logos-module-builder.follows = "logos-module-builder";
  };

  outputs = inputs@{ logos-module-builder, ... }:
    logos-module-builder.lib.mkLogosQmlModule {
      src = ./.;
      configFile = ./metadata.json;
      flakeInputs = inputs;
    };
}
