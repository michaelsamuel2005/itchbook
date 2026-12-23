// itchbook FILE OUTDIR [N_STUDY]
// Pass 1 rebuilds every book and checks invariants; pass 2 records order lives for the N most
// traded stocks priced $5-$500 and writes them as binary arrays for analysis.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <numeric>

#include "itchbook/engine.hpp"

template <class T>
static void dump(const std::string& p, const std::vector<T>& v) {
    std::FILE* f = std::fopen(p.c_str(), "wb");
    std::fwrite(v.data(), sizeof(T), v.size(), f);
    std::fclose(f);
}

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "usage: itchbook FILE OUTDIR [N_STUDY]\n"); return 2; }
    std::string file = argv[1], out = argv[2];
    size_t n_study = argc > 3 ? std::stoul(argv[3]) : 100;
    using clk = std::chrono::steady_clock;

    ib::Engine e1;
    auto t0 = clk::now();
    e1.run_file(file);
    double sec = std::chrono::duration<double>(clk::now() - t0).count();
    const auto& s = e1.stats();

    std::vector<uint16_t> cand;
    for (int l = 1; l < 65536; ++l) {
        double px = e1.last_price()[l] / 1e4;
        if (!e1.symbols()[l].empty() && e1.executions()[l] > 0 && px >= 5 && px <= 500) cand.push_back(uint16_t(l));
    }
    std::sort(cand.begin(), cand.end(), [&](uint16_t a, uint16_t b) { return e1.executions()[a] > e1.executions()[b]; });
    if (cand.size() > n_study) cand.resize(n_study);

    std::ofstream js(out + "/pass1.json");
    js << "{\n \"messages\": " << s.messages << ",\n \"bytes\": " << s.bytes << ",\n \"seconds\": " << sec
       << ",\n \"messages_per_second\": " << s.messages / sec << ",\n \"unknown_type\": " << s.unknown_type
       << ",\n \"unknown_ref\": " << s.unknown_ref << ",\n \"crossed_events\": " << s.crossed
       << ",\n \"locked_events\": " << s.locked << ",\n \"executed_displayed_shares\": " << s.exec_shares
       << ",\n \"hidden_shares\": " << s.hidden_shares << ",\n \"cross_shares\": " << s.cross_shares
       << ",\n \"open_ns\": " << s.open_ns << ",\n \"close_ns\": " << s.close_ns
       << ",\n \"orders_live_at_end\": " << e1.live_orders() << ",\n \"trailing_bytes\": " << e1.trailing_bytes()
       << ",\n \"count\": {";
    bool first = true;
    for (int c = 0; c < 256; ++c) if (s.count[c]) { js << (first ? "" : ", ") << "\"" << char(c) << "\": " << s.count[c]; first = false; }
    js << "},\n \"study\": [";
    for (size_t i = 0; i < cand.size(); ++i)
        js << (i ? ", " : "") << "{\"locate\": " << cand[i] << ", \"symbol\": \"" << e1.symbols()[cand[i]]
           << "\", \"executions\": " << e1.executions()[cand[i]] << ", \"last_price\": " << e1.last_price()[cand[i]] / 1e4 << "}";
    js << "]\n}\n";
    js.close();
    std::fprintf(stderr, "pass 1: %llu messages in %.1fs (%.1fM/s); unknown refs %llu; crossed %llu\n",
                 (unsigned long long)s.messages, sec, s.messages / sec / 1e6, (unsigned long long)s.unknown_ref,
                 (unsigned long long)s.crossed);
    if (n_study == 0) return 0;

    ib::Engine e2(true);
    e2.set_study(cand);
    e2.run_file(file);
    dump(out + "/orders.bin", e2.orders_out);
    dump(out + "/fills.bin", e2.fills_out);
    dump(out + "/bbo.bin", e2.bbo_out);
    std::fprintf(stderr, "pass 2: %zu study orders, %zu fills, %zu quote changes\n", e2.orders_out.size(),
                 e2.fills_out.size(), e2.bbo_out.size());
    return 0;
}
