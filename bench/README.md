# Quantile benchmarks

The harness compares TailQuant with the double-precision t-digest and KLL
sketches from [Apache DataSketches C++ 5.3.1](https://github.com/apache/datasketches-cpp/releases/tag/5.3.1).
Every implementation sees the same values, in the same order, and the same
query sequence. A sorted copy provides the exact reference for accuracy.

[Raw CSV](results.csv) · [Results and interpretation](#results) · [Method](#method)

## Reproduce the run

Run from the repository root in a POSIX shell. You need Git, curl, CMake 3.20+,
a C++20 compiler and Python 3.9+. The Python scripts use the standard library.
The library itself has no dependency on Apache DataSketches or Python.

```sh
git clone --depth 1 --branch 5.3.1 https://github.com/apache/datasketches-cpp.git build/datasketches
git -C build/datasketches rev-parse HEAD
cmake -S . -B build/benchmarks -DCMAKE_BUILD_TYPE=Release \
  -DTAILQUANT_BENCHMARK=ON -DTAILQUANT_DATASKETCHES=build/datasketches
cmake --build build/benchmarks --target tq_bench --parallel 2
```

The published run uses commit
[`4827417`](https://github.com/apache/datasketches-cpp/tree/4827417fa82091915f490c8ef97c7692dcc9b1b8).
The benchmark includes the upstream headers directly. CI also builds this
configuration and runs a small synthetic workload to check compatibility.

### Prepare the trade data

The [Binance public archive](https://github.com/binance/binance-public-data#spot)
provides one row per spot trade. The script checks the archive against its
[published SHA-256](https://data.binance.vision/data/spot/daily/trades/BTCUSDT/BTCUSDT-trades-2024-01-01.zip.CHECKSUM),
checks the row count and extracts `quoteQty` in file order. This is the USDT
value of each trade, distinct from its price or BTC quantity.

```sh
curl -fL 'https://data.binance.vision/data/spot/daily/trades/BTCUSDT/BTCUSDT-trades-2024-01-01.zip' -o build/trades.zip
python3 bench/prepare_trades.py build/trades.zip build/trades.txt
./build/benchmarks/tq_bench 1000000 8 256 build/trades.txt > build/run.csv
python3 bench/report.py build/run.csv
```

Omit `build/trades.txt` to run only synthetic streams. To benchmark TailQuant
on its own, configure a separate build with `-DTAILQUANT_BENCHMARK=ON` and
omit `-DTAILQUANT_DATASKETCHES`. Run `python3 bench/report.py bench/results.csv`
to regenerate the tables from the committed measurements without compiling.

The positional arguments are synthetic sample count, trial count, a second
TailQuant compression setting, and an optional file of whitespace-separated
numbers. TailQuant at 100 is always included. Set the third argument to 100
to run only its default setting alongside any enabled Apache sketches.

## Method

### Implementations

| Profile | Parameter | What it controls |
|:---|:---|:---|
| TailQuant (100) | Default compression 100 | Maximum number of centroids |
| TailQuant (256) | Compression 256 | Up to 4,128 bytes serialized, including the 32-byte header |
| Apache t-digest (200) | Default k = 200 | Internal compression and buffer sizing |
| Apache KLL (200) | Default k = 200 | Accuracy and capacity of the randomized sketch |

The parameters have different meanings. Following the approach in
[Apache's comparison of KLL and t-digest](https://datasketches.apache.org/docs/QuantilesStudies/KllSketchVsTDigest.html),
we report serialized bytes as a common measure of storage cost. The additional
256-centroid configuration puts TailQuant closer to the Apache sketches in
serialized size. The configurations do not have identical memory budgets.
Live buffers and temporary allocations are excluded from this measure.

### Workloads

- **Recorded trades.** All 1,114,623 BTC/USDT spot trades on January 1, 2024
  (UTC), replayed in archive order for each trial. One day on one market
  provides a case study. Other markets and dates can have different tails.
- **Synthetic streams.** One million doubles per distribution per trial.
  The harness replays each sample in generated, ascending and descending
  order. All three orders share an exact reference.

| Index | Distribution | Parameters |
|---:|:---|:---|
| 0 | Uniform | 0 to 1 |
| 1 | Normal | Mean 0, standard deviation 1 |
| 2 | Exponential | Rate 1 |
| 3 | Lognormal | Underlying normal has mean 0 and standard deviation 1.5 |
| 4 | Bimodal | Equal mixture of unit normals centered at −3 and 3 |

The synthetic generator is `std::mt19937_64` seeded with
`8676 + 5 × (trial − 1) + index`. Queries use a separate stream seeded with
1776. The recorded input has seed 0 in the CSV. The harness sets the
[compaction bit generator](https://github.com/apache/datasketches-cpp/blob/4827417fa82091915f490c8ef97c7692dcc9b1b8/kll/include/kll_helper_impl.hpp)
used in this KLL release to `7137 + trial`. The same seed is reused across
orders within each trial. C++ distribution transforms can vary between
standard libraries.

### Timing and aggregation

The published run used one thread on an Intel Core i3-1115G4 under Ubuntu
24.04 in WSL2. GCC 13.3 compiled the code with `-std=c++20 -O3 -DNDEBUG`.
All four profiles ran inside one executable. The order rotates by one place
every trial. Each profile runs first twice over eight trials. Each workload
has one unrecorded warm-up for each profile.

- **Build** measures construction, insertion of individual values and the
  first median lookup. This charges lazy compression or index construction
  to the build.
- **Queries** measures 200,000 subsequent lookups at uniformly distributed
  probabilities. A checksum keeps the answers observable to the compiler.
- File reading, data generation, sorting the reference, validation,
  serialization and CSV output take place outside the timers.
- For synthetic throughput, take the median of eight runs per workload,
  then the median across distributions for each order. Query rates
  aggregate all 15 workloads. Accuracy and size statistics use all 120
  measured synthetic rows per profile, including every KLL seed.
- For the recorded stream, each column is the median over eight runs.
  The median absolute error can differ from the error of the median
  estimate. All trials replay the same data, so the two deterministic
  t-digests return the same estimate each time.

### Accuracy

For each requested probability `q` and returned value `x`, `rank_*` is the
distance from `q` to the interval `[count(v < x)/n, count(v ≤ x)/n]`.
This gives zero error when a tie spans the requested rank. The tables show
parts per million (ppm). On a million inputs, 1 ppm is one rank position.

The `abs_*` columns measure absolute value error against sorted observation
`ceil(q × n)`, counting from one. The CSV also records the reference and
estimated p99.9 values. A small rank error can produce a large difference in
USDT when nearby ranks have widely separated values.

The [t-digest paper](https://arxiv.org/abs/1902.04023) describes the merging
algorithm and its emphasis on the tails. The [KLL paper](https://arxiv.org/abs/1603.05346)
analyzes probabilistic rank error. Observed maxima here describe these
workloads only. The [worst-case analysis of t-digest](https://arxiv.org/abs/2102.09299)
gives examples where accuracy can degrade substantially.

## Results

The [512 recorded runs](results.csv) cover four configurations, 16 workloads
and eight trials. The parameters in parentheses are TailQuant compression
or Apache k. Throughput depends on hardware, compiler and system load.

### Recorded stream

BTC/USDT trade values, January 1, 2024. The estimate and absolute error
are in USDT. Build rates are millions of trades per second. Bytes refer to
the serialized sketch.

The nearest-rank p99.9 is 46,717.41846760.

| Implementation | p99.9 | Abs. error | Rank error (ppm) | Build (M/s) | Bytes |
|:---|---:|---:|---:|---:|---:|
| TailQuant (100) | 48,170.68 | 1,453.26 | 39.14 | 14.62 | 1,616 |
| TailQuant (256) | 48,361.70 | 1,644.28 | 47.21 | 13.11 | 4,112 |
| Apache t-digest (200) | 46,769.06 | 51.64 | 3.25 | 11.24 | 4,384 |
| Apache KLL (200) | 39,005.50 | 11,980.75 | 938.88 | 24.57 | 5,016 |

### Synthetic streams

The three build columns show millions of input values per second. Queries
are millions of quantile lookups per second. Bytes give the median serialized
size across the synthetic workloads.

| Implementation | Random | Ascending | Descending | Queries | Bytes |
|:---|---:|---:|---:|---:|---:|
| TailQuant (100) | 15.95 | 74.17 | 67.99 | 18.22 | 1,520 |
| TailQuant (256) | 14.07 | 77.88 | 69.41 | 15.46 | 3,776 |
| Apache t-digest (200) | 9.95 | 27.31 | 22.98 | 3.89 | 4,256 |
| Apache KLL (200) | 24.75 | 50.12 | 60.75 | 14.03 | 5,000 |

### Median rank error (ppm)

| Implementation | p0.01 | p0.1 | p1 | p50 | p90 | p99 | p99.9 | p99.99 |
|:---|---:|---:|---:|---:|---:|---:|---:|---:|
| TailQuant (100) | 4 | 7 | 18 | 39 | 40 | 18 | 7 | 3 |
| TailQuant (256) | 2 | 4 | 13.5 | 23 | 21.5 | 8.5 | 4 | 1 |
| Apache t-digest (200) | 1 | 4 | 8 | 167.5 | 66 | 12 | 4 | 1 |
| Apache KLL (200) | 185.5 | 212 | 599 | 1,064.5 | 454 | 417 | 443.5 | 404.5 |

### Maximum rank error (ppm)

| Implementation | p0.01 | p0.1 | p1 | p50 | p90 | p99 | p99.9 | p99.99 |
|:---|---:|---:|---:|---:|---:|---:|---:|---:|
| TailQuant (100) | 22 | 54 | 134 | 546 | 218 | 137 | 60 | 23 |
| TailQuant (256) | 8 | 24 | 35 | 306 | 86 | 43 | 20 | 8 |
| Apache t-digest (200) | 3 | 12 | 38 | 638 | 341 | 47 | 16 | 4 |
| Apache KLL (200) | 3,063 | 2,163 | 4,892 | 5,098 | 7,094 | 4,259 | 2,899 | 3,799 |

### Interpreting the results

The fastest implementation depended on the operation. KLL ingested the most
trades per second. TailQuant at 100 answered the most queries per second on
the synthetic suite. Apache t-digest had the smallest p99.9 error on the
recorded stream.

Increasing TailQuant's budget from 100 to 256 reduced median synthetic p99.9
rank error from 7 to 4 ppm. On the recorded stream its p99.9 value error
increased from 1,453.26 to 1,644.28 USDT. A larger budget can change where
the algorithm places boundaries, and a better aggregate result need not
translate into a better estimate at one particular percentile.
