#include "ShaderCacheBudget.hpp"
#include "prx/libc/include/RemoveTree.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <system_error>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace ShaderRecompiler::ShaderCacheBudget {

namespace {

std::uint64_t wholeNumber(const char* name, std::uint64_t fallback) {
    const char* text = std::getenv(name);
    if (text == nullptr || *text == '\0') return fallback;
    errno = 0;
    char* end = nullptr;
    const auto value = std::strtoull(text, &end, 10);
    if (end == text || *end != '\0' || *text == '-' || errno == ERANGE)
        throw std::runtime_error(std::string("ShaderDiskCache: ") + name + " must be a whole number, not '" + text + "'");
    return value;
}

using NativeView = std::basic_string_view<std::filesystem::path::value_type>;

bool hexDigits(NativeView text) {
    return std::ranges::all_of(text, [](auto c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

bool endsWith(NativeView text, std::string_view suffix) {
    return text.size() >= suffix.size() && std::equal(suffix.begin(), suffix.end(), text.end() - static_cast<std::ptrdiff_t>(suffix.size()));
}

constexpr std::string_view RetiredSuffix = ".deleting";

std::uint64_t parseHex(NativeView text) {
    std::uint64_t value = 0;
    for (const auto c : text) value = (value << 4u) | static_cast<std::uint64_t>(c <= '9' ? c - '0' : c - 'a' + 10);
    return value;
}

Clock::time_point fromFileTime(std::uint64_t ticks) {
    const std::chrono::duration<std::int64_t, std::ratio<1, 10000000>> sinceEpoch(static_cast<std::int64_t>(ticks) - 116444736000000000LL);
    return Clock::time_point(std::chrono::duration_cast<Clock::duration>(sinceEpoch));
}

}

Settings ReadSettings() {
    Settings settings;
    const auto mebibytes = wholeNumber("ANYPS5_SHADER_CACHE_MAX_MIB", DefaultMaxMiB);
    if (mebibytes > (std::numeric_limits<std::uint64_t>::max() >> 20u))
        throw std::runtime_error("ShaderDiskCache: ANYPS5_SHADER_CACHE_MAX_MIB is larger than a 64-bit byte count");
    settings.maxBytes = mebibytes << 20u;
    const auto keep = wholeNumber("ANYPS5_SHADER_CACHE_KEEP_VERSIONS", DefaultKeepVersions);
    settings.keepVersions = static_cast<std::size_t>(std::min<std::uint64_t>(keep, std::numeric_limits<std::size_t>::max()));
    return settings;
}

std::uint64_t TrimTarget(std::uint64_t maxBytes) {
    return maxBytes - maxBytes / 10u;
}

bool IsVersionName(const std::filesystem::path& name) {
    const NativeView text = name.native();
    return text.size() == 16 && hexDigits(text);
}

bool IsRetiredName(const std::filesystem::path& name) {
    const NativeView text = name.native();
    return text.size() == 16 + RetiredSuffix.size() && endsWith(text, RetiredSuffix) && hexDigits(text.substr(0, 16));
}

std::filesystem::path RetiredName(const std::filesystem::path& version) {
    auto retired = version;
    retired += std::string(RetiredSuffix);
    return retired;
}

std::vector<std::filesystem::path> StaleVersions(std::vector<Version> siblings, std::size_t keepVersions, Clock::time_point now) {
    std::ranges::stable_sort(siblings, [](const Version& left, const Version& right) {
        if (left.used.has_value() != right.used.has_value()) return !left.used.has_value();
        return left.used.has_value() && *left.used > *right.used;
    });
    std::vector<std::filesystem::path> stale;
    std::size_t kept = 0;
    for (const auto& sibling : siblings) {
        if (!sibling.used.has_value()) continue;
        const auto age = now - *sibling.used;
        if (age < InUseWindow) {
            ++kept;
            continue;
        }
        if (kept < keepVersions && age <= UnusedVersionAge) {
            ++kept;
            continue;
        }
        stale.push_back(sibling.path);
    }
    return stale;
}

std::string EntryFileName(EntryId id) {
    char text[37];
    std::snprintf(text, sizeof(text), "%016llx%016llx.bin", static_cast<unsigned long long>(id.high), static_cast<unsigned long long>(id.low));
    return text;
}

std::optional<EntryId> ParseEntryName(const std::filesystem::path& name) {
    const NativeView text = name.native();
    if (text.size() != 36 || !endsWith(text, ".bin") || !hexDigits(text.substr(0, 32))) return std::nullopt;
    return EntryId{parseHex(text.substr(0, 16)), parseHex(text.substr(16, 16))};
}

void ScanEntries(const std::filesystem::path& directory, const std::atomic<bool>& stop, const std::function<void(EntryId, std::uint64_t, Clock::time_point)>& visit) {
#ifdef _WIN32
    WIN32_FIND_DATAW data{};
    const auto handle = FindFirstFileExW((directory / L"*.bin").c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (handle == INVALID_HANDLE_VALUE) return;
    struct Search { HANDLE handle; ~Search() { FindClose(handle); } } search{handle};
    do {
        if (stop.load(std::memory_order_relaxed)) return;
        if ((data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) continue;
        const auto id = ParseEntryName(std::filesystem::path(data.cFileName));
        if (!id) continue;
        const auto bytes = (static_cast<std::uint64_t>(data.nFileSizeHigh) << 32u) | data.nFileSizeLow;
        const auto ticks = (static_cast<std::uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32u) | data.ftLastWriteTime.dwLowDateTime;
        visit(*id, bytes, fromFileTime(ticks));
    } while (FindNextFileW(handle, &data));
#else
    std::error_code error;
    for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error)) {
        if (stop.load(std::memory_order_relaxed)) return;
        const auto id = ParseEntryName(it->path().filename());
        if (!id) continue;
        std::error_code entryError;
        if (!it->is_regular_file(entryError) || entryError) continue;
        const auto bytes = it->file_size(entryError);
        if (entryError) continue;
        const auto written = it->last_write_time(entryError);
        if (entryError) continue;
        visit(*id, bytes, std::chrono::time_point_cast<Clock::duration>(std::chrono::file_clock::to_sys(written)));
    }
#endif
}

bool RemoveRetired(const std::filesystem::path& retired, const std::atomic<bool>& stop) {
    std::error_code error;
    const auto cancelled = std::make_error_code(std::errc::operation_canceled);
    File::ForEachDirectoryEntry(retired, error, [&](const std::filesystem::path& child) {
        if (stop.load(std::memory_order_relaxed)) {
            error = cancelled;
            return;
        }
        std::error_code childError;
        RemoveTree(child, childError);
    });
    if (error) return false;
    RemoveTree(retired, error);
    return !error;
}

void Index::Note(EntryId id, std::uint64_t entryBytes, Clock::time_point used) {
    std::lock_guard lock(mutex);
    auto& slot = slots[id];
    bytes = bytes - slot.bytes + entryBytes;
    slot = {entryBytes, used};
}

void Index::Discover(EntryId id, std::uint64_t entryBytes, Clock::time_point used) {
    std::lock_guard lock(mutex);
    const auto [slot, inserted] = slots.try_emplace(id, Slot{entryBytes, used});
    if (inserted) bytes += entryBytes;
}

Index::Touched Index::Touch(EntryId id, Clock::time_point since, Clock::time_point now) {
    std::lock_guard lock(mutex);
    const auto slot = slots.find(id);
    if (slot == slots.end()) return Touched::Unknown;
    if (slot->second.used >= since) return Touched::Recent;
    slot->second.used = now;
    return Touched::Refreshed;
}

std::vector<Index::Victim> Index::TakeOldest(std::uint64_t targetBytes) {
    std::lock_guard lock(mutex);
    std::vector<Victim> victims;
    if (bytes <= targetBytes) return victims;
    std::vector<std::pair<Clock::time_point, EntryId>> order;
    order.reserve(slots.size());
    for (const auto& [id, slot] : slots) order.emplace_back(slot.used, id);
    std::ranges::sort(order, [](const auto& left, const auto& right) {
        if (left.first != right.first) return left.first < right.first;
        return left.second.high != right.second.high ? left.second.high < right.second.high : left.second.low < right.second.low;
    });
    for (const auto& [used, id] : order) {
        if (bytes <= targetBytes) break;
        const auto slot = slots.find(id);
        victims.push_back({id, slot->second.bytes});
        bytes -= slot->second.bytes;
        slots.erase(slot);
    }
    return victims;
}

std::uint64_t Index::Bytes() const {
    std::lock_guard lock(mutex);
    return bytes;
}

std::size_t Index::Count() const {
    std::lock_guard lock(mutex);
    return slots.size();
}

}
