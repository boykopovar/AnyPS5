#include "prx/libSceIcu/BreakIteratorLocales.hpp"
#include "prx/libSceIcu/BreakIteratorObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU BreakIterator locale check failed at line %u\n", location.line());
    std::abort();
}

std::vector<void*> liveBlocks;

void* APS5_VABI Allocate(const void*, std::size_t size) {
    void* block = std::malloc(size);
    liveBlocks.push_back(block);
    return block;
}

void* APS5_VABI Reallocate(const void*, void*, std::size_t) {
    std::abort();
}

void APS5_VABI Release(const void*, void* block) {
    if (!block) return;
    const auto found = std::find(liveBlocks.begin(), liveBlocks.end(), block);
    Require(found != liveBlocks.end());
    liveBlocks.erase(found);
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

constexpr std::int32_t ActualLocale = 0;
constexpr std::int32_t ValidLocale = 1;
constexpr std::int32_t RequestedLocale = 2;
constexpr std::int32_t IllegalArgument = 1;

void Construct(Icu::Locale& locale, const char* name) {
    _ZN6icu_686LocaleC1EPKcS2_S2_S2__nid_postfix(&locale, name, nullptr, nullptr, nullptr);
}

std::string LocaleOf(const void* iterator, std::int32_t type, std::int32_t& status) {
    Icu::Locale result;
    std::memset(&result, 0x6b, sizeof(result));
    Require(_ZNK6icu_6813BreakIterator9getLocaleE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(&result, iterator, type, &status) ==
            &result);
    const bool bogus = result.isBogus != 0;
    std::string name = _ZNK6icu_686Locale7getNameEv(&result);
    _ZN6icu_686LocaleD1Ev_nid_postfix(&result);
    Require(!bogus);
    return name;
}

void CheckLocales() {
    alignas(8) unsigned char iterator[Icu::BreakIteratorSize];
    std::memset(iterator, 0x5a, sizeof(iterator));
    Icu::Locale valid;
    Icu::Locale actual;
    Construct(valid, "de_DE@collation=phonebook");
    Construct(actual, "de");
    _ZN6icu_6813BreakIteratorC2ERKNS_6LocaleES3__nid_postfix(iterator, &valid, &actual);
    _ZN6icu_686LocaleD1Ev_nid_postfix(&valid);
    _ZN6icu_686LocaleD1Ev_nid_postfix(&actual);
    Require(liveBlocks.empty());

    std::int32_t status = 0;
    Require(LocaleOf(iterator, ValidLocale, status) == "de_DE@collation=phonebook" && status == 0);
    Require(LocaleOf(iterator, ActualLocale, status) == "de" && status == 0);
    Require(LocaleOf(iterator, RequestedLocale, status).empty() && status == IllegalArgument);
    Require(LocaleOf(iterator, ValidLocale, status).empty() && status == IllegalArgument);
    status = 0;
    Require(LocaleOf(iterator, -1, status).empty() && status == IllegalArgument);
    Require(liveBlocks.empty());

    Icu::Locale result;
    Require(Faults([&] {
        _ZNK6icu_6813BreakIterator9getLocaleE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(&result, iterator, ValidLocale, nullptr);
    }));
    status = 0;
    Require(Faults([&] {
        _ZNK6icu_6813BreakIterator9getLocaleE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(&result, nullptr, ValidLocale, &status);
    }));
    _ZN6icu_6813BreakIteratorD2Ev_nid_postfix(iterator);
    Require(liveBlocks.empty());
}

void CheckAvailableLocales() {
    std::int32_t count = -1;
    std::int32_t expected = -2;
    const Icu::Locale* locales = _ZN6icu_6813BreakIterator19getAvailableLocalesERi_nid_postfix(&count);
    Require(locales == _ZN6icu_686Locale19getAvailableLocalesERi_nid_postfix(&expected));
    Require(count == expected && count >= 0);
    for (std::int32_t index = 0; index < count; ++index) Require(locales[index].isBogus == 0);
}

}

int main() {
    std::int32_t status = 0;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    Require(status == 0);
    CheckLocales();
    CheckAvailableLocales();
    return 0;
}
