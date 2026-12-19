#!/usr/bin/env bash
set -euo pipefail
exe=${1:-build-live/microedge}
duration=${2:-60}
mkdir -p data
run=$(mktemp -d data/validation-XXXXXXXX)
"$exe" --live --record --no-dashboard --duration "$duration" --out "$run/live"
"$exe" --replay "$run/live/session.jsonl" --no-dashboard --out "$run/replay"
for table in indicators predictions evaluations scores; do
  cmp "$run/live/$table.csv" "$run/replay/$table.csv"
done
awk -F, 'NR > 1 { observed[$1]++ }
  END {
    printf "Verified BTC/USD books: %d\nVerified ETH/USD books: %d\n", observed["BTC/USD"], observed["ETH/USD"]
    if (observed["BTC/USD"] < 2 || observed["ETH/USD"] < 2) exit 1
  }' "$run/live/indicators.csv"
printf 'Live and replay exports match. Capture and reports are in %s\n' "$run"

