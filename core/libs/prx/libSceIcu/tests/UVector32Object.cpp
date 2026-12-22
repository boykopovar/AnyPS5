#include "prx/libSceIcu/UVector32Object.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU UVector32 check failed at line %u\n", location.line());
    std::abort();
}

template<class TCall>
void RequireRejected(TCall call, std::source_location location = std::source_location::current()) {
    errno = 77;
    try {
        call();
    } catch (const std::invalid_argument&) {
        Require(errno == 77, location);
        return;
    }
    Require(false, location);
}

template<class TValue>
TValue* Unmapped() {
    return reinterpret_cast<TValue*>(std::uintptr_t{0x1000});
}

void* APS5_VABI Allocate(const void*, std::size_t size) {
    return std::malloc(size);
}

void* APS5_VABI Reallocate(const void*, void* block, std::size_t size) {
    return std::realloc(block, size);
}

void APS5_VABI Release(const void*, void* block) {
    std::free(block);
}

void Queries() {
    std::int32_t elements[] = {5, -6, 7};
    std::int32_t others[] = {5, -6, 8};
    Icu::UVector32Object vector{nullptr, 0, 3, 0, elements};
    Icu::UVector32Object other{nullptr, 2, 3, 0, others};
    Require(_ZNK6icu_689UVector324sizeEv_nid_postfix(&vector) == 0);
    Require(_ZNK6icu_689UVector3212lastElementiEv_nid_postfix(&vector) == 0);
    Require(_ZN6icu_689UVector32neERKS0__nid_postfix(&vector, &other) == 1);
    vector.count = 2;
    Require(_ZNK6icu_689UVector324sizeEv_nid_postfix(&vector) == 2);
    Require(_ZNK6icu_689UVector3212lastElementiEv_nid_postfix(&vector) == -6);
    Require(_ZN6icu_689UVector32neERKS0__nid_postfix(&vector, &other) == 0);
    vector.count = other.count = 3;
    Require(_ZN6icu_689UVector32neERKS0__nid_postfix(&vector, &other) == 1);
}

void Growth() {
    Icu::UVector32Object vector{};
    std::int32_t status = 0;
    for (std::int32_t value = 0; value < 1000; ++value) {
        Require(_ZN6icu_689UVector324pushEiR10UErrorCode_nid_postfix(&vector, value * 3, &status) == value * 3 && status == 0);
        Require(vector.count == value + 1 && vector.capacity >= vector.count);
    }
    Require(vector.capacity == 1024);
    for (std::int32_t value = 0; value < 1000; ++value) Require(vector.elements[value] == value * 3);
    Require(_ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(&vector, 1024, &status) == 1 && vector.capacity == 1024);
    Require(_ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(&vector, 5000, &status) == 1 && vector.capacity == 5000);
    uprv_free_nid_postfix(vector.elements);
}

void Limits() {
    std::int32_t elements[2]{};
    Icu::UVector32Object vector{nullptr, 2, 2, 2, elements};
    std::int32_t status = 0;
    Require(_ZN6icu_689UVector324pushEiR10UErrorCode_nid_postfix(&vector, 9, &status) == 9);
    Require(status == 15 && vector.count == 2 && vector.elements == elements);
    status = 0;
    Require(_ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(&vector, -1, &status) == 0 && status == 1);
    vector.maxCapacity = 0;
    Require(_ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(&vector, 3, &status) == 0 && status == 1);
    Require(_ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(&vector, 2, &status) == 1);
    status = 0;
    Require(_ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(&vector, INT32_MAX, &status) == 0 && status == 1);
    Require(vector.capacity == 2 && vector.elements == elements);
}

void Unreadable() {
    std::int32_t status = 0;
    RequireRejected([] { _ZNK6icu_689UVector324sizeEv_nid_postfix(Unmapped<Icu::UVector32Object>()); });
    RequireRejected([&] { _ZN6icu_689UVector324pushEiR10UErrorCode_nid_postfix(Unmapped<Icu::UVector32Object>(), 0, &status); });
    Icu::UVector32Object vector{};
    RequireRejected([&] { _ZN6icu_689UVector324pushEiR10UErrorCode_nid_postfix(&vector, 0, Unmapped<std::int32_t>()); });
}

}

int main() {
    std::int32_t status = 0;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    Require(status == 0);
    Queries();
    Growth();
    Limits();
    Unreadable();
}
