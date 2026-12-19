#!/bin/bash
# Read-only trace: which thread triggers the migration/N storm during an uplink stall?
# Usage: sudo ./run_head.sh [seconds]     (FORCE=1 skips the DL load check)
D=${1:-1200}
LOG=/tmp/gnb.log
DIR=$(cd "$(dirname "$0")" && pwd)
[ "$(uname -r)" = 6.17.0-1013-realtime ] || { echo "Kernel changed, the struct offsets in rt_head.bt must be updated."; exit 1; }
[ "$(id -u)" = 0 ] || { echo "Run with sudo."; exit 1; }

rx() { grep -a 'OFH sector#0 metrics' "$LOG" | tail -n 1 | grep -o 'rx_total=[0-9]*' | cut -d= -f2; }
# Both counters only use log lines written since $T0 and also read gnb.1.log, as the log can rotate during the trace.
since() { for f in /tmp/gnb.1.log "$LOG"; do [ "$f" -nt "$REF" ] && awk -v t="$T0" 'substr($1,1,26) >= t && (/Failed to dispatch receiver task/ || /OFH sector#0 metrics/)' "$f"; done; }

R=$(rx)
if [ "${R:-0}" -lt 150000 ] && [ "$FORCE" != 1 ]; then
  echo "NOT STARTED: sector#0 rx_total=${R:-none}/s, need a loaded cell (about 224000 with 4 UL ports, 20 MHz). Start full-buffer DL first."
  exit 1
fi

TAG=$(date -u +%Y%m%dT%H%M%SZ)
OUT=$DIR/rt_head_$TAG.txt
T0=$(date -u +%FT%T.%6N); REF=$(mktemp)
{
  echo "start_utc $(date -u +%FT%T.%6N)"
  echo "mono_to_utc_offset_s $(python3 -c 'import time; print("%.6f" % (time.time()-time.monotonic()))')"
  echo "rx_total_start $R"
} > "$OUT"
echo "DL load OK (rx_total=$R/s). Tracing for $D s ..."
BPFTRACE_MAX_MAP_KEYS=32768 taskset -c 17-19 bpftrace "$DIR/rt_head.bt" "$D" >> "$OUT" 2>&1
RC=$?
R1=$(rx); sleep 1; SEL=$(mktemp); since > "$SEL"
DR=$(grep -ac 'Failed to dispatch receiver task' "$SEL")
ST=$(grep -aoE 'rx_late=[0-9]+' "$SEL" | awk -F= '$2>500{n++} END{print n+0}')
rm -f "$SEL" "$REF"
{
  echo "stop_utc $(date -u +%FT%T.%6N)"
  echo "rx_total_stop $R1"
  echo "dispatch_failures $DR"
  echo "stalled_seconds $ST"
  echo "bpftrace_rc $RC"
} >> "$OUT"
chmod 644 "$OUT"
echo "bpftrace exit code:   $RC"
echo "Storm windows:       $(grep -c '^@EV_STORM' "$OUT")"
echo "Waiting threads seen:"; grep '^@EV_HEAD' "$OUT" | awk -F', ' '{print "   " $5 " (tid " $6 ", prio " $7 ", normal prio " $8 ")"}' | sort | uniq -c
echo "Dispatch failures:   $DR during the trace"
echo "Seconds with uplink stalls: $ST"
echo "rx_total at end:     $R1/s"
echo "Output:              $OUT"
[ "$RC" = 0 ] && grep -q '^Attaching' "$OUT" || { echo "TRACE DID NOT WORK, last lines:"; tail -n 8 "$OUT"; }
