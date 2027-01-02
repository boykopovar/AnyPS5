#include "prx/libSceIcu/include/LegacyExports.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string_view>
#include <vector>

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
    std::fprintf(stderr, "ICU array sort: %s\n", message);
    std::abort();
}

template<typename F> bool Throws(F function) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find("called with an input the console module faults on") != std::string_view::npos;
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

struct Item {
    std::int32_t key;
    std::int32_t tag;
};

std::int32_t APS5_VABI CompareKeys(const void* context, const void* left, const void* right) {
    (void)context;
    const std::int32_t a = static_cast<const Item*>(left)->key;
    const std::int32_t b = static_cast<const Item*>(right)->key;
    return a < b ? -1 : (a > b ? 1 : 0);
}

std::int32_t APS5_VABI CompareNever(const void*, const void*, const void*) {
    return -1;
}

void TestArgumentChecks() {
    Item items[] = {{3, 0}, {1, 1}, {2, 2}};
    std::int32_t status = 0;
    uprv_sortArray_nid_postfix(items, 3, sizeof(Item), CompareKeys, nullptr, 1, &status);
    Require(status == 0 && items[0].key == 1, "sortArray: a valid call with status zero sorts");

    Item untouched[] = {{3, 0}, {1, 1}};
    std::int32_t failed = 1;
    uprv_sortArray_nid_postfix(untouched, 2, sizeof(Item), CompareKeys, nullptr, 1, &failed);
    Require(failed == 1 && untouched[0].key == 3, "sortArray: an existing failure is kept and the array is untouched");

    std::int32_t nullArray = 0;
    uprv_sortArray_nid_postfix(nullptr, 3, sizeof(Item), CompareKeys, nullptr, 1, &nullArray);
    Require(nullArray == 1, "sortArray: a null array with a positive length is an illegal argument");
    std::int32_t negativeLength = 0;
    uprv_sortArray_nid_postfix(items, -1, sizeof(Item), CompareKeys, nullptr, 1, &negativeLength);
    Require(negativeLength == 1, "sortArray: a negative length is an illegal argument");
    std::int32_t zeroSize = 0;
    uprv_sortArray_nid_postfix(items, 3, 0, CompareKeys, nullptr, 1, &zeroSize);
    Require(zeroSize == 1, "sortArray: a zero item size is an illegal argument");
    std::int32_t noCompare = 0;
    uprv_sortArray_nid_postfix(items, 3, sizeof(Item), nullptr, nullptr, 1, &noCompare);
    Require(noCompare == 1, "sortArray: a null comparator is an illegal argument");
    uprv_sortArray_nid_postfix(items, 3, sizeof(Item), CompareKeys, nullptr, 1, nullptr);
    Require(true, "sortArray: a null status pointer returns without touching the array");
}

void TestStableInsertionKeepsEqualItemsInOrder() {
    Item items[] = {{2, 0}, {1, 1}, {2, 2}, {1, 3}, {2, 4}};
    std::int32_t status = 0;
    uprv_sortArray_nid_postfix(items, 5, sizeof(Item), CompareKeys, nullptr, 1, &status);
    Require(status == 0, "sortArray stable: a valid call succeeds");
    const std::int32_t expectedTags[] = {1, 3, 0, 2, 4};
    for (int index = 0; index < 5; ++index)
        Require(items[index].tag == expectedTags[index], "sortArray stable: equal keys keep their input order");
}

void TestStableSortOfNineOrMoreItems() {
    std::vector<Item> items;
    for (std::int32_t index = 0; index < 12; ++index)
        items.push_back(Item{index % 3, index});
    std::int32_t status = 0;
    uprv_sortArray_nid_postfix(items.data(), static_cast<std::int32_t>(items.size()), sizeof(Item), CompareKeys, nullptr, 1, &status);
    Require(status == 0, "sortArray stable large: a valid call succeeds");
    for (std::size_t index = 1; index < items.size(); ++index) {
        Require(items[index - 1].key <= items[index].key, "sortArray stable large: keys are ordered");
        if (items[index - 1].key == items[index].key)
            Require(items[index - 1].tag < items[index].tag, "sortArray stable large: equal keys keep their input order");
    }
}

void TestNonStableQuicksortOrdersKeys() {
    std::vector<Item> items;
    std::uint32_t seed = 12345;
    for (std::int32_t index = 0; index < 60; ++index) {
        seed = seed * 1103515245u + 12345u;
        items.push_back(Item{static_cast<std::int32_t>((seed >> 16) % 25), index});
    }
    std::int32_t status = 0;
    uprv_sortArray_nid_postfix(items.data(), static_cast<std::int32_t>(items.size()), sizeof(Item), CompareKeys, nullptr, 0, &status);
    Require(status == 0, "sortArray quicksort: a valid call succeeds");
    for (std::size_t index = 1; index < items.size(); ++index)
        Require(items[index - 1].key <= items[index].key, "sortArray quicksort: keys are ordered");
}

void TestUnreadableStatus() {
    Item items[] = {{3, 0}, {1, 1}, {2, 2}};
    auto* const status = reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10});
    Require(Throws([&] { uprv_sortArray_nid_postfix(items, 3, sizeof(Item), CompareKeys, nullptr, 1, status); }),
            "sortArray: an unreadable status pointer throws");
    Require(items[0].key == 3 && items[1].key == 1 && items[2].key == 2,
            "sortArray: an unreadable status leaves the array untouched");
}

void TestUnwritableStatus() {
    const std::size_t pageSize = HostPageSize();
#ifdef _WIN32
    auto* page = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(page != nullptr, "sortArray: the status page is allocated");
    *reinterpret_cast<std::int32_t*>(page) = 0;
    DWORD previous = 0;
    Require(VirtualProtect(page, pageSize, PAGE_READONLY, &previous) != 0, "sortArray: the status page is read-only");
#else
    void* mapped = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED, "sortArray: the status page is mapped");
    auto* page = static_cast<unsigned char*>(mapped);
    *reinterpret_cast<std::int32_t*>(page) = 0;
    Require(mprotect(page, pageSize, PROT_READ) == 0, "sortArray: the status page is read-only");
#endif
    Item items[] = {{3, 0}, {1, 1}};
    auto* const status = reinterpret_cast<std::int32_t*>(page);
    Require(Throws([&] { uprv_sortArray_nid_postfix(items, 2, 0, CompareKeys, nullptr, 1, status); }),
            "sortArray: an unwritable status pointer throws");
    Require(*status == 0, "sortArray: the rejected status is unchanged");
    Require(items[0].key == 3 && items[1].key == 1, "sortArray: an unwritable status leaves the array untouched");
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0, "sortArray: the status page is released");
#else
    Require(munmap(page, pageSize) == 0, "sortArray: the status page is released");
#endif
}

void TestGuardedArray() {
    const std::size_t pageSize = HostPageSize();
#ifdef _WIN32
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr, "sortArray: the guarded pages are allocated");
    DWORD previous = 0;
    Require(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0, "sortArray: the guard page is protected");
#else
    void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED, "sortArray: the guarded pages are mapped");
    auto* pages = static_cast<unsigned char*>(mapped);
    Require(mprotect(pages + pageSize, pageSize, PROT_NONE) == 0, "sortArray: the guard page is protected");
#endif
    auto* const array = reinterpret_cast<Item*>(pages + pageSize - sizeof(Item));
    array[0] = {7, 0};
    std::int32_t status = 0;
    Require(Throws([&] { uprv_sortArray_nid_postfix(array, 3, sizeof(Item), CompareNever, nullptr, 1, &status); }),
            "sortArray: an item in the guard page throws instead of faulting");
    Require(status == 0 && array[0].key == 7 && array[0].tag == 0,
            "sortArray: the guarded rejection leaves the readable item untouched");
#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0, "sortArray: the guarded pages are released");
#else
    Require(munmap(pages, pageSize * 2) == 0, "sortArray: the guarded pages are released");
#endif
}

void TestStableSortAcrossChunks() {
    std::vector<Item> items;
    for (std::int32_t index = 0; index < 3000; ++index) items.push_back(Item{index % 3, index});
    std::vector<Item> expected;
    for (std::int32_t key = 0; key < 3; ++key)
        for (std::int32_t index = key; index < 3000; index += 3) expected.push_back(Item{key, index});
    std::int32_t status = 0;
    uprv_sortArray_nid_postfix(items.data(), static_cast<std::int32_t>(items.size()), sizeof(Item), CompareKeys, nullptr, 1, &status);
    Require(status == 0, "sortArray chunks: a valid call succeeds");
    for (std::size_t index = 0; index < items.size(); ++index)
        Require(items[index].key == expected[index].key && items[index].tag == expected[index].tag,
                "sortArray chunks: duplicate keys keep their order and the tag payload survives chunked shifts");
}

struct LargeItem {
    std::int32_t key;
    std::int32_t tag;
    unsigned char padding[4992];
};

std::int32_t APS5_VABI CompareLargeKeys(const void*, const void* left, const void* right) {
    const std::int32_t a = static_cast<const LargeItem*>(left)->key;
    const std::int32_t b = static_cast<const LargeItem*>(right)->key;
    return a < b ? -1 : (a > b ? 1 : 0);
}

void TestLargeItems() {
    LargeItem items[6] = {};
    for (std::int32_t index = 0; index < 6; ++index) {
        items[index].key = 6 - index;
        items[index].tag = index;
        for (std::size_t byte = 0; byte < sizeof(items[index].padding); ++byte)
            items[index].padding[byte] = static_cast<unsigned char>(index * 31 + byte + 1);
    }
    std::int32_t status = 0;
    uprv_sortArray_nid_postfix(items, 6, sizeof(LargeItem), CompareLargeKeys, nullptr, 1, &status);
    Require(status == 0, "sortArray large items: a valid call succeeds");
    for (std::int32_t index = 0; index < 6; ++index)
        Require(items[index].key == index + 1 && items[index].tag == 5 - index,
                "sortArray large items: the stable order and payload survive the one-item chunk path");
    for (std::int32_t index = 0; index < 6; ++index)
        for (std::size_t byte = 0; byte < sizeof(items[index].padding); ++byte)
            Require(items[index].padding[byte] == static_cast<unsigned char>(items[index].tag * 31 + byte + 1),
                    "sortArray large items: every byte of each item is moved");
}

}

int main() {
    TestArgumentChecks();
    TestStableInsertionKeepsEqualItemsInOrder();
    TestStableSortOfNineOrMoreItems();
    TestNonStableQuicksortOrdersKeys();
    TestStableSortAcrossChunks();
    TestLargeItems();
    TestUnreadableStatus();
    TestUnwritableStatus();
    TestGuardedArray();
    return 0;
}
