{
  description = "Ohmageddon: the Basecamp view over ohmageddon_core";

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder/0.3.1";
    ohmageddon_core.url = "github:vpavlin/gamekit/9dc35a057575dec6ebd16a5566c22cf66704d7cd?dir=games/ohmageddon/core";
    ohmageddon_core.inputs.logos-module-builder.follows = "logos-module-builder";
  };

  outputs = inputs@{ logos-module-builder, ... }:
    logos-module-builder.lib.mkLogosQmlModule {
      src = ./.;
      configFile = ./metadata.json;
      flakeInputs = inputs;
    };
}
