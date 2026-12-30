#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ReadbackRings.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "VulkanTestDevice.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <semaphore>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::RuntimeSwitch;
using AgcDriver::Graphics::StorageTexture;
namespace ReadbackRings = AgcDriver::Graphics::ReadbackRings;
namespace RuntimeSwitches = AgcDriver::Graphics::RuntimeSwitches;

constexpr std::uint32_t Side = 128;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t TileR64KBX = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::size_t Block = 0x10000;
constexpr std::size_t TexelCount = Block / sizeof(std::uint32_t);
constexpr std::uint32_t Untouched = 0xdeadbeefu;
constexpr std::uint32_t Even = 0x12345678u;
constexpr std::uint32_t Odd = 0x0abc0defu;
constexpr std::uint32_t Written = 0x0badf00du;
constexpr std::uint32_t ComputeQueue = 0x30;
constexpr int Skipped = 77;
constexpr int PromoteAfter = 3;

alignas(256) constexpr std::array<std::uint32_t, 7> EvenCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, Even, 0xf0200108, 0x00020102, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 7> OddCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, Odd, 0xf0200108, 0x00020102, 0xbf810000,
};

alignas(256) std::uint32_t Labels[64]{};

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

std::uint32_t Literal(int frame) {
    return frame % 2 == 0 ? Even : Odd;
}

std::array<std::uint32_t, 8> TextureDescriptor(const std::uint32_t* texels) {
    const auto address = AddressOf(texels);
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((Side - 1u) & 3u) << 30u),
        ((Side - 1u) >> 2u) | ((Side - 1u) << 14u),
        0xfacu | (TileR64KBX << 20u) | (Type2D << 28u),
        0u,
        0u,
        0u,
        0u,
    };
}

void Store(std::vector<std::uint32_t>& words, const std::uint32_t* texels, int frame) {
    const auto registers = [&](const std::uint32_t first, const std::span<const std::uint32_t> values) {
        words.push_back(0xc0007600u | (static_cast<std::uint32_t>(values.size()) << 16u));
        words.push_back(first);
        words.insert(words.end(), values.begin(), values.end());
    };
    std::array<std::uint32_t, 16> userData{};
    const auto texture = TextureDescriptor(texels);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    const std::array<std::uint32_t, 3> shape{8, 1, 1};
    registers(0x207, shape);
    const auto address = AddressOf(frame % 2 == 0 ? EvenCode.data() : OddCode.data());
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u)};
    registers(0x20c, program);
    const std::array<std::uint32_t, 1> layout{static_cast<std::uint32_t>(userData.size()) << 1u};
    registers(0x213, layout);
    registers(0x240, userData);
    words.insert(words.end(), {0xc0031500u, 1u, 1u, 1u, 0x41u});
}

void SubmitWithLabel(std::vector<std::uint32_t>& words, const std::string& what) {
    auto* label = &Labels[0];
    std::atomic_ref<std::uint32_t>(*label).store(0);
    const auto labelAddress = AddressOf(label);
    words.insert(words.end(), {0xc0064900u, 0x514u, (1u << 29u) | (2u << 24u), static_cast<std::uint32_t>(labelAddress), static_cast<std::uint32_t>(labelAddress >> 32u), 1u, 0, 0});
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::atomic_ref<std::uint32_t>(*label).load() == 0) {
        Require(std::chrono::steady_clock::now() < deadline, what + ": the label never landed");
        std::this_thread::yield();
    }
}

void StoreThenLabel(const std::uint32_t* texels, int frame, const std::string& what) {
    std::vector<std::uint32_t> words;
    Store(words, texels, frame);
    SubmitWithLabel(words, what);
}

bool PageInaccessible(const void* page) {
    MEMORY_BASIC_INFORMATION memory{};
    Require(VirtualQuery(page, &memory, sizeof(memory)) == sizeof(memory), "cannot read the protection of a page");
    return memory.State == MEM_COMMIT && (memory.Protect & 0xff) == PAGE_NOACCESS;
}

bool Pending(const std::uint32_t* texels) {
    return StorageTexture::FindPending(AddressOf(texels), Block) != nullptr;
}

bool Trapped(const std::uint32_t* texels) {
    return PageInaccessible(texels) && Pending(texels);
}

bool Untrapped(const std::uint32_t* texels) {
    return !PageInaccessible(texels) && !Pending(texels);
}

std::vector<std::uint32_t> Read(const std::uint32_t* texels) {
    std::vector<std::uint32_t> copy(TexelCount);
    std::memcpy(copy.data(), texels, Block);
    return copy;
}

std::vector<std::size_t> StoredAt(const std::vector<std::uint32_t>& texels, std::uint32_t literal) {
    std::vector<std::size_t> indices;
    for (std::size_t index = 0; index < texels.size(); ++index) {
        if (texels[index] == literal) indices.push_back(index);
    }
    return indices;
}

class ArenaSurface {
public:
    ArenaSurface() {
        region = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Block, Block));
        Require(region != nullptr, "cannot allocate the guest surface");
        GuestArena::GuestArenaCommit_nid_postfix(region, Block, PAGE_READWRITE, Block);
        texels = reinterpret_cast<std::uint32_t*>(region);
        std::fill(texels, texels + TexelCount, Untouched);
        GuestAllocations::Mutation().Add(region, Block, true, true, true);
    }

    ~ArenaSurface() {
        GuestAllocations::Mutation().Remove(region);
        GuestArena::GuestArenaReset_nid_postfix(region, Block);
        GuestArena::GuestArenaRelease_nid_postfix(region, Block);
    }

    ArenaSurface(const ArenaSurface&) = delete;
    ArenaSurface& operator=(const ArenaSurface&) = delete;

    std::uint32_t* Texels() const { return texels; }

private:
    std::uint8_t* region = nullptr;
    std::uint32_t* texels = nullptr;
};

class RingScope {
public:
    RingScope(bool on, std::uint32_t probeInterval) : configured(RuntimeSwitches::Set(RuntimeSwitch::ReadbackRings)) {
        RuntimeSwitches::Assign(RuntimeSwitch::ReadbackRings, on);
        ReadbackRings::ResetForTests();
        ReadbackRings::SetProbeIntervalForTests(probeInterval);
    }

    ~RingScope() {
        ReadbackRings::ResetForTests();
        ReadbackRings::SetProbeIntervalForTests(0);
        RuntimeSwitches::Assign(RuntimeSwitch::ReadbackRings, configured);
    }

    RingScope(const RingScope&) = delete;
    RingScope& operator=(const RingScope&) = delete;

private:
    bool configured;
};

constexpr std::uint64_t RangeBytes = 0x1000;

std::uint64_t RangeAt(int index) {
    return 0x100000000ull + static_cast<std::uint64_t>(index) * RangeBytes;
}

ReadbackRings::Decision Arm(int index, bool trapped, std::uint64_t flip) {
    return ReadbackRings::AtLabel(RangeAt(index), RangeAt(index) + RangeBytes, trapped, flip);
}

bool StoredEagerly(int index, std::uint64_t flip) {
    if (Arm(index, false, flip) != ReadbackRings::Decision::Store) return false;
    ReadbackRings::Stored(RangeAt(index), RangeAt(index) + RangeBytes);
    return true;
}

void HitRange(int index, std::uint64_t flip) {
    ReadbackRings::Hit(RangeAt(index), RangeAt(index) + RangeBytes, flip);
}

bool PromotedRange(int index) {
    return ReadbackRings::Promoted(RangeAt(index), RangeAt(index) + RangeBytes);
}

void ReadFrames(int index, int frames, std::uint64_t flip) {
    for (int frame = 0; frame < frames; ++frame) {
        Require(Arm(index, false, flip) == ReadbackRings::Decision::Trap, "an unpromoted range was not trapped at its label");
        HitRange(index, flip);
    }
}

void PromotesAfterThreeReadsInARow() {
    const RingScope scope(true, 1000);
    for (int read = 0; read < PromoteAfter; ++read) {
        Require(!PromotedRange(0), "a range was promoted after " + std::to_string(read) + " trapped reads");
        ReadFrames(0, 1, 0);
    }
    Require(PromotedRange(0), "three trapped reads in a row did not promote the range");
    Require(StoredEagerly(0, 0), "a promoted range was trapped at its label");
    Require(ReadbackRings::Counts().promoted == 1 && ReadbackRings::Counts().eagerStores == 1, "the rings did not count the promotion and the eager copy-back");
}

void UnreadTrapResetsTheStreak() {
    const RingScope scope(true, 1000);
    ReadFrames(0, PromoteAfter - 1, 0);
    Require(Arm(0, false, 0) == ReadbackRings::Decision::Trap, "the third label did not trap the range");
    Require(Arm(0, false, 0) == ReadbackRings::Decision::Trap, "a range whose trap ended unread was not trapped again");
    HitRange(0, 0);
    ReadFrames(0, PromoteAfter - 2, 0);
    Require(!PromotedRange(0), "a trap that ended without a CPU access did not reset the streak");
    ReadFrames(0, 1, 0);
    Require(PromotedRange(0), "three trapped reads in a row after a reset did not promote the range");
}

void ReadsFramesApartDoNotPromote() {
    const RingScope scope(true, 1000);
    std::uint64_t flip = 0;
    for (int read = 0; read < 2 * PromoteAfter; ++read, flip += 5) {
        Require(Arm(0, false, flip) == ReadbackRings::Decision::Trap, "a range read every fifth frame was not trapped");
        HitRange(0, flip + 4);
    }
    Require(!PromotedRange(0), "a range the CPU read four flips after its trap was armed was promoted");
    for (int read = 0; read < PromoteAfter; ++read, flip += 3) {
        Require(Arm(2, false, flip) == ReadbackRings::Decision::Trap, "a range read three flips later was not trapped");
        HitRange(2, flip + 3);
    }
    Require(PromotedRange(2), "a range the CPU read three flips after its trap was armed, every time, was not promoted");
    Require(Arm(1, false, 10) == ReadbackRings::Decision::Trap && Arm(1, true, 10) == ReadbackRings::Decision::Trap, "a range was not trapped");
    HitRange(1, 10);
    ReadFrames(1, 1, 10);
    Require(Arm(1, false, 10) == ReadbackRings::Decision::Trap, "the third label did not trap the range");
    Require(Arm(1, true, 13) == ReadbackRings::Decision::Trap, "a trap still in place was not kept");
    Require(Arm(1, true, 14) == ReadbackRings::Decision::Trap, "a trap still in place was not kept");
    HitRange(1, 14);
    Require(!PromotedRange(1), "a hit four flips after its trap was armed counted toward the streak");
}

void Promote(int index, std::uint64_t flip) {
    ReadFrames(index, PromoteAfter, flip);
    Require(PromotedRange(index), "three trapped reads in a row did not promote the range");
}

void ProbeStaysTrappedUntilItEnds() {
    constexpr std::uint32_t Interval = 2;
    const RingScope scope(true, Interval);
    Promote(0, 0);
    for (std::uint32_t store = 0; store < Interval; ++store) Require(StoredEagerly(0, 0), "a promoted range was trapped before its probe was due");
    Require(Arm(0, false, 0) == ReadbackRings::Decision::Trap, "the due probe did not trap the range");
    const auto eager = ReadbackRings::Counts().eagerStores;
    for (std::uint64_t flip = 0; flip <= 3; ++flip) Require(Arm(0, true, flip) == ReadbackRings::Decision::Trap, "a label copied back a probed range whose trap was still in place");
    Require(ReadbackRings::Counts().eagerStores == eager && ReadbackRings::Counts().demoted == 0, "a probe still in place within three flips was copied back or demoted");
    Require(Arm(0, false, 3) == ReadbackRings::Decision::Trap, "a probe that ended unread was not followed by a trap");
    Require(ReadbackRings::Counts().demoted == 1 && !PromotedRange(0), "a probe that ended without a CPU access did not demote the range");
}

void ProbeOpenAcrossFlipsDemotes() {
    constexpr std::uint32_t Interval = 1;
    const RingScope scope(true, Interval);
    Promote(0, 20);
    Require(StoredEagerly(0, 20), "a promoted range was not copied back eagerly");
    Require(Arm(0, false, 20) == ReadbackRings::Decision::Trap, "the due probe did not trap the range");
    Require(Arm(0, true, 23) == ReadbackRings::Decision::Trap && ReadbackRings::Counts().demoted == 0, "a probe left unread for three flips was demoted");
    Require(Arm(0, true, 24) == ReadbackRings::Decision::Trap && ReadbackRings::Counts().demoted == 1, "a probe left unread across four flips did not demote the range");
    HitRange(0, 24);
    Require(!PromotedRange(0), "a late read of a demoted probe promoted the range again");
    Promote(1, 30);
    Require(StoredEagerly(1, 30), "a promoted range was not copied back eagerly");
    Require(Arm(1, false, 30) == ReadbackRings::Decision::Trap, "the due probe did not trap the range");
    HitRange(1, 35);
    Require(!PromotedRange(1) && ReadbackRings::Counts().demoted == 2, "a probe the CPU hit only five flips later did not demote the range");
    Promote(2, 40);
    Require(StoredEagerly(2, 40), "a promoted range was not copied back eagerly");
    Require(Arm(2, false, 40) == ReadbackRings::Decision::Trap, "the due probe did not trap the range");
    HitRange(2, 43);
    Require(PromotedRange(2) && ReadbackRings::Counts().demoted == 2, "a probe the CPU hit three flips later demoted the range");
    Require(StoredEagerly(2, 43), "a range whose probe was hit was not copied back eagerly again");
}

void LateHitStartsNoStreak() {
    const RingScope scope(true, 1);
    Require(Arm(0, false, 0) == ReadbackRings::Decision::Trap, "an unpromoted range was not trapped at its label");
    HitRange(0, 4);
    ReadFrames(0, PromoteAfter - 1, 10);
    Require(!PromotedRange(0), "a hit four flips after its trap was armed counted toward the streak");
    ReadFrames(0, 1, 10);
    Require(PromotedRange(0), "three timely hits after a late one did not promote the range");
    Require(StoredEagerly(0, 10), "a promoted range was not copied back eagerly");
    Require(Arm(0, false, 10) == ReadbackRings::Decision::Trap, "the due probe did not trap the range");
    HitRange(0, 14);
    Require(!PromotedRange(0), "a probe hit four flips later did not demote the range");
    ReadFrames(0, PromoteAfter - 1, 20);
    Require(!PromotedRange(0), "a late probe hit counted toward the next streak");
    ReadFrames(0, 1, 20);
    Require(PromotedRange(0), "three timely hits after a late probe did not promote the range");
}

void FailedTrapResetsTheStreak() {
    const RingScope scope(true, 1000);
    ReadFrames(0, PromoteAfter - 1, 0);
    Require(Arm(0, false, 0) == ReadbackRings::Decision::Trap, "the third label did not trap the range");
    ReadbackRings::Disarm(RangeAt(0), RangeAt(0) + RangeBytes);
    ReadFrames(0, 1, 0);
    Require(!PromotedRange(0), "a trap that could not be installed did not reset the streak");
    ReadFrames(0, PromoteAfter - 1, 0);
    Require(PromotedRange(0), "three hits in a row after a failed trap did not promote the range");
}

void FailedProbeTrapRetriesTheProbe() {
    constexpr std::uint32_t Interval = 2;
    const RingScope scope(true, Interval);
    Promote(0, 0);
    for (std::uint32_t store = 0; store < Interval; ++store) Require(StoredEagerly(0, 0), "a promoted range was trapped before its probe was due");
    Require(Arm(0, false, 0) == ReadbackRings::Decision::Trap, "the due probe did not trap the range");
    ReadbackRings::Disarm(RangeAt(0), RangeAt(0) + RangeBytes);
    Require(PromotedRange(0), "a probe whose trap could not be installed demoted the range");
    Require(Arm(0, false, 0) == ReadbackRings::Decision::Trap, "the label after a probe whose trap could not be installed copied the range back instead of probing it");
    Require(ReadbackRings::Counts().probes == 1, "a probe whose trap could not be installed was counted");
    HitRange(0, 0);
    Require(PromotedRange(0) && StoredEagerly(0, 0), "a read of the retried probe did not keep the range promoted");
}

void HitCountsOnlyForItsOwnRange() {
    const RingScope scope(true, 1000);
    ReadFrames(0, PromoteAfter - 1, 0);
    Require(Arm(0, false, 0) == ReadbackRings::Decision::Trap, "the third label did not trap the range");
    const auto begin = RangeAt(0) + RangeBytes / 2;
    Require(ReadbackRings::AtLabel(begin, begin + RangeBytes, false, 0) == ReadbackRings::Decision::Trap, "a range overlapping another was not trapped");
    ReadbackRings::Hit(begin, begin + RangeBytes, 0);
    Require(!PromotedRange(0), "a read of an overlapping range counted toward the streak of a range whose own trap was not read");
}

void OnlyRecordedCopiesCountTowardTheProbe() {
    constexpr std::uint32_t Interval = 1;
    const RingScope scope(true, Interval);
    Promote(0, 0);
    for (int label = 0; label < 3; ++label) Require(Arm(0, false, 0) == ReadbackRings::Decision::Store, "a promoted range whose copy-back was not recorded was probed");
    Require(ReadbackRings::Counts().eagerStores == 0, "a copy-back that was not recorded was counted");
    ReadbackRings::Rearm(RangeAt(0), RangeAt(0) + RangeBytes, 1);
    Require(Arm(0, true, 2) == ReadbackRings::Decision::Trap, "a range trapped in place of its copy-back was not kept trapped");
    HitRange(0, 2);
    Require(PromotedRange(0) && ReadbackRings::Counts().demoted == 0, "a hit on a range trapped in place of its copy-back demoted it");
    Require(StoredEagerly(0, 2), "a promoted range was not copied back eagerly after its stand-in trap was hit");
    Require(ReadbackRings::Counts().eagerStores == 1, "a recorded copy-back was not counted once");
    Require(Arm(0, false, 2) == ReadbackRings::Decision::Trap && ReadbackRings::Counts().probes == 1, "the probe was not due after one recorded copy-back");
}

void WriteHitsAreNoReads() {
    const RingScope scope(true, 1);
    for (int write = 0; write < 2 * PromoteAfter; ++write) {
        Require(Arm(0, false, 0) == ReadbackRings::Decision::Trap, "a range only written was not trapped at its label");
        ReadbackRings::Hit(RangeAt(0), RangeAt(0) + RangeBytes, 0, false);
    }
    Require(!PromotedRange(0), "trapped CPU writes promoted a range");
    ReadFrames(0, PromoteAfter - 1, 0);
    Require(Arm(0, false, 0) == ReadbackRings::Decision::Trap, "the third label did not trap the range");
    ReadbackRings::Hit(RangeAt(0), RangeAt(0) + RangeBytes, 0, false);
    ReadFrames(0, PromoteAfter - 1, 0);
    Require(!PromotedRange(0), "a trapped CPU write did not end the run of reads");
    ReadFrames(0, 1, 0);
    Require(PromotedRange(0), "three trapped reads in a row after a write did not promote the range");
    Require(StoredEagerly(0, 0), "a promoted range was not copied back eagerly");
    Require(Arm(0, false, 0) == ReadbackRings::Decision::Trap, "the due probe did not trap the range");
    ReadbackRings::Hit(RangeAt(0), RangeAt(0) + RangeBytes, 1, false);
    Require(!PromotedRange(0) && ReadbackRings::Counts().demoted == 1, "a probe a CPU write ended did not demote the range");
}

void StoresCountOnlyAfterAStoreDecision() {
    const RingScope scope(true, 2);
    Promote(0, 0);
    ReadbackRings::Stored(RangeAt(0), RangeAt(0) + RangeBytes);
    Require(ReadbackRings::Counts().eagerStores == 0, "a copy-back the rings did not decide was counted as eager");
    Require(Arm(0, false, 0) == ReadbackRings::Decision::Store, "a promoted range was trapped at its label");
    ReadbackRings::Stored(RangeAt(0), RangeAt(0) + RangeBytes);
    ReadbackRings::Stored(RangeAt(0), RangeAt(0) + RangeBytes);
    Require(ReadbackRings::Counts().eagerStores == 1, "one decided copy-back was not counted exactly once");
    Require(StoredEagerly(0, 0), "a promoted range was trapped before its probe was due");
    Require(Arm(0, false, 0) == ReadbackRings::Decision::Trap && ReadbackRings::Counts().probes == 1, "the probe was not due after two counted copy-backs");
}

void LabelsDemoteAProbeLeftInPlace() {
    constexpr std::uint32_t Interval = 1;
    const RingScope scope(true, Interval);
    Promote(0, 20);
    Require(StoredEagerly(0, 20), "a promoted range was not copied back eagerly");
    Require(Arm(0, false, 20) == ReadbackRings::Decision::Trap, "the due probe did not trap the range");
    ReadbackRings::StillTrapped(RangeAt(0), RangeAt(0) + RangeBytes, 23);
    Require(PromotedRange(0) && ReadbackRings::Counts().demoted == 0, "a probe left in place for three flips was demoted");
    ReadbackRings::StillTrapped(RangeAt(0), RangeAt(0) + RangeBytes, 24);
    Require(!PromotedRange(0) && ReadbackRings::Counts().demoted == 1, "a label four flips after the probe did not demote the range");
    Promote(1, 30);
    ReadbackRings::StillTrapped(RangeAt(1), RangeAt(1) + RangeBytes, 40);
    Require(PromotedRange(1), "a label demoted a promoted range that had no probe in place");
}

void FullTableKeepsPromotedRanges() {
    const RingScope scope(true, 1000);
    Promote(0, 0);
    for (int index = 1; index < 600; ++index) static_cast<void>(Arm(index, false, 0));
    Require(ReadbackRings::Counts().tracked == 256, "the rings tracked " + std::to_string(ReadbackRings::Counts().tracked) + " ranges, not their cap of 256");
    Require(PromotedRange(0), "filling the table evicted a promoted range");
    Require(Arm(0, false, 0) == ReadbackRings::Decision::Store, "a promoted range was not copied back after the table filled");
}

void SwitchedOffTracksNothing() {
    const RingScope scope(false, 1000);
    ReadFrames(0, 2 * PromoteAfter, 0);
    const auto counts = ReadbackRings::Counts();
    Require(!PromotedRange(0) && counts.tracked == 0 && counts.promoted == 0, "with APS5_READBACK_RINGS off the rings tracked or promoted a range");
    Require(counts.resolves == static_cast<std::uint64_t>(2 * PromoteAfter), "with APS5_READBACK_RINGS off the resolves were not counted");
}

std::string Frame(const char* what, int frame) {
    return std::string(what) + " (frame " + std::to_string(frame) + ")";
}

std::vector<std::size_t> ReadTrappedFrame(const std::uint32_t* texels, int frame, const char* what) {
    StoreThenLabel(texels, frame, Frame(what, frame));
    Require(Trapped(texels), Frame(what, frame) + ": the label did not trap the image the dispatch wrote");
    const auto texelsRead = Read(texels);
    const auto stored = StoredAt(texelsRead, Literal(frame));
    Require(stored.size() >= 8, Frame(what, frame) + ": the CPU read of the trapped image did not see this frame's results");
    Require(StoredAt(texelsRead, Literal(frame + 1)).empty(), Frame(what, frame) + ": the CPU read of the trapped image saw the previous frame's results");
    Require(Untrapped(texels), Frame(what, frame) + ": the CPU read did not store the image and give back its pages");
    return stored;
}

void ReadEagerFrame(const std::uint32_t* texels, int frame, std::size_t expected, const char* what) {
    StoreThenLabel(texels, frame, Frame(what, frame));
    Require(Untrapped(texels), Frame(what, frame) + ": the label trapped a promoted image instead of copying it back");
    const auto texelsRead = Read(texels);
    Require(StoredAt(texelsRead, Literal(frame)).size() == expected, Frame(what, frame) + ": the label copy-back of a promoted image did not hold this frame's results");
    Require(StoredAt(texelsRead, Literal(frame + 1)).empty(), Frame(what, frame) + ": the label copy-back of a promoted image left the previous frame's results");
}

std::size_t Promote(const std::uint32_t* texels, int& frame, const char* what) {
    std::size_t expected = 0;
    for (int read = 0; read < PromoteAfter; ++read, ++frame) {
        Require(!ReadbackRings::Promoted(AddressOf(texels), AddressOf(texels) + Block), Frame(what, frame) + ": the image was promoted before " + std::to_string(PromoteAfter) + " trapped reads");
        expected = ReadTrappedFrame(texels, frame, what).size();
    }
    Require(ReadbackRings::Promoted(AddressOf(texels), AddressOf(texels) + Block), std::string(what) + ": " + std::to_string(PromoteAfter) + " trapped reads in a row did not promote the image");
    return expected;
}

void SwitchedOffKeepsTrapping() {
    const RingScope scope(false, 1000);
    ArenaSurface surface;
    for (int frame = 0; frame < 2 * PromoteAfter; ++frame) static_cast<void>(ReadTrappedFrame(surface.Texels(), frame, "switch off"));
    const auto counts = ReadbackRings::Counts();
    Require(counts.promoted == 0 && counts.eagerStores == 0 && counts.tracked == 0, "with APS5_READBACK_RINGS off the rings promoted or tracked a range");
    Require(counts.resolves >= static_cast<std::uint64_t>(2 * PromoteAfter), "with APS5_READBACK_RINGS off the trapped reads were not counted as resolves");
}

void PromotedRingReadsCurrentBytesWithoutTraps() {
    const RingScope scope(true, 1000);
    ArenaSurface surface;
    int frame = 0;
    const auto expected = Promote(surface.Texels(), frame, "per-frame ring");
    const auto resolves = ReadbackRings::Counts().resolves;
    constexpr int EagerFrames = 8;
    for (int eager = 0; eager < EagerFrames; ++eager, ++frame) ReadEagerFrame(surface.Texels(), frame, expected, "per-frame ring");
    const auto counts = ReadbackRings::Counts();
    Require(counts.resolves == resolves, "reads of a promoted ring still resolved " + std::to_string(counts.resolves - resolves) + " read traps");
    Require(counts.promoted == 1 && counts.eagerStores == static_cast<std::uint64_t>(EagerFrames), "the rings did not count one promotion and one eager copy-back per label: " + std::to_string(counts.promoted) + " promoted, " + std::to_string(counts.eagerStores) + " eager");
}

void ProbeEndedByAGpuReaderDemotes() {
    constexpr int Interval = 2;
    const RingScope scope(true, Interval);
    ArenaSurface surface;
    const auto begin = AddressOf(surface.Texels());
    int frame = 0;
    const auto expected = Promote(surface.Texels(), frame, "unread ring");
    for (int eager = 0; eager < Interval; ++eager, ++frame) {
        StoreThenLabel(surface.Texels(), frame, Frame("unread ring", frame));
        Require(Untrapped(surface.Texels()), Frame("unread ring", frame) + ": the label trapped a promoted image before its probe was due");
    }
    StoreThenLabel(surface.Texels(), frame, Frame("unread ring", frame));
    Require(Trapped(surface.Texels()), Frame("unread ring", frame) + ": the due probe did not trap the promoted image");
    Require(ReadbackRings::Counts().probes == 1, "the rings did not count the probe");
    ++frame;
    const auto eager = ReadbackRings::Counts().eagerStores;
    for (int unread = 0; unread < 3; ++unread, ++frame) {
        StoreThenLabel(surface.Texels(), frame, Frame("unread ring", frame));
        Require(Trapped(surface.Texels()), Frame("unread ring", frame) + ": a label copied back a promoted image whose probe the CPU never hit");
    }
    Require(ReadbackRings::Counts().eagerStores == eager, "an unread probed image was copied back eagerly");
    Require(StoredAt(Read(surface.Texels()), Literal(frame - 1)).size() == expected, "the read after an unread probe did not see the newest results");
    Require(ReadbackRings::Promoted(begin, begin + Block), "a probe hit by the CPU demoted the image");
    for (int eagerFrame = 0; eagerFrame < Interval; ++eagerFrame, ++frame) ReadEagerFrame(surface.Texels(), frame, expected, "unread ring after a hit probe");
    StoreThenLabel(surface.Texels(), frame, Frame("unread ring", frame));
    Require(Trapped(surface.Texels()), Frame("unread ring", frame) + ": the second probe did not trap the image");
    ++frame;
    StorageTexture::FlushPending(begin, Block, nullptr, "test store for a GPU reader");
    Require(Untrapped(surface.Texels()), "a store for a GPU reader left the probed image trapped");
    StoreThenLabel(surface.Texels(), frame, Frame("unread ring", frame));
    const auto counts = ReadbackRings::Counts();
    Require(counts.demoted == 1, "a probe that ended without a CPU access did not demote the image: " + std::to_string(counts.demoted) + " demoted");
    Require(!ReadbackRings::Promoted(begin, begin + Block), "the rings still report the demoted image as promoted");
    Require(Trapped(surface.Texels()), Frame("unread ring", frame) + ": the label after the demotion did not trap the image");
    ++frame;
    static_cast<void>(Read(surface.Texels()));
    StoreThenLabel(surface.Texels(), frame, Frame("unread ring", frame));
    Require(Trapped(surface.Texels()), Frame("unread ring", frame) + ": one read after a demotion promoted the image again");
    static_cast<void>(Read(surface.Texels()));
}

void CpuStoreIntoPromotedRingIsKept() {
    const RingScope scope(true, 1000);
    ArenaSurface surface;
    int frame = 0;
    const auto expected = Promote(surface.Texels(), frame, "CPU store");
    ReadEagerFrame(surface.Texels(), frame, expected, "CPU store");
    const auto stored = StoredAt(Read(surface.Texels()), Literal(frame));
    ++frame;
    const auto untouched = TexelCount - 1;
    Require(std::find(stored.begin(), stored.end(), untouched) == stored.end(), "the dispatch writes the texel the CPU store keeps for an untouched one");
    reinterpret_cast<volatile std::uint32_t*>(surface.Texels())[untouched] = Written;
    for (int after = 0; after < 2; ++after, ++frame) {
        StoreThenLabel(surface.Texels(), frame, Frame("CPU store", frame));
        Require(Untrapped(surface.Texels()), Frame("CPU store", frame) + ": the label trapped the promoted image after a CPU store");
        const auto texelsRead = Read(surface.Texels());
        Require(texelsRead[untouched] == Written, Frame("CPU store", frame) + ": the eager copy-back of a promoted image overwrote the CPU's store");
        Require(StoredAt(texelsRead, Literal(frame)).size() == expected && StoredAt(texelsRead, Literal(frame + 1)).empty(), Frame("CPU store", frame) + ": the eager copy-back after a CPU store did not hold this frame's results");
    }
}

void CpuWritesDoNotPromote() {
    const RingScope scope(true, 1000);
    ArenaSurface surface;
    const auto begin = AddressOf(surface.Texels());
    const auto resolves = ReadbackRings::Counts().resolves;
    for (int frame = 0; frame < 2 * PromoteAfter; ++frame) {
        StoreThenLabel(surface.Texels(), frame, Frame("CPU writes", frame));
        Require(Trapped(surface.Texels()), Frame("CPU writes", frame) + ": the label did not trap the image the dispatch wrote");
        reinterpret_cast<volatile std::uint32_t*>(surface.Texels())[TexelCount - 1] = Written;
        Require(Untrapped(surface.Texels()), Frame("CPU writes", frame) + ": the CPU write did not store the image and give back its pages");
    }
    Require(ReadbackRings::Counts().resolves - resolves == static_cast<std::uint64_t>(2 * PromoteAfter), "the CPU writes did not each resolve a read trap");
    Require(!ReadbackRings::Promoted(begin, begin + Block), "trapped CPU writes promoted the image");
}

void CpuOverwriteCountsNoCopyBack() {
    const RingScope scope(true, 1000);
    ArenaSurface surface;
    int frame = 0;
    const auto expected = Promote(surface.Texels(), frame, "CPU overwrite");
    std::vector<std::uint32_t> words;
    Store(words, surface.Texels(), frame);
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!Pending(surface.Texels())) {
        Require(std::chrono::steady_clock::now() < deadline, Frame("CPU overwrite", frame) + ": the dispatch never left the image pending");
        std::this_thread::yield();
    }
    if (AgcDriver::DriverDetail::DrawPipeline::Depth() != 0) AgcDriver::DriverDetail::DrawPipeline::Queue0().Drain(AgcDriver::DriverDetail::DrawPipeline::DrainReason::Submission);
    auto* texels = reinterpret_cast<volatile std::uint32_t*>(surface.Texels());
    for (std::size_t index = 0; index < TexelCount; ++index) texels[index] = Written;
    Require(Pending(surface.Texels()), Frame("CPU overwrite", frame) + ": the CPU stores dropped the pending image before the label");
    const auto before = ReadbackRings::Counts();
    StorageTexture::StoreReadbackBeforeLabel("label");
    const auto after = ReadbackRings::Counts();
    Require(Untrapped(surface.Texels()), Frame("CPU overwrite", frame) + ": the label trapped or kept pending an image the CPU overwrote");
    Require(after.eagerStores == before.eagerStores, Frame("CPU overwrite", frame) + ": a label whose copy-back kept every block for the CPU counted an eager copy-back");
    const auto texelsRead = Read(surface.Texels());
    Require(std::all_of(texelsRead.begin(), texelsRead.end(), [](std::uint32_t texel) { return texel == Written; }), Frame("CPU overwrite", frame) + ": the label copy-back overwrote the CPU's stores");
    ++frame;
    ReadEagerFrame(surface.Texels(), frame, expected, "CPU overwrite");
}

void QueuedReadKeepsThePromotedImageTrapped() {
    using AgcDriver::DriverDetail::DrawPipeline;
    if (DrawPipeline::Depth() == 0) {
        std::puts("queued read case skipped, the draw pipeline is off");
        return;
    }
    if (std::getenv("APS5_NO_QUEUED_DRAW_READ_ORDER") != nullptr) {
        std::puts("queued read case skipped, APS5_NO_QUEUED_DRAW_READ_ORDER keeps queued draws from holding reads");
        return;
    }
    const RingScope scope(true, 1000);
    ArenaSurface surface;
    const auto begin = AddressOf(surface.Texels());
    int frame = 0;
    const auto expected = Promote(surface.Texels(), frame, "queued read");
    std::vector<std::uint32_t> words;
    Store(words, surface.Texels(), frame);
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    std::binary_semaphore release{0};
    auto& pipeline = DrawPipeline::Queue0();
    pipeline.Enqueue([&] { release.acquire(); }, {}, 0, {}, {{begin, begin + Block}});
    ReadbackRings::Totals before{};
    bool held = false;
    bool trapped = false;
    try {
        AgcDriver::Submit(&packet, ComputeQueue);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!Pending(surface.Texels())) {
            Require(std::chrono::steady_clock::now() < deadline, Frame("queued read", frame) + ": the dispatch never left the image pending");
            std::this_thread::yield();
        }
        before = ReadbackRings::Counts();
        held = DrawPipeline::HeldReads(begin, Block);
        StorageTexture::StoreReadbackBeforeLabel("label");
        trapped = Trapped(surface.Texels());
    } catch (...) {
        release.release();
        pipeline.Drain(DrawPipeline::DrainReason::Submission);
        throw;
    }
    release.release();
    pipeline.Drain(DrawPipeline::DrainReason::Submission);
    Require(held, "the queued item does not hold a read of the image");
    Require(trapped, Frame("queued read", frame) + ": a label whose copy-back a queued draw held left the promoted image untrapped");
    const auto after = ReadbackRings::Counts();
    Require(after.eagerStores == before.eagerStores, "a copy-back the queued draw held was counted as an eager copy-back");
    const auto texelsRead = Read(surface.Texels());
    Require(StoredAt(texelsRead, Literal(frame)).size() == expected && StoredAt(texelsRead, Literal(frame + 1)).empty(), Frame("queued read", frame) + ": the CPU read of the image trapped in place of its copy-back did not see this frame's results");
    Require(Untrapped(surface.Texels()), Frame("queued read", frame) + ": the CPU read did not store the image and give back its pages");
    Require(ReadbackRings::Promoted(begin, begin + Block) && ReadbackRings::Counts().demoted == 0, "a timely read of the stand-in trap demoted the image");
    ++frame;
    ReadEagerFrame(surface.Texels(), frame, expected, "queued read");
}

void StoppedReadsDemoteWhileOtherTrapsChurn() {
    constexpr int Interval = 2;
    const RingScope scope(true, Interval);
    ArenaSurface ring;
    ArenaSurface churn;
    const auto begin = AddressOf(ring.Texels());
    const auto other = AddressOf(churn.Texels());
    const auto frameWithChurn = [&](int frame) {
        StorageTexture::NoteFlip();
        StoreThenLabel(ring.Texels(), frame, Frame("stopped reads", frame));
        StoreThenLabel(churn.Texels(), frame, Frame("stopped reads, other image", frame));
        Require(Trapped(churn.Texels()), Frame("stopped reads", frame) + ": the label did not trap the other image");
        StorageTexture::FlushPending(other, Block, nullptr, "test store for a GPU reader");
        Require(Untrapped(churn.Texels()), Frame("stopped reads", frame) + ": a store for a GPU reader left the other image trapped");
    };
    int frame = 0;
    for (int read = 0; read < PromoteAfter; ++read, ++frame) {
        StorageTexture::NoteFlip();
        static_cast<void>(ReadTrappedFrame(ring.Texels(), frame, "stopped reads"));
    }
    Require(ReadbackRings::Promoted(begin, begin + Block), "three trapped reads in a row did not promote the image");
    for (int eager = 0; eager < Interval; ++eager, ++frame) {
        frameWithChurn(frame);
        Require(Untrapped(ring.Texels()), Frame("stopped reads", frame) + ": the label trapped a promoted image before its probe was due");
    }
    const auto eager = ReadbackRings::Counts().eagerStores;
    frameWithChurn(frame);
    Require(Trapped(ring.Texels()), Frame("stopped reads", frame) + ": the due probe did not trap the promoted image");
    ++frame;
    for (int unread = 0; unread < 6; ++unread, ++frame) {
        frameWithChurn(frame);
        Require(Trapped(ring.Texels()), Frame("stopped reads", frame) + ": a label copied back a probed image the CPU stopped reading while other traps were released");
    }
    const auto counts = ReadbackRings::Counts();
    Require(counts.eagerStores == eager, "a probed image the CPU stopped reading was copied back eagerly " + std::to_string(counts.eagerStores - eager) + " times");
    Require(counts.demoted == 1 && !ReadbackRings::Promoted(begin, begin + Block), "an image the CPU stopped reading was not demoted: " + std::to_string(counts.demoted) + " demoted");
    Require(StoredAt(Read(ring.Texels()), Literal(frame - 1)).size() >= 8, "the read after the demotion did not see the newest results");
    frameWithChurn(frame);
    Require(Trapped(ring.Texels()), Frame("stopped reads", frame) + ": one late read after a demotion promoted the image again");
    static_cast<void>(Read(ring.Texels()));
}

}

int main() {
    try {
        _putenv_s("APS5_NO_IDLE_STORE", "1");
        PromotesAfterThreeReadsInARow();
        UnreadTrapResetsTheStreak();
        ReadsFramesApartDoNotPromote();
        ProbeStaysTrappedUntilItEnds();
        ProbeOpenAcrossFlipsDemotes();
        LateHitStartsNoStreak();
        FailedTrapResetsTheStreak();
        FailedProbeTrapRetriesTheProbe();
        HitCountsOnlyForItsOwnRange();
        OnlyRecordedCopiesCountTowardTheProbe();
        WriteHitsAreNoReads();
        StoresCountOnlyAfterAStoreDecision();
        LabelsDemoteAProbeLeftInPlace();
        FullTableKeepsPromotedRanges();
        SwitchedOffTracksNothing();
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
            if (context.hostImportAlignment == 0 || !context.memoryPolicy.readTrapsOverHostPointerImports || std::getenv("APS5_NO_LABEL_READ_TRAP") != nullptr) {
                std::puts("skipped, this driver keeps label read traps off host pointer imports");
                return Skipped;
            }
        }
        struct ShutdownGuard {
            ~ShutdownGuard() { try { AgcDriverShutdown_nid_postfix(); } catch (...) {} }
        } shutdown;
        {
            ArenaSurface probe;
            const auto described = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(probe.Texels()))).guestBytes;
            Require(described == Block && described <= StorageTexture::SmallStoreBytes, "the surface is not a small storage image");
        }
        GuestAllocations::Mutation().Add(Labels, sizeof(Labels), true, true, true);
        struct Unregister {
            ~Unregister() { GuestAllocations::Mutation().Remove(Labels); }
        } unregister;
        SwitchedOffKeepsTrapping();
        PromotedRingReadsCurrentBytesWithoutTraps();
        ProbeEndedByAGpuReaderDemotes();
        StoppedReadsDemoteWhileOtherTrapsChurn();
        CpuStoreIntoPromotedRingIsKept();
        CpuWritesDoNotPromote();
        CpuOverwriteCountsNoCopyBack();
        QueuedReadKeepsThePromotedImageTrapped();
        AgcDriverShutdown_nid_postfix();
        std::puts("readback ring tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
