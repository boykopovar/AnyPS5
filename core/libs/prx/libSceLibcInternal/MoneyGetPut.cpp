#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libSceLibcInternal/include/PendingExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/General.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>

extern "C" {
extern std::uint64_t _ZNSt5ctypeIcE2idE_nid_postfix;
extern std::uint64_t _ZNSt10moneypunctIcLb0EE2idE_nid_postfix;
extern std::uint64_t _ZNSt10moneypunctIcLb1EE2idE_nid_postfix;
extern std::int32_t _ZNSt6locale2id7_Id_cntE_nid_postfix;
}

namespace {

const GuestLocale::CharMoneyGetVtable& CharMoneyGet(const GuestLocale::Facet* self) {
    return *reinterpret_cast<const GuestLocale::CharMoneyGetVtable*>(self->vtable);
}

const GuestLocale::WideMoneyGetVtable& WideMoneyGet(const GuestLocale::Facet* self) {
    return *reinterpret_cast<const GuestLocale::WideMoneyGetVtable*>(self->vtable);
}

const GuestLocale::CharMoneyPutVtable& CharMoneyPut(const GuestLocale::Facet* self) {
    return *reinterpret_cast<const GuestLocale::CharMoneyPutVtable*>(self->vtable);
}

const GuestLocale::WideMoneyPutVtable& WideMoneyPut(const GuestLocale::Facet* self) {
    return *reinterpret_cast<const GuestLocale::WideMoneyPutVtable*>(self->vtable);
}

constexpr std::size_t MonetaryCategory = 3;
constexpr std::size_t WideElementSize = sizeof(std::uint16_t);

void APS5_VABI DestroyMoneyFacet(GuestLocale::Facet*) {}

void APS5_VABI DeleteMoneyFacet(GuestLocale::Facet* self) {
    if (self == nullptr) throw std::invalid_argument("money facet delete: null object");
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI RetainMoneyFacet(GuestLocale::Facet* self) {
    if (self == nullptr) throw std::invalid_argument("money facet retain: null object");
    std::atomic_ref<std::uint32_t>(self->references).fetch_add(1);
}

GuestLocale::Facet* APS5_VABI ReleaseMoneyFacet(GuestLocale::Facet* self) {
    if (self == nullptr) throw std::invalid_argument("money facet release: null object");
    return std::atomic_ref<std::uint32_t>(self->references).fetch_sub(1) == 1 ? self : nullptr;
}

GuestLocale::InputIterator APS5_VABI WideMoneyDoGetLongDouble(const GuestLocale::Facet*, GuestLocale::InputIterator first, GuestLocale::InputIterator, bool, GuestLocale::IosBase*, std::int32_t*, long double*) {
    _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix();
    return first;
}

GuestLocale::InputIterator APS5_VABI WideMoneyDoGetString(const GuestLocale::Facet*, GuestLocale::InputIterator first, GuestLocale::InputIterator, bool, GuestLocale::IosBase*, std::int32_t*, void*) {
    _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE_nid_postfix();
    return first;
}

GuestLocale::OutputIterator APS5_VABI WideMoneyDoPutLongDouble(const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool, GuestLocale::IosBase*, std::uint16_t, long double) {
    _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewe_nid_postfix();
    return out;
}

GuestLocale::OutputIterator APS5_VABI WideMoneyDoPutString(const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool, GuestLocale::IosBase*, std::uint16_t, const void*) {
    _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewRKSbIwS2_SaIwEE_nid_postfix();
    return out;
}

const GuestLocale::WideMoneyGetVtable g_wideMoneyGetVtable{
    {DestroyMoneyFacet, DeleteMoneyFacet, RetainMoneyFacet, ReleaseMoneyFacet},
    WideMoneyDoGetLongDouble,
    WideMoneyDoGetString,
};

const GuestLocale::WideMoneyPutVtable g_wideMoneyPutVtable{
    {DestroyMoneyFacet, DeleteMoneyFacet, RetainMoneyFacet, ReleaseMoneyFacet},
    WideMoneyDoPutLongDouble,
    WideMoneyDoPutString,
};

void InitMoneyFacet(GuestLocale::Facet* self, const GuestLocale::FacetVtable* vtable, std::size_t refs) {
    self->vtable = vtable;
    self->references = static_cast<std::uint32_t>(refs);
    self->reserved = static_cast<std::uint32_t>(static_cast<std::uint64_t>(refs) >> 32);
}

void PutWideElement(GuestLocale::OutputIterator& out, std::uint16_t element) {
    if (out.failed) return;
    GuestLocale::Streambuf* buffer = out.buffer;
    if (buffer == nullptr) {
        out.failed = true;
        return;
    }
    char* next = buffer->putNext != nullptr ? *buffer->putNext : nullptr;
    char* end = buffer->putEnd != nullptr ? *buffer->putEnd : nullptr;
    if (next != nullptr && end != nullptr && end >= next && static_cast<std::size_t>(end - next) >= WideElementSize) {
        *buffer->putNext = next + WideElementSize;
        std::memcpy(next, &element, WideElementSize);
        return;
    }
    if (buffer->vtable == nullptr || buffer->vtable->overflow == nullptr || buffer->vtable->overflow(buffer, element) == -1) {
        out.failed = true;
    }
}

constexpr std::int32_t IosLeft = 0x2;
constexpr std::int32_t IosInternal = 0x8;
constexpr std::int32_t IosAdjustField = 0xe;
constexpr std::int32_t IosShowBase = 0x80;

constexpr char MoneySymbol = '$';
constexpr char MoneySign = '+';
constexpr char MoneyValue = 'v';
constexpr char MoneyNone = 'x';
constexpr char MoneySpace = ' ';

using MpunctText = GuestLocale::String* (APS5_VABI*)(GuestLocale::String* result, const GuestLocale::Facet* self);

struct CharMpunctVtable {
    GuestLocale::FacetVtable facet;
    char (APS5_VABI *decimalPoint)(const GuestLocale::Facet* self);
    char (APS5_VABI *thousandsSep)(const GuestLocale::Facet* self);
    MpunctText grouping;
    MpunctText currencySymbol;
    MpunctText positiveSign;
    MpunctText negativeSign;
    int (APS5_VABI *fractionDigits)(const GuestLocale::Facet* self);
    GuestLocale::MoneyPattern (APS5_VABI *positiveFormat)(const GuestLocale::Facet* self);
    GuestLocale::MoneyPattern (APS5_VABI *negativeFormat)(const GuestLocale::Facet* self);
};

static_assert(offsetof(CharMpunctVtable, decimalPoint) == 0x20);
static_assert(offsetof(CharMpunctVtable, grouping) == 0x30);
static_assert(offsetof(CharMpunctVtable, fractionDigits) == 0x50);
static_assert(offsetof(CharMpunctVtable, negativeFormat) == 0x60);

std::uint64_t EnsureFacetId(std::uint64_t& id) {
    std::atomic_ref<std::uint64_t> slot(id);
    if (slot.load() == 0) {
        _Locksyslock_nid_postfix();
        if (slot.load() == 0) slot.store(static_cast<std::uint64_t>(++_ZNSt6locale2id7_Id_cntE_nid_postfix));
        _Unlocksyslock_nid_postfix();
    }
    return slot.load();
}

const GuestLocale::Facet* UseFacet(const GuestLocale::IosBase* stream, std::uint64_t& id, GuestLocale::GlobalLocaleHold& hold, const char* missing) {
    if (stream == nullptr || stream->locale == nullptr || *stream->locale == nullptr) throw std::invalid_argument("money_put<char>: a stream without a locale");
    const std::uint64_t index = EnsureFacetId(id);
    const GuestLocale::Implementation* locale = *stream->locale;
    const GuestLocale::Facet* facet = index < locale->facetCount ? locale->facets[index] : nullptr;
    if (facet == nullptr && locale->transparent) facet = hold.Find(index);
    if (facet == nullptr) throw std::runtime_error(missing);
    return facet;
}

const GuestLocale::CtypeVtable& CharCtype(const GuestLocale::Facet* facet) {
    return *reinterpret_cast<const GuestLocale::CtypeVtable*>(facet->vtable);
}

const CharMpunctVtable& CharMpunct(const GuestLocale::Facet* facet) {
    return *reinterpret_cast<const CharMpunctVtable*>(facet->vtable);
}

std::string StringText(const GuestLocale::String& value) {
    return std::string(value.capacity > GuestLocale::StringInlineCapacity ? value.pointer : value.buffer, value.size);
}

std::string TakeString(MpunctText method, const GuestLocale::Facet* facet) {
    GuestLocale::String value{};
    method(&value, facet);
    std::string text = StringText(value);
    if (value.capacity > GuestLocale::StringInlineCapacity) LibcReleaseStringStorage_nid_no_patch(&value);
    return text;
}

std::size_t AtomIndex(const char* atoms, std::size_t count, char character) {
    const char* found = std::char_traits<char>::find(atoms, count, character);
    return found == nullptr ? count : static_cast<std::size_t>(found - atoms);
}

bool ValidGroup(char group) {
    return static_cast<signed char>(group) != CHAR_MAX && static_cast<signed char>(group) > 0;
}

void PutText(GuestLocale::OutputIterator& out, const char* text, std::size_t count) {
    if (count != 0) out = LibcPutCharacters_nid_no_patch(out, text, count);
}

void PutRepeat(GuestLocale::OutputIterator& out, char character, std::size_t count) {
    if (count != 0) out = LibcRepeatCharacter_nid_no_patch(out, character, count);
}

GuestLocale::OutputIterator PutMoneyField(GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, char fill, bool negative, std::string value, char zero) {
    GuestLocale::GlobalLocaleHold hold;
    const GuestLocale::Facet* facet = international
        ? UseFacet(stream, _ZNSt10moneypunctIcLb1EE2idE_nid_postfix, hold, "money_put<char>: the locale has no moneypunct<char, true> and its _Getcat is not implemented")
        : UseFacet(stream, _ZNSt10moneypunctIcLb0EE2idE_nid_postfix, hold, "money_put<char>: the locale has no moneypunct<char, false> and its _Getcat is not implemented");
    const CharMpunctVtable& punct = CharMpunct(facet);
    const std::string grouping = TakeString(punct.grouping, facet);
    const int signedDigits = punct.fractionDigits(facet);
    const std::size_t fractionDigits = signedDigits < 0 ? 0u - static_cast<std::uint32_t>(signedDigits) : static_cast<std::uint32_t>(signedDigits);
    if (value.size() <= fractionDigits) {
        value.insert(0, fractionDigits - value.size() + 1, zero);
    } else if (ValidGroup(grouping.c_str()[0])) {
        const char separator = punct.thousandsSep(facet);
        const char* group = grouping.c_str();
        std::size_t offset = value.size() - fractionDigits;
        while (ValidGroup(*group) && static_cast<std::size_t>(static_cast<signed char>(*group)) < offset) {
            offset -= static_cast<std::size_t>(static_cast<signed char>(*group));
            value.insert(offset, 1, separator);
            if (static_cast<signed char>(group[1]) > 0) ++group;
        }
    }
    const GuestLocale::MoneyPattern pattern = negative ? punct.negativeFormat(facet) : punct.positiveFormat(facet);
    const std::string sign = TakeString(negative ? punct.negativeSign : punct.positiveSign, facet);
    std::string symbol;
    if ((stream->flags & IosShowBase) != 0) symbol = TakeString(punct.currencySymbol, facet);
    bool internalFill = false;
    std::size_t length = 0;
    for (std::size_t index = 0; index < 4; ++index) {
        switch (pattern.field[index]) {
            case MoneySymbol: length += symbol.size(); break;
            case MoneySign: length += sign.size(); break;
            case MoneyValue: length += value.size() + (fractionDigits > 0 ? 1 : 0) + (value.size() <= fractionDigits ? fractionDigits - value.size() + 1 : 0); break;
            case MoneySpace: ++length; [[fallthrough]];
            case MoneyNone: if (index != 3) internalFill = true; break;
            default: break;
        }
    }
    const std::int32_t width = stream->width;
    std::size_t fillCount = width <= 0 || static_cast<std::size_t>(width) <= length ? 0 : static_cast<std::size_t>(width) - length;
    const std::int32_t adjust = stream->flags & IosAdjustField;
    if (adjust != IosLeft && (adjust != IosInternal || !internalFill)) {
        PutRepeat(out, fill, fillCount);
        fillCount = 0;
    }
    for (std::size_t index = 0; index < 4; ++index) {
        switch (pattern.field[index]) {
            case MoneySymbol: PutText(out, symbol.data(), symbol.size()); break;
            case MoneySign: if (!sign.empty()) PutText(out, sign.data(), 1); break;
            case MoneyValue:
                if (fractionDigits == 0) {
                    PutText(out, value.data(), value.size());
                } else if (value.size() <= fractionDigits) {
                    const char point = punct.decimalPoint(facet);
                    PutText(out, &zero, 1);
                    PutText(out, &point, 1);
                    PutRepeat(out, zero, fractionDigits - value.size());
                    PutText(out, value.data(), value.size());
                } else {
                    const char point = punct.decimalPoint(facet);
                    PutText(out, value.data(), value.size() - fractionDigits);
                    PutText(out, &point, 1);
                    PutText(out, value.data() + value.size() - fractionDigits, fractionDigits);
                }
                break;
            case MoneySpace: PutRepeat(out, fill, 1); [[fallthrough]];
            case MoneyNone:
                if (adjust == IosInternal) {
                    PutRepeat(out, fill, fillCount);
                    fillCount = 0;
                }
                break;
            default: break;
        }
    }
    if (sign.size() > 1) PutText(out, sign.data() + 1, sign.size() - 1);
    stream->width = 0;
    PutRepeat(out, fill, fillCount);
    return out;
}

}

extern "C" {

GuestLocale::InputIterator APS5_VABI _ZNKSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE3getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, long double* value) {
    return CharMoneyGet(self).getLongDouble(self, first, last, international, stream, state, value);
}

GuestLocale::InputIterator APS5_VABI sceLibcInternalMoneyGetString_nid_no_patch(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, GuestLocale::String* value) {
    return CharMoneyGet(self).getString(self, first, last, international, stream, state, value);
}
APS5_EXPORT("2fxdcyt5tGs", sceLibcInternalMoneyGetString_nid_no_patch);

GuestLocale::InputIterator APS5_VABI _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE3getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, long double* value) {
    return WideMoneyGet(self).getLongDouble(self, first, last, international, stream, state, value);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE3getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, void* value) {
    return WideMoneyGet(self).getString(self, first, last, international, stream, state, value);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE3putES3_bRSt8ios_basece_nid_postfix(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, char fill, long double units) {
    return CharMoneyPut(self).putLongDouble(self, out, international, stream, fill, units);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE3putES3_bRSt8ios_basecRKSs_nid_postfix(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, char fill, const GuestLocale::String* digits) {
    return CharMoneyPut(self).putString(self, out, international, stream, fill, digits);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE3putES3_bRSt8ios_basewe_nid_postfix(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, std::uint16_t fill, long double units) {
    return WideMoneyPut(self).putLongDouble(self, out, international, stream, fill, units);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE3putES3_bRSt8ios_basewRKSbIwS2_SaIwEE_nid_postfix(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, std::uint16_t fill, const void* digits) {
    return WideMoneyPut(self).putString(self, out, international, stream, fill, digits);
}

void APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs) {
    if (self == nullptr) throw std::invalid_argument("money_get<wchar_t>::money_get: null object");
    InitMoneyFacet(self, &g_wideMoneyGetVtable.facet, refs);
}

std::size_t APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const*) {
    if (facet != nullptr && *facet == nullptr) {
        auto* object = static_cast<GuestLocale::Facet*>(_Znwm_nid_postfix(sizeof(GuestLocale::Facet)));
        _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix(object, 0);
        *facet = object;
    }
    return MonetaryCategory;
}

void APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs) {
    if (self == nullptr) throw std::invalid_argument("money_put<wchar_t>::money_put: null object");
    if (info == nullptr) throw std::invalid_argument("money_put<wchar_t>::money_put: null _Locinfo");
    InitMoneyFacet(self, &g_wideMoneyPutVtable.facet, refs);
}

GuestLocale::OutputIterator APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE4_PutES3_St22_String_const_iteratorISt11_String_valISt13_Simple_typesIwEEEm_nid_postfix(GuestLocale::OutputIterator out, const std::uint16_t* source, std::size_t count) {
    if (count != 0 && source == nullptr) throw std::invalid_argument("money_put<wchar_t>::_Put: null source");
    for (std::size_t index = 0; index < count && !out.failed; ++index) PutWideElement(out, source[index]);
    return out;
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE6do_putES3_bRSt8ios_basece_nid_postfix(const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, char fill, long double units) {
    bool negative = false;
    if (units < 0) {
        negative = true;
        units = -units;
    }
    std::size_t exponent = 0;
    for (; 1e35 <= units && exponent < 5000; exponent += 10) units /= 1e10;
    char digits[40];
    const int count = sprintf_s_nid_postfix(digits, sizeof(digits), "%.0Lf", units);
    if (count < 0) return out;
    GuestLocale::GlobalLocaleHold hold;
    const GuestLocale::Facet* ctype = UseFacet(stream, _ZNSt5ctypeIcE2idE_nid_postfix, hold, "money_put<char>::do_put: the locale has no ctype<char>");
    const GuestLocale::CtypeVtable& widen = CharCtype(ctype);
    const char zero = widen.widen(ctype, '0');
    std::string value(static_cast<std::size_t>(count), '\0');
    widen.widenRange(ctype, digits, digits + count, value.data());
    value.append(exponent, zero);
    return PutMoneyField(out, international, stream, fill, negative, std::move(value), zero);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE6do_putES3_bRSt8ios_basecRKSs_nid_postfix(const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, char fill, const GuestLocale::String* digits) {
    static constexpr char Source[] = "0123456789-";
    constexpr std::size_t MinusAtom = 10;
    if (digits == nullptr) throw std::invalid_argument("money_put<char>::do_put: null digit string");
    GuestLocale::GlobalLocaleHold hold;
    const GuestLocale::Facet* ctype = UseFacet(stream, _ZNSt5ctypeIcE2idE_nid_postfix, hold, "money_put<char>::do_put: the locale has no ctype<char>");
    char atoms[sizeof(Source)];
    CharCtype(ctype).widenRange(ctype, Source, Source + sizeof(Source), atoms);
    const std::string text = StringText(*digits);
    const bool negative = !text.empty() && text[0] == atoms[MinusAtom];
    const std::size_t start = negative ? 1 : 0;
    std::size_t end = start;
    while (end < text.size() && AtomIndex(atoms, sizeof(atoms), text[end]) < MinusAtom) ++end;
    std::string value = text.substr(start, end - start);
    if (value.empty()) value.push_back(atoms[0]);
    return PutMoneyField(out, international, stream, fill, negative, std::move(value), atoms[0]);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE8_PutmfldES3_bRSt8ios_basecbSsc_nid_postfix(const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, char fill, bool negative, GuestLocale::String* value, char zero) {
    if (value == nullptr) throw std::invalid_argument("money_put<char>::_Putmfld: null value");
    return PutMoneyField(out, international, stream, fill, negative, StringText(*value), zero);
}

}
