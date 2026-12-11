#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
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
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::Require;
using Texel = std::array<std::byte, 4>;
constexpr std::size_t TargetBytes = 1024;
constexpr std::size_t Margin = 256;
constexpr std::size_t BlockBytes = 65536;
struct Shape {
    std::uint32_t width;
    std::uint32_t tileMode;
    std::size_t bytes;
};
constexpr Shape Linear{64, 0, TargetBytes};
constexpr Shape Tiled{256, 0x1b, 2 * BlockBytes};
std::atomic<std::uint64_t> shadowedBegin{0};
std::atomic<std::uint64_t> shadowedEnd{0};
std::atomic<std::size_t> shadowPublishes{0};
constexpr std::byte Kept{0x40};
constexpr Texel Untouched{Kept, Kept, Kept, Kept};
constexpr Texel Red{std::byte{0xff}, std::byte{0x00}, std::byte{0x00}, std::byte{0xff}};
constexpr Texel Green{std::byte{0x00}, std::byte{0xff}, std::byte{0x00}, std::byte{0xff}};
alignas(256) std::array<std::byte, Margin + TargetBytes + Margin> Pixels{};
alignas(256) std::array<std::uint32_t, 64> Source{};
alignas(256) constexpr std::array<std::uint32_t, 16> VertexCode{
    0x7e000d05u, 0x080200f4u, 0x10020300u, 0x100202f4u, 0x060202f3u, 0x060400f3u, 0x10040500u, 0x060404f3u,
    0x7e060280u, 0x7e0802f2u, 0xf80008cfu, 0x04030201u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 16> RedCode{
    0x7e020280u, 0xe0301000u, 0x80000201u, 0xbf8c3f70u, 0x7e000280u, 0x7e0602f2u, 0xf800180fu, 0x03010002u, 0xbf810000u,
};
constexpr std::array<std::uint32_t, 16> ReadCode(std::uint32_t offset, std::uint32_t convert) {
    return {0x7e020280u, 0xe0301000u | offset, 0x80000201u, 0xbf8c3f70u, convert, 0x100404ffu, 0x3b808081u, 0x7e000280u, 0x7e0602f2u, 0xf800180fu, 0x03000200u, 0xbf810000u};
}
constexpr std::uint32_t RedByte = 0x7e042302u;
constexpr std::uint32_t GreenByte = 0x7e042502u;
alignas(256) constexpr auto GreenCode = ReadCode(0, RedByte);
alignas(256) constexpr auto GreenWideCode = ReadCode(Margin, RedByte);
alignas(256) constexpr auto ChainCode = ReadCode(0, GreenByte);
alignas(256) constexpr auto ChainWideCode = ReadCode(Margin, GreenByte);
alignas(256) constexpr std::array<std::uint32_t, 9> FillCode{
    0xd7460004u, 0x04010c08u, 0x7e000204u, 0x7e020205u, 0x7e040206u, 0x7e060207u, 0xe01c2000u, 0x80000004u, 0xbf810000u,
};

void Append(std::vector<std::uint32_t>& commands, std::uint32_t opcode, std::initializer_list<std::uint32_t> payload) {
    commands.push_back(0xc0000000u | (static_cast<std::uint32_t>(payload.size() - 1) << 16u) | (opcode << 8u));
    commands.insert(commands.end(), payload);
}

std::array<std::uint32_t, 4> Descriptor(const void* pointer, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u) & 0xffffu, bytes, 0x31016facu};
}

void AppendDraw(std::vector<std::uint32_t>& commands, std::uintptr_t color, const Shape& shape, const std::uint32_t* code, const std::array<std::uint32_t, 4>& descriptor, std::uint32_t info = 0x28028) {
    const auto vertex = reinterpret_cast<std::uintptr_t>(VertexCode.data());
    const auto pixel = reinterpret_cast<std::uintptr_t>(code);
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> context{
        {0x2d5, 0x2000},
        {0x1b6, 0}, {0x207, 0}, {0x200, 0}, {0x203, 0x800},
        {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
        {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240},
        {0x8e, 0xf}, {0x8f, 0xf}, {0x202, 0xcc0010},
        {0x1c4, 0}, {0x1c5, 9}, {0x1c3, 4}, {0x31c, info},
        {0x31b, 0}, {0x31d, 0}, {0x3b0, ((shape.width - 1u) << 14u) | 3u},
        {0x3b8, 0x9000000u | (shape.tileMode << 14u)}, {0x1e0, 0},
        {0xc, 0}, {0xd, (4u << 16u) | shape.width},
        {0x81, 0x80000000}, {0x82, (4u << 16u) | shape.width},
        {0x90, 0x80000000}, {0x91, (4u << 16u) | shape.width},
        {0x94, 0x80000000}, {0x95, (4u << 16u) | shape.width},
        {0x10f, std::bit_cast<std::uint32_t>(static_cast<float>(shape.width) / 2.0f)}, {0x110, std::bit_cast<std::uint32_t>(static_cast<float>(shape.width) / 2.0f)},
        {0x111, std::bit_cast<std::uint32_t>(-2.0f)}, {0x112, std::bit_cast<std::uint32_t>(2.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0},
        {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)},
        {0x2fe, 0}, {0x302, 0}, {0x306, 0}, {0x30a, 0},
    };
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> shader{
        {0xc8, static_cast<std::uint32_t>(vertex >> 8u)}, {0xc9, static_cast<std::uint32_t>(vertex >> 40u)}, {0x8b, 0u},
        {0x008, static_cast<std::uint32_t>(pixel >> 8u)}, {0x009, static_cast<std::uint32_t>(pixel >> 40u)}, {0x00b, 4u << 1u},
        {0x00c, descriptor[0]}, {0x00d, descriptor[1]}, {0x00e, descriptor[2]}, {0x00f, descriptor[3]},
    };
    Append(commands, 0x79, {0x242, 4});
    for (const auto& [offset, value] : context) Append(commands, 0x69, {offset, value});
    for (const auto& [offset, value] : shader) Append(commands, 0x76, {offset, value});
    Append(commands, 0x69, {0x318, static_cast<std::uint32_t>(color >> 8u)});
    Append(commands, 0x69, {0x390, static_cast<std::uint32_t>(color >> 40u)});
    Append(commands, 0x2d, {3, 2});
}

void Submit(std::vector<std::uint32_t> commands) {
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "read-only buffer over the render target: submission failed");
    AgcDriverWaitIdle_nid_postfix();
}

class Region {
public:
    explicit Region(std::size_t bytes) : bytes(bytes), arena(AgcDriver::GuestMemory::WriteWatched()) {
#ifdef _WIN32
        if (arena) {
            data = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, BlockBytes));
            if (data != nullptr) GuestArena::GuestArenaCommit_nid_postfix(data, bytes, PAGE_READWRITE, bytes);
        } else {
            data = static_cast<std::byte*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        }
#else
        if (arena) {
            void* raw = mmap(nullptr, bytes + BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            Require(raw != MAP_FAILED, "read-only buffer over the render target: cannot map the guest region");
            const auto begin = reinterpret_cast<std::uintptr_t>(raw);
            const auto aligned = (begin + BlockBytes - 1) & ~(static_cast<std::uintptr_t>(BlockBytes) - 1);
            if (aligned != begin) munmap(raw, aligned - begin);
            if (aligned + bytes != begin + bytes + BlockBytes) munmap(reinterpret_cast<void*>(aligned + bytes), begin + BlockBytes - aligned);
            data = reinterpret_cast<std::byte*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(data, bytes);
        } else {
            data = static_cast<std::byte*>(std::aligned_alloc(BlockBytes, bytes));
        }
#endif
        Require(data != nullptr, "read-only buffer over the render target: cannot allocate the guest region");
        std::fill(data, data + bytes, Kept);
        GuestAllocations::Mutation().Add(data, bytes, true, true, true);
    }
    ~Region() {
        GuestAllocations::Mutation().Remove(data);
#ifdef _WIN32
        if (arena) {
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
    std::byte* Data() const { return data; }
    std::size_t bytes;

private:
    bool arena;
    std::byte* data = nullptr;
};

void Import(const Region& region) {
    const auto address = reinterpret_cast<std::uintptr_t>(region.Data());
    const auto kept = std::bit_cast<std::uint32_t>(Untouched);
    const std::vector<std::uint32_t> userData{
        static_cast<std::uint32_t>(address),
        static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (16u << 16u),
        static_cast<std::uint32_t>(region.bytes / 16u),
        0x4bfacu,
        kept,
        kept,
        kept,
        kept,
    };
    std::vector<std::uint32_t> commands;
    const auto code = reinterpret_cast<std::uintptr_t>(FillCode.data());
    Append(commands, 0x76, {0x207, 64, 1, 1});
    Append(commands, 0x76, {0x20c, static_cast<std::uint32_t>(code >> 8u), static_cast<std::uint32_t>(code >> 40u)});
    Append(commands, 0x76, {0x213, (static_cast<std::uint32_t>(userData.size()) << 1u) | 0x80u});
    commands.push_back(0xc0007600u | (static_cast<std::uint32_t>(userData.size()) << 16u));
    commands.push_back(0x240u);
    commands.insert(commands.end(), userData.begin(), userData.end());
    commands.insert(commands.end(), {0xc0031500u, static_cast<std::uint32_t>(region.bytes / 1024u), 1, 1, 0x41u});
    Submit(std::move(commands));
}

class Target {
public:
    Target(std::span<std::byte> backing, std::size_t lead, Shape shape, const char* name) : backing(backing), bytes(backing.subspan(lead, shape.bytes)), shape(shape), name(name) {}

    std::vector<bool> RedTexels() {
        fill();
        std::vector<std::uint32_t> commands;
        AppendDraw(commands, address(), shape, RedCode.data(), Descriptor(Source.data(), sizeof(Source)));
        Submit(std::move(commands));
        settle();
        std::vector<bool> covered(bytes.size() / 4);
        std::size_t count = 0;
        for (std::size_t texel = 0; texel < covered.size(); ++texel) {
            const auto value = at(texel);
            covered[texel] = value == Red;
            Require(covered[texel] || value == Untouched, std::string(name) + ": the red draw wrote " + Describe(value) + " to texel " + std::to_string(texel));
            count += covered[texel] ? 1 : 0;
        }
        Require(count != 0 && count != covered.size(), std::string(name) + ": the red draw did not cover part of the render target");
        for (std::size_t unit = 0; unit < covered.size(); unit += BlockBytes / 4) {
            Require(std::any_of(covered.begin() + static_cast<std::ptrdiff_t>(unit), covered.begin() + static_cast<std::ptrdiff_t>(std::min(covered.size(), unit + BlockBytes / 4)), [](bool texel) { return texel; }), std::string(name) + ": the red draw wrote nothing into the 64 KiB unit at byte " + std::to_string(unit * 4));
        }
        return covered;
    }

    void ReadsEarlierDraws(const std::vector<bool>& covered, std::size_t read, bool oneSubmission, bool wide, bool chained, const char* pass) {
        Require(read * 4 < Margin, std::string(name) + ": the first texel the red draw wrote lies too far into the target");
        fill();
        std::vector<std::uint32_t> commands;
        const auto next = [&] {
            if (oneSubmission) return;
            Submit(std::move(commands));
            commands.clear();
        };
        const auto* texel = bytes.data() + read * 4;
        const auto descriptor = wide ? Descriptor(texel - Margin, static_cast<std::uint32_t>(backing.data() + backing.size() - (texel - Margin))) : Descriptor(texel, 4);
        AppendDraw(commands, address(), shape, RedCode.data(), Descriptor(Source.data(), sizeof(Source)));
        next();
        AppendDraw(commands, address(), shape, wide ? GreenWideCode.data() : GreenCode.data(), descriptor);
        if (chained) {
            next();
            AppendDraw(commands, address(), shape, wide ? ChainWideCode.data() : ChainCode.data(), descriptor);
        }
        Submit(std::move(commands));
        settle();
        const std::string what = std::string(name) + ", " + pass + (wide ? ", a V# from before the target to past its end" : ", a 4-byte V#") + (chained ? ", three draws" : ", two draws") + (oneSubmission ? " in one submission" : ", one submission per draw");
        for (std::size_t index = 0; index < covered.size(); ++index) {
            const auto value = at(index);
            if (!covered[index]) {
                Require(value == Untouched, what + ": texel " + std::to_string(index) + " outside the draws holds " + Describe(value));
                continue;
            }
            Require(value != Red, what + ": texel " + std::to_string(index) + " kept the red draw's color, so the draws reading the render target did not run");
            const auto readText = std::to_string(read);
            Require(value != Untouched && !(value == Texel{std::byte{0x00}, Kept, std::byte{0x00}, std::byte{0xff}}), what + ": texel " + std::to_string(index) + " holds " + Describe(value) + ", so a draw read texel " + readText + " as it was before the red draw");
            Require(!chained || value != Texel{std::byte{0x00}, std::byte{0x00}, std::byte{0x00}, std::byte{0xff}}, what + ": texel " + std::to_string(index) + " holds 00 00 00 ff, so the third draw read texel " + readText + " as the red draw left it, not as the second draw wrote it");
            Require(value == Green, what + ": texel " + std::to_string(index) + " holds " + Describe(value) + " instead of 00 ff 00 ff");
        }
    }

private:
    static std::string Describe(const Texel& texel) {
        char text[16];
        std::snprintf(text, sizeof(text), "%02x %02x %02x %02x", static_cast<unsigned>(texel[0]), static_cast<unsigned>(texel[1]), static_cast<unsigned>(texel[2]), static_cast<unsigned>(texel[3]));
        return text;
    }
    std::uintptr_t address() const { return reinterpret_cast<std::uintptr_t>(bytes.data()); }
    void fill() { std::fill(backing.begin(), backing.end(), Kept); }
    void settle() {
        AgcDriver::Graphics::StorageTexture::FlushPending(address(), bytes.size(), nullptr, "test read");
        AgcDriver::GuestMemory::FlushGpuWrites(address(), bytes.size());
    }
    Texel at(std::size_t texel) const { return {bytes[texel * 4], bytes[texel * 4 + 1], bytes[texel * 4 + 2], bytes[texel * 4 + 3]}; }

    std::span<std::byte> backing;
    std::span<std::byte> bytes;
    Shape shape;
    const char* name;
};

void CountShadowPublish(std::uint64_t begin, std::uint64_t end) {
    if (begin < shadowedEnd.load(std::memory_order_relaxed) && shadowedBegin.load(std::memory_order_relaxed) < end) shadowPublishes.fetch_add(1, std::memory_order_relaxed);
}

bool RetiledIntoShadow(std::uintptr_t color) {
    std::vector<std::uint32_t> commands;
    AppendDraw(commands, color, Tiled, RedCode.data(), Descriptor(Source.data(), sizeof(Source)));
    Submit(std::move(commands));
    AgcDriver::Graphics::StorageTexture::FlushPending(color, Tiled.bytes, nullptr, "test", AgcDriver::Graphics::PublishScope::None);
    const bool shadowed = AgcDriver::Graphics::AnyShadowedOverlaps(color, Tiled.bytes);
    AgcDriver::Graphics::StorageTexture::FlushPending(color, Tiled.bytes, nullptr, "test read");
    AgcDriver::GuestMemory::FlushGpuWrites(color, Tiled.bytes);
    return shadowed;
}

void ExpectRefused(std::vector<std::uint32_t> commands, const std::string& what) {
    try {
        Submit(std::move(commands));
    } catch (const std::exception& error) {
        if (std::string(error.what()).find("shader buffer reads the render target while another image's results over it are not stored") != std::string::npos) return;
        throw;
    }
    Require(false, what + ": a draw with a read-only V# over the target was accepted while the other image's results were pending");
}

void RedOnce(std::uintptr_t color) {
    std::vector<std::uint32_t> commands;
    AppendDraw(commands, color, Linear, RedCode.data(), Descriptor(Source.data(), sizeof(Source)));
    Submit(std::move(commands));
    AgcDriver::Graphics::StorageTexture::FlushPending(color, TargetBytes, nullptr, "test read");
}

bool Imported(std::uintptr_t color) {
    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    const auto* recorder = AgcDriver::Graphics::Recorder::Active();
    Require(recorder != nullptr, "read-only buffer over the render target: no active recorder");
    AgcDriver::Graphics::Context probe{};
    probe.device = recorder->Device();
    probe.hostImportAlignment = 1;
    return AgcDriver::Graphics::HostImportCovers(probe, color, TargetBytes);
}

bool RefusedOverAnotherImage(std::byte* base, bool cachedHit) {
    const auto color = reinterpret_cast<std::uintptr_t>(base + Margin);
    std::fill(base, base + Margin + TargetBytes + Margin, Kept);
    if (cachedHit) {
        std::vector<std::uint32_t> accepted;
        AppendDraw(accepted, color, Linear, RedCode.data(), Descriptor(Source.data(), sizeof(Source)));
        AppendDraw(accepted, color, Linear, GreenCode.data(), Descriptor(base + Margin, 4));
        Submit(std::move(accepted));
    }
    if (!Imported(color)) return false;
    RedOnce(color);
    std::vector<std::uint32_t> commands;
    AppendDraw(commands, color, Linear, RedCode.data(), Descriptor(Source.data(), sizeof(Source)), 0x28428);
    AppendDraw(commands, color, Linear, GreenCode.data(), Descriptor(base + Margin, 4));
    ExpectRefused(std::move(commands), cachedHit ? "resident target under an 8_8_8_8 UINT draw's results, the read draw a cached build" : "resident target under an 8_8_8_8 UINT draw's results");
    return true;
}

bool AcceptedPastItsAllocation(Region& first, Region& second) {
    auto& below = first.Data() < second.Data() ? first : second;
    auto& above = first.Data() < second.Data() ? second : first;
    constexpr std::uint32_t Stride = 16;
    constexpr std::uint32_t Records = 0x10000000;
    const auto color = reinterpret_cast<std::uintptr_t>(above.Data() + Margin);
    if (color + TargetBytes - reinterpret_cast<std::uintptr_t>(below.Data()) > std::uint64_t{Stride} * Records) return false;
    Import(below);
    Import(above);
    if (!Imported(color)) return false;
    RedOnce(color);
    auto descriptor = Descriptor(below.Data(), Records);
    descriptor[1] |= Stride << 16u;
    for (const auto* pass : {"first build", "cached build"}) {
        std::vector<std::uint32_t> commands;
        AppendDraw(commands, color, Linear, RedCode.data(), Descriptor(Source.data(), sizeof(Source)), 0x28428);
        AppendDraw(commands, color, Linear, GreenCode.data(), descriptor);
        try {
            Submit(std::move(commands));
        } catch (const std::exception& error) {
            Require(false, std::string("a read-only V# declaring 4 GiB from a registered allocation that ends below the target, ") + pass + ", was refused while an 8_8_8_8 UINT draw's results were pending: " + error.what());
        }
        AgcDriver::Graphics::StorageTexture::FlushPending(color, TargetBytes, nullptr, "test read");
    }
    return true;
}

void ReadsEarlierDraws(Target target) {
    const auto covered = target.RedTexels();
    std::size_t read = 0;
    while (!covered[read]) ++read;
    for (const auto* pass : {"first build", "cached build"}) {
        for (const bool wide : {false, true}) {
            for (const bool chained : {false, true}) {
                target.ReadsEarlierDraws(covered, read, true, wide, chained, pass);
                target.ReadsEarlierDraws(covered, read, false, wide, chained, pass);
            }
        }
    }
}

}

int main(int argc, char** argv) {
    try {
        const std::string mode = argc > 1 ? argv[1] : "";
        const std::string only = mode == "--case" && argc > 2 ? argv[2] : "";
        Require(mode.empty() || only == "cached-hit", "usage: [--case cached-hit]");
        bool imports = false;
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            imports = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device).hostImportAlignment != 0;
        }
        std::unique_ptr<Region> region;
        std::unique_ptr<Region> other;
        struct ShutdownGuard {
            ~ShutdownGuard() { try { AgcDriverShutdown_nid_postfix(); } catch (...) {} }
        } shutdown;
        Source.fill(0);
        Source[0] = std::bit_cast<std::uint32_t>(1.0f);
        if (!only.empty()) {
            if (!imports) {
                std::puts("skipped, host imports are unavailable: the case needs resident targets");
                return VulkanTestSkipped;
            }
            region = std::make_unique<Region>(4 * BlockBytes);
            Import(*region);
            other = std::make_unique<Region>(BlockBytes);
            if (!AcceptedPastItsAllocation(*region, *other)) std::puts("read-only buffer over the render target: the target's memory or a second allocation 4 GiB or less below it was not imported, so the V# past its allocation case is skipped");
            if (!RefusedOverAnotherImage(region->Data(), true)) {
                std::puts("skipped, the target's memory was not imported (it is copied): the case needs a resident target");
                return VulkanTestSkipped;
            }
            std::printf("read-only buffer over the render target, case %s: passed\n", only.c_str());
            return 0;
        }
        ReadsEarlierDraws(Target(Pixels, Margin, Linear, "copied target"));
        if (imports) {
            region = std::make_unique<Region>(4 * BlockBytes);
            Import(*region);
            ReadsEarlierDraws(Target(std::span<std::byte>(region->Data(), Margin + TargetBytes + Margin), Margin, Linear, "resident target"));
            if (AgcDriver::Graphics::UnitShadowEnabled()) {
                shadowedBegin = reinterpret_cast<std::uintptr_t>(region->Data() + BlockBytes);
                shadowedEnd = shadowedBegin + Tiled.bytes;
                AgcDriver::Graphics::SetPublishSelectedHook(&CountShadowPublish);
                ReadsEarlierDraws(Target(std::span<std::byte>(region->Data(), BlockBytes + Tiled.bytes + Margin), BlockBytes, Tiled, "resident tiled target over two 64 KiB units"));
                AgcDriver::Graphics::SetPublishSelectedHook(nullptr);
                if (RetiledIntoShadow(shadowedBegin)) Require(shadowPublishes != 0, "resident tiled target over two 64 KiB units: no unit shadow over the target was published, so its results never went through unit shadows");
                else std::puts("read-only buffer over the render target: the write-back did not retile the resident tiled target into the unit shadow, so no unit shadow publish is checked");
            } else {
                std::puts("read-only buffer over the render target: unit shadows are off, so the resident tiled target case is skipped");
            }
            AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(region->Data()), region->bytes, nullptr, "test release");
            other = std::make_unique<Region>(BlockBytes);
            if (!AcceptedPastItsAllocation(*region, *other)) std::puts("read-only buffer over the render target: the target's memory or a second allocation 4 GiB or less below it was not imported, so the V# past its allocation case is skipped");
            if (!RefusedOverAnotherImage(region->Data(), false)) std::puts("read-only buffer over the render target: the target's memory was not imported (it is copied), so the resident refusal case is skipped");
        } else {
            std::puts("read-only buffer over the render target: no host import on this device, so the resident target case is skipped");
        }
        std::puts("read-only buffer over the render target tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
