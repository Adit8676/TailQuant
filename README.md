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

TailQuant was measured alongside the t-digest and KLL implementations in
[Apache DataSketches C++ 5.3.1](https://github.com/apache/datasketches-cpp/releases/tag/5.3.1).
All four configurations ran single-threaded in the same executable. Each
received the same inputs and query probabilities.

| Implementation | Random input (M/s) | Queries (M/s) | p99.9 rank error (ppm) | Serialized bytes |
|:---|---:|---:|---:|---:|
| TailQuant, compression 100 | 15.95 | 18.22 | 7 | 1,520 |
| TailQuant, compression 256 | 14.07 | 15.46 | 4 | 3,776 |
| Apache t-digest, k = 200 | 9.95 | 3.89 | 4 | 4,256 |
| Apache KLL, k = 200 | 24.75 | 14.03 | 443.5 | 5,000 |

These are medians from eight trials on five synthetic distributions with
one million values each. The input column uses random order. The other
columns include random, ascending and descending orders. One part per
million (ppm) corresponds to one position in the sorted sample. The
parameters have different meanings, so the table includes actual snapshot sizes.

**Market data.** Across [1,114,623 BTC/USDT spot trades](bench/README.md#prepare-the-trade-data)
from January 1, 2024, the exact p99.9 trade value was 46,717.42 USDT.
TailQuant at its default compression estimated 48,170.68 USDT. Apache
t-digest came closest at 46,769.06 USDT. KLL ingested the most trades
per second. The results cover one trading day and one machine.

[Method, hardware and full results](bench/README.md) ·
[Raw measurements](bench/results.csv) ·
[Reproduce the run](bench/README.md#reproduce-the-run)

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
