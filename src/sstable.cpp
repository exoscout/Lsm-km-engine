#include "lsm/sstable.hpp"
#include "lsm/crc32.hpp"
#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace lsm {

namespace {
template <typename T>
void WriteLE(std::ostream& out, T val) {
    uint8_t buf[sizeof(T)];
    for (size_t i = 0; i < sizeof(T); ++i) {
        buf[i] = static_cast<uint8_t>((val >> (i * 8)) & 0xFFU);
    }
    out.write(reinterpret_cast<const char*>(buf), sizeof(T));
}

template <typename T>
bool ReadLE(std::istream& in, T& val) {
    uint8_t buf[sizeof(T)];
    in.read(reinterpret_cast<char*>(buf), sizeof(T));
    if (in.gcount() != static_cast<std::streamsize>(sizeof(T))) return false;
    val = 0;
    for (size_t i = 0; i < sizeof(T); ++i) {
        val |= static_cast<T>(buf[i]) << (i * 8);
    }
    return true;
}

// Record format inside SSTable Data Block:
// [crc32: 4B][seq: 8B][tombstone: 1B][key_len: 4B][val_len: 4B][key][val]
void WriteDataRecord(std::ostream& out, const std::string& key, const ValueEntry& entry) {
    std::vector<uint8_t> meta;
    meta.reserve(17);
    auto push_le = [&meta](auto v) {
        for (size_t i = 0; i < sizeof(v); ++i) {
            meta.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFU));
        }
    };
    push_le(entry.sequence_number);
    meta.push_back(entry.is_tombstone ? 1 : 0);
    push_le(static_cast<uint32_t>(key.size()));
    push_le(static_cast<uint32_t>(entry.value.size()));

    std::vector<uint8_t> crc_buf;
    crc_buf.reserve(meta.size() + key.size() + entry.value.size());
    crc_buf.insert(crc_buf.end(), meta.begin(), meta.end());
    crc_buf.insert(crc_buf.end(), key.begin(), key.end());
    crc_buf.insert(crc_buf.end(), entry.value.begin(), entry.value.end());

    const uint32_t crc = CRC32::Compute(crc_buf.data(), crc_buf.size());
    WriteLE<uint32_t>(out, crc);
    out.write(reinterpret_cast<const char*>(crc_buf.data()), static_cast<std::streamsize>(crc_buf.size()));
}

bool ReadDataRecord(std::istream& in, std::string& out_key, ValueEntry& out_entry) {
    uint32_t expected_crc = 0;
    if (!ReadLE<uint32_t>(in, expected_crc)) return false;

    uint64_t seq = 0;
    uint8_t tomb = 0;
    uint32_t klen = 0;
    uint32_t vlen = 0;
    if (!ReadLE<uint64_t>(in, seq)) return false;
    if (!ReadLE<uint8_t>(in, tomb)) return false;
    if (!ReadLE<uint32_t>(in, klen)) return false;
    if (!ReadLE<uint32_t>(in, vlen)) return false;

    out_key.resize(klen);
    out_entry.value.resize(vlen);
    if (klen > 0) {
        in.read(out_key.data(), klen);
        if (in.gcount() != static_cast<std::streamsize>(klen)) return false;
    }
    if (vlen > 0) {
        in.read(out_entry.value.data(), vlen);
        if (in.gcount() != static_cast<std::streamsize>(vlen)) return false;
    }
    out_entry.sequence_number = seq;
    out_entry.is_tombstone = (tomb != 0);
    return true;
}
} // namespace

SSTable::SSTable(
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
)
    : path_(std::move(path)),
      id_(id),
      level_(level),
      bloom_(std::move(bloom)),
      sparse_index_(std::move(sparse_index)),
      data_end_offset_(data_end_offset),
      entry_count_(entry_count),
      max_sequence_(max_sequence),
      file_size_bytes_(file_size_bytes),
      min_key_(std::move(min_key)),
      max_key_(std::move(max_key)) {}

std::shared_ptr<SSTable> SSTable::WriteFromEntries(
    const std::filesystem::path& file_path,
    uint64_t id,
    uint32_t level,
    const std::map<std::string, ValueEntry>& sorted_entries,
    size_t sparse_index_interval,
    double bloom_fp_rate
) {
    if (sorted_entries.empty()) {
        throw std::invalid_argument("Cannot write empty SSTable");
    }
    if (sparse_index_interval == 0) sparse_index_interval = 1;

    std::ofstream out(file_path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        throw std::runtime_error("Failed to create SSTable file: " + file_path.string());
    }

    BloomFilter bloom(sorted_entries.size(), bloom_fp_rate);
    std::vector<SparseIndexEntry> sparse_index;
    sparse_index.reserve((sorted_entries.size() / sparse_index_interval) + 1);

    uint64_t max_seq = 0;
    size_t idx = 0;
    for (const auto& [key, entry] : sorted_entries) {
        const uint64_t offset = static_cast<uint64_t>(out.tellp());
        if (idx % sparse_index_interval == 0) {
            sparse_index.push_back(SparseIndexEntry{key, offset});
        }
        bloom.Add(key);
        max_seq = std::max(max_seq, entry.sequence_number);
        WriteDataRecord(out, key, entry);
        ++idx;
    }

    // Write Sparse Index Block
    const uint64_t index_offset = static_cast<uint64_t>(out.tellp());
    WriteLE<uint32_t>(out, static_cast<uint32_t>(sparse_index.size()));
    for (const auto& item : sparse_index) {
        WriteLE<uint32_t>(out, static_cast<uint32_t>(item.key.size()));
        out.write(item.key.data(), static_cast<std::streamsize>(item.key.size()));
        WriteLE<uint64_t>(out, item.offset);
    }

    // Write Bloom Filter Block
    const uint64_t bloom_offset = static_cast<uint64_t>(out.tellp());
    WriteLE<uint32_t>(out, bloom.NumHashes());
    WriteLE<uint32_t>(out, static_cast<uint32_t>(bloom.Data().size()));
    out.write(reinterpret_cast<const char*>(bloom.Data().data()), static_cast<std::streamsize>(bloom.Data().size()));

    // Write 40-byte Footer
    const uint64_t entry_count = sorted_entries.size();
    WriteLE<uint64_t>(out, index_offset);
    WriteLE<uint64_t>(out, bloom_offset);
    WriteLE<uint64_t>(out, entry_count);
    WriteLE<uint64_t>(out, max_seq);
    WriteLE<uint64_t>(out, kMagicNumber);

    out.flush();
    const uint64_t file_size = static_cast<uint64_t>(out.tellp());
    out.close();

    std::string min_key = sorted_entries.begin()->first;
    std::string max_key = sorted_entries.rbegin()->first;

    return std::shared_ptr<SSTable>(new SSTable(
        file_path,
        id,
        level,
        std::move(bloom),
        std::move(sparse_index),
        index_offset,
        entry_count,
        max_seq,
        file_size,
        std::move(min_key),
        std::move(max_key)
    ));
}

std::shared_ptr<SSTable> SSTable::Open(const std::filesystem::path& file_path, uint64_t id, uint32_t level) {
    std::ifstream in(file_path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        throw std::runtime_error("Failed to open SSTable: " + file_path.string());
    }
    const uint64_t file_size = static_cast<uint64_t>(in.tellg());
    if (file_size < kFooterSize) {
        throw std::runtime_error("Corrupt SSTable (too small): " + file_path.string());
    }

    in.seekg(static_cast<std::streamoff>(file_size - kFooterSize));
    uint64_t index_offset = 0;
    uint64_t bloom_offset = 0;
    uint64_t entry_count = 0;
    uint64_t max_seq = 0;
    uint64_t magic = 0;

    ReadLE<uint64_t>(in, index_offset);
    ReadLE<uint64_t>(in, bloom_offset);
    ReadLE<uint64_t>(in, entry_count);
    ReadLE<uint64_t>(in, max_seq);
    ReadLE<uint64_t>(in, magic);

    if (magic != kMagicNumber) {
        throw std::runtime_error("Invalid SSTable magic bytes in: " + file_path.string());
    }

    // Read Sparse Index
    in.seekg(static_cast<std::streamoff>(index_offset));
    uint32_t index_len = 0;
    ReadLE<uint32_t>(in, index_len);
    std::vector<SparseIndexEntry> sparse_index(index_len);
    for (uint32_t i = 0; i < index_len; ++i) {
        uint32_t klen = 0;
        ReadLE<uint32_t>(in, klen);
        sparse_index[i].key.resize(klen);
        in.read(sparse_index[i].key.data(), klen);
        ReadLE<uint64_t>(in, sparse_index[i].offset);
    }

    // Read Bloom Filter
    in.seekg(static_cast<std::streamoff>(bloom_offset));
    uint32_t num_hashes = 0;
    uint32_t bitset_bytes = 0;
    ReadLE<uint32_t>(in, num_hashes);
    ReadLE<uint32_t>(in, bitset_bytes);
    std::vector<uint8_t> bitset(bitset_bytes);
    in.read(reinterpret_cast<char*>(bitset.data()), bitset_bytes);
    BloomFilter bloom(std::move(bitset), num_hashes);

    // Determine min_key and max_key
    std::string min_key = sparse_index.empty() ? "" : sparse_index.front().key;
    std::string max_key = min_key;
    if (!sparse_index.empty()) {
        in.seekg(static_cast<std::streamoff>(sparse_index.back().offset));
        while (static_cast<uint64_t>(in.tellg()) < index_offset) {
            std::string k;
            ValueEntry v;
            if (!ReadDataRecord(in, k, v)) break;
            max_key = std::move(k);
        }
    }

    return std::shared_ptr<SSTable>(new SSTable(
        file_path,
        id,
        level,
        std::move(bloom),
        std::move(sparse_index),
        index_offset,
        entry_count,
        max_seq,
        file_size,
        std::move(min_key),
        std::move(max_key)
    ));
}

std::optional<ValueEntry> SSTable::Get(
    const std::string& key,
    uint64_t& bloom_negatives,
    uint64_t& disk_reads
) const {
    if (entry_count_ == 0 || key < min_key_ || key > max_key_) {
        return std::nullopt;
    }

    // 1. O(k) Bloom filter check avoids disk seek on non-existent keys
    if (!bloom_.MightContain(key)) {
        ++bloom_negatives;
        return std::nullopt;
    }

    // 2. Binary search on Sparse Index to bound the disk scan window
    uint64_t start_offset = 0;
    uint64_t end_offset = data_end_offset_;

    if (!sparse_index_.empty()) {
        auto it = std::upper_bound(
            sparse_index_.begin(),
            sparse_index_.end(),
            key,
            [](const std::string& target, const SparseIndexEntry& entry) {
                return target < entry.key;
            }
        );
        if (it != sparse_index_.begin()) {
            auto prev = std::prev(it);
            start_offset = prev->offset;
        }
        if (it != sparse_index_.end()) {
            end_offset = it->offset;
        }
    }

    // 3. Sequential scan strictly within [start_offset, end_offset)
    std::ifstream in(path_, std::ios::binary);
    if (!in.is_open()) {
        return std::nullopt;
    }
    ++disk_reads;
    in.seekg(static_cast<std::streamoff>(start_offset));

    while (in.good() && static_cast<uint64_t>(in.tellg()) < end_offset) {
        std::string rec_key;
        ValueEntry rec_val;
        if (!ReadDataRecord(in, rec_key, rec_val)) {
            break;
        }
        if (rec_key == key) {
            return rec_val;
        }
        if (rec_key > key) {
            break; // Sorted invariant guarantees key is absent
        }
    }

    return std::nullopt;
}

std::map<std::string, ValueEntry> SSTable::ReadAllEntries() const {
    std::map<std::string, ValueEntry> entries;
    std::ifstream in(path_, std::ios::binary);
    if (!in.is_open()) return entries;

    while (in.good() && static_cast<uint64_t>(in.tellg()) < data_end_offset_) {
        std::string k;
        ValueEntry v;
        if (!ReadDataRecord(in, k, v)) break;
        entries.emplace(std::move(k), std::move(v));
    }
    return entries;
}

void SSTable::ScanRange(
    const std::string& start_key,
    const std::string& end_key,
    std::map<std::string, ValueEntry>& out
) const {
    if (!OverlapsKeyRange(start_key, end_key)) return;

    uint64_t start_offset = 0;
    if (!sparse_index_.empty()) {
        auto it = std::upper_bound(
            sparse_index_.begin(),
            sparse_index_.end(),
            start_key,
            [](const std::string& target, const SparseIndexEntry& entry) {
                return target < entry.key;
            }
        );
        if (it != sparse_index_.begin()) {
            start_offset = std::prev(it)->offset;
        }
    }

    std::ifstream in(path_, std::ios::binary);
    if (!in.is_open()) return;
    in.seekg(static_cast<std::streamoff>(start_offset));

    while (in.good() && static_cast<uint64_t>(in.tellg()) < data_end_offset_) {
        std::string k;
        ValueEntry v;
        if (!ReadDataRecord(in, k, v)) break;
        if (k > end_key) break;
        if (k >= start_key) {
            auto existing = out.find(k);
            if (existing == out.end() || v.sequence_number > existing->second.sequence_number) {
                out[std::move(k)] = std::move(v);
            }
        }
    }
}

} // namespace lsm
