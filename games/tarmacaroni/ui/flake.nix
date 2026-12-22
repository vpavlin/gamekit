{
  description = "Tarmacaroni: the Basecamp view over tarmacaroni_core";

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder/0.3.1";
    tarmacaroni_core.url = "github:vpavlin/gamekit/5075709fc02d86a6c48f45ac037322f7a92555b7?dir=games/tarmacaroni/core";
    tarmacaroni_core.inputs.logos-module-builder.follows = "logos-module-builder";
  };

  outputs = inputs@{ logos-module-builder, ... }:
    logos-module-builder.lib.mkLogosQmlModule {
      src = ./.;
      configFile = ./metadata.json;
      flakeInputs = inputs;
    };
}
