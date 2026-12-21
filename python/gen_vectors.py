"""
Generate test vectors for every HLS module boundary.

Usage:
    python gen_vectors.py [--out ../tests/vectors] [--snr 25] [--cfo 0.23]
                          [--num-sym 3] [--seed 1]

Writes one folder per case:
    rx_in.txt     M1 input:  whole frame, (2 + num_sym) * 80 complex samples
    m1_out.txt    M1 output: CFO-corrected training + data, (1 + num_sym) * 80
    m2_out.txt    M2 output: FFT of each symbol, (1 + num_sym) * 64
    m3_coef.txt   M3 internal: 64 equalizer coefficients W_k
    m3_out.txt    M3 output: equalized data, num_sym * 64
    m4_out.txt    M4 output: packed words in hex, num_sym * 8
    tx_bits.txt   transmitted bits, one subcarrier per line (bI0 bI1 bQ0 bQ1)
    info.json     parameters, P, eps_hat, float-model bit errors
    info.txt      the same key values in plain text, for the C++ testbenches

Complex streams are text, one sample per line, "re im".
"""

import argparse
import json
import os

import numpy as np

import ofdm_model as m


def write_complex(path, arr):
    arr = np.asarray(arr).reshape(-1)
    np.savetxt(path, np.column_stack([arr.real, arr.imag]), fmt="%.9e")


def write_case(folder, frame, rx, tx_bits, params):
    os.makedirs(folder, exist_ok=True)
    write_complex(os.path.join(folder, "rx_in.txt"), frame)
    for key in ["m1_out", "m2_out", "m3_coef", "m3_out"]:
        write_complex(os.path.join(folder, key + ".txt"), rx[key])
    np.savetxt(os.path.join(folder, "m4_out.txt"), rx["words"].reshape(-1),
               fmt="%08x")
    np.savetxt(os.path.join(folder, "tx_bits.txt"), tx_bits.reshape(-1, 4),
               fmt="%d")
    info = dict(params,
                P=[float(rx["P"].real), float(rx["P"].imag)],
                eps_hat=float(rx["eps_hat"]),
                bit_errors=int(np.sum(rx["bits"] != tx_bits)),
                total_bits=int(tx_bits.size))
    with open(os.path.join(folder, "info.json"), "w") as f:
        json.dump(info, f, indent=2)
    # plain key/value copy for the C++ testbenches
    with open(os.path.join(folder, "info.txt"), "w") as f:
        for key in ["num_sym", "cfo_bypass", "eps_hat", "bit_errors",
                    "total_bits"]:
            f.write(f"{key} {int(info[key]) if isinstance(info[key], bool) else info[key]}\n")
    return info


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join("..", "tests", "vectors"))
    ap.add_argument("--snr", type=float, default=25.0)
    ap.add_argument("--cfo", type=float, default=0.23)
    ap.add_argument("--num-sym", type=int, default=m.NUM_SYM_DEFAULT)
    ap.add_argument("--seed", type=int, default=1)
    args = ap.parse_args()

    cases = {
        # name: (cfo, taps, bypass)
        "clean":        (0.0, 1, False),
        "multipath":    (0.0, 4, False),
        "cfo":          (args.cfo, 4, False),
        "cfo_negative": (-0.41, 4, False),
        "cfo_bypass":   (args.cfo, 4, True),
    }
    for i, (name, (cfo, taps, bypass)) in enumerate(cases.items()):
        rng = np.random.default_rng(args.seed + i)
        x, bits = m.build_frame(args.num_sym, rng)
        h = m.random_channel(rng, taps) if taps > 1 else np.array([1.0 + 0j])
        y = m.apply_channel(x, h, cfo, args.snr, rng)
        rx = m.receive(y, cfo_bypass=bypass)
        params = dict(snr_db=args.snr, cfo=cfo, taps=taps, cfo_bypass=bypass,
                      num_sym=args.num_sym, seed=args.seed + i)
        info = write_case(os.path.join(args.out, name), y, rx, bits, params)
        print(f"{name:14s} eps={cfo:+.3f} eps_hat={info['eps_hat']:+.4f} "
              f"bit_errors={info['bit_errors']}/{info['total_bits']}")


if __name__ == "__main__":
    main()
