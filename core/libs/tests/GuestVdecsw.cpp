#include "prx/libSceVdecsw/libSceVdecsw.hpp"
#include "prx/libSceVideodec2/include/InventoryExports.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>
#include "prx/libc/include/General.hpp"
#include "Vp9Fixture.hpp"
#include "H264Fixture.hpp"
#include "HevcFixture.hpp"

using namespace SceVdecsw;

static_assert(sizeof(SceVideodec2::Vp9PictureInfo) == 0x58 && offsetof(SceVideodec2::Vp9PictureInfo, ptsData) == 0x10 && offsetof(SceVideodec2::Vp9PictureInfo, profile) == 0x28 && offsetof(SceVideodec2::Vp9PictureInfo, bitDepth) == 0x38 && offsetof(SceVideodec2::Vp9PictureInfo, colorSpace) == 0x3c && offsetof(SceVideodec2::Vp9PictureInfo, renderHeight) == 0x50);

static_assert(sizeof(HevcPictureInfo) == 0xb8 && offsetof(HevcPictureInfo, idrPictureFlag) == 0x93 && offsetof(HevcPictureInfo, frameCroppingFlag) == 0xa5);
static_assert(sizeof(SceVdecsw::DecoderConfigInfo) == 0x50 && sizeof(OutputInfo) == 0x38 && offsetof(OutputInfo, isLastFrame) == 9 && offsetof(OutputInfo, pictureCount) == 0xb && sizeof(AvcPictureInfo) == 0x78);

namespace {

using namespace SceVdecsw;

using namespace H264Fixture;
using namespace HevcFixture;
using namespace Vp9Fixture;

constexpr int OutputPending = static_cast<int>(0x81510115u);
constexpr int InputQueueEmpty = static_cast<int>(0x81510116u);
constexpr std::uint32_t CodecAvc = 1;
constexpr std::uint32_t CodecHevc = 974921;
constexpr std::uint32_t CodecVp9 = 2382845;
constexpr std::array<std::size_t, 6> HevcDisplayOrderUnits{0, 3, 2, 1, 5, 4};

void check(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

struct Session {
    std::uint64_t queue = 0;
    std::uint64_t decoder = 0;
    SceVideodec2::DecoderMemoryInfo memory{sizeof(SceVideodec2::DecoderMemoryInfo)};

    explicit Session(std::uint32_t codec = CodecAvc, std::uint32_t profile = 100, std::uint32_t level = 42) {
        SceVideodec2::ComputeMemoryInfo compute{sizeof(SceVideodec2::ComputeMemoryInfo)};
        check(sceVdecswQueryComputeMemoryInfo(&compute) == 0 && compute.cpuGpuMemorySize != 0, "compute memory query failed");
        const SceVideodec2::ComputeConfigInfo computeConfig{sizeof(SceVideodec2::ComputeConfigInfo), 3, 3, true};
        check(sceVdecswAllocateComputeQueue(&computeConfig, &compute, &queue) == 0, "compute queue allocation failed");
        SceVdecsw::DecoderConfigInfo config{{sizeof(SceVdecsw::DecoderConfigInfo), 1, codec, profile, level, static_cast<std::int32_t>(Width), static_cast<std::int32_t>(Height), 4, 3}, queue, 0x3f, 0, true, {}};
        check(sceVdecswQueryDecoderMemoryInfo(&config, &memory) == 0 && memory.maxFrameBufferSize != 0, "decoder memory query failed");
        check(sceVdecswCreateDecoder(&config, &memory, &decoder) == 0, "decoder creation failed");
    }

    ~Session() {
        sceVdecswDeleteDecoder(decoder);
        sceVdecswReleaseComputeQueue(queue);

    }
};

template <typename TAction>
bool throws(TAction action) {
    try {
        action();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

template <typename TInfo>
void checkGenericPictureInfo(const OutputInfo& output, const TInfo& typed) {
    const std::array<std::uint64_t, 7> sizes{8, 9, 0x28, sizeof(TInfo) - 1, sizeof(TInfo), sizeof(TInfo) + 16, std::numeric_limits<std::uint64_t>::max()};
    for (const auto size : sizes) {
        std::array<std::uint8_t, sizeof(TInfo) + 32> storage;
        storage.fill(0xcc);
        std::memcpy(storage.data() + 1, &size, sizeof(size));
        auto expected = storage;
        const auto copied = std::min<std::uint64_t>(size, sizeof(TInfo)) - sizeof(size);
        std::memcpy(expected.data() + 1 + sizeof(size), reinterpret_cast<const std::uint8_t*>(&typed) + sizeof(size), copied);
        auto second = storage;
        const auto secondBefore = second;
        check(sceVdecswGetPictureInfo(&output, storage.data() + 1, second.data()) == 0, "generic picture info query failed");
        check(storage == expected && second == secondBefore, "generic picture info bytes, size or guards differ");
    }
    for (std::uint64_t size = 0; size < sizeof(size); ++size) {
        auto tooSmall = typed;
        tooSmall.thisSize = size;
        const auto before = tooSmall;
        check(throws([&] { sceVdecswGetPictureInfo(&output, &tooSmall, nullptr); }), "generic picture info accepted an undersized size field");
        check(std::memcmp(&tooSmall, &before, sizeof(tooSmall)) == 0, "an invalid generic query changed its output");
    }
    auto second = typed;
    const auto secondBefore = second;
    check(sceVdecswGetPictureInfo(&output, nullptr, &second) == 0, "generic picture info rejected a null first output");
    check(std::memcmp(&second, &secondBefore, sizeof(second)) == 0, "generic picture info wrote a nonexistent second picture");
    auto shorter = output;
    shorter.thisSize = sizeof(OutputInfo) - 8;
    auto actual = typed;
    check(sceVdecswGetPictureInfo(&shorter, &actual, nullptr) == 0 && std::memcmp(&actual, &typed, sizeof(actual)) == 0, "generic picture info rejected the shorter output descriptor");
    auto doubled = output;
    doubled.pictureCount = 2;
    auto doubledFirst = typed;
    const auto doubledBefore = doubledFirst;
    auto doubledSecond = typed;
    check(throws([&] { sceVdecswGetPictureInfo(&doubled, &doubledFirst, &doubledSecond); }) && std::memcmp(&doubledFirst, &doubledBefore, sizeof(doubledFirst)) == 0 && std::memcmp(&doubledSecond, &doubledBefore, sizeof(doubledSecond)) == 0, "generic picture info accepted two pictures");
}

void testGenericPictureInfoValidation() {
    OutputInfo output{sizeof(OutputInfo)};
    std::array<std::uint64_t, 8> first;
    first.fill(0xccccccccccccccccull);
    const auto before = first;
    auto second = first;
    check(throws([&] { sceVdecswGetPictureInfo(nullptr, first.data(), second.data()); }), "generic picture info accepted a null output descriptor");
    check(first == before && second == before, "a null descriptor changed picture info");
    check(sceVdecswGetPictureInfo(&output, first.data(), second.data()) == 0 && first == before && second == before, "an empty output changed picture info");
    check(sceVdecswGetPictureInfo(&output, nullptr, nullptr) == 0, "an empty output required picture-info pointers");
    for (const auto size : {0ull, 0x28ull, 0x31ull, 0x40ull, 0x100000038ull}) {
        output.thisSize = size;
        check(throws([&] { sceVdecswGetPictureInfo(&output, first.data(), second.data()); }) && first == before && second == before, "generic picture info accepted an invalid descriptor size");
    }
    output.thisSize = sizeof(OutputInfo);
    first[0] = sizeof(first);
    const auto firstBefore = first;
    output.pictureCount = 1;
    output.frameBuffer = first.data();
    check(throws([&] { sceVdecswGetPictureInfo(&output, first.data(), nullptr); }) && first == firstBefore, "generic picture info accepted a foreign frame buffer");
    output.frameBuffer = nullptr;
    check(throws([&] { sceVdecswGetPictureInfo(&output, first.data(), nullptr); }) && first == firstBefore, "generic picture info accepted a null frame buffer");
}

void testDeliveredPictureInfoValidation() {
    OutputInfo output{sizeof(OutputInfo)};
    AvcPictureInfo avc{sizeof(AvcPictureInfo)};
    HevcPictureInfo hevc{sizeof(HevcPictureInfo)};
    check(throws([&] { sceVdecswGetAvcPictureInfo(nullptr, &avc, nullptr); }), "AVC picture info accepted a null output descriptor");
    check(throws([&] { sceVdecswGetAvcPictureInfo(&output, nullptr, nullptr); }), "AVC picture info accepted a null info pointer");
    check(throws([&] { sceVdecswGetHevcPictureInfo(nullptr, &hevc); }), "HEVC picture info accepted a null output descriptor");
    check(throws([&] { sceVdecswGetHevcPictureInfo(&output, nullptr); }), "HEVC picture info accepted a null info pointer");

    for (const auto size : {std::size_t{0}, sizeof(std::uint64_t) - 1}) {
        avc.thisSize = size;
        check(throws([&] { sceVdecswGetAvcPictureInfo(&output, &avc, nullptr); }), "AVC picture info accepted an undersized info struct");
        hevc.thisSize = size;
        check(throws([&] { sceVdecswGetHevcPictureInfo(&output, &hevc); }), "HEVC picture info accepted an undersized info struct");
    }

    avc.thisSize = sizeof(AvcPictureInfo);
    hevc.thisSize = sizeof(HevcPictureInfo);
    output.pictureCount = 0;
    check(sceVdecswGetAvcPictureInfo(&output, &avc, nullptr) == 0, "empty output AVC picture info failed");
    check(sceVdecswGetHevcPictureInfo(&output, &hevc) == 0, "empty output HEVC picture info failed");

    output.pictureCount = 2;
    check(throws([&] { sceVdecswGetAvcPictureInfo(&output, &avc, nullptr); }), "AVC picture info accepted more than one picture");
    check(throws([&] { sceVdecswGetHevcPictureInfo(&output, &hevc); }), "HEVC picture info accepted more than one picture");

    output.pictureCount = 1;
    int dummy = 0;
    output.frameBuffer = &dummy;
    check(throws([&] { sceVdecswGetAvcPictureInfo(&output, &avc, nullptr); }), "AVC picture info accepted foreign frame buffer");
    check(throws([&] { sceVdecswGetHevcPictureInfo(&output, &hevc); }), "HEVC picture info accepted foreign frame buffer");
}

void testGenericPictureInfoLifetime() {
    OutputInfo output{sizeof(OutputInfo)};
    std::vector<std::uint8_t> buffer;
    {
        Session session;
        buffer.resize(session.memory.maxFrameBufferSize);
        const auto units = accessUnits(false);
        for (std::uint64_t iteration = 0; iteration < 2; ++iteration) {
            const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[0].data(), units[0].size(), 1000 + iteration, iteration, 0xa0 + iteration};
            check(sceVdecswSetDecodeInput(session.decoder, &input) == 0, "generic lifetime input failed");
            InputResult consumed{sizeof(InputResult)};
            check(sceVdecswSyncDecodeInput(session.decoder, &consumed) == 0, "generic lifetime input was not consumed");
            const FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size()};
            check(sceVdecswSetDecodeOutput(session.decoder, &frame) == 0, "generic lifetime buffer failed");
            check(sceVdecswFinalizeDecodeSequence(session.decoder) == 0, "generic lifetime finalize failed");
            check(sceVdecswSyncDecodeOutput(session.decoder, &output) == 0 && output.isValid, "generic lifetime picture missing");
            AvcPictureInfo info{sizeof(AvcPictureInfo)};
            check(sceVdecswGetPictureInfo(&output, &info, nullptr) == 0 && info.ptsData == input.ptsData && info.dtsData == iteration && info.attachedData == input.attachedData, "generic picture info retained stale timestamps");
            if (iteration == 0) {
                check(sceVdecswResetDecoder(session.decoder) == 0, "generic lifetime reset failed");
                const auto before = info;
                check(throws([&] { sceVdecswGetPictureInfo(&output, &info, nullptr); }) && std::memcmp(&info, &before, sizeof(info)) == 0, "generic AVC picture info survived a decoder reset");
            }
        }
    }
    AvcPictureInfo info{sizeof(AvcPictureInfo)};
    const auto before = info;
    check(throws([&] { sceVdecswGetPictureInfo(&output, &info, nullptr); }) && std::memcmp(&info, &before, sizeof(info)) == 0, "generic picture info survived decoder destruction");
}

void testPictureInfoOfReusedFrameBuffer() {
    Session first;
    Session second;
    std::vector<std::uint8_t> buffer(std::max(first.memory.maxFrameBufferSize, second.memory.maxFrameBufferSize));
    const auto units = accessUnits(false);
    const auto decodeInto = [&](const Session& session, std::uint64_t pts) {
        const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[0].data(), units[0].size(), pts, pts, pts};
        check(sceVdecswSetDecodeInput(session.decoder, &input) == 0, "shared buffer input failed");
        InputResult consumed{sizeof(InputResult)};
        check(sceVdecswSyncDecodeInput(session.decoder, &consumed) == 0, "shared buffer input was not consumed");
        const FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size()};
        check(sceVdecswSetDecodeOutput(session.decoder, &frame) == 0, "shared buffer was rejected");
        check(sceVdecswFinalizeDecodeSequence(session.decoder) == 0, "shared buffer finalize failed");
        OutputInfo output{sizeof(OutputInfo)};
        check(sceVdecswSyncDecodeOutput(session.decoder, &output) == 0 && output.isValid && output.frameBuffer == buffer.data(), "shared buffer picture missing");
        return output;
    };
    decodeInto(first, 1000);
    const auto output = decodeInto(second, 2000);
    AvcPictureInfo typed{sizeof(AvcPictureInfo)};
    check(sceVdecswGetAvcPictureInfo(&output, &typed, nullptr) == 0 && typed.ptsData == 2000 && typed.dtsData == 2000 && typed.attachedData == 2000, "AVC picture info of a reused frame buffer came from the decoder that wrote it earlier");
    AvcPictureInfo generic{sizeof(AvcPictureInfo)};
    check(sceVdecswGetPictureInfo(&output, &generic, nullptr) == 0 && generic.ptsData == 2000, "generic picture info of a reused frame buffer came from the decoder that wrote it earlier");
    check(sceVdecswResetDecoder(second.decoder) == 0, "shared buffer reset failed");
    check(throws([&] { sceVdecswGetAvcPictureInfo(&output, &typed, nullptr); }), "picture info of a reused frame buffer outlived the reset of its last decoder");
}

void testDecode(const std::vector<std::vector<std::uint8_t>>& units) {
    Session session;
    check(units.size() == PictureHashes.size(), "unexpected access unit count");
    std::array<std::vector<std::uint8_t>, 2> buffers{std::vector<std::uint8_t>(session.memory.maxFrameBufferSize), std::vector<std::uint8_t>(session.memory.maxFrameBufferSize)};
    InputResult result{sizeof(InputResult)};
    check(sceVdecswTrySyncDecodeInput(session.decoder, &result) == InputQueueEmpty && result.decodedAu == nullptr, "an idle decoder did not report an empty input queue");
    std::size_t pictures = 0;
    bool outputSet = false;
    bool ended = false;
    const auto drain = [&] {
        for (;;) {
            if (!outputSet) {
                const FrameBuffer frame{sizeof(FrameBuffer), buffers[pictures % 2].data(), buffers[pictures % 2].size()};
                check(sceVdecswSetDecodeOutput(session.decoder, &frame) == 0, "output buffer was rejected");
                outputSet = true;
            }
            OutputInfo output{sizeof(OutputInfo)};
            const auto status = sceVdecswTrySyncDecodeOutput(session.decoder, &output);
            if (status == OutputPending) return;
            check(status == 0, "output sync failed");
            outputSet = false;
            if (!output.isValid) {
                check(output.isLastFrame && output.pictureCount == 0, "an output without a picture is not the end of the sequence");
                ended = true;
                return;
            }
            check(pictures < PictureHashes.size(), "more pictures than access units");
            check(output.isLastFrame == (pictures + 1 == PictureHashes.size()), "only the last picture of the finalized sequence is marked last");
            check(!output.isErrorFrame && !output.isDiscardedFrame && output.pictureCount == 1 && output.frameWidth == Width && output.frameHeight == CodedHeight && output.frameBuffer == buffers[pictures % 2].data(), "unexpected picture geometry");
            AvcPictureInfo info{sizeof(AvcPictureInfo)};
            check(sceVdecswGetAvcPictureInfo(&output, &info, nullptr) == 0 && info.isValid, "picture info missing");
            checkGenericPictureInfo(output, info);
            const auto unit = DisplayOrderUnits[pictures];
            check(info.ptsData == 1000 + unit && info.dtsData == unit && info.attachedData == 0xa0 + unit && info.profileIdc == 100, "pictures out of display order");
            const auto avc = std::bit_cast<SceVideodec2::AvcPictureInfo>(info);
            check(avc.levelIdc == 10, "AVC level differs from the SPS");
            check(avc.aspectRatioInfoPresentFlag == 1 && avc.aspectRatioIdc == 1 && avc.sarWidth == 1 && avc.sarHeight == 1, "AVC sample aspect ratio differs");
            check(avc.timingInfoPresentFlag == 1 && avc.numUnitsInTick == 1 && avc.timeScale == 60, "AVC timing differs");
            check(avc.auDelimiterPresentFlag == 1 && avc.sequenceParameterSetPresentFlag == (unit == 0) && avc.pictureParameterSetPresentFlag == (unit == 0), "AVC NAL presence differs");
            check(info.idrPictureFlag == (unit == 0 ? 1 : 0), "picture " + std::to_string(pictures) + " IDR flag differs from its nal_unit_type");
            check(info.picWidthInMbsMinus1 == Width / 16 - 1 && info.picHeightInMapUnitsMinus1 == CodedHeight / 16 - 1 && info.frameMbsOnlyFlag == 1 && info.frameCroppingFlag == 1 && info.frameCropLeftOffset == 0 && info.frameCropRightOffset == 0 && info.frameCropTopOffset == 0 && info.frameCropBottomOffset == (CodedHeight - Height) / 2, "picture geometry in the picture info is wrong");
            check(hashNv12(static_cast<const std::uint8_t*>(output.frameBuffer), output.framePitch, output.frameHeight) == PictureHashes[pictures], "picture " + std::to_string(pictures) + " differs from the reference");
            ++pictures;
        }
    };
    std::uint32_t produced = 0;
    for (std::size_t unit = 0; unit < units.size(); ++unit) {
        const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[unit].data(), units[unit].size(), 1000 + unit, unit, 0xa0 + unit};
        check(sceVdecswSetDecodeInput(session.decoder, &input) == 0, "decode input was rejected");
        InputResult consumed{sizeof(InputResult)};
        check(sceVdecswTrySyncDecodeInput(session.decoder, &consumed) == 0 && consumed.decodedAu == units[unit].data(), "an access unit was not consumed");
        produced += consumed.outputFrameCount;
        drain();
    }
    check(pictures < PictureHashes.size(), "the last picture was returned before the sequence was finalized");
    check(sceVdecswFinalizeDecodeSequence(session.decoder) == 0, "finalize failed");
    while (!ended) drain();
    check(pictures == PictureHashes.size(), "missing pictures after finalizing the sequence");
    check(produced <= PictureHashes.size(), "more pictures counted than decoded");
    check(sceVdecswTrySyncDecodeInput(session.decoder, &result) == InputQueueEmpty, "a finalized decoder did not report an empty input queue");
}

void testDecode() {
    testDecode(accessUnits(false));
}

void testDecodeRecoveryPoint() {
    auto units = accessUnits(false);
    constexpr std::array<std::uint8_t, 9> RecoveryPoint{0x00, 0x00, 0x00, 0x01, 0x06, 0x06, 0x01, 0x84, 0x80};
    check((units[1][4] & 0x1fu) == 9 && (units[1][9] & 0x1fu) == 1, "the second access unit is not a delimited non-IDR picture");
    units[1].insert(units[1].begin() + 6, RecoveryPoint.begin(), RecoveryPoint.end());
    testDecode(units);
}

void testHevc() {
    Session session(CodecHevc, 1, 30);
    const auto units = hevcUnits(HevcStream.data(), HevcStream.size());
    check(units.size() == HevcHashes.size(), "unexpected HEVC access unit count");
    std::vector<std::uint8_t> buffer(session.memory.maxFrameBufferSize);
    std::size_t pictures = 0;
    bool ended = false;
    const auto drain = [&] {
        for (;;) {
            const FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size()};
            check(sceVdecswSetDecodeOutput(session.decoder, &frame) == 0, "HEVC output buffer was rejected");
            OutputInfo output{sizeof(OutputInfo)};
            const auto status = sceVdecswTrySyncDecodeOutput(session.decoder, &output);
            if (status == OutputPending) return;
            check(status == 0, "HEVC output sync failed");
            if (!output.isValid) {
                ended = true;
                return;
            }
            check(pictures < HevcHashes.size() && output.codecType == CodecHevc && output.pictureCount == 1 && output.frameWidth == Width && output.frameHeight == Height, "unexpected HEVC picture geometry");
            HevcPictureInfo info{sizeof(HevcPictureInfo)};
            check(sceVdecswGetHevcPictureInfo(&output, &info) == 0 && info.isValid, "HEVC picture info missing");
            checkGenericPictureInfo(output, info);
            const auto unit = HevcDisplayOrderUnits[pictures];
            check(info.ptsData == 1000 + unit && info.dtsData == unit && info.attachedData == 0xa0 + unit, "HEVC pictures out of display order");
            check(info.aspectRatioInfoPresentFlag == 1 && info.aspectRatioIdc == 1 && info.sarWidth == 1 && info.sarHeight == 1, "HEVC sample aspect ratio differs");
            check(info.timingInfoPresentFlag == 1 && info.numUnitsInTick == 1 && info.timeScale == 30, "HEVC timing differs");
            check(info.presentFlags[0] == (unit == 0) && info.presentFlags[1] == (unit == 0) && info.presentFlags[2] == (unit == 0), "HEVC VPS/SPS/PPS presence differs");
            check(info.idrPictureFlag == (pictures == 0 ? 1 : 0) && info.irapPictureFlag == (pictures == 0 ? 1 : 0), "HEVC random access flags differ");
            check(info.generalProfileIdc == 1 && info.generalLevelIdc == 30 && info.bitDepthLumaMinus8 == 0 && info.bitDepthChromaMinus8 == 0, "HEVC profile, level or bit depth differs");
            check(info.picWidthInLumaSamples == Width && info.picHeightInLumaSamples == Height && info.conformanceWindowFlag == 0 && info.frameCroppingFlag == 0, "HEVC picture geometry in the picture info is wrong");
            AvcPictureInfo avc{sizeof(AvcPictureInfo)};
            bool avcThrows = false;
            try {
                sceVdecswGetAvcPictureInfo(&output, &avc, nullptr);

            } catch (const std::exception&) {
                avcThrows = true;
            }
            check(avcThrows, "AVC picture info was returned for an HEVC picture");
            check(hashNv12(buffer.data(), output.framePitch, output.frameHeight) == HevcHashes[pictures], "HEVC picture " + std::to_string(pictures) + " differs from the reference");
            ++pictures;
        }
    };
    for (std::size_t unit = 0; unit < units.size(); ++unit) {
        const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[unit].data(), units[unit].size(), 1000 + unit, unit, 0xa0 + unit};
        check(sceVdecswSetDecodeInput(session.decoder, &input) == 0, "HEVC decode input was rejected");
        InputResult consumed{sizeof(InputResult)};
        check(sceVdecswTrySyncDecodeInput(session.decoder, &consumed) == 0 && consumed.decodedAu == units[unit].data(), "an HEVC access unit was not consumed");
        drain();
    }
    check(sceVdecswFinalizeDecodeSequence(session.decoder) == 0, "HEVC finalize failed");
    while (!ended) drain();
    check(pictures == HevcHashes.size(), "missing HEVC pictures after finalizing the sequence");
}

void testHevcCrop(std::span<const std::uint8_t> stream, std::array<std::uint32_t, 4> offsets) {
    Session session(CodecHevc, 1, 30);
    std::vector<std::uint8_t> buffer(session.memory.maxFrameBufferSize);
    const FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size()};
    check(sceVdecswSetDecodeOutput(session.decoder, &frame) == 0, "cropped HEVC output buffer was rejected");
    const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), stream.data(), stream.size(), 1000, 0, 0xa0};
    check(sceVdecswSetDecodeInput(session.decoder, &input) == 0, "cropped HEVC decode input was rejected");
    InputResult consumed{sizeof(InputResult)};
    check(sceVdecswSyncDecodeInput(session.decoder, &consumed) == 0, "the cropped HEVC access unit was not consumed");
    check(sceVdecswFinalizeDecodeSequence(session.decoder) == 0, "cropped HEVC finalize failed");
    OutputInfo output{sizeof(OutputInfo)};
    check(sceVdecswSyncDecodeOutput(session.decoder, &output) == 0 && output.isValid && output.frameWidth == 64 && output.frameHeight == 40, "unexpected cropped HEVC picture geometry");
    HevcPictureInfo info{sizeof(HevcPictureInfo)};
    check(sceVdecswGetHevcPictureInfo(&output, &info) == 0 && info.isValid, "cropped HEVC picture info missing");
    checkGenericPictureInfo(output, info);
    check(info.picWidthInLumaSamples == 64 && info.picHeightInLumaSamples == 40, "cropped HEVC coded size differs");
    check(info.conformanceWindowFlag == 1 && std::array{info.confWinLeftOffset, info.confWinRightOffset, info.confWinTopOffset, info.confWinBottomOffset} == offsets, "HEVC conformance window differs");
    check(info.frameCroppingFlag == 1 && std::array{info.frameCropLeftOffset, info.frameCropRightOffset, info.frameCropTopOffset, info.frameCropBottomOffset} == offsets, "HEVC frame cropping differs");
}

void testWithoutOutput() {
    Session session;
    const auto units = accessUnits(false);
    const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[0].data(), units[0].size(), 1000, 0, 0xa0};
    check(sceVdecswSetDecodeInput(session.decoder, &input) == 0, "decode input was rejected");
    InputResult result{sizeof(InputResult)};
    check(sceVdecswTrySyncDecodeInput(session.decoder, &result) == 0 && result.decodedAu == units[0].data(), "an input was not decoded before an output buffer was set");
    std::vector<std::uint8_t> buffer(session.memory.maxFrameBufferSize);
    const FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size()};
    check(sceVdecswSetDecodeOutput(session.decoder, &frame) == 0, "output buffer was rejected");
    OutputInfo output{sizeof(OutputInfo)};
    check(sceVdecswTrySyncDecodeOutput(session.decoder, &output) == OutputPending, "the only picture of an open sequence was returned before it was known to be the last");
    check(sceVdecswFinalizeDecodeSequence(session.decoder) == 0, "finalize failed");
    check(sceVdecswTrySyncDecodeOutput(session.decoder, &output) == 0 && output.isValid && output.isLastFrame, "the only picture of a finalized sequence is not marked last");
    check(sceVdecswResetDecoder(session.decoder) == 0, "reset failed");
    check(sceVdecswTrySyncDecodeInput(session.decoder, &result) == InputQueueEmpty, "a reset decoder kept its inputs");
}

void testResetWithPendingOutput() {
    Session session;
    const auto units = accessUnits(false);
    std::vector<std::uint8_t> originalBuffer(session.memory.maxFrameBufferSize, 0xa5);
    const FrameBuffer originalFrame{sizeof(FrameBuffer), originalBuffer.data(), originalBuffer.size()};
    check(sceVdecswSetDecodeOutput(session.decoder, &originalFrame) == 0, "the original output buffer was rejected");
    const SceVideodec2::InputData originalInput{sizeof(SceVideodec2::InputData), units[0].data(), units[0].size(), 1000, 0, 0xa0};
    check(sceVdecswSetDecodeInput(session.decoder, &originalInput) == 0, "the original input was rejected");
    OutputInfo output{sizeof(OutputInfo)};
    check(sceVdecswTrySyncDecodeOutput(session.decoder, &output) == OutputPending,
          "the only picture of an open sequence was not left pending");

    check(sceVdecswResetDecoder(session.decoder) == 0, "reset with a pending output failed");
    check(std::all_of(originalBuffer.begin(), originalBuffer.end(), [](std::uint8_t byte) { return byte == 0xa5; }),
          "reset wrote to the discarded output buffer");
    InputResult consumed{sizeof(InputResult)};
    check(sceVdecswTrySyncDecodeInput(session.decoder, &consumed) == InputQueueEmpty && consumed.decodedAu == nullptr,
          "reset retained the unread input completion");

    std::vector<std::uint8_t> nextBuffer(session.memory.maxFrameBufferSize, 0x5a);
    const FrameBuffer nextFrame{sizeof(FrameBuffer), nextBuffer.data(), nextBuffer.size()};
    check(sceVdecswSetDecodeOutput(session.decoder, &nextFrame) == 0, "the next output buffer was rejected");
    const SceVideodec2::InputData nextInput{sizeof(SceVideodec2::InputData), units[0].data(), units[0].size(), 2025, 17, 0xb7};
    check(sceVdecswSetDecodeInput(session.decoder, &nextInput) == 0, "the next sequence input was rejected");
    consumed = {sizeof(InputResult)};
    check(sceVdecswTrySyncDecodeInput(session.decoder, &consumed) == 0 && consumed.decodedAu == units[0].data(),
          "the next sequence input was not consumed");
    check(sceVdecswFinalizeDecodeSequence(session.decoder) == 0, "the next sequence finalize failed");
    output = {sizeof(OutputInfo)};
    check(sceVdecswTrySyncDecodeOutput(session.decoder, &output) == 0 && output.isValid && output.isLastFrame &&
              output.frameBuffer == nextBuffer.data(),
          "the next sequence did not deliver its frame to the new output buffer");
    AvcPictureInfo info{sizeof(AvcPictureInfo)};
    check(sceVdecswGetAvcPictureInfo(&output, &info, nullptr) == 0 && info.ptsData == nextInput.ptsData &&
              info.dtsData == nextInput.dtsData && info.attachedData == nextInput.attachedData,
          "the next sequence returned stale frame timestamps");
}

template <typename T>
T* unmapped() {
    return reinterpret_cast<T*>(static_cast<std::uintptr_t>(0x10));
}

void testUnmappedSyncAndPictureInfo() {
    Session session;
    const auto units = accessUnits(false);
    const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[0].data(), units[0].size(), 1000, 0, 0xa0};
    check(sceVdecswSetDecodeInput(session.decoder, &input) == 0, "decode input was rejected");
    errno = 71;
    check(throws([&] { sceVdecswTrySyncDecodeInput(session.decoder, unmapped<InputResult>()); }) && errno == 71, "an unmapped input result did not throw without changing errno");
    InputResult result{sizeof(InputResult)};
    check(sceVdecswTrySyncDecodeInput(session.decoder, &result) == 0 && result.decodedAu == units[0].data(), "an unmapped input result lost the consumed access unit");
    std::vector<std::uint8_t> buffer(session.memory.maxFrameBufferSize);
    const FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size()};
    check(sceVdecswSetDecodeOutput(session.decoder, &frame) == 0, "output buffer was rejected");
    check(sceVdecswFinalizeDecodeSequence(session.decoder) == 0, "finalize failed");
    errno = 71;
    check(throws([&] { sceVdecswTrySyncDecodeOutput(session.decoder, unmapped<OutputInfo>()); }) && errno == 71, "an unmapped output info did not throw without changing errno");
    OutputInfo output{sizeof(OutputInfo)};
    check(sceVdecswTrySyncDecodeOutput(session.decoder, &output) == 0 && output.isValid && output.isLastFrame, "an unmapped output info lost the decoded picture");

    AvcPictureInfo avc{sizeof(AvcPictureInfo)};
    std::array<std::uint64_t, 16> generic{};
    generic[0] = sizeof(generic);
    SceVideodec2::Vp9PictureInfo vp9{sizeof(SceVideodec2::Vp9PictureInfo)};
    errno = 71;
    check(throws([&] { sceVdecswGetAvcPictureInfo(unmapped<const OutputInfo>(), &avc, nullptr); }), "AVC picture info accepted an unmapped output descriptor");
    check(throws([&] { sceVdecswGetAvcPictureInfo(&output, unmapped<AvcPictureInfo>(), nullptr); }), "AVC picture info accepted an unmapped info pointer");
    check(throws([&] { sceVdecswGetHevcPictureInfo(&output, unmapped<HevcPictureInfo>()); }), "HEVC picture info accepted an unmapped info pointer");
    check(throws([&] { sceVdecswGetPictureInfo(unmapped<const OutputInfo>(), generic.data(), nullptr); }), "generic picture info accepted an unmapped output descriptor");
    check(throws([&] { sceVdecswGetPictureInfo(&output, unmapped<void>(), nullptr); }), "generic picture info accepted an unmapped info pointer");
    check(throws([&] { sceVdecswGetVp9PictureInfo(unmapped<const OutputInfo>(), &vp9); }), "VP9 picture info accepted an unmapped output descriptor");
    check(throws([&] { sceVdecswGetVp9PictureInfo(&output, unmapped<SceVideodec2::Vp9PictureInfo>()); }), "VP9 picture info accepted an unmapped info pointer");
    check(errno == 71, "unmapped picture info pointers changed errno");
    check(sceVdecswGetAvcPictureInfo(&output, &avc, nullptr) == 0 && avc.isValid, "picture info was lost after the unmapped queries");
}

void testUnwritableFrameBuffer() {
    Session session;
    const auto units = accessUnits(false);
    const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[0].data(), units[0].size(), 1000, 0, 0xa0};
    check(sceVdecswSetDecodeInput(session.decoder, &input) == 0, "decode input was rejected");
    const FrameBuffer frame{sizeof(FrameBuffer), unmapped<void>(), session.memory.maxFrameBufferSize};
    check(sceVdecswSetDecodeOutput(session.decoder, &frame) == 0, "an unmapped output buffer was rejected when queued");
    check(sceVdecswFinalizeDecodeSequence(session.decoder) == 0, "finalize failed");
    OutputInfo output{sizeof(OutputInfo)};
    errno = 71;
    check(throws([&] { sceVdecswTrySyncDecodeOutput(session.decoder, &output); }) && errno == 71, "an unmapped frame buffer did not throw without changing errno");
    check(!output.isValid, "an unmapped frame buffer reported a valid picture");
}

void testRejectedUnitDoesNotBlockQueue() {
    Session session;
    const auto units = accessUnits(false);
    const std::array<std::uint8_t, 4> rejected{0x12, 0x34, 0x56, 0x78};
    const SceVideodec2::InputData bad{sizeof(SceVideodec2::InputData), rejected.data(), rejected.size(), 1, 0, 0};
    check(throws([&] { sceVdecswSetDecodeInput(session.decoder, &bad); }), "a unit that is neither Annex-B nor length-prefixed was accepted");
    InputResult result{sizeof(InputResult)};
    check(sceVdecswTrySyncDecodeInput(session.decoder, &result) == 0 && result.decodedAu == rejected.data() && result.outputFrameCount == 0, "a rejected unit stayed queued");
    check(sceVdecswTrySyncDecodeInput(session.decoder, &result) == InputQueueEmpty, "a rejected unit left the queue blocked");
    const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[0].data(), units[0].size(), 1000, 0, 0xa0};
    check(sceVdecswSetDecodeInput(session.decoder, &input) == 0, "decode input after a rejected unit was refused");
    check(sceVdecswTrySyncDecodeInput(session.decoder, &result) == 0 && result.decodedAu == units[0].data(), "a valid unit after a rejected one was not decoded");
}

void testOversizedUnitIsRejectedBeforeCopy() {
    Session session;
    const std::array<std::uint8_t, 4> small{0x00, 0x00, 0x00, 0x01};
    const SceVideodec2::InputData oversized{sizeof(SceVideodec2::InputData), small.data(), std::uint64_t{std::numeric_limits<int>::max()} + 1, 1, 0, 0};
    check(throws([&] { sceVdecswSetDecodeInput(session.decoder, &oversized); }), "an access unit larger than int was accepted");
    InputResult result{sizeof(InputResult)};
    check(sceVdecswTrySyncDecodeInput(session.decoder, &result) == InputQueueEmpty, "an oversized access unit was queued");
}

void testSyncWrappers() {
    Session session;
    InputResult idle{sizeof(InputResult)};
    check(sceVdecswSyncDecodeInput(session.decoder, &idle) == InputQueueEmpty, "sync input on an idle decoder did not report an empty queue");
    const auto units = accessUnits(false);
    const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[0].data(), units[0].size(), 1000, 0, 0xa0};
    check(sceVdecswSetDecodeInput(session.decoder, &input) == 0, "decode input was rejected");
    InputResult result{sizeof(InputResult)};
    check(sceVdecswSyncDecodeInput(session.decoder, &result) == 0 && result.decodedAu == units[0].data(), "sync input did not consume the access unit");
    std::vector<std::uint8_t> buffer(session.memory.maxFrameBufferSize);
    const FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size()};
    check(sceVdecswSetDecodeOutput(session.decoder, &frame) == 0, "output buffer was rejected");
    check(sceVdecswFinalizeDecodeSequence(session.decoder) == 0, "finalize failed");
    OutputInfo output{sizeof(OutputInfo)};
    check(sceVdecswSyncDecodeOutput(session.decoder, &output) == 0 && output.isValid && output.isLastFrame, "sync output did not return the finalized picture");
    HevcPictureInfo hevc{sizeof(HevcPictureInfo)};
    bool hevcThrows = false;
    try {
        sceVdecswGetHevcPictureInfo(&output, &hevc);

    } catch (const std::exception&) {
        hevcThrows = true;
    }
    check(hevcThrows, "HEVC picture info was returned for an H.264 picture");
}

struct Vp9Session {
    std::uint64_t queue = 0;
    std::uint64_t decoder = 0;
    SceVideodec2::DecoderMemoryInfo memory{sizeof(SceVideodec2::DecoderMemoryInfo)};

    Vp9Session() {
        SceVideodec2::ComputeMemoryInfo compute{sizeof(SceVideodec2::ComputeMemoryInfo)};
        check(sceVdecswQueryComputeMemoryInfo(&compute) == 0 && compute.cpuGpuMemorySize != 0, "compute memory query failed");
        const SceVideodec2::ComputeConfigInfo computeConfig{sizeof(SceVideodec2::ComputeConfigInfo), 3, 3, true};
        check(sceVdecswAllocateComputeQueue(&computeConfig, &compute, &queue) == 0, "compute queue allocation failed");
        SceVdecsw::DecoderConfigInfo config{{sizeof(SceVdecsw::DecoderConfigInfo), 1, CodecVp9, 0, 0, static_cast<std::int32_t>(Width), static_cast<std::int32_t>(Height), 4, 3}, queue, 0x3f, 0, true, {}};
        check(sceVdecswQueryDecoderMemoryInfo(&config, &memory) == 0 && memory.maxFrameBufferSize != 0, "VP9 decoder memory query failed");
        check(sceVdecswCreateDecoder(&config, &memory, &decoder) == 0, "VP9 decoder creation failed");
    }

    ~Vp9Session() {
        sceVdecswDeleteDecoder(decoder);
        sceVdecswReleaseComputeQueue(queue);

    }
};

SceVideodec2::Vp9PictureInfo sentinelVp9Info(std::uint64_t size = sizeof(SceVideodec2::Vp9PictureInfo)) {
    SceVideodec2::Vp9PictureInfo info;
    std::memset(&info, 0xcc, sizeof(info));
    info.thisSize = size;
    return info;
}

bool sameBytes(const SceVideodec2::Vp9PictureInfo& left, const SceVideodec2::Vp9PictureInfo& right) {
    return std::memcmp(&left, &right, sizeof(SceVideodec2::Vp9PictureInfo)) == 0;
}

void checkVp9Info(const SceVideodec2::Vp9PictureInfo& info, std::size_t picture) {
    const std::string name = "VP9 picture " + std::to_string(picture);
    check(info.thisSize == sizeof(SceVideodec2::Vp9PictureInfo) && info.isValid, name + " has no picture info");
    check(info.ptsData == 1000 + picture && info.dtsData == picture && info.attachedData == 0xa0 + picture, name + " timestamps differ");
    check(info.profile == 0 && info.bitDepth == 8 && info.colorRange == 0 && info.colorSpace == 0 && info.numFrames == 1 && info.intraOnly == 0, name + " coded header fields differ");
    check(info.keyFrameFlag == (picture == 0 ? 1u : 0u), name + " key frame flag differs");
    check(info.frameWidth == Width && info.frameHeight == Height && info.renderWidth == Width && info.renderHeight == Height, name + " dimensions differ");
}

void testVp9PictureInfo() {
    Vp9Session session;
    const auto units = ivfFrames();
    check(units.size() == Vp9Hashes.size(), "unexpected VP9 access unit count");
    std::array<std::vector<std::uint8_t>, Vp9Hashes.size()> buffers;
    for (auto& buffer : buffers) buffer.resize(session.memory.maxFrameBufferSize);
    std::array<OutputInfo, Vp9Hashes.size()> outputs{};
    std::size_t pictures = 0;
    bool outputSet = false;
    bool ended = false;
    const auto drain = [&] {
        for (;;) {
            auto& target = buffers[pictures % buffers.size()];
            if (!outputSet) {
                const FrameBuffer frame{sizeof(FrameBuffer), target.data(), target.size()};
                check(sceVdecswSetDecodeOutput(session.decoder, &frame) == 0, "VP9 output buffer was rejected");
                outputSet = true;
            }
            OutputInfo output{sizeof(OutputInfo)};
            const auto status = sceVdecswTrySyncDecodeOutput(session.decoder, &output);
            if (status == OutputPending) return;
            check(status == 0, "VP9 output sync failed");
            outputSet = false;
            if (!output.isValid) {
                ended = true;
                return;
            }
            check(pictures < Vp9Hashes.size(), "more VP9 pictures than access units");
            check(output.codecType == CodecVp9 && output.pictureCount == 1 && output.frameWidth == Width && output.frameHeight == Height && output.frameBuffer == target.data(), "unexpected VP9 picture geometry");
            auto info = sentinelVp9Info();
            check(sceVdecswGetVp9PictureInfo(&output, &info) == 0, "VP9 picture info query failed");
            checkGenericPictureInfo(output, info);
            checkVp9Info(info, pictures);
            check(hashNv12(target.data(), output.framePitch, output.frameHeight) == Vp9Hashes[pictures], "VP9 picture " + std::to_string(pictures) + " differs from the reference");
            outputs[pictures] = output;
            ++pictures;
        }
    };
    for (std::size_t unit = 0; unit < units.size(); ++unit) {
        const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[unit].data(), units[unit].size(), 1000 + unit, unit, 0xa0 + unit};
        check(sceVdecswSetDecodeInput(session.decoder, &input) == 0, "VP9 decode input was rejected");
        InputResult consumed{sizeof(InputResult)};
        check(sceVdecswTrySyncDecodeInput(session.decoder, &consumed) == 0 && consumed.decodedAu == units[unit].data(), "a VP9 access unit was not consumed");
        drain();
    }
    check(sceVdecswFinalizeDecodeSequence(session.decoder) == 0, "VP9 finalize failed");
    while (!ended) drain();
    check(pictures == Vp9Hashes.size(), "missing VP9 pictures after finalizing the sequence");

    for (std::size_t picture = 0; picture < outputs.size(); ++picture) {
        auto info = sentinelVp9Info();
        check(sceVdecswGetVp9PictureInfo(&outputs[picture], &info) == 0, "VP9 picture info of an earlier picture was lost");
        checkVp9Info(info, picture);
        checkGenericPictureInfo(outputs[picture], info);
    }

    const auto unchanged = sentinelVp9Info();
    auto info = unchanged;
    check(throws([&] { sceVdecswGetVp9PictureInfo(nullptr, &info); }) && sameBytes(info, unchanged), "a null output info was accepted");
    check(throws([&] { sceVdecswGetVp9PictureInfo(&outputs[0], nullptr); }), "a null VP9 picture info was accepted");
    auto tooSmall = sentinelVp9Info(7);
    const auto tooSmallBefore = tooSmall;
    check(throws([&] { sceVdecswGetVp9PictureInfo(&outputs[0], &tooSmall); }) && sameBytes(tooSmall, tooSmallBefore), "a VP9 picture info smaller than its size field was accepted");
    auto doubled = outputs[0];
    doubled.pictureCount = 2;
    check(throws([&] { sceVdecswGetVp9PictureInfo(&doubled, &info); }) && sameBytes(info, unchanged), "an output with two pictures was accepted");
    auto empty = outputs[0];
    empty.pictureCount = 0;
    check(sceVdecswGetVp9PictureInfo(&empty, &info) == 0 && sameBytes(info, unchanged), "an output without a picture wrote a VP9 picture info");
    std::uint8_t foreign = 0;
    auto unknown = outputs[0];
    unknown.frameBuffer = &foreign;
    check(throws([&] { sceVdecswGetVp9PictureInfo(&unknown, &info); }) && sameBytes(info, unchanged), "a frame buffer no decoder returned was accepted");
    unknown.frameBuffer = nullptr;
    check(throws([&] { sceVdecswGetVp9PictureInfo(&unknown, &info); }) && sameBytes(info, unchanged), "a null frame buffer was accepted");

    const auto head = offsetof(SceVideodec2::Vp9PictureInfo, profile);
    auto partial = sentinelVp9Info(head);
    check(sceVdecswGetVp9PictureInfo(&outputs[2], &partial) == 0, "a VP9 picture info with a short size field was rejected");
    check(partial.thisSize == head && partial.isValid && partial.ptsData == 1002 && partial.dtsData == 2 && partial.attachedData == 0xa2, "the leading VP9 picture info fields were not written");
    check(partial.profile == unchanged.profile && partial.frameWidth == unchanged.frameWidth && partial.renderHeight == unchanged.renderHeight, "a VP9 picture info with a short size field was written beyond it");

    struct Oversized {
        SceVideodec2::Vp9PictureInfo info;
        std::uint8_t tail[64];
    } oversized;
    std::memset(&oversized, 0xcc, sizeof(oversized));
    oversized.info.thisSize = sizeof(Oversized);
    check(sceVdecswGetVp9PictureInfo(&outputs[3], &oversized.info) == 0, "a VP9 picture info with a long size field was rejected");
    check(oversized.info.thisSize == sizeof(Oversized), "a long VP9 picture info size field was changed");
    oversized.info.thisSize = sizeof(SceVideodec2::Vp9PictureInfo);
    checkVp9Info(oversized.info, 3);
    for (const auto byte : oversized.tail) check(byte == 0xcc, "a VP9 picture info with a long size field was written beyond the structure");

    AvcPictureInfo avc{sizeof(AvcPictureInfo)};
    check(throws([&] { sceVdecswGetAvcPictureInfo(&outputs[0], &avc, nullptr); }), "AVC picture info was returned for a VP9 picture");

    check(sceVdecswResetDecoder(session.decoder) == 0, "VP9 reset failed");
    check(throws([&] { sceVdecswGetVp9PictureInfo(&outputs[0], &info); }) && sameBytes(info, unchanged), "VP9 picture info survived a decoder reset");
    check(throws([&] { sceVdecswGetPictureInfo(&outputs[0], &info, nullptr); }) && sameBytes(info, unchanged), "generic picture info survived a decoder reset");
}

void testVp9PictureInfoOfAvcPicture() {
    Session session;
    const auto units = accessUnits(false);
    const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[0].data(), units[0].size(), 1000, 0, 0xa0};
    check(sceVdecswSetDecodeInput(session.decoder, &input) == 0, "decode input was rejected");
    InputResult result{sizeof(InputResult)};
    check(sceVdecswSyncDecodeInput(session.decoder, &result) == 0, "the access unit was not consumed");
    std::vector<std::uint8_t> buffer(session.memory.maxFrameBufferSize);
    const FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size()};
    check(sceVdecswSetDecodeOutput(session.decoder, &frame) == 0, "output buffer was rejected");
    check(sceVdecswFinalizeDecodeSequence(session.decoder) == 0, "finalize failed");
    OutputInfo output{sizeof(OutputInfo)};
    check(sceVdecswSyncDecodeOutput(session.decoder, &output) == 0 && output.isValid && output.pictureCount == 1, "sync output did not return the finalized picture");
    const auto unchanged = sentinelVp9Info();
    auto info = unchanged;
    check(throws([&] { sceVdecswGetVp9PictureInfo(&output, &info); }) && sameBytes(info, unchanged), "VP9 picture info was returned for an H.264 picture");
}

}

void testHevcMain10() {
    Session session(CodecHevc, 2, 30);
    std::vector<std::uint8_t> buffer(session.memory.maxFrameBufferSize);
    const FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size()};
    check(sceVdecswSetDecodeOutput(session.decoder, &frame) == 0, "Main 10 HEVC output buffer was rejected");
    const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), HevcMain10Stream.data(), HevcMain10Stream.size(), 1000, 0, 0xa0};
    check(sceVdecswSetDecodeInput(session.decoder, &input) == 0, "Main 10 HEVC decode input was rejected");
    InputResult consumed{sizeof(InputResult)};
    check(sceVdecswSyncDecodeInput(session.decoder, &consumed) == 0, "the Main 10 HEVC access unit was not consumed");
    check(sceVdecswFinalizeDecodeSequence(session.decoder) == 0, "Main 10 HEVC finalize failed");
    OutputInfo output{sizeof(OutputInfo)};
    check(sceVdecswSyncDecodeOutput(session.decoder, &output) == 0 && output.isValid, "the Main 10 HEVC picture was not output");
    HevcPictureInfo info{sizeof(HevcPictureInfo)};
    check(sceVdecswGetHevcPictureInfo(&output, &info) == 0 && info.isValid, "Main 10 HEVC picture info missing");
    checkGenericPictureInfo(output, info);
    check(info.generalProfileIdc == 2 && info.bitDepthLumaMinus8 == 2 && info.bitDepthChromaMinus8 == 2, "Main 10 HEVC profile or bit depth differs");
}


struct SliceInputTest {
    std::uint64_t thisSize;
    const std::uint8_t* auData;
    std::uint64_t auSize;
    std::uint64_t ptsData;
    std::uint64_t dtsData;
    std::uint64_t attachedData;
    std::uint32_t field30;
    std::uint32_t field34;
    std::uint8_t field38;
    std::uint8_t reserved39;
    std::uint8_t reserved3a;
    std::uint8_t reserved3b;
    std::uint32_t reserved3c;
};

static_assert(sizeof(SliceInputTest) == 0x40);

struct SliceSyncResultTest {
    std::uint64_t thisSize;
    std::uint32_t field08;
    std::uint32_t field0c;
    void* field10;
};

static_assert(sizeof(SliceSyncResultTest) == 0x18);

void testVideodec2SliceValidation() {
    constexpr int ErrStructureSize = static_cast<int>(0x811D0101u);
    constexpr int ErrArgumentPointer = static_cast<int>(0x811D0102u);
    constexpr int ErrDecoderHandle = static_cast<int>(0x811D0103u);
    constexpr int ErrFrameBufferSize = static_cast<int>(0x811D0106u);
    constexpr int ErrFrameBufferPointer = static_cast<int>(0x811D0107u);
    constexpr int ErrFrameBufferAlignment = static_cast<int>(0x811D0108u);
    constexpr int ErrSliceInput = static_cast<int>(0x811D01E0u);

    const auto* unmapped = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(0x10));

    errno = 71;
    check(sceVideodec2DecodeFirstSlice(0, nullptr, nullptr) == ErrDecoderHandle && errno == 71, "DecodeFirstSlice accepted zero decoder");
    check(sceVideodec2DecodeFirstSlice(999999ull, nullptr, nullptr) == ErrDecoderHandle && errno == 71, "DecodeFirstSlice accepted unknown decoder");
    check(sceVideodec2DecodeNextSlice(0, nullptr) == ErrDecoderHandle && errno == 71, "DecodeNextSlice accepted zero decoder");
    check(sceVideodec2DecodeNextSlice(999999ull, nullptr) == ErrDecoderHandle && errno == 71, "DecodeNextSlice accepted unknown decoder");
    check(sceVideodec2SyncAllSlice(0, nullptr, nullptr) == ErrDecoderHandle && errno == 71, "SyncAllSlice accepted zero decoder");
    check(sceVideodec2SyncAllSlice(999999ull, nullptr, nullptr) == ErrDecoderHandle && errno == 71, "SyncAllSlice accepted unknown decoder");

    SceVideodec2::DecoderConfigInfo config{sizeof(SceVideodec2::DecoderConfigInfo), 0, 1, 100, 0, static_cast<std::int32_t>(Width), static_cast<std::int32_t>(Height), 4, 1};
    SceVideodec2::DecoderMemoryInfo memory{sizeof(SceVideodec2::DecoderMemoryInfo)};
    check(sceVideodec2QueryDecoderMemoryInfo_nid_postfix(&config, &memory) == 0, "Videodec2 memory query failed");
    std::uint64_t decoderHandle = 0;
    check(sceVideodec2CreateDecoder_nid_postfix(&config, &memory, &decoderHandle) == 0 && decoderHandle != 0, "Videodec2CreateDecoder failed");

    alignas(256) std::array<std::uint8_t, 512> alignedStorage{};
    const std::array<std::uint8_t, 4> dummyAu{0, 0, 0, 1};
    const SliceInputTest validInput{sizeof(SliceInputTest), dummyAu.data(), dummyAu.size(), 1, 2, 3, 1, 16, 1, 0, 0, 0, 0};
    SceVideodec2::FrameBuffer validFrame{sizeof(SceVideodec2::FrameBuffer), alignedStorage.data(), alignedStorage.size(), false};

    errno = 71;
    check(sceVideodec2DecodeFirstSlice(decoderHandle, nullptr, &validFrame) == ErrArgumentPointer && errno == 71, "DecodeFirstSlice accepted null input");
    check(sceVideodec2DecodeFirstSlice(decoderHandle, unmapped, &validFrame) == ErrArgumentPointer && errno == 71, "DecodeFirstSlice accepted unmapped input");
    check(sceVideodec2DecodeFirstSlice(decoderHandle, &validInput, nullptr) == ErrArgumentPointer, "DecodeFirstSlice accepted null frameBuffer");
    check(sceVideodec2DecodeFirstSlice(decoderHandle, &validInput, reinterpret_cast<SceVideodec2::FrameBuffer*>(static_cast<std::uintptr_t>(0x10))) == ErrArgumentPointer && errno == 71, "DecodeFirstSlice accepted unmapped frameBuffer");

    auto badSizeInput = validInput;
    badSizeInput.thisSize = sizeof(SliceInputTest) - 8;
    check(sceVideodec2DecodeFirstSlice(decoderHandle, &badSizeInput, &validFrame) == ErrStructureSize, "DecodeFirstSlice accepted invalid input size");
    auto badSizeFrame = validFrame;
    badSizeFrame.thisSize = sizeof(SceVideodec2::FrameBuffer) - 8;
    check(sceVideodec2DecodeFirstSlice(decoderHandle, &validInput, &badSizeFrame) == ErrStructureSize, "DecodeFirstSlice accepted invalid frameBuffer size");

    auto badInput = validInput;
    badInput.auData = nullptr;
    check(sceVideodec2DecodeFirstSlice(decoderHandle, &badInput, &validFrame) == ErrSliceInput, "DecodeFirstSlice accepted null auData");
    badInput = validInput;
    badInput.auSize = 0;
    check(sceVideodec2DecodeFirstSlice(decoderHandle, &badInput, &validFrame) == ErrSliceInput, "DecodeFirstSlice accepted zero auSize");
    badInput = validInput;
    badInput.field30 = 0;
    check(sceVideodec2DecodeFirstSlice(decoderHandle, &badInput, &validFrame) == ErrSliceInput, "DecodeFirstSlice accepted zero field30");
    badInput = validInput;
    badInput.field34 = 0;
    check(sceVideodec2DecodeFirstSlice(decoderHandle, &badInput, &validFrame) == ErrSliceInput, "DecodeFirstSlice accepted zero field34");
    badInput = validInput;
    badInput.reserved39 = 1;
    check(sceVideodec2DecodeFirstSlice(decoderHandle, &badInput, &validFrame) == ErrSliceInput, "DecodeFirstSlice accepted non-zero reserved39");
    badInput = validInput;
    badInput.reserved3c = 1;
    check(sceVideodec2DecodeFirstSlice(decoderHandle, &badInput, &validFrame) == ErrSliceInput, "DecodeFirstSlice accepted non-zero reserved3c");

    auto badFrame = validFrame;
    badFrame.frameBuffer = nullptr;
    check(sceVideodec2DecodeFirstSlice(decoderHandle, &validInput, &badFrame) == ErrFrameBufferPointer, "DecodeFirstSlice accepted null frameBuffer pointer");
    badFrame.frameBuffer = alignedStorage.data() + 1;
    check(sceVideodec2DecodeFirstSlice(decoderHandle, &validInput, &badFrame) == ErrFrameBufferAlignment, "DecodeFirstSlice accepted unaligned frameBuffer pointer");
    badFrame = validFrame;
    badFrame.frameBufferSize = 0;
    check(sceVideodec2DecodeFirstSlice(decoderHandle, &validInput, &badFrame) == ErrFrameBufferSize, "DecodeFirstSlice accepted zero frameBufferSize");
    check(throws([&] { sceVideodec2DecodeFirstSlice(decoderHandle, &validInput, &validFrame); }), "DecodeFirstSlice did not reach NotImplemented");

    errno = 71;
    check(sceVideodec2DecodeNextSlice(decoderHandle, nullptr) == ErrArgumentPointer && errno == 71, "DecodeNextSlice accepted null input");
    check(sceVideodec2DecodeNextSlice(decoderHandle, unmapped) == ErrArgumentPointer && errno == 71, "DecodeNextSlice accepted unmapped input");
    check(sceVideodec2DecodeNextSlice(decoderHandle, &badSizeInput) == ErrStructureSize, "DecodeNextSlice accepted invalid input size");
    badInput = validInput;
    badInput.auData = nullptr;
    check(sceVideodec2DecodeNextSlice(decoderHandle, &badInput) == ErrSliceInput, "DecodeNextSlice accepted null auData");
    badInput = validInput;
    badInput.auSize = 0;
    check(sceVideodec2DecodeNextSlice(decoderHandle, &badInput) == ErrSliceInput, "DecodeNextSlice accepted zero auSize");
    badInput = validInput;
    badInput.field30 = 0;
    check(sceVideodec2DecodeNextSlice(decoderHandle, &badInput) == ErrSliceInput, "DecodeNextSlice accepted zero field30");
    badInput = validInput;
    badInput.reserved3a = 1;
    check(sceVideodec2DecodeNextSlice(decoderHandle, &badInput) == ErrSliceInput, "DecodeNextSlice accepted non-zero reserved3a");
    check(throws([&] { sceVideodec2DecodeNextSlice(decoderHandle, &validInput); }), "DecodeNextSlice did not reach NotImplemented");

    SceVideodec2::OutputInfo output;
    const auto rawByteAt = [&](std::size_t offset) {
        std::uint8_t value = 0;
        std::memcpy(&value, reinterpret_cast<const std::uint8_t*>(&output) + offset, sizeof(value));
        return value;
    };
    std::memset(&output, 0xa5, sizeof(output));
    errno = 71;
    check(sceVideodec2SyncAllSlice(decoderHandle, nullptr, nullptr) == ErrArgumentPointer && errno == 71, "SyncAllSlice accepted null output");
    check(sceVideodec2SyncAllSlice(decoderHandle, reinterpret_cast<SceVideodec2::OutputInfo*>(static_cast<std::uintptr_t>(0x10)), nullptr) == ErrArgumentPointer && errno == 71, "SyncAllSlice accepted unmapped output");
    output.thisSize = sizeof(SceVideodec2::OutputInfo) - 8;
    check(sceVideodec2SyncAllSlice(decoderHandle, &output, nullptr) == ErrStructureSize, "SyncAllSlice accepted invalid output size");
    check(rawByteAt(offsetof(SceVideodec2::OutputInfo, isValid)) == 0xa5, "SyncAllSlice cleared isValid when output size was invalid");

    std::memset(&output, 0xa5, sizeof(output));
    output.thisSize = sizeof(SceVideodec2::OutputInfo);
    check(sceVideodec2SyncAllSlice(decoderHandle, &output, nullptr) == ErrArgumentPointer, "SyncAllSlice accepted null syncResult");
    check(rawByteAt(offsetof(SceVideodec2::OutputInfo, isValid)) == 0 && rawByteAt(offsetof(SceVideodec2::OutputInfo, isErrorFrame)) == 0xa5 && static_cast<std::uint8_t>(output.pictureCount) == 0xa5, "SyncAllSlice did not clear only isValid before rejecting null syncResult");

    std::memset(&output, 0xa5, sizeof(output));
    output.thisSize = sizeof(SceVideodec2::OutputInfo);
    SliceSyncResultTest badSync{0x10, 0, 0, nullptr};
    check(sceVideodec2SyncAllSlice(decoderHandle, &output, &badSync) == ErrStructureSize, "SyncAllSlice accepted invalid syncResult size");
    check(rawByteAt(offsetof(SceVideodec2::OutputInfo, isValid)) == 0, "SyncAllSlice did not clear isValid before rejecting syncResult size");

    SliceSyncResultTest validSync{sizeof(SliceSyncResultTest), 0, 0, nullptr};
    output.thisSize = sizeof(SceVideodec2::OutputInfo);
    check(throws([&] { sceVideodec2SyncAllSlice(decoderHandle, &output, &validSync); }), "SyncAllSlice did not reach NotImplemented");

    check(sceVideodec2DeleteDecoder_nid_postfix(decoderHandle) == 0, "Videodec2DeleteDecoder failed");
    check(sceVideodec2DecodeFirstSlice(decoderHandle, &validInput, &validFrame) == ErrDecoderHandle, "DecodeFirstSlice accepted deleted decoder");
    check(sceVideodec2DecodeNextSlice(decoderHandle, &validInput) == ErrDecoderHandle, "DecodeNextSlice accepted deleted decoder");
    check(sceVideodec2SyncAllSlice(decoderHandle, &output, &validSync) == ErrDecoderHandle, "SyncAllSlice accepted deleted decoder");
}

int main() {
    try {
        testGenericPictureInfoValidation();
        testDeliveredPictureInfoValidation();
        testGenericPictureInfoLifetime();
        testPictureInfoOfReusedFrameBuffer();
        testDecode();
        testDecodeRecoveryPoint();
        testHevc();
        testHevcCrop(HevcCroppedStream, {0, 0, 0, 2});
        testHevcCrop(HevcCropped422Stream, {1, 2, 6, 8});
        testHevcCrop(HevcCropped444Stream, {2, 4, 6, 8});
        testHevcMain10();
        testWithoutOutput();
        testResetWithPendingOutput();
        testUnmappedSyncAndPictureInfo();
        testUnwritableFrameBuffer();
        testRejectedUnitDoesNotBlockQueue();
        testOversizedUnitIsRejectedBeforeCopy();
        testSyncWrappers();
        testVp9PictureInfo();
        testVp9PictureInfoOfAvcPicture();
        testVideodec2SliceValidation();
        {
            Session session;
            errno = 71;
            check(throws([&] {
                      std::uint64_t handle = 0;
                      sceVdecswCreateDecoder(nullptr, reinterpret_cast<const SceVideodec2::DecoderMemoryInfo*>(static_cast<std::uintptr_t>(0x10)), &handle);
                  }) && errno == 71,
                  "unreadable memory info must throw without changing errno");
            errno = 71;
            check(throws([&] {
                      sceVdecswSetDecodeInput(session.decoder, reinterpret_cast<const SceVideodec2::InputData*>(static_cast<std::uintptr_t>(0x10)));
                  }) && errno == 71,
                  "unreadable decode input must throw without changing errno");
            const SceVideodec2::InputData badAu{sizeof(SceVideodec2::InputData), reinterpret_cast<const std::uint8_t*>(static_cast<std::uintptr_t>(0x10)), 16, 0, 0, 0};
            errno = 71;
            check(throws([&] { sceVdecswSetDecodeInput(session.decoder, &badAu); }) && errno == 71,
                  "unreadable AU data must throw without changing errno");
            errno = 71;
            check(throws([&] {
                      sceVdecswSetDecodeOutput(session.decoder, reinterpret_cast<const FrameBuffer*>(static_cast<std::uintptr_t>(0x10)));
                  }) && errno == 71,
                  "unreadable decode output must throw without changing errno");
        }
        std::puts("Vdecsw tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
