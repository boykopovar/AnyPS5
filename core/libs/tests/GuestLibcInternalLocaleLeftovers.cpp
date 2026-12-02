#include "prx/libSceLibcInternal/include/LocaleLeftovers.hpp"
#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libkernel/File/include/NativeStat.hpp"
#include "SceTypes.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <system_error>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "locale leftovers: %s\n", message);
    std::abort();
}

std::size_t g_frees = 0;

void* APS5_VABI TestHeapAllocate(std::size_t bytes) { return std::malloc(bytes); }
void APS5_VABI TestHeapFree(void* pointer) {
    if (pointer != nullptr) ++g_frees;
    std::free(pointer);
}
void* APS5_VABI TestHeapCalloc(std::size_t count, std::size_t bytes) { return std::calloc(count, bytes); }
void* APS5_VABI TestHeapReallocate(void* pointer, std::size_t bytes) { return std::realloc(pointer, bytes); }
void* APS5_VABI TestHeapAlign(std::size_t, std::size_t bytes) { return std::malloc(bytes); }
void* APS5_VABI TestHeapRealign(void* pointer, std::size_t bytes, std::size_t) { return std::realloc(pointer, bytes); }
int APS5_VABI TestHeapPosixAlign(void** pointer, std::size_t, std::size_t bytes) {
    *pointer = std::malloc(bytes);
    return *pointer == nullptr ? 12 : 0;
}

void RegisterHeap() {
    static std::array<void*, 10> heapApi{};
    heapApi[0] = reinterpret_cast<void*>(&TestHeapAllocate);
    heapApi[1] = reinterpret_cast<void*>(&TestHeapFree);
    heapApi[2] = reinterpret_cast<void*>(&TestHeapCalloc);
    heapApi[3] = reinterpret_cast<void*>(&TestHeapReallocate);
    heapApi[4] = reinterpret_cast<void*>(&TestHeapAlign);
    heapApi[5] = reinterpret_cast<void*>(&TestHeapRealign);
    heapApi[6] = reinterpret_cast<void*>(&TestHeapPosixAlign);
    ApplicationHeapRegister_nid_no_patch(heapApi.data());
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

void TestNumpunctDestructors() {
    GuestLocale::NumpunctFacet facet{};
    sceLibcInternalNumpunctConstructComplete_nid_no_patch(&facet, 0);
    std::size_t before = g_frees;
    sceLibcInternalNumpunctDestroyComplete_nid_no_patch(&facet);
    Require(g_frees == before + 3, "numpunct D1 frees the grouping, false and true names");

    sceLibcInternalNumpunctConstructBase_nid_no_patch(&facet, 0);
    before = g_frees;
    sceLibcInternalNumpunctDestroyBase_nid_no_patch(&facet);
    Require(g_frees == before + 3, "numpunct D2 frees the grouping, false and true names");

    auto* heapFacet = static_cast<GuestLocale::NumpunctFacet*>(_Znwm_nid_postfix(sizeof(GuestLocale::NumpunctFacet)));
    sceLibcInternalNumpunctConstructNamed_nid_no_patch(heapFacet, "C", 0, false);
    before = g_frees;
    sceLibcInternalNumpunctDelete_nid_no_patch(heapFacet);
    Require(g_frees == before + 4, "numpunct D0 frees the names and the facet");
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

    GuestLocale::Implementation* const classic = _ZNSt6locale7classicEv_nid_postfix()->implementation;
    Require(_ZNSt6locale5_InitEv_nid_postfix() == classic, "_Init rebuilds the C locale after a null global");
    Require(_ZNSt6locale16_GetgloballocaleEv_nid_postfix() == classic, "the rebuilt C locale is global");

    _ZNSt6locale16_SetgloballocaleEPv_nid_postfix(nullptr);
    GuestLocale::Implementation transparent{{nullptr, 1, 0}, nullptr, 0, 0, true, "*"};
    GuestLocale::Implementation* transparentPointer = &transparent;
    GuestLocale::IosBase stream{};
    stream.locale = &transparentPointer;
    LibcNumPutInteger_nid_no_patch(GuestLocale::OutputIterator{false, nullptr}, &stream, ' ', "12", 2);
    Require(_ZNSt6locale16_GetgloballocaleEv_nid_postfix() == classic, "a transparent facet lookup rebuilds the C locale after a null global");

    _ZNSt6locale16_SetgloballocaleEPv_nid_postfix(nullptr);
    GuestLocale::Implementation copy{};
    _ZNSt6locale7_LocimpC1ERKS0__nid_postfix(&copy, classic);
    const GuestLocaleFacade next{&copy};
    GuestLocaleFacade previous{};
    _ZNSt6locale6globalERKS__nid_postfix(&previous, &next);
    Require(previous.implementation == classic, "locale::global returns the rebuilt C locale after a null global");
    Require(_ZNSt6locale16_GetgloballocaleEv_nid_postfix() == &copy, "locale::global installs its argument after a null global");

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

    File::FileIdentity firstIdentity{};
    File::FileIdentity secondIdentity{};
    Require(GuestPathIdentity_nid_no_patch(first.c_str(), &firstIdentity) && !firstIdentity.archived, "a host file has a native identity");
    Require(GuestPathIdentity_nid_no_patch(second.c_str(), &secondIdentity) && !(firstIdentity == secondIdentity), "different files have different identities");
    Require(!GuestPathIdentity_nid_no_patch(missing.c_str(), &secondIdentity), "a missing file has no identity");
#ifndef _WIN32
    struct stat host {};
    Require(::stat(first.c_str(), &host) == 0, "host stat");
    Require(firstIdentity.device == static_cast<std::uint64_t>(host.st_dev) && firstIdentity.file == static_cast<std::uint64_t>(host.st_ino),
            "the identity is the full host device and inode");
#endif
}

}

int main() {
    RegisterHeap();
    TestNumpunct();
    TestNumpunctDestructors();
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
