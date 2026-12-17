#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestLocale.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string_view>

namespace LibcException {
struct TypeInfoVtable;
}

extern "C" {
extern LibcException::TypeInfoVtable _ZTVN10__cxxabiv117__class_type_infoE_nid_postfix;
extern LibcException::TypeInfoVtable _ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix;
extern LibcException::TypeInfoVtable _ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix;
}

namespace GuestLocale {
LibcxxFacet* LibcxxClassicFacet_nid_no_patch(LibcxxLocaleId* id);
}

namespace {

using GuestLocale::LibcxxFacet;
using GuestLocale::LibcxxFacetVtable;

constexpr std::size_t StringSize = 24;
constexpr std::uintptr_t PageSize = 0x1000;

using StringRepresentation = std::array<unsigned char, StringSize>;

template<typename TChar>
constexpr std::size_t ShortCapacity = (StringSize - 1) / sizeof(TChar) - 1;

void StoreBytes(void* destination, const void* source, std::size_t size) {
    if (!GuestCopyOut_nid_no_patch(destination, source, size)) GuestFault_nid_no_patch("libc++ classic facet: unwritable string");
}

template<typename TChar>
void* StoreShortString(void* result, std::basic_string_view<TChar> text) {
    std::array<unsigned char, sizeof(TChar) + (ShortCapacity<TChar> + 1) * sizeof(TChar)> bytes{};
    bytes[0] = static_cast<unsigned char>(text.size() << 1);
    std::memcpy(bytes.data() + sizeof(TChar), text.data(), text.size() * sizeof(TChar));
    StoreBytes(result, bytes.data(), sizeof(TChar) + (text.size() + 1) * sizeof(TChar));
    return result;
}

void APS5_VABI DeleteClassicFacet(LibcxxFacet*) {
    throw std::invalid_argument("libc++ classic facet: cannot delete the static facet");
}

constexpr LibcxxFacetVtable ClassicFacetBase{
    _ZNSt3__16locale5facetD2Ev_nid_postfix, DeleteClassicFacet, _ZNSt3__16locale5facet16__on_zero_sharedEv_nid_postfix,
};

const void* const* SingleBaseTypeVtable() {
    return reinterpret_cast<const void* const*>(&_ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix) + 2;
}

template<typename TChar>
struct ClassicNumpunctFacet {
    LibcxxFacet base;
    TChar decimalPoint;
    TChar thousandsSeparator;
    alignas(std::uint64_t) StringRepresentation grouping;
};

static_assert(offsetof(ClassicNumpunctFacet<char>, decimalPoint) == 0x10);
static_assert(offsetof(ClassicNumpunctFacet<char>, thousandsSeparator) == 0x11);
static_assert(offsetof(ClassicNumpunctFacet<char16_t>, thousandsSeparator) == 0x12);
static_assert(offsetof(ClassicNumpunctFacet<char>, grouping) == 0x18);
static_assert(sizeof(ClassicNumpunctFacet<char>) == 0x30 && sizeof(ClassicNumpunctFacet<char16_t>) == 0x30);

template<typename TChar>
struct ClassicNumpunctVtable {
    std::intptr_t offsetToTop;
    const LibcException::TypeRecord* type;
    LibcxxFacetVtable base;
    TChar (APS5_VABI *decimalPoint)(const LibcxxFacet*);
    TChar (APS5_VABI *thousandsSeparator)(const LibcxxFacet*);
    void* (APS5_VABI *grouping)(void*, const LibcxxFacet*);
    void* (APS5_VABI *truename)(void*, const LibcxxFacet*);
    void* (APS5_VABI *falsename)(void*, const LibcxxFacet*);
};

static_assert(offsetof(ClassicNumpunctVtable<char>, base) == 0x10);
static_assert(offsetof(ClassicNumpunctVtable<char>, decimalPoint) - offsetof(ClassicNumpunctVtable<char>, base) == 0x18);
static_assert(offsetof(ClassicNumpunctVtable<char>, falsename) - offsetof(ClassicNumpunctVtable<char>, base) == 0x38);

template<typename TChar>
TChar APS5_VABI NumpunctDecimalPoint(const LibcxxFacet*) {
    return TChar('.');
}

template<typename TChar>
TChar APS5_VABI NumpunctThousandsSeparator(const LibcxxFacet*) {
    return TChar(',');
}

void* APS5_VABI NumpunctGrouping(void* result, const LibcxxFacet*) {
    const StringRepresentation empty{};
    StoreBytes(result, empty.data(), empty.size());
    return result;
}

void* APS5_VABI NarrowTruename(void* result, const LibcxxFacet*) {
    return StoreShortString<char>(result, "true");
}

void* APS5_VABI NarrowFalsename(void* result, const LibcxxFacet*) {
    return StoreShortString<char>(result, "false");
}

void* APS5_VABI WideTruename(void* result, const LibcxxFacet*) {
    return StoreShortString<char16_t>(result, u"true");
}

void* APS5_VABI WideFalsename(void* result, const LibcxxFacet*) {
    return StoreShortString<char16_t>(result, u"false");
}

const LibcException::TypeRecord ClassicNarrowNumpunctType{
    SingleBaseTypeVtable(), "NSt3__18numpunctIcEE", &_ZTINSt3__16locale5facetE_nid_postfix,
};

const LibcException::TypeRecord ClassicWideNumpunctType{
    SingleBaseTypeVtable(), "NSt3__18numpunctIwEE", &_ZTINSt3__16locale5facetE_nid_postfix,
};

const ClassicNumpunctVtable<char> ClassicNarrowNumpunctVtable{
    0, &ClassicNarrowNumpunctType, ClassicFacetBase, NumpunctDecimalPoint<char>, NumpunctThousandsSeparator<char>,
    NumpunctGrouping, NarrowTruename, NarrowFalsename,
};

const ClassicNumpunctVtable<char16_t> ClassicWideNumpunctVtable{
    0, &ClassicWideNumpunctType, ClassicFacetBase, NumpunctDecimalPoint<char16_t>, NumpunctThousandsSeparator<char16_t>,
    NumpunctGrouping, WideTruename, WideFalsename,
};

class GuestCharacters {
public:
    GuestCharacters(const char* first, const char* last) : next(first), last(last) {}

    bool Empty() const { return index == size && next == last; }

    char Take() {
        if (index == size) Refill();
        return buffer[index++];
    }

private:
    void Refill() {
        const auto address = reinterpret_cast<std::uintptr_t>(next);
        const auto count = std::min<std::size_t>(static_cast<std::size_t>(last - next), PageSize - address % PageSize);
        if (!GuestCopyIn_nid_no_patch(buffer.data(), next, count)) GuestFault_nid_no_patch("libc++ collate<char>: unreadable range");
        next += count;
        size = count;
        index = 0;
    }

    const char* next;
    const char* last;
    std::array<char, PageSize> buffer{};
    std::size_t size = 0;
    std::size_t index = 0;
};

void CopyRange(char* destination, const char* first, const char* last) {
    std::array<char, PageSize> buffer{};
    while (first != last) {
        const auto source = reinterpret_cast<std::uintptr_t>(first);
        const auto target = reinterpret_cast<std::uintptr_t>(destination);
        const auto count = std::min({static_cast<std::size_t>(last - first), PageSize - source % PageSize, PageSize - target % PageSize});
        if (!GuestCopyIn_nid_no_patch(buffer.data(), first, count)) GuestFault_nid_no_patch("libc++ collate<char>: unreadable range");
        StoreBytes(destination, buffer.data(), count);
        first += count;
        destination += count;
    }
    const char terminator = 0;
    StoreBytes(destination, &terminator, 1);
}

void RequireRange(const char* first, const char* last) {
    if ((first == nullptr) != (last == nullptr) || last < first) throw std::invalid_argument("libc++ collate<char>: invalid range");
}

int APS5_VABI ClassicCollateCompare(const LibcxxFacet*, const char* first1, const char* last1, const char* first2, const char* last2) {
    RequireRange(first1, last1);
    RequireRange(first2, last2);
    GuestCharacters left(first1, last1);
    GuestCharacters right(first2, last2);
    while (!right.Empty()) {
        if (left.Empty()) return -1;
        const signed char leftCharacter = static_cast<signed char>(left.Take());
        const signed char rightCharacter = static_cast<signed char>(right.Take());
        if (leftCharacter < rightCharacter) return -1;
        if (rightCharacter < leftCharacter) return 1;
    }
    return left.Empty() ? 0 : 1;
}

std::size_t LongAllocationSize(std::size_t size) {
    return (size + 1 + 15) & ~std::size_t{15};
}

void* APS5_VABI ClassicCollateTransform(void* result, const LibcxxFacet*, const char* first, const char* last) {
    RequireRange(first, last);
    const auto size = static_cast<std::size_t>(last - first);
    if (size <= ShortCapacity<char>) {
        const unsigned char header = static_cast<unsigned char>(size << 1);
        StoreBytes(result, &header, 1);
        CopyRange(static_cast<char*>(result) + 1, first, last);
        return result;
    }
    const std::size_t allocation = LongAllocationSize(size);
    auto* data = static_cast<char*>(_Znwm_nid_postfix(allocation));
    const std::array<std::uint64_t, 3> header{allocation | 1, size, reinterpret_cast<std::uint64_t>(data)};
    try {
        StoreBytes(result, header.data(), sizeof(header));
        CopyRange(data, first, last);
    } catch (...) {
        _ZdlPv_nid_postfix(data);
        throw;
    }
    return result;
}

std::int64_t APS5_VABI ClassicCollateHash(const LibcxxFacet*, const char* first, const char* last) {
    RequireRange(first, last);
    constexpr unsigned shift = 56;
    constexpr std::uint64_t topNibble = std::uint64_t{0xf} << 60;
    std::uint64_t hash = 0;
    GuestCharacters source(first, last);
    while (!source.Empty()) {
        const auto extended = static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<signed char>(source.Take())));
        hash = (hash << 4) + extended;
        const std::uint64_t carried = hash & topNibble;
        hash ^= carried | (carried >> shift);
    }
    return static_cast<std::int64_t>(hash);
}

struct CollateVtable {
    std::intptr_t offsetToTop;
    const LibcException::TypeRecord* type;
    LibcxxFacetVtable base;
    decltype(&ClassicCollateCompare) compare;
    decltype(&ClassicCollateTransform) transform;
    decltype(&ClassicCollateHash) hash;
};

static_assert(offsetof(CollateVtable, compare) - offsetof(CollateVtable, base) == 0x18);
static_assert(offsetof(CollateVtable, hash) - offsetof(CollateVtable, base) == 0x28);

const LibcException::TypeRecord ClassicCollateType{
    SingleBaseTypeVtable(), "NSt3__17collateIcEE", &_ZTINSt3__16locale5facetE_nid_postfix,
};

const CollateVtable ClassicCollateVtable{
    0, &ClassicCollateType, ClassicFacetBase, ClassicCollateCompare, ClassicCollateTransform, ClassicCollateHash,
};

std::int64_t APS5_VABI ClassicMessagesOpen(const LibcxxFacet*, const void*, const void*) {
    NotImplemented_nid_no_patch(__func__);
}

void* APS5_VABI ClassicMessagesGet(void*, const LibcxxFacet*, std::int64_t, int, int, const void*) {
    NotImplemented_nid_no_patch(__func__);
}

void APS5_VABI ClassicMessagesClose(const LibcxxFacet*, std::int64_t) {
    NotImplemented_nid_no_patch(__func__);
}

struct MessagesVtable {
    std::intptr_t offsetToTop;
    const LibcException::MultipleTypeRecord<2>* type;
    LibcxxFacetVtable base;
    decltype(&ClassicMessagesOpen) open;
    decltype(&ClassicMessagesGet) get;
    decltype(&ClassicMessagesClose) close;
};

static_assert(offsetof(MessagesVtable, open) - offsetof(MessagesVtable, base) == 0x18);
static_assert(offsetof(MessagesVtable, close) - offsetof(MessagesVtable, base) == 0x28);

constexpr std::int64_t PublicBase = 2;

const LibcException::TypeRecord ClassicMessagesBaseType{
    reinterpret_cast<const void* const*>(&_ZTVN10__cxxabiv117__class_type_infoE_nid_postfix) + 2, "NSt3__113messages_baseE", nullptr,
};

const LibcException::MultipleTypeRecord<2> ClassicMessagesType{
    reinterpret_cast<const void* const*>(&_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix) + 2, "NSt3__18messagesIcEE", 0, 2,
    {{&_ZTINSt3__16locale5facetE_nid_postfix, PublicBase}, {&ClassicMessagesBaseType, PublicBase}},
};

const MessagesVtable ClassicMessagesVtable{
    0, &ClassicMessagesType, ClassicFacetBase, ClassicMessagesOpen, ClassicMessagesGet, ClassicMessagesClose,
};

}

namespace GuestLocale {

LibcxxFacet* LibcxxClassicFacet_nid_no_patch(LibcxxLocaleId* id) {
    static ClassicNumpunctFacet<char> narrowNumpunct{{&ClassicNarrowNumpunctVtable.base, 1}, '.', ',', {}};
    static ClassicNumpunctFacet<char16_t> wideNumpunct{{&ClassicWideNumpunctVtable.base, 1}, u'.', u',', {}};
    static LibcxxFacet narrowCollate{&ClassicCollateVtable.base, 1};
    static LibcxxFacet narrowMessages{&ClassicMessagesVtable.base, 1};
    if (id == &_ZNSt3__18numpunctIcE2idE_nid_postfix) return &narrowNumpunct.base;
    if (id == &_ZNSt3__18numpunctIwE2idE_nid_postfix) return &wideNumpunct.base;
    if (id == &_ZNSt3__17collateIcE2idE_nid_postfix) return &narrowCollate;
    if (id == &_ZNSt3__18messagesIcE2idE_nid_postfix) return &narrowMessages;
    return nullptr;
}

}
