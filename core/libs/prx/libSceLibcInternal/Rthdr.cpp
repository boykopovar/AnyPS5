/*	$KAME: rthdr.c,v 1.19 2003/06/06 10:48:51 itojun Exp $	*/

/*
 * Copyright (C) 1995, 1996, 1997, and 1998 WIDE Project.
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
 * 3. Neither the name of the project nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 * 
 * THIS SOFTWARE IS PROVIDED BY THE PROJECT AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE PROJECT OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */


/* Adapted from FreeBSD release/11.4.0 lib/libc/net/rthdr.c: https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/net/rthdr.c */
#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace {

constexpr int IpProtoIpv6 = 41;
constexpr int Ipv6Rthdr = 51;
constexpr int Ipv6RthdrTypeZero = 0;
constexpr int Ipv6RthdrLoose = 0;
constexpr int Ipv6RthdrStrict = 1;
constexpr std::uint32_t CmsgHeaderBytes = 16;
constexpr std::uint32_t Rthdr0HeaderBytes = 8;
constexpr std::uint32_t InAddr6Bytes = 16;
constexpr int MaximumRthdr0Segments = 23;

std::uint32_t CmsgAlign(std::uint32_t value) {
    return (value + 7) & ~std::uint32_t{7};
}

std::uint32_t CmsgLen(std::uint32_t length) {
    return CmsgHeaderBytes + length;
}

std::uint32_t CmsgSpace(std::uint32_t length) {
    return CmsgHeaderBytes + CmsgAlign(length);
}

std::uint8_t* At(const void* base, std::uintptr_t offset, const char* name) {
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    if (address == 0 || address > UINTPTR_MAX - offset) GuestFault_nid_no_patch(name);
    return reinterpret_cast<std::uint8_t*>(address + offset);
}

template <typename T>
T Load(const void* base, std::uintptr_t offset, const char* name) {
    T value;
    if (!GuestCopyIn_nid_no_patch(&value, At(base, offset, name), sizeof(value))) GuestFault_nid_no_patch(name);
    return value;
}

void Store(void* base, std::uintptr_t offset, const void* source, std::size_t size, const char* name) {
    if (!GuestCopyOut_nid_no_patch(At(base, offset, name), source, size)) GuestFault_nid_no_patch(name);
}

void Clear(void* base, std::size_t size, const char* name) {
    constexpr std::array<std::uint8_t, 4096> zeros{};
    for (std::size_t offset = 0; offset < size; offset += zeros.size()) Store(base, offset, zeros.data(), std::min(zeros.size(), size - offset), name);
}

std::uintptr_t AddressOffset(std::size_t index) {
    return Rthdr0HeaderBytes + index * InAddr6Bytes;
}

}

extern "C" std::size_t APS5_VABI inet6_rthdr_space_nid_postfix(int type, int seg) {
    switch (type) {
    case Ipv6RthdrTypeZero:
        if (seg < 1 || seg > MaximumRthdr0Segments) return 0;
        return CmsgSpace(InAddr6Bytes * static_cast<std::uint32_t>(seg) + Rthdr0HeaderBytes);
    default:
        return 0;
    }
}

extern "C" GuestCmsghdr* APS5_VABI inet6_rthdr_init_nid_postfix(void* bp, int type) {
    const std::int32_t kind[] = {IpProtoIpv6, Ipv6Rthdr};
    static_assert(offsetof(GuestCmsghdr, cmsg_type) == offsetof(GuestCmsghdr, cmsg_level) + sizeof(kind[0]));
    Store(bp, offsetof(GuestCmsghdr, cmsg_level), kind, sizeof(kind), __func__);
    switch (type) {
    case Ipv6RthdrTypeZero: {
        const std::uint32_t length = CmsgLen(Rthdr0HeaderBytes);
        const GuestRthdr0 header{};
        static_assert(sizeof(header) == Rthdr0HeaderBytes && Ipv6RthdrTypeZero == 0);
        Store(bp, offsetof(GuestCmsghdr, cmsg_len), &length, sizeof(length), __func__);
        Store(bp, CmsgHeaderBytes, &header, sizeof(header), __func__);
        return static_cast<GuestCmsghdr*>(bp);
    }
    default:
        return nullptr;
    }
}

extern "C" int APS5_VABI inet6_rthdr_add_nid_postfix(GuestCmsghdr* cmsg, const GuestInAddr6* addr, unsigned int flags) {
    auto rthdr = Load<GuestRthdr>(cmsg, CmsgHeaderBytes, __func__);
    switch (rthdr.ip6r_type) {
    case Ipv6RthdrTypeZero: {
        if (flags != Ipv6RthdrLoose && flags != Ipv6RthdrStrict) return -1;
        if (rthdr.ip6r_segleft == MaximumRthdr0Segments) return -1;
        if (flags != Ipv6RthdrLoose) return -1;
        rthdr.ip6r_segleft++;
        Store(cmsg, CmsgHeaderBytes + offsetof(GuestRthdr, ip6r_segleft), &rthdr.ip6r_segleft, sizeof(rthdr.ip6r_segleft), __func__);
        const auto address = Load<GuestInAddr6>(addr, 0, __func__);
        Store(cmsg, CmsgHeaderBytes + ((rthdr.ip6r_len + 1u) << 3), &address, sizeof(address), __func__);
        rthdr.ip6r_len += static_cast<std::uint8_t>(InAddr6Bytes >> 3);
        const std::uint32_t length = CmsgLen((rthdr.ip6r_len + 1u) << 3);
        Store(cmsg, CmsgHeaderBytes, &rthdr, sizeof(rthdr), __func__);
        Store(cmsg, offsetof(GuestCmsghdr, cmsg_len), &length, sizeof(length), __func__);
        break;
    }
    default:
        return -1;
    }
    return 0;
}

extern "C" int APS5_VABI inet6_rthdr_lasthop_nid_postfix(GuestCmsghdr* cmsg, unsigned int flags) {
    const auto rthdr = Load<GuestRthdr>(cmsg, CmsgHeaderBytes, __func__);
    switch (rthdr.ip6r_type) {
    case Ipv6RthdrTypeZero:
        if (rthdr.ip6r_segleft > MaximumRthdr0Segments) return -1;
        if (flags != Ipv6RthdrLoose) return -1;
        break;
    default:
        return -1;
    }
    return 0;
}

extern "C" int APS5_VABI inet6_rthdr_segments_nid_postfix(const GuestCmsghdr* cmsg) {
    const auto rthdr = Load<GuestRthdr>(cmsg, CmsgHeaderBytes, __func__);
    switch (rthdr.ip6r_type) {
    case Ipv6RthdrTypeZero:
        if (rthdr.ip6r_len % 2 || 46 < rthdr.ip6r_len) return -1;
        return static_cast<int>((rthdr.ip6r_len * 8) / InAddr6Bytes);
    default:
        return -1;
    }
}

extern "C" GuestInAddr6* APS5_VABI inet6_rthdr_getaddr_nid_postfix(GuestCmsghdr* cmsg, int idx) {
    const auto rthdr = Load<GuestRthdr>(cmsg, CmsgHeaderBytes, __func__);
    switch (rthdr.ip6r_type) {
    case Ipv6RthdrTypeZero: {
        if (rthdr.ip6r_len % 2 || 46 < rthdr.ip6r_len) return nullptr;
        const int naddr = static_cast<int>((rthdr.ip6r_len * 8) / InAddr6Bytes);
        if (idx <= 0 || naddr < idx) return nullptr;
        return reinterpret_cast<GuestInAddr6*>(At(cmsg, CmsgHeaderBytes + AddressOffset(static_cast<std::size_t>(idx - 1)), __func__));
    }
    default:
        return nullptr;
    }
}

extern "C" int APS5_VABI inet6_rthdr_getflags_nid_postfix(const GuestCmsghdr* cmsg, int idx) {
    const auto rthdr = Load<GuestRthdr>(cmsg, CmsgHeaderBytes, __func__);
    switch (rthdr.ip6r_type) {
    case Ipv6RthdrTypeZero: {
        if (rthdr.ip6r_len % 2 || 46 < rthdr.ip6r_len) return -1;
        const int naddr = static_cast<int>((rthdr.ip6r_len * 8) / InAddr6Bytes);
        if (idx < 0 || naddr < idx) return -1;
        return Ipv6RthdrLoose;
    }
    default:
        return -1;
    }
}

extern "C" std::uint32_t APS5_VABI inet6_rth_space_nid_postfix(int type, int segments) {
    switch (type) {
    case Ipv6RthdrTypeZero:
        if (segments >= 0 && segments <= 127) return static_cast<std::uint32_t>(((segments * 2) + 1) << 3);
        return 0;
    default:
        return 0;
    }
}

extern "C" void* APS5_VABI inet6_rth_init_nid_postfix(void* bp, std::uint32_t bp_len, int type, int segments) {
    switch (type) {
    case Ipv6RthdrTypeZero: {
        if (bp_len < inet6_rth_space_nid_postfix(Ipv6RthdrTypeZero, segments)) return nullptr;
        if (segments < 0 || segments > 127) return nullptr;
        Clear(bp, bp_len, __func__);
        const GuestRthdr0 header{.ip6r0_nxt = 0, .ip6r0_len = static_cast<std::uint8_t>(segments * 2), .ip6r0_type = Ipv6RthdrTypeZero, .ip6r0_segleft = 0, .ip6r0_reserved = 0};
        Store(bp, 0, &header, sizeof(header), __func__);
        break;
    }
    default:
        return nullptr;
    }
    return bp;
}

extern "C" int APS5_VABI inet6_rth_add_nid_postfix(void* bp, const GuestInAddr6* addr) {
    auto rth = Load<GuestRthdr>(bp, 0, __func__);
    switch (rth.ip6r_type) {
    case Ipv6RthdrTypeZero: {
        if (rth.ip6r_segleft == (rth.ip6r_len / 2)) return -1;
        const auto address = Load<GuestInAddr6>(addr, 0, __func__);
        Store(bp, AddressOffset(rth.ip6r_segleft), &address, sizeof(address), __func__);
        rth.ip6r_segleft++;
        Store(bp, offsetof(GuestRthdr, ip6r_segleft), &rth.ip6r_segleft, sizeof(rth.ip6r_segleft), __func__);
        break;
    }
    default:
        return -1;
    }
    return 0;
}

extern "C" int APS5_VABI inet6_rth_reverse_nid_postfix(const void* in, void* out) {
    const auto rth = Load<GuestRthdr>(in, 0, __func__);
    switch (rth.ip6r_type) {
    case Ipv6RthdrTypeZero: {
        if (rth.ip6r_len % 2) return -1;
        const std::size_t segments = rth.ip6r_len / 2;
        std::array<GuestInAddr6, 127> addresses;
        auto header = Load<GuestRthdr0>(in, 0, __func__);
        if (segments != 0 && !GuestCopyIn_nid_no_patch(addresses.data(), At(in, Rthdr0HeaderBytes, __func__), segments * InAddr6Bytes)) GuestFault_nid_no_patch(__func__);
        std::reverse(addresses.begin(), addresses.begin() + static_cast<std::ptrdiff_t>(segments));
        header.ip6r0_segleft = static_cast<std::uint8_t>(segments);
        const std::size_t bytes = Rthdr0HeaderBytes + segments * InAddr6Bytes;
        At(out, bytes, __func__);
        const GuestArena::HostWrite guard(out, bytes);
        if (!guard.Open() || !GuestWritable_nid_no_patch(out, bytes)) GuestFault_nid_no_patch(__func__);
        Store(out, 0, &header, sizeof(header), __func__);
        if (segments != 0) Store(out, Rthdr0HeaderBytes, addresses.data(), segments * InAddr6Bytes, __func__);
        break;
    }
    default:
        return -1;
    }
    return 0;
}

extern "C" int APS5_VABI inet6_rth_segments_nid_postfix(const void* bp) {
    const auto rth = Load<GuestRthdr>(bp, 0, __func__);
    switch (rth.ip6r_type) {
    case Ipv6RthdrTypeZero: {
        const int addrs = rth.ip6r_len >> 1;
        if ((rth.ip6r_len % 2) != 0 || addrs < rth.ip6r_segleft) return -1;
        return addrs;
    }
    default:
        return -1;
    }
}

extern "C" GuestInAddr6* APS5_VABI inet6_rth_getaddr_nid_postfix(const void* bp, int idx) {
    const auto rth = Load<GuestRthdr>(bp, 0, __func__);
    switch (rth.ip6r_type) {
    case Ipv6RthdrTypeZero: {
        const int addrs = rth.ip6r_len >> 1;
        if ((rth.ip6r_len % 2) != 0 || addrs < rth.ip6r_segleft) return nullptr;
        if (idx < 0 || addrs <= idx) return nullptr;
        return reinterpret_cast<GuestInAddr6*>(At(bp, AddressOffset(static_cast<std::size_t>(idx)), __func__));
    }
    default:
        return nullptr;
    }
}
