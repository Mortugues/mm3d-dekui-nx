# DekUI for Nintendo Switch

A native Switch homebrew (`.nro`) build of [DekUI](https://github.com/tgacquin/mm3d-dekui),
the single-screen mod for Majora's Mask 3D. DekUI's emulator changes are merged into
[Dekopon](https://github.com/PalindromicBreadLoaf/dekopon), the Switch port of the Azahar 3DS
emulator, which runs Vulkan on homebrew through
[NXVK](https://github.com/PalindromicBreadLoaf/nxvk) (Mesa's NVK driver for the Switch).

**Player guide:** [docs/switch/INSTALL.md](docs/switch/INSTALL.md) covers what you need, the
first launch, and the settings-menu controls (three-finger tap; A/B/L/R/+ navigation).

> Early port: not yet tested on hardware by its authors.

## How the port is put together

| Piece | Where |
|---|---|
| Merge of DekUI and Dekopon (both on Azahar 2126.1.1) | git history: `Merge DekUI into Dekopon` |
| Qt Core stand-in (Switch homebrew has no Qt) | `src/mm3d/qt_compat/` |
| Console controls for DekUI's settings menu | `src/mm3d/overlay.cpp` (`__SWITCH__`, `MM3D_PLAYER_ONLY`) |
| On-console first-launch setup from the player's game | `src/citra_switch/dekui_setup.cpp` |
| Frontend glue (gesture, input routing, boot settings) | `src/citra_switch/dekui.cpp`, `dekui_nx.cpp` |
| Build | `.github/workflows/switch.yml` |

`dekui_nx.cpp` holds everything that includes `<switch.h>`: libnx and Azahar's core headers
both define `Service`, `Result` and `u128`, so no file may include both.

## Building

The workflow builds everything on GitHub Actions: NXVK (cached per commit) in its own
toolchain container, then `dekui.nro` in `devkitpro/devkita64`. Push to `main` or run the
workflow by hand; the `.nro` is attached to the run. Pushing a `v*` tag publishes a release.

Locally, with devkitPro (`switch-dev` plus the portlibs listed in the workflow) and NXVK built
per its README:

```sh
git clone --recursive <this repo> && cd <this repo>
cmake -S . -B build/switch -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCITRA_WARNINGS_AS_ERRORS=OFF \
  -DNXVK_ROOT=/path/to/nxvk
cmake --build build/switch --target citra_switch_nro
# -> build/switch/src/citra_switch/dekui.nro
```

Host checks (no devkitPro needed): `bash tools/switch/run_host_tests.sh` runs the setup code
against a synthetic game image, compared with DekUI's own Python tools, plus DekUI's unit
tests and a settings round trip on the Qt stand-in.

## Credits and licenses

- DekUI by tgacquin, with Project Restoration by leoetlino.
- Dekopon and NXVK by PalindromicBreadLoaf.
- Azahar, and Citra before it, by their contributors.

Licensed as the projects it combines: GPL-2.0-or-later (see `license.txt`), with bundled
dependency licenses unchanged. Project Restoration's notices and source are under
`resources/mm3d/project-restoration/`. Not affiliated with Nintendo. You need your own
legally obtained game; none is included.
