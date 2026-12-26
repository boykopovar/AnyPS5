#include "prx/libc/include/LibcxxStreamPosition.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include <limits>

namespace {

using SeekOffset = decltype(&_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE7seekoffExNS_8ios_base7seekdirEj_nid_postfix);
using SeekPosition = decltype(&_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE7seekposENS_4fposI11__mbstate_tEEj_nid_postfix);

constexpr std::uintptr_t SeekOffsetSlot = 0x20;
constexpr std::uintptr_t SeekPositionSlot = 0x28;

template <typename Method>
Method ReadPositionMethod(void* self, std::uintptr_t slot, const char* name) {
    std::uintptr_t table{};
    Method method{};
    if (!GuestPtr<const std::uintptr_t>(self).CopyIn(table) || table == 0 ||
        table > std::numeric_limits<std::uintptr_t>::max() - slot ||
        !GuestPtr<const Method>(reinterpret_cast<const void*>(table + slot)).CopyIn(method) ||
        !GuestExecutableAddress_nid_no_patch(reinterpret_cast<std::uintptr_t>(method))) {
        GuestFault_nid_no_patch(name);
    }
    return method;
}

}

extern "C" {

LibcxxStreamPosition APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE7seekoffExNS_8ios_base7seekdirEj_nid_postfix(
    void*, std::int64_t, std::int32_t, std::uint32_t) {
    return {{}, -1};
}

LibcxxStreamPosition APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE7seekposENS_4fposI11__mbstate_tEEj_nid_postfix(
    void*, LibcxxStreamPosition, std::uint32_t) {
    return {{}, -1};
}

LibcxxStreamPosition APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE10pubseekoffExNS_8ios_base7seekdirEj_nid_postfix(
    void* self, std::int64_t offset, std::int32_t direction, std::uint32_t mode) {
    return ReadPositionMethod<SeekOffset>(self, SeekOffsetSlot, __func__)(self, offset, direction, mode);
}

LibcxxStreamPosition APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE10pubseekposENS_4fposI11__mbstate_tEEj_nid_postfix(
    void* self, LibcxxStreamPosition position, std::uint32_t mode) {
    return ReadPositionMethod<SeekPosition>(self, SeekPositionSlot, __func__)(self, position, mode);
}

}
