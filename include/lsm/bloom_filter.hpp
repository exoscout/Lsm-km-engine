#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace lsm {

class BloomFilter {
public:
    // Constructs a Bloom filter tuned for expected_items and false_positive_rate
    BloomFilter(size_t expected_items, double false_positive_rate = 0.01);
    // Deserializes from raw bytes
    BloomFilter(std::vector<uint8_t> bitset, uint32_t num_hashes);

    void Add(std::string_view key);
    bool MightContain(std::string_view key) const;

    const std::vector<uint8_t>& Data() const noexcept { return bits_; }
    uint32_t NumHashes() const noexcept { return num_hashes_; }
    size_t BitSize() const noexcept { return bits_.size() * 8; }

private:
    std::vector<uint8_t> bits_;
    uint32_t num_hashes_;

    static std::pair<uint64_t, uint64_t> HashPair(std::string_view key) noexcept;
};

} // namespace lsm
