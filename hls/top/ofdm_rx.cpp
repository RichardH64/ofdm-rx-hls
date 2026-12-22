// Top level: all six stages run concurrently in one DATAFLOW region.
#include "ofdm_rx.h"
#include "../m1_cfo/m1_cfo.h"
#include "../m2_fft/m2_fft.h"
#include "../m3_eq/m3_eq.h"
#include "../m4_demap/m4_demap.h"

// PS sample format on the AXI4-Stream side, independent of DATA_W.
typedef ap_fixed<16, 4> axis_sample_t;

static void unpack(hls::stream<axis_t>& s_axis, hls::stream<cplx_t>& out, int num_sym) {
    const int n_samples = (2 + num_sym) * 80;
unpack_loop:
    for (int n = 0; n < n_samples; n++) {
#pragma HLS PIPELINE II=1
#pragma HLS LOOP_TRIPCOUNT min=240 max=1440
        axis_t beat = s_axis.read();
        axis_sample_t i, q;
        i.range(15, 0) = beat.data.range(15, 0);
        q.range(15, 0) = beat.data.range(31, 16);
        cplx_t s;
        s.re = data_t(i);  // rounds / saturates when DATA_W < 16
        s.im = data_t(q);
        out.write(s);
    }
}

static void pack(hls::stream<word_t>& in, hls::stream<axis_t>& m_axis, int num_sym) {
    const int n_words = num_sym * 8;
pack_loop:
    for (int w = 0; w < n_words; w++) {
#pragma HLS PIPELINE II=1
#pragma HLS LOOP_TRIPCOUNT min=8 max=128
        axis_t beat;
        beat.data = in.read();
        beat.keep = -1;
        beat.strb = -1;
        beat.last = (w == n_words - 1);
        m_axis.write(beat);
    }
}

void ofdm_rx(hls::stream<axis_t>& s_axis, hls::stream<axis_t>& m_axis,
             int num_sym, bool cfo_bypass, eps_t& eps_hat) {
#pragma HLS INTERFACE axis port=s_axis
#pragma HLS INTERFACE axis port=m_axis
#pragma HLS INTERFACE s_axilite port=num_sym bundle=ctrl
#pragma HLS INTERFACE s_axilite port=cfo_bypass bundle=ctrl
#pragma HLS INTERFACE s_axilite port=eps_hat bundle=ctrl
#pragma HLS INTERFACE s_axilite port=return bundle=ctrl
#pragma HLS DATAFLOW

    hls::stream<cplx_t> s_in("s_in");
    hls::stream<cplx_t> s_cfo("s_cfo");
    hls::stream<cplx_t> s_fft("s_fft");
    hls::stream<cplx_t> s_eq("s_eq");
    hls::stream<word_t> s_bits("s_bits");
#pragma HLS STREAM variable=s_in depth=2
#pragma HLS STREAM variable=s_cfo depth=80
#pragma HLS STREAM variable=s_fft depth=64
#pragma HLS STREAM variable=s_eq depth=64
#pragma HLS STREAM variable=s_bits depth=8

    unpack(s_axis, s_in, num_sym);
    m1_cfo(s_in, s_cfo, num_sym, cfo_bypass, eps_hat);
    m2_fft(s_cfo, s_fft, num_sym);
    m3_eq(s_fft, s_eq, num_sym);
    m4_demap(s_eq, s_bits, num_sym);
    pack(s_bits, m_axis, num_sym);
}
