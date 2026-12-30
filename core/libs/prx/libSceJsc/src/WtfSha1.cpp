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
#include <stdexcept>
#include <string>

namespace {

using Jsc::WtfAbi::PersistenceAllocator;
using Jsc::WtfAbi::PersistenceEncoder;
using Jsc::WtfAbi::SHA1;

std::atomic<const PersistenceAllocator*> registeredPersistenceAllocator{nullptr};

constexpr std::size_t BlockSize = 64;
constexpr std::size_t LengthOffset = 56;

std::uint32_t RotateLeft(int n, std::uint32_t x) {
    return (x << n) | (x >> (32 - n));
}

void ProcessBlockData(SHA1& sha1, const std::uint8_t* block) {
    std::uint32_t w[80];
    for (int t = 0; t < 16; ++t) {
        const std::uint8_t* bytes = block + t * 4;
        w[t] = (std::uint32_t{bytes[0]} << 24) | (std::uint32_t{bytes[1]} << 16) | (std::uint32_t{bytes[2]} << 8) | bytes[3];
    }
    for (int t = 16; t < 80; ++t)
        w[t] = RotateLeft(1, w[t - 3] ^ w[t - 8] ^ w[t - 14] ^ w[t - 16]);

    std::uint32_t a = sha1.hash[0];
    std::uint32_t b = sha1.hash[1];
    std::uint32_t c = sha1.hash[2];
    std::uint32_t d = sha1.hash[3];
    std::uint32_t e = sha1.hash[4];

    for (int t = 0; t < 20; ++t) {
        const std::uint32_t temp = RotateLeft(5, a) + ((b & c) | ((~b) & d)) + e + w[t] + 0x5a827999u;
        e = d;
        d = c;
        c = RotateLeft(30, b);
        b = a;
        a = temp;
    }
    for (int t = 20; t < 40; ++t) {
        const std::uint32_t temp = RotateLeft(5, a) + (b ^ c ^ d) + e + w[t] + 0x6ed9eba1u;
        e = d;
        d = c;
        c = RotateLeft(30, b);
        b = a;
        a = temp;
    }
    for (int t = 40; t < 60; ++t) {
        const std::uint32_t temp = RotateLeft(5, a) + ((b & c) | (b & d) | (c & d)) + e + w[t] + 0x8f1bbcdcu;
        e = d;
        d = c;
        c = RotateLeft(30, b);
        b = a;
        a = temp;
    }
    for (int t = 60; t < 80; ++t) {
        const std::uint32_t temp = RotateLeft(5, a) + (b ^ c ^ d) + e + w[t] + 0xca62c1d6u;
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
}

void ProcessBlock(SHA1& sha1) {
    ProcessBlockData(sha1, sha1.buffer);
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
    if (length == 0) return;
    sha1.totalBytes += length;
    if (sha1.cursor > 0) {
        const std::size_t fill = std::min(length, BlockSize - sha1.cursor);
        std::memcpy(sha1.buffer + sha1.cursor, input, fill);
        sha1.cursor += fill;
        input += fill;
        length -= fill;
        if (sha1.cursor == BlockSize) {
            ProcessBlockData(sha1, sha1.buffer);
            sha1.cursor = 0;
        }
    }
    while (length >= BlockSize) {
        ProcessBlockData(sha1, input);
        input += BlockSize;
        length -= BlockSize;
    }
    if (length > 0) {
        std::memcpy(sha1.buffer, input, length);
        sha1.cursor = length;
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

template <class T>
T ReadGuest(const T* source, const std::string& message) {
    T value{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&value, source, sizeof(value));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(message);
    return value;
}

template <class T>
void WriteGuest(T* destination, const T& value, const std::string& message) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, &value, sizeof(value));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(message);
}

void ReadGuestBytes(void* destination, const void* source, std::size_t bytes, const std::string& message) {
    if (bytes == 0) return;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(message);
}

void WriteGuestBytes(void* destination, const void* source, std::size_t bytes, const std::string& message) {
    if (bytes == 0) return;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(message);
}

struct EncoderGrowthGuard {
    const PersistenceAllocator* allocator = nullptr;
    std::uint8_t* oldBuffer = nullptr;
    std::uint8_t* newBuffer = nullptr;
    EncoderGrowthGuard() = default;
    EncoderGrowthGuard(const EncoderGrowthGuard&) = delete;
    EncoderGrowthGuard& operator=(const EncoderGrowthGuard&) = delete;
    EncoderGrowthGuard(EncoderGrowthGuard&& other) noexcept
        : allocator(other.allocator), oldBuffer(other.oldBuffer), newBuffer(other.newBuffer) {
        other.allocator = nullptr;
        other.oldBuffer = nullptr;
        other.newBuffer = nullptr;
    }
    ~EncoderGrowthGuard() {
        if (allocator && newBuffer) allocator->deallocate(newBuffer);
    }
    void Commit() {
        newBuffer = nullptr;
        if (allocator && oldBuffer) {
            auto* release = oldBuffer;
            oldBuffer = nullptr;
            allocator->deallocate(release);
        }
    }
};

EncoderGrowthGuard EnsureEncoderCapacity(PersistenceEncoder& encoder, const std::uint8_t* guestInlineBuffer, std::size_t additional) {
    if (encoder.size > std::numeric_limits<unsigned>::max() - additional)
        throw std::length_error("WTF::Persistence::Coder<SHA1::Digest>::encode: buffer size overflow");
    const std::size_t required = static_cast<std::size_t>(encoder.size) + additional;
    if (required <= encoder.capacity) return {};
    const auto* allocator = registeredPersistenceAllocator.load(std::memory_order_acquire);
    if (!allocator || !allocator->allocate || !allocator->deallocate)
        throw std::runtime_error("WTF::Persistence::Coder<SHA1::Digest>::encode: buffer growth requires libSceNKWebKit fastMalloc");
    const std::size_t maxUnsigned = std::numeric_limits<unsigned>::max();
    const std::size_t doubled = static_cast<std::size_t>(encoder.capacity) * 2;
    const std::size_t nextCapacity = std::min(maxUnsigned, std::max(doubled, required));
    auto* nextBuffer = static_cast<std::uint8_t*>(allocator->allocate(nextCapacity));
    if (!nextBuffer) throw std::bad_alloc();
    EncoderGrowthGuard guard;
    guard.allocator = allocator;
    guard.oldBuffer = encoder.buffer != guestInlineBuffer ? encoder.buffer : nullptr;
    guard.newBuffer = nextBuffer;
    ReadGuestBytes(nextBuffer, encoder.buffer, encoder.size, "WTF::Persistence::Coder<SHA1::Digest>::encode: unreadable encoder buffer");
    encoder.buffer = nextBuffer;
    encoder.capacity = static_cast<unsigned>(nextCapacity);
    return guard;
}

constexpr unsigned BoolSalt = 3;
constexpr unsigned UInt32Salt = 11;
constexpr unsigned DataSalt = 101;
constexpr std::uint32_t NullStringLength = std::numeric_limits<std::uint32_t>::max();
constexpr std::uint32_t MaxDecodedLength = std::numeric_limits<std::int32_t>::max();

Jsc::WtfAbi::PersistenceDecoder ReadAndCheckDecoder(const void* result, const Jsc::WtfAbi::PersistenceDecoder* decoder, const std::string& name) {
    if (!result || !decoder) throw std::invalid_argument(name + " requires return storage and a decoder");
    const auto local = ReadGuest(decoder, name + ": unreadable decoder");
    if (local.sha1.cursor >= BlockSize) throw std::invalid_argument(name + ": buffer cursor out of range");
    if (local.bufferPosition > local.bufferEnd) throw std::invalid_argument(name + ": position past the buffer end");
    return local;
}

std::size_t Remaining(const Jsc::WtfAbi::PersistenceDecoder& decoder) {
    return static_cast<std::size_t>(decoder.bufferEnd - decoder.bufferPosition);
}

bool DecodeNumber(Jsc::WtfAbi::PersistenceDecoder& decoder, unsigned salt, void* value, std::size_t size, const std::string& name) {
    if (Remaining(decoder) < size) return false;
    ReadGuestBytes(value, decoder.bufferPosition, size, name + ": unreadable decoder buffer");
    decoder.bufferPosition += size;
    AddBytes(decoder.sha1, reinterpret_cast<const std::uint8_t*>(&salt), sizeof(salt));
    AddBytes(decoder.sha1, static_cast<const std::uint8_t*>(value), size);
    return true;
}

void DecodeData(Jsc::WtfAbi::PersistenceDecoder& decoder, std::uint8_t* data, std::size_t size, const std::string& name) {
    ReadGuestBytes(data, decoder.bufferPosition, size, name + ": unreadable decoder buffer");
    decoder.bufferPosition += size;
    AddBytes(decoder.sha1, reinterpret_cast<const std::uint8_t*>(&DataSalt), sizeof(DataSalt));
    AddBytes(decoder.sha1, data, size);
}

void* FastMalloc(std::size_t size, const std::string& name) {
    const auto* allocator = registeredPersistenceAllocator.load(std::memory_order_acquire);
    if (!allocator || !allocator->allocate || !allocator->deallocate)
        throw std::runtime_error(name + ": the string requires libSceNKWebKit fastMalloc");
    void* storage = allocator->allocate(size);
    if (!storage) throw std::bad_alloc();
    return storage;
}

}

extern "C" {

void APS5_VABI _ZN3WTF4SHA111computeHashERSt5arrayIhLm20EE(SHA1* self, Jsc::WtfAbi::SHA1Digest* digest) {
    if (!self || !digest) throw std::invalid_argument("WTF::SHA1::computeHash requires an object and a digest");
    SHA1 local = ReadGuest(self, "WTF::SHA1::computeHash: unreadable object");
    if (local.cursor >= BlockSize) throw std::invalid_argument("WTF::SHA1::computeHash: buffer cursor out of range");
    WriteGuest(self, local, "WTF::SHA1::computeHash: unwritable object");
    Finalize(local);

    Jsc::WtfAbi::SHA1Digest computed{};
    for (std::size_t i = 0; i < 5; ++i) {
        std::uint32_t hashValue = local.hash[i];
        for (int j = 0; j < 4; ++j) {
            computed[4 * i + (3 - j)] = hashValue & 0xFF;
            hashValue >>= 8;
        }
    }

    WriteGuest(digest, computed, "WTF::SHA1::computeHash: unwritable digest");
    Reset(local);
    WriteGuest(self, local, "WTF::SHA1::computeHash: unwritable object");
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
    auto local = ReadGuest(decoder, name + ": unreadable decoder");
    if (local.sha1.cursor >= BlockSize) throw std::invalid_argument(name + ": buffer cursor out of range");
    if (local.bufferPosition > local.bufferEnd) throw std::invalid_argument(name + ": position past the buffer end");
    Jsc::WtfAbi::OptionalSHA1Digest result{};
    if (static_cast<std::size_t>(local.bufferEnd - local.bufferPosition) < result.value.size()) return result;
    ReadGuestBytes(result.value.data(), local.bufferPosition, result.value.size(), name + ": unreadable decoder buffer");
    local.bufferPosition += result.value.size();
    const unsigned typeSalt = 101;
    AddBytes(local.sha1, reinterpret_cast<const std::uint8_t*>(&typeSalt), sizeof(typeSalt));
    AddBytes(local.sha1, result.value.data(), result.value.size());
    WriteGuest(decoder, local, name + ": unwritable decoder");
    result.hasValue = true;
    return result;
}

void APS5_VABI _ZN3WTF11Persistence5CoderISt5arrayIhLm20EEE6encodeERNS0_7EncoderERKS3_(
    PersistenceEncoder* encoder, const Jsc::WtfAbi::SHA1Digest* digest) {
    const std::string name = "WTF::Persistence::Coder<SHA1::Digest>::encode";
    if (!encoder || !digest)
        throw std::invalid_argument(name + " requires an encoder and a digest");
    auto local = ReadGuest(encoder, name + ": unreadable encoder");
    if (local.sha1.cursor >= BlockSize)
        throw std::invalid_argument(name + ": buffer cursor out of range");
    const auto* guestInlineBuffer = reinterpret_cast<const std::uint8_t*>(encoder) + offsetof(PersistenceEncoder, inlineBuffer);
    if (!local.buffer || local.size > local.capacity)
        throw std::invalid_argument(name + ": invalid encoder buffer state");
    const auto value = ReadGuest(digest, name + ": unreadable digest");
    WriteGuest(encoder, local, name + ": unwritable encoder");
    auto growth = EnsureEncoderCapacity(local, guestInlineBuffer, value.size());
    if (local.buffer == guestInlineBuffer && local.capacity > sizeof(local.inlineBuffer))
        throw std::invalid_argument(name + ": invalid encoder buffer state");
    const unsigned typeSalt = 101;
    AddBytes(local.sha1, reinterpret_cast<const std::uint8_t*>(&typeSalt), sizeof(typeSalt));
    AddBytes(local.sha1, value.data(), value.size());
    if (local.buffer == guestInlineBuffer) {
        std::memcpy(local.inlineBuffer + local.size, value.data(), value.size());
    } else {
        WriteGuestBytes(local.buffer + local.size, value.data(), value.size(), name + ": unwritable encoder buffer");
    }
    local.size += static_cast<unsigned>(value.size());
    WriteGuest(encoder, local, name + ": unwritable encoder");
    growth.Commit();
}

Jsc::WtfAbi::OptionalCString* APS5_VABI _ZN3WTF11Persistence5CoderINS_7CStringEE6decodeERNS0_7DecoderE(
    Jsc::WtfAbi::OptionalCString* result, Jsc::WtfAbi::PersistenceDecoder* decoder) {
    const std::string name = "WTF::Persistence::Coder<CString>::decode";
    auto localDecoder = ReadAndCheckDecoder(result, decoder, name);
    Jsc::WtfAbi::OptionalCString localResult{};
    WriteGuest(result, localResult, name + ": unwritable result");
    std::uint32_t length = 0;
    if (!DecodeNumber(localDecoder, UInt32Salt, &length, sizeof(length), name)) return result;
    WriteGuest(decoder, localDecoder, name + ": unwritable decoder");
    if (length == NullStringLength) {
        localResult.hasValue = true;
        WriteGuest(result, localResult, name + ": unwritable result");
        return result;
    }
    if (Remaining(localDecoder) < length) return result;
    if (length > MaxDecodedLength) throw std::length_error(name + ": length above INT32_MAX");
    using Jsc::WtfAbi::CStringBuffer;
    auto* buffer = new (FastMalloc(sizeof(CStringBuffer) + length + 1, name)) CStringBuffer{1u, length};
    auto* characters = reinterpret_cast<std::uint8_t*>(buffer + 1);
    try {
        DecodeData(localDecoder, characters, length, name);
    } catch (...) {
        registeredPersistenceAllocator.load(std::memory_order_acquire)->deallocate(buffer);
        throw;
    }
    characters[length] = 0;
    WriteGuest(decoder, localDecoder, name + ": unwritable decoder");
    localResult.value.buffer = buffer;
    localResult.hasValue = true;
    WriteGuest(result, localResult, name + ": unwritable result");
    return result;
}

Jsc::WtfAbi::OptionalString* APS5_VABI _ZN3WTF11Persistence5CoderINS_6StringEE6decodeERNS0_7DecoderE(
    Jsc::WtfAbi::OptionalString* result, Jsc::WtfAbi::PersistenceDecoder* decoder) {
    const std::string name = "WTF::Persistence::Coder<String>::decode";
    auto localDecoder = ReadAndCheckDecoder(result, decoder, name);
    Jsc::WtfAbi::OptionalString localResult{};
    WriteGuest(result, localResult, name + ": unwritable result");
    std::uint32_t length = 0;
    if (!DecodeNumber(localDecoder, UInt32Salt, &length, sizeof(length), name)) return result;
    WriteGuest(decoder, localDecoder, name + ": unwritable decoder");
    if (length == NullStringLength) {
        localResult.hasValue = true;
        WriteGuest(result, localResult, name + ": unwritable result");
        return result;
    }
    std::uint8_t is8Bit = 0;
    if (!DecodeNumber(localDecoder, BoolSalt, &is8Bit, sizeof(is8Bit), name)) return result;
    WriteGuest(decoder, localDecoder, name + ": unwritable decoder");
    if (is8Bit > 1) throw std::invalid_argument(name + ": the 8-bit flag byte is neither 0 nor 1");
    const std::size_t byteLength = static_cast<std::size_t>(length) * (is8Bit ? 1 : 2);
    if (Remaining(localDecoder) < byteLength) return result;
    if (!length) NotImplemented_nid_no_patch(__func__);
    if (length > MaxDecodedLength) throw std::length_error(name + ": length above INT32_MAX");
    using Jsc::WtfAbi::StringImpl;
    constexpr auto charactersOffset = offsetof(StringImpl, hashAndFlags) + sizeof(StringImpl::hashAndFlags);
    const std::size_t allocationSize = std::max<std::size_t>(sizeof(StringImpl), charactersOffset + byteLength);
    void* storage = FastMalloc(allocationSize, name);
    auto* characters = static_cast<std::uint8_t*>(storage) + charactersOffset;
    auto* string = new (storage) StringImpl{2u, length, characters, is8Bit ? Jsc::WtfAbi::StringImplFlag8Bit : 0u};
    try {
        DecodeData(localDecoder, characters, byteLength, name);
    } catch (...) {
        registeredPersistenceAllocator.load(std::memory_order_acquire)->deallocate(storage);
        throw;
    }
    WriteGuest(decoder, localDecoder, name + ": unwritable decoder");
    localResult.value = string;
    localResult.hasValue = true;
    WriteGuest(result, localResult, name + ": unwritable result");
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
