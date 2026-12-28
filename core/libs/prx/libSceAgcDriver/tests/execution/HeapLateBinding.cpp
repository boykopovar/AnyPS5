#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PushChannel.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BindlessTable.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestMirror.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureService.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <new>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef CopyMemory
#undef FillMemory
#endif

namespace {

constexpr std::uint32_t GuestReadWrite = 0x04u;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 4;
constexpr std::uint32_t Lanes = 64;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Stride = 48;
constexpr std::uint32_t Records = 4;
constexpr std::size_t BlockBytes = 65536;

alignas(256) constexpr std::array<std::uint32_t, 28> SampleTableCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu,
    0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c8f08u, 0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u,
    0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 30> SampleTableByAddressCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x7e020280u, 0xdc308000u,
    0x03080001u, 0xbf8c3f70u, 0x7e220503u, 0x9312b011u, 0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e020d01u,
    0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c8f08u, 0x01090401u, 0x7e120202u,
    0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 16> StoreLaneTableCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u,
    0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e040280u, 0x7e080301u, 0xf0208f08u, 0x00090401u, 0xbf810000u,
};

template <std::uint32_t Row, std::uint32_t Value>
alignas(256) constexpr auto StoreRowCode = [] {
    static_assert(Value >= 1u && Value <= 64u);
    std::array<std::uint32_t, StoreLaneTableCode.size() + 1u> code{};
    std::copy_n(StoreLaneTableCode.begin(), 11, code.begin());
    code[11] = 0x7e0402ffu;
    code[12] = Row;
    code[13] = 0x4a080280u + Value;
    std::copy(StoreLaneTableCode.begin() + 13, StoreLaneTableCode.end(), code.begin() + 14);
    return code;
}();

template <std::uint32_t Side, std::uint32_t Rows, std::uint32_t Row>
alignas(256) constexpr auto SampleRowCode = [] {
    auto code = SampleTableCode;
    code[16] = std::bit_cast<std::uint32_t>(1.0f / static_cast<float>(Side));
    code[18] = std::bit_cast<std::uint32_t>((static_cast<float>(Row) + 0.5f) / static_cast<float>(Rows));
    return code;
}();

alignas(256) constexpr std::array<std::uint32_t, 10> CopyWordCode{
    0xf4080100u, 0xfa000000u, 0xf4080700u, 0xfa000020u, 0x7e000280u,
    0xe0302000u, 0x80010100u, 0xe0702000u, 0x80070100u, 0xbf810000u,
};

constexpr std::array<std::uint32_t, 4> PointClamp{0x92u, (4u * 256u) << 12u, 0u, 0u};

using TableWords = std::array<std::uint32_t, Records * Stride / 4>;
using KeyWords = std::array<std::uint32_t, 64>;
TableWords* TablePointer = nullptr;
KeyWords* KeysPointer = nullptr;

struct Slot {
    alignas(4096) std::array<std::uint32_t, 32> srt{};
    alignas(4096) std::array<std::uint32_t, Lanes * 4> output{};
    alignas(4096) volatile std::uint32_t done = 0;
    alignas(4096) volatile std::uint32_t gate = 0;
};

std::array<Slot*, 2> SlotPointers{};

std::uint32_t Low(const volatile void* pointer) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

std::uint32_t High(const volatile void* pointer) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)) >> 32u);
}

std::array<std::uint32_t, 4> Buffer(const void* base, std::uint32_t bytes) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(base));
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::array<std::uint32_t, 4> Image(const void* texels, std::uint32_t width = Width, std::uint32_t height = Height, std::uint32_t tileMode = 0) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    return {static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((width - 1u) & 3u) << 30u), ((width - 1u) >> 2u) | ((height - 1u) << 14u) | (1u << 31u), 0xfacu | (tileMode << 20u) | (Type2D << 28u)};
}

void SetRecord(std::uint32_t record, const void* texels, std::uint32_t width = Width, std::uint32_t height = Height, std::uint32_t tileMode = 0) {
    auto* words = TablePointer->data() + record * (Stride / 4u);
    std::fill(words, words + Stride / 4u, 0u);
    std::copy(PointClamp.begin(), PointClamp.end(), words);
    const auto image = Image(texels, width, height, tileMode);
    std::copy(image.begin(), image.end(), words + 4);
}

struct Texels {
    Texels() {
        data = static_cast<std::uint32_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, BlockBytes));
        Require(data != nullptr, "cannot reserve guest memory for the texels");
        GuestArena::GuestArenaCommit_nid_postfix(data, BlockBytes, GuestReadWrite, BlockBytes);
        Register();
    }

    void Register() {
        GuestAllocations::Mutation mutation;
        mutation.Add(data, BlockBytes, true, true, true);
    }

    void Unregister() {
        AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(data), BlockBytes, nullptr, "test release");
        GuestAllocations::Mutation mutation;
        mutation.Remove(data);
    }

    void Fill(std::uint32_t base) {
        for (std::uint32_t index = 0; index < Width * Height; ++index) data[index] = base + index;
    }

    std::uint32_t* data = nullptr;
};

void SetShaderRegister(std::vector<std::uint32_t>& words, std::uint32_t offset, std::uint32_t value) {
    words.insert(words.end(), {0xc0017600u, offset, value});
}

void Dispatch(std::vector<std::uint32_t>& words, const void* code, const Slot& slot) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(code));
    SetShaderRegister(words, 0x20c, static_cast<std::uint32_t>(address >> 8u));
    SetShaderRegister(words, 0x20d, static_cast<std::uint32_t>(address >> 40u) & 0xffu);
    SetShaderRegister(words, 0x207, Lanes);
    SetShaderRegister(words, 0x208, 1);
    SetShaderRegister(words, 0x209, 1);
    SetShaderRegister(words, 0x212, 0);
    SetShaderRegister(words, 0x213, 2u << 1u);
    SetShaderRegister(words, 0x240, Low(slot.srt.data()));
    SetShaderRegister(words, 0x241, High(slot.srt.data()));
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, 0x41u});
}

void WriteData(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0033700u, 0x00100200u, Low(target), High(target), value});
}

void ReleaseLabel(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0064900u, 0x514u, (1u << 29u) | (2u << 24u), Low(target), High(target), value, 0u, 0u});
}

void FillMemory(std::vector<std::uint32_t>& words, void* target, std::uint32_t value, std::uint32_t bytes) {
    words.insert(words.end(), {0xc0055000u, 2u << 29u, value, 0u, Low(target), High(target), bytes});
}

void CopyMemory(std::vector<std::uint32_t>& words, void* target, const void* source, std::uint32_t bytes) {
    words.insert(words.end(), {0xc0055000u, 0x60000000u, Low(source), High(source), Low(target), High(target), bytes});
}

void WaitFor(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0053c00u, 0x13u, Low(target), High(target), value, 0xffffffffu, 0x19u});
}

void Prepare(Slot& slot) {
    const auto table = Buffer(TablePointer->data(), static_cast<std::uint32_t>(sizeof(TableWords)));
    const auto keys = Buffer(KeysPointer->data(), static_cast<std::uint32_t>(sizeof(KeyWords)));
    const auto output = Buffer(slot.output.data(), static_cast<std::uint32_t>(sizeof(slot.output)));
    std::copy(table.begin(), table.end(), slot.srt.begin());
    std::copy(keys.begin(), keys.end(), slot.srt.begin() + 4);
    std::copy(output.begin(), output.end(), slot.srt.begin() + 8);
    slot.output.fill(0xdeadbeefu);
    slot.done = 0;
}

void Submit(std::uint32_t queue, const std::vector<std::uint32_t>& words) {
    auto copy = words;
    Packet packet{copy.data(), static_cast<std::uint32_t>(copy.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(queue, &packet) == 0, "compute submit failed");
}

void WaitDone(const Slot& slot, const std::string& what) {
    const auto start = std::chrono::steady_clock::now();
    while (slot.done == 0) {
        Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(60), what + ": the dispatch did not finish");
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
}

void Run(std::uint32_t queue, Slot& slot, const void* code, const std::string& what) {
    Prepare(slot);
    std::vector<std::uint32_t> words;
    Dispatch(words, code, slot);
    WriteData(words, &slot.done, 1);
    Submit(queue, words);
    WaitDone(slot, what);
}

void RequireSampled(const Slot& slot, const std::function<std::uint32_t(std::uint32_t)>& expected, const std::string& what) {
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        const auto read = slot.output[lane * 4u];
        Require(read == expected(lane), what + ": lane " + std::to_string(lane) + " sampled 0x" + std::to_string(read) + ", expected 0x" + std::to_string(expected(lane)));
    }
}

void Store(std::uint32_t queue, Slot& slot, const std::string& what) {
    Run(queue, slot, StoreLaneTableCode.data(), what);
}

bool LazyHeap() {
    return AgcDriver::Graphics::TextureService::OptionsFromEnvironment(0).lazy;
}

void Sample(std::uint32_t queue, Slot& slot, const std::function<std::uint32_t(std::uint32_t)>& expected, const std::string& what) {
    Run(queue, slot, SampleTableCode.data(), what);
    if (LazyHeap()) {
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            const auto read = slot.output[lane * 4u];
            Require(read == expected(lane) || read == 0u, what + ", lazy: the first dispatch's lane " + std::to_string(lane) + " sampled 0x" + std::to_string(read) + ", neither the null read nor 0x" + std::to_string(expected(lane)));
        }
        AgcDriverWaitIdle_nid_postfix();
        Run(queue, slot, SampleTableCode.data(), what + ", lazy: the second dispatch");
    }
    RequireSampled(slot, expected, what);
}

struct LoneTexels {
    LoneTexels() {
        region = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(3u * BlockBytes, BlockBytes));
        Require(region != nullptr, "cannot reserve guest memory for the lone image");
        data = reinterpret_cast<std::uint32_t*>(region + BlockBytes);
        Map();
    }

    void Map() {
        GuestArena::GuestArenaCommit_nid_postfix(data, BlockBytes, GuestReadWrite, BlockBytes);
        GuestAllocations::Mutation mutation;
        mutation.Add(data, BlockBytes, true, true, true);
    }

    void Unmap() {
        AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(data), BlockBytes, nullptr, "test release");
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(data);
        }
        GuestArena::GuestArenaReset_nid_postfix(data, BlockBytes);
    }

    void Fill(std::uint32_t base) {
        for (std::uint32_t index = 0; index < Width * Height; ++index) data[index] = base + index;
    }

    bool Armed() const {
        return GuestArena::GuestArenaWriteNoticesArmed_nid_no_patch(reinterpret_cast<std::uintptr_t>(data), BlockBytes);
    }

    bool Writable() const {
#ifdef _WIN32
        MEMORY_BASIC_INFORMATION info{};
        return VirtualQuery(data, &info, sizeof(info)) == sizeof(info) && info.Protect == PAGE_READWRITE;
#else
        return true;
#endif
    }

    bool Held() const {
        return GuestArena::GuestArenaArmingHeld_nid_no_patch(reinterpret_cast<std::uintptr_t>(data), BlockBytes);
    }

    std::uint8_t* region = nullptr;
    std::uint32_t* data = nullptr;
};

void LoneTableTests(Slot& slot, Texels& texels, const Texels& other) {
    constexpr std::uint32_t Turns = 16u;
    LoneTexels lone;
    auto* const shared = TablePointer;
    TablePointer = new (lone.data) TableWords{};
    SetRecord(1, texels.data);
    (*KeysPointer)[0] = 1;
    for (std::uint32_t turn = 0; turn < Turns; ++turn) Sample(0x20, slot, [&](std::uint32_t lane) { return texels.data[lane]; }, "an image table alone in its 64 KiB block, dispatch " + std::to_string(turn));
    std::cout << "an image table alone in its 64 KiB block: " << (lone.Armed() ? "armed" : "not armed") << " after " << Turns << " dispatches\n";
    SetRecord(1, other.data);
    Sample(0x20, slot, [&](std::uint32_t lane) { return other.data[lane]; }, "an image table alone in its 64 KiB block, rewritten by the title");
    TablePointer = shared;
    lone.Unmap();
}

void LoneImportTests(Slot& slot, bool arms) {
    const bool ownSettles = std::getenv("APS5_NO_DEFERRED_SETTLES") == nullptr;
    const std::uint32_t remaps = arms ? 400u : 8u;
    constexpr std::uint32_t Serves = 200;
    LoneTexels lone;
    SetRecord(3, lone.data);
    (*KeysPointer)[0] = 3;
    std::uint64_t unarmed = 0;
    std::uint32_t most = 0;
    std::uint64_t recorded = 0;
    const auto recordedBefore = AgcDriver::Graphics::HostImportSettles().recorded;
    for (std::uint32_t turn = 0; turn < remaps; ++turn) {
        if (turn != 0u) {
            lone.Unmap();
            lone.Map();
        }
        const auto base = 0x10000u * (turn + 1u);
        const auto before = AgcDriver::Graphics::HostImportSettles();
        const auto name = "an image alone in its 64 KiB import, mapping " + std::to_string(turn);
        lone.Fill(base);
        Sample(0x20, slot, [&](std::uint32_t lane) { return base + lane; }, name + ": the first sample");
        const bool held = lone.Held();
        const bool armed = lone.Armed();
        Require(!held || (!armed && lone.Writable()), name + ": its block was armed or write-protected before its import's first GPU use finished");
        Require(!armed || ownSettles, name + ": its block was armed before its import's recorded first GPU use finished");
        lone.Fill(base + 0x4000u);
        Sample(0x20, slot, [&](std::uint32_t lane) { return base + 0x4000u + lane; }, name + ": a title write before it was armed");
        if (!arms) continue;
        std::uint32_t serve = 2;
        for (; serve < Serves && !lone.Armed(); ++serve) Sample(0x20, slot, [&](std::uint32_t lane) { return base + 0x4000u + lane; }, name + ": a sample before it is armed");
        const auto after = AgcDriver::Graphics::HostImportSettles();
        Require((after.submitted != before.submitted) == ownSettles && (after.recorded != before.recorded) != ownSettles, name + ": its first GPU use was not made where this run expects it");
        Require(lone.Armed() && !lone.Writable(), name + ": its block was not armed after its import's first GPU use");
        unarmed += serve;
        most = std::max(most, serve);
        recorded += after.recorded - before.recorded;
        lone.Fill(base + 0x8000u);
        Sample(0x20, slot, [&](std::uint32_t lane) { return base + 0x8000u + lane; }, name + ": a title write after it was armed");
    }
    lone.Unmap();
    const bool gated = std::getenv("APS5_ARM_BLOCKS") != nullptr;
    Require(gated || AgcDriver::Graphics::HostImportSettles().recorded == recordedBefore, "a first GPU use was recorded although private blocks are not armed");
    std::cout << "an image alone in its 64 KiB import: " << remaps << " mappings sampled, " << unarmed << " dispatches before the arming, at most " << most << " for one mapping, " << recorded << " first uses recorded in a batch\n";
}

void LoneBufferTests(const Texels& texels) {
    constexpr std::uint32_t Remaps = 8;
    constexpr std::uint32_t Dispatches = 200;
    LoneTexels lone;
    SetRecord(1, texels.data);
    (*KeysPointer)[0] = 1;
    const auto before = AgcDriver::Graphics::HostImportSettles().recorded;
    std::uint32_t most = 0;
    for (std::uint32_t turn = 0; turn < Remaps; ++turn) {
        if (turn != 0u) {
            lone.Unmap();
            lone.Map();
        }
        auto& slot = *new (lone.data) Slot{};
        const auto name = "an output buffer alone in its 64 KiB import, mapping " + std::to_string(turn);
        const auto recorded = AgcDriver::Graphics::HostImportSettles().recorded;
        std::uint32_t dispatches = 0;
        for (; dispatches < Dispatches && (dispatches == 0u || lone.Held()); ++dispatches) {
            Sample(0x20, slot, [&](std::uint32_t lane) { return texels.data[lane]; }, name);
            Require(!lone.Held() || lone.Writable(), name + ": its block was write-protected before its import's first GPU use finished");
        }
        Require(!lone.Held(), name + ": its import stayed held from arming");
        Require(AgcDriver::Graphics::HostImportSettles().recorded != recorded, name + ": no first GPU use was recorded");
        most = std::max(most, dispatches);
        AgcDriverWaitIdle_nid_postfix();
    }
    lone.Unmap();
    std::cout << "an output buffer alone in its 64 KiB import: " << AgcDriver::Graphics::HostImportSettles().recorded - before << " first uses recorded for " << Remaps << " mappings, at most " << most << " dispatches until the hold ended\n";
}

struct Fixture {
    Fixture() {
        data = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Bytes, BlockBytes));
        Require(data != nullptr, "cannot reserve guest memory for the fixture");
        GuestArena::GuestArenaCommit_nid_postfix(data, Bytes, GuestReadWrite, Bytes);
        TablePointer = new (data) TableWords{};
        auto* keys = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, BlockBytes));
        Require(keys != nullptr, "cannot reserve guest memory for the keys");
        GuestArena::GuestArenaCommit_nid_postfix(keys, BlockBytes, GuestReadWrite, BlockBytes);
        KeysPointer = new (keys) KeyWords{};
        SlotPointers[0] = new (data + 2u * BlockBytes) Slot{};
        SlotPointers[1] = new (data + 3u * BlockBytes) Slot{};
        GuestAllocations::Mutation mutation;
        mutation.Add(data, Bytes, true, true, true);
        mutation.Add(keys, BlockBytes, true, false, true);
    }

    static constexpr std::size_t Bytes = 4u * BlockBytes;
    std::uint8_t* data = nullptr;
};

void MirroredKeyTests(Slot& slot) {
    using AgcDriver::Graphics::GuestMirror;
    const auto keys = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(KeysPointer));
    const auto existing = [] {
        auto* recorder = AgcDriver::Graphics::Recorder::Active();
        return recorder != nullptr ? GuestMirror::Existing(recorder->Device()) : nullptr;
    };
    const auto resident = [&] {
        const auto mirror = existing();
        return mirror != nullptr && mirror->Contains(keys, keys + sizeof(KeyWords)) && mirror->StateForTests(keys) == AgcDriver::Graphics::GuestMirrorTable::State::Resident;
    };
    bool served = false;
    bool changed = false;
    for (int attempt = 0; attempt < 8 && !served; ++attempt) {
        GuestMirror::SetBeforeRecordForTests([&] { served = resident(); });
        Run(0x20, slot, SampleTableByAddressCode.data(), "a sample that reads its key by address");
        RequireSampled(slot, [](std::uint32_t lane) { return lane; }, "a sample that reads its key by address");
        AgcDriverWaitIdle_nid_postfix();
    }
    GuestMirror::SetBeforeRecordForTests(nullptr);
#ifdef _WIN32
    Require(served, "the key a heap dispatch reads by address never became resident in the guest mirror");
#else
    if (!served) {
        std::cout << "skipped the mirrored key: it never became resident\n";
        return;
    }
#endif
    GuestMirror::SetBeforeRecordForTests([&] {
        GuestMirror::SetBeforeRecordForTests([&] {
            (*KeysPointer)[0] = 2;
            existing()->NoteGpuWrite(keys, keys + sizeof(std::uint32_t));
            changed = true;
        });
    });
    Run(0x20, slot, SampleTableByAddressCode.data(), "a dispatch whose key was written while its image tables were served");
    Require(changed, "nothing ran between serving a dispatch's image tables and its commands");
    RequireSampled(slot, [](std::uint32_t lane) { return 0x5000u + lane; }, "a dispatch whose key was written while its image tables were served");
    std::cout << "a write to a mirrored block while the image tables are served is what the dispatch reads\n";
}

void RunTests() {
    Fixture fixture;
    Texels first;
    Texels second;
    SetRecord(1, first.data);
    SetRecord(2, second.data);
    auto& slot = *SlotPointers[0];

    (*KeysPointer)[0] = 1;
    first.Fill(0x1000u);
    Sample(0x20, slot, [](std::uint32_t lane) { return 0x1000u + lane; }, "a GPU-written image: the first sample");
    Store(0x20, slot, "a GPU-written image: the store");
    Sample(0x20, slot, [](std::uint32_t lane) { return lane; }, "a GPU-written image sampled by a later dispatch with no CPU read between");
    const bool storedBack = first.data[1] == 1u;
    std::cout << "a GPU-written image: title memory " << (storedBack ? "holds" : "does not hold") << " the stored texels before any title read\n";

    const auto reprovedBefore = AgcDriver::Graphics::TextureService::ReprovedTotal();
    AgcDriver::Graphics::StorageTexture::FlushAllPending("heap late binding test read-back");
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) Require(first.data[lane] == lane, "the title read back texel " + std::to_string(lane) + " as " + std::to_string(first.data[lane]) + " after the store");
    Sample(0x20, slot, [](std::uint32_t lane) { return lane; }, "a GPU-written image sampled after the title read its memory back");
    std::cout << "a GPU-written image: " << AgcDriver::Graphics::TextureService::ReprovedTotal() - reprovedBefore << " entries re-proved across the title read-back and the next sample\n";

#ifdef _WIN32
    const bool arms = std::getenv("APS5_ARM_BLOCKS") != nullptr && AgcDriver::Graphics::BindlessImagesRequested();
    Require(GuestArena::GuestArenaWriteNoticesArmed_nid_no_patch(reinterpret_cast<std::uintptr_t>(first.data), BlockBytes) == arms, arms ? "a sampled image's private block was not armed with private block arming on" : "a sampled image's private block was armed without private block arming");
#else
    std::cout << "a sampled image's private block " << (GuestArena::GuestArenaWriteNoticesArmed_nid_no_patch(reinterpret_cast<std::uintptr_t>(first.data), BlockBytes) ? "is" : "is not") << " armed for write notices\n";
#endif
    first.Fill(0x2000u);
    Sample(0x20, slot, [](std::uint32_t lane) { return 0x2000u + lane; }, "a title CPU write to a sampled image between two dispatches");

    (*KeysPointer)[0] = 2;
    second.Fill(0x4000u);
    Sample(0x20, slot, [](std::uint32_t lane) { return 0x4000u + lane; }, "an evicted region: the first sample");
    second.Unregister();
    GuestArena::GuestArenaReset_nid_postfix(second.data, BlockBytes);
    GuestArena::GuestArenaCommit_nid_postfix(second.data, BlockBytes, GuestReadWrite, BlockBytes);
    second.Register();
    second.Fill(0x5000u);
    Sample(0x20, slot, [](std::uint32_t lane) { return 0x5000u + lane; }, "a title write to a region whose device copy was dropped with its mapping");

    (*KeysPointer)[0] = 1;
    first.Fill(0x3000u);
    Sample(0x20, slot, [](std::uint32_t lane) { return 0x3000u + lane; }, "two queues: the sample that makes the entry");
    auto& reader = *SlotPointers[1];
    Prepare(reader);
    reader.gate = 0;
    std::vector<std::uint32_t> waiting;
    WaitFor(waiting, &reader.gate, 1u);
    Dispatch(waiting, SampleTableCode.data(), reader);
    WriteData(waiting, &reader.done, 1);
    Submit(0x28, waiting);
    Prepare(slot);
    std::vector<std::uint32_t> writing;
    Dispatch(writing, StoreLaneTableCode.data(), slot);
    WriteData(writing, &reader.gate, 1);
    WriteData(writing, &slot.done, 1);
    Submit(0x20, writing);
    WaitDone(slot, "two queues: the store");
    WaitDone(reader, "two queues: the sample behind the label");
    RequireSampled(reader, [](std::uint32_t lane) { return lane; }, "a sample on one queue ordered by a label after a store on another queue");

    if (std::getenv("APS5_ARM_BLOCKS") != nullptr && AgcDriver::Graphics::BindlessImagesRequested() && AgcDriver::Graphics::GuestMirror::Enabled()) MirroredKeyTests(slot);

#ifdef _WIN32
    LoneTableTests(slot, first, second);
    LoneImportTests(slot, arms);
    if (!arms && std::getenv("APS5_ARM_BLOCKS") != nullptr && std::getenv("APS5_NO_DEFERRED_SETTLES") != nullptr) LoneBufferTests(first);
#else
    LoneTableTests(slot, first, second);
    LoneImportTests(slot, false);
#endif

    const auto noticePages = GuestArena::GuestArenaWriteNoticePages_nid_no_patch();
    if (!AgcDriver::Graphics::BindlessImagesRequested()) {
        Require(!AgcDriver::PushChannel::Live(), "with the heap off, a dispatch that reads an image table subscribed to the push channel");
        Require(noticePages == 0u, "with the heap off, dispatches that read an image table armed " + std::to_string(noticePages) + " pages for write notices");
    }
#ifdef _WIN32
    if (arms) Require(noticePages != 0u, "with the heap and private block arming on, no page was armed for write notices");
#endif
    std::cout << noticePages << " pages armed for write notices\n";

    first.Unregister();
    second.Unregister();
}

template <std::uint32_t Side, std::uint32_t Rows, std::uint32_t TileMode>
void PartlyStoredTests(const std::string& shape, bool composes) {
    using AgcDriver::Graphics::Recorder;
    using AgcDriver::Graphics::StorageTexture;
    constexpr std::size_t Bytes = std::size_t{Side} * Rows * 4u;
    constexpr std::uint32_t SecondRow = Rows / 2u;
    static_assert(Bytes == 2u * BlockBytes);
    const auto reserve = [](std::size_t bytes) {
        auto* data = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, BlockBytes));
        Require(data != nullptr, "cannot reserve guest memory for the two-block image");
        GuestArena::GuestArenaCommit_nid_postfix(data, bytes, GuestReadWrite, bytes);
        GuestAllocations::Mutation mutation;
        mutation.Add(data, bytes, true, true, true);
        return data;
    };
    auto* texels = reinterpret_cast<std::uint32_t*>(reserve(Bytes));
    auto* extra = reserve(BlockBytes);
    static_assert(4u * sizeof(Slot) <= BlockBytes);
    const std::array<Slot*, 4> slots{new (extra) Slot{}, new (extra + sizeof(Slot)) Slot{}, new (extra + 2u * sizeof(Slot)) Slot{}, new (extra + 3u * sizeof(Slot)) Slot{}};
    auto& firstRead = *slots[0];
    auto& secondRead = *slots[1];
    auto& writer = *slots[2];
    auto& buffered = *slots[3];
    constexpr std::size_t BlockWords = BlockBytes / 4u;
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    auto* second = texels + BlockWords;
    SetRecord(1, texels, Side, Rows, TileMode);
    (*KeysPointer)[0] = 1;
    const auto fill = [](std::uint32_t* block, std::uint32_t value) { std::fill_n(block, BlockWords, value); };
    const auto untouched = [](const std::uint32_t* block, std::uint32_t value) { return std::all_of(block, block + BlockWords, [&](std::uint32_t word) { return word == value; }); };
    const auto written = [](std::uint32_t value) { return [value](std::uint32_t lane) { return lane + value; }; };
    const auto titled = [](std::uint32_t value) { return [value](std::uint32_t) { return value; }; };
    const auto partlyStored = [&](std::uint32_t secondFill) { return StorageTexture::FindPending(address, Bytes) != nullptr && untouched(second, secondFill); };
    std::vector<std::uint32_t> words;
    const auto begin = [&] {
        for (auto* slot : slots) Prepare(*slot);
        words.clear();
    };
    const auto finish = [&] {
        Submit(0x20, words);
        AgcDriverWaitIdle_nid_postfix();
    };
    const auto readBoth = [&] {
        Dispatch(words, SampleRowCode<Side, Rows, 0u>.data(), firstRead);
        Dispatch(words, SampleRowCode<Side, Rows, SecondRow>.data(), secondRead);
    };
    const auto buffer = [&](const void* from, const void* to) {
        const auto source = Buffer(from, 64u);
        const auto target = Buffer(to, 64u);
        std::copy(source.begin(), source.end(), buffered.srt.begin());
        std::copy(target.begin(), target.end(), buffered.srt.begin() + 8);
        Dispatch(words, CopyWordCode.data(), buffered);
    };
    const auto check = [&](const std::function<std::uint32_t(std::uint32_t)>& one, const std::function<std::uint32_t(std::uint32_t)>& two, const std::string& what) {
        RequireSampled(firstRead, one, shape + ", " + what + ", the first block");
        RequireSampled(secondRead, two, shape + ", " + what + ", the second block");
    };
    const auto composedImages = [] { return StorageTexture::GpuComposedImages(); };
    const auto storeFirstBlock = [&](std::uint32_t secondFill, const std::string& what) {
        Require(StorageTexture::FindPending(address, Bytes) != nullptr, shape + ", " + what + ": the GPU writes left nothing pending");
        Require(untouched(second, secondFill), shape + ", " + what + ": the GPU writes were already stored");
        Require(StorageTexture::FlushPendingForGpuAccess(address, 64u, "partly stored image test"), shape + ", " + what + ": the buffer access stored nothing");
        AgcDriverWaitIdle_nid_postfix();
        Require(StorageTexture::FindPending(address, Bytes) != nullptr, shape + ", " + what + ": the buffer access left nothing pending");
        Require(untouched(second, secondFill), shape + ", " + what + ": the buffer access stored the block it did not name");
    };

    fill(texels, 0x1000u);
    fill(second, 0x2000u);
    begin();
    readBoth();
    finish();
    check(titled(0x1000u), titled(0x2000u), "before any GPU write");

    begin();
    Dispatch(words, StoreRowCode<0u, 1u>.data(), writer);
    Dispatch(words, StoreRowCode<SecondRow, 2u>.data(), writer);
    finish();
    storeFirstBlock(0x2000u, "a finished store");
    Require(!untouched(texels, 0x1000u), shape + ", a finished store: the named block was not stored");
    begin();
    readBoth();
    finish();
    check(written(1u), written(2u), "a finished store");

    if (!partlyStored(0x2000u)) {
        fill(second, 0x2000u);
        begin();
        Dispatch(words, StoreRowCode<0u, 1u>.data(), writer);
        Dispatch(words, StoreRowCode<SecondRow, 2u>.data(), writer);
        finish();
        storeFirstBlock(0x2000u, "a title write to the stored block, before it");
    }
    Require(partlyStored(0x2000u), shape + ", a title write to the stored block: the other block is not pending");
    fill(texels, 0x3000u);
    begin();
    readBoth();
    finish();
    check(titled(0x3000u), written(2u), "a title write to the stored block");

    fill(texels, 0x4000u);
    fill(second, 0x5000u);
    begin();
    Dispatch(words, StoreRowCode<0u, 3u>.data(), writer);
    Dispatch(words, StoreRowCode<SecondRow, 4u>.data(), writer);
    finish();
    storeFirstBlock(0x5000u, "a GPU write after the store");
    begin();
    Dispatch(words, StoreRowCode<0u, 5u>.data(), writer);
    readBoth();
    finish();
    check(written(5u), written(4u), "a GPU write after the store");

    for (const bool writes : {false, true}) {
        const std::string what = writes ? "a buffer write to one block in the batch that samples it" : "a buffer read of one block in the batch that samples it";
        fill(texels, 0x6000u);
        fill(second, 0x7000u);
        begin();
        readBoth();
        finish();
        check(titled(0x6000u), titled(0x7000u), what + ", before");
        const auto composed = composedImages();
        const auto copied = StorageTexture::ComposedImportCopies();
        const auto waited = Recorder::WorkSyncCount() + AgcDriver::VulkanDevice::PresyncCounts().presyncs;
        begin();
        writer.gate = 0x77777u;
        Dispatch(words, StoreRowCode<0u, 6u>.data(), writer);
        Dispatch(words, StoreRowCode<SecondRow, 7u>.data(), writer);
        if (writes) buffer(const_cast<const std::uint32_t*>(&writer.gate), texels);
        else buffer(texels, buffered.output.data());
        readBoth();
        finish();
        const auto waits = Recorder::WorkSyncCount() + AgcDriver::VulkanDevice::PresyncCounts().presyncs - waited;
        const auto images = composedImages() - composed;
        const auto copies = StorageTexture::ComposedImportCopies() - copied;
        std::cout << shape << ", " << what << ": " << waits << " CPU waits, " << images << " images composed, " << copies << " copies from imports, the second block " << (partlyStored(0x7000u) ? "left pending\n" : "stored\n");
        if (!writes) Require(buffered.output[0] == 6u, shape + ", " + what + ": the buffer read " + std::to_string(buffered.output[0]));
        check([&](std::uint32_t lane) { return writes && lane == 0u ? 0x77777u : lane + 6u; }, written(7u), what);
        if (composes && writes) Require(images != 0u && copies != 0u && waits == 0u, shape + ", " + what + ": the samples were not served from bytes composed with a copy from the import and without a CPU wait");
    }

    StorageTexture::FlushAllPending("partly stored image test read-back");
    AgcDriverWaitIdle_nid_postfix();
    Require(texels[0] == 0x77777u && !untouched(second, 0x7000u), shape + ": the last store lost a block");
    GuestAllocations::Mutation mutation;
    mutation.Remove(texels);
    mutation.Remove(extra);
}

template <std::uint32_t Side, std::uint32_t Rows, std::uint32_t TileMode>
std::size_t HalfCoveredTests(const std::string& shape, bool composes) {
    using AgcDriver::Graphics::StorageTexture;
    const bool cpuCopies = std::getenv("APS5_CPU_COPIES") != nullptr;
    const bool withoutWait = std::getenv("APS5_NO_PRESYNC") != nullptr;
    const auto* bindless = std::getenv("APS5_BINDLESS_IMAGES");
    const bool waitsAhead = bindless != nullptr && std::string(bindless) == "0" && !withoutWait;
    constexpr std::size_t Bytes = std::size_t{Side} * Rows * 4u;
    constexpr std::size_t BlockWords = BlockBytes / 4u;
    constexpr std::uint32_t SecondRow = Rows / 2u;
    static_assert(Bytes == 2u * BlockBytes);
    const auto reserve = [](std::size_t bytes) {
        auto* data = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, BlockBytes));
        Require(data != nullptr, "cannot reserve guest memory for the half covered surface");
        GuestArena::GuestArenaCommit_nid_postfix(data, bytes, GuestReadWrite, bytes);
        GuestAllocations::Mutation mutation;
        mutation.Add(data, bytes, true, true, true);
        return data;
    };
    auto* texels = reinterpret_cast<std::uint32_t*>(reserve(Bytes));
    auto* extra = reserve(2u * BlockBytes);
    static_assert(5u * sizeof(Slot) <= 2u * BlockBytes);
    const std::array<Slot*, 5> slots{new (extra) Slot{}, new (extra + sizeof(Slot)) Slot{}, new (extra + 2u * sizeof(Slot)) Slot{}, new (extra + 3u * sizeof(Slot)) Slot{}, new (extra + 4u * sizeof(Slot)) Slot{}};
    auto& firstRead = *slots[0];
    auto& secondRead = *slots[1];
    auto& writer = *slots[2];
    auto& buffered = *slots[3];
    auto* second = texels + BlockWords;
    auto* copied = reinterpret_cast<std::uint32_t*>(reserve(BlockBytes));
    SetRecord(1, texels, Side, Rows, TileMode);
    SetRecord(2, texels, Side, SecondRow, TileMode);
    SetRecord(3, second, Side, SecondRow, TileMode);
    (*KeysPointer)[0] = 1;
    (*KeysPointer)[16] = 2;
    (*KeysPointer)[32] = 3;
    std::size_t failed = 0;
    enum class Cover { None, Word, Offset, Fill, Copy, Label, Image };
    const auto run = [&](std::uint32_t fill, bool sameBatch, Cover cover, auto&& store, std::uint32_t value, const std::string& what, bool refused = false) {
        std::fill_n(texels, BlockWords, fill);
        std::fill_n(second, BlockWords, fill + 1u);
        const auto prepare = [&] {
            for (auto* slot : slots) Prepare(*slot);
            const auto half = Buffer(KeysPointer->data() + 16, 64u);
            std::copy(half.begin(), half.end(), writer.srt.begin() + 4);
            const auto source = Buffer(const_cast<const std::uint32_t*>(&writer.gate), 64u);
            const auto target = Buffer(second + (cover == Cover::Offset ? 1u : 0u), 64u);
            std::copy(source.begin(), source.end(), buffered.srt.begin());
            std::copy(target.begin(), target.end(), buffered.srt.begin() + 8);
            if (cover != Cover::Image) return;
            const auto image = Buffer(KeysPointer->data() + 32, 64u);
            std::copy(image.begin(), image.end(), buffered.srt.begin() + 4);
            const auto table = Buffer(TablePointer->data(), static_cast<std::uint32_t>(sizeof(TableWords)));
            std::copy(table.begin(), table.end(), buffered.srt.begin());
        };
        std::fill_n(copied, BlockWords, fill + 2u);
        prepare();
        writer.gate = 0x77000u + value;
        const auto composed = StorageTexture::GpuComposedImages();
        const auto importCopies = StorageTexture::ComposedImportCopies();
        const auto composingWaits = StorageTexture::ComposingCpuWaits();
        const auto writeWaits = AgcDriver::Graphics::PendingCpuWriteWaits();
        const auto waited = AgcDriver::Graphics::Recorder::WorkSyncCount();
        const auto ahead = AgcDriver::VulkanDevice::PresyncCounts().presyncs;
        std::vector<std::uint32_t> words;
        Dispatch(words, store.data(), writer);
        if (!sameBatch) {
            Submit(0x20, words);
            AgcDriverWaitIdle_nid_postfix();
            Require(StorageTexture::FindPending(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels)), BlockBytes) != nullptr, shape + ", " + what + ": the image store left nothing pending");
            words.clear();
        }
        const std::uint32_t written = 0x77000u + value;
        if (cover == Cover::Word || cover == Cover::Offset) Dispatch(words, CopyWordCode.data(), buffered);
        else if (cover == Cover::Fill) FillMemory(words, second, written, BlockBytes);
        else if (cover == Cover::Copy) CopyMemory(words, second, copied, BlockBytes);
        else if (cover == Cover::Label) ReleaseLabel(words, second, written);
        else if (cover == Cover::Image) {
            Dispatch(words, StoreRowCode<0u, 30u>.data(), buffered);
            auto& reader = *slots[4];
            const auto source = Buffer(second, 64u);
            std::copy(source.begin(), source.end(), reader.srt.begin());
            Dispatch(words, CopyWordCode.data(), reader);
        }
        Dispatch(words, SampleRowCode<Side, Rows, 0u>.data(), firstRead);
        Dispatch(words, SampleRowCode<Side, Rows, SecondRow>.data(), secondRead);
        Submit(0x20, words);
        AgcDriverWaitIdle_nid_postfix();
        const auto images = StorageTexture::GpuComposedImages() - composed;
        const auto copies = StorageTexture::ComposedImportCopies() - importCopies;
        const auto waits = AgcDriver::Graphics::Recorder::WorkSyncCount() - waited;
        const auto ownWaits = StorageTexture::ComposingCpuWaits() - composingWaits;
        const auto lookupWaits = AgcDriver::Graphics::PendingCpuWriteWaits() - writeWaits - ownWaits;
        const auto aheadWaits = AgcDriver::VulkanDevice::PresyncCounts().presyncs - ahead;
        const bool onCpu = cpuCopies && cover == Cover::Offset;
        const auto expected = [&](std::uint32_t lane) {
            switch (cover) {
                case Cover::Word: case Cover::Label: return lane == 0u ? written : fill + 1u;
                case Cover::Offset: return lane == 1u ? written : fill + 1u;
                case Cover::Fill: return written;
                case Cover::Copy: return fill + 2u;
                case Cover::Image: return lane + 30u;
                default: return fill + 1u;
            }
        };
        std::cout << shape << ", " << what << ": " << waits << " CPU waits (" << aheadWaits << " more before the dispatch was prepared, " << lookupWaits << " before a lookup, " << ownWaits << " in composing), " << images << " images composed, " << copies << " copies from imports\n";
        try {
            RequireSampled(firstRead, [&](std::uint32_t lane) { return lane + value; }, shape + ", " + what + ", the block of the image");
            RequireSampled(secondRead, expected, shape + ", " + what + ", the block of guest memory");
            if (composes && !refused) {
                Require(images != 0u, shape + ", " + what + ": the samples were not served from composed bytes");
                Require(ownWaits == 0u, shape + ", " + what + ": composing waited for a write the lookup had not waited for");
                Require((aheadWaits != 0u) == (waitsAhead && cover != Cover::None), shape + ", " + what + ": " + std::to_string(aheadWaits) + " CPU waits before the dispatch was prepared");
                Require(onCpu && !waitsAhead ? lookupWaits != 0u : waits == 0u, shape + ", " + what + ": " + std::to_string(waits) + " CPU waits");
                Require((copies != 0u) == (cover != Cover::None && !onCpu && !waitsAhead), shape + ", " + what + ": " + std::to_string(copies) + " copies from imports");
            }
            if (refused && !waitsAhead) Require(images == 0u, shape + ", " + what + ": bytes were composed although their guest range could not be read on the GPU");
        } catch (const std::exception& error) {
            ++failed;
            std::cerr << error.what() << '\n';
        }
        StorageTexture::FlushAllPending("half covered surface test");
        AgcDriverWaitIdle_nid_postfix();
    };
    run(0x1000u, false, Cover::None, StoreRowCode<0u, 8u>, 8u, "a finished image store");
    run(0x2000u, true, Cover::None, StoreRowCode<0u, 9u>, 9u, "an image store in the batch that samples it");
    run(0x3000u, false, Cover::Word, StoreRowCode<0u, 10u>, 10u, "a buffer write in the batch that samples it, after a finished image store");
    run(0x4000u, true, Cover::Word, StoreRowCode<0u, 11u>, 11u, "an image store and a buffer write in the batch that samples both");
    run(0x5000u, true, Cover::Offset, StoreRowCode<0u, 12u>, 12u, cpuCopies ? "a buffer write the CPU stores after its batch" : "a buffer write at an offset the device cannot bind");
    if (!withoutWait) run(0x6000u, true, Cover::Fill, StoreRowCode<0u, 13u>, 13u, "a fill");
    if (!withoutWait) run(0x7000u, true, Cover::Copy, StoreRowCode<0u, 14u>, 14u, "a copy");
    run(0x8000u, true, Cover::Label, StoreRowCode<0u, 15u>, 15u, "a label");
    run(0x9000u, true, Cover::Image, StoreRowCode<0u, 16u>, 16u, "another image's store-back");
    if (composes) {
        using Refusal = StorageTexture::ComposeRefusal;
        const std::array<std::pair<Refusal, const char*>, 3> refusals{{{Refusal::Shadowed, "results left in the shadow"}, {Refusal::Unwatched, "guest memory without a write watch"}, {Refusal::NoImport, "guest memory without an import"}}};
        std::uint32_t fill = 0xa000u;
        for (const auto& [refusal, name] : refusals) {
            StorageTexture::RefuseComposingForTest(refusal);
            run(fill += 0x1000u, true, Cover::Word, StoreRowCode<0u, 17u>, 17u, std::string(name) + ", so the bytes are not composed", true);
            StorageTexture::RefuseComposingForTest(Refusal::None);
        }
    }
    GuestAllocations::Mutation mutation;
    mutation.Remove(texels);
    mutation.Remove(extra);
    mutation.Remove(copied);
    return failed;
}

void ShadowedHalfTests(bool composes) {
    using AgcDriver::Graphics::StorageTexture;
    constexpr std::uint32_t Side = 128u;
    constexpr std::uint32_t Rows = 512u;
    constexpr std::uint32_t TileMode = 0x1bu;
    constexpr std::size_t Bytes = std::size_t{Side} * Rows * 4u;
    constexpr std::size_t HalfBytes = Bytes / 2u;
    const std::string what = "tiled, one half in the shadow of its import: ";
    const auto reserve = [](std::size_t bytes) {
        auto* data = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, BlockBytes));
        Require(data != nullptr, "cannot reserve guest memory for the shadowed surface");
        GuestArena::GuestArenaCommit_nid_postfix(data, bytes, GuestReadWrite, bytes);
        GuestAllocations::Mutation mutation;
        mutation.Add(data, bytes, true, true, true);
        return data;
    };
    auto* texels = reserve(Bytes);
    auto* extra = reserve(BlockBytes);
    const std::array<Slot*, 4> slots{new (extra) Slot{}, new (extra + sizeof(Slot)) Slot{}, new (extra + 2u * sizeof(Slot)) Slot{}, new (extra + 3u * sizeof(Slot)) Slot{}};
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels), Bytes / 4u, 0x5000u);
    SetRecord(1, texels, Side, Rows, TileMode);
    SetRecord(2, texels, Side, Rows / 2u, TileMode);
    SetRecord(3, texels + HalfBytes, Side, Rows / 2u, TileMode);
    (*KeysPointer)[0] = 1;
    (*KeysPointer)[16] = 2;
    (*KeysPointer)[32] = 3;
    for (auto* slot : slots) Prepare(*slot);
    for (std::size_t half = 0; half < 2u; ++half) {
        const auto keys = Buffer(KeysPointer->data() + 16u * (half + 1u), 64u);
        std::copy(keys.begin(), keys.end(), slots[half]->srt.begin() + 4);
    }
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    const auto run = [](auto&&... dispatches) {
        std::vector<std::uint32_t> words;
        (dispatches(words), ...);
        Submit(0x20, words);
        AgcDriverWaitIdle_nid_postfix();
    };
    run([&](auto& words) { Dispatch(words, StoreRowCode<0u, 12u>.data(), *slots[0]); });
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(StorageTexture::FlushPending(address, HalfBytes, nullptr, "shadowed half test", AgcDriver::Graphics::PublishScope::None), what + "the first image's store left nothing pending");
    }
    AgcDriverWaitIdle_nid_postfix();
    run([&](auto& words) { Dispatch(words, StoreRowCode<0u, 13u>.data(), *slots[1]); });
    Require(AgcDriver::Graphics::AnyShadowedOverlaps(address, HalfBytes), what + "the first image's result does not wait in the shadow");
    Require(StorageTexture::FindPending(address + HalfBytes, HalfBytes) != nullptr, what + "the second image's store left nothing pending");
    const auto composed = StorageTexture::GpuComposedImages();
    const auto waited = AgcDriver::Graphics::Recorder::WorkSyncCount();
    run([&](auto& words) { Dispatch(words, SampleRowCode<Side, Rows, 0u>.data(), *slots[2]); }, [&](auto& words) { Dispatch(words, SampleRowCode<Side, Rows, Rows / 2u>.data(), *slots[3]); });
    const auto images = StorageTexture::GpuComposedImages() - composed;
    const auto waits = AgcDriver::Graphics::Recorder::WorkSyncCount() - waited;
    std::cout << what << waits << " CPU waits, " << images << " images composed\n";
    RequireSampled(*slots[2], [](std::uint32_t lane) { return lane + 12u; }, what + "the half in the shadow");
    RequireSampled(*slots[3], [](std::uint32_t lane) { return lane + 13u; }, what + "the pending half");
    if (composes) Require(images != 0u && waits == 0u, what + "the samples were not served from composed bytes without a CPU wait");
    StorageTexture::FlushAllPending("shadowed half test");
    AgcDriverWaitIdle_nid_postfix();
    GuestAllocations::Mutation mutation;
    mutation.Remove(texels);
    mutation.Remove(extra);
}

void PartlyStoredTests(bool partly, bool half) {
    Fixture fixture;
    std::size_t failed = 0;
    const auto run = [&](auto&& test) {
        try {
            test();
        } catch (const std::exception& error) {
            ++failed;
            std::cerr << error.what() << '\n';
        }
    };
    const bool composes = std::getenv("APS5_NO_SAMPLED_FROM_STORAGE") != nullptr;
    if (partly) {
        run([&] { PartlyStoredTests<256u, 128u, 0u>("linear", composes); });
        run([&] { PartlyStoredTests<128u, 256u, 0x1bu>("tiled", false); });
    }
    if (half) {
        failed += HalfCoveredTests<256u, 128u, 0u>("linear, half covered", composes);
        failed += HalfCoveredTests<128u, 256u, 0x1bu>("tiled, half covered", composes);
        run([&] { ShadowedHalfTests(composes); });
    }
    Require(failed == 0, std::to_string(failed) + " cases of a partly stored image failed");
}

}

int main(int argc, char** argv) {
    try {
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            device.reset();
        }
        if (argc == 2 && std::string(argv[1]) == "--partly-stored") PartlyStoredTests(true, false);
        else if (argc == 2 && std::string(argv[1]) == "--half-covered") PartlyStoredTests(false, true);
        else RunTests();
        std::cout << "heap late binding tests passed\n";
        AgcDriverWaitIdle_nid_postfix();
        AgcDriverShutdown_nid_postfix();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try {
            AgcDriverShutdown_nid_postfix();
        } catch (const std::exception& shutdownError) {
            std::cerr << shutdownError.what() << '\n';
        }
        return 1;
    }
}
