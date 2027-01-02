#include "prx/libSceIcu/Currency.hpp"
#include "prx/libSceIcu/CalendarBackend.hpp"
#include "prx/libSceIcu/CurrencyBackend.hpp"
#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>

namespace {

namespace Backend = Icu::CurrencyBackend;

constexpr std::size_t CodeLength = 3;
constexpr std::int32_t ResultCapacity = 8;
constexpr std::int32_t NameStyleCount = 5;
constexpr std::int32_t StandardUsage = 0;
constexpr std::int32_t CashUsage = 1;
constexpr std::int8_t ChoiceUntouched = -1;
constexpr std::int32_t LengthUntouched = -1;
constexpr const char* OtherPlural = "other";

using Code = std::array<char16_t, CodeLength + 1>;

bool CopyIn(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return ok;
}

void CopyOut(void* destination, const void* source, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(caller);
}

std::int32_t ReadStatus(const std::int32_t* status, const char* caller) {
    std::int32_t value = 0;
    if (!CopyIn(&value, status, sizeof(value))) GuestFault_nid_no_patch(caller);
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (outgoing != incoming) CopyOut(status, &outgoing, sizeof(outgoing), caller);
}

UEnumeration* PublishEnumeration(UEnumeration* enumeration, std::int32_t* status, std::int32_t incoming, std::int32_t outgoing,
                                 const char* caller) {
    try {
        WriteStatus(status, incoming, outgoing, caller);
    } catch (...) {
        if (enumeration) uenum_close_nid_postfix(enumeration);
        throw;
    }
    return enumeration;
}

template<class TChar>
std::optional<std::basic_string<TChar>> TryReadText(const TChar* source) {
    constexpr std::size_t PageBytes = 0x1000;
    std::basic_string<TChar> text;
    TChar chunk[PageBytes / sizeof(TChar)];
    for (;;) {
        const auto address = reinterpret_cast<std::uintptr_t>(source) + text.size() * sizeof(TChar);
        const std::size_t count = std::max<std::size_t>((PageBytes - address % PageBytes) / sizeof(TChar), 1);
        if (!CopyIn(chunk, reinterpret_cast<const void*>(address), count * sizeof(TChar))) return std::nullopt;
        const TChar* end = std::find(chunk, chunk + count, TChar{});
        text.append(chunk, static_cast<std::size_t>(end - chunk));
        if (end != chunk + count) return text;
    }
}

template<class TChar>
std::basic_string<TChar> ReadText(const TChar* source, const char* caller) {
    auto text = TryReadText(source);
    if (!text) GuestFault_nid_no_patch(caller);
    return *text;
}

template<class TAction>
auto WithLocale(const char* locale, const char* caller, TAction action) {
    auto requested = locale ? ReadText(locale, caller) : std::string();
    const std::lock_guard lock(Icu::hostDefaultLocaleMutex);
    const std::string defaultLocale = Icu::DefaultLocaleName();
    Icu::CalendarBackend::UseDefaultLocale(defaultLocale.c_str());
    if (!locale) requested = defaultLocale.substr(0, defaultLocale.find('@'));
    return action(requested.c_str());
}

bool ReadCode(const char16_t* currency, Code& code) {
    return CopyIn(code.data(), currency, CodeLength * sizeof(char16_t));
}

void RequireFirstUnit(const char16_t* currency, Code& code, const char* caller) {
    if (currency && !CopyIn(code.data(), currency, sizeof(char16_t))) GuestFault_nid_no_patch(caller);
}

const char16_t* ReadMetadataCode(const char16_t* currency, Code& code, const char* caller) {
    RequireFirstUnit(currency, code, caller);
    if (currency && code[0] && !ReadCode(currency, code)) GuestFault_nid_no_patch(caller);
    return currency ? code.data() : nullptr;
}

std::int32_t FractionDigits(const char16_t* currency, std::int32_t usage, std::int32_t* status, const char* caller) {
    const auto incoming = ReadStatus(status, caller);
    if (incoming > 0) return 0;
    if (usage != StandardUsage && usage != CashUsage) {
        WriteStatus(status, incoming, Icu::UnsupportedError, caller);
        return 0;
    }
    Code code{};
    auto outgoing = incoming;
    const auto digits = Backend::GetFractionDigits(ReadMetadataCode(currency, code, caller), usage, &outgoing);
    WriteStatus(status, incoming, outgoing, caller);
    return digits;
}

double RoundingIncrement(const char16_t* currency, std::int32_t usage, std::int32_t* status, const char* caller) {
    const auto incoming = ReadStatus(status, caller);
    Code code{};
    if (incoming > 0) {
        RequireFirstUnit(currency, code, caller);
        return 0.0;
    }
    auto outgoing = incoming;
    const auto increment = Backend::GetRoundingIncrement(ReadMetadataCode(currency, code, caller), usage, &outgoing);
    WriteStatus(status, incoming, outgoing, caller);
    return increment;
}

struct NameResult {
    std::int8_t choice;
    std::int32_t length;
    std::int32_t status;
};

template<class TLookup>
const char16_t* LookUpName(const char16_t* currency, const char* locale, std::int8_t* isChoiceFormat, std::int32_t* length,
                           std::int32_t* status, std::int32_t incoming, const char* caller, TLookup lookup) {
    Code code{};
    const bool readable = ReadCode(currency, code);
    NameResult result{ChoiceUntouched, LengthUntouched, incoming};
    const char16_t* text = WithLocale(locale, caller, [&](const char* requested) {
        return lookup(code.data(), requested, result);
    });
    if (!readable && (text || result.choice != ChoiceUntouched)) GuestFault_nid_no_patch(caller);
    const bool echoed = text == code.data();
    if (echoed) {
        text = currency;
        result.length = static_cast<std::int32_t>(ReadText(currency, caller).size());
    }
    if (isChoiceFormat && result.choice != ChoiceUntouched) CopyOut(isChoiceFormat, &result.choice, sizeof(result.choice), caller);
    if (echoed || (length && result.length != LengthUntouched)) CopyOut(length, &result.length, sizeof(result.length), caller);
    WriteStatus(status, incoming, result.status, caller);
    return text;
}

}

extern "C" {

std::int32_t APS5_VABI ucurr_forLocale_nid_postfix(const char* locale, char16_t* buffer, std::int32_t capacity, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    if (capacity < 0 || (!buffer && capacity > 0)) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return 0;
    }
    std::array<char16_t, ResultCapacity> text{};
    auto outgoing = incoming;
    const auto length = WithLocale(locale, __func__, [&](const char* requested) {
        return Backend::ForLocale(requested, text.data(), std::min(capacity, ResultCapacity), &outgoing);
    });
    if (outgoing <= 0 && length < capacity)
        CopyOut(buffer, text.data(), (static_cast<std::size_t>(length) + 1) * sizeof(char16_t), __func__);
    WriteStatus(status, incoming, outgoing, __func__);
    return length;
}

const void* APS5_VABI ucurr_register_nid_postfix(const char16_t* isoCode, const char* locale, std::int32_t* status) {
    if (!status) return nullptr;
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    Code code{};
    const bool readable = ReadCode(isoCode, code);
    auto outgoing = incoming;
    const void* key = WithLocale(locale, __func__, [&](const char* requested) {
        return Backend::Register(readable ? code.data() : nullptr, requested, &outgoing);
    });
    if (isoCode && !readable && outgoing <= 0) GuestFault_nid_no_patch(__func__);
    WriteStatus(status, incoming, outgoing, __func__);
    return key;
}

std::int8_t APS5_VABI ucurr_unregister_nid_postfix(const void* key, std::int32_t* status) {
    if (!status) return 0;
    auto local = ReadStatus(status, __func__);
    const std::lock_guard lock(Icu::hostDefaultLocaleMutex);
    return Backend::Unregister(key, &local);
}

const char16_t* APS5_VABI ucurr_getName_nid_postfix(const char16_t* currency, const char* locale, std::int32_t nameStyle, std::int8_t* isChoiceFormat, std::int32_t* length, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    if (nameStyle < 0 || nameStyle >= NameStyleCount) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return nullptr;
    }
    return LookUpName(currency, locale, isChoiceFormat, length, status, incoming, __func__,
                      [&](const char16_t* code, const char* requested, NameResult& result) {
                          return Backend::GetName(code, requested, nameStyle, &result.choice, &result.length, &result.status);
                      });
}

const char16_t* APS5_VABI ucurr_getPluralName_nid_postfix(const char16_t* currency, const char* locale, std::int8_t* isChoiceFormat, const char* pluralCount, std::int32_t* length, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    const auto count = TryReadText(pluralCount);
    bool usedCount = false;
    const auto* name = LookUpName(currency, locale, isChoiceFormat, length, status, incoming, __func__,
                                  [&](const char16_t* code, const char* requested, NameResult& result) {
                                      const auto* text = Backend::GetPluralName(code, requested, &result.choice,
                                                                                count ? count->c_str() : OtherPlural,
                                                                                &result.length, &result.status);
                                      usedCount = text && result.choice == ChoiceUntouched;
                                      return !usedCount || count ? text : nullptr;
                                  });
    if (usedCount && !count) GuestFault_nid_no_patch(__func__);
    return name;
}

std::int32_t APS5_VABI ucurr_getDefaultFractionDigits_nid_postfix(const char16_t* currency, std::int32_t* status) {
    return FractionDigits(currency, StandardUsage, status, __func__);
}

std::int32_t APS5_VABI ucurr_getDefaultFractionDigitsForUsage_nid_postfix(const char16_t* currency, std::int32_t usage, std::int32_t* status) {
    return FractionDigits(currency, usage, status, __func__);
}

double APS5_VABI ucurr_getRoundingIncrement_nid_postfix(const char16_t* currency, std::int32_t* status) {
    return RoundingIncrement(currency, StandardUsage, status, __func__);
}

double APS5_VABI ucurr_getRoundingIncrementForUsage_nid_postfix(const char16_t* currency, std::int32_t usage, std::int32_t* status) {
    return RoundingIncrement(currency, usage, status, __func__);
}

UEnumeration* APS5_VABI ucurr_openISOCurrencies_nid_postfix(std::uint32_t currencyType, std::int32_t* status) {
    std::int32_t outgoing = 0;
    auto* enumeration = Backend::OpenIsoCurrencies(currencyType, &outgoing, __func__);
    return PublishEnumeration(enumeration, status, 0, outgoing, __func__);
}

std::int8_t APS5_VABI ucurr_isAvailable_nid_postfix(const char16_t* isoCode, double from, double to, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    const auto code = isoCode ? ReadText(isoCode, __func__) : std::u16string();
    auto outgoing = incoming;
    const auto available = Backend::IsAvailable(isoCode ? code.c_str() : nullptr, from, to, &outgoing);
    WriteStatus(status, incoming, outgoing, __func__);
    return available;
}

std::int32_t APS5_VABI ucurr_countCurrencies_nid_postfix(const char* locale, double date, std::int32_t* status) {
    if (!status) return 0;
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    auto outgoing = incoming;
    const auto count = WithLocale(locale, __func__, [&](const char* requested) -> std::optional<std::int32_t> {
        if (Backend::ReadsMissingDate(requested, date, std::nullopt, &outgoing)) return std::nullopt;
        if (outgoing > 0) return 0;
        return Backend::CountCurrencies(requested, date, &outgoing);
    });
    if (!count) GuestFault_nid_no_patch(__func__);
    WriteStatus(status, incoming, outgoing, __func__);
    return *count;
}

std::int32_t APS5_VABI ucurr_forLocaleAndDate_nid_postfix(const char* locale, double date, std::int32_t index, char16_t* buffer, std::int32_t capacity, std::int32_t* status) {
    if (!status) return 0;
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    if (!buffer && capacity) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return 0;
    }
    std::array<char16_t, ResultCapacity> text{};
    auto outgoing = incoming;
    const auto length = WithLocale(locale, __func__, [&](const char* requested) -> std::optional<std::int32_t> {
        if (Backend::ReadsMissingDate(requested, date, index, &outgoing)) return std::nullopt;
        if (outgoing > 0) return 0;
        return Backend::ForLocaleAndDate(requested, date, index, text.data(), std::min(capacity, ResultCapacity), &outgoing);
    });
    if (!length) GuestFault_nid_no_patch(__func__);
    if (*length > 0) CopyOut(buffer, text.data(), (static_cast<std::size_t>(*length) + 1) * sizeof(char16_t), __func__);
    WriteStatus(status, incoming, outgoing, __func__);
    return *length;
}

UEnumeration* APS5_VABI ucurr_getKeywordValuesForLocale_nid_postfix(const char*, const char* locale, std::int8_t commonlyUsed, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto outgoing = incoming;
    auto* enumeration = WithLocale(locale, __func__, [&](const char* requested) {
        return Backend::GetKeywordValuesForLocale(requested, commonlyUsed, &outgoing, "ucurr_getKeywordValuesForLocale_nid_postfix");
    });
    return PublishEnumeration(enumeration, status, incoming, outgoing, __func__);
}

std::int32_t APS5_VABI ucurr_getNumericCode_nid_postfix(const char16_t* currency) {
    return currency ? Backend::GetNumericCode(ReadText(currency, __func__).c_str()) : 0;
}

}
