#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PushChannel.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BindlessTable.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestMirror.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureService.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <new>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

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

std::array<std::uint32_t, 4> Image(const void* texels) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    return {static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((Width - 1u) & 3u) << 30u), ((Width - 1u) >> 2u) | ((Height - 1u) << 14u) | (1u << 31u), 0xfacu | (Type2D << 28u)};
}

void SetRecord(std::uint32_t record, const void* texels) {
    auto* words = TablePointer->data() + record * (Stride / 4u);
    std::fill(words, words + Stride / 4u, 0u);
    std::copy(PointClamp.begin(), PointClamp.end(), words);
    const auto image = Image(texels);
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

}

int main() {
    try {
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        device.reset();
        RunTests();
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
