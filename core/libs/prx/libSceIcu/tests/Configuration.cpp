#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/Api.hpp"
#include "unicode/putil.h"
#include <atomic>
#include <cstddef>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <source_location>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::int32_t Unsupported = 16;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "ICU configuration check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction>
void RequireThrows(TAction action) {
    try { action(); } catch (const std::exception&) { return; }
    Require(false);
}

void Locking() {
    int marker = 0;
    for (std::int32_t incoming : {0, -128, -124, -1}) {
        auto status = incoming;
        u_setMutexFunctions_nid_postfix(&marker, nullptr, nullptr, nullptr, nullptr, &status);
        Require(status == Unsupported);
        status = incoming;
        u_setMutexFunctions_nid_postfix(&marker, &marker, &marker, &marker, &marker, &status);
        Require(status == Unsupported);
        status = incoming;
        u_setAtomicIncDecFunctions_nid_postfix(&marker, nullptr, nullptr, &status);
        Require(status == Unsupported);
        status = incoming;
        u_setAtomicIncDecFunctions_nid_postfix(nullptr, &marker, &marker, &status);
        Require(status == Unsupported);
    }
    for (std::int32_t incoming : {1, 7, 10, 15, 16, 27}) {
        auto status = incoming;
        u_setMutexFunctions_nid_postfix(&marker, &marker, &marker, &marker, &marker, &status);
        Require(status == incoming);
        u_setAtomicIncDecFunctions_nid_postfix(&marker, &marker, &marker, &status);
        Require(status == incoming);
    }
    RequireThrows([&] { u_setMutexFunctions_nid_postfix(&marker, nullptr, nullptr, nullptr, nullptr, nullptr); });
    RequireThrows([&] { u_setAtomicIncDecFunctions_nid_postfix(&marker, nullptr, nullptr, nullptr); });
}

void* APS5_VABI Allocate_nid_no_patch(const void*, std::size_t) { return nullptr; }
void* APS5_VABI Reallocate_nid_no_patch(const void*, void*, std::size_t) { return nullptr; }
void APS5_VABI Release_nid_no_patch(const void*, void*) {}

void Memory() {
    int marker = 0;
    for (std::int32_t incoming : {0, -124, -1}) {
        auto status = incoming;
        u_setMemoryFunctions_nid_postfix(&marker, Allocate_nid_no_patch, Reallocate_nid_no_patch, Release_nid_no_patch, &status);
        Require(status == incoming);
        status = incoming;
        u_setMemoryFunctions_nid_postfix(nullptr, Allocate_nid_no_patch, Reallocate_nid_no_patch, Release_nid_no_patch, &status);
        Require(status == incoming);
    }
    for (int missing = 0; missing < 8; ++missing) {
        std::int32_t status = 0;
        u_setMemoryFunctions_nid_postfix(&marker, missing & 1 ? nullptr : Allocate_nid_no_patch, missing & 2 ? nullptr : Reallocate_nid_no_patch,
                                         missing & 4 ? nullptr : Release_nid_no_patch, &status);
        Require(status == (missing ? 1 : 0));
    }
    std::int32_t status = -124;
    u_setMemoryFunctions_nid_postfix(&marker, nullptr, nullptr, nullptr, &status);
    Require(status == 1);
    for (std::int32_t incoming : {1, 7, 16}) {
        status = incoming;
        u_setMemoryFunctions_nid_postfix(&marker, nullptr, nullptr, nullptr, &status);
        Require(status == incoming);
    }
    RequireThrows([&] { u_setMemoryFunctions_nid_postfix(&marker, Allocate_nid_no_patch, Reallocate_nid_no_patch, Release_nid_no_patch, nullptr); });

    std::vector<std::thread> threads;
    std::vector<std::int32_t> results(8, 99);
    for (std::size_t index = 0; index < results.size(); ++index) {
        threads.emplace_back([&, index] {
            std::int32_t local = 0;
            for (int round = 0; round < 1000; ++round) {
                local = 0;
                u_setMemoryFunctions_nid_postfix(&marker, Allocate_nid_no_patch, Reallocate_nid_no_patch, Release_nid_no_patch, &local);
                if (local != 0) break;
            }
            results[index] = local;
        });
    }
    for (auto& thread : threads) thread.join();
    for (auto value : results) Require(value == 0);
}

void DataDirectory() {
    Require(std::string(u_getDataDirectory_nid_postfix()) == "");
    u_setDataDirectory_nid_postfix("/app0/icu");
    Require(std::string(u_getDataDirectory_nid_postfix()) == "/app0/icu");
    u_setDataDirectory_nid_postfix(nullptr);
    Require(std::string(u_getDataDirectory_nid_postfix()) == "");
    u_setDataDirectory_nid_postfix("/data");
    u_setDataDirectory_nid_postfix("");
    Require(std::string(u_getDataDirectory_nid_postfix()) == "");

    char buffer[] = "/first/path";
    u_setDataDirectory_nid_postfix(buffer);
    buffer[1] = 'X';
    Require(std::string(u_getDataDirectory_nid_postfix()) == "/first/path");
    Require(u_getDataDirectory_nid_postfix() == u_getDataDirectory_nid_postfix());
    u_setDataDirectory_nid_postfix("C:\\icu\\data/mixed");
    Require(std::string(u_getDataDirectory_nid_postfix()) == "C:\\icu\\data/mixed");
    u_setDataDirectory_nid_postfix(std::string(5000, 'd').c_str());
    Require(std::string(u_getDataDirectory_nid_postfix()) == std::string(5000, 'd'));

    std::vector<std::thread> threads;
    for (int index = 0; index < 8; ++index) {
        threads.emplace_back([index] {
            const std::string value = "/thread/" + std::to_string(index);
            for (int round = 0; round < 500; ++round) u_setDataDirectory_nid_postfix(value.c_str());
        });
    }
    for (auto& thread : threads) thread.join();
    const std::string final = u_getDataDirectory_nid_postfix();
    Require(final.size() == 9 && final.starts_with("/thread/") && final[8] >= '0' && final[8] < '8');
    u_setDataDirectory_nid_postfix(nullptr);
}

void TimeZoneDirectory() {
    std::int32_t status = 0;
    Require(std::string(u_getTimeZoneFilesDirectory_nid_postfix(&status)) == "" && status == 0);
    u_setTimeZoneFilesDirectory_nid_postfix("/app0/tz", &status);
    Require(status == 0 && std::string(u_getTimeZoneFilesDirectory_nid_postfix(&status)) == "/app0/tz" && status == 0);

    status = 7;
    Require(std::string(u_getTimeZoneFilesDirectory_nid_postfix(&status)) == "" && status == 7);
    u_setTimeZoneFilesDirectory_nid_postfix("/other", &status);
    Require(status == 7);
    status = 0;
    Require(std::string(u_getTimeZoneFilesDirectory_nid_postfix(&status)) == "/app0/tz");

    status = -124;
    Require(std::string(u_getTimeZoneFilesDirectory_nid_postfix(&status)) == "/app0/tz" && status == -124);
    u_setTimeZoneFilesDirectory_nid_postfix("/warn", &status);
    Require(status == -124);
    status = 0;
    Require(std::string(u_getTimeZoneFilesDirectory_nid_postfix(&status)) == "/warn");

    u_setTimeZoneFilesDirectory_nid_postfix(nullptr, &status);
    Require(status == 0 && std::string(u_getTimeZoneFilesDirectory_nid_postfix(&status)) == "");
    u_setTimeZoneFilesDirectory_nid_postfix("/warn", &status);
    status = -124;
    u_setTimeZoneFilesDirectory_nid_postfix(nullptr, &status);
    Require(status == -124 && std::string(u_getTimeZoneFilesDirectory_nid_postfix(&status)) == "");
    status = 0;

    UErrorCode bundled = U_ZERO_ERROR;
    u_setTimeZoneFilesDirectory("bundled", &bundled);
    Require(bundled == U_ZERO_ERROR && std::string(u_getTimeZoneFilesDirectory(&bundled)) == "bundled");
    u_setTimeZoneFilesDirectory(nullptr, &bundled);
    Require(bundled == U_ZERO_ERROR && std::string(u_getTimeZoneFilesDirectory(&bundled)) == "");

    u_setTimeZoneFilesDirectory_nid_postfix("/first", &status);
    u_setTimeZoneFilesDirectory_nid_postfix("", &status);
    Require(status == 0 && std::string(u_getTimeZoneFilesDirectory_nid_postfix(&status)) == "");

    char buffer[] = "/copy/me";
    u_setTimeZoneFilesDirectory_nid_postfix(buffer, &status);
    buffer[1] = 'X';
    Require(std::string(u_getTimeZoneFilesDirectory_nid_postfix(&status)) == "/copy/me");
    u_setTimeZoneFilesDirectory_nid_postfix("C:\\tz/mixed", &status);
    Require(std::string(u_getTimeZoneFilesDirectory_nid_postfix(&status)) == "C:\\tz/mixed");
    Require(std::string(u_getDataDirectory_nid_postfix()) == "");
    u_setDataDirectory_nid_postfix("/data");
    Require(std::string(u_getTimeZoneFilesDirectory_nid_postfix(&status)) == "C:\\tz/mixed");
    u_setDataDirectory_nid_postfix(nullptr);

    std::vector<std::thread> threads;
    for (int index = 0; index < 8; ++index) {
        threads.emplace_back([index] {
            const std::string value = "/zone/" + std::to_string(index);
            std::int32_t local = 0;
            for (int round = 0; round < 500; ++round) u_setTimeZoneFilesDirectory_nid_postfix(value.c_str(), &local);
            Require(local == 0);
        });
    }
    for (auto& thread : threads) thread.join();
    const std::string final = u_getTimeZoneFilesDirectory_nid_postfix(&status);
    Require(final.size() == 7 && final.starts_with("/zone/") && final[6] >= '0' && final[6] < '8');
    status = 0;
    u_setTimeZoneFilesDirectory_nid_postfix(nullptr, &status);

    RequireThrows([&] { u_getTimeZoneFilesDirectory_nid_postfix(nullptr); });
    RequireThrows([&] { u_setTimeZoneFilesDirectory_nid_postfix("/x", nullptr); });
}

char* GuardPages(std::size_t& pageSize) {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    pageSize = info.dwPageSize;
    auto* pages = static_cast<char*>(VirtualAlloc(nullptr, 3 * pageSize, MEM_RESERVE, PAGE_NOACCESS));
    Require(pages != nullptr && VirtualAlloc(pages, 2 * pageSize, MEM_COMMIT, PAGE_READWRITE) != nullptr);
#else
    pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* mapping = mmap(nullptr, 3 * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapping != MAP_FAILED);
    auto* pages = static_cast<char*>(mapping);
    Require(mprotect(pages + 2 * pageSize, pageSize, PROT_NONE) == 0);
#endif
    return pages;
}

void MakeReadOnly(char* page, std::size_t pageSize) {
#ifdef _WIN32
    DWORD old = 0;
    Require(VirtualProtect(page, pageSize, PAGE_READONLY, &old) != 0);
#else
    Require(mprotect(page, pageSize, PROT_READ) == 0);
#endif
}

void GuestPointers() {
    std::size_t pageSize = 0;
    char* pages = GuardPages(pageSize);
    char* readOnly = pages + pageSize;
    char* unmapped = pages + 2 * pageSize;
    std::memcpy(readOnly - 6, "/edge", 6);
    const char* edge = readOnly - 6;
    std::memcpy(unmapped - 4, "/str", 4);
    const char* straddling = unmapped - 4;
    auto* readOnlyStatus = reinterpret_cast<std::int32_t*>(readOnly);
    *readOnlyStatus = 0;
    MakeReadOnly(readOnly, pageSize);
    auto* unmappedStatus = reinterpret_cast<std::int32_t*>(unmapped);
    int marker = 0;

    RequireThrows([&] { u_setMutexFunctions_nid_postfix(&marker, nullptr, nullptr, nullptr, nullptr, unmappedStatus); });
    RequireThrows([&] { u_setAtomicIncDecFunctions_nid_postfix(&marker, nullptr, nullptr, unmappedStatus); });
    RequireThrows([&] { u_setMutexFunctions_nid_postfix(&marker, nullptr, nullptr, nullptr, nullptr, readOnlyStatus); });
    RequireThrows([&] { u_setAtomicIncDecFunctions_nid_postfix(&marker, nullptr, nullptr, readOnlyStatus); });
    Require(*readOnlyStatus == 0);

    std::int32_t status = 0;
    u_setTimeZoneFilesDirectory_nid_postfix("/keep", &status);
    Require(status == 0);
    RequireThrows([&] { u_getTimeZoneFilesDirectory_nid_postfix(unmappedStatus); });
    RequireThrows([&] { u_setTimeZoneFilesDirectory_nid_postfix("/other", unmappedStatus); });
    RequireThrows([&] { u_setTimeZoneFilesDirectory_nid_postfix(unmapped, &status); });
    RequireThrows([&] { u_setTimeZoneFilesDirectory_nid_postfix(straddling, &status); });
    Require(status == 0 && std::string(u_getTimeZoneFilesDirectory_nid_postfix(readOnlyStatus)) == "/keep");
    u_setTimeZoneFilesDirectory_nid_postfix(edge, readOnlyStatus);
    Require(*readOnlyStatus == 0 && std::string(u_getTimeZoneFilesDirectory_nid_postfix(&status)) == "/edge");
    u_setTimeZoneFilesDirectory_nid_postfix(nullptr, readOnlyStatus);
    Require(*readOnlyStatus == 0 && std::string(u_getTimeZoneFilesDirectory_nid_postfix(&status)) == "");

    u_setDataDirectory_nid_postfix("/data");
    RequireThrows([&] { u_setDataDirectory_nid_postfix(unmapped); });
    RequireThrows([&] { u_setDataDirectory_nid_postfix(straddling); });
    Require(std::string(u_getDataDirectory_nid_postfix()) == "/data");
    u_setDataDirectory_nid_postfix(edge);
    Require(std::string(u_getDataDirectory_nid_postfix()) == "/edge");
    u_setDataDirectory_nid_postfix(nullptr);
}

std::array<int, 16> calls;
std::size_t nextCall;
std::atomic<int> concurrentCalls{};

template<int Id>
std::int8_t APS5_VABI RecordCleanup() {
    Require(nextCall < calls.size());
    calls[nextCall++] = Id;
    return Id % 2;
}

std::int8_t APS5_VABI RegisterDuringCleanup() {
    Require(std::string(u_getDataDirectory_nid_postfix()) == "/app0/cleanup");
    ucln_registerCleanup_nid_postfix(1, RecordCleanup<11>);
    ucln_registerCleanup_nid_postfix(5, RecordCleanup<15>);
    return RecordCleanup<1>();
}

std::int8_t APS5_VABI CountCleanup() {
    ++concurrentCalls;
    return 0;
}

void LibraryCleanup() {
    u_cleanup_nid_postfix();
    ucln_registerCleanup_nid_postfix(7, RecordCleanup<2>);
    ucln_registerCleanup_nid_postfix(7, RecordCleanup<7>);
    ucln_registerCleanup_nid_postfix(0, RecordCleanup<0>);
    ucln_registerCleanup_nid_postfix(2, RecordCleanup<2>);
    ucln_cleanupOne_nid_postfix(2);
    ucln_cleanupOne_nid_postfix(2);
    Require(nextCall == 1 && calls[0] == 2);
    ucln_registerCleanup_nid_postfix(3, RecordCleanup<3>);
    ucln_registerCleanup_nid_postfix(3, nullptr);
    ucln_registerCleanup_nid_postfix(5, RecordCleanup<5>);
    ucln_registerCleanup_nid_postfix(1, RegisterDuringCleanup);
    ucln_registerCleanup_nid_postfix(-1, RecordCleanup<9>);
    ucln_registerCleanup_nid_postfix(8, RecordCleanup<9>);
    u_setDataDirectory_nid_postfix("/app0/cleanup");
    u_cleanup_nid_postfix();
    Require(nextCall == 5 && calls[1] == 0 && calls[2] == 1 && calls[3] == 15 && calls[4] == 7);
    Require(std::string(u_getDataDirectory_nid_postfix()).empty());
    u_cleanup_nid_postfix();
    Require(nextCall == 5);
    RequireThrows([] { ucln_cleanupOne_nid_postfix(-1); });
    RequireThrows([] { ucln_cleanupOne_nid_postfix(8); });

    ucln_registerCleanup_nid_postfix(4, CountCleanup);
    std::array<std::thread, 8> threads;
    for (auto& worker : threads) worker = std::thread([] { ucln_cleanupOne_nid_postfix(4); });
    for (auto& worker : threads) worker.join();
    Require(concurrentCalls == 1);
    ucln_registerCleanup_nid_postfix(4, CountCleanup);
    u_cleanup_nid_postfix();
    Require(concurrentCalls == 2);
}

void Cleanup() {
    std::int32_t status = 0;
    u_cleanup_nid_postfix();
    Require(std::string(u_getDataDirectory_nid_postfix()) == "");
    Require(std::string(u_getTimeZoneFilesDirectory_nid_postfix(&status)) == "" && status == 0);

    u_setDataDirectory_nid_postfix("/app0/icu");
    u_setTimeZoneFilesDirectory_nid_postfix("/app0/tz", &status);
    int marker = 0;
    u_setMemoryFunctions_nid_postfix(&marker, Allocate_nid_no_patch, Reallocate_nid_no_patch, Release_nid_no_patch, &status);
    Require(status == 0 && std::string(u_getDataDirectory_nid_postfix()) == "/app0/icu");
    u_cleanup_nid_postfix();
    Require(std::string(u_getDataDirectory_nid_postfix()) == "");
    Require(std::string(u_getTimeZoneFilesDirectory_nid_postfix(&status)) == "" && status == 0);
    u_cleanup_nid_postfix();
    u_cleanup_nid_postfix();
    Require(std::string(u_getDataDirectory_nid_postfix()) == "");

    u_setDataDirectory_nid_postfix("/again");
    u_setTimeZoneFilesDirectory_nid_postfix("/again/tz", &status);
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate_nid_no_patch, Reallocate_nid_no_patch, Release_nid_no_patch, &status);
    Require(status == 0);
    Require(std::string(u_getDataDirectory_nid_postfix()) == "/again");
    Require(std::string(u_getTimeZoneFilesDirectory_nid_postfix(&status)) == "/again/tz");
    u_cleanup_nid_postfix();

    std::vector<std::thread> threads;
    for (int index = 0; index < 4; ++index) {
        threads.emplace_back([index] {
            std::int32_t local = 0;
            for (int round = 0; round < 300; ++round) {
                if (index % 2) u_cleanup_nid_postfix();
                else u_setDataDirectory_nid_postfix("/busy");
            }
            u_getTimeZoneFilesDirectory_nid_postfix(&local);
        });
    }
    for (auto& thread : threads) thread.join();
    u_cleanup_nid_postfix();
    Require(std::string(u_getDataDirectory_nid_postfix()) == "");
}

}

struct AllocatorLog {
    int allocations = 0;
    int reallocations = 0;
    int releases = 0;
    const void* context = nullptr;
    void* lastRelease = nullptr;
    std::size_t lastSize = 0;
};

AllocatorLog g_log;
alignas(16) unsigned char g_arena[256];

void* APS5_VABI LoggingAllocate(const void* context, std::size_t size) {
    ++g_log.allocations;
    g_log.context = context;
    g_log.lastSize = size;
    return g_arena;
}

void* APS5_VABI LoggingReallocate(const void* context, void* buffer, std::size_t size) {
    ++g_log.reallocations;
    g_log.context = context;
    g_log.lastSize = size;
    return buffer;
}

void APS5_VABI LoggingRelease(const void* context, void* buffer) {
    ++g_log.releases;
    g_log.context = context;
    g_log.lastRelease = buffer;
}

void ObjectMemory() {
    int marker = 0;
    std::int32_t status = 0;
    u_cleanup_nid_postfix();
    u_setMemoryFunctions_nid_postfix(&marker, LoggingAllocate, LoggingReallocate, LoggingRelease, &status);
    Require(status == 0);
    g_log = {};
    auto* object = _ZN6icu_687UMemorynwEm_nid_postfix(sizeof(void*));
    Require(object == g_arena && g_log.lastSize == sizeof(void*) && g_log.context == &marker);
    std::memset(g_arena, 0xab, sizeof(g_arena));
    _ZN6icu_687UObjectC1Ev_nid_postfix(object);
    Require(g_arena[sizeof(void*)] == 0xab);
    struct Slots {
        void (APS5_VABI* destroy)(void*);
        void (APS5_VABI* dispose)(void*);
        const void* (APS5_VABI* classId)(const void*);
    };
    const void* addressPoint = nullptr;
    std::memcpy(&addressPoint, object, sizeof(addressPoint));
    Slots slots{};
    std::memcpy(&slots, addressPoint, sizeof(slots));
    Require(slots.classId(object) == nullptr);
    Require(_ZNK6icu_687UObject17getDynamicClassIDEv_nid_postfix(object) == nullptr);
    Require(_ZN6icu_687UMemoryaSERKS0__nid_postfix(object, &marker) == object);
    Require(std::memcmp(&addressPoint, object, sizeof(addressPoint)) == 0);
    uprv_deleteUObject_nid_postfix(object);
    Require(g_log.releases == 1 && g_log.lastRelease == object && g_log.context == &marker);
    _ZN6icu_687UMemorydlEPv_nid_postfix(nullptr);
    _ZN6icu_687UMemorydaEPv_nid_postfix(nullptr);
    auto* zero = _ZN6icu_687UMemorynaEm_nid_postfix(0);
    Require(zero == uprv_malloc_nid_postfix(0) && zero != nullptr);
    _ZN6icu_687UMemorydaEPv_nid_postfix(zero);
    Require(g_log.allocations == 1 && g_log.releases == 1);
    auto* array = _ZN6icu_687UMemorynaEm_nid_postfix(96);
    Require(array == g_arena && g_log.allocations == 2 && g_log.lastSize == 96);
    _ZN6icu_687UMemorydaEPv_nid_postfix(array);
    Require(g_log.releases == 2 && g_log.lastRelease == array);
    alignas(void*) unsigned char storage[sizeof(void*)]{};
    _ZN6icu_687UObjectC1Ev_nid_postfix(storage);
    slots.destroy(storage);
    _ZN6icu_687UObjectC1Ev_nid_postfix(storage);
    _ZN6icu_687UObjectD2Ev_nid_postfix(storage);
    Require(g_log.releases == 2);
    RequireThrows([] { _ZN6icu_687UObjectC1Ev_nid_postfix(nullptr); });
    u_cleanup_nid_postfix();
    u_setMemoryFunctions_nid_postfix(&marker, Allocate_nid_no_patch, Reallocate_nid_no_patch, Release_nid_no_patch, &status);
    Require(status == 0);
    Require(_ZN6icu_687UMemorynwEm_nid_postfix(12) == nullptr);
    Require(_ZN6icu_687UMemorynaEm_nid_postfix(24) == nullptr);
    u_cleanup_nid_postfix();
}

void UprvMemoryWithUserFunctions() {
    int marker = 0;
    std::int32_t status = 0;
    u_cleanup_nid_postfix();
    u_setMemoryFunctions_nid_postfix(&marker, LoggingAllocate, LoggingReallocate, LoggingRelease, &status);
    Require(status == 0);
    g_log = {};

    void* block = uprv_malloc_nid_postfix(40);
    Require(block == g_arena && g_log.allocations == 1 && g_log.context == &marker && g_log.lastSize == 40);

    void* zero = uprv_malloc_nid_postfix(0);
    Require(zero != nullptr && zero != g_arena && g_log.allocations == 1);

    Require(uprv_realloc_nid_postfix(block, 80) == block && g_log.reallocations == 1 && g_log.lastSize == 80);
    Require(g_log.releases == 0);

    Require(uprv_realloc_nid_postfix(block, 0) == zero && g_log.releases == 1 && g_log.lastRelease == block);

    Require(uprv_realloc_nid_postfix(zero, 24) == g_arena && g_log.allocations == 2 && g_log.lastSize == 24 && g_log.reallocations == 1);
    Require(uprv_realloc_nid_postfix(zero, 0) == zero && g_log.allocations == 2 && g_log.releases == 1);

    std::memset(g_arena, 0x55, sizeof(g_arena));
    char* copy = uprv_strdup_nid_postfix("icu");
    Require(copy == reinterpret_cast<char*>(g_arena) && std::memcmp(copy, "icu", 4) == 0 && g_log.lastSize == 4);

    std::memset(g_arena, 0x55, sizeof(g_arena));
    char* prefix = uprv_strndup_nid_postfix("abcdef", 3);
    Require(prefix == reinterpret_cast<char*>(g_arena) && std::memcmp(prefix, "abc", 4) == 0 && g_log.lastSize == 4);

    std::memset(g_arena, 0x55, sizeof(g_arena));
    char* whole = uprv_strndup_nid_postfix("abcdef", -1);
    Require(std::memcmp(whole, "abcdef", 7) == 0 && g_log.lastSize == 7);

    std::memset(g_arena, 0x55, sizeof(g_arena));
    char* longer = uprv_strndup_nid_postfix("ab", 2);
    Require(std::memcmp(longer, "ab", 3) == 0 && g_log.lastSize == 3);

    std::memset(g_arena, 0x55, sizeof(g_arena));
    char* empty = uprv_strndup_nid_postfix("abc", 0);
    Require(empty[0] == 0 && g_log.lastSize == 1);

    const auto* const unreadable = reinterpret_cast<const char*>(0x10);
    errno = 71;
    RequireThrows([&] { uprv_strdup_nid_postfix(unreadable); });
    RequireThrows([&] { uprv_strndup_nid_postfix(unreadable, 4); });
    Require(errno == 71);
    std::memset(g_arena, 0x55, sizeof(g_arena));
    char* nothing = uprv_strndup_nid_postfix(unreadable, 0);
    Require(nothing[0] == 0 && g_log.lastSize == 1);

    std::memset(g_arena, 0x55, sizeof(g_arena));
    const int before = g_log.allocations;
    auto* cleared = static_cast<unsigned char*>(uprv_calloc_nid_postfix(5, 8));
    Require(cleared == g_arena && g_log.allocations == before + 1 && g_log.lastSize == 40);
    for (std::size_t index = 0; index < 40; ++index) Require(cleared[index] == 0);
    Require(g_arena[40] == 0x55);

    Require(uprv_calloc_nid_postfix(0, 8) == zero && uprv_calloc_nid_postfix(8, 0) == zero && g_log.allocations == before + 1);
    Require(uprv_calloc_nid_postfix(2, (SIZE_MAX / 2) + 1) == zero && g_log.allocations == before + 1);

    const int releases = g_log.releases;
    g_log.context = nullptr;
    uprv_free_nid_postfix(zero);
    Require(g_log.releases == releases && g_log.context == nullptr);
    uprv_free_nid_postfix(g_arena);
    Require(g_log.releases == releases + 1 && g_log.lastRelease == g_arena && g_log.context == &marker);
    uprv_free_nid_postfix(nullptr);
    Require(g_log.releases == releases + 2 && g_log.lastRelease == nullptr);
    u_cleanup_nid_postfix();

    status = 0;
    u_setMemoryFunctions_nid_postfix(&marker, Allocate_nid_no_patch, Reallocate_nid_no_patch, Release_nid_no_patch, &status);
    Require(status == 0);
    Require(uprv_calloc_nid_postfix(4, 4) == nullptr);
    u_cleanup_nid_postfix();
}

void UprvMemoryWithDefaultHeap() {
    std::array<void*, 10> api{};
    ApplicationHeapRegister_nid_no_patch(api.data());
    u_cleanup_nid_postfix();

    auto* block = static_cast<unsigned char*>(uprv_malloc_nid_postfix(16));
    Require(block != nullptr);
    std::memset(block, 0xA5, 16);
    block = static_cast<unsigned char*>(uprv_realloc_nid_postfix(block, 4096));
    Require(block != nullptr && block[0] == 0xA5 && block[15] == 0xA5);
    void* zero = uprv_realloc_nid_postfix(block, 0);
    Require(zero != nullptr && zero == uprv_malloc_nid_postfix(0));

    char* copy = uprv_strdup_nid_postfix("default heap");
    Require(copy != nullptr && std::string(copy) == "default heap");
    uprv_free_nid_postfix(copy);
    uprv_free_nid_postfix(uprv_realloc_nid_postfix(uprv_malloc_nid_postfix(8), 64));
    uprv_free_nid_postfix(zero);
    uprv_free_nid_postfix(nullptr);
    char* prefix = uprv_strndup_nid_postfix("default heap", 7);
    Require(prefix != nullptr && std::string(prefix) == "default");
    free_nid_postfix(prefix);
    char* whole = uprv_strndup_nid_postfix("heap", -5);
    Require(whole != nullptr && std::string(whole) == "heap");
    free_nid_postfix(whole);

    auto* cleared = static_cast<unsigned char*>(uprv_calloc_nid_postfix(3, 100));
    Require(cleared != nullptr);
    for (std::size_t index = 0; index < 300; ++index) Require(cleared[index] == 0);
    free_nid_postfix(cleared);
}

int main() {
    Locking();
    Memory();
    UprvMemoryWithUserFunctions();
    UprvMemoryWithDefaultHeap();
    ObjectMemory();
    DataDirectory();
    TimeZoneDirectory();
    GuestPointers();
    LibraryCleanup();
    Cleanup();
    std::puts("ICU configuration tests passed");
}
