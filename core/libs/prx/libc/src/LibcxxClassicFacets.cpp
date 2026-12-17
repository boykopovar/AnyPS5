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
extern LibcException::TypeInfoVtable _ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix;
extern LibcException::TypeInfoVtable _ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix;
}

const LibcException::TypeRecord* LibcxxCodecvtBaseType_nid_no_patch();

namespace GuestLocale {
LibcxxFacet* LibcxxClassicFacet_nid_no_patch(LibcxxLocaleId* id);
}

namespace {

using GuestLocale::LibcxxFacet;
using GuestLocale::LibcxxFacetVtable;

constexpr std::size_t StringSize = 24;
constexpr std::uintptr_t PageSize = 0x1000;
constexpr std::int64_t PublicBase = 2;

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

int APS5_VABI CollateCompare(const LibcxxFacet*, const char* first1, const char* last1, const char* first2, const char* last2) {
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

void* APS5_VABI CollateTransform(void* result, const LibcxxFacet*, const char* first, const char* last) {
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

std::int64_t APS5_VABI CollateHash(const LibcxxFacet*, const char* first, const char* last) {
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
    decltype(&CollateCompare) compare;
    decltype(&CollateTransform) transform;
    decltype(&CollateHash) hash;
};

static_assert(offsetof(CollateVtable, compare) - offsetof(CollateVtable, base) == 0x18);
static_assert(offsetof(CollateVtable, hash) - offsetof(CollateVtable, base) == 0x28);

const LibcException::TypeRecord ClassicCollateType{
    SingleBaseTypeVtable(), "NSt3__17collateIcEE", &_ZTINSt3__16locale5facetE_nid_postfix,
};

const CollateVtable ClassicCollateVtable{
    0, &ClassicCollateType, ClassicFacetBase, CollateCompare, CollateTransform, CollateHash,
};


constexpr int ConversionOk = 0;
constexpr int ConversionPartial = 1;
constexpr int ConversionError = 2;
constexpr int ConversionNoconv = 3;

class GuestOutput {
public:
    explicit GuestOutput(void* first) : start(static_cast<unsigned char*>(first)), next(start) {}

    void Put(const void* bytes, std::size_t size) {
        const auto address = reinterpret_cast<std::uintptr_t>(next);
        if (size > PageSize - address % PageSize) {
            Flush();
            StoreBytes(next, bytes, size);
            next += size;
            start = next;
            return;
        }
        if (count != 0 && reinterpret_cast<std::uintptr_t>(start) / PageSize != address / PageSize) Flush();
        std::memcpy(pending.data() + count, bytes, size);
        count += size;
        next += size;
    }

    void Flush() {
        if (count != 0) StoreBytes(start, pending.data(), count);
        count = 0;
        start = next;
    }

private:
    unsigned char* start;
    unsigned char* next;
    std::array<unsigned char, PageSize> pending{};
    std::size_t count = 0;
};

class GuestInput {
public:
    explicit GuestInput(GuestOutput& output) : output(output) {}

    unsigned char At(const unsigned char* address) {
        if (address < begin || address >= end) Load(address);
        return chunk[static_cast<std::size_t>(address - begin)];
    }

private:
    void Load(const unsigned char* address) {
        output.Flush();
        const auto count = PageSize - reinterpret_cast<std::uintptr_t>(address) % PageSize;
        if (!GuestCopyIn_nid_no_patch(chunk.data(), address, count)) GuestFault_nid_no_patch("libc++ codecvt<char32_t, char>: unreadable range");
        begin = address;
        end = address + count;
    }

    GuestOutput& output;
    std::array<unsigned char, PageSize> chunk{};
    const unsigned char* begin = nullptr;
    const unsigned char* end = nullptr;
};

std::intptr_t Distance(const void* first, const void* last) {
    return static_cast<std::intptr_t>(reinterpret_cast<std::uintptr_t>(last) - reinterpret_cast<std::uintptr_t>(first));
}

void StorePointer(void* destination, const void* value) {
    StoreBytes(destination, &value, sizeof(value));
}

struct Utf8Lead {
    int length;
    unsigned char secondLow;
    unsigned char secondHigh;
};

Utf8Lead LeadOf(unsigned char lead) {
    if (lead < 0x80) return {1, 0, 0};
    if (lead < 0xc2) return {0, 0, 0};
    if (lead < 0xe0) return {2, 0x80, 0xbf};
    if (lead == 0xe0) return {3, 0xa0, 0xbf};
    if (lead == 0xed) return {3, 0x80, 0x9f};
    if (lead < 0xf0) return {3, 0x80, 0xbf};
    if (lead == 0xf0) return {4, 0x90, 0xbf};
    if (lead == 0xf4) return {4, 0x80, 0x8f};
    if (lead < 0xf5) return {4, 0x80, 0xbf};
    return {0, 0, 0};
}

bool IsContinuation(unsigned char value) {
    return (value & 0xc0) == 0x80;
}

char32_t Assemble(const std::array<unsigned char, 4>& bytes, int length) {
    static constexpr std::array<unsigned char, 5> leadMask{0, 0x7f, 0x1f, 0x0f, 0x07};
    char32_t value = bytes[0] & leadMask[static_cast<std::size_t>(length)];
    for (int index = 1; index < length; ++index) value = (value << 6) | (bytes[static_cast<std::size_t>(index)] & 0x3f);
    return value;
}

int APS5_VABI Char32CodecvtIn(const LibcxxFacet*, void*, const char* first1, const char* last1, const char** mid1,
    char32_t* first2, char32_t* last2, char32_t** mid2) {
    auto* from = reinterpret_cast<const unsigned char*>(first1);
    const auto* fromEnd = reinterpret_cast<const unsigned char*>(last1);
    char32_t* to = first2;
    GuestOutput output(first2);
    GuestInput input(output);
    int result = ConversionOk;
    while (from < fromEnd && to < last2) {
        std::array<unsigned char, 4> bytes{input.At(from)};
        const Utf8Lead lead = LeadOf(bytes[0]);
        if (lead.length == 0) {
            result = ConversionError;
            break;
        }
        const std::intptr_t available = Distance(from, fromEnd);
        int index = 1;
        for (; index < lead.length; ++index) {
            if (available <= index) {
                result = ConversionPartial;
                break;
            }
            bytes[static_cast<std::size_t>(index)] = input.At(from + index);
            const unsigned char value = bytes[static_cast<std::size_t>(index)];
            if (index == 1 ? value < lead.secondLow || value > lead.secondHigh : !IsContinuation(value)) {
                result = ConversionError;
                break;
            }
        }
        if (result != ConversionOk) break;
        const char32_t character = Assemble(bytes, lead.length);
        output.Put(&character, sizeof(character));
        from += lead.length;
        ++to;
    }
    if (result == ConversionOk && from < fromEnd) result = ConversionPartial;
    output.Flush();
    StorePointer(mid1, from);
    StorePointer(mid2, to);
    return result;
}

int APS5_VABI Char32CodecvtOut(const LibcxxFacet*, void*, const char32_t* first1, const char32_t* last1, const char32_t** mid1,
    char* first2, char* last2, char** mid2) {
    const char32_t* from = first1;
    char* to = first2;
    GuestOutput output(first2);
    GuestInput input(output);
    int result = ConversionOk;
    for (; from < last1; ++from) {
        const auto* bytes = reinterpret_cast<const unsigned char*>(from);
        char32_t character = 0;
        for (int index = 3; index >= 0; --index) character = (character << 8) | input.At(bytes + index);
        if ((character >= 0xd800 && character <= 0xdfff) || character > 0x10ffff) {
            result = ConversionError;
            break;
        }
        const int length = character < 0x80 ? 1 : character < 0x800 ? 2 : character < 0x10000 ? 3 : 4;
        if (Distance(to, last2) < length) {
            result = ConversionPartial;
            break;
        }
        static constexpr std::array<unsigned char, 5> leadMarker{0, 0, 0xc0, 0xe0, 0xf0};
        for (int index = 0; index < length; ++index) {
            const int shift = 6 * (length - 1 - index);
            const auto value = static_cast<unsigned char>(index == 0
                ? leadMarker[static_cast<std::size_t>(length)] | (character >> shift)
                : 0x80 | ((character >> shift) & 0x3f));
            output.Put(&value, 1);
            ++to;
        }
    }
    output.Flush();
    StorePointer(mid1, from);
    StorePointer(mid2, to);
    return result;
}

int APS5_VABI Char32CodecvtUnshift(const LibcxxFacet*, void*, char* first, char*, char** next) {
    StorePointer(next, first);
    return ConversionNoconv;
}

int APS5_VABI Char32CodecvtEncoding(const LibcxxFacet*) {
    return 0;
}

bool APS5_VABI Char32CodecvtAlwaysNoconv(const LibcxxFacet*) {
    return false;
}

int APS5_VABI Char32CodecvtLength(const LibcxxFacet*, void*, const char* first, const char* last, std::size_t maximum) {
    const auto* start = reinterpret_cast<const unsigned char*>(first);
    const auto* from = start;
    const auto* fromEnd = reinterpret_cast<const unsigned char*>(last);
    GuestOutput unused(nullptr);
    GuestInput input(unused);
    for (std::size_t count = 0; from < fromEnd && count < maximum; ++count) {
        std::array<unsigned char, 4> bytes{input.At(from)};
        const Utf8Lead lead = LeadOf(bytes[0]);
        if (lead.length == 0 || Distance(from, fromEnd) < lead.length) break;
        for (int index = 1; index < lead.length; ++index) bytes[static_cast<std::size_t>(index)] = input.At(from + index);
        if (lead.length > 1 && (bytes[1] < lead.secondLow || bytes[1] > lead.secondHigh)) break;
        if (!std::all_of(bytes.begin() + 2, bytes.begin() + std::max(lead.length, 2), IsContinuation)) break;
        from += lead.length;
    }
    return static_cast<int>(from - start);
}

int APS5_VABI Char32CodecvtMaxLength(const LibcxxFacet*) {
    return 4;
}

struct Char32CodecvtVtable {
    std::intptr_t offsetToTop;
    const LibcException::MultipleTypeRecord<2>* type;
    LibcxxFacetVtable base;
    decltype(&Char32CodecvtOut) out;
    decltype(&Char32CodecvtIn) in;
    decltype(&Char32CodecvtUnshift) unshift;
    decltype(&Char32CodecvtEncoding) encoding;
    decltype(&Char32CodecvtAlwaysNoconv) alwaysNoconv;
    decltype(&Char32CodecvtLength) length;
    decltype(&Char32CodecvtMaxLength) maxLength;
};

static_assert(offsetof(Char32CodecvtVtable, out) - offsetof(Char32CodecvtVtable, base) == 0x18);
static_assert(offsetof(Char32CodecvtVtable, maxLength) - offsetof(Char32CodecvtVtable, base) == 0x48);

const LibcException::MultipleTypeRecord<2> ClassicChar32CodecvtType{
    reinterpret_cast<const void* const*>(&_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix) + 2,
    "NSt3__17codecvtIDic11__mbstate_tEE", 0, 2,
    {{&_ZTINSt3__16locale5facetE_nid_postfix, PublicBase}, {LibcxxCodecvtBaseType_nid_no_patch(), PublicBase}},
};

const Char32CodecvtVtable ClassicChar32CodecvtVtable{
    0, &ClassicChar32CodecvtType, ClassicFacetBase, Char32CodecvtOut, Char32CodecvtIn, Char32CodecvtUnshift,
    Char32CodecvtEncoding, Char32CodecvtAlwaysNoconv, Char32CodecvtLength, Char32CodecvtMaxLength,
};

}

namespace GuestLocale {

LibcxxFacet* LibcxxClassicFacet_nid_no_patch(LibcxxLocaleId* id) {
    static ClassicNumpunctFacet<char> narrowNumpunct{{&ClassicNarrowNumpunctVtable.base, 1}, '.', ',', {}};
    static ClassicNumpunctFacet<char16_t> wideNumpunct{{&ClassicWideNumpunctVtable.base, 1}, u'.', u',', {}};
    static LibcxxFacet narrowCollate{&ClassicCollateVtable.base, 1};
    static LibcxxFacet char32Codecvt{&ClassicChar32CodecvtVtable.base, 1};
    if (id == &_ZNSt3__18numpunctIcE2idE_nid_postfix) return &narrowNumpunct.base;
    if (id == &_ZNSt3__18numpunctIwE2idE_nid_postfix) return &wideNumpunct.base;
    if (id == &_ZNSt3__17collateIcE2idE_nid_postfix) return &narrowCollate;
    if (id == &_ZNSt3__17codecvtIDic11__mbstate_tE2idE_nid_postfix) return &char32Codecvt;
    return nullptr;
}

}
