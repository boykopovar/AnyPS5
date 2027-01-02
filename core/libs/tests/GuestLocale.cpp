#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <array>
#include <clocale>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <climits>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <thread>
#include <limits>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

extern "C" {
extern GuestLocale::Implementation* _ZSt21_sceLibcClassicLocale_nid_postfix;
extern std::uint64_t _ZNSt8numpunctIcE2idE_nid_postfix;

extern std::uint64_t _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE2idE_nid_postfix;
extern std::uint64_t _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE2idE_nid_postfix;
extern std::uint64_t _ZNSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE2idE_nid_postfix;
extern std::uint64_t _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE2idE_nid_postfix;
extern std::uint64_t _ZNSt8messagesIcE2idE_nid_postfix;
extern std::uint64_t _ZNSt8messagesIwE2idE_nid_postfix;
extern std::uintptr_t _ZTVSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE_nid_postfix[17];
extern std::uintptr_t _ZTVSt7codecvtIwc9_MbstatetE_nid_postfix[13];
extern std::uintptr_t _ZTVSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE_nid_postfix[14];
extern std::uintptr_t _ZTVSt7collateIcE_nid_postfix[9];
extern std::uintptr_t _ZTVSt7collateIwE_nid_postfix[9];
extern std::uintptr_t _ZTVSt8numpunctIwE_nid_postfix[11];
extern std::uintptr_t _ZTVSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE_nid_postfix[13];
extern std::uintptr_t _ZTVSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE_nid_postfix[13];
extern std::uintptr_t _ZTVSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE_nid_postfix[17];
extern std::uintptr_t _ZTVSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE_nid_postfix[14];
extern std::uintptr_t _ZTVSt5ctypeIcE_nid_postfix[14];
extern std::uintptr_t _ZTVSt5ctypeIwE_nid_postfix[18];
extern std::uintptr_t _ZTVSt7codecvtIcc9_MbstatetE_nid_postfix[13];
extern std::uintptr_t _ZTVSt8numpunctIcE_nid_postfix[11];
extern std::uintptr_t _ZTVSt8messagesIcE_nid_postfix[9];

}

static void Require(bool condition) {
    if (!condition) throw std::runtime_error("Guest locale check failed");
}

void* APS5_VABI TestHeapAllocate(std::size_t bytes) { return std::malloc(bytes); }
void APS5_VABI TestHeapFree(void* pointer) { std::free(pointer); }
void* APS5_VABI TestHeapCalloc(std::size_t count, std::size_t bytes) { return std::calloc(count, bytes); }
void* APS5_VABI TestHeapReallocate(void* pointer, std::size_t bytes) { return std::realloc(pointer, bytes); }
void* APS5_VABI TestHeapAlign(std::size_t, std::size_t bytes) { return std::malloc(bytes); }
void* APS5_VABI TestHeapRealign(void* pointer, std::size_t bytes, std::size_t) { return std::realloc(pointer, bytes); }
int APS5_VABI TestHeapPosixAlign(void** pointer, std::size_t, std::size_t bytes) {
    *pointer = std::malloc(bytes);
    return *pointer == nullptr ? 12 : 0;
}

template<typename TAction>
static void RequireException(TAction action) {
    bool caught = false;
    try {
        action();
    } catch (const std::exception&) {
        caught = true;
    }
    Require(caught);
}

template<typename TAction>
static void RequireGuestFault(TAction action) {
    bool caught = false;
    try {
        action();
    } catch (const GuestFaultError&) {
        caught = true;
    }
    Require(caught);
}

class ProtectedPages {
public:
    ProtectedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        base = static_cast<char*>(VirtualAlloc(nullptr, size * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD previous{};
        Require(VirtualProtect(base + size, size, PAGE_NOACCESS, &previous) != 0);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* const mapped = mmap(nullptr, size * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<char*>(mapped);
        Require(mprotect(base + size, size, PROT_NONE) == 0);
#endif
    }
    ~ProtectedPages() {
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, size * 2);
#endif
    }
    ProtectedPages(const ProtectedPages&) = delete;
    ProtectedPages& operator=(const ProtectedPages&) = delete;
    char* Start() const { return base; }
    char* End() const { return base + size; }
    void MakeReadOnly() const {
#ifdef _WIN32
        DWORD previous{};
        Require(VirtualProtect(base, size, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(base, size, PROT_READ) == 0);
#endif
    }

private:
    char* base = nullptr;
    std::size_t size = 0;
};

static void CheckInputFacetObjects() {
    Require(_ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE2idE_nid_postfix == 0 && _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE2idE_nid_postfix == 0);
    _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE2idE_nid_postfix = 7;
    _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE2idE_nid_postfix = 9;
    Require(_ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE2idE_nid_postfix == 7 && _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE2idE_nid_postfix == 9);
    _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE2idE_nid_postfix = 0;
    _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE2idE_nid_postfix = 0;
    for (const auto slot : _ZTVSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE_nid_postfix) Require(slot == 0);
}

static void CheckMessagesFacetIds() {
    Require(sizeof(_ZNSt8messagesIcE2idE_nid_postfix) == 8 && sizeof(_ZNSt8messagesIwE2idE_nid_postfix) == 8);
    Require(_ZNSt8messagesIcE2idE_nid_postfix == 0 && _ZNSt8messagesIwE2idE_nid_postfix == 0);
    _ZNSt8messagesIcE2idE_nid_postfix = 3;
    _ZNSt8messagesIwE2idE_nid_postfix = 5;
    Require(_ZNSt8messagesIcE2idE_nid_postfix == 3 && _ZNSt8messagesIwE2idE_nid_postfix == 5);
    _ZNSt8messagesIcE2idE_nid_postfix = 0;
    _ZNSt8messagesIwE2idE_nid_postfix = 0;
}

static void CheckCodecvtWideVtableObject() {
    for (std::uintptr_t& slot : _ZTVSt7codecvtIwc9_MbstatetE_nid_postfix) {
        Require(slot == 0);
        slot = 0x1111;
        Require(slot == 0x1111);
        slot = 0;
    }
}

static void CheckCollateVtableObject() {
    Require(_ZTVSt7collateIcE_nid_postfix[0] == 0 && _ZTVSt7collateIcE_nid_postfix[1] == 0);
    for (std::size_t index = 2; index < std::size(_ZTVSt7collateIcE_nid_postfix); ++index) Require(_ZTVSt7collateIcE_nid_postfix[index] != 0);
    const auto* vtable = reinterpret_cast<const GuestLocale::CollateVtable*>(&_ZTVSt7collateIcE_nid_postfix[2]);
    GuestLocale::CollateFacet facet{};
    facet.base.references = 0;
    facet.base.vtable = &vtable->facet;
    vtable->facet.destroy(&facet.base);
    vtable->facet.retain(&facet.base);
    Require(facet.base.references == 1);
    Require(vtable->facet.release(&facet.base) == &facet.base && facet.base.references == 0);
    Require(vtable->compare(&facet, "abc", "abc" + 3, "abd", "abd" + 3) < 0);
    Require(vtable->compare(&facet, "abc", "abc" + 3, "abc", "abc" + 3) == 0);
    Require(vtable->compare(&facet, "abd", "abd" + 3, "abc", "abc" + 3) > 0);
    GuestLocale::String result{};
    Require(vtable->transform(&result, &facet, "abc", "abc" + 3) == &result);
    Require(result.size == 3 && result.capacity == 15 && std::memcmp(result.buffer, "abc", 3) == 0);
    Require(_ZNKSt7collateIcE9transformEPKcS2__nid_postfix(&result, &facet, "xyz", "xyz" + 3) == &result);
    Require(result.size == 3 && result.capacity == 15 && std::memcmp(result.buffer, "xyz", 3) == 0);
    Require(vtable->hash(&facet, "abc", "abc" + 3) == -1792535898324117685LL);
}

static void CheckWideCollateVtableObject() {
    const auto& slots = _ZTVSt7collateIwE_nid_postfix;
    Require(sizeof(slots) == 72 && slots[0] == 0 && slots[1] == 0);
    const GuestLocale::Implementation* locale = _ZSt21_sceLibcClassicLocale_nid_postfix;
    GuestLocale::Facet* built = nullptr;
    Require(_ZNSt7collateIwE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix(&built, &locale) == 1 && built != nullptr);
    Require(std::memcmp(&slots[2], built->vtable, sizeof(GuestLocale::CollateVtable)) == 0);
    built->vtable->deleteObject(built);
    const auto* vtable = reinterpret_cast<const GuestLocale::CollateVtable*>(&slots[2]);
    auto* facet = static_cast<GuestLocale::CollateFacet*>(_Znwm_nid_postfix(sizeof(GuestLocale::CollateFacet)));
    *facet = {{&vtable->facet, 0, 0}, nullptr, nullptr};
    vtable->facet.destroy(&facet->base);
    vtable->facet.retain(&facet->base);
    Require(facet->base.references == 1);
    Require(vtable->facet.release(&facet->base) == &facet->base && facet->base.references == 0);
    const char16_t low[] = u"ÿ";
    const char16_t high[] = u"Ā";
    const auto* lowFirst = reinterpret_cast<const char*>(low);
    const auto* highFirst = reinterpret_cast<const char*>(high);
    Require(vtable->compare(facet, lowFirst, lowFirst + 2, highFirst, highFirst + 2) < 0);
    Require(vtable->compare(facet, highFirst, highFirst + 2, lowFirst, lowFirst + 2) > 0);
    Require(vtable->compare(facet, highFirst, highFirst + 2, highFirst, highFirst + 2) == 0);
    const char16_t text[] = u"abc";
    const auto* first = reinterpret_cast<const char*>(text);
    GuestLocale::String result{};
    Require(vtable->transform(&result, facet, first, first + 6) == &result);
    Require(result.size == 3 && result.capacity == 7 && std::memcmp(result.buffer, text, sizeof(text)) == 0);
    Require(vtable->hash(facet, first, first + 6) == -1792535898324117685LL);
    vtable->facet.deleteObject(&facet->base);
}

static bool StringEquals(const GuestLocale::String& value, const char* expected) {
    const std::size_t length = std::strlen(expected);
    return value.size == length && value.capacity == 15 && std::memcmp(value.buffer, expected, length + 1) == 0;
}

static void CheckWideNumpunctVtableObject() {
    const auto& slots = _ZTVSt8numpunctIwE_nid_postfix;
    Require(sizeof(slots) == 88 && slots[0] == 0 && slots[1] == 0);
    const GuestLocale::Implementation* locale = _ZSt21_sceLibcClassicLocale_nid_postfix;
    GuestLocale::Facet* built = nullptr;
    Require(_ZNSt8numpunctIwE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix(&built, &locale) == 4 && built != nullptr);
    Require(std::memcmp(&slots[2], built->vtable, sizeof(GuestLocale::WideNumpunctVtable)) == 0);
    built->vtable->deleteObject(built);
    const auto* vtable = reinterpret_cast<const GuestLocale::WideNumpunctVtable*>(&slots[2]);
    const std::uint16_t falseName[] = {'n', 'o', 0};
    const std::uint16_t trueName[] = {'y', 'e', 's', 0};
    auto* facet = static_cast<GuestLocale::WideNumpunctFacet*>(_Znwm_nid_postfix(sizeof(GuestLocale::WideNumpunctFacet)));
    *facet = {{&vtable->facet, 0, 0}, "\3", 0x066b, 0x066c, falseName, trueName};
    vtable->facet.destroy(&facet->base);
    vtable->facet.retain(&facet->base);
    Require(facet->base.references == 1);
    Require(vtable->facet.release(&facet->base) == &facet->base && facet->base.references == 0);
    Require(vtable->decimalPoint(facet) == 0x066b && vtable->thousandsSep(facet) == 0x066c);
    GuestLocale::String grouping{};
    GuestLocale::String falsename{};
    GuestLocale::String truename{};
    Require(vtable->grouping(&grouping, facet) == &grouping && StringEquals(grouping, "\3"));
    Require(vtable->falsename(&falsename, facet) == &falsename && falsename.size == 2 && falsename.capacity == 7);
    Require(std::memcmp(falsename.buffer, falseName, sizeof(falseName)) == 0);
    Require(vtable->truename(&truename, facet) == &truename && truename.size == 3 && truename.capacity == 7);
    Require(std::memcmp(truename.buffer, trueName, sizeof(trueName)) == 0);
    vtable->facet.deleteObject(&facet->base);
}

static void CheckNumpunctVtableObject() {
    const auto& slots = _ZTVSt8numpunctIcE_nid_postfix;
    Require(sizeof(slots) == 88 && slots[0] == 0 && slots[1] == 0);
    for (std::size_t index = 2; index < std::size(slots); ++index) Require(slots[index] != 0);
    const auto* vtable = reinterpret_cast<const GuestLocale::NumpunctVtable*>(&slots[2]);
    GuestLocale::NumpunctFacet facet{};
    _ZNSt8numpunctIcEC2Em_nid_postfix(&facet, 0);
    Require(facet.base.vtable == &vtable->facet && facet.base.references == 0);
    vtable->facet.retain(&facet.base);
    Require(facet.base.references == 1);
    Require(vtable->facet.release(&facet.base) == &facet.base && facet.base.references == 0);
    Require(vtable->decimalPoint(&facet) == '.' && vtable->thousandsSep(&facet) == ',');
    GuestLocale::String grouping{};
    GuestLocale::String falsename{};
    GuestLocale::String truename{};
    Require(vtable->grouping(&grouping, &facet) == &grouping && StringEquals(grouping, ""));
    Require(vtable->falsename(&falsename, &facet) == &falsename && StringEquals(falsename, "false"));
    Require(vtable->truename(&truename, &facet) == &truename && StringEquals(truename, "true"));
    Require(_ZNKSt8numpunctIcE13decimal_pointEv_nid_postfix(&facet) == '.' && _ZNKSt8numpunctIcE13thousands_sepEv_nid_postfix(&facet) == ',');
    GuestLocale::String publicTruename{};
    Require(_ZNKSt8numpunctIcE8truenameEv_nid_postfix(&publicTruename, &facet) == &publicTruename && StringEquals(publicTruename, "true"));
    vtable->facet.destroy(&facet.base);
    auto* owned = static_cast<GuestLocale::NumpunctFacet*>(_Znwm_nid_postfix(sizeof(GuestLocale::NumpunctFacet)));
    _ZNSt8numpunctIcEC1Em_nid_postfix(owned, 1);
    Require(owned->base.vtable == &vtable->facet && owned->base.references == 1);
    vtable->facet.deleteObject(&owned->base);
    RequireException([&] { vtable->facet.destroy(nullptr); });
    RequireException([&] { vtable->facet.deleteObject(nullptr); });
}

static void CheckMessagesVtableObject() {
    Require(_ZTVSt8messagesIcE_nid_postfix[0] == 0 && _ZTVSt8messagesIcE_nid_postfix[1] == 0);
    for (std::size_t index = 2; index < std::size(_ZTVSt8messagesIcE_nid_postfix); ++index) Require(_ZTVSt8messagesIcE_nid_postfix[index] != 0);
    const auto* vtable = reinterpret_cast<const GuestLocale::MessagesVtable*>(&_ZTVSt8messagesIcE_nid_postfix[2]);
    GuestLocale::Facet facet{&vtable->facet, 0, 0};
    vtable->facet.destroy(&facet);
    vtable->facet.retain(&facet);
    Require(facet.references == 1);
    Require(vtable->facet.release(&facet) == &facet && facet.references == 0);
    const GuestLocale::String name{};
    Require(vtable->open(&facet, &name, nullptr) == -1);
    vtable->close(&facet, -1);
    vtable->close(&facet, 5);
    GuestLocale::String fallback{};
    std::memcpy(fallback.buffer, "fallback\0tail-xy", sizeof(fallback.buffer));
    fallback.size = 8;
    fallback.capacity = 15;
    GuestLocale::String result{};
    Require(vtable->get(&result, &facet, -1, 0, 0, &fallback) == &result);
    Require(result.size == 8 && result.capacity == 15 && std::memcmp(result.buffer, fallback.buffer, sizeof(result.buffer)) == 0);
    const char text[] = "a default message that does not fit the buffer";
    const std::size_t length = sizeof(text) - 1;
    GuestLocale::String longFallback{};
    longFallback.pointer = static_cast<char*>(_Znwm_nid_postfix(64));
    std::memcpy(longFallback.pointer, text, sizeof(text));
    longFallback.size = length;
    longFallback.capacity = 63;
    GuestLocale::String longResult{};
    Require(vtable->get(&longResult, &facet, 1, 2, 3, &longFallback) == &longResult);
    Require(longResult.size == length && longResult.capacity == (length | 15) && longResult.pointer != longFallback.pointer);
    Require(std::memcmp(longResult.pointer, text, sizeof(text)) == 0);
    _ZdlPv_nid_postfix(longResult.pointer);
    _ZdlPv_nid_postfix(longFallback.pointer);
    RequireException([&] { vtable->get(&result, &facet, 0, 0, 0, nullptr); });
    auto* owned = static_cast<GuestLocale::Facet*>(_Znwm_nid_postfix(sizeof(GuestLocale::Facet)));
    *owned = {&vtable->facet, 0, 0};
    vtable->facet.deleteObject(owned);
}

static void CheckCodecvtVtableObject() {
    Require(sizeof(_ZTVSt7codecvtIcc9_MbstatetE_nid_postfix) == kCodecvtCharVtableSlots * sizeof(std::uintptr_t));
    Require(_ZTVSt7codecvtIcc9_MbstatetE_nid_postfix[0] == 0 && _ZTVSt7codecvtIcc9_MbstatetE_nid_postfix[1] == 0);
    const GuestLocale::Implementation* locale = _ZSt21_sceLibcClassicLocale_nid_postfix;
    GuestLocale::Facet* built = nullptr;
    Require(_ZNSt7codecvtIcc9_MbstatetE7_GetcatEPPKNSt6locale5facetEPKS2__nid_postfix(&built, &locale) == 2 && built != nullptr);
    Require(std::memcmp(&_ZTVSt7codecvtIcc9_MbstatetE_nid_postfix[2], built->vtable, sizeof(GuestLocale::CodecvtVtable)) == 0);
    built->vtable->deleteObject(built);
    const auto* vtable = reinterpret_cast<const GuestLocale::CodecvtVtable*>(&_ZTVSt7codecvtIcc9_MbstatetE_nid_postfix[2]);
    auto* facet = static_cast<GuestLocale::Facet*>(_Znwm_nid_postfix(sizeof(GuestLocale::Facet)));
    *facet = {&vtable->facet, 0, 0};
    vtable->facet.destroy(facet);
    vtable->facet.retain(facet);
    Require(facet->references == 1);
    Require(vtable->facet.release(facet) == facet && facet->references == 0);
    Require(vtable->alwaysNoconv(facet) && vtable->maxLength(facet) == 1 && vtable->encoding(facet) == 1);
    const char source[] = "abc";
    const char* nextFrom = nullptr;
    char target[4]{};
    char* nextTo = nullptr;
    Require(vtable->in(facet, nullptr, source, source + 3, &nextFrom, target, target + 4, &nextTo) == 3 && nextFrom == source && nextTo == target);
    nextFrom = nullptr;
    nextTo = nullptr;
    Require(vtable->out(facet, nullptr, source, source + 3, &nextFrom, target, target + 4, &nextTo) == 3 && nextFrom == source && nextTo == target);
    nextTo = nullptr;
    Require(vtable->unshift(facet, nullptr, target, target + 4, &nextTo) == 0 && nextTo == target);
    Require(vtable->length(facet, nullptr, source, source + 3, 2) == 2 && vtable->length(facet, nullptr, source, source + 3, 5) == 3);
    vtable->facet.deleteObject(facet);
}

static void CheckGuestCalls() {
    auto* locale = _ZSt21_sceLibcClassicLocale_nid_postfix;
    Require(locale != nullptr && locale == _ZNSt6locale16_GetgloballocaleEv_nid_postfix());
    Require(_ZNSt6locale5_InitEv_nid_postfix() == locale);
    Require(_ZNSt6locale5_InitEv_nid_postfix() == locale);
    auto* classic = _ZNSt6locale7classicEv_nid_postfix();
    Require(classic != nullptr && classic->implementation == locale);
    Require(_ZNSt6locale7classicEv_nid_postfix() == classic);
    const std::byte* table = nullptr;
    std::memcpy(&table, locale, sizeof(table));
    void (APS5_VABI *retain)(GuestLocale::Facet*) = nullptr;
    GuestLocale::Facet* (APS5_VABI *release)(GuestLocale::Facet*) = nullptr;
    std::memcpy(&retain, table + 0x10, sizeof(retain));
    std::memcpy(&release, table + 0x18, sizeof(release));
    const auto initial = locale->base.references;
    retain(&locale->base);
    Require(locale->base.references == initial + 1);
    Require(release(&locale->base) == nullptr);
    Require(locale->base.references == initial);
    Require(release(&locale->base) == nullptr && locale->base.references == initial);
    RequireException([&] { retain(nullptr); });
    RequireException([&] { locale->base.vtable->deleteObject(&locale->base); });
    Require(locale->base.references == initial);
    std::vector<std::thread> threads;
    for (int thread = 0; thread < 4; ++thread) {
        threads.emplace_back([&] {
            for (int iteration = 0; iteration < 10000; ++iteration) {
                retain(&locale->base);
                release(&locale->base);
            }
        });
    }
    for (auto& thread : threads) thread.join();
    Require(locale->base.references == initial);
    Require(locale->facetCount == 1 && locale->facets[0] == nullptr);
    Require(locale->category == 0x3f);
    Require(std::strcmp(locale->name, "C") == 0 && !locale->transparent);
}

static void CheckLocinfoAlignment() {
    alignas(16) std::array<std::byte, 80> bytes;
    bytes.fill(std::byte{0x5a});
    auto* storage = reinterpret_cast<GuestLocale::LocinfoStorage*>(bytes.data() + 8);
    _ZNSt8_LocinfoC1EPKc_nid_postfix(storage, "C");

    for (std::size_t index = 0; index < bytes.size(); ++index) Require(bytes[index] == (index >= 8 && index < 72 ? std::byte{} : std::byte{0x5a}));
    _ZNSt8_LocinfoD1Ev_nid_postfix(storage);

    RequireException([&] { _ZNSt8_LocinfoC1EPKc_nid_postfix(storage, "unknown-locale"); });
    RequireException([] { _ZNSt8_LocinfoC1EPKc_nid_postfix(nullptr, "C"); });
    RequireException([&] { _ZNSt8_LocinfoC1EPKc_nid_postfix(storage, reinterpret_cast<const char*>(0x10)); });
    RequireException([&] { _ZNSt8_LocinfoC1EPKc_nid_postfix(storage, ""); });
    RequireException([&] { _ZNSt8_LocinfoC1EPKc_nid_postfix(storage, "CX"); });
}

static void CheckCharacterTables() {
    const auto* classification = _Getpctype_nid_postfix();
    const auto* lower = _Getptolower_nid_postfix();
    const auto* upper = _Getptoupper_nid_postfix();
    Require(classification[-1] == 0 && lower[-1] == -1 && upper[-1] == -1);
    Require(classification['A'] == 0x03 && classification['a'] == 0x11);
    Require(classification['G'] == 0x02 && classification['0'] == 0x21);
    Require(classification[' '] == 0x04 && classification['\t'] == 0x4c0);
    Require(classification['\n'] == 0xc0 && classification['!'] == 0x08);
    for (int value = 0; value < 256; ++value) {
        Require(lower[value] == (value >= 'A' && value <= 'Z' ? value + 32 : value));
        Require(upper[value] == (value >= 'a' && value <= 'z' ? value - 32 : value));
        if (value >= 128) Require(classification[value] == 0);
    }
}

static void CheckCharacterConversions() {
    const auto* classification = _Getpctype_nid_postfix();
    for (std::uint16_t value = 0; value < 128; ++value) {
        std::array<char, MB_LEN_MAX + 1> bytes{};
        bytes.fill('!');
        std::mbstate_t encodeState{};
        Require(_Wctombx_nid_postfix(bytes.data(), value, &encodeState) == 1);
        Require(bytes[0] == static_cast<char>(value) && bytes[1] == '!');
        std::array<std::uint16_t, 2> wide{0xffff, 0x1234};
        std::mbstate_t decodeState{};
        Require(_Mbtowcx_nid_postfix(wide.data(), bytes.data(), 2, &decodeState) == (value == 0 ? 0 : 1));
        Require(wide[0] == value && wide[1] == 0x1234);
        const bool alnum = (value >= '0' && value <= '9') || (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z');
        Require(((classification[static_cast<unsigned char>(bytes[0])] & 0x232) != 0) == alnum);
    }
    std::mbstate_t state{};
    char byte{};
    std::uint16_t wide{};
    RequireException([&] { _Mbtowcx_nid_postfix(&wide, "]", 0, &state); });
    RequireException([&] { _Mbtowcx_nid_postfix(nullptr, "]", 1, &state); });
    RequireException([&] { _Mbtowcx_nid_postfix(&wide, nullptr, 1, &state); });
    RequireException([&] { _Mbtowcx_nid_postfix(&wide, "]", 1, nullptr); });
    RequireException([&] { _Wctombx_nid_postfix(nullptr, ']', &state); });
    RequireException([&] { _Wctombx_nid_postfix(&byte, ']', nullptr); });
}

static void CheckCharacterConversionFaults() {
    std::mbstate_t state{};
    char byte{};
    std::uint16_t wide{};
    auto* const unmapped = reinterpret_cast<void*>(0x10);
    RequireGuestFault([&] { _Mbtowcx_nid_postfix(static_cast<std::uint16_t*>(unmapped), "]", 1, &state); });
    RequireGuestFault([&] { _Mbtowcx_nid_postfix(&wide, static_cast<const char*>(unmapped), 1, &state); });
    RequireGuestFault([&] { _Mbtowcx_nid_postfix(&wide, "]", 1, static_cast<std::mbstate_t*>(unmapped)); });
    RequireGuestFault([&] { _Wctombx_nid_postfix(static_cast<char*>(unmapped), ']', &state); });
    RequireGuestFault([&] { _Wctombx_nid_postfix(&byte, ']', static_cast<std::mbstate_t*>(unmapped)); });
    Require(byte == 0);

    const ProtectedPages source;
    source.End()[-1] = ']';
    Require(_Mbtowcx_nid_postfix(&wide, source.End() - 1, 2, &state) == 1 && wide == ']');
    RequireGuestFault([&] { _Mbtowcx_nid_postfix(&wide, source.End(), 1, &state); });
    auto* const lastWide = reinterpret_cast<std::uint16_t*>(source.End()) - 1;
    Require(_Mbtowcx_nid_postfix(lastWide, "]", 1, &state) == 1 && *lastWide == ']');
    Require(_Wctombx_nid_postfix(source.End() - 1, '[', &state) == 1 && source.End()[-1] == '[');

    const ProtectedPages readOnly;
    readOnly.MakeReadOnly();
    auto* const readOnlyState = reinterpret_cast<std::mbstate_t*>(readOnly.Start());
    RequireGuestFault([&] { _Mbtowcx_nid_postfix(&wide, "]", 1, readOnlyState); });
    RequireGuestFault([&] { _Mbtowcx_nid_postfix(reinterpret_cast<std::uint16_t*>(readOnly.Start()), "]", 1, &state); });
    RequireGuestFault([&] { _Wctombx_nid_postfix(&byte, ']', readOnlyState); });
    RequireGuestFault([&] { _Wctombx_nid_postfix(readOnly.Start(), ']', &state); });
}

static void CheckMultibyteCharacterConversions() {
    const char* const current = std::setlocale(LC_CTYPE, nullptr);
    Require(current != nullptr);
    const std::string previous = current;
#ifdef _WIN32
    const char* const utf8 = ".UTF-8";
#else
    const char* const utf8 = "C.UTF-8";
#endif
    if (std::setlocale(LC_CTYPE, utf8) == nullptr) {
        std::cout << "Multibyte conversion checks skipped: no " << utf8 << " host locale\n";
        return;
    }
    std::mbstate_t state{};
    std::uint16_t wide = 0x1234;
    Require(_Mbtowcx_nid_postfix(&wide, "\xc3\xa9", 2, &state) == 2 && wide == 0xe9 && std::mbsinit(&state) != 0);
    wide = 0x1234;
    RequireException([&] { _Mbtowcx_nid_postfix(&wide, "\xc3", 1, &state); });
    Require(wide == 0x1234 && std::mbsinit(&state) == 0);
    Require(_Mbtowcx_nid_postfix(&wide, "\xa9", 1, &state) == 1 && wide == 0xe9 && std::mbsinit(&state) != 0);
    Require(_Mbtowcx_nid_postfix(&wide, "\xe2\x82\xac", 3, &state) == 3 && wide == 0x20ac);
    RequireGuestFault([&] { _Mbtowcx_nid_postfix(&wide, "\xff", 1, reinterpret_cast<std::mbstate_t*>(0x10)); });
#ifndef _WIN32
    wide = 0x1234;
    std::mbstate_t wideState{};
    RequireException([&] { _Mbtowcx_nid_postfix(&wide, "\xf0\x9f\x98\x80", 4, &wideState); });
    Require(wide == 0x1234);
#endif
    std::array<char, 3> bytes{'!', '!', '!'};
    std::mbstate_t encodeState{};
    Require(_Wctombx_nid_postfix(bytes.data(), 0xe9, &encodeState) == 2);
    Require(bytes[0] == '\xc3' && bytes[1] == '\xa9' && bytes[2] == '!');
    Require(std::setlocale(LC_CTYPE, previous.c_str()) != nullptr);
}

struct StreamStorageBlock {
    StreamStorageBlock* next;
    std::uint64_t values[3];
};

struct StreamCallbackBlock {
    StreamCallbackBlock* next;
    std::int32_t id;
    void (APS5_VABI *callback)(int, void*, std::int32_t);
};

struct ErasedStream {
    std::vector<std::int32_t> ids;
    void* stream = nullptr;
    bool storageKept = true;
    bool eventErase = true;
    int localeReleases = 0;
    int localeDeletes = 0;
};

static ErasedStream erasedStream;

static void APS5_VABI RecordStreamErase(int event, void* stream, std::int32_t id) {
    erasedStream.ids.push_back(id);
    erasedStream.stream = stream;
    erasedStream.eventErase = erasedStream.eventErase && event == 0;
    erasedStream.storageKept = erasedStream.storageKept && static_cast<GuestLocale::IosBase*>(stream)->storage != nullptr;
}

static GuestLocale::Facet* APS5_VABI ReleaseStreamLocaleForTest(GuestLocale::Facet* self) {
    ++erasedStream.localeReleases;
    return --self->references == 0 ? self : nullptr;
}

static void APS5_VABI DeleteStreamLocaleForTest(GuestLocale::Facet*) {
    ++erasedStream.localeDeletes;
}

static void CheckStreamStateDestruction() {
    const GuestLocale::FacetVtable vtable{nullptr, &DeleteStreamLocaleForTest, nullptr, &ReleaseStreamLocaleForTest};
    GuestLocale::Implementation shared{};
    shared.base.vtable = &vtable;
    shared.base.references = 2;
    for (int round = 0; round < 2; ++round) {
        erasedStream = {};
        GuestLocale::IosBase stream{};
        for (std::int32_t id = 1; id <= 2; ++id) {
            auto* storage = static_cast<StreamStorageBlock*>(_Znwm_nid_postfix(sizeof(StreamStorageBlock)));
            *storage = {static_cast<StreamStorageBlock*>(stream.storage), {1, 2, 3}};
            stream.storage = storage;
            auto* callback = static_cast<StreamCallbackBlock*>(_Znwm_nid_postfix(sizeof(StreamCallbackBlock)));
            *callback = {static_cast<StreamCallbackBlock*>(stream.callbacks), id, &RecordStreamErase};
            stream.callbacks = callback;
        }
        stream.locale = static_cast<GuestLocale::Implementation**>(_Znwm_nid_postfix(sizeof(GuestLocale::Implementation*)));
        *stream.locale = &shared;
        _ZNSt8ios_baseD2Ev_nid_postfix(&stream);
        Require(erasedStream.ids == std::vector<std::int32_t>({2, 1}) && erasedStream.stream == &stream);
        Require(erasedStream.eventErase && erasedStream.storageKept);
        Require(stream.storage == nullptr && stream.callbacks == nullptr && stream.locale == nullptr);
        Require(erasedStream.localeReleases == 1 && erasedStream.localeDeletes == round);
    }
    GuestLocale::IosBase withoutLocale{};
    _ZNSt8ios_baseD2Ev_nid_postfix(&withoutLocale);
    Require(withoutLocale.locale == nullptr);
}

static void CheckStreamDestruction() {
    struct GuardedStream {
        std::uint64_t before = 0x12345678;
        GuestLocale::IosBase stream{};
        std::uint64_t after = 0x87654321;
    } object;
    object.stream.locale = &_ZSt21_sceLibcClassicLocale_nid_postfix;
    _ZNSt8ios_baseD2Ev_nid_postfix(&object.stream);

    Require(object.stream.locale == nullptr && object.before == 0x12345678 && object.after == 0x87654321);
    object.stream.locale = &_ZSt21_sceLibcClassicLocale_nid_postfix;
    object.stream.standardStream = 9;
    RequireException([&] { _ZNSt8ios_baseD2Ev_nid_postfix(&object.stream); });
    Require(object.stream.locale == &_ZSt21_sceLibcClassicLocale_nid_postfix);
    CheckStreamStateDestruction();
}

static void CheckStreamWidth() {
    struct GuardedStream {
        std::uint64_t before = 0x12345678;
        GuestLocale::IosBase stream{};
        std::uint64_t after = 0x87654321;
    } object;
    object.stream.flags = 0x4000;
    object.stream.precision = 6;
    const auto manipulator = _ZSt4setwi_nid_postfix(12);
    Require(manipulator.argument == 12 && manipulator.function != nullptr);
    Require(manipulator.function(&object.stream, manipulator.argument) == &object.stream);
    Require(object.stream.width == 12 && object.stream.flags == 0x4000 && object.stream.precision == 6);
    Require(object.before == 0x12345678 && object.after == 0x87654321);
    const auto reset = _ZSt4setwi_nid_postfix(0);
    reset.function(&object.stream, reset.argument);
    Require(object.stream.width == 0);
    RequireException([&] { manipulator.function(nullptr, manipulator.argument); });
}

static void CheckStreamPrecision() {
    struct GuardedStream {
        std::uint64_t before = 0x12345678;
        GuestLocale::IosBase stream{};
        std::uint64_t after = 0x87654321;
    } object;
    object.stream.flags = 0x4000;
    object.stream.width = 5;
    const auto manipulator = _ZSt12setprecisioni_nid_postfix(12);
    Require(manipulator.argument == 12 && manipulator.function != nullptr);
    Require(manipulator.function(&object.stream, manipulator.argument) == &object.stream);
    Require(object.stream.precision == 12 && object.stream.flags == 0x4000 && object.stream.width == 5);
    Require(object.before == 0x12345678 && object.after == 0x87654321);
    const auto zero = _ZSt12setprecisioni_nid_postfix(0);
    zero.function(&object.stream, zero.argument);
    Require(object.stream.precision == 0);
    const auto negative = _ZSt12setprecisioni_nid_postfix(-3);
    negative.function(&object.stream, negative.argument);
    Require(object.stream.precision == -3);
    RequireException([&] { manipulator.function(nullptr, manipulator.argument); });
}

static void CheckStandardStreams() {
    struct GuardedStream {
        std::uint64_t before = 0x12345678;
        GuestLocale::IosBase stream{};
        std::uint64_t after = 0x87654321;
    } streams[9];
    auto* classic = &_ZSt21_sceLibcClassicLocale_nid_postfix;
    for (auto& object : streams) object.stream.locale = classic;
    RequireException([&] { _ZNSt8ios_base7_AddstdEPS__nid_postfix(nullptr); });
    _ZNSt8ios_base7_AddstdEPS__nid_postfix(&streams[0].stream);
    _ZNSt8ios_base7_AddstdEPS__nid_postfix(&streams[1].stream);

    Require(streams[0].stream.standardStream == 1 && streams[1].stream.standardStream == 2);
    _ZNSt8ios_base7_AddstdEPS__nid_postfix(&streams[0].stream);

    Require(streams[0].stream.standardStream == 1);
    _ZNSt8ios_baseD2Ev_nid_postfix(&streams[0].stream);

    Require(streams[0].stream.locale == classic && streams[0].stream.standardStream == 1);
    _ZNSt8ios_baseD2Ev_nid_postfix(&streams[0].stream);

    Require(streams[0].stream.locale == nullptr && streams[0].stream.standardStream == 1);
    streams[0].stream.locale = classic;
    _ZNSt8ios_base7_AddstdEPS__nid_postfix(&streams[0].stream);

    Require(streams[0].stream.standardStream == 1);
    _ZNSt8ios_baseD2Ev_nid_postfix(&streams[1].stream);

    Require(streams[1].stream.locale == nullptr && streams[1].stream.standardStream == 2);
    for (int index = 2; index < 7; ++index) {
        _ZNSt8ios_base7_AddstdEPS__nid_postfix(&streams[index].stream);

        Require(streams[index].stream.standardStream == index + 1);
    }
    _ZNSt8ios_base7_AddstdEPS__nid_postfix(&streams[7].stream);
    _ZNSt8ios_base7_AddstdEPS__nid_postfix(&streams[8].stream);

    Require(streams[7].stream.standardStream == 8 && streams[8].stream.standardStream == 8);
    _ZNSt8ios_baseD2Ev_nid_postfix(&streams[7].stream);

    Require(streams[7].stream.locale == classic);
    _ZNSt8ios_baseD2Ev_nid_postfix(&streams[8].stream);

    Require(streams[8].stream.locale == nullptr);
    for (int index = 2; index < 7; ++index) {
        _ZNSt8ios_baseD2Ev_nid_postfix(&streams[index].stream);

        Require(streams[index].stream.locale == nullptr && streams[index].stream.standardStream == index + 1);
    }
    for (auto& object : streams) Require(object.before == 0x12345678 && object.after == 0x87654321);
}

static void CheckWideCaseTranslation() {
    const auto* lower = _Getptolower_nid_postfix();
    const auto* upper = _Getptoupper_nid_postfix();
    Require(_Towctrans_nid_postfix(u'A', 1) == u'a' && _Towctrans_nid_postfix(u'a', 2) == u'A');
    *__error_nid_postfix() = 0;
    for (std::uint32_t value = 0; value < 256; ++value) {
        Require(_Towctrans_nid_postfix(value, 1) == static_cast<std::uint32_t>(lower[value]));
        Require(_Towctrans_nid_postfix(value, 2) == static_cast<std::uint32_t>(upper[value]));
    }
    const std::uint32_t uncased[] = {0x100u, 0x391u, 0x3b1u, 0xffffu, 0xffffffffu};
    for (const std::uint32_t value : uncased) {
        Require(_Towctrans_nid_postfix(value, 1) == value && _Towctrans_nid_postfix(value, 2) == value);
    }
    Require(*__error_nid_postfix() == 0);
    const std::uint64_t invalidDescriptors[] = {0, 3};
    for (const std::uint64_t descriptor : invalidDescriptors) {
        *__error_nid_postfix() = 0;
        Require(_Towctrans_nid_postfix(u'A', descriptor) == u'A' && _Towctrans_nid_postfix(u'7', descriptor) == u'7');
        Require(*__error_nid_postfix() == 22);
    }
    Require(wctrans_nid_postfix("tolower") == 1 && wctrans_nid_postfix("toupper") == 2);
    Require(towctrans_nid_postfix(u'A', wctrans_nid_postfix("tolower")) == u'a' && towctrans_nid_postfix(u'a', wctrans_nid_postfix("toupper")) == u'A');
    Require(wctrans_nid_postfix("") == 0 && wctrans_nid_postfix("totitle") == 0 && wctrans_nid_postfix("tolowercase") == 0);
    Require(wctrans_nid_postfix(reinterpret_cast<const char*>(0x10)) == 0);
    const std::uint64_t alpha = wctype_nid_postfix("alpha");
    Require(alpha != 0 && iswctype_nid_postfix(u'q', alpha) != 0 && iswctype_nid_postfix(u'7', alpha) == 0);
    const std::uint64_t digit = wctype_nid_postfix("digit");
    Require(digit != 0 && iswctype_nid_postfix(u'7', digit) != 0 && iswctype_nid_postfix(u'q', digit) == 0);
    Require(wctype_nid_postfix("phonogram") == 0x200000 && wctype_nid_postfix("ideogram") == 0x80000);
    Require(wctype_nid_postfix("") == 0 && wctype_nid_postfix("phonograms") == 0 && wctype_nid_postfix("Alpha") == 0);
    Require(wctype_nid_postfix(reinterpret_cast<const char*>(0x10)) == 0);
}

static void CheckWideNumPutVtableObject() {
    for (std::uintptr_t& slot : _ZTVSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE_nid_postfix) {
        Require(slot == 0);
        slot = 0x1111;
        Require(slot == 0x1111);
        slot = 0;
    }
}

struct TestStreambuf {
    GuestLocale::Streambuf buffer;
    std::string accepted;
    int offered;
    int capacity;
};

int APS5_VABI TestOverflow(GuestLocale::Streambuf* self, int character) {
    auto* stream = reinterpret_cast<TestStreambuf*>(self);
    ++stream->offered;
    if (static_cast<int>(stream->accepted.size()) >= stream->capacity) return -1;
    stream->accepted += static_cast<char>(character);
    return character;
}

const GuestLocale::StreambufVtable g_testStreambufVtable{{}, TestOverflow};

static void CheckTimePut() {
    const GuestLocale::Implementation* locale = _ZSt21_sceLibcClassicLocale_nid_postfix;
    GuestLocale::Facet* facet = nullptr;
    Require(_ZNSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(&facet, &locale) == 5);
    const auto put = reinterpret_cast<const GuestLocale::TimePutVtable*>(facet->vtable)->put;
    GuestTm time{};
    time.tm_year = 126;
    time.tm_mon = 9;
    time.tm_mday = 2;
    time.tm_hour = 13;
    time.tm_min = 5;
    time.tm_sec = 9;
    time.tm_wday = 5;
    time.tm_yday = 274;
    char storage[8];
    char* next = storage;
    char* end = storage + sizeof(storage);
    TestStreambuf stream{{&g_testStreambufVtable, {}, &next, {}, &end}, {}, 0, 100};
    GuestLocale::OutputIterator out = put(facet, {false, &stream.buffer}, nullptr, '*', &time, 'Y', 0);
    Require(!out.failed && out.buffer == &stream.buffer && next == storage + 4 && std::memcmp(storage, "2026", 4) == 0 && stream.offered == 0);
    out = put(facet, out, nullptr, '*', &time, 'c', 0);
    Require(!out.failed && next == end && std::memcmp(storage + 4, "Fri ", 4) == 0 && stream.accepted == "Oct  2 13:05:09 2026");
    stream.accepted.clear();
    out = put(facet, out, nullptr, '*', &time, 'Y', 'E');
    out = put(facet, out, nullptr, '*', &time, 'y', 'O');
    out = put(facet, out, nullptr, '*', &time, '\0', 0);
    out = put(facet, out, nullptr, '*', &time, 'k', 0);
    Require(!out.failed && stream.accepted == "202626%%k");
    stream.capacity = static_cast<int>(stream.accepted.size()) + 1;
    stream.offered = 0;
    out = put(facet, out, nullptr, '*', &time, 'T', 0);
    Require(out.failed && stream.offered == 8 && stream.accepted == "202626%%k1");
    next = nullptr;
    stream.offered = 0;
    out = put(facet, {false, &stream.buffer}, nullptr, '*', &time, 'H', 0);
    Require(out.failed && stream.offered == 2);
    out = put(facet, {false, nullptr}, nullptr, '*', &time, 'H', 0);
    Require(out.failed && out.buffer == nullptr);
    facet->vtable->deleteObject(facet);
}

GuestLocale::String* AssignShortString(GuestLocale::String* result, const char* text) {
    *result = {};
    result->size = std::strlen(text);
    result->capacity = 15;
    std::memcpy(result->buffer, text, result->size);
    return result;
}

void APS5_VABI TestFacetNop(GuestLocale::Facet*) {}
GuestLocale::Facet* APS5_VABI TestFacetRelease(GuestLocale::Facet*) { return nullptr; }
char APS5_VABI TestDecimalPoint(const GuestLocale::NumpunctFacet*) { return ','; }
char APS5_VABI TestThousandsSep(const GuestLocale::NumpunctFacet*) { return '.'; }
GuestLocale::String* APS5_VABI TestGrouping(GuestLocale::String* result, const GuestLocale::NumpunctFacet*) { return AssignShortString(result, "\1\2"); }
GuestLocale::String* APS5_VABI TestFalsename(GuestLocale::String* result, const GuestLocale::NumpunctFacet*) { return AssignShortString(result, "no"); }
GuestLocale::String* APS5_VABI TestTruename(GuestLocale::String* result, const GuestLocale::NumpunctFacet*) { return AssignShortString(result, "yes"); }
const GuestLocale::NumpunctVtable g_testNumpunctVtable{{TestFacetNop, TestFacetNop, TestFacetNop, TestFacetRelease}, TestDecimalPoint, TestThousandsSep, TestGrouping, TestFalsename, TestTruename};

template<typename TPut>
static std::string NumPut(TPut put, GuestLocale::Implementation** locale, std::int32_t flags, std::int32_t precision, std::int32_t width) {
    char storage[64];
    char* next = storage;
    char* end = storage + sizeof(storage);
    TestStreambuf stream{{&g_testStreambufVtable, {}, &next, {}, &end}, {}, 0, 0};
    GuestLocale::IosBase ios{};
    ios.flags = flags;
    ios.precision = precision;
    ios.width = width;
    ios.locale = locale;
    const GuestLocale::OutputIterator out = put(GuestLocale::OutputIterator{false, &stream.buffer}, &ios);
    Require(!out.failed && out.buffer == &stream.buffer && ios.width == 0 && stream.offered == 0);
    return std::string(storage, next);
}

static void CheckNumPut() {
    GuestLocale::Implementation** classic = &_ZSt21_sceLibcClassicLocale_nid_postfix;
    const GuestLocale::Implementation* locale = _ZSt21_sceLibcClassicLocale_nid_postfix;
    GuestLocale::Facet* facet = nullptr;
    Require(_ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(&facet, &locale) == 4);
    const auto* put = reinterpret_cast<const GuestLocale::NumPutVtable*>(facet->vtable);
    const double infinity = std::numeric_limits<double>::infinity();
    Require(NumPut([&](auto out, auto* ios) { return put->putLong(facet, out, ios, '*', -42); }, classic, 0x408, 6, 8) == "-*****42");
    Require(NumPut([&](auto out, auto* ios) { return put->putLong(facet, out, ios, '*', 255); }, classic, 0x2c8, 6, 10) == "0X******FF");
    Require(NumPut([&](auto out, auto* ios) { return put->putUnsignedLong(facet, out, ios, '*', std::numeric_limits<std::uint64_t>::max()); }, classic, 0x20, 6, 0) == "1777777777777777777777");
    Require(NumPut([&](auto out, auto* ios) { return put->putLongLong(facet, out, ios, '*', std::numeric_limits<std::int64_t>::min()); }, classic, 0x2, 6, 25) == "-9223372036854775808*****");
    Require(NumPut([&](auto out, auto* ios) { return put->putBool(facet, out, ios, '*', true); }, classic, 0x8002, 6, 7) == "true***");
    Require(NumPut([&](auto out, auto* ios) { return put->putBool(facet, out, ios, '*', false); }, classic, 0, 6, 0) == "0");
    Require(NumPut([&](auto out, auto* ios) { return put->putPointer(facet, out, ios, '*', reinterpret_cast<const void*>(0x1234)); }, classic, 0, 6, 6) == "**1234");
    Require(NumPut([&](auto out, auto* ios) { return put->putDouble(facet, out, ios, '*', 1234567.891); }, classic, 0, 6, 0) == "1.23457e+06");
    Require(NumPut([&](auto out, auto* ios) { return put->putDouble(facet, out, ios, '*', 1234567.891); }, classic, 0x1000, 2, 0) == "1234567.89");
    Require(NumPut([&](auto out, auto* ios) { return put->putDouble(facet, out, ios, '*', -0.000123); }, classic, 0xa00, 3, 12) == "**-1.230E-04");
    Require(NumPut([&](auto out, auto* ios) { return put->putDouble(facet, out, ios, '*', -1.5); }, classic, 0x1808, 6, 12) == "-***0x1.8p+0");
    Require(NumPut([&](auto out, auto* ios) { return put->putDouble(facet, out, ios, '*', 12345678901234.0); }, classic, 0x1000, 0, 0) == "12345678901234");
    Require(NumPut([&](auto out, auto* ios) { return put->putDouble(facet, out, ios, '*', -infinity); }, classic, 0x400, 6, 0) == "-inf");
    Require(NumPut([&](auto out, auto* ios) { return put->putLongDouble(facet, out, ios, '*', -2.25L); }, classic, 0, 3, 0) == "-2.25");
    RequireException([&] { NumPut([&](auto out, auto* ios) { return put->putDouble(facet, out, ios, '*', 1.0); }, classic, 0x1000, -45, 0); });
    GuestLocale::Facet punct{&g_testNumpunctVtable.facet, 1, 0};
    std::vector<GuestLocale::Facet*> facets(_ZNSt8numpunctIcE2idE_nid_postfix + 1);
    facets.back() = &punct;
    GuestLocale::Implementation custom{{nullptr, 1, 0}, facets.data(), facets.size(), 0, false, "C"};
    GuestLocale::Implementation* customPointer = &custom;
    Require(NumPut([&](auto out, auto* ios) { return put->putLong(facet, out, ios, '*', 1234567); }, &customPointer, 0, 6, 0) == "12.34.56.7");
    Require(NumPut([&](auto out, auto* ios) { return put->putDouble(facet, out, ios, '*', 1234567.5); }, &customPointer, 0x1000, 1, 0) == "12.34.56.7,5");
    Require(NumPut([&](auto out, auto* ios) { return put->putDouble(facet, out, ios, '*', infinity); }, &customPointer, 0x1000, 1, 0) == "inf");
    Require(NumPut([&](auto out, auto* ios) { return put->putDouble(facet, out, ios, '*', -infinity); }, &customPointer, 0, 6, 0) == "-inf");
    Require(NumPut([&](auto out, auto* ios) { return put->putBool(facet, out, ios, '*', true); }, &customPointer, 0x8000, 6, 5) == "**yes");
    facet->vtable->deleteObject(facet);
}

static void CheckFacetGetcat() {
    const GuestLocale::Implementation* locale = _ZSt21_sceLibcClassicLocale_nid_postfix;
    GuestLocale::Facet* codecvt = nullptr;
    Require(_ZNSt7codecvtIcc9_MbstatetE7_GetcatEPPKNSt6locale5facetEPKS2__nid_postfix(&codecvt, &locale) == 2 && codecvt != nullptr);
    auto* codecvtVtable = reinterpret_cast<const GuestLocale::CodecvtVtable*>(codecvt->vtable);
    Require(codecvtVtable->alwaysNoconv(codecvt) && codecvtVtable->encoding(codecvt) == 1 && codecvtVtable->maxLength(codecvt) == 1);
    const char* nextFrom = nullptr;
    char target[4]{};
    char* nextTo = nullptr;
    Require(codecvtVtable->out(codecvt, nullptr, "ab", "ab" + 2, &nextFrom, target, target + 4, &nextTo) == 3);
    Require(nextFrom == "ab" && nextTo == target);
    Require(codecvtVtable->in(codecvt, nullptr, "ab", "ab" + 2, &nextFrom, target, target + 4, &nextTo) == 3);
    nextTo = reinterpret_cast<char*>(0x10);
    Require(codecvtVtable->unshift(codecvt, nullptr, nullptr, nullptr, &nextTo) == 0 && nextTo == nullptr);
    Require(codecvtVtable->length(codecvt, nullptr, "ab", "ab" + 2, 5) == 2);
    Require(codecvtVtable->length(codecvt, nullptr, "ab", "ab" + 2, 1) == 1);
    GuestLocale::Facet* punct = nullptr;
    Require(_ZNSt8numpunctIcE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix(&punct, &locale) == 4 && punct != nullptr);
    auto* punctVtable = reinterpret_cast<const GuestLocale::NumpunctVtable*>(punct->vtable);
    auto* punctFacet = reinterpret_cast<const GuestLocale::NumpunctFacet*>(punct);
    Require(punctVtable->decimalPoint(punctFacet) == '.' && punctVtable->thousandsSep(punctFacet) == ',');
    GuestLocale::String name{};
    Require(punctVtable->grouping(&name, punctFacet) == &name && name.size == 0);
    const char* contents = name.size <= 15 ? name.buffer : name.pointer;
    Require(punctVtable->falsename(&name, punctFacet)->size == 5 && std::memcmp(contents, "false", 5) == 0);
    contents = name.size <= 15 ? name.buffer : name.pointer;
    Require(punctVtable->truename(&name, punctFacet)->size == 4 && std::memcmp(contents, "true", 4) == 0);
    Require(sizeof(_ZNSt8numpunctIwE2idE_nid_postfix) == 8);
    _ZNSt8numpunctIwE2idE_nid_postfix = 11;
    Require(_ZNSt8numpunctIwE2idE_nid_postfix == 11);
    _ZNSt8numpunctIwE2idE_nid_postfix = 0;
    GuestLocale::Facet* widePunct = nullptr;
    Require(_ZNSt8numpunctIwE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix(&widePunct, &locale) == 4 && widePunct != nullptr);
    auto* widePunctVtable = reinterpret_cast<const GuestLocale::WideNumpunctVtable*>(widePunct->vtable);
    auto* widePunctFacet = reinterpret_cast<const GuestLocale::WideNumpunctFacet*>(widePunct);
    Require(widePunctVtable->decimalPoint(widePunctFacet) == u'.' && widePunctVtable->thousandsSep(widePunctFacet) == u',');
    GuestLocale::String wideName{};
    Require(widePunctVtable->grouping(&wideName, widePunctFacet) == &wideName && wideName.size == 0);
    Require(wideName.capacity == 15 && wideName.buffer[0] == '\0');
    const auto* wideContents = reinterpret_cast<const std::uint16_t*>(wideName.size <= 7 ? wideName.buffer : wideName.pointer);
    Require(widePunctVtable->falsename(&wideName, widePunctFacet)->size == 5);
    wideContents = reinterpret_cast<const std::uint16_t*>(wideName.size <= 7 ? wideName.buffer : wideName.pointer);
    Require(std::memcmp(wideContents, u"false", 10) == 0);
    Require(widePunctVtable->truename(&wideName, widePunctFacet)->size == 4);
    wideContents = reinterpret_cast<const std::uint16_t*>(wideName.size <= 7 ? wideName.buffer : wideName.pointer);
    Require(std::memcmp(wideContents, u"true", 8) == 0);
    GuestLocale::Facet* numPut = nullptr;
    Require(_ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(&numPut, &locale) == 4 && numPut != nullptr);
    GuestLocale::Facet* timePut = nullptr;
    Require(_ZNSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(&timePut, &locale) == 5 && timePut != nullptr);
    _ZNSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE2idE_nid_postfix = 11;
    Require(_ZNSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE2idE_nid_postfix == 11);
    _ZNSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE2idE_nid_postfix = 0;
    GuestLocale::Facet* wideTimePut = nullptr;
    Require(_ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(&wideTimePut, &locale) == 5 && wideTimePut != nullptr);
    Require(sizeof(_ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE2idE_nid_postfix) == 8 && _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE2idE_nid_postfix == 0);
    _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE2idE_nid_postfix = 11;
    Require(_ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE2idE_nid_postfix == 11);
    _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE2idE_nid_postfix = 0;
    for (GuestLocale::Facet* facet : {codecvt, punct, widePunct, numPut, timePut, wideTimePut}) {
        facet->vtable->retain(facet);
        facet->vtable->retain(facet);
        Require(facet->references == 2);
        facet->vtable->deleteObject(facet);
    }
    Require(_ZNSt7codecvtIcc9_MbstatetE7_GetcatEPPKNSt6locale5facetEPKS2__nid_postfix(nullptr, &locale) == 2);
    Require(_ZNSt8numpunctIcE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix(&punct, &locale) == 4);
}

static void CheckWideCtypeVtableObject() {
    for (std::uintptr_t& slot : _ZTVSt5ctypeIwE_nid_postfix) {
        Require(slot == 0);
        slot = 0x1111;
        Require(slot == 0x1111);
        slot = 0;
    }
}

static void CheckCtypeVtableObject() {
    const auto& slots = _ZTVSt5ctypeIcE_nid_postfix;
    Require(sizeof(slots) == 112 && slots[0] == 0 && slots[1] == 0);
    for (std::size_t index = 2; index < std::size(slots); ++index) Require(slots[index] != 0);
    const auto* vtable = reinterpret_cast<const GuestLocale::CtypeVtable*>(&slots[2]);
    GuestLocale::CtypeFacet facet{};
    facet.base = {&vtable->facet, 0, 0};
    facet.classification = _Getpctype_nid_postfix();
    facet.lower = _Getptolower_nid_postfix();
    facet.upper = _Getptoupper_nid_postfix();
    vtable->facet.retain(&facet.base);
    Require(facet.base.references == 1);
    Require(vtable->facet.release(&facet.base) == &facet.base && facet.base.references == 0);
    using Scalar = char (APS5_VABI *)(const GuestLocale::CtypeFacet*, char);
    using Range = const char* (APS5_VABI *)(const GuestLocale::CtypeFacet*, char*, const char*);
    const auto tolower = reinterpret_cast<Scalar>(slots[6]);
    const auto tolowerRange = reinterpret_cast<Range>(slots[7]);
    const auto toupper = reinterpret_cast<Scalar>(slots[8]);
    const auto toupperRange = reinterpret_cast<Range>(slots[9]);
    Require(tolower(&facet, 'Q') == 'q' && tolower(&facet, '[') == '[' && toupper(&facet, 'q') == 'Q' && toupper(&facet, '7') == '7');
    char text[] = "Mixed Case 42!";
    const char* end = text + std::strlen(text);
    Require(tolowerRange(&facet, text, end) == end && std::strcmp(text, "mixed case 42!") == 0);
    Require(toupperRange(&facet, text, end) == end && std::strcmp(text, "MIXED CASE 42!") == 0);
    Require(vtable->widen(&facet.base, 'x') == 'x' && vtable->narrow(&facet.base, '\xe4', '?') == '\xe4');
    char copy[4] = {'#', '#', '#', '#'};
    Require(vtable->widenRange(&facet.base, text, text + 3, copy) == text + 3 && std::memcmp(copy, "MIX#", 4) == 0);
    Require(vtable->narrowRange(&facet.base, text + 1, text + 3, '?', copy) == text + 3 && std::memcmp(copy, "IXX#", 4) == 0);
    vtable->facet.destroy(&facet.base);
    Require(facet.classification == _Getpctype_nid_postfix());
    auto* owned = static_cast<GuestLocale::CtypeFacet*>(_Znwm_nid_postfix(sizeof(GuestLocale::CtypeFacet)));
    *owned = facet;
    vtable->facet.deleteObject(&owned->base);
    RequireException([&] { vtable->facet.destroy(nullptr); });
}

static void CheckTimePutVtableObject() {
    auto& slots = _ZTVSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE_nid_postfix;
    Require(sizeof(slots) == kTimePutCharVtableSlots * sizeof(std::uintptr_t));
    Require(slots[0] == 0 && slots[1] == 0);
    const GuestLocale::Implementation* locale = _ZSt21_sceLibcClassicLocale_nid_postfix;
    GuestLocale::Facet* built = nullptr;
    Require(_ZNSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(&built, &locale) == 5 && built != nullptr);
    Require(std::memcmp(&slots[2], built->vtable, sizeof(GuestLocale::TimePutVtable)) == 0);
    built->vtable->deleteObject(built);
    const auto* table = reinterpret_cast<const GuestLocale::TimePutVtable*>(&slots[2]);
    auto* facet = static_cast<GuestLocale::Facet*>(_Znwm_nid_postfix(sizeof(GuestLocale::Facet)));
    *facet = {&table->facet, 0, 0};
    table->facet.destroy(facet);
    table->facet.retain(facet);
    Require(facet->references == 1);
    Require(table->facet.release(facet) == facet && facet->references == 0);
    GuestTm time{};
    time.tm_year = 126;
    char storage[8];
    char* next = storage;
    char* end = storage + sizeof(storage);
    TestStreambuf stream{{&g_testStreambufVtable, {}, &next, {}, &end}, {}, 0, 100};
    const GuestLocale::OutputIterator out = table->put(facet, {false, &stream.buffer}, nullptr, '*', &time, 'Y', 0);
    Require(!out.failed && out.buffer == &stream.buffer && next == storage + 4 && std::memcmp(storage, "2026", 4) == 0 && stream.offered == 0);
    table->facet.deleteObject(facet);
}

static void CheckCtypeCharConversions() {
    GuestLocale::CtypeVtable vtable{};
    vtable.widen = &_ZNKSt5ctypeIcE8do_widenEc_nid_postfix;
    vtable.widenRange = &_ZNKSt5ctypeIcE8do_widenEPKcS2_Pc_nid_postfix;
    vtable.narrow = &_ZNKSt5ctypeIcE9do_narrowEcc_nid_postfix;
    vtable.narrowRange = &_ZNKSt5ctypeIcE9do_narrowEPKcS2_cPc_nid_postfix;
    const GuestLocale::Facet facet{&vtable.facet, 0, 0};
    const auto* slots = reinterpret_cast<const GuestLocale::CtypeVtable*>(facet.vtable);
    for (int value = CHAR_MIN; value <= CHAR_MAX; ++value) {
        const char character = static_cast<char>(value);
        Require(slots->widen(&facet, character) == character);
        Require(slots->narrow(&facet, character, '?') == character);
        Require(slots->narrow(&facet, character, '\0') == character);
    }
    const char source[] = {'A', '\0', 'z', '\x7f', '\x80', '\xff', ' '};
    std::array<char, sizeof(source) + 1> destination{};
    destination.fill('#');
    Require(slots->widenRange(&facet, source, source + sizeof(source), destination.data()) == source + sizeof(source));
    Require(std::memcmp(destination.data(), source, sizeof(source)) == 0 && destination.back() == '#');
    destination.fill('#');
    Require(slots->narrowRange(&facet, source + 1, source + 5, '?', destination.data()) == source + 5);
    Require(std::memcmp(destination.data(), source + 1, 4) == 0 && destination[4] == '#');
    Require(slots->widenRange(&facet, source, source, nullptr) == source);
    Require(slots->narrowRange(&facet, source + 3, source + 3, '?', nullptr) == source + 3);
}

struct WideTestStreambuf {
    GuestLocale::Streambuf buffer;
    std::u16string accepted;
};

int APS5_VABI WideTestOverflow(GuestLocale::Streambuf* self, int character) {
    reinterpret_cast<WideTestStreambuf*>(self)->accepted += static_cast<char16_t>(character);
    return character;
}

const GuestLocale::StreambufVtable g_wideTestStreambufVtable{{}, WideTestOverflow};

static void CheckTimePutWideVtableObject() {
    auto& slots = _ZTVSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE_nid_postfix;
    Require(sizeof(slots) == kTimePutWideVtableSlots * sizeof(std::uintptr_t));
    Require(slots[0] == 0 && slots[1] == 0);
    const GuestLocale::Implementation* locale = _ZSt21_sceLibcClassicLocale_nid_postfix;
    GuestLocale::Facet* built = nullptr;
    Require(_ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(&built, &locale) == 5 && built != nullptr);
    Require(std::memcmp(&slots[2], built->vtable, sizeof(GuestLocale::WideTimePutVtable)) == 0);
    built->vtable->deleteObject(built);
    const auto* table = reinterpret_cast<const GuestLocale::WideTimePutVtable*>(&slots[2]);
    auto* facet = static_cast<GuestLocale::Facet*>(_Znwm_nid_postfix(sizeof(GuestLocale::Facet)));
    *facet = {&table->facet, 0, 0};
    table->facet.destroy(facet);
    table->facet.retain(facet);
    Require(facet->references == 1);
    Require(table->facet.release(facet) == facet && facet->references == 0);
    GuestTm time{};
    time.tm_year = 126;
    char* noBuffer = nullptr;
    WideTestStreambuf stream{{&g_wideTestStreambufVtable, {}, &noBuffer, {}, &noBuffer}, {}};
    const GuestLocale::OutputIterator out = table->put(facet, {false, &stream.buffer}, nullptr, u'*', &time, 'Y', 0);
    Require(!out.failed && out.buffer == &stream.buffer && stream.accepted == u"2026");
    table->facet.deleteObject(facet);
}

static void CheckNumPutVtableObject() {
    auto& slots = _ZTVSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE_nid_postfix;
    Require(sizeof(slots) == kNumPutCharVtableSlots * sizeof(std::uintptr_t));
    Require(slots[0] == 0 && slots[1] == 0);
    const GuestLocale::Implementation* locale = _ZSt21_sceLibcClassicLocale_nid_postfix;
    GuestLocale::Facet* built = nullptr;
    Require(_ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(&built, &locale) == 4 && built != nullptr);
    Require(std::memcmp(&slots[2], built->vtable, sizeof(GuestLocale::NumPutVtable)) == 0);
    built->vtable->deleteObject(built);
    const auto* put = reinterpret_cast<const GuestLocale::NumPutVtable*>(&slots[2]);
    auto* facet = static_cast<GuestLocale::Facet*>(_Znwm_nid_postfix(sizeof(GuestLocale::Facet)));
    *facet = {&put->facet, 0, 0};
    put->facet.destroy(facet);
    put->facet.retain(facet);
    Require(facet->references == 1);
    Require(put->facet.release(facet) == facet && facet->references == 0);
    GuestLocale::Implementation** classic = &_ZSt21_sceLibcClassicLocale_nid_postfix;
    Require(NumPut([&](auto out, auto* ios) { return put->putBool(facet, out, ios, '*', true); }, classic, 0, 6, 0) == "1");
    Require(NumPut([&](auto out, auto* ios) { return put->putLong(facet, out, ios, '*', -42); }, classic, 0x408, 6, 8) == "-*****42");
    Require(NumPut([&](auto out, auto* ios) { return put->putUnsignedLong(facet, out, ios, '*', 255); }, classic, 0x2c8, 6, 10) == "0X******FF");
    Require(NumPut([&](auto out, auto* ios) { return put->putLongLong(facet, out, ios, '*', std::numeric_limits<std::int64_t>::min()); }, classic, 0x2, 6, 25) == "-9223372036854775808*****");
    Require(NumPut([&](auto out, auto* ios) { return put->putUnsignedLongLong(facet, out, ios, '*', std::numeric_limits<std::uint64_t>::max()); }, classic, 0x20, 6, 0) == "1777777777777777777777");
    Require(NumPut([&](auto out, auto* ios) { return put->putDouble(facet, out, ios, '*', -0.000123); }, classic, 0xa00, 3, 12) == "**-1.230E-04");
    Require(NumPut([&](auto out, auto* ios) { return put->putLongDouble(facet, out, ios, '*', -2.25L); }, classic, 0, 3, 0) == "-2.25");
    Require(NumPut([&](auto out, auto* ios) { return put->putPointer(facet, out, ios, '*', reinterpret_cast<const void*>(0x1234)); }, classic, 0, 6, 6) == "**1234");
    put->facet.deleteObject(facet);
}

static void CheckNumGetWideVtableObject() {
    for (std::uintptr_t& slot : _ZTVSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE_nid_postfix) {
        Require(slot == 0);
        slot = 0x1111;
        Require(slot == 0x1111);
        slot = 0;
    }
}

static void CheckTimeGetVtableObject() {
    for (std::uintptr_t& slot : _ZTVSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE_nid_postfix) {
        Require(slot == 0);
        slot = 0x1111;
        Require(slot == 0x1111);
        slot = 0;
    }
}

static void CheckTimeGetWideVtableObject() {
    for (std::uintptr_t& slot : _ZTVSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE_nid_postfix) {
        Require(slot == 0);
        slot = 0x1111;
        Require(slot == 0x1111);
        slot = 0;
    }
}

static void CheckMoneyGetVtableObject() {
    Require(sizeof(_ZTVSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE_nid_postfix) == kMoneyGetCharVtableSlots * sizeof(std::uintptr_t));
    for (std::uintptr_t& slot : _ZTVSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE_nid_postfix) {
        Require(slot == 0);
        slot = 0x1111;
        Require(slot == 0x1111);
        slot = 0;
    }
}

static void CheckMoneyPutVtableObject() {
    Require(sizeof(_ZTVSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE_nid_postfix) == kMoneyPutCharVtableSlots * sizeof(std::uintptr_t));
    for (std::uintptr_t& slot : _ZTVSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE_nid_postfix) {
        Require(slot == 0);
        slot = 0x1111;
        Require(slot == 0x1111);
        slot = 0;
    }
}

int main() {
    std::array<void*, 10> heapApi{};
    heapApi[0] = reinterpret_cast<void*>(&TestHeapAllocate);
    heapApi[1] = reinterpret_cast<void*>(&TestHeapFree);
    heapApi[2] = reinterpret_cast<void*>(&TestHeapCalloc);
    heapApi[3] = reinterpret_cast<void*>(&TestHeapReallocate);
    heapApi[4] = reinterpret_cast<void*>(&TestHeapAlign);
    heapApi[5] = reinterpret_cast<void*>(&TestHeapRealign);
    heapApi[6] = reinterpret_cast<void*>(&TestHeapPosixAlign);
    ApplicationHeapRegister_nid_no_patch(heapApi.data());
    CheckGuestCalls();
    CheckLocinfoAlignment();
    CheckCharacterTables();
    CheckCharacterConversions();
    CheckCharacterConversionFaults();
    CheckMultibyteCharacterConversions();
    CheckStreamDestruction();
    CheckStreamWidth();
    CheckStreamPrecision();
    CheckStandardStreams();
    CheckWideCaseTranslation();
    CheckInputFacetObjects();
    CheckMessagesFacetIds();
    CheckCodecvtWideVtableObject();
    CheckWideNumPutVtableObject();
    CheckFacetGetcat();
    CheckCollateVtableObject();
    CheckWideCollateVtableObject();
    CheckTimeGetVtableObject();
    CheckTimeGetWideVtableObject();
    CheckNumGetWideVtableObject();
    CheckNumPutVtableObject();
    CheckCtypeVtableObject();
    CheckCtypeCharConversions();
    CheckWideCtypeVtableObject();
    CheckCodecvtVtableObject();
    CheckTimePutVtableObject();
    CheckMoneyGetVtableObject();
    CheckNumpunctVtableObject();
    CheckWideNumpunctVtableObject();
    CheckMessagesVtableObject();
    CheckTimePutWideVtableObject();
    CheckMoneyPutVtableObject();
    _Locksyslock_nid_postfix();
    _Locksyslock_nid_postfix();
    _Unlocksyslock_nid_postfix();
    _Unlocksyslock_nid_postfix();
    CheckTimePut();
    CheckNumPut();

    std::cout << "Guest locale checks passed\n";
}
