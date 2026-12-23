#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"
#include <vector>
#include "itchbook/engine.hpp"
using namespace ib;

static void put(std::vector<uint8_t>& v, uint64_t x, int n) { for (int i = n - 1; i >= 0; --i) v.push_back(uint8_t(x >> (8 * i))); }
static std::vector<uint8_t> hdr(char t, uint16_t loc, uint64_t ts) { std::vector<uint8_t> m{uint8_t(t)}; put(m, loc, 2); put(m, 0, 2); put(m, ts, 6); return m; }
static std::vector<uint8_t> add(uint64_t ref, char side, uint32_t q, uint32_t px, uint64_t ts) {
    auto m = hdr('A', 7, ts); put(m, ref, 8); m.push_back(uint8_t(side)); put(m, q, 4);
    for (char c : std::string("TEST    ")) m.push_back(uint8_t(c)); put(m, px, 4); return m; }
static std::vector<uint8_t> exe(uint64_t ref, uint32_t q, uint64_t ts) { auto m = hdr('E', 7, ts); put(m, ref, 8); put(m, q, 4); put(m, 1, 8); return m; }
static std::vector<uint8_t> xcl(uint64_t ref, uint32_t q, uint64_t ts) { auto m = hdr('X', 7, ts); put(m, ref, 8); put(m, q, 4); return m; }
static std::vector<uint8_t> del(uint64_t ref, uint64_t ts) { auto m = hdr('D', 7, ts); put(m, ref, 8); return m; }
static std::vector<uint8_t> rep(uint64_t o, uint64_t n, uint32_t q, uint32_t px, uint64_t ts) { auto m = hdr('U', 7, ts); put(m, o, 8); put(m, n, 8); put(m, q, 4); put(m, px, 4); return m; }
static void feed(Engine& e, const std::vector<uint8_t>& m) { REQUIRE(LEN[m[0]] == m.size()); e.on(m.data(), uint16_t(m.size())); }
constexpr uint64_t T = 36000ULL * 1000000000ULL;   // 10:00 ET

TEST_CASE("message lengths match the ITCH 5.0 specification") {
    CHECK(LEN['A'] == 36); CHECK(LEN['F'] == 40); CHECK(LEN['E'] == 31); CHECK(LEN['C'] == 36);
    CHECK(LEN['U'] == 35); CHECK(LEN['P'] == 44); CHECK(LEN['Q'] == 40); CHECK(LEN['I'] == 50); CHECK(LEN['Z'] == 0);
}

TEST_CASE("adds, executions, cancels and deletes keep the book exact") {
    Engine e;
    feed(e, add(1, 'B', 300, 1000000, T)); feed(e, add(2, 'B', 200, 1000000, T + 1)); feed(e, add(3, 'S', 100, 1000100, T + 2));
    CHECK(e.book(7).best_bid() == 1000000); CHECK(e.book(7).bid.at(1000000) == 500); CHECK(e.book(7).best_ask() == 1000100);
    feed(e, exe(1, 100, T + 3)); CHECK(e.book(7).bid.at(1000000) == 400);
    feed(e, xcl(2, 50, T + 4));  CHECK(e.book(7).bid.at(1000000) == 350);
    feed(e, del(1, T + 5));      CHECK(e.book(7).bid.at(1000000) == 150);
    feed(e, del(2, T + 6));      CHECK(e.book(7).best_bid() == 0);
    CHECK(e.stats().unknown_ref == 0); CHECK(e.live_orders() == 1);
}

TEST_CASE("a replace moves the order and removes the old size") {
    Engine e;
    feed(e, add(1, 'S', 100, 2000000, T)); feed(e, rep(1, 9, 80, 1999900, T + 1));
    CHECK(e.book(7).ask.at(2000000) == 0); CHECK(e.book(7).ask.at(1999900) == 80); CHECK(e.live_orders() == 1);
}

TEST_CASE("study mode records queue ahead at entry and real fills") {
    Engine e(true); e.set_study({7});
    feed(e, add(1, 'B', 300, 1000000, T)); feed(e, add(2, 'S', 100, 1000100, T)); feed(e, add(3, 'B', 200, 1000000, T + 5));
    feed(e, exe(1, 300, T + 9)); feed(e, exe(3, 50, T + 10));
    // only order 3 joins an existing best price; orders 1 and 2 open an empty side
    REQUIRE(e.orders_out.size() == 1);
    CHECK(e.orders_out[0].ahead == 300); CHECK(e.orders_out[0].filled == 50);
    CHECK(e.orders_out[0].end == 0); CHECK(e.fills_out.size() == 1);
}
