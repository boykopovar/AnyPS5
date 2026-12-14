/*
 * Copyright (c) 2004 by Internet Systems Consortium, Inc. ("ISC")
 * Copyright (c) 1996,1999 by Internet Software Consortium.
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND ISC DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS.  IN NO EVENT SHALL ISC BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT
 * OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */
/* Adapted from FreeBSD release/11.4.0 lib/libc/inet/inet_neta.c: https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/inet/inet_neta.c */
#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

constexpr int MessageTooLong = 40;

bool WriteGuestOutput(char* destination, const char* source, std::size_t length) {
    const int savedHostErrno = errno;
    const int savedGuestErrno = *__error_nid_postfix();
    bool copied = false;
    {
        const GuestArena::HostWrite write(destination, length);
        copied = destination != nullptr && write.Open() && GuestWritable_nid_no_patch(destination, length) &&
            GuestCopyOut_nid_no_patch(destination, source, length);
    }
    errno = savedHostErrno;
    *__error_nid_postfix() = savedGuestErrno;
    return copied;
}

}

extern "C" char* APS5_VABI inet_neta_nid_postfix(std::uint32_t source, char* destination, std::size_t size) {
    char local[16]{};
    std::size_t pos = 0;
    std::size_t remaining = size;
    while (source != 0) {
        const auto octet = static_cast<unsigned char>(source >> 24);
        source <<= 8;
        if (octet == 0) continue;
        if (remaining < sizeof "255.") {
            if (pos > 0) {
                local[pos] = '\0';
                if (!WriteGuestOutput(destination, local, pos + 1)) GuestFault_nid_no_patch(__func__);
            }
            *__error_nid_postfix() = MessageTooLong;
            return nullptr;
        }
        const int written = std::snprintf(local + pos, sizeof(local) - pos, "%u", static_cast<unsigned int>(octet));
        if (written <= 0 || static_cast<std::size_t>(written) >= sizeof(local) - pos) {
            if (pos > 0) {
                local[pos] = '\0';
                if (!WriteGuestOutput(destination, local, pos + 1)) GuestFault_nid_no_patch(__func__);
            }
            *__error_nid_postfix() = MessageTooLong;
            return nullptr;
        }
        std::size_t step = static_cast<std::size_t>(written);
        if (source != 0) {
            if (pos + step + 1 >= sizeof(local)) {
                if (pos > 0) {
                    local[pos] = '\0';
                    if (!WriteGuestOutput(destination, local, pos + 1)) GuestFault_nid_no_patch(__func__);
                }
                *__error_nid_postfix() = MessageTooLong;
                return nullptr;
            }
            local[pos + step] = '.';
            ++step;
        }
        pos += step;
        remaining -= step;
    }
    if (pos == 0) {
        if (remaining < sizeof "0.0.0.0") {
            *__error_nid_postfix() = MessageTooLong;
            return nullptr;
        }
        constexpr char zeroAddress[] = "0.0.0.0";
        std::memcpy(local, zeroAddress, sizeof(zeroAddress) - 1);
        pos = sizeof(zeroAddress) - 1;
    }
    local[pos] = '\0';
    if (!WriteGuestOutput(destination, local, pos + 1)) GuestFault_nid_no_patch(__func__);
    return destination;
}
