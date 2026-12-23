#include <tailquant/tdigest.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <type_traits>

namespace tailquant {
namespace {

// Inverse scale on a uniform grid. A flatter curve allocates narrower
// rank intervals. Mirror the lower half to give both tails equal resolution.
double boundary(double t) {
    const double u = 2 * std::min(t, 1 - t);
    const double q = 0.5 * u * u * u * u * (4 - 3 * u);
    return t <= 0.5 ? q : 1 - q;
}

double fraction(double x, double a, double b) {
    if (a == b) return 1;
    if (std::isinf(b - a)) {
        return (x * 0.5 - a * 0.5) / (b * 0.5 - a * 0.5);
    }
    return (x - a) / (b - a);
}

void validate(double value) {
    if (!std::isfinite(value)) throw std::invalid_argument("expected a finite observation");
}

}  // namespace

TDigest::TDigest(std::size_t compression) {
    if (compression < 8 || compression > 1'000'000) {
        throw std::invalid_argument("compression must be in [8, 1000000]");
    }
    scale_.reserve(compression);
    for (std::size_t i = 1; i <= compression; ++i) {
        scale_.push_back(boundary(static_cast<double>(i) / compression));
    }
    pending_.reserve(9 * compression);
    scratch_.reserve(compression);
    nodes_.reserve(compression);
    centers_.reserve(compression);
}

void TDigest::check_room(std::uint64_t n) const {
    if (n > max_count - count_) throw std::overflow_error("digest count would exceed 2^52");
}

void TDigest::extend_range(double low, double high) noexcept {
    if (!count_ || low < min_) min_ = low;
    if (!count_ || high > max_) max_ = high;
}

void TDigest::add(double value) {
    validate(value);
    check_room(1);
    pending_.push_back(value);
    extend_range(value, value);
    ++count_;
    if (pending_.size() >= 9 * compression()) compress();
}

void TDigest::add(std::span<const double> values) {
    check_room(values.size());
    for (double value : values) add(value);
}

void TDigest::add_repeated(double value, std::uint64_t occurrences) {
    validate(value);
    if (!occurrences) throw std::invalid_argument("expected a positive multiplicity");
    check_room(occurrences);
    compress();
    const Centroid point{value, occurrences, true};
    combine(std::span{&point, 1}, count_ + occurrences);
    extend_range(value, value);
    count_ += occurrences;
}

void TDigest::merge(const TDigest& other) {
    if (this == &other) throw std::invalid_argument("cannot merge a digest into itself");
    if (!other.count_) return;
    check_room(other.count_);
    compress();
    other.compress();
    combine(std::span<const Centroid>{other.nodes_}, count_ + other.count_);
    extend_range(other.min_, other.max_);
    count_ += other.count_;
}

void TDigest::compress() const {
    if (pending_.empty()) return;
    if (!std::is_sorted(pending_.begin(), pending_.end())) {
        if (std::is_sorted(pending_.rbegin(), pending_.rend())) {
            std::reverse(pending_.begin(), pending_.end());
        } else {
            std::sort(pending_.begin(), pending_.end());
        }
    }
    combine(std::span<const double>{pending_}, count_);
    pending_.clear();
}

void TDigest::clear() noexcept {
    nodes_.clear();
    pending_.clear();
    scratch_.clear();
    centers_.clear();
    count_ = 0;
    min_ = max_ = nan;
}

std::size_t TDigest::size() const {
    compress();
    return nodes_.size();
}

std::size_t TDigest::reserved_bytes() const noexcept {
    return sizeof(*this) + (nodes_.capacity() + scratch_.capacity()) * sizeof(Centroid)
        + (scale_.capacity() + centers_.capacity() + pending_.capacity()) * sizeof(double);
}

// Merge two sorted sources directly into reusable storage. A raw batch only
// needs doubles. Merging another digest uses the same sweep with weighted input.
template<class T>
void TDigest::combine(std::span<const T> sorted, std::uint64_t total) const {
    const auto budget = compression();
    auto a = nodes_.begin();
    auto b = sorted.begin();
    auto take = [&]() -> Centroid {
        if (b == sorted.end()) return *a++;
        Centroid next;
        if constexpr (std::is_same_v<T, double>) next = {*b, 1, true};
        else next = *b;
        if (a != nodes_.end() && a->mean <= next.mean) return *a++;
        ++b;
        return next;
    };

    // Preserve discrete data exactly when its distinct values fit the budget.
    scratch_.clear();
    while (a != nodes_.end() || b != sorted.end()) {
        const auto next = take();
        if (!scratch_.empty() && next.mean == scratch_.back().mean) {
            scratch_.back().weight += next.weight;
            scratch_.back().point &= next.point;
        } else if (scratch_.size() < budget) {
            scratch_.push_back(next);
        } else {
            scratch_.clear();
            break;
        }
    }

    if (scratch_.empty()) {
        a = nodes_.begin();
        b = sorted.begin();
        // Leave room for at least one sample per remaining slot. A large,
        // indivisible centroid can cross several boundaries in one step.
        auto limit = [&](std::size_t i) {
            const auto target = static_cast<std::uint64_t>(scale_[i] * total + 0.5);
            return std::clamp<std::uint64_t>(target, i + 1, total - (budget - i - 1));
        };
        std::size_t slot = 0;
        auto stop = limit(slot);
        auto group = take();
        auto seen = group.weight;
        while (a != nodes_.end() || b != sorted.end()) {
            const auto next = take();
            if (group.mean == next.mean) {
                group.point &= next.point;
                group.weight += next.weight;
            } else if (seen >= stop || next.weight > 2 * (stop - seen)) {
                scratch_.push_back(group);
                do {
                    stop = limit(++slot);
                } while (stop <= seen);
                group = next;
            } else {
                group.weight += next.weight;
                group.point = false;
                const double share = static_cast<double>(next.weight) / group.weight;
                group.mean = std::lerp(group.mean, next.mean, share);
            }
            seen += next.weight;
        }
        scratch_.push_back(group);
    }

    centers_.clear();
    std::uint64_t prefix = 0;
    for (const auto& node : scratch_) {
        centers_.push_back(prefix + 0.5 * node.weight);
        prefix += node.weight;
    }
    nodes_.swap(scratch_);
}

double TDigest::quantile(double q) const {
    if (!(q >= 0 && q <= 1)) throw std::invalid_argument("q must be in [0, 1]");
    if (!count_) return nan;
    if (q == 0) return min_;
    if (q == 1) return max_;
    compress();

    const double rank = q * count_;
    const auto it = std::lower_bound(centers_.begin(), centers_.end(), rank);
    const auto i = static_cast<std::size_t>(it - centers_.begin());

    // Point masses occupy their entire rank interval. Interpolate only
    // between the edges of those intervals and the centers of mixed groups.
    double lo = 0;
    double left = min_;
    if (i > 0) {
        const auto& prev = nodes_[i - 1];
        lo = centers_[i - 1] + (prev.point ? 0.5 * prev.weight : 0);
        left = prev.mean;
        if (rank <= lo) return left;
    }
    double hi = static_cast<double>(count_);
    double right = max_;
    if (i < nodes_.size()) {
        const auto& next = nodes_[i];
        hi = centers_[i] - (next.point ? 0.5 * next.weight : 0);
        right = next.mean;
        if (rank >= hi) return right;
    }
    return std::lerp(left, right, (rank - lo) / (hi - lo));
}

double TDigest::cdf(double x) const {
    if (!count_ || std::isnan(x)) return nan;
    if (x < min_) return 0;
    if (x >= max_) return 1;
    compress();

    const auto it = std::upper_bound(nodes_.begin(), nodes_.end(), x,
        [](double value, const Centroid& c) { return value < c.mean; });
    const auto i = static_cast<std::size_t>(it - nodes_.begin());
    const double lo = i == 0 ? 0 : centers_[i - 1]
        + (nodes_[i - 1].point ? 0.5 * nodes_[i - 1].weight : 0);
    const double hi = i == nodes_.size() ? count_ : centers_[i]
        - (nodes_[i].point ? 0.5 * nodes_[i].weight : 0);
    const double left = i == 0 ? min_ : nodes_[i - 1].mean;
    const double right = i == nodes_.size() ? max_ : nodes_[i].mean;
    return std::lerp(lo, hi, fraction(x, left, right)) / count_;
}

}  // namespace tailquant
