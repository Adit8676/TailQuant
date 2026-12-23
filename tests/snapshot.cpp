#include <tailquant/tdigest.hpp>

#include <iostream>
#include <stdexcept>
#include <vector>

using tailquant::TDigest;

void verify(bool ok) {
    if (!ok) throw std::runtime_error("incorrect snapshot round trip");
}

void reject(const std::vector<std::byte>& bytes) {
    try { (void)TDigest::deserialize(bytes); }
    catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("invalid snapshot was accepted");
}

int main() try {
    TDigest source(128);
    verify(TDigest::deserialize(source.serialize()).count() == 0);
    source.add_repeated(-3, 500);
    source.add(2);
    auto bytes = source.serialize();
    verify(bytes.size() == 64 && bytes[0] == std::byte{'T'} && bytes[4] == std::byte{128});
    auto restored = TDigest::deserialize(bytes);
    verify(restored.quantile(0.9) == -3 && restored.cdf(1) == 500.0 / 501);
    verify(restored.serialize() == bytes);
    for (auto offset : {0, 8, 40, 56}) {
        auto corrupt = bytes;
        corrupt[offset] ^= std::byte{1};
        reject(corrupt);
    }
    bytes.pop_back();
    reject(bytes);
    for (int i = 0; i < 10000; ++i) source.add((i * 137) % 2063);
    auto copy = TDigest::deserialize(source.serialize());
    verify(copy.serialize() == source.serialize());
    for (int i = 0; i <= 1000; ++i) {
        verify(copy.quantile(i / 1000.0) == source.quantile(i / 1000.0));
    }
    copy.add(4000);
    verify(copy.max() == 4000 && copy.count() == source.count() + 1);
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
