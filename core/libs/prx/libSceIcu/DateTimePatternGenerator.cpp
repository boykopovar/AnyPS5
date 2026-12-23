#include "prx/libSceIcu/DateTimePatternGeneratorBackend.hpp"
#include "prx/libSceIcu/DefaultLocaleName.hpp"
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

namespace {

constexpr std::int32_t ProbeCapacity = 256;
constexpr std::size_t PageBytes = 0x1000;

struct Generator {
    void* handle = nullptr;
    std::mutex mutex;
    Generator() = default;
    Generator(const Generator&) = delete;
    Generator& operator=(const Generator&) = delete;
    ~Generator() { Icu::DateTimePatternGeneratorBackend::Close(handle); }
};

std::mutex g_openMutex;
std::mutex g_generatorsMutex;
std::unordered_map<const void*, std::shared_ptr<Generator>> g_openGenerators;

std::shared_ptr<Generator> Acquire(const void* generator, const char* caller) {
    if (!generator) GuestFault_nid_no_patch(caller);
    std::lock_guard lock(g_generatorsMutex);
    const auto it = g_openGenerators.find(generator);
    if (it == g_openGenerators.end()) NotImplemented_nid_no_patch(caller);
    return it->second;
}

void CopyIn(void* destination, const void* source, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(caller);
}

void CopyOut(void* destination, const void* source, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(caller);
}

std::int32_t ReadStatus(const std::int32_t* status, const char* caller) {
    std::int32_t value = 0;
    CopyIn(&value, status, sizeof(value), caller);
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (outgoing != incoming) CopyOut(status, &outgoing, sizeof(outgoing), caller);
}

template<typename TChar>
std::basic_string<TChar> ReadText(const TChar* source, std::int32_t length, const char* caller) {
    std::basic_string<TChar> text;
    if (length < -1) return text;
    TChar chunk[PageBytes / sizeof(TChar)];
    while (length < 0 || text.size() < static_cast<std::size_t>(length)) {
        const auto address = reinterpret_cast<std::uintptr_t>(source) + text.size() * sizeof(TChar);
        std::size_t count = std::max<std::size_t>((PageBytes - address % PageBytes) / sizeof(TChar), 1);
        if (length >= 0) count = std::min(count, static_cast<std::size_t>(length) - text.size());
        CopyIn(chunk, reinterpret_cast<const void*>(address), count * sizeof(TChar), caller);
        const TChar* end = length < 0 ? std::find(chunk, chunk + count, TChar{}) : chunk + count;
        text.append(chunk, static_cast<std::size_t>(end - chunk));
        if (length < 0 && end != chunk + count) break;
    }
    return text;
}

template<typename TQuery>
std::int32_t Extract(char16_t* destination, std::int32_t capacity, std::int32_t* status, std::int32_t incoming,
                     const char* caller, TQuery query) {
    char16_t probe[ProbeCapacity]{};
    std::u16string heap;
    char16_t* buffer = destination ? probe : nullptr;
    std::int32_t hostCapacity = std::min(capacity, ProbeCapacity);
    auto outgoing = incoming;
    auto length = query(buffer, hostCapacity, &outgoing);
    if (destination && hostCapacity < capacity && length >= hostCapacity) {
        hostCapacity = static_cast<std::int32_t>(std::min<std::int64_t>(capacity, std::int64_t{length} + 1));
        heap.resize(static_cast<std::size_t>(hostCapacity));
        buffer = heap.data();
        outgoing = incoming;
        length = query(buffer, hostCapacity, &outgoing);
    }
    if (destination && hostCapacity > 0 && outgoing <= 0) {
        const auto units = static_cast<std::size_t>(std::min<std::int64_t>(hostCapacity, std::int64_t{length} + 1));
        CopyOut(destination, buffer, units * sizeof(char16_t), caller);
    }
    WriteStatus(status, incoming, outgoing, caller);
    return length;
}

std::int32_t BestPattern(UDateTimePatternGenerator* dtpg, const char16_t* skeleton, std::int32_t length,
                         std::int32_t options, char16_t* bestPattern, std::int32_t capacity, std::int32_t* status,
                         const char* caller) {
    const auto incoming = ReadStatus(status, caller);
    if (incoming > 0) return 0;
    if (!skeleton && length != 0) {
        WriteStatus(status, incoming, Icu::IllegalArgument, caller);
        return 0;
    }
    const auto generator = Acquire(dtpg, caller);
    const auto text = ReadText(skeleton, length, caller);
    std::lock_guard lock(generator->mutex);
    return Extract(bestPattern, capacity, status, incoming, caller,
                   [&](char16_t* buffer, std::int32_t size, std::int32_t* local) {
                       return Icu::DateTimePatternGeneratorBackend::GetBestPattern(
                           generator->handle, text.c_str(), length, options, buffer, size, local);
                   });
}

}

extern "C" {

void APS5_VABI udatpg_close_nid_postfix(UDateTimePatternGenerator* dtpg) {
    if (!dtpg) {
        return;
    }
    std::shared_ptr<Generator> generator;
    std::lock_guard lock(g_generatorsMutex);
    const auto it = g_openGenerators.find(dtpg);
    if (it == g_openGenerators.end()) NotImplemented_nid_no_patch(__func__);
    generator = std::move(it->second);
    g_openGenerators.erase(it);
}

std::int32_t APS5_VABI udatpg_getBestPattern_nid_postfix(UDateTimePatternGenerator* dtpg, const char16_t* skeleton, std::int32_t length,
                                                         char16_t* bestPattern, std::int32_t capacity, std::int32_t* status) {
    return BestPattern(dtpg, skeleton, length, UDATPG_MATCH_NO_OPTIONS, bestPattern, capacity, status, __func__);
}

std::int32_t APS5_VABI udatpg_getBestPatternWithOptions_nid_postfix(
    UDateTimePatternGenerator* dtpg,
    const char16_t* skeleton,
    std::int32_t length,
    UDateTimePatternMatchOptions options,
    char16_t* bestPattern,
    std::int32_t capacity,
    std::int32_t* pErrorCode) {
    return BestPattern(dtpg, skeleton, length, options, bestPattern, capacity, pErrorCode, __func__);
}

std::int32_t APS5_VABI udatpg_getFieldDisplayName_nid_postfix(const UDateTimePatternGenerator* dtpg,
                                                                        std::int32_t field,
                                                                        std::int32_t width,
                                                                        char16_t* fieldName,
                                                                        std::int32_t capacity,
                                                                        std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return -1;
    if (fieldName == nullptr ? capacity != 0 : capacity < 0) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return -1;
    }
    const auto generator = Acquire(dtpg, __func__);
    if (!Icu::DateTimePatternGeneratorBackend::KnownField(field, width)) NotImplemented_nid_no_patch(__func__);
    std::lock_guard lock(generator->mutex);
    return Extract(fieldName, capacity, status, incoming, __func__,
                   [&](char16_t* buffer, std::int32_t size, std::int32_t* local) {
                       return Icu::DateTimePatternGeneratorBackend::GetFieldDisplayName(
                           generator->handle, field, width, buffer, size, local);
                   });
}

std::int32_t APS5_VABI udatpg_getSkeleton_nid_postfix(UDateTimePatternGenerator*, const char16_t* pattern, std::int32_t length,
                                                     char16_t* skeleton, std::int32_t capacity, std::int32_t* errorCode) {
    const auto incoming = ReadStatus(errorCode, __func__);
    if (incoming > 0) return 0;
    if (!pattern && length != 0) {
        WriteStatus(errorCode, incoming, Icu::IllegalArgument, __func__);
        return 0;
    }
    const auto text = ReadText(pattern, length, __func__);
    return Extract(skeleton, capacity, errorCode, incoming, __func__,
                   [&](char16_t* buffer, std::int32_t size, std::int32_t* local) {
                       return Icu::DateTimePatternGeneratorBackend::GetSkeleton(text.c_str(), length, buffer, size, local);
                   });
}

UDateTimePatternGenerator* APS5_VABI udatpg_open_nid_postfix(const char* locale, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    const std::string requested = locale ? ReadText(locale, -1, __func__) : std::string();
    const auto generator = std::make_shared<Generator>();
    auto outgoing = incoming;
    {
        std::lock_guard lock(g_openMutex);
        const std::string guestDefault = Icu::DefaultLocaleName();
        if (!Icu::DateTimePatternGeneratorBackend::SetDefaultLocale(guestDefault.c_str())) NotImplemented_nid_no_patch(__func__);
        generator->handle = Icu::DateTimePatternGeneratorBackend::Open((locale ? requested : guestDefault).c_str(), &outgoing);
    }
    void* const opened = generator->handle;
    WriteStatus(status, incoming, outgoing, __func__);
    if (!opened) return nullptr;
    std::lock_guard lock(g_generatorsMutex);
    g_openGenerators.emplace(opened, generator);
    return static_cast<UDateTimePatternGenerator*>(opened);
}

}
