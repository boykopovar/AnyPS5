#include "prx/libSceJson2/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace SceJson2;

namespace {

struct Parameter {
    void* allocator;
    void* context;
    std::size_t bufferSize;
    std::int32_t mode;
    std::uint32_t reserved[3];
};

void Require(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "libSceJson2 String guest pointer test failed at line %d\n", line);
    std::abort();
}

#define CHECK(cond) Require((cond), __LINE__)

template<typename TCall>
void ExpectThrow(TCall&& call, int line) {
    bool threw = false;
    try {
        call();
    } catch (const GuestFaultError&) {
        threw = true;
    }
    Require(threw, line);
}

#define CHECK_THROWS(expr) ExpectThrow([&] { expr; }, __LINE__)

struct Trace {
    std::map<void*, std::size_t> live;
};

void SetPageWritable(void* page, std::size_t size, bool writable) {
#ifdef _WIN32
    DWORD oldProtect = 0;
    CHECK(VirtualProtect(page, size, writable ? PAGE_READWRITE : PAGE_READONLY, &oldProtect) != 0);
#else
    CHECK(mprotect(page, size, writable ? (PROT_READ | PROT_WRITE) : PROT_READ) == 0);
#endif
}

void* APS5_VABI TrackAllocate(void*, std::size_t bytes, void* context) {
    auto& trace = *static_cast<Trace*>(context);
    void* memory = std::malloc(bytes);
    CHECK(memory != nullptr);
    std::memset(memory, 0, bytes);
    trace.live.emplace(memory, bytes);
    return memory;
}

void APS5_VABI TrackFree(void*, void* memory, void* context) {
    if (!memory) return;
    auto& trace = *static_cast<Trace*>(context);
    CHECK(trace.live.erase(memory) == 1);
    std::free(memory);
}

void APS5_VABI TrackNotify(void*, int, std::size_t, void*) {}

void* const Vtable[] = {
    nullptr,
    nullptr,
    reinterpret_cast<void*>(&TrackAllocate),
    reinterpret_cast<void*>(&TrackFree),
    reinterpret_cast<void*>(&TrackNotify),
};

struct Allocator {
    void* const* vtable = Vtable;
};

struct GuardPages {
    std::byte* base = nullptr;
    std::size_t pageSize = 0;

    GuardPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        base = static_cast<std::byte*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        CHECK(base != nullptr);
        DWORD oldProtect = 0;
        CHECK(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
        CHECK(VirtualProtect(base + pageSize * 2, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        CHECK(mapped != MAP_FAILED);
        base = static_cast<std::byte*>(mapped);
        CHECK(mprotect(base + pageSize, pageSize, PROT_NONE) == 0);
        CHECK(mprotect(base + pageSize * 2, pageSize, PROT_READ) == 0);
#endif
    }

    ~GuardPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 3);
#endif
    }

    std::byte* NoAccess() const { return base + pageSize; }
    std::byte* Straddle() const { return base + pageSize - 4; }
    std::byte* ReadOnly() const { return base + pageSize * 2; }
};

}

int main() {
    Trace trace;
    Allocator allocator;
    Parameter parameter{&allocator, &trace, 16384, 2, {}};
    alignas(8) std::byte initializer[64]{};
    _ZN3sce4Json11InitializerC1Ev(initializer);
    CHECK(_ZN3sce4Json11Initializer10initializeEPKNS0_14InitParameter2E(initializer, reinterpret_cast<const InitParameter2*>(&parameter)) == 0);

    GuardPages pages;
    auto* badString = reinterpret_cast<String*>(pages.NoAccess());
    auto* straddleString = reinterpret_cast<String*>(pages.Straddle());
    auto* roString = reinterpret_cast<String*>(pages.ReadOnly());

    const auto baseline = trace.live.size();

    CHECK_THROWS(_ZN3sce4Json6StringC1Ev(nullptr));
    CHECK_THROWS(_ZN3sce4Json6StringC1Ev(badString));
    CHECK_THROWS(_ZN3sce4Json6StringC1Ev(straddleString));
    CHECK_THROWS(_ZN3sce4Json6StringC1Ev(roString));
    CHECK_THROWS(_ZN3sce4Json6StringC2Ev(badString));
    CHECK(trace.live.size() == baseline);

    String valid{};
    _ZN3sce4Json6StringC1EPKc(&valid, "hello");
    CHECK(std::strcmp(_ZNK3sce4Json6String5c_strEv(&valid), "hello") == 0);
    CHECK(_ZNK3sce4Json6String6lengthEv(&valid) == 5);

    String other{};
    _ZN3sce4Json6StringC1EPKc(&other, "world");

    String binary{};
    _ZN3sce4Json6StringC1Ev(&binary);
    const char leadingNul[]{0, 'x'};
    CHECK(_ZN3sce4Json6String6appendEPKcm(&binary, leadingNul, sizeof(leadingNul)) == &binary);
    CHECK(_ZNK3sce4Json6String6lengthEv(&binary) == 2);
    String binaryCopy{};
    _ZN3sce4Json6StringC1ERKS1_(&binaryCopy, &binary);
    CHECK(_ZNK3sce4Json6String6lengthEv(&binaryCopy) == 2);
    CHECK(_ZNK3sce4Json6String2atEm(&binaryCopy, 0) == 0);
    CHECK(_ZNK3sce4Json6String2atEm(&binaryCopy, 1) == 'x');
    _ZN3sce4Json6StringD1Ev(&binaryCopy);
    _ZN3sce4Json6StringD1Ev(&binary);

    const auto afterValid = trace.live.size();

    CHECK_THROWS(_ZN3sce4Json6StringC1EPKc(badString, "x"));
    CHECK_THROWS(_ZN3sce4Json6StringC1EPKc(roString, "x"));
    CHECK_THROWS(_ZN3sce4Json6StringC1ERKS1_(badString, &valid));
    CHECK_THROWS(_ZN3sce4Json6StringC1ERKS1_(roString, &valid));
    String unused{};
    CHECK_THROWS(_ZN3sce4Json6StringC1ERKS1_(&unused, badString));
    CHECK_THROWS(_ZN3sce4Json6StringC1ERKS1_(&unused, straddleString));
    CHECK_THROWS(_ZN3sce4Json6StringD1Ev(badString));
    CHECK_THROWS(_ZN3sce4Json6StringD1Ev(roString));
    CHECK_THROWS(_ZN3sce4Json6StringD2Ev(badString));
    CHECK_THROWS(_ZN3sce4Json6StringaSERKS1_(badString, &valid));
    CHECK(_ZN3sce4Json6StringaSERKS1_(roString, &valid) == roString);
    CHECK_THROWS(_ZN3sce4Json6StringaSERKS1_(&valid, badString));
    CHECK_THROWS(_ZNK3sce4Json6String5c_strEv(badString));
    CHECK_THROWS(_ZNK3sce4Json6String5c_strEv(straddleString));
    CHECK_THROWS(_ZNK3sce4Json6String5emptyEv(badString));
    CHECK_THROWS(_ZNK3sce4Json6String6lengthEv(badString));
    CHECK_THROWS(_ZNK3sce4Json6String4sizeEv(badString));
    CHECK_THROWS(_ZNK3sce4Json6String8capacityEv(badString));
    CHECK_THROWS(_ZNK3sce4Json6StringeqEPKc(badString, "hello"));
    CHECK_THROWS(_ZNK3sce4Json6StringeqERKS1_(badString, &other));
    CHECK_THROWS(_ZNK3sce4Json6StringeqERKS1_(&valid, badString));
    CHECK_THROWS(_ZN3sce4Json6String5clearEv(badString));
    _ZN3sce4Json6String5clearEv(roString);
    CHECK_THROWS(_ZN3sce4Json6String6resizeEm(badString, 2));
    _ZN3sce4Json6String6resizeEm(roString, 2);
    CHECK_THROWS(_ZN3sce4Json6String7reserveEm(badString, 16));
    _ZN3sce4Json6String7reserveEm(roString, 16);
    CHECK_THROWS(_ZN3sce4Json6String6appendERKS1_(badString, &other));
    CHECK(_ZN3sce4Json6String6appendERKS1_(roString, &other) == roString);
    CHECK_THROWS(_ZN3sce4Json6String6appendERKS1_(&valid, badString));
    CHECK_THROWS(_ZN3sce4Json6String6appendEPKc(badString, "x"));
    CHECK(_ZN3sce4Json6String6appendEPKc(roString, "x") == roString);
    CHECK_THROWS(_ZN3sce4Json6String6appendEPKcm(badString, "x", 1));
    CHECK(_ZN3sce4Json6String6appendEPKcm(roString, "x", 1) == roString);
    CHECK_THROWS(_ZN3sce4Json6StringpLEPKc(badString, "x"));
    CHECK_THROWS(_ZN3sce4Json6StringpLEh(badString, 'x'));
    CHECK(_ZN3sce4Json6StringpLEh(roString, 'x') == roString);
    String substrOut{};
    CHECK_THROWS(_ZNK3sce4Json6String6substrEmm(badString, &valid, 0, 1));
    CHECK_THROWS(_ZNK3sce4Json6String6substrEmm(&substrOut, badString, 0, 1));
    CHECK_THROWS(_ZNK3sce4Json6String6substrEmm(roString, &valid, 0, 1));
    CHECK_THROWS(_ZNK3sce4Json6String2atEm(badString, 0));
    CHECK_THROWS(_ZNK3sce4Json6String4findEPKcm(badString, "h", 0));
    CHECK_THROWS(_ZNK3sce4Json6String4findEPKcmm(badString, "h", 0, 1));
    CHECK_THROWS(_ZNK3sce4Json6String4findERKS1_m(badString, &other, 0));
    CHECK_THROWS(_ZNK3sce4Json6String4findERKS1_m(&valid, badString, 0));
    CHECK_THROWS(_ZNK3sce4Json6String5rfindEPKcm(badString, "h", 0));
    CHECK_THROWS(_ZNK3sce4Json6String5rfindEPKcmm(badString, "h", 0, 1));
    CHECK_THROWS(_ZNK3sce4Json6String5rfindERKS1_m(badString, &other, 0));
    CHECK_THROWS(_ZNK3sce4Json6String5rfindERKS1_m(&valid, badString, 0));
    CHECK_THROWS(_ZNK3sce4Json6String4findEcm(badString, 'h', 0));
    CHECK_THROWS(_ZNK3sce4Json6String5rfindEcm(badString, 'h', 0));
    CHECK_THROWS(_ZNK3sce4Json6String7compareEPKc(badString, "hello"));
    CHECK_THROWS(_ZNK3sce4Json6String7compareERKS1_(badString, &other));
    CHECK_THROWS(_ZNK3sce4Json6String7compareERKS1_(&valid, badString));
    CHECK(trace.live.size() == afterValid);

    String corrupt{reinterpret_cast<Text*>(pages.NoAccess())};
    CHECK_THROWS(_ZNK3sce4Json6String5c_strEv(&corrupt));
    CHECK_THROWS(_ZNK3sce4Json6String6lengthEv(&corrupt));
    CHECK_THROWS(_ZN3sce4Json6String5clearEv(&corrupt));
    CHECK_THROWS(_ZN3sce4Json6StringD1Ev(&corrupt));

    auto* roValue = reinterpret_cast<String*>(pages.ReadOnly());
    SetPageWritable(pages.ReadOnly(), pages.pageSize, true);
    _ZN3sce4Json6StringC1EPKc(roValue, "keep");
    SetPageWritable(pages.ReadOnly(), pages.pageSize, false);
    CHECK(std::strcmp(_ZNK3sce4Json6String5c_strEv(roValue), "keep") == 0);
    CHECK(_ZNK3sce4Json6String6lengthEv(roValue) == 4);
    _ZN3sce4Json6String5clearEv(roValue);
    CHECK(_ZNK3sce4Json6String6lengthEv(roValue) == 0);
    CHECK(_ZN3sce4Json6String6appendEPKc(roValue, "x") == roValue);
    CHECK(std::strcmp(_ZNK3sce4Json6String5c_strEv(roValue), "x") == 0);
    CHECK_THROWS(_ZN3sce4Json6StringD1Ev(roValue));
    SetPageWritable(pages.ReadOnly(), pages.pageSize, true);
    _ZN3sce4Json6StringD1Ev(roValue);

#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t pageSize = info.dwPageSize;
    auto* span = static_cast<char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    CHECK(span != nullptr);
    std::memset(span, 'a', pageSize * 3);
    span[pageSize * 2] = 0;
    DWORD oldProtect = 0;
    CHECK(VirtualProtect(span + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
    const std::size_t pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* span = static_cast<char*>(mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    CHECK(span != MAP_FAILED);
    std::memset(span, 'a', pageSize * 3);
    span[pageSize * 2] = 0;
    CHECK(mprotect(span + pageSize, pageSize, PROT_NONE) == 0);
#endif
    Text holeText{span, static_cast<std::uint32_t>(pageSize * 2), static_cast<std::uint32_t>(pageSize * 2 + 1), 0};
    String hole{&holeText};
    CHECK(_ZNK3sce4Json6String6lengthEv(&hole) == pageSize * 2);
    CHECK_THROWS(_ZNK3sce4Json6String2atEm(&hole, pageSize));
    CHECK_THROWS(_ZNK3sce4Json6String4findEcm(&hole, 'a', 0));
    CHECK_THROWS(_ZNK3sce4Json6String7compareEPKc(&hole, "a"));
#ifdef _WIN32
    VirtualFree(span, 0, MEM_RELEASE);
#else
    munmap(span, pageSize * 3);
#endif

#ifdef _WIN32
    auto* charPage = static_cast<char*>(VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    auto* textPage = static_cast<Text*>(VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    CHECK(charPage != nullptr && textPage != nullptr);
#else
    auto* charPage = static_cast<char*>(mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    auto* textPage = static_cast<Text*>(mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    CHECK(charPage != MAP_FAILED && textPage != MAP_FAILED);
#endif
    charPage[0] = 'a';
    charPage[1] = 'b';
    charPage[2] = 0;
    textPage->characters = charPage;
    textPage->length = 2;
    textPage->capacity = 3;
    textPage->reserved = 0;
    String mutated{textPage};
#ifdef _WIN32
    DWORD mutationProtect = 0;
    CHECK(VirtualProtect(charPage, pageSize, PAGE_READONLY, &mutationProtect) != 0);
#else
    CHECK(mprotect(charPage, pageSize, PROT_READ) == 0);
#endif
    CHECK(_ZNK3sce4Json6String2atEm(&mutated, 0) == 'a');
    CHECK_THROWS(_ZN3sce4Json6String6resizeEm(&mutated, 1));
#ifdef _WIN32
    CHECK(VirtualProtect(charPage, pageSize, PAGE_READWRITE, &mutationProtect) != 0);
    CHECK(VirtualProtect(textPage, pageSize, PAGE_READONLY, &mutationProtect) != 0);
#else
    CHECK(mprotect(charPage, pageSize, PROT_READ | PROT_WRITE) == 0);
    CHECK(mprotect(textPage, pageSize, PROT_READ) == 0);
#endif
    CHECK(_ZNK3sce4Json6String6lengthEv(&mutated) == 2);
    CHECK_THROWS(_ZN3sce4Json6String6resizeEm(&mutated, 1));
    CHECK(charPage[0] == 'a');
    CHECK(charPage[1] == 'b');
    CHECK(charPage[2] == 0);
    CHECK(textPage->length == 2);
    CHECK_THROWS(_ZN3sce4Json6String5clearEv(&mutated));
    CHECK_THROWS(_ZN3sce4Json6String6appendEPKc(&mutated, "c"));
#ifdef _WIN32
    CHECK(VirtualProtect(textPage, pageSize, PAGE_READWRITE, &mutationProtect) != 0);
    VirtualFree(charPage, 0, MEM_RELEASE);
    VirtualFree(textPage, 0, MEM_RELEASE);
#else
    CHECK(mprotect(textPage, pageSize, PROT_READ | PROT_WRITE) == 0);
    munmap(charPage, pageSize);
    munmap(textPage, pageSize);
#endif

#ifdef _WIN32
    auto* growSpan = static_cast<std::byte*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    CHECK(growSpan != nullptr);
#else
    auto* growSpan = static_cast<std::byte*>(mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    CHECK(growSpan != MAP_FAILED);
#endif
    String donor{};
    _ZN3sce4Json6StringC1EPKc(&donor, "hello");
    auto* straddlingText = reinterpret_cast<Text*>(growSpan + pageSize - offsetof(Text, reserved));
    const Text snapshot = *donor.text;
    *straddlingText = snapshot;
    Text* const ownedText = donor.text;
    donor.text = nullptr;
#ifdef _WIN32
    DWORD growProtect = 0;
    CHECK(VirtualProtect(growSpan + pageSize, pageSize, PAGE_READONLY, &growProtect) != 0);
#else
    CHECK(mprotect(growSpan + pageSize, pageSize, PROT_READ) == 0);
#endif
    String growTarget{straddlingText};
    const auto beforeGrow = trace.live.size();
    CHECK_THROWS(_ZN3sce4Json6String7reserveEm(&growTarget, 64));
    CHECK_THROWS(_ZN3sce4Json6String5clearEv(&growTarget));
    CHECK(trace.live.size() == beforeGrow);
#ifdef _WIN32
    CHECK(VirtualProtect(growSpan + pageSize, pageSize, PAGE_READWRITE, &growProtect) != 0);
#else
    CHECK(mprotect(growSpan + pageSize, pageSize, PROT_READ | PROT_WRITE) == 0);
#endif
    CHECK(straddlingText->characters == snapshot.characters);
    CHECK(straddlingText->length == snapshot.length);
    CHECK(straddlingText->capacity == snapshot.capacity);
    CHECK(std::strcmp(straddlingText->characters, "hello") == 0);
    _ZN3sce4Json6String5clearEv(&growTarget);
    _ZN3sce4Json4FreeEPv(ownedText);
#ifdef _WIN32
    VirtualFree(growSpan, 0, MEM_RELEASE);
#else
    munmap(growSpan, pageSize * 2);
#endif

    CHECK(std::strcmp(_ZNK3sce4Json6String5c_strEv(&valid), "hello") == 0);
    CHECK(_ZN3sce4Json6StringaSERKS1_(&valid, &valid) == &valid);
    _ZN3sce4Json6String6appendEPKc(&valid, "!");
    CHECK(std::strcmp(_ZNK3sce4Json6String5c_strEv(&valid), "hello!") == 0);

    _ZN3sce4Json6StringD1Ev(&other);
    _ZN3sce4Json6StringD1Ev(&valid);
    CHECK(_ZN3sce4Json11Initializer9terminateEv(initializer) == 0);
    _ZN3sce4Json11InitializerD1Ev(initializer);
    CHECK(trace.live.empty());
    return 0;
}
