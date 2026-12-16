#include "lsm/compaction.hpp"
#include <map>

namespace lsm {

std::shared_ptr<SSTable> Compactor::CompactL0ToL1(
    const std::filesystem::path& data_dir,
    uint64_t new_sstable_id,
    const std::vector<std::shared_ptr<SSTable>>& l0_tables,
    const std::vector<std::shared_ptr<SSTable>>& overlapping_l1_tables,
    size_t sparse_index_interval,
    double bloom_fp_rate,
    bool drop_tombstones
) {
    std::map<std::string, ValueEntry> merged;

    auto merge_table = [&merged](const std::shared_ptr<SSTable>& table) {
        auto entries = table->ReadAllEntries();
        for (auto& [key, val] : entries) {
            auto it = merged.find(key);
            if (it == merged.end() || val.sequence_number > it->second.sequence_number) {
                merged[key] = std::move(val);
            }
        }
    };

    for (const auto& t : overlapping_l1_tables) {
        merge_table(t);
    }
    for (const auto& t : l0_tables) {
        merge_table(t);
    }

    if (drop_tombstones) {
        for (auto it = merged.begin(); it != merged.end();) {
            if (it->second.is_tombstone) {
                it = merged.erase(it);
            } else {
                ++it;
            }
        }
    }

    if (merged.empty()) {
        return nullptr;
    }

    const std::filesystem::path out_path =
        data_dir / ("sst_L1_" + std::to_string(new_sstable_id) + ".db");

    return SSTable::WriteFromEntries(
        out_path,
        new_sstable_id,
        1,
        merged,
        sparse_index_interval,
        bloom_fp_rate
    );
}

} // namespace lsm
