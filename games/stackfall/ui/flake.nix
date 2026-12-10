{
  description = "Stackfall: pure-QML Basecamp view over the stackfall_core module";

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder/0.3.1";
    # The core this view was built and tested with (a path: input can't be fetched by CI).
    # Pinned to the commit that ADDS the game: the skyway pin pointed at a commit made before skyway
    # existed in that tree, so `nix build` here failed with "flake.nix does not exist".
    # RE-POINT AT vpavlin/gamekit@<merge commit> once the PR lands — a release must not pin a fork.
      # It names the COMMIT BEFORE the one that carries this line, because a flake cannot pin its own
      # commit: the pin lags by one, and that is only safe while the core does not change in between.
    stackfall_core.url = "github:jimmy-claw/gamekit/8c78ae495e14b3c8cfd7d1a75313073b73f8456a?dir=games/stackfall/core";
    stackfall_core.inputs.logos-module-builder.follows = "logos-module-builder";
  };

  outputs = inputs@{ logos-module-builder, ... }:
    logos-module-builder.lib.mkLogosQmlModule {
      src = ./.;
      configFile = ./metadata.json;
      flakeInputs = inputs;
    };
}
