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

| Implementation | Random ingest (M/s) | Queries (M/s) | Synthetic p99.9 rank error (median) |
|:---|---:|---:|---:|
| TailQuant (100) | 24.61 | 26.73 | 5 ppm |
| TailQuant (256) | 33.23 | 25.37 | 3 ppm |
| Apache t-digest (200) | 10.75 | 4.24 | 4 ppm |
| Apache KLL (200) | 27.56 | 14.70 | 443.5 ppm |

On one million BTC/USDT trades from January 1, 2024, the exact p99.9 trade
value was 46,717.42 USDT. TailQuant at compression 256 estimated 46,704.37
USDT, an absolute error of 13.05 USDT. The Apache t-digest estimate was
46,769.06 USDT, an absolute error of 51.64 USDT.

I also checked two additional trading days. At compression 256, TailQuant’s
p99.9 absolute error was 123.64 USDT on January 2 and 186.93 USDT on January 3.
Those dates were held out from the scale adjustment. Four shard merges had
different results again, so the final README records sequential and merged
measurements separately.

This is one synthetic suite and three days on one machine. The measured error
depends on the distribution, rank and merge order. TailQuant retained 4,096
serialized bytes at compression 256, compared with 4,480 bytes for Apache
t-digest. Its resident and temporary memory use is larger.

[Detailed method, merge results and raw data](bench/README.md) ·
[Benchmark source](bench/benchmark.cpp) ·
[512 public-library measurements](bench/results.csv)

## Design

TailQuant buffers up to 9K observations for centroid budget K. Ascending
batches avoid sorting. Descending batches reverse in place. Larger unordered
batches use an eight-pass radix sort. A rank scale gives smaller centroids
more space near both tails. The query index is built lazily and reused until
the next write.

Storage stays O(K) as the stream grows. Insertion is amortized across the
buffer flushes. Once its index is built, a quantile query takes O(log K).
Centroids summarize data, so input order and merge order affect estimates.
The t-digest does not promise a universal error bound.

The implementation follows the merging approach in
[Dunning and Ertl’s t-digest paper](https://arxiv.org/abs/1902.04023).
For API, parallel construction, snapshots and the reproducible benchmark,
see [the full documentation](bench/README.md).
