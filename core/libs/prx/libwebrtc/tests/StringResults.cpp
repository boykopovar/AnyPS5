#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libwebrtc/include/NetworkManager.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestErrno.hpp"

#include <array>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

int allocations = 0;
int frees = 0;

void* APS5_VABI TestAllocate(std::size_t size) { ++allocations; return std::malloc(size); }
void APS5_VABI TestFree(void* pointer) { ++frees; std::free(pointer); }
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { ++allocations; return std::calloc(count, size); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { ++allocations; return std::malloc(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    ++allocations;
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc string result check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> void RequireFault(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        Require(std::string_view(error.what()).find("faults on") != std::string_view::npos, location);
        return;
    }
    Require(false, location);
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_READONLY, &oldProtect) != 0);
        Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base + pageSize, pageSize, PROT_READ) == 0);
        Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 3);
#endif
    }

    void WriteReadOnly(std::size_t offset, const void* data, std::size_t size) const {
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(ReadOnly(), pageSize, PAGE_READWRITE, &oldProtect) != 0);
        std::memcpy(ReadOnly() + offset, data, size);
        Require(VirtualProtect(ReadOnly(), pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        Require(mprotect(ReadOnly(), pageSize, PROT_READ | PROT_WRITE) == 0);
        std::memcpy(ReadOnly() + offset, data, size);
        Require(mprotect(ReadOnly(), pageSize, PROT_READ) == 0);
#endif
    }

    unsigned char* Writable() const { return base; }
    unsigned char* ReadOnly() const { return base + pageSize; }
    unsigned char* Guard() const { return base + pageSize * 2; }
};

void Release(WebRtcGuestString& string) {
    if (string.capacity > WebRtcGuestStringInlineCapacity)
        GuestStringStorage::Deallocate(string.pointer, string.capacity + 1);
    std::memset(&string, 0x5C, sizeof(string));
}

void RequireString(WebRtcGuestString& string, std::string_view text, std::size_t capacity, std::source_location location = std::source_location::current()) {
    Require(string.reserved == 0, location);
    Require(string.size == text.size(), location);
    Require(string.capacity == capacity, location);
    const char* data = WebRtcGuestStringData(string);
    Require(std::memcmp(data, text.data(), text.size()) == 0, location);
    Require(data[text.size()] == '\0', location);
    Release(string);
}

WebRtcGuestString Blank() {
    WebRtcGuestString string;
    std::memset(&string, 0xA5, sizeof(string));
    return string;
}

WebRtcIpAddress Address(std::int32_t family, std::initializer_list<std::uint8_t> bytes) {
    WebRtcIpAddress address;
    std::memset(&address, 0x5A, sizeof(address));
    address.vtable = &address;
    address.family = family;
    std::size_t index = 0;
    for (std::uint8_t byte : bytes)
        address.address.ip6.bytes[index++] = byte;
    return address;
}

WebRtcIpAddress V4(std::uint8_t a, std::uint8_t b, std::uint8_t c, std::uint8_t d) {
    return Address(WebRtcAfInet, {a, b, c, d});
}

WebRtcIpAddress V6(std::initializer_list<std::uint8_t> bytes) {
    WebRtcIpAddress address = Address(WebRtcAfInet6, {});
    std::memset(address.address.ip6.bytes, 0, sizeof(address.address.ip6.bytes));
    std::size_t index = 0;
    for (std::uint8_t byte : bytes)
        address.address.ip6.bytes[index++] = byte;
    return address;
}

void SetString(WebRtcGuestString& string, std::string_view text) {
    std::memset(&string, 0, sizeof(string));
    string.size = text.size();
    if (text.size() <= WebRtcGuestStringInlineCapacity) {
        string.capacity = WebRtcGuestStringInlineCapacity;
        std::memcpy(string.buffer, text.data(), text.size());
        return;
    }
    string.capacity = text.size() | 15;
    string.pointer = static_cast<char*>(GuestStringStorage::Allocate(string.capacity + 1));
    std::memcpy(string.pointer, text.data(), text.size());
    string.pointer[text.size()] = '\0';
}

WebRtcSocketAddress Socket(std::string_view hostname, const WebRtcIpAddress& ip, std::uint16_t port, bool literal) {
    WebRtcSocketAddress address;
    std::memset(&address, 0x3C, sizeof(address));
    SetString(address.hostname, hostname);
    address.ip = ip;
    address.port = port;
    address.scopeId = 0;
    address.literal = literal;
    return address;
}

std::string IpText(const WebRtcIpAddress& ip) {
    WebRtcGuestString result = Blank();
    Require(_ZNK3rtc9IPAddress8ToStringB8__sce_v2Ev_nid_postfix(&result, &ip) == &result);
    std::string text(WebRtcGuestStringData(result), result.size);
    Require(result.capacity == (text.size() <= 15 ? 15 : (text.size() | 15)));
    Release(result);
    return text;
}

std::string Sensitive(const WebRtcSocketAddress& address) {
    WebRtcGuestString result = Blank();
    Require(_ZNK3rtc13SocketAddress17ToSensitiveStringB8__sce_v2Ev_nid_postfix(&result, &address) == &result);
    std::string text(WebRtcGuestStringData(result), result.size);
    Require(result.capacity == (text.size() <= 15 ? 15 : (text.size() | 15)));
    Release(result);
    return text;
}

void TestStorageRepresentation() {
    WebRtcGuestString result = Blank();
    Require(_ZNK6webrtc16VideoFrameBuffer22storage_representationB8__sce_v2Ev_nid_postfix(&result, nullptr) == &result);
    RequireString(result, "?", 15);
    GuardedPages pages;
    RequireFault([&] { _ZNK6webrtc16VideoFrameBuffer22storage_representationB8__sce_v2Ev_nid_postfix(reinterpret_cast<WebRtcGuestString*>(pages.ReadOnly()), nullptr); });
    RequireFault([] { _ZNK6webrtc16VideoFrameBuffer22storage_representationB8__sce_v2Ev_nid_postfix(nullptr, nullptr); });
}

void TestMediaTypeToString() {
    const char* expected[] = {"audio", "video", "data", ""};
    for (std::int32_t type = 0; type < 4; ++type) {
        WebRtcGuestString result = Blank();
        Require(_ZN7cricket17MediaTypeToStringB8__sce_v2ENS_9MediaTypeE_nid_postfix(&result, type) == &result);
        RequireString(result, expected[type], 15);
    }
}

void TestIpAddressToString() {
    Require(IpText(V4(192, 168, 1, 10)) == "192.168.1.10");
    Require(IpText(V4(0, 0, 0, 0)) == "0.0.0.0");
    Require(IpText(V4(255, 255, 255, 255)) == "255.255.255.255");
    Require(IpText(V6({0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1})) == "2001:db8::1");
    Require(IpText(V6({0x20, 0x01, 0x0d, 0xb8, 0x85, 0xa3, 0x12, 0x34, 0x56, 0x78, 0x8a, 0x2e, 0x03, 0x70, 0x73, 0x34})) == "2001:db8:85a3:1234:5678:8a2e:370:7334");
    Require(IpText(V6({})) == "::");
    Require(IpText(V6({0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 1, 2, 3, 4})) == "::ffff:1.2.3.4");
    Require(IpText(Address(0, {1, 2, 3, 4})) == "");
    Require(IpText(Address(7, {1, 2, 3, 4})) == "");

    GuardedPages pages;
    auto* edge = reinterpret_cast<WebRtcIpAddress*>(pages.Guard() - offsetof(WebRtcIpAddress, address));
    WebRtcGuestString result = Blank();
    Require(_ZNK3rtc9IPAddress8ToStringB8__sce_v2Ev_nid_postfix(&result, edge) == &result);
    RequireString(result, "", 15);
    const std::int32_t family = WebRtcAfInet;
    pages.WriteReadOnly(pages.pageSize - offsetof(WebRtcIpAddress, address) + offsetof(WebRtcIpAddress, family), &family, sizeof(family));
    RequireFault([&] { _ZNK3rtc9IPAddress8ToStringB8__sce_v2Ev_nid_postfix(&result, edge); });
    RequireFault([&] { _ZNK3rtc9IPAddress8ToStringB8__sce_v2Ev_nid_postfix(&result, nullptr); });
    const WebRtcIpAddress ip = V4(10, 0, 0, 1);
    RequireFault([&] { _ZNK3rtc9IPAddress8ToStringB8__sce_v2Ev_nid_postfix(reinterpret_cast<WebRtcGuestString*>(pages.ReadOnly()), &ip); });
}

void TestSocketAddressToSensitiveString() {
    Require(Sensitive(Socket("example.com", V4(1, 2, 3, 4), 443, false)) == "example.com:443");
    Require(Sensitive(Socket("1.2.3.4", V4(1, 2, 3, 4), 80, true)) == "1.2.3.x:80");
    Require(Sensitive(Socket("", V4(10, 20, 30, 40), 65535, false)) == "10.20.30.x:65535");
    Require(Sensitive(Socket("", V6({0x20, 0x01, 0x0d, 0xb8, 0x85, 0xa3, 0x12, 0x34, 0, 0, 0, 0, 0, 0, 0, 1}), 5000, false)) == "[2001:db8:85a3:x:x:x:x:x]:5000");
    Require(Sensitive(Socket("", V6({}), 1, false)) == "[0:0:0:x:x:x:x:x]:1");
    Require(Sensitive(Socket("", Address(0, {}), 0, false)) == ":0");
    WebRtcSocketAddress named = Socket("a-host-name-longer-than-fifteen.example", V4(1, 2, 3, 4), 8080, false);
    Require(Sensitive(named) == "a-host-name-longer-than-fifteen.example:8080");
    Release(named.hostname);

    WebRtcSocketAddress embedded = Socket("ab", V4(1, 2, 3, 4), 7, false);
    embedded.hostname.buffer[1] = '\0';
    Require(Sensitive(embedded) == "a");

    const std::string longName(1100, 'h');
    WebRtcSocketAddress truncated = Socket(longName, V4(1, 2, 3, 4), 9, false);
    Require(Sensitive(truncated) == std::string(1023, 'h'));
    Release(truncated.hostname);
    const std::string nearName(1019, 'n');
    WebRtcSocketAddress partial = Socket(nearName, V4(1, 2, 3, 4), 12345, false);
    Require(Sensitive(partial) == nearName + ":123");
    Release(partial.hostname);

    GuardedPages pages;
    WebRtcSocketAddress unreadable = Socket("", V4(1, 2, 3, 4), 1, false);
    unreadable.hostname.size = 20;
    unreadable.hostname.capacity = 31;
    unreadable.hostname.pointer = reinterpret_cast<char*>(pages.Guard());
    RequireFault([&] { Sensitive(unreadable); });
    unreadable.literal = true;
    Require(Sensitive(unreadable) == "1.2.3.x:1");
    WebRtcSocketAddress malformed = Socket("abc", V4(1, 2, 3, 4), 1, false);
    malformed.hostname.size = 16;
    WebRtcGuestString result = Blank();
    try {
        _ZNK3rtc13SocketAddress17ToSensitiveStringB8__sce_v2Ev_nid_postfix(&result, &malformed);
        Require(false);
    } catch (const std::invalid_argument&) {
    }
    RequireFault([&] { _ZNK3rtc13SocketAddress17ToSensitiveStringB8__sce_v2Ev_nid_postfix(&result, reinterpret_cast<WebRtcSocketAddress*>(pages.Guard())); });
    const WebRtcSocketAddress valid = Socket("x", V4(1, 2, 3, 4), 1, false);
    RequireFault([&] { _ZNK3rtc13SocketAddress17ToSensitiveStringB8__sce_v2Ev_nid_postfix(reinterpret_cast<WebRtcGuestString*>(pages.ReadOnly()), &valid); });
}

std::string NetworkKey(std::string_view name, const WebRtcIpAddress& prefix, std::int32_t length, std::size_t capacity, std::source_location location = std::source_location::current()) {
    WebRtcGuestString result = Blank();
    Require(_ZN3rtc14MakeNetworkKeyENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEERKNS_9IPAddressEi_nid_postfix(&result, name.data(), name.size(), &prefix, length) == &result, location);
    std::string text(WebRtcGuestStringData(result), result.size);
    Require(result.capacity == capacity, location);
    Release(result);
    return text;
}

void TestMakeNetworkKey() {
    Require(NetworkKey("eth0", V4(192, 168, 1, 0), 24, 31) == "eth0%192.168.1.0/24");
    Require(NetworkKey("en1", V6({0x20, 0x01, 0x0d, 0xb8}), 64, 31) == "en1%2001:db8::/64");
    Require(NetworkKey("lo", Address(0, {}), -1, 15) == "lo%/-1");
    Require(NetworkKey("", V4(10, 0, 0, 0), 8, 15) == "%10.0.0.0/8");
    const std::string name(40, 'x');
    Require(NetworkKey(name, V4(10, 0, 0, 0), 8, 70) == name + "%10.0.0.0/8");
    const std::string embedded("a\0b", 3);
    Require(NetworkKey(embedded, V4(1, 2, 3, 4), 32, 15) == embedded + "%1.2.3.4/32");

    GuardedPages pages;
    WebRtcGuestString result = Blank();
    const WebRtcIpAddress ip = V4(1, 2, 3, 4);
    RequireFault([&] { _ZN3rtc14MakeNetworkKeyENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEERKNS_9IPAddressEi_nid_postfix(&result, reinterpret_cast<const char*>(pages.Guard()), 1, &ip, 1); });
    RequireFault([&] { _ZN3rtc14MakeNetworkKeyENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEERKNS_9IPAddressEi_nid_postfix(&result, nullptr, 1, &ip, 1); });
    Require(_ZN3rtc14MakeNetworkKeyENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEERKNS_9IPAddressEi_nid_postfix(&result, nullptr, 0, &ip, 1) == &result);
    RequireString(result, "%1.2.3.4/1", 15);
    RequireFault([&] { _ZN3rtc14MakeNetworkKeyENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEERKNS_9IPAddressEi_nid_postfix(&result, "a", 1, reinterpret_cast<WebRtcIpAddress*>(pages.Guard()), 1); });
    RequireFault([&] { _ZN3rtc14MakeNetworkKeyENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEERKNS_9IPAddressEi_nid_postfix(reinterpret_cast<WebRtcGuestString*>(pages.ReadOnly()), "a", 1, &ip, 1); });
}

WebRtcNetwork MakeNetwork(std::string_view description, const WebRtcIpAddress& prefix, std::int32_t prefixLength, std::int32_t type, std::int32_t underlyingType, std::uint16_t id) {
    WebRtcNetwork network;
    std::memset(&network, 0x6B, sizeof(network));
    SetString(network.description, description);
    network.prefix = prefix;
    network.prefixLength = prefixLength;
    network.type = type;
    network.underlyingTypeForVpn = underlyingType;
    network.id = id;
    return network;
}

std::string NetworkText(std::string_view description, const WebRtcIpAddress& prefix, std::int32_t prefixLength, std::int32_t type, std::int32_t underlyingType, std::uint16_t id, std::size_t capacity, std::source_location location = std::source_location::current()) {
    WebRtcNetwork network = MakeNetwork(description, prefix, prefixLength, type, underlyingType, id);
    WebRtcGuestString result = Blank();
    Require(_ZNK3rtc7Network8ToStringB8__sce_v2Ev_nid_postfix(&result, &network) == &result, location);
    std::string text(WebRtcGuestStringData(result), result.size);
    Require(result.capacity == capacity, location);
    Release(result);
    Release(network.description);
    return text;
}

void TestNetworkToString() {
    Require(NetworkText("Intel Ethernet adapter", V4(192, 168, 1, 0), 24, 1, 0, 3, 47) == "Net[Intel:192.168.1.x/24:Ethernet:id=3]");
    Require(NetworkText("utun2", V6({0xfd, 0x00, 0x12, 0x34, 0x56, 0x78}), 64, 8, 2, 7, 70) == "Net[utun2:fd00:1234:5678:x:x:x:x:x/64:VPN/Wifi:id=7]");
    Require(NetworkText("", Address(0, {}), 0, 32, 0, 65535, 31) == "Net[:/0:Wildcard:id=65535]");
    Require(NetworkText("eth0", V4(10, 0, 0, 0), 8, 3, 0, 1, 31) == "Net[eth0:10.0.0.x/8::id=1]");
    Require(NetworkText("tun0 vpn", V4(10, 8, 0, 0), 24, 8, 64 + 1, 2, 31) == "Net[tun0:10.8.0.x/24:VPN/:id=2]");
    Require(NetworkText(" lo", V4(127, 0, 0, 0), -1, 16, 8, 0, 47) == "Net[:127.0.0.x/-1:Loopback:id=0]");
    const std::string name(40, 'x');
    Require(NetworkText(name + " modem", V4(10, 1, 2, 0), 16, 512, 0, 9, 105) == "Net[" + name + ":10.1.2.x/16:Cellular5G:id=9]");
    Require(NetworkText("wwan", V4(1, 2, 3, 4), 32, 4, 0, 5, 47) == "Net[wwan:1.2.3.x/32:Cellular:id=5]");
    Require(NetworkText("wwan", V4(1, 2, 3, 4), 32, 64, 0, 5, 47) == "Net[wwan:1.2.3.x/32:Cellular2G:id=5]");
    Require(NetworkText("wwan", V4(1, 2, 3, 4), 32, 128, 0, 5, 47) == "Net[wwan:1.2.3.x/32:Cellular3G:id=5]");
    Require(NetworkText("wwan", V4(1, 2, 3, 4), 32, 256, 0, 5, 47) == "Net[wwan:1.2.3.x/32:Cellular4G:id=5]");
    Require(NetworkText("wlan", V4(1, 2, 3, 4), 32, 0, 0, 5, 47) == "Net[wlan:1.2.3.x/32:Unknown:id=5]");

    GuardedPages pages;
    WebRtcGuestString result = Blank();
    RequireFault([&] { _ZNK3rtc7Network8ToStringB8__sce_v2Ev_nid_postfix(&result, reinterpret_cast<WebRtcNetwork*>(pages.Guard())); });
    RequireFault([&] { _ZNK3rtc7Network8ToStringB8__sce_v2Ev_nid_postfix(&result, nullptr); });
    WebRtcNetwork network = MakeNetwork("eth0", V4(1, 2, 3, 4), 8, 1, 0, 1);
    RequireFault([&] { _ZNK3rtc7Network8ToStringB8__sce_v2Ev_nid_postfix(reinterpret_cast<WebRtcGuestString*>(pages.ReadOnly()), &network); });
    WebRtcNetwork unreadable = network;
    unreadable.description.size = 20;
    unreadable.description.capacity = 31;
    unreadable.description.pointer = reinterpret_cast<char*>(pages.Guard());
    RequireFault([&] { _ZNK3rtc7Network8ToStringB8__sce_v2Ev_nid_postfix(&result, &unreadable); });
    auto* tail = reinterpret_cast<WebRtcNetwork*>(pages.Guard() - offsetof(WebRtcNetwork, id));
    pages.WriteReadOnly(pages.pageSize - offsetof(WebRtcNetwork, id), &network, offsetof(WebRtcNetwork, id));
    RequireFault([&] { _ZNK3rtc7Network8ToStringB8__sce_v2Ev_nid_postfix(&result, tail); });
    Release(network.description);
}

std::string FullName(std::string_view name, std::size_t capacity, std::source_location location = std::source_location::current()) {
    WebRtcGuestString result = Blank();
    Require(_ZN6webrtc11field_trial12FindFullNameENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEE_nid_postfix(&result, name.data(), name.size()) == &result, location);
    std::string text(WebRtcGuestStringData(result), result.size);
    Require(result.capacity == capacity, location);
    Release(result);
    return text;
}

void TestFindFullName() {
    _ZN6webrtc11field_trial25InitFieldTrialsFromStringEPKc_nid_postfix(nullptr);
    Require(FullName("WebRTC-A", 15).empty());

    const char trials[] = "WebRTC-A/Enabled/WebRTC-B/Disabled-1234567890123/WebRTC-A/Second/";
    _ZN6webrtc11field_trial25InitFieldTrialsFromStringEPKc_nid_postfix(trials);
    Require(FullName("WebRTC-A", 15) == "Enabled");
    Require(FullName("WebRTC-B", 31) == "Disabled-1234567890123");
    Require(FullName("WebRTC-C", 15).empty());
    Require(FullName("WebRTC-", 15).empty());
    Require(FullName("", 15).empty());

    const char empty[] = "";
    _ZN6webrtc11field_trial25InitFieldTrialsFromStringEPKc_nid_postfix(empty);
    Require(FullName("WebRTC-A", 15).empty());

    const char broken[] = "A/1/B//C/3/";
    _ZN6webrtc11field_trial25InitFieldTrialsFromStringEPKc_nid_postfix(broken);
    Require(FullName("A", 15) == "1");
    Require(FullName("C", 15).empty());
    const char unterminated[] = "A/1/B";
    _ZN6webrtc11field_trial25InitFieldTrialsFromStringEPKc_nid_postfix(unterminated);
    Require(FullName("B", 15).empty());
    const char emptyName[] = "/x/A/B/";
    _ZN6webrtc11field_trial25InitFieldTrialsFromStringEPKc_nid_postfix(emptyName);
    Require(FullName("A", 15).empty());

    const std::string longValue(4200, 'v');
    const std::string spanning = "X/" + longValue + "/";
    _ZN6webrtc11field_trial25InitFieldTrialsFromStringEPKc_nid_postfix(spanning.c_str());
    Require(FullName("X", 4207) == longValue);

    GuardedPages pages;
    const char edgeTrials[] = "Q/1/";
    pages.WriteReadOnly(pages.pageSize - (sizeof(edgeTrials) - 1), edgeTrials, sizeof(edgeTrials) - 1);
    _ZN6webrtc11field_trial25InitFieldTrialsFromStringEPKc_nid_postfix(reinterpret_cast<const char*>(pages.Guard()) - (sizeof(edgeTrials) - 1));
    WebRtcGuestString result = Blank();
    RequireFault([&] { _ZN6webrtc11field_trial12FindFullNameENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEE_nid_postfix(&result, "Q", 1); });

    _ZN6webrtc11field_trial25InitFieldTrialsFromStringEPKc_nid_postfix(trials);
    const char* guard = reinterpret_cast<const char*>(pages.Guard());
    Require(_ZN6webrtc11field_trial12FindFullNameENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEE_nid_postfix(&result, guard, 3) == &result);
    RequireString(result, "", 15);
    RequireFault([&] { _ZN6webrtc11field_trial12FindFullNameENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEE_nid_postfix(&result, guard, 8); });
    RequireFault([&] { _ZN6webrtc11field_trial12FindFullNameENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEE_nid_postfix(reinterpret_cast<WebRtcGuestString*>(pages.ReadOnly()), "WebRTC-A", 8); });
    _ZN6webrtc11field_trial25InitFieldTrialsFromStringEPKc_nid_postfix(guard);
    RequireFault([&] { _ZN6webrtc11field_trial12FindFullNameENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEE_nid_postfix(&result, "A", 1); });
    _ZN6webrtc11field_trial25InitFieldTrialsFromStringEPKc_nid_postfix(nullptr);
}

WebRtcOptionalGuestString BlankOptional() {
    WebRtcOptionalGuestString optional;
    std::memset(&optional, 0xA5, sizeof(optional));
    return optional;
}

void RequireProfile(std::int32_t profile, std::int32_t level, std::string_view expected, std::source_location location = std::source_location::current()) {
    const WebRtcH264ProfileLevelId id{profile, level};
    WebRtcOptionalGuestString result = BlankOptional();
    Require(_ZN6webrtc26H264ProfileLevelIdToStringB8__sce_v2ERKNS_18H264ProfileLevelIdE_nid_postfix(&result, &id) == &result, location);
    Require(result.engaged, location);
    Require(reinterpret_cast<const unsigned char*>(&result)[41] == 0xA5, location);
    RequireString(result.value, expected, 15, location);
}

void RequireNoProfile(std::int32_t profile, std::int32_t level, std::source_location location = std::source_location::current()) {
    const WebRtcH264ProfileLevelId id{profile, level};
    WebRtcOptionalGuestString result = BlankOptional();
    Require(_ZN6webrtc26H264ProfileLevelIdToStringB8__sce_v2ERKNS_18H264ProfileLevelIdE_nid_postfix(&result, &id) == &result, location);
    const auto* bytes = reinterpret_cast<const unsigned char*>(&result);
    Require(!result.engaged && bytes[0] == 0 && bytes[1] == 0xA5 && bytes[39] == 0xA5 && bytes[41] == 0xA5, location);
}

void TestH264ProfileLevelIdToString() {
    RequireProfile(0, 0, "42f00b");
    RequireProfile(1, 0, "42100b");
    RequireProfile(2, 0, "4d100b");
    RequireNoProfile(3, 0);
    RequireNoProfile(4, 0);
    RequireNoProfile(5, 0);
    RequireProfile(0, 31, "42e01f");
    RequireProfile(1, 10, "42000a");
    RequireProfile(2, 51, "4d0033");
    RequireProfile(3, 40, "640c28");
    RequireProfile(4, 52, "640034");
    RequireProfile(5, 11, "f4000b");
    RequireProfile(4, 0x1234, "640012");
    RequireProfile(4, -1, "6400ff");
    RequireNoProfile(6, 31);
    RequireNoProfile(-1, 0);

    GuardedPages pages;
    WebRtcOptionalGuestString result = BlankOptional();
    RequireFault([&] { _ZN6webrtc26H264ProfileLevelIdToStringB8__sce_v2ERKNS_18H264ProfileLevelIdE_nid_postfix(&result, reinterpret_cast<WebRtcH264ProfileLevelId*>(pages.Guard())); });
    const WebRtcH264ProfileLevelId id{0, 31};
    RequireFault([&] { _ZN6webrtc26H264ProfileLevelIdToStringB8__sce_v2ERKNS_18H264ProfileLevelIdE_nid_postfix(reinterpret_cast<WebRtcOptionalGuestString*>(pages.ReadOnly()), &id); });
    RequireFault([&] { _ZN6webrtc26H264ProfileLevelIdToStringB8__sce_v2ERKNS_18H264ProfileLevelIdE_nid_postfix(nullptr, &id); });
}

void Unreachable() {
    *__error_nid_postfix() = 22;
    WebRtcGuestString result = Blank();
    _ZN7cricket17MediaTypeToStringB8__sce_v2ENS_9MediaTypeE_nid_postfix(&result, 4);
}

}

WebRtcCandidate MakeCandidate() {
    WebRtcCandidate candidate;
    std::memset(&candidate, 0x6B, sizeof(candidate));
    SetString(candidate.id, "abcdefgh");
    candidate.component = 1;
    SetString(candidate.protocol, "udp");
    SetString(candidate.relayProtocol, "");
    candidate.address = Socket("", V4(192, 168, 1, 23), 54321, false);
    candidate.priority = 4294967295u;
    SetString(candidate.username, "ufrag");
    SetString(candidate.password, "a-password-longer-than-fifteen");
    candidate.type = 1;
    SetString(candidate.networkName, "eth0");
    candidate.networkType = 1;
    candidate.underlyingTypeForVpn = 0;
    candidate.generation = 4000000000u;
    SetString(candidate.foundation, "1234");
    candidate.relatedAddress = Socket("", V6({0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 7}), 9, false);
    SetString(candidate.tcptype, "");
    SetString(candidate.transportName, "audio");
    candidate.networkId = 65535;
    candidate.networkCost = 900;
    SetString(candidate.url, "");
    return candidate;
}

std::string CandidateText(const WebRtcCandidate& candidate, bool sensitive, std::size_t capacity, std::source_location location = std::source_location::current()) {
    WebRtcGuestString result = Blank();
    Require(_ZNK7cricket9Candidate16ToStringInternalB8__sce_v2Eb_nid_postfix(&result, &candidate, sensitive) == &result, location);
    std::string text(WebRtcGuestStringData(result), result.size);
    Require(result.reserved == 0, location);
    Require(result.capacity == capacity, location);
    Require(WebRtcGuestStringData(result)[text.size()] == '\0', location);
    Release(result);
    return text;
}

void TestCandidateToStringInternal() {
    WebRtcCandidate candidate = MakeCandidate();
    Require(CandidateText(candidate, false, 157) ==
        "Cand[audio:1234:1:udp:4294967295:192.168.1.23:54321:srflx:[2001:db8::7]:9:ufrag:a-password-longer-than-fifteen:65535:900:4000000000]");
    Require(CandidateText(candidate, true, 157) ==
        "Cand[audio:1234:1:udp:4294967295:192.168.1.x:54321:srflx:[2001:db8:0:x:x:x:x:x]:9:ufrag:a-password-longer-than-fifteen:65535:900:4000000000]");

    WebRtcCandidate named = candidate;
    SetString(named.transportName, "");
    SetString(named.foundation, "");
    named.component = 2;
    SetString(named.protocol, "tcp");
    named.priority = 0;
    named.address = Socket("host.local", V4(1, 2, 3, 4), 3478, false);
    named.type = 3;
    named.relatedAddress = named.address;
    SetString(named.username, "");
    SetString(named.password, "");
    named.networkId = 0;
    named.networkCost = 0;
    named.generation = 0;
    Require(CandidateText(named, true, 70) == "Cand[::2:tcp:0:host.local:3478:relay:host.local:3478:::0:0:0]");
    named.type = 0;
    named.relatedAddress = Socket("", Address(0, {}), 0, false);
    Require(CandidateText(named, false, 47) == "Cand[::2:tcp:0:host.local:3478:host::0:::0:0:0]");
    named.type = 2;
    named.address = Socket("1.2.3.4", V4(1, 2, 3, 4), 1, true);
    Require(CandidateText(named, true, 47) == "Cand[::2:tcp:0:1.2.3.x:1:prflx::0:::0:0:0]");
    Require(CandidateText(named, false, 47) == "Cand[::2:tcp:0:1.2.3.4:1:prflx::0:::0:0:0]");

    WebRtcGuestString result = Blank();
    WebRtcCandidate badType = named;
    badType.type = 4;
    try {
        _ZNK7cricket9Candidate16ToStringInternalB8__sce_v2Eb_nid_postfix(&result, &badType, false);
        Require(false);
    } catch (const std::invalid_argument&) {
    }
    WebRtcCandidate malformed = named;
    malformed.username.size = 16;
    try {
        _ZNK7cricket9Candidate16ToStringInternalB8__sce_v2Eb_nid_postfix(&result, &malformed, false);
        Require(false);
    } catch (const std::invalid_argument&) {
    }

    GuardedPages pages;
    WebRtcCandidate unreadable = named;
    unreadable.password.size = 20;
    unreadable.password.capacity = 31;
    unreadable.password.pointer = reinterpret_cast<char*>(pages.Guard());
    RequireFault([&] { _ZNK7cricket9Candidate16ToStringInternalB8__sce_v2Eb_nid_postfix(&result, &unreadable, false); });
    RequireFault([&] { _ZNK7cricket9Candidate16ToStringInternalB8__sce_v2Eb_nid_postfix(&result, nullptr, false); });
    RequireFault([&] { _ZNK7cricket9Candidate16ToStringInternalB8__sce_v2Eb_nid_postfix(&result, reinterpret_cast<WebRtcCandidate*>(pages.Guard()), true); });
    RequireFault([&] { _ZNK7cricket9Candidate16ToStringInternalB8__sce_v2Eb_nid_postfix(reinterpret_cast<WebRtcGuestString*>(pages.ReadOnly()), &named, false); });
    auto* tail = reinterpret_cast<WebRtcCandidate*>(pages.Guard() - offsetof(WebRtcCandidate, networkId));
    pages.WriteReadOnly(pages.pageSize - offsetof(WebRtcCandidate, networkId), &named, offsetof(WebRtcCandidate, networkId));
    RequireFault([&] { _ZNK7cricket9Candidate16ToStringInternalB8__sce_v2Eb_nid_postfix(&result, tail, false); });
    Release(candidate.password);
}

int main(int argc, char** argv) {
    const std::array<void*, 10> api {
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    const std::string_view mode = argc > 1 ? argv[1] : "";
    if (mode == "unreachable") {
        std::signal(SIGABRT, [](int) { std::_Exit(0); });
        Unreachable();
        return 1;
    }
    const int savedErrno = *__error_nid_postfix() = 61;
    TestStorageRepresentation();
    TestMediaTypeToString();
    TestIpAddressToString();
    TestSocketAddressToSensitiveString();
    TestMakeNetworkKey();
    TestNetworkToString();
    TestFindFullName();
    TestH264ProfileLevelIdToString();
    TestCandidateToStringInternal();
    Require(*__error_nid_postfix() == savedErrno);
    Require(allocations > 0 && allocations == frees);
    return 0;
}
