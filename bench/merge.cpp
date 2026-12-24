#include <tailquant/tdigest.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using tailquant::TDigest;
using Stream = std::span<const double>;

TDigest merge_four(Stream input, std::size_t compression) {
    TDigest result(compression);
    const auto width = input.size() / 4;
    const auto extra = input.size() % 4;
    for (std::size_t i = 0; i < 4; ++i) {
        const auto n = width + (i < extra);
        TDigest part(compression);
        part.add(input.first(n));
        result.merge(part);
        input = input.subspan(n);
    }
    return result;
}

double rank_error_ppm(Stream sorted, double q, double estimate) {
    const auto [first, last] = std::equal_range(sorted.begin(), sorted.end(), estimate);
    const double n = static_cast<double>(sorted.size());
    const double lo = (first - sorted.begin()) / n;
    const double hi = (last - sorted.begin()) / n;
    return std::max({lo - q, q - hi, 0.0}) * 1e6;
}

void report(const std::string& name, Stream sorted, const TDigest& digest, int shards) {
    if (digest.count() != sorted.size()) throw std::runtime_error("sample count mismatch");
    std::cout << std::quoted(name, '"', '"') << ',' << digest.compression() << ',' << shards
              << ',' << digest.count() << ',' << digest.size();
    for (double q : {0.5, 0.9, 0.99, 0.999, 0.9999}) {
        std::cout << ',' << rank_error_ppm(sorted, q, digest.quantile(q));
    }
    // ceil(999 * n / 1000) = n - floor(n / 1000) in one-based ranks.
    const double exact = sorted[sorted.size() - sorted.size() / 1000 - 1];
    const double estimate = digest.quantile(0.999);
    std::cout << ',' << exact << ',' << estimate << ',' << std::abs(estimate - exact) << '\n';
}

void benchmark(const std::filesystem::path& path) {
    const auto name = path.filename().string();
    std::ifstream input(path);
    if (!input) throw std::runtime_error("cannot open " + name);
    std::vector<double> data;
    while (input >> std::ws && !input.eof()) {
        double value;
        if (!(input >> value) || !std::isfinite(value)) {
            throw std::runtime_error("expected finite numbers in " + name);
        }
        data.push_back(value);
    }
    if (input.bad() || data.empty()) throw std::runtime_error("unreadable or empty file " + name);

    auto sorted = data;
    std::sort(sorted.begin(), sorted.end());
    for (std::size_t compression : {100, 256}) {
        TDigest direct(compression);
        direct.add(data);
        report(name, sorted, direct, 1);
        report(name, sorted, merge_four(data, compression), 4);
    }
}

}  // namespace

int main(int argc, char** argv) try {
    if (argc < 2) throw std::invalid_argument("usage: tq_merge input.txt [input2.txt ...]");
    std::cout << std::setprecision(15)
              << "file,compression,shards,n,centroids,p50_rank_error_ppm,p90_rank_error_ppm,"
              << "p99_rank_error_ppm,p99.9_rank_error_ppm,p99.99_rank_error_ppm,"
              << "p99.9_exact,p99.9_estimate,p99.9_abs_error\n";
    for (int i = 1; i < argc; ++i) benchmark(argv[i]);
} catch (const std::exception& e) {
    std::cerr << "tq_merge: " << e.what() << '\n';
    return 1;
}
