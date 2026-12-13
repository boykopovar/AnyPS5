// Derived from icu4c/source/common/servnotf.cpp and serv.cpp@049e0d6a420629ac7db77256987d083a563287b5:
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/servnotf.cpp
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987b5/icu4c/source/common/serv.cpp
//
// The upstream files' notices, verbatim (servnotf.cpp):
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2001-2012, International Business Machines Corporation and
//   others. All Rights Reserved.
// serv.cpp:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2001-2014, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/ServiceListeners.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "serv.h"
#include "servnotf.h"

extern "C" {

void APS5_VABI _ZN6icu_6813EventListenerD2Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6813EventListenerD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6813EventListenerD0Ev_nid_postfix(void* self) {
    if (!self) return;
    _ZN6icu_6813EventListenerD1Ev_nid_postfix(self);
    uprv_free_nid_postfix(self);
}

const void* APS5_VABI _ZN6icu_6813EventListener16getStaticClassIDEv_nid_postfix() {
    return icu::EventListener::getStaticClassID();
}

const void* APS5_VABI _ZNK6icu_6813EventListener17getDynamicClassIDEv_nid_postfix(const void*) {
    return icu::EventListener::getStaticClassID();
}

void APS5_VABI _ZN6icu_6815ServiceListenerD2Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6815ServiceListenerD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6815ServiceListenerD0Ev_nid_postfix(void* self) {
    if (!self) return;
    _ZN6icu_6815ServiceListenerD1Ev_nid_postfix(self);
    uprv_free_nid_postfix(self);
}

const void* APS5_VABI _ZN6icu_6815ServiceListener16getStaticClassIDEv_nid_postfix() {
    return icu::ServiceListener::getStaticClassID();
}

const void* APS5_VABI _ZNK6icu_6815ServiceListener17getDynamicClassIDEv_nid_postfix(const void*) {
    return icu::ServiceListener::getStaticClassID();
}

}
