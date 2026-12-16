/*-
 * Copyright (c) 2002,2005 Marcel Moolenaar
 * Copyright (c) 2002 Hiten Mahesh Pandya
 * All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 *
 * $FreeBSD$
 */

/*-
 * Copyright (c) 2002 Marcel Moolenaar
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/* Adapted from FreeBSD release/11.4.0 lib/libc/uuid: https://github.com/freebsd/freebsd-src/tree/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/uuid */
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace {

constexpr std::uint32_t UuidStatusOk = 0;
constexpr std::uint32_t UuidStatusBadVersion = 1;
constexpr std::uint32_t UuidStatusInvalidString = 2;
constexpr std::uint32_t UuidStatusNoMemory = 3;
constexpr std::size_t UuidStringBytes = 37;

std::atomic<UuidgenFn_nid_no_patch> registeredUuidgen{nullptr};

constexpr std::size_t UuidBytes = 16;

[[noreturn]] void InvalidUuidAddress(const char* function) {
    GuestFault_nid_no_patch(function);
}

void ReadGuestUuid(GuestUuid* destination, const void* source, const char* function) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, sizeof(*destination));
    errno = savedErrno;
    if (!copied) InvalidUuidAddress(function);
}

void ReadUuidBytes(std::uint8_t* destination, const void* source, const char* function) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, UuidBytes);
    errno = savedErrno;
    if (!copied) InvalidUuidAddress(function);
}

void WriteGuestBytes(void* destination, const void* source, std::size_t bytes, const char* function) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!copied) InvalidUuidAddress(function);
}

void SetStatus(std::uint32_t* status, std::uint32_t value, const char* function) {
    if (status != nullptr) WriteGuestBytes(status, &value, sizeof(value), function);
}

GuestUuid ReadUuid(const GuestUuid* source, const char* function) {
    GuestUuid copy{};
    ReadGuestUuid(&copy, source, function);
    return copy;
}

constexpr std::size_t GuestTextChunkBytes = 256;
constexpr std::size_t GuestPageBytes = 4096;

std::size_t ReadGuestUuidText(char (&kept)[UuidStringBytes + 1], const char* text, const char* function) {
    std::size_t length = 0;
    const auto address = reinterpret_cast<std::uintptr_t>(text);
    char chunk[GuestTextChunkBytes];
    for (;;) {
        const std::uintptr_t at = address + length;
        std::size_t bytes = GuestPageBytes - static_cast<std::size_t>(at % GuestPageBytes);
        if (bytes > GuestTextChunkBytes) bytes = GuestTextChunkBytes;
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(at), bytes);
        errno = savedErrno;
        if (!copied) InvalidUuidAddress(function);
        for (std::size_t i = 0; i < bytes; ++i) {
            if (length < UuidStringBytes) kept[length] = chunk[i];
            if (chunk[i] == '\0') {
                kept[length < UuidStringBytes ? length : UuidStringBytes] = '\0';
                return length;
            }
            ++length;
        }
    }
}

bool UuidIsNil(const GuestUuid* uuid) {
    if (uuid == nullptr) return true;
    if (uuid->time_low != 0 || uuid->time_mid != 0 || uuid->time_hi_and_version != 0) return false;
    if (uuid->clock_seq_hi_and_reserved != 0 || uuid->clock_seq_low != 0) return false;
    for (const std::uint8_t byte : uuid->node) {
        if (byte != 0) return false;
    }
    return true;
}

bool UuidIsNilCopy(const GuestUuid& copy) {
    return UuidIsNil(&copy);
}

bool IsUuidText(const char* text) {
    for (std::size_t index = 0; index < 36; ++index) {
        const bool hyphen = index == 8 || index == 13 || index == 18 || index == 23;
        if (hyphen) {
            if (text[index] != '-') return false;
        } else if (std::isxdigit(static_cast<unsigned char>(text[index])) == 0) {
            return false;
        }
    }
    return true;
}

bool UuidIsNilAt(const GuestUuid* guest, const char* function) {
    return UuidIsNilCopy(ReadUuid(guest, function));
}

}

extern "C" std::int32_t APS5_VABI uuid_compare_nid_postfix(const GuestUuid* guestA, const GuestUuid* guestB, std::uint32_t* status) {
    SetStatus(status, UuidStatusOk, __func__);
    if (guestA == guestB) return 0;
    if (guestA == nullptr) return UuidIsNilAt(guestB, __func__) ? 0 : -1;
    if (guestB == nullptr) return UuidIsNilAt(guestA, __func__) ? 0 : 1;
    const GuestUuid copyA = ReadUuid(guestA, __func__);
    const GuestUuid copyB = ReadUuid(guestB, __func__);
    const GuestUuid* a = &copyA;
    const GuestUuid* b = &copyB;
    if (a->time_low != b->time_low) return a->time_low < b->time_low ? -1 : 1;
    if (a->time_mid != b->time_mid) return a->time_mid < b->time_mid ? -1 : 1;
    if (a->time_hi_and_version != b->time_hi_and_version) return a->time_hi_and_version < b->time_hi_and_version ? -1 : 1;
    if (a->clock_seq_hi_and_reserved != b->clock_seq_hi_and_reserved) return a->clock_seq_hi_and_reserved < b->clock_seq_hi_and_reserved ? -1 : 1;
    if (a->clock_seq_low != b->clock_seq_low) return a->clock_seq_low < b->clock_seq_low ? -1 : 1;
    const int result = std::memcmp(a->node, b->node, sizeof(a->node));
    if (result != 0) return result < 0 ? -1 : 1;
    return 0;
}

extern "C" void RegisterUuidgen_nid_no_patch(UuidgenFn_nid_no_patch fn) {
    registeredUuidgen.store(fn, std::memory_order_release);
}

extern "C" void APS5_VABI uuid_create_nid_postfix(GuestUuid* uuid, std::uint32_t* status) {
    const auto generate = registeredUuidgen.load(std::memory_order_acquire);
    if (generate == nullptr) {
        throw std::runtime_error("uuid_create: uuidgen is not registered");
    }
    if (status != nullptr) WriteGuestBytes(status, &UuidStatusOk, sizeof(UuidStatusOk), __func__);
    generate(uuid, 1);
}

extern "C" void APS5_VABI uuid_create_nil_nid_postfix(GuestUuid* uuid, std::uint32_t* status) {
    SetStatus(status, UuidStatusOk, __func__);
    if (uuid == nullptr) InvalidUuidAddress(__func__);
    const GuestUuid nil{};
    WriteGuestBytes(uuid, &nil, sizeof(nil), __func__);
}

extern "C" std::int32_t APS5_VABI uuid_equal_nid_postfix(const GuestUuid* a, const GuestUuid* b, std::uint32_t* status) {
    SetStatus(status, UuidStatusOk, __func__);
    if (a == b) return 1;
    if (a == nullptr) return UuidIsNilAt(b, __func__) ? 1 : 0;
    if (b == nullptr) return UuidIsNilAt(a, __func__) ? 1 : 0;
    const GuestUuid copyA = ReadUuid(a, __func__);
    const GuestUuid copyB = ReadUuid(b, __func__);
    return std::memcmp(&copyA, &copyB, sizeof(GuestUuid)) == 0 ? 1 : 0;
}

extern "C" void APS5_VABI uuid_from_string_nid_postfix(const char* guestText, GuestUuid* uuid, std::uint32_t* status) {
    char text[UuidStringBytes + 1];
    std::size_t length = 0;
    if (guestText != nullptr) length = ReadGuestUuidText(text, guestText, __func__);
    if (guestText == nullptr || length == 0) {
        uuid_create_nil_nid_postfix(uuid, status);
        return;
    }
    SetStatus(status, UuidStatusInvalidString, __func__);
    if (length != 36) return;
    if (!IsUuidText(text)) return;
    GuestUuid parsed{};
    const int converted = std::sscanf(text, "%8x-%4hx-%4hx-%2hhx%2hhx-%2hhx%2hhx%2hhx%2hhx%2hhx%2hhx",
        &parsed.time_low, &parsed.time_mid, &parsed.time_hi_and_version,
        &parsed.clock_seq_hi_and_reserved, &parsed.clock_seq_low, &parsed.node[0],
        &parsed.node[1], &parsed.node[2], &parsed.node[3], &parsed.node[4], &parsed.node[5]);
    if (converted != 11) return;
    if (uuid != nullptr) WriteGuestBytes(uuid, &parsed, sizeof(parsed), __func__);
    const unsigned int variant = parsed.clock_seq_hi_and_reserved;
    if ((variant & 0x80) != 0x00 && (variant & 0xc0) != 0x80 && (variant & 0xe0) != 0xc0) {
        SetStatus(status, UuidStatusBadVersion, __func__);
    } else {
        SetStatus(status, UuidStatusOk, __func__);
    }
}

extern "C" std::uint16_t APS5_VABI uuid_hash_nid_postfix(const GuestUuid* uuid, std::uint32_t* status) {
    SetStatus(status, UuidStatusOk, __func__);
    if (uuid == nullptr) return 0;
    std::uint32_t timeLow = 0;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&timeLow, &uuid->time_low, sizeof(timeLow));
    errno = savedErrno;
    if (!copied) InvalidUuidAddress(__func__);
    return static_cast<std::uint16_t>(timeLow & 0xffff);
}

extern "C" std::int32_t APS5_VABI uuid_is_nil_nid_postfix(const GuestUuid* uuid, std::uint32_t* status) {
    SetStatus(status, UuidStatusOk, __func__);
    if (uuid == nullptr) return 1;
    return UuidIsNilCopy(ReadUuid(uuid, __func__)) ? 1 : 0;
}

extern "C" void APS5_VABI uuid_to_string_nid_postfix(const GuestUuid* guestUuid, char** text, std::uint32_t* status) {
    SetStatus(status, UuidStatusOk, __func__);
    if (text == nullptr) return;
    GuestUuid copy{};
    if (guestUuid != nullptr) ReadGuestUuid(&copy, guestUuid, __func__);
    const GuestUuid* uuid = &copy;
    auto* buffer = static_cast<char*>(malloc_nid_postfix(UuidStringBytes));
    if (buffer != nullptr) {
        std::snprintf(buffer, UuidStringBytes, "%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
            static_cast<unsigned int>(uuid->time_low), static_cast<unsigned int>(uuid->time_mid),
            static_cast<unsigned int>(uuid->time_hi_and_version), static_cast<unsigned int>(uuid->clock_seq_hi_and_reserved),
            static_cast<unsigned int>(uuid->clock_seq_low), static_cast<unsigned int>(uuid->node[0]),
            static_cast<unsigned int>(uuid->node[1]), static_cast<unsigned int>(uuid->node[2]),
            static_cast<unsigned int>(uuid->node[3]), static_cast<unsigned int>(uuid->node[4]),
            static_cast<unsigned int>(uuid->node[5]));
    }
    const int savedErrno = errno;
    bool copied = false;
    try {
        copied = GuestCopyOut_nid_no_patch(text, &buffer, sizeof(buffer));
    } catch (...) {
        errno = savedErrno;
        if (buffer != nullptr) free_nid_postfix(buffer);
        throw;
    }
    errno = savedErrno;
    if (!copied) {
        if (buffer != nullptr) free_nid_postfix(buffer);
        InvalidUuidAddress(__func__);
    }
    if (buffer == nullptr) SetStatus(status, UuidStatusNoMemory, __func__);
}

extern "C" void APS5_VABI uuid_enc_le_nid_postfix(void* buffer, const GuestUuid* source) {
    GuestUuid copy{};
    ReadGuestUuid(&copy, source, __func__);
    const GuestUuid* uuid = &copy;
    std::uint8_t bytes[UuidBytes];
    for (int i = 0; i < 4; ++i) bytes[i] = static_cast<std::uint8_t>(uuid->time_low >> (8 * i));
    for (int i = 0; i < 2; ++i) bytes[4 + i] = static_cast<std::uint8_t>(uuid->time_mid >> (8 * i));
    for (int i = 0; i < 2; ++i) bytes[6 + i] = static_cast<std::uint8_t>(uuid->time_hi_and_version >> (8 * i));
    bytes[8] = uuid->clock_seq_hi_and_reserved;
    bytes[9] = uuid->clock_seq_low;
    for (std::size_t i = 0; i < sizeof(uuid->node); ++i) bytes[10 + i] = uuid->node[i];
    WriteGuestBytes(buffer, bytes, sizeof(bytes), __func__);
}

extern "C" void APS5_VABI uuid_dec_le_nid_postfix(const void* buffer, GuestUuid* uuid) {
    std::uint8_t bytes[UuidBytes];
    ReadUuidBytes(bytes, buffer, __func__);
    GuestUuid decoded{};
    decoded.time_low = static_cast<std::uint32_t>(bytes[0]) | static_cast<std::uint32_t>(bytes[1]) << 8 |
        static_cast<std::uint32_t>(bytes[2]) << 16 | static_cast<std::uint32_t>(bytes[3]) << 24;
    decoded.time_mid = static_cast<std::uint16_t>(bytes[4] | bytes[5] << 8);
    decoded.time_hi_and_version = static_cast<std::uint16_t>(bytes[6] | bytes[7] << 8);
    decoded.clock_seq_hi_and_reserved = bytes[8];
    decoded.clock_seq_low = bytes[9];
    for (std::size_t i = 0; i < sizeof(decoded.node); ++i) decoded.node[i] = bytes[10 + i];
    WriteGuestBytes(uuid, &decoded, sizeof(decoded), __func__);
}

extern "C" void APS5_VABI uuid_enc_be_nid_postfix(void* buffer, const GuestUuid* source) {
    GuestUuid copy{};
    ReadGuestUuid(&copy, source, __func__);
    const GuestUuid* uuid = &copy;
    std::uint8_t bytes[UuidBytes];
    for (int i = 0; i < 4; ++i) bytes[i] = static_cast<std::uint8_t>(uuid->time_low >> (24 - 8 * i));
    for (int i = 0; i < 2; ++i) bytes[4 + i] = static_cast<std::uint8_t>(uuid->time_mid >> (8 - 8 * i));
    for (int i = 0; i < 2; ++i) bytes[6 + i] = static_cast<std::uint8_t>(uuid->time_hi_and_version >> (8 - 8 * i));
    bytes[8] = uuid->clock_seq_hi_and_reserved;
    bytes[9] = uuid->clock_seq_low;
    for (std::size_t i = 0; i < sizeof(uuid->node); ++i) bytes[10 + i] = uuid->node[i];
    WriteGuestBytes(buffer, bytes, sizeof(bytes), __func__);
}

extern "C" void APS5_VABI uuid_dec_be_nid_postfix(const void* buffer, GuestUuid* uuid) {
    std::uint8_t bytes[UuidBytes];
    ReadUuidBytes(bytes, buffer, __func__);
    GuestUuid decoded{};
    decoded.time_low = static_cast<std::uint32_t>(bytes[0]) << 24 | static_cast<std::uint32_t>(bytes[1]) << 16 |
        static_cast<std::uint32_t>(bytes[2]) << 8 | static_cast<std::uint32_t>(bytes[3]);
    decoded.time_mid = static_cast<std::uint16_t>(bytes[4] << 8 | bytes[5]);
    decoded.time_hi_and_version = static_cast<std::uint16_t>(bytes[6] << 8 | bytes[7]);
    decoded.clock_seq_hi_and_reserved = bytes[8];
    decoded.clock_seq_low = bytes[9];
    for (std::size_t i = 0; i < sizeof(decoded.node); ++i) decoded.node[i] = bytes[10 + i];
    WriteGuestBytes(uuid, &decoded, sizeof(decoded), __func__);
}
