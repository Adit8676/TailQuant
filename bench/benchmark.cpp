#include <tailquant/tdigest.hpp>
#ifdef TAILQUANT_WITH_DATASKETCHES
#include <kll_sketch.hpp>
#include <tdigest.hpp>
#endif

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using Samples = std::vector<double>;
constexpr std::array probabilities{0.0001, 0.001, 0.01, 0.5, 0.9, 0.99, 0.999, 0.9999};
constexpr std::array distributions{"uniform", "normal", "exponential", "lognormal", "bimodal"};

Samples generate(std::size_t n, std::size_t kind, std::uint64_t seed) {
    std::mt19937_64 random(seed);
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

Samples read_samples(const char* path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open sample file");
    Samples samples;
    while (in >> std::ws && in.peek() != EOF) {
        double value;
        if (!(in >> value) || !std::isfinite(value)) {
            throw std::runtime_error("expected finite numbers in sample file");
        }
        samples.push_back(value);
    }
    if (in.bad() || samples.empty()) throw std::runtime_error("unreadable or empty sample file");
    return samples;
}

struct Workload {
    const Samples& stream;
    const Samples& sorted;
    const Samples& queries;
    const char* distribution;
    const char* order;
    std::size_t compression;
    std::size_t trial;
    std::uint64_t seed;
};

template<class Sketch>
double quantile(const Sketch& sketch, double q) {
    if constexpr (requires { sketch.quantile(q); }) return sketch.quantile(q);
    else return sketch.get_quantile(q);
}

template<class Sketch>
void measure(const Workload& w, const char* engine, bool warmup) {
    const auto start = Clock::now();
    auto sketch = [&] {
        if constexpr (std::is_same_v<Sketch, tailquant::TDigest>) return Sketch(w.compression);
        else return Sketch{};
    }();
    for (double v : w.stream) {
        if constexpr (requires { sketch.add(v); }) sketch.add(v);
        else sketch.update(v);
    }
    // Force lazy compression and index construction before timing repeated reads.
    double checksum = quantile(sketch, 0.5);
    const auto built = Clock::now();
    for (double q : w.queries) checksum += quantile(sketch, q);
    const auto end = Clock::now();

    if (!std::isfinite(checksum)) throw std::runtime_error("non-finite checksum");
    if (warmup) return;
    const double build_s = std::chrono::duration<double>(built - start).count();
    const double query_s = std::chrono::duration<double>(end - built).count();
    const auto n = w.sorted.size();
    std::cout << engine << ',';
    if constexpr (requires { sketch.get_k(); }) std::cout << sketch.get_k();
    else std::cout << sketch.compression();
    std::cout << ',' << w.distribution << ',' << w.order << ',' << n << ',' << w.trial
              << ',' << w.seed << ',' << w.queries.size() << ',' << sketch.serialize().size()
              << ',' << n / build_s / 1e6 << ',' << w.queries.size() / query_s / 1e6
              << ',' << checksum;
    for (double q : probabilities) {
        const auto x = quantile(sketch, q);
        if (!std::isfinite(x)) throw std::runtime_error("non-finite estimate");
        const auto [low, high] = std::equal_range(w.sorted.begin(), w.sorted.end(), x);
        const double lower = (low - w.sorted.begin()) / double(n);
        const double upper = (high - w.sorted.begin()) / double(n);
        const double rank_error = std::max({lower - q, q - upper, 0.0});
        const auto rank = static_cast<std::size_t>(std::ceil(q * n)) - 1;
        const double exact = w.sorted[rank];
        std::cout << ',' << rank_error << ',' << std::abs(exact - x);
        if (q == 0.999) std::cout << ',' << exact << ',' << x;
    }
    std::cout << '\n';
}

void run(const Workload& w) {
    using Run = void (*)(const Workload&, const char*, bool);
    struct Engine {
        const char* name;
        Run measure;
        std::size_t compression = 100;
    };
    const Engine engines[] = {
        {"tailquant", measure<tailquant::TDigest>},
#ifdef TAILQUANT_WITH_DATASKETCHES
        {"apache_tdigest", measure<datasketches::tdigest<double>>},
        {"apache_kll", measure<datasketches::kll_sketch<double>>},
#endif
        {"tailquant", measure<tailquant::TDigest>, w.compression},
    };
    const auto count = std::size(engines) - (w.compression == 100);
    auto pass = [&](bool warmup) {
#ifdef TAILQUANT_WITH_DATASKETCHES
        // In 5.3.1 KLL draws compaction bits from its own thread-local engine.
        datasketches::random_utils::random_bit.seed(static_cast<std::uint32_t>(7137 + w.trial));
#endif
        for (std::size_t i = 0; i < count; ++i) {
            const auto& engine = engines[(i + w.trial - 1) % count];
            auto workload = w;
            workload.compression = engine.compression;
            engine.measure(workload, engine.name, warmup);
        }
    };
    if (w.trial == 1) pass(true);
    pass(false);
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
    if (argc > 5) throw std::invalid_argument(
        "usage: tq_bench [samples [trials [extra_compression [input.txt]]]]\n"
        "       tq_bench --file input.txt [trials [extra_compression]]");
    const bool file_only = argc > 1 && std::string_view(argv[1]) == "--file";
    if (file_only && argc < 3) throw std::invalid_argument("--file requires an input path");
    const auto n = !file_only && argc > 1 ? number(argv[1]) : 1'000'000;
    const int trial_arg = file_only ? 3 : 2;
    const auto trials = argc > trial_arg ? number(argv[trial_arg]) : 8;
    const auto compression = argc > trial_arg + 1 ? number(argv[trial_arg + 1]) : 256;
    if (trials > 1000) throw std::invalid_argument("at most 1000 trials");
    const auto queries = generate(200'000, 0, 1776);
    const auto input = file_only ? read_samples(argv[2])
        : (argc > 4 ? read_samples(argv[4]) : Samples{});
    auto reference = input;
    std::sort(reference.begin(), reference.end());

    std::cout << std::setprecision(15)
              << "engine,parameter,distribution,order,n,trial,seed,queries,snapshot_bytes,"
              << "build_mps,query_mps,checksum";
    for (double q : probabilities) {
        std::cout << ",rank_" << q << ",abs_" << q;
        if (q == 0.999) std::cout << ",exact_p999,estimate_p999";
    }
    std::cout << '\n';
    for (std::size_t trial = 1; trial <= trials; ++trial) {
        for (std::size_t k = 0; !file_only && k < distributions.size(); ++k) {
            const auto seed = 8676 + distributions.size() * (trial - 1) + k;
            auto data = generate(n, k, seed);
            auto sorted = data;
            std::sort(sorted.begin(), sorted.end());
            auto benchmark = [&](const Samples& stream, const char* order) {
                run({stream, sorted, queries, distributions[k], order, compression, trial, seed});
            };
            benchmark(data, "random");
            benchmark(sorted, "ascending");
            std::reverse_copy(sorted.begin(), sorted.end(), data.begin());
            benchmark(data, "descending");
        }
        if (!input.empty()) {
            run({input, reference, queries, "file", "original", compression, trial, 0});
        }
    }
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
