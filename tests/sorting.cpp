#include <tailquant/tdigest.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <vector>

namespace {

void check(bool ok) {
    if (!ok) throw std::runtime_error("sorting or quantile search disagrees with exact data");
}

void exact_points(std::vector<double> values) {
    auto sorted = values;
    std::sort(sorted.begin(), sorted.end());
    auto distinct = sorted;
    distinct.erase(std::unique(distinct.begin(), distinct.end()), distinct.end());
    // Keep every distinct value, so all quantiles must be exact even after
    // the raw batch grows large enough to take the radix path.
    tailquant::TDigest digest(std::max<std::size_t>(8, distinct.size()));
    digest.add(values);
    check(digest.size() == distinct.size());
    check(digest.count() == values.size());
    check(digest.min() == sorted.front() && digest.max() == sorted.back());
    std::size_t start = 0;
    while (start < sorted.size()) {
        const auto end = std::upper_bound(sorted.begin() + start, sorted.end(), sorted[start]);
        const auto stop = static_cast<std::size_t>(end - sorted.begin());
        const double q = (start + 0.5 * (stop - start)) / sorted.size();
        check(digest.quantile(q) == sorted[start]);
        check(digest.cdf(sorted[start]) == double(stop) / sorted.size());
        start = stop;
    }
    check(digest.quantile(0) == sorted.front());
    check(digest.quantile(1) == sorted.back());
}

}  // namespace

int main() try {
    std::mt19937_64 rng(581);
    // Exercise every search size through and across powers of two.
    for (int n = 1; n <= 257; ++n) {
        std::vector<double> values;
        for (int i = 0; i < n; ++i) {
            for (int j = 0; j < 13; ++j) values.push_back(i - n / 2.0);
        }
        std::shuffle(values.begin(), values.end(), rng);
        exact_points(values);
    }
    // Distinct exponents exercise all radix digits and both signs, including
    // subnormals, signed zero and the largest finite magnitudes.
    std::vector<double> points = {0.0, -0.0};
    for (int exponent = -1074; exponent < 1024; exponent += 9) {
        points.push_back(std::ldexp(1.0, exponent));
        points.push_back(-std::ldexp(1.0, exponent));
    }
    points.push_back(std::numeric_limits<double>::max());
    points.push_back(-std::numeric_limits<double>::max());
    std::vector<double> values;
    for (int i = 0; i < 23; ++i) values.insert(values.end(), points.begin(), points.end());
    std::shuffle(values.begin(), values.end(), rng);
    exact_points(values);
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
