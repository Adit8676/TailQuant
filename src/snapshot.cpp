#include <tailquant/tdigest.hpp>

#include <bit>
#include <cmath>
#include <stdexcept>

namespace tailquant {
namespace {

static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559);
constexpr std::uint64_t tag = 0x31445154;  // TQD1 in little endian
constexpr std::uint64_t point_bit = std::uint64_t{1} << 63;
constexpr std::size_t header_bytes = 32;
constexpr std::size_t record_bytes = 16;

void require(bool ok) {
    if (!ok) throw std::invalid_argument("invalid TQD1 snapshot");
}

}  // namespace

std::vector<std::byte> TDigest::serialize() const {
    compress();
    std::vector<std::byte> bytes;
    bytes.reserve(header_bytes + nodes_.size() * record_bytes);
    auto put = [&](std::uint64_t word) {
        for (int i = 0; i < 8; ++i) {
            bytes.push_back(static_cast<std::byte>(word & 255));
            word >>= 8;
        }
    };
    put(tag | (static_cast<std::uint64_t>(compression()) << 32));
    put(count_);
    put(std::bit_cast<std::uint64_t>(min_));
    put(std::bit_cast<std::uint64_t>(max_));
    for (const auto& node : nodes_) {
        put(std::bit_cast<std::uint64_t>(node.mean));
        put(node.weight | (node.point ? point_bit : 0));
    }
    return bytes;
}

TDigest TDigest::deserialize(std::span<const std::byte> bytes) {
    require(bytes.size() >= header_bytes && (bytes.size() - header_bytes) % record_bytes == 0);
    auto get = [&]() {
        std::uint64_t word = 0;
        for (int i = 0; i < 8; ++i) {
            word |= std::to_integer<std::uint64_t>(bytes[i]) << (8 * i);
        }
        bytes = bytes.subspan(8);
        return word;
    };

    const auto header = get();
    require((header & 0xffffffffu) == tag);
    const auto budget = static_cast<std::size_t>(header >> 32);
    const auto count = get();
    const double low = std::bit_cast<double>(get());
    const double high = std::bit_cast<double>(get());
    require(count <= max_count && bytes.size() / record_bytes <= budget);
    if (!count) {
        require(bytes.empty() && std::isnan(low) && std::isnan(high));
        return TDigest(budget);
    }

    require(!bytes.empty() && std::isfinite(low) && std::isfinite(high) && low <= high);
    TDigest digest(budget);
    digest.min_ = low;
    digest.max_ = high;
    double previous = low;
    bool all_points = true;
    while (!bytes.empty()) {
        const double mean = std::bit_cast<double>(get());
        const auto encoded = get();
        const auto weight = encoded & ~point_bit;
        const bool point = (encoded & point_bit) != 0;
        require(mean >= previous && mean <= high);
        require(weight > 0 && weight <= count - digest.count_);
        require(point || weight > 1);
        all_points &= point;
        digest.nodes_.push_back({mean, weight, point});
        digest.centers_.push_back(digest.count_ + 0.5 * weight);
        digest.count_ += weight;
        previous = mean;
    }
    require(digest.count_ == count);
    // A mixed cluster can contain a more extreme value than an adjacent
    // point even when its mean is closer to the center of the distribution.
    if (all_points) {
        require(digest.nodes_.front().mean == low && digest.nodes_.back().mean == high);
    }
    return digest;
}

}  // namespace tailquant
