// Full-chain testbench: rx_in as AXI4-Stream -> IP -> bits, compared with tx_bits.
#include <cmath>
#include <cstdio>
#include <string>

#include "ofdm_rx.h"
#include "../common/tb_utils.h"

static const char* CASES[5] = {"clean", "multipath", "cfo", "cfo_negative", "cfo_bypass"};
static const double EPS_TOL = 1e-3;

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: %s <vector dir>\n", argv[0]);
        return 1;
    }
    std::string root = argv[1];
    int failures = 0;

    for (int c = 0; c < 5; c++) {
        std::string dir = root + "/" + CASES[c];
        std::vector<tb::cd> rx;
        std::vector<int> tx;  // one nibble per subcarrier
        std::map<std::string, double> info;
        bool read_ok = tb::load_cplx(dir + "/rx_in.txt", rx) &&
                       tb::load_info(dir + "/info.txt", info);
        {
            std::ifstream f((dir + "/tx_bits.txt").c_str());
            int bi0, bi1, bq0, bq1;
            while (f >> bi0 >> bi1 >> bq0 >> bq1)
                tx.push_back((bi0 << 3) | (bi1 << 2) | (bq0 << 1) | bq1);
        }
        if (!read_ok || tx.empty()) {
            std::printf("FAIL %-13s cannot read vectors in %s\n", CASES[c], dir.c_str());
            failures++;
            continue;
        }
        int num_sym = (int)info["num_sym"];
        bool bypass = info["cfo_bypass"] != 0;
        size_t n_in = (size_t)(2 + num_sym) * 80, n_out = (size_t)num_sym * 8;

        hls::stream<axis_t> s_axis("s_axis"), m_axis("m_axis");
        for (size_t n = 0; n < rx.size(); n++) {
            ap_fixed<16, 4, AP_RND, AP_SAT> i = rx[n].re, q = rx[n].im;
            axis_t beat;
            beat.data.range(15, 0) = i.range(15, 0);
            beat.data.range(31, 16) = q.range(15, 0);
            beat.keep = -1;
            beat.strb = -1;
            beat.last = (n == rx.size() - 1);
            s_axis.write(beat);
        }

        eps_t eps_hat = 0;
        ofdm_rx(s_axis, m_axis, num_sym, bypass, eps_hat);

        std::vector<unsigned> words;
        bool last_ok = true;
        while (!m_axis.empty()) {
            axis_t beat = m_axis.read();
            bool expect_last = words.size() == n_out - 1;
            if ((beat.last == 1) != expect_last) last_ok = false;
            if (beat.keep != 0xF || beat.strb != 0xF) last_ok = false;
            words.push_back(beat.data.to_uint());
        }
        bool leftover = !s_axis.empty();
        bool counts_ok = rx.size() == n_in && words.size() == n_out &&
                         tx.size() == (size_t)num_sym * 64 && !leftover;

        int bit_errors = -1;
        if (counts_ok) {
            bit_errors = 0;
            for (size_t k = 0; k < tx.size(); k++) {
                unsigned diff = ((words[k / 8] >> (4 * (k % 8))) ^ tx[k]) & 0xF;
                for (int b = 0; b < 4; b++) bit_errors += (diff >> b) & 1;
            }
        }
        double total_bits = info["total_bits"];
        double extra = 0.005 * total_bits > 2 ? 0.005 * total_bits : 2;
        double limit = info["bit_errors"] + extra;
        double eps = eps_hat.to_double();
        double eps_err = std::fabs(eps - info["eps_hat"]);

        bool ok = counts_ok && last_ok && eps_err < EPS_TOL &&
                  bit_errors >= 0 && bit_errors <= limit;
        std::printf("%s %-13s words=%zu/%zu tlast_keep_strb=%s eps_hat=%.6f eps_err=%.2e "
                    "bit_errors=%d (float %d, limit %.2f)%s\n",
                    ok ? "PASS" : "FAIL", CASES[c], words.size(), n_out,
                    last_ok ? "ok" : "BAD", eps, eps_err, bit_errors,
                    (int)info["bit_errors"], limit,
                    leftover ? "  (input not consumed)" : "");
        if (!ok) failures++;
    }
    std::printf(failures ? "TEST FAILED\n" : "TEST PASSED\n");
    return failures ? 1 : 0;
}
