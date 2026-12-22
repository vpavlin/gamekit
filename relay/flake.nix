{
  description = "gk-relay: a gaming relay for gamekit's real-time games (headless)";
  # nix run "github:vpavlin/gamekit?dir=relay" -- --name "my relay"
  # libp2p comes prebuilt from Logos' cache (building it takes half an hour).
  nixConfig = {
    extra-substituters = [ "https://cache.nix.logos.co/public" ];
    extra-trusted-public-keys = [ "public:l4HrXgL4nw246+LBh2SOJyhz64BoGegOYLheT/iIAPU=" ];
  };
  inputs.libp2p.url = "github:vacp2p/nim-libp2p/e111fe4847c7789e3ed3d6cc123bdac5e11ce525";   # what Basecamp 0.4.2's libp2p_module uses
  inputs.nixpkgs.follows = "libp2p/nixpkgs";

  outputs = { self, nixpkgs, libp2p }:
    let
      # libp2p_module 1.1.2's build of it: the one the cache has, and the one whose logging can be turned off.
      quiet = c: c.overrideAttrs (old: { buildPhase = builtins.replaceStrings [ "--threads:on --opt:size --noMain --mm:refc --d:metrics" ] [ "--threads:on --opt:size --noMain --mm:refc --d:metrics -d:chronicles_runtime_filtering=on" ] old.buildPhase; });
      each = f: nixpkgs.lib.genAttrs [ "x86_64-linux" "aarch64-linux" "aarch64-darwin" ] (s: f nixpkgs.legacyPackages.${s} (quiet libp2p.packages.${s}.cbind));
    in {
      packages = each (pkgs: cbind: rec {
        default = pkgs.stdenv.mkDerivation {
          pname = "gk-relay"; version = "0.1.0"; src = ./..;
          buildInputs = [ pkgs.libsodium pkgs.nlohmann_json ];
          buildPhase = ''
            for f in cborencoder cborencoder_close_container_checked cborerrorstrings cborparser cborparser_dup_string; do $CC -O2 -I${cbind}/include/tinycbor -c ${cbind}/include/tinycbor/$f.c -o $f.o; done
            $CXX -O2 -std=c++17 -isystem ${cbind}/include -isystem ${cbind}/include/tinycbor relay/main.cpp sdk/rt/{wire,relay,node,discovery,libp2p_node}.cpp *.o -L${cbind}/lib -llibp2p -lsodium -pthread -o gk-relay
          '';
          installPhase = "install -Dm755 gk-relay $out/bin/gk-relay";
          meta.mainProgram = "gk-relay";
        };
        # nix build .?dir=relay#image && docker load < result; run it with --network host
        image = pkgs.dockerTools.buildLayeredImage { name = "gk-relay"; tag = "0.1.0"; config = { Entrypoint = [ "${default}/bin/gk-relay" ]; User = "65534"; ExposedPorts."47700/udp" = { }; }; };
      });
    };
}
