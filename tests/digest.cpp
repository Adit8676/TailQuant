#include <tailquant/tdigest.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using tailquant::TDigest;

#define CHECK(condition) do { if (!(condition)) throw std::runtime_error( \
    "line " + std::to_string(__LINE__) + " failed: " #condition); } while (false)

template<class Error = std::invalid_argument, class F>
void rejects(F f) {
    try { f(); }
    catch (const Error&) { return; }
    throw std::runtime_error("expected an exception");
}

void edge_cases() {
    const double inf = std::numeric_limits<double>::infinity();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    rejects([] { TDigest d(7); });
    rejects([] { TDigest d(1'000'001); });
    TDigest d;
    CHECK(d.count() == 0 && d.size() == 0);
    CHECK(std::isnan(d.quantile(0.5)) && std::isnan(d.cdf(3)));
    rejects([&] { d.add(nan); });
    rejects([&] { d.add(-inf); });
    rejects([&] { d.add_repeated(2, 0); });
    rejects([&] { (void)d.quantile(nan); });
    rejects([&] { (void)d.quantile(1.001); });
    rejects([&] { d.merge(d); });
    d.add(4);
    CHECK(d.count() == 1 && d.quantile(0.1) == 4);
    CHECK(d.cdf(4) == 1 && d.cdf(3) == 0 && std::isnan(d.cdf(nan)));
    d.clear();
    CHECK(std::isnan(d.min()) && std::isnan(d.max()));
    d.add_repeated(-1, std::uint64_t{1} << 52);
    rejects<std::overflow_error>([&] { d.add(0); });
    CHECK(d.max() == -1);
    d.clear();
    const double huge = std::numeric_limits<double>::max();
    for (int i = 1; i <= 1000; ++i) {
        const double x = huge * (i / 1000.0);
        d.add(x);
        d.add(-x);
    }
    CHECK(d.min() == -huge && d.max() == huge);
    for (int i = 0; i <= 100; ++i) CHECK(std::isfinite(d.quantile(i / 100.0)));
    CHECK(std::abs(d.cdf(0) - 0.5) < 0.02);
}

void point_masses() {
    TDigest d(8);
    for (int i = 0; i < 5000; ++i) d.add(i % 5);
    CHECK(d.size() == 5 && d.count() == 5000);
    for (int i = 0; i < 5; ++i) {
        CHECK(d.quantile((i + 1) / 5.0) == i);
        CHECK(d.cdf(i + 0.5) == (i + 1) / 5.0);
    }
    d.clear();
    d.add(1);
    d.add_repeated(2, 1'000'000);
    CHECK(d.quantile(0.05) == 2);
    CHECK(d.cdf(1.5) == 1.0 / 1'000'001);
    CHECK(d.cdf(2) == 1);
}

void check_order(const TDigest& d, const std::vector<double>& sorted) {
    CHECK(d.count() == sorted.size() && d.size() <= d.compression());
    CHECK(d.quantile(0) == sorted.front() && d.quantile(1) == sorted.back());
    double value = sorted.front(), probability = 0;
    for (int i = 0; i <= 1000; ++i) {
        double q = i / 1000.0;
        double x = d.quantile(q);
        CHECK(x >= value && x <= sorted.back());
        CHECK(d.cdf(x) >= probability && d.cdf(x) <= 1);
        value = x;
        probability = d.cdf(x);
    }
    for (double q : {0.0001, 0.001, 0.01, 0.5, 0.99, 0.999, 0.9999}) {
        const auto it = std::lower_bound(sorted.begin(), sorted.end(), d.quantile(q));
        const double error = std::abs((it - sorted.begin()) / double(sorted.size()) - q);
        CHECK(error < (q >= 0.01 && q <= 0.99 ? 0.005 : 0.0005));
    }
}

void streams() {
    std::mt19937_64 rng(73);
    std::lognormal_distribution<double> sample(0, 1.4);
    std::vector<double> xs(120'000);
    for (auto& x : xs) x = sample(rng);
    auto sorted = xs;
    std::sort(sorted.begin(), sorted.end());
    TDigest d, left, right;
    const auto bytes = d.reserved_bytes();
    d.add(xs);
    check_order(d, sorted);
    CHECK(bytes == d.reserved_bytes());
    left.add(std::span(xs).first(42'003));
    right.add(std::span(xs).subspan(42'003));
    left.merge(right);
    check_order(left, sorted);
    CHECK(right.count() == xs.size() - 42'003);
    d.clear();
    d.add(sorted);
    check_order(d, sorted);
    d.clear();
    for (auto it = sorted.rbegin(); it != sorted.rend(); ++it) d.add(*it);
    check_order(d, sorted);
}

void curved_distribution() {
    // Exponential quantile curve over a grid independent of the benchmark.
    TDigest d(80);
    constexpr int n = 80'000;
    for (int i = 0; i < n; ++i) d.add(std::exp(6.0 * i / n));
    for (int i = 50; i <= 950; ++i) {
        const double q = i / 1000.0;
        const double x = d.quantile(q);
        CHECK(std::abs(d.cdf(x) - q) < 1e-10);
        CHECK(std::abs(std::log(x) / 6 - q) < 0.001);
    }
    const double old = d.quantile(0.5);
    const auto bytes = d.reserved_bytes();
    const auto before = d.serialize();
    d.release_workspace();
    CHECK(d.reserved_bytes() < bytes && d.serialize() == before);
    CHECK(old == d.quantile(0.5));
    d.add_repeated(1'000, n * 2);
    CHECK(d.quantile(0.5) == 1'000 && d.quantile(0.5) > old);
    // The old maximum is no longer an endpoint. A mixed centroid can spread
    // some mass into the gap. Exact gap checks belong to point_masses().
    CHECK(std::abs(d.cdf(900) - 1.0 / 3) < 1e-4);
    d.add(2000);
    CHECK(d.quantile(1) == 2000 && d.size() <= d.compression());
}

int main() {
    try {
        edge_cases();
        point_masses();
        streams();
        curved_distribution();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
