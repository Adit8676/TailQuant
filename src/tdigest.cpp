#include <tailquant/tdigest.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <type_traits>

namespace tailquant {
namespace {

// Small batches cost less to sort directly than to initialize eight histograms.
constexpr std::size_t radix_threshold = 512;
static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559);

// Translate IEEE-754 sign/magnitude into an unsigned key ordered by value.
// All inputs have already passed finite-value validation.
std::uint64_t ordered_key(double value) {
    const auto bits = std::bit_cast<std::uint64_t>(value);
    constexpr auto sign = std::uint64_t{1} << 63;
    return bits ^ ((0 - (bits >> 63)) | sign);
}

// Count all eight digits in one pass. A digit shared by the entire batch
// needs no scatter. The maximum configured batch fits in a 32-bit offset.
void radix_sort(std::vector<double>& values, std::vector<double>& temp) {
    std::uint32_t offsets[8][256]{};
    for (double x : values) {
        const auto key = ordered_key(x);
        for (unsigned i = 0; i < 8; ++i) ++offsets[i][(key >> (8 * i)) & 255];
    }
    temp.resize(values.size());
    for (unsigned i = 0; i < 8; ++i) {
        auto& buckets = offsets[i];
        const auto first = (ordered_key(values.front()) >> (8 * i)) & 255;
        if (buckets[first] == values.size()) continue;
        std::uint32_t next = 0;
        for (auto& offset : buckets) {
            const auto size = offset;
            offset = next;
            next += size;
        }
        for (double x : values) {
            const auto digit = (ordered_key(x) >> (8 * i)) & 255;
            temp[buckets[digit]++] = x;
        }
        values.swap(temp);
    }
}

// Warp the distance from the median before mapping through tanh. The linear
// term controls resolution at the median, the quadratic term tightens the
// tails. Normalization makes the two endpoints exactly 0 and 1.
double boundary(double t) {
    const double v = std::abs(2 * t - 1);
    const double q = 0.5 * (1 - std::tanh(v * (2 + 3 * v)) / std::tanh(5.0));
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
    if (9 * compression >= radix_threshold) sort_buffer_.reserve(9 * compression);
    scratch_.reserve(compression);
    nodes_.reserve(compression);
    index_.reserve(compression);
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
    if (pending_.empty()) pending_.reserve(9 * compression());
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
        } else if (pending_.size() >= radix_threshold) {
            radix_sort(pending_, sort_buffer_);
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
    index_.clear();
    count_ = 0;
    min_ = max_ = nan;
}

void TDigest::release_workspace() {
    prepare_index();
    std::vector<double>().swap(pending_);
    std::vector<double>().swap(sort_buffer_);
    std::vector<Centroid>().swap(scratch_);
}

std::size_t TDigest::size() const {
    compress();
    return nodes_.size();
}

std::size_t TDigest::reserved_bytes() const noexcept {
    return sizeof(*this) + (nodes_.capacity() + scratch_.capacity()) * sizeof(Centroid)
        + (scale_.capacity() + pending_.capacity() + sort_buffer_.capacity()) * sizeof(double)
        + index_.capacity() * sizeof(Knot);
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
    scratch_.reserve(budget);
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

    index_.clear();
    nodes_.swap(scratch_);
}

void TDigest::prepare_index() const {
    compress();
    if (!index_.empty()) return;
    index_.resize(nodes_.size());
    std::uint64_t prefix = 0;
    double previous_turn = 0;
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        const auto& c = nodes_[i];
        const double w = static_cast<double>(c.weight);
        double turn = 0;
        if (i > 0 && i + 1 < nodes_.size() && !c.point) {
            const auto& a = nodes_[i - 1];
            const auto& b = nodes_[i + 1];
            const double dl = 0.5 * (a.weight + w);
            const double dr = 0.5 * (b.weight + w);
            const double left = (c.mean - a.mean) / dl;
            const double right = (b.mean - c.mean) / dr;
            // Estimate Q''/(2 Q') from neighboring secants. Fall back to
            // linear interpolation across atoms, flat spots or overflow.
            if (!a.point && !b.point && left > 0 && right > 0 && std::isfinite(left + right)) {
                turn = ((right - left) / (left + right)) * (2 / (dl + dr));
            }
        }
        // For a locally quadratic quantile function Q, the mean over a bin
        // is offset from Q(midpoint) by Q'' * width^2 / 24. Bound the rank
        // shift to keep each knot strictly inside its own interval.
        const double shift = std::clamp(turn * w / 12, -0.125, 0.125);
        index_[i] = {prefix + w * (0.5 + shift), 0};
        if (i > 0 && !c.point && !nodes_[i - 1].point) {
            const double width = index_[i].rank - index_[i - 1].rank;
            // |bend| < 1 keeps t + bend*t*(t-1) strictly increasing.
            index_[i - 1].bend = std::clamp(width * (turn + previous_turn) * 0.5, -0.9, 0.9);
        }
        previous_turn = turn;
        prefix += c.weight;
    }
}

double TDigest::quantile(double q) const {
    if (!(q >= 0 && q <= 1)) throw std::invalid_argument("q must be in [0, 1]");
    if (!count_) return nan;
    if (q == 0) return min_;
    if (q == 1) return max_;
    prepare_index();
    const double rank = q * count_;
    // Lower bound with a fixed search depth for a given index size. Keep
    // ceil(n/2) candidates on either path so only the base depends on rank.
    std::size_t i = 0;
    for (auto n = index_.size(); n > 1; n -= n / 2) {
        const auto step = n / 2;
        if (index_[i + step - 1].rank < rank) i += step;
    }
    if (index_[i].rank < rank) ++i;

    // Point masses occupy their entire rank interval. Interpolate only
    // between the edges of those intervals and the centers of mixed groups.
    double lo = 0;
    double left = min_;
    if (i > 0) {
        const auto& prev = nodes_[i - 1];
        lo = index_[i - 1].rank + (prev.point ? 0.5 * prev.weight : 0);
        left = prev.mean;
        if (rank <= lo) return left;
    }
    double hi = static_cast<double>(count_);
    double right = max_;
    if (i < nodes_.size()) {
        const auto& next = nodes_[i];
        hi = index_[i].rank - (next.point ? 0.5 * next.weight : 0);
        right = next.mean;
        if (rank >= hi) return right;
    }
    const double t = (rank - lo) / (hi - lo);
    const double bend = i ? index_[i - 1].bend : 0;
    return std::lerp(left, right, t + bend * t * (t - 1));
}

double TDigest::cdf(double x) const {
    if (!count_ || std::isnan(x)) return nan;
    if (x < min_) return 0;
    if (x >= max_) return 1;
    prepare_index();
    const auto it = std::upper_bound(nodes_.begin(), nodes_.end(), x,
        [](double value, const Centroid& c) { return value < c.mean; });
    const auto i = static_cast<std::size_t>(it - nodes_.begin());
    const double lo = i == 0 ? 0 : index_[i - 1].rank
        + (nodes_[i - 1].point ? 0.5 * nodes_[i - 1].weight : 0);
    const double hi = i == nodes_.size() ? count_ : index_[i].rank
        - (nodes_[i].point ? 0.5 * nodes_[i].weight : 0);
    const double left = i == 0 ? min_ : nodes_[i - 1].mean;
    const double right = i == nodes_.size() ? max_ : nodes_[i].mean;
    const double y = fraction(x, left, right);
    const double bend = i ? index_[i - 1].bend : 0;
    // Invert y = t + bend*t*(t-1) without subtracting nearly equal roots.
    const double b = 1 - bend;
    const double t = 2 * y / (b + std::sqrt(b * b + 4 * bend * y));
    return std::lerp(lo, hi, std::clamp(t, 0.0, 1.0)) / count_;
}

}  // namespace tailquant
