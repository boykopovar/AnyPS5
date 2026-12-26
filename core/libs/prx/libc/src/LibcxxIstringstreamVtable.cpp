#include "prx/libc/include/LibcxxIstringstreamVtable.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include "exception/TypeInfoVtable.hpp"
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

extern "C" {
extern LibcException::TypeInfoVtable _ZTVN10__cxxabiv117__class_type_infoE_nid_postfix;
extern LibcException::TypeInfoVtable _ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix;
extern LibcException::TypeInfoVtable _ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix;
}

namespace {

constexpr std::ptrdiff_t EmbeddedStringbufOffset = 0x10;
constexpr std::ptrdiff_t VirtualIosOffset = 0x78;
constexpr std::uint64_t LongFlag = 1;
constexpr std::int64_t PublicVirtualBase =
    (-3 * static_cast<std::int64_t>(sizeof(void*)) * 256) | 3;

using Representation = std::array<char, 24>;

struct LongString {
    std::uint64_t flaggedAllocation;
    std::uint64_t size;
    char* data;
};

struct EmbeddedStringbuf {
    const void* vtable;
    GuestLocale::LibcxxLocale locale;
    char* getStart;
    char* getCurrent;
    char* getEnd;
    char* putStart;
    char* putCurrent;
    char* putEnd;
    Representation storage;
    char* highWater;
    std::uint32_t mode;
    std::uint32_t padding;
};

static_assert(sizeof(LongString) == sizeof(Representation));
static_assert(offsetof(EmbeddedStringbuf, locale) == 0x08);
static_assert(offsetof(EmbeddedStringbuf, storage) == 0x40);
static_assert(sizeof(EmbeddedStringbuf) == 0x68);
static_assert(EmbeddedStringbufOffset + static_cast<std::ptrdiff_t>(sizeof(EmbeddedStringbuf)) == VirtualIosOffset);

struct ClassTypeRecord {
    const void* vtable;
    const char* name;
};

struct SiTypeRecord {
    const void* vtable;
    const char* name;
    const void* base;
};

struct VmiBaseRecord {
    const void* type;
    std::int64_t offsetFlags;
};

struct VmiSingleBaseTypeRecord {
    const void* vtable;
    const char* name;
    std::uint32_t flags;
    std::uint32_t baseCount;
    VmiBaseRecord bases[1];
};

static_assert(sizeof(SiTypeRecord) == sizeof(LibcException::TypeRecord));
static_assert(sizeof(VmiSingleBaseTypeRecord) == sizeof(LibcException::MultipleTypeRecord<1>));

constinit const ClassTypeRecord IosBaseTypeInfo {
    &_ZTVN10__cxxabiv117__class_type_infoE_nid_postfix.destroy,
    "NSt3__18ios_baseE",
};

constinit const SiTypeRecord BasicIosTypeInfo {
    &_ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix.destroy,
    "NSt3__19basic_iosIcNS_11char_traitsIcEEEE",
    &IosBaseTypeInfo,
};

constinit const VmiSingleBaseTypeRecord BasicIstreamTypeInfo {
    &_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix.destroy,
    "NSt3__113basic_istreamIcNS_11char_traitsIcEEEE",
    0,
    1,
    {{&BasicIosTypeInfo, PublicVirtualBase}},
};

constinit const SiTypeRecord IstringstreamTypeInfo {
    &_ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix.destroy,
    "NSt3__119basic_istringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE",
    &BasicIstreamTypeInfo,
};

[[noreturn]] void Inaccessible() {
    throw std::invalid_argument("libc++ istringstream: inaccessible guest object");
}

template <typename T>
T Read(const T* address) {
    T value{};
    if (!GuestPtr<const T>(address).CopyIn(value)) Inaccessible();
    return value;
}

template <typename T>
void Write(T* address, const T& value) {
    if (!GuestPtr<T>(address).CopyOut(value)) Inaccessible();
}

void* AdjustByVtableSlot(void* object) {
    const auto table = reinterpret_cast<std::uintptr_t>(Read(static_cast<const std::byte* const*>(object)));
    const auto offset = Read(reinterpret_cast<const std::int64_t*>(table - 3 * sizeof(void*)));
    return reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(object) + static_cast<std::uintptr_t>(offset));
}

void DestroyEmbeddedStringbuf(void* address) {
    auto stream = Read(static_cast<const EmbeddedStringbuf*>(address));
    const auto flags = static_cast<unsigned char>(stream.storage[0]);
    if ((flags & LongFlag) != 0) {
        const auto fields = std::bit_cast<LongString>(stream.storage);
        if (fields.data != nullptr) _ZdlPv_nid_postfix(fields.data);
    }
    if (stream.locale.imp != nullptr) {
        _ZNSt3__16localeD1Ev_nid_postfix(&stream.locale);
    }
}

void APS5_VABI IstreamConstructionDestroy(void* self) {
    _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(AdjustByVtableSlot(self));
}

void APS5_VABI IstreamConstructionDelete(void* self) {
    IstreamConstructionDestroy(self);
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI IstreamConstructionVirtualDestroy(void* ios) {
    IstreamConstructionDestroy(AdjustByVtableSlot(ios));
}

void APS5_VABI IstreamConstructionVirtualDelete(void* ios) {
    IstreamConstructionDelete(AdjustByVtableSlot(ios));
}

constinit const GuestLocale::IstringstreamVtable IstreamConstructionVtable {
    VirtualIosOffset,
    {
        0,
        &BasicIstreamTypeInfo,
        {IstreamConstructionDestroy, IstreamConstructionDelete},
    },
    -VirtualIosOffset,
    {
        -VirtualIosOffset,
        &BasicIstreamTypeInfo,
        {IstreamConstructionVirtualDestroy, IstreamConstructionVirtualDelete},
    },
};

void APS5_VABI IstringstreamDestroy(void* self) {
    auto* const base = static_cast<std::byte*>(self);
    auto* const ios = base + VirtualIosOffset;
    Write(reinterpret_cast<const void**>(base), _ZTTNSt3__119basic_istringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix[0]);
    Write(reinterpret_cast<const void**>(ios), _ZTTNSt3__119basic_istringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix[3]);
    DestroyEmbeddedStringbuf(base + EmbeddedStringbufOffset);
    Write(reinterpret_cast<const void**>(base), _ZTTNSt3__119basic_istringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix[1]);
    Write(reinterpret_cast<const void**>(ios), _ZTTNSt3__119basic_istringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix[2]);
    _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(ios);
}

void APS5_VABI IstringstreamDelete(void* self) {
    IstringstreamDestroy(self);
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI IstringstreamVirtualDestroy(void* ios) {
    IstringstreamDestroy(AdjustByVtableSlot(ios));
}

void APS5_VABI IstringstreamVirtualDelete(void* ios) {
    IstringstreamDelete(AdjustByVtableSlot(ios));
}

}

extern "C" {

extern constinit const GuestLocale::IstringstreamVtable _ZTVNSt3__119basic_istringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix {
    VirtualIosOffset,
    {
        0,
        &IstringstreamTypeInfo,
        {IstringstreamDestroy, IstringstreamDelete},
    },
    -VirtualIosOffset,
    {
        -VirtualIosOffset,
        &IstringstreamTypeInfo,
        {IstringstreamVirtualDestroy, IstringstreamVirtualDelete},
    },
};

constinit const std::array<const void*, 4> _ZTTNSt3__119basic_istringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix {
    &_ZTVNSt3__119basic_istringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix.primary.destructors,
    &IstreamConstructionVtable.primary.destructors,
    &IstreamConstructionVtable.secondary.destructors,
    &_ZTVNSt3__119basic_istringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix.secondary.destructors,
};

}
