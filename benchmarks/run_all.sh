#!/bin/sh
set -eu

fail() {
    printf '%s\n' "$*" >&2
    exit 1
}

allow_dirty=false
order=interleaved
compositor=headless-gpu
compositor_vendor=
egl_pair=
while [ "$#" -gt 1 ]; do
    case "$1" in
        --allow-dirty) allow_dirty=true; shift ;;
        --grouped) order=grouped; shift ;;
        --compositor) compositor=$2; shift 2 ;;
        --compositor-egl-vendor) compositor_vendor=$2; shift 2 ;;
        --egl-pair) egl_pair=$2; shift 2 ;;
        *) break ;;
    esac
done
[ "$#" -eq 1 ] && [ -n "$1" ] && [ "${1#-}" = "$1" ] ||
    fail "Usage: benchmarks/run_all.sh [--allow-dirty] [--grouped] [--compositor headless-gpu|headless-niri] [--compositor-egl-vendor system|mesa] [--egl-pair system|mesa|product-system|product-mesa] OUTPUT_DIR"
case "$compositor" in
    headless-gpu|headless-niri) ;;
    *) fail "Use a private headless-gpu or headless-niri compositor." ;;
esac
case "$compositor_vendor" in
    ""|system|mesa) ;;
    *) fail "Use system or mesa for --compositor-egl-vendor." ;;
esac
case "$egl_pair" in
    ""|system|mesa|product-system|product-mesa) ;;
    *) fail "Unknown EGL policy pair." ;;
esac
out=$(python3 -c 'from pathlib import Path; import sys; print(Path(sys.argv[1]).resolve())' "$1")
root=$(CDPATH= cd -P "$(dirname "$0")/.." && pwd)
cd "$root"
[ ! -e "$out" ] || fail "Choose a new output directory."

git_read() {
    git --no-optional-locks "$@"
}

case "$out" in
    "$root"|"$root"/*)
        git_read check-ignore -q -- "$out" || fail "An output directory inside the checkout must be Git-ignored."
        ;;
esac

head=$(git_read rev-parse --verify HEAD)
tree=$(git_read status --porcelain --untracked-files=normal --ignore-submodules=none)
dirty=false
if [ -n "$tree" ]; then
    [ "$allow_dirty" = true ] || fail "Git tree is dirty. Commit the changes or explicitly use --allow-dirty."
    dirty=true
fi

cmake --fresh --preset release
cmake --build --preset release --clean-first

binary=build/release/apps/shell/jgt-shell
version=$("$binary" --version)
case " $version " in
    *" revision=$head "*" dirty=$dirty build_type=Release "*) ;;
    *) fail "Release jgt-shell --version does not match Git HEAD, dirty state and Release build type." ;;
esac
digest=$(sha256sum < "$binary")
qml_binary=$(command -v quickshell) || fail "Required program unavailable: quickshell."
qml_digest=$(sha256sum < "$qml_binary")

check_unchanged() {
    current_head=$(git_read rev-parse --verify HEAD)
    current_tree=$(git_read status --porcelain --untracked-files=normal --ignore-submodules=none)
    current_digest=$(sha256sum < "$binary")
    current_qml_digest=$(sha256sum < "$qml_binary")
    [ "$current_head" = "$head" ] && [ "$current_tree" = "$tree" ] &&
        [ "$current_digest" = "$digest" ] && [ "$current_qml_digest" = "$qml_digest" ] ||
        fail "Checkout or benchmark executable changed during the matrix."
}

check_unchanged
mkdir -p "$(dirname "$out")"
mkdir "$out"
set --
if [ "$allow_dirty" = true ]; then
    set -- --allow-dirty
fi
if [ -n "$compositor_vendor" ]; then
    set -- "$@" --compositor-egl-vendor "$compositor_vendor"
fi
if [ -n "$egl_pair" ]; then
    set -- "$@" --egl-pair "$egl_pair"
fi

status=0
python3 benchmarks/bench.py "$@" --matrix --order "$order" --compositor "$compositor" \
    --runs 6 --warmup 10 --idle 60 --out "$out" || status=$?
check_unchanged
exit "$status"
