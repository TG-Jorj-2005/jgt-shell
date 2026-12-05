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
export WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 WLR_HEADLESS_OUTPUTS=1
unset WAYLAND_DISPLAY WAYLAND_SOCKET WAYLAND_DEBUG DISPLAY SWAYSOCK I3SOCK NIRI_SOCKET NOTIFY_SOCKET
unset DBUS_SESSION_BUS_ADDRESS PIPEWIRE_REMOTE PIPEWIRE_RUNTIME_DIR PULSE_SERVER JOURNAL_STREAM

printf '%s\n' 'output * resolution 1280x720 scale 1' > "$scratch/sway.conf"
sway -c "$scratch/sway.conf" > "$scratch/sway.log" 2>&1 &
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
