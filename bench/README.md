# Reproducing the comparison

The benchmark is optional. With only a C++20 toolchain and CMake, these commands
produce a TailQuant-only CSV. Run from the repository root in a POSIX shell.

```sh
cmake -S . -B build/solo -DCMAKE_BUILD_TYPE=Release -DTAILQUANT_BENCHMARK=ON
cmake --build build/solo --target tq_bench -j 2
./build/solo/tq_bench 1000000 5 100 > build/solo.csv
python3 bench/report.py build/solo.csv
```

For a paired run, point CMake at the pinned
[TDigest baseline](https://github.com/Grimreaper00025/TDigest/tree/a6429605386711b1bca1c7e30035e115f48373ef).
The build compiles its original `src/tdigest.cpp` alongside the harness. No
third-party sources are copied into TailQuant. Python 3.9+ is only used to
format the CSV.

```sh
git clone https://github.com/Grimreaper00025/TDigest.git build/baseline
git -C build/baseline checkout --detach a6429605386711b1bca1c7e30035e115f48373ef
cmake -S . -B build/paired -DCMAKE_BUILD_TYPE=Release \
  -DTAILQUANT_BENCHMARK=ON -DTAILQUANT_BASELINE="$PWD/build/baseline"
cmake --build build/paired --target tq_bench -j 2
./build/paired/tq_bench 1000000 5 100 > build/run.csv
python3 bench/report.py build/run.csv
```

## Protocol

The arguments are sample count, measured repetitions and centroid budget.
Both libraries use their default buffers. The benchmark feeds the same
single-threaded `add(double)` loop into each implementation. The wall clock
includes construction, insertion and a final compression. A separate interval
times 200,000 uniformly distributed quantile requests against the compressed
digest. The checksum is written to the CSV to keep the queries observable.

One warm-up per engine precedes the recorded runs for every workload. The
harness alternates which engine goes first. Data generation, sorting the exact
reference, validation, serialization, and file output stay outside both timers.
Each repetition reuses the same data. It measures timing variation, not the
variation in estimation error across random seeds.

| Distribution | Parameters |
|---|---|
| Uniform | 0 to 1 |
| Normal | Mean 0, standard deviation 1 |
| Exponential | Rate 1 |
| Lognormal | Underlying normal has mean 0 and standard deviation 1.5 |
| Bimodal | Equal mixture of unit normals centered at −3 and 3 |

The generator is `std::mt19937_64`, seeded with 8676 through 8680 in table
order and 1776 for queries. Distribution transforms can differ across C++
standard libraries. Each distribution runs in generated, ascending and
descending order.

## Reading the CSV

- `build_mps` and `query_mps` give millions of samples or queries per second.
  The report takes a median across repetitions of each workload, then the
  median of those workload medians. Build rates are grouped by input order.
- For prediction `x` at probability `q`, `rank_*` is the distance from `q`
  to the interval `[count(v < x)/n, count(v <= x)/n]`. This handles tied
  observations. Multiply by one million for parts per million (ppm).
- `abs_*` is the absolute difference in data units between the prediction
  and sorted observation number `ceil(q * n)`, counting from one.
- `retained_bytes` includes the digest object and its vector capacities **after**
  final compression. It excludes allocator overhead and temporary allocations.
  It measures neither peak memory nor process RSS.
- `snapshot_bytes` is the actual byte count returned by each serializer.
  The two formats differ. Neither is intended to load the other's files.
- `released_bytes` records the retained size after calling TailQuant's
  `release_workspace()` outside the timers. The baseline has no equivalent
  operation so this column is empty for its rows.
