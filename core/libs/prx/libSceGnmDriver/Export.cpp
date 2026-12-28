#include "prx/libSceGnmDriver/include/CommandWriters.hpp"
#include "prx/libSceGnmDriver/include/Api.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <mutex>
#include <stdexcept>
#include <string>
#include <span>
#include <utility>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/SubmissionRing.hpp"
#include "prx/libSceAgcDriver/Execution/include/GcnPackets.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VideoOutput.hpp"
#include "prx/libSceAgcDriver/Eq/include/Event.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libSceVideoOut/include/Buffer.hpp"
#include "prx/libSceGnmDriver/include/CommandStream.hpp"
#include "prx/libSceGnmDriverForNeoMode/include/InitSequences.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libSceGnmDriverForNeoMode/include/EmbeddedShaders.hpp"
#include "prx/libSceGnmDriverForNeoMode/include/InitSequences.hpp"
#include "prx/libkernel_sys/include/Api.hpp"

namespace {

constexpr std::uint32_t OpNop = 0x10;
constexpr std::uint32_t OpClearState = 0x12;
constexpr std::uint32_t OpCondExec = 0x22;
constexpr std::uint32_t ConditionalRangeWords = 0x3fffu;
constexpr std::uint32_t OpContextControl = 0x28;
constexpr std::uint32_t OpNumInstances = 0x2f;
constexpr std::uint32_t OpWriteData = 0x37;
constexpr std::uint32_t OpWaitRegMem = 0x3c;
constexpr std::uint32_t OpIndirectBuffer = 0x3f;
constexpr std::uint32_t IndirectBufferWords = 0xfffffu;
constexpr std::uint32_t IndirectBufferChain = 1u << 20;
constexpr std::uint32_t CalledBufferLevels = 4;
constexpr std::uint32_t OpAcquireMem = 0x58;
constexpr std::uint32_t OpSetContextReg = 0x69;
constexpr std::uint32_t OpSetShReg = 0x76;
constexpr std::uint32_t OpSetUconfigReg = 0x79;
constexpr std::uint32_t OpRewind = 0x59;
constexpr std::uint32_t RewindValid = 0x80000000u;
constexpr std::uint32_t OpLoadConstRam = 0x80;
constexpr std::uint32_t OpWriteConstRam = 0x81;
constexpr std::uint32_t OpDumpConstRam = 0x83;
constexpr std::uint32_t OpIncrementCeCounter = 0x84;
constexpr std::uint32_t OpIncrementDeCounter = 0x85;
constexpr std::uint32_t OpWaitOnCeCounter = 0x86;
constexpr std::uint32_t OpWaitOnDeCounterDiff = 0x88;
constexpr std::uint32_t GfxEndOfPipeEvent = 0x40;

constexpr std::uint32_t HwInitPacketWords = 0x100;
constexpr std::uint32_t FlipReserveWords = 64;
constexpr std::uint32_t PrepareFlipHeader = 0xc03e1000u;
constexpr std::uint32_t MarkerPush = 0x68750001u;
constexpr std::uint32_t MarkerPop = 0x68750002u;
constexpr std::uint32_t MarkerSet = 0x68750003u;
constexpr std::uint32_t MarkerColorPush = 0x6875000eu;
constexpr std::uint32_t MarkerColorSet = 0x6875000fu;
constexpr std::uint32_t HeaderCountMask = 0x3fffu;
constexpr std::uint32_t PrepareFlip = 0x68750777u;
constexpr std::uint32_t PrepareFlipLabel = 0x68750778u;
constexpr std::uint32_t PrepareFlipInterrupt = 0x68750780u;
constexpr std::uint32_t PrepareFlipLabelInterrupt = 0x68750781u;
constexpr std::uint32_t WriteDataToMemory = 0x500u;
constexpr std::uint32_t WaitMemoryEqual = 0x13u;
constexpr std::uint32_t MaxCommandBufferBytes = 0x3ffffc;
constexpr std::int16_t EvfiltGraphicsCore = -14;

constexpr int GNM_ERROR_SUBMISSION_FAILED_INVALID_ARGUMENT = static_cast<int>(0x80d11000u);
constexpr int GNM_ERROR_FLIP_REQUEST_FAILED = static_cast<int>(0x8029000au);
constexpr int GNM_ERROR_FLIP_RESERVATION_INVALID = static_cast<int>(0x80d11080u);
constexpr int ComputeQueueInvalidPipe = static_cast<int>(0x80d17000u);
constexpr int GNM_ERROR_VALIDATION_NOT_ENABLED = static_cast<int>(0x80d13fffu);
constexpr int GNM_ERROR_CAPTURE_RAZOR_NOT_LOADED = static_cast<int>(0x80d15001u);
constexpr int GNM_ERROR_CAPTURE_FAILED_INTERNAL = static_cast<int>(0x80d1500fu);

using RegisterValue = std::pair<std::uint32_t, std::uint32_t>;

constexpr int Failure = static_cast<int>(0x8EEE00FFu);
constexpr int TcaUnits = 2;
constexpr int FlipCommandTooSmall = static_cast<int>(0x80D11001u);
constexpr int GpuUnavailable = static_cast<int>(0x80D110FFu);
constexpr std::uint32_t FlipCommandWords = 0x100;
constexpr std::uint32_t TcaUnitMap = 0x10;

std::uint32_t AddressLo(const void* code) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(code) >> 8);
}

std::uint32_t AddressHi(const void* code) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(code) >> 40);
}

constexpr std::uint32_t Header(std::uint32_t opcode, std::uint32_t bodyWords, bool compute = false) {
    return 0xc0000000u | ((bodyWords - 1) << 16) | (opcode << 8) | (compute ? 2u : 0u);
}

std::uint32_t* Emit(std::uint32_t* at, std::uint32_t opcode, std::initializer_list<std::uint32_t> body, bool compute = false) {
    *at++ = Header(opcode, static_cast<std::uint32_t>(body.size()), compute);
    for (const auto word : body) *at++ = word;
    return at;
}

std::uint32_t* Nop(std::uint32_t* at, std::uint32_t bodyWords) {
    if (bodyWords == 0) throw std::logic_error("GnmDriver: empty NOP");
    *at = Header(OpNop, bodyWords);
    std::fill_n(at + 1, bodyWords, 0u);
    return at + 1 + bodyWords;
}

std::uint32_t* SetRegisters(std::uint32_t* at, std::uint32_t opcode, std::initializer_list<RegisterValue> values) {
    for (const auto& [reg, value] : values) at = Emit(at, opcode, {reg, value});
    return at;
}

template <std::size_t Words>
bool ReadShaderRegs(const std::uint32_t* regs, std::array<std::uint32_t, Words>& out) {
    return GuestCopyIn_nid_no_patch(out.data(), regs, sizeof(out)) && out[1] == 0;
}

template <std::size_t Words, typename Fn>
int WriteShaderPacket(std::uint32_t* cmd, Fn&& build) {
    std::array<std::uint32_t, Words> local{};
    build(local.data());
    return GuestCopyOut_nid_no_patch(cmd, local.data(), sizeof(local)) ? 0 : -1;
}

std::uint32_t* DefaultState(std::uint32_t* at, std::uint32_t scModeCntl1) {
    at = SetRegisters(at, OpSetShReg, {{0x216, 0xffffffffu}, {0x217, 0xffffffffu}, {0x215, 0}});
    at = SetRegisters(at, OpSetContextReg, {{0x2f9, 0x2d}, {0x282, 8}, {0x280, 0x80008}, {0x281, 0xffff0000u}, {0x204, 0}, {0x206, 0x43f}, {0x83, 0xffff}, {0x317, 0x10},
        {0x2fa, 0x3f800000u}, {0x2fc, 0x3f800000u}, {0x2fb, 0x3f800000u}, {0x2fd, 0x3f800000u}, {0x202, 0xcc0010}, {0x30e, 0xffffffffu}, {0x30f, 0xffffffffu}});
    at = Emit(at, OpNumInstances, {1});
    at = SetRegisters(at, OpSetShReg, {{7, 0x1ff}, {0x46, 0x1ff}, {0x87, 0x1ff}, {0xc7, 0x1ff}, {0x107, 0}, {0x147, 0x1ff}});
    at = SetRegisters(at, OpSetContextReg, {{0x1b1, 2}, {0x101, 0}, {0x100, 0xffffffffu}, {0x103, 0}, {0x284, 0}, {0x290, 0}, {0x2ae, 0}, {0x292, 0}, {0x293, scModeCntl1},
        {0x2f8, 0}, {0x2de, 0x1e9}});
    at = Emit(at, OpSetContextReg, {0x295, 0x100, 0x100, 4});
    return Emit(at, OpSetUconfigReg, {0x200, 0xe0000000u});
}

std::uint32_t WriteDrawDefaultHardwareState(std::uint32_t* cmd, std::uint32_t size, std::uint32_t scModeCntl1) {
    if (size < HwInitPacketWords) return 0;
    if (cmd == nullptr) return static_cast<std::uint32_t>(-1);
    std::array<std::uint32_t, HwInitPacketWords> local{};
    auto* at = Emit(local.data(), OpContextControl, {0x80000000u, 0x80000000u});
    at = Emit(at, OpClearState, {0});
    at = Emit(at, OpAcquireMem, {0x2ec47fc0u, 0xffffffffu, 0, 0, 0, 10});
    at = DefaultState(at, scModeCntl1);
    Nop(at, static_cast<std::uint32_t>(local.data() + local.size() - at) - 1);
    const GuestArena::HostWrite scope(cmd, sizeof(local));
    if (!scope.Open() || !GuestWritable_nid_no_patch(cmd, sizeof(local))) return static_cast<std::uint32_t>(-1);
    return GuestCopyOut_nid_no_patch(cmd, local.data(), sizeof(local)) ? HwInitPacketWords : static_cast<std::uint32_t>(-1);
}

constexpr std::array<std::uint32_t, 124> BaseHardwareState350 = [] {
    constexpr auto& neo = GnmNeo::HardwareState350;
    static_assert(neo[7] == 0x219 && neo[10] == 0x21a);
    static_assert(neo[119] == 0xc0026900u && neo[120] == 0xebu);
    static_assert(neo[131] == 0xc0017900u && neo[132] == 0x40000258u);
    std::array<std::uint32_t, 124> base{};
    std::size_t out = 0;
    for (std::size_t i = 0; i < 7; ++i) base[out++] = neo[i];
    for (std::size_t i = 13; i < 119; ++i) base[out++] = neo[i];
    for (std::size_t i = 123; i < 131; ++i) base[out++] = neo[i];
    base[out++] = Header(OpSetContextReg, 2);
    base[out++] = 0x2aa;
    base[out++] = 0xff;
    return base;
}();

constexpr std::array<std::uint32_t, 98> BaseContextState400 = [] {
    constexpr auto& neo = GnmNeo::ContextState400;
    static_assert(neo[88] == 0xc0026900u && neo[89] == 0xebu);
    static_assert(neo[97] == 0xc0017900u && neo[98] == 0x40000258u);
    std::array<std::uint32_t, 98> base{};
    std::size_t out = 0;
    for (std::size_t i = 0; i < 88; ++i) base[out++] = neo[i];
    for (std::size_t i = 92; i < 97; ++i) base[out++] = neo[i];
    base[out++] = Header(OpSetContextReg, 2);
    base[out++] = 0x2aa;
    base[out++] = 0xff;
    base[out++] = 0xc09e1000u;
    base[out++] = neo[101];
    return base;
}();

constexpr std::array<std::uint32_t, 18> BaseContextState = [] {
    constexpr auto& neo = GnmNeo::ContextState;
    static_assert(neo[7] == 0xc0016900u && neo[8] == 0x102u);
    static_assert(neo[13] == 0xc0026900u && neo[14] == 0xebu && neo[16] == 0xff00u);
    static_assert(neo[17] == 0xc00d1000u);
    std::array<std::uint32_t, 18> base{};
    std::size_t out = 0;
    for (std::size_t i = 0; i < 13; ++i) base[out++] = neo[i];
    base[out++] = Header(OpSetContextReg, 2);
    base[out++] = 0x2aa;
    base[out++] = 0xff;
    base[out++] = 0xc00e1000u;
    base[out++] = neo[18];
    return base;
}();

struct FrameStart {
    std::uint32_t words[HwInitPacketWords]{};
    std::uint32_t size = 0;
    FrameStart() {
        auto* at = Emit(words, OpClearState, {0});
        size = static_cast<std::uint32_t>(DefaultState(at, 0x6000000) - words);
    }
};

constexpr std::array<std::uint32_t, 118> BaseHardwareState200 = [] {
    constexpr auto& neo = GnmNeo::HardwareState200;
    static_assert(neo[7] == 0x219 && neo[10] == 0x21a && neo[13] == 0x215);
    static_assert(neo[116] == 0xc0026900u && neo[117] == 0xeb && neo[120] == 0xc0036900u);
    static_assert(neo[128] == 0xc0017900u && neo[129] == 0x40000258u);
    std::array<std::uint32_t, 118> base{};
    std::size_t out = 0;
    for (std::size_t i = 0; i < 6; ++i) base[out++] = neo[i];
    for (std::size_t i = 12; i < 116; ++i) base[out++] = neo[i];
    for (std::size_t i = 120; i < 128; ++i) base[out++] = neo[i];
    return base;
}();

template <std::size_t Words>
std::uint32_t WriteHardwareState(std::uint32_t* cmd, const std::array<std::uint32_t, Words>& state) {
    std::array<std::uint32_t, HwInitPacketWords> local{};
    auto* at = std::copy(GnmNeo::ClearState.begin(), GnmNeo::ClearState.end(), local.data());
    at = std::copy(state.begin(), state.end(), at);
    Nop(at, static_cast<std::uint32_t>(local.data() + local.size() - at) - 1);
    if (cmd == nullptr) return static_cast<std::uint32_t>(-1);
    const GuestArena::HostWrite scope(cmd, sizeof(local));
    if (!scope.Open() || !GuestWritable_nid_no_patch(cmd, sizeof(local))) return static_cast<std::uint32_t>(-1);
    return GuestCopyOut_nid_no_patch(cmd, local.data(), sizeof(local)) ? HwInitPacketWords : static_cast<std::uint32_t>(-1);
}

std::mutex g_submitMutex;
bool g_frameStarted = false;
std::atomic<bool> g_workQueued{false};
std::atomic<bool> g_computeQueued{false};

struct SubmissionBuffer {
    std::uint32_t* dcb = nullptr;
    std::uint32_t dcbBytes = 0;
    std::uint32_t* ccb = nullptr;
    std::uint32_t ccbBytes = 0;
};

int CopySubmission(const char* func, std::uint32_t count, std::uint32_t* const* dcbs, const std::uint32_t* dcbBytes, std::uint32_t* const* ccbs, const std::uint32_t* ccbBytes, std::vector<SubmissionBuffer>& out) {
    if (count == 0) return 0;
    if (!dcbs || !dcbBytes) return GNM_ERROR_SUBMISSION_FAILED_INVALID_ARGUMENT;
    out.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        SubmissionBuffer entry{};
        if (!GuestCopyIn_nid_no_patch(&entry.dcb, dcbs + i, sizeof(entry.dcb))) GuestFault_nid_no_patch(func);
        if (!GuestCopyIn_nid_no_patch(&entry.dcbBytes, dcbBytes + i, sizeof(entry.dcbBytes))) GuestFault_nid_no_patch(func);
        if (!entry.dcb || entry.dcbBytes == 0 || entry.dcbBytes % 4 != 0 || entry.dcbBytes > MaxCommandBufferBytes) return GNM_ERROR_SUBMISSION_FAILED_INVALID_ARGUMENT;
        if (ccbBytes && !GuestCopyIn_nid_no_patch(&entry.ccbBytes, ccbBytes + i, sizeof(entry.ccbBytes))) GuestFault_nid_no_patch(func);
        if (entry.ccbBytes % 4 != 0 || entry.ccbBytes > MaxCommandBufferBytes) return GNM_ERROR_SUBMISSION_FAILED_INVALID_ARGUMENT;
        if (entry.ccbBytes != 0) {
            if (!ccbs) return GNM_ERROR_SUBMISSION_FAILED_INVALID_ARGUMENT;
            if (!GuestCopyIn_nid_no_patch(&entry.ccb, ccbs + i, sizeof(entry.ccb))) GuestFault_nid_no_patch(func);
            if (!entry.ccb) return GNM_ERROR_SUBMISSION_FAILED_INVALID_ARGUMENT;
        }
        out.push_back(entry);
    }
    return 0;
}

bool IsFiller(std::uint32_t header) {
    return (header >> 30) == 2;
}

}

namespace GnmDriver {

std::span<const std::uint32_t> PacketAt(std::span<const std::uint32_t> words, std::size_t at, const char* stream) {
    const auto header = words[at];
    if (IsFiller(header)) return words.subspan(at, 1);
    if (const auto type = header >> 30; type != 3) {
        char what[256];
        std::snprintf(what, sizeof(what), "GnmDriver: unsupported PM4 packet type %u in the %s: header 0x%08x at dword %zu of %zu", type, stream, header, at, words.size());
        throw std::runtime_error(what);
    }
    const std::size_t total = ((header >> 16) & 0x3fffu) + 2;
    if (total > words.size() - at) throw std::runtime_error(std::string("GnmDriver: truncated packet in the ") + stream);
    return words.subspan(at, total);
}

}

namespace {

std::uint32_t Opcode(std::uint32_t header) {
    return (header >> 8) & 0xffu;
}

void Lower(std::vector<std::uint32_t>& out, std::span<const std::uint32_t> packet) {
    if (AgcDriver::GcnPackets::Lower(out, packet)) return;
    switch (Opcode(packet[0])) {
        case OpNop:
            out.insert(out.end(), packet.begin(), packet.end());
            if (packet.size() >= 2 && (packet[1] & 0xffff0000u) == 0x68750000u) out[out.size() - packet.size() + 1] = 0;
            return;
        default:
            out.insert(out.end(), packet.begin(), packet.end());
    }
}

void LowerCompute(std::vector<std::uint32_t>& out, std::span<const std::uint32_t> packet, std::uint32_t level) {
    if (Opcode(packet[0]) == OpRewind) return;
    if (Opcode(packet[0]) != OpIndirectBuffer || packet.size() != 4 || (packet[0] & 1u) != 0 || (packet[3] & IndirectBufferChain) != 0) {
        Lower(out, packet);
        return;
    }
    if (level == CalledBufferLevels) NotImplemented_nid_no_patch("a compute command buffer called more than four levels below the ring");
    const std::size_t count = packet[3] & IndirectBufferWords;
    if (count == 0) return;
    const auto* target = reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(packet[1] & ~3u) | (static_cast<std::uintptr_t>(packet[2] & 0xffffu) << 32));
    AgcDriverCheckGuestMemory_nid_postfix(target, count * sizeof(std::uint32_t), alignof(std::uint32_t));
    const std::vector<std::uint32_t> words(target, target + count);
    for (std::size_t at = 0; at < words.size();) {
        const auto called = GnmDriver::PacketAt(words, at, "called compute command buffer");
        at += called.size();
        if (IsFiller(called[0])) continue;
        if (Opcode(called[0]) == OpRewind && (called[1] & RewindValid) == 0) NotImplemented_nid_no_patch("a REWIND packet in a command buffer a compute ring calls");
        LowerCompute(out, called, level + 1);
    }
}

std::uint64_t g_constantCounter = 0;
std::uint64_t g_drawCounter = 0;

}

namespace GnmDriver {

std::vector<std::uint32_t> MergeEngines(std::span<const std::uint32_t> dcb, std::span<const std::uint32_t> ccb) {
    std::vector<std::uint32_t> out;
    out.reserve(dcb.size() + ccb.size());
    std::size_t constant = 0;
    const auto runConstant = [&](bool untilAhead) {
        while (constant < ccb.size() && !(untilAhead && g_constantCounter > g_drawCounter)) {
            const auto packet = PacketAt(ccb, constant, "constant command buffer");
            constant += packet.size();
            if (IsFiller(packet[0])) continue;
            switch (Opcode(packet[0])) {
                case OpIncrementCeCounter:
                    ++g_constantCounter;
                    break;
                case OpWaitOnDeCounterDiff:
                    if (packet.size() != 2) throw std::runtime_error("GnmDriver: invalid WAIT_ON_DE_COUNTER_DIFF size");
                    if (g_constantCounter - g_drawCounter >= packet[1]) NotImplemented_nid_no_patch("a constant engine wait on draw engine progress that has not happened yet");
                    break;
                case OpLoadConstRam: case OpWriteConstRam: case OpDumpConstRam: case OpNop:
                    Lower(out, packet);
                    break;
                default:
                    throw std::runtime_error("GnmDriver: constant engine packet " + std::to_string(Opcode(packet[0])) + " is not implemented");
            }
        }
    };
    struct ConditionalRange {
        std::size_t start;
        std::size_t sourceEnd;
    };
    std::vector<ConditionalRange> ranges;
    const auto closeRanges = [&](std::size_t draw) {
        std::erase_if(ranges, [&](const ConditionalRange& range) {
            if (range.sourceEnd > draw) return false;
            const auto words = out.size() - range.start;
            if (range.sourceEnd != draw) throw std::runtime_error("GnmDriver: a conditional execution range ends inside a packet");
            if (words > ConditionalRangeWords) throw std::runtime_error("GnmDriver: a conditional execution range is too long for the packets AGC runs");
            out[range.start - 1] = (out[range.start - 1] & ~ConditionalRangeWords) | static_cast<std::uint32_t>(words);
            return true;
        });
    };
    for (std::size_t draw = 0; draw < dcb.size();) {
        const auto packet = PacketAt(dcb, draw, "draw command buffer");
        draw += packet.size();
        if (IsFiller(packet[0])) {
            closeRanges(draw);
            continue;
        }
        switch (Opcode(packet[0])) {
            case OpCondExec:
                Lower(out, packet);
                if (packet.size() == 5) ranges.push_back({out.size(), draw + (packet[4] & ConditionalRangeWords)});
                break;
            case OpWaitOnCeCounter:
                if (!ranges.empty()) NotImplemented_nid_no_patch("a constant engine counter inside a conditional execution range");
                runConstant(true);
                if (g_constantCounter <= g_drawCounter) throw std::runtime_error("GnmDriver: the draw engine waits on a constant engine counter that is never incremented");
                break;
            case OpIncrementDeCounter:
                if (!ranges.empty()) NotImplemented_nid_no_patch("a constant engine counter inside a conditional execution range");
                ++g_drawCounter;
                break;
            case OpRewind:
                if (packet.size() != 2 || (packet[1] & RewindValid) == 0) NotImplemented_nid_no_patch("a REWIND packet in a submitted draw command buffer");
                break;
            default:
                Lower(out, packet);
        }
        closeRanges(draw);
    }
    if (!ranges.empty()) throw std::runtime_error("GnmDriver: a conditional execution range exceeds its draw command buffer");
    runConstant(false);
    return out;
}

}

namespace {

constexpr std::uint32_t FirstComputeQueue = 0x20;
constexpr std::uint32_t ComputePipes = 7;
constexpr std::uint32_t QueuesPerPipe = 8;
static_assert(ComputePipes * QueuesPerPipe <= AgcDriver::DriverDetail::SubmissionQueueEnd - FirstComputeQueue);

struct ComputeRing {
    const std::uint32_t* words = nullptr;
    std::uint32_t size = 0;
    volatile std::uint32_t* readOffset = nullptr;
    std::uint32_t writeOffset = 0;
    bool mapped = false;
};

std::mutex g_ringMutex;
std::array<ComputeRing, ComputePipes * QueuesPerPipe> g_rings;

void UseGcnShaders() {
    static const bool gcn = (AgcDriverUseGcnShaders_nid_postfix(), true);
    static_cast<void>(gcn);
}

ComputeRing& MappedRing(std::uint32_t id, const char* unmapped) {
    if (id == 0 || id > g_rings.size() || !g_rings[id - 1].mapped) NotImplemented_nid_no_patch(unmapped);
    return g_rings[id - 1];
}

void SubmitLocked(const char* func, std::span<const SubmissionBuffer> buffers) {
    static FrameStart frameStart;
    static const bool waitIdle = std::getenv("APS5_GNM_SUBMIT_WAIT_IDLE") != nullptr;
    static const bool orderCompute = std::getenv("APS5_GNM_ORDER_COMPUTE_GRAPHICS") != nullptr;
    if (waitIdle && g_workQueued.load(std::memory_order_acquire)) {
        if (orderCompute) AgcDriverWaitSubmissionPaced_nid_postfix(5000);
        else AgcDriverWaitGnmSubmissionPaced_nid_postfix(5000);
    }
    if (orderCompute && g_computeQueued.exchange(false, std::memory_order_acq_rel)) AgcDriverWaitSubmissionPaced_nid_postfix(5000);
    std::vector<std::vector<std::uint32_t>> merged;
    merged.reserve(buffers.size());
    for (const auto& entry : buffers) {
        std::vector<std::uint32_t> drawWords(entry.dcbBytes / 4);
        if (!GuestCopyIn_nid_no_patch(drawWords.data(), entry.dcb, entry.dcbBytes)) GuestFault_nid_no_patch(func);
        std::vector<std::uint32_t> constantWords;
        if (entry.ccbBytes != 0) {
            constantWords.resize(entry.ccbBytes / 4);
            if (!GuestCopyIn_nid_no_patch(constantWords.data(), entry.ccb, entry.ccbBytes)) GuestFault_nid_no_patch(func);
        }
        merged.push_back(GnmDriver::MergeEngines(drawWords, constantWords));
    }
    if (!g_frameStarted) {
        UseGcnShaders();
        AgcDriverSubmitGraphics_nid_postfix(frameStart.words, frameStart.size);
        g_frameStarted = true;
    }
    for (auto& commands : merged) AgcDriverSubmitGraphics_nid_postfix(commands.data(), static_cast<std::uint32_t>(commands.size()));
    g_workQueued.store(true, std::memory_order_release);
}

std::uintptr_t BufferLabel(std::uint32_t handle, std::uint32_t index) {
    return (VideoOutBufferLabelAddress_nid_postfix(static_cast<int>(handle)) + index * sizeof(std::uint64_t)) & ~std::uintptr_t{3};
}

void PatchFlip(const char* func, std::uint32_t* reserve, std::span<const std::uint32_t, FlipReserveWords> original, std::uint32_t handle, std::uint32_t index, std::uint32_t flipMode, std::int64_t flipArg) {
    if (original[0] != PrepareFlipHeader) throw std::runtime_error("GnmDriver: the command buffer does not end with a flip reservation");
    const std::uint32_t kind = original[1];
    const std::uint32_t labelLow = original[2];
    const std::uint32_t labelHigh = original[3];
    const std::uint32_t labelValue = original[4];
    if (kind != PrepareFlip && kind != PrepareFlipLabel && kind != PrepareFlipInterrupt && kind != PrepareFlipLabelInterrupt)
        NotImplemented_nid_no_patch("sceGnmSubmitAndFlipCommandBuffers with an unknown flip reservation kind");
    std::array<std::uint32_t, FlipReserveWords> patched{};
    auto* at = patched.data();
    if (static_cast<std::int32_t>(index) >= 0) {
        const auto bufferLabel = BufferLabel(handle, index);
        at = Emit(at, OpWriteData, {WriteDataToMemory, static_cast<std::uint32_t>(bufferLabel), static_cast<std::uint32_t>(bufferLabel >> 32), 1});
    }
    const auto argument = static_cast<std::uint64_t>(flipArg);
    *at++ = AgcDriver::FlipPacketHeader;
    *at++ = handle;
    *at++ = index;
    *at++ = flipMode;
    *at++ = static_cast<std::uint32_t>(argument);
    *at++ = static_cast<std::uint32_t>(argument >> 32);
    if (kind == PrepareFlipLabel || kind == PrepareFlipLabelInterrupt) at = Emit(at, OpWriteData, {WriteDataToMemory, labelLow & ~3u, labelHigh, labelValue});
    Nop(at, static_cast<std::uint32_t>(patched.data() + patched.size() - at) - 1);
    const GuestArena::HostWrite scope(reserve, sizeof(patched));
    if (!scope.Open() || !GuestWritable_nid_no_patch(reserve, sizeof(patched)) || !GuestCopyOut_nid_no_patch(reserve, patched.data(), sizeof(patched)))
        GuestFault_nid_no_patch(func);
}

bool MarkerLength(const char* marker, std::size_t maximum, std::size_t& length) {
    std::array<char, 256> chunk;
    for (length = 0; length < maximum;) {
        const auto offset = reinterpret_cast<std::uintptr_t>(marker + length) % chunk.size();
        const auto count = std::min(chunk.size() - offset, maximum - length);
        if (!GuestCopyIn_nid_no_patch(chunk.data(), marker + length, count)) return false;
        if (const auto* end = static_cast<const char*>(std::memchr(chunk.data(), 0, count))) {
            length += static_cast<std::size_t>(end - chunk.data());
            return true;
        }
        length += count;
    }
    return true;
}

int InsertMarker(std::uint32_t* cmd, std::uint32_t size, std::uint32_t kind, const char* marker, const std::uint32_t* color, const char* exportName) {
    if (!cmd || !marker || size < 2) return -1;
    const std::size_t words = size - 2;
    std::size_t length = 0;
    if (!MarkerLength(marker, words * 4, length)) return -1;
    const auto bytes = length + (color ? sizeof(*color) : 0);
    if (((bytes + 8) >> 2) + ((bytes + 0xc) >> 3) * 2 != words) return -1;
    if (words > HeaderCountMask) {
        const std::string message = std::string(exportName) + " for a marker whose packet count wraps; how such a buffer is walked is not measured";
        NotImplemented_nid_no_patch(message.c_str());
    }
    std::vector<std::uint32_t> packet(size);
    packet[0] = Header(OpNop, ((size - 2) & HeaderCountMask) + 1);
    packet[1] = kind;
    auto* text = reinterpret_cast<std::uint8_t*>(packet.data() + 2);
    if (!GuestCopyIn_nid_no_patch(text, marker, length)) return -1;
    if (color) std::memcpy(text + length + 1, color, sizeof(*color));
    const auto out = packet.size() * sizeof(std::uint32_t);
    const GuestArena::HostWrite scope(cmd, out);
    if (!scope.Open() || !GuestWritable_nid_no_patch(cmd, out)) return -1;
    return GuestCopyOut_nid_no_patch(cmd, packet.data(), out) ? 0 : -1;
}

}

extern "C" {

int APS5_VABI sceGnmSetPsShader(std::uint32_t* cmd, std::uint32_t size, const std::uint32_t* regs) {
    if (!cmd || size <= 0x27) return -1;
    if (!regs) {
        return WriteShaderPacket<0x28>(cmd, [](std::uint32_t* at) {
            at = Emit(at, OpSetShReg, {8, 0, 0});
            at = Emit(at, OpSetContextReg, {0x203, 0});
            Nop(at, 0x20);
        });
    }
    std::array<std::uint32_t, 12> local{};
    if (!ReadShaderRegs(regs, local)) return -1;
    return WriteShaderPacket<0x28>(cmd, [&](std::uint32_t* at) {
        at = Emit(at, OpSetShReg, {8, local[0], 0});
        at = Emit(at, OpSetShReg, {10, local[2], local[3]});
        at = Emit(at, OpSetContextReg, {0x1c4, local[4], local[5]});
        at = Emit(at, OpSetContextReg, {0x1b3, local[6], local[7]});
        at = SetRegisters(at, OpSetContextReg, {{0x1b6, local[8]}, {0x1b8, local[9]}, {0x203, local[10]}, {0x8f, local[11]}});
        Nop(at, 11);
    });
}

int APS5_VABI sceGnmSetVsShader(std::uint32_t* cmd, std::uint32_t size, const std::uint32_t* regs, std::uint32_t modifier) {
    if (!cmd || size <= 0x1c || !regs || (modifier & 0xfcfffc3fu)) return -1;
    std::array<std::uint32_t, 7> local{};
    if (!ReadShaderRegs(regs, local)) return -1;
    const std::uint32_t rsrc1 = modifier == 0 ? local[2] : (local[2] & 0xfcfffc3fu) | modifier;
    return WriteShaderPacket<0x1d>(cmd, [&](std::uint32_t* at) {
        at = Emit(at, OpSetShReg, {0x48, local[0], 0});
        at = Emit(at, OpSetShReg, {0x4a, rsrc1, local[3]});
        at = SetRegisters(at, OpSetContextReg, {{0x207, local[6]}, {0x1b1, local[4]}, {0x1c3, local[5]}});
        Nop(at, 11);
    });
}

int APS5_VABI sceGnmSetCsShader(std::uint32_t* cmd, std::uint32_t size, const std::uint32_t* regs) {
    if (!cmd || size <= 0x18 || !regs) return -1;
    std::array<std::uint32_t, 7> local{};
    if (!ReadShaderRegs(regs, local)) return -1;
    return WriteShaderPacket<0x19>(cmd, [&](std::uint32_t* at) {
        at = Emit(at, OpSetShReg, {0x20c, local[0], 0});
        at = Emit(at, OpSetShReg, {0x212, local[2], local[3]});
        at = Emit(at, OpSetShReg, {0x207, local[4], local[5], local[6]});
        Nop(at, 11);
    });
}

int APS5_VABI sceGnmSetEsShader(std::uint32_t* cmd, std::uint32_t size, const std::uint32_t* regs, std::uint32_t modifier) {
    if (!cmd || size < 0x14 || !regs || (modifier & 0xfcfffc3fu)) return -1;
    std::array<std::uint32_t, 4> local{};
    if (!ReadShaderRegs(regs, local)) return -1;
    const std::uint32_t rsrc1 = modifier == 0 ? local[2] : (local[2] & 0xfcfffc3fu) | modifier;
    return WriteShaderPacket<0x14>(cmd, [&](std::uint32_t* at) {
        at = Emit(at, OpSetShReg, {0xc8, local[0], 0});
        at = Emit(at, OpSetShReg, {0xca, rsrc1, local[3]});
        Nop(at, 11);
    });
}

int APS5_VABI sceGnmSetGsShader(std::uint32_t* cmd, std::uint32_t size, const std::uint32_t* regs) {
    if (!cmd || size < 0x1d || !regs) return -1;
    std::array<std::uint32_t, 7> local{};
    if (!ReadShaderRegs(regs, local)) return -1;
    return WriteShaderPacket<0x1d>(cmd, [&](std::uint32_t* at) {
        at = Emit(at, OpSetShReg, {0x88, local[0], 0});
        at = Emit(at, OpSetShReg, {0x8a, local[2], local[3]});
        at = SetRegisters(at, OpSetContextReg, {{0x2e5, local[4]}, {0x29b, local[5]}, {0x2e4, local[6]}});
        Nop(at, 11);
    });
}

int APS5_VABI sceGnmSetHsShader(std::uint32_t* cmd, std::uint32_t size, const std::uint32_t* regs, std::uint32_t lsHsConfig) {
    if (!cmd || size < 0x1e || !regs) return -1;
    std::array<std::uint32_t, 7> local{};
    if (!ReadShaderRegs(regs, local)) return -1;
    return WriteShaderPacket<0x1e>(cmd, [&](std::uint32_t* at) {
        at = Emit(at, OpSetShReg, {0x108, local[0], 0});
        at = Emit(at, OpSetShReg, {0x10a, local[2], local[3]});
        at = Emit(at, OpSetContextReg, {0x286, local[5], local[6]});
        at = SetRegisters(at, OpSetContextReg, {{0x2db, local[4]}, {0x2d6, lsHsConfig}});
        Nop(at, 11);
    });
}

int APS5_VABI sceGnmSetLsShader(std::uint32_t* cmd, std::uint32_t size, const std::uint32_t* regs, std::uint32_t modifier) {
    if (!cmd || size < 0x17 || !regs) return -1;
    const std::uint32_t mask = (modifier & 0xfffffc3fu) == 0 ? 0xfffffc3fu : 0xfcfffc3fu;
    if (modifier & mask) return -1;
    std::array<std::uint32_t, 4> local{};
    if (!ReadShaderRegs(regs, local)) return -1;
    const std::uint32_t rsrc1 = modifier == 0 ? local[2] : (local[2] & mask) | modifier;
    return WriteShaderPacket<0x17>(cmd, [&](std::uint32_t* at) {
        at = Emit(at, OpSetShReg, {0x148, local[0], 0});
        at = Emit(at, OpSetShReg, {0x14b, local[3]});
        at = Emit(at, OpSetShReg, {0x14a, rsrc1, local[3]});
        Nop(at, 11);
    });
}

std::uint32_t APS5_VABI sceGnmDrawInitDefaultHardwareState_nid_disambig1(std::uint32_t* cmd, std::uint32_t size) {
    return WriteDrawDefaultHardwareState(cmd, size, 0x6000000);
}

std::uint32_t APS5_VABI sceGnmDrawInitDefaultHardwareState175(std::uint32_t* cmd, std::uint32_t size) {
    return WriteDrawDefaultHardwareState(cmd, size, 0x6020000);
}

std::uint32_t APS5_VABI sceGnmDrawInitDefaultHardwareState200_nid_disambig1(std::uint32_t* cmd, std::uint32_t size) {
    if (size < HwInitPacketWords) return 0;
    if (sceKernelIsNeoMode() != 0) return WriteHardwareState(cmd, GnmNeo::HardwareState200);
    return WriteHardwareState(cmd, BaseHardwareState200);
}

std::uint32_t APS5_VABI sceGnmDrawInitDefaultHardwareState350_nid_disambig1(std::uint32_t* cmd, std::uint32_t size) {
    if (!cmd) return static_cast<std::uint32_t>(-1);
    if (size < HwInitPacketWords) return 0;
    if (sceKernelIsNeoMode()) return WriteHardwareState(cmd, GnmNeo::HardwareState350);
    return WriteHardwareState(cmd, BaseHardwareState350);
}

std::uint32_t APS5_VABI sceGnmDrawInitToDefaultContextState_nid_disambig1(std::uint32_t* cmd, std::uint32_t size) {
    if (!cmd) return static_cast<std::uint32_t>(-1);
    if (size != 0x20u) return 0;
    const bool neo = sceKernelIsNeoMode() != 0;
    const void* state = neo ? static_cast<const void*>(GnmNeo::ContextState.data()) : BaseContextState.data();
    const std::size_t bytes = neo ? sizeof(GnmNeo::ContextState) : sizeof(BaseContextState);
    const GuestArena::HostWrite scope(cmd, bytes);
    if (!scope.Open() || !GuestWritable_nid_no_patch(cmd, bytes)) return static_cast<std::uint32_t>(-1);
    return GuestCopyOut_nid_no_patch(cmd, state, bytes) ? 0x20u : static_cast<std::uint32_t>(-1);
}

std::uint32_t APS5_VABI sceGnmDrawInitToDefaultContextState400_nid_disambig1(std::uint32_t* cmd, std::uint32_t size) {
    if (!cmd) return static_cast<std::uint32_t>(-1);
    if (size != HwInitPacketWords) return 0;
    const bool neo = sceKernelIsNeoMode() != 0;
    const void* state = neo ? static_cast<const void*>(GnmNeo::ContextState400.data()) : BaseContextState400.data();
    const std::size_t bytes = neo ? sizeof(GnmNeo::ContextState400) : sizeof(BaseContextState400);
    const GuestArena::HostWrite scope(cmd, bytes);
    if (!scope.Open() || !GuestWritable_nid_no_patch(cmd, bytes)) return static_cast<std::uint32_t>(-1);
    return GuestCopyOut_nid_no_patch(cmd, state, bytes) ? HwInitPacketWords : static_cast<std::uint32_t>(-1);
}

std::uint32_t APS5_VABI sceGnmDispatchInitDefaultHardwareState(std::uint32_t* cmd, std::uint32_t size) {
    if (size < HwInitPacketWords) return 0;
    std::array<std::uint32_t, HwInitPacketWords> local{};
    auto* at = Emit(local.data(), OpSetShReg, {0x216, 0xffffffffu}, true);
    at = Emit(at, OpSetShReg, {0x217, 0xffffffffu}, true);
    at = Emit(at, OpSetShReg, {0x215, 0x170}, true);
    at = Emit(at, OpAcquireMem, {0x28000000u, 0, 0, 0, 0, 10});
    Nop(at, static_cast<std::uint32_t>(local.data() + local.size() - at) - 1);
    if (cmd == nullptr) return static_cast<std::uint32_t>(-1);
    const GuestArena::HostWrite scope(cmd, sizeof(local));
    if (!scope.Open() || !GuestWritable_nid_no_patch(cmd, sizeof(local))) return static_cast<std::uint32_t>(-1);
    return GuestCopyOut_nid_no_patch(cmd, local.data(), sizeof(local)) ? HwInitPacketWords : static_cast<std::uint32_t>(-1);
}

int APS5_VABI sceGnmSetVgtControl_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, std::uint32_t primGroupSizeMinusOne, std::uint32_t partialVsWaveMode, std::uint32_t switchOnlyOnEop) {
    if (!cmdbuf || size != 3u || primGroupSizeMinusOne >= 256u || (partialVsWaveMode | switchOnlyOnEop) >= 2u) return -1;
    const bool neo = sceKernelIsNeoMode() != 0;
    std::uint32_t value = primGroupSizeMinusOne | (partialVsWaveMode << 16u);
    if (neo) value = switchOnlyOnEop != 0u ? value | 0x740000u : primGroupSizeMinusOne | 0x6d0000u;
    const std::array<std::uint32_t, 3> packet{neo ? 0xc0017900u : 0xc0016900u, neo ? 0x40000258u : 0x2aau, value};
    if (!GuestCopyOut_nid_no_patch(cmdbuf, packet.data(), sizeof(packet))) return -1;
    return 0;
}

int APS5_VABI sceGnmResetVgtControl_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size) {
    if (!cmdbuf || size != 3u) return -1;
    const bool neo = sceKernelIsNeoMode() != 0;
    const std::array<std::uint32_t, 3> packet{neo ? 0xc0017900u : 0xc0016900u, neo ? 0x40000258u : 0x2aau, neo ? 0x6d007fu : 0xffu};
    if (!GuestCopyOut_nid_no_patch(cmdbuf, packet.data(), sizeof(packet))) return -1;
    return 0;
}

int APS5_VABI sceGnmInsertPushMarker(std::uint32_t* cmd, std::uint32_t size, const char* marker) {
    return InsertMarker(cmd, size, MarkerPush, marker, nullptr, "sceGnmInsertPushMarker");
}

int APS5_VABI sceGnmInsertSetMarker(std::uint32_t* cmd, std::uint32_t size, const char* marker) {
    return InsertMarker(cmd, size, MarkerSet, marker, nullptr, "sceGnmInsertSetMarker");
}

int APS5_VABI sceGnmInsertPushColorMarker(std::uint32_t* cmd, std::uint32_t size, const char* marker, std::uint32_t color) {
    return InsertMarker(cmd, size, MarkerColorPush, marker, &color, "sceGnmInsertPushColorMarker");
}

int APS5_VABI sceGnmInsertPopMarker(std::uint32_t* cmd, std::uint32_t size) {
    if (!cmd || size != 6) return -1;
    return WriteShaderPacket<6>(cmd, [](std::uint32_t* at) { Emit(at, OpNop, {MarkerPop, 0, 0, 0, 0}); });
}

int APS5_VABI sceGnmInsertDingDongMarker_nid_disambig1(std::uint32_t* cmd, std::uint32_t size) {
    if (!cmd || size != 4) return -1;
    return WriteShaderPacket<4>(cmd, [](std::uint32_t* at) { Nop(at, 3); });
}

int APS5_VABI sceGnmInsertSetColorMarker(std::uint32_t* cmd, std::uint32_t size, const char* marker, std::uint32_t color) {
    return InsertMarker(cmd, size, MarkerColorSet, marker, &color, "sceGnmInsertSetColorMarker");
}

int APS5_VABI sceGnmInsertWaitFlipDone(std::uint32_t* cmd, std::uint32_t size, std::uint32_t handle, std::uint32_t index) {
    if (size != 7) return -1;
    const auto label = BufferLabel(handle, index);
    return WriteShaderPacket<7>(cmd, [&](std::uint32_t* at) {
        Emit(at, OpWaitRegMem, {WaitMemoryEqual, static_cast<std::uint32_t>(label), static_cast<std::uint32_t>(label >> 32), 0, 0xffffffffu, 10});
    });
}

int APS5_VABI sceGnmSubmitCommandBuffers(std::uint32_t count, std::uint32_t* const* dcbs, const std::uint32_t* dcbBytes, std::uint32_t* const* ccbs, const std::uint32_t* ccbBytes) {
    if (!dcbs || !dcbBytes) return GNM_ERROR_SUBMISSION_FAILED_INVALID_ARGUMENT;
    std::vector<SubmissionBuffer> buffers;
    if (const int error = CopySubmission(__func__, count, dcbs, dcbBytes, ccbs, ccbBytes, buffers)) return error;
    std::lock_guard lock(g_submitMutex);
    SubmitLocked(__func__, buffers);
    return 0;
}

int APS5_VABI sceGnmSubmitAndFlipCommandBuffers(std::uint32_t count, std::uint32_t* const* dcbs, const std::uint32_t* dcbBytes, std::uint32_t* const* ccbs, const std::uint32_t* ccbBytes,
    std::uint32_t handle, std::uint32_t index, std::uint32_t flipMode, std::int64_t flipArg) {
    if (count == 0) return GNM_ERROR_SUBMISSION_FAILED_INVALID_ARGUMENT;
    std::vector<SubmissionBuffer> buffers;
    if (const int error = CopySubmission(__func__, count, dcbs, dcbBytes, ccbs, ccbBytes, buffers)) return error;
    const auto& last = buffers.back();
    if (last.dcbBytes < FlipReserveWords * 4) throw std::runtime_error("GnmDriver: the last command buffer has no room for a flip reservation");
    std::uint32_t* reserve = last.dcb + last.dcbBytes / 4 - FlipReserveWords;
    std::array<std::uint32_t, FlipReserveWords> reserveWords{};
    if (!GuestCopyIn_nid_no_patch(reserveWords.data(), reserve, sizeof(reserveWords))) GuestFault_nid_no_patch(__func__);
    if (reserveWords[0] != PrepareFlipHeader) throw std::runtime_error("GnmDriver: the command buffer does not end with a flip reservation");
    const std::uint32_t kind = reserveWords[1];
    if (kind != PrepareFlip && kind != PrepareFlipLabel && kind != PrepareFlipInterrupt && kind != PrepareFlipLabelInterrupt)
        return GNM_ERROR_FLIP_RESERVATION_INVALID;
    if (!VideoOutBufferRegistered_nid_postfix(static_cast<int>(handle), static_cast<int>(index))) return GNM_ERROR_FLIP_REQUEST_FAILED;
    if (kind == PrepareFlipInterrupt || kind == PrepareFlipLabelInterrupt) NotImplemented_nid_no_patch("sceGnmSubmitAndFlipCommandBuffers with an interrupt flip reservation kind");
    std::lock_guard lock(g_submitMutex);
    PatchFlip(__func__, reserve, reserveWords, handle, index, flipMode, flipArg);
    SubmitLocked(__func__, buffers);
    return 0;
}

int APS5_VABI sceGnmSubmitDone() {
    std::lock_guard lock(g_submitMutex);
    g_frameStarted = false;
    return 0;
}

int APS5_VABI sceGnmAreSubmitsAllowed() {
    return 1;
}

void APS5_VABI sceGnmFlushGarlic() {
    std::atomic_thread_fence(std::memory_order_seq_cst);
}

int APS5_VABI sceGnmAddEqEvent(KernelEqueue eq, std::uint64_t id, void* udata) {
    if (eq == 0 || !EqueuePin_nid_postfix(eq)) throw std::runtime_error(std::string(__func__) + ": invalid event queue");
    const std::uint8_t kind = static_cast<std::uint8_t>(id);
    if (kind == 0x08 || kind == 0x84) return SCE_KERNEL_ERROR_EPERM;
    if ((kind >= 0x59 && kind <= 0x7f) || kind >= 0x8a) return SCE_KERNEL_ERROR_EINVAL;
    if (id < ComputePipes)
        return AgcDriverAddQueueRangeEqEvent_nid_postfix(eq, FirstComputeQueue + static_cast<std::uint32_t>(id) * QueuesPerPipe, QueuesPerPipe, static_cast<std::uintptr_t>(id), udata);
    if (id != GfxEndOfPipeEvent) NotImplemented_nid_no_patch("sceGnmAddEqEvent for an event other than the graphics end of pipe and the releases of the seven compute pipes");
    return AgcDriverAddQueueRangeEqEvent_nid_postfix(eq, 0, 1, static_cast<std::uintptr_t>(id), udata);
}

int APS5_VABI sceGnmDeleteEqEvent(KernelEqueue eq, std::uint64_t id) {
    return AgcDriverDeleteQueueEqEvent_nid_postfix(eq, static_cast<std::uintptr_t>(id));
}

int APS5_VABI sceGnmGetEqEventType(const KernelEvent* ev) {
    if (!ev) throw std::runtime_error(std::string(__func__) + ": not a graphics event");
    KernelEvent local{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&local, ev, sizeof(local));
    errno = savedErrno;
    if (!copied) throw std::runtime_error(std::string(__func__) + ": unreadable event");
    if (local.filter != EvfiltGraphicsCore) throw std::runtime_error(std::string(__func__) + ": not a graphics event");
    return static_cast<int>(local.ident);
}

int APS5_VABI sceGnmGetOffChipTessellationBufferSize_nid_disambig1(void) {
    return 0x800000;
}

bool APS5_VABI sceGnmDriverTraceInProgress_nid_disambig1(void) {
    return false;
}

bool APS5_VABI sceGnmIsUserPaEnabled() {
    return false;
}

bool APS5_VABI sceGnmDriverCaptureInProgress() {
    return false;
}

int APS5_VABI sceGnmCreateWorkloadStream_nid_disambig1(std::uint64_t name, std::uint32_t* stream) {
    if (name == 0 || !stream) return 3;
    const std::uint32_t value = 1;
    if (!GuestCopyOut_nid_no_patch(stream, &value, sizeof(value))) return 3;
    return 0;
}

int APS5_VABI sceGnmBeginWorkload_nid_disambig1(std::uint32_t stream, std::uint64_t* workload) {
    if (!workload) return 3;
    const std::uint64_t value = stream < 0x10 ? 1 : 0;
    if (!GuestCopyOut_nid_no_patch(workload, &value, sizeof(value))) return 3;
    return stream < 0x10 ? 0 : 1;
}

int APS5_VABI sceGnmEndWorkload_nid_disambig1(std::uint64_t workload) {
    if (workload == 0) return 2;
    return ((workload >> 56) & 0xff) > 0xf ? 2 : 0;
}

int APS5_VABI sceGnmDriverTriggerCapture() {
    return GNM_ERROR_CAPTURE_RAZOR_NOT_LOADED;
}

int APS5_VABI sceGnmValidateCommandBuffers() {
    return GNM_ERROR_VALIDATION_NOT_ENABLED;
}

bool APS5_VABI sceRazorIsLoaded() {
    return false;
}

int APS5_VABI sceRazorCaptureImmediate() {
    return GNM_ERROR_CAPTURE_FAILED_INTERNAL;
}

int APS5_VABI sceRazorCaptureSinceLastFlip() {
    return GNM_ERROR_CAPTURE_FAILED_INTERNAL;
}

int APS5_VABI sceRazorCaptureCommandBuffersOnlyImmediate() {
    return GNM_ERROR_CAPTURE_FAILED_INTERNAL;
}

int APS5_VABI sceRazorCaptureCommandBuffersOnlySinceLastFlip() {
    return GNM_ERROR_CAPTURE_FAILED_INTERNAL;
}

int APS5_VABI sceGnmDebugHardwareStatus() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceGnmDingDong(std::uint32_t id, std::uint32_t nextOffsetInDwords) {
    std::lock_guard lock(g_ringMutex);
    auto& ring = MappedRing(id, "sceGnmDingDong for a queue id that is not mapped");
    const std::uint32_t target = std::min(nextOffsetInDwords, ring.size);
    const std::uint32_t start = ring.writeOffset % ring.size;
    std::size_t count = 0;
    if (ring.writeOffset != target) count = target == ring.size ? ring.size - start : (target + ring.size - start) % ring.size;
    std::vector<std::uint32_t> words;
    words.reserve(count);
    for (std::size_t i = 0; i < count; ++i) words.push_back(ring.words[(start + i) % ring.size]);
    std::vector<std::uint32_t> lowered;
    std::size_t at = 0;
    for (; at < words.size();) {
        if (!IsFiller(words[at]) && (words[at] >> 30) == 3 && ((words[at] >> 16) & 0x3fffu) + 2 > words.size() - at) break;
        const auto packet = GnmDriver::PacketAt(words, at, "compute ring");
        if (!IsFiller(packet[0]) && Opcode(packet[0]) == OpRewind && (packet[1] & RewindValid) == 0)
            NotImplemented_nid_no_patch("sceGnmDingDong with a REWIND packet in the ring");
        at += packet.size();
        if (!IsFiller(packet[0])) LowerCompute(lowered, packet, 0);
    }
    if (!lowered.empty()) {
        static const bool orderCompute = std::getenv("APS5_GNM_ORDER_COMPUTE_GRAPHICS") != nullptr;
        if (orderCompute && g_workQueued.exchange(false, std::memory_order_acq_rel)) AgcDriverWaitSubmissionPaced_nid_postfix(5000);
        if (orderCompute) g_computeQueued.store(true, std::memory_order_release);
        g_workQueued.store(true, std::memory_order_release);
        const Packet packet{lowered.data(), static_cast<std::uint32_t>(lowered.size()), 0, {}};
        sceAgcDriverSubmitAcb(FirstComputeQueue + id - 1, &packet);
    }
    ring.writeOffset = at == words.size() ? target : (start + static_cast<std::uint32_t>(at)) % ring.size;
    *ring.readOffset = target;
    return 0;
}

int APS5_VABI sceGnmDisableMipStatsReport() {
    return 0;
}

int APS5_VABI sceGnmGetEqTimeStamp() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

std::uint64_t APS5_VABI sceGnmGetTheTessellationFactorRingBufferBaseAddress() {
    return 0xff0000000ull;
}

int APS5_VABI sceGnmLogicalCuIndexToPhysicalCuIndex(std::uint32_t engine, std::uint32_t cuIndex) {
    if (engine <= 1 && cuIndex < 9) return -1;
    return 0;
}

std::uint32_t APS5_VABI sceGnmLogicalCuMaskToPhysicalCuMask(std::uint32_t, std::uint32_t mask) {
    return mask;
}

int APS5_VABI sceGnmMapComputeQueue(std::uint32_t pipe, std::uint32_t queue, void* ring, std::uint32_t ringSizeInDwords, void* readOffset) {
    if (pipe >= ComputePipes) return ComputeQueueInvalidPipe;
    if (queue >= QueuesPerPipe) return ComputeQueueInvalidPipe + 1;
    if ((ringSizeInDwords & (ringSizeInDwords - 1u)) != 0) return ComputeQueueInvalidPipe + 2;
    if (reinterpret_cast<std::uintptr_t>(ring) % 256 != 0) return ComputeQueueInvalidPipe + 3;
    if (reinterpret_cast<std::uintptr_t>(readOffset) % 4 != 0) return ComputeQueueInvalidPipe + 4;
    if (!ring || ringSizeInDwords == 0 || !readOffset)
        NotImplemented_nid_no_patch("sceGnmMapComputeQueue for a missing or zero-size ring or a missing read offset");
    std::lock_guard lock(g_ringMutex);
    const auto slot = pipe * QueuesPerPipe + queue;
    if (g_rings[slot].mapped) return ComputeQueueInvalidPipe + 0xff;
    UseGcnShaders();
    g_rings[slot] = {static_cast<const std::uint32_t*>(ring), ringSizeInDwords, static_cast<volatile std::uint32_t*>(readOffset), 0, true};
    return static_cast<int>(slot) + 1;
}

int APS5_VABI sceGnmRequestFlipAndSubmitDone() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

namespace {

constexpr int MipStatsReportUnaligned = static_cast<int>(0x80000001u);
constexpr int MipStatsReportWrongSize = static_cast<int>(0x80000002u);
constexpr std::uint32_t MipStatsReportBytes = 0x1040;
constexpr std::uint32_t MipStatsShortReportBytes = 0x1000;

std::atomic<bool> g_mipStatsReportSetUp{false};

int MipStatsReport(const void* reportBuffer, std::uint32_t reportSize) {
    if (!reportBuffer) NotImplemented_nid_no_patch("sceGnmSetupMipStatsReport and sceGnmRequestMipStatsReportAndReset for a report buffer that is missing");
    const bool aligned = reinterpret_cast<std::uintptr_t>(reportBuffer) % 64 == 0;
    if (reportSize == MipStatsReportBytes) return aligned ? 0 : MipStatsReportUnaligned;
    if (aligned && reportSize == MipStatsShortReportBytes) return MipStatsReportWrongSize;
    NotImplemented_nid_no_patch("sceGnmSetupMipStatsReport and sceGnmRequestMipStatsReportAndReset for a size other than 0x1040 and 0x1000, or an address that is not 64-byte aligned with a size other than 0x1040");
}

}

int APS5_VABI sceGnmRequestMipStatsReportAndReset(void* reportBuffer, std::uint32_t reportSize) {
    if (!g_mipStatsReportSetUp.load()) NotImplemented_nid_no_patch("sceGnmRequestMipStatsReportAndReset before a setup");
    return MipStatsReport(reportBuffer, reportSize);
}

int APS5_VABI sceGnmSetGsRingSizes(std::uint32_t esgsRingSize, std::uint32_t gsvsRingSize) {
    constexpr std::uint32_t MinRingSize = 0x400000;
    constexpr std::uint32_t MaxRingSize = 0x800000;
    constexpr std::uint32_t RingAlignment = 0x100000;
    for (const auto size : {esgsRingSize, gsvsRingSize})
        if (size < MinRingSize || size > MaxRingSize || size % RingAlignment != 0)
            return 0x08000000;
    return 0;
}

int APS5_VABI sceGnmSetupMipStatsReport(void* reportBuffer, std::uint32_t reportSize) {
    const int result = MipStatsReport(reportBuffer, reportSize);
    if (result == 0) g_mipStatsReportSetUp.store(true);
    return result;
}

int APS5_VABI sceGnmUnmapComputeQueue(std::uint32_t id) {
    std::lock_guard lock(g_ringMutex);
    auto& ring = MappedRing(id, "sceGnmUnmapComputeQueue for a queue id that is not mapped");
    ring = {};
    return 1;
}

int APS5_VABI sceGnmSetEmbeddedPsShader_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t, std::uint32_t shaderId, std::uint32_t) {
    if (!cmdbuf) return -1;
    if (shaderId > 1) return Failure;
    const bool black = shaderId == 0;
    const auto* code = black ? GnmNeo::BlackPs.data() : GnmNeo::DepthOnlyPs.data();
    return WriteShaderPacket<30>(cmdbuf, [&](std::uint32_t* words) {
        auto* at = Emit(words, OpSetShReg, {8, AddressLo(code), AddressHi(code)});
        at = Emit(at, OpSetShReg, {10, black ? 0xc0000u : 0x2000u, black ? 4u : 0u});
        at = Emit(at, OpSetContextReg, {0x1c4, 0, black ? 4u : 2u});
        at = Emit(at, OpSetContextReg, {0x1b3, 2, 2});
        at = Emit(at, OpSetContextReg, {0x1b6, 0});
        at = Emit(at, OpSetContextReg, {0x1b8, 0});
        at = Emit(at, OpSetContextReg, {0x203, 0x10});
        at = Emit(at, OpSetContextReg, {0x8f, black ? 0xfu : 3u});
        at[0] = 0xc00a1000u;
        at[1] = 0;
    });
}

int APS5_VABI sceGnmSetEmbeddedVsShader_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t, std::uint32_t shaderId, std::uint32_t) {
    if (!cmdbuf) return -1;
    if (shaderId != 0) return Failure;
    const auto* code = GnmNeo::FullscreenVs.data();
    return WriteShaderPacket<19>(cmdbuf, [&](std::uint32_t* words) {
        auto* at = Emit(words, OpSetShReg, {0x48, AddressLo(code), AddressHi(code)});
        at = Emit(at, OpSetShReg, {0x4a, 0xc0000, 4});
        at = Emit(at, OpSetContextReg, {0x207, 0});
        at = Emit(at, OpSetContextReg, {0x1b1, 0});
        at = Emit(at, OpSetContextReg, {0x1c3, 4});
        at[0] = 0xc00a1000u;
        at[1] = 0;
    });
}

int APS5_VABI sceGnmDestroyWorkloadStream_nid_disambig1(std::uint32_t stream) {
    return stream - 1 >= 0xf ? 1 : 0;
}

int APS5_VABI sceGnmDingDongForWorkload_nid_disambig1(std::uint32_t vqueueId, std::uint32_t nextOffsetDw, std::uint64_t) {
    if (vqueueId == 0) return 0;
    return sceGnmDingDong(vqueueId, nextOffsetDw);
}

int APS5_VABI sceGnmGetGpuBlockStatus_nid_disambig1(void) {
    return 0;
}

int APS5_VABI sceGnmGetGpuCoreClockFrequency_nid_disambig1(void) {
    return sceKernelIsNeoMode() != 0 ? 911000000 : 800000000;
}

int APS5_VABI sceGnmGetGpuInfoStatus_nid_disambig1(void) {
    return 0;
}

int APS5_VABI sceGnmGetLastWaitedAddress_nid_disambig1(void) {
    return 0;
}

int APS5_VABI sceGnmGetNumTcaUnits_nid_disambig1(void) {
    return TcaUnits;
}

int APS5_VABI sceGnmGetPhysicalCounterFromVirtualized_nid_disambig1(void) {
    return Failure;
}

int APS5_VABI sceGnmGetProtectionFaultTimeStamp_nid_disambig1(void) {
    return 0;
}

int APS5_VABI sceGnmGetShaderProgramBaseAddress_nid_disambig1(void) {
    return 0;
}

int APS5_VABI sceGnmGetShaderStatus_nid_disambig1(void) {
    return 0;
}

int APS5_VABI sceGnmInsertThreadTraceMarker_nid_disambig1(void) {
    return 0;
}

int APS5_VABI sceGnmLogicalTcaUnitToPhysical_nid_disambig1(std::uint32_t unit) {
    return static_cast<int>((TcaUnitMap >> ((unit * 4) & 31)) & 0xf);
}

int APS5_VABI sceGnmMapComputeQueueWithPriority_nid_disambig1(std::uint32_t pipe, std::uint32_t queue, void* ring, std::uint32_t ringSizeInDwords, void* readOffset, std::uint32_t priority) {
    if (pipe >= ComputePipes) return ComputeQueueInvalidPipe;
    if (queue >= QueuesPerPipe) return ComputeQueueInvalidPipe + 1;
    if ((ringSizeInDwords & (ringSizeInDwords - 1u)) != 0) return ComputeQueueInvalidPipe + 2;
    if (reinterpret_cast<std::uintptr_t>(ring) % 256 != 0) return ComputeQueueInvalidPipe + 3;
    if (reinterpret_cast<std::uintptr_t>(readOffset) % 4 != 0 || priority > 1) return ComputeQueueInvalidPipe + 4;
    return sceGnmMapComputeQueue(pipe, queue, ring, ringSizeInDwords, readOffset);
}

int APS5_VABI sceGnmRequestFlipAndSubmitDoneForWorkload_nid_disambig1(std::uint64_t, std::uint32_t*, std::uint32_t size, std::uint32_t, std::uint32_t, std::uint32_t, std::int64_t) {
    return size < FlipCommandWords ? FlipCommandTooSmall : GpuUnavailable;
}

int APS5_VABI sceGnmSetWaveLimitMultipliers_nid_disambig1(std::uint32_t, const std::uint8_t*) {
    return 1;
}

int APS5_VABI sceGnmSubmitAndFlipCommandBuffersForWorkload_nid_disambig1(std::uint64_t, std::uint32_t count, std::uint32_t* const* dcbs, const std::uint32_t* dcbBytes, std::uint32_t* const* ccbs, const std::uint32_t* ccbBytes,
    std::uint32_t handle, std::uint32_t index, std::uint32_t flipMode, std::int64_t flipArg) {
    return sceGnmSubmitAndFlipCommandBuffers(count, dcbs, dcbBytes, ccbs, ccbBytes, handle, index, flipMode, flipArg);
}

int APS5_VABI sceGnmSubmitCommandBuffersForWorkload_nid_disambig1(std::uint64_t, std::uint32_t count, std::uint32_t* const* dcbs, const std::uint32_t* dcbBytes, std::uint32_t* const* ccbs, const std::uint32_t* ccbBytes) {
    return sceGnmSubmitCommandBuffers(count, dcbs, dcbBytes, ccbs, ccbBytes);
}

int APS5_VABI sceGnmValidateDisableDiagnostics_nid_disambig1(void) {
    return GNM_ERROR_VALIDATION_NOT_ENABLED;
}

int APS5_VABI sceGnmValidateDisableDiagnostics2_nid_disambig1(void) {
    return GNM_ERROR_VALIDATION_NOT_ENABLED;
}

int APS5_VABI sceGnmValidateDispatchCommandBuffers_nid_disambig1(void) {
    return GNM_ERROR_VALIDATION_NOT_ENABLED;
}

int APS5_VABI sceGnmValidateDrawCommandBuffers_nid_disambig1(void) {
    return GNM_ERROR_VALIDATION_NOT_ENABLED;
}

int APS5_VABI sceGnmValidateGetDiagnosticInfo_nid_disambig1(void) {
    return GNM_ERROR_VALIDATION_NOT_ENABLED;
}

int APS5_VABI sceGnmValidateGetDiagnostics_nid_disambig1(void) {
    return GNM_ERROR_VALIDATION_NOT_ENABLED;
}

int APS5_VABI sceGnmValidateGetVersion_nid_disambig1(void) {
    return 0;
}

int APS5_VABI sceGnmValidateOnSubmitEnabled_nid_disambig1(void) {
    return 0;
}

int APS5_VABI sceGnmValidateResetState_nid_disambig1(void) {
    return GNM_ERROR_VALIDATION_NOT_ENABLED;
}

int APS5_VABI sceGnmValidationRegisterMemoryCheckCallback_nid_disambig1(void) {
    return GNM_ERROR_VALIDATION_NOT_ENABLED;
}

}

namespace {

template <std::size_t Words, typename Fn>
int WriteSharedCommandBuffer(std::uint32_t* cmdbuf, Fn&& write) {
    if (!cmdbuf) return -1;
    std::array<std::uint32_t, Words> local{};
    if (!GuestCopyIn_nid_no_patch(local.data(), cmdbuf, sizeof(local))) return -1;
    const int result = write(local.data());
    if (result != 0) return result;
    return GuestCopyOut_nid_no_patch(cmdbuf, local.data(), sizeof(local)) ? 0 : -1;
}

template <std::size_t Words>
bool ReadSharedShaderRegs(const std::uint32_t* regs, std::array<std::uint32_t, Words>& local) {
    return regs && GuestCopyIn_nid_no_patch(local.data(), regs, sizeof(local)) && local[1] == 0;
}

}

extern "C" {

int APS5_VABI sceGnmComputeWaitOnAddress_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, std::uint64_t address, std::uint32_t mask, std::uint32_t compare, std::uint32_t reference) {
    if (!cmdbuf || size != 14) return -1;
    return WriteSharedCommandBuffer<14>(cmdbuf, [&](std::uint32_t* buffer) { return GnmCommandWriters::ComputeWaitOnAddress(buffer, size, address, mask, compare, reference); });
}

int APS5_VABI sceGnmComputeWaitSemaphore_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, std::uint64_t semaphoreAddress, std::uint32_t flags) {
    if (!cmdbuf || size != 10) return -1;
    return WriteSharedCommandBuffer<10>(cmdbuf, [&](std::uint32_t* buffer) { return GnmCommandWriters::ComputeWaitSemaphore(buffer, size, semaphoreAddress, flags); });
}

int APS5_VABI sceGnmDispatchDirect_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, std::uint32_t threadsX, std::uint32_t threadsY, std::uint32_t threadsZ, std::uint32_t flags) {
    if (!cmdbuf || size != 9 || static_cast<std::int32_t>(threadsX | threadsY | threadsZ) < 0) return -1;
    return WriteSharedCommandBuffer<9>(cmdbuf, [&](std::uint32_t* buffer) { return GnmCommandWriters::DispatchDirect(buffer, size, threadsX, threadsY, threadsZ, flags); });
}

int APS5_VABI sceGnmDispatchIndirect_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, std::uint32_t dataOffset, std::uint32_t flags) {
    if (!cmdbuf || size != 7) return -1;
    return WriteSharedCommandBuffer<7>(cmdbuf, [&](std::uint32_t* buffer) { return GnmCommandWriters::DispatchIndirect(buffer, size, dataOffset, flags); });
}

int APS5_VABI sceGnmDispatchIndirectOnMec_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, std::uint64_t args, std::uint32_t modifier) {
    if (!cmdbuf || size != 8 || args == 0 || (args & 3) != 0) return -1;
    return WriteSharedCommandBuffer<8>(cmdbuf, [&](std::uint32_t* buffer) { return GnmCommandWriters::DispatchIndirectOnMec(buffer, size, args, modifier); });
}

int APS5_VABI sceGnmSetCsShaderWithModifier_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, const std::uint32_t* regs, std::uint32_t modifier) {
    if (!cmdbuf || size <= 0x18 || !regs || (modifier & 0xfffffc3fu) != 0) return -1;
    std::array<std::uint32_t, 7> localRegs{};
    if (!ReadSharedShaderRegs(regs, localRegs)) return -1;
    return WriteSharedCommandBuffer<0x19>(cmdbuf, [&](std::uint32_t* buffer) { return GnmCommandWriters::SetCsShaderWithModifier(buffer, size, localRegs.data(), modifier); });
}

int APS5_VABI sceGnmSetPsShader350_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, const std::uint32_t* regs) {
    if (!cmdbuf || size <= 0x27) return -1;
    std::array<std::uint32_t, 12> localRegs{};
    if (regs && !ReadSharedShaderRegs(regs, localRegs)) return -1;
    return WriteSharedCommandBuffer<0x28>(cmdbuf, [&](std::uint32_t* buffer) { return GnmCommandWriters::SetPsShader350(buffer, size, regs ? localRegs.data() : nullptr); });
}

int APS5_VABI sceGnmUpdateGsShader_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, const std::uint32_t* regs) {
    if (!cmdbuf || size < 0x1d || !regs) return -1;
    std::array<std::uint32_t, 7> localRegs{};
    if (!ReadSharedShaderRegs(regs, localRegs)) return -1;
    return WriteSharedCommandBuffer<0x1d>(cmdbuf, [&](std::uint32_t* buffer) { return GnmCommandWriters::UpdateGsShader(buffer, size, localRegs.data()); });
}

int APS5_VABI sceGnmUpdateHsShader_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, const std::uint32_t* regs, std::uint32_t lsHsConfig) {
    if (!cmdbuf || size <= 0x1c || !regs) return -1;
    std::array<std::uint32_t, 7> localRegs{};
    if (!ReadSharedShaderRegs(regs, localRegs)) return -1;
    return WriteSharedCommandBuffer<0x1d>(cmdbuf, [&](std::uint32_t* buffer) { return GnmCommandWriters::UpdateHsShader(buffer, size, localRegs.data(), lsHsConfig); });
}

int APS5_VABI sceGnmUpdatePsShader_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, const std::uint32_t* regs) {
    if (!cmdbuf || size <= 0x27) return -1;
    std::array<std::uint32_t, 12> localRegs{};
    if (regs && !ReadSharedShaderRegs(regs, localRegs)) return -1;
    return WriteSharedCommandBuffer<0x28>(cmdbuf, [&](std::uint32_t* buffer) { return GnmCommandWriters::UpdatePsShader(buffer, size, regs ? localRegs.data() : nullptr); });
}

int APS5_VABI sceGnmUpdatePsShader350_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, const std::uint32_t* regs) {
    if (!cmdbuf || size <= 0x27) return -1;
    std::array<std::uint32_t, 12> localRegs{};
    if (regs && !ReadSharedShaderRegs(regs, localRegs)) return -1;
    return WriteSharedCommandBuffer<0x28>(cmdbuf, [&](std::uint32_t* buffer) { return GnmCommandWriters::UpdatePsShader350(buffer, size, regs ? localRegs.data() : nullptr); });
}

int APS5_VABI sceGnmUpdateVsShader_nid_disambig1(std::uint32_t* cmdbuf, std::uint32_t size, const std::uint32_t* regs, std::uint32_t modifier) {
    if (!cmdbuf || size <= 0x1c || !regs || (modifier & 0xfcfffc3fu) != 0) return -1;
    std::array<std::uint32_t, 7> localRegs{};
    if (!ReadSharedShaderRegs(regs, localRegs)) return -1;
    return WriteSharedCommandBuffer<0x1d>(cmdbuf, [&](std::uint32_t* buffer) { return GnmCommandWriters::UpdateVsShader(buffer, size, localRegs.data(), modifier); });
}

int APS5_VABI sceGnmRegisterOwner_nid_disambig1(void*, const char*) {
    return Failure;
}

int APS5_VABI sceGnmSetResourceRegistrationUserMemory_nid_disambig1(void) {
    return Failure;
}

int APS5_VABI sceGnmGetResourceShaderGuid_nid_disambig1(void) {
    return Failure;
}

int APS5_VABI sceGnmGetResourceName_nid_disambig1(void) {
    return Failure;
}

int APS5_VABI sceGnmGetResourceType_nid_disambig1(void) {
    return Failure;
}

int APS5_VABI sceGnmRegisterGdsResource_nid_disambig1(void) {
    return Failure;
}

int APS5_VABI sceGnmGetOwnerName_nid_disambig1(void) {
    return Failure;
}

int APS5_VABI sceGnmRegisterResource_nid_disambig1(void) {
    return Failure;
}

int APS5_VABI sceGnmUnregisterAllResourcesForOwner_nid_disambig1(void) {
    return Failure;
}

int APS5_VABI sceGnmUnregisterResource_nid_disambig1(void) {
    return Failure;
}

int APS5_VABI sceGnmSetResourceUserData_nid_disambig1(void) {
    return Failure;
}

int APS5_VABI sceGnmQueryResourceRegistrationUserMemoryRequirements_nid_disambig1(void) {
    return Failure;
}

int APS5_VABI sceGnmGetResourceBaseAddressAndSizeInBytes_nid_disambig1(void) {
    return Failure;
}

int APS5_VABI sceGnmFindResourcesPublic_nid_disambig1(void) {
    return Failure;
}

int APS5_VABI sceGnmGetResourceUserData_nid_disambig1(void) {
    return Failure;
}

int APS5_VABI sceGnmUnregisterOwnerAndResources_nid_disambig1(void) {
    return Failure;
}

int APS5_VABI sceGnmRegisterOwnerForSystem_nid_disambig1(void) {
    return Failure;
}

}
