// Testbench for M2: feeds the Python model's m1_out, compares with m2_out.
#include <cmath>
#include <cstdio>
#include <string>

#include "m2_fft.h"
#include "../common/tb_utils.h"

static const char* CASES[5] = {"clean", "multipath", "cfo", "cfo_negative", "cfo_bypass"};
static const double ERR_DB_MAX = -30.0;

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: %s <vector dir>\n", argv[0]);
        return 1;
    }
    std::string root = argv[1];
    int failures = 0;

    for (int c = 0; c < 5; c++) {
        std::string dir = root + "/" + CASES[c];
        std::vector<tb::cd> inp, ref;
        std::map<std::string, double> info;
        if (!tb::load_cplx(dir + "/m1_out.txt", inp) ||
            !tb::load_cplx(dir + "/m2_out.txt", ref) ||
            !tb::load_info(dir + "/info.txt", info)) {
            std::printf("FAIL %-13s cannot read vectors in %s\n", CASES[c], dir.c_str());
            failures++;
            continue;
        }
        int num_sym = (int)info["num_sym"];
        size_t n_in = (size_t)(1 + num_sym) * 80, n_out = (size_t)(1 + num_sym) * 64;

        hls::stream<cplx_t> in, out;
        for (size_t i = 0; i < inp.size(); i++) in.write(tb::to_cplx(inp[i]));
        m2_fft(in, out, num_sym);

        std::vector<tb::cd> hw;
        while (!out.empty()) hw.push_back(tb::from_cplx(out.read()));
        bool leftover = !in.empty();

        // Saturation at the data_t edge is by design: clip the reference.
        for (size_t i = 0; i < ref.size(); i++) ref[i] = tb::clip_data(ref[i]);

        bool counts_ok = inp.size() == n_in && ref.size() == n_out && hw.size() == n_out && !leftover;
        double err_db = hw.size() == ref.size() ? tb::rel_err_db(hw, ref) : 0.0;
        bool ok = counts_ok && err_db < ERR_DB_MAX;
        std::printf("%s %-13s rel_err=%.1f dB  out=%zu/%zu%s\n",
                    ok ? "PASS" : "FAIL", CASES[c], err_db, hw.size(), n_out,
                    leftover ? "  (input not consumed)" : "");
        if (!ok) failures++;
    }
    std::printf(failures ? "TEST FAILED\n" : "TEST PASSED\n");
    return failures ? 1 : 0;
}
