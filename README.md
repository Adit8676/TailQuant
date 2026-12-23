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
