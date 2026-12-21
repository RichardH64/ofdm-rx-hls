# Run 2 report: M2 CP removal + 64-point FFT (baseline)

Build command (run from `hls/`; from tcsh after `module load /home/shared/modules/xilinx`):

    env HLS_MODULE=m2_fft HLS_STEPS="csim csynth" vitis-run --mode hls --tcl run_hls.tcl

Full log: `hls/logs/m2_run.log`. Synthesis report: `hls/proj_m2_fft/sol1/syn/report/m2_fft_csynth.rpt`.

## 1. Files created or changed

Created: `hls/m2_fft/m2_fft.h`, `m2_fft.cpp`, `tb_m2_fft.cpp`, `REPORT.md`.
Unchanged: `ofdm_types.h`, `tb_utils.h`, `run_hls.tcl`, `ofdm_tables.h` (no Run 1 file needed extending).

## 2. C simulation (DATA_W = 16)

```
PASS clean         rel_err=-76.4 dB  out=256/256
PASS multipath     rel_err=-71.1 dB  out=256/256
PASS cfo           rel_err=-73.2 dB  out=256/256
PASS cfo_negative  rel_err=-79.3 dB  out=256/256
PASS cfo_bypass    rel_err=-74.9 dB  out=256/256
TEST PASSED
```

Criterion: rel. error < -30 dB and 256 output values (4 symbols x 64), input fully consumed. Input is the Python `m1_out`.

## 3. Synthesis (Vitis HLS 2026.1, xc7z020clg400-1, 10 ns)

Estimated clock 7.231 ns (uncertainty 2.70 ns).

| Loop | Target II | Achieved II | Depth | Module latency |
|---|---|---|---|---|
| `load` | 1 | 1 | 2 | 82 |
| `stages_butterflies` (`stages` flattened into `butterflies`, 6 x 32 = 192 iters) | 1 | 1 | 9 | 201 |
| `store` | 1 | 1 | 2 | 66 |

The `SYMBOLS` loop (not pipelined) has `#pragma HLS LOOP_TRIPCOUNT min=2 max=17` (1 + num_sym, num_sym 1 to 16). Its iteration latency is 355 cycles per symbol.

Module latency (from the report): **711 to 6,036 cycles** (7.110 us to 60.360 us); interval 712 to 6,037. The `SYMBOLS` row shows 710 to 6,035 for 2 ~ 17 iterations. Tripcount only affects the report's estimate; it does not change the hardware.

| DSP | LUT | FF | BRAM_18K |
|---|---|---|---|
| 4 | 6,219 (11%) | 3,779 (3%) | 0 |

**What limits the butterfly II (baseline finding).** Nothing: II = 1 was reached, not the II = 2 that `plans/modules.md` expects. Vitis HLS logged
`HLS 214-270: Inferring pragma 'array_partition type=complete dim=1' for array 're'/'im' due to pipeline pragma`, so the 64-entry arrays were
implemented as registers (Register 2,633 FF; Multiplexer 1,203 LUT; no BRAM), which gives unlimited ports. The "dual-port BRAM limits II to 2" scenario
therefore did not occur, even though I wrote no partition pragma. The cost is the area: 64:1 read muxes and write-enable logic around 2 x 64 x 20-bit registers
(most of the 3,958 LUT in the butterfly pipeline). The II = 2 case would only appear if the arrays were forced to RAM (e.g. `BIND_STORAGE`). That is something to
compare in Milestone 11.
Per symbol the module needs about 82 + 201 + 66 = 349 cycles (plan: about 336 at II = 1).

## 4. Assumptions the plans did not settle

- Twiddle index for stage `st`, butterfly `b`: `k = b mod 2^st`, `i = (b >> st) << (st+1) + k`, `j = i + 2^st`, `tw = k << (5 - st)`. Verified by C sim.
- Scaling by 1/2 is an arithmetic shift of the stage output (`>> 1` on `fft_t`, round per the `AP_RND` type), applied after the add/sub of stages 0, 2, 4.
- `store` converts `fft_t` to `data_t` with round and saturate; saturation is by design.
- The testbench clips the reference to the `data_t` range before comparing (as for M3 in the prompt). Not needed in any case here, and applied for consistency.
- `SYMBOLS` and `stages` loops are not pipelined; HLS flattened `stages` + `butterflies`.
- No `DATA_W` sweep was run in this run.

## 5. Differences from `plans/modules.md`

- Loop names: `stages` and `butterflies` are separate labels in the code, but HLS reports them merged as `stages_butterflies`.
- Butterfly II = 1 rather than the expected 2 (see Section 3); the cause is HLS's automatic complete partitioning of `re`/`im`, not a code change.
- No FFT `load` / `fft64` / `store` function split: all three phases are labelled loops inside `m2_fft`.

## 6. Open questions

- Milestone 11 will compare both variants: the current register-based design (auto complete partition, II = 1) and a RAM-bound variant (`BIND_STORAGE` or partitioning off). The RAM variant is not built in Run 2.
- Copying synthesis reports into `results/` is done by the user, not by Claude. Reports stay under `hls/proj_m2_fft/` and the log in `hls/logs/m2_run.log`.

## Notes

- There is no wrapper script in the repo and none is needed for the build: the command above is the whole build. While working in Claude Code's Bash tool, running that command inline exited silently with no output and no project (cause not found; `--version` worked). I got the build to run by putting the same command in a temporary bash script, which I have since deleted. I have not tried the command from tcsh myself, so I cannot confirm it works there.
- The numbers above come from the rerun after adding `LOOP_TRIPCOUNT` (C sim again 5/5 PASS, `TEST PASSED`; resources and II unchanged).
- Nothing was committed.
