#include "prx/libSceNKWebKitRequirements/include/Identified.hpp"
#include "prx/libSceNKWebKitRequirements/include/InventoryExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <wpe/input.h>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

class PreservedErrno {
public:
    PreservedErrno() : saved(errno) {}
    ~PreservedErrno() { errno = saved; }
    PreservedErrno(const PreservedErrno&) = delete;
    PreservedErrno& operator=(const PreservedErrno&) = delete;

private:
    int saved;
};

bool CopyInPreservingErrno(void* destination, const void* source, std::size_t bytes) {
    const PreservedErrno guard;
    return GuestCopyIn_nid_no_patch(destination, source, bytes);
}

bool CopyOutPreservingErrno(void* destination, const void* source, std::size_t bytes) {
    const PreservedErrno guard;
    return GuestCopyOut_nid_no_patch(destination, source, bytes);
}

bool ReadableSpanPreservingErrno(const void* pointer, std::size_t bytes) {
    const PreservedErrno guard;
    return GuestReadable_nid_no_patch(pointer, bytes);
}

bool AccessibleSpanPreservingErrno(void* pointer, std::size_t bytes) {
    const PreservedErrno guard;
    if (!GuestReadable_nid_no_patch(pointer, bytes)) return false;
    const GuestArena::HostWrite writeGuard(pointer, bytes);
    return writeGuard.Open() && GuestWritable_nid_no_patch(pointer, bytes);
}

std::string ReadGuestCString(const char* source, const char* caller) {
    if (!source) GuestFault_nid_no_patch(caller);
    constexpr std::size_t PageBytes = 0x1000;
    std::string text;
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    const auto maxAddress = std::numeric_limits<std::uintptr_t>::max();
    for (;;) {
        if (text.size() > maxAddress - base) GuestFault_nid_no_patch(caller);
        const std::uintptr_t address = base + text.size();
        const std::size_t toPageEnd = PageBytes - (address % PageBytes);
        const std::size_t remaining = maxAddress - address;
        const std::size_t count = remaining < toPageEnd ? remaining + 1 : toPageEnd;
        char chunk[PageBytes];
        if (!CopyInPreservingErrno(chunk, reinterpret_cast<const void*>(address), count)) {
            GuestFault_nid_no_patch(caller);
        }
        const auto* terminator = static_cast<const char*>(std::memchr(chunk, 0, count));
        text.append(chunk, terminator ? static_cast<std::size_t>(terminator - chunk) : count);
        if (terminator) return text;
    }
}

std::string ReadSizedString(const NKWebKit::WpePasteboardString& entry, const char* caller) {
    if (entry.length == 0) return {};
    if (entry.length > std::numeric_limits<std::size_t>::max() ||
        !ReadableSpanPreservingErrno(entry.data, static_cast<std::size_t>(entry.length))) {
        GuestFault_nid_no_patch(caller);
    }
    const auto length = static_cast<std::size_t>(entry.length);
    std::string value(length, '\0');
    if (!CopyInPreservingErrno(value.data(), entry.data, length)) {
        GuestFault_nid_no_patch(caller);
    }
    return value;
}

struct GenericPasteboard {
    std::mutex mutex;
    std::map<std::string, std::string> entries;
};

struct VectorElementsGuard {
    NKWebKit::WpePasteboardString* strings = nullptr;
    std::size_t initialized = 0;

    ~VectorElementsGuard() {
        if (!strings) return;
        for (std::size_t index = 0; index < initialized; ++index) {
            wpe_pasteboard_string_free(strings + index);
        }
        free_nid_postfix(strings);
    }
};

void* APS5_VABI GenericInitialize(NKWebKit::WpePasteboard*) {
    return new GenericPasteboard();
}

void APS5_VABI GenericGetTypes(void* data, NKWebKit::WpePasteboardStringVector* outVector) {
    if (!data) GuestFault_nid_no_patch(__func__);
    auto& pasteboard = *static_cast<GenericPasteboard*>(data);
    std::vector<std::string> keys;
    {
        std::lock_guard lock(pasteboard.mutex);
        if (pasteboard.entries.empty()) return;
        keys.reserve(pasteboard.entries.size());
        for (const auto& entry : pasteboard.entries) {
            keys.push_back(entry.first);
        }
    }
    if (!AccessibleSpanPreservingErrno(outVector, sizeof(*outVector))) {
        GuestFault_nid_no_patch(__func__);
    }
    VectorElementsGuard guard;
    guard.strings = static_cast<NKWebKit::WpePasteboardString*>(
        calloc_nid_postfix(keys.size(), sizeof(NKWebKit::WpePasteboardString)));
    if (!guard.strings) throw std::bad_alloc();
    if (!AccessibleSpanPreservingErrno(guard.strings, keys.size() * sizeof(NKWebKit::WpePasteboardString))) {
        GuestFault_nid_no_patch(__func__);
    }
    for (const auto& key : keys) {
        wpe_pasteboard_string_initialize(guard.strings + guard.initialized, key.data(), key.size());
        ++guard.initialized;
    }
    const NKWebKit::WpePasteboardStringVector result{guard.strings, keys.size()};
    if (!CopyOutPreservingErrno(outVector, &result, sizeof(result))) {
        GuestFault_nid_no_patch(__func__);
    }
    guard.strings = nullptr;
}

void APS5_VABI GenericGetString(void* data, const char* type, NKWebKit::WpePasteboardString* outString) {
    if (!data) GuestFault_nid_no_patch(__func__);
    const std::string key = ReadGuestCString(type, __func__);
    auto& pasteboard = *static_cast<GenericPasteboard*>(data);
    std::optional<std::string> foundValue;
    {
        std::lock_guard lock(pasteboard.mutex);
        const auto it = pasteboard.entries.find(key);
        if (it == pasteboard.entries.end()) return;
        foundValue = it->second;
    }
    if (!AccessibleSpanPreservingErrno(outString, sizeof(*outString))) {
        GuestFault_nid_no_patch(__func__);
    }
    wpe_pasteboard_string_initialize(outString, foundValue->data(), foundValue->size());
}

void APS5_VABI GenericWrite(void* data, NKWebKit::WpePasteboardStringMap* map) {
    if (!data) GuestFault_nid_no_patch(__func__);
    NKWebKit::WpePasteboardStringMap guestMap{};
    if (!CopyInPreservingErrno(&guestMap, map, sizeof(guestMap))) {
        GuestFault_nid_no_patch(__func__);
    }
    std::map<std::string, std::string> nextEntries;
    if (guestMap.length > 0) {
        if (guestMap.length > std::numeric_limits<std::size_t>::max() / sizeof(NKWebKit::WpePasteboardStringPair)) {
            GuestFault_nid_no_patch(__func__);
        }
        const std::size_t pairBytes = static_cast<std::size_t>(guestMap.length) * sizeof(NKWebKit::WpePasteboardStringPair);
        if (!ReadableSpanPreservingErrno(guestMap.pairs, pairBytes)) {
            GuestFault_nid_no_patch(__func__);
        }
        for (std::uint64_t index = 0; index < guestMap.length; ++index) {
            NKWebKit::WpePasteboardStringPair pair{};
            if (!CopyInPreservingErrno(&pair, guestMap.pairs + index, sizeof(pair))) {
                GuestFault_nid_no_patch(__func__);
            }
            std::string key = ReadSizedString(pair.type, __func__);
            std::string value = ReadSizedString(pair.string, __func__);
            nextEntries.emplace(std::move(key), std::move(value));
        }
    }
    auto& pasteboard = *static_cast<GenericPasteboard*>(data);
    std::lock_guard lock(pasteboard.mutex);
    pasteboard.entries.swap(nextEntries);
}

const NKWebKit::WpePasteboardInterface GenericPasteboardInterface{
    GenericInitialize,
    GenericGetTypes,
    GenericGetString,
    GenericWrite,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
};

template <typename TSlot, typename... TArgs>
void DispatchPasteboard(NKWebKit::WpePasteboard* pasteboard, TSlot NKWebKit::WpePasteboardInterface::* slotMember,
                        const char* caller, TArgs... args) {
    NKWebKit::WpePasteboard guestPasteboard{};
    if (!CopyInPreservingErrno(&guestPasteboard, pasteboard, sizeof(guestPasteboard)) || !guestPasteboard.interface) {
        GuestFault_nid_no_patch(caller);
    }
    NKWebKit::WpePasteboardInterface guestInterface{};
    if (!CopyInPreservingErrno(&guestInterface, guestPasteboard.interface, sizeof(guestInterface))) {
        GuestFault_nid_no_patch(caller);
    }
    const auto slot = guestInterface.*slotMember;
    if (!slot) GuestFault_nid_no_patch(caller);
    slot(guestPasteboard.interfaceData, args...);
}

} // namespace

extern "C" {

std::uint32_t APS5_VABI wpe_key_code_to_unicode_nid_postfix(std::uint32_t keyCode) {
    return wpe_key_code_to_unicode(keyCode);
}

std::uint32_t APS5_VABI wpe_unicode_to_key_code_nid_postfix(std::uint32_t character) {
    return wpe_unicode_to_key_code(character);
}

void APS5_VABI wpe_pasteboard_string_initialize(NKWebKit::WpePasteboardString* string, const char* contents, std::uint64_t length) {
    NKWebKit::WpePasteboardString current{};
    if (!CopyInPreservingErrno(&current, string, sizeof(current))) {
        throw std::invalid_argument("wpe_pasteboard_string_initialize: unreadable string");
    }
    if (current.data) return;
    if (length >= std::numeric_limits<std::size_t>::max()) throw std::bad_alloc();

    std::unique_ptr<char[]> staging(new char[length]);
    if (length && !CopyInPreservingErrno(staging.get(), contents, length)) {
        throw std::invalid_argument("wpe_pasteboard_string_initialize: unreadable contents");
    }

    std::unique_ptr<void, decltype(&free_nid_postfix)> allocation(calloc_nid_postfix(length + 1, 1), free_nid_postfix);
    if (!allocation) throw std::bad_alloc();
    if (length && !CopyOutPreservingErrno(allocation.get(), staging.get(), length)) {
        throw std::invalid_argument("wpe_pasteboard_string_initialize: unwritable string data");
    }

    const NKWebKit::WpePasteboardString result{static_cast<char*>(allocation.get()), length};
    if (!CopyOutPreservingErrno(string, &result, sizeof(result))) {
        throw std::invalid_argument("wpe_pasteboard_string_initialize: unwritable string");
    }
    allocation.release();
}

void APS5_VABI wpe_pasteboard_string_free(NKWebKit::WpePasteboardString* string) {
    NKWebKit::WpePasteboardString current{};
    if (!CopyInPreservingErrno(&current, string, sizeof(current))) {
        throw std::invalid_argument("wpe_pasteboard_string_free: unreadable string");
    }
    const NKWebKit::WpePasteboardString empty{};
    if (!CopyOutPreservingErrno(string, &empty, sizeof(empty))) {
        throw std::invalid_argument("wpe_pasteboard_string_free: unwritable string");
    }
    free_nid_postfix(current.data);
}

void APS5_VABI wpe_pasteboard_string_vector_free(NKWebKit::WpePasteboardStringVector* vector) {
    NKWebKit::WpePasteboardStringVector current{};
    if (!CopyInPreservingErrno(&current, vector, sizeof(current))) {
        GuestFault_nid_no_patch(__func__);
    }
    if (!AccessibleSpanPreservingErrno(vector, sizeof(*vector))) {
        GuestFault_nid_no_patch(__func__);
    }
    if (current.strings) {
        if (current.length > std::numeric_limits<std::size_t>::max() / sizeof(NKWebKit::WpePasteboardString)) {
            GuestFault_nid_no_patch(__func__);
        }
        const std::size_t elementBytes = static_cast<std::size_t>(current.length) * sizeof(NKWebKit::WpePasteboardString);
        if (elementBytes > 0 && !AccessibleSpanPreservingErrno(current.strings, elementBytes)) {
            GuestFault_nid_no_patch(__func__);
        }
        for (std::uint64_t index = 0; index < current.length; ++index) {
            wpe_pasteboard_string_free(current.strings + index);
        }
    }
    const NKWebKit::WpePasteboardStringVector empty{};
    if (!CopyOutPreservingErrno(vector, &empty, sizeof(empty))) {
        GuestFault_nid_no_patch(__func__);
    }
    free_nid_postfix(current.strings);
}

NKWebKit::WpePasteboard* APS5_VABI wpe_pasteboard_get_singleton() {
    const PreservedErrno guard;
    static std::mutex singletonMutex;
    static NKWebKit::WpePasteboard* singleton = nullptr;
    std::lock_guard lock(singletonMutex);
    if (singleton) return singleton;
    std::unique_ptr<void, decltype(&free_nid_postfix)> allocation(
        calloc_nid_postfix(1, sizeof(NKWebKit::WpePasteboard)), free_nid_postfix);
    if (!allocation) throw std::bad_alloc();
    std::unique_ptr<GenericPasteboard> data(
        static_cast<GenericPasteboard*>(GenericPasteboardInterface.initialize(static_cast<NKWebKit::WpePasteboard*>(allocation.get()))));
    const NKWebKit::WpePasteboard descriptor{
        const_cast<NKWebKit::WpePasteboardInterface*>(&GenericPasteboardInterface), data.get()};
    if (!CopyOutPreservingErrno(allocation.get(), &descriptor, sizeof(descriptor))) {
        GuestFault_nid_no_patch(__func__);
    }
    data.release();
    singleton = static_cast<NKWebKit::WpePasteboard*>(allocation.release());
    return singleton;
}

void APS5_VABI wpe_pasteboard_get_types(NKWebKit::WpePasteboard* pasteboard, NKWebKit::WpePasteboardStringVector* outTypes) {
    DispatchPasteboard(pasteboard, &NKWebKit::WpePasteboardInterface::getTypes, __func__, outTypes);
}

void APS5_VABI wpe_pasteboard_get_string(NKWebKit::WpePasteboard* pasteboard, const char* type,
                                         NKWebKit::WpePasteboardString* outString) {
    DispatchPasteboard(pasteboard, &NKWebKit::WpePasteboardInterface::getString, __func__, type, outString);
}

void APS5_VABI wpe_pasteboard_write(NKWebKit::WpePasteboard* pasteboard, NKWebKit::WpePasteboardStringMap* map) {
    DispatchPasteboard(pasteboard, &NKWebKit::WpePasteboardInterface::write, __func__, map);
}

}
