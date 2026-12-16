{
  description = "Rockcracker: pure-QML Basecamp view over the rockcracker_core module";

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder/0.3.1";
    # The core this view was built and tested with (a path: input can't be fetched by CI).
    # Pinned to the commit that ADDS the game: a flake cannot pin its own commit, so the pin lags
    # by one — update it when the core lands upstream.
    rockcracker_core.url = "github:vpavlin/gamekit/PLACEHOLDER?dir=games/rockcracker/core";
    rockcracker_core.inputs.logos-module-builder.follows = "logos-module-builder";
  };

  outputs = inputs@{ logos-module-builder, ... }:
    logos-module-builder.lib.mkLogosQmlModule {
      src = ./.;
      configFile = ./metadata.json;
      flakeInputs = inputs;
    };
}