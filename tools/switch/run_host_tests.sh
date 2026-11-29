#!/usr/bin/env bash
# Host checks for the Switch port's portable pieces. Needs g++ (C++20), python3, and the
# fmt + boost submodules. Builds into $1 (default: a temporary directory).
#  * on-console setup (dekui_setup.cpp) against a synthetic game, compared with DekUI's
#    own Python tools;
#  * DekUI's unit tests and a settings round trip against the Qt Core stand-in.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
out=${1:-$(mktemp -d)}
mkdir -p "$out"
support="$root/tools/switch/host_test_support"
cxx=(g++ -std=gnu++20 -O1 -w -DFMT_HEADER_ONLY
     -I"$root/src" -I"$root/src/mm3d" -I"$root/src/mm3d/qt_compat" -I"$support"
     -I"$root/externals/json" -I"$root/externals/fmt/include" -I"$root/externals/boost"
     -I"$root/externals/nihstro/include" -I"$root/externals/mm3d-imgui"
     -I"$root/externals/vulkan-headers/include")

echo "== setup fixture"
python3 -I "$root/tools/switch/gen_setup_fixture.py" "$root/tools/mm3d" "$out/fixture"
"${cxx[@]}" "$root/tools/switch/setup_test.cpp" -o "$out/setup_test"
"$out/setup_test" "$out/fixture" "$out/setup-work"

echo "== DekUI tests on the Qt stand-in"
m="$root/src/mm3d"
"${cxx[@]}" "$m/classic_save_store_tests.cpp" -o "$out/classic_save_store_tests"
"${cxx[@]}" "$m/classic_saving_tests.cpp" "$m/classic_saving.cpp" -o "$out/classic_saving_tests"
"${cxx[@]}" "$m/shader_cache_reset_tests.cpp" -o "$out/shader_cache_reset_tests"
"${cxx[@]}" "$m/translation_tests.cpp" "$m/translation.cpp" "$support/logstub.cpp" -o "$out/translation_tests"
"${cxx[@]}" -DENABLE_MM3D_PRESENTATION "$support/settings_roundtrip.cpp" "$m/settings.cpp" \
    "$support/logstub.cpp" -o "$out/settings_roundtrip"
(cd "$out" && ./classic_save_store_tests && ./classic_saving_tests && ./shader_cache_reset_tests &&
 ./translation_tests 2>/dev/null)
rm -rf "$out/settings"
mkdir -p "$out/settings"
"$out/settings_roundtrip" "$root/resources/mm3d/defaults/presentation.json" \
    "$out/settings/once.json" "$out/settings/twice.json"
cmp "$out/settings/once.json" "$out/settings/twice.json"
echo "== all host checks passed"
