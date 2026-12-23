// Nasdaq TotalView-ITCH 5.0: framing, field decoding and a limit order book per stock.
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace ib {

// Payload length (including the type byte) of every ITCH 5.0 message type; 0 = unknown.
constexpr std::array<uint16_t, 256> make_lengths() {
    std::array<uint16_t, 256> L{};
    L['S'] = 12; L['R'] = 39; L['H'] = 25; L['Y'] = 20; L['L'] = 26; L['V'] = 35; L['W'] = 12;
    L['K'] = 28; L['J'] = 35; L['h'] = 21; L['A'] = 36; L['F'] = 40; L['E'] = 31; L['C'] = 36;
    L['X'] = 23; L['D'] = 19; L['U'] = 35; L['P'] = 44; L['Q'] = 40; L['B'] = 19; L['I'] = 50;
    L['N'] = 20; L['O'] = 48;
    return L;
}
inline constexpr auto LEN = make_lengths();

inline uint16_t be16(const uint8_t* p) { return uint16_t(p[0]) << 8 | p[1]; }
inline uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
inline uint64_t be48(const uint8_t* p) { uint64_t v = 0; for (int i = 0; i < 6; ++i) v = v << 8 | p[i]; return v; }
inline uint64_t be64(const uint8_t* p) { uint64_t v = 0; for (int i = 0; i < 8; ++i) v = v << 8 | p[i]; return v; }
inline std::string stock8(const uint8_t* p) { std::string s(reinterpret_cast<const char*>(p), 8); while (!s.empty() && s.back() == ' ') s.pop_back(); return s; }

struct Order { uint32_t shares; uint32_t price; uint16_t locate; char side; int32_t study = -1; };

// One side of one stock's book: price -> displayed shares.
struct Side {
    std::map<uint32_t, uint64_t> lv;   // ascending
    void add(uint32_t px, uint64_t q) { lv[px] += q; }
    void remove(uint32_t px, uint64_t q) {
        auto it = lv.find(px);
        if (it == lv.end()) return;
        if (it->second <= q) lv.erase(it); else it->second -= q;
    }
    uint64_t at(uint32_t px) const { auto it = lv.find(px); return it == lv.end() ? 0 : it->second; }
};
struct Book {
    Side bid, ask;
    uint32_t best_bid() const { return bid.lv.empty() ? 0 : bid.lv.rbegin()->first; }
    uint32_t best_ask() const { return ask.lv.empty() ? 0 : ask.lv.begin()->first; }
};

}  // namespace ib
