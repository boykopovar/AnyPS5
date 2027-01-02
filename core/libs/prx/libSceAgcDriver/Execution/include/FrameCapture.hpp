#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_FRAMECAPTURE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_FRAMECAPTURE_HPP

#include "SceShaders.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace AgcDriver {

enum class FrameCallKind : std::uint32_t {
    RegisterShader = 1,
    ResolveShaderAbi,
    ResolveGraphicsAbi,
    ResolveGraphicsStagesAbi,
    RegisterVideoOutput,
    SetTessellationFactorRing,
    Submit,
    Flip,
    ReserveEopFlip,
    Suspend,
    Memory,
    FrameStart,
    End,
    DisplayBuffer,
    UnregisterVideoOutput,
};

struct FrameCall {
    FrameCallKind kind = FrameCallKind::End;
    std::uint64_t ordinal = 0;
    std::uint64_t timeNs = 0;
    std::uint64_t thread = 0;
    std::uint64_t accepted = 0;
    std::uint64_t completed = 0;
    std::uint32_t queue = 0;
    std::uint32_t flags = 0;
    bool cpuFlip = false;
    std::uint64_t address = 0;
    std::uint64_t size = 0;
    std::vector<std::uint64_t> values;
    std::vector<ShaderRegister> context;
    std::vector<ShaderRegister> primitive;
};

enum class FrameMemoryKind : std::uint32_t { Range = 1, Snapshot, Delta, Reference };

enum class FrameRangeKind : std::uint32_t { Watched = 1, Unwatched, Section, Alias, File, Host, DirectAlias };

class FrameAliasViews {
public:
    void Add(std::uint64_t address, std::uint64_t bytes, std::uint64_t canonical) {
        if (views.emplace(address, View{address + bytes, canonical}).second) {
            auto& group = groups[canonical];
            group.end = canonical + bytes;
            group.addresses.push_back(address);
        }
    }

    std::uint64_t Address(std::uint64_t address) const {
        const auto next = views.upper_bound(address);
        if (next != views.begin()) {
            const auto view = std::prev(next);
            if (address < view->second.end) return view->second.canonical + (address - view->first);
        }
        return address;
    }

    bool Covers(std::uint64_t address, std::uint64_t bytes) const {
        const auto next = views.upper_bound(address);
        if (next == views.begin()) return false;
        const auto end = std::prev(next)->second.end;
        return address < end && bytes <= end - address;
    }

    template <typename Visit>
    void ForEach(std::uint64_t address, std::uint64_t bytes, Visit&& visit) const {
        const auto end = address + bytes;
        auto next = views.upper_bound(address);
        if (next != views.begin() && address < std::prev(next)->second.end) --next;
        for (auto begin = address; begin < end;) {
            if (next != views.end() && next->first <= begin) {
                const auto stop = std::min(end, next->second.end);
                visit(next->second.canonical + (begin - next->first), begin - address, stop - begin);
                begin = stop;
                ++next;
            } else {
                const auto stop = next == views.end() ? end : std::min(end, next->first);
                visit(begin, begin - address, stop - begin);
                begin = stop;
            }
        }
    }

    template <typename Visit>
    void ForEachView(std::uint64_t address, std::uint64_t bytes, Visit&& visit) const {
        ForEach(address, bytes, [&](auto canonical, auto offset, auto length) {
            auto group = groups.upper_bound(canonical);
            if (group == groups.begin() || canonical >= std::prev(group)->second.end) {
                visit(address + offset, length);
                return;
            }
            --group;
            for (const auto view : group->second.addresses) visit(view + (canonical - group->first), length);
        });
    }

private:
    struct View {
        std::uint64_t end;
        std::uint64_t canonical;
    };
    struct Group {
        std::uint64_t end = 0;
        std::vector<std::uint64_t> addresses;
    };
    std::map<std::uint64_t, View> views;
    std::map<std::uint64_t, Group> groups;
};

class FrameSnapshotPieces {
public:
    FrameSnapshotPieces(std::uint64_t address, std::uint64_t bytes) : next(address), end(address + bytes) {}

    template <typename Visit>
    void Add(std::uint64_t address, std::span<const std::byte> bytes, Visit&& visit) {
        const auto first = std::max(address, next);
        const auto stop = std::min(address + bytes.size(), end);
        if (first >= stop) return;
        const auto piece = bytes.subspan(first - address, stop - first);
        if (first != next) {
            ahead.try_emplace(first, piece.begin(), piece.end());
            return;
        }
        visit(piece);
        next = stop;
        for (auto held = ahead.begin(); held != ahead.end() && held->first == next; held = ahead.erase(held)) {
            visit(std::span<const std::byte>(held->second));
            next += held->second.size();
        }
    }

    bool Complete() const { return next == end; }

private:
    std::uint64_t next;
    std::uint64_t end;
    std::map<std::uint64_t, std::vector<std::byte>> ahead;
};

struct FrameRangeAccess {
    static constexpr std::uint32_t Readable = 1;
    static constexpr std::uint32_t Writable = 2;
    static constexpr std::uint32_t Gpu = 4;
    static constexpr std::uint32_t GpuWritable = 8;
    static constexpr std::uint32_t AliasWatched = 16;
    static constexpr std::uint32_t AliasUnread = 32;
};

struct FrameMemoryChunk {
    static constexpr std::uint32_t NoAccess = 0x01;

    FrameMemoryKind kind = FrameMemoryKind::Range;
    FrameRangeKind rangeKind = FrameRangeKind::Watched;
    std::uint32_t protection = 0;
    std::uint32_t access = 0;
    std::uint64_t group = 0;
    std::uint64_t completed = 0;
    std::uint64_t address = 0;
    std::uint64_t bytes = 0;
    std::uint64_t compressedBytes = 0;
    std::uint64_t offset = 0;

    bool IsAliasUnread() const {
        return kind == FrameMemoryKind::Range && (access & FrameRangeAccess::AliasUnread) != 0;
    }

    bool UnreadAtStart() const {
        constexpr std::uint32_t ExecuteOnly = 0x10;
        constexpr std::uint32_t Guarded = 0x100;
        const auto page = protection & 0xffu;
        return kind == FrameMemoryKind::Range && (page == NoAccess || page == ExecuteOnly || (protection & Guarded) != 0);
    }
};

class FrameCaptureWriter {
public:
    static constexpr std::string_view CallsName = "calls.bin";
    static constexpr std::string_view MemoryName = "memory.bin";
    static constexpr std::string_view HeaderName = "capture.json";
    static constexpr std::string_view CallsMagic = "aps5-frame-calls 6\n";
    static constexpr std::string_view CallsMagicV5 = "aps5-frame-calls 5\n";
    static constexpr std::string_view CallsMagicV2 = "aps5-frame-calls 2\n";
    static constexpr std::string_view CallsMagicV1 = "aps5-frame-calls 1\n";
    static constexpr std::string_view MemoryMagic = "aps5-frame-memory 2\n";
    static constexpr std::string_view MemoryMagicV1 = "aps5-frame-memory 1\n";
    static constexpr std::size_t BlockBytes = 64u * 1024u;
    static constexpr std::size_t ChunkBytes = 4u * 1024u * 1024u;
    static constexpr std::uint64_t CachedDeltaBytes = 512u * 1024u * 1024u;

    struct DeltaCosts {
        std::uint64_t compared = 0;
        std::uint64_t evicted = 0;
        double compareSeconds = 0;
    };

    static constexpr std::uint32_t CallsVersion = 6;

    explicit FrameCaptureWriter(const std::filesystem::path& directory, int level = 1, std::uint64_t cacheBudget = CachedDeltaBytes, std::uint32_t callsFormat = CallsVersion, bool stage = false);
    ~FrameCaptureWriter();
    FrameCaptureWriter(const FrameCaptureWriter&) = delete;
    FrameCaptureWriter& operator=(const FrameCaptureWriter&) = delete;

    void WriteCall(const FrameCall& call);
    std::streamoff WriteRange(std::uint64_t address, std::uint64_t bytes, FrameRangeKind kind, std::uint32_t protection, std::uint32_t access, std::streamoff replace = -1, std::uint64_t directOffset = 0);
    std::uint64_t WriteSnapshot(std::uint64_t address, std::span<const std::byte> bytes);
    void WriteDelta(std::uint64_t group, std::uint64_t completed, std::uint64_t address, std::span<const std::byte> bytes);
    void WriteReference(std::uint64_t index, std::uint64_t address, std::span<const std::byte> pixels);
    void Publish();
    void Finish(std::string_view header);

    std::uint64_t RawBytes() const;
    std::uint64_t StoredBytes() const;
    std::uint64_t SharedBytes() const;
    DeltaCosts Costs() const;
    const std::filesystem::path& Directory() const;

private:
    using DeltaKey = std::pair<std::uint64_t, std::uint64_t>;
    struct DeltaPayload {
        std::uint64_t offset = 0;
        std::uint64_t compressedBytes = 0;
        std::shared_ptr<const std::vector<std::byte>> bytes;
        std::list<DeltaKey>::iterator use;
    };

    std::uint64_t writeChunk(const FrameMemoryChunk& chunk, std::span<const std::byte> payload, std::uint64_t sharedOffset = 0);
    std::vector<std::byte> compress(std::span<const std::byte> bytes) const;
    void cacheDelta(const DeltaKey& key, std::uint64_t offset, std::uint64_t compressedBytes, std::shared_ptr<const std::vector<std::byte>> bytes);

    void removeStaging() noexcept;

    std::filesystem::path directory;
    std::filesystem::path staging;
    int level;
    bool createdDirectory = false;
    mutable std::mutex mutex;
    std::ofstream calls;
    std::ofstream memory;
    std::uint64_t rawBytes = 0;
    std::uint64_t storedBytes = 0;
    std::uint64_t sharedBytes = 0;
    std::uint64_t cacheBudget = CachedDeltaBytes;
    std::uint64_t cachedBytes = 0;
    DeltaCosts costs;
    std::uint64_t memoryOffset = 0;
    std::map<DeltaKey, DeltaPayload> deltaPayloads;
    std::list<DeltaKey> deltaUses;
    bool finished = false;
};

class FrameCaptureReader {
public:
    explicit FrameCaptureReader(const std::filesystem::path& directory);
    ~FrameCaptureReader();

    const std::vector<FrameCall>& Calls() const;
    const std::vector<FrameMemoryChunk>& Chunks() const;
    const std::string& Header() const;
    std::uint32_t Version() const;
    bool Truncated() const;
    void Read(const FrameMemoryChunk& chunk, std::span<std::byte> destination) const;
    std::vector<std::byte> Read(const FrameMemoryChunk& chunk) const;

private:
    struct Stream;

    std::unique_ptr<Stream> takeStream() const;
    void returnStream(std::unique_ptr<Stream> stream) const;

    std::filesystem::path memoryPath;
    mutable std::mutex streamMutex;
    mutable std::vector<std::unique_ptr<Stream>> streams;
    std::vector<FrameCall> calls;
    std::vector<FrameMemoryChunk> chunks;
    std::string header;
    std::uint32_t version = FrameCaptureWriter::CallsVersion;
    bool truncated = false;
};

std::string_view FrameCallName(FrameCallKind kind);
bool AllZero(std::span<const std::byte> bytes);
using GuestRead = void (*)(std::uint64_t address, std::span<std::byte> destination);
std::uint64_t ReadAroundRanges(std::uint64_t address, std::span<std::byte> bytes, std::span<const std::pair<std::uint64_t, std::uint64_t>> skipped, GuestRead read);

}

#endif
