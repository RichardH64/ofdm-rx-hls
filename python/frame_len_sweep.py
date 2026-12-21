"""
Why short frames: BER vs. number of data symbols per frame, with CFO.

The CFO estimate from the preamble is never exact. The residual offset keeps
rotating the constellation, and the rotation grows with every symbol after
the training symbol. Longer frames therefore lose more. This sweep shows how
fast, to justify the frame length used by the IP (no pilot tracking).

Usage:
    python frame_len_sweep.py [--snr 20 25] [--cfo 0.23] [--frames 400]
"""

import argparse
import os

import numpy as np
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

import ofdm_model as m


def ber_per_position(num_sym, snr, cfo, frames, seed):
    """BER of each data-symbol position in the frame."""
    rng = np.random.default_rng(seed)
    err = np.zeros(num_sym)
    for _ in range(frames):
        x, bits = m.build_frame(num_sym, rng)
        y = m.apply_channel(x, m.random_channel(rng, 4), cfo, snr, rng)
        rx = m.receive(y)
        err += np.sum(rx["bits"] != bits, axis=(1, 2))
    return err / (frames * m.N * 4)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--snr", type=float, nargs="+", default=[20.0, 25.0])
    ap.add_argument("--cfo", type=float, default=0.23)
    ap.add_argument("--frames", type=int, default=400)
    ap.add_argument("--max-sym", type=int, default=12)
    ap.add_argument("--out", default=os.path.join("..", "results"))
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)

    pos = np.arange(1, args.max_sym + 1)
    plt.figure(figsize=(7, 4.5))
    lines = ["data_symbol_index," + ",".join(f"snr_{s:g}" for s in args.snr)]
    cols = []
    for s in args.snr:
        b = ber_per_position(args.max_sym, s, args.cfo, args.frames, int(s))
        cols.append(b)
        plt.semilogy(pos, np.maximum(b, 1e-6), marker="o", label=f"{s:g} dB")
    for i, p in enumerate(pos):
        lines.append(f"{p}," + ",".join(f"{c[i]:.3e}" for c in cols))
    print("\n".join(lines))
    with open(os.path.join(args.out, "frame_len_sweep.csv"), "w") as f:
        f.write("\n".join(lines) + "\n")

    plt.xlabel("Data symbol position after training symbol")
    plt.ylabel("Bit error rate")
    plt.title(f"Residual-CFO drift, CFO {args.cfo}, no pilot tracking")
    plt.grid(True, which="both", alpha=0.3)
    plt.legend(title="SNR")
    plt.tight_layout()
    plt.savefig(os.path.join(args.out, "frame_len_sweep.png"), dpi=150)


if __name__ == "__main__":
    main()
