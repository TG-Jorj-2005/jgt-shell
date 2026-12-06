#!/bin/sh
set -eu

if [ "$#" -eq 0 ]; then
    echo "Usage: headless-sway.sh command [arguments...]" >&2
    exit 64
fi
if ! command -v sway >/dev/null 2>&1 || ! sway --version | grep -Eq '^sway version 1\.12([^0-9]|$)'; then
    echo "SKIP: sway 1.12 is unavailable" >&2
    exit 77
fi

scratch=$(mktemp -d)
sway_pid=
cleanup() {
    if [ -n "$sway_pid" ]; then
        kill "$sway_pid" 2>/dev/null || true
        wait "$sway_pid" 2>/dev/null || true
    fi
    rm -rf -- "$scratch"
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
chmod 700 "$scratch"
mkdir -m 700 "$scratch/config" "$scratch/state" "$scratch/cache" "$scratch/data"
export XDG_RUNTIME_DIR="$scratch"
export XDG_CONFIG_HOME="$scratch/config" XDG_STATE_HOME="$scratch/state"
export XDG_CACHE_HOME="$scratch/cache" XDG_DATA_HOME="$scratch/data"
export DBUS_SESSION_BUS_ADDRESS="unix:path=$scratch/unused-session-bus"
export DBUS_SYSTEM_BUS_ADDRESS="unix:path=$scratch/unused-system-bus"
export PIPEWIRE_RUNTIME_DIR="$scratch"
renderer=${JGT_HEADLESS_SWAY_RENDERER:-pixman}
mesa_vendor=${JGT_HEADLESS_SWAY_MESA_VENDOR:-}
unset JGT_HEADLESS_SWAY_RENDERER JGT_HEADLESS_SWAY_MESA_VENDOR
compositor_vendor=
case "$renderer" in
pixman) ;;
gles2)
    # Opt-in hardware compositor, with the rule of benchmarks/bench.py render_node(): the
    # boot-VGA render node only, never a fallback that could wake a discrete GPU (ADR-0016),
    # and only a Mesa-driven kernel driver.
    node=
    for path in /sys/class/drm/renderD*; do
        if [ -e "$path" ] && [ "$(cat "$path/device/boot_vga" 2>/dev/null || true)" = 1 ]; then
            node=${path##*/}
            break
        fi
    done
    driver=
    if [ -n "$node" ]; then
        driver=$(readlink "/sys/class/drm/$node/device/driver" 2>/dev/null || true)
        driver=${driver##*/}
    fi
    case "$driver" in
    i915|xe|amdgpu|radeon|nouveau|virtio_gpu|vmwgfx) ;;
    *)
        echo "SKIP: no boot-VGA render node on a Mesa-driven driver" >&2
        exit 77
        ;;
    esac
    if [ -z "$mesa_vendor" ] || [ ! -f "$mesa_vendor" ]; then
        echo "SKIP: Mesa glvnd vendor file unavailable" >&2
        exit 77
    fi
    export WLR_RENDER_DRM_DEVICE="/dev/dri/$node"
    # ADR-0016 test-harness exception: pin only this private compositor to Mesa so wlroots'
    # EGL device enumeration does not load other vendor libraries.
    compositor_vendor=$mesa_vendor
    ;;
*)
    echo "headless-sway.sh: unknown JGT_HEADLESS_SWAY_RENDERER $renderer" >&2
    exit 64
    ;;
esac
export WLR_BACKENDS=headless WLR_RENDERER="$renderer" WLR_LIBINPUT_NO_DEVICES=1 WLR_HEADLESS_OUTPUTS=1
unset WAYLAND_DISPLAY WAYLAND_SOCKET WAYLAND_DEBUG DISPLAY SWAYSOCK I3SOCK NIRI_SOCKET NOTIFY_SOCKET
unset DBUS_STARTER_ADDRESS DBUS_STARTER_BUS_TYPE PIPEWIRE_REMOTE PULSE_SERVER JOURNAL_STREAM

printf '%s\n' 'output * resolution 1280x720 scale 1' > "$scratch/sway.conf"
if [ -n "$compositor_vendor" ]; then
    __EGL_VENDOR_LIBRARY_FILENAMES="$compositor_vendor" sway -c "$scratch/sway.conf" > "$scratch/sway.log" 2>&1 &
else
    sway -c "$scratch/sway.conf" > "$scratch/sway.log" 2>&1 &
fi
sway_pid=$!

attempt=0
while [ "$attempt" -lt 100 ] && kill -0 "$sway_pid" 2>/dev/null; do
    for socket in "$scratch"/wayland-*; do
        if [ -S "$socket" ]; then
            export WAYLAND_DISPLAY="${socket##*/}"
            export JGT_HEADLESS_SWAY_RUNTIME="$scratch"
            "$@"
            exit $?
        fi
    done
    sleep 0.05
    attempt=$((attempt + 1))
done
cat "$scratch/sway.log" >&2
if grep -Eqi '(failed|unable|could not).*(socket|bind)|socket.*(failed|denied|permitted)' "$scratch/sway.log"; then
    echo "SKIP: sway could not create its private Wayland socket" >&2
    exit 77
fi
echo "sway failed to start before the Wayland socket deadline" >&2
exit 1
