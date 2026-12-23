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

The implementation follows the merging approach described by
[Dunning and Ertl](https://arxiv.org/abs/1902.04023), with a custom symmetric
polynomial scale. Accuracy depends on the input distribution and merge order.
