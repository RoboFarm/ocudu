#!/bin/bash
# Read-only trace: where does the strand worker's time go during a receiver queue stall?
# Usage: sudo ./run_window.sh [seconds]     (FORCE=1 skips the DL load check)
D=${1:-120}
LOG=/tmp/gnb.log
DIR=$(cd "$(dirname "$0")" && pwd)
[ "$(id -u)" = 0 ] || { echo "Run with sudo."; exit 1; }

rx() { grep -a 'OFH sector#0 metrics' "$LOG" | tail -n 1 | grep -o 'rx_total=[0-9]*' | cut -d= -f2; }
drops() { grep -ac 'Failed to dispatch receiver task' "$LOG"; }

R=$(rx)
if [ "${R:-0}" -lt 150000 ] && [ "$FORCE" != 1 ]; then
  echo "NOT STARTED: sector#0 rx_total=${R:-none}/s, need a loaded cell (about 224000 with 4 UL ports, 20 MHz). Start full-buffer DL first."
  exit 1
fi

TAG=$(date -u +%Y%m%dT%H%M%SZ)
OUT=$DIR/rt_window_$TAG.txt
HW=$DIR/rt_window_${TAG}_hw.csv
D0=$(drops)
{
  echo "start_utc $(date -u +%FT%T.%6N)"
  echo "mono_to_utc_offset_s $(python3 -c 'import time; print("%.6f" % (time.time()-time.monotonic()))')"
  echo "rx_total_start $R"
} > "$OUT"
echo "DL load OK (rx_total=$R/s). Tracing for $D s ..."
# Tracers stay off the gNB CPUs (2-16 here, adapt to the server). perf reads SMI count and clock counters once per second.
taskset -c 17-19 perf stat -a -A -C 2-16 -I 1000 -x, -e msr/smi/,msr/aperf/,msr/mperf/ -o "$HW" -- sleep "$D" &
PERF=$!
BPFTRACE_MAX_MAP_KEYS=32768 taskset -c 17-19 bpftrace "$DIR/rt_window.bt" "$D" >> "$OUT" 2>&1
RC=$?
wait "$PERF"; PRC=$?
R1=$(rx); D1=$(drops)
{
  echo "stop_utc $(date -u +%FT%T.%6N)"
  echo "rx_total_stop $R1"
  echo "dispatch_failures $((D1 - D0))"
  echo "bpftrace_rc $RC perf_rc $PRC"
} >> "$OUT"
chmod 644 "$OUT" "$HW"
echo "bpftrace / perf exit code: $RC / $PRC"
echo "Busy windows stored: $(grep -c '^@EV_WIN' "$OUT")"
echo "Dispatch failures:   $((D1 - D0)) during the trace"
echo "rx_total at end:     $R1/s"
echo "Output:              $OUT"
[ "$RC" = 0 ] && grep -q '^@windows' "$OUT" || { echo "TRACE DID NOT WORK, last lines:"; tail -n 8 "$OUT"; }
