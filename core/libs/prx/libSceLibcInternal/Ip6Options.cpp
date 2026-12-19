/*	$KAME: ip6opt.c,v 1.13 2003/06/06 10:08:20 suz Exp $	*/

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


/* Adapted from FreeBSD release/11.4.0 lib/libc/net/ip6opt.c: https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/net/ip6opt.c */
#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

constexpr int IpProtoIpv6 = 41;
constexpr int Ipv6HopOpts = 49;
constexpr int Ipv6DstOpts = 50;
constexpr int Ipv62292HopOpts = 22;
constexpr int Ipv62292DstOpts = 23;
constexpr std::uint8_t Ip6OptPad1 = 0x00;
constexpr std::uint8_t Ip6OptPadN = 0x01;
constexpr std::uint32_t CmsgHeaderBytes = 16;

std::uint32_t CmsgAlign(std::uint32_t value) {
    return (value + 7) & ~std::uint32_t{7};
}

std::uint32_t CmsgLen(std::uint32_t length) {
    return CmsgHeaderBytes + length;
}

std::uint32_t CmsgSpace(std::uint32_t length) {
    return CmsgHeaderBytes + CmsgAlign(length);
}

bool IsHopOptions(int type) {
    return type == Ipv6HopOpts || type == Ipv62292HopOpts;
}

bool IsDstOptions(int type) {
    return type == Ipv6DstOpts || type == Ipv62292DstOpts;
}

std::uint8_t* CmsgData(GuestCmsghdr* cmsg) {
    return reinterpret_cast<std::uint8_t*>(cmsg) + CmsgHeaderBytes;
}

const std::uint8_t* CmsgData(const GuestCmsghdr* cmsg) {
    return reinterpret_cast<const std::uint8_t*>(cmsg) + CmsgHeaderBytes;
}

int RoundUp2(int value, int multiple) {
    return (value + (multiple - 1)) & ~(multiple - 1);
}

void GuestCopyBytes(void* destination, const void* source, std::uint32_t length, const char* name) {
    std::uint8_t block[4096];
    for (std::uint32_t done = 0; done < length;) {
        const std::size_t count = std::min<std::size_t>(sizeof(block), length - done);
        if (!GuestCopyIn_nid_no_patch(block, static_cast<const std::uint8_t*>(source) + done, count)) GuestFault_nid_no_patch(name);
        if (!GuestCopyOut_nid_no_patch(static_cast<std::uint8_t*>(destination) + done, block, count)) GuestFault_nid_no_patch(name);
        done += static_cast<std::uint32_t>(count);
    }
}

std::uint8_t GuestByte(const std::uint8_t* address, const char* name) {
    std::uint8_t value = 0;
    if (!GuestCopyIn_nid_no_patch(&value, address, sizeof(value))) GuestFault_nid_no_patch(name);
    return value;
}

int GuestOptionLength(const std::uint8_t* option, const std::uint8_t* limit, const char* name) {
    int optlen;
    if (GuestByte(option, name) == Ip6OptPad1) {
        optlen = 1;
    } else {
        if (option + 2 > limit) return 0;
        optlen = GuestByte(option + 1, name) + 2;
    }
    if (option + optlen <= limit) return optlen;
    return 0;
}

void GuestStore(void* destination, const void* source, std::size_t length, const char* name) {
    if (!GuestCopyOut_nid_no_patch(destination, source, length)) GuestFault_nid_no_patch(name);
}

void GuestWritePad(std::uint8_t* destination, int length, const char* name) {
    if (length <= 0) return;
    if (length == 1) {
        GuestStore(destination, &Ip6OptPad1, 1, name);
        return;
    }
    std::uint8_t block[4096];
    for (int done = 0; done < length;) {
        const int count = std::min(length - done, static_cast<int>(sizeof(block)));
        std::memset(block, 0, static_cast<std::size_t>(count));
        if (done == 0) {
            block[0] = Ip6OptPadN;
            block[1] = static_cast<std::uint8_t>(length - 2);
        }
        GuestStore(destination + done, block, static_cast<std::size_t>(count), name);
        done += count;
    }
}

void InsertPadOption(std::uint8_t* p, int length) {
    switch (length) {
    case 0:
        return;
    case 1:
        p[0] = Ip6OptPad1;
        return;
    default:
        p[0] = Ip6OptPadN;
        p[1] = static_cast<std::uint8_t>(length - 2);
        std::memset(&p[2], 0, static_cast<std::size_t>(length - 2));
        return;
    }
}

}

extern "C" int APS5_VABI inet6_option_space_nid_postfix(int nbytes) {
    nbytes += 2;
    return static_cast<int>(CmsgSpace(static_cast<std::uint32_t>((nbytes + 7) & ~7)));
}

extern "C" int APS5_VABI inet6_option_init_nid_postfix(void* bp, GuestCmsghdr** cmsgp, int type) {
    if (!IsHopOptions(type) && !IsDstOptions(type)) return -1;
    auto* ch = static_cast<GuestCmsghdr*>(bp);
    const GuestCmsghdr header = {CmsgLen(0), IpProtoIpv6, type};
    GuestStore(ch, &header, sizeof(header), __func__);
    GuestStore(cmsgp, &ch, sizeof(ch), __func__);
    return 0;
}

extern "C" int APS5_VABI inet6_option_append_nid_postfix(GuestCmsghdr* cmsg, const std::uint8_t* typep, int multx, int plusy) {
    GuestCmsghdr header;
    if (!GuestCopyIn_nid_no_patch(&header, cmsg, sizeof(header))) GuestFault_nid_no_patch(__func__);
    std::uint8_t* const eh = reinterpret_cast<std::uint8_t*>(cmsg) + CmsgHeaderBytes;
    std::uint8_t* bp = reinterpret_cast<std::uint8_t*>(cmsg) + header.cmsg_len;
    if (multx != 1 && multx != 2 && multx != 4 && multx != 8) return -1;
    if (plusy < 0 || plusy > 7) return -1;
    if (bp == eh) {
        bp += 2;
        header.cmsg_len += 2;
        GuestStore(cmsg, &header.cmsg_len, sizeof(header.cmsg_len), __func__);
    }
    std::int64_t off = static_cast<std::int32_t>(bp - eh);
    int padlen = static_cast<int>((RoundUp2(static_cast<int>(off % multx), multx) - off % multx + plusy) % multx);
    GuestWritePad(bp, padlen, __func__);
    header.cmsg_len += static_cast<std::uint32_t>(padlen);
    GuestStore(cmsg, &header.cmsg_len, sizeof(header.cmsg_len), __func__);
    bp += padlen;
    const std::uint8_t first = GuestByte(typep, __func__);
    const int optlen = first == Ip6OptPad1 ? 1 : GuestByte(typep + 1, __func__) + 2;
    std::uint8_t option[257];
    if (!GuestCopyIn_nid_no_patch(option, typep, static_cast<std::size_t>(optlen))) GuestFault_nid_no_patch(__func__);
    GuestStore(bp, option, static_cast<std::size_t>(optlen), __func__);
    bp += optlen;
    header.cmsg_len += static_cast<std::uint32_t>(optlen);
    GuestStore(cmsg, &header.cmsg_len, sizeof(header.cmsg_len), __func__);
    off = static_cast<std::int32_t>(bp - eh);
    padlen = static_cast<int>(((off + 7) & ~std::int64_t{7}) - off);
    GuestWritePad(bp, padlen, __func__);
    bp += padlen;
    header.cmsg_len += static_cast<std::uint32_t>(padlen);
    GuestStore(cmsg, &header.cmsg_len, sizeof(header.cmsg_len), __func__);
    const std::uint8_t extlen = static_cast<std::uint8_t>(((bp - eh) >> 3) - 1);
    GuestStore(eh + offsetof(GuestIp6Ext, ip6e_len), &extlen, sizeof(extlen), __func__);
    return 0;
}

extern "C" std::uint8_t* APS5_VABI inet6_option_alloc_nid_postfix(GuestCmsghdr* cmsg, int datalen, int multx, int plusy) {
    GuestCmsghdr header;
    if (!GuestCopyIn_nid_no_patch(&header, cmsg, sizeof(header))) GuestFault_nid_no_patch(__func__);
    std::uint8_t* const eh = reinterpret_cast<std::uint8_t*>(cmsg) + CmsgHeaderBytes;
    std::uint8_t* bp = reinterpret_cast<std::uint8_t*>(cmsg) + header.cmsg_len;
    if (multx != 1 && multx != 2 && multx != 4 && multx != 8) return nullptr;
    if (plusy < 0 || plusy > 7) return nullptr;
    if (bp == eh) {
        bp += 2;
        header.cmsg_len += 2;
        GuestStore(cmsg, &header.cmsg_len, sizeof(header.cmsg_len), __func__);
    }
    std::int64_t off = static_cast<std::int32_t>(bp - eh);
    int padlen = static_cast<int>((RoundUp2(static_cast<int>(off % multx), multx) - off % multx + plusy) % multx);
    GuestWritePad(bp, padlen, __func__);
    header.cmsg_len += static_cast<std::uint32_t>(padlen);
    GuestStore(cmsg, &header.cmsg_len, sizeof(header.cmsg_len), __func__);
    bp += padlen;
    std::uint8_t* const retval = bp;
    bp += datalen;
    header.cmsg_len += static_cast<std::uint32_t>(datalen);
    GuestStore(cmsg, &header.cmsg_len, sizeof(header.cmsg_len), __func__);
    off = static_cast<std::int32_t>(bp - eh);
    padlen = static_cast<int>(((off + 7) & ~std::int64_t{7}) - off);
    GuestWritePad(bp, padlen, __func__);
    bp += padlen;
    header.cmsg_len += static_cast<std::uint32_t>(padlen);
    GuestStore(cmsg, &header.cmsg_len, sizeof(header.cmsg_len), __func__);
    const std::uint8_t extlen = static_cast<std::uint8_t>(((bp - eh) >> 3) - 1);
    GuestStore(eh + offsetof(GuestIp6Ext, ip6e_len), &extlen, sizeof(extlen), __func__);
    return retval;
}

namespace {

struct GuestOptionsView {
    const std::uint8_t* first;
    const std::uint8_t* limit;
};

bool ReadOptionsView(const GuestCmsghdr* cmsg, GuestOptionsView* view, const char* name) {
    GuestCmsghdr header;
    if (!GuestCopyIn_nid_no_patch(&header, cmsg, sizeof(header))) GuestFault_nid_no_patch(name);
    if (header.cmsg_level != IpProtoIpv6 || (!IsHopOptions(header.cmsg_type) && !IsDstOptions(header.cmsg_type))) return false;
    if (header.cmsg_len < CmsgSpace(sizeof(GuestIp6Ext))) return false;
    const std::uint8_t* const ip6e = CmsgData(cmsg);
    const int hdrlen = (GuestByte(ip6e + offsetof(GuestIp6Ext, ip6e_len), name) + 1) << 3;
    if (header.cmsg_len < CmsgSpace(static_cast<std::uint32_t>(hdrlen))) return false;
    view->first = ip6e + sizeof(GuestIp6Ext);
    view->limit = ip6e + hdrlen;
    return true;
}

const std::uint8_t* GuestPointerValue(std::uint8_t* const* location, const char* name) {
    const std::uint8_t* value = nullptr;
    if (!GuestCopyIn_nid_no_patch(&value, location, sizeof(value))) GuestFault_nid_no_patch(name);
    return value;
}

void GuestPointerStore(std::uint8_t** location, const std::uint8_t* value, const char* name) {
    GuestStore(location, &value, sizeof(value), name);
}

}

extern "C" int APS5_VABI inet6_option_next_nid_postfix(const GuestCmsghdr* cmsg, std::uint8_t** tptrp) {
    GuestOptionsView view;
    if (!ReadOptionsView(cmsg, &view, __func__)) return -1;
    const std::uint8_t* current = GuestPointerValue(tptrp, __func__);
    if (current == nullptr) {
        current = view.first;
    } else {
        int optlen;
        if ((optlen = GuestOptionLength(current, view.limit, __func__)) == 0) return -1;
        current += optlen;
    }
    GuestPointerStore(tptrp, current, __func__);
    if (current >= view.limit) {
        GuestPointerStore(tptrp, nullptr, __func__);
        return -1;
    }
    if (GuestOptionLength(current, view.limit, __func__) == 0) return -1;
    return 0;
}

extern "C" int APS5_VABI inet6_option_find_nid_postfix(const GuestCmsghdr* cmsg, std::uint8_t** tptrp, int type) {
    GuestOptionsView view;
    if (!ReadOptionsView(cmsg, &view, __func__)) return -1;
    const std::uint8_t* current = GuestPointerValue(tptrp, __func__);
    int optlen;
    if (current == nullptr) {
        current = view.first;
    } else {
        if ((optlen = GuestOptionLength(current, view.limit, __func__)) == 0) return -1;
        current += optlen;
    }
    GuestPointerStore(tptrp, current, __func__);
    for (const std::uint8_t* optp = current; optp < view.limit; optp += optlen) {
        if (GuestByte(optp, __func__) == type) {
            GuestPointerStore(tptrp, optp, __func__);
            return 0;
        }
        if ((optlen = GuestOptionLength(optp, view.limit, __func__)) == 0) return -1;
    }
    GuestPointerStore(tptrp, nullptr, __func__);
    return -1;
}

extern "C" int APS5_VABI inet6_opt_init_nid_postfix(void* extbuf, std::uint32_t extlen) {
    auto* ext = static_cast<GuestIp6Ext*>(extbuf);
    if (ext) {
        if (extlen == 0 || (extlen % 8)) return -1;
        const auto length = static_cast<std::uint8_t>((extlen >> 3) - 1);
        GuestStore(&ext->ip6e_len, &length, sizeof(length), __func__);
    }
    return 2;
}

extern "C" int APS5_VABI inet6_opt_append_nid_postfix(void* extbuf, std::uint32_t extlen, int offset, std::uint8_t type, std::uint32_t len, std::uint8_t align, void** databufp) {
    int currentlen = offset;
    int padlen = 0;
    if (type < 2) return -1;
    if (len > 255) return -1;
    if (align != 1 && align != 2 && align != 4 && align != 8) return -1;
    if (align > len) return -1;
    currentlen += 2 + static_cast<int>(len);
    if (currentlen % align) padlen = align - (currentlen % align);
    currentlen += padlen;
    if (extlen && static_cast<std::uint32_t>(currentlen) > extlen) return -1;
    if (extbuf) {
        std::uint8_t* optp = static_cast<std::uint8_t*>(extbuf) + offset;
        std::uint8_t record[17] = {};
        int used = 0;
        if (padlen == 1) {
            record[used++] = Ip6OptPad1;
        } else if (padlen > 0) {
            record[0] = Ip6OptPadN;
            record[1] = static_cast<std::uint8_t>(padlen - 2);
            used = padlen;
        }
        record[used++] = type;
        record[used++] = static_cast<std::uint8_t>(len);
        GuestStore(optp, record, static_cast<std::size_t>(used), __func__);
        optp += used;
        void* const data = optp;
        GuestStore(databufp, &data, sizeof(data), __func__);
    }
    return currentlen;
}

extern "C" int APS5_VABI inet6_opt_finish_nid_postfix(void* extbuf, std::uint32_t extlen, int offset) {
    if (offset < 0) return -1;
    const int updatelen = offset > 0 ? (1 + ((offset - 1) | 7)) : 0;
    if (extbuf) {
        const int padlen = updatelen - offset;
        if (static_cast<std::uint32_t>(updatelen) > extlen) return -1;
        GuestWritePad(static_cast<std::uint8_t*>(extbuf) + offset, padlen, __func__);
    }
    return updatelen;
}

extern "C" int APS5_VABI inet6_opt_set_val_nid_postfix(void* databuf, int offset, void* val, std::uint32_t vallen) {
    GuestCopyBytes(static_cast<std::uint8_t*>(databuf) + offset, val, vallen, __func__);
    return offset + static_cast<int>(vallen);
}

extern "C" int APS5_VABI inet6_opt_next_nid_postfix(void* extbuf, std::uint32_t extlen, int offset, std::uint8_t* typep, std::uint32_t* lenp, void** databufp) {
    std::uint8_t* optp;
    const std::uint8_t* lim;
    int optlen;
    if (extlen == 0 || (extlen % 8)) return -1;
    lim = static_cast<std::uint8_t*>(extbuf) + extlen;
    if (offset == 0) {
        optp = static_cast<std::uint8_t*>(extbuf) + 2;
    } else {
        optp = static_cast<std::uint8_t*>(extbuf) + offset;
    }
    while (optp < lim) {
        const std::uint8_t first = GuestByte(optp, __func__);
        switch (first) {
        case Ip6OptPad1:
            optp++;
            break;
        case Ip6OptPadN:
            if ((optlen = GuestOptionLength(optp, lim, __func__)) == 0) goto optend;
            optp += optlen;
            break;
        default: {
            if ((optlen = GuestOptionLength(optp, lim, __func__)) == 0) goto optend;
            const auto length = static_cast<std::uint32_t>(optlen - 2);
            void* const data = optp + 2;
            GuestStore(typep, &first, sizeof(first), __func__);
            GuestStore(lenp, &length, sizeof(length), __func__);
            GuestStore(databufp, &data, sizeof(data), __func__);
            return static_cast<int>(optp + optlen - static_cast<std::uint8_t*>(extbuf));
        }
        }
    }
optend:
    {
        void* const none = nullptr;
        GuestStore(databufp, &none, sizeof(none), __func__);
    }
    return -1;
}

extern "C" int APS5_VABI inet6_opt_find_nid_postfix(void* extbuf, std::uint32_t extlen, int offset, std::uint8_t type, std::uint32_t* lenp, void** databufp) {
    std::uint8_t* optp;
    const std::uint8_t* lim;
    int optlen;
    if (extlen == 0 || (extlen % 8)) return -1;
    lim = static_cast<std::uint8_t*>(extbuf) + extlen;
    if (offset == 0) {
        optp = static_cast<std::uint8_t*>(extbuf) + 2;
    } else {
        optp = static_cast<std::uint8_t*>(extbuf) + offset;
    }
    while (optp < lim) {
        if ((optlen = GuestOptionLength(optp, lim, __func__)) == 0) goto optend;
        if (GuestByte(optp, __func__) == type) {
            const auto length = static_cast<std::uint32_t>(optlen - 2);
            void* const data = optp + 2;
            GuestStore(lenp, &length, sizeof(length), __func__);
            GuestStore(databufp, &data, sizeof(data), __func__);
            return static_cast<int>(optp + optlen - static_cast<std::uint8_t*>(extbuf));
        }
        optp += optlen;
    }
optend:
    {
        void* const none = nullptr;
        GuestStore(databufp, &none, sizeof(none), __func__);
    }
    return -1;
}

extern "C" int APS5_VABI inet6_opt_get_val_nid_postfix(void* databuf, int offset, void* val, std::uint32_t vallen) {
    GuestCopyBytes(val, static_cast<std::uint8_t*>(databuf) + offset, vallen, __func__);
    return offset + static_cast<int>(vallen);
}
