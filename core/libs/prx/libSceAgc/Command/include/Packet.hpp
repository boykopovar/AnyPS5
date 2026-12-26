#ifndef CORE_LIBS_PRX_LIBSCEAGC_COMMAND_INCLUDE_PACKET_HPP
#define CORE_LIBS_PRX_LIBSCEAGC_COMMAND_INCLUDE_PACKET_HPP

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include "SceTypes.hpp"

namespace Agc::Command {

inline constexpr std::uint32_t PredicatedHeaderFlag = 1u;

class CommandBufferAllocationScope {
public:
    explicit CommandBufferAllocationScope(const CommandBuffer* buffer);
    ~CommandBufferAllocationScope();

    CommandBufferAllocationScope(const CommandBufferAllocationScope&) = delete;
    CommandBufferAllocationScope& operator=(const CommandBufferAllocationScope&) = delete;

private:
    const CommandBuffer* buffer;
};

void Require(bool condition, const char* function, const char* reason);
void CheckBits(std::uint64_t value, std::uint64_t mask, const char* function);
void CheckAddress(std::uint64_t address, std::uint32_t alignment, const char* function);
std::uint32_t Header(std::uint32_t opcode, std::uint32_t count, std::uint32_t flags = 0);
std::uint32_t AvailableWords(const CommandBuffer& buffer, const char* function);
void Reserve(CommandBuffer* buffer, std::uint32_t count, const char* function);
std::uint32_t* TryAllocateQueuePacket(CommandBuffer* buffer, std::uint32_t required, std::uint32_t count, const char* function);
std::uint32_t* Allocate(CommandBuffer* buffer, std::uint32_t count, const char* function);
inline void StoreWords(std::uint32_t* destination, const std::uint32_t* source, std::size_t count) {
#ifdef ANYPS5_ENABLE_TSAN
    for (std::size_t index = 0; index < count; ++index) std::atomic_ref<std::uint32_t>(destination[index]).store(source[index], std::memory_order_relaxed);
#else
    std::copy_n(source, count, destination);
#endif
}
std::uint32_t* TryAllocate(CommandBuffer* buffer, std::uint32_t count, const char* function);
std::uint32_t* Emit(CommandBuffer* buffer, std::uint32_t opcode, std::initializer_list<std::uint32_t> payload, const char* function);
void ValidatePacket(const std::uint32_t* packet, std::uint32_t opcode, std::uint32_t count, const char* function);
std::uint32_t* WriteNop(CommandBuffer* buffer, std::uint32_t count, const char* function);
std::uint32_t* WriteRegisterRange(CommandBuffer* buffer, std::uint32_t opcode, std::uint32_t offset, const std::uint32_t* values, std::uint32_t count, const char* function);
std::uint32_t* WriteRegisters(CommandBuffer* buffer, std::uint32_t opcode, const volatile ShaderRegister* registers, std::uint32_t count, bool snapshotAll, const char* function);
std::uint32_t* WriteIndirectRegisters(CommandBuffer* buffer, std::uint32_t opcode, const volatile ShaderRegister* registers, std::uint32_t count, const char* function);
void PatchIndirectAddress(std::uint32_t* packet, std::uint32_t opcode, const volatile ShaderRegister* registers, const char* function);
void PatchIndirectCount(std::uint32_t* packet, std::uint32_t opcode, std::uint32_t count, const char* function);
void SetIndirectCount(std::uint32_t* packet, std::uint32_t opcode, std::uint32_t count, const char* function);

}

#endif
