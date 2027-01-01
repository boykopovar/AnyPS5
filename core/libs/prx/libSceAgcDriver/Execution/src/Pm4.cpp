#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Execution/include/AtomicMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/FrameRecorder.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/PreciseWait.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <thread>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

namespace AgcDriver::Pm4 {

namespace {

std::atomic<bool> importableGdsRequested{false};
std::atomic<bool> gdsShared{false};
std::atomic<bool> gdsImportable{false};

}

void RequestImportableGds(bool requested) {
    importableGdsRequested.store(requested, std::memory_order_release);
}

bool ImportableGdsRequested() {
    return importableGdsRequested.load(std::memory_order_acquire);
}

bool GdsShared() {
    if (!ImportableGdsRequested()) return false;
    static_cast<void>(GdsAddress());
    return gdsShared.load(std::memory_order_acquire);
}

bool GdsImportable() {
    if (!ImportableGdsRequested()) return false;
    static_cast<void>(GdsAddress());
    return gdsImportable.load(std::memory_order_acquire);
}

void RejectGdsImport() {
    gdsImportable.store(false, std::memory_order_release);
}

std::uint64_t GdsAddress() {
    static const std::uint64_t address = [] {
        constexpr int ReadWrite = 0x3;
        constexpr int PrivateAnonymous = 0x1002;
        constexpr int Shared = 0x1;
        constexpr int OpenReadWrite = 0x2;
        const char* const anonymousSharedMemory = reinterpret_cast<const char*>(1);
        if (ImportableGdsRequested() && std::getenv("APS5_NO_SHARED_GDS") == nullptr) {
            if (const int descriptor = shm_open_nid_postfix(anonymousSharedMemory, OpenReadWrite, 0600); descriptor >= 0) {
                void* shared = ftruncate_nid_postfix(descriptor, GdsAllocationBytes) == 0 ? mmap_nid_postfix(nullptr, GdsAllocationBytes, ReadWrite, Shared, descriptor, 0) : nullptr;
                close_nid_postfix(descriptor);
                if (shared != nullptr && shared != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1))) {
                    std::memset(shared, 0, GdsAllocationBytes);
                    gdsShared.store(true, std::memory_order_release);
                    gdsImportable.store(true, std::memory_order_release);
                    return reinterpret_cast<std::uint64_t>(shared);
                }
            }
        }
        void* mapped = mmap_nid_postfix(nullptr, GdsAllocationBytes, ReadWrite, PrivateAnonymous, -1, 0);
        if (mapped == nullptr || mapped == reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1))) throw std::runtime_error("cannot allocate the global data share");
        return reinterpret_cast<std::uint64_t>(mapped);
    }();
    return address;
}

namespace {

std::string ToHex(std::uint32_t value) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%x", value);
    return buffer;
}

void require(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}

constexpr std::uint32_t GeIndxOffset = 0x24a;
constexpr std::uint32_t VgtIndxOffset = 0x102;
constexpr std::uint32_t GcnConfigContextOffset = 0x8000;
constexpr std::uint32_t GcnPrepareFlipMarker = 0x68750777u;
constexpr std::uint32_t GcnPrepareFlipLabelMarker = 0x68750778u;
constexpr std::size_t GcnFlipReservationWords = 64;
constexpr std::uint32_t GcnReleaseEventControl = 0xf3fu;
constexpr std::uint32_t GcnVolatileTextureCacheAction = 0x10000u;

std::uint64_t address(std::uint32_t low, std::uint32_t high) {
    return low | (static_cast<std::uint64_t>(high) << 32u);
}

using GcnSystemCounterTicks = std::chrono::duration<std::uint64_t, std::ratio<1, 800000000>>;

const auto GcnSystemCounterStart = std::chrono::steady_clock::now();

std::uint64_t ReleaseMemValue(std::span<const std::uint32_t> packet) {
    const auto dataSelect = packet[2] >> 29u;
    if (dataSelect == 3) return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() / 10);
    if (dataSelect == 4) return std::chrono::duration_cast<GcnSystemCounterTicks>(std::chrono::steady_clock::now() - GcnSystemCounterStart).count();
    return address(packet[5], packet[6]);
}

std::optional<std::uint32_t> registerOffset(std::uint32_t value) {
    if (value == 0xffffffffu) return std::nullopt;
    const auto offset = value & ~0x70000000u;
    if (offset > 0xffffu) {
        char what[80];
        std::snprintf(what, sizeof(what), "extended register semantics are not implemented (offset dword 0x%08x)", value);
        throw std::runtime_error(what);
    }
    return offset;
}

// Debug aid: APS5_TRACE_CONTEXT_STATE logs context-state operations and the context registers
// written while a context is pushed. Read once: getenv scans the environment under a lock.
bool TraceContextState() {
    static const bool value = std::getenv("APS5_TRACE_CONTEXT_STATE") != nullptr;
    return value;
}

// Kill switch: APS5_NO_INDIRECT_DRAW=1 rejects the indirect draw packets at submission validation as
// before they were implemented (the driver then dumps the submission as it did).
bool IndirectDrawsDisabled() {
    static const bool value = std::getenv("APS5_NO_INDIRECT_DRAW") != nullptr;
    return value;
}

constexpr std::uint32_t MultiStartIndexEnable = 1u << 28u;

// An SH register an indirect draw packet may name for the CP's patch: the sentinel 0x280 (write
// nowhere) or a user-data register of the vertex-side stage banks (0x8c.. for the vertex / geometry
// programs, 0x10c.. for the local / hull programs).
bool drawLocation(std::uint32_t value) {
    const bool gcnVertexStage = ShaderRecompiler::GcnGuestShaders() && (value - 0x4cu < 16u || value - 0xccu < 16u || value - 0x14cu < 16u);
    return gcnVertexStage || value == 0 || value == 0x280u || value - 0x8cu < 32u || value - 0x10cu < 32u;
}

Registers& registersFor(QueueState& queue, std::uint32_t opcode) {
    if (opcode == 0x69 || opcode == 0x9f) return queue.context;
    if (opcode == 0x76 || opcode == 0x63) return queue.shader;
    return queue.userConfig;
}

void writeRegister(QueueState& queue, std::uint32_t opcode, std::uint32_t offset, std::uint32_t value) {
    if ((opcode == 0x69 || opcode == 0x9f) && (offset == 0x8e || offset == 0x8f || offset == 0x318 || offset == 0x31b || offset == 0x31c || offset == 0x31d || offset == 0x390 || offset == 0x3b0 || offset == 0x3b8))
        APS5_LOG_OUT_DEBUG("CONTEXT WRITE opcode=0x%x offset=0x%x value=0x%x", opcode, offset, value);
    registersFor(queue, opcode).insert_or_assign(offset, value);
    if (TraceContextState() && (opcode == 0x69 || opcode == 0x9f) && ((offset >= 0x318 && offset < 0x318 + 8 * 0xf && (offset - 0x318) % 0xf == 0) || offset == 0x8e)) std::fprintf(stderr, "[context]   write %x = %08x (0x%x)\n", offset, value, opcode);
    if ((opcode == 0x64 || opcode == 0x79 || opcode == 0x7a) && offset == 0x243) queue.indexType = value & 3u;
}

bool memorySelector(std::uint32_t selector) {
    return selector == 0 || selector == 3;
}

std::uint32_t dmaSource(std::span<const std::uint32_t> packet) {
    const auto selector = ((packet[1] >> 29u) & 3u) | ((packet[6] >> 24u) & 4u) | ((packet[6] >> 25u) & 8u);
    return selector == (DmaSelectGds | 12u) ? DmaSelectGds : selector;
}

std::uint32_t dmaDestination(std::span<const std::uint32_t> packet) {
    const auto selector = ((packet[1] >> 20u) & 3u) | ((packet[6] >> 25u) & 4u) | ((packet[6] >> 26u) & 8u);
    return selector == (DmaSelectGds | 12u) ? DmaSelectGds : selector;
}

// The bytes a COPY_DATA or DMA_DATA stores: a DMA_DATA immediate is a repeating 32-bit pattern (a
// COPY_DATA immediate is stored as its dwords by copyDataSource), a memory source is read through the
// checked path (it waits for recorded GPU work that writes it).
std::vector<std::byte> copySource(std::uint64_t source, std::size_t bytes, bool immediate) {
    std::vector<std::byte> data(bytes);
    if (immediate) {
        const auto value = static_cast<std::uint32_t>(source);
        for (std::size_t i = 0; i < bytes; ++i) data[i] = static_cast<std::byte>(value >> ((i % 4) * 8));
    } else {
        GuestMemory::Read(source, data);
    }
    return data;
}

bool gdsRange(std::uint64_t offset, std::size_t bytes) {
    return offset <= GdsBytes && bytes <= GdsBytes - offset;
}

std::vector<std::byte> dmaSourceBytes(std::span<const std::uint32_t> packet) {
    const std::size_t bytes = DmaBytes(packet);
    if (dmaSource(packet) != DmaSelectGds) return copySource(address(packet[2], packet[3]), bytes, dmaSource(packet) == DmaSourceData);
    return copySource(GdsAddress() + packet[2], bytes, false);
}

void copyMemory(std::uint64_t source, std::uint64_t destination, std::size_t bytes, bool immediate) {
    if (bytes == 0) return;
    GuestMemory::CheckRange(reinterpret_cast<void*>(destination), bytes, 1, true);
    FrameRecorder::StoreGpuBytes(destination, copySource(source, bytes, immediate));
}

constexpr std::uint32_t CopyDataRegisterSource = 0;
constexpr std::uint32_t CopyDataCachePolicy = (3u << 13u) | (3u << 25u);
constexpr std::uint32_t ShaderRegisterBase = 0x2c00;
constexpr std::uint32_t ContextRegisterBase = 0xa000;
constexpr std::uint32_t UserConfigRegisterBase = 0xc000;

std::uint32_t copyDataCount(std::span<const std::uint32_t> packet) {
    return (packet[1] & 0x10000u) != 0 ? 2u : 1u;
}

std::uint64_t gpuClockCount() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() / 10);
}

std::uint32_t registerBankBase(std::uint32_t offset) {
    if (offset - ShaderRegisterBase < 0x400u) return ShaderRegisterBase;
    if (offset - ContextRegisterBase < 0x400u) return ContextRegisterBase;
    if (offset - UserConfigRegisterBase < 0x4000u) return UserConfigRegisterBase;
    return 0;
}

std::vector<std::byte> copyDataSource(std::span<const std::uint32_t> packet, const QueueState& queue, std::size_t bytes) {
    const auto source = CopyDataSource(packet);
    if (source == CopyDataRegisterSource) {
        std::vector<std::byte> data(bytes);
        for (std::size_t word = 0; word < bytes / 4; ++word) {
            const auto offset = packet[2] + static_cast<std::uint32_t>(word);
            const auto base = registerBankBase(offset);
            const auto& bank = base == ShaderRegisterBase ? queue.shader : base == ContextRegisterBase ? queue.context : queue.userConfig;
            if (base == 0 || !bank.contains(offset - base)) throw std::runtime_error("COPY_DATA source register 0x" + ToHex(offset) + " has no known value");
            const auto value = bank.at(offset - base);
            for (std::size_t i = 0; i < 4; ++i) data[word * 4 + i] = static_cast<std::byte>(value >> (i * 8));
        }
        return data;
    }
    if (source == CopyDataSelectGds) return copySource(GdsAddress() + packet[2], bytes, false);
    const bool immediate = CopyDataImmediate(source);
    if (!immediate && source != CopyDataGpuClockSource) return copySource(address(packet[2], packet[3]), bytes, false);
    const auto value = immediate ? address(packet[2], packet[3]) : gpuClockCount();
    std::vector<std::byte> data(bytes);
    for (std::size_t i = 0; i < bytes; ++i) data[i] = static_cast<std::byte>(value >> (i * 8));
    return data;
}

}

std::string_view KnownName(std::uint32_t header) {
    if (FillerPacket(header)) return "PM4_FILLER";
    const auto opcode = (header >> 8u) & 0xffu;
    if (opcode == 0x10 && (header & 0xfcu) != 0) {
        switch ((header >> 2u) & 0x3fu) {
            case 0x05: return "DRAW_RESET";
            case 0x06: return "WAIT_FLIP_DONE";
            case 0x09: return "DISPATCH_RESET";
            case 0x0b: return "PUSH_MARKER";
            case 0x0c: return "POP_MARKER";
            case 0x14: return "ACQUIRE_MEM_CUSTOM";
            case 0x15: return "WRITE_DATA_CUSTOM";
            case 0x17: return "FLIP";
            case 0x18: return "RELEASE_MEM_CUSTOM";
            case 0x19: return "DMA_DATA_CUSTOM";
            case 0x1a: return "CONTEXT_STATE";
            default: return "UNKNOWN_CUSTOM";
        }
    }
    for (const auto& entry : Opcodes) if (entry.value == opcode) return entry.name;
    return {};
}

std::string Name(std::uint32_t header) {
    if (const auto known = KnownName(header); !known.empty()) return std::string(known);
    char text[24]{};
    std::snprintf(text, sizeof(text), "UNKNOWN_0x%02x", (header >> 8u) & 0xffu);
    return text;
}

std::string_view UnsupportedReason(std::uint32_t header) {
    const auto opcode = (header >> 8u) & 0xffu;
    if (opcode == 0x10) {
        switch ((header >> 2u) & 0x3fu) {
            case 0: case 0x06: case 0x09: case 0x0b: case 0x0c: case 0x17: case 0x1a: return {};
            case 0x14: case 0x18: return "guest cache actions and GPU release events are not implemented";
            default: return "custom packet has no implemented contract in the reference dispatch table";
        }
    }
    switch (opcode) {
        case 0x11: case 0x12: case 0x13: case 0x15: case 0x16: case 0x20: case 0x22: case 0x26: case 0x27:
        case 0x2a: case 0x2d: case 0x2f: case 0x35: case 0x37: case 0x40: case 0x42: case 0x45: case 0x46: case 0x50:
        case 0x58: case 0x5d: case 0x63: case 0x64: case 0x68: case 0x69: case 0x76: case 0x79: case 0x7a:
        case 0x51: case 0x81: case 0x83: case 0x91: case 0x9f: case 0x28: case 0x8e: return {};
        case 0x24: case 0x25: case 0x2c: case 0x38:
            if (IndirectDrawsDisabled()) return "graphics draw, shader stages and guest render-target materialization are not implemented";
            return {};
        case 0x3a:
            return "DRAW_INDEX_MULTI_INST is not implemented: which fields hold the instance count, object ID address, index base and index count, and how object IDs reach the shaders, are not known";
        case 0x8d:
            return "graphics draw, shader stages and guest render-target materialization are not implemented";
        case 0x33: case 0x3f: return "nested command buffers, branching and nested flip reservation are not implemented";
        case 0x3c: case 0x93: return {};
        case 0x39: case 0x1e: return {};
        case 0x59: return {};
        case 0x84: case 0x85: case 0x86: case 0x88:
            return "separate CE/DE execution and counter synchronization are not implemented";
        case 0x49: return {};
        case 0x43: case 0x47: case 0x48:
            return "guest cache actions, GPU events and interrupt delivery are not implemented";
        case 0x41: case 0x78:
            return "opcode is named but has no handler in the reference dispatch table";
        default: return "opcode is not known in the reference";
    }
}

constexpr std::uint32_t ConditionCachePolicy = 3u << 25u;
constexpr std::uint32_t ContextStateShadowControl = 0x80018001u;
constexpr std::uint32_t ConditionalWordsMask = 0x3fffu;
constexpr std::uint32_t DmaSourceCachePolicy = 3u << 13u;
constexpr std::uint32_t DmaDestinationCachePolicy = 3u << 25u;
constexpr std::uint32_t WriteDataCachePolicy = 3u << 25u;
constexpr std::uint32_t PredicatedHeaderFlag = 1u;
constexpr std::uint32_t RegisterWriteHeaderFlags = 6u;

namespace {

const std::array<std::uint64_t, 4> OpcodesWithoutReason = [] {
    std::array<std::uint64_t, 4> bits{};
    for (std::uint32_t opcode = 0; opcode < 0x100u; ++opcode) {
        if (opcode == 0x10u || opcode == 0x24u || opcode == 0x25u || opcode == 0x2cu || opcode == 0x38u) continue;
        if (UnsupportedReason(opcode << 8u).empty()) bits[opcode >> 6u] |= 1ull << (opcode & 63u);
    }
    return bits;
}();

bool WithoutReason(std::uint32_t opcode) {
    return ((OpcodesWithoutReason[opcode >> 6u] >> (opcode & 63u)) & 1u) != 0;
}

bool RegisterWriteOpcode(std::uint32_t opcode) {
    return opcode - 0x69u < 0x12u && ((0x32001u >> (opcode - 0x69u)) & 1u) != 0;
}

void ValidateRegisterWrite(std::span<const std::uint32_t> packet, std::uint32_t opcode, std::uint32_t queue) {
    if (IsTagMarker(packet)) return;
    if (opcode != 0x76) require(queue == 0, "graphics packet in compute queue");
    if (opcode == 0x7a) require((packet[1] & 0xf0000000u) == 0 || (packet.size() == 3 && (packet[1] == 0x20000243u || packet[1] == 0x10000242u)), "indexed register bank selection is not implemented");
    const auto offset = registerOffset(packet[1]);
    if (offset.has_value()) require(packet.size() - 2 <= 0x10000u - *offset, "register range overflow");
}

[[gnu::noinline]] void ValidateGeneral(std::span<const std::uint32_t> packet, std::uint32_t queue, std::uint32_t header, std::uint32_t opcode);

}

void Validate(std::span<const std::uint32_t> packet, std::uint32_t queue) {
    require(!packet.empty(), "truncated PM4 header");
    const auto header = packet[0];
    if (FillerPacket(header)) {
        require(packet.size() == 1, "invalid PM4 filler size");
        return;
    }
    require(packet.size() >= 2, "truncated PM4 header or payload");
    require((header & 0xc0000000u) == 0xc0000000u, "unsupported PM4 packet type");
    require(packet.size() == ((header >> 16u) & 0x3fffu) + 2u, "invalid PM4 packet size");
    const auto opcode = (header >> 8u) & 0xffu;
    if (RegisterWriteOpcode(opcode) && (header & 0xffu & ~(RegisterWriteHeaderFlags | PredicatedHeaderFlag)) == 0) {
        ValidateRegisterWrite(packet, opcode, queue);
        return;
    }
    if (opcode == 0x10 && (header & 0xffu & ~PredicatedHeaderFlag) == 0 && (packet[1] & 0xffff0000u) != 0x68750000u) return;
    ValidateGeneral(packet, queue, header, opcode);
}

namespace {

void ValidateGeneral(std::span<const std::uint32_t> packet, std::uint32_t queue, std::uint32_t header, std::uint32_t opcode) {
    const auto size = [&](std::size_t count) { require(packet.size() == count, "invalid packet size"); };
    const auto graphics = [&] { require(queue == 0, "graphics packet in compute queue"); };
    const auto reason = WithoutReason(opcode) ? std::string_view{} : UnsupportedReason(header);
    if (!reason.empty() && !(opcode == 0x3f && Predicated(header))) throw std::runtime_error(std::string(reason));
    if (opcode == 0x10) {
        require((header & 3u) == 0, "unsupported NOP header flags");
        switch ((header >> 2u) & 0x3fu) {
            case 0:
                if ((packet[1] & 0xffff0000u) == 0x68750000u) {
                    require(ShaderRecompiler::GcnGuestShaders(), "typed user-data and legacy flip markers are not implemented");
                    require(packet.size() != GcnFlipReservationWords, "a GCN flip reservation in a command buffer is not implemented");
                    require(packet[1] != GcnPrepareFlipMarker && packet[1] != GcnPrepareFlipLabelMarker, "legacy flip markers are not implemented");
                }
                break;
            case 0x09: size(2); break;
            case 0x06: size(4); require(packet[3] == 0, "unsupported rendering wait mode"); break;
            case 0x0b: {
                const auto data = std::as_bytes(packet.subspan(1));
                require(std::find(data.begin(), data.end(), std::byte{}) != data.end(), "unterminated marker text");
                break;
            }
            case 0x0c: break;
            case 0x17: size(6); break;
            case 0x1a:
                graphics();
                require(packet.size() == 3 || packet.size() == 5, "invalid context-state packet size");
                require(packet[1] <= 3, "unknown context-state operation");
                require(std::all_of(packet.begin() + 2, packet.end(), [](auto value) { return value == 0; }), "context-state trailing fields are not implemented");
                break;
        }
        return;
    }
    // Header bit 1 selects the compute shader type and bit 2 (register writes) resets the filter CAM;
    // neither changes what the packet writes.
    const auto flags = header & 0xffu;
    const bool registerWrite = opcode == 0x68 || opcode == 0x69 || opcode == 0x76 || opcode == 0x79 || opcode == 0x7a || (opcode == 0x37 && ((packet[1] >> 8u) & 0xfu) == 0);
    auto allowedFlags = opcode == 0x11 || opcode == 0x15 || opcode == 0x16 ? 2u : registerWrite ? RegisterWriteHeaderFlags : opcode == 0x3c || opcode == 0x93 ? 2u : 0u;
    if (opcode != 0x20 && opcode != 0x22) allowedFlags |= PredicatedHeaderFlag;
    if (queue != 0 && ShaderRecompiler::GcnGuestShaders()) allowedFlags |= 2u;
    if ((flags & ~allowedFlags) != 0) throw std::runtime_error("PM4 header flags 0x" + ToHex(flags) + " are not implemented");
    switch (opcode) {
        case 0x1e:
            static_cast<void>(DecodeAtomicMem(packet));
            break;
        case 0x11:
            size(4);
            require(packet[1] == 1 && (packet[2] & 3u) == 0 && packet[3] <= 0xffffu, "unsupported indirect base index, alignment or address bits");
            if ((header & 2u) == 0) graphics();
            break;
        case 0x51:
            graphics();
            size(4);
            require((packet[1] & 0xffff0000u) == 0, "CONTEXT_REG_RMW reserved offset bits are not implemented");
            break;
        case 0x12: graphics(); size(2); require(packet[1] <= 3, "CLEAR_STATE commands above 3 are not implemented"); break;
        case 0x20: {
            graphics();
            size(4);
            const auto operation = (packet[1] >> 16u) & 7u;
            require(operation != 2, "GPU primitive-count predication is not implemented");
            require(operation == 0 || operation == 1 || operation == 3 || operation == 4, "invalid predication operation");
            require((packet[1] & ~0x71100u) == 0, "unsupported SET_PREDICATION bits");
            if (operation != 0) require(address(packet[2], packet[3]) != 0 && (packet[2] & 0xfu) == 0, "unaligned predication address");
            break;
        }
        case 0x3f: size(4); break;
        case 0x13: case 0x2f: graphics(); size(2); break;
        case 0x26:
            graphics();
            size(3);
            require((packet[1] & 1u) == 0 && packet[2] <= 0xffffu, "unsupported index base alignment or address bits");
            break;
        case 0x27:
            graphics();
            size(6);
            require(packet[3] <= 0xffffu, "unsupported index address bits");
            require((packet[5] & ~0x20u) == 0, "unsupported indexed draw flags");
            break;
        case 0x2a: graphics(); size(2); require((packet[1] & 0xcu) == 0, "unsupported index-type swap mode"); break;
        case 0x91:
            graphics();
            size(4);
            require((packet[1] & 1u) == 0, "INDEX_ATTRIBUTES_INDIRECT indirect mode (addr_offset) is not implemented");
            require((packet[1] & 0xeu) == 0, "INDEX_ATTRIBUTES_INDIRECT attribute base is not 16-byte aligned");
            require((packet[3] >> 16u) == 0, "INDEX_ATTRIBUTES_INDIRECT reserved attribute index bits are set");
            break;
        case 0x2d:
            graphics();
            size(3);
            require((packet[2] & ~0x20u) == 2u, "unsupported auto draw flags");
            break;
        case 0x35:
            graphics();
            size(5);
            require((packet[4] & ~0x20u) == 0, "unsupported indexed draw flags");
            break;
        case 0x24:
            graphics();
            size(5);
            require((packet[1] & 3u) == 0, "misaligned indirect draw offset");
            require((packet[2] >> 16u) == 0 && (packet[3] >> 16u) == 0, "start-index location semantics are not implemented");
            require(drawLocation(packet[2]) && drawLocation(packet[3]), "invalid indirect draw register location");
            require((packet[4] & ~0x20u) == 2u, "unsupported indirect draw initiator");
            break;
        case 0x25:
            graphics();
            size(5);
            require((packet[1] & 3u) == 0, "misaligned indirect draw offset");
            require((packet[3] & ~0x1000ffffu) == 0, "unsupported start-index control bits");
            require(drawLocation(packet[2] & 0xffffu) && drawLocation(packet[3] & 0xffffu) && drawLocation(packet[2] >> 16u), "invalid indirect draw register location");
            require((packet[4] & ~0x20u) == 0u, "unsupported indirect draw initiator");
            break;
        case 0x2c: case 0x38: {
            graphics();
            size(10);
            require((packet[1] & 3u) == 0, "misaligned indirect draw offset");
            const bool startIndex = opcode == 0x38 && !ShaderRecompiler::GcnGuestShaders();
            require((startIndex || (packet[2] >> 16u) == 0) && (packet[3] >> 16u) == 0, "start-index location semantics are not implemented");
            require(drawLocation(packet[2] & 0xffffu) && drawLocation(packet[2] >> 16u) && drawLocation(packet[3]) && drawLocation(packet[4] & 0xffffu), "invalid indirect draw register location");
            require((packet[4] & ~(0xffffu | (startIndex ? MultiStartIndexEnable : 0u) | (1u << 30u) | (1u << 31u))) == 0, "indirect multi-draw control bits are not implemented");
            if ((packet[4] & (1u << 30u)) != 0) require((packet[6] & 3u) == 0 && address(packet[6], packet[7]) != 0 && packet[7] <= 0xffffu, "invalid indirect draw count address");
            require(packet[5] <= 1 || ((packet[8] & 3u) == 0 && packet[8] >= (opcode == 0x2c ? 16u : 20u)), "invalid indirect draw stride");
            require((packet[9] & ~0x20u) == (opcode == 0x2c ? 2u : 0u), "unsupported indirect draw initiator");
            break;
        }
        case 0x15: size(5); if ((packet[4] & ~0xa06eu) != 0x1u || (packet[4] & 0x22u) == 0x22u) throw std::runtime_error("dispatch modifiers 0x" + ToHex(packet[4]) + " are not implemented"); break;
        case 0x16:
            require(packet.size() == 3 || packet.size() == 4, "invalid indirect dispatch size");
            require((packet.back() & ~0xa06cu) == 0x1u, "indirect dispatch modifiers are not implemented");
            break;
        case 0x22:
            size(5);
            require((packet[1] & 3u) == 0, "COND_EXEC reserved address bits are not implemented");
            require(packet[2] <= 0xffffu, "COND_EXEC address bits above 48 are not implemented");
            require((packet[3] & ~(queue == 0 ? 0u : ConditionCachePolicy)) == 0, "COND_EXEC reserved control fields are not implemented");
            require((packet[4] & ~ConditionalWordsMask) == 0, "COND_EXEC reserved count bits are not implemented");
            break;
        case 0x42: size(2); require(packet[1] == 0, "unsupported PFP_SYNC_ME payload"); break;
        case 0x8e: size(5); require((packet[2] & 0x3fu) == 0 && (packet[4] & ~0x300ffffcu) == 0, "unsupported LOD statistics address alignment or control bits"); break;
        case 0x28:
            graphics();
            size(3);
            require((packet[1] & 0x7fffffffu) == 0 && ((packet[2] & 0x7fffffffu) == 0 || packet[2] == ContextStateShadowControl), "CONTEXT_CONTROL register loading and shadowing are not implemented");
            break;
        case 0x46: {
            const auto eventType = packet[1] & 0x3fu;
            const auto eventIndex = (packet[1] >> 8u) & 0xfu;
            const auto streamOutStatistics = (eventType >= 0x01u && eventType <= 0x03u) || eventType == 0x20u;
            require(!streamOutStatistics || (eventIndex != 3 && (eventIndex < 8 || eventIndex > 11)), "stream-out statistics sampling to memory is not implemented");
            require((packet[1] & ~0x73fu) == 0, "unsupported EVENT_WRITE flags or reserved bits");
            switch (eventType) {
                case 0x07: case 0x0f: case 0x10:
                    size(2);
                    require(eventIndex == 4, "invalid partial-flush event index");
                    if (eventType != 0x07) graphics();
                    break;
                case 0x06: case 0x16: case 0x31: case 0x2a: case 0x2c: case 0x2e:
                    graphics();
                    size(2);
                    require(eventIndex == 0 || eventIndex == 7, "invalid cache-flush event index");
                    break;
                case 0x19: case 0x1a: case 0x26: case 0x35:
                    size(2);
                    require(eventIndex == 0, "invalid pipeline statistics, SQ or thread trace marker event index");
                    break;
                case 0x0e: case 0x24:
                    graphics();
                    size(2);
                    require(eventIndex == 0, "invalid BREAK_BATCH or VGT_FLUSH event index");
                    break;
                case 0x01: case 0x02: case 0x03: case 0x20:
                    graphics();
                    size(2);
                    require(eventIndex == 0, "invalid stream-out statistics event index");
                    break;
                case 0x38:
                    graphics();
                    size(4);
                    require(eventIndex == 1, "invalid pixel pipe statistics control event index");
                    require((packet[2] & ~0x07fffff8u) == 0 && packet[3] == 0, "unsupported PIXEL_PIPE_STAT_CONTROL reserved bits");
                    require(((packet[2] >> 3u) & 0x3fu) == 0, "PIXEL_PIPE_STAT_CONTROL counters other than occlusion count 0 are not implemented");
                    require(((packet[2] >> 9u) & 3u) == 2, "PIXEL_PIPE_STAT_CONTROL dump strides other than 128 bits are not implemented");
                    break;
                case 0x39:
                    graphics();
                    size(4);
                    require(eventIndex == 1, "invalid occlusion counter dump event index");
                    require(address(packet[2], packet[3]) != 0 && (packet[2] & 7u) == 0, "null or misaligned occlusion counter dump address");
                    break;
                default: throw std::runtime_error("EVENT_WRITE event type " + std::to_string(eventType) + " is not implemented");
            }
            break;
        }
        case 0x5d:
            size(5);
            require((header & 0xffu) == 0, "unsupported PRIME_UTCL2 header flags");
            require((packet[1] & ~0x4000000fu) == 0, "unsupported PRIME_UTCL2 control flags");
            require(queue == 0 || (packet[1] & 0x40000000u) == 0, "graphics PRIME_UTCL2 engine in compute queue");
            require((packet[2] & 0x3fffu) == 0, "unaligned PRIME_UTCL2 address");
            require(packet[4] <= 0x3fffu, "unsupported PRIME_UTCL2 page count");
            break;
        case 0x58: {
            require(packet.size() == 7 || packet.size() == 8, "invalid ACQUIRE_MEM packet size");
            const auto controlMask = packet.size() == 8 ? 0x86287fc3u : 0xfeecfffbu | (ShaderRecompiler::GcnGuestShaders() ? GcnVolatileTextureCacheAction : 0u);
            require((packet[1] & ~controlMask) == 0, "unsupported ACQUIRE_MEM control flags");
            require(queue == 0 || (packet[1] & 0x06287fc3u) == 0, "graphics cache operation in compute queue");
            require(packet[3] <= 0xffu && packet[5] <= 0xffu, "invalid ACQUIRE_MEM range high bits");
            require(packet[6] <= 0xffffu, "invalid ACQUIRE_MEM poll interval");
            const auto base = ((static_cast<std::uint64_t>(packet[5]) << 32u) | packet[4]) << 8u;
            const auto bytes = ((static_cast<std::uint64_t>(packet[3]) << 32u) | packet[2]) << 8u;
            require(bytes <= (1ull << 48u) - base, "ACQUIRE_MEM range exceeds 48-bit address space");
            if (packet.size() == 8) {
                require((packet[7] & ~0x3ffffu) == 0, "unsupported ACQUIRE_MEM GCR flags");
                require((packet[7] & 0x2000u) == 0, "ACQUIRE_MEM cache discard is not implemented");
            }
            break;
        }
        case 0x63: case 0x64: case 0x9f:
            if (opcode != 0x63) graphics();
            size(5);
            require((packet[1] & 3u) == 0 && packet[4] <= 0x3fffu && (packet[3] == 0x80000000u || ((packet[3] & ~0xffffu) == 0 && packet[4] <= 0x10000u - packet[3])), "unsupported indirect-register address or control fields");
            break;
        case 0x68:
            ValidateRegisterWrite(packet, opcode, queue);
            require(ShaderRecompiler::GcnGuestShaders() && packet[1] - GcnConfigContextOffset < 0x400u && packet.size() - 2 <= GcnConfigContextOffset + 0x400u - packet[1], "SET_CONFIG_REG outside the PS4 context registers is not implemented");
            break;
        case 0x69: case 0x76: case 0x79: case 0x7a:
            ValidateRegisterWrite(packet, opcode, queue);
            break;
        case 0x59:
            size(2);
            require((packet[1] & ~(RewindValid | RewindOffloadEnable)) == 0, "unsupported REWIND payload bits");
            break;
        case 0x3c: case 0x93: {
            size(opcode == 0x3c ? 7 : 9);
            require((packet[1] & 0x10u) != 0, "register-space WAIT_REG_MEM is not implemented");
            require((packet[1] & 7u) <= 6u, "invalid WAIT_REG_MEM compare function");
            break;
        }
        case 0x39:
            size(4);
            require((packet[3] >> 29u) == 6u || (packet[3] >> 29u) == 7u, "invalid MEM_SEMAPHORE operation");
            require(address(packet[1], packet[2]) != 0 && (packet[1] & 7u) == 0, "null or misaligned MEM_SEMAPHORE address");
            require((packet[3] & 0x10000u) == 0, "MEM_SEMAPHORE mailbox waits are not implemented");
            break;
        case 0x45: {
            size(9);
            require((packet[1] & ~0x317u) == 0, "COND_WRITE reserved fields are not implemented");
            const bool memoryPoll = (packet[1] & 0x10u) != 0;
            require(memoryPoll || (packet[3] == 0 && registerBankBase(packet[2]) != 0), "register-space COND_WRITE poll outside modeled banks is not implemented");
            require((packet[1] & 7u) <= 6u, "invalid COND_WRITE compare function");
            const auto destination = (packet[1] >> 8u) & 3u;
            require(destination <= 1u, "scratch or reserved COND_WRITE destination is not implemented");
            require(destination != 0 || (packet[7] == 0 && registerBankBase(packet[6]) != 0), "COND_WRITE destination outside modeled banks is not implemented");
            if (destination == 0 && registerBankBase(packet[6]) != ShaderRegisterBase) graphics();
            require((!memoryPoll || (packet[2] & 3u) == 0) && (destination != 1 || (packet[6] & 3u) == 0), "misaligned COND_WRITE address");
            break;
        }
        case 0x49: {
            require(packet.size() == 8 || (packet.size() == 7 && ShaderRecompiler::GcnGuestShaders()), "invalid packet size");
            if (packet.size() == 7) {
                require((packet[1] & ~GcnReleaseEventControl) == 0, "GCN RELEASE_MEM event control bits beyond the event type and index are not implemented");
                const auto interruptSelect = (packet[2] >> 24u) & 7u;
                require(interruptSelect == 0 || interruptSelect == 3, "an interrupting GCN RELEASE_MEM has no interrupt context dword");
            }
            const auto dataSelect = packet[2] >> 29u;
            require(dataSelect != 4 || ShaderRecompiler::GcnGuestShaders(), "RELEASE_MEM of the 64-bit system counter (DATA_SEL 4) is not implemented");
            require(dataSelect <= 5, "reserved RELEASE_MEM DATA_SEL");
            require(dataSelect != 5, "GDS RELEASE_MEM data is not implemented");
            require(dataSelect == 0 || address(packet[3], packet[4]) == 0 || (packet[3] & (dataSelect == 1 ? 3u : 7u)) == 0, "misaligned RELEASE_MEM destination");
            break;
        }
        case 0x81:
            graphics();
            require(packet[1] <= 0xbffcu && (packet[1] & 3u) == 0 && packet.size() - 2 <= 0x3000u - packet[1] / 4u, "constant RAM write range overflow or misalignment");
            break;
        case 0x83:
            graphics(); size(5);
            require(packet[1] <= 0xbffcu && (packet[1] & 3u) == 0 && packet[2] <= 0x3000u - packet[1] / 4u, "constant RAM dump range overflow or misalignment");
            break;
        case 0x37: {
            require(packet.size() >= 5, "WRITE_DATA has no data");
            require((packet[1] & ~(0x40110f00u | WriteDataCachePolicy)) == 0, "WRITE_DATA engine or reserved fields are not implemented");
            const auto destination = (packet[1] >> 8u) & 0xfu;
            if (destination == 0) {
                const auto count = (packet[1] & 0x10000u) != 0 ? 1u : packet.size() - 4;
                require(packet[3] == 0 && packet[2] < 0x10000u && count <= 0x10000u - packet[2], "WRITE_DATA register destination outside the register space");
                require(packet[2] >= 0xc340u && packet[2] <= 0xc347u && count <= 0xc348u - packet[2], "WRITE_DATA register destination outside the thread-trace user-data registers is not implemented");
                break;
            }
            require(destination <= 5, "invalid WRITE_DATA destination");
            require(destination != 4, "reserved WRITE_DATA destination");
            require((packet[2] & 3u) == 0, "misaligned WRITE_DATA destination");
            break;
        }
        case 0x40: {
            size(6);
            require((packet[1] & ~(0x40110f0fu | CopyDataCachePolicy)) == 0, "COPY_DATA engine or reserved fields are not implemented");
            const auto source = CopyDataSource(packet);
            const auto destination = CopyDataDestination(packet);
            if (CopyDataToRegister(packet)) {
                require(source == 2 || source == 4, "COPY_DATA to a register from a register, GDS, immediate or clock source is not implemented");
                require((packet[2] & 3u) == 0, "misaligned COPY_DATA source");
                require(packet[5] == 0 && packet[4] < 0x10000u && copyDataCount(packet) <= 0x10000u - packet[4], "COPY_DATA register destination outside the register space");
                require(packet[4] >= ContextRegisterBase && packet[4] - ContextRegisterBase <= 0x400u - copyDataCount(packet), "COPY_DATA to a register outside the context registers is not implemented");
                break;
            }
            require(destination <= 10, "invalid COPY_DATA destination");
            require(destination == 2 || destination == 4 || destination == 10 || destination == CopyDataSelectGds, "COPY_DATA performance-counter destination is not implemented");
            require(source == 2 || source == 4 || source == 5 || source == 10 || source == 11 || source == CopyDataGpuClockSource || source == CopyDataRegisterSource || source == CopyDataSelectGds, "COPY_DATA reference-clock source is not implemented");
            require(source != CopyDataRegisterSource || (packet[3] == 0 && registerBankBase(packet[2]) != 0 && registerBankBase(packet[2]) == registerBankBase(packet[2] + copyDataCount(packet) - 1)), "COPY_DATA from a register outside the shader, context and user config registers is not implemented");
            require(source != CopyDataSelectGds || (packet[3] == 0 && gdsRange(packet[2], CopyDataBytes(packet))), "COPY_DATA GDS source range exceeds the GDS");
            require(destination != CopyDataSelectGds || (packet[5] == 0 && gdsRange(packet[4], CopyDataBytes(packet))), "COPY_DATA GDS destination range exceeds the GDS");
            break;
        }
        case 0x50:
            size(7);
            require((packet[1] & ~(0xe0300001u | DmaSourceCachePolicy | DmaDestinationCachePolicy)) == 0, "DMA_DATA reserved fields are not implemented");
            require(memorySelector(dmaDestination(packet)) || dmaDestination(packet) == DmaSelectGds || dmaDestination(packet) == DmaDestinationNowhere, "DMA_DATA register destination is not implemented");
            require(dmaDestination(packet) != DmaDestinationNowhere || memorySelector(dmaSource(packet)), "DMA_DATA prefetch of a register, GDS or immediate source is not implemented");
            require(memorySelector(dmaSource(packet)) || dmaSource(packet) == DmaSourceData || dmaSource(packet) == DmaSelectGds, "DMA_DATA register source is not implemented");
            require(dmaSource(packet) != DmaSelectGds || (packet[3] == 0 && gdsRange(packet[2], DmaBytes(packet))), "DMA_DATA GDS source range exceeds the GDS");
            require(dmaDestination(packet) != DmaSelectGds || (packet[5] == 0 && gdsRange(packet[4], DmaBytes(packet))), "DMA_DATA GDS destination range exceeds the GDS");
            break;
        default: throw std::runtime_error("known packet has no validator");
    }
}

}

bool IsTagMarker(std::span<const std::uint32_t> packet) {
    return packet.size() >= 3 && ((packet[0] >> 8u) & 0xffu) == 0x79u && packet[1] == 0x342u;
}

bool GcnReleaseRunsAsWritten(std::span<const std::uint32_t> packet) {
    if (packet.size() != 7) return false;
    const auto interruptSelect = (packet[2] >> 24u) & 7u;
    return (packet[1] & ~GcnReleaseEventControl) == 0 && (interruptSelect == 0 || interruptSelect == 3);
}

bool WaitCompares(std::uint32_t function, std::uint64_t reference, std::uint64_t mask, std::uint64_t value) {
    const auto masked = value & mask;
    switch (function) {
        case 0: return true;
        case 1: return masked < reference;
        case 2: return masked <= reference;
        case 3: return masked == reference;
        case 4: return masked != reference;
        case 5: return masked >= reference;
        case 6: return masked > reference;
        default: return false;
    }
}

namespace {

bool waitCompares(std::span<const std::uint32_t> packet, bool wide, std::uint64_t value) {
    return WaitCompares(packet[1] & 7u, wide ? address(packet[4], packet[5]) : packet[4], wide ? address(packet[6], packet[7]) : packet[5], value);
}

}

std::size_t WaitAwaitedBytes(std::span<const std::uint32_t> packet) {
    const bool wide = ((packet[0] >> 8u) & 0xffu) == 0x93u;
    return wide && (packet.size() < 8 || packet[7] != 0) ? 8 : 4;
}

bool WaitSatisfied(std::span<const std::uint32_t> packet) {
    const bool wide = ((packet[0] >> 8u) & 0xffu) == 0x93u;
    const auto awaitedBytes = WaitAwaitedBytes(packet);
    const auto source = address(packet[2] & (awaitedBytes == 8 ? ~7u : ~3u), packet[3]);
    // Named for the [hooksync] attribution (the read goes through the flush hook).
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::Wait);
    return waitCompares(packet, wide, GuestMemory::ReadLabel(source, awaitedBytes));
}

bool WaitSatisfiedUnchecked(std::span<const std::uint32_t> packet) {
    const bool wide = ((packet[0] >> 8u) & 0xffu) == 0x93u;
    const auto awaitedBytes = WaitAwaitedBytes(packet);
    const auto source = address(packet[2] & (awaitedBytes == 8 ? ~7u : ~3u), packet[3]);
    return waitCompares(packet, wide, LoadLabel(source, awaitedBytes));
}

bool WaitComparesValue(std::span<const std::uint32_t> packet, std::uint64_t value) {
    const bool wide = ((packet[0] >> 8u) & 0xffu) == 0x93u;
    return waitCompares(packet, wide, value);
}

std::size_t ConditionalWords(std::span<const std::uint32_t> packet) {
    require(packet.size() == 5 && ((packet[0] >> 8u) & 0xffu) == 0x22u, "expected COND_EXEC packet");
    return packet[4] & ConditionalWordsMask;
}

std::size_t PredicationBytes(const Predication& predication) {
    if (predication.operation == 1) return SampleDumpBytes + SampleDumpBlockBytes;
    return predication.operation == 3 ? 8 : 4;
}

bool PredicationPasses(const QueueState& queue) {
    const auto& predication = queue.predication;
    if (predication.operation == 0) return true;
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::Wait);
    if (predication.operation == 1) {
        constexpr std::uint64_t ready = 1ull << 63u;
        require(queue.sampleDumpBlocks != 0, "Z-pass predication with no counter block enabled by PIXEL_PIPE_STAT_CONTROL is not implemented");
        std::uint64_t samples = 0;
        for (std::uint64_t db = 0; db < SampleDumpBlocks; ++db) {
            if (((queue.sampleDumpBlocks >> db) & 1u) == 0) continue;
            std::array<std::uint64_t, 2> pair{};
            GuestMemory::Read(predication.address + db * SampleDumpStride, std::as_writable_bytes(std::span(pair)), 8);
            const auto begin = pair[0];
            const auto end = pair[1];
            if ((begin & ready) == 0 || (end & ready) == 0) {
                require(predication.runWhenUnwritten, "Z-pass predication waits for a counter pair that was never written");
                return true;
            }
            samples += (end & ~ready) - (begin & ~ready);
        }
        return (samples != 0) == predication.executeWhenSet;
    }
    const std::size_t bytes = PredicationBytes(predication);
    std::uint64_t value = 0;
    GuestMemory::Read(predication.address, std::as_writable_bytes(std::span(&value, 1)).first(bytes), bytes);
    return (value != 0) == predication.executeWhenSet;
}

bool SnapshotsPredicate(std::span<const std::uint32_t> packet) {
    return packet.size() == 4 && ((packet[0] >> 8u) & 0xffu) == 0x20u && ((packet[1] >> 16u) & 7u) == 3;
}

std::uint32_t ReadCondition(std::span<const std::uint32_t> packet) {
    require(packet.size() == 5 && ((packet[0] >> 8u) & 0xffu) == 0x22u, "expected COND_EXEC packet");
    std::uint32_t value = 0;
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::Wait);
    GuestMemory::Read(address(packet[1], packet[2]), std::as_writable_bytes(std::span(&value, 1)), 4);
    return value;
}

std::optional<LabelWrite> ExecuteReleaseMem(std::span<const std::uint32_t> packet) {
    auto label = DecodeLabelWrite(packet);
    if (label) FrameRecorder::StoreGpuLabels(label->address, label->Bytes(), label->Width());
    return label;
}

std::optional<LabelWrite> DecodeLabelWrite(std::span<const std::uint32_t> packet) {
    const auto opcode = (packet[0] >> 8u) & 0xffu;
    if (opcode == 0x49 && packet.size() >= 7) {
        const auto dataSelect = packet[2] >> 29u;
        const auto destination = address(packet[3], packet[4]);
        if (dataSelect == 0 || dataSelect > 4) return std::nullopt;
        if (destination == 0) return std::nullopt;
        const auto value = ReleaseMemValue(packet);
        LabelWrite label{destination, {}};
        label.inlineSize = dataSelect == 1 ? 4 : 8;
        std::memcpy(label.inlineBytes.data(), &value, label.inlineSize);
        return label;
    }
    if (opcode == 0x37 && packet.size() > 4) {
        const auto destinationSelect = (packet[1] >> 8u) & 0xfu;
        if (destinationSelect == 0 || destinationSelect == 4 || destinationSelect > 5) return std::nullopt;
        const auto destination = address(packet[2], packet[3]);
        if (destination == 0) return std::nullopt;
        // WR_ONE_ADDR stores every value at the same address: the last one remains.
        const auto words = (packet[1] & 0x10000u) != 0 ? packet.last(1) : packet.subspan(4);
        return LabelWrite{destination, std::as_bytes(words)};
    }
    return std::nullopt;
}

std::optional<StoreWrite> ResolveStore(std::span<const std::uint32_t> packet, const QueueState& queue, std::size_t limit) {
    // The same decode as Execute's cases below (a packet Validate accepted): a store that is not
    // resolved here still runs there. The size and alignment tests precede any memory read: a store
    // the GPU path would reject anyway must not read (and sync for) its source here and again there.
    const auto fits = [limit](std::uint64_t destination, std::size_t bytes) { return bytes <= limit && destination % 4 == 0 && bytes % 4 == 0; };
    switch ((packet[0] >> 8u) & 0xffu) {
        case 0x40: {
            if (packet.size() < 6 || CopyDataToRegister(packet)) return std::nullopt;
            const auto dstSelect = (packet[1] >> 8u) & 0xfu;
            if (dstSelect != 1 && dstSelect != 2 && dstSelect != 5) return std::nullopt;
            if (CopyDataSource(packet) == CopyDataRegisterSource) return std::nullopt;
            const std::size_t bytes = CopyDataBytes(packet);
            const auto destination = address(packet[4], packet[5]);
            if (!fits(destination, bytes)) return std::nullopt;
            return StoreWrite{destination, {}, copyDataSource(packet, queue, bytes)};
        }
        case 0x50: {
            if (packet.size() < 7) return std::nullopt;
            if (dmaDestination(packet) == DmaDestinationNowhere) return StoreWrite{address(packet[2], packet[3]), {}, {}};
            const std::size_t bytes = DmaBytes(packet);
            const auto destination = dmaDestination(packet) == DmaSelectGds ? GdsAddress() + packet[4] : address(packet[4], packet[5]);
            if (!fits(destination, bytes)) return std::nullopt;
            return StoreWrite{destination, {}, dmaSourceBytes(packet)};
        }
        case 0x83: {
            if (packet.size() != 5) return std::nullopt;
            const auto dump = DecodeConstantRamDump(packet);
            if (dump.offset / 4 > QueueState::ConstantRamWords || dump.words > QueueState::ConstantRamWords - dump.offset / 4) return std::nullopt;
            const auto words = queue.ConstantRam().subspan(dump.offset / 4, dump.words);
            if (words.size_bytes() > limit) return std::nullopt;
            // A view of the queue's constant RAM: valid until the next CONST_RAM write on this queue,
            // which is a later packet of the same worker.
            return StoreWrite{dump.destination, std::as_bytes(words), {}};
        }
        default: return std::nullopt;
    }
}

std::uint32_t DmaSource(std::span<const std::uint32_t> packet) {
    return dmaSource(packet);
}

std::uint32_t DmaDestination(std::span<const std::uint32_t> packet) {
    return dmaDestination(packet);
}

WaitFields DecodeWait(std::span<const std::uint32_t> packet) {
    if (SemaphoreWait(packet)) return {4u, address(packet[1], packet[2]), 0, std::numeric_limits<std::uint64_t>::max(), 0, sizeof(std::uint64_t)};
    const auto opcode = packet.empty() ? 0u : (packet[0] >> 8u) & 0xffu;
    require((opcode == 0x3cu && packet.size() == 7) || (opcode == 0x93u && packet.size() == 9), "expected a WAIT_REG_MEM, WAIT_REG_MEM_64 or MEM_SEMAPHORE wait packet");
    const bool wide = opcode == 0x93u;
    const auto awaitedBytes = WaitAwaitedBytes(packet);
    return {packet[1] & 7u, address(packet[2] & (awaitedBytes == 8 ? ~7u : ~3u), packet[3]), wide ? address(packet[4], packet[5]) : packet[4], wide ? address(packet[6], packet[7]) : packet[5], wide ? packet[8] : packet[6], awaitedBytes};
}

namespace {

void syncSemaphore(std::uint64_t semaphore) {
    GuestMemory::GuardRead(semaphore, sizeof(std::uint64_t));
    GuestMemory::FlushGpuWrites(semaphore, sizeof(std::uint64_t));
    GuestMemory::CheckRange(reinterpret_cast<const void*>(semaphore), sizeof(std::uint64_t), std::atomic_ref<std::uint64_t>::required_alignment, true);
}

}

bool TakeSemaphore(std::span<const std::uint32_t> packet) {
    require(SemaphoreWait(packet), "expected a MEM_SEMAPHORE wait packet");
    const auto semaphore = address(packet[1], packet[2]);
    {
        const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::Wait);
        syncSemaphore(semaphore);
    }
    std::atomic_ref<std::uint64_t> shared(*reinterpret_cast<std::uint64_t*>(semaphore));
    auto value = shared.load(std::memory_order_acquire);
    bool taken = false;
    while (value != 0 && !taken) {
        GuestMemory::StoreOwnBytes(semaphore, sizeof(value), [&] {
            const auto stored = value - 1;
            taken = shared.compare_exchange_strong(value, stored, std::memory_order_acq_rel);
            if (taken) FrameRecorder::NoteGpuStore(semaphore, std::as_bytes(std::span(&stored, 1)));
        });
    }
    if (taken) GuestMemory::NoteGuestSignal();
    return taken;
}

ConditionalWrite DecodeConditionalWrite(std::span<const std::uint32_t> packet) {
    require(packet.size() == 9 && ((packet[0] >> 8u) & 0xffu) == 0x45u, "expected COND_WRITE packet");
    return {address(packet[2], packet[3]), address(packet[6], packet[7]), packet[8]};
}

ConstantRamDump DecodeConstantRamDump(std::span<const std::uint32_t> packet) {
    require(packet.size() == 5 && ((packet[0] >> 8u) & 0xffu) == 0x83u, "expected DUMP_CONST_RAM packet");
    return {packet[1], packet[2], address(packet[3], packet[4])};
}

std::vector<PacketStore> DecodeStores(std::span<const std::uint32_t> packet) {
    require(!packet.empty(), "truncated PM4 header");
    const auto known = [](std::uint64_t destination, std::span<const std::byte> bytes) {
        return PacketStore{destination, bytes.size(), PacketStore::Value::Bytes, {bytes.begin(), bytes.end()}, false};
    };
    const auto pattern = [](std::uint64_t destination, std::uint64_t bytes, std::uint32_t value) {
        const auto repeated = std::as_bytes(std::span(&value, 1));
        return PacketStore{destination, bytes, PacketStore::Value::Pattern, {repeated.begin(), repeated.end()}, false};
    };
    const auto runTime = [](std::uint64_t destination, std::uint64_t bytes) { return PacketStore{destination, bytes, PacketStore::Value::RunTime, {}, false}; };
    if (FillerPacket(packet[0])) return {};
    switch ((packet[0] >> 8u) & 0xffu) {
        case 0x1e: {
            const auto command = DecodeAtomicMem(packet);
            return {runTime(command.address, command.bytes)};
        }
        case 0x49: {
            const auto label = DecodeLabelWrite(packet);
            if (!label.has_value()) return {};
            if ((packet[2] >> 29u) >= 3) return {runTime(label->address, label->Bytes().size())};
            return {known(label->address, label->Bytes())};
        }
        case 0x37: {
            const auto label = DecodeLabelWrite(packet);
            if (!label.has_value()) return {};
            return {known(label->address, label->Bytes())};
        }
        case 0x39: return {runTime(address(packet[1], packet[2]), 8)};
        case 0x40: {
            require(packet.size() == 6, "invalid COPY_DATA size");
            if (CopyDataToRegister(packet)) return {};
            const auto dstSelect = (packet[1] >> 8u) & 0xfu;
            if (dstSelect != 1 && dstSelect != 2 && dstSelect != 5) return {};
            const auto destination = address(packet[4], packet[5]);
            if (CopyDataImmediate(CopyDataSource(packet))) return {known(destination, std::as_bytes(packet.subspan(2, copyDataCount(packet))))};
            return {runTime(destination, CopyDataBytes(packet))};
        }
        case 0x50: {
            require(packet.size() == 7, "invalid DMA_DATA size");
            const auto bytes = DmaBytes(packet);
            if (bytes == 0 || dmaDestination(packet) == DmaDestinationNowhere || dmaDestination(packet) == DmaSelectGds) return {};
            const auto destination = address(packet[4], packet[5]);
            if (dmaSource(packet) == DmaSourceData) return {pattern(destination, bytes, packet[2])};
            return {runTime(destination, bytes)};
        }
        case 0x45: {
            const auto write = DecodeConditionalWrite(packet);
            if (((packet[1] >> 8u) & 3u) != 1u) return {};
            auto store = known(write.destination, std::as_bytes(std::span(&write.value, 1)));
            store.conditional = true;
            return {store};
        }
        case 0x83: {
            const auto dump = DecodeConstantRamDump(packet);
            if (dump.words == 0) return {};
            return {runTime(dump.destination, static_cast<std::uint64_t>(dump.words) * 4)};
        }
        case 0x46: {
            if (!SampleDump(packet)) return {};
            require(packet.size() == 4, "invalid EVENT_WRITE sample dump size");
            std::vector<PacketStore> stores;
            for (std::uint64_t block = 0; block < SampleDumpBlocks; ++block) stores.push_back(runTime(SampleDumpAddress(packet) + block * SampleDumpStride, SampleDumpBlockBytes));
            return stores;
        }
        default: return {};
    }
}

std::optional<MemoryCopy> DecodeMemoryCopy(std::span<const std::uint32_t> packet) {
    if (packet.size() != 7 || ((packet[0] >> 8u) & 0xffu) != 0x50) return std::nullopt;
    if (!memorySelector(dmaSource(packet)) || !memorySelector(dmaDestination(packet))) return std::nullopt;
    const std::size_t bytes = DmaBytes(packet);
    const auto source = address(packet[2], packet[3]);
    const auto destination = address(packet[4], packet[5]);
    if (bytes == 0 || (source < destination + bytes && destination < source + bytes)) return std::nullopt;
    return MemoryCopy{source, destination, bytes};
}

bool UsesGpuCacheBarrier(std::span<const std::uint32_t> packet) {
    require(!packet.empty() && ((packet[0] >> 8u) & 0xffu) == 0x58, "cache barrier requires ACQUIRE_MEM");
    Validate(packet, 0);
    return packet.size() == 8 && (packet[7] & 0xfc00u) == 0;
}

bool AccessesMemory(std::uint32_t header) {
    switch ((header >> 8u) & 0xffu) {
        case 0x1e: return true;
        case 0x22: case 0x27: case 0x39: case 0x3c: case 0x93: case 0x49: case 0x16: case 0x2d: case 0x35: case 0x24: case 0x25: case 0x2c: case 0x38: case 0x37: case 0x40: case 0x45: case 0x50: case 0x63: case 0x64: case 0x83: case 0x91: case 0x9f: return true;
        default: return false;
    }
}

std::uint64_t DispatchArgumentAddress(std::span<const std::uint32_t> packet, const QueueState& queue) {
    if (packet.size() == 4) return address(packet[1], packet[2]);
    require(queue.dispatchIndirectBase != 0, "indirect dispatch base has not been set");
    require(packet[1] <= std::numeric_limits<std::uint64_t>::max() - queue.dispatchIndirectBase, "indirect dispatch address overflow");
    return queue.dispatchIndirectBase + packet[1];
}

std::array<std::uint32_t, 3> PartialGroupThreads(const std::array<std::uint32_t, 3>& groups, const std::array<std::uint32_t, 3>& numThreads) {
    std::array<std::uint32_t, 3> threads{};
    bool partial = false;
    bool empty = false;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const auto full = numThreads[axis] & 0xffffu;
        const auto last = numThreads[axis] >> 16u;
        require(last != 0 && last <= full, "COMPUTE_NUM_THREAD partial group size is zero or exceeds the full group");
        partial |= last != full;
        if (groups[axis] == 0) {
            empty = true;
            continue;
        }
        const auto total = static_cast<std::uint64_t>(groups[axis] - 1) * full + last;
        require(total <= std::numeric_limits<std::uint32_t>::max(), "partial thread group dispatch size exceeds 32 bits");
        threads[axis] = static_cast<std::uint32_t>(total);
    }
    return partial && !empty ? threads : std::array<std::uint32_t, 3>{};
}

std::array<std::uint32_t, 5> ReadDispatchArguments(std::uint64_t arguments, std::uint32_t initiator) {
    std::array<std::uint32_t, 5> result{0xc0031500u, 0, 0, 0, initiator};
    // Named for the [hooksync] attribution (the read goes through the flush hook).
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::IndirectArguments);
    GuestMemory::Read(arguments, std::as_writable_bytes(std::span(result).subspan(1, 3)), 4);
    return result;
}

std::array<std::uint32_t, 5> ResolveDispatch(std::span<const std::uint32_t> packet, const QueueState& queue) {
    return ReadDispatchArguments(DispatchArgumentAddress(packet, queue), packet.back());
}

namespace {

// The index buffer state an indexed draw binds: the index size for the journaled INDEX_TYPE and the
// checks every indexed draw makes on INDEX_BASE.
std::uint32_t indexSizeOf(const QueueState& queue) {
    require(queue.indexType <= 2, "unsupported index type");
    const std::uint32_t indexSize = queue.indexType == 0 ? 2 : queue.indexType == 1 ? 4 : 1;
    require(queue.indexBase != 0 && queue.indexBase % indexSize == 0, "null or misaligned index base");
    return indexSize;
}

std::uint32_t vertexIndexOffset(const QueueState& queue) {
    if (ShaderRecompiler::GcnGuestShaders()) {
        const auto offset = queue.context.find(VgtIndxOffset);
        return offset == queue.context.end() ? 0u : offset->second;
    }
    const auto offset = queue.userConfig.find(GeIndxOffset);
    require(offset != queue.userConfig.end(), "missing GE_INDX_OFFSET register");
    return offset->second;
}

DrawParameters resolveIndirectDraw(std::span<const std::uint32_t> packet, const QueueState& queue) {
    const auto opcode = (packet[0] >> 8u) & 0xffu;
    const bool indexed = opcode == 0x25 || opcode == 0x38;
    const bool multi = opcode == 0x2c || opcode == 0x38;
    require(queue.drawIndirectBase != 0, "indirect draw base has not been set");
    require(packet[1] <= std::numeric_limits<std::uint64_t>::max() - queue.drawIndirectBase, "indirect draw address overflow");
    DrawParameters::IndirectDraw indirect{};
    indirect.arguments = queue.drawIndirectBase + packet[1];
    indirect.opcode = opcode;
    indirect.recordBytes = indexed ? 20 : 16;
    indirect.count = multi ? packet[5] : 1;
    indirect.stride = indirect.count > 1 ? packet[8] : indirect.recordBytes;
    indirect.countIndirect = multi && (packet[4] & (1u << 30u)) != 0;
    indirect.countAddress = indirect.countIndirect ? address(packet[6], packet[7]) : 0;
    const auto location = [](std::uint32_t value) { return value == 0 ? 0x280u : value; };
    indirect.baseVertexLocation = location(packet[2] & 0xffffu);
    indirect.startInstanceLocation = location(packet[3] & 0xffffu);
    indirect.drawIndexLocation = multi ? location(packet[4] & 0xffffu) : 0x280u;
    indirect.drawIndexEnabled = multi && (packet[4] >> 31u) != 0;
    indirect.startIndexLocation = location(packet[2] >> 16u);
    indirect.startIndexEnabled = (opcode == 0x25u && (packet[3] & (1u << 28u)) != 0) || (opcode == 0x38u && (packet[4] & MultiStartIndexEnable) != 0);
    indirect.indxOffset = 0;
    require(indirect.RangeBytes() <= std::numeric_limits<std::uint64_t>::max() - indirect.arguments, "indirect draw record range overflow");
    // The counts are unknown here (the CP takes them from the record; NUM_INSTANCES is ignored).
    DrawParameters draw{0, 0, 0, 0, packet.back() & 0x20u, indexed, 0, 0};
    if (!indexed) {
        const auto offset = vertexIndexOffset(queue);
        draw.firstVertex = offset;
        indirect.indxOffset = offset;
    } else {
        const auto indexSize = indexSizeOf(queue);
        draw.indexAddress = queue.indexBase;
        draw.indexSize = indexSize;
        if (queue.indexBufferSize) {
            require(*queue.indexBufferSize != 0, "INDEX_BUFFER_SIZE is zero");
            const auto bytes = static_cast<std::uint64_t>(*queue.indexBufferSize) * indexSize;
            require(bytes <= std::numeric_limits<std::size_t>::max() && bytes <= std::numeric_limits<std::uint64_t>::max() - queue.indexBase, "index range size overflow");
            draw.indexCount = *queue.indexBufferSize;
        } else {
            draw.indexCount = 0;
            indirect.indexLimitKnown = false;
        }
    }
    draw.indirect = indirect;
    return draw;
}

}

DrawArguments ReadDrawArguments(const DrawParameters::IndirectDraw& indirect, std::uint32_t record) {
    require(record < indirect.count, "indirect draw record index exceeds the packet's count");
    std::array<std::uint32_t, 5> words{};
    // Named for the [hooksync] attribution (the read goes through the flush hook).
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::IndirectArguments);
    GuestMemory::Read(indirect.arguments + static_cast<std::uint64_t>(record) * indirect.stride, std::as_writable_bytes(std::span(words)).first(indirect.recordBytes), 4);
    if (indirect.recordBytes == 20) return {words[0], words[1], words[2], words[3], words[4]};
    return {words[0], words[1], words[2], 0, words[3]};
}

DrawArguments ReadDrawArgumentsUnsynced(const DrawParameters::IndirectDraw& indirect, std::uint32_t record) {
    require(record < indirect.count, "indirect draw record index exceeds the packet's count");
    std::array<std::uint32_t, 5> words{};
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::IndirectArguments);
    GuestMemory::ReadCommittedUnsynced(indirect.arguments + static_cast<std::uint64_t>(record) * indirect.stride, std::as_writable_bytes(std::span(words)).first(indirect.recordBytes));
    if (indirect.recordBytes == 20) return {words[0], words[1], words[2], words[3], words[4]};
    return {words[0], words[1], words[2], 0, words[3]};
}

std::uint32_t ReadDrawCount(const DrawParameters::IndirectDraw& indirect) {
    require(indirect.countIndirect && indirect.countAddress != 0, "indirect draw has no count address");
    std::uint32_t count = 0;
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::IndirectArguments);
    GuestMemory::Read(indirect.countAddress, std::as_writable_bytes(std::span(&count, 1)), 4);
    return count;
}

std::uint32_t ReadDrawCountUnsynced(const DrawParameters::IndirectDraw& indirect) {
    require(indirect.countIndirect && indirect.countAddress != 0, "indirect draw has no count address");
    std::uint32_t count = 0;
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::IndirectArguments);
    GuestMemory::ReadCommittedUnsynced(indirect.countAddress, std::as_writable_bytes(std::span(&count, 1)));
    return count;
}

DrawParameters ResolveDraw(std::span<const std::uint32_t> packet, const QueueState& queue) {
    Validate(packet, 0);
    if (IndirectDrawOpcode((packet[0] >> 8u) & 0xffu)) return resolveIndirectDraw(packet, queue);
    if (((packet[0] >> 8u) & 0xffu) == 0x2d) {
        const auto firstVertex = vertexIndexOffset(queue);
        require(packet[1] == 0 || firstVertex <= std::numeric_limits<std::uint32_t>::max() - (packet[1] - 1u), "auto draw vertex range overflow");
        return {0, packet[1], 0, queue.instanceCount, packet[2] & 0x20u, false, firstVertex, 0};
    }
    const bool explicitAddress = ((packet[0] >> 8u) & 0xffu) == 0x27;
    require(explicitAddress || ((packet[0] >> 8u) & 0xffu) == 0x35, "expected indexed draw packet");
    require(queue.indexType <= 2, "unsupported index type");
    const std::uint32_t indexSize = queue.indexType == 0 ? 2 : queue.indexType == 1 ? 4 : 1;
    const auto base = explicitAddress ? address(packet[2], packet[3]) : queue.indexBase;
    const auto count = explicitAddress ? packet[4] : packet[3];
    require(base != 0 && base % indexSize == 0, "null or misaligned index base");
    const auto offset = explicitAddress ? 0 : static_cast<std::uint64_t>(packet[2]) * indexSize;
    require(offset <= std::numeric_limits<std::uint64_t>::max() - base, "index address overflow");
    const auto address = base + offset;
    const auto bytes = static_cast<std::uint64_t>(std::min(count, packet[1])) * indexSize;
    require(bytes <= std::numeric_limits<std::size_t>::max(), "index range size overflow");
    GuestMemory::CheckRange(reinterpret_cast<const void*>(address), static_cast<std::size_t>(bytes), indexSize);
    APS5_LOG_OUT_DEBUG("ResolveDraw context targetMask=0x%x shaderMask=0x%x indexCount=%u indexType=%u instances=%u", queue.context.contains(0x8e) ? queue.context.at(0x8e) : 0u, queue.context.contains(0x8f) ? queue.context.at(0x8f) : 0u, count, queue.indexType, queue.instanceCount);
    return {address, count, indexSize, queue.instanceCount, packet.back(), true, vertexIndexOffset(queue), 0, std::nullopt, packet[1]};
}

std::pair<std::uint64_t, std::size_t> IndirectRegisterRange(std::span<const std::uint32_t> packet) {
    require(packet.size() == 5 && IndirectRegisterOpcode((packet[0] >> 8u) & 0xffu), "expected indirect register packet");
    const auto wordsPerRegister = packet[3] == 0x80000000u ? 2u : 1u;
    return {address(packet[1], packet[2]), static_cast<std::size_t>(packet[4]) * wordsPerRegister * sizeof(std::uint32_t)};
}

std::vector<std::uint32_t> ReadIndirectRegisters(std::span<const std::uint32_t> packet) {
    const auto [begin, bytes] = IndirectRegisterRange(packet);
    const auto words = bytes / sizeof(std::uint32_t);
    // Named for the [hooksync] attribution (the read goes through the flush hook).
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::Registers);
    if (packet[3] != 0x80000000u) {
        std::vector<std::uint32_t> values(words);
        GuestMemory::Read(begin, std::as_writable_bytes(std::span(values)), 4);
        std::vector<std::uint32_t> pairs;
        pairs.reserve(values.size() * 2);
        for (std::size_t i = 0; i < values.size(); ++i) {
            pairs.push_back(packet[3] + static_cast<std::uint32_t>(i));
            pairs.push_back(values[i]);
        }
        return pairs;
    }
    std::vector<std::uint32_t> pairs(words);
    GuestMemory::Read(begin, std::as_writable_bytes(std::span(pairs)), 4);
    return pairs;
}

void NoteDispatchRegisters(std::span<const std::uint32_t> packet, QueueState& queue) {
    const bool direct = ((packet[0] >> 8u) & 0xffu) == 0x15u;
    queue.shader.insert_or_assign(0x200, packet.back());
    for (std::uint32_t i = 0; i < 3; ++i) {
        if (direct) queue.shader.insert_or_assign(0x201 + i, packet[1 + i]);
        else queue.shader.erase(0x201 + i);
    }
}

bool IndirectRegistersValid(std::span<const std::uint32_t> pairs) {
    for (std::size_t i = 0; i < pairs.size(); i += 2) {
        if (pairs[i] == 0xffffffffu || (pairs[i] & ~0x70000000u) > 0xffffu) return false;
    }
    return true;
}

void ExecuteIndirectRegisters(std::span<const std::uint32_t> packet, std::span<const std::uint32_t> pairs, QueueState& queue, bool skipInvalid) {
    const auto opcode = (packet[0] >> 8u) & 0xffu;
    require(packet.size() == 5 && IndirectRegisterOpcode(opcode), "expected indirect register packet");
    require(pairs.size() == static_cast<std::size_t>(packet[4]) * 2, "indirect register list does not match its packet");
    const auto usable = [&](std::uint32_t value) { return !skipInvalid || IndirectRegistersValid(std::span(&value, 1)); };
    for (std::size_t i = 0; i < pairs.size(); i += 2) {
        if (usable(pairs[i])) (void)registerOffset(pairs[i]);
    }
    for (std::size_t i = 0; i < pairs.size(); i += 2) {
        if (!usable(pairs[i])) continue;
        const auto offset = registerOffset(pairs[i]);
        if (offset.has_value()) writeRegister(queue, opcode, *offset, pairs[i + 1]);
    }
    if (queue.savedContext.has_value() && TraceContextState()) {
        std::fprintf(stderr, "[context]   indirect 0x%x:", opcode);
        for (std::size_t i = 0; i < pairs.size(); i += 2) {
            if (usable(pairs[i])) {
                if (const auto offset = registerOffset(pairs[i])) std::fprintf(stderr, " %x", *offset);
            }
        }
        std::fprintf(stderr, "\n");
    }
}

namespace {

constexpr std::uint64_t IndexAttributesBytes = 16;

struct IndexAttributes {
    std::uint64_t address;
    std::array<std::uint32_t, 4> words;
};

IndexAttributes readIndexAttributes(std::span<const std::uint32_t> packet) {
    require(packet.size() == 4 && ((packet[0] >> 8u) & 0xffu) == 0x91, "expected INDEX_ATTRIBUTES_INDIRECT packet");
    require((packet[1] & 0xfu) == 0, "INDEX_ATTRIBUTES_INDIRECT indirect mode or reserved base bits are not implemented");
    const auto base = address(packet[1], packet[2]);
    const auto offset = static_cast<std::uint64_t>(packet[3] & 0xffffu) * IndexAttributesBytes;
    require(offset <= std::numeric_limits<std::uint64_t>::max() - base, "INDEX_ATTRIBUTES_INDIRECT record address overflow");
    IndexAttributes attributes{base + offset, {}};
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::IndirectArguments);
    GuestMemory::Read(attributes.address, std::as_writable_bytes(std::span(attributes.words)), IndexAttributesBytes);
    return attributes;
}

void executeIndexAttributes(const IndexAttributes& attributes, QueueState& queue) {
    if (attributes.words[3] > 3) {
        char what[160];
        std::snprintf(what, sizeof(what), "INDEX_ATTRIBUTES_INDIRECT record at 0x%llx has index type 0x%x (index-type modifiers are not implemented)", static_cast<unsigned long long>(attributes.address), attributes.words[3]);
        throw std::runtime_error(what);
    }
    queue.indexBase = address(attributes.words[0], attributes.words[1]);
    queue.indexBufferSize = attributes.words[2];
    queue.indexType = attributes.words[3];
}

void ApplyContextState(std::uint32_t operation, QueueState& queue) {
    switch (operation) {
        case 0: queue.ClearContext(); break;
        case 1: case 3:
            require(!queue.savedContext.has_value(), "context state is already pushed");
            queue.PushContext();
            if (operation == 3) queue.ClearContext();
            break;
        case 2:
            require(queue.savedContext.has_value(), "context state has not been pushed");
            queue.PopContext();
            break;
    }
}

}

void Execute(std::span<const std::uint32_t> packet, QueueState& queue) {
    const auto opcode = (packet[0] >> 8u) & 0xffu;
    switch (opcode) {
        case 0x10:
            switch ((packet[0] >> 2u) & 0x3fu) {
                case 0: return;
                case 0x09: queue = std::move(*std::make_unique<QueueState>()); return;
                case 0x0b: queue.markers.emplace_back(reinterpret_cast<const char*>(packet.data() + 1)); return;
                case 0x0c:
                    if (!queue.markers.empty()) queue.markers.pop_back();
                    return;
                case 0x1a:
                    if (TraceContextState()) std::fprintf(stderr, "[context] op %u: %zu registers, saved %d, cb0 %x info %x mask %x\n", packet[1], queue.context.size(), queue.savedContext.has_value() ? 1 : 0, queue.context.contains(0x318) ? queue.context.at(0x318) : 0u, queue.context.contains(0x31c) ? queue.context.at(0x31c) : 0u, queue.context.contains(0x8e) ? queue.context.at(0x8e) : 0u);
                    APS5_LOG_OUT_DEBUG("CONTEXT_STATE operation=%u targetMaskBefore=0x%x shaderMaskBefore=0x%x", packet[1], queue.context.contains(0x8e) ? queue.context.at(0x8e) : 0u, queue.context.contains(0x8f) ? queue.context.at(0x8f) : 0u);
                    ApplyContextState(packet[1], queue);
                    APS5_LOG_OUT_DEBUG("CONTEXT_STATE done operation=%u targetMaskAfter=0x%x shaderMaskAfter=0x%x", packet[1], queue.context.contains(0x8e) ? queue.context.at(0x8e) : 0u, queue.context.contains(0x8f) ? queue.context.at(0x8f) : 0u);
                    return;
                default: throw std::runtime_error("custom packet requires driver execution");
            }
        case 0x11:
            ((packet[0] & 2u) == 0 ? queue.drawIndirectBase : queue.dispatchIndirectBase) = address(packet[2], packet[3]);
            return;
        case 0x12:
            APS5_LOG_OUT_DEBUG("CLEAR_STATE targetMaskBefore=0x%x shaderMaskBefore=0x%x", queue.context.contains(0x8e) ? queue.context.at(0x8e) : 0u, queue.context.contains(0x8f) ? queue.context.at(0x8f) : 0u);
            ApplyContextState(packet[1], queue); return;
        case 0x13: queue.indexBufferSize = packet[1]; return;
        case 0x20: {
            const auto operation = (packet[1] >> 16u) & 7u;
            queue.predication = {operation == 0 ? 0 : address(packet[2], packet[3]), operation, (packet[1] & 0x100u) != 0, (packet[1] & 0x1000u) != 0, std::nullopt};
            return;
        }
        case 0x3f: throw std::runtime_error(std::string(UnsupportedReason(packet[0])));
        case 0x26: queue.indexBase = address(packet[1], packet[2]); return;
        case 0x2a: queue.indexType = packet[1] & 3u; return;
        case 0x91: executeIndexAttributes(readIndexAttributes(packet), queue); return;
        case 0x2f: queue.instanceCount = packet[1] == 0 && ShaderRecompiler::GcnGuestShaders() ? 1u : packet[1]; return;
        case 0x46:
            if (!SampleControl(packet)) throw std::runtime_error("packet requires driver execution");
            queue.sampleDumpBlocks = SampleControlBlocks(packet);
            return;
        case 0x63: case 0x64: case 0x9f:
            ExecuteIndirectRegisters(packet, ReadIndirectRegisters(packet), queue);
            return;
        case 0x59: break;
        case 0x3c: case 0x93: {
            // The waited-on value is written by the CPU or another queue; poll it like the CP would.
            const auto start = std::chrono::steady_clock::now();
            bool warned = false;
            while (!WaitSatisfied(packet)) {
                PreciseSleepUs(50);
                if (!warned && std::chrono::steady_clock::now() - start > std::chrono::seconds(5)) {
                    warned = true;
                    std::fprintf(stderr, "[gpu] WAIT_REG_MEM at 0x%llx still waiting after 5s (function %u ref 0x%x mask 0x%x)\n",
                                 static_cast<unsigned long long>(address(packet[2] & (WaitAwaitedBytes(packet) == 8 ? ~7u : ~3u), packet[3])), packet[1] & 7u, packet[4], packet[5]);
                }
            }
            return;
        }
        case 0x1e:
            ExecuteAtomicMem(packet);
            return;
        case 0x39: {
            const auto semaphore = address(packet[1], packet[2]);
            if (SemaphoreWait(packet)) {
                const auto start = std::chrono::steady_clock::now();
                bool warned = false;
                while (!TakeSemaphore(packet)) {
                    PreciseSleepUs(50);
                    if (!warned && std::chrono::steady_clock::now() - start > std::chrono::seconds(5)) {
                        warned = true;
                        std::fprintf(stderr, "[gpu] MEM_SEMAPHORE wait at 0x%llx still waiting after 5s\n", static_cast<unsigned long long>(semaphore));
                    }
                }
                return;
            }
            syncSemaphore(semaphore);
            std::atomic_ref<std::uint64_t> shared(*reinterpret_cast<std::uint64_t*>(semaphore));
            const bool set = (packet[3] & 0x100000u) != 0;
            GuestMemory::StoreOwnBytes(semaphore, sizeof(std::uint64_t), [&] {
                std::uint64_t stored = 1;
                if (set) shared.store(stored, std::memory_order_release);
                else stored = shared.fetch_add(1, std::memory_order_acq_rel) + 1;
                FrameRecorder::NoteGpuStore(semaphore, std::as_bytes(std::span(&stored, 1)));
            });
            return;
        }
        case 0x49:
            static_cast<void>(ExecuteReleaseMem(packet));
            return;
        case 0x51: {
            const auto offset = packet[1];
            require(queue.context.contains(offset), "CONTEXT_REG_RMW register has no known value");
            const auto value = (queue.context.at(offset) & ~packet[2]) | (packet[3] & packet[2]);
            writeRegister(queue, 0x69, offset, value);
            return;
        }
        case 0x68:
            for (std::size_t i = 2; i < packet.size(); ++i) writeRegister(queue, 0x69, packet[1] - GcnConfigContextOffset + static_cast<std::uint32_t>(i - 2), packet[i]);
            return;
        case 0x69: case 0x76: case 0x79: case 0x7a: {
            if (IsTagMarker(packet)) {
                if ((packet[2] & 0xff800000u) == 0xce000000u) queue = std::move(*std::make_unique<QueueState>());
                return;
            }
            const auto offset = registerOffset(packet[1]);
            if (offset.has_value()) for (std::size_t i = 2; i < packet.size(); ++i) writeRegister(queue, opcode, *offset + static_cast<std::uint32_t>(i - 2), packet[i]);
            return;
        }
        case 0x81:
            std::copy(packet.begin() + 2, packet.end(), queue.WritableConstantRam().begin() + packet[1] / 4);
            return;
        case 0x83: {
            const auto dump = DecodeConstantRamDump(packet);
            FrameRecorder::StoreGpuBytes(dump.destination, std::as_bytes(queue.ConstantRam().subspan(dump.offset / 4, dump.words)), 4);
            return;
        }
        case 0x45: {
            const auto write = DecodeConditionalWrite(packet);
            std::uint32_t value = 0;
            if ((packet[1] & 0x10u) != 0) {
                const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::Wait);
                GuestMemory::Read(write.compared, std::as_writable_bytes(std::span(&value, 1)), 4);
            } else {
                const auto base = registerBankBase(packet[2]);
                const auto& bank = base == ShaderRegisterBase ? queue.shader : base == ContextRegisterBase ? queue.context : queue.userConfig;
                require(base != 0 && bank.contains(packet[2] - base), "COND_WRITE poll register has no known value");
                value = bank.at(packet[2] - base);
            }
            if (((packet[1] >> 8u) & 3u) == 0) {
                if (waitCompares(packet, false, value)) {
                    const auto base = registerBankBase(packet[6]);
                    writeRegister(queue, base == ShaderRegisterBase ? 0x76u : base == ContextRegisterBase ? 0x69u : 0x79u, packet[6] - base, write.value);
                }
                return;
            }
            if (waitCompares(packet, false, value)) FrameRecorder::StoreGpuBytes(write.destination, std::as_bytes(std::span(&write.value, 1)), 4);
            return;
        }
        case 0x37: {
            if (((packet[1] >> 8u) & 0xfu) == 0) {
                const bool repeat = (packet[1] & 0x10000u) != 0;
                for (std::size_t i = 4; i < packet.size(); ++i) writeRegister(queue, 0x79, packet[2] - 0xc000u + (repeat ? 0u : static_cast<std::uint32_t>(i - 4)), packet[i]);
                return;
            }
            const auto destination = address(packet[2], packet[3]);
            if ((packet[1] & 0x10000u) != 0) {
                for (const auto& value : packet.subspan(4)) FrameRecorder::StoreGpuLabels(destination, std::as_bytes(std::span(&value, 1)), sizeof(value));
            } else FrameRecorder::StoreGpuLabels(destination, std::as_bytes(packet.subspan(4)), sizeof(std::uint32_t));
            return;
        }
        case 0x40: {
            if (CopyDataToRegister(packet)) {
                std::array<std::uint32_t, 2> values{};
                const auto count = copyDataCount(packet);
                const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::Registers);
                GuestMemory::Read(address(packet[2], packet[3]), std::as_writable_bytes(std::span(values).first(count)), 4);
                for (std::uint32_t i = 0; i < count; ++i) writeRegister(queue, 0x69, packet[4] - ContextRegisterBase + i, values[i]);
                return;
            }
            const auto destination = CopyDataDestination(packet) == CopyDataSelectGds ? GdsAddress() + packet[4] : address(packet[4], packet[5]);
            const auto data = copyDataSource(packet, queue, CopyDataBytes(packet));
            GuestMemory::CheckRange(reinterpret_cast<void*>(destination), data.size(), 1, true);
            FrameRecorder::StoreGpuBytes(destination, data);
            return;
        }
        case 0x28: case 0x5d: case 0x8e: return;
        case 0x50: {
            const std::size_t bytes = DmaBytes(packet);
            if (bytes == 0 || dmaDestination(packet) == DmaDestinationNowhere) return;
            auto data = dmaSourceBytes(packet);
            const auto destination = dmaDestination(packet) == DmaSelectGds ? GdsAddress() + packet[4] : address(packet[4], packet[5]);
            GuestMemory::CheckRange(reinterpret_cast<void*>(destination), bytes, 1, true);
            FrameRecorder::StoreGpuBytes(destination, data);
            return;
        }
        default: throw std::runtime_error("packet requires driver execution");
    }
}

}
