{
  description = "Proof of Present: pure-QML Basecamp view over the chimney_core module";

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder/0.3.1";
    # The core this view was built and tested with (a path: input can't be fetched by CI).
    chimney_core.url = "github:vpavlin/gamekit/7ef2e3b81b6d0428e3c40a75e551aa95a90cab4a?dir=games/chimney/core";
    chimney_core.inputs.logos-module-builder.follows = "logos-module-builder";
  };

  outputs = inputs@{ logos-module-builder, ... }:
    logos-module-builder.lib.mkLogosQmlModule {
      src = ./.;
      configFile = ./metadata.json;
      flakeInputs = inputs;
    };
}
