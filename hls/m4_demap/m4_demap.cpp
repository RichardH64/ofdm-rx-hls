// M4: Gray-coded hard decisions with comparators only, 8 nibbles per word.
#include "m4_demap.h"

// Outer-level threshold 2/sqrt(10). Truncated (not rounded) to the data_t grid:
// for any data_t value v, |v| > floor(T) exactly when |v| > T.
typedef ap_fixed<DATA_W, DATA_I, AP_TRN, AP_SAT> thresh_t;

void m4_demap(hls::stream<cplx_t>& in, hls::stream<word_t>& out, int num_sym) {
    const thresh_t thr = 0.6324555320336759;
    const data_t hi = thr;
    const data_t lo = -hi;

    const int n_total = num_sym * 64;
    word_t word = 0;
demap:
    for (int n = 0; n < n_total; n++) {
#pragma HLS PIPELINE II=1
#pragma HLS LOOP_TRIPCOUNT min=64 max=1024
        cplx_t v = in.read();
        ap_uint<4> nib;
        nib[3] = v.re < 0;                  // bI0: sign
        nib[2] = (v.re > hi) || (v.re < lo); // bI1: outer level
        nib[1] = v.im < 0;                  // bQ0
        nib[0] = (v.im > hi) || (v.im < lo); // bQ1
        // Shift in from the top: after 8 values, value j sits in nibble j.
        word = (nib, word.range(31, 4));
        if ((n & 7) == 7) out.write(word);
    }
}
