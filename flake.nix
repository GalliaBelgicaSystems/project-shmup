{
  description = "GBA Jet Shmup Development Kit";

  nixConfig = {
    extra-substituters = [
      "https://cache.nixos.org"
      "https://rstats-on-nix.cachix.org"
    ];
    extra-trusted-public-keys = [
      "cache.nixos.org-1:6NCHdD59X431o0gWypbMrAURkbJ16ZPMQFGspcDShjY="
      "rstats-on-nix.cachix.org-1:vdiiVgocg6WeJrODIqdprZRUrhi1JzhBnXv7aWI6+F0="
    ];
  };

  inputs = {
    nixpkgs.url = "github:rstats-on-nix/nixpkgs/2026-09-04";
    flake-utils.url = "github:numtide/flake-utils";
  };

  outputs = { self, nixpkgs, flake-utils }:
    flake-utils.lib.eachDefaultSystem (system:
      let
        pkgs = import nixpkgs {
          inherit system;
        };

        gbaToolsSource = pkgs.fetchzip {
          url = "https://github.com/devkitPro/gba-tools/archive/refs/tags/v1.2.0.tar.gz";
          sha256 = "1rlhyc9dsdxcmaih3x9qjb3ihr2xxz1rw42ijbz2ylymn9p133gh";
        };

        devkitarmCrtlsSource = pkgs.fetchzip {
          url = "https://github.com/devkitPro/devkitarm-crtls/archive/1c0c10257c44bbb5a433453bb6bba91582825492.tar.gz";
          sha256 = "092cy1nk1pcl1zk1vzg1r4ybl7aih1f76sl4655q5z0khi8qw0yx";
        };

        gbafix = pkgs.stdenv.mkDerivation rec {
          pname = "gbafix";
          version = "1.2.0";

          src = gbaToolsSource;

          buildPhase = ''
            $CC -O2 -o gbafix src/gbafix.c
          '';

          installPhase = ''
            mkdir -p $out/bin
            cp gbafix $out/bin/gbafix
          '';

          meta = with pkgs.lib; {
            description = "Fix GBA ROM file headers (devkitPro gba-tools)";
            homepage = "https://github.com/devkitPro/gba-tools";
            license = licenses.gpl3Only;
            platforms = platforms.linux;
          };
        };

        gba-toolchain = pkgs.stdenv.mkDerivation rec {
          pname = "gba-toolchain";
          version = "1c0c102";

          src = devkitarmCrtlsSource;

          nativeBuildInputs = [ pkgs.gcc-arm-embedded ];

          buildPhase = ''
            arm-none-eabi-gcc -c -mthumb -mthumb-interwork -o gba_crt0.o gba_crt0.s
          '';

          installPhase = ''
            mkdir -p $out/arm-none-eabi/lib
            cp ${src}/gba.specs $out/arm-none-eabi/lib/gba.specs
            cp ${src}/gba_cart.ld $out/arm-none-eabi/lib/gba_cart.ld
            cp gba_crt0.o $out/arm-none-eabi/lib/gba_crt0.o
          '';

          meta = with pkgs.lib; {
            description = "GBA specs, linker script and crt0 (devkitARM crtls)";
            homepage = "https://github.com/devkitPro/devkitarm-crtls";
            license = licenses.mpl20;
            platforms = platforms.linux;
          };
        };

        # Wrap arm-none-eabi-gcc so -specs=gba.specs resolves without
        # requiring a full devkitARM install. The wrapper adds
        # -B<gba-toolchain>/arm-none-eabi/lib to every gcc/g++ invocation;
        # all other arm-none-eabi-* tools are symlinked through unwrapped.
        gba-gcc-wrapper = pkgs.stdenv.mkDerivation {
          pname = "gba-gcc-wrapper";
          version = "1.0";

          dontUnpack = true;

          nativeBuildInputs = [ pkgs.makeWrapper ];

          buildInputs = [ pkgs.gcc-arm-embedded ];

          installPhase = ''
            mkdir -p $out/bin
            for bin in ${pkgs.gcc-arm-embedded}/bin/arm-none-eabi-*; do
              name=$(basename "$bin")
              case "$name" in
                arm-none-eabi-gcc|arm-none-eabi-g++|arm-none-eabi-c++|arm-none-eabi-cpp)
                  makeWrapper "$bin" "$out/bin/$name" \
                    --add-flags "-B${gba-toolchain}/arm-none-eabi/lib"
                  ;;
                *)
                  ln -s "$bin" "$out/bin/$name"
                  ;;
              esac
            done
          '';

          meta = with pkgs.lib; {
            description = "gcc-arm-embedded wrapper with GBA specs search path";
            platforms = platforms.linux;
          };
        };
      in
      {
        packages.gbafix = gbafix;
        packages.gba-toolchain = gba-toolchain;
        packages.gba-gcc-wrapper = gba-gcc-wrapper;

        devShells.default = pkgs.mkShell {
          name = "gba-dev-shell";

          GBA_TOOLCHAIN = "${gba-toolchain}/arm-none-eabi/lib";
          DEVKITPRO = "${gba-toolchain}";
          DEVKITARM = "${gba-toolchain}";

          buildInputs = [
            gba-gcc-wrapper
            pkgs.gcc-arm-embedded
            gbafix
            gba-toolchain
            pkgs.mgba
            pkgs.sameboy
            pkgs.gnumake
            pkgs.git
            pkgs.python3
            pkgs.python3Packages.pillow
        # headless playtesting: screenshots + scripted input
        pkgs.imagemagick
        pkgs.xdotool
          ];

          shellHook = ''
            export GBA_TOOLCHAIN="${gba-toolchain}/arm-none-eabi/lib"
            export DEVKITPRO="${gba-toolchain}"
            export DEVKITARM="${gba-toolchain}"
          '';
        };
      }
    );
}
