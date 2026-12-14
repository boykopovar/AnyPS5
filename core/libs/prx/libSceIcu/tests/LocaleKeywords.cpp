#include "prx/libSceIcu/LocaleKeywords.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <source_location>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef _WIN32
namespace {
int hostAllocationsBeforeFailure = -1;
}

void* operator new(std::size_t bytes) {
    if (hostAllocationsBeforeFailure == 0) {
        hostAllocationsBeforeFailure = -1;
        throw std::bad_alloc();
    }
    if (hostAllocationsBeforeFailure > 0) --hostAllocationsBeforeFailure;
    if (void* pointer = std::malloc(bytes ? bytes : 1)) return pointer;
    throw std::bad_alloc();
}
void operator delete(void* pointer) noexcept { std::free(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { std::free(pointer); }
#endif

namespace {

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU Locale keyword check failed at line %u\n", location.line());
    std::abort();
}

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t InvalidFormat = 3;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t UsingDefaultWarning = -127;

constexpr std::size_t Unistr = 8;
constexpr std::size_t Keywords = 120;
constexpr std::size_t Current = 128;
constexpr std::size_t Length = 136;
constexpr std::size_t CurrentKey = 144;

using Slot = const void*;
using Destructor = void(APS5_VABI*)(void*);
using ClassIdFunction = const void*(APS5_VABI*)(const void*);
using CloneFunction = void*(APS5_VABI*)(const void*);
using CountFunction = std::int32_t(APS5_VABI*)(const void*, std::int32_t*);
using NextFunction = const char*(APS5_VABI*)(void*, std::int32_t*, std::int32_t*);
using UnicodeNextFunction = const char16_t*(APS5_VABI*)(void*, std::int32_t*, std::int32_t*);
using StringNextFunction = const void*(APS5_VABI*)(void*, std::int32_t*);
using ResetFunction = void(APS5_VABI*)(void*, std::int32_t*);
using EqualsFunction = std::int8_t(APS5_VABI*)(const void*, const void*);

int liveAllocations = 0;
int allocationsBeforeFailure = -1;

void* APS5_VABI Allocate(const void*, std::size_t size) {
    if (allocationsBeforeFailure == 0) return nullptr;
    if (allocationsBeforeFailure > 0) --allocationsBeforeFailure;
    ++liveAllocations;
    return std::malloc(size);
}

void* APS5_VABI Reallocate(const void*, void*, std::size_t) {
    std::abort();
}

void APS5_VABI Release(const void*, void* block) {
    if (block) --liveAllocations;
    std::free(block);
}

template <typename TCall>
bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string(error.what()).find("faults on") != std::string::npos;
    }
    return false;
}

template <typename T>
T Get(const void* object, std::size_t offset) {
    T value{};
    std::memcpy(&value, static_cast<const unsigned char*>(object) + offset, sizeof(value));
    return value;
}

template <typename TFunction>
TFunction SlotOf(const void* object, std::size_t slot) {
    return reinterpret_cast<TFunction>(const_cast<void*>(Get<const Slot*>(object, 0)[slot]));
}

const void* ClassId(const void* enumeration) {
    return SlotOf<ClassIdFunction>(enumeration, 2)(enumeration);
}

void* Clone(const void* enumeration) {
    return SlotOf<CloneFunction>(enumeration, 3)(enumeration);
}

std::int32_t Count(const void* enumeration) {
    std::int32_t status = 0;
    const std::int32_t count = SlotOf<CountFunction>(enumeration, 4)(enumeration, &status);
    Require(status == 0);
    return count;
}

std::string Next(void* enumeration, std::int32_t& status) {
    std::int32_t length = -1;
    const char* keyword = SlotOf<NextFunction>(enumeration, 5)(enumeration, &length, &status);
    if (!keyword) {
        Require(length == 0);
        return "<end>";
    }
    Require(length == static_cast<std::int32_t>(std::strlen(keyword)));
    return keyword;
}

std::string Next(void* enumeration) {
    std::int32_t status = 0;
    std::string keyword = Next(enumeration, status);
    Require(status == 0);
    return keyword;
}

std::u16string UnicodeNext(void* enumeration) {
    std::int32_t status = 0;
    std::int32_t length = -1;
    const char16_t* keyword = SlotOf<UnicodeNextFunction>(enumeration, 6)(enumeration, &length, &status);
    Require(status == 0 && keyword && length >= 0);
    return {keyword, static_cast<std::size_t>(length)};
}

std::u16string StringNext(void* enumeration) {
    std::int32_t status = 0;
    const void* string = SlotOf<StringNextFunction>(enumeration, 7)(enumeration, &status);
    Require(status == 0 && string == static_cast<unsigned char*>(enumeration) + Unistr);
    const auto flags = Get<std::int16_t>(string, 8);
    Require(flags >= 0);
    const auto* units = (flags & 2) ? reinterpret_cast<const char16_t*>(static_cast<const unsigned char*>(string) + 10)
                                    : Get<const char16_t*>(string, 24);
    return {units, static_cast<std::size_t>(flags >> 5)};
}

void Reset(void* enumeration) {
    std::int32_t status = 0;
    SlotOf<ResetFunction>(enumeration, 8)(enumeration, &status);
    Require(status == 0);
}

bool Equal(const void* first, const void* second) {
    const bool equal = SlotOf<EqualsFunction>(first, 9)(first, second) != 0;
    Require(equal == !SlotOf<EqualsFunction>(first, 10)(first, second));
    return equal;
}

void Delete(void* enumeration) {
    SlotOf<Destructor>(enumeration, 1)(enumeration);
}

std::vector<std::string> Drain(void* enumeration) {
    std::vector<std::string> keywords;
    for (std::string keyword = Next(enumeration); keyword != "<end>"; keyword = Next(enumeration)) keywords.push_back(keyword);
    return keywords;
}

int localeBlocks = 0;

int EnumerationBlocks() {
    return liveAllocations - localeBlocks;
}

struct LocaleObject {
    Icu::Locale locale{};
    int blocks = 0;

    explicit LocaleObject(const char* name) {
        const int before = liveAllocations;
        _ZN6icu_686LocaleC1EPKcS2_S2_S2__nid_postfix(&locale, name, nullptr, nullptr, nullptr);
        Require(locale.isBogus == 0);
        blocks = liveAllocations - before;
        localeBlocks += blocks;
    }

    LocaleObject(const LocaleObject&) = delete;
    LocaleObject& operator=(const LocaleObject&) = delete;

    ~LocaleObject() {
        _ZN6icu_686LocaleD1Ev_nid_postfix(&locale);
        localeBlocks -= blocks;
    }

    void SetFullName(const char* name) {
        Require(locale.fullName == locale.fullNameBuffer && std::strlen(name) < sizeof(locale.fullNameBuffer));
        std::strcpy(locale.fullNameBuffer, name);
    }

    void* Keywords(std::int32_t& status) const {
        return _ZNK6icu_686Locale14createKeywordsER10UErrorCode_nid_postfix(&locale, &status);
    }

    void* UnicodeKeywords(std::int32_t& status) const {
        return _ZNK6icu_686Locale21createUnicodeKeywordsER10UErrorCode_nid_postfix(&locale, &status);
    }
};

void CreatesKeywords() {
    {
        LocaleObject locale("de_DE@currency=EUR;collation=phonebook;calendar=buddhist");
        std::int32_t status = 0;
        void* keywords = locale.Keywords(status);
        Require(keywords && status == 0);
        const char expected[] = "calendar\0collation\0currency";
        Require(Get<std::int32_t>(keywords, Length) == static_cast<std::int32_t>(sizeof(expected)));
        Require(std::memcmp(Get<const char*>(keywords, Keywords), expected, sizeof(expected)) == 0);
        Require(Get<const char*>(keywords, Keywords)[sizeof(expected)] == '\0');
        Require(Get<const char*>(keywords, Current) == Get<const char*>(keywords, Keywords));
        Require(Get<Slot>(keywords, CurrentKey) == Get<Slot>(keywords, Unistr) && Get<std::int16_t>(keywords, CurrentKey + 8) == 2);
        Require(EnumerationBlocks() == 2);

        Require(Count(keywords) == 3);
        Require(Drain(keywords) == std::vector<std::string>{"calendar", "collation", "currency"});
        Require(Next(keywords) == "<end>" && Count(keywords) == 3);
        Reset(keywords);
        Require(StringNext(keywords) == u"calendar");
        Require(UnicodeNext(keywords) == u"collation");

        void* copy = Clone(keywords);
        Require(copy && EnumerationBlocks() == 4);
        Require(Get<const Slot*>(copy, 0) == Get<const Slot*>(keywords, 0) && ClassId(copy) == ClassId(keywords) && ClassId(copy));
        Require(Get<const char*>(copy, Keywords) != Get<const char*>(keywords, Keywords));
        Require(Get<const char*>(copy, Current) - Get<const char*>(copy, Keywords) == 19);
        Require(Equal(keywords, copy));
        Require(Drain(copy) == std::vector<std::string>{"currency"});
        Require(Next(keywords) == "currency");
        Delete(copy);
        Require(EnumerationBlocks() == 2);

        std::int32_t failed = 5;
        Reset(keywords);
        const char* current = Get<const char*>(keywords, Current);
        Require(Next(keywords, failed) == "<end>" && failed == 5 && Get<const char*>(keywords, Current) == current);
        Require(SlotOf<StringNextFunction>(keywords, 7)(keywords, &failed) == nullptr && failed == 5);
        Require(Faults([&] { SlotOf<NextFunction>(keywords, 5)(keywords, nullptr, nullptr); }));
        Delete(keywords);
        Require(EnumerationBlocks() == 0);
    }

    {
        LocaleObject locale("en");
        locale.SetFullName("en@ B=1;a = 2; b=3;");
        std::int32_t status = UsingDefaultWarning;
        void* keywords = locale.Keywords(status);
        Require(keywords && status == UsingDefaultWarning);
        Require(Drain(keywords) == std::vector<std::string>{"a", "b"});
        Delete(keywords);
        Require(EnumerationBlocks() == 0);
    }
}

void CreatesUnicodeKeywords() {
    LocaleObject locale("en@numbers=latn;colstrength=primary;calendar=gregorian;9x=y");
    std::int32_t status = 0;
    void* keywords = locale.UnicodeKeywords(status);
    Require(keywords && status == 0 && EnumerationBlocks() == 2);
    Require(Count(keywords) == 4);
    Require(Drain(keywords) == std::vector<std::string>{"9x", "ca", "ks", "nu"});
    Reset(keywords);
    Require(StringNext(keywords) == u"9x");
    Require(UnicodeNext(keywords) == u"ca");

    LocaleObject plain("en@calendar=gregorian");
    std::int32_t plainStatus = 0;
    void* legacy = plain.Keywords(plainStatus);
    Require(legacy && plainStatus == 0);
    Require(Get<const Slot*>(legacy, 0) != Get<const Slot*>(keywords, 0) && !Equal(keywords, legacy));
    Require(ClassId(keywords) == ClassId(legacy));

    void* copy = Clone(keywords);
    Require(copy && Get<const Slot*>(copy, 0) == Get<const Slot*>(legacy, 0) && !Equal(keywords, copy));
    Require(Drain(copy) == std::vector<std::string>{"colstrength", "numbers"});
    Delete(copy);
    Delete(legacy);
    Delete(keywords);
    Require(EnumerationBlocks() == 0);

    LocaleObject unknown("en@abc=def;calendar=gregorian");
    status = 0;
    keywords = unknown.UnicodeKeywords(status);
    Require(keywords && status == 0 && Count(keywords) == 2);
    std::int32_t nextStatus = 0;
    Require(Next(keywords, nextStatus) == "<end>" && nextStatus == IllegalArgument);
    nextStatus = 0;
    Require(Next(keywords, nextStatus) == "ca" && nextStatus == 0);
    Delete(keywords);
    Require(EnumerationBlocks() == 0);
}

void ReturnsNoEnumeration() {
    LocaleObject locale("en_US");
    std::int32_t status = 0;
    Require(!locale.Keywords(status) && status == 0);
    Require(!locale.UnicodeKeywords(status) && status == 0);

    status = 5;
    LocaleObject keyed("en@calendar=gregorian");
    Require(!keyed.Keywords(status) && status == 5);
    Require(!keyed.UnicodeKeywords(status) && status == 5);

    for (const char* name : {"en@posix", "en_US=x@calendar", "en@calendar;currency=EUR", "en@=gregorian", "en@calendar="}) {
        LocaleObject raw("en");
        raw.SetFullName(name);
        status = 0;
        Require(!raw.Keywords(status) && status == InvalidFormat);
        status = 0;
        Require(!raw.UnicodeKeywords(status) && status == InvalidFormat);
    }
    Require(EnumerationBlocks() == 0);

    LocaleObject tooMany("en");
    std::string name = "en@";
    for (char key = 'a'; key <= 'z'; ++key) name += std::string(1, key) + "k=v;";
    tooMany.SetFullName(name.c_str());
    status = 0;
    Require(!tooMany.Keywords(status) && status == 5);
    Require(EnumerationBlocks() == 0);
}

void HandlesAllocationFailure() {
    LocaleObject locale("en@calendar=gregorian;currency=EUR");
    std::int32_t status = 0;
    allocationsBeforeFailure = 0;
    Require(!locale.Keywords(status) && status == MemoryAllocationError);
    Require(EnumerationBlocks() == 0);

    status = 0;
    allocationsBeforeFailure = 1;
    void* keywords = locale.UnicodeKeywords(status);
    allocationsBeforeFailure = -1;
    Require(keywords && status == MemoryAllocationError && EnumerationBlocks() == 1);
    Require(Get<std::int32_t>(keywords, Length) == 0 && Get<const char*>(keywords, Current) == Get<const char*>(keywords, Keywords));
    Require(Count(keywords) == 0 && Next(keywords) == "<end>");
    void* copy = Clone(keywords);
    Require(copy && Count(copy) == 0 && EnumerationBlocks() == 2);
    Delete(copy);
    Delete(keywords);
    Require(EnumerationBlocks() == 0);

    LocaleObject other("en@calendar=gregorian");
    status = 0;
    keywords = other.Keywords(status);
    Require(keywords && status == 0);
    allocationsBeforeFailure = 0;
    Require(!Clone(keywords));
    allocationsBeforeFailure = -1;
    Delete(keywords);
    Require(EnumerationBlocks() == 0);
}

#ifndef _WIN32
void HandlesHostAllocationFailure() {
    LocaleObject locale("en@calendar=gregorian;currency=EUR");
    for (const int allocation : {0, 1}) {
        std::int32_t status = 0;
        hostAllocationsBeforeFailure = allocation;
        Require(!locale.Keywords(status) && status == MemoryAllocationError && hostAllocationsBeforeFailure == -1);
        status = UsingDefaultWarning;
        hostAllocationsBeforeFailure = allocation;
        Require(!locale.UnicodeKeywords(status) && status == MemoryAllocationError && hostAllocationsBeforeFailure == -1);
    }
    Require(EnumerationBlocks() == 0);
}
#endif

void FaultsOnNullArguments() {
    LocaleObject locale("en@calendar=gregorian");
    std::int32_t status = 0;
    Require(Faults([&] { _ZNK6icu_686Locale14createKeywordsER10UErrorCode_nid_postfix(&locale.locale, nullptr); }));
    Require(Faults([&] { _ZNK6icu_686Locale21createUnicodeKeywordsER10UErrorCode_nid_postfix(&locale.locale, nullptr); }));
    Require(Faults([&] { _ZNK6icu_686Locale14createKeywordsER10UErrorCode_nid_postfix(nullptr, &status); }));
    Require(Faults([&] { _ZNK6icu_686Locale21createUnicodeKeywordsER10UErrorCode_nid_postfix(nullptr, &status); }));
    Require(status == 0 && EnumerationBlocks() == 0);
}

}

int main() {
    std::int32_t status = 0;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    Require(status == 0);
    CreatesKeywords();
    CreatesUnicodeKeywords();
    ReturnsNoEnumeration();
    HandlesAllocationFailure();
#ifndef _WIN32
    HandlesHostAllocationFailure();
#endif
    FaultsOnNullArguments();
    Require(liveAllocations == 0 && localeBlocks == 0);
    return 0;
}
