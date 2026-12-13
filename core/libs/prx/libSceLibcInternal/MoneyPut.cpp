// Derived from Microsoft C++ Standard Library (stl/inc/xlocmon)
// https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/xlocmon
//
// Copyright (c) Microsoft Corporation.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "prx/libSceLibcInternal/include/Moneypunct.hpp"
#include "prx/libSceLibcInternal/include/MoneyPut.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "SceTypes.hpp"
#include <algorithm>
#include <atomic>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <vector>

extern "C" {
extern std::int32_t _ZNSt6locale2id7_Id_cntE_nid_postfix;
extern std::uint64_t _ZNSt5ctypeIcE2idE_nid_postfix;
extern std::uint64_t _ZNSt5ctypeIwE2idE_nid_postfix;
}

using GuestLocale::MpunctFacet;

namespace {

constexpr std::int32_t IosLeft = 0x2;
constexpr std::int32_t IosInternal = 0x8;
constexpr std::int32_t IosAdjustField = 0xe;
constexpr std::int32_t IosShowBase = 0x80;
constexpr char PatternSymbol = '$';
constexpr char PatternSign = '+';
constexpr char PatternSpace = ' ';
constexpr char PatternValue = 'v';
constexpr char PatternNone = 'x';

const GuestLocale::Facet* FindFacet(const GuestLocale::IosBase* stream, std::uint64_t& id, GuestLocale::GlobalLocaleHold& hold) {
    std::atomic_ref<std::uint64_t> slot(id);
    if (slot.load() == 0) {
        _Locksyslock_nid_postfix();
        if (slot.load() == 0) slot.store(static_cast<std::uint64_t>(++_ZNSt6locale2id7_Id_cntE_nid_postfix));
        _Unlocksyslock_nid_postfix();
    }
    const std::uint64_t index = slot.load();
    const GuestLocale::Implementation* locale = *stream->locale;
    const GuestLocale::Facet* facet = index < locale->facetCount ? locale->facets[index] : nullptr;
    if (facet != nullptr || !locale->transparent) return facet;
    return hold.Find(index);
}

template<typename Text> struct MoneyText;

template<> struct MoneyText<char> {
    static constexpr std::size_t InlineCapacity = GuestLocale::StringInlineCapacity;

    static std::vector<char> Widen(const GuestLocale::IosBase* stream, const char* text, std::size_t count) {
        std::vector<char> result(text, text + count);
        GuestLocale::GlobalLocaleHold hold;
        if (const GuestLocale::Facet* ctype = FindFacet(stream, _ZNSt5ctypeIcE2idE_nid_postfix, hold))
            reinterpret_cast<const GuestLocale::CtypeVtable*>(ctype->vtable)->widenRange(ctype, text, text + count, result.data());
        return result;
    }

    static GuestLocale::OutputIterator Put(GuestLocale::OutputIterator out, const char* text, std::size_t count) {
        return LibcPutCharacters_nid_no_patch(out, text, count);
    }

    static GuestLocale::OutputIterator Repeat(GuestLocale::OutputIterator out, char element, std::size_t count) {
        return LibcRepeatCharacter_nid_no_patch(out, element, count);
    }

    static MpunctFacet<char>* NewPunct(const GuestLocale::LocinfoStorage* locinfo, bool international) {
        auto* facet = static_cast<MpunctFacet<char>*>(_Znwm_nid_postfix(sizeof(MpunctFacet<char>)));
        if (facet == nullptr) throw std::bad_alloc();
        try {
            if (international) _ZNSt10moneypunctIcLb1EEC2ERKSt8_Locinfomb_nid_postfix(facet, locinfo, 0, true);
            else _ZNSt10moneypunctIcLb0EEC2ERKSt8_Locinfomb_nid_postfix(facet, locinfo, 0, true);
        } catch (...) {
            _ZdlPv_nid_postfix(facet);
            throw;
        }
        return facet;
    }
};

template<> struct MoneyText<std::uint16_t> {
    static constexpr std::size_t InlineCapacity = sizeof(GuestLocale::String::buffer) / sizeof(std::uint16_t) - 1;

    static std::vector<std::uint16_t> Widen(const GuestLocale::IosBase* stream, const char* text, std::size_t count) {
        std::vector<std::uint16_t> result(count);
        GuestLocale::GlobalLocaleHold hold;
        if (const GuestLocale::Facet* ctype = FindFacet(stream, _ZNSt5ctypeIwE2idE_nid_postfix, hold)) {
            using WideWidenRange = const char* (APS5_VABI*)(const GuestLocale::Facet*, const char*, const char*, std::uint16_t*);
            const auto& vtable = *reinterpret_cast<const GuestLocale::WideCtypeVtable*>(ctype->vtable);
            WideWidenRange widenRange{};
            std::memcpy(&widenRange, &vtable.widenMethods[1], sizeof(widenRange));
            widenRange(ctype, text, text + count, result.data());
            return result;
        }
        for (std::size_t index = 0; index < count; ++index)
            result[index] = static_cast<std::uint16_t>(_Btowc_nid_postfix(static_cast<unsigned char>(text[index])));
        return result;
    }

    static GuestLocale::OutputIterator Put(GuestLocale::OutputIterator out, const std::uint16_t* text, std::size_t count) {
        return LibcPutWideElements_nid_no_patch(out, text, count);
    }

    static GuestLocale::OutputIterator Repeat(GuestLocale::OutputIterator out, std::uint16_t element, std::size_t count) {
        return LibcRepeatWideElement_nid_no_patch(out, element, count);
    }

    static MpunctFacet<std::uint16_t>* NewPunct(const GuestLocale::LocinfoStorage* locinfo, bool international) {
        auto* facet = static_cast<MpunctFacet<std::uint16_t>*>(_Znwm_nid_postfix(sizeof(MpunctFacet<std::uint16_t>)));
        if (facet == nullptr) throw std::bad_alloc();
        try {
            if (international) _ZNSt10moneypunctIwLb1EEC2ERKSt8_Locinfomb_nid_postfix(facet, locinfo, 0, true);
            else _ZNSt10moneypunctIwLb0EEC1ERKSt8_Locinfomb_nid_postfix(facet, locinfo, 0, true);
        } catch (...) {
            _ZdlPv_nid_postfix(facet);
            throw;
        }
        return facet;
    }
};

template<typename Text> std::vector<Text> GuestStringValue(const GuestLocale::String* value, const char* caller) {
    if (value == nullptr) throw std::invalid_argument(caller);
    const std::size_t size = value->size;
    const Text* data = value->capacity > MoneyText<Text>::InlineCapacity ? reinterpret_cast<const Text*>(value->pointer)
                                                                         : reinterpret_cast<const Text*>(value->buffer);
    if (size != 0 && data == nullptr) throw std::invalid_argument(caller);
    return std::vector<Text>(data, data + size);
}

template<typename Text> std::vector<Text> TerminatedValue(const Text* text) {
    std::vector<Text> result;
    if (text == nullptr) return result;
    for (; *text != Text{}; ++text) result.push_back(*text);
    return result;
}

template<typename Text> class StreamMoneypunct {
public:
    StreamMoneypunct(const GuestLocale::IosBase* stream, bool international) {
        const GuestLocale::Implementation* locale = *stream->locale;
        const char* name = locale->name != nullptr ? locale->name : "";
        GuestLocale::LocinfoStorage locinfo{};
        _ZNSt8_LocinfoC1EPKc_nid_postfix(&locinfo, name);
        try {
            facet_ = MoneyText<Text>::NewPunct(&locinfo, international);
        } catch (...) {
            _ZNSt8_LocinfoD1Ev_nid_postfix(&locinfo);
            throw;
        }
        _ZNSt8_LocinfoD1Ev_nid_postfix(&locinfo);
    }

    ~StreamMoneypunct() { facet_->base.vtable->deleteObject(&facet_->base); }

    StreamMoneypunct(const StreamMoneypunct&) = delete;
    StreamMoneypunct& operator=(const StreamMoneypunct&) = delete;

    const MpunctFacet<Text>& Facet() const { return *facet_; }

private:
    MpunctFacet<Text>* facet_ = nullptr;
};

template<typename Text>
GuestLocale::OutputIterator PutMoneyField(GuestLocale::OutputIterator out, const MpunctFacet<Text>& punct, GuestLocale::IosBase* stream, Text fill,
    bool negative, std::vector<Text> value, Text zero) {
    const std::vector<char> grouping = TerminatedValue(punct.grouping);
    const int signedFraction = punct.fractionDigits;
    const auto fraction = static_cast<std::size_t>(static_cast<unsigned int>(signedFraction < 0 ? -signedFraction : signedFraction));

    if (value.size() <= fraction) {
        value.insert(value.begin(), fraction - value.size() + 1, zero);
    } else if (!grouping.empty() && grouping[0] != CHAR_MAX && '\0' < grouping[0]) {
        const Text separator = punct.thousandsSep;
        std::size_t group = 0;
        std::size_t offset = value.size() - fraction;
        while (grouping[group] != CHAR_MAX && '\0' < grouping[group] && static_cast<std::size_t>(grouping[group]) < offset) {
            offset -= static_cast<std::size_t>(grouping[group]);
            value.insert(value.begin() + static_cast<std::ptrdiff_t>(offset), separator);
            if (group + 1 < grouping.size() && '\0' < grouping[group + 1]) ++group;
        }
    }

    const GuestLocale::MoneyPattern pattern = negative ? punct.negativePattern : punct.positivePattern;
    const std::vector<Text> sign = TerminatedValue(negative ? punct.negativeSign : punct.positiveSign);
    std::vector<Text> symbol;
    if ((stream->flags & IosShowBase) != 0) symbol = TerminatedValue(punct.currency);

    bool internalFill = false;
    std::size_t fillCount = 0;
    for (std::size_t field = 0; field < 4; ++field) {
        switch (pattern.field[field]) {
        case PatternSymbol:
            fillCount += symbol.size();
            break;
        case PatternSign:
            fillCount += sign.size();
            break;
        case PatternValue:
            fillCount += value.size() + (0 < fraction ? 1 : 0) + (value.size() <= fraction ? fraction - value.size() + 1 : 0);
            break;
        case PatternSpace:
            ++fillCount;
            [[fallthrough]];
        case PatternNone:
            if (field != 3) internalFill = true;
            break;
        default:
            break;
        }
    }

    if (stream->width <= 0 || static_cast<std::size_t>(stream->width) <= fillCount) fillCount = 0;
    else fillCount = static_cast<std::size_t>(stream->width) - fillCount;

    const std::int32_t adjust = stream->flags & IosAdjustField;
    if (adjust != IosLeft && (adjust != IosInternal || !internalFill)) {
        out = MoneyText<Text>::Repeat(out, fill, fillCount);
        fillCount = 0;
    }

    for (std::size_t field = 0; field < 4; ++field) {
        switch (pattern.field[field]) {
        case PatternSymbol:
            out = MoneyText<Text>::Put(out, symbol.data(), symbol.size());
            break;
        case PatternSign:
            if (!sign.empty()) out = MoneyText<Text>::Put(out, sign.data(), 1);
            break;
        case PatternValue:
            if (fraction == 0) {
                out = MoneyText<Text>::Put(out, value.data(), value.size());
            } else if (value.size() <= fraction) {
                out = MoneyText<Text>::Repeat(out, zero, 1);
                out = MoneyText<Text>::Repeat(out, punct.decimalPoint, 1);
                out = MoneyText<Text>::Repeat(out, zero, fraction - value.size());
                out = MoneyText<Text>::Put(out, value.data(), value.size());
            } else {
                out = MoneyText<Text>::Put(out, value.data(), value.size() - fraction);
                out = MoneyText<Text>::Repeat(out, punct.decimalPoint, 1);
                out = MoneyText<Text>::Put(out, value.data() + (value.size() - fraction), fraction);
            }
            break;
        case PatternSpace:
            out = MoneyText<Text>::Repeat(out, fill, 1);
            [[fallthrough]];
        case PatternNone:
            if (adjust == IosInternal) {
                out = MoneyText<Text>::Repeat(out, fill, fillCount);
                fillCount = 0;
            }
            break;
        default:
            break;
        }
    }

    if (1 < sign.size()) out = MoneyText<Text>::Put(out, sign.data() + 1, sign.size() - 1);
    stream->width = 0;
    return MoneyText<Text>::Repeat(out, fill, fillCount);
}

template<typename Text>
GuestLocale::OutputIterator PutMoneyFieldFromStream(GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, Text fill,
    bool negative, std::vector<Text> value, Text zero, const char* caller) {
    if (stream == nullptr) throw std::invalid_argument(caller);
    const StreamMoneypunct<Text> punct(stream, international);
    return PutMoneyField(out, punct.Facet(), stream, fill, negative, std::move(value), zero);
}

template<typename Text>
GuestLocale::OutputIterator PutMoneyUnits(GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, Text fill, long double units,
    const char* caller) {
    if (stream == nullptr) throw std::invalid_argument(caller);
    bool negative = false;
    if (units < 0) {
        negative = true;
        units = -units;
    }
    std::size_t exponent = 0;
    for (; 1e35 <= units && exponent < 5000; exponent += 10) units /= 1e10;
    char buffer[40];
    const int count = snprintf_nid_postfix(buffer, sizeof(buffer), "%.0Lf", units);
    if (count < 0) return out;
    if (static_cast<std::size_t>(count) >= sizeof(buffer)) throw std::logic_error(caller);
    std::vector<Text> digits = MoneyText<Text>::Widen(stream, buffer, static_cast<std::size_t>(count));
    const Text zero = MoneyText<Text>::Widen(stream, "0", 1)[0];
    digits.insert(digits.end(), exponent, zero);
    return PutMoneyFieldFromStream(out, international, stream, fill, negative, std::move(digits), zero, caller);
}

template<typename Text>
GuestLocale::OutputIterator PutMoneyDigits(GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, Text fill,
    const GuestLocale::String* digits, const char* caller) {
    if (stream == nullptr) throw std::invalid_argument(caller);
    static constexpr char Source[] = "0123456789-";
    const std::vector<Text> atoms = MoneyText<Text>::Widen(stream, Source, sizeof(Source));
    const std::vector<Text> value = GuestStringValue<Text>(digits, caller);
    bool negative = false;
    std::size_t first = 0;
    if (!value.empty() && value[0] == atoms[10]) {
        negative = true;
        ++first;
    }
    std::size_t last = first;
    for (; last < value.size(); ++last) {
        const auto found = std::find(atoms.begin(), atoms.begin() + 11, value[last]);
        if (found - atoms.begin() >= 10) break;
    }
    std::vector<Text> kept = first == last ? std::vector<Text>(1, atoms[0])
                                           : std::vector<Text>(value.begin() + static_cast<std::ptrdiff_t>(first), value.begin() + static_cast<std::ptrdiff_t>(last));
    return PutMoneyFieldFromStream(out, international, stream, fill, negative, std::move(kept), atoms[0], caller);
}

}

extern "C" {

GuestLocale::OutputIterator LibcInternalMoneyPutField_nid_no_patch(GuestLocale::OutputIterator out, const MpunctFacet<char>* punct, GuestLocale::IosBase* stream,
    char fill, bool negative, const char* digits, std::size_t count, char zero) {
    if (punct == nullptr || stream == nullptr || (count != 0 && digits == nullptr)) throw std::invalid_argument("money_put<char>::_Putmfld: null argument");
    return PutMoneyField<char>(out, *punct, stream, fill, negative, std::vector<char>(digits, digits + count), zero);
}

GuestLocale::OutputIterator LibcInternalWideMoneyPutField_nid_no_patch(GuestLocale::OutputIterator out, const MpunctFacet<std::uint16_t>* punct,
    GuestLocale::IosBase* stream, std::uint16_t fill, bool negative, const std::uint16_t* digits, std::size_t count, std::uint16_t zero) {
    if (punct == nullptr || stream == nullptr || (count != 0 && digits == nullptr)) throw std::invalid_argument("money_put<wchar_t>::_Putmfld: null argument");
    return PutMoneyField<std::uint16_t>(out, *punct, stream, fill, negative, std::vector<std::uint16_t>(digits, digits + count), zero);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE6do_putES3_bRSt8ios_basece_nid_postfix(
    const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, char fill, long double units) {
    return PutMoneyUnits<char>(out, international, stream, fill, units, "money_put<char>::do_put: null stream");
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE6do_putES3_bRSt8ios_basecRKSs_nid_postfix(
    const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, char fill, const GuestLocale::String* digits) {
    return PutMoneyDigits<char>(out, international, stream, fill, digits, "money_put<char>::do_put: null argument");
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE8_PutmfldES3_bRSt8ios_basecbSsc_nid_postfix(
    const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, char fill, bool negative,
    const GuestLocale::String* value, char zero) {
    const char* caller = "money_put<char>::_Putmfld: null argument";
    return PutMoneyFieldFromStream<char>(out, international, stream, fill, negative, GuestStringValue<char>(value, caller), zero, caller);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewe_nid_postfix(
    const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, std::uint16_t fill, long double units) {
    return PutMoneyUnits<std::uint16_t>(out, international, stream, fill, units, "money_put<wchar_t>::do_put: null stream");
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewRKSbIwS2_SaIwEE_nid_postfix(
    const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, std::uint16_t fill,
    const GuestLocale::String* digits) {
    return PutMoneyDigits<std::uint16_t>(out, international, stream, fill, digits, "money_put<wchar_t>::do_put: null argument");
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE8_PutmfldES3_bRSt8ios_basewbSbIwS2_SaIwEEw_nid_postfix(
    const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, std::uint16_t fill, bool negative,
    const GuestLocale::String* value, std::uint16_t zero) {
    const char* caller = "money_put<wchar_t>::_Putmfld: null argument";
    return PutMoneyFieldFromStream<std::uint16_t>(out, international, stream, fill, negative, GuestStringValue<std::uint16_t>(value, caller), zero, caller);
}

}
