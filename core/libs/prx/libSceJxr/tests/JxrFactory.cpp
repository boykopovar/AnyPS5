#include "prx/libc/include/Api.hpp"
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

}

int main() {
    InitializeHeap();
    Factory();
    Codecs();
    FileStreams();
    Require(liveBlocks == 0, "blocks leaked");
    return 0;
}
