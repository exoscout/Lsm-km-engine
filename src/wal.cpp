#include "lsm/wal.hpp"
#include "lsm/crc32.hpp"
#include <cstring>
#include <stdexcept>
#include <vector>

namespace lsm {

namespace {
template <typename T>
void WriteLE(std::vector<uint8_t>& buf, T val) {
    for (size_t i = 0; i < sizeof(T); ++i) {
        buf.push_back(static_cast<uint8_t>((val >> (i * 8)) & 0xFFU));
    }
}

template <typename T>
T ReadLE(const uint8_t* ptr) {
    T val = 0;
    for (size_t i = 0; i < sizeof(T); ++i) {
        val |= static_cast<T>(ptr[i]) << (i * 8);
    }
    return val;
}
} // namespace

WriteAheadLog::WriteAheadLog(const std::filesystem::path& file_path, bool sync_on_write)
    : path_(file_path), sync_on_write_(sync_on_write) {
    out_.open(path_, std::ios::binary | std::ios::app);
    if (!out_.is_open()) {
        throw std::runtime_error("Failed to open WAL file: " + path_.string());
    }
}

WriteAheadLog::~WriteAheadLog() {
    if (out_.is_open()) {
        out_.flush();
        out_.close();
    }
}

void WriteAheadLog::Append(uint64_t seq_num, RecordType type, std::string_view key, std::string_view value) {
    std::vector<uint8_t> payload;
    payload.reserve(8 + 1 + 4 + 4 + key.size() + value.size());

    WriteLE<uint64_t>(payload, seq_num);
    payload.push_back(static_cast<uint8_t>(type));
    WriteLE<uint32_t>(payload, static_cast<uint32_t>(key.size()));
    WriteLE<uint32_t>(payload, static_cast<uint32_t>(value.size()));
    payload.insert(payload.end(), key.begin(), key.end());
    payload.insert(payload.end(), value.begin(), value.end());

    const uint32_t crc = CRC32::Compute(payload.data(), payload.size());

    std::vector<uint8_t> header;
    header.reserve(4);
    WriteLE<uint32_t>(header, crc);

    out_.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
    out_.write(reinterpret_cast<const char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
    if (!out_) {
        throw std::runtime_error("Failed to write record to WAL");
    }
    if (sync_on_write_) {
        out_.flush();
    }
}

void WriteAheadLog::Sync() {
    if (out_.is_open()) {
        out_.flush();
    }
}

void WriteAheadLog::Clear() {
    if (out_.is_open()) {
        out_.close();
    }
    out_.open(path_, std::ios::binary | std::ios::trunc);
    if (!out_.is_open()) {
        throw std::runtime_error("Failed to truncate WAL file: " + path_.string());
    }
}

uint64_t WriteAheadLog::Recover(
    const std::filesystem::path& file_path,
    const std::function<void(uint64_t seq, RecordType type, std::string&& key, std::string&& val)>& on_record
) {
    if (!std::filesystem::exists(file_path)) {
        return 0;
    }
    std::ifstream in(file_path, std::ios::binary);
    if (!in.is_open()) {
        return 0;
    }

    uint64_t max_seq = 0;
    constexpr size_t kHeaderSize = 4 + 8 + 1 + 4 + 4; // 21 bytes

    while (in.peek() != std::ifstream::traits_type::eof()) {
        uint8_t header[kHeaderSize];
        in.read(reinterpret_cast<char*>(header), kHeaderSize);
        if (in.gcount() != static_cast<std::streamsize>(kHeaderSize)) {
            break; // Truncated tail record during crash
        }

        const uint32_t expected_crc = ReadLE<uint32_t>(header);
        const uint64_t seq_num = ReadLE<uint64_t>(header + 4);
        const auto type = static_cast<RecordType>(header[12]);
        const uint32_t key_len = ReadLE<uint32_t>(header + 13);
        const uint32_t val_len = ReadLE<uint32_t>(header + 17);

        if (type != RecordType::kPut && type != RecordType::kDelete) {
            break;
        }

        std::string key(key_len, '\0');
        std::string val(val_len, '\0');
        if (key_len > 0) {
            in.read(key.data(), key_len);
            if (in.gcount() != static_cast<std::streamsize>(key_len)) break;
        }
        if (val_len > 0) {
            in.read(val.data(), val_len);
            if (in.gcount() != static_cast<std::streamsize>(val_len)) break;
        }

        // Verify CRC over seq + type + lengths + key + val
        std::vector<uint8_t> verify_buf;
        verify_buf.reserve((kHeaderSize - 4) + key_len + val_len);
        verify_buf.insert(verify_buf.end(), header + 4, header + kHeaderSize);
        verify_buf.insert(verify_buf.end(), key.begin(), key.end());
        verify_buf.insert(verify_buf.end(), val.begin(), val.end());

        if (CRC32::Compute(verify_buf.data(), verify_buf.size()) != expected_crc) {
            break; // Corrupted record
        }

        max_seq = std::max(max_seq, seq_num);
        on_record(seq_num, type, std::move(key), std::move(val));
    }

    return max_seq;
}

} // namespace lsm
