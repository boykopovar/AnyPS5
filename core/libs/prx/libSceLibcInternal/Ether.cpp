/*
 * Copyright (c) 1995 Bill Paul <wpaul@ctr.columbia.edu>.
 * Copyright (c) 2007 Robert N. M. Watson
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
 * 3. All advertising materials mentioning features or use of this software
 *    must display the following acknowledgement:
 *	This product includes software developed by Bill Paul.
 * 4. Neither the name of the author nor the names of any co-contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY Bill Paul AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

/* Adapted from FreeBSD release/11.4.0 lib/libc/net/ether_addr.c: https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/net/ether_addr.c */
#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>

namespace {

constexpr std::size_t EtherTextBytes = 18;
constexpr std::size_t MaxEtherScanBytes = 4096;

struct SavedErrnos {
    int host = errno;
    int guest = *__error_nid_postfix();
    ~SavedErrnos() {
        errno = host;
        *__error_nid_postfix() = guest;
    }
};

struct GuestEtherReader {
    std::uintptr_t base = 0;
    std::size_t offset = 0;
    std::size_t buffered = 0;
    std::size_t cursor = 0;
    bool faulted = false;
    char buffer[64]{};

    bool Peek(char& out) {
        if (cursor == buffered) {
            if (offset >= MaxEtherScanBytes || offset > std::numeric_limits<std::uintptr_t>::max() - base) {
                faulted = true;
                return false;
            }
            const auto current = base + offset;
            const std::size_t toPageEnd = 4096 - (current % 4096);
            const std::size_t remaining = MaxEtherScanBytes - offset;
            const std::size_t pageClamped = toPageEnd < 64 ? toPageEnd : 64;
            const std::size_t chunk = pageClamped < remaining ? pageClamped : remaining;
            const void* source = reinterpret_cast<const void*>(current);
            GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, chunk);
            if (!GuestCopyIn_nid_no_patch(buffer, source, chunk)) {
                faulted = true;
                return false;
            }
            buffered = chunk;
            cursor = 0;
            offset += chunk;
        }
        out = buffer[cursor];
        return true;
    }

    void Advance() {
        ++cursor;
    }
};

bool IsAsciiSpace(char ch) {
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\v' || ch == '\f' || ch == '\r';
}

int HexDigitValue(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

bool ParseHexOctet(GuestEtherReader& reader, bool requireColon, std::uint8_t& octet) {
    char ch = '\0';
    for (;;) {
        if (!reader.Peek(ch)) return false;
        if (!IsAsciiSpace(ch)) break;
        reader.Advance();
    }
    bool negative = false;
    if (ch == '+' || ch == '-') {
        negative = (ch == '-');
        reader.Advance();
        if (!reader.Peek(ch)) return false;
    }
    std::uint64_t value = 0;
    bool overflow = false;
    bool hasDigit = false;
    if (ch == '0') {
        hasDigit = true;
        reader.Advance();
        if (!reader.Peek(ch)) return false;
        if (ch == 'x' || ch == 'X') {
            reader.Advance();
            if (!reader.Peek(ch)) return false;
            if (HexDigitValue(ch) < 0) {
                if (requireColon) return false;
                octet = 0;
                return true;
            }
        }
    }
    for (;;) {
        if (!reader.Peek(ch)) return false;
        const int digit = HexDigitValue(ch);
        if (digit < 0) break;
        hasDigit = true;
        if (value > (std::numeric_limits<std::uint64_t>::max() - static_cast<std::uint64_t>(digit)) / 16ull) {
            overflow = true;
        } else {
            value = value * 16ull + static_cast<std::uint64_t>(digit);
        }
        reader.Advance();
    }
    if (!hasDigit) return false;
    unsigned int result = overflow ? std::numeric_limits<unsigned int>::max() : static_cast<unsigned int>(value);
    if (negative && !overflow) result = 0u - result;
    octet = static_cast<std::uint8_t>(result);
    return true;
}

}

extern "C" EtherAddress* APS5_VABI ether_aton_nid_postfix(const char* text) {
    static EtherAddress address;
    if (text == nullptr) GuestFault_nid_no_patch(__func__);
    EtherAddress parsed{};
    bool faulted = false;
    {
        const SavedErrnos saved;
        GuestEtherReader reader{reinterpret_cast<std::uintptr_t>(text)};
        bool ok = true;
        for (std::size_t i = 0; i < 6; ++i) {
            const bool needColon = (i < 5);
            if (!ParseHexOctet(reader, needColon, parsed.octet[i])) {
                ok = false;
                break;
            }
            if (needColon) {
                char colon = '\0';
                if (!reader.Peek(colon) || colon != ':') {
                    ok = false;
                    break;
                }
                reader.Advance();
            }
        }
        faulted = reader.faulted;
        if (!ok && !faulted) return nullptr;
    }
    if (faulted) GuestFault_nid_no_patch(__func__);
    address = parsed;
    return &address;
}

extern "C" char* APS5_VABI ether_ntoa_nid_postfix(const EtherAddress* address) {
    static char text[EtherTextBytes];
    if (address == nullptr) GuestFault_nid_no_patch(__func__);
    EtherAddress local{};
    bool copied = false;
    {
        const SavedErrnos saved;
        GuestArena::GuestArenaPrepareHostRead_nid_no_patch(address, sizeof(local));
        copied = GuestCopyIn_nid_no_patch(&local, address, sizeof(local));
    }
    if (!copied) GuestFault_nid_no_patch(__func__);
    std::snprintf(text, sizeof(text), "%02x:%02x:%02x:%02x:%02x:%02x", static_cast<unsigned int>(local.octet[0]),
        static_cast<unsigned int>(local.octet[1]), static_cast<unsigned int>(local.octet[2]),
        static_cast<unsigned int>(local.octet[3]), static_cast<unsigned int>(local.octet[4]),
        static_cast<unsigned int>(local.octet[5]));
    return text;
}
