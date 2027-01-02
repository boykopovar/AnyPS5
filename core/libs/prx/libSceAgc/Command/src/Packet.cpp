#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgc/Command/include/Packet.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace Agc::Command {

void Require(bool condition, const char* function, const char* reason) {
    if (!condition) {
        throw std::runtime_error(std::string(function) + ": " + reason);
    }
}

void CheckBits(std::uint64_t value, std::uint64_t mask, const char* function) {
    if ((value & ~mask) == 0) return;
    char reason[96];
    std::snprintf(reason, sizeof(reason), "reserved bits are set (value 0x%llx, allowed 0x%llx)", static_cast<unsigned long long>(value), static_cast<unsigned long long>(mask));
    Require(false, function, reason);
}

void CheckAddress(std::uint64_t address, std::uint32_t alignment, const char* function) {
    if (address != 0 && (address & (alignment - 1u)) == 0) return;
    char message[64];
    std::snprintf(message, sizeof(message), "null or misaligned address 0x%llx", static_cast<unsigned long long>(address));
    Require(false, function, message);
}

std::uint32_t Header(std::uint32_t opcode, std::uint32_t count, std::uint32_t flags) {
    Require(count >= 2 && count <= 0x4001u && opcode <= 0xffu && flags <= 0xffu, __func__, "invalid packet header");
    return 0xc0000000u | ((count - 2u) << 16u) | (opcode << 8u) | flags;
}

namespace {

template <typename T, std::size_t N>
class SmallSnapshot {
public:
    explicit SmallSnapshot(std::size_t expected = 0) {
        if (expected > N) {
            heap_.reserve(expected);
            spilled_ = true;
        }
    }

    void push(const T& value) {
        if (!spilled_ && size_ < N) {
            local_[size_++] = value;
            return;
        }
        if (!spilled_) {
            heap_.assign(local_.begin(), local_.begin() + size_);
            spilled_ = true;
        }
        heap_.push_back(value);
        size_ = heap_.size();
    }

    void assign(const T* source, std::size_t count) {
        if (count > N) {
            heap_.resize(count);
            spilled_ = true;
            size_ = count;
            std::memcpy(heap_.data(), source, count * sizeof(T));
            return;
        }
        size_ = count;
        std::memcpy(local_.data(), source, count * sizeof(T));
    }

    const T* data() const { return spilled_ ? heap_.data() : local_.data(); }
    const T& operator[](std::size_t index) const { return data()[index]; }
    std::size_t size() const { return size_; }

private:
    std::array<T, N> local_;
    std::vector<T> heap_;
    std::size_t size_ = 0;
    bool spilled_ = false;
};

std::uint32_t* StoreRegisterRange(CommandBuffer* buffer, std::uint32_t opcode, std::uint32_t offset, const std::uint32_t* values, std::uint32_t count, const char* function) {
    auto* packet = Allocate(buffer, count + 2u, function);
    const std::uint32_t head[] = {Header(opcode, count + 2u), offset};
    StoreWords(packet, head, 2);
    if (values != nullptr) StoreWords(packet + 2, values, count);
    return packet;
}

struct Allocating {
    const CommandBuffer* buffer;
    std::thread::id thread;
    std::uint32_t depth;
};

struct AllocationStripe {
    std::mutex mutex;
    std::condition_variable available;
    std::vector<Allocating> allocating;

    std::vector<Allocating>::iterator find(const CommandBuffer* buffer) {
        return std::find_if(allocating.begin(), allocating.end(), [buffer](const Allocating& entry) { return entry.buffer == buffer; });
    }

    void wait(std::unique_lock<std::mutex>& lock, const CommandBuffer* buffer) {
        available.wait(lock, [&] {
            const auto entry = find(buffer);
            return entry == allocating.end() || entry->thread == std::this_thread::get_id();
        });
    }

    void enter(const CommandBuffer* buffer) {
        if (const auto entry = find(buffer); entry != allocating.end()) {
            ++entry->depth;
        } else {
            allocating.push_back({buffer, std::this_thread::get_id(), 1});
        }
    }

    void leave(const CommandBuffer* buffer) {
        const auto entry = find(buffer);
        if (--entry->depth == 0) {
            allocating.erase(entry);
            available.notify_all();
        }
    }
};

AllocationStripe& allocationStripe(const CommandBuffer* buffer) {
    static std::array<AllocationStripe, 64> stripes;
    return stripes[(reinterpret_cast<std::uintptr_t>(buffer) >> 4u) % stripes.size()];
}

class GrowScope {
public:
    GrowScope(AllocationStripe& stripe, std::unique_lock<std::mutex>& lock, const CommandBuffer* buffer) : stripe(stripe), lock(lock), buffer(buffer) {
        stripe.enter(buffer);
        lock.unlock();
    }

    ~GrowScope() {
        lock.lock();
        stripe.leave(buffer);
    }

    GrowScope(const GrowScope&) = delete;
    GrowScope& operator=(const GrowScope&) = delete;

private:
    AllocationStripe& stripe;
    std::unique_lock<std::mutex>& lock;
    const CommandBuffer* buffer;
};

struct Cursors {
    std::uintptr_t bottom;
    std::uintptr_t top;
    std::uintptr_t up;
    std::uintptr_t down;
};

constexpr std::chrono::milliseconds CursorChangeLimit{100};

Cursors readCursors(const CommandBuffer& buffer) {
    const auto load = [](std::uint32_t* const& cursor) {
        return reinterpret_cast<std::uintptr_t>(std::atomic_ref(const_cast<std::uint32_t*&>(cursor)).load(std::memory_order_acquire));
    };
    Cursors cursors{load(buffer.bottom), load(buffer.top), load(buffer.cursor_up), load(buffer.cursor_down)};
    if (cursors.down == 0) cursors.down = cursors.top;
    return cursors;
}

const char* cursorFault(const Cursors& cursors) {
    if (((cursors.bottom | cursors.top | cursors.up | cursors.down) & 3u) != 0) return "misaligned command buffer";
    if (cursors.bottom > cursors.up || cursors.up > cursors.down || cursors.down > cursors.top) return "invalid command buffer cursors";
    if (cursors.bottom == 0 && cursors.top != 0) return "null command buffer storage";
    return nullptr;
}

Cursors settledCursors(const CommandBuffer& buffer, const char* function) {
    auto cursors = readCursors(buffer);
    const auto* fault = cursorFault(cursors);
    if (fault == nullptr) return cursors;
    const auto limit = std::chrono::steady_clock::now() + CursorChangeLimit;
    while (fault != nullptr && std::chrono::steady_clock::now() < limit) {
        std::this_thread::yield();
        cursors = readCursors(buffer);
        fault = cursorFault(cursors);
    }
    Require(fault == nullptr, function, fault);
    return cursors;
}

struct Space {
    std::uint32_t* up;
    std::uint32_t words;
};

Space availableSpace(const CommandBuffer& buffer, const char* function) {
    const auto cursors = settledCursors(buffer, function);
    const auto count = (cursors.down - cursors.up) / sizeof(std::uint32_t);
    auto* const up = reinterpret_cast<std::uint32_t*>(cursors.up);
    if (count <= buffer.reserved_dw) return {up, 0};
    Require(count - buffer.reserved_dw <= std::numeric_limits<std::uint32_t>::max(), function, "command buffer capacity overflow");
    return {up, static_cast<std::uint32_t>(count - buffer.reserved_dw)};
}

const char* reserveWords(CommandBuffer* buffer, std::uint32_t count, const char* function,
                         AllocationStripe& stripe, std::unique_lock<std::mutex>& lock, Space& space) {
    space = availableSpace(*buffer, function);
    if (space.words >= count) return nullptr;
    if (buffer->callback == nullptr) return "command buffer exhausted";
    if (count > std::numeric_limits<std::uint32_t>::max() - buffer->reserved_dw) return "command buffer allocation overflow";
    bool grew;
    {
        const GrowScope growing(stripe, lock, buffer);
        grew = buffer->callback(buffer, count + buffer->reserved_dw, buffer->user_data);
    }
    if (!grew) return "command buffer allocation callback failed";
    space = availableSpace(*buffer, function);
    if (space.words < count) return "command buffer allocation callback returned insufficient space";
    return nullptr;
}

bool advanceCommandCursor(CommandBuffer* buffer, std::uint32_t* from, std::uint32_t count) {
    AgcDriverPrepareCommandWrite_nid_no_patch(reinterpret_cast<std::uint64_t>(from), static_cast<std::size_t>(count) * sizeof(std::uint32_t));
    return std::atomic_ref(buffer->cursor_up).compare_exchange_strong(from, from + count, std::memory_order_acq_rel);
}

std::uint32_t* allocatePacket(CommandBuffer* buffer, std::uint32_t count, const char* function, bool allowFailure) {
    Require(buffer != nullptr && count != 0, function, "null command buffer or empty allocation");
    auto& stripe = allocationStripe(buffer);
    std::unique_lock serialized(stripe.mutex);
    stripe.wait(serialized, buffer);
    Space space{};
    do {
        if (const auto* failure = reserveWords(buffer, count, function, stripe, serialized, space)) {
            Require(allowFailure, function, failure);
            return nullptr;
        }
    } while (!advanceCommandCursor(buffer, space.up, count));
    return space.up;
}

}

CommandBufferAllocationScope::CommandBufferAllocationScope(const CommandBuffer* buffer) : buffer(buffer) {
    auto& stripe = allocationStripe(buffer);
    std::unique_lock lock(stripe.mutex);
    stripe.wait(lock, buffer);
    stripe.enter(buffer);
}

CommandBufferAllocationScope::~CommandBufferAllocationScope() {
    auto& stripe = allocationStripe(buffer);
    std::lock_guard lock(stripe.mutex);
    stripe.leave(buffer);
}

std::uint32_t AvailableWords(const CommandBuffer& buffer, const char* function) {
    return availableSpace(buffer, function).words;
}

void Reserve(CommandBuffer* buffer, std::uint32_t count, const char* function) {
    Require(buffer != nullptr && count != 0, function, "null command buffer or empty allocation");
    auto& stripe = allocationStripe(buffer);
    std::unique_lock serialized(stripe.mutex);
    stripe.wait(serialized, buffer);
    Space space{};
    const auto* failure = reserveWords(buffer, count, function, stripe, serialized, space);
    Require(failure == nullptr, function, failure);
}

std::uint32_t* Allocate(CommandBuffer* buffer, std::uint32_t count, const char* function) {
    return allocatePacket(buffer, count, function, false);
}

std::uint32_t* TryAllocate(CommandBuffer* buffer, std::uint32_t count, const char* function) {
    return allocatePacket(buffer, count, function, true);
}

std::uint32_t* TryAllocateQueuePacket(CommandBuffer* buffer, std::uint32_t required, std::uint32_t count, const char* function) {
    Require(buffer != nullptr && count != 0, function, "null command buffer or empty allocation");
    Require(required >= count, function, "packet exceeds its required capacity");
    auto& stripe = allocationStripe(buffer);
    std::unique_lock serialized(stripe.mutex);
    stripe.wait(serialized, buffer);
    Space space{};
    do {
        space = availableSpace(*buffer, function);
        if (space.words >= required) continue;
        Require(buffer->callback != nullptr, function, "command buffer exhausted");
        if (required > std::numeric_limits<std::uint32_t>::max() - buffer->reserved_dw) return nullptr;
        {
            const GrowScope growing(stripe, serialized, buffer);
            buffer->callback(buffer, required + buffer->reserved_dw, buffer->user_data);
        }
        space = availableSpace(*buffer, function);
        if (space.words < required) return nullptr;
    } while (!advanceCommandCursor(buffer, space.up, count));
    return space.up;
}

#ifdef ANYPS5_ENABLE_TSAN
static void ClearWords(std::uint32_t* destination, std::size_t count) {
    for (std::size_t index = 0; index < count; ++index) std::atomic_ref<std::uint32_t>(destination[index]).store(0u, std::memory_order_relaxed);
}
#else
static void ClearWords(std::uint32_t* destination, std::size_t count) {
    std::fill_n(destination, count, 0u);
}
#endif

std::uint32_t* Emit(CommandBuffer* buffer, std::uint32_t opcode, std::initializer_list<std::uint32_t> payload, const char* function) {
    Require(payload.size() <= 0x4000u, function, "packet payload exceeds maximum size");
    const auto count = static_cast<std::uint32_t>(payload.size()) + 1u;
    const auto header = Header(opcode, count);
    auto* packet = Allocate(buffer, count, function);
    StoreWords(packet, &header, 1);
    StoreWords(packet + 1, payload.begin(), payload.size());
    return packet;
}

void ValidatePacket(const std::uint32_t* packet, std::uint32_t opcode, std::uint32_t count, const char* function) {
    CheckAddress(reinterpret_cast<std::uintptr_t>(packet), 4, function);
    Require((packet[0] & ~PredicatedHeaderFlag) == Header(opcode, count), function, "unexpected packet type, size or flags");
}

std::uint32_t* WriteNop(CommandBuffer* buffer, std::uint32_t count, const char* function) {
    const auto header = count == 1 ? 0xffff1000u : Header(0x10u, count);
    auto* packet = Allocate(buffer, count, function);
    StoreWords(packet, &header, 1);
    ClearWords(packet + 1, count - 1u);
    return packet;
}

std::uint32_t* WriteRegisterRange(CommandBuffer* buffer, std::uint32_t opcode, std::uint32_t offset, const std::uint32_t* values, std::uint32_t count, const char* function) {
    Require(count != 0 && count <= 0x3fffu && offset <= 0xffffu && count <= 0x10000u - offset, function, "invalid register range");
    SmallSnapshot<std::uint32_t, 64> snapshot;
    if (values != nullptr) {
        snapshot.assign(values, count);
    }
    return StoreRegisterRange(buffer, opcode, offset, values != nullptr ? snapshot.data() : nullptr, count, function);
}

std::uint32_t* WriteRegisters(CommandBuffer* buffer, std::uint32_t opcode, const volatile ShaderRegister* registers, std::uint32_t count, bool snapshotAll, const char* function) {
    if (count == 0) {
        Require(buffer != nullptr, function, "null command buffer");
        return buffer->cursor_up;
    }
    CheckAddress(reinterpret_cast<std::uintptr_t>(registers), 1, function);
    const auto* bytes = reinterpret_cast<const std::byte*>(const_cast<const ShaderRegister*>(registers));
    const auto entryAt = [&](std::uint32_t index) {
        ShaderRegister entry;
        std::memcpy(&entry, bytes + static_cast<std::size_t>(index) * sizeof(ShaderRegister), sizeof(entry));
        return entry;
    };
    SmallSnapshot<ShaderRegister, 32> snapshot(snapshotAll ? count : 0u);
    if (snapshotAll) {
        for (std::uint32_t i = 0; i < count; ++i) {
            snapshot.push(entryAt(i));
        }
    }
    const auto offsetAt = [&](std::uint32_t index) { return (snapshotAll ? snapshot[index].offset : entryAt(index).offset) & 0xffffu; };
    const auto valueAt = [&](std::uint32_t index) { return snapshotAll ? snapshot[index].value : entryAt(index).value; };
    std::uint32_t* first = nullptr;
    std::uint32_t index = 0;
    while (index < count) {
        const auto offset = offsetAt(index);
        SmallSnapshot<std::uint32_t, 64> values;
        values.push(valueAt(index++));
        while (index < count && offsetAt(index) == offset + values.size() && values.size() < 0x3fffu) {
            values.push(valueAt(index++));
        }
        const auto runLength = static_cast<std::uint32_t>(values.size());
        Require(offset <= 0xffffu && runLength <= 0x10000u - offset, function, "invalid register range");
        auto* packet = StoreRegisterRange(buffer, opcode, offset, values.data(), runLength, function);
        if (first == nullptr) {
            first = packet;
        }
    }
    return first;
}

std::uint32_t* WriteIndirectRegisters(CommandBuffer* buffer, std::uint32_t opcode, const volatile ShaderRegister* registers, std::uint32_t count, const char* function) {
    const auto address = reinterpret_cast<std::uintptr_t>(registers);
    Require(address != 0 || count == 0, function, "null register list with a count");
    return Emit(buffer, opcode, {static_cast<std::uint32_t>(address) & ~3u, static_cast<std::uint32_t>(address >> 32u), 0x80000000u, count & 0x3fffu}, function);
}

void PatchIndirectAddress(std::uint32_t* packet, std::uint32_t opcode, const volatile ShaderRegister* registers, const char* function) {
    ValidatePacket(packet, opcode, 5, function);
    Require(packet[3] == 0x80000000u && (packet[4] & ~0x3fffu) == 0, function, "invalid indirect register packet");
    const auto address = reinterpret_cast<std::uintptr_t>(registers);
    CheckAddress(address, 4, function);
    packet[1] = static_cast<std::uint32_t>(address);
    packet[2] = static_cast<std::uint32_t>(address >> 32u);
}

void PatchIndirectCount(std::uint32_t* packet, std::uint32_t opcode, std::uint32_t count, const char* function) {
    ValidatePacket(packet, opcode, 5, function);
    Require(packet[3] == 0x80000000u && packet[4] <= 0x3fffu && count <= 0x3fffu - packet[4], function, "indirect register count overflow or invalid packet");
    packet[4] += count;
}

void SetIndirectCount(std::uint32_t* packet, std::uint32_t opcode, std::uint32_t count, const char* function) {
    ValidatePacket(packet, opcode, 5, function);
    Require(packet[3] == 0x80000000u && packet[4] <= 0x3fffu, function, "invalid indirect register packet");
    CheckBits(count, 0x3fffu, function);
    packet[4] = count;
}

}
