#include <tailquant/tdigest.hpp>
#ifdef TAILQUANT_BASELINE
#include <tdigest.h>
#endif

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using Samples = std::vector<double>;
constexpr std::array probabilities{0.0001, 0.001, 0.01, 0.5, 0.9, 0.99, 0.999, 0.9999};
constexpr std::array distributions{"uniform", "normal", "exponential", "lognormal", "bimodal"};
constexpr std::array orders{"random", "ascending", "descending"};
constexpr std::uint64_t seed = 8676;

Samples generate(std::size_t n, std::size_t kind, std::uint64_t base = seed) {
    std::mt19937_64 random(base + kind);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    std::normal_distribution<double> normal(0.0, 1.0);
    std::exponential_distribution<double> exponential(1.0);
    std::lognormal_distribution<double> lognormal(0.0, 1.5);
    Samples samples(n);
    for (auto& x : samples) {
        switch (kind) {
        case 0: x = uniform(random); break;
        case 1: x = normal(random); break;
        case 2: x = exponential(random); break;
        case 3: x = lognormal(random); break;
        case 4: {
            const double offset = uniform(random) < 0.5 ? -3 : 3;
            x = offset + normal(random);
            break;
        }
        }
    }
    return samples;
}

struct Workload {
    const Samples& stream;
    const Samples& sorted;
    const Samples& queries;
    const char* distribution;
    const char* order;
    std::size_t budget;
};

std::size_t retained_bytes(const tailquant::TDigest& d) {
    return d.reserved_bytes();
}

#ifdef TAILQUANT_BASELINE
std::size_t retained_bytes(const ::TDigest& d) {
    return sizeof(d) + d.centroids().capacity() * sizeof(::TDigest::Centroid);
}
#endif

template<class Digest>
void run(const Workload& w, const char* name, std::size_t trial) {
    const auto start = Clock::now();
    Digest digest(w.budget);
    for (double v : w.stream) digest.add(v);
    digest.compress();
    const auto built = Clock::now();
    double checksum = 0;
    for (double q : w.queries) checksum += digest.quantile(q);
    const auto end = Clock::now();

    const double build_s = std::chrono::duration<double>(built - start).count();
    const double query_s = std::chrono::duration<double>(end - built).count();
    if (!std::isfinite(checksum)) throw std::runtime_error("non-finite checksum");
    if (trial == 0) return;  // Warm up both paths before recording timings.
    const auto n = w.sorted.size();
    std::cout << name << ',' << w.distribution << ',' << w.order << ',' << n << ','
              << w.budget << ',' << trial << ',' << digest.size() << ','
              << retained_bytes(digest) << ',' << digest.serialize().size() << ','
              << n / build_s / 1e6 << ',' << w.queries.size() / query_s / 1e6
              << ',' << checksum;
    for (double q : probabilities) {
        const auto x = digest.quantile(q);
        const auto [low, high] = std::equal_range(w.sorted.begin(), w.sorted.end(), x);
        const double lower = (low - w.sorted.begin()) / double(n);
        const double upper = (high - w.sorted.begin()) / double(n);
        const double rank_error = std::max({lower - q, q - upper, 0.0});
        const auto rank = static_cast<std::size_t>(std::ceil(q * n)) - 1;
        const double exact = w.sorted[rank];
        std::cout << ',' << rank_error << ',' << std::abs(exact - x);
    }
    std::cout << ',';
    if constexpr (requires { digest.release_workspace(); }) {
        digest.release_workspace();
        std::cout << digest.reserved_bytes();
    }
    std::cout << '\n';
}

std::size_t number(std::string_view text) {
    std::size_t result = 0;
    const auto last = text.data() + text.size();
    const auto [end, ec] = std::from_chars(text.data(), last, result);
    if (ec != std::errc{} || end != last || !result) {
        throw std::invalid_argument("expected a positive integer");
    }
    return result;
}

}  // namespace

int main(int argc, char** argv) try {
    if (argc > 4) throw std::invalid_argument("usage: tq_bench [samples [repeats [compression]]]");
    const auto n = argc > 1 ? number(argv[1]) : 1'000'000;
    const auto repeats = argc > 2 ? number(argv[2]) : 5;
    const auto budget = argc > 3 ? number(argv[3]) : 100;
    if (repeats > 1000) throw std::invalid_argument("at most 1000 repetitions");
    const auto queries = generate(200'000, 0, 1776);
    std::cout << std::setprecision(12)
              << "engine,distribution,order,n,budget,trial,centroids,retained_bytes,"
              << "snapshot_bytes,build_mps,query_mps,checksum";
    for (double q : probabilities) std::cout << ",rank_" << q << ",abs_" << q;
    std::cout << ",released_bytes\n";
    for (std::size_t k = 0; k < distributions.size(); ++k) {
        auto data = generate(n, k);
        auto sorted = data;
        std::sort(sorted.begin(), sorted.end());
        for (int order = 0; order < 3; ++order) {
            if (order == 1) data = sorted;
            if (order == 2) std::reverse(data.begin(), data.end());
            const Workload w{data, sorted, queries, distributions[k], orders[order], budget};
            for (std::size_t trial = 0; trial <= repeats; ++trial) {
#ifdef TAILQUANT_BASELINE
                if (trial % 2 == 0) run<::TDigest>(w, "baseline", trial);
#endif
                run<tailquant::TDigest>(w, "tailquant", trial);
#ifdef TAILQUANT_BASELINE
                if (trial % 2 == 1) run<::TDigest>(w, "baseline", trial);
#endif
            }
        }
    }
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
