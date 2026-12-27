#include "prx/libSceIcu/Currency.hpp"
#include "prx/libSceIcu/CalendarBackend.hpp"
#include "prx/libSceIcu/CurrencyBackend.hpp"
#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>

namespace {

namespace Backend = Icu::CurrencyBackend;

constexpr std::int32_t StandardUsage = 0;
constexpr std::int32_t CashUsage = 1;
constexpr std::size_t CodeLength = 3;
constexpr std::int32_t InitialCapacity = 16;
constexpr char16_t Unwritten = 0xffff;

using CurrencyCode = std::array<char16_t, CodeLength + 1>;

std::mutex g_registryMutex;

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
    if (!status || !CopyIn(&value, status, sizeof(value))) GuestFault_nid_no_patch(caller);
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (outgoing != incoming) CopyOut(status, &outgoing, sizeof(outgoing), caller);
}

template<class TChar>
std::basic_string<TChar> ReadText(const TChar* source, const char* caller) {
    constexpr std::size_t PageBytes = 0x1000;
    std::basic_string<TChar> text;
    TChar chunk[PageBytes / sizeof(TChar)];
    for (;;) {
        const auto address = reinterpret_cast<std::uintptr_t>(source) + text.size() * sizeof(TChar);
        const std::size_t count = std::max<std::size_t>((PageBytes - address % PageBytes) / sizeof(TChar), 1);
        if (!CopyIn(chunk, reinterpret_cast<const void*>(address), count * sizeof(TChar))) GuestFault_nid_no_patch(caller);
        const TChar* end = std::find(chunk, chunk + count, TChar{});
        text.append(chunk, static_cast<std::size_t>(end - chunk));
        if (end != chunk + count) return text;
    }
}

std::string ReadRegionLocale(const char* locale, const char* caller) {
    if (locale) return ReadText(locale, caller);
    const std::string name = Icu::DefaultLocaleName();
    return name.substr(0, name.find('@'));
}

CurrencyCode ReadMetadataCode(const char16_t* currency, const char* caller) {
    CurrencyCode code{};
    if (!CopyIn(code.data(), currency, sizeof(char16_t))) GuestFault_nid_no_patch(caller);
    if (code[0] && !CopyIn(code.data() + 1, currency + 1, (CodeLength - 1) * sizeof(char16_t))) {
        GuestFault_nid_no_patch(caller);
    }
    return code;
}

template<class TAction>
std::int32_t WriteCode(char16_t* buffer, std::int32_t capacity, std::int32_t incoming, std::int32_t& outgoing,
                       const char* caller, TAction action) {
    std::int32_t available = std::min(capacity, InitialCapacity);
    for (;;) {
        std::u16string text(static_cast<std::size_t>(std::max(available, 0)) + 1, Unwritten);
        outgoing = incoming;
        const std::int32_t length = action(buffer ? text.data() : nullptr, available, &outgoing);
        if (length >= available && available < capacity) {
            available = length < capacity ? length + 1 : capacity;
            continue;
        }
        if (length < available && text[static_cast<std::size_t>(length)] == 0) {
            CopyOut(buffer, text.data(), (static_cast<std::size_t>(length) + 1) * sizeof(char16_t), caller);
        }
        return length;
    }
}

std::int32_t FractionDigits(const char16_t* currency, std::int32_t usage, std::int32_t* status, const char* caller) {
    const auto incoming = ReadStatus(status, caller);
    if (incoming > 0) return 0;
    CurrencyCode code{};
    const bool reads = currency && (usage == StandardUsage || usage == CashUsage);
    if (reads) code = ReadMetadataCode(currency, caller);
    auto outgoing = incoming;
    const auto digits = Backend::GetDefaultFractionDigits(reads ? code.data() : nullptr, usage, &outgoing);
    WriteStatus(status, incoming, outgoing, caller);
    return digits;
}

double RoundingIncrement(const char16_t* currency, std::int32_t usage, std::int32_t* status, const char* caller) {
    const auto incoming = ReadStatus(status, caller);
    if (incoming > 0) {
        char16_t first = 0;
        if (currency && !CopyIn(&first, currency, sizeof(first))) GuestFault_nid_no_patch(caller);
        return 0.0;
    }
    CurrencyCode code{};
    if (currency) code = ReadMetadataCode(currency, caller);
    auto outgoing = incoming;
    const auto increment = Backend::GetRoundingIncrement(currency ? code.data() : nullptr, usage, &outgoing);
    WriteStatus(status, incoming, outgoing, caller);
    return increment;
}

}

extern "C" {

std::int32_t APS5_VABI ucurr_countCurrencies_nid_postfix(const char* locale, double date, std::int32_t* status) {
    if (!status) return 0;
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    const auto name = ReadRegionLocale(locale, __func__);
    if (Backend::ReadsMissingDate(name.c_str(), date, 0)) GuestFault_nid_no_patch(__func__);
    auto outgoing = incoming;
    const auto count = Backend::CountCurrencies(name.c_str(), date, &outgoing);
    WriteStatus(status, incoming, outgoing, __func__);
    return count;
}

std::int32_t APS5_VABI ucurr_forLocale_nid_postfix(const char* locale, char16_t* buffer, std::int32_t capacity,
                                                   std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    std::string name;
    if (capacity >= 0 && (buffer || capacity == 0)) name = ReadRegionLocale(locale, __func__);
    std::int32_t outgoing = incoming;
    const auto length = WriteCode(buffer, capacity, incoming, outgoing, __func__,
                                  [&](char16_t* text, std::int32_t available, std::int32_t* local) {
                                      const std::lock_guard lock(g_registryMutex);
                                      return Backend::ForLocale(name.c_str(), text, available, local);
                                  });
    WriteStatus(status, incoming, outgoing, __func__);
    return length;
}

std::int32_t APS5_VABI ucurr_forLocaleAndDate_nid_postfix(const char* locale, double date, std::int32_t index,
                                                          char16_t* buffer, std::int32_t capacity, std::int32_t* status) {
    if (!status) return 0;
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    std::string name;
    if (buffer || capacity == 0) {
        name = ReadRegionLocale(locale, __func__);
        if (index > 0 && Backend::ReadsMissingDate(name.c_str(), date, index)) GuestFault_nid_no_patch(__func__);
    }
    std::int32_t outgoing = incoming;
    const auto length = WriteCode(buffer, capacity, incoming, outgoing, __func__,
                                  [&](char16_t* text, std::int32_t available, std::int32_t* local) {
                                      return Backend::ForLocaleAndDate(name.c_str(), date, index, text, available, local);
                                  });
    WriteStatus(status, incoming, outgoing, __func__);
    return length;
}

std::int32_t APS5_VABI ucurr_getDefaultFractionDigits_nid_postfix(const char16_t* currency, std::int32_t* status) {
    return FractionDigits(currency, StandardUsage, status, __func__);
}

std::int32_t APS5_VABI ucurr_getDefaultFractionDigitsForUsage_nid_postfix(const char16_t* currency, std::int32_t usage,
                                                                          std::int32_t* status) {
    return FractionDigits(currency, usage, status, __func__);
}

UEnumeration* APS5_VABI ucurr_getKeywordValuesForLocale_nid_postfix(const char*, const char* locale,
                                                                    std::int8_t commonlyUsed, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    const auto name = ReadRegionLocale(locale, __func__);
    auto outgoing = incoming;
    auto* values = Backend::GetKeywordValuesForLocale(name.c_str(), commonlyUsed, &outgoing, __func__);
    try {
        WriteStatus(status, incoming, outgoing, __func__);
    } catch (...) {
        if (values) uenum_close_nid_postfix(values);
        throw;
    }
    return values;
}

std::int32_t APS5_VABI ucurr_getNumericCode_nid_postfix(const char16_t* currency) {
    return currency ? Backend::GetNumericCode(ReadText(currency, __func__).c_str()) : 0;
}

const char16_t* APS5_VABI ucurr_getPluralName_nid_postfix(const char16_t* currency, const char* locale,
                                                          std::int8_t* isChoiceFormat, const char* pluralCount,
                                                          std::int32_t* length, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    const auto requested = locale ? ReadText(locale, __func__) : std::string();
    CurrencyCode code{};
    const bool readable = currency && CopyIn(code.data(), currency, CodeLength * sizeof(char16_t));
    auto outgoing = incoming;
    std::int8_t choice = 1;
    std::int32_t units = 0;
    const char16_t* name = nullptr;
    {
        const std::lock_guard lock(Icu::hostDefaultLocaleMutex);
        const std::string guestLocale = Icu::DefaultLocaleName();
        Icu::CalendarBackend::UseDefaultLocale(guestLocale.c_str());
        const auto& localeText = locale ? requested : guestLocale;
        std::string count;
        if (Backend::AcceptsLocale(localeText.c_str())) {
            if (!readable) GuestFault_nid_no_patch(__func__);
            if (!Backend::HasNames()) NotImplemented_nid_no_patch(__func__);
            if (pluralCount && Backend::HasPluralNames(code.data(), localeText.c_str())) {
                count = ReadText(pluralCount, __func__);
            }
        }
        name = Backend::GetPluralName(code.data(), localeText.c_str(), &choice, count.c_str(), &units, &outgoing);
    }
    if (name == code.data()) {
        if (!length) GuestFault_nid_no_patch(__func__);
        units = static_cast<std::int32_t>(ReadText(currency, __func__).size());
        name = currency;
    }
    if (name && length) CopyOut(length, &units, sizeof(units), __func__);
    if (isChoiceFormat && choice == 0) CopyOut(isChoiceFormat, &choice, sizeof(choice), __func__);
    WriteStatus(status, incoming, outgoing, __func__);
    return name;
}

double APS5_VABI ucurr_getRoundingIncrement_nid_postfix(const char16_t* currency, std::int32_t* status) {
    return RoundingIncrement(currency, StandardUsage, status, __func__);
}

double APS5_VABI ucurr_getRoundingIncrementForUsage_nid_postfix(const char16_t* currency, std::int32_t usage,
                                                                std::int32_t* status) {
    return RoundingIncrement(currency, usage, status, __func__);
}

std::int8_t APS5_VABI ucurr_isAvailable_nid_postfix(const char16_t* currency, double from, double to, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0 || !currency) return 0;
    const auto code = ReadText(currency, __func__);
    auto outgoing = incoming;
    const bool available = Backend::IsAvailable(code.c_str(), from, to, &outgoing);
    WriteStatus(status, incoming, outgoing, __func__);
    return available ? 1 : 0;
}

UCurrRegistryKey APS5_VABI ucurr_register_nid_postfix(const char16_t* currency, const char* locale, std::int32_t* status) {
    if (!status) return nullptr;
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    const auto name = ReadRegionLocale(locale, __func__);
    CurrencyCode code{};
    const bool readable = currency && CopyIn(code.data(), currency, CodeLength * sizeof(char16_t));
    auto outgoing = incoming;
    const auto key = Backend::Register(readable ? code.data() : nullptr, name.c_str(), &outgoing);
    if (outgoing <= 0 && currency && !readable) GuestFault_nid_no_patch(__func__);
    WriteStatus(status, incoming, outgoing, __func__);
    return key;
}

std::int8_t APS5_VABI ucurr_unregister_nid_postfix(UCurrRegistryKey key, std::int32_t* status) {
    if (!status) return 0;
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    auto outgoing = incoming;
    const std::lock_guard lock(g_registryMutex);
    return Backend::Unregister(key, &outgoing) ? 1 : 0;
}

}
