#include "prx/libSceVideodec2/include/Api.hpp"
#include "prx/libSceVideodec2/include/PictureMetadata.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>
#include "prx/libc/include/General.hpp"
#include "H264Fixture.hpp"
#include "HevcFixture.hpp"
#include "Vp9Fixture.hpp"

using namespace SceVideodec2;

static_assert(sizeof(Vp9PictureInfo) == 88);
static_assert(offsetof(Vp9PictureInfo, colorSpace) == 60);

namespace {

using namespace SceVideodec2;

using namespace H264Fixture;
using namespace HevcFixture;

std::uint32_t expectedPitch = 256;

constexpr std::uint32_t CodecAvc = 1;
constexpr std::uint32_t CodecHevc = 974921;
constexpr std::uint32_t CodecVp9 = 2382845;

constexpr std::array<std::uint8_t, 658> AvcIpppStream{
    0x00, 0x00, 0x00, 0x01, 0x09, 0x10, 0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0xc0, 0x0a, 0xda, 0x11,
    0xec, 0x04, 0x40, 0x00, 0x00, 0x03, 0x00, 0x40, 0x00, 0x00, 0x0f, 0x03, 0xc4, 0x89, 0xa8, 0x00,
    0x00, 0x00, 0x01, 0x68, 0xce, 0x0f, 0x2c, 0x80, 0x00, 0x00, 0x01, 0x65, 0x88, 0x84, 0x09, 0x7f,
    0xe4, 0x5e, 0xd2, 0xf1, 0x40, 0x00, 0x40, 0x07, 0xc5, 0x00, 0x02, 0x50, 0x06, 0x46, 0x28, 0xcd,
    0x0f, 0x80, 0x38, 0x07, 0xff, 0xc0, 0x07, 0xd8, 0x76, 0x33, 0x23, 0x81, 0xce, 0x7d, 0x73, 0x08,
    0x2f, 0xc0, 0xff, 0x1f, 0xc1, 0x61, 0x01, 0x2f, 0xc1, 0x00, 0x01, 0xf0, 0x19, 0x8d, 0x80, 0x38,
    0xd1, 0x0d, 0xcc, 0x7a, 0x99, 0xdf, 0xff, 0xda, 0x00, 0x3d, 0x82, 0x8e, 0xf2, 0x8f, 0x22, 0x18,
    0x94, 0x07, 0x24, 0x94, 0x45, 0x22, 0x44, 0x5c, 0xb8, 0x7f, 0xe1, 0xa2, 0x99, 0xa3, 0xef, 0xe2,
    0x80, 0x01, 0x9f, 0x03, 0x81, 0x0e, 0x01, 0x80, 0x70, 0x00, 0x10, 0x05, 0x00, 0x04, 0x00, 0x02,
    0x00, 0x6e, 0xbf, 0x6f, 0x66, 0xdb, 0x0c, 0x3f, 0x7c, 0x5b, 0xcc, 0xf6, 0x6c, 0xcc, 0x30, 0xe1,
    0x8c, 0x1c, 0x00, 0x04, 0x04, 0x80, 0x00, 0x42, 0x73, 0xfd, 0x1f, 0xfe, 0x20, 0x00, 0x13, 0x00,
    0x01, 0x08, 0xf8, 0x80, 0x00, 0x20, 0x2c, 0x1f, 0x04, 0xbb, 0xf3, 0xc0, 0x23, 0xdd, 0x63, 0x6f,
    0xf9, 0xe1, 0x04, 0x82, 0x53, 0x90, 0x01, 0x89, 0xe5, 0x89, 0x44, 0x5a, 0xf8, 0x39, 0xe0, 0x03,
    0x20, 0x10, 0x50, 0x00, 0x25, 0xf9, 0x8d, 0xe0, 0x04, 0xf3, 0x62, 0xfd, 0x35, 0x7d, 0x77, 0x7e,
    0x0b, 0xe1, 0x4d, 0xfe, 0x85, 0x2b, 0xef, 0xe8, 0xf0, 0x80, 0xa2, 0x80, 0x03, 0x04, 0x00, 0x06,
    0xc0, 0x72, 0x80, 0x02, 0x8c, 0x14, 0xe0, 0x9d, 0xcd, 0xe8, 0x3f, 0xe9, 0xb5, 0x9b, 0x06, 0x4d,
    0x5e, 0x80, 0xa2, 0x1f, 0x06, 0xda, 0xdf, 0x36, 0xfd, 0xa1, 0x0f, 0xfe, 0x08, 0xb0, 0x26, 0x48,
    0xaf, 0x17, 0xe9, 0xc5, 0x9f, 0xbf, 0xba, 0x2e, 0x69, 0xa9, 0xe6, 0x7c, 0xbf, 0x4f, 0xfe, 0xc1,
    0x64, 0x0a, 0xaa, 0x69, 0xda, 0x43, 0xff, 0xf9, 0xfd, 0xfc, 0xff, 0x77, 0xe9, 0x1e, 0x20, 0x18,
    0x30, 0x1f, 0x80, 0x12, 0xe4, 0x51, 0x4d, 0x9b, 0xff, 0x9b, 0x83, 0xa0, 0x01, 0x72, 0xd1, 0x7f,
    0x83, 0xa2, 0xe9, 0x82, 0x73, 0x13, 0xd3, 0x8d, 0x59, 0x95, 0x1f, 0xa6, 0x70, 0x4a, 0xeb, 0xb5,
    0xe0, 0x42, 0x10, 0xc0, 0x02, 0x00, 0x1c, 0x20, 0x00, 0x28, 0x14, 0x68, 0xe0, 0x1a, 0x82, 0xd4,
    0x87, 0x10, 0x00, 0x46, 0x54, 0x41, 0xc1, 0x81, 0x9a, 0x0c, 0x5d, 0xd0, 0x03, 0xd8, 0x0f, 0x52,
    0x07, 0x2c, 0x00, 0x7a, 0x92, 0x12, 0x02, 0xdc, 0x01, 0x67, 0x3a, 0xc1, 0xa4, 0x5a, 0x83, 0x95,
    0xc0, 0x30, 0x02, 0xf8, 0x49, 0xe2, 0x1e, 0x2b, 0xd5, 0x4a, 0x29, 0xa9, 0x6d, 0xf2, 0xc0, 0x7b,
    0x27, 0x2c, 0xb3, 0xde, 0x18, 0x00, 0x11, 0x71, 0xe0, 0x70, 0x02, 0x0c, 0x34, 0x07, 0x06, 0x01,
    0xa2, 0x90, 0x71, 0x40, 0x05, 0x12, 0x98, 0x01, 0x01, 0x63, 0xe2, 0xa8, 0xc0, 0xb8, 0xe0, 0xe0,
    0xf0, 0x06, 0x8a, 0x41, 0xd0, 0x01, 0x59, 0x12, 0x08, 0x30, 0x7d, 0x39, 0x02, 0x1d, 0x5e, 0x01,
    0x80, 0x26, 0x39, 0x0f, 0xc1, 0xef, 0x83, 0xc3, 0xf8, 0x3c, 0x7c, 0x4f, 0x86, 0xdd, 0x50, 0x6d,
    0x69, 0xd0, 0xef, 0xe9, 0x70, 0x35, 0xc4, 0xb3, 0x84, 0x40, 0x00, 0x40, 0x48, 0x00, 0x54, 0x84,
    0x00, 0x0d, 0x51, 0x81, 0xc3, 0x80, 0x3d, 0xd2, 0x1c, 0x20, 0x1c, 0xca, 0xa0, 0x10, 0x1a, 0x46,
    0x38, 0x04, 0x06, 0xd0, 0x75, 0x00, 0x2f, 0x48, 0x1e, 0x80, 0x3f, 0x49, 0x14, 0xc0, 0x3f, 0xc4,
    0x52, 0x01, 0x7e, 0x78, 0x36, 0x19, 0x08, 0x43, 0xf6, 0xc5, 0xc0, 0x01, 0xf8, 0x9f, 0x6e, 0x65,
    0xa4, 0xff, 0xff, 0x86, 0x0e, 0xf8, 0x00, 0x8b, 0xfb, 0xe4, 0xf4, 0x00, 0x57, 0x5c, 0x07, 0x4b,
    0x80, 0x66, 0xe3, 0xd2, 0xcd, 0xa7, 0x03, 0xa0, 0x41, 0x81, 0x20, 0x00, 0x20, 0x24, 0x80, 0x73,
    0x80, 0x0e, 0x52, 0x0e, 0xe5, 0xc0, 0x27, 0xd9, 0x08, 0x9c, 0x6c, 0xa6, 0x58, 0x86, 0xc5, 0xe9,
    0x0e, 0x40, 0x0c, 0xc8, 0x17, 0x5c, 0x50, 0x1a, 0xc1, 0x74, 0x47, 0x9f, 0xf0, 0x81, 0x0d, 0xb0,
    0x00, 0x00, 0x00, 0x01, 0x09, 0x30, 0x00, 0x00, 0x01, 0x41, 0x9a, 0x20, 0x25, 0xde, 0x49, 0xba,
    0xbd, 0x70, 0x47, 0xbd, 0x5a, 0xa0, 0x00, 0x00, 0x00, 0x01, 0x09, 0x30, 0x00, 0x00, 0x01, 0x41,
    0x9a, 0x40, 0x2d, 0xc4, 0xf0, 0x47, 0x55, 0xf7, 0xfa, 0xdf, 0xe0, 0x97, 0xbb, 0xee, 0xad, 0xf0,
    0x43, 0xd5, 0x7b, 0x00, 0x00, 0x00, 0x01, 0x09, 0x30, 0x00, 0x00, 0x01, 0x41, 0x9a, 0x60, 0x35,
    0xc6, 0xc0};

constexpr std::array<std::uint8_t, 38> RichSps{
    0x67, 0x64, 0x00, 0x0a, 0xac, 0xd9, 0x44, 0x7f, 0x97, 0x0d, 0xeb, 0x09, 0x10, 0x09, 0xa5, 0x00, 0x00, 0x03, 0x03,
    0xe9, 0x00, 0x00, 0xea, 0x60, 0xe8, 0x60, 0x07, 0xd0, 0x00, 0x1f, 0x40, 0x3a, 0x5a, 0x03, 0xe2, 0x44, 0xb2, 0xc0};
constexpr std::array<std::uint8_t, 6> RichTimingTails{0x04, 0x32, 0x42, 0x72, 0x81, 0x61};
constexpr std::array<std::uint8_t, 13> IpppInferredSps{0x67, 0x42, 0xc0, 0x0a, 0xda, 0x11, 0xef, 0xfc, 0x00, 0x1c, 0x00, 0x14, 0x02};

void check(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename TAction>
void checkThrows(TAction action) {
    bool threw = false;
    try {
        action();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    check(threw, "expected a decoding exception");
}

template <typename TAction>
bool tryProjection(TAction action) {
    try {
        action();
        return true;
    } catch (const std::runtime_error&) {
        return false;
    }
}

auto avcFields(const AvcPictureInfo& info) {
    return std::tie(info.thisSize, info.isValid, info.ptsData, info.dtsData, info.attachedData, info.idrPictureFlag, info.profileIdc, info.levelIdc, info.picWidthInMbsMinus1, info.picHeightInMapUnitsMinus1,
        info.frameMbsOnlyFlag, info.frameCroppingFlag, info.frameCropLeftOffset, info.frameCropRightOffset, info.frameCropTopOffset, info.frameCropBottomOffset, info.aspectRatioInfoPresentFlag,
        info.aspectRatioIdc, info.sarWidth, info.sarHeight, info.videoSignalTypePresentFlag, info.videoFormat, info.videoFullRangeFlag, info.colourDescriptionPresentFlag, info.colourPrimaries,
        info.transferCharacteristics, info.matrixCoefficients, info.timingInfoPresentFlag, info.numUnitsInTick, info.timeScale, info.fixedFrameRateFlag, info.bitstreamRestrictionFlag,
        info.maxDecFrameBuffering, info.picStructPresentFlag, info.picStruct, info.fieldPicFlag, info.bottomFieldFlag, info.sequenceParameterSetPresentFlag, info.pictureParameterSetPresentFlag,
        info.auDelimiterPresentFlag, info.endOfSequencePresentFlag, info.endOfStreamPresentFlag, info.fillerDataPresentFlag, info.pictureTimingSeiPresentFlag, info.bufferingPeriodSeiPresentFlag,
        info.constraintSet0Flag, info.constraintSet1Flag, info.constraintSet2Flag, info.constraintSet3Flag, info.constraintSet4Flag, info.constraintSet5Flag);
}

AvcPictureInfo streamRecord(std::uint64_t unit) {
    AvcPictureInfo info{sizeof(AvcPictureInfo), true, 1000 + unit, unit, 0xa0 + unit};
    info.idrPictureFlag = unit == 0;
    info.profileIdc = 100;
    info.levelIdc = 10;
    info.picWidthInMbsMinus1 = 3;
    info.picHeightInMapUnitsMinus1 = 2;
    info.frameMbsOnlyFlag = 1;
    info.frameCroppingFlag = 1;
    info.frameCropBottomOffset = 4;
    info.aspectRatioInfoPresentFlag = 1;
    info.aspectRatioIdc = 1;
    info.sarWidth = 1;
    info.sarHeight = 1;
    info.videoFormat = 5;
    info.colourPrimaries = 2;
    info.transferCharacteristics = 2;
    info.matrixCoefficients = 2;
    info.timingInfoPresentFlag = 1;
    info.numUnitsInTick = 1;
    info.timeScale = 60;
    info.bitstreamRestrictionFlag = 1;
    info.maxDecFrameBuffering = 4;
    info.sequenceParameterSetPresentFlag = unit == 0;
    info.pictureParameterSetPresentFlag = unit == 0;
    info.auDelimiterPresentFlag = 1;
    return info;
}

AvcPictureInfo queryAvc(const OutputInfo& output) {
    struct Guarded { AvcPictureInfo info{sizeof(AvcPictureInfo)}; std::uint64_t guard = 0x123456789abcdef0ull; } typed, generic;
    check(sceVideodec2GetAvcPictureInfo_nid_postfix(&output, &typed.info, nullptr) == 0 && typed.guard == 0x123456789abcdef0ull, "AVC picture info failed or crossed its boundary");
    check(sceVideodec2GetPictureInfo_nid_postfix(&output, &generic.info, nullptr) == 0 && generic.guard == 0x123456789abcdef0ull, "generic AVC picture info failed or crossed its boundary");
    check(avcFields(typed.info) == avcFields(generic.info), "generic and typed AVC picture info differ");
    return typed.info;
}

void checkShortAvc(const OutputInfo& output, const AvcPictureInfo& full) {
    constexpr std::uint64_t Size = 0x68;
    alignas(8) std::array<std::uint8_t, sizeof(AvcPictureInfo)> expected;
    expected.fill(0x5a);
    std::memcpy(expected.data(), &full, Size);
    std::memcpy(expected.data(), &Size, sizeof(Size));
    for (const bool generic : {false, true}) {
        alignas(8) std::array<std::uint8_t, sizeof(AvcPictureInfo)> bytes;
        bytes.fill(0x5a);
        std::memcpy(bytes.data(), &Size, sizeof(Size));
        auto* info = reinterpret_cast<AvcPictureInfo*>(bytes.data());
        const int result = generic ? sceVideodec2GetPictureInfo_nid_postfix(&output, info, nullptr) : sceVideodec2GetAvcPictureInfo_nid_postfix(&output, info, nullptr);
        check(result == 0 && bytes == expected, "the 104-byte AVC picture info isn't the start of the 120-byte one");
    }
}

void checkUnprojected(const OutputInfo& output, std::uint64_t size) {
    alignas(8) std::array<std::uint8_t, 0xc8> initial;
    initial.fill(0x5a);
    std::memcpy(initial.data(), &size, sizeof(size));
    auto cleared = initial;
    std::memset(cleared.data() + 8, 0, 4);
    for (const bool generic : {false, true}) {
        alignas(8) std::array<std::uint8_t, 0xc8> bytes = initial;
        auto* info = reinterpret_cast<AvcPictureInfo*>(bytes.data());
        const bool completed = tryProjection([&] {
            if (generic) sceVideodec2GetPictureInfo_nid_postfix(&output, info, nullptr);
            else sceVideodec2GetAvcPictureInfo_nid_postfix(&output, info, nullptr);
        });
        check(std::equal(bytes.begin() + static_cast<std::ptrdiff_t>(size), bytes.end(), cleared.begin() + static_cast<std::ptrdiff_t>(size)), "AVC picture info crossed its declared size");
        check(completed || bytes == cleared, "an AVC picture info query that threw changed more than its validity word");
    }
}

std::vector<std::uint8_t> withSps(std::vector<std::uint8_t> unit, std::size_t length, std::span<const std::uint8_t> sps) {
    check(unit[SpsOffset] == 0x67 && unit[SpsOffset + length] == 0 && unit[SpsOffset + length + 1] == 0, "the access unit has no SPS of that length at the fixture offset");
    unit.erase(unit.begin() + static_cast<std::ptrdiff_t>(SpsOffset), unit.begin() + static_cast<std::ptrdiff_t>(SpsOffset + length));
    unit.insert(unit.begin() + static_cast<std::ptrdiff_t>(SpsOffset), sps.begin(), sps.end());
    return unit;
}

void testFailures() {
    DecoderConfigInfo config{sizeof(DecoderConfigInfo), 0, 2, 100, 0, static_cast<std::int32_t>(Width), static_cast<std::int32_t>(Height), 4, 1};
    DecoderMemoryInfo memory{sizeof(DecoderMemoryInfo)};
    std::uint64_t handle = 0;
    checkThrows([&] { sceVideodec2CreateDecoder_nid_postfix(&config, &memory, &handle); });
    check(handle == 0, "unsupported codec created a decoder");
    config.codecType = 1;
    config.maxFrameWidth = 0;
    checkThrows([&] { sceVideodec2QueryDecoderMemoryInfo_nid_postfix(&config, &memory); });
    check(memory.cpuMemorySize != 0 && memory.maxFrameBufferSize == 0, "invalid dimensions keep the work sizes written before the throw");
    config.maxFrameWidth = Width;
    errno = 71;
    checkThrows([&] { sceVideodec2QueryDecoderMemoryInfo_nid_postfix(reinterpret_cast<const DecoderConfigInfo*>(0x10), &memory); });
    checkThrows([&] { sceVideodec2QueryDecoderMemoryInfo_nid_postfix(&config, reinterpret_cast<DecoderMemoryInfo*>(0x10)); });
    check(errno == 71, "memory query preserves errno");
    check(memory.maxFrameBufferSize == 0, "an unreadable config writes nothing");
    check(sceVideodec2QueryDecoderMemoryInfo_nid_postfix(&config, &memory) == 0, "memory query failed");
    check(memory.thisSize == sizeof(DecoderMemoryInfo) && memory.maxFrameBufferSize != 0 && memory.frameBufferAlignment != 0, "memory query fills the sizes");
    errno = 71;
    checkThrows([&] { sceVideodec2CreateDecoder_nid_postfix(reinterpret_cast<const DecoderConfigInfo*>(0x10), &memory, &handle); });
    checkThrows([&] { sceVideodec2CreateDecoder_nid_postfix(&config, reinterpret_cast<const DecoderMemoryInfo*>(0x10), &handle); });
    checkThrows([&] { sceVideodec2CreateDecoder_nid_postfix(&config, &memory, reinterpret_cast<std::uint64_t*>(0x10)); });
    check(errno == 71, "preserves errno");
    check(sceVideodec2CreateDecoder_nid_postfix(&config, &memory, &handle) == 0, "decoder creation failed");
    std::vector<std::uint8_t> storage;
    const auto buffer = AlignedFrameStorage(storage, memory.maxFrameBufferSize, memory.frameBufferAlignment);
    FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
    OutputInfo output{sizeof(OutputInfo)};
    const std::array<std::uint8_t, 5> malformed{0, 0, 0, 8, 0x65};
    InputData input{sizeof(InputData), malformed.data(), malformed.size(), 0, 0, 0};
    checkThrows([&] { sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output); });
    input.auSize = 2;
    checkThrows([&] { sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output); });
    errno = 71;
    checkThrows([&] { sceVideodec2Decode_nid_postfix(handle, reinterpret_cast<const InputData*>(0x10), &frame, &output); });
    checkThrows([&] { sceVideodec2Decode_nid_postfix(handle, &input, reinterpret_cast<FrameBuffer*>(0x10), &output); });
    checkThrows([&] { sceVideodec2Decode_nid_postfix(handle, &input, &frame, reinterpret_cast<OutputInfo*>(0x10)); });
    checkThrows([&] { sceVideodec2Flush_nid_postfix(handle, reinterpret_cast<FrameBuffer*>(0x10), &output); });
    checkThrows([&] { sceVideodec2Flush_nid_postfix(handle, &frame, reinterpret_cast<OutputInfo*>(0x10)); });
    const InputData unmappedAu{sizeof(InputData), reinterpret_cast<const std::uint8_t*>(0x10), 16, 0, 0, 0};
    checkThrows([&] { sceVideodec2Decode_nid_postfix(handle, &unmappedAu, &frame, &output); });
    check(errno == 71, "decode and flush pointer checks preserve errno");
    OutputInfo undersizedOutput{0x28};
    undersizedOutput.isValid = true;
    check(sceVideodec2Decode_nid_postfix(handle, &input, &frame, &undersizedOutput) == static_cast<int>(0x811D0101u) && undersizedOutput.isValid, "undersized OutputInfo in Decode must be refused");
    check(sceVideodec2Flush_nid_postfix(handle, &frame, &undersizedOutput) == static_cast<int>(0x811D0101u) && undersizedOutput.isValid, "undersized OutputInfo in Flush must be refused");
    OutputInfo shortOutput{0x30};
    shortOutput.frameFormat = 0x5a5a5a5au;
    shortOutput.framePitchInBytes = 0xa5a5a5a5u;
    const InputData emptyInput{sizeof(InputData), malformed.data(), 0, 0, 0, 0};
    check(sceVideodec2Decode_nid_postfix(handle, &emptyInput, &frame, &shortOutput) == static_cast<int>(0x811D010Du), "empty access unit with 0x30 OutputInfo");
    check(shortOutput.frameFormat == 0x5a5a5a5au && shortOutput.framePitchInBytes == 0xa5a5a5a5u, "0x30 OutputInfo overwrote tail fields");
    check(sceVideodec2Reset_nid_postfix(handle) == 0, "reset failed");
    AvcPictureInfo avc{0x38};
    check(sceVideodec2GetAvcPictureInfo_nid_postfix(nullptr, &avc, nullptr) == static_cast<int>(0x811D0102u), "null AVC output error");
    check(sceVideodec2GetAvcPictureInfo_nid_postfix(&output, nullptr, nullptr) == static_cast<int>(0x811D0102u), "null AVC destination error");
    output.frameBuffer = buffer.data();
    check(sceVideodec2GetAvcPictureInfo_nid_postfix(&output, &avc, nullptr) == static_cast<int>(0x811D010Fu) && !avc.isValid, "missing picture count must precede destination size");
    frame.frameBufferSize = 1;
    checkThrows([&] {
        for (const auto& unit : accessUnits(false)) {
            input.auData = unit.data();
            input.auSize = unit.size();
            sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output);

        }
        sceVideodec2Flush_nid_postfix(handle, &frame, &output);

    });
    check(sceVideodec2DeleteDecoder_nid_postfix(handle) == 0, "delete failed");
}

using Vp9Fixture::Vp9Hashes;
using Vp9Fixture::ivfFrames;

void checkPicture(std::uint32_t codec, std::uint32_t profile, std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> unit, const auto& verify) {
    const DecoderConfigInfo config{sizeof(DecoderConfigInfo), 1, codec, profile, 0, static_cast<std::int32_t>(width), static_cast<std::int32_t>(height), 4, 1};
    DecoderMemoryInfo memory{sizeof(DecoderMemoryInfo)};
    check(sceVideodec2QueryDecoderMemoryInfo_nid_postfix(&config, &memory) == 0, "picture memory query failed");
    std::uint64_t handle = 0;
    check(sceVideodec2CreateDecoder_nid_postfix(&config, &memory, &handle) == 0, "picture decoder creation failed");
    std::vector<std::uint8_t> storage;
    const auto buffer = AlignedFrameStorage(storage, memory.maxFrameBufferSize, memory.frameBufferAlignment);
    std::ranges::fill(buffer, 0xcd);
    const InputData input{sizeof(InputData), unit.data(), unit.size(), 0, 0, 0};
    FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
    OutputInfo output{sizeof(OutputInfo)};
    check(sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output) == 0, "picture decode failed");
    if (!output.isValid) check(sceVideodec2Flush_nid_postfix(handle, &frame, &output) == 0, "picture flush failed");
    check(output.isValid && frame.isAccepted && output.frameWidth == width && output.frameHeight == height, "unexpected picture geometry");
    verify(output, buffer);
    check(sceVideodec2DeleteDecoder_nid_postfix(handle) == 0, "delete failed");
}

void testFullRangeAvc() {
    constexpr std::array<std::uint8_t, 64> fullRange422{
        0x00, 0x00, 0x00, 0x01, 0x67, 0x7a, 0x10, 0x0a, 0xbc, 0xb9, 0x74, 0xdc, 0x08, 0x08, 0x05, 0x00,
        0x00, 0x03, 0x00, 0x01, 0x00, 0x00, 0x03, 0x00, 0x32, 0x04, 0x00, 0x00, 0x00, 0x01, 0x68, 0xee,
        0x01, 0x9c, 0xb2, 0x2c, 0x00, 0x00, 0x01, 0x65, 0x88, 0x84, 0x6b, 0xfe, 0xee, 0x82, 0xbe, 0x05,
        0x37, 0x56, 0xde, 0xff, 0x01, 0x60, 0x82, 0xbb, 0xc6, 0xd9, 0xcc, 0x28, 0x0d, 0xde, 0xe8, 0x83};
    constexpr std::array<std::uint8_t, 69> fullRange444{
        0x00, 0x00, 0x00, 0x01, 0x67, 0xf4, 0x10, 0x0a, 0x91, 0x97, 0x2e, 0x9b, 0x81, 0x01, 0x00, 0xa0,
        0x00, 0x00, 0x03, 0x00, 0x20, 0x00, 0x00, 0x06, 0x40, 0x80, 0x00, 0x00, 0x00, 0x01, 0x68, 0xee,
        0x01, 0x9c, 0x44, 0x84, 0x40, 0x00, 0x00, 0x01, 0x65, 0x88, 0x84, 0x6b, 0xfe, 0xf7, 0xc0, 0xff,
        0x02, 0x9b, 0xab, 0x6f, 0x07, 0xe0, 0x53, 0x23, 0xf8, 0x3f, 0x02, 0x99, 0x1d, 0x86, 0xbe, 0x58,
        0x1f, 0x7d, 0x24, 0x9f, 0xff};
    bool matches = true;
    const auto verify = [&](const OutputInfo& output, std::span<const std::uint8_t> buffer) {
        const auto info = queryAvc(output);
        check(info.isValid && info.videoFullRangeFlag, "AVC picture did not signal full range");
        const auto uv = output.framePitchInBytes * output.frameHeight;
        if (buffer[0] == 48 && buffer[16] == 208 && buffer[uv] == 112 && buffer[uv + 1] == 144) return;
        std::fprintf(stderr, "AVC profile %u produced Y %u/%u UV %u/%u\n", info.profileIdc, buffer[0], buffer[16], buffer[uv], buffer[uv + 1]);
        matches = false;
    };
    checkPicture(CodecAvc, 122, 32, 16, fullRange422, verify);
    checkPicture(CodecAvc, 244, 32, 16, fullRange444, verify);
    check(matches, "full range AVC samples changed during NV12 conversion");
}

void testClip(std::uint32_t codec, std::uint32_t profile, const std::vector<std::vector<std::uint8_t>>& units, const std::array<std::uint64_t, 6>& hashes) {
    const DecoderConfigInfo config{sizeof(DecoderConfigInfo), 1, codec, profile, 0, static_cast<std::int32_t>(Width), static_cast<std::int32_t>(Height), 4, 1};
    DecoderMemoryInfo memory{sizeof(DecoderMemoryInfo)};
    check(sceVideodec2QueryDecoderMemoryInfo_nid_postfix(&config, &memory) == 0, "memory query failed");
    std::uint64_t handle = 0;
    check(sceVideodec2CreateDecoder_nid_postfix(&config, &memory, &handle) == 0, "decoder creation failed");
    std::vector<std::uint8_t> storage;
    const auto buffer = AlignedFrameStorage(storage, memory.maxFrameBufferSize, memory.frameBufferAlignment);
    std::size_t pictures = 0;
    const auto take = [&](const OutputInfo& output, const FrameBuffer& frame) {
        check(output.isValid == frame.isAccepted, "frame buffer acceptance disagrees with the output");
        if (!output.isValid) return false;
        check(pictures < hashes.size(), "more pictures than access units");
        check(output.codecType == codec && !output.isErrorFrame && output.frameWidth == Width && output.frameHeight == Height && output.framePitch == expectedPitch && output.frameBuffer == buffer.data(), "unexpected picture geometry");
        AvcPictureInfo info{0x38};
        check(sceVideodec2GetPictureInfo_nid_postfix(&output, &info, nullptr) == static_cast<int>(0x811D0101u) && !info.isValid, "partial AVC destination size was accepted");
        Vp9PictureInfo vp9{sizeof(Vp9PictureInfo)};
        if (codec == CodecVp9) {
            check(sceVideodec2GetVp9PictureInfo_nid_postfix(&output, &vp9) == 0 && vp9.isValid, "VP9 picture metadata missing");
            check(vp9.ptsData == 1000 + pictures && vp9.dtsData == pictures && vp9.attachedData == 0, "VP9 picture timestamps differ");
            check(vp9.profile == 0 && vp9.bitDepth == 8 && vp9.colorSpace == 0 && vp9.colorRange == 0 && vp9.numFrames == 1 && vp9.intraOnly == 0, "VP9 coded header metadata differs");
            check(vp9.frameWidth == Width && vp9.frameHeight == Height && vp9.renderWidth == Width && vp9.renderHeight == Height, "VP9 picture dimensions differ");
            check(vp9.keyFrameFlag == (pictures == 0 ? 1u : 0u), "VP9 key frame flag differs");
            struct Guarded { Vp9PictureInfo info{sizeof(Vp9PictureInfo)}; std::uint64_t guard = 0x123456789abcdef0ull; } generic;
            check(sceVideodec2GetPictureInfo_nid_postfix(&output, reinterpret_cast<AvcPictureInfo*>(&generic.info), nullptr) == 0, "generic VP9 picture info failed");
            const auto& same = generic.info;
            check(same.thisSize == sizeof(Vp9PictureInfo) && same.isValid && same.ptsData == vp9.ptsData && same.dtsData == vp9.dtsData && same.attachedData == vp9.attachedData && same.profile == vp9.profile && same.level == vp9.level &&
                same.keyFrameFlag == vp9.keyFrameFlag && same.intraOnly == vp9.intraOnly && same.bitDepth == vp9.bitDepth && same.colorRange == vp9.colorRange && same.colorSpace == vp9.colorSpace && same.numFrames == vp9.numFrames &&
                same.frameWidth == vp9.frameWidth && same.frameHeight == vp9.frameHeight && same.renderWidth == vp9.renderWidth && same.renderHeight == vp9.renderHeight && generic.guard == 0x123456789abcdef0ull, "generic picture info differs from the VP9 layout");
        } else checkThrows([&] { sceVideodec2GetVp9PictureInfo_nid_postfix(&output, &vp9); });
        check(hashNv12(buffer.data(), output.framePitch, output.frameHeight) == hashes[pictures], "picture " + std::to_string(pictures) + " differs from the reference");
        ++pictures;
        return true;
    };
    check(units.size() == hashes.size(), "unexpected access unit count");
    for (std::size_t unit = 0; unit < units.size(); ++unit) {
        const InputData input{sizeof(InputData), units[unit].data(), units[unit].size(), 1000 + unit, unit, 0};
        FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
        OutputInfo output{sizeof(OutputInfo)};
        check(sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output) == 0, "decode failed");
        take(output, frame);
    }
    for (;;) {
        FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
        OutputInfo output{sizeof(OutputInfo)};
        check(sceVideodec2Flush_nid_postfix(handle, &frame, &output) == 0, "flush failed");
        if (!take(output, frame)) break;
    }
    check(pictures == hashes.size(), "missing pictures after flush");
    check(sceVideodec2DeleteDecoder_nid_postfix(handle) == 0, "delete failed");
}

std::uint16_t sample10(std::span<const std::uint8_t> row, std::size_t column) {
    return static_cast<std::uint16_t>(row[column * 2] | (row[column * 2 + 1] << 8));
}

void testOddVp9() {
    constexpr std::array<std::uint8_t, 53> yuv420{
        0x82, 0x49, 0x83, 0x42, 0x40, 0x02, 0x00, 0x01, 0x06, 0x00, 0x38, 0x24, 0x1c, 0x18, 0x00, 0x00,
        0x00, 0x20, 0x00, 0x00, 0x07, 0x8c, 0xff, 0xff, 0xff, 0x13, 0x28, 0x60, 0xff, 0xff, 0xff, 0x75,
        0x33, 0xc0, 0x00, 0x00, 0x03, 0x1f, 0xff, 0xff, 0xff, 0xaa, 0xe6, 0xc0, 0xf7, 0xff, 0xff, 0xff,
        0xea, 0xb1, 0xe0, 0x00, 0x00};
    constexpr std::array<std::uint8_t, 55> yuv444{
        0xa2, 0x49, 0x83, 0x42, 0x40, 0x00, 0x40, 0x00, 0x20, 0xc0, 0x07, 0x04, 0x83, 0x83, 0x00, 0x00,
        0x00, 0x04, 0x00, 0x00, 0x55, 0x86, 0x7f, 0xff, 0xff, 0xc4, 0xca, 0x18, 0x3f, 0xff, 0xff, 0xdd,
        0x4c, 0xf0, 0x00, 0x06, 0x7f, 0xff, 0xff, 0xff, 0x55, 0xcd, 0x80, 0x16, 0xff, 0xff, 0xff, 0xfd,
        0x56, 0x3c, 0x00, 0x4a, 0xf0, 0x80, 0x00};
    constexpr std::array<std::uint8_t, 67> yuv420TenBit{
        0x92, 0x49, 0x83, 0x42, 0x20, 0x03, 0xf0, 0x00, 0x83, 0x00, 0x1c, 0x12, 0x0e, 0x0c, 0x00, 0x00,
        0x00, 0x10, 0x00, 0x00, 0x07, 0x8c, 0xff, 0xff, 0xff, 0xb5, 0x6c, 0xa0, 0x12, 0xff, 0xff, 0xff,
        0xf1, 0x70, 0x07, 0xfe, 0x2e, 0x60, 0x5f, 0xe7, 0xba, 0xdf, 0xf3, 0xde, 0x6c, 0x00, 0x00, 0x00,
        0x02, 0xe7, 0xff, 0xff, 0xff, 0xc1, 0xd2, 0x00, 0x30, 0x7f, 0xff, 0xff, 0xfc, 0xa7, 0xc9, 0xc0,
        0x0b, 0xa1, 0x00};
    const auto verify = [](const OutputInfo& output, std::span<const std::uint8_t> buffer) {
        const auto pitch = output.framePitchInBytes;
        const auto lastY = buffer.subspan(16 * pitch);
        const auto lastUv = buffer.subspan((17 + 8) * pitch);
        check(lastY[0] == 48 && lastY[32] == 176 && lastY[33] == 0xcd, "odd VP9 luma row or padding differs");
        check(buffer[17 * pitch] == 32 && lastUv[32] == 32 && lastUv[33] == 224 && lastUv[34] == 0xcd, "odd VP9 chroma row or padding differs");
    };
    checkPicture(CodecVp9, 0, 33, 17, yuv420, verify);
    checkPicture(CodecVp9, 1, 33, 17, yuv444, verify);
    checkPicture(CodecVp9, 2, 127, 17, yuv420TenBit, [](const OutputInfo& output, std::span<const std::uint8_t> buffer) {
        const auto pitch = output.framePitchInBytes;
        const auto lastY = buffer.subspan(16 * pitch);
        const auto lastUv = buffer.subspan((17 + 8) * pitch);
        check(sample10(lastY, 126) == 848 && lastY[254] == 0xcd, "odd ten-bit VP9 luma row or padding differs");
        check(sample10(lastUv, 126) == 352 && sample10(lastUv, 127) == 720, "odd ten-bit VP9 chroma row differs");
    });
}

void testVp9PictureMetadata() {
    const DecoderConfigInfo config{sizeof(DecoderConfigInfo), 1, CodecVp9, 0, 0, static_cast<std::int32_t>(Width), static_cast<std::int32_t>(Height), 4, 1};
    DecoderMemoryInfo memory{sizeof(DecoderMemoryInfo)};
    check(sceVideodec2QueryDecoderMemoryInfo_nid_postfix(&config, &memory) == 0, "VP9 memory query failed");
    std::uint64_t handle = 0;
    check(sceVideodec2CreateDecoder_nid_postfix(&config, &memory, &handle) == 0, "VP9 create failed");
    const auto units = ivfFrames();
    std::vector<std::uint8_t> firstStorage, secondStorage;
    const auto firstBuffer = AlignedFrameStorage(firstStorage, memory.maxFrameBufferSize, memory.frameBufferAlignment);
    const auto secondBuffer = AlignedFrameStorage(secondStorage, memory.maxFrameBufferSize, memory.frameBufferAlignment);
    OutputInfo firstOutput{sizeof(OutputInfo)}, secondOutput{sizeof(OutputInfo)};
    const auto decode = [&](const std::vector<std::uint8_t>& bytes, std::span<std::uint8_t> buffer, OutputInfo& output, std::uint64_t tag) {
        const InputData input{sizeof(InputData), bytes.data(), bytes.size(), tag, tag + 1, tag + 2};
        FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
        check(sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output) == 0, "VP9 metadata decode failed");
    };
    const auto query = [&](const OutputInfo& output) {
        struct Guarded { Vp9PictureInfo info{sizeof(Vp9PictureInfo)}; std::uint64_t guard = 0x123456789abcdef0ull; } guarded;
        check(sceVideodec2GetVp9PictureInfo_nid_postfix(&output, &guarded.info) == 0, "VP9 metadata query failed");
        check(guarded.guard == 0x123456789abcdef0ull && guarded.info.thisSize == sizeof(Vp9PictureInfo), "VP9 info overwrote caller storage");
        struct Snapshot { Vp9PictureInfo info{}; std::uint64_t guard = 0xfedcba9876543210ull; } snapshot;
        Videodec2Vp9PictureInfo_nid_no_patch(handle, output.frameBuffer, &snapshot.info);
        check(snapshot.info.thisSize == sizeof(Vp9PictureInfo) && snapshot.guard == 0xfedcba9876543210ull, "internal VP9 snapshot size or boundary differs");
        errno = 71;
        checkThrows([&] { Videodec2Vp9PictureInfo_nid_no_patch(handle, output.frameBuffer, reinterpret_cast<Vp9PictureInfo*>(0x10)); });
        check(errno == 71, "preserves errno");
        SceVideodec2::Internal::PictureHeader header{};
        Videodec2PictureHeader_nid_no_patch(handle, output.frameBuffer, &header);
        checkThrows([&] { Videodec2PictureHeader_nid_no_patch(handle, output.frameBuffer, reinterpret_cast<SceVideodec2::Internal::PictureHeader*>(0x10)); });
        check(errno == 71, "preserves errno");
        const auto& same = snapshot.info;
        const auto& expected = guarded.info;
        check(same.isValid && same.ptsData == expected.ptsData && same.dtsData == expected.dtsData && same.attachedData == expected.attachedData && same.profile == expected.profile && same.level == expected.level &&
            same.keyFrameFlag == expected.keyFrameFlag && same.intraOnly == expected.intraOnly && same.bitDepth == expected.bitDepth && same.colorRange == expected.colorRange && same.colorSpace == expected.colorSpace && same.numFrames == expected.numFrames &&
            same.frameWidth == expected.frameWidth && same.frameHeight == expected.frameHeight && same.renderWidth == expected.renderWidth && same.renderHeight == expected.renderHeight, "internal VP9 snapshot differs from decoded picture metadata");
        return snapshot.info;
    };
    const auto observeUntracked = [&](const OutputInfo& output) {
        struct Guarded { Vp9PictureInfo info{sizeof(Vp9PictureInfo)}; std::uint64_t guard = 0x123456789abcdef0ull; } guarded;
        try { sceVideodec2GetVp9PictureInfo_nid_postfix(&output, &guarded.info); }
        catch (const std::runtime_error&) { check(!guarded.info.isValid, "unsupported untracked output retained validity"); }
        check(guarded.guard == 0x123456789abcdef0ull, "untracked metadata crossed its output boundary");
    };
    Vp9PictureInfo info{sizeof(Vp9PictureInfo)};
    check(sceVideodec2GetVp9PictureInfo_nid_postfix(nullptr, &info) == static_cast<int>(0x811D0102u), "null VP9 output error");
    check(sceVideodec2GetVp9PictureInfo_nid_postfix(&firstOutput, nullptr) == static_cast<int>(0x811D0102u), "null VP9 destination error");
    info.thisSize = sizeof(Vp9PictureInfo) - 1;
    check(sceVideodec2GetVp9PictureInfo_nid_postfix(&firstOutput, &info) == static_cast<int>(0x811D0107u), "buffer error must precede VP9 destination size");

    std::vector<std::uint8_t> superframe;
    for (std::size_t index = 0; index < 2; ++index) superframe.insert(superframe.end(), units[index].begin(), units[index].end());
    superframe.push_back(0xc9);
    for (std::size_t index = 0; index < 2; ++index) {
        superframe.push_back(static_cast<std::uint8_t>(units[index].size()));
        superframe.push_back(static_cast<std::uint8_t>(units[index].size() >> 8u));
    }
    superframe.push_back(0xc9);
    decode(superframe, firstBuffer, firstOutput, 9000);
    check(firstOutput.isValid && hashNv12(firstBuffer.data(), firstOutput.framePitch, firstOutput.frameHeight) == Vp9Hashes[0], "VP9 first superframe picture differs");
    const auto firstInfo = query(firstOutput);
    check(firstInfo.isValid && firstInfo.numFrames == 2 && firstInfo.keyFrameFlag == 1 && firstInfo.ptsData == 9000 && firstInfo.dtsData == 9001 && firstInfo.attachedData == 9002, "VP9 first superframe metadata differs");
    FrameBuffer frame{sizeof(FrameBuffer), secondBuffer.data(), secondBuffer.size(), false};
    check(sceVideodec2Flush_nid_postfix(handle, &frame, &secondOutput) == 0 && secondOutput.isValid, "VP9 second superframe picture missing");
    check(hashNv12(secondBuffer.data(), secondOutput.framePitch, secondOutput.frameHeight) == Vp9Hashes[1], "VP9 second superframe picture differs");
    const auto secondInfo = query(secondOutput);
    check(secondInfo.numFrames == 2 && secondInfo.keyFrameFlag == 0 && secondInfo.ptsData == 9000, "VP9 second superframe metadata differs");
    firstOutput.frameWidth = 1;
    check(query(firstOutput).frameWidth == Width && query(firstOutput).keyFrameFlag == 1, "VP9 retained picture metadata changed");
    check(sceVideodec2Reset_nid_postfix(handle) == 0, "VP9 reset failed");
    observeUntracked(firstOutput);
    auto hidden = units[0];
    hidden[0] &= static_cast<std::uint8_t>(~2u);
    decode(hidden, firstBuffer, firstOutput, 9100);
    check(!firstOutput.isValid, "VP9 hidden keyframe was presented");
    decode(std::vector<std::uint8_t>{0x88}, secondBuffer, secondOutput, 9200);
    info = query(secondOutput);
    check(info.isValid && info.ptsData == 9200 && info.keyFrameFlag == 0 && info.frameWidth == Width, "VP9 existing reference metadata differs");
    check(hashNv12(secondBuffer.data(), secondOutput.framePitch, secondOutput.frameHeight) == Vp9Hashes[0], "VP9 existing reference pixels differ");
    check(sceVideodec2Reset_nid_postfix(handle) == 0, "VP9 reset failed");
    checkThrows([&] { decode(std::vector<std::uint8_t>{0x88}, firstBuffer, firstOutput, 9300); });
    checkThrows([&] { decode(std::vector<std::uint8_t>{0}, firstBuffer, firstOutput, 9400); });
    checkThrows([&] { decode(std::vector<std::uint8_t>{0x82}, firstBuffer, firstOutput, 9500); });
    checkThrows([&] { decode(std::vector<std::uint8_t>{0xc1, 0, 0, 0xc1}, firstBuffer, firstOutput, 9550); });
    std::vector<bool> bits;
    for (const auto byte : units[0]) for (int shift = 7; shift >= 0; --shift) bits.push_back(((byte >> shift) & 1u) != 0);
    check(bits.size() > 69, "VP9 test keyframe header is truncated");
    bits[35] = true;
    bits[68] = true;
    std::vector<bool> render;
    for (const auto value : {static_cast<unsigned>(Width * 2 - 1), static_cast<unsigned>(Height * 2 - 1)})
        for (int shift = 15; shift >= 0; --shift) render.push_back(((value >> shift) & 1u) != 0);
    bits.insert(bits.begin() + 69, render.begin(), render.end());
    std::vector<std::uint8_t> resized(bits.size() / 8);
    for (std::size_t index = 0; index < bits.size(); ++index) if (bits[index]) resized[index / 8] |= static_cast<std::uint8_t>(1u << (7u - index % 8));
    decode(resized, firstBuffer, firstOutput, 9600);
    info = query(firstOutput);
    check(info.isValid && info.bitDepth == 8 && info.colorRange == 1 && info.frameWidth == Width && info.frameHeight == Height && info.renderWidth == Width * 2 && info.renderHeight == Height * 2, "VP9 render size or color range metadata differs");
    check(hashNv12(firstBuffer.data(), firstOutput.framePitch, firstOutput.frameHeight) == Vp9Hashes[0], "VP9 render metadata changed coded pixels");
    check(sceVideodec2DeleteDecoder_nid_postfix(handle) == 0, "VP9 delete failed");
    observeUntracked(firstOutput);
}

void testHigh10Avc() {
    for (const auto profile : {100u, 110u, 122u, 244u, 44u}) {
        const DecoderConfigInfo config{sizeof(DecoderConfigInfo), 1, CodecAvc, profile, 0, 160, 32, 4, 1};
        DecoderMemoryInfo memory{sizeof(DecoderMemoryInfo)};
        check(sceVideodec2QueryDecoderMemoryInfo_nid_postfix(&config, &memory) == 0, "AVC memory query failed");
        const auto pitch = profile == 100 ? 256u : 512u;
        check(memory.maxFrameBufferSize == pitch * 32 * 3 / 2, "AVC profile " + std::to_string(profile) + " reported " + std::to_string(memory.maxFrameBufferSize) + " bytes");
    }
    constexpr std::array<std::uint8_t, 88> high10{
        0x00, 0x00, 0x00, 0x01, 0x67, 0x6e, 0x10, 0x0a, 0xa6, 0xcb, 0x85, 0x2d, 0x35, 0x02, 0x02, 0x01,
        0x40, 0x00, 0x00, 0x03, 0x00, 0x40, 0x00, 0x00, 0x0c, 0x81, 0x00, 0x00, 0x00, 0x01, 0x68, 0xee,
        0x00, 0x97, 0x2c, 0x8b, 0x00, 0x00, 0x01, 0x65, 0x88, 0x84, 0x6b, 0xfe, 0xee, 0x82, 0xbe, 0x05,
        0x37, 0xde, 0x91, 0x36, 0xfc, 0x3a, 0xb1, 0x85, 0xac, 0xe2, 0xaa, 0x94, 0x73, 0xe3, 0xaa, 0x0b,
        0xd3, 0x43, 0x7c, 0x56, 0x7c, 0xc0, 0xff, 0x2b, 0xd3, 0x57, 0xf6, 0x2d, 0x09, 0x91, 0xbc, 0xea,
        0xde, 0xa9, 0x38, 0xd3, 0xd2, 0x1c, 0x53, 0xed};
    checkPicture(CodecAvc, 110, 160, 32, high10, [](const OutputInfo& output, std::span<const std::uint8_t> buffer) {
        check(output.framePitch == 256 && output.framePitchInBytes == 512, "AVC High 10 pitch differs");
        const auto uv = buffer.subspan(output.framePitchInBytes * output.frameHeight);
        check(sample10(buffer, 0) == 64 && sample10(buffer, 80) == 940 && sample10(uv, 0) == 256 && sample10(uv, 1) == 768, "AVC High 10 samples differ");
    });
}

void testTenBit() {
    for (const auto codec : {CodecHevc, CodecVp9}) {
        for (const auto [profile, expected] : {std::pair<std::uint32_t, std::uint64_t>{1, 2048ull * 1088 * 3 / 2}, {2, 3840ull * 1088 * 3 / 2}}) {
            const DecoderConfigInfo config{sizeof(DecoderConfigInfo), 1, codec, profile, 0, 1920, 1088, 4, 1};
            DecoderMemoryInfo memory{sizeof(DecoderMemoryInfo)};
            check(sceVideodec2QueryDecoderMemoryInfo_nid_postfix(&config, &memory) == 0 && memory.maxFrameBufferSize == expected, "1920x1088 frame size differs for profile " + std::to_string(profile));
        }
        const DecoderConfigInfo config{sizeof(DecoderConfigInfo), 1, codec, 2, 0, static_cast<std::int32_t>(Width), static_cast<std::int32_t>(Height), 4, 1};
        DecoderMemoryInfo memory{sizeof(DecoderMemoryInfo)};
        check(sceVideodec2QueryDecoderMemoryInfo_nid_postfix(&config, &memory) == 0, "memory query failed");
        std::uint64_t handle = 0;
        check(sceVideodec2CreateDecoder_nid_postfix(&config, &memory, &handle) == 0, "ten-bit decoder creation failed");
        if (codec == CodecHevc) {
            std::vector<std::uint8_t> buffer(memory.maxFrameBufferSize);
            const InputData input{sizeof(InputData), HevcMain10Stream.data(), HevcMain10Stream.size(), 0, 0, 0};
            FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
            OutputInfo output{sizeof(OutputInfo)};
            check(sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output) == 0, "ten-bit decode failed");
            if (!output.isValid) check(sceVideodec2Flush_nid_postfix(handle, &frame, &output) == 0, "ten-bit flush failed");
            check(output.isValid && frame.isAccepted && output.frameWidth == Width && output.frameHeight == Height && output.framePitch == 128 && output.framePitchInBytes == 256 && output.frameFormat == 0, "ten-bit picture geometry differs");
            std::uint64_t hash = 0xcbf29ce484222325ull;
            std::uint16_t largest = 0;
            const auto mix = [&](const std::uint8_t* row) {
                for (std::uint32_t column = 0; column < Width; ++column) {
                    std::uint16_t word = 0;
                    std::memcpy(&word, row + column * 2, 2);
                    largest = std::max(largest, word);
                    hash = (hash ^ word) * 0x100000001b3ull;
                }
            };
            for (std::uint32_t row = 0; row < Height; ++row) mix(buffer.data() + static_cast<std::size_t>(row) * output.framePitchInBytes);
            for (std::uint32_t row = 0; row < Height / 2; ++row) mix(buffer.data() + static_cast<std::size_t>(output.framePitchInBytes) * Height + static_cast<std::size_t>(row) * output.framePitchInBytes);
            check(largest == 1023, "ten-bit samples are not in the low bits of their words");
            check(hash == 0x453fd1cd69e47611ull, "ten-bit picture differs from the reference");
        }
        check(sceVideodec2DeleteDecoder_nid_postfix(handle) == 0, "delete failed");
    }
}

void testDecode(bool lengthPrefixed, bool separateParameters = false) {
    const DecoderConfigInfo config{sizeof(DecoderConfigInfo), 0, 1, 100, 0, static_cast<std::int32_t>(Width), static_cast<std::int32_t>(Height), 4, 1};
    DecoderMemoryInfo memory{sizeof(DecoderMemoryInfo)};
    check(sceVideodec2QueryDecoderMemoryInfo_nid_postfix(&config, &memory) == 0, "memory query failed");
    std::uint64_t handle = 0;
    check(sceVideodec2CreateDecoder_nid_postfix(&config, &memory, &handle) == 0, "decoder creation failed");
    std::vector<std::uint8_t> storage;
    const auto buffer = AlignedFrameStorage(storage, memory.maxFrameBufferSize, memory.frameBufferAlignment);
    std::size_t pictures = 0;
    const auto take = [&](const OutputInfo& output, const FrameBuffer& frame) {
        check(output.isValid == frame.isAccepted, "frame buffer acceptance disagrees with the output");
        if (!output.isValid) return false;
        check(pictures < PictureHashes.size(), "more pictures than access units");
        check(!output.isErrorFrame && output.frameWidth == Width && output.frameHeight == CodedHeight && output.framePitch == expectedPitch && output.frameBuffer == buffer.data(), "unexpected picture geometry");
        auto expected = streamRecord(DisplayOrderUnits[pictures]);
        if (separateParameters && expected.idrPictureFlag) {
            expected.sequenceParameterSetPresentFlag = 0;
            expected.pictureParameterSetPresentFlag = 0;
            expected.auDelimiterPresentFlag = 0;
        }
        check(avcFields(queryAvc(output)) == avcFields(expected), "AVC picture info of picture " + std::to_string(pictures) + " differs");
        checkUnprojected(output, 0x58);
        checkShortAvc(output, queryAvc(output));
        check(hashNv12(buffer.data(), output.framePitch, output.frameHeight) == PictureHashes[pictures], "picture " + std::to_string(pictures) + " differs from the reference");
        ++pictures;
        return true;
    };
    auto units = accessUnits(lengthPrefixed);
    check(units.size() == PictureHashes.size(), "unexpected access unit count");
    if (separateParameters) {
        auto& first = units.front();
        std::size_t slice = 0;
        for (std::size_t index = 0; index + 3 < first.size(); ++index) {
            if (first[index] != 0 || first[index + 1] != 0 || first[index + 2] != 1) continue;
            const auto type = first[index + 3] & 0x1fu;
            if (type >= 1 && type <= 5) {
                slice = index > 0 && first[index - 1] == 0 ? index - 1 : index;
                break;
            }
            index += 2;
        }
        check(slice != 0, "the first access unit has no slice after its parameter sets");
        const std::vector<std::uint8_t> parameters(first.begin(), first.begin() + static_cast<std::ptrdiff_t>(slice));
        first.erase(first.begin(), first.begin() + static_cast<std::ptrdiff_t>(slice));
        const InputData input{sizeof(InputData), parameters.data(), parameters.size(), 999, 0, 0x9f};
        FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
        OutputInfo output{sizeof(OutputInfo)};
        check(sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output) == 0, "a unit of parameter sets alone was not accepted");
        check(!output.isValid && !frame.isAccepted, "a unit of parameter sets alone produced a picture");
    }
    for (std::size_t unit = 0; unit < units.size(); ++unit) {
        const InputData input{sizeof(InputData), units[unit].data(), units[unit].size(), 1000 + unit, unit, 0xa0 + unit};
        FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
        OutputInfo output{sizeof(OutputInfo)};
        check(sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output) == 0, "decode failed");
        take(output, frame);
    }
    for (;;) {
        FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
        OutputInfo output{sizeof(OutputInfo)};
        check(sceVideodec2Flush_nid_postfix(handle, &frame, &output) == 0, "flush failed");
        if (!take(output, frame)) break;
    }
    check(pictures == PictureHashes.size(), "missing pictures after flush");
    check(sceVideodec2Reset_nid_postfix(handle) == 0, "reset failed");
    check(sceVideodec2DeleteDecoder_nid_postfix(handle) == 0, "delete failed");
    checkThrows([&] { sceVideodec2DeleteDecoder_nid_postfix(handle); });
}

void decodeInOrder(const std::vector<std::vector<std::uint8_t>>& units) {
    const DecoderConfigInfo config{sizeof(DecoderConfigInfo), 0, 1, 100, 0, static_cast<std::int32_t>(Width), static_cast<std::int32_t>(Height), 4, 1};
    DecoderMemoryInfo memory{sizeof(DecoderMemoryInfo)};
    check(sceVideodec2QueryDecoderMemoryInfo_nid_postfix(&config, &memory) == 0, "memory query failed");
    std::uint64_t handle = 0;
    check(sceVideodec2CreateDecoder_nid_postfix(&config, &memory, &handle) == 0, "decoder creation failed");
    std::vector<std::uint8_t> buffer(memory.maxFrameBufferSize);
    std::size_t pictures = 0;
    const auto take = [&](const OutputInfo& output) {
        if (!output.isValid) return false;
        check(pictures < PictureHashes.size(), "more pictures than access units");
        check(!output.isErrorFrame && output.frameWidth == Width && output.frameHeight == CodedHeight, "unexpected picture geometry");
        check(hashNv12(buffer.data(), output.framePitch, output.frameHeight) == PictureHashes[pictures], "picture " + std::to_string(pictures) + " differs from the reference");
        ++pictures;
        return true;
    };
    for (std::size_t unit = 0; unit < units.size(); ++unit) {
        const InputData input{sizeof(InputData), units[unit].data(), units[unit].size(), 1000 + unit, unit, 0xa0 + unit};
        FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
        OutputInfo output{sizeof(OutputInfo)};
        check(sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output) == 0, "decode failed");
        take(output);
    }
    for (;;) {
        FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
        OutputInfo output{sizeof(OutputInfo)};
        check(sceVideodec2Flush_nid_postfix(handle, &frame, &output) == 0, "flush failed");
        if (!take(output)) break;
    }
    check(pictures == PictureHashes.size(), "missing pictures after flush");
    check(sceVideodec2DeleteDecoder_nid_postfix(handle) == 0, "delete failed");
}

void testAnnexBLeadingZeros() {
    auto avc = accessUnits(false);
    avc.front().insert(avc.front().begin(), 0);
    decodeInOrder(avc);

    auto hevc = hevcUnits(HevcStream.data(), HevcStream.size());
    hevc.front().insert(hevc.front().begin(), 5, 0);
    testClip(CodecHevc, 1, hevc, HevcHashes);
}

bool readsAsOneLengthPrefix(const std::vector<std::uint8_t>& unit) {
    const std::size_t length = (static_cast<std::size_t>(unit[0]) << 24u) | (static_cast<std::size_t>(unit[1]) << 16u) | (static_cast<std::size_t>(unit[2]) << 8u) | unit[3];
    return length + 4 == unit.size();
}

std::vector<std::uint8_t> lengthPrefixedFiller(std::size_t length) {
    std::vector<std::uint8_t> filler;
    for (int shift = 24; shift >= 0; shift -= 8) filler.push_back(static_cast<std::uint8_t>(length >> shift));
    filler.push_back(0x0c);
    filler.insert(filler.end(), length - 1, 0xff);
    return filler;
}

void testLengthPrefixLooksLikeStartCode() {
    auto units = accessUnits(true);
    const auto filler = lengthPrefixedFiller(0x101);
    check(!(units[0][0] == 0 && units[0][1] == 0 && (units[0][2] == 1 || units[0][3] == 1)), "the first length-prefixed unit already begins with start-code bytes");
    units[1].insert(units[1].begin(), filler.begin(), filler.end());
    check(units[1][0] == 0 && units[1][1] == 0 && units[1][2] == 1, "the crafted unit does not begin with start-code bytes");
    decodeInOrder(units);

    auto mixed = accessUnits(false);
    const auto mixedFiller = lengthPrefixedFiller(0x123);
    mixed[1] = accessUnits(true)[1];
    mixed[1].insert(mixed[1].begin(), mixedFiller.begin(), mixedFiller.end());
    check(mixed[0][2] == 0 && mixed[0][3] == 1 && mixed[1][0] == 0 && mixed[1][1] == 0 && mixed[1][2] == 1, "the length-prefixed unit does not follow an Annex-B unit with a four-byte start code");
    decodeInOrder(mixed);

    auto switched = accessUnits(true);
    switched.front() = accessUnits(false).front();
    switched.front().erase(switched.front().begin());
    check(switched.front()[2] == 1 && !readsAsOneLengthPrefix(switched.front()), "the first unit needs an unambiguous short start code");
    check(switched[1][2] != 1 && (switched[1][2] != 0 || switched[1][3] != 1), "the second unit needs an unambiguous length prefix");
    switched[2].insert(switched[2].begin(), mixedFiller.begin(), mixedFiller.end());
    decodeInOrder(switched);
}

void testStartCodeLooksLikeLengthPrefix() {
    auto units = accessUnits(false);
    for (auto& unit : units) {
        check(unit[0] == 0 && unit[1] == 0 && unit[2] == 0 && unit[3] == 1, "an access unit does not open with a four-byte start code");
        unit.erase(unit.begin());
    }
    auto& first = units.front();
    std::size_t sequence = 0;
    std::size_t afterPicture = 0;
    bool picture = false;
    for (std::size_t index = 0; index + 3 < first.size(); ++index) {
        if (first[index] != 0 || first[index + 1] != 0 || first[index + 2] != 1) continue;
        const auto type = first[index + 3] & 0x1fu;
        if (picture) {
            afterPicture = first[index - 1] == 0 ? index - 1 : index;
            break;
        }
        if (type == 7 && sequence == 0) sequence = index;
        if (type == 8 && sequence != 0) picture = true;
        index += 2;
    }
    check(sequence != 0 && afterPicture > sequence, "the first access unit has no SPS and PPS before another NAL");
    const std::vector<std::uint8_t> delimiter(first.begin(), first.begin() + static_cast<std::ptrdiff_t>(first[sequence - 1] == 0 ? sequence - 1 : sequence));
    check(delimiter.size() >= 4 && delimiter[2] == 1 && !readsAsOneLengthPrefix(delimiter), "the access unit delimiter is not an unambiguous unit with a three-byte start code");
    std::vector<std::uint8_t> parameters(first.begin() + static_cast<std::ptrdiff_t>(sequence), first.begin() + static_cast<std::ptrdiff_t>(afterPicture));
    first.erase(first.begin(), first.begin() + static_cast<std::ptrdiff_t>(afterPicture));
    if (first[2] == 0) first.erase(first.begin());
    const std::size_t padded = 4 + ((std::size_t{1} << 8u) | parameters[3]);
    check(parameters.size() < padded, "the parameter sets are too long to pad");
    parameters.resize(padded, 0);
    check(readsAsOneLengthPrefix(parameters), "the padded parameter sets do not read as one length-prefixed NAL");
    units.insert(units.begin(), {delimiter, parameters});
    decodeInOrder(units);
}

std::uint64_t createDecoder(std::uint32_t codec, std::uint32_t profile) {
    const DecoderConfigInfo config{sizeof(DecoderConfigInfo), 1, codec, profile, 0, static_cast<std::int32_t>(Width), static_cast<std::int32_t>(Height), 4, 1};
    DecoderMemoryInfo memory{sizeof(DecoderMemoryInfo)};
    check(sceVideodec2QueryDecoderMemoryInfo_nid_postfix(&config, &memory) == 0, "memory query failed");
    std::uint64_t handle = 0;
    check(sceVideodec2CreateDecoder_nid_postfix(&config, &memory, &handle) == 0, "decoder creation failed");
    return handle;
}

Vp9PictureInfo query(std::span<std::uint8_t> buffer) {
    OutputInfo output{sizeof(OutputInfo)};
    output.frameBuffer = buffer.data();
    output.frameBufferSize = buffer.size();
    output.pictureCount = 1;
    Vp9PictureInfo info{sizeof(Vp9PictureInfo)};
    try {
        check(sceVideodec2GetVp9PictureInfo_nid_postfix(&output, &info) == 0, "picture info query failed");
    } catch (const std::runtime_error&) {
        check(!info.isValid, "unimplemented metadata retained validity");
    }
    return info;
}

bool owned(std::span<std::uint8_t> buffer, std::uint64_t pts) {
    const auto info = query(buffer);
    return info.isValid && info.ptsData == pts;
}

std::uint64_t publishVp9(std::uint64_t handle, std::uint64_t base, std::span<std::uint8_t> buffer) {
    const auto units = ivfFrames();
    std::size_t pictures = 0;
    const auto take = [&](const OutputInfo& output) {
        if (!output.isValid) return false;
        check(owned(buffer, base + pictures), "picture info does not follow the latest publication");
        ++pictures;
        return true;
    };
    for (std::size_t unit = 0; unit < units.size(); ++unit) {
        const InputData input{sizeof(InputData), units[unit].data(), units[unit].size(), base + unit, unit, base + unit};
        FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
        OutputInfo output{sizeof(OutputInfo)};
        check(sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output) == 0, "decode failed");
        take(output);
    }
    for (;;) {
        FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
        OutputInfo output{sizeof(OutputInfo)};
        check(sceVideodec2Flush_nid_postfix(handle, &frame, &output) == 0, "flush failed");
        if (!take(output)) break;
    }
    check(pictures == units.size(), "missing pictures after flush");
    return base + pictures - 1;
}

void publishClip(std::uint64_t handle, const std::vector<std::vector<std::uint8_t>>& units, std::span<std::uint8_t> buffer) {
    for (std::size_t unit = 0; unit < units.size(); ++unit) {
        const InputData input{sizeof(InputData), units[unit].data(), units[unit].size(), unit, unit, 0};
        FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
        OutputInfo output{sizeof(OutputInfo)};
        check(sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output) == 0, "decode failed");
    }
    for (;;) {
        FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
        OutputInfo output{sizeof(OutputInfo)};
        check(sceVideodec2Flush_nid_postfix(handle, &frame, &output) == 0, "flush failed");
        if (!output.isValid) break;
    }
}

std::uint64_t frameBufferBytes(std::uint32_t* alignment = nullptr, std::uint32_t codec = 1, std::uint32_t profile = 100) {
    const DecoderConfigInfo config{sizeof(DecoderConfigInfo), 1, codec, profile, 0, static_cast<std::int32_t>(Width), static_cast<std::int32_t>(Height), 4, 1};
    DecoderMemoryInfo memory{sizeof(DecoderMemoryInfo)};
    check(sceVideodec2QueryDecoderMemoryInfo_nid_postfix(&config, &memory) == 0, "memory query failed");
    if (alignment) *alignment = memory.frameBufferAlignment;
    return memory.maxFrameBufferSize;
}

void testAvcPictureMetadata() {
    std::uint32_t alignment = 0;
    const auto bytes = frameBufferBytes(&alignment);
    std::vector<std::uint8_t> storage;
    const auto buffer = AlignedFrameStorage(storage, bytes, alignment);
    const auto hash = [&](const OutputInfo& output) { return hashNv12(buffer.data(), output.framePitch, output.frameHeight); };
    const auto decodeAll = [&](std::uint32_t profile, const std::vector<std::vector<std::uint8_t>>& units, const auto& take) {
        const auto handle = createDecoder(1, profile);
        std::size_t pictures = 0;
        const auto emit = [&](const OutputInfo& output) {
            if (!output.isValid) return false;
            check(pictures < units.size(), "more pictures than access units");
            take(output, pictures++);
            return true;
        };
        for (std::size_t unit = 0; unit < units.size(); ++unit) {
            const InputData input{sizeof(InputData), units[unit].data(), units[unit].size(), 1000 + unit, unit, 0xa0 + unit};
            FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
            OutputInfo output{sizeof(OutputInfo)};
            check(sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output) == 0, "AVC metadata decode failed");
            emit(output);
        }
        for (;;) {
            FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
            OutputInfo output{sizeof(OutputInfo)};
            check(sceVideodec2Flush_nid_postfix(handle, &frame, &output) == 0, "AVC metadata flush failed");
            if (!emit(output)) break;
        }
        check(sceVideodec2DeleteDecoder_nid_postfix(handle) == 0, "delete failed");
        return pictures;
    };
    const auto cropped = croppedStream();
    check(decodeAll(100, accessUnits(cropped.data(), cropped.size(), false), [&](const OutputInfo& output, std::size_t picture) {
        auto expected = streamRecord(DisplayOrderUnits[picture]);
        expected.frameCropTopOffset = 4;
        check(hash(output) == PictureHashes[picture] && avcFields(queryAvc(output)) == avcFields(expected), "cropped AVC picture " + std::to_string(picture) + " differs");
    }) == PictureHashes.size(), "cropped AVC pictures are missing");

    auto rich = accessUnits(false);
    std::vector<std::uint8_t> head(RichSps.begin(), RichSps.end());
    head.insert(head.end(), {0, 0, 0, 1, 0x06, 0x00, 0x03, 0xad, 0x19, 0xc0, 0x01, 0x04, 0x12, 0x34, 0x56, RichTimingTails[0], 0x80});
    rich[0] = withSps(rich[0], 25, head);
    for (std::size_t unit = 1; unit < rich.size(); ++unit) {
        check(rich[unit][4] == 0x09, "an access unit does not open with its delimiter");
        const std::array<std::uint8_t, 12> timing{0, 0, 0, 1, 0x06, 0x01, 0x04, 0x12, 0x34, 0x56, RichTimingTails[unit], 0x80};
        rich[unit].insert(rich[unit].begin() + 6, timing.begin(), timing.end());
    }
    rich[2].insert(rich[2].end(), {0, 0, 1, 0x0c, 0xff, 0xff, 0x80});
    rich[5].insert(rich[5].end(), {0, 0, 1, 0x0a, 0, 0, 1, 0x0b});
    auto untimed = rich;
    untimed[3].erase(untimed[3].begin() + 6, untimed[3].begin() + 18);
    for (const auto* units : {&rich, &untimed}) {
        check(decodeAll(100, *units, [&](const OutputInfo& output, std::size_t picture) {
            const auto unit = DisplayOrderUnits[picture];
            auto expected = streamRecord(unit);
            expected.aspectRatioIdc = 13;
            expected.sarWidth = 160;
            expected.sarHeight = 99;
            expected.videoSignalTypePresentFlag = 1;
            expected.videoFormat = 2;
            expected.videoFullRangeFlag = 1;
            expected.colourDescriptionPresentFlag = 1;
            expected.colourPrimaries = 9;
            expected.transferCharacteristics = 16;
            expected.matrixCoefficients = 9;
            expected.numUnitsInTick = 1001;
            expected.timeScale = 60000;
            expected.fixedFrameRateFlag = 1;
            expected.picStructPresentFlag = 1;
            expected.picStruct = RichTimingTails[unit] >> 4;
            expected.pictureTimingSeiPresentFlag = 1;
            expected.bufferingPeriodSeiPresentFlag = unit == 0;
            expected.fillerDataPresentFlag = unit == 2;
            expected.endOfSequencePresentFlag = unit == 5;
            expected.endOfStreamPresentFlag = unit == 5;
            check(hash(output) == PictureHashes[picture], "AVC picture " + std::to_string(picture) + " with VUI, HRD and SEI metadata differs from the reference");
            if (units == &untimed && unit == 3) checkUnprojected(output, sizeof(AvcPictureInfo));
            else check(avcFields(queryAvc(output)) == avcFields(expected), "AVC picture " + std::to_string(picture) + " with VUI, HRD and SEI metadata differs");
        }) == PictureHashes.size(), "AVC pictures with VUI, HRD and SEI metadata are missing");
    }

    auto reserved = accessUnits(false);
    check(reserved[0][SpsOffset + 9] == 1, "the fixture SPS does not carry aspect_ratio_idc 1 in its tenth byte");
    reserved[0][SpsOffset + 9] = 100;
    check(decodeAll(100, reserved, [&](const OutputInfo& output, std::size_t picture) {
        auto expected = streamRecord(DisplayOrderUnits[picture]);
        expected.aspectRatioIdc = 100;
        expected.sarWidth = 0;
        expected.sarHeight = 0;
        check(hash(output) == PictureHashes[picture] && avcFields(queryAvc(output)) == avcFields(expected), "AVC picture " + std::to_string(picture) + " with a reserved aspect ratio differs");
    }) == PictureHashes.size(), "a reserved aspect ratio cost AVC pictures");

    const auto ippp = accessUnits(AvcIpppStream.data(), AvcIpppStream.size(), false);
    std::vector<std::uint64_t> hashes;
    decodeAll(66, ippp, [&](const OutputInfo& output, std::size_t) { hashes.push_back(hash(output)); });
    auto inferred = ippp;
    inferred[0] = withSps(inferred[0], 21, IpppInferredSps);
    check(hashes.size() == ippp.size() && decodeAll(66, inferred, [&](const OutputInfo& output, std::size_t picture) {
        auto expected = streamRecord(picture);
        expected.profileIdc = 66;
        expected.constraintSet0Flag = 1;
        expected.constraintSet1Flag = 1;
        expected.frameCroppingFlag = 0;
        expected.frameCropBottomOffset = 0;
        expected.aspectRatioIdc = 255;
        expected.sarWidth = 7;
        expected.sarHeight = 5;
        expected.timingInfoPresentFlag = 0;
        expected.numUnitsInTick = 0;
        expected.timeScale = 0;
        expected.bitstreamRestrictionFlag = 0;
        expected.maxDecFrameBuffering = 16;
        check(hash(output) == hashes[picture] && avcFields(queryAvc(output)) == avcFields(expected), "AVC picture " + std::to_string(picture) + " with an inferred DPB size differs");
    }) == ippp.size(), "AVC pictures with an inferred DPB size are missing");

    std::vector<AvcPictureInfo> plain;
    decodeAll(66, ippp, [&](const OutputInfo& output, std::size_t) { plain.push_back(queryAvc(output)); });
    check(plain.size() == ippp.size() && ippp[2][4] == 0x09, "the IPPP fixture's third unit does not open with its delimiter");
    auto samePps = ippp;
    const std::array<std::uint8_t, 8> chromaOffset{0, 0, 0, 1, 0x68, 0xce, 0x0f, 0xc8};
    samePps[2].insert(samePps[2].begin() + 6, chromaOffset.begin(), chromaOffset.end());
    check(decodeAll(66, samePps, [&](const OutputInfo& output, std::size_t picture) {
        auto expected = plain[picture];
        if (picture == 2) expected.pictureParameterSetPresentFlag = 1;
        check(avcFields(queryAvc(output)) == avcFields(expected), "AVC picture " + std::to_string(picture) + " after a PPS replaced under the same SPS differs");
    }) == ippp.size(), "AVC pictures after a PPS replaced under the same SPS are missing");
    auto otherSps = ippp;
    const std::array<std::uint8_t, 35> secondSpsAndPps{0, 0, 0, 1, 0x67, 0x42, 0xc0, 0x0a, 0x56, 0x84, 0x7b, 0x01, 0x10, 0x00, 0x00, 0x03, 0x00, 0x10, 0x00, 0x00, 0x03, 0x03, 0xc0, 0xf1, 0x22, 0x6a,
        0, 0, 0, 1, 0x68, 0xa3, 0x83, 0xcb, 0x20};
    otherSps[2].insert(otherSps[2].begin() + 6, secondSpsAndPps.begin(), secondSpsAndPps.end());
    check(decodeAll(66, otherSps, [&](const OutputInfo& output, std::size_t picture) {
        check(hash(output) == hashes[picture], "AVC picture " + std::to_string(picture) + " decodes differently after a PPS moved to an identical SPS 1");
        if (picture < 2) check(avcFields(queryAvc(output)) == avcFields(plain[picture]), "AVC picture " + std::to_string(picture) + " before a PPS moved to another SPS differs");
        else checkUnprojected(output, sizeof(AvcPictureInfo));
    }) == ippp.size(), "AVC pictures after a PPS moved to another SPS are missing");

    auto newSequence = ippp;
    auto wideSpsAndPps = secondSpsAndPps;
    wideSpsAndPps[11] = 14;
    auto& idr = newSequence.front();
    check(idr[10] == 0x67 && idr[35] == 0x68 && idr[43] == 0x65, "the IPPP fixture's IDR does not follow its SPS and PPS");
    idr.erase(idr.begin() + 6, idr.begin() + 40);
    idr.insert(idr.begin() + 6, wideSpsAndPps.begin(), wideSpsAndPps.end());
    auto reusedIdSequence = ippp;
    auto& reusedIdr = reusedIdSequence.front();
    check(reusedIdr[10] == 0x67 && reusedIdr[17] == 0x04 && reusedIdr[35] == 0x68, "the IPPP fixture does not have the expected SPS");
    reusedIdr[17] = 14 << 2;
    for (const auto* sequence : {&newSequence, &reusedIdSequence}) {
        auto sequenceSwitches = ippp;
        sequenceSwitches.insert(sequenceSwitches.end(), sequence->begin(), sequence->end());
        sequenceSwitches.insert(sequenceSwitches.end(), ippp.begin(), ippp.end());
        check(decodeAll(66, sequenceSwitches, [&](const OutputInfo& output, std::size_t picture) {
            const auto unit = picture % ippp.size();
            auto expected = plain[unit];
            expected.ptsData = 1000 + picture;
            expected.dtsData = picture;
            expected.attachedData = 0xa0 + picture;
            if (picture / ippp.size() == 1) {
                expected.aspectRatioIdc = 14;
                expected.sarWidth = 4;
                expected.sarHeight = 3;
            }
            check(hash(output) == hashes[unit], "decoded AVC pixels changed across a sequence switch");
            check(avcFields(queryAvc(output)) == avcFields(expected), "AVC picture " + std::to_string(picture) + " reports the wrong sequence metadata");
        }) == sequenceSwitches.size(), "AVC pictures are missing across sequence switches");
    }

    auto changedBetweenIdrs = ippp;
    std::vector<std::uint8_t> changedHeader(ippp.front().begin() + 6, ippp.front().begin() + 40);
    check(changedHeader[7] == 10, "the IPPP fixture does not have AVC level 1.0");
    changedHeader[7] = 11;
    changedBetweenIdrs[2].insert(changedBetweenIdrs[2].begin() + 6, changedHeader.begin(), changedHeader.end());
    check(decodeAll(66, changedBetweenIdrs, [&](const OutputInfo& output, std::size_t picture) {
        check(hash(output) == hashes[picture], "decoded AVC pixels changed after replacing an active SPS between IDRs");
        if (picture < 2) check(avcFields(queryAvc(output)) == avcFields(plain[picture]), "AVC metadata changed before the SPS replacement");
        else checkUnprojected(output, sizeof(AvcPictureInfo));
    }) == ippp.size(), "AVC pictures are missing after replacing an active SPS between IDRs");
}

void testEmptyAccessUnit() {
    constexpr int AccessUnitSizeError = static_cast<int>(0x811D010Du);
    constexpr int AccessUnitPointerError = static_cast<int>(0x811D010Eu);
    std::vector<std::uint8_t> buffer(frameBufferBytes());
    const auto handle = createDecoder(CodecHevc, 1);
    const auto units = hevcUnits(HevcStream.data(), HevcStream.size());
    std::size_t pictures = 0;
    const auto take = [&](const OutputInfo& output, const FrameBuffer& frame) {
        check(output.isValid == frame.isAccepted, "frame buffer acceptance disagrees with the output");
        if (!output.isValid) return false;
        check(pictures < HevcHashes.size(), "more pictures than access units");
        check(hashNv12(buffer.data(), output.framePitch, output.frameHeight) == HevcHashes[pictures], "picture " + std::to_string(pictures) + " differs from the reference after a refused access unit");
        ++pictures;
        return true;
    };
    const auto refuse = [&](const std::uint8_t* data, std::uint64_t size, int expected, const char* message) {
        const InputData input{sizeof(InputData), data, size, 2000, 0, 0};
        FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), true};
        OutputInfo output{sizeof(OutputInfo)};
        output.isValid = true;
        output.pictureCount = 1;
        check(sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output) == expected, message);
        check(!output.isValid && output.pictureCount == 0 && !frame.isAccepted, "a refused access unit handed out a picture");
    };
    for (std::size_t unit = 0; unit < units.size(); ++unit) {
        if (unit == 2) {
            refuse(units[unit].data(), 0, AccessUnitSizeError, "an empty access unit did not return ACCESS_UNIT_SIZE");
            refuse(nullptr, units[unit].size(), AccessUnitPointerError, "a null access unit did not return ACCESS_UNIT_POINTER");
        }
        const InputData input{sizeof(InputData), units[unit].data(), units[unit].size(), 1000 + unit, unit, 0};
        FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
        OutputInfo output{sizeof(OutputInfo)};
        check(sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output) == 0, "decode failed");
        take(output, frame);
    }
    for (;;) {
        FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
        OutputInfo output{sizeof(OutputInfo)};
        check(sceVideodec2Flush_nid_postfix(handle, &frame, &output) == 0, "flush failed");
        if (!take(output, frame)) break;
    }
    check(pictures == HevcHashes.size(), "refused access units cost pictures");
    check(sceVideodec2DeleteDecoder_nid_postfix(handle) == 0, "delete failed");
}

void testDiscardedFrameFlag() {
    static_assert(sizeof(OutputInfo) == 0x38 && offsetof(OutputInfo, pictureCount) == 0xa && offsetof(OutputInfo, codecType) == 0xc);
    std::vector<std::uint8_t> buffer(frameBufferBytes());
    const auto decodeAll = [&](std::uint64_t handle, const std::vector<std::vector<std::uint8_t>>& units, std::size_t expected, bool lastPicturesFromFlush) {
        std::size_t pictures = 0;
        std::size_t flushed = 0;
        const auto call = [&](const InputData* input) {
            FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
            OutputInfo output;
            std::memset(&output, 0xff, sizeof(output));
            output.thisSize = sizeof(OutputInfo);
            const auto result = input ? sceVideodec2Decode_nid_postfix(handle, input, &frame, &output) : sceVideodec2Flush_nid_postfix(handle, &frame, &output);
            check(result == 0, "decode or flush failed");
            std::uint8_t discarded = 0;
            std::memcpy(&discarded, reinterpret_cast<const std::uint8_t*>(&output) + 0xb, 1);
            check(!output.isValid || discarded == 0, "a returned picture is marked as discarded");
            check(output.isValid || discarded == 0xff, "a result without a picture wrote the discarded flag");
            if (output.isValid) {
                ++pictures;
                if (!input) ++flushed;
            }
            return output.isValid;
        };
        {
            FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
            OutputInfo output;
            std::memset(&output, 0xff, sizeof(output));
            output.thisSize = sizeof(OutputInfo);
            const InputData empty{sizeof(InputData), units[0].data(), 0, 0, 0, 0};
            check(sceVideodec2Decode_nid_postfix(handle, &empty, &frame, &output) == static_cast<int>(0x811D010Du), "an empty access unit was accepted");
            std::uint8_t discarded = 0;
            std::memcpy(&discarded, reinterpret_cast<const std::uint8_t*>(&output) + 0xb, 1);
            check(discarded == 0xff, "a refused access unit wrote the discarded flag");
        }
        for (std::size_t unit = 0; unit < units.size(); ++unit) {
            const InputData input{sizeof(InputData), units[unit].data(), units[unit].size(), 1000 + unit, unit, 0};
            call(&input);
        }
        while (call(nullptr)) {}
        check(pictures == expected, "a picture is missing");
        check(!lastPicturesFromFlush || flushed > 0, "no picture came back from Flush");
        check(sceVideodec2DeleteDecoder_nid_postfix(handle) == 0, "delete failed");
    };
    decodeAll(createDecoder(CodecVp9, 0), ivfFrames(), Vp9Hashes.size(), false);
    decodeAll(createDecoder(1, 100), accessUnits(false), PictureHashes.size(), true);
}

void testFlushAfterHiddenHevcPicture() {
    constexpr std::array<std::uint8_t, 178> stream{
        0x00, 0x00, 0x00, 0x01, 0x46, 0x01, 0x10, 0x00, 0x00, 0x00, 0x01, 0x40, 0x01, 0x0c, 0x01, 0xff,
        0xff, 0x01, 0x60, 0x00, 0x00, 0x03, 0x00, 0x90, 0x00, 0x00, 0x03, 0x00, 0x00, 0x03, 0x00, 0x1e,
        0xba, 0x02, 0x40, 0x00, 0x00, 0x00, 0x01, 0x42, 0x01, 0x01, 0x01, 0x60, 0x00, 0x00, 0x03, 0x00,
        0x90, 0x00, 0x00, 0x03, 0x00, 0x00, 0x03, 0x00, 0x1e, 0xa0, 0x20, 0x82, 0x96, 0x5b, 0xab, 0x93,
        0x2b, 0xc0, 0x5a, 0x02, 0x00, 0x00, 0x03, 0x00, 0x02, 0x00, 0x00, 0x03, 0x00, 0x30, 0x10, 0x00,
        0x00, 0x00, 0x01, 0x44, 0x01, 0xd1, 0x73, 0xd0, 0x89, 0x00, 0x00, 0x00, 0x01, 0x28, 0x01, 0xad,
        0xbc, 0xf7, 0x04, 0x03, 0xff, 0xec, 0x02, 0x34, 0x1e, 0x93, 0x2c, 0x7e, 0xf5, 0xd4, 0x84, 0xa1,
        0x9d, 0xc3, 0x4e, 0x37, 0xcb, 0xc0, 0x00, 0x00, 0x00, 0x01, 0x46, 0x01, 0x10, 0x00, 0x00, 0x00,
        0x01, 0x28, 0x01, 0xaf, 0xbc, 0xf7, 0x04, 0x03, 0xff, 0xec, 0x02, 0x34, 0x1e, 0x93, 0x2c, 0x7e,
        0xf5, 0xd4, 0x84, 0xa1, 0x9d, 0xc3, 0x4e, 0x37, 0xcb, 0xc0, 0x00, 0x00, 0x00, 0x01, 0x46, 0x01,
        0x30, 0x00, 0x00, 0x00, 0x01, 0x02, 0x01, 0xd4, 0x04, 0xbf, 0x08, 0x63, 0x0b, 0xe0, 0xe6, 0xc2,
        0x39, 0x78
    };
    const auto units = hevcUnits(stream.data(), stream.size());
    check(units.size() == 3, "expected a hidden IDR, a visible IDR and a P picture");
    const auto handle = createDecoder(CodecHevc, 1);
    std::vector<std::uint8_t> buffer(frameBufferBytes(nullptr, CodecHevc, 1));
    std::uint64_t reference = 0;
    for (std::size_t index = 0; index < units.size(); ++index) {
        const InputData input{sizeof(InputData), units[index].data(), units[index].size(), index, index, 0};
        FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
        OutputInfo output{sizeof(OutputInfo)};
        check(sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output) == 0, "HEVC decode failed");
        check(output.isValid == (index != 0) && frame.isAccepted == output.isValid, "unexpected HEVC picture visibility");
        if (index == 1) reference = hashNv12(buffer.data(), output.framePitch, output.frameHeight);
        if (index == 2) check(hashNv12(buffer.data(), output.framePitch, output.frameHeight) == reference, "empty flush lost the HEVC reference after a hidden picture");
        check(sceVideodec2Flush_nid_postfix(handle, &frame, &output) == 0 && !output.isValid, "unexpected picture on HEVC flush");
    }
    check(sceVideodec2DeleteDecoder_nid_postfix(handle) == 0, "delete failed");
}

void testFlushAfterEveryUnit() {
    std::vector<std::vector<std::uint8_t>> units;
    for (std::size_t index = 0; index + 4 < AvcIpppStream.size(); ++index) {
        if (AvcIpppStream[index] == 0 && AvcIpppStream[index + 1] == 0 && AvcIpppStream[index + 2] == 0 && AvcIpppStream[index + 3] == 1 && (AvcIpppStream[index + 4] & 0x1fu) == 9) units.emplace_back();
        check(!units.empty(), "the IPPP stream does not start with an access unit delimiter");
        units.back().push_back(AvcIpppStream[index]);
    }
    for (std::size_t index = AvcIpppStream.size() - 4; index < AvcIpppStream.size(); ++index) units.back().push_back(AvcIpppStream[index]);
    check(units.size() == 4, "unexpected IPPP access unit count");
    std::vector<std::uint8_t> buffer(frameBufferBytes());
    const auto decode = [&](bool flushEachUnit) {
        const auto handle = createDecoder(1, 66);
        std::vector<std::uint64_t> hashes;
        const auto take = [&](const OutputInfo& output, const FrameBuffer& frame) {
            if (!output.isValid) return false;
            check(frame.isAccepted && output.frameWidth == Width && output.frameHeight == CodedHeight, "unexpected IPPP picture");
            hashes.push_back(hashNv12(buffer.data(), output.framePitch, output.frameHeight));
            return true;
        };
        const auto flush = [&] {
            FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
            OutputInfo output{sizeof(OutputInfo)};
            check(sceVideodec2Flush_nid_postfix(handle, &frame, &output) == 0, "flush failed");
            return take(output, frame);
        };
        for (std::size_t unit = 0; unit < units.size(); ++unit) {
            const InputData input{sizeof(InputData), units[unit].data(), units[unit].size(), 3000 + unit, unit, 0};
            FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
            OutputInfo output{sizeof(OutputInfo)};
            check(sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output) == 0, "IPPP decode failed");
            take(output, frame);
            if (flushEachUnit) flush();
        }
        while (flush()) {}
        check(sceVideodec2DeleteDecoder_nid_postfix(handle) == 0, "delete failed");
        return hashes;
    };
    const auto reference = decode(false);
    check(reference.size() == units.size(), "an IPPP picture is missing without flushes");
    check(decode(true) == reference, "a flush after each access unit lost or changed the pictures that follow it");
}

void testDecodeAfterFlush() {
    std::vector<std::uint8_t> buffer(frameBufferBytes());
    const auto handle = createDecoder(1, 100);
    {
        FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
        OutputInfo output{sizeof(OutputInfo)};
        check(sceVideodec2Flush_nid_postfix(handle, &frame, &output) == 0 && !output.isValid && !frame.isAccepted, "flushing a decoder that decoded nothing gave a picture");
    }
    const auto units = accessUnits(false);
    for (const std::uint64_t base : {1000u, 5000u}) {
        std::size_t pictures = 0;
        const auto take = [&](const OutputInfo& output) {
            if (!output.isValid) return false;
            check(pictures < PictureHashes.size(), "too many pictures decoded after a flush");
            check(hashNv12(buffer.data(), output.framePitch, output.frameHeight) == PictureHashes[pictures], "picture " + std::to_string(pictures) + " decoded after a flush differs from the reference");
            ++pictures;
            return true;
        };
        for (std::size_t unit = 0; unit < units.size(); ++unit) {
            const InputData input{sizeof(InputData), units[unit].data(), units[unit].size(), base + unit, unit, base + unit};
            FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
            OutputInfo output{sizeof(OutputInfo)};
            check(sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output) == 0, "decode after a flush failed");
            take(output);
        }
        for (;;) {
            FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
            OutputInfo output{sizeof(OutputInfo)};
            check(sceVideodec2Flush_nid_postfix(handle, &frame, &output) == 0, "flush failed");
            if (!take(output)) break;
        }
        check(pictures == PictureHashes.size(), "missing pictures of a stream decoded after a flush");
    }
    check(sceVideodec2DeleteDecoder_nid_postfix(handle) == 0, "delete failed");
}

void testPictureOwnership() {
    std::uint32_t alignment = 0;
    const auto bytes = frameBufferBytes(&alignment, CodecVp9, 0);
    std::vector<std::uint8_t> sharedStorage, otherStorage;
    const auto shared = AlignedFrameStorage(sharedStorage, bytes, alignment);
    const auto other = AlignedFrameStorage(otherStorage, bytes, alignment);
    {
        const auto older = createDecoder(CodecVp9, 0);
        const auto newer = createDecoder(CodecVp9, 0);
        publishVp9(older, 1000, shared);
        const auto latest = publishVp9(newer, 5000, shared);
        check(owned(shared, latest), "an older decoder answered for a buffer a newer decoder wrote last");
        check(sceVideodec2Reset_nid_postfix(newer) == 0, "reset failed");
        check(!query(shared).isValid, "a stale picture survived the reset of the decoder that last wrote the buffer");
        check(sceVideodec2DeleteDecoder_nid_postfix(older) == 0 && sceVideodec2DeleteDecoder_nid_postfix(newer) == 0, "delete failed");
    }
    {
        const auto older = createDecoder(CodecVp9, 0);
        const auto newer = createDecoder(CodecVp9, 0);
        publishVp9(older, 1000, shared);
        publishVp9(newer, 5000, shared);
        check(sceVideodec2DeleteDecoder_nid_postfix(newer) == 0, "delete failed");
        check(!query(shared).isValid, "a stale picture survived the deletion of the decoder that last wrote the buffer");
        check(sceVideodec2DeleteDecoder_nid_postfix(older) == 0, "delete failed");
    }
    {
        const auto older = createDecoder(CodecVp9, 0);
        const auto newer = createDecoder(CodecVp9, 0);
        publishVp9(older, 1000, shared);
        const auto latest = publishVp9(newer, 5000, shared);
        check(sceVideodec2Reset_nid_postfix(older) == 0, "reset failed");
        check(owned(shared, latest), "resetting a decoder that no longer owns the buffer dropped its picture");
        check(sceVideodec2DeleteDecoder_nid_postfix(older) == 0, "delete failed");
        check(owned(shared, latest), "deleting a decoder that no longer owns the buffer dropped its picture");
        check(sceVideodec2DeleteDecoder_nid_postfix(newer) == 0, "delete failed");
        check(!query(shared).isValid, "a deleted decoder still owns its picture");
    }
    {
        const auto older = createDecoder(CodecVp9, 0);
        const auto newer = createDecoder(CodecVp9, 0);
        publishVp9(newer, 5000, shared);
        const auto latest = publishVp9(older, 1000, shared);
        const auto third = createDecoder(CodecVp9, 0);
        const auto separate = publishVp9(third, 9000, other);
        check(owned(shared, latest) && owned(other, separate), "distinct buffers are not independent");
        check(sceVideodec2Reset_nid_postfix(older) == 0, "reset failed");
        check(!query(shared).isValid && owned(other, separate), "resetting one buffer's owner changed another buffer");
        check(sceVideodec2DeleteDecoder_nid_postfix(older) == 0 && sceVideodec2DeleteDecoder_nid_postfix(newer) == 0 && sceVideodec2DeleteDecoder_nid_postfix(third) == 0, "delete failed");
    }
    for (const auto codec : {CodecHevc, 1u}) {
        const auto units = codec == CodecHevc ? hevcUnits(HevcStream.data(), HevcStream.size()) : accessUnits(false);
        const auto vp9 = createDecoder(CodecVp9, 0);
        const auto foreign = createDecoder(codec, codec == CodecHevc ? 1 : 100);
        publishVp9(vp9, 1000, shared);
        publishClip(foreign, units, shared);

        check(sceVideodec2DeleteDecoder_nid_postfix(vp9) == 0, "delete failed");
        const auto newer = createDecoder(CodecVp9, 0);
        const auto latest = publishVp9(newer, 5000, shared);
        check(owned(shared, latest), "a decoder of another codec answered for a VP9 picture");
        check(sceVideodec2DeleteDecoder_nid_postfix(foreign) == 0 && sceVideodec2DeleteDecoder_nid_postfix(newer) == 0, "delete failed");
    }
}

void testConcurrentOwnership() {
    std::uint32_t alignment = 0;
    const auto bytes = frameBufferBytes(&alignment, CodecVp9, 0);
    std::vector<std::uint8_t> sharedStorage;
    const auto shared = AlignedFrameStorage(sharedStorage, bytes, alignment);
    const auto keeper = createDecoder(CodecVp9, 0);
    const auto kept = publishVp9(keeper, 1000, shared);
    std::atomic<bool> done = false;
    std::string failure;
    std::thread reader([&] {
        try {
            while (!done.load()) {
                const auto info = query(shared);
                check(!info.isValid || info.ptsData == kept || (info.ptsData >= 5000 && info.ptsData < 5000 + Vp9Hashes.size()), "a query returned metadata no decoder published");
            }
        } catch (const std::exception& error) {
            failure = error.what();
        }
    });
    try {
        for (int round = 0; round < 8; ++round) {
            const auto writer = createDecoder(CodecVp9, 0);
            publishVp9(writer, 5000, shared);
            if (round % 2 == 0) check(sceVideodec2Reset_nid_postfix(writer) == 0, "reset failed");
            check(sceVideodec2DeleteDecoder_nid_postfix(writer) == 0, "delete failed");
            check(!query(shared).isValid, "a removed writer left its picture behind");
        }
    } catch (...) {
        done = true;
        reader.join();
        throw;
    }
    done = true;
    reader.join();
    check(failure.empty(), failure);
    check(sceVideodec2DeleteDecoder_nid_postfix(keeper) == 0, "delete failed");
}

void testParameterSetsBound() {
    constexpr std::uint8_t DifferentParameters[] = {
        0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0xc0, 0x0a, 0xda, 0x11,
        0xec, 0x04, 0x40, 0x00, 0x00, 0x03, 0x00, 0x40, 0x00, 0x00,
        0x0f, 0x03, 0xc4, 0x89, 0xa8, 0x00, 0x00, 0x00, 0x01, 0x68,
        0xce, 0x0f, 0x2c, 0x80,
    };
    const DecoderConfigInfo config{sizeof(DecoderConfigInfo), 1, CodecAvc, 1, 0, static_cast<std::int32_t>(Width), static_cast<std::int32_t>(Height), 4, 1};
    DecoderMemoryInfo memory{sizeof(DecoderMemoryInfo)};
    check(sceVideodec2QueryDecoderMemoryInfo_nid_postfix(&config, &memory) == 0, "memory query failed");
    std::uint64_t handle = 0;
    check(sceVideodec2CreateDecoder_nid_postfix(&config, &memory, &handle) == 0, "decoder creation failed");
    std::vector<std::uint8_t> storage;
    const auto buffer = AlignedFrameStorage(storage, memory.maxFrameBufferSize, memory.frameBufferAlignment);
    auto units = accessUnits(false);
    auto first = units.front();
    std::size_t slice = 0;
    for (std::size_t index = 0; index + 3 < first.size(); ++index) {
        if (first[index] != 0 || first[index + 1] != 0 || first[index + 2] != 1) continue;
        const auto type = first[index + 3] & 0x1fu;
        if (type >= 1 && type <= 5) {
            slice = index > 0 && first[index - 1] == 0 ? index - 1 : index;
            break;
        }
        index += 2;
    }
    check(slice != 0, "first access unit missing slice");
    const std::vector<std::uint8_t> validParameters(first.begin(), first.begin() + static_cast<std::ptrdiff_t>(slice));
    first.erase(first.begin(), first.begin() + static_cast<std::ptrdiff_t>(slice));
    const InputData paramInput{sizeof(InputData), validParameters.data(), validParameters.size(), 999, 0, 0x9f};
    FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
    OutputInfo output{sizeof(OutputInfo)};
    check(sceVideodec2Decode_nid_postfix(handle, &paramInput, &frame, &output) == 0, "valid parameter unit failed");
    check(!output.isValid && !frame.isAccepted, "parameter unit produced picture");
    std::vector<std::uint8_t> largeParameters(2u * 1024u * 1024u + 1u);
    for (std::size_t offset = 0; offset + sizeof(DifferentParameters) <= largeParameters.size(); offset += sizeof(DifferentParameters)) {
        std::memcpy(largeParameters.data() + offset, DifferentParameters, sizeof(DifferentParameters));
    }
    const InputData largeInput{sizeof(InputData), largeParameters.data(), largeParameters.size(), 1000, 0, 0};
    bool threw = false;
    try {
        sceVideodec2Decode_nid_postfix(handle, &largeInput, &frame, &output);
    } catch (const std::runtime_error& error) {
        threw = std::string(error.what()) == "Videodec2: invalid access unit";
    }
    check(threw, "oversized parameter unit did not throw");
    const InputData sliceInput{sizeof(InputData), first.data(), first.size(), 1001, 0, 0xa0};
    check(sceVideodec2Decode_nid_postfix(handle, &sliceInput, &frame, &output) == 0, "slice decode failed after rejected parameter unit");
    if (!output.isValid) check(sceVideodec2Flush_nid_postfix(handle, &frame, &output) == 0, "flush failed");
    check(output.isValid && frame.isAccepted, "slice failed to produce picture");
    auto expected = streamRecord(DisplayOrderUnits[0]);
    expected.sequenceParameterSetPresentFlag = 0;
    expected.pictureParameterSetPresentFlag = 0;
    expected.auDelimiterPresentFlag = 0;
    expected.ptsData = 1001;
    expected.dtsData = 0;
    expected.attachedData = 0xa0;
    check(avcFields(queryAvc(output)) == avcFields(expected), "AVC picture info differs from original staged state");
    check(sceVideodec2Reset_nid_postfix(handle) == 0, "reset failed");
    check(sceVideodec2DeleteDecoder_nid_postfix(handle) == 0, "delete failed");

    std::uint64_t fresh = 0;
    check(sceVideodec2CreateDecoder_nid_postfix(&config, &memory, &fresh) == 0, "decoder creation failed");
    frame = FrameBuffer{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
    output = OutputInfo{sizeof(OutputInfo)};
    check(sceVideodec2Decode_nid_postfix(fresh, &paramInput, &frame, &output) == 0, "valid parameter unit failed");
    check(sceVideodec2Reset_nid_postfix(fresh) == 0, "reset failed");
    frame = FrameBuffer{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
    output = OutputInfo{sizeof(OutputInfo)};
    bool decoded = false;
    try {
        decoded = sceVideodec2Decode_nid_postfix(fresh, &sliceInput, &frame, &output) == 0;
        if (decoded && !output.isValid) decoded = sceVideodec2Flush_nid_postfix(fresh, &frame, &output) == 0;
    } catch (const std::runtime_error&) {
        decoded = false;
    }
    check(decoded && output.isValid && frame.isAccepted, "a reset dropped the parameter sets of a unit decoded before it");
    check(sceVideodec2DeleteDecoder_nid_postfix(fresh) == 0, "delete failed");
}

void testHevcParameterSets() {
    auto units = hevcUnits(HevcStream.data(), HevcStream.size());
    check(!units.empty(), "HEVC stream has no units");
    auto first = std::move(units[0]);
    std::size_t slice = 0;
    for (std::size_t index = 0; index + 3 < first.size(); ++index) {
        if (first[index] != 0 || first[index + 1] != 0 || first[index + 2] != 1) continue;
        const auto type = (first[index + 3] >> 1u) & 0x3fu;
        if (type < 32) {
            slice = index > 0 && first[index - 1] == 0 ? index - 1 : index;
            break;
        }
        index += 2;
    }
    check(slice != 0, "first HEVC access unit missing slice");
    const std::vector<std::uint8_t> parameters(first.begin(), first.begin() + static_cast<std::ptrdiff_t>(slice));
    first.erase(first.begin(), first.begin() + static_cast<std::ptrdiff_t>(slice));
    units[0] = std::move(first);
    units.insert(units.begin(), parameters);
    std::vector<std::uint8_t> buffer(frameBufferBytes());
    const auto handle = createDecoder(CodecHevc, 1);
    std::vector<std::uint8_t> largeParameters(2u * 1024u * 1024u + 1u);
    for (std::size_t offset = 0; offset + parameters.size() <= largeParameters.size(); offset += parameters.size()) {
        std::memcpy(largeParameters.data() + offset, parameters.data(), parameters.size());
    }
    const InputData largeInput{sizeof(InputData), largeParameters.data(), largeParameters.size(), 998, 0, 0};
    FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
    OutputInfo output{sizeof(OutputInfo)};
    bool threw = false;
    try {
        sceVideodec2Decode_nid_postfix(handle, &largeInput, &frame, &output);
    } catch (const std::runtime_error& error) {
        threw = std::string(error.what()) == "Videodec2: invalid access unit";
    }
    check(threw, "oversized HEVC parameter unit did not throw");
    std::size_t pictures = 0;
    const auto take = [&](const OutputInfo& out, const FrameBuffer& fb) {
        check(out.isValid == fb.isAccepted, "frame buffer acceptance disagrees with output");
        if (!out.isValid) return false;
        check(pictures < HevcHashes.size(), "more HEVC pictures than expected");
        check(hashNv12(buffer.data(), out.framePitch, out.frameHeight) == HevcHashes[pictures], "HEVC picture differs after split parameter sets");
        ++pictures;
        return true;
    };
    for (std::size_t index = 0; index < units.size(); ++index) {
        const InputData input{sizeof(InputData), units[index].data(), units[index].size(), 1000 + index, index, 0};
        frame = {sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
        output = {sizeof(OutputInfo)};
        check(sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output) == 0, "HEVC decode failed");
        if (index == 0) check(!output.isValid && !frame.isAccepted, "HEVC parameter unit produced picture");
        else take(output, frame);
    }
    for (;;) {
        frame = {sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
        output = {sizeof(OutputInfo)};
        check(sceVideodec2Flush_nid_postfix(handle, &frame, &output) == 0, "HEVC flush failed");
        if (!take(output, frame)) break;
    }
    check(pictures == HevcHashes.size(), "HEVC split parameter sets lost pictures");
    check(sceVideodec2DeleteDecoder_nid_postfix(handle) == 0, "delete failed");
}

}

void testComputeQueues() {
    SceVideodec2::ComputeMemoryInfo memory{sizeof(SceVideodec2::ComputeMemoryInfo), 0, nullptr};
    check(sceVideodec2QueryComputeMemoryInfo_nid_postfix(nullptr) == static_cast<int>(0x811D0102u), "a null compute memory info must be refused");
    errno = 71;
    check(sceVideodec2QueryComputeMemoryInfo_nid_postfix(reinterpret_cast<SceVideodec2::ComputeMemoryInfo*>(0x10)) == static_cast<int>(0x811D0102u), "an unmapped compute memory info must be refused");
    check(errno == 71, "errno mutated on unmapped compute memory info refusal");
    SceVideodec2::ComputeMemoryInfo shortInfo{0x10, 0x5a5a5a5a5a5a5a5aull, nullptr};
    check(sceVideodec2QueryComputeMemoryInfo_nid_postfix(&shortInfo) == static_cast<int>(0x811D0101u) && shortInfo.cpuGpuMemorySize == 0x5a5a5a5a5a5a5a5aull, "a 16-byte compute memory info must be refused");
    SceVideodec2::ComputeMemoryInfo highInfo{0xcccccccc00000018ull, 0x5a5a5a5a5a5a5a5aull, nullptr};
    check(sceVideodec2QueryComputeMemoryInfo_nid_postfix(&highInfo) == static_cast<int>(0x811D0101u) && highInfo.cpuGpuMemorySize == 0x5a5a5a5a5a5a5a5aull, "the size check must read all 64 bits");
    check(sceVideodec2QueryComputeMemoryInfo_nid_postfix(&memory) == 0 && memory.cpuGpuMemorySize == (1u << 20u), "the compute work memory is not 1 MiB");
    check(sceVideodec2ReleaseComputeQueue_nid_postfix(0) == static_cast<int>(0x811D0110u), "releasing queue 0 must be refused");
    const SceVideodec2::ComputeConfigInfo config{sizeof(SceVideodec2::ComputeConfigInfo), 0, 0, false};
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    checkThrows([&] { sceVideodec2AllocateComputeQueue_nid_postfix(nullptr, &memory, &first); });
    checkThrows([&] { sceVideodec2AllocateComputeQueue_nid_postfix(&config, nullptr, &first); });
    checkThrows([&] { sceVideodec2AllocateComputeQueue_nid_postfix(&config, &memory, nullptr); });
    errno = 71;
    checkThrows([&] { sceVideodec2AllocateComputeQueue_nid_postfix(reinterpret_cast<const SceVideodec2::ComputeConfigInfo*>(0x10), &memory, &first); });
    checkThrows([&] { sceVideodec2AllocateComputeQueue_nid_postfix(&config, reinterpret_cast<const SceVideodec2::ComputeMemoryInfo*>(0x10), &first); });
    checkThrows([&] { sceVideodec2AllocateComputeQueue_nid_postfix(&config, &memory, reinterpret_cast<std::uint64_t*>(0x10)); });
    check(errno == 71, "preserves errno");
    check(first == 0, "a rejected allocation wrote a queue");
    check(sceVideodec2AllocateComputeQueue_nid_postfix(&config, &memory, &first) == 0 && first != 0, "the first compute queue was not allocated");
    check(sceVideodec2AllocateComputeQueue_nid_postfix(&config, &memory, &second) == 0 && second != 0 && second != first, "a second compute queue repeats the first");
}

void writePs4ParamSfo() {
    std::filesystem::create_directories("app0/sce_sys");
    struct Entry { std::uint16_t key, format; std::uint32_t length, maximum, offset; };
    const std::uint32_t header[5] = {0x46535000, 0x0101, 52, 72, 2};
    const Entry entries[2] = {{0, 0x0204, 8, 8, 0}, {6, 0x0204, 10, 12, 8}};
    std::ofstream file("app0/sce_sys/param.sfo", std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(header), sizeof(header));
    file.write(reinterpret_cast<const char*>(entries), sizeof(entries));
    file << std::string("TITLE\0TITLE_ID\0\0\0\0\0\0", 20) << std::string("Example\0", 8) << "CUSA00000" << std::string("\0\0\0", 3);
    check(static_cast<bool>(file), "cannot write the PS4 param.sfo");
}

void testPs4Pitch() {
    const DecoderConfigInfo config{sizeof(DecoderConfigInfo), 0, CodecAvc, 100, 0, 1920, 1088, 4, 1};
    DecoderMemoryInfo memory{sizeof(DecoderMemoryInfo)};
    check(sceVideodec2QueryDecoderMemoryInfo_nid_postfix(&config, &memory) == 0 && memory.maxFrameBufferSize == 1920ull * 1088 * 3 / 2, "a PS4 process pads 1920 pixel rows");
    expectedPitch = (Width + 63) / 64 * 64;
    testDecode(false);
    testClip(CodecHevc, 1, hevcUnits(HevcStream.data(), HevcStream.size()), HevcHashes);
}

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::strcmp(argv[1], "--ps4-process") == 0) {
            writePs4ParamSfo();
            testPs4Pitch();
            testAnnexBLeadingZeros();
            std::puts("Videodec2 PS4 process tests passed");
            return 0;
        }
        testComputeQueues();
        testFailures();
        testDecode(false);
        testDecode(true);
        testAnnexBLeadingZeros();
        testLengthPrefixLooksLikeStartCode();
        testStartCodeLooksLikeLengthPrefix();
        testDecode(false, true);
        testAvcPictureMetadata();
        testFullRangeAvc();
        testHigh10Avc();
        const auto hevc = hevcUnits(HevcStream.data(), HevcStream.size());
        testClip(CodecHevc, 1, hevc, HevcHashes);
        std::vector<std::vector<std::uint8_t>> hevcLengthPrefixed;
        for (const auto& unit : hevc) {
            std::vector<std::uint8_t> converted;
            std::vector<std::size_t> nals;
            for (std::size_t index = 0; index + 3 < unit.size(); ++index) {
                if (unit[index] == 0 && unit[index + 1] == 0 && unit[index + 2] == 1) {
                    nals.push_back(index + 3);
                    index += 2;
                }
            }
            for (std::size_t nal = 0; nal < nals.size(); ++nal) {
                auto end = nal + 1 < nals.size() ? nals[nal + 1] - 3 : unit.size();
                while (end > nals[nal] && unit[end - 1] == 0) --end;
                const auto length = end - nals[nal];
                for (int shift = 24; shift >= 0; shift -= 8) converted.push_back(static_cast<std::uint8_t>(length >> shift));
                converted.insert(converted.end(), unit.begin() + static_cast<std::ptrdiff_t>(nals[nal]), unit.begin() + static_cast<std::ptrdiff_t>(end));
            }
            hevcLengthPrefixed.push_back(std::move(converted));
        }
        testClip(CodecHevc, 1, hevcLengthPrefixed, HevcHashes);
        testClip(CodecVp9, 0, ivfFrames(), Vp9Hashes);
        testOddVp9();
        testVp9PictureMetadata();
        testTenBit();
        testDecodeAfterFlush();
        testEmptyAccessUnit();
        testDiscardedFrameFlag();
        testFlushAfterEveryUnit();
        testFlushAfterHiddenHevcPicture();
        testPictureOwnership();
        testConcurrentOwnership();
        testParameterSetsBound();
        testHevcParameterSets();
        std::puts("Videodec2 tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
