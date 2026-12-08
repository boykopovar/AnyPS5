#include "prx/libSceNpCppWebApi/include/Api.hpp"
#include "prx/libSceNpCppWebApi/include/Internal.hpp"
#include "NpCppWebApiFixture.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <cstdio>
#include <source_location>
#include <string>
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

namespace {

void Require(bool value, std::source_location at = std::source_location::current()) {
    if (!value) {
        std::fprintf(stderr, "requirement failed at %s:%u\n", at.file_name(), at.line());
        std::abort();
    }
}

constexpr std::size_t kStringSize = 0x20;
constexpr std::size_t kGuardSize = 0x10;
constexpr std::size_t kReferenceCountOffset = 0x00;
constexpr std::size_t kBufferOffset = 0x08;
constexpr std::size_t kBufferSizeOffset = 0x10;
constexpr std::size_t kLibContextOffset = 0x18;
constexpr int kStringInvalidArgument = static_cast<int>(0x80553503);
constexpr unsigned char kFill = 0xA5;

constexpr std::size_t kVectorSize = 0x48;
constexpr std::size_t kVectorReferenceCountOffset = 0x38;
constexpr std::size_t kObjectOffset = 0x00;
constexpr std::size_t kBodyMagicOffset = 0x00;
constexpr std::size_t kBodyLibContextOffset = 0x08;
constexpr std::size_t kBodyReferenceCountOffset = 0x30;
constexpr std::size_t kBodyElementKindOffset = 0x34;
constexpr std::size_t kBodyElementsOffset = 0x38;
constexpr std::size_t kBodySizeOffset = 0x40;

constexpr std::size_t kIteratorSize = 0x10;
constexpr std::size_t kIteratorReferenceCountOffset = 0x00;
constexpr std::size_t kIteratorElementOffset = 0x08;

struct Storage {
    alignas(8) unsigned char bytes[kStringSize + kGuardSize];
};

struct VectorStorage {
    alignas(8) unsigned char bytes[kVectorSize + kGuardSize];
};

struct IteratorStorage {
    alignas(8) unsigned char bytes[kIteratorSize + kGuardSize];
};

template <typename TValue>
TValue Load(const Storage& storage, std::size_t offset) {
    TValue value;
    std::memcpy(&value, storage.bytes + offset, sizeof(value));
    return value;
}

template <typename TValue>
void Store(Storage& storage, std::size_t offset, TValue value) {
    std::memcpy(storage.bytes + offset, &value, sizeof(value));
}

template <typename TValue>
TValue LoadBody(const void* body, std::size_t offset) {
    TValue value;
    std::memcpy(&value, static_cast<const unsigned char*>(body) + offset, sizeof(value));
    return value;
}

bool GuardIntact(const Storage& storage) {
    for (std::size_t i = kStringSize; i < sizeof(storage.bytes); i++) {
        if (storage.bytes[i] != kFill) return false;
    }
    return true;
}

bool VectorGuardIntact(const VectorStorage& storage) {
    for (std::size_t i = kVectorSize; i < sizeof(storage.bytes); i++) {
        if (storage.bytes[i] != kFill) return false;
    }
    return true;
}

bool IteratorGuardIntact(const IteratorStorage& storage) {
    for (std::size_t i = kIteratorSize; i < sizeof(storage.bytes); i++) {
        if (storage.bytes[i] != kFill) return false;
    }
    return true;
}

template <typename TValue>
TValue LoadIterator(const IteratorStorage& storage, std::size_t offset) {
    TValue value;
    std::memcpy(&value, storage.bytes + offset, sizeof(value));
    return value;
}

void TestConstructedStringIsEmpty() {
    NpCppWebApiTest::LibContext libContext;
    Storage storage;
    std::memset(storage.bytes, kFill, sizeof(storage.bytes));

    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(reinterpret_cast<CommonString*>(storage.bytes), libContext.value());
    Require(Load<std::int32_t>(storage, kReferenceCountOffset) == 0);
    Require(Load<char*>(storage, kBufferOffset) == nullptr);
    Require(Load<std::uint64_t>(storage, kBufferSizeOffset) == 0);
    Require(Load<void*>(storage, kLibContextOffset) == libContext.value());
    Require(GuardIntact(storage));
    Require(_ZNK3sce2Np9CppWebApi6Common6String4sizeEv(reinterpret_cast<const CommonString*>(storage.bytes)) == 0);
    Require(_ZNK3sce2Np9CppWebApi6Common6String6lengthEv(reinterpret_cast<const CommonString*>(storage.bytes)) == 0);

    const char* text = _ZNK3sce2Np9CppWebApi6Common6String5c_strEv(reinterpret_cast<const CommonString*>(storage.bytes));
    Require(text != nullptr && text[0] == '\0');

    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(reinterpret_cast<CommonString*>(storage.bytes));
    Require(Load<char*>(storage, kBufferOffset) == nullptr);
    Require(Load<std::uint64_t>(storage, kBufferSizeOffset) == 0);
    Require(GuardIntact(storage));
}

void TestNullLibContextIsStored() {
    Storage storage;
    std::memset(storage.bytes, kFill, sizeof(storage.bytes));

    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(reinterpret_cast<CommonString*>(storage.bytes), nullptr);
    Require(Load<void*>(storage, kLibContextOffset) == nullptr);
    Require(Load<char*>(storage, kBufferOffset) == nullptr);
    Require(_ZNK3sce2Np9CppWebApi6Common6String5c_strEv(reinterpret_cast<const CommonString*>(storage.bytes))[0] == '\0');
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(reinterpret_cast<CommonString*>(storage.bytes));

}

void TestAppendBuildsAndClearsBuffer() {
    NpCppWebApiTest::LibContext libContext;
    Storage storage;
    std::memset(storage.bytes, kFill, sizeof(storage.bytes));
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(reinterpret_cast<CommonString*>(storage.bytes), libContext.value());

    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(reinterpret_cast<CommonString*>(storage.bytes), "rank") == 0);
    Require(std::strcmp(_ZNK3sce2Np9CppWebApi6Common6String5c_strEv(reinterpret_cast<const CommonString*>(storage.bytes)), "rank") == 0);
    Require(Load<std::uint64_t>(storage, kBufferSizeOffset) == 5);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(reinterpret_cast<CommonString*>(storage.bytes), "ing") == 0);
    Require(std::strcmp(_ZNK3sce2Np9CppWebApi6Common6String5c_strEv(reinterpret_cast<const CommonString*>(storage.bytes)), "ranking") == 0);
    Require(Load<std::uint64_t>(storage, kBufferSizeOffset) == 8);
    Require(Load<char*>(storage, kBufferOffset) != nullptr);
    Require(GuardIntact(storage));

    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(reinterpret_cast<CommonString*>(storage.bytes));
    Require(Load<char*>(storage, kBufferOffset) == nullptr);
    Require(Load<std::uint64_t>(storage, kBufferSizeOffset) == 0);
    Require(GuardIntact(storage));
}

void TestAppendNullKeepsEmpty() {
    NpCppWebApiTest::LibContext libContext;
    Storage storage;
    std::memset(storage.bytes, kFill, sizeof(storage.bytes));

    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(reinterpret_cast<CommonString*>(storage.bytes), libContext.value());
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(reinterpret_cast<CommonString*>(storage.bytes), nullptr) == kStringInvalidArgument);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(reinterpret_cast<CommonString*>(storage.bytes), "") == 0);
    Require(Load<char*>(storage, kBufferOffset) == nullptr);
    Require(_ZNK3sce2Np9CppWebApi6Common6String5c_strEv(reinterpret_cast<const CommonString*>(storage.bytes))[0] == '\0');
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(reinterpret_cast<CommonString*>(storage.bytes));

}

void TestStringCopyFromAndObservers() {
    NpCppWebApiTest::LibContext libContext;
    NpCppWebApiTest::LibContext sourceContext;
    Storage storage;
    Storage source;
    std::memset(storage.bytes, kFill, sizeof(storage.bytes));
    std::memset(source.bytes, kFill, sizeof(source.bytes));

    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(reinterpret_cast<CommonString*>(storage.bytes), libContext.value());
    Require(_ZN3sce2Np9CppWebApi6Common6String8copyFromEPKc(reinterpret_cast<CommonString*>(storage.bytes), "alpha") == 0);
    Require(Load<std::uint64_t>(storage, kBufferSizeOffset) == 6);
    Require(_ZNK3sce2Np9CppWebApi6Common6String4sizeEv(reinterpret_cast<const CommonString*>(storage.bytes)) == 5);
    Require(_ZNK3sce2Np9CppWebApi6Common6String6lengthEv(reinterpret_cast<const CommonString*>(storage.bytes)) == 5);
    Require(std::strcmp(_ZNK3sce2Np9CppWebApi6Common6String5c_strEv(reinterpret_cast<const CommonString*>(storage.bytes)), "alpha") == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6String8copyFromEPKc(reinterpret_cast<CommonString*>(storage.bytes), nullptr) == kStringInvalidArgument);
    Require(std::strcmp(_ZNK3sce2Np9CppWebApi6Common6String5c_strEv(reinterpret_cast<const CommonString*>(storage.bytes)), "alpha") == 0);

    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(reinterpret_cast<CommonString*>(source.bytes), sourceContext.value());
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(reinterpret_cast<CommonString*>(source.bytes), "beta") == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6String8copyFromERKS3_(reinterpret_cast<CommonString*>(storage.bytes), reinterpret_cast<const CommonString*>(source.bytes)) == 0);
    Require(std::strcmp(_ZNK3sce2Np9CppWebApi6Common6String5c_strEv(reinterpret_cast<const CommonString*>(storage.bytes)), "beta") == 0);
    Require(Load<std::uint64_t>(storage, kBufferSizeOffset) == 5);
    Require(_ZN3sce2Np9CppWebApi6Common6StringeqERKS3_(reinterpret_cast<const CommonString*>(storage.bytes), reinterpret_cast<const CommonString*>(source.bytes)) == 1);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendERKS3_(reinterpret_cast<CommonString*>(storage.bytes), reinterpret_cast<const CommonString*>(source.bytes)) == 0);
    Require(std::strcmp(_ZNK3sce2Np9CppWebApi6Common6String5c_strEv(reinterpret_cast<const CommonString*>(storage.bytes)), "betabeta") == 0);

    Storage emptySource;
    std::memset(emptySource.bytes, kFill, sizeof(emptySource.bytes));
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(reinterpret_cast<CommonString*>(emptySource.bytes), sourceContext.value());
    Require(_ZN3sce2Np9CppWebApi6Common6String8copyFromERKS3_(reinterpret_cast<CommonString*>(storage.bytes), reinterpret_cast<const CommonString*>(emptySource.bytes)) == 0);
    Require(Load<char*>(storage, kBufferOffset) == nullptr);
    Require(Load<std::uint64_t>(storage, kBufferSizeOffset) == 0);

    Storage contextLess;
    std::memset(contextLess.bytes, kFill, sizeof(contextLess.bytes));
    _ZN3sce2Np9CppWebApi6Common6StringC1Ev(reinterpret_cast<CommonString*>(contextLess.bytes));
    Require(Load<void*>(contextLess, kLibContextOffset) == nullptr);
    Require(_ZN3sce2Np9CppWebApi6Common6String8copyFromERKS3_(reinterpret_cast<CommonString*>(contextLess.bytes), reinterpret_cast<const CommonString*>(source.bytes)) == 0);
    Require(Load<void*>(contextLess, kLibContextOffset) == sourceContext.value());

    Storage emptyContextLess;
    std::memset(emptyContextLess.bytes, kFill, sizeof(emptyContextLess.bytes));
    _ZN3sce2Np9CppWebApi6Common6StringC1Ev(reinterpret_cast<CommonString*>(emptyContextLess.bytes));
    Require(_ZN3sce2Np9CppWebApi6Common6String8copyFromERKS3_(reinterpret_cast<CommonString*>(emptyContextLess.bytes), reinterpret_cast<const CommonString*>(emptySource.bytes)) == 0);
    Require(Load<void*>(emptyContextLess, kLibContextOffset) == sourceContext.value());
    Require(Load<char*>(emptyContextLess, kBufferOffset) == nullptr);

    _ZN3sce2Np9CppWebApi6Common6String5clearEv(reinterpret_cast<CommonString*>(contextLess.bytes));
    _ZN3sce2Np9CppWebApi6Common6String10setContextEPNS2_10LibContextE(reinterpret_cast<CommonString*>(contextLess.bytes), libContext.value());
    Require(Load<void*>(contextLess, kLibContextOffset) == libContext.value());
    Require(Load<std::int32_t>(contextLess, kReferenceCountOffset) == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6String21intrusive_ptr_add_refEPS3_(reinterpret_cast<CommonString*>(contextLess.bytes)) == 1);
    Require(_ZN3sce2Np9CppWebApi6Common6String21intrusive_ptr_add_refEPS3_(reinterpret_cast<CommonString*>(contextLess.bytes)) == 2);
    Require(_ZN3sce2Np9CppWebApi6Common6String21intrusive_ptr_sub_refEPS3_(reinterpret_cast<CommonString*>(contextLess.bytes)) == 2);
    Require(Load<std::int32_t>(contextLess, kReferenceCountOffset) == 1);

    _ZN3sce2Np9CppWebApi6Common6String5clearEv(reinterpret_cast<CommonString*>(storage.bytes));
    Require(Load<char*>(storage, kBufferOffset) == nullptr);
    Require(Load<std::uint64_t>(storage, kBufferSizeOffset) == 0);
    Require(_ZNK3sce2Np9CppWebApi6Common6String5emptyEv(reinterpret_cast<const CommonString*>(storage.bytes)) == 1);
    Require(_ZN3sce2Np9CppWebApi6Common6StringeqERKS3_(reinterpret_cast<const CommonString*>(storage.bytes), reinterpret_cast<const CommonString*>(emptySource.bytes)) == 1);

    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(reinterpret_cast<CommonString*>(storage.bytes));
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(reinterpret_cast<CommonString*>(source.bytes));
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(reinterpret_cast<CommonString*>(emptySource.bytes));
    _ZN3sce2Np9CppWebApi6Common6StringD2Ev(reinterpret_cast<CommonString*>(contextLess.bytes));
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(reinterpret_cast<CommonString*>(emptyContextLess.bytes));
    Require(GuardIntact(storage) && GuardIntact(source));
}

void TestVectorPushBackCopiesStringContent() {
    NpCppWebApiTest::LibContext libContext;
    VectorStorage vector;
    Storage element;
    std::memset(vector.bytes, kFill, sizeof(vector.bytes));
    std::memset(element.bytes, kFill, sizeof(element.bytes));

    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(reinterpret_cast<IntrusivePtr*>(vector.bytes), libContext.value());
    Require(VectorGuardIntact(vector));
    std::int32_t referenceCount;
    std::memcpy(&referenceCount, vector.bytes + kVectorReferenceCountOffset, sizeof(referenceCount));
    Require(referenceCount == 0);

    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(reinterpret_cast<CommonString*>(element.bytes), libContext.value());
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(reinterpret_cast<CommonString*>(element.bytes), "privilege") == 0);
    char* elementBuffer = Load<char*>(element, kBufferOffset);
    Require(elementBuffer != nullptr);

    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(reinterpret_cast<IntrusivePtr*>(vector.bytes), element.bytes) == 0);

    void* body;
    std::memcpy(&body, vector.bytes + kObjectOffset, sizeof(body));
    Require(body != nullptr);
    Require(LoadBody<std::int32_t>(body, kBodyReferenceCountOffset) == 1);
    Require(LoadBody<std::int32_t>(body, kBodyElementKindOffset) == 2);
    Require(LoadBody<std::uint64_t>(body, kBodySizeOffset) == 1);

    void* elements = LoadBody<void*>(body, kBodyElementsOffset);
    char* storedBuffer;
    std::memcpy(&storedBuffer, static_cast<unsigned char*>(elements) + kBufferOffset, sizeof(storedBuffer));
    Require(storedBuffer != nullptr);
    Require(storedBuffer != elementBuffer);
    Require(std::strcmp(storedBuffer, "privilege") == 0);

    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(reinterpret_cast<CommonString*>(element.bytes));
    Require(std::strcmp(storedBuffer, "privilege") == 0);

    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(reinterpret_cast<IntrusivePtr*>(vector.bytes));
    Require(VectorGuardIntact(vector));
}

void TestVectorIterationVisitsStringsInOrder() {
    NpCppWebApiTest::LibContext libContext;
    VectorStorage vector;
    IteratorStorage first;
    IteratorStorage last;
    std::memset(vector.bytes, kFill, sizeof(vector.bytes));
    std::memset(first.bytes, kFill, sizeof(first.bytes));
    std::memset(last.bytes, kFill, sizeof(last.bytes));
    auto* self = reinterpret_cast<IntrusivePtr*>(vector.bytes);
    auto* firstIterator = reinterpret_cast<CommonIterator*>(first.bytes);
    auto* lastIterator = reinterpret_cast<CommonIterator*>(last.bytes);

    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(self, libContext.value());
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE5beginEv(firstIterator, self) == firstIterator);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE3endEv(lastIterator, self) == lastIterator);
    Require(!_ZNK3sce2Np9CppWebApi6Common8IteratorINS2_6StringEEneERKS5_(firstIterator, lastIterator));

    const char* const texts[] = {"first", "second", "third"};
    for (const char* text : texts) {
        Storage element;
        std::memset(element.bytes, kFill, sizeof(element.bytes));
        _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(reinterpret_cast<CommonString*>(element.bytes), libContext.value());
        Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(reinterpret_cast<CommonString*>(element.bytes), text) == 0);
        Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(self, element.bytes) == 0);
        _ZN3sce2Np9CppWebApi6Common6StringD1Ev(reinterpret_cast<CommonString*>(element.bytes));
    }

    std::memset(first.bytes, kFill, sizeof(first.bytes));
    std::memset(last.bytes, kFill, sizeof(last.bytes));
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE5beginEv(firstIterator, self);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE3endEv(lastIterator, self);
    Require(LoadIterator<std::int32_t>(first, kIteratorReferenceCountOffset) == 0);
    Require(LoadIterator<std::int32_t>(last, kIteratorReferenceCountOffset) == 0);
    Require(LoadIterator<unsigned char*>(last, kIteratorElementOffset) - LoadIterator<unsigned char*>(first, kIteratorElementOffset) == 3 * kStringSize);
    Require(IteratorGuardIntact(first) && IteratorGuardIntact(last));

    std::size_t visited = 0;
    while (_ZNK3sce2Np9CppWebApi6Common8IteratorINS2_6StringEEneERKS5_(firstIterator, lastIterator)) {
        Require(visited < 3);
        const CommonString* element = _ZNK3sce2Np9CppWebApi6Common8IteratorINS2_6StringEEdeEv(firstIterator);
        Require(static_cast<const void*>(element) == LoadIterator<void*>(first, kIteratorElementOffset));
        Require(std::strcmp(_ZNK3sce2Np9CppWebApi6Common6String5c_strEv(element), texts[visited]) == 0);
        Require(_ZN3sce2Np9CppWebApi6Common8IteratorINS2_6StringEEppEv(firstIterator) == firstIterator);
        ++visited;
    }
    Require(visited == 3);
    Require(IteratorGuardIntact(first));

    _ZN3sce2Np9CppWebApi6Common13ConstIteratorINS2_6StringEED2Ev(firstIterator);
    _ZN3sce2Np9CppWebApi6Common13ConstIteratorINS2_6StringEED2Ev(lastIterator);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(self);
    Require(VectorGuardIntact(vector));
}

bool BeginThrows(const IntrusivePtr* vector) {
    IteratorStorage iterator;
    try {
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE5beginEv(reinterpret_cast<CommonIterator*>(iterator.bytes), vector);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

bool EndThrows(const IntrusivePtr* vector) {
    IteratorStorage iterator;
    try {
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE3endEv(reinterpret_cast<CommonIterator*>(iterator.bytes), vector);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void TestVectorIterationRejectsOtherBodies() {
    NpCppWebApiTest::LibContext libContext;
    VectorStorage vector;
    std::memset(vector.bytes, kFill, sizeof(vector.bytes));
    auto* self = reinterpret_cast<IntrusivePtr*>(vector.bytes);
    const IntrusivePtr empty{nullptr, nullptr, libContext.value()};
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V112JoinableUserEEEEC1EPNS2_10LibContextE(self, libContext.value());
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V112JoinableUserEEEE8pushBackERKS8_(self, &empty) == 0);
    Require(BeginThrows(self));
    Require(EndThrows(self));
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V112JoinableUserEEEED1Ev(self);
}

void TestStringEmptyAndEquals() {
    NpCppWebApiTest::LibContext libContext;
    Storage storage;
    std::memset(storage.bytes, kFill, sizeof(storage.bytes));

    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(reinterpret_cast<CommonString*>(storage.bytes), libContext.value());
    Require(_ZNK3sce2Np9CppWebApi6Common6String5emptyEv(reinterpret_cast<const CommonString*>(storage.bytes)) == 1);
    Require(_ZN3sce2Np9CppWebApi6Common6StringeqEPKc(reinterpret_cast<const CommonString*>(storage.bytes), "rank") == 0);

    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(reinterpret_cast<CommonString*>(storage.bytes), "rank") == 0);
    Require(_ZNK3sce2Np9CppWebApi6Common6String5emptyEv(reinterpret_cast<const CommonString*>(storage.bytes)) == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6StringeqEPKc(reinterpret_cast<const CommonString*>(storage.bytes), "rank") == 1);
    Require(_ZN3sce2Np9CppWebApi6Common6StringeqEPKc(reinterpret_cast<const CommonString*>(storage.bytes), "rank2") == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6StringeqEPKc(reinterpret_cast<const CommonString*>(storage.bytes), nullptr) == 0);
    Require(GuardIntact(storage));

    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(reinterpret_cast<CommonString*>(storage.bytes));
}

int g_elementDeleterCalls = 0;
void APS5_VABI ElementDeleter(void*) { ++g_elementDeleterCalls; }

void TestIntrusivePtrVectorPushBack() {
    NpCppWebApiTest::LibContext libContext;
    VectorStorage vector;
    std::memset(vector.bytes, kFill, sizeof(vector.bytes));

    alignas(8) unsigned char element[0x18];
    alignas(8) unsigned char elementObject[0x10];
    std::memset(element, 0, sizeof(element));
    std::memset(elementObject, 0, sizeof(elementObject));
    g_elementDeleterCalls = 0;

    void* object = elementObject;
    auto* deleter = &ElementDeleter;
    std::memcpy(element + 0x00, &object, sizeof(void*));
    std::memcpy(element + 0x08, &deleter, sizeof(void*));
    std::memcpy(element + 0x10, libContext.value(), sizeof(void*));

    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V112JoinableUserEEEEC1EPNS2_10LibContextE(reinterpret_cast<IntrusivePtr*>(vector.bytes), libContext.value());
    Require(VectorGuardIntact(vector));

    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V112JoinableUserEEEE8pushBackERKS8_(reinterpret_cast<IntrusivePtr*>(vector.bytes), element) == 0);

    void* body;
    std::memcpy(&body, vector.bytes + kObjectOffset, sizeof(body));
    Require(body != nullptr);
    Require(LoadBody<std::int32_t>(body, kBodyReferenceCountOffset) == 1);
    Require(LoadBody<std::int32_t>(body, kBodyElementKindOffset) == 1);
    Require(LoadBody<std::uint64_t>(body, kBodySizeOffset) == 1);
    Require(*reinterpret_cast<std::int32_t*>(elementObject) == 1);

    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V112JoinableUserEEEED1Ev(reinterpret_cast<IntrusivePtr*>(vector.bytes));
    Require(g_elementDeleterCalls == 1);
    Require(VectorGuardIntact(vector));
}

void TestOfflineResponses() {
    Require(_ZNK3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V130PostPlayerSessionsResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEE11hasResponseEv() == 0);
    Require(_ZN3sce2Np9CppWebApi14SessionManager2V117PlayerSessionsApi17getPlayerSessionsEiRKNS4_28ParameterToGetPlayerSessionsERNS1_6Common11TransactionINS8_12IntrusivePtrINS3_29GetPlayerSessionsResponseBodyEEENSA_INS8_18ResponseHeaderBaseEEEEE() == static_cast<int>(0x80552907));
    Require(_ZN3sce2Np9CppWebApi14SessionManager2V117PlayerSessionsApi26setPlayerSessionPropertiesEiRKNS4_37ParameterToSetPlayerSessionPropertiesERNS1_6Common11TransactionINS8_15DefaultResponseENS8_12IntrusivePtrINS8_18ResponseHeaderBaseEEEEE() == static_cast<int>(0x80552907));
}

unsigned TestAppendAliased() {
    constexpr std::size_t lengths[] = {0, 1, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 128, 129};
    unsigned cases = 0, failures = 0, grown = 0;
    NpCppWebApiTest::LibContext context;
    for (const auto length : lengths) {
        std::string initial(length, 'a');
        for (std::size_t index = 0; index < length; ++index) initial[index] = static_cast<char>('a' + index % 26);
        for (std::size_t offset = 0; offset <= length; ++offset) {
            Storage storage;
            std::memset(storage.bytes, kFill, sizeof(storage.bytes));
            _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(reinterpret_cast<CommonString*>(storage.bytes), context.value());
            Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(reinterpret_cast<CommonString*>(storage.bytes), initial.c_str()) == 0);
            const char* source = _ZNK3sce2Np9CppWebApi6Common6String5c_strEv(reinterpret_cast<const CommonString*>(storage.bytes)) + offset;
            const std::string expected = initial + initial.substr(offset);
            const auto oldCapacity = Load<std::uint64_t>(storage, kBufferSizeOffset);
            Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(reinterpret_cast<CommonString*>(storage.bytes), source) == 0);
            const auto capacity = Load<std::uint64_t>(storage, kBufferSizeOffset);
            grown += capacity != oldCapacity;
            ++cases;
            if (std::memcmp(_ZNK3sce2Np9CppWebApi6Common6String5c_strEv(reinterpret_cast<const CommonString*>(storage.bytes)), expected.c_str(), expected.size() + 1) != 0) {
                if (failures == 0) std::fprintf(stderr, "aliased append corrupted length=%zu offset=%zu\n", length, offset);
                ++failures;
            }
            Require(GuardIntact(storage));
            Require(Load<void*>(storage, kLibContextOffset) == context.value());
            Require(Load<std::int32_t>(storage, kReferenceCountOffset) == 0);
            _ZN3sce2Np9CppWebApi6Common6StringD1Ev(reinterpret_cast<CommonString*>(storage.bytes));
            Require(GuardIntact(storage));
        }
    }
    std::printf("aliased append: %u cases, %u growths, %u corrupt results\n", cases, grown, failures);
    Require(grown != 0);
    return failures;
}

unsigned TestVectorAliased() {
    unsigned cases = 0, moves = 0;
    for (unsigned sourceIndex = 0; sourceIndex < 4; ++sourceIndex) {
        NpCppWebApiTest::LibContext context;
        VectorStorage vector;
        Storage element;
        std::memset(vector.bytes, kFill, sizeof(vector.bytes));
        std::memset(element.bytes, kFill, sizeof(element.bytes));
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(reinterpret_cast<IntrusivePtr*>(vector.bytes), context.value());
        _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(reinterpret_cast<CommonString*>(element.bytes), context.value());
        Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(reinterpret_cast<CommonString*>(element.bytes), "independent string payload") == 0);
        for (unsigned index = 0; index < 4; ++index)
            Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(reinterpret_cast<IntrusivePtr*>(vector.bytes), element.bytes) == 0);
        void* body = LoadBody<void*>(vector.bytes, kObjectOffset);
        for (unsigned size = 4; size < 129; ++size) {
            auto* before = LoadBody<unsigned char*>(body, kBodyElementsOffset);
            const auto oldAddress = reinterpret_cast<std::uintptr_t>(before);
            const void* source = before + sourceIndex * kStringSize;
            Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(reinterpret_cast<IntrusivePtr*>(vector.bytes), source) == 0);
            auto* after = LoadBody<unsigned char*>(body, kBodyElementsOffset);
            moves += reinterpret_cast<std::uintptr_t>(after) != oldAddress;
            Require(LoadBody<std::uint64_t>(body, kBodySizeOffset) == size + 1);
            const char* original = LoadBody<char*>(after + sourceIndex * kStringSize, kBufferOffset);
            const char* copy = LoadBody<char*>(after + size * kStringSize, kBufferOffset);
            Require(original != copy && std::strcmp(copy, "independent string payload") == 0);
            Require(LoadBody<void*>(after + size * kStringSize, kLibContextOffset) == context.value());
            Require(LoadBody<std::int32_t>(after + size * kStringSize, kReferenceCountOffset) == 0);
            ++cases;
        }
        _ZN3sce2Np9CppWebApi6Common6StringD1Ev(reinterpret_cast<CommonString*>(element.bytes));
        const auto* elements = LoadBody<unsigned char*>(body, kBodyElementsOffset);
        for (unsigned index = 0; index < 129; ++index) {
            Require(std::strcmp(LoadBody<char*>(elements + index * kStringSize, kBufferOffset), "independent string payload") == 0);
        }
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(reinterpret_cast<IntrusivePtr*>(vector.bytes));
        Require(GuardIntact(element) && VectorGuardIntact(vector));
    }
    std::printf("aliased string vector: %u insertions, %u moved growths\n", cases, moves);
    return 0;
}

}

void TestVectorCopyFromStrings() {
    NpCppWebApiTest::LibContext sourceContext;
    NpCppWebApiTest::LibContext targetContext;
    VectorStorage source;
    VectorStorage target;
    Storage element;
    std::memset(source.bytes, kFill, sizeof(source.bytes));
    std::memset(target.bytes, kFill, sizeof(target.bytes));
    std::memset(element.bytes, kFill, sizeof(element.bytes));

    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(reinterpret_cast<IntrusivePtr*>(source.bytes), sourceContext.value());
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(reinterpret_cast<IntrusivePtr*>(target.bytes), targetContext.value());
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(reinterpret_cast<CommonString*>(element.bytes), sourceContext.value());
    const char* payload = "copied string element";
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(reinterpret_cast<CommonString*>(element.bytes), payload) == 0);
    for (unsigned index = 0; index < 3; ++index)
        Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(reinterpret_cast<IntrusivePtr*>(source.bytes), element.bytes) == 0);

    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8copyFromERKS5_(reinterpret_cast<IntrusivePtr*>(target.bytes), reinterpret_cast<IntrusivePtr*>(source.bytes)) == 0);
    void* sourceBody = LoadBody<void*>(source.bytes, kObjectOffset);
    void* targetBody = LoadBody<void*>(target.bytes, kObjectOffset);
    Require(targetBody != nullptr && targetBody != sourceBody);
    Require(LoadBody<std::int32_t>(targetBody, kBodyElementKindOffset) == 2);
    Require(LoadBody<std::uint64_t>(targetBody, kBodySizeOffset) == 3);
    const auto* sourceElements = LoadBody<unsigned char*>(sourceBody, kBodyElementsOffset);
    const auto* targetElements = LoadBody<unsigned char*>(targetBody, kBodyElementsOffset);
    for (unsigned index = 0; index < 3; ++index) {
        const char* sourceBuffer = LoadBody<char*>(sourceElements + index * kStringSize, kBufferOffset);
        const char* targetBuffer = LoadBody<char*>(targetElements + index * kStringSize, kBufferOffset);
        Require(targetBuffer != nullptr && targetBuffer != sourceBuffer);
        Require(std::strcmp(targetBuffer, payload) == 0);
        Require(LoadBody<std::int32_t>(targetElements + index * kStringSize, kReferenceCountOffset) == 0);
    }

    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8copyFromERKS5_(reinterpret_cast<IntrusivePtr*>(target.bytes), reinterpret_cast<IntrusivePtr*>(source.bytes)) == 0);
    Require(LoadBody<std::uint64_t>(targetBody, kBodySizeOffset) == 3);
    const auto* reloaded = LoadBody<unsigned char*>(targetBody, kBodyElementsOffset);
    for (unsigned index = 0; index < 3; ++index)
        Require(std::strcmp(LoadBody<char*>(reloaded + index * kStringSize, kBufferOffset), payload) == 0);

    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8copyFromERKS5_(reinterpret_cast<IntrusivePtr*>(target.bytes), reinterpret_cast<IntrusivePtr*>(target.bytes)) == 0);
    Require(LoadBody<std::uint64_t>(targetBody, kBodySizeOffset) == 3);
    const auto* selfCopied = LoadBody<unsigned char*>(targetBody, kBodyElementsOffset);
    for (unsigned index = 0; index < 3; ++index)
        Require(std::strcmp(LoadBody<char*>(selfCopied + index * kStringSize, kBufferOffset), payload) == 0);

    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(reinterpret_cast<CommonString*>(element.bytes));
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(reinterpret_cast<IntrusivePtr*>(source.bytes));
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(reinterpret_cast<IntrusivePtr*>(target.bytes));
    Require(GuardIntact(element) && VectorGuardIntact(source) && VectorGuardIntact(target));
}

void TestVectorCopyAndPushStringWithoutContext() {
    NpCppWebApiTest::LibContext sourceContext;
    VectorStorage source;
    VectorStorage target;
    Storage element;
    std::memset(source.bytes, kFill, sizeof(source.bytes));
    std::memset(target.bytes, kFill, sizeof(target.bytes));
    std::memset(element.bytes, kFill, sizeof(element.bytes));

    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(reinterpret_cast<IntrusivePtr*>(source.bytes), sourceContext.value());
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(reinterpret_cast<IntrusivePtr*>(target.bytes), nullptr);
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(reinterpret_cast<CommonString*>(element.bytes), sourceContext.value());
    const char* const payload = "string without a context";
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(reinterpret_cast<CommonString*>(element.bytes), payload) == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(reinterpret_cast<IntrusivePtr*>(source.bytes), reinterpret_cast<const CommonString*>(element.bytes)) == 0);

    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8copyFromERKS5_(reinterpret_cast<IntrusivePtr*>(target.bytes), reinterpret_cast<const IntrusivePtr*>(source.bytes)) == 0);
    void* targetBody = LoadBody<void*>(target.bytes, kObjectOffset);
    Require(targetBody != nullptr);
    Require(LoadBody<void*>(targetBody, kBodyLibContextOffset) == nullptr);
    Require(LoadBody<std::uint64_t>(targetBody, kBodySizeOffset) == 1);
    const auto* targetElements = LoadBody<const unsigned char*>(targetBody, kBodyElementsOffset);
    Require(targetElements != nullptr);
    Require(LoadBody<char*>(targetElements, kBufferOffset) != nullptr && std::strcmp(LoadBody<char*>(targetElements, kBufferOffset), payload) == 0);
    Require(LoadBody<void*>(targetElements, kLibContextOffset) == nullptr);

    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(reinterpret_cast<IntrusivePtr*>(target.bytes), reinterpret_cast<const CommonString*>(element.bytes)) == 0);
    Require(LoadBody<std::uint64_t>(targetBody, kBodySizeOffset) == 2);
    targetElements = LoadBody<const unsigned char*>(targetBody, kBodyElementsOffset);
    const auto* appended = targetElements + kStringSize;
    Require(LoadBody<char*>(appended, kBufferOffset) != nullptr && std::strcmp(LoadBody<char*>(appended, kBufferOffset), payload) == 0);
    Require(LoadBody<void*>(appended, kLibContextOffset) == nullptr);

    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(reinterpret_cast<CommonString*>(element.bytes));
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(reinterpret_cast<IntrusivePtr*>(source.bytes));
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(reinterpret_cast<IntrusivePtr*>(target.bytes));
    Require(GuardIntact(element) && VectorGuardIntact(source) && VectorGuardIntact(target));
}

void TestVectorCopyFromEmptySourceEndsAtBegin() {
    NpCppWebApiTest::LibContext libContext;
    VectorStorage target;
    IteratorStorage first;
    IteratorStorage last;
    std::memset(target.bytes, kFill, sizeof(target.bytes));

    alignas(8) unsigned char emptyBody[0x50];
    std::memset(emptyBody, 0, sizeof(emptyBody));
    const std::uint64_t magic = 0x434e507056656342ULL;
    const std::int32_t one = 1;
    const std::int32_t two = 2;
    std::memcpy(emptyBody, &magic, sizeof(magic));
    std::memcpy(emptyBody + kBodyReferenceCountOffset, &one, sizeof(one));
    std::memcpy(emptyBody + kBodyElementKindOffset, &two, sizeof(two));
    const IntrusivePtr source{emptyBody, nullptr, libContext.value()};

    auto* self = reinterpret_cast<IntrusivePtr*>(target.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(self, libContext.value());
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8copyFromERKS5_(self, &source) == 0);
    void* emptyTargetBody = LoadBody<void*>(target.bytes, kObjectOffset);
    Require(emptyTargetBody != nullptr);
    Require(LoadBody<std::uint64_t>(emptyTargetBody, kBodySizeOffset) == 0);
    Require(LoadBody<void*>(emptyTargetBody, kBodyElementsOffset) == nullptr);

    std::memset(first.bytes, kFill, sizeof(first.bytes));
    std::memset(last.bytes, kFill, sizeof(last.bytes));
    auto* firstIterator = reinterpret_cast<CommonIterator*>(first.bytes);
    auto* lastIterator = reinterpret_cast<CommonIterator*>(last.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE5beginEv(firstIterator, self);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE3endEv(lastIterator, self);
    Require(!_ZNK3sce2Np9CppWebApi6Common8IteratorINS2_6StringEEneERKS5_(firstIterator, lastIterator));
    Require(LoadIterator<void*>(first, kIteratorElementOffset) == nullptr);
    Require(LoadIterator<void*>(last, kIteratorElementOffset) == nullptr);

    _ZN3sce2Np9CppWebApi6Common13ConstIteratorINS2_6StringEED2Ev(firstIterator);
    _ZN3sce2Np9CppWebApi6Common13ConstIteratorINS2_6StringEED2Ev(lastIterator);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(self);
    Require(VectorGuardIntact(target));
}

void TestVectorCopyFromResolvesDirectBodies() {
    NpCppWebApiTest::LibContext sourceContext;
    NpCppWebApiTest::LibContext targetContext;
    const char* payload = "direct body payload";

    auto* directElements = static_cast<unsigned char*>(std::calloc(1, kStringSize));
    Require(directElements != nullptr);
    char* directBuffer = static_cast<char*>(std::malloc(std::strlen(payload) + 1));
    Require(directBuffer != nullptr);
    std::strcpy(directBuffer, payload);
    const std::uint64_t payloadSize = std::strlen(payload) + 1;
    std::memcpy(directElements + kBufferOffset, &directBuffer, sizeof(directBuffer));
    std::memcpy(directElements + kBufferSizeOffset, &payloadSize, sizeof(payloadSize));
    void* elementContext = sourceContext.value();
    std::memcpy(directElements + kLibContextOffset, &elementContext, sizeof(elementContext));

    alignas(8) unsigned char sourceBody[0x50];
    alignas(8) unsigned char targetBody[0x50];
    std::memset(sourceBody, 0, sizeof(sourceBody));
    std::memset(targetBody, 0, sizeof(targetBody));
    const std::uint64_t magic = 0x434e507056656342ULL;
    const std::uint64_t one = 1;
    const std::int32_t refOne = 1;
    const std::int32_t kindTwo = 2;
    std::memcpy(sourceBody, &magic, sizeof(magic));
    std::memcpy(sourceBody + 0x08, &elementContext, sizeof(elementContext));
    std::memcpy(sourceBody + kBodyReferenceCountOffset, &refOne, sizeof(refOne));
    std::memcpy(sourceBody + kBodyElementKindOffset, &kindTwo, sizeof(kindTwo));
    std::memcpy(sourceBody + kBodyElementsOffset, &directElements, sizeof(directElements));
    std::memcpy(sourceBody + kBodySizeOffset, &one, sizeof(one));
    std::memcpy(sourceBody + 0x48, &one, sizeof(one));

    VectorStorage target;
    IteratorStorage first;
    IteratorStorage last;
    std::memset(target.bytes, kFill, sizeof(target.bytes));
    auto* self = reinterpret_cast<IntrusivePtr*>(target.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(self, targetContext.value());
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8copyFromERKS5_(self, sourceBody) == 0);
    void* copiedBody = LoadBody<void*>(target.bytes, kObjectOffset);
    Require(copiedBody != nullptr && copiedBody != sourceBody);
    Require(LoadBody<std::uint64_t>(copiedBody, kBodySizeOffset) == 1);
    const auto* copiedElements = LoadBody<unsigned char*>(copiedBody, kBodyElementsOffset);
    const char* copiedBuffer = LoadBody<char*>(copiedElements, kBufferOffset);
    Require(copiedBuffer != nullptr && copiedBuffer != directBuffer);
    Require(std::strcmp(copiedBuffer, payload) == 0);

    std::memcpy(targetBody, &magic, sizeof(magic));
    std::memcpy(targetBody + kBodyReferenceCountOffset, &refOne, sizeof(refOne));
    std::memcpy(targetBody + kBodyElementKindOffset, &kindTwo, sizeof(kindTwo));
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8copyFromERKS5_(targetBody, self) == 0);
    Require(LoadBody<std::uint64_t>(targetBody, kBodySizeOffset) == 1);
    Require(LoadBody<void*>(targetBody, kBodyLibContextOffset) == nullptr);
    auto* directCopied = LoadBody<unsigned char*>(targetBody, kBodyElementsOffset);
    Require(std::strcmp(LoadBody<char*>(directCopied, kBufferOffset), payload) == 0);
    Require(LoadBody<unsigned char*>(targetBody, kBodyElementsOffset) != directElements);

    std::memset(first.bytes, kFill, sizeof(first.bytes));
    std::memset(last.bytes, kFill, sizeof(last.bytes));
    auto* firstIterator = reinterpret_cast<CommonIterator*>(first.bytes);
    auto* lastIterator = reinterpret_cast<CommonIterator*>(last.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE5beginEv(firstIterator, reinterpret_cast<IntrusivePtr*>(targetBody));
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE3endEv(lastIterator, reinterpret_cast<IntrusivePtr*>(targetBody));
    Require(_ZNK3sce2Np9CppWebApi6Common8IteratorINS2_6StringEEneERKS5_(firstIterator, lastIterator));

    NpCppWebApiContextDeallocate(targetContext.value(), LoadBody<char*>(directCopied, kBufferOffset));
    NpCppWebApiContextDeallocate(targetContext.value(), directCopied);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(self);
    std::free(directBuffer);
    std::free(directElements);
    Require(VectorGuardIntact(target));
}

void TestStringSubstrings() {
    alignas(8) unsigned char params[64]{};
    std::uint64_t context = 0;
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
    CommonString source{}, needle{};
    const auto construct = _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE;
    const auto copy = _ZN3sce2Np9CppWebApi6Common6String8copyFromEPKc;
    const auto destroy = _ZN3sce2Np9CppWebApi6Common6StringD1Ev;
    const auto find = _ZNK3sce2Np9CppWebApi6Common6String4findERKS3_;
    const auto findFrom = _ZNK3sce2Np9CppWebApi6Common6String4findERKS3_m;
    const auto replace = _ZN3sce2Np9CppWebApi6Common6String7replaceEmmRS3_;
    const auto npos = _ZN3sce2Np9CppWebApi6Common6String4nposE;
    Require(npos == static_cast<std::size_t>(-1));
    construct(&source, &context);
    construct(&needle, &context);
    Require(find(&source, &needle) == 0 && findFrom(&source, &needle, 1) == npos);
    Require(replace(&source, 0, 0, &needle) == 0 && !source.buffer && source.bufferSize == 0);
    Require(copy(&needle, "") == 0);
    Require(replace(&source, 0, 0, &needle) == 0 && source.buffer && source.bufferSize == 1);
    Require(copy(&source, "ababa") == 0);
    Require(findFrom(&source, &needle, 5) == 5 && findFrom(&source, &needle, 6) == npos);
    Require(copy(&needle, "aba") == 0);
    Require(find(&source, &needle) == 0 && findFrom(&source, &needle, 1) == 2);
    Require(findFrom(&source, &needle, 3) == npos && findFrom(&source, &needle, npos) == npos);
    char* original = source.buffer;
    Require(replace(&source, 6, 0, &needle) == static_cast<int>(0x8055351a));
    Require(source.buffer == original && source.bufferSize == 6);
    std::uint64_t uninitialized = 0;
    source.libContext = &uninitialized;
    Require(replace(&source, 1, 2, &needle) == static_cast<int>(0x80553504));
    Require(source.buffer == original && std::strcmp(source.buffer, "ababa") == 0);
    source.libContext = &context;
    Require(replace(&source, 1, 2, &source) == 0);
    Require(std::strcmp(source.buffer, "aabababa") == 0 && source.bufferSize == 9);
    Require(replace(&source, 3, 100, &needle) == 0 && std::strcmp(source.buffer, "aababa") == 0);
    Require(replace(&source, 0, npos, &needle) == 0 && std::strcmp(source.buffer, "aba") == 0);
    const char* prior = source.buffer;
    Require(replace(&source, 3, 0, &needle) == 0 && source.buffer != prior);
    Require(std::strcmp(source.buffer, "abaaba") == 0 && source.bufferSize == 7);
    Require(std::strcmp(needle.buffer, "aba") == 0 && source.libContext == &context);
    destroy(&source);
    destroy(&needle);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
}

template <typename TAction>
void RequireInvalidArgument(TAction action, std::source_location at = std::source_location::current()) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, at);
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &previous) != 0);
        Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base, pageSize, PROT_READ) == 0);
        Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 3);
#endif
    }

    unsigned char* ReadOnly() const { return base; }
    unsigned char* Writable() const { return base + pageSize; }
    unsigned char* Guard() const { return base + pageSize * 2; }
};

void TestStringSubstringsGuardedPointers() {
    GuardedPages pages;
    alignas(8) unsigned char params[64]{};
    std::uint64_t context = 0;
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);

    CommonString source{}, needle{};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&source, &context);
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&needle, &context);
    Require(_ZN3sce2Np9CppWebApi6Common6String8copyFromEPKc(&source, "ababa") == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6String8copyFromEPKc(&needle, "ba") == 0);

    auto* guardString = reinterpret_cast<CommonString*>(pages.Guard());
    auto* roString = reinterpret_cast<CommonString*>(pages.ReadOnly());
    auto* straddlingString = reinterpret_cast<CommonString*>(pages.Guard() - sizeof(void*));
    char* originalBuffer = source.buffer;

    errno = EAGAIN;
    for (CommonString* invalid : {static_cast<CommonString*>(nullptr), guardString, straddlingString}) {
        RequireInvalidArgument([&] { (void)_ZNK3sce2Np9CppWebApi6Common6String4findERKS3_(invalid, &needle); });
        RequireInvalidArgument([&] { (void)_ZNK3sce2Np9CppWebApi6Common6String4findERKS3_(&source, invalid); });
        RequireInvalidArgument([&] { (void)_ZNK3sce2Np9CppWebApi6Common6String4findERKS3_m(invalid, &needle, 0); });
        RequireInvalidArgument([&] { (void)_ZNK3sce2Np9CppWebApi6Common6String4findERKS3_m(&source, invalid, 0); });
        RequireInvalidArgument([&] { (void)_ZN3sce2Np9CppWebApi6Common6String7replaceEmmRS3_(invalid, 0, 1, &needle); });
        RequireInvalidArgument([&] { (void)_ZN3sce2Np9CppWebApi6Common6String7replaceEmmRS3_(&source, 0, 1, invalid); });
    }
    RequireInvalidArgument([&] { (void)_ZN3sce2Np9CppWebApi6Common6String7replaceEmmRS3_(roString, 0, 0, &needle); });

    CommonString badSourceBuf = source;
    badSourceBuf.buffer = reinterpret_cast<char*>(pages.Guard());
    RequireInvalidArgument([&] { (void)_ZNK3sce2Np9CppWebApi6Common6String4findERKS3_(&badSourceBuf, &needle); });
    RequireInvalidArgument([&] { (void)_ZN3sce2Np9CppWebApi6Common6String7replaceEmmRS3_(&badSourceBuf, 0, 1, &needle); });

    CommonString badNeedleBuf = needle;
    badNeedleBuf.buffer = reinterpret_cast<char*>(pages.Guard());
    RequireInvalidArgument([&] { (void)_ZNK3sce2Np9CppWebApi6Common6String4findERKS3_(&source, &badNeedleBuf); });
    RequireInvalidArgument([&] { (void)_ZN3sce2Np9CppWebApi6Common6String7replaceEmmRS3_(&source, 0, 1, &badNeedleBuf); });

    unsigned char* unterminated = pages.Guard() - 4;
    std::memcpy(unterminated, "abcd", 4);
    CommonString unterminatedSource = source;
    unterminatedSource.buffer = reinterpret_cast<char*>(unterminated);
    RequireInvalidArgument([&] { (void)_ZNK3sce2Np9CppWebApi6Common6String4findERKS3_(&unterminatedSource, &needle); });
    RequireInvalidArgument([&] { (void)_ZN3sce2Np9CppWebApi6Common6String7replaceEmmRS3_(&unterminatedSource, 0, 1, &needle); });

    CommonString unterminatedNeedle = needle;
    unterminatedNeedle.buffer = reinterpret_cast<char*>(unterminated);
    RequireInvalidArgument([&] { (void)_ZNK3sce2Np9CppWebApi6Common6String4findERKS3_(&source, &unterminatedNeedle); });
    RequireInvalidArgument([&] { (void)_ZN3sce2Np9CppWebApi6Common6String7replaceEmmRS3_(&source, 0, 1, &unterminatedNeedle); });

    CommonString badContext = source;
    badContext.libContext = pages.Guard();
    RequireInvalidArgument([&] { (void)_ZN3sce2Np9CppWebApi6Common6String7replaceEmmRS3_(&badContext, 0, 1, &needle); });
    badContext.libContext = pages.Guard() - 4;
    RequireInvalidArgument([&] { (void)_ZN3sce2Np9CppWebApi6Common6String7replaceEmmRS3_(&badContext, 0, 1, &needle); });

    CommonString roBufferSource = source;
    roBufferSource.buffer = reinterpret_cast<char*>(pages.ReadOnly());
    RequireInvalidArgument([&] { (void)_ZN3sce2Np9CppWebApi6Common6String7replaceEmmRS3_(&roBufferSource, 0, 0, &needle); });

    unsigned char* terminatedAtBoundary = pages.Guard() - 3;
    terminatedAtBoundary[0] = 'b';
    terminatedAtBoundary[1] = 'a';
    terminatedAtBoundary[2] = '\0';
    CommonString boundaryNeedle = needle;
    boundaryNeedle.buffer = reinterpret_cast<char*>(terminatedAtBoundary);
    Require(_ZNK3sce2Np9CppWebApi6Common6String4findERKS3_(&source, &boundaryNeedle) == 1);

    Require(errno == EAGAIN);
    Require(source.buffer == originalBuffer && std::strcmp(source.buffer, "ababa") == 0 && source.bufferSize == 6);

    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&source);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&needle);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
}

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "alias-append") == 0) return TestAppendAliased() ? 1 : 0;
    if (argc == 2 && std::strcmp(argv[1], "alias-vector") == 0) return TestVectorAliased();
    TestStringSubstrings();
    TestStringSubstringsGuardedPointers();
    TestConstructedStringIsEmpty();
    TestNullLibContextIsStored();
    TestAppendBuildsAndClearsBuffer();
    TestAppendNullKeepsEmpty();
    TestVectorPushBackCopiesStringContent();
    TestVectorIterationVisitsStringsInOrder();
    TestVectorIterationRejectsOtherBodies();
    TestVectorCopyFromStrings();
    TestVectorCopyAndPushStringWithoutContext();
    TestVectorCopyFromEmptySourceEndsAtBegin();
    TestVectorCopyFromResolvesDirectBodies();
    TestStringEmptyAndEquals();
    TestStringCopyFromAndObservers();
    TestIntrusivePtrVectorPushBack();
    TestOfflineResponses();
}
