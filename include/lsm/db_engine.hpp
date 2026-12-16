#pragma once

#include "lsm/compaction.hpp"
#include "lsm/memtable.hpp"
#include "lsm/sstable.hpp"
#include "lsm/types.hpp"
#include "lsm/wal.hpp"

#include <atomic>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <utility>
#include <vector>

namespace lsm {

class DBEngine {
public:
    explicit DBEngine(EngineOptions options = EngineOptions{});
    ~DBEngine();

    DBEngine(const DBEngine&) = delete;
    DBEngine& operator=(const DBEngine&) = delete;

    // Core KV operations (thread-safe via shared_mutex)
    void Put(const std::string& key, const std::string& value);
    void Delete(const std::string& key);
    GetResult Get(const std::string& key);

    // Lexicographical range query [start_key, end_key]
    std::vector<std::pair<std::string, std::string>> Scan(
        const std::string& start_key,
        const std::string& end_key
    );

    // Manual maintenance triggers
    void FlushMemTable();
    void TriggerCompaction();

    EngineStats GetStats() const;

private:
    void RecoverFromDisk();
    void FlushMemTableLocked();
    void RunCompactionLocked();

    EngineOptions options_;
    std::filesystem::path data_dir_;

    mutable std::shared_mutex rw_mutex_;
    MemTable memtable_;
    std::unique_ptr<WriteAheadLog> wal_;

    // L0 tables ordered oldest -> newest; L1 tables sorted by key range
    std::vector<std::shared_ptr<SSTable>> l0_tables_;
    std::vector<std::shared_ptr<SSTable>> l1_tables_;

    uint64_t next_seq_{1};
    uint64_t next_sstable_id_{1};

    mutable std::atomic<uint64_t> total_puts_{0};
    mutable std::atomic<uint64_t> total_deletes_{0};
    mutable std::atomic<uint64_t> total_gets_{0};
    mutable std::atomic<uint64_t> bloom_filter_negatives_{0};
    mutable std::atomic<uint64_t> sstable_disk_reads_{0};
    mutable std::atomic<uint64_t> memtable_flushes_{0};
    mutable std::atomic<uint64_t> compactions_completed_{0};
};

} // namespace lsm
