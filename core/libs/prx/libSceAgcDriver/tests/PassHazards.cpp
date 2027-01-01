#include "prx/libSceAgcDriver/Graphics/include/PassHazards.hpp"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <random>
#include <utility>
#include <vector>

using namespace AgcDriver::Graphics;

namespace {

int failures = 0;

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
}

using Ranges = std::vector<std::pair<std::uint64_t, std::uint64_t>>;
using Images = std::vector<std::pair<VkImage, bool>>;

VkImage image(std::uint64_t id) {
    static_assert(sizeof(VkImage) == sizeof(std::uint64_t));
    VkImage handle = VK_NULL_HANDLE;
    std::memcpy(&handle, &id, sizeof(handle));
    return handle;
}

struct Use {
    Ranges reads;
    Ranges writes;
    Images images;
    std::vector<PassAttachment> attachments;
    bool anyReads = false;
    bool anyWrites = false;
    Ranges writeOnly;
    Ranges atomics;

    PassAccess View() const { return {reads, writes, images, attachments, anyReads, anyWrites, writeOnly, atomics}; }
};

void testRangeSet() {
    GuestRangeSet set;
    Expect(set.Empty() && !set.Overlaps(0, 100), "an empty set overlaps nothing");
    set.Insert(0x1000, 0x2000);
    set.Insert(0x3000, 0x4000);
    Expect(set.Size() == 2, "disjoint ranges stay apart");
    Expect(set.Overlaps(0x1fff, 0x2001) && set.Overlaps(0x0, 0x1001) && set.Overlaps(0x3800, 0x3900), "overlaps inside and at the edges");
    Expect(!set.Overlaps(0x2000, 0x3000) && !set.Overlaps(0x0, 0x1000) && !set.Overlaps(0x4000, 0x5000), "touching ranges do not overlap");
    set.Insert(0x2000, 0x3000);
    Expect(set.Size() == 1 && set.Overlaps(0x2800, 0x2801), "an adjacent range merges both neighbours");
    set.Insert(0x500, 0x5000);
    Expect(set.Size() == 1 && set.Overlaps(0x600, 0x601) && set.Overlaps(0x4fff, 0x5000), "a covering range swallows the set");
    set.Insert(0x9000, 0x9000);
    Expect(set.Size() == 1 && !set.Overlaps(0x9000, 0x9001), "an empty range is ignored");
    set.Clear();
    Expect(set.Empty(), "cleared");
}

void testRanges() {
    PassHazards hazards;
    hazards.BeginPass();
    Use reader;
    reader.reads = {{0x1000, 0x2000}};
    Expect(hazards.Check(reader.View(), true) == PassHazard::None, "nothing recorded: no hazard");
    hazards.Add(reader.View());
    Expect(hazards.Check(reader.View(), true) == PassHazard::None, "read after read");
    Use writer;
    writer.writes = {{0x1800, 0x1900}};
    Expect(hazards.Check(writer.View(), true) == PassHazard::WriteAfterRead, "write after read of the same bytes");
    Use disjoint;
    disjoint.writes = {{0x2000, 0x2100}};
    Expect(hazards.Check(disjoint.View(), true) == PassHazard::None, "write next to a read");
    hazards.Add(disjoint.View());
    Use rereader;
    rereader.reads = {{0x20f0, 0x2200}};
    Expect(hazards.Check(rereader.View(), true) == PassHazard::ReadAfterWrite, "read after write");
    Use rewriter;
    rewriter.writes = {{0x20fc, 0x2100}};
    Expect(hazards.Check(rewriter.View(), true) == PassHazard::WriteAfterWrite, "write after write");
    Use empty;
    empty.reads = {{0x2000, 0x2000}};
    empty.writes = {{0x1000, 0x1000}};
    Expect(hazards.Check(empty.View(), true) == PassHazard::None, "empty ranges touch nothing");
    hazards.Clear();
    Expect(hazards.Empty() && hazards.Check(writer.View(), true) == PassHazard::None, "a barrier clears the accesses");
}

void testUnknown() {
    PassHazards hazards;
    hazards.BeginPass();
    Use addressBased;
    addressBased.anyReads = true;
    Use imageWriter;
    imageWriter.images = {{image(7), true}};
    hazards.Add(imageWriter.View());
    Expect(hazards.Check(addressBased.View(), true) == PassHazard::None, "unknown reads after an image write only");
    hazards.Add(addressBased.View());
    Expect(hazards.Check(addressBased.View(), true) == PassHazard::None, "unknown reads after unknown reads");
    Use writer;
    writer.writes = {{0x100, 0x104}};
    Expect(hazards.Check(writer.View(), true) == PassHazard::UnknownRead, "a write after unknown reads (WAR guard)");
    Use reader;
    reader.reads = {{0x100, 0x104}};
    Expect(hazards.Check(reader.View(), true) == PassHazard::None, "a ranged read after unknown reads");
    hazards.Clear();
    hazards.Add(writer.View());
    Expect(hazards.Check(addressBased.View(), true) == PassHazard::UnknownRead, "unknown reads after a write");
    hazards.Clear();
    Use unknownWriter;
    unknownWriter.anyWrites = true;
    Expect(hazards.Check(unknownWriter.View(), true) == PassHazard::None, "unknown writes first");
    hazards.Add(imageWriter.View());
    Expect(hazards.Check(unknownWriter.View(), true) == PassHazard::None, "unknown writes after an image access only");
    hazards.Add(reader.View());
    Expect(hazards.Check(unknownWriter.View(), true) == PassHazard::UnknownWrite, "unknown writes after a read");
    hazards.Clear();
    hazards.Add(unknownWriter.View());
    Expect(hazards.Check(reader.View(), true) == PassHazard::UnknownWrite, "a read after unknown writes");
    Expect(hazards.Check(addressBased.View(), true) == PassHazard::UnknownWrite, "unknown reads after unknown writes");
    Expect(hazards.Check(imageWriter.View(), true) == PassHazard::None, "an image-only access after unknown writes");
}

void testImages() {
    PassHazards hazards;
    hazards.BeginPass();
    Use sampler;
    sampler.images = {{image(1), false}};
    hazards.Add(sampler.View());
    Expect(hazards.Check(sampler.View(), true) == PassHazard::None, "two reads of an image");
    Use storer;
    storer.images = {{image(1), true}};
    Expect(hazards.Check(storer.View(), true) == PassHazard::Image, "a store after a read of the image");
    Use other;
    other.images = {{image(2), true}};
    Expect(hazards.Check(other.View(), true) == PassHazard::None, "a store to another image");
    hazards.Add(other.View());
    Use otherReader;
    otherReader.images = {{image(2), false}};
    Expect(hazards.Check(otherReader.View(), true) == PassHazard::Image, "a read after a store of the image");
    Use null;
    null.images = {{VK_NULL_HANDLE, true}};
    null.attachments = {{VK_NULL_HANDLE, true}};
    Expect(hazards.Check(null.View(), true) == PassHazard::None, "null images are ignored");
}

void testAttachments() {
    PassHazards hazards;
    hazards.BeginPass();
    Use draw;
    draw.attachments = {{image(10), true}, {image(11), true}};
    hazards.Add(draw.View());
    Expect(hazards.Check(draw.View(), true) == PassHazard::None, "attachment writes of the same pass are in rasterization order");
    Expect(hazards.Check(draw.View(), false) == PassHazard::Image, "the same attachments in a new pass");
    Use readOnlyDepth;
    readOnlyDepth.attachments = {{image(12), false}};
    hazards.Add(readOnlyDepth.View());
    hazards.BeginPass();
    Use otherPass;
    otherPass.attachments = {{image(20), true}, {image(12), false}};
    Expect(hazards.Check(otherPass.View(), false) == PassHazard::None, "a new pass of other targets reading a depth image the last pass only read");
    hazards.Add(otherPass.View());
    Expect(hazards.Check(otherPass.View(), true) == PassHazard::None, "continuing the new pass");
    Use sampleEarlier;
    sampleEarlier.images = {{image(10), false}};
    Expect(hazards.Check(sampleEarlier.View(), true) == PassHazard::Image, "sampling a target of an earlier pass");
    Use backToFirst;
    backToFirst.attachments = {{image(10), true}};
    Expect(hazards.Check(backToFirst.View(), false) == PassHazard::Image, "rendering into a target of an earlier pass");
    hazards.Clear();
    hazards.BeginPass();
    Use sampled;
    sampled.images = {{image(30), false}};
    hazards.Add(sampled.View());
    Use renderInto;
    renderInto.attachments = {{image(30), true}};
    Expect(hazards.Check(renderInto.View(), true) == PassHazard::Image, "rendering into an image a draw of the pass sampled");
    Use storageWrite;
    storageWrite.images = {{image(31), true}};
    hazards.Add(storageWrite.View());
    Use renderIntoStored;
    renderIntoStored.attachments = {{image(31), true}};
    Expect(hazards.Check(renderIntoStored.View(), true) == PassHazard::Image, "rendering into an image a draw stored to");
}

}

void testWriteOnly() {
    PassHazards hazards;
    hazards.BeginPass();
    Expect(!hazards.HasWriteOnly(), "new pass has no write-only stores");
    Use feedback;
    feedback.writeOnly = {{0x1000, 0x8f80}};
    hazards.Add(feedback.View());
    Expect(hazards.HasWriteOnly(), "write-only stores need a seal");
    Expect(hazards.Check(feedback.View(), true) == PassHazard::None, "draws only storing to the same buffer continue the pass");
    Use reader;
    reader.reads = {{0x2000, 0x2100}};
    Expect(hazards.Check(reader.View(), true) == PassHazard::ReadAfterWrite, "a read of write-only stores of the pass");
    Use writer;
    writer.writes = {{0x8000, 0x9000}};
    Expect(hazards.Check(writer.View(), true) == PassHazard::WriteAfterWrite, "a read-write use after write-only stores");
    Use unknownReader;
    unknownReader.anyReads = true;
    Expect(hazards.Check(unknownReader.View(), true) == PassHazard::UnknownRead, "unknown reads after write-only stores");
    Use elsewhere;
    elsewhere.writeOnly = {{0x9000, 0xa000}};
    elsewhere.reads = {{0xa000, 0xb000}};
    Expect(hazards.Check(elsewhere.View(), true) == PassHazard::None, "write-only stores and reads elsewhere");
    hazards.Clear();
    hazards.BeginPass();
    Use readWrite;
    readWrite.reads = {{0x1000, 0x2000}};
    readWrite.writes = {{0x1000, 0x2000}};
    hazards.Add(readWrite.View());
    Use storesOver;
    storesOver.writeOnly = {{0x1800, 0x1900}};
    Expect(hazards.Check(storesOver.View(), true) == PassHazard::WriteAfterWrite, "write-only stores after a read-write use");
    hazards.Clear();
    hazards.BeginPass();
    Use readOnly;
    readOnly.reads = {{0x1000, 0x2000}};
    hazards.Add(readOnly.View());
    Expect(hazards.Check(storesOver.View(), true) == PassHazard::WriteAfterRead, "write-only stores after a read");
    hazards.Clear();
    hazards.BeginPass();
    Use unknownWriter;
    unknownWriter.anyWrites = true;
    unknownWriter.anyReads = true;
    hazards.Add(feedback.View());
    Expect(hazards.Check(unknownWriter.View(), true) == PassHazard::UnknownWrite, "unknown writes after write-only stores");
    hazards.Clear();
    hazards.Add(unknownWriter.View());
    Expect(hazards.Check(feedback.View(), true) == PassHazard::UnknownWrite, "write-only stores after unknown writes");
    hazards.Clear();
    Use unknownRead;
    unknownRead.anyReads = true;
    hazards.Add(unknownRead.View());
    Expect(hazards.Check(feedback.View(), true) == PassHazard::UnknownRead, "write-only stores after unknown reads");
    hazards.Clear();
    hazards.BeginPass();
    hazards.Add(feedback.View());
    hazards.SealWriteOnly();
    Expect(!hazards.HasWriteOnly(), "sealed stores no longer need a seal");
    Expect(hazards.Check(feedback.View(), true) == PassHazard::WriteAfterWrite, "write-only stores over stores sealed by a flush");
    Use afterSeal;
    afterSeal.writeOnly = {{0x9000, 0xa000}};
    Expect(hazards.Check(afterSeal.View(), true) == PassHazard::None, "write-only stores elsewhere after a seal");
    hazards.Add(afterSeal.View());
    Expect(hazards.HasWriteOnly(), "new write-only stores need another seal");
    Expect(hazards.Check(afterSeal.View(), true) == PassHazard::None, "write-only stores after a seal continue the pass among themselves");
    hazards.Clear();
    Expect(!hazards.HasWriteOnly(), "cleared stores no longer need a seal");
    Expect(hazards.Check(feedback.View(), true) == PassHazard::None, "a cleared seal");
    hazards.Clear();
    hazards.Add(feedback.View());
    Expect(!hazards.Empty(), "write-only stores are tracked");
    hazards.Clear();
    Expect(hazards.Empty(), "cleared write-only stores");
}

void testAtomics() {
    PassHazards hazards;
    hazards.BeginPass();
    Use counter;
    counter.atomics = {{0x5000, 0x5080}};
    hazards.Add(counter.View());
    Expect(!hazards.Empty(), "atomics are tracked");
    Expect(hazards.HasWriteOnly(), "atomics need a seal");
    Expect(hazards.Check(counter.View(), true) == PassHazard::None, "draws only updating a counter atomically continue the pass");
    Use reader;
    reader.reads = {{0x5040, 0x5044}};
    Expect(hazards.Check(reader.View(), true) == PassHazard::ReadAfterWrite, "a read of a counter the pass updates atomically");
    Use writer;
    writer.writes = {{0x5000, 0x6000}};
    Expect(hazards.Check(writer.View(), true) == PassHazard::WriteAfterWrite, "a read-write use after atomics");
    Use stores;
    stores.writeOnly = {{0x5000, 0x5080}};
    Expect(hazards.Check(stores.View(), true) == PassHazard::WriteAfterWrite, "write-only stores after atomics");
    Use unknownReader;
    unknownReader.anyReads = true;
    Expect(hazards.Check(unknownReader.View(), true) == PassHazard::UnknownRead, "unknown reads after atomics");
    Use elsewhere;
    elsewhere.reads = {{0x6000, 0x7000}};
    elsewhere.atomics = {{0x7000, 0x7004}};
    Expect(hazards.Check(elsewhere.View(), true) == PassHazard::None, "atomics and reads elsewhere");
    hazards.SealWriteOnly();
    Expect(!hazards.HasWriteOnly(), "sealed atomics no longer need a seal");
    hazards.Clear();
    hazards.BeginPass();
    Use readOnly;
    readOnly.reads = {{0x5000, 0x5100}};
    hazards.Add(readOnly.View());
    Expect(hazards.Check(counter.View(), true) == PassHazard::WriteAfterRead, "atomics after a read");
    hazards.Clear();
    hazards.BeginPass();
    hazards.Add(stores.View());
    Expect(hazards.Check(counter.View(), true) == PassHazard::WriteAfterWrite, "atomics after write-only stores");
    hazards.Clear();
    hazards.BeginPass();
    hazards.Add(counter.View());
    hazards.SealWriteOnly();
    Expect(hazards.Check(counter.View(), true) == PassHazard::WriteAfterWrite, "atomics over atomics sealed by a flush");
    hazards.Clear();
    Expect(hazards.Empty(), "cleared atomics");
}

void testAttachmentSlices() {
    PassHazards hazards;
    hazards.BeginPass();
    Use slice0;
    slice0.attachments = {{image(9), true, 0u, 0u, 8u}};
    hazards.Add(slice0.View());
    Use slice8;
    slice8.attachments = {{image(9), true, 0u, 8u, 8u}};
    Expect(hazards.Check(slice8.View(), false) == PassHazard::None, "disjoint slice range of the same attachment across passes");
    Use mip1;
    mip1.attachments = {{image(9), true, 1u, 0u, 8u}};
    Expect(hazards.Check(mip1.View(), false) == PassHazard::None, "different mip of the same attachment across passes");
    Use overlap;
    overlap.attachments = {{image(9), true, 0u, 4u, 8u}};
    Expect(hazards.Check(overlap.View(), false) == PassHazard::Image, "overlapping slice range of the same attachment across passes");
    Use whole;
    whole.attachments = {{image(9), true, 0u, 0u, 0u}};
    Expect(hazards.Check(whole.View(), false) == PassHazard::Image, "whole-image attachment overlaps a slice write across passes");
}

struct LinearImages {
    struct Seen {
        VkImage image;
        bool written;
        std::uint64_t pass;
        std::uint32_t mip;
        std::uint32_t firstSlice;
        std::uint32_t sliceCount;
    };
    std::vector<std::pair<VkImage, bool>> images;
    std::vector<Seen> attachments;
    std::uint64_t pass = 0;

    PassHazard Check(const Use& use, bool samePass) const {
        for (const auto& [handle, written] : use.images) {
            if (handle == VK_NULL_HANDLE) continue;
            for (const auto& seen : images)
                if (seen.first == handle && (seen.second || written)) return PassHazard::Image;
            for (const auto& seen : attachments)
                if (seen.image == handle && (seen.written || written)) return PassHazard::Image;
        }
        for (const auto& incoming : use.attachments) {
            if (incoming.image == VK_NULL_HANDLE) continue;
            for (const auto& seen : images)
                if (seen.first == incoming.image && (seen.second || incoming.written)) return PassHazard::Image;
            for (const auto& seen : attachments) {
                const bool overlap = seen.image == incoming.image && (seen.sliceCount == 0 || incoming.sliceCount == 0 || (seen.mip == incoming.mip && seen.firstSlice < incoming.firstSlice + incoming.sliceCount && incoming.firstSlice < seen.firstSlice + seen.sliceCount));
                if (overlap && !(samePass && seen.pass == pass) && (seen.written || incoming.written)) return PassHazard::Image;
            }
        }
        return PassHazard::None;
    }

    void Add(const Use& use) {
        for (const auto& [handle, written] : use.images) {
            if (handle == VK_NULL_HANDLE) continue;
            bool found = false;
            for (auto& seen : images)
                if (seen.first == handle) {
                    seen.second = seen.second || written;
                    found = true;
                }
            if (!found) images.emplace_back(handle, written);
        }
        for (const auto& incoming : use.attachments) {
            if (incoming.image == VK_NULL_HANDLE) continue;
            bool found = false;
            for (auto& seen : attachments)
                if (seen.image == incoming.image && seen.pass == pass && seen.mip == incoming.mip && seen.firstSlice == incoming.firstSlice && seen.sliceCount == incoming.sliceCount) {
                    seen.written = seen.written || incoming.written;
                    found = true;
                }
            if (!found) attachments.push_back({incoming.image, incoming.written, pass, incoming.mip, incoming.firstSlice, incoming.sliceCount});
        }
    }
};

void testIndexMatchesLinearScan() {
    std::mt19937_64 random(0x5eed);
    const auto pick = [&](std::uint32_t count) { return static_cast<std::uint32_t>(random() % count); };
    for (int round = 0; round < 200; ++round) {
        PassHazards hazards;
        LinearImages linear;
        for (int step = 0; step < 64; ++step) {
            if (pick(8) == 0) {
                hazards.BeginPass();
                ++linear.pass;
            }
            if (pick(32) == 0) {
                hazards.Clear();
                linear.images.clear();
                linear.attachments.clear();
            }
            Use use;
            for (std::uint32_t n = pick(4); n != 0; --n) use.images.emplace_back(image(pick(7)), pick(3) == 0);
            for (std::uint32_t n = pick(3); n != 0; --n) use.attachments.push_back({image(pick(7)), pick(2) == 0, pick(2), pick(4), pick(4)});
            const bool samePass = pick(2) == 0;
            if (hazards.Check(use.View(), samePass) != linear.Check(use, samePass)) {
                Expect(false, "the indexed check matches the linear scan");
                return;
            }
            hazards.Add(use.View());
            linear.Add(use);
            Expect(hazards.Empty() == (linear.images.empty() && linear.attachments.empty()), "emptiness matches the linear scan");
        }
    }
}

void testRunAccessMatchesPairwise() {
    using Run = DispatchRunAccess;
    constexpr std::array<std::uint64_t, 6> flags{0, Run::Written, Run::Image, Run::Image | Run::Written, Run::Buffer, Run::Buffer | Run::Written};
    const auto meets = [](const Run::Access& access, const Run::Access& member) {
        if (((access[2] ^ member[2]) & (Run::Image | Run::Buffer)) != 0) return false;
        if (!(access[0] < member[1] && member[0] < access[1])) return false;
        return ((access[2] | member[2]) & Run::Written) != 0;
    };
    std::mt19937_64 random(0x5eed);
    const auto pick = [&](std::uint32_t count) { return static_cast<std::uint32_t>(random() % count); };
    const auto any = [&]() -> Run::Access {
        if (pick(64) == 0) return {0, ~0ull, flags[pick(2)]};
        const std::uint64_t begin = pick(4000);
        return {begin, begin + 1 + pick(12), flags[pick(static_cast<std::uint32_t>(flags.size()))]};
    };
    std::size_t checks = 0, conflicts = 0;
    for (int round = 0; round < 400; ++round) {
        Run run;
        std::vector<Run::Access> members;
        for (int step = 0; step < 96; ++step) {
            if (pick(96) == 0) {
                run.Clear();
                members.clear();
            }
            std::vector<Run::Access> accesses;
            for (std::uint32_t n = 1 + pick(3); n != 0; --n) accesses.push_back(any());
            const bool expected = std::any_of(accesses.begin(), accesses.end(), [&](const auto& access) { return std::any_of(members.begin(), members.end(), [&](const auto& member) { return meets(access, member); }); });
            if (run.Conflicts(accesses) != expected) {
                Expect(false, "the run's range sets match the comparison with every member");
                return;
            }
            ++checks;
            conflicts += expected ? 1 : 0;
            run.Add(accesses);
            members.insert(members.end(), accesses.begin(), accesses.end());
        }
    }
    Expect(conflicts > checks / 10 && conflicts < checks - checks / 10, "the random runs cover both answers");
}

int main() {
    testRangeSet();
    testRunAccessMatchesPairwise();
    testRanges();
    testUnknown();
    testImages();
    testAttachments();
    testAttachmentSlices();
    testWriteOnly();
    testAtomics();
    testIndexMatchesLinearScan();
    if (failures != 0) {
        std::fprintf(stderr, "%d pass hazard checks failed\n", failures);
        return 1;
    }
    std::printf("pass hazard tests passed\n");
    return 0;
}
