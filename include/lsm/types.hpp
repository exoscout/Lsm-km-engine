#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace lsm {

enum class RecordType : uint8_t {
    kPut = 1,
    kDelete = 2
};

struct ValueEntry {
    std::string value;
    uint64_t sequence_number{0};
    bool is_tombstone{false};
};

struct GetResult {
    bool found{false};
    std::string value;
};

struct EngineOptions {
    std::string data_dir{"./lsm_data"};
    size_t memtable_size_limit_bytes{64 * 1024}; // 64 KB default for rapid flushing in demos/tests
    size_t sparse_index_interval{16};           // Index every 16th key in SSTable
    double bloom_fp_rate{0.01};
    size_t level0_compaction_trigger{4};        // Compact when L0 reaches 4 SSTables
    bool sync_wal_on_write{false};              // fsync per write when true
};

struct EngineStats {
    uint64_t total_puts{0};
    uint64_t total_deletes{0};
    uint64_t total_gets{0};
    uint64_t bloom_filter_negatives{0};
    uint64_t sstable_disk_reads{0};
    uint64_t memtable_flushes{0};
    uint64_t compactions_completed{0};
    size_t active_memtable_bytes{0};
    size_t l0_sstable_count{0};
    size_t l1_sstable_count{0};
};

} // namespace lsm
