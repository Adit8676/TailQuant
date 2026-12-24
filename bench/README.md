# Quantile benchmarks

TailQuant and two sketches from [Apache DataSketches C++ 5.3.1](https://github.com/apache/datasketches-cpp/releases/tag/5.3.1)
process the same streams and query probabilities. A sorted copy of each
stream provides the reference quantiles.

| Raw measurements | Rows | Coverage |
|:---|---:|:---|
| [Main comparison](results.csv) | 512 | 15 synthetic workloads and January 1, four configurations, eight trials |
| [January 2](holdout-02.csv) | 32 | First held-out day, four configurations, eight trials |
| [January 3](holdout-03.csv) | 32 | Second held-out day, four configurations, eight trials |
| [Merge accuracy](merge-results.csv) | 12 | Three days, two budgets, direct ingestion and four shards |

## Reproduce

From the repository root, run `python3 bench/report.py bench/results.csv`
to summarize the published comparison. The same command accepts either
held-out CSV. To repeat the measurements, use a POSIX shell, Git, curl,
CMake 3.20+, a C++20 compiler and Python 3.9+.

```sh
git clone --depth 1 --branch 5.3.1 https://github.com/apache/datasketches-cpp.git build/datasketches
cmake -S . -B build/benchmarks -DCMAKE_BUILD_TYPE=Release \
  -DTAILQUANT_BENCHMARK=ON -DTAILQUANT_DATASKETCHES=build/datasketches
cmake --build build/benchmarks --parallel 2
```

The pinned Apache commit is
[`4827417`](https://github.com/apache/datasketches-cpp/tree/4827417fa82091915f490c8ef97c7692dcc9b1b8).

### Market data

The [Binance spot archives](https://github.com/binance/binance-public-data#spot)
record each trade's value in USDT in the `quoteQty` field. The extractor
checks the SHA-256 digest of each ZIP and the expected trade count. It
preserves the original order.

```sh
base=https://data.binance.vision/data/spot/daily/trades/BTCUSDT
for day in 01 02 03
do
  date="2024-01-$day"
  archive="BTCUSDT-trades-$date.zip"
  curl -fL "$base/$archive" -o "build/$archive"
  output="build/trades-$date.txt"
  if [ "$day" = 01 ]; then output=build/trades.txt; fi
  python3 bench/prepare_trades.py "build/$archive" "$output" --date "$date"
done

./build/benchmarks/tq_bench 1000000 8 256 build/trades.txt > build/results.csv
python3 bench/report.py build/results.csv
for day in 02 03
do
  ./build/benchmarks/tq_bench --file "build/trades-2024-01-$day.txt" 8 256 > "build/holdout-$day.csv"
  python3 bench/report.py "build/holdout-$day.csv"
done
./build/benchmarks/tq_merge build/trades.txt build/trades-2024-01-02.txt build/trades-2024-01-03.txt > build/merge-results.csv
```

For synthetic inputs alone, run `./build/benchmarks/tq_bench 1000000 8 256`.
The arguments select sample count, trial count and a second TailQuant
compression setting alongside the default of 100.

## Method

The quantile implementations are TailQuant at compression 100 and 256, Apache
t-digest at its default k=200, and Apache KLL at its default k=200. The
parameters have different meanings. Serialized bytes are listed as a common
measure of stored sketch size. Live buffers and temporary allocations are
excluded.

Each synthetic workload uses one million doubles. The distributions are
uniform on [0, 1), standard normal, exponential with rate 1, lognormal with
log mean 0 and log standard deviation 1.5, and an equal mixture of unit
normals centered at −3 and 3. Each sample is replayed in random, ascending
and descending order. A warmup precedes the first trial for each workload.
The implementation order rotates by trial.

The generator is `std::mt19937_64` seeded with
`8676 + 5 × (trial − 1) + distribution_index` in the order above, starting
at index 0. Queries use seed 1776. KLL uses seed `7137 + trial` for
compaction bits. C++ distribution transforms can vary by standard library.

The market set consists of all BTC/USDT trades on January 1, 2024, in source
order. The two extra dates were not used to tune the scale. They are reported
as a transfer check. One market and three days are a narrow sample of actual
trading activity.

Build timing includes construction, every insertion, and the first median
lookup. Query timing covers 200,000 additional lookups. File reading, exact
sorting, serialization and CSV output are outside the timers.

Rank error uses the interval `[count(v < x)/n, count(v ≤ x)/n]` for returned
value `x` and requested quantile `q`. It therefore handles ties. At one
million observations, 1 ppm equals one rank position. Absolute value error is
measured against the nearest-rank observation `ceil(q × n)`. Value error can
be large when neighboring ranks have a wide gap.

## Results

The reported machine was an Intel Core i3-1115G4, Ubuntu 24.04 under WSL2,
GCC 13.3, C++20, `-O3 -DNDEBUG`. All timings were single-threaded.

### Synthetic throughput

For each workload, take the median rate across eight trials. Each ingestion
column then takes the median across five distributions in the indicated
order. The query column takes the median across all 15 workloads. Snapshot
sizes are medians over all 120 synthetic runs per configuration.

| Implementation | Random (M/s) | Ascending (M/s) | Descending (M/s) | Queries (M/s) | Median snapshot bytes |
|:---|---:|---:|---:|---:|---:|
| TailQuant (100) | 24.61 | 82.94 | 76.15 | 26.73 | 1,520 |
| TailQuant (256) | 33.23 | 83.96 | 75.81 | 25.37 | 3,872 |
| Apache t-digest (200) | 10.75 | 28.99 | 24.67 | 4.24 | 4,256 |
| Apache KLL (200) | 27.56 | 56.88 | 71.02 | 14.70 | 5,000 |

### Synthetic rank error

Eight trials per distribution and order give 120 rows per setting. These
summaries use every row. Values are ppm.

| Statistic | Implementation | p0.01 | p0.1 | p1 | p50 | p90 | p99 | p99.9 | p99.99 |
|:---|:---|---:|---:|---:|---:|---:|---:|---:|---:|
| Median | TailQuant (100) | 2 | 6.5 | 20 | 59.5 | 46.5 | 16 | 5 | 2 |
| Median | TailQuant (256) | 1 | 2 | 8.5 | 27 | 23.5 | 8 | 3 | 1 |
| Median | Apache t-digest | 1 | 4 | 8 | 167.5 | 66 | 12 | 4 | 1 |
| Median | Apache KLL | 185.5 | 212 | 599 | 1,064.5 | 454 | 417 | 443.5 | 404.5 |
| Maximum | TailQuant (100) | 9 | 31 | 138 | 767 | 299 | 119 | 31 | 11 |
| Maximum | TailQuant (256) | 6 | 18 | 33 | 376 | 117 | 37 | 17 | 5 |
| Maximum | Apache t-digest | 3 | 12 | 38 | 638 | 341 | 47 | 16 | 4 |
| Maximum | Apache KLL | 3,063 | 2,163 | 4,892 | 5,098 | 7,094 | 4,259 | 2,899 | 3,799 |

### Recorded trade values

Each cell shows the median p99.9 estimate and, in parentheses, the median
absolute error in USDT over eight trials. Both t-digests are deterministic.
KLL uses a different seed per trial, so its median absolute error can
differ from the absolute error of its median estimate.

| Day | Trades | Exact p99.9 (USDT) | TailQuant 100 | TailQuant 256 | Apache t-digest | Apache KLL |
|:---|---:|---:|---:|---:|---:|---:|
| 2024-01-01 | 1,114,623 | 46,717.42 | 47,079.79 (362.37) | 46,704.37 (13.05) | 46,769.06 (51.64) | 39,005.50 (11,980.75) |
| 2024-01-02 | 2,247,532 | 57,020.12 | 57,316.02 (295.90) | 57,143.76 (123.64) | 57,226.61 (206.50) | 53,928.99 (17,358.25) |
| 2024-01-03 | 2,658,041 | 54,886.14 | 54,733.03 (153.11) | 54,699.21 (186.93) | 54,735.52 (150.62) | 53,748.01 (18,642.06) |

TailQuant 256 had the smallest p99.9 absolute error on January 1 and 2.
Apache t-digest had the smallest error on January 3.

### Four-shard merge check

Each file was partitioned into four contiguous ranges. One digest was built
per range and merged into the result in input order. The direct run used
the same compression setting on the entire file. This checks accuracy for
one merge order. The parallel builder uses a different merge tree.

| Day | Profile | p50 rank error (ppm) | p90 | p99 | p99.9 | p99.99 | p99.9 abs. error (USDT) |
|:---|:---|---:|---:|---:|---:|---:|---:|
| Jan 1 | TailQuant 100, direct | 960 | 2,102 | 7 | 12 | 1 | 362 |
| Jan 1 | TailQuant 100, four shards | 2,065 | 2,831 | 21 | 32 | 4 | 1,037 |
| Jan 1 | TailQuant 256, direct | 132 | 708 | 2 | 0.3 | 0.4 | 13 |
| Jan 1 | TailQuant 256, four shards | 442 | 845 | 85 | 2 | 3 | 41 |
| Jan 2 | TailQuant 100, direct | 1,765 | 469 | 227 | 12 | 2 | 296 |
| Jan 2 | TailQuant 100, four shards | 311 | 566 | 170 | 54 | 0.3 | 1,241 |
| Jan 2 | TailQuant 256, direct | 917 | 1,333 | 136 | 2 | 2 | 124 |
| Jan 2 | TailQuant 256, four shards | 1,083 | 407 | 80 | 2 | 6 | 117 |
| Jan 3 | TailQuant 100, direct | 2,218 | 341 | 277 | 21 | 4 | 153 |
| Jan 3 | TailQuant 100, four shards | 4,124 | 664 | 304 | 44 | 7 | 502 |
| Jan 3 | TailQuant 256, direct | 861 | 17 | 195 | 24 | 2 | 187 |
| Jan 3 | TailQuant 256, four shards | 721 | 279 | 217 | 18 | 2 | 113 |

Merge accuracy varied by date and percentile. Compression 256 is more stable
at p99.9 in this sample, though it is not best on every row.

The [t-digest paper](https://arxiv.org/abs/1902.04023) describes the scale invariant and tail
behavior. The [KLL paper](https://arxiv.org/abs/1603.05346) analyzes
probabilistic rank error. Empirical measurements do not establish universal
accuracy guarantees. Adversarial inputs can produce substantial t-digest
error, as shown in [worst-case research](https://arxiv.org/abs/2102.09299).
