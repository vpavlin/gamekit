{
  description = "ohmageddon_core: Basecamp core module for Ohmageddon (a real-time arena shooter on gamekit)";

  # libp2p comes prebuilt from Logos' own cache (what their libp2p_module ships); building it takes half an hour.
  nixConfig = {
    extra-substituters = [ "https://cache.nix.logos.co/public" ];
    extra-trusted-public-keys = [ "public:zaDAOkd+E3cQyFm9J7qejQYd9HoLJc1SJvnk68hNWeI=" ];
  };

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder/0.3.1";
    libp2p.url = "github:vacp2p/nim-libp2p/7cf90923c835a2b65696dbf86f371a0bfc415ba4";
  };

  outputs = inputs@{ logos-module-builder, libp2p, ... }:
    let
      # Exactly libp2p_module 1.1.2's build of it, so the cache has it (and logging can be turned off).
      cbind = p: p.cbind.overrideAttrs (old: {
        buildPhase = builtins.replaceStrings
          [ "--threads:on --opt:size --noMain --mm:refc --d:metrics" ]
          [ "--threads:on --opt:size --noMain --mm:refc --d:metrics -d:chronicles_runtime_filtering=on" ]
          old.buildPhase;
      });
    in logos-module-builder.lib.mkLogosModule {
      src = ./.;
      configFile = ./metadata.json;
      flakeInputs = inputs;
      externalLibInputs.libp2p = { input.packages = builtins.mapAttrs (_: p: { cbind = cbind p; }) libp2p.packages; packages.default = "cbind"; };
    };
}
