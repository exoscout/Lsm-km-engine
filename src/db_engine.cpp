#include "lsm/db_engine.hpp"
#include <algorithm>
#include <iostream>
#include <regex>

namespace lsm {

DBEngine::DBEngine(EngineOptions options)
    : options_(std::move(options)), data_dir_(options_.data_dir) {
    std::filesystem::create_directories(data_dir_);
    RecoverFromDisk();
    wal_ = std::make_unique<WriteAheadLog>(data_dir_ / "wal.log", options_.sync_wal_on_write);
}

DBEngine::~DBEngine() {
    std::unique_lock lock(rw_mutex_);
    if (wal_) {
        wal_->Sync();
    }
}

void DBEngine::RecoverFromDisk() {
    // 1. Discover and open existing SSTable files: sst_L<level>_<id>.db
    std::regex pattern(R"(sst_L(\d+)_(\d+)\.db)");
    std::smatch match;

    for (const auto& entry : std::filesystem::directory_iterator(data_dir_)) {
        if (!entry.is_regular_file()) continue;
        const std::string fname = entry.path().filename().string();
        if (std::regex_match(fname, match, pattern)) {
            const uint32_t level = static_cast<uint32_t>(std::stoul(match[1].str()));
            const uint64_t id = std::stoull(match[2].str());
            auto sst = SSTable::Open(entry.path(), id, level);
            next_sstable_id_ = std::max(next_sstable_id_, id + 1);
            next_seq_ = std::max(next_seq_, sst->MaxSequence() + 1);
            if (level == 0) {
                l0_tables_.push_back(std::move(sst));
            } else {
                l1_tables_.push_back(std::move(sst));
            }
        }
    }

    std::sort(l0_tables_.begin(), l0_tables_.end(),
              [](const auto& a, const auto& b) { return a->Id() < b->Id(); });
    std::sort(l1_tables_.begin(), l1_tables_.end(),
              [](const auto& a, const auto& b) { return a->MinKey() < b->MinKey(); });

    // 2. Replay WAL to restore unflushed MemTable writes
    const uint64_t recovered_max_seq = WriteAheadLog::Recover(
        data_dir_ / "wal.log",
        [this](uint64_t seq, RecordType type, std::string&& key, std::string&& val) {
            if (type == RecordType::kPut) {
                memtable_.Put(std::move(key), std::move(val), seq);
            } else if (type == RecordType::kDelete) {
                memtable_.Delete(std::move(key), seq);
            }
        }
    );
    next_seq_ = std::max(next_seq_, recovered_max_seq + 1);
}

void DBEngine::Put(const std::string& key, const std::string& value) {
    std::unique_lock lock(rw_mutex_);
    const uint64_t seq = next_seq_++;
    wal_->Append(seq, RecordType::kPut, key, value);
    memtable_.Put(key, value, seq);
    total_puts_.fetch_add(1, std::memory_order_relaxed);

    if (memtable_.ApproximateBytes() >= options_.memtable_size_limit_bytes) {
        FlushMemTableLocked();
    }
}

void DBEngine::Delete(const std::string& key) {
    std::unique_lock lock(rw_mutex_);
    const uint64_t seq = next_seq_++;
    wal_->Append(seq, RecordType::kDelete, key, "");
    memtable_.Delete(key, seq);
    total_deletes_.fetch_add(1, std::memory_order_relaxed);

    if (memtable_.ApproximateBytes() >= options_.memtable_size_limit_bytes) {
        FlushMemTableLocked();
    }
}

GetResult DBEngine::Get(const std::string& key) {
    std::shared_lock lock(rw_mutex_);
    total_gets_.fetch_add(1, std::memory_order_relaxed);

    // 1. Check active MemTable first (most recent writes)
    if (auto mem_entry = memtable_.Get(key); mem_entry.has_value()) {
        if (mem_entry->is_tombstone) {
            return GetResult{false, ""};
        }
        return GetResult{true, mem_entry->value};
    }

    uint64_t local_bloom_neg = 0;
    uint64_t local_disk_reads = 0;

    // 2. Search Level-0 SSTables from newest to oldest (overlapping key ranges possible)
    for (auto it = l0_tables_.rbegin(); it != l0_tables_.rend(); ++it) {
        auto sst_entry = (*it)->Get(key, local_bloom_neg, local_disk_reads);
        if (sst_entry.has_value()) {
            bloom_filter_negatives_.fetch_add(local_bloom_neg, std::memory_order_relaxed);
            sstable_disk_reads_.fetch_add(local_disk_reads, std::memory_order_relaxed);
            if (sst_entry->is_tombstone) {
                return GetResult{false, ""};
            }
            return GetResult{true, sst_entry->value};
        }
    }

    // 3. Search Level-1 SSTables (disjoint sorted key ranges)
    for (const auto& sst : l1_tables_) {
        if (key < sst->MinKey() || key > sst->MaxKey()) continue;
        auto sst_entry = sst->Get(key, local_bloom_neg, local_disk_reads);
        if (sst_entry.has_value()) {
            bloom_filter_negatives_.fetch_add(local_bloom_neg, std::memory_order_relaxed);
            sstable_disk_reads_.fetch_add(local_disk_reads, std::memory_order_relaxed);
            if (sst_entry->is_tombstone) {
                return GetResult{false, ""};
            }
            return GetResult{true, sst_entry->value};
        }
    }

    bloom_filter_negatives_.fetch_add(local_bloom_neg, std::memory_order_relaxed);
    sstable_disk_reads_.fetch_add(local_disk_reads, std::memory_order_relaxed);
    return GetResult{false, ""};
}

std::vector<std::pair<std::string, std::string>> DBEngine::Scan(
    const std::string& start_key,
    const std::string& end_key
) {
    std::shared_lock lock(rw_mutex_);
    std::map<std::string, ValueEntry> merged;

    // Collect from L1 -> L0 -> MemTable keeping highest sequence number per key
    for (const auto& sst : l1_tables_) {
        sst->ScanRange(start_key, end_key, merged);
    }
    for (const auto& sst : l0_tables_) {
        sst->ScanRange(start_key, end_key, merged);
    }
    for (auto& [k, v] : memtable_.Scan(start_key, end_key)) {
        auto it = merged.find(k);
        if (it == merged.end() || v.sequence_number > it->second.sequence_number) {
            merged[k] = std::move(v);
        }
    }

    std::vector<std::pair<std::string, std::string>> results;
    for (auto& [k, v] : merged) {
        if (!v.is_tombstone) {
            results.emplace_back(k, std::move(v.value));
        }
    }
    return results;
}

void DBEngine::FlushMemTable() {
    std::unique_lock lock(rw_mutex_);
    FlushMemTableLocked();
}

void DBEngine::TriggerCompaction() {
    std::unique_lock lock(rw_mutex_);
    RunCompactionLocked();
}

void DBEngine::FlushMemTableLocked() {
    if (memtable_.Empty()) return;

    const uint64_t sst_id = next_sstable_id_++;
    const std::filesystem::path sst_path = data_dir_ / ("sst_L0_" + std::to_string(sst_id) + ".db");

    auto sst = SSTable::WriteFromEntries(
        sst_path,
        sst_id,
        0,
        memtable_.Entries(),
        options_.sparse_index_interval,
        options_.bloom_fp_rate
    );

    l0_tables_.push_back(std::move(sst));
    memtable_.Clear();
    wal_->Clear();
    memtable_flushes_.fetch_add(1, std::memory_order_relaxed);

    if (l0_tables_.size() >= options_.level0_compaction_trigger) {
        RunCompactionLocked();
    }
}

void DBEngine::RunCompactionLocked() {
    if (l0_tables_.empty()) return;

    std::string min_k = l0_tables_.front()->MinKey();
    std::string max_k = l0_tables_.front()->MaxKey();
    for (const auto& t : l0_tables_) {
        min_k = std::min(min_k, t->MinKey());
        max_k = std::max(max_k, t->MaxKey());
    }

    std::vector<std::shared_ptr<SSTable>> overlapping_l1;
    std::vector<std::shared_ptr<SSTable>> remaining_l1;
    for (const auto& t : l1_tables_) {
        if (t->OverlapsKeyRange(min_k, max_k)) {
            overlapping_l1.push_back(t);
        } else {
            remaining_l1.push_back(t);
        }
    }

    // Safe to drop tombstones if no older L1 files remain outside this compaction
    const bool drop_tombstones = remaining_l1.empty();
    const uint64_t new_id = next_sstable_id_++;

    auto compacted = Compactor::CompactL0ToL1(
        data_dir_,
        new_id,
        l0_tables_,
        overlapping_l1,
        options_.sparse_index_interval,
        options_.bloom_fp_rate,
        drop_tombstones
    );

    // Delete obsolete SSTable files
    for (const auto& t : l0_tables_) {
        std::filesystem::remove(t->Path());
    }
    for (const auto& t : overlapping_l1) {
        std::filesystem::remove(t->Path());
    }

    l0_tables_.clear();
    l1_tables_ = std::move(remaining_l1);
    if (compacted) {
        l1_tables_.push_back(std::move(compacted));
        std::sort(l1_tables_.begin(), l1_tables_.end(),
                  [](const auto& a, const auto& b) { return a->MinKey() < b->MinKey(); });
    }
    compactions_completed_.fetch_add(1, std::memory_order_relaxed);
}

EngineStats DBEngine::GetStats() const {
    std::shared_lock lock(rw_mutex_);
    EngineStats stats;
    stats.total_puts = total_puts_.load(std::memory_order_relaxed);
    stats.total_deletes = total_deletes_.load(std::memory_order_relaxed);
    stats.total_gets = total_gets_.load(std::memory_order_relaxed);
    stats.bloom_filter_negatives = bloom_filter_negatives_.load(std::memory_order_relaxed);
    stats.sstable_disk_reads = sstable_disk_reads_.load(std::memory_order_relaxed);
    stats.memtable_flushes = memtable_flushes_.load(std::memory_order_relaxed);
    stats.compactions_completed = compactions_completed_.load(std::memory_order_relaxed);
    stats.active_memtable_bytes = memtable_.ApproximateBytes();
    stats.l0_sstable_count = l0_tables_.size();
    stats.l1_sstable_count = l1_tables_.size();
    return stats;
}

} // namespace lsm
