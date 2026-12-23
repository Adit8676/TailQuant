#include <tailquant/parallel.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using tailquant::build_parallel;
using tailquant::TDigest;

#define CHECK(condition) do { if (!(condition)) throw std::runtime_error( \
    "line " + std::to_string(__LINE__) + " failed: " #condition); } while (false)

void check_same(const TDigest& a, const TDigest& b) {
    CHECK(a.count() == b.count() && a.size() == b.size());
    for (int i = 0; i <= 1000; ++i) {
        const double q = i / 1000.0;
        const double x = a.quantile(q);
        CHECK(x == b.quantile(q));
        CHECK(a.cdf(x) == b.cdf(x));
    }
}

void check_ranks(const TDigest& d, const std::vector<double>& sorted) {
    CHECK(d.count() == sorted.size() && d.size() <= d.compression());
    CHECK(d.min() == sorted.front() && d.max() == sorted.back());
    CHECK(d.quantile(0) == d.min() && d.quantile(1) == d.max());
    for (double q : {0.001, 0.01, 0.1, 0.5, 0.9, 0.99, 0.999}) {
        const auto it = std::lower_bound(sorted.begin(), sorted.end(), d.quantile(q));
        const double rank = (it - sorted.begin()) / double(sorted.size());
        CHECK(std::abs(rank - q) < 0.005);
    }
}

void parallel_builds() {
    const auto empty = build_parallel({});
    CHECK(empty.count() == 0 && empty.size() == 0 && std::isnan(empty.quantile(0.5)));
    const double tiny[] = {4, -2, 5};
    check_same(build_parallel(tiny, 100, 1000), build_parallel(tiny, 100, 3));

    // Five shards differ by one sample. The sorted squares give exact ranks.
    std::vector<double> sorted(100'003);
    for (std::size_t i = 0; i < sorted.size(); ++i) sorted[i] = double(i) * i;
    auto values = sorted;
    std::shuffle(values.begin(), values.end(), std::mt19937{83});
    TDigest serial(128);
    serial.add(values);
    check_same(serial, build_parallel(values, 128, 1));
    const auto parallel = build_parallel(values, 128, 5);
    CHECK(parallel.compression() == 128);
    check_ranks(parallel, sorted);
    check_same(parallel, build_parallel(values, 128, 5));
    check_ranks(build_parallel(values), sorted);

    // Only the rightmost async branch sees this invalid sample.
    values.back() = std::numeric_limits<double>::quiet_NaN();
    try {
        (void)build_parallel(values, 128, 5);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("worker failed to propagate invalid_argument for NaN");
}

int main() {
    try {
        parallel_builds();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
