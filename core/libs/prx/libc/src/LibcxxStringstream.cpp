#include "prx/libc/include/LibcxxStringstream.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include "prx/libc/include/LibcxxIstreamDestructors.hpp"
#include "prx/libc/include/LibcxxStreambufTransfer.hpp"
#include <cstdint>
#include <stdexcept>

namespace {

using GuestLocale::StreamDestructors;
using GuestLocale::StringstreamVtable;
using GuestLocale::VirtualIosStreamVtable;

constexpr std::ptrdiff_t OstreamOffset = 0x10;
constexpr std::ptrdiff_t StringbufOffset = 0x18;
constexpr std::ptrdiff_t IostreamIosOffset = 0x18;
constexpr std::ptrdiff_t StringstreamIosOffset = 0x80;

struct StringStorage {
    std::size_t allocation;
    std::size_t size;
    char* data;
};

static_assert(sizeof(StringStorage) == 0x18 && offsetof(StringStorage, data) == 0x10);
static_assert(sizeof(LibcxxStreambuf) + sizeof(StringStorage) + sizeof(void*) + 8 ==
              StringstreamIosOffset - StringbufOffset);

template <typename T>
T Read(const void* address) {
    T value{};
    if (!GuestPtr<const T>(address).CopyIn(value))
        throw std::invalid_argument("libc++ stringstream: inaccessible object");
    return value;
}

void SetVptr(void* subobject, const StreamDestructors& addressPoint) {
    if (!GuestPtr<const StreamDestructors*>(subobject).CopyOut(&addressPoint))
        throw std::invalid_argument("libc++ stringstream: inaccessible object");
}

void* Adjust(void* self, std::ptrdiff_t offset) {
    return reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(self) + offset);
}

void* FromVirtualIos(void* self) {
    const auto vtable = Read<std::uintptr_t>(self);
    return Adjust(self, Read<std::ptrdiff_t>(reinterpret_cast<const void*>(vtable - 3 * sizeof(void*))));
}

void APS5_VABI DestroyIostream(void* self) {
    _ZNSt3__18ios_baseD2Ev_nid_postfix(Adjust(self, IostreamIosOffset));
}

void APS5_VABI DeleteIostream(void* self) {
    DestroyIostream(self);
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI DestroyIostreamFromOstream(void* self) { DestroyIostream(Adjust(self, -OstreamOffset)); }
void APS5_VABI DeleteIostreamFromOstream(void* self) { DeleteIostream(Adjust(self, -OstreamOffset)); }
void APS5_VABI DestroyIostreamFromIos(void* self) { DestroyIostream(FromVirtualIos(self)); }
void APS5_VABI DeleteIostreamFromIos(void* self) { DeleteIostream(FromVirtualIos(self)); }

void APS5_VABI DestroyStringstream(void* self) {
    const auto& table = _ZTVNSt3__118basic_stringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix;
    auto* const ios = Adjust(self, StringstreamIosOffset);
    auto* const buffer = static_cast<LibcxxStreambuf*>(Adjust(self, StringbufOffset));
    SetVptr(self, table.primary.destructors);
    SetVptr(Adjust(self, OstreamOffset), table.ostream.destructors);
    SetVptr(ios, table.ios.destructors);

    const auto storage = Read<StringStorage>(buffer + 1);
    if ((storage.allocation & 1) != 0) _ZdlPv_nid_postfix(storage.data);
    _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEED2Ev_nid_postfix(buffer);
    _ZNSt3__18ios_baseD2Ev_nid_postfix(ios);
}

void APS5_VABI DeleteStringstream(void* self) {
    DestroyStringstream(self);
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI DestroyStringstreamFromOstream(void* self) { DestroyStringstream(Adjust(self, -OstreamOffset)); }
void APS5_VABI DeleteStringstreamFromOstream(void* self) { DeleteStringstream(Adjust(self, -OstreamOffset)); }
void APS5_VABI DestroyStringstreamFromIos(void* self) { DestroyStringstream(FromVirtualIos(self)); }
void APS5_VABI DeleteStringstreamFromIos(void* self) { DeleteStringstream(FromVirtualIos(self)); }

constinit const StringstreamVtable iostreamConstruction {
    StringstreamIosOffset, {0, &libcxxIostreamType_nid_no_patch, {DestroyIostream, DeleteIostream}},
    StringstreamIosOffset - OstreamOffset,
    {-OstreamOffset, &libcxxIostreamType_nid_no_patch, {DestroyIostreamFromOstream, DeleteIostreamFromOstream}},
    -StringstreamIosOffset,
    {-StringstreamIosOffset, &libcxxIostreamType_nid_no_patch, {DestroyIostreamFromIos, DeleteIostreamFromIos}},
};

constinit const VirtualIosStreamVtable istreamConstruction {
    StringstreamIosOffset,
    {0, &_ZTINSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix,
     {_ZNSt3__113basic_istreamIcNS_11char_traitsIcEEED1Ev_nid_postfix,
      _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEED0Ev_nid_postfix}},
    -StringstreamIosOffset,
    {-StringstreamIosOffset, &_ZTINSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix,
     {_ZTv0_n24_NSt3__113basic_istreamIcNS_11char_traitsIcEEED1Ev_nid_postfix,
      _ZTv0_n24_NSt3__113basic_istreamIcNS_11char_traitsIcEEED0Ev_nid_postfix}},
};

constinit const VirtualIosStreamVtable ostreamConstruction {
    StringstreamIosOffset - OstreamOffset,
    {0, &_ZTINSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix,
     {_ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix,
      _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix}},
    OstreamOffset - StringstreamIosOffset,
    {OstreamOffset - StringstreamIosOffset, &_ZTINSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix,
     {_ZTv0_n24_NSt3__113basic_ostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix,
      _ZTv0_n24_NSt3__113basic_ostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix}},
};

}

extern "C" {

constinit const GuestLocale::StringstreamVtable _ZTVNSt3__118basic_stringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix {
    StringstreamIosOffset, {0, &libcxxStringstreamType_nid_no_patch, {DestroyStringstream, DeleteStringstream}},
    StringstreamIosOffset - OstreamOffset,
    {-OstreamOffset, &libcxxStringstreamType_nid_no_patch, {DestroyStringstreamFromOstream, DeleteStringstreamFromOstream}},
    -StringstreamIosOffset,
    {-StringstreamIosOffset, &libcxxStringstreamType_nid_no_patch, {DestroyStringstreamFromIos, DeleteStringstreamFromIos}},
};

constinit const std::array<const void*, 10> _ZTTNSt3__118basic_stringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix {
    &_ZTVNSt3__118basic_stringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix.primary.destructors,
    &iostreamConstruction.primary.destructors,
    &istreamConstruction.primary.destructors,
    &istreamConstruction.secondary.destructors,
    &ostreamConstruction.primary.destructors,
    &ostreamConstruction.secondary.destructors,
    &iostreamConstruction.ios.destructors,
    &iostreamConstruction.ostream.destructors,
    &_ZTVNSt3__118basic_stringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix.ios.destructors,
    &_ZTVNSt3__118basic_stringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix.ostream.destructors,
};

}
