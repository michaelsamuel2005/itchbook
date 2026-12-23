// Replays an ITCH 5.0 stream: rebuilds every book, checks invariants and, for a set of study
// stocks, records the life of every displayed order that joins the best price.
#pragma once
#include <cstdio>
#include <stdexcept>
#include <zlib.h>

#include "itchbook/itch.hpp"

namespace ib {

#pragma pack(push, 1)
struct OrderRec {   // one displayed order that joined (or improved) the best price
    uint16_t locate; int8_t side; uint32_t price; uint32_t shares;
    int64_t t_add; uint64_t ahead; uint32_t bid, ask;    // queue ahead and the quote at entry
    uint32_t filled; int64_t t_first_fill; int64_t t_end; uint8_t end;   // end: 0 open, 1 filled, 2 cancelled, 3 replaced
};
struct FillRec { uint16_t locate; int8_t side; uint32_t price; uint32_t shares; int64_t t; uint32_t rec; };
struct BboRec { uint16_t locate; int64_t t; uint32_t bid, ask; };
#pragma pack(pop)

struct Stats {
    uint64_t messages = 0, bytes = 0, unknown_type = 0, unknown_ref = 0, crossed = 0, locked = 0;
    uint64_t exec_shares = 0, cross_shares = 0, hidden_shares = 0;
    uint64_t count[256] = {};
    int64_t open_ns = -1, close_ns = -1;
};

class Engine {
public:
    explicit Engine(bool study_mode = false) : study_mode_(study_mode), books_(65536), symbols_(65536),
        study_(65536, 0), execs_(65536, 0), last_px_(65536, 0) { orders_.reserve(1 << 24); }

    void set_study(const std::vector<uint16_t>& locs) { for (auto l : locs) study_[l] = 1; }

    void on(const uint8_t* m, uint16_t len) {
        ++st_.messages; st_.bytes += len + 2;
        const uint8_t t = m[0];
        st_.count[t]++;
        if (LEN[t] == 0) { ++st_.unknown_type; return; }
        const uint16_t loc = be16(m + 1);
        const int64_t ts = int64_t(be48(m + 5));
        switch (t) {
        case 'S':
            if (m[11] == 'Q') st_.open_ns = ts;
            if (m[11] == 'M') st_.close_ns = ts;
            break;
        case 'R': symbols_[loc] = stock8(m + 11); break;
        case 'A': case 'F': add(be64(m + 11), m[19], be32(m + 20), be32(m + 32), loc, ts, true); break;
        case 'E': execute(be64(m + 11), be32(m + 19), ts, 0, false); break;
        case 'C': execute(be64(m + 11), be32(m + 19), ts, be32(m + 32), true); break;
        case 'X': cancel(be64(m + 11), be32(m + 19), ts, false); break;
        case 'D': cancel(be64(m + 11), 0, ts, true); break;
        case 'U': replace(be64(m + 11), be64(m + 19), be32(m + 27), be32(m + 31), ts); break;
        case 'P': st_.hidden_shares += be32(m + 20); execs_[loc]++; last_px_[loc] = be32(m + 32); break;
        case 'Q': st_.cross_shares += be64(m + 11); break;
        default: break;
        }
    }

    // Reads a gzip (or plain) ITCH file and replays it.
    void run_file(const std::string& path) {
        gzFile g = gzopen(path.c_str(), "rb");
        if (!g) throw std::runtime_error("cannot open " + path);
        gzbuffer(g, 1 << 20);
        std::vector<uint8_t> buf(1 << 24);
        size_t have = 0;
        for (;;) {
            int n = gzread(g, buf.data() + have, unsigned(buf.size() - have));
            if (n < 0) { gzclose(g); throw std::runtime_error("gzip read error"); }
            have += size_t(n);
            size_t pos = 0;
            while (have - pos >= 2) {
                uint16_t len = be16(&buf[pos]);
                if (len == 0 && have - pos >= 3) len = LEN[buf[pos + 2]];   // some sample files zero the length field
                if (len == 0 || have - pos < size_t(len) + 2) break;
                const uint8_t* m = &buf[pos + 2];
                if (LEN[m[0]] != 0 && LEN[m[0]] != len) throw std::runtime_error("length mismatch for type " + std::string(1, char(m[0])));
                on(m, len);
                pos += len + 2;
            }
            std::memmove(buf.data(), buf.data() + pos, have - pos);
            have -= pos;
            if (n == 0) break;
        }
        gzclose(g);
        trailing_bytes_ = have;
    }

    const Stats& stats() const { return st_; }
    size_t live_orders() const { return orders_.size(); }
    size_t trailing_bytes() const { return trailing_bytes_; }
    const std::vector<std::string>& symbols() const { return symbols_; }
    const std::vector<uint64_t>& executions() const { return execs_; }
    const std::vector<uint32_t>& last_price() const { return last_px_; }
    const Book& book(uint16_t l) const { return books_[l]; }
    std::vector<OrderRec> orders_out; std::vector<FillRec> fills_out; std::vector<BboRec> bbo_out;

private:
    bool continuous(int64_t ts) const { return st_.open_ns >= 0 && ts >= st_.open_ns && (st_.close_ns < 0 || ts < st_.close_ns); }

    void after_change(uint16_t loc, int64_t ts) {
        const Book& b = books_[loc];
        uint32_t bb = b.best_bid(), ba = b.best_ask();
        if (bb && ba && continuous(ts)) { if (bb > ba) ++st_.crossed; else if (bb == ba) ++st_.locked; }
        if (study_mode_ && study_[loc]) {
            auto& q = bbo_last_[loc];
            if (q.first != bb || q.second != ba) { q = {bb, ba}; bbo_out.push_back(BboRec{loc, ts, bb, ba}); }
        }
    }

    void add(uint64_t ref, uint8_t side, uint32_t shares, uint32_t px, uint16_t loc, int64_t ts, bool fresh) {
        Book& b = books_[loc];
        Order o{shares, px, loc, char(side)};
        if (study_mode_ && fresh && study_[loc] && ts >= study_from_ && ts < study_to_) {
            uint32_t bb = b.best_bid(), ba = b.best_ask();
            bool joins = side == 'B' ? (bb && px >= bb && (!ba || px < ba)) : (ba && px <= ba && (!bb || px > bb));
            if (joins) {
                uint64_t ahead = side == 'B' ? b.bid.at(px) : b.ask.at(px);
                o.study = int32_t(orders_out.size());
                orders_out.push_back(OrderRec{loc, int8_t(side == 'B' ? 1 : -1), px, shares, ts, ahead, bb, ba, 0, -1, -1, 0});
            }
        }
        (side == 'B' ? b.bid : b.ask).add(px, shares);
        orders_[ref] = o;
        after_change(loc, ts);
    }

    void execute(uint64_t ref, uint32_t shares, int64_t ts, uint32_t px_c, bool with_price) {
        auto it = orders_.find(ref);
        if (it == orders_.end()) { ++st_.unknown_ref; return; }
        Order& o = it->second;
        uint32_t q = std::min(shares, o.shares);
        st_.exec_shares += q;
        execs_[o.locate]++;
        last_px_[o.locate] = with_price ? px_c : o.price;
        (o.side == 'B' ? books_[o.locate].bid : books_[o.locate].ask).remove(o.price, q);
        if (o.study >= 0) {
            OrderRec& r = orders_out[size_t(o.study)];
            if (r.filled == 0) r.t_first_fill = ts;
            r.filled += q;
            fills_out.push_back(FillRec{o.locate, r.side, with_price ? px_c : o.price, q, ts, uint32_t(o.study)});
        }
        o.shares -= q;
        uint16_t loc = o.locate;
        if (o.shares == 0) { if (o.study >= 0) { orders_out[size_t(o.study)].t_end = ts; orders_out[size_t(o.study)].end = 1; } orders_.erase(it); }
        after_change(loc, ts);
    }

    void cancel(uint64_t ref, uint32_t shares, int64_t ts, bool all) {
        auto it = orders_.find(ref);
        if (it == orders_.end()) { ++st_.unknown_ref; return; }
        Order& o = it->second;
        uint32_t q = all ? o.shares : std::min(shares, o.shares);
        (o.side == 'B' ? books_[o.locate].bid : books_[o.locate].ask).remove(o.price, q);
        o.shares -= q;
        uint16_t loc = o.locate;
        if (o.shares == 0) { if (o.study >= 0) { orders_out[size_t(o.study)].t_end = ts; orders_out[size_t(o.study)].end = 2; } orders_.erase(it); }
        after_change(loc, ts);
    }

    void replace(uint64_t old_ref, uint64_t new_ref, uint32_t shares, uint32_t px, int64_t ts) {
        auto it = orders_.find(old_ref);
        if (it == orders_.end()) { ++st_.unknown_ref; return; }
        Order o = it->second;
        (o.side == 'B' ? books_[o.locate].bid : books_[o.locate].ask).remove(o.price, o.shares);
        if (o.study >= 0) { orders_out[size_t(o.study)].t_end = ts; orders_out[size_t(o.study)].end = 3; }
        orders_.erase(it);
        add(new_ref, uint8_t(o.side), shares, px, o.locate, ts, false);   // replaced order loses priority
    }

    bool study_mode_;
    int64_t study_from_ = int64_t(35100) * 1000000000LL, study_to_ = int64_t(56700) * 1000000000LL;  // 09:45-15:45 ET
    std::vector<Book> books_;
    std::vector<std::string> symbols_;
    std::vector<uint8_t> study_;
    std::vector<uint64_t> execs_;
    std::vector<uint32_t> last_px_;
    std::unordered_map<uint64_t, Order> orders_;
    std::unordered_map<uint16_t, std::pair<uint32_t, uint32_t>> bbo_last_;
    Stats st_;
    size_t trailing_bytes_ = 0;
};

}  // namespace ib
