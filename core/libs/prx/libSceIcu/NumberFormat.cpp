#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libSceIcu/FieldPositionIteratorInternal.hpp"
#include "prx/libSceIcu/NumberFormat.hpp"
#include "prx/libSceIcu/NumberFormatBackend.hpp"
#include "prx/libSceIcu/NumberFormatInternal.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t BufferOverflowError = 15;
constexpr std::int32_t StringNotTerminatedWarning = -124;
constexpr std::int32_t StyleCount = 17;
constexpr std::int32_t PatternDecimalStyle = 0;
constexpr std::int32_t PatternRulebasedStyle = 6;
constexpr std::int32_t MaxSymbolId = 27;
constexpr std::int32_t StackBufferCapacity = 256;

struct FormatSlot {
    void* handle;
    bool owned = true;
    std::mutex mutex;
    explicit FormatSlot(void* fmt) : handle(fmt) {}
    ~FormatSlot() {
        if (handle && owned) Icu::NumberFormatBackend::Close(handle);
    }
};

std::mutex g_formatsMutex;
std::unordered_map<const void*, std::shared_ptr<FormatSlot>> g_openFormats;

bool IsSupportedStyle(std::int32_t style) {
    return style >= 0 && style < StyleCount;
}

bool StyleUsesPattern(std::int32_t style) {
    return style == PatternDecimalStyle || style == PatternRulebasedStyle;
}

std::shared_ptr<FormatSlot> AcquireFormat(const void* fmt) {
    if (!fmt) return nullptr;
    std::lock_guard lock(g_formatsMutex);
    const auto it = g_openFormats.find(fmt);
    return it == g_openFormats.end() ? nullptr : it->second;
}

std::shared_ptr<FormatSlot> UnregisterFormat(const void* fmt) {
    if (!fmt) return nullptr;
    std::lock_guard lock(g_formatsMutex);
    const auto it = g_openFormats.find(fmt);
    if (it == g_openFormats.end()) return nullptr;
    auto slot = std::move(it->second);
    g_openFormats.erase(it);
    return slot;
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

void CopyFormattedOutput(char16_t* destination, std::int32_t capacity, const char16_t* hostBuffer,
                         std::int32_t length, std::int32_t outgoingStatus, const char* caller,
                         bool copyOnOverflow = true) {
    if (!destination || capacity <= 0) return;
    if (outgoingStatus > 0 && (!copyOnOverflow || outgoingStatus != BufferOverflowError)) return;
    std::int32_t toCopy = 0;
    if (outgoingStatus == BufferOverflowError || outgoingStatus == StringNotTerminatedWarning || length >= capacity) {
        toCopy = capacity;
    } else if (length >= 0) {
        toCopy = length + 1;
    }
    if (toCopy > 0 && !CopyOut(destination, hostBuffer, static_cast<std::size_t>(toCopy) * sizeof(char16_t))) {
        throw std::invalid_argument(std::string(caller) + ": unwritable output");
    }
}

void PublishFormat(std::shared_ptr<FormatSlot> slot, std::int32_t* status, std::int32_t incoming,
                   std::int32_t outgoing, const char* caller) {
    const void* key = slot ? slot->handle : nullptr;
    if (key) {
        std::lock_guard lock(g_formatsMutex);
        g_openFormats.emplace(key, slot);
    }
    try {
        WriteStatus(status, incoming, outgoing, caller);
    } catch (...) {
        if (key) {
            std::lock_guard lock(g_formatsMutex);
            g_openFormats.erase(key);
        }
        throw;
    }
}

template<typename Fn>
std::int32_t RunFormattedQuery(char16_t* destination, std::int32_t capacity, std::int32_t incoming,
                               std::int32_t& outgoing, const char* caller, Fn&& fn, bool copyOnOverflow = true) {
    if (capacity == 0) {
        outgoing = incoming;
        return fn(nullptr, 0, &outgoing);
    }
    char16_t stackBuffer[StackBufferCapacity]{};
    const std::int32_t probeCapacity = std::min(capacity, StackBufferCapacity);
    std::int32_t probeStatus = incoming;
    const std::int32_t len = fn(stackBuffer, probeCapacity, &probeStatus);
    const bool needRetry = capacity > StackBufferCapacity &&
        (probeStatus == BufferOverflowError || probeStatus == StringNotTerminatedWarning || len >= StackBufferCapacity);
    if (!needRetry) {
        outgoing = probeStatus;
        CopyFormattedOutput(destination, capacity, stackBuffer, len, outgoing, caller, copyOnOverflow);
        return len;
    }
    const std::size_t hostCapacity = static_cast<std::size_t>(
        std::min<std::int64_t>(capacity, static_cast<std::int64_t>(len) + 1));
    std::vector<char16_t> hostBuffer(hostCapacity);
    outgoing = incoming;
    const std::int32_t fullLen = fn(hostBuffer.data(), static_cast<std::int32_t>(hostCapacity), &outgoing);
    CopyFormattedOutput(destination, capacity, hostBuffer.data(), fullLen, outgoing, caller, copyOnOverflow);
    return fullLen;
}

}

namespace Icu {

NumberFormatLock AcquireNumberFormat(const void* fmt) {
    auto slot = AcquireFormat(fmt);
    if (!slot) return {};
    std::unique_lock lock(slot->mutex);
    const void* handle = slot->handle;
    return {std::move(slot), std::move(lock), handle};
}

}

extern "C" {

UNumberFormat* APS5_VABI unum_open_nid_postfix(std::int32_t style, const char16_t* pattern, std::int32_t patternLength,
                                               const char* locale, UParseError* parseError, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    if (!IsSupportedStyle(style)) {
        WriteStatus(status, incoming, Icu::UnsupportedError, __func__);
        return nullptr;
    }
    std::u16string hostPattern;
    const char16_t* patternPtr = nullptr;
    std::int32_t hostPatternLen = 0;
    if (StyleUsesPattern(style)) {
        if (patternLength < -1 || (!pattern && patternLength > 0)) {
            WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
            return nullptr;
        }
        if (pattern) {
            hostPattern = ReadGuestU16String(pattern, patternLength, __func__);
            patternPtr = hostPattern.c_str();
            hostPatternLen = static_cast<std::int32_t>(hostPattern.size());
        }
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
    std::unique_ptr<void, decltype(&Icu::NumberFormatBackend::Close)> rawGuard(
        Icu::NumberFormatBackend::Open(style, patternPtr, hostPatternLen, hostLocale.c_str(), parseErrorPtr, &outgoing),
        &Icu::NumberFormatBackend::Close);
    if (parseError && !CopyOut(parseError, &hostParseError, sizeof(hostParseError))) {
        throw std::invalid_argument("unum_open: unwritable parseError");
    }
    std::shared_ptr<FormatSlot> slot;
    try {
        if (rawGuard) {
            slot = std::make_shared<FormatSlot>(rawGuard.get());
            rawGuard.release();
        }
        PublishFormat(slot, status, incoming, outgoing, __func__);
    } catch (const std::bad_alloc&) {
        WriteStatus(status, incoming, MemoryAllocationError, __func__);
        return nullptr;
    }
    return slot ? static_cast<UNumberFormat*>(slot->handle) : nullptr;
}

void APS5_VABI unum_close_nid_postfix(UNumberFormat* fmt) {
    if (!fmt) return;
    auto slot = UnregisterFormat(fmt);
    if (!slot) throw std::runtime_error("unum_close: invalid UNumberFormat handle");
    std::lock_guard slotLock(slot->mutex);
}

UNumberFormat* APS5_VABI unum_clone_nid_postfix(const UNumberFormat* fmt, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    const auto sourceSlot = AcquireFormat(fmt);
    if (!sourceSlot) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return nullptr;
    }
    std::int32_t outgoing = incoming;
    std::unique_ptr<void, decltype(&Icu::NumberFormatBackend::Close)> rawGuard(
        nullptr, &Icu::NumberFormatBackend::Close);
    {
        std::lock_guard slotLock(sourceSlot->mutex);
        rawGuard.reset(Icu::NumberFormatBackend::Clone(sourceSlot->handle, &outgoing));
    }
    std::shared_ptr<FormatSlot> clonedSlot;
    try {
        if (rawGuard) {
            clonedSlot = std::make_shared<FormatSlot>(rawGuard.get());
            rawGuard.release();
        }
        PublishFormat(clonedSlot, status, incoming, outgoing, __func__);
    } catch (const std::bad_alloc&) {
        WriteStatus(status, incoming, MemoryAllocationError, __func__);
        return nullptr;
    }
    return clonedSlot ? static_cast<UNumberFormat*>(clonedSlot->handle) : nullptr;
}

std::int32_t APS5_VABI unum_formatDouble_nid_postfix(const UNumberFormat* format, double number, char16_t* result,
                                                     std::int32_t resultLength, UFieldPosition* position,
                                                     std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return -1;
    const auto slot = AcquireFormat(format);
    if (!slot || (result == nullptr ? resultLength != 0 : resultLength < 0)) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return -1;
    }

    Icu::NumberFormatBackend::FieldPositionData initialPos{};
    if (position && !CopyIn(&initialPos, position, sizeof(initialPos))) {
        throw std::invalid_argument("unum_formatDouble: unreadable position");
    }
    Icu::NumberFormatBackend::FieldPositionData hostPos = initialPos;

    std::int32_t outgoing = incoming;
    std::int32_t len = 0;
    {
        std::lock_guard slotLock(slot->mutex);
        len = RunFormattedQuery(result, resultLength, incoming, outgoing, __func__,
                                [&](char16_t* buf, std::int32_t cap, std::int32_t* st) {
                                    hostPos = initialPos;
                                    return Icu::NumberFormatBackend::FormatDouble(
                                        slot->handle, number, buf, cap, position ? &hostPos : nullptr, st);
                                });
    }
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
    const auto slot = AcquireFormat(format);
    if (!slot || (result == nullptr ? resultLength != 0 : resultLength < 0)) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return -1;
    }

    std::int32_t outgoing = incoming;
    std::int32_t len = 0;
    {
        std::lock_guard slotLock(slot->mutex);
        Icu::FieldPositionIteratorLock iterLock;
        if (fpositer) {
            iterLock = Icu::AcquireFieldPositionIterator(fpositer, __func__);
        }
        Icu::StagingFieldPositionIterator staging;
        len = RunFormattedQuery(result, resultLength, incoming, outgoing, __func__,
                                [&](char16_t* buf, std::int32_t cap, std::int32_t* st) {
                                    if (!fpositer) {
                                        return Icu::NumberFormatBackend::FormatDoubleForFields(
                                            slot->handle, number, buf, cap, nullptr, st);
                                    }
                                    std::int32_t allocStatus = 0;
                                    auto candidate = Icu::CreateStagingFieldPositionIterator(&allocStatus);
                                    if (allocStatus > 0 || !candidate.native) {
                                        *st = allocStatus > 0 ? allocStatus : MemoryAllocationError;
                                        return -1;
                                    }
                                    const std::int32_t formattedLen =
                                        Icu::NumberFormatBackend::FormatDoubleForFields(
                                            slot->handle, number, buf, cap, candidate.native, st);
                                    if (*st <= 0 || *st == BufferOverflowError) {
                                        staging = std::move(candidate);
                                    }
                                    return formattedLen;
                                });
        WriteStatus(status, incoming, outgoing, __func__);
        if (fpositer && staging.native && (outgoing <= 0 || outgoing == BufferOverflowError)) {
            Icu::CommitFieldPositionIterator(iterLock, staging);
        }
    }
    return len;
}

std::int32_t APS5_VABI unum_formatDecimal_nid_postfix(const UNumberFormat* fmt, const char* number,
                                                      std::int32_t length, char16_t* result,
                                                      std::int32_t resultLength, UFieldPosition* position,
                                                      std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return -1;
    const auto slot = AcquireFormat(fmt);
    if (!slot || !number || length < -1 || (result == nullptr ? resultLength != 0 : resultLength < 0)) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return -1;
    }

    const std::string hostNumber = ReadGuestCString(number, length, __func__);
    Icu::NumberFormatBackend::FieldPositionData initialPos{};
    if (position && !CopyIn(&initialPos, position, sizeof(initialPos))) {
        throw std::invalid_argument("unum_formatDecimal: unreadable position");
    }
    Icu::NumberFormatBackend::FieldPositionData hostPos = initialPos;

    std::int32_t outgoing = incoming;
    std::int32_t len = 0;
    {
        std::lock_guard slotLock(slot->mutex);
        len = RunFormattedQuery(result, resultLength, incoming, outgoing, __func__,
                                [&](char16_t* buf, std::int32_t cap, std::int32_t* st) {
                                    hostPos = initialPos;
                                    return Icu::NumberFormatBackend::FormatDecimal(
                                        slot->handle, hostNumber.c_str(), static_cast<std::int32_t>(hostNumber.size()),
                                        buf, cap, position ? &hostPos : nullptr, st);
                                });
    }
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
    const auto slot = AcquireFormat(format);
    if (!slot || symbol < 0 || symbol > MaxSymbolId || (buffer == nullptr ? size != 0 : size < 0)) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return 0;
    }

    std::int32_t outgoing = incoming;
    std::int32_t len = 0;
    {
        std::lock_guard slotLock(slot->mutex);
        len = RunFormattedQuery(
            buffer, size, incoming, outgoing, __func__,
            [&](char16_t* buf, std::int32_t cap, std::int32_t* st) {
                return Icu::NumberFormatBackend::GetSymbol(slot->handle, symbol, buf, cap, st);
            },
            false);
    }
    WriteStatus(status, incoming, outgoing, __func__);
    return len;
}

std::int32_t APS5_VABI unum_getTextAttribute_nid_postfix(const UNumberFormat* fmt, std::int32_t tag, char16_t* result,
                                                         std::int32_t resultLength, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    const auto slot = AcquireFormat(fmt);
    if (!slot || (result == nullptr ? resultLength != 0 : resultLength < 0)) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return 0;
    }

    std::int32_t outgoing = incoming;
    std::int32_t len = 0;
    {
        std::lock_guard slotLock(slot->mutex);
        len = RunFormattedQuery(result, resultLength, incoming, outgoing, __func__,
                                [&](char16_t* buf, std::int32_t cap, std::int32_t* st) {
                                    return Icu::NumberFormatBackend::GetTextAttribute(slot->handle, tag, buf, cap, st);
                                });
    }
    WriteStatus(status, incoming, outgoing, __func__);
    return len;
}

void APS5_VABI unum_setAttribute_nid_postfix(UNumberFormat* fmt, std::int32_t attr, std::int32_t newValue) {
    const auto slot = AcquireFormat(fmt);
    if (!slot) return;
    std::lock_guard slotLock(slot->mutex);
    Icu::NumberFormatBackend::SetAttribute(slot->handle, attr, newValue);
}

void APS5_VABI unum_setTextAttribute_nid_postfix(UNumberFormat* fmt, std::int32_t tag, const char16_t* newValue,
                                                 std::int32_t newValueLength, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    const auto slot = AcquireFormat(fmt);
    if (!slot || newValueLength < -1 || (!newValue && newValueLength > 0)) {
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
    {
        std::lock_guard slotLock(slot->mutex);
        Icu::NumberFormatBackend::SetTextAttribute(slot->handle, tag, valuePtr, hostValueLen, &outgoing);
    }
    WriteStatus(status, incoming, outgoing, __func__);
}

}

namespace Icu {

bool AdoptNumberFormat(const void* fmt, const std::function<bool(void*)>& adopt) {
    const auto slot = AcquireFormat(fmt);
    if (!slot) return false;
    std::lock_guard slotLock(slot->mutex);
    if (!slot->owned) return false;
    if (!adopt(slot->handle)) return true;
    slot->owned = false;
    UnregisterFormat(fmt);
    return true;
}

}
