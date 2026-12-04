// Derived from Source/WTF/wtf/SHA1.cpp@c55364d53f971f63a709976f168d932d558b8909
/*
 * Copyright (C) 2011 Google Inc. All rights reserved.
 * Copyright (C) 2015 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (C) 2011, 2014-2015 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 *
 * Derived from Source/WTF/wtf/persistence/PersistentCoders.cpp@c55364d53f971f63a709976f168d932d558b8909
 */

/*
 * Copyright (C) 2010, 2014 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 *
 * Derived from Source/WTF/wtf/persistence/PersistentEncoder.cpp@c55364d53f971f63a709976f168d932d558b8909
 */

#include "prx/libSceJsc/include/WtfSha1Exports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceJsc/src/WtfStringAbi.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using Jsc::WtfAbi::PersistenceAllocator;
using Jsc::WtfAbi::PersistenceEncoder;
using Jsc::WtfAbi::SHA1;

std::atomic<const PersistenceAllocator*> registeredPersistenceAllocator{nullptr};

constexpr std::size_t BlockSize = 64;
constexpr std::size_t LengthOffset = 56;

std::uint32_t F(int t, std::uint32_t b, std::uint32_t c, std::uint32_t d) {
    if (t < 20) return (b & c) | ((~b) & d);
    if (t < 40) return b ^ c ^ d;
    if (t < 60) return (b & c) | (b & d) | (c & d);
    return b ^ c ^ d;
}

std::uint32_t K(int t) {
    if (t < 20) return 0x5a827999;
    if (t < 40) return 0x6ed9eba1;
    if (t < 60) return 0x8f1bbcdc;
    return 0xca62c1d6;
}

std::uint32_t RotateLeft(int n, std::uint32_t x) {
    return (x << n) | (x >> (32 - n));
}

void ProcessBlock(SHA1& sha1) {
    std::uint32_t w[80] = {0};
    for (int t = 0; t < 16; ++t) {
        const std::uint8_t* bytes = sha1.buffer + t * 4;
        w[t] = (std::uint32_t{bytes[0]} << 24) | (std::uint32_t{bytes[1]} << 16) | (std::uint32_t{bytes[2]} << 8) | bytes[3];
    }
    for (int t = 16; t < 80; ++t)
        w[t] = RotateLeft(1, w[t - 3] ^ w[t - 8] ^ w[t - 14] ^ w[t - 16]);

    std::uint32_t a = sha1.hash[0];
    std::uint32_t b = sha1.hash[1];
    std::uint32_t c = sha1.hash[2];
    std::uint32_t d = sha1.hash[3];
    std::uint32_t e = sha1.hash[4];

    for (int t = 0; t < 80; ++t) {
        std::uint32_t temp = RotateLeft(5, a) + F(t, b, c, d) + e + w[t] + K(t);
        e = d;
        d = c;
        c = RotateLeft(30, b);
        b = a;
        a = temp;
    }

    sha1.hash[0] += a;
    sha1.hash[1] += b;
    sha1.hash[2] += c;
    sha1.hash[3] += d;
    sha1.hash[4] += e;

    sha1.cursor = 0;
}

void Finalize(SHA1& sha1) {
    sha1.buffer[sha1.cursor++] = 0x80;
    if (sha1.cursor > LengthOffset) {
        while (sha1.cursor < BlockSize)
            sha1.buffer[sha1.cursor++] = 0x00;
        ProcessBlock(sha1);
    }

    for (std::size_t i = sha1.cursor; i < LengthOffset; ++i)
        sha1.buffer[i] = 0x00;

    std::uint64_t bits = sha1.totalBytes * 8;
    for (int i = 0; i < 8; ++i) {
        sha1.buffer[LengthOffset + (7 - i)] = bits & 0xFF;
        bits >>= 8;
    }
    sha1.cursor = BlockSize;
    ProcessBlock(sha1);
}

void AddBytes(SHA1& sha1, const std::uint8_t* input, std::size_t length) {
    while (length--) {
        sha1.buffer[sha1.cursor++] = *input++;
        ++sha1.totalBytes;
        if (sha1.cursor == BlockSize) ProcessBlock(sha1);
    }
}

void Reset(SHA1& sha1) {
    sha1.cursor = 0;
    sha1.totalBytes = 0;
    sha1.hash[0] = 0x67452301;
    sha1.hash[1] = 0xefcdab89;
    sha1.hash[2] = 0x98badcfe;
    sha1.hash[3] = 0x10325476;
    sha1.hash[4] = 0xc3d2e1f0;
    std::memset(sha1.buffer, 0, sizeof(sha1.buffer));
}

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

void CopyIn(void* destination, const void* source, std::size_t bytes, const std::string& message) {
    if (bytes == 0) return;
    if (!ValidSpan(source, bytes)) throw std::invalid_argument(message);
    const ErrnoGuard savedErrno;
    if (!GuestCopyIn_nid_no_patch(destination, source, bytes)) throw std::invalid_argument(message);
}

void PreflightRead(const void* source, std::size_t bytes, const std::string& message) {
    if (bytes == 0) return;
    if (!ValidSpan(source, bytes)) throw std::invalid_argument(message);
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    if (!GuestReadable_nid_no_patch(source, bytes)) throw std::invalid_argument(message);
}

void CopyInUnsynced(void* destination, const void* source, std::size_t bytes, const std::string& message) {
    if (bytes == 0) return;
    if (!ValidSpan(source, bytes)) throw std::invalid_argument(message);
    const ErrnoGuard savedErrno;
    if (!GuestCopyInUnsynced_nid_no_patch(destination, source, bytes)) throw std::invalid_argument(message);
}

void CopyOut(void* destination, const void* source, std::size_t bytes, const std::string& message) {
    if (bytes == 0) return;
    if (!ValidSpan(destination, bytes)) throw std::invalid_argument(message);
    const ErrnoGuard savedErrno;
    if (!GuestCopyOut_nid_no_patch(destination, source, bytes)) throw std::invalid_argument(message);
}

class CheckedWrite {
public:
    bool Open(void* target, std::size_t size) {
        if (!ValidSpan(target, size)) return false;
        const ErrnoGuard savedErrno;
        writeGuard.emplace(target, size);
        if (!writeGuard->Open() || !GuestWritable_nid_no_patch(target, size)) {
            writeGuard.reset();
            return false;
        }
        destination = target;
        bytes = size;
        return true;
    }

    void OpenOrThrow(void* target, std::size_t size, const std::string& message) {
        if (!Open(target, size)) throw std::invalid_argument(message);
    }

    void WriteOrThrow(const void* source, const std::string& message) const {
        if (!destination) throw std::invalid_argument(message);
        const ErrnoGuard savedErrno;
        if (!GuestCopyOut_nid_no_patch(destination, source, bytes)) throw std::invalid_argument(message);
    }

private:
    std::optional<GuestArena::HostWrite> writeGuard;
    void* destination = nullptr;
    std::size_t bytes = 0;
};

struct AllocationGuard {
    const PersistenceAllocator* allocator = nullptr;
    void* storage = nullptr;

    ~AllocationGuard() {
        if (storage && allocator && allocator->deallocate) allocator->deallocate(storage);
    }

    void* Release() noexcept {
        void* released = storage;
        storage = nullptr;
        return released;
    }
};

struct EncoderHeader {
    std::uint8_t* buffer;
    unsigned capacity;
    unsigned size;
};

static_assert(sizeof(EncoderHeader) == 16);
static_assert(offsetof(EncoderHeader, buffer) == offsetof(PersistenceEncoder, buffer));
static_assert(offsetof(EncoderHeader, capacity) == offsetof(PersistenceEncoder, capacity));
static_assert(offsetof(EncoderHeader, size) == offsetof(PersistenceEncoder, size));

constexpr unsigned BoolSalt = 3;
constexpr unsigned UInt32Salt = 11;
constexpr unsigned DataSalt = 101;
constexpr std::uint32_t NullStringLength = std::numeric_limits<std::uint32_t>::max();
constexpr std::uint32_t MaxDecodedLength = std::numeric_limits<std::int32_t>::max();

void ReadAndCheckDecoder(const void* result, const Jsc::WtfAbi::PersistenceDecoder* decoder,
                         Jsc::WtfAbi::PersistenceDecoder& localDecoder, const std::string& name) {
    if (!result || !decoder) throw std::invalid_argument(name + " requires return storage and a decoder");
    CopyIn(&localDecoder, decoder, sizeof(localDecoder), name + ": unreadable decoder");
    if (localDecoder.sha1.cursor >= BlockSize) throw std::invalid_argument(name + ": buffer cursor out of range");
    if (localDecoder.bufferPosition > localDecoder.bufferEnd) throw std::invalid_argument(name + ": position past the buffer end");
}

std::size_t Remaining(const Jsc::WtfAbi::PersistenceDecoder& decoder) {
    return static_cast<std::size_t>(decoder.bufferEnd - decoder.bufferPosition);
}

bool DecodeNumberChecked(Jsc::WtfAbi::PersistenceDecoder& decoder, unsigned salt, void* value, std::size_t size, const std::string& name) {
    if (Remaining(decoder) < size) return false;
    CopyIn(value, decoder.bufferPosition, size, name + ": unreadable input buffer");
    decoder.bufferPosition += size;
    AddBytes(decoder.sha1, reinterpret_cast<const std::uint8_t*>(&salt), sizeof(salt));
    AddBytes(decoder.sha1, static_cast<const std::uint8_t*>(value), size);
    return true;
}

const PersistenceAllocator* RequireAllocator(const std::string& name, const char* reason) {
    const auto* allocator = registeredPersistenceAllocator.load(std::memory_order_acquire);
    if (!allocator || !allocator->allocate || !allocator->deallocate)
        throw std::runtime_error(name + reason);
    return allocator;
}

AllocationGuard AllocateFastMalloc(const PersistenceAllocator* allocator, std::size_t size) {
    void* storage = allocator->allocate(size);
    if (!storage) throw std::bad_alloc();
    return {allocator, storage};
}

}

extern "C" {

void APS5_VABI _ZN3WTF4SHA111computeHashERSt5arrayIhLm20EE(SHA1* self, Jsc::WtfAbi::SHA1Digest* digest) {
    if (!self || !digest) throw std::invalid_argument("WTF::SHA1::computeHash requires an object and a digest");
    if (self->cursor >= BlockSize) throw std::invalid_argument("WTF::SHA1::computeHash: buffer cursor out of range");
    Finalize(*self);

    for (std::size_t i = 0; i < 5; ++i) {
        std::uint32_t hashValue = self->hash[i];
        for (int j = 0; j < 4; ++j) {
            (*digest)[4 * i + (3 - j)] = hashValue & 0xFF;
            hashValue >>= 8;
        }
    }

    Reset(*self);
}

Jsc::WtfAbi::OwnedCString APS5_VABI _ZN3WTF4SHA19hexDigestERKSt5arrayIhLm20EE(const Jsc::WtfAbi::SHA1Digest* digest) {
    if (!digest) throw std::invalid_argument("WTF::SHA1::hexDigest requires a digest");
    Jsc::WtfAbi::SHA1Digest value{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(value.data(), digest, sizeof(value));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("WTF::SHA1::hexDigest: unreadable digest");
    const auto* allocator = registeredPersistenceAllocator.load(std::memory_order_acquire);
    if (!allocator || !allocator->allocate)
        throw std::runtime_error("WTF::SHA1::hexDigest: CString allocation requires libSceNKWebKit fastMalloc");
    constexpr std::size_t HexLength = value.size() * 2;
    void* memory = allocator->allocate(sizeof(Jsc::WtfAbi::CStringBuffer) + HexLength + 1);
    if (!memory) throw std::bad_alloc();
    auto* buffer = new (memory) Jsc::WtfAbi::CStringBuffer{1u, HexLength};
    auto* output = reinterpret_cast<char*>(buffer + 1);
    static constexpr char Digits[] = "0123456789ABCDEF";
    for (std::size_t i = 0; i < value.size(); ++i) {
        output[2 * i] = Digits[value[i] >> 4];
        output[2 * i + 1] = Digits[value[i] & 15];
    }
    output[HexLength] = '\0';
    return Jsc::WtfAbi::OwnedCString(buffer);
}

Jsc::WtfAbi::OptionalSHA1Digest APS5_VABI _ZN3WTF11Persistence5CoderISt5arrayIhLm20EEE6decodeERNS0_7DecoderE(Jsc::WtfAbi::PersistenceDecoder* decoder) {
    const std::string name = "WTF::Persistence::Coder<SHA1::Digest>::decode";
    if (!decoder) throw std::invalid_argument(name + " requires a decoder");
    Jsc::WtfAbi::PersistenceDecoder localDecoder{};
    CopyIn(&localDecoder, decoder, sizeof(localDecoder), name + ": unreadable decoder");
    if (localDecoder.sha1.cursor >= BlockSize) throw std::invalid_argument(name + ": buffer cursor out of range");
    if (localDecoder.bufferPosition > localDecoder.bufferEnd) throw std::invalid_argument(name + ": position past the buffer end");
    Jsc::WtfAbi::OptionalSHA1Digest result{};
    if (Remaining(localDecoder) < result.value.size()) return result;
    CopyIn(result.value.data(), localDecoder.bufferPosition, result.value.size(), name + ": unreadable input buffer");
    localDecoder.bufferPosition += result.value.size();
    AddBytes(localDecoder.sha1, reinterpret_cast<const std::uint8_t*>(&DataSalt), sizeof(DataSalt));
    AddBytes(localDecoder.sha1, result.value.data(), result.value.size());
    CopyOut(decoder, &localDecoder, sizeof(localDecoder), name + ": unwritable decoder");
    result.hasValue = true;
    return result;
}

void APS5_VABI _ZN3WTF11Persistence5CoderISt5arrayIhLm20EEE6encodeERNS0_7EncoderERKS3_(
    PersistenceEncoder* encoder, const Jsc::WtfAbi::SHA1Digest* digest) {
    const std::string name = "WTF::Persistence::Coder<SHA1::Digest>::encode";
    if (!encoder || !digest)
        throw std::invalid_argument(name + " requires an encoder and a digest");
    if (!ValidSpan(encoder, sizeof(PersistenceEncoder)))
        throw std::invalid_argument(name + ": invalid encoder address");
    const auto encoderBase = reinterpret_cast<std::uintptr_t>(encoder);
    auto* const headerPtr = reinterpret_cast<EncoderHeader*>(encoderBase);
    auto* const sha1Ptr = reinterpret_cast<SHA1*>(encoderBase + offsetof(PersistenceEncoder, sha1));
    const auto inlineBufferAddress = encoderBase + offsetof(PersistenceEncoder, inlineBuffer);

    EncoderHeader header{};
    SHA1 sha1{};
    CopyIn(&header, headerPtr, sizeof(header), name + ": unreadable encoder");
    CopyIn(&sha1, sha1Ptr, sizeof(sha1), name + ": unreadable encoder");
    if (sha1.cursor >= BlockSize)
        throw std::invalid_argument(name + ": buffer cursor out of range");
    if (!header.buffer || header.size > header.capacity)
        throw std::invalid_argument(name + ": invalid encoder buffer state");

    Jsc::WtfAbi::SHA1Digest value{};
    CopyIn(value.data(), digest, value.size(), name + ": unreadable digest");
    if (header.size > std::numeric_limits<unsigned>::max() - value.size())
        throw std::length_error(name + ": buffer size overflow");
    const std::size_t required = static_cast<std::size_t>(header.size) + value.size();

    if (required > header.capacity) {
        const auto* allocator = RequireAllocator(name, ": buffer growth requires libSceNKWebKit fastMalloc");
        PreflightRead(header.buffer, header.size, name + ": unreadable encoder buffer");
        CheckedWrite headerWrite;
        CheckedWrite sha1Write;
        headerWrite.OpenOrThrow(headerPtr, sizeof(header), name + ": unwritable encoder");
        sha1Write.OpenOrThrow(sha1Ptr, sizeof(sha1), name + ": unwritable encoder");

        const std::size_t maxUnsigned = std::numeric_limits<unsigned>::max();
        const std::size_t doubled = static_cast<std::size_t>(header.capacity) * 2;
        const std::size_t nextCapacity = std::min(maxUnsigned, std::max(doubled, required));
        auto nextBufferGuard = AllocateFastMalloc(allocator, nextCapacity);
        auto* const nextBuffer = static_cast<std::uint8_t*>(nextBufferGuard.storage);
        if (header.size > 0) {
            std::vector<std::uint8_t> existing(header.size);
            CopyInUnsynced(existing.data(), header.buffer, header.size, name + ": unreadable encoder buffer");
            CopyOut(nextBuffer, existing.data(), header.size, name + ": unwritable allocated encoder buffer");
        }
        CopyOut(nextBuffer + header.size, value.data(), value.size(), name + ": unwritable allocated encoder buffer");

        std::uint8_t* const oldBuffer = header.buffer;
        header.buffer = nextBuffer;
        header.capacity = static_cast<unsigned>(nextCapacity);
        header.size += static_cast<unsigned>(value.size());
        AddBytes(sha1, reinterpret_cast<const std::uint8_t*>(&DataSalt), sizeof(DataSalt));
        AddBytes(sha1, value.data(), value.size());
        headerWrite.WriteOrThrow(&header, name + ": unwritable encoder");
        sha1Write.WriteOrThrow(&sha1, name + ": unwritable encoder");
        nextBufferGuard.Release();
        if (reinterpret_cast<std::uintptr_t>(oldBuffer) != inlineBufferAddress) allocator->deallocate(oldBuffer);
        return;
    }

    if (!ValidSpan(header.buffer, required))
        throw std::invalid_argument(name + ": invalid encoder buffer span");
    auto* const sizePtr = reinterpret_cast<unsigned*>(encoderBase + offsetof(PersistenceEncoder, size));
    CheckedWrite dataWrite;
    CheckedWrite sizeWrite;
    CheckedWrite sha1Write;
    dataWrite.OpenOrThrow(header.buffer + header.size, value.size(), name + ": unwritable encoder buffer");
    sizeWrite.OpenOrThrow(sizePtr, sizeof(header.size), name + ": unwritable encoder");
    sha1Write.OpenOrThrow(sha1Ptr, sizeof(sha1), name + ": unwritable encoder");

    AddBytes(sha1, reinterpret_cast<const std::uint8_t*>(&DataSalt), sizeof(DataSalt));
    AddBytes(sha1, value.data(), value.size());
    const unsigned nextSize = header.size + static_cast<unsigned>(value.size());
    dataWrite.WriteOrThrow(value.data(), name + ": unwritable encoder buffer");
    sizeWrite.WriteOrThrow(&nextSize, name + ": unwritable encoder");
    sha1Write.WriteOrThrow(&sha1, name + ": unwritable encoder");
}

Jsc::WtfAbi::OptionalCString* APS5_VABI _ZN3WTF11Persistence5CoderINS_7CStringEE6decodeERNS0_7DecoderE(
    Jsc::WtfAbi::OptionalCString* result, Jsc::WtfAbi::PersistenceDecoder* decoder) {
    const std::string name = "WTF::Persistence::Coder<CString>::decode";
    Jsc::WtfAbi::PersistenceDecoder localDecoder{};
    ReadAndCheckDecoder(result, decoder, localDecoder, name);

    CheckedWrite resultWrite;
    resultWrite.OpenOrThrow(result, sizeof(*result), name + ": unwritable return storage");

    Jsc::WtfAbi::OptionalCString output{};
    std::uint32_t length = 0;
    if (!DecodeNumberChecked(localDecoder, UInt32Salt, &length, sizeof(length), name)) {
        resultWrite.WriteOrThrow(&output, name + ": unwritable return storage");
        return result;
    }

    CheckedWrite decoderWrite;
    decoderWrite.OpenOrThrow(decoder, sizeof(localDecoder), name + ": unwritable decoder");

    if (length == NullStringLength) {
        output.hasValue = true;
        resultWrite.WriteOrThrow(&output, name + ": unwritable return storage");
        decoderWrite.WriteOrThrow(&localDecoder, name + ": unwritable decoder");
        return result;
    }
    if (Remaining(localDecoder) < length) {
        resultWrite.WriteOrThrow(&output, name + ": unwritable return storage");
        decoderWrite.WriteOrThrow(&localDecoder, name + ": unwritable decoder");
        return result;
    }
    if (length > MaxDecodedLength) throw std::length_error(name + ": length above INT32_MAX");

    PreflightRead(localDecoder.bufferPosition, length, name + ": unreadable input buffer");
    const auto* allocator = RequireAllocator(name, ": the string requires libSceNKWebKit fastMalloc");
    using Jsc::WtfAbi::CStringBuffer;
    auto storageGuard = AllocateFastMalloc(allocator, sizeof(CStringBuffer) + length + 1);
    auto* const buffer = static_cast<CStringBuffer*>(storageGuard.storage);
    auto* const characters = reinterpret_cast<std::uint8_t*>(buffer + 1);

    std::vector<std::uint8_t> payload(length);
    if (length > 0) CopyInUnsynced(payload.data(), localDecoder.bufferPosition, length, name + ": unreadable input buffer");
    localDecoder.bufferPosition += length;
    AddBytes(localDecoder.sha1, reinterpret_cast<const std::uint8_t*>(&DataSalt), sizeof(DataSalt));
    if (length > 0) AddBytes(localDecoder.sha1, payload.data(), length);

    const CStringBuffer header{1u, length};
    const std::uint8_t terminator = 0;
    CopyOut(buffer, &header, sizeof(header), name + ": unwritable allocated buffer");
    if (length > 0) CopyOut(characters, payload.data(), length, name + ": unwritable allocated buffer");
    CopyOut(characters + length, &terminator, sizeof(terminator), name + ": unwritable allocated buffer");

    output.value.buffer = buffer;
    output.hasValue = true;
    resultWrite.WriteOrThrow(&output, name + ": unwritable return storage");
    decoderWrite.WriteOrThrow(&localDecoder, name + ": unwritable decoder");
    storageGuard.Release();
    return result;
}

Jsc::WtfAbi::OptionalString* APS5_VABI _ZN3WTF11Persistence5CoderINS_6StringEE6decodeERNS0_7DecoderE(
    Jsc::WtfAbi::OptionalString* result, Jsc::WtfAbi::PersistenceDecoder* decoder) {
    const std::string name = "WTF::Persistence::Coder<String>::decode";
    Jsc::WtfAbi::PersistenceDecoder localDecoder{};
    ReadAndCheckDecoder(result, decoder, localDecoder, name);

    CheckedWrite resultWrite;
    resultWrite.OpenOrThrow(result, sizeof(*result), name + ": unwritable return storage");

    Jsc::WtfAbi::OptionalString output{};
    std::uint32_t length = 0;
    if (!DecodeNumberChecked(localDecoder, UInt32Salt, &length, sizeof(length), name)) {
        resultWrite.WriteOrThrow(&output, name + ": unwritable return storage");
        return result;
    }

    CheckedWrite decoderWrite;
    decoderWrite.OpenOrThrow(decoder, sizeof(localDecoder), name + ": unwritable decoder");

    if (length == NullStringLength) {
        output.hasValue = true;
        resultWrite.WriteOrThrow(&output, name + ": unwritable return storage");
        decoderWrite.WriteOrThrow(&localDecoder, name + ": unwritable decoder");
        return result;
    }
    std::uint8_t is8Bit = 0;
    if (!DecodeNumberChecked(localDecoder, BoolSalt, &is8Bit, sizeof(is8Bit), name)) {
        resultWrite.WriteOrThrow(&output, name + ": unwritable return storage");
        decoderWrite.WriteOrThrow(&localDecoder, name + ": unwritable decoder");
        return result;
    }
    if (is8Bit > 1) throw std::invalid_argument(name + ": the 8-bit flag byte is neither 0 nor 1");
    const std::size_t byteLength = static_cast<std::size_t>(length) * (is8Bit ? 1 : 2);
    if (Remaining(localDecoder) < byteLength) {
        resultWrite.WriteOrThrow(&output, name + ": unwritable return storage");
        decoderWrite.WriteOrThrow(&localDecoder, name + ": unwritable decoder");
        return result;
    }
    if (!length) NotImplemented_nid_no_patch(__func__);
    if (length > MaxDecodedLength) throw std::length_error(name + ": length above INT32_MAX");

    PreflightRead(localDecoder.bufferPosition, byteLength, name + ": unreadable input buffer");
    const auto* allocator = RequireAllocator(name, ": the string requires libSceNKWebKit fastMalloc");
    using Jsc::WtfAbi::StringImpl;
    constexpr auto charactersOffset = offsetof(StringImpl, hashAndFlags) + sizeof(StringImpl::hashAndFlags);
    const std::size_t allocationSize = std::max<std::size_t>(sizeof(StringImpl), charactersOffset + byteLength);
    auto storageGuard = AllocateFastMalloc(allocator, allocationSize);
    auto* const storageBytes = static_cast<std::uint8_t*>(storageGuard.storage);
    auto* const characters = storageBytes + charactersOffset;
    auto* const string = static_cast<StringImpl*>(storageGuard.storage);

    std::vector<std::uint8_t> payload(byteLength);
    CopyInUnsynced(payload.data(), localDecoder.bufferPosition, byteLength, name + ": unreadable input buffer");
    localDecoder.bufferPosition += byteLength;
    AddBytes(localDecoder.sha1, reinterpret_cast<const std::uint8_t*>(&DataSalt), sizeof(DataSalt));
    AddBytes(localDecoder.sha1, payload.data(), byteLength);

    const StringImpl header{2u, length, characters, is8Bit ? Jsc::WtfAbi::StringImplFlag8Bit : 0u};
    CopyOut(storageBytes, &header, charactersOffset, name + ": unwritable allocated buffer");
    CopyOut(characters, payload.data(), byteLength, name + ": unwritable allocated buffer");

    output.value = string;
    output.hasValue = true;
    resultWrite.WriteOrThrow(&output, name + ": unwritable return storage");
    decoderWrite.WriteOrThrow(&localDecoder, name + ": unwritable decoder");
    storageGuard.Release();
    return result;
}

void RegisterPersistenceAllocator_nid_no_patch(const PersistenceAllocator* allocator) {
    registeredPersistenceAllocator.store(allocator, std::memory_order_release);
}

const PersistenceAllocator* RegisteredPersistenceAllocator_nid_no_patch() {
    return registeredPersistenceAllocator.load(std::memory_order_acquire);
}

}

namespace Jsc::WtfAbi {

const PersistenceAllocator* RegisteredFastMalloc() {
    return registeredPersistenceAllocator.load(std::memory_order_acquire);
}

} // namespace Jsc::WtfAbi
