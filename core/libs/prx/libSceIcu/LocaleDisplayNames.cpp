#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libSceIcu/LocaleDisplayNamesBackend.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

std::mutex g_namesMutex;
std::unordered_map<const void*, std::shared_ptr<void>> g_openNames;

std::shared_ptr<void> Acquire(const void* names, const char* caller) {
    std::lock_guard lock(g_namesMutex);
    const auto it = g_openNames.find(names);
    if (it == g_openNames.end()) GuestFault_nid_no_patch(caller);
    return it->second;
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
    if (!CopyIn(&value, status, sizeof(value))) GuestFault_nid_no_patch(caller);
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (outgoing == incoming) return;
    if (!CopyOut(status, &outgoing, sizeof(outgoing))) GuestFault_nid_no_patch(caller);
}

std::string ReadGuestCString(const char* source, const char* caller) {
    std::string text;
    for (;;) {
        char chunk[0x1000];
        const auto address = reinterpret_cast<std::uintptr_t>(source) + text.size();
        const std::size_t count = sizeof(chunk) - address % sizeof(chunk);
        if (!CopyIn(chunk, source + text.size(), count)) GuestFault_nid_no_patch(caller);
        const auto* end = static_cast<const char*>(std::memchr(chunk, 0, count));
        text.append(chunk, end ? static_cast<std::size_t>(end - chunk) : count);
        if (end) return text;
    }
}

using Query = std::int32_t (*)(const void*, const char*, const char*, char16_t*, std::int32_t, std::int32_t*);

std::int32_t DisplayName(const ULocaleDisplayNames* names, const char* code, const char* value, bool needsValue,
                         char16_t* result, std::int32_t maxResultSize, std::int32_t* status, const char* caller,
                         Query query) {
    const auto incoming = ReadStatus(status, caller);
    if (incoming > 0) return 0;
    if (!names || !code || (needsValue && !value) || (!result && maxResultSize > 0) || maxResultSize < 0) {
        WriteStatus(status, incoming, Icu::IllegalArgument, caller);
        return 0;
    }
    const auto handle = Acquire(names, caller);
    const std::string hostCode = ReadGuestCString(code, caller);
    const std::string hostValue = needsValue ? ReadGuestCString(value, caller) : std::string();
    const auto capacity = static_cast<std::size_t>(maxResultSize);
    std::vector<char16_t> written(capacity + 1, 0);
    auto outgoing = incoming;
    const std::int32_t length = query(handle.get(), hostCode.c_str(), hostValue.c_str(), result ? written.data() : nullptr,
                                      maxResultSize, &outgoing);
    if (result && capacity > 0) {
        std::vector<char16_t> probe(capacity + 1, 0xffff);
        auto probeStatus = incoming;
        query(handle.get(), hostCode.c_str(), hostValue.c_str(), probe.data(), maxResultSize, &probeStatus);
        std::size_t units = 0;
        while (units < capacity && written[units] == probe[units]) ++units;
        if (units > 0 && !CopyOut(result, written.data(), units * sizeof(char16_t))) GuestFault_nid_no_patch(caller);
    }
    WriteStatus(status, incoming, outgoing, caller);
    return length;
}

std::int32_t LocaleQuery(const void* names, const char* code, const char*, char16_t* result, std::int32_t capacity,
                         std::int32_t* status) {
    return Icu::LocaleDisplayNamesBackend::LocaleDisplayName(names, code, result, capacity, status);
}

std::int32_t ScriptQuery(const void* names, const char* code, const char*, char16_t* result, std::int32_t capacity,
                         std::int32_t* status) {
    return Icu::LocaleDisplayNamesBackend::ScriptDisplayName(names, code, result, capacity, status);
}

std::int32_t RegionQuery(const void* names, const char* code, const char*, char16_t* result, std::int32_t capacity,
                         std::int32_t* status) {
    return Icu::LocaleDisplayNamesBackend::RegionDisplayName(names, code, result, capacity, status);
}

}

extern "C" {

void APS5_VABI uldn_close_nid_postfix(ULocaleDisplayNames* names) {
    if (!names) return;
    std::shared_ptr<void> handle;
    {
        std::lock_guard lock(g_namesMutex);
        const auto it = g_openNames.find(names);
        if (it == g_openNames.end()) GuestFault_nid_no_patch(__func__);
        handle = std::move(it->second);
        g_openNames.erase(it);
    }
}

std::int32_t APS5_VABI uldn_keyValueDisplayName_nid_postfix(const ULocaleDisplayNames* names, const char* key, const char* value, char16_t* result, std::int32_t maxResultSize, std::int32_t* status) {
    return DisplayName(names, key, value, true, result, maxResultSize, status, __func__, Icu::LocaleDisplayNamesBackend::KeyValueDisplayName);
}

std::int32_t APS5_VABI uldn_localeDisplayName_nid_postfix(const ULocaleDisplayNames* names, const char* locale, char16_t* result, std::int32_t maxResultSize, std::int32_t* status) {
    return DisplayName(names, locale, nullptr, false, result, maxResultSize, status, __func__, LocaleQuery);
}

ULocaleDisplayNames* APS5_VABI uldn_openForContext_nid_postfix(const char* locale, std::int32_t* contexts, std::int32_t length, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    const std::string hostLocale = locale ? ReadGuestCString(locale, __func__) : std::string(Icu::DefaultLocaleName());
    std::vector<std::int32_t> hostContexts(length > 0 ? static_cast<std::size_t>(length) : 0u);
    if (!hostContexts.empty() && !CopyIn(hostContexts.data(), contexts, hostContexts.size() * sizeof(std::int32_t))) {
        GuestFault_nid_no_patch(__func__);
    }
    auto outgoing = incoming;
    void* opened = Icu::LocaleDisplayNamesBackend::OpenForContext(
        hostLocale.c_str(), hostContexts.data(), static_cast<std::int32_t>(hostContexts.size()), &outgoing);
    if (!opened) {
        WriteStatus(status, incoming, outgoing, __func__);
        return nullptr;
    }
    std::shared_ptr<void> handle(opened, Icu::LocaleDisplayNamesBackend::Close);
    {
        std::lock_guard lock(g_namesMutex);
        g_openNames.emplace(opened, handle);
    }
    try {
        WriteStatus(status, incoming, outgoing, __func__);
    } catch (...) {
        std::lock_guard lock(g_namesMutex);
        g_openNames.erase(opened);
        throw;
    }
    return static_cast<ULocaleDisplayNames*>(opened);
}

std::int32_t APS5_VABI uldn_regionDisplayName_nid_postfix(const ULocaleDisplayNames* names, const char* region, char16_t* result, std::int32_t maxResultSize, std::int32_t* status) {
    return DisplayName(names, region, nullptr, false, result, maxResultSize, status, __func__, RegionQuery);
}

std::int32_t APS5_VABI uldn_scriptDisplayName_nid_postfix(const ULocaleDisplayNames* names, const char* script, char16_t* result, std::int32_t maxResultSize, std::int32_t* status) {
    return DisplayName(names, script, nullptr, false, result, maxResultSize, status, __func__, ScriptQuery);
}

}
