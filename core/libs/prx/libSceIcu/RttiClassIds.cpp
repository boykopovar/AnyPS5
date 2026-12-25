#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"

#include "unicode/locid.h"
#include "unicode/parsepos.h"
#include "unicode/unifilt.h"
#include "unicode/unifunct.h"
#include "unicode/uniset.h"
#include "unicode/unistr.h"

extern "C" {

const void* APS5_VABI _ZN6icu_6810UnicodeSet16getStaticClassIDEv_nid_postfix() {
    return icu::UnicodeSet::getStaticClassID();
}

const void* APS5_VABI _ZN6icu_6813ParsePosition16getStaticClassIDEv_nid_postfix() {
    return icu::ParsePosition::getStaticClassID();
}

const void* APS5_VABI _ZN6icu_6813UnicodeFilter16getStaticClassIDEv_nid_postfix() {
    return icu::UnicodeFilter::getStaticClassID();
}

const void* APS5_VABI _ZN6icu_6813UnicodeString16getStaticClassIDEv_nid_postfix() {
    return icu::UnicodeString::getStaticClassID();
}

const void* APS5_VABI _ZN6icu_6814UnicodeFunctor16getStaticClassIDEv_nid_postfix() {
    return icu::UnicodeFunctor::getStaticClassID();
}

const void* APS5_VABI _ZN6icu_686Locale16getStaticClassIDEv_nid_postfix() {
    return icu::Locale::getStaticClassID();
}

const void* APS5_VABI _ZNK6icu_6810UnicodeSet17getDynamicClassIDEv_nid_postfix() {
    return icu::UnicodeSet::getStaticClassID();
}

const void* APS5_VABI _ZNK6icu_6813ParsePosition17getDynamicClassIDEv_nid_postfix() {
    return icu::ParsePosition::getStaticClassID();
}

const void* APS5_VABI _ZNK6icu_6813UnicodeString17getDynamicClassIDEv_nid_postfix() {
    return icu::UnicodeString::getStaticClassID();
}

const void* APS5_VABI _ZNK6icu_686Locale17getDynamicClassIDEv_nid_postfix() {
    return icu::Locale::getStaticClassID();
}

}