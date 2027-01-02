#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ReferenceStorage.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

namespace Graphics = AgcDriver::Graphics;
using AgcDriver::AllocationCounts;
using AgcDriver::AllocationPool;
using AgcDriver::PerformanceTrace;
using Clock = std::chrono::steady_clock;

constexpr std::uint64_t KiB = 1024;
constexpr std::uint64_t MiB = KiB * KiB;
constexpr VkBufferUsageFlags Usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
constexpr std::uint32_t Lanes = 64;
constexpr std::uint32_t BufferBytes = Lanes * 4u;
constexpr std::uint32_t ComputeQueue = 0x20;
constexpr std::size_t BlockBytes = 65536;

alignas(256) constexpr std::array<std::uint32_t, 5> StoreOne{0x34020082u, 0x4a040081u, 0xe0701000u, 0x80000201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 5> StoreTwo{0x34020082u, 0x4a040082u, 0xe0701000u, 0x80000201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 5> StoreThree{0x34020082u, 0x4a040083u, 0xe0701000u, 0x80000201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 5> StoreFour{0x34020082u, 0x4a040084u, 0xe0701000u, 0x80000201u, 0xbf810000u};
const std::array<const std::uint32_t*, 4> StoreCodes{StoreOne.data(), StoreTwo.data(), StoreThree.data(), StoreFour.data()};

void Check(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error("device allocations summary: " + message);
}

std::size_t Index(AllocationPool pool) {
    return static_cast<std::size_t>(pool);
}

std::string Describe(const AllocationCounts& counts) {
    return std::to_string(counts.allocations) + " allocations of " + std::to_string(counts.allocatedBytes) + " bytes, " + std::to_string(counts.frees) + " frees of " + std::to_string(counts.freedBytes) + " bytes";
}

AllocationCounts Delta(const AgcDriver::Allocations& before, AllocationPool pool) {
    return AgcDriver::AllocationsSince(PerformanceTrace::AllocationTotals(), before)[Index(pool)];
}

void ExpectCounts(const AllocationCounts& actual, const AllocationCounts& expected, const std::string& what) {
    Check(actual.allocations == expected.allocations && actual.allocatedBytes == expected.allocatedBytes && actual.frees == expected.frees && actual.freedBytes == expected.freedBytes,
          what + ": counted " + Describe(actual) + ", expected " + Describe(expected));
}

std::vector<std::string> SummaryLines(const std::filesystem::path& directory, std::string_view marker, std::size_t count) {
    std::ifstream file(directory / "aps5-summary.jsonl");
    std::string line;
    std::vector<std::string> found;
    while (std::getline(file, line)) {
        if (line.find(marker) == std::string::npos) continue;
        std::cout << line << '\n';
        found.push_back(line);
    }
    Check(found.size() == count, "the runtime wrote " + std::to_string(found.size()) + " summary lines with " + std::string(marker) + ", not " + std::to_string(count));
    return found;
}

std::string PoolObject(const std::string& line, std::string_view field, AllocationPool pool) {
    const auto open = line.find("\"" + std::string(field) + "\":{");
    Check(open != std::string::npos, "the summary line has no " + std::string(field) + ": " + line);
    const auto close = line.find("}}", open);
    const auto name = "\"" + std::string(AgcDriver::AllocationPoolNames[Index(pool)]) + "\":{";
    const auto at = line.find(name, open);
    Check(at != std::string::npos && at < close, "the summary line's " + std::string(field) + " has no " + name + ": " + line);
    const auto end = line.find('}', at);
    return line.substr(at + name.size() - 1, end - at - name.size() + 2);
}

double Value(const std::string& object, std::string_view key) {
    const auto at = object.find("\"" + std::string(key) + "\":");
    Check(at != std::string::npos, "no " + std::string(key) + " in " + object);
    return std::strtod(object.c_str() + at + key.size() + 3, nullptr);
}

double Presents(const std::string& line) {
    const auto at = line.find("\"presents\":");
    Check(at != std::string::npos, "the summary line has no presents: " + line);
    return std::strtod(line.c_str() + at + 11, nullptr);
}

AllocationCounts LineCounts(const std::string& line, AllocationPool pool) {
    const auto object = PoolObject(line, "device_allocations", pool);
    const auto read = [&](std::string_view key) {
        const auto at = object.find("\"" + std::string(key) + "\":");
        Check(at != std::string::npos, "no " + std::string(key) + " in " + object);
        const auto* first = object.data() + at + key.size() + 3;
        const auto* last = object.data() + object.size();
        std::uint64_t value = 0;
        const auto [end, error] = std::from_chars(first, last, value);
        Check(error == std::errc() && end != first && end != last && (*end == ',' || *end == '}'), std::string(key) + " is not an unsigned integer in " + object);
        return value;
    };
    return {read("allocations"), read("allocated_bytes"), read("frees"), read("freed_bytes")};
}

void CheckLine(const std::string& line, AllocationPool pool, const AllocationCounts& expected, const std::string& what) {
    ExpectCounts(LineCounts(line, pool), expected, what + " in the summary line");
    const auto presents = Presents(line);
    Check(presents > 0, "the summary line has no presents: " + line);
    const auto perPresent = PoolObject(line, "device_allocations_per_present", pool);
    const std::array<std::pair<std::string_view, std::uint64_t>, 4> values{{{"allocations", expected.allocations}, {"allocated_bytes", expected.allocatedBytes}, {"frees", expected.frees}, {"freed_bytes", expected.freedBytes}}};
    for (const auto& [key, value] : values) {
        const auto rate = Value(perPresent, key);
        Check(std::fabs(rate * presents - static_cast<double>(value)) <= 0.01 * static_cast<double>(value) + 0.01, what + ": " + std::string(key) + " per present " + std::to_string(rate) + " times " + std::to_string(presents) + " presents is not " + std::to_string(value) + ": " + line);
    }
}

void CheckPoolOrder(const std::string& line) {
    for (const auto field : {std::string_view("device_allocations"), std::string_view("device_allocations_per_present")}) {
        const auto open = line.find("\"" + std::string(field) + "\":{");
        Check(open != std::string::npos, "the summary line has no " + std::string(field) + ": " + line);
        std::size_t previous = open;
        for (const auto name : AgcDriver::AllocationPoolNames) {
            const auto at = line.find("\"" + std::string(name) + "\":{\"allocations\":", previous);
            Check(at != std::string::npos && at > previous, std::string(field) + " does not list " + std::string(name) + " in order with allocations first: " + line);
            const auto object = line.substr(at, line.find('}', at) - at);
            const auto allocated = object.find("\"allocated_bytes\":");
            const auto frees = object.find("\"frees\":");
            const auto freed = object.find("\"freed_bytes\":");
            Check(allocated != std::string::npos && frees != std::string::npos && freed != std::string::npos && allocated < frees && frees < freed, std::string(field) + "." + std::string(name) + " does not hold allocations, allocated_bytes, frees and freed_bytes in order: " + line);
            previous = at;
        }
    }
}

std::vector<std::byte> Pattern(std::size_t bytes) {
    std::vector<std::byte> pattern(bytes);
    for (std::size_t index = 0; index < bytes; ++index) pattern[index] = static_cast<std::byte>(index * 7u);
    return pattern;
}

AllocationCounts ReferenceStorageChurn() {
    const auto start = Clock::now();
    const auto idle = start + Graphics::ReferenceStorage::IdleLimit + std::chrono::seconds(1);
    constexpr std::uint64_t SixteenBytes = 16 * KiB;
    constexpr std::uint64_t LargeBytes = 128 * KiB;
    constexpr std::uint64_t EvictedBytes = 32 * KiB;
    const auto sixteen = Pattern(SixteenBytes);
    const auto eight = Pattern(8 * KiB);
    const auto large = Pattern(LargeBytes);
    const auto thirtyTwo = Pattern(EvictedBytes);
    Graphics::ReferenceStorage store(64 * KiB);
    auto first = store.Copy(sixteen, start);
    Check(first.size() == sixteen.size() && std::memcmp(first.data(), sixteen.data(), sixteen.size()) == 0, "a reference copy lost its bytes");
    const auto* held = first.data();
    store.Return(std::move(first), start);
    auto reused = store.Copy(eight, start);
    Check(reused.data() == held, "a smaller reference did not reuse the held storage");
    store.Return(std::move(reused), start);
    store.Return(store.Copy(large, start), start);
    Check(store.ReleaseIdle(idle) == SixteenBytes, "the idle 16 KiB reference was not released");
    Graphics::ReferenceStorage small(EvictedBytes);
    auto older = small.Copy(thirtyTwo, start);
    auto newer = small.Copy(thirtyTwo, start);
    small.Return(std::move(older), start);
    small.Return(std::move(newer), start);
    Check(small.IdleCount() == 1, "the byte limit kept both 32 KiB references");
    Check(small.ReleaseIdle(idle) == EvictedBytes, "the idle 32 KiB reference was not released");
    constexpr std::uint64_t Churned = SixteenBytes + LargeBytes + 2 * EvictedBytes;
    return {4, Churned, 4, Churned};
}

std::filesystem::path TraceDirectory() {
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-device-allocations-" + std::to_string(Clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
#ifdef _WIN32
    Check(_wputenv_s(L"APS5_TRACE_DIR", directory.c_str()) == 0, "could not set the trace directory");
#else
    Check(setenv("APS5_TRACE_DIR", directory.c_str(), 1) == 0, "could not set the trace directory");
#endif
    return directory;
}

int Unrecorded() {
    Check(!PerformanceTrace::Configured(), "run without a trace switch");
    const auto before = PerformanceTrace::AllocationTotals();
    ReferenceStorageChurn();
    auto device = OpenVulkanTestDevice();
    if (device) {
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        { Graphics::Buffer buffer(context, 3 * MiB, Usage); }
        { Graphics::Buffer buffer(context, 256 * KiB, Usage); }
    }
    const auto after = PerformanceTrace::AllocationTotals();
    for (std::size_t index = 0; index < after.size(); ++index) ExpectCounts(AgcDriver::AllocationsSince(after, before)[index], {}, std::string(AgcDriver::AllocationPoolNames[index]) + " without a trace switch");
    std::puts("device allocations summary: nothing is counted while no trace records");
    return 0;
}

class GuestBlock {
public:
    explicit GuestBlock(std::uint64_t size) : bytes(size) {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(64 * KiB, bytes));
#endif
        Check(block != nullptr, "cannot allocate a guest block");
        std::memset(block, 0, bytes);
        GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block)); }

private:
    std::uint8_t* block = nullptr;
    std::uint64_t bytes = 0;
};

int Window() {
    const auto directory = TraceDirectory();
    auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
    if (context.hostImportAlignment == 0) {
        std::puts("skipped, the device does not import guest memory");
        return VulkanTestSkipped;
    }
    GuestBlock guest(MiB);
    { Graphics::Buffer primer(context, 7 * MiB, Usage); }
    { Graphics::DeviceBuffer devicePrimer(context, 16 * MiB, Usage); }
    { Graphics::Buffer smallPrimer(context, 256 * KiB, Usage); }
    Graphics::ClearHostImports(device->Device());
    const auto pool = Graphics::GetBufferPool(context);
    const auto blocks = pool->SlabBlocks();
    std::vector<std::unique_ptr<Graphics::Buffer>> filled;
    while (pool->SlabBlocks() == blocks) {
        Check(filled.size() < 4096, "small buffers never opened a slab block");
        filled.push_back(std::make_unique<Graphics::Buffer>(context, 256 * KiB, Usage));
    }
    const auto slots = Graphics::BufferPool::SlabBlockBytes(256 * KiB) / (256 * KiB);
    for (std::uint64_t slot = 1; slot < slots; ++slot) filled.push_back(std::make_unique<Graphics::Buffer>(context, 256 * KiB, Usage));
    Check(pool->SlabBlocks() == blocks + 1, "filling the newest slab block opened another one");
    Check(filled.size() > slots, "the newest slab block holds every filling buffer, so no older buffer is left to release after it");
    PerformanceTrace::Present(1, 1, nullptr);
    Check(PerformanceTrace::Recording(), "the first present did not open the window");
    auto before = PerformanceTrace::AllocationTotals();
    {
        auto first = std::make_unique<Graphics::Buffer>(context, 3 * MiB, Usage);
        ExpectCounts(Delta(before, AllocationPool::BufferPool), {1, 3 * MiB, 0, 0}, "a buffer the pool could not serve");
        first.reset();
        ExpectCounts(Delta(before, AllocationPool::BufferPool), {1, 3 * MiB, 1, 7 * MiB}, "a returned buffer that evicted the pool's only retained buffer");
        const auto reused = PerformanceTrace::AllocationTotals();
        auto again = std::make_unique<Graphics::Buffer>(context, 3 * MiB, Usage);
        ExpectCounts(Delta(reused, AllocationPool::BufferPool), {}, "a buffer reused from the pool");
        again.reset();
        ExpectCounts(Delta(reused, AllocationPool::BufferPool), {}, "a reused buffer returned to an empty pool slot");
        auto larger = std::make_unique<Graphics::Buffer>(context, 5 * MiB, Usage);
        larger.reset();
        ExpectCounts(Delta(before, AllocationPool::BufferPool), {2, 3 * MiB + 5 * MiB, 2, 7 * MiB + 3 * MiB}, "a second unserved buffer that evicted the reused one");
        const auto slabbed = PerformanceTrace::AllocationTotals();
        auto slab = std::make_unique<Graphics::Buffer>(context, 256 * KiB, Usage);
        ExpectCounts(Delta(slabbed, AllocationPool::BufferPool), {1, Graphics::BufferPool::SlabBlockBytes(256 * KiB), 0, 0}, "a small buffer that opened a slab block");
        const auto emptied = PerformanceTrace::AllocationTotals();
        slab.reset();
        for (std::uint64_t slot = 0; slot <= slots; ++slot) filled.pop_back();
        ExpectCounts(Delta(emptied, AllocationPool::BufferPool), {0, 0, 1, Graphics::BufferPool::SlabBlockBytes(256 * KiB)}, "a second empty slab block of one size, which the pool frees");
        const auto deviced = PerformanceTrace::AllocationTotals();
        auto scratch = std::make_unique<Graphics::DeviceBuffer>(context, 6 * MiB, Usage);
        ExpectCounts(Delta(deviced, AllocationPool::BufferPool), {1, 6 * MiB, 0, 0}, "a device buffer the pool could not serve");
        scratch.reset();
        ExpectCounts(Delta(deviced, AllocationPool::BufferPool), {1, 6 * MiB, 1, 16 * MiB}, "a returned device buffer that evicted the device tier's only retained buffer");
    }
    const auto slabBytes = Graphics::BufferPool::SlabBlockBytes(256 * KiB);
    const AllocationCounts pooled{4, 3 * MiB + 5 * MiB + slabBytes + 6 * MiB, 4, 7 * MiB + 3 * MiB + slabBytes + 16 * MiB};
    const auto references = ReferenceStorageChurn();
    ExpectCounts(Delta(before, AllocationPool::ReferenceStorage), references, "reference storage copies");
    std::uint64_t imported = 0;
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        const auto* import = Graphics::HostImportFor(context, guest.Address(), 4096, Graphics::ImportRequester::Build);
        Check(import != nullptr, "the guest block was not imported");
        imported = import->bytes;
    }
    ExpectCounts(Delta(before, AllocationPool::HostImport), {1, imported, 0, 0}, "a host import");
    Graphics::ClearHostImports(device->Device());
    const AllocationCounts imports{1, imported, 1, imported};
    ExpectCounts(Delta(before, AllocationPool::HostImport), imports, "a host import and its release");
    ExpectCounts(Delta(before, AllocationPool::StagingShadow), {}, "staging shadows of a run that staged nothing");
    PerformanceTrace::Present(1, 1, nullptr);
    PerformanceTrace::Present(1, 1, nullptr);
    PerformanceTrace::StopOutput();
    filled.clear();
    const auto line = SummaryLines(directory, "\"window\"", 1).front();
    CheckPoolOrder(line);
    CheckLine(line, AllocationPool::BufferPool, pooled, "buffer pool");
    CheckLine(line, AllocationPool::ReferenceStorage, references, "reference storage");
    CheckLine(line, AllocationPool::HostImport, imports, "host imports");
    CheckLine(line, AllocationPool::StagingShadow, {}, "staging shadows");
    std::filesystem::remove_all(directory);
    std::puts("device allocations summary: a window counts the pool, reference storage and host import churn");
    return 0;
}

std::uint32_t* NewBlock() {
#ifdef _WIN32
    auto* block = static_cast<std::uint32_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
    auto* block = static_cast<std::uint32_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
    Check(block != nullptr, "cannot allocate a staged block");
    std::memset(block, 0, BlockBytes);
    GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    return block;
}

void Register(const std::uint32_t* code) {
    Shader shader{};
    shader.file_header = 0x34333231;
    shader.version = 0x18;
    shader.header_size = sizeof(Shader);
    shader.shader_size = static_cast<std::uint32_t>(sizeof(StoreOne));
    shader.code = code;
    AgcDriverRegisterShader_nid_postfix(&shader);
}

void StagedRun(const std::array<std::uint32_t*, 4>& staged) {
    std::vector<std::uint32_t> words{0xc0037600u, 0x207u, Lanes, 1u, 1u, 0xc0017600u, 0x213u, 4u << 1u};
    for (std::size_t build = 0; build < StoreCodes.size(); ++build) {
        std::memset(staged[build], 0xff, BufferBytes);
        const auto data = reinterpret_cast<std::uintptr_t>(staged[build]);
        const auto codeAddress = reinterpret_cast<std::uintptr_t>(StoreCodes[build]);
        words.insert(words.end(), {0xc0047600u, 0x240u, static_cast<std::uint32_t>(data), static_cast<std::uint32_t>((data >> 32u) & 0xffffu), BufferBytes, 0x31016facu});
        words.insert(words.end(), {0xc0027600u, 0x20cu, static_cast<std::uint32_t>(codeAddress >> 8u), static_cast<std::uint32_t>(codeAddress >> 40u), 0xc0031500u, 1u, 1u, 1u, 0x8041u});
    }
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Check(sceAgcDriverSubmitAcb(ComputeQueue, &packet) == 0, "submission failed");
    AgcDriverWaitIdle_nid_postfix();
    for (std::size_t build = 0; build < StoreCodes.size(); ++build) {
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(staged[build]), BufferBytes);
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            const auto value = std::atomic_ref<std::uint32_t>(staged[build][lane]).load(std::memory_order_acquire);
            Check(value == lane + static_cast<std::uint32_t>(build) + 1u, "staged build " + std::to_string(build + 1) + ": lane " + std::to_string(lane) + " is " + std::to_string(value));
        }
    }
}

AllocationCounts ShadowsOnceOneReleased(const AgcDriver::Allocations& before) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    const auto settled = [](const AllocationCounts& counts) {
        return counts.frees != 0 && counts.allocatedBytes == counts.allocations * BufferBytes && counts.freedBytes == counts.frees * BufferBytes;
    };
    auto shadows = Delta(before, AllocationPool::StagingShadow);
    while (!settled(shadows) && shadows.allocations != 0 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        shadows = Delta(before, AllocationPool::StagingShadow);
    }
    return shadows;
}

std::array<std::uint32_t*, 4> NewBlocks() {
    std::array<std::uint32_t*, 4> blocks{};
    for (auto& block : blocks) block = NewBlock();
    return blocks;
}

int Staging() {
    const auto directory = TraceDirectory();
    {
        const auto probe = OpenVulkanTestDevice();
        if (!probe) return VulkanTestSkipped;
    }
    for (const auto* code : StoreCodes) Register(code);
    StagedRun(NewBlocks());
    const auto staged = NewBlocks();
    const auto refused = NewBlocks();
    PerformanceTrace::Present(1, 1, nullptr);
    Check(PerformanceTrace::Recording(), "the first present did not open the window");
    const auto before = PerformanceTrace::AllocationTotals();
    StagedRun(staged);
    const auto shadows = ShadowsOnceOneReleased(before);
    Check(shadows.allocations >= StoreCodes.size(), "a run that staged the written buffers of four builds made fewer than four staging shadows: " + Describe(shadows));
    Check(shadows.allocatedBytes == shadows.allocations * BufferBytes && shadows.freedBytes == shadows.frees * BufferBytes, "staging shadows of the 256-byte written buffers were not counted at their size: " + Describe(shadows));
    Check(shadows.frees != 0, "no staging shadow of the run was released inside the window: " + Describe(shadows));
    Check(shadows.frees <= shadows.allocations, "more staging shadows were freed than made: " + Describe(shadows));
    const auto beforeRefusal = PerformanceTrace::AllocationTotals();
    const auto refusals = Graphics::StagingShadowsRefused();
    Graphics::SetDeviceLocalFullForTests(true);
    try {
        StagedRun(refused);
    } catch (...) {
        Graphics::SetDeviceLocalFullForTests(false);
        throw;
    }
    Graphics::SetDeviceLocalFullForTests(false);
    Check(Graphics::StagingShadowsRefused() > refusals, "a full device-local heap did not refuse the staging shadows");
    const auto afterRefusal = Delta(beforeRefusal, AllocationPool::StagingShadow);
    Check(afterRefusal.allocations == 0 && afterRefusal.allocatedBytes == 0, "a refused staging shadow was counted as an allocation: " + Describe(afterRefusal));
    const auto total = Delta(before, AllocationPool::StagingShadow);
    PerformanceTrace::Present(1, 1, nullptr);
    PerformanceTrace::Present(1, 1, nullptr);
    PerformanceTrace::StopOutput();
    const auto line = SummaryLines(directory, "\"window\"", 1).front();
    const auto counted = LineCounts(line, AllocationPool::StagingShadow);
    Check(counted.allocations == total.allocations && counted.allocatedBytes == total.allocatedBytes, "the summary line's staging shadow allocations differ from those the run made: " + Describe(counted) + " against " + Describe(total));
    Check(counted.frees >= total.frees && counted.frees <= counted.allocations, "the summary line's staging shadow frees are outside the run's: " + Describe(counted) + " against " + Describe(total));
    Check(counted.freedBytes == counted.frees * BufferBytes, "the summary line's freed staging shadows were not counted at their size: " + Describe(counted));
    CheckLine(line, AllocationPool::StagingShadow, counted, "staging shadows");
    LibcRunShutdown_nid_postfix();
    std::filesystem::remove_all(directory);
    std::printf("device allocations summary: %s\n", Describe(total).c_str());
    return 0;
}

int Interval() {
    const auto directory = TraceDirectory();
    PerformanceTrace::Present(1, 1, nullptr);
    auto opened = Clock::now();
    Check(PerformanceTrace::Recording(), "the first present did not open the interval");
    {
        Graphics::ReferenceStorage store(64 * KiB);
        const auto now = Clock::now();
        store.Return(store.Copy(Pattern(16 * KiB), now), now);
        Check(store.ReleaseIdle(now + Graphics::ReferenceStorage::IdleLimit + std::chrono::seconds(1)) == 16 * KiB, "the idle reference was not released");
    }
    std::this_thread::sleep_until(opened + std::chrono::milliseconds(1100));
    PerformanceTrace::Present(1, 1, nullptr);
    opened = Clock::now();
    std::this_thread::sleep_until(opened + std::chrono::milliseconds(1100));
    PerformanceTrace::Present(1, 1, nullptr);
    PerformanceTrace::StopOutput();
    const auto lines = SummaryLines(directory, "\"interval_start_s\"", 2);
    CheckPoolOrder(lines[0]);
    Check(lines[0].find("\"reference_storage\":{\"allocations\":1,\"allocated_bytes\":16384,\"frees\":1,\"freed_bytes\":16384}") != std::string::npos, "the first interval does not hold the reference copy made and released in it: " + lines[0]);
    CheckLine(lines[0], AllocationPool::ReferenceStorage, {1, 16 * KiB, 1, 16 * KiB}, "the interval that copied a reference");
    CheckLine(lines[1], AllocationPool::ReferenceStorage, {}, "the interval after it");
    std::filesystem::remove_all(directory);
    std::puts("device allocations summary: each interval counts only its own churn");
    return 0;
}

int Run(int argc, char** argv) {
    if (argc == 1) return Unrecorded();
    Check(argc == 2, "expected window, staging or interval");
    const std::string_view mode = argv[1];
    Check(PerformanceTrace::Configured(), "run with APS5_TRACE_FRAMES or APS5_TRACE_SUMMARY_EVERY set");
    if (mode == "window") return Window();
    if (mode == "staging") return Staging();
    if (mode == "interval") return Interval();
    throw std::invalid_argument("unknown mode " + std::string(mode));
}

}

int main(int argc, char** argv) {
    try {
        return Run(argc, argv);
    } catch (const std::exception& error) {
        PerformanceTrace::StopOutput();
        std::cerr << error.what() << '\n';
        try { LibcRunShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
