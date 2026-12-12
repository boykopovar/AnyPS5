#include "prx/libSceIcu/ServiceClassIds.hpp"

namespace {

char eventListenerClassId;
char serviceListenerClassId;
char serviceKeyClassId;
char localeKeyClassId;
char simpleFactoryClassId;
char localeKeyFactoryClassId;
char simpleLocaleKeyFactoryClassId;
char resourceBundleFactoryClassId;
char stringEnumerationClassId;

}

extern "C" {

void* APS5_VABI _ZN6icu_6813EventListener16getStaticClassIDEv_nid_postfix() {
    return &eventListenerClassId;
}

void* APS5_VABI _ZN6icu_6815ServiceListener16getStaticClassIDEv_nid_postfix() {
    return &serviceListenerClassId;
}

void* APS5_VABI _ZN6icu_6813ICUServiceKey16getStaticClassIDEv_nid_postfix() {
    return &serviceKeyClassId;
}

void* APS5_VABI _ZN6icu_689LocaleKey16getStaticClassIDEv_nid_postfix() {
    return &localeKeyClassId;
}

void* APS5_VABI _ZN6icu_6813SimpleFactory16getStaticClassIDEv_nid_postfix() {
    return &simpleFactoryClassId;
}

void* APS5_VABI _ZN6icu_6816LocaleKeyFactory16getStaticClassIDEv_nid_postfix() {
    return &localeKeyFactoryClassId;
}

void* APS5_VABI _ZN6icu_6822SimpleLocaleKeyFactory16getStaticClassIDEv_nid_postfix() {
    return &simpleLocaleKeyFactoryClassId;
}

void* APS5_VABI _ZN6icu_6824ICUResourceBundleFactory16getStaticClassIDEv_nid_postfix() {
    return &resourceBundleFactoryClassId;
}

void* APS5_VABI _ZN6icu_6818UStringEnumeration16getStaticClassIDEv_nid_postfix() {
    return &stringEnumerationClassId;
}

}
