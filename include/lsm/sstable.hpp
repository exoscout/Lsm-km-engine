#pragma once

#include "lsm/bloom_filter.hpp"
#include "lsm/types.hpp"
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace lsm {

struct SparseIndexEntry {
    std::string key;
    uint64_t offset{0};
};

// Immutable Sorted String Table (SSTable) stored on disk.
// File Layout:
//   [Data Block: contiguous sorted records]
//   [Sparse Index Block: sampled keys + file offsets]
//   [Bloom Filter Block: bitset + num_hashes]
//   [Footer (40B): index_offset(8B) | bloom_offset(8B) | entry_count(8B) | max_seq(8B) | magic(8B)]
class SSTable {
public:
    static constexpr uint64_t kMagicNumber = 0x4C534D4B56303031ULL; // "LSMKV001"
    static constexpr size_t kFooterSize = 40;

    // Writes sorted entries to a new SSTable file on disk and opens a reader handle
    static std::shared_ptr<SSTable> WriteFromEntries(
        const std::filesystem::path& file_path,
        uint64_t id,
        uint32_t level,
        const std::map<std::string, ValueEntry>& sorted_entries,
        size_t sparse_index_interval,
        double bloom_fp_rate
    );

    // Opens an existing SSTable file by reading its Footer, Bloom Filter, and Sparse Index into RAM
    static std::shared_ptr<SSTable> Open(const std::filesystem::path& file_path, uint64_t id, uint32_t level);

    // Point lookup using Bloom Filter + Binary Search on Sparse Index + Bounded Disk Scan
    std::optional<ValueEntry> Get(const std::string& key, uint64_t& bloom_negatives, uint64_t& disk_reads) const;

    // Reads all entries from disk (used during compaction and range scans)
    std::map<std::string, ValueEntry> ReadAllEntries() const;

    // Range scan [start_key, end_key]
    void ScanRange(const std::string& start_key, const std::string& end_key, std::map<std::string, ValueEntry>& out) const;

    uint64_t Id() const noexcept { return id_; }
    uint32_t Level() const noexcept { return level_; }
    const std::filesystem::path& Path() const noexcept { return path_; }
    const std::string& MinKey() const noexcept { return min_key_; }
    const std::string& MaxKey() const noexcept { return max_key_; }
    uint64_t EntryCount() const noexcept { return entry_count_; }
    uint64_t MaxSequence() const noexcept { return max_sequence_; }
    uint64_t FileSizeBytes() const noexcept { return file_size_bytes_; }

    bool OverlapsKeyRange(const std::string& start, const std::string& end) const noexcept {
        if (entry_count_ == 0) return false;
        return !(max_key_ < start || min_key_ > end);
    }

private:
    SSTable(
        std::filesystem::path path,
        uint64_t id,
        uint32_t level,
        BloomFilter bloom,
        std::vector<SparseIndexEntry> sparse_index,
        uint64_t data_end_offset,
        uint64_t entry_count,
        uint64_t max_sequence,
        uint64_t file_size_bytes,
        std::string min_key,
        std::string max_key
    );

    std::filesystem::path path_;
    uint64_t id_;
    uint32_t level_;
    BloomFilter bloom_;
    std::vector<SparseIndexEntry> sparse_index_;
    uint64_t data_end_offset_;
    uint64_t entry_count_;
    uint64_t max_sequence_;
    uint64_t file_size_bytes_;
    std::string min_key_;
    std::string max_key_;
};

} // namespace lsm
