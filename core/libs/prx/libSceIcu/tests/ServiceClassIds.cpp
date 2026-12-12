#include "prx/libSceIcu/ClassIds.hpp"
#include "prx/libSceIcu/ServiceClassIds.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include "serv.h"
#include "servloc.h"
#include "servnotf.h"
#include "ustrenum.h"
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::abort();
}

using ClassId = void*(APS5_VABI*)();

struct Named {
    const char* name;
    ClassId function;
};

const std::array<Named, 9> ServiceIds{{
    {"EventListener", _ZN6icu_6813EventListener16getStaticClassIDEv_nid_postfix},
    {"ServiceListener", _ZN6icu_6815ServiceListener16getStaticClassIDEv_nid_postfix},
    {"ICUServiceKey", _ZN6icu_6813ICUServiceKey16getStaticClassIDEv_nid_postfix},
    {"LocaleKey", _ZN6icu_689LocaleKey16getStaticClassIDEv_nid_postfix},
    {"SimpleFactory", _ZN6icu_6813SimpleFactory16getStaticClassIDEv_nid_postfix},
    {"LocaleKeyFactory", _ZN6icu_6816LocaleKeyFactory16getStaticClassIDEv_nid_postfix},
    {"SimpleLocaleKeyFactory", _ZN6icu_6822SimpleLocaleKeyFactory16getStaticClassIDEv_nid_postfix},
    {"ICUResourceBundleFactory", _ZN6icu_6824ICUResourceBundleFactory16getStaticClassIDEv_nid_postfix},
    {"UStringEnumeration", _ZN6icu_6818UStringEnumeration16getStaticClassIDEv_nid_postfix},
}};

void HostIdentities() {
    const std::array<UClassID, 9> host{
        icu::EventListener::getStaticClassID(),     icu::ServiceListener::getStaticClassID(),
        icu::ICUServiceKey::getStaticClassID(),     icu::LocaleKey::getStaticClassID(),
        icu::SimpleFactory::getStaticClassID(),     icu::LocaleKeyFactory::getStaticClassID(),
        icu::SimpleLocaleKeyFactory::getStaticClassID(), icu::ICUResourceBundleFactory::getStaticClassID(),
        icu::UStringEnumeration::getStaticClassID(),
    };
    for (std::size_t i = 0; i < host.size(); ++i) {
        Expect(host[i] != nullptr, "the bundled ICU gives every service class an identifier");
        for (std::size_t j = i + 1; j < host.size(); ++j) Expect(host[i] != host[j], "the bundled ICU identifiers differ");
    }
}

void StaticIdentities() {
    std::vector<const void*> seen;
    for (const Named& entry : ServiceIds) {
        void* id = entry.function();
        if (!id) {
            std::fprintf(stderr, "failed: %s::getStaticClassID is null\n", entry.name);
            std::abort();
        }
        for (int i = 0; i < 4; ++i) {
            if (entry.function() != id) {
                std::fprintf(stderr, "failed: %s::getStaticClassID changes\n", entry.name);
                std::abort();
            }
        }
        seen.push_back(id);
    }
    seen.push_back(_ZN6icu_6810Normalizer16getStaticClassIDEv_nid_postfix());
    seen.push_back(_ZN6icu_6822RuleBasedBreakIterator16getStaticClassIDEv_nid_postfix());
    seen.push_back(_ZN6icu_686Locale16getStaticClassIDEv_nid_postfix());
    seen.push_back(_ZN6icu_6813UnicodeString16getStaticClassIDEv_nid_postfix());
    seen.push_back(_ZN6icu_6810UnicodeSet16getStaticClassIDEv_nid_postfix());
    seen.push_back(_ZN6icu_6813ParsePosition16getStaticClassIDEv_nid_postfix());
    for (std::size_t i = 0; i < seen.size(); ++i) {
        for (std::size_t j = i + 1; j < seen.size(); ++j) {
            if (seen[i] == seen[j]) {
                std::fprintf(stderr, "failed: class identifiers %zu and %zu are equal\n", i, j);
                std::abort();
            }
        }
    }
}

}

int main() {
    HostIdentities();
    StaticIdentities();
    std::puts("ICU service class identifier checks passed");
    return 0;
}
