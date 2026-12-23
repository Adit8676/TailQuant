# TailQuant

[![C++ checks](https://github.com/Adit8676/TailQuant/actions/workflows/ci.yml/badge.svg)](https://github.com/Adit8676/TailQuant/actions/workflows/ci.yml)

TailQuant is a C++20 implementation of a merging t-digest. It estimates percentiles
and cumulative probabilities from a stream of finite numbers. It uses only the
standard library and keeps a fixed budget of weighted centroids.

For example, a latency monitor can track p99 in microseconds and the fraction
of messages that took 20 µs or less.

```cpp
#include <tailquant/tdigest.hpp>
#include <iostream>

int main() {
    tailquant::TDigest latency(100);
    latency.add(12);
    latency.add_repeated(18, 5);
    latency.add(24);
    std::cout << latency.quantile(0.99) << '\n';  // 24
    std::cout << latency.cdf(20) << '\n';         // 6/7
}
```

## Build and run

Use CMake 3.20 or newer and a C++20 compiler.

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

With Visual Studio's default generator the executable is `build/Release/tq.exe`.
The CLI reads whitespace-separated numbers from standard input. Use
`--compression 200` to change the centroid budget. With no probabilities,
it prints p50, p90, p99 and p99.9.

To embed the library, add this directory with CMake's `add_subdirectory`
and link your target to `TailQuant::tailquant`.

## Benchmark results

With a 100-centroid budget, TailQuant processed **13.21 million random samples/s**
and answered **14.40 million queries/s** in this run. The comparison uses
[Grimreaper00025/TDigest at a642960](https://github.com/Grimreaper00025/TDigest/tree/a6429605386711b1bca1c7e30035e115f48373ef)
as a baseline. Both ran single-threaded in the same executable.

[Run the benchmark](bench/README.md) · [Inspect all 150 measurements](bench/results.csv)

### Throughput

The first three columns show millions of samples ingested per second, including
final compression. The last shows millions of quantile queries per second on
the completed digest, including the first index build.

| Engine | Random | Ascending | Descending | Queries |
|:---|---:|---:|---:|---:|
| TailQuant | 13.21 | 58.04 | 57.99 | 14.40 |
| TDigest | 10.27 | 39.01 | 29.02 | 7.35 |

### Accuracy

Rank error measures how far the estimate lands from the requested percentile.
At one million samples, **1 ppm equals one position** in the sorted data.
Lower is better. The table covers all 15 distribution and order combinations.

| Statistic | Engine | p0.01 | p0.1 | p1 | p50 | p90 | p99 | p99.9 | p99.99 |
|:---|:---|---:|---:|---:|---:|---:|---:|---:|---:|
| Worst | TailQuant | 22 | 43 | 90 | 254 | 148 | 96 | 47 | 23 |
| Worst | TDigest | 279 | 270 | 474 | 3,674 | 362 | 387 | 327 | 154 |
| Median | TailQuant | 4 | 6 | 17 | 48 | 54 | 13 | 6 | 2 |
| Median | TDigest | 39 | 81 | 129 | 122 | 36 | 220 | 109 | 24 |

TailQuant had lower worst-case error at all eight measured percentiles.
TDigest had lower median p90 error. For a value comparison, on randomly
ordered lognormal data the absolute p99.9 error was 0.097 for TailQuant
and 20.299 for TDigest, in the original data units.

### Space

| Engine | Centroids | Bytes retained | Snapshot bytes |
|:---|---:|---:|---:|
| TailQuant | 92–100 | 14,544 | 1,504–1,632 |
| TDigest | 100 | 1,704 | 1,644 |

TailQuant retains its input buffer and scratch space for reuse. Calling
`release_workspace()` reduced it to **4,944 bytes** with the query index
intact. Retained size counts the object and vector capacities after final
compression. Temporary allocations and allocator overhead are excluded.

### Setup

Intel Core i3-1115G4, Ubuntu 24.04 under WSL2, GCC 13.3, C++20,
`-O3 -DNDEBUG`. Each workload used one million samples and 200,000 queries.
Five distributions (uniform, normal, exponential, lognormal and bimodal)
each ran in three orders. After one warm-up, five timed repetitions alternated
which engine ran first. Rates are medians of per-workload medians. These
synthetic workloads use one seed per distribution. Hardware and system
load affect the timings.

## How it works

The algorithm builds on the merging t-digest described by
[Dunning and Ertl](https://arxiv.org/abs/1902.04023). TailQuant uses its own
symmetric polynomial scale and interpolation rule.

1. **Buffer and sort.** With budget `K`, collect up to `9K` raw doubles.
   Ordered batches skip sorting. Descending batches are reversed.
2. **Merge.** Walk the sorted batch and existing centroids together. If the
   distinct values fit, combine only equal values. Otherwise use a rank grid
   with finer spacing near both tails. The lower half maps grid position
   `t` to `0.5 u⁴ (4 − 3u)`, where `u = 2t`. The upper half mirrors it.
   Centroids crossing multiple grid boundaries stay intact.
3. **Query.** On the first query after a write, index the centroid weights.
   Where adjacent means indicate a changing slope, apply a bounded quadratic
   correction to the quantile curve. The CDF inverts the same curve. Groups
   known to contain only one distinct value retain their full probability mass.

With fixed `K`, storage is O(K) regardless of stream length. Flushing a
full batch costs O(K log K) in the general case. Merging two already
compressed digests is linear in their combined budgets. Repeated quantile
and CDF queries cost O(log K) after the index is built. Querying after each
insertion forces many small flushes and can change the resulting estimates.

## Library behavior

| Operation | Behavior |
|---|---|
| `TDigest(k)` | Budget from 8 to 1,000,000 centroids, default 100 |
| `add(value)`, `add(span)` | Accept finite doubles. A bad value in a batch throws after any preceding valid values have been added. |
| `add_repeated(value, n)` | Insert a positive integer multiplicity without expanding it into samples. Total count is capped at 2⁵² to preserve half-integer ranks. |
| `quantile(q)` | Estimate at probability `q` in [0, 1]. The endpoints are the exact minimum and maximum. |
| `cdf(x)` | Estimate the fraction of observations ≤ `x`. Both query functions return NaN on an empty digest. |
| `count()`, `size()` | Observation count and compressed centroid count respectively |
| `merge(other)` | Combine another digest. Self-merge throws. The receiving budget determines the result size. |
| `release_workspace()` | Finish pending work and discard temporary buffers. Later writes can allocate again. |
| `clear()` | Reset the digest for reuse. |

For a batch in memory, the parallel builder gives each worker a contiguous
shard and combines them in a fixed tree. A fixed worker count and input order
give repeatable results on the same build. The default chooses a worker count
using the hardware and input size, with a ceiling of 64.

```cpp
#include <tailquant/parallel.hpp>

void example() {
    const double data[] = {4, 8, 15, 16, 23, 42};
    auto summary = tailquant::build_parallel(data, 100, 2);
    auto bytes = summary.serialize();
    auto restored = tailquant::TDigest::deserialize(bytes);
    restored.add(99);
}
```

A digest can perform lazy work even during a const query. Call
`release_workspace()` before sharing it with concurrent readers. Synchronize
any subsequent writes. Snapshots use a versioned little-endian format with
a 32-byte header and 16 bytes per centroid.

## Limits

Compression discards information. Input order, the timing of queries, merge
order and unusually large multiplicities can all affect accuracy. Exact
answers for repeated values are preserved when all distinct values fit the
budget before any information has been lost. There is no universal error
bound. For a rolling window, keep separate time buckets and merge the active
ones. Individual observations cannot be deleted from a digest.
