// Derived from Microsoft C++ Standard Library (stl/inc/xlocnum)
// https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/xlocnum#L1392-L1456
//
// Copyright (c) Microsoft Corporation.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "prx/libSceLibcInternal/include/NumFacetExtensions.hpp"
#include "prx/libSceLibcInternal/include/ErrExports.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <atomic>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

extern "C" {
extern std::int32_t _ZNSt6locale2id7_Id_cntE_nid_postfix;
extern std::uint64_t _ZNSt5ctypeIcE2idE_nid_postfix;
extern std::uint64_t _ZNSt5ctypeIwE2idE_nid_postfix;
extern std::uint64_t _ZNSt8numpunctIcE2idE_nid_postfix;
}

namespace {

constexpr std::int32_t IosLeft = 0x2;
constexpr std::int32_t IosInternal = 0x8;
constexpr std::int32_t IosAdjustField = 0xe;
constexpr std::int32_t IosHexFloat = 0x1800;

const GuestLocale::Facet* FindFacet(const GuestLocale::IosBase* stream, std::uint64_t& id, GuestLocale::GlobalLocaleHold& hold) {
    std::atomic_ref<std::uint64_t> slot(id);
    if (slot.load() == 0) {
        _Locksyslock_nid_no_patch();
        if (slot.load() == 0) slot.store(static_cast<std::uint64_t>(++_ZNSt6locale2id7_Id_cntE_nid_postfix));
        _Unlocksyslock_nid_no_patch();
    }
    const std::uint64_t index = slot.load();
    const GuestLocale::Implementation* locale = *stream->locale;
    const GuestLocale::Facet* facet = index < locale->facetCount ? locale->facets[index] : nullptr;
    if (facet != nullptr || !locale->transparent) return facet;
    return hold.Find(index);
}

class GuestStringRelease {
public:
    explicit GuestStringRelease(const GuestLocale::String& value) : value(value) {}
    GuestStringRelease(const GuestStringRelease&) = delete;
    GuestStringRelease& operator=(const GuestStringRelease&) = delete;

    ~GuestStringRelease() noexcept(false) {
        if (value.capacity > GuestLocale::StringInlineCapacity) GuestStringStorage::Deallocate(value.pointer, value.capacity + 1);
    }

private:
    const GuestLocale::String& value;
};

template<typename TPunct>
std::string TakePunctString(GuestLocale::String* (APS5_VABI *method)(GuestLocale::String*, const TPunct*), const GuestLocale::Facet* facet) {
    GuestLocale::String value{};
    method(&value, reinterpret_cast<const TPunct*>(facet));
    const GuestStringRelease release(value);
    if (value.size > std::string().max_size()) throw std::length_error("numpunct grouping length exceeds host string limit");
    return std::string(value.capacity > GuestLocale::StringInlineCapacity ? value.pointer : value.buffer, value.size);
}

template<typename TChar>
struct Punctuation {
    std::string grouping;
    TChar decimalPoint;
    TChar thousandsSep;
};

template<typename TChar>
struct Facets;

template<>
struct Facets<char> {
    static Punctuation<char> Punct(const GuestLocale::IosBase* stream) {
        GuestLocale::GlobalLocaleHold hold;
        const GuestLocale::Facet* punct = FindFacet(stream, _ZNSt8numpunctIcE2idE_nid_postfix, hold);
        if (punct == nullptr) return {"", '.', ','};
        const auto& vtable = *reinterpret_cast<const GuestLocale::NumpunctVtable*>(punct->vtable);
        const auto* facet = reinterpret_cast<const GuestLocale::NumpunctFacet*>(punct);
        std::string grouping = TakePunctString(vtable.grouping, punct);
        const char thousandsSep = vtable.thousandsSep(facet);
        return {std::move(grouping), vtable.decimalPoint(facet), thousandsSep};
    }

    static std::basic_string<char> Widen(const GuestLocale::IosBase* stream, const char* text, std::size_t count) {
        std::basic_string<char> result(text, count);
        GuestLocale::GlobalLocaleHold hold;
        if (const GuestLocale::Facet* ctype = FindFacet(stream, _ZNSt5ctypeIcE2idE_nid_postfix, hold)) {
            reinterpret_cast<const GuestLocale::CtypeVtable*>(ctype->vtable)->widenRange(ctype, text, text + count, result.data());
        }
        return result;
    }

    static GuestLocale::OutputIterator Put(GuestLocale::OutputIterator out, const char* text, std::size_t count) {
        return LibcPutCharacters_nid_no_patch(out, text, count);
    }

    static GuestLocale::OutputIterator Repeat(GuestLocale::OutputIterator out, char fill, std::size_t count) {
        return LibcRepeatCharacter_nid_no_patch(out, fill, count);
    }
};

template<>
struct Facets<std::uint16_t> {
    static Punctuation<std::uint16_t> Punct(const GuestLocale::IosBase* stream) {
        GuestLocale::GlobalLocaleHold hold;
        const GuestLocale::Facet* punct = FindFacet(stream, _ZNSt8numpunctIwE2idE_nid_postfix, hold);
        if (punct == nullptr) return {"", u'.', u','};
        const auto& vtable = *reinterpret_cast<const GuestLocale::WideNumpunctVtable*>(punct->vtable);
        const auto* facet = reinterpret_cast<const GuestLocale::WideNumpunctFacet*>(punct);
        std::string grouping = TakePunctString(vtable.grouping, punct);
        const std::uint16_t thousandsSep = vtable.thousandsSep(facet);
        return {std::move(grouping), vtable.decimalPoint(facet), thousandsSep};
    }

    static std::basic_string<std::uint16_t> Widen(const GuestLocale::IosBase* stream, const char* text, std::size_t count) {
        std::basic_string<std::uint16_t> result(count, 0);
        GuestLocale::GlobalLocaleHold hold;
        if (const GuestLocale::Facet* ctype = FindFacet(stream, _ZNSt5ctypeIwE2idE_nid_postfix, hold)) {
            using WideWidenRange = const char* (APS5_VABI*)(const GuestLocale::Facet*, const char*, const char*, std::uint16_t*);
            const auto& vtable = *reinterpret_cast<const GuestLocale::WideCtypeVtable*>(ctype->vtable);
            WideWidenRange widenRange{};
            std::memcpy(&widenRange, &vtable.widenMethods[1], sizeof(widenRange));
            widenRange(ctype, text, text + count, result.data());
            return result;
        }
        for (std::size_t index = 0; index < count; ++index) result[index] = static_cast<std::uint16_t>(_Btowc_nid_postfix(static_cast<unsigned char>(text[index])));
        return result;
    }

    static GuestLocale::OutputIterator Put(GuestLocale::OutputIterator out, const std::uint16_t* text, std::size_t count) {
        return LibcPutWideElements_nid_no_patch(out, text, count);
    }

    static GuestLocale::OutputIterator Repeat(GuestLocale::OutputIterator out, std::uint16_t fill, std::size_t count) {
        return LibcRepeatWideElement_nid_no_patch(out, fill, count);
    }
};

template<typename TChar>
GuestLocale::OutputIterator PutScaledFloating(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, TChar fill, const char* digits, std::size_t beforePoint, std::size_t afterPoint, std::size_t trailing, std::size_t count) {
    if (stream == nullptr || stream->locale == nullptr || *stream->locale == nullptr) throw std::invalid_argument("num_put::_Fput: a stream without a locale");
    if (count == SIZE_MAX) throw std::invalid_argument("num_put::_Fput: the digit count leaves no room for a terminator");
    if (!GuestReadable_nid_no_patch(digits, count)) throw std::invalid_argument("num_put::_Fput: an unreadable digit buffer");
    std::string raw(count, '\0');
    if (count != 0 && !GuestCopyIn_nid_no_patch(raw.data(), digits, count)) throw std::invalid_argument("num_put::_Fput: an unreadable digit buffer");
    std::string terminated;
    if (CopyGuestString_nid_no_patch(digits, count + 1, terminated) != 0) throw std::invalid_argument("num_put::_Fput: a digit buffer without a terminator within count + 1 bytes");

    std::size_t prefix = count > 0 && (raw[0] == '+' || raw[0] == '-') ? 1 : 0;
    const bool hex = (stream->flags & IosHexFloat) == IosHexFloat;
    if (hex && prefix + 2 <= count && raw[prefix] == '0' && (raw[prefix + 1] == 'x' || raw[prefix + 1] == 'X')) prefix += 2;
    const std::size_t exponentOffset = std::strcspn(terminated.c_str(), hex ? "pP" : "eE");
    const char point[2] = {localeconv_nid_no_patch()->decimal_point[0], '\0'};
    const std::size_t pointOffset = std::strcspn(terminated.c_str(), point);

    std::basic_string<TChar> text = Facets<TChar>::Widen(stream, raw.data(), count);
    const TChar zero = Facets<TChar>::Widen(stream, "0", 1)[0];
    const Punctuation<TChar> punct = Facets<TChar>::Punct(stream);

    std::size_t offset = beforePoint;
    if (pointOffset == count) {
        offset += exponentOffset;
        text.insert(exponentOffset, beforePoint, zero);
    } else {
        offset += pointOffset;
        text.insert(exponentOffset, trailing, zero);
        text.insert(pointOffset + 1, afterPoint, zero);
        text[pointOffset] = punct.decimalPoint;
        text.insert(pointOffset, beforePoint, zero);
    }

    const char* group = punct.grouping.c_str();
    while (static_cast<signed char>(*group) != SCHAR_MAX && static_cast<signed char>(*group) > 0 && static_cast<std::size_t>(*group) < offset - prefix) {
        offset -= static_cast<std::size_t>(*group);
        text.insert(offset, 1, punct.thousandsSep);
        if (static_cast<signed char>(group[1]) > 0) ++group;
    }

    const std::size_t size = text.size();
    const std::int32_t width = stream->width;
    std::size_t fillCount = width <= 0 || static_cast<std::size_t>(width) <= size ? 0 : static_cast<std::size_t>(width) - size;
    const std::int32_t adjust = stream->flags & IosAdjustField;
    if (adjust != IosLeft && adjust != IosInternal) {
        out = Facets<TChar>::Repeat(out, fill, fillCount);
        fillCount = 0;
        out = Facets<TChar>::Put(out, text.data(), prefix);
    } else if (adjust == IosInternal) {
        out = Facets<TChar>::Put(out, text.data(), prefix);
        out = Facets<TChar>::Repeat(out, fill, fillCount);
        fillCount = 0;
    } else {
        out = Facets<TChar>::Put(out, text.data(), prefix);
    }
    out = Facets<TChar>::Put(out, text.data() + prefix, size - prefix);
    stream->width = 0;
    return Facets<TChar>::Repeat(out, fill, fillCount);
}

}

extern "C" {

GuestLocale::OutputIterator APS5_VABI _ZNKSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE5_FputES3_RSt8ios_basecPKcmmmm_nid_postfix(const GuestLocale::Facet*, GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, char fill, const char* digits, std::size_t beforePoint, std::size_t afterPoint, std::size_t trailing, std::size_t count) {
    return PutScaledFloating<char>(out, stream, fill, digits, beforePoint, afterPoint, trailing, count);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE5_FputES3_RSt8ios_basewPKcmmmm_nid_postfix(const GuestLocale::Facet*, GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, std::uint16_t fill, const char* digits, std::size_t beforePoint, std::size_t afterPoint, std::size_t trailing, std::size_t count) {
    return PutScaledFloating<std::uint16_t>(out, stream, fill, digits, beforePoint, afterPoint, trailing, count);
}

}
