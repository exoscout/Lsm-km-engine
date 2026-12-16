#include "lsm/bloom_filter.hpp"
#include <cmath>
#include <algorithm>

namespace lsm {

BloomFilter::BloomFilter(size_t expected_items, double false_positive_rate) {
    if (expected_items == 0) expected_items = 1;
    if (false_positive_rate <= 0.0 || false_positive_rate >= 1.0) {
        false_positive_rate = 0.01;
    }

    const double ln2 = std::log(2.0);
    const double m_bits = -static_cast<double>(expected_items) * std::log(false_positive_rate) / (ln2 * ln2);
    const size_t num_bits = std::max<size_t>(64, static_cast<size_t>(std::ceil(m_bits)));
    const size_t num_bytes = (num_bits + 7) / 8;

    bits_.assign(num_bytes, 0);
    const double k = (static_cast<double>(num_bytes * 8) / static_cast<double>(expected_items)) * ln2;
    num_hashes_ = std::clamp<uint32_t>(static_cast<uint32_t>(std::round(k)), 1, 16);
}

BloomFilter::BloomFilter(std::vector<uint8_t> bitset, uint32_t num_hashes)
    : bits_(std::move(bitset)), num_hashes_(num_hashes) {
    if (bits_.empty()) {
        bits_.resize(8, 0);
    }
}

std::pair<uint64_t, uint64_t> BloomFilter::HashPair(std::string_view key) noexcept {
    // 64-bit FNV-1a and Murmur-inspired mixing for Kirsch-Mitzenmacher double hashing
    uint64_t h1 = 14695981039346656037ULL;
    uint64_t h2 = 0x9E3779B97F4A7C15ULL;
    for (unsigned char c : key) {
        h1 ^= c;
        h1 *= 1099511628211ULL;
        h2 ^= (c + 0x9E3779B97F4A7C15ULL + (h2 << 6) + (h2 >> 2));
    }
    h2 ^= h2 >> 33;
    h2 *= 0xff51afd7ed558ccdULL;
    h2 ^= h2 >> 33;
    if (h2 == 0) h2 = 0x27d4eb2f165667c5ULL;
    return {h1, h2};
}

void BloomFilter::Add(std::string_view key) {
    const size_t total_bits = bits_.size() * 8;
    const auto [h1, h2] = HashPair(key);
    for (uint32_t i = 0; i < num_hashes_; ++i) {
        const size_t bit_idx = (h1 + static_cast<uint64_t>(i) * h2) % total_bits;
        bits_[bit_idx / 8] |= static_cast<uint8_t>(1U << (bit_idx % 8));
    }
}

bool BloomFilter::MightContain(std::string_view key) const {
    const size_t total_bits = bits_.size() * 8;
    const auto [h1, h2] = HashPair(key);
    for (uint32_t i = 0; i < num_hashes_; ++i) {
        const size_t bit_idx = (h1 + static_cast<uint64_t>(i) * h2) % total_bits;
        if ((bits_[bit_idx / 8] & static_cast<uint8_t>(1U << (bit_idx % 8))) == 0) {
            return false;
        }
    }
    return true;
}

} // namespace lsm
