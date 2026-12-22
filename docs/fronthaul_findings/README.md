# Open Fronthaul findings, December 2026

Findings from load tests of the gNB with a split 7.2 radio unit: two FDD cells, 20 MHz, 15 kHz SCS, 4T4R, DPDK, on a
server with a 6.17 PREEMPT_RT kernel. The gNB threads could run on 15 CPUs.

| Problem | Cause | Status |
|---|---|---|
| Receiver queue overflow under full downlink load | Kernel keeps trying to push a busy worker to another CPU | Main trigger fixed in `3253dc36b6`, second trigger has a workaround |
| Uplink processors stuck until a restart | Lost or misrouted uplink symbols | Fixed in `d00427733a` and `fa808421c9` |
| Random access fails although the preamble is strong | Preambles arrive 0.6 to 0.8 us early | Fixed in `66cd85d662`, the early arrival probably comes from the radio unit |
| Uplink NOK of about 6% at full uplink load | Not reproduced, probably the OLLA target | Closed, 0.005% in the last test |
| Uplink uses one layer although `max_rank` is 4 | SRS disabled, and the UE supports one layer in n25 and n66 | Explained, no change needed |
| Uplink limited to 81 Mbps | PUSCH limited to 64QAM by the configuration | 256QAM gives about 107 Mbps in n66, and 103 Mbps with SRS |

## Receiver queue overflow

### Symptoms

- Bursts of `Failed to dispatch receiver task for sector#N`, about 9000 in 2 minutes at full downlink load.
- `rx_late` and `latest_msg_us` (up to 80 ms) rise in the OFH sector metrics, and uplink symbols are missed.
- The average load is not the reason. The strand that handles the received messages was only about 39% busy.

### Cause

1. A real-time thread of the gNB waits on the CPU of a `main_pool` worker while its migration is disabled, for example
   because it holds a kernel lock.
2. The scheduler cannot move the waiting thread, so `push_rt_task()` asks the `migration/N` thread to push the running
   worker to another CPU instead.
3. `find_lock_lowest_rq()` only accepts the task at the head of the pushable list. With `CONFIG_PREEMPTION` this check
   always runs, and a running task is never in that list, so the push always fails.
4. The push is repeated until the worker sleeps: about 1400 times per 10 ms, which took about 44% of the CPU time of the
   worker. The worker falls behind, does not sleep, and the receiver queue overflows.

Steps 2 and 3 come from reading the mainline v6.17 source, not the source of the distribution kernel. The same code was in
the mainline master branch on 2026-12-19. The measurements match it: many attempts and no CPU change of the worker.

### Threads that trigger it

| Waiting thread | Why | Status |
|---|---|---|
| `io_broker_epoll` | Low real-time priority, same CPUs as the workers | Fixed in `3253dc36b6`: pinned to one CPU |
| `ws_server` | Normal thread, boosted by priority inheritance, at the periodic metrics report | Not fixed in the code, see the workaround |
| Another `main_pool` worker | Waits behind a worker with the same priority | Not fixed, rare |

A thread that can only run on one CPU is never put in the pushable list, so pinning the waiting thread avoids the problem.

The fix needed two changes. The epoll IO broker ignored the CPU mask of its configuration, and that mask is empty when
`main_pool_cpus` is not configured. The gNB now uses the last CPU of `main_pool_cpus`, or the last CPU available to the
process. The other applications apply the configured mask but do not select a single CPU.

### Results at full downlink load

| Test | Duration | Dropped messages |
|---|---|---|
| Before | 2 min | 9270 |
| `io_broker_epoll` pinned (`3253dc36b6`) | 23 min | 488 |
| Same, later run | 20 min | 1668 (1393 with `ws_server` waiting, 275 with a worker waiting) |
| `ws_server` pinned too | 21 min | 0 |

The last run also had no late messages and no missed uplink symbols. No worker waited behind another worker in that run, but
the pinning does not prevent it, so that case can still occur.

### Workaround for `ws_server`

It is lost when the gNB restarts. Use a CPU of the gNB, here 16:

```bash
TID=$(ps -L -o tid=,comm= -p "$(pgrep -x gnb)" | awk '$2=="ws_server"{print $1}')
sudo taskset -cp 16 "$TID"
```

### If it has to be continued

- Pin `ws_server` in `apps/services/remote_control/remote_server.cpp`. The thread is created without a CPU mask.
- Run each `main_pool` worker on its own CPU. This needs a test of its own, as `ru_timing` and the `ru_txrx` threads
  preempt the workers.
- Report the push problem to the kernel developers.

### Ruled out

Long preemptions of the worker, `ru_timing` and `ru_txrx`, SMIs, changes of the CPU clock, virtualization, and the average
load of the strand.

### Trace scripts

Both only read scheduler events, need root and bpftrace, and refuse to start without downlink load. They expect the gNB log
in `/tmp/gnb.log` with the OFH metrics enabled. The CPU numbers in them are those of the test server.

- `run_window.sh`: splits the time of each gNB thread into running, preempted and asleep, per 10 ms.
- `run_head.sh`: names the thread that waits while the kernel tries to push a worker. `rt_head.bt` contains structure
  offsets that are only valid for kernel 6.17.0-1013-realtime. Read them from the BTF data for another kernel.

## Stuck uplink processors

An uplink processor that received a part of the symbols of a slot waited for the rest without a timeout. The processor pool
also stored the symbol routing of a slot before it knew that the processor accepted it, so a rejected slot redirected late
symbols of an older slot. Each stuck processor then rejected its slots with `UL processor is busy` until a restart, which
lost HARQ feedback (26% to 31% downlink NOK) and PRACH occasions. After the fix the downlink NOK was 0.01% to 0.31%.

## Early PRACH preambles

The preambles arrived 0.57 to 0.82 us early, and the detector started its window at zero delay. In a replay of captured IQ
data it detected 1 of 525 preambles before the fix and 525 of 525 after it.

### Where the early arrival comes from

The offset is most likely inside the radio unit, between its PRACH path and its data path. The internal cause is unknown.

| Signal | Arrival relative to the expected time |
|---|---|
| PRACH format 0, measured on IQ data | 0.76 us early (median) |
| PUSCH and PUCCH after random access, before any timing correction | about 0.8 to 1.3 us late |

- The second row comes from the first timing advance command after random access, which was 32 or 33 in 520 of 523
  attaches. The two rows come from different attaches.
- The two paths differ by about 1.9 us. The radio unit is configured with an `ul-fft-sampling-offset` of 8 Ts for the data
  endpoints and 0 for the PRACH endpoints, which explains only 0.26 us. About 1.6 us remain unexplained.
- The gNB sends a C-plane `timeOffset` of 3168 Ts, which is the length of the cyclic prefix of format 0 and correct.

### Test of the sampling offset of the radio unit

The `ul-fft-sampling-offset` of the four n25 PRACH endpoints was changed from 0 to 48 Ts, with the carriers inactive during
the change. This should delay the preambles by 1.56 us. The radio unit accepted the value and returned it when read back.

The IQ data shifted in software shows what the fixed detector reports in each case:

| Case | Preambles | Reported as 0.00 us | Median detection metric |
|---|---|---|---|
| Simulated, no shift | 525 | 100% | 33 |
| Simulated, 1.56 us later | 525 | 43% | 33 |
| Simulated, 1.56 us earlier | 525 | 100% of the 517 detected | 8 |
| Measured with 48 Ts | 9 | 100% | 32 |

The measurement matches the case without a shift, so the radio unit does not seem to apply the value to PRACH. The sample is
small, and a restart of the radio unit after the change was not tested. The value was set back to 0.

The gNB fix handles the early arrival: all 9 strong preambles of the test were detected.

## Uplink NOK at full uplink load

About 6% NOK was seen once at about 75 Mbps and MCS 27. The log of that test is gone, and the problem did not come back:

| Test | Throughput | PUSCH SNR | NOK |
|---|---|---|---|
| 124 s at MCS 28 | 80 to 82 Mbps | 25 dB | 0.00% |
| 199 s at MCS 28 (`3253dc36b6`) | 81.3 Mbps | 25.2 dB | 0.005% (9 of 198911 blocks) |

With small grants the NOK was 0.00% to 0.11% at 25 to 30 dB and 1.9% to 2.7% at 20 to 25 dB. The configuration sets
`olla_target_bler` to 0.1 for the PUSCH, which accepts up to about 10% NOK at a marginal SNR. This probably explains the
6%, but it is not proven.

## Uplink with one layer

The scheduler selects the number of uplink layers from SRS measurements. SRS is disabled by default, and without it
`ue_channel_state_manager::get_nof_ul_layers()` always returns 1, whatever `max_rank` is.

With `srs: type_enabled: periodic` in `cell_cfg` the gNB received the SRS on the FDD cell (`srs_ta` has a value), but the
uplink stayed at one layer. The capability of the UE gives the reason: for both n25 and n66 `maxNumberMIMO-LayersCB-PUSCH`
is `oneLayer` and `maxNumberSRS-Ports-PerResource` is `n1`. The gNB then configures `maxRank` 1 and one SRS port. Set
`rrc_level: debug` to see the capability in the gNB log.

Without a second layer, SRS only costs capacity. At full uplink load in n66 the throughput was 77.8 Mbps with SRS and
81.3 Mbps without it, both at MCS 28 (short samples of 15 s and 6 s).

To get uplink MIMO, enable SRS and use a UE and band for which the capability reports at least two layers and two SRS ports.
The gNB only reads these values from band combinations with a single band entry. It skips carrier aggregation combinations.

The gNB only asks the UE for the band of the serving cell, and the core network can return a stored capability at the next
attach. From the code, a capability stored in one band may therefore lack the layers of another band, and the gNB then uses
one layer. This was not tested.

## Uplink 256QAM

With one layer and 64QAM the uplink already used the highest MCS. The UE supports 256QAM in the uplink, so `mcs_table` of the
PUSCH was changed from `qam64` to `qam256`. Full uplink load in n66, one layer, SRS disabled:

| `mcs_table` | Median throughput | Maximum | MCS | PUSCH SNR | NOK |
|---|---|---|---|---|---|
| `qam64` | 81.3 Mbps | 81.3 Mbps | 28 | 25.8 dB | about 0% |
| `qam256` | 107.0 Mbps | 109.0 Mbps | 26 to 27 | 27.1 dB | 2.6% |

The `qam64` row is a sample of 6 s, the `qam256` row covers 162 s. With 256QAM the outer loop link adaptation reached its
limit of 5 dB (`olla_max_snr_offset`).

Both cells with 256QAM and periodic SRS enabled, full uplink load, one layer:

| Cell | Duration | Median throughput | MCS | PUSCH SNR | NOK |
|---|---|---|---|---|---|
| n66 | 408 s | 103.0 Mbps | 26 to 27 | 27.1 dB | 1.7% |
| n25 | 263 s | 90.7 Mbps | 26 | 25.9 dB | 9.3% |

The NOK in n25 is close to the configured `olla_target_bler` of 0.1. No uplink symbols were missed in n25 during the test,
so the fronthaul is not the reason. With SRS enabled, n66 missed about one uplink symbol per second, only symbol 13, with no
visible effect on the throughput. No symbols were missed in a 402 s uplink test in n25 with 64QAM and without SRS.

The n66 test also had one receiver queue overflow of 46 ms (1605 dropped messages), although `io_broker_epoll` and
`ws_server` were pinned. The waiting thread was not traced. A worker waiting behind another worker is the remaining known
trigger.
