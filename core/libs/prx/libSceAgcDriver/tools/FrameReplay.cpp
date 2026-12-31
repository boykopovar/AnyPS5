#include "prx/libSceAgcDriver/State/include/Configuration.hpp"
#include "prx/libSceAgcDriver/Execution/include/DisplayBuffer.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/FrameCapture.hpp"
#include "prx/libSceAgcDriver/Execution/include/FrameDumpIo.hpp"
#include "prx/libSceAgcDriver/Execution/include/NanSpeculationCounters.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Execution/include/VideoOutput.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "PassRecorder.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "prx/libc/include/RunReport.hpp"
#include "SceTypes.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <limits>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif
#ifdef __linux__
#include "prx/libc/include/specifics/linux/HostMapping.hpp"
#include <sys/mman.h>
#include <unistd.h>
#elif defined(__APPLE__)
#include "prx/libc/include/specifics/macos/HostMapping.hpp"
#include <unistd.h>
#endif

namespace {

using AgcDriver::FrameCall;
using AgcDriver::FrameCallKind;
using AgcDriver::FrameCaptureReader;
using AgcDriver::FrameMemoryChunk;
using AgcDriver::FrameMemoryKind;
using AgcDriver::FrameRangeAccess;
using AgcDriver::FrameRangeKind;
using Clock = std::chrono::steady_clock;

struct Dump {
    std::uint64_t address = 0;
    std::uint64_t bytes = 0;
    std::filesystem::path path;
};

enum class ResetFault { None, KeepOwners, WrongByte, OmitOwners, Remap };

struct Options {
    std::filesystem::path directory;
    std::vector<Dump> dumps;
    std::filesystem::path frames;
    bool pace = true;
    bool strict = false;
    bool verifyReset = false;
    ResetFault resetFault = ResetFault::None;
    std::chrono::milliseconds paceTimeout{10000};
    std::chrono::milliseconds releaseAfter{3};
    std::chrono::milliseconds drainTimeout{10000};
    std::chrono::milliseconds busyTimeout{600000};
    bool release = true;
    bool synthesize = true;
    std::size_t repeat = 1;
    bool shaders = false;
    std::filesystem::path shaderCode;
    std::size_t submits = 0;
    bool traceSerials = false;
    bool coldPipelines = false;
    bool gpuTime = false;
    std::filesystem::path gpuPasses;
    std::filesystem::path passBytes;
    std::filesystem::path against;
};

class Frames {
public:
    void SetSize(std::uint32_t displayWidth, std::uint32_t displayHeight) {
        width = displayWidth;
        height = displayHeight;
    }

    void MarkReady() {
        AgcDriverTracePresent_nid_postfix(width, height);
        std::lock_guard lock(mutex);
        ready.push_back(Clock::now());
    }

    void Failed(std::exception_ptr error) {
        std::lock_guard lock(mutex);
        if (!failure) failure = error;
    }

    std::vector<Clock::time_point> Times() const {
        std::lock_guard lock(mutex);
        return ready;
    }

    std::exception_ptr Failure() const {
        std::lock_guard lock(mutex);
        return failure;
    }

private:
    mutable std::mutex mutex;
    std::vector<Clock::time_point> ready;
    std::exception_ptr failure;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

class ReplayFlip final : public AgcDriver::IFlipRequest {
public:
    explicit ReplayFlip(Frames& frames) : frames(frames) {}
    void GpuReady(const std::shared_ptr<AgcDriver::FrameTiming>&) override { frames.MarkReady(); }
    void Fail(std::exception_ptr error) noexcept override { frames.Failed(error); }

private:
    Frames& frames;
};

class ReplayRenderingWait final : public AgcDriver::IRenderingWait {
public:
    void Wait() override {}
};

class ReplayOutput final : public AgcDriver::IVideoOutput {
public:
    explicit ReplayOutput(Frames& frames) : frames(frames) {}
    std::shared_ptr<AgcDriver::IFlipRequest> Reserve(const AgcDriver::FlipInfo&) override { return std::make_shared<ReplayFlip>(frames); }
    std::shared_ptr<AgcDriver::IRenderingWait> CaptureRenderingWait(std::uint32_t) override { return std::make_shared<ReplayRenderingWait>(); }
    void Fail(std::exception_ptr error) noexcept override { frames.Failed(error); }

private:
    Frames& frames;
};

std::uint64_t headerNumber(const std::string& header, std::string_view key) {
    const auto quoted = "\"" + std::string(key) + "\":";
    const auto at = header.find(quoted);
    if (at == std::string::npos) throw std::runtime_error("frame replay: the capture header has no " + std::string(key));
    return std::strtoull(header.c_str() + at + quoted.size(), nullptr, 10);
}

void requireMemoryInRanges(const FrameCaptureReader& reader) {
    std::map<std::uint64_t, std::uint64_t> mapped;
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind != FrameMemoryKind::Range) continue;
        auto& end = mapped[chunk.address];
        end = std::max(end, chunk.address + chunk.bytes);
    }
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind != FrameMemoryKind::Snapshot && chunk.kind != FrameMemoryKind::Delta) continue;
        const auto end = chunk.address + chunk.bytes;
        auto cursor = chunk.address;
        auto range = mapped.upper_bound(cursor);
        if (range != mapped.begin()) --range;
        for (; range != mapped.end() && range->first <= cursor && cursor < end; ++range) cursor = std::max(cursor, range->second);
        if (cursor >= end) continue;
        char where[96];
        std::snprintf(where, sizeof(where), " at 0x%llx (%llu bytes) reaches 0x%llx", static_cast<unsigned long long>(chunk.address), static_cast<unsigned long long>(chunk.bytes), static_cast<unsigned long long>(cursor));
        throw std::runtime_error(std::string("frame replay: the memory ") + (chunk.kind == FrameMemoryKind::Delta ? "delta of group " + std::to_string(chunk.group) : std::string("snapshot")) + where + ", which no range of the capture maps");
    }
}

bool recordedGpuWrites(const std::string& header) {
    if (header.empty()) throw std::runtime_error("frame replay: missing capture header; GPU write policy is unknown");
    std::optional<bool> recorded;
    std::size_t depth = 0;
    for (std::size_t at = 0; at < header.size(); ++at) {
        const auto token = header[at];
        if (token == '{' || token == '[') ++depth;
        else if (token == '}' || token == ']') {
            if (depth == 0) throw std::runtime_error("frame replay: invalid capture header nesting");
            --depth;
        } else if (token == '"') {
            std::string key;
            bool closed = false;
            while (++at < header.size()) {
                auto character = header[at];
                if (character == '"') {
                    closed = true;
                    break;
                }
                if (character == '\\') {
                    if (++at == header.size()) break;
                    character = header[at];
                    if (character == 'u') {
                        if (header.size() - at <= 4) break;
                        unsigned value = 0;
                        const auto parsed = std::from_chars(header.data() + at + 1, header.data() + at + 5, value, 16);
                        if (parsed.ec != std::errc{} || parsed.ptr != header.data() + at + 5) throw std::runtime_error("frame replay: invalid capture header escape");
                        character = value < 128 ? static_cast<char>(value) : '?';
                        at += 4;
                    } else {
                        const auto escape = std::string_view("\"\\/bfnrt").find(character);
                        if (escape == std::string_view::npos) throw std::runtime_error("frame replay: invalid capture header escape");
                        character = std::string_view("\"\\/\b\f\n\r\t")[escape];
                    }
                }
                key += character;
            }
            if (!closed) throw std::runtime_error("frame replay: unterminated capture header string");
            if (depth != 1 || key != "gpu_write_access") continue;
            auto value = header.find_first_not_of(" \t\r\n", at + 1);
            if (value == std::string::npos || header[value] != ':') continue;
            value = header.find_first_not_of(" \t\r\n", value + 1);
            if (value == std::string::npos || (header[value] != '0' && header[value] != '1')) throw std::runtime_error("frame replay: invalid gpu_write_access");
            const auto end = header.find_first_not_of(" \t\r\n", value + 1);
            if (end == std::string::npos || (header[end] != ',' && header[end] != '}') || recorded.has_value()) throw std::runtime_error("frame replay: invalid or duplicate gpu_write_access");
            recorded = header[value] == '1';
        }
    }
    if (depth != 0) throw std::runtime_error("frame replay: invalid capture header nesting");
    return recorded.value_or(false);
}

void validateRangeOverlaps(const FrameCaptureReader& reader) {
    std::vector<const FrameMemoryChunk*> ranges;
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind == FrameMemoryKind::Range) ranges.push_back(&chunk);
    }
    std::sort(ranges.begin(), ranges.end(), [](const auto* left, const auto* right) { return left->address < right->address; });
    for (std::size_t index = 1; index < ranges.size(); ++index) {
        if (ranges[index]->address - ranges[index - 1]->address < ranges[index - 1]->bytes) throw std::runtime_error("frame replay: overlapping captured ranges");
    }
}

void restore(const FrameCaptureReader& reader, const FrameMemoryChunk& chunk) {
    reader.Read(chunk, std::span(reinterpret_cast<std::byte*>(static_cast<std::uintptr_t>(chunk.address)), static_cast<std::size_t>(chunk.bytes)));
}

bool committedWritable(std::uint64_t address, std::uint64_t bytes) {
#ifdef _WIN32
    for (auto at = address; at < address + bytes;) {
        MEMORY_BASIC_INFORMATION info{};
        if (VirtualQuery(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(at)), &info, sizeof(info)) == 0 || info.State != MEM_COMMIT) return false;
        const auto access = info.Protect & 0xffu;
        if ((info.Protect & PAGE_GUARD) != 0 || (access != PAGE_READWRITE && access != PAGE_EXECUTE_READWRITE)) return false;
        at = reinterpret_cast<std::uintptr_t>(info.BaseAddress) + info.RegionSize;
    }
    return true;
#elif defined(__linux__) || defined(__APPLE__)
    auto cursor = address;
    HostMapping::Walk(address, address + bytes, "frame replay", [&](const HostMapping::Mapping& mapping) {
        if (mapping.start > cursor || !mapping.readable || !mapping.writable) return;
        cursor = std::max(cursor, mapping.end);
    });
    return cursor >= address + bytes;
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
    return false;
#endif
}

std::vector<GuestAllocations::Range> registeredOwners(std::uint64_t address, std::uint64_t bytes) {
    std::vector<GuestAllocations::Range> owners;
    for (auto at = address; at < address + bytes;) {
        const auto owner = GuestAllocations::GuestAllocationsLookup_nid_postfix(static_cast<std::uintptr_t>(at), false);
        if (owner == nullptr || at < owner->address || at - owner->address >= owner->bytes) return {};
        owners.push_back(*owner);
        at = owner->address + owner->bytes;
    }
    return owners;
}

void grantGpuAccess(GuestAllocations::Mutation& mutation, const FrameMemoryChunk& chunk, std::span<const GuestAllocations::Range> owners, bool gpuWritable) {
    for (const auto& owner : owners) {
        const auto begin = std::max(chunk.address, owner.address);
        const auto end = std::min<std::uint64_t>(chunk.address + chunk.bytes, owner.address + owner.bytes);
        const bool readable = owner.readable || (chunk.access & FrameRangeAccess::Readable) != 0;
        const bool writable = owner.writable || (chunk.access & FrameRangeAccess::Writable) != 0;
        const bool canGpuWrite = owner.gpuWritable || gpuWritable;
        if (owner.gpu && readable == owner.readable && writable == owner.writable && canGpuWrite == owner.gpuWritable) continue;
        mutation.Protect(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(begin)), static_cast<std::size_t>(end - begin), readable, writable, true, canGpuWrite, [] {});
    }
}

void commit(const FrameMemoryChunk& chunk) {
    auto first = chunk.address;
    auto last = chunk.address + chunk.bytes;
#ifdef _WIN32
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    const std::uint64_t windowsPage = system.dwPageSize;
    first &= ~(windowsPage - 1);
    last = (last + windowsPage - 1) & ~(windowsPage - 1);
#endif
    auto* const pointer = reinterpret_cast<void*>(static_cast<std::uintptr_t>(first));
    const auto bytes = static_cast<std::size_t>(last - first);
#if defined(__linux__) || defined(__APPLE__)
    const auto page = static_cast<std::uint64_t>(sysconf(_SC_PAGESIZE));
    const auto begin = chunk.address & ~(page - 1);
    const auto end = (chunk.address + chunk.bytes + page - 1) & ~(page - 1);
    if (begin != chunk.address || end != chunk.address + chunk.bytes) {
        GuestArena::GuestArenaSetProtection_nid_postfix(static_cast<std::uintptr_t>(begin), static_cast<std::size_t>(end - begin), 0x04);
        return;
    }
#endif
    GuestArena::GuestArenaCommit_nid_postfix(pointer, bytes, 0x04, bytes);
}

std::pair<std::uint64_t, std::uint64_t> progress();

struct Skipped {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    std::uint64_t bytes = 0;

    void Add(const FrameMemoryChunk& chunk) {
        ranges.emplace_back(chunk.address, chunk.address + chunk.bytes);
        bytes += chunk.bytes;
    }

    bool Overlaps(std::uint64_t address, std::uint64_t bytes) const {
        return std::any_of(ranges.begin(), ranges.end(), [&](const auto& range) { return address < range.second && range.first < address + bytes; });
    }

    bool Overlaps(const FrameMemoryChunk& chunk) const {
        return Overlaps(chunk.address, chunk.bytes);
    }
};

bool hostOnly(const FrameMemoryChunk& chunk) {
    return chunk.kind == FrameMemoryKind::Range && chunk.rangeKind == FrameRangeKind::Host &&
           !GuestArena::GuestArenaContains_nid_postfix(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(chunk.address)), static_cast<std::size_t>(chunk.bytes));
}

std::vector<const FrameMemoryChunk*> mapHostRanges(const FrameCaptureReader& reader, Skipped& skipped) {
    std::vector<const FrameMemoryChunk*> host;
    for (const auto& chunk : reader.Chunks()) {
        if (hostOnly(chunk)) host.push_back(&chunk);
    }
    std::sort(host.begin(), host.end(), [](const auto* left, const auto* right) { return left->address < right->address; });
    std::vector<const FrameMemoryChunk*> mapped;
#ifdef _WIN32
    constexpr std::uint64_t Granularity = 64u * 1024u;
    std::sort(host.begin(), host.end(), [](const auto* left, const auto* right) { return left->address < right->address; });
    std::vector<std::pair<std::uint64_t, std::uint64_t>> envelopes;
    for (const auto* chunk : host) {
        const auto begin = chunk->address & ~(Granularity - 1);
        const auto end = (chunk->address + chunk->bytes + Granularity - 1) & ~(Granularity - 1);
        if (!envelopes.empty() && begin < envelopes.back().second) envelopes.back().second = std::max(envelopes.back().second, end);
        else envelopes.emplace_back(begin, end);
    }
    std::vector<std::pair<std::uint64_t, std::uint64_t>> refused;
    for (const auto& [begin, end] : envelopes) {
        if (VirtualAlloc(reinterpret_cast<void*>(static_cast<std::uintptr_t>(begin)), static_cast<SIZE_T>(end - begin), MEM_RESERVE, PAGE_NOACCESS) == nullptr) refused.emplace_back(begin, end);
    }
    for (const auto* chunk : host) {
        const bool blocked = std::any_of(refused.begin(), refused.end(), [&](const auto& range) { return chunk->address < range.second && range.first < chunk->address + chunk->bytes; });
        if (!blocked && VirtualAlloc(reinterpret_cast<void*>(static_cast<std::uintptr_t>(chunk->address)), static_cast<SIZE_T>(chunk->bytes), MEM_COMMIT, PAGE_READWRITE) != nullptr) {
            mapped.push_back(chunk);
            continue;
        }
        if ((chunk->access & FrameRangeAccess::Gpu) != 0) throw std::runtime_error("frame replay: cannot map the GPU-visible host range at " + std::to_string(chunk->address));
        skipped.Add(*chunk);
    }
#elif defined(__linux__) || defined(__APPLE__)
    const auto page = static_cast<std::uint64_t>(sysconf(_SC_PAGESIZE));
    std::vector<std::pair<std::uint64_t, std::uint64_t>> envelopes;
    for (const auto* chunk : host) {
        const auto begin = chunk->address & ~(page - 1);
        const auto end = (chunk->address + chunk->bytes + page - 1) & ~(page - 1);
        if (!envelopes.empty() && begin < envelopes.back().second) envelopes.back().second = std::max(envelopes.back().second, end);
        else envelopes.emplace_back(begin, end);
    }
    std::vector<std::pair<std::uint64_t, std::uint64_t>> refused;
    for (const auto& [begin, end] : envelopes) {
#ifdef __APPLE__
        if (HostMapping::PlaceNoReplace(begin, end - begin)) continue;
#else
        auto* const wanted = reinterpret_cast<void*>(static_cast<std::uintptr_t>(begin));
        const auto bytes = static_cast<std::size_t>(end - begin);
        void* const placed = mmap(wanted, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
        if (placed == wanted) continue;
        if (placed != MAP_FAILED) munmap(placed, bytes);
#endif
        refused.emplace_back(begin, end);
    }
    for (const auto* chunk : host) {
        const bool blocked = std::any_of(refused.begin(), refused.end(), [&](const auto& range) { return chunk->address < range.second && range.first < chunk->address + chunk->bytes; });
        if (!blocked) {
            mapped.push_back(chunk);
            continue;
        }
        if ((chunk->access & FrameRangeAccess::Gpu) != 0) throw std::runtime_error("frame replay: cannot map the GPU-visible host range at " + std::to_string(chunk->address));
        skipped.Add(*chunk);
    }
#else
    for (const auto* chunk : host) skipped.Add(*chunk);
#endif
    return mapped;
}

using Runs = std::vector<std::pair<std::uint64_t, std::uint64_t>>;

Runs subtractRuns(const Runs& from, const Runs& taken) {
    Runs left;
    auto next = taken.begin();
    for (auto [begin, end] : from) {
        while (next != taken.end() && next->second <= begin) ++next;
        for (auto cut = next; cut != taken.end() && cut->first < end; ++cut) {
            if (cut->first > begin) left.emplace_back(begin, cut->first);
            begin = std::max(begin, cut->second);
        }
        if (begin < end) left.emplace_back(begin, end);
    }
    return left;
}

std::uint64_t runBytes(const Runs& runs) {
    std::uint64_t bytes = 0;
    for (const auto& [begin, end] : runs) bytes += end - begin;
    return bytes;
}

struct FirstContents {
    std::uint64_t address = 0;
    std::vector<std::byte> bytes;
};

struct UnreadContents {
    std::vector<FirstContents> pieces;
    std::uint64_t unread = 0;
    std::uint64_t recorded = 0;
};

UnreadContents unreadContents(const FrameCaptureReader& reader, const Skipped& skipped) {
    UnreadContents contents;
    Runs missing;
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.UnreadAtStart() && !skipped.Overlaps(chunk)) missing.emplace_back(chunk.address, chunk.address + chunk.bytes);
    }
    std::sort(missing.begin(), missing.end());
    contents.unread = runBytes(missing);
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind != FrameMemoryKind::Delta) continue;
        const auto end = chunk.address + chunk.bytes;
        const auto left = subtractRuns(missing, {{chunk.address, end}});
        if (left == missing) continue;
        const auto bytes = reader.Read(chunk);
        for (const auto& [first, last] : missing) {
            const auto from = std::max(first, chunk.address);
            const auto to = std::min(last, end);
            if (from >= to) continue;
            contents.pieces.push_back({from, {bytes.begin() + static_cast<std::ptrdiff_t>(from - chunk.address), bytes.begin() + static_cast<std::ptrdiff_t>(to - chunk.address)}});
            contents.recorded += to - from;
        }
        missing = left;
    }
    std::ranges::sort(contents.pieces, {}, &FirstContents::address);
    return contents;
}

void restoreSnapshot(const FrameCaptureReader& reader, const Skipped& skipped) {
    std::vector<const FrameMemoryChunk*> snapshot;
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind == FrameMemoryKind::Snapshot && !skipped.Overlaps(chunk)) snapshot.push_back(&chunk);
    }
    const auto workers = std::max<std::size_t>(1, std::thread::hardware_concurrency());
    for (std::size_t first = 0; first < snapshot.size(); first += workers) {
        std::vector<std::future<void>> pending;
        for (auto index = first; index < std::min(snapshot.size(), first + workers); ++index) {
            pending.push_back(std::async(std::launch::async, [&reader, chunk = snapshot[index]] { restore(reader, *chunk); }));
        }
        for (auto& future : pending) future.get();
    }
}

#if defined(__linux__) || defined(__APPLE__)
void requireWatch(const FrameMemoryChunk& chunk) {
    const auto page = static_cast<std::uint64_t>(sysconf(_SC_PAGESIZE));
    const auto first = chunk.address & ~(page - 1);
    const auto last = (chunk.address + chunk.bytes + page - 1) & ~(page - 1);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(first)), static_cast<std::size_t>(last - first));
    if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(static_cast<std::uintptr_t>(first), static_cast<std::size_t>(last - first))) return;
    const char* reason = GuestWriteWatch::GuestWriteWatchUnavailableReason_nid_postfix();
    throw std::runtime_error("frame replay: the guest write watch does not cover the captured range at " + std::to_string(chunk.address) + " of " + std::to_string(chunk.bytes) + " bytes: " + (*reason != '\0' ? reason : "registration did not take effect"));
}
#endif

Skipped restoreMemory(const FrameCaptureReader& reader) {
    if (reader.Version() < 2) throw std::runtime_error("frame replay: calls format 1 does not record whether GPU writes had landed before each memory delta was read; record the capture again");
    if (reader.Version() != AgcDriver::FrameCaptureWriter::CallsVersion) throw std::runtime_error("frame replay: calls format " + std::to_string(reader.Version()) + " does not leave the values queue workers stored out of its memory deltas, which would release waits before the replayed GPU work stores them; record the capture again");
    std::uintptr_t base = 0;
    std::size_t size = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &size);
    if (!reader.Header().empty() && headerNumber(reader.Header(), "arena_base") != base) throw std::runtime_error("frame replay: the guest arena is at a different address than in the capture");
    const bool gpuWritesRecorded = recordedGpuWrites(reader.Header());
    validateRangeOverlaps(reader);
    requireMemoryInRanges(reader);
    progress();
    Skipped skipped;
    const auto host = mapHostRanges(reader, skipped);
    std::vector<std::vector<GuestAllocations::Range>> owners;
    for (const auto& chunk : reader.Chunks()) {
        const bool candidate = chunk.kind == FrameMemoryKind::Range && !hostOnly(chunk) && committedWritable(chunk.address, chunk.bytes);
        owners.push_back(candidate ? registeredOwners(chunk.address, chunk.bytes) : std::vector<GuestAllocations::Range>{});
    }
    std::uint64_t assumedRanges = 0;
    std::uint64_t assumedBytes = 0;
    const auto gpuWritable = [&](const FrameMemoryChunk& chunk) {
        if ((chunk.access & FrameRangeAccess::Gpu) == 0) return false;
        if (gpuWritesRecorded) return (chunk.access & FrameRangeAccess::GpuWritable) != 0;
        if ((chunk.access & FrameRangeAccess::Writable) == 0) {
            ++assumedRanges;
            assumedBytes += chunk.bytes;
        }
        return true;
    };
    {
        GuestAllocations::Mutation mutation;
        for (const auto* chunk : host) {
            if ((chunk->access & FrameRangeAccess::Gpu) == 0) continue;
            mutation.Add(reinterpret_cast<void*>(static_cast<std::uintptr_t>(chunk->address)), static_cast<std::size_t>(chunk->bytes), (chunk->access & FrameRangeAccess::Readable) != 0, (chunk->access & FrameRangeAccess::Writable) != 0, true, gpuWritable(*chunk));
        }
        for (std::size_t index = 0; index < reader.Chunks().size(); ++index) {
            const auto& chunk = reader.Chunks()[index];
            if (chunk.kind != FrameMemoryKind::Range || hostOnly(chunk)) continue;
            const bool gpu = (chunk.access & FrameRangeAccess::Gpu) != 0;
            if (!owners[index].empty()) {
                if (!gpu) {
                    skipped.Add(chunk);
                } else {
                    grantGpuAccess(mutation, chunk, owners[index], gpuWritable(chunk));
                    std::memset(reinterpret_cast<void*>(static_cast<std::uintptr_t>(chunk.address)), 0, static_cast<std::size_t>(chunk.bytes));
#if defined(__linux__) || defined(__APPLE__)
                    if (chunk.rangeKind == FrameRangeKind::Watched) requireWatch(chunk);
#endif
                }
                continue;
            }
            auto* const pointer = reinterpret_cast<void*>(static_cast<std::uintptr_t>(chunk.address));
            const auto bytes = static_cast<std::size_t>(chunk.bytes);
            try {
                GuestArena::GuestArenaMarkUsed_nid_postfix(pointer, bytes);
            } catch (const std::exception&) {
                if (gpu) throw;
                skipped.Add(chunk);
                continue;
            }
            commit(chunk);
#if defined(__linux__) || defined(__APPLE__)
            if (chunk.rangeKind == FrameRangeKind::Watched) requireWatch(chunk);
#endif
            mutation.Add(pointer, bytes, (chunk.access & FrameRangeAccess::Readable) != 0, (chunk.access & FrameRangeAccess::Writable) != 0, gpu, gpuWritable(chunk));
        }
    }
    if (assumedRanges != 0) {
        std::fprintf(stderr, "[frame-replay] the capture does not record which GPU ranges the GPU may write; %llu GPU ranges (%.1f MiB) without CPU write access are restored as GPU-writable\n",
                     static_cast<unsigned long long>(assumedRanges), static_cast<double>(assumedBytes) / (1024.0 * 1024.0));
    }
    restoreSnapshot(reader, skipped);
    const auto unread = unreadContents(reader, skipped);
    for (const auto& piece : unread.pieces) std::memcpy(reinterpret_cast<void*>(static_cast<std::uintptr_t>(piece.address)), piece.bytes.data(), piece.bytes.size());
    if (unread.unread != 0) {
        std::fprintf(stderr, "[frame-replay] the recorder could not read %llu bytes of the captured memory when it started; %llu of them start with the first contents it recorded later, the rest with zeros\n",
                     static_cast<unsigned long long>(unread.unread), static_cast<unsigned long long>(unread.recorded));
    }
    return skipped;
}

constexpr std::uint64_t ResetPage = 4096;
constexpr std::uint64_t ResetWindow = 1024 * ResetPage;

struct Staged {
    const FrameMemoryChunk* piece = nullptr;
    std::vector<std::byte> bytes;
};

struct StartContents {
    std::vector<const FrameMemoryChunk*> snapshot;
    UnreadContents unread;
};

void desiredBytes(const FrameCaptureReader& reader, const StartContents& start, std::uint64_t begin, std::uint64_t end, std::vector<std::byte>& desired, Staged& staged) {
    desired.assign(static_cast<std::size_t>(end - begin), std::byte{0});
    const auto& snapshot = start.snapshot;
    auto chunk = std::partition_point(snapshot.begin(), snapshot.end(), [&](const auto* piece) { return piece->address + piece->bytes <= begin; });
    for (; chunk != snapshot.end() && (*chunk)->address < end; ++chunk) {
        const auto& piece = **chunk;
        if (piece.address >= begin && piece.address + piece.bytes <= end) {
            reader.Read(piece, std::span(desired.data() + (piece.address - begin), static_cast<std::size_t>(piece.bytes)));
            continue;
        }
        const auto first = std::max(piece.address, begin);
        const auto last = std::min(piece.address + piece.bytes, end);
        if (staged.piece != &piece) {
            staged.piece = nullptr;
            staged.bytes.resize(static_cast<std::size_t>(piece.bytes));
            reader.Read(piece, staged.bytes);
            staged.piece = &piece;
        }
        std::memcpy(desired.data() + (first - begin), staged.bytes.data() + (first - piece.address), static_cast<std::size_t>(last - first));
    }
    for (const auto& piece : start.unread.pieces) {
        const auto first = std::max(piece.address, begin);
        const auto last = std::min(piece.address + piece.bytes.size(), end);
        if (first < last) std::memcpy(desired.data() + (first - begin), piece.bytes.data() + (first - piece.address), static_cast<std::size_t>(last - first));
    }
}

void rethrowDriverFailure(const std::exception_ptr& failure) {
    if (failure) std::rethrow_exception(failure);
}

Runs candidateRuns(const FrameMemoryChunk& range, const Runs& changed, const Runs& owned) {
    const auto rangeEnd = range.address + range.bytes;
    Runs spans;
    const auto add = [&](std::uint64_t begin, std::uint64_t end) {
        begin = std::max(begin & ~(ResetPage - 1), range.address);
        end = std::min((end + ResetPage - 1) & ~(ResetPage - 1), rangeEnd);
        if (begin < end) spans.emplace_back(begin, end);
    };
    for (const auto& [begin, end] : changed) add(begin, end);
    for (const auto& [address, bytes] : owned) add(address, address + bytes);
    std::sort(spans.begin(), spans.end());
    Runs merged;
    for (const auto& span : spans) {
        if (!merged.empty() && span.first <= merged.back().second) merged.back().second = std::max(merged.back().second, span.second);
        else merged.push_back(span);
    }
    return merged;
}

struct Differing {
    Runs runs;
    std::uint64_t ownedBytes = 0;
};

Differing restoreDiffering(const FrameCaptureReader& reader, const StartContents& start, const Runs& candidates, const Runs& owned, std::vector<std::byte>& desired, Staged& staged) {
    Differing differing;
    auto& runs = differing.runs;
    for (const auto& [first, last] : candidates) {
        for (auto window = first; window < last; window += ResetWindow) {
            const auto windowEnd = std::min(window + ResetWindow, last);
            desiredBytes(reader, start, window, windowEnd, desired, staged);
            for (auto address = window; address < windowEnd;) {
                const auto end = std::min((address & ~(ResetPage - 1)) + ResetPage, windowEnd);
                auto* const actual = reinterpret_cast<std::byte*>(static_cast<std::uintptr_t>(address));
                const auto* const wanted = desired.data() + (address - window);
                if (std::memcmp(actual, wanted, static_cast<std::size_t>(end - address)) != 0) {
                    std::memcpy(actual, wanted, static_cast<std::size_t>(end - address));
                    if (!runs.empty() && runs.back().second == address) runs.back().second = end;
                    else runs.emplace_back(address, end);
                    if (std::any_of(owned.begin(), owned.end(), [&](const auto& held) { return held.first < end && address < held.first + held.second; })) differing.ownedBytes += end - address;
                }
                address = end;
            }
        }
    }
    return differing;
}

template <class Work>
std::size_t parallelPieces(std::size_t count, Work work) {
    const auto width = std::clamp<std::size_t>(std::thread::hardware_concurrency(), 1, std::max<std::size_t>(1, count));
    std::atomic<std::size_t> claimed{width};
    std::atomic<std::size_t> busy{0};
    std::vector<std::future<void>> workers;
    for (std::size_t worker = 0; worker < width; ++worker) {
        workers.push_back(std::async(std::launch::async, [&, worker] {
            std::vector<std::byte> desired;
            Staged staged;
            std::size_t done = 0;
            for (auto index = worker; index < count; index = claimed++, ++done) work(index, desired, staged);
            if (done != 0) busy.fetch_add(1, std::memory_order_relaxed);
        }));
    }
    for (auto& worker : workers) worker.get();
    return busy.load(std::memory_order_relaxed);
}

constexpr std::uint64_t ResetPiece = 16 * ResetWindow;

struct Piece {
    std::size_t range = 0;
    Runs runs;
};

std::vector<Piece> splitRuns(std::span<const Runs> ranges) {
    std::vector<Piece> pieces;
    for (std::size_t index = 0; index < ranges.size(); ++index) {
        pieces.push_back({index, {}});
        std::uint64_t filled = 0;
        for (auto [begin, end] : ranges[index]) {
            while (begin < end) {
                if (filled >= ResetPiece) {
                    pieces.push_back({index, {}});
                    filled = 0;
                }
                auto stop = (begin + (ResetPiece - filled)) & ~(ResetPage - 1);
                if (stop <= begin) stop = (begin & ~(ResetPage - 1)) + ResetPage;
                stop = std::min(stop, end);
                pieces.back().runs.emplace_back(begin, stop);
                filled += stop - begin;
                begin = stop;
            }
        }
    }
    std::erase_if(pieces, [](const Piece& piece) { return piece.runs.empty(); });
    return pieces;
}

struct ResetResult {
    std::uint64_t rewritten = 0;
    std::uint64_t rewrittenOwned = 0;
    std::uint64_t compared = 0;
    std::uint64_t flushed = 0;
    std::uint64_t rangeBytes = 0;
    std::size_t workers = 0;
    double verifySeconds = 0.0;
    AgcDriver::RetiredOwners retired;
};

struct ResetPlan {
    std::vector<const FrameMemoryChunk*> ranges;
    StartContents start;
    std::uint64_t rangeBytes = 0;
};

ResetPlan planReset(const FrameCaptureReader& reader, const Skipped& skipped) {
    ResetPlan plan;
    for (const auto& chunk : reader.Chunks()) {
        if (skipped.Overlaps(chunk)) continue;
        if (chunk.kind == FrameMemoryKind::Range) {
            plan.ranges.push_back(&chunk);
            plan.rangeBytes += chunk.bytes;
        } else if (chunk.kind == FrameMemoryKind::Snapshot) {
            plan.start.snapshot.push_back(&chunk);
        }
    }
    std::sort(plan.start.snapshot.begin(), plan.start.snapshot.end(), [](const auto* left, const auto* right) { return left->address < right->address; });
    plan.start.unread = unreadContents(reader, skipped);
    return plan;
}

template <class Body>
void exclusive(Body&& body) {
    struct Inside {
        std::remove_reference_t<Body>* body;
        std::exception_ptr failure;
    } inside{&body, nullptr};
    std::exception_ptr failure;
    AgcDriverGuestMemoryTransaction_nid_no_patch([](void* context) {
        auto& state = *static_cast<Inside*>(context);
        try {
            (*state.body)();
        } catch (...) {
            state.failure = std::current_exception();
        }
    }, &inside, &failure);
    rethrowDriverFailure(inside.failure);
    rethrowDriverFailure(failure);
}

std::uint64_t changedSince(std::uint64_t address, std::uint64_t bytes, std::uint64_t since, Runs& changed) {
    std::uint64_t generation = 0;
    std::exception_ptr failure;
    AgcDriverGuestMemoryChangedSince_nid_no_patch(address, static_cast<std::size_t>(bytes), since, changed, &generation, &failure);
    rethrowDriverFailure(failure);
    return generation;
}

Runs gpuRanges(const FrameCaptureReader& reader, const Skipped& skipped) {
    Runs ranges;
    for (const auto* range : planReset(reader, skipped).ranges) {
        if ((range->access & FrameRangeAccess::Gpu) != 0) ranges.emplace_back(range->address, range->address + range->bytes);
    }
    return ranges;
}

std::uint64_t watchBaseline(const FrameCaptureReader& reader, const Skipped& skipped) {
    std::uint64_t generation = 0;
    Runs changed;
    for (const auto* range : planReset(reader, skipped).ranges) generation = changedSince(range->address, range->bytes, std::numeric_limits<std::uint64_t>::max(), changed);
    return generation;
}

void verifyReset(const FrameCaptureReader& reader, const ResetPlan& plan, std::span<const Runs> retired) {
    std::exception_ptr failure;
    const auto survivors = [&](std::uint64_t begin, std::uint64_t bytes, bool gpuOnly) {
        std::size_t owners = 0;
        AgcDriverResidentOwnersOver_nid_no_patch(begin, static_cast<std::size_t>(bytes), gpuOnly, &owners, &failure);
        rethrowDriverFailure(failure);
        return owners;
    };
    for (std::size_t index = 0; index < plan.ranges.size(); ++index) {
        const auto& range = *plan.ranges[index];
        if (const auto owners = survivors(range.address, range.bytes, true); owners != 0) throw std::runtime_error("frame replay: " + std::to_string(owners) + " GPU owners with results only on the GPU over the captured range at " + std::to_string(range.address) + " of " + std::to_string(range.bytes) + " bytes survived the reset");
        for (const auto& [begin, end] : retired[index]) {
            if (const auto owners = survivors(begin, end - begin, false); owners != 0) throw std::runtime_error("frame replay: " + std::to_string(owners) + " GPU owners over the restored memory at " + std::to_string(begin) + " of " + std::to_string(end - begin) + " bytes survived the reset");
        }
    }
    std::atomic<std::uint64_t> wrong{0};
    std::vector<Runs> whole(plan.ranges.size());
    for (std::size_t index = 0; index < plan.ranges.size(); ++index) whole[index] = {{plan.ranges[index]->address, plan.ranges[index]->address + plan.ranges[index]->bytes}};
    const auto pieces = splitRuns(whole);
    parallelPieces(pieces.size(), [&](std::size_t index, std::vector<std::byte>& desired, Staged& staged) {
        for (const auto& [first, last] : pieces[index].runs) {
            for (auto window = first; window < last; window += ResetWindow) {
                const auto end = std::min(window + ResetWindow, last);
                desiredBytes(reader, plan.start, window, end, desired, staged);
                const auto* actual = reinterpret_cast<const std::byte*>(static_cast<std::uintptr_t>(window));
                std::uint64_t offset = 0;
                while (offset < end - window && actual[offset] == desired[offset]) ++offset;
                if (offset == end - window) continue;
                std::uint64_t expected = 0;
                wrong.compare_exchange_strong(expected, window + offset);
                return;
            }
        }
    });
    if (wrong.load() != 0) throw std::runtime_error("frame replay: guest memory at " + std::to_string(wrong.load()) + " differs from the captured contents after the reset");
}

ResetResult resetMemory(const FrameCaptureReader& reader, const Skipped& skipped, std::uint64_t& since, ResetFault fault, bool verify) {
    const auto plan = planReset(reader, skipped);
    ResetResult result;
    result.rangeBytes = plan.rangeBytes;
    exclusive([&] {
        const auto mapping = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
        struct Omission {
            explicit Omission(bool omit) : omit(omit) { if (omit) AgcDriverOmitGpuOwnersForTest_nid_no_patch(true); }
            ~Omission() { if (omit) AgcDriverOmitGpuOwnersForTest_nid_no_patch(false); }
            bool omit;
        } omission(fault == ResetFault::OmitOwners);
        std::exception_ptr failure;
        const auto previous = since;
        std::vector<Runs> owned(plan.ranges.size());
        std::vector<Runs> candidates(plan.ranges.size());
        Runs changed;
        const auto retire = [&](const Runs& runs) {
            if (fault == ResetFault::KeepOwners) return;
            for (const auto& [begin, end] : runs) {
                AgcDriverRetireGpuOwners_nid_no_patch(begin, static_cast<std::size_t>(end - begin), &result.retired, &failure);
                rethrowDriverFailure(failure);
            }
        };
        for (std::size_t index = 0; index < plan.ranges.size(); ++index) {
            const auto& range = *plan.ranges[index];
            AgcDriverGpuOwnedRanges_nid_no_patch(range.address, static_cast<std::size_t>(range.bytes), owned[index], &failure);
            rethrowDriverFailure(failure);
            static_cast<void>(changedSince(range.address, range.bytes, previous, changed));
            candidates[index] = candidateRuns(range, changed, owned[index]);
            retire(candidates[index]);
        }
        for (const auto* range : plan.ranges) {
            AgcDriverFlushGuestMemory_nid_no_patch(range->address, static_cast<std::size_t>(range->bytes), &failure);
            rethrowDriverFailure(failure);
        }
        for (std::size_t index = 0; index < plan.ranges.size(); ++index) {
            const auto& range = *plan.ranges[index];
            since = std::max(since, changedSince(range.address, range.bytes, previous, changed));
            auto widened = candidateRuns(range, changed, owned[index]);
            const auto flushed = subtractRuns(widened, candidates[index]);
            retire(flushed);
            result.flushed += runBytes(flushed);
            candidates[index] = std::move(widened);
            result.compared += runBytes(candidates[index]);
        }
        const auto pieces = splitRuns(candidates);
        std::vector<Differing> runs(pieces.size());
        result.workers = parallelPieces(pieces.size(), [&](std::size_t index, std::vector<std::byte>& desired, Staged& staged) { runs[index] = restoreDiffering(reader, plan.start, pieces[index].runs, owned[pieces[index].range], desired, staged); });
        Runs replaced;
        for (const auto& part : runs) {
            for (const auto& run : part.runs) {
                if (!replaced.empty() && replaced.back().second == run.first) replaced.back().second = run.second;
                else replaced.push_back(run);
            }
            result.rewritten += runBytes(part.runs);
            result.rewrittenOwned += part.ownedBytes;
        }
        std::sort(replaced.begin(), replaced.end());
        if (fault == ResetFault::WrongByte && !plan.ranges.empty()) {
            auto* const first = reinterpret_cast<std::byte*>(static_cast<std::uintptr_t>(plan.ranges.front()->address));
            *first = ~*first;
        }
        if (fault == ResetFault::Remap) std::thread([] { GuestAllocations::Mutation mutation; }).join();
        for (const auto& [begin, end] : replaced) since = std::max(since, changedSince(begin, end - begin, std::numeric_limits<std::uint64_t>::max(), changed));
        if (GuestAllocations::GuestAllocationsGeneration_nid_postfix() != mapping) throw std::runtime_error("frame replay: guest memory was mapped or unmapped during the reset, which the reset excludes");
        if (!verify) return;
        const auto verifyStart = Clock::now();
        verifyReset(reader, plan, candidates);
        result.verifySeconds = std::chrono::duration<double>(Clock::now() - verifyStart).count();
    });
    return result;
}

std::pair<std::uint64_t, std::uint64_t> progress() {
    std::uint64_t accepted = 0;
    std::uint64_t completed = 0;
    AgcDriverSerialProgress_nid_postfix(&accepted, &completed);
    return {accepted, completed};
}

struct Replay {
    const Options& options;
    const FrameCaptureReader& reader;
    Frames& frames = *new Frames;
    std::map<std::uint32_t, std::shared_ptr<ReplayOutput>> outputs;
    std::mutex memoryMutex;
    std::map<std::uint64_t, std::vector<const FrameMemoryChunk*>> groups;
    Skipped skipped;
    AgcDriver::PassRecorder* recorder = nullptr;
    std::atomic<std::uint64_t> paceTimeouts{0};
    std::atomic<std::uint64_t> staleRegistrations{0};
    std::atomic<std::uint64_t> failedRegistrations{0};
    std::atomic<std::uint64_t> submits{0};
    std::atomic<std::uint64_t> deltaBytes{0};
    std::atomic<std::uint64_t> keptWords{0};
    std::vector<std::byte> restoreBuffer;
    std::atomic<std::uint64_t> parkRestores{0};
    std::atomic<std::int64_t> paceWaitedNs{0};
    std::atomic<bool> stalled{false};
    std::atomic<std::uint64_t> stalledAt{0};
    std::atomic<std::uint64_t> earlyReleases{0};
    std::atomic<std::uint64_t> lateReleases{0};
    std::atomic<std::uint64_t> syntheticReleases{0};
    std::atomic<std::uint64_t> keptReservations{0};
    std::atomic<std::size_t> sequenced{0};
    std::uint64_t unfinished = 0;
    std::size_t threads = 0;
    std::size_t pass = 0;
    bool recording = false;
    Clock::time_point startedAt{};
    Clock::time_point endedAt{};

    struct SettledHold {
        bool held;
        ~SettledHold() {
            if (held) AgcDriverReleaseSettled_nid_postfix();
        }
    };

    double paceWaitedSeconds() const {
        return static_cast<double>(paceWaitedNs.load()) / 1e9;
    }

    void report() const {
        const auto [accepted, completed] = progress();
        std::fprintf(stderr, "[frame-replay] %llu submits, %zu frames ready, %.1f s since the first frame, pacing waited %.1f s (%llu timeouts), serials %llu/%llu, blocked on%s\n",
                     static_cast<unsigned long long>(submits.load()), frames.Times().size(), std::chrono::duration<double>(Clock::now() - startedAt).count(), paceWaitedSeconds(),
                     static_cast<unsigned long long>(paceTimeouts.load()), static_cast<unsigned long long>(completed), static_cast<unsigned long long>(accepted), describeBlocked().c_str());
    }

    static std::string describeBlocked() {
        std::array<AgcDriver::AwaitedWait, 64> awaited{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(awaited.data(), awaited.size());
        std::string text;
        for (std::size_t slot = 0; slot < count; ++slot) {
            const auto& wait = awaited[slot];
            if (wait.address == 0) continue;
            char entry[128];
            if (rewindWait(wait)) {
                std::snprintf(entry, sizeof(entry), " 0x%llx (REWIND, control 0x%llx)", static_cast<unsigned long long>(wait.address),
                              static_cast<unsigned long long>(load(wait.address, 4)));
            } else {
                std::snprintf(entry, sizeof(entry), " 0x%llx (function %u, reference 0x%llx, mask 0x%llx, now 0x%llx)", static_cast<unsigned long long>(wait.address), static_cast<unsigned>(wait.function),
                              static_cast<unsigned long long>(wait.reference), static_cast<unsigned long long>(wait.mask), static_cast<unsigned long long>(load(wait.address, wait.bytes == 8 ? 8 : 4)));
            }
            text += entry;
        }
        return text.empty() ? " nothing" : text;
    }

    static constexpr std::chrono::seconds SettleReportInterval{10};

    static std::string describeUnsettled() {
        AgcDriver::UnsettledState state;
        AgcDriverUnsettledState_nid_postfix(&state);
        std::string text;
        char entry[192];
        for (std::size_t index = 0; index < state.runningCount; ++index) {
            const auto& queue = state.running[index];
            if (queue.executing) {
                std::snprintf(entry, sizeof(entry), " queue 0x%x running at dword 0x%llx (%s, opcode 0x%x), %llu pending;", queue.queue, static_cast<unsigned long long>(queue.dword), queue.packet[0] != '\0' ? queue.packet.data() : "packet",
                              queue.opcode, static_cast<unsigned long long>(queue.pending));
            } else {
                std::snprintf(entry, sizeof(entry), " queue 0x%x running before its first packet, %llu pending;", queue.queue, static_cast<unsigned long long>(queue.pending));
            }
            text += entry;
        }
        for (std::size_t index = 0; index < state.buildCount; ++index) {
            const auto& build = state.builds[index];
            if (build.words == 0) {
                std::snprintf(entry, sizeof(entry), " compute pipeline from the pipeline journal building;");
            } else {
                std::snprintf(entry, sizeof(entry), " compute pipeline of %llu SPIR-V words (program 0x%llx, %s) building for %.1f s;", static_cast<unsigned long long>(build.words), static_cast<unsigned long long>(build.program),
                              build.ahead ? "ahead" : "at use", static_cast<double>(build.milliseconds) / 1000.0);
            }
            text += entry;
        }
        if (state.uncommittedQueue0 != 0) {
            std::snprintf(entry, sizeof(entry), " %llu queue 0 submissions uncommitted;", static_cast<unsigned long long>(state.uncommittedQueue0));
            text += entry;
        }
        if (state.drawPipelineBusy) text += " draw pipeline busy;";
        if (state.drawFinisherBusy) text += " draw finisher busy;";
        if (state.queuedLabelsPending) text += " queued labels pending;";
        if (state.completionsPending) text += " completions pending;";
        if (state.orderHolders != 0) {
            std::snprintf(entry, sizeof(entry), " %u order holders;", state.orderHolders);
            text += entry;
        }
        if (state.runningWorkers > state.runningCount) {
            std::snprintf(entry, sizeof(entry), " %u running workers;", state.runningWorkers);
            text += entry;
        }
        return text + " parked on" + describeBlocked();
    }

    bool holdSettled(const FrameCall& call, std::chrono::milliseconds total) {
        const auto began = Clock::now();
        while (true) {
            const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - began);
            const auto slice = std::min<std::chrono::milliseconds>(total - std::min(waited, total), SettleReportInterval);
            if (AgcDriverHoldSettled_nid_postfix(slice.count())) return true;
            const auto elapsed = Clock::now() - began;
            if (elapsed >= total) return false;
            std::fprintf(stderr, "[frame-replay] memory delta at call %llu has waited %.0f s for the driver to settle:%s\n", static_cast<unsigned long long>(call.ordinal),
                         std::chrono::duration<double>(elapsed).count(), describeUnsettled().c_str());
        }
    }

    static bool paced(FrameCallKind kind) {
        return kind == FrameCallKind::Submit || kind == FrameCallKind::Flip || kind == FrameCallKind::ReserveEopFlip || kind == FrameCallKind::Suspend;
    }

    void pace(const FrameCall& call) {
        if (!options.pace || !recording || !paced(call.kind) || call.accepted < call.completed) return;
        if (stalled.load()) {
            if (progress().second == stalledAt.load()) return;
            stalled.store(false);
        }
        const auto inFlight = call.accepted - call.completed;
        const auto began = Clock::now();
        const auto deadline = began + options.paceTimeout;
        const auto limit = began + options.busyTimeout;
        const auto waited = [&] { paceWaitedNs += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - began).count(); };
        auto reportAt = began + SettleReportInterval;
        while (true) {
            const auto [accepted, completed] = progress();
            if (accepted - completed <= inFlight) return waited();
            const auto now = Clock::now();
            if (now >= reportAt) {
                reportAt = now + SettleReportInterval;
                std::fprintf(stderr, "[frame-replay] call %llu (%s) has waited %.0f s for the captured in-flight depth %llu (serials %llu/%llu):%s\n", static_cast<unsigned long long>(call.ordinal),
                             std::string(AgcDriver::FrameCallName(call.kind)).c_str(), std::chrono::duration<double>(now - began).count(), static_cast<unsigned long long>(inFlight),
                             static_cast<unsigned long long>(completed), static_cast<unsigned long long>(accepted), describeUnsettled().c_str());
            }
            if (now >= deadline && (now >= limit || (AgcDriverSettled_nid_postfix() && progress() == std::pair{accepted, completed}))) {
                waited();
                stalled.store(true);
                stalledAt.store(completed);
                std::fprintf(stderr, "[frame-replay] pacing gave up at call %llu (%s): serials %llu/%llu, the capture had %llu in flight\n", static_cast<unsigned long long>(call.ordinal),
                             std::string(AgcDriver::FrameCallName(call.kind)).c_str(), static_cast<unsigned long long>(completed), static_cast<unsigned long long>(accepted), static_cast<unsigned long long>(inFlight));
                ++paceTimeouts;
                if (options.strict) throw std::runtime_error("frame replay: call " + std::to_string(call.ordinal) + " waited longer than the pacing timeout");
                return;
            }
            std::this_thread::sleep_for(std::chrono::microseconds(50));
        }
    }

    void execute(const FrameCall& call) {
        pace(call);
        switch (call.kind) {
        case FrameCallKind::RegisterShader:
            registration([&] { AgcDriverRegisterShader_nid_postfix(shader(call.address)); });
            if (recorder != nullptr) recorder->RegisterProgram(call.address);
            return;
        case FrameCallKind::ResolveShaderAbi:
            registration([&] { AgcDriverResolveShaderAbi_nid_postfix(shader(call.address), call.context, call.primitive); });
            return;
        case FrameCallKind::ResolveGraphicsAbi:
            registration([&] { AgcDriverResolveGraphicsAbi_nid_postfix(shader(call.values.at(0)), shader(call.values.at(1)), static_cast<std::uint32_t>(call.values.at(2))); });
            return;
        case FrameCallKind::ResolveGraphicsStagesAbi: {
            std::vector<const Shader*> stages;
            for (const auto value : call.values) stages.push_back(shader(value));
            registration([&] { AgcDriverResolveGraphicsStagesAbi_nid_postfix(stages, call.context, call.primitive); });
            return;
        }
        case FrameCallKind::RegisterVideoOutput: {
            const auto handle = static_cast<std::uint32_t>(call.values.at(0));
            auto output = std::make_shared<ReplayOutput>(frames);
            AgcDriverRegisterVideoOutput_nid_postfix(handle, output);
            outputs.emplace(handle, std::move(output));
            return;
        }
        case FrameCallKind::UnregisterVideoOutput: {
            const auto handle = static_cast<std::uint32_t>(call.values.at(0));
            AgcDriverUnregisterVideoOutput_nid_postfix(handle, outputs.at(handle));
            outputs.erase(handle);
            return;
        }
        case FrameCallKind::SetTessellationFactorRing:
            sceAgcDriverSetTFRing(reinterpret_cast<const volatile void*>(static_cast<std::uintptr_t>(call.address)), static_cast<std::uint32_t>(call.size));
            return;
        case FrameCallKind::Submit: {
            const Packet packet{reinterpret_cast<std::uint32_t*>(static_cast<std::uintptr_t>(call.address)), static_cast<std::uint32_t>(call.size), static_cast<std::uint8_t>(call.flags), {}};
            traced(call, [&] {
                if (call.queue == 0) sceAgcDriverSubmitDcb(&packet);
                else sceAgcDriverSubmitAcb(call.queue, &packet);
            });
            if (++submits % 25 == 0) report();
            return;
        }
        case FrameCallKind::Flip:
            traced(call, [&] { AgcDriverSubmitFlip_nid_postfix(flipInfo(call)); });
            return;
        case FrameCallKind::ReserveEopFlip: {
            const auto token = static_cast<std::uint32_t>(call.values.at(4));
            std::uint32_t reserved = 0;
            try {
                reserved = AgcDriverReserveEopFlipAt_nid_postfix(flipInfo(call), token);
            } catch (const AgcDriver::EopFlipAlreadyReserved&) {
                if (pass == 0) throw;
                ++keptReservations;
                return;
            }
            if (reserved != token) throw std::runtime_error("frame replay: EOP flip token " + std::to_string(token) + " was not reserved");
            return;
        }
        case FrameCallKind::Suspend:
            traced(call, [] { AgcDriverSuspendPoint_nid_postfix(); });
            return;
        case FrameCallKind::Memory: {
            const std::unique_lock lock(memoryMutex);
            const bool pacing = options.pace && recording;
            bool parkedAsCaptured = true;
            std::vector<StagedWord> staged;
            {
                const auto began = Clock::now();
                const bool settled = !pacing || holdSettled(call, stalled.load() && progress().second == stalledAt.load() ? std::chrono::milliseconds(0) : options.busyTimeout);
                const SettledHold hold{pacing};
                paceWaitedNs += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - began).count();
                if (!settled && options.strict) throw std::runtime_error("frame replay: the replay did not settle before memory delta " + std::to_string(call.ordinal));
                parkedAsCaptured = !pacing || !settled || call.values.size() < 2 || atCapturedPark(call);
                staged = restoreGroup(call.values.at(0), false, heldWaits());
            }
            releaseStaged(staged);
            if (!parkedAsCaptured) restoreAtCapturedPark(call);
            return;
        }
        case FrameCallKind::FrameStart:
        case FrameCallKind::End:
        case FrameCallKind::DisplayBuffer:
            return;
        }
        throw std::runtime_error("frame replay: unknown call kind");
    }

    static bool rewindWait(const AgcDriver::AwaitedWait& wait) {
        return wait.function == 0 && wait.bytes == 0;
    }

    bool atCapturedPark(const FrameCall& call) {
        std::array<AgcDriver::AwaitedWait, 64> awaited{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(awaited.data(), awaited.size());
        constexpr std::size_t fields = 4;
        if (call.values.size() != 2 + fields * call.values[1]) throw std::runtime_error("frame replay: memory delta at call " + std::to_string(call.ordinal) + " lists " + std::to_string(call.values[1]) + " parked waits in " + std::to_string(call.values.size()) + " values");
        std::vector<std::array<std::uint64_t, 4>> parked;
        for (std::size_t slot = 0; slot < count; ++slot) {
            const auto& wait = awaited[slot];
            parked.push_back(wait.bytes != 0 ? std::array<std::uint64_t, 4>{wait.address, wait.reference, wait.mask, wait.function | (std::uint64_t{wait.bytes} << 32u)} : std::array<std::uint64_t, 4>{wait.address, 0, 0, 0});
        }
        std::ranges::sort(parked);
        std::vector<std::uint64_t> flat;
        for (const auto& wait : parked) flat.insert(flat.end(), wait.begin(), wait.end());
        const auto [accepted, completed] = progress();
        return accepted - completed == call.accepted - call.completed && std::ranges::equal(flat, std::span(call.values).subspan(2));
    }

    void restoreAtCapturedPark(const FrameCall& call) {
        const auto began = Clock::now();
        const auto deadline = began + options.busyTimeout;
        while (Clock::now() < deadline) {
            if (atCapturedPark(call) && AgcDriverHoldSettled_nid_postfix(0)) {
                const SettledHold hold{true};
                if (!atCapturedPark(call)) continue;
                restoreGroup(call.values.at(0), true);
                ++parkRestores;
                break;
            }
            if (AgcDriverSettled_nid_postfix() && !atCapturedPark(call)) break;
            std::this_thread::sleep_for(std::chrono::microseconds(50));
        }
        paceWaitedNs += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - began).count();
    }

    void awaitTailsRead() {
        const auto began = Clock::now();
        while (AgcDriverRewindTailsUnread_nid_postfix()) {
            if (Clock::now() - began >= options.busyTimeout) {
                std::fprintf(stderr, "[frame-replay] a released REWIND tail was not read before the next memory delta, blocked on%s\n", describeBlocked().c_str());
                ++paceTimeouts;
                if (options.strict) throw std::runtime_error("frame replay: a released REWIND tail was not read before the next memory delta");
                break;
            }
            std::this_thread::sleep_for(std::chrono::microseconds(50));
        }
        paceWaitedNs += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - began).count();
    }

    struct StagedWord {
        std::uint64_t address;
        std::vector<std::byte> value;
        std::uint8_t recorded = 0xff;
    };

    struct AwaitedWord {
        enum class Publish { Control, Release, Stage };
        std::uint64_t address;
        std::size_t width;
        Publish publish;
        bool written;
        std::array<std::byte, sizeof(std::uint64_t)> value;
        std::uint8_t recorded;
    };

    static std::size_t labelWidth(std::uint64_t address, std::size_t bytes) {
        return bytes == sizeof(std::uint64_t) && address % sizeof(std::uint64_t) == 0 ? sizeof(std::uint64_t) : sizeof(std::uint32_t);
    }

    static std::array<std::byte, sizeof(std::uint64_t)> sampled(std::uint64_t address, std::size_t bytes) {
        std::array<std::byte, sizeof(std::uint64_t)> value{};
        const auto width = labelWidth(address, bytes);
        for (std::size_t at = 0; at < bytes; at += width) {
            const auto current = load(address + at, width);
            std::memcpy(value.data() + at, &current, width);
        }
        return value;
    }

    std::vector<AgcDriver::AwaitedWait> heldWaits() const {
        std::array<AgcDriver::AwaitedWait, 64> awaited{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(awaited.data(), awaited.size());
        std::vector<AgcDriver::AwaitedWait> held;
        for (std::size_t slot = 0; slot < count; ++slot) {
            const auto& wait = awaited[slot];
            if (!rewindWait(wait) && wait.bytes != 0 && !skipped.Overlaps(wait.address, wait.bytes)) held.push_back(wait);
        }
        if (held.size() < 2) held.clear();
        return held;
    }

    template<class Operand>
    static void storeRecorded(const StagedWord& word, std::size_t at) {
        std::array<std::byte, sizeof(Operand)> maskBytes{};
        for (std::size_t byte = 0; byte < maskBytes.size(); ++byte) maskBytes[byte] = ((word.recorded >> (at + byte)) & 1u) != 0 ? std::byte{0xff} : std::byte{0};
        const auto mask = std::bit_cast<Operand>(maskBytes);
        Operand recorded = 0;
        std::memcpy(&recorded, word.value.data() + at, sizeof(recorded));
        std::atomic_ref<Operand> target(*reinterpret_cast<Operand*>(static_cast<std::uintptr_t>(word.address + at)));
        auto current = target.load(std::memory_order_relaxed);
        while (!target.compare_exchange_weak(current, (current & ~mask) | (recorded & mask), std::memory_order_seq_cst, std::memory_order_relaxed)) {}
    }

    template <typename TFunction>
    void written(std::string_view cause, const Runs& runs, TFunction&& write) {
        if (recorder == nullptr) return write();
        recorder->Write(cause, runs, write);
    }

    void releaseStaged(const std::vector<StagedWord>& words) {
        for (const auto& word : words) {
            if (word.address % 4 != 0 || word.value.empty() || word.value.size() % 4 != 0 || word.value.size() > sizeof(std::uint64_t)) {
                throw std::runtime_error("frame replay: a held wait at " + std::to_string(word.address) + " of " + std::to_string(word.value.size()) + " bytes is not one or two aligned dwords");
            }
        }
        for (const auto& word : words) {
            const bool settled = AgcDriverHoldSettled_nid_postfix(options.busyTimeout.count());
            const SettledHold hold{true};
            if (!settled) return;
            AgcDriverPrepareCommandWrite_nid_no_patch(word.address, word.value.size());
            written("release", {{word.address, word.address + word.value.size()}}, [&] {
                const auto width = labelWidth(word.address, word.value.size());
                for (std::size_t at = 0; at < word.value.size(); at += width) {
                    if (width == sizeof(std::uint64_t)) storeRecorded<std::uint64_t>(word, at);
                    else storeRecorded<std::uint32_t>(word, at);
                }
            });
        }
    }

    static bool rewindHeader(std::uint32_t word) {
        return (word & 0xc000ff00u) == 0xc0005900u;
    }

    static void findRewindControls(std::span<const std::byte> bytes, std::size_t first, std::vector<std::size_t>& offsets) {
        constexpr std::size_t Block = 16;
        const auto headers = (bytes.size() - first) / sizeof(std::uint32_t) - 1;
        const auto* const data = bytes.data() + first;
        std::size_t index = 0;
        for (; index + Block <= headers; index += Block) {
            std::array<std::uint32_t, Block> words;
            std::memcpy(words.data(), data + index * sizeof(std::uint32_t), sizeof(words));
            std::uint32_t hits = 0;
            for (const auto word : words) hits += rewindHeader(word);
            if (hits == 0) continue;
            for (std::size_t word = 0; word < Block; ++word) {
                if (rewindHeader(words[word])) offsets.push_back(first + (index + word + 1) * sizeof(std::uint32_t));
            }
        }
        for (; index < headers; ++index) {
            std::uint32_t word = 0;
            std::memcpy(&word, data + index * sizeof(std::uint32_t), sizeof(word));
            if (rewindHeader(word)) offsets.push_back(first + (index + 1) * sizeof(std::uint32_t));
        }
    }

    std::vector<StagedWord> restoreGroup(std::uint64_t group, bool again, const std::vector<AgcDriver::AwaitedWait>& held = {}) {
        std::vector<StagedWord> staged;
        const auto found = groups.find(group);
        if (found == groups.end()) return staged;
        awaitTailsRead();
        Runs runs;
        for (const auto* chunk : found->second) {
            if (!skipped.Overlaps(*chunk)) runs.emplace_back(chunk->address, chunk->address + chunk->bytes);
        }
        written("delta", runs, [&] { staged = writeGroup(found->second, again, held); });
        return staged;
    }

    std::vector<StagedWord> writeGroup(const std::vector<const FrameMemoryChunk*>& chunks, bool again, const std::vector<AgcDriver::AwaitedWait>& held) {
        std::vector<StagedWord> staged;
        std::array<AgcDriver::AwaitedWait, 64> awaited{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(awaited.data(), awaited.size());
        std::vector<AwaitedWord> words;
        const auto await = [&](std::uint64_t address, std::size_t width, AwaitedWord::Publish publish) {
            if (address % width != 0) return;
            const auto overlaps = [&](const AwaitedWord& word) { return word.address < address + width && address < word.address + word.width; };
            if (const auto covering = std::ranges::find_if(words, [&](const auto& word) { return overlaps(word) && word.width >= width; }); covering != words.end()) {
                covering->publish = std::max(covering->publish, publish);
                return;
            }
            for (const auto& word : words) {
                if (overlaps(word)) publish = std::max(publish, word.publish);
            }
            std::erase_if(words, overlaps);
            words.push_back({address, width, publish, false, {}, 0});
        };
        const auto awaitWords = [&](const AgcDriver::AwaitedWait& wait, AwaitedWord::Publish publish) {
            const auto width = labelWidth(wait.address, wait.bytes);
            for (std::size_t at = 0; at < wait.bytes; at += width) await(wait.address + at, width, publish);
        };
        for (const auto& wait : held) awaitWords(wait, AwaitedWord::Publish::Stage);
        for (std::size_t slot = 0; slot < count; ++slot) {
            if (rewindWait(awaited[slot])) await(awaited[slot].address, sizeof(std::uint32_t), AwaitedWord::Publish::Release);
        }
        for (std::size_t slot = 0; slot < count; ++slot) {
            if (!rewindWait(awaited[slot])) awaitWords(awaited[slot], AwaitedWord::Publish::Control);
        }
        std::ranges::sort(words, {}, &AwaitedWord::address);
        std::vector<std::size_t> order;
        std::vector<StagedWord> controls;
        std::vector<StagedWord> releases;
        std::vector<std::size_t> candidates;
        for (const auto* chunk : chunks) {
            if (skipped.Overlaps(*chunk)) continue;
            const auto size = static_cast<std::size_t>(chunk->bytes);
            if (restoreBuffer.size() < size) restoreBuffer.resize(size);
            const std::span bytes(restoreBuffer.data(), size);
            reader.Read(*chunk, bytes);
            auto* const target = reinterpret_cast<std::byte*>(static_cast<std::uintptr_t>(chunk->address));
            AgcDriverPrepareCommandWrite_nid_no_patch(chunk->address, size);
            const auto firstWord = std::ranges::upper_bound(words, chunk->address, {}, [](const auto& word) { return word.address + word.width; });
            const auto pastWords = std::find_if(firstWord, words.end(), [&](const auto& word) { return word.address >= chunk->address + size; });
            const std::span local(firstWord, pastWords);
            for (std::size_t index = 0; index < held.size(); ++index) {
                const auto& wait = held[index];
                if (wait.address < chunk->address + size && chunk->address < wait.address + wait.bytes && std::ranges::find(order, index) == order.end()) order.push_back(index);
            }
            const auto copyDelta = [&](std::size_t begin, std::size_t end) {
                for (auto& word : local) {
                    const auto low = std::max(word.address, chunk->address + begin);
                    const auto high = std::min(word.address + word.width, chunk->address + end);
                    if (low >= high) continue;
                    if (!word.written) {
                        AgcDriverPrepareCommandWrite_nid_no_patch(word.address, word.width);
                        const auto current = load(word.address, word.width);
                        std::memcpy(word.value.data(), &current, word.width);
                        word.written = true;
                    }
                    const auto offset = static_cast<std::size_t>(low - chunk->address);
                    std::memcpy(target + begin, bytes.data() + begin, offset - begin);
                    std::memcpy(word.value.data() + (low - word.address), bytes.data() + offset, static_cast<std::size_t>(high - low));
                    word.recorded |= static_cast<std::uint8_t>(((1u << (high - low)) - 1u) << (low - word.address));
                    begin = static_cast<std::size_t>(high - chunk->address);
                }
                std::memcpy(target + begin, bytes.data() + begin, end - begin);
            };
            const auto first = static_cast<std::size_t>((4 - chunk->address % 4) % 4);
            candidates.clear();
            if (first + sizeof(std::uint32_t) <= size) {
                candidates.push_back(first);
                findRewindControls(bytes, first, candidates);
            }
            std::size_t from = 0;
            for (const auto at : candidates) {
                const auto address = chunk->address + at;
                if (std::ranges::any_of(local, [&](const auto& word) { return word.address <= address && address < word.address + word.width; })) continue;
                std::uint32_t value = 0;
                std::memcpy(&value, bytes.data() + at, sizeof(value));
                if (!again || (value & AgcDriver::Pm4::RewindValid) == 0) controls.push_back({address, {bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.begin() + static_cast<std::ptrdiff_t>(at + sizeof(std::uint32_t))}});
                ++keptWords;
                copyDelta(from, at);
                from = at + sizeof(std::uint32_t);
            }
            copyDelta(from, size);
            deltaBytes += chunk->bytes;
        }
        const auto polledAt = [&](std::uint64_t address) {
            return std::ranges::any_of(std::span(awaited).first(count), [&](const auto& wait) { return !rewindWait(wait) && wait.address <= address && address < wait.address + wait.bytes; });
        };
        for (const auto& word : words) {
            if (!word.written) continue;
            keptWords += word.width / sizeof(std::uint32_t);
            std::uint32_t value = 0;
            std::memcpy(&value, word.value.data(), sizeof(value));
            StagedWord published{word.address, {word.value.begin(), word.value.begin() + static_cast<std::ptrdiff_t>(word.width)}, word.recorded};
            if (word.publish == AwaitedWord::Publish::Stage) staged.push_back(std::move(published));
            else if (word.publish == AwaitedWord::Publish::Control) controls.push_back(std::move(published));
            else if (!again || (value & AgcDriver::Pm4::RewindValid) == 0 || polledAt(word.address)) releases.push_back(std::move(published));
        }
        std::ranges::stable_sort(staged, {}, [&](const StagedWord& word) {
            return std::ranges::find_if(order, [&](std::size_t index) { return held[index].address < word.address + word.value.size() && word.address < held[index].address + held[index].bytes; }) - order.begin();
        });
        for (const auto* published : {&controls, &releases}) {
            for (const auto& word : *published) AgcDriver::GuestMemory::StoreLabelWords(word.address, word.value, word.value.size());
        }
        return staged;
    }

    bool releaseRewind(const FrameCall& call, const AgcDriver::AwaitedWait& wait) {
        if (call.kind != FrameCallKind::Memory) return false;
        const auto found = groups.find(call.values.at(0));
        if (found == groups.end()) return false;
        for (const auto* chunk : found->second) {
            if (chunk->address > wait.address || wait.address + 4 > chunk->address + chunk->bytes || skipped.Overlaps(*chunk)) continue;
            const auto bytes = reader.Read(*chunk);
            std::uint32_t value = 0;
            std::memcpy(&value, bytes.data() + (wait.address - chunk->address), sizeof(value));
            if ((value & AgcDriver::Pm4::RewindValid) == 0 || !AgcDriverHoldSettled_nid_postfix(0)) return false;
            const SettledHold hold{true};
            restoreGroup(call.values.at(0), false);
            return true;
        }
        return false;
    }

    static std::uint64_t load(std::uint64_t address, std::size_t bytes) {
        return AgcDriver::GuestMemory::LoadAlignedLabel(address, bytes);
    }

    static bool satisfies(const AgcDriver::AwaitedWait& wait, std::uint64_t value) {
        const auto masked = value & wait.mask;
        const auto reference = wait.reference & wait.mask;
        switch (wait.function) {
        case 1: return masked < reference;
        case 2: return masked <= reference;
        case 3: return masked == reference;
        case 4: return masked != reference;
        case 5: return masked >= reference;
        case 6: return masked > reference;
        default: return false;
        }
    }

    static std::optional<std::uint64_t> satisfying(const AgcDriver::AwaitedWait& wait, std::uint64_t current) {
        const auto keep = current & ~wait.mask;
        const auto reference = wait.reference & wait.mask;
        switch (wait.function) {
        case 2:
        case 3:
        case 5: return keep | reference;
        case 1: return reference == 0 ? std::nullopt : std::optional<std::uint64_t>(keep);
        case 4: return keep | (~reference & wait.mask);
        case 6: return reference == wait.mask ? std::nullopt : std::optional<std::uint64_t>(keep | ((reference + 1) & wait.mask));
        default: return std::nullopt;
        }
    }

    bool writeRecordedValue(const FrameCall& call, const AgcDriver::AwaitedWait& wait) {
        if (call.kind != FrameCallKind::Memory) return false;
        const auto found = groups.find(call.values.at(0));
        if (found == groups.end()) return false;
        const auto address = wait.address;
        const std::size_t length = wait.bytes == 8 ? 8 : 4;
        const auto current = sampled(address, length);
        auto value = current;
        bool recorded = false;
        for (const auto* chunk : found->second) {
            const auto low = std::max(address, chunk->address);
            const auto high = std::min(address + length, chunk->address + chunk->bytes);
            if (low >= high || skipped.Overlaps(*chunk)) continue;
            const auto bytes = reader.Read(*chunk);
            std::memcpy(value.data() + (low - address), bytes.data() + (low - chunk->address), static_cast<std::size_t>(high - low));
            recorded = true;
        }
        if (!recorded || value == current) return false;
        std::uint64_t combined = 0;
        std::memcpy(&combined, value.data(), length);
        if (wait.function != 0 && !satisfies(wait, combined)) return false;
        written("release", {{address, address + length}}, [&] { AgcDriver::GuestMemory::StoreLabelWords(address, std::span(value).first(length), labelWidth(address, length)); });
        return true;
    }

    void releaseAwaited(std::span<const FrameCall> calls, std::size_t from) {
        std::array<AgcDriver::AwaitedWait, 64> awaited{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(awaited.data(), awaited.size());
        bool released = false;
        for (std::size_t slot = 0; slot < count && !released; ++slot) {
            const auto& wait = awaited[slot];
            if (wait.address == 0) continue;
            const std::size_t bytes = wait.bytes == 8 ? 8 : 4;
            if (wait.function != 0 && satisfies(wait, load(wait.address, bytes))) continue;
            if (rewindWait(wait)) {
                for (auto index = from; index < calls.size() && !released; ++index) released = releaseRewind(calls[index], wait);
                if (released) ++earlyReleases;
                continue;
            }
            for (auto index = std::min(from, calls.size()); index > 0 && !released; --index) {
                released = writeRecordedValue(calls[index - 1], wait);
                if (released) ++lateReleases;
            }
            if (!released && options.synthesize) {
                if (const auto value = satisfying(wait, load(wait.address, bytes))) {
                    written("synthesized", {{wait.address, wait.address + bytes}}, [&] { AgcDriver::GuestMemory::StoreLabelWords(wait.address, std::as_bytes(std::span(&*value, 1)).first(bytes), bytes); });
                    ++syntheticReleases;
                    released = true;
                }
            }
            if (released) ++earlyReleases;
        }
    }

    void runWindow(std::span<const FrameCall> calls) {
        std::map<std::uint64_t, std::vector<std::size_t>> byThread;
        for (std::size_t index = 0; index < calls.size(); ++index) byThread[calls[index].thread].push_back(index);
        threads = byThread.size();
        std::mutex mutex;
        std::condition_variable turn;
        std::size_t started = 0;
        std::exception_ptr failure;
        std::atomic<bool> finished{false};
        sequenced.store(0);
        stalled.store(false);
        std::thread breaker([&] {
            if (!options.release) return;
            auto lastSeen = progress();
            auto lastProgress = Clock::now();
            while (!finished.load()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                const auto seen = progress();
                const std::unique_lock lock(memoryMutex, std::try_to_lock);
                if (seen != lastSeen || !lock.owns_lock()) {
                    lastSeen = seen;
                    lastProgress = Clock::now();
                    continue;
                }
                if (Clock::now() - lastProgress < options.releaseAfter || !AgcDriverSettled_nid_postfix() || progress() != lastSeen) continue;
                releaseAwaited(calls, sequenced.load());
                lastProgress = Clock::now();
            }
        });
        std::vector<std::thread> workers;
        for (const auto& entry : byThread) {
            workers.emplace_back([&, &indices = entry.second] {
                for (const auto index : indices) {
                    std::unique_lock lock(mutex);
                    turn.wait(lock, [&] { return started == index || failure != nullptr; });
                    if (failure != nullptr) return;
                    const auto advance = [&] {
                        ++started;
                        sequenced.store(started);
                        lock.unlock();
                        turn.notify_all();
                    };
                    const auto kind = calls[index].kind;
                    const bool queued = kind == FrameCallKind::Submit || kind == FrameCallKind::Flip;
                    const bool ordered = kind == FrameCallKind::Memory || kind == FrameCallKind::RegisterVideoOutput || kind == FrameCallKind::UnregisterVideoOutput || (queued && recorder != nullptr);
                    if (!ordered) advance();
                    try {
                        execute(calls[index]);
                        if (ordered) advance();
                    } catch (...) {
                        if (!lock.owns_lock()) lock.lock();
                        if (failure == nullptr) failure = std::current_exception();
                        turn.notify_all();
                        return;
                    }
                }
            });
        }
        for (auto& worker : workers) worker.join();
        if (failure == nullptr) {
            try {
                drain();
            } catch (...) {
                failure = std::current_exception();
            }
        }
        finished.store(true);
        breaker.join();
        if (failure != nullptr) std::rethrow_exception(failure);
    }

    void drain() {
        auto lastCompleted = progress().second;
        auto lastProgress = Clock::now();
        auto lastReport = lastProgress;
        while (true) {
            AgcDriverCheckFailure_nid_postfix();
            const auto [accepted, completed] = progress();
            unfinished = accepted - completed;
            if (unfinished == 0) return;
            const auto now = Clock::now();
            if (completed != lastCompleted) {
                lastCompleted = completed;
                lastProgress = now;
            } else if (now - lastReport >= options.drainTimeout) {
                lastReport = now;
                std::fprintf(stderr, "[frame-replay] draining: %llu submissions pending for %.0f s (serials %llu/%llu), blocked on%s\n", static_cast<unsigned long long>(unfinished),
                             std::chrono::duration<double>(now - lastProgress).count(), static_cast<unsigned long long>(completed), static_cast<unsigned long long>(accepted), describeBlocked().c_str());
            }
            if (const auto quiet = now - lastProgress; quiet >= options.busyTimeout || (quiet >= options.drainTimeout && AgcDriverSettled_nid_postfix())) {
                std::fprintf(stderr, "[frame-replay] %llu submissions did not complete after the last captured call (serials %llu/%llu), blocked on%s\n", static_cast<unsigned long long>(unfinished),
                             static_cast<unsigned long long>(completed), static_cast<unsigned long long>(accepted), describeBlocked().c_str());
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }

    template <typename TFunction>
    void traced(const FrameCall& call, TFunction&& function) {
        if (options.traceSerials) {
            std::fprintf(stderr, "[frame-replay] call %llu (%s, thread %llu, queue 0x%x, %llu dwords at 0x%llx)\n", static_cast<unsigned long long>(call.ordinal), std::string(AgcDriver::FrameCallName(call.kind)).c_str(),
                         static_cast<unsigned long long>(call.thread), call.queue, static_cast<unsigned long long>(call.size), static_cast<unsigned long long>(call.address));
        }
        function();
    }

    template <typename TFunction>
    void registration(TFunction&& function) {
        try {
            function();
        } catch (const std::exception& error) {
            if (recording && options.strict) throw;
            ++(recording ? failedRegistrations : staleRegistrations);
            std::fprintf(stderr, "[frame-replay] %s registration failed: %s\n", recording ? "recorded" : "prologue", error.what());
        }
    }

    static const Shader* shader(std::uint64_t address) {
        return reinterpret_cast<const Shader*>(static_cast<std::uintptr_t>(address));
    }

    static AgcDriver::FlipInfo flipInfo(const FrameCall& call) {
        return {static_cast<std::uint32_t>(call.values.at(0)), static_cast<std::int32_t>(call.values.at(1)), static_cast<std::uint32_t>(call.values.at(2)), static_cast<std::int64_t>(call.values.at(3))};
    }
};

int usage() {
    std::fprintf(stderr, "usage: agc_frame_replay <capture directory> [--no-pace] [--pace-timeout-ms <n>] [--busy-timeout-ms <n>] [--no-release] [--release-after-ms <n>] [--strict]\n"
                         "                        [--repeat <n>] [--cold-pipelines] [--gpu-time] [--gpu-passes <dir> [--pass-bytes <file> | --against <file>]] [--dump <address>:<bytes>:<file>]...\n"
                         "  replays the driver calls and guest memory that APS5_FRAME_CAPTURE=<directory> recorded, through this\n"
                         "  build's AGC driver with no title running, and prints one JSON line with the frame times\n"
                         "  --no-pace           issues calls without waiting for the in-flight depth the title had\n"
                         "  --pace-timeout-ms   milliseconds a call waits for the captured in-flight depth once no queue runs (10000)\n"
                         "  --busy-timeout-ms   milliseconds a call waits whatever the queues do, such as while pipelines compile (600000)\n"
                         "  --no-release        never copies recorded CPU stores early to release a GPU wait\n"
                         "  --release-after-ms  milliseconds without a completion before awaited dwords are released (3)\n"
                         "  --no-synthesize     releases a wait only with a value the capture recorded, never with its reference value\n"
                         "  --strict            fails on a pacing timeout or a failed registration inside the captured frames\n"
                         "  --verify-reset      with --repeat, fails when, at the end of a reset, guest memory over any captured range\n"
                         "                      differs from the captured contents or a resident GPU owner survived over the memory\n"
                         "                      it compared or holds results only on the GPU\n"
                         "  --repeat <n>        replays the frames n times in this process, restoring the snapshot before each pass;\n"
                         "                      with n > 1 the frame times come from passes 2 to n, after the first warmed the caches\n"
                         "  --cold-pipelines    starts with an empty Vulkan pipeline cache instead of the title's pipeline cache file\n"
                         "  --gpu-time          writes a timestamp pair around each recorder batch, so that each pass reports the\n"
                         "                      GPU time of its batches as gpu_busy_ms\n"
                         "  --shaders           replays nothing and maps no guest memory; lists each shader registration with its code\n"
                         "                      address, size and code hash as the snapshot and the captured writes before it hold them,\n"
                         "                      and how many registrations share that code\n"
                         "  --shader-code <dir> as --shaders, and writes each distinct code as <dir>/type<n>-<hash>.bin\n"
                         "  --trace-serials     prints each submission, flip and suspend point with its call ordinal and command\n"
                         "                      address as it is issued; with APS5_TRACE_GPU the driver prints the serial it accepts\n"
                         "                      for each address\n"
                         "  --submits <n>       replays nothing; lists the first n submissions and flips of the captured frames with\n"
                         "                      their queue and serials, the packets of each and the fields of its waits and releases\n"
                         "  --dump              writes guest memory to a file after the replay (hexadecimal or decimal)\n"
                         "  --frames <dir>      writes each recorded and replayed display buffer as reference-<n>.bmp and replay-<n>.bmp,\n"
                         "                      as opaque previews; pixels_identical and max_channel_diff compare all four bytes\n"
                         "                      of each pixel, alpha included\n"
                         "  --gpu-passes <dir>  runs one GPU pass at a time and writes which 4 KiB pages of guest memory each pass changed,\n"
                         "                      with a digest of what it left there; not for timing\n");
    return 2;
}

Dump parseDump(const std::filesystem::path& argument) {
    const auto& text = argument.native();
    const auto first = text.find(':');
    const auto second = first == text.npos ? text.npos : text.find(':', first + 1);
    if (second == text.npos) throw std::invalid_argument("frame replay: --dump takes <address>:<bytes>:<file>");
    const auto number = [](const auto& part) {
        const auto value = std::filesystem::path(part).string();
        char* end = nullptr;
        const auto parsed = std::strtoull(value.c_str(), &end, 0);
        if (value.empty() || end != value.c_str() + value.size()) throw std::invalid_argument("frame replay: '" + value + "' is not a number");
        return static_cast<std::uint64_t>(parsed);
    };
    return {number(text.substr(0, first)), number(text.substr(first + 1, second - first - 1)), std::filesystem::path(text.substr(second + 1))};
}

void writeDump(const Dump& dump) {
    auto* const pointer = reinterpret_cast<const std::byte*>(static_cast<std::uintptr_t>(dump.address));
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(pointer, static_cast<std::size_t>(dump.bytes));
    std::ofstream file(dump.path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(pointer), static_cast<std::streamsize>(dump.bytes));
    if (!file.good()) throw std::runtime_error("frame replay: cannot write " + dump.path.string());
}

struct FrameCheck {
    std::size_t compared = 0;
    double identical = 1.0;
    int maxDifference = 0;
};

void writeFrame(const std::filesystem::path& path, const AgcDriver::DisplayBuffer& buffer, std::span<const std::byte> pixels) {
    std::FILE* file = std::fopen(path.string().c_str(), "wb");
    const auto failure = file != nullptr ? AgcDriver::WriteBmpAndClose_nid_no_patch(file, buffer.width, buffer.height, pixels) : AgcDriver::FrameDumpIoFailure{"open", errno};
    if (failure) std::fprintf(stderr, "[frame-replay] cannot write %s (%s failed)\n", path.string().c_str(), failure.operation);
}

FrameCheck compareFrames(const FrameCaptureReader& reader, const Options& options) {
    FrameCheck check;
    if (!options.frames.empty()) std::filesystem::create_directories(options.frames);
    for (const auto& call : reader.Calls()) {
        if (call.kind != FrameCallKind::DisplayBuffer || call.values.size() < 9) continue;
        AgcDriver::DisplayBuffer buffer{};
        buffer.address = call.address;
        buffer.pixelFormat = call.values[1];
        buffer.width = static_cast<std::uint32_t>(call.values[2]);
        buffer.height = static_cast<std::uint32_t>(call.values[3]);
        buffer.tilingMode = static_cast<std::uint32_t>(call.values[4]);
        buffer.pitchInPixel = static_cast<std::uint32_t>(call.values[5]);
        buffer.dccAddress = call.values[6];
        buffer.dccClearColor = call.values[7];
        buffer.alignment = static_cast<std::uint32_t>(call.values[8]);
        const auto chunk = std::find_if(reader.Chunks().begin(), reader.Chunks().end(), [&](const FrameMemoryChunk& candidate) { return candidate.kind == FrameMemoryKind::Reference && candidate.group == call.values[0]; });
        if (chunk == reader.Chunks().end()) continue;
        const auto reference = reader.Read(*chunk);
        const auto replayed = AgcDriver::ReadDisplayBuffer(buffer);
        ++check.compared;
        std::size_t same = 0;
        const auto pixels = std::min(reference.size(), replayed.size()) / 4;
        for (std::size_t pixel = 0; pixel < pixels; ++pixel) {
            bool equal = true;
            for (std::size_t channel = 0; channel < 4; ++channel) {
                const auto difference = std::abs(static_cast<int>(reference[pixel * 4 + channel]) - static_cast<int>(replayed[pixel * 4 + channel]));
                check.maxDifference = std::max(check.maxDifference, difference);
                equal = equal && difference == 0;
            }
            same += equal ? 1 : 0;
        }
        const auto total = std::max(reference.size(), replayed.size()) / 4;
        check.identical = std::min(check.identical, total == 0 ? 1.0 : static_cast<double>(same) / static_cast<double>(total));
        if (options.frames.empty()) continue;
        const auto index = std::to_string(call.values[0]);
        writeFrame(options.frames / ("reference-" + index + ".bmp"), buffer, reference);
        writeFrame(options.frames / ("replay-" + index + ".bmp"), buffer, replayed);
    }
    return check;
}

#ifdef _WIN32
constexpr int RelaunchAttempts = 8;

int relaunchAttempt() {
    const char* const text = std::getenv("APS5_FRAME_REPLAY_ATTEMPT");
    if (text == nullptr) return 0;
    const std::string_view value = text;
    int attempt = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), attempt);
    if (error != std::errc{} || end != value.data() + value.size() || attempt < 0 || attempt > RelaunchAttempts)
        throw std::runtime_error("frame replay: APS5_FRAME_REPLAY_ATTEMPT must be a whole number from 0 to " + std::to_string(RelaunchAttempts) + ", not '" + std::string(value) + "'");
    return attempt;
}

void relaunchIfHostRegionBlocks(const FrameCaptureReader& reader) {
    const int attempt = relaunchAttempt() + 1;
    const auto& chunks = reader.Chunks();
    const auto blocked = std::find_if(chunks.begin(), chunks.end(), [](const FrameMemoryChunk& chunk) {
        return chunk.kind == FrameMemoryKind::Range && chunk.rangeKind != FrameRangeKind::Host && (chunk.access & FrameRangeAccess::Gpu) != 0 &&
               GuestArena::GuestArenaHostRegionOverlaps_nid_postfix(static_cast<std::uintptr_t>(chunk.address), static_cast<std::size_t>(chunk.bytes));
    });
    if (blocked == chunks.end()) return;
    if (attempt > RelaunchAttempts) return;
    std::fprintf(stderr, "[frame-replay] a host region sits in the captured GPU range 0x%llx+0x%llx; relaunching (%d of %d)\n", static_cast<unsigned long long>(blocked->address),
                 static_cast<unsigned long long>(blocked->bytes), attempt, RelaunchAttempts);
    std::fflush(stdout);
    std::fflush(stderr);
    if (_putenv_s("APS5_FRAME_REPLAY_ATTEMPT", std::to_string(attempt).c_str()) != 0) throw std::runtime_error("frame replay: cannot pass the relaunch count to the next process");
    std::wstring commandLine = GetCommandLineW();
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process)) throw std::runtime_error("frame replay: cannot relaunch, error " + std::to_string(GetLastError()));
    CloseHandle(process.hThread);
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 2;
    GetExitCodeProcess(process.hProcess, &code);
    std::_Exit(static_cast<int>(code));
}
#endif
class CapturedMemory {
public:
    explicit CapturedMemory(const FrameCaptureReader& reader) : reader(reader) {
        for (const auto& chunk : reader.Chunks()) {
            if (chunk.kind == FrameMemoryKind::Snapshot) snapshots.push_back(&chunk);
            else if (chunk.kind == FrameMemoryKind::Range) ranges.push_back(&chunk);
        }
        const auto byAddress = [](const FrameMemoryChunk* a, const FrameMemoryChunk* b) { return a->address < b->address; };
        std::sort(snapshots.begin(), snapshots.end(), byAddress);
        std::sort(ranges.begin(), ranges.end(), byAddress);
    }

    std::optional<std::vector<std::byte>> Read(std::uint64_t address, std::uint64_t bytes) {
        if (bytes > std::numeric_limits<std::size_t>::max() || bytes > std::numeric_limits<std::uint64_t>::max() - address) return std::nullopt;
        std::vector<std::byte> result(static_cast<std::size_t>(bytes));
        for (auto at = address; at < address + bytes;) {
            const auto* range = covering(ranges, at);
            if (range == nullptr) return std::nullopt;
            const auto* snapshot = covering(snapshots, at);
            auto end = std::min(address + bytes, range->address + range->bytes);
            if (snapshot != nullptr) {
                end = std::min(end, snapshot->address + snapshot->bytes);
                const auto& data = load(*snapshot);
                std::memcpy(result.data() + (at - address), data.data() + (at - snapshot->address), static_cast<std::size_t>(end - at));
            } else {
                const auto next = std::upper_bound(snapshots.begin(), snapshots.end(), at, [](std::uint64_t value, const FrameMemoryChunk* chunk) { return value < chunk->address; });
                if (next != snapshots.end()) end = std::min(end, (*next)->address);
            }
            at = end;
        }
        for (const auto* delta : deltas) {
            const auto begin = std::max(address, delta->address);
            const auto end = std::min(address + bytes, delta->address + delta->bytes);
            if (begin >= end) continue;
            const auto data = reader.Read(*delta);
            std::memcpy(result.data() + (begin - address), data.data() + (begin - delta->address), static_cast<std::size_t>(end - begin));
        }
        return result;
    }

    void Apply(std::span<const FrameMemoryChunk* const> chunks) {
        deltas.insert(deltas.end(), chunks.begin(), chunks.end());
    }

private:
    static const FrameMemoryChunk* covering(const std::vector<const FrameMemoryChunk*>& chunks, std::uint64_t address) {
        const auto next = std::upper_bound(chunks.begin(), chunks.end(), address, [](std::uint64_t value, const FrameMemoryChunk* chunk) { return value < chunk->address; });
        if (next == chunks.begin()) return nullptr;
        const auto* chunk = *std::prev(next);
        return address < chunk->address + chunk->bytes ? chunk : nullptr;
    }

    const std::vector<std::byte>& load(const FrameMemoryChunk& chunk) {
        if (cached != &chunk) {
            data = reader.Read(chunk);
            cached = &chunk;
        }
        return data;
    }

    const FrameCaptureReader& reader;
    std::vector<const FrameMemoryChunk*> snapshots;
    std::vector<const FrameMemoryChunk*> ranges;
    std::vector<const FrameMemoryChunk*> deltas;
    const FrameMemoryChunk* cached = nullptr;
    std::vector<std::byte> data;
};

int listShaders(const Options& options) {
    const FrameCaptureReader reader(options.directory);
    CapturedMemory memory(reader);
    if (!options.shaderCode.empty()) std::filesystem::create_directories(options.shaderCode);
    std::map<std::uint64_t, std::vector<const FrameMemoryChunk*>> groups;
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind == FrameMemoryKind::Delta) groups[chunk.group].push_back(&chunk);
    }
    const auto& calls = reader.Calls();
    const auto frameStart = std::find_if(calls.begin(), calls.end(), [](const FrameCall& call) { return call.kind == FrameCallKind::FrameStart; });
    std::map<std::uint64_t, std::size_t> copies;
    std::size_t listed = 0, inWindow = 0, unreadable = 0;
    for (auto call = calls.begin(); call != calls.end(); ++call) {
        if (call->kind == FrameCallKind::Memory) {
            if (const auto found = groups.find(call->values.at(0)); found != groups.end()) memory.Apply(found->second);
            continue;
        }
        if (call->kind != FrameCallKind::RegisterShader) continue;
        const auto header = memory.Read(call->address, sizeof(Shader));
        if (!header) {
            ++unreadable;
            continue;
        }
        Shader fields{};
        std::memcpy(&fields, header->data(), sizeof(Shader));
        const auto code = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(const_cast<const void*>(fields.code)));
        const auto bytes = fields.shader_size != 0 ? memory.Read(code, fields.shader_size) : std::nullopt;
        if (!bytes) {
            ++unreadable;
            continue;
        }
        const auto hash = AgcDriver::ContentHash(bytes->data(), bytes->size());
        const auto copy = ++copies[hash];
        if (copy == 1 && !options.shaderCode.empty()) {
            char name[64];
            std::snprintf(name, sizeof(name), "type%u-%016llx.bin", static_cast<unsigned>(fields.type), static_cast<unsigned long long>(hash));
            const auto path = options.shaderCode / name;
            std::ofstream file(path, std::ios::binary | std::ios::trunc);
            if (!file.is_open()) throw std::runtime_error("frame replay: cannot open " + path.string());
            file.write(reinterpret_cast<const char*>(bytes->data()), static_cast<std::streamsize>(bytes->size()));
            if (!file) throw std::runtime_error("frame replay: cannot write " + path.string());
            file.flush();
            if (!file) throw std::runtime_error("frame replay: cannot flush " + path.string());
            file.close();
            if (!file) throw std::runtime_error("frame replay: cannot close " + path.string());
        }
        const bool window = frameStart != calls.end() && call > frameStart;
        ++listed;
        inWindow += window ? 1 : 0;
        std::printf("{\"ordinal\":%llu,\"in_window\":%s,\"header\":%llu,\"code\":%llu,\"bytes\":%u,\"type\":%u,\"hash\":\"%016llx\",\"copy\":%zu}\n", static_cast<unsigned long long>(call->ordinal), window ? "true" : "false",
                    static_cast<unsigned long long>(call->address), static_cast<unsigned long long>(code), fields.shader_size, static_cast<unsigned>(fields.type), static_cast<unsigned long long>(hash), copy);
    }
    std::printf("{\"registrations\":%zu,\"in_window\":%zu,\"distinct_code\":%zu,\"unreadable\":%zu}\n", listed, inWindow, copies.size(), unreadable);
    std::fflush(stdout);
    return 0;
}

std::string_view packetName(std::uint32_t opcode) {
    switch (opcode) {
    case 0x10: return "NOP";
    case 0x15: return "DISPATCH_DIRECT";
    case 0x16: return "DISPATCH_INDIRECT";
    case 0x27: return "DRAW_INDEX_2";
    case 0x2d: return "DRAW_INDEX_AUTO";
    case 0x35: return "DRAW_INDEX_OFFSET_2";
    case 0x37: return "WRITE_DATA";
    case 0x3c: return "WAIT_REG_MEM";
    case 0x3f: return "INDIRECT_BUFFER";
    case 0x46: return "EVENT_WRITE";
    case 0x49: return "RELEASE_MEM";
    case 0x50: return "DMA_DATA";
    case 0x58: return "ACQUIRE_MEM";
    case 0x69: return "SET_CONTEXT_REG";
    case 0x76: return "SET_SH_REG";
    case 0x79: return "SET_UCONFIG_REG";
    default: return {};
    }
}

void describeSubmission(const FrameCall& call, CapturedMemory& memory) {
    const auto bytes = call.size <= std::numeric_limits<std::uint64_t>::max() / sizeof(std::uint32_t) ? memory.Read(call.address, call.size * sizeof(std::uint32_t)) : std::nullopt;
    if (!bytes) {
        std::printf("    (command buffer not readable)\n");
        return;
    }
    std::vector<std::uint32_t> words(static_cast<std::size_t>(call.size));
    if (!bytes->empty()) std::memcpy(words.data(), bytes->data(), bytes->size());
    std::map<std::string, std::size_t> counts;
    for (std::size_t at = 0; at < call.size;) {
        const auto header = words[at];
        const auto type = header >> 30u;
        const auto length = AgcDriver::Pm4::PacketWords(header);
        if (length > words.size() - at) {
            std::printf("    @%zu (truncated packet: %zu dwords, %zu available)\n", at, length, words.size() - at);
            break;
        }
        if (type == 3u && !AgcDriver::Pm4::FillerPacket(header)) {
            const auto opcode = (header >> 8u) & 0xffu;
            const auto name = packetName(opcode);
            char label[24];
            std::snprintf(label, sizeof(label), "0x%02x", opcode);
            const std::string key = name.empty() ? std::string(label) : std::string(name);
            const auto word = [&](std::size_t index) { return index < length ? words[at + index] : 0u; };
            if (opcode == 0x3c) {
                std::printf("    @%zu WAIT_REG_MEM function %u space %u address 0x%llx reference 0x%x mask 0x%x\n", at, word(1) & 7u, (word(1) >> 4u) & 3u,
                            static_cast<unsigned long long>(word(2)) | (static_cast<unsigned long long>(word(3)) << 32u), word(4), word(5));
            } else if (opcode == 0x49 || opcode == 0x37 || opcode == 0x46) {
                std::printf("    @%zu %s", at, key.c_str());
                for (std::size_t index = 1; index < length && index < 8; ++index) std::printf(" %08x", word(index));
                std::printf("\n");
            }
            ++counts[key];
        }
        at += length;
    }
    std::printf("    packets:");
    for (const auto& [name, count] : counts) std::printf(" %s x%zu", name.c_str(), count);
    std::printf("\n");
}

int listSubmits(const Options& options) {
    const FrameCaptureReader reader(options.directory);
    CapturedMemory memory(reader);
    std::map<std::uint64_t, std::vector<const FrameMemoryChunk*>> groups;
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind == FrameMemoryKind::Delta) groups[chunk.group].push_back(&chunk);
    }
    const auto& calls = reader.Calls();
    const auto frameStart = std::find_if(calls.begin(), calls.end(), [](const FrameCall& call) { return call.kind == FrameCallKind::FrameStart; });
    std::size_t listed = 0;
    for (auto call = calls.begin(); call != calls.end() && listed < options.submits; ++call) {
        if (call->kind == FrameCallKind::Memory) {
            if (const auto found = groups.find(call->values.at(0)); found != groups.end()) memory.Apply(found->second);
            continue;
        }
        if (call < frameStart) continue;
        if (call->kind != FrameCallKind::Submit && call->kind != FrameCallKind::Flip && call->kind != FrameCallKind::ReserveEopFlip) continue;
        ++listed;
        std::printf("#%zu ordinal %llu %s thread %llu queue 0x%x serials %llu/%llu address 0x%llx dwords %llu\n", listed, static_cast<unsigned long long>(call->ordinal), std::string(AgcDriver::FrameCallName(call->kind)).c_str(),
                    static_cast<unsigned long long>(call->thread), call->queue, static_cast<unsigned long long>(call->completed), static_cast<unsigned long long>(call->accepted),
                    static_cast<unsigned long long>(call->address), static_cast<unsigned long long>(call->size));
        if (call->kind == FrameCallKind::Submit) describeSubmission(*call, memory);
    }
    std::fflush(stdout);
    return 0;
}

struct Pass {
    std::size_t firstFrame = 0;
    std::size_t frames = 0;
    double seconds = 0.0;
    std::uint64_t paceTimeouts = 0;
    std::uint64_t synthesized = 0;
    std::uint64_t rewrittenBytes = 0;
    std::uint64_t rewrittenOwnedBytes = 0;
    std::uint64_t comparedBytes = 0;
    std::uint64_t flushedBytes = 0;
    std::uint64_t rangeBytes = 0;
    double resetSeconds = 0.0;
    double verifySeconds = 0.0;
    std::size_t resetWorkers = 0;
    AgcDriver::RetiredOwners retired;
    AgcDriver::WorkCounters work;
    AgcDriver::DrawProfileTotals drawProfile;
};

AgcDriver::WorkCounters workCounters() {
    AgcDriver::WorkCounters counters;
    AgcDriverWorkCounters_nid_postfix(&counters);
    return counters;
}

AgcDriver::WorkCounters workSince(const AgcDriver::WorkCounters& start) {
    const auto now = workCounters();
    return {now.draws - start.draws, now.dispatches - start.dispatches, now.stampedBatches - start.stampedBatches, now.stampedNanoseconds - start.stampedNanoseconds, start.batchStamps && now.batchStamps};
}

std::string workJson(const AgcDriver::WorkCounters& work) {
    char gpu[32] = "null";
    if (work.batchStamps) std::snprintf(gpu, sizeof(gpu), "%.3f", static_cast<double>(work.stampedNanoseconds) / 1e6);
    char text[192];
    std::snprintf(text, sizeof(text), ",\"draws\":%llu,\"dispatches\":%llu,\"gpu_busy_ms\":%s,\"timed_batches\":%llu", static_cast<unsigned long long>(work.draws), static_cast<unsigned long long>(work.dispatches), gpu, static_cast<unsigned long long>(work.stampedBatches));
    return text;
}

AgcDriver::DrawProfileTotals drawProfileTotals() {
    AgcDriver::DrawProfileTotals totals;
    AgcDriverDrawProfileTotals_nid_no_patch(&totals);
    return totals;
}

AgcDriver::DrawProfileTotals drawProfileSince(const AgcDriver::DrawProfileTotals& start) {
    auto totals = drawProfileTotals();
    totals.enabled = start.enabled && totals.enabled && start.phases == totals.phases;
    totals.draws -= start.draws;
    totals.drawPacketNanoseconds -= start.drawPacketNanoseconds;
    totals.dispatchPacketNanoseconds -= start.dispatchPacketNanoseconds;
    for (std::size_t phase = 0; phase < totals.phases; ++phase) totals.phaseMicroseconds[phase] -= start.phaseMicroseconds[phase];
    return totals;
}

std::string drawProfileJson(const AgcDriver::DrawProfileTotals& totals) {
    if (!totals.enabled) return {};
    char text[192];
    std::snprintf(text, sizeof(text), ",\"profiled_draws\":%llu,\"draw_packet_ms\":%.3f,\"dispatch_packet_ms\":%.3f,\"draw_phase_totals_ms\":{", static_cast<unsigned long long>(totals.draws), static_cast<double>(totals.drawPacketNanoseconds) / 1e6, static_cast<double>(totals.dispatchPacketNanoseconds) / 1e6);
    std::string json = text;
    for (std::size_t phase = 0; phase < totals.phases; ++phase) {
        std::snprintf(text, sizeof(text), "%s\"%s\":%.3f", phase == 0 ? "" : ",", totals.phaseNames[phase], totals.phaseMicroseconds[phase] / 1000.0);
        json += text;
    }
    json += '}';
    return json;
}

double percentile(std::vector<double> values, double fraction) {
    if (values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    return values[std::min(values.size() - 1, static_cast<std::size_t>(fraction * static_cast<double>(values.size())))];
}

void observePackets(AgcDriver::IPacketObserver* observer) {
    std::exception_ptr failure;
    AgcDriverSetPacketObserver_nid_no_patch(observer, &failure);
    rethrowDriverFailure(failure);
}

int run(const Options& options) {
    const auto loadStart = Clock::now();
    const FrameCaptureReader reader(options.directory);
#ifdef _WIN32
    relaunchIfHostRegionBlocks(reader);
#endif
    if (reader.Truncated()) std::fprintf(stderr, "[frame-replay] the capture is truncated; replaying the complete records\n");
    if (options.gpuTime) AgcDriverRequestBatchStamps_nid_postfix();
    AgcDriverTrackRewindTails_nid_postfix();
    auto skipped = restoreMemory(reader);
    auto resetSince = options.repeat > 1 ? watchBaseline(reader, skipped) : 0;
    const auto loaded = Clock::now();
    Replay replay{options, reader};
    replay.skipped = std::move(skipped);
    if (!options.gpuPasses.empty()) replay.recorder = new AgcDriver::PassRecorder(options.gpuPasses, gpuRanges(reader, replay.skipped));
    if (!options.passBytes.empty()) replay.recorder->SendTo(AgcDriver::PassStream::Writer(options.passBytes));
    if (!options.against.empty()) replay.recorder->CompareWith(AgcDriver::PassStream::Reader(options.against));
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind == FrameMemoryKind::Delta) replay.groups[chunk.group].push_back(&chunk);
    }
    const auto& calls = reader.Calls();
    const auto display = std::find_if(calls.begin(), calls.end(), [](const FrameCall& call) { return call.kind == FrameCallKind::DisplayBuffer && call.values.size() >= 4; });
    if (display != calls.end()) replay.frames.SetSize(static_cast<std::uint32_t>(display->values[2]), static_cast<std::uint32_t>(display->values[3]));
    const auto frameStart = std::find_if(calls.begin(), calls.end(), [](const FrameCall& call) { return call.kind == FrameCallKind::FrameStart; });
    for (auto call = calls.begin(); call != frameStart; ++call) replay.execute(*call);
    const auto journalStart = Clock::now();
    AgcDriverWaitForPipelineJournal_nid_postfix();
    const auto journalSeconds = std::chrono::duration<double>(Clock::now() - journalStart).count();
    if (replay.recorder != nullptr) {
        replay.drain();
        replay.recorder->Start();
        observePackets(replay.recorder);
    }
    std::set<std::uint32_t> initialOutputs;
    for (const auto& [handle, output] : replay.outputs) initialOutputs.insert(handle);
    std::vector<Pass> passes;
    for (std::size_t pass = 0; pass < options.repeat && (pass == 0 || replay.unfinished == 0); ++pass) {
        ResetResult reset;
        double resetSeconds = 0.0;
        if (pass > 0) {
            const auto resetStart = Clock::now();
            reset = resetMemory(reader, replay.skipped, resetSince, options.resetFault, options.verifyReset);
            AgcDriverResetReplayQueueState_nid_no_patch();
            resetSeconds = std::chrono::duration<double>(Clock::now() - resetStart).count() - reset.verifySeconds;
            replay.pass = pass;
            replay.recording = false;
            for (auto output = replay.outputs.begin(); output != replay.outputs.end();) {
                if (initialOutputs.contains(output->first)) {
                    ++output;
                    continue;
                }
                AgcDriverUnregisterVideoOutput_nid_postfix(output->first, output->second);
                output = replay.outputs.erase(output);
            }
            for (const auto handle : initialOutputs) {
                if (replay.outputs.contains(handle)) continue;
                auto output = std::make_shared<ReplayOutput>(replay.frames);
                AgcDriverRegisterVideoOutput_nid_postfix(handle, output);
                replay.outputs.emplace(handle, std::move(output));
            }
            for (auto call = calls.begin(); call != frameStart; ++call) {
                if (call->kind == FrameCallKind::ReserveEopFlip || call->kind == FrameCallKind::Submit) replay.execute(*call);
            }
        }
        Pass measured{replay.frames.Times().size(), 0, 0.0, replay.paceTimeouts.load(), replay.syntheticReleases.load(), reset.rewritten, reset.rewrittenOwned, reset.compared, reset.flushed, reset.rangeBytes, resetSeconds, reset.verifySeconds, reset.workers, reset.retired};
        replay.recording = true;
        const auto workStart = workCounters();
        const auto drawStart = drawProfileTotals();
        replay.startedAt = Clock::now();
        if (frameStart != calls.end()) replay.runWindow(std::span(calls).subspan(static_cast<std::size_t>(frameStart - calls.begin()) + 1));
        else AgcDriverWaitIdle_nid_postfix();
        replay.endedAt = Clock::now();
        if (options.repeat > 1) {
            const auto seconds = [](Clock::time_point time) { return std::chrono::duration<double>(time.time_since_epoch()).count(); };
            std::array<char, 128> line{};
            std::snprintf(line.data(), line.size(), "[frame-replay] pass %zu ran from %.3f to %.3f\n", pass + 1, seconds(replay.startedAt), seconds(replay.endedAt));
            AgcDriverProfileLine_nid_postfix(line.data());
        }
        if (const auto failure = replay.frames.Failure()) std::rethrow_exception(failure);
        if (workStart.batchStamps && replay.unfinished == 0) AgcDriverWaitIdle_nid_postfix();
        measured.work = workSince(workStart);
        measured.drawProfile = drawProfileSince(drawStart);
        measured.frames = replay.frames.Times().size() - measured.firstFrame;
        measured.seconds = std::chrono::duration<double>(replay.endedAt - replay.startedAt).count();
        measured.paceTimeouts = replay.paceTimeouts.load() - measured.paceTimeouts;
        measured.synthesized = replay.syntheticReleases.load() - measured.synthesized;
        passes.push_back(measured);
    }
    FrameCheck check;
    std::string recorded;
    if (replay.recorder != nullptr) {
        const auto totals = replay.recorder->Finish();
        observePackets(nullptr);
        recorded = ",\"recorded\":{\"frames\":" + std::to_string(totals.frames) + ",\"entries\":" + std::to_string(totals.entries) + ",\"changed_pages\":" + std::to_string(totals.changedPages) + ",\"skipped\":" + std::to_string(totals.skipped) + ",\"unattributed_pages\":" + std::to_string(totals.unattributedPages) + "}";
    }
    if (replay.unfinished == 0) {
        for (const auto& dump : options.dumps) writeDump(dump);
        check = compareFrames(reader, options);
    } else if (!options.dumps.empty()) {
        std::fprintf(stderr, "[frame-replay] no dumps written: the GPU work did not finish\n");
    }
    const auto ready = replay.frames.Times();
    const std::size_t firstMeasured = passes.size() > 1 ? 1 : 0;
    std::vector<double> frameMs;
    std::string frameList;
    std::string passList;
    double seconds = 0.0;
    std::size_t frames = 0;
    for (std::size_t index = 0; index < passes.size(); ++index) {
        const auto& measured = passes[index];
        std::vector<double> passMs;
        for (auto frame = measured.firstFrame + 1; frame < measured.firstFrame + measured.frames; ++frame) passMs.push_back(std::chrono::duration<double, std::milli>(ready[frame] - ready[frame - 1]).count());
        char entry[640];
        std::snprintf(entry, sizeof(entry), "%s{\"replay_s\":%.3f,\"frames\":%zu,\"p50\":%.3f,\"pace_timeouts\":%llu,\"synthesized\":%llu,\"rewritten_bytes\":%llu,\"rewritten_owned_bytes\":%llu,\"compared_bytes\":%llu,\"flushed_bytes\":%llu,\"range_bytes\":%llu,\"reset_ms\":%.1f,\"verify_ms\":%.1f,\"reset_workers\":%zu,\"retired_color\":%llu,\"retired_depth_owners\":%llu,\"retired_depth_surfaces\":%llu,\"discarded_depth_planes\":%llu", passList.empty() ? "" : ",", measured.seconds, measured.frames,
                      percentile(passMs, 0.5), static_cast<unsigned long long>(measured.paceTimeouts), static_cast<unsigned long long>(measured.synthesized), static_cast<unsigned long long>(measured.rewrittenBytes), static_cast<unsigned long long>(measured.rewrittenOwnedBytes), static_cast<unsigned long long>(measured.comparedBytes), static_cast<unsigned long long>(measured.flushedBytes), static_cast<unsigned long long>(measured.rangeBytes), measured.resetSeconds * 1000.0, measured.verifySeconds * 1000.0, measured.resetWorkers,
                      static_cast<unsigned long long>(measured.retired.color), static_cast<unsigned long long>(measured.retired.depthOwners), static_cast<unsigned long long>(measured.retired.depthSurfaces), static_cast<unsigned long long>(measured.retired.depthPlanes));
        passList += entry;
        passList += workJson(measured.work);
        passList += drawProfileJson(measured.drawProfile);
        passList += '}';
        if (index < firstMeasured) continue;
        for (const auto value : passMs) frameList += (frameList.empty() ? "" : ",") + std::to_string(static_cast<long long>(value));
        frameMs.insert(frameMs.end(), passMs.begin(), passMs.end());
        seconds += measured.seconds;
        frames += measured.frames;
    }
    const auto slowest = frameMs.empty() ? 0.0 : *std::max_element(frameMs.begin(), frameMs.end());
    std::printf("{\"frames\":%zu,\"replay_s\":%.3f,\"fps\":%.3f,\"frame_ms\":{\"p50\":%.3f,\"p90\":%.3f,\"max\":%.3f,\"each\":[%s]},\"passes\":[%s],\"kept_reservations\":%llu,\"submits\":%llu,\"delta_mib\":%.1f,\"kept_words\":%llu,\"park_restores\":%llu,\"pace_timeouts\":%llu,\"pace_wait_s\":%.3f,\"stale_registrations\":%llu,\"failed_registrations\":%llu,\"skipped_mib\":%.1f,\"skipped_bytes\":%llu,\"threads\":%zu,\"released_waits\":%llu,\"of_them_from_earlier_writes\":%llu,\"of_them_synthesized\":%llu,\"unfinished\":%llu,\"frames_compared\":%zu,\"pixels_identical\":%.6f,\"max_channel_diff\":%d,\"load_s\":%.3f,\"journal_s\":%.3f%s}\n",
                frames, seconds, seconds > 0 ? static_cast<double>(frames) / seconds : 0.0, percentile(frameMs, 0.5), percentile(frameMs, 0.9), slowest, frameList.c_str(), passList.c_str(),
                static_cast<unsigned long long>(replay.keptReservations.load()),
                static_cast<unsigned long long>(replay.submits.load()), static_cast<double>(replay.deltaBytes.load()) / (1024.0 * 1024.0), static_cast<unsigned long long>(replay.keptWords.load()), static_cast<unsigned long long>(replay.parkRestores.load()), static_cast<unsigned long long>(replay.paceTimeouts.load()),
                replay.paceWaitedSeconds(), static_cast<unsigned long long>(replay.staleRegistrations.load()), static_cast<unsigned long long>(replay.failedRegistrations.load()),
                static_cast<double>(replay.skipped.bytes) / (1024.0 * 1024.0), static_cast<unsigned long long>(replay.skipped.bytes), replay.threads, static_cast<unsigned long long>(replay.earlyReleases.load()), static_cast<unsigned long long>(replay.lateReleases.load()),
                static_cast<unsigned long long>(replay.syntheticReleases.load()),
                static_cast<unsigned long long>(replay.unfinished), check.compared, check.identical, check.maxDifference, std::chrono::duration<double>(loaded - loadStart).count(), journalSeconds, recorded.c_str());
    std::fflush(stdout);
    AgcDriver::ReportNanSpeculationCounters("replay");
    return replay.unfinished == 0 ? 0 : 3;
}

struct ColdDriverCacheGuard {
    std::filesystem::path dir;
    void Cleanup() noexcept {
        if (dir.empty()) return;
        std::error_code ignored;
        std::filesystem::remove_all(dir, ignored);
        dir.clear();
    }
    ~ColdDriverCacheGuard() { Cleanup(); }
};

void configureEnvironment(const Options& options, ColdDriverCacheGuard& coldDriverCache) {
    std::string cachePath;
    if (options.coldPipelines) {
        std::error_code ec;
        const auto base = std::filesystem::temp_directory_path(ec);
        if (!ec) {
            const auto stamp = static_cast<unsigned long long>(
                std::chrono::steady_clock::now().time_since_epoch().count());
            const auto tag = static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(&options));
            const auto dir = base / ("anyps5-cold-gl-" + std::to_string(stamp) + "-" + std::to_string(tag));
            if (std::filesystem::create_directories(dir, ec)) {
                coldDriverCache.dir = dir;
                cachePath = dir.string();
            }
        }
    }
#ifdef _WIN32
    _putenv_s("APS5_FRAME_CAPTURE", "");
    if (!options.gpuPasses.empty()) {
        _putenv_s("APS5_PIPELINED_DRAWS", "0");
        _putenv_s("APS5_ASYNC_DRAW_COMPILE", "");
        _putenv_s("APS5_ASYNC_PIPELINE_WORDS", "");
    }
    _putenv_s("APS5_HEADLESS_PIPELINE_CACHE", options.coldPipelines ? "" : "1");
    if (options.coldPipelines) {
        _putenv_s("__GL_SHADER_DISK_CACHE", "0");
        if (!cachePath.empty()) _putenv_s("__GL_SHADER_DISK_CACHE_PATH", cachePath.c_str());
    }
#else
    unsetenv("APS5_FRAME_CAPTURE");
    if (!options.gpuPasses.empty()) {
        setenv("APS5_PIPELINED_DRAWS", "0", 1);
        unsetenv("APS5_ASYNC_DRAW_COMPILE");
        unsetenv("APS5_ASYNC_PIPELINE_WORDS");
    }
    if (options.coldPipelines) {
        unsetenv("APS5_HEADLESS_PIPELINE_CACHE");
        setenv("__GL_SHADER_DISK_CACHE", "0", 1);
        if (!cachePath.empty()) setenv("__GL_SHADER_DISK_CACHE_PATH", cachePath.c_str(), 1);
    } else {
        setenv("APS5_HEADLESS_PIPELINE_CACHE", "1", 1);
    }
#endif
}

}

int main(int argc, char** argv) {
#ifdef _WIN32
    int wideCount = 0;
    wchar_t** wide = CommandLineToArgvW(GetCommandLineW(), &wideCount);
    if (wide == nullptr) return usage();
    const std::vector<std::filesystem::path> paths(wide, wide + wideCount);
    LocalFree(wide);
#else
    const std::vector<std::filesystem::path> paths(argv, argv + argc);
#endif
    std::vector<std::string> arguments;
    for (const auto& path : paths) {
        std::string argument;
        for (const auto unit : path.native()) argument.push_back(static_cast<unsigned>(unit) < 0x80 ? static_cast<char>(unit) : '\x7f');
        arguments.push_back(std::move(argument));
    }
    const int count = static_cast<int>(arguments.size());
    Options options;
    if (const char* fault = std::getenv("APS5_REPLAY_RESET_FAULT_FOR_TEST"); fault != nullptr) options.resetFault = std::string_view(fault) == "owners" ? ResetFault::KeepOwners : std::string_view(fault) == "bytes" ? ResetFault::WrongByte : std::string_view(fault) == "omit" ? ResetFault::OmitOwners : std::string_view(fault) == "remap" ? ResetFault::Remap : ResetFault::None;
    for (int index = 1; index < count; ++index) {
        const std::string_view argument = arguments[index];
        if (argument == "--no-pace") options.pace = false;
        else if (argument == "--no-release") options.release = false;
        else if (argument == "--no-synthesize") options.synthesize = false;
        else if (argument == "--pace-timeout-ms" && index + 1 < count) options.paceTimeout = std::chrono::milliseconds(std::strtoll(arguments[++index].c_str(), nullptr, 10));
        else if (argument == "--busy-timeout-ms" && index + 1 < count) options.busyTimeout = std::chrono::milliseconds(std::strtoll(arguments[++index].c_str(), nullptr, 10));
        else if (argument == "--release-after-ms" && index + 1 < count) options.releaseAfter = std::chrono::milliseconds(std::strtoll(arguments[++index].c_str(), nullptr, 10));
        else if (argument == "--strict") options.strict = true;
        else if (argument == "--verify-reset") options.verifyReset = true;
        else if (argument == "--repeat" && index + 1 < count) options.repeat = std::max<std::size_t>(1, std::strtoull(arguments[++index].c_str(), nullptr, 10));
        else if (argument == "--shaders") options.shaders = true;
        else if (argument == "--shader-code" && index + 1 < count) {
            options.shaders = true;
            options.shaderCode = paths[++index];
        }
        else if (argument == "--submits" && index + 1 < count) {
            const std::string_view value = arguments[++index];
            const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), options.submits);
            if (error != std::errc{} || end != value.data() + value.size() || options.submits == 0) return usage();
        } else if (argument == "--trace-serials") options.traceSerials = true;
        else if (argument == "--cold-pipelines") options.coldPipelines = true;
        else if (argument == "--gpu-time") options.gpuTime = true;
        else if (argument == "--dump" && index + 1 < count) options.dumps.push_back(parseDump(paths[++index]));
        else if (argument == "--frames" && index + 1 < count) options.frames = paths[++index];
        else if (argument == "--gpu-passes" && index + 1 < count) options.gpuPasses = paths[++index];
        else if (argument == "--pass-bytes" && index + 1 < count) options.passBytes = paths[++index];
        else if (argument == "--against" && index + 1 < count) options.against = paths[++index];
        else if (!argument.starts_with("-") && options.directory.empty()) options.directory = paths[index];
        else return usage();
    }
    if (options.directory.empty()) return usage();
    if (!options.gpuPasses.empty() && (options.repeat != 1 || !options.pace)) return usage();
    if (options.gpuPasses.empty() && (!options.passBytes.empty() || !options.against.empty())) return usage();
    if (!options.passBytes.empty() && !options.against.empty()) return usage();
    int code = 2;
    const bool listing = options.shaders || options.submits != 0;
    ColdDriverCacheGuard coldDriverCache;
    try {
        configureEnvironment(options, coldDriverCache);
        code = options.shaders ? listShaders(options) : options.submits != 0 ? listSubmits(options) : run(options);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "agc_frame_replay: %s\n", error.what());
    }
    if (!listing && code == 0) {
        try {
            AgcDriverShutdown_nid_postfix();
        } catch (const std::exception& error) {
            std::fprintf(stderr, "agc_frame_replay: %s\n", error.what());
            code = 2;
        }
        coldDriverCache.Cleanup();
        if (code == 0) {
            LibcRunReportFinishExit_nid_no_patch(code);
            return 0;
        }
    }
    coldDriverCache.Cleanup();
    std::fflush(stdout);
    std::fflush(stderr);
    LibcTerminate_nid_no_patch(code);
}
