#include "prx/libSceIcu/libSceIcu.hpp"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t Warning = -124;

struct Heap {
    std::vector<void*> live;
    std::int32_t allocations = 0;
    std::int32_t releases = 0;
    std::int32_t unknownReleases = 0;
    bool exhausted = false;
    void* forcedReturn = nullptr;
    void* releasedForced = nullptr;
    UList* reentrantList = nullptr;
    bool reentrantAdvanceCursor = false;
    bool reentrantAddItem = false;
};

Heap heap;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "ICU list: %s\n", message);
    std::abort();
}

void* APS5_VABI Allocate_nid_no_patch(const void*, std::size_t size) {
    if (heap.exhausted) return nullptr;
    if (heap.reentrantList) {
        UList* target = heap.reentrantList;
        heap.reentrantList = nullptr;
        if (heap.reentrantAdvanceCursor) {
            heap.reentrantAdvanceCursor = false;
            static_cast<void>(ulist_getNext_nid_postfix(target));
        }
        if (heap.reentrantAddItem) {
            heap.reentrantAddItem = false;
            std::int32_t innerStatus = Success;
            ulist_addItemEndList_nid_postfix(target, "inner", 0, &innerStatus);
            Require(innerStatus == Success, "reentrant insertion succeeds");
        }
    }
    if (heap.forcedReturn) {
        void* block = heap.forcedReturn;
        heap.forcedReturn = nullptr;
        ++heap.allocations;
        return block;
    }
    void* block = std::malloc(size);
    heap.live.push_back(block);
    ++heap.allocations;
    return block;
}

void* APS5_VABI Reallocate_nid_no_patch(const void*, void*, std::size_t) {
    std::abort();
}

void APS5_VABI Release_nid_no_patch(const void*, void* block) {
    ++heap.releases;
    if (heap.releasedForced && block == heap.releasedForced) {
        heap.releasedForced = nullptr;
        return;
    }
    const auto found = std::find(heap.live.begin(), heap.live.end(), block);
    if (found == heap.live.end()) {
        ++heap.unknownReleases;
        return;
    }
    heap.live.erase(found);
    std::free(block);
}

template<class F>
bool Throws(F call) {
    try {
        call();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

bool Live(const void* block) {
    return std::find(heap.live.begin(), heap.live.end(), block) != heap.live.end();
}

char* Owned(const char* text) {
    char* copy = static_cast<char*>(uprv_malloc_nid_postfix(std::strlen(text) + 1));
    std::strcpy(copy, text);
    return copy;
}

UList* NewList() {
    std::int32_t status = Success;
    UList* list = ulist_createEmptyList_nid_postfix(&status);
    Require(list != nullptr && status == Success, "an empty list is created");
    return list;
}

void Add(UList* list, const char* text, bool atEnd = true) {
    std::int32_t status = Success;
    if (atEnd) ulist_addItemEndList_nid_postfix(list, text, 0, &status);
    else ulist_addItemBeginList_nid_postfix(list, text, 0, &status);
    Require(status == Success, "an item is added");
}

bool Next(UList* list, const char* expected) {
    const auto* value = static_cast<const char*>(ulist_getNext_nid_postfix(list));
    if (!expected) return value == nullptr;
    return value != nullptr && std::strcmp(value, expected) == 0;
}

void Order() {
    UList* list = NewList();
    Require(heap.allocations == 1 && Live(list), "the list is one block from the installed allocator");
    Require(ulist_getListSize_nid_postfix(list) == 0, "a new list is empty");
    ulist_resetList_nid_postfix(list);
    Require(Next(list, nullptr), "an empty list has no next item");
    Add(list, "b");
    Add(list, "c");
    Add(list, "a", false);
    Require(ulist_getListSize_nid_postfix(list) == 3 && heap.allocations == 4, "three items, one block each");
    Require(Next(list, nullptr), "iteration has no position before the first reset");
    ulist_resetList_nid_postfix(list);
    Require(Next(list, "a") && Next(list, "b") && Next(list, "c") && Next(list, nullptr), "items come back head to tail");
    Require(Next(list, nullptr), "the end is sticky");
    ulist_resetList_nid_postfix(list);
    Require(Next(list, "a"), "reset returns to the head");
    ulist_deleteList_nid_postfix(list);
    Require(heap.live.empty() && heap.releases == 4 && heap.unknownReleases == 0, "delete releases every node and the list");
}

void SingleItemAtBegin() {
    UList* list = NewList();
    Add(list, "only", false);
    Add(list, "last");
    Add(list, "first", false);
    ulist_resetList_nid_postfix(list);
    Require(Next(list, "first") && Next(list, "only") && Next(list, "last") && Next(list, nullptr), "a first item added at the beginning links both ways");
    ulist_deleteList_nid_postfix(list);
    Require(heap.live.empty(), "delete releases the list");
}

void Contains() {
    UList* list = NewList();
    Add(list, "alpha");
    Add(list, "be");
    Require(ulist_containsString_nid_postfix(list, "be", 2) == 1, "an item is found");
    Require(ulist_containsString_nid_postfix(list, "beta", 2) == 1, "only the given length is compared");
    Require(ulist_containsString_nid_postfix(list, "be", 1) == 0, "a shorter length matches no item of another length");
    Require(ulist_containsString_nid_postfix(list, "alphabet", 8) == 0, "a longer string is not found");
    Require(ulist_containsString_nid_postfix(list, "bx", 2) == 0, "same length, different bytes");
    Require(ulist_containsString_nid_postfix(list, "", 0) == 0, "no empty item yet");
    Require(ulist_containsString_nid_postfix(list, "be", -1) == 0, "a negative length matches nothing");
    Require(ulist_containsString_nid_postfix(list, nullptr, 3) == 0, "a null string is not read when no item has the length");
    Require(Throws([&] { ulist_containsString_nid_postfix(list, nullptr, 2); }), "a null string that would be compared");
    Add(list, "");
    Require(ulist_containsString_nid_postfix(list, nullptr, 0) == 1, "length zero matches an empty item without reading the string");
    Require(ulist_containsString_nid_postfix(nullptr, "be", 2) == 0, "a null list contains nothing");
    ulist_deleteList_nid_postfix(list);
}

void Removal() {
    UList* list = NewList();
    for (const char* text : {"a", "b", "a", "c"}) Add(list, text);
    Require(ulist_removeString_nid_postfix(list, "zz") == 0 && ulist_getListSize_nid_postfix(list) == 4, "an absent string removes nothing");
    const std::int32_t releases = heap.releases;
    Require(ulist_removeString_nid_postfix(list, "a") == 1 && ulist_getListSize_nid_postfix(list) == 3, "the head is removed");
    Require(heap.releases == releases + 1, "removal releases the node and not its borrowed data");
    ulist_resetList_nid_postfix(list);
    Require(Next(list, "b") && Next(list, "a") && Next(list, "c") && Next(list, nullptr), "only the first occurrence is removed");
    ulist_resetList_nid_postfix(list);
    Require(Next(list, "b"), "the position is on the second item");
    Require(ulist_removeString_nid_postfix(list, "a") == 1, "the item at the position is removed");
    Require(Next(list, "c") && Next(list, nullptr), "the position moves to the following item");
    Require(ulist_removeString_nid_postfix(list, "c") == 1, "the tail is removed");
    Add(list, "d");
    ulist_resetList_nid_postfix(list);
    Require(Next(list, "b") && Next(list, "d") && Next(list, nullptr), "the list links again after its tail was removed");
    Require(ulist_removeString_nid_postfix(list, "b") == 1 && ulist_removeString_nid_postfix(list, "d") == 1, "the last items are removed");
    Require(ulist_getListSize_nid_postfix(list) == 0, "the list is empty again");
    Require(ulist_removeString_nid_postfix(list, nullptr) == 0, "an empty list does not read the string");
    Add(list, "e");
    Add(list, "f", false);
    ulist_resetList_nid_postfix(list);
    Require(Next(list, "f") && Next(list, "e") && Next(list, nullptr), "an emptied list accepts items again");
    Require(Throws([&] { ulist_removeString_nid_postfix(list, nullptr); }), "a null string that would be compared");
    Require(ulist_removeString_nid_postfix(nullptr, "a") == 0, "a null list removes nothing");
    ulist_deleteList_nid_postfix(list);
    Require(heap.live.empty(), "delete releases the list");
}

void OwnedData() {
    UList* list = NewList();
    std::int32_t status = Success;
    char* first = Owned("first");
    char* second = Owned("second");
    ulist_addItemEndList_nid_postfix(list, first, 1, &status);
    ulist_addItemBeginList_nid_postfix(list, second, 1, &status);
    Add(list, "borrowed");
    Require(status == Success && ulist_getListSize_nid_postfix(list) == 3, "owned and borrowed items are added");
    Require(ulist_removeString_nid_postfix(list, "first") == 1 && !Live(first) && Live(second), "removal releases owned data");
    ulist_deleteList_nid_postfix(list);
    Require(heap.live.empty() && heap.unknownReleases == 0, "delete releases owned data and never borrowed data");

    list = NewList();
    void* empty = uprv_malloc_nid_postfix(0);
    Require(empty != nullptr && !Live(empty), "a zero-byte request is not an allocation");
    const std::int32_t releases = heap.releases;
    ulist_addItemEndList_nid_postfix(list, empty, 1, &status);
    ulist_addItemEndList_nid_postfix(nullptr, empty, 1, &status);
    Require(ulist_removeString_nid_postfix(list, "") == 1 && heap.releases == releases + 1, "an owned zero-byte block is not passed to the release function");
    ulist_addItemBeginList_nid_postfix(list, empty, 1, &status);
    ulist_deleteList_nid_postfix(list);
    Require(heap.live.empty() && heap.unknownReleases == 0 && heap.releases == releases + 3, "delete skips an owned zero-byte block");
}

void Refusals() {
    const std::int32_t allocations = heap.allocations;
    for (std::int32_t incoming : {IllegalArgument, MemoryAllocationError}) {
        std::int32_t status = incoming;
        Require(ulist_createEmptyList_nid_postfix(&status) == nullptr && status == incoming, "a set error creates nothing");
    }
    Require(heap.allocations == allocations, "a set error allocates nothing");
    std::int32_t status = Warning;
    UList* list = ulist_createEmptyList_nid_postfix(&status);
    Require(list != nullptr && status == Warning, "a warning does not stop creation");

    status = IllegalArgument;
    ulist_addItemEndList_nid_postfix(list, "kept", 0, &status);
    ulist_addItemBeginList_nid_postfix(list, "kept", 0, &status);
    Require(ulist_getListSize_nid_postfix(list) == 0 && status == IllegalArgument, "a set error adds nothing");
    char* owned = Owned("owned");
    ulist_addItemEndList_nid_postfix(list, owned, 1, &status);
    Require(!Live(owned), "a set error releases owned data at the end");
    owned = Owned("owned");
    ulist_addItemBeginList_nid_postfix(list, owned, 1, &status);
    Require(!Live(owned), "a set error releases owned data at the beginning");

    status = Success;
    ulist_addItemEndList_nid_postfix(list, nullptr, 0, &status);
    ulist_addItemBeginList_nid_postfix(list, nullptr, 0, &status);
    Require(ulist_getListSize_nid_postfix(list) == 0 && status == Success, "null data adds nothing");
    owned = Owned("owned");
    ulist_addItemEndList_nid_postfix(nullptr, owned, 1, &status);
    Require(!Live(owned) && status == Success, "a null list releases owned data at the end");
    owned = Owned("owned");
    ulist_addItemBeginList_nid_postfix(nullptr, owned, 1, &status);
    Require(!Live(owned) && status == Success, "a null list releases owned data at the beginning");

    Require(Throws([&] { ulist_createEmptyList_nid_postfix(nullptr); }), "create with a null status");
    Require(Throws([&] { ulist_addItemEndList_nid_postfix(list, "x", 0, nullptr); }), "add at the end with a null status");
    Require(Throws([&] { ulist_addItemBeginList_nid_postfix(list, "x", 0, nullptr); }), "add at the beginning with a null status");

    Require(ulist_getListSize_nid_postfix(nullptr) == -1, "a null list has size -1");
    Require(ulist_getNext_nid_postfix(nullptr) == nullptr, "a null list has no next item");
    ulist_resetList_nid_postfix(nullptr);
    ulist_deleteList_nid_postfix(nullptr);
    ulist_deleteList_nid_postfix(list);
    Require(heap.live.empty() && heap.unknownReleases == 0, "every block is released once");
}

void Exhaustion() {
    UList* list = NewList();
    char* owned = Owned("owned");
    heap.exhausted = true;
    std::int32_t status = Success;
    Require(ulist_createEmptyList_nid_postfix(&status) == nullptr && status == MemoryAllocationError, "a failed allocation reports a memory error");
    status = Success;
    ulist_addItemEndList_nid_postfix(list, "borrowed", 0, &status);
    Require(status == MemoryAllocationError && ulist_getListSize_nid_postfix(list) == 0, "a failed node allocation at the end adds nothing");
    status = Success;
    ulist_addItemBeginList_nid_postfix(list, owned, 1, &status);
    Require(status == MemoryAllocationError && !Live(owned), "a failed node allocation releases owned data");
    heap.exhausted = false;
    ulist_deleteList_nid_postfix(list);
    Require(heap.live.empty(), "delete releases the list");
}

UEnumeration* KeywordValues(UList* list) {
    auto* enumeration = static_cast<UEnumeration*>(uprv_malloc_nid_postfix(sizeof(UEnumeration)));
    *enumeration = UEnumeration{nullptr, list, ulist_close_keyword_values_iterator_nid_postfix, ulist_count_keyword_values_nid_postfix, nullptr,
                                ulist_next_keyword_value_nid_postfix, ulist_reset_keyword_values_iterator_nid_postfix};
    return enumeration;
}

void Enumeration() {
    UList* list = NewList();
    for (const char* text : {"gregorian", "", "buddhist"}) Add(list, text);
    UEnumeration* enumeration = KeywordValues(list);
    Require(ulist_getListFromEnum_nid_postfix(enumeration) == list, "the list is the enumeration context");

    std::int32_t status = Success;
    Require(uenum_count_nid_postfix(enumeration, &status) == 3 && status == Success, "count is the list size");
    std::int32_t length = -1;
    Require(uenum_next_nid_postfix(enumeration, &length, &status) == nullptr && length == -1, "no position before the first reset");
    enumeration->reset(enumeration, &status);
    const char* value = uenum_next_nid_postfix(enumeration, &length, &status);
    Require(value && std::strcmp(value, "gregorian") == 0 && length == 9, "the first value and its length");
    value = uenum_next_nid_postfix(enumeration, &length, &status);
    Require(value && *value == 0 && length == 0, "an empty value has length zero");
    length = 77;
    value = ulist_next_keyword_value_nid_postfix(enumeration, nullptr, &status);
    Require(value && std::strcmp(value, "buddhist") == 0 && length == 77, "a null length slot is not written");
    Require(uenum_next_nid_postfix(enumeration, &length, &status) == nullptr && length == 77 && status == Success, "the end leaves the length alone");

    enumeration->reset(enumeration, &status);
    Require(uenum_next_nid_postfix(enumeration, &length, &status) != nullptr && length == 9, "the first value again");
    status = IllegalArgument;
    length = 77;
    Require(ulist_next_keyword_value_nid_postfix(enumeration, &length, &status) == nullptr && length == 77, "next with an error set");
    status = Success;
    value = uenum_next_nid_postfix(enumeration, &length, &status);
    Require(value && length == 0, "next with an error set did not move the position");
    Require(uenum_next_nid_postfix(enumeration, &length, &status) != nullptr && uenum_next_nid_postfix(enumeration, &length, &status) == nullptr, "the end again");
    status = IllegalArgument;
    ulist_reset_keyword_values_iterator_nid_postfix(enumeration, &status);
    Require(ulist_count_keyword_values_nid_postfix(enumeration, &status) == -1 && status == IllegalArgument, "count with an error set");
    status = Success;
    Require(uenum_next_nid_postfix(enumeration, &length, &status) == nullptr, "a reset with an error set did not move the position");
    ulist_reset_keyword_values_iterator_nid_postfix(enumeration, &status);
    Require(uenum_next_nid_postfix(enumeration, &length, &status) != nullptr && length == 9, "reset returns to the first value");

    Require(Throws([&] { ulist_count_keyword_values_nid_postfix(enumeration, nullptr); }), "count with a null status");
    Require(Throws([&] { ulist_next_keyword_value_nid_postfix(enumeration, &length, nullptr); }), "next with a null status");
    Require(Throws([&] { ulist_reset_keyword_values_iterator_nid_postfix(enumeration, nullptr); }), "reset with a null status");
    Require(Throws([&] { ulist_count_keyword_values_nid_postfix(nullptr, &status); }), "count with a null enumeration");
    Require(Throws([&] { ulist_next_keyword_value_nid_postfix(nullptr, &length, &status); }), "next with a null enumeration");
    Require(Throws([&] { ulist_reset_keyword_values_iterator_nid_postfix(nullptr, &status); }), "reset with a null enumeration");
    Require(Throws([&] { ulist_getListFromEnum_nid_postfix(nullptr); }), "list of a null enumeration");

    uenum_close_nid_postfix(enumeration);
    Require(heap.live.empty() && heap.unknownReleases == 0, "close releases the list, its nodes and the enumeration");
    ulist_close_keyword_values_iterator_nid_postfix(nullptr);

    enumeration = KeywordValues(nullptr);
    status = Success;
    Require(uenum_count_nid_postfix(enumeration, &status) == -1 && status == Success, "an enumeration without a list counts -1");
    Require(uenum_next_nid_postfix(enumeration, &length, &status) == nullptr, "an enumeration without a list has no values");
    uenum_close_nid_postfix(enumeration);
    Require(heap.live.empty() && heap.unknownReleases == 0, "close releases an enumeration without a list");
}

template<class F>
bool RejectsKeepingErrno(F call) {
    errno = 71;
    const bool thrown = Throws(call);
    return thrown && errno == 71;
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

char* MapPages(std::size_t bytes) {
#ifdef _WIN32
    void* pages = VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(pages != nullptr, "pages are mapped");
#else
    void* pages = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(pages != MAP_FAILED, "pages are mapped");
#endif
    return static_cast<char*>(pages);
}

void Protect(char* page, std::size_t bytes, bool readable) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, bytes, readable ? PAGE_READONLY : PAGE_NOACCESS, &previous) != 0, "a page is protected");
#else
    Require(mprotect(page, bytes, readable ? PROT_READ : PROT_NONE) == 0, "a page is protected");
#endif
}

void UnmapPages(char* pages, std::size_t bytes) {
#ifdef _WIN32
    (void)bytes;
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, bytes);
#endif
}

void GuestPointers() {
    const std::size_t pageSize = PageSize();
    char* pages = MapPages(2 * pageSize);
    Protect(pages + pageSize, pageSize, false);
    char* tail = pages + pageSize - 4;
    std::memcpy(tail, "abc", 4);
    auto* readOnlyStatus = reinterpret_cast<std::int32_t*>(pages);
    readOnlyStatus[0] = Success;
    readOnlyStatus[1] = -1;
    Protect(pages, pageSize, true);
    auto* unmappedStatus = reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10});
    const auto* unmappedText = reinterpret_cast<const char*>(std::uintptr_t{0x10});

    const std::int32_t allocations = heap.allocations;
    Require(RejectsKeepingErrno([&] { ulist_createEmptyList_nid_postfix(unmappedStatus); }), "an unreadable status is refused at creation");
    Require(heap.allocations == allocations, "an unreadable status allocates nothing");
    UList* list = ulist_createEmptyList_nid_postfix(readOnlyStatus);
    Require(list != nullptr && readOnlyStatus[0] == Success, "a read-only success status creates a list");
    heap.exhausted = true;
    Require(RejectsKeepingErrno([&] { ulist_createEmptyList_nid_postfix(readOnlyStatus); }), "a memory error is not written to a read-only status");
    heap.exhausted = false;

    Require(RejectsKeepingErrno([&] { ulist_addItemEndList_nid_postfix(list, "borrowed", 0, unmappedStatus); }), "an unreadable status is refused at the end");
    Require(RejectsKeepingErrno([&] { ulist_addItemBeginList_nid_postfix(list, "borrowed", 0, unmappedStatus); }), "an unreadable status is refused at the beginning");
    Require(ulist_getListSize_nid_postfix(list) == 0, "an unreadable status adds nothing");
    ulist_addItemEndList_nid_postfix(list, tail, 0, readOnlyStatus);
    Add(list, "alphabet");
    Require(ulist_getListSize_nid_postfix(list) == 2, "a read-only success status adds an item");

    Require(ulist_containsString_nid_postfix(list, "alphabet", 8) == 1, "an item ending at a page end is passed");
    Require(ulist_containsString_nid_postfix(list, tail, 3) == 1, "a string ending at a page end is found");
    Require(ulist_containsString_nid_postfix(list, unmappedText, 5) == 0, "a length no item has does not read the string");
    Require(RejectsKeepingErrno([&] { ulist_containsString_nid_postfix(list, unmappedText, 3); }), "an unreadable string to find is refused");
    Require(RejectsKeepingErrno([&] { ulist_removeString_nid_postfix(list, unmappedText); }), "an unreadable string to remove is refused");
    Require(ulist_getListSize_nid_postfix(list) == 2, "an unreadable string removes nothing");

    UEnumeration* enumeration = KeywordValues(list);
    std::int32_t status = Success;
    std::int32_t length = -1;
    Require(RejectsKeepingErrno([&] { ulist_count_keyword_values_nid_postfix(enumeration, unmappedStatus); }), "count with an unreadable status");
    Require(RejectsKeepingErrno([&] { ulist_reset_keyword_values_iterator_nid_postfix(enumeration, unmappedStatus); }), "reset with an unreadable status");
    Require(RejectsKeepingErrno([&] { ulist_next_keyword_value_nid_postfix(enumeration, &length, unmappedStatus); }), "next with an unreadable status");
    ulist_reset_keyword_values_iterator_nid_postfix(enumeration, readOnlyStatus);
    Require(RejectsKeepingErrno([&] { ulist_next_keyword_value_nid_postfix(enumeration, readOnlyStatus + 1, &status); }), "next with a read-only length");
    Require(readOnlyStatus[1] == -1, "a read-only length is untouched");
    Require(RejectsKeepingErrno([&] { ulist_next_keyword_value_nid_postfix(enumeration, unmappedStatus, &status); }), "next with an unmapped length");
    ulist_reset_keyword_values_iterator_nid_postfix(enumeration, &status);
    Require(ulist_next_keyword_value_nid_postfix(enumeration, &length, &status) == tail && length == 3, "the length of an item at a page end");
    Require(ulist_count_keyword_values_nid_postfix(enumeration, readOnlyStatus) == 2, "count with a read-only success status");

    Require(ulist_removeString_nid_postfix(list, tail) == 1 && ulist_getListSize_nid_postfix(list) == 1, "a string ending at a page end is removed");
    uenum_close_nid_postfix(enumeration);

    UList* unreadable = NewList();
    Add(unreadable, unmappedText);
    Require(RejectsKeepingErrno([&] { ulist_containsString_nid_postfix(unreadable, "ab", 2); }), "an unreadable item is refused when found");
    Require(RejectsKeepingErrno([&] { ulist_removeString_nid_postfix(unreadable, "ab"); }), "an unreadable item is refused when removed");
    ulist_deleteList_nid_postfix(unreadable);

    auto* guardList = reinterpret_cast<UList*>(pages + pageSize);
    auto* guardNode = reinterpret_cast<UListNode*>(pages + pageSize);
    auto* guardEnum = reinterpret_cast<UEnumeration*>(pages + pageSize);
    auto* readOnlyList = reinterpret_cast<UList*>(pages + 64);

    const std::int32_t allocsBeforeGuard = heap.allocations;
    Require(RejectsKeepingErrno([&] { ulist_addItemEndList_nid_postfix(guardList, "x", 0, &status); }), "guard list is refused at end");
    Require(RejectsKeepingErrno([&] { ulist_addItemBeginList_nid_postfix(guardList, "x", 0, &status); }), "guard list is refused at begin");
    Require(RejectsKeepingErrno([&] { ulist_addItemEndList_nid_postfix(readOnlyList, "x", 0, &status); }), "read-only list is refused at end");
    Require(RejectsKeepingErrno([&] { ulist_addItemBeginList_nid_postfix(readOnlyList, "x", 0, &status); }), "read-only list is refused at begin");
    Require(heap.allocations == allocsBeforeGuard, "rejected list additions allocate no nodes");

    Require(RejectsKeepingErrno([&] { ulist_containsString_nid_postfix(guardList, "ab", 2); }), "guard list is refused in containsString");
    Require(RejectsKeepingErrno([&] { ulist_removeString_nid_postfix(guardList, "ab"); }), "guard list is refused in removeString");
    Require(RejectsKeepingErrno([&] { ulist_getNext_nid_postfix(guardList); }), "guard list is refused in getNext");
    Require(RejectsKeepingErrno([&] { ulist_getListSize_nid_postfix(guardList); }), "guard list is refused in getListSize");
    Require(RejectsKeepingErrno([&] { ulist_resetList_nid_postfix(guardList); }), "guard list is refused in resetList");
    Require(RejectsKeepingErrno([&] { ulist_resetList_nid_postfix(readOnlyList); }), "read-only list is refused in resetList");
    Require(RejectsKeepingErrno([&] { ulist_deleteList_nid_postfix(guardList); }), "guard list is refused in deleteList");

    Require(RejectsKeepingErrno([&] { ulist_close_keyword_values_iterator_nid_postfix(guardEnum); }), "guard enumeration is refused in close");
    Require(RejectsKeepingErrno([&] { ulist_count_keyword_values_nid_postfix(guardEnum, &status); }), "guard enumeration is refused in count");
    Require(RejectsKeepingErrno([&] { ulist_next_keyword_value_nid_postfix(guardEnum, &length, &status); }), "guard enumeration is refused in next");
    Require(RejectsKeepingErrno([&] { ulist_reset_keyword_values_iterator_nid_postfix(guardEnum, &status); }), "guard enumeration is refused in reset");
    Require(RejectsKeepingErrno([&] { ulist_getListFromEnum_nid_postfix(guardEnum); }), "guard enumeration is refused in getListFromEnum");

    UList corruptList{guardNode, guardNode, guardNode, 1};
    Require(RejectsKeepingErrno([&] { ulist_addItemEndList_nid_postfix(&corruptList, "x", 0, &status); }), "guard tail node is refused at end");
    Require(RejectsKeepingErrno([&] { ulist_addItemBeginList_nid_postfix(&corruptList, "x", 0, &status); }), "guard head node is refused at begin");
    Require(RejectsKeepingErrno([&] { ulist_containsString_nid_postfix(&corruptList, "x", 1); }), "guard head node is refused in containsString");
    Require(RejectsKeepingErrno([&] { ulist_removeString_nid_postfix(&corruptList, "x"); }), "guard head node is refused in removeString");
    Require(RejectsKeepingErrno([&] { ulist_getNext_nid_postfix(&corruptList); }), "guard current node is refused in getNext");
    Require(RejectsKeepingErrno([&] { ulist_deleteList_nid_postfix(&corruptList); }), "guard head node is refused in deleteList");

    UListNode cycleNode{const_cast<char*>("loop"), nullptr, nullptr, 0};
    cycleNode.next = &cycleNode;
    UList cyclicList{&cycleNode, &cycleNode, &cycleNode, 1};
    Require(RejectsKeepingErrno([&] { ulist_containsString_nid_postfix(&cyclicList, "other", 5); }), "cyclic list is refused in containsString");
    Require(RejectsKeepingErrno([&] { ulist_removeString_nid_postfix(&cyclicList, "other"); }), "cyclic list is refused in removeString");
    Require(RejectsKeepingErrno([&] { ulist_deleteList_nid_postfix(&cyclicList); }), "cyclic list is refused in deleteList");

    UListNode selfLinkedMatch{const_cast<char*>("match"), &selfLinkedMatch, nullptr, 0};
    UList selfLinkedList{&selfLinkedMatch, &selfLinkedMatch, &selfLinkedMatch, 1};
    Require(RejectsKeepingErrno([&] { ulist_removeString_nid_postfix(&selfLinkedList, "match"); }), "self-linked node is refused on remove");

    UListNode triA{const_cast<char*>("match"), nullptr, nullptr, 0};
    UListNode triB{const_cast<char*>("mid"), nullptr, &triA, 0};
    UListNode triC{const_cast<char*>("end"), &triA, &triB, 0};
    triA.next = &triB;
    triB.next = &triC;
    UList triCycleList{&triA, &triA, &triC, 3};
    const std::int32_t releasesBeforeTriCycle = heap.releases;
    Require(RejectsKeepingErrno([&] { ulist_removeString_nid_postfix(&triCycleList, "match"); }), "three-node cycle matching first node is refused before mutation");
    Require(triCycleList.head == &triA && triCycleList.tail == &triC && triCycleList.size == 3 && heap.releases == releasesBeforeTriCycle, "three-node cycle remained intact and unfreed");

    UListNode brokenA{const_cast<char*>("first"), nullptr, nullptr, 0};
    UListNode brokenB{const_cast<char*>("target"), nullptr, nullptr, 0};
    brokenA.next = &brokenB;
    UList brokenLinkList{&brokenA, &brokenA, &brokenB, 2};
    const std::int32_t releasesBeforeBrokenLink = heap.releases;
    Require(RejectsKeepingErrno([&] { ulist_removeString_nid_postfix(&brokenLinkList, "target"); }), "inconsistent previous link is refused before mutation");
    Require(brokenLinkList.head == &brokenA && brokenLinkList.tail == &brokenB && brokenLinkList.size == 2 && heap.releases == releasesBeforeBrokenLink, "inconsistent link list remained intact and unfreed");

    UList* reentrant = NewList();
    Add(reentrant, "first");
    Add(reentrant, "second");
    ulist_resetList_nid_postfix(reentrant);
    heap.reentrantList = reentrant;
    heap.reentrantAdvanceCursor = true;
    heap.reentrantAddItem = true;
    status = Success;
    ulist_addItemEndList_nid_postfix(reentrant, "outerEnd", 0, &status);
    Require(status == Success && ulist_getListSize_nid_postfix(reentrant) == 4, "reentrant end insertion preserves inner item");
    Require(Next(reentrant, "second") && Next(reentrant, "inner") && Next(reentrant, "outerEnd") && Next(reentrant, nullptr), "reentrant end insertion preserves cursor and order");
    ulist_resetList_nid_postfix(reentrant);
    heap.reentrantList = reentrant;
    heap.reentrantAdvanceCursor = true;
    heap.reentrantAddItem = false;
    ulist_addItemBeginList_nid_postfix(reentrant, "outerBegin", 0, &status);
    Require(status == Success && ulist_getListSize_nid_postfix(reentrant) == 5 && Next(reentrant, "second"), "reentrant begin insertion preserves cursor");
    ulist_deleteList_nid_postfix(reentrant);

    void* readOnlyBlock = pages + 128;
    heap.forcedReturn = readOnlyBlock;
    heap.releasedForced = readOnlyBlock;
    status = Success;
    Require(RejectsKeepingErrno([&] { ulist_createEmptyList_nid_postfix(&status); }), "unwritable allocated list block is refused");
    Require(heap.releasedForced == nullptr, "unwritable allocated list block is released");

    UList* allocFailList = NewList();
    char* ownedEnd = Owned("ownedEnd");
    heap.forcedReturn = readOnlyBlock;
    heap.releasedForced = readOnlyBlock;
    Require(RejectsKeepingErrno([&] { ulist_addItemEndList_nid_postfix(allocFailList, ownedEnd, 1, &status); }), "unwritable allocated end node is refused");
    Require(heap.releasedForced == nullptr && !Live(ownedEnd) && ulist_getListSize_nid_postfix(allocFailList) == 0, "unwritable end node and forceDelete payload are released");
    char* ownedBegin = Owned("ownedBegin");
    heap.forcedReturn = readOnlyBlock;
    heap.releasedForced = readOnlyBlock;
    Require(RejectsKeepingErrno([&] { ulist_addItemBeginList_nid_postfix(allocFailList, ownedBegin, 1, &status); }), "unwritable allocated begin node is refused");
    Require(heap.releasedForced == nullptr && !Live(ownedBegin) && ulist_getListSize_nid_postfix(allocFailList) == 0, "unwritable begin node and forceDelete payload are released");
    ulist_deleteList_nid_postfix(allocFailList);

    UList* rwList = NewList();
    Add(rwList, "first");
    Add(rwList, "second");
    UListNode* savedNext = rwList->head->next;
    rwList->head->next = guardNode;
    const std::size_t liveBeforeCorruptDelete = heap.live.size();
    Require(RejectsKeepingErrno([&] { ulist_deleteList_nid_postfix(rwList); }), "mid-chain guard node aborts deleteList before freeing anything");
    Require(heap.live.size() == liveBeforeCorruptDelete, "aborted deleteList freed nothing");
    rwList->head->next = savedNext;
    ulist_deleteList_nid_postfix(rwList);

    char* roListPages = MapPages(2 * pageSize);
    Protect(roListPages + pageSize, pageSize, false);
    UListNode roNode{const_cast<char*>("item"), nullptr, nullptr, 0};
    auto* roTargetList = reinterpret_cast<UList*>(roListPages);
    *roTargetList = UList{&roNode, &roNode, &roNode, 1};
    Protect(roListPages, pageSize, true);
    Require(RejectsKeepingErrno([&] { ulist_getNext_nid_postfix(roTargetList); }), "read-only list with live current is refused in getNext");
    Require(RejectsKeepingErrno([&] { ulist_removeString_nid_postfix(roTargetList, "item"); }), "read-only list with matching node is refused in removeString");
    Require(roTargetList->current == &roNode && roTargetList->size == 1, "read-only list remained unchanged");
    UnmapPages(roListPages, 2 * pageSize);

    UListNode hiddenNext{const_cast<char*>("hidden"), nullptr, nullptr, 0};
    UListNode badEndTail{const_cast<char*>("tail"), &hiddenNext, nullptr, 0};
    UList badEndList{&badEndTail, &badEndTail, &badEndTail, 1};
    status = Success;
    Require(RejectsKeepingErrno([&] { ulist_addItemEndList_nid_postfix(&badEndList, "x", 0, &status); }), "non-null tail.next is refused before end insertion");
    Require(badEndTail.next == &hiddenNext && badEndList.tail == &badEndTail && badEndList.size == 1, "bad tail list remained unchanged");

    UListNode hiddenPrev{const_cast<char*>("hidden"), nullptr, nullptr, 0};
    UListNode badBeginHead{const_cast<char*>("head"), nullptr, &hiddenPrev, 0};
    UList badBeginList{&badBeginHead, &badBeginHead, &badBeginHead, 1};
    status = Success;
    Require(RejectsKeepingErrno([&] { ulist_addItemBeginList_nid_postfix(&badBeginList, "x", 0, &status); }), "non-null head.previous is refused before begin insertion");
    Require(badBeginHead.previous == &hiddenPrev && badBeginList.head == &badBeginHead && badBeginList.size == 1, "bad head list remained unchanged");

    UList corruptEmptyEnd{nullptr, &badEndTail, nullptr, 0};
    Require(RejectsKeepingErrno([&] { ulist_addItemEndList_nid_postfix(&corruptEmptyEnd, "x", 0, &status); }), "empty list with non-null head is refused before end insertion");
    Require(corruptEmptyEnd.head == &badEndTail && corruptEmptyEnd.tail == nullptr && corruptEmptyEnd.size == 0, "corrupt empty end list remained unchanged");

    UList corruptEmptyCurrent{&badEndTail, nullptr, nullptr, 0};
    Require(RejectsKeepingErrno([&] { ulist_addItemEndList_nid_postfix(&corruptEmptyCurrent, "x", 0, &status); }), "empty list with non-null current is refused before end insertion");
    Require(corruptEmptyCurrent.current == &badEndTail && corruptEmptyCurrent.head == nullptr && corruptEmptyCurrent.size == 0, "corrupt empty current list remained unchanged");

    UList corruptEmptyBegin{nullptr, nullptr, &badBeginHead, 0};
    Require(RejectsKeepingErrno([&] { ulist_addItemBeginList_nid_postfix(&corruptEmptyBegin, "x", 0, &status); }), "empty list with non-null tail is refused before begin insertion");
    Require(corruptEmptyBegin.head == nullptr && corruptEmptyBegin.tail == &badBeginHead && corruptEmptyBegin.size == 0, "corrupt empty begin list remained unchanged");

    Require(heap.live.empty() && heap.unknownReleases == 0, "guest pointer refusals leak nothing");
    UnmapPages(pages, 2 * pageSize);
}

}

int main() {
    std::int32_t status = Success;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate_nid_no_patch, Reallocate_nid_no_patch, Release_nid_no_patch, &status);
    Require(status == Success, "the tracking allocator is installed");
    Order();
    SingleItemAtBegin();
    Contains();
    Removal();
    OwnedData();
    Refusals();
    Exhaustion();
    Enumeration();
    GuestPointers();
    u_cleanup_nid_postfix();
    std::puts("ICU list tests passed");
    return 0;
}
