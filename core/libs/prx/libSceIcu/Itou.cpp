#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "ustrfmt.h"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace {

class PreservedErrno {
public:
    PreservedErrno() : saved(errno) {}
    ~PreservedErrno() { errno = saved; }

private:
    int saved;
};

}

extern "C" {

std::int32_t APS5_VABI uprv_itou_nid_postfix(char16_t* buffer, std::int32_t capacity, std::uint32_t value,
                                           std::uint32_t radix, std::int32_t minwidth) {
    PreservedErrno preserved;
    if (!buffer || radix < 2 || radix > 36) NotImplemented_nid_no_patch(__func__);
    std::int32_t digits = 1;
    for (auto remainder = value / radix; remainder && digits < capacity; remainder /= radix) ++digits;
    const auto length = (std::max)(digits, minwidth);
    const auto count = static_cast<std::size_t>(length) + (length < capacity);
    const auto bytes = count * sizeof(char16_t);
    GuestArena::HostWrite access(buffer, bytes);
    if (!access.Open() || !GuestWritable_nid_no_patch(buffer, bytes)) NotImplemented_nid_no_patch(__func__);
    std::vector<char16_t> text(count);
    const auto result = uprv_itou(text.data(), capacity, value, radix, minwidth);
    if (!GuestCopyOut_nid_no_patch(buffer, text.data(), bytes)) NotImplemented_nid_no_patch(__func__);
    return result;
}

}
