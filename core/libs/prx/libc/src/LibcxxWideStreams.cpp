#include "prx/libc/include/LibcxxWideStreams.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libc/include/LibcxxStreamVtables.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace {

constexpr std::size_t IstreamIosOffset = 0x10;
constexpr std::size_t OstreamIosOffset = 0x8;
constexpr std::ptrdiff_t DestructorOffsetSlot = -24;

template <typename T>
T Read(const T* address) {
    T value{};
    if (!GuestPtr<const T>(address).CopyIn(value)) throw std::invalid_argument("libc++ wide stream: inaccessible guest object");
    return value;
}

void* StreamOf(void* ios) {
    const auto table = reinterpret_cast<std::uintptr_t>(Read(static_cast<const void* const*>(ios)));
    const auto offset = Read(reinterpret_cast<const std::int64_t*>(table + DestructorOffsetSlot));
    return reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(ios) + static_cast<std::uintptr_t>(offset));
}

}

extern "C" {

void APS5_VABI _ZNSt3__19basic_iosIwNS_11char_traitsIwEEED2Ev_nid_postfix(void* self) {
    _ZNSt3__18ios_baseD2Ev_nid_postfix(self);
}

void APS5_VABI _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEED2Ev_nid_postfix(void*, const void*) {}

void APS5_VABI _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEED1Ev_nid_postfix(void* self) {
    _ZNSt3__19basic_iosIwNS_11char_traitsIwEEED2Ev_nid_postfix(static_cast<std::byte*>(self) + IstreamIosOffset);
}

void APS5_VABI _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEED0Ev_nid_postfix(void* self) {
    _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEED1Ev_nid_postfix(self);
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI _ZTv0_n24_NSt3__113basic_istreamIwNS_11char_traitsIwEEED1Ev_nid_postfix(void* self) {
    _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEED1Ev_nid_postfix(StreamOf(self));
}

void APS5_VABI _ZTv0_n24_NSt3__113basic_istreamIwNS_11char_traitsIwEEED0Ev_nid_postfix(void* self) {
    _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEED0Ev_nid_postfix(StreamOf(self));
}

void APS5_VABI _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEED2Ev_nid_postfix(void*, const void*) {}

void APS5_VABI _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEED1Ev_nid_postfix(void* self) {
    _ZNSt3__19basic_iosIwNS_11char_traitsIwEEED2Ev_nid_postfix(static_cast<std::byte*>(self) + OstreamIosOffset);
}

void APS5_VABI _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEED0Ev_nid_postfix(void* self) {
    _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEED1Ev_nid_postfix(self);
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI _ZTv0_n24_NSt3__113basic_ostreamIwNS_11char_traitsIwEEED1Ev_nid_postfix(void* self) {
    _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEED1Ev_nid_postfix(StreamOf(self));
}

void APS5_VABI _ZTv0_n24_NSt3__113basic_ostreamIwNS_11char_traitsIwEEED0Ev_nid_postfix(void* self) {
    _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEED0Ev_nid_postfix(StreamOf(self));
}

}
