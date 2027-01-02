#include "prx/libSceAgcDriver/Execution/include/DeviceFault.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

int faultCalls = 0;
bool faultFails = false;
VkResult faultDataResult = VK_SUCCESS;
std::uint32_t faultDataAddressCount = 2;
std::uint64_t faultDataVendorBinarySize = 0;

VKAPI_ATTR VkResult VKAPI_CALL MockFaultInfo(VkDevice, VkDeviceFaultCountsEXT* counts, VkDeviceFaultInfoEXT* info) {
    ++faultCalls;
    if (faultFails) return VK_ERROR_DEVICE_LOST;
    if (info == nullptr) {
        counts->addressInfoCount = 2;
        counts->vendorInfoCount = 1;
        counts->vendorBinarySize = 4096;
        return VK_SUCCESS;
    }
    Require(counts->vendorBinarySize == 0, "the vendor binary was requested");
    Require(counts->addressInfoCount == 2 && info->pAddressInfos != nullptr, "the address array was not passed");
    Require(counts->vendorInfoCount == 1 && info->pVendorInfos != nullptr, "the vendor array was not passed");
    std::memset(info->description, 'd', sizeof(info->description));
    std::memcpy(info->description, "page fault", 10);
    info->description[10] = '\0';
    info->pAddressInfos[0] = {VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT, 0x1234000ull, 0x1000ull};
    info->pAddressInfos[1] = {VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_FAULT_EXT, 0xabcdull, 0x3ull};
    std::memset(info->pVendorInfos[0].description, 'v', sizeof(info->pVendorInfos[0].description));
    info->pVendorInfos[0].vendorFaultCode = 0x77ull;
    info->pVendorInfos[0].vendorFaultData = 0x88ull;
    counts->addressInfoCount = faultDataAddressCount;
    counts->vendorBinarySize = faultDataVendorBinarySize;
    return faultDataResult;
}

std::uint32_t checkpointCount = 0;

VKAPI_ATTR void VKAPI_CALL MockCheckpointData(VkQueue, std::uint32_t* count, VkCheckpointDataNV* data) {
    if (data == nullptr) {
        *count = checkpointCount;
        return;
    }
    Require(*count == checkpointCount, "the checkpoint array has the wrong size");
    for (std::uint32_t i = 0; i < *count; ++i) {
        Require(data[i].sType == VK_STRUCTURE_TYPE_CHECKPOINT_DATA_NV, "checkpoint entries were not initialised");
        data[i].stage = i == 0 ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
        data[i].pCheckpointMarker = reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x10000ull + i * 0x100ull));
    }
}

AgcDriver::FaultToken checkpointToken = 0;

VkCommandBuffer emitCmd = VK_NULL_HANDLE;
const void* emitMarker = nullptr;
std::uint32_t emitCalls = 0;

VKAPI_ATTR void VKAPI_CALL MockEmitCheckpoint(VkCommandBuffer commands, const void* marker) {
    ++emitCalls;
    emitCmd = commands;
    emitMarker = marker;
}

VKAPI_ATTR void VKAPI_CALL MockTokenCheckpointData(VkQueue, std::uint32_t* count, VkCheckpointDataNV* data) {
    if (data == nullptr) {
        *count = 1;
        return;
    }
    Require(*count == 1, "the token checkpoint array has the wrong size");
    Require(data[0].sType == VK_STRUCTURE_TYPE_CHECKPOINT_DATA_NV, "token checkpoint entries were not initialised");
    data[0].stage = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    data[0].pCheckpointMarker = reinterpret_cast<void*>(static_cast<std::uintptr_t>(checkpointToken));
}

void ClaimBracketToken(AgcDriver::FaultTokenRing& ring, AgcDriver::FaultToken token, std::uint64_t serial, std::uint64_t program, std::uint64_t variant, const char* desc) {
    AgcDriver::FaultTokenEntry slot;
    slot.submitSerial = serial;
    slot.programAddress = program;
    slot.variantId = variant;
    std::snprintf(slot.desc, sizeof(slot.desc), "%s", desc);
    slot.stage = 0;
    slot.argBuffer = 0;
    slot.argOffset = 0;
    slot.argStride = 0;
    for (std::uint32_t i = 0; i < 4; ++i) slot.argWords[i] = 0;
    slot.argCount = 0;
    Require(ring.Publish(token, slot), "the claimed token has no slot");
}

void ClaimBracketTokenWithArgs(AgcDriver::FaultTokenRing& ring, AgcDriver::FaultToken token, std::uint64_t serial, std::uint64_t program, std::uint64_t variant, const char* desc, std::uint32_t stage, std::uint64_t argBuffer, std::uint32_t argOffset, std::uint32_t argStride, const std::uint32_t* argWords, std::uint32_t argCount, std::uint32_t queue = 0, std::uint64_t recorderId = 0) {
    AgcDriver::FaultTokenEntry slot;
    slot.submitSerial = serial;
    slot.programAddress = program;
    slot.variantId = variant;
    std::snprintf(slot.desc, sizeof(slot.desc), "%s", desc);
    slot.stage = stage;
    slot.argBuffer = argBuffer;
    slot.argOffset = argOffset;
    slot.argStride = argStride;
    for (std::uint32_t i = 0; i < 4; ++i) slot.argWords[i] = 0;
    const std::uint32_t words = argCount < 4 ? argCount : 4;
    for (std::uint32_t i = 0; i < words; ++i) slot.argWords[i] = argWords[i];
    slot.argCount = words;
    slot.queue = queue;
    slot.recorderId = recorderId;
    Require(ring.Publish(token, slot), "the claimed token has no slot");
}

AgcDriver::DeviceFaultResidencyProbe ResidencyProbeUnboundNow(std::uint64_t va) {
    static_cast<void>(va);
    AgcDriver::DeviceFaultResidencyProbe probe{};
    probe.boundNow = false;
    return probe;
}

VkDevice FakeDevice() {
    return reinterpret_cast<VkDevice>(static_cast<std::uintptr_t>(0x1000));
}

VkQueue FakeQueue() {
    return reinterpret_cast<VkQueue>(static_cast<std::uintptr_t>(0x2000));
}

void Diagnostics() {
    using AgcDriver::ChooseDeviceDiagnostics;
    constexpr VkDeviceDiagnosticsConfigFlagsNV all = VK_DEVICE_DIAGNOSTICS_CONFIG_ENABLE_SHADER_DEBUG_INFO_BIT_NV | VK_DEVICE_DIAGNOSTICS_CONFIG_ENABLE_RESOURCE_TRACKING_BIT_NV | VK_DEVICE_DIAGNOSTICS_CONFIG_ENABLE_AUTOMATIC_CHECKPOINTS_BIT_NV | VK_DEVICE_DIAGNOSTICS_CONFIG_ENABLE_SHADER_ERROR_REPORTING_BIT_NV;
    for (const bool configSupported : {false, true}) {
        for (const bool checkpointsSupported : {false, true}) {
            const auto off = ChooseDeviceDiagnostics(false, configSupported, checkpointsSupported);
            Require(!off.config && !off.checkpoints && off.flags == 0, "diagnostics were chosen without APS5_NV_DIAGNOSTICS");
        }
    }
    for (const bool checkpointsSupported : {false, true}) {
        const auto unsupported = ChooseDeviceDiagnostics(true, false, checkpointsSupported);
        Require(!unsupported.config && !unsupported.checkpoints && unsupported.flags == 0, "diagnostics were chosen on a device without VK_NV_device_diagnostics_config");
    }
    const auto alone = ChooseDeviceDiagnostics(true, true, false);
    Require(alone.config && !alone.checkpoints && alone.flags == all, "the diagnostics config without checkpoint support did not enable every crash-dump flag alone");
    const auto both = ChooseDeviceDiagnostics(true, true, true);
    Require(both.config && both.checkpoints && both.flags == all, "the diagnostics config did not add the diagnostic checkpoints the device supports");
}

void FaultInfo() {
    faultCalls = 0;
    faultFails = false;
    faultDataResult = VK_SUCCESS;
    faultDataAddressCount = 2;
    faultDataVendorBinarySize = 0;
    const auto lines = AgcDriver::DeviceFaultReport(FakeDevice(), MockFaultInfo, VK_NULL_HANDLE, nullptr);
    Require(faultCalls == 2, "the fault info was not queried for counts and then for data");
    Require(lines.size() == 4, "the report does not have a result, two addresses and a vendor line");
    Require(lines[0] == "[device-fault] result 0: page fault", "the description line changed");
    Require(lines[1] == "[device-fault] read invalid at 0x1234000 (precision 0x1000)", "the read fault line changed");
    Require(lines[2] == "[device-fault] instruction pointer fault at 0xabcd (precision 0x3)", "the instruction pointer line changed");
    Require(lines[3] == "[device-fault] vendor: " + std::string(VK_MAX_DESCRIPTION_SIZE, 'v') + " (code 0x77, data 0x88)", "an unterminated vendor description was not bounded");
}

void FaultInfoFails() {
    faultCalls = 0;
    faultFails = true;
    const auto lines = AgcDriver::DeviceFaultReport(FakeDevice(), MockFaultInfo, VK_NULL_HANDLE, nullptr);
    Require(faultCalls == 1, "a failed count query was followed by a data query");
    Require(lines.size() == 1 && lines[0] == "[device-fault] vkGetDeviceFaultInfoEXT reported nothing", "a failed query was not reported");
}

void Checkpoints() {
    checkpointCount = 2;
    auto lines = AgcDriver::DeviceFaultReport(VK_NULL_HANDLE, nullptr, FakeQueue(), MockCheckpointData);
    Require(lines.size() == 2, "each checkpoint gets one line");
    Require(lines[0] == "[device-fault] checkpoint: program 0x10000 at stage 0x1", "the first checkpoint line changed");
    Require(lines[1] == "[device-fault] checkpoint: program 0x10100 at stage 0x2000", "the second checkpoint line changed");
    checkpointCount = 0;
    lines = AgcDriver::DeviceFaultReport(VK_NULL_HANDLE, nullptr, FakeQueue(), MockCheckpointData);
    Require(lines.size() == 1 && lines[0] == "[device-fault] no checkpoint reached", "an empty checkpoint list was not reported");
}

void Nothing() {
    faultCalls = 0;
    Require(AgcDriver::DeviceFaultReport(FakeDevice(), nullptr, FakeQueue(), nullptr).empty(), "a device without either extension reported something");
    Require(faultCalls == 0, "the fault info was queried without the extension");
}

std::vector<ShaderRecompiler::BdaAbi::Range> SnapshotRanges() {
    return {
        {0x10000ull, 0x11000ull, 0x10000ull, ShaderRecompiler::BdaAbi::Read, 0},
        {0x12000ull, 0x13000ull, 0x12000ull, ShaderRecompiler::BdaAbi::Read | ShaderRecompiler::BdaAbi::Write, 0},
    };
}

void SubmissionSnapshots() {
    AgcDriver::SubmissionSnapshots snapshots;
    Require(!snapshots.Find(0).has_value(), "serial zero found a snapshot");
    Require(!snapshots.Find(7).has_value(), "a missing serial found a snapshot");
    const auto ranges = std::make_shared<const std::vector<ShaderRecompiler::BdaAbi::Range>>(SnapshotRanges());
    snapshots.NoteSubmit(0, 9, ranges);
    Require(!snapshots.Find(0).has_value(), "serial zero kept a snapshot");
    snapshots.NoteSubmit(7, 3, ranges);
    const auto found = snapshots.Find(7);
    Require(found.has_value() && found->submitSerial == 7 && found->spaceSerial == 3 && found->ranges == ranges, "the noted snapshot was not found");
    snapshots.NoteSubmit(7 + AgcDriver::SubmissionSnapshots::Capacity, 4, ranges);
    Require(!snapshots.Find(7).has_value(), "an evicted serial kept its snapshot");
    const auto evictor = snapshots.Find(7 + AgcDriver::SubmissionSnapshots::Capacity);
    Require(evictor.has_value() && evictor->spaceSerial == 4 && evictor->ranges == ranges, "the evicting snapshot was not found");
    snapshots.NoteSubmit(0x100000005ull, 5, ranges);
    Require(!snapshots.Find(5).has_value(), "a truncated marker matched a wider serial");
    Require(snapshots.Find(0x100000005ull).has_value(), "a wide serial was not found exactly");
}

void SubmissionSnapshotsConcurrent() {
    AgcDriver::SubmissionSnapshots snapshots;
    std::atomic<bool> stop{false};
    std::atomic<bool> readersReady{false};
    std::atomic<std::uint64_t> published{0};
    std::thread writer([&] {
        while (!readersReady.load(std::memory_order_acquire)) std::this_thread::yield();
        for (std::uint64_t serial = 1; serial <= 500; ++serial) {
            auto owned = std::make_shared<std::vector<ShaderRecompiler::BdaAbi::Range>>();
            owned->push_back({serial * 0x1000ull, serial * 0x1000ull + 0x100ull, serial * 0x1000ull, ShaderRecompiler::BdaAbi::Read, 0});
            snapshots.NoteSubmit(serial, serial + 1, owned);
            published.store(serial, std::memory_order_release);
        }
        stop.store(true, std::memory_order_release);
    });
    auto reader = [&] {
        readersReady.store(true, std::memory_order_release);
        while (!stop.load(std::memory_order_acquire)) {
            const std::uint64_t serial = published.load(std::memory_order_acquire);
            if (serial == 0) continue;
            const auto found = snapshots.Find(serial);
            if (!found.has_value()) continue;
            Require(found->submitSerial == serial && found->spaceSerial == serial + 1 && found->ranges != nullptr && found->ranges->size() == 1 && (*found->ranges)[0].begin == serial * 0x1000ull, "a concurrent snapshot read mixed serials or ranges");
        }
    };
    std::thread first(reader);
    std::thread second(reader);
    writer.join();
    first.join();
    second.join();
    for (std::uint64_t serial = 500 - AgcDriver::SubmissionSnapshots::Capacity + 1; serial <= 500; ++serial) {
        const auto found = snapshots.Find(serial);
        Require(found.has_value() && found->submitSerial == serial && found->ranges != nullptr && (*found->ranges)[0].begin == serial * 0x1000ull, "a published snapshot was lost or mixed");
    }
    Require(!snapshots.Find(500 - AgcDriver::SubmissionSnapshots::Capacity).has_value(), "an evicted snapshot was still found");
}

void FaultRangeHit() {
    const auto snapshot = SnapshotRanges();
    const auto lines = AgcDriver::DeviceFaultRangeLines(VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT, 0x12abcull, 0x100ull, snapshot, 7, 3);
    Require(lines.size() == 1, "a contained fault range reports more than its owner");
    Require(lines[0] == "[device-fault] write invalid at 0x12abc (precision 0x100) in guest range [0x12000, 0x13000) read write (batch 7, space 3)", "the owner line changed");
}

void FaultRangeStraddle() {
    const auto snapshot = SnapshotRanges();
    const auto lines = AgcDriver::DeviceFaultRangeLines(VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT, 0x10fffull, 0x2000ull, snapshot, 7, 3);
    Require(lines.size() == 2, "a fault range escaping its point owner does not report the miss and the next range");
    Require(lines[0] == "[device-fault] write invalid at 0x10fff (precision 0x2000) has no guest owner in batch 7 (internal or unmapped)", "the miss line changed");
    Require(lines[1] == "[device-fault] next guest range [0x12000, 0x13000) read write starts 0x1 after the fault range", "the next range line changed");
}

void FaultRangeMiss() {
    const auto snapshot = SnapshotRanges();
    auto gap = AgcDriver::DeviceFaultRangeLines(VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT, 0x11800ull, 0, snapshot, 7, 3);
    Require(gap.size() == 3, "a fault in a gap does not report its neighbours");
    Require(gap[0] == "[device-fault] read invalid at 0x11800 (precision 0x0) has no guest owner in batch 7 (internal or unmapped)", "the gap miss line changed");
    Require(gap[1] == "[device-fault] previous guest range [0x10000, 0x11000) read ends 0x800 before the fault range", "the previous range line changed");
    Require(gap[2] == "[device-fault] next guest range [0x12000, 0x13000) read write starts 0x800 after the fault range", "the gap next line changed");
    auto low = AgcDriver::DeviceFaultRangeLines(VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT, 0x500ull, 0x100ull, snapshot, 7, 3);
    Require(low.size() == 2 && low[1] == "[device-fault] next guest range [0x10000, 0x11000) read starts 0xfa01 after the fault range", "a fault below every range misses its next range");
    auto high = AgcDriver::DeviceFaultRangeLines(VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT, 0x20000ull, 0, snapshot, 7, 3);
    Require(high.size() == 2 && high[1] == "[device-fault] previous guest range [0x12000, 0x13000) read write ends 0xd000 before the fault range", "a fault above every range misses its previous range");
    const std::vector<ShaderRecompiler::BdaAbi::Range> empty;
    auto none = AgcDriver::DeviceFaultRangeLines(VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT, 0x12000ull, 0, empty, 7, 3);
    Require(none.size() == 1 && none[0] == "[device-fault] read invalid at 0x12000 (precision 0x0) has no guest owner in batch 7 (internal or unmapped)", "an empty snapshot reports a neighbour");
}

void BatchSerialMismatch() {
    AgcDriver::SubmissionSnapshots snapshots;
    snapshots.NoteSubmit(7, 3, std::make_shared<const std::vector<ShaderRecompiler::BdaAbi::Range>>(SnapshotRanges()));
    const auto missing = AgcDriver::DeviceFaultBatchLines(VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT, 0x12abcull, 0x100ull, 8, snapshots);
    Require(missing.size() == 1 && missing[0] == "[device-fault] no guest snapshot for batch 8", "a serial without a snapshot was correlated");
    const auto hit = AgcDriver::DeviceFaultBatchLines(VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT, 0x12abcull, 0x100ull, 7, snapshots);
    Require(hit.size() == 1 && hit[0] == "[device-fault] write invalid at 0x12abc (precision 0x100) in guest range [0x12000, 0x13000) read write (batch 7, space 3)", "the batch snapshot was not correlated");
}

void BracketWindow() {
    AgcDriver::SubmissionSnapshots snapshots;
    snapshots.NoteSubmit(7, 3, std::make_shared<const std::vector<ShaderRecompiler::BdaAbi::Range>>(SnapshotRanges()));
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::FaultToken token = ring.Claim();
    Require(token != 0, "the claimed token is invalid");
    ClaimBracketToken(ring, token, 7, 0x12000ull, 9, "draw main");
    const AgcDriver::SubmitBracket bracket{7, 5, token, token};
    const auto lines = AgcDriver::DeviceFaultBatchLines(VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT, 0x12abcull, 0x100ull, 7, snapshots, bracket, ring);
    Require(lines.size() == 3, "a bracket window does not report the owner, the window and the token");
    Require(lines[0] == "[device-fault] write invalid at 0x12abc (precision 0x100) in guest range [0x12000, 0x13000) read write (batch 7, space 3)", "the batch snapshot was not correlated");
    Require(lines[1] == "[device-fault] bracket: last completed 5, in flight 7, first not started 8", "the serial window changed");
    char expected[256];
    std::snprintf(expected, sizeof(expected), "[device-fault] token %u in batch 7: program 0x12000 variant 9 draw main", static_cast<unsigned>(token));
    Require(lines[2] == expected, "the token line changed");
}

void BracketTokenMiss() {
    AgcDriver::SubmissionSnapshots snapshots;
    snapshots.NoteSubmit(7, 3, std::make_shared<const std::vector<ShaderRecompiler::BdaAbi::Range>>(SnapshotRanges()));
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::SubmitBracket bracket{7, 5, 0x0FFFFFFFu, 0x0FFFFFFFu};
    const auto lines = AgcDriver::DeviceFaultBatchLines(VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT, 0x12abcull, 0x100ull, 7, snapshots, bracket, ring);
    Require(lines.size() == 3, "a token miss does not report the owner, the window and the miss");
    Require(lines[0] == "[device-fault] write invalid at 0x12abc (precision 0x100) in guest range [0x12000, 0x13000) read write (batch 7, space 3)", "the batch snapshot was not correlated");
    Require(lines[1] == "[device-fault] bracket: last completed 5, in flight 7, first not started 8", "the serial window changed");
    char expected[256];
    std::snprintf(expected, sizeof(expected), "[device-fault] unknown token %u in batch 7", 0x0FFFFFFFu);
    Require(lines[2] == expected, "a token miss was not reported");
}

void BracketSerialMismatch() {
    AgcDriver::SubmissionSnapshots snapshots;
    snapshots.NoteSubmit(7, 3, std::make_shared<const std::vector<ShaderRecompiler::BdaAbi::Range>>(SnapshotRanges()));
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::SubmitBracket bracket{8, 5, 0, 0};
    const auto lines = AgcDriver::DeviceFaultBatchLines(VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT, 0x12abcull, 0x100ull, 8, snapshots, bracket, ring);
    Require(lines.size() == 2, "a serial mismatch does not report the miss and the window");
    Require(lines[0] == "[device-fault] no guest snapshot for batch 8", "a serial without a snapshot was correlated");
    Require(lines[1] == "[device-fault] bracket: last completed 5, in flight 8, first not started 9", "the mismatch window changed");
}

void BracketEmptyTokens() {
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::SubmitBracket bracket{7, 5, 0, 0};
    const auto lines = AgcDriver::DeviceFaultBracketLines(bracket, ring);
    Require(lines.size() == 1, "an empty token range does not report only the window");
    Require(lines[0] == "[device-fault] bracket: last completed 5, in flight 7, first not started 8", "the empty token window changed");
}

void FaultResultZero() {
    faultCalls = 0;
    faultFails = false;
    faultDataResult = VK_SUCCESS;
    faultDataAddressCount = 0;
    faultDataVendorBinarySize = 0;
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::SubmitBracket bracket{7, 5, 0, 0};
    const auto lines = AgcDriver::DeviceFaultReport(FakeDevice(), MockFaultInfo, VK_NULL_HANDLE, nullptr, 0, nullptr, bracket, ring);
    Require(faultCalls == 2, "a result-zero fault info was not queried for counts and then for data");
    Require(lines.size() == 5, "a result-zero fault does not report the window, the no-marker, the result, the vendor and the missing device data");
    Require(lines[0] == "[device-fault] bracket: last completed 5, in flight 7, first not started 8", "the result-zero window changed");
    Require(lines[1] == "[device-fault] no per-submit marker (submit serial unknown; markers need APS5_GPU_CHECKPOINTS on the main queue)", "a zero effective serial missed its no-marker line");
    Require(lines[2] == "[device-fault] result 0: page fault", "a zero result was not reported");
    Require(lines[3] == "[device-fault] vendor: " + std::string(VK_MAX_DESCRIPTION_SIZE, 'v') + " (code 0x77, data 0x88)", "the vendor line changed");
    Require(lines[4] == "[device-fault] no device-side fault data; CPU-side bracket only", "missing device-side data was not reported");
    faultDataAddressCount = 2;
}

void TokenCheckpoint() {
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::FaultToken token = ring.Claim();
    Require(token != 0, "the checkpoint token is invalid");
    ClaimBracketToken(ring, token, 7, 0x12000ull, 9, "draw main");
    checkpointToken = token;
    const AgcDriver::SubmitBracket bracket{7, 5, 0, 0};
    const auto lines = AgcDriver::DeviceFaultReport(VK_NULL_HANDLE, nullptr, FakeQueue(), MockTokenCheckpointData, 0, nullptr, bracket, ring);
    Require(lines.size() == 2, "a token checkpoint does not report the window and the checkpoint");
    Require(lines[0] == "[device-fault] bracket: last completed 5, in flight 7, first not started 8, queue 0x2000", "the checkpoint window changed");
    char expected[256];
    std::snprintf(expected, sizeof(expected), "[device-fault] checkpoint: token %u batch 7 queue 0x2000 program 0x12000 variant 9 draw main observed at bottom-of-pipe", static_cast<unsigned>(token));
    Require(lines[1] == expected, "the token checkpoint line changed");
    checkpointToken = 0;
}

void BatchBeginCheckpoint() {
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::FaultToken stale = ring.Claim();
    Require(stale != 0, "the stale token is invalid");
    const std::uint32_t words[4] = {1, 2, 3, 4};
    ClaimBracketTokenWithArgs(ring, stale, 3, 0x9000ull, 4, "stale text of an earlier draw", 0, 0x9000ull, 0, 16, words, 4);
    for (std::size_t i = 1; i < AgcDriver::FaultTokenRing::Capacity; ++i) ring.Claim();
    const AgcDriver::FaultToken token = AgcDriver::ClaimBatchBeginToken(ring, 7);
    Require(token != 0, "the batch-begin token is invalid");
    Require(!ring.Publish(stale, {}), "an earlier writer can overwrite a reused token slot");
    Require(static_cast<std::size_t>(token) % AgcDriver::FaultTokenRing::Capacity == static_cast<std::size_t>(stale) % AgcDriver::FaultTokenRing::Capacity, "the batch-begin token did not reuse the stale slot");
    const auto found = ring.Find(token);
    Require(found.has_value(), "the batch-begin token was not published");
    Require(found->submitSerial == 7 && found->programAddress == 0 && found->variantId == 0 && found->argCount == 0 && found->argBuffer == 0, "the batch-begin token kept fields of the earlier occupant of its slot");
    Require(std::strcmp(found->desc, "batch begin") == 0, "the batch-begin token description changed");
    checkpointToken = token;
    const AgcDriver::SubmitBracket bracket{7, 5, token, token};
    const auto lines = AgcDriver::DeviceFaultReport(VK_NULL_HANDLE, nullptr, FakeQueue(), MockTokenCheckpointData, 0, nullptr, bracket, ring);
    char expected[256];
    std::snprintf(expected, sizeof(expected), "[device-fault] checkpoint: token %u batch 7 queue 0x2000 program 0x0 variant 0 batch begin observed at bottom-of-pipe", static_cast<unsigned>(token));
    bool named = false;
    for (const auto& line : lines) named = named || line == expected;
    Require(named, "a device loss before the first draw does not name the batch by its begin token");
    checkpointToken = 0;
}

const void* kindMarker = nullptr;

VKAPI_ATTR void VKAPI_CALL MockKindCheckpointData(VkQueue, std::uint32_t* count, VkCheckpointDataNV* data) {
    if (data == nullptr) {
        *count = 1;
        return;
    }
    Require(*count == 1, "the kind checkpoint array has the wrong size");
    data[0].stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    data[0].pCheckpointMarker = const_cast<void*>(kindMarker);
}

void CheckpointKindMarkers() {
    for (std::uint32_t kind = 0; kind < static_cast<std::uint32_t>(AgcDriver::CheckpointKind::count); ++kind) {
        const auto marker = AgcDriver::CheckpointMarker(0xFFFFFFFFu, static_cast<AgcDriver::CheckpointKind>(kind));
        Require(static_cast<AgcDriver::FaultToken>(marker) == 0xFFFFFFFFu, "a command kind changed the marker's token");
        Require(AgcDriver::CheckpointKindOf(reinterpret_cast<const void*>(marker)) == static_cast<AgcDriver::CheckpointKind>(kind), "a command kind did not survive its marker");
    }
    Require(AgcDriver::CheckpointKindOf(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(0x1234u))) == AgcDriver::CheckpointKind::none, "a plain token marker decoded a command kind");
    const auto tag = AgcDriver::CheckpointTag << AgcDriver::CheckpointTagShift;
    const auto outOfRange = tag | (static_cast<std::uintptr_t>(0xFEu) << AgcDriver::CheckpointKindShift);
    Require(AgcDriver::CheckpointKindOf(reinterpret_cast<const void*>(outOfRange)) == AgcDriver::CheckpointKind::none, "an unknown command kind was not decoded as none");
    const auto highNibble = tag | (static_cast<std::uintptr_t>(0x13u) << AgcDriver::CheckpointKindShift);
    Require(AgcDriver::CheckpointKindOf(reinterpret_cast<const void*>(highNibble)) == AgcDriver::CheckpointKind::none, "a kind byte above the known kinds was decoded from its low bits");
    Require(AgcDriver::CheckpointKindOf(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(0x000001A2B3C4D5E6ull))) == AgcDriver::CheckpointKind::none, "a pointer-like marker from the driver decoded a command kind");
    Require(AgcDriver::CheckpointKindOf(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(AgcDriver::CheckpointMarker(7u, AgcDriver::CheckpointKind::barrier)) ^ (static_cast<std::uintptr_t>(1u) << 63u))) == AgcDriver::CheckpointKind::none, "a marker with another tag decoded a command kind");
    const char* const names[] = {"none", "draw", "dispatch", "copy", "blit", "clear", "fill", "update", "barrier", "render pass begin", "render pass end", "query", "execute commands", "command buffer begin", "command buffer end", "event", "wait events"};
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<std::size_t>(AgcDriver::CheckpointKind::count));
    for (std::uint32_t kind = 0; kind < static_cast<std::uint32_t>(AgcDriver::CheckpointKind::count); ++kind) {
        Require(std::strcmp(AgcDriver::CheckpointKindName(static_cast<AgcDriver::CheckpointKind>(kind)), names[kind]) == 0, "a command kind lost its name");
    }
}

void KindCheckpointOutsideRing() {
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    constexpr AgcDriver::FaultToken stale = 0x0FFFFFFFu;
    kindMarker = reinterpret_cast<const void*>(AgcDriver::CheckpointMarker(stale, AgcDriver::CheckpointKind::barrier));
    const auto lines = AgcDriver::DeviceFaultReport(VK_NULL_HANDLE, nullptr, FakeQueue(), MockKindCheckpointData, 0, nullptr, AgcDriver::SubmitBracket{}, ring);
    Require(lines.size() == 1, "a kind checkpoint after a token outside the ring does not report one line");
    char expected[256];
    std::snprintf(expected, sizeof(expected), "[device-fault] checkpoint: barrier after token %u, no longer in the ring, queue 0x2000 at stage 0x1", static_cast<unsigned>(stale));
    Require(lines[0] == expected, "a kind checkpoint after a token outside the ring did not name its command kind");
    const auto staged = AgcDriver::DeviceFaultReport(VK_NULL_HANDLE, nullptr, FakeQueue(), MockKindCheckpointData, 0, nullptr, AgcDriver::SubmitBracket{}, ring, static_cast<AgcDriver::DeviceFaultResidencyProbe (*)(std::uint64_t)>(nullptr));
    Require(staged.size() == 1 && staged[0] == expected, "a kind checkpoint after a token outside the ring did not name its command kind in the residency report");
    kindMarker = reinterpret_cast<const void*>(AgcDriver::CheckpointMarker(0, AgcDriver::CheckpointKind::copy));
    const auto first = AgcDriver::DeviceFaultReport(VK_NULL_HANDLE, nullptr, FakeQueue(), MockKindCheckpointData, 0, nullptr, AgcDriver::SubmitBracket{}, ring);
    const std::string none = "[device-fault] checkpoint: copy, no guest token before it on its command buffer, queue 0x2000 at stage 0x1";
    Require(first.size() == 1 && first[0] == none, "a kind checkpoint without a guest token before it changed its line");
    const auto firstStaged = AgcDriver::DeviceFaultReport(VK_NULL_HANDLE, nullptr, FakeQueue(), MockKindCheckpointData, 0, nullptr, AgcDriver::SubmitBracket{}, ring, static_cast<AgcDriver::DeviceFaultResidencyProbe (*)(std::uint64_t)>(nullptr));
    Require(firstStaged.size() == 1 && firstStaged[0] == none, "a kind checkpoint without a guest token before it changed its line in the residency report");
    kindMarker = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(stale));
    const auto unknown = AgcDriver::DeviceFaultReport(VK_NULL_HANDLE, nullptr, FakeQueue(), MockKindCheckpointData, 0, nullptr, AgcDriver::SubmitBracket{}, ring);
    std::snprintf(expected, sizeof(expected), "[device-fault] checkpoint: unknown token %u queue 0x2000 at stage 0x1", static_cast<unsigned>(stale));
    Require(unknown.size() == 1 && unknown[0] == expected, "a plain token outside the ring changed its line");
    kindMarker = nullptr;
}

void KindCheckpointInRing() {
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::FaultToken token = ring.Claim();
    Require(token != 0, "the kind checkpoint token is invalid");
    ClaimBracketToken(ring, token, 11, 0x1240000ull, 9, "dispatch 32x1x1");
    kindMarker = reinterpret_cast<const void*>(AgcDriver::CheckpointMarker(token, AgcDriver::CheckpointKind::barrier));
    const auto lines = AgcDriver::DeviceFaultReport(VK_NULL_HANDLE, nullptr, FakeQueue(), MockKindCheckpointData, 0, nullptr, AgcDriver::SubmitBracket{}, ring);
    Require(lines.size() == 1, "a kind checkpoint after a token in the ring does not report one line");
    char expected[256];
    std::snprintf(expected, sizeof(expected), "[device-fault] checkpoint: barrier after token %u batch 11 queue 0x2000 program 0x1240000 variant 9 dispatch 32x1x1 at stage 0x1", static_cast<unsigned>(token));
    Require(lines[0] == expected, "a kind checkpoint after a token in the ring lost the guest program");
    const auto staged = AgcDriver::DeviceFaultReport(VK_NULL_HANDLE, nullptr, FakeQueue(), MockKindCheckpointData, 0, nullptr, AgcDriver::SubmitBracket{}, ring, static_cast<AgcDriver::DeviceFaultResidencyProbe (*)(std::uint64_t)>(nullptr));
    Require(staged.size() == 1 && staged[0].rfind("[device-fault] checkpoint: barrier after token ", 0) == 0 && staged[0].find("program 0x1240000 variant 9 stage ") != std::string::npos, "a kind checkpoint after a token in the ring lost the guest program in the residency report");
    kindMarker = nullptr;
}

void ReportBracketOnly() {
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::SubmitBracket bracket{7, 5, 0, 0};
    const auto lines = AgcDriver::DeviceFaultReport(VK_NULL_HANDLE, nullptr, VK_NULL_HANDLE, nullptr, 0, nullptr, bracket, ring);
    Require(lines.size() == 2, "a report without device data does not report the window and the missing data");
    Require(lines[0] == "[device-fault] bracket: last completed 5, in flight 7, first not started 8", "the bracket-only window changed");
    Require(lines[1] == "[device-fault] no device-side fault data; CPU-side bracket only", "missing device-side data was not reported");
}

void ExtraQueueEmptyBracket() {
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::FaultToken token = ring.Claim();
    Require(token != 0, "the extra-queue token is invalid");
    ClaimBracketToken(ring, token, 7, 0x12000ull, 9, "draw main");
    checkpointToken = token;
    const AgcDriver::SubmitBracket bracket{};
    const auto lines = AgcDriver::DeviceFaultReport(VK_NULL_HANDLE, nullptr, FakeQueue(), MockTokenCheckpointData, 0, nullptr, bracket, ring);
    Require(lines.size() == 1, "an extra-queue report does not report only the checkpoint");
    char expected[256];
    std::snprintf(expected, sizeof(expected), "[device-fault] checkpoint: token %u batch 7 queue 0x2000 program 0x12000 variant 9 draw main observed at bottom-of-pipe", static_cast<unsigned>(token));
    Require(lines[0] == expected, "the extra-queue checkpoint line changed");
    checkpointToken = 0;
}

void TokenReuse() {
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    AgcDriver::FaultToken first = 0;
    for (std::size_t i = 0; i < AgcDriver::FaultTokenRing::Capacity + 5; ++i) {
        const AgcDriver::FaultToken token = ring.Claim();
        Require(token != 0, "the reuse token is invalid");
        if (i == 0) first = token;
        ClaimBracketToken(ring, token, 7, 0x12000ull, 9, "draw main");
    }
    Require(!ring.Find(first).has_value(), "an overwritten token still resolves");
}

void TokenEmission() {
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::FaultToken token = ring.Claim();
    Require(token != 0, "the emission token is invalid");
    ClaimBracketToken(ring, token, 7, 0x12000ull, 9, "draw main");
    emitCmd = VK_NULL_HANDLE;
    emitMarker = nullptr;
    emitCalls = 0;
    static VkCommandBuffer fakeCmd = reinterpret_cast<VkCommandBuffer>(static_cast<std::uintptr_t>(0xC0FFEE1));
    AgcDriver::Graphics::EmitNvCheckpointToken(fakeCmd, token, MockEmitCheckpoint);
    Require(emitCalls == 1, "the checkpoint backend was not called once");
    Require(emitCmd == fakeCmd, "the checkpoint backend got the wrong command buffer");
    Require(emitMarker == reinterpret_cast<const void*>(static_cast<std::uintptr_t>(token)), "the checkpoint backend got the wrong token");
    const auto found = ring.Find(token);
    Require(found.has_value() && found->token == token && found->submitSerial == 7, "an emitted token missed its ring entry");
}

void LiveResourceEmpty() {
    const auto lines = AgcDriver::LiveResourceRing::Instance().LinesFor(0x50000ull);
    Require(lines.empty(), "an empty live ring reports resources");
}

void LiveResourceHit() {
    AgcDriver::LiveResourceRing::Instance().Note(0x100000ull, 0x1000ull, "texture");
    AgcDriver::LiveResourceRing::Instance().Note(0x200000ull, 0x2000ull, "buffer");
    const auto lines = AgcDriver::LiveResourceRing::Instance().LinesFor(0x180000ull);
    Require(lines.size() == 2, "the nearest live resources were not listed");
    Require(lines[0] == "[device-fault] live resource 0x100000 size 0x1000 texture", "the nearest live resource changed");
    Require(lines[1] == "[device-fault] live resource 0x200000 size 0x2000 buffer", "the farther live resource changed");
}

void LiveResourceInReport() {
    AgcDriver::LiveResourceRing::Instance().Note(0x1230000ull, 0x10000ull, "texture");
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::SubmitBracket bracket{};
    const auto lines = AgcDriver::DeviceFaultReport(FakeDevice(), MockFaultInfo, VK_NULL_HANDLE, nullptr, 0, nullptr, bracket, ring);
    bool found = false;
    for (const auto& line : lines) {
        if (line == "[device-fault] live resource 0x1230000 size 0x10000 texture") {
            found = true;
            break;
        }
    }
    Require(found, "a fault report missed its covering live resource");
}

void BracketTrimsToLastEight() {
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    AgcDriver::FaultToken first = 0;
    for (int i = 0; i < 12; ++i) {
        const AgcDriver::FaultToken token = ring.Claim();
        Require(token != 0, "the trimming token is invalid");
        if (i == 0) first = token;
        ClaimBracketToken(ring, token, 7, 0x12000ull, 9, "draw main");
    }
    const AgcDriver::SubmitBracket bracket{7, 5, first, static_cast<AgcDriver::FaultToken>(static_cast<std::uint64_t>(first) + 11)};
    const auto lines = AgcDriver::DeviceFaultBracketLines(bracket, ring);
    Require(lines.size() == 10, "a twelve-token bracket does not report the window, eight tokens and the trim count");
    Require(lines[0] == "[device-fault] bracket: last completed 5, in flight 7, first not started 8", "the trimming window changed");
    for (int i = 0; i < 8; ++i) {
        char expected[256];
        std::snprintf(expected, sizeof(expected), "[device-fault] token %u in batch 7: program 0x12000 variant 9 draw main", static_cast<unsigned>(static_cast<std::uint64_t>(first) + 4 + static_cast<std::uint64_t>(i)));
        Require(lines[1 + i] == expected, "a trimmed bracket missed its last eight tokens");
    }
    Require(lines[9] == "[device-fault] 4 more bracket tokens", "a trimmed bracket missed its remainder count");
}

void BracketDerivedViaFindBracket() {
    AgcDriver::SubmissionSnapshots snapshots;
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::FaultToken token = ring.Claim();
    Require(token != 0, "the derived bracket token is invalid");
    ClaimBracketToken(ring, token, 7, 0x12000ull, 9, "draw main");
    checkpointToken = token;
    const auto ranges = std::make_shared<const std::vector<ShaderRecompiler::BdaAbi::Range>>(SnapshotRanges());
    const AgcDriver::SubmitBracket stored{7, 5, 0, 0};
    snapshots.NoteSubmit(7, 3, ranges, stored);
    const AgcDriver::SubmitBracket empty{};
    const auto lines = AgcDriver::DeviceFaultReport(VK_NULL_HANDLE, nullptr, FakeQueue(), MockTokenCheckpointData, 0, &snapshots, empty, ring);
    Require(lines.size() == 2, "a derived bracket does not report the window and the checkpoint");
    Require(lines[0] == "[device-fault] bracket: last completed 5, in flight 7, first not started 8, queue 0x2000", "the derived window changed");
    char expected[256];
    std::snprintf(expected, sizeof(expected), "[device-fault] checkpoint: token %u batch 7 queue 0x2000 program 0x12000 variant 9 draw main observed at bottom-of-pipe", static_cast<unsigned>(token));
    Require(lines[1] == expected, "the derived checkpoint line changed");
    checkpointToken = 0;
}

void EffectiveSerialZeroHasNoMarker() {
    faultCalls = 0;
    faultFails = false;
    faultDataResult = VK_SUCCESS;
    faultDataAddressCount = 0;
    faultDataVendorBinarySize = 0;
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::SubmitBracket bracket{};
    const auto lines = AgcDriver::DeviceFaultReport(FakeDevice(), MockFaultInfo, VK_NULL_HANDLE, nullptr, 0, nullptr, bracket, ring);
    bool found = false;
    for (const auto& line : lines) {
        if (line == "[device-fault] no per-submit marker (submit serial unknown; markers need APS5_GPU_CHECKPOINTS on the main queue)") {
            found = true;
            break;
        }
    }
    Require(found, "an effective-zero report missed its no-marker line");
    faultDataAddressCount = 2;
}

void FaultIncomplete() {
    faultCalls = 0;
    faultFails = false;
    faultDataResult = VK_INCOMPLETE;
    faultDataAddressCount = 5;
    faultDataVendorBinarySize = 0;
    const auto lines = AgcDriver::DeviceFaultReport(FakeDevice(), MockFaultInfo, VK_NULL_HANDLE, nullptr);
    Require(faultCalls == 2, "an incomplete fault info was not queried for counts and then for data");
    Require(lines.size() == 4, "an incomplete fault info does not report the addresses it returned");
    Require(lines[0] == "[device-fault] result 5: page fault", "an incomplete result was not reported");
    faultDataResult = VK_ERROR_DEVICE_LOST;
    const auto failed = AgcDriver::DeviceFaultReport(FakeDevice(), MockFaultInfo, VK_NULL_HANDLE, nullptr);
    Require(failed.size() == 1 && failed[0] == "[device-fault] vkGetDeviceFaultInfoEXT reported nothing", "a failed data query was not reported");
    faultDataResult = VK_SUCCESS;
    faultDataAddressCount = 2;
}

void VendorBinaryUntouched() {
    faultCalls = 0;
    faultFails = false;
    faultDataResult = VK_SUCCESS;
    faultDataAddressCount = 2;
    faultDataVendorBinarySize = 4096;
    const auto lines = AgcDriver::DeviceFaultReport(FakeDevice(), MockFaultInfo, VK_NULL_HANDLE, nullptr);
    Require(faultCalls == 2, "the fault info was not queried for counts and then for data");
    Require(lines.size() == 4, "a reported vendor binary changed the address report");
    Require(lines[1] == "[device-fault] read invalid at 0x1234000 (precision 0x1000)", "the read fault line changed");
    faultDataVendorBinarySize = 0;
}

void AddressKinds() {
    Require(std::strcmp(AgcDriver::DeviceFaultAddressKind(VK_DEVICE_FAULT_ADDRESS_TYPE_NONE_EXT), "none") == 0, "none");
    Require(std::strcmp(AgcDriver::DeviceFaultAddressKind(VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT), "write invalid") == 0, "write invalid");
    Require(std::strcmp(AgcDriver::DeviceFaultAddressKind(VK_DEVICE_FAULT_ADDRESS_TYPE_EXECUTE_INVALID_EXT), "execute invalid") == 0, "execute invalid");
    Require(std::strcmp(AgcDriver::DeviceFaultAddressKind(VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_UNKNOWN_EXT), "instruction pointer unknown") == 0, "instruction pointer unknown");
    Require(std::strcmp(AgcDriver::DeviceFaultAddressKind(VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_INVALID_EXT), "instruction pointer invalid") == 0, "instruction pointer invalid");
    Require(std::strcmp(AgcDriver::DeviceFaultAddressKind(static_cast<VkDeviceFaultAddressTypeEXT>(99)), "unknown") == 0, "an unknown kind");
}

void IndirectRoundTrip() {
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::FaultToken token = ring.Claim();
    Require(token != 0, "the indirect token is invalid");
    const std::uint32_t words[4] = {3, 1, 1, 0};
    ClaimBracketTokenWithArgs(ring, token, 7, 0x12000ull, 9, "dispatch indirect", static_cast<std::uint32_t>(AgcDriver::FaultStage::compute), 0x80000ull, 16, 12, words, 3);
    emitCmd = VK_NULL_HANDLE;
    emitMarker = nullptr;
    emitCalls = 0;
    static VkCommandBuffer fakeCmd = reinterpret_cast<VkCommandBuffer>(static_cast<std::uintptr_t>(0xC0FFEE2));
    AgcDriver::Graphics::EmitNvCheckpointToken(fakeCmd, token, MockEmitCheckpoint);
    Require(emitCalls == 1, "the indirect checkpoint backend was not called once");
    Require(emitCmd == fakeCmd, "the indirect checkpoint backend got the wrong command buffer");
    Require(emitMarker == reinterpret_cast<const void*>(static_cast<std::uintptr_t>(token)), "the indirect checkpoint backend got the wrong token");
    const auto found = ring.Find(token);
    Require(found.has_value() && found->token == token, "an indirect token missed its ring entry");
    Require(found->stage == static_cast<std::uint32_t>(AgcDriver::FaultStage::compute), "an indirect token lost its stage");
    Require(found->argBuffer == 0x80000ull && found->argOffset == 16 && found->argStride == 12 && found->argCount == 3, "an indirect token lost its args summary");
    Require(found->argWords[0] == 3 && found->argWords[1] == 1 && found->argWords[2] == 1 && found->argWords[3] == 0, "an indirect token lost its arg words");
    const AgcDriver::SubmitBracket bracket{7, 5, token, token};
    const auto lines = AgcDriver::DeviceFaultBracketLines(bracket, ring, VK_NULL_HANDLE, AgcDriver::DeviceFaultStageLinesTag{});
    Require(lines.size() == 3, "an indirect bracket does not report the window, the token and the args");
    char expectedToken[320];
    std::snprintf(expectedToken, sizeof(expectedToken), "[device-fault] token %u in batch 7: program 0x12000 variant 9 stage compute dispatch indirect", static_cast<unsigned>(token));
    Require(lines[1] == expectedToken, "the indirect token stage line changed");
    char expectedIndirect[192];
    std::snprintf(expectedIndirect, sizeof(expectedIndirect), "[device-fault] indirect token %u args 3 words from 0x80000+16 stride 12: 00000003 00000001 00000001 (record-time)", static_cast<unsigned>(token));
    Require(lines[2] == expectedIndirect, "the indirect args line changed");
}

std::uint64_t nowGuestAddress = 0;
bool nowGuestReadable = true;
AgcDriver::FaultToken nowCheckedToken = 0;
AgcDriver::DeviceFaultCheckedWords nowChecked = AgcDriver::DeviceFaultCheckedWords::none;

bool FakeGuestWords(std::uint64_t address, std::uint32_t* words, std::uint32_t count) noexcept {
    nowGuestAddress = address;
    if (!nowGuestReadable) return false;
    const std::uint32_t guest[3] = {0x400, 1, 1};
    for (std::uint32_t i = 0; i < count && i < 3; ++i) words[i] = guest[i];
    return true;
}

AgcDriver::DeviceFaultCheckedWords FakeCheckedWords(AgcDriver::FaultToken token, std::uint32_t* words, std::uint32_t count) noexcept {
    nowCheckedToken = token;
    if (nowChecked == AgcDriver::DeviceFaultCheckedWords::read) {
        const std::uint32_t stored[3] = {0x40, 1, 1};
        for (std::uint32_t i = 0; i < count && i < 3; ++i) words[i] = stored[i];
    }
    return nowChecked;
}

void IndirectNowLine() {
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::FaultToken token = ring.Claim();
    Require(token != 0, "the indirect-now token is invalid");
    const std::uint32_t words[4] = {3, 1, 1, 0};
    ClaimBracketTokenWithArgs(ring, token, 7, 0x12000ull, 9, "dispatch indirect", static_cast<std::uint32_t>(AgcDriver::FaultStage::compute), 0x80000ull, 16, 12, words, 3);
    const AgcDriver::SubmitBracket bracket{7, 5, token, token};
    const auto report = [&] { return AgcDriver::DeviceFaultBracketLines(bracket, ring, VK_NULL_HANDLE, AgcDriver::DeviceFaultStageLinesTag{}); };
    char recordTime[192];
    std::snprintf(recordTime, sizeof(recordTime), "[device-fault] indirect token %u args 3 words from 0x80000+16 stride 12: 00000003 00000001 00000001 (record-time)", static_cast<unsigned>(token));
    char expected[224];

    Require(report().size() == 3, "an indirect bracket printed a fault-time line with no reader installed");

    AgcDriver::deviceFaultGuestWords.store(&FakeGuestWords);
    nowGuestReadable = true;
    auto lines = report();
    Require(lines.size() == 4 && lines[2] == recordTime, "the fault-time line displaced the record-time line");
    std::snprintf(expected, sizeof(expected), "[device-fault] indirect token %u now: guest 0x80010 00000400 00000001 00000001", static_cast<unsigned>(token));
    Require(lines[3] == expected, "the guest-only fault-time line changed");
    Require(nowGuestAddress == 0x80010ull, "the guest words were not read at the argument address plus its offset");

    AgcDriver::deviceFaultCheckedWords.store(&FakeCheckedWords);
    nowChecked = AgcDriver::DeviceFaultCheckedWords::read;
    lines = report();
    std::snprintf(expected, sizeof(expected), "[device-fault] indirect token %u now: guest 0x80010 00000400 00000001 00000001; checked 00000040 00000001 00000001", static_cast<unsigned>(token));
    Require(lines.size() == 4 && lines[3] == expected, "the guest and checked fault-time line changed");
    Require(nowCheckedToken == token, "the checked words were asked for another token");

    nowChecked = AgcDriver::DeviceFaultCheckedWords::deviceLocal;
    nowGuestReadable = false;
    lines = report();
    std::snprintf(expected, sizeof(expected), "[device-fault] indirect token %u now: guest 0x80010 unreadable; checked: unavailable (device-local)", static_cast<unsigned>(token));
    Require(lines.size() == 4 && lines[3] == expected, "the unreadable and device-local fault-time line changed");

    nowChecked = AgcDriver::DeviceFaultCheckedWords::released;
    lines = report();
    std::snprintf(expected, sizeof(expected), "[device-fault] indirect token %u now: guest 0x80010 unreadable; checked: unavailable (released)", static_cast<unsigned>(token));
    Require(lines.size() == 4 && lines[3] == expected, "the released fault-time line changed");

    nowChecked = AgcDriver::DeviceFaultCheckedWords::none;
    lines = report();
    std::snprintf(expected, sizeof(expected), "[device-fault] indirect token %u now: guest 0x80010 unreadable", static_cast<unsigned>(token));
    Require(lines.size() == 4 && lines[3] == expected, "a dispatch with no checked buffer printed one");

    nowGuestReadable = true;
    nowChecked = AgcDriver::DeviceFaultCheckedWords::read;
    checkpointToken = token;
    const auto checkpointLines = AgcDriver::DeviceFaultReport(VK_NULL_HANDLE, nullptr, FakeQueue(), MockTokenCheckpointData, 0, nullptr, AgcDriver::SubmitBracket{7, 5, 0, 0}, ring, nullptr);
    checkpointToken = 0;
    std::snprintf(expected, sizeof(expected), "[device-fault] indirect token %u now: guest 0x80010 00000400 00000001 00000001; checked 00000040 00000001 00000001", static_cast<unsigned>(token));
    bool afterRecordTime = false;
    for (std::size_t i = 0; i + 1 < checkpointLines.size(); ++i) afterRecordTime = afterRecordTime || (checkpointLines[i] == recordTime && checkpointLines[i + 1] == expected);
    Require(afterRecordTime, "the checkpoint report does not follow the record-time args with the fault-time ones");

    const AgcDriver::FaultToken draw = ring.Claim();
    ClaimBracketTokenWithArgs(ring, draw, 7, 0x12000ull, 9, "draw indirect", static_cast<std::uint32_t>(AgcDriver::FaultStage::graphics), 0x80000ull, 0, 16, words, 4);
    const AgcDriver::SubmitBracket drawBracket{7, 5, draw, draw};
    Require(AgcDriver::DeviceFaultBracketLines(drawBracket, ring, VK_NULL_HANDLE, AgcDriver::DeviceFaultStageLinesTag{}).size() == 3, "an indirect draw printed fault-time dispatch words");

    AgcDriver::deviceFaultGuestWords.store(nullptr);
    AgcDriver::deviceFaultCheckedWords.store(nullptr);
}

void MeshStageLine() {
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::FaultToken token = ring.Claim();
    Require(token != 0, "the mesh token is invalid");
    const std::uint32_t words[4] = {};
    ClaimBracketTokenWithArgs(ring, token, 7, 0x13000ull, 11, "mesh main", static_cast<std::uint32_t>(AgcDriver::FaultStage::mesh), 0, 0, 0, words, 0);
    const AgcDriver::SubmitBracket bracket{7, 5, token, token};
    const auto lines = AgcDriver::DeviceFaultBracketLines(bracket, ring, VK_NULL_HANDLE, AgcDriver::DeviceFaultStageLinesTag{});
    Require(lines.size() == 2, "a mesh bracket does not report the window and the token");
    char expected[320];
    std::snprintf(expected, sizeof(expected), "[device-fault] token %u in batch 7: program 0x13000 variant 11 stage mesh mesh main", static_cast<unsigned>(token));
    Require(lines[1] == expected, "the mesh stage line changed");
    Require(std::strcmp(AgcDriver::DeviceFaultStageName(static_cast<std::uint32_t>(AgcDriver::FaultStage::mesh)), "mesh") == 0, "mesh stage name changed");
    Require(std::strcmp(AgcDriver::DeviceFaultStageName(static_cast<std::uint32_t>(AgcDriver::FaultStage::task)), "task") == 0, "task stage name changed");
    Require(std::strcmp(AgcDriver::DeviceFaultStageName(static_cast<std::uint32_t>(AgcDriver::FaultStage::compute)), "compute") == 0, "compute stage name changed");
    Require(std::strcmp(AgcDriver::DeviceFaultStageName(static_cast<std::uint32_t>(AgcDriver::FaultStage::graphics)), "graphics") == 0, "graphics stage name changed");
    Require(std::strcmp(AgcDriver::DeviceFaultStageName(static_cast<std::uint32_t>(AgcDriver::FaultStage::copy)), "copy") == 0, "copy stage name changed");
    Require(std::strcmp(AgcDriver::DeviceFaultStageName(static_cast<std::uint32_t>(AgcDriver::FaultStage::unknown)), "unknown") == 0, "unknown stage name changed");
}

void ResidencyNeverBound() {
    AgcDriver::SubmissionSnapshots snapshots;
    snapshots.NoteSubmit(7, 3, std::make_shared<const std::vector<ShaderRecompiler::BdaAbi::Range>>(SnapshotRanges()));
    AgcDriver::DeviceFaultResidencyProbe probe{};
    probe.boundNow = false;
    const auto lines = AgcDriver::DeviceFaultResidencyLines(0x50000ull, 7, &snapshots, probe);
    Require(lines.size() == 1 && lines[0] == "[device-fault] residency 0x50000 never bound", "a never-bound address missed its verdict");
}

void ResidencyNoHistory() {
    AgcDriver::SubmissionSnapshots snapshots;
    snapshots.NoteSubmit(7, 3, std::make_shared<const std::vector<ShaderRecompiler::BdaAbi::Range>>(SnapshotRanges()));
    AgcDriver::DeviceFaultResidencyProbe probe{};
    probe.boundNow = false;
    const auto lines = AgcDriver::DeviceFaultResidencyLines(0x50000ull, 0, &snapshots, probe);
    Require(lines.size() == 1 && lines[0] == "[device-fault] residency 0x50000 unknown", "an address without history claimed never bound");
}

void ResidencyEvictedWithSerial() {
    AgcDriver::DeviceFaultResidencyProbe probe{};
    probe.boundNow = true;
    probe.evicted = true;
    probe.evictedAtSerial = 7;
    const auto lines = AgcDriver::DeviceFaultResidencyLines(0x12000ull, 7, nullptr, probe);
    Require(lines.size() == 1 && lines[0] == "[device-fault] residency 0x12000 evicted at serial 7", "an evicted address missed its serial");
}

void ResidencyEvictedFallback() {
    AgcDriver::DeviceFaultResidencyProbe probe{};
    probe.boundNow = true;
    probe.evicted = true;
    probe.evictedAtSerial = 0;
    const auto lines = AgcDriver::DeviceFaultResidencyLines(0x12000ull, 7, nullptr, probe);
    Require(lines.size() == 1 && lines[0] == "[device-fault] residency 0x12000 evicted", "an evicted address without a serial missed its fallback");
}

void ResidencyImportInFlight() {
    AgcDriver::DeviceFaultResidencyProbe probe{};
    probe.boundNow = true;
    probe.importInFlight = true;
    const auto lines = AgcDriver::DeviceFaultResidencyLines(0x12000ull, 7, nullptr, probe);
    Require(lines.size() == 1 && lines[0] == "[device-fault] residency 0x12000 import in flight", "an import in flight missed its verdict");
}

void ResidencyWriteWatchRefused() {
    AgcDriver::DeviceFaultResidencyProbe probe{};
    probe.boundNow = true;
    probe.writeWatchRefused = true;
    const auto lines = AgcDriver::DeviceFaultResidencyLines(0x12000ull, 7, nullptr, probe);
    Require(lines.size() == 1 && lines[0] == "[device-fault] residency 0x12000 write-watch refused", "a write-watch refusal missed its verdict");
}

void ResidencyUnknown() {
    AgcDriver::SubmissionSnapshots snapshots;
    snapshots.NoteSubmit(7, 3, std::make_shared<const std::vector<ShaderRecompiler::BdaAbi::Range>>(SnapshotRanges()));
    AgcDriver::DeviceFaultResidencyProbe probe{};
    probe.boundNow = true;
    const auto lines = AgcDriver::DeviceFaultResidencyLines(0x50000ull, 7, &snapshots, probe);
    Require(lines.size() == 1 && lines[0] == "[device-fault] residency 0x50000 unknown", "an unknown address missed its verdict");
}

std::vector<VkDeviceFaultAddressInfoEXT> typedFaultAddresses;
std::vector<std::uint64_t> probedAddresses;

VKAPI_ATTR VkResult VKAPI_CALL MockTypedFaultInfo(VkDevice, VkDeviceFaultCountsEXT* counts, VkDeviceFaultInfoEXT* info) {
    if (info == nullptr) {
        counts->addressInfoCount = static_cast<std::uint32_t>(typedFaultAddresses.size());
        counts->vendorInfoCount = 0;
        counts->vendorBinarySize = 0;
        return VK_SUCCESS;
    }
    Require(counts->addressInfoCount == typedFaultAddresses.size(), "the typed address array has the wrong size");
    std::memset(info->description, 0, sizeof(info->description));
    std::memcpy(info->description, "page fault", 10);
    for (std::size_t i = 0; i < typedFaultAddresses.size(); ++i) info->pAddressInfos[i] = typedFaultAddresses[i];
    return VK_SUCCESS;
}

AgcDriver::DeviceFaultResidencyProbe ResidencyProbeRecorded(std::uint64_t va) {
    probedAddresses.push_back(va);
    return AgcDriver::DeviceFaultResidencyProbe{};
}

std::string FaultEntryHeader(const VkDeviceFaultAddressInfoEXT& entry) {
    char header[128];
    std::snprintf(header, sizeof(header), "[device-fault] %s at 0x%llx (precision 0x%llx)", AgcDriver::DeviceFaultAddressKind(entry.addressType), static_cast<unsigned long long>(entry.reportedAddress), static_cast<unsigned long long>(entry.addressPrecision));
    return header;
}

std::vector<std::vector<std::string>> FaultEntryLines(const std::vector<std::string>& lines) {
    std::vector<std::vector<std::string>> entries;
    std::size_t at = 0;
    for (std::size_t k = 0; k < typedFaultAddresses.size(); ++k) {
        const std::string header = FaultEntryHeader(typedFaultAddresses[k]);
        while (at < lines.size() && lines[at] != header) ++at;
        Require(at < lines.size(), "a fault entry lost its header line or its order");
        ++at;
        const std::string next = k + 1 < typedFaultAddresses.size() ? FaultEntryHeader(typedFaultAddresses[k + 1]) : std::string();
        std::vector<std::string> entry;
        while (at < lines.size() && lines[at] != next) entry.push_back(lines[at++]);
        entries.push_back(entry);
    }
    return entries;
}

void MemoryAddressKinds() {
    Require(AgcDriver::DeviceFaultIsMemoryAddress(VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT), "a read fault is not a memory address");
    Require(AgcDriver::DeviceFaultIsMemoryAddress(VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT), "a write fault is not a memory address");
    Require(AgcDriver::DeviceFaultIsMemoryAddress(VK_DEVICE_FAULT_ADDRESS_TYPE_EXECUTE_INVALID_EXT), "an execute fault is not a memory address");
    Require(!AgcDriver::DeviceFaultIsMemoryAddress(VK_DEVICE_FAULT_ADDRESS_TYPE_NONE_EXT), "an entry without an address is a memory address");
    Require(!AgcDriver::DeviceFaultIsMemoryAddress(VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_UNKNOWN_EXT), "an unknown instruction pointer is a memory address");
    Require(!AgcDriver::DeviceFaultIsMemoryAddress(VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_INVALID_EXT), "an invalid instruction pointer is a memory address");
    Require(!AgcDriver::DeviceFaultIsMemoryAddress(VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_FAULT_EXT), "a faulting instruction pointer is a memory address");
    Require(!AgcDriver::DeviceFaultIsMemoryAddress(VK_DEVICE_FAULT_ADDRESS_TYPE_MAX_ENUM_EXT), "an unknown address type is a memory address");
}

void InstructionPointerEntriesSkipLookups() {
    AgcDriver::LiveResourceRing::Instance().Note(0x12000ull, 0x1000ull, "buffer");
    AgcDriver::SubmissionSnapshots snapshots;
    snapshots.NoteSubmit(9, 3, std::make_shared<const std::vector<ShaderRecompiler::BdaAbi::Range>>(SnapshotRanges()));
    typedFaultAddresses = {
        {VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_FAULT_EXT, 0x12abcull, 0x4ull},
        {VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT, 0x12abcull, 0x100ull},
        {VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_UNKNOWN_EXT, 0x50000ull, 0},
        {VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT, 0x50000ull, 0},
        {VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_INVALID_EXT, 0x10800ull, 0},
        {VK_DEVICE_FAULT_ADDRESS_TYPE_NONE_EXT, 0x10800ull, 0},
        {VK_DEVICE_FAULT_ADDRESS_TYPE_EXECUTE_INVALID_EXT, 0x10800ull, 0},
    };
    const bool memory[] = {false, true, false, true, false, false, true};
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::SubmitBracket bracket{};
    using Probe = AgcDriver::DeviceFaultResidencyProbe (*)(std::uint64_t);
    probedAddresses.clear();
    const auto probed = FaultEntryLines(AgcDriver::DeviceFaultReport(FakeDevice(), MockTypedFaultInfo, VK_NULL_HANDLE, nullptr, 9, &snapshots, bracket, ring, ResidencyProbeRecorded));
    Require(probedAddresses == std::vector<std::uint64_t>{0x12abcull, 0x50000ull, 0x10800ull}, "the residency probe did not run for exactly the memory-address entries");
    const auto unprobed = FaultEntryLines(AgcDriver::DeviceFaultReport(FakeDevice(), MockTypedFaultInfo, VK_NULL_HANDLE, nullptr, 9, &snapshots, bracket, ring, static_cast<Probe>(nullptr)));
    const auto withoutResidency = FaultEntryLines(AgcDriver::DeviceFaultReport(FakeDevice(), MockTypedFaultInfo, VK_NULL_HANDLE, nullptr, 9, &snapshots, bracket, ring));
    const auto plain = FaultEntryLines(AgcDriver::DeviceFaultReport(FakeDevice(), MockTypedFaultInfo, VK_NULL_HANDLE, nullptr, 9, &snapshots));
    for (std::size_t k = 0; k < typedFaultAddresses.size(); ++k) {
        const auto& entry = typedFaultAddresses[k];
        if (!memory[k]) {
            Require(probed[k].empty(), "an instruction-pointer entry got guest-range, live-resource or residency lines");
            Require(unprobed[k].empty(), "an instruction-pointer entry got lines without a residency probe");
            Require(withoutResidency[k].empty(), "an instruction-pointer entry got lines in the report without residency");
            Require(plain[k].empty(), "an instruction-pointer entry got lines in the plain report");
            continue;
        }
        const auto batch = AgcDriver::DeviceFaultBatchLines(entry.addressType, entry.reportedAddress, entry.addressPrecision, 9, snapshots);
        const auto live = AgcDriver::LiveResourceRing::Instance().LinesFor(entry.reportedAddress);
        const auto verdict = AgcDriver::DeviceFaultResidencyLines(entry.reportedAddress, 9, &snapshots, AgcDriver::DeviceFaultResidencyProbe{});
        Require(!batch.empty() && !live.empty() && !verdict.empty(), "a memory-address entry has nothing to look up");
        std::vector<std::string> expected = batch;
        expected.insert(expected.end(), live.begin(), live.end());
        Require(plain[k] == batch, "a memory-address entry lost its guest-range lines in the plain report");
        Require(withoutResidency[k] == expected, "a memory-address entry lost its guest-range or live-resource lines");
        char unknown[128];
        std::snprintf(unknown, sizeof(unknown), "[device-fault] residency 0x%llx unknown", static_cast<unsigned long long>(entry.reportedAddress));
        std::vector<std::string> expectedUnknown = expected;
        expectedUnknown.emplace_back(unknown);
        Require(unprobed[k] == expectedUnknown, "a memory-address entry lost its lookups without a residency probe");
        expected.insert(expected.end(), verdict.begin(), verdict.end());
        Require(probed[k] == expected, "a memory-address entry lost its guest-range, live-resource or residency lines");
    }
    Require(probed[3].back() == "[device-fault] residency 0x50000 never bound", "the unbound write fault lost its never-bound verdict");
    typedFaultAddresses.clear();
    probedAddresses.clear();
}

void InstructionPointerOnlyReport() {
    AgcDriver::SubmissionSnapshots snapshots;
    snapshots.NoteSubmit(9, 3, std::make_shared<const std::vector<ShaderRecompiler::BdaAbi::Range>>(SnapshotRanges()));
    typedFaultAddresses = {{VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_FAULT_EXT, 0x12abcull, 0x4ull}};
    probedAddresses.clear();
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const auto lines = AgcDriver::DeviceFaultReport(FakeDevice(), MockTypedFaultInfo, VK_NULL_HANDLE, nullptr, 9, &snapshots, AgcDriver::SubmitBracket{}, ring, ResidencyProbeRecorded);
    Require(probedAddresses.empty(), "an instruction-pointer-only report probed residency");
    Require(!lines.empty() && lines.back() == "[device-fault] instruction pointer fault at 0x12abc (precision 0x4)", "an instruction-pointer-only report does not end with its entry");
    for (const auto& line : lines) {
        Require(line.find("guest") == std::string::npos && line.find("live resource") == std::string::npos && line.find("residency") == std::string::npos, "an instruction-pointer-only report printed a memory lookup");
        Require(line != "[device-fault] no device-side fault data; CPU-side bracket only", "an instruction-pointer-only report claimed no device-side fault data");
    }
    typedFaultAddresses.clear();
}

void ReportResidencyIntegration() {
    faultCalls = 0;
    faultFails = false;
    faultDataResult = VK_SUCCESS;
    faultDataAddressCount = 2;
    faultDataVendorBinarySize = 0;
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::SubmitBracket bracket{};
    const auto lines = AgcDriver::DeviceFaultReport(FakeDevice(), MockFaultInfo, VK_NULL_HANDLE, nullptr, 0, nullptr, bracket, ring, static_cast<AgcDriver::DeviceFaultResidencyProbe (*)(std::uint64_t)>(nullptr));
    bool first = false;
    bool second = false;
    for (const auto& line : lines) {
        if (line == "[device-fault] residency 0x1234000 unknown") first = true;
        if (line == "[device-fault] residency 0xabcd unknown") second = true;
    }
    Require(first && !second, "a residency report missed the memory-address verdict or gave the instruction pointer one");
    const auto routed = AgcDriver::DeviceFaultReport(FakeDevice(), MockFaultInfo, VK_NULL_HANDLE, nullptr, 0, nullptr, bracket, ring, ResidencyProbeUnboundNow);
    bool routedFirst = false;
    bool routedSecond = false;
    for (const auto& line : routed) {
        if (line == "[device-fault] residency 0x1234000 unknown") routedFirst = true;
        if (line == "[device-fault] residency 0xabcd unknown") routedSecond = true;
    }
    Require(routedFirst && !routedSecond, "a snapshot-less residency report missed its unknown verdict or gave the instruction pointer one");
    AgcDriver::SubmissionSnapshots boundSnapshots;
    boundSnapshots.NoteSubmit(9, 3, std::make_shared<const std::vector<ShaderRecompiler::BdaAbi::Range>>(SnapshotRanges()));
    const auto found = AgcDriver::DeviceFaultReport(FakeDevice(), MockFaultInfo, VK_NULL_HANDLE, nullptr, 9, &boundSnapshots, bracket, ring, ResidencyProbeUnboundNow);
    bool foundFirst = false;
    bool foundSecond = false;
    for (const auto& line : found) {
        if (line == "[device-fault] residency 0x1234000 never bound") foundFirst = true;
        if (line == "[device-fault] residency 0xabcd never bound") foundSecond = true;
    }
    Require(foundFirst && !foundSecond, "a found-but-uncovering snapshot missed its never-bound verdict or gave the instruction pointer one");
    faultDataAddressCount = 2;
}

}

AgcDriver::FaultToken ClaimWork(AgcDriver::FaultTokenRing& ring, std::uint64_t serial, std::uint32_t queue, std::uint64_t program, AgcDriver::FaultStage stage, const char* desc, std::uint64_t argBuffer, std::uint64_t recorderId = 0) {
    const AgcDriver::FaultToken token = ring.Claim();
    const std::uint32_t words[3] = {4, 2, 1};
    ClaimBracketTokenWithArgs(ring, token, serial, program, program + 1, desc, static_cast<std::uint32_t>(stage), argBuffer, 0, argBuffer != 0 ? 12 : 0, words, argBuffer != 0 ? 3 : 0, queue, recorderId);
    return token;
}

constexpr std::size_t BatchWorkLines = 256;

std::string WorkLine(std::uint32_t queue, std::uint64_t serial, AgcDriver::FaultToken token, std::uint64_t program, const char* stage, const char* desc, const char* prefix = "last work") {
    char line[256];
    std::snprintf(line, sizeof(line), "[device-fault] %s queue 0x%x batch %llu token %u: program 0x%llx variant %llu stage %s %s", prefix, static_cast<unsigned>(queue), static_cast<unsigned long long>(serial), static_cast<unsigned>(token), static_cast<unsigned long long>(program), static_cast<unsigned long long>(program + 1), stage, desc);
    return line;
}

std::string IndirectLine(AgcDriver::FaultToken token, std::uint64_t argBuffer) {
    char line[256];
    std::snprintf(line, sizeof(line), "[device-fault] indirect token %u args 3 words from 0x%llx+0 stride 12: 00000004 00000002 00000001 (record-time)", static_cast<unsigned>(token), static_cast<unsigned long long>(argBuffer));
    return line;
}

void LastWorkFirstUnfinishedBatch() {
    const auto ring = std::make_unique<AgcDriver::FaultTokenRing>();
    AgcDriver::StalledBatches stalled;
    ClaimWork(*ring, 5, 0, 0x5000, AgcDriver::FaultStage::graphics, "draw c=3 i=1", 0);
    AgcDriver::ClaimBatchBeginToken(*ring, 6);
    AgcDriver::FaultToken tokens[6]{};
    for (int i = 0; i < 6; ++i) tokens[i] = ClaimWork(*ring, 6, 0, 0x6000 + static_cast<std::uint64_t>(i), AgcDriver::FaultStage::compute, "dispatch 8x1x1", 0);
    const AgcDriver::FaultToken indirect = ClaimWork(*ring, 6, 0x40, 0x7000, AgcDriver::FaultStage::compute, "dispatch indirect", 0x9000);
    ClaimWork(*ring, 7, 0, 0x8000, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0);
    ClaimWork(*ring, 8, 0, 0x8800, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0);
    ClaimWork(*ring, 6, 0, 0x6900, AgcDriver::FaultStage::compute, "dispatch from an earlier recorder", 0, 2);
    stalled.NoteSubmitted(7);
    stalled.NoteTimeout(7, 6);
    const auto lines = AgcDriver::DeviceFaultLastWorkLines(*ring, stalled);
    Require(lines.size() == 17, "the first unfinished batch does not report the header, the trim, four queue-0 tokens, the indirect token and all seven tokens in recorded order");
    Require(lines[0] == "[device-fault] last recorded work in batch 6 (the first batch the GPU had not finished; waited on 7, first unfinished 6, last submitted 7): 7 tokens on 2 queues, 2 tokens in later batches", "the first unfinished batch header changed");
    Require(lines[1] == "[device-fault] queue 0x0: 2 earlier tokens in batch 6", "the first unfinished batch trim line changed");
    for (int i = 0; i < 4; ++i) Require(lines[2 + i] == WorkLine(0, 6, tokens[2 + i], 0x6002 + static_cast<std::uint64_t>(i), "compute", "dispatch 8x1x1"), "the first unfinished batch does not list queue 0's last four tokens oldest first");
    Require(lines[6] == WorkLine(0x40, 6, indirect, 0x7000, "compute", "dispatch indirect"), "the first unfinished batch missed queue 0x40's dispatch");
    char expected[256];
    std::snprintf(expected, sizeof(expected), "[device-fault] indirect token %u args 3 words from 0x9000+0 stride 12: 00000004 00000002 00000001 (record-time)", static_cast<unsigned>(indirect));
    Require(lines[7] == expected, "the first unfinished batch missed the indirect arguments");
    Require(lines[8] == "[device-fault] all recorded work in batch 6 in recorded order: 7 tokens", "the full batch header changed");
    for (int i = 0; i < 6; ++i) Require(lines[9 + i] == WorkLine(0, 6, tokens[i], 0x6000 + static_cast<std::uint64_t>(i), "compute", "dispatch 8x1x1", "batch work"), "the full batch does not list every queue-0 token in recorded order");
    Require(lines[15] == WorkLine(0x40, 6, indirect, 0x7000, "compute", "dispatch indirect", "batch work"), "the full batch missed queue 0x40's dispatch");
    Require(lines[16] == expected, "the full batch missed the indirect arguments");
}

void LastWorkWaitedBatch() {
    const auto ring = std::make_unique<AgcDriver::FaultTokenRing>();
    AgcDriver::StalledBatches stalled;
    const AgcDriver::FaultToken token = ClaimWork(*ring, 4, 0x20, 0x4000, AgcDriver::FaultStage::compute, "dispatch 2x2x1", 0);
    stalled.NoteSubmitted(4);
    stalled.NoteTimeout(4, 0);
    const auto lines = AgcDriver::DeviceFaultLastWorkLines(*ring, stalled);
    Require(lines.size() == 2, "a wait without a counter does not report the waited batch");
    Require(lines[0] == "[device-fault] last recorded work in batch 4 (the batch a timed-out wait was for; waited on 4, first unfinished 0, last submitted 4): 1 tokens on 1 queues, 0 tokens in later batches", "the waited batch header changed");
    Require(lines[1] == WorkLine(0x20, 4, token, 0x4000, "compute", "dispatch 2x2x1"), "the waited batch line changed");
}

void LastWorkNewestSubmittedBatch() {
    const auto ring = std::make_unique<AgcDriver::FaultTokenRing>();
    AgcDriver::StalledBatches stalled;
    ClaimWork(*ring, 3, 0, 0x3000, AgcDriver::FaultStage::graphics, "draw c=3 i=1", 0);
    const AgcDriver::FaultToken token = ClaimWork(*ring, 4, 0, 0x4000, AgcDriver::FaultStage::compute, "dispatch 2x2x1", 0);
    ClaimWork(*ring, 5, 0, 0x5000, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0);
    stalled.NoteSubmitted(4);
    const auto lines = AgcDriver::DeviceFaultLastWorkLines(*ring, stalled);
    Require(lines.size() == 2, "no stall does not report the newest submitted batch");
    Require(lines[0] == "[device-fault] last recorded work in batch 4 (the newest submitted batch in the ring; waited on 0, first unfinished 0, last submitted 4): 1 tokens on 1 queues, 1 tokens in later batches", "the newest submitted batch header changed");
    Require(lines[1] == WorkLine(0, 4, token, 0x4000, "compute", "dispatch 2x2x1"), "the open batch was reported instead of the newest submitted one");
}

void LastWorkMissingBatch() {
    const auto ring = std::make_unique<AgcDriver::FaultTokenRing>();
    AgcDriver::StalledBatches stalled;
    const AgcDriver::FaultToken token = ClaimWork(*ring, 9, 0, 0x9000, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0);
    stalled.NoteSubmitted(9);
    stalled.NoteTimeout(9, 8);
    const auto lines = AgcDriver::DeviceFaultLastWorkLines(*ring, stalled);
    Require(lines.size() == 3, "a stalled batch without tokens does not say so and fall back");
    Require(lines[0] == "[device-fault] no recorded work for batch 8 (the first batch the GPU had not finished) in the fault-token ring", "the missing batch line changed");
    Require(lines[1] == "[device-fault] last recorded work in batch 9 (the newest submitted batch in the ring; waited on 9, first unfinished 8, last submitted 9): 1 tokens on 1 queues, 0 tokens in later batches", "the missing batch fallback header changed");
    Require(lines[2] == WorkLine(0, 9, token, 0x9000, "compute", "dispatch 1x1x1"), "the missing batch fallback line changed");
}

void LastWorkEmpty() {
    const auto ring = std::make_unique<AgcDriver::FaultTokenRing>();
    AgcDriver::StalledBatches stalled;
    AgcDriver::ClaimBatchBeginToken(*ring, 2);
    stalled.NoteTimeout(2, 1);
    const auto lines = AgcDriver::DeviceFaultLastWorkLines(*ring, stalled);
    Require(lines.size() == 1 && lines[0].starts_with("[device-fault] last recorded work: none in the fault-token ring"), "a ring with only batch-begin tokens reported work");
}

void LastWorkBoundsQueues() {
    const auto ring = std::make_unique<AgcDriver::FaultTokenRing>();
    AgcDriver::StalledBatches stalled;
    for (std::uint32_t queue = 0; queue < 10; ++queue) {
        for (int i = 0; i < 6; ++i) ClaimWork(*ring, 9, queue * 8, 0x1000, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0x2000);
    }
    stalled.NoteTimeout(9, 0);
    const auto lines = AgcDriver::DeviceFaultLastWorkLines(*ring, stalled);
    constexpr std::size_t summary = 1 + 8 * (1 + 4 * 2) + 1;
    Require(lines.size() == summary + 1 + 60 * 2, "ten busy queues are not bounded to eight queues of four tokens, then listed in full");
    Require(lines[summary - 1] == "[device-fault] 2 more queues in batch 9", "the queue bound line changed");
    Require(lines[summary] == "[device-fault] all recorded work in batch 9 in recorded order: 60 tokens", "ten busy queues have no full batch header");
}

void LastWorkAfterRingWrap() {
    const auto ring = std::make_unique<AgcDriver::FaultTokenRing>();
    AgcDriver::StalledBatches stalled;
    AgcDriver::FaultToken last[3]{};
    const std::size_t total = AgcDriver::FaultTokenRing::Capacity + 100;
    for (std::size_t i = 0; i < total; ++i) {
        const AgcDriver::FaultToken token = ClaimWork(*ring, i < 50 ? 2 : 3, 0, 0x1000 + i, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0);
        if (i + 3 >= total) last[i + 3 - total] = token;
    }
    stalled.NoteTimeout(3, 3);
    const auto lines = AgcDriver::DeviceFaultLastWorkLines(*ring, stalled);
    Require(lines.size() == 6 + 1 + BatchWorkLines + 1, "a wrapped ring does not report the header, the trim, four tokens and the bounded full batch");
    char expected[256];
    std::snprintf(expected, sizeof(expected), "[device-fault] last recorded work in batch 3 (the first batch the GPU had not finished; waited on 3, first unfinished 3, last submitted 0): %zu tokens on 1 queues, 0 tokens in later batches", static_cast<std::size_t>(AgcDriver::FaultTokenRing::Capacity));
    Require(lines[0] == expected, "a wrapped ring reported overwritten tokens");
    for (int i = 0; i < 3; ++i) Require(lines[3 + i] == WorkLine(0, 3, last[i], 0x1000 + total - 3 + static_cast<std::size_t>(i), "compute", "dispatch 1x1x1"), "a wrapped ring did not list its newest tokens last");
    Require(lines[7] == WorkLine(0, 3, static_cast<AgcDriver::FaultToken>(total - AgcDriver::FaultTokenRing::Capacity + 1), 0x1000 + total - AgcDriver::FaultTokenRing::Capacity, "compute", "dispatch 1x1x1", "batch work"), "a wrapped ring's full batch does not start at its oldest kept token");
    std::snprintf(expected, sizeof(expected), "[device-fault] %zu later tokens in batch 3 not listed (%zu lines at most)", static_cast<std::size_t>(AgcDriver::FaultTokenRing::Capacity) - BatchWorkLines, BatchWorkLines);
    Require(lines.back() == expected, "a wrapped ring's full batch bound line changed");
}

void LastWorkAcrossTokenWrap() {
    constexpr AgcDriver::FaultToken first = static_cast<AgcDriver::FaultToken>(0u - AgcDriver::FaultTokenRing::Capacity);
    const auto ring = std::make_unique<AgcDriver::FaultTokenRing>(first);
    AgcDriver::StalledBatches stalled;
    const std::size_t total = AgcDriver::FaultTokenRing::Capacity + 1;
    std::vector<AgcDriver::FaultToken> tokens;
    for (std::size_t i = 0; i < total; ++i) tokens.push_back(ClaimWork(*ring, 3, 0, 0x1000 + i, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0));
    Require(tokens.front() == first && tokens[total - 2] == 0xffffffffu && tokens.back() == 1u, "the token counter did not wrap past zero to 1");
    const auto recorded = ring->Recorded();
    Require(recorded.size() == AgcDriver::FaultTokenRing::Capacity && recorded.front().token == first && recorded[recorded.size() - 2].token == 0xffffffffu && recorded.back().token == 1u, "the ring did not list the tokens kept across the counter wrap in claim order");
    for (std::size_t i = 1; i + 1 < recorded.size(); ++i) Require(recorded[i].token == first + 1 + static_cast<AgcDriver::FaultToken>(i), "the ring listed a token kept across the counter wrap out of claim order");
    stalled.NoteTimeout(3, 3);
    const auto lines = AgcDriver::DeviceFaultLastWorkLines(*ring, stalled);
    Require(lines.size() == 6 + 1 + BatchWorkLines + 1, "a ring wrapped past token zero does not report the header, the trim, four tokens and the bounded full batch");
    for (std::size_t i = 0; i < 4; ++i) Require(lines[2 + i] == WorkLine(0, 3, tokens[total - 4 + i], 0x1000 + total - 4 + i, "compute", "dispatch 1x1x1"), "the newest four tokens of a ring wrapped past token zero are not its last four claims");
    Require(lines[7] == WorkLine(0, 3, first, 0x1000, "compute", "dispatch 1x1x1", "batch work"), "the full batch of a ring wrapped past token zero does not start at its oldest kept token");
}

void LastWorkFullBatchBound() {
    const auto ring = std::make_unique<AgcDriver::FaultTokenRing>();
    AgcDriver::StalledBatches stalled;
    std::vector<AgcDriver::FaultToken> tokens;
    for (std::uint64_t i = 0; i < 200; ++i) tokens.push_back(ClaimWork(*ring, 5, 0x30, 0xa000 + i, AgcDriver::FaultStage::compute, "dispatch indirect", 0xb000 + i * 16));
    ClaimWork(*ring, 6, 0x30, 0xc000, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0);
    stalled.NoteSubmitted(6);
    stalled.NoteTimeout(6, 5);
    const auto lines = AgcDriver::DeviceFaultLastWorkLines(*ring, stalled);
    constexpr std::size_t summary = 1 + 1 + 4 * 2;
    constexpr std::size_t listed = BatchWorkLines / 2;
    Require(lines.size() == summary + 1 + listed * 2 + 1, "a batch of 200 indirect dispatches is not listed in full up to the line bound");
    Require(lines[1] == "[device-fault] queue 0x30: 196 earlier tokens in batch 5", "the long batch trim line changed");
    Require(lines[summary] == "[device-fault] all recorded work in batch 5 in recorded order: 200 tokens", "the long batch full header changed");
    for (std::size_t i = 0; i < listed; ++i) {
        Require(lines[summary + 1 + 2 * i] == WorkLine(0x30, 5, tokens[i], 0xa000 + i, "compute", "dispatch indirect", "batch work"), ("the long batch does not list token " + std::to_string(i) + " in recorded order").c_str());
        Require(lines[summary + 2 + 2 * i] == IndirectLine(tokens[i], 0xb000 + i * 16), ("the long batch does not list token " + std::to_string(i) + "'s indirect arguments").c_str());
    }
    Require(lines.back() == "[device-fault] 72 later tokens in batch 5 not listed (256 lines at most)", "the long batch bound line changed");
}

void StalledBatchLifecycle() {
    AgcDriver::StalledBatches stalled;
    stalled.NoteTimeout(12, 9);
    stalled.NoteTimeout(10, 8);
    Require(stalled.Progress().waited == 10 && stalled.Progress().firstUnfinished == 9, "two timed-out waits do not keep the lowest wait and the newest first unfinished serial");
    stalled.NoteReached(9);
    Require(stalled.Progress().waited == 10, "an earlier batch finishing cleared the stall");
    stalled.NoteReached(12);
    Require(stalled.Progress().waited == 0 && stalled.Progress().firstUnfinished == 13, "a completed wait did not advance past its batch");
    stalled.NoteTimeout(12, 9);
    Require(stalled.Progress().waited == 0, "a delayed timeout restored a cleared wait");
    stalled.NoteTimeout(14, 14);
    Require(stalled.Progress().waited == 14, "a timeout for an unfinished batch was discarded");
    stalled.NoteReached(13);
    Require(stalled.Progress().firstUnfinished == 14, "a reached serial did not advance the first unfinished batch");
    stalled.NoteTimeout(0, 20);
    Require(stalled.Progress().waited == 14 && stalled.Progress().firstUnfinished == 14, "a wait for serial 0 changed the active stall");
}

void LastWorkDiscardedBatch() {
    const auto ring = std::make_unique<AgcDriver::FaultTokenRing>();
    AgcDriver::StalledBatches stalled;
    const auto first = AgcDriver::ClaimBatchBeginToken(*ring, 4, 1);
    const auto other = ClaimWork(*ring, 4, 0, 0x3000, AgcDriver::FaultStage::compute, "other recorder", 0, 2);
    const auto last = ClaimWork(*ring, 4, 0, 0x4000, AgcDriver::FaultStage::compute, "discarded dispatch", 0, 1);
    ring->Discard(first, last, 1);
    Require(!ring->Find(first) && !ring->Find(last) && ring->Find(other), "discard did not remove precisely the abandoned batch");
    ClaimWork(*ring, 4, 0, 0x5000, AgcDriver::FaultStage::compute, "replacement dispatch", 0, 1);
    stalled.NoteSubmitted(4);
    const auto lines = AgcDriver::DeviceFaultLastWorkLines(*ring, stalled, 1);
    Require(lines.size() == 2 && lines.back().find("replacement dispatch") != std::string::npos, "reused batch serial reported discarded work");
}

void LastWorkFirstBatchPending() {
    const auto ring = std::make_unique<AgcDriver::FaultTokenRing>();
    AgcDriver::StalledBatches stalled;
    const AgcDriver::FaultToken token = ClaimWork(*ring, 1, 0, 0x1000, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0);
    ClaimWork(*ring, 4, 0, 0x4000, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0);
    stalled.NoteSubmitted(4);
    stalled.NoteTimeout(4, 1);
    const auto lines = AgcDriver::DeviceFaultLastWorkLines(*ring, stalled);
    Require(lines.size() == 2, "a stall before any batch completed does not report batch 1");
    Require(lines[0] == "[device-fault] last recorded work in batch 1 (the first batch the GPU had not finished; waited on 4, first unfinished 1, last submitted 4): 1 tokens on 1 queues, 1 tokens in later batches", "a counter of zero was taken as unknown");
    Require(lines[1] == WorkLine(0, 1, token, 0x1000, "compute", "dispatch 1x1x1"), "the first batch line changed");
}

void LastWorkLossBeforeTimeout() {
    const auto ring = std::make_unique<AgcDriver::FaultTokenRing>();
    AgcDriver::StalledBatches stalled;
    ClaimWork(*ring, 5, 0, 0x5000, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0);
    const AgcDriver::FaultToken token = ClaimWork(*ring, 6, 0x30, 0x6000, AgcDriver::FaultStage::compute, "dispatch indirect", 0);
    ClaimWork(*ring, 7, 0, 0x7000, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0);
    stalled.NoteSubmitted(7);
    stalled.NoteReached(5);
    const auto lines = AgcDriver::DeviceFaultLastWorkLines(*ring, stalled);
    Require(lines.size() == 2, "a loss before any timeout does not report the first batch not seen finished");
    Require(lines[0] == "[device-fault] last recorded work in batch 6 (the first batch not yet seen finished; waited on 0, first unfinished 6, last submitted 7): 1 tokens on 1 queues, 1 tokens in later batches", "the batch not seen finished header changed");
    Require(lines[1] == WorkLine(0x30, 6, token, 0x6000, "compute", "dispatch indirect"), "the batch not seen finished line changed");
}

void LastWorkStalledThenAllFinished() {
    using namespace std::chrono_literals;
    const auto ring = std::make_unique<AgcDriver::FaultTokenRing>();
    AgcDriver::StalledBatches stalled;
    const AgcDriver::StalledBatches::Clock::time_point start{};
    const AgcDriver::FaultToken token = ClaimWork(*ring, 6, 0x40, 0x6000, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0);
    ClaimWork(*ring, 7, 0, 0x7000, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0);
    const AgcDriver::FaultToken submitting = ClaimWork(*ring, 8, 0, 0x8000, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0);
    stalled.NoteSubmitted(5, start);
    stalled.NoteSubmitted(6, start);
    stalled.NoteReached(5, start + 10ms);
    stalled.NoteSubmitted(7, start + 20ms);
    stalled.NoteReached(7, start + 5010ms);
    stalled.NoteAttempted(7);
    auto lines = AgcDriver::DeviceFaultLastWorkLines(*ring, stalled);
    Require(lines.size() == 2, "a batch that stalled before every batch was reported finished is not reported");
    Require(lines[0] == "[device-fault] last recorded work in batch 6 (not seen to advance for 5000 ms, then reported finished with every later batch; waited on 0, first unfinished 8, last submitted 7): 1 tokens on 1 queues, 2 tokens in later batches", "the stalled batch header changed");
    Require(lines[1] == WorkLine(0x40, 6, token, 0x6000, "compute", "dispatch 1x1x1"), "the stalled batch line changed");
    stalled.NoteAttempted(8);
    lines = AgcDriver::DeviceFaultLastWorkLines(*ring, stalled);
    Require(lines.size() == 4, "the batch being submitted after a stall is missing from the report");
    Require(lines[1] == WorkLine(0x40, 6, token, 0x6000, "compute", "dispatch 1x1x1"), "the stalled batch does not come first");
    Require(lines[2] == "[device-fault] last recorded work in batch 8 (the batch being submitted when the loss was reported, submit outcome unknown; waited on 0, first unfinished 8, last submitted 7): 1 tokens on 1 queues, 0 tokens in later batches", "the header of the batch being submitted changed");
    Require(lines[3] == WorkLine(0, 8, submitting, 0x8000, "compute", "dispatch 1x1x1"), "the line of the batch being submitted changed");
    stalled.NoteAttempted(9);
    Require(AgcDriver::DeviceFaultLastWorkLines(*ring, stalled).size() == 2, "a batch being submitted without recorded work added lines");
}

void StalledBatchSeenByWatcher() {
    using namespace std::chrono_literals;
    const AgcDriver::StalledBatches::Clock::time_point start{};
    AgcDriver::StalledBatches stalled;
    stalled.NoteSubmitted(5, start);
    stalled.NoteSubmitted(6, start);
    stalled.NoteReached(5, start + 10ms);
    stalled.NoteSubmitted(7, start + 15ms);
    stalled.NoteReached(6, start + 20ms);
    stalled.NoteReached(7, start + 4010ms);
    Require(stalled.Progress().stalled == 7 && stalled.Progress().stalledMs == 3990, "a batch seen finished early was taken for the one that stalled");
    stalled.NoteReached(7, start + 4020ms);
    Require(stalled.Progress().stalled == 7, "seeing the same batch finished twice cleared the stall");
}

void StalledBatchForgotten() {
    using namespace std::chrono_literals;
    AgcDriver::StalledBatches stalled;
    const AgcDriver::StalledBatches::Clock::time_point start{};
    stalled.NoteSubmitted(1, start);
    stalled.NoteReached(1, start + 5s);
    Require(stalled.Progress().stalled == 0, "a batch of unknown order was taken for a stall");
    stalled.NoteSubmitted(2, start + 60s);
    stalled.NoteReached(2, start + 60s + 999ms);
    Require(stalled.Progress().stalled == 0, "the idle time before a submit counted as a stall");
    stalled.NoteSubmitted(3, start + 70s);
    stalled.NoteSubmitted(4, start + 70s);
    stalled.NoteReached(3, start + 71s);
    Require(stalled.Progress().stalled == 3 && stalled.Progress().stalledMs == 1000, "a batch without progress for the stall time was not kept");
    stalled.NoteReached(4, start + 71s + 1ms);
    Require(stalled.Progress().stalled == 3, "a batch submitted before the stall ended cleared it");
    stalled.NoteSubmitted(5, start + 71s + 2ms);
    Require(stalled.Progress().stalled == 3, "a submit cleared the stall before it finished");
    stalled.NoteReached(5, start + 71s + 3ms);
    Require(stalled.Progress().stalled == 0 && stalled.Progress().stalledMs == 0, "a batch submitted after the stall finished and did not clear it");
    stalled.NoteSubmitted(6, start + 80s);
    stalled.NoteSubmitted(7, start + 80s);
    stalled.NoteTimeout(7, 6, start + 85s);
    Require(stalled.Progress().stalled == 0 && stalled.Progress().sampled, "a timed-out wait without progress ended the stall");
    stalled.NoteReached(7, start + 86s);
    Require(stalled.Progress().stalled == 6 && stalled.Progress().stalledMs == 6000 && stalled.Progress().waited == 0, "a timed-out wait that ends with every batch finished lost the stalled batch");
    stalled.NoteSubmitted(8, start + 90s);
    stalled.NoteSubmitted(9, start + 90s);
    stalled.NoteSubmitted(10, start + 90s);
    stalled.NoteTimeout(10, 10, start + 95s);
    Require(stalled.Progress().stalled == 0 && stalled.Progress().sampled, "a batch that finished before a later one was seen unfinished counted as stalled");
    stalled.NoteReached(10, start + 97s);
    Require(stalled.Progress().stalled == 10 && stalled.Progress().stalledMs == 2000, "the batch a timed-out wait saw unfinished was not kept");
}

void StalledBatchWithSubmitUnderway() {
    using namespace std::chrono_literals;
    AgcDriver::StalledBatches stalled;
    const AgcDriver::StalledBatches::Clock::time_point start{};
    stalled.NoteSubmitted(1, start);
    stalled.NoteSubmitted(2, start);
    stalled.NoteReached(1, start + 1ms);
    stalled.NoteAttempted(3);
    stalled.NoteReached(2, start + 3s);
    stalled.NoteSubmitted(3, start + 3s + 1ms);
    stalled.NoteReached(3, start + 3s + 2ms);
    Require(stalled.Progress().stalled == 2, "a batch handed to the queue before the stall ended, but not yet noted as submitted, cleared it");
    stalled.NoteAttempted(4);
    stalled.NoteSubmitted(4, start + 3s + 3ms);
    stalled.NoteReached(4, start + 3s + 4ms);
    Require(stalled.Progress().stalled == 0, "a batch handed to the queue after the stall ended did not clear it");
}

void LastWorkInferredFirstUnfinished() {
    const auto ring = std::make_unique<AgcDriver::FaultTokenRing>();
    AgcDriver::StalledBatches stalled;
    const AgcDriver::FaultToken token = ClaimWork(*ring, 6, 0, 0x6000, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0);
    ClaimWork(*ring, 7, 0, 0x7000, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0);
    stalled.NoteSubmitted(7);
    stalled.NoteReached(5);
    stalled.NoteTimeout(7, 0);
    Require(!stalled.Progress().sampled, "a timeout without a counter sample was taken as a sample");
    const auto lines = AgcDriver::DeviceFaultLastWorkLines(*ring, stalled);
    Require(lines.size() == 2, "an inferred first unfinished batch is not reported");
    Require(lines[0] == "[device-fault] last recorded work in batch 6 (the first batch not seen finished before a timed-out wait, inferred without a completion sample; waited on 7, first unfinished 6, last submitted 7): 1 tokens on 1 queues, 1 tokens in later batches", "an inferred first unfinished batch was reported as sampled");
    Require(lines[1] == WorkLine(0, 6, token, 0x6000, "compute", "dispatch 1x1x1"), "the inferred batch line changed");
    stalled.NoteTimeout(7, 6);
    Require(stalled.Progress().sampled, "a counter sample at the first unfinished batch was not kept");
    stalled.NoteReached(6);
    Require(!stalled.Progress().sampled && stalled.Progress().firstUnfinished == 7, "a sample survived its batch finishing");
}

void LastWorkSubmitAttempt() {
    const auto ring = std::make_unique<AgcDriver::FaultTokenRing>();
    AgcDriver::StalledBatches stalled;
    ClaimWork(*ring, 3, 0, 0x3000, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0);
    const AgcDriver::FaultToken token = ClaimWork(*ring, 4, 0, 0x4000, AgcDriver::FaultStage::compute, "dispatch 2x1x1", 0);
    ClaimWork(*ring, 5, 0, 0x5000, AgcDriver::FaultStage::compute, "dispatch 1x1x1", 0);
    stalled.NoteSubmitted(3);
    stalled.NoteAttempted(4);
    const auto lines = AgcDriver::DeviceFaultLastWorkLines(*ring, stalled);
    Require(lines.size() == 2, "the batch whose submit reported the loss is not reported");
    Require(lines[0] == "[device-fault] last recorded work in batch 4 (the batch being submitted when the loss was reported, submit outcome unknown; waited on 0, first unfinished 0, last submitted 3): 1 tokens on 1 queues, 1 tokens in later batches", "the submit attempt header changed");
    Require(lines[1] == WorkLine(0, 4, token, 0x4000, "compute", "dispatch 2x1x1"), "the submit attempt line changed");
    stalled.NoteSubmitted(4);
    const auto submitted = AgcDriver::DeviceFaultLastWorkLines(*ring, stalled);
    Require(submitted.size() == 2 && submitted[0].find("(the newest submitted batch in the ring;") != std::string::npos, "a completed submit was still reported as an attempt");
    stalled.NoteAttempted(0);
    stalled.NoteSubmitted(3);
    const auto cleared = AgcDriver::DeviceFaultLastWorkLines(*ring, stalled);
    Require(cleared.size() == 2 && cleared[0].starts_with("[device-fault] last recorded work in batch 3 (the newest submitted batch in the ring;"), "a cleared attempt still selected its batch");
}

void EffectiveBracketFromCheckpoint() {
    AgcDriver::SubmissionSnapshots snapshots;
    AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
    const AgcDriver::FaultToken token = ring.Claim();
    ClaimBracketToken(ring, token, 11, 0x13000ull, 4, "draw checkpoint");
    checkpointToken = token;
    const AgcDriver::SubmitBracket empty{};
    Require(AgcDriver::DeviceFaultEffectiveBracket(FakeQueue(), MockTokenCheckpointData, 0, &snapshots, empty, ring).submitSerial == 0, "a checkpoint serial without a saved bracket gave a bracket");
    const auto ranges = std::make_shared<const std::vector<ShaderRecompiler::BdaAbi::Range>>(SnapshotRanges());
    snapshots.NoteSubmit(11, 3, ranges, AgcDriver::SubmitBracket{11, 9, 0, 0});
    const auto found = AgcDriver::DeviceFaultEffectiveBracket(FakeQueue(), MockTokenCheckpointData, 0, &snapshots, empty, ring);
    Require(found.submitSerial == 11 && found.lastCompleted == 9, "a checkpoint token did not find its saved bracket");
    Require(AgcDriver::DeviceFaultEffectiveBracket(FakeQueue(), nullptr, 0, &snapshots, empty, ring).submitSerial == 0, "a bracket was found without checkpoint data or a marker serial");
    Require(AgcDriver::DeviceFaultEffectiveBracket(VK_NULL_HANDLE, nullptr, 11, &snapshots, empty, ring).submitSerial == 11, "the marker serial did not find its saved bracket");
    checkpointToken = 0;
}

int main() {
    try {
        Diagnostics();
        FaultInfo();
        FaultInfoFails();
        FaultIncomplete();
        VendorBinaryUntouched();
        Checkpoints();
        Nothing();
        AddressKinds();
        SubmissionSnapshots();
        SubmissionSnapshotsConcurrent();
        FaultRangeHit();
        FaultRangeStraddle();
        FaultRangeMiss();
        BatchSerialMismatch();
        BracketWindow();
        BracketTokenMiss();
        BracketSerialMismatch();
        BracketEmptyTokens();
        BracketTrimsToLastEight();
        BracketDerivedViaFindBracket();
        FaultResultZero();
        EffectiveSerialZeroHasNoMarker();
        TokenCheckpoint();
        BatchBeginCheckpoint();
        CheckpointKindMarkers();
        KindCheckpointOutsideRing();
        KindCheckpointInRing();
        ReportBracketOnly();
        ExtraQueueEmptyBracket();
        TokenReuse();
        TokenEmission();
        IndirectRoundTrip();
        IndirectNowLine();
        MeshStageLine();
        ResidencyNeverBound();
        ResidencyNoHistory();
        ResidencyEvictedWithSerial();
        ResidencyEvictedFallback();
        ResidencyImportInFlight();
        ResidencyWriteWatchRefused();
        ResidencyUnknown();
        ReportResidencyIntegration();
        LiveResourceEmpty();
        LiveResourceHit();
        MemoryAddressKinds();
        InstructionPointerEntriesSkipLookups();
        InstructionPointerOnlyReport();
        LiveResourceInReport();
        LastWorkFirstUnfinishedBatch();
        LastWorkWaitedBatch();
        LastWorkNewestSubmittedBatch();
        LastWorkMissingBatch();
        LastWorkEmpty();
        LastWorkBoundsQueues();
        LastWorkAfterRingWrap();
        LastWorkAcrossTokenWrap();
        StalledBatchLifecycle();
        LastWorkDiscardedBatch();
        LastWorkFirstBatchPending();
        LastWorkLossBeforeTimeout();
        LastWorkFullBatchBound();
        LastWorkInferredFirstUnfinished();
        LastWorkStalledThenAllFinished();
        StalledBatchSeenByWatcher();
        StalledBatchForgotten();
        StalledBatchWithSubmitUnderway();
        LastWorkSubmitAttempt();
        EffectiveBracketFromCheckpoint();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "agc_device_fault: %s\n", error.what());
        return 1;
    }
    std::puts("agc_device_fault: passed");
    return 0;
}
