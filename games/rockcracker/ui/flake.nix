{
  description = "Rockcracker: pure-QML Basecamp view over the rockcracker_core module";

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder/0.3.1";
    # The core this view was built and tested with (a path: input can't be fetched by CI).
    # Pinned to the commit that ADDS the game (6ed5b129315da3dd9b73ce57f538b2acb46640d6, on origin): a flake cannot pin its own
    # commit, so when a later change touches the core this pin lags by one — update it then.
    rockcracker_core.url = "github:vpavlin/gamekit/6ed5b129315da3dd9b73ce57f538b2acb46640d6?dir=games/rockcracker/core";
    rockcracker_core.inputs.logos-module-builder.follows = "logos-module-builder";
  };

  outputs = inputs@{ logos-module-builder, ... }:
    logos-module-builder.lib.mkLogosQmlModule {
      src = ./.;
      configFile = ./metadata.json;
      flakeInputs = inputs;
    };
}
