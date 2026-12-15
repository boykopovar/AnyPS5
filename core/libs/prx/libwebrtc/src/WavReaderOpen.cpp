/* Derived from common_audio/wav_file.cc, common_audio/wav_header.cc and rtc_base/system/file_wrapper.cc@8d78f5de6c27b2c793039989ea381f1428fb0100 */
/*
 *  Copyright (c) 2014 The WebRTC project authors. All Rights Reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */


/*
 *  Copyright (c) 2012 The WebRTC project authors. All Rights Reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */


/*
 * Copyright (c) 2011, The WebRTC project authors. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *   * Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 *
 *   * Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in
 *     the documentation and/or other materials provided with the
 *     distribution.
 *
 *   * Neither the name of Google nor the names of its contributors may
 *     be used to endorse or promote products derived from this software
 *     without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

constexpr std::size_t GuestChunk = 4096;
constexpr int SeekCur = 1;
constexpr std::int32_t FormatPcm = 1;
constexpr std::int32_t FormatIeeeFloat = 3;
constexpr std::size_t PcmWavHeaderSize = 44;
constexpr std::size_t IeeeFloatWavHeaderSize = 58;

struct ChunkHeader {
    std::uint32_t id;
    std::uint32_t size;
};

struct RiffHeader {
    ChunkHeader header;
    std::uint32_t format;
};

struct FmtPcmSubchunk {
    ChunkHeader header;
    std::uint16_t audioFormat;
    std::uint16_t numChannels;
    std::uint32_t sampleRate;
    std::uint32_t byteRate;
    std::uint16_t blockAlign;
    std::uint16_t bitsPerSample;
};

static_assert(sizeof(ChunkHeader) == 8);
static_assert(sizeof(RiffHeader) == 12);
static_assert(sizeof(FmtPcmSubchunk) == 24);
static_assert(offsetof(FmtPcmSubchunk, audioFormat) == 8);
static_assert(offsetof(FmtPcmSubchunk, bitsPerSample) == 22);

constexpr std::uint32_t FmtPcmSubchunkSize = sizeof(FmtPcmSubchunk) - sizeof(ChunkHeader);

class ErrnoGuard {
public:
    ErrnoGuard() : savedErrno(errno) {}
    ~ErrnoGuard() { errno = savedErrno; }

private:
    int savedErrno;
};

constexpr std::uint32_t FourCc(char a, char b, char c, char d) {
    return static_cast<std::uint32_t>(static_cast<unsigned char>(a)) | static_cast<std::uint32_t>(static_cast<unsigned char>(b)) << 8 |
        static_cast<std::uint32_t>(static_cast<unsigned char>(c)) << 16 | static_cast<std::uint32_t>(static_cast<unsigned char>(d)) << 24;
}

class HeaderReader {
public:
    explicit HeaderReader(FileStream* file) : file(file) {}

    std::size_t Read(void* buffer, std::size_t bytes) {
        const std::size_t count = fread_nid_postfix(buffer, 1, bytes, file);
        position += static_cast<std::int64_t>(count);
        return count;
    }

    bool SeekForward(std::uint32_t bytes) {
        const bool success = fseek_nid_postfix(file, bytes, SeekCur) == 0;
        if (success)
            position += bytes;
        return success;
    }

    std::int64_t Position() const { return position; }

private:
    FileStream* file;
    std::int64_t position = 0;
};

bool FindWaveChunk(ChunkHeader& chunk, HeaderReader& reader, std::uint32_t soughtId) {
    for (;;) {
        if (reader.Read(&chunk, sizeof(chunk)) != sizeof(chunk))
            return false;
        if (chunk.id == soughtId)
            return true;
        if (!reader.SeekForward(chunk.size))
            return false;
    }
}

bool ReadFmtChunkData(FmtPcmSubchunk& fmt, HeaderReader& reader) {
    if (reader.Read(&fmt.audioFormat, FmtPcmSubchunkSize) != FmtPcmSubchunkSize)
        return false;
    if (fmt.header.size != FmtPcmSubchunkSize) {
        std::int16_t extensionSize = 0;
        if (FmtPcmSubchunkSize + sizeof(extensionSize) != fmt.header.size)
            return false;
        if (reader.Read(&extensionSize, sizeof(extensionSize)) != sizeof(extensionSize))
            return false;
        if (extensionSize != 0)
            return false;
    }
    return true;
}

std::int32_t MapHeaderFieldToWavFormat(std::uint16_t value) {
    if (value == FormatPcm)
        return FormatPcm;
    if (value == FormatIeeeFloat)
        return FormatIeeeFloat;
    throw std::runtime_error("WavReader: Unsupported WAV format");
}

std::uint32_t RiffChunkSize(std::size_t bytesInPayload, std::size_t headerSize) {
    return static_cast<std::uint32_t>(bytesInPayload + headerSize - sizeof(ChunkHeader));
}

bool CheckWavParameters(std::size_t numChannels, std::int32_t sampleRate, std::int32_t format, std::size_t bytesPerSample, std::size_t numSamples) {
    if (numChannels == 0 || sampleRate <= 0 || bytesPerSample == 0)
        return false;
    if (static_cast<std::uint64_t>(sampleRate) > std::numeric_limits<std::uint32_t>::max())
        return false;
    if (numChannels > std::numeric_limits<std::uint16_t>::max())
        return false;
    if (static_cast<std::uint64_t>(bytesPerSample) * 8 > std::numeric_limits<std::uint16_t>::max())
        return false;
    if (static_cast<std::uint64_t>(sampleRate) * numChannels * bytesPerSample > std::numeric_limits<std::uint32_t>::max())
        return false;
    if (format == FormatPcm && bytesPerSample != 1 && bytesPerSample != 2)
        return false;
    if (format == FormatIeeeFloat && bytesPerSample != 4)
        return false;
    const std::size_t headerSize = PcmWavHeaderSize - sizeof(ChunkHeader);
    const std::size_t maxSamples = (std::numeric_limits<std::uint32_t>::max() - headerSize) / bytesPerSample;
    if (numSamples > maxSamples)
        return false;
    return numSamples % numChannels == 0;
}

bool ReadWavHeader(HeaderReader& reader, WebRtcWavReader& result) {
    RiffHeader riff{};
    if (reader.Read(&riff, sizeof(riff)) != sizeof(riff))
        return false;
    if (riff.header.id != FourCc('R', 'I', 'F', 'F') || riff.format != FourCc('W', 'A', 'V', 'E'))
        return false;
    FmtPcmSubchunk fmt{};
    if (!FindWaveChunk(fmt.header, reader, FourCc('f', 'm', 't', ' ')) || !ReadFmtChunkData(fmt, reader))
        return false;
    ChunkHeader data{};
    if (!FindWaveChunk(data, reader, FourCc('d', 'a', 't', 'a')))
        return false;
    result.format = MapHeaderFieldToWavFormat(fmt.audioFormat);
    result.numChannels = fmt.numChannels;
    result.sampleRate = static_cast<std::int32_t>(fmt.sampleRate);
    const std::size_t bytesPerSample = fmt.bitsPerSample / 8;
    const std::size_t bytesInPayload = data.size;
    if (bytesPerSample == 0)
        return false;
    result.numSamplesInFile = bytesInPayload / bytesPerSample;
    const std::size_t headerSize = result.format == FormatPcm ? PcmWavHeaderSize : IeeeFloatWavHeaderSize;
    if (riff.header.size < RiffChunkSize(bytesInPayload, headerSize))
        return false;
    if (fmt.byteRate != static_cast<std::uint32_t>(result.numChannels * static_cast<std::size_t>(result.sampleRate) * bytesPerSample))
        return false;
    if (fmt.blockAlign != static_cast<std::uint16_t>(result.numChannels * bytesPerSample))
        return false;
    if (!CheckWavParameters(result.numChannels, result.sampleRate, result.format, bytesPerSample, result.numSamplesInFile))
        return false;
    result.dataStartPos = reader.Position();
    return true;
}

std::string ReadFileName(const char* data, std::size_t size, const char* function) {
    ErrnoGuard errnoGuard;
    std::string name;
    if (size != 0 && (!data || !GuestReadable_nid_no_patch(data, size)))
        GuestFault_nid_no_patch(function);
    std::array<char, GuestChunk> chunk{};
    for (std::size_t offset = 0; offset < size; offset += chunk.size()) {
        const std::size_t count = std::min(chunk.size(), size - offset);
        if (!GuestCopyIn_nid_no_patch(chunk.data(), data + offset, count))
            GuestFault_nid_no_patch(function);
        name.append(chunk.data(), count);
    }
    if (name.find('\0') != std::string::npos)
        throw std::runtime_error("FileWrapper: Invalid filename, containing NUL character");
    return name;
}

bool Writable(void* address, std::size_t size) {
    ErrnoGuard errnoGuard;
    const GuestArena::HostWrite hostWrite(address, size);
    return hostWrite.Open() && GuestWritable_nid_no_patch(address, size);
}

void Store(void* address, const void* value, std::size_t size, FileStream* file, const char* function) {
    bool stored = false;
    if (address && Writable(address, size)) {
        ErrnoGuard errnoGuard;
        stored = GuestCopyOut_nid_no_patch(address, value, size);
    }
    if (stored)
        return;
    if (file)
        fclose_nid_postfix(file);
    GuestFault_nid_no_patch(function);
}

WebRtcWavReader ReadReader(const WebRtcWavReader* reader, const char* function) {
    WebRtcWavReader local{};
    ErrnoGuard errnoGuard;
    if (!reader || !GuestCopyIn_nid_no_patch(&local, reader, sizeof(local)))
        GuestFault_nid_no_patch(function);
    return local;
}

void APS5_VABI WavReaderDestroy_nid_no_patch(WebRtcWavReader* reader) {
    _ZN6webrtc9WavReader5CloseEv_nid_postfix(reader);
    _ZN6webrtc11FileWrapper5CloseEv_nid_postfix(&reader->file);
}

void APS5_VABI WavReaderDelete_nid_no_patch(WebRtcWavReader* reader) {
    WavReaderDestroy_nid_no_patch(reader);
    _ZdlPv_nid_postfix(reader);
}

std::int32_t APS5_VABI WavReaderSampleRate_nid_no_patch(const WebRtcWavReader* reader) {
    return ReadReader(reader, __func__).sampleRate;
}

std::size_t APS5_VABI WavReaderNumChannels_nid_no_patch(const WebRtcWavReader* reader) {
    return ReadReader(reader, __func__).numChannels;
}

std::size_t APS5_VABI WavReaderNumSamples_nid_no_patch(const WebRtcWavReader* reader) {
    return ReadReader(reader, __func__).numSamplesInFile;
}

const void* const WavReaderVtable[] = {
    nullptr,
    nullptr,
    reinterpret_cast<const void*>(&WavReaderDestroy_nid_no_patch),
    reinterpret_cast<const void*>(&WavReaderDelete_nid_no_patch),
    reinterpret_cast<const void*>(&WavReaderSampleRate_nid_no_patch),
    reinterpret_cast<const void*>(&WavReaderNumChannels_nid_no_patch),
    reinterpret_cast<const void*>(&WavReaderNumSamples_nid_no_patch),
};

}

extern "C" {

WebRtcFileWrapper* APS5_VABI _ZN6webrtc11FileWrapper13OpenWriteOnlyENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEPi_nid_postfix(
    WebRtcFileWrapper* result, const char* fileName, std::size_t fileNameSize, std::int32_t* error) {
    const std::string name = ReadFileName(fileName, fileNameSize, __func__);
    FileStream* const file = fopen_nid_postfix(name.c_str(), "wb");
    if (!file && error) {
        const std::int32_t value = errno;
        if (!Writable(error, sizeof(*error)) || !GuestCopyOut_nid_no_patch(error, &value, sizeof(value)))
            GuestFault_nid_no_patch(__func__);
    }
    const WebRtcFileWrapper wrapper{file};
    Store(result, &wrapper, sizeof(wrapper), file, __func__);
    return result;
}

void APS5_VABI _ZN6webrtc9WavReaderC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEE_nid_postfix(
    WebRtcWavReader* reader, const char* fileName, std::size_t fileNameSize) {
    const std::string name = ReadFileName(fileName, fileNameSize, __func__);
    FileStream* const file = fopen_nid_postfix(name.c_str(), "rb");
    WebRtcWavReader local{};
    local.vtable = &WavReaderVtable[2];
    local.file.file = file;
    if (!reader || !Writable(reader, sizeof(*reader))) {
        if (file)
            fclose_nid_postfix(file);
        GuestFault_nid_no_patch(__func__);
    }
    if (!file)
        throw std::runtime_error("WavReader: Invalid file. Could not create file handle for wav file.");
    HeaderReader headerReader(file);
    bool valid = false;
    try {
        valid = ReadWavHeader(headerReader, local);
    } catch (...) {
        fclose_nid_postfix(file);
        throw;
    }
    if (!valid) {
        fclose_nid_postfix(file);
        throw std::runtime_error("WavReader: Check failed: ReadWavHeader");
    }
    local.numUnreadSamples = local.numSamplesInFile;
    Store(reader, &local, sizeof(local), file, __func__);
}

}
