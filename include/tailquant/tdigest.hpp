#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace tailquant {

// A streaming digest with a hard cap on the number of retained centroids.
// Queries may flush pending data and build a search index. See release_workspace()
// for sharing a digest between readers.
class TDigest {
public:
    explicit TDigest(std::size_t compression = 100);

    void add(double value);
    void add(std::span<const double> values);
    void add_repeated(double value, std::uint64_t occurrences);
    void merge(const TDigest& other);
    void compress() const;
    // Finish lazy work and free ingestion buffers. Safe for concurrent read-only
    // queries afterwards. Adding data again restores the working space.
    void release_workspace();
    void clear() noexcept;

    // q in [0,1]. Exact point masses use the nearest-rank convention.
    [[nodiscard]] double quantile(double q) const;
    // Estimated fraction of observations <= x.
    [[nodiscard]] double cdf(double x) const;

    // Versioned, little-endian snapshots. Loading validates the encoded counts.
    [[nodiscard]] std::vector<std::byte> serialize() const;
    [[nodiscard]] static TDigest deserialize(std::span<const std::byte> bytes);

    [[nodiscard]] std::uint64_t count() const noexcept { return count_; }
    [[nodiscard]] std::size_t compression() const noexcept { return scale_.size(); }
    [[nodiscard]] std::size_t size() const;
    [[nodiscard]] double min() const noexcept { return min_; }
    [[nodiscard]] double max() const noexcept { return max_; }
    // Object and vector capacities, excluding allocator overhead.
    [[nodiscard]] std::size_t reserved_bytes() const noexcept;

private:
    struct Centroid {
        double mean;
        std::uint64_t weight;
        bool point;  // All observations are known to be exactly equal.
    };
    struct Knot {
        double rank;
        double bend;  // Quadratic correction for the interval to the right.
    };

    // Half-integer midpoint ranks are exactly representable through this count.
    static constexpr std::uint64_t max_count = std::uint64_t{1} << 52;
    static constexpr double nan = std::numeric_limits<double>::quiet_NaN();

    template<class T>
    void combine(std::span<const T> sorted, std::uint64_t total) const;
    void check_room(std::uint64_t n) const;
    void prepare_index() const;
    void extend_range(double low, double high) noexcept;

    std::uint64_t count_ = 0;
    double min_ = nan;
    double max_ = nan;
    std::vector<double> scale_;
    mutable std::vector<double> pending_;
    mutable std::vector<double> sort_buffer_;
    mutable std::vector<Centroid> nodes_;
    mutable std::vector<Centroid> scratch_;
    mutable std::vector<Knot> index_;
};

}  // namespace tailquant
