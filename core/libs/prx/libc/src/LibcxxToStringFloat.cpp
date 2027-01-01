#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <limits>

namespace {

struct ShortString {
    unsigned char flags;
    std::array<char, 23> data;
};

struct LongString {
    std::uint64_t capacityWithFlag;
    std::uint64_t size;
    char* data;
};

static_assert(sizeof(ShortString) == 24 && sizeof(LongString) == 24);

constexpr std::size_t ShortCapacity = sizeof(ShortString) - 2;
constexpr std::size_t AllocationAlignment = 16;

std::size_t LongAllocationSize(std::size_t size) {
    return (std::max(size, 2 * ShortCapacity) + AllocationAlignment) & ~(AllocationAlignment - 1);
}

bool CanWriteResult(void* result, std::size_t bytes) {
    const auto start = reinterpret_cast<std::uintptr_t>(result);
    if (start == 0 || bytes > std::numeric_limits<std::uintptr_t>::max() - start) {
        return false;
    }
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite write(result, bytes);
        writable = write.Open() && GuestWritable_nid_no_patch(result, bytes);
    }
    errno = savedErrno;
    return writable;
}

template <typename Value>
void* FormatFixed(void* result, Value value) {
    std::array<char, std::numeric_limits<Value>::max_exponent10 + 10> text{};
    const int length = snprintf_nid_postfix(text.data(), text.size(), "%f", static_cast<double>(value));
    if (length < 0 || static_cast<std::size_t>(length) >= text.size()) {
        _ZSt15_Xruntime_errorPKc_nid_postfix("to_string: float formatting failed");
    }

    const auto size = static_cast<std::size_t>(length);
    ShortString small{};
    if (size < small.data.size()) {
        small.flags = static_cast<unsigned char>(size << 1u);
        std::memcpy(small.data.data(), text.data(), size + 1);
        if (!GuestCopyOut_nid_no_patch(result, &small, sizeof(small))) {
            _ZSt18_Xinvalid_argumentPKc_nid_postfix("to_string: unwritable short string");
        }
        return result;
    }

    if (!CanWriteResult(result, sizeof(LongString))) {
        _ZSt18_Xinvalid_argumentPKc_nid_postfix("to_string: unwritable long string");
    }
    const auto allocationSize = LongAllocationSize(size);
    auto* data = static_cast<char*>(_Znwm_nid_postfix(allocationSize));
    std::memcpy(data, text.data(), size + 1);
    const LongString large{allocationSize | 1u, size, data};
    if (!GuestCopyOut_nid_no_patch(result, &large, sizeof(large))) {
        _ZdlPv_nid_postfix(data);
        _ZSt18_Xinvalid_argumentPKc_nid_postfix("to_string: unwritable long string");
    }
    return result;
}

}

extern "C" void* APS5_VABI _ZNSt3__19to_stringEf_nid_postfix(void* result, float value) {
    return FormatFixed(result, value);
}

extern "C" void* APS5_VABI _ZNSt3__19to_stringEd_nid_postfix(void* result, double value) {
    return FormatFixed(result, value);
}
