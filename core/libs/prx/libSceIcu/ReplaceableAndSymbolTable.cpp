// Derived from icu4c/source/common/unistr.cpp and uniset.cpp@049e0d6a420629ac7db77256987d083a563287b5:
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/unistr.cpp
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/uniset.cpp
//
// The upstream files' notices, verbatim (unistr.cpp):
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2016, International Business Machines Corporation and
//   others. All Rights Reserved.
// uniset.cpp:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2016, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/ReplaceableAndSymbolTable.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include <cstdint>
#include <stdexcept>
#include <string>

extern "C" {

void APS5_VABI _ZN6icu_6811ReplaceableD2Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6811ReplaceableD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6811ReplaceableD0Ev_nid_postfix(void* self) {
    if (!self) return;
    _ZN6icu_6811ReplaceableD1Ev_nid_postfix(self);
    uprv_free_nid_postfix(self);
}

std::int8_t APS5_VABI _ZNK6icu_6811Replaceable11hasMetaDataEv_nid_postfix(const void* self) {
    if (!self) throw std::invalid_argument(std::string(__func__) + ": null Replaceable");
    return 1;
}

void* APS5_VABI _ZNK6icu_6811Replaceable5cloneEv_nid_postfix(const void* self) {
    if (!self) throw std::invalid_argument(std::string(__func__) + ": null Replaceable");
    return nullptr;
}

void APS5_VABI _ZN6icu_6811SymbolTableD2Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6811SymbolTableD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6811SymbolTableD0Ev_nid_postfix(void* self) {
    if (!self) return;
    _ZN6icu_6811SymbolTableD1Ev_nid_postfix(self);
    uprv_free_nid_postfix(self);
}

}
