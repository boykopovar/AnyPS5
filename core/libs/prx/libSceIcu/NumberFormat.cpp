#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libSceIcu/NumberFormatBackend.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

constexpr std::int32_t BufferOverflowError = 15;
constexpr std::int32_t StringNotTerminatedWarning = -124;

std::mutex g_formatsMutex;
std::unordered_set<const void*> g_openFormats;

void RegisterFormat(const void* fmt) {
    if (!fmt) return;
    std::lock_guard lock(g_formatsMutex);
    g_openFormats.insert(fmt);
}

bool IsRegisteredFormat(const void* fmt) {
    if (!fmt) return false;
    std::lock_guard lock(g_formatsMutex);
    return g_openFormats.contains(fmt);
}

bool UnregisterFormat(const void* fmt) {
    if (!fmt) return false;
    std::lock_guard lock(g_formatsMutex);
    return g_openFormats.erase(fmt) > 0;
}

bool CopyIn(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return ok;
}

bool CopyOut(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return ok;
}

std::int32_t ReadStatus(const std::int32_t* status, const char* caller) {
    Icu::RequireStatus(status);
    std::int32_t value = 0;
    if (!CopyIn(&value, status, sizeof(value))) {
        throw std::invalid_argument(std::string(caller) + ": unreadable status");
    }
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (outgoing == incoming) return;
    if (!CopyOut(status, &outgoing, sizeof(outgoing))) {
        throw std::invalid_argument(std::string(caller) + ": unwritable status");
    }
}

std::string ReadGuestCString(const char* source, std::int32_t length, const char* caller) {
    std::string text;
    if (length >= 0) {
        if (length == 0) return text;
        text.resize(static_cast<std::size_t>(length));
        if (!CopyIn(text.data(), source, static_cast<std::size_t>(length))) {
            throw std::invalid_argument(std::string(caller) + ": unreadable string");
        }
        return text;
    }
    for (;;) {
        char chunk[0x1000];
        const auto address = reinterpret_cast<std::uintptr_t>(source) + text.size();
        const std::size_t count = sizeof(chunk) - (address % sizeof(chunk));
        if (!CopyIn(chunk, reinterpret_cast<const char*>(address), count)) {
            throw std::invalid_argument(std::string(caller) + ": unreadable string");
        }
        const auto* end = static_cast<const char*>(std::memchr(chunk, 0, count));
        text.append(chunk, end ? static_cast<std::size_t>(end - chunk) : count);
        if (end) return text;
    }
}

std::u16string ReadGuestU16String(const char16_t* source, std::int32_t length, const char* caller) {
    std::u16string text;
    if (length >= 0) {
        if (length == 0) return text;
        text.resize(static_cast<std::size_t>(length));
        if (!CopyIn(text.data(), source, static_cast<std::size_t>(length) * sizeof(char16_t))) {
            throw std::invalid_argument(std::string(caller) + ": unreadable u16 string");
        }
        return text;
    }
    for (;;) {
        char16_t unit = 0;
        if (!CopyIn(&unit, source + text.size(), sizeof(unit))) {
            throw std::invalid_argument(std::string(caller) + ": unreadable u16 string");
        }
        if (unit == 0) return text;
        text.push_back(unit);
    }
}

void CopyFormattedOutput(char16_t* destination, std::int32_t capacity, const std::vector<char16_t>& hostBuffer,
                         std::int32_t length, std::int32_t outgoingStatus, const char* caller) {
    if (!destination || capacity <= 0) return;
    if (outgoingStatus > 0 && outgoingStatus != BufferOverflowError) return;
    std::int32_t toCopy = 0;
    if (outgoingStatus == BufferOverflowError || outgoingStatus == StringNotTerminatedWarning || length >= capacity) {
        toCopy = capacity;
    } else if (length >= 0) {
        toCopy = length + 1;
    }
    if (toCopy > 0 && !CopyOut(destination, hostBuffer.data(), static_cast<std::size_t>(toCopy) * sizeof(char16_t))) {
        throw std::invalid_argument(std::string(caller) + ": unwritable output");
    }
}

}

extern "C" {

UNumberFormat* APS5_VABI unum_open_nid_postfix(std::int32_t style, const char16_t* pattern, std::int32_t patternLength,
                                               const char* locale, UParseError* parseError, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    if (patternLength < -1 || (!pattern && patternLength > 0)) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return nullptr;
    }

    std::u16string hostPattern;
    const char16_t* patternPtr = nullptr;
    std::int32_t hostPatternLen = 0;
    if (pattern) {
        hostPattern = ReadGuestU16String(pattern, patternLength, __func__);
        patternPtr = hostPattern.c_str();
        hostPatternLen = static_cast<std::int32_t>(hostPattern.size());
    }

    const std::string hostLocale = locale ? ReadGuestCString(locale, -1, __func__) : Icu::DefaultLocaleName();

    Icu::NumberFormatBackend::ParseErrorData hostParseError{};
    Icu::NumberFormatBackend::ParseErrorData* parseErrorPtr = nullptr;
    if (parseError) {
        if (!CopyIn(&hostParseError, parseError, sizeof(hostParseError))) {
            throw std::invalid_argument("unum_open: unreadable parseError");
        }
        parseErrorPtr = &hostParseError;
    }

    std::int32_t outgoing = incoming;
    void* fmt = Icu::NumberFormatBackend::Open(style, patternPtr, hostPatternLen, hostLocale.c_str(), parseErrorPtr,
                                               &outgoing);
    if (parseError && !CopyOut(parseError, &hostParseError, sizeof(hostParseError))) {
        if (fmt) Icu::NumberFormatBackend::Close(fmt);
        throw std::invalid_argument("unum_open: unwritable parseError");
    }
    if (fmt) RegisterFormat(fmt);
    WriteStatus(status, incoming, outgoing, __func__);
    return static_cast<UNumberFormat*>(fmt);
}

void APS5_VABI unum_close_nid_postfix(UNumberFormat* fmt) {
    if (!fmt) return;
    if (!UnregisterFormat(fmt)) throw std::runtime_error("unum_close: invalid UNumberFormat handle");
    Icu::NumberFormatBackend::Close(fmt);
}

UNumberFormat* APS5_VABI unum_clone_nid_postfix(const UNumberFormat* fmt, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    if (!IsRegisteredFormat(fmt)) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return nullptr;
    }
    std::int32_t outgoing = incoming;
    void* cloned = Icu::NumberFormatBackend::Clone(fmt, &outgoing);
    if (cloned) RegisterFormat(cloned);
    WriteStatus(status, incoming, outgoing, __func__);
    return static_cast<UNumberFormat*>(cloned);
}

std::int32_t APS5_VABI unum_formatDouble_nid_postfix(const UNumberFormat* format, double number, char16_t* result,
                                                     std::int32_t resultLength, UFieldPosition* position,
                                                     std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return -1;
    if (!IsRegisteredFormat(format) || (result == nullptr ? resultLength != 0 : resultLength < 0)) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return -1;
    }

    Icu::NumberFormatBackend::FieldPositionData hostPos{};
    Icu::NumberFormatBackend::FieldPositionData* posPtr = nullptr;
    if (position) {
        if (!CopyIn(&hostPos, position, sizeof(hostPos))) {
            throw std::invalid_argument("unum_formatDouble: unreadable position");
        }
        posPtr = &hostPos;
    }

    std::vector<char16_t> hostBuffer(static_cast<std::size_t>(std::max<std::int32_t>(resultLength, 0)));
    std::int32_t outgoing = incoming;
    const std::int32_t len = Icu::NumberFormatBackend::FormatDouble(
        format, number, resultLength > 0 ? hostBuffer.data() : nullptr, resultLength, posPtr, &outgoing);
    CopyFormattedOutput(result, resultLength, hostBuffer, len, outgoing, __func__);
    if (position && !CopyOut(position, &hostPos, sizeof(hostPos))) {
        throw std::invalid_argument("unum_formatDouble: unwritable position");
    }
    WriteStatus(status, incoming, outgoing, __func__);
    return len;
}

std::int32_t APS5_VABI unum_formatDoubleForFields_nid_postfix(const UNumberFormat* format, double number,
                                                              char16_t* result, std::int32_t resultLength,
                                                              UFieldPositionIterator* fpositer,
                                                              std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return -1;
    if (!IsRegisteredFormat(format) || (result == nullptr ? resultLength != 0 : resultLength < 0)) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return -1;
    }

    std::vector<char16_t> hostBuffer(static_cast<std::size_t>(std::max<std::int32_t>(resultLength, 0)));
    std::int32_t outgoing = incoming;
    const std::int32_t len = Icu::NumberFormatBackend::FormatDoubleForFields(
        format, number, resultLength > 0 ? hostBuffer.data() : nullptr, resultLength, fpositer, &outgoing);
    CopyFormattedOutput(result, resultLength, hostBuffer, len, outgoing, __func__);
    WriteStatus(status, incoming, outgoing, __func__);
    return len;
}

std::int32_t APS5_VABI unum_formatDecimal_nid_postfix(const UNumberFormat* fmt, const char* number,
                                                      std::int32_t length, char16_t* result,
                                                      std::int32_t resultLength, UFieldPosition* position,
                                                      std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return -1;
    if (!IsRegisteredFormat(fmt) || !number || length < -1 ||
        (result == nullptr ? resultLength != 0 : resultLength < 0)) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return -1;
    }

    const std::string hostNumber = ReadGuestCString(number, length, __func__);
    Icu::NumberFormatBackend::FieldPositionData hostPos{};
    Icu::NumberFormatBackend::FieldPositionData* posPtr = nullptr;
    if (position) {
        if (!CopyIn(&hostPos, position, sizeof(hostPos))) {
            throw std::invalid_argument("unum_formatDecimal: unreadable position");
        }
        posPtr = &hostPos;
    }

    std::vector<char16_t> hostBuffer(static_cast<std::size_t>(std::max<std::int32_t>(resultLength, 0)));
    std::int32_t outgoing = incoming;
    const std::int32_t len = Icu::NumberFormatBackend::FormatDecimal(
        fmt, hostNumber.c_str(), static_cast<std::int32_t>(hostNumber.size()),
        resultLength > 0 ? hostBuffer.data() : nullptr, resultLength, posPtr, &outgoing);
    CopyFormattedOutput(result, resultLength, hostBuffer, len, outgoing, __func__);
    if (position && !CopyOut(position, &hostPos, sizeof(hostPos))) {
        throw std::invalid_argument("unum_formatDecimal: unwritable position");
    }
    WriteStatus(status, incoming, outgoing, __func__);
    return len;
}

std::int32_t APS5_VABI unum_getSymbol_nid_postfix(const UNumberFormat* format, std::int32_t symbol, char16_t* buffer,
                                                  std::int32_t size, std::int32_t* status) {
    if (!status) return 0;
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    if (!IsRegisteredFormat(format) || (buffer == nullptr ? size != 0 : size < 0)) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return 0;
    }

    std::vector<char16_t> hostBuffer(static_cast<std::size_t>(std::max<std::int32_t>(size, 0)));
    std::int32_t outgoing = incoming;
    const std::int32_t len = Icu::NumberFormatBackend::GetSymbol(
        format, symbol, size > 0 ? hostBuffer.data() : nullptr, size, &outgoing);
    CopyFormattedOutput(buffer, size, hostBuffer, len, outgoing, __func__);
    WriteStatus(status, incoming, outgoing, __func__);
    return len;
}

std::int32_t APS5_VABI unum_getTextAttribute_nid_postfix(const UNumberFormat* fmt, std::int32_t tag, char16_t* result,
                                                         std::int32_t resultLength, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    if (!IsRegisteredFormat(fmt) || (result == nullptr ? resultLength != 0 : resultLength < 0)) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return 0;
    }

    std::vector<char16_t> hostBuffer(static_cast<std::size_t>(std::max<std::int32_t>(resultLength, 0)));
    std::int32_t outgoing = incoming;
    const std::int32_t len = Icu::NumberFormatBackend::GetTextAttribute(
        fmt, tag, resultLength > 0 ? hostBuffer.data() : nullptr, resultLength, &outgoing);
    CopyFormattedOutput(result, resultLength, hostBuffer, len, outgoing, __func__);
    WriteStatus(status, incoming, outgoing, __func__);
    return len;
}

void APS5_VABI unum_setAttribute_nid_postfix(UNumberFormat* fmt, std::int32_t attr, std::int32_t newValue) {
    if (!IsRegisteredFormat(fmt)) return;
    Icu::NumberFormatBackend::SetAttribute(fmt, attr, newValue);
}

void APS5_VABI unum_setTextAttribute_nid_postfix(UNumberFormat* fmt, std::int32_t tag, const char16_t* newValue,
                                                 std::int32_t newValueLength, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    if (!IsRegisteredFormat(fmt) || newValueLength < -1 || (!newValue && newValueLength > 0)) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return;
    }

    std::u16string hostValue;
    const char16_t* valuePtr = nullptr;
    std::int32_t hostValueLen = 0;
    if (newValue) {
        hostValue = ReadGuestU16String(newValue, newValueLength, __func__);
        valuePtr = hostValue.c_str();
        hostValueLen = static_cast<std::int32_t>(hostValue.size());
    }

    std::int32_t outgoing = incoming;
    Icu::NumberFormatBackend::SetTextAttribute(fmt, tag, valuePtr, hostValueLen, &outgoing);
    WriteStatus(status, incoming, outgoing, __func__);
}

}
