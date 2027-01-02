#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "tests/CommandLineArgument.hpp"
#include "tests/GuardedBuffer.hpp"
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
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

extern "C" {
extern GuestLocale::Implementation* _ZSt21_sceLibcClassicLocale_nid_postfix;
}

namespace {

constexpr int kOk = 0;
constexpr int kNoconv = 3;
constexpr std::uint64_t kStateSentinel = 0x1122334455667788ULL;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libc internal codecvt char: %s\n", message);
    std::abort();
}

void* g_lastFreed = nullptr;
std::size_t g_freeCount = 0;
#ifdef _WIN32
HMODULE g_library = nullptr;
#else
void* g_library = nullptr;
#endif

template<typename TFunction>
TFunction ResolveExport(const char* symbol) {
#ifdef _WIN32
    auto* address = reinterpret_cast<void*>(GetProcAddress(g_library, symbol));
#else
    void* address = dlsym(g_library, symbol);
#endif
    Require(address != nullptr, "missing exported symbol");
    return reinterpret_cast<TFunction>(address);
}

void APS5_VABI Destroy(GuestLocale::Facet*) {}
void APS5_VABI Retain(GuestLocale::Facet*) {}
GuestLocale::Facet* APS5_VABI Release(GuestLocale::Facet*) { return nullptr; }
void* APS5_VABI TestHeapAllocate(std::size_t bytes) { return std::malloc(bytes); }
void APS5_VABI TestHeapFree(void* pointer) {
    g_lastFreed = pointer;
    ++g_freeCount;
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

int APS5_VABI One(const GuestLocale::Facet*) { return 1; }

struct Calls {
    int in = 0;
    int out = 0;
    int unshift = 0;
    int length = 0;
    GuestLocale::Facet* self = nullptr;
    std::uint64_t* state = nullptr;
};

Calls g_calls;

void Record(GuestLocale::Facet* self, std::uint64_t* state) {
    g_calls.self = self;
    g_calls.state = state;
}

int APS5_VABI OverrideIn(GuestLocale::Facet* self, std::uint64_t* state, const char*, const char* last1, const char** next1, char*, char* last2, char** next2) {
    Record(self, state);
    ++g_calls.in;
    *next1 = last1;
    *next2 = last2;
    return 41;
}

int APS5_VABI OverrideOut(GuestLocale::Facet* self, std::uint64_t* state, const char*, const char* last1, const char** next1, char*, char* last2, char** next2) {
    Record(self, state);
    ++g_calls.out;
    *next1 = last1;
    *next2 = last2;
    return 42;
}

int APS5_VABI OverrideUnshift(GuestLocale::Facet* self, std::uint64_t* state, char*, char* last2, char** next2) {
    Record(self, state);
    ++g_calls.unshift;
    *next2 = last2;
    return 43;
}

std::size_t APS5_VABI OverrideLength(GuestLocale::Facet* self, std::uint64_t* state, const char*, const char*, std::size_t count) {
    Record(self, state);
    ++g_calls.length;
    return count + 0x100000000ULL;
}

const GuestLocale::CodecvtVtable g_internalVtable{
    {Destroy, Destroy, Retain, Release},
    _ZNKSt7codecvtIcc9_MbstatetE16do_always_noconvEv_nid_postfix,
    One,
    One,
    _ZNKSt7codecvtIcc9_MbstatetE5do_inERS0_PKcS4_RS4_PcS6_RS6__nid_postfix,
    _ZNKSt7codecvtIcc9_MbstatetE6do_outERS0_PKcS4_RS4_PcS6_RS6__nid_postfix,
    _ZNKSt7codecvtIcc9_MbstatetE10do_unshiftERS0_PcS3_RS3__nid_postfix,
    sceLibcInternalCodecvtCharDoLength_nid_no_patch};

const GuestLocale::CodecvtVtable g_overrideVtable{
    {Destroy, Destroy, Retain, Release},
    _ZNKSt7codecvtIcc9_MbstatetE16do_always_noconvEv_nid_postfix,
    One,
    One,
    OverrideIn,
    OverrideOut,
    OverrideUnshift,
    OverrideLength};

using Conversion = int (APS5_VABI*)(GuestLocale::Facet*, std::uint64_t*, const char*, const char*, const char**, char*, char*, char**);
using Unshift = int (APS5_VABI*)(GuestLocale::Facet*, std::uint64_t*, char*, char*, char**);
using Length = std::size_t (APS5_VABI*)(GuestLocale::Facet*, std::uint64_t*, const char*, const char*, std::size_t);

void CheckConversion(Conversion convert, GuestLocale::Facet* facet, const char* message) {
    const char source[] = "codecvt";
    char target[8] = {'t', 'a', 'r', 'g', 'e', 't', '!', '\0'};
    const char* next1 = nullptr;
    char* next2 = nullptr;
    std::uint64_t state = kStateSentinel;
    Require(convert(facet, &state, source, source + 7, &next1, target, target + 8, &next2) == kNoconv, message);
    Require(next1 == source && next2 == target, "a noconv conversion leaves both next pointers at the range starts");
    Require(state == kStateSentinel, "a noconv conversion leaves the state alone");
    Require(target[0] == 't' && target[6] == '!' && target[7] == '\0', "a noconv conversion writes nothing");
    next1 = source + 3;
    next2 = target + 3;
    Require(convert(facet, &state, source + 2, source + 2, &next1, target + 5, target + 5, &next2) == kNoconv, "an empty range is noconv");
    Require(next1 == source + 2 && next2 == target + 5, "an empty range still stores both next pointers");
}

void CheckUnshift(Unshift unshift, GuestLocale::Facet* facet) {
    char target[4] = {'a', 'b', 'c', 'd'};
    char* next2 = nullptr;
    std::uint64_t state = kStateSentinel;
    Require(unshift(facet, &state, target + 1, target + 4, &next2) == kOk, "unshift returns ok");
    Require(next2 == target + 1, "unshift stores the start of the output range");
    Require(state == kStateSentinel, "unshift leaves the state alone");
    Require(target[0] == 'a' && target[1] == 'b' && target[2] == 'c' && target[3] == 'd', "unshift writes nothing");
}

std::uintptr_t g_expectedHostWriteAddress = 0;
std::size_t g_expectedHostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == sizeof(void*)) ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

template<typename TCall>
void RequireRejected(TCall call, const char* message) {
    *__error_nid_postfix() = 71;
    try {
        call();
    } catch (const std::invalid_argument&) {
        Require(*__error_nid_postfix() == 71, message);
        return;
    }
    Require(false, message);
}

void CheckGuestPointers(Conversion convert, Unshift unshift) {
    const ScopedHostWriteHook hostWriteHook;
    const char source[] = "codecvt";
    char target[4] = {};
    const char* next1 = nullptr;
    char* next2 = nullptr;
    std::uint64_t state = kStateSentinel;
    auto** unmappedNext1 = reinterpret_cast<const char**>(std::uintptr_t{0x10});
    auto** unmappedNext2 = reinterpret_cast<char**>(std::uintptr_t{0x10});
    g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(unmappedNext1);
    g_expectedHostWriteHits = 0;
    RequireRejected([&] { convert(nullptr, &state, source, source + 7, unmappedNext1, target, target + 4, &next2); }, "a conversion rejects an unwritable next1");
    Require(g_expectedHostWriteHits == 1, "unwritable next1 check opens HostWrite");
    Require(next2 == nullptr, "a rejected next1 leaves next2 alone");
    g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(unmappedNext2);
    g_expectedHostWriteHits = 0;
    RequireRejected([&] { convert(nullptr, &state, source, source + 7, &next1, target, target + 4, unmappedNext2); }, "a conversion rejects an unwritable next2");
    Require(g_expectedHostWriteHits == 1, "unwritable next2 check opens HostWrite");
    Require(next1 == nullptr, "a rejected next2 leaves next1 alone");
    RequireRejected([&] { unshift(nullptr, &state, target, target + 4, unmappedNext2); }, "unshift rejects an unwritable next2");
    errno = EBUSY;
    Require(convert(nullptr, &state, source, source + 7, &next1, target, target + 4, &next2) == kNoconv, "conversion succeeds under HostWrite hook");
    Require(errno == EBUSY, "conversion preserves host errno");
    Require(state == kStateSentinel, "rejected calls leave the state alone");
}

void CheckLength(Length length, GuestLocale::Facet* facet) {
    const char source[16] = {};
    std::uint64_t state = kStateSentinel;
    Require(length(facet, &state, source, source + 16, 5) == 5, "length is the count when the range is longer");
    Require(length(facet, &state, source, source + 16, 16) == 16, "length is the range when it equals the count");
    Require(length(facet, &state, source, source + 16, 17) == 16, "length is the range when the count is longer");
    Require(length(facet, &state, source + 4, source + 4, 9) == 0, "length of an empty range is 0");
    Require(length(facet, &state, source, source + 16, 0) == 0, "length for a count of 0 is 0");
    Require(length(facet, &state, source, source + 16, ~std::size_t{0}) == 16, "length takes the whole 64-bit count");
    Require(state == kStateSentinel, "length leaves the state alone");
}

void CheckVirtuals() {
    GuestLocale::Facet facet{&g_internalVtable.facet, 0, 0};
    Require(_ZNKSt7codecvtIcc9_MbstatetE16do_always_noconvEv_nid_postfix(&facet), "do_always_noconv is true");
    Require(_ZNKSt7codecvtIcc9_MbstatetE16do_always_noconvEv_nid_postfix(nullptr), "do_always_noconv ignores the facet");
    CheckConversion(_ZNKSt7codecvtIcc9_MbstatetE5do_inERS0_PKcS4_RS4_PcS6_RS6__nid_postfix, nullptr, "do_in returns noconv");
    CheckConversion(_ZNKSt7codecvtIcc9_MbstatetE6do_outERS0_PKcS4_RS4_PcS6_RS6__nid_postfix, nullptr, "do_out returns noconv");
    CheckUnshift(_ZNKSt7codecvtIcc9_MbstatetE10do_unshiftERS0_PcS3_RS3__nid_postfix, nullptr);
    CheckGuestPointers(_ZNKSt7codecvtIcc9_MbstatetE5do_inERS0_PKcS4_RS4_PcS6_RS6__nid_postfix, _ZNKSt7codecvtIcc9_MbstatetE10do_unshiftERS0_PcS3_RS3__nid_postfix);
    CheckGuestPointers(_ZNKSt7codecvtIcc9_MbstatetE6do_outERS0_PKcS4_RS4_PcS6_RS6__nid_postfix, _ZNKSt7codecvtIcc9_MbstatetE10do_unshiftERS0_PcS3_RS3__nid_postfix);
    CheckLength(sceLibcInternalCodecvtCharDoLength_nid_no_patch, nullptr);
}

void CheckMembers(GuestLocale::Facet* facet) {
    CheckConversion(_ZNKSt7codecvtIcc9_MbstatetE2inERS0_PKcS4_RS4_PcS6_RS6__nid_postfix, facet, "in returns noconv");
    CheckConversion(_ZNKSt7codecvtIcc9_MbstatetE3outERS0_PKcS4_RS4_PcS6_RS6__nid_postfix, facet, "out returns noconv");
    CheckUnshift(_ZNKSt7codecvtIcc9_MbstatetE7unshiftERS0_PcS3_RS3__nid_postfix, facet);
    CheckLength(_ZNKSt7codecvtIcc9_MbstatetE6lengthERS0_PKcS4_m_nid_postfix, facet);
}

void CheckLibcFacet() {
    const GuestLocale::Implementation* locale = _ZSt21_sceLibcClassicLocale_nid_postfix;
    GuestLocale::Facet* facet = nullptr;
    Require(_ZNSt7codecvtIcc9_MbstatetE7_GetcatEPPKNSt6locale5facetEPKS2__nid_postfix(&facet, &locale) == 2 && facet != nullptr, "libc builds its codecvt facet");
    const auto* vtable = reinterpret_cast<const GuestLocale::CodecvtVtable*>(facet->vtable);
    Require(vtable->alwaysNoconv(facet) == _ZNKSt7codecvtIcc9_MbstatetE16do_always_noconvEv_nid_postfix(facet), "do_always_noconv matches the libc facet");
    CheckConversion(vtable->in, facet, "the libc facet do_in returns noconv");
    CheckConversion(vtable->out, facet, "the libc facet do_out returns noconv");
    CheckUnshift(vtable->unshift, facet);
    CheckLength(vtable->length, facet);
    CheckMembers(facet);
    facet->vtable->deleteObject(facet);
}

void CheckDispatch() {
    GuestLocale::Facet facet{&g_overrideVtable.facet, 0, 0};
    const char source[4] = {};
    char target[4] = {};
    const char* next1 = nullptr;
    char* next2 = nullptr;
    std::uint64_t state = kStateSentinel;
    Require(_ZNKSt7codecvtIcc9_MbstatetE2inERS0_PKcS4_RS4_PcS6_RS6__nid_postfix(&facet, &state, source, source + 4, &next1, target, target + 4, &next2) == 41, "in returns what the object's do_in returns");
    Require(g_calls.in == 1 && g_calls.self == &facet && g_calls.state == &state, "in passes the facet and the state to do_in");
    Require(next1 == source + 4 && next2 == target + 4, "in passes both ranges and next pointers to do_in");
    next1 = nullptr;
    next2 = nullptr;
    g_calls.self = nullptr;
    Require(_ZNKSt7codecvtIcc9_MbstatetE3outERS0_PKcS4_RS4_PcS6_RS6__nid_postfix(&facet, &state, source, source + 3, &next1, target, target + 2, &next2) == 42, "out returns what the object's do_out returns");
    Require(g_calls.out == 1 && g_calls.self == &facet && g_calls.state == &state, "out passes the facet and the state to do_out");
    Require(next1 == source + 3 && next2 == target + 2, "out passes both ranges and next pointers to do_out");
    next2 = nullptr;
    g_calls.self = nullptr;
    Require(_ZNKSt7codecvtIcc9_MbstatetE7unshiftERS0_PcS3_RS3__nid_postfix(&facet, &state, target, target + 1, &next2) == 43, "unshift returns what the object's do_unshift returns");
    Require(g_calls.unshift == 1 && g_calls.self == &facet && g_calls.state == &state, "unshift passes the facet and the state to do_unshift");
    Require(next2 == target + 1, "unshift passes the range and the next pointer to do_unshift");
    g_calls.self = nullptr;
    Require(_ZNKSt7codecvtIcc9_MbstatetE6lengthERS0_PKcS4_m_nid_postfix(&facet, &state, source, source + 4, 7) == 0x100000007ULL, "length returns the whole 64-bit result of the object's do_length");
    Require(g_calls.length == 1 && g_calls.self == &facet && g_calls.state == &state, "length passes the facet and the state to do_length");
    Require(g_calls.in == 1 && g_calls.out == 1 && g_calls.unshift == 1, "each member calls only its own virtual");
}

using RefsCtor = void (APS5_VABI*)(GuestLocale::Facet*, std::size_t);
using LocinfoCtor = void (APS5_VABI*)(GuestLocale::Facet*, const GuestLocale::LocinfoStorage*, std::size_t);
using DeletingDtor = void (APS5_VABI*)(GuestLocale::Facet*);

void VerifyConstructedFacet(GuestLocale::Facet* facet, std::size_t refs) {
    const auto* expectedVtable = reinterpret_cast<const GuestLocale::FacetVtable*>(&_ZTVSt7codecvtIcc9_MbstatetE_nid_postfix[2]);
    Require(facet->vtable == expectedVtable, "constructor installs the codecvt<char, char> vtable");
    Require(facet->references == static_cast<std::uint32_t>(refs), "constructor stores the low 32 bits of refs");
    Require(facet->reserved == static_cast<std::uint32_t>(static_cast<std::uint64_t>(refs) >> 32), "constructor stores the high 32 bits of refs");
    const auto* vtable = reinterpret_cast<const GuestLocale::CodecvtVtable*>(facet->vtable);
    Require(vtable->alwaysNoconv(facet), "constructed facet reports always_noconv");
    CheckConversion(vtable->in, facet, "constructed facet do_in returns noconv");
    CheckConversion(vtable->out, facet, "constructed facet do_out returns noconv");
    CheckUnshift(vtable->unshift, facet);
    CheckLength(vtable->length, facet);
    CheckMembers(facet);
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

void CheckConstructorGuestPointers() {
    struct RefsCase {
        RefsCtor construct;
        const char* name;
    };
    struct LocinfoCase {
        LocinfoCtor construct;
        const char* name;
    };
    const RefsCase refsCases[] = {
        {_ZNSt7codecvtIcc9_MbstatetEC1Em_nid_postfix, "_ZNSt7codecvtIcc9_MbstatetEC1Em_nid_postfix"},
        {_ZNSt7codecvtIcc9_MbstatetEC2Em_nid_postfix, "_ZNSt7codecvtIcc9_MbstatetEC2Em_nid_postfix"},
    };
    const LocinfoCase locinfoCases[] = {
        {_ZNSt7codecvtIcc9_MbstatetEC1ERKSt8_Locinfom_nid_postfix, "_ZNSt7codecvtIcc9_MbstatetEC1ERKSt8_Locinfom_nid_postfix"},
        {_ZNSt7codecvtIcc9_MbstatetEC2ERKSt8_Locinfom_nid_postfix, "_ZNSt7codecvtIcc9_MbstatetEC2ERKSt8_Locinfom_nid_postfix"},
    };
    const std::size_t largeRefs = (std::size_t{0x12345678u} << 32) | 7u;
    const GuestLocale::LocinfoStorage locinfo{};
    auto* unmapped = reinterpret_cast<GuestLocale::Facet*>(std::uintptr_t{0x10});

    for (const RefsCase& entry : refsCases) {
        RequireRejected([&] { entry.construct(nullptr, 0); }, "refs ctor rejects null self");
        RequireGuestFault([&] { entry.construct(unmapped, 1); }, entry.name, "refs ctor faults on an unmapped object");
        GuardedBuffer pages;
        auto* object = pages.Front<GuestLocale::Facet>();
        std::memset(object, 0xa5, sizeof(*object));
        entry.construct(object, largeRefs);
        VerifyConstructedFacet(object, largeRefs);
        std::memset(object, 0xa5, sizeof(*object));
        pages.ReadOnly();
        unsigned char before[sizeof(GuestLocale::Facet)];
        std::memcpy(before, object, sizeof(before));
        RequireGuestFault([&] { entry.construct(object, 1); }, entry.name, "refs ctor faults on a read-only object");
        Require(std::memcmp(before, object, sizeof(before)) == 0, "refs ctor leaves a read-only object intact");
        GuardedBuffer straddlePages;
        auto* straddling = reinterpret_cast<GuestLocale::Facet*>(straddlePages.At<unsigned char>(sizeof(GuestLocale::Facet) / 2));
        std::memset(straddling, 0xa5, sizeof(GuestLocale::Facet) / 2);
        unsigned char straddlingBefore[sizeof(GuestLocale::Facet) / 2];
        std::memcpy(straddlingBefore, straddling, sizeof(straddlingBefore));
        RequireGuestFault([&] { entry.construct(straddling, 1); }, entry.name, "refs ctor faults on a page-straddling object");
        Require(std::memcmp(straddlingBefore, straddling, sizeof(straddlingBefore)) == 0, "refs ctor leaves a straddling object intact");
        WritablePagePair writable;
        auto* split = reinterpret_cast<GuestLocale::Facet*>(writable.Straddle());
        std::memset(split, 0xa5, sizeof(*split));
        entry.construct(split, largeRefs);
        VerifyConstructedFacet(split, largeRefs);
    }

    for (const LocinfoCase& entry : locinfoCases) {
        RequireRejected([&] { entry.construct(nullptr, &locinfo, 0); }, "locinfo ctor rejects null self");
        RequireGuestFault([&] { entry.construct(unmapped, &locinfo, 1); }, entry.name, "locinfo ctor faults on an unmapped object");
        GuardedBuffer pages;
        auto* object = pages.Front<GuestLocale::Facet>();
        std::memset(object, 0xa5, sizeof(*object));
        entry.construct(object, &locinfo, largeRefs);
        VerifyConstructedFacet(object, largeRefs);
        std::memset(object, 0xa5, sizeof(*object));
        pages.ReadOnly();
        unsigned char before[sizeof(GuestLocale::Facet)];
        std::memcpy(before, object, sizeof(before));
        RequireGuestFault([&] { entry.construct(object, &locinfo, 1); }, entry.name, "locinfo ctor faults on a read-only object");
        Require(std::memcmp(before, object, sizeof(before)) == 0, "locinfo ctor leaves a read-only object intact");
        GuardedBuffer straddlePages;
        auto* straddling = reinterpret_cast<GuestLocale::Facet*>(straddlePages.At<unsigned char>(sizeof(GuestLocale::Facet) / 2));
        std::memset(straddling, 0xa5, sizeof(GuestLocale::Facet) / 2);
        unsigned char straddlingBefore[sizeof(GuestLocale::Facet) / 2];
        std::memcpy(straddlingBefore, straddling, sizeof(straddlingBefore));
        RequireGuestFault([&] { entry.construct(straddling, &locinfo, 1); }, entry.name, "locinfo ctor faults on a page-straddling object");
        Require(std::memcmp(straddlingBefore, straddling, sizeof(straddlingBefore)) == 0, "locinfo ctor leaves a straddling object intact");
        WritablePagePair writable;
        auto* split = reinterpret_cast<GuestLocale::Facet*>(writable.Straddle());
        std::memset(split, 0xa5, sizeof(*split));
        entry.construct(split, &locinfo, largeRefs);
        VerifyConstructedFacet(split, largeRefs);
    }
}

void CheckConstructorsAndDestructor(bool hasLibrary) {
    const std::size_t largeRefs = (std::size_t{0x12345678u} << 32) | 7u;
    const GuestLocale::LocinfoStorage locinfo{};

    for (const RefsCtor ctor : {_ZNSt7codecvtIcc9_MbstatetEC1Em_nid_postfix, _ZNSt7codecvtIcc9_MbstatetEC2Em_nid_postfix}) {
        GuestLocale::Facet facet{};
        ctor(&facet, largeRefs);
        VerifyConstructedFacet(&facet, largeRefs);
        RequireRejected([&] { ctor(nullptr, 0); }, "refs ctor rejects null self");
    }

    for (const LocinfoCtor ctor : {_ZNSt7codecvtIcc9_MbstatetEC1ERKSt8_Locinfom_nid_postfix, _ZNSt7codecvtIcc9_MbstatetEC2ERKSt8_Locinfom_nid_postfix}) {
        GuestLocale::Facet facet{};
        ctor(&facet, &locinfo, largeRefs);
        VerifyConstructedFacet(&facet, largeRefs);
        RequireRejected([&] { ctor(nullptr, &locinfo, 0); }, "locinfo ctor rejects null self");
        RequireRejected([&] { ctor(&facet, nullptr, 0); }, "locinfo ctor rejects null _Locinfo");
    }

    {
        auto* heapFacet = static_cast<GuestLocale::Facet*>(_Znwm_nid_postfix(sizeof(GuestLocale::Facet)));
        _ZNSt7codecvtIcc9_MbstatetEC1Em_nid_postfix(heapFacet, 1);
        const std::size_t beforeFrees = g_freeCount;
        g_lastFreed = nullptr;
        _ZNSt7codecvtIcc9_MbstatetED0Ev_nid_postfix(heapFacet);
        Require(g_freeCount == beforeFrees + 1 && g_lastFreed == heapFacet, "D0 deleting destructor frees the facet");
        RequireRejected([] { _ZNSt7codecvtIcc9_MbstatetED0Ev_nid_postfix(nullptr); }, "D0 rejects null self");
    }

    if (hasLibrary) {
        const auto nidC1Refs = ResolveExport<RefsCtor>("_ZNSt7codecvtIcc9_MbstatetEC1Em_nid_postfix");
        const auto nidC2Refs = ResolveExport<RefsCtor>("_ZNSt7codecvtIcc9_MbstatetEC2Em_nid_postfix");
        const auto nidC1Loc = ResolveExport<LocinfoCtor>("_ZNSt7codecvtIcc9_MbstatetEC1ERKSt8_Locinfom_nid_postfix");
        const auto nidC2Loc = ResolveExport<LocinfoCtor>("_ZNSt7codecvtIcc9_MbstatetEC2ERKSt8_Locinfom_nid_postfix");
        const auto nidD0 = ResolveExport<DeletingDtor>("_ZNSt7codecvtIcc9_MbstatetED0Ev_nid_postfix");

        for (const RefsCtor ctor : {nidC1Refs, nidC2Refs}) {
            auto* heapFacet = static_cast<GuestLocale::Facet*>(_Znwm_nid_postfix(sizeof(GuestLocale::Facet)));
            ctor(heapFacet, 3);
            VerifyConstructedFacet(heapFacet, 3);
            const std::size_t beforeFrees = g_freeCount;
            g_lastFreed = nullptr;
            nidD0(heapFacet);
            Require(g_freeCount == beforeFrees + 1 && g_lastFreed == heapFacet, "NID D0 frees NID-constructed facet");
        }

        for (const LocinfoCtor ctor : {nidC1Loc, nidC2Loc}) {
            GuestLocale::Facet facet{};
            ctor(&facet, &locinfo, 5);
            VerifyConstructedFacet(&facet, 5);
        }
    }
}

}

int main(int argc, char** argv) {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
    bool hasLibrary = false;
    if (argc >= 2) {
#ifdef _WIN32
        g_library = LoadLibraryW(ArgumentPath(argv, 1).c_str());
#else
        g_library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
#endif
        Require(g_library != nullptr, "load libSceLibcInternal");
        hasLibrary = true;
    }
    RegisterHeap();
    CheckVirtuals();
    GuestLocale::Facet facet{&g_internalVtable.facet, 0, 0};
    CheckMembers(&facet);
    CheckLibcFacet();
    CheckDispatch();
    CheckConstructorsAndDestructor(hasLibrary);
    CheckConstructorGuestPointers();
    std::puts("libc internal codecvt char passed");
    return 0;
}
