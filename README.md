# itchbook

**A C++20 engine that rebuilds every Nasdaq order book from the raw TotalView-ITCH 5.0 exchange feed, and a study of what queue position is worth to a market maker, using real orders and their real fills.**

## Data

One full real trading day, **Tuesday 30 July 2019**: Nasdaq's free sample file `07302019.NASDAQ_ITCH50.gz` (3,662,140,094 bytes; gzip integrity check passed). It holds **282,229,684 messages**. Every add, execution, cancel and replace for every Nasdaq-traded stock carries its own order reference, so queue positions are known exactly, not estimated.

## Correctness

| Check | Result |
|---|---|
| Messages parsed / unknown message types / unparsed trailing bytes | 282,229,684 / 0 / 0 |
| Executions, cancels or replaces pointing at an unknown order | **0** |
| Orders still resting after the close (all cleared by Nasdaq) | **0** |
| Moments the displayed book was crossed during 09:30-16:00, out of 282 million messages | 616 crossed, 91 locked |
| Shares executed: displayed / hidden / auction crosses | 921.5m / 175.7m / 111.4m |
| Reference file shipped with the RITCH R package | 12,012 messages, every type known, byte framing exact |

The study ignores the 616 crossed moments (0.0002% of messages). They are most likely around halts and re-openings, which this replay does not model.

## Queue-position study

- **Sample:** the 100 most-traded stocks and ETFs priced $5-500, including AAPL, SPY, AMD, MSFT, TSLA and QQQ.
- **Orders:** every displayed order that joined the existing best bid or ask between 09:45 and 15:45, 9.03 million orders.
- **What's measured:** each order's real outcome from the feed, and the 1-s, 5-s and 30-s markout of each of its 968,122 fills against the later mid price.
- **Stock groups:** large-tick (53 stocks, average spread below 1.5 cents) and small-tick (47 stocks).

| Group | Queue ahead at entry | Orders | Got any fill | 5-s markout per filled share | Value per posted share |
|---|---|---|---|---|---|
| Large tick | Front (none ahead) | 351,230 | 21.1% | -0.27 cents | -0.050 cents |
| Large tick | Back (75%+ ahead) | 5,268,098 | 4.3% | -0.37 cents | -0.009 cents |
| Small tick | Front | 573,348 | 24.0% | -0.90 cents | -0.220 cents |
| Small tick | Back | 472,244 | 11.0% | -1.14 cents | -0.109 cents |

Full table: `results/queue_study.csv`.

1. **Queue position drives fills.** In large-tick stocks, an order at the front of the queue got filled 5 times as often as one at the back (21.1% against 4.3%). Its median time to first fill was 0.03 s, against 4.5 s at the back.
2. **Front-of-queue fills are less adversely selected.** They lose 0.27 cents per share by 5 s, against 0.37 cents at the back (large tick).
3. **Every bucket loses before exchange rebates.** Nasdaq pays liquidity providers a per-share rebate for resting orders; it is not modelled here. In large-tick stocks the front-of-queue loss of 0.27 cents per share is of the same order as such a rebate. In small-tick stocks the losses are about three times larger.

## Build and run

```bash
cmake -S . -B build && cmake --build build -j       # needs zlib
./build/itchbook_tests                               # 4 test cases, 36 assertions
./build/itchbook tests/data/ex20101224.TEST_ITCH_50 out 0
curl -O "https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/07302019.NASDAQ_ITCH50.gz"
./build/itchbook 07302019.NASDAQ_ITCH50.gz out 100  # pass 1: rebuild + checks; pass 2: study records
python python/analyze.py out                         # queue study, figure, results.json
```

**Speed:** pass 1 replays the whole day, including gzip decompression and book rebuilding, in 161 s on one core (1.75 million messages per second). The order map and `std::map` price levels are the obvious next optimisation.

## Limits

- One trading day (2019), and Nasdaq's book only, not the consolidated market.
- Markouts measure value against the later mid before fees and rebates.
- Orders that open a new best price on an empty side are excluded, and replaced orders count as new orders, because they lose priority.
