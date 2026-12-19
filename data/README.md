# Reference capture

`btc-usd-sample.jsonl` contains 377 original Kraken WebSocket v2 frames recorded by Josh Dardashti's CrossBook project. The upstream CBCAP1 file has Git blob ID `84bfe190a7c5c7bb9ba1ea8a47811085d3fa8147`. It covers roughly 60 seconds of BTC/USD at depth 10 and includes the subscription acknowledgement and snapshot. [Original recording](https://github.com/jdardash/crossbook/blob/main/tests/fixtures/kraken_btcusd_l2.cbcap) · [Upstream license](CAPTURE-LICENSE)

Conversion checked each original frame length, preserved its payload, subtracted the first steady-clock timestamp from every receipt timestamp, and added one session-open boundary at time zero. The source does not supply per-frame local UTC timestamps, so `utc_us` is zero. Exchange timestamps remain in the payload. The sample contains no ETH/USD observations. The published Kraken checksum example lives separately under `tests/fixtures/`.

MicroEdge writes new runs into separate directories here by default. Git ignores those runs.


## Dual-instrument capture

`btc-eth-session.jsonl.gz` is a losslessly compressed recording from a MicroEdge session using Kraken's public Spot feed. Both BTC/USD and ETH/USD were subscribed. Decompress it before replaying. Reference scores, recording settings and SHA-256 hashes of the four original research CSVs are in `benchmarks/results/replay-verification/`. The original BTC-only sample and its separate upstream license remain unchanged.
