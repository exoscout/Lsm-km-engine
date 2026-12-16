#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace lsm {

class CRC32 {
public:
    static uint32_t Compute(const void* data, size_t length) noexcept;
    static uint32_t Compute(std::string_view sv) noexcept {
        return Compute(sv.data(), sv.size());
    }
};

} // namespace lsm
