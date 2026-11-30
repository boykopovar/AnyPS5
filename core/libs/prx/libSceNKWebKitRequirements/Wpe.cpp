#include "prx/libSceNKWebKitRequirements/include/Identified.hpp"
#include "prx/libSceNKWebKitRequirements/include/InventoryExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <wpe/input.h>

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

bool CopyIn(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

bool CopyOut(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

std::string ReadCString(const char* text, const char* caller) {
    std::string result;
    for (std::size_t index = 0;; ++index) {
        char character = 0;
        if (!text || !CopyIn(&character, text + index, 1)) throw std::invalid_argument(std::string(caller) + ": unreadable type");
        if (!character) return result;
        result.push_back(character);
    }
}

std::string ReadBytes(const char* data, std::uint64_t length, const char* caller) {
    if (length >= std::numeric_limits<std::size_t>::max()) throw std::bad_alloc();
    std::string result(static_cast<std::size_t>(length), '\0');
    if (length && !CopyIn(result.data(), data, result.size())) throw std::invalid_argument(std::string(caller) + ": unreadable string data");
    return result;
}

struct PasteboardState {
    std::mutex mutex;
    std::map<std::string, std::string> entries;
    NKWebKit::WpePasteboard* handle = nullptr;
};

PasteboardState& State() {
    static PasteboardState state;
    return state;
}

void FreeStrings(NKWebKit::WpePasteboardString* strings, std::uint64_t count) {
    for (std::uint64_t index = 0; index < count; ++index) wpe_pasteboard_string_free(&strings[index]);
    free_nid_postfix(strings);
}

void RequireSingleton(const PasteboardState& state, const NKWebKit::WpePasteboard* pasteboard, const char* caller) {
    if (!pasteboard || pasteboard != state.handle) throw std::invalid_argument(std::string(caller) + ": unknown pasteboard");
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
    {
        const int savedErrno = errno;
        const bool readable = GuestCopyIn_nid_no_patch(&current, string, sizeof(current));
        errno = savedErrno;
        if (!readable) throw std::invalid_argument("wpe_pasteboard_string_initialize: unreadable string");
    }
    if (current.data) return;
    if (length >= std::numeric_limits<std::size_t>::max()) throw std::bad_alloc();

    std::unique_ptr<char[]> staging(new char[length]);
    if (length) {
        const int savedErrno = errno;
        const bool readable = GuestCopyIn_nid_no_patch(staging.get(), contents, length);
        errno = savedErrno;
        if (!readable) throw std::invalid_argument("wpe_pasteboard_string_initialize: unreadable contents");
    }

    std::unique_ptr<void, decltype(&free_nid_postfix)> allocation(calloc_nid_postfix(length + 1, 1), free_nid_postfix);
    if (!allocation) throw std::bad_alloc();
    if (length) {
        const int savedErrno = errno;
        const bool writable = GuestCopyOut_nid_no_patch(allocation.get(), staging.get(), length);
        errno = savedErrno;
        if (!writable) throw std::invalid_argument("wpe_pasteboard_string_initialize: unwritable string data");
    }

    const NKWebKit::WpePasteboardString result{static_cast<char*>(allocation.get()), length};
    {
        const int savedErrno = errno;
        const bool writable = GuestCopyOut_nid_no_patch(string, &result, sizeof(result));
        errno = savedErrno;
        if (!writable) throw std::invalid_argument("wpe_pasteboard_string_initialize: unwritable string");
    }
    allocation.release();
}

void APS5_VABI wpe_pasteboard_string_free(NKWebKit::WpePasteboardString* string) {
    NKWebKit::WpePasteboardString current{};
    {
        const int savedErrno = errno;
        const bool readable = GuestCopyIn_nid_no_patch(&current, string, sizeof(current));
        errno = savedErrno;
        if (!readable) throw std::invalid_argument("wpe_pasteboard_string_free: unreadable string");
    }
    const NKWebKit::WpePasteboardString empty{};
    {
        const int savedErrno = errno;
        const bool writable = GuestCopyOut_nid_no_patch(string, &empty, sizeof(empty));
        errno = savedErrno;
        if (!writable) throw std::invalid_argument("wpe_pasteboard_string_free: unwritable string");
    }
    free_nid_postfix(current.data);
}

NKWebKit::WpePasteboard* APS5_VABI wpe_pasteboard_get_singleton() {
    PasteboardState& state = State();
    std::lock_guard lock(state.mutex);
    if (!state.handle) {
        void* block = calloc_nid_postfix(1, 2 * sizeof(void*));
        if (!block) throw std::bad_alloc();
        state.handle = static_cast<NKWebKit::WpePasteboard*>(block);
    }
    return state.handle;
}

void APS5_VABI wpe_pasteboard_get_types(NKWebKit::WpePasteboard* pasteboard, NKWebKit::WpePasteboardStringVector* types) {
    std::vector<std::string> names;
    {
        PasteboardState& state = State();
        std::lock_guard lock(state.mutex);
        RequireSingleton(state, pasteboard, __func__);
        for (const auto& entry : state.entries) names.push_back(entry.first);
    }
    if (names.empty()) return;

    auto* strings = static_cast<NKWebKit::WpePasteboardString*>(calloc_nid_postfix(names.size(), sizeof(NKWebKit::WpePasteboardString)));
    if (!strings) throw std::bad_alloc();
    std::size_t initialized = 0;
    try {
        for (; initialized < names.size(); ++initialized)
            wpe_pasteboard_string_initialize(&strings[initialized], names[initialized].data(), names[initialized].size());
        const NKWebKit::WpePasteboardStringVector result{strings, names.size()};
        if (!CopyOut(types, &result, sizeof(result))) throw std::invalid_argument("wpe_pasteboard_get_types: unwritable vector");
    } catch (...) {
        FreeStrings(strings, initialized);
        throw;
    }
}

void APS5_VABI wpe_pasteboard_string_vector_free(NKWebKit::WpePasteboardStringVector* vector) {
    NKWebKit::WpePasteboardStringVector current{};
    if (!CopyIn(&current, vector, sizeof(current))) throw std::invalid_argument("wpe_pasteboard_string_vector_free: unreadable vector");
    const NKWebKit::WpePasteboardStringVector empty{};
    if (!CopyOut(vector, &empty, sizeof(empty))) throw std::invalid_argument("wpe_pasteboard_string_vector_free: unwritable vector");
    if (current.strings) FreeStrings(current.strings, current.length);
}

void APS5_VABI wpe_pasteboard_get_string(NKWebKit::WpePasteboard* pasteboard, const char* type, NKWebKit::WpePasteboardString* string) {
    std::string value;
    {
        PasteboardState& state = State();
        std::lock_guard lock(state.mutex);
        RequireSingleton(state, pasteboard, __func__);
        const std::string key = ReadCString(type, __func__);
        const auto found = state.entries.find(key);
        if (found == state.entries.end()) return;
        value = found->second;
    }
    wpe_pasteboard_string_initialize(string, value.data(), value.size());
}

void APS5_VABI wpe_pasteboard_write(NKWebKit::WpePasteboard* pasteboard, NKWebKit::WpePasteboardStringMap* map) {
    PasteboardState& state = State();
    std::lock_guard lock(state.mutex);
    RequireSingleton(state, pasteboard, __func__);
    NKWebKit::WpePasteboardStringMap current{};
    if (!CopyIn(&current, map, sizeof(current))) throw std::invalid_argument("wpe_pasteboard_write: unreadable map");
    std::map<std::string, std::string> entries;
    if (current.length) {
        if (current.length > std::numeric_limits<std::size_t>::max() / sizeof(NKWebKit::WpePasteboardStringPair)) throw std::bad_alloc();
        std::vector<NKWebKit::WpePasteboardStringPair> pairs(static_cast<std::size_t>(current.length));
        if (!CopyIn(pairs.data(), current.pairs, pairs.size() * sizeof(pairs[0])))
            throw std::invalid_argument("wpe_pasteboard_write: unreadable pairs");
        for (const auto& pair : pairs)
            entries.insert({ReadBytes(pair.type.data, pair.type.length, __func__), ReadBytes(pair.string.data, pair.string.length, __func__)});
    }
    state.entries = std::move(entries);
}

}
