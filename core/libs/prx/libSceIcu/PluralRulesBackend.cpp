// Derived from icu4c/source/i18n/upluralrules.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/i18n/upluralrules.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2010-2012, International Business Machines
//   Corporation and others. All Rights Reserved.

#include "prx/libSceIcu/PluralRulesBackend.hpp"
#include "prx/libSceIcu/HostEnumeration.hpp"
#include "number_decimalquantity.h"
#include "unicode/decimfmt.h"
#include "unicode/fmtable.h"
#include "unicode/locid.h"
#include "unicode/numfmt.h"
#include "unicode/plurrule.h"
#include "unicode/strenum.h"
#include "unicode/unistr.h"
#include "ustrenum.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Icu::PluralRulesBackend {

void* OpenForType(const char* locale, std::int32_t type, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    icu::PluralRules* rules = icu::PluralRules::forLocale(icu::Locale(locale), static_cast<UPluralType>(type), local);
    *status = static_cast<std::int32_t>(local);
    return rules;
}

void Close(void* rules) {
    delete static_cast<icu::PluralRules*>(rules);
}

UEnumeration* GetKeywords(const void* rules, std::int32_t* status) {
    return Icu::OpenHostEnumeration(
        status,
        [rules](UErrorCode* local) -> UEnumeration* {
            icu::StringEnumeration* senum = static_cast<const icu::PluralRules*>(rules)->getKeywords(*local);
            if (U_FAILURE(*local)) return nullptr;
            if (!senum) {
                *local = U_MEMORY_ALLOCATION_ERROR;
                return nullptr;
            }
            return uenum_openFromStringEnumeration(senum, local);
        },
        "uplrules_getKeywords_nid_postfix");
}

std::int32_t SelectWithFormat(const void* rules, double number, const void* format, std::int32_t capacity,
                              std::u16string& keyword, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const auto& pluralRules = *static_cast<const icu::PluralRules*>(rules);
    const auto& numberFormat = *static_cast<const icu::NumberFormat*>(format);
    const icu::Formattable value(number);
    icu::UnicodeString selected;
    if (const auto* decimalFormat = dynamic_cast<const icu::DecimalFormat*>(&numberFormat)) {
        icu::number::impl::DecimalQuantity quantity;
        decimalFormat->formatToDecimalQuantity(value, quantity, local);
        if (U_SUCCESS(local)) selected = pluralRules.select(quantity);
    } else {
        const double plain = value.getDouble(local);
        if (U_SUCCESS(local)) selected = pluralRules.select(plain);
    }
    keyword.assign(selected.getBuffer(), static_cast<std::size_t>(selected.length()));
    std::vector<char16_t> written(static_cast<std::size_t>(selected.length()) + 1);
    const std::int32_t length = selected.extract(capacity > 0 ? written.data() : nullptr, capacity, local);
    *status = static_cast<std::int32_t>(local);
    return length;
}

}
