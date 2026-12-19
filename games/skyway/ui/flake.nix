{
  description = "Skyway: pure-QML Basecamp view over the skyway_core module";

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder/0.3.1";
    # The core this view was built and tested with (a path: input can't be fetched by CI).
    skyway_core.url = "github:vpavlin/gamekit/3dcd226311815b8cf6912a3c2ed5c91927967115?dir=games/skyway/core";
    skyway_core.inputs.logos-module-builder.follows = "logos-module-builder";
  };

  outputs = inputs@{ logos-module-builder, ... }:
    logos-module-builder.lib.mkLogosQmlModule {
      src = ./.;
      configFile = ./metadata.json;
      flakeInputs = inputs;
    };
}
