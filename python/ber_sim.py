"""
Floating-point BER vs. SNR for the reference receiver, CFO correction on and
off. This is the baseline the fixed-point HLS receiver is compared against.

Usage:
    python ber_sim.py [--frames 200] [--cfo 0.23] [--out ../results]
"""

import argparse
import os

import numpy as np
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

import ofdm_model as m


def run(snr_db, cfo, bypass, frames, num_sym, seed):
    rng = np.random.default_rng(seed)
    errors = total = 0
    for _ in range(frames):
        x, bits = m.build_frame(num_sym, rng)
        h = m.random_channel(rng, 4)
        y = m.apply_channel(x, h, cfo, snr_db, rng)
        rx = m.receive(y, cfo_bypass=bypass)
        total += bits.size
        errors += int(np.sum(rx["bits"] != bits))
    return errors / total


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--frames", type=int, default=600)
    ap.add_argument("--num-sym", type=int, default=m.NUM_SYM_DEFAULT)
    ap.add_argument("--cfo", type=float, default=0.23)
    ap.add_argument("--out", default=os.path.join("..", "results"))
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)

    snrs = np.arange(0, 31, 3)
    curves = {
        "No CFO (reference)": (0.0, False),
        f"CFO {args.cfo}, corrected": (args.cfo, False),
        f"CFO {args.cfo}, bypass": (args.cfo, True),
    }
    lines = ["snr_db," + ",".join(curves)]
    results = {k: [] for k in curves}
    for s in snrs:
        row = [f"{s}"]
        for k, (cfo, bypass) in curves.items():
            ber = run(s, cfo, bypass, args.frames, args.num_sym, seed=int(s))
            results[k].append(ber)
            row.append(f"{ber:.3e}")
        lines.append(",".join(row))
        print(lines[-1])

    with open(os.path.join(args.out, "ber_float.csv"), "w") as f:
        f.write("\n".join(lines) + "\n")

    plt.figure(figsize=(7, 4.5))
    for k, v in results.items():
        v = np.maximum(np.array(v), 1e-6)
        plt.semilogy(snrs, v, marker="o", label=k)
    plt.xlabel("SNR (dB)")
    plt.ylabel("Bit error rate")
    plt.title(f"Float reference receiver, 16-QAM, 4-tap channel, {args.num_sym} data symbols")
    plt.grid(True, which="both", alpha=0.3)
    plt.ylim(1e-6, 1)
    plt.legend()
    plt.tight_layout()
    plt.savefig(os.path.join(args.out, "ber_float.png"), dpi=150)


if __name__ == "__main__":
    main()
