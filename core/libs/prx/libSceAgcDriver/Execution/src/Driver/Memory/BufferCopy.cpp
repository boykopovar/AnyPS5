#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/BufferCopy.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>

namespace AgcDriver::DriverDetail {

std::atomic<std::uint64_t> knownValueEntries{0}, knownValueReads{0}, knownValueVerified{0}, knownValueMismatches{0};
std::array<std::atomic<std::uint64_t>, CopyPaths> copyPathCounts{};

bool Driver::matchesCopyKernel(std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, const ShaderRecompiler::ShaderComputeStageInfo& compute) {
    static const bool enabled = std::getenv("APS5_NO_COPY_HLE") == nullptr;
    if (!enabled || userData.size() != 12 || compute.numThreads[0] != 64 || compute.numThreads[1] != 1 || compute.numThreads[2] != 1 || !compute.groupIdEnable[0]) return false;
    static constexpr std::size_t copyKernelWords = 38;
    static constexpr std::array<std::uint64_t, 2> copyKernelHashes{0x6ec00fe8aa95f99aull, 0xc771c42e4d069d62ull};
    if (code.size() < copyKernelWords || code[0] != 0xbfa00002u || code[copyKernelWords - 1] != 0xbf810000u) return false;
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (const auto word : code.first(copyKernelWords)) {
        hash ^= word;
        hash *= 0x100000001b3ull;
    }
    if (std::find(copyKernelHashes.begin(), copyKernelHashes.end(), hash) == copyKernelHashes.end()) return false;
    const auto stride = [&](std::size_t word) { return (userData[word] >> 16u) & 0x3fffu; };
    const auto swizzled = [&](std::size_t word) { return ((userData[word] >> 31u) & 1u) != 0; };
    return userData[3] == 0x00014004u && userData[7] == 0x00014004u && userData[11] == 0x0004dfacu && stride(1) == 4 && stride(5) == 4 && stride(9) == 16 && !swizzled(1) && !swizzled(5) && !swizzled(9) && userData[10] >= 1;
}

bool MatchesStreamCopyKernel(std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, const ShaderRecompiler::ShaderComputeStageInfo& compute) {
    static const bool enabled = std::getenv("APS5_NO_COPY_HLE") == nullptr;
    if (!enabled || userData.size() != 8 || compute.numThreads[0] != 64 || compute.numThreads[1] != 1 || compute.numThreads[2] != 1 || !compute.groupIdEnable[0]) return false;
    static constexpr std::array<std::uint32_t, 16> kernel{0xd7460008u, 0x04010e08u, 0x8f6a8708u, 0xd76d0009u, 0x0401806au, 0xe00c2000u, 0x80000008u, 0xe00c2000u, 0x80000409u, 0xbf8c3f71u, 0xe01c2000u, 0x80010008u, 0xbf8c3f70u, 0xe01c2000u, 0x80010409u, 0xbf810000u};
    if (code.size() < kernel.size() || !std::equal(kernel.begin(), kernel.end(), code.begin())) return false;
    const auto stride = [&](std::size_t word) { return (userData[word] >> 16u) & 0x3fffu; };
    const auto swizzled = [&](std::size_t word) { return ((userData[word] >> 31u) & 1u) != 0; };
    const auto dstSel = userData[3] & 0xfffu;
    const bool addTid = ((userData[3] >> 23u) & 1u) != 0;
    const auto outOfBounds = (userData[3] >> 28u) & 3u;
    const auto type = userData[3] >> 30u;
    const auto format = (userData[3] >> 12u) & 0x7fu;
    return stride(1) == 16 && stride(5) == 16 && !swizzled(1) && !swizzled(5) && userData[3] == userData[7] && type == 0 && !addTid && outOfBounds == 0 && dstSel == 0xfacu && format == 0x4bu;
}

std::optional<StreamCopy> StreamCopyRange(const std::vector<std::uint32_t>& userData, std::uint32_t groups) {
    const auto base = [&](std::size_t word) { return userData[word] | (static_cast<std::uint64_t>(userData[word + 1] & 0xffffu) << 32u); };
    const auto elements = std::min<std::uint64_t>(std::uint64_t{groups} * 128u, userData[6]);
    const StreamCopy copy{base(0), base(4), static_cast<std::size_t>(elements) * 16u};
    if (copy.bytes == 0 || copy.bytes > (16u << 20u) || userData[2] < elements || copy.source % 16 != 0 || copy.destination % 16 != 0) return std::nullopt;
    return copy;
}

bool MatchesGcnDwordCopyKernel(std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, const ShaderRecompiler::ShaderComputeStageInfo& compute) {
    static const bool enabled = std::getenv("APS5_NO_COPY_HLE") == nullptr;
    if (!enabled || userData.size() != 8 || compute.numThreads[0] != 64 || compute.numThreads[1] != 1 || compute.numThreads[2] != 1 || !compute.groupIdEnable[0] || compute.threadIdComponentCount == 0u) return false;
    static constexpr std::array<std::uint32_t, 11> kernel{0xbeeb03ffu, 0x00000009u, 0x936ac008u, 0xd2ba0000u, 0x0401006au, 0xe0002000u, 0x80000100u, 0x7da80006u, 0xbf8c0f70u, 0xe0102000u, 0x80010100u};
    if (code.size() <= kernel.size() || !std::equal(kernel.begin(), kernel.end(), code.begin()) || code[kernel.size()] != 0xbf810000u) return false;
    const auto descriptor = [&](std::size_t word) {
        const auto stride = (userData[word + 1] >> 16u) & 0x3fffu;
        const bool swizzled = ((userData[word + 1] >> 31u) & 1u) != 0;
        const bool addTid = ((userData[word + 3] >> 23u) & 1u) != 0;
        const auto type = userData[word + 3] >> 30u;
        const auto dataFormat = (userData[word + 3] >> 15u) & 0xfu;
        const auto selectX = userData[word + 3] & 7u;
        return type == 0 && stride == 4 && !swizzled && !addTid && dataFormat == 4u && selectX == 4u;
    };
    const auto numberFormat = (userData[3] >> 12u) & 7u;
    return descriptor(0) && descriptor(4) && (numberFormat == 4u || numberFormat == 5u || numberFormat == 7u) && ((userData[7] >> 12u) & 7u) == numberFormat;
}

std::optional<StreamCopy> GcnDwordCopyRange(const std::vector<std::uint32_t>& userData, std::uint32_t groups) {
    const auto base = [&](std::size_t word) { return userData[word] | (static_cast<std::uint64_t>(userData[word + 1] & 0xfffu) << 32u); };
    const auto elements = std::min<std::uint64_t>(std::uint64_t{groups} * 64u, userData[6]);
    const StreamCopy copy{base(0), base(4), static_cast<std::size_t>(elements) * 4u};
    if (copy.bytes == 0 || copy.bytes > (16u << 20u) || userData[2] < elements || copy.source % 4 != 0 || copy.destination % 4 != 0) return std::nullopt;
    return copy;
}

bool MatchesIndexedCopyKernel(std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, const ShaderRecompiler::ShaderComputeStageInfo& compute) {
    static const bool enabled = std::getenv("APS5_NO_COPY_HLE") == nullptr;
    if (!enabled || userData.size() != 12 || compute.numThreads[0] != 64 || compute.numThreads[1] != 1 || compute.numThreads[2] != 1 || !compute.groupIdEnable[0]) return false;
    static constexpr std::array<std::uint32_t, 19> kernel{0xbfa00001u, 0xd7460000u, 0x04010c0cu, 0xf4201a84u, 0xfa000000u, 0xbf8cc07fu, 0x7da8006au, 0xbf88000au, 0xf4241a84u, 0xfa000004u, 0xbf8cc07fu, 0x4a08006bu, 0x4a00006au, 0xe0382000u, 0x80000000u, 0xbf8c3f70u, 0xe0782000u, 0x80010004u, 0xbf810000u};
    if (code.size() < kernel.size() || !std::equal(kernel.begin(), kernel.end(), code.begin())) return false;
    const auto stride = [&](std::size_t word) { return (userData[word] >> 16u) & 0x3fffu; };
    const auto swizzled = [&](std::size_t word) { return ((userData[word] >> 31u) & 1u) != 0; };
    const bool addTid = ((userData[3] >> 23u) & 1u) != 0;
    const auto outOfBounds = (userData[3] >> 28u) & 3u;
    const auto type = userData[3] >> 30u;
    return stride(1) == 16 && stride(5) == 16 && stride(9) == 16 && !swizzled(1) && !swizzled(5) && !swizzled(9) && userData[3] == userData[7] && type == 0 && !addTid && outOfBounds == 0 && userData[10] >= 1;
}

bool MatchesTableCopyKernel(std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, const ShaderRecompiler::ShaderComputeStageInfo& compute) {
    static const bool enabled = std::getenv("APS5_NO_COPY_HLE") == nullptr;
    if (!enabled || userData.size() != 2 || compute.numThreads[0] != 64 || compute.numThreads[1] != 1 || compute.numThreads[2] != 1 || !compute.groupIdEnable[0]) return false;
    static constexpr std::array<std::uint32_t, 11> kernel{0xd7460000u, 0x04010c02u, 0xf40c0100u, 0xfa000000u, 0xbf8cc07fu, 0xe030e000u, 0x80010100u, 0xbf8c3f70u, 0xe0706000u, 0x80020100u, 0xbf810000u};
    return code.size() >= kernel.size() && std::equal(kernel.begin(), kernel.end(), code.begin());
}

std::optional<StreamCopy> TableCopyRange(const std::array<std::uint32_t, 8>& table, std::uint32_t groups) {
    const auto base = [&](std::size_t word) { return table[word] | (static_cast<std::uint64_t>(table[word + 1] & 0xffffu) << 32u); };
    const auto stride = [&](std::size_t word) { return (table[word + 1] >> 16u) & 0x3fffu; };
    const auto swizzled = [&](std::size_t word) { return ((table[word + 1] >> 31u) & 1u) != 0; };
    if (stride(0) != 4 || stride(4) != 4 || swizzled(0) || swizzled(4) || table[3] != 0x00005204u || table[7] != 0x00005204u) return std::nullopt;
    const auto elements = std::min<std::uint64_t>(std::uint64_t{groups} * 64u, table[6]);
    if (elements == 0 || elements > table[2]) return std::nullopt;
    const StreamCopy copy{base(0), base(4), static_cast<std::size_t>(elements) * 4u};
    if (copy.bytes > (16u << 20u) || copy.source % 4 != 0 || copy.destination % 4 != 0) return std::nullopt;
    return copy;
}

bool MatchesWideTableCopyKernel(std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, const ShaderRecompiler::ShaderComputeStageInfo& compute) {
    static const bool enabled = std::getenv("APS5_NO_COPY_HLE") == nullptr;
    if (!enabled || Graphics::RuntimeSwitches::Set(Graphics::RuntimeSwitch::NoWideTableCopyHle) || userData.size() != 2 || compute.numThreads[0] != 64 || compute.numThreads[1] != 1 || compute.numThreads[2] != 1 || !compute.groupIdEnable[0] || compute.groupIdEnable[1] || compute.groupIdEnable[2]) return false;
    return code.size() >= WideTableCopyKernel.size() && std::equal(WideTableCopyKernel.begin(), WideTableCopyKernel.end(), code.begin());
}

std::optional<StreamCopy> WideTableCopyRange(const std::array<std::uint32_t, 8>& table, std::uint32_t groups) {
    const auto base = [&](std::size_t word) { return table[word] | (static_cast<std::uint64_t>(table[word + 1] & 0xffffu) << 32u); };
    const auto stride = [&](std::size_t word) { return (table[word + 1] >> 16u) & 0x3fffu; };
    const auto swizzled = [&](std::size_t word) { return ((table[word + 1] >> 31u) & 1u) != 0; };
    if (stride(0) != 16 || stride(4) != 16 || swizzled(0) || swizzled(4) || table[3] != WideTableCopyFormat || table[7] != WideTableCopyFormat) return std::nullopt;
    if (base(0) == 0 || base(4) == 0) return std::nullopt;
    const auto elements = std::min<std::uint64_t>(std::uint64_t{groups} * 64u, table[6]);
    if (elements == 0 || elements > table[2]) return std::nullopt;
    const StreamCopy copy{base(0), base(4), static_cast<std::size_t>(elements) * 16u};
    if (copy.bytes > (16u << 20u) || copy.source % 4 != 0 || copy.destination % 4 != 0) return std::nullopt;
    if (copy.source + copy.bytes < copy.source || copy.destination + copy.bytes < copy.destination) return std::nullopt;
    return copy;
}

std::optional<StreamCopy> IndexedCopyRange(const std::vector<std::uint32_t>& userData, std::uint32_t groups, std::uint32_t count, std::uint32_t sourceOffset, std::uint32_t destinationOffset) {
    const auto base = [&](std::size_t word) { return userData[word] | (static_cast<std::uint64_t>(userData[word + 1] & 0xffffu) << 32u); };
    const auto elements = std::min<std::uint64_t>(std::uint64_t{groups} * 64u, count);
    if (elements == 0 || std::uint64_t{sourceOffset} + elements > userData[2] || std::uint64_t{destinationOffset} + elements > userData[6]) return std::nullopt;
    const StreamCopy copy{base(0) + std::uint64_t{sourceOffset} * 16u, base(4) + std::uint64_t{destinationOffset} * 16u, static_cast<std::size_t>(elements) * 16u};
    if (copy.bytes > (16u << 20u) || copy.source % 16 != 0 || copy.destination % 16 != 0) return std::nullopt;
    return copy;
}

void Driver::countCopy(int path, std::size_t bytes, std::chrono::steady_clock::time_point started, std::chrono::steady_clock::time_point locked, const VulkanDevice::CopyOutcome* outcome) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (path < 0 || path >= CopyPaths) return;
    copyPathCounts[path].fetch_add(1, std::memory_order_relaxed);
    if (!profile) return;
    using Outcome = VulkanDevice::CopyOutcome;
    static AgcDriver::Mutex countsMutex;
    static std::uint64_t counts[CopyPaths] = {};
    static std::uint64_t refused[Outcome::Refusals] = {};
    static std::uint64_t cpuBytes = 0, gpuBytes = 0, aliasedBytes = 0, syncs = 0, settledBySignal = 0, sourceWaits = 0;
    static double syncedMs = 0, totalMs = 0, lockWaitMs = 0, sourceWaitMs = 0;
    static auto lastReport = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard lock(countsMutex);
    ++counts[path];
    if (path == CopyCpu) cpuBytes += bytes;
    if (path == CopyGpu) gpuBytes += bytes;
    if (path == CopyAliased) aliasedBytes += bytes;
    if (outcome != nullptr) {
        if (outcome->synced) {
            ++syncs;
            syncedMs += outcome->syncMs;
        }
        if (outcome->reason > Outcome::None && outcome->reason < Outcome::Refusals) ++refused[outcome->reason];
        if (outcome->sourceSettledBySignal) ++settledBySignal;
        if (outcome->waitedForSource) {
            ++sourceWaits;
            sourceWaitMs += outcome->waitMs;
        }
    }
    totalMs += std::chrono::duration<double, std::milli>(now - started).count();
    lockWaitMs += std::chrono::duration<double, std::milli>(locked - started).count();
    if (now - lastReport < std::chrono::seconds(10)) return;
    lastReport = now;
    std::uint64_t matched = 0;
    for (const auto count : counts) matched += count;
    const auto verify = VulkanDevice::CopyVerifyCounts();
    const auto aliasing = VulkanDevice::CopyAliasCounts();

    const auto known = ShaderMemory::KnownValues();
    const auto load = [](const std::atomic<std::uint64_t>& counter) { return static_cast<unsigned long long>(counter.load(std::memory_order_relaxed)); };
    AgcDriver::ProfilePrint_nid_no_patch("[copy] %llu copy kernels matched: cpu %llu (%.1f MiB; source settled by signal %llu), gpu %llu (%.0f MiB; %llu waited %.0f ms), aliased %llu (%.0f MiB; %llu destination images created; transfers instead: no source image %llu, shape %llu, refused %llu); refused cpu: size %llu, image %llu, shadow %llu, source pending %llu, source unsettled %llu, destination pending %llu, destination unsettled %llu, label %llu, reader %llu; kernel run instead: count record pending %llu, shape %llu, not imported %llu, overlapping %llu, inaccessible %llu, over gpu max %llu; waited for the source %llu / %.0f ms; verify: %llu verified, source changed %llu, destination changed %llu, reader missed %llu; known values: %llu entries, %llu reads served, %llu verified, %llu mismatches; took %.0f ms (%.0f ms waiting for the mutex)\n", static_cast<unsigned long long>(matched), static_cast<unsigned long long>(counts[CopyCpu]), cpuBytes / 1048576.0, static_cast<unsigned long long>(settledBySignal), static_cast<unsigned long long>(counts[CopyGpu]), gpuBytes / 1048576.0, static_cast<unsigned long long>(syncs), syncedMs, static_cast<unsigned long long>(counts[CopyAliased]), aliasedBytes / 1048576.0, static_cast<unsigned long long>(aliasing.created), static_cast<unsigned long long>(aliasing.noSource), static_cast<unsigned long long>(aliasing.shape), static_cast<unsigned long long>(aliasing.refused), static_cast<unsigned long long>(refused[Outcome::Size]), static_cast<unsigned long long>(refused[Outcome::Image]), static_cast<unsigned long long>(refused[Outcome::Shadow]), static_cast<unsigned long long>(refused[Outcome::SourcePending]), static_cast<unsigned long long>(refused[Outcome::SourceUnsettled]), static_cast<unsigned long long>(refused[Outcome::DestinationPending]), static_cast<unsigned long long>(refused[Outcome::DestinationUnsettled]), static_cast<unsigned long long>(refused[Outcome::Label]), static_cast<unsigned long long>(refused[Outcome::Reader]), static_cast<unsigned long long>(counts[CopyRecordPending]), static_cast<unsigned long long>(counts[CopyShape]), static_cast<unsigned long long>(counts[CopyNotImported]), static_cast<unsigned long long>(counts[CopyOverlapping]), static_cast<unsigned long long>(counts[CopyInaccessible]), static_cast<unsigned long long>(counts[CopyOverGpuMax]), static_cast<unsigned long long>(sourceWaits), sourceWaitMs, static_cast<unsigned long long>(verify.verified), static_cast<unsigned long long>(verify.sourceChanged), static_cast<unsigned long long>(verify.destinationChanged), static_cast<unsigned long long>(verify.readerMissed), load(knownValueEntries), load(knownValueReads), static_cast<unsigned long long>(known.verified) + load(knownValueVerified), static_cast<unsigned long long>(known.mismatches) + load(knownValueMismatches), totalMs, lockWaitMs);
}

void Driver::noteCopyWriter(std::uint64_t program, std::uint64_t begin, std::uint64_t end, std::uint32_t queue, std::span<const std::byte> value, std::uint64_t generation) {
    if (!(writeEvidenceEnabled() || traceCapSync())) return;
    std::shared_ptr<const std::vector<std::byte>> known;
    if (!value.empty() && value.size() == end - begin && generation != 0) {
        known = std::make_shared<const std::vector<std::byte>>(value.begin(), value.end());
        knownValueEntries.fetch_add(1, std::memory_order_relaxed);
    }
    std::lock_guard lock(writtenBuffersMutex);
    writtenBuffers.Push({known || !copyKnownValues() ? program : 0, begin, end, ++writtenBufferSerial, queue, false, std::move(known), generation});
}

bool Driver::copyKnownValues() {
    static const bool enabled = std::getenv("APS5_NO_COPY_KNOWN_VALUES") == nullptr;
    return enabled;
}

bool Driver::knownValueVerify() {
    static const bool verify = std::getenv("APS5_VERIFY_KNOWN_VALUES") != nullptr;
    return verify;
}

bool Driver::copyBuffer(QueueState& queue, std::uint32_t queueId, std::span<const std::uint32_t> packet, std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, const ShaderRecompiler::ShaderComputeStageInfo& compute, const std::shared_ptr<VulkanDevice>& localDevice, std::uint64_t programAddress) {
    const bool hashed = matchesCopyKernel(code, userData, compute);
    const bool indexed = !hashed && MatchesIndexedCopyKernel(code, userData, compute);
    const bool table = !hashed && !indexed && MatchesTableCopyKernel(code, userData, compute);
    const bool wide = !hashed && !indexed && !table && MatchesWideTableCopyKernel(code, userData, compute);
    const bool gcn = !hashed && !indexed && !table && !wide && MatchesGcnDwordCopyKernel(code, userData, compute);
    const bool stream = !hashed && !indexed && !table && !wide && !gcn;
    if (stream && !MatchesStreamCopyKernel(code, userData, compute)) return false;
    const auto started = std::chrono::steady_clock::now();
    static const std::size_t cpuMax = [] {
        if (std::getenv("APS5_NO_CPU_COPY") != nullptr) return std::size_t{0};
        const char* text = std::getenv("APS5_COPY_HLE_CPU_MAX");
        return text ? static_cast<std::size_t>(std::strtoull(text, nullptr, 10)) : std::size_t{262144};
    }();
    static const std::size_t gpuMax = [] {
        const char* text = std::getenv("APS5_COPY_HLE_GPU_MAX");
        return text ? static_cast<std::size_t>(std::strtoull(text, nullptr, 10)) : std::numeric_limits<std::size_t>::max();
    }();
    const auto base = [&](std::size_t word) { return userData[word] | (static_cast<std::uint64_t>(userData[word + 1] & 0xffffu) << 32u); };
    auto source = table || wide || gcn ? std::uint64_t{0} : base(0);
    auto destination = table || wide || gcn ? std::uint64_t{0} : base(4);
    const auto record = stream || table || wide || gcn ? std::uint64_t{0} : base(8);
    std::array<std::uint32_t, 3> groups{packet[1], packet[2], packet[3]};
    if ((packet[4] & 0x20u) != 0) {
        for (std::uint32_t axis = 0; axis < 3; ++axis) {
            const auto threads = std::max(readRegister(queue.shader, 0x207 + axis) & 0xffffu, 1u);
            groups[axis] = ThreadDimensionGroups(groups[axis], threads);
        }
    }
    const bool partial = (packet[4] & 0x20u) != 0 && packet[1] % 64u != 0;
    if (groups[1] != 1 || groups[2] != 1 || (partial && !hashed && !indexed)) {
        countCopy(CopyShape, 0, started, started);
        return false;
    }
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Copy);
    std::lock_guard gpuLock(GuestMemory::GpuMutex());
    const auto locked = std::chrono::steady_clock::now();

    recordLabelsForPacket(localDevice.get(), queueId);

    if (queueId == 0) localDevice->ReapRecorded();

    const auto labelPending = [&](std::uint64_t address, std::size_t bytes) {
        for (auto dword = address & ~std::uint64_t{3}; dword < address + bytes; dword += 4) {
            if (localDevice->PendingLabel(dword, 4, 0).has_value()) return true;
        }
        return false;
    };
    std::size_t bytes = 0;
    if (table || wide) {
        Graphics::FinishLeaseWrites();
        const auto tableAddress = base(0);
        const bool tableAccessible = GuestMemory::Accessible(reinterpret_cast<const void*>(tableAddress), 32);
        bool published = false;
        if (!tableAccessible || Graphics::Recorder::SnapshotWriteOverlaps(tableAddress, 32) || Graphics::StorageTexture::FlushPending(tableAddress, 32, nullptr, "table copy descriptors", Graphics::PublishScope::Whole, &published) || published || labelPending(tableAddress, 32)) {
            if (traceCopy()) traceCopyPending(tableAccessible ? "copy descriptors" : "inaccessible copy descriptors", tableAddress, 32, 0, 0, 0, localDevice);
            countCopy(CopyRecordPending, 0, started, locked);
            return false;
        }
        std::array<std::uint32_t, 8> descriptors{};
        std::memcpy(descriptors.data(), reinterpret_cast<const void*>(tableAddress), sizeof(descriptors));
        const auto range = wide ? WideTableCopyRange(descriptors, groups[0]) : TableCopyRange(descriptors, groups[0]);
        if (!range || (tableAddress < range->destination + range->bytes && range->destination < tableAddress + 32)) {
            countCopy(CopyShape, range ? range->bytes : 0, started, locked);
            return false;
        }
        source = range->source;
        destination = range->destination;
        bytes = range->bytes;
        static std::atomic<std::uint64_t> tableCopies{0};
        if ((tableCopies.fetch_add(1, std::memory_order_relaxed) & 0xfffu) == 0) std::fprintf(stderr, wide ? "[copyhle] wide table copy 0x%llx -> 0x%llx (0x%zx bytes), %llu so far\n" : "[copyhle] table copy 0x%llx -> 0x%llx (0x%zx bytes), %llu so far\n", static_cast<unsigned long long>(source), static_cast<unsigned long long>(destination), bytes, static_cast<unsigned long long>(tableCopies.load(std::memory_order_relaxed)));
    } else if (gcn) {
        const auto range = GcnDwordCopyRange(userData, groups[0]);
        if (!range) {
            countCopy(CopyShape, 0, started, locked);
            return false;
        }
        source = range->source;
        destination = range->destination;
        bytes = range->bytes;
    } else if (stream) {
        const auto range = StreamCopyRange(userData, groups[0]);
        if (!range) {
            countCopy(CopyShape, 0, started, locked);
            return false;
        }
        bytes = range->bytes;
    } else if (indexed) {
        Graphics::FinishLeaseWrites();
        const bool recordAccessible = GuestMemory::Accessible(reinterpret_cast<const void*>(record), 12);

        bool published = false;
        if (!recordAccessible || Graphics::Recorder::SnapshotWriteOverlaps(record, 12) || Graphics::StorageTexture::FlushPending(record, 12, nullptr, "indexed copy record", Graphics::PublishScope::Whole, &published) || published || labelPending(record, 12)) {
            if (traceCopy()) traceCopyPending(recordAccessible ? "copy record" : "inaccessible copy record", record, 12, source, destination, 0, localDevice);
            countCopy(CopyRecordPending, 0, started, locked);
            return false;
        }
        std::uint32_t count = 0, sourceOffset = 0, destinationOffset = 0;
        std::memcpy(&count, reinterpret_cast<const void*>(record), 4);
        std::memcpy(&sourceOffset, reinterpret_cast<const void*>(record + 4), 4);
        std::memcpy(&destinationOffset, reinterpret_cast<const void*>(record + 8), 4);
        const auto range = IndexedCopyRange(userData, groups[0], count, sourceOffset, destinationOffset);
        if (!range || (partial && count > packet[1]) || (record < range->destination + range->bytes && range->destination < record + 12)) {
            countCopy(CopyShape, range ? range->bytes : 0, started, locked);
            return false;
        }
        source = range->source;
        destination = range->destination;
        bytes = range->bytes;
    } else {
        const bool recordAccessible = GuestMemory::Accessible(reinterpret_cast<const void*>(record), 8);

        bool published = false;
        if (!recordAccessible || Graphics::Recorder::SnapshotWriteOverlaps(record, 8) || Graphics::StorageTexture::FlushPending(record, 8, nullptr, "buffer copy count", Graphics::PublishScope::Whole, &published) || published || labelPending(record, 8)) {
            if (traceCopy()) traceCopyPending(recordAccessible ? "count record" : "inaccessible count record", record, 8, source, destination, 0, localDevice);
            countCopy(CopyRecordPending, 0, started, locked);
            return false;
        }
        std::uint32_t count = 0, period = 0;
        std::memcpy(&count, reinterpret_cast<const void*>(record), 4);
        std::memcpy(&period, reinterpret_cast<const void*>(record + 4), 4);
        bytes = static_cast<std::size_t>(count) * 4u;

        if (count == 0 || period < count || (partial && count > packet[1]) || groups[0] != (count + 63u) / 64u || count > userData[2] || count > userData[6] || bytes > (16u << 20u) || source % 4 != 0 || destination % 4 != 0 || (record < destination + bytes && destination < record + 8)) {
            countCopy(CopyShape, bytes, started, locked);
            return false;
        }
    }
    if (source < destination + bytes && destination < source + bytes) {
        countCopy(CopyOverlapping, bytes, started, locked);
        return false;
    }
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(source), bytes) || !GuestMemory::Accessible(reinterpret_cast<const void*>(destination), bytes, true)) {
        countCopy(CopyInaccessible, bytes, started, locked);
        return false;
    }

    const auto outcome = localDevice->CopyBuffer(destination, source, bytes, cpuMax, gpuMax, copyKnownValues() ? KnownValueMaxBytes : 0, programAddress, queueId, [&](std::span<const std::byte> value, std::uint64_t generation) { noteCopyWriter(programAddress, destination, destination + bytes, queueId, value, generation); });
    countCopy(outcome.path, bytes, started, locked, &outcome);
    if (traceCopy() && bytes <= cpuMax && outcome.path != CopyCpu) traceCopyRefused(outcome, source, destination, bytes, localDevice);
    if (outcome.path == CopyNotImported || outcome.path == CopyOverGpuMax) return false;
    static const bool traceDccKeys = std::getenv("APS5_TRACE_DCC_KEYS") != nullptr;
    if (traceDccKeys) {
        char writer[96];
        std::snprintf(writer, sizeof(writer), "copy 0x%llx from 0x%llx", static_cast<unsigned long long>(programAddress), static_cast<unsigned long long>(source));
        const std::pair<std::uint64_t, std::uint64_t> range{destination, destination + bytes};
        Graphics::StorageTexture::TraceDccKeyWriters(writer, std::span(&range, 1));
    }
    Graphics::NoteCopyDestination(destination, bytes);

    if (outcome.path == CopyCpu) noteForeignWriter(destination, destination + bytes, queueId);
    return true;
}

void Driver::traceCopyRefused(const VulkanDevice::CopyOutcome& outcome, std::uint64_t source, std::uint64_t destination, std::size_t bytes, const std::shared_ptr<VulkanDevice>& localDevice) {
    using Outcome = VulkanDevice::CopyOutcome;
    static constexpr const char* rules[Outcome::Refusals] = {"none", "size", "pending image", "source pending", "source unsettled", "destination pending", "destination unsettled", "label", "reader", "shadowed"};
    static constexpr const char* readers[] = {"dispatch element", "gpu copy", "address-based", "indirect", "storage upload", "copy source"};
    if (outcome.reason == Outcome::SourcePending || outcome.reason == Outcome::SourceUnsettled) {
        traceCopyPending(rules[outcome.reason], source, bytes, source, destination, bytes, localDevice);
        return;
    }
    if (outcome.reason == Outcome::DestinationPending || outcome.reason == Outcome::DestinationUnsettled || outcome.reason == Outcome::Label) {
        traceCopyPending(rules[outcome.reason], destination, bytes, source, destination, bytes, localDevice);
        return;
    }
    static std::atomic<int> shown{0};
    if (shown.fetch_add(1) >= 160 || outcome.reason <= Outcome::None || outcome.reason >= Outcome::Refusals) return;
    if (outcome.reason == Outcome::Reader) {
        const auto kind = outcome.readerKind >= 0 && outcome.readerKind < 6 ? readers[outcome.readerKind] : "?";
        std::fprintf(stderr, "[copyhle] reader refused the CPU copy 0x%llx -> 0x%llx (0x%zx bytes): batch %llu%s of queue 0x%x reads the destination in place (%s)\n", static_cast<unsigned long long>(source), static_cast<unsigned long long>(destination), bytes, static_cast<unsigned long long>(outcome.readerSerial), outcome.readerOpen ? " (open)" : "", outcome.readerQueue, kind);
        return;
    }
    std::fprintf(stderr, "[copyhle] %s refused the CPU copy 0x%llx -> 0x%llx (0x%zx bytes)\n", rules[outcome.reason], static_cast<unsigned long long>(source), static_cast<unsigned long long>(destination), bytes);
}

bool Driver::traceCopy() {
    static const bool enabled = std::getenv("APS5_TRACE_COPY_HLE") != nullptr;
    return enabled;
}

void Driver::traceCopyPending(const char* what, std::uint64_t address, std::size_t bytes, std::uint64_t source, std::uint64_t destination, std::size_t copyBytes, const std::shared_ptr<VulkanDevice>& localDevice) {
    static std::atomic<int> shown{0};
    if (shown.fetch_add(1) >= 160) return;
    char pending[160];
    std::snprintf(pending, sizeof(pending), " no recorded write");
    if (auto* recorder = Graphics::Recorder::Active()) {
        if (const auto info = recorder->DescribePendingWrite(address, bytes)) {
            std::snprintf(pending, sizeof(pending), " batch %llu%s%s range 0x%llx+0x%llx (%zu batches to finish)", static_cast<unsigned long long>(info->serial), info->open ? " open" : "", info->signaled ? " signaled" : " unsignaled", static_cast<unsigned long long>(info->rangeBegin), static_cast<unsigned long long>(info->rangeEnd - info->rangeBegin), info->batchesToFinish);
        }
    }
    std::uint32_t labels = 0;
    for (auto dword = address & ~std::uint64_t{3}; dword < address + bytes; dword += 4) {
        if (localDevice->PendingLabel(dword, 4, 0).has_value()) ++labels;
    }
    std::fprintf(stderr, "[copyhle] %s 0x%llx+0x%zx pending (copy 0x%llx -> 0x%llx, 0x%zx bytes):%s; label dwords %u; writers:%s\n", what, static_cast<unsigned long long>(address), bytes, static_cast<unsigned long long>(source), static_cast<unsigned long long>(destination), copyBytes, pending, labels, describeWriters(address, address + bytes).c_str());
}

}
