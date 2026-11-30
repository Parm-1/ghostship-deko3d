# Building Ghostship for Nintendo Switch

Use an x86-64 Linux host with Git and Podman. Run these commands from a standalone
checkout of the port. The SDK image is pinned by digest, and the build recipe
verifies the CMake installer before using it.

```bash
podman build -t localhost/ghostship-switch-sdk:cmake-3.28.3 -f tools/switch/Containerfile tools/switch
```

Choose `deko3d` for the native renderer or `opengl` for the reference build.
Each renderer gets its own LibUltraShip source and CMake build directory.
Both use Ghostship's LibUltraShip revision `37daaa66e55c9f66a95727b6717f8c5af952c5fa`
with the Switch platform patch. The deko3d overlay uses Shipwright-NX's pinned
LibUltraShip renderer at `90af8e5d52e0999048d5a24256c2d242e5a3a4bc`.
[Switch platform source](https://github.com/Net64DD/libultraship/commit/151ede25831a82e25ff8a8532326646836acb80c) · [deko3d donor](https://github.com/MintCarasique/libultraship-nx/tree/90af8e5d52e0999048d5a24256c2d242e5a3a4bc)

```bash
renderer=deko3d
binary_dir=build-switch-$renderer
lus_dir=$binary_dir-lus
deko3d=OFF
if [ "$renderer" = deko3d ]; then
    deko3d=ON
fi

tools/switch/prepare-libultraship.sh "$PWD/$lus_dir" "$renderer"
podman run --rm -v "$PWD:/src" -w /src \
    -e SOURCE_DATE_EPOCH="$(git show -s --format=%ct HEAD)" \
    localhost/ghostship-switch-sdk:cmake-3.28.3 bash -euc '
        git config --global --add safe.directory /src
        cmake -S . -B "$1" -GNinja \
            -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake \
            -DCMAKE_BUILD_TYPE=Release \
            -DGHOSTSHIP_SWITCH_LIBULTRASHIP_SOURCE_DIR="/src/$2" \
            -DGHOSTSHIP_SWITCH_DEKO3D="$3"
        cmake --build "$1" --parallel 6
    ' bash "$binary_dir" "$lus_dir" "$deko3d"
```

The target produces `Ghostship.nro` and an ELF with symbols in the build
directory. The Switch release retains the C compiler's `-fno-strict-aliasing`
workaround. The deko3d build uses its embedded native shader template and defaults
to 60 FPS interpolation on a fresh configuration. It uses single-sample
rendering. Custom shader packs need a native deko3d template and separate testing.

## Application assets

Build Torch on the Linux host with a native C++20 toolchain, CMake, Ninja and zlib
development headers. The `port` directory supplies the application assets.

```bash
git submodule update --init Torch
cmake -S Torch -B build-torch -GNinja -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_SM64=ON -DBUILD_NAUDIO=ON -DBUILD_MK64=OFF -DBUILD_SF64=OFF \
    -DBUILD_FZERO=OFF -DBUILD_MARIO_ARTIST=OFF -DBUILD_PM64=OFF \
    -DBUILD_BK64=OFF -DBUILD_OOT=OFF
cmake --build build-torch --parallel 6 --target torch
version=$(sed -n 's/^project(Ghostship VERSION \([^ ]*\) .*/\1/p' CMakeLists.txt)
build-torch/torch pack port "$binary_dir/ghostship.o2r" o2r -u "$version"
```

Put the NRO, `ghostship.o2r` and the `sm64.o2r` generated from your own supported
game dump in a dedicated directory on the SD card. Use a separate directory for
each renderer so that each has its own configuration, saves and shader cache.
Launch in full-memory Homebrew Menu mode.

For the hardware comparison, use the same game archive and settings on both
builds. Select 60 FPS, enable VSync and use 1× internal resolution with low
resolution mode off and MSAA at 1×. Use stock clocks with external overrides
disabled. Verify the resolutions and frame cadence on the console.
