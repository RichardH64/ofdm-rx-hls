// Top level of the OFDM receiver IP: unpack -> M1 -> M2 -> M3 -> M4 -> pack.
#pragma once

#include "../common/ofdm_types.h"

// s_axis: (2 + num_sym) * 80 beats, I in [15:0], Q in [31:16], ap_fixed<16,4>
// m_axis: num_sym * 8 beats of packed bits, TLAST on the last one
void ofdm_rx(hls::stream<axis_t>& s_axis, hls::stream<axis_t>& m_axis,
             int num_sym, bool cfo_bypass, eps_t& eps_hat);
