#include "prx/libSceIcu/IdnaBackend.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

struct InfoLayout {
    std::int16_t size;
    std::int8_t isTransitionalDifferent;
    std::int8_t reservedB3;
    std::uint32_t errors;
    std::int32_t reservedI2;
    std::int32_t reservedI3;
};
static_assert(sizeof(InfoLayout) == 16);

std::mutex g_idnaMutex;
std::unordered_map<const void*, std::shared_ptr<void>> g_openIdna;

std::shared_ptr<void> Acquire(const void* idna, const char* caller) {
    std::lock_guard lock(g_idnaMutex);
    const auto it = g_openIdna.find(idna);
    if (it == g_openIdna.end()) GuestFault_nid_no_patch(caller);
    return it->second;
}

void CopyIn(void* destination, const void* source, std::size_t bytes, const char* caller) {
    if (bytes == 0) return;
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(caller);
}

void CopyOut(void* destination, const void* source, std::size_t bytes, const char* caller) {
    if (bytes == 0) return;
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(caller);
}

std::int32_t ReadStatus(const std::int32_t* status, const char* caller) {
    if (!status) GuestFault_nid_no_patch(caller);
    std::int32_t value = 0;
    CopyIn(&value, status, sizeof(value), caller);
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (outgoing != incoming) CopyOut(status, &outgoing, sizeof(outgoing), caller);
}

std::u16string ReadName(const char16_t* source, std::int32_t length, const char* caller) {
    std::u16string text;
    if (length >= 0) {
        text.resize(static_cast<std::size_t>(length));
        CopyIn(text.data(), source, text.size() * sizeof(char16_t), caller);
        return text;
    }
    constexpr std::size_t PageSize = 0x1000;
    for (;;) {
        char16_t chunk[PageSize / sizeof(char16_t)];
        const auto address = reinterpret_cast<std::uintptr_t>(source + text.size());
        const std::size_t count = std::max<std::size_t>((PageSize - address % PageSize) / sizeof(char16_t), 1);
        CopyIn(chunk, source + text.size(), count * sizeof(char16_t), caller);
        const auto* end = std::find(chunk, chunk + count, u'\0');
        text.append(chunk, static_cast<std::size_t>(end - chunk));
        Icu::Checked(static_cast<std::int64_t>(text.size()));
        if (end != chunk + count) return text;
    }
}

using Convert = Icu::IdnaBackend::Conversion (*)(const void*, const std::u16string&, std::int32_t*);

std::int32_t ConvertName(const UIDNA* idna, const char16_t* name, std::int32_t length, char16_t* dest,
                         std::int32_t capacity, UIDNAInfo* pInfo, std::int32_t* pErrorCode, const char* caller,
                         Convert convert) {
    const auto incoming = ReadStatus(pErrorCode, caller);
    if (incoming > 0) return 0;
    std::int16_t infoSize = 0;
    if (pInfo) CopyIn(&infoSize, pInfo, sizeof(infoSize), caller);
    if (infoSize < static_cast<std::int16_t>(sizeof(InfoLayout)) ||
        (name == nullptr ? length != 0 : length < -1) ||
        (dest == nullptr ? capacity != 0 : capacity < 0) ||
        (dest == name && name != nullptr)) {
        WriteStatus(pErrorCode, incoming, Icu::IllegalArgument, caller);
        return 0;
    }
    auto* infoBytes = reinterpret_cast<std::uint8_t*>(pInfo);
    const std::vector<std::uint8_t> zeros(static_cast<std::size_t>(infoSize) - sizeof(infoSize), 0);
    CopyOut(infoBytes + sizeof(infoSize), zeros.data(), zeros.size(), caller);

    const auto handle = Acquire(idna, caller);
    const std::u16string source = ReadName(name, length, caller);
    auto outgoing = incoming;
    auto result = convert(handle.get(), source, &outgoing);

    const std::int8_t transitional = result.transitionalDifferent ? 1 : 0;
    CopyOut(infoBytes + offsetof(InfoLayout, isTransitionalDifferent), &transitional, sizeof(transitional), caller);
    CopyOut(infoBytes + offsetof(InfoLayout, errors), &result.errors, sizeof(result.errors), caller);

    const auto written = static_cast<std::int32_t>(result.text.size());
    if (outgoing <= 0 && written <= capacity) {
        const std::size_t units = result.text.size() + (written < capacity ? 1 : 0);
        CopyOut(dest, result.text.c_str(), units * sizeof(char16_t), caller);
    }
    Icu::Terminate(result.text.data(), capacity, written, &outgoing);
    WriteStatus(pErrorCode, incoming, outgoing, caller);
    return written;
}

}

extern "C" {

void APS5_VABI uidna_close_nid_postfix(UIDNA* idna) {
    if (!idna) return;
    std::shared_ptr<void> handle;
    {
        std::lock_guard lock(g_idnaMutex);
        const auto it = g_openIdna.find(idna);
        if (it == g_openIdna.end()) GuestFault_nid_no_patch(__func__);
        handle = std::move(it->second);
        g_openIdna.erase(it);
    }
}

std::int32_t APS5_VABI uidna_nameToASCII_nid_postfix(const UIDNA* idna, const char16_t* name, std::int32_t length, char16_t* dest,
                             std::int32_t capacity, UIDNAInfo* pInfo, std::int32_t* pErrorCode) {
    return ConvertName(idna, name, length, dest, capacity, pInfo, pErrorCode, __func__, Icu::IdnaBackend::NameToAscii);
}

std::int32_t APS5_VABI uidna_nameToUnicode_nid_postfix(const UIDNA* idna, const char16_t* name, std::int32_t length, char16_t* dest,
                             std::int32_t capacity, UIDNAInfo* pInfo, std::int32_t* pErrorCode) {
    return ConvertName(idna, name, length, dest, capacity, pInfo, pErrorCode, __func__, Icu::IdnaBackend::NameToUnicode);
}

UIDNA* APS5_VABI uidna_openUTS46_nid_postfix(std::uint32_t options, std::int32_t* pErrorCode) {
    const auto incoming = ReadStatus(pErrorCode, __func__);
    if (incoming > 0) return nullptr;
    auto outgoing = incoming;
    std::shared_ptr<void> handle(Icu::IdnaBackend::OpenUts46(options, &outgoing), Icu::IdnaBackend::Close);
    WriteStatus(pErrorCode, incoming, outgoing, __func__);
    if (!handle) return nullptr;
    std::lock_guard lock(g_idnaMutex);
    g_openIdna.emplace(handle.get(), handle);
    return static_cast<UIDNA*>(handle.get());
}

}
