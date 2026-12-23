/* Derived from rtc_base/network.cc@8d78f5de6c27b2c793039989ea381f1428fb0100 */
/*
 *  Copyright 2004 The WebRTC Project Authors. All rights reserved.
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
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr std::int32_t Ipv6AddressFlagTemporary = 1 << 0;
constexpr std::int32_t Ipv6AddressFlagDeprecated = 1 << 1;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() { errno = savedErrno; }
};

void RequireReadable(const void* source, std::size_t bytes, const std::string& message) {
    if (!bytes) return;
    ErrnoGuard guard;
    if (!source)
        throw std::invalid_argument(message);
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    if (!GuestReadable_nid_no_patch(source, bytes))
        throw std::invalid_argument(message);
}

void CopyIn(void* destination, const void* source, std::size_t bytes, const std::string& message) {
    if (!bytes) return;
    RequireReadable(source, bytes, message);
    ErrnoGuard guard;
    if (!GuestCopyIn_nid_no_patch(destination, source, bytes))
        throw std::invalid_argument(message);
}

class GuestWriteScope {
public:
    GuestWriteScope(void* pointer, std::size_t bytes, const std::string& message)
        : savedErrno(), guard(pointer ? pointer : nullptr, pointer ? bytes : 0) {
        if (!bytes) return;
        if (!pointer || !guard.Open() || !GuestWritable_nid_no_patch(pointer, bytes))
            throw std::invalid_argument(message);
    }
    GuestWriteScope(const GuestWriteScope&) = delete;
    GuestWriteScope& operator=(const GuestWriteScope&) = delete;

private:
    ErrnoGuard savedErrno;
    GuestArena::HostWrite guard;
};

template <typename T>
std::vector<T> CopyRange(const T* begin, const T* end, const std::string& message) {
    if (begin == end)
        return {};
    const auto beginAddr = reinterpret_cast<std::uintptr_t>(begin);
    const auto endAddr = reinterpret_cast<std::uintptr_t>(end);
    if (!begin || !end || endAddr < beginAddr || (endAddr - beginAddr) % sizeof(T) != 0)
        throw std::invalid_argument(message);
    const std::size_t bytes = endAddr - beginAddr;
    RequireReadable(begin, bytes, message);
    std::vector<T> items(bytes / sizeof(T));
    CopyIn(items.data(), begin, bytes, message);
    return items;
}

WebRtcNetworkManagerBase ReadManager(const WebRtcNetworkManagerBase* manager, const char* function) {
    const std::string message = std::string(function) + " requires a network manager";
    if (!manager)
        throw std::invalid_argument(message);
    WebRtcNetworkManagerBase copy{};
    CopyIn(&copy, manager, sizeof(copy), message);
    return copy;
}

WebRtcIpAddress ReadIp(const WebRtcIpAddress* ip, const char* message) {
    if (!ip)
        throw std::invalid_argument(message);
    WebRtcIpAddress copy{};
    CopyIn(&copy, ip, sizeof(copy), message);
    return copy;
}

void* OffsetAddress(void* base, std::size_t offset, std::size_t size, const std::string& message) {
    if (!base)
        throw std::invalid_argument(message);
    const auto start = reinterpret_cast<std::uintptr_t>(base);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - start)
        throw std::invalid_argument(message);
    const std::uintptr_t field = start + offset;
    if (size != 0 && size - 1 > std::numeric_limits<std::uintptr_t>::max() - field)
        throw std::invalid_argument(message);
    return reinterpret_cast<void*>(field);
}

class AddressWriteScope {
public:
    AddressWriteScope(void* base, std::size_t addressOffset, const char* message)
        : familyPtr(OffsetAddress(base, addressOffset + offsetof(WebRtcIpAddress, family), sizeof(std::int32_t), message)),
          addressPtr(OffsetAddress(base, addressOffset + offsetof(WebRtcIpAddress, address), sizeof(WebRtcIn6Addr), message)),
          familyScope(familyPtr, sizeof(std::int32_t), message),
          addressScope(addressPtr, sizeof(WebRtcIn6Addr), message) {}

    bool Write(std::int32_t family, const WebRtcIn6Addr& address) const noexcept {
        const ErrnoGuard guard;
        try {
            return GuestCopyOut_nid_no_patch(familyPtr, &family, sizeof(family)) &&
                GuestCopyOut_nid_no_patch(addressPtr, &address, sizeof(address));
        } catch (const std::exception&) {
            return false;
        }
    }

private:
    void* familyPtr;
    void* addressPtr;
    GuestWriteScope familyScope;
    GuestWriteScope addressScope;
};

bool IsLinkLocal(const WebRtcInterfaceAddress& ip) {
    if (ip.family == WebRtcAfInet)
        return ip.address.ip6.bytes[0] == 169 && ip.address.ip6.bytes[1] == 254;
    if (ip.family == WebRtcAfInet6)
        return ip.address.ip6.bytes[0] == 0xfe && (ip.address.ip6.bytes[1] & 0xc0) == 0x80;
    return false;
}

bool IsUla(const WebRtcInterfaceAddress& ip) {
    return (ip.address.ip6.bytes[0] & 0xfe) == 0xfc;
}

std::optional<WebRtcInterfaceAddress> BestIp(const WebRtcNetwork& network, const std::vector<WebRtcInterfaceAddress>& ips) {
    if (ips.empty())
        return std::nullopt;
    if (network.prefix.family == WebRtcAfInet)
        return ips.front();
    const WebRtcInterfaceAddress* selected = nullptr;
    const WebRtcInterfaceAddress* linkLocal = nullptr;
    const WebRtcInterfaceAddress* ula = nullptr;
    for (const auto& ip : ips) {
        if (ip.ipv6Flags & Ipv6AddressFlagDeprecated)
            continue;
        if (IsLinkLocal(ip)) {
            linkLocal = &ip;
            continue;
        }
        if (IsUla(ip)) {
            ula = &ip;
            continue;
        }
        selected = &ip;
        if (ip.ipv6Flags & Ipv6AddressFlagTemporary)
            break;
    }
    if (!selected || selected->family == WebRtcAfUnspec) {
        if (linkLocal && linkLocal->family != WebRtcAfUnspec)
            return *linkLocal;
        if (ula && ula->family != WebRtcAfUnspec)
            return *ula;
    }
    if (!selected)
        return std::nullopt;
    return *selected;
}

struct MatchedNetwork {
    WebRtcNetwork* guest = nullptr;
    WebRtcNetwork copy{};
    std::vector<WebRtcInterfaceAddress> ips;
};

std::optional<MatchedNetwork> NetworkFromAddress(const WebRtcNetworkManagerBase& manager, const WebRtcIpAddress& ip, const char* function) {
    const std::string message = std::string(function) + " requires readable network entries";
    const auto networks = CopyRange(manager.networksBegin, manager.networksEnd, message);
    for (auto* network : networks) {
        if (!network)
            throw std::invalid_argument(message);
        WebRtcNetwork netCopy{};
        CopyIn(&netCopy, network, sizeof(netCopy), message);
        auto ips = CopyRange(netCopy.ipsBegin, netCopy.ipsEnd, message);
        for (const auto& existing : ips) {
            if (_ZNK3rtc9IPAddresseqERKS0__nid_postfix(&ip, reinterpret_cast<const WebRtcIpAddress*>(&existing)))
                return MatchedNetwork{network, netCopy, std::move(ips)};
        }
    }
    return std::nullopt;
}

}

extern "C" {

std::int32_t APS5_VABI _ZNK3rtc18NetworkManagerBase22enumeration_permissionEv_nid_postfix(const WebRtcNetworkManagerBase* manager) {
    return ReadManager(manager, "NetworkManagerBase::enumeration_permission").enumerationPermission;
}

void APS5_VABI _ZN3rtc18NetworkManagerBase27set_default_local_addressesERKNS_9IPAddressES3__nid_postfix(
    WebRtcNetworkManagerBase* manager, const WebRtcIpAddress* ipv4, const WebRtcIpAddress* ipv6) {
    const auto oldManager = ReadManager(manager, "NetworkManagerBase::set_default_local_addresses");
    if (!ipv4 || !ipv6)
        throw std::invalid_argument("NetworkManagerBase::set_default_local_addresses requires addresses");
    const auto ipv4Copy = ReadIp(ipv4, "NetworkManagerBase::set_default_local_addresses requires addresses");
    const auto ipv6Copy = ReadIp(ipv6, "NetworkManagerBase::set_default_local_addresses requires addresses");
    const char* unwritable = "NetworkManagerBase::set_default_local_addresses requires a writable network manager";
    std::optional<AddressWriteScope> ipv4Scope;
    std::optional<AddressWriteScope> ipv6Scope;
    if (ipv4Copy.family == WebRtcAfInet)
        ipv4Scope.emplace(manager, offsetof(WebRtcNetworkManagerBase, defaultLocalIpv4Address), unwritable);
    if (ipv6Copy.family == WebRtcAfInet6)
        ipv6Scope.emplace(manager, offsetof(WebRtcNetworkManagerBase, defaultLocalIpv6Address), unwritable);
    if (ipv4Scope && !ipv4Scope->Write(ipv4Copy.family, ipv4Copy.address.ip6)) {
        ipv4Scope->Write(oldManager.defaultLocalIpv4Address.family, oldManager.defaultLocalIpv4Address.address.ip6);
        throw std::invalid_argument(unwritable);
    }
    if (ipv6Scope && !ipv6Scope->Write(ipv6Copy.family, ipv6Copy.address.ip6)) {
        ipv6Scope->Write(oldManager.defaultLocalIpv6Address.family, oldManager.defaultLocalIpv6Address.address.ip6);
        if (ipv4Scope)
            ipv4Scope->Write(oldManager.defaultLocalIpv4Address.family, oldManager.defaultLocalIpv4Address.address.ip6);
        throw std::invalid_argument(unwritable);
    }
}

bool APS5_VABI _ZNK3rtc18NetworkManagerBase22GetDefaultLocalAddressEiPNS_9IPAddressE_nid_postfix(
    const WebRtcNetworkManagerBase* manager, std::int32_t family, WebRtcIpAddress* address) {
    const auto checked = ReadManager(manager, "NetworkManagerBase::GetDefaultLocalAddress");
    const WebRtcIpAddress* source = nullptr;
    if (family == WebRtcAfInet && checked.defaultLocalIpv4Address.family != WebRtcAfUnspec)
        source = &checked.defaultLocalIpv4Address;
    else if (family == WebRtcAfInet6 && checked.defaultLocalIpv6Address.family != WebRtcAfUnspec)
        source = &checked.defaultLocalIpv6Address;
    if (!source)
        return false;
    const char* badAddress = "NetworkManagerBase::GetDefaultLocalAddress requires an address";
    const AddressWriteScope writeScope(address, 0, badAddress);
    if (family == WebRtcAfInet6) {
        if (const auto network = NetworkFromAddress(checked, *source, "NetworkManagerBase::GetDefaultLocalAddress")) {
            const auto best = BestIp(network->copy, network->ips);
            if (!writeScope.Write(best ? best->family : WebRtcAfUnspec, best ? best->address.ip6 : WebRtcIn6Addr{}))
                throw std::invalid_argument(badAddress);
            return true;
        }
    }
    if (!writeScope.Write(source->family, source->address.ip6))
        throw std::invalid_argument(badAddress);
    return true;
}

WebRtcNetwork* APS5_VABI _ZNK3rtc18NetworkManagerBase21GetNetworkFromAddressERKNS_9IPAddressE_nid_postfix(
    const WebRtcNetworkManagerBase* manager, const WebRtcIpAddress* ip) {
    const auto checked = ReadManager(manager, "NetworkManagerBase::GetNetworkFromAddress");
    const auto ipCopy = ReadIp(ip, "NetworkManagerBase::GetNetworkFromAddress requires an address");
    const auto match = NetworkFromAddress(checked, ipCopy, "NetworkManagerBase::GetNetworkFromAddress");
    return match ? match->guest : nullptr;
}


void* APS5_VABI _ZNK3rtc14NetworkManager16GetMdnsResponderEv_nid_postfix(const void*) {
    return nullptr;
}

void* APS5_VABI _ZThn8_NK3rtc14NetworkManager16GetMdnsResponderEv_nid_postfix(const void*) {
    return nullptr;
}

}
