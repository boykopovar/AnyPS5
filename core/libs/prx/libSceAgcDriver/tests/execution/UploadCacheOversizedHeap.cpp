#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::Context;
using AgcDriver::Graphics::DeviceFunctions;
using AgcDriver::Graphics::GuestBufferMemory;
using AgcDriver::Graphics::Recorder;
using AgcDriver::Graphics::Require;

constexpr std::size_t Page = 65536;
constexpr std::size_t HeapPages = 64;
constexpr std::size_t HeapBytes = HeapPages * Page;
constexpr std::size_t LastPage = (HeapPages - 1) * Page;
constexpr std::size_t MiddlePage = HeapPages / 2 * Page;
constexpr std::uint32_t First = 0x11111111u;
constexpr std::uint32_t Last = 0x22222222u;
constexpr std::uint32_t Stored = 0x33333333u;

class Heap {
public:
    Heap() {
#ifdef _WIN32
        data = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(HeapBytes, Page));
#else
        mapping = mmap(nullptr, HeapBytes + Page, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapping != MAP_FAILED) data = reinterpret_cast<std::uint8_t*>((reinterpret_cast<std::uintptr_t>(mapping) + Page - 1) & ~(std::uintptr_t{Page} - 1));
#endif
        Require(data != nullptr, "cannot reserve the test heap");
        Map(0, First);
        Map(LastPage, Last);
    }

    ~Heap() {
        while (!pieces.empty()) Unmap(pieces.begin()->first);
#ifdef _WIN32
        GuestArena::GuestArenaRelease_nid_postfix(data, HeapBytes);
#else
        munmap(mapping, HeapBytes + Page);
#endif
    }

    Heap(const Heap&) = delete;
    Heap& operator=(const Heap&) = delete;

    void Map(std::size_t offset, std::uint32_t value) {
#ifdef _WIN32
        GuestArena::GuestArenaCommit_nid_postfix(data + offset, Page, PAGE_READWRITE, Page);
#else
        Require(mprotect(data + offset, Page, PROT_READ | PROT_WRITE) == 0, "cannot commit a piece of the test heap");
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(data + offset, Page);
#endif
        std::fill_n(Words(offset), Page / sizeof(std::uint32_t), value);
        GuestAllocations::Mutation().Add(data + offset, Page, true, true, true);
        pieces[offset] = value;
        Require(AgcDriver::GuestMemory::Watched(Address() + offset, Page), "a piece of the test heap is not write-watched");
    }

    void Unmap(std::size_t offset) {
        GuestAllocations::Mutation().Remove(data + offset);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(data + offset, Page);
#else
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(data + offset, Page);
        Require(mmap(data + offset, Page, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != MAP_FAILED, "cannot unmap a piece of the test heap");
#endif
        pieces.erase(offset);
    }

    std::uint32_t* Words(std::size_t offset) const { return reinterpret_cast<std::uint32_t*>(data + offset); }
    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data)); }

    std::uint32_t At(std::size_t offset) const {
        const auto piece = pieces.find(offset / Page * Page);
        return piece == pieces.end() ? 0u : piece->second;
    }

private:
#ifndef _WIN32
    void* mapping = nullptr;
#endif
    std::uint8_t* data = nullptr;
    std::map<std::size_t, std::uint32_t> pieces;
};

VkBuffer Upload(GuestBufferMemory& memory, std::uint64_t address, std::size_t bytes, bool addressable = false) {
    memory.AddReadable(address, bytes);
    memory.Upload(addressable);
    std::uint32_t adjustment = 0;
    return memory.Descriptor(address, bytes, adjustment).buffer;
}

VkBuffer Upload(GuestBufferMemory& memory, const Heap& heap, bool addressable = false) { return Upload(memory, heap.Address(), HeapBytes, addressable); }

std::vector<std::uint32_t> Uploaded(const Context& context, GuestBufferMemory& memory, const Heap& heap) {
    std::uint32_t adjustment = 0;
    const auto descriptor = memory.Descriptor(heap.Address(), HeapBytes, adjustment);
    AgcDriver::Graphics::Buffer readback(context, static_cast<std::size_t>(descriptor.range), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    AgcDriver::Graphics::CommandBatch batch(context);
    AgcDriver::Graphics::RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    AgcDriver::Graphics::CopyBuffer(context, batch.Handle(), descriptor.buffer, descriptor.offset, readback.Handle(), 0, descriptor.range);
    batch.SubmitAndWait();
    readback.Invalidate();
    std::vector<std::uint32_t> words(static_cast<std::size_t>(descriptor.range) / sizeof(std::uint32_t));
    std::memcpy(words.data(), readback.Bytes().data(), words.size() * sizeof(std::uint32_t));
    return words;
}

void Expect(const Context& context, GuestBufferMemory& memory, const Heap& heap, std::size_t storedAt = HeapBytes) {
    const auto words = Uploaded(context, memory, heap);
    for (std::size_t index = 0; index < words.size(); ++index) {
        const auto offset = index * sizeof(std::uint32_t);
        Require(words[index] == (offset == storedAt ? Stored : heap.At(offset)), "an upload does not hold the bytes of its heap");
    }
}

void Unchanged(const Context& context) {
    Heap heap;
    GuestBufferMemory first(context), second(context);
    Require(Upload(first, heap) == Upload(second, heap), "an unchanged heap was copied again");
    Expect(context, second, heap);
}

void Written(const Context& context) {
    Heap heap;
    GuestBufferMemory before(context), after(context), again(context), later(context);
    const auto old = Upload(before, heap);
    heap.Words(LastPage)[5] = Stored;
    const auto fresh = Upload(after, heap);
    Require(fresh != old, "a heap with a CPU store kept its old upload");
    Expect(context, before, heap);
    Expect(context, after, heap, LastPage + 20);
    Require(Upload(again, heap) == fresh, "a heap copied after a store was copied again");
    const std::array<std::uint32_t, 1> restored{Last};
    AgcDriver::GuestMemory::StoreOwnBytes(heap.Address() + LastPage + 20, std::as_bytes(std::span(restored)));
    Require(Upload(later, heap) != fresh, "a heap with a driver store kept its old upload");
    Expect(context, later, heap);
}

void Replaced(const Context& context) {
    Heap heap;
    VkBuffer old = VK_NULL_HANDLE;
    {
        GuestBufferMemory first(context);
        old = Upload(first, heap);
    }
    heap.Words(LastPage)[5] = Stored;
    GuestBufferMemory second(context);
    Require(Upload(second, heap) == old, "a stale upload above the budget was kept while its successor was allocated");
    Expect(context, second, heap, LastPage + 20);
}

class CountedMemory {
public:
    explicit CountedMemory(const Context& source) : context(source) {
        allocate = context.Resolved(&DeviceFunctions::allocateMemory, "vkAllocateMemory");
        if (context.functions != nullptr) functions = *context.functions;
        functions.allocateMemory = Allocate;
        context.functions = &functions;
        context.bufferPool.reset();
        AgcDriver::Graphics::GetBufferPool(context);
        allocations = 0;
    }

    ~CountedMemory() { AgcDriver::Graphics::ClearUploadCopies(context.device); }

    CountedMemory(const CountedMemory&) = delete;
    CountedMemory& operator=(const CountedMemory&) = delete;

    const Context& Counted() const { return context; }
    static std::size_t Allocations() { return allocations; }

private:
    static VkResult VKAPI_CALL Allocate(VkDevice device, const VkMemoryAllocateInfo* info, const VkAllocationCallbacks* callbacks, VkDeviceMemory* memory) {
        ++allocations;
        return allocate(device, info, callbacks, memory);
    }

    static inline PFN_vkAllocateMemory allocate = nullptr;
    static inline std::size_t allocations = 0;
    DeviceFunctions functions{};
    Context context;
};

void Shortened(const Context& context) {
    Heap heap;
    heap.Map(LastPage - Page, First);
    const CountedMemory memory(context);
    {
        GuestBufferMemory first(memory.Counted());
        Upload(first, heap);
    }
    const auto allocations = CountedMemory::Allocations();
    Require(allocations != 0, "the memory of an upload was not counted");
    heap.Unmap(LastPage);
    GuestBufferMemory second(memory.Counted());
    Upload(second, heap);
    Require(CountedMemory::Allocations() == allocations, "a stale upload above the budget was kept while a shorter one of its heap was allocated");
    Expect(context, second, heap);
}

void Remapped(const Context& context) {
    Heap heap;
    GuestBufferMemory before(context), filled(context), emptied(context);
    const auto old = Upload(before, heap);
    heap.Map(MiddlePage, Stored);
    const auto fresh = Upload(filled, heap);
    Require(fresh != old, "a piece mapped into a hole kept the old upload");
    Expect(context, filled, heap);
    heap.Unmap(0);
    Require(Upload(emptied, heap) != fresh, "an unmapped piece kept the old upload");
    Expect(context, emptied, heap);
}

void OneKept(const Context& context) {
    Heap heap, other;
    GuestBufferMemory first(context), second(context), third(context);
    const auto old = Upload(first, heap);
    Upload(second, other);
    Require(Upload(third, heap) != old, "two heaps above the budget were kept");
    Expect(context, third, heap);
}

void Addressed(const Context& context) {
    Heap heap;
    GuestBufferMemory bound(context), addressed(context), addressedFresh(context), boundFresh(context);
    const auto old = Upload(bound, heap);
    Require(Upload(addressed, heap, true) == old, "a heap read through addresses was copied beside its bound upload");
    Expect(context, addressed, heap);
    heap.Words(LastPage)[5] = Stored;
    const auto fresh = Upload(addressedFresh, heap, true);
    Require(fresh != old, "a heap with a CPU store kept its old upload for reads through addresses");
    Require(Upload(boundFresh, heap) == fresh, "a bound heap was copied beside its upload for reads through addresses");
    Expect(context, boundFresh, heap, LastPage + 20);
}

void WithoutAddresses(const Context& source) {
    Heap heap;
    auto context = source;
    context.bufferDeviceAddress = false;
    GuestBufferMemory first(context), second(context);
    Require(Upload(first, heap) == Upload(second, heap), "an unchanged heap was copied again on a device without buffer addresses");
    Expect(context, second, heap);
}

thread_local bool walksCounted = false;
std::size_t walks = 0;

void CountWalk(int point) {
    if (point == 1 && walksCounted) ++walks;
}

void WithinCollectEpoch(const Context& context) {
    Heap heap;
    std::vector<std::unique_ptr<GuestBufferMemory>> memories;
    const auto upload = [&] {
        memories.push_back(std::make_unique<GuestBufferMemory>(context));
        return Upload(*memories.back(), heap);
    };
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto old = upload();
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(upload() == old, "an unchanged heap was copied again in the next collect epoch");
    walks = 0;
    walksCounted = true;
    AgcDriver::GuestMemory::SetObservationHookForTest(CountWalk);
    const bool kept = upload() == old && upload() == old;
    AgcDriver::GuestMemory::SetObservationHookForTest(nullptr);
    walksCounted = false;
    Require(kept, "an unchanged heap was copied again within a collect epoch");
    Require(walks == 0, "an unchanged heap was walked again within a collect epoch");
    const std::array<std::uint32_t, 1> restored{Stored};
    AgcDriver::GuestMemory::StoreOwnBytes(heap.Address() + LastPage + 20, std::as_bytes(std::span(restored)));
    const auto stored = upload();
    Require(stored != old, "a heap with a driver store within a collect epoch kept its old upload");
    Expect(context, *memories.back(), heap, LastPage + 20);
    heap.Words(LastPage)[5] = Last;
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(upload() != stored, "a heap with a CPU store kept its old upload in the next collect epoch");
    Expect(context, *memories.back(), heap);
}

class DuringRead {
public:
    DuringRead(std::uint64_t address, std::function<void()> run) : previous(AgcDriver::GuestMemory::CurrentFlushHook()) {
        at = address;
        action = std::move(run);
        AgcDriver::GuestMemory::SetFlushHook(&Flush);
    }

    ~DuringRead() {
        AgcDriver::GuestMemory::SetFlushHook(previous);
        action = nullptr;
    }

    DuringRead(const DuringRead&) = delete;
    DuringRead& operator=(const DuringRead&) = delete;

    static bool Ran() { return !action; }

private:
    static void Flush(std::uint64_t address, std::size_t bytes) {
        if (!action || at < address || at - address >= bytes) return;
        std::exchange(action, nullptr)();
    }

    void (*previous)(std::uint64_t, std::size_t);
    static inline std::uint64_t at = 0;
    static inline std::function<void()> action;
};

void WrittenDuringCopy(const Context& context) {
    Heap heap;
    GuestBufferMemory first(context), second(context);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    VkBuffer old = VK_NULL_HANDLE;
    {
        const DuringRead store(heap.Address() + LastPage, [&] { heap.Words(0)[5] = Stored; });
        old = Upload(first, heap);
        Require(DuringRead::Ran(), "the test did not store into the heap while it was copied");
    }
    Expect(context, first, heap);
    Require(Upload(second, heap) != old, "a heap written while it was copied kept that copy within a collect epoch");
    Expect(context, second, heap, 20);
}

void OnOwnThread(const Context& context, void (*run)(const Context&)) {
    std::exception_ptr failure;
    std::thread([&] {
        try {
            run(context);
        } catch (...) {
            failure = std::current_exception();
        }
    }).join();
    if (failure) std::rethrow_exception(failure);
}

void BesideUnwatched(const Context& context) {
    Heap heap, unwatched;
    GuestBufferMemory first(context), second(context), third(context);
    const auto old = Upload(first, heap);
    AgcDriver::GuestMemory::Unwatch(unwatched.Address() + LastPage, Page);
    Upload(second, unwatched);
    Expect(context, second, unwatched);
    Require(Upload(third, heap) == old, "a heap whose stores are not seen took the place of a kept one");
    Expect(context, third, heap);
}

void BesideSmall(const Context& context) {
    Heap heap, small;
    for (std::size_t page = 2; page < HeapPages; page += 2) small.Map(page * Page, First);
    GuestBufferMemory single(context), whole(context), repeated(context), kept(context), replaced(context), added(context), newest(context);
    const auto oldSmall = Upload(single, small.Address(), Page);
    const auto old = Upload(whole, heap);
    Require(Upload(repeated, small.Address(), Page) == oldSmall, "a heap above the budget evicted a small upload");
    std::vector<std::unique_ptr<GuestBufferMemory>> others;
    VkBuffer last = VK_NULL_HANDLE;
    for (std::size_t page = 2; page < HeapPages; page += 2) {
        others.push_back(std::make_unique<GuestBufferMemory>(context));
        last = Upload(*others.back(), small.Address() + page * Page, Page);
    }
    Require(Upload(kept, heap) == old, "small uploads evicted a heap above the budget");
    heap.Words(LastPage)[5] = Stored;
    Require(Upload(replaced, heap) != old, "a heap with a CPU store kept its old upload beside small ones");
    Upload(added, small.Address(), Page);
    Require(Upload(newest, small.Address() + (HeapPages - 2) * Page, Page) == last, "a small upload was evicted after a heap above the budget was replaced");
}

void AtEntryLimit(const Context& context) {
    constexpr std::size_t Entries = 256;
    constexpr std::size_t Bytes = 1024;
    Heap heap, small;
    for (std::size_t page = 1; page < (Entries + 1) * Bytes / Page + 1; ++page) small.Map(page * Page, First);
    std::vector<std::unique_ptr<GuestBufferMemory>> memories;
    const auto upload = [&](std::size_t index) {
        memories.push_back(std::make_unique<GuestBufferMemory>(context));
        return Upload(*memories.back(), small.Address() + index * Bytes, Bytes);
    };
    std::vector<VkBuffer> buffers;
    for (std::size_t index = 0; index < Entries; ++index) buffers.push_back(upload(index));
    Require(upload(0) == buffers[0] && upload(1) == buffers[1], "the upload cache holds fewer small uploads than the test expects");
    memories.push_back(std::make_unique<GuestBufferMemory>(context));
    Upload(*memories.back(), heap);
    upload(Entries);
    Require(upload(3) == buffers[3], "a heap above the budget took the place of a small upload");
    Require(upload(2) != buffers[2], "the upload cache holds more small uploads than the test expects");
}

void Idle(const Context& context) {
    Heap heap;
    GuestBufferMemory first(context), used(context), again(context), released(context);
    const auto old = Upload(first, heap);
    for (int present = 0; present < 7; ++present) Recorder::CountPresent();
    Require(Upload(used, heap) == old, "a heap used within eight presents was released");
    for (int present = 0; present < 7; ++present) Recorder::CountPresent();
    Require(Upload(again, heap) == old, "a use did not keep the heap for eight more presents");
    for (int present = 0; present < 8; ++present) Recorder::CountPresent();
    Require(Upload(released, heap) != old, "a heap unused for eight presents was kept");
    Expect(context, released, heap);
}

void Cleared(const Context& context) {
    Heap heap;
    GuestBufferMemory first(context), second(context);
    const auto old = Upload(first, heap);
    AgcDriver::Graphics::ClearUploadCopies(context.device);
    Require(Upload(second, heap) != old, "a cleared upload cache kept a heap above the budget");
    AgcDriver::Graphics::ClearUploadCopies(context.device);
    for (int present = 0; present < 8; ++present) Recorder::CountPresent();
}

void Off(const Context& context) {
    Heap heap;
    GuestBufferMemory first(context), second(context);
    Require(Upload(first, heap) != Upload(second, heap), "an upload was kept without an upload cache");
    Expect(context, second, heap);
}

void Set(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

}

int main(int argc, char** argv) {
    try {
        const bool off = argc > 1 && std::string_view(argv[1]) == "--off";
        Set("APS5_NO_LEASE_MIRROR", "1");
        Set("APS5_UPLOAD_CACHE_MIB", off ? "0" : "1");
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Require(AgcDriver::GuestMemory::WriteWatched(), "guest memory has no write watch");
        auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        context.hostImportAlignment = 0;
        struct Case {
            const char* name;
            void (*run)(const Context&);
        };
        const std::vector<Case> cases = off ? std::vector<Case>{{"no upload cache", Off}} : std::vector<Case>{
            {"unchanged heap", Unchanged},
            {"heap with stores", Written},
            {"heap with a stale upload", Replaced},
            {"shortened heap with a stale upload", Shortened},
            {"heap with remapped pieces", Remapped},
            {"two heaps", OneKept},
            {"heap read through addresses", Addressed},
            {"heap on a device without buffer addresses", WithoutAddresses},
            {"heap used again within a collect epoch", [](const Context& context) { OnOwnThread(context, WithinCollectEpoch); }},
            {"heap written while it is copied", [](const Context& context) { OnOwnThread(context, WrittenDuringCopy); }},
            {"heap beside an unwatched one", BesideUnwatched},
            {"heap beside small uploads", BesideSmall},
            {"heap beside as many small uploads as are kept", AtEntryLimit},
            {"idle heap", Idle},
            {"cleared upload cache", Cleared},
        };
        std::size_t passed = 0;
        for (const auto& [name, run] : cases) {
            try {
                run(context);
                ++passed;
            } catch (const std::exception& error) {
                std::fprintf(stderr, "%s failed: %s\n", name, error.what());
            }
        }
        std::printf("%zu of %zu oversized upload cases passed\n", passed, cases.size());
        return passed == cases.size() ? 0 : 1;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
