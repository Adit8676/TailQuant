# TailQuant

[![C++ checks](https://github.com/Adit8676/TailQuant/actions/workflows/ci.yml/badge.svg)](https://github.com/Adit8676/TailQuant/actions/workflows/ci.yml)

TailQuant is a C++20 streaming t-digest for quantiles and CDFs. It uses a fixed
centroid budget, a byte-wise radix sort for larger unordered batches, and a
fixed-depth binary search for repeated queries.

For example, a latency monitor can track p99 in microseconds.

```cpp
#include <tailquant/tdigest.hpp>
#include <iostream>

int main() {
    tailquant::TDigest latency(100);
    latency.add(12);
    latency.add_repeated(18, 5);
    latency.add(24);
    std::cout << latency.quantile(0.99) << '\n';  // 24
}
```

## Build and run

Use CMake 3.20+ and a C++20 compiler.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
echo "12 18 18 18 18 18 24" | ./build/tq 0.5 0.99
```

```csv
quantile,value
0.5,18
0.99,24
```

## Benchmark results

TailQuant was compared with the t-digest and KLL sketches from
[Apache DataSketches C++ 5.3.1](https://github.com/apache/datasketches-cpp/releases/tag/5.3.1).
All implementations processed the same values and query probabilities.
The synthetic suite used five distributions, one million values per sample
and eight trials. Ingestion rates use random order. The other columns
combine random, ascending and descending orders. At this sample size, one
part per million (ppm) corresponds to one position in the sorted data.

| Implementation | Random ingest (M/s) | Queries (M/s) | Median p99.9 rank error | Median snapshot (bytes) |
|:---|---:|---:|---:|---:|
| TailQuant (100) | 24.61 | 26.73 | 5 ppm | 1,520 |
| TailQuant (256) | 33.23 | 25.37 | 3 ppm | 3,872 |
| Apache t-digest (200) | 10.75 | 4.24 | 4 ppm | 4,256 |
| Apache KLL (200) | 27.56 | 14.70 | 443.5 ppm | 5,000 |

Across 1,114,623 BTC/USDT trades from January 1, 2024, the exact p99.9 trade
value was 46,717.42 USDT. TailQuant at compression 256 estimated 46,704.37
USDT, an absolute error of 13.05 USDT. The Apache t-digest estimate was
46,769.06 USDT, an absolute error of 51.64 USDT.

Two days were held out during tuning. On January 2, TailQuant (256) had
the smaller p99.9 absolute error (123.64 vs. 206.50 USDT). On January 3,
Apache t-digest had the smaller error (150.62 vs. 186.93 USDT).
Merging four shards also changed the estimates. These measurements cover
three days on one market and one machine. Snapshot sizes exclude working
memory and temporary buffers.

[Method and raw measurements](bench/README.md) ·
[Four-shard results](bench/README.md#four-shard-merge-check) ·
[Benchmark source](bench/benchmark.cpp)

## Design

TailQuant buffers up to 9K observations for centroid budget K. Ascending
batches avoid sorting. Descending batches reverse in place. Larger unordered
batches of at least 512 values use a radix sort with up to eight passes.
A symmetric scale based on `tanh` assigns narrower rank intervals near
both tails. The query index is built lazily and reused until the next write.

Storage stays O(K) as the stream grows. Insertion is amortized across the
buffer flushes. Once its index is built, a quantile query takes O(log K).
Centroids summarize data, so input order and merge order affect estimates.
The t-digest does not promise a universal error bound.

The implementation follows the merging approach in
[Dunning and Ertl’s t-digest paper](https://arxiv.org/abs/1902.04023).

## Library behavior

The [digest API](include/tailquant/tdigest.hpp) accepts finite doubles and
supports budgets from 8 to 1,000,000 centroids (default 100).

| Operation | Behavior |
|:---|:---|
| `add(value)`, `add(span)` | Insert observations. If a batch contains an invalid value, earlier insertions remain. |
| `add_repeated(value, n)` | Insert a positive multiplicity. The total count is capped at 2⁵². |
| `quantile(q)` | Estimate a quantile for `q` in [0, 1]. The minimum and maximum are exact. |
| `cdf(x)` | Estimate the fraction of values ≤ `x`. Both query functions return NaN for an empty digest. |
| `count()`, `size()` | Return the observation count and compressed centroid count, respectively. |
| `merge(other)` | Combine summaries using the receiver's budget. Self-merge throws. |
| `serialize()`, `deserialize(bytes)` | Save and restore a versioned little-endian snapshot with a 32-byte header and 16 bytes per centroid. |
| `release_workspace()` | Finish pending work and free temporary buffers. Later writes can allocate again. |
| `clear()` | Reset the digest for reuse. |

For data already in memory, [`build_parallel`](include/tailquant/parallel.hpp)
splits the input into contiguous shards and merges them in a fixed tree.
Queries can do lazy work even on a const digest. Call `release_workspace()`
before sharing it with concurrent readers and synchronize subsequent writes.
