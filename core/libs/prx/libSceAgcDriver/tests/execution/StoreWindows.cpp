#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "VulkanTestDevice.hpp"
#include <SDL_loadso.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>

namespace {

constexpr std::uint32_t Lanes = 32;
constexpr std::uint32_t OutputBytes = Lanes * 4u;
constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t TableOffset = 48;
constexpr std::uint32_t TableRecords = 32;
constexpr std::uint32_t HolderRecords = 4;
constexpr std::uint32_t HolderBytes = HolderRecords * 16u;
constexpr std::uint32_t CutOffset = (HolderRecords - 1u) * 16u;
constexpr std::uint32_t WrappedAddKey = 0xfffffffdu;
constexpr std::uint32_t WrappedScaleKey = 0x05555556u;
constexpr std::uint32_t WrappedScaleOffset = 32u;
constexpr std::uint32_t FindBitOffset = 32u;
constexpr std::uint32_t InactiveKey = 40u;
constexpr std::uint32_t FormatBytes = 16u;
constexpr std::uint32_t BeyondRecordOffset = 64u;
constexpr std::uint32_t BeyondRecordIndex = BeyondRecordOffset / 16u;
constexpr std::uint32_t IndexedValue = 7u;
constexpr std::uint32_t CountRecordOffset = 0x800u;
constexpr std::uint32_t LiveCountOffset = 0x2000u;

alignas(256) constexpr std::array<std::uint32_t, 12> StoreCode{0x7e080500u, 0x9385ff04u, 0x00050010u, 0x9885b005u, 0xf4080200u, 0x0a000000u, 0x34020082u, 0xbf8cc07fu, 0xe0701000u, 0x80020001u, 0xbf810000u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 12> SelectedCode{0x7d880090u, 0x7e040283u, 0x02020481u, 0x7e080501u, 0x9885b004u, 0xf4080200u, 0x0a000000u, 0x34020082u, 0xbf8cc07fu, 0xe0701000u, 0x80020001u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 10> TableWriterCode{0xf4080200u, 0xfa000000u, 0xbf8cc07fu, 0x7e000202u, 0x7e020203u, 0x7e040204u, 0x7e060205u, 0xe07c0000u, 0x80020000u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 12> HolderCode{0xf4080100u, 0xfa000000u, 0x2c040085u, 0x4a040402u, 0x7e180502u, 0x8f0d840cu, 0x34020082u, 0xf4280202u, 0x1a000000u, 0xe0701000u, 0x80020001u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 13> AddendCode{0xf4080100u, 0xfa000000u, 0x2c040085u, 0x4a040402u, 0x7e180502u, 0x8f0d840cu, 0x810db00du, 0x34020082u, 0xf4280202u, 0x1a000000u, 0xe0701000u, 0x80020001u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 12> ScaleCode{0xf4080100u, 0xfa000000u, 0x2c040085u, 0x4a040402u, 0x7e180502u, 0x930db00cu, 0x34020082u, 0xf4280202u, 0x1a000000u, 0xe0701000u, 0x80020001u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 12> UnalignedCode{0xf4080100u, 0xfa000000u, 0x36040083u, 0x7e180502u, 0x8f0d840cu, 0x810db20du, 0x34020082u, 0xf4280202u, 0x1a000000u, 0xe0701000u, 0x80020001u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 12> FindBitCode{0xf4080100u, 0xfa000000u, 0x7e180500u, 0xbe8c130cu, 0x8f0d840cu, 0x810db00du, 0x34020082u, 0xf4280202u, 0x1a000000u, 0xe0701000u, 0x80020001u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 13> InactiveCode{0x2c040085u, 0x4a040402u, 0x7d8400a8u, 0xbefe036au, 0x36040083u, 0x7e080502u, 0xbefe03c1u, 0x9885b004u, 0xf4080200u, 0x0a000000u, 0xe0700000u, 0x80020200u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 17> InactiveSelectCode{0x7d880090u, 0x7e040283u, 0x02020481u, 0x2c040085u, 0x4a040402u, 0x7d8400a8u, 0xbefe036au, 0x38040280u, 0x7e080502u, 0xbefe03c1u, 0x9885b004u, 0xf4080200u, 0x0a000000u, 0xbf8cc07fu, 0xe0700000u, 0x80020200u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 12> FormatCode{0x7e080500u, 0x9385ff04u, 0x00050010u, 0x9885b005u, 0xf4080200u, 0x0a000000u, 0x34020082u, 0xbf8cc07fu, 0xe0100000u, 0x80020000u, 0xbf810000u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 20> CarriedSelectCode{0x36040083u, 0xbe830380u, 0x7d860090u, 0xbefe036au, 0x7e080502u, 0x9885b004u, 0xf4080200u, 0x0a000000u, 0xe0700000u, 0x80020200u, 0xbe94037eu, 0xbefe03c1u, 0x7e040202u, 0xbefe0314u, 0x36040083u, 0xbefe03c1u, 0x81038103u, 0xbf0a8203u, 0xbf85fff1u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 20> CarriedReadCode{0xbe960380u, 0xbe830380u, 0x7d8400a8u, 0xbefe036au, 0x9885b016u, 0xf4080200u, 0x0a000000u, 0xe0700000u, 0x80020200u, 0xbe94037eu, 0xbefe03c1u, 0x7e040202u, 0xbefe0314u, 0x7e040282u, 0x7e2c0502u, 0xbefe03c1u, 0x81038103u, 0xbf0a8203u, 0xbf85fff1u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 20> RereadCode{0x7e280500u, 0x8f148214u, 0xf4000180u, 0x28000000u, 0xbf0a8406u, 0xbf84000du, 0x7e0402a8u, 0xf4080200u, 0xfa000800u, 0xe0700000u, 0x80020200u, 0xbf8cc07fu, 0xf4000180u, 0x28000000u, 0x9885b006u, 0xf4080200u, 0x0a000000u, 0xe0700000u, 0x80020200u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 21> LiveBoundCode{0x7e0802c0u, 0xf4080300u, 0xfa000020u, 0xe0700000u, 0x80030400u, 0xbf8cc07fu, 0x2c040085u, 0x4a040402u, 0x7e060502u, 0xf4080200u, 0xfa000010u, 0xf4200184u, 0xfa000000u, 0xbf0a0603u, 0xbf840005u, 0x9885b003u, 0xf4080200u, 0x0a000000u, 0xe0700000u, 0x80020200u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 13> BoundedIndexCode{0xf4080100u, 0xfa000000u, 0x2c040085u, 0x4a040402u, 0x7e180502u, 0x8f0d840cu, 0xf4280202u, 0x1a000000u, 0x7e020287u, 0x7e060284u, 0xe0702000u, 0x80020103u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 13> BoundedOffsetCode{0xf4080100u, 0xfa000000u, 0x2c040085u, 0x4a040402u, 0x7e180502u, 0x8f0d840cu, 0xf4280202u, 0x1a000000u, 0x7e020287u, 0x7e0602c0u, 0xe0701000u, 0x80020103u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 13> UnboundedIndexCode{0xf4080100u, 0xfa000000u, 0x2c040085u, 0x4a040402u, 0x7e180502u, 0x8f0d840cu, 0xf4280202u, 0x1a000000u, 0x7e020287u, 0x7e060203u, 0xe0702000u, 0x80020103u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 13> UnboundedOffsetCode{0xf4080100u, 0xfa000000u, 0x2c040085u, 0x4a040402u, 0x7e180502u, 0x8f0d840cu, 0xf4280202u, 0x1a000000u, 0x7e020287u, 0x7e060203u, 0xe0701000u, 0x80020103u, 0xbf810000u};

struct Header {
    Shader shader{};
    ShaderUserData userData{};
};

alignas(8) Header StoreHeader{};
alignas(8) Header SelectedHeader{};
alignas(8) Header TableWriterHeader{};
alignas(8) Header HolderHeader{};
alignas(8) Header AddendHeader{};
alignas(8) Header ScaleHeader{};
alignas(8) Header UnalignedHeader{};
alignas(8) Header FindBitHeader{};
alignas(8) Header InactiveHeader{};
alignas(8) Header InactiveSelectHeader{};
alignas(8) Header FormatHeader{};
alignas(8) Header CarriedSelectHeader{};
alignas(8) Header CarriedReadHeader{};
alignas(8) Header RereadHeader{};
alignas(8) Header LiveBoundHeader{};
alignas(8) Header BoundedIndexHeader{};
alignas(8) Header BoundedOffsetHeader{};
alignas(8) Header UnboundedIndexHeader{};
alignas(8) Header UnboundedOffsetHeader{};

void Register(Header& header, std::span<const std::uint32_t> code) {
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(Header);
    header.shader.shader_size = static_cast<std::uint32_t>(code.size_bytes());
    header.shader.code = code.data();
    header.shader.type = 0;
    header.shader.user_data = nullptr;
    AgcDriverRegisterShader_nid_postfix(&header.shader);
}

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, 65536));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, PAGE_READWRITE, BlockBytes);
#else
        constexpr std::uintptr_t alignment = 65536;
        void* mapped = mmap(nullptr, BlockBytes + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + alignment - 1) & ~(alignment - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + BlockBytes != begin + BlockBytes + alignment) munmap(reinterpret_cast<void*>(aligned + BlockBytes), begin + alignment - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, BlockBytes);
        }
#endif
        if (block == nullptr) throw std::runtime_error("store windows: cannot allocate a guest block");
        std::memset(block, 0, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint64_t At(std::size_t offset) const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block + offset)); }
    std::uint8_t* Bytes(std::size_t offset) const { return block + offset; }
    std::uint32_t* Words(std::size_t offset) const { return reinterpret_cast<std::uint32_t*>(block + offset); }

private:
    std::uint8_t* block = nullptr;
};

std::array<std::uint32_t, 4> RawDescriptor(std::uint64_t address, std::uint32_t bytes) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

void Append(std::vector<std::uint32_t>& commands, std::uint32_t opcode, std::initializer_list<std::uint32_t> payload) {
    commands.push_back(0xc0000000u | (static_cast<std::uint32_t>(payload.size() - 1) << 16u) | (opcode << 8u));
    commands.insert(commands.end(), payload);
}

void Enqueue(std::vector<std::uint32_t>& commands) {
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    if (sceAgcDriverSubmitDcb(&packet) != 0) throw std::runtime_error("store windows: the submission failed");
}

class SubmitHold {
public:
    SubmitHold() {
        {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            recorder = AgcDriver::Graphics::Recorder::Active();
        }
        if (recorder == nullptr) throw std::runtime_error("store windows: no active recorder to hold a batch on the GPU");
        device = recorder->Device();
#ifdef _WIN32
        constexpr const char* libraryName = "vulkan-1.dll";
#elif defined(__APPLE__)
        constexpr const char* libraryName = "libvulkan.1.dylib";
#else
        constexpr const char* libraryName = "libvulkan.so.1";
#endif
        library.reset(SDL_LoadObject(libraryName));
        if (library == nullptr) throw std::runtime_error("store windows: cannot load Vulkan to hold a batch");
        resolve = reinterpret_cast<PFN_vkGetDeviceProcAddr>(SDL_LoadFunction(library.get(), "vkGetDeviceProcAddr"));
        if (resolve == nullptr) throw std::runtime_error("store windows: cannot resolve vkGetDeviceProcAddr");
        const auto createSemaphore = function<PFN_vkCreateSemaphore>("vkCreateSemaphore");
        destroySemaphore = function<PFN_vkDestroySemaphore>("vkDestroySemaphore");
        signalSemaphore = reinterpret_cast<PFN_vkSignalSemaphore>(resolve(device, "vkSignalSemaphoreKHR"));
        if (signalSemaphore == nullptr) signalSemaphore = function<PFN_vkSignalSemaphore>("vkSignalSemaphore");
        VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &type};
        if (createSemaphore(device, &info, nullptr, &semaphore) != VK_SUCCESS) throw std::runtime_error("store windows: cannot create the batch hold");
    }

    SubmitHold(const SubmitHold&) = delete;
    SubmitHold& operator=(const SubmitHold&) = delete;

    ~SubmitHold() {
        Release();
        try {
            AgcDriverWaitIdle_nid_postfix();
        } catch (...) {
        }
        destroySemaphore(device, semaphore, nullptr);
    }

    void Arm() {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        recorder->HoldNextSubmit(semaphore, 1);
        first = recorder->OpenSerial();
    }

    void AwaitHeldSubmission() const {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline) {
            {
                std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
                if (recorder->Submissions() >= first && !recorder->Recording()) return;
            }
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
        throw std::runtime_error("store windows: the storing submission was not submitted to the GPU");
    }

    void Finish() {
        Release();
        if (releaseResult != VK_SUCCESS) throw std::runtime_error("store windows: cannot release the held batch");
    }

private:
    template <typename TFunction>
    TFunction function(const char* name) const {
        const auto found = reinterpret_cast<TFunction>(resolve(device, name));
        if (found == nullptr) throw std::runtime_error(std::string("store windows: cannot resolve ") + name);
        return found;
    }

    void Release() {
        if (released) return;
        released = true;
        VkSemaphoreSignalInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO};
        info.semaphore = semaphore;
        info.value = 1;
        releaseResult = signalSemaphore(device, &info);
    }

    AgcDriver::Graphics::Recorder* recorder = nullptr;
    VkDevice device = VK_NULL_HANDLE;
    std::unique_ptr<void, decltype(&SDL_UnloadObject)> library{nullptr, &SDL_UnloadObject};
    PFN_vkGetDeviceProcAddr resolve = nullptr;
    PFN_vkDestroySemaphore destroySemaphore = nullptr;
    PFN_vkSignalSemaphore signalSemaphore = nullptr;
    VkSemaphore semaphore = VK_NULL_HANDLE;
    std::uint64_t first = 0;
    bool released = false;
    VkResult releaseResult = VK_NOT_READY;
};

struct Pending {
    bool output = false;
    bool table = false;
    bool beside = false;
    bool formatTail = false;
    bool beyondRecord = false;
};

void WriteRecord(const GuestBlock& table, std::size_t offset, const std::array<std::uint32_t, 4>& descriptor) {
    std::memcpy(table.Bytes(offset), descriptor.data(), sizeof(descriptor));
}

void RequireLanes(const GuestBlock& output) {
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        if (*output.Words(lane * 4u) != lane) throw std::runtime_error("store windows: lane " + std::to_string(lane) + " stored 0x" + std::to_string(*output.Words(lane * 4u)) + " through the table's V#");
    }
}

bool Untouched(const GuestBlock& block) {
    for (std::uint32_t byte = 0; byte < OutputBytes; ++byte) {
        if (*block.Bytes(byte) != 0u) return false;
    }
    return true;
}

void AppendDispatch(std::vector<std::uint32_t>& commands, std::span<const std::uint32_t> program, std::uint32_t lanes, std::initializer_list<std::uint32_t> user) {
    const auto code = reinterpret_cast<std::uintptr_t>(program.data());
    Append(commands, 0x76, {0x20c, static_cast<std::uint32_t>(code >> 8u), static_cast<std::uint32_t>(code >> 40u)});
    Append(commands, 0x76, {0x207, lanes, 1u, 1u});
    Append(commands, 0x76, {0x213, static_cast<std::uint32_t>(user.size()) << 1u});
    std::vector<std::uint32_t> registers{0x240};
    registers.insert(registers.end(), user);
    commands.push_back(0xc0000000u | (static_cast<std::uint32_t>(registers.size() - 1) << 16u) | (0x76u << 8u));
    commands.insert(commands.end(), registers.begin(), registers.end());
    Append(commands, 0x15, {1u, 1u, 1u, 0x8041u});
}

Pending HeldCommands(std::vector<std::uint32_t>& commands, const GuestBlock& table, const GuestBlock& output, const GuestBlock& beside) {
    SubmitHold hold;
    hold.Arm();
    Enqueue(commands);
    hold.AwaitHeldSubmission();
    Pending pending;
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        const auto* recorder = AgcDriver::Graphics::Recorder::Active();
        if (recorder == nullptr) throw std::runtime_error("store windows: the recorder went away while the store was held");
        pending.output = recorder->PendingWriteOverlaps(output.At(0), OutputBytes);
        pending.table = recorder->PendingWriteOverlaps(table.At(0), BlockBytes);
        pending.beside = recorder->PendingWriteOverlaps(beside.At(0), BlockBytes);
        pending.formatTail = recorder->PendingWriteOverlaps(output.At(FormatBytes - sizeof(std::uint32_t)), sizeof(std::uint32_t));
        pending.beyondRecord = recorder->PendingWriteOverlaps(output.At(BeyondRecordOffset), sizeof(std::uint32_t));
    }
    hold.Finish();
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(static_cast<std::uintptr_t>(table.At(0)), BlockBytes);
    AgcDriver::GuestMemory::FlushGpuWrites(static_cast<std::uintptr_t>(output.At(0)), OutputBytes);
    AgcDriver::GuestMemory::FlushGpuWrites(static_cast<std::uintptr_t>(beside.At(0)), OutputBytes);
    return pending;
}

Pending HeldDispatch(std::span<const std::uint32_t> program, std::initializer_list<std::uint32_t> user, const GuestBlock& table, const GuestBlock& output, const GuestBlock& beside) {
    std::vector<std::uint32_t> commands;
    AppendDispatch(commands, program, Lanes, user);
    return HeldCommands(commands, table, output, beside);
}

void RequireOutputPending(const Pending& pending, const char* name) {
    if (!pending.output) throw std::runtime_error(std::string("store windows: ") + name + " left its V#'s range unpending");
}

void RequireUnreachedUnpending(const Pending& pending, const char* name) {
    if (pending.beside || pending.table) throw std::runtime_error(std::string("store windows: ") + name + " noted memory its table's V#s cannot reach (" + (pending.table ? "the table" : "an unrelated block") + ")");
}

void PointerTable(const GuestBlock& table, const GuestBlock& output, const GuestBlock& beside, bool whole) {
    for (std::uint32_t record = 0; record < TableRecords; ++record) WriteRecord(table, TableOffset + record * 16u, RawDescriptor(output.At(0), OutputBytes));
    const auto pending = HeldDispatch(StoreCode, {static_cast<std::uint32_t>(table.At(0)), static_cast<std::uint32_t>(table.At(0) >> 32u)}, table, output, beside);
    RequireLanes(output);
    RequireOutputPending(pending, "the pointer-table store");
    if (whole && !pending.beside) throw std::runtime_error("store windows: with APS5_NO_STORE_WINDOWS the pointer-table store did not note the whole writable reach");
    if (!whole) RequireUnreachedUnpending(pending, "the pointer-table store");

    std::memset(table.Bytes(0), 0, BlockBytes);
    std::memset(output.Bytes(0), 0, OutputBytes);
    std::memset(beside.Bytes(0), 0, OutputBytes);
    for (const std::uint32_t skipped : {0u, 2u}) WriteRecord(table, TableOffset + skipped * 16u, RawDescriptor(beside.At(0), OutputBytes));
    for (const std::uint32_t listed : {1u, 3u}) WriteRecord(table, TableOffset + listed * 16u, RawDescriptor(output.At(0), OutputBytes));
    const auto selected = HeldDispatch(SelectedCode, {static_cast<std::uint32_t>(table.At(0)), static_cast<std::uint32_t>(table.At(0) >> 32u)}, table, output, beside);
    RequireLanes(output);
    if (!Untouched(beside)) throw std::runtime_error("store windows: the listed-key pointer-table store wrote through an unlisted record");
    RequireOutputPending(selected, "the listed-key pointer-table store");
    if (whole && !selected.beside) throw std::runtime_error("store windows: with APS5_NO_STORE_WINDOWS the listed-key pointer-table store did not note the whole writable reach");
    if (!whole) RequireUnreachedUnpending(selected, "the listed-key pointer-table store");
}

void PriorTableWrite(const GuestBlock& table, const GuestBlock& output, const GuestBlock& beside, bool whole) {
    const auto besideDescriptor = RawDescriptor(beside.At(0), OutputBytes);
    const auto outputDescriptor = RawDescriptor(output.At(0), OutputBytes);
    const auto tableLo = static_cast<std::uint32_t>(table.At(0));
    const auto tableHi = static_cast<std::uint32_t>(table.At(0) >> 32u);

    std::memset(table.Bytes(0), 0, BlockBytes);
    std::memset(output.Bytes(0), 0, OutputBytes);
    std::memset(beside.Bytes(0), 0, OutputBytes);
    WriteRecord(table, 0, RawDescriptor(table.At(TableOffset), 16u));
    for (std::uint32_t record = 0; record < TableRecords; ++record) WriteRecord(table, TableOffset + record * 16u, outputDescriptor);
    std::vector<std::uint32_t> contiguous;
    AppendDispatch(contiguous, TableWriterCode, 1u, {tableLo, tableHi, besideDescriptor[0], besideDescriptor[1], besideDescriptor[2], besideDescriptor[3]});
    AppendDispatch(contiguous, StoreCode, Lanes, {tableLo, tableHi});
    const auto contiguousPending = HeldCommands(contiguous, table, output, beside);
    RequireLanes(beside);
    if (!Untouched(output)) throw std::runtime_error("store windows: a contiguous table consumer after a prior table write used the stale record");
    if (!contiguousPending.table || !contiguousPending.beside) throw std::runtime_error("store windows: a contiguous table written by a prior command did not keep the wider reach pending");

    std::memset(table.Bytes(0), 0, BlockBytes);
    std::memset(output.Bytes(0), 0, OutputBytes);
    std::memset(beside.Bytes(0), 0, OutputBytes);
    WriteRecord(table, 0, RawDescriptor(table.At(TableOffset + 16u), 16u));
    WriteRecord(table, 16u, RawDescriptor(table.At(TableOffset + 48u), 16u));
    for (const std::uint32_t slot : {0u, 1u, 2u, 3u}) WriteRecord(table, TableOffset + slot * 16u, outputDescriptor);
    std::vector<std::uint32_t> listed;
    AppendDispatch(listed, TableWriterCode, 1u, {tableLo, tableHi, besideDescriptor[0], besideDescriptor[1], besideDescriptor[2], besideDescriptor[3]});
    AppendDispatch(listed, TableWriterCode, 1u, {static_cast<std::uint32_t>(table.At(16u)), static_cast<std::uint32_t>(table.At(16u) >> 32u), besideDescriptor[0], besideDescriptor[1], besideDescriptor[2], besideDescriptor[3]});
    AppendDispatch(listed, SelectedCode, Lanes, {tableLo, tableHi});
    const auto listedPending = HeldCommands(listed, table, output, beside);
    RequireLanes(beside);
    if (!Untouched(output)) throw std::runtime_error("store windows: a listed-key table consumer after a prior table write used the stale record");
    if (!listedPending.table || !listedPending.beside) throw std::runtime_error("store windows: a listed-key table written by a prior command did not keep the wider reach pending");

    std::memset(output.Bytes(0), 0, OutputBytes);
    std::memset(beside.Bytes(0), 0, OutputBytes);
    const auto settled = HeldDispatch(SelectedCode, {tableLo, tableHi}, table, output, beside);
    RequireLanes(beside);
    if (!Untouched(output)) throw std::runtime_error("store windows: the settled listed-key table consumer wrote through an unlisted record");
    if (!settled.beside) throw std::runtime_error("store windows: the settled listed-key table consumer left its updated V#'s range unpending");
    if (whole && !settled.output) throw std::runtime_error("store windows: with APS5_NO_STORE_WINDOWS the settled listed-key table consumer did not note the whole writable reach");
    if (!whole && (settled.output || settled.table)) throw std::runtime_error("store windows: once the prior table write completed, the listed-key table consumer still noted unreachable memory");
}

void ResetHolder(const GuestBlock& table, const GuestBlock& output, const GuestBlock& beside, std::uint32_t bytes) {
    std::memset(table.Bytes(0), 0, BlockBytes);
    std::memset(output.Bytes(0), 0, OutputBytes);
    std::memset(beside.Bytes(0), 0, OutputBytes);
    WriteRecord(table, 0, RawDescriptor(table.At(TableOffset), bytes));
    for (std::uint32_t record = 0; record < HolderRecords; ++record) WriteRecord(table, TableOffset + record * 16u, RawDescriptor(output.At(0), OutputBytes));
}

Pending HolderDispatch(std::span<const std::uint32_t> program, std::uint32_t key, const GuestBlock& table, const GuestBlock& output, const GuestBlock& beside) {
    return HeldDispatch(program, {static_cast<std::uint32_t>(table.At(0)), static_cast<std::uint32_t>(table.At(0) >> 32u), key}, table, output, beside);
}

void CutHolder(const GuestBlock& table, const GuestBlock& output, const GuestBlock& beside, bool whole, std::uint32_t cutBytes, const std::array<std::uint32_t, 4>& cutRecord) {
    const auto name = "the holder cut " + std::to_string(cutBytes) + " bytes into its last record";
    ResetHolder(table, output, beside, CutOffset + cutBytes);
    WriteRecord(table, TableOffset + CutOffset, cutRecord);
    const auto first = HolderDispatch(HolderCode, 0u, table, output, beside);
    RequireLanes(output);
    RequireOutputPending(first, name.c_str());
    if (whole && !first.beside) throw std::runtime_error("store windows: with APS5_NO_STORE_WINDOWS " + name + " did not note the whole writable reach, so its store is not an address-based one");
    if (!whole) RequireUnreachedUnpending(first, name.c_str());
    std::memset(output.Bytes(0), 0, OutputBytes);
    const auto cut = HolderDispatch(HolderCode, HolderRecords - 1u, table, output, beside);
    if (!Untouched(beside)) throw std::runtime_error("store windows: a store through " + name + " reached the V# stored past the holder");
    if (!Untouched(output)) throw std::runtime_error("store windows: a store through " + name + " wrote the other records' range");
    if (!whole) RequireUnreachedUnpending(cut, name.c_str());
}

void RequireEscapePending(const Pending& pending, const GuestBlock& beside, const char* name) {
    if (Untouched(beside)) throw std::runtime_error(std::string("store windows: ") + name + " did not reach the record the shader reads");
    if (!pending.beside) throw std::runtime_error(std::string("store windows: ") + name + " wrote a range it left unpending");
}

void LiveBound(const GuestBlock& table, const GuestBlock& output, const GuestBlock& beside) {
    ResetHolder(table, output, beside, HolderBytes);
    std::memset(table.Bytes(0), 0, TableOffset);
    WriteRecord(table, 0x10u, RawDescriptor(table.At(LiveCountOffset), sizeof(std::uint32_t)));
    WriteRecord(table, 0x20u, RawDescriptor(table.At(LiveCountOffset), sizeof(std::uint32_t)));
    *table.Words(LiveCountOffset) = HolderRecords;
    WriteRecord(table, TableOffset + InactiveKey * 16u, RawDescriptor(beside.At(0), OutputBytes));
    RequireEscapePending(HolderDispatch(LiveBoundCode, InactiveKey, table, output, beside), beside, "a bound the shader writes before it reads it");
}

void EscapingRecord(std::span<const std::uint32_t> program, std::uint32_t key, std::uint32_t landing, const std::array<std::uint32_t, 4>& landed, const GuestBlock& table, const GuestBlock& output, const GuestBlock& beside, const char* name) {
    ResetHolder(table, output, beside, HolderBytes);
    WriteRecord(table, TableOffset + landing, landed);
    RequireEscapePending(HolderDispatch(program, key, table, output, beside), beside, name);
}

void RereadKey(const GuestBlock& table, const GuestBlock& output, const GuestBlock& beside) {
    ResetHolder(table, output, beside, HolderBytes);
    std::memset(table.Bytes(0), 0, TableOffset);
    WriteRecord(table, CountRecordOffset, RawDescriptor(table.At(0), sizeof(std::uint32_t)));
    WriteRecord(table, TableOffset + InactiveKey * 16u, RawDescriptor(beside.At(0), OutputBytes));
    RequireEscapePending(HolderDispatch(RereadCode, 0u, table, output, beside), beside, "a key read again after the shader wrote it");
}

void FormattedExtent(const GuestBlock& table, const GuestBlock& output, const GuestBlock& beside, bool whole, std::uint32_t mode) {
    const auto name = "OOB_SELECT " + std::to_string(mode);
    std::memset(table.Bytes(0), 0, BlockBytes);
    std::memset(beside.Bytes(0), 0, OutputBytes);
    std::memset(output.Bytes(0), 0xff, OutputBytes);
    const auto raw = RawDescriptor(output.At(0), OutputBytes);
    for (std::uint32_t record = 0; record < TableRecords; ++record) WriteRecord(table, TableOffset + record * 16u, {raw[0], raw[1], 1u, (0x1104bfacu & ~(3u << 28u)) | (mode << 28u)});
    const auto pending = HeldDispatch(FormatCode, {static_cast<std::uint32_t>(table.At(0)), static_cast<std::uint32_t>(table.At(0) >> 32u)}, table, output, beside);
    if (*output.Words(FormatBytes - sizeof(std::uint32_t)) != 0u) throw std::runtime_error("store windows: the " + name + " formatted store did not write its format's last component");
    if (!pending.formatTail) throw std::runtime_error("store windows: an " + name + " formatted store left its format's later components unpending");
    if (!whole) RequireUnreachedUnpending(pending, ("the " + name + " formatted store").c_str());
}

std::array<std::uint32_t, 4> ModeDescriptor(std::uint64_t address, std::uint32_t stride, std::uint32_t records, std::uint32_t mode) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), records, 0x01016facu | (mode << 28u)};
}

Pending ModeDispatch(std::span<const std::uint32_t> program, std::uint32_t argument, const std::array<std::uint32_t, 4>& descriptor, const GuestBlock& table, const GuestBlock& output, const GuestBlock& beside) {
    std::memset(table.Bytes(0), 0, BlockBytes);
    std::memset(output.Bytes(0), 0, OutputBytes);
    std::memset(beside.Bytes(0), 0, OutputBytes);
    WriteRecord(table, 0, RawDescriptor(table.At(TableOffset), HolderBytes));
    for (std::uint32_t record = 0; record < HolderRecords; ++record) WriteRecord(table, TableOffset + record * 16u, descriptor);
    return HeldDispatch(program, {static_cast<std::uint32_t>(table.At(0)), static_cast<std::uint32_t>(table.At(0) >> 32u), 0u, argument}, table, output, beside);
}

void BoundsModes(const GuestBlock& table, const GuestBlock& output, const GuestBlock& beside, bool whole) {
    const auto structured = ModeDescriptor(output.At(0), 16u, 1u, 0u);
    const auto inStructured = ModeDispatch(UnboundedIndexCode, 0u, structured, table, output, beside);
    if (*output.Words(0) != IndexedValue) throw std::runtime_error("store windows: OOB_SELECT 0 dropped an in-bounds structured store");
    RequireOutputPending(inStructured, "OOB_SELECT 0 in-bounds store");
    if (!whole && (inStructured.beyondRecord || inStructured.beside || inStructured.table)) throw std::runtime_error("store windows: OOB_SELECT 0 noted bytes past records * stride + 16");

    const auto pastRecords = ModeDispatch(UnboundedIndexCode, BeyondRecordIndex, structured, table, output, beside);
    if (!Untouched(output) || !Untouched(beside)) throw std::runtime_error("store windows: OOB_SELECT 0 wrote at index >= num_records");
    if (!whole && (pastRecords.beyondRecord || pastRecords.beside || pastRecords.table)) throw std::runtime_error("store windows: OOB_SELECT 0 fell back or noted past records * stride + 16");

    const auto pastStride = ModeDispatch(UnboundedOffsetCode, BeyondRecordOffset, structured, table, output, beside);
    if (!Untouched(output) || !Untouched(beside)) throw std::runtime_error("store windows: OOB_SELECT 0 wrote at offset >= stride");
    if (!whole && (pastStride.beyondRecord || pastStride.beside || pastStride.table)) throw std::runtime_error("store windows: OOB_SELECT 0 with unbounded offset fell back or noted past records * stride + 16");

    const auto indexOnly = ModeDescriptor(output.At(0), 16u, 1u, 1u);
    const auto indexOnlyPastRecords = ModeDispatch(UnboundedIndexCode, BeyondRecordIndex, indexOnly, table, output, beside);
    if (!Untouched(output) || !Untouched(beside)) throw std::runtime_error("store windows: OOB_SELECT 1 wrote at index >= num_records");
    if (!whole && (indexOnlyPastRecords.beyondRecord || indexOnlyPastRecords.beside || indexOnlyPastRecords.table)) throw std::runtime_error("store windows: OOB_SELECT 1 with unbounded index fell back or noted past records");

    const auto indexOnlyBoundedOffset = ModeDispatch(BoundedOffsetCode, 0u, indexOnly, table, output, beside);
    if (*output.Words(BeyondRecordOffset) != IndexedValue) throw std::runtime_error("store windows: OOB_SELECT 1 dropped a bounded store at offset >= stride");
    if (!indexOnlyBoundedOffset.beyondRecord) throw std::runtime_error("store windows: OOB_SELECT 1 left a bounded store at offset >= stride unpending");
    if (!whole) RequireUnreachedUnpending(indexOnlyBoundedOffset, "OOB_SELECT 1");

    const auto indexOnlyUnboundedOffset = ModeDispatch(UnboundedOffsetCode, BeyondRecordOffset, indexOnly, table, output, beside);
    if (*output.Words(BeyondRecordOffset) != IndexedValue) throw std::runtime_error("store windows: OOB_SELECT 1 dropped an unbounded store at offset >= stride");
    if (!indexOnlyUnboundedOffset.beyondRecord || !indexOnlyUnboundedOffset.beside) throw std::runtime_error("store windows: OOB_SELECT 1 with an unbounded offset did not keep the whole reach");

    for (const auto& [mode, records, name] : {std::tuple{2u, 1u, "OOB_SELECT 2"}, std::tuple{3u, 4u, "OOB_SELECT 3"}}) {
        const auto descriptor = ModeDescriptor(output.At(0), 16u, records, mode);
        const auto bounded = ModeDispatch(BoundedIndexCode, 0u, descriptor, table, output, beside);
        if (*output.Words(BeyondRecordOffset) != IndexedValue) throw std::runtime_error(std::string("store windows: ") + name + " dropped a bounded store beyond num_records");
        if (!bounded.beyondRecord) throw std::runtime_error(std::string("store windows: ") + name + " left a bounded store beyond num_records unpending");
        if (!whole) RequireUnreachedUnpending(bounded, name);

        const auto unbounded = ModeDispatch(UnboundedIndexCode, BeyondRecordIndex, descriptor, table, output, beside);
        if (*output.Words(BeyondRecordOffset) != IndexedValue) throw std::runtime_error(std::string("store windows: ") + name + " dropped an unbounded store beyond num_records");
        if (!unbounded.beyondRecord || !unbounded.beside) throw std::runtime_error(std::string("store windows: ") + name + " with an unbounded index did not keep the whole reach");
    }

    for (const std::uint32_t mode : {0u, 1u, 2u, 3u}) {
        const auto empty = ModeDispatch(BoundedIndexCode, 0u, ModeDescriptor(output.At(0), 16u, 0u, mode), table, output, beside);
        if (!Untouched(output) || !Untouched(beside)) throw std::runtime_error("store windows: OOB_SELECT " + std::to_string(mode) + " wrote through a zero-record V#");
        if (!whole && (empty.output || empty.beyondRecord || empty.beside || empty.table)) throw std::runtime_error("store windows: OOB_SELECT " + std::to_string(mode) + " noted reach for a zero-record V#");
    }
}

}

int main(int argc, char** argv) {
    try {
        const bool whole = argc == 2 && std::string_view(argv[1]) == "--whole";
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        Register(StoreHeader, StoreCode);
        Register(SelectedHeader, SelectedCode);
        Register(TableWriterHeader, TableWriterCode);
        Register(HolderHeader, HolderCode);
        Register(AddendHeader, AddendCode);
        Register(ScaleHeader, ScaleCode);
        Register(UnalignedHeader, UnalignedCode);
        Register(FindBitHeader, FindBitCode);
        Register(InactiveHeader, InactiveCode);
        Register(InactiveSelectHeader, InactiveSelectCode);
        Register(FormatHeader, FormatCode);
        Register(CarriedSelectHeader, CarriedSelectCode);
        Register(CarriedReadHeader, CarriedReadCode);
        Register(RereadHeader, RereadCode);
        Register(LiveBoundHeader, LiveBoundCode);
        Register(BoundedIndexHeader, BoundedIndexCode);
        Register(BoundedOffsetHeader, BoundedOffsetCode);
        Register(UnboundedIndexHeader, UnboundedIndexCode);
        Register(UnboundedOffsetHeader, UnboundedOffsetCode);
        GuestBlock table, output, beside;
        PointerTable(table, output, beside, whole);
        PriorTableWrite(table, output, beside, whole);
        const auto besideRaw = RawDescriptor(beside.At(0), OutputBytes);
        const std::array<std::uint32_t, 4> besideStructured{besideRaw[0], besideRaw[1] | (4u << 16u), Lanes, besideRaw[3]};
        const std::array<std::uint32_t, 4> besideFormatHigh{besideRaw[0], besideRaw[1], OutputBytes, 0x31010000u};
        CutHolder(table, output, beside, whole, 8u, besideRaw);
        CutHolder(table, output, beside, whole, 12u, besideStructured);
        EscapingRecord(AddendCode, WrappedAddKey, 0u, besideRaw, table, output, beside, "a key offset whose addend wraps");
        EscapingRecord(ScaleCode, WrappedScaleKey, WrappedScaleOffset, besideRaw, table, output, beside, "a key offset whose scale wraps");
        EscapingRecord(UnalignedCode, 0u, CutOffset, besideFormatHigh, table, output, beside, "an unaligned table offset");
        for (const std::uint32_t mode : {1u, 2u}) FormattedExtent(table, output, beside, whole, mode);
        BoundsModes(table, output, beside, whole);
        EscapingRecord(FindBitCode, 0u, FindBitOffset, besideRaw, table, output, beside, "a find-bit key of a zero word");
        EscapingRecord(InactiveCode, InactiveKey, InactiveKey * 16u, besideRaw, table, output, beside, "a key read under an empty mask");
        EscapingRecord(InactiveSelectCode, InactiveKey, InactiveKey * 16u, besideRaw, table, output, beside, "a selected key read under an empty mask");
        EscapingRecord(CarriedReadCode, InactiveKey, InactiveKey * 16u, besideRaw, table, output, beside, "a lane read carried by a loop");
        EscapingRecord(CarriedSelectCode, InactiveKey, InactiveKey * 16u, besideRaw, table, output, beside, "a select carried by a loop");
        RereadKey(table, output, beside);
        LiveBound(table, output, beside);
        AgcDriverShutdown_nid_postfix();
        std::puts(whole ? "store windows: the kill switch notes the whole writable reach, and a holder's cut last record stores nothing" : "store windows: a store through a pointer table's or a holder table's V# leaves only that V#'s range pending, a holder's cut last record notes nothing, and a key that can leave its records keeps the whole reach, and a formatted store notes its format's size");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { AgcDriverShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
