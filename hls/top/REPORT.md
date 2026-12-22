# Run 4 report: top level `ofdm_rx` and full chain

**C sim, synthesis and RTL co-simulation all pass on the 5 cases.** M2 limits throughput.
M1, M2 and M3 were not changed.

Build command (from `hls/`, after `module load /home/shared/modules/xilinx`):

    export HLS_MODULE=top HLS_STEPS="csim csynth cosim"; vitis-run --mode hls --tcl run_hls.tcl

(Before that, the same command with `HLS_STEPS="csim csynth"` was run once.)
Logs: `hls/logs/top_cosim.log` (full run), `hls/logs/top_run.log` (csim + csynth only).
Reports, under `hls/proj_top/sol1/`: `syn/report/csynth.rpt`, `syn/report/ofdm_rx_csynth.rpt`,
`sim/report/ofdm_rx_cosim.rpt`, `sim/report/verilog/result.transaction.rpt`.

## 1. Files created or changed

Created: `hls/top/ofdm_rx.h`, `ofdm_rx.cpp`, `tb_ofdm_rx.cpp`, this report; `hls/m4_demap/` (see its report).
Changed: none. `run_hls.tcl` already had the `top` module.

## 2. C simulation and co-simulation

C sim (DATA_W = 16):

```
PASS clean         words=24/24 tlast_keep_strb=ok eps_hat=-0.001918 eps_err=1.30e-05 bit_errors=0 (float 0, limit 3.84)
PASS multipath     words=24/24 tlast_keep_strb=ok eps_hat=0.000025 eps_err=4.74e-05 bit_errors=13 (float 13, limit 16.84)
PASS cfo           words=24/24 tlast_keep_strb=ok eps_hat=0.227252 eps_err=2.97e-05 bit_errors=10 (float 10, limit 13.84)
PASS cfo_negative  words=24/24 tlast_keep_strb=ok eps_hat=-0.416254 eps_err=1.14e-05 bit_errors=1 (float 1, limit 4.84)
PASS cfo_bypass    words=24/24 tlast_keep_strb=ok eps_hat=0.229175 eps_err=7.22e-06 bit_errors=401 (float 401, limit 404.84)
TEST PASSED
```

Co-simulation (Verilog, XSIM): the post-check on the RTL outputs printed the same five PASS lines and

```
TEST PASSED
INFO: [COSIM 212-1000] *** C/RTL co-simulation finished: PASS ***
```

Measured cycles at 100 MHz (num_sym = 3 in every case):

| Transaction | Case | Latency | Interval (to next start) |
|---|---|---|---|
| 0 | clean | 1523 | 1534 |
| 1 | multipath | 1523 | 1534 |
| 2 | cfo | 1523 | 1534 |
| 3 | cfo_negative | 1523 | 1537 |
| 4 | cfo_bypass | 1523 | none (last) |

Total execution time: 7662 cycles.

Not covered by this co-simulation: num_sym other than 3, output back-pressure or input gaps chosen
on purpose, and overlapping frames (the testbench starts each frame after the previous one is done).

## 3. Synthesis (Vitis HLS 2026.1, xc7z020clg400-1, 10 ns)

Estimated clock 7.268 ns (uncertainty 2.70 ns, slack 0.03 ns, Fmax 137.59 MHz).
These are HLS estimates; Vivado synthesis and place-and-route were not run.

Loops (from the top-level build; all reach the target II = 1):

| Process | Loop | II | Iteration latency | Module latency (cycles, max) |
|---|---|---|---|---|
| unpack | `unpack_loop` | 1 | 2 | 1444 |
| M1 | `PREAMBLE` / `DEROTATE` | 1 / 1 | 5 / 15 (summary table; log depth 16) | 1471 |
| M2 | `load` / `stages_butterflies` / `store` | 1 / 1 / 1 | 2 / 9 / 3 | 6053 |
| M3 | `training` / `symbols_data` | 1 / 1 | 57 / 7 | 1155 |
| M4 | `demap` | 1 | 3 | 1029 |
| pack | `pack_loop` | 1 | 2 | 133 |

Top: latency 6078, interval 6054 (worst case, num_sym = 16, from the trip counts).

### Total resources against the Zynq-7020

| Resource | Full IP | Available | Used |
|---|---|---|---|
| LUT | 22,359 | 53,200 | 42% |
| FF | 17,696 | 106,400 | 16% |
| DSP | 20 | 220 | 9% |
| BRAM_18K | 8 | 280 | 2% |

(`ofdm_rx_csynth.rpt` gives 22,357 LUT in its utilization table and 22,359 in the summary.)

| Instance | LUT | FF | DSP | BRAM_18K |
|---|---|---|---|---|
| unpack | 250 | 71 | 0 | 0 |
| M1 | 8,658 | 3,043 | 6 | 0 |
| M2 | 6,249 | 3,747 | 4 | 0 |
| M3 | 5,614 | 9,135 | 10 | 2 |
| M4 | 311 | 144 | 0 | 0 |
| pack | 298 | 178 | 0 | 0 |
| AXI4-Lite (`ctrl_s_axi`) | 154 | 111 | 0 | 0 |
| entry_proc | 29 | 3 | 0 | 0 |
| FIFOs (data and scalar) | 762 | 1,262 | 0 | 6 |

The 6 FIFO BRAM_18K are `s_cfo`, `s_fft` and `s_eq` (2 each).

### What limits throughput: M2

| Stage | Cycles per 80-sample symbol (steady state) |
|---|---|
| unpack, M1 | 80 (one per sample) |
| **M2** | **356** (`SYMBOLS` iteration latency; load 82 + butterflies 201 + store 67, plus loop overhead) |
| M3, M4 | 64 data values |
| pack | 8 words |

M2 takes 4.45 cycles per input sample, so at 100 MHz it sustains about 22.5 MS/s; every other stage
can take about one sample per clock. Its load, butterflies and store run one after another, so M1
stalls once `s_cfo` fills. For the measured num_sym = 3 frame, 4 symbols x 356 = 1424 of the 1534
cycle interval are M2's. That is 768 bits per 15.34 us, about 50 Mbit/s for back-to-back frames.
Overlapping M2's three loops (about 201 cycles per symbol, milestone 11) is the first thing to try.

## 4. Assumptions the plans did not settle

- `unpack` reads each 16-bit half as `ap_fixed<16,4>` whatever `DATA_W` is, then converts to `data_t`.
- TLAST on `s_axis` is ignored (as `modules.md` says); frame length comes from `num_sym` only.
- `num_sym` outside 1 to 16 is not checked in hardware.
- `LOOP_TRIPCOUNT` on the `unpack` and `pack` loops (240 to 1440 and 8 to 128).
- The testbench also requires TKEEP and TSTRB to be all ones and the input stream to be fully consumed.
- The testbench quantizes `rx_in.txt` to `ap_fixed<16,4>` with round and saturate to form the beats.
- Bit-error limit: float `bit_errors` + max(2, 0.005 x 768) = float + 3.84.

## 5. Differences from `plans/modules.md`

- None in interfaces, FIFO depths or behavior.
- HLS adds an `entry_proc` process and small FIFOs for `num_sym` and `cfo_bypass`, not listed in the plan.
- M1 keeps its `axis` / `ap_none` interface pragmas; they caused no error or warning inside DATAFLOW.
- Numbers to update in the plan: M2 measures 356 cycles per `SYMBOLS` iteration here (plan: 355), and
  LUT / FF in the top-level build differ slightly from the standalone M1 and M3 numbers.
- `modules.md` cites reports in `results/hls/`. I created nothing there, since this run may only
  create files under `hls/`.

## 6. Warnings and open questions

Warnings in the log:
- `HLS 200-1450`: M1 both feeds M2 and writes `eps_hat` to the caller, which "may lead to lower
  throughput". No effect was measured here (one frame at a time). If frames are ever overlapped
  (`ap_ctrl_chain`, auto-restart), check this again.
- `HLS 200-1946` (M2 `DEPENDENCE` pragma and loop flattening): also present in M2's standalone run.
  The RTL co-simulation passes with it.

Questions and answers:
1. Should the next co-simulation add num_sym = 1 and 16?
   **Yes.** num_sym = 1 and 16 will be tested in the next run with new vectors.
2. Does the PS need back-to-back frames without waiting for `ap_done`?
   **No**, this is not required. See the limitation below.
3. Should `results/hls/` get copies of the M4 and top reports?
   The user copies reports into `results/`.

Limitations:
- Back-to-back frames without waiting for `ap_done` are not supported as a requirement: the design and
  tests assume the PS starts a frame only after the previous one is done. Overlapping frames were not tested.
