#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "ICU enumeration check failed at line %u\n", location.line());
    std::exit(EXIT_FAILURE);
}

template<typename TAction>
void Invalid(TAction action) {
    try { action(); } catch (const std::invalid_argument&) { return; }
    Require(false);
}

void Dispose(Icu::UEnumeration* enumeration) {
    if (enumeration->baseContext) free_nid_postfix(enumeration->baseContext);
    std::free(enumeration);
}

const char* APS5_VABI FailedNext_nid_no_patch(Icu::UEnumeration*, std::int32_t* length, std::int32_t* status) {
    *length = 1;
    *status = 1;
    return "a";
}

bool failReallocation = false;
int liveBlocks = 0;

void* APS5_VABI HeapAllocate_nid_no_patch(std::size_t size) {
    auto* memory = std::malloc(size);
    if (memory) ++liveBlocks;
    return memory;
}

void APS5_VABI HeapFree_nid_no_patch(void* memory) {
    if (memory) --liveBlocks;
    std::free(memory);
}

void* APS5_VABI HeapCalloc_nid_no_patch(std::size_t count, std::size_t size) {
    auto* memory = std::calloc(count, size);
    if (memory) ++liveBlocks;
    return memory;
}

void* APS5_VABI HeapReallocate_nid_no_patch(void* memory, std::size_t size) {
    if (failReallocation) return nullptr;
    auto* result = std::realloc(memory, size);
    if (result && !memory) ++liveBlocks;
    return result;
}

void* APS5_VABI HeapAlign_nid_no_patch(std::size_t, std::size_t) {
    return nullptr;
}

void* APS5_VABI HeapRealign_nid_no_patch(void*, std::size_t, std::size_t) {
    return nullptr;
}

int APS5_VABI HeapPosixAlign_nid_no_patch(void**, std::size_t, std::size_t) {
    return 12;
}

void FailedGrowth() {
    const std::string longText(100, 'y');
    const char* strings[] = {"ab", longText.c_str()};
    std::int32_t status = 0;
    std::int32_t length = 0;
    auto* chars = uenum_openCharStringsEnumeration_nid_postfix(strings, 2, &status);
    Require(chars && !status);
    Require(std::u16string(uenum_unextDefault_nid_postfix(chars, &length, &status)) == u"ab" && length == 2);
    auto* firstBuffer = chars->baseContext;
    Require(firstBuffer && liveBlocks == 1);
    failReallocation = true;
    Require(!uenum_unextDefault_nid_postfix(chars, &length, &status) && status == 7);
    failReallocation = false;
    Require(chars->baseContext == firstBuffer && liveBlocks == 1);
    uenum_close_nid_postfix(chars);
    Require(liveBlocks == 0);
}

const char* APS5_VABI OverflowNext_nid_no_patch(Icu::UEnumeration*, std::int32_t* length, std::int32_t*) {
    *length = std::numeric_limits<std::int32_t>::max();
    return "a";
}

}

int main() {
    const std::array<void*, 10> heap{reinterpret_cast<void*>(HeapAllocate_nid_no_patch), reinterpret_cast<void*>(HeapFree_nid_no_patch),
        reinterpret_cast<void*>(HeapCalloc_nid_no_patch), reinterpret_cast<void*>(HeapReallocate_nid_no_patch),
        reinterpret_cast<void*>(HeapAlign_nid_no_patch), reinterpret_cast<void*>(HeapRealign_nid_no_patch),
        reinterpret_cast<void*>(HeapPosixAlign_nid_no_patch)};
    ApplicationHeapRegister_nid_no_patch(heap.data());
    FailedGrowth();
    std::int32_t status = 0;
    Require(!uenum_openCharStringsEnumeration_nid_postfix(nullptr, -1, &status) && !status);
    Require(!uenum_openUCharStringsEnumeration_nid_postfix(nullptr, 1, &status) && !status);
    auto* empty = uenum_openCharStringsEnumeration_nid_postfix(nullptr, 0, &status);
    std::int32_t length = 99;
    Require(!uenum_unextDefault_nid_postfix(empty, &length, &status) && length == 0 && !status);
    Dispose(empty);
    status = 1;
    Require(!uenum_openUCharStringsEnumeration_nid_postfix(nullptr, 0, &status) && status == 1);
    status = -128;
    const std::string longText(100, 'z');
    const char* strings[] = {"abc", "", "\xff", longText.c_str()};
    auto* chars = uenum_openCharStringsEnumeration_nid_postfix(strings, 4, &status);
    Require(chars && status == -128);
    auto* text = uenum_unextDefault_nid_postfix(chars, &length, &status);
    Require(length == 3 && std::u16string(text) == u"abc");
    auto* firstBuffer = chars->baseContext;
    text = uenum_unextDefault_nid_postfix(chars, nullptr, &status);
    Require(text[0] == 0 && chars->baseContext == firstBuffer);
    text = uenum_unextDefault_nid_postfix(chars, &length, &status);
    Require(length == 1 && text[0] == 0xff && text[1] == 0);
    text = uenum_unextDefault_nid_postfix(chars, &length, &status);
    Require(length == 100 && std::u16string(text) == std::u16string(100, u'z'));
    length = 37;
    Require(!uenum_unextDefault_nid_postfix(chars, &length, &status) && length == 0);
    status = 1;
    uenum_reset_nid_postfix(chars, &status);
    Require(!uenum_unextDefault_nid_postfix(chars, &length, &status));
    status = 0;
    uenum_reset_nid_postfix(chars, &status);
    Require(std::u16string(uenum_unextDefault_nid_postfix(chars, nullptr, &status)) == u"abc");
    Dispose(chars);
    const char16_t* units[] = {u"abc", u"a\u00e9b", u"", u"last"};
    auto* unicode = uenum_openUCharStringsEnumeration_nid_postfix(units, 4, &status);
    const auto* bytes = uenum_nextDefault_nid_postfix(unicode, &length, &status);
    Require(length == 3 && !std::strcmp(bytes, "abc"));
    bytes = uenum_nextDefault_nid_postfix(unicode, &length, &status);
    Require(length == 3 && bytes[0] == 'a' && bytes[1] == 0 && bytes[2] == 'b' && bytes[3] == 0);
    bytes = uenum_nextDefault_nid_postfix(unicode, &length, &status);
    Require(length == 0 && !bytes[0]);
    bytes = uenum_nextDefault_nid_postfix(unicode, &length, &status);
    Require(length == 4 && !std::strcmp(bytes, "last"));
    Require(!uenum_nextDefault_nid_postfix(unicode, &length, &status) && length == 4);
    uenum_reset_nid_postfix(unicode, &status);
    Invalid([&] { uenum_nextDefault_nid_postfix(unicode, nullptr, &status); });
    Dispose(unicode);
    Icu::UEnumeration unsupported{};
    length = 17;
    Require(!uenum_unextDefault_nid_postfix(&unsupported, &length, &status) && length == 0 && status == 16);
    status = 0;
    length = 17;
    Require(!uenum_nextDefault_nid_postfix(&unsupported, &length, &status) && length == 17 && status == 16);
    status = 0;
    uenum_reset_nid_postfix(&unsupported, &status);
    Require(status == 16);
    uenum_reset_nid_postfix(nullptr, nullptr);
    Invalid([&] { uenum_unextDefault_nid_postfix(nullptr, &length, &status); });
    Invalid([] { uenum_openCharStringsEnumeration_nid_postfix(nullptr, 0, nullptr); });
    unsupported.next = FailedNext_nid_no_patch;
    status = 1;
    text = uenum_unextDefault_nid_postfix(&unsupported, &length, &status);
    Require(text && text[0] == u'a' && text[1] == 0 && length == 1 && status == 1);
    unsupported.next = OverflowNext_nid_no_patch;
    Invalid([&] { uenum_unextDefault_nid_postfix(&unsupported, &length, &status); });
    if (unsupported.baseContext) free_nid_postfix(unsupported.baseContext);
    status = 0;
    const char16_t* testStrings[] = {u"one", u"two"};
    auto* closedEnum = uenum_openUCharStringsEnumeration_nid_postfix(testStrings, 2, &status);
    Require(closedEnum && !status);
    const auto* item = uenum_nextDefault_nid_postfix(closedEnum, &length, &status);
    Require(item && !status && !std::strcmp(item, "one"));
    uenum_close_nid_postfix(closedEnum);
    std::puts("ICU enumeration tests passed");
}
