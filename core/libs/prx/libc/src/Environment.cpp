#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cstdlib>
#include <cerrno>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <string_view>
#include <vector>
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

namespace {
struct EnvironmentEntry {
    std::unique_ptr<char[]> owned;
    std::size_t capacity = 0;
    bool borrowed = false;
};
struct GuestEnvironment {
    std::mutex mutex;
    char* empty[1]{};
    char** fallback = empty;
    char*** storage = &fallback;
    std::vector<EnvironmentEntry> owned;
    std::unique_ptr<char*[]> published;
};

GuestEnvironment& Environment() {
    static GuestEnvironment state;
    return state;
}

constexpr std::size_t ReadChunk = 512;

std::size_t ChunkSize(const char* text, std::size_t remaining) {
    constexpr std::size_t Page = 4096;
    return std::min({ReadChunk, Page - reinterpret_cast<std::uintptr_t>(text) % Page, remaining});
}

void ReadGuest(void* destination, const void* source, std::size_t bytes, const char* caller) {
    if (!GuestCopyIn_nid_no_patch(destination, source, bytes)) GuestFault_nid_no_patch(caller);
}

char* EntryAt(char** entries, std::size_t index, const char* caller) {
    char* entry = nullptr;
    ReadGuest(&entry, entries + index, sizeof(entry), caller);
    return entry;
}

bool Matches(const char* entry, std::string_view name, const char* caller) {
    char chunk[ReadChunk];
    for (std::size_t offset = 0; offset < name.size();) {
        const std::size_t count = ChunkSize(entry + offset, name.size() - offset);
        ReadGuest(chunk, entry + offset, count, caller);
        if (std::memcmp(chunk, name.data() + offset, count) != 0) return false;
        offset += count;
    }
    char separator = 0;
    ReadGuest(&separator, entry + name.size(), 1, caller);
    return separator == '=';
}

std::string ReadText(const char* text, const char* caller) {
    std::string value;
    char chunk[ReadChunk];
    for (;;) {
        const std::size_t count = ChunkSize(text, ReadChunk);
        ReadGuest(chunk, text, count, caller);
        const std::size_t length = std::string_view(chunk, count).find('\0');
        if (length != std::string_view::npos) return value.append(chunk, length);
        value.append(chunk, count);
        text += count;
    }
}

char* Find(GuestEnvironment& environment, std::string_view name, const char* caller) {
    char** const entries = *environment.storage;
    if (entries == nullptr) return nullptr;
    for (std::size_t index = 0; char* const entry = EntryAt(entries, index, caller); ++index)
        if (Matches(entry, name, caller)) return entry;
    return nullptr;
}

std::vector<char*> Entries(GuestEnvironment& environment, const char* caller) {
    std::vector<char*> entries;
    if (char** const current = *environment.storage)
        for (std::size_t index = 0; char* const entry = EntryAt(current, index, caller); ++index) entries.push_back(entry);
    return entries;
}

std::unique_ptr<char*[]> Table(const std::vector<char*>& entries) {
    auto table = std::make_unique<char*[]>(entries.size() + 1);
    std::copy(entries.begin(), entries.end(), table.get());
    return table;
}

void Publish(GuestEnvironment& environment, std::unique_ptr<char*[]> table) {
    environment.published.swap(table);
    *environment.storage = environment.published.get();
}

bool Contains(const EnvironmentEntry& entry, const char* pointer) {
    const auto start = reinterpret_cast<std::uintptr_t>(entry.owned.get());
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return address >= start && address - start < entry.capacity;
}

EnvironmentEntry* Reusable(GuestEnvironment& environment, std::string_view name, const char* current, const char* caller) {
    for (auto entry = environment.owned.rbegin(); entry != environment.owned.rend(); ++entry) {
        if (current ? entry->owned.get() != current : !Matches(entry->owned.get(), name, caller)) continue;
        if (entry->borrowed) return nullptr;
        for (const char* other : Entries(environment, caller))
            if (other != entry->owned.get() && Contains(*entry, other)) return nullptr;
        return &*entry;
    }
    return nullptr;
}

void Replace(std::vector<char*>& entries, std::string_view name, char* replacement, const char* caller) {
    auto found = std::find_if(entries.begin(), entries.end(), [name, caller](const char* entry) { return Matches(entry, name, caller); });
    if (found == entries.end()) {
        entries.push_back(replacement);
        return;
    }
    *found = replacement;
    entries.erase(std::remove_if(std::next(found), entries.end(), [name, caller](const char* entry) { return Matches(entry, name, caller); }), entries.end());
}

bool ValidEnvironmentName(const char* name) {
    return name && *name && !std::strchr(name, '=');
}

constexpr std::size_t EnvironmentNameLimit = 0x10000;
constexpr std::size_t EnvironmentTextLimit = 0x100000;

int ReadableGuestText(const char* text, std::size_t limit) {
    if (text == nullptr) return 0;
    char chunk[ReadChunk];
    for (std::size_t offset = 0; offset < limit;) {
        const std::size_t count = ChunkSize(text + offset, limit - offset);
        if (!GuestCopyIn_nid_no_patch(chunk, text + offset, count)) return 14;
        if (std::memchr(chunk, 0, count)) return 0;
        offset += count;
    }
    return 63;
}
int EnvironmentError(int error) { errno = error; return -1; }
}

extern "C" {
void BindGuestEnvironment_nid_no_patch(char*** storage) {
    auto& environment = Environment();
    std::lock_guard lock(environment.mutex);
    if (storage == environment.storage) return;
    if (storage == nullptr) {
        environment.fallback = *environment.storage;
        environment.storage = &environment.fallback;
    } else {
        *storage = *environment.storage;
        environment.storage = storage;
    }
}

bool CopyGuestEnvironment_nid_no_patch(const char* name, std::string& value) {
    if (!ValidEnvironmentName(name)) return false;
    auto& environment = Environment();
    std::lock_guard lock(environment.mutex);
    if (const char* found = Find(environment, name, __func__)) {
        value = ReadText(found + std::strlen(name) + 1, __func__);
        return true;
    }
    return false;
}

char* APS5_VABI getenv_nid_postfix(const char* name) {
    if (const int error = ReadableGuestText(name, EnvironmentNameLimit)) { errno = error; return nullptr; }
    if (!ValidEnvironmentName(name)) { errno = 22; return nullptr; }
    auto& environment = Environment();
    std::lock_guard lock(environment.mutex);
    char* const found = Find(environment, name, __func__);
    return found ? found + std::strlen(name) + 1 : nullptr;
}

int APS5_VABI setenv_nid_postfix(const char* name, const char* value, int overwrite) {
    if (const int error = ReadableGuestText(name, EnvironmentNameLimit)) return EnvironmentError(error);
    if (const int error = ReadableGuestText(value, EnvironmentTextLimit)) return EnvironmentError(error);
    if (!ValidEnvironmentName(name) || !value) return EnvironmentError(22);
    try {
        auto& environment = Environment();
        std::lock_guard lock(environment.mutex);
        const std::string_view key(name);
        char* const current = Find(environment, key, __func__);
        if (current && !overwrite) return 0;
        const std::size_t valueLength = std::strlen(value);
        if (key.size() > std::numeric_limits<std::size_t>::max() - 2 || valueLength > std::numeric_limits<std::size_t>::max() - key.size() - 2)
            return EnvironmentError(12);
        const std::size_t bytes = key.size() + valueLength + 2;
        auto* reused = Reusable(environment, key, current, __func__);
        if (reused && reused->capacity < bytes) reused = nullptr;
        EnvironmentEntry created;
        if (!reused) {
            created.owned = std::make_unique<char[]>(bytes);
            created.capacity = bytes;
            std::memcpy(created.owned.get(), name, key.size());
            created.owned[key.size()] = '=';
            std::memcpy(created.owned.get() + key.size() + 1, value, valueLength + 1);
        }
        char* const replacement = reused ? reused->owned.get() : created.owned.get();
        auto entries = Entries(environment, __func__);
        Replace(entries, key, replacement, __func__);
        auto table = Table(entries);
        if (reused) std::memmove(replacement + key.size() + 1, value, valueLength + 1);
        else environment.owned.push_back(std::move(created));
        Publish(environment, std::move(table));
        return 0;
    } catch (const std::bad_alloc&) { return EnvironmentError(12); }
}

int APS5_VABI unsetenv_nid_postfix(const char* name) {
    if (const int error = ReadableGuestText(name, EnvironmentNameLimit)) return EnvironmentError(error);
    if (!ValidEnvironmentName(name)) return EnvironmentError(22);
    try {
        auto& environment = Environment();
        std::lock_guard lock(environment.mutex);
        const std::string_view key(name);
        if (Find(environment, key, __func__) == nullptr) return 0;
        auto entries = Entries(environment, __func__);
        std::erase_if(entries, [key, caller = __func__](const char* entry) { return Matches(entry, key, caller); });
        Publish(environment, Table(entries));
        return 0;
    } catch (const std::bad_alloc&) { return EnvironmentError(12); }
}

int APS5_VABI putenv_nid_postfix(char* text) {
    if (const int error = ReadableGuestText(text, EnvironmentTextLimit)) return EnvironmentError(error);
    const char* separator = text ? std::strchr(text, '=') : nullptr;
    if (!separator || separator == text) return EnvironmentError(22);
    try {
        auto& environment = Environment();
        std::lock_guard lock(environment.mutex);
        const std::string_view key(text, separator - text);
        auto entries = Entries(environment, __func__);
        Replace(entries, key, text, __func__);
        auto table = Table(entries);
        for (auto& entry : environment.owned)
            if (Contains(entry, text)) entry.borrowed = true;
        Publish(environment, std::move(table));
        return 0;
    } catch (const std::bad_alloc&) { return EnvironmentError(12); }
}
}

extern "C" void LockGuestEnvironmentForFork_nid_no_patch() {
    Environment().mutex.lock();
}

extern "C" void UnlockGuestEnvironmentAfterForkParent_nid_no_patch() {
    Environment().mutex.unlock();
}

extern "C" void ResetGuestEnvironmentAfterForkChild_nid_no_patch() {
    auto& environment = Environment();
    new (&environment.mutex) std::mutex();
}
