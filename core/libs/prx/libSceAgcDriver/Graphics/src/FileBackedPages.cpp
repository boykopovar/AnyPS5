#include "prx/libSceAgcDriver/Graphics/include/FileBackedPages.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <string_view>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#else
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace AgcDriver::Graphics {

namespace {

std::atomic<std::uint64_t> releases{0};
std::atomic<std::uint64_t> releasedBytes{0};
std::atomic<std::uint64_t> refused{0};

#ifndef _WIN32
bool onlyFileMappings(std::uintptr_t begin, std::uintptr_t end) noexcept {
    std::FILE* maps = std::fopen("/proc/self/maps", "re");
    if (maps == nullptr) return false;
    constexpr std::string_view Deleted = " (deleted)";
    std::array<char, 8192> line{};
    auto covered = begin;
    bool continuation = false;
    while (covered < end && std::fgets(line.data(), static_cast<int>(line.size()), maps) != nullptr) {
        const auto length = std::strlen(line.data());
        const bool whole = length != 0 && line[length - 1] == '\n';
        const bool fragment = continuation;
        continuation = !whole;
        if (fragment) continue;
        unsigned long long first = 0, last = 0, offset = 0, inode = 0;
        char permissions[8]{};
        char device[32]{};
        int nameAt = 0;
        if (std::sscanf(line.data(), "%llx-%llx %7s %llx %31s %llu %n", &first, &last, permissions, &offset, device, &inode, &nameAt) < 6) break;
        if (last <= covered) continue;
        if (first > covered || !whole) break;
        const auto nameBegin = static_cast<std::size_t>(nameAt);
        if (inode == 0 || nameBegin + 1 >= length) break;
        const std::string_view name(line.data() + nameBegin, length - 1 - nameBegin);
        if (!name.starts_with('/') || name.ends_with(Deleted)) break;
        covered = static_cast<std::uintptr_t>(last);
    }
    std::fclose(maps);
    return covered >= end;
}

bool onlyFilePages(std::uintptr_t begin, std::uintptr_t end, std::uintptr_t page) noexcept {
    static const int pagemap = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC);
    if (pagemap < 0) return false;
    constexpr std::uint64_t Present = std::uint64_t{1} << 63u;
    constexpr std::uint64_t Swapped = std::uint64_t{1} << 62u;
    constexpr std::uint64_t FileOrShared = std::uint64_t{1} << 61u;
    std::array<std::uint64_t, 512> entries{};
    for (auto at = begin; at < end;) {
        const auto count = std::min<std::uintptr_t>((end - at) / page, entries.size());
        const auto bytes = static_cast<ssize_t>(count * sizeof(std::uint64_t));
        if (pread(pagemap, entries.data(), static_cast<std::size_t>(bytes), static_cast<off_t>(at / page * sizeof(std::uint64_t))) != bytes) return false;
        for (std::uintptr_t index = 0; index < count; ++index) {
            const auto entry = entries[index];
            if ((entry & Swapped) != 0) return false;
            if ((entry & Present) != 0 && (entry & FileOrShared) == 0) return false;
        }
        at += count * page;
    }
    return true;
}
#endif

}

std::uint64_t ReleaseFileBackedPages(std::span<const std::byte> bytes) noexcept {
    if (bytes.empty()) return 0;
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION info{};
    std::array<wchar_t, 1024> backing{};
    if (VirtualQuery(bytes.data(), &info, sizeof(info)) == 0 || info.State != MEM_COMMIT || info.Type != MEM_MAPPED || K32GetMappedFileNameW(GetCurrentProcess(), const_cast<std::byte*>(bytes.data()), backing.data(), static_cast<DWORD>(backing.size())) == 0) {
        refused.fetch_add(1, std::memory_order_relaxed);
        return 0;
    }
    const auto first = reinterpret_cast<std::uintptr_t>(bytes.data());
    const auto regionEnd = reinterpret_cast<std::uintptr_t>(info.BaseAddress) + info.RegionSize;
    const auto length = static_cast<std::size_t>(std::min<std::uintptr_t>(first + bytes.size(), regionEnd) - first);
    VirtualUnlock(const_cast<std::byte*>(bytes.data()), length);
#else
    const auto rawPage = sysconf(_SC_PAGESIZE);
    if (rawPage <= 0) {
        refused.fetch_add(1, std::memory_order_relaxed);
        return 0;
    }
    const auto page = static_cast<std::uintptr_t>(rawPage);
    const auto first = reinterpret_cast<std::uintptr_t>(bytes.data());
    const auto begin = first / page * page;
    const auto end = ((first + bytes.size() - 1) / page + 1) * page;
    if (!onlyFileMappings(begin, end) || !onlyFilePages(begin, end, page) || madvise(reinterpret_cast<void*>(begin), end - begin, MADV_DONTNEED) != 0) {
        refused.fetch_add(1, std::memory_order_relaxed);
        return 0;
    }
    const auto length = static_cast<std::size_t>(bytes.size());
#endif
    releases.fetch_add(1, std::memory_order_relaxed);
    releasedBytes.fetch_add(length, std::memory_order_relaxed);
    return length;
}

FileBackedReleaseTotals FileBackedReleases() noexcept {
    return {releases.load(std::memory_order_relaxed), releasedBytes.load(std::memory_order_relaxed), refused.load(std::memory_order_relaxed)};
}

}
