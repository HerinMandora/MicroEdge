# MicroEdge

A C++20 market-data processing and market microstructure research engine. MicroEdge subscribes to Kraken Spot Level 2 for BTC/USD and ETH/USD, reconstructs the order books, and evaluates short-horizon price-direction signals against observed market movements. Recorded data can be replayed through the same pipeline for repeatable experiments.

**Stack:** C++20 · Boost.Beast · OpenSSL · zlib · SPSC ring buffer · CMake · GoogleTest · HTML/CSS/JS

## Highlights

- Live public WebSocket feed, independent BTC/USD and ETH/USD books, CRC32 integrity checks and reconnect handling.
- Fixed-point price and quantity representation; sorted depth-ten books.
- Order book imbalance, spread, mid-price, microprice and rolling volatility.
- Five signal strategies and two baselines across 100, 500 and 1,000 ms horizons, with explicit late and invalid outcomes.
- Deterministic capture/replay, CSV research exports, confusion matrices and latency benchmarks.

This is a research application, not a trading bot. It does not place orders, require credentials or measure investment profitability.

## Dashboard

**Live market view** — verified order book, spread, price dynamics and depth imbalance.

![Live market dashboard](docs/screenshots/market-dashboard.webp)

**Research analytics** — strategy comparison, outcome counts, accuracy across horizons and processing telemetry.

![Research analytics](docs/screenshots/research-analytics.webp)

## Build and run on Ubuntu

```bash
git clone https://github.com/HerinMandora/MicroEdge.git
cd MicroEdge
sudo apt install build-essential cmake ninja-build libboost-dev libssl-dev zlib1g-dev libgtest-dev ca-certificates
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --parallel 2
ctest --test-dir build-release --output-on-failure
./build-release/microedge --live --record --duration 60
./build-release/microedge --replay data/btc-usd-sample.jsonl --pace --hold
./build-release/microedge --benchmark --symbol BTC/USD --passes 100
```

Open **http://127.0.0.1:8765/** during the session. Use `--no-dashboard` for a headless run. The default output directory is under `data/`. A recorded session or replay writes raw or derived files, settings, and a self-contained `report.html`. `--help` lists all options. Run `./scripts/verify-live.sh ./build-release/microedge 60` to capture both symbols and compare live and replay CSVs on a connected host.

## Data flow

```text
Kraken public WebSocket / recorded frames
                 |
          SPSC queue (1,024 slots)
                 |
          Single consumer thread
                 |
      Decode + rebuild + CRC32 check
                 |
       Verified BTC/USD and ETH/USD books
                 |
      Indicators and prediction evaluation
                 |
      CSV exports / HTTP JSON / dashboard
```

1. Boost.Beast connects to `wss://ws.kraken.com/v2` using SNI, system CA roots and hostname verification. It subscribes to depth ten. Connection failure triggers backoff and reconnect. The live path only consumes WebSocket messages.
2. The network thread moves frames into a bounded SPSC ring. Release/acquire publication protects each slot in both directions. An overflowing live connection ends with an explicit gap. Replay waits for space.
3. The consumer owns both books. Each sorted vector applies edits in wire order and truncates after the batch. Fixed-point values retain source scale for CRC32 of ascending asks followed by descending bids. A failed checksum invalidates the stream until a new epoch and snapshot.
4. Only verified observations reach indicators and pending forecasts. The loopback HTTP thread serves immutable JSON. The dashboard retains the last verified quote for inspection after staleness, disconnection and shutdown. Historical display data cannot enter the evaluator.

[Kraken book protocol](https://docs.kraken.com/exchange/api-reference/spot-websocket-v2/book) · [Checksum specification](https://docs.kraken.com/exchange/guides/websockets/book-checksum-v2)

## Prediction and evaluation

A, B and C threshold imbalance at depths 1, 5 and 10. D thresholds microprice deviation in basis points. E requires B and D to agree. Every strategy shares issuance times and evaluation opportunities with the always-unchanged and past-majority baselines. The majority baseline uses only previously resolved outcomes from the same symbol and horizon.

For a forecast issued at monotonic receipt time *t* with horizon *h*, the first subsequent verified same-symbol quote at or after *t + h* supplies the outcome. The actual delay is receipt time minus target time. With legacy defaults, any delay through 250 ms is eligible, including for a 100 ms forecast. To cap the relative timing error, run:

```bash
./build-release/microedge --replay data/btc-usd-sample.jsonl --no-dashboard --max-delay-ms 250 --max-delay-pct 25
```

The effective limit is the smaller of the absolute cap and the selected percentage of the horizon. A 25% cap gives 25, 125 and 250 ms at the default horizons. Equality is eligible. Omitting the percentage reproduces the original methodology. A stricter limit also changes which market intervals are represented. Compare eligible counts and delays when comparing scores. Thresholds remain fixed unless changed on the CLI.

- **Three-class accuracy** counts all correct UP, DOWN and unchanged outcomes among evaluated predictions.
- **Moving accuracy** divides correct directional calls by actual upward and downward moves, including abstentions on moves. The dashboard shows the numerator, denominator and outcome counts.
- **Coverage** is the share of evaluated predictions with a directional call. **Invalid rate** divides invalid predictions by all finalized predictions. Pending cohorts are excluded. Undefined ratios appear as N/A in the dashboard, null in JSON and empty fields in CSV.
- **Continuity** ends at a disconnection, stale interval or replacement snapshot. Late or incomplete cohorts have an explicit invalidation reason. Use chronological `--from-ms` and `--until-ms` windows for threshold selection and held-out evaluation. Calls whose labels would cross the end boundary cannot score.

Join `predictions.csv` and `evaluations.csv` by symbol, issuance ns, horizon and strategy. `indicators.csv` contains verified observations. `scores.csv` includes class metrics, the full confusion matrix and outcome counts. Several strategies score the same market movement. Mid-price prediction alone does not establish attainable execution prices or profitability.

## Reproducibility

The bundled [BTC/USD capture](data/README.md) contains 377 original frames and 301 verified book observations. Its default eligible outcomes all finished unchanged. The benchmark preloads the capture, warms once, and reports local stage latency, saturated queue latency and throughput. It also compares map and vector edits on identical inputs. Dashboard and disk recording are disabled for timing. [Original benchmark results and hardware](benchmarks/results/ryzen-7445hs/)

### Recorded benchmark (AMD Ryzen 7 7445HS, GCC 15.2, Release)

100 passes over 377 preloaded BTC/USD frames (37,700 frame samples). Warm-up completed before measurement; network, queue wait, dashboard and disk recording were not included in the frame-service timing.

| Local stage | Median (µs) | P99 (µs) |
| --- | ---: | ---: |
| JSON decoding | 0.851 | 4.529 |
| Book update and CRC | 0.541 | 0.891 |
| Indicators | 0.140 | 0.221 |
| Frame service | 1.603 | 5.470 |

Mean frame service: 1.558 µs. The stage samples have different counts; do not add the percentile values. These are not exchange-to-browser or order-execution timings. A separate optimized replay build (GCC 14.2) measured 1.562 µs median and 5.108 µs P99. The saturated queue benchmark is separate and includes queue waiting; its results are in the CSVs.

### Dual-instrument replay verification

A separate captured public BTC/USD + ETH/USD session was replayed with legacy default timing settings. The replay reconstructed 6,828 verified book observations from 6,889 frames, with zero checksum failures, invalid frames or overflow gaps. All four research CSVs matched the original live exports byte for byte. See [capture details](data/README.md) and [reference checksums and scores](benchmarks/results/replay-verification/).

```bash
gzip -dc data/btc-eth-session.jsonl.gz > /tmp/microedge-session.jsonl
./build-release/microedge --replay /tmp/microedge-session.jsonl --no-dashboard --out /tmp/microedge-replay
(cd /tmp/microedge-replay && sha256sum -c "$OLDPWD/benchmarks/results/replay-verification/export-sha256.txt")
```

The earlier project verification reported 23 GoogleTests and a deterministic export integration test passing, along with separate sanitizer runs (ASan leak detection disabled). A fresh replay-only GCC build independently verified deterministic exports and the dual-instrument replay; it did not rerun GoogleTest, sanitizers or a new Kraken connection.

For sanitizer runs, use separate build directories with `-DSANITIZER=address`, `undefined`, or `thread`, then run CTest in each. The JSON parser is vendored. Boost, OpenSSL and zlib are system dependencies.
