#include "prx/libScePosixForWebKit/include/Api.hpp"
#include "prx/libSceNet/include/Net.hpp"
#include "common/DnsOverride.hpp"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#endif
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libc/include/HostErrno.hpp"
#include "prx/libkernel/Socket/include/SocketError.hpp"
#include <cstdint>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <stdexcept>
#include <cerrno>
#include <climits>
#include <new>
#include <string>
#include <type_traits>
#include <vector>
#include <limits>
#include <charconv>
#include <mutex>
#include "GuestResolver.hpp"

namespace {
struct SavedErrno {
    int value = errno;
    ~SavedErrno() { errno = value; }
};

bool CopyResolverString(const char* source, std::string& destination) {
    const SavedErrno savedErrno;
    const int error = CopyGuestString_nid_no_patch(source, 1024, destination);
    if (error == 12) throw std::bad_alloc();
    return error == 0;
}

template<typename TValue>
void WriteResolverValue(TValue* destination, TValue value) {
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value))) APS5_INVALID_ARG_EX;
}

struct HostLookup {
    GuestResolver::HostEntry entry{};
    std::string name;
    std::vector<std::string> aliasNames;
    std::vector<char*> aliases;
    std::vector<std::string> addressBytes;
    std::vector<char*> addresses;
};

struct ServiceRecord {
    const char* name;
    std::uint16_t port;
    const char* protocol;
    std::array<const char*, 2> aliases;
};

constexpr ServiceRecord Services[]{
    {"ftp-data", 20, "tcp", {}}, {"ftp-data", 20, "udp", {}}, {"ftp-data", 20, "sctp", {}},
    {"ftp", 21, "tcp", {}}, {"ftp", 21, "udp", {}}, {"ftp", 21, "sctp", {}},
    {"ssh", 22, "tcp", {}}, {"ssh", 22, "udp", {}}, {"ssh", 22, "sctp", {}},
    {"telnet", 23, "tcp", {}}, {"telnet", 23, "udp", {}},
    {"smtp", 25, "tcp", {"mail"}}, {"smtp", 25, "udp", {"mail"}},
    {"domain", 53, "tcp", {}}, {"domain", 53, "udp", {}},
    {"tftp", 69, "tcp", {}}, {"tftp", 69, "udp", {}},
    {"http", 80, "tcp", {"www", "www-http"}}, {"http", 80, "udp", {"www", "www-http"}},
    {"http", 80, "sctp", {"www", "www-http"}},
    {"pop3", 110, "tcp", {}}, {"pop3", 110, "udp", {}},
    {"ntp", 123, "tcp", {}}, {"ntp", 123, "udp", {}},
    {"imap", 143, "tcp", {"imap2", "imap4"}}, {"imap", 143, "udp", {"imap2", "imap4"}},
    {"https", 443, "tcp", {}}, {"https", 443, "udp", {}}, {"https", 443, "sctp", {}},
    {"rtsp", 554, "tcp", {}}, {"rtsp", 554, "udp", {}},
    {"submission", 587, "tcp", {}}, {"submission", 587, "udp", {}},
    {"imaps", 993, "tcp", {}}, {"imaps", 993, "udp", {}},
    {"pop3s", 995, "tcp", {"spop3"}}, {"pop3s", 995, "udp", {"spop3"}},
};

constexpr std::size_t MaxDomainNameSize = 1025;
constexpr std::size_t HostEntryAlignment = 8;
constexpr std::size_t NameInfoAddressCapacity = 520;
constexpr std::size_t NameInfoHostCapacity = 1025;
constexpr std::size_t ServiceNameSize = 11;
constexpr std::size_t ServiceAliasSize = 9;
constexpr std::size_t ServiceProtocolSize = 5;
constexpr std::size_t ServiceAliasCount = std::tuple_size_v<decltype(ServiceRecord::aliases)>;

template<typename TSelect>
constexpr std::size_t LongestServiceText(TSelect select) {
    std::size_t longest = 0;
    for (const auto& service : Services)
        for (const char* text : select(service))
            if (text) longest = std::max(longest, std::char_traits<char>::length(text));
    return longest;
}

static_assert(ServiceNameSize == LongestServiceText([](const ServiceRecord& record) { return std::array{record.name}; }) + 1);
static_assert(ServiceAliasSize == LongestServiceText([](const ServiceRecord& record) { return record.aliases; }) + 1);
static_assert(ServiceProtocolSize == LongestServiceText([](const ServiceRecord& record) { return std::array{record.protocol}; }) + 1);

struct ServiceLookup {
    GuestResolver::ServiceEntry entry;
    std::array<char, ServiceNameSize> name;
    std::array<char, ServiceProtocolSize> protocol;
    std::array<std::array<char, ServiceAliasSize>, ServiceAliasCount> aliasNames;
    std::array<char*, ServiceAliasCount + 1> aliases;
};
static_assert(std::is_trivially_destructible_v<ServiceLookup>);

template<std::size_t Size>
char* CopyServiceText(std::array<char, Size>& target, const char* text) {
    std::memcpy(target.data(), text, std::strlen(text) + 1);
    return target.data();
}

bool NumericAddress(const char* name, std::array<unsigned char, 4>& address) {
    std::array<unsigned char, 3> parts{};
    std::size_t count = 0;
    std::uint64_t value;
    bool digit;
    for (;;) {
        if (*name < '0' || *name > '9') return false;
        value = 0;
        int base = 10;
        digit = false;
        if (*name == '0') {
            ++name;
            if (*name == 'x' || *name == 'X') { base = 16; ++name; }
            else { base = 8; digit = true; }
        }
        for (;;) {
            const int next = *name >= '0' && *name <= '9' ? *name - '0' :
                *name >= 'a' && *name <= 'f' ? *name - 'a' + 10 :
                *name >= 'A' && *name <= 'F' ? *name - 'A' + 10 : -1;
            if (next < 0 || next >= base) break;
            value = value * base + next;
            digit = true;
            ++name;
        }
        if (*name != '.') break;
        if (count == parts.size() || value > 255) return false;
        parts[count++] = static_cast<unsigned char>(value);
        ++name;
    }
    if (!digit) return false;
    if (*name != '\0' && *name != ' ' && *name != '\t' && *name != '\n' &&
        *name != '\r' && *name != '\f' && *name != '\v') return false;
    if (count && value >= (std::uint64_t{1} << (8 * (4 - count)))) return false;
    auto result = static_cast<std::uint32_t>(value);
    for (std::size_t i = 0; i < count; ++i)
        result |= static_cast<std::uint32_t>(parts[i]) << (24 - 8 * i);
    for (std::size_t i = 0; i < address.size(); ++i)
        address[i] = static_cast<unsigned char>(result >> (24 - 8 * i));
    return true;
}

bool Ready() {
#ifdef _WIN32
    static const int status = [] { WSADATA data{}; return WSAStartup(MAKEWORD(2, 2), &data); }();
    return status == 0;
#else
    return true;
#endif
}

bool NumericService(const char* text, std::uint32_t& port) {
    while (*text == ' ' || *text == '\t' || *text == '\n' || *text == '\r' || *text == '\f' || *text == '\v') ++text;
    const bool negative = *text == '-';
    if (*text == '+' || negative) ++text;
    if (*text < '0' || *text > '9') return false;
    std::uint64_t value = 0;
    for (; *text >= '0' && *text <= '9'; ++text) {
        const auto digit = static_cast<unsigned>(*text - '0');
        if (value > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) return false;
        value = value * 10 + digit;
    }
    if (*text != 0) return false;
    if (negative) value = std::uint64_t{0} - value;
    if (value > std::numeric_limits<std::uint32_t>::max()) return false;
    port = static_cast<std::uint32_t>(value);
    return true;
}

bool NamedServicePort(const char* name, int protocol, std::uint16_t& port) {
    const SavedErrno savedErrno;
    const char* transport = nullptr;
    switch (protocol) {
        case IPPROTO_TCP: transport = "tcp"; break;
        case IPPROTO_UDP: transport = "udp"; break;
        case 132: transport = "sctp"; break;
        case 136: transport = "udplite"; break;
    }
#if defined(__linux__)
    servent entry{};
    servent* found = nullptr;
    std::vector<char> storage(1024);
    for (;;) {
        const auto error = ::getservbyname_r(name, transport, &entry, storage.data(), storage.size(), &found);
        if (error != ERANGE) {
            if (error != 0 || !found) return false;
            port = ntohs(static_cast<std::uint16_t>(found->s_port));
            return true;
        }
        if (storage.size() > storage.max_size() / 2) throw std::bad_alloc();
        storage.resize(storage.size() * 2);
    }
#else
    static std::mutex serviceLock;
    const std::lock_guard lock(serviceLock);
    const auto* entry = ::getservbyname(name, transport);
    if (!entry) return false;
    port = ntohs(static_cast<std::uint16_t>(entry->s_port));
    return true;
#endif
}

#ifndef _WIN32
void SetGuestSystemError(int hostError) {
    const int guestError = GuestErrnoFromHost_nid_no_patch(hostError);
    errno = guestError == GuestSockets::GuestErrorIo ? GuestSockets::GuestErrorFromHost(hostError) : guestError;
}
#endif

int GuestError(int error) {
    if (error == 0) return 0;
    if (error == EAI_AGAIN) return 2;
    if (error == EAI_BADFLAGS) return 3;
    if (error == EAI_FAMILY) return 5;
    if (error == EAI_MEMORY) return 6;
    if (error == EAI_NONAME || error == EAI_NODATA) return 8;
    if (error == EAI_SERVICE) return 9;
    if (error == EAI_SOCKTYPE) return 10;
#ifdef _WIN32
    if (error == WSAEFAULT) return 14;
#else
    if (error == EAI_SYSTEM) {
        SetGuestSystemError(errno);
        return 11;
    }
    if (error == EAI_OVERFLOW) return 14;
    if (error == EAI_ADDRFAMILY) return 8;
#endif
    return 4;
}

template<typename TLookupTag>
GuestResolver::HostEntry* StoreHost(const hostent* native, bool numeric) {
    auto& lookup = HostThreadLocal<HostLookup, TLookupTag>();
    lookup.name.assign(native->h_name, numeric ? strnlen(native->h_name, MaxDomainNameSize) : std::strlen(native->h_name));
    lookup.aliasNames.clear();
    lookup.aliases.clear();
    lookup.addressBytes.clear();
    lookup.addresses.clear();
    for (auto** alias = native->h_aliases; *alias; ++alias) lookup.aliasNames.emplace_back(*alias);
    for (auto& alias : lookup.aliasNames) lookup.aliases.push_back(alias.data());
    lookup.aliases.push_back(nullptr);
    for (auto** address = native->h_addr_list; *address; ++address)
        lookup.addressBytes.emplace_back(*address, native->h_length);
    for (auto& address : lookup.addressBytes) lookup.addresses.push_back(address.data());
    lookup.addresses.push_back(nullptr);
    lookup.entry = {lookup.name.data(), lookup.aliases.data(), native->h_addrtype == AF_INET6 ? 28 : 2,
        native->h_length, lookup.addresses.data()};
    if (numeric) *sceNetErrnoLoc() = 0;
    return &lookup.entry;
}

template<typename TLookupTag>
GuestResolver::HostEntry* ResolveHost(const char* name) {
    if (!name || !Ready()) { *sceNetErrnoLoc() = 3; return nullptr; }
    try {
        std::string nameCopy;
        if (!CopyResolverString(name, nameCopy)) APS5_INVALID_ARG_EX;
        const char* localName = nameCopy.c_str();
        std::array<unsigned char, 4> numericAddress{};
        char* numericAliases[]{nullptr};
        char* numericAddresses[]{reinterpret_cast<char*>(numericAddress.data()), nullptr};
        hostent nativeEntry{const_cast<char*>(localName), numericAliases, AF_INET, 4, numericAddresses};
        hostent* native = &nativeEntry;
        bool numeric = NumericAddress(localName, numericAddress);
        if (!numeric && DnsOverride::LookupOverride(localName, numericAddress)) numeric = true;
#ifdef _WIN32
        if (!numeric) native = ::gethostbyname(localName);
        if (!native) {
            const auto error = WSAGetLastError();
            *sceNetErrnoLoc() = error == WSAHOST_NOT_FOUND ? 1 : error == WSATRY_AGAIN ? 2 : error == WSANO_DATA ? 4 : 3;
            return nullptr;
        }
#else
        std::vector<char> buffer;
        int hostError = 0;
        int error = 0;
        if (!numeric) {
#ifdef __APPLE__
            native = ::gethostbyname(localName);
            if (native == nullptr) {
                hostError = h_errno;
                error = hostError == TRY_AGAIN ? EAGAIN : 0;
            }
#else
            buffer.resize(1024);
            while ((error = ::gethostbyname_r(localName, &nativeEntry, buffer.data(), buffer.size(), &native, &hostError)) == ERANGE)
                buffer.resize(buffer.size() * 2);
#endif
        }
        if (error != 0 || !native) {
            *sceNetErrnoLoc() = hostError != 0 ? hostError : 3;
            if (hostError == -1) SetGuestSystemError(error ? error : errno);
            return nullptr;
        }
#endif
        return StoreHost<TLookupTag>(native, numeric);
    } catch (const std::bad_alloc&) {
        *sceNetErrnoLoc() = -1;
        errno = ENOMEM;
        return nullptr;
    }
}

template<typename TLookupTag>
GuestResolver::HostEntry* ResolveAddress(const void* guestAddress, std::uint32_t length, int family) {
    if (family != 2 && family != 28) {
        errno = 47;
        *sceNetErrnoLoc() = -1;
        return nullptr;
    }
    if (length != (family == 2 ? 4u : 16u)) {
        errno = 22;
        *sceNetErrnoLoc() = -1;
        return nullptr;
    }
    if (!Ready()) {
        *sceNetErrnoLoc() = 3;
        return nullptr;
    }
    if (!guestAddress) APS5_INVALID_ARG_EX;
    std::array<unsigned char, 16> address{};
    if (!GuestCopyIn_nid_no_patch(address.data(), guestAddress, length)) APS5_INVALID_ARG_EX;
    int nativeFamily = family == 2 ? AF_INET : AF_INET6;
    const unsigned char* nativeAddress = address.data();
    if (family == 28) {
        if (address[0] == 0xfe && (address[1] & 0xc0) == 0x80) {
            *sceNetErrnoLoc() = 1;
            return nullptr;
        }
        const bool zeroPrefix = std::all_of(address.begin(), address.begin() + 10,
            [](unsigned char byte) { return byte == 0; });
        const bool mapped = zeroPrefix && address[10] == 0xff && address[11] == 0xff;
        const bool compatible = zeroPrefix && address[10] == 0 && address[11] == 0 &&
            (address[12] || address[13] || address[14] || address[15] > 1);
        if (mapped || compatible) {
            nativeFamily = AF_INET;
            nativeAddress = address.data() + 12;
            length = 4;
        }
    }
    try {
        hostent nativeEntry{};
        hostent* native = nullptr;
#ifdef _WIN32
        native = ::gethostbyaddr(reinterpret_cast<const char*>(nativeAddress), static_cast<int>(length), nativeFamily);
        if (!native) {
            const auto error = WSAGetLastError();
            *sceNetErrnoLoc() = error == WSAHOST_NOT_FOUND ? 1 : error == WSATRY_AGAIN ? 2 : error == WSANO_DATA ? 4 : 3;
            return nullptr;
        }
#else
        int hostError = 0;
        int error = 0;
#ifdef __APPLE__
        native = ::gethostbyaddr(reinterpret_cast<const char*>(nativeAddress), length, nativeFamily);
        if (!native) {
            hostError = h_errno;
            error = hostError == TRY_AGAIN ? EAGAIN : 0;
        }
#else
        std::vector<char> buffer(1024);
        while ((error = ::gethostbyaddr_r(nativeAddress, length, nativeFamily, &nativeEntry,
            buffer.data(), buffer.size(), &native, &hostError)) == ERANGE)
            buffer.resize(buffer.size() * 2);
#endif
        if (error != 0 || !native) {
            *sceNetErrnoLoc() = hostError != 0 ? hostError : 3;
            if (hostError == -1) SetGuestSystemError(error ? error : errno);
            return nullptr;
        }
#endif
        return StoreHost<TLookupTag>(native, false);
    } catch (const std::bad_alloc&) {
        *sceNetErrnoLoc() = -1;
        errno = ENOMEM;
        return nullptr;
    }
}

bool CopyHostEntry(const GuestResolver::HostEntry& source, GuestResolver::HostEntry* entry, char* buffer, std::size_t length) {
    std::size_t addressCount = 0;
    while (source.addresses[addressCount]) ++addressCount;
    std::size_t aliasCount = 0;
    std::size_t aliasBytes = 0;
    for (; source.aliases[aliasCount]; ++aliasCount) aliasBytes += std::strlen(source.aliases[aliasCount]) + 1;
    const std::size_t nameBytes = std::strlen(source.name) + 1;
    const std::size_t padding = (HostEntryAlignment - reinterpret_cast<std::uintptr_t>(buffer) % HostEntryAlignment) % HostEntryAlignment;
    const std::size_t pointers = (addressCount + aliasCount + 2) * sizeof(char*);
    const std::size_t addressBytes = addressCount * static_cast<std::size_t>(source.length);
    if (padding + pointers + addressBytes + nameBytes + aliasBytes > length) return false;
    if (!buffer || !entry) APS5_INVALID_ARG_EX;
    const SavedErrno savedErrno;
    const auto bytes = pointers + addressBytes + nameBytes + aliasBytes;
    const auto address = reinterpret_cast<std::uintptr_t>(buffer);
    if (bytes + padding > std::numeric_limits<std::uintptr_t>::max() - address) APS5_INVALID_ARG_EX;
    char* const base = reinterpret_cast<char*>(address + padding);
    std::array<unsigned char, 512> stackOutput;
    std::vector<unsigned char> heapOutput;
    unsigned char* const outBuf = bytes <= stackOutput.size()
        ? stackOutput.data()
        : (heapOutput.resize(bytes), heapOutput.data());
    std::size_t pointer = 0;
    std::size_t text = pointers;
    const auto copy = [&](const void* data, std::size_t size) {
        char* start = base + text;
        std::memcpy(outBuf + text, data, size);
        text += size;
        return start;
    };
    const auto appendPointer = [&](char* value) {
        std::memcpy(outBuf + pointer, &value, sizeof(value));
        pointer += sizeof(value);
    };
    GuestResolver::HostEntry converted{};
    converted.family = source.family;
    converted.length = source.length;
    converted.addresses = reinterpret_cast<char**>(base);
    for (std::size_t i = 0; i < addressCount; ++i) appendPointer(copy(source.addresses[i], source.length));
    appendPointer(nullptr);
    converted.name = copy(source.name, nameBytes);
    converted.aliases = reinterpret_cast<char**>(base + pointer);
    for (std::size_t i = 0; i < aliasCount; ++i)
        appendPointer(copy(source.aliases[i], std::strlen(source.aliases[i]) + 1));
    appendPointer(nullptr);
    const GuestArena::HostWrite bufferAccess(base, bytes);
    const GuestArena::HostWrite entryAccess(entry, sizeof(converted));
    if (!bufferAccess.Open() || !entryAccess.Open() ||
        !GuestWritable_nid_no_patch(base, bytes) || !GuestWritable_nid_no_patch(entry, sizeof(converted))) APS5_INVALID_ARG_EX;
    if (!GuestCopyOut_nid_no_patch(base, outBuf, bytes) ||
        !GuestCopyOut_nid_no_patch(entry, &converted, sizeof(converted))) APS5_INVALID_ARG_EX;
    return true;
}

/*
 * Copyright (C) 1995, 1996, 1997, and 1998 WIDE Project.
 * Copyright (c) 2000 Ben Harris.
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
/* Adapted from FreeBSD 11.4 lib/libc/net/getnameinfo.c (hexname, getnameinfo_link, getnameinfo_un): https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/net/getnameinfo.c */
[[noreturn]] void NullHostName() {
    throw std::invalid_argument("getnameinfo: null host buffer for a link-level address");
}

bool FormatOverflows(char* out, std::size_t size) {
    if (size == 0 || size - 1 <= static_cast<std::size_t>(INT_MAX)) return false;
    *out = '\0';
    errno = 84;
    return true;
}

std::size_t NameInfoWriteCapacity(std::size_t hostLength) {
    return hostLength > NameInfoHostCapacity ? NameInfoHostCapacity : hostLength;
}

bool CopyNameInfoGuest(void* destination, const void* source, std::size_t bytes) {
    const SavedErrno savedErrno;
    return GuestCopyIn_nid_no_patch(destination, source, bytes);
}

void StoreNameInfoGuest(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return;
    if (!GuestWritable_nid_no_patch(destination, bytes)) GuestFault_nid_no_patch("getnameinfo_nid_postfix");
    const SavedErrno savedErrno;
    if (!GuestCopyOut_nid_no_patch(destination, source, bytes)) GuestFault_nid_no_patch("getnameinfo_nid_postfix");
}

int HexName(const unsigned char* bytes, std::size_t size, char* host, std::size_t hostLength) {
    if (!host) NullHostName();
    char* out = host;
    *out = '\0';
    std::size_t remaining = NameInfoWriteCapacity(hostLength);
    for (std::size_t index = 0; index < size; ++index) {
        if (FormatOverflows(out, hostLength)) {
            *host = '\0';
            return 6;
        }
        const int written = std::snprintf(out, remaining, "%s%02x", index ? ":" : "", bytes[index]);
        if (written < 0 || remaining == 0 || static_cast<std::size_t>(written) >= remaining ||
            static_cast<std::size_t>(written) >= hostLength) {
            *host = '\0';
            return 6;
        }
        out += written;
        remaining -= static_cast<std::size_t>(written);
        hostLength -= static_cast<std::size_t>(written);
    }
    return 0;
}

int LinkName(const unsigned char* address, char* host, std::size_t hostLength) {
    std::uint16_t index;
    std::memcpy(&index, address + 2, sizeof(index));
    const unsigned type = address[4], nameLength = address[5], addressLength = address[6], selectorLength = address[7];
    const unsigned char* data = address + 8;
    if (!nameLength && !addressLength && !selectorLength) {
        if (!host) NullHostName();
        if (FormatOverflows(host, hostLength)) return 6;
        const int written = std::snprintf(host, NameInfoWriteCapacity(hostLength), "link#%d", index);
        if (static_cast<std::size_t>(written) >= hostLength) {
            *host = '\0';
            return 6;
        }
        return 0;
    }
    if (nameLength && !addressLength) {
        if (!host) NullHostName();
        if (nameLength >= hostLength) {
            *host = '\0';
            return 6;
        }
        std::memcpy(host, data, nameLength);
        host[nameLength] = '\0';
        return 0;
    }
    if (type == 0x90) {
        if (addressLength < 8) return 5;
        return HexName(data + nameLength, 8, host, hostLength);
    }
    return HexName(data + nameLength, addressLength, host, hostLength);
}

int LocalName(const unsigned char* address, char* host, std::size_t hostLength) {
    if (!host || !hostLength) return 0;
    const auto pathLength = static_cast<std::size_t>(static_cast<int>(address[0]) - 2);
    if (pathLength + 1 > hostLength) {
        *host = '\0';
        return 6;
    }
    if (const auto size = pathLength + 1) {
        const auto* path = reinterpret_cast<const char*>(address + 2);
        const auto copied = static_cast<std::size_t>(std::find(path, path + size - 1, '\0') - path);
        std::memcpy(host, path, copied);
        host[copied] = '\0';
    }
    return 0;
}
}

extern "C" {
GuestResolver::HostEntry* APS5_VABI gethostbyname_nid_postfix(const char* name) {
    struct LookupTag {};
    return ResolveHost<LookupTag>(name);
}

GuestResolver::HostEntry* APS5_VABI gethostbyaddr_nid_postfix(const void* address, std::uint32_t length, int family) {
    struct LookupTag {};
    return ResolveAddress<LookupTag>(address, length, family);
}

int APS5_VABI scePosixForWebKit_gethostbyname_r(const char* name, GuestResolver::HostEntry* entry, char* buffer,
    std::size_t length, GuestResolver::HostEntry** result, int* hostError) {
    if (!name || !result) APS5_INVALID_ARG_EX;
    WriteResolverValue(result, static_cast<GuestResolver::HostEntry*>(nullptr));
    struct LookupTag {};
    const auto* source = ResolveHost<LookupTag>(name);
    if (source && CopyHostEntry(*source, entry, buffer, length)) {
        WriteResolverValue(result, entry);
        return 0;
    }
    if (!hostError) APS5_INVALID_ARG_EX;
    if (source) {
        *sceNetErrnoLoc() = -1;
        errno = ERANGE;
    }
    const auto error = *sceNetErrnoLoc();
    WriteResolverValue(hostError, error);
    return error == -1 && errno != 0 ? errno : -1;
}

APS5_EXPORT("dt8ermYp-Wc", scePosixForWebKit_gethostbyname_r);

GuestResolver::ServiceEntry* APS5_VABI getservbyname_nid_postfix(const char* guestName, const char* guestProtocol) {
    if (!guestName) return nullptr;
    std::string nameText;
    std::string protocolText;
    if (CopyGuestString_nid_no_patch(guestName, 64, nameText) != 0) return nullptr;
    if (guestProtocol && CopyGuestString_nid_no_patch(guestProtocol, 64, protocolText) != 0) return nullptr;
    const char* const name = nameText.c_str();
    const char* const protocol = guestProtocol ? protocolText.c_str() : nullptr;
    for (const auto& service : Services) {
        if (protocol && std::strcmp(protocol, service.protocol) != 0) continue;
        bool named = service.name[0] == name[0] && std::strcmp(name, service.name) == 0;
        if (!named) {
            for (const char* alias : service.aliases) {
                if (alias && alias[0] == name[0] && std::strcmp(name, alias) == 0) {
                    named = true;
                    break;
                }
            }
        }
        if (!named) continue;
        static thread_local ServiceLookup lookup;
        std::size_t count = 0;
        for (const char* alias : service.aliases) {
            if (!alias) continue;
            lookup.aliases[count] = CopyServiceText(lookup.aliasNames[count], alias);
            ++count;
        }
        lookup.aliases[count] = nullptr;
        lookup.entry = {CopyServiceText(lookup.name, service.name), lookup.aliases.data(), htons(service.port),
            CopyServiceText(lookup.protocol, service.protocol)};
        return &lookup.entry;
    }
    return nullptr;
}

void APS5_VABI freeaddrinfo_nid_postfix(GuestResolver::AddressInfo* first) {
    const SavedErrno savedErrno;
    while (first) {
        GuestResolver::AddressInfo entry{};
        if (!GuestCopyIn_nid_no_patch(&entry, first, sizeof(entry))) break;
        std::free(entry.canonicalName);
        std::free(entry.address);
        std::free(first);
        first = entry.next;
    }
}

int APS5_VABI getaddrinfo_nid_postfix(const char* node, const char* service,
    const GuestResolver::AddressInfo* guestHints, GuestResolver::AddressInfo** output) {
    if (!output) return 4;
    GuestResolver::AddressInfo* const none = nullptr;
    if (!GuestCopyOut_nid_no_patch(output, &none, sizeof(none))) return 4;
    if (!node && !service) return 8;
    GuestResolver::AddressInfo hintsCopy{};
    if (guestHints && !GuestCopyIn_nid_no_patch(&hintsCopy, guestHints, sizeof(hintsCopy))) return 4;
    const GuestResolver::AddressInfo* const hints = guestHints ? &hintsCopy : nullptr;
    addrinfo nativeHints{};
    const bool rawQuery = hints && hints->socketType == 3;
    if (hints) {
        if (hints->addressLength || hints->address || hints->canonicalName || hints->next) return 12;
        if ((hints->flags & ~0xd0f) != 0) return 3;
        if (hints->family != 0 && hints->family != 2 && hints->family != 28) return 5;
        if (hints->socketType != 0 && hints->socketType != 1 && hints->socketType != 2 && hints->socketType != 3) return 10;
        if (hints->protocol != 0 &&
            ((hints->socketType == 1 && hints->protocol != 6 && hints->protocol != 132) ||
             (hints->socketType == 2 && hints->protocol != 17 && hints->protocol != 136))) return 12;
        nativeHints.ai_family = hints->family == 28 ? AF_INET6 : hints->family == 2 ? AF_INET : AF_UNSPEC;
        nativeHints.ai_socktype = hints->socketType == 1 ? SOCK_STREAM : (hints->socketType == 2 || rawQuery) ? SOCK_DGRAM : 0;
        nativeHints.ai_protocol = rawQuery ? IPPROTO_UDP : hints->protocol;
        if (hints->flags & 1) nativeHints.ai_flags |= AI_PASSIVE;
        if (hints->flags & 2) nativeHints.ai_flags |= AI_CANONNAME;
        if (hints->flags & 4) nativeHints.ai_flags |= AI_NUMERICHOST;
        if (hints->flags & 8) nativeHints.ai_flags |= AI_NUMERICSERV;
        if (hints->flags & 0x100) nativeHints.ai_flags |= AI_ALL;
        if (hints->flags & 0x400) nativeHints.ai_flags |= AI_ADDRCONFIG;
        if (hints->flags & 0x800) nativeHints.ai_flags |= AI_V4MAPPED;
    }
    if (rawQuery && service) return 9;
    if (!Ready()) return 4;
    std::string nodeCopy;
    std::string serviceCopy;
    try {
        if ((node && !CopyResolverString(node, nodeCopy)) || (service && !CopyResolverString(service, serviceCopy))) return 4;
    } catch (const std::bad_alloc&) {
        return 6;
    }
    const char* localNode = node ? nodeCopy.c_str() : nullptr;
    const char* localService = service ? serviceCopy.c_str() : nullptr;
    std::uint32_t port = 0;
    const bool numericService = localService && NumericService(localService, port);
    if (numericService && port > std::numeric_limits<std::uint16_t>::max()) return 9;
    if (localService && !numericService && hints && (hints->flags & 8)) return 8;
    const char* numericName = nullptr;
    std::array<unsigned char, 4> v4{};
    std::array<char, INET6_ADDRSTRLEN> normalized{};
    const bool mapped = nativeHints.ai_family == AF_INET6 && (nativeHints.ai_flags & AI_V4MAPPED);
    const bool numericV4 = localNode && (nativeHints.ai_family != AF_INET6 || mapped) &&
        NumericAddress(localNode, v4) && (mapped || !std::strpbrk(localNode, " \t\n\r\f\v"));
    const bool invalidNumericHost = localNode && (nativeHints.ai_flags & AI_NUMERICHOST) && !numericV4 && !std::strchr(localNode, ':');
    if (numericV4) {
        if (nativeHints.ai_flags & AI_CANONNAME) numericName = localNode;
        std::snprintf(normalized.data(), normalized.size(), "%s%d.%d.%d.%d", mapped ? "::ffff:" : "", v4[0], v4[1], v4[2], v4[3]);
        localNode = normalized.data();
        nativeHints.ai_flags |= AI_NUMERICHOST;
        nativeHints.ai_flags &= ~(AI_ADDRCONFIG | AI_V4MAPPED | AI_ALL);
    } else if (localNode && hints && (hints->flags & 2)) {
        std::array<unsigned char, 16> v6{};
        const char* scope = std::strchr(localNode, '%');
        const std::size_t length = scope ? static_cast<std::size_t>(scope - localNode) : std::strlen(localNode);
        std::array<char, 64> address{};
        bool numericV6 = false;
        if (length < address.size()) {
            std::memcpy(address.data(), localNode, length);
            numericV6 = inet_pton(AF_INET6, address.data(), v6.data()) == 1;
        }
        if ((hints->flags & 4) || numericV6) numericName = localNode;
    }
    std::array<char, 16> overriddenNode{};
    const char* queryNode = localNode;
    bool overriddenFamilyMissing = false;
    if (localNode && !(hints && (hints->flags & 4))) {
        DnsOverride::Address overridden{};
        if (DnsOverride::LookupOverride(localNode, overridden)) {
            std::snprintf(overriddenNode.data(), overriddenNode.size(), "%u.%u.%u.%u",
                overridden[0], overridden[1], overridden[2], overridden[3]);
            queryNode = overriddenNode.data();
            numericName = localNode;
            overriddenFamilyMissing = nativeHints.ai_family == AF_INET6 && !mapped;
        }
    }
    std::array<addrinfo, 2> queries{nativeHints, nativeHints};
    std::size_t queryCount = 1;
    if (!nativeHints.ai_socktype && !nativeHints.ai_protocol) {
        queries[0].ai_socktype = SOCK_STREAM;
        queries[0].ai_protocol = IPPROTO_TCP;
        queries[1].ai_socktype = SOCK_DGRAM;
        queries[1].ai_protocol = IPPROTO_UDP;
        queryCount = 2;
    } else if (!rawQuery) {
        if (!queries[0].ai_socktype) {
            if (nativeHints.ai_protocol == IPPROTO_TCP) queries[0].ai_socktype = SOCK_STREAM;
            if (nativeHints.ai_protocol == IPPROTO_UDP) queries[0].ai_socktype = SOCK_DGRAM;
        }
        if (!queries[0].ai_protocol) {
            if (nativeHints.ai_socktype == SOCK_STREAM) queries[0].ai_protocol = IPPROTO_TCP;
            if (nativeHints.ai_socktype == SOCK_DGRAM) queries[0].ai_protocol = IPPROTO_UDP;
        }
    }
    GuestResolver::AddressInfo* first = nullptr;
    auto** tail = &first;
    int failure = 0;
    int lookupFailure = 0;
    for (std::size_t query = 0; query < queryCount; ++query) {
        std::array<char, 6> numericPort{};
        const char* nativeService = nullptr;
        if (localService) {
            auto resolvedPort = static_cast<std::uint16_t>(port);
            if (!numericService) {
                try {
                    if (!NamedServicePort(localService, queries[query].ai_protocol, resolvedPort)) {
                        lookupFailure = 9;
                        continue;
                    }
                } catch (const std::bad_alloc&) {
                    failure = 6;
                    break;
                }
            }
            const auto converted = std::to_chars(numericPort.data(), numericPort.data() + numericPort.size() - 1, resolvedPort);
            if (converted.ec != std::errc{}) APS5_INVALID_ARG_EX;
            *converted.ptr = 0;
            nativeService = numericPort.data();
            queries[query].ai_flags |= AI_NUMERICSERV;
        }
        if (invalidNumericHost || overriddenFamilyMissing) { failure = 8; break; }
        addrinfo* native = nullptr;
        const auto error = ::getaddrinfo(queryNode, nativeService, &queries[query], &native);
        if (error) {
            if (error == EAI_SERVICE) { lookupFailure = 9; continue; }
            failure = GuestError(error);
            break;
        }
        for (auto* item = native; item; item = item->ai_next) {
            if (item->ai_family != AF_INET && item->ai_family != AF_INET6) { failure = 5; break; }
            const int socketType = rawQuery ? 3 : item->ai_socktype == SOCK_STREAM ? 1 : item->ai_socktype == SOCK_DGRAM ? 2 : 0;
            if (!socketType) continue;
            auto* converted = static_cast<GuestResolver::AddressInfo*>(std::calloc(1, sizeof(GuestResolver::AddressInfo)));
            if (!converted) { failure = 6; break; }
            *tail = converted;
            tail = &converted->next;
            converted->flags = hints ? hints->flags : 0;
            converted->family = item->ai_family == AF_INET ? 2 : 28;
            converted->socketType = socketType;
            converted->protocol = rawQuery ? hints->protocol : item->ai_protocol;
            converted->addressLength = item->ai_family == AF_INET ? 16 : 28;
            auto* bytes = static_cast<unsigned char*>(std::calloc(1, converted->addressLength));
            converted->address = bytes;
            if (!bytes) { failure = 6; break; }
            bytes[0] = static_cast<unsigned char>(converted->addressLength);
            bytes[1] = static_cast<unsigned char>(converted->family);
            if (item->ai_family == AF_INET) {
                const auto* v4 = reinterpret_cast<const sockaddr_in*>(item->ai_addr);
                std::memcpy(bytes + 2, &v4->sin_port, 2);
                std::memcpy(bytes + 4, &v4->sin_addr, 4);
            } else {
                const auto* v6 = reinterpret_cast<const sockaddr_in6*>(item->ai_addr);
                std::memcpy(bytes + 2, &v6->sin6_port, 2);
                std::memcpy(bytes + 4, &v6->sin6_flowinfo, 4);
                std::memcpy(bytes + 8, &v6->sin6_addr, 16);
                std::memcpy(bytes + 24, &v6->sin6_scope_id, 4);
            }
            if (const char* canonical = numericName ? numericName : item->ai_canonname) {
                const auto size = std::strlen(canonical) + 1;
                converted->canonicalName = static_cast<char*>(std::malloc(size));
                if (!converted->canonicalName) { failure = 6; break; }
                std::memcpy(converted->canonicalName, canonical, size);
            }
        }
        ::freeaddrinfo(native);
        if (failure) break;
    }
    if (failure) { freeaddrinfo_nid_postfix(first); return failure; }
    if (!first) return lookupFailure ? lookupFailure : 4;
    if (!GuestCopyOut_nid_no_patch(output, &first, sizeof(first))) {
        freeaddrinfo_nid_postfix(first);
        return 4;
    }
    return 0;
}

int APS5_VABI getnameinfo_nid_postfix(const void* address, std::uint32_t length,
    char* host, std::size_t hostLength, char* service, std::size_t serviceLength, int flags) {
    if (!address) return 4;
    std::array<unsigned char, NameInfoAddressCapacity> addressBytes{};
    if (!CopyNameInfoGuest(addressBytes.data(), address, 2)) GuestFault_nid_no_patch(__func__);
    const auto* bytes = addressBytes.data();
    sockaddr_storage native{};
    socklen_t nativeLength;
    bool numericHost = (flags & 2) != 0;
    const auto publishHost = [&](const char* staged, std::size_t bytesWritten) {
        if (!host || bytesWritten == 0) return;
        StoreNameInfoGuest(host, staged, bytesWritten);
    };
    const auto finishLocalName = [&](int ( *format)(const unsigned char*, char*, std::size_t)) {
        if (service && serviceLength) {
            const char nul = 0;
            StoreNameInfoGuest(service, &nul, 1);
        }
        if (!host) return format(bytes, host, hostLength);
        const bool localNoWrite = format == LocalName && (!hostLength || bytes[0] == 1);
        if (localNoWrite) return format(bytes, host, hostLength);
        std::array<char, NameInfoHostCapacity> staged{};
        const std::size_t stagedBytes = hostLength == 0 ? 1 :
            (hostLength > NameInfoHostCapacity ? NameInfoHostCapacity : hostLength);
        if (hostLength != 0 && hostLength <= NameInfoHostCapacity &&
            !CopyNameInfoGuest(staged.data(), host, stagedBytes)) {
            GuestFault_nid_no_patch(__func__);
        }
        const int result = format(bytes, staged.data(), hostLength);
        if (result == 5) return result;
        if (hostLength == 0) {
            if (result != 0 || format == LinkName) publishHost(staged.data(), 1);
            return result;
        }
        if (hostLength <= NameInfoHostCapacity) {
            publishHost(staged.data(), stagedBytes);
            return result;
        }
        if (result == 6) publishHost(staged.data(), 1);
        else if (result == 0) publishHost(staged.data(), std::strlen(staged.data()) + 1);
        return result;
    };
    if (bytes[1] == 2) {
        if (length != 16) return 4;
        if (!CopyNameInfoGuest(addressBytes.data(), address, 16)) GuestFault_nid_no_patch(__func__);
        auto& v4 = reinterpret_cast<sockaddr_in&>(native);
        v4.sin_family = AF_INET;
        std::memcpy(&v4.sin_port, bytes + 2, 2);
        std::memcpy(&v4.sin_addr, bytes + 4, 4);
        const auto first = ntohl(v4.sin_addr.s_addr) >> 24;
        numericHost = numericHost || first == 0 || first >= 224;
        nativeLength = sizeof(v4);
    } else if (bytes[1] == 28) {
        if (length != 28) return 4;
        if (!CopyNameInfoGuest(addressBytes.data(), address, 28)) GuestFault_nid_no_patch(__func__);
        auto& v6 = reinterpret_cast<sockaddr_in6&>(native);
        v6.sin6_family = AF_INET6;
        std::memcpy(&v6.sin6_port, bytes + 2, 2);
        std::memcpy(&v6.sin6_flowinfo, bytes + 4, 4);
        std::memcpy(&v6.sin6_addr, bytes + 8, 16);
        std::memcpy(&v6.sin6_scope_id, bytes + 24, 4);
        const auto& ip = v6.sin6_addr;
        numericHost = numericHost || IN6_IS_ADDR_LINKLOCAL(&ip) || IN6_IS_ADDR_MULTICAST(&ip) ||
            (ip.s6_addr[0] == 0 && !IN6_IS_ADDR_LOOPBACK(&ip) && !IN6_IS_ADDR_V4MAPPED(&ip));
        nativeLength = sizeof(v6);
    } else if (bytes[1] == 1) {
        if (length > 106 || length <= 2) return 4;
        const std::size_t needed = bytes[0] < 2 ? 2 : bytes[0];
        if (!CopyNameInfoGuest(addressBytes.data(), address, needed)) GuestFault_nid_no_patch(__func__);
        return finishLocalName(LocalName);
    } else if (bytes[1] == 18) {
        if (length <= 8) return 4;
        if (!CopyNameInfoGuest(addressBytes.data(), address, 8)) GuestFault_nid_no_patch(__func__);
        const unsigned type = bytes[4], nameLength = bytes[5], addressLength = bytes[6], selectorLength = bytes[7];
        std::size_t needed = 8;
        if (nameLength && !addressLength) needed = 8 + nameLength;
        else if (nameLength || addressLength || selectorLength) {
            if (type == 0x90) {
                if (addressLength >= 8) needed = 8 + nameLength + 8;
            } else {
                needed = 8 + nameLength + addressLength;
            }
        }
        if (needed > 8 && !CopyNameInfoGuest(addressBytes.data(), address, needed)) GuestFault_nid_no_patch(__func__);
        return finishLocalName(LinkName);
    } else {
        return 5;
    }
    const bool wantHost = host && hostLength;
    const bool wantService = service && serviceLength;
    if (!wantHost && !wantService) return 0;
    if (!Ready()) return 4;
    int nativeFlags = 0;
    if (flags & 8) nativeFlags |= NI_NUMERICSERV;
    if (flags & 16) nativeFlags |= NI_DGRAM;
    char resolvedHost[NI_MAXHOST]{};
    char resolvedService[NI_MAXSERV]{};
    const auto resolve = [&](int hostFlags) {
        return ::getnameinfo(reinterpret_cast<const sockaddr*>(&native), nativeLength,
            wantHost ? resolvedHost : nullptr, wantHost ? sizeof(resolvedHost) : 0,
            wantService ? resolvedService : nullptr, wantService ? sizeof(resolvedService) : 0, nativeFlags | hostFlags);
    };
    const bool lookup = wantHost && !numericHost;
    bool numeric = !lookup;
    int error = resolve(lookup ? NI_NAMEREQD : NI_NUMERICHOST);
    if (error && lookup) {
        numeric = true;
        error = resolve(NI_NUMERICHOST);
    }
    if (error) return GuestError(error);
    if (wantHost && numeric && bytes[1] == 28 && !std::strchr(resolvedHost, '%')) {
        std::uint32_t scope = 0;
        std::memcpy(&scope, bytes + 24, sizeof(scope));
        const auto used = std::strlen(resolvedHost);
        if (scope != 0) std::snprintf(resolvedHost + used, sizeof(resolvedHost) - used, "%%%u", scope);
    }
    if (wantService) {
        const auto size = std::strlen(resolvedService) + 1;
        if (size > serviceLength) return 6;
        StoreNameInfoGuest(service, resolvedService, size);
    }
    if (!wantHost) return 0;
    if (numeric && (flags & 4)) return 8;
    const auto size = std::strlen(resolvedHost) + 1;
    if (size <= hostLength) {
        StoreNameInfoGuest(host, resolvedHost, size);
        return 0;
    }
    if (!numeric) return 6;
    if (bytes[1] == 2) {
        if (numericHost) return 6;
        errno = 28;
        return 11;
    }
    const auto addressSize = std::strcspn(resolvedHost, "%") + 1;
    if (addressSize < size && addressSize <= hostLength) {
        char truncated[NI_MAXHOST]{};
        std::memcpy(truncated, resolvedHost, addressSize - 1);
        truncated[addressSize - 1] = '\0';
        StoreNameInfoGuest(host, truncated, addressSize);
    }
    return 14;
}

const char* APS5_VABI gai_strerror_nid_postfix(int error) {
    static const char* messages[] = {
        "Success", "Address family for hostname not supported", "Temporary failure in name resolution",
        "Invalid value for ai_flags", "Non-recoverable failure in name resolution", "ai_family not supported",
        "Memory allocation failure", "No address associated with hostname", "hostname nor servname provided, or not known",
        "servname not supported for ai_socktype", "ai_socktype not supported", "System error returned in errno",
        "Invalid value for hints", "Resolved protocol is unknown", "Argument buffer overflow"
    };
    if (error < 0 || error >= static_cast<int>(sizeof(messages) / sizeof(messages[0])))
        return "Unknown error";
    return messages[error];
}
}
