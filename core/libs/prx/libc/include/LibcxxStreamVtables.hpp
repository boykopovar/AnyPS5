#pragma once

#include "general/VabiMacros.hpp"
#include <array>
#include <cstddef>

namespace LibcException {
struct TypeRecord;
template<std::size_t Count>
struct MultipleTypeRecord;
}

namespace GuestLocale {

using StreamDestructor = void (APS5_VABI*)(void*);

struct StreamDestructors {
    StreamDestructor complete;
    StreamDestructor deleting;
};

struct SimpleStreamVtable {
    std::ptrdiff_t offsetToTop;
    const void* type;
    StreamDestructors destructors;
};

struct VirtualIosStreamVtable {
    std::ptrdiff_t iosOffset;
    SimpleStreamVtable primary;
    std::ptrdiff_t iosVcallOffset;
    SimpleStreamVtable secondary;
};

static_assert(offsetof(SimpleStreamVtable, destructors) == 0x10);
static_assert(sizeof(SimpleStreamVtable) == 0x20);
static_assert(offsetof(VirtualIosStreamVtable, primary) == 0x08);
static_assert(offsetof(VirtualIosStreamVtable, iosVcallOffset) == 0x28);
static_assert(offsetof(VirtualIosStreamVtable, secondary) == 0x30);
static_assert(sizeof(VirtualIosStreamVtable) == 0x50);

}

extern "C" {

extern const GuestLocale::SimpleStreamVtable _ZTVNSt3__18ios_baseE_nid_postfix;
extern const GuestLocale::SimpleStreamVtable _ZTVNSt3__19basic_iosIcNS_11char_traitsIcEEEE_nid_postfix;
extern const GuestLocale::VirtualIosStreamVtable _ZTVNSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix;
extern const LibcException::MultipleTypeRecord<1> _ZTINSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix;
extern const LibcException::MultipleTypeRecord<2> _ZTINSt3__114basic_iostreamIcNS_11char_traitsIcEEEE_nid_postfix;
extern const GuestLocale::VirtualIosStreamVtable _ZTVNSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix;
extern const std::array<const void*, 2> _ZTTNSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix;
extern const GuestLocale::VirtualIosStreamVtable _ZTVNSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix;
extern const std::array<const void*, 4> _ZTTNSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix;
extern const LibcException::TypeRecord _ZTINSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix;
extern const GuestLocale::VirtualIosStreamVtable _ZTVNSt3__114basic_ifstreamIcNS_11char_traitsIcEEEE_nid_postfix;
extern const std::array<const void*, 4> _ZTTNSt3__114basic_ifstreamIcNS_11char_traitsIcEEEE_nid_postfix;
extern const LibcException::TypeRecord _ZTINSt3__114basic_ifstreamIcNS_11char_traitsIcEEEE_nid_postfix;
extern const LibcException::TypeRecord _ZTINSt3__19basic_iosIcNS_11char_traitsIcEEEE_nid_postfix;
extern const LibcException::MultipleTypeRecord<1> _ZTINSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix;

void APS5_VABI _ZNSt3__18ios_baseD0Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt3__18ios_baseD1Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt3__18ios_baseD2Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED0Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED1Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix(void* self);
void APS5_VABI _ZTv0_n24_NSt3__113basic_ostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix(void* self);
void APS5_VABI _ZTv0_n24_NSt3__113basic_ostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(void* self);

}
