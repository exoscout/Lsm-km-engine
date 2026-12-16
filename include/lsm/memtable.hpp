#pragma once

#include "lsm/types.hpp"
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lsm {

// In-memory sorted key-value buffer (Red-Black Tree via std::map)
// Tracks approximate byte footprint to trigger immutable flush to Level-0 SSTable.
class MemTable {
public:
    using EntryMap = std::map<std::string, ValueEntry>;

    void Put(std::string key, std::string value, uint64_t seq_num);
    void Delete(std::string key, uint64_t seq_num);
    std::optional<ValueEntry> Get(const std::string& key) const;

    // Range scan [start_key, end_key] inclusive
    std::map<std::string, ValueEntry> Scan(const std::string& start_key, const std::string& end_key) const;

    size_t ApproximateBytes() const noexcept { return approx_bytes_; }
    size_t Size() const noexcept { return table_.size(); }
    bool Empty() const noexcept { return table_.empty(); }
    void Clear() noexcept;

    const EntryMap& Entries() const noexcept { return table_; }

private:
    EntryMap table_;
    size_t approx_bytes_{0};
};

} // namespace lsm
