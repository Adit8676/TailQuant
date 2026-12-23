#pragma once

#include <tailquant/tdigest.hpp>

#include <cstddef>
#include <span>

namespace tailquant {

// Build independent digests over contiguous shards, then merge in a fixed tree.
// workers includes the calling thread. Zero selects a count based on hardware
// and input size. Explicit requests use at most 64 workers and one per sample.
// The input must remain unchanged until this function returns.
[[nodiscard]] TDigest build_parallel(std::span<const double> values,
                                     std::size_t compression = 100,
                                     std::size_t workers = 0);

}  // namespace tailquant
