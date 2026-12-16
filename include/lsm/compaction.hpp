#pragma once

#include "lsm/sstable.hpp"
#include <filesystem>
#include <memory>
#include <vector>

namespace lsm {

class Compactor {
public:
    // Merges L0 tables and overlapping L1 tables into a single sorted L1 SSTable.
    // Resolves duplicate keys by highest sequence number and drops tombstones when safe.
    static std::shared_ptr<SSTable> CompactL0ToL1(
        const std::filesystem::path& data_dir,
        uint64_t new_sstable_id,
        const std::vector<std::shared_ptr<SSTable>>& l0_tables,
        const std::vector<std::shared_ptr<SSTable>>& overlapping_l1_tables,
        size_t sparse_index_interval,
        double bloom_fp_rate,
        bool drop_tombstones
    );
};

} // namespace lsm
