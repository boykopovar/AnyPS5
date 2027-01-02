#include "prx/libc/include/LibcxxIfstream.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include "prx/libc/include/LibcxxIstreamDestructors.hpp"
#include "prx/libc/include/LibcxxStreamVtables.hpp"
#include "prx/libc/include/exceptions/Runtime.hpp"
#include "LibcxxStringArgument.hpp"
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace {

constexpr std::uint32_t FailBit = 0x4;
constexpr std::uint32_t InputMode = 0x8;
constexpr std::ptrdiff_t FilebufOffset = 0x10;
constexpr std::ptrdiff_t IosOffset = 0x1a8;

template <typename T>
T Read(const void* address) {
    T value{};
    if (!GuestPtr<const T>(address).CopyIn(value)) throw std::invalid_argument("libc++ ifstream: inaccessible object");
    return value;
}

void SetVptr(void* subobject, const GuestLocale::StreamDestructors& addressPoint) {
    if (!GuestPtr<const GuestLocale::StreamDestructors*>(subobject).CopyOut(&addressPoint))
        throw std::invalid_argument("libc++ ifstream: inaccessible object");
}

void* AdjustVirtualBase(void* subobject) {
    const auto table = Read<std::uintptr_t>(subobject);
    const auto offset = Read<std::ptrdiff_t>(reinterpret_cast<const void*>(table - 3 * sizeof(void*)));
    return reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(subobject) + static_cast<std::uintptr_t>(offset));
}

void Open(void* self, const char* path, std::uint32_t mode) {
    auto* const ios = static_cast<GuestLocale::LibcxxIosBase*>(AdjustVirtualBase(self));
    const auto state = Read<std::uint32_t>(&ios->state);
    const bool opened = _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE4openEPKcj_nid_postfix(
        static_cast<std::byte*>(self) + FilebufOffset, path, mode | InputMode) != nullptr;
    _ZNSt3__18ios_base5clearEj_nid_postfix(ios, opened ? 0 : state | FailBit);
}

void APS5_VABI IfstreamDestroy(void* self) {
    auto* const bytes = static_cast<std::byte*>(self);
    SetVptr(bytes, _ZTVNSt3__114basic_ifstreamIcNS_11char_traitsIcEEEE_nid_postfix.primary.destructors);
    SetVptr(bytes + IosOffset, _ZTVNSt3__114basic_ifstreamIcNS_11char_traitsIcEEEE_nid_postfix.secondary.destructors);
    _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEED1Ev_nid_postfix(bytes + FilebufOffset);
    _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(bytes + IosOffset);
}

void APS5_VABI IfstreamDelete(void* self) {
    IfstreamDestroy(self);
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI IfstreamVirtualDestroy(void* ios) {
    IfstreamDestroy(AdjustVirtualBase(ios));
}

void APS5_VABI IfstreamVirtualDelete(void* ios) {
    IfstreamDelete(AdjustVirtualBase(ios));
}

constinit const GuestLocale::VirtualIosStreamVtable IstreamConstructionVtable {
    IosOffset,
    {0, &_ZTINSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix,
     {_ZNSt3__113basic_istreamIcNS_11char_traitsIcEEED1Ev_nid_postfix,
      _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEED0Ev_nid_postfix}},
    -IosOffset,
    {-IosOffset, &_ZTINSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix,
     {_ZTv0_n24_NSt3__113basic_istreamIcNS_11char_traitsIcEEED1Ev_nid_postfix,
      _ZTv0_n24_NSt3__113basic_istreamIcNS_11char_traitsIcEEED0Ev_nid_postfix}},
};

}

extern "C" {

extern const void* const _ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix[];

extern const LibcException::TypeRecord _ZTINSt3__114basic_ifstreamIcNS_11char_traitsIcEEEE_nid_postfix {
    _ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix + 2,
    "NSt3__114basic_ifstreamIcNS_11char_traitsIcEEEE",
    reinterpret_cast<const LibcException::TypeRecord*>(&_ZTINSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix),
};

constinit const GuestLocale::VirtualIosStreamVtable _ZTVNSt3__114basic_ifstreamIcNS_11char_traitsIcEEEE_nid_postfix {
    IosOffset,
    {0, &_ZTINSt3__114basic_ifstreamIcNS_11char_traitsIcEEEE_nid_postfix, {IfstreamDestroy, IfstreamDelete}},
    -IosOffset,
    {-IosOffset, &_ZTINSt3__114basic_ifstreamIcNS_11char_traitsIcEEEE_nid_postfix, {IfstreamVirtualDestroy, IfstreamVirtualDelete}},
};

constinit const std::array<const void*, 4> _ZTTNSt3__114basic_ifstreamIcNS_11char_traitsIcEEEE_nid_postfix {
    &_ZTVNSt3__114basic_ifstreamIcNS_11char_traitsIcEEEE_nid_postfix.primary.destructors,
    &IstreamConstructionVtable.primary.destructors,
    &IstreamConstructionVtable.secondary.destructors,
    &_ZTVNSt3__114basic_ifstreamIcNS_11char_traitsIcEEEE_nid_postfix.secondary.destructors,
};

void APS5_VABI _ZNSt3__114basic_ifstreamIcNS_11char_traitsIcEEE4openEPKcj_nid_postfix(void* self, const char* path, std::uint32_t mode) {
    Open(self, path, mode);
}

void APS5_VABI _ZNSt3__114basic_ifstreamIcNS_11char_traitsIcEEE4openERKNS_12basic_stringIcS2_NS_9allocatorIcEEEEj_nid_postfix(void* self, const void* path, std::uint32_t mode) {
    Open(self, CopyLibcxxStringArgument(path).c_str(), mode);
}

}
