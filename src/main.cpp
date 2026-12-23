#include <tailquant/tdigest.hpp>

#include <charconv>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

template<class T>
T number(std::string_view s) {
    T value{};
    const auto last = s.data() + s.size();
    const auto [end, error] = std::from_chars(s.data(), last, value);
    if (error != std::errc{} || end != last) {
        throw std::invalid_argument("invalid number: " + std::string(s));
    }
    return value;
}

}  // namespace

int main(int argc, char** argv) try {
    std::size_t compression = 100;
    std::vector<double> queries;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--help") {
            std::cout << "Usage: tq [--compression N] [q ...]\n"
                      << "Read whitespace-separated numbers from stdin. "
                      << "Default quantiles: 0.5 0.9 0.99 0.999\n";
            return 0;
        }
        if (arg == "--compression") {
            if (++i == argc) throw std::invalid_argument("missing compression");
            compression = number<std::size_t>(argv[i]);
        } else {
            const double q = number<double>(arg);
            if (!(q >= 0 && q <= 1)) throw std::invalid_argument("expected a quantile in [0,1]");
            queries.push_back(q);
        }
    }
    if (queries.empty()) queries = {0.5, 0.9, 0.99, 0.999};

    tailquant::TDigest digest(compression);
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::string token;
    while (std::cin >> token) digest.add(number<double>(token));
    if (std::cin.bad()) throw std::runtime_error("failed to read stdin");
    if (!digest.count()) throw std::invalid_argument("empty input");

    std::cout << "quantile,value\n" << std::setprecision(15);
    for (double q : queries) std::cout << q << ',' << digest.quantile(q) << '\n';
} catch (const std::exception& e) {
    std::cerr << "tq: " << e.what() << '\n';
    return 1;
}
