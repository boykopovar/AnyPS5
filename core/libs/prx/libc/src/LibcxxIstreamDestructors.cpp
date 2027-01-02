#include "prx/libc/include/LibcxxIstreamDestructors.hpp"
#include "prx/libc/include/LibcxxStreamVtables.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace {

struct Istream {
    const void* vtable;
    std::int64_t lastCount;
    const void* iosVtable;
};

struct Iostream {
    const void* vtable;
    std::int64_t lastCount;
    const void* ostreamVtable;
    const void* iosVtable;
};

static_assert(offsetof(Istream, iosVtable) == 0x10);
static_assert(offsetof(Iostream, ostreamVtable) == 0x10 && offsetof(Iostream, iosVtable) == 0x18);

template <typename T>
T Read(const T* address) {
    T value{};
    if (!GuestPtr<const T>(address).CopyIn(value)) throw std::invalid_argument("libc++ istream: inaccessible guest object");
    return value;
}

void* StreamOfIos(void* ios) {
    const auto table = reinterpret_cast<std::uintptr_t>(Read(static_cast<const std::byte* const*>(ios)));
    const auto offset = Read(reinterpret_cast<const std::int64_t*>(table - 3 * sizeof(void*)));
    return reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(ios) + static_cast<std::uintptr_t>(offset));
}

void* IostreamOfOstream(void* ostream) {
    return reinterpret_cast<std::byte*>(ostream) - offsetof(Iostream, ostreamVtable);
}

}

extern "C" {

extern constinit const GuestLocale::VirtualIosStreamVtable _ZTVNSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix {
    0x10,
    {0, &_ZTINSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix,
     {_ZNSt3__113basic_istreamIcNS_11char_traitsIcEEED1Ev_nid_postfix,
      _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEED0Ev_nid_postfix}},
    -0x10,
    {-0x10, &_ZTINSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix,
     {_ZTv0_n24_NSt3__113basic_istreamIcNS_11char_traitsIcEEED1Ev_nid_postfix,
      _ZTv0_n24_NSt3__113basic_istreamIcNS_11char_traitsIcEEED0Ev_nid_postfix}},
};

void APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEED2Ev_nid_postfix(void*, const void*) {}

void APS5_VABI _ZNSt3__114basic_iostreamIcNS_11char_traitsIcEEED2Ev_nid_postfix(void*, const void*) {}

void APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(void* self) {
    _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(reinterpret_cast<std::byte*>(self) + offsetof(Istream, iosVtable));
}

void APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEED0Ev_nid_postfix(void* self) {
    _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(self);
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI _ZTv0_n24_NSt3__113basic_istreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(void* self) {
    _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(StreamOfIos(self));
}

void APS5_VABI _ZTv0_n24_NSt3__113basic_istreamIcNS_11char_traitsIcEEED0Ev_nid_postfix(void* self) {
    _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEED0Ev_nid_postfix(StreamOfIos(self));
}

void APS5_VABI _ZNSt3__114basic_iostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(void* self) {
    _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(reinterpret_cast<std::byte*>(self) + offsetof(Iostream, iosVtable));
}

void APS5_VABI _ZNSt3__114basic_iostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix(void* self) {
    _ZNSt3__114basic_iostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(self);
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI _ZThn16_NSt3__114basic_iostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(void* self) {
    _ZNSt3__114basic_iostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(IostreamOfOstream(self));
}

void APS5_VABI _ZThn16_NSt3__114basic_iostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix(void* self) {
    _ZNSt3__114basic_iostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix(IostreamOfOstream(self));
}

void APS5_VABI _ZTv0_n24_NSt3__114basic_iostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(void* self) {
    _ZNSt3__114basic_iostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(StreamOfIos(self));
}

void APS5_VABI _ZTv0_n24_NSt3__114basic_iostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix(void* self) {
    _ZNSt3__114basic_iostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix(StreamOfIos(self));
}

}
