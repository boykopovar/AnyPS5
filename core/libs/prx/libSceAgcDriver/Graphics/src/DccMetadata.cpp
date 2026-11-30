#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "RdnaDecoder/include/RdnaDecoder/RdnaDescriptorFormat.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {
namespace {

constexpr std::uint64_t KeyBytes = 256;

// Whether every key in [keys, keys + count) equals `first`. Eight keys per compare: the scan runs
// on every texture and storage validation, and an all-0xff (uncompressed) surface's keys are read
// to the end each time (132 KiB for a 4K RGBA8 target). APS5_NO_DCC_WORD_SCAN=1 restores the byte loop.
bool AllKeysEqual(const std::uint8_t* keys, std::size_t count, std::uint8_t first) {
    static const bool byteScan = std::getenv("APS5_NO_DCC_WORD_SCAN") != nullptr;
    if (byteScan) return std::all_of(keys, keys + count, [&](std::uint8_t key) { return key == first; });
    const std::uint64_t pattern = 0x0101010101010101ull * first;
    std::size_t i = 0;
    for (; i + 8 <= count; i += 8) {
        std::uint64_t word;
        std::memcpy(&word, keys + i, sizeof(word));
        if (word != pattern) return false;
    }
    for (; i < count; ++i) {
        if (keys[i] != first) return false;
    }
    return true;
}

DccKeys ByteKeys(std::uint8_t key) {
    switch (key) {
        case 0x00: return DccKeys::Clear0000;
        case 0x40: return DccKeys::Clear0001;
        case 0x80: return DccKeys::Clear1110;
        case 0xc0: return DccKeys::Clear1111;
        case 0x20: return DccKeys::ClearRegister;
        case 0x10: return DccKeys::ClearSingle;
        case 0xff: return DccKeys::Uncompressed;
        default: return DccKeys::Mixed;
    }
}

void ExpandSingleBlocks(std::span<std::byte> bytes, std::size_t elementBytes) {
    for (std::size_t block = 0; block < bytes.size(); block += KeyBytes) {
        const auto blockBytes = std::min<std::size_t>(KeyBytes, bytes.size() - block);
        auto* first = bytes.data() + block;
        for (auto filled = std::min(elementBytes, blockBytes); filled < blockBytes; filled *= 2) std::memcpy(first + filled, first, std::min(filled, blockBytes - filled));
    }
}

// APS5_PROFILE_DRAW: key scans, their bytes and time, printed as [dcc] every 10 s, with the hits of
// the GPU-store memo below and the "uncompressed" key stores by where they were made. Flush syncs
// stay 0 (no key read syncs the recorder); the field is kept so the line's shape does not change.
struct ScanProfile {
    std::atomic<std::uint64_t> scans{0};
    std::atomic<std::uint64_t> bytes{0};
    std::atomic<std::uint64_t> nanoseconds{0};
    std::atomic<std::uint64_t> memoHits{0};
    std::atomic<std::uint64_t> flushSyncs{0};
    std::atomic<std::uint64_t> gpuStores{0};
    // GPU stores whose range had a 4-byte unaligned head or tail (copied instead of filled).
    std::atomic<std::uint64_t> gpuSplitStores{0};
    std::atomic<std::uint64_t> cpuStores{0};
    std::atomic<std::int64_t> lastReport{0};
};

ScanProfile& Scans() {
    static ScanProfile profile;
    return profile;
}

// ProvedClearKeys outcomes, counted with or without profiling (the tests read them).
struct ProofCounters {
    std::atomic<std::uint64_t> proved{0};
    std::atomic<std::uint64_t> scanned{0};
    std::atomic<std::uint64_t> unstable{0};
    std::atomic<std::uint64_t> rangeProved{0};
    std::atomic<std::uint64_t> rangeScanned{0};
};

ProofCounters& Proofs() {
    static ProofCounters counters;
    return counters;
}

bool ScanProfileEnabled() {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    return profile;
}

void ReportScans(std::chrono::steady_clock::time_point now) {
    auto& profile = Scans();
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    auto last = profile.lastReport.load();
    // The first event starts the period rather than reporting an empty one.
    if (last == 0) {
        profile.lastReport.compare_exchange_strong(last, nowMs);
        return;
    }
    if (nowMs - last < 10000 || !profile.lastReport.compare_exchange_strong(last, nowMs)) return;
    const auto& proofs = Proofs();
    AgcDriver::ProfilePrint_nid_no_patch("[dcc] %llu scans, %.1f MiB scanned, %llu memo hits, %llu flush syncs, %.1f ms; uncompressed keys stored: %llu on the GPU (%llu with an unaligned head or tail), %llu on the CPU; key proofs: %llu proved, %llu scanned, %llu unstable\n", static_cast<unsigned long long>(profile.scans.load()), profile.bytes.load() / 1048576.0, static_cast<unsigned long long>(profile.memoHits.load()), static_cast<unsigned long long>(profile.flushSyncs.load()), profile.nanoseconds.load() / 1e6, static_cast<unsigned long long>(profile.gpuStores.load()), static_cast<unsigned long long>(profile.gpuSplitStores.load()), static_cast<unsigned long long>(profile.cpuStores.load()), static_cast<unsigned long long>(proofs.proved.load()), static_cast<unsigned long long>(proofs.scanned.load()), static_cast<unsigned long long>(proofs.unstable.load()));
}

void CountScan(std::size_t bytes, std::chrono::steady_clock::time_point start) {
    auto& profile = Scans();
    const auto now = std::chrono::steady_clock::now();
    profile.scans.fetch_add(1, std::memory_order_relaxed);
    profile.bytes.fetch_add(bytes, std::memory_order_relaxed);
    profile.nanoseconds.fetch_add(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now - start).count()), std::memory_order_relaxed);
    ReportScans(now);
}

void CountStore(std::atomic<std::uint64_t>& counter) {
    if (!ScanProfileEnabled()) return;
    counter.fetch_add(1, std::memory_order_relaxed);
    ReportScans(std::chrono::steady_clock::now());
}

// "Uncompressed" keys the driver stored on the GPU (MarkDccUncompressed's recorded fill) whose batch
// may not have run yet: the bytes ReadDccKeys scans would still show the keys from before the store
// (a fast-clear code), and a storage image whose write-back made the store would be re-uploaded as
// cleared. While recorded work that writes the range is still running, the range reads as
// uncompressed from here; the bytes are trusted again only once the newest recorded writer of the
// range has signaled its fence (batches of the recorder's queue finish in order, so the fill and
// every writer up to that one have landed and the bytes are final, whichever batch wrote last).
// Dropping an entry on a later batch's serial alone would not do: until the fill's batch runs the
// bytes PREDATE the fill (the previous clear code), and a later writer that is not a same-code clear
// (a decompress kernel, a partial key write, a false overlap from an unrelated V#) would make the
// next Refresh compare that stale code against the uploaded keys. The lookup runs with or without
// GuestMemory::GpuMutex (a resource build's stage A reads keys unlocked, its stage B re-reads them
// under the lock): unlocked it can only ask the lock-free snapshot whether the range is written at
// all. Entries belong to one recorder: when the active recorder changes (device replacement; a new
// recorder can reuse the old one's address) they are all dropped. Its mutex is a leaf (nothing is
// taken under it).
struct GpuKeyStore {
    std::uint64_t begin;
    std::uint64_t end;
    DccKeys keys = DccKeys::Uncompressed;
    std::uint64_t note = 0;
};

struct KeyStoreMemo {
    AgcDriver::Mutex mutex;
    std::vector<GpuKeyStore> entries;
    const Recorder* recorder = nullptr;
};

KeyStoreMemo& Memo() {
    static KeyStoreMemo memo;
    return memo;
}

// Under memo.mutex: the active recorder, with the entries of any other recorder dropped.
Recorder* MemoRecorder(KeyStoreMemo& memo) {
    auto* active = Recorder::Active();
    if (active != memo.recorder) {
        memo.entries.clear();
        memo.recorder = active;
    }
    return active;
}

void ForgetStores(std::uint64_t begin, std::uint64_t end) {
    auto& memo = Memo();
    std::lock_guard lock(memo.mutex);
    std::erase_if(memo.entries, [&](const GpuKeyStore& store) { return begin < store.end && store.begin < end; });
}

std::optional<DccKeys> MemoizedKeys(std::uint64_t begin, std::uint64_t end) {
    auto& memo = Memo();
    std::lock_guard lock(memo.mutex);
    auto* recorder = MemoRecorder(memo);
    for (auto it = memo.entries.begin(); it != memo.entries.end(); ++it) {
        if (it->begin > begin || it->end < end) continue;
        const auto bytes = static_cast<std::size_t>(it->end - it->begin);
        bool pending = false;
        if (recorder != nullptr) {
            if (GuestMemory::GpuMutex().HeldByThisThread()) {
                // The open batch is never signaled (also with APS5_NO_SYNC_THROUGH, where the info
                // carries the open flag with the newest in-flight batch's fence state).
                const auto info = recorder->DescribePendingWrite(it->begin, bytes);
                pending = info.has_value() && !info->signaled;
            } else {
                pending = Recorder::SnapshotWriteOverlaps(it->begin, bytes);
            }
        }
        if (!pending) {
            memo.entries.erase(it);
            return std::nullopt;
        }
        if (ScanProfileEnabled()) Scans().memoHits.fetch_add(1, std::memory_order_relaxed);
        return it->keys;
    }
    return std::nullopt;
}

// Debug aid (APS5_TRACE_DCC_KEYS=1): every uncompressed key store, with the packet that made it.
void TraceKeyStore(const char* path, std::uint64_t begin, std::size_t count) {
    static const bool trace = std::getenv("APS5_TRACE_DCC_KEYS") != nullptr;
    if (!trace) return;
    const auto packet = GuestMemory::CurrentPacket();
    std::fprintf(stderr, "[dcc-keys] uncompressed keys stored on the %s: 0x%llx+0x%zx (packet 0x%x queue 0x%x)\n", path, static_cast<unsigned long long>(begin), count, packet.opcode, packet.queue);
}

// The 0xff keys as a fill recorded into the active recorder's open batch, into the range's host
// import (the WriteLabelOnGpu / FillBuffer pattern): ordered behind every earlier recorded read or
// write of the range (the title's DCC clear or decompress kernel storing keys through a V#, which the
// CPU store had to wait for) and visible to the work recorded after it and to the host. vkCmdFillBuffer
// needs a 4-byte aligned offset and size; an unaligned head or tail is copied from a kept 4-byte
// buffer of 0xff instead. Under GuestMemory::GpuMutex (it records). False when the keys cannot be
// stored this way (memory the GPU has no view of): the caller stores them on the CPU.
bool StoreUncompressedOnGpu(const Context& context, Recorder& recorder, std::uint64_t begin, std::size_t count) {
    const auto* import = HostImportFor(context, begin, count);
    if (import == nullptr) return false;
    const VkDeviceSize first = HostImportOffset(*import, begin);
    const VkDeviceSize last = first + count;
    const VkDeviceSize fillBegin = std::min((first + 3) & ~VkDeviceSize{3}, last);
    const VkDeviceSize fillEnd = std::max(last & ~VkDeviceSize{3}, fillBegin);
    // Everything that can throw (the seed's allocation, the batch's command buffer) comes before the
    // first recorded command: a fill left in the batch without its note and memo entry would be an
    // unordered write of the keys.
    std::shared_ptr<Buffer> seed;
    if (fillBegin > first || last > fillEnd) {
        seed = std::make_shared<Buffer>(context, 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        std::memset(seed->Bytes().data(), 0xff, seed->Bytes().size());
        CountStore(Scans().gpuSplitStores);
    }
    // A unit shadow's results in the key range's edge units reach the import before the fill
    // lands over part of them (the stamp below then makes those units stale).
    if (AnyShadowedOverlaps(begin, count)) PublishShadow(begin, count, PublishScope::PartialUnits, PublishReason::Keys);
    // Queued on the open batch and recorded with the batch's other key stores as one run (or before
    // a later command writing the keys; see Recorder::QueueKeyStore).
    recorder.QueueKeyStore(import->buffer, first, last, std::move(seed), begin, begin + count);
    recorder.NotePendingFill(begin, count, 0xff);
    GuestMemory::MarkWritten(begin, count);
    // After the note: an unlocked memo lookup drops an entry the snapshot does not cover yet. The
    // entry is kept only for the active recorder (the one the flush hook and the lookups consult).
    {
        auto& memo = Memo();
        std::lock_guard lock(memo.mutex);
        const auto end = begin + count;
        std::erase_if(memo.entries, [&](const GpuKeyStore& store) { return begin < store.end && store.begin < end; });
        if (MemoRecorder(memo) == &recorder) memo.entries.push_back({begin, end, DccKeys::Uncompressed, recorder.LastWriteNote(begin, count)});
    }
    CountStore(Scans().gpuStores);
    TraceKeyStore("gpu", begin, count);
    return true;
}

void StoreUncompressedOnCpu(std::uint64_t begin, std::size_t count) {
    TraceKeyStore("cpu", begin, count);
    // The write waits for recorded work over the range (the flush hook), so the bytes are current after.
    ForgetStores(begin, begin + count);
    const std::vector<std::byte> uncompressed(count, std::byte{0xff});
    GuestMemory::Write(begin, uncompressed);
    CountStore(Scans().cpuStores);
}

}

void NoteKeysFillOnGpu(std::uint64_t begin, std::size_t count, DccKeys keys) {
    static const bool disabled = std::getenv("APS5_NO_KEYS_FILL_MEMO") != nullptr;
    if (disabled || count == 0) return;
    auto& memo = Memo();
    std::lock_guard lock(memo.mutex);
    const auto end = begin + count;
    std::erase_if(memo.entries, [&](const GpuKeyStore& store) { return begin < store.end && store.begin < end; });
    auto* recorder = MemoRecorder(memo);
    if (recorder != nullptr) memo.entries.push_back({begin, end, keys, GuestMemory::GpuMutex().HeldByThisThread() ? recorder->LastWriteNote(begin, count) : 0});
}

namespace {

struct LandedKeys {
    int value = -1;
    bool mixed = false;
    bool unknown = false;
};

LandedKeys KeysAfterPendingWrites(const Recorder& recorder, std::uint64_t begin, std::size_t count) {
    auto writes = recorder.PendingWritesOver(begin, count);
    std::sort(writes.begin(), writes.end(), [](const Recorder::PendingWrite& a, const Recorder::PendingWrite& b) { return a.note > b.note; });
    std::vector<std::pair<std::uint64_t, std::uint64_t>> unwritten{{begin, begin + count}};
    LandedKeys landed;
    const auto see = [&](int key) {
        if (landed.value < 0) landed.value = key;
        else if (landed.value != key) landed.mixed = true;
    };
    for (const auto& write : writes) {
        if (landed.mixed || unwritten.empty()) break;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> rest;
        bool covered = false;
        for (const auto& [from, to] : unwritten) {
            if (write.end <= from || to <= write.begin) {
                rest.emplace_back(from, to);
                continue;
            }
            covered = true;
            if (write.value < 0 && write.word >= 0) {
                const auto first = std::max(from, write.begin);
                const auto last = std::min(std::min(to, write.end), first + 4u);
                for (auto byte = first; byte < last; ++byte) see(static_cast<int>((static_cast<std::uint64_t>(write.word) >> (8u * ((byte - write.begin) % 4u))) & 0xffu));
            }
            if (from < write.begin) rest.emplace_back(from, write.begin);
            if (write.end < to) rest.emplace_back(write.end, to);
        }
        unwritten = std::move(rest);
        if (!covered) continue;
        if (write.value >= 0) see(write.value);
        else if (write.word < 0) landed.unknown = true;
    }
    for (const auto& [from, to] : unwritten) {
        if (landed.mixed) break;
        const auto* keys = reinterpret_cast<const std::uint8_t*>(from);
        if (AllKeysEqual(keys + 1, static_cast<std::size_t>(to - from) - 1, keys[0])) see(keys[0]);
        else landed.mixed = true;
    }
    return landed;
}

std::optional<DccKeys> PendingStoreKeys(Recorder& recorder, std::uint64_t begin, std::size_t count) {
    const auto end = begin + count;
    std::uint64_t note = 0;
    DccKeys keys = DccKeys::Mixed;
    {
        auto& memo = Memo();
        std::lock_guard lock(memo.mutex);
        if (MemoRecorder(memo) != &recorder) return std::nullopt;
        for (const auto& store : memo.entries) {
            if (store.note == 0 || store.begin > begin || store.end < end) continue;
            note = store.note;
            keys = store.keys;
            break;
        }
    }
    if (AnyShadowedOverlaps(begin, count)) {
        PublishShadow(begin, count, PublishScope::Whole, PublishReason::Keys);
        if (AnyShadowedOverlaps(begin, count)) return std::nullopt;
    }
    if (note != 0 && recorder.NewestWriteNote(begin, count) == note) return keys;
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(begin), count)) return std::nullopt;
    const auto landed = KeysAfterPendingWrites(recorder, begin, count);
    if (landed.mixed) return DccKeys::Mixed;
    if (landed.unknown || landed.value < 0) return std::nullopt;
    return ByteKeys(static_cast<std::uint8_t>(landed.value));
}

// Whether the keys already read as uncompressed: scans the same bytes as ReadDccKeys, so it counts
// as a scan too.
bool AlreadyUncompressed(std::uint64_t metaAddress, std::size_t count) {
    const auto* keys = reinterpret_cast<const std::uint8_t*>(metaAddress);
    const auto start = ScanProfileEnabled() ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const bool uncompressed = AllKeysEqual(keys, count, 0xff);
    if (ScanProfileEnabled()) CountScan(count, start);
    return uncompressed;
}

bool CpuKeysOnly() {
    static const bool cpuKeys = std::getenv("APS5_CPU_DCC_KEYS") != nullptr;
    return cpuKeys;
}

enum class Kind { Unorm, Snorm, Uint, Sint, Float };

struct Layout {
    std::uint32_t channels;
    std::uint32_t bits[4];
    Kind kind;
};

bool LayoutFor(VkFormat format, Layout& layout) {
    switch (format) {
        case VK_FORMAT_R8_UNORM: case VK_FORMAT_R8_SRGB: layout = {1, {8}, Kind::Unorm}; return true;
        case VK_FORMAT_R8_UINT: layout = {1, {8}, Kind::Uint}; return true;
        case VK_FORMAT_R16_UNORM: layout = {1, {16}, Kind::Unorm}; return true;
        case VK_FORMAT_R16_SNORM: layout = {1, {16}, Kind::Snorm}; return true;
        case VK_FORMAT_R16_UINT: layout = {1, {16}, Kind::Uint}; return true;
        case VK_FORMAT_R16_SINT: layout = {1, {16}, Kind::Sint}; return true;
        case VK_FORMAT_R16_SFLOAT: layout = {1, {16}, Kind::Float}; return true;
        case VK_FORMAT_R8G8_UNORM: case VK_FORMAT_R8G8_SRGB: layout = {2, {8, 8}, Kind::Unorm}; return true;
        case VK_FORMAT_R8G8_SNORM: layout = {2, {8, 8}, Kind::Snorm}; return true;
        case VK_FORMAT_R8G8_UINT: layout = {2, {8, 8}, Kind::Uint}; return true;
        case VK_FORMAT_R8G8_SINT: layout = {2, {8, 8}, Kind::Sint}; return true;
        case VK_FORMAT_R32_UINT: layout = {1, {32}, Kind::Uint}; return true;
        case VK_FORMAT_R32_SINT: layout = {1, {32}, Kind::Sint}; return true;
        case VK_FORMAT_R32_SFLOAT: layout = {1, {32}, Kind::Float}; return true;
        case VK_FORMAT_R16G16_UNORM: layout = {2, {16, 16}, Kind::Unorm}; return true;
        case VK_FORMAT_R16G16_SNORM: layout = {2, {16, 16}, Kind::Snorm}; return true;
        case VK_FORMAT_R16G16_UINT: layout = {2, {16, 16}, Kind::Uint}; return true;
        case VK_FORMAT_R16G16_SINT: layout = {2, {16, 16}, Kind::Sint}; return true;
        case VK_FORMAT_R16G16_SFLOAT: layout = {2, {16, 16}, Kind::Float}; return true;
        case VK_FORMAT_B10G11R11_UFLOAT_PACK32: layout = {3, {11, 11, 10}, Kind::Float}; return true;
        case VK_FORMAT_A2B10G10R10_UNORM_PACK32: case VK_FORMAT_A2R10G10B10_UNORM_PACK32: layout = {4, {10, 10, 10, 2}, Kind::Unorm}; return true;
        case VK_FORMAT_A2B10G10R10_UINT_PACK32: layout = {4, {10, 10, 10, 2}, Kind::Uint}; return true;
        case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_R8G8B8A8_SRGB: case VK_FORMAT_B8G8R8A8_UNORM: case VK_FORMAT_B8G8R8A8_SRGB: layout = {4, {8, 8, 8, 8}, Kind::Unorm}; return true;
        case VK_FORMAT_R8G8B8A8_SNORM: layout = {4, {8, 8, 8, 8}, Kind::Snorm}; return true;
        case VK_FORMAT_R8G8B8A8_UINT: layout = {4, {8, 8, 8, 8}, Kind::Uint}; return true;
        case VK_FORMAT_R8G8B8A8_SINT: layout = {4, {8, 8, 8, 8}, Kind::Sint}; return true;
        case VK_FORMAT_R32G32_UINT: layout = {2, {32, 32}, Kind::Uint}; return true;
        case VK_FORMAT_R32G32_SINT: layout = {2, {32, 32}, Kind::Sint}; return true;
        case VK_FORMAT_R32G32_SFLOAT: layout = {2, {32, 32}, Kind::Float}; return true;
        case VK_FORMAT_R16G16B16A16_UNORM: layout = {4, {16, 16, 16, 16}, Kind::Unorm}; return true;
        case VK_FORMAT_R16G16B16A16_SNORM: layout = {4, {16, 16, 16, 16}, Kind::Snorm}; return true;
        case VK_FORMAT_R16G16B16A16_UINT: layout = {4, {16, 16, 16, 16}, Kind::Uint}; return true;
        case VK_FORMAT_R16G16B16A16_SINT: layout = {4, {16, 16, 16, 16}, Kind::Sint}; return true;
        case VK_FORMAT_R16G16B16A16_SFLOAT: layout = {4, {16, 16, 16, 16}, Kind::Float}; return true;
        case VK_FORMAT_R32G32B32A32_UINT: layout = {4, {32, 32, 32, 32}, Kind::Uint}; return true;
        case VK_FORMAT_R32G32B32A32_SINT: layout = {4, {32, 32, 32, 32}, Kind::Sint}; return true;
        case VK_FORMAT_R32G32B32A32_SFLOAT: layout = {4, {32, 32, 32, 32}, Kind::Float}; return true;
        default: return false;
    }
}

// "1" in a channel of this kind and width.
std::uint64_t One(Kind kind, std::uint32_t bits) {
    switch (kind) {
        case Kind::Unorm: case Kind::Uint: return bits >= 64 ? ~0ull : (1ull << bits) - 1u;
        case Kind::Snorm: case Kind::Sint: return (1ull << (bits - 1u)) - 1u;
        case Kind::Float:
            switch (bits) {
                case 10: return 0x1e0u;
                case 11: return 0x3c0u;
                case 16: return 0x3c00u;
                case 32: return 0x3f800000u;
                default: throw std::runtime_error("AGC graphics: DCC clear of a " + std::to_string(bits) + "-bit float channel is not implemented");
            }
    }
    return 0;
}

}

const char* DccKeysName(DccKeys keys) {
    switch (keys) {
        case DccKeys::Uncompressed: return "uncompressed";
        case DccKeys::Clear0000: return "0000";
        case DccKeys::Clear0001: return "0001";
        case DccKeys::Clear1110: return "1110";
        case DccKeys::Clear1111: return "1111";
        case DccKeys::ClearRegister: return "register";
        case DccKeys::ClearSingle: return "single";
        case DccKeys::Mixed: return "mixed";
        case DccKeys::Unreadable: return "unreadable";
    }
    return "?";
}

std::size_t DccKeyBytes(std::uint64_t surfaceBytes) {
    return static_cast<std::size_t>(surfaceBytes / KeyBytes);
}

std::size_t DccKeyCount(TextureTileMode tileMode, std::uint32_t elementBytes, std::uint32_t width, std::uint32_t height, std::uint64_t surfaceBytes) {
    const auto keys = DccKeyBytes(surfaceBytes);
    if (tileMode != TextureTileMode::kR64KBX || (elementBytes != 4 && elementBytes != 8)) return keys;
    // A 4096-key meta block covers 512x512 texels at 4 bytes and 512x256 at 8 bytes (measured on
    // hardware), so the console extent is the meta-block-rounded level. 1- and 2-byte formats do
    // not change DCC keys on the console and keep the one-key-per-256-bytes extent.
    return std::max(keys, DccMipKeySlice(width, height, elementBytes));
}

std::size_t DccKeyExtent(const GuestTextureResource& resource, std::uint64_t guestBytes) {
    const auto prefix = DccKeyBytes(guestBytes);
    if (resource.dccAddress == 0 || resource.width == 0 || resource.height == 0) return prefix;
    std::size_t extent = 0;
    for (const auto& slice : DccSlices(resource)) extent = std::max(extent, static_cast<std::size_t>(slice.keyOffset) + slice.keyCount);
    return std::max(extent, prefix);
}

std::size_t DccKeyWriteRange(const GuestTextureResource& resource, std::uint64_t guestBytes) {
    return DccSlices(resource).size() == 1 ? DccKeyBytes(guestBytes) : DccKeyExtent(resource, guestBytes);
}

std::size_t DccKeyCount(const GuestTextureResource& surface, std::uint64_t surfaceBytes) {
    const bool single = surface.mipCount == 1 && surface.baseArray == 0 && surface.depthOrLastArray == 0 && (surface.dimension == TextureDimension::k2D || surface.dimension == TextureDimension::k2DArray);
    if (!single || !surface.dccPipeAligned || surface.tileMode != TextureTileMode::kR64KBX) return DccKeyBytes(surfaceBytes);
    return DccKeyCount(surface.tileMode, BytesPerElement(surface.format), surface.width, surface.height, surfaceBytes);
}

std::size_t DccMipKeySlice(std::uint32_t width, std::uint32_t height, std::uint32_t elementBytes) {
    constexpr std::uint32_t MetaBlockEdge = 512;
    constexpr std::size_t MetaBlockKeys = 4096;
    const auto MetaBlockHeight = 1048576u / MetaBlockEdge / elementBytes;
    const auto pitch = (width + MetaBlockEdge - 1u) / MetaBlockEdge;
    const auto rows = (height + MetaBlockHeight - 1u) / MetaBlockHeight;
    return static_cast<std::size_t>(pitch) * rows * MetaBlockKeys;
}

std::optional<std::size_t> DccMipKeyOffset(std::uint32_t width, std::uint32_t height, std::uint32_t elementBytes, std::uint32_t mipCount, std::uint32_t firstTailLevel, std::uint32_t level) {
    if (level >= mipCount) return std::nullopt;
    if (level >= firstTailLevel) return std::size_t{0};
    const auto shiftCeil = [](std::uint32_t extent, std::uint32_t shift) { return std::max<std::uint32_t>((extent + (1u << shift) - 1u) >> shift, 1u); };
    std::size_t offset = firstTailLevel < mipCount ? 4096u : 0u;
    for (auto above = firstTailLevel; above-- > level + 1u;) offset += DccMipKeySlice(shiftCeil(width, above), shiftCeil(height, above), elementBytes);
    return offset;
}

namespace {

// ReadDccKeys, saying in `memoized` whether the answer came from the pending-store memo rather
// than the bytes.
DccKeys readDccKeys(std::uint64_t metaAddress, std::size_t count, bool& memoized) {
    memoized = false;
    if (metaAddress == 0 || count == 0 || !GuestMemory::Accessible(reinterpret_cast<const void*>(metaAddress), count)) return DccKeys::Unreadable;
    // A driver store still pending on the GPU is not in the bytes yet.
    if (const auto memo = MemoizedKeys(metaAddress, metaAddress + count)) {
        memoized = true;
        return *memo;
    }
    // Keys under a unit shadow's fresh results (metadata aliased with a surface): under the
    // device lock they are published and waited for; a build's unlocked stage answers "unstable"
    // so its stage B reads them under the lock.
    if (AnyShadowedOverlaps(metaAddress, count)) {
        if (!GuestMemory::GpuMutex().HeldByThisThread()) {
            memoized = true;
            return DccKeys::Mixed;
        }
        PublishShadow(metaAddress, count, PublishScope::Whole, PublishReason::Keys);
        if (auto* recorder = Recorder::Active(); recorder != nullptr && recorder->PendingWriteOverlaps(metaAddress, count)) {
            Recorder::CountSync(2);
            recorder->SyncThrough(metaAddress, count);
        }
    }
    const auto* keys = reinterpret_cast<const std::uint8_t*>(metaAddress);
    const auto first = keys[0];
    const auto start = ScanProfileEnabled() ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const bool uniform = AllKeysEqual(keys + 1, count - 1, first);
    if (ScanProfileEnabled()) CountScan(count, start);
    return uniform ? ByteKeys(first) : DccKeys::Mixed;
}

DccKeys currentDccKeys(std::uint64_t metaAddress, std::size_t count, bool& memoized);

std::optional<std::uint32_t> mixedClearPattern(VkFormat clearFormat, DccKeys keys, std::uint32_t elementBytes, bool alphaOnMsb) {
    if (elementBytes == 0 || elementBytes > 16 || (elementBytes & (elementBytes - 1)) != 0) return std::nullopt;
    std::array<std::byte, 16> elem{};
    if (!FillDccClear(clearFormat, keys, alphaOnMsb, std::span(elem.data(), elementBytes))) return std::nullopt;
    if (elementBytes <= 4) {
        std::array<std::byte, 4> wordBytes{};
        for (std::size_t i = 0; i < 4; i += elementBytes) std::memcpy(wordBytes.data() + i, elem.data(), elementBytes);
        std::uint32_t pattern = 0;
        std::memcpy(&pattern, wordBytes.data(), sizeof(pattern));
        return pattern;
    }
    for (std::size_t i = 4; i < elementBytes; i += 4) {
        if (std::memcmp(elem.data(), elem.data() + i, 4) != 0) return std::nullopt;
    }
    std::uint32_t pattern = 0;
    std::memcpy(&pattern, elem.data(), sizeof(pattern));
    return pattern;
}

void ReportMixedSliceOnce(const GuestTextureResource& resource, std::size_t sliceIndex, std::span<const std::uint8_t> keys) {
    static AgcDriver::Mutex mutex;
    static std::set<std::pair<std::uint64_t, std::uint64_t>> reported;
    std::lock_guard lock(mutex);
    if (!reported.insert({resource.baseAddress, resource.dccAddress}).second) return;
    std::array<std::uint64_t, 256> tally{};
    for (const auto key : keys) tally[key]++;
    std::string values;
    for (int byte = 0; byte < 256; ++byte) {
        if (tally[byte] == 0) continue;
        char piece[32];
        std::snprintf(piece, sizeof(piece), "%llu x 0x%02x", static_cast<unsigned long long>(tally[byte]), byte);
        if (!values.empty()) values += ", ";
        values += piece;
    }
    std::fprintf(stderr, "[gpu] texture 0x%llx (%ux%u format %u) DCC slice %zu has %s keys; its texels are read as stored\n", static_cast<unsigned long long>(resource.baseAddress), resource.width, resource.height, resource.format, sliceIndex, values.c_str());
}

bool FillableClear(std::uint8_t byte) {
    const auto keys = ByteKeys(byte);
    return keys == DccKeys::Clear0000 || keys == DccKeys::Clear0001 || keys == DccKeys::Clear1110 || keys == DccKeys::Clear1111;
}

// Whether the pending key writers, once they land, leave a servable mixed clear: one fillable
// clear code on some slices, the rest uncompressed (0xff), with at least one of each. Judged
// without landing them, so a fill that leaves any other mix stays pending behind an unanswered
// read. The single-mip rule matches the landed scan, which serves a stored slice only for a
// one-mip-level surface.
bool PendingMixedServable(const Recorder& recorder, const GuestTextureResource& resource) {
    if (resource.dccAddress == 0 || resource.mipCount != 1) return false;
    const auto slices = DccSlices(resource);
    if (slices.size() <= 1) return false;
    int clearCode = -1;
    bool sawUncompressed = false;
    for (const auto& slice : slices) {
        if (slice.keyCount == 0) continue;
        const auto landed = KeysAfterPendingWrites(recorder, resource.dccAddress + slice.keyOffset, slice.keyCount);
        if (landed.mixed || landed.unknown || landed.value < 0) return false;
        const auto key = static_cast<std::uint8_t>(landed.value);
        if (key == 0xff) {
            sawUncompressed = true;
        } else if (FillableClear(key)) {
            if (clearCode >= 0 && clearCode != key) return false;
            clearCode = key;
        } else {
            return false;
        }
    }
    return clearCode >= 0 && sawUncompressed;
}

std::optional<MixedKeyClear> MixedKeyClearSlices(const GuestTextureResource& resource, std::span<const DccSlice> slices, bool wholeOnly) {
    if (!MixedKeyClearEnabled() || resource.dccAddress == 0 || IsBlockCompressed(resource.format) || slices.empty()) return std::nullopt;
    const auto elementBytes = BytesPerElement(resource.format);
    std::optional<std::uint8_t> clearByte;
    bool sawUncompressed = false;
    std::vector<std::pair<std::size_t, std::size_t>> fillRuns;
    std::uint64_t hash = 14695981039346656037ull;
    const auto mix = [&](std::uint64_t value) {
        hash ^= value;
        hash *= 1099511628211ull;
    };
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::TextureRead);
    for (std::size_t sliceIndex = 0; sliceIndex < slices.size(); ++sliceIndex) {
        const auto& slice = slices[sliceIndex];
        const auto count = slice.keyCount;
        const auto meta = resource.dccAddress + slice.keyOffset;
        if (count == 0 || !GuestMemory::Accessible(reinterpret_cast<const void*>(meta), count)) return std::nullopt;
        std::vector<std::uint8_t> raw(count);
        GuestMemory::ReadCommitted(meta, std::as_writable_bytes(std::span(raw)));
        bool uniform = true;
        for (const auto key : raw) {
            if (key != raw.front()) uniform = false;
            if (key == 0xff) sawUncompressed = true;
        }
        if (uniform && raw.front() != 0xff) {
            if (FillableClear(raw.front())) {
                if (clearByte.has_value() && *clearByte != raw.front()) {
                    ReportMixedSliceOnce(resource, sliceIndex, std::span(raw));
                    return std::nullopt;
                }
                clearByte = raw.front();
                fillRuns.emplace_back(static_cast<std::size_t>(slice.byteOffset / 256), static_cast<std::size_t>((slice.byteOffset + slice.byteSize + 255) / 256));
                mix(slice.byteOffset);
                mix(count);
                continue;
            }
        }
        if (uniform && !wholeOnly) continue;
        if (uniform) return std::nullopt;
        ReportMixedSliceOnce(resource, sliceIndex, std::span(raw));
        if (wholeOnly) return std::nullopt;
    }
    if (!clearByte.has_value()) return std::nullopt;
    if (!wholeOnly && !sawUncompressed) return std::nullopt;
    const auto clearKeys = ByteKeys(*clearByte);
    const auto pattern = mixedClearPattern(DccClearTextureFormat(resource.format), clearKeys, elementBytes, resource.dccAlphaOnMsb);
    if (!pattern.has_value()) return std::nullopt;
    mix(*clearByte);
    mix(*pattern);
    for (const auto& [first, last] : fillRuns) {
        mix(first);
        mix(last);
    }
    if (hash == 0) hash = 1;
    return MixedKeyClear{clearKeys, *pattern, hash, std::move(fillRuns)};
}

enum class SliceKeys { Unreadable, Uniform, Differ };
SliceKeys uniformSliceKeys(const GuestTextureResource& resource, std::span<const DccSlice> slices, std::uint8_t& byte) {
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::TextureRead);
    bool first = true;
    std::vector<std::uint8_t> raw;
    for (const auto& slice : slices) {
        const auto count = slice.keyCount;
        const auto meta = resource.dccAddress + slice.keyOffset;
        if (count == 0 || !GuestMemory::Accessible(reinterpret_cast<const void*>(meta), count)) return SliceKeys::Unreadable;
        raw.resize(count);
        GuestMemory::ReadCommitted(meta, std::as_writable_bytes(std::span(raw)));
        if (first) {
            byte = raw.front();
            first = false;
        }
        if (!AllKeysEqual(raw.data(), raw.size(), byte)) return SliceKeys::Differ;
    }
    return first ? SliceKeys::Unreadable : SliceKeys::Uniform;
}

DccKeyState textureClearKeyState(const GuestTextureResource& resource, std::uint64_t guestBytes, bool& memoized) {
    memoized = false;
    if (resource.dccAddress == 0) return {};
    DccKeys keys;
    bool fromWriters = false;
    if (const auto known = WaitForKeyWriters(resource, guestBytes)) {
        keys = *known;
        fromWriters = true;
    } else {
        // A single-slice surface's guest keys are its bytes / 256; the meta-block padding the
        // console rounds them into is not the guest's and must not break a uniform clear. A
        // multi-slice surface (an array or a mip chain) carries its slices back to back, so its
        // scan spans the console extent and sees every slice's keys.
        keys = currentDccKeys(resource.dccAddress, DccKeyWriteRange(resource, guestBytes), memoized);
    }
    if (keys != DccKeys::Mixed && keys != DccKeys::Unreadable && !memoized && !fromWriters && resource.dccPipeAligned && MixedKeyClearEnabled() && resource.width != 0 && resource.height != 0 && !IsBlockCompressed(resource.format)) {
        if (const auto slices = DccSlices(resource); slices.size() > 1) {
            std::uint8_t byte = 0;
            const auto sliced = uniformSliceKeys(resource, slices, byte);
            if (sliced == SliceKeys::Differ) keys = DccKeys::Mixed;
            else if (sliced == SliceKeys::Uniform) keys = ByteKeys(byte);
        }
    }
    if (keys == DccKeys::Mixed && MixedKeyClearEnabled()) {
        if (memoized) {
            // The pending key writers answered the extent as mixed without landing. When they
            // leave a servable mixed clear - one fillable clear code on some slices, the rest
            // stored - land them and take the mixed signature, or the upload would store the
            // cleared slices' stale texels. Any other mix (a single non-clear value, two clear
            // codes, an unknown writer) reads as stored and may stay pending: no read, no sync.
            if (GuestMemory::GpuMutex().HeldByThisThread()) {
                if (auto* recorder = Recorder::Active(); recorder != nullptr && PendingMixedServable(*recorder, resource)) {
                    Recorder::CountSync(2);
                    recorder->SyncThrough(resource.dccAddress, DccKeyExtent(resource, guestBytes));
                    if (const auto mixed = MixedKeyClearRuns(resource, guestBytes)) return {DccKeys::Uncompressed, mixed->signature};
                }
            }
            return {};
        }
        if (const auto mixed = MixedKeyClearRuns(resource, guestBytes)) return {DccKeys::Uncompressed, mixed->signature};
    }
    if (keys == DccKeys::Uncompressed || (keys == DccKeys::ClearSingle && SingleKeysReadable(resource))) return {keys, 0};
    if (DccClearTextureFormat(resource.format) == ResolveTextureFormat(resource.format) && IsConvertedTextureFormat(resource.format) && (keys == DccKeys::Clear0001 || keys == DccKeys::Clear1110 || (keys == DccKeys::Clear1111 && resource.format == static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::Format6E4Float)))) throw std::runtime_error(std::string("AGC graphics: DCC clear code ") + DccKeysName(keys) + " of converted texture format " + std::to_string(resource.format) + " is not implemented");
    std::byte probe[16]{};
    if (!IsDccClear(keys) || !FillDccClear(DccClearTextureFormat(resource.format), keys, resource.dccAlphaOnMsb, std::span(probe, std::min<std::size_t>(sizeof(probe), BytesPerElement(resource.format))))) {
        static AgcDriver::Mutex reportedMutex;
        static std::set<std::pair<std::uint64_t, int>> reported;
        std::lock_guard lock(reportedMutex);
        if (reported.size() < 32 && reported.insert({resource.baseAddress, static_cast<int>(keys)}).second) std::fprintf(stderr, "[gpu] texture 0x%llx (format %u) has %s DCC keys at 0x%llx; its texels are read as stored\n", static_cast<unsigned long long>(resource.baseAddress), resource.format, DccKeysName(keys), static_cast<unsigned long long>(resource.dccAddress));
        return {};
    }
    return {keys, 0};
}

DccKeys currentDccKeys(std::uint64_t metaAddress, std::size_t count, bool& memoized) {
    memoized = false;
    if (metaAddress != 0 && count != 0 && GuestMemory::GpuMutex().HeldByThisThread()) {
        if (auto* recorder = Recorder::Active(); recorder != nullptr && recorder->PendingWriteOverlaps(metaAddress, count)) {
            if (const auto keys = PendingStoreKeys(*recorder, metaAddress, count)) {
                memoized = true;
                return *keys;
            }
            Recorder::CountSync(2);
            recorder->SyncThrough(metaAddress, count);
        }
    }
    return readDccKeys(metaAddress, count, memoized);
}

std::size_t StoredKeyCount(std::uint64_t metaAddress, std::uint64_t surfaceBytes, std::size_t keyCount) {
    const auto keys = DccKeyBytes(surfaceBytes);
    Require(keyCount >= keys, "a DCC key range covers fewer keys than one per 256 surface bytes");
    if (metaAddress == 0 || keyCount == 0) return 0;
    if (GuestMemory::Accessible(reinterpret_cast<const void*>(metaAddress), keyCount, true)) return keyCount;
    if (keyCount == keys) return 0;
    char message[256];
    std::snprintf(message, sizeof(message), "AGC graphics: DCC metadata 0x%llx is not writable over the 0x%zx key bytes of its surface (0x%zx at one per 256 bytes): metadata smaller than the console's DCC extent is not modeled", static_cast<unsigned long long>(metaAddress), keyCount, keys);
    throw std::runtime_error(message);
}

}

DccKeys ReadDccKeys(std::uint64_t metaAddress, std::uint64_t surfaceBytes) {
    bool memoized = false;
    return readDccKeys(metaAddress, DccKeyBytes(surfaceBytes), memoized);
}

DccKeys CurrentDccKeys(std::uint64_t metaAddress, std::uint64_t surfaceBytes) {
    bool memoized = false;
    return currentDccKeys(metaAddress, DccKeyBytes(surfaceBytes), memoized);
}

DccKeys CurrentDccKeys(std::uint64_t metaAddress, std::uint64_t surfaceBytes, std::size_t keyCount) {
    Require(keyCount >= DccKeyBytes(surfaceBytes), "a DCC key range covers fewer keys than one per 256 surface bytes");
    bool memoized = false;
    return currentDccKeys(metaAddress, keyCount, memoized);
}

DccKeys LandedDccKeys(std::uint64_t metaAddress, std::uint64_t surfaceBytes, std::size_t keyCount) {
    Require(keyCount >= DccKeyBytes(surfaceBytes), "a DCC key range covers fewer keys than one per 256 surface bytes");
    if (metaAddress == 0 || keyCount == 0 || !GuestMemory::GpuMutex().HeldByThisThread()) {
        return CurrentDccKeys(metaAddress, surfaceBytes, keyCount);
    }
    auto* recorder = Recorder::Active();
    if (recorder == nullptr || !recorder->PendingWriteOverlaps(metaAddress, keyCount)) {
        return CurrentDccKeys(metaAddress, surfaceBytes, keyCount);
    }
    if (AnyShadowedOverlaps(metaAddress, keyCount)) return DccKeys::Unreadable;
    const auto landed = KeysAfterPendingWrites(*recorder, metaAddress, keyCount);
    if (landed.mixed || landed.unknown || landed.value < 0) return DccKeys::Unreadable;
    return ByteKeys(static_cast<std::uint8_t>(landed.value));
}

std::optional<std::uint8_t> CurrentUniformMetadataByte(std::uint64_t address, std::size_t bytes) {
    if (address == 0 || bytes == 0 || !GuestMemory::Accessible(reinterpret_cast<const void*>(address), bytes)) return std::nullopt;
    if (GuestMemory::GpuMutex().HeldByThisThread()) {
        if (AnyShadowedOverlaps(address, bytes)) PublishShadow(address, bytes, PublishScope::Whole, PublishReason::Keys);
        if (auto* recorder = Recorder::Active(); recorder != nullptr && (recorder->PendingWriteOverlaps(address, bytes) || AnyShadowedOverlaps(address, bytes))) {
            const auto landed = KeysAfterPendingWrites(*recorder, address, bytes);
            if (landed.mixed) return std::nullopt;
            if (!landed.unknown && landed.value >= 0 && !AnyShadowedOverlaps(address, bytes)) return static_cast<std::uint8_t>(landed.value);
            Recorder::CountSync(2);
            recorder->Sync();
        }
    }
    std::vector<std::byte> data(bytes);
    GuestMemory::Read(address, data);
    const auto first = data.front();
    if (!std::all_of(data.begin(), data.end(), [&](std::byte value) { return value == first; })) return std::nullopt;
    return std::to_integer<std::uint8_t>(first);
}

std::optional<DccKeys> KnownPendingDccKeys(std::uint64_t metaAddress, std::uint64_t surfaceBytes) {
    const auto count = DccKeyBytes(surfaceBytes);
    if (metaAddress == 0 || count == 0 || !GuestMemory::GpuMutex().HeldByThisThread()) return std::nullopt;
    auto* recorder = Recorder::Active();
    if (recorder == nullptr || !recorder->PendingWriteOverlaps(metaAddress, count)) return std::nullopt;
    return PendingStoreKeys(*recorder, metaAddress, count);
}

bool IsDccClear(DccKeys keys) {
    return keys == DccKeys::Clear0000 || keys == DccKeys::Clear0001 || keys == DccKeys::Clear1110 || keys == DccKeys::Clear1111 || keys == DccKeys::ClearRegister;
}

std::optional<std::uint8_t> LandedUniformMetadataByte(std::uint64_t address, std::size_t bytes) {
    if (address == 0 || bytes == 0 || !GuestMemory::Accessible(reinterpret_cast<const void*>(address), bytes)) return std::nullopt;
    if (AnyShadowedOverlaps(address, bytes)) PublishShadow(address, bytes, PublishScope::Whole, PublishReason::Keys);
    if (AnyShadowedOverlaps(address, bytes)) return std::nullopt;
    GuestMemory::FlushGpuWrites(address, bytes);
    auto* recorder = GuestMemory::GpuMutex().HeldByThisThread() ? Recorder::Active() : nullptr;
    if (recorder != nullptr && recorder->PendingWriteOverlaps(address, bytes)) {
        const auto landed = KeysAfterPendingWrites(*recorder, address, bytes);
        if (landed.mixed || landed.unknown || landed.value < 0) return std::nullopt;
        return static_cast<std::uint8_t>(landed.value);
    }
    const auto* data = reinterpret_cast<const std::uint8_t*>(address);
    if (!AllKeysEqual(data + 1, bytes - 1, data[0])) return std::nullopt;
    return data[0];
}

void MarkDccUncompressed(std::uint64_t metaAddress, std::uint64_t surfaceBytes) {
    MarkDccUncompressed(metaAddress, surfaceBytes, DccKeyBytes(surfaceBytes));
}

void MarkDccUncompressed(std::uint64_t metaAddress, std::uint64_t surfaceBytes, std::size_t keyCount) {
    const auto count = StoredKeyCount(metaAddress, surfaceBytes, keyCount);
    if (count == 0) return;
    // The bytes are trusted only when no recorded work writes them (lock-free, with or without
    // GuestMemory::GpuMutex); otherwise the store runs and waits through the flush hook. A pending
    // GPU store of the driver's own is no reason to skip: a title kernel recorded into the same
    // batch after it may write clear keys, and the memo cannot order inside a batch.
    if (!Recorder::SnapshotWriteOverlaps(metaAddress, count) && AlreadyUncompressed(metaAddress, count)) return;
    StoreUncompressedOnCpu(metaAddress, count);
}

void MarkDccUncompressed(const Context& context, std::uint64_t metaAddress, std::uint64_t surfaceBytes) {
    MarkDccUncompressed(context, metaAddress, surfaceBytes, DccKeyBytes(surfaceBytes));
}

void MarkDccUncompressed(const Context& context, std::uint64_t metaAddress, std::uint64_t surfaceBytes, std::size_t keyCount) {
    const auto count = StoredKeyCount(metaAddress, surfaceBytes, keyCount);
    if (count == 0) return;
    auto* recorder = CpuKeysOnly() || !GuestMemory::GpuMutex().HeldByThisThread() ? nullptr : Recorder::Active();
    // The bytes are scanned only when no recorded work writes them: a pending clear kernel's keys are
    // not in memory yet, so the bytes could read as uncompressed while the kernel will store a clear
    // code, and the range is stored without looking (the fill lands after the kernel). That includes
    // a pending GPU store of the driver's own (the memo): a title kernel recorded into the same batch
    // after it may write clear keys, and nothing orders inside a batch, so a fresh fill is recorded
    // (idempotent, no wait) rather than trusting the earlier one.
    const bool pending = recorder != nullptr && recorder->PendingWriteOverlaps(metaAddress, count);
    if (!pending && AlreadyUncompressed(metaAddress, count)) return;
    if (recorder != nullptr && StoreUncompressedOnGpu(context, *recorder, metaAddress, count)) return;
    StoreUncompressedOnCpu(metaAddress, count);
}

bool FillDccClear(VkFormat format, DccKeys keys, bool alphaOnMsb, std::span<std::byte> bytes) {
    if (keys == DccKeys::Clear0000) {
        std::fill(bytes.begin(), bytes.end(), std::byte{0});
        return true;
    }
    Layout layout{};
    if (!IsDccClear(keys) || keys == DccKeys::ClearRegister || !LayoutFor(format, layout)) {
        std::fill(bytes.begin(), bytes.end(), std::byte{0});
        return false;
    }
    const bool color = keys == DccKeys::Clear1110 || keys == DccKeys::Clear1111;
    const bool alpha = keys == DccKeys::Clear0001 || keys == DccKeys::Clear1111;
    const int alphaChannel = layout.channels == 3 ? -1 : alphaOnMsb ? static_cast<int>(layout.channels) - 1 : 0;
    std::uint32_t elementBits = 0;
    for (std::uint32_t channel = 0; channel < layout.channels; ++channel) elementBits += layout.bits[channel];
    std::vector<std::byte> element(elementBits / 8u);
    std::uint32_t bit = 0;
    for (std::uint32_t channel = 0; channel < layout.channels; ++channel) {
        const bool set = static_cast<int>(channel) == alphaChannel ? alpha : color;
        const auto value = set ? One(layout.kind, layout.bits[channel]) : 0u;
        for (std::uint32_t i = 0; i < layout.bits[channel]; ++i, ++bit) {
            if (((value >> i) & 1u) != 0) element[bit / 8u] |= static_cast<std::byte>(1u << (bit % 8u));
        }
    }
    const std::size_t whole = bytes.size() / element.size() * element.size();
    if (whole != 0) std::memcpy(bytes.data(), element.data(), element.size());
    for (std::size_t filled = element.size(); filled < whole;) {
        const auto chunk = std::min(filled, whole - filled);
        std::memcpy(bytes.data() + filled, bytes.data(), chunk);
        filled += chunk;
    }
    std::fill(bytes.begin() + static_cast<std::ptrdiff_t>(whole), bytes.end(), std::byte{0});
    return true;
}

bool DccAlphaOnMsb(VkFormat format, std::uint32_t componentSwap) {
    Layout layout{};
    const auto channels = LayoutFor(format, layout) ? layout.channels : 4u;
    constexpr std::uint32_t standardReversed = 2;
    constexpr std::uint32_t alternateReversed = 3;
    if (channels == 1) return componentSwap == alternateReversed;
    return componentSwap != standardReversed && componentSwap != alternateReversed;
}

DccKeys ScannedDccKeys(std::uint64_t metaAddress, std::size_t keyCount) {
    const std::span keys(reinterpret_cast<const std::uint8_t*>(metaAddress), keyCount);
    return std::ranges::all_of(keys, [&](std::uint8_t key) { return key == keys.front(); }) ? ByteKeys(keys.front()) : DccKeys::Mixed;
}

bool MixedKeyClearEnabled() {
    static const bool disabled = std::getenv("APS5_NO_MIXED_KEY_CLEAR") != nullptr;
    return !disabled;
}

std::vector<DccSlice> DccSlices(const GuestTextureResource& resource) {
    auto slices = std::vector<DccSlice>{};
    if (resource.dccAddress == 0 || resource.width == 0 || resource.height == 0) return slices;
    const auto geometry = DescribeSurface(resource);
    const auto mips = static_cast<std::uint32_t>(geometry.mips.size());
    const auto elementBytes = BytesPerElement(resource.format);
    const bool chain = !geometry.thick && resource.dccPipeAligned && mips > 1 && elementBytes != 0 && resource.tileMode == TextureTileMode::kR64KBX;
    std::uint32_t firstTail = mips;
    if (chain) {
        for (std::uint32_t level = 0; level < mips; ++level) {
            if (geometry.mips[level].tail) {
                firstTail = level;
                break;
            }
        }
    }
    std::uint64_t chainExtent = 0;
    if (chain) {
        if (firstTail < mips) chainExtent = 4096;
        for (std::uint32_t level = 0; level < firstTail; ++level) chainExtent += DccMipKeySlice(geometry.mips[level].width, geometry.mips[level].height, elementBytes);
    }
    std::uint64_t keyCursor = 0;
    for (std::uint32_t layer = 0; layer < geometry.layers; ++layer) {
        for (std::uint32_t level = 0; level < mips; ++level) {
            if (!geometry.HasLayer(level, layer)) continue;
            const auto& mip = geometry.mips[level];
            auto slice = DccSlice{geometry.GuestOffset(layer, mip), mip.tiledSize, mip.width, mip.height};
            if (chain) {
                if (firstTail < mips && level >= firstTail) {
                    slice.keyCount = 4096;
                } else if (const auto offset = DccMipKeyOffset(resource.width, resource.height, elementBytes, mips, firstTail, level)) {
                    slice.keyOffset = *offset;
                    slice.keyCount = DccMipKeySlice(mip.width, mip.height, elementBytes);
                }
                slice.keyOffset += static_cast<std::uint64_t>(layer) * chainExtent;
            } else {
                slice.keyOffset = keyCursor;
                slice.keyCount = resource.dccPipeAligned
                    ? DccKeyCount(resource.tileMode, elementBytes, mip.width, mip.height, mip.tiledSize)
                    : DccKeyBytes(mip.tiledSize);
                keyCursor += slice.keyCount;
            }
            slices.push_back(slice);
        }
    }
    std::sort(slices.begin(), slices.end(), [](const auto& a, const auto& b) { return a.byteOffset < b.byteOffset; });
    return slices;
}

std::optional<MixedKeyClear> MixedKeyClearRuns(const GuestTextureResource& resource, std::uint64_t guestBytes) {
    static_cast<void>(guestBytes);
    if (resource.dccAddress == 0 || resource.width == 0 || resource.height == 0 || IsBlockCompressed(resource.format)) return std::nullopt;
    auto mixed = MixedKeyClearSlices(resource, DccSlices(resource), DescribeSurface(resource).mips.size() > 1);
    if (mixed.has_value() && DccClearTextureFormat(resource.format) == ResolveTextureFormat(resource.format) && IsConvertedTextureFormat(resource.format) && (mixed->keys == DccKeys::Clear0001 || mixed->keys == DccKeys::Clear1110)) return std::nullopt;
    return mixed;
}

void ApplyMixedKeyClear(const MixedKeyClear& clear, std::span<std::byte> dst, std::uint64_t sliceByteOffset) {
    const auto sliceEnd = sliceByteOffset + dst.size();
    constexpr std::size_t chunk = 4096;
    std::array<std::byte, chunk + sizeof(clear.pattern)> fill;
    for (std::size_t i = 0; i < fill.size(); i += sizeof(clear.pattern)) std::memcpy(fill.data() + i, &clear.pattern, sizeof(clear.pattern));
    for (const auto& [first, last] : clear.runs) {
        const auto runBegin = static_cast<std::uint64_t>(first) * KeyBytes;
        const auto runEnd = static_cast<std::uint64_t>(last) * KeyBytes;
        if (runEnd <= sliceByteOffset || runBegin >= sliceEnd) continue;
        const auto clampedBegin = static_cast<std::size_t>(std::max(runBegin, sliceByteOffset) - sliceByteOffset);
        const auto clampedEnd = static_cast<std::size_t>(std::min(runEnd, sliceEnd) - sliceByteOffset);
        const auto phase = static_cast<std::size_t>((sliceByteOffset + clampedBegin) % sizeof(clear.pattern));
        for (auto pos = clampedBegin; pos < clampedEnd;) {
            const auto size = std::min(chunk, clampedEnd - pos);
            std::memcpy(dst.data() + pos, fill.data() + phase, size);
            pos += size;
        }
    }
}

DccKeyState TextureClearKeyState(const GuestTextureResource& resource, std::uint64_t guestBytes) {
    bool memoized = false;
    return textureClearKeyState(resource, guestBytes, memoized);
}

DccKeys TextureClearKeys(const GuestTextureResource& resource, std::uint64_t guestBytes) {
    return TextureClearKeyState(resource, guestBytes).keys;
}

bool KeyFastPath() {
    static const bool enabled = std::getenv("APS5_NO_KEY_FAST_PATH") == nullptr;
    return enabled;
}

DccKeyState ProvedClearKeyState(const GuestTextureResource& resource, std::uint64_t guestBytes, DccKeyProof& proof) {
    if (resource.dccAddress == 0) return {};
    auto& counters = Proofs();
    if (!KeyFastPath()) {
        counters.scanned.fetch_add(1, std::memory_order_relaxed);
        return TextureClearKeyState(resource, guestBytes);
    }
    const auto count = DccKeyExtent(resource, guestBytes);
    // The collect precedes the scan: a write landing between them is stamped above `collected`, so
    // the proof it would invalidate is never taken as current.
    const auto collected = count == 0 ? 0 : GuestMemory::CollectWrites(resource.dccAddress, count);
    if (proof.generation != 0 && collected != 0 && GuestMemory::UnchangedSince(resource.dccAddress, count, proof.generation) && PendingKeyProofHolds(resource, guestBytes, proof) && proof.MatchesLayout(resource)) {
        counters.proved.fetch_add(1, std::memory_order_relaxed);
        return {proof.keys, proof.mixedSignature};
    }
    bool memoized = false;
    const auto state = textureClearKeyState(resource, guestBytes, memoized);
    bool stable = collected != 0 && !memoized;
    if (stable) {
        // After the scan: a write noted since the collect is stamped above it anyway; one noted
        // before it may still land after the bytes were read.
        if (GuestMemory::GpuMutex().HeldByThisThread()) {
            if (auto* recorder = Recorder::Active(); recorder != nullptr) {
                const auto info = recorder->DescribePendingWrite(resource.dccAddress, count);
                stable = !info.has_value() || info->signaled;
            }
        } else {
            stable = !Recorder::SnapshotWriteOverlaps(resource.dccAddress, count);
        }
    }
    proof = stable ? DccKeyProof{state.keys, collected, 0, 0, state.mixedSignature} : memoized && collected != 0 ? PendingKeyProof(resource, guestBytes, state.keys) : DccKeyProof{};
    proof.width = resource.width;
    proof.height = resource.height;
    proof.mipCount = resource.mipCount;
    proof.baseArray = resource.baseArray;
    proof.depthOrLastArray = resource.depthOrLastArray;
    proof.dimension = static_cast<std::uint32_t>(resource.dimension);
    proof.tileMode = static_cast<std::uint32_t>(resource.tileMode);
    proof.pipeAligned = resource.dccPipeAligned;
    counters.scanned.fetch_add(1, std::memory_order_relaxed);
    if (!stable) counters.unstable.fetch_add(1, std::memory_order_relaxed);
    return state;
}

DccKeys ProvedClearKeys(const GuestTextureResource& resource, std::uint64_t guestBytes, DccKeyProof& proof) {
    return ProvedClearKeyState(resource, guestBytes, proof).keys;
}

DccKeyProof PendingKeyProof(const GuestTextureResource& resource, std::uint64_t guestBytes, DccKeys keys) {
    const auto count = DccKeyWriteRange(resource, guestBytes);
    if (!KeyFastPath() || resource.dccAddress == 0 || count == 0 || keys == DccKeys::Mixed || keys == DccKeys::Unreadable || !GuestMemory::GpuMutex().HeldByThisThread()) return {};
    auto* recorder = Recorder::Active();
    if (recorder == nullptr) return {};
    const auto info = recorder->DescribePendingWrite(resource.dccAddress, count);
    if (!info.has_value() || info->signaled) return {};
    const auto note = recorder->NewestWriteNote(resource.dccAddress, count);
    if (note == 0) return {};
    const auto collected = GuestMemory::CollectWrites(resource.dccAddress, count);
    if (collected == 0) return {};
    // A proof taken here is checked against MatchesLayout on reuse (ProvedClearKeyState's gate),
    // so it must carry the layout it was taken under like the scan path's proofs do.
    auto proof = DccKeyProof::Layout(resource);
    proof.keys = keys;
    proof.generation = collected;
    proof.pendingNote = note;
    proof.pendingRecorder = recorder->Id();
    return proof;
}

bool PendingKeyProofHolds(const GuestTextureResource& resource, std::uint64_t guestBytes, const DccKeyProof& proof) {
    if (proof.pendingNote == 0) return true;
    const auto count = DccKeyWriteRange(resource, guestBytes);
    if (!GuestMemory::GpuMutex().HeldByThisThread()) return false;
    auto* recorder = Recorder::Active();
    if (recorder == nullptr || recorder->Id() != proof.pendingRecorder || recorder->NewestWriteNote(resource.dccAddress, count) != proof.pendingNote) return false;
    const auto info = recorder->DescribePendingWrite(resource.dccAddress, count);
    return info.has_value() && !info->signaled;
}

DccKeyProofCounts KeyProofCounts() {
    const auto& counters = Proofs();
    return {counters.proved.load(std::memory_order_relaxed), counters.scanned.load(std::memory_order_relaxed), counters.unstable.load(std::memory_order_relaxed), counters.rangeProved.load(std::memory_order_relaxed), counters.rangeScanned.load(std::memory_order_relaxed)};
}

DccKeys ProvedCurrentDccKeys(std::uint64_t metaAddress, std::uint64_t surfaceBytes, DccRangeProof& proof) {
    const auto count = DccKeyBytes(surfaceBytes);
    if (metaAddress == 0 || count == 0 || !KeyFastPath() || !GuestMemory::GpuMutex().HeldByThisThread()) return CurrentDccKeys(metaAddress, surfaceBytes);
    auto& counters = Proofs();
    const auto collected = GuestMemory::CollectWrites(metaAddress, count);
    if (proof.generation != 0 && proof.address == metaAddress && proof.count == count && collected != 0 && GuestMemory::UnchangedSince(metaAddress, count, proof.generation)) {
        counters.rangeProved.fetch_add(1, std::memory_order_relaxed);
        return proof.keys;
    }
    bool memoized = false;
    const auto keys = currentDccKeys(metaAddress, count, memoized);
    bool stable = collected != 0 && !memoized;
    if (stable) {
        if (auto* recorder = Recorder::Active(); recorder != nullptr) {
            const auto info = recorder->DescribePendingWrite(metaAddress, count);
            stable = !info.has_value() || info->signaled;
        }
    }
    proof = stable ? DccRangeProof{metaAddress, count, keys, collected} : DccRangeProof{};
    counters.rangeScanned.fetch_add(1, std::memory_order_relaxed);
    return keys;
}

void ReadTextureSurface(const GuestTextureResource& resource, DccKeys keys, std::span<std::byte> bytes) {
    // Named for the [hooksync] attribution: the read goes through the flush hook.
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::TextureRead);
    if (keys == DccKeys::Uncompressed || keys == DccKeys::ClearSingle) GuestMemory::ReadCommitted(resource.baseAddress, bytes);
    else FillDccClear(DccClearTextureFormat(resource.format), keys, resource.dccAlphaOnMsb, bytes);
    if (keys == DccKeys::ClearSingle) ExpandSingleBlocks(bytes, BytesPerElement(resource.format));
    if (keys == DccKeys::Uncompressed && resource.dccAddress != 0) {
        if (const auto mixed = MixedKeyClearRuns(resource, bytes.size())) ApplyMixedKeyClear(*mixed, bytes);
    }
}

bool SingleKeysReadable(const GuestTextureResource& resource) {
    return KeyBytes % BytesPerElement(resource.format) == 0;
}

bool ReadSingleElement(const GuestTextureResource& resource, std::span<std::byte> element) {
    if (!SingleKeysReadable(resource)) return false;
    const auto bytes = BytesPerElement(resource.format);
    if (element.size() < bytes) return false;
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::TextureRead);
    GuestMemory::ReadCommitted(resource.baseAddress, element.subspan(0, bytes));
    return true;
}

bool ProvedSingleUniform(const GuestTextureResource& resource, std::uint64_t guestBytes, std::uint64_t collected, DccSingleProof& proof) {
    if (!SingleKeysReadable(resource) || guestBytes < KeyBytes) return false;
    const auto bytes = BytesPerElement(resource.format);
    if (bytes == 0 || bytes > 16) return false;
    const auto blocks = static_cast<std::size_t>(guestBytes / KeyBytes);
    if (proof.generation != 0 && proof.address == resource.baseAddress && proof.bytes == guestBytes && proof.format == resource.format && collected != 0 && GuestMemory::UnchangedSince(resource.baseAddress, static_cast<std::size_t>(guestBytes), proof.generation)) return proof.uniform;
    std::byte first[16]{};
    bool uniform = true;
    std::vector<std::byte> buffer(std::min<std::uint64_t>(guestBytes, std::uint64_t(1) << 20));
    {
        const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::TextureRead);
        GuestMemory::ReadCommitted(resource.baseAddress, std::span(first, bytes));
        for (std::size_t block = 1; block < blocks && uniform;) {
            const auto offset = block * KeyBytes;
            const auto size = static_cast<std::size_t>(std::min<std::uint64_t>(buffer.size(), guestBytes - offset));
            GuestMemory::ReadCommitted(resource.baseAddress + offset, std::span(buffer).first(size));
            const auto covered = size / KeyBytes;
            for (std::size_t index = 0; index < covered && uniform; ++index) uniform = std::equal(first, first + bytes, buffer.begin() + index * KeyBytes);
            block += covered;
        }
    }
    proof = collected != 0 ? DccSingleProof{resource.baseAddress, guestBytes, collected, resource.format, uniform} : DccSingleProof{};
    return uniform;
}

namespace {

DccKeys EncodedKeys(const GuestTextureResource& resource, DccKeys keys) {
    if (keys == DccKeys::ClearSingle && SingleKeysReadable(resource)) return keys;
    std::byte probe[16]{};
    if (!IsDccClear(keys) || !FillDccClear(DccClearTextureFormat(resource.format), keys, resource.dccAlphaOnMsb, std::span(probe, std::min<std::size_t>(sizeof(probe), BytesPerElement(resource.format))))) return DccKeys::Uncompressed;
    return keys;
}

bool PendingFillsLeaveUncompressed(const Recorder& recorder, const GuestTextureResource& resource, std::size_t count) {
    const auto begin = resource.dccAddress;
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(begin), count) || AnyShadowedOverlaps(begin, count)) return false;
    const auto landed = KeysAfterPendingWrites(recorder, begin, count);
    return landed.mixed || (landed.value >= 0 && EncodedKeys(resource, ByteKeys(static_cast<std::uint8_t>(landed.value))) == DccKeys::Uncompressed);
}

}

namespace {

struct KeyWaitTotals {
    std::atomic<std::uint64_t> calls{0};
    std::atomic<std::uint64_t> noPending{0};
    std::atomic<std::uint64_t> known{0};
    std::atomic<std::uint64_t> fillsUncompressed{0};
    std::atomic<std::uint64_t> synced{0};
};

KeyWaitTotals& KeyWaits() {
    static KeyWaitTotals totals;
    return totals;
}

}

DccKeyWaitCounts KeyWaitCounts() {
    const auto& totals = KeyWaits();
    return {totals.calls.load(std::memory_order_relaxed), totals.noPending.load(std::memory_order_relaxed), totals.known.load(std::memory_order_relaxed), totals.fillsUncompressed.load(std::memory_order_relaxed), totals.synced.load(std::memory_order_relaxed)};
}

bool DccKeyWritersPending(std::uint64_t metaAddress, std::size_t count) {
    if (metaAddress == 0 || count == 0 || !Recorder::SnapshotWriteOverlaps(metaAddress, count)) return false;
    auto& memo = Memo();
    std::lock_guard lock(memo.mutex);
    MemoRecorder(memo);
    return std::none_of(memo.entries.begin(), memo.entries.end(), [&](const GpuKeyStore& store) { return store.note != 0 && store.begin <= metaAddress && metaAddress + count <= store.end; });
}

bool DccKeyWriterNeedsSync(std::uint64_t metaAddress, std::size_t count) {
    if (metaAddress == 0 || count == 0 || !GuestMemory::GpuMutex().HeldByThisThread()) return false;
    auto* recorder = Recorder::Active();
    return recorder != nullptr && recorder->PendingWriteOverlaps(metaAddress, count) && !PendingStoreKeys(*recorder, metaAddress, count).has_value();
}

std::optional<DccKeys> WaitForKeyWriters(const GuestTextureResource& resource, std::uint64_t guestBytes) {
    const auto count = DccKeyWriteRange(resource, guestBytes);
    const auto metaAddress = resource.dccAddress;
    if (metaAddress == 0 || count == 0 || !GuestMemory::GpuMutex().HeldByThisThread()) return std::nullopt;
    auto& waits = KeyWaits();
    waits.calls.fetch_add(1, std::memory_order_relaxed);
    auto* recorder = Recorder::Active();
    if (recorder == nullptr || !recorder->PendingWriteOverlaps(metaAddress, count)) {
        waits.noPending.fetch_add(1, std::memory_order_relaxed);
        return std::nullopt;
    }
    if (PendingStoreKeys(*recorder, metaAddress, count).has_value()) {
        waits.known.fetch_add(1, std::memory_order_relaxed);
        return std::nullopt;
    }
    if (PendingFillsLeaveUncompressed(*recorder, resource, count)) {
        waits.fillsUncompressed.fetch_add(1, std::memory_order_relaxed);
        return DccKeys::Uncompressed;
    }
    waits.synced.fetch_add(1, std::memory_order_relaxed);
    Recorder::CountSync(2);
    recorder->SyncThrough(metaAddress, count);
    return std::nullopt;
}

}
