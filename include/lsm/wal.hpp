#pragma once

#include "lsm/types.hpp"
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <string_view>

namespace lsm {

// Binary Write-Ahead Log record format:
// [crc32: 4B][seq_num: 8B][type: 1B][key_len: 4B][val_len: 4B][key bytes][val bytes]
class WriteAheadLog {
public:
    explicit WriteAheadLog(const std::filesystem::path& file_path, bool sync_on_write = false);
    ~WriteAheadLog();

    WriteAheadLog(const WriteAheadLog&) = delete;
    WriteAheadLog& operator=(const WriteAheadLog&) = delete;

    void Append(uint64_t seq_num, RecordType type, std::string_view key, std::string_view value);
    void Sync();
    void Clear();

    // Replays valid records; stops safely at any truncated/corrupt tail record
    static uint64_t Recover(
        const std::filesystem::path& file_path,
        const std::function<void(uint64_t seq, RecordType type, std::string&& key, std::string&& val)>& on_record
    );

    const std::filesystem::path& Path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
    std::ofstream out_;
    bool sync_on_write_;
};

} // namespace lsm
