// Testbench for M4: feeds the Python model's m3_out, compares with m4_out.
#include <cmath>
#include <cstdio>
#include <string>

#include "m4_demap.h"
#include "../common/tb_utils.h"

static const char* CASES[5] = {"clean", "multipath", "cfo", "cfo_negative", "cfo_bypass"};

static bool load_words(const std::string& path, std::vector<unsigned>& v) {
    std::ifstream f(path.c_str());
    if (!f) return false;
    v.clear();
    std::string s;
    while (f >> s) v.push_back((unsigned)std::strtoul(s.c_str(), 0, 16));
    return true;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: %s <vector dir>\n", argv[0]);
        return 1;
    }
    std::string root = argv[1];
    int failures = 0;
    // One data_t step; scales with DATA_W.
    const double step = std::ldexp(1.0, -(DATA_W - DATA_I));
    const double T = 2.0 / std::sqrt(10.0);

    for (int c = 0; c < 5; c++) {
        std::string dir = root + "/" + CASES[c];
        std::vector<tb::cd> inp;
        std::vector<unsigned> ref;
        std::map<std::string, double> info;
        if (!tb::load_cplx(dir + "/m3_out.txt", inp) ||
            !load_words(dir + "/m4_out.txt", ref) ||
            !tb::load_info(dir + "/info.txt", info)) {
            std::printf("FAIL %-13s cannot read vectors in %s\n", CASES[c], dir.c_str());
            failures++;
            continue;
        }
        int num_sym = (int)info["num_sym"];
        size_t n_in = (size_t)num_sym * 64, n_out = (size_t)num_sym * 8;

        hls::stream<cplx_t> in;
        hls::stream<word_t> out;
        for (size_t i = 0; i < inp.size(); i++) in.write(tb::to_cplx(inp[i]));
        m4_demap(in, out, num_sym);

        std::vector<unsigned> hw;
        while (!out.empty()) hw.push_back(out.read().to_uint());
        bool leftover = !in.empty();
        bool counts_ok = inp.size() == n_in && ref.size() == n_out && hw.size() == n_out && !leftover;

        int bad = 0, near = 0;
        if (counts_ok) {
            for (size_t k = 0; k < n_in; k++) {
                unsigned diff = ((hw[k / 8] ^ ref[k / 8]) >> (4 * (k % 8))) & 0xF;
                if (!diff) continue;
                double re = inp[k].re, im = inp[k].im;
                bool explained[4] = {std::fabs(std::fabs(im) - T) <= step,  // bQ1
                                     std::fabs(im) <= step,                 // bQ0
                                     std::fabs(std::fabs(re) - T) <= step,  // bI1
                                     std::fabs(re) <= step};                // bI0
                bool all = true;
                for (int b = 0; b < 4; b++)
                    if (((diff >> b) & 1) && !explained[b]) all = false;
                if (all) near++;
                else bad++;
            }
        }
        bool ok = counts_ok && bad == 0;
        std::printf("%s %-13s bad_nibbles=%d near_threshold_flips=%d  out=%zu/%zu%s\n",
                    ok ? "PASS" : "FAIL", CASES[c], bad, near, hw.size(), n_out,
                    leftover ? "  (input not consumed)" : "");
        if (!ok) failures++;
    }
    std::printf(failures ? "TEST FAILED\n" : "TEST PASSED\n");
    return failures ? 1 : 0;
}
