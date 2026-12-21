// M2: CP removal + 64-point radix-2 DIT FFT (baseline, no array partitioning).
#include "m2_fft.h"
#include "../common/ofdm_tables.h"

static const int N = 64;
static const int NCP = 16;
static const int LOGN = 6;

static inline int bitrev6(int n) {
    int r = 0;
    for (int b = 0; b < LOGN; b++) r |= ((n >> b) & 1) << (LOGN - 1 - b);
    return r;
}

void m2_fft(hls::stream<cplx_t>& in, hls::stream<cplx_t>& out, int num_sym) {
    fft_t re[N], im[N];

SYMBOLS:
    for (int s = 0; s < 1 + num_sym; s++) {
#pragma HLS LOOP_TRIPCOUNT min=2 max=17
    load:
        for (int n = 0; n < NCP + N; n++) {
#pragma HLS PIPELINE II=1
            cplx_t v = in.read();
            if (n >= NCP) {
                int a = bitrev6(n - NCP);
                re[a] = v.re;
                im[a] = v.im;
            }
        }

    stages:
        for (int st = 0; st < LOGN; st++) {
            // 1/2 after stages 0, 2, 4 -> 1/8 total
            const bool scale = (st % 2) == 0;
        butterflies:
            for (int b = 0; b < N / 2; b++) {
#pragma HLS PIPELINE II=1
#pragma HLS DEPENDENCE variable=re inter false
#pragma HLS DEPENDENCE variable=im inter false
                int k = b & ((1 << st) - 1);
                int i = ((b >> st) << (st + 1)) + k;
                int j = i + (1 << st);
                int tw = k << (LOGN - 1 - st);
                twiddle_t wr = TW_RE[tw], wi = TW_IM[tw];
                fft_t xr = re[j], xi = im[j];
                fft_t tr = wr * xr - wi * xi;
                fft_t ti = wr * xi + wi * xr;
                fft_t ar = re[i], ai = im[i];
                fft_t sr = ar + tr, si = ai + ti;
                fft_t dr = ar - tr, di = ai - ti;
                if (scale) {
                    sr = sr >> 1; si = si >> 1;
                    dr = dr >> 1; di = di >> 1;
                }
                re[i] = sr; im[i] = si;
                re[j] = dr; im[j] = di;
            }
        }

    store:
        for (int k = 0; k < N; k++) {
#pragma HLS PIPELINE II=1
            cplx_t v;
            v.re = data_t(re[k]);
            v.im = data_t(im[k]);
            out.write(v);
        }
    }
}
