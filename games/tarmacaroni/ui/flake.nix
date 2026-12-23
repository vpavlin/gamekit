{
  description = "Tarmacaroni: the Basecamp view over tarmacaroni_core";

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder/0.3.1";
    tarmacaroni_core.url = "github:vpavlin/gamekit/559dccc685278e5c45e2b8f35856519678c4e32f?dir=games/tarmacaroni/core";
    tarmacaroni_core.inputs.logos-module-builder.follows = "logos-module-builder";
  };

  outputs = inputs@{ logos-module-builder, ... }:
    logos-module-builder.lib.mkLogosQmlModule {
      src = ./.;
      configFile = ./metadata.json;
      flakeInputs = inputs;
    };
}
