#include "prx/libSceIcu/include/LegacyExports.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "ICU array search: %s\n", message);
    std::abort();
}

template<typename F> bool Throws(F function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

std::size_t HostPageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

std::int32_t APS5_VABI CompareInts(const void* context, const void* left, const void* right) {
    (void)context;
    const std::int32_t a = *static_cast<const std::int32_t*>(left);
    const std::int32_t b = *static_cast<const std::int32_t*>(right);
    return a < b ? -1 : (a > b ? 1 : 0);
}

std::int32_t Search(std::int32_t* values, std::int32_t count, std::int32_t key) {
    return uprv_stableBinarySearch_nid_postfix(reinterpret_cast<char*>(values), count, &key, sizeof(std::int32_t), CompareInts, nullptr);
}

void TestFoundAndInsertionPoints() {
    std::int32_t values[] = {1, 3, 5, 7, 9, 11, 13, 15, 17, 19, 21, 23};
    Require(Search(values, 12, 7) == 3, "search: a unique present value returns its index");
    Require(Search(values, 12, 4) == -3, "search: an absent value returns the complement of its insertion point");
    Require(Search(values, 12, 1) == 0, "search: the first value is found at index 0");
    Require(Search(values, 12, 23) == 11, "search: the last value is found at its index");
}

void TestLastOccurrenceAmongDuplicates() {
    std::int32_t values[] = {0, 1, 2, 3, 4, 5, 5, 5, 5, 5, 5, 5, 5, 5, 6, 7, 8, 9, 10, 11};
    Require(Search(values, 20, 5) == 13, "search: a duplicated value returns its last occurrence, for stable insertion");
    Require(Search(values, 20, 6) == 14, "search: the value after a run of duplicates is found at its own index");
}

void TestLinearPathAndEmptyArrays() {
    std::int32_t small[] = {5, 6, 7};
    Require(Search(small, 3, 6) == 1, "search: the linear path finds a value in a short array");
    Require(Search(small, 3, 8) == -4, "search: the linear path returns the complement past the end");
    Require(Search(small, 3, 4) == -1, "search: the linear path returns the complement before the start");
    Require(Search(small, 0, 1) == -1, "search: an empty array has insertion point zero");
}

void TestOutOfRangeKeysOnBothSidesOfTheThreshold() {
    std::int32_t nine[] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    Require(Search(nine, 9, 0) == -1, "search: a key below a nine-element array is inserted first");
    Require(Search(nine, 9, 10) == -10, "search: a key above a nine-element array is inserted last");
    Require(Search(nine, 9, 9) == 8, "search: the last of nine elements is found at index eight");
    std::int32_t twelve[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    Require(Search(twelve, 12, 0) == -1, "search: a key below a twelve-element array is inserted first");
    Require(Search(twelve, 12, 13) == -13, "search: a key above a twelve-element array is inserted last");
}

void TestUnreadableItem() {
    std::int32_t values[] = {1, 3, 5, 7, 9, 11, 13, 15, 17, 19, 21, 23};
    Require(Throws([&] {
                uprv_stableBinarySearch_nid_postfix(reinterpret_cast<char*>(values), 12, reinterpret_cast<void*>(std::uintptr_t{0x10}),
                                                     sizeof(std::int32_t), CompareInts, nullptr);
            }),
            "search: an unreadable key pointer throws");
}

void TestGuardedArrayElement() {
    const std::size_t pageSize = HostPageSize();
#ifdef _WIN32
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr, "search: the guarded pages are allocated");
    DWORD previous = 0;
    Require(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0, "search: the guard page is protected");
#else
    void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED, "search: the guarded pages are mapped");
    auto* pages = static_cast<unsigned char*>(mapped);
    Require(mprotect(pages + pageSize, pageSize, PROT_NONE) == 0, "search: the guard page is protected");
#endif
    auto* const values = reinterpret_cast<std::int32_t*>(pages + pageSize - sizeof(std::int32_t));
    values[0] = 1;
    std::int32_t key = 5;
    Require(Throws([&] {
                uprv_stableBinarySearch_nid_postfix(reinterpret_cast<char*>(values), 2, &key, sizeof(std::int32_t), CompareInts, nullptr);
            }),
            "search: an element in the guard page throws instead of faulting");
    Require(values[0] == 1, "search: the guarded rejection leaves the readable element untouched");
#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0, "search: the guarded pages are released");
#else
    Require(munmap(pages, pageSize * 2) == 0, "search: the guarded pages are released");
#endif
}

}

int main() {
    TestFoundAndInsertionPoints();
    TestLastOccurrenceAmongDuplicates();
    TestLinearPathAndEmptyArrays();
    TestOutOfRangeKeysOnBothSidesOfTheThreshold();
    TestUnreadableItem();
    TestGuardedArrayElement();
    return 0;
}
