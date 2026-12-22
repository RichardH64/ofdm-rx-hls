# Run 4 report: M4 16-QAM demapper + bit packer

Build command (from `hls/`, after `module load /home/shared/modules/xilinx`):

    export HLS_MODULE=m4_demap HLS_STEPS="csim csynth"; vitis-run --mode hls --tcl run_hls.tcl

Log: `hls/logs/m4_run.log`. Report: `hls/proj_m4_demap/sol1/syn/report/m4_demap_csynth.rpt`.

## 1. Files

Created: `m4_demap.h`, `m4_demap.cpp`, `tb_m4_demap.cpp`, this report.

## 2. C simulation (DATA_W = 16, input = Python `m3_out`, reference = `m4_out`)

```
PASS clean         bad_nibbles=0 near_threshold_flips=0  out=24/24
PASS multipath     bad_nibbles=0 near_threshold_flips=0  out=24/24
PASS cfo           bad_nibbles=0 near_threshold_flips=0  out=24/24
PASS cfo_negative  bad_nibbles=0 near_threshold_flips=0  out=24/24
PASS cfo_bypass    bad_nibbles=0 near_threshold_flips=0  out=24/24
TEST PASSED
```

## 3. Synthesis (Vitis HLS 2026.1, xc7z020clg400-1, 10 ns)

| Loop | Target II | Achieved II | Iteration latency | Loop latency |
|---|---|---|---|---|
| `demap` | 1 | 1 | 3 | 65 to 1025 |

Module latency 67 to 1027 cycles (num_sym 1 to 16). Estimated clock 6.532 ns.
DSP 0, LUT 257, FF 74, BRAM_18K 0.

## 4. Assumptions

- The threshold 2/sqrt(10) is truncated (not rounded) to the `data_t` grid. For any `data_t` value v,
  `|v| > floor(T)` is then exactly `|v| > T`, so M4 adds no error of its own.
  `|v| > T` is coded as `v > T || v < -T` (no negation of -8).
- The testbench excuses a differing bit only if the input is within one `data_t` step of the threshold
  that decides that bit (0 for sign bits, 2/sqrt(10) for outer-level bits). None occurred at DATA_W = 16.
  Narrower widths were not run.

## 5. Differences from `plans/modules.md`

None.

## 6. Open questions

None specific to M4.
