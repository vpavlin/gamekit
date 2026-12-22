{
  description = "Tarmacaroni: the Basecamp view over tarmacaroni_core";

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder/0.3.1";
    tarmacaroni_core.url = "github:vpavlin/gamekit/b65d39abe9e3ba2cff0281937f908fe8fc65c096?dir=games/tarmacaroni/core";
    tarmacaroni_core.inputs.logos-module-builder.follows = "logos-module-builder";
  };

  outputs = inputs@{ logos-module-builder, ... }:
    logos-module-builder.lib.mkLogosQmlModule {
      src = ./.;
      configFile = ./metadata.json;
      flakeInputs = inputs;
    };
}
