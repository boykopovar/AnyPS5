#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceJxr/libSceJxr.hpp"
#include "prx/libSceJxr/Factory.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>

extern "C" {
std::size_t JxrWmpRoundtripReferenceParameterSize();
void JxrWmpRoundtripReferenceParameters(void* value, std::int32_t spatial, std::uint8_t alphaMode, std::uint8_t quality);
std::int64_t JxrWmpRoundtripReferenceEncode(const void* parameters, std::int32_t format, std::uint32_t width,
                                           std::uint32_t height, const std::uint8_t* pixels, std::uint32_t stride,
                                           std::int32_t banded, std::uint8_t* temporary, std::uint8_t* output,
                                           std::size_t capacity, std::size_t* written);
}

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

constexpr std::int64_t OutOfMemory = -101;
constexpr std::int64_t UnsupportedFormat = -106;
constexpr std::int64_t FileError = -102;
constexpr const char* FilePath = "guest_jxr_factory_file.bin";
constexpr const char* MissingPath = "guest_jxr_factory_missing.bin";
constexpr const char* DecoderPath = "guest_jxr_factory_decoder.Jxr";

bool failAllocation = false;
int liveBlocks = 0;

void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "JXR factory: %s\n", message);
    std::abort();
}

template<typename TAction>
void RequireInvalidArgument(TAction action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }

    Require(false, message);
}

struct Decoder {
    std::int64_t (APS5_VABI* initialize)(Decoder*, Jxr::Stream*);
    std::int64_t (APS5_VABI* getPixelFormat)(Decoder*, void*);
    std::int64_t (APS5_VABI* getSize)(Decoder*, std::int32_t*, std::int32_t*);
    std::int64_t (APS5_VABI* getResolution)(Decoder*, float*, float*);
    std::int64_t (APS5_VABI* getColorContext)(Decoder*, std::uint8_t*, std::uint32_t*);
    std::int64_t (APS5_VABI* getDescriptiveMetadata)(Decoder*, void*);
    std::int64_t (APS5_VABI* getRawStream)(Decoder*, Jxr::Stream**);
    std::int64_t (APS5_VABI* copy)(Decoder*, const void*, std::uint8_t*, std::uint32_t);
    std::int64_t (APS5_VABI* getFrameCount)(Decoder*, std::uint32_t*);
    std::int64_t (APS5_VABI* selectFrame)(Decoder*, std::uint32_t);
    std::int64_t (APS5_VABI* release)(Decoder**);
    Jxr::Stream* stream;
    std::int32_t streamOwner;
};

struct Rect {
    std::int32_t x;
    std::int32_t y;
    std::int32_t width;
    std::int32_t height;
};

constexpr std::uint32_t ImageWidth = 32;
constexpr std::uint32_t ImageHeight = 32;
constexpr std::uint32_t BytesPerPixel = 3;

std::vector<std::uint8_t> MakeLosslessJxr(std::vector<std::uint8_t>& pixels) {
    pixels.resize(ImageWidth * ImageHeight * BytesPerPixel);
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        pixels[i] = static_cast<std::uint8_t>((i * 37 + i / 97) & 0xff);
    }
    std::vector<std::uint8_t> parameters(JxrWmpRoundtripReferenceParameterSize());
    JxrWmpRoundtripReferenceParameters(parameters.data(), 0, 0, 1);
    std::vector<std::uint8_t> encoded(1 << 20);
    std::size_t written = 0;
    Require(JxrWmpRoundtripReferenceEncode(parameters.data(), 0, ImageWidth, ImageHeight, pixels.data(),
                                           ImageWidth * BytesPerPixel, 0, nullptr, encoded.data(), encoded.size(),
                                           &written) == 0 && written > 0,
            "reference encode fails");
    std::size_t last = 0;
    for (std::size_t i = 0; i < encoded.size(); ++i) {
        if (encoded[i] != 0) last = i;
    }
    encoded.resize(last + 1);
    return encoded;
}

void WriteFile(const char* path, const std::uint8_t* data, std::size_t size) {
    auto* file = std::fopen(path, "wb");
    Require(file != nullptr && std::fwrite(data, 1, size, file) == size && std::fclose(file) == 0, "decoder file setup");
}

template<typename TFunction>
TFunction Exported(const char* name, TFunction linked) {
#ifdef _WIN32
    (void)linked;
    const HMODULE module = GetModuleHandleA("libSceJxr.prx");
    Require(module != nullptr, "libSceJxr.prx module not loaded");
    const auto resolved = reinterpret_cast<TFunction>(reinterpret_cast<void*>(GetProcAddress(module, name)));
    Require(resolved != nullptr, name);
    return resolved;
#else
    (void)name;
    return linked;
#endif
}

void* APS5_VABI Allocate(std::size_t size) {
    ++liveBlocks;
    return std::malloc(size);
}
void APS5_VABI Free(void* pointer) {
    if (pointer) --liveBlocks;
    std::free(pointer);
}
void* APS5_VABI Calloc(std::size_t count, std::size_t size) {
    if (failAllocation) return nullptr;
    ++liveBlocks;
    return std::calloc(count, size);
}
void* APS5_VABI Reallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI Align(std::size_t, std::size_t size) { return std::malloc(size); }
void* APS5_VABI Realign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI PosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

void InitializeHeap() {
    alignas(16) static std::array<std::byte, 0x40> process{};
    alignas(16) static std::array<std::byte, 0x38> libc{};
    alignas(16) static std::array<std::byte, 0x78> replacement{};
    const auto write = [](auto& data, std::size_t offset, auto value) {
        std::memcpy(data.data() + offset, &value, sizeof(value));
    };
    write(process, 0, std::uint64_t{0x40});
    write(process, 8, std::uint32_t{0x4942524f});
    write(process, 0x38, libc.data());
    write(libc, 0, std::uint64_t{0x38});
    write(libc, 0x30, replacement.data());
    write(replacement, 0, std::uint64_t{0x78});
    write(replacement, 8, std::uint64_t{2});
    write(replacement, 0x20, reinterpret_cast<void*>(&Allocate));
    write(replacement, 0x28, reinterpret_cast<void*>(&Free));
    write(replacement, 0x30, reinterpret_cast<void*>(&Calloc));
    write(replacement, 0x38, reinterpret_cast<void*>(&Reallocate));
    write(replacement, 0x40, reinterpret_cast<void*>(&Align));
    write(replacement, 0x48, reinterpret_cast<void*>(&Realign));
    write(replacement, 0x50, reinterpret_cast<void*>(&PosixAlign));
    ApplicationHeapInitialize_nid_no_patch(process.data());
}

template<typename TStruct>
bool IsZero(const TStruct* value) {
    std::array<std::byte, sizeof(TStruct)> zero{};
    return std::memcmp(value, zero.data(), sizeof(TStruct)) == 0;
}

void Factory() {
    void* raw = reinterpret_cast<void*>(1);
    Require(PKCreateFactory_nid_postfix(&raw, 0x0101) == 0 && raw, "factory creation fails");
    auto* factory = static_cast<Jxr::Factory*>(raw);
    Require(factory->createStream != nullptr, "CreateStream slot");
    Require(factory->createStreamFromMemory != nullptr, "memory stream slot");
    Require(factory->createStreamFromFilename != nullptr, "file stream slot");
    Require(factory->release != nullptr, "Release slot");

    void* stream = nullptr;
    Require(factory->createStream(reinterpret_cast<Jxr::PlainStream**>(&stream)) == 0 && stream, "stream creation fails");
    Require(IsZero(static_cast<Jxr::PlainStream*>(stream)), "stream is not zeroed");
    Require(PKFree_nid_postfix(&stream) == 0 && !stream, "stream release fails");

    Require(factory->release(&factory) == 0 && !factory, "factory release fails");

    const int blocksBeforeDirectRelease = liveBlocks;
    void* directFactory = nullptr;
    Require(PKCreateFactory_nid_postfix(&directFactory, 0x0101) == 0 && directFactory, "direct factory creation fails");
    Require(liveBlocks == blocksBeforeDirectRelease + 1, "direct factory is not one guest block");
    Require(reinterpret_cast<void*>(static_cast<Jxr::Factory*>(directFactory)->release) ==
                reinterpret_cast<void*>(Exported("PKCreateFactory_Release_nid_postfix",
                                                 &PKCreateFactory_Release_nid_postfix)),
            "factory release slot mismatch");
    Require(PKCreateFactory_Release_nid_postfix(&directFactory) == 0 && !directFactory, "direct factory release fails");
    Require(liveBlocks == blocksBeforeDirectRelease, "direct factory release leaks");
    Require(PKCreateFactory_Release_nid_postfix(&directFactory) == 0 && !directFactory, "repeat factory release fails");
    Require(liveBlocks == blocksBeforeDirectRelease, "repeat factory release alters block count");
    Require(PKCreateFactory_Release_nid_postfix(nullptr) == 0, "null PKCreateFactory_Release failed");
    errno = 71;
    RequireInvalidArgument([] { PKCreateFactory_Release_nid_postfix(reinterpret_cast<void**>(0x10)); },
                           "unmapped PKCreateFactory_Release pointer is accepted");
    Require(errno == 71, "PKCreateFactory_Release unmapped pointer changed errno");

    Require(PKFree_nid_postfix(nullptr) == 0, "null PKFree failed");
    errno = 71;
    RequireInvalidArgument([] { PKFree_nid_postfix(reinterpret_cast<void**>(0x10)); }, "unmapped PKFree pointer is accepted");
    Require(errno == 71, "PKFree unmapped pointer changed errno");
    RequireInvalidArgument([] { PKCreateFactory_nid_postfix(nullptr, 0); }, "null factory pointer is accepted");
    errno = 71;
    RequireInvalidArgument([] { PKCreateFactory_nid_postfix(reinterpret_cast<void**>(0x10), 0); }, "unmapped factory pointer is accepted");
    Require(errno == 71, "PKCreateFactory unmapped pointer changed errno");
    RequireInvalidArgument([] { PKCreateFactory_CreateStream_nid_postfix(nullptr); }, "null stream pointer is accepted");

    failAllocation = true;
    raw = reinterpret_cast<void*>(1);
    Require(PKCreateFactory_nid_postfix(&raw, 0) == OutOfMemory && !raw, "factory allocation failure code");
    stream = reinterpret_cast<void*>(1);
    Require(PKCreateFactory_CreateStream_nid_postfix(&stream) == OutOfMemory && !stream, "stream allocation failure code");
    failAllocation = false;
}

void Codecs() {
    const int blocks = liveBlocks;
    void* raw = nullptr;
    Require(PKCreateCodecFactory_nid_postfix(&raw, 0x0101) == 0 && raw, "codec factory creation fails");
    Require(liveBlocks == blocks + 1, "codec factory is not one guest block");
    auto* factory = static_cast<Jxr::CodecFactory*>(raw);
    Require(factory->createCodec != nullptr, "CreateCodec slot");
    Require(factory->createDecoderFromFile != nullptr, "CreateDecoderFromFile slot");
    Require(factory->createFormatConverter != nullptr, "CreateFormatConverter slot");
    Require(factory->release != nullptr, "Release slot");
    Require(reinterpret_cast<void*>(factory->release) ==
                reinterpret_cast<void*>(Exported("PKCreateCodecFactory_Release_nid_postfix",
                                                 &PKCreateCodecFactory_Release_nid_postfix)),
            "Release slot target mismatch");
    Require(reinterpret_cast<void* const*>(factory)[3] == nullptr && reinterpret_cast<void* const*>(factory)[4] == reinterpret_cast<void*>(factory->release), "Release is not at offset 0x20 behind an empty slot");

    void* codec = reinterpret_cast<void*>(1);
    for (const std::uint32_t iid : {0u, 1u, 2u, 100u, 202u, 0xffffffffu}) {
        Require(factory->createCodec(&iid, &codec) == UnsupportedFormat, "unknown IID code");
    }
    Require(codec == reinterpret_cast<void*>(1), "unknown IID writes the codec");
    RequireInvalidArgument([&] { factory->createCodec(nullptr, &codec); }, "null IID is accepted");
    errno = 71;
    RequireInvalidArgument([&] { factory->createCodec(reinterpret_cast<const std::uint32_t*>(0x10), &codec); }, "bad IID is accepted");
    Require(errno == 71, "bad IID clobbers errno");
    RequireInvalidArgument([&] {
        const std::uint32_t iid = 1;
        factory->createCodec(&iid, nullptr);
    }, "null codec pointer is accepted");

    void* converter = nullptr;
    Require(factory->createFormatConverter(&converter) == 0 && converter, "converter creation fails");
    auto* value = static_cast<Jxr::FormatConverter*>(converter);
    Require(value->release != nullptr, "converter Release slot");
    Require(value->convert != nullptr, "converter Convert slot");
    Require(value->decoder == nullptr, "converter decoder is set");
    Require(PKFree_nid_postfix(&converter) == 0 && !converter, "converter release fails");
    RequireInvalidArgument([&] { factory->createFormatConverter(nullptr); }, "null converter pointer is accepted");
    errno = 71;
    RequireInvalidArgument([&] { factory->createFormatConverter(reinterpret_cast<void**>(0x10)); }, "unmapped converter pointer is accepted");
    Require(errno == 71, "createFormatConverter unmapped pointer changed errno");
    RequireInvalidArgument([] { PKCreateCodecFactory_nid_postfix(nullptr, 0); }, "null codec factory pointer is accepted");
    errno = 71;
    RequireInvalidArgument([] { PKCreateCodecFactory_nid_postfix(reinterpret_cast<void**>(0x10), 0); }, "unmapped codec factory pointer is accepted");
    Require(errno == 71, "PKCreateCodecFactory unmapped pointer changed errno");

    failAllocation = true;
    converter = reinterpret_cast<void*>(1);
    Require(factory->createFormatConverter(&converter) == OutOfMemory && !converter, "converter allocation failure code");
    void* failed = reinterpret_cast<void*>(1);
    Require(PKCreateCodecFactory_nid_postfix(&failed, 0) == OutOfMemory && !failed, "codec factory allocation failure code");
    failAllocation = false;

    Require(factory->release(&factory) == 0 && !factory && liveBlocks == blocks, "codec factory release fails");

    void* directFactory = nullptr;
    Require(PKCreateCodecFactory_nid_postfix(&directFactory, 0x0101) == 0 && directFactory, "direct codec factory creation fails");
    Require(liveBlocks == blocks + 1, "direct codec factory is not one guest block");
    Require(PKCreateCodecFactory_Release_nid_postfix(&directFactory) == 0 && !directFactory, "direct codec factory release fails");
    Require(liveBlocks == blocks, "direct codec factory release leaks");

    Require(PKCreateCodecFactory_Release_nid_postfix(nullptr) == 0 && liveBlocks == blocks, "null codec factory release failed");
    void* emptyFactory = nullptr;
    Require(PKCreateCodecFactory_Release_nid_postfix(&emptyFactory) == 0 && !emptyFactory && liveBlocks == blocks, "empty codec factory release failed");
    errno = 71;
    RequireInvalidArgument([] { PKCreateCodecFactory_Release_nid_postfix(reinterpret_cast<void**>(0x10)); }, "unmapped codec factory release pointer is accepted");
    Require(errno == 71, "PKCreateCodecFactory_Release unmapped pointer changed errno");
}

bool HasFileSlots(const Jxr::Stream* stream) {
    return stream->end && stream->read && stream->write && stream->setPosition && stream->getPosition && stream->close;
}

void FileStreams() {
    void* raw = nullptr;
    Require(PKCreateFactory_nid_postfix(&raw, 0x0101) == 0 && raw, "factory creation fails");
    auto* factory = static_cast<Jxr::Factory*>(raw);
    const int blocks = liveBlocks;
    std::remove(FilePath);
    std::remove(MissingPath);

    auto* stream = reinterpret_cast<Jxr::Stream*>(1);
    Require(factory->createStreamFromFilename(&stream, FilePath, "w+b") == 0 && stream, "file stream creation fails");
    Require(liveBlocks == blocks + 1, "file stream is not one guest block");
    Require(stream->state[0] != 0 && stream->state[1] == 0 && stream->state[2] == 0 && stream->state[3] == 0, "file stream state");
    Require(stream->memory == 0, "file stream is marked as memory");
    Require(HasFileSlots(stream), "file stream slots");
    const std::array<std::uint8_t, 6> data{9, 8, 7, 6, 5, 4};
    std::array<std::uint8_t, 6> read{};
    std::size_t position = 99;
    Require(stream->write(stream, data.data(), data.size()) == 0, "file stream write");
    Require(stream->getPosition(stream, &position) == 0 && position == 6, "file stream position after write");
    Require(stream->setPosition(stream, 2) == 0 && stream->read(stream, read.data(), 4) == 0, "file stream read");
    Require(std::memcmp(read.data(), data.data() + 2, 4) == 0, "file stream read data");
    Require(stream->end(stream) == 0, "file stream end before EOF");
    Require(stream->read(stream, read.data(), 1) == FileError && stream->end(stream) != 0, "file stream end at EOF");
    Require(stream->close(&stream) == 0 && !stream, "file stream close");
    Require(liveBlocks == blocks, "file stream close leaks");

    stream = nullptr;
    Require(factory->createStreamFromFilename(&stream, FilePath, "rb") == 0 && stream && HasFileSlots(stream), "file stream reopen fails");
    read = {};
    Require(stream->read(stream, read.data(), read.size()) == 0 && read == data, "file stream content is not kept");
    Require(stream->write(stream, data.data(), 1) == FileError, "read-only file stream writes");
    Require(stream->close(&stream) == 0 && !stream && liveBlocks == blocks, "read-only file stream close");

    stream = reinterpret_cast<Jxr::Stream*>(1);
    Require(factory->createStreamFromFilename(&stream, MissingPath, "rb") == FileError, "missing file code");
    Require(stream && stream != reinterpret_cast<Jxr::Stream*>(1) && stream->state[0] == 0 && HasFileSlots(stream), "missing file stream");
    Require(liveBlocks == blocks + 1, "missing file stream is not kept");
    Require(stream->close(&stream) == 0 && !stream && liveBlocks == blocks, "missing file stream close");
    Require(factory->createStreamFromFilename(&stream, FilePath, "z") == FileError && stream && stream->state[0] == 0, "invalid mode code");
    Require(stream->close(&stream) == 0 && !stream && liveBlocks == blocks, "invalid mode stream close");

    failAllocation = true;
    stream = reinterpret_cast<Jxr::Stream*>(1);
    Require(factory->createStreamFromFilename(&stream, MissingPath, "wb") == OutOfMemory && !stream, "file stream allocation failure code");
    failAllocation = false;
    Require(std::remove(MissingPath) != 0, "file is opened after the allocation fails");

    RequireInvalidArgument([&] { factory->createStreamFromFilename(nullptr, FilePath, "rb"); }, "null file stream pointer is accepted");
    Require(liveBlocks == blocks, "null file stream pointer allocates");
    Require(factory->createStreamFromFilename(&stream, FilePath, "rb") == 0 && stream, "file stream for close checks");
    auto* close = stream->close;
    RequireInvalidArgument([&] { close(nullptr); }, "null close pointer is accepted");
    Jxr::Stream* empty = nullptr;
    RequireInvalidArgument([&] { close(&empty); }, "null stream is closed");
    Require(close(&stream) == 0 && !stream && liveBlocks == blocks, "file stream close after checks");

    Require(std::remove(FilePath) == 0, "file stream file is missing");
    Require(factory->release(&factory) == 0 && !factory, "factory release fails");
}

void DecoderFromFile() {
    void* raw = nullptr;
    Require(PKCreateCodecFactory_nid_postfix(&raw, 0x0101) == 0 && raw, "codec factory creation fails");
    auto* factory = static_cast<Jxr::CodecFactory*>(raw);
    const int blocks = liveBlocks;
    void* const untouched = reinterpret_cast<void*>(1);
    void* decoder = untouched;

    for (const char* name : {"guest_jxr_factory_decoder", "guest_jxr_factory.png", "guest_jxr_factory.jx", ".bmp"}) {
        Require(factory->createDecoderFromFile(name, &decoder) == UnsupportedFormat, "unsupported extension code");
    }
    Require(decoder == untouched, "unsupported extension writes the decoder");
    Require(factory->createDecoderFromFile("guest_jxr_factory_decoder", nullptr) == UnsupportedFormat,
            "a name without an extension reads the decoder pointer");
    Require(liveBlocks == blocks, "unsupported extension allocates");
    RequireInvalidArgument([&] { factory->createDecoderFromFile(reinterpret_cast<const char*>(0x10), &decoder); },
                           "unmapped filename pointer is accepted");
    Require(decoder == untouched && liveBlocks == blocks, "unmapped filename pointer allocates or writes the decoder");

    for (const char* name : {"guest_jxr_factory_missing.WDP", "guest_jxr_factory_missing.hdp", "guest_jxr_factory_missing.jxrx",
                             "guest_jxr_factory.jxr/missing"}) {
        Require(factory->createDecoderFromFile(name, &decoder) == FileError, "missing file code");
        Require(liveBlocks == blocks + 1, "missing file does not keep its stream");
        liveBlocks = blocks;
    }
    Require(decoder == untouched, "missing file writes the decoder");

    const auto missingCalls = NotImplementedCalls_nid_no_patch();
    Require(factory->createDecoderFromFile("guest_jxr_factory_missing.jxr", nullptr) == FileError,
            "missing .jxr with a null decoder is not a file-open error");
    Require(NotImplementedCalls_nid_no_patch() == missingCalls, "missing .jxr reaches PKImageDecode_Create_WMP");
    Require(liveBlocks == blocks + 1, "missing .jxr does not keep its stream");
    liveBlocks = blocks;

    std::vector<std::uint8_t> pixels;
    const auto encoded = MakeLosslessJxr(pixels);
    WriteFile(DecoderPath, encoded.data(), encoded.size());
    decoder = untouched;
    Require(factory->createDecoderFromFile(DecoderPath, &decoder) == 0 && decoder != nullptr && decoder != untouched,
            "valid .jxr does not create a decoder");
    auto* created = static_cast<Decoder*>(decoder);
    std::int32_t width = 0;
    std::int32_t height = 0;
    Require(created->getSize(created, &width, &height) == 0 && width == static_cast<std::int32_t>(ImageWidth) &&
                height == static_cast<std::int32_t>(ImageHeight),
            "decoder from file reports the wrong size");
    const auto stride = ImageWidth * BytesPerPixel;
    std::vector<std::uint8_t> decoded(stride * ImageHeight);
    const Rect rect{0, 0, static_cast<std::int32_t>(ImageWidth), static_cast<std::int32_t>(ImageHeight)};
    Require(created->copy(created, &rect, decoded.data(), stride) == 0, "decoder from file copy fails");
    Require(std::memcmp(decoded.data(), pixels.data(), pixels.size()) == 0, "decoder from file returns different pixels");
    Require(created->release(&created) == 0 && created == nullptr, "decoder from file release fails");
    decoder = untouched;
    static_cast<void>(std::remove(DecoderPath));

    WriteFile(DecoderPath, encoded.data(), encoded.size());
    RequireInvalidArgument([&] { factory->createDecoderFromFile(DecoderPath, reinterpret_cast<void**>(0x10)); },
                           "unmapped decoder pointer is accepted");
    Require(liveBlocks == blocks, "unmapped decoder pointer leaks the stream or the decoder");
    static_cast<void>(std::remove(DecoderPath));

    WriteFile(DecoderPath, encoded.data(), 100);
    decoder = untouched;
    Require(factory->createDecoderFromFile(DecoderPath, &decoder) < 0, "truncated .jxr does not fail");
    Require(decoder != untouched && decoder != nullptr, "truncated .jxr leaves no decoder");
    auto* partial = static_cast<Decoder*>(decoder);
    Require(partial->release(&partial) == 0, "decoder left by a truncated .jxr does not release");
    decoder = untouched;
    Require(liveBlocks == blocks, "truncated .jxr does not keep its stream");
    static_cast<void>(std::remove(DecoderPath));

    auto* file = std::fopen(DecoderPath, "wb");
    Require(file != nullptr && std::fputs("II", file) >= 0 && std::fclose(file) == 0, "decoder file setup");
    RequireInvalidArgument([&] { factory->createDecoderFromFile(DecoderPath, nullptr); }, "null decoder pointer is accepted");
    Require(liveBlocks == blocks, "null decoder pointer leaks the stream or the decoder");
    RequireInvalidArgument([&] { factory->createDecoderFromFile(nullptr, &decoder); }, "null file name is accepted");
    Require(liveBlocks == blocks && decoder == untouched, "null file name allocates or writes");
    static_cast<void>(std::remove(DecoderPath));

    Require(factory->release(&factory) == 0 && !factory, "codec factory release fails");
}

}

int main() {
    InitializeHeap();
    Factory();
    Codecs();
    FileStreams();
    DecoderFromFile();
    Require(liveBlocks == 0, "blocks leaked");
    return 0;
}
