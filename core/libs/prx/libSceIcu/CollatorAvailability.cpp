// © 2016 and later: Unicode, Inc. and others.
// License & terms of use: http://www.unicode.org/copyright.html
/*
 ******************************************************************************
 * Copyright (C) 1996-2014, International Business Machines Corporation and
 * others. All Rights Reserved.
 ******************************************************************************
 */
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/i18n/coll.cpp
/*
*******************************************************************************
*   Copyright (C) 1996-2016, International Business Machines
*   Corporation and others.  All Rights Reserved.
*******************************************************************************
*/
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/i18n/ucol_res.cpp

#include "prx/libSceIcu/include/CollatorAvailability.hpp"
#include "prx/libc/include/General.hpp"
#include "charstr.h"
#include "cmemory.h"
#include "cstring.h"
#include "resource.h"
#include "uenumimp.h"
#include "ulist.h"
#include "unicode/locid.h"
#include "unicode/ures.h"
#include "uresimp.h"
#include <cstdint>
#include <cstring>
#include <memory>

namespace {

constexpr auto& IcuGetByKey = ures_getByKey;

struct AvailableLocales {
    std::unique_ptr<icu::Locale[]> List;
    std::int32_t Count = 0;
};

AvailableLocales LoadAvailableLocales() {
    AvailableLocales available;
    UErrorCode status = U_ZERO_ERROR;
    const icu::LocalUResourceBundlePointer index(ures_openDirect(U_ICUDATA_NAME U_TREE_SEPARATOR_STRING "coll", "res_index", &status));
    icu::StackUResourceBundle installed;
    IcuGetByKey(index.getAlias(), "InstalledLocales", installed.getAlias(), &status);
    if (U_SUCCESS(status)) {
        available.Count = ures_getSize(installed.getAlias());
        available.List.reset(new icu::Locale[available.Count]);
        std::int32_t position = 0;
        ures_resetIterator(installed.getAlias());
        while (ures_hasNext(installed.getAlias())) {
            const char* key = nullptr;
            ures_getNextString(installed.getAlias(), nullptr, &key, &status);
            available.List[position++] = icu::Locale(key);
        }
    }
    return available;
}

const AvailableLocales& Available() {
    static const AvailableLocales available = LoadAvailableLocales();
    return available;
}

const UEnumeration KeywordValueEnumeration = {
    nullptr,
    nullptr,
    ulist_close_keyword_values_iterator,
    ulist_count_keyword_values,
    uenum_unextDefault,
    ulist_next_keyword_value,
    ulist_reset_keyword_values_iterator,
};

struct KeywordsSink : public icu::ResourceSink {
    explicit KeywordsSink(UErrorCode& errorCode) : values(ulist_createEmptyList(&errorCode)) {}

    ~KeywordsSink() override {
        ulist_deleteList(values);
    }

    void put(const char* key, icu::ResourceValue& value, UBool, UErrorCode& errorCode) override {
        if (U_FAILURE(errorCode)) return;
        icu::ResourceTable collations = value.getTable(errorCode);
        for (std::int32_t index = 0; collations.getKeyAndValue(index, key, value); ++index) {
            const UResType type = value.getType();
            if (type == URES_STRING) {
                if (!hasDefault && std::strcmp(key, "default") == 0) {
                    icu::CharString defaultCollation;
                    defaultCollation.appendInvariantChars(value.getUnicodeString(errorCode), errorCode);
                    if (U_SUCCESS(errorCode) && !defaultCollation.isEmpty()) {
                        char* owned = uprv_strdup(defaultCollation.data());
                        if (!owned) {
                            errorCode = U_MEMORY_ALLOCATION_ERROR;
                            return;
                        }
                        ulist_removeString(values, defaultCollation.data());
                        ulist_addItemBeginList(values, owned, true, &errorCode);
                        hasDefault = true;
                    }
                }
            } else if (type == URES_TABLE && std::strncmp(key, "private-", 8) != 0) {
                if (!ulist_containsString(values, key, static_cast<std::int32_t>(std::strlen(key))))
                    ulist_addItemEndList(values, key, false, &errorCode);
            }
            if (U_FAILURE(errorCode)) return;
        }
    }

    UList* values;
    bool hasDefault = false;
};

}

UEnumeration* Icu::CollationKeywordValues(std::int32_t* status) {
    return ures_getKeywordValues(U_ICUDATA_NAME U_TREE_SEPARATOR_STRING "coll", "collations", reinterpret_cast<UErrorCode*>(status));
}

UEnumeration* Icu::CollationKeywordValuesForLocale(const char* locale, std::int32_t* status) {
    auto& errorCode = *reinterpret_cast<UErrorCode*>(status);
    const icu::LocalUResourceBundlePointer bundle(ures_open(U_ICUDATA_NAME U_TREE_SEPARATOR_STRING "coll", locale, &errorCode));
    KeywordsSink sink(errorCode);
    ures_getAllItemsWithFallback(bundle.getAlias(), "collations", sink, errorCode);
    if (U_FAILURE(errorCode)) return nullptr;
    auto* enumeration = static_cast<UEnumeration*>(uprv_malloc(sizeof(UEnumeration)));
    if (!enumeration) {
        errorCode = U_MEMORY_ALLOCATION_ERROR;
        return nullptr;
    }
    *enumeration = KeywordValueEnumeration;
    ulist_resetList(sink.values);
    enumeration->context = sink.values;
    sink.values = nullptr;
    return enumeration;
}

extern "C" {

std::int32_t APS5_VABI ucol_countAvailable_nid_postfix() {
    return Available().Count;
}

const char* APS5_VABI ucol_getAvailable_nid_postfix(std::int32_t localeIndex) {
    const auto& available = Available();
    if (!available.List || localeIndex >= available.Count) return nullptr;
    if (localeIndex < 0) NotImplemented_nid_no_patch(__func__);
    return available.List[localeIndex].getName();
}

}
