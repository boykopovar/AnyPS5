#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ReadbackRings.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::GuestBufferMemory;
using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::RuntimeSwitch;
namespace RuntimeSwitches = AgcDriver::Graphics::RuntimeSwitches;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 32;
constexpr std::size_t Pitch = std::size_t{Width} * 4u;
constexpr std::size_t TargetBytes = Pitch * Height;
constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t NodeBytes = 4 * BlockBytes;
constexpr std::uint32_t Nodes = NodeBytes / 4u;
constexpr std::size_t LabelOffset = 0;
constexpr std::size_t DmaOffset = 4096;
constexpr std::size_t DmaBytes = 4096;
constexpr std::uint32_t Untouched = 0x5a5a5a5au;
constexpr std::uint32_t Drawn = 0xff0000ffu;
constexpr std::uint32_t LabelValue = 0x600dcafeu;
constexpr std::uint32_t CpuValue = 0x0c0ffee0u;
constexpr std::uint32_t Rgba8UnormInfo = 0x28028u;
constexpr std::uint32_t LinearAttrib3 = 0x09000000u;
constexpr std::array<std::uint32_t, 4> Scissor{8, 4, 24, 20};
constexpr std::uint32_t StoreMark = 0x80000000u;
constexpr std::uint32_t MarkedSlice = 0x800u;
constexpr std::uint32_t CpuIndex = Nodes - 1;
static_assert(MarkedSlice >= Width * Height && 2u * MarkedSlice <= CpuIndex);

alignas(256) constexpr std::array<std::uint32_t, 20> VertexCode{
    0x7e000d05u, 0x080200f4u, 0x10020300u, 0x100202f4u, 0x060202f3u, 0x060400f3u, 0x10040500u, 0x060404f3u,
    0x7e060208u, 0x7e0802f2u, 0x7e0a02ffu, 0x44800000u, 0xf80000d1u, 0x00000005u, 0xf80008cfu, 0x04030201u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 24> StorePixelCode{
    0x7e060f00u, 0x7e080f01u, 0xd76f0002u, 0x040d0d04u, 0x34080890u, 0x38080903u,
    0xe0702000u, 0x80000402u, 0x7e0002f2u, 0x7e020280u, 0xf800180fu, 0x00010100u,
    0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
    0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 24> MarkedStorePixelCode{
    0x7e060f00u, 0x7e080f01u, 0xd76f0002u, 0x040d0d04u, 0x4a0404ffu, 0x00000800u, 0x34080890u, 0x38080903u, 0x380808ffu, 0x80000000u,
    0xe0702000u, 0x80000402u, 0x7e0002f2u, 0x7e020280u, 0xf800180fu, 0x00010100u,
    0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
    0xbf810000u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 24> FreshMarkedStorePixelCode = MarkedStorePixelCode;
alignas(256) constexpr std::array<std::uint32_t, 5> StoreOneCode{0x34020082u, 0x4a040081u, 0xe0701000u, 0x80000201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 5> StoreTwoCode{0x34020082u, 0x4a040082u, 0xe0701000u, 0x80000201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 7> CopyCode{0x34020082u, 0xe0301000u, 0x80000201u, 0xbf8c3f70u, 0xe0701000u, 0x80010201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 7> StoreBothCode{0x34020082u, 0x4a040081u, 0xe0701000u, 0x80000201u, 0xe0701000u, 0x80010201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 9> AddressCopyCode{0x34020082u, 0xdc308000u, 0x02000001u, 0xbf8c3f70u, 0xe0701000u, 0x80010201u, 0xbf810000u, 0xbf810000u, 0xbf810000u};
constexpr std::uint32_t Lanes = 64;
constexpr std::uint32_t CopiedRow = 4;
alignas(256) constexpr std::array<std::uint32_t, 9> FillCode{
    0xd7460004, 0x04010c08, 0x7e000204, 0x7e020205, 0x7e040206, 0x7e060207, 0xe01c2000, 0x80000004, 0xbf810000,
};

struct Header {
    Shader shader{};
    ShaderUserData userData{};
};

alignas(8) Header VertexHeader{};
alignas(8) Header StorePixelHeader{};
alignas(8) Header MarkedStorePixelHeader{};
alignas(8) Header FreshMarkedStorePixelHeader{};
alignas(8) Header StoreOneHeader{};
alignas(8) Header StoreTwoHeader{};
alignas(8) Header CopyHeader{};
alignas(8) Header StoreBothHeader{};
alignas(8) Header AddressCopyHeader{};

void Registered(Header& header, const std::uint32_t* code, std::size_t bytes, std::uint8_t type) {
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(Header);
    header.shader.shader_size = static_cast<std::uint32_t>(bytes);
    header.shader.code = code;
    header.shader.type = type;
    header.shader.user_data = &header.userData;
    AgcDriverRegisterShader_nid_postfix(&header.shader);
}

void Append(std::vector<std::uint32_t>& commands, std::uint32_t opcode, std::initializer_list<std::uint32_t> payload) {
    commands.push_back(0xc0000000u | (static_cast<std::uint32_t>(payload.size() - 1) << 16u) | (opcode << 8u));
    commands.insert(commands.end(), payload);
}

std::array<std::uint32_t, 4> BufferDescriptor(std::uint64_t address, std::size_t bytes) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (16u << 16u), static_cast<std::uint32_t>(bytes / 16u), 0x4bfacu};
}

std::array<std::uint32_t, 4> NodeDescriptor(std::uint64_t address) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (4u << 16u), Nodes, 0x01016facu};
}

void AppendDraw(std::vector<std::uint32_t>& commands, std::uint64_t target, std::uint64_t nodes, const std::uint32_t* pixelCode) {
    const auto vertex = reinterpret_cast<std::uintptr_t>(VertexCode.data());
    const auto pixel = reinterpret_cast<std::uintptr_t>(pixelCode);
    const auto extent = (Height << 16u) | Width;
    const auto inputs = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> context{
        {0x2d5, 0x2000},
        {0x1b3, inputs}, {0x1b4, inputs}, {0x1b6, 0x8000}, {0x207, 0x01200000}, {0x200, 0}, {0x203, 0x800},
        {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
        {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240},
        {0x8e, 0xf}, {0x8f, 0xf}, {0x202, 0xcc0010},
        {0x1c4, 0}, {0x1c5, 9}, {0x1c3, 4}, {0x31c, Rgba8UnormInfo},
        {0x31b, 0}, {0x31d, 0}, {0x3b0, ((Width - 1u) << 14u) | (Height - 1u)},
        {0x3b8, LinearAttrib3}, {0x1e0, 0},
        {0xc, 0}, {0xd, extent},
        {0x81, 0x80000000}, {0x82, extent},
        {0x90, 0x80000000u | (Scissor[1] << 16u) | Scissor[0]}, {0x91, (Scissor[3] << 16u) | Scissor[2]},
        {0x94, 0x80000000}, {0x95, extent},
        {0x10f, std::bit_cast<std::uint32_t>(2.0f * Width)}, {0x110, std::bit_cast<std::uint32_t>(2.0f * Width)},
        {0x111, std::bit_cast<std::uint32_t>(2.0f * Height)}, {0x112, std::bit_cast<std::uint32_t>(2.0f * Height)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0},
        {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)},
        {0x2fe, 0}, {0x302, 0}, {0x306, 0}, {0x30a, 0},
        {0x318, static_cast<std::uint32_t>(target >> 8u)}, {0x390, static_cast<std::uint32_t>(target >> 40u)},
    };
    const auto descriptor = NodeDescriptor(nodes);
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> shader{
        {0xc8, static_cast<std::uint32_t>(vertex >> 8u)}, {0xc9, static_cast<std::uint32_t>(vertex >> 40u)}, {0x8b, 1u << 1u}, {0x8c, 0},
        {0x008, static_cast<std::uint32_t>(pixel >> 8u)}, {0x009, static_cast<std::uint32_t>(pixel >> 40u)}, {0x00b, 4u << 1u},
    };
    Append(commands, 0x79, {0x242, 4});
    Append(commands, 0x79, {0x24a, 0});
    for (const auto& [offset, value] : context) Append(commands, 0x69, {offset, value});
    for (const auto& [offset, value] : shader) Append(commands, 0x76, {offset, value});
    commands.push_back(0xc0047600u);
    commands.push_back(0x00c);
    commands.insert(commands.end(), descriptor.begin(), descriptor.end());
    Append(commands, 0x2d, {3, 2});
}

void AppendDispatch(std::vector<std::uint32_t>& commands, const std::uint32_t* program, const std::vector<std::uint32_t>& userData, std::uint32_t groups) {
    const auto code = reinterpret_cast<std::uintptr_t>(program);
    Append(commands, 0x76, {0x207, 64, 1, 1});
    Append(commands, 0x76, {0x20c, static_cast<std::uint32_t>(code >> 8u), static_cast<std::uint32_t>(code >> 40u)});
    Append(commands, 0x76, {0x213, (static_cast<std::uint32_t>(userData.size()) << 1u) | 0x80u});
    commands.push_back(0xc0007600u | (static_cast<std::uint32_t>(userData.size()) << 16u));
    commands.push_back(0x240u);
    commands.insert(commands.end(), userData.begin(), userData.end());
    commands.insert(commands.end(), {0xc0031500u, groups, 1, 1, 0x41u});
}

void AppendFill(std::vector<std::uint32_t>& commands, std::uint64_t address, std::size_t bytes, std::uint32_t value) {
    const auto buffer = BufferDescriptor(address, bytes);
    std::vector<std::uint32_t> userData(buffer.begin(), buffer.end());
    userData.insert(userData.end(), {value, value, value, value});
    AppendDispatch(commands, FillCode.data(), userData, static_cast<std::uint32_t>(bytes / 1024u));
}

void AppendLaneStore(std::vector<std::uint32_t>& commands, const std::uint32_t* program, std::uint64_t address, std::uint32_t lanes) {
    const auto code = reinterpret_cast<std::uintptr_t>(program);
    commands.insert(commands.end(), {
        0xc0027600u, 0x20cu, static_cast<std::uint32_t>(code >> 8u), static_cast<std::uint32_t>(code >> 40u),
        0xc0037600u, 0x207u, lanes, 1u, 1u,
        0xc0017600u, 0x213u, 4u << 1u,
        0xc0047600u, 0x240u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), static_cast<std::uint32_t>(BlockBytes), 0x31016facu,
        0xc0031500u, 1u, 1u, 1u, 0x41u});
}

void AppendLaneStoreBoth(std::vector<std::uint32_t>& commands, std::uint64_t first, std::uint64_t second, std::uint32_t lanes) {
    const auto code = reinterpret_cast<std::uintptr_t>(StoreBothCode.data());
    commands.insert(commands.end(), {
        0xc0027600u, 0x20cu, static_cast<std::uint32_t>(code >> 8u), static_cast<std::uint32_t>(code >> 40u),
        0xc0037600u, 0x207u, lanes, 1u, 1u,
        0xc0017600u, 0x213u, 8u << 1u,
        0xc0087600u, 0x240u, static_cast<std::uint32_t>(first), static_cast<std::uint32_t>((first >> 32u) & 0xffffu), static_cast<std::uint32_t>(BlockBytes), 0x31016facu,
        static_cast<std::uint32_t>(second), static_cast<std::uint32_t>((second >> 32u) & 0xffffu), static_cast<std::uint32_t>(BlockBytes), 0x31016facu,
        0xc0031500u, 1u, 1u, 1u, 0x41u});
}

void AppendAddressCopy(std::vector<std::uint32_t>& commands, std::uint64_t source, std::uint64_t destination) {
    const auto code = reinterpret_cast<std::uintptr_t>(AddressCopyCode.data());
    commands.insert(commands.end(), {
        0xc0027600u, 0x20cu, static_cast<std::uint32_t>(code >> 8u), static_cast<std::uint32_t>(code >> 40u),
        0xc0037600u, 0x207u, Lanes, 1u, 1u,
        0xc0017600u, 0x213u, 8u << 1u,
        0xc0087600u, 0x240u, static_cast<std::uint32_t>(source), static_cast<std::uint32_t>(source >> 32u), 0u, 0u,
        static_cast<std::uint32_t>(destination), static_cast<std::uint32_t>((destination >> 32u) & 0xffffu), static_cast<std::uint32_t>(BlockBytes), 0x31016facu,
        0xc0031500u, 1u, 1u, 1u, 0x41u});
}

void AppendLaneCopy(std::vector<std::uint32_t>& commands, std::uint64_t source, std::uint64_t destination) {
    const auto code = reinterpret_cast<std::uintptr_t>(CopyCode.data());
    commands.insert(commands.end(), {
        0xc0027600u, 0x20cu, static_cast<std::uint32_t>(code >> 8u), static_cast<std::uint32_t>(code >> 40u),
        0xc0037600u, 0x207u, Lanes, 1u, 1u,
        0xc0017600u, 0x213u, 8u << 1u,
        0xc0087600u, 0x240u, static_cast<std::uint32_t>(source), static_cast<std::uint32_t>((source >> 32u) & 0xffffu), Lanes * 4u, 0x31016facu,
        static_cast<std::uint32_t>(destination), static_cast<std::uint32_t>((destination >> 32u) & 0xffffu), static_cast<std::uint32_t>(BlockBytes), 0x31016facu,
        0xc0031500u, 1u, 1u, 1u, 0x41u});
}

void AppendCopy(std::vector<std::uint32_t>& commands, std::uint64_t source, std::uint64_t destination, std::uint32_t bytes) {
    Append(commands, 0x50, {0, static_cast<std::uint32_t>(source), static_cast<std::uint32_t>(source >> 32u), static_cast<std::uint32_t>(destination), static_cast<std::uint32_t>(destination >> 32u), bytes});
}

void AppendLabel(std::vector<std::uint32_t>& commands, std::uint64_t label) {
    commands.insert(commands.end(), {0xc0064900u, 0x514u, 1u << 29u, static_cast<std::uint32_t>(label), static_cast<std::uint32_t>(label >> 32u), LabelValue, 0, 0});
}

void Submit(std::vector<std::uint32_t>& commands) {
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
}

class Region {
public:
    explicit Region(std::size_t bytes) : bytes(bytes), arena(AgcDriver::GuestMemory::WriteWatched()) {
#ifdef _WIN32
        if (arena) {
            data = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, BlockBytes));
            if (data != nullptr) GuestArena::GuestArenaCommit_nid_postfix(data, bytes, PAGE_READWRITE, bytes);
        } else {
            data = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        }
#else
        if (arena) {
            void* raw = mmap(nullptr, bytes + BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            Require(raw != MAP_FAILED, "resident staging: cannot map the guest region");
            const auto begin = reinterpret_cast<std::uintptr_t>(raw);
            const auto aligned = (begin + BlockBytes - 1) & ~(static_cast<std::uintptr_t>(BlockBytes) - 1);
            if (aligned != begin) munmap(raw, aligned - begin);
            if (aligned + bytes != begin + bytes + BlockBytes) munmap(reinterpret_cast<void*>(aligned + bytes), begin + BlockBytes - aligned);
            data = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(data, bytes);
        } else {
            data = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, bytes));
        }
#endif
        Require(data != nullptr, "resident staging: cannot allocate the guest region");
        Fill(Untouched);
        GuestAllocations::Mutation().Add(data, bytes, true, true, true);
    }
#ifdef _WIN32
    struct Shared {};
    Region(std::size_t bytes, Shared) : bytes(bytes), arena(true) {
        section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, static_cast<DWORD>(bytes), nullptr);
        Require(section != nullptr, "resident staging: cannot create the shared section");
        data = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, BlockBytes));
        Require(data != nullptr, "resident staging: cannot allocate the shared guest region");
        GuestArena::GuestArenaMap_nid_postfix(data, bytes, section, 0, PAGE_READWRITE);
        Fill(Untouched);
        GuestAllocations::Mutation().Add(data, bytes, true, true, true);
    }
    std::uint64_t MapView() {
        Require(section != nullptr, "resident staging: only a shared region takes one more view");
        if (view != nullptr) return reinterpret_cast<std::uintptr_t>(view);
        view = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, BlockBytes));
        Require(view != nullptr, "resident staging: cannot allocate the second guest view");
        GuestArena::GuestArenaMap_nid_postfix(view, bytes, section, 0, PAGE_READWRITE);
        GuestAllocations::Mutation().Add(view, bytes, true, true, true);
        return reinterpret_cast<std::uintptr_t>(view);
    }
    std::uint64_t MapApartViews(std::size_t count) {
        Require(section != nullptr, "resident staging: only a shared region takes more views");
        for (std::size_t index = 0; index < count; ++index) {
            auto* apart = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes + BlockBytes, BlockBytes));
            Require(apart != nullptr, "resident staging: cannot allocate one more guest view");
            GuestArena::GuestArenaMap_nid_postfix(apart, bytes, section, 0, PAGE_READWRITE);
            GuestAllocations::Mutation().Add(apart, bytes, true, true, true);
            apartViews.push_back(apart);
        }
        return reinterpret_cast<std::uintptr_t>(apartViews.back());
    }
    void UnmapApartViews() {
        for (auto* apart : apartViews) {
            GuestAllocations::Mutation().Remove(apart);
            GuestArena::GuestArenaReset_nid_postfix(apart, bytes);
            GuestArena::GuestArenaRelease_nid_postfix(apart, bytes + BlockBytes);
        }
        apartViews.clear();
    }
#endif
    ~Region() {
#ifdef _WIN32
        UnmapApartViews();
        if (view != nullptr) {
            GuestAllocations::Mutation().Remove(view);
            GuestArena::GuestArenaReset_nid_postfix(view, bytes);
            GuestArena::GuestArenaRelease_nid_postfix(view, bytes);
        }
#endif
        GuestAllocations::Mutation().Remove(data);
#ifdef _WIN32
        if (section != nullptr) {
            GuestArena::GuestArenaReset_nid_postfix(data, bytes);
            GuestArena::GuestArenaRelease_nid_postfix(data, bytes);
            GuestArena::GuestArenaForgetSection_nid_postfix(section);
            CloseHandle(section);
        } else if (arena) {
            GuestArena::GuestArenaReset_nid_postfix(data, bytes);
            GuestArena::GuestArenaRelease_nid_postfix(data, bytes);
        } else {
            VirtualFree(data, 0, MEM_RELEASE);
        }
#else
        if (arena) {
            munmap(data, bytes);
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(data, bytes);
        } else {
            std::free(data);
        }
#endif
    }
    Region(const Region&) = delete;
    Region& operator=(const Region&) = delete;
    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(data); }
    std::uint32_t Word(std::size_t offset) const { return std::atomic_ref<std::uint32_t>(*reinterpret_cast<std::uint32_t*>(data + offset)).load(std::memory_order_acquire); }
    void Store(std::size_t offset, std::uint32_t value) const { std::atomic_ref<std::uint32_t>(*reinterpret_cast<std::uint32_t*>(data + offset)).store(value, std::memory_order_release); }
    void Fill(std::uint32_t value) const {
        auto* words = reinterpret_cast<std::uint32_t*>(data);
        std::fill(words, words + bytes / 4u, value);
    }
    std::size_t bytes;

private:
    bool arena;
    std::uint8_t* data = nullptr;
#ifdef _WIN32
    HANDLE section = nullptr;
    std::uint8_t* view = nullptr;
    std::vector<std::uint8_t*> apartViews;
#endif
};

void Import(const Region& region) {
    std::vector<std::uint32_t> commands;
    AppendFill(commands, region.Address(), region.bytes, Untouched);
    Submit(commands);
    AgcDriverWaitIdle_nid_postfix();
}

bool InScissor(std::uint32_t x, std::uint32_t y) {
    return x >= Scissor[0] && x < Scissor[2] && y >= Scissor[1] && y < Scissor[3];
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

std::uint32_t ExpectedRecord(std::uint32_t index, bool plain, bool marked) {
    if (index == CpuIndex) return Untouched;
    const bool inMarked = index >= MarkedSlice && index < 2u * MarkedSlice;
    const auto local = inMarked ? index - MarkedSlice : index;
    const auto x = local % Width;
    const auto y = local / Width;
    const bool written = (inMarked ? marked : plain && index < MarkedSlice) && y < Height && InScissor(x, y);
    return written ? ((y << 16u) | x) | (inMarked ? StoreMark : 0u) : Untouched;
}

std::string NodeMismatchesAt(std::uint64_t nodes, bool plain, bool marked, std::uint32_t cpuWord = Untouched) {
    std::size_t wrong = 0;
    std::string first;
    for (std::uint32_t index = 0; index < Nodes; ++index) {
        const auto expected = index == CpuIndex ? cpuWord : ExpectedRecord(index, plain, marked);
        const auto record = std::atomic_ref<std::uint32_t>(*reinterpret_cast<std::uint32_t*>(nodes + std::size_t{index} * 4u)).load(std::memory_order_acquire);
        if (record != expected && wrong++ == 0) first = " (record " + std::to_string(index) + " is " + Hex(record) + ", not " + Hex(expected) + ")";
    }
    return wrong == 0 ? std::string{} : std::to_string(wrong) + " node records do not hold what the draws and the CPU stored" + first;
}

std::string NodeMismatches(const Region& nodes, bool plain, bool marked, std::uint32_t cpuWord = Untouched) {
    return NodeMismatchesAt(nodes.Address(), plain, marked, cpuWord);
}

std::string TargetMismatches(const Region& target) {
    std::size_t wrong = 0;
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) wrong += target.Word(y * Pitch + x * 4u) == (InScissor(x, y) ? Drawn : Untouched) ? 0u : 1u;
    }
    return wrong == 0 ? std::string{} : std::to_string(wrong) + " target pixels have the wrong color";
}

bool Await(const std::function<bool()>& done) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!done()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

bool StagingExpected() {
    return std::getenv("APS5_NO_DRAW_STAGING") == nullptr && std::getenv("APS5_SYNC_DRAWS") == nullptr;
}

std::string Describe(const GuestBufferMemory::PassStagingCounts& counts);
std::string Reported;

struct Delta {
    GuestBufferMemory::PassStagingCounts before = GuestBufferMemory::PassStagingTotals();
    GuestBufferMemory::PassStagingCounts Now() const {
        const auto counts = Measure();
        Reported += (Reported.empty() ? "" : ", then ") + Describe(counts);
        return counts;
    }
    GuestBufferMemory::PassStagingCounts Measure() const {
        const auto now = GuestBufferMemory::PassStagingTotals();
        return {now.joined - before.joined, now.deferred - before.deferred, now.landed - before.landed, now.shared - before.shared, now.owed,
            now.landedAccess - before.landedAccess, now.landedLabel - before.landedLabel, now.landedRefused - before.landedRefused, now.landedEvicted - before.landedEvicted,
            now.landedRetired - before.landedRetired, now.landedUnstaged - before.landedUnstaged, now.trapped - before.trapped, now.lost - before.lost};
    }
};

std::string Describe(const GuestBufferMemory::PassStagingCounts& counts) {
    return std::to_string(counts.joined) + " joined, " + std::to_string(counts.deferred) + " deferred, " + std::to_string(counts.landed) + " copy-backs, " + std::to_string(counts.owed) + " owed now, landed at access " + std::to_string(counts.landedAccess) + ", label " + std::to_string(counts.landedLabel) +
        ", refused " + std::to_string(counts.landedRefused) + ", eviction " + std::to_string(counts.landedEvicted) + ", retire " + std::to_string(counts.landedRetired) + ", unstaged " + std::to_string(counts.landedUnstaged) + ", trapped " + std::to_string(counts.trapped) + ", lost " + std::to_string(counts.lost);
}

struct Scene {
    const Region& control;
    const Region& targetA;
    const Region& targetB;
    const Region& nodes;
    const Region& otherNodes;
    const Region& fills;
    bool resident;
    bool deferrable;
    bool traps;
    Region* shared = nullptr;

    void Reset() const {
        for (const auto* region : {&control, &targetA, &targetB, &nodes, &otherNodes, &fills}) region->Fill(Untouched);
        if (shared != nullptr) shared->Fill(Untouched);
    }
    bool CountsChecked() const { return resident && deferrable && StagingExpected(); }
    void SettleRecorded() const {
        if (!CountsChecked()) {
            AgcDriverWaitIdle_nid_postfix();
            return;
        }
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        if (auto* recorder = AgcDriver::Graphics::Recorder::Active()) recorder->Sync();
    }
    void Settle(const Delta& delta) const {
        if (CountsChecked()) {
            Require(Await([&] { return delta.Measure().deferred != 0; }), "the first submit never recorded its draw");
            Require(Await([] {
                std::uint64_t accepted = 0;
                std::uint64_t completed = 0;
                AgcDriverSerialProgress_nid_postfix(&accepted, &completed);
                return completed >= accepted;
            }), "the first submit never completed on the worker");
        }
        SettleRecorded();
    }
    std::string Wait(std::vector<std::uint32_t>& commands) const {
        control.Store(LabelOffset, Untouched);
        AppendLabel(commands, control.Address() + LabelOffset);
        Submit(commands);
        const bool landed = Await([&] { return control.Word(LabelOffset) == LabelValue; });
        SettleRecorded();
        return landed ? std::string{} : "the label after the work never landed";
    }
    void Release() const {
        for (const auto* target : {&targetA, &targetB}) AgcDriver::Graphics::StorageTexture::FlushPending(target->Address(), target->bytes, nullptr, "test release");
        for (const auto* region : {&control, &nodes, &otherNodes, &fills}) AgcDriver::GuestMemory::FlushGpuWrites(region->Address(), region->bytes);
        for (const auto* target : {&targetA, &targetB}) AgcDriver::GuestMemory::FlushGpuWrites(target->Address(), TargetBytes);
    }
};

std::string Join(std::initializer_list<std::string> parts) {
    std::string text;
    for (const auto& part : parts) {
        if (!part.empty()) text += (text.empty() ? "" : "; ") + part;
    }
    return text;
}

std::string SwitchOffChecks(const Scene& scene, const GuestBufferMemory::PassStagingCounts& counts) {
    if (scene.resident) return counts.lost == 0 ? std::string{} : "an owed shadow was dropped without its copy-back: " + Describe(counts);
    if (counts.owed != 0 || counts.landedAccess != 0 || counts.landedLabel != 0 || counts.landedRefused != 0 || counts.landedEvicted != 0 || counts.landedUnstaged != 0 || counts.trapped != 0 || counts.lost != 0) return "a shadow stayed owed or landed as resident without APS5_RESIDENT_STAGING: " + Describe(counts);
    return {};
}

std::string NothingLeftOwed() {
    const auto owed = GuestBufferMemory::PassStagingTotals().owed;
    return owed == 0 ? std::string{} : std::to_string(owed) + " shadows are still owed after every region was flushed for the CPU";
}

std::string TwoPassesOneShadow(const Scene& scene) {
    scene.Reset();
    const Delta delta;
    std::vector<std::uint32_t> commands;
    AppendDraw(commands, scene.targetA.Address(), scene.nodes.Address(), StorePixelCode.data());
    AppendDraw(commands, scene.targetB.Address(), scene.nodes.Address(), MarkedStorePixelCode.data());
    auto failure = scene.Wait(commands);
    const auto settled = delta.Now();
    scene.Release();
    const auto counts = delta.Now();
    failure = Join({failure, NodeMismatches(scene.nodes, true, true), TargetMismatches(scene.targetA), TargetMismatches(scene.targetB), SwitchOffChecks(scene, counts), NothingLeftOwed()});
    if (failure.empty() && scene.CountsChecked()) {
        if (settled.deferred != 1 || settled.joined < 1) failure = "the draw of the second pass did not join the shadow the first left owed, so it copied the buffer in again: " + Describe(settled);
        else if (settled.landed > 1) failure = "the shadow was copied back between the two passes instead of staying owed: " + Describe(settled);
        else if (counts.landed != 1) failure = "the shadow owed by both passes was not copied back exactly once by the label or the CPU read: " + Describe(counts);
    }
    return failure;
}

std::string CpuReadsBetweenSubmits(const Scene& scene) {
    scene.Reset();
    const Delta delta;
    std::vector<std::uint32_t> first;
    AppendDraw(first, scene.targetA.Address(), scene.nodes.Address(), StorePixelCode.data());
    auto failure = scene.Wait(first);
    const auto afterLabel = delta.Now();
    if (failure.empty() && scene.CountsChecked()) {
        if (scene.traps && (afterLabel.trapped != 1 || afterLabel.landedLabel != 0 || afterLabel.owed != 1)) failure = "the label after the storing draw did not keep the owed shadow behind a read trap: " + Describe(afterLabel);
        if (!scene.traps && (afterLabel.trapped != 0 || afterLabel.landedLabel != 1 || afterLabel.owed != 0)) failure = "the label after the storing draw did not copy the owed shadow back: " + Describe(afterLabel);
    }
    if (failure.empty()) failure = NodeMismatches(scene.nodes, true, false);
    const auto afterRead = delta.Now();
    if (failure.empty() && scene.CountsChecked() && scene.traps && (afterRead.landedAccess != 1 || afterRead.owed != 0)) failure = "the direct CPU read of the trapped range did not copy the owed shadow back: " + Describe(afterRead);
    if (!failure.empty()) return "a direct CPU read after the label: " + failure;
    std::vector<std::uint32_t> second;
    AppendDraw(second, scene.targetB.Address(), scene.nodes.Address(), MarkedStorePixelCode.data());
    failure = scene.Wait(second);
    if (failure.empty()) failure = NodeMismatches(scene.nodes, true, true);
    if (!failure.empty()) return "a direct CPU read after the second submit: " + failure;
    scene.Release();
    const auto counts = delta.Now();
    return Join({TargetMismatches(scene.targetA), TargetMismatches(scene.targetB), SwitchOffChecks(scene, counts), NothingLeftOwed()});
}

std::string CpuReadsAfterEveryLabel(const Scene& scene) {
    if (!scene.resident || !scene.traps || !scene.CountsChecked()) return {};
    namespace ReadbackRings = AgcDriver::Graphics::ReadbackRings;
    struct Restore {
        bool rings = RuntimeSwitches::Set(RuntimeSwitch::ReadbackRings);
        ~Restore() {
            ReadbackRings::ResetForTests();
            ReadbackRings::SetProbeIntervalForTests(0);
            RuntimeSwitches::Assign(RuntimeSwitch::ReadbackRings, rings);
        }
    } restore;
    RuntimeSwitches::Assign(RuntimeSwitch::ReadbackRings, true);
    ReadbackRings::ResetForTests();
    ReadbackRings::SetProbeIntervalForTests(1000);
    constexpr int Trapped = 3;
    constexpr int Frames = 6;
    std::string failure;
    std::uint64_t eagerResolves = 0;
    for (int frame = 0; frame < Frames && failure.empty(); ++frame) {
        scene.Reset();
        const bool marked = frame % 2 == 1;
        const Delta delta;
        std::vector<std::uint32_t> commands;
        AppendDraw(commands, scene.targetA.Address(), scene.nodes.Address(), marked ? MarkedStorePixelCode.data() : StorePixelCode.data());
        failure = scene.Wait(commands);
        const auto afterLabel = delta.Now();
        const auto when = "frame " + std::to_string(frame) + ": ";
        if (failure.empty() && frame < Trapped && (afterLabel.trapped != 1 || afterLabel.landedLabel != 0 || afterLabel.owed != 1)) failure = when + "the label did not keep the owed shadow behind a read trap before the promotion: " + Describe(afterLabel);
        if (failure.empty() && frame >= Trapped && (afterLabel.trapped != 0 || afterLabel.landedLabel != 1 || afterLabel.owed != 0)) failure = when + "the label did not copy the promoted shadow back: " + Describe(afterLabel);
        const auto resolvesBeforeRead = ReadbackRings::Counts().resolves;
        if (failure.empty()) failure = NodeMismatches(scene.nodes, !marked, marked);
        if (frame >= Trapped) eagerResolves += ReadbackRings::Counts().resolves - resolvesBeforeRead;
        if (!failure.empty() && failure.rfind("frame ", 0) != 0) failure = when + failure;
    }
    const auto counts = ReadbackRings::Counts();
    if (failure.empty() && counts.promoted == 0) failure = "no range was promoted, though the CPU read the owed shadow after every label";
    if (failure.empty() && eagerResolves != 0) failure = "reads of the promoted shadow still resolved " + std::to_string(eagerResolves) + " read traps";
    scene.Release();
    return Join({failure, NothingLeftOwed()});
}

#ifdef _WIN32
std::string ProbeOutlivesOtherTrapRelease(const Scene& scene) {
    if (!scene.resident || !scene.traps || !scene.CountsChecked()) return {};
    namespace ReadbackRings = AgcDriver::Graphics::ReadbackRings;
    struct Restore {
        bool rings = RuntimeSwitches::Set(RuntimeSwitch::ReadbackRings);
        ~Restore() {
            ReadbackRings::ResetForTests();
            ReadbackRings::SetProbeIntervalForTests(0);
            RuntimeSwitches::Assign(RuntimeSwitch::ReadbackRings, rings);
        }
    } restore;
    RuntimeSwitches::Assign(RuntimeSwitch::ReadbackRings, true);
    ReadbackRings::ResetForTests();
    ReadbackRings::SetProbeIntervalForTests(1);
    constexpr int Trapped = 3;
    std::string failure;
    for (int frame = 0; frame <= Trapped + 1 && failure.empty(); ++frame) {
        scene.Reset();
        const Delta delta;
        std::vector<std::uint32_t> commands;
        AppendDraw(commands, scene.targetA.Address(), scene.nodes.Address(), StorePixelCode.data());
        failure = scene.Wait(commands);
        const auto afterLabel = delta.Now();
        const auto when = "frame " + std::to_string(frame) + ": ";
        const bool trapped = frame != Trapped;
        if (failure.empty() && trapped && (afterLabel.trapped != 1 || afterLabel.landedLabel != 0 || afterLabel.owed != 1)) failure = when + "the label did not keep the owed shadow behind a read trap: " + Describe(afterLabel);
        if (failure.empty() && !trapped && (afterLabel.trapped != 0 || afterLabel.landedLabel != 1 || afterLabel.owed != 0)) failure = when + "the label did not copy the promoted shadow back: " + Describe(afterLabel);
        if (failure.empty() && frame <= Trapped) failure = NodeMismatches(scene.nodes, true, false);
        if (!failure.empty() && failure.rfind("frame ", 0) != 0) failure = when + failure;
    }
    if (failure.empty() && ReadbackRings::Counts().probes != 1) failure = "the probe of the promoted shadow was not due after one copy-back";
    if (failure.empty()) {
        const auto other = static_cast<std::uintptr_t>(scene.fills.Address());
        if (!GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(other, scene.fills.bytes)) failure = "cannot trap reads of an unrelated region";
        GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(other, scene.fills.bytes);
    }
    if (failure.empty()) {
        AgcDriver::Graphics::StorageTexture::StoreReadbackBeforeLabel("readback before label");
        const auto counts = ReadbackRings::Counts();
        if (counts.demoted != 0) failure = "a label after another read trap was released demoted the promoted shadow whose probe trap was still in place";
    }
    if (failure.empty()) failure = NodeMismatches(scene.nodes, true, false);
    if (failure.empty() && ReadbackRings::Counts().demoted != 0) failure = "a timely read of the probe demoted the promoted shadow";
    scene.Release();
    return Join({failure, NothingLeftOwed()});
}
#endif

std::string CpuStoresBetweenSubmits(const Scene& scene) {
    scene.Reset();
    const Delta delta;
    std::vector<std::uint32_t> first;
    AppendDraw(first, scene.targetA.Address(), scene.nodes.Address(), StorePixelCode.data());
    Submit(first);
    scene.Settle(delta);
    scene.nodes.Store(std::size_t{CpuIndex} * 4u, CpuValue);
    std::vector<std::uint32_t> second;
    AppendDraw(second, scene.targetB.Address(), scene.nodes.Address(), MarkedStorePixelCode.data());
    auto failure = scene.Wait(second);
    const auto settled = delta.Now();
    scene.Release();
    const auto counts = delta.Now();
    failure = Join({failure, NodeMismatches(scene.nodes, true, true, CpuValue), TargetMismatches(scene.targetA), TargetMismatches(scene.targetB), SwitchOffChecks(scene, counts), NothingLeftOwed()});
    if (failure.empty() && scene.CountsChecked() && (settled.landedRefused != 1 || settled.joined != 0)) failure = "the draw after the CPU store joined the owed shadow instead of copying it back and staging the range again: " + Describe(settled);
    return failure;
}

std::string FlushHookBetweenSubmits(const Scene& scene) {
    scene.Reset();
    const Delta delta;
    std::vector<std::uint32_t> first;
    AppendDraw(first, scene.targetA.Address(), scene.nodes.Address(), StorePixelCode.data());
    Submit(first);
    scene.Settle(delta);
    const auto idle = delta.Now();
    AgcDriver::GuestMemory::FlushGpuWrites(scene.nodes.Address(), scene.nodes.bytes);
    const auto flushed = delta.Now();
    auto failure = NodeMismatches(scene.nodes, true, false);
    if (failure.empty() && scene.CountsChecked()) {
        if (idle.owed != 1 || idle.landed != 0) failure = "the storing draw did not leave its shadow owed across the idle wait: " + Describe(idle);
        else if (flushed.landedAccess != 1 || flushed.landedLabel != 0 || flushed.owed != 0) failure = "the flush for the CPU did not copy the owed shadow back: " + Describe(flushed);
    }
    if (!failure.empty()) return "a flush for the CPU without a label: " + failure;
    std::vector<std::uint32_t> second;
    AppendDraw(second, scene.targetB.Address(), scene.nodes.Address(), MarkedStorePixelCode.data());
    failure = scene.Wait(second);
    const auto settled = delta.Now();
    scene.Release();
    const auto counts = delta.Now();
    failure = Join({failure, NodeMismatches(scene.nodes, true, true), TargetMismatches(scene.targetA), TargetMismatches(scene.targetB), SwitchOffChecks(scene, counts), NothingLeftOwed()});
    if (failure.empty() && scene.CountsChecked() && settled.landedRefused != 0) failure = "the draw after the copy-back found the shadow still owed: " + Describe(settled);
    return failure;
}

std::string SubmitAfterLabelJoins(const Scene& scene) {
    scene.Reset();
    const Delta delta;
    std::vector<std::uint32_t> first;
    AppendDraw(first, scene.targetA.Address(), scene.nodes.Address(), StorePixelCode.data());
    auto failure = scene.Wait(first);
    std::vector<std::uint32_t> second;
    AppendDraw(second, scene.targetB.Address(), scene.nodes.Address(), MarkedStorePixelCode.data());
    failure = Join({failure, scene.Wait(second)});
    const auto settled = delta.Now();
    scene.Release();
    const auto counts = delta.Now();
    failure = Join({failure, NodeMismatches(scene.nodes, true, true), TargetMismatches(scene.targetA), TargetMismatches(scene.targetB), SwitchOffChecks(scene, counts), NothingLeftOwed()});
    if (failure.empty() && scene.CountsChecked()) {
        if (scene.traps && (settled.joined < 1 || settled.deferred != 1 || settled.landed != 0)) failure = "the draw of the second submit did not join the shadow the trapped label left owed: " + Describe(settled);
        if (!scene.traps && (settled.landedLabel != 2 || settled.landedRefused != 0)) failure = "each label did not copy its owed shadow back: " + Describe(settled);
    }
    return failure;
}

std::string FillOverOwedRange(const Scene& scene) {
    scene.Reset();
    const Delta delta;
    std::vector<std::uint32_t> commands;
    AppendDraw(commands, scene.targetA.Address(), scene.nodes.Address(), StorePixelCode.data());
    Append(commands, 0x50, {2u << 29u, Untouched, 0, static_cast<std::uint32_t>(scene.nodes.Address()), static_cast<std::uint32_t>(scene.nodes.Address() >> 32u), static_cast<std::uint32_t>(DmaBytes)});
    auto failure = scene.Wait(commands);
    scene.Release();
    std::size_t wrong = 0;
    std::string first;
    for (std::uint32_t index = 0; index < Nodes; ++index) {
        const auto expected = index < DmaBytes / 4u ? Untouched : ExpectedRecord(index, true, false);
        const auto word = scene.nodes.Word(std::size_t{index} * 4u);
        if (word != expected && wrong++ == 0) first = " (record " + std::to_string(index) + " is " + Hex(word) + ", not " + Hex(expected) + ")";
    }
    const auto counts = delta.Now();
    return Join({failure, wrong == 0 ? std::string{} : std::to_string(wrong) + " node records do not hold the fill where it came after the draw and the draw's record elsewhere" + first, SwitchOffChecks(scene, counts), NothingLeftOwed()});
}

std::string NewBuildJoinsWhenFull(const Scene& scene) {
    scene.Reset();
    const Delta delta;
    std::vector<std::uint32_t> first;
    AppendDraw(first, scene.targetA.Address(), scene.nodes.Address(), StorePixelCode.data());
    Submit(first);
    scene.Settle(delta);
    struct Restore {
        ~Restore() { AgcDriver::Graphics::SetDeviceLocalFullForTests(false); }
    } restore;
    AgcDriver::Graphics::SetDeviceLocalFullForTests(true);
    std::vector<std::uint32_t> second;
    AppendDraw(second, scene.targetB.Address(), scene.nodes.Address(), FreshMarkedStorePixelCode.data());
    auto failure = scene.Wait(second);
    AgcDriver::Graphics::SetDeviceLocalFullForTests(false);
    const auto settled = delta.Now();
    scene.Release();
    const auto counts = delta.Now();
    failure = Join({failure, NodeMismatches(scene.nodes, true, true), TargetMismatches(scene.targetA), TargetMismatches(scene.targetB), SwitchOffChecks(scene, counts), NothingLeftOwed()});
    if (failure.empty() && scene.CountsChecked() && (settled.joined != 1 || settled.landedRefused != 0 || settled.landedAccess != 0)) failure = "a new build binding the owed range while device memory was reported full did not join the existing shadow: " + Describe(settled);
    return failure;
}

std::string CopyPacketReadsShaderBytes(const Scene& scene) {
    scene.Reset();
    const Delta delta;
    std::vector<std::uint32_t> commands;
    AppendDraw(commands, scene.targetA.Address(), scene.nodes.Address(), StorePixelCode.data());
    AppendCopy(commands, scene.nodes.Address(), scene.control.Address() + DmaOffset, static_cast<std::uint32_t>(DmaBytes));
    auto failure = scene.Wait(commands);
    scene.Release();
    std::size_t wrong = 0;
    std::string first;
    for (std::uint32_t index = 0; index < DmaBytes / 4u; ++index) {
        const auto expected = ExpectedRecord(index, true, false);
        const auto copied = scene.control.Word(DmaOffset + std::size_t{index} * 4u);
        if (copied != expected && wrong++ == 0) first = " (word " + std::to_string(index) + " is " + Hex(copied) + ", not " + Hex(expected) + ")";
    }
    const auto copiedFailure = wrong == 0 ? std::string{} : std::to_string(wrong) + " words the copy packet wrote do not hold the records the draw stored" + first;
    const auto counts = delta.Now();
    return Join({failure, copiedFailure, NodeMismatches(scene.nodes, true, false), SwitchOffChecks(scene, counts), NothingLeftOwed()});
}

std::string EvictionCopiesBackFirst(const Scene& scene) {
    scene.Reset();
    struct Restore {
        ~Restore() { AgcDriver::Graphics::SetResidentShadowCapForTests(0); }
    } restore;
    AgcDriver::Graphics::SetResidentShadowCapForTests(1);
    const Delta delta;
    std::vector<std::uint32_t> commands;
    AppendDraw(commands, scene.targetA.Address(), scene.nodes.Address(), StorePixelCode.data());
    AppendDraw(commands, scene.targetB.Address(), scene.otherNodes.Address(), MarkedStorePixelCode.data());
    auto failure = scene.Wait(commands);
    const auto settled = delta.Now();
    scene.Release();
    const auto counts = delta.Now();
    failure = Join({failure, NodeMismatches(scene.nodes, true, false), NodeMismatches(scene.otherNodes, false, true), SwitchOffChecks(scene, counts), NothingLeftOwed()});
    if (failure.empty() && scene.CountsChecked() && settled.landedEvicted < 1) failure = "the second staged buffer did not evict the owed first one past a cap of one entry: " + Describe(settled);
    return failure;
}

std::string DispatchesShareOneShadow(const Scene& scene) {
    scene.Reset();
    const Delta delta;
    std::vector<std::uint32_t> commands;
    AppendLaneStore(commands, StoreOneCode.data(), scene.fills.Address(), Lanes);
    AppendLaneStore(commands, StoreTwoCode.data(), scene.fills.Address(), Lanes / 2u);
    auto failure = scene.Wait(commands);
    const auto settled = delta.Now();
    scene.Release();
    std::size_t wrong = 0;
    std::string first;
    for (std::uint32_t lane = 0; lane < Lanes * 2u; ++lane) {
        const auto expected = lane < Lanes / 2u ? lane + 2u : lane < Lanes ? lane + 1u : Untouched;
        const auto word = scene.fills.Word(std::size_t{lane} * 4u);
        if (word != expected && wrong++ == 0) first = " (word " + std::to_string(lane) + " holds " + Hex(word) + ", not " + Hex(expected) + ")";
    }
    const auto counts = delta.Now();
    failure = Join({failure, wrong == 0 ? std::string{} : std::to_string(wrong) + " words of the buffer two dispatches stored to do not hold the later store where it wrote and the earlier one elsewhere" + first, SwitchOffChecks(scene, counts), NothingLeftOwed()});
    if (failure.empty() && scene.CountsChecked()) {
        if (settled.deferred < 1 || settled.joined < 1) failure = "the second dispatch did not join the shadow the first left owed: " + Describe(settled);
        else if (settled.landed > 1) failure = "the shadow was copied back between the two dispatches: " + Describe(settled);
    }
    return failure;
}

std::string NewBufferBesideOwedShadow(const Scene& scene) {
    scene.Reset();
    const Delta delta;
    const auto second = scene.fills.Address() + BlockBytes;
    std::vector<std::uint32_t> commands;
    AppendLaneStore(commands, StoreTwoCode.data(), scene.fills.Address(), Lanes);
    AppendLaneStoreBoth(commands, scene.fills.Address(), second, Lanes / 2u);
    auto failure = scene.Wait(commands);
    const auto settled = delta.Now();
    scene.Release();
    std::size_t wrong = 0;
    std::string first;
    for (std::uint32_t lane = 0; lane < Lanes * 2u; ++lane) {
        const auto expected = lane < Lanes / 2u ? lane + 1u : lane < Lanes ? lane + 2u : Untouched;
        const auto word = scene.fills.Word(std::size_t{lane} * 4u);
        if (word != expected && wrong++ == 0) first = " (word " + std::to_string(lane) + " of the owed buffer holds " + Hex(word) + ", not " + Hex(expected) + ")";
        const auto expectedSecond = lane < Lanes / 2u ? lane + 1u : Untouched;
        const auto wordSecond = scene.fills.Word(BlockBytes + std::size_t{lane} * 4u);
        if (wordSecond != expectedSecond && wrong++ == 0) first = " (word " + std::to_string(lane) + " of the new buffer holds " + Hex(wordSecond) + ", not " + Hex(expectedSecond) + ")";
    }
    const auto counts = delta.Now();
    failure = Join({failure, wrong == 0 ? std::string{} : std::to_string(wrong) + " words of the two buffers the dispatches stored to are wrong" + first, SwitchOffChecks(scene, counts), NothingLeftOwed()});
    if (failure.empty() && scene.CountsChecked() && (settled.joined < 1 || settled.landedRefused != 0)) failure = "the dispatch that also binds a new buffer did not join the owed shadow: " + Describe(settled);
    return failure;
}

std::string AddressReadSeesOwedShadow(const Scene& scene) {
    std::string failure;
    for (int round = 0; round < 2 && failure.empty(); ++round) {
        scene.Reset();
        const Delta delta;
        std::vector<std::uint32_t> draw;
        AppendDraw(draw, scene.targetA.Address(), scene.nodes.Address(), StorePixelCode.data());
        Submit(draw);
        std::vector<std::uint32_t> copy;
        AppendAddressCopy(copy, scene.nodes.Address() + std::size_t{CopiedRow} * Pitch, scene.fills.Address());
        Submit(copy);
        scene.Settle(delta);
        const auto read = delta.Now();
        std::vector<std::uint32_t> label;
        failure = scene.Wait(label);
        const auto settled = delta.Now();
        scene.Release();
        std::size_t wrong = 0;
        std::string first;
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            const auto expected = ExpectedRecord(CopiedRow * Width + lane, true, false);
            const auto word = scene.fills.Word(std::size_t{lane} * 4u);
            if (word != expected && wrong++ == 0) first = " (lane " + std::to_string(lane) + " read " + Hex(word) + ", not " + Hex(expected) + ")";
        }
        const auto counts = delta.Now();
        failure = Join({failure, wrong == 0 ? std::string{} : std::to_string(wrong) + " words an address-based dispatch read out of a buffer a draw stored to do not hold the draw's records" + first, NodeMismatches(scene.nodes, true, false), SwitchOffChecks(scene, counts), NothingLeftOwed()});
        if (failure.empty() && scene.CountsChecked() && (read.owed != 1 || read.landed != 0)) failure = "the address-based dispatch copied the owed shadow back instead of reading it: " + Describe(read);
        if (failure.empty() && scene.CountsChecked() && settled.landedAccess != 0) failure = "the label after the address-based dispatch copied the shadow back as an access: " + Describe(settled);
        if (!failure.empty()) failure = (round == 0 ? "first address-based read: " : "repeated address-based read: ") + failure;
    }
    return failure;
}

std::string AddressReadAfterCpuStore(const Scene& scene) {
    constexpr std::uint32_t StoredLane = 9;
    scene.Reset();
    const Delta delta;
    std::vector<std::uint32_t> draw;
    AppendDraw(draw, scene.targetA.Address(), scene.nodes.Address(), StorePixelCode.data());
    Submit(draw);
    scene.Settle(delta);
    scene.nodes.Store((std::size_t{CopiedRow} * Width + StoredLane) * 4u, CpuValue);
    std::vector<std::uint32_t> copy;
    AppendAddressCopy(copy, scene.nodes.Address() + std::size_t{CopiedRow} * Pitch, scene.fills.Address());
    auto failure = scene.Wait(copy);
    scene.Release();
    std::size_t wrong = 0;
    std::string first;
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        const auto expected = lane == StoredLane ? CpuValue : ExpectedRecord(CopiedRow * Width + lane, true, false);
        const auto word = scene.fills.Word(std::size_t{lane} * 4u);
        if (word != expected && wrong++ == 0) first = " (lane " + std::to_string(lane) + " read " + Hex(word) + ", not " + Hex(expected) + ")";
    }
    const auto counts = delta.Now();
    return Join({failure, wrong == 0 ? std::string{} : std::to_string(wrong) + " words an address-based dispatch read after a CPU store into an owed range are not the draw's records with the CPU word" + first, SwitchOffChecks(scene, counts), NothingLeftOwed()});
}

std::string ReadAfterDeviceWait(const Scene& scene) {
    scene.Reset();
    const Delta delta;
    std::vector<std::uint32_t> draw;
    AppendDraw(draw, scene.targetA.Address(), scene.nodes.Address(), StorePixelCode.data());
    Submit(draw);
    AgcDriverWaitIdle_nid_postfix();
    const auto waited = delta.Now();
    auto failure = NodeMismatches(scene.nodes, true, false);
    if (!failure.empty()) failure = "a plain read right after the device wait: " + failure;
    scene.Release();
    const auto counts = delta.Now();
    failure = Join({failure, TargetMismatches(scene.targetA), SwitchOffChecks(scene, counts), NothingLeftOwed()});
    if (failure.empty() && scene.CountsChecked() && waited.owed != 0) failure = "the device wait left a shadow owed: " + Describe(waited);
    return failure;
}

std::string ReusedReaderSeesOwedBytes(const Scene& scene) {
    std::string failure;
    for (int round = 0; round < 2 && failure.empty(); ++round) {
        scene.Reset();
        const Delta delta;
        std::vector<std::uint32_t> draw;
        AppendDraw(draw, scene.targetA.Address(), scene.nodes.Address(), StorePixelCode.data());
        Submit(draw);
        scene.Settle(delta);
        std::vector<std::uint32_t> copy;
        AppendLaneCopy(copy, scene.nodes.Address() + std::size_t{CopiedRow} * Pitch, scene.fills.Address());
        failure = scene.Wait(copy);
        scene.Release();
        std::size_t wrong = 0;
        std::string first;
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            const auto expected = ExpectedRecord(CopiedRow * Width + lane, true, false);
            const auto word = scene.fills.Word(std::size_t{lane} * 4u);
            if (word != expected && wrong++ == 0) first = " (lane " + std::to_string(lane) + " copied " + Hex(word) + ", not " + Hex(expected) + ")";
        }
        const auto counts = delta.Now();
        failure = Join({failure, wrong == 0 ? std::string{} : std::to_string(wrong) + " words a dispatch copied out of a buffer a draw stored to do not hold the draw's records" + first, SwitchOffChecks(scene, counts), NothingLeftOwed()});
        if (!failure.empty()) failure = (round == 0 ? "first use of the reading build: " : "reused reading build: ") + failure;
    }
    return failure;
}

#ifdef _WIN32
std::string LaterViewSeesOwedBytes(const Scene& scene) {
    if (scene.shared == nullptr) return {};
    auto& shared = *scene.shared;
    scene.Reset();
    const Delta delta;
    std::vector<std::uint32_t> draw;
    AppendDraw(draw, scene.targetA.Address(), shared.Address(), StorePixelCode.data());
    Submit(draw);
    scene.Settle(delta);
    const auto idle = delta.Now();
    const auto view = shared.MapView();
    AgcDriver::GuestMemory::FlushGpuWrites(view, shared.bytes);
    const auto viewed = delta.Now();
    auto failure = NodeMismatchesAt(view, true, false);
    if (!failure.empty()) failure = "read through the view mapped after the draw: " + failure;
    if (failure.empty() && scene.CountsChecked()) {
        if (idle.owed != 1 || idle.landed != 0) failure = "the storing draw did not leave its shadow owed: " + Describe(idle);
        else if (viewed.landedAccess != 1 || viewed.owed != 0) failure = "the access through the later view did not copy the owed shadow back: " + Describe(viewed);
    }
    AgcDriver::GuestMemory::FlushGpuWrites(shared.Address(), shared.bytes);
    scene.Release();
    const auto counts = delta.Now();
    return Join({failure, NodeMismatches(shared, true, false), TargetMismatches(scene.targetA), SwitchOffChecks(scene, counts), NothingLeftOwed()});
}

std::string UnlistableViewSeesOwedBytes(const Scene& scene) {
    if (scene.shared == nullptr) return {};
    auto& shared = *scene.shared;
    scene.Reset();
    const Delta delta;
    std::vector<std::uint32_t> draw;
    AppendDraw(draw, scene.targetA.Address(), shared.Address(), StorePixelCode.data());
    Submit(draw);
    scene.Settle(delta);
    const auto idle = delta.Now();
    const auto view = shared.MapApartViews(32);
    AgcDriver::GuestMemory::FlushGpuWrites(view, shared.bytes);
    const auto viewed = delta.Now();
    auto failure = NodeMismatchesAt(view, true, false);
    if (!failure.empty()) failure = "read through a view past the view list's capacity: " + failure;
    if (failure.empty() && scene.CountsChecked()) {
        if (idle.owed != 1 || idle.landed != 0) failure = "the storing draw did not leave its shadow owed: " + Describe(idle);
        else if (viewed.landedAccess != 1 || viewed.owed != 0) failure = "the access through a view the list could not hold did not copy the owed shadow back: " + Describe(viewed);
    }
    shared.UnmapApartViews();
    AgcDriver::GuestMemory::FlushGpuWrites(shared.Address(), shared.bytes);
    scene.Release();
    const auto counts = delta.Now();
    return Join({failure, NodeMismatches(shared, true, false), TargetMismatches(scene.targetA), SwitchOffChecks(scene, counts), NothingLeftOwed()});
}

std::string OtherViewWaitsForCopyBack(const Scene& scene) {
    if (scene.shared == nullptr) return {};
    auto& shared = *scene.shared;
    scene.Reset();
    const auto view = shared.MapView();
    const Delta delta;
    std::vector<std::uint32_t> draw;
    AppendDraw(draw, scene.targetA.Address(), shared.Address(), StorePixelCode.data());
    Submit(draw);
    scene.Settle(delta);
    const auto idle = delta.Now();
    static_cast<void>(AgcDriver::Graphics::LandResidentShadows(shared.Address(), shared.bytes, AgcDriver::Graphics::ResidentLand::Access));
    const auto recorded = delta.Now();
    AgcDriver::GuestMemory::FlushGpuWrites(view, shared.bytes);
    auto failure = NodeMismatchesAt(view, true, false);
    if (!failure.empty()) failure = "read through the other view while the copy-back was recorded but not yet run: " + failure;
    if (failure.empty() && scene.CountsChecked()) {
        if (idle.owed != 1 || idle.landed != 0) failure = "the storing draw did not leave its shadow owed: " + Describe(idle);
        else if (recorded.landedAccess != 1 || recorded.owed != 0) failure = "the access through the first view did not record the copy-back: " + Describe(recorded);
    }
    AgcDriver::GuestMemory::FlushGpuWrites(shared.Address(), shared.bytes);
    scene.Release();
    const auto counts = delta.Now();
    return Join({failure, NodeMismatches(shared, true, false), TargetMismatches(scene.targetA), SwitchOffChecks(scene, counts), NothingLeftOwed()});
}
#endif

std::string OtherDeviceLeavesShadowOwed(const Scene& scene) {
    scene.Reset();
    const Delta delta;
    std::vector<std::uint32_t> draw;
    AppendDraw(draw, scene.targetA.Address(), scene.nodes.Address(), StorePixelCode.data());
    Submit(draw);
    scene.Settle(delta);
    const auto idle = delta.Now();
    auto* driverRecorder = AgcDriver::Graphics::Recorder::Active();
    std::string failure;
    {
        const auto other = OpenVulkanTestDevice();
        Require(other != nullptr, "resident staging: cannot open a second device");
        const auto device = AgcDriver::VulkanDeviceTestAccess::ContextOf(*other).device;
        AgcDriver::Graphics::StorageTexture::StoreReadbackBeforeLabel("readback before label", device);
        const auto labelled = delta.Now();
        if (scene.CountsChecked() && (labelled.owed != 1 || labelled.landed != 0 || labelled.trapped != 0 || labelled.lost != 0)) failure = "a label on another device settled the driver's owed shadow: " + Describe(labelled);
        using AgcDriver::Graphics::PublishScope;
        using AgcDriver::Graphics::StorageTexture;
        static_cast<void>(StorageTexture::FlushPending(scene.nodes.Address(), scene.nodes.bytes, nullptr, "test scoped flush", PublishScope::Whole, nullptr, false, device));
        const auto scoped = delta.Now();
        if (failure.empty() && scene.CountsChecked() && (scoped.owed != 1 || scoped.landed != 0 || scoped.lost != 0)) failure = "a flush scoped to another device copied back or dropped the driver's owed shadow: " + Describe(scoped);
        static_cast<void>(StorageTexture::FlushPending(scene.nodes.Address(), scene.nodes.bytes, nullptr, "test unscoped flush"));
        const auto unscoped = delta.Now();
        if (failure.empty() && scene.CountsChecked() && (unscoped.owed != 1 || unscoped.landed != 0 || unscoped.lost != 0)) failure = "a flush while another device's recorder was active dropped the driver's owed shadow: " + Describe(unscoped);
    }
    if (AgcDriver::Graphics::Recorder::Active() == nullptr) {
        static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(scene.nodes.Address(), scene.nodes.bytes, nullptr, "test flush without a recorder"));
        AgcDriver::Graphics::StorageTexture::StoreReadbackBeforeLabel("readback before label");
        const auto orphaned = delta.Now();
        if (failure.empty() && scene.CountsChecked() && (orphaned.owed != 1 || orphaned.landed != 0 || orphaned.lost != 0)) failure = "a flush and a label with no active recorder dropped the driver's owed shadow: " + Describe(orphaned);
    }
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        if (driverRecorder != nullptr) driverRecorder->Activate();
    }
    const bool flushed = AgcDriver::Graphics::StorageTexture::FlushPending(scene.nodes.Address(), scene.nodes.bytes, nullptr, "test owner flush");
    const auto owner = delta.Now();
    scene.Release();
    const auto counts = delta.Now();
    failure = Join({failure, NodeMismatches(scene.nodes, true, false), TargetMismatches(scene.targetA), SwitchOffChecks(scene, counts), NothingLeftOwed()});
    if (failure.empty() && scene.CountsChecked()) {
        if (idle.owed != 1 || owner.landedAccess != 1 || owner.owed != 0) failure = "the driver's recorder did not copy back the shadow left owed across the second device: " + Describe(owner);
        else if (!flushed) failure = "the flush that copied the owed shadow back reported that it did no work: " + Describe(owner);
    }
    return failure;
}

#ifdef _WIN32
std::string ShutdownCopiesBack(const Scene& scene) {
    RuntimeSwitches::Assign(RuntimeSwitch::ResidentStaging, true);
    RuntimeSwitches::Assign(RuntimeSwitch::PassStaging, false);
    scene.Reset();
    const Delta delta;
    std::vector<std::uint32_t> draw;
    AppendDraw(draw, scene.targetA.Address(), scene.nodes.Address(), StorePixelCode.data());
    Submit(draw);
    scene.Settle(delta);
    const auto idle = delta.Now();
    AgcDriverShutdown_nid_postfix();
    const auto counts = delta.Now();
    auto failure = NodeMismatches(scene.nodes, true, false);
    if (!failure.empty()) failure = "a read after the driver shut down: " + failure;
    if (failure.empty() && scene.CountsChecked()) {
        if (idle.owed != 1) failure = "the storing draw did not leave its shadow owed before the shutdown: " + Describe(idle);
        else if (counts.owed != 0 || counts.lost != 0) failure = "the shutdown dropped the owed shadow instead of copying it back: " + Describe(counts);
    }
    return failure;
}
#endif

void RunAll(const Scene& scene, std::vector<std::string>& failures) {
    const bool configured = RuntimeSwitches::Set(RuntimeSwitch::ResidentStaging);
    const bool configuredPass = RuntimeSwitches::Set(RuntimeSwitch::PassStaging);
    struct Restore {
        bool resident;
        bool pass;
        ~Restore() {
            RuntimeSwitches::Assign(RuntimeSwitch::ResidentStaging, resident);
            RuntimeSwitches::Assign(RuntimeSwitch::PassStaging, pass);
        }
    } restore{configured, configuredPass};
    RuntimeSwitches::Assign(RuntimeSwitch::ResidentStaging, scene.resident);
    RuntimeSwitches::Assign(RuntimeSwitch::PassStaging, false);
    const std::vector<std::pair<const char*, std::string (*)(const Scene&)>> cases{
        {"two passes storing to one staged buffer", TwoPassesOneShadow},
        {"a submit after a label", SubmitAfterLabelJoins},
        {"a reused build reading a range a draw stored to", ReusedReaderSeesOwedBytes},
        {"a dispatch binding an owed buffer and a new one", NewBufferBesideOwedShadow},
        {"an address-based dispatch reading a range a draw stored to", AddressReadSeesOwedShadow},
        {"an address-based dispatch reading a range after a CPU store into it", AddressReadAfterCpuStore},
        {"a plain CPU read right after a device wait", ReadAfterDeviceWait},
        {"a CPU read between two submits", CpuReadsBetweenSubmits},
        {"a CPU read after every label", CpuReadsAfterEveryLabel},
        {"a CPU store between two submits", CpuStoresBetweenSubmits},
        {"a flush for the CPU between two submits", FlushHookBetweenSubmits},
        {"a fill packet over a range a draw stored to", FillOverOwedRange},
        {"a new build binding an owed range with device memory full", NewBuildJoinsWhenFull},
        {"a copy packet reading a buffer a draw stored to", CopyPacketReadsShaderBytes},
        {"a second staged buffer past the cap", EvictionCopiesBackFirst},
        {"two dispatches filling one staged buffer", DispatchesShareOneShadow},
#ifdef _WIN32
        {"a CPU access through a guest view mapped after a draw stored", LaterViewSeesOwedBytes},
        {"a CPU access through a second view while the copy-back is in flight", OtherViewWaitsForCopyBack},
        {"a CPU access through a view past the view list's capacity", UnlistableViewSeesOwedBytes},
        {"a resident probe while another read trap is released", ProbeOutlivesOtherTrapRelease},
#endif
        {"work scoped to a second device", OtherDeviceLeavesShadowOwed},
    };
    const char* mode = scene.resident ? "with resident staging" : "without resident staging";
    for (const auto& [name, test] : cases) {
        Reported.clear();
        const auto owedBefore = GuestBufferMemory::PassStagingTotals().owed;
        const auto failure = owedBefore != 0 ? std::to_string(owedBefore) + " shadows were owed before the case began" : test(scene);
        std::printf("resident staging, %s %s (%s): %s\n", name, mode, Reported.c_str(), failure.empty() ? "passed" : failure.c_str());
        if (!failure.empty()) failures.push_back(std::string(name) + " " + mode + ": " + failure);
    }
}

}

int main() {
    try {
#ifdef _WIN32
        _putenv_s("APS5_PROFILE_DRAW", "1");
#else
        setenv("APS5_PROFILE_DRAW", "1", 1);
#endif
        bool deferrable = false;
        bool traps = false;
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
            deferrable = context.pushDescriptors || context.bufferDeviceAddress;
            traps = context.readTrapsOverHostPointerImports && std::getenv("APS5_NO_LABEL_READ_TRAP") == nullptr && AgcDriver::GuestMemory::WriteWatched();
            if (context.hostImportAlignment == 0) {
                std::puts("resident staging tests skipped, host imports are unavailable on this device, so no buffer is ever staged");
                return VulkanTestSkipped;
            }
        }
        struct ShutdownGuard {
            ~ShutdownGuard() { try { AgcDriverShutdown_nid_postfix(); } catch (...) {} }
        } shutdown;
        Registered(VertexHeader, VertexCode.data(), sizeof(VertexCode), 2);
        Registered(StorePixelHeader, StorePixelCode.data(), sizeof(StorePixelCode), 1);
        Registered(MarkedStorePixelHeader, MarkedStorePixelCode.data(), sizeof(MarkedStorePixelCode), 1);
        Registered(FreshMarkedStorePixelHeader, FreshMarkedStorePixelCode.data(), sizeof(FreshMarkedStorePixelCode), 1);
        Registered(StoreOneHeader, StoreOneCode.data(), sizeof(StoreOneCode), 0);
        Registered(StoreTwoHeader, StoreTwoCode.data(), sizeof(StoreTwoCode), 0);
        Registered(CopyHeader, CopyCode.data(), sizeof(CopyCode), 0);
        Registered(StoreBothHeader, StoreBothCode.data(), sizeof(StoreBothCode), 0);
        Registered(AddressCopyHeader, AddressCopyCode.data(), sizeof(AddressCopyCode), 0);
        Region control(BlockBytes);
        Region targetA(BlockBytes);
        Region targetB(BlockBytes);
        Region nodes(NodeBytes);
        Region otherNodes(NodeBytes);
        Region fills(NodeBytes);
        for (const auto* region : {&targetA, &targetB, &nodes, &otherNodes}) Import(*region);
        std::optional<Region> shared;
#ifdef _WIN32
        if (AgcDriver::GuestMemory::WriteWatched()) {
            shared.emplace(NodeBytes, Region::Shared{});
            Import(*shared);
        }
#endif
        if (!AgcDriver::GuestMemory::Watched(targetA.Address(), TargetBytes)) {
            std::puts("resident staging tests skipped, the device does not keep host imports write-watched");
            return VulkanTestSkipped;
        }
        std::vector<std::string> failures;
#ifdef _WIN32
        RunAll(Scene{control, targetA, targetB, nodes, otherNodes, fills, true, deferrable, traps, shared ? &*shared : nullptr}, failures);
#endif
        RunAll(Scene{control, targetA, targetB, nodes, otherNodes, fills, false, deferrable, traps, shared ? &*shared : nullptr}, failures);
#ifdef _WIN32
        {
            Reported.clear();
            const auto failure = ShutdownCopiesBack(Scene{control, targetA, targetB, nodes, otherNodes, fills, true, deferrable, traps, nullptr});
            std::printf("resident staging, a driver shutdown with a shadow owed (%s): %s\n", Reported.c_str(), failure.empty() ? "passed" : failure.c_str());
            if (!failure.empty()) failures.push_back("a driver shutdown with a shadow owed: " + failure);
        }
#endif
        if (!failures.empty()) {
            std::string message = "resident staging: a staged buffer that GPU work stored to did not hold the stored bytes, or its shadow was copied in or back at the wrong time:";
            for (const auto& failure : failures) message += "\n  " + failure;
            Require(false, message);
        }
        AgcDriverShutdown_nid_postfix();
        std::puts("resident staging tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
