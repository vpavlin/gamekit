{
  description = "Tarmacaroni: the Basecamp view over tarmacaroni_core";

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder/0.3.1";
    tarmacaroni_core.url = "github:vpavlin/gamekit/508f84d1f6f3e68780f5cf4e94516b1487da3444?dir=games/tarmacaroni/core";
    tarmacaroni_core.inputs.logos-module-builder.follows = "logos-module-builder";
  };

  outputs = inputs@{ logos-module-builder, ... }:
    logos-module-builder.lib.mkLogosQmlModule {
      src = ./.;
      configFile = ./metadata.json;
      flakeInputs = inputs;
    };
}
