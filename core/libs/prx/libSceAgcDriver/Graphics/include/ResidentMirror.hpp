#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_RESIDENTMIRROR_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_RESIDENTMIRROR_HPP

#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {

class Buffer;
class ResidentMemory;

using GuestRuns = std::vector<std::pair<std::uint64_t, std::uint64_t>>;

GuestRuns GuestNonzeroBlocks(const GuestRuns& candidates);
bool GuestBytesZero(std::uint64_t begin, std::uint64_t end);
void SetResidentAddressSpaceLimit(std::uint64_t bytes);
bool ReserveResidentAddressSpace(const Context& context, std::uint64_t bytes);
void ReleaseResidentAddressSpace(const Context& context, std::uint64_t bytes);
std::uint64_t HeapMirrorBudgetBytes();
bool TakeGuestMirrorBytes(std::uint64_t bytes);
void ReturnGuestMirrorBytes(std::uint64_t bytes) noexcept;
std::uint64_t TakeGuestMirrorDemand();
std::uint64_t GuestMirrorHeldBytes();

struct ResidentBlock {
    void* slab = nullptr;
    std::uint32_t index = 0;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;
};

std::shared_ptr<ResidentMemory> SharedResidentMemory(const Context& context, std::uint32_t type, std::uint32_t mask);
ResidentBlock TakeResidentBlock(ResidentMemory& memory);
void PutResidentBlock(ResidentMemory& memory, const ResidentBlock& block) noexcept;
std::shared_ptr<Buffer> ResidentStaging(const Context& context, std::size_t bytes);
struct SparseBindOptions {
    const std::atomic<bool>* abandon = nullptr;
    VkSemaphore signal = VK_NULL_HANDLE;
    std::uint64_t value = 0;
    bool graphicsQueue = false;
};
bool SubmitResidentBinds(const Context& context, VkBuffer buffer, std::span<const VkSparseMemoryBind> binds, const SparseBindOptions& options = {});
void FailResidentBindsForTests(std::uint32_t binds, bool afterSubmit);
void SetHeapMirrorBudget(std::uint64_t bytes);
void SetDeviceHeapFullForTests(bool full);
void SetHeapMirrorSlabReserveForTests(std::uint64_t bytes);
std::uint64_t HeapMirrorSlabBudget();
void SetHeapMirrorStagingWaveForTests(std::uint64_t bytes);
std::uint64_t HeapMirrorStagingPeak();
void HoldHeapMirrorStagingForTests(std::uint64_t bytes);
std::shared_ptr<void> HoldHeapMirror(std::uint64_t address);

class HeapMirrorSlabRefused : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class SparseBindUnconfirmed : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class WaiveHeapMirrorSlabRefusal {
public:
    explicit WaiveHeapMirrorSlabRefusal(bool waive);
    ~WaiveHeapMirrorSlabRefusal();
    WaiveHeapMirrorSlabRefusal(const WaiveHeapMirrorSlabRefusal&) = delete;
    WaiveHeapMirrorSlabRefusal& operator=(const WaiveHeapMirrorSlabRefusal&) = delete;

private:
    bool previous = false;
};

class ResidentBuffer : public std::enable_shared_from_this<ResidentBuffer> {
public:
    static constexpr std::uint64_t BlockBytes = 65536;
    static constexpr std::uint64_t ZeroRunBlocks = 8;

    static std::shared_ptr<ResidentBuffer> Create(const Context& context, std::uint64_t base, std::uint64_t bytes, const GuestRuns& backed);
    ~ResidentBuffer();
    ResidentBuffer(const ResidentBuffer&) = delete;
    ResidentBuffer& operator=(const ResidentBuffer&) = delete;

    VkBuffer Handle() const { return buffer; }
    VkDeviceAddress DeviceAddress() const { return address + lead; }
    std::uint64_t Origin() const { return origin; }
    std::uint64_t BoundBytes() const { return bound * BlockBytes; }
    std::uint32_t MemoryType() const { return type; }
    std::byte* Block(std::uint64_t guest) const;
    std::uint64_t UnboundBytes(const GuestRuns& runs) const;
    void Bind(const GuestRuns& runs);
    void MarkChanged(std::uint64_t begin, std::uint64_t end);
    void Read(std::uint64_t guest, std::span<std::byte> out) const;
    void Store(std::uint64_t guest, std::span<const std::byte> bytes);
    std::shared_ptr<Buffer> RecordReadback(VkCommandBuffer commands, std::uint64_t guest, std::uint64_t bytes) const;
    void ReadDevice(std::uint64_t guest, std::span<std::byte> out);
    std::uint64_t UploadSerial(std::uint64_t begin, std::uint64_t end) const;
    static void FlushChanged(const Context& context);

private:
    struct Slot {
        void* slab = nullptr;
        std::uint32_t index = 0;
        std::byte* host = nullptr;
    };
    ResidentBuffer(const Context& context, std::uint64_t base, std::uint64_t bytes, const GuestRuns& backed);
    std::size_t blockIndex(std::uint64_t guest) const;
    void submit(const std::vector<VkSparseMemoryBind>& binds);
    void flush();
    std::shared_ptr<Buffer> readbackBatch(std::uint64_t guest, std::uint64_t bytes);
    void release() noexcept;

    Context context;
    std::shared_ptr<ResidentMemory> memory;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceAddress address = 0;
    std::uint32_t type = 0;
    std::uint64_t origin = 0;
    std::uint64_t lead = 0;
    std::uint64_t size = 0;
    std::uint64_t bound = 0;
    std::vector<Slot> slots;
    std::vector<Slot> abandoned;
    std::vector<std::uint64_t> uploads;
    std::uint64_t uploadCounter = 0;
    std::mutex changedMutex;
    GuestRuns changed;
};

}

#endif
