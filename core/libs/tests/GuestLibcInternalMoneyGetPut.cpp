#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "tests/CommandLineArgument.hpp"
#include "tests/GuardedBuffer.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>
#include <type_traits>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libc internal money_get and money_put: %s\n", message);
    std::exit(1);
}

void* APS5_VABI TestAllocate(std::size_t size) { return std::malloc(size); }
void APS5_VABI TestFree(void* pointer) { std::free(pointer); }
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return std::malloc(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

#ifdef _WIN32
HMODULE g_library = nullptr;
#else
void* g_library = nullptr;
#endif

template<typename TFunction>
TFunction Export(const char* name) {
#ifdef _WIN32
    auto* address = reinterpret_cast<void*>(GetProcAddress(g_library, name));
#else
    void* address = dlsym(g_library, name);
#endif
    Require(address != nullptr, name);
    return reinterpret_cast<TFunction>(address);
}

void APS5_VABI TestFacetNop(GuestLocale::Facet*) {}
GuestLocale::Facet* APS5_VABI TestFacetRelease(GuestLocale::Facet*) { return nullptr; }
const GuestLocale::FacetVtable g_testFacet{TestFacetNop, TestFacetNop, TestFacetNop, TestFacetRelease};

constexpr int kDerived = 100;
constexpr std::uint64_t kReturnedLow = 0x5a5a000000000000ull;
constexpr std::uint64_t kReturnedHigh = 0x00000000a5a5a502ull;

GuestLocale::InputIterator Iterator(std::uint64_t low, std::uint64_t high) {
    return GuestLocale::InputIterator{{low, high}};
}

bool Same(const GuestLocale::InputIterator& left, const GuestLocale::InputIterator& right) {
    return left.words[0] == right.words[0] && left.words[1] == right.words[1];
}

GuestLocale::Streambuf* const kBuffer = reinterpret_cast<GuestLocale::Streambuf*>(static_cast<std::uintptr_t>(0x7000123400ull));
GuestLocale::Streambuf* const kReturnedBuffer = reinterpret_cast<GuestLocale::Streambuf*>(static_cast<std::uintptr_t>(0x7000567800ull));

struct Call {
    int slot;
    int calls;
    const GuestLocale::Facet* self;
    GuestLocale::InputIterator first;
    GuestLocale::InputIterator last;
    GuestLocale::OutputIterator out;
    bool international;
    GuestLocale::IosBase* stream;
    std::int32_t* state;
    std::uint32_t fill;
    long double units;
    const void* value;
};

Call g_call{};

template<int TSlot, typename TValue>
GuestLocale::InputIterator APS5_VABI RecordGet(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, TValue* value) {
    g_call = Call{TSlot, g_call.calls + 1, self, first, last, {}, international, stream, state, 0, 0, value};
    *state |= 2;
    return Iterator(kReturnedLow + TSlot, kReturnedHigh);
}

template<int TSlot, typename TCharacter>
GuestLocale::OutputIterator APS5_VABI RecordPutLongDouble(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, TCharacter fill, long double units) {
    g_call = Call{TSlot, g_call.calls + 1, self, {}, {}, out, international, stream, nullptr, static_cast<std::uint32_t>(static_cast<std::make_unsigned_t<TCharacter>>(fill)), units, nullptr};
    return GuestLocale::OutputIterator{TSlot % 2 == 1, kReturnedBuffer};
}

template<int TSlot, typename TCharacter, typename TString>
GuestLocale::OutputIterator APS5_VABI RecordPutString(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, TCharacter fill, const TString* digits) {
    g_call = Call{TSlot, g_call.calls + 1, self, {}, {}, out, international, stream, nullptr, static_cast<std::uint32_t>(static_cast<std::make_unsigned_t<TCharacter>>(fill)), 0, digits};
    return GuestLocale::OutputIterator{TSlot % 2 == 1, kReturnedBuffer};
}

template<typename TVtable, typename TString, int TBase>
TVtable RecordingGetVtable() {
    return TVtable{g_testFacet, RecordGet<TBase + 0, long double>, RecordGet<TBase + 1, TString>};
}

template<typename TVtable, typename TCharacter, typename TString, int TBase>
TVtable RecordingPutVtable() {
    return TVtable{g_testFacet, RecordPutLongDouble<TBase + 0, TCharacter>, RecordPutString<TBase + 1, TCharacter, TString>};
}

const GuestLocale::CharMoneyGetVtable g_charGet = RecordingGetVtable<GuestLocale::CharMoneyGetVtable, GuestLocale::String, 0>();
const GuestLocale::CharMoneyGetVtable g_charGetDerived = RecordingGetVtable<GuestLocale::CharMoneyGetVtable, GuestLocale::String, kDerived>();
const GuestLocale::WideMoneyGetVtable g_wideGet = RecordingGetVtable<GuestLocale::WideMoneyGetVtable, void, 0>();
const GuestLocale::WideMoneyGetVtable g_wideGetDerived = RecordingGetVtable<GuestLocale::WideMoneyGetVtable, void, kDerived>();
const GuestLocale::CharMoneyPutVtable g_charPut = RecordingPutVtable<GuestLocale::CharMoneyPutVtable, char, GuestLocale::String, 0>();
const GuestLocale::CharMoneyPutVtable g_charPutDerived = RecordingPutVtable<GuestLocale::CharMoneyPutVtable, char, GuestLocale::String, kDerived>();
const GuestLocale::WideMoneyPutVtable g_widePut = RecordingPutVtable<GuestLocale::WideMoneyPutVtable, std::uint16_t, void, 0>();
const GuestLocale::WideMoneyPutVtable g_widePutDerived = RecordingPutVtable<GuestLocale::WideMoneyPutVtable, std::uint16_t, void, kDerived>();

template<typename TValue>
using MoneyGetExport = GuestLocale::InputIterator (APS5_VABI*)(const GuestLocale::Facet*, GuestLocale::InputIterator, GuestLocale::InputIterator, bool, GuestLocale::IosBase*, std::int32_t*, TValue*);

template<typename TValue, typename TVtable>
void CheckGet(const char* export_name, int slot, const TVtable& base, const TVtable& derived) {
    const auto get = Export<MoneyGetExport<TValue>>(export_name);
    for (const TVtable* vtable : {&base, &derived}) {
        for (const bool international : {false, true}) {
            const int expected = slot + (vtable == &derived ? kDerived : 0);
            GuestLocale::Facet facet{&vtable->facet, 1, 0};
            GuestLocale::IosBase stream{};
            std::int32_t state = 4;
            alignas(16) unsigned char storage[0x30]{};
            auto* value = static_cast<TValue*>(static_cast<void*>(storage));
            const GuestLocale::InputIterator first = Iterator(0x1111222233334444ull + expected, 0x0000000000004101ull);
            const GuestLocale::InputIterator last = Iterator(0x5555666677778888ull, 0x0000000000000001ull + expected);
            const int calls = g_call.calls;
            const GuestLocale::InputIterator result = get(&facet, first, last, international, &stream, &state, value);
            Require(g_call.calls == calls + 1, "get calls do_get exactly once");
            Require(g_call.slot == expected, "get calls the do_get slot of its value type in the facet's own vtable");
            Require(g_call.self == &facet && g_call.stream == &stream && g_call.state == &state && g_call.value == value, "get passes the facet, stream, state and value");
            Require(g_call.international == international, "get passes intl");
            Require(Same(g_call.first, first) && Same(g_call.last, last), "get passes both iterators unchanged");
            Require(Same(result, Iterator(kReturnedLow + expected, kReturnedHigh)), "get returns the iterator do_get returns");
            Require(state == 6, "get leaves the state to do_get");
        }
    }
}

template<typename TCharacter, typename TVtable>
void CheckPutLongDouble(const char* export_name, const TVtable& base, const TVtable& derived, TCharacter fill) {
    using Function = GuestLocale::OutputIterator (APS5_VABI*)(const GuestLocale::Facet*, GuestLocale::OutputIterator, bool, GuestLocale::IosBase*, TCharacter, long double);
    const auto put = Export<Function>(export_name);
    for (const TVtable* vtable : {&base, &derived}) {
        for (const bool international : {false, true}) {
            const int expected = vtable == &derived ? kDerived : 0;
            GuestLocale::Facet facet{&vtable->facet, 1, 0};
            GuestLocale::IosBase stream{};
            const long double units = -(1.0L + 0x1p-60L) * 0x1p40L;
            const int calls = g_call.calls;
            const GuestLocale::OutputIterator result = put(&facet, GuestLocale::OutputIterator{international, kBuffer}, international, &stream, fill, units);
            Require(g_call.calls == calls + 1 && g_call.slot == expected, "put(long double) calls the long double do_put slot of the facet's own vtable once");
            Require(g_call.self == &facet && g_call.stream == &stream && g_call.international == international, "put(long double) passes the facet, intl and stream");
            Require(g_call.out.failed == international && g_call.out.buffer == kBuffer, "put(long double) passes the output iterator");
            Require(g_call.fill == static_cast<std::uint32_t>(static_cast<std::make_unsigned_t<TCharacter>>(fill)), "put(long double) passes the fill");
            Require(g_call.units == units, "put(long double) passes the units");
            Require(result.failed == false && result.buffer == kReturnedBuffer, "put(long double) returns the iterator do_put returns");
        }
    }
}

template<typename TCharacter, typename TString, typename TVtable>
void CheckPutString(const char* export_name, const TVtable& base, const TVtable& derived, TCharacter fill) {
    using Function = GuestLocale::OutputIterator (APS5_VABI*)(const GuestLocale::Facet*, GuestLocale::OutputIterator, bool, GuestLocale::IosBase*, TCharacter, const TString*);
    const auto put = Export<Function>(export_name);
    for (const TVtable* vtable : {&base, &derived}) {
        for (const bool international : {false, true}) {
            const int expected = 1 + (vtable == &derived ? kDerived : 0);
            GuestLocale::Facet facet{&vtable->facet, 1, 0};
            GuestLocale::IosBase stream{};
            alignas(16) unsigned char storage[0x30]{};
            const auto* digits = static_cast<const TString*>(static_cast<const void*>(storage));
            const int calls = g_call.calls;
            const GuestLocale::OutputIterator result = put(&facet, GuestLocale::OutputIterator{international, kBuffer}, international, &stream, fill, digits);
            Require(g_call.calls == calls + 1 && g_call.slot == expected, "put(string) calls the string do_put slot of the facet's own vtable once");
            Require(g_call.self == &facet && g_call.stream == &stream && g_call.international == international, "put(string) passes the facet, intl and stream");
            Require(g_call.out.failed == international && g_call.out.buffer == kBuffer, "put(string) passes the output iterator");
            Require(g_call.fill == static_cast<std::uint32_t>(static_cast<std::make_unsigned_t<TCharacter>>(fill)), "put(string) passes the fill");
            Require(g_call.value == digits, "put(string) passes the digits");
            Require(result.failed == true && result.buffer == kReturnedBuffer, "put(string) returns the iterator do_put returns");
        }
    }
}

struct WideTestStreambuf {
    GuestLocale::Streambuf buffer;
    std::vector<std::uint16_t> overflowed;
    int capacity;
    int overflowCalls;
};

int APS5_VABI WideTestOverflow(GuestLocale::Streambuf* self, int character) {
    auto* stream = reinterpret_cast<WideTestStreambuf*>(self);
    ++stream->overflowCalls;
    if (static_cast<int>(stream->overflowed.size()) >= stream->capacity) return -1;
    stream->overflowed.push_back(static_cast<std::uint16_t>(character));
    return character;
}

const GuestLocale::StreambufVtable g_wideStreambufVtable{{}, WideTestOverflow};

using WidePutHelper = GuestLocale::OutputIterator (APS5_VABI*)(GuestLocale::OutputIterator, const std::uint16_t*, std::size_t);
constexpr const char* kWidePutHelper = "_ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE4_PutES3_St22_String_const_iteratorISt11_String_valISt13_Simple_typesIwEEEm_nid_postfix";

void CheckWidePutHelperBuffered() {
    const auto put = Export<WidePutHelper>(kWidePutHelper);
    std::uint16_t storage[4]{};
    char* next = reinterpret_cast<char*>(storage);
    char* end = reinterpret_cast<char*>(storage + 3);
    WideTestStreambuf stream{{&g_wideStreambufVtable, {}, &next, {}, &end}, {}, 8, 0};
    const std::uint16_t source[] = {0x20ac, 0x0031, 0xffe5, 0x0032, 0x00a4};
    const GuestLocale::OutputIterator result = put(GuestLocale::OutputIterator{false, &stream.buffer}, source, 5);
    Require(!result.failed && result.buffer == &stream.buffer, "_Put returns the advanced iterator without failure");
    Require(storage[0] == 0x20ac && storage[1] == 0x0031 && storage[2] == 0xffe5 && storage[3] == 0, "_Put fills the put area element by element");
    Require(next == end, "_Put advances the put pointer to the end of the put area");
    Require(stream.overflowed.size() == 2 && stream.overflowed[0] == 0x0032 && stream.overflowed[1] == 0x00a4, "_Put hands the remaining elements to overflow in order");
}

void CheckWidePutHelperEdges() {
    const auto put = Export<WidePutHelper>(kWidePutHelper);
    char* none = nullptr;
    WideTestStreambuf stream{{&g_wideStreambufVtable, {}, &none, {}, &none}, {}, 1, 0};
    const std::uint16_t source[] = {0x0041, 0x0042, 0x0043};
    GuestLocale::OutputIterator result = put(GuestLocale::OutputIterator{false, &stream.buffer}, source, 0);
    Require(!result.failed && stream.overflowed.empty(), "_Put with a zero count writes nothing");
    result = put(GuestLocale::OutputIterator{false, &stream.buffer}, nullptr, 0);
    Require(!result.failed, "_Put accepts a null source for a zero count");
    result = put(GuestLocale::OutputIterator{false, &stream.buffer}, source, 3);
    Require(result.failed, "_Put marks the iterator failed when overflow rejects an element");
    Require(stream.overflowed.size() == 1 && stream.overflowed[0] == 0x0041, "_Put keeps the accepted prefix");
    Require(stream.overflowCalls == 2, "_Put stops calling overflow once writing fails");
    std::uint16_t untouched[2]{};
    char* failedNext = reinterpret_cast<char*>(untouched);
    char* failedEnd = reinterpret_cast<char*>(untouched + 2);
    WideTestStreambuf failedStream{{&g_wideStreambufVtable, {}, &failedNext, {}, &failedEnd}, {}, 8, 0};
    result = put(GuestLocale::OutputIterator{true, &failedStream.buffer}, source, 3);
    Require(result.failed && untouched[0] == 0 && untouched[1] == 0 && failedNext == reinterpret_cast<char*>(untouched) && failedStream.overflowCalls == 0, "_Put does not write through an already failed iterator");
    result = put(GuestLocale::OutputIterator{false, nullptr}, source, 2);
    Require(result.failed && result.buffer == nullptr, "_Put marks an iterator without a stream buffer failed");
    std::uint16_t singleSlotStorage[2]{};
    char* validSlot = reinterpret_cast<char*>(singleSlotStorage);
    char* nullSlot = nullptr;
    WideTestStreambuf nullEndValue{{&g_wideStreambufVtable, {}, &validSlot, {}, &nullSlot}, {}, 2, 0};
    result = put(GuestLocale::OutputIterator{false, &nullEndValue.buffer}, source, 1);
    Require(!result.failed && nullEndValue.overflowCalls == 1 && nullEndValue.overflowed.size() == 1 && nullEndValue.overflowed[0] == 0x0041,
            "_Put falls back to overflow when only putEnd holds null");
    WideTestStreambuf nullNextValue{{&g_wideStreambufVtable, {}, &nullSlot, {}, &validSlot}, {}, 2, 0};
    result = put(GuestLocale::OutputIterator{false, &nullNextValue.buffer}, source, 1);
    Require(!result.failed && nullNextValue.overflowCalls == 1 && nullNextValue.overflowed.size() == 1 && nullNextValue.overflowed[0] == 0x0041,
            "_Put falls back to overflow when only putNext holds null");
    bool threw = false;
    try {
        put(GuestLocale::OutputIterator{false, &stream.buffer}, nullptr, 1);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "_Put rejects a null source with a nonzero count");
    bool unreadable = false;
    try {
        put(GuestLocale::OutputIterator{false, &stream.buffer}, reinterpret_cast<const std::uint16_t*>(std::uintptr_t{0x10}), 1);
    } catch (const std::invalid_argument&) {
        unreadable = true;
    }
    Require(unreadable, "_Put rejects an unreadable source");
}

void CheckWideFacetLifecycle(GuestLocale::Facet& facet, std::uint32_t references) {
    Require(facet.vtable != nullptr && facet.references == references && facet.reserved == 0, "constructor installs the vtable and reference count");
    facet.vtable->retain(&facet);
    Require(facet.references == references + 1, "retain increments the reference count");
    Require(facet.vtable->release(&facet) == nullptr && facet.references == references, "release decrements without handing the facet back");
    facet.vtable->destroy(&facet);
}

void CheckWideMoneyGetConstruction() {
    using Constructor = void (APS5_VABI*)(GuestLocale::Facet*, std::size_t);
    using Getcat = std::size_t (APS5_VABI*)(GuestLocale::Facet**, const GuestLocale::Implementation* const*);
    const auto construct = Export<Constructor>("_ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix");
    const auto getcat = Export<Getcat>("_ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix");
    GuestLocale::Facet facet{&g_testFacet, 9, 7};
    construct(&facet, 3);
    CheckWideFacetLifecycle(facet, 3);
    const auto* vtable = reinterpret_cast<const GuestLocale::WideMoneyGetVtable*>(facet.vtable);
    Require(vtable->getLongDouble != nullptr && vtable->getString != nullptr, "money_get<wchar_t> vtable has both do_get slots");
    Require(getcat(nullptr, nullptr) == 3, "_Getcat reports the monetary category without a facet slot");
    GuestLocale::Facet existing{&g_testFacet, 1, 0};
    GuestLocale::Facet* slot = &existing;
    Require(getcat(&slot, nullptr) == 3 && slot == &existing, "_Getcat keeps an already constructed facet");
    slot = nullptr;
    Require(getcat(&slot, nullptr) == 3 && slot != nullptr, "_Getcat constructs a facet into an empty slot");
    Require(slot->vtable == facet.vtable && slot->references == 0, "_Getcat constructs the facet with a zero reference count");
    slot->vtable->deleteObject(slot);
    {
        bool threwInvalid = false;
        try {
            getcat(reinterpret_cast<GuestLocale::Facet**>(std::uintptr_t{0x10}), nullptr);
        } catch (const std::invalid_argument&) {
            threwInvalid = true;
        }
        Require(threwInvalid, "_Getcat rejects an unreadable facet slot");
    }
    bool threw = false;
    try {
        construct(nullptr, 0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "money_get<wchar_t> constructor rejects a null object");
}

void CheckWideMoneyPutConstruction() {
    using Constructor = void (APS5_VABI*)(GuestLocale::Facet*, const GuestLocale::LocinfoStorage*, std::size_t);
    const auto construct = Export<Constructor>("_ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_postfix");
    GuestLocale::LocinfoStorage info{};
    GuestLocale::Facet facet{&g_testFacet, 9, 7};
    construct(&facet, &info, 5);
    CheckWideFacetLifecycle(facet, 5);
    const auto* vtable = reinterpret_cast<const GuestLocale::WideMoneyPutVtable*>(facet.vtable);
    Require(vtable->putLongDouble != nullptr && vtable->putString != nullptr, "money_put<wchar_t> vtable has both do_put slots");
    auto* allocated = static_cast<GuestLocale::Facet*>(_Znwm_nid_postfix(sizeof(GuestLocale::Facet)));
    construct(allocated, &info, 0);
    Require(allocated->vtable->release(allocated) == nullptr, "release of an unreferenced facet does not hand it back");
    allocated->references = 1;
    Require(allocated->vtable->release(allocated) == allocated, "release of the last reference hands the facet back");
    allocated->vtable->deleteObject(allocated);
    bool threwObject = false;
    try {
        construct(nullptr, &info, 0);
    } catch (const std::invalid_argument&) {
        threwObject = true;
    }
    bool threwInfo = false;
    try {
        construct(&facet, nullptr, 0);
    } catch (const std::invalid_argument&) {
        threwInfo = true;
    }
    Require(threwObject && threwInfo, "money_put<wchar_t> constructor rejects a null object or _Locinfo");
}

void CheckRemainingWideMoneyConstruction() {
    using Constructor = void (APS5_VABI*)(GuestLocale::Facet*, std::size_t);
    using LocinfoConstructor = void (APS5_VABI*)(GuestLocale::Facet*, const GuestLocale::LocinfoStorage*, std::size_t);
    using Getcat = std::size_t (APS5_VABI*)(GuestLocale::Facet**, const GuestLocale::Implementation* const*);
    using Rep = GuestLocale::OutputIterator (APS5_VABI*)(GuestLocale::OutputIterator, std::uint16_t, std::size_t);
    const std::string get = "_ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE";
    const std::string put = "_ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE";
    GuestLocale::LocinfoStorage info{};
    GuestLocale::Facet reference{&g_testFacet, 0, 0};
    Export<Constructor>((get + "C2Em_nid_postfix").c_str())(&reference, 0);
    const GuestLocale::FacetVtable* const getVtable = reference.vtable;
    Export<LocinfoConstructor>((put + "C2ERKSt8_Locinfom_nid_postfix").c_str())(&reference, &info, 0);
    const GuestLocale::FacetVtable* const putVtable = reference.vtable;
    Require(getVtable != putVtable, "money_get and money_put have their own vtables");

    for (const std::string& name : {get + "C1Em", put + "C1Em", put + "C2Em"}) {
        const auto construct = Export<Constructor>((name + "_nid_postfix").c_str());
        GuestLocale::Facet facet{&g_testFacet, 9, 7};
        construct(&facet, 3);
        Require(facet.vtable == (name.starts_with(get) ? getVtable : putVtable), "the default constructor installs the vtable of its family");
        CheckWideFacetLifecycle(facet, 3);
        bool threw = false;
        try {
            construct(nullptr, 0);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Require(threw, "the default constructor rejects a null object");
    }
    for (const std::string& name : {get + "C1ERKSt8_Locinfom", get + "C2ERKSt8_Locinfom", put + "C1ERKSt8_Locinfom"}) {
        const auto construct = Export<LocinfoConstructor>((name + "_nid_postfix").c_str());
        GuestLocale::Facet facet{&g_testFacet, 9, 7};
        construct(&facet, &info, 4);
        Require(facet.vtable == (name.starts_with(get) ? getVtable : putVtable), "the _Locinfo constructor installs the vtable of its family");
        CheckWideFacetLifecycle(facet, 4);
        int rejected = 0;
        try {
            construct(nullptr, &info, 0);
        } catch (const std::invalid_argument&) {
            ++rejected;
        }
        try {
            construct(&facet, nullptr, 0);
        } catch (const std::invalid_argument&) {
            ++rejected;
        }
        Require(rejected == 2, "the _Locinfo constructor rejects a null object or _Locinfo");
    }

    const auto getcat = Export<Getcat>((put + "7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix").c_str());
    Require(getcat(nullptr, nullptr) == 3, "money_put _Getcat reports the monetary category");
    GuestLocale::Facet existing{&g_testFacet, 1, 0};
    GuestLocale::Facet* slot = &existing;
    Require(getcat(&slot, nullptr) == 3 && slot == &existing, "money_put _Getcat keeps a facet");
    slot = nullptr;
    Require(getcat(&slot, nullptr) == 3 && slot != nullptr && slot->references == 0, "money_put _Getcat constructs a facet");
    GuestLocale::Facet built{&g_testFacet, 0, 0};
    Export<Constructor>((put + "C1Em_nid_postfix").c_str())(&built, 0);
    Require(slot->vtable == built.vtable && slot->vtable == putVtable, "money_put _Getcat and the constructor install the same vtable");
    slot->vtable->deleteObject(slot);

    const auto rep = Export<Rep>((put + "4_RepES3_wm_nid_postfix").c_str());
    GuestLocale::OutputIterator failed = rep(GuestLocale::OutputIterator{}, u'x', 0);
    Require(!failed.failed, "_Rep with count 0 writes nothing");
    failed = rep(GuestLocale::OutputIterator{}, u'x', 3);
    Require(failed.failed, "_Rep fails the iterator without a stream buffer");
    std::uint16_t area[4]{};
    char* next = reinterpret_cast<char*>(area);
    char* end = reinterpret_cast<char*>(area + 2);
    WideTestStreambuf stream{{&g_wideStreambufVtable, {}, &next, {}, &end}, {}, 8, 0};
    const GuestLocale::OutputIterator written = rep(GuestLocale::OutputIterator{false, &stream.buffer}, 0x20ac, 3);
    Require(!written.failed && area[0] == 0x20ac && area[1] == 0x20ac && area[2] == 0 && stream.overflowed.size() == 1 && stream.overflowed[0] == 0x20ac, "_Rep writes the element count times");
}

class WritablePagePair {
    unsigned char* allocation = nullptr;
    std::size_t page = 0;

public:
    WritablePagePair() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        page = info.dwPageSize;
        allocation = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(allocation != nullptr, "writable page pair");
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0, "page size");
        page = static_cast<std::size_t>(size);
        allocation = static_cast<unsigned char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(allocation != MAP_FAILED, "writable page pair");
#endif
        std::memset(allocation, 0xa5, page * 2);
    }
    ~WritablePagePair() {
#ifdef _WIN32
        Require(VirtualFree(allocation, 0, MEM_RELEASE) != 0, "writable page pair release");
#else
        Require(munmap(allocation, page * 2) == 0, "writable page pair release");
#endif
    }
    WritablePagePair(const WritablePagePair&) = delete;
    WritablePagePair& operator=(const WritablePagePair&) = delete;
    unsigned char* Straddle() { return allocation + page - sizeof(GuestLocale::Facet) / 2; }
};

template<typename TCall>
void RequireGuestFault(TCall call, const char* name, const char* message) {
    try {
        call();
    } catch (const GuestFaultError& error) {
        const std::string text = error.what();
        Require(text.find(name) != std::string::npos, message);
        Require(text.find("called with an input the console module faults on") != std::string::npos, message);
        return;
    }
    Require(false, message);
}

void CheckWideMoneyConstructorPointers() {
    using Constructor = void (APS5_VABI*)(GuestLocale::Facet*, std::size_t);
    using LocinfoConstructor = void (APS5_VABI*)(GuestLocale::Facet*, const GuestLocale::LocinfoStorage*, std::size_t);
    struct RefsCase {
        const char* symbol;
        const char* name;
    };
    struct LocinfoCase {
        const char* symbol;
        const char* name;
    };
    const RefsCase refsCases[] = {
        {"_ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC1Em_nid_postfix", "_ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC1Em_nid_postfix"},
        {"_ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix", "_ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix"},
        {"_ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC1Em_nid_postfix", "_ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC1Em_nid_postfix"},
        {"_ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix", "_ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix"},
    };
    const LocinfoCase locinfoCases[] = {
        {"_ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_postfix", "_ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_postfix"},
        {"_ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_postfix", "_ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_postfix"},
        {"_ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_postfix", "_ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_postfix"},
        {"_ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_postfix", "_ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_postfix"},
    };
    const GuestLocale::LocinfoStorage info{};
    auto* unmapped = reinterpret_cast<GuestLocale::Facet*>(std::uintptr_t{0x10});

    for (const RefsCase& entry : refsCases) {
        const auto construct = Export<Constructor>(entry.symbol);
        bool threw = false;
        try {
            construct(nullptr, 0);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Require(threw, "wide money refs constructor rejects a null object");
        RequireGuestFault([&] { construct(unmapped, 1); }, entry.name, "wide money refs constructor faults on an unmapped object");
        GuardedBuffer pages;
        auto* object = pages.Front<GuestLocale::Facet>();
        std::memset(object, 0xa5, sizeof(*object));
        construct(object, 3);
        Require(object->vtable != nullptr && object->references == 3 && object->reserved == 0, "wide money refs constructor writes a mapped object");
        std::memset(object, 0xa5, sizeof(*object));
        pages.ReadOnly();
        unsigned char before[sizeof(GuestLocale::Facet)];
        std::memcpy(before, object, sizeof(before));
        RequireGuestFault([&] { construct(object, 1); }, entry.name, "wide money refs constructor faults on a read-only object");
        Require(std::memcmp(before, object, sizeof(before)) == 0, "wide money refs constructor leaves a read-only object intact");
        GuardedBuffer straddlePages;
        auto* straddling = reinterpret_cast<GuestLocale::Facet*>(straddlePages.At<unsigned char>(sizeof(GuestLocale::Facet) / 2));
        std::memset(straddling, 0xa5, sizeof(GuestLocale::Facet) / 2);
        unsigned char straddlingBefore[sizeof(GuestLocale::Facet) / 2];
        std::memcpy(straddlingBefore, straddling, sizeof(straddlingBefore));
        RequireGuestFault([&] { construct(straddling, 1); }, entry.name, "wide money refs constructor faults on a page-straddling object");
        Require(std::memcmp(straddlingBefore, straddling, sizeof(straddlingBefore)) == 0, "wide money refs constructor leaves a straddling object intact");
        WritablePagePair writable;
        auto* split = reinterpret_cast<GuestLocale::Facet*>(writable.Straddle());
        std::memset(split, 0xa5, sizeof(*split));
        construct(split, 3);
        Require(split->vtable != nullptr && split->references == 3 && split->reserved == 0, "wide money refs constructor writes a page-straddling mapped object");
    }

    for (const LocinfoCase& entry : locinfoCases) {
        const auto construct = Export<LocinfoConstructor>(entry.symbol);
        bool threw = false;
        try {
            construct(nullptr, &info, 0);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Require(threw, "wide money _Locinfo constructor rejects a null object");
        RequireGuestFault([&] { construct(unmapped, &info, 1); }, entry.name, "wide money _Locinfo constructor faults on an unmapped object");
        GuardedBuffer pages;
        auto* object = pages.Front<GuestLocale::Facet>();
        std::memset(object, 0xa5, sizeof(*object));
        construct(object, &info, 4);
        Require(object->vtable != nullptr && object->references == 4 && object->reserved == 0, "wide money _Locinfo constructor writes a mapped object");
        std::memset(object, 0xa5, sizeof(*object));
        pages.ReadOnly();
        unsigned char before[sizeof(GuestLocale::Facet)];
        std::memcpy(before, object, sizeof(before));
        RequireGuestFault([&] { construct(object, &info, 1); }, entry.name, "wide money _Locinfo constructor faults on a read-only object");
        Require(std::memcmp(before, object, sizeof(before)) == 0, "wide money _Locinfo constructor leaves a read-only object intact");
        GuardedBuffer straddlePages;
        auto* straddling = reinterpret_cast<GuestLocale::Facet*>(straddlePages.At<unsigned char>(sizeof(GuestLocale::Facet) / 2));
        std::memset(straddling, 0xa5, sizeof(GuestLocale::Facet) / 2);
        unsigned char straddlingBefore[sizeof(GuestLocale::Facet) / 2];
        std::memcpy(straddlingBefore, straddling, sizeof(straddlingBefore));
        RequireGuestFault([&] { construct(straddling, &info, 1); }, entry.name, "wide money _Locinfo constructor faults on a page-straddling object");
        Require(std::memcmp(straddlingBefore, straddling, sizeof(straddlingBefore)) == 0, "wide money _Locinfo constructor leaves a straddling object intact");
        WritablePagePair writable;
        auto* split = reinterpret_cast<GuestLocale::Facet*>(writable.Straddle());
        std::memset(split, 0xa5, sizeof(*split));
        construct(split, &info, 4);
        Require(split->vtable != nullptr && split->references == 4 && split->reserved == 0, "wide money _Locinfo constructor writes a page-straddling mapped object");
    }
}

}

int main(int argc, char** argv) {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
    Require(argc == 2, "expected the libSceLibcInternal path");
#ifdef _WIN32
    g_library = LoadLibraryW(ArgumentPath(argv, 1).c_str());
#else
    g_library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
#endif
    Require(g_library != nullptr, "load libSceLibcInternal");
    const std::array<void*, 10> api{
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());

    CheckGet<long double>("_ZNKSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE3getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix", 0, g_charGet, g_charGetDerived);
    CheckGet<GuestLocale::String>("2fxdcyt5tGs_nid_no_patch_cut", 1, g_charGet, g_charGetDerived);
    CheckGet<long double>("_ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE3getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix", 0, g_wideGet, g_wideGetDerived);
    CheckGet<void>("_ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE3getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE_nid_postfix", 1, g_wideGet, g_wideGetDerived);
    CheckPutLongDouble<char>("_ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE3putES3_bRSt8ios_basece_nid_postfix", g_charPut, g_charPutDerived, '*');
    CheckPutString<char, GuestLocale::String>("_ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE3putES3_bRSt8ios_basecRKSs_nid_postfix", g_charPut, g_charPutDerived, static_cast<char>(0xa4));
    CheckPutLongDouble<std::uint16_t>("_ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE3putES3_bRSt8ios_basewe_nid_postfix", g_widePut, g_widePutDerived, 0x20ac);
    CheckPutString<std::uint16_t, void>("_ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE3putES3_bRSt8ios_basewRKSbIwS2_SaIwEE_nid_postfix", g_widePut, g_widePutDerived, 0xffe5);

    CheckWidePutHelperBuffered();
    CheckWidePutHelperEdges();
    CheckWideMoneyGetConstruction();
    CheckWideMoneyPutConstruction();
    CheckRemainingWideMoneyConstruction();
    CheckWideMoneyConstructorPointers();

    std::puts("libc internal money_get and money_put checks passed");
    return 0;
}
