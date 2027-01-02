//*@@@+++@@@@******************************************************************
//
// Copyright © Microsoft Corp.
// All rights reserved.
// 
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
// 
// • Redistributions of source code must retain the above copyright notice,
//   this list of conditions and the following disclaimer.
// • Redistributions in binary form must reproduce the above copyright notice,
//   this list of conditions and the following disclaimer in the documentation
//   and/or other materials provided with the distribution.
// 
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
// ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
// LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
// CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
// SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
// CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
// ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
// POSSIBILITY OF SUCH DAMAGE.
//
//*@@@---@@@@******************************************************************

#include "prx/libc/include/Api.hpp"
#include "prx/libSceJxr/include/Api.hpp"
#include "src/EncoderMetadata.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include "Stream.hpp"
#include "Factory.hpp"
#include "prx/libSceJxr/include/GuidExports.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

extern "C" std::int64_t PKImageEncode_Transcode_impl_nid_no_patch(void* encoder, void* converter, void* rectangle);
extern "C" std::int64_t JxrFormatConverterEnumConversions_nid_no_patch(const void* sourcePF, std::uint32_t index, const void** targetPF);

namespace {
constexpr std::int64_t WmpErrSuccess = 0;
constexpr std::int64_t WmpErrAbstractMethod = -3;
constexpr std::int64_t WmpErrOutOfMemory = -101;
constexpr std::int64_t WmpErrUnsupportedFormat = -106;
constexpr std::int64_t WmpErrBufferOverflow = -103;
constexpr std::int64_t WmpErrFileIo = -102;
constexpr std::size_t MemoryBuffer = 0;
constexpr std::size_t MemorySize = 1;
constexpr std::size_t MemoryPosition = 2;
using DecoderGetResolution = std::int64_t (APS5_VABI*)(void*, float*, float*);
static_assert(sizeof(DecoderGetResolution) == 8);

std::uintptr_t GuestFieldAddress(const void* base, std::uintptr_t offset, std::size_t size) {
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    if (address == 0 || offset > std::numeric_limits<std::uintptr_t>::max() - address) {
        throw std::invalid_argument("invalid JXR guest field address");
    }
    const auto field = address + offset;
    if (size > std::numeric_limits<std::uintptr_t>::max() - field) {
        throw std::invalid_argument("invalid JXR guest field range");
    }
    return field;
}

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() { errno = saved; }
};

bool CopyGuestRange(std::uintptr_t destBase, std::uintptr_t sourceBase, std::size_t size) {
    if (size > std::numeric_limits<std::uintptr_t>::max() - sourceBase) return false;
    if (size > std::numeric_limits<std::uintptr_t>::max() - destBase) return false;
    ErrnoGuard errnoGuard;
    std::array<std::uint8_t, 4096> chunk;
    std::size_t offset = 0;
    while (offset < size) {
        const std::size_t batch = std::min(size - offset, chunk.size());
        if (!GuestCopyIn_nid_no_patch(chunk.data(), reinterpret_cast<const void*>(sourceBase + offset), batch)) return false;
        if (!GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(destBase + offset), chunk.data(), batch)) return false;
        offset += batch;
    }
    return true;
}

template<typename TSlot, typename TFunction>
TSlot Slot(TFunction* function) {
    return reinterpret_cast<TSlot>(function);
}

std::int64_t AllocateZeroed(void** out, std::size_t size, void** createdOut = nullptr) {
    if (!out) APS5_INVALID_ARG_EX;
    void* existing = nullptr;
    const int probeErrno = errno;
    const bool probed = GuestCopyIn_nid_no_patch(&existing, out, sizeof(existing)) &&
        GuestCopyOut_nid_no_patch(out, &existing, sizeof(existing));
    errno = probeErrno;
    if (!probed) APS5_INVALID_ARG_EX;
    void* allocated = calloc_nid_postfix(1, size);
    const int writeErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(out, &allocated, sizeof(allocated));
    errno = writeErrno;
    if (!written) {
        free_nid_postfix(allocated);
        APS5_INVALID_ARG_EX;
    }
    if (createdOut) *createdOut = allocated;
    return allocated ? WmpErrSuccess : WmpErrOutOfMemory;
}

std::int64_t APS5_VABI CloseWS_File_nid_no_patch(Jxr::Stream** stream) {
    if (!stream || !*stream) APS5_INVALID_ARG_EX;
    auto* file = reinterpret_cast<FileStream*>((*stream)->state[0]);
    if (file) fclose_nid_postfix(file);
    return WMPFree_nid_postfix(reinterpret_cast<void**>(stream));
}

std::int64_t APS5_VABI CreateStreamFromFilename_nid_no_patch(Jxr::Stream** stream, const char* filename, const char* mode) {
    const auto result = WMPAlloc_nid_postfix(reinterpret_cast<void**>(stream), sizeof(Jxr::Stream));
    if (result < 0) return result;
    auto* created = *stream;
    created->close = CloseWS_File_nid_no_patch;
    created->end = EOSWS_File_nid_postfix;
    created->read = ReadWS_File_nid_postfix;
    created->write = WriteWS_File_nid_postfix;
    created->setPosition = SetPosWS_File_nid_postfix;
    created->getPosition = GetPosWS_File_nid_postfix;
    auto* file = fopen_nid_postfix(filename, mode);
    created->state[0] = reinterpret_cast<std::uintptr_t>(file);
    return file ? WmpErrSuccess : WmpErrFileIo;
}

std::int64_t APS5_VABI CloseWS_Memory_nid_no_patch(Jxr::Stream** stream) {
    return WMPFree_nid_postfix(reinterpret_cast<void**>(stream));
}

void DiscardDecoderFromFile(Jxr::Stream* stream, void* decoder) {
    if (stream != nullptr) {
        Jxr::Stream head{};
        if (GuestCopyIn_nid_no_patch(&head, stream, sizeof(head)) && head.close != nullptr) head.close(&stream);
    }
    if (decoder != nullptr) PKFree_nid_postfix(&decoder);
}
}

extern "C" {

APS5_DUMMY_FUN
std::int64_t APS5_VABI PKFree_nid_postfix(void** memory) {
    if (memory != nullptr) {
        void* target = nullptr;
        const int readErrno = errno;
        const bool readOk = GuestCopyIn_nid_no_patch(&target, memory, sizeof(target));
        errno = readErrno;
        if (!readOk) APS5_INVALID_ARG_EX;
        void* cleared = nullptr;
        const int writeErrno = errno;
        const bool writeOk = GuestCopyOut_nid_no_patch(memory, &cleared, sizeof(cleared));
        errno = writeErrno;
        if (!writeOk) APS5_INVALID_ARG_EX;
        free_nid_postfix(target);
    }
    return WmpErrSuccess;
}

std::int64_t APS5_VABI readIS_nid_postfix(void*, Jxr::BitIo* io) {
    if (!io) APS5_INVALID_ARG_EX;
    Jxr::BitIo guestIo{};
    const int ioErrno = errno;
    const bool ioCopied = GuestCopyIn_nid_no_patch(&guestIo, io, sizeof(guestIo));
    errno = ioErrno;
    if (!ioCopied) APS5_INVALID_ARG_EX;
    constexpr std::uintptr_t packetSize = 4096;
    const auto start = reinterpret_cast<std::uintptr_t>(guestIo.start);
    if (((start ^ reinterpret_cast<std::uintptr_t>(guestIo.current)) & packetSize) == 0) return WmpErrSuccess;
    auto* stream = guestIo.stream;
    Jxr::Stream guestStream{};
    const int streamErrno = errno;
    const bool streamCopied = stream && GuestCopyIn_nid_no_patch(&guestStream, stream, sizeof(guestStream));
    errno = streamErrno;
    if (!streamCopied || !guestStream.setPosition) APS5_INVALID_ARG_EX;
    guestStream.setPosition(stream, guestIo.referenceOffset);
    const int afterSeekErrno = errno;
    const bool afterSeekIo = GuestCopyIn_nid_no_patch(&guestIo, io, sizeof(guestIo));
    const bool afterSeekStream = GuestCopyIn_nid_no_patch(&guestStream, stream, sizeof(guestStream));
    errno = afterSeekErrno;
    if (!afterSeekIo || !afterSeekStream || !guestStream.read) APS5_INVALID_ARG_EX;
    {
        GuestArena::HostWrite access(guestIo.start, packetSize);
        if (!access.Open()) APS5_INVALID_ARG_EX;
        guestStream.read(stream, guestIo.start, packetSize);
    }
    const int afterReadErrno = errno;
    const bool afterReadIo = GuestCopyIn_nid_no_patch(&guestIo, io, sizeof(guestIo));
    errno = afterReadErrno;
    if (!afterReadIo) APS5_INVALID_ARG_EX;
    const std::size_t nextOffset = guestIo.referenceOffset + packetSize;
    const int offsetErrno = errno;
    const bool wroteOffset = GuestCopyOut_nid_no_patch(&io->referenceOffset, &nextOffset, sizeof(nextOffset));
    errno = offsetErrno;
    if (!wroteOffset || !guestIo.start) APS5_INVALID_ARG_EX;
    std::uint32_t shadow = 0;
    const int shadowErrno = errno;
    const bool shadowCopied = GuestCopyIn_nid_no_patch(&shadow, guestIo.start, sizeof(shadow));
    errno = shadowErrno;
    if (!shadowCopied) APS5_INVALID_ARG_EX;
    const auto mask = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(guestIo.mask));
    auto* nextStart = reinterpret_cast<std::uint8_t*>((reinterpret_cast<std::uintptr_t>(guestIo.start) + packetSize) & mask);
    const int writeErrno = errno;
    const bool wrote = GuestCopyOut_nid_no_patch(&io->shadow, &shadow, sizeof(shadow)) &&
        GuestCopyOut_nid_no_patch(&io->start, &nextStart, sizeof(nextStart));
    errno = writeErrno;
    if (!wrote) APS5_INVALID_ARG_EX;
    return WmpErrSuccess;
}

std::int64_t APS5_VABI writeIS_nid_postfix(void*, Jxr::BitIo* io) {
    if (!io) APS5_INVALID_ARG_EX;
    Jxr::BitIo guestIo{};
    const int ioErrno = errno;
    const bool ioCopied = GuestCopyIn_nid_no_patch(&guestIo, io, sizeof(guestIo));
    errno = ioErrno;
    if (!ioCopied) APS5_INVALID_ARG_EX;
    constexpr std::uintptr_t packetSize = 4096;
    const auto start = reinterpret_cast<std::uintptr_t>(guestIo.start);
    if (((start ^ reinterpret_cast<std::uintptr_t>(guestIo.current)) & packetSize) == 0) return WmpErrSuccess;
    Jxr::Stream guestStream{};
    const int streamErrno = errno;
    const bool streamCopied = guestIo.stream && GuestCopyIn_nid_no_patch(&guestStream, guestIo.stream, sizeof(guestStream));
    errno = streamErrno;
    if (!streamCopied || !guestStream.write) APS5_INVALID_ARG_EX;
    const auto result = guestStream.write(guestIo.stream, guestIo.start, packetSize);
    if (result < 0) return result;
    const int afterWriteErrno = errno;
    const bool afterWriteIo = GuestCopyIn_nid_no_patch(&guestIo, io, sizeof(guestIo));
    errno = afterWriteErrno;
    if (!afterWriteIo || !guestIo.start) APS5_INVALID_ARG_EX;
    const auto mask = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(guestIo.mask));
    auto* nextStart = reinterpret_cast<std::uint8_t*>((reinterpret_cast<std::uintptr_t>(guestIo.start) + packetSize) & mask);
    const int writeErrno = errno;
    const bool wroteStart = GuestCopyOut_nid_no_patch(&io->start, &nextStart, sizeof(nextStart));
    errno = writeErrno;
    if (!wroteStart) APS5_INVALID_ARG_EX;
    return result;
}

std::int64_t APS5_VABI CreateWS_Memory_nid_postfix(Jxr::Stream** stream, void* buffer, std::size_t size) {
    if (!stream) APS5_INVALID_ARG_EX;
    void* raw = nullptr;
    const auto result = AllocateZeroed(reinterpret_cast<void**>(stream), sizeof(Jxr::Stream), &raw);
    if (result < 0) return result;
    auto* created = static_cast<Jxr::Stream*>(raw);
    created->state[MemoryBuffer] = reinterpret_cast<std::uintptr_t>(buffer);
    created->state[MemorySize] = size;
    created->state[MemoryPosition] = 0;
    created->close = CloseWS_Memory_nid_no_patch;
    created->end = EOSWS_Memory_nid_postfix;
    created->read = ReadWS_Memory_nid_postfix;
    created->write = WriteWS_Memory_nid_postfix;
    created->setPosition = SetPosWS_Memory_nid_postfix;
    created->getPosition = GetPosWS_Memory_nid_postfix;
    return WmpErrSuccess;
}

std::int32_t APS5_VABI EOSWS_Memory_nid_postfix(Jxr::Stream* stream) {
    if (!stream) APS5_INVALID_ARG_EX;
    std::array<std::uintptr_t, 4> state{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&state, &stream->state, sizeof(state));
    errno = savedErrno;
    if (!copied) APS5_INVALID_ARG_EX;
    return state[MemorySize] <= state[MemoryPosition];
}

std::int64_t APS5_VABI GetPosWS_Memory_nid_postfix(Jxr::Stream* stream, std::size_t* position) {
    if (!stream || !position) APS5_INVALID_ARG_EX;
    std::uintptr_t local = 0;
    const int readErrno = errno;
    const bool read = GuestCopyIn_nid_no_patch(&local, &stream->state[MemoryPosition], sizeof(local));
    errno = readErrno;
    if (!read) APS5_INVALID_ARG_EX;
    const std::size_t guestPosition = local;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(position, &guestPosition, sizeof(guestPosition));
    errno = savedErrno;
    if (!copied) APS5_INVALID_ARG_EX;
    return WmpErrSuccess;
}

std::int64_t APS5_VABI PKCodecFactory_CreateCodec_nid_postfix(const std::uint32_t* iid, void** codec) {
    if (!iid || !codec) APS5_INVALID_ARG_EX;
    std::uint32_t guestIid = 0;
    {
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&guestIid, iid, sizeof(guestIid));
        errno = savedErrno;
        if (!copied) APS5_INVALID_ARG_EX;
    }
    if (guestIid == IID_PKImageWmpEncode_nid_no_patch) {
        return PKImageEncode_Create_WMP_nid_postfix(reinterpret_cast<Jxr::ImageEncode**>(codec));
    }
    if (guestIid == IID_PKImageWmpDecode_nid_no_patch) {
        return PKImageDecode_Create_WMP_nid_postfix(codec);
    }
    return WmpErrUnsupportedFormat;
}

std::int64_t APS5_VABI PKCodecFactory_CreateDecoderFromFile_nid_postfix(const char* filename, void** decoder) {
    if (!filename) APS5_INVALID_ARG_EX;
    std::string name;
    if (CopyGuestPath_nid_no_patch(filename, name) != 0) APS5_INVALID_ARG_EX;
    const char* extension = std::strrchr(name.c_str(), '.');
    if (!extension) return WmpErrUnsupportedFormat;
    const std::uint32_t* iid = nullptr;
    auto result = GetImageDecodeIID_nid_postfix(extension, &iid);
    if (result < 0) return result;
    Jxr::Stream* stream = nullptr;
    result = CreateStreamFromFilename_nid_no_patch(&stream, name.c_str(), "rb");
    if (result < 0) return result;
    void* created = nullptr;
    result = PKCodecFactory_CreateCodec_nid_postfix(iid, &created);
    if (result < 0) {
        DiscardDecoderFromFile(stream, nullptr);
        if (!GuestCopyOut_nid_no_patch(decoder, &created, sizeof(created))) APS5_INVALID_ARG_EX;
        return result;
    }
    if (!GuestCopyOut_nid_no_patch(decoder, &created, sizeof(created))) {
        DiscardDecoderFromFile(stream, created);
        APS5_INVALID_ARG_EX;
    }
    auto* value = static_cast<Jxr::ImageDecodeHead*>(created);
    if (!value || !value->initialize) APS5_INVALID_ARG_EX;
    value->streamOwner = 1;
    result = value->initialize(value, stream);
    if (result < 0) return result;
    return result;
}

std::int64_t APS5_VABI PKCodecFactory_CreateFormatConverter_nid_postfix(void** converter) {
    if (!converter) APS5_INVALID_ARG_EX;
    void* raw = nullptr;
    const auto result = AllocateZeroed(converter, sizeof(Jxr::FormatConverter), &raw);
    if (result != WmpErrSuccess) return result;
    auto* value = static_cast<Jxr::FormatConverter*>(raw);
    value->initialize = Slot<decltype(value->initialize)>(&PKFormatConverter_Initialize_nid_postfix);
    value->initializeConvert = Slot<decltype(value->initializeConvert)>(&PKFormatConverter_InitializeConvert_nid_postfix);
    value->getPixelFormat = Slot<decltype(value->getPixelFormat)>(&PKFormatConverter_GetPixelFormat_nid_postfix);
    value->getSourcePixelFormat = Slot<decltype(value->getSourcePixelFormat)>(&PKFormatConverter_GetSourcePixelFormat_nid_postfix);
    value->getSize = Slot<decltype(value->getSize)>(&PKFormatConverter_GetSize_nid_postfix);
    value->getResolution = Slot<decltype(value->getResolution)>(&PKFormatConverter_GetResolution_nid_postfix);
    value->copy = Slot<decltype(value->copy)>(&PKFormatConverter_Copy_nid_postfix);
    value->convert = Slot<decltype(value->convert)>(&PKFormatConverter_Convert_nid_postfix);
    value->release = Slot<decltype(value->release)>(&PKFormatConverter_Release_nid_postfix);
    return WmpErrSuccess;
}

std::int64_t APS5_VABI PKCreateCodecFactory_Release_nid_postfix(void** factory) {
    return PKFree_nid_postfix(factory);
}

std::int64_t APS5_VABI PKCreateCodecFactory_nid_postfix(void** factory, std::uint32_t) {
    if (!factory) APS5_INVALID_ARG_EX;
    void* raw = nullptr;
    const auto result = AllocateZeroed(factory, sizeof(Jxr::CodecFactory), &raw);
    if (result != WmpErrSuccess) return result;
    auto* value = static_cast<Jxr::CodecFactory*>(raw);
    value->createCodec = &PKCodecFactory_CreateCodec_nid_postfix;
    value->createDecoderFromFile = &PKCodecFactory_CreateDecoderFromFile_nid_postfix;
    value->createFormatConverter = &PKCodecFactory_CreateFormatConverter_nid_postfix;
    value->release = Slot<decltype(value->release)>(&PKCreateCodecFactory_Release_nid_postfix);
    return WmpErrSuccess;
}

std::int64_t APS5_VABI PKCreateFactory_CreateStream_nid_postfix(void** stream) {
    if (!stream) APS5_INVALID_ARG_EX;
    return AllocateZeroed(stream, sizeof(Jxr::PlainStream));
}

std::int64_t APS5_VABI PKCreateFactory_Release_nid_postfix(void** factory) {
    return PKFree_nid_postfix(factory);
}

std::int64_t APS5_VABI PKCreateFactory_nid_postfix(void** factory, std::uint32_t) {
    if (!factory) APS5_INVALID_ARG_EX;
    void* raw = nullptr;
    const auto result = AllocateZeroed(factory, sizeof(Jxr::Factory), &raw);
    if (result != WmpErrSuccess) return result;
    auto* value = static_cast<Jxr::Factory*>(raw);
    value->createStream = Slot<decltype(value->createStream)>(&PKCreateFactory_CreateStream_nid_postfix);
    value->createStreamFromFilename = &CreateStreamFromFilename_nid_no_patch;
    value->createStreamFromMemory = Slot<decltype(value->createStreamFromMemory)>(&CreateWS_Memory_nid_postfix);
    value->release = Slot<decltype(value->release)>(&PKCreateFactory_Release_nid_postfix);
    return WmpErrSuccess;
}

std::int64_t APS5_VABI PKFormatConverter_Convert_nid_postfix(void* converter, const void* rect, std::uint8_t* pixels, std::uint32_t stride) {
    return WmpErrSuccess;
}

std::int64_t APS5_VABI PKFormatConverter_Copy_nid_postfix(JxrGuestFormatConverter* converter, const void* rectangle, std::uint8_t* buffer, std::uint32_t stride) {
    if (!converter) APS5_INVALID_ARG_EX;
    constexpr auto decoderOffset = offsetof(JxrGuestFormatConverter, decoder);
    const auto converterAddress = reinterpret_cast<std::uintptr_t>(converter);
    if (converterAddress > std::numeric_limits<std::uintptr_t>::max() - decoderOffset) APS5_INVALID_ARG_EX;
    void* decoder = nullptr;
    const auto* decoderField = reinterpret_cast<const void*>(converterAddress + decoderOffset);
    if (!GuestCopyIn_nid_no_patch(&decoder, decoderField, sizeof(decoder)) || !decoder) APS5_INVALID_ARG_EX;

    constexpr std::size_t decoderCopyOffset = 7 * sizeof(void*);
    const auto decoderAddress = reinterpret_cast<std::uintptr_t>(decoder);
    if (decoderAddress > std::numeric_limits<std::uintptr_t>::max() - decoderCopyOffset) APS5_INVALID_ARG_EX;
    using DecoderCopy = std::int64_t (APS5_VABI*)(void*, const void*, std::uint8_t*, std::uint32_t);
    static_assert(sizeof(DecoderCopy) == sizeof(void*));
    DecoderCopy decoderCopy = nullptr;
    const auto* decoderCopyField = reinterpret_cast<const void*>(decoderAddress + decoderCopyOffset);
    if (!GuestCopyIn_nid_no_patch(&decoderCopy, decoderCopyField, sizeof(decoderCopy)) || !decoderCopy) APS5_INVALID_ARG_EX;

    auto result = decoderCopy(decoder, rectangle, buffer, stride);
    if (result < 0) return result;

    constexpr std::size_t converterConvertOffset = 7 * sizeof(void*);
    if (converterAddress > std::numeric_limits<std::uintptr_t>::max() - converterConvertOffset) APS5_INVALID_ARG_EX;
    using ConverterConvert = std::int64_t (APS5_VABI*)(void*, const void*, std::uint8_t*, std::uint32_t);
    static_assert(sizeof(ConverterConvert) == sizeof(void*));
    ConverterConvert converterConvert = nullptr;
    const auto* converterConvertField = reinterpret_cast<const void*>(converterAddress + converterConvertOffset);
    if (!GuestCopyIn_nid_no_patch(&converterConvert, converterConvertField, sizeof(converterConvert)) || !converterConvert) APS5_INVALID_ARG_EX;

    result = converterConvert(converter, rectangle, buffer, stride);
    return result;
}

std::int64_t APS5_VABI PKFormatConverter_EnumConversions_nid_postfix(const JxrGuestGuid* sourcePF, std::uint32_t index, const JxrGuestGuid** targetPF) {
    if (!sourcePF || !targetPF) APS5_INVALID_ARG_EX;
    JxrGuestGuid localSource{};
    if (!GuestCopyIn_nid_no_patch(&localSource, sourcePF, sizeof(localSource))) APS5_INVALID_ARG_EX;
    const void* nativeTarget = nullptr;
    const auto result = JxrFormatConverterEnumConversions_nid_no_patch(&localSource, index, &nativeTarget);
    const auto* guestTarget = JxrExportedPixelFormat_nid_no_patch(nativeTarget);
    if (!GuestCopyOut_nid_no_patch(targetPF, &guestTarget, sizeof(guestTarget))) APS5_INVALID_ARG_EX;
    return result;
}

std::int64_t APS5_VABI PKFormatConverter_GetPixelFormat_nid_postfix(JxrGuestFormatConverter* converter, JxrGuestGuid* pixelFormat) {
    if (!converter || !pixelFormat) APS5_INVALID_ARG_EX;
    constexpr auto pixelFormatOffset = offsetof(JxrGuestFormatConverter, pixelFormat);
    const auto converterAddress = reinterpret_cast<std::uintptr_t>(converter);
    if (converterAddress > std::numeric_limits<std::uintptr_t>::max() - pixelFormatOffset) APS5_INVALID_ARG_EX;
    const auto* sourcePixelFormat = reinterpret_cast<const JxrGuestGuid*>(converterAddress + pixelFormatOffset);
    JxrGuestGuid copy{};
    if (!GuestCopyIn_nid_no_patch(&copy, sourcePixelFormat, sizeof(copy))) APS5_INVALID_ARG_EX;
    if (!GuestCopyOut_nid_no_patch(pixelFormat, &copy, sizeof(copy))) APS5_INVALID_ARG_EX;
    return WmpErrSuccess;
}

std::int64_t APS5_VABI PKFormatConverter_GetResolution_nid_postfix(JxrGuestFormatConverter* converter, float* x, float* y) {
    if (!converter) throw std::invalid_argument("null JXR format converter");
    void* decoder = nullptr;
    const auto decoderAddress = GuestFieldAddress(converter, offsetof(JxrGuestFormatConverter, decoder), sizeof(decoder));
    if (!GuestCopyIn_nid_no_patch(&decoder, reinterpret_cast<const void*>(decoderAddress), sizeof(decoder)) || !decoder) {
        throw std::invalid_argument("invalid JXR decoder field");
    }
    DecoderGetResolution getResolution = nullptr;
    const auto callbackAddress = GuestFieldAddress(decoder, 24, sizeof(getResolution));
    if (!GuestCopyIn_nid_no_patch(&getResolution, reinterpret_cast<const void*>(callbackAddress), sizeof(getResolution)) || !getResolution) {
        throw std::invalid_argument("invalid JXR resolution callback field");
    }
    return getResolution(decoder, x, y);
}

std::int64_t APS5_VABI PKFormatConverter_GetSize_nid_postfix(JxrGuestFormatConverter* converter, std::int32_t* width, std::int32_t* height) {
    if (!converter) APS5_INVALID_ARG_EX;
    constexpr auto decoderOffset = offsetof(JxrGuestFormatConverter, decoder);
    const auto converterAddress = reinterpret_cast<std::uintptr_t>(converter);
    if (converterAddress > std::numeric_limits<std::uintptr_t>::max() - decoderOffset) APS5_INVALID_ARG_EX;
    void* decoder = nullptr;
    const auto* decoderField = reinterpret_cast<const void*>(converterAddress + decoderOffset);
    if (!GuestCopyIn_nid_no_patch(&decoder, decoderField, sizeof(decoder)) || !decoder) APS5_INVALID_ARG_EX;

    constexpr std::size_t getSizeOffset = 2 * sizeof(void*);
    const auto decoderAddress = reinterpret_cast<std::uintptr_t>(decoder);
    if (decoderAddress > std::numeric_limits<std::uintptr_t>::max() - getSizeOffset) APS5_INVALID_ARG_EX;
    using DecoderGetSize = std::int64_t (APS5_VABI*)(void*, std::int32_t*, std::int32_t*);
    static_assert(sizeof(DecoderGetSize) == 8);
    DecoderGetSize getSize = nullptr;
    const auto* callbackField = reinterpret_cast<const void*>(decoderAddress + getSizeOffset);
    if (!GuestCopyIn_nid_no_patch(&getSize, callbackField, sizeof(getSize)) || !getSize) APS5_INVALID_ARG_EX;
    return getSize(decoder, width, height);
}

std::int64_t APS5_VABI PKFormatConverter_GetSourcePixelFormat_nid_postfix(JxrGuestFormatConverter* converter, JxrGuestGuid* pixelFormat) {
    if (!converter) APS5_INVALID_ARG_EX;
    constexpr auto decoderOffset = offsetof(JxrGuestFormatConverter, decoder);
    const auto converterAddress = reinterpret_cast<std::uintptr_t>(converter);
    if (converterAddress > std::numeric_limits<std::uintptr_t>::max() - decoderOffset) APS5_INVALID_ARG_EX;
    void* decoder = nullptr;
    const auto* decoderField = reinterpret_cast<const void*>(converterAddress + decoderOffset);
    if (!GuestCopyIn_nid_no_patch(&decoder, decoderField, sizeof(decoder)) || !decoder) APS5_INVALID_ARG_EX;

    constexpr std::size_t getPixelFormatOffset = sizeof(void*);
    const auto decoderAddress = reinterpret_cast<std::uintptr_t>(decoder);
    if (decoderAddress > std::numeric_limits<std::uintptr_t>::max() - getPixelFormatOffset) APS5_INVALID_ARG_EX;
    using DecoderGetPixelFormat = std::int64_t (APS5_VABI*)(void*, JxrGuestGuid*);
    static_assert(sizeof(DecoderGetPixelFormat) == sizeof(void*));
    DecoderGetPixelFormat getPixelFormat = nullptr;
    const auto* callbackField = reinterpret_cast<const void*>(decoderAddress + getPixelFormatOffset);
    if (!GuestCopyIn_nid_no_patch(&getPixelFormat, callbackField, sizeof(getPixelFormat)) || !getPixelFormat) APS5_INVALID_ARG_EX;

    return getPixelFormat(decoder, pixelFormat);
}

std::int64_t APS5_VABI PKFormatConverter_Release_nid_postfix(void** converter) {
    return PKFree_nid_postfix(converter);
}

std::int64_t APS5_VABI PKImageDecode_Copy_nid_postfix(void*, const void*, std::uint8_t*, std::uint32_t) {
    return WmpErrAbstractMethod;
}

std::int64_t APS5_VABI PKImageDecode_SelectFrame_nid_postfix(void* decoder, std::uint32_t frame) {
    return WmpErrSuccess;
}

std::int64_t APS5_VABI PKImageEncode_CreateNewFrame_nid_postfix(void* encoder, void* param, std::size_t paramSize) {
    return WmpErrSuccess;
}

std::int64_t APS5_VABI PKImageEncode_SetEXIFMetadata_WMP_nid_postfix(
    tagPKImageEncode* encoder, const std::uint8_t* metadata, std::uint32_t size) {
    return Jxr::SetImageEncodeMetadata(
        static_cast<void*>(encoder), metadata, size, offsetof(Jxr::ImageEncodeMetadataPrefix, exifMetadata),
        offsetof(Jxr::ImageEncodeMetadataPrefix, exifMetadataByteCount));
}

std::int64_t APS5_VABI PKImageEncode_SetGPSInfoMetadata_WMP_nid_postfix(
    tagPKImageEncode* encoder, const std::uint8_t* metadata, std::uint32_t size) {
    return Jxr::SetImageEncodeMetadata(
        static_cast<void*>(encoder), metadata, size, offsetof(Jxr::ImageEncodeMetadataPrefix, gpsInfoMetadata),
        offsetof(Jxr::ImageEncodeMetadataPrefix, gpsInfoMetadataByteCount));
}

std::int64_t APS5_VABI PKImageEncode_SetIPTCNAAMetadata_WMP_nid_postfix(
    tagPKImageEncode* encoder, const std::uint8_t* metadata, std::uint32_t size) {
    return Jxr::SetImageEncodeMetadata(
        static_cast<void*>(encoder), metadata, size, offsetof(Jxr::ImageEncodeMetadataPrefix, iptcNaaMetadata),
        offsetof(Jxr::ImageEncodeMetadataPrefix, iptcNaaMetadataByteCount));
}

std::int64_t APS5_VABI PKImageEncode_SetPhotoshopMetadata_WMP_nid_postfix(
    tagPKImageEncode* encoder, const std::uint8_t* metadata, std::uint32_t size) {
    return Jxr::SetImageEncodeMetadata(
        static_cast<void*>(encoder), metadata, size, offsetof(Jxr::ImageEncodeMetadataPrefix, photoshopMetadata),
        offsetof(Jxr::ImageEncodeMetadataPrefix, photoshopMetadataByteCount));
}

std::int64_t APS5_VABI PKImageEncode_SetXMPMetadata_WMP_nid_postfix(tagPKImageEncode* encoder,
                                                                   const std::uint8_t* metadata, std::uint32_t size) {
    if (!encoder) throw std::invalid_argument("XMP metadata setter requires an encoder");
    const auto headerDoneAddress = Jxr::MetadataGuestField(encoder, offsetof(Jxr::ImageEncodeMetadataPrefix, headerDone), sizeof(std::int32_t), __func__);
    const auto storedAddress = Jxr::MetadataGuestField(encoder, offsetof(Jxr::ImageEncodeMetadataPrefix, xmpMetadata), sizeof(std::uint8_t*), __func__);
    const auto storedSizeAddress = Jxr::MetadataGuestField(encoder, offsetof(Jxr::ImageEncodeMetadataPrefix, xmpMetadataByteCount), sizeof(std::uint32_t), __func__);
    if (Jxr::CopyInGuestField<std::int32_t>(headerDoneAddress, __func__) != 0) {
        static_cast<void>(Jxr::CopyInGuestField<std::uint32_t>(storedSizeAddress, __func__));
        const std::uint32_t zeroSize = 0;
        Jxr::CopyOutGuestField(storedSizeAddress, zeroSize, __func__);
        return Jxr::WmpErrOutOfSequence;
    }

    auto* previousPointer = Jxr::CopyInGuestField<std::uint8_t*>(storedAddress, __func__);
    static_cast<void>(Jxr::CopyInGuestField<std::uint32_t>(storedSizeAddress, __func__));
    Jxr::RequireWritableGuestField(storedAddress, sizeof(std::uint8_t*), __func__);
    Jxr::RequireWritableGuestField(storedSizeAddress, sizeof(std::uint32_t), __func__);

    void* previous = previousPointer;
    PKFree_nid_postfix(&previous);
    auto* clearedPointer = static_cast<std::uint8_t*>(previous);
    const std::uint32_t zeroSize = 0;
    Jxr::CopyOutGuestField(storedAddress, clearedPointer, __func__);
    Jxr::CopyOutGuestField(storedSizeAddress, zeroSize, __func__);

    constexpr char format[] = "<dc:format>image/vnd.ms-photo</dc:format>";
    constexpr char opening[] = "<dc:format>";
    constexpr char closing[] = "</dc:format>";
    constexpr std::size_t extra = 1 + sizeof(opening) - 1 + sizeof(closing) - 1 + sizeof(format) - 1;
    const auto allocationSize = static_cast<std::size_t>(static_cast<std::uint32_t>(size + 1U)) + extra - 1;
    void* allocation = nullptr;
    const auto allocationResult = PKAlloc_nid_postfix(&allocation, allocationSize);
    if (allocationResult < 0) return allocationResult;
    if (size == UINT32_MAX) {
        PKFree_nid_postfix(&allocation);
        throw std::length_error("XMP metadata size overflows the source length field");
    }
    if (size != 0 && metadata == nullptr) {
        PKFree_nid_postfix(&allocation);
        throw std::invalid_argument("XMP metadata setter requires input bytes");
    }
    auto* temporary = static_cast<char*>(allocation);
    if (size != 0 && !Jxr::CopyInGuestBytes(temporary, metadata, size)) {
        PKFree_nid_postfix(&allocation);
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    }
    temporary[size] = '\0';
    const auto inputSize = std::strlen(temporary);
    auto* formatBegin = std::strstr(temporary, opening);
    std::size_t outputSize = inputSize;
    if (formatBegin != nullptr) {
        auto* formatEnd = std::strstr(formatBegin, closing);
        auto* nestedTag = std::strchr(formatBegin + sizeof(opening) - 1, '<');
        if (formatEnd == nullptr || nestedTag != formatEnd) {
            PKFree_nid_postfix(&allocation);
            return -1;
        }
        formatEnd += sizeof(closing) - 1;
        const auto beginOffset = static_cast<std::size_t>(formatBegin - temporary);
        const auto endOffset = static_cast<std::size_t>(formatEnd - temporary);
        outputSize = inputSize - (endOffset - beginOffset) + sizeof(format) - 1;
        const auto tailSize = inputSize - endOffset;
        if (tailSize != 0) std::memmove(formatBegin + sizeof(format) - 1, temporary + endOffset, tailSize);
        std::memcpy(formatBegin, format, tailSize == 0 ? sizeof(format) : sizeof(format) - 1);
    }
    auto* storedPointer = static_cast<std::uint8_t*>(allocation);
    const auto storedOutputSize = static_cast<std::uint32_t>(outputSize);
    const int ptrErrno = errno;
    const bool ptrOk = GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(storedAddress), &storedPointer, sizeof(storedPointer));
    errno = ptrErrno;
    if (!ptrOk) {
        PKFree_nid_postfix(&allocation);
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    }
    const int sizeErrno = errno;
    const bool sizeOk = GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(storedSizeAddress), &storedOutputSize, sizeof(storedOutputSize));
    errno = sizeErrno;
    if (!sizeOk) {
        PKFree_nid_postfix(&allocation);
        auto* nullPointer = static_cast<std::uint8_t*>(allocation);
        const int rollbackErrno = errno;
        static_cast<void>(GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(storedAddress), &nullPointer, sizeof(nullPointer)));
        errno = rollbackErrno;
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    }
    return allocationResult;
}

std::int64_t APS5_VABI PKImageEncode_Terminate_nid_postfix(void* encoder) {
    return WmpErrSuccess;
}

std::int64_t APS5_VABI PKImageEncode_Transcode_nid_postfix(void* encoder, void* converter, void* rectangle) {
    return PKImageEncode_Transcode_impl_nid_no_patch(encoder, converter, rectangle);
}

extern "C" std::int64_t PKImageEncode_WriteSource_impl_nid_no_patch(void* encoder, void* converter, void* rectangle);

std::int64_t APS5_VABI PKImageEncode_WriteSource_nid_postfix(void* encoder, void* converter, void* rectangle) {
    return PKImageEncode_WriteSource_impl_nid_no_patch(encoder, converter, rectangle);
}

std::int64_t APS5_VABI ReadWS_Memory_nid_postfix(Jxr::Stream* stream, void* buffer, std::size_t size) {
    if (!stream) APS5_INVALID_ARG_EX;
    ErrnoGuard errnoGuard;
    std::array<std::uintptr_t, 4> state{};
    if (!GuestCopyIn_nid_no_patch(&state, &stream->state, sizeof(state))) APS5_INVALID_ARG_EX;
    if (state[MemorySize] < state[MemoryPosition]) return WmpErrSuccess;
    if (state[MemoryPosition] + size < state[MemoryPosition]) return WmpErrBufferOverflow;
    if (state[MemorySize] < state[MemoryPosition] + size) size = state[MemorySize] - state[MemoryPosition];
    if (size != 0) {
        if (!buffer || !state[MemoryBuffer]) APS5_INVALID_ARG_EX;
        if (state[MemoryPosition] > std::numeric_limits<std::uintptr_t>::max() - state[MemoryBuffer]) APS5_INVALID_ARG_EX;
        if (!CopyGuestRange(reinterpret_cast<std::uintptr_t>(buffer), state[MemoryBuffer] + state[MemoryPosition], size)) APS5_INVALID_ARG_EX;
    }
    const std::uintptr_t nextPosition = state[MemoryPosition] + size;
    if (!GuestCopyOut_nid_no_patch(&stream->state[MemoryPosition], &nextPosition, sizeof(nextPosition))) APS5_INVALID_ARG_EX;
    return WmpErrSuccess;
}

std::int64_t APS5_VABI SetPosWS_Memory_nid_postfix(Jxr::Stream* stream, std::size_t position) {
    if (!stream) APS5_INVALID_ARG_EX;
    const std::uintptr_t value = position;
    ErrnoGuard errnoGuard;
    if (!GuestCopyOut_nid_no_patch(&stream->state[MemoryPosition], &value, sizeof(value))) APS5_INVALID_ARG_EX;
    return WmpErrSuccess;
}

std::int64_t APS5_VABI WMPAlloc_nid_postfix(void** memory, std::size_t size) {
    if (!memory) APS5_INVALID_ARG_EX;
    void* allocated = calloc_nid_postfix(1, size);
    if (!GuestCopyOut_nid_no_patch(memory, &allocated, sizeof(allocated))) {
        if (allocated != nullptr) free_nid_postfix(allocated);
        APS5_INVALID_ARG_EX;
    }
    return allocated ? WmpErrSuccess : WmpErrOutOfMemory;
}

std::int64_t APS5_VABI WMPFree_nid_postfix(void** memory) {
    if (!memory) APS5_INVALID_ARG_EX;
    void* ptr = nullptr;
    if (!GuestCopyIn_nid_no_patch(&ptr, memory, sizeof(ptr))) APS5_INVALID_ARG_EX;
    if (ptr != nullptr) {
        void* nullPtr = nullptr;
        if (!GuestCopyOut_nid_no_patch(memory, &nullPtr, sizeof(nullPtr))) APS5_INVALID_ARG_EX;
        free_nid_postfix(ptr);
    }
    return WmpErrSuccess;
}

std::int64_t APS5_VABI WriteWS_Memory_nid_postfix(Jxr::Stream* stream, const void* buffer, std::size_t size) {
    if (!stream) APS5_INVALID_ARG_EX;
    ErrnoGuard errnoGuard;
    std::array<std::uintptr_t, 4> state{};
    if (!GuestCopyIn_nid_no_patch(&state, &stream->state, sizeof(state))) APS5_INVALID_ARG_EX;
    if (state[MemoryPosition] + size < state[MemoryPosition] || state[MemorySize] < state[MemoryPosition] + size) return WmpErrBufferOverflow;
    if (size != 0) {
        if (!buffer || !state[MemoryBuffer]) APS5_INVALID_ARG_EX;
        if (state[MemoryPosition] > std::numeric_limits<std::uintptr_t>::max() - state[MemoryBuffer]) APS5_INVALID_ARG_EX;
        if (!CopyGuestRange(state[MemoryBuffer] + state[MemoryPosition], reinterpret_cast<std::uintptr_t>(buffer), size)) APS5_INVALID_ARG_EX;
    }
    const std::uintptr_t nextPosition = state[MemoryPosition] + size;
    if (!GuestCopyOut_nid_no_patch(&stream->state[MemoryPosition], &nextPosition, sizeof(nextPosition))) APS5_INVALID_ARG_EX;
    return WmpErrSuccess;
}

std::int64_t APS5_VABI detachISRead_nid_postfix(void* codec, Jxr::BitIo* io) {
    if (!io) APS5_INVALID_ARG_EX;
    Jxr::BitIo guestIo{};
    const int initialErrno = errno;
    const bool initialCopied = GuestCopyIn_nid_no_patch(&guestIo, io, sizeof(guestIo));
    errno = initialErrno;
    if (!initialCopied || !guestIo.stream) APS5_INVALID_ARG_EX;
    auto* stream = guestIo.stream;
    const int flushWriteErrno = errno;
    const bool ioWritable = GuestCopyOut_nid_no_patch(io, &guestIo, sizeof(guestIo));
    errno = flushWriteErrno;
    if (!ioWritable) APS5_INVALID_ARG_EX;
    flushToByte_nid_postfix(io);
    const int afterFlushErrno = errno;
    const bool afterFlushCopied = GuestCopyIn_nid_no_patch(&guestIo, io, sizeof(guestIo));
    errno = afterFlushErrno;
    if (!afterFlushCopied || (guestIo.bitsUsed & 7) != 0) APS5_INVALID_ARG_EX;
    const auto result = readIS_nid_postfix(codec, io);
    if (result < 0) return result;
    const int afterReadErrno = errno;
    const bool afterReadCopied = GuestCopyIn_nid_no_patch(&guestIo, io, sizeof(guestIo));
    errno = afterReadErrno;
    if (!afterReadCopied || !guestIo.start || !guestIo.current) APS5_INVALID_ARG_EX;
    constexpr std::uintptr_t packetSize = 8192;
    const auto start = reinterpret_cast<std::uintptr_t>(guestIo.start);
    const auto current = reinterpret_cast<std::uintptr_t>(guestIo.current);
    const auto byteOffset = static_cast<std::uintptr_t>(guestIo.bitsUsed / 8);
    if (start > UINTPTR_MAX - packetSize || current > UINTPTR_MAX - byteOffset) APS5_INVALID_ARG_EX;
    const auto end = start + packetSize;
    const auto position = current + byteOffset;
    const auto remaining = end - position;
    Jxr::Stream guestStream{};
    const int streamErrno = errno;
    const bool streamCopied = GuestCopyIn_nid_no_patch(&guestStream, stream, sizeof(guestStream));
    errno = streamErrno;
    if (!streamCopied || !guestStream.setPosition) APS5_INVALID_ARG_EX;
    guestStream.setPosition(stream, guestIo.referenceOffset - remaining);
    Jxr::Stream* clearedStream = nullptr;
    const int clearErrno = errno;
    const bool cleared = GuestCopyOut_nid_no_patch(&io->stream, &clearedStream, sizeof(clearedStream));
    errno = clearErrno;
    if (!cleared) APS5_INVALID_ARG_EX;
    return result;
}

std::int64_t APS5_VABI detachISWrite_nid_postfix(void* codec, Jxr::BitIo* io) {
    if (!io) APS5_INVALID_ARG_EX;
    Jxr::BitIo guestIo{};
    const int initialErrno = errno;
    const bool initialCopied = GuestCopyIn_nid_no_patch(&guestIo, io, sizeof(guestIo));
    errno = initialErrno;
    if (!initialCopied || (guestIo.bitsUsed & 7) != 0) APS5_INVALID_ARG_EX;
    const auto result = writeIS_nid_postfix(codec, io);
    if (result < 0) return result;
    const int afterWriteErrno = errno;
    const bool afterWriteCopied = GuestCopyIn_nid_no_patch(&guestIo, io, sizeof(guestIo));
    errno = afterWriteErrno;
    if (!afterWriteCopied || !guestIo.stream || !guestIo.start || !guestIo.current) APS5_INVALID_ARG_EX;
    Jxr::Stream guestStream{};
    const int streamErrno = errno;
    const bool streamCopied = GuestCopyIn_nid_no_patch(&guestStream, guestIo.stream, sizeof(guestStream));
    errno = streamErrno;
    if (!streamCopied || !guestStream.write) APS5_INVALID_ARG_EX;
    const auto start = reinterpret_cast<std::uintptr_t>(guestIo.start);
    const auto current = reinterpret_cast<std::uintptr_t>(guestIo.current);
    const auto byteCount = static_cast<std::uintptr_t>(guestIo.bitsUsed / 8);
    if (current > UINTPTR_MAX - byteCount) APS5_INVALID_ARG_EX;
    const auto end = current + byteCount;
    const auto writeResult = guestStream.write(guestIo.stream, guestIo.start, end - start);
    if (writeResult < 0) return writeResult;
    Jxr::Stream* clearedStream = nullptr;
    const int clearErrno = errno;
    const bool cleared = GuestCopyOut_nid_no_patch(&io->stream, &clearedStream, sizeof(clearedStream));
    errno = clearErrno;
    if (!cleared) APS5_INVALID_ARG_EX;
    return writeResult;
}

std::int32_t APS5_VABI initPostProc_nid_postfix(JxrGuestPostProcInfo* (*postProcInfo)[2], std::size_t mbWidth, std::size_t numChannels) {
    if (numChannels != 0 && postProcInfo == nullptr) APS5_INVALID_ARG_EX;

    for (std::size_t channel = 0; channel < numChannels; ++channel) {
        for (std::size_t slot = 0; slot < 2; ++slot) {
            if (sizeof(int) == 4 && ((((mbWidth + 2) >> 16) * sizeof(JxrGuestPostProcInfo)) & 0xffff0000)) return -1;

            if (mbWidth > std::numeric_limits<std::size_t>::max() - 2 ||
                mbWidth + 2 > std::numeric_limits<std::size_t>::max() / sizeof(JxrGuestPostProcInfo)) APS5_INVALID_ARG_EX;

            auto* allocation = static_cast<JxrGuestPostProcInfo*>(malloc_nid_postfix((mbWidth + 2) * sizeof(JxrGuestPostProcInfo)));
            postProcInfo[channel][slot] = allocation;
            if (allocation == nullptr) return -1;
            ++postProcInfo[channel][slot];

            auto* leftBoundary = postProcInfo[channel][slot] - 1;
            leftBoundary->mbTexture = 3;
            for (std::size_t row = 0; row < 4; ++row) {
                for (std::size_t column = 0; column < 4; ++column) {
                    leftBoundary->blockTexture[row][column] = 3;
                }
            }
            std::memcpy(postProcInfo[channel][slot] + mbWidth, leftBoundary, sizeof(*leftBoundary));
        }
    }

    return 0;
}

void APS5_VABI termPostProc_nid_postfix(JxrGuestPostProcInfo* (*postProcInfo)[2], std::size_t numChannels) {
    if (numChannels != 0 && postProcInfo == nullptr) APS5_INVALID_ARG_EX;

    for (std::size_t channel = 0; channel < numChannels; ++channel) {
        for (std::size_t slot = 0; slot < 2; ++slot) {
            if (postProcInfo[channel][slot] != nullptr) {
                free_nid_postfix(postProcInfo[channel][slot] - 1);
            }
        }
    }
}

}
