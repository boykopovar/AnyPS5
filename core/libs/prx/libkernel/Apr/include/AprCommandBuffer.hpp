#ifndef CORE_LIBS_PRX_LIBKERNEL_APR_APRCOMMANDBUFFER_HPP
#define CORE_LIBS_PRX_LIBKERNEL_APR_APRCOMMANDBUFFER_HPP

#include <cstddef>
#include <cstdint>
#include <optional>

// Shared between libSceAmpr (which records commands) and libkernel (which executes them).
// The object layout is guest ABI; command records use the shared host encoding.
namespace Apr {

enum class BufferType : std::uint16_t {
    Generic = 0,
    Apr = 1,
};

struct CommandBufferObject {
    BufferType type;
    std::uint16_t recording;
    std::uint32_t offset;
    std::uint32_t numCommands;
    std::uint32_t size;
    std::uint8_t* base;
};
static_assert(sizeof(CommandBufferObject) == 0x18, "guest reserves 0x18 bytes for sce::Ampr::CommandBuffer");

static_assert(offsetof(CommandBufferObject, type) == 0x00);
static_assert(offsetof(CommandBufferObject, recording) == 0x02);
static_assert(offsetof(CommandBufferObject, numCommands) == 0x08);
static_assert(offsetof(CommandBufferObject, offset) == 0x04);
static_assert(offsetof(CommandBufferObject, size) == 0x0c);
static_assert(offsetof(CommandBufferObject, base) == 0x10);

inline constexpr std::uint16_t ScatterGatherValid = 1;
inline constexpr std::uint16_t MapActive = 2;
inline constexpr std::uint16_t HostEncoded = 4;

enum class Opcode : std::uint32_t {
    Nop = 0,
    ReadFile = 1,
    WriteAddress = 2,
    WriteCounter = 3,
    WaitOnAddress = 4,
    WaitOnCounter = 5,
    WriteKernelEventQueue = 6,
    WriteAddressFromTimeCounter = 7,
    WriteAddressFromCounter = 8,
    WriteAddressFromCounterPair = 9,
    PushMarker = 10,
    PopMarker = 11,
    SetMarker = 12,
    ReadFileGather = 13,
    ReadFileScatter = 14,
    ReadFileGatherScatter = 15,
    ResetGatherScatterState = 16,
    AmmMap = 17,
    AmmMapDirect = 18,
    AmmUnmap = 19,
    MapEnd = 20,
    AmmRemap = 21,
    AmmMultiMap = 22,
    AmmModifyProtect = 23,
    AmmModifyMtypeProtect = 24,
    AmmMapAsPrt = 25,
    AmmAllocatePaForPrt = 26,
    AmmRemapIntoPrt = 27,
    AmmUnmapToPrt = 28,
    CompactReadFileGather = 29,
    CompactReadFileScatter = 30,
    CompactReadFileGatherScatter = 31,
};

struct CommandHeader {
    Opcode opcode;
    std::uint32_t bytes;
};

struct ReadFileCommand {
    CommandHeader header;
    std::uint32_t fileId;
    std::uint32_t reserved;
    std::uint64_t destination;
    std::uint64_t size;
    std::uint64_t offset;
};

struct CompactReadFileGatherCommand {
    std::uint32_t opcodeAndOffsetHigh;
    std::uint32_t sizeMinusOne;
    std::uint32_t offsetLow;
};
static_assert(sizeof(CompactReadFileGatherCommand) == 12);

struct CompactReadFileScatterCommand {
    std::uint32_t opcodeAndDestinationHigh;
    std::uint32_t sizeMinusOne;
    std::uint32_t destinationLow;
    std::uint32_t offsetLow;
    std::uint32_t offsetHigh;
};
static_assert(sizeof(CompactReadFileScatterCommand) == 20);

inline constexpr std::uint32_t CompactWideOffset = 0x80000000u;
inline constexpr std::uint32_t CompactInlineOffset = 0x80000000u;

constexpr std::uint32_t ReadFileGatherBytes(std::uint64_t offset) {
    return offset < 0x40000u ? 8u : 12u;
}

constexpr std::uint32_t ReadFileScatterBytes = 12;

constexpr std::uint32_t ReadFileGatherScatterBytes(std::uint64_t offset) {
    return offset < 0x100000000ull ? 16u : 20u;
}

inline constexpr std::uint32_t NopHeaderBytes = 4;
inline constexpr std::uint32_t NopHeaderMask = 0xffff00ffu;
inline constexpr std::uint32_t NopHeaderTag = 0x5452000fu;

constexpr std::uint32_t NopHeader(std::uint32_t payloadDwords, std::uint32_t type = 0) {
    return NopHeaderTag | (payloadDwords & 0xfu) << 8u | (type & 0xfu) << 12u;
}

constexpr bool IsNopHeader(std::uint32_t header) {
    return (header & NopHeaderMask) == NopHeaderTag;
}

constexpr std::uint32_t NopDwords(std::uint32_t header) {
    return (header >> 8u & 0xfu) + 1u;
}

struct ResetGatherScatterStateCommand {
    CommandHeader header;
};

struct AmmMapCommand {
    CommandHeader header;
    std::uint64_t address;
    std::uint64_t directOffset;
    std::uint64_t size;
    std::int32_t type;
    std::int32_t protection;
};

struct AmmUnmapCommand {
    CommandHeader header;
    std::uint64_t address;
    std::uint64_t size;
};

struct MapEndCommand {
    CommandHeader header;
};

struct AmmRemapCommand {
    CommandHeader header;
    std::uint64_t address;
    std::uint64_t source;
    std::uint64_t size;
    std::int32_t protection;
    std::int32_t reserved;
};

struct AmmProtectCommand {
    CommandHeader header;
    std::uint64_t address;
    std::uint64_t size;
    std::int32_t type;
    std::int32_t protection;
    std::int32_t mask;
    std::int32_t reserved;
};

struct WriteAddressCommand {
    CommandHeader header;
    std::uint64_t address;
    std::uint64_t value;
    std::uint32_t flags;
    std::uint32_t reserved;
};

enum class CounterAccess : std::uint8_t {
    Size8 = 0,
    Size4 = 1,
    Size2Offset0 = 2,
    Size2Offset1 = 3,
    Size1Offset0 = 4,
    Size1Offset1 = 5,
    Size1Offset2 = 6,
    Size1Offset3 = 7,
};

enum class CounterOperation : std::uint8_t {
    Store = 0,
    AtomicOr = 1,
    AtomicAndComplement = 2,
    AtomicXor = 3,
    AtomicAdd = 4,
};

struct WriteCounterCommand {
    CommandHeader header;
    std::uint32_t counter;
    CounterAccess access;
    CounterOperation operation;
    std::uint16_t reserved;
    std::uint64_t value;
};

struct WaitCommand {
    CommandHeader header;
    std::uint64_t address;
    std::uint64_t reference;
    std::uint64_t mask;
    std::uint32_t counter;
    std::uint8_t compare;
    CounterAccess access;
    std::uint16_t reserved;
};

struct WriteKernelEventQueueCommand {
    CommandHeader header;
    std::uint64_t equeue;
    std::uint64_t ident;
    std::uint64_t data;
    std::uint64_t userData;
};

struct WriteAddressFromCounterCommand {
    CommandHeader header;
    std::uint64_t address;
    std::uint32_t counter0;
    std::uint32_t counter1;
};

struct MarkerCommand {
    CommandHeader header;
};

inline bool ValidMapRange(std::uint64_t address, std::uint64_t size) {
    constexpr std::uint64_t pageMask = 0x3FFFu;
    return address != 0u && size != 0u && ((address | size) & pageMask) == 0u && address + size > address;
}

inline bool ValidAmmProtection(std::int32_t protection) {
    return (static_cast<std::uint32_t>(protection) & 0xFFFFFC0Cu) == 0u;
}

inline bool ValidMap(std::uint64_t address, std::uint64_t directOffset, std::uint64_t size, std::int32_t protection) {
    return ValidMapRange(address, size) && (directOffset & 0x3FFFu) == 0u && ValidAmmProtection(protection);
}

inline bool ValidRemap(std::uint64_t address, std::uint64_t source, std::uint64_t size, std::int32_t protection) {
    return ValidMapRange(address, size) && ValidMapRange(source, size) && ValidAmmProtection(protection);
}

inline bool ValidProtect(std::uint64_t address, std::uint64_t size, std::int32_t protection, std::int32_t mask) {
    return ValidMapRange(address, size) && ValidAmmProtection(protection) && ValidAmmProtection(mask);
}

inline std::optional<AmmMapCommand> EncodeAmmMap(Opcode opcode, std::uint64_t address, std::uint64_t directOffset, std::uint64_t size, std::int32_t type, std::int32_t protection) {
    if (!ValidMap(address, directOffset, size, protection)) return std::nullopt;
    return AmmMapCommand{{opcode, sizeof(AmmMapCommand)}, address, directOffset, size, type, protection};
}

inline std::optional<AmmUnmapCommand> EncodeAmmUnmap(std::uint64_t address, std::uint64_t size) {
    if (!ValidMapRange(address, size)) return std::nullopt;
    return AmmUnmapCommand{{Opcode::AmmUnmap, sizeof(AmmUnmapCommand)}, address, size};
}

inline std::optional<AmmRemapCommand> EncodeAmmRemap(Opcode opcode, std::uint64_t address, std::uint64_t source, std::uint64_t size, std::int32_t protection) {
    if (!ValidRemap(address, source, size, protection)) return std::nullopt;
    return AmmRemapCommand{{opcode, sizeof(AmmRemapCommand)}, address, source, size, protection, 0};
}

inline std::optional<AmmProtectCommand> EncodeAmmProtect(Opcode opcode, std::uint64_t address, std::uint64_t size, std::int32_t type, std::int32_t protection, std::int32_t mask) {
    if (!ValidProtect(address, size, protection, mask)) return std::nullopt;
    return AmmProtectCommand{{opcode, sizeof(AmmProtectCommand)}, address, size, type, protection, mask, 0};
}

}

extern "C" {
int AmmGiveDirectMemory_nid_no_patch(std::int64_t searchStart, std::int64_t searchEnd, std::size_t size, std::size_t alignment, int usage, std::int64_t* offset);
void AmmVirtualAddressRanges_nid_no_patch(std::uint64_t* start, std::uint64_t* end, std::uint64_t* multimapStart, std::uint64_t* multimapEnd);
bool AmmClaimRelease_nid_no_patch(std::int64_t start, std::size_t bytes, bool requireAllocated);
std::uint32_t AmmSubmit_nid_no_patch(void* base, std::uint32_t bytes, std::uint32_t* guestId = nullptr);
bool AmmSubmitted_nid_no_patch(std::uint32_t id);
}

#endif
