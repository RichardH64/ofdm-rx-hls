// M3: H_k = Y_k X_k*, W_k = H_k* * (1/|H_k|^2) once per frame (one divider), X_hat = Y_k W_k.
#include "m3_eq.h"
#include "../common/ofdm_tables.h"

static const int N = 64;

// Reciprocal 1/|H|^2, unsigned. See REPORT.md for the width reasoning.
//  frac F = DATA_W + 4: error on W = |H| * 2^-(F+1) <= 0.1 LSB of coef_t.
//  int  I = (DATA_W - DATA_I) + 10: |H| >= 1 LSB of data_t must still give
//  |W| = 1/|H| >= 512 so that coef_t saturates exactly as in the float model.
static const int INV_F = DATA_W + 4;
static const int INV_I = (DATA_W - DATA_I) + 10;
static const int M2_F = 2 * (DATA_W - DATA_I);  // fraction bits of mag2_t
typedef ap_ufixed<INV_I + INV_F, INV_I, AP_RND, AP_SAT> inv_t;
typedef ap_uint<INV_F + M2_F + 1> num_t;
typedef ap_uint<INV_F + M2_F + 1> quo_t;

void m3_eq(hls::stream<cplx_t>& in, hls::stream<cplx_t>& out, int num_sym) {
    coef_t w_re[N], w_im[N];

training:
    for (int k = 0; k < N; k++) {
#pragma HLS PIPELINE II=1
        cplx_t y = in.read();
        // X_k = +-1: H = Y or -Y (sign flip, no multiplier)
        data_t hr = TRAIN_NEG[k] ? data_t(-y.re) : y.re;
        data_t hi = TRAIN_NEG[k] ? data_t(-y.im) : y.im;
        mag2_t m2 = hr * hr + hi * hi;
        coef_t wr = 0, wi = 0;
        if (m2 != 0) {  // zero guard: no signal -> W = 0
            // single divider: raw(inv) = 2^(F + M2_F) / raw(m2), rounded
            ap_uint<2 * DATA_W> m2raw = m2.range(2 * DATA_W - 1, 0);
            num_t num = num_t(1) << (INV_F + M2_F);
            quo_t q = (num + (m2raw >> 1)) / m2raw;
            const quo_t QMAX = (quo_t(1) << (INV_I + INV_F)) - 1;
            inv_t inv;
            inv.range(INV_I + INV_F - 1, 0) = (q > QMAX) ? QMAX : q;
            wr = hr * inv;
            wi = -hi * inv;
        }
        w_re[k] = wr;
        w_im[k] = wi;
    }

symbols:
    for (int s = 0; s < num_sym; s++) {
#pragma HLS LOOP_TRIPCOUNT min=1 max=16
    data:
        for (int k = 0; k < N; k++) {
#pragma HLS PIPELINE II=1
            cplx_t y = in.read();
            coef_t wr = w_re[k], wi = w_im[k];
            cplx_t o;
            o.re = y.re * wr - y.im * wi;
            o.im = y.re * wi + y.im * wr;
            out.write(o);
        }
    }
}
