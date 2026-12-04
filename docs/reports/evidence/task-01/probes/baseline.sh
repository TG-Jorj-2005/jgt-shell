#!/bin/bash
# Read-only /proc sampling of a running process tree. Usage: baseline.sh <pid> <seconds>
pid=$1; secs=${2:-60}; hz=$(getconf CLK_TCK)
tree() { local p=$1; echo $p; for c in $(cat /proc/$p/task/*/children 2>/dev/null); do tree $c; done; }
snap() { # utime+stime ticks, voluntary+nonvoluntary ctx switches for the whole tree
  local t=0 v=0 n=0
  for p in $(tree $pid); do
    read -r -a f < <(sed -E 's/^.*\) //' /proc/$p/stat 2>/dev/null)
    t=$((t + ${f[11]:-0} + ${f[12]:-0}))
    for tk in /proc/$p/task/*; do
      v=$((v + $(awk '/^voluntary_ctxt_switches/{print $2}' $tk/status 2>/dev/null || echo 0)))
      n=$((n + $(awk '/^nonvoluntary_ctxt_switches/{print $2}' $tk/status 2>/dev/null || echo 0)))
    done
  done
  echo "$t $v $n"
}
echo "pid=$pid comm=$(cat /proc/$pid/comm) cmdline=$(tr '\0' ' ' < /proc/$pid/cmdline)"
echo "tree: $(for p in $(tree $pid); do printf '%s(%s) ' $p $(cat /proc/$p/comm); done)"
for p in $(tree $pid); do
  printf '%-7s %-16s ' $p "$(cat /proc/$p/comm)"
  grep -E '^(VmRSS|RssAnon|RssFile|RssShmem|VmSwap|Threads)' /proc/$p/status | awk '{printf "%s %s %s  ", $1, $2, $3}'
  printf 'Pss_kB %s  fds %s\n' "$(awk '/^Pss:/{print $2}' /proc/$p/smaps_rollup)" "$(ls /proc/$p/fd | wc -l)"
done
echo "--- DRM fdinfo (main pid)"
for fi in /proc/$pid/fdinfo/*; do
  if grep -q '^drm-driver' $fi 2>/dev/null; then grep -E '^drm-(driver|pdev|client-id|total-|resident-|engine-render|memory-)' $fi | tr '\n' ' '; echo; fi
done | sort -u | head -6
a=($(snap)); t0=$(date +%s.%N); sleep "$secs"; b=($(snap)); t1=$(date +%s.%N)
python3 -I -c "
dt=$t1-$t0; ticks=${b[0]}-${a[0]}; hz=$hz
print(f'window {dt:.1f}s  cpu {100*ticks/hz/dt:.3f}% of one core  ticks {ticks}')
print(f'ctx switches/s: voluntary {(${b[1]}-${a[1]})/dt:.2f}  nonvoluntary {(${b[2]}-${a[2]})/dt:.2f}')"
