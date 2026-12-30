#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libSceIcu/NumberingSystemBackend.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

namespace {

namespace Backend = Icu::NumberingSystemBackend;

constexpr std::size_t PageBytes = 0x1000;

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() {
        errno = saved;
    }
};

struct NumberingSystemSlot {
    void* handle;
    explicit NumberingSystemSlot(void* system) : handle(system) {}
    NumberingSystemSlot(const NumberingSystemSlot&) = delete;
    NumberingSystemSlot& operator=(const NumberingSystemSlot&) = delete;
    ~NumberingSystemSlot() {
        if (handle) {
            ErrnoGuard guard;
            Backend::Close(handle);
        }
    }
};

std::shared_ptr<NumberingSystemSlot> MakeSlot(void* opened) {
    if (!opened) return nullptr;
    std::unique_ptr<void, void (*)(void*)> owned(opened, Backend::Close);
    auto slot = std::make_shared<NumberingSystemSlot>(owned.get());
    owned.release();
    return slot;
}

std::mutex g_systemsMutex;
std::unordered_map<const void*, std::shared_ptr<NumberingSystemSlot>> g_openSystems;

std::shared_ptr<NumberingSystemSlot> Acquire(const void* system, const char* caller) {
    if (!system) GuestFault_nid_no_patch(caller);
    std::lock_guard lock(g_systemsMutex);
    const auto it = g_openSystems.find(system);
    if (it == g_openSystems.end()) NotImplemented_nid_no_patch(caller);
    return it->second;
}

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
    if (!status) GuestFault_nid_no_patch(caller);
    std::int32_t value = 0;
    if (!CopyIn(&value, status, sizeof(value))) GuestFault_nid_no_patch(caller);
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (outgoing != incoming) CopyOut(status, &outgoing, sizeof(outgoing), caller);
}

std::string ReadGuestCString(const char* source, const char* caller) {
    std::string text;
    char chunk[PageBytes];
    for (;;) {
        const auto address = reinterpret_cast<std::uintptr_t>(source) + text.size();
        const std::size_t count = PageBytes - address % PageBytes;
        if (!CopyIn(chunk, reinterpret_cast<const void*>(address), count)) GuestFault_nid_no_patch(caller);
        const auto* end = std::find(chunk, chunk + count, '\0');
        text.append(chunk, static_cast<std::size_t>(end - chunk));
        if (end != chunk + count) return text;
    }
}

template<typename TOpen>
UNumberingSystem* OpenWithStatus(std::int32_t* status, const char* caller, TOpen open) {
    const auto incoming = ReadStatus(status, caller);
    if (incoming > 0) return nullptr;
    auto outgoing = incoming;
    std::shared_ptr<NumberingSystemSlot> slot;
    {
        ErrnoGuard guard;
        slot = open(outgoing);
    }
    WriteStatus(status, incoming, outgoing, caller);
    if (!slot || !slot->handle) return nullptr;
    void* const raw = slot->handle;
    std::lock_guard lock(g_systemsMutex);
    g_openSystems.emplace(raw, std::move(slot));
    return static_cast<UNumberingSystem*>(raw);
}

}

extern "C" {

void APS5_VABI unumsys_close_nid_postfix(UNumberingSystem* unumsys) {
    if (!unumsys) return;
    std::shared_ptr<NumberingSystemSlot> slot;
    {
        std::lock_guard lock(g_systemsMutex);
        const auto it = g_openSystems.find(unumsys);
        if (it == g_openSystems.end()) NotImplemented_nid_no_patch(__func__);
        slot = std::move(it->second);
        g_openSystems.erase(it);
    }
}

const char* APS5_VABI unumsys_getName_nid_postfix(const UNumberingSystem* unumsys) {
    const auto slot = Acquire(unumsys, __func__);
    ErrnoGuard guard;
    return Backend::GetName(slot->handle);
}

std::int8_t APS5_VABI unumsys_isAlgorithmic_nid_postfix(const UNumberingSystem* unumsys) {
    const auto slot = Acquire(unumsys, __func__);
    ErrnoGuard guard;
    return Backend::IsAlgorithmic(slot->handle);
}

UNumberingSystem* APS5_VABI unumsys_open_nid_postfix(const char* locale, std::int32_t* status) {
    return OpenWithStatus(status, __func__, [&](std::int32_t& outgoing) -> std::shared_ptr<NumberingSystemSlot> {
        const std::string requested = locale ? ReadGuestCString(locale, __func__) : std::string();
        std::lock_guard localeLock(Icu::hostDefaultLocaleMutex);
        const std::string guestDefault = Icu::DefaultLocaleName();
        if (!Backend::UseDefaultLocale(guestDefault.c_str())) NotImplemented_nid_no_patch(__func__);
        return MakeSlot(Backend::Open((locale ? requested : guestDefault).c_str(), &outgoing));
    });
}

UEnumeration* APS5_VABI unumsys_openAvailableNames_nid_postfix(std::int32_t* status) {
    ErrnoGuard guard;
    try {
        return Backend::OpenAvailableNames(status);
    } catch (const std::invalid_argument&) {
        GuestFault_nid_no_patch(__func__);
    }
}

UNumberingSystem* APS5_VABI unumsys_openByName_nid_postfix(const char* name, std::int32_t* status) {
    return OpenWithStatus(status, __func__, [&](std::int32_t& outgoing) -> std::shared_ptr<NumberingSystemSlot> {
        const std::string copiedName = name ? ReadGuestCString(name, __func__) : std::string();
        return MakeSlot(Backend::OpenByName(name ? copiedName.c_str() : nullptr, &outgoing));
    });
}

}
