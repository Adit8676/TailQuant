# TailQuant

A C++20 streaming t-digest for estimating percentiles and cumulative probabilities.
It keeps a fixed centroid budget, sorts only new samples, and indexes the cumulative
weight of each centroid for binary search.

```cpp
#include <tailquant/tdigest.hpp>

tailquant::TDigest digest(100);
digest.add(12.0);
digest.add_repeated(18.0, 5);
digest.add(24.0);
double p99 = digest.quantile(0.99);
double at_most_18 = digest.cdf(18.0);
```

Build with a C++20 compiler and CMake 3.20 or newer.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

## Try it

Pipe whitespace-separated values to `tq`. The arguments are probabilities.

```sh
echo "12 18 18 18 18 18 24" | ./build/tq 0.5 0.99
```

```csv
quantile,value
0.5,18
0.99,24
```

## Parallel builds and snapshots

For a batch in memory, give each worker its own digest. The builder partitions the
input into contiguous ranges and merges the results in a fixed tree. Holding the
worker count and input order fixed makes the output repeatable on the same build.

```cpp
#include <tailquant/parallel.hpp>

const double data[] = {4, 8, 15, 16, 23, 42};
auto summary = tailquant::build_parallel(data, 100, 2);
auto bytes = summary.serialize();
auto restored = tailquant::TDigest::deserialize(bytes);
restored.add(99);
```

Snapshots store the compression, count, extrema and weighted means. They are
little-endian, with a 32-byte header and 16 bytes per centroid. Observations
must be finite. The count limit is 2^52 so half-integer ranks remain exact.

The implementation follows the merging approach described by
[Dunning and Ertl](https://arxiv.org/abs/1902.04023), with a custom symmetric
polynomial scale. Accuracy depends on the input distribution and merge order.

## Benchmarks

[Reproduce the comparison](bench/README.md) or inspect the [raw runs](bench/results.csv).
On an Intel Core i3-1115G4 under Ubuntu 24.04 in WSL2 with GCC 13.3
(`-O3 -DNDEBUG`), the initial comparison used one million samples,
100 centroids and five timed repetitions per workload. Both engines ran on
one thread in the same executable.

| Engine | Random samples/s | Queries/s | Worst p90 rank error | Worst p99.9 rank error |
|---|---:|---:|---:|---:|
| TailQuant | 5.34 M | 6.46 M | 833 ppm | 46 ppm |
| [TDigest](https://github.com/Grimreaper00025/TDigest/tree/a6429605386711b1bca1c7e30035e115f48373ef) | 4.90 M | 3.18 M | 362 ppm | 327 ppm |

The lower p99.9 error comes with higher p90 error on this suite. TailQuant
retained 13,744 bytes after compression, including its reusable workspace.
TDigest retained 1,704 bytes. These are post-compression sizes, excluding
temporary allocations.
