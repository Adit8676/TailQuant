#include <tailquant/parallel.hpp>

#include <algorithm>
#include <future>
#include <thread>

namespace tailquant {
namespace {

TDigest build_range(std::span<const double> values, std::size_t compression,
                    std::size_t workers) {
    if (workers == 1) {
        TDigest result(compression);
        result.add(values);
        result.compress();
        return result;
    }

    // Assign the remainder to the first shards. Computing the quotient first
    // keeps the split in range even when values.size() * left would overflow.
    const auto left = workers / 2;
    const auto split = (values.size() / workers) * left +
                       std::min(values.size() % workers, left);

    // Each split starts one task and uses the current thread for the other.
    // The future also waits for its task if the current branch throws.
    auto right = std::async(std::launch::async, build_range, values.subspan(split),
                            compression, workers - left);
    auto result = build_range(values.first(split), compression, left);
    result.merge(right.get());
    result.compress();
    return result;
}

}  // namespace

TDigest build_parallel(std::span<const double> values, std::size_t compression,
                       std::size_t workers) {
    constexpr std::size_t max_workers = 64;
    constexpr std::size_t min_auto_shard = 16'384;
    if (workers == 0) {
        workers = std::min<std::size_t>(std::thread::hardware_concurrency(),
                                        values.size() / min_auto_shard);
    }
    workers = std::max<std::size_t>(1, std::min({workers, values.size(), max_workers}));
    return build_range(values, compression, workers);
}

}  // namespace tailquant
