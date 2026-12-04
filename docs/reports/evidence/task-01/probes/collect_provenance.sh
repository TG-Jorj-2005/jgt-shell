#!/usr/bin/env bash
# Read-only provenance collection for JGT Shell Task 1 evidence.
# Writes only into the directory given as $1. Replaces $HOME with ~ in all output.
# No package changes, no device writes, no dGPU queries (no nvidia-smi/NVML, no /proc/driver/nvidia reads).
set -u
OUT="$1"; mkdir -p "$OUT"
QML="$HOME/.config/quickshell/niri-monochrome"
NOCT="$2"   # Noctalia source snapshot (untrusted data; only counted, never executed)
scrub() { sed "s|$HOME|~|g"; }

# A. dGPU runtime PM, niri process, boot time ------------------------------------------
{
  echo "# captured $(date -Is)"
  echo "boot: $(uptime -s)"
  for d in /sys/bus/pci/devices/*; do
    c=$(cat "$d/class" 2>/dev/null)
    case "$c" in 0x03*)
      echo "$(basename "$d") class=$c vendor=$(cat "$d/vendor") device=$(cat "$d/device") driver=$(basename "$(readlink "$d/driver")") runtime_status=$(cat "$d/power/runtime_status") control=$(cat "$d/power/control") active_ms=$(cat "$d/power/runtime_active_time") suspended_ms=$(cat "$d/power/runtime_suspended_time")";;
    esac
  done
  NP=$(pgrep -x niri | head -1)
  echo "niri pid present: $([ -n "$NP" ] && echo yes || echo no)"
  if [ -n "$NP" ]; then
    echo "niri status: $(grep -E '^(VmRSS|RssAnon|RssFile|RssShmem):' /proc/$NP/status | tr -s ' \t' ' ' | tr '\n' ';')"
    echo "niri smaps_rollup Pss: $(grep -E '^Pss:' /proc/$NP/smaps_rollup | tr -s ' ')"
    echo "niri device fds (target -> count):"
    for f in /proc/$NP/fd/*; do readlink "$f"; done 2>/dev/null | grep -E '^/dev/(dri|nvidia)' | sort | uniq -c
  fi
  QP=$(pgrep -x qs | head -1)
  if [ -n "$QP" ]; then
    echo "qs device fds (target -> count):"
    for f in /proc/$QP/fd/*; do readlink "$f"; done 2>/dev/null | grep -E '^/dev/(dri|nvidia)' | sort | uniq -c
  fi
} 2>&1 | scrub > "$OUT/gpu-power-and-processes.txt"

# B. CPU, memory, storage ---------------------------------------------------------------
{
  echo "# captured $(date -Is)"
  lscpu | grep -E '^(Model name|CPU\(s\)|Thread\(s\) per core|Core\(s\) per socket|Socket\(s\)|Flags)' | sed -E 's/^(Flags:).*/\1 (omitted; see hwcaps below)/'
  echo "cpuinfo_max_freq histogram (kHz -> logical CPUs):"
  cat /sys/devices/system/cpu/cpu*/cpufreq/cpuinfo_max_freq | sort | uniq -c | sort -k2 -n -r
  echo "glibc-hwcaps:"; /lib64/ld-linux-x86-64.so.2 --help | grep -E 'x86-64-v[234]'
  grep -c -w avx512f /proc/cpuinfo | sed 's/^/cpus with avx512f: /'
  grep -E '^(MemTotal|SwapTotal):' /proc/meminfo
  echo "swap devices:"; swapon --show=NAME,TYPE,SIZE --noheadings
  echo "block devices:"; lsblk -d -o NAME,SIZE,ROTA,TRAN,MODEL --noheadings | grep -v -E '^(zram|loop)'
  echo "root/home filesystems:"; df -h --output=target,fstype,size,avail / /home | cat
} 2>&1 | scrub > "$OUT/cpu-memory-storage.txt"

# C. Original QML repository inventory (no optional locks, no index writes) -------------
{
  echo "# captured $(date -Is)"
  G="git --no-optional-locks -C $QML"
  echo "HEAD: $($G rev-parse --short HEAD) branch: $($G rev-parse --abbrev-ref HEAD) date: $($G log -1 --format=%cI)"
  echo "tracked files: $($G ls-files | wc -l)"
  echo "tracked files per top-level entry:"; $G ls-files | awk -F/ '{print (NF>1?$1"/":$1)}' | sort | uniq -c | sort -nr
  echo "selftest-*.qml: $($G ls-files 'selftest-*.qml' | wc -l)"
  echo "QML+JS lines (tracked .qml/.js):"; $G ls-files -z '*.qml' '*.js' | xargs -0 -I{} cat "$QML/{}" | wc -l
  echo "licence files: $($G ls-files | grep -i -E '^(licen[cs]e|copying)' || echo none)"
  echo "media:"; $G ls-files 'docs/media/*' | while read -r f; do printf '  %s %s bytes\n' "$f" "$(stat -c %s "$QML/$f" 2>/dev/null || echo missing)"; done
  echo "working tree (porcelain):"; $G status --porcelain=v1
  echo "diff stat:"; $G diff --stat | tail -1
  echo "remote-tracking refs present locally:"; $G for-each-ref --format='%(refname:short) %(objectname:short)' refs/remotes
  echo "NOTE: the 'remote is 4 commits ahead (fa3fde0)' observation came from the GitHub compare API at ~21:40; its raw response was not archived and no fetch was done."
  echo "archived test logs (RESULT/PASS counts):"
  for f in docs/phase4-task6-evidence/deployed-validate.log docs/phase4-task6-evidence/deployed-ipc.log docs/phase4-task6-evidence/pipewire.log; do
    [ -f "$QML/$f" ] && printf '  %s RESULT-lines=%s PASS-lines=%s FAIL-lines=%s\n' "$f" "$(grep -c 'RESULT' "$QML/$f")" "$(grep -c 'PASS' "$QML/$f")" "$(grep -c -i 'FAIL' "$QML/$f")"
  done
} 2>&1 | scrub > "$OUT/original-repo-inventory.txt"

# D. Licences from RPM metadata (installed: rpm; not installed: dnf cache) --------------
{
  echo "# captured $(date -Is); source: rpm -q (installed) or dnf --cacheonly info (repository metadata)"
  for p in libwayland-client libxkbcommon fontconfig freetype harfbuzz pango cairo pixman fribidi systemd-libs pipewire-libs wireplumber-libs libpng libjpeg-turbo libwebp librsvg2 libarchive pam glib2 libglvnd-egl mesa-libEGL swaylock niri; do
    rpm -q --qf '%{NAME}\t%{VERSION}\tinstalled\t%{LICENSE}\n' "$p" 2>/dev/null || echo -e "$p\t-\tnot-installed"
  done
  for p in json-devel catch-devel libqalculate lunasvg-devel plutovg-devel sdbus-cpp-devel tomlplusplus-devel stb_image-devel libspng-devel nanosvg-devel utf8proc-devel libsodium; do
    lic=$(dnf --cacheonly -q info "$p" 2>/dev/null | awk -F': ' '/^License/{print $2; exit}')
    ver=$(dnf --cacheonly -q info "$p" 2>/dev/null | awk -F': ' '/^Version/{print $2; exit}')
    echo -e "$p\t${ver:--}\trepo\t${lic:-NOT-FOUND-IN-CACHE}"
  done
} 2>&1 | scrub > "$OUT/rpm-licences.txt"

# E. Noctalia snapshot size (counted only) ------------------------------------------------
if [ -n "$NOCT" ] && [ -d "$NOCT" ]; then
{
  echo "# captured $(date -Is); snapshot 16e4fbe (see noctalia-16e4fbe.tar.gz.sha256)"
  for d in src lib; do
    n=$(find "$NOCT/$d" -type f \( -name '*.cpp' -o -name '*.cc' -o -name '*.c' -o -name '*.h' -o -name '*.hpp' \) | wc -l)
    l=$(find "$NOCT/$d" -type f \( -name '*.cpp' -o -name '*.cc' -o -name '*.c' -o -name '*.h' -o -name '*.hpp' \) -print0 | xargs -0 cat | wc -l)
    echo "$d: $n C/C++ source+header files, $l lines"
  done
  echo "files named *test*.cpp: $(find "$NOCT" -type f -name '*test*.cpp' | wc -l); files named *_test.cpp or *Test.cpp: $(find "$NOCT" -type f \( -name '*_test.cpp' -o -name '*Test.cpp' \) | wc -l)"
  echo "files under any tests/ or test/ dir: $(find "$NOCT" -type f -path '*/test*/*' | wc -l)"
  echo "VERSION: $(cat "$NOCT/VERSION" 2>/dev/null)"
  echo "LICENSE first line: $(head -1 "$NOCT/LICENSE" 2>/dev/null)"
} 2>&1 | scrub > "$OUT/noctalia-size.txt"
fi

# F. swaylock readiness option (man page only; swaylock is never executed) --------------
{
  echo "# captured $(date -Is)"
  rpm -q --qf '%{NAME} %{VERSION}\n' swaylock
  m=$(rpm -qd swaylock | grep -E 'man1/swaylock\.1')
  echo "man page: $m"
  [ -n "$m" ] && zcat -f "$m" | grep -n -i -E 'ready|daemoni[sz]e|-f,' | head -20
} 2>&1 | scrub > "$OUT/swaylock-options.txt"
echo done
