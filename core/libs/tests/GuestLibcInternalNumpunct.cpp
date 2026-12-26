#include "SceTypes.hpp"
#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

extern "C" std::uintptr_t _ZTVSt8numpunctIcE_nid_postfix[11];

namespace {

long g_liveAllocations = 0;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libc internal numpunct: %s\n", message);
    std::abort();
}

template<class Exception, class Fn>
void RequireThrows(Fn fn, const char* message) {
    bool thrown = false;
    try {
        fn();
    } catch (const Exception&) {
        thrown = true;
    }
    Require(thrown, message);
}

template<class Fn>
void RequireGuestFault(Fn fn, const char* name, const char* message) {
    bool faulted = false;
    try {
        fn();
    } catch (const std::runtime_error& error) {
        faulted = std::strncmp(error.what(), name, std::strlen(name)) == 0 && std::strstr(error.what(), "faults on") != nullptr;
    }
    Require(faulted, message);
}

std::string Text(const GuestLocale::String& string) {
    return {string.capacity > 15 ? string.pointer : string.buffer, string.size};
}

std::string Call(GuestLocale::String* (APS5_VABI* method)(GuestLocale::String*, const GuestLocale::NumpunctFacet*), const GuestLocale::NumpunctFacet* facet) {
    GuestLocale::String result{};
    Require(method(&result, facet) == &result, "the string result is the caller's buffer");
    Require(result.capacity == 15, "a short string stays inline");
    return Text(result);
}

GuestLocale::String* AssignShortString(GuestLocale::String* result, const char* text) {
    *result = {};
    result->size = std::strlen(text);
    result->capacity = 15;
    std::memcpy(result->buffer, text, result->size);
    return result;
}

void* APS5_VABI HeapAllocate(std::size_t bytes) {
    ++g_liveAllocations;
    return std::malloc(bytes);
}
void APS5_VABI HeapFree(void* pointer) {
    if (pointer != nullptr) --g_liveAllocations;
    std::free(pointer);
}
void* APS5_VABI HeapCalloc(std::size_t count, std::size_t bytes) {
    ++g_liveAllocations;
    return std::calloc(count, bytes);
}
void* APS5_VABI HeapReallocate(void* pointer, std::size_t bytes) {
    if (pointer == nullptr) ++g_liveAllocations;
    return std::realloc(pointer, bytes);
}
void* APS5_VABI HeapAlign(std::size_t, std::size_t bytes) {
    ++g_liveAllocations;
    return std::malloc(bytes);
}
void* APS5_VABI HeapRealign(void* pointer, std::size_t bytes, std::size_t) {
    if (pointer == nullptr) ++g_liveAllocations;
    return std::realloc(pointer, bytes);
}
int APS5_VABI HeapPosixAlign(void** pointer, std::size_t, std::size_t bytes) {
    ++g_liveAllocations;
    *pointer = std::malloc(bytes);
    return *pointer == nullptr ? 12 : 0;
}

void APS5_VABI FacetNop(GuestLocale::Facet*) {}
GuestLocale::Facet* APS5_VABI FacetRelease(GuestLocale::Facet*) { return nullptr; }
char APS5_VABI DerivedDecimalPoint(const GuestLocale::NumpunctFacet*) { return ','; }
char APS5_VABI DerivedThousandsSep(const GuestLocale::NumpunctFacet*) { return '.'; }
GuestLocale::String* APS5_VABI DerivedGrouping(GuestLocale::String* result, const GuestLocale::NumpunctFacet*) { return AssignShortString(result, "\3"); }
GuestLocale::String* APS5_VABI DerivedFalsename(GuestLocale::String* result, const GuestLocale::NumpunctFacet*) { return AssignShortString(result, "no"); }
GuestLocale::String* APS5_VABI DerivedTruename(GuestLocale::String* result, const GuestLocale::NumpunctFacet*) { return AssignShortString(result, "yes"); }
const GuestLocale::NumpunctVtable g_derivedVtable{{FacetNop, FacetNop, FacetNop, FacetRelease}, DerivedDecimalPoint, DerivedThousandsSep, DerivedGrouping, DerivedFalsename, DerivedTruename};

const GuestLocale::FacetVtable* NumpunctVtable() {
    return reinterpret_cast<const GuestLocale::FacetVtable*>(&_ZTVSt8numpunctIcE_nid_postfix[2]);
}

struct ScopedNumericConventions {
    SonyLconv* conventions = localeconv_nid_postfix();
    SonyLconv saved = *conventions;
    char decimalPoint[2]{',', '\0'};
    char thousandsSep[2]{'.', '\0'};
    char grouping[3]{'\3', '\2', '\0'};

    ScopedNumericConventions() {
        conventions->decimal_point = decimalPoint;
        conventions->thousands_sep = thousandsSep;
        conventions->grouping = grouping;
    }
    ~ScopedNumericConventions() {
        *conventions = saved;
    }
    ScopedNumericConventions(const ScopedNumericConventions&) = delete;
    ScopedNumericConventions& operator=(const ScopedNumericConventions&) = delete;
};

void CheckConstructorsAndDeletingDestructor() {
    for (const bool isDefault : {false, true}) {
        auto* named = static_cast<GuestLocale::NumpunctFacet*>(_Znwm_nid_postfix(sizeof(GuestLocale::NumpunctFacet)));
        _ZNSt8numpunctIcEC1EPKcmb_nid_postfix(named, "C", 2, isDefault);
        Require(named->base.vtable == NumpunctVtable(), "named constructor installs numpunct<char> vtable");
        Require(named->base.references == 2, "named constructor stores reference count");
        Require(named->decimalPoint == '.', "named constructor sets C decimal point");
        Require(named->thousandsSep == (isDefault ? ',' : '\0'), "named constructor sets thousands separator");
        Require(Call(sceLibcInternalNumpunctFalsename_nid_no_patch, named) == "false", "named constructor initializes falsename");
        Require(Call(sceLibcInternalNumpunctTruename_nid_no_patch, named) == "true", "named constructor initializes truename");
        _ZNSt8numpunctIcED0Ev_nid_postfix(named);
    }

    GuestLocale::LocinfoStorage locinfo{};
    _ZNSt8_LocinfoC1EPKc_nid_postfix(&locinfo, "C");
    for (const bool isDefault : {false, true}) {
        auto* fromLocinfo = static_cast<GuestLocale::NumpunctFacet*>(_Znwm_nid_postfix(sizeof(GuestLocale::NumpunctFacet)));
        _ZNSt8numpunctIcEC2ERKSt8_Locinfomb_nid_postfix(fromLocinfo, &locinfo, 5, isDefault);
        Require(fromLocinfo->base.vtable == NumpunctVtable(), "_Locinfo constructor installs numpunct<char> vtable");
        Require(fromLocinfo->base.references == 5, "_Locinfo constructor stores reference count");
        Require(fromLocinfo->decimalPoint == '.', "_Locinfo constructor sets C decimal point");
        Require(fromLocinfo->thousandsSep == (isDefault ? ',' : '\0'), "_Locinfo constructor sets thousands separator");
        Require(Call(sceLibcInternalNumpunctGrouping_nid_no_patch, fromLocinfo).empty(), "_Locinfo constructor initializes grouping");
        _ZNSt8numpunctIcED0Ev_nid_postfix(fromLocinfo);
    }

    {
        const ScopedNumericConventions customConventions;
        auto* custom = static_cast<GuestLocale::NumpunctFacet*>(_Znwm_nid_postfix(sizeof(GuestLocale::NumpunctFacet)));
        _ZNSt8numpunctIcEC2ERKSt8_Locinfomb_nid_postfix(custom, &locinfo, 3, false);
        Require(sceLibcInternalNumpunctDecimalPoint_nid_no_patch(custom) == ',', "_Locinfo constructor reads non-C decimal point");
        Require(sceLibcInternalNumpunctThousandsSep_nid_no_patch(custom) == '.', "_Locinfo constructor reads non-C thousands separator");
        Require(Call(sceLibcInternalNumpunctGrouping_nid_no_patch, custom) == "\3\2", "_Locinfo constructor copies non-C grouping");
        _ZNSt8numpunctIcED0Ev_nid_postfix(custom);

        auto* defaulted = static_cast<GuestLocale::NumpunctFacet*>(_Znwm_nid_postfix(sizeof(GuestLocale::NumpunctFacet)));
        _ZNSt8numpunctIcEC2ERKSt8_Locinfomb_nid_postfix(defaulted, &locinfo, 4, true);
        Require(sceLibcInternalNumpunctDecimalPoint_nid_no_patch(defaulted) == '.', "default _Locinfo constructor keeps C decimal point");
        Require(sceLibcInternalNumpunctThousandsSep_nid_no_patch(defaulted) == ',', "default _Locinfo constructor keeps C thousands separator");
        Require(Call(sceLibcInternalNumpunctGrouping_nid_no_patch, defaulted).empty(), "default _Locinfo constructor keeps empty grouping");
        _ZNSt8numpunctIcED0Ev_nid_postfix(defaulted);
    }

    GuestLocale::NumpunctFacet invalid{};
    RequireThrows<std::invalid_argument>([&] { _ZNSt8numpunctIcEC1EPKcmb_nid_postfix(&invalid, "fr_FR", 0, false); }, "named constructor rejects unsupported locale");
    RequireThrows<std::invalid_argument>([] { _ZNSt8numpunctIcEC1EPKcmb_nid_postfix(nullptr, "C", 0, false); }, "named constructor rejects null facet");
    RequireThrows<std::invalid_argument>([&] { _ZNSt8numpunctIcEC2ERKSt8_Locinfomb_nid_postfix(nullptr, &locinfo, 0, false); }, "_Locinfo constructor rejects null facet");
    GuestLocale::NumpunctFacet untouched{};
    RequireThrows<std::invalid_argument>([&] { _ZNSt8numpunctIcEC2ERKSt8_Locinfomb_nid_postfix(&untouched, nullptr, 1, false); }, "_Locinfo constructor rejects null _Locinfo");
    Require(untouched.base.vtable == nullptr && untouched.base.references == 0, "failed _Locinfo constructor leaves facet untouched");
    RequireGuestFault([] { _ZNSt8numpunctIcED0Ev_nid_postfix(nullptr); }, "_ZNSt8numpunctIcED0Ev_nid_postfix", "deleting destructor faults on a null facet");
    _ZNSt8_LocinfoD1Ev_nid_postfix(&locinfo);
}

}

int main() {
    std::array<void*, 10> heapApi{};
    heapApi[0] = reinterpret_cast<void*>(&HeapAllocate);
    heapApi[1] = reinterpret_cast<void*>(&HeapFree);
    heapApi[2] = reinterpret_cast<void*>(&HeapCalloc);
    heapApi[3] = reinterpret_cast<void*>(&HeapReallocate);
    heapApi[4] = reinterpret_cast<void*>(&HeapAlign);
    heapApi[5] = reinterpret_cast<void*>(&HeapRealign);
    heapApi[6] = reinterpret_cast<void*>(&HeapPosixAlign);
    ApplicationHeapRegister_nid_no_patch(heapApi.data());

    GuestLocale::Facet* created = nullptr;
    Require(_ZNSt8numpunctIcE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix(&created, nullptr) == 4 && created != nullptr, "_Getcat builds the C-locale facet");
    const auto* classic = reinterpret_cast<const GuestLocale::NumpunctFacet*>(created);

    Require(sceLibcInternalNumpunctDecimalPoint_nid_no_patch(classic) == '.', "decimal_point of the C locale is '.'");
    Require(sceLibcInternalNumpunctThousandsSep_nid_no_patch(classic) == ',', "thousands_sep of the C locale is ','");
    Require(Call(sceLibcInternalNumpunctGrouping_nid_no_patch, classic).empty(), "grouping of the C locale is empty");
    Require(Call(sceLibcInternalNumpunctFalsename_nid_no_patch, classic) == "false", "falsename of the C locale is \"false\"");
    Require(Call(sceLibcInternalNumpunctTruename_nid_no_patch, classic) == "true", "truename of the C locale is \"true\"");
    Require(sceLibcInternalNumpunctDoDecimalPoint_nid_no_patch(classic) == '.', "do_decimal_point of the C locale is '.'");
    Require(sceLibcInternalNumpunctDoThousandsSep_nid_no_patch(classic) == ',', "do_thousands_sep of the C locale is ','");
    Require(Call(sceLibcInternalNumpunctDoGrouping_nid_no_patch, classic).empty(), "do_grouping of the C locale is empty");
    Require(Call(sceLibcInternalNumpunctDoFalsename_nid_no_patch, classic) == "false", "do_falsename of the C locale is \"false\"");
    Require(Call(sceLibcInternalNumpunctDoTruename_nid_no_patch, classic) == "true", "do_truename of the C locale is \"true\"");

    const GuestLocale::NumpunctFacet derived{{&g_derivedVtable.facet, 1, 0}, "\2", ':', ';', "off", "on"};
    Require(sceLibcInternalNumpunctDecimalPoint_nid_no_patch(&derived) == ',', "decimal_point calls the overriding do_decimal_point");
    Require(sceLibcInternalNumpunctThousandsSep_nid_no_patch(&derived) == '.', "thousands_sep calls the overriding do_thousands_sep");
    Require(Call(sceLibcInternalNumpunctGrouping_nid_no_patch, &derived) == "\3", "grouping calls the overriding do_grouping");
    Require(Call(sceLibcInternalNumpunctFalsename_nid_no_patch, &derived) == "no", "falsename calls the overriding do_falsename");
    Require(Call(sceLibcInternalNumpunctTruename_nid_no_patch, &derived) == "yes", "truename calls the overriding do_truename");
    Require(sceLibcInternalNumpunctDoDecimalPoint_nid_no_patch(&derived) == ':', "do_decimal_point reads the facet's decimal point");
    Require(sceLibcInternalNumpunctDoThousandsSep_nid_no_patch(&derived) == ';', "do_thousands_sep reads the facet's separator");
    Require(Call(sceLibcInternalNumpunctDoGrouping_nid_no_patch, &derived) == "\2", "do_grouping copies the facet's grouping");
    Require(Call(sceLibcInternalNumpunctDoFalsename_nid_no_patch, &derived) == "off", "do_falsename copies the facet's false name");
    Require(Call(sceLibcInternalNumpunctDoTruename_nid_no_patch, &derived) == "on", "do_truename copies the facet's true name");

    created->vtable->deleteObject(created);
    CheckConstructorsAndDeletingDestructor();
    Require(g_liveAllocations == 0, "all numpunct heap allocations were released");
    return 0;
}
