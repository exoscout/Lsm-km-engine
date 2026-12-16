#include "lsm/memtable.hpp"

namespace lsm {

void MemTable::Put(std::string key, std::string value, uint64_t seq_num) {
    const size_t added_bytes = key.size() + value.size() + sizeof(ValueEntry) + 32;
    auto it = table_.find(key);
    if (it != table_.end()) {
        const size_t old_bytes = it->first.size() + it->second.value.size() + sizeof(ValueEntry) + 32;
        approx_bytes_ = (approx_bytes_ >= old_bytes) ? (approx_bytes_ - old_bytes) : 0;
        it->second = ValueEntry{std::move(value), seq_num, false};
    } else {
        table_.emplace(std::move(key), ValueEntry{std::move(value), seq_num, false});
    }
    approx_bytes_ += added_bytes;
}

void MemTable::Delete(std::string key, uint64_t seq_num) {
    const size_t added_bytes = key.size() + sizeof(ValueEntry) + 32;
    auto it = table_.find(key);
    if (it != table_.end()) {
        const size_t old_bytes = it->first.size() + it->second.value.size() + sizeof(ValueEntry) + 32;
        approx_bytes_ = (approx_bytes_ >= old_bytes) ? (approx_bytes_ - old_bytes) : 0;
        it->second = ValueEntry{std::string{}, seq_num, true};
    } else {
        table_.emplace(std::move(key), ValueEntry{std::string{}, seq_num, true});
    }
    approx_bytes_ += added_bytes;
}

std::optional<ValueEntry> MemTable::Get(const std::string& key) const {
    auto it = table_.find(key);
    if (it == table_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::map<std::string, ValueEntry> MemTable::Scan(const std::string& start_key, const std::string& end_key) const {
    std::map<std::string, ValueEntry> result;
    if (start_key > end_key) return result;

    for (auto it = table_.lower_bound(start_key); it != table_.end() && it->first <= end_key; ++it) {
        result.emplace(it->first, it->second);
    }
    return result;
}

void MemTable::Clear() noexcept {
    table_.clear();
    approx_bytes_ = 0;
}

} // namespace lsm
