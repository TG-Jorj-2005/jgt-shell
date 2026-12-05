#!/bin/sh
set -eu

if [ "$#" -ne 1 ]; then
    echo "Usage: run_private.sh <test-binary>" >&2
    exit 2
fi
PATH=/usr/bin:/bin
export PATH
for program in dbus-run-session pipewire wireplumber pw-dump wpctl pw-cat; do
    if ! command -v "$program" >/dev/null; then
        echo "SKIP: $program is unavailable"
        exit 77
    fi
done

private=$(mktemp -d /tmp/jgt-pipewire.XXXXXXXX)
trap 'rm -r -- "$private"' EXIT
umask 077
mkdir -p "$private/run" "$private/home" "$private/config/pipewire/pipewire.conf.d" \
    "$private/state" "$private/data" "$private/cache"
cat > "$private/config/pipewire/pipewire.conf.d/jgt-test.conf" <<'CONFIG'
context.properties = {
    support.dbus = false
    module.jackdbus-detect = false
}
context.objects = [
    { factory = adapter
      args = {
          factory.name = support.null-audio-sink
          node.name = jgt-test-sink
          node.description = "JGT test sink"
          media.class = Audio/Sink
          audio.position = [ FL FR ]
      }
    }
]
CONFIG

# A private bus configuration without service directories: nothing from the host (for example
# gvfs, which would mount FUSE into the private runtime directory) can be activated on it.
cat > "$private/session-bus.conf" <<BUSCONFIG
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>session</type>
  <listen>unix:dir=$private/run</listen>
  <auth>EXTERNAL</auth>
  <policy context="default">
    <allow send_destination="*" eavesdrop="true"/>
    <allow eavesdrop="true"/>
    <allow own="*"/>
  </policy>
</busconfig>
BUSCONFIG

# A blank environment removes PIPEWIRE_REMOTE and all host audio, D-Bus and display endpoints.
# shellcheck disable=SC2016
env -i PATH="$PATH" HOME="$private/home" LC_ALL=C \
    XDG_RUNTIME_DIR="$private/run" PIPEWIRE_RUNTIME_DIR="$private/run" \
    XDG_CONFIG_HOME="$private/config" XDG_STATE_HOME="$private/state" \
    XDG_DATA_HOME="$private/data" XDG_CACHE_HOME="$private/cache" \
    DBUS_SYSTEM_BUS_ADDRESS="unix:path=$private/disabled-system-bus" \
    GIO_USE_VFS=local GVFS_DISABLE_FUSE=1 \
    dbus-run-session --config-file="$private/session-bus.conf" -- sh -eu -c '
        private=$1
        test=$2
        pipewire >"$private/pipewire.log" 2>&1 &
        pw=$!
        wp=
        cleanup() {
            if [ -n "$wp" ]; then
                kill "$wp" 2>/dev/null || true
                wait "$wp" 2>/dev/null || true
            fi
            kill "$pw" 2>/dev/null || true
            wait "$pw" 2>/dev/null || true
        }
        trap cleanup EXIT
        trap "exit 1" HUP INT TERM
        count=0
        while [ ! -S "$PIPEWIRE_RUNTIME_DIR/pipewire-0" ]; do
            if ! kill -0 "$pw" 2>/dev/null || [ "$count" -ge 100 ]; then
                cat "$private/pipewire.log" >&2
                exit 1
            fi
            sleep 0.05
            count=$((count + 1))
        done
        # The policy profile creates default metadata and links streams without hardware monitors.
        wireplumber --profile policy >"$private/wireplumber.log" 2>&1 &
        wp=$!
        "$test" "$PIPEWIRE_RUNTIME_DIR" "$(command -v pw-dump)" "$(command -v wpctl)" \
            "$(command -v pw-cat)" || {
            cat "$private/pipewire.log" "$private/wireplumber.log" >&2
            exit 1
        }
    ' sh "$private" "$1"
