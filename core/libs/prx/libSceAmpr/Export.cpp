#include "prx/libc/include/Api.hpp"
#include "prx/libSceAmpr/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <ctime>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/SonyCrt.hpp"
#include "prx/libkernel/Apr/include/AprCommandBuffer.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libc/include/GuestHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>

static constexpr std::size_t MaxNopPayloadBytes = 60u;
static constexpr int SCE_KERNEL_ERROR_EFAULT = 0x8002000E;
static constexpr int SCE_KERNEL_ERROR_EINVAL = 0x80020016;
static constexpr int SCE_KERNEL_ERROR_EPERM = 0x80020001;
static constexpr int SCE_KERNEL_ERROR_ESRCH = 0x80020003;
static constexpr int SCE_KERNEL_ERROR_EBUSY = 0x80020010;
static constexpr int SCE_KERNEL_ERROR_ENOMEM = 0x8002000C;

namespace {

struct ErrnoGuard {
    int saved{errno};
    ~ErrnoGuard() { errno = saved; }
};

template <typename T>
bool CopyGuestIn(T& dst, const void* src) {
    const ErrnoGuard guard;
    return GuestCopyIn_nid_no_patch(&dst, src, sizeof(T));
}

template <typename T>
bool CopyGuestOut(void* dst, const T& src) {
    const ErrnoGuard guard;
    return GuestCopyOut_nid_no_patch(dst, &src, sizeof(T));
}

bool CopyGuestInBytes(void* dst, const void* src, std::size_t bytes) {
    const ErrnoGuard guard;
    return GuestCopyIn_nid_no_patch(dst, src, bytes);
}

bool CopyGuestOutBytes(void* dst, const void* src, std::size_t bytes) {
    const ErrnoGuard guard;
    return GuestCopyOut_nid_no_patch(dst, src, bytes);
}

bool CopyGuestCString(std::string& dst, const char* src, std::size_t maximum) {
    const ErrnoGuard guard;
    return CopyGuestString_nid_no_patch(src, maximum, dst) == 0;
}

}

static std::uint32_t RemainingCommandBytes(const Apr::CommandBufferObject& buffer) {
    if (buffer.offset > buffer.size) throw std::invalid_argument("AMPR: command buffer offset exceeds bound memory");
    return buffer.size - buffer.offset;
}

struct CommandMemory {
    std::uint8_t* base;
    std::uint32_t bytes;
};

struct ExpandedCommandBuffer {
    std::uint8_t* originalBase;
    std::uint32_t originalSize;
    CommandMemory allocation;
};

static std::mutex g_expandedCommandBuffersMutex;
static std::unordered_map<Apr::CommandBufferObject*, ExpandedCommandBuffer> g_expandedCommandBuffers;
static constexpr std::uint32_t MAX_EXPANDED_BUFFER_CAPACITY = 32u * 1024u * 1024u;
static constexpr std::uint32_t MIN_COMMAND_MEMORY_BYTES = 1024u;
static constexpr std::uint32_t MAX_SPARE_COMMAND_MEMORY_BYTES = 64u * 1024u;
static std::array<CommandMemory, 64> g_spareCommandMemory;
static std::size_t g_spareCommandMemoryCount = 0;

static CommandMemory TakeCommandMemory(std::uint32_t bytes) {
    for (std::size_t index = 0; index < g_spareCommandMemoryCount; ++index) {
        const auto spare = g_spareCommandMemory[index];
        if (spare.bytes < bytes) continue;
        g_spareCommandMemory[index] = g_spareCommandMemory[--g_spareCommandMemoryCount];
        return spare;
    }
    const auto capacity = bytes <= MAX_SPARE_COMMAND_MEMORY_BYTES ? std::max(std::bit_ceil(bytes), MIN_COMMAND_MEMORY_BYTES) : bytes;
    return {static_cast<std::uint8_t*>(GuestHeap::GuestHeapAllocate_nid_postfix(capacity)), capacity};
}

static void ReleaseCommandMemory(const CommandMemory& memory) {
    if (memory.bytes <= MAX_SPARE_COMMAND_MEMORY_BYTES && g_spareCommandMemoryCount < g_spareCommandMemory.size()) {
        g_spareCommandMemory[g_spareCommandMemoryCount++] = memory;
        return;
    }
    GuestHeap::GuestHeapFree_nid_postfix(memory.base);
}

class CommandMemoryGuard {
public:
    explicit CommandMemoryGuard(const CommandMemory& memory) : memory(memory) {}
    ~CommandMemoryGuard() {
        if (held) ReleaseCommandMemory(memory);
    }

    CommandMemoryGuard(const CommandMemoryGuard&) = delete;
    CommandMemoryGuard& operator=(const CommandMemoryGuard&) = delete;

    void Keep() { held = false; }

private:
    CommandMemory memory;
    bool held = true;
};

static int EnsureCommandCapacity(Apr::CommandBufferObject* buffer, std::uint32_t bytes) {
    Apr::CommandBufferObject local{};
    {
        const ErrnoGuard guard;
        if (!GuestCopyIn_nid_no_patch(&local, buffer, sizeof(local))) return SCE_KERNEL_ERROR_EFAULT;
    }
    RemainingCommandBytes(local);
    const std::uint64_t required = static_cast<std::uint64_t>(local.offset) + bytes;
    if (required <= local.size) return 0;
    if (required > MAX_EXPANDED_BUFFER_CAPACITY) return SCE_KERNEL_ERROR_EBUSY;
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    const std::uint64_t capacity = std::min<std::uint64_t>(
        MAX_EXPANDED_BUFFER_CAPACITY,
        std::max(static_cast<std::uint64_t>(local.size) * 2u, required + 256u));
    if (required > capacity) return SCE_KERNEL_ERROR_EBUSY;
    const auto newSize = static_cast<std::uint32_t>(capacity);
    const std::lock_guard lock(g_expandedCommandBuffersMutex);
    auto expanded = g_expandedCommandBuffers.find(buffer);
    if (expanded == g_expandedCommandBuffers.end()) {
        CommandMemory memory{};
        try {
            memory = TakeCommandMemory(newSize);
        } catch (const std::bad_alloc&) {
            return SCE_KERNEL_ERROR_ENOMEM;
        }
        if (!memory.base) return SCE_KERNEL_ERROR_ENOMEM;
        CommandMemoryGuard allocation(memory);
        if (local.offset != 0u) {
            const ErrnoGuard guard;
            if (!GuestCopyIn_nid_no_patch(memory.base, local.base, local.offset)) return SCE_KERNEL_ERROR_EFAULT;
        }
        const auto [inserted, created] = g_expandedCommandBuffers.emplace(
            buffer, ExpandedCommandBuffer{local.base, local.size, memory});
        if (!created) throw std::logic_error("AMPR: command buffer expansion state already exists");
        local.base = inserted->second.allocation.base;
        local.size = newSize;
        const ErrnoGuard guard;
        if (!GuestCopyOut_nid_no_patch(buffer, &local, sizeof(local))) {
            g_expandedCommandBuffers.erase(inserted);
            return SCE_KERNEL_ERROR_EFAULT;
        }
        allocation.Keep();
        return 0;
    }
    {
        const ErrnoGuard guard;
        if (!GuestWritable_nid_no_patch(buffer, sizeof(local))) return SCE_KERNEL_ERROR_EFAULT;
    }
    CommandMemory memory{};
    try {
        memory = TakeCommandMemory(newSize);
    } catch (const std::bad_alloc&) {
        return SCE_KERNEL_ERROR_ENOMEM;
    }
    if (!memory.base) return SCE_KERNEL_ERROR_ENOMEM;
    CommandMemoryGuard allocation(memory);
    if (local.offset != 0u) {
        std::memcpy(memory.base, expanded->second.allocation.base, local.offset);
    }
    local.base = memory.base;
    local.size = newSize;
    const ErrnoGuard guard;
    if (!GuestCopyOut_nid_no_patch(buffer, &local, sizeof(local))) return SCE_KERNEL_ERROR_EFAULT;
    allocation.Keep();
    ReleaseCommandMemory(std::exchange(expanded->second.allocation, memory));
    return 0;
}

static bool ReleaseExpandedCommandBuffer(Apr::CommandBufferObject* buffer) {
    const std::lock_guard lock(g_expandedCommandBuffersMutex);
    const auto expanded = g_expandedCommandBuffers.find(buffer);
    if (expanded == g_expandedCommandBuffers.end()) return false;
    Apr::CommandBufferObject local{};
    const ErrnoGuard guard;
    if (!GuestCopyIn_nid_no_patch(&local, buffer, sizeof(local))) return false;
    local.base = expanded->second.originalBase;
    local.size = expanded->second.originalSize;
    local.offset = 0;
    local.numCommands = 0;
    if (!GuestCopyOut_nid_no_patch(buffer, &local, sizeof(local))) return false;
    ReleaseCommandMemory(expanded->second.allocation);
    g_expandedCommandBuffers.erase(expanded);
    return true;
}

enum class OriginalBaseRelease {
    NotFound,
    Released,
    RestoreFailed,
};

static OriginalBaseRelease ReleaseExpandedCommandBufferByOriginalBase(const void* base) {
    if (!base) return OriginalBaseRelease::NotFound;
    const std::lock_guard lock(g_expandedCommandBuffersMutex);
    for (auto it = g_expandedCommandBuffers.begin(); it != g_expandedCommandBuffers.end(); ++it) {
        if (it->second.originalBase == base) {
            auto* oldBuffer = it->first;
            Apr::CommandBufferObject local{};
            if (CopyGuestIn(local, oldBuffer)) {
                local.base = it->second.originalBase;
                local.size = it->second.originalSize;
                local.offset = 0;
                local.numCommands = 0;
                if (!CopyGuestOut(oldBuffer, local)) return OriginalBaseRelease::RestoreFailed;
            }
            ReleaseCommandMemory(it->second.allocation);
            g_expandedCommandBuffers.erase(it);
            return OriginalBaseRelease::Released;
        }
    }
    return OriginalBaseRelease::NotFound;
}

static void* ResolveBufferBase(void* base) {
    if (!base) return nullptr;
    const std::lock_guard lock(g_expandedCommandBuffersMutex);
    for (const auto& [buffer, expanded] : g_expandedCommandBuffers) {
        if (expanded.originalBase == base) return expanded.allocation.base;
    }
    return base;
}

static void* OriginalBufferBase(const Apr::CommandBufferObject* buffer, void* base) {
    const std::lock_guard lock(g_expandedCommandBuffersMutex);
    const auto expanded = g_expandedCommandBuffers.find(const_cast<Apr::CommandBufferObject*>(buffer));
    if (expanded != g_expandedCommandBuffers.end() && expanded->second.allocation.base == base) return expanded->second.originalBase;
    return base;
}

static int Append(Apr::CommandBufferObject* buffer, const void* command, uint32_t bytes, std::uint16_t clearFlags = 0) {
    Apr::CommandBufferObject local{};
    {
        const ErrnoGuard guard;
        if (!GuestCopyIn_nid_no_patch(&local, buffer, sizeof(local))) return SCE_KERNEL_ERROR_EFAULT;
    }
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    const int capacity = EnsureCommandCapacity(buffer, bytes);
    if (capacity != 0) return capacity;
    const ErrnoGuard guard;
    if (!GuestCopyIn_nid_no_patch(&local, buffer, sizeof(local))) return SCE_KERNEL_ERROR_EFAULT;
    if (!GuestCopyOut_nid_no_patch(local.base + local.offset, command, bytes)) return SCE_KERNEL_ERROR_EFAULT;
    local.offset += bytes;
    ++local.numCommands;
    local.recording = static_cast<std::uint16_t>((local.recording | Apr::HostEncoded) & ~clearFlags);
    auto* const rawBuffer = reinterpret_cast<std::uint8_t*>(buffer);
    if (!GuestCopyOut_nid_no_patch(rawBuffer + offsetof(Apr::CommandBufferObject, offset), &local.offset, sizeof(local.offset)) ||
        !GuestCopyOut_nid_no_patch(rawBuffer + offsetof(Apr::CommandBufferObject, numCommands), &local.numCommands, sizeof(local.numCommands)) ||
        !GuestCopyOut_nid_no_patch(rawBuffer + offsetof(Apr::CommandBufferObject, recording), &local.recording, sizeof(local.recording))) {
        return SCE_KERNEL_ERROR_EFAULT;
    }
    return 0;
}

template<class TCommand>
static int AppendCommand(Apr::CommandBufferObject* buffer, Apr::Opcode opcode, TCommand command, std::uint16_t clearFlags = 0) {
    if (!buffer) return static_cast<int>(0x80020016);
    command.header = {opcode, sizeof(command)};
    return Append(buffer, &command, sizeof(command), clearFlags);
}

static bool ValidCounter(std::uint32_t counter) {
    return counter < 128u;
}

static bool ValidWriteAddress(volatile std::uint64_t* address) {
    return address && (reinterpret_cast<std::uintptr_t>(address) & 7u) == 0u;
}

static bool ValidWait(std::uint32_t compare, std::uint32_t flush) {
    return compare < 4u && flush < 2u;
}

static bool ValidWaitOnCounter_04_00(std::uint32_t access, std::uint32_t compare, std::uint32_t maskOperation, std::uint32_t flush) {
    return access < 8u && compare <= 6u && maskOperation < 2u && flush < 2u;
}

static bool ValidWriteCounter_04_00(std::uint32_t counter, std::uint32_t access, std::uint32_t operation) {
    return (counter & 0x80u) == 0u && access < 8u && operation < 5u;
}

static constexpr std::uint64_t MeasureInvalid = static_cast<std::uint32_t>(SCE_KERNEL_ERROR_EINVAL);

static bool ValidReadLength(std::uint64_t length) {
    return length != 0u && length <= 0x100000000ull;
}

static bool ValidReadOffset(std::uint64_t offset) {
    return offset < 0x10000000000ull;
}

static bool ValidRead(const void* destination, std::uint64_t length, std::uint64_t offset) {
    constexpr std::uint64_t userLimit = 0xF00000000000ull;
    const auto address = reinterpret_cast<std::uint64_t>(destination);
    return ValidReadLength(length) && address <= userLimit && length <= userLimit - address && ValidReadOffset(offset);
}

static std::uint32_t ReadFileBytes(std::uint64_t offset) {
    return offset < 0x100000000ull ? 20u : 24u;
}

static std::uint64_t NopBytes(std::uint32_t dwords) {
    return std::uint64_t{dwords} * 4u;
}

static bool UsableObject(Apr::CommandBufferObject* buffer) {
    Apr::CommandBufferObject local{};
    return CopyGuestIn(local, buffer) && GuestWritable_nid_no_patch(buffer, sizeof(local));
}

static void RequireWritableObject(Apr::CommandBufferObject* buffer, std::optional<GuestArena::HostWrite>& guard, const char* function) {
    if (UsableObject(buffer)) return;
    guard.emplace(buffer, sizeof(Apr::CommandBufferObject));
    if (!guard->Open() || !UsableObject(buffer)) GuestFault_nid_no_patch(function);
}

static int RequireRecordable(Apr::CommandBufferObject* buffer, std::optional<GuestArena::HostWrite>& guard, const char* function) {
    if (!buffer) GuestFault_nid_no_patch(function);
    Apr::CommandBufferObject local{};
    if (CopyGuestIn(local, buffer) && !local.base) return SCE_KERNEL_ERROR_EPERM;
    RequireWritableObject(buffer, guard, function);
    return 0;
}

static int AppendScatterRead(Apr::CommandBufferObject* buffer, Apr::Opcode opcode, const void* destination, std::uint64_t size, std::uint64_t offset, std::uint32_t bytes, const char* function) {
    std::optional<GuestArena::HostWrite> objectGuard;
    if (const int refused = RequireRecordable(buffer, objectGuard, function); refused != 0) return refused;
    Apr::CommandBufferObject local{};
    {
        const ErrnoGuard guard;
        if (!GuestCopyIn_nid_no_patch(&local, buffer, sizeof(local))) return SCE_KERNEL_ERROR_EFAULT;
    }
    if ((local.recording & Apr::ScatterGatherValid) == 0u) return SCE_KERNEL_ERROR_EINVAL;
    const auto address = reinterpret_cast<std::uint64_t>(destination);
    const Apr::CompactReadFileScatterCommand command{
        static_cast<std::uint32_t>(opcode) | static_cast<std::uint32_t>(address >> 32u) << 8u | (bytes == sizeof(command) ? Apr::CompactWideOffset : 0u),
        static_cast<std::uint32_t>(size - 1u), static_cast<std::uint32_t>(address),
        static_cast<std::uint32_t>(offset), static_cast<std::uint32_t>(offset >> 32u)};
    return Append(buffer, &command, bytes);
}

static void LoadConstructibleCommandBuffer(Apr::CommandBufferObject* buffer, Apr::CommandBufferObject& local, const char* function) {
    if (!CopyGuestIn(local, buffer) || !GuestWritable_nid_no_patch(buffer, sizeof(local))) GuestFault_nid_no_patch(function);
    if (ReleaseExpandedCommandBuffer(buffer) && !CopyGuestIn(local, buffer)) GuestFault_nid_no_patch(function);
}

static int AppendNopPacket(Apr::CommandBufferObject* buffer, std::uint32_t totalBytes, const void* packetBytes, std::uint32_t writeBytes) {
    Apr::CommandBufferObject local{};
    if (!CopyGuestIn(local, buffer)) return SCE_KERNEL_ERROR_EFAULT;
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    const int capacity = EnsureCommandCapacity(buffer, totalBytes);
    if (capacity != 0) return capacity;
    if (!CopyGuestIn(local, buffer)) return SCE_KERNEL_ERROR_EFAULT;
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    const auto baseAddress = reinterpret_cast<std::uintptr_t>(local.base);
    if (local.offset > std::numeric_limits<std::uintptr_t>::max() - baseAddress) return SCE_KERNEL_ERROR_EFAULT;
    auto* const destination = local.base + local.offset;
    auto* const rawBuffer = reinterpret_cast<std::uint8_t*>(buffer);
    {
        const ErrnoGuard guard;
        if (!GuestWritable_nid_no_patch(destination, writeBytes) ||
            !GuestWritable_nid_no_patch(rawBuffer + offsetof(Apr::CommandBufferObject, offset), sizeof(local.offset) + sizeof(local.numCommands))) {
            return SCE_KERNEL_ERROR_EFAULT;
        }
        if (!GuestCopyOut_nid_no_patch(destination, packetBytes, writeBytes)) return SCE_KERNEL_ERROR_EFAULT;
    }
    local.offset += totalBytes;
    ++local.numCommands;
    if (!CopyGuestOutBytes(rawBuffer + offsetof(Apr::CommandBufferObject, offset), &local.offset, sizeof(local.offset)) ||
        !CopyGuestOutBytes(rawBuffer + offsetof(Apr::CommandBufferObject, numCommands), &local.numCommands, sizeof(local.numCommands))) {
        return SCE_KERNEL_ERROR_EFAULT;
    }
    return 0;
}

static std::uint64_t MarkerBytesFromLength(std::size_t length) {
    return sizeof(Apr::MarkerCommand) + ((length + 8) & ~std::uint64_t{7});
}

static std::uint64_t MeasureMarker(const char* text) {
    if (!text) return static_cast<std::uint32_t>(SCE_KERNEL_ERROR_EINVAL);
    std::string staged;
    if (!CopyGuestCString(staged, text, MAX_EXPANDED_BUFFER_CAPACITY)) return MeasureInvalid;
    return MarkerBytesFromLength(staged.size());
}

static int AppendMarker(Apr::CommandBufferObject* buffer, Apr::Opcode opcode, const char* text, const char* function) {
    if (!text) return SCE_KERNEL_ERROR_EINVAL;
    if (!buffer) GuestFault_nid_no_patch(function);
    std::string staged;
    if (!CopyGuestCString(staged, text, MAX_EXPANDED_BUFFER_CAPACITY)) return SCE_KERNEL_ERROR_EFAULT;
    std::optional<GuestArena::HostWrite> objectGuard;
    if (const int refused = RequireRecordable(buffer, objectGuard, function); refused != 0) return refused;
    Apr::CommandBufferObject local{};
    {
        const ErrnoGuard guard;
        if (!GuestCopyIn_nid_no_patch(&local, buffer, sizeof(local))) return SCE_KERNEL_ERROR_EFAULT;
    }
    const std::uint64_t bytes = MarkerBytesFromLength(staged.size());
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    if (bytes > std::numeric_limits<std::uint32_t>::max()) return SCE_KERNEL_ERROR_EBUSY;
    const int capacity = EnsureCommandCapacity(buffer, static_cast<std::uint32_t>(bytes));
    if (capacity != 0) return capacity;
    const ErrnoGuard guard;
    if (!GuestCopyIn_nid_no_patch(&local, buffer, sizeof(local))) return SCE_KERNEL_ERROR_EFAULT;
    const Apr::MarkerCommand command{{opcode, static_cast<std::uint32_t>(bytes)}};
    std::string packet(static_cast<std::size_t>(bytes), '\0');
    std::memcpy(packet.data(), &command, sizeof(command));
    std::memcpy(packet.data() + sizeof(command), staged.c_str(), staged.size());
    if (!GuestCopyOut_nid_no_patch(local.base + local.offset, packet.data(), packet.size())) return SCE_KERNEL_ERROR_EFAULT;
    local.offset += static_cast<std::uint32_t>(bytes);
    ++local.numCommands;
    local.recording |= Apr::HostEncoded;
    return GuestCopyOut_nid_no_patch(buffer, &local, sizeof(local)) ? 0 : SCE_KERNEL_ERROR_EFAULT;
}

static int AppendPopMarker(Apr::CommandBufferObject* buffer, const char* function) {
    std::optional<GuestArena::HostWrite> objectGuard;
    if (const int refused = RequireRecordable(buffer, objectGuard, function); refused != 0) return refused;
    return AppendCommand(buffer, Apr::Opcode::PopMarker, Apr::MarkerCommand{});
}

static bool InMap(const Apr::CommandBufferObject* buffer) {
    if (!buffer) return false;
    Apr::CommandBufferObject local{};
    const ErrnoGuard guard;
    return GuestCopyIn_nid_no_patch(&local, buffer, sizeof(local)) && (local.recording & Apr::MapActive) != 0u;
}

using Apr::ValidMapRange;
using Apr::ValidMap;
using Apr::ValidAmmProtection;
using Apr::ValidRemap;
using Apr::ValidProtect;

static constexpr std::int64_t AmmMeasureInvalid = SCE_KERNEL_ERROR_EINVAL;

static int AppendAmm(Apr::CommandBufferObject* buffer, const void* command, std::uint32_t bytes) {
    return Append(buffer, command, bytes);
}

static int RecordAmmMap(Apr::CommandBufferObject* buffer, Apr::Opcode opcode, std::uint64_t address, std::uint64_t directOffset, std::uint64_t size, std::int32_t type, std::int32_t protection) {
    if (!buffer) return SCE_KERNEL_ERROR_EINVAL;
    Apr::CommandBufferObject local{};
    {
        const ErrnoGuard guard;
        if (!GuestCopyIn_nid_no_patch(&local, buffer, sizeof(local))) return SCE_KERNEL_ERROR_EFAULT;
    }
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    const auto command = Apr::EncodeAmmMap(opcode, address, directOffset, size, type, protection);
    if (!command) return SCE_KERNEL_ERROR_EINVAL;
    return AppendAmm(buffer, &*command, sizeof(*command));
}

static int RecordAmmRemap(Apr::CommandBufferObject* buffer, Apr::Opcode opcode, std::uint64_t address, std::uint64_t source, std::uint64_t size, std::int32_t protection) {
    if (!buffer) return SCE_KERNEL_ERROR_EINVAL;
    Apr::CommandBufferObject local{};
    {
        const ErrnoGuard guard;
        if (!GuestCopyIn_nid_no_patch(&local, buffer, sizeof(local))) return SCE_KERNEL_ERROR_EFAULT;
    }
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    const auto command = Apr::EncodeAmmRemap(opcode, address, source, size, protection);
    if (!command) return SCE_KERNEL_ERROR_EINVAL;
    return AppendAmm(buffer, &*command, sizeof(*command));
}

static int RecordAmmProtect(Apr::CommandBufferObject* buffer, Apr::Opcode opcode, std::uint64_t address, std::uint64_t size, std::int32_t type, std::int32_t protection, std::int32_t mask) {
    if (!buffer) return SCE_KERNEL_ERROR_EINVAL;
    Apr::CommandBufferObject local{};
    {
        const ErrnoGuard guard;
        if (!GuestCopyIn_nid_no_patch(&local, buffer, sizeof(local))) return SCE_KERNEL_ERROR_EFAULT;
    }
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    const auto command = Apr::EncodeAmmProtect(opcode, address, size, type, protection, mask);
    if (!command) return SCE_KERNEL_ERROR_EINVAL;
    return AppendAmm(buffer, &*command, sizeof(*command));
}

static constexpr std::int32_t PrtAllocationMask = 1019;

static int RecordPrt(Apr::CommandBufferObject* buffer, const void* command, std::uint32_t bytes) {
    if (!buffer) return SCE_KERNEL_ERROR_EINVAL;
    Apr::CommandBufferObject local{};
    {
        const ErrnoGuard guard;
        if (!GuestCopyIn_nid_no_patch(&local, buffer, sizeof(local))) return SCE_KERNEL_ERROR_EFAULT;
    }
    if (bytes > RemainingCommandBytes(local) && !local.base) return SCE_KERNEL_ERROR_EBUSY;
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    return Append(buffer, command, bytes);
}

static int RecordMapBegin(Apr::CommandBufferObject* buffer, Apr::Opcode opcode, std::uint64_t address, std::uint64_t directOffset, std::uint64_t size, std::int32_t type, std::int32_t protection, const char* function) {
    if (!buffer) GuestFault_nid_no_patch(function);
    Apr::CommandBufferObject local{};
    if (!CopyGuestIn(local, buffer)) GuestFault_nid_no_patch(function);
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    if (!ValidMap(address, directOffset, size, protection)) return SCE_KERNEL_ERROR_EINVAL;
    std::optional<GuestArena::HostWrite> objectGuard;
    RequireWritableObject(buffer, objectGuard, function);
    if (InMap(buffer)) return SCE_KERNEL_ERROR_EPERM;
    const int result = AppendCommand(buffer, opcode, Apr::AmmMapCommand{{}, address, directOffset, size, type, protection});
    if (result == 0) {
        const ErrnoGuard guard;
        if (!GuestCopyIn_nid_no_patch(&local, buffer, sizeof(local))) return SCE_KERNEL_ERROR_EFAULT;
        local.recording |= Apr::MapActive;
        if (!GuestCopyOut_nid_no_patch(buffer, &local, sizeof(local))) return SCE_KERNEL_ERROR_EFAULT;
    }
    return result;
}

static int RecordWriteKernelEventQueue(Apr::CommandBufferObject* buffer, std::uint64_t equeue, std::int32_t ident, std::uint64_t data, bool completion, const char* function) {
    if (!equeue) return SCE_KERNEL_ERROR_EINVAL;
    std::optional<GuestArena::HostWrite> objectGuard;
    if (const int refused = RequireRecordable(buffer, objectGuard, function); refused != 0) return refused;
    if (completion && InMap(buffer)) return SCE_KERNEL_ERROR_EPERM;
    return AppendCommand(buffer, Apr::Opcode::WriteKernelEventQueue, Apr::WriteKernelEventQueueCommand{{}, equeue, static_cast<std::uint64_t>(ident), data, 0});
}

static int RecordWriteAddressFromTimeCounter(Apr::CommandBufferObject* buffer, volatile std::uint64_t* address, bool completion, const char* function) {
    if (!ValidWriteAddress(address)) return SCE_KERNEL_ERROR_EINVAL;
    std::optional<GuestArena::HostWrite> objectGuard;
    if (const int refused = RequireRecordable(buffer, objectGuard, function); refused != 0) return refused;
    if (completion && InMap(buffer)) return SCE_KERNEL_ERROR_EPERM;
    return AppendCommand(buffer, Apr::Opcode::WriteAddressFromTimeCounter, Apr::WriteAddressFromCounterCommand{{}, reinterpret_cast<std::uint64_t>(address), 0, 0});
}

static int RecordWriteAddressFromCounter(Apr::CommandBufferObject* buffer, volatile std::uint64_t* address, std::uint8_t counter, bool completion, const char* function) {
    if (!ValidWriteAddress(address) || !ValidCounter(counter)) return SCE_KERNEL_ERROR_EINVAL;
    std::optional<GuestArena::HostWrite> objectGuard;
    if (const int refused = RequireRecordable(buffer, objectGuard, function); refused != 0) return refused;
    if (completion && InMap(buffer)) return SCE_KERNEL_ERROR_EPERM;
    return AppendCommand(buffer, Apr::Opcode::WriteAddressFromCounter, Apr::WriteAddressFromCounterCommand{{}, reinterpret_cast<std::uint64_t>(address), counter, 0});
}

static int RecordWriteAddressFromCounterPair(Apr::CommandBufferObject* buffer, volatile std::uint64_t* address, std::uint8_t counter, bool completion, const char* function) {
    if (!ValidWriteAddress(address) || (counter & 0x81u) != 0u) return SCE_KERNEL_ERROR_EINVAL;
    std::optional<GuestArena::HostWrite> objectGuard;
    if (const int refused = RequireRecordable(buffer, objectGuard, function); refused != 0) return refused;
    if (completion && InMap(buffer)) return SCE_KERNEL_ERROR_EPERM;
    return AppendCommand(buffer, Apr::Opcode::WriteAddressFromCounterPair, Apr::WriteAddressFromCounterCommand{{}, reinterpret_cast<std::uint64_t>(address), counter, counter + 1u});
}

static_assert(sizeof(AmmUsageStatsData) == 0x18);
static constexpr std::uint16_t AmmPageTablePoolEntries = 512;
static constexpr std::uint32_t AmmRingIdleFlags = 0x7;

extern "C" {

int APS5_VABI sceAmprCommandBufferWriteAddressOnCompletion(Apr::CommandBufferObject* buffer, volatile std::uint64_t* address, std::uint64_t value) {
    if (!ValidWriteAddress(address)) return SCE_KERNEL_ERROR_EINVAL;
    std::optional<GuestArena::HostWrite> objectGuard;
    if (const int refused = RequireRecordable(buffer, objectGuard, __func__); refused != 0) return refused;
    if (InMap(buffer)) return SCE_KERNEL_ERROR_EPERM;
    return AppendCommand(buffer, Apr::Opcode::WriteAddress, Apr::WriteAddressCommand{{}, reinterpret_cast<std::uint64_t>(address), value, 0, 0});
}

int APS5_VABI sceAmprCommandBufferWriteCounterOnCompletion(Apr::CommandBufferObject* buffer, std::uint8_t counter, std::uint32_t value) {
    if (!ValidCounter(counter)) return SCE_KERNEL_ERROR_EINVAL;
    std::optional<GuestArena::HostWrite> objectGuard;
    if (const int refused = RequireRecordable(buffer, objectGuard, __func__); refused != 0) return refused;
    if (InMap(buffer)) return SCE_KERNEL_ERROR_EPERM;
    return AppendCommand(buffer, Apr::Opcode::WriteCounter, Apr::WriteCounterCommand{{}, counter, Apr::CounterAccess::Size4, Apr::CounterOperation::Store, 0, value});
}

int APS5_VABI sceAmprCommandBufferWaitOnAddress(Apr::CommandBufferObject* buffer, volatile std::uint64_t* address, std::uint64_t reference, std::uint8_t compare, std::uint8_t flush) {
    if ((reinterpret_cast<std::uintptr_t>(address) & 7u) != 0u || !ValidWait(compare, flush)) return SCE_KERNEL_ERROR_EINVAL;
    std::optional<GuestArena::HostWrite> objectGuard;
    if (const int refused = RequireRecordable(buffer, objectGuard, __func__); refused != 0) return refused;
    return AppendCommand(buffer, Apr::Opcode::WaitOnAddress, Apr::WaitCommand{{}, reinterpret_cast<std::uint64_t>(address), reference, ~0ull, 0, compare});
}

int APS5_VABI sceAmprCommandBufferWaitOnCounter(Apr::CommandBufferObject* buffer, std::uint8_t counter, std::uint32_t reference, std::uint8_t compare, std::uint8_t flush) {
    if (!ValidCounter(counter) || !ValidWait(compare, flush)) return SCE_KERNEL_ERROR_EINVAL;
    std::optional<GuestArena::HostWrite> objectGuard;
    if (const int refused = RequireRecordable(buffer, objectGuard, __func__); refused != 0) return refused;
    return AppendCommand(buffer, Apr::Opcode::WaitOnCounter, Apr::WaitCommand{{}, 0, reference, ~0ull, counter, compare, Apr::CounterAccess::Size4, 0});
}

int APS5_VABI sceAmprCommandBufferWriteKernelEventQueueOnCompletion(Apr::CommandBufferObject* buffer, std::uint64_t equeue, std::int32_t ident, std::uint64_t data) {
    return RecordWriteKernelEventQueue(buffer, equeue, ident, data, true, __func__);
}

int APS5_VABI sceAmprCommandBufferWriteAddressFromTimeCounterOnCompletion(Apr::CommandBufferObject* buffer, volatile std::uint64_t* address) {
    return RecordWriteAddressFromTimeCounter(buffer, address, true, __func__);
}

int APS5_VABI sceAmprCommandBufferWriteAddressFromCounterOnCompletion(Apr::CommandBufferObject* buffer, volatile std::uint64_t* address, std::uint8_t counter) {
    return RecordWriteAddressFromCounter(buffer, address, counter, true, __func__);
}

int APS5_VABI sceAmprCommandBufferWriteAddressFromCounterPairOnCompletion(Apr::CommandBufferObject* buffer, volatile std::uint64_t* address, std::uint8_t counter) {
    return RecordWriteAddressFromCounterPair(buffer, address, counter, true, __func__);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeWriteAddressOnCompletion() { return sizeof(Apr::WriteAddressCommand); }
std::uint64_t APS5_VABI sceAmprMeasureCommandSizeWriteCounterOnCompletion() { return sizeof(Apr::WriteCounterCommand); }

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeWriteAddressFromTimeCounterOnCompletion(volatile std::uint64_t* address) {
    if (!ValidWriteAddress(address)) return MeasureInvalid;
    return sizeof(Apr::WriteAddressFromCounterCommand);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeWriteAddressFromCounterOnCompletion(volatile std::uint64_t* address, std::uint8_t counter) {
    (void)counter;
    if (!ValidWriteAddress(address)) return MeasureInvalid;
    return sizeof(Apr::WriteAddressFromCounterCommand);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeWriteAddressFromCounterPairOnCompletion(volatile std::uint64_t* address, std::uint8_t counter) {
    if (!ValidWriteAddress(address) || (counter & 1u) != 0u) return MeasureInvalid;
    return sizeof(Apr::WriteAddressFromCounterCommand);
}
std::uint64_t APS5_VABI sceAmprMeasureCommandSizeWaitOnAddress() { return sizeof(Apr::WaitCommand); }
std::uint64_t APS5_VABI sceAmprMeasureCommandSizeWaitOnCounter() { return sizeof(Apr::WaitCommand); }
std::uint64_t APS5_VABI sceAmprMeasureCommandSizeWriteKernelEventQueueOnCompletion() { return sizeof(Apr::WriteKernelEventQueueCommand); }

int APS5_VABI sceAmprAprCommandBufferConstructor(Apr::CommandBufferObject* buffer, uint64_t* gatherState, uint64_t* scatterState) {
    if (!buffer || !gatherState || !scatterState) return SCE_KERNEL_ERROR_EINVAL;
    Apr::CommandBufferObject local{};
    LoadConstructibleCommandBuffer(buffer, local, __func__);
    local.type = Apr::BufferType::Apr;
    local.recording &= static_cast<std::uint16_t>(~Apr::HostEncoded);
    if (!CopyGuestOut(buffer, local)) GuestFault_nid_no_patch(__func__);
    const std::uint64_t zero = 0;
    if (!CopyGuestOut(gatherState, zero) || !CopyGuestOut(scatterState, zero)) return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

int APS5_VABI sceAmprAprCommandBufferDestructor(Apr::CommandBufferObject* buffer, uint64_t* gatherState, uint64_t* scatterState) {
    if (buffer) ReleaseExpandedCommandBuffer(buffer);
    (void)gatherState;
    (void)scatterState;
    return 0;
}

int APS5_VABI sceAmprAprCommandBufferMapBegin(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t size, std::int32_t type, std::int32_t protection) {
    return RecordMapBegin(buffer, Apr::Opcode::AmmMap, address, 0, size, type, protection, __func__);
}

int APS5_VABI sceAmprAprCommandBufferMapDirectBegin(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t directOffset, std::uint64_t size, std::int32_t type, std::int32_t protection) {
    return RecordMapBegin(buffer, Apr::Opcode::AmmMapDirect, address, directOffset, size, type, protection, __func__);
}

int APS5_VABI sceAmprAprCommandBufferMapEnd(Apr::CommandBufferObject* buffer) {
    if (!buffer) return SCE_KERNEL_ERROR_EINVAL;
    Apr::CommandBufferObject local{};
    if (!CopyGuestIn(local, buffer)) GuestFault_nid_no_patch(__func__);
    if ((local.recording & Apr::MapActive) == 0u) return SCE_KERNEL_ERROR_EPERM;
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    if (!GuestWritable_nid_no_patch(buffer, sizeof(local))) GuestFault_nid_no_patch(__func__);
    return AppendCommand(buffer, Apr::Opcode::MapEnd, Apr::MapEndCommand{}, Apr::MapActive);
}

int APS5_VABI sceAmprAprCommandBufferReadFile(Apr::CommandBufferObject* buffer, uint64_t* gatherState, uint64_t* scatterState, uint32_t fileId, void* destination, uint64_t size, uint64_t offset) {
    (void)gatherState;
    (void)scatterState;
    if (!ValidRead(destination, size, offset)) return SCE_KERNEL_ERROR_EINVAL;
    if (!buffer) return SCE_KERNEL_ERROR_EINVAL;
    struct RestoreErrno {
        int saved = errno;
        ~RestoreErrno() { errno = saved; }
    } restoreErrno;
    const auto* function = __func__;
    const auto field = [buffer](std::size_t member) {
        return reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(buffer) + member);
    };
    const auto load = [&](auto& value, std::size_t member) {
        if (!GuestCopyIn_nid_no_patch(&value, field(member), sizeof(value))) GuestFault_nid_no_patch(function);
    };
    const auto store = [&](const auto& value, std::size_t member) {
        if (!GuestCopyOut_nid_no_patch(field(member), &value, sizeof(value))) GuestFault_nid_no_patch(function);
    };
    std::uintptr_t base;
    load(base, offsetof(Apr::CommandBufferObject, base));
    if (base == 0) return SCE_KERNEL_ERROR_EPERM;
    std::uint32_t current;
    std::uint32_t capacity;
    load(current, offsetof(Apr::CommandBufferObject, offset));
    load(capacity, offsetof(Apr::CommandBufferObject, size));
    const auto bytes = ReadFileBytes(offset);
    if (capacity < bytes || current > capacity - bytes) {
        std::uint32_t typeWord;
        load(typeWord, 0);
        if ((typeWord >> 16u & Apr::HostEncoded) == 0u) return SCE_KERNEL_ERROR_EBUSY;
        const int grown = EnsureCommandCapacity(buffer, bytes);
        if (grown != 0) return grown;
        load(base, offsetof(Apr::CommandBufferObject, base));
        load(current, offsetof(Apr::CommandBufferObject, offset));
        load(capacity, offsetof(Apr::CommandBufferObject, size));
    }
    std::uint32_t count;
    load(count, offsetof(Apr::CommandBufferObject, numCommands));
    if (count > 0x7ffffffeu) return SCE_KERNEL_ERROR_EINVAL;
    const auto address = reinterpret_cast<std::uintptr_t>(destination);
    const std::array<std::uint32_t, 6> command{
        (bytes == 20u ? 0x428u : 0x528u) | (static_cast<std::uint32_t>(offset) & 0x3ffffu) << 12u,
        static_cast<std::uint32_t>(size - 1u), fileId & 0x7fffffffu,
        static_cast<std::uint32_t>(address),
        (static_cast<std::uint32_t>(offset) & 0xfffc0000u) | static_cast<std::uint32_t>(address >> 32u),
        static_cast<std::uint32_t>(offset >> 32u)
    };
    if (!GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(base + current), command.data(), bytes)) GuestFault_nid_no_patch(function);
    load(count, offsetof(Apr::CommandBufferObject, numCommands));
    store(count + 1u, offsetof(Apr::CommandBufferObject, numCommands));
    store(current + bytes, offsetof(Apr::CommandBufferObject, offset));
    std::uint32_t flags;
    load(flags, 0);
    store(flags | 0x10000u, 0);
    return 0;
}

int APS5_VABI sceAmprAprCommandBufferReadFileGather(Apr::CommandBufferObject* buffer, std::uint64_t* mapState, std::uint64_t* scatterGatherState, std::uint64_t size, std::uint64_t offset) {
    (void)mapState;
    (void)scatterGatherState;
    if (!ValidReadLength(size) || !ValidReadOffset(offset)) return SCE_KERNEL_ERROR_EINVAL;
    if (!buffer) return SCE_KERNEL_ERROR_EINVAL;
    Apr::CommandBufferObject local{};
    if (!CopyGuestIn(local, buffer)) GuestFault_nid_no_patch(__func__);
    if ((local.recording & Apr::ScatterGatherValid) == 0u) return SCE_KERNEL_ERROR_EINVAL;
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    if (!GuestWritable_nid_no_patch(buffer, sizeof(local))) GuestFault_nid_no_patch(__func__);
    const std::uint32_t bytes = Apr::ReadFileGatherBytes(offset);
    const std::uint32_t offsetField = bytes == sizeof(Apr::CompactReadFileGatherCommand)
        ? static_cast<std::uint32_t>(offset >> 32u) << 8u
        : Apr::CompactInlineOffset | static_cast<std::uint32_t>(offset) << 8u;
    const Apr::CompactReadFileGatherCommand command{
        static_cast<std::uint32_t>(Apr::Opcode::CompactReadFileGather) | offsetField,
        static_cast<std::uint32_t>(size - 1u), static_cast<std::uint32_t>(offset)};
    return Append(buffer, &command, bytes);
}

int APS5_VABI sceAmprAprCommandBufferReadFileGatherScatter(Apr::CommandBufferObject* buffer, std::uint64_t* mapState, std::uint64_t* scatterGatherState, void* destination, std::uint64_t size, std::uint64_t offset) {
    (void)mapState;
    (void)scatterGatherState;
    if (!ValidRead(destination, size, offset)) return SCE_KERNEL_ERROR_EINVAL;
    return AppendScatterRead(buffer, Apr::Opcode::CompactReadFileGatherScatter, destination, size, offset, Apr::ReadFileGatherScatterBytes(offset), __func__);
}

int APS5_VABI sceAmprAprCommandBufferReadFileScatter(Apr::CommandBufferObject* buffer, std::uint64_t* mapState, std::uint64_t* scatterGatherState, void* destination, std::uint64_t size) {
    (void)mapState;
    (void)scatterGatherState;
    if (!ValidRead(destination, size, 0)) return SCE_KERNEL_ERROR_EINVAL;
    return AppendScatterRead(buffer, Apr::Opcode::CompactReadFileScatter, destination, size, 0, Apr::ReadFileScatterBytes, __func__);
}

int APS5_VABI sceAmprAprCommandBufferResetGatherScatterState(Apr::CommandBufferObject* buffer) {
    if (!buffer) return SCE_KERNEL_ERROR_EINVAL;
    Apr::CommandBufferObject local{};
    if (!CopyGuestIn(local, buffer)) GuestFault_nid_no_patch(__func__);
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    if (!GuestWritable_nid_no_patch(buffer, sizeof(local))) GuestFault_nid_no_patch(__func__);
    return AppendCommand(buffer, Apr::Opcode::ResetGatherScatterState, Apr::ResetGatherScatterStateCommand{}, Apr::ScatterGatherValid);
}

void* APS5_VABI sceAmprCommandBufferClearBuffer(Apr::CommandBufferObject* buffer) {
    if (!buffer) return nullptr;
    Apr::CommandBufferObject local{};
    if (!CopyGuestIn(local, buffer)) return nullptr;
    void* memory = local.base;
    if (ReleaseExpandedCommandBuffer(buffer)) {
        if (!CopyGuestIn(local, buffer)) return nullptr;
        memory = local.base;
    }
    local.base = nullptr;
    local.size = 0;
    local.offset = 0;
    local.numCommands = 0;
    local.recording &= static_cast<std::uint16_t>(~Apr::HostEncoded);
    if (!CopyGuestOut(buffer, local)) return nullptr;
    return memory;
}

int APS5_VABI sceAmprCommandBufferConstructMarker(Apr::CommandBufferObject* buffer, std::uint32_t type, const char* text, const std::uint32_t* color) {
    switch (type) {
        case 1: return AppendMarker(buffer, Apr::Opcode::SetMarker, text, __func__);
        case 2: return AppendMarker(buffer, Apr::Opcode::PushMarker, text, __func__);
        case 3: return AppendPopMarker(buffer, __func__);
        case 5: {
            if (!color) return SCE_KERNEL_ERROR_EINVAL;
            std::uint32_t stagedColor = 0;
            if (!CopyGuestIn(stagedColor, color)) return SCE_KERNEL_ERROR_EFAULT;
            return AppendMarker(buffer, Apr::Opcode::SetMarker, text, __func__);
        }
        case 6: {
            if (!color) return SCE_KERNEL_ERROR_EINVAL;
            std::uint32_t stagedColor = 0;
            if (!CopyGuestIn(stagedColor, color)) return SCE_KERNEL_ERROR_EFAULT;
            return AppendMarker(buffer, Apr::Opcode::PushMarker, text, __func__);
        }
        default: return SCE_KERNEL_ERROR_EINVAL;
    }
}

int APS5_VABI sceAmprCommandBufferConstructNop(Apr::CommandBufferObject* buffer, std::int16_t type, const void* payload, std::uint32_t payloadBytes, const std::uint32_t* word) {
    std::optional<GuestArena::HostWrite> objectGuard;
    RequireWritableObject(buffer, objectGuard, __func__);
    Apr::CommandBufferObject local{};
    if (!CopyGuestIn(local, buffer)) return SCE_KERNEL_ERROR_EFAULT;
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    if (payloadBytes > (word ? 56u : 60u)) return SCE_KERNEL_ERROR_EINVAL;
    if (payloadBytes != 0u && !payload) throw std::invalid_argument("sceAmprCommandBufferConstructNop: null payload");
    const std::uint32_t dwords = (payloadBytes + 3u) / 4u + (word ? 1u : 0u);
    const std::uint32_t header = Apr::NopHeader(dwords, static_cast<std::uint32_t>(type));
    const auto totalBytes = static_cast<std::uint32_t>(NopBytes(Apr::NopDwords(header)));
    std::array<std::uint8_t, sizeof(std::uint32_t) + MaxNopPayloadBytes> packet{};
    std::memcpy(packet.data(), &header, sizeof(header));
    std::size_t cursor = sizeof(header);
    if (word) {
        std::uint32_t stagedWord = 0;
        if (!CopyGuestIn(stagedWord, word)) return SCE_KERNEL_ERROR_EFAULT;
        std::memcpy(packet.data() + cursor, &stagedWord, sizeof(stagedWord));
        cursor += sizeof(stagedWord);
    }
    if (payloadBytes != 0u && !CopyGuestInBytes(packet.data() + cursor, payload, payloadBytes)) return SCE_KERNEL_ERROR_EFAULT;
    return AppendNopPacket(buffer, totalBytes, packet.data(), totalBytes);
}

int APS5_VABI sceAmprCommandBufferConstructor(Apr::CommandBufferObject* buffer) {
    if (!buffer) return SCE_KERNEL_ERROR_EINVAL;
    ReleaseExpandedCommandBuffer(buffer);
    const Apr::CommandBufferObject fresh{Apr::BufferType::Generic, 0, 0, 0, 0, nullptr};
    if (!CopyGuestOut(buffer, fresh)) return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

int APS5_VABI sceAmprCommandBufferDestructor(Apr::CommandBufferObject* buffer) {
    if (buffer) ReleaseExpandedCommandBuffer(buffer);
    return 0;
}

void* APS5_VABI sceAmprCommandBufferGetBufferBaseAddress(const Apr::CommandBufferObject* buffer) {
    if (!buffer) return nullptr;
    Apr::CommandBufferObject local{};
    return CopyGuestIn(local, buffer) ? OriginalBufferBase(buffer, local.base) : nullptr;
}

uint32_t APS5_VABI sceAmprCommandBufferGetCurrentOffset(const Apr::CommandBufferObject* buffer) {
    if (!buffer) return 0;
    Apr::CommandBufferObject local{};
    return CopyGuestIn(local, buffer) ? local.offset : 0;
}

uint32_t APS5_VABI sceAmprCommandBufferGetNumCommands(const Apr::CommandBufferObject* buffer) {
    if (!buffer) return 0;
    Apr::CommandBufferObject local{};
    return CopyGuestIn(local, buffer) ? local.numCommands : 0;
}

uint32_t APS5_VABI sceAmprCommandBufferGetSize(const Apr::CommandBufferObject* buffer) {
    if (!buffer) return 0;
    Apr::CommandBufferObject local{};
    return CopyGuestIn(local, buffer) ? local.size : 0;
}

uint32_t APS5_VABI sceAmprCommandBufferGetType(const Apr::CommandBufferObject* buffer) {
    if (!buffer) return 0;
    Apr::CommandBufferObject local{};
    return CopyGuestIn(local, buffer) ? static_cast<uint32_t>(local.type) : 0;
}

int APS5_VABI sceAmprCommandBufferNop(Apr::CommandBufferObject* buffer, std::uint32_t dwords) {
    std::optional<GuestArena::HostWrite> objectGuard;
    RequireWritableObject(buffer, objectGuard, __func__);
    Apr::CommandBufferObject local{};
    if (!CopyGuestIn(local, buffer)) return SCE_KERNEL_ERROR_EFAULT;
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    if (dwords == 0u || dwords > 16u) return SCE_KERNEL_ERROR_EINVAL;
    const std::uint32_t header = Apr::NopHeader(dwords - 1u);
    return AppendNopPacket(buffer, static_cast<std::uint32_t>(NopBytes(Apr::NopDwords(header))), &header, sizeof(header));
}

int APS5_VABI sceAmprCommandBufferNopWithData(Apr::CommandBufferObject* buffer, std::uint32_t dwords, const std::uint32_t* data) {
    std::optional<GuestArena::HostWrite> objectGuard;
    RequireWritableObject(buffer, objectGuard, __func__);
    Apr::CommandBufferObject local{};
    if (!CopyGuestIn(local, buffer)) return SCE_KERNEL_ERROR_EFAULT;
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    if (dwords > 15u) return SCE_KERNEL_ERROR_EINVAL;
    const std::uint32_t header = Apr::NopHeader(dwords);
    const auto totalBytes = static_cast<std::uint32_t>(NopBytes(Apr::NopDwords(header)));
    if (!data || dwords == 0u) return AppendNopPacket(buffer, totalBytes, &header, sizeof(header));
    std::array<std::uint8_t, sizeof(std::uint32_t) + MaxNopPayloadBytes> packet{};
    std::memcpy(packet.data(), &header, sizeof(header));
    if (!CopyGuestInBytes(packet.data() + sizeof(header), data, static_cast<std::size_t>(dwords) * sizeof(std::uint32_t))) return SCE_KERNEL_ERROR_EFAULT;
    return AppendNopPacket(buffer, totalBytes, packet.data(), totalBytes);
}

int APS5_VABI sceAmprCommandBufferPopMarker(Apr::CommandBufferObject* buffer) {
    return AppendPopMarker(buffer, __func__);
}

int APS5_VABI sceAmprCommandBufferPushMarker(Apr::CommandBufferObject* buffer, const char* text) {
    return AppendMarker(buffer, Apr::Opcode::PushMarker, text, __func__);
}

int APS5_VABI sceAmprCommandBufferPushMarkerWithColor(Apr::CommandBufferObject* buffer, const char* text, std::uint32_t color) {
    (void)color;
    return AppendMarker(buffer, Apr::Opcode::PushMarker, text, __func__);
}

int APS5_VABI sceAmprCommandBufferReset(Apr::CommandBufferObject* buffer) {
    if (!buffer) return SCE_KERNEL_ERROR_EINVAL;
    Apr::CommandBufferObject localBuffer{};
    if (!CopyGuestIn(localBuffer, buffer)) return SCE_KERNEL_ERROR_EFAULT;
    localBuffer.offset = 0;
    localBuffer.numCommands = 0;
    localBuffer.recording &= static_cast<std::uint16_t>(~Apr::HostEncoded);
    if (!CopyGuestOutBytes(&buffer->recording, &localBuffer.recording, sizeof(std::uint16_t) + sizeof(std::uint32_t) * 2)) return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

int APS5_VABI sceAmprCommandBufferSetBuffer(Apr::CommandBufferObject* buffer, void* memory, uint32_t size) {
    if (!buffer) return SCE_KERNEL_ERROR_EINVAL;
    Apr::CommandBufferObject local{};
    if (!CopyGuestIn(local, buffer)) return SCE_KERNEL_ERROR_EFAULT;
    ReleaseExpandedCommandBuffer(buffer);
    if (!CopyGuestIn(local, buffer)) return SCE_KERNEL_ERROR_EFAULT;
    if (ReleaseExpandedCommandBufferByOriginalBase(memory) == OriginalBaseRelease::RestoreFailed) {
        return SCE_KERNEL_ERROR_EFAULT;
    }
    local.base = static_cast<uint8_t*>(memory);
    local.size = size;
    local.offset = 0;
    local.numCommands = 0;
    local.recording &= static_cast<std::uint16_t>(~Apr::HostEncoded);
    if (!CopyGuestOut(buffer, local)) return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

int APS5_VABI sceAmprCommandBufferSetMarker(Apr::CommandBufferObject* buffer, const char* text) {
    return AppendMarker(buffer, Apr::Opcode::SetMarker, text, __func__);
}

int APS5_VABI sceAmprCommandBufferSetMarkerWithColor(Apr::CommandBufferObject* buffer, const char* text, const std::uint32_t* color) {
    if (!color) return SCE_KERNEL_ERROR_EINVAL;
    std::uint32_t stagedColor = 0;
    if (!CopyGuestIn(stagedColor, color)) return SCE_KERNEL_ERROR_EFAULT;
    return AppendMarker(buffer, Apr::Opcode::SetMarker, text, __func__);
}

int APS5_VABI sceAmprCommandBufferWaitOnAddress_04_00(Apr::CommandBufferObject* buffer, volatile std::uint64_t* address, std::uint64_t reference, std::uint8_t compare, std::uint8_t flush) {
    if (!ValidWriteAddress(address) || compare > 6u || flush > 1u) return SCE_KERNEL_ERROR_EINVAL;
    std::optional<GuestArena::HostWrite> objectGuard;
    if (const int refused = RequireRecordable(buffer, objectGuard, __func__); refused != 0) return refused;
    return AppendCommand(buffer, Apr::Opcode::WaitOnAddress, Apr::WaitCommand{{}, reinterpret_cast<std::uint64_t>(address), reference, ~0ull, 0, compare});
}

int APS5_VABI sceAmprCommandBufferWaitOnCounter_04_00(Apr::CommandBufferObject* buffer, std::uint8_t counter, std::uint8_t access, std::uint64_t reference, std::uint8_t compare, std::uint8_t maskOperation, std::uint64_t mask, std::uint8_t flush) {
    if (!ValidWaitOnCounter_04_00(access, compare, maskOperation, flush)) return SCE_KERNEL_ERROR_EINVAL;
    std::optional<GuestArena::HostWrite> objectGuard;
    if (const int refused = RequireRecordable(buffer, objectGuard, __func__); refused != 0) return refused;
    const std::uint64_t applied = maskOperation ? mask : ~0ull;
    return AppendCommand(buffer, Apr::Opcode::WaitOnCounter, Apr::WaitCommand{{}, 0, reference, applied, counter, compare, static_cast<Apr::CounterAccess>(access), 0});
}

int APS5_VABI sceAmprCommandBufferWriteAddressFromCounterPair_04_00(Apr::CommandBufferObject* buffer, volatile std::uint64_t* address, std::uint8_t counter, std::uint64_t atStart) {
    return RecordWriteAddressFromCounterPair(buffer, address, counter, atStart == 0u, __func__);
}

int APS5_VABI sceAmprCommandBufferWriteAddressFromCounter_04_00(Apr::CommandBufferObject* buffer, volatile std::uint64_t* address, std::uint8_t counter, std::uint64_t atStart) {
    return RecordWriteAddressFromCounter(buffer, address, counter, atStart == 0u, __func__);
}

int APS5_VABI sceAmprCommandBufferWriteAddressFromTimeCounter_04_00(Apr::CommandBufferObject* buffer, volatile std::uint64_t* address, std::uint64_t atStart) {
    return RecordWriteAddressFromTimeCounter(buffer, address, atStart == 0u, __func__);
}

int APS5_VABI sceAmprCommandBufferWriteAddress_04_00(Apr::CommandBufferObject* buffer, uint64_t* address, uint64_t value, uint32_t atStart) {
    if (!buffer) return SCE_KERNEL_ERROR_EINVAL;
    if ((reinterpret_cast<std::uintptr_t>(address) & 7u) != 0u) return SCE_KERNEL_ERROR_EINVAL;
    if (atStart == 0u && InMap(buffer)) return SCE_KERNEL_ERROR_EPERM;
    Apr::WriteAddressCommand command{};
    command.header = {Apr::Opcode::WriteAddress, sizeof(command)};
    command.address = reinterpret_cast<uint64_t>(address);
    command.value = value;
    return Append(buffer, &command, sizeof(command));
}

int APS5_VABI sceAmprCommandBufferWriteCounter_04_00(Apr::CommandBufferObject* buffer, std::uint8_t counter, std::uint8_t access, std::uint64_t value, std::uint8_t operation, std::uint8_t atStart) {
    if (!ValidWriteCounter_04_00(counter, access, operation)) return SCE_KERNEL_ERROR_EINVAL;
    std::optional<GuestArena::HostWrite> objectGuard;
    if (const int refused = RequireRecordable(buffer, objectGuard, __func__); refused != 0) return refused;
    if (atStart == 0u && InMap(buffer)) return SCE_KERNEL_ERROR_EPERM;
    return AppendCommand(buffer, Apr::Opcode::WriteCounter, Apr::WriteCounterCommand{{}, counter, static_cast<Apr::CounterAccess>(access), static_cast<Apr::CounterOperation>(operation), 0, value});
}

int APS5_VABI sceAmprCommandBufferWriteKernelEventQueue_04_00(Apr::CommandBufferObject* buffer, std::uint64_t equeue, std::int32_t ident, std::uint64_t data, std::uint64_t atStart) {
    return RecordWriteKernelEventQueue(buffer, equeue, ident, data, atStart == 0u, __func__);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeMapBegin(std::uint64_t address, std::uint64_t size, std::uint32_t type, std::uint32_t protection) {
    (void)type;
    if (!ValidMap(address, 0, size, static_cast<std::int32_t>(protection))) return MeasureInvalid;
    return sizeof(Apr::AmmMapCommand);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeMapDirectBegin(std::uint64_t address, std::uint64_t directOffset, std::uint64_t size, std::uint32_t type, std::uint32_t protection) {
    (void)type;
    if (!ValidMap(address, directOffset, size, static_cast<std::int32_t>(protection))) return MeasureInvalid;
    return sizeof(Apr::AmmMapCommand);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeMapEnd() {
    return sizeof(Apr::MapEndCommand);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeNop(std::uint32_t dwords) {
    if (dwords == 0u || dwords > 16u) return MeasureInvalid;
    return NopBytes(dwords);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeNopWithData(std::uint32_t dwords) {
    if (dwords == 0u || dwords > 16u) return MeasureInvalid;
    return NopBytes(dwords);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizePopMarker() {
    return sizeof(Apr::MarkerCommand);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizePushMarker(const char* text) {
    return MeasureMarker(text);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizePushMarkerWithColor(const char* text, std::uint32_t color) {
    (void)color;
    return MeasureMarker(text);
}

uint32_t APS5_VABI sceAmprMeasureCommandSizeReadFile(std::uint32_t fileId, const void* destination, std::uint64_t size, std::uint64_t offset) {
    (void)fileId;
    if (!ValidRead(destination, size, offset)) return static_cast<std::uint32_t>(SCE_KERNEL_ERROR_EINVAL);
    return ReadFileBytes(offset);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeReadFileGather(std::uint64_t size, std::uint64_t offset) {
    if (size == 0u || size > 0xFFFFFFFFull || !ValidReadOffset(offset)) return MeasureInvalid;
    return Apr::ReadFileGatherBytes(offset);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeReadFileGatherScatter(void* destination, std::uint64_t size, std::uint64_t offset) {
    if (!ValidRead(destination, size, offset)) return MeasureInvalid;
    return Apr::ReadFileGatherScatterBytes(offset);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeReadFileScatter(void* destination, std::uint64_t size) {
    if (!ValidRead(destination, size, 0)) return MeasureInvalid;
    return Apr::ReadFileScatterBytes;
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeResetGatherScatterState() {
    return sizeof(Apr::ResetGatherScatterStateCommand);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeSetMarker(const char* text) {
    return MeasureMarker(text);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeSetMarkerWithColor(const char* text, std::uint32_t color) {
    (void)color;
    return MeasureMarker(text);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeWaitOnAddress_04_00(volatile std::uint64_t* address, std::uint64_t, std::uint8_t compare, std::uint8_t flush) {
    if (!ValidWriteAddress(address) || compare > 6u || flush > 1u) return MeasureInvalid;
    return sizeof(Apr::WaitCommand);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeWaitOnCounter_04_00(std::uint8_t, std::uint8_t access, std::uint64_t, std::uint8_t compare, std::uint8_t maskOperation, std::uint64_t, std::uint8_t flush) {
    if (!ValidWaitOnCounter_04_00(access, compare, maskOperation, flush)) return MeasureInvalid;
    return sizeof(Apr::WaitCommand);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeWriteAddressFromCounterPair_04_00(volatile std::uint64_t* address, std::uint8_t counter) {
    if (!ValidWriteAddress(address) || (counter & 1u) != 0u) return MeasureInvalid;
    return sizeof(Apr::WriteAddressFromCounterCommand);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeWriteAddressFromCounter_04_00(volatile std::uint64_t* address, std::uint8_t counter) {
    (void)counter;
    if (!ValidWriteAddress(address)) return MeasureInvalid;
    return sizeof(Apr::WriteAddressFromCounterCommand);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeWriteAddressFromTimeCounter_04_00(volatile std::uint64_t* address) {
    if (!ValidWriteAddress(address)) return MeasureInvalid;
    return sizeof(Apr::WriteAddressFromCounterCommand);
}

uint32_t APS5_VABI sceAmprMeasureCommandSizeWriteAddress_04_00(void) {
    return sizeof(Apr::WriteAddressCommand);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeWriteCounter_04_00(std::uint8_t counter, std::uint8_t access, std::uint64_t, std::uint8_t operation) {
    if (!ValidWriteCounter_04_00(counter, access, operation)) return MeasureInvalid;
    return sizeof(Apr::WriteCounterCommand);
}

std::uint64_t APS5_VABI sceAmprMeasureCommandSizeWriteKernelEventQueue_04_00(std::uint64_t, std::int32_t, std::uint64_t) {
    return sizeof(Apr::WriteKernelEventQueueCommand);
}

int APS5_VABI sceAmprAmmCommandBufferConstructor(Apr::CommandBufferObject* buffer) {
    if (!buffer) return SCE_KERNEL_ERROR_EINVAL;
    Apr::CommandBufferObject local{};
    LoadConstructibleCommandBuffer(buffer, local, __func__);
    local.recording &= static_cast<std::uint16_t>(~Apr::HostEncoded);
    if (!CopyGuestOut(buffer, local)) GuestFault_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAmprAmmCommandBufferDestructor(Apr::CommandBufferObject* buffer) {
    if (buffer) ReleaseExpandedCommandBuffer(buffer);
    return 0;
}

int APS5_VABI sceAmprAmmCommandBufferMap(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t size, std::int32_t type, std::int32_t protection) {
    return RecordAmmMap(buffer, Apr::Opcode::AmmMap, address, 0, size, type, protection);
}

int APS5_VABI sceAmprAmmCommandBufferMapWithGpuMaskId(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t size, std::int32_t type, std::int32_t protection, std::uint8_t gpuMaskId) {
    (void)gpuMaskId;
    return RecordAmmMap(buffer, Apr::Opcode::AmmMap, address, 0, size, type, protection);
}

int APS5_VABI sceAmprAmmCommandBufferMapDirect(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t directOffset, std::uint64_t size, std::int32_t type, std::int32_t protection) {
    return RecordAmmMap(buffer, Apr::Opcode::AmmMapDirect, address, directOffset, size, type, protection);
}

int APS5_VABI sceAmprAmmCommandBufferMapDirectWithGpuMaskId(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t directOffset, std::uint64_t size, std::int32_t type, std::int32_t protection, std::uint8_t gpuMaskId) {
    (void)gpuMaskId;
    return RecordAmmMap(buffer, Apr::Opcode::AmmMapDirect, address, directOffset, size, type, protection);
}

int APS5_VABI sceAmprAmmCommandBufferUnmap(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t size) {
    if (!buffer) return SCE_KERNEL_ERROR_EINVAL;
    Apr::CommandBufferObject local{};
    if (!CopyGuestIn(local, buffer)) GuestFault_nid_no_patch(__func__);
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    const auto command = Apr::EncodeAmmUnmap(address, size);
    if (!command) return SCE_KERNEL_ERROR_EINVAL;
    if (!GuestWritable_nid_no_patch(buffer, sizeof(local))) GuestFault_nid_no_patch(__func__);
    return AppendAmm(buffer, &*command, sizeof(*command));
}

std::int64_t APS5_VABI sceAmprAmmMeasureAmmCommandSizeMap(std::uint64_t address, std::uint64_t size, std::int32_t type, std::int32_t protection) {
    (void)type;
    return ValidMap(address, 0, size, protection) ? std::int64_t{sizeof(Apr::AmmMapCommand)} : AmmMeasureInvalid;
}

std::int64_t APS5_VABI sceAmprAmmMeasureAmmCommandSizeMapWithGpuMaskId(std::uint64_t address, std::uint64_t size, std::int32_t type, std::int32_t protection, std::uint8_t gpuMaskId) {
    (void)gpuMaskId;
    return sceAmprAmmMeasureAmmCommandSizeMap(address, size, type, protection);
}

std::int64_t APS5_VABI sceAmprAmmMeasureAmmCommandSizeMapDirect(std::uint64_t address, std::uint64_t directOffset, std::uint64_t size, std::int32_t type, std::int32_t protection) {
    (void)type;
    return ValidMap(address, directOffset, size, protection) ? std::int64_t{sizeof(Apr::AmmMapCommand)} : AmmMeasureInvalid;
}

std::int64_t APS5_VABI sceAmprAmmMeasureAmmCommandSizeMapDirectWithGpuMaskId(std::uint64_t address, std::uint64_t directOffset, std::uint64_t size, std::int32_t type, std::int32_t protection, std::uint8_t gpuMaskId) {
    (void)gpuMaskId;
    return sceAmprAmmMeasureAmmCommandSizeMapDirect(address, directOffset, size, type, protection);
}

std::int64_t APS5_VABI sceAmprAmmMeasureAmmCommandSizeUnmap(std::uint64_t address, std::uint64_t size) {
    return ValidMapRange(address, size) ? std::int64_t{sizeof(Apr::AmmUnmapCommand)} : AmmMeasureInvalid;
}

int APS5_VABI sceAmprAmmCommandBufferRemap(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t source, std::uint64_t size, std::int32_t protection) {
    return RecordAmmRemap(buffer, Apr::Opcode::AmmRemap, address, source, size, protection);
}

int APS5_VABI sceAmprAmmCommandBufferRemapWithGpuMaskId(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t source, std::uint64_t size, std::int32_t protection, std::uint8_t gpuMaskId) {
    (void)gpuMaskId;
    return RecordAmmRemap(buffer, Apr::Opcode::AmmRemap, address, source, size, protection);
}

int APS5_VABI sceAmprAmmCommandBufferMultiMap(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t alias, std::uint64_t size, std::int32_t protection) {
    return RecordAmmRemap(buffer, Apr::Opcode::AmmMultiMap, address, alias, size, protection);
}

int APS5_VABI sceAmprAmmCommandBufferMultiMapWithGpuMaskId(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t alias, std::uint64_t size, std::int32_t protection, std::uint8_t gpuMaskId) {
    (void)gpuMaskId;
    return RecordAmmRemap(buffer, Apr::Opcode::AmmMultiMap, address, alias, size, protection);
}

int APS5_VABI sceAmprAmmCommandBufferModifyProtect(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t size, std::int32_t protection, std::int32_t mask) {
    return RecordAmmProtect(buffer, Apr::Opcode::AmmModifyProtect, address, size, 0, protection, mask);
}

int APS5_VABI sceAmprAmmCommandBufferModifyProtectWithGpuMaskId(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t size, std::int32_t protection, std::int32_t mask, std::uint8_t gpuMaskId) {
    (void)gpuMaskId;
    return RecordAmmProtect(buffer, Apr::Opcode::AmmModifyProtect, address, size, 0, protection, mask);
}

int APS5_VABI sceAmprAmmCommandBufferModifyMtypeProtect(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t size, std::int32_t type, std::int32_t protection, std::int32_t mask) {
    return RecordAmmProtect(buffer, Apr::Opcode::AmmModifyMtypeProtect, address, size, type, protection, mask);
}

int APS5_VABI sceAmprAmmCommandBufferModifyMtypeProtectWithGpuMaskId(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t size, std::int32_t type, std::int32_t protection, std::int32_t mask, std::uint8_t gpuMaskId) {
    (void)gpuMaskId;
    return RecordAmmProtect(buffer, Apr::Opcode::AmmModifyMtypeProtect, address, size, type, protection, mask);
}

std::int64_t APS5_VABI sceAmprAmmMeasureAmmCommandSizeRemap(std::uint64_t address, std::uint64_t source, std::uint64_t size, std::int32_t protection) {
    return ValidRemap(address, source, size, protection) ? std::int64_t{sizeof(Apr::AmmRemapCommand)} : AmmMeasureInvalid;
}

std::int64_t APS5_VABI sceAmprAmmMeasureAmmCommandSizeRemapWithGpuMaskId(std::uint64_t address, std::uint64_t source, std::uint64_t size, std::int32_t protection, std::uint8_t gpuMaskId) {
    (void)gpuMaskId;
    return sceAmprAmmMeasureAmmCommandSizeRemap(address, source, size, protection);
}

std::int64_t APS5_VABI sceAmprAmmMeasureAmmCommandSizeMultiMap(std::uint64_t address, std::uint64_t alias, std::uint64_t size, std::int32_t protection) {
    return ValidRemap(address, alias, size, protection) ? std::int64_t{sizeof(Apr::AmmRemapCommand)} : AmmMeasureInvalid;
}

std::int64_t APS5_VABI sceAmprAmmMeasureAmmCommandSizeMultiMapWithGpuMaskId(std::uint64_t address, std::uint64_t alias, std::uint64_t size, std::int32_t protection, std::uint8_t gpuMaskId) {
    (void)gpuMaskId;
    return sceAmprAmmMeasureAmmCommandSizeMultiMap(address, alias, size, protection);
}

std::int64_t APS5_VABI sceAmprAmmMeasureAmmCommandSizeModifyProtect(std::uint64_t address, std::uint64_t size, std::int32_t protection, std::int32_t mask) {
    return ValidProtect(address, size, protection, mask) ? std::int64_t{sizeof(Apr::AmmProtectCommand)} : AmmMeasureInvalid;
}

std::int64_t APS5_VABI sceAmprAmmMeasureAmmCommandSizeModifyProtectWithGpuMaskId(std::uint64_t address, std::uint64_t size, std::int32_t protection, std::int32_t mask, std::uint8_t gpuMaskId) {
    (void)gpuMaskId;
    return sceAmprAmmMeasureAmmCommandSizeModifyProtect(address, size, protection, mask);
}

std::int64_t APS5_VABI sceAmprAmmMeasureAmmCommandSizeModifyMtypeProtect(std::uint64_t address, std::uint64_t size, std::int32_t type, std::int32_t protection, std::int32_t mask) {
    (void)type;
    return ValidProtect(address, size, protection, mask) ? std::int64_t{sizeof(Apr::AmmProtectCommand)} : AmmMeasureInvalid;
}

std::int64_t APS5_VABI sceAmprAmmMeasureAmmCommandSizeModifyMtypeProtectWithGpuMaskId(std::uint64_t address, std::uint64_t size, std::int32_t type, std::int32_t protection, std::int32_t mask, std::uint8_t gpuMaskId) {
    (void)gpuMaskId;
    return sceAmprAmmMeasureAmmCommandSizeModifyMtypeProtect(address, size, type, protection, mask);
}

int APS5_VABI sceAmprAmmCommandBufferMapAsPrt(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t size) {
    if (!buffer) return SCE_KERNEL_ERROR_EINVAL;
    if (!ValidMapRange(address, size)) return SCE_KERNEL_ERROR_EINVAL;
    const Apr::AmmUnmapCommand command{{Apr::Opcode::AmmMapAsPrt, sizeof(command)}, address, size};
    return RecordPrt(buffer, &command, sizeof(command));
}

int APS5_VABI sceAmprAmmCommandBufferAllocatePaForPrt(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t size, std::int32_t type, std::int32_t protection) {
    if (!ValidAmmProtection(protection)) return SCE_KERNEL_ERROR_EINVAL;
    if (!buffer) return SCE_KERNEL_ERROR_EINVAL;
    if (!ValidMapRange(address, size)) return SCE_KERNEL_ERROR_EINVAL;
    const Apr::AmmProtectCommand command{{Apr::Opcode::AmmAllocatePaForPrt, sizeof(command)}, address, size, type, protection, PrtAllocationMask, 0};
    return RecordPrt(buffer, &command, sizeof(command));
}

int APS5_VABI sceAmprAmmCommandBufferRemapIntoPrt(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t source, std::uint64_t size, std::int32_t protection, std::uint32_t opcode) {
    if (!buffer) return SCE_KERNEL_ERROR_EINVAL;
    Apr::CommandBufferObject local{};
    if (!CopyGuestIn(local, buffer)) GuestFault_nid_no_patch(__func__);
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    if (!ValidRemap(address, source, size, protection)) return SCE_KERNEL_ERROR_EINVAL;
    if (!GuestWritable_nid_no_patch(buffer, sizeof(local))) GuestFault_nid_no_patch(__func__);
    const Apr::AmmRemapCommand command{{Apr::Opcode::AmmRemapIntoPrt, sizeof(command)}, address, source, size, protection, static_cast<std::int32_t>(opcode ? opcode : 1011u)};
    return AppendAmm(buffer, &command, sizeof(command));
}

int APS5_VABI sceAmprAmmCommandBufferUnmapToPrt(Apr::CommandBufferObject* buffer, std::uint64_t address, std::uint64_t size) {
    if (!buffer) return SCE_KERNEL_ERROR_EINVAL;
    Apr::CommandBufferObject local{};
    if (!CopyGuestIn(local, buffer)) GuestFault_nid_no_patch(__func__);
    if (!local.base) return SCE_KERNEL_ERROR_EPERM;
    if (!ValidMapRange(address, size)) return SCE_KERNEL_ERROR_EINVAL;
    if (!GuestWritable_nid_no_patch(buffer, sizeof(local))) GuestFault_nid_no_patch(__func__);
    const Apr::AmmUnmapCommand command{{Apr::Opcode::AmmUnmapToPrt, sizeof(command)}, address, size};
    return AppendAmm(buffer, &command, sizeof(command));
}

std::int64_t APS5_VABI sceAmprAmmMeasureAmmCommandSizeMapAsPrt(std::uint64_t address, std::uint64_t size) {
    return ValidMapRange(address, size) ? std::int64_t{sizeof(Apr::AmmUnmapCommand)} : AmmMeasureInvalid;
}

std::int64_t APS5_VABI sceAmprAmmMeasureAmmCommandSizeAllocatePaForPrt(std::uint64_t address, std::uint64_t size, std::int32_t type, std::int32_t protection) {
    (void)type;
    return ValidMapRange(address, size) && ValidAmmProtection(protection) ? std::int64_t{sizeof(Apr::AmmProtectCommand)} : AmmMeasureInvalid;
}

int APS5_VABI sceAmprAmmGiveDirectMemory(std::int64_t searchStart, std::int64_t searchEnd, std::size_t size, std::size_t alignment, int usage, std::int64_t* offset) {
    return AmmGiveDirectMemory_nid_no_patch(searchStart, searchEnd, size, alignment, usage, offset);
}

int APS5_VABI sceAmprAmmGetVirtualAddressRanges(std::uint64_t* start, std::uint64_t* end, std::uint64_t* multimapStart, std::uint64_t* multimapEnd) {
    if (!start || !end || !multimapStart || !multimapEnd) throw std::invalid_argument("sceAmprAmmGetVirtualAddressRanges: null output");
    std::uint64_t localStart = 0;
    std::uint64_t localEnd = 0;
    std::uint64_t localMultimapStart = 0;
    std::uint64_t localMultimapEnd = 0;
    AmmVirtualAddressRanges_nid_no_patch(&localStart, &localEnd, &localMultimapStart, &localMultimapEnd);
    if (!CopyGuestOut(start, localStart) || !CopyGuestOut(end, localEnd) ||
        !CopyGuestOut(multimapStart, localMultimapStart) || !CopyGuestOut(multimapEnd, localMultimapEnd))
        return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

int APS5_VABI sceAmprAmmSetPageTablePoolOccupancyNotificationThreshold(int threshold) {
    return sceKernelMapperSetPageTablePoolOccupancyNotificationThreshold(threshold);
}

int APS5_VABI sceAmprAmmSubmitCommandBuffer(void* base, std::uint32_t offset, std::uint32_t priority) {
    if (priority > 2u) return SCE_KERNEL_ERROR_EINVAL;
    if (!base) return SCE_KERNEL_ERROR_EPERM;
    AmmSubmit_nid_no_patch(ResolveBufferBase(base), offset);
    return 0;
}

int APS5_VABI sceAmprAmmSubmitCommandBuffer2(void* base, std::uint32_t offset, std::uint32_t priority, AmmSubmitResult* result, std::uint32_t* id) {
    if (priority > 2u) return SCE_KERNEL_ERROR_EINVAL;
    if (!base) return SCE_KERNEL_ERROR_EPERM;
    if (result) {
        const AmmSubmitResult value{0, 0};
        if (!CopyGuestOut(result, value)) return SCE_KERNEL_ERROR_EFAULT;
    }
    const ErrnoGuard guard;
    return AmmSubmit_nid_no_patch(ResolveBufferBase(base), offset, id) != 0u ? 0 : SCE_KERNEL_ERROR_EFAULT;
}

int APS5_VABI sceAmprAmmSubmitCommandBuffer3(void* base, std::uint32_t offset, std::uint32_t priority, std::uint32_t* id) {
    if (priority > 2u) return SCE_KERNEL_ERROR_EINVAL;
    if (!base) return SCE_KERNEL_ERROR_EPERM;
    const ErrnoGuard guard;
    return AmmSubmit_nid_no_patch(ResolveBufferBase(base), offset, id) != 0u ? 0 : SCE_KERNEL_ERROR_EFAULT;
}

int APS5_VABI sceAmprAmmWaitCommandBufferCompletion(std::uint32_t id) {
    return AmmSubmitted_nid_no_patch(id) ? 0 : SCE_KERNEL_ERROR_ESRCH;
}

int APS5_VABI _ZNKSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE3getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tmPKcSE__nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

APS5_EXPORT("0hlfW1O4Aa4", sceAmprLocaleconv);
SonyLconv* APS5_VABI sceAmprLocaleconv(void) {
    return SonyLocaleconv_nid_no_patch();
}

APS5_EXPORT("802pFCwC9w0", sceAmprUdivti3);
unsigned __int128 APS5_VABI sceAmprUdivti3(unsigned __int128 dividend, unsigned __int128 divisor) {
    return SonyUdivti3(dividend, divisor);
}

APS5_EXPORT("MU25eqxSDTw", sceAmprSinh);
double APS5_VABI sceAmprSinh(double x, double y) {
    return SonySinh(x, y);
}

APS5_EXPORT("-vXEQdRADLI", sceAmprStrtokS);
char* APS5_VABI sceAmprStrtokS(char* str, std::size_t* remaining, const char* delimiters, char** context) {
    return SonyStrtokS(str, remaining, delimiters, context);
}

APS5_EXPORT("2UFh+YKfuzk", sceAmprCtimeS);
int APS5_VABI sceAmprCtimeS(char* buffer, std::size_t size, const std::int64_t* time) {
    return SonyCtimeS(buffer, size, time);
}

APS5_EXPORT("6f5f-qx4ucA", sceAmprWcscpyS);
int APS5_VABI sceAmprWcscpyS(std::uint16_t* dest, std::size_t size, const std::uint16_t* src) {
    return SonyWcscpyS(dest, size, src);
}

APS5_EXPORT("ENLfKJEZTjE", sceAmprSetConstraintHandlerS);
void* APS5_VABI sceAmprSetConstraintHandlerS(void* handler) {
    return SonySetConstraintHandlerS_nid_no_patch(handler);
}

APS5_EXPORT("Jo9ON-AX9eU", sceAmprFltrounds);
int APS5_VABI sceAmprFltrounds(void) {
    return SonyFltrounds();
}

APS5_EXPORT("ODGONXcSmz4", sceAmprIgnoreHandlerS);
void APS5_VABI sceAmprIgnoreHandlerS(const char* message, void* pointer, int error) {
    SonyIgnoreHandlerS_nid_no_patch(message, pointer, error);
}

APS5_EXPORT("sZLrjx-yEx4", sceAmprWcstombsS);
int APS5_VABI sceAmprWcstombsS(std::size_t* result, char* destination, std::size_t capacity, const std::uint16_t* source, std::size_t limit) {
    return WideToMultibyteChecked_nid_no_patch(result, destination, capacity, source, limit);
}

APS5_EXPORT("VUzjXknPPBs", sceAmprMbstowcs);
std::size_t APS5_VABI sceAmprMbstowcs(std::uint16_t* dest, const char* src, std::size_t size) {
    return SonyMbstowcs(dest, src, size);
}

APS5_EXPORT("qPe7-h5Jnuc", sceAmprAsctimeS);
int APS5_VABI sceAmprAsctimeS(char* buffer, std::size_t size, const GuestTm* time) {
    return SonyAsctimeS(buffer, size, time);
}

APS5_EXPORT("qlWiRfOJx1A", sceAmprFpclassifyd);
int APS5_VABI sceAmprFpclassifyd(double value) {
    return SonyFpclassifyd(value);
}

int APS5_VABI sceAmprAmmGetUsageStatsData(AmmUsageStatsData* stats) {
    if (!stats) return SCE_KERNEL_ERROR_EINVAL;
    std::uint64_t sizeInBytes = 0;
    if (!CopyGuestIn(sizeInBytes, stats)) return SCE_KERNEL_ERROR_EFAULT;
    if (sizeInBytes > sizeof(AmmUsageStatsData)) return SCE_KERNEL_ERROR_EINVAL;
    AmmUsageStatsData out{};
    out.sizeInBytes = sizeInBytes;
    out.numPageTablePoolEntries = AmmPageTablePoolEntries;
    out.ringIdleFlags = AmmRingIdleFlags;
    if (!CopyGuestOutBytes(stats, &out, static_cast<std::size_t>(sizeInBytes))) return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}
}
