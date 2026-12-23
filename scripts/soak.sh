#!/usr/bin/env bash
# Long-running soak of the status popup under a display: fast mock events plus random pointer, wheel and click input.
# Samples RSS, CPU and threads every 10 s. Usage: scripts/soak.sh <build-dir> [seconds] [events-per-second]
set -eu
B=${1:?build dir}; DUR=${2:-180}; RATE=${3:-200}
command -v xdotool >/dev/null || { echo "xdotool required"; exit 2; }
"$B/examples/status_popup" --rate "$RATE" --events 20000 & PID=$!
trap 'kill $PID 2>/dev/null' EXIT
sleep 2
WID=$(xdotool search --name "Agent Guard" | head -1)
echo "t_s,rss_kb,hwm_kb,cpu_ticks,threads"
T=0
while [ $T -lt "$DUR" ]; do
  i=0
  while [ $i -lt 40 ]; do
    xdotool mousemove --window "$WID" $(( (RANDOM % 360) + 10 )) $(( (RANDOM % 520) + 20 )) 2>/dev/null || true
    [ $((i % 8)) -eq 0 ] && xdotool click --window "$WID" $(( (RANDOM % 2) + 4 )) 2>/dev/null || true  # wheel
    [ $((i % 13)) -eq 0 ] && xdotool click --window "$WID" 1 2>/dev/null || true
    i=$((i + 1)); sleep 0.25
  done
  T=$((T + 10))
  set -- $(cat /proc/$PID/stat | cut -d' ' -f14,15)
  echo "$T,$(awk '/VmRSS/{print $2}' /proc/$PID/status),$(awk '/VmHWM/{print $2}' /proc/$PID/status),$(( $1 + $2 )),$(awk '/Threads/{print $2}' /proc/$PID/status)"
done
