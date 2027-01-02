#include "SceTypes.hpp"
#include "prx/libSceJpegDec/libSceJpegDec.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "Decoder/Jpeg.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <source_location>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef far
#undef near
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <turbojpeg.h>

namespace {

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "%s:%u: JPEG input-control assertion failed\n", location.file_name(), location.line());
    std::abort();
}

struct Source {
    std::vector<std::uint8_t> bytes;
    std::size_t chunkSize = 0;
    std::size_t offset = 0;
    std::size_t calls = 0;
    std::int32_t failure = 0;
    void* deleteHandle = nullptr;
    std::size_t failureAt = 0;
};

std::int32_t APS5_VABI ReadChunk(JpegDecInputChunk* chunk, void* argument) {
    auto* source = static_cast<Source*>(argument);
    ++source->calls;
    Require(chunk->data == nullptr && chunk->size == 0);
    if (void* handle = std::exchange(source->deleteHandle, nullptr)) Require(sceJpegDecDelete(handle) == 0);
    if (source->failure != 0 && source->offset >= source->failureAt) return source->failure;
    if (source->offset == source->bytes.size()) return 0;
    const std::size_t count = std::min(source->chunkSize, source->bytes.size() - source->offset);
    chunk->data = source->bytes.data() + source->offset;
    chunk->size = static_cast<std::uint32_t>(count);
    source->offset += count;
    return 7;
}

std::int32_t APS5_VABI UnmappedChunk(JpegDecInputChunk* chunk, void* argument) {
    ++*static_cast<std::size_t*>(argument);
    chunk->data = reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x10));
    chunk->size = 16;
    return 7;
}

std::vector<std::uint8_t> TestJpeg(std::uint32_t width, std::uint32_t height, std::uint32_t channels, std::uint32_t restartBlocks = 0) {
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * channels);
    for (std::size_t i = 0; i < pixels.size(); ++i) pixels[i] = static_cast<std::uint8_t>((i * 7) ^ (i >> 5));
    return Decoder::Jpeg::Encode(pixels, width, height, channels, 90, Decoder::Jpeg::Sampling::Yuv444, restartBlocks);
}

std::vector<std::uint8_t> ProgressiveOddJpeg() {
    constexpr std::uint32_t width = 97;
    constexpr std::uint32_t height = 73;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * 3);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            auto* pixel = pixels.data() + (static_cast<std::size_t>(y) * width + x) * 3;
            pixel[0] = static_cast<std::uint8_t>(x * 5 + y * 3);
            pixel[1] = static_cast<std::uint8_t>(y * 7 + x * 2);
            pixel[2] = static_cast<std::uint8_t>(220 - x * 3 + y);
        }
    }
    tjhandle encoder = tj3Init(TJINIT_COMPRESS);
    Require(encoder != nullptr);
    Require(tj3Set(encoder, TJPARAM_QUALITY, 91) == 0);
    Require(tj3Set(encoder, TJPARAM_SUBSAMP, TJSAMP_420) == 0);
    Require(tj3Set(encoder, TJPARAM_PROGRESSIVE, 1) == 0);
    unsigned char* output = nullptr;
    std::size_t outputSize = 0;
    const int result = tj3Compress8(encoder, pixels.data(), width, 0, height, TJPF_RGB, &output, &outputSize);
    tj3Destroy(encoder);
    Require(result == 0 && output != nullptr && outputSize != 0);
    std::vector<std::uint8_t> jpeg(output, output + outputSize);
    tj3Free(output);
    const auto header = Decoder::Jpeg::ParseHeader(jpeg);
    Require(header && header->progressive && header->width == width && header->height == height);
    return jpeg;
}

JpegDecInputControlParam StreamParam(std::uint16_t operation, Source& source) {
    JpegDecInputControlParam param{};
    param.input = ReadChunk;
    param.input_argument = &source;
    param.operation = operation;
    param.down_scale = 1;
    param.alpha_value = 0x80;
    return param;
}

struct JpegHandle {
    std::vector<std::uint8_t> memory;
    void* handle = nullptr;
    explicit JpegHandle(std::uint32_t maxWidth) {
        const JpegDecCreateParam create{sizeof(JpegDecCreateParam), 2, maxWidth};
        memory.resize(static_cast<std::size_t>(sceJpegDecQueryMemorySize(&create)) + 64);
        Require(sceJpegDecCreate(&create, memory.data(), static_cast<std::uint32_t>(memory.size()), &handle) == 0);
    }
};

std::vector<std::uint8_t> Reference(const std::vector<std::uint8_t>& jpeg, std::uint32_t width, std::uint32_t height, std::uint16_t downScale, std::int32_t* result, std::uint32_t pitch = 0) {
    JpegHandle decoder(width);
    const std::uint32_t outputWidth = (width + downScale - 1) / downScale;
    const std::uint32_t outputHeight = (height + downScale - 1) / downScale;
    const std::size_t trailingGuard = pitch == 0 ? 0 : 32;
    if (pitch == 0) pitch = outputWidth * 4;
    std::vector<std::uint8_t> image(static_cast<std::size_t>(pitch) * outputHeight + trailingGuard, 0xCD);
    JpegDecDecodeParam param{};
    param.jpeg_mem_addr = jpeg.data();
    param.jpeg_mem_size = static_cast<std::uint32_t>(jpeg.size());
    param.image_mem_addr = image.data();
    param.image_mem_size = static_cast<std::uint32_t>(image.size());
    param.down_scale = downScale;
    param.alpha_value = 0x80;
    param.image_pitch = pitch;
    JpegDecImageInfo parsed{};
    const JpegDecParseParam parse{jpeg.data(), static_cast<std::uint32_t>(jpeg.size()), 0, downScale};
    Require(sceJpegDecParseHeader(&parse, &parsed) == 0);
    std::vector<std::uint8_t> coefficient(parsed.coefficient_mem_size, 0xCD);
    param.coefficient_mem_addr = coefficient.empty() ? nullptr : coefficient.data();
    param.coefficient_mem_size = static_cast<std::uint32_t>(coefficient.size());
    *result = sceJpegDecDecode(decoder.handle, &param, nullptr);
    return image;
}

void RequireTurboReference(const std::vector<std::uint8_t>& jpeg, std::uint32_t downScale, const std::vector<std::uint8_t>& image, std::uint32_t pitch) {
    tjhandle handle = tj3Init(TJINIT_DECOMPRESS);
    Require(handle != nullptr);
    Require(tj3DecompressHeader(handle, jpeg.data(), jpeg.size()) == 0);
    const tjscalingfactor factor{1, static_cast<int>(downScale)};
    if (downScale != 1) Require(tj3SetScalingFactor(handle, factor) == 0);
    const std::uint32_t width = static_cast<std::uint32_t>(TJSCALED(tj3Get(handle, TJPARAM_JPEGWIDTH), factor));
    const std::uint32_t height = static_cast<std::uint32_t>(TJSCALED(tj3Get(handle, TJPARAM_JPEGHEIGHT), factor));
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(width) * height * 3);
    Require(tj3Decompress8(handle, jpeg.data(), jpeg.size(), rgb.data(), 0, TJPF_RGB) == 0);
    tj3Destroy(handle);
    Require(width * 4 <= pitch);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            for (std::uint32_t channel = 0; channel < 3; ++channel) {
                Require(image[static_cast<std::size_t>(y) * pitch + x * 4 + channel] == rgb[(static_cast<std::size_t>(y) * width + x) * 3 + channel]);
            }
            Require(image[static_cast<std::size_t>(y) * pitch + x * 4 + 3] == 0x80);
        }
    }
}

void RequireStreamMatches(const std::vector<std::uint8_t>& jpeg, std::uint32_t width, std::uint32_t height, std::uint16_t downScale, std::size_t chunkSize, std::uint32_t pitch = 0, bool requireContinuation = false) {
    std::int32_t expected = 0;
    const std::uint32_t outputWidth = (width + downScale - 1) / downScale;
    const std::uint32_t outputHeight = (height + downScale - 1) / downScale;
    if (pitch == 0) pitch = outputWidth * 4;
    const std::vector<std::uint8_t> reference = Reference(jpeg, width, height, downScale, &expected, pitch);
    Require(expected > 0);

    JpegHandle decoder(width);
    Source header{jpeg, chunkSize};
    JpegDecInputControlParam parse = StreamParam(0x10, header);
    parse.down_scale = downScale;
    JpegDecImageInfo info{}, expectedInfo{};
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &parse, &info) == 0);
    if (requireContinuation) Require(header.offset < jpeg.size());
    const JpegDecParseParam parseHeader{jpeg.data(), static_cast<std::uint32_t>(jpeg.size()), 0, downScale};
    Require(sceJpegDecParseHeader(&parseHeader, &expectedInfo) == 0);
    Require(std::equal(reinterpret_cast<const std::uint8_t*>(&info), reinterpret_cast<const std::uint8_t*>(&info + 1), reinterpret_cast<const std::uint8_t*>(&expectedInfo)));

    Source rest{std::vector<std::uint8_t>(jpeg.begin() + static_cast<std::ptrdiff_t>(header.offset), jpeg.end()), chunkSize};
    std::vector<std::uint8_t> image(reference.size(), 0xCD);
    JpegDecInputControlParam decode = StreamParam(0x20, rest);
    decode.down_scale = downScale;
    decode.image_pitch = pitch;
    std::vector<std::uint8_t> coefficient(info.coefficient_mem_size, 0xCD);
    decode.coefficient_mem_addr = coefficient.empty() ? nullptr : coefficient.data();
    decode.coefficient_mem_size = static_cast<std::uint32_t>(coefficient.size());
    decode.image_mem_addr = image.data();
    decode.image_mem_size = static_cast<std::uint32_t>(image.size());
    JpegDecImageInfo untouched{};
    untouched.image_width = 0x1234;
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &decode, &untouched) == expected);
    if (requireContinuation) {
        Require(rest.calls > 0);
        Require(rest.offset > 0);
    }
    Require(untouched.image_width == 0x1234);
    Require(info.image_width == width && info.image_height == height && info.output_image_width == outputWidth && info.output_image_height == outputHeight);
    for (std::uint32_t y = 0; y < outputHeight; ++y) {
        for (std::uint32_t x = outputWidth * 4; x < pitch; ++x) Require(image[static_cast<std::size_t>(y) * pitch + x] == 0xCD);
    }
    for (std::size_t i = static_cast<std::size_t>(pitch) * outputHeight; i < image.size(); ++i) Require(image[i] == 0xCD);
    Require(image == reference);
    if (Decoder::Jpeg::ParseHeader(jpeg)->progressive) RequireTurboReference(jpeg, downScale, image, pitch);
    Require(sceJpegDecDelete(decoder.handle) == 0);
}

void RequireImageBoundary(const std::vector<std::uint8_t>& jpeg, std::uint32_t width, std::uint32_t height,
                          std::size_t chunkSize, bool trailingBytes = false) {
    std::int32_t expected = 0;
    const std::vector<std::uint8_t> reference = Reference(jpeg, width, height, 1, &expected);
    Require(expected == static_cast<std::int32_t>(width << 16 | height));
    JpegHandle decoder(width);
    Source source{jpeg, chunkSize};
    if (trailingBytes) source.bytes.insert(source.bytes.end(), 29, 0xA5);
    source.failure = -123;
    source.failureAt = jpeg.size();
    JpegDecInputControlParam param = StreamParam(0x10, source);
    JpegDecImageInfo info{};
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &param, &info) == 0);
    Require(info.image_width == width && info.image_height == height);
    std::vector<std::uint8_t> image(reference.size(), 0xCD);
    param.operation = 0x20;
    param.image_mem_addr = image.data();
    param.image_mem_size = static_cast<std::uint32_t>(image.size());
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &param, nullptr) == expected);
    Require(image == reference);
    Require(source.calls == (jpeg.size() + chunkSize - 1) / chunkSize);
    const std::size_t calls = source.calls;
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &param, nullptr) == expected);
    Require(source.calls == calls && image == reference);
    Require(sceJpegDecDelete(decoder.handle) == 0);
}

std::size_t FirstScanEnd(const std::vector<std::uint8_t>& jpeg) {
    std::size_t at = 2;
    while (at + 3 < jpeg.size()) {
        if (jpeg[at] != 0xFF) return 0;
        while (at < jpeg.size() && jpeg[at] == 0xFF) ++at;
        if (at >= jpeg.size()) return 0;
        const std::uint8_t marker = jpeg[at++];
        if (marker == 0xD9) return at;
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8)) continue;
        if (at + 1 >= jpeg.size()) return 0;
        const std::size_t length = (static_cast<std::size_t>(jpeg[at]) << 8) | jpeg[at + 1];
        if (length < 2 || at + length > jpeg.size()) return 0;
        at += length;
        if (marker == 0xDA) return at;
    }
    return 0;
}

std::vector<std::uint8_t> WithCommentPayload(std::vector<std::uint8_t> jpeg, std::size_t payload) {
    std::vector<std::uint8_t> comment(payload + 4, 0x43);
    comment[0] = 0xFF;
    comment[1] = 0xFE;
    const std::size_t length = payload + 2;
    comment[2] = static_cast<std::uint8_t>(length >> 8);
    comment[3] = static_cast<std::uint8_t>(length);
    jpeg.insert(jpeg.begin() + 609, comment.begin(), comment.end());
    return jpeg;
}

void RequireRefillBoundary(const std::vector<std::uint8_t>& jpeg, std::uint32_t width, std::uint32_t height, std::size_t chunkSize) {
    const std::size_t scanEnd = FirstScanEnd(jpeg);
    Require(scanEnd != 0 && scanEnd <= jpeg.size());
    const std::size_t parseBytes = std::min(jpeg.size(), ((scanEnd + chunkSize - 1) / chunkSize) * chunkSize);
    JpegHandle decoder(width);
    Source source{jpeg, chunkSize};
    source.failure = -123;
    source.failureAt = parseBytes;
    auto parse = StreamParam(0x10, source);
    JpegDecImageInfo info{};
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &parse, &info) == 0);
    Require(info.image_width == width && info.image_height == height);
    Require(source.offset == parseBytes && source.calls == (parseBytes + chunkSize - 1) / chunkSize);
    const std::size_t remaining = source.offset - scanEnd;
    Require(remaining < chunkSize);
    if (remaining < 0x3F0) Require(source.offset >= scanEnd);
    else Require(remaining >= 0x3F0);

    Source rest{std::vector<std::uint8_t>(jpeg.begin() + static_cast<std::ptrdiff_t>(source.offset), jpeg.end()), chunkSize};
    auto decode = StreamParam(0x20, rest);
    std::int32_t expected = 0;
    const auto reference = Reference(jpeg, width, height, 1, &expected);
    std::vector<std::uint8_t> image(reference.size(), 0xCD);
    decode.image_mem_addr = image.data();
    decode.image_mem_size = static_cast<std::uint32_t>(image.size());
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &decode, nullptr) == expected && expected > 0);
    Require(image == reference);
    if (!rest.bytes.empty()) {
        const std::size_t decodeBytes = std::min(rest.bytes.size(), ((rest.bytes.size() + chunkSize - 1) / chunkSize) * chunkSize);
        Require(rest.offset == decodeBytes);
    } else {
        Require(rest.calls == 0);
    }
    Require(sceJpegDecDelete(decoder.handle) == 0);
}

void CheckRefillThresholdBoundaries() {
    std::ifstream file(JPEG_TEST_IMAGE, std::ios::binary);
    Require(file.is_open());
    const std::vector<std::uint8_t> base{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    Require(FirstScanEnd(base) == 623);
    struct Case {
        std::size_t scanTarget;
        std::size_t chunkSize;
    };
    const Case cases[] = {
        {623, 0x3EF}, {623, 0x3F0}, {623, 0x3F1},
        {0x410, 0x3EF}, {0x410, 0x3F0}, {0x410, 0x3F1},
        {0x800, 0x3EF}, {0x800, 0x3F0}, {0x800, 0x3F1},
        {0x801, 1}, {0x801, 0x3F0}, {0x801, 0x800},
        {0xC00, 0x3EF}, {0xC00, 0x3F0}, {0xC00, 0x3F1},
    };
    for (const Case& item : cases) {
        std::vector<std::uint8_t> jpeg = base;
        const std::size_t scanEnd = FirstScanEnd(jpeg);
        if (item.scanTarget > scanEnd + 4) jpeg = WithCommentPayload(jpeg, item.scanTarget - scanEnd - 4);
        Require(FirstScanEnd(jpeg) == item.scanTarget);
        RequireRefillBoundary(jpeg, 227, 149, item.chunkSize);
    }
}

void RequireHeaderBoundary(const std::vector<std::uint8_t>& jpeg, std::size_t chunkSize, std::size_t headerBytes) {
    constexpr std::uint32_t width = 227, height = 149;
    JpegHandle decoder(width);
    Source source{jpeg, chunkSize};
    source.failure = -123;
    source.failureAt = headerBytes;
    auto parse = StreamParam(0x10, source);
    JpegDecImageInfo info{};
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &parse, &info) == 0);
    Require(info.image_width == width && info.image_height == height);
    Require(source.offset == headerBytes && source.calls == headerBytes / chunkSize);

    Source remainder{{jpeg.begin() + static_cast<std::ptrdiff_t>(source.offset), jpeg.end()}, 127};
    auto decode = StreamParam(0x20, remainder);
    std::int32_t expected = 0;
    const auto reference = Reference(jpeg, width, height, 1, &expected);
    std::vector<std::uint8_t> image(reference.size());
    decode.image_mem_addr = image.data();
    decode.image_mem_size = static_cast<std::uint32_t>(image.size());
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &decode, nullptr) == expected && expected > 0);
    Require(image == reference && sceJpegDecDelete(decoder.handle) == 0);
}

void RequireInvalidScan(const std::vector<std::uint8_t>& jpeg, std::initializer_list<std::uint8_t> scan) {
    std::vector<std::uint8_t> bytes(jpeg.begin(), jpeg.begin() + 609);
    bytes.insert(bytes.end(), {0xff, 0xda});
    bytes.insert(bytes.end(), scan);
    for (const std::int32_t failure : {-123, 0}) {
        JpegHandle decoder(227);
        Source source{bytes, 1};
        source.failure = failure;
        source.failureAt = bytes.size();
        auto parse = StreamParam(0x10, source);
        JpegDecImageInfo info{};
        info.image_width = 0xaabbccdd;
        info.image_height = 0x11223344;
        const auto expected = failure < 0 ? failure : static_cast<std::int32_t>(0x80650012);
        Require(sceJpegDecDecodeWithInputControl(decoder.handle, &parse, &info) == expected);
        Require(source.calls == bytes.size() + 1 && info.image_width == 0xaabbccdd && info.image_height == 0x11223344);
        Require(sceJpegDecDelete(decoder.handle) == 0);
    }
}

void CheckFirmwareHeaderFixture() {
    std::ifstream file(JPEG_TEST_IMAGE, std::ios::binary);
    Require(file.is_open());
    std::vector<std::uint8_t> jpeg{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    Require(jpeg.size() > 1000 && jpeg[609] == 0xff && jpeg[610] == 0xda);
    RequireInvalidScan(jpeg, {0, 2, 0});
    RequireInvalidScan(jpeg, {0, 0});
    RequireInvalidScan(jpeg, {0, 1, 0});
    RequireInvalidScan(jpeg, {0, 8, 1, 1, 0, 0, 63});
    RequireInvalidScan(jpeg, {0, 8, 2, 1, 0, 0, 63, 0});
    RequireInvalidScan(jpeg, {0, 8, 1, 9, 0, 0, 63, 0});
    RequireInvalidScan(jpeg, {0, 10, 2, 1, 0, 1, 0, 0, 63, 0});
    RequireHeaderBoundary(jpeg, 100, 700);
    RequireHeaderBoundary(jpeg, 1000, 1000);
    RequireHeaderBoundary(jpeg, 4000, 4000);

    JpegHandle decoder(227);
    Source beforeEnd{jpeg, 1};
    beforeEnd.failure = -123;
    beforeEnd.failureAt = 622;
    auto parse = StreamParam(0x10, beforeEnd);
    JpegDecImageInfo info{};
    info.image_width = 0xaabbccdd;
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &parse, &info) == -123);
    Require(beforeEnd.calls == 623 && info.image_width == 0xaabbccdd);
    Require(sceJpegDecDelete(decoder.handle) == 0);

    std::vector<std::uint8_t> comment(3000, 'c');
    comment[0] = 0xff;
    comment[1] = 0xfe;
    comment[2] = 0x0b;
    comment[3] = 0xb6;
    comment[100] = 0xff;
    comment[101] = 0xda;
    jpeg.insert(jpeg.begin() + 609, comment.begin(), comment.end());
    RequireHeaderBoundary(jpeg, 100, 3700);
    RequireHeaderBoundary(jpeg, 1, 3623);
}

void RequirePreEndError(const std::vector<std::uint8_t>& jpeg) {
    JpegHandle decoder(96);
    Source source{jpeg, 1};
    source.failure = -123;
    source.failureAt = jpeg.size() - 1;
    JpegDecInputControlParam param = StreamParam(0x10, source);
    JpegDecImageInfo info{};
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &param, &info) == 0);
    std::vector<std::uint8_t> image(96 * 64 * 4, 0xCD);
    param.operation = 0x20;
    param.image_mem_addr = image.data();
    param.image_mem_size = static_cast<std::uint32_t>(image.size());
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &param, nullptr) == -123);
    Require(std::all_of(image.begin(), image.end(), [](auto value) { return value == 0xCD; }));
    Require(sceJpegDecDelete(decoder.handle) == 0);
}

void RequireStreamOutlivesHandle(const std::vector<std::uint8_t>& jpeg, std::uint32_t width, std::uint32_t height) {
    constexpr std::int32_t invalidHandle = static_cast<std::int32_t>(0x80650004);
    std::int32_t expected = 0;
    const std::vector<std::uint8_t> reference = Reference(jpeg, width, height, 1, &expected);

    JpegHandle parsing(width);
    Source deletedInParse{jpeg, 64};
    deletedInParse.deleteHandle = parsing.handle;
    JpegDecInputControlParam parse = StreamParam(0x10, deletedInParse);
    JpegDecImageInfo info{};
    Require(sceJpegDecDecodeWithInputControl(parsing.handle, &parse, &info) == 0);
    Require(info.image_width == width && info.image_height == height);
    std::vector<std::uint8_t> image(reference.size(), 0xCD);
    JpegDecInputControlParam decode = StreamParam(0x20, deletedInParse);
    decode.image_mem_addr = image.data();
    decode.image_mem_size = static_cast<std::uint32_t>(image.size());
    Require(sceJpegDecDecodeWithInputControl(parsing.handle, &decode, nullptr) == invalidHandle);

    JpegHandle decoding(width);
    Source deletedInDecode{jpeg, 64};
    parse.input_argument = &deletedInDecode;
    Require(sceJpegDecDecodeWithInputControl(decoding.handle, &parse, &info) == 0);
    deletedInDecode.deleteHandle = decoding.handle;
    decode.input_argument = &deletedInDecode;
    Require(sceJpegDecDecodeWithInputControl(decoding.handle, &decode, nullptr) == expected);
    Require(image == reference);
    Require(sceJpegDecDecodeWithInputControl(decoding.handle, &decode, nullptr) == invalidHandle);

    JpegHandle completed(width);
    Source outer{jpeg, 64};
    parse.input_argument = &outer;
    Require(sceJpegDecDecodeWithInputControl(completed.handle, &parse, &info) == 0);
    std::fill(image.begin(), image.end(), 0xCD);
    decode.input_argument = &outer;
    Require(sceJpegDecDecodeWithInputControl(completed.handle, &decode, nullptr) == expected);
    Require(image == reference);
    Require(sceJpegDecDelete(completed.handle) == 0);
}

template <typename TAction>
bool ThrowsRuntimeError(TAction&& action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

struct ReadOnlyInfo {
    std::uint8_t* page = nullptr;
    std::size_t size = 0;

    ReadOnlyInfo() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        page = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(page != nullptr);
        std::memset(page, 0xA5, size);
        DWORD previous = 0;
        Require(VirtualProtect(page, size, PAGE_READONLY, &previous) != 0);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapping = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED);
        page = static_cast<std::uint8_t*>(mapping);
        std::memset(page, 0xA5, size);
        Require(mprotect(page, size, PROT_READ) == 0);
#endif
    }

    ~ReadOnlyInfo() {
        if (!page) return;
#ifdef _WIN32
        VirtualFree(page, 0, MEM_RELEASE);
#else
        munmap(page, size);
#endif
    }

    JpegDecImageInfo* Pointer() const { return reinterpret_cast<JpegDecImageInfo*>(page); }
};

std::vector<std::uint8_t> OversizedProgressiveJpeg(std::vector<std::uint8_t> jpeg) {
    std::size_t at = 2;
    while (at + 3 < jpeg.size()) {
        Require(jpeg[at] == 0xFF);
        while (at < jpeg.size() && jpeg[at] == 0xFF) ++at;
        Require(at < jpeg.size());
        const std::uint8_t marker = jpeg[at++];
        if (marker == 0xD9 || marker == 0xDA) break;
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8)) continue;
        Require(at + 1 < jpeg.size());
        const std::size_t length = (static_cast<std::size_t>(jpeg[at]) << 8) | jpeg[at + 1];
        if (marker == 0xC2) {
            Require(length >= 7 && at + 7 < jpeg.size());
            jpeg[at + 3] = 0x9C;
            jpeg[at + 4] = 0x40;
            jpeg[at + 5] = 0x9C;
            jpeg[at + 6] = 0x40;
            return jpeg;
        }
        Require(length >= 2 && at + length <= jpeg.size());
        at += length;
    }
    Require(false);
    return {};
}

struct ReentrantParseState {
    void* handle = nullptr;
    std::vector<std::uint8_t>* memory = nullptr;
    Source* nestedSource = nullptr;
    bool recreate = false;
    bool triggered = false;
    std::size_t calls = 0;
};

std::int32_t APS5_VABI NestedParseThenFail(JpegDecInputChunk*, void* argument) {
    auto* state = static_cast<ReentrantParseState*>(argument);
    ++state->calls;
    if (!std::exchange(state->triggered, true)) {
        void* target = state->handle;
        if (state->recreate) {
            Require(sceJpegDecDelete(state->handle) == 0);
            const JpegDecCreateParam create{sizeof(JpegDecCreateParam), 2, 96};
            void* recreated = nullptr;
            Require(sceJpegDecCreate(&create, state->memory->data(), static_cast<std::uint32_t>(state->memory->size()), &recreated) == 0);
            Require(recreated == state->handle);
            target = recreated;
        }
        JpegDecInputControlParam nested = StreamParam(0x10, *state->nestedSource);
        JpegDecImageInfo nestedInfo{};
        Require(sceJpegDecDecodeWithInputControl(target, &nested, &nestedInfo) == 0);
    }
    return -123;
}

void RequireFailedParseDropsStream(const std::vector<std::uint8_t>& jpeg, std::uint32_t width, std::uint32_t height,
                                   const std::vector<std::uint8_t>& progressiveOdd) {
    constexpr std::int32_t invalidAddr = static_cast<std::int32_t>(0x80650001);
    constexpr std::int32_t coeffMemory = static_cast<std::int32_t>(0x80650005);
    constexpr std::int32_t decodeError = static_cast<std::int32_t>(0x80650012);
    constexpr std::int32_t callbackError = static_cast<std::int32_t>(0x8000BEEF);

    std::int32_t expectedResult = 0;
    const std::vector<std::uint8_t> reference = Reference(jpeg, width, height, 1, &expectedResult);
    Require(expectedResult == static_cast<std::int32_t>((width << 16) | height));
    const std::vector<std::uint8_t> garbage(5000, 0x11);
    const std::vector<std::uint8_t> oversized = OversizedProgressiveJpeg(progressiveOdd);
    const ReadOnlyInfo readOnlyInfo;

    for (const bool preParsed : {false, true}) {
        for (const int failure : {0, 1, 2, 3}) {
            JpegHandle decoder(width);
            Source initial{jpeg, 512};
            JpegDecImageInfo info{};
            if (preParsed) {
                JpegDecInputControlParam parse = StreamParam(0x10, initial);
                Require(sceJpegDecDecodeWithInputControl(decoder.handle, &parse, &info) == 0);
            }

            Source failSource{jpeg, 512};
            JpegDecInputControlParam failParse = StreamParam(0x10, failSource);
            if (failure == 0) {
                failSource.failure = callbackError;
                Require(sceJpegDecDecodeWithInputControl(decoder.handle, &failParse, &info) == callbackError);
            } else if (failure == 1) {
                failSource.bytes = garbage;
                failSource.chunkSize = 1000;
                Require(sceJpegDecDecodeWithInputControl(decoder.handle, &failParse, &info) == decodeError);
            } else if (failure == 2) {
                Require(sceJpegDecDecodeWithInputControl(decoder.handle, &failParse, readOnlyInfo.Pointer()) == invalidAddr);
            } else {
                failSource.bytes = oversized;
                failSource.chunkSize = 512;
                Require(sceJpegDecDecodeWithInputControl(decoder.handle, &failParse, &info) == coeffMemory);
            }

            std::vector<std::uint8_t> image(reference.size(), 0xCC);
            JpegDecInputControlParam decode = StreamParam(0x20, preParsed ? initial : failSource);
            decode.image_mem_addr = image.data();
            decode.image_mem_size = static_cast<std::uint32_t>(image.size());
            Require(ThrowsRuntimeError([&] { sceJpegDecDecodeWithInputControl(decoder.handle, &decode, nullptr); }));
            Require(std::all_of(image.begin(), image.end(), [](std::uint8_t byte) { return byte == 0xCC; }));

            Source recovery{jpeg, 512};
            JpegDecInputControlParam recoveryParse = StreamParam(0x10, recovery);
            Require(sceJpegDecDecodeWithInputControl(decoder.handle, &recoveryParse, &info) == 0);
            decode.input_argument = &recovery;
            Require(sceJpegDecDecodeWithInputControl(decoder.handle, &decode, nullptr) == expectedResult);
            Require(image == reference);
            Require(sceJpegDecDelete(decoder.handle) == 0);
        }
    }

    for (const bool recreate : {false, true}) {
        JpegHandle decoder(width);
        Source nested{jpeg, 512};
        ReentrantParseState state{decoder.handle, &decoder.memory, &nested, recreate};
        JpegDecInputControlParam outer{};
        outer.input = NestedParseThenFail;
        outer.input_argument = &state;
        outer.operation = 0x10;
        outer.down_scale = 1;
        JpegDecImageInfo info{};
        Require(sceJpegDecDecodeWithInputControl(decoder.handle, &outer, &info) == -123);
        Require(state.calls == 1);

        std::vector<std::uint8_t> image(reference.size(), 0xCC);
        JpegDecInputControlParam decode = StreamParam(0x20, nested);
        decode.image_mem_addr = image.data();
        decode.image_mem_size = static_cast<std::uint32_t>(image.size());
        Require(sceJpegDecDecodeWithInputControl(decoder.handle, &decode, nullptr) == expectedResult);
        Require(image == reference);
        Require(sceJpegDecDelete(decoder.handle) == 0);
    }

    JpegHandle concurrent(width);
    std::atomic<bool> start{false};
    std::atomic<bool> done{false};
    std::atomic<std::size_t> decodeAttempts{0};
    std::thread parser([&] {
        while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
        const auto parseOnce = [&] {
            Source failSource{jpeg, 512};
            JpegDecInputControlParam parse = StreamParam(0x10, failSource);
            Require(sceJpegDecDecodeWithInputControl(concurrent.handle, &parse, readOnlyInfo.Pointer()) == invalidAddr);
        };
        for (int i = 0; i < 256; ++i) parseOnce();
        while (decodeAttempts.load(std::memory_order_acquire) == 0) {
            parseOnce();
            std::this_thread::yield();
        }
        done.store(true, std::memory_order_release);
    });
    std::vector<std::uint8_t> concurrentImage(reference.size(), 0xCC);
    std::thread decoderThread([&] {
        start.store(true, std::memory_order_release);
        while (!done.load(std::memory_order_acquire) || decodeAttempts.load(std::memory_order_acquire) == 0) {
            Source src{jpeg, 512};
            JpegDecInputControlParam decode = StreamParam(0x20, src);
            decode.image_mem_addr = concurrentImage.data();
            decode.image_mem_size = static_cast<std::uint32_t>(concurrentImage.size());
            Require(ThrowsRuntimeError([&] { sceJpegDecDecodeWithInputControl(concurrent.handle, &decode, nullptr); }));
            decodeAttempts.fetch_add(1, std::memory_order_release);
        }
    });
    parser.join();
    decoderThread.join();
    Require(decodeAttempts.load(std::memory_order_acquire) > 0);
    Require(std::all_of(concurrentImage.begin(), concurrentImage.end(), [](std::uint8_t byte) { return byte == 0xCC; }));
    Require(sceJpegDecDelete(concurrent.handle) == 0);
}

}  // namespace

int main() {
    CheckFirmwareHeaderFixture();
    CheckRefillThresholdBoundaries();
    constexpr std::int32_t invalidAddr = static_cast<std::int32_t>(0x80650001);
    constexpr std::int32_t invalidSize = static_cast<std::int32_t>(0x80650002);
    constexpr std::int32_t invalidParam = static_cast<std::int32_t>(0x80650003);
    constexpr std::int32_t invalidHandle = static_cast<std::int32_t>(0x80650004);
    constexpr std::int32_t invalidData = static_cast<std::int32_t>(0x80650010);
    constexpr std::int32_t decodeError = static_cast<std::int32_t>(0x80650012);

    const std::vector<std::uint8_t> jpeg = TestJpeg(96, 64, 3);
    Require(jpeg.size() > 2 * 0x800);
    const std::vector<std::uint8_t> smallJpeg = TestJpeg(8, 8, 1);
    Require(smallJpeg.size() < 0x800);
    for (const std::size_t chunkSize : {std::size_t{1}, std::size_t{7}, std::size_t{0x10000}}) {
        RequireImageBoundary(smallJpeg, 8, 8, chunkSize);
        RequireImageBoundary(jpeg, 96, 64, chunkSize);
    }
    RequireImageBoundary(smallJpeg, 8, 8, smallJpeg.size() + 29, true);
    const std::vector<std::uint8_t> restarted = TestJpeg(96, 64, 3, 1);
    const std::uint8_t restartMarker[] = {0xFF, 0xD0};
    Require(std::search(restarted.begin(), restarted.end(), std::begin(restartMarker), std::end(restartMarker)) != restarted.end());
    RequireImageBoundary(restarted, 96, 64, 1);
    RequirePreEndError(jpeg);
    JpegHandle decoder(96);
    Source source{jpeg, 100};
    JpegDecImageInfo info{};
    JpegDecInputControlParam parse = StreamParam(0x10, source);

    Require(sceJpegDecDecodeWithInputControl(nullptr, &parse, &info) == invalidHandle);
    Require(sceJpegDecDecodeWithInputControl(static_cast<std::uint8_t*>(decoder.handle) + 1, &parse, &info) == invalidHandle);
    std::array<void*, 4> notHandle{};
    Require(sceJpegDecDecodeWithInputControl(notHandle.data(), &parse, &info) == invalidHandle);
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, nullptr, &info) == invalidAddr);
    JpegHandle invalidPointerDecoder(96);
    Source dummySource{jpeg, 100};
    JpegDecInputControlParam dummyParse = StreamParam(0x10, dummySource);
    Require(sceJpegDecDecodeWithInputControl(reinterpret_cast<void*>(0x20), &dummyParse, &info) == invalidHandle);
    Require(sceJpegDecDecodeWithInputControl(invalidPointerDecoder.handle, reinterpret_cast<const JpegDecInputControlParam*>(0x10), &info) == invalidAddr);
    Require(sceJpegDecDecodeWithInputControl(invalidPointerDecoder.handle, &dummyParse, reinterpret_cast<JpegDecImageInfo*>(0x10)) == invalidAddr);
    Require(sceJpegDecDelete(invalidPointerDecoder.handle) == 0);
    JpegDecInputControlParam noInput = parse;
    noInput.input = nullptr;
    noInput.operation = 0x30;
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &noInput, &info) == invalidAddr);
    for (std::uint16_t operation : {0x00, 0x01, 0x12, 0x22, 0x30, 0x31}) {
        JpegDecInputControlParam unknown = parse;
        unknown.operation = operation;
        Require(sceJpegDecDecodeWithInputControl(decoder.handle, &unknown, nullptr) == invalidParam);
    }
    JpegDecInputControlParam reserved = parse;
    reserved.reserved = 1;
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &reserved, nullptr) == invalidParam);
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &parse, nullptr) == invalidAddr);
    Require(source.calls == 0);

    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &parse, &info) == 0);
    Require(info.image_width == 96 && info.image_height == 64 && info.output_image_width == 96);
    Require(source.offset < jpeg.size() && source.offset <= 0x800 + source.chunkSize);
    const std::size_t parseCalls = source.calls;

    std::vector<std::uint8_t> image(96 * 64 * 4);
    JpegDecInputControlParam decode = StreamParam(0x20, source);
    decode.image_mem_addr = image.data();
    decode.image_mem_size = static_cast<std::uint32_t>(image.size());
    JpegDecInputControlParam bad = decode;
    bad.image_mem_addr = nullptr;
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &bad, nullptr) == invalidAddr);
    bad = decode;
    bad.image_mem_addr = image.data() + 1;
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &bad, nullptr) == invalidAddr);
    bad.pixel_format = 11;
    bad.image_mem_size = 0;
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &bad, nullptr) == invalidSize);
    bad = decode;
    bad.image_mem_size = 0;
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &bad, nullptr) == invalidSize);
    bad = decode;
    bad.down_scale = 3;
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &bad, nullptr) == invalidParam);
    bad = decode;
    bad.pixel_format = 2;
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &bad, nullptr) == invalidParam);
    bad = decode;
    bad.alpha_value = 256;
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &bad, nullptr) == invalidParam);
    bad = decode;
    bad.image_mem_size = 96 * 64 * 4 - 1;
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &bad, nullptr) == invalidSize);

    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &decode, nullptr) == (96 << 16 | 64));
    Require(image[3] == 0x80);
    std::int32_t expected = 0;
    Require(image == Reference(jpeg, 96, 64, 1, &expected) && expected == (96 << 16 | 64));

    Source failing{jpeg, 100};
    failing.failure = static_cast<std::int32_t>(0x8000BEEF);
    JpegDecInputControlParam failingParse = StreamParam(0x10, failing);
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &failingParse, &info) == static_cast<std::int32_t>(0x8000BEEF));
    Require(failing.calls == 1);
    Source garbage{std::vector<std::uint8_t>(5000, 0x11), 1000};
    JpegDecInputControlParam garbageParse = StreamParam(0x10, garbage);
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &garbageParse, &info) == decodeError);
    Require(garbage.calls == 3 && garbage.offset == 3000);
    std::vector<std::uint8_t> imageEnd{0xFF, 0xD8, 0xFF, 0xD9};
    imageEnd.resize(10000, 0x00);
    Source ended{imageEnd, 1000};
    JpegDecInputControlParam endedParse = StreamParam(0x10, ended);
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &endedParse, &info) == decodeError);
    Require(ended.calls == 1);
    std::vector<std::uint8_t> broken{0xFF, 0xD8, 0x12, 0x34};
    broken.resize(10000, 0xFF);
    Source brokenSource{broken, 1000};
    JpegDecInputControlParam brokenParse = StreamParam(0x10, brokenSource);
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &brokenParse, &info) == decodeError);
    Require(brokenSource.calls == 3);

    JpegHandle unmapped(96);
    std::size_t unmappedCalls = 0;
    JpegDecInputControlParam unmappedParse = StreamParam(0x10, source);
    unmappedParse.input = UnmappedChunk;
    unmappedParse.input_argument = &unmappedCalls;
    Require(sceJpegDecDecodeWithInputControl(unmapped.handle, &unmappedParse, &info) == invalidAddr);
    Require(unmappedCalls == 1);
    Require(sceJpegDecDelete(unmapped.handle) == 0);

    Source again{jpeg, 512};
    JpegDecInputControlParam againParse = StreamParam(0x10, again);
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &againParse, &info) == 0);
    again.failure = -2;
    JpegDecInputControlParam againDecode = decode;
    againDecode.input_argument = &again;
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &againDecode, nullptr) == -2);

    std::vector<std::uint8_t> withApp(jpeg.begin(), jpeg.begin() + 2);
    const std::array<std::uint8_t, 12> app{0xFF, 0xE1, 0x00, 0x0A, 0xFF, 0xD8, 0x00, 0xFF, 0xD9, 0x00, 0xFF, 0xD9};
    withApp.insert(withApp.end(), app.begin(), app.end());
    withApp.insert(withApp.end(), jpeg.begin() + 2, jpeg.end());
    const std::size_t realEnd = withApp.size();
    RequireImageBoundary(withApp, 96, 64, 1);
    RequireImageBoundary(withApp, 96, 64, 7);
    RequireImageBoundary(withApp, 96, 64, withApp.size() + 29, true);
    withApp.resize(realEnd + 0x10000, 0x5A);
    Source appSource{withApp, 300};
    JpegDecInputControlParam appParse = StreamParam(0x10, appSource);
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &appParse, &info) == 0);
    JpegDecInputControlParam appDecode = decode;
    appDecode.input_argument = &appSource;
    std::fill(image.begin(), image.end(), 0);
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &appDecode, nullptr) == (96 << 16 | 64));
    Require(appSource.offset >= realEnd && appSource.offset <= realEnd + 0x800 + appSource.chunkSize);
    Require(image == Reference(jpeg, 96, 64, 1, &expected));

    Require(sceJpegDecDelete(decoder.handle) == 0);
    Require(sceJpegDecDecodeWithInputControl(decoder.handle, &decode, nullptr) == invalidHandle);

    RequireStreamOutlivesHandle(jpeg, 96, 64);
    RequireStreamMatches(TestJpeg(40, 24, 1), 40, 24, 1, 1);
    RequireStreamMatches(TestJpeg(64, 48, 3), 64, 48, 2, 37);
    RequireStreamMatches(TestJpeg(64, 48, 3), 64, 48, 8, 0x10000);
    const std::vector<std::uint8_t> progressiveOdd = ProgressiveOddJpeg();
    RequireStreamMatches(progressiveOdd, 97, 73, 2, 13, 208, true);
    RequireStreamMatches(progressiveOdd, 97, 73, 4, 19, 112, true);
    RequireFailedParseDropsStream(jpeg, 96, 64, progressiveOdd);
}
