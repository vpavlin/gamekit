{
  description = "gk_mp_probe: a headless core module that plays gk::mp games over the real Logos Delivery (design step 3's live test)";

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder/0.3.1";
    delivery_module.url = "github:logos-co/logos-delivery-module/v0.4.0";
    rln_module.follows = "delivery_module/rln_module";
  };

  outputs = inputs@{ logos-module-builder, ... }:
    logos-module-builder.lib.mkLogosModule {
      src = ./.;
      configFile = ./metadata.json;
      flakeInputs = inputs;
    };
}
