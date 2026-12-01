#include "prx/libSceLibcInternal/include/LocaleLeftovers.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "SceTypes.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <system_error>

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "locale leftovers: %s\n", message);
    std::abort();
}

void RequireSame(const GuestLocale::NumpunctFacet& actual, const GuestLocale::NumpunctFacet& expected, const char* message) {
    Require(actual.base.vtable == expected.base.vtable && actual.base.references == expected.base.references &&
                actual.base.reserved == expected.base.reserved && actual.decimalPoint == expected.decimalPoint &&
                actual.thousandsSep == expected.thousandsSep && std::strcmp(actual.grouping, expected.grouping) == 0 &&
                std::strcmp(actual.falsename, expected.falsename) == 0 && std::strcmp(actual.truename, expected.truename) == 0,
            message);
}

void TestNumpunct() {
    GuestLocale::NumpunctFacet actual{};
    GuestLocale::NumpunctFacet expected{};
    sceLibcInternalNumpunctConstructComplete_nid_no_patch(&actual, 3);
    _ZNSt8numpunctIcEC1Em_nid_postfix(&expected, 3);
    RequireSame(actual, expected, "numpunct(size_t) complete constructor");
    NumpunctDestroy_nid_no_patch(&actual);
    NumpunctDestroy_nid_no_patch(&expected);

    sceLibcInternalNumpunctConstructBase_nid_no_patch(&actual, 0);
    _ZNSt8numpunctIcEC2Em_nid_postfix(&expected, 0);
    RequireSame(actual, expected, "numpunct(size_t) base constructor");
    NumpunctDestroy_nid_no_patch(&actual);
    NumpunctDestroy_nid_no_patch(&expected);

    sceLibcInternalNumpunctConstructNamed_nid_no_patch(&actual, "C", 1, true);
    _ZNSt8numpunctIcEC2EPKcmb_nid_postfix(&expected, "C", 1, true);
    RequireSame(actual, expected, "numpunct(const char*, size_t, bool)");
    NumpunctDestroy_nid_no_patch(&actual);
    NumpunctDestroy_nid_no_patch(&expected);

    GuestLocale::LocinfoStorage locinfo{};
    _ZNSt8_LocinfoC1EPKc_nid_postfix(&locinfo, "C");
    sceLibcInternalNumpunctConstructFromLocinfo_nid_no_patch(&actual, &locinfo, 2, false);
    _ZNSt8numpunctIcEC1ERKSt8_Locinfomb_nid_postfix(&expected, &locinfo, 2, false);
    RequireSame(actual, expected, "numpunct(const _Locinfo&, size_t, bool)");
    NumpunctTidy_nid_no_patch(&actual);
    sceLibcInternalNumpunctInit_nid_no_patch(&actual, &locinfo, true);
    NumpunctTidy_nid_no_patch(&expected);
    _ZNSt8numpunctIcE5_InitERKSt8_Locinfob_nid_postfix(&expected, &locinfo, true);
    RequireSame(actual, expected, "numpunct::_Init");
    NumpunctDestroy_nid_no_patch(&actual);
    NumpunctDestroy_nid_no_patch(&expected);
    _ZNSt8_LocinfoD1Ev_nid_postfix(&locinfo);
}

void TestWideNumPut() {
    GuestLocale::LocinfoStorage locinfo{};
    GuestLocale::Facet expected{};
    _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_postfix(&expected, &locinfo, 0);
    for (const auto constructor : {_ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC1Em_nid_postfix,
                                   _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix}) {
        GuestLocale::Facet facet{};
        constructor(&facet, 0x100000002ull);
        Require(facet.vtable == expected.vtable && facet.references == 2 && facet.reserved == 1, "num_put<wchar_t>(size_t)");
    }
}

void TestSetGlobalLocale() {
    GuestLocale::Implementation* const original = _ZNSt6locale16_GetgloballocaleEv_nid_postfix();
    GuestLocale::Implementation replacement{};
    _ZNSt6locale16_SetgloballocaleEPv_nid_postfix(&replacement);
    Require(_ZNSt6locale16_GetgloballocaleEv_nid_postfix() == &replacement, "_Setgloballocale stores the pointer");
    _ZNSt6locale16_SetgloballocaleEPv_nid_postfix(nullptr);
    Require(_ZNSt6locale16_GetgloballocaleEv_nid_postfix() == nullptr, "_Setgloballocale stores null as given");
    _ZNSt6locale16_SetgloballocaleEPv_nid_postfix(original);
    Require(_ZNSt6locale16_GetgloballocaleEv_nid_postfix() == original, "_Setgloballocale restores the original");
}

void TestEquivalent(const std::string& root) {
    const std::string first = root + "/first";
    const std::string second = root + "/second";
    const std::string link = root + "/link";
    const std::string missing = root + "/missing";
    std::ofstream(first) << "a";
    std::ofstream(second) << "b";
    std::error_code error;
    std::filesystem::create_hard_link(first, link, error);
    Require(_ZNSt10filesystem11_EquivalentEPKcS1__nid_postfix(first.c_str(), first.c_str()) == 1, "same path");
    Require(_ZNSt10filesystem11_EquivalentEPKcS1__nid_postfix(first.c_str(), (root + "/./first").c_str()) == 1, "same file by another path");
    if (!error) Require(_ZNSt10filesystem11_EquivalentEPKcS1__nid_postfix(first.c_str(), link.c_str()) == 1, "hard link");
    Require(_ZNSt10filesystem11_EquivalentEPKcS1__nid_postfix(first.c_str(), second.c_str()) == 0, "different files");
    Require(_ZNSt10filesystem11_EquivalentEPKcS1__nid_postfix(first.c_str(), missing.c_str()) == 0, "second missing");
    Require(_ZNSt10filesystem11_EquivalentEPKcS1__nid_postfix(missing.c_str(), first.c_str()) == 0, "first missing");
    Require(_ZNSt10filesystem11_EquivalentEPKcS1__nid_postfix(missing.c_str(), (root + "/other").c_str()) == -1, "both missing");
}

}

int main() {
    std::array<void*, 10> heapApi{};
    ApplicationHeapRegister_nid_no_patch(heapApi.data());
    TestNumpunct();
    TestWideNumPut();
    TestSetGlobalLocale();
    const std::string root = "anyps5-locale-leftovers-" + std::to_string(std::random_device{}());
    std::filesystem::create_directory(root);
    TestEquivalent(root);
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);
    std::puts("locale leftovers tests passed");
    return 0;
}
