#!/usr/bin/env bash
# Measures the source coverage that the fuzzing corpora reach.
#
# Usage: scripts/fuzz/coverage.sh [target ...]
#
# Builds the replay harnesses with Clang source-based coverage in build/fuzz-coverage, replays
# the committed seeds plus any campaign corpus from scripts/fuzz/run.sh, and prints the
# llvm-cov line and region coverage of each harness's parser sources.
set -euo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
all=(bounded_json niri_protocol config_text desktop_entry calculator notification_text pipewire_dump proc_files dbus_messages image_decoder svg_document ipc_frames theme_import)
targets=("$@")
[ ${#targets[@]} -gt 0 ] || targets=("${all[@]}")
unset __EGL_VENDOR_LIBRARY_FILENAMES

cd "$root"
build=build/fuzz-coverage
flags="-fprofile-instr-generate -fcoverage-mapping"
if [ ! -f "$build/CMakeCache.txt" ]; then
    env XDG_RUNTIME_DIR=/tmp cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Debug \
        -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
        -DCMAKE_C_FLAGS="$flags" -DCMAKE_CXX_FLAGS="$flags" \
        -DCMAKE_EXE_LINKER_FLAGS="-fprofile-instr-generate" >/dev/null
fi
cmake --build "$build" -j"$(nproc)" --target "${targets[@]/#/jgt_fuzz_}" >/dev/null

sources() {
    case $1 in
        bounded_json) echo libs/core/include/jgt/core/detail/bounded_json.hpp ;;
        niri_protocol) echo backends/compositors/niri/src/protocol.cpp ;;
        config_text) echo libs/config/src/config.cpp libs/config/src/shortcuts.cpp ;;
        desktop_entry) echo services/launcher/src/desktop_entry.cpp ;;
        calculator) echo services/launcher/src/calculator.cpp ;;
        notification_text) echo services/notifications/model.cpp ;;
        pipewire_dump) echo services/audio/src/pw_protocol.cpp ;;
        proc_files) echo libs/platform/os/src/memory_pressure.cpp ;;
        dbus_messages) echo services/dbus/properties.cpp services/bluetooth/bluetooth.cpp \
            services/bluetooth/bluetooth_values.hpp services/network/network_values.hpp \
            services/media/media_wire.hpp services/media/media_values.hpp \
            services/notifications/wire.hpp services/tray/tray_values.hpp ;;
        image_decoder) echo libs/engine/src/image_decoder.cpp libs/engine/src/raster_codecs.c ;;
        svg_document) echo libs/engine/src/svg_rasterizer.cpp ;;
        ipc_frames) echo libs/ipc/src/ipc.cpp ;;
        theme_import) echo libs/theme/src/theme.cpp ;;
    esac
}

for target in "${targets[@]}"; do
    binary="$build/tests/fuzz/jgt_fuzz_$target"
    corpora=("tests/fuzz/corpus/$target")
    [ -d "build/fuzz/campaign/$target" ] && corpora+=("build/fuzz/campaign/$target")
    LLVM_PROFILE_FILE="$build/$target.profraw" "$binary" "${corpora[@]}" >/dev/null
    llvm-profdata merge -sparse "$build/$target.profraw" -o "$build/$target.profdata"
    echo "== $target"
    # shellcheck disable=SC2046
    llvm-cov report "$binary" -instr-profile="$build/$target.profdata" $(sources "$target") \
        | awk '/^[a-zA-Z]/ && !/^Filename/ { printf "%-40s regions %-8s lines %s\n", $1, $4, $10 }'
done
