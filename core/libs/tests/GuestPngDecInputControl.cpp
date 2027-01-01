#include "prx/libScePngDec/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "Decoder/Png.hpp"
#include <algorithm>
#include <cerrno>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <source_location>
#include <span>
#include <stdexcept>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "%s:%u: PNG input-control assertion failed\n", location.file_name(), location.line());
    std::abort();
}

namespace {

class GuardedPage {
public:
    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        memory = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS));
        Require(memory != nullptr);
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0);
        pageSize = static_cast<std::size_t>(size);
        memory = static_cast<std::uint8_t*>(mmap(nullptr, pageSize * 3, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(memory != MAP_FAILED);
#endif
        Protect(false);
        std::memset(memory + pageSize, 0xA5, pageSize);
    }

    ~GuardedPage() {
#ifdef _WIN32
        Require(VirtualFree(memory, 0, MEM_RELEASE) != 0);
#else
        Require(munmap(memory, pageSize * 3) == 0);
#endif
    }

    GuardedPage(const GuardedPage&) = delete;
    GuardedPage& operator=(const GuardedPage&) = delete;

    void Protect(bool readOnly) {
#ifdef _WIN32
        DWORD previous;
        Require(VirtualProtect(memory + pageSize, pageSize, readOnly ? PAGE_READONLY : PAGE_READWRITE, &previous) != 0);
#else
        Require(mprotect(memory + pageSize, pageSize, readOnly ? PROT_READ : PROT_READ | PROT_WRITE) == 0);
#endif
    }

    std::uint8_t* End(std::size_t bytes = 0) const {
        Require(bytes <= pageSize);
        return memory + pageSize * 2 - bytes;
    }

private:
    std::uint8_t* memory = nullptr;
    std::size_t pageSize = 0;
};

struct Source {
    const std::vector<std::uint8_t>* png = nullptr;
    std::size_t offset = 0;
    std::size_t chunkSize = 5;
    std::int32_t errorAt = -1;
    std::size_t calls = 0;
};

std::int32_t APS5_VABI ReadChunk(PngDecInputChunk* chunk, void* argument) {
    auto* source = static_cast<Source*>(argument);
    ++source->calls;
    chunk->data = nullptr;
    chunk->size = 0;
    chunk->reserved = 0;
    if (source->errorAt >= 0 && source->offset >= static_cast<std::size_t>(source->errorAt)) return -123;
    if (source->offset >= source->png->size()) return 0;
    const std::size_t count = std::min(source->chunkSize, source->png->size() - source->offset);
    chunk->data = source->png->data() + source->offset;
    chunk->size = static_cast<std::uint32_t>(count);
    source->offset += count;
    return 0;
}

struct UnreadableChunk {
    const void* data = nullptr;
    std::size_t calls = 0;
};

std::int32_t APS5_VABI UnmappedChunk(PngDecInputChunk* chunk, void* argument) {
    auto* source = static_cast<UnreadableChunk*>(argument);
    ++source->calls;
    chunk->data = source->data;
    chunk->size = 16;
    chunk->reserved = 0;
    return 0;
}

struct TestDecoder {
    std::vector<std::uint8_t> work;
    void* handle = nullptr;

    explicit TestDecoder(std::uint32_t maxWidth) {
        PngDecCreateParam param{sizeof(PngDecCreateParam), 0, maxWidth};
        const std::int32_t size = scePngDecQueryMemorySize(&param);
        Require(size > 0);
        work.resize(static_cast<std::size_t>(size));
        Require(scePngDecCreate(&param, work.data(), static_cast<std::uint32_t>(work.size()), &handle) == 0);
    }
    ~TestDecoder() { if (handle) scePngDecDelete(handle); }
    TestDecoder(const TestDecoder&) = delete;
    TestDecoder& operator=(const TestDecoder&) = delete;
};

static const std::uint8_t PALETTE_TRNS[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x02, 0x03, 0x00, 0x00, 0x00, 0x0F, 0xD8, 0xE5,
    0xB7, 0x00, 0x00, 0x00, 0x0C, 0x50, 0x4C, 0x54, 0x45, 0xFF, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00,
    0x00, 0xFF, 0xFF, 0xFF, 0x00, 0xD6, 0x02, 0x8F, 0x7B, 0x00, 0x00, 0x00, 0x04, 0x74, 0x52, 0x4E,
    0x53, 0xFF, 0x00, 0xFF, 0x80, 0x13, 0x0A, 0x1E, 0x39, 0x00, 0x00, 0x00, 0x0C, 0x49, 0x44, 0x41,
    0x54, 0x78, 0x9C, 0x63, 0x10, 0x60, 0xD8, 0x00, 0x00, 0x00, 0xE4, 0x00, 0xC1, 0x27, 0xA8, 0xE8,
    0x57, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

constexpr std::uint32_t IMAGE_WIDTH = 16;
constexpr std::uint32_t IMAGE_HEIGHT = 16;

std::vector<std::uint8_t> RgbPng() {
    std::vector<std::uint8_t> rgb(IMAGE_WIDTH * IMAGE_HEIGHT * 3);
    for (std::size_t i = 0; i < rgb.size(); ++i) rgb[i] = static_cast<std::uint8_t>(10 + i * 13);
    return Decoder::Png::Encode(rgb, IMAGE_WIDTH, IMAGE_HEIGHT, 3);
}

void DecodeDirect(void* handle, const std::vector<std::uint8_t>& png, std::vector<std::uint8_t>& image, PngDecImageInfo& info) {
    PngDecDecodeParam param{};
    param.png_mem_addr = png.data();
    param.image_mem_addr = image.data();
    param.png_mem_size = static_cast<std::uint32_t>(png.size());
    param.image_mem_size = static_cast<std::uint32_t>(image.size());
    param.pixel_format = 0;
    param.alpha_value = 0x77;
    const std::int32_t result = scePngDecDecode(handle, &param, &info);
    Require(result == static_cast<std::int32_t>((IMAGE_WIDTH << 16) | IMAGE_HEIGHT));
}

void CheckShortIdat() {
    constexpr auto decodeError = static_cast<std::int32_t>(0x80690012);
    const std::vector<std::uint8_t> rgb = {1, 2, 3, 4, 5, 6};
    auto png = Decoder::Png::Encode(rgb, 1, 2, 3, {0, Decoder::Png::FILTER_NONE});
    constexpr std::size_t idatStart = 8 + 12 + 13 + 8;
    constexpr std::size_t storedBlockHeader = 2 + 5;
    constexpr std::size_t filteredRowSize = 4;
    Require(png.size() > idatStart + storedBlockHeader + filteredRowSize);
    png.resize(idatStart + storedBlockHeader + filteredRowSize);
    TestDecoder decoder(1);
    Source source{&png};
    PngDecInputControlParam param{};
    param.input = &ReadChunk;
    param.input_argument = &source;
    param.operation = 0x10;
    PngDecImageInfo info{};
    Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == 0);
    Require(info.image_width == 1 && info.image_height == 2);

    std::vector<std::uint8_t> output(16, 0xCC);
    param.operation = 0x20;
    param.image_mem_addr = output.data();
    param.image_mem_size = static_cast<std::uint32_t>(output.size());
    param.image_pitch = 8;
    param.pixel_format = 1;
    param.alpha_value = 0x77;
    Require(scePngDecDecodeWithInputControl(decoder.handle, &param, nullptr) == decodeError);
    const std::vector<std::uint8_t> expected = {3, 2, 1, 0x77, 0xCC, 0xCC, 0xCC, 0xCC,
                                                0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC};
    Require(output == expected);
}

void CheckGuestMemory(const std::vector<std::uint8_t>& png, const std::vector<std::uint8_t>& expectedImage) {
    constexpr auto invalidAddr = static_cast<std::int32_t>(0x80690001);
    constexpr auto invalidHandle = static_cast<std::int32_t>(0x80690004);
    TestDecoder decoder(IMAGE_WIDTH);
    Source source{&png};
    PngDecInputControlParam param{};
    param.input = &ReadChunk;
    param.input_argument = &source;
    param.operation = 0x10;
    PngDecImageInfo info{};
    GuardedPage parameters;
    for (const std::size_t readable : {std::size_t{0}, sizeof(param) - 8}) {
        auto* address = parameters.End(readable);
        if (readable != 0) std::memcpy(address, &param, readable);
        const auto* guestParam = reinterpret_cast<const PngDecInputControlParam*>(address);
        Require(scePngDecDecodeWithInputControl(nullptr, guestParam, &info) == invalidHandle);
        Require(scePngDecDecodeWithInputControl(decoder.handle, guestParam, &info) == invalidAddr);
        Require(source.calls == 0);
    }
    auto* guestParam = reinterpret_cast<PngDecInputControlParam*>(parameters.End(sizeof(param)));
    std::memcpy(guestParam, &param, sizeof(param));
    parameters.Protect(true);
    Require(scePngDecDecodeWithInputControl(decoder.handle, guestParam, &info) == 0);
    Require(info.image_width == IMAGE_WIDTH && info.image_height == IMAGE_HEIGHT);

    GuardedPage output;
    for (const std::size_t writable : {std::size_t{0}, sizeof(info) / 2}) {
        source.offset = 0;
        source.calls = 0;
        auto* guestInfo = reinterpret_cast<PngDecImageInfo*>(output.End(writable));
        Require(scePngDecDecodeWithInputControl(decoder.handle, &param, guestInfo) == invalidAddr);
        Require(source.calls > 0);
    }
    auto* guestInfo = reinterpret_cast<PngDecImageInfo*>(output.End(sizeof(info)));
    std::memset(guestInfo, 0xA5, sizeof(info));
    output.Protect(true);
    source.offset = 0;
    Require(scePngDecDecodeWithInputControl(decoder.handle, &param, guestInfo) == invalidAddr);
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(guestInfo);
    Require(std::all_of(bytes, bytes + sizeof(info), [](auto byte) { return byte == 0xA5; }));

    source.offset = 0;
    source.errorAt = 0;
    Require(scePngDecDecodeWithInputControl(decoder.handle, &param, guestInfo) == -123);
    Require(std::all_of(bytes, bytes + sizeof(info), [](auto byte) { return byte == 0xA5; }));
    source.errorAt = -1;
    source.offset = 0;
    const std::vector<std::uint8_t> truncated(png.begin(), png.begin() + 10);
    source.png = &truncated;
    Require(scePngDecDecodeWithInputControl(decoder.handle, &param, guestInfo) == static_cast<std::int32_t>(0x80690010));
    Require(std::all_of(bytes, bytes + sizeof(info), [](auto byte) { return byte == 0xA5; }));

    output.Protect(false);
    source.png = &png;
    source.offset = 0;
    Require(scePngDecDecodeWithInputControl(decoder.handle, &param, guestInfo) == 0);
    Require(guestInfo->image_width == IMAGE_WIDTH && guestInfo->image_height == IMAGE_HEIGHT);
    Require(output.End(sizeof(info) + 1)[0] == 0xA5);
    std::vector<std::uint8_t> image(expectedImage.size(), 0);
    param.operation = 0x20;
    param.image_mem_addr = image.data();
    param.image_mem_size = static_cast<std::uint32_t>(image.size());
    param.alpha_value = 0x77;
    parameters.Protect(false);
    std::memcpy(guestParam, &param, sizeof(param));
    parameters.Protect(true);
    Require(scePngDecDecodeWithInputControl(decoder.handle, guestParam, guestInfo) == static_cast<std::int32_t>((IMAGE_WIDTH << 16) | IMAGE_HEIGHT));
    Require(image == expectedImage);
}

std::vector<std::uint8_t> WithBoundaryChunk(const std::vector<std::uint8_t>& png) {
    std::vector<std::uint8_t> data(2048, 0xA5);
    const std::uint8_t trailer[] = {0, 0, 0, 0, 'I', 'E', 'N', 'D', 0xAE, 0x42, 0x60, 0x82};
    std::copy(std::begin(trailer), std::end(trailer), data.begin());
    std::vector<std::uint8_t> chunk;
    const auto append32 = [&chunk](std::uint32_t value) {
        for (int shift = 24; shift >= 0; shift -= 8) chunk.push_back(static_cast<std::uint8_t>(value >> shift));
    };
    append32(static_cast<std::uint32_t>(data.size()));
    chunk.insert(chunk.end(), {'t', 'e', 'S', 't'});
    chunk.insert(chunk.end(), data.begin(), data.end());
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t offset = 4; offset < chunk.size(); ++offset) {
        crc ^= chunk[offset];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320u : 0u);
    }
    append32(~crc);
    std::vector<std::uint8_t> result;
    result.reserve(png.size() + chunk.size());
    result.insert(result.end(), png.begin(), png.end() - 12);
    result.insert(result.end(), chunk.begin(), chunk.end());
    result.insert(result.end(), png.end() - 12, png.end());
    return result;
}

void CheckImageBoundary(const std::vector<std::uint8_t>& png, std::size_t chunkSize, bool trailingBytes = false) {
    TestDecoder decoder(2);
    std::vector<std::uint8_t> input = png;
    if (trailingBytes) input.insert(input.end(), 29, 0xA5);
    Source source{&input};
    source.chunkSize = chunkSize;
    source.errorAt = static_cast<std::int32_t>(png.size());
    PngDecInputControlParam param{};
    param.input = &ReadChunk;
    param.input_argument = &source;
    param.operation = 0x10;
    PngDecImageInfo info{};
    Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == 0);
    Require(info.image_width == 2 && info.image_height == 2 && info.color_space == 4 && info.image_flag == 2);
    alignas(4) std::uint8_t image[16] = {};
    param.operation = 0x20;
    param.image_mem_addr = image;
    param.image_mem_size = sizeof(image);
    Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == (2 << 16 | 2));
    const std::uint8_t expected[] = {255, 0, 0, 255, 0, 255, 0, 0, 0, 0, 255, 255, 255, 255, 0, 128};
    Require(std::equal(std::begin(image), std::end(image), std::begin(expected)));
    Require(source.calls == (png.size() + chunkSize - 1) / chunkSize);
    const std::size_t calls = source.calls;
    Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == (2 << 16 | 2));
    Require(source.calls == calls);
    Require(std::equal(std::begin(image), std::end(image), std::begin(expected)));
}

void CheckHeaderBeforePayload(const std::vector<std::uint8_t>& png, const std::vector<std::uint8_t>& expectedImage) {
    constexpr std::size_t headerSize = 8 + 25 + 8;
    Require(png.size() > headerSize && std::memcmp(png.data() + headerSize - 4, "IDAT", 4) == 0);
    for (const std::size_t chunkSize : {std::size_t{1}, headerSize}) {
        TestDecoder decoder(IMAGE_WIDTH);
        Source source{&png, 0, chunkSize, static_cast<std::int32_t>(headerSize)};
        PngDecInputControlParam param{};
        param.input = &ReadChunk;
        param.input_argument = &source;
        param.operation = 0x10;
        PngDecImageInfo info{};
        Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == 0);
        Require(info.image_width == IMAGE_WIDTH && info.image_height == IMAGE_HEIGHT);
        Require(source.offset == headerSize && source.calls == headerSize / chunkSize);

        source.errorAt = -1;
        std::vector<std::uint8_t> image(expectedImage.size());
        param.operation = 0x20;
        param.image_mem_addr = image.data();
        param.image_mem_size = static_cast<std::uint32_t>(image.size());
        param.alpha_value = 0x77;
        Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == (IMAGE_WIDTH << 16 | IMAGE_HEIGHT));
        Require(image == expectedImage);
    }
}

std::int32_t APS5_VABI ReadBody(PngDecInputChunk* chunk, void* argument) {
    auto* source = static_cast<Source*>(argument);
    source->errorAt = -1;
    return ReadChunk(chunk, source);
}

void CheckDecodeSource(const std::vector<std::uint8_t>& png, const std::vector<std::uint8_t>& expectedImage) {
    TestDecoder decoder(IMAGE_WIDTH);
    Source header{&png, 0, 1};
    PngDecInputControlParam param{};
    param.input = &ReadChunk;
    param.input_argument = &header;
    param.operation = 0x10;
    PngDecImageInfo info{};
    Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == 0);
    const auto calls = header.calls;
    header.errorAt = 0;

    Source body{&png, header.offset, 5, 0};
    std::vector<std::uint8_t> image(expectedImage.size());
    param.operation = 0x20;
    param.input = &ReadBody;
    param.input_argument = &body;
    param.image_mem_addr = image.data();
    param.image_mem_size = static_cast<std::uint32_t>(image.size());
    param.alpha_value = 0x77;
    Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == (IMAGE_WIDTH << 16 | IMAGE_HEIGHT));
    Require(header.calls == calls && body.offset == png.size());
    Require(image == expectedImage);
}

void CheckRefillRetry(const std::vector<std::uint8_t>& png, const std::vector<std::uint8_t>& expectedImage) {
    TestDecoder decoder(IMAGE_WIDTH);
    Source source{&png, 0, 1};
    PngDecInputControlParam param{};
    param.input = &ReadChunk;
    param.input_argument = &source;
    param.operation = 0x10;
    PngDecImageInfo info{};
    Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == 0);

    source.errorAt = static_cast<std::int32_t>(source.offset + 5);
    std::vector<std::uint8_t> image(expectedImage.size(), 0xCC);
    param.operation = 0x20;
    param.image_mem_addr = image.data();
    param.image_mem_size = static_cast<std::uint32_t>(image.size());
    param.alpha_value = 0x77;
    Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == -123);
    Require(std::all_of(image.begin(), image.end(), [](auto byte) { return byte == 0xCC; }));

    source.errorAt = -1;
    Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == (IMAGE_WIDTH << 16 | IMAGE_HEIGHT));
    Require(image == expectedImage);
}

void CheckIncompleteBoundary(const std::vector<std::uint8_t>& png, bool callbackError) {
    const std::vector<std::uint8_t> truncated(png.begin(), png.end() - 1);
    TestDecoder decoder(2);
    Source source{&truncated};
    source.chunkSize = 1;
    if (callbackError) source.errorAt = static_cast<std::int32_t>(truncated.size());
    PngDecInputControlParam param{};
    param.input = &ReadChunk;
    param.input_argument = &source;
    param.operation = 0x10;
    PngDecImageInfo info{};
    Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == 0);
    alignas(4) std::uint8_t image[16] = {};
    param.operation = 0x20;
    param.image_mem_addr = image;
    param.image_mem_size = sizeof(image);
    Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info)
        == (callbackError ? -123 : static_cast<std::int32_t>(0x80690012)));
}

void CheckUnreadableChunk(const std::vector<std::uint8_t>& png) {
    constexpr auto invalidAddr = static_cast<std::int32_t>(0x80690001);
    GuardedPage page;
    std::memcpy(page.End(8), png.data(), 8);
    for (const void* address : {reinterpret_cast<const void*>(static_cast<std::uintptr_t>(0x10)), static_cast<const void*>(page.End(8))}) {
        TestDecoder decoder(IMAGE_WIDTH);
        UnreadableChunk source{address};
        PngDecInputControlParam param{};
        param.input = &UnmappedChunk;
        param.input_argument = &source;
        param.operation = 0x10;
        PngDecImageInfo info{};
        errno = 71;
        Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == invalidAddr);
        Require(errno == 71);
        Require(source.calls == 1);
        Require(scePngDecDelete(decoder.handle) == 0);
        decoder.handle = nullptr;
    }
}

template<typename TFunction>
bool ThrowsRuntimeError(TFunction function) {
    try {
        function();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void AppendTestChunk(std::vector<std::uint8_t>& output, const char* type, std::span<const std::uint8_t> data, bool corruptCrc = false) {
    const auto append32 = [&output](std::uint32_t value) {
        for (int shift = 24; shift >= 0; shift -= 8) output.push_back(static_cast<std::uint8_t>(value >> shift));
    };
    const std::size_t crcStart = output.size() + 4;
    append32(static_cast<std::uint32_t>(data.size()));
    output.insert(output.end(), type, type + 4);
    output.insert(output.end(), data.begin(), data.end());
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t i = crcStart; i < output.size(); ++i) {
        crc ^= output[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320u : 0u);
    }
    append32((~crc) ^ (corruptCrc ? 1u : 0u));
}

void CheckFailedParseDropsStream(const std::vector<std::uint8_t>& png, const std::vector<std::uint8_t>& expectedImage) {
    constexpr auto invalidAddr = static_cast<std::int32_t>(0x80690001);
    constexpr auto invalidData = static_cast<std::int32_t>(0x80690010);
    const std::vector<std::uint8_t> truncated(png.begin(), png.begin() + 10);
    GuardedPage output;
    auto* guestInfo = reinterpret_cast<PngDecImageInfo*>(output.End(sizeof(PngDecImageInfo)));
    std::memset(guestInfo, 0xA5, sizeof(PngDecImageInfo));
    output.Protect(true);

    for (const bool preParsed : {false, true}) {
        for (const int failure : {0, 1, 2}) {
            TestDecoder decoder(IMAGE_WIDTH);
            Source validSource{&png};
            PngDecInputControlParam parse{};
            parse.input = &ReadChunk;
            parse.input_argument = &validSource;
            parse.operation = 0x10;
            PngDecImageInfo info{};
            if (preParsed) {
                Require(scePngDecDecodeWithInputControl(decoder.handle, &parse, &info) == 0);
                Require(info.image_width == IMAGE_WIDTH && info.image_height == IMAGE_HEIGHT);
            }

            Source failSource{};
            PngDecInputControlParam failParam{};
            failParam.input = &ReadChunk;
            failParam.input_argument = &failSource;
            failParam.operation = 0x10;
            if (failure == 0) {
                failSource = Source{&png, 0, 5, 0};
                Require(scePngDecDecodeWithInputControl(decoder.handle, &failParam, preParsed ? &info : guestInfo) == -123);
            } else if (failure == 1) {
                failSource = Source{&truncated};
                Require(scePngDecDecodeWithInputControl(decoder.handle, &failParam, preParsed ? &info : guestInfo) == invalidData);
            } else {
                failSource = Source{&png};
                Require(scePngDecDecodeWithInputControl(decoder.handle, &failParam, guestInfo) == invalidAddr);
            }
            std::vector<std::uint8_t> image(expectedImage.size(), 0xCC);
            PngDecInputControlParam decode{};
            decode.input = &ReadChunk;
            decode.input_argument = preParsed ? &validSource : &failSource;
            decode.operation = 0x20;
            decode.image_mem_addr = image.data();
            decode.image_mem_size = static_cast<std::uint32_t>(image.size());
            decode.alpha_value = 0x77;
            Require(ThrowsRuntimeError([&] { scePngDecDecodeWithInputControl(decoder.handle, &decode, preParsed ? &info : nullptr); }));
            Require(std::all_of(image.begin(), image.end(), [](std::uint8_t byte) { return byte == 0xCC; }));

            Source recoverySource{&png};
            parse.input_argument = &recoverySource;
            Require(scePngDecDecodeWithInputControl(decoder.handle, &parse, &info) == 0);
            decode.input_argument = &recoverySource;
            Require(scePngDecDecodeWithInputControl(decoder.handle, &decode, &info) == static_cast<std::int32_t>((IMAGE_WIDTH << 16) | IMAGE_HEIGHT));
            Require(image == expectedImage);
        }
    }
}

struct BlockingSource {
    Source source{};
    std::mutex mutex;
    std::condition_variable ready;
    std::size_t blockOnCall = 1;
    bool entered = false;
    bool release = false;
};

std::int32_t APS5_VABI ReadBlockingChunk(PngDecInputChunk* chunk, void* argument) {
    auto* state = static_cast<BlockingSource*>(argument);
    if (state->source.calls + 1 == state->blockOnCall) {
        std::unique_lock lock(state->mutex);
        state->entered = true;
        state->ready.notify_all();
        state->ready.wait(lock, [&] { return state->release; });
    }
    return ReadChunk(&*chunk, &state->source);
}

void CheckConcurrentParseThrows(const std::vector<std::uint8_t>& png, const std::vector<std::uint8_t>& expectedImage) {
    const auto runBlocking = [&](void* handle, PngDecInputControlParam param, BlockingSource& blocker, auto&& checkWhileBusy) {
        PngDecImageInfo info{};
        std::int32_t result = -1;
        bool workerThrew = false;
        std::thread worker([&] {
            try {
                result = scePngDecDecodeWithInputControl(handle, &param, &info);
            } catch (const std::runtime_error&) {
                workerThrew = true;
            }
        });
        {
            std::unique_lock lock(blocker.mutex);
            blocker.ready.wait(lock, [&] { return blocker.entered; });
        }
        checkWhileBusy();
        {
            std::lock_guard lock(blocker.mutex);
            blocker.release = true;
            blocker.ready.notify_all();
        }
        worker.join();
        Require(!workerThrew);
        return result;
    };

    {
        TestDecoder decoder(IMAGE_WIDTH);
        BlockingSource first{};
        first.source = Source{&png, 0, 5};
        PngDecInputControlParam parse{};
        parse.input = &ReadBlockingChunk;
        parse.input_argument = &first;
        parse.operation = 0x10;
        const std::int32_t firstResult = runBlocking(decoder.handle, parse, first, [&] {
            Source secondSource{&png};
            PngDecInputControlParam second{};
            second.input = &ReadChunk;
            second.input_argument = &secondSource;
            second.operation = 0x10;
            PngDecImageInfo secondInfo{};
            Require(ThrowsRuntimeError([&] { scePngDecDecodeWithInputControl(decoder.handle, &second, &secondInfo); }));
            Require(secondSource.calls == 0);

            std::vector<std::uint8_t> image(expectedImage.size(), 0xCC);
            second.operation = 0x20;
            second.image_mem_addr = image.data();
            second.image_mem_size = static_cast<std::uint32_t>(image.size());
            Require(ThrowsRuntimeError([&] { scePngDecDecodeWithInputControl(decoder.handle, &second, nullptr); }));
        });
        Require(firstResult == 0);

        std::vector<std::uint8_t> image(expectedImage.size(), 0xCC);
        PngDecInputControlParam decode{};
        decode.input = &ReadChunk;
        decode.input_argument = &first.source;
        decode.operation = 0x20;
        decode.image_mem_addr = image.data();
        decode.image_mem_size = static_cast<std::uint32_t>(image.size());
        decode.alpha_value = 0x77;
        Require(scePngDecDecodeWithInputControl(decoder.handle, &decode, nullptr) == static_cast<std::int32_t>((IMAGE_WIDTH << 16) | IMAGE_HEIGHT));
        Require(image == expectedImage);
    }

    {
        TestDecoder decoder(IMAGE_WIDTH);
        Source initial{&png};
        PngDecInputControlParam parse{};
        parse.input = &ReadChunk;
        parse.input_argument = &initial;
        parse.operation = 0x10;
        PngDecImageInfo info{};
        Require(scePngDecDecodeWithInputControl(decoder.handle, &parse, &info) == 0);

        const std::vector<std::uint8_t> secondPng(std::begin(PALETTE_TRNS), std::end(PALETTE_TRNS));
        BlockingSource second{};
        second.source = Source{&secondPng, 0, 5};
        parse.input = &ReadBlockingChunk;
        parse.input_argument = &second;
        const std::int32_t secondResult = runBlocking(decoder.handle, parse, second, [&] {
            Source thirdSource{&png};
            PngDecInputControlParam third{};
            third.input = &ReadChunk;
            third.input_argument = &thirdSource;
            third.operation = 0x10;
            PngDecImageInfo thirdInfo{};
            Require(ThrowsRuntimeError([&] { scePngDecDecodeWithInputControl(decoder.handle, &third, &thirdInfo); }));
            Require(thirdSource.calls == 0);
        });
        Require(secondResult == 0);

        std::vector<std::uint8_t> secondImage(16, 0xCC);
        PngDecInputControlParam decode{};
        decode.input = &ReadChunk;
        decode.input_argument = &second.source;
        decode.operation = 0x20;
        decode.image_mem_addr = secondImage.data();
        decode.image_mem_size = static_cast<std::uint32_t>(secondImage.size());
        decode.alpha_value = 0x77;
        PngDecImageInfo decodedInfo{};
        Require(scePngDecDecodeWithInputControl(decoder.handle, &decode, &decodedInfo) == (2 << 16 | 2));
        Require(decodedInfo.image_width == 2 && decodedInfo.image_height == 2);
        const std::vector<std::uint8_t> expectedSecond = {255, 0, 0, 255, 0, 255, 0, 0, 0, 0, 255, 255, 255, 255, 0, 128};
        Require(secondImage == expectedSecond);
    }

    {
        TestDecoder decoder(IMAGE_WIDTH);
        BlockingSource source{};
        source.source = Source{&png, 0, 5};
        PngDecInputControlParam parse{};
        parse.input = &ReadChunk;
        parse.input_argument = &source.source;
        parse.operation = 0x10;
        PngDecImageInfo info{};
        Require(scePngDecDecodeWithInputControl(decoder.handle, &parse, &info) == 0);

        source.blockOnCall = source.source.calls + 1;
        std::vector<std::uint8_t> image(expectedImage.size(), 0xCC);
        PngDecInputControlParam decode{};
        decode.input = &ReadBlockingChunk;
        decode.input_argument = &source;
        decode.operation = 0x20;
        decode.image_mem_addr = image.data();
        decode.image_mem_size = static_cast<std::uint32_t>(image.size());
        decode.alpha_value = 0x77;
        const std::int32_t decodeResult = runBlocking(decoder.handle, decode, source, [&] {
            Source rivalSource{&png};
            PngDecInputControlParam rival{};
            rival.input = &ReadChunk;
            rival.input_argument = &rivalSource;
            rival.operation = 0x10;
            PngDecImageInfo rivalInfo{};
            Require(ThrowsRuntimeError([&] { scePngDecDecodeWithInputControl(decoder.handle, &rival, &rivalInfo); }));
            Require(rivalSource.calls == 0);
        });
        Require(decodeResult == static_cast<std::int32_t>((IMAGE_WIDTH << 16) | IMAGE_HEIGHT));
        Require(image == expectedImage);
    }
}

void CheckReusedWorkMemory(const std::vector<std::uint8_t>& png, const std::vector<std::uint8_t>& expectedImage) {
    const PngDecCreateParam create{sizeof(PngDecCreateParam), 0, IMAGE_WIDTH};
    const std::int32_t memorySize = scePngDecQueryMemorySize(&create);
    Require(memorySize > 0);
    std::vector<std::uint8_t> work(static_cast<std::size_t>(memorySize));

    void* firstHandle = nullptr;
    Require(scePngDecCreate(&create, work.data(), static_cast<std::uint32_t>(work.size()), &firstHandle) == 0);
    Source firstSource{&png};
    PngDecInputControlParam parse{};
    parse.input = &ReadChunk;
    parse.input_argument = &firstSource;
    parse.operation = 0x10;
    PngDecImageInfo info{};
    Require(scePngDecDecodeWithInputControl(firstHandle, &parse, &info) == 0);

    void* secondHandle = nullptr;
    Require(scePngDecCreate(&create, work.data(), static_cast<std::uint32_t>(work.size()), &secondHandle) == 0);
    Require(secondHandle == firstHandle);

    std::vector<std::uint8_t> image(expectedImage.size(), 0xCC);
    Source secondSource{&png};
    PngDecInputControlParam decode{};
    decode.input = &ReadChunk;
    decode.input_argument = &secondSource;
    decode.operation = 0x20;
    decode.image_mem_addr = image.data();
    decode.image_mem_size = static_cast<std::uint32_t>(image.size());
    decode.alpha_value = 0x77;
    Require(ThrowsRuntimeError([&] { scePngDecDecodeWithInputControl(secondHandle, &decode, &info); }));
    Require(std::all_of(image.begin(), image.end(), [](std::uint8_t byte) { return byte == 0xCC; }));

    parse.input_argument = &secondSource;
    Require(scePngDecDecodeWithInputControl(secondHandle, &parse, &info) == 0);
    Require(scePngDecDecodeWithInputControl(secondHandle, &decode, &info) == static_cast<std::int32_t>((IMAGE_WIDTH << 16) | IMAGE_HEIGHT));
    Require(image == expectedImage);
    Require(scePngDecDelete(secondHandle) == 0);
}

void CheckStreamHeaderValidation(const std::vector<std::uint8_t>& rgbPng, const std::vector<std::uint8_t>& expectedRgbImage) {
    constexpr std::int32_t invalidData = static_cast<std::int32_t>(0x80690010);
    const std::vector<std::uint8_t> palette(std::begin(PALETTE_TRNS), std::end(PALETTE_TRNS));
    const auto parseWith = [](std::uint32_t maxWidth, const std::vector<std::uint8_t>& input, std::size_t chunkSize, PngDecImageInfo& info, Source& source) {
        TestDecoder decoder(maxWidth);
        source = Source{&input, 0, chunkSize};
        PngDecInputControlParam param{};
        param.input = &ReadChunk;
        param.input_argument = &source;
        param.operation = 0x10;
        return scePngDecDecodeWithInputControl(decoder.handle, &param, &info);
    };

    PngDecImageInfo info{};
    Source source{};

    std::vector<std::uint8_t> oversizedChunk(palette.begin(), palette.begin() + 33);
    oversizedChunk.insert(oversizedChunk.end(), {0x80, 0x00, 0x00, 0x00, 't', 'E', 'X', 't'});
    oversizedChunk.insert(oversizedChunk.end(), 4096, 0);
    Require(parseWith(2, oversizedChunk, 64, info, source) == invalidData);
    Require(source.calls <= 2 && source.offset <= 128);

    std::vector<std::uint8_t> invalidType(palette.begin(), palette.begin() + 33);
    invalidType.insert(invalidType.end(), {0x00, 0x00, 0x00, 0x01, 'a', 'B', '1', 'd'});
    invalidType.insert(invalidType.end(), 4096, 0);
    Require(parseWith(2, invalidType, 64, info, source) == invalidData);
    Require(source.calls <= 2 && source.offset <= 128);

    std::vector<std::uint8_t> badHeaderCrc = palette;
    badHeaderCrc[32] ^= 1u;
    badHeaderCrc.insert(badHeaderCrc.end(), 4096, 0);
    Require(parseWith(2, badHeaderCrc, 8, info, source) == invalidData);
    Require(source.offset <= 64);

    std::vector<std::uint8_t> zeroWidthHeader(palette.begin(), palette.begin() + 8);
    std::vector<std::uint8_t> ihdr(palette.begin() + 16, palette.begin() + 29);
    std::fill(ihdr.begin(), ihdr.begin() + 4, 0);
    AppendTestChunk(zeroWidthHeader, "IHDR", ihdr);
    zeroWidthHeader.insert(zeroWidthHeader.end(), palette.begin() + 33, palette.end());
    zeroWidthHeader.insert(zeroWidthHeader.end(), 4096, 0);
    Require(parseWith(2, zeroWidthHeader, 8, info, source) == invalidData);
    Require(source.offset <= 64);

    std::vector<std::uint8_t> secondIhdr(palette.begin(), palette.begin() + 33);
    secondIhdr.insert(secondIhdr.end(), palette.begin() + 8, palette.begin() + 33);
    secondIhdr.insert(secondIhdr.end(), 4096, 0);
    Require(parseWith(2, secondIhdr, 8, info, source) == invalidData);
    Require(source.offset <= 128);

    std::vector<std::uint8_t> missingPalette(palette.begin(), palette.begin() + 33);
    missingPalette.insert(missingPalette.end(), palette.begin() + 57, palette.end());
    Require(parseWith(2, missingPalette, 7, info, source) == invalidData);

    std::vector<std::uint8_t> shortPalette(palette.begin(), palette.begin() + 33);
    const std::vector<std::uint8_t> tenPalette(10, 0x11);
    AppendTestChunk(shortPalette, "PLTE", tenPalette);
    shortPalette.insert(shortPalette.end(), 4096, 0);
    Require(parseWith(2, shortPalette, 7, info, source) == invalidData);
    Require(source.offset <= 128);

    std::vector<std::uint8_t> hugePalette(palette.begin(), palette.begin() + 33);
    hugePalette.insert(hugePalette.end(), {0x00, 0x10, 0x00, 0x00, 'P', 'L', 'T', 'E'});
    hugePalette.insert(hugePalette.end(), 4096, 0);
    Require(parseWith(2, hugePalette, 7, info, source) == invalidData);
    Require(source.offset <= 128);

    struct InvalidPalette {
        std::uint8_t colorType;
        std::uint8_t length;
    };
    constexpr InvalidPalette invalidPalettes[] = {{0, 3}, {2, 4}, {3, 0}, {4, 3}, {6, 4}};
    for (const auto [colorType, length] : invalidPalettes) {
        std::vector<std::uint8_t> header(rgbPng.begin(), rgbPng.begin() + 8);
        std::vector<std::uint8_t> fields(rgbPng.begin() + 16, rgbPng.begin() + 29);
        fields[9] = colorType;
        AppendTestChunk(header, "IHDR", fields);
        header.insert(header.end(), {0, 0, 0, length, 'P', 'L', 'T', 'E'});
        TestDecoder decoder(IMAGE_WIDTH);
        Source input{&header, 0, header.size(), static_cast<std::int32_t>(header.size())};
        PngDecInputControlParam param{};
        param.operation = 0x10;
        param.input = &ReadChunk;
        param.input_argument = &input;
        Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == invalidData);
        Require(input.calls == 1);
    }

    std::vector<std::uint8_t> badPaletteCrc = palette;
    badPaletteCrc[56] ^= 1u;
    badPaletteCrc.insert(badPaletteCrc.end(), 4096, 0);
    Require(parseWith(2, badPaletteCrc, 7, info, source) == invalidData);
    Require(source.offset <= 128);

    std::vector<std::uint8_t> duplicatePalette(palette.begin(), palette.begin() + 57);
    duplicatePalette.insert(duplicatePalette.end(), palette.begin() + 33, palette.end());
    duplicatePalette.insert(duplicatePalette.end(), 4096, 0);
    Require(parseWith(2, duplicatePalette, 7, info, source) == invalidData);
    Require(source.offset <= 128);

    std::vector<std::uint8_t> endBeforeIdat(palette.begin(), palette.begin() + 33);
    AppendTestChunk(endBeforeIdat, "IEND", {});
    endBeforeIdat.insert(endBeforeIdat.end(), 4096, 0);
    Require(parseWith(2, endBeforeIdat, 7, info, source) == invalidData);
    Require(source.offset <= 128);

    std::vector<std::uint8_t> unknownCritical(palette.begin(), palette.begin() + 33);
    const std::vector<std::uint8_t> criticalPayload = {1, 2, 3, 4};
    AppendTestChunk(unknownCritical, "CRIT", criticalPayload);
    unknownCritical.insert(unknownCritical.end(), 4096, 0);
    Require(parseWith(2, unknownCritical, 7, info, source) == invalidData);
    Require(source.offset <= 128);

    const std::vector<std::uint8_t> truncatedChunkHeader(palette.begin(), palette.begin() + 37);
    Require(parseWith(2, truncatedChunkHeader, 7, info, source) == invalidData);

    const std::vector<std::uint8_t> truncatedPalette(palette.begin(), palette.begin() + 45);
    Require(parseWith(2, truncatedPalette, 7, info, source) == invalidData);

    const std::vector<std::uint8_t> truncatedTrns(palette.begin(), palette.begin() + 68);
    Require(parseWith(2, truncatedTrns, 7, info, source) == invalidData);

    const std::vector<std::uint8_t> shortSignature = {0x89, 0x50, 0x4E, 0x47};
    Require(parseWith(2, shortSignature, 7, info, source) == invalidData);

    std::vector<std::uint8_t> badTrnsCrc = palette;
    badTrnsCrc[72] ^= 1u;
    {
        TestDecoder paletteDecoder(2);
        Source trnsSource{&badTrnsCrc, 0, 5};
        PngDecInputControlParam trnsParam{};
        trnsParam.input = &ReadChunk;
        trnsParam.input_argument = &trnsSource;
        trnsParam.operation = 0x10;
        PngDecImageInfo trnsInfo{};
        Require(scePngDecDecodeWithInputControl(paletteDecoder.handle, &trnsParam, &trnsInfo) == 0);
        Require(trnsInfo.color_space == 4 && trnsInfo.image_flag == 0);
        std::vector<std::uint8_t> trnsImage(16, 0);
        trnsParam.operation = 0x20;
        trnsParam.image_mem_addr = trnsImage.data();
        trnsParam.image_mem_size = static_cast<std::uint32_t>(trnsImage.size());
        trnsParam.alpha_value = 0xFF;
        Require(scePngDecDecodeWithInputControl(paletteDecoder.handle, &trnsParam, &trnsInfo) == (2 << 16 | 2));
        const std::vector<std::uint8_t> expectedOpaque = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 0, 255};
        Require(trnsImage == expectedOpaque);
    }

    std::vector<std::uint8_t> badThenGoodTrns(badTrnsCrc.begin(), badTrnsCrc.begin() + 73);
    badThenGoodTrns.insert(badThenGoodTrns.end(), palette.begin() + 57, palette.end());
    {
        TestDecoder paletteDecoder(2);
        Source trnsSource{&badThenGoodTrns, 0, 5};
        PngDecInputControlParam trnsParam{};
        trnsParam.input = &ReadChunk;
        trnsParam.input_argument = &trnsSource;
        trnsParam.operation = 0x10;
        PngDecImageInfo trnsInfo{};
        Require(scePngDecDecodeWithInputControl(paletteDecoder.handle, &trnsParam, &trnsInfo) == 0);
        Require(trnsInfo.color_space == 4 && trnsInfo.image_flag == 2);
        std::vector<std::uint8_t> trnsImage(16, 0);
        trnsParam.operation = 0x20;
        trnsParam.image_mem_addr = trnsImage.data();
        trnsParam.image_mem_size = static_cast<std::uint32_t>(trnsImage.size());
        trnsParam.alpha_value = 0xFF;
        Require(scePngDecDecodeWithInputControl(paletteDecoder.handle, &trnsParam, &trnsInfo) == (2 << 16 | 2));
        const std::vector<std::uint8_t> expectedTransparent = {255, 0, 0, 255, 0, 255, 0, 0, 0, 0, 255, 255, 255, 255, 0, 128};
        Require(trnsImage == expectedTransparent);
    }

    std::vector<std::uint8_t> trnsBeforePlte(palette.begin(), palette.begin() + 33);
    trnsBeforePlte.insert(trnsBeforePlte.end(), palette.begin() + 57, palette.begin() + 73);
    trnsBeforePlte.insert(trnsBeforePlte.end(), palette.begin() + 33, palette.begin() + 57);
    trnsBeforePlte.insert(trnsBeforePlte.end(), palette.begin() + 73, palette.end());
    Require(parseWith(2, trnsBeforePlte, 5, info, source) == 0);
    Require(info.color_space == 4 && info.image_flag == 0);

    std::vector<std::uint8_t> badRgbTrns(rgbPng.begin(), rgbPng.begin() + 33);
    const std::vector<std::uint8_t> fourBytes = {0, 1, 0, 2};
    AppendTestChunk(badRgbTrns, "tRNS", fourBytes);
    badRgbTrns.insert(badRgbTrns.end(), rgbPng.begin() + 33, rgbPng.end());
    Require(parseWith(IMAGE_WIDTH, badRgbTrns, 7, info, source) == 0);
    Require(info.color_space == 3 && info.image_flag == 0);

    std::vector<std::uint8_t> textBeforeHeader(rgbPng.begin(), rgbPng.begin() + 8);
    const std::vector<std::uint8_t> textPayload = {'k', 0, 'v'};
    AppendTestChunk(textBeforeHeader, "tEXt", textPayload);
    textBeforeHeader.insert(textBeforeHeader.end(), rgbPng.begin() + 8, rgbPng.end());
    TestDecoder rgbDecoder(IMAGE_WIDTH);
    Source textSource{&textBeforeHeader, 0, 7};
    PngDecInputControlParam textParam{};
    textParam.input = &ReadChunk;
    textParam.input_argument = &textSource;
    textParam.operation = 0x10;
    PngDecImageInfo textInfo{};
    Require(scePngDecDecodeWithInputControl(rgbDecoder.handle, &textParam, &textInfo) == 0);
    Require(textInfo.image_width == IMAGE_WIDTH && textInfo.image_height == IMAGE_HEIGHT && textInfo.image_flag == 0);
    std::vector<std::uint8_t> decodedImage(expectedRgbImage.size(), 0);
    textParam.operation = 0x20;
    textParam.image_mem_addr = decodedImage.data();
    textParam.image_mem_size = static_cast<std::uint32_t>(decodedImage.size());
    textParam.alpha_value = 0x77;
    Require(scePngDecDecodeWithInputControl(rgbDecoder.handle, &textParam, &textInfo) == static_cast<std::int32_t>((IMAGE_WIDTH << 16) | IMAGE_HEIGHT));
    Require(decodedImage == expectedRgbImage);

    std::vector<std::uint8_t> largeAncillary(rgbPng.begin(), rgbPng.begin() + 33);
    std::vector<std::uint8_t> largeText(16384, 'x');
    largeText[1] = 0;
    AppendTestChunk(largeAncillary, "tEXt", largeText);
    AppendTestChunk(largeAncillary, "tEXt", largeText);
    largeAncillary.insert(largeAncillary.end(), rgbPng.begin() + 33, rgbPng.end());
    TestDecoder ancillaryDecoder(IMAGE_WIDTH);
    Source ancillarySource{&largeAncillary, 0, 16};
    PngDecInputControlParam ancillaryParam{};
    ancillaryParam.input = &ReadChunk;
    ancillaryParam.input_argument = &ancillarySource;
    ancillaryParam.operation = 0x10;
    PngDecImageInfo ancillaryInfo{};
    Require(scePngDecDecodeWithInputControl(ancillaryDecoder.handle, &ancillaryParam, &ancillaryInfo) == 0);
    Require(ancillaryInfo.image_width == IMAGE_WIDTH && ancillaryInfo.image_height == IMAGE_HEIGHT);
    Require(ancillarySource.offset < largeAncillary.size());
    std::vector<std::uint8_t> ancillaryImage(expectedRgbImage.size(), 0);
    ancillaryParam.operation = 0x20;
    ancillaryParam.image_mem_addr = ancillaryImage.data();
    ancillaryParam.image_mem_size = static_cast<std::uint32_t>(ancillaryImage.size());
    ancillaryParam.alpha_value = 0x77;
    Require(scePngDecDecodeWithInputControl(ancillaryDecoder.handle, &ancillaryParam, &ancillaryInfo) == static_cast<std::int32_t>((IMAGE_WIDTH << 16) | IMAGE_HEIGHT));
    Require(ancillaryImage == expectedRgbImage);
}

}

int main() {
    const std::vector<std::uint8_t> boundaryPng(std::begin(PALETTE_TRNS), std::end(PALETTE_TRNS));
    for (const std::size_t chunkSize : {std::size_t{1}, std::size_t{3}, std::size_t{7}, std::size_t{12}, std::size_t{1024}}) {
        CheckImageBoundary(boundaryPng, chunkSize);
        CheckImageBoundary(WithBoundaryChunk(boundaryPng), chunkSize);
    }
    CheckImageBoundary(boundaryPng, boundaryPng.size() + 29, true);
    CheckIncompleteBoundary(boundaryPng, false);
    CheckIncompleteBoundary(boundaryPng, true);

    const std::vector<std::uint8_t> png = RgbPng();
    constexpr std::uint32_t width = IMAGE_WIDTH;
    constexpr std::uint32_t height = IMAGE_HEIGHT;

    std::vector<std::uint8_t> expectedImage(width * height * 4, 0);
    PngDecImageInfo expectedInfo{};
    {
        TestDecoder decoder(width);
        DecodeDirect(decoder.handle, png, expectedImage, expectedInfo);
    }
    Require(expectedInfo.image_width == width && expectedInfo.image_height == height);
    Require(expectedInfo.color_space == 3 && expectedInfo.bit_depth == 8 && expectedInfo.image_flag == 0);

    CheckHeaderBeforePayload(png, expectedImage);
    CheckDecodeSource(png, expectedImage);
    CheckRefillRetry(png, expectedImage);
    CheckGuestMemory(png, expectedImage);
    CheckShortIdat();
    CheckUnreadableChunk(png);
    CheckReusedWorkMemory(png, expectedImage);
    CheckFailedParseDropsStream(png, expectedImage);
    CheckConcurrentParseThrows(png, expectedImage);
    CheckStreamHeaderValidation(png, expectedImage);

    TestDecoder decoder(width);
    std::vector<std::uint8_t> image(width * height * 4, 0);
    PngDecImageInfo info{};

    {
        Source source{&png};
        PngDecInputControlParam param{};
        param.input = &ReadChunk;
        param.input_argument = &source;
        param.operation = 0x10;
        Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == 0);
        Require(info.image_width == width && info.image_height == height);
        Require(info.color_space == 3 && info.bit_depth == 8 && info.image_flag == 0);
        Require(source.calls > 0);
        Require(source.offset < png.size());

        param.operation = 0x20;
        param.image_mem_addr = image.data();
        param.image_mem_size = static_cast<std::uint32_t>(image.size());
        param.pixel_format = 0;
        param.alpha_value = 0x77;
        PngDecImageInfo decodedInfo{};
        Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &decodedInfo) == static_cast<std::int32_t>((width << 16) | height));
        Require(decodedInfo.image_width == width && decodedInfo.image_height == height);
        Require(image == expectedImage);
    }

    {
        const std::vector<std::uint8_t> palette(std::begin(PALETTE_TRNS), std::end(PALETTE_TRNS));
        TestDecoder paletteDecoder(2);
        Source source{&palette};
        source.chunkSize = 3;
        PngDecInputControlParam param{};
        param.input = &ReadChunk;
        param.input_argument = &source;
        param.operation = 0x10;
        PngDecImageInfo paletteInfo{};
        Require(scePngDecDecodeWithInputControl(paletteDecoder.handle, &param, &paletteInfo) == 0);
        Require(paletteInfo.image_width == 2 && paletteInfo.image_height == 2);
        Require(paletteInfo.color_space == 4 && paletteInfo.bit_depth == 2);
        Require(paletteInfo.image_flag == 2);

        constexpr std::size_t paletteSize = 256 * 4;
        std::vector<std::uint8_t> indexedImage(paletteSize + 10, 0xCC);
        param.operation = 0x20;
        param.image_mem_addr = indexedImage.data();
        param.image_mem_size = static_cast<std::uint32_t>(indexedImage.size());
        param.image_pitch = 5;
        param.pixel_format = 132;
        Require(scePngDecDecodeWithInputControl(paletteDecoder.handle, &param, &paletteInfo) == (2 << 16 | 2));
        const std::uint8_t indexedPalette[] = {255, 0, 0, 255, 0, 255, 0, 0, 0, 0, 255, 255, 255, 255, 0, 128};
        Require(std::equal(std::begin(indexedPalette), std::end(indexedPalette), indexedImage.begin()));
        Require(std::all_of(indexedImage.begin() + sizeof(indexedPalette), indexedImage.begin() + paletteSize,
                            [](std::uint8_t byte) { return byte == 0xCC; }));
        const std::uint8_t paddedIndices[] = {0, 1, 0xCC, 0xCC, 0xCC, 2, 3, 0xCC, 0xCC, 0xCC};
        Require(std::equal(std::begin(paddedIndices), std::end(paddedIndices), indexedImage.begin() + paletteSize));
    }

    {
        Source source{&png};
        source.errorAt = 10;
        PngDecInputControlParam param{};
        param.input = &ReadChunk;
        param.input_argument = &source;
        param.operation = 0x10;
        Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == -123);
    }

    {
        const std::vector<std::uint8_t> truncated(png.begin(), png.begin() + 10);
        Source source{&truncated};
        PngDecInputControlParam param{};
        param.input = &ReadChunk;
        param.input_argument = &source;
        param.operation = 0x10;
        Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == static_cast<std::int32_t>(0x80690010));
    }

    {
        Source source{&png};
        PngDecInputControlParam param{};
        param.input = &ReadChunk;
        param.input_argument = &source;
        param.operation = 0x10;
        Require(scePngDecDecodeWithInputControl(decoder.handle, nullptr, &info) == static_cast<std::int32_t>(0x80690001));
        param.input = nullptr;
        Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == static_cast<std::int32_t>(0x80690001));
        param.input = &ReadChunk;
        param.operation = 0x30;
        Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == static_cast<std::int32_t>(0x80690003));
        param.operation = 0x10;
        param.reserved = 1;
        Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == static_cast<std::int32_t>(0x80690003));
        param.reserved = 0;
        Require(scePngDecDecodeWithInputControl(decoder.handle, &param, nullptr) == static_cast<std::int32_t>(0x80690001));
        param.operation = 0x20;
        Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == static_cast<std::int32_t>(0x80690001));
        param.image_mem_addr = image.data() + 1;
        param.image_mem_size = static_cast<std::uint32_t>(image.size() - 1);
        Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == static_cast<std::int32_t>(0x80690001));
        param.image_mem_addr = image.data();
        param.image_mem_size = 0;
        Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == static_cast<std::int32_t>(0x80690002));
        param.image_mem_size = static_cast<std::uint32_t>(image.size());
        param.pixel_format = 2;
        Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == static_cast<std::int32_t>(0x80690003));
        param.pixel_format = 0;
        param.alpha_value = 0x100;
        Require(scePngDecDecodeWithInputControl(decoder.handle, &param, &info) == static_cast<std::int32_t>(0x80690003));
    }

    alignas(16) std::uint8_t bogusHandle[16] = {};
    Require(scePngDecDecodeWithInputControl(bogusHandle, nullptr, nullptr) == static_cast<std::int32_t>(0x80690004));
}
