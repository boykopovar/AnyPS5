#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libSceNetCtl/include/NetCtl.hpp"
#include "prx/libSceNet/include/Net.hpp"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <io.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/Socket/include/SocketPoll.hpp"
#include "prx/libkernel/Socket/include/SocketSelectDeadline.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libSceNet/src/ResolverTestHooks.hpp"
#include "prx/libSceNet/src/RecvmsgTestHooks.hpp"
#include "SceTypes.hpp"
#include "tests/TemporaryFile.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

extern "C" {
extern const std::uint8_t in6addr_any_nid_postfix[16];
extern const std::uint8_t in6addr_loopback_nid_postfix[16];

extern const std::uint32_t sce_net_in6addr_any[4];
extern const std::uint8_t sce_net_in6addr_linklocal_allnodes[16];

std::uint64_t NetCtlReadByteCounter_nid_no_patch(const char*);

bool GuestSocketIsOpen_nid_no_patch(int);

}

static void Check(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "guest_sce_net check failed at line %d, sceNet errno %d\n", line, *sceNetErrnoLoc());
        std::abort();
    }
}
#define Require(...) Check((__VA_ARGS__), __LINE__)

template<typename TCall>
static bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    return false;
}

static bool FailResolverLookup(const char* hostname, int family, std::vector<std::array<std::uint8_t, 16>>&) {
    Require(hostname != nullptr && (std::strcmp(hostname, "guest-sce-net.invalid.") == 0 ||
        std::strcmp(hostname, "guest-sce-net.invalid") == 0));
    Require(family == AF_INET || family == AF_INET6);
    return false;
}

static std::atomic<int> blockedResolverLookup{0};

static bool LoopbackResolverLookup(const char* hostname, int family, std::vector<std::array<std::uint8_t, 16>>& addresses) {
    if (hostname != nullptr && std::strcmp(hostname, "guest-sce-net.resolver-blocked") == 0) {
        blockedResolverLookup = 1;
        while (blockedResolverLookup == 1) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } else if (hostname == nullptr || std::strcmp(hostname, "guest-sce-net.resolver-epoll") != 0 || family != AF_INET) {
        return false;
    }
    addresses.push_back({127, 0, 0, 1});
    return true;
}

class ScopedResolverLookupOverride {
public:
    explicit ScopedResolverLookupOverride(GuestSceNetTest::ResolverLookup lookup) {
        GuestSceNetTest::SetResolverLookupForTests_nid_no_patch(lookup);
    }
    ~ScopedResolverLookupOverride() {
        GuestSceNetTest::SetResolverLookupForTests_nid_no_patch(nullptr);
    }
};

static std::atomic<int> injectedReceivePeers{0};

static void InjectLoopbackReceivePeer(sockaddr_storage& peer) {
    std::memset(&peer, 0, sizeof(peer));
    auto& address = reinterpret_cast<sockaddr_in&>(peer);
    address.sin_family = AF_INET;
    address.sin_port = htons(4242);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ++injectedReceivePeers;
}

class ScopedReceivePeerOverride {
public:
    explicit ScopedReceivePeerOverride(GuestSceNetTest::ReceivePeerOverride override) {
        GuestSceNetTest::SetReceivePeerOverrideForTests_nid_no_patch(override);
    }
    ~ScopedReceivePeerOverride() {
        GuestSceNetTest::SetReceivePeerOverrideForTests_nid_no_patch(nullptr);
    }
};

static std::atomic<int> reverseLookupCalls{0};
static std::atomic<std::size_t> reverseLookupLastCapacity{0};

static int NamedLoopbackReverseLookup(const void* address, std::size_t addressLength, char* name, std::size_t capacity) {
    Require(address != nullptr && name != nullptr);
    const auto* socketAddress = static_cast<const sockaddr*>(address);
    const std::array<std::uint8_t, 4> loopback4{127, 0, 0, 1};
    std::array<std::uint8_t, 16> loopback6{};
    loopback6[15] = 1;
    if (socketAddress->sa_family == AF_INET) {
        Require(addressLength == sizeof(sockaddr_in));
        Require(std::memcmp(&static_cast<const sockaddr_in*>(address)->sin_addr, loopback4.data(), loopback4.size()) == 0);
    } else {
        Require(socketAddress->sa_family == AF_INET6 && addressLength == sizeof(sockaddr_in6));
        Require(std::memcmp(&static_cast<const sockaddr_in6*>(address)->sin6_addr, loopback6.data(), loopback6.size()) == 0);
    }
    constexpr char localhost[] = "localhost";
    Require(capacity >= sizeof(localhost));
    std::memcpy(name, localhost, sizeof(localhost));
    reverseLookupLastCapacity.store(capacity);
    ++reverseLookupCalls;
    return 0;
}

static int BlockedReverseLookup(const void* address, std::size_t addressLength, char* name, std::size_t capacity) {
    blockedResolverLookup = 1;
    while (blockedResolverLookup == 1) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return NamedLoopbackReverseLookup(address, addressLength, name, capacity);
}

class ScopedResolverReverseLookupOverride {
public:
    explicit ScopedResolverReverseLookupOverride(GuestSceNetTest::ResolverReverseLookup lookup) {
        GuestSceNetTest::SetResolverReverseLookupForTests_nid_no_patch(lookup);
    }
    ~ScopedResolverReverseLookupOverride() {
        GuestSceNetTest::SetResolverReverseLookupForTests_nid_no_patch(nullptr);
    }
};

static void APS5_VABI IgnoreNetCtlEvent(int, void*) {}

struct NetCtlEventRecord {
    int calls = 0;
    int event = 0;
    void* arg = nullptr;
};

static void APS5_VABI RecordNetCtlEvent(int event, void* arg) {
    auto* record = static_cast<NetCtlEventRecord*>(arg);
    ++record->calls;
    record->event = event;
    record->arg = arg;
}

template<typename TCall>
static bool Throws(TCall call) {
    try { call(); } catch (const std::exception&) { return true; }
    return false;
}

static bool Failed(std::int64_t result, int error) {
    return result == static_cast<int>(0x80410100u | static_cast<unsigned>(error)) && *sceNetErrnoLoc() == error;
}

template<typename TBody>
static std::string CaptureStdout(TBody body) {
    std::fflush(stdout);
    std::FILE* capture = TemporaryFile::Open();
    Require(capture != nullptr);
#ifdef _WIN32
    const int saved = _dup(_fileno(stdout));
    Require(saved >= 0 && _dup2(_fileno(capture), _fileno(stdout)) == 0);
#else
    const int saved = dup(fileno(stdout));
    Require(saved >= 0 && dup2(fileno(capture), fileno(stdout)) >= 0);
#endif
    body();
    std::fflush(stdout);
#ifdef _WIN32
    Require(_dup2(saved, _fileno(stdout)) == 0);
    _close(saved);
#else
    Require(dup2(saved, fileno(stdout)) >= 0);
    close(saved);
#endif
    std::string text;
    std::rewind(capture);
    for (int character = std::fgetc(capture); character != EOF; character = std::fgetc(capture)) text.push_back(static_cast<char>(character));
    std::fclose(capture);
    return text;
}

static void CheckSocketHostErrors() {
    Require(Failed(sceNetSocket(nullptr, 2, 1, 17), 43));
}

static void CheckSocketArgumentErrors() {
    for (const int family : {0, 99}) {
        Require(Failed(sceNetSocket(nullptr, family, 1, 6), 47));
        Require(Failed(sceNetSocket(nullptr, family, 99, 6), 47));
    }
    for (const int family : {2, 28}) {
        for (const int type : {0, 4, 99}) Require(Failed(sceNetSocket(nullptr, family, type, 6), 43));
        for (const int type : {4, 5, 7, 99, -1}) Require(Failed(sceNetSocket(nullptr, family, type, 0), 41));
        Require(Failed(sceNetSocket(nullptr, family, 0, 0), 43));
    }
}

static void CheckStreamSender(int family) {
    const auto addressSize = family == 2 ? 16u : 28u;
    const int listener = sceNetSocket(nullptr, family, 1, 6);
    Require(listener >= 0);
    std::array<std::uint8_t, 28> destination{};
    destination[0] = static_cast<std::uint8_t>(addressSize);
    destination[1] = static_cast<std::uint8_t>(family);
    if (family == 2) { destination[4] = 127; destination[7] = 1; }
    else destination[23] = 1;
    Require(sceNetBind_nid_postfix(listener, destination.data(), addressSize) == 0 && sceNetListen(listener, 1) == 0);
    std::uint32_t size = destination.size();
    Require(sceNetGetsockname(listener, destination.data(), &size) == 0 && size == addressSize);
    const int client = sceNetSocket(nullptr, family, 1, 6);
    Require(client >= 0 && sceNetConnect(client, destination.data(), addressSize) == 0);
    const int accepted = sceNetAccept(listener, nullptr, nullptr);
    Require(accepted >= 0);
    const char payload[] = "stream";
    for (const auto endpoints : {std::array{accepted, client}, std::array{client, accepted}}) {
        const auto receiver = endpoints[0], sender = endpoints[1];
        for (const std::uint32_t capacity : {0u, 1u, 16u, 28u, UINT32_MAX}) {
            Require(sceNetSend(sender, payload, sizeof(payload), 0) == sizeof(payload));
            std::array<std::uint8_t, 28> address;
            address.fill(0xa5);
            char received[sizeof(payload)]{};
            size = capacity;
            *sceNetErrnoLoc() = 123;
            Require(sceNetRecvfrom(receiver, received, 0, 2, address.data(), &size) == 0);
            Require(size == 0 && received[0] == 0 && *sceNetErrnoLoc() == 123);
            Require(std::all_of(address.begin(), address.end(), [](auto byte) { return byte == 0xa5; }));
            for (const int flags : {2, 0}) {
                size = capacity;
                *sceNetErrnoLoc() = 123;
                Require(sceNetRecvfrom(receiver, received, sizeof(received), flags, address.data(), &size) == sizeof(payload));
                Require(size == 0 && std::memcmp(received, payload, sizeof(payload)) == 0 && *sceNetErrnoLoc() == 123);
                Require(std::all_of(address.begin(), address.end(), [](auto byte) { return byte == 0xa5; }));
            }
        }
        Require(sceNetSend(sender, payload, sizeof(payload), 0) == sizeof(payload));
        std::array<std::uint8_t, 28> address;
        address.fill(0xa5);
        char received[sizeof(payload)]{};
        Require(Failed(sceNetRecvfrom(receiver, received, sizeof(received), 0, address.data(), nullptr), 22));
        size = 123;
        Require(sceNetRecvfrom(receiver, received, sizeof(received), 0, nullptr, &size) == sizeof(payload));
        Require(size == 123 && std::memcmp(received, payload, sizeof(payload)) == 0);
        Require(sceNetShutdown(sender, 1) == 0);
        for (const int flags : {2, 0}) {
            size = address.size();
            *sceNetErrnoLoc() = 123;
            Require(sceNetRecvfrom(receiver, received, sizeof(received), flags, address.data(), &size) == 0);
            Require(size == 0 && *sceNetErrnoLoc() == 123);
            Require(std::all_of(address.begin(), address.end(), [](auto byte) { return byte == 0xa5; }));
        }
    }
    for (const int descriptor : {client, accepted, listener}) Require(sceNetSocketClose(descriptor) == 0);
}

template <typename Diagnostic>
static std::string CaptureDiagnostic(Diagnostic diagnostic) {
    auto* file = TemporaryFile::Open();
    Require(file != nullptr);
    Require(std::fflush(stdout) == 0);
#ifdef _WIN32
    const int output = _fileno(stdout);
    const int saved = _dup(output);
    Require(saved >= 0 && _dup2(_fileno(file), output) == 0);
#else
    const int output = fileno(stdout);
    const int saved = dup(output);
    Require(saved >= 0 && dup2(fileno(file), output) == output);
#endif
    const int result = diagnostic();
    Require(std::fflush(stdout) == 0);
#ifdef _WIN32
    Require(_dup2(saved, output) == 0 && _close(saved) == 0);
#else
    Require(dup2(saved, output) == output && close(saved) == 0);
#endif
    Require(result == 0 && std::fseek(file, 0, SEEK_SET) == 0);
    std::string text;
    std::array<char, 256> bytes{};
    for (std::size_t count; (count = std::fread(bytes.data(), 1, bytes.size(), file)) != 0;) text.append(bytes.data(), count);
    Require(std::ferror(file) == 0 && std::fclose(file) == 0);
    return text;
}

static std::string CaptureNetstat(int pool) {
    return CaptureDiagnostic([pool] { return sceNetShowNetstatWithMemory(pool); });
}

static std::string NetstatEntry(int id, const char* kind, char nonblocking, const char* state, const std::string& name) {
    std::array<char, 160> line{};
    std::snprintf(line.data(), line.size(), "ID: %4d (%5s,  0) *....-%c %s pid=0x%08x ", id, kind, nonblocking, state, static_cast<unsigned>(getpid_nid_postfix()));
    return line.data() + name + "\n";
}

static void CheckDiagnostics() {
    const auto ifconfig = CaptureDiagnostic(sceNetShowIfconfig);
    Require(ifconfig.find("lo0 (index=2)\n   inet:127.0.0.1/255.0.0.0\n   inet6:::1/128\n   UP MULTICAST CONNECTED MTU:16384(max:16384) \n") != std::string::npos);
    Require(ifconfig.find("\ndns addresses\n   ") != std::string::npos && ifconfig.ends_with("\n   ::, ::\n"));
    Require(ifconfig.starts_with("lo0 (index=2)\n") || ifconfig.starts_with("eth0 (index=1)\n   Type:Ethernet HWaddr:02:50:53:35:00:01\n   inet:"));
    const std::string padding(28, ' ');
    const std::string longName(40, 'x');
    Require(Failed(sceNetSocket(reinterpret_cast<const char*>(0x10), 2, 2, 0), 14));
    const int udp = sceNetSocket(longName.c_str(), 2, 2, 0);
    const int tcp = sceNetSocket("netstat-tcp", 2, 1, 0);
    const std::string epollName = "netstat-epoll-" + std::string(40, 'y');
    Require(Failed(sceNetEpollCreate(reinterpret_cast<const char*>(0x10), 0), 14));
    const int epoll = sceNetEpollCreate(epollName.c_str(), 0);
    Require(udp >= 0 && tcp >= 0 && epoll >= 0);
    const int nonblocking = 1;
    Require(sceNetSetsockopt(tcp, 0xffff, 0x1200, &nonblocking, sizeof(nonblocking)) == 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(tcp, address.data(), address.size()) == 0 && sceNetListen(tcp, 1) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(tcp, address.data(), &size) == 0);
    const auto port = std::to_string((address[2] << 8) | address[3]);
    const auto netstat = CaptureDiagnostic(sceNetShowNetstat);
    Require(netstat.starts_with("--- ID, type, [self/R/S/RE/SE//NB], ... ---\n"));
    const auto udpAt = netstat.find(NetstatEntry(udp, "udp", '.', "OPENED", longName.substr(0, 31)) + "  Local : *:*" + padding + "\n  Remote: *:*" + padding + "\n  Send-Q: 0/");
    const auto tcpAt = netstat.find(NetstatEntry(tcp, "tcp", '*', "LISTEN", "netstat-tcp") + "  Local : 127.0.0.1:" + port + padding + "\n  Remote: *:*" + padding + "\n  Send-Q: 0/");
    std::array<char, 96> epollLine{};
    std::snprintf(epollLine.data(), epollLine.size(), "ID: %4d (epoll)        *....-. OPENED pid=0x%08x %.31s\n", epoll, static_cast<unsigned>(getpid_nid_postfix()), epollName.c_str());
    const auto epollAt = netstat.find(epollLine.data());
    Require(udpAt != std::string::npos && tcpAt != std::string::npos && epollAt != std::string::npos && udpAt < tcpAt && tcpAt < epollAt);
    Require(netstat.find(longName.substr(0, 32)) == std::string::npos);
    Require(sceNetSocketClose(udp) == 0 && sceNetSocketClose(tcp) == 0 && sceNetEpollDestroy(epoll) == 0);
    const auto closed = CaptureDiagnostic(sceNetShowNetstat);
    Require(closed.find("netstat-tcp") == std::string::npos && closed.find("netstat-epoll") == std::string::npos && closed.find(longName.substr(0, 31)) == std::string::npos);
}

static void CheckNetstat() {
    CheckDiagnostics();
    Require(sceNetShowPolicy() == 0);
    Require(sceNetShowNetstatEx(0) == 0);
    for (unsigned bit = 0; bit < 32; ++bit) {
        const std::uint32_t flags = std::uint32_t{1} << bit;
        *sceNetErrnoLoc() = 123;
        if (bit == 16) Require(Failed(sceNetShowNetstatEx(flags), 22));
        else Require(sceNetShowNetstatEx(flags) == 0 && *sceNetErrnoLoc() == 123);
    }
    for (const std::uint32_t flags : {0xfffeffffu, 0xffff0000u, 0x10001u, 0x1ffffu, 0x20001u, 0x7fffffffu, 0x8000ffffu}) {
        *sceNetErrnoLoc() = 123;
        if ((flags & 0x10000) != 0) Require(Failed(sceNetShowNetstatEx(flags), 22));
        else Require(sceNetShowNetstatEx(flags) == 0 && *sceNetErrnoLoc() == 123);
    }
    Require(sceNetShowRoute() == 0);
    Require(sceNetShowRoute6() == 0);
    Require(Failed(sceNetShowNetstatWithMemory(-1), 9));
    Require(Failed(sceNetShowRouteWithMemory(-1), 9));
    Require(Failed(sceNetShowIfconfigWithMemory(-1), 9));
    Require(Failed(sceNetShowPolicyWithMemory(-1), 9));
    Require(Failed(sceNetShowRoute6WithMemory(-1), 9));
    const int pool = sceNetPoolCreate("netstat", 4096, 0);
    Require(pool > 0);
    Require(sceNetShowRouteWithMemory(pool) == 0);
    Require(sceNetShowIfconfigWithMemory(pool) == 0);
    Require(sceNetShowPolicyWithMemory(pool) == 0);
    Require(sceNetShowRoute6WithMemory(pool) == 0);
    const auto empty = CaptureNetstat(pool);
    Require(empty.find("bytes=4096 sockets=0") != std::string::npos);
    const int socket = sceNetSocket("netstat", 2, 1, 0);
    Require(socket >= 0);
    const int nonblocking = 1;
    Require(sceNetSetsockopt(socket, 0xffff, 0x1200, &nonblocking, sizeof(nonblocking)) == 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(socket, address.data(), address.size()) == 0);
    Require(sceNetListen(socket, 1) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(socket, address.data(), &size) == 0 && size == address.size());
    const auto before = address;
    const auto snapshot = CaptureNetstat(pool);
    Require(snapshot.find("bytes=4096 sockets=1") != std::string::npos);
    Require(snapshot.find("socket=" + std::to_string(socket) + " family=2 type=1 nonblock=1 bound=1 listening=1") != std::string::npos);
    Require(sceNetGetsockname(socket, address.data(), &size) == 0 && address == before);
    Require(sceNetSocketClose(socket) == 0);
    Require(CaptureNetstat(pool).find("sockets=0") != std::string::npos);
    Require(sceNetPoolDestroy(pool) == 0);
    Require(Failed(sceNetShowNetstatWithMemory(pool), 9));
    Require(Failed(sceNetShowRouteWithMemory(pool), 9));
    Require(Failed(sceNetShowIfconfigWithMemory(pool), 9));
    Require(Failed(sceNetShowPolicyWithMemory(pool), 9));
    Require(Failed(sceNetShowRoute6WithMemory(pool), 9));
}

static void CheckPoolStats() {
    const int pool = sceNetPoolCreate("stats", 0x4000, 0);
    Require(pool > 0);
    NetMemoryPoolStats stats{1, 1, 1};
    Require(sceNetGetMemoryPoolStats(pool, &stats) == 0);
    Require(stats.pool_size == 0x4000 && stats.max_inuse_size == 0 && stats.current_inuse_size == 0);
    Require(Failed(sceNetGetMemoryPoolStats(pool, nullptr), 22));
    errno = 71;
    Require(Failed(sceNetGetMemoryPoolStats(pool, reinterpret_cast<NetMemoryPoolStats*>(std::uintptr_t{0x10})), 14));
    Require(errno == 14);
    errno = 71;
    Require(sceNetGetMemoryPoolStats(pool, &stats) == 0);
    Require(errno == 71);
    Require(sceNetPoolDestroy(pool) == 0);
    Require(Failed(sceNetGetMemoryPoolStats(pool, &stats), 9));
}

static void CheckPoolErrors() {
    for (const int size : {0, -1, std::numeric_limits<int>::min()}) {
        *sceNetErrnoLoc() = 33;
        Require(Failed(sceNetPoolCreate("bad", size, 0), 22));
    }
    const int first = sceNetPoolCreate("first", 0x1000, 0);
    const int second = sceNetPoolCreate("second", 0x1000, 0);
    Require(first > 0 && second > 0 && first != second);
    Require(sceNetPoolDestroy(first) == 0);
    for (const int id : {first, 0, -1, std::numeric_limits<int>::max()}) {
        *sceNetErrnoLoc() = 33;
        Require(Failed(sceNetPoolDestroy(id), 9));
    }
    Require(sceNetPoolDestroy(second) == 0);
}

static void CheckStatisticsInfo() {
    Require(Failed(sceNetGetStatisticsInfo(nullptr, 0), 14));
    Require(errno == 14);
    Require(Failed(sceNetGetStatisticsInfo(reinterpret_cast<NetStatisticsInfo*>(std::uintptr_t{0x10}), 0), 14));
    Require(errno == 14);
    NetStatisticsInfo info;
    std::memset(&info, 0xaa, sizeof(info));
    errno = 71;
    Require(sceNetGetStatisticsInfo(&info, 0) == 0);
    Require(errno == 71);
    Require(sizeof(info) == 24);
    Require(info.kernel_mem_free_size > 0 && info.kernel_mem_free_min > 0);
    Require(info.libnet_mem_free_size > 0 && info.libnet_mem_free_min > 0);
    Require(info.kernel_mem_free_min <= info.kernel_mem_free_size);
    Require(info.libnet_mem_free_min <= info.libnet_mem_free_size);
    Require(info.packet_count == 0 && info.packet_qos_count == 0);
    NetStatisticsInfo again;
    Require(sceNetGetStatisticsInfo(&again, 0x1234) == 0);
    Require(errno == 71);
    Require(std::memcmp(&again, &info, sizeof(info)) == 0);
}

static void CheckInterfaceStats() {
    Require(Failed(sceNetGetInterfaceStats(reinterpret_cast<NetInterfaceStats*>(std::uintptr_t{0x10}), 0), 14));
    Require(errno == 14);
    NetInterfaceStats stats;
    std::memset(&stats, 0xaa, sizeof(stats));
    errno = 71;
    Require(sceNetGetInterfaceStats(&stats, 0) == 0);
    Require(errno == 71);
    for (const std::uint32_t word : stats.reserved) Require(word == 0);
    NetInterfaceStats later{};
    Require(sceNetGetInterfaceStats(&later, 0) == 0);
    Require(later.txBytes >= stats.txBytes && later.rxBytes >= stats.rxBytes);
}

static void CheckIfName() {
    constexpr std::array<const char*, 10> names = {
        "lo0", "eth0", "eth1", "dbg0", "wlan0", "wlan1", "gbe0", "bt0", "phone0", "pppoe0"};
    for (std::uint32_t index = 0; index < names.size(); ++index) {
        Require(std::strcmp(sceNetGetIfName(index), names[index]) == 0);
    }
    *sceNetErrnoLoc() = 0;
    const char* missing = sceNetGetIfName(10);
    Require(missing != nullptr && missing[0] == '\0' && *sceNetErrnoLoc() == 22);
    *sceNetErrnoLoc() = 0;
    missing = sceNetGetIfName(0xffffffffu);
    Require(missing != nullptr && missing[0] == '\0' && *sceNetErrnoLoc() == 22);
}

static void CheckExForwards() {
    const int internal = sceNetSocketInternal("internal", 2, 2, 17);
    Require(internal >= 0);
    const int enabled = 1;
    Require(sceNetSetsockoptEx(internal, 0xffff, 0x4, &enabled, sizeof(enabled)) == 0);
    int option = 0;
    std::uint32_t optionSize = sizeof(option);
    Require(sceNetGetsockoptEx(internal, 0xffff, 0x4, &option, &optionSize) == 0);
    int publicOption = 0;
    std::uint32_t publicSize = sizeof(publicOption);
    Require(sceNetGetsockopt(internal, 0xffff, 0x4, &publicOption, &publicSize) == 0);
    Require(option == publicOption && option != 0 && optionSize == publicSize);
    const KernelTimeval timeout{0, 250000};
    Require(sceNetSetsockoptEx(internal, 0xffff, 0x1006, &timeout, sizeof(timeout)) == 0);
    KernelTimeval read{};
    std::uint32_t readSize = sizeof(read);
    Require(sceNetGetsockoptEx(internal, 0xffff, 0x1006, &read, &readSize) == 0);
    Require(readSize == sizeof(read) && read.tv_sec == 0 && read.tv_usec == 250000);
    Require(sceNetSocketClose(internal) == 0);
    for (const int closed : {internal, -1}) {
        optionSize = sizeof(option);
        const int ex = sceNetGetsockoptEx(closed, 0xffff, 0x4, &option, &optionSize);
        const int exError = *sceNetErrnoLoc();
        Require(ex < 0 && ex == sceNetGetsockopt(closed, 0xffff, 0x4, &option, &optionSize) && exError == *sceNetErrnoLoc());
        const int set = sceNetSetsockoptEx(closed, 0xffff, 0x4, &enabled, sizeof(enabled));
        const int setError = *sceNetErrnoLoc();
        Require(set < 0 && set == sceNetSetsockopt(closed, 0xffff, 0x4, &enabled, sizeof(enabled)) && setError == *sceNetErrnoLoc());
    }
    for (const auto& [family, type] : {std::pair{1, 2}, std::pair{2, 9}}) {
        const int internalResult = sceNetSocketInternal(nullptr, family, type, 0);
        const int internalError = *sceNetErrnoLoc();
        Require(internalResult < 0 && internalResult == sceNetSocket(nullptr, family, type, 0) && internalError == *sceNetErrnoLoc());
    }
}

static void CheckSysctl() {
    const std::array<int, 2> pageSize{6, 7};
    int kernelValue = 0;
    std::size_t kernelSize = sizeof(kernelValue);
    Require(sysctl_nid_postfix(pageSize.data(), 2, &kernelValue, &kernelSize, nullptr, 0) == 0);
    int netValue = 0;
    std::size_t netSize = sizeof(netValue);
    Require(sceNetSysctl(pageSize.data(), 2, &netValue, &netSize, nullptr, 0) == 0);
    Require(netValue == kernelValue && netSize == kernelSize && netValue > 0);
    std::size_t probe = 0;
    Require(sceNetSysctl(pageSize.data(), 2, nullptr, &probe, nullptr, 0) == 0 && probe == sizeof(int));
    Require(Failed(sceNetSysctl(pageSize.data(), 1, &netValue, &netSize, nullptr, 0), 22));
    Require(Failed(sceNetSysctl(nullptr, 2, &netValue, &netSize, nullptr, 0), 14));
    Require(Failed(sceNetSysctl(pageSize.data(), 2, &netValue, &netSize, &netValue, sizeof(netValue)), 1));
    std::uint8_t truncated = 0;
    std::size_t truncatedSize = sizeof(truncated);
    Require(Failed(sceNetSysctl(pageSize.data(), 2, &truncated, &truncatedSize, nullptr, 0), 12) && truncatedSize == sizeof(truncated));
}

static void CheckScopeIdText() {
    std::array<std::uint8_t, 16> plain{};
    Require(sceNetInetPton(28, "fe80::1", plain.data()) == 1);
    std::array<std::uint8_t, 16> address{};
    std::uint32_t scope = 0;
    Require(sceNetInetPtonWithScopeId(28, "fe80::1%lo0", address.data(), &scope) == 1 && scope != 0 && address == plain);
    std::array<char, 32> text{};
    Require(sceNetInetNtopWithScopeId(28, address.data(), text.data(), text.size(), scope) == text.data());
    Require(std::strcmp(text.data(), "fe80::1%lo0") == 0);
    text.fill('x');
    *sceNetErrnoLoc() = 123;
    Require(sceNetInetNtopWithScopeId(28, address.data(), text.data(), 11, scope) == nullptr && *sceNetErrnoLoc() == 28 && text[0] == 'x');
    Require(sceNetInetNtopWithScopeId(28, address.data(), text.data(), 12, scope) == text.data() && std::strcmp(text.data(), "fe80::1%lo0") == 0);
    Require(sceNetInetNtopWithScopeId(28, address.data(), text.data(), text.size(), 0) == text.data() && std::strcmp(text.data(), "fe80::1") == 0);
    for (const char* rejected : {"fe80::1%2", "ff02::1%4294967295", "fe80::1%", "fe80::1%eth9", "fe80::g%lo0", "1.2.3.4%lo0"}) {
        address.fill(0xa5);
        scope = 0xa5a5a5a5u;
        Require(sceNetInetPtonWithScopeId(28, rejected, address.data(), &scope) == 0);
        Require(scope == 0xa5a5a5a5u && address[0] == 0xa5 && address[15] == 0xa5);
    }
    address.fill(0xa5);
    Require(sceNetInetPtonWithScopeId(28, "fe80::1", address.data(), nullptr) == 1 && address == plain);
    address.fill(0xa5);
    Require(sceNetInetPtonWithScopeId(28, "fe80::1%lo0", address.data(), nullptr) == 0 && address[0] == 0xa5 && address[15] == 0xa5);
    Require(Failed(sceNetInetPtonWithScopeId(2, "fe80::1", address.data(), &scope), 47));
    Require(Failed(sceNetInetPtonWithScopeId(28, nullptr, address.data(), &scope), 22));
    address.fill(0xa5);
    scope = 0xa5a5a5a5u;
    errno = 71;
    Require(Failed(sceNetInetPtonWithScopeId(
        28,
        reinterpret_cast<const char*>(std::uintptr_t{0x10}),
        address.data(),
        &scope),
        14));
    Require(errno == 14);
    Require(scope == 0xa5a5a5a5u && address[0] == 0xa5 && address[15] == 0xa5);

    constexpr std::size_t Page = 0x4000;
    auto* const memory = static_cast<char*>(
        mmap_nid_postfix(nullptr, 2 * Page, 3, 0x1002, -1, 0));
    Require(memory != reinterpret_cast<char*>(
        static_cast<std::uintptr_t>(-1)));
    char* const guarded = memory + Page;
    Require(mprotect_nid_postfix(guarded, Page, 0) == 0);

    constexpr char unterminated[] = "fe80::1%lo0";
    char* const boundarySource = guarded - (sizeof(unterminated) - 1);
    std::memcpy(
        boundarySource,
        unterminated,
        sizeof(unterminated) - 1);

    address.fill(0xa5);
    scope = 0xa5a5a5a5u;
    errno = 71;
    Require(Failed(sceNetInetPtonWithScopeId(
        28,
        boundarySource,
        address.data(),
        &scope),
        14));
    Require(errno == 14);
    Require(scope == 0xa5a5a5a5u &&
        address[0] == 0xa5 &&
        address[15] == 0xa5);
    Require(munmap_nid_postfix(memory, 2 * Page) == 0);

    Require(Failed(sceNetInetPtonWithScopeId(28, "fe80::1", reinterpret_cast<void*>(0x10), &scope), 14));
    Require(Failed(sceNetInetPtonWithScopeId(28, "fe80::1", address.data(), reinterpret_cast<std::uint32_t*>(0x10)), 14));
    Require(sceNetInetNtopWithScopeId(28, plain.data(), reinterpret_cast<char*>(0x10), text.size(), 0) == nullptr && *sceNetErrnoLoc() == 14);
    errno = 71;
    Require(Faults([&] { sceNetInetPtonWithScopeId(28, "fe80::1", nullptr, &scope); }) && errno == 71);
    *sceNetErrnoLoc() = 123;
    Require(sceNetInetNtopWithScopeId(28, nullptr, text.data(), text.size(), 0) == nullptr && *sceNetErrnoLoc() == 28);
    *sceNetErrnoLoc() = 123;
    Require(sceNetInetNtopWithScopeId(28, plain.data(), nullptr, 32, 0) == nullptr && *sceNetErrnoLoc() == 28);
    *sceNetErrnoLoc() = 123;
    Require(sceNetInetNtopWithScopeId(2, plain.data(), text.data(), text.size(), 0) == nullptr && *sceNetErrnoLoc() == 47);
}

static void CheckDefaultRoute() {
    std::uint32_t gateway = 0xa5a5a5a5u;
    Require(sceNetTerm() == 0);
    Require(Failed(sceNetConfigGetDefaultRoute(&gateway), 200) && gateway == 0xa5a5a5a5u);
    Require(Failed(sceNetConfigGetDefaultRoute(nullptr), 200));
    Require(sceNetInit_nid_postfix() == 0);
    NetCtlInfo info{};
    const int result = sceNetCtlGetInfo(16, &info);
    const char* route = reinterpret_cast<const char*>(info.opaque);
    if (result != 0 || std::strcmp(route, "0.0.0.0") == 0) {
        Require(result == 0 || result == static_cast<int>(0x80412108));
        Require(sceNetConfigGetDefaultRoute(&gateway) == static_cast<int>(0x8041130Cu) && gateway == 0xa5a5a5a5u);
        Require(sceNetConfigGetDefaultRoute(nullptr) == static_cast<int>(0x8041130Cu));
        return;
    }
    Require(sceNetConfigGetDefaultRoute(&gateway) == 1);
    std::array<char, 16> text{};
    Require(sceNetInetNtop(2, &gateway, text.data(), text.size()) == text.data());
    Require(std::strcmp(text.data(), route) == 0);
    errno = 71;
    Require(Faults([] { sceNetConfigGetDefaultRoute(nullptr); }) && errno == 71);
    errno = 71;
    Require(Failed(sceNetConfigGetDefaultRoute(reinterpret_cast<std::uint32_t*>(0x10)), 14));
    Require(errno == 14);
}

static void CheckIfNameIndex() {
    Require(Failed(sceNetGetNameToIndex(0xffffffffu), 22));
    Require(Failed(sceNetGetNameToIndex(10), 164));
    const int loopback = sceNetGetNameToIndex(0);
    Require(loopback > 0);
    const int primary = sceNetGetNameToIndex(1);
    if (primary > 0) Require(primary != loopback);
    *sceNetErrnoLoc() = 0;
    Require(Failed(sceNetGetIfnameNumList(nullptr, 1, 0), 22));
    Require(Failed(sceNetGetIfnameNumList(nullptr, 0, 0), 22));
    std::array<std::uint32_t, 16> ids{};
    const int withLoopback = sceNetGetIfnameNumList(ids.data(), ids.size(), 1);
    Require(withLoopback >= 1);
    const int firstAscending = primary > 0 ? 2 : 1;
    Require(ids[0] == (primary > 0 ? 1u : 0u));
    if (primary > 0) Require(withLoopback >= 2 && ids[1] == 0);
    for (int i = firstAscending; i < withLoopback; ++i) Require(ids[i] > ids[i - 1] && ids[i] < 10);
    const int withoutLoopback = sceNetGetIfnameNumList(ids.data(), ids.size(), 0);
    Require(withoutLoopback <= withLoopback);
    for (int i = 0; i < withoutLoopback; ++i) Require(ids[i] >= 1 && ids[i] <= 8);
    Require(sceNetGetIfnameNumList(ids.data(), 1, 1) == 1 && ids[0] == (primary > 0 ? 1u : 0u));
    Require(Failed(sceNetGetIfnameNumList(ids.data(), 1, 2), 22));
    Require(Failed(sceNetGetIfnameNumList(reinterpret_cast<std::uint32_t*>(0x10), 1, 1), 14));
}

static void CheckRandom() {
    Require(Failed(sceNetGetRandom(nullptr), 22));
    Require(errno == 22);
    std::array<std::uint32_t, 8> values{};
    errno = 71;
    for (auto& value : values) Require(sceNetGetRandom(&value) == 0);
    Require(errno == 71);
    std::array<std::uint32_t, 2> guarded{0x5a5a5a5au, 0x5a5a5a5au};
    Require(sceNetGetRandom(guarded.data()) == 0 && guarded[1] == 0x5a5a5a5au && *sceNetErrnoLoc() == 22 && errno == 71);
    Require(std::any_of(values.begin() + 1, values.end(), [&](std::uint32_t value) { return value != values[0]; }));
    Require(Failed(sceNetGetRandom(reinterpret_cast<std::uint32_t*>(std::uintptr_t{0x10})), 14));
    Require(errno == 14);
}

static void CheckByteOrderConversion() {
    *sceNetErrnoLoc() = 123;
    Require(sceNetHtons_nid_postfix(0x1234) == 0x3412);
    Require(sceNetNtohs_nid_postfix(0x3412) == 0x1234);
    Require(sceNetHtons_nid_postfix(0x1234) == static_cast<std::uint16_t>(htons(0x1234)));
    Require(sceNetHtonl_nid_postfix(0x12345678u) == 0x78563412u);
    Require(sceNetNtohl_nid_postfix(0x78563412u) == 0x12345678u);
    Require(sceNetHtonl_nid_postfix(0x12345678u) == static_cast<std::uint32_t>(htonl(0x12345678u)));
    Require(sceNetHtonll(0x0123456789abcdefULL) == 0xefcdab8967452301ULL);
    Require(sceNetNtohll(0xefcdab8967452301ULL) == 0x0123456789abcdefULL);
    Require(sceNetHtons_nid_postfix(0x1212) == 0x1212);
    Require(sceNetHtonl_nid_postfix(0x12343412u) == 0x12343412u);
    Require(sceNetHtonll(0x0123456767452301ULL) == 0x0123456767452301ULL);
    for (const std::uint16_t value : {std::uint16_t{0x0000}, std::uint16_t{0x0001}, std::uint16_t{0x00ff}, std::uint16_t{0x8000},
                                      std::uint16_t{0xff00}, std::uint16_t{0xffff}}) {
        Require(sceNetNtohs_nid_postfix(sceNetHtons_nid_postfix(value)) == value);
    }
    for (const std::uint32_t value : {0x00000000u, 0x00000001u, 0x0000ffffu, 0x80000000u, 0xff000000u, 0xffffffffu}) {
        Require(sceNetNtohl_nid_postfix(sceNetHtonl_nid_postfix(value)) == value);
    }
    for (const std::uint64_t value : {std::uint64_t{0}, std::uint64_t{1}, std::uint64_t{0x00000000ffffffff}, std::uint64_t{0xffffffff00000000},
                                      std::uint64_t{0x8000000000000000}, UINT64_MAX}) {
        Require(sceNetNtohll(sceNetHtonll(value)) == value);
    }
    Require(*sceNetErrnoLoc() == 123);
}

static void CheckInitParam() {
    alignas(8) std::array<std::uint8_t, 64> parameter{};
    const auto* initialize = reinterpret_cast<const NetInitializeParameter*>(parameter.data());
    std::uint32_t randomOutput = 0;
    Require(sceNetTerm() == 0);
    Require(Failed(sceNetGetRandom(&randomOutput), 200));
    Require(Failed(sceNetInitParam(nullptr), 22));
    Require(Failed(sceNetGetRandom(&randomOutput), 200));
    errno = 71;
    Require(Failed(sceNetInitParam(reinterpret_cast<const NetInitializeParameter*>(std::uintptr_t{0x10})), 14));
    Require(errno == 14);
    errno = 71;
    Require(sceNetInitParam(initialize) == 0);
    Require(errno == 71);
    Require(sceNetGetRandom(&randomOutput) == 0);
    Require(Failed(sceNetInitParam(initialize), 16));
    Require(Failed(sceNetInitParam(nullptr), 16));
    Require(sceNetTerm() == 0);
    Require(Failed(sceNetInitParam(initialize), 16));
    Require(Failed(sceNetGetRandom(&randomOutput), 200));
    Require(sceNetInit_nid_postfix() == 0);
}

static void CheckSendNeverConnected() {
    const int fresh = sceNetSocket("never-connected", 2, 1, 6);
    const int listener = sceNetSocket("never-connected-listener", 2, 1, 6);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(fresh >= 0 && listener >= 0);
    Require(sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 4) == 0);
    bool refused = true;
    for (const int descriptor : {fresh, listener}) {
        char byte = 'x';
        NetIovec out[] = {{&byte, 1}};
        NetMsghdr message{nullptr, 0, out, 1, nullptr, 0, 0};
        refused = refused && Failed(sceNetSend(descriptor, "x", 1, 0), 57);
        refused = refused && Failed(sceNetSendto(descriptor, "x", 1, 0, nullptr, 0), 57);
        refused = refused && Failed(sceNetSendmsg(descriptor, &message, 0), 57);
    }
    for (const int descriptor : {fresh, listener}) Require(sceNetSocketClose(descriptor) == 0);
    Require(refused);
}

static void CheckIfFlags() {
    std::uint32_t flags = 0x5a5a5a5a;
    Require(sceNetConfigGetIfFlags(0, &flags) == 0);
    Require(flags == 0x8049);
    for (const std::uint32_t interfaceId : {10u, 0xffffffffu}) {
        flags = 0x5a5a5a5a;
        Require(sceNetConfigGetIfFlags(interfaceId, &flags) == -1);
        Require(flags == 0x5a5a5a5a);
    }
    Require(sceNetConfigGetIfFlags(0, nullptr) == static_cast<int>(0x8041130Eu));
    Require(sceNetConfigGetIfFlags(0, reinterpret_cast<std::uint32_t*>(0x10)) == static_cast<int>(0x8041130Eu));
    Require(sceNetConfigGetIfFlags(10, nullptr) == static_cast<int>(0x8041130Eu));
    struct ScopedLoopbackRestore {
        ~ScopedLoopbackRestore() {
            sceNetConfigUpInterface(0);
        }
    } restore;
    Require(sceNetConfigDownInterface(0) == 0);
    Require(sceNetConfigGetIfFlags(0, &flags) == 0);
    Require(flags == 0x8048);
    Require(sceNetConfigDownInterface(0) == 0);
    Require(sceNetConfigGetIfFlags(0, &flags) == 0);
    Require(flags == 0x8048);
    Require(sceNetConfigUpInterface(0) == 0);
    Require(sceNetConfigGetIfFlags(0, &flags) == 0);
    Require(flags == 0x8049);
    Require(sceNetConfigUpInterface(0) == 0);
    Require(sceNetConfigGetIfFlags(0, &flags) == 0);
    Require(flags == 0x8049);
    for (const int interfaceId : {1, 4, 10, -1, std::numeric_limits<int>::min()}) {
        Require(Throws([interfaceId] { sceNetConfigDownInterface(interfaceId); }));
        Require(Throws([interfaceId] { sceNetConfigUpInterface(interfaceId); }));
    }
    Require(sceNetConfigUnsetIfFlags(0, 0x1) == 0);
    Require(sceNetConfigGetIfFlags(0, &flags) == 0);
    Require(flags == 0x8048);
    Require(sceNetConfigUnsetIfFlags(0, 0) == 0);
    Require(sceNetConfigGetIfFlags(0, &flags) == 0);
    Require(flags == 0x8048);
    Require(sceNetConfigSetIfFlags(0, 0) == 0);
    Require(sceNetConfigGetIfFlags(0, &flags) == 0);
    Require(flags == 0x8048);
    Require(sceNetConfigSetIfFlags(0, 0x1) == 0);
    Require(sceNetConfigGetIfFlags(0, &flags) == 0);
    Require(flags == 0x8049);
    Require(sceNetConfigDownInterface(0) == 0);
    Require(sceNetConfigUpInterfaceWithFlags(0, 0) == 0);
    Require(sceNetConfigGetIfFlags(0, &flags) == 0);
    Require(flags == 0x8049);
    Require(sceNetConfigDownInterface(0) == 0);
    Require(sceNetConfigUpInterfaceWithFlags(0, 0x1) == 0);
    Require(sceNetConfigGetIfFlags(0, &flags) == 0);
    Require(flags == 0x8049);
    for (const std::uint32_t interfaceId : {1u, 4u, 10u, 0xffffffffu}) {
        Require(Throws([interfaceId] { sceNetConfigSetIfFlags(interfaceId, 0x1); }));
        Require(Throws([interfaceId] { sceNetConfigUnsetIfFlags(interfaceId, 0x1); }));
        Require(Throws([interfaceId] { sceNetConfigUpInterfaceWithFlags(interfaceId, 0x1); }));
    }
    for (const std::uint32_t unsupportedFlags : {0x2u, 0x8u, 0x40u, 0x8000u, 0xffffffffu}) {
        Require(Throws([unsupportedFlags] { sceNetConfigSetIfFlags(0, unsupportedFlags); }));
        Require(Throws([unsupportedFlags] { sceNetConfigUnsetIfFlags(0, unsupportedFlags); }));
        Require(Throws([unsupportedFlags] { sceNetConfigUpInterfaceWithFlags(0, unsupportedFlags); }));
    }
}

static void CheckNetMemory() {
    *sceNetErrnoLoc() = 33;
    for (const std::int32_t size : {0, -1, INT32_MIN}) {
        Require(sceNetMemoryAllocate(size, 0) == nullptr);
        Require(sceNetMemoryAllocate(size, 2) == nullptr);
        Require(sceNetMemoryAllocate(size, 4) == nullptr);
        Require(sceNetMemoryAllocate(size, -1) == nullptr);
    }
    Require(*sceNetErrnoLoc() == 33);
    auto* zeroed = static_cast<std::uint8_t*>(sceNetMemoryAllocate(4096, 2));
    Require(zeroed != nullptr);
    Require(std::all_of(zeroed, zeroed + 4096, [](std::uint8_t byte) { return byte == 0; }));
    std::memset(zeroed, 0xa5, 4096);
    auto* plain = static_cast<std::uint8_t*>(sceNetMemoryAllocate(64, 0));
    Require(plain != nullptr && plain != zeroed);
    std::memset(plain, 0x5a, 64);
    Require(zeroed[4095] == 0xa5);
    sceNetMemoryFree(plain);
    sceNetMemoryFree(zeroed);
    for (const int flags : {1, 3, 4, 6, 8, 0x10, 0x100, 0x40000001, -5, INT32_MIN}) {
        auto* block = static_cast<std::uint8_t*>(sceNetMemoryAllocate(16, flags));
        Require(block != nullptr && reinterpret_cast<std::uintptr_t>(block) % 64 == 0);
        if ((flags & 2) != 0) Require(std::all_of(block, block + 16, [](std::uint8_t byte) { return byte == 0; }));
        std::memset(block, 0x5a, 16);
        sceNetMemoryFree(block);
    }
    for (const std::int32_t size : {1, 7, 256, 65536}) {
        void* block = sceNetMemoryAllocate(size, 0);
        Require(block != nullptr && reinterpret_cast<std::uintptr_t>(block) % 64 == 0);
        sceNetMemoryFree(block);
    }
    auto* freed = static_cast<std::uint8_t*>(sceNetMemoryAllocate(64, 0));
    Require(freed != nullptr);
    std::memset(freed, 0x5a, 64);
    sceNetMemoryFree(freed);
    auto* reused = static_cast<std::uint8_t*>(sceNetMemoryAllocate(64, 0));
    Require(reused == freed);
    Require(std::all_of(reused, reused + 64, [](std::uint8_t byte) { return byte == 0xdd; }));
    sceNetMemoryFree(reused);
    auto* cleared = static_cast<std::uint8_t*>(sceNetMemoryAllocate(64, 2));
    Require(cleared == freed && std::all_of(cleared, cleared + 64, [](std::uint8_t byte) { return byte == 0; }));
    sceNetMemoryFree(cleared);
    sceNetMemoryFree(nullptr);
    Require(*sceNetErrnoLoc() == 33);
}

static void CheckReceiveWaitAll() {
    constexpr int WaitAll = 0x40;
    const int listener = sceNetSocket("waitall-listener", 2, 1, 6);
    const int client = sceNetSocket("waitall-client", 2, 1, 6);
    Require(listener >= 0 && client >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    Require(sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 1) == 0);
    Require(sceNetGetsockname(listener, address.data(), &size) == 0 && sceNetConnect(client, address.data(), size) == 0);
    const int accepted = sceNetAccept(listener, nullptr, nullptr);
    Require(accepted >= 0);
    for (const int api : {0, 1, 2}) {
        auto sender = std::async(std::launch::async, [client] {
            const bool first = sceNetSend(client, "abc", 3, 0) == 3;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            return first && sceNetSend(client, "def", 3, 0) == 3;
        });
        char received[6]{};
        NetIovec vectors[] = {{received, 2}, {received + 2, 4}};
        NetMsghdr message{nullptr, 0, vectors, 2, nullptr, 0, -1};
        const auto count = api == 2 ? sceNetRecvmsg(accepted, &message, WaitAll)
                         : api == 1 ? sceNetRecvfrom(accepted, received, sizeof(received), WaitAll, nullptr, nullptr)
                                    : sceNetRecv(accepted, received, sizeof(received), WaitAll);
        Require(sender.get() && count == 6 && std::memcmp(received, "abcdef", 6) == 0);
        if (api == 2) Require(message.flags == WaitAll);
    }
    constexpr int DontWait = 0x80;
    int timeout = 400000;
    Require(sceNetSetsockopt(accepted, 0xffff, 0x1106, &timeout, sizeof(timeout)) == 0);
    for (const int nonblocking : {0, 1}) {
        Require(sceNetSetsockopt(accepted, 0xffff, 0x1200, &nonblocking, sizeof(nonblocking)) == 0);
        const int flags = WaitAll | (nonblocking ? 0 : DontWait);
        for (const int api : {0, 1, 2}) {
            char received[6]{};
            NetIovec vectors[] = {{received, 2}, {received + 2, 4}};
            NetMsghdr message{nullptr, 0, vectors, 2, nullptr, 0, -1};
            auto receive = [&] {
                return api == 2 ? sceNetRecvmsg(accepted, &message, flags)
                     : api == 1 ? sceNetRecvfrom(accepted, received, sizeof(received), flags, nullptr, nullptr)
                                : sceNetRecv(accepted, received, sizeof(received), flags);
            };
            Require(Failed(receive(), 35));
            Require(sceNetSend(client, "abc", 3, 0) == 3);
            char peeked[3]{};
            for (int attempt = 0; attempt < 100; ++attempt) {
                if (sceNetRecv(accepted, peeked, sizeof(peeked), 0x2 | DontWait) == 3) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            Require(std::memcmp(peeked, "abc", 3) == 0);
            auto sender = std::async(std::launch::async, [client] {
                std::this_thread::sleep_for(std::chrono::milliseconds(60));
                return sceNetSend(client, "def", 3, 0) == 3;
            });
            const auto count = receive();
            Require(sender.get() && count == 6 && std::memcmp(received, "abcdef", 6) == 0);
        }
    }
    const int blocking = 0;
    Require(sceNetSetsockopt(accepted, 0xffff, 0x1200, &blocking, sizeof(blocking)) == 0);
    timeout = 120000;
    Require(sceNetSetsockopt(accepted, 0xffff, 0x1106, &timeout, sizeof(timeout)) == 0);
    Require(sceNetSend(client, "xy", 2, 0) == 2);
    char peeked[2]{};
    Require(sceNetRecv(accepted, peeked, sizeof(peeked), 0x2) == 2);
    char timed[6]{};
    const auto before = std::chrono::steady_clock::now();
    Require(sceNetRecv(accepted, timed, sizeof(timed), WaitAll | DontWait) == 2 && std::memcmp(timed, "xy", 2) == 0);
    Require(std::chrono::steady_clock::now() - before >= std::chrono::milliseconds(80));
    Require(sceNetSend(client, "xy", 2, 0) == 2 && sceNetShutdown(client, 1) == 0);
    char partial[8]{};
    Require(sceNetRecv(accepted, partial, sizeof(partial), WaitAll) == 2 && std::memcmp(partial, "xy", 2) == 0);
    for (const int socket : {accepted, client, listener}) Require(sceNetSocketClose(socket) == 0);
}

static void CheckUnboundSocketName() {
    for (const int family : {2, 28}) {
        for (const int type : {1, 2}) {
            const int socket = sceNetSocket("unbound", family, type, type == 1 ? 6 : 17);
            if (socket < 0 && family == 28 && *sceNetErrnoLoc() == 47) continue;
            Require(socket >= 0);
            const std::uint32_t addressSize = family == 2 ? 16 : 28;
            std::array<std::uint8_t, 28> address;
            address.fill(0xa5);
            std::uint32_t size = address.size();
            Require(sceNetGetsockname(socket, address.data(), &size) == 0 && size == addressSize);
            Require(address[0] == addressSize && address[1] == family);
            Require(std::all_of(address.begin() + 2, address.begin() + addressSize, [](auto byte) { return byte == 0; }));
            Require(sceNetSocketClose(socket) == 0);
        }
    }
}

#ifdef _WIN32
static bool ThrowsNonblockingUnimplemented(int descriptor) {
    try {
        sceKernelFcntl(descriptor, 4, 4);
    } catch (const std::runtime_error& error) {
        return std::string(error.what()).rfind("fcntl: changing O_NONBLOCK on a character device is not implemented", 0) == 0;
    }
    return false;
}

static void CheckKernelFcntlKeepsSocketPlaceholder() {
    const int socket = sceNetSocket("kernel-fcntl", 2, 2, 17);
    Require(socket >= 0);
    const int copy = dup_nid_postfix(socket);
    Require(copy >= 0);
    Require(ThrowsNonblockingUnimplemented(socket));
    Require(ThrowsNonblockingUnimplemented(copy));
    Require(close_nid_postfix(copy) == 0);
    Require(sceNetSocketClose(socket) == 0);
}
#endif

static void CheckConnectedDatagramSendto() {
    for (const int family : {2, 28}) {
        const std::uint32_t addressSize = family == 2 ? 16 : 28;
        const int receiver = sceNetSocket("connected-receiver", family, 2, 17);
        if (receiver < 0 && family == 28 && *sceNetErrnoLoc() == 47) continue;
        const int other = sceNetSocket("connected-other", family, 2, 17);
        const int sender = sceNetSocket("connected-sender", family, 2, 17);
        Require(receiver >= 0 && other >= 0 && sender >= 0);
        std::array<std::uint8_t, 28> destination{};
        destination[0] = static_cast<std::uint8_t>(addressSize);
        destination[1] = static_cast<std::uint8_t>(family);
        if (family == 2) {
            destination[4] = 127;
            destination[7] = 1;
        } else {
            destination[23] = 1;
        }
        std::array<std::uint8_t, 28> elsewhere = destination;
        if (sceNetBind_nid_postfix(receiver, destination.data(), addressSize) != 0) {
            Require(family == 28);
            for (const int descriptor : {receiver, other, sender}) Require(sceNetSocketClose(descriptor) == 0);
            continue;
        }
        Require(sceNetBind_nid_postfix(other, elsewhere.data(), addressSize) == 0);
        std::uint32_t size = destination.size();
        Require(sceNetGetsockname(receiver, destination.data(), &size) == 0 && size == addressSize);
        size = elsewhere.size();
        Require(sceNetGetsockname(other, elsewhere.data(), &size) == 0 && size == addressSize);
        Require(sceNetConnect(sender, destination.data(), addressSize) == 0);
        const char payload[] = "connected";
        char received[sizeof(payload)]{};
        for (const auto* target : {&destination, &elsewhere}) {
            Require(Failed(sceNetSendto(sender, payload, sizeof(payload), 0, target->data(), addressSize), 56));
            NetIovec out[] = {{const_cast<char*>(payload), sizeof(payload)}};
            NetMsghdr message{const_cast<std::uint8_t*>(target->data()), addressSize, out, 1, nullptr, 0, 0};
            Require(Failed(sceNetSendmsg(sender, &message, 0), 56));
        }
        Require(Failed(sceNetSendto(sender, reinterpret_cast<const void*>(0x10), 1, 0, destination.data(), addressSize), 14));
        Require(sceNetSendto(sender, payload, sizeof(payload), 0, nullptr, 0) == sizeof(payload));
        Require(sceNetRecvfrom(receiver, received, sizeof(received), 0, nullptr, nullptr) == sizeof(payload));
        Require(std::memcmp(received, payload, sizeof(payload)) == 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        Require(Failed(sceNetRecvfrom(receiver, received, sizeof(received), 0x80, nullptr, nullptr), 35));
        Require(Failed(sceNetRecvfrom(other, received, sizeof(received), 0x80, nullptr, nullptr), 35));
        for (const int descriptor : {receiver, other, sender}) Require(sceNetSocketClose(descriptor) == 0);
    }
}

static void CheckUnboundDatagramReceive() {
    const int waiting = sceNetSocket("unbound-receive", 2, 2, 17);
    const int peer = sceNetSocket("unbound-peer", 2, 2, 17);
    Require(waiting >= 0 && peer >= 0);
    const int timeout = 50000;
    Require(sceNetSetsockopt(waiting, 0xffff, 0x1106, &timeout, sizeof(timeout)) == 0);
    char buffer[16]{};
    NetIovec in[] = {{buffer, sizeof(buffer)}};
    NetMsghdr receive{nullptr, 0, in, 1, nullptr, 0, 0};
    for (int call = 0; call < 3; ++call) {
        const auto start = std::chrono::steady_clock::now();
        const std::int64_t result = call == 0 ? sceNetRecv(waiting, buffer, sizeof(buffer), 0)
            : call == 1 ? sceNetRecvfrom(waiting, buffer, sizeof(buffer), 0, nullptr, nullptr)
                        : sceNetRecvmsg(waiting, &receive, 0);
        Require(Failed(result, 35));
        Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(40));
    }
    const int on = 1;
    const int off = 0;
    Require(sceNetSetsockopt(waiting, 0xffff, 0x1200, &on, sizeof(on)) == 0);
    Require(Failed(sceNetRecvfrom(waiting, buffer, sizeof(buffer), 0, nullptr, nullptr), 35));
    Require(sceNetSetsockopt(waiting, 0xffff, 0x1200, &off, sizeof(off)) == 0);
    const int longTimeout = 2000000;
    Require(sceNetSetsockopt(waiting, 0xffff, 0x1106, &longTimeout, sizeof(longTimeout)) == 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(peer, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(peer, address.data(), &size) == 0);
    auto reply = std::async(std::launch::async, [waiting] {
        char answer[16]{};
        return sceNetRecvfrom(waiting, answer, sizeof(answer), 0, nullptr, nullptr) == 5 && std::strcmp(answer, "pong") == 0;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Require(reply.wait_for(std::chrono::seconds(0)) == std::future_status::timeout);
    Require(sceNetSendto(waiting, "ping", 5, 0, address.data(), address.size()) == 5);
    std::array<std::uint8_t, 16> source{};
    size = source.size();
    Require(sceNetRecvfrom(peer, buffer, sizeof(buffer), 0, source.data(), &size) == 5 && std::strcmp(buffer, "ping") == 0);
    Require(sceNetSendto(peer, "pong", 5, 0, source.data(), size) == 5);
    Require(reply.wait_for(std::chrono::seconds(1)) == std::future_status::ready && reply.get());
    Require(Failed(sceNetBind_nid_postfix(waiting, address.data(), address.size()), 22));
    for (const int descriptor : {waiting, peer}) Require(sceNetSocketClose(descriptor) == 0);
#ifdef _WIN32
    for (const bool abort : {true, false}) {
        const int socket = sceNetSocket("unbound-abort", 2, 2, 17);
        Require(socket >= 0);
        auto waiter = std::async(std::launch::async, [socket] {
            char ignored[4];
            return sceNetRecvfrom(socket, ignored, sizeof(ignored), 0, nullptr, nullptr);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        Require(waiter.wait_for(std::chrono::seconds(0)) == std::future_status::timeout);
        Require((abort ? sceNetSocketAbort(socket, 0) : sceNetSocketClose(socket)) == 0);
        Require(waiter.wait_for(std::chrono::seconds(1)) == std::future_status::ready && waiter.get() < 0);
        if (abort) Require(sceNetSocketClose(socket) == 0);
    }
#endif
}

static void CheckUnboundDatagramShutdown() {
    const int socket = sceNetSocket("unbound-shutdown", 2, 2, 17);
    Require(socket >= 0);
    auto waiter = std::async(std::launch::async, [socket] {
        char ignored[4];
        return sceNetRecvfrom(socket, ignored, sizeof(ignored), 0, nullptr, nullptr);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Require(waiter.wait_for(std::chrono::seconds(0)) == std::future_status::timeout);
    sceNetShutdown(socket, 0);
    Require(waiter.wait_for(std::chrono::seconds(1)) == std::future_status::ready && waiter.get() == 0);
    char buffer[4]{};
    Require(sceNetRecv(socket, buffer, sizeof(buffer), 0) == 0);
    std::array<std::uint8_t, 16> source{};
    NetIovec in[] = {{buffer, sizeof(buffer)}};
    NetMsghdr receive{source.data(), static_cast<std::uint32_t>(source.size()), in, 1, nullptr, 0, 0};
    Require(sceNetRecvmsg(socket, &receive, 0) == 0 && receive.name_length == 0);
#ifdef _WIN32
    std::uint32_t size = source.size();
    Require(sceNetRecvfrom(socket, buffer, sizeof(buffer), 0, source.data(), &size) == 0 && size == 0);
#endif
    Require(sceNetSocketClose(socket) == 0);
#ifdef _WIN32
    const int empty = sceNetSocket("unbound-empty", 2, 2, 17);
    Require(empty >= 0);
    Require(sceNetRecv(empty, buffer, 0, 0) == 0);
    Require(sceNetRecvfrom(empty, buffer, 0, 0, nullptr, nullptr) == 0);
    Require(sceNetSocketClose(empty) == 0);
#endif
}

#ifdef __linux__
static std::future<int> shutdownDuringShutdown;

static void ShutDownAgainAndDisconnect(int socket) {
    GuestSceNetTest::SetShutdownStartForTests_nid_no_patch(nullptr);
    std::promise<void> arrived;
    const auto arrival = arrived.get_future();
    shutdownDuringShutdown = std::async(std::launch::async, [socket, arrived = std::move(arrived)]() mutable {
        arrived.set_value();
        return sceNetShutdown(socket, 0);
    });
    arrival.wait();
    shutdownDuringShutdown.wait_for(std::chrono::milliseconds(200));
    const std::array<std::uint8_t, 16> unspecified{16, 0};
    sceNetConnect(socket, unspecified.data(), unspecified.size());
}

static void CheckConcurrentShutdown() {
    const int peer = sceNetSocket("concurrent-shutdown-peer", 2, 2, 17);
    const int socket = sceNetSocket("concurrent-shutdown", 2, 2, 17);
    Require(peer >= 0 && socket >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    Require(sceNetBind_nid_postfix(peer, address.data(), address.size()) == 0);
    Require(sceNetGetsockname(peer, address.data(), &size) == 0 && sceNetConnect(socket, address.data(), size) == 0);
    std::shared_ptr<void> owner;
    std::uintptr_t native = 0;
    Require(KernelFindSocketNative_nid_no_patch(socket, &owner, &native));
    const auto state = std::static_pointer_cast<KernelSocketPoll::NativeOwner>(owner);
    GuestSceNetTest::SetShutdownStartForTests_nid_no_patch(ShutDownAgainAndDisconnect);
    const int first = sceNetShutdown(socket, 0);
    GuestSceNetTest::SetShutdownStartForTests_nid_no_patch(nullptr);
    Require(first == static_cast<int>(0x80410100u | 57) && shutdownDuringShutdown.valid());
    shutdownDuringShutdown.get();
    Require((state->shutdownFlags.load() & KernelSocketPoll::ReceiveShut) != 0);
    Require(sceNetSocketClose(socket) == 0 && sceNetSocketClose(peer) == 0);
}
#endif

static void CheckUnconnectedDatagramShutdown() {
    const int socket = sceNetSocket("unconnected-shutdown", 2, 2, 17);
    Require(socket >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(socket, address.data(), address.size()) == 0);
    auto waiter = std::async(std::launch::async, [socket] {
        char ignored[4];
        return sceNetRecvfrom(socket, ignored, sizeof(ignored), 0, nullptr, nullptr);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    Require(waiter.wait_for(std::chrono::seconds(0)) == std::future_status::timeout);
    Require(Failed(sceNetShutdown(socket, 0), 57));
    Require(waiter.wait_for(std::chrono::seconds(1)) == std::future_status::ready && waiter.get() == 0);
    char buffer[4]{};
    std::array<std::uint8_t, 16> source{};
    source.fill(0xaa);
    std::uint32_t size = source.size();
    Require(sceNetRecv(socket, buffer, sizeof(buffer), 0) == 0);
    Require(sceNetRecvfrom(socket, buffer, sizeof(buffer), 0, source.data(), &size) == 0 && size == 0);
    Require(sceNetSocketClose(socket) == 0);
}

#ifndef __APPLE__
static void CheckListenerShutdown() {
    const int listener = sceNetSocket("listener-shutdown", 2, 1, 6);
    Require(listener >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 4) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(listener, address.data(), &size) == 0);
    auto waiter = std::async(std::launch::async, [listener] { return Failed(sceNetAccept(listener, nullptr, nullptr), 53); });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    Require(waiter.wait_for(std::chrono::seconds(0)) == std::future_status::timeout);
    Require(Failed(sceNetShutdown(listener, 0), 57));
    Require(waiter.wait_for(std::chrono::seconds(1)) == std::future_status::ready && waiter.get());
#ifdef _WIN32
    const int client = sceNetSocket("listener-shutdown-client", 2, 1, 6);
    Require(client >= 0 && sceNetConnect(client, address.data(), size) == 0);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    int queued = -1;
    do {
        queued = sceNetAccept(listener, nullptr, nullptr);
        if (queued >= 0) break;
        Require(Failed(queued, 53));
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::steady_clock::now() < deadline);
    Require(queued >= 0);
    for (const int descriptor : {queued, client}) Require(sceNetSocketClose(descriptor) == 0);
#endif
    Require(Failed(sceNetAccept(listener, nullptr, nullptr), 53));
    const int nonblocking = 1;
    Require(sceNetSetsockopt(listener, 0xffff, 0x1200, &nonblocking, sizeof(nonblocking)) == 0);
    Require(Failed(sceNetAccept(listener, nullptr, nullptr), 35));
    Require(sceNetSocketClose(listener) == 0);
}
#endif

static void CheckUnboundDatagramLaterAddress() {
    for (const bool connect : {false, true}) {
        const int waiting = sceNetSocket("unbound-later", 2, 2, 17);
        const int peer = sceNetSocket("unbound-later-peer", 2, 2, 17);
        Require(waiting >= 0 && peer >= 0);
        std::array<std::uint8_t, 16> peerAddress{16, 2, 0, 0, 127, 0, 0, 1};
        Require(sceNetBind_nid_postfix(peer, peerAddress.data(), peerAddress.size()) == 0);
        std::uint32_t size = peerAddress.size();
        Require(sceNetGetsockname(peer, peerAddress.data(), &size) == 0);
        auto reply = std::async(std::launch::async, [waiting] {
            char answer[16]{};
            return sceNetRecv(waiting, answer, sizeof(answer), 0) == 5 && std::strcmp(answer, "pong") == 0;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        Require(reply.wait_for(std::chrono::seconds(0)) == std::future_status::timeout);
        std::array<std::uint8_t, 16> waitingAddress{16, 2, 0, 0, 127, 0, 0, 1};
        Require((connect ? sceNetConnect(waiting, peerAddress.data(), peerAddress.size())
                         : sceNetBind_nid_postfix(waiting, waitingAddress.data(), waitingAddress.size())) == 0);
        size = waitingAddress.size();
        Require(sceNetGetsockname(waiting, waitingAddress.data(), &size) == 0);
        Require(sceNetSendto(peer, "pong", 5, 0, waitingAddress.data(), size) == 5);
        Require(reply.wait_for(std::chrono::seconds(1)) == std::future_status::ready && reply.get());
        for (const int descriptor : {waiting, peer}) Require(sceNetSocketClose(descriptor) == 0);
    }
}

static void CheckUnboundDatagramTimeoutAfterAddress() {
    const int waiting = sceNetSocket("unbound-timeout", 2, 2, 17);
    Require(waiting >= 0);
    const int timeout = 500000;
    Require(sceNetSetsockopt(waiting, 0xffff, 0x1106, &timeout, sizeof(timeout)) == 0);
    auto bound = std::async(std::launch::async, [waiting] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
        return sceNetBind_nid_postfix(waiting, address.data(), address.size()) == 0;
    });
    char buffer[4];
    const auto start = std::chrono::steady_clock::now();
    Require(Failed(sceNetRecv(waiting, buffer, sizeof(buffer), 0), 35));
    const auto elapsed = std::chrono::steady_clock::now() - start;
    Require(bound.get());
    Require(elapsed >= std::chrono::milliseconds(450) && elapsed < std::chrono::milliseconds(750));
    Require(sceNetSocketClose(waiting) == 0);
}

static void CheckEmptyEpoll() {
    const int epoll = sceNetEpollCreate("empty-epoll", 0);
    Require(epoll >= 0);
    NetEpollEvent event{};
    Require(sceNetEpollWait(epoll, &event, 1, 0) == 0);
    Require(Failed(sceNetEpollControl(epoll, 4, 0, nullptr), 22));
    Require(Failed(sceNetEpollControl(0x7fff, 4, 0, nullptr), 22));
    NetEpollEvent zeroMask{};
    Require(Failed(sceNetEpollControl(epoll, 1, 0, &zeroMask), 22));
    std::array<std::chrono::steady_clock::duration, 9> elapsed{};
    for (auto& sample : elapsed) {
        const auto start = std::chrono::steady_clock::now();
        Require(sceNetEpollWait(epoll, &event, 1, 1000) == 0);
        sample = std::chrono::steady_clock::now() - start;
        Require(sample >= std::chrono::microseconds(1000));
    }
#ifdef _WIN32
    if (std::getenv("APS5_NO_TIMER_RESOLUTION") == nullptr) {
        std::sort(elapsed.begin(), elapsed.end());
        Require(elapsed[elapsed.size() / 2] < std::chrono::milliseconds(8));
    }
#endif
    Require(sceNetEpollAbort(epoll, 0) == 0);
    Require(Failed(sceNetEpollWait(epoll, &event, 1, 1000), 53));
    Require(sceNetEpollWait(epoll, &event, 1, 0) == 0);
    Require(sceNetEpollDestroy(epoll) == 0);

    for (const bool abort : {true, false}) {
        const int waiting_epoll = sceNetEpollCreate("waiting-epoll", 0);
        Require(waiting_epoll >= 0);
        auto waiter = std::async(std::launch::async, [waiting_epoll, abort] {
            NetEpollEvent ready{};
            Require(Failed(sceNetEpollWait(waiting_epoll, &ready, 1, -1), abort ? 53 : 9));
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        Require((abort ? sceNetEpollAbort(waiting_epoll, 0) : sceNetEpollDestroy(waiting_epoll)) == 0);
        Require(waiter.wait_for(std::chrono::seconds(1)) == std::future_status::ready);
        waiter.get();
        if (abort) Require(sceNetEpollDestroy(waiting_epoll) == 0);
    }
}

static void CheckResolverEpoll() {
    constexpr std::uint32_t in = 0x1, hup = 0x10, descid = 0x10000;
    constexpr int async = 0x1;
    ScopedResolverLookupOverride lookupOverride(LoopbackResolverLookup);
    const int resolver = sceNetResolverCreate("epoll-resolver", 0, 0);
    const int epoll = sceNetEpollCreate("resolver-epoll", 0);
    Require(resolver >= 1024 && resolver < 0x4000 && epoll >= 0x4000);
    const int second = sceNetResolverCreate("second-resolver", 0, 0);
    Require(second > resolver && second < 0x4000);
    Require(sceNetResolverDestroy(second) == 0);
    Require(sceNetResolverCreate("reused-resolver", 0, 0) == second);
    Require(sceNetResolverDestroy(second) == 0);
    NetEpollEvent registration{};
    registration.events = in;
    registration.data.u64 = 0x1234;
    const auto* const unreadable = reinterpret_cast<const NetEpollEvent*>(0x10);
    const auto faults = [&](int op) {
        try {
            sceNetEpollControl(epoll, op, resolver, unreadable);
        } catch (const std::runtime_error& error) {
            return std::strstr(error.what(), "faults on") != nullptr;
        }
        return false;
    };
    Require(faults(1));
    Require(sceNetEpollControl(epoll, 1, resolver, &registration) == 0);
    Require(Failed(sceNetEpollControl(epoll, 1, resolver, &registration), 48));
    Require(faults(2));
    NetEpollEvent ready{};
    Require(sceNetEpollWait(epoll, &ready, 1, 0) == 0);

    std::uint32_t address = 0;
    Require(sceNetResolverStartNtoa(resolver, "guest-sce-net.resolver-epoll", &address, 0, 0, 0) == 0);
    Require(sceNetEpollWait(epoll, &ready, 1, 0) == 0);
    address = 0;
    Require(sceNetResolverStartNtoa(resolver, "guest-sce-net.resolver-epoll", &address, 0, 0, async) == 0);
    Require(address == 0x0100007fu);
    Require(Failed(sceNetEpollWait(epoll, reinterpret_cast<NetEpollEvent*>(0x10), 1, 0), 14));
    Require(sceNetEpollWait(epoll, &ready, 1, 0) == 1);
    Require(ready.events == (in | descid) && ready.ident == static_cast<std::uint64_t>(resolver) && ready.data.u64 == 0x1234 && ready.reserved == 0);
    Require(sceNetEpollWait(epoll, &ready, 1, 0) == 0);

    Require(sceNetResolverStartNtoa(resolver, "guest-sce-net.unknown", &address, 0, 0, async) == 0);
    int status = 0;
    Require(sceNetResolverGetError(resolver, &status) == 0 && status == static_cast<int>(0x804101E1u));
    Require(sceNetEpollWait(epoll, &ready, 1, 0) == 1 && ready.events == (in | descid));

    auto waiter = std::async(std::launch::async, [epoll] {
        NetEpollEvent woken{};
        return std::make_pair(sceNetEpollWait(epoll, &woken, 1, -1), woken.events);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Require(waiter.wait_for(std::chrono::milliseconds(0)) == std::future_status::timeout);
    Require(sceNetResolverStartNtoa(resolver, "guest-sce-net.resolver-epoll", &address, 0, 0, async) == 0);
    Require(waiter.wait_for(std::chrono::seconds(1)) == std::future_status::ready);
    Require(waiter.get() == std::make_pair(1, in | descid));

    const int writer = sceNetEpollCreate("resolver-writer", 0);
    registration.events = 0x2;
    Require(sceNetEpollControl(writer, 1, resolver, &registration) == 0);
    Require(sceNetResolverStartNtoa(resolver, "guest-sce-net.resolver-epoll", &address, 0, 0, async) == 0);
    Require(sceNetEpollWait(writer, &ready, 1, 0) == 0);
    Require(sceNetEpollControl(writer, 3, resolver, nullptr) == 0);
    Require(Failed(sceNetEpollControl(writer, 3, resolver, nullptr), 2));
    Require(sceNetEpollDestroy(writer) == 0);
    Require(sceNetEpollWait(epoll, &ready, 1, 0) == 1);

    auto aborted = std::async(std::launch::async, [resolver, &address] {
        return sceNetResolverStartNtoa(resolver, "guest-sce-net.resolver-blocked", &address, 0, 0, async);
    });
    while (blockedResolverLookup != 1) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(sceNetResolverAbort(resolver, 0) == 0);
    Require(aborted.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
    blockedResolverLookup = 0;
    Require(aborted.get() == 0);
    Require(sceNetResolverGetError(resolver, &status) == 0 && status == static_cast<int>(0x80410104u));
    Require(sceNetEpollWait(epoll, &ready, 1, 0) == 1 && ready.events == (in | descid | hup));

    Require(sceNetResolverDestroy(resolver) == 0);
    Require(sceNetEpollWait(epoll, &ready, 1, 0) == 0);
    Require(Failed(sceNetEpollControl(epoll, 1, resolver, &registration), 9));

    Require(sceNetResolverCreate("old-resolver", 0, 0) == resolver);
    auto pending = std::async(std::launch::async, [resolver, &address] {
        return sceNetResolverStartNtoa(resolver, "guest-sce-net.resolver-blocked", &address, 0, 0, async);
    });
    while (blockedResolverLookup != 1) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(sceNetResolverDestroy(resolver) == 0);
    const int replacement = sceNetResolverCreate("replacement", 0, 0);
    Require(replacement == resolver);
    registration.events = in;
    Require(sceNetEpollControl(epoll, 1, replacement, &registration) == 0);
    blockedResolverLookup = 0;
    Require(pending.get() == 0);
    Require(sceNetEpollWait(epoll, &ready, 1, 0) == 0);
    Require(sceNetResolverAbort(replacement, 1) == 0);
    Require(Failed(sceNetResolverStartNtoa(replacement, "guest-sce-net.resolver-epoll", &address, 0, 0, 0), 4));
    Require(sceNetResolverStartNtoa(replacement, "guest-sce-net.resolver-epoll", &address, 0, 0, async) == 0);
    Require(sceNetEpollWait(epoll, &ready, 1, 0) == 1 && ready.events == (in | descid));
    Require(sceNetResolverDestroy(replacement) == 0);
    Require(sceNetEpollDestroy(epoll) == 0);

    const auto abortAndDestroy = [](auto lookup) {
        const int blocked = sceNetResolverCreate("blocked-resolver", 0, 0);
        Require(blocked >= 0);
        auto running = std::async(std::launch::async, [&lookup, blocked] {
            const int result = lookup(blocked);
            return std::make_pair(result, *sceNetErrnoLoc());
        });
        while (blockedResolverLookup != 1) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        Require(sceNetResolverAbort(blocked, 0) == 0);
        Require(sceNetResolverDestroy(blocked) == 0);
        Require(running.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
        blockedResolverLookup = 0;
        Require(running.get() == std::make_pair(static_cast<int>(0x80410104u), 4));
    };
    address = 0xA5A5A5A5u;
    abortAndDestroy([&address](int blocked) {
        return sceNetResolverStartNtoa(blocked, "guest-sce-net.resolver-blocked", &address, 0, 0, 0);
    });
    Require(address == 0xA5A5A5A5u);
    ScopedResolverReverseLookupOverride reverseOverride(BlockedReverseLookup);
    std::array<char, 16> name{'Z'};
    abortAndDestroy([&name](int blocked) {
        const std::array<std::uint8_t, 4> loopback{127, 0, 0, 1};
        return sceNetResolverStartAton(blocked, loopback.data(), name.data(), static_cast<int>(name.size()), 0, 0, 0);
    });
    Require(name[0] == 'Z');
}

static void CheckRejectedArguments() {
    Require(Failed(sceNetEpollCreate(nullptr, 0), 22));
    for (const int flags : {1, 0x10000, -1}) Require(Failed(sceNetEpollCreate("rejected-epoll", flags), 22));

    std::array<std::uint8_t, 6> untouched{};
    untouched.fill(0xA5);
    NetEtherAddr mac{};
    std::memcpy(mac.data, untouched.data(), untouched.size());
    for (const int flags : {1, 0x10000, -1}) {
        Require(Failed(sceNetGetMacAddress(&mac, flags), 22));
        Require(std::memcmp(mac.data, untouched.data(), untouched.size()) == 0);
    }
    Require(Failed(sceNetGetMacAddress(nullptr, 1), 22));
    Require(Failed(sceNetGetMacAddress(reinterpret_cast<NetEtherAddr*>(std::uintptr_t{0x10}), 0), 14));
    Require(sceNetGetMacAddress(&mac, 0) == 0);
    Require(std::memcmp(mac.data, "\x02\x50\x53\x35\x00\x01", sizeof(mac.data)) == 0);

    for (const int flags : {1, 0x10000, -1}) Require(Failed(sceNetResolverCreate("rejected-resolver", 0, flags), 22));

    std::array<std::uint8_t, 4> ipv4{};
    const int resolver = sceNetResolverCreate("rejected-ntoa", 0, 0);
    Require(resolver >= 0);
    void* mapping = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapping, 2 * PS5_PAGE_SIZE, 3, 0) == 0 && mapping != nullptr);
    auto* boundary = static_cast<char*>(mapping) + PS5_PAGE_SIZE;
    auto* hostname = boundary - 16;
    std::memset(hostname, 'x', 16);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(boundary), PS5_PAGE_SIZE) == 0);
    Require(Failed(sceNetResolverStartNtoa(resolver, hostname, ipv4.data(), 0, 0, 0), 14));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), PS5_PAGE_SIZE) == 0);
    Require(Failed(sceNetResolverStartNtoa(resolver, reinterpret_cast<const char*>(0x10), ipv4.data(), 0, 0, 0), 14));
    int lookupError = 0;
    Require(sceNetResolverGetError(resolver, &lookupError) == 0 && lookupError == static_cast<int>(0x8041010Eu));
    const std::string overlongHostname(NI_MAXHOST, 'a');
    Require(Failed(sceNetResolverStartNtoa(resolver, overlongHostname.c_str(), ipv4.data(), 0, 0, 0), 63));
    Require(sceNetResolverGetError(resolver, &lookupError) == 0 && lookupError == static_cast<int>(0x8041013Fu));
    Require(sceNetResolverAbort(resolver, 1) == 0);
    Require(Failed(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), -1, 1, 0), 22));
    Require(Failed(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), 5000000, -1, 0), 22));
    for (const int flags : {2, 0x20000, 0x10003, static_cast<int>(0x80000000u), -1})
        Require(Failed(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), 5000000, 1, flags), 22));
    Require(Failed(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), 5000000, 1, 0), 4));
    Require(sceNetResolverDestroy(resolver) == 0);

    Require(Failed(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), -1, 0, 0), 22));
    Require(Failed(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), 0, -1, 0), 22));
    Require(Failed(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), 0, 0, 2), 22));
    for (const int timeout : {1, 999999})
        Require(Failed(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), timeout, 0, 0), 22));
    for (const int timeout : {1000000, 0x7fffffff})
        Require(Failed(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), timeout, 0, 0), 9));
    for (const int flags : {0, 1, 0x10000, 0x10001})
        Require(Failed(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), 0, 0, flags), 9));
}

static void CheckDontWait() {
    constexpr int DontWait = 0x80;
    constexpr int Peek = 0x2;
    const int receiver = sceNetSocket("dontwait-receiver", 2, 2, 17);
    const int sender = sceNetSocket("dontwait-sender", 2, 2, 17);
    Require(receiver >= 0 && sender >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(receiver, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(receiver, address.data(), &size) == 0);
    const int timeout = 2000000;
    Require(sceNetSetsockopt(receiver, 0xffff, 0x1106, &timeout, sizeof(timeout)) == 0);
    char buffer[16]{};
    NetIovec in[] = {{buffer, sizeof(buffer)}};
    NetMsghdr receive{nullptr, 0, in, 1, nullptr, 0, 0};
    const auto start = std::chrono::steady_clock::now();
    const int unbound = sceNetSocket("dontwait-unbound", 2, 2, 17);
    Require(unbound >= 0);
    const auto unboundStart = std::chrono::steady_clock::now();
    Require(Failed(sceNetRecv(unbound, buffer, sizeof(buffer), DontWait), 35));
    Require(Failed(sceNetRecvfrom(unbound, buffer, sizeof(buffer), DontWait, nullptr, nullptr), 35));
    Require(Failed(sceNetRecvmsg(unbound, &receive, DontWait), 35));
    Require(std::chrono::steady_clock::now() - unboundStart < std::chrono::seconds(1));
    Require(sceNetSocketClose(unbound) == 0);
    Require(Failed(sceNetRecv(receiver, buffer, sizeof(buffer), DontWait), 35));
    Require(Failed(sceNetRecvfrom(receiver, buffer, sizeof(buffer), DontWait, nullptr, nullptr), 35));
    Require(Failed(sceNetRecvmsg(receiver, &receive, DontWait), 35));
    Require(Failed(sceNetRecv(receiver, buffer, sizeof(buffer), DontWait | Peek), 35));
    Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(1));
    const char datagram[] = "nowait";
    Require(sceNetSendto(sender, datagram, sizeof(datagram), DontWait, address.data(), address.size()) == sizeof(datagram));
    Require(sceNetRecvfrom(receiver, buffer, sizeof(buffer), Peek, nullptr, nullptr) == sizeof(datagram));
    std::memset(buffer, 0, sizeof(buffer));
    Require(sceNetRecv(receiver, buffer, sizeof(buffer), DontWait | Peek) == sizeof(datagram) && std::strcmp(buffer, datagram) == 0);
    std::memset(buffer, 0, sizeof(buffer));
    Require(sceNetRecv(receiver, buffer, sizeof(buffer), DontWait) == sizeof(datagram) && std::strcmp(buffer, datagram) == 0);
    Require(sceNetConnect(sender, address.data(), address.size()) == 0);
    Require(sceNetSend(sender, datagram, sizeof(datagram), DontWait) == sizeof(datagram));
    Require(sceNetRecvmsg(receiver, &receive, 0) == sizeof(datagram) && std::strcmp(buffer, datagram) == 0);
    Require(Failed(sceNetRecv(receiver, buffer, sizeof(buffer), DontWait), 35));
    Require(Failed(sceNetRecv(receiver, buffer, sizeof(buffer), 0x1), 45));
    Require(Failed(sceNetSend(sender, "x", 1, Peek), 45));
    Require(sceNetSocketClose(receiver) == 0 && sceNetSocketClose(sender) == 0);
}

static void CheckNoSignal() {
    constexpr int NoSignal = 0x20000;
    constexpr int DontWait = 0x80;
    const int listener = sceNetSocket("nosignal-listener", 2, 1, 6);
    Require(listener >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0);
    Require(sceNetListen(listener, 1) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(listener, address.data(), &size) == 0);
    const int client = sceNetSocket("nosignal-client", 2, 1, 6);
    Require(client >= 0);
    Require(sceNetConnect(client, address.data(), address.size()) == 0);
    const int accepted = sceNetAccept(listener, nullptr, nullptr);
    Require(accepted >= 0);
    char reply[] = "nosignal reply";
    Require(sceNetSend(accepted, reply, 4, NoSignal) == 4);
    Require(sceNetSendto(accepted, reply + 4, 4, NoSignal | DontWait, nullptr, 0) == 4);
    NetIovec out[] = {{reply + 8, sizeof(reply) - 8}};
    NetMsghdr message{nullptr, 0, out, 1, nullptr, 0, 0};
    Require(sceNetSendmsg(accepted, &message, NoSignal) == static_cast<std::int64_t>(sizeof(reply) - 8));
    char received[sizeof(reply)]{};
    std::size_t total = 0;
    while (total < sizeof(reply)) {
        const auto count = sceNetRecv(client, received + total, sizeof(received) - total, 0);
        Require(count > 0);
        total += static_cast<std::size_t>(count);
    }
    Require(std::memcmp(received, reply, sizeof(reply)) == 0);
    Require(Failed(sceNetSend(accepted, reply, 1, NoSignal | 0x2), 45));
    Require(sceNetShutdown(accepted, 1) == 0);
    Require(Failed(sceNetSend(accepted, reply, 1, NoSignal), 32));
    Require(Failed(sceNetSendto(accepted, reply, 1, NoSignal, nullptr, 0), 32));
    Require(sceNetSocketClose(client) == 0 && sceNetSocketClose(accepted) == 0 && sceNetSocketClose(listener) == 0);
}

static void CheckReceiveTimeout(int receiver, int sender, const std::array<std::uint8_t, 16>& address) {
    const KernelTimeval timeout{0, 50000};
    Require(sceNetSetsockopt(receiver, 0xffff, 0x1006, &timeout, sizeof(timeout)) == 0);
    int microseconds = -1;
    std::uint32_t length = sizeof(microseconds);
    Require(sceNetGetsockopt(receiver, 0xffff, 0x1106, &microseconds, &length) == 0 && microseconds == 50000);
    char buffer[8]{};
    std::array<std::uint8_t, 16> source{};
    std::uint32_t size = source.size();
    NetIovec in[] = {{buffer, sizeof(buffer)}};
    NetMsghdr receive{source.data(), static_cast<std::uint32_t>(source.size()), in, 1, nullptr, 0, 0};
    Require(Failed(sceNetRecv(receiver, buffer, sizeof(buffer), 0), 35));
    Require(Failed(sceNetRecvfrom(receiver, buffer, sizeof(buffer), 0, source.data(), &size), 35));
    Require(Failed(sceNetRecvmsg(receiver, &receive, 0), 35));
    const char datagram[] = "late";
    Require(sceNetSendto(sender, datagram, sizeof(datagram), 0, address.data(), address.size()) == sizeof(datagram));
    Require(sceNetRecv(receiver, buffer, sizeof(buffer), 0) == sizeof(datagram) && std::strcmp(buffer, datagram) == 0);
    const KernelTimeval disabled{0, 0};
    Require(sceNetSetsockopt(receiver, 0xffff, 0x1006, &disabled, sizeof(disabled)) == 0);
}

static void CheckStreamReceiveTimeout() {
    const int listener = sceNetSocket("stream-timeout", 2, 1, 6);
    Require(listener >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 1) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(listener, address.data(), &size) == 0);
    const int client = sceNetSocket("stream-timeout-client", 2, 1, 6);
    Require(client >= 0 && sceNetConnect(client, address.data(), address.size()) == 0);
    const int accepted = sceNetAccept(listener, nullptr, nullptr);
    Require(accepted >= 0);
    const KernelTimeval timeout{0, 50000};
    Require(sceNetSetsockopt(client, 0xffff, 0x1006, &timeout, sizeof(timeout)) == 0);
    char buffer[8]{};
    NetIovec in[] = {{buffer, sizeof(buffer)}};
    NetMsghdr receive{nullptr, 0, in, 1, nullptr, 0, 0};
    const auto start = std::chrono::steady_clock::now();
    Require(Failed(sceNetRecv(client, buffer, sizeof(buffer), 0), 35));
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(40));
    Require(Failed(sceNetRecvfrom(client, buffer, sizeof(buffer), 0, nullptr, nullptr), 35));
    Require(Failed(sceNetRecvmsg(client, &receive, 0), 35));
    const char payload[] = "late";
    Require(sceNetSend(accepted, payload, sizeof(payload), 0) == sizeof(payload));
    Require(sceNetRecv(client, buffer, sizeof(buffer), 0) == sizeof(payload) && std::strcmp(buffer, payload) == 0);
    Require(sceNetSend(client, payload, sizeof(payload), 0) == sizeof(payload));
    std::memset(buffer, 0, sizeof(buffer));
    Require(sceNetRecv(accepted, buffer, sizeof(buffer), 0) == sizeof(payload) && std::strcmp(buffer, payload) == 0);
    for (const int descriptor : {client, accepted, listener}) Require(sceNetSocketClose(descriptor) == 0);
}

static void CheckConnectTimeout() {
    const int listener = sceNetSocket("connect-timeout", 2, 1, 6);
    Require(listener >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 1) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(listener, address.data(), &size) == 0);
    const int client = sceNetSocket("connect-timeout-client", 2, 1, 6);
    Require(client >= 0);
    int value = -1;
    std::uint32_t length = sizeof(value);
    Require(sceNetGetsockopt(client, 0xffff, 0x1109, &value, &length) == 0 && length == sizeof(value) && value == 0);
    const int negative = -1;
    Require(Failed(sceNetSetsockopt(client, 0xffff, 0x1109, &negative, sizeof(negative)), 22));
    const int one = 1;
    Require(sceNetSetsockopt(client, 0xffff, 0x1109, &one, sizeof(one)) == 0);
    value = -1;
    length = sizeof(value);
    Require(sceNetGetsockopt(client, 0xffff, 0x1109, &value, &length) == 0 && length == sizeof(value) && value == 1000);
    const int boundary = 2147482648;
    Require(sceNetSetsockopt(client, 0xffff, 0x1109, &boundary, sizeof(boundary)) == 0);
    value = -1;
    length = sizeof(value);
    Require(sceNetGetsockopt(client, 0xffff, 0x1109, &value, &length) == 0 && length == sizeof(value) && value == 2147483000);
    const int above = 2147482649;
    Require(sceNetSetsockopt(client, 0xffff, 0x1109, &above, sizeof(above)) == 0);
    value = -1;
    length = sizeof(value);
    Require(sceNetGetsockopt(client, 0xffff, 0x1109, &value, &length) == 0 && length == sizeof(value) && value == 2147483647);
    const int timeout = 1500000;
    Require(sceNetSetsockopt(client, 0xffff, 0x1109, &timeout, sizeof(timeout)) == 0);
    Require(sceNetGetsockopt(client, 0xffff, 0x1109, &value, &length) == 0 && length == sizeof(value) && value == timeout);
    Require(sceNetConnect(client, address.data(), address.size()) == 0);
    const int accepted = sceNetAccept(listener, nullptr, nullptr);
    Require(accepted >= 0);
    const int receiveTimeout = 50000;
    Require(sceNetSetsockopt(client, 0xffff, 0x1106, &receiveTimeout, sizeof(receiveTimeout)) == 0);
    char buffer[8]{};
    const auto start = std::chrono::steady_clock::now();
    Require(Failed(sceNetRecv(client, buffer, sizeof(buffer), 0), 35));
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(40));
    Require(sceNetSocketClose(accepted) == 0 && sceNetSocketClose(listener) == 0);
    const int closed = sceNetSocket("connect-timeout-closed", 2, 1, 6);
    std::array<std::uint8_t, 16> closedAddress{16, 2, 0, 0, 127, 0, 0, 1};
    Require(closed >= 0 && sceNetBind_nid_postfix(closed, closedAddress.data(), closedAddress.size()) == 0);
    size = closedAddress.size();
    Require(sceNetGetsockname(closed, closedAddress.data(), &size) == 0);
    const int refused = sceNetSocket("connect-timeout-refused", 2, 1, 6);
    Require(refused >= 0 && sceNetSetsockopt(refused, 0xffff, 0x1109, &timeout, sizeof(timeout)) == 0);
    Require(Failed(sceNetConnect(refused, closedAddress.data(), closedAddress.size()), 61));
    for (const int descriptor : {client, refused, closed}) Require(sceNetSocketClose(descriptor) == 0);
}

static void CheckConnectTimeoutExpiry() {
    const int listener = sceNetSocket("connect-expiry", 2, 1, 6);
    Require(listener >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 0) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(listener, address.data(), &size) == 0);
    const int timeout = 100000;
    std::vector<int> queued;
    int pending = -1;
    int result = 0;
    bool threw = false;
    auto waited = std::chrono::steady_clock::duration::zero();
    const auto report = [&](const char* problem) {
        std::fprintf(stderr, "connect timeout expiry: %s after %zu completed connects (last result 0x%x, threw %d, %lld ms)\n", problem,
            queued.size(), static_cast<unsigned>(result), threw ? 1 : 0,
            static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(waited).count()));
    };
    while (pending < 0) {
        if (queued.size() == 64) report("no connect stayed pending");
        Require(queued.size() < 64);
        const int client = sceNetSocket("connect-expiry-client", 2, 1, 6);
        Require(client >= 0 && sceNetSetsockopt(client, 0xffff, 0x1109, &timeout, sizeof(timeout)) == 0);
        const auto start = std::chrono::steady_clock::now();
        auto attempt = std::async(std::launch::async, [client, &address] {
            return sceNetConnect(client, address.data(), address.size());
        });
        const bool returned = attempt.wait_for(std::chrono::seconds(5)) == std::future_status::ready;
        waited = std::chrono::steady_clock::now() - start;
        if (!returned) report("sceNetConnect did not return");
        Require(returned);
        threw = false;
        try {
            result = attempt.get();
        } catch (const std::runtime_error&) {
            threw = true;
        }
        if (threw || result != 0) {
            pending = client;
        } else {
            queued.push_back(client);
        }
    }
    if (waited < std::chrono::milliseconds(80)) report("the pending connect returned before its timeout");
    Require(waited >= std::chrono::milliseconds(80));
    if (threw || result != static_cast<int>(0x80410123)) report("the expired connect did not return EAGAIN");
    Require(!threw && result == static_cast<int>(0x80410123));
    Require(Failed(sceNetConnect(pending, address.data(), address.size()), 48));
    for (int retry = 0; retry < 3; ++retry) {
        Require(Failed(sceNetConnect(pending, address.data(), address.size()), 48));
    }
    int value = -1;
    std::uint32_t length = sizeof(value);
    Require(sceNetGetsockopt(pending, 0xffff, 0x1200, &value, &length) == 0 && value == 0);
    Require(sceNetGetsockopt(pending, 0xffff, 0x1007, &value, &length) == 0 && value == 0);
#ifndef _WIN32
    const int receiveTimeout = 50000;
    Require(sceNetSetsockopt(pending, 0xffff, 0x1106, &receiveTimeout, sizeof(receiveTimeout)) == 0);
    char buffer[8]{};
    const auto start = std::chrono::steady_clock::now();
    Require(Failed(sceNetRecv(pending, buffer, sizeof(buffer), 0), 35));
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(40));
#endif
    Require(sceNetSocketClose(pending) == 0);
    for (const int descriptor : queued) Require(sceNetSocketClose(descriptor) == 0);
    Require(sceNetSocketClose(listener) == 0);
}

#ifdef _WIN32
static void CheckConnectEndsWithItsSocket(bool close, bool abortedBefore = false) {
    const int listener = sceNetSocket("connect-abort", 2, 1, 6);
    Require(listener >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 0) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(listener, address.data(), &size) == 0);
    std::vector<int> queued;
    for (;;) {
        Require(queued.size() < 64);
        const int client = sceNetSocket("connect-abort-client", 2, 1, 6);
        Require(client >= 0);
        if (abortedBefore) Require(sceNetSocketAbort(client, 0) == 0);
        auto attempt = std::async(std::launch::async, [client, &address] { return sceNetConnect(client, address.data(), address.size()); });
        if (attempt.wait_for(std::chrono::milliseconds(150)) == std::future_status::ready) {
            Require(attempt.get() == 0);
            queued.push_back(client);
            continue;
        }
        const auto start = std::chrono::steady_clock::now();
        Require((close ? sceNetSocketClose(client) : sceNetSocketAbort(client, 0)) == 0);
        Require(attempt.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
        const int result = attempt.get();
        const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
        std::fprintf(stderr, "blocking connect after %s: 0x%x, %lld ms\n", close ? "close" : "abort", static_cast<unsigned>(result), static_cast<long long>(waited.count()));
        Require(result == static_cast<int>(0x80410135) && waited < std::chrono::milliseconds(1000));
        if (!close) Require(sceNetSocketClose(client) == 0);
        break;
    }
    for (const int descriptor : queued) Require(sceNetSocketClose(descriptor) == 0);
    Require(sceNetSocketClose(listener) == 0);
}
#endif

#ifdef _WIN32
static bool AcceptEndsWithItsSocket(bool close, bool abortedBefore) {
    const int listener = sceNetSocket("accept-abort", 2, 1, 6);
    Require(listener >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0);
    if (abortedBefore) Require(sceNetSocketAbort(listener, 0) == 0);
    Require(sceNetListen(listener, 1) == 0);
    std::promise<void> accepting;
    auto waiter = std::async(std::launch::async, [&] {
        accepting.set_value();
        return sceNetAccept(listener, nullptr, nullptr);
    });
    accepting.get_future().wait();
    Require(waiter.wait_for(std::chrono::milliseconds(150)) == std::future_status::timeout);
    if (close) Require(sceNetSocketClose(listener) == 0);
    bool ended = false;
    for (int attempt = 0; attempt < 20 && !ended; ++attempt) {
        if (!close) Require(sceNetSocketAbort(listener, 0) == 0);
        ended = waiter.wait_for(std::chrono::milliseconds(100)) == std::future_status::ready;
    }
    if (!ended) {
        std::fprintf(stderr, "blocking accept still waits 2 s after %s\n", close ? "close" : "abort");
        std::_Exit(1);
    }
    const int result = waiter.get();
    if (close && result == static_cast<int>(0x80410109)) return false;
    Require(result == static_cast<int>(0x80410135));
    if (!close) Require(sceNetSocketClose(listener) == 0);
    return true;
}

static void CheckAcceptEndsWithItsSocket(bool close, bool abortedBefore = false) {
    for (int attempt = 0; attempt < 5; ++attempt)
        if (AcceptEndsWithItsSocket(close, abortedBefore)) return;
    Require(false);
}
#endif

static void CheckMicrosecondTimeouts(int receiver) {
    const int receiveTimeout = 50000;
    const int sendTimeout = 70000;
    Require(sceNetSetsockopt(receiver, 0xffff, 0x1106, &receiveTimeout, sizeof(receiveTimeout)) == 0);
    Require(sceNetSetsockopt(receiver, 0xffff, 0x1105, &sendTimeout, sizeof(sendTimeout)) == 0);
    for (const auto [option, expected] : {std::array{0x1106, receiveTimeout}, std::array{0x1105, sendTimeout}}) {
        int value = -1;
        std::uint32_t size = sizeof(value);
        Require(sceNetGetsockopt(receiver, 0xffff, option, &value, &size) == 0 && size == sizeof(value) && value == expected);
    }
    char buffer[8]{};
    Require(Failed(sceNetRecv(receiver, buffer, sizeof(buffer), 0), 35));
    const int disabled = 0;
    Require(sceNetSetsockopt(receiver, 0xffff, 0x1106, &disabled, sizeof(disabled)) == 0);
    Require(sceNetSetsockopt(receiver, 0xffff, 0x1105, &disabled, sizeof(disabled)) == 0);
}

static void CheckMessages(int receiver, int sender, const std::array<std::uint8_t, 16>& address) {
    char head[] = "scatter ";
    char tail[] = "gather";
    NetIovec out[] = {{head, 8}, {nullptr, 0}, {tail, 6}};
    std::array<std::uint8_t, 16> destination = address;
    NetMsghdr send{destination.data(), 16, out, 3, nullptr, 0, 0};
    Require(sceNetSendmsg(sender, &send, 0) == 14);

    char first[5]{};
    char second[20]{};
    NetIovec in[] = {{first, sizeof(first)}, {second, sizeof(second)}};
    std::array<std::uint8_t, 28> source{};
    char control[16]{};
    NetMsghdr receive{source.data(), static_cast<std::uint32_t>(source.size()), in, 2, control, sizeof(control), -1};
    Require(sceNetRecvmsg(receiver, &receive, 2) == 14);
    Require(std::memcmp(first, "scatt", 5) == 0 && std::memcmp(second, "er gather", 9) == 0);
    Require(receive.flags == 2 && receive.control_length == 0 && receive.name_length == 16);
    Require(source[0] == 16 && source[1] == 2 && source[4] == 127 && source[7] == 1);
    std::memset(second, 0, sizeof(second));
    receive.iov_length = 1;
    receive.flags = -1;
    Require(sceNetRecvmsg(receiver, &receive, 0) == 5);
    Require(receive.flags == 0x10 && std::memcmp(first, "scatt", 5) == 0 && second[0] == 0);

    NetMsghdr bad = send;
    Require(Failed(sceNetSendmsg(sender, nullptr, 0), 14));
    Require(Failed(sceNetRecvmsg(receiver, nullptr, 0), 14));
    Require(Failed(sceNetRecvmsg(receiver, reinterpret_cast<NetMsghdr*>(0x10), 0), 14));
    bad.iov_length = -1;
    Require(Failed(sceNetSendmsg(sender, &bad, 0), 40));
    bad.iov_length = 1025;
    Require(Failed(sceNetRecvmsg(receiver, &bad, 0), 40));
    bad.iov_length = 1;
    bad.iov = nullptr;
    Require(Failed(sceNetSendmsg(sender, &bad, 0), 14));
    bad.iov = reinterpret_cast<NetIovec*>(0x10);
    Require(Failed(sceNetRecvmsg(receiver, &bad, 0), 14));
    NetIovec hole[] = {{nullptr, 1}};
    bad.iov = hole;
    Require(Failed(sceNetRecvmsg(receiver, &bad, 0), 14));
    NetIovec huge[] = {{head, 0x7fffffff}, {tail, 1}};
    bad.iov = huge;
    bad.iov_length = 2;
    Require(Failed(sceNetSendmsg(sender, &bad, 0), 22));
    Require(Failed(sceNetRecvmsg(receiver, &receive, 1), 45));
    Require(Failed(sceNetSendmsg(sender, &send, 1), 45));
    Require(Failed(sceNetRecvmsg(12345, &receive, 0), 9));
    Require(Failed(sceNetSendmsg(12345, &send, 0), 9));
    NetMsghdr with_control = send;
    with_control.control = control;
    with_control.control_length = sizeof(control);
    bool threw = false;
    try {
        sceNetSendmsg(sender, &with_control, 0);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw);
}

static void CheckOverlappingReceiveVectors(int receiver, int sender, const std::array<std::uint8_t, 16>& address) {
    constexpr std::size_t page = 0x4000;
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &physical) == 0);
    void* blocked = nullptr;
    Require(sceKernelMapDirectMemory(&blocked, page, 3, 0, physical, 0) == 0);
    Require(sceKernelMprotect(blocked, page, 0) == 0);
    char tail[4]{};
    NetIovec vectors[2]{};
    vectors[1] = {tail, sizeof(tail)};
    vectors[0] = {&vectors[1], sizeof(NetIovec)};
    const NetIovec redirect{blocked, sizeof(tail)};
    char payload[sizeof(NetIovec) + sizeof(tail)];
    std::memcpy(payload, &redirect, sizeof(redirect));
    std::memcpy(payload + sizeof(redirect), "tail", sizeof(tail));
    std::array<std::uint8_t, 16> destination = address;
    Require(sceNetSendto(sender, payload, sizeof(payload), 0, destination.data(), destination.size()) == sizeof(payload));
    std::array<std::uint8_t, 16> source{};
    NetMsghdr message{source.data(), static_cast<std::uint32_t>(source.size()), vectors, 2, nullptr, 0, -1};
    Require(sceNetRecvmsg(receiver, &message, 0) == sizeof(payload));
    Require(std::memcmp(tail, "tail", sizeof(tail)) == 0);
    Require(std::memcmp(&vectors[1], &redirect, sizeof(redirect)) == 0);
    Require(message.iov == vectors && message.iov_length == 2 && message.flags == 0 && message.name_length == 16);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(blocked), page) == 0);
    Require(sceKernelReleaseDirectMemory(physical, page) == 0);
}

static void CheckEmptyReceiveVectors(int receiver, int sender, const std::array<std::uint8_t, 16>& address) {
    std::array<std::uint8_t, 16> destination = address;
    GuestPollDescriptor readable{receiver, 1, 0};
    Require(poll_nid_postfix(&readable, 1, 0) == 0 && readable.revents == 0);
    Require(sceNetSendto(sender, "x", 1, 0, destination.data(), destination.size()) == 1);
    Require(poll_nid_postfix(&readable, 1, 1000) == 1 && readable.revents == 1);
    std::array<std::uint8_t, 16> source{};
    NetMsghdr message{source.data(), static_cast<std::uint32_t>(source.size()), nullptr, 0, nullptr, 0, -1};
    Require(sceNetRecvmsg(receiver, &message, 0) == 0);
    Require(message.iov == nullptr && message.iov_length == 0 && message.flags == 0x10 && message.name_length == 16);
    Require(source[0] == 16 && source[1] == 2 && source[4] == 127 && source[7] == 1);
}

static void CheckRecvmsgNameFaults() {
#if defined(_WIN32)
    {
        const int unbound = sceNetSocket("recvmsg-name-unbound", 2, 2, 17);
        Require(unbound >= 0);
        const int unboundNonblocking = 1;
        Require(sceNetSetsockopt(unbound, 0xffff, 0x1200, &unboundNonblocking, sizeof(unboundNonblocking)) == 0);
        NetMsghdr unboundMessage{reinterpret_cast<void*>(0x10), 16, nullptr, 0, nullptr, 123, -1};
        Require(sceNetRecvmsg(unbound, &unboundMessage, 0) == 0);
        Require(unboundMessage.name_length == 0 && unboundMessage.flags == 0 && unboundMessage.control_length == 0,
            "unbound receive without vectors returns zero and leaves the message empty");
        Require(sceNetSocketClose(unbound) == 0);
    }
#endif
    constexpr std::size_t page = 0x4000;
    const int receiver = sceNetSocket("recvmsg-name-receiver", 2, 2, 17);
    const int sender = sceNetSocket("recvmsg-name-sender", 2, 2, 17);
    Require(receiver >= 0 && sender >= 0);
    const int nonblocking = 1;
    Require(sceNetSetsockopt(receiver, 0xffff, 0x1200, &nonblocking, sizeof(nonblocking)) == 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(receiver, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(receiver, address.data(), &size) == 0);
    std::array<std::uint8_t, 16> destination = address;
    const char payload[] = "recvmsg-name";
    const auto send = [&] {
        Require(sceNetSendto(sender, payload, sizeof(payload), 0, destination.data(), destination.size()) == sizeof(payload));
    };
    const auto waitForPacket = [&] {
        char peek[sizeof(payload)]{};
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        std::int64_t result = -1;
        do {
            result = sceNetRecv(receiver, peek, sizeof(peek), 2);
            if (result == static_cast<std::int64_t>(sizeof(payload))) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } while (std::chrono::steady_clock::now() < deadline);
        Require(result == static_cast<std::int64_t>(sizeof(payload)));
    };
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &physical) == 0);
    void* mapping = nullptr;
    Require(sceKernelMapDirectMemory(&mapping, page, 3, 0, physical, 0) == 0);
    auto* name = static_cast<std::uint8_t*>(mapping) + 16;
    std::memset(name, 0xa5, 16);
    Require(sceKernelMprotect(mapping, page, 1) == 0);
    char buffer[32]{};
    NetIovec vectors[]{{buffer, sizeof(buffer)}};
    NetMsghdr message{name, 16, vectors, 1, nullptr, 0, -1};
#ifdef _WIN32
    Require(Failed(sceNetRecvmsg(receiver, &message, 0), 35));
#else
    Require(Failed(sceNetRecvmsg(receiver, &message, 0), 35));
#endif
    Require(message.name_length == 16 && message.flags == -1);
    NetMsghdr zeroLength{name, 16, nullptr, 0, nullptr, 123, -1};
    Require(sceNetRecvmsg(receiver, &zeroLength, 0) == 0);
    Require(zeroLength.name_length == 0 && zeroLength.flags == 0 && zeroLength.control_length == 0);
    Require(std::all_of(name, name + 16, [](std::uint8_t byte) { return byte == 0xa5; }));
    const int blocking = 0;
    Require(sceNetSetsockopt(receiver, 0xffff, 0x1200, &blocking, sizeof(blocking)) == 0);
    const int receiveTimeout = 2000000;
    Require(sceNetSetsockopt(receiver, 0xffff, 0x1106, &receiveTimeout, sizeof(receiveTimeout)) == 0);
    const auto dontWaitStart = std::chrono::steady_clock::now();
    Require(Failed(sceNetRecvmsg(receiver, &message, 0x80), 35));
    Require(std::chrono::steady_clock::now() - dontWaitStart < std::chrono::seconds(1));
    Require(message.name_length == 16 && message.flags == -1);
    Require(std::all_of(name, name + 16, [](std::uint8_t byte) { return byte == 0xa5; }));
    const int noTimeout = 0;
    Require(sceNetSetsockopt(receiver, 0xffff, 0x1106, &noTimeout, sizeof(noTimeout)) == 0);
    Require(sceNetSetsockopt(receiver, 0xffff, 0x1200, &nonblocking, sizeof(nonblocking)) == 0);
#if defined(_WIN32)
    const int blockingReceiveOption = 0;
    Require(sceNetSetsockopt(receiver, 0xffff, 0x1200, &blockingReceiveOption, sizeof(blockingReceiveOption)) == 0);
    std::atomic<bool> blockingReceiveStarted{false};
    std::atomic<bool> blockingReceiveFinished{false};
    std::atomic<int> blockingReceiveErrno{-1};
    std::int64_t blockingReceiveResult = -1;
    std::thread blockingReceive([&] {
        blockingReceiveStarted.store(true);
        blockingReceiveResult = sceNetRecvmsg(receiver, &message, 0);
        blockingReceiveErrno.store(*sceNetErrnoLoc());
        blockingReceiveFinished.store(true);
    });
    const auto startedDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!blockingReceiveStarted.load() && std::chrono::steady_clock::now() < startedDeadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(blockingReceiveStarted.load());
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Require(!blockingReceiveFinished.load());
    send();
    blockingReceive.join();
    Require(blockingReceiveResult == static_cast<int>(0x80410100u | 14u) && blockingReceiveErrno.load() == 14);
    Require(message.name_length == 16 && message.flags == -1);
    Require(std::all_of(name, name + 16, [](std::uint8_t byte) { return byte == 0xa5; }));
    Require(std::all_of(buffer, buffer + sizeof(buffer), [](char value) { return value == 0; }));
    std::array<char, sizeof(payload)> blockingRecovery{};
    Require(sceNetRecv(receiver, blockingRecovery.data(), blockingRecovery.size(), 0) == static_cast<std::int64_t>(sizeof(payload)));
    Require(std::memcmp(blockingRecovery.data(), payload, sizeof(payload)) == 0);
    Require(sceNetSetsockopt(receiver, 0xffff, 0x1200, &nonblocking, sizeof(nonblocking)) == 0);
#endif
    send();
    waitForPacket();
    Require(Failed(sceNetRecvmsg(receiver, &message, 0), 14));
    Require(message.name_length == 16 && message.flags == -1);
    Require(std::all_of(name, name + 16, [](std::uint8_t byte) { return byte == 0xa5; }));
    Require(std::all_of(buffer, buffer + sizeof(buffer), [](char value) { return value == 0; }));
    std::array<char, sizeof(payload)> recovery{};
    Require(sceNetRecv(receiver, recovery.data(), recovery.size(), 0) == static_cast<std::int64_t>(sizeof(payload)));
    Require(std::memcmp(recovery.data(), payload, sizeof(payload)) == 0);
    send();
    waitForPacket();
    message.name = reinterpret_cast<void*>(0x10);
    Require(Failed(sceNetRecvmsg(receiver, &message, 0), 14));
    Require(message.name_length == 16 && message.flags == -1);
    message.name = name;
    message.name_length = 0;
    send();
    waitForPacket();
    Require(sceNetRecvmsg(receiver, &message, 0) == static_cast<std::int64_t>(sizeof(payload)));
    Require(message.name_length == 0 && message.flags == 0 && std::memcmp(buffer, payload, sizeof(payload)) == 0);
    message.name = nullptr;
    message.name_length = 16;
    send();
    waitForPacket();
    Require(sceNetRecvmsg(receiver, &message, 0) == static_cast<std::int64_t>(sizeof(payload)));
    Require(message.name_length == 16 && message.flags == 0 && std::memcmp(buffer, payload, sizeof(payload)) == 0);
    Require(sceKernelMprotect(mapping, page, 3) == 0);
    std::memset(name, 0xa5, 16);
    message.name = name;
    message.name_length = 16;
    send();
    waitForPacket();
    *sceNetErrnoLoc() = 123;
    Require(sceNetRecvmsg(receiver, &message, 0) == static_cast<std::int64_t>(sizeof(payload)));
    Require(*sceNetErrnoLoc() == 123);
    Require(message.name_length == 16 && message.flags == 0 && std::memcmp(buffer, payload, sizeof(payload)) == 0);
    Require(name[0] == 16 && name[1] == 2 && name[4] == 127 && name[7] == 1);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), page) == 0);
    Require(sceKernelReleaseDirectMemory(physical, page) == 0);
    Require(sceNetSocketClose(receiver) == 0 && sceNetSocketClose(sender) == 0);
}

static void CheckRecvmsgStreamNameSkip() {
    constexpr std::size_t page = 0x4000;
    const int listener = sceNetSocket("recvmsg-stream-name-listener", 2, 1, 6);
    Require(listener >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 1) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(listener, address.data(), &size) == 0);
    const int client = sceNetSocket("recvmsg-stream-name-client", 2, 1, 6);
    Require(client >= 0 && sceNetConnect(client, address.data(), address.size()) == 0);
    const int receiver = sceNetAccept(listener, nullptr, nullptr);
    Require(receiver >= 0);
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &physical) == 0);
    void* mapping = nullptr;
    Require(sceKernelMapDirectMemory(&mapping, page, 3, 0, physical, 0) == 0);
    auto* name = static_cast<std::uint8_t*>(mapping) + 16;
    std::memset(name, 0xa5, 16);
    Require(sceKernelMprotect(mapping, page, 1) == 0);
    const char payload[] = "recvmsg-stream";
    char buffer[sizeof(payload)]{};
    NetIovec vectors[]{{buffer, sizeof(buffer)}};
    NetMsghdr message{name, 16, vectors, 1, nullptr, 0, -1};
    Require(sceNetSend(client, payload, sizeof(payload), 0) == sizeof(payload));
    {
        ScopedReceivePeerOverride override(InjectLoopbackReceivePeer);
        injectedReceivePeers = 0;
        Require(sceNetRecvmsg(receiver, &message, 0) == static_cast<std::int64_t>(sizeof(payload)));
        Require(injectedReceivePeers.load() == 1);
    }
    Require(message.name_length == 0 && message.flags == 0 && std::memcmp(buffer, payload, sizeof(payload)) == 0);
    Require(std::all_of(name, name + 16, [](std::uint8_t byte) { return byte == 0xa5; }));
    const int nonblocking = 1;
    Require(sceNetSetsockopt(receiver, 0xffff, 0x1200, &nonblocking, sizeof(nonblocking)) == 0);
    message.name_length = 16;
    message.flags = -1;
    Require(Failed(sceNetRecvmsg(receiver, &message, 0), 35));
    Require(message.name_length == 16 && message.flags == -1);
    const int blocking = 0;
    Require(sceNetSetsockopt(receiver, 0xffff, 0x1200, &blocking, sizeof(blocking)) == 0);
    const int receiveTimeout = 200000;
    Require(sceNetSetsockopt(receiver, 0xffff, 0x1106, &receiveTimeout, sizeof(receiveTimeout)) == 0);
    NetMsghdr empty{name, 16, nullptr, 0, nullptr, 0, -1};
    const auto emptyStart = std::chrono::steady_clock::now();
    Require(sceNetRecvmsg(receiver, &empty, 0) == 0);
    Require(std::chrono::steady_clock::now() - emptyStart < std::chrono::seconds(1));
    Require(empty.name_length == 0 && empty.flags == 0);
    Require(std::all_of(name, name + 16, [](std::uint8_t byte) { return byte == 0xa5; }));
    const int noTimeout = 0;
    Require(sceNetSetsockopt(receiver, 0xffff, 0x1106, &noTimeout, sizeof(noTimeout)) == 0);
    const int datagramReceiver = sceNetSocket("recvmsg-name-control-receiver", 2, 2, 17);
    const int datagramSender = sceNetSocket("recvmsg-name-control-sender", 2, 2, 17);
    Require(datagramReceiver >= 0 && datagramSender >= 0);
    std::array<std::uint8_t, 16> datagramAddress{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(datagramReceiver, datagramAddress.data(), datagramAddress.size()) == 0);
    std::uint32_t datagramSize = datagramAddress.size();
    Require(sceNetGetsockname(datagramReceiver, datagramAddress.data(), &datagramSize) == 0);
    Require(sceNetSetsockopt(datagramReceiver, 0xffff, 0x1200, &nonblocking, sizeof(nonblocking)) == 0);
    Require(sceNetSendto(datagramSender, payload, sizeof(payload), 0, datagramAddress.data(), datagramAddress.size()) == sizeof(payload));
    char peeked[sizeof(payload)]{};
    const auto datagramDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (sceNetRecv(datagramReceiver, peeked, sizeof(peeked), 2) != static_cast<std::int64_t>(sizeof(payload)) && std::chrono::steady_clock::now() < datagramDeadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    NetMsghdr datagramMessage{name, 16, vectors, 1, nullptr, 0, -1};
    Require(Failed(sceNetRecvmsg(datagramReceiver, &datagramMessage, 0), 14));
    Require(datagramMessage.name_length == 16 && datagramMessage.flags == -1);
    Require(std::all_of(name, name + 16, [](std::uint8_t byte) { return byte == 0xa5; }));
    std::memset(buffer, 0, sizeof(buffer));
    Require(sceNetRecv(datagramReceiver, buffer, sizeof(buffer), 0) == static_cast<std::int64_t>(sizeof(payload)));
    Require(std::memcmp(buffer, payload, sizeof(payload)) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), page) == 0);
    Require(sceKernelReleaseDirectMemory(physical, page) == 0);
    for (const int descriptor : {receiver, client, listener, datagramReceiver, datagramSender}) Require(sceNetSocketClose(descriptor) == 0);
}

static void CheckEpollWritable() {
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    const int receiver = sceNetSocket("epoll-receiver", 2, 2, 17);
    const int sender = sceNetSocket("epoll-sender", 2, 2, 17);
    Require(receiver >= 0 && sender >= 0);
    Require(sceNetBind_nid_postfix(receiver, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(receiver, address.data(), &size) == 0 && size == address.size());
    const int epoll = sceNetEpollCreate("epoll-writable", 0);
    Require(epoll >= 0);
    NetEpollEvent registration{};
    registration.events = 2;
    registration.ident = static_cast<std::uint64_t>(sender);
    registration.data.u32 = 41;
    Require(sceNetEpollControl(epoll, 1, sender, &registration) == 0);
    NetEpollEvent ready{};
    Require(Failed(sceNetEpollWait(epoll, reinterpret_cast<NetEpollEvent*>(0x10), 1, 1000000), 14));
    Require(sceNetEpollWait(epoll, &ready, 1, 1000000) == 1);
    Require(ready.events == 2 && ready.ident == static_cast<std::uint64_t>(sender) && ready.data.u32 == 41);
    Require(sceNetEpollControl(epoll, 3, sender, nullptr) == 0);
    const char payload[] = "epoll";
    char peeked[sizeof(payload)]{};
    Require(sceNetSendto(sender, payload, sizeof(payload), 0, address.data(), address.size()) == sizeof(payload));
    Require(sceNetRecv(receiver, peeked, sizeof(peeked), 2) == sizeof(payload));
    registration.events = 3;
    registration.ident = static_cast<std::uint64_t>(receiver);
    Require(sceNetEpollControl(epoll, 1, receiver, &registration) == 0);
    Require(sceNetEpollWait(epoll, &ready, 1, 1000000) == 1);
    Require(ready.events == 3 && ready.ident == static_cast<std::uint64_t>(receiver) && ready.data.u32 == 41);
    Require(sceNetEpollDestroy(epoll) == 0);
    Require(sceNetSocketClose(sender) == 0 && sceNetSocketClose(receiver) == 0);
}

static void RequireTimeout(int socket, int option, int expected) {
    KernelTimeval timeout{-1, -1};
    std::uint32_t size = sizeof(timeout);
    Require(sceNetGetsockopt(socket, 0xffff, option, &timeout, &size) == 0 && size == sizeof(timeout));
    int microseconds = -1;
    std::uint32_t length = sizeof(microseconds);
    Require(sceNetGetsockopt(socket, 0xffff, option == 0x1006 ? 0x1106 : 0x1105, &microseconds, &length) == 0 && length == sizeof(microseconds));
    if (timeout.tv_sec * 1000000 + timeout.tv_usec != expected || microseconds != expected) {
        std::fprintf(stderr, "option 0x%x on a libSceNet socket reads back {%lld, %lld} and %d microseconds, expected %d\n",
            option, static_cast<long long>(timeout.tv_sec), static_cast<long long>(timeout.tv_usec), microseconds, expected);
        std::abort();
    }
}

static void CheckAcceptWaitsPastReceiveTimeout() {
    const int listener = sceNetSocket("timed-listener", 2, 1, 6);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(listener >= 0 && sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 1) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(listener, address.data(), &size) == 0);
    const int receiveTimeout = 50000;
    const int sendTimeout = 60000;
    Require(sceNetSetsockopt(listener, 0xffff, 0x1106, &receiveTimeout, sizeof(receiveTimeout)) == 0);
    Require(sceNetSetsockopt(listener, 0xffff, 0x1105, &sendTimeout, sizeof(sendTimeout)) == 0);
    const int client = sceNetSocket("late-client", 2, 1, 6);
    Require(client >= 0);
    auto connecting = std::async(std::launch::async, [&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        return sceNetConnect(client, address.data(), address.size());
    });
    const int accepted = sceNetAccept(listener, nullptr, nullptr);
    Require(accepted >= 0);
    Require(connecting.get() == 0);
    RequireTimeout(accepted, 0x1006, receiveTimeout);
    RequireTimeout(accepted, 0x1005, sendTimeout);
    for (const int descriptor : {accepted, client, listener}) Require(sceNetSocketClose(descriptor) == 0);
}

#ifdef __linux__
static void CheckConnectWaitsPastSendTimeout() {
    const int listener = sceNetSocket("full-listener", 2, 1, 6);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(listener >= 0 && sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 0) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(listener, address.data(), &size) == 0);
    const int on = 1;
    std::vector<int> sockets;
    bool full = false;
    for (int attempt = 0; attempt < 8 && !full; ++attempt) {
        const int client = sceNetSocket("queued-client", 2, 1, 6);
        Require(client >= 0 && sceNetSetsockopt(client, 0xffff, 0x1200, &on, sizeof(on)) == 0);
        sockets.push_back(client);
        if (sceNetConnect(client, address.data(), address.size()) == 0) continue;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        std::array<std::uint8_t, 16> peer{};
        std::uint32_t peerSize = peer.size();
        full = sceNetGetpeername(client, peer.data(), &peerSize) != 0;
    }
    Require(full);
    const int timed = sceNetSocket("timed-client", 2, 1, 6);
    const int sendTimeout = 100000;
    Require(timed >= 0 && sceNetSetsockopt(timed, 0xffff, 0x1105, &sendTimeout, sizeof(sendTimeout)) == 0);
    sockets.push_back(timed);
    Require(sceNetSetsockopt(listener, 0xffff, 0x1200, &on, sizeof(on)) == 0);
    std::atomic<bool> connected{false};
    auto accepting = std::async(std::launch::async, [listener, &connected] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        std::vector<int> accepted;
        while (!connected.load()) {
            const int descriptor = sceNetAccept(listener, nullptr, nullptr);
            if (descriptor >= 0) {
                accepted.push_back(descriptor);
                continue;
            }
            Require(Failed(descriptor, 35));
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return accepted;
    });
    const int result = sceNetConnect(timed, address.data(), address.size());
    connected.store(true);
    Require(result == 0);
    const std::vector<int> accepted = accepting.get();
    Require(!accepted.empty());
    sockets.insert(sockets.end(), accepted.begin(), accepted.end());
    sockets.push_back(listener);
    for (const int descriptor : sockets) Require(sceNetSocketClose(descriptor) == 0);
}
#endif

static void CheckKernelTimeouts() {
    const int descriptor = sceNetSocket("kernel-timeouts", 2, 2, 17);
    Require(descriptor >= 0);
    const KernelTimeval receive{1, 250000};
    Require(setsockopt_nid_postfix(descriptor, 0xffff, 0x1006, &receive, sizeof(receive)) == 0);
    RequireTimeout(descriptor, 0x1006, 1250000);
    const KernelTimeval send{0, 500000};
    Require(setsockopt_nid_postfix(descriptor, 0xffff, 0x1005, &send, sizeof(send)) == 0);
    RequireTimeout(descriptor, 0x1005, 500000);
    const KernelTimeval invalid{0, 1000000};
    Require(setsockopt_nid_postfix(descriptor, 0xffff, 0x1006, &invalid, sizeof(invalid)) == -1 && *__error_nid_postfix() == 33);
    const KernelTimeval negative{-1, 0};
    Require(setsockopt_nid_postfix(descriptor, 0xffff, 0x1005, &negative, sizeof(negative)) == -1 && *__error_nid_postfix() == 33);
    const int microseconds = 1000;
    Require(setsockopt_nid_postfix(descriptor, 0xffff, 0x1006, &microseconds, sizeof(microseconds)) == -1 && *__error_nid_postfix() == 22);
    RequireTimeout(descriptor, 0x1006, 1250000);
    RequireTimeout(descriptor, 0x1005, 500000);
    Require(Failed(sceNetSetsockopt(descriptor, 0xffff, 0x1006, &microseconds, sizeof(microseconds)), 22));
    Require(Failed(sceNetSetsockopt(descriptor, 0xffff, 0x1006, &invalid, sizeof(invalid)), 33));
    Require(Failed(sceNetSetsockopt(descriptor, 0xffff, 0x1005, &negative, sizeof(negative)), 33));
    RequireTimeout(descriptor, 0x1006, 1250000);
    RequireTimeout(descriptor, 0x1005, 500000);
    int seconds = -1;
    std::uint32_t truncated = sizeof(seconds);
    Require(sceNetGetsockopt(descriptor, 0xffff, 0x1006, &seconds, &truncated) == 0 && truncated == sizeof(seconds) && seconds == 1);
    const KernelTimeval quarter{0, 250000};
    Require(sceNetSetsockopt(descriptor, 0xffff, 0x1006, &quarter, sizeof(quarter)) == 0);
    RequireTimeout(descriptor, 0x1006, 250000);
    Require(sceNetSetsockopt(descriptor, 0xffff, 0x1106, &microseconds, sizeof(microseconds)) == 0);
    RequireTimeout(descriptor, 0x1006, microseconds);
#ifndef _WIN32
    std::array<std::uint8_t, 16> loopback{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(descriptor, loopback.data(), loopback.size()) == 0);
    const KernelTimeval brief{0, 50000};
    Require(setsockopt_nid_postfix(descriptor, 0xffff, 0x1006, &brief, sizeof(brief)) == 0);
    char buffer[8]{};
    const auto start = std::chrono::steady_clock::now();
    Require(Failed(sceNetRecv(descriptor, buffer, sizeof(buffer), 0), 35));
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(40));
#endif
    Require(sceNetSocketClose(descriptor) == 0);
}

static void CheckIoctl() {
    const int socket = sceNetSocket("ioctl", 2, 2, 17);
    Require(socket >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(socket, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(socket, address.data(), &size) == 0 && size == address.size());
    for (const int enabled : {1, 0, 7}) {
        int value = enabled;
        Require(sceNetIoctl(socket, 0x8004667e, &value) == 0);
        int nonblocking = -1;
        std::uint32_t length = sizeof(nonblocking);
        Require(sceNetGetsockopt(socket, 0xffff, 0x1200, &nonblocking, &length) == 0 && nonblocking == (enabled != 0 ? 0x100 : 0));
        Require(fcntl_nid_postfix(socket, 3) == (enabled != 0 ? 2 | 4 : 2));
    }
    int disabled = 0;
    int enabled = 1;
    Require(sceNetIoctl(socket, 0x8004667e, &enabled) == 0);
    char buffer[8]{};
    Require(Failed(sceNetRecv(socket, buffer, sizeof(buffer), 0), 35));
    int readable = -1;
    Require(sceNetIoctl(socket, 0x4004667f, &readable) == 0 && readable == 0);
    const char payload[5] = {'i', 'o', 'c', 't', 'l'};
    Require(sceNetSendto(socket, payload, sizeof(payload), 0, address.data(), address.size()) == sizeof(payload));
    GuestPollDescriptor entry{socket, 1, 0};
    Require(poll_nid_postfix(&entry, 1, 1000) == 1 && entry.revents == 1);
    Require(sceNetIoctl(socket, 0x4004667f, &readable) == 0 && readable == sizeof(payload));
    Require(sceNetRecv(socket, buffer, sizeof(buffer), 0) == sizeof(payload));
    Require(sceNetIoctl(socket, 0x4004667f, &readable) == 0 && readable == 0);
    Require(Failed(sceNetIoctl(socket, 0x8004667e, nullptr), 14));
    Require(Failed(sceNetIoctl(socket, 0x8004667e, reinterpret_cast<void*>(std::uintptr_t{0x10})), 14));
    Require(Failed(sceNetIoctl(socket, 0x4004667f, nullptr), 14));
    Require(Failed(sceNetIoctl(socket, 0x4004667f, reinterpret_cast<void*>(std::uintptr_t{0x10})), 14));
    Require(Failed(sceNetIoctl(socket, 123, &readable), 25));
    Require(Failed(sceNetIoctl(socket, 123, nullptr), 25));
    std::array<unsigned char, 8> untouched{};
    untouched.fill(0x5a);
    const auto unchanged = [&untouched] { return std::all_of(untouched.begin(), untouched.end(), [](unsigned char byte) { return byte == 0x5a; }); };
    for (const std::uint32_t request : {0x40087468u, 0x80047801u, 0xc0047801u, 0x20047801u}) {
        Require(Failed(sceNetIoctl(socket, request, untouched.data()), 49) && unchanged());
    }
    Require(Failed(sceNetIoctl(socket, 0x40087468, nullptr), 49));
    Require(Failed(sceNetIoctl(socket, 0x20047801, nullptr), 49));
    Require(Failed(sceNetIoctl(socket, 0x80047801, nullptr), 14));
    Require(Failed(sceNetIoctl(socket, 0x80047801, reinterpret_cast<void*>(std::uintptr_t{0x10})), 14));
    for (const std::uint32_t request : {0x80007801u, 0x40007801u, 0x20087801u, 0x00047801u}) {
        Require(Failed(sceNetIoctl(socket, request, untouched.data()), 25) && unchanged());
    }
    Require(Failed(sceNetIoctl(socket, 0x80007801, reinterpret_cast<void*>(std::uintptr_t{0x10})), 25));
    Require(ioctl_nid_postfix(socket, 0x40087468, untouched.data()) == -1 && *__error_nid_postfix() == 49 && unchanged());
    for (const std::uint32_t request : {0x20006601u, 0x20006602u, 0x8004667du, 0x8004667cu, 0x4004667bu, 0x40046677u, 0x40046676u,
             0x40047307u, 0x80047308u, 0x40047309u}) {
        Require(Failed(sceNetIoctl(socket, request, untouched.data()), 25) && unchanged());
    }
    Require(Failed(sceNetIoctl(socket, 0x80047308, nullptr), 14));
    Require(Failed(sceNetIoctl(socket, 0x4004667a, untouched.data()), 25) && unchanged());
    std::array<unsigned char, 72> policy{};
    Require(Failed(sceNetIoctl(socket, 0x8048756c, policy.data()), 49));
    const int inet6 = sceNetSocket("ioctl6", 28, 2, 17);
    Require(inet6 >= 0);
    for (const std::uint32_t request : {0x40087468u, 0x80047801u, 0x20047801u}) {
        Require(Failed(sceNetIoctl(inet6, request, untouched.data()), 45) && unchanged());
    }
    Require(Failed(sceNetIoctl(inet6, 0x8048756c, policy.data()), 25));
    Require(sceNetSocketClose(inet6) == 0);
    for (const int value : {0, 3}) {
        int request = value;
        Require(ioctl_nid_postfix(socket, 0x8004667e, &request) == 0);
        int nonblocking = -1;
        std::uint32_t length = sizeof(nonblocking);
        Require(sceNetGetsockopt(socket, 0xffff, 0x1200, &nonblocking, &length) == 0 && nonblocking == (value != 0 ? 0x100 : 0));
        Require(fcntl_nid_postfix(socket, 3) == (value != 0 ? 2 | 4 : 2));
    }
    Require(sceNetSendto(socket, payload, sizeof(payload), 0, address.data(), address.size()) == sizeof(payload));
    entry.revents = 0;
    Require(poll_nid_postfix(&entry, 1, 1000) == 1 && entry.revents == 1);
    readable = -1;
    Require(ioctl_nid_postfix(socket, 0x4004667f, &readable) == 0 && readable == sizeof(payload));
    Require(sceNetRecv(socket, buffer, sizeof(buffer), 0) == sizeof(payload));
    Require(ioctl_nid_postfix(socket, 0x4004667f, &readable) == 0 && readable == 0);
    *__error_nid_postfix() = 0;
    Require(ioctl_nid_postfix(socket, 0x4004667f, nullptr) == -1 && *__error_nid_postfix() == 14);
    *__error_nid_postfix() = 0;
    Require(ioctl_nid_postfix(socket, 0x8004667e, nullptr) == -1 && *__error_nid_postfix() == 14);
    Require(sceNetSocketClose(socket) == 0);
    Require(Failed(sceNetIoctl(socket, 0x8004667e, &enabled), 9));
    Require(Failed(sceNetIoctl(-1, 0x4004667f, &readable), 9));
    const int random = open_nid_postfix("/dev/urandom", 0, 0);
    Require(random >= 0);
    Require(Failed(sceNetIoctl(random, 0x4004667f, &readable), 9));
    Require(close_nid_postfix(random) == 0);

    const int kernel = socket_nid_postfix(2, 2, 0);
    Require(kernel >= 0);
    std::array<std::uint8_t, 16> kernelAddress{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(kernel, kernelAddress.data(), kernelAddress.size()) == 0);
    Require(sceNetIoctl(kernel, 0x8004667e, &enabled) == 0 && fcntl_nid_postfix(kernel, 3) == (2 | 4));
    Require(sceNetIoctl(kernel, 0x8004667e, &disabled) == 0 && fcntl_nid_postfix(kernel, 3) == 2);
    Require(sceNetIoctl(kernel, 0x4004667f, &readable) == 0 && readable == 0);
    Require(close_nid_postfix(kernel) == 0);
}

static void CheckKernelStatusFlags() {
    const int descriptor = sceNetSocket("kernel-status", 2, 1, 6);
    Require(descriptor >= 0);
    Require(fcntl_nid_postfix(descriptor, 3) == 2);
    Require(fcntl_nid_postfix(descriptor, 4, 2 | 4) == 0);
    Require(fcntl_nid_postfix(descriptor, 3) == (2 | 4));
    int enabled = 0;
    std::uint32_t length = sizeof(enabled);
    Require(sceNetGetsockopt(descriptor, 0xffff, 0x1200, &enabled, &length) == 0 && enabled == 0x100);
    Require(fcntl_nid_postfix(descriptor, 4, 2) == 0);
    Require(fcntl_nid_postfix(descriptor, 3) == 2);
    length = sizeof(enabled);
    Require(sceNetGetsockopt(descriptor, 0xffff, 0x1200, &enabled, &length) == 0 && enabled == 0);
    constexpr int kept = 0x8 | 0x40 | 0x80 | 0x200 | 0x10000;
    Require(fcntl_nid_postfix(descriptor, 4, kept | 0x8000) == 0);
    Require(fcntl_nid_postfix(descriptor, 3) == (2 | kept));
    *__error_nid_postfix() = 0;
    Require(fcntl_nid_postfix(descriptor, 4, 0x100 | 4) == -1 && *__error_nid_postfix() == 45 && fcntl_nid_postfix(descriptor, 3) == (2 | kept));
    Require(fcntl_nid_postfix(descriptor, 1) == 0);
    Require(fcntl_nid_postfix(descriptor, 2, 1) == 0);
    Require(fcntl_nid_postfix(descriptor, 1) == 1);
    Require(fcntl_nid_postfix(descriptor, 3) == (2 | kept));
    Require(ioctl_nid_postfix(descriptor, 0x20006602, nullptr) == 0);
    Require(fcntl_nid_postfix(descriptor, 1) == 0);
    Require(ioctl_nid_postfix(descriptor, 0x20006601, nullptr) == 0);
    Require(fcntl_nid_postfix(descriptor, 1) == 1);
    Require(fcntl_nid_postfix(descriptor, 2, 0) == 0);
    Require(fcntl_nid_postfix(descriptor, 1) == 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(descriptor, address.data(), address.size()) == 0 && sceNetListen(descriptor, 1) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(descriptor, address.data(), &size) == 0);
    const int client = sceNetSocket("kernel-status-client", 2, 1, 6);
    Require(client >= 0 && sceNetConnect(client, address.data(), address.size()) == 0);
    Require(fcntl_nid_postfix(client, 3) == 2);
    const int accepted = sceNetAccept(descriptor, nullptr, nullptr);
    Require(accepted >= 0 && fcntl_nid_postfix(accepted, 3) == (2 | kept));
    Require(fcntl_nid_postfix(descriptor, 4, 0) == 0 && fcntl_nid_postfix(descriptor, 3) == 2);
    Require(fcntl_nid_postfix(accepted, 3) == (2 | kept));
    for (const int socket : {accepted, client}) Require(close_nid_postfix(socket) == 0);
    Require(ioctl_nid_postfix(descriptor, 0x20006601, nullptr) == 0);
    Require(close_nid_postfix(descriptor) == 0);
    const int reused = sceNetSocket("kernel-status-reused", 2, 1, 6);
    Require(reused == descriptor);
    Require(fcntl_nid_postfix(reused, 1) == 0);
    Require(close_nid_postfix(reused) == 0);
    const int raced = sceNetSocket("kernel-status-race", 2, 1, 6);
    Require(raced >= 0);
    constexpr int first = 4 | 0x8;
    constexpr int second = 0x40;
    std::atomic<bool> start{false};
    std::atomic<bool> mixed{false};
    std::atomic<bool> failed{false};
    std::vector<std::thread> setters;
    for (const int flags : {first, second}) {
        setters.emplace_back([raced, flags, &start, &failed] {
            while (!start.load()) std::this_thread::yield();
            for (int round = 0; round < 2000; ++round)
                if (fcntl_nid_postfix(raced, 4, flags) != 0) failed = true;
        });
    }
    start = true;
    for (int round = 0; round < 4000; ++round) {
        const int seen = fcntl_nid_postfix(raced, 3);
        if (seen != 2 && seen != (2 | first) && seen != (2 | second)) mixed = true;
    }
    for (auto& setter : setters) setter.join();
    const int last = fcntl_nid_postfix(raced, 3);
    Require(!failed && !mixed && (last == (2 | first) || last == (2 | second)));
    Require(close_nid_postfix(raced) == 0);
    const int toggled = sceNetSocket("kernel-status-nbio", 2, 1, 6);
    Require(toggled >= 0);
    std::atomic<bool> go{false};
    std::atomic<bool> toggleFailed{false};
    std::thread toggler([toggled, &go, &toggleFailed] {
        while (!go.load()) std::this_thread::yield();
        for (int round = 0; round < 2000; ++round) {
            const int enabled = round & 1;
            if (sceNetSetsockopt(toggled, 0xffff, 0x1200, &enabled, sizeof(enabled)) != 0) toggleFailed = true;
        }
    });
    go = true;
    bool keptStable = true;
    for (int round = 0; round < 2000; ++round) {
        const int flags = (round & 1) != 0 ? (4 | 0x8) : 0x40;
        if (fcntl_nid_postfix(toggled, 4, flags) != 0 || (fcntl_nid_postfix(toggled, 3) & ~4) != (2 | (flags & ~4))) keptStable = false;
    }
    toggler.join();
    Require(!toggleFailed && keptStable);
#ifndef _WIN32
    std::shared_ptr<void> owner;
    std::uintptr_t native = 0;
    Require(KernelFindSocketNative_nid_no_patch(toggled, &owner, &native));
    const bool hostNonblocking = (::fcntl(static_cast<int>(native), F_GETFL) & O_NONBLOCK) != 0;
    Require(hostNonblocking == ((fcntl_nid_postfix(toggled, 3) & 4) != 0));
#endif
    Require(close_nid_postfix(toggled) == 0);
}

static void CheckAddressText(int family, const char* text) {
    std::array<std::uint8_t, 16> address{};
    Require(sceNetInetPton(family, text, address.data()) == 1);
    std::array<char, 64> output{};
    const auto length = static_cast<std::uint32_t>(std::strlen(text));
    for (std::uint32_t size = 0; size <= length; ++size) {
        *sceNetErrnoLoc() = 123;
        Require(sceNetInetNtop(family, address.data(), output.data(), size) == nullptr);
        Require(*sceNetErrnoLoc() == 28);
    }
    output.fill('x');
    *sceNetErrnoLoc() = 123;
    Require(sceNetInetNtop(family, address.data(), output.data(), length + 1) == output.data());
    Require(std::strcmp(output.data(), text) == 0 && output[length + 1] == 'x');
    Require(*sceNetErrnoLoc() == 123);
    Require(sceNetInetNtop(99, address.data(), output.data(), output.size()) == nullptr && *sceNetErrnoLoc() == 47);
    Require(sceNetInetNtop(family, nullptr, output.data(), output.size()) == nullptr && *sceNetErrnoLoc() == 22);
    Require(sceNetInetNtop(family, address.data(), nullptr, output.size()) == nullptr && *sceNetErrnoLoc() == 22);
}

static void CheckInetNtopGuestPointers() {
    const auto* unreadable = reinterpret_cast<const void*>(std::uintptr_t{0x10});
    auto* unwritable = reinterpret_cast<char*>(std::uintptr_t{0x10});
    for (const int family : {2, 28}) {
        std::array<std::uint8_t, 16> address{};
        address[family == 2 ? 0 : 15] = 1;
        std::array<char, 64> output{};
        output.fill('x');

        *sceNetErrnoLoc() = 123;
        Require(sceNetInetNtop(family, unreadable, output.data(), 0) == nullptr && *sceNetErrnoLoc() == 14);
        Require(std::all_of(output.begin(), output.end(), [](char value) { return value == 'x'; }));

        *sceNetErrnoLoc() = 123;
        Require(sceNetInetNtop(family, address.data(), unwritable, 0) == nullptr && *sceNetErrnoLoc() == 28);
        *sceNetErrnoLoc() = 123;
        Require(sceNetInetNtop(family, address.data(), unwritable, output.size()) == nullptr && *sceNetErrnoLoc() == 14);
    }

    *sceNetErrnoLoc() = 123;
    Require(sceNetInetNtop(99, unreadable, unwritable, 0) == nullptr && *sceNetErrnoLoc() == 47);
}

static void CheckInetPtonRejects(int family, const char* text) {
    std::array<std::uint8_t, 16> address{};
    address.fill(0xaa);
    *sceNetErrnoLoc() = 123;
    Require(sceNetInetPton(family, text, address.data()) == 0 && *sceNetErrnoLoc() == 123);
    Require(std::all_of(address.begin(), address.end(), [](std::uint8_t byte) { return byte == 0xaa; }));
}

static void CheckInetPtonSourceFaults() {
    constexpr std::size_t page = 0x4000;
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &physical) == 0);
    void* mapping = nullptr;
    Require(sceKernelMapDirectMemory(&mapping, page * 2, 3, 0, physical, 0) == 0);
    auto* boundary = static_cast<char*>(mapping) + page;
    Require(sceKernelMprotect(boundary, page, 0) == 0);
    for (const int family : {2, 28}) {
        std::array<std::uint8_t, 20> address;
        address.fill(0xaa);
        const auto unchanged = address;
        for (const char* source : {reinterpret_cast<const char*>(std::uintptr_t{0x10}),
                 static_cast<const char*>(boundary), static_cast<const char*>(boundary - 1),
                 reinterpret_cast<const char*>(UINTPTR_MAX)}) {
            boundary[-1] = '1';
            errno = 71;
            Require(Failed(sceNetInetPton(family, source, address.data()), 14));
            Require(address == unchanged && errno == 14);
        }
        const char* valid = family == 2 ? "1.2.3.4" : "::ffff:1.2.3.4";
        const auto size = std::strlen(valid) + 1;
        std::memcpy(boundary - size, valid, size);
        *sceNetErrnoLoc() = 123;
        errno = 71;
        Require(sceNetInetPton(family, boundary - size, address.data()) == 1);
        Require(*sceNetErrnoLoc() == 123 && errno == 71);
        const auto expected = address;
        const auto bytes = family == 2 ? 4 : 16;
        Require(address[bytes - 4] == 1 && address[bytes - 1] == 4);
        Require(std::all_of(address.begin() + bytes, address.end(), [](auto byte) { return byte == 0xaa; }));
        boundary[-1] = ' ';
        address = unchanged;
        Require(sceNetInetPton(family, boundary - size, address.data()) == 1 && address == expected);
        Require(sceKernelMprotect(mapping, page, 1) == 0);
        address = unchanged;
        Require(sceNetInetPton(family, boundary - size, address.data()) == 1 && address == expected);
        Require(sceKernelMprotect(mapping, page, 3) == 0);
        address = unchanged;
        boundary[-1] = '\0';
        Require(sceNetInetPton(family, boundary - 1, address.data()) == 0 && address == unchanged);
    }
    std::array<std::uint8_t, 16> address{};
    const auto* unreadable = static_cast<const char*>(boundary);
    Require(Failed(sceNetInetPton(99, unreadable, address.data()), 47));
    Require(Failed(sceNetInetPton(28, unreadable, nullptr), 14));
    Require(Failed(sceNetInetPton(2, unreadable, nullptr), 14));
    Require(Failed(sceNetInetPton(2, nullptr, address.data()), 22));
    std::memcpy(boundary - 4, "::1 ", 4);
    *sceNetErrnoLoc() = 123;
    Require(sceNetInetPton(28, boundary - 4, address.data()) == 0 && *sceNetErrnoLoc() == 123);
    Require(std::all_of(address.begin(), address.end(), [](auto byte) { return byte == 0; }));
    Require(sceKernelMprotect(boundary, page, 3) == 0);
    std::memcpy(boundary - 3, "1.2.3.4", 8);
    Require(sceNetInetPton(2, boundary - 3, address.data()) == 1);
    Require(address[0] == 1 && address[1] == 2 && address[2] == 3 && address[3] == 4);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(physical, page * 2) == 0);
}

static void CheckInetPtonWhitespace() {
    for (const char* text : {"1.2.3.4 ", "1.2.3.4\t", "1.2.3.4\n", "1.2.3.4\v", "1.2.3.4\f", "1.2.3.4\r", "1.2.3.4 5", "1.2.3.4 x"}) {
        std::array<std::uint8_t, 16> address{};
        address.fill(0xaa);
        *sceNetErrnoLoc() = 123;
        Require(sceNetInetPton(2, text, address.data()) == 1 && *sceNetErrnoLoc() == 123);
        Require(address[0] == 1 && address[1] == 2 && address[2] == 3 && address[3] == 4 && address[4] == 0xaa);
    }
    for (const char* text : {" 1.2.3.4", "1.2.3.4x", "1.2.3.4.", "1.2.3.4\x01", "1.2.3.4\xa0", "1.2. 3.4", "1.2.3", "1.2.3 ", "01.2.3.4", "256.0.0.1"}) {
        CheckInetPtonRejects(2, text);
    }
    for (const char* text : {"::1 ", "::1\t", " ::1", "::1x", "::ffff:1.2.3.4x", "::ffff:1.2.3.4\x01", "::ffff:01.2.3.4", "::ffff:1.2.3",
                             "::ffff:0x1.2.3.4", "::ffff ", "::ffff:1.2 .3.4"}) {
        CheckInetPtonRejects(28, text);
    }
    for (const char* text : {"::ffff:1.2.3.4 x", "::ffff:1.2.3.4\t", "::ffff:1.2.3.4\nzz", "::ffff:1.2.3.4 "}) {
        std::array<std::uint8_t, 16> address{};
        *sceNetErrnoLoc() = 123;
        Require(sceNetInetPton(28, text, address.data()) == 1 && *sceNetErrnoLoc() == 123);
        Require(address[10] == 0xff && address[11] == 0xff && address[12] == 1 && address[15] == 4);
    }
    std::array<std::uint8_t, 16> full{};
    Require(sceNetInetPton(28, "1:2:3:4:5:6:1.2.3.4 z", full.data()) == 1 && full[1] == 1 && full[11] == 6 && full[12] == 1 && full[15] == 4);
    *sceNetErrnoLoc() = 123;
    Require(sceNetInetPton(2, "1.2.3.4", nullptr) == 1 && *sceNetErrnoLoc() == 123);
    Require(sceNetInetPton(2, "abc", nullptr) == 0 && *sceNetErrnoLoc() == 123);
    Require(sceNetInetPton(28, "::1 x", nullptr) == 0 && *sceNetErrnoLoc() == 123);
    Require(Faults([] { sceNetInetPton(28, "::1", nullptr); }));
    Require(Faults([] { sceNetInetPton(28, "::ffff:1.2.3.4 x", nullptr); }));
    Require(Faults([] { sceNetInetPtonEx(28, "::1", nullptr, 0); }));
    *sceNetErrnoLoc() = 123;
    Require(sceNetInetPton(28, nullptr, full.data()) < 0 && *sceNetErrnoLoc() == 22);
}

struct AtonCase {
    const char* text;
    std::uint32_t address;
};

static void CheckInetPtonExParts() {
    for (const AtonCase& c : {AtonCase{"0", 0}, AtonCase{"1", 1}, AtonCase{"4294967295", 0xffffffff}, AtonCase{"4294967296", 0},
                              AtonCase{"0xffffffff", 0xffffffff}, AtonCase{"0x100000000", 0}, AtonCase{"1.16777215", 0x01ffffff},
                              AtonCase{"1.2.65535", 0x0102ffff}, AtonCase{"1.2.3.255", 0x010203ff}, AtonCase{"0x7F.1", 0x7f000001},
                              AtonCase{"0X7f.1", 0x7f000001}, AtonCase{"0x", 0}, AtonCase{"0x.1.2.3", 0x00010203}, AtonCase{"0x8.1", 0x08000001}, AtonCase{"0x9", 9}, AtonCase{"1.2.3", 0x01020003},
                              AtonCase{"127.1", 0x7f000001}, AtonCase{"010.0.0.1", 0x08000001}, AtonCase{"0377.1", 0xff000001},
                              AtonCase{"00000000001.2.3.4", 0x01020304}, AtonCase{"1.2.3.4 x", 0x01020304}, AtonCase{"1.2.3.4\tx", 0x01020304},
                              AtonCase{"1.2.3.4\v", 0x01020304}, AtonCase{"1 .2.3.4", 1}, AtonCase{"0.8", 8}, AtonCase{"00.1", 1},
                              AtonCase{"09", 9}, AtonCase{"09.1", 0x09000001}, AtonCase{"1.09", 0x01000009}, AtonCase{"0.09", 9},
                              AtonCase{"09.09", 0x09000009}, AtonCase{"0919", 919}, AtonCase{"0989", 989}, AtonCase{"0998", 998},
                              AtonCase{"1.4294967296", 0x01000000}, AtonCase{"4294967297.1", 0x01000001}, AtonCase{"1.2.3.4294967297", 0x01020301},
                              AtonCase{"18446744073709551617", 1}, AtonCase{"0x1ffffffff", 0xffffffff}, AtonCase{"0x100000001.1", 0x01000001},
                              AtonCase{"1.0xffffff", 0x01ffffff}, AtonCase{"1.2.0xffff", 0x0102ffff}}) {
        std::array<std::uint8_t, 16> address{};
        address.fill(0xaa);
        *sceNetErrnoLoc() = 123;
        Require(sceNetInetPtonEx(2, c.text, address.data(), 0) == 1 && *sceNetErrnoLoc() == 123);
        Require(address[0] == (c.address >> 24) && address[1] == ((c.address >> 16) & 0xff) && address[2] == ((c.address >> 8) & 0xff) &&
                address[3] == (c.address & 0xff) && address[4] == 0xaa);
    }
    for (const char* text : {"", "1.16777216", "1.2.65536", "1.2.3.256", "256.1", "0400.1", "0xg.1", "08", "018", "019", "0199", "00919",
                             "080", "08.1.2.3", "1.08", "0.08", "0919.1", "09x", "1.0x1000000", "1.2.0x10000", "1.2.3.4.5", "1..2.3",
                             ".1.2.3", "1.2.3.", "1.2.3.4x", " 1.2.3.4", "1.2.3.4\x01", "1.2.3.4\xa0", "+1.2.3.4", "-1.2.3.4"}) {
        std::array<std::uint8_t, 16> address{};
        address.fill(0xaa);
        *sceNetErrnoLoc() = 123;
        Require(sceNetInetPtonEx(2, text, address.data(), 0) == 0 && *sceNetErrnoLoc() == 123);
        Require(std::all_of(address.begin(), address.end(), [](std::uint8_t byte) { return byte == 0xaa; }));
    }
    for (const char* text : {"::1 ", "::1x", " ::1", "1.2.3.4", "::1.2.3", "1:2:3:4:5:6:7:8:9"}) {
        std::array<std::uint8_t, 16> address{};
        address.fill(0xaa);
        Require(sceNetInetPtonEx(28, text, address.data(), 0) == 0);
        Require(std::all_of(address.begin(), address.end(), [](std::uint8_t byte) { return byte == 0xaa; }));
    }
}

static void CheckInetPtonEx() {
    std::array<std::uint8_t, 16> address{};
    Require(sceNetInetPtonEx(2, "192.168.1.20", address.data(), 0) == 1);
    Require(address[0] == 192 && address[1] == 168 && address[2] == 1 && address[3] == 20);
    std::array<std::uint8_t, 16> expected{};
    Require(sceNetInetPton(28, "fe80::1:2", expected.data()) == 1);
    address.fill(0);
    Require(sceNetInetPtonEx(28, "fe80::1:2", address.data(), 0) == 1 && address == expected);
    Require(sceNetInetPtonEx(2, "not an address", address.data(), 0) == 0);
    Require(Failed(sceNetInetPtonEx(2, "127.0.0.1", reinterpret_cast<void*>(0x10), 0), 14));
    Require(Failed(sceNetInetPton(28, "::1", reinterpret_cast<void*>(0x10)), 14));
    Require(Failed(sceNetInetPtonEx(99, "127.0.0.1", address.data(), 0), 47));
    Require(Failed(sceNetInetPtonEx(2, nullptr, address.data(), 0), 22));
    *sceNetErrnoLoc() = 123;
    Require(sceNetInetPtonEx(2, "127.0.0.1", nullptr, 0) == 1 && *sceNetErrnoLoc() == 123);
    Require(sceNetInetPtonEx(2, "abc", nullptr, 0) == 0 && *sceNetErrnoLoc() == 123);
    for (const int flags : {1, 0x100, -1}) {
        address.fill(0);
        Require(sceNetInetPtonEx(2, "1.2.3", address.data(), flags) == 1);
        Require(address[0] == 1 && address[1] == 2 && address[2] == 0 && address[3] == 3);
    }
}

static void CheckEtherNtostrErrors() {
    const NetEtherAddr address{{0, 1, 2, 10, 11, 15}};
    std::array<char, 18> text{};
    text.fill('#');
    *sceNetErrnoLoc() = 33;
    Require(Failed(sceNetEtherNtostr(nullptr, text.data(), text.size()), 22));
    *sceNetErrnoLoc() = 33;
    Require(Failed(sceNetEtherNtostr(&address, nullptr, text.size()), 22));
    *sceNetErrnoLoc() = 33;
    Require(Failed(sceNetEtherNtostr(&address, text.data(), text.size() - 1), 22));
    *sceNetErrnoLoc() = 33;
    Require(Failed(sceNetEtherNtostr(&address, text.data(), 0), 22));
    Require(std::all_of(text.begin(), text.end(), [](char character) { return character == '#'; }));
    Require(sceNetEtherNtostr(&address, text.data(), text.size()) == 0);
}

static void CheckEtherAddress() {
    struct GuardedAddress {
        std::uint8_t before;
        NetEtherAddr address;
        std::uint8_t after;
    };
    static_assert(sizeof(GuardedAddress) == 8);
    const GuardedAddress original{0x12, {{0xa5, 0xa5, 0xa5, 0xa5, 0xa5, 0xa5}}, 0x34};
    for (const char* text : {"00:01:02:0A:0b:0F", "00-01-02-0A-0b-0F", "00.01 02+0A/0b_0F", "00:01:02:0A:0b:0F trailing"}) {
        auto output = original;
        const std::array<std::uint8_t, 6> expected{0, 1, 2, 10, 11, 15};
        *sceNetErrnoLoc() = 33;
        Require(sceNetEtherStrton(text, &output.address) == 0);
        Require(std::memcmp(output.address.data, expected.data(), expected.size()) == 0);
        Require(output.before == original.before && output.after == original.after && *sceNetErrnoLoc() == 33);
    }
    for (unsigned value = 0; value < 256; ++value) {
        NetEtherAddr input{};
        for (unsigned index = 0; index < 6; ++index) input.data[index] = static_cast<std::uint8_t>(value + index * 43);
        char text[18]{};
        Require(sceNetEtherNtostr(&input, text, sizeof(text)) == 0);
        auto output = original;
        Require(sceNetEtherStrton(text, &output.address) == 0);
        Require(std::memcmp(input.data, output.address.data, sizeof(input.data)) == 0);
        Require(output.before == original.before && output.after == original.after);
    }
    const char digits[] = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ:-. +";
    for (std::size_t index = 0; index + 1 < sizeof(digits); ++index) {
        const unsigned digit = index < 36 ? index : index < 62 ? index - 26 : 0x7f;
        for (std::size_t position = 0; position < 2; ++position) {
            std::string text = "01:23:45:67:89:ab";
            text[position] = digits[index];
            const std::array<std::uint8_t, 6> expected{static_cast<std::uint8_t>(position == 0 ? digit * 16 + 1 : digit), 0x23, 0x45, 0x67, 0x89, 0xab};
            auto output = original;
            *sceNetErrnoLoc() = 33;
            Require(sceNetEtherStrton(text.c_str(), &output.address) == 0);
            Require(std::memcmp(output.address.data, expected.data(), expected.size()) == 0);
            Require(output.before == original.before && output.after == original.after && *sceNetErrnoLoc() == 33);
        }
    }
    for (const char* text : {"", "0", "0:1:2:a:B:f", "0-1-2-a-B-f", "0:1-2:a-B:f", "0:1:2:3:4", "0:1:2:3:4:",
             "0:1:2:3:4:5:6", "000:1:2:3:4:5", "0:1:2:3:4:555", ":0:1:2:3:4:5", "0::1:2:3:4:5", "0.1.2.3.4.5",
             "0x0:1:2:3:4:5", "0:1:2:3:4:g", "+0:1:2:3:4:5", " 0:1:2:3:4:5", "0:1:2:3:4:5 ", "0:1:2:3:4:5\n", "001a2bcdeff0"}) {
        auto output = original;
        Require(Failed(sceNetEtherStrton(text, &output.address), 22));
        Require(std::memcmp(&output, &original, sizeof(output)) == 0);
    }
    const std::string valid = "00:11:22:33:44:55";
    std::vector<char> fixed(valid.begin(), valid.end());
    auto fixedOutput = original;
    Require(sceNetEtherStrton(fixed.data(), &fixedOutput.address) == 0);
    const std::array<std::uint8_t, 6> fixedExpected{0, 0x11, 0x22, 0x33, 0x44, 0x55};
    Require(std::memcmp(fixedOutput.address.data, fixedExpected.data(), fixedExpected.size()) == 0);
    Require(fixedOutput.before == original.before && fixedOutput.after == original.after);
    for (std::size_t length = 0; length < valid.size(); ++length) {
        std::vector<char> text(length + 1, '\0');
        std::memcpy(text.data(), valid.data(), length);
        auto output = original;
        Require(Failed(sceNetEtherStrton(text.data(), &output.address), 22));
        Require(std::memcmp(&output, &original, sizeof(output)) == 0);
    }
    for (std::size_t position = 0; position < valid.size(); ++position) {
        auto text = valid;
        text[position] = '\0';
        auto output = original;
        Require(Failed(sceNetEtherStrton(text.c_str(), &output.address), 22));
        Require(std::memcmp(&output, &original, sizeof(output)) == 0);
    }
    auto output = original;
    Require(Failed(sceNetEtherStrton(nullptr, &output.address), 22));
    Require(std::memcmp(&output, &original, sizeof(output)) == 0);
    Require(Failed(sceNetEtherStrton(valid.c_str(), nullptr), 22));
    Require(Failed(sceNetEtherStrton(nullptr, nullptr), 22));
    for (std::size_t position = 0; position < valid.size(); ++position) {
        auto text = valid;
        text[position] = static_cast<char>(0xff);
        output = original;
        bool threw = false;
        try {
            Require(sceNetEtherStrton(text.c_str(), &output.address) == 0);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        Require(threw == (position % 3 != 2));
        if (threw) Require(std::memcmp(&output, &original, sizeof(output)) == 0);
        else Require(std::memcmp(output.address.data, fixedExpected.data(), fixedExpected.size()) == 0);
        Require(output.before == original.before && output.after == original.after);
    }
}

static void CheckEtherPointerFaults() {
    const NetEtherAddr address{{0, 1, 2, 10, 11, 15}};
    const NetEtherAddr unchanged{{0xa5, 0xa5, 0xa5, 0xa5, 0xa5, 0xa5}};
    const char valid[] = "00:01:02:0a:0b:0f";
    std::array<char, 18> text{};
    text.fill('#');
    Require(Failed(sceNetEtherNtostr(reinterpret_cast<const NetEtherAddr*>(std::uintptr_t{0x10}), text.data(), text.size()), 14));
    Require(std::all_of(text.begin(), text.end(), [](char character) { return character == '#'; }));
    Require(Failed(sceNetEtherNtostr(&address, reinterpret_cast<char*>(std::uintptr_t{0x10}), text.size()), 14));
    Require(Failed(sceNetEtherNtostr(reinterpret_cast<const NetEtherAddr*>(std::uintptr_t{0x10}), text.data(), 17), 22));
    auto output = unchanged;
    Require(Failed(sceNetEtherStrton(reinterpret_cast<const char*>(std::uintptr_t{0x10}), &output), 14));
    Require(std::memcmp(&output, &unchanged, sizeof(output)) == 0);
    Require(Failed(sceNetEtherStrton(valid, reinterpret_cast<NetEtherAddr*>(std::uintptr_t{0x10})), 14));

    constexpr std::size_t page = 0x4000;
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &physical) == 0);
    void* mapping = nullptr;
    Require(sceKernelMapDirectMemory(&mapping, page * 2, 3, 0, physical, 0) == 0);
    auto* boundary = static_cast<char*>(mapping) + page;
    std::memcpy(boundary - 17, valid, 17);
    std::memset(mapping, '#', text.size());
    Require(sceKernelMprotect(boundary, page, 0) == 0);
    output = unchanged;
    Require(sceNetEtherStrton(boundary - 17, &output) == 0);
    Require(std::memcmp(&output, &address, sizeof(output)) == 0);
    output = unchanged;
    Require(Failed(sceNetEtherStrton(boundary - 16, &output), 14));
    Require(std::memcmp(&output, &unchanged, sizeof(output)) == 0);
    boundary[-16] = '\0';
    Require(Failed(sceNetEtherStrton(boundary - 16, &output), 22));
    Require(std::memcmp(&output, &unchanged, sizeof(output)) == 0);
    Require(Failed(sceNetEtherNtostr(reinterpret_cast<const NetEtherAddr*>(boundary - 5), text.data(), text.size()), 14));
    Require(std::all_of(text.begin(), text.end(), [](char character) { return character == '#'; }));
    std::memcpy(boundary - 17, valid, 17);
    std::memcpy(static_cast<char*>(mapping) + 64, &address, sizeof(address));
    Require(sceKernelMprotect(mapping, page, 1) == 0);
    output = unchanged;
    Require(sceNetEtherStrton(boundary - 17, &output) == 0);
    Require(std::memcmp(&output, &address, sizeof(output)) == 0);
    Require(sceNetEtherNtostr(reinterpret_cast<const NetEtherAddr*>(static_cast<char*>(mapping) + 64), text.data(), text.size()) == 0);
    Require(std::strcmp(text.data(), valid) == 0);
    Require(Failed(sceNetEtherNtostr(&address, static_cast<char*>(mapping), 18), 14));
    Require(std::all_of(static_cast<char*>(mapping), static_cast<char*>(mapping) + 18, [](char character) { return character == '#'; }));
    Require(Failed(sceNetEtherStrton(valid, static_cast<NetEtherAddr*>(mapping)), 14));
    Require(std::all_of(static_cast<char*>(mapping), static_cast<char*>(mapping) + 18, [](char character) { return character == '#'; }));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(physical, page * 2) == 0);
}

static void CheckAcceptLengthFirst() {
    std::array<std::uint8_t, 28> peer{};
    Require(Failed(sceNetAccept(-1, peer.data(), nullptr), 14));
    const int stream = sceNetSocket("accept-length", 2, 1, 6);
    Require(stream >= 0);
    Require(Failed(sceNetAccept(stream, peer.data(), nullptr), 14));
    Require(Failed(sceNetAccept(stream, peer.data(), reinterpret_cast<std::uint32_t*>(0x10)), 14));
    std::uint32_t size = peer.size();
    Require(Failed(sceNetAccept(stream, peer.data(), &size), 22) && size == peer.size());
    Require(sceNetSocketClose(stream) == 0);
}

static void CheckSystemTime() {
    *sceNetErrnoLoc() = 22;
    sceNetGetSystemTime(nullptr);
    Require(*sceNetErrnoLoc() == 22);
    std::array<std::uint64_t, 3> output{0x123456789abcdef0ULL, UINT64_MAX, 0xfedcba9876543210ULL};
    std::uint64_t previous = 0;
    for (int i = 0; i < 64; ++i) {
        output[1] = UINT64_MAX;
        const auto before = sceKernelGetProcessTime();
        sceNetGetSystemTime(&output[1]);
        const auto after = sceKernelGetProcessTime();
        Require(before <= output[1] && output[1] <= after && previous <= output[1]);
        Require(output[0] == 0x123456789abcdef0ULL && output[2] == 0xfedcba9876543210ULL);
        Require(*sceNetErrnoLoc() == 22);
        previous = output[1];
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    sceNetGetSystemTime(&output[1]);
    Require(output[1] > previous);
    errno = 71;
    sceNetGetSystemTime(reinterpret_cast<std::uint64_t*>(0x10));
    Require(*sceNetErrnoLoc() == 22 && errno == 71);
}

static void CheckSendErrors() {
    constexpr int NoSignal = 0x20000;
    char byte = 'x';
    NetIovec vector{&byte, 1};
    NetMsghdr message{nullptr, 0, &vector, 1, nullptr, 0, 0};
    const int datagram = sceNetSocket("send-errors-datagram", 2, 2, 17);
    Require(datagram >= 0);
    Require(Failed(sceNetSend(datagram, &byte, 1, 0), 39));
    Require(Failed(sceNetSendto(datagram, &byte, 1, 0, nullptr, 0), 39));
    Require(Failed(sceNetSendmsg(datagram, &message, 0), 39));
    Require(sceNetSocketClose(datagram) == 0);
    const int listener = sceNetSocket("send-errors-listener", 2, 1, 6);
    const int client = sceNetSocket("send-errors-client", 2, 1, 6);
    Require(listener >= 0 && client >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    Require(sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 1) == 0);
    Require(sceNetGetsockname(listener, address.data(), &size) == 0);
    Require(sceNetConnect(client, address.data(), size) == 0);
    const int accepted = sceNetAccept(listener, nullptr, nullptr);
    Require(accepted >= 0 && sceNetSocketClose(accepted) == 0);
    std::int64_t sent = 0;
    for (int i = 0; i < 100 && sent >= 0; ++i) {
        sent = sceNetSend(client, &byte, 1, NoSignal);
        if (sent >= 0) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    Require(Failed(sent, 32));
    Require(Failed(sceNetSendto(client, &byte, 1, NoSignal, nullptr, 0), 32));
    Require(Failed(sceNetSendmsg(client, &message, NoSignal), 32));
    const int reset = sceNetSocket("send-errors-reset", 2, 1, 6);
    Require(reset >= 0 && sceNetConnect(reset, address.data(), size) == 0);
    const int unread = sceNetAccept(listener, nullptr, nullptr);
    Require(unread >= 0 && sceNetSend(reset, "unread", 6, NoSignal) == 6);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    Require(sceNetSocketClose(unread) == 0);
    sent = 0;
    for (int i = 0; i < 100 && sent >= 0; ++i) {
        sent = sceNetSend(reset, &byte, 1, NoSignal);
        if (sent >= 0) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    Require(Failed(sent, 32));
    Require(sceNetSocketClose(reset) == 0);
    Require(sceNetSocketClose(client) == 0 && sceNetSocketClose(listener) == 0);
    const int resetter = socket_nid_postfix(2, 1, 0);
    address = {16, 2, 0, 0, 127, 0, 0, 1};
    size = address.size();
    Require(resetter >= 0 && bind_nid_postfix(resetter, address.data(), size) == 0 && listen_nid_postfix(resetter, 1) == 0);
    Require(getsockname_nid_postfix(resetter, address.data(), &size) == 0);
    for (int call = 0; call < 3; ++call) {
        const int sender = sceNetSocket("send-errors-peer-reset", 2, 1, 6);
        Require(sender >= 0 && sceNetConnect(sender, address.data(), size) == 0);
        const int peer = accept_nid_postfix(resetter, nullptr, nullptr);
        const std::array<std::int32_t, 2> resetOnClose{1, 0};
        Require(peer >= 0 && setsockopt_nid_postfix(peer, 0xffff, 0x80, resetOnClose.data(), sizeof(resetOnClose)) == 0);
        Require(close_nid_postfix(peer) == 0);
        GuestPollDescriptor readable{sender, 1, 0};
        Require(poll_nid_postfix(&readable, 1, 1000) == 1);
        sent = call == 0 ? sceNetSend(sender, &byte, 1, NoSignal)
            : call == 1 ? sceNetSendto(sender, &byte, 1, NoSignal, nullptr, 0)
                        : sceNetSendmsg(sender, &message, NoSignal);
        Require(Failed(sent, 32));
        Require(sceNetSocketClose(sender) == 0);
    }
    Require(close_nid_postfix(resetter) == 0);
}

static void CheckUsleep() {
    Require(CaptureStdout([] { Require(sceNetUsleep(0) == 0); }).empty());
    const auto start = std::chrono::steady_clock::now();
    Require(sceNetUsleep(2000) == 0);
    Require(std::chrono::steady_clock::now() - start >= std::chrono::microseconds(2000));
    const std::string printed = CaptureStdout([] {
        *sceNetErrnoLoc() = 0;
        Require(Failed(sceNetUsleep(-1), 22));
        *sceNetErrnoLoc() = 0;
        Require(Failed(sceNetUsleep(INT32_MIN), 22));
    });
    Require(printed == "[LIBNET] usleep -1\n[LIBNET] usleep -2147483648\n");
}

static void CheckEmptyDatagramReceive() {
    const int receiver = sceNetSocket("empty-datagram", 2, 2, 17);
    const int sender = sceNetSocket("empty-datagram-sender", 2, 2, 17);
    Require(receiver >= 0 && sender >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    Require(sceNetBind_nid_postfix(receiver, address.data(), address.size()) == 0);
    Require(sceNetGetsockname(receiver, address.data(), &size) == 0 && size == address.size());
    Require(sceNetRecv(receiver, nullptr, 0, 0x80) == 0);
    auto answers = std::async(std::launch::async, [receiver] {
        char byte = 'p';
        std::array<std::uint8_t, 16> source{};
        source.fill(0xaa);
        std::uint32_t sourceSize = source.size();
        NetIovec vector{&byte, 0};
        NetMsghdr message{source.data(), static_cast<std::uint32_t>(source.size()), &vector, 1, nullptr, 0, -1};
        return sceNetRecv(receiver, &byte, 0, 0) == 0 &&
            sceNetRecvfrom(receiver, &byte, 0, 0, source.data(), &sourceSize) == 0 && sourceSize == 0 &&
            sceNetRecvmsg(receiver, &message, 0) == 0 && message.name_length == 0 && message.flags == 0 &&
            byte == 'p' && source[0] == 0xaa;
    });
    const bool answered = answers.wait_for(std::chrono::seconds(1)) == std::future_status::ready;
    for (int sent = 0; sent < 3 && answers.wait_for(std::chrono::milliseconds(200)) != std::future_status::ready; ++sent)
        Require(sceNetSendto(sender, "x", 1, 0, address.data(), size) == 1);
    Require(answered && answers.get());
    Require(sceNetSendto(sender, "y", 1, 0, address.data(), size) == 1);
    char received = 0;
    Require(sceNetRecv(receiver, &received, 1, 0) == 1 && received == 'y');
    Require(sceNetSocketClose(sender) == 0 && sceNetSocketClose(receiver) == 0);
}

static void CheckEpollIdent() {
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    const int receiver = sceNetSocket("epoll-ident", 2, 2, 17);
    const int sender = sceNetSocket("epoll-ident-sender", 2, 2, 17);
    Require(receiver >= 0 && sender >= 0);
    Require(sceNetBind_nid_postfix(receiver, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(receiver, address.data(), &size) == 0 && size == address.size());
    const int epoll = sceNetEpollCreate("epoll-ident", 0);
    Require(epoll >= 0);
    NetEpollEvent registration{};
    registration.events = 1;
    registration.reserved = 0x5a5a5a5a;
    registration.ident = 0x123456789abcdef0;
    registration.data.u64 = 0x1122334455667788;
    Require(sceNetEpollControl(epoll, 1, receiver, &registration) == 0);
    const char payload[] = "ident";
    Require(sceNetSendto(sender, payload, sizeof(payload), 0, address.data(), address.size()) == sizeof(payload));
    NetEpollEvent ready{};
    Require(sceNetEpollWait(epoll, &ready, 1, 1000000) == 1);
    Require(ready.events == 1 && ready.reserved == 0 && ready.ident == static_cast<std::uint64_t>(receiver));
    Require(ready.data.u64 == 0x1122334455667788);
    Require(sceNetEpollDestroy(epoll) == 0);
    Require(sceNetSocketClose(sender) == 0 && sceNetSocketClose(receiver) == 0);
}

static void CheckConnectedStreamSendto() {
    const int listener = sceNetSocket("ignored-listener", 2, 1, 6);
    const int client = sceNetSocket("ignored-client", 2, 1, 6);
    Require(listener >= 0 && client >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    Require(sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 1) == 0);
    Require(sceNetGetsockname(listener, address.data(), &size) == 0 && sceNetConnect(client, address.data(), size) == 0);
    const int accepted = sceNetAccept(listener, nullptr, nullptr);
    Require(accepted >= 0);
    std::array<std::uint8_t, 28> other{28, 28};
    other[23] = 1;
    const std::array<std::uint8_t, 16> elsewhere{16, 2, 0, 9, 10, 0, 0, 1};
    Require(sceNetSendto(client, "ab", 2, 0, other.data(), other.size()) == 2);
    Require(sceNetSendto(client, "cd", 2, 0, elsewhere.data(), elsewhere.size()) == 2);
    char tail[] = "ef";
    NetIovec vector{tail, 2};
    NetMsghdr message{other.data(), static_cast<std::uint32_t>(other.size()), &vector, 1, nullptr, 0, 0};
    Require(sceNetSendmsg(client, &message, 0) == 2);
    Require(Failed(sceNetSendto(client, "x", 1, 0, other.data(), 1), 22));
    Require(Failed(sceNetSendto(client, "x", 1, 0, other.data(), 256), 63));
    Require(Failed(sceNetSendto(client, "x", 1, 0, reinterpret_cast<const void*>(0x10), 16), 14));
    char received[7]{};
    std::size_t total = 0;
    while (total < 6) {
        const auto count = sceNetRecv(accepted, received + total, 6 - total, 0);
        Require(count > 0);
        total += static_cast<std::size_t>(count);
    }
    Require(std::memcmp(received, "abcdef", 6) == 0);
    for (const int socket : {accepted, client, listener}) Require(sceNetSocketClose(socket) == 0);
}

static void CheckEpollClosedStream(bool kernel) {
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    const int listener = kernel ? socket_nid_postfix(2, 1, 0) : sceNetSocket("closed-stream-listener", 2, 1, 6);
    Require(listener >= 0);
    Require((kernel ? bind_nid_postfix(listener, address.data(), address.size()) : sceNetBind_nid_postfix(listener, address.data(), address.size())) == 0);
    Require((kernel ? listen_nid_postfix(listener, 1) : sceNetListen(listener, 1)) == 0);
    std::uint32_t size = address.size();
    Require((kernel ? getsockname_nid_postfix(listener, address.data(), &size) : sceNetGetsockname(listener, address.data(), &size)) == 0);
    const int client = sceNetSocket("closed-stream-client", 2, 1, 6);
    Require(client >= 0 && sceNetConnect(client, address.data(), address.size()) == 0);
    const int accepted = kernel ? accept_nid_postfix(listener, nullptr, nullptr) : sceNetAccept(listener, nullptr, nullptr);
    Require(accepted >= 0);
    const int epoll = sceNetEpollCreate("epoll-closed-stream", 0);
    Require(epoll >= 0);
    NetEpollEvent registration{};
    registration.events = 1;
    registration.ident = static_cast<std::uint64_t>(accepted);
    Require(sceNetEpollControl(epoll, 1, accepted, &registration) == 0);
    Require(sceNetSocketClose(client) == 0);
    NetEpollEvent ready{};
    Require(sceNetEpollWait(epoll, &ready, 1, 1000000) == 1 && ready.events == 1);
    char byte = 0;
    Require((kernel ? recv_nid_postfix(accepted, &byte, 1, 0) : sceNetRecv(accepted, &byte, 1, 0)) == 0);
    registration.events = 3;
    Require(sceNetEpollControl(epoll, 2, accepted, &registration) == 0);
    Require(sceNetEpollWait(epoll, &ready, 1, 0) == 1 && ready.events == 3);
    Require((kernel ? shutdown_nid_postfix(accepted, 1) : sceNetShutdown(accepted, 1)) == 0);
    registration.events = 1;
    Require(sceNetEpollControl(epoll, 2, accepted, &registration) == 0);
    Require(sceNetEpollWait(epoll, &ready, 1, 0) == 1 && ready.events == (1 | 16));
    Require(sceNetEpollDestroy(epoll) == 0);
    Require((kernel ? close_nid_postfix(accepted) : sceNetSocketClose(accepted)) == 0);
    Require((kernel ? close_nid_postfix(listener) : sceNetSocketClose(listener)) == 0);
}

static void CheckEpollUnconnectedStream(int family, bool kernel) {
    const int stream = kernel ? socket_nid_postfix(family, 1, 0) : sceNetSocket("unconnected-stream", family, 1, 6);
    const int epoll = sceNetEpollCreate("epoll-unconnected-stream", 0);
    Require(stream >= 0 && epoll >= 0);
    NetEpollEvent registration{};
    registration.ident = static_cast<std::uint64_t>(stream);
    int operation = 1;
    NetEpollEvent ready{};
    for (const std::uint32_t events : {1u, 2u, 3u}) {
        registration.events = events;
        Require(sceNetEpollControl(epoll, operation, stream, &registration) == 0);
        operation = 2;
        Require(sceNetEpollWait(epoll, &ready, 1, 0) == 0);
        const auto start = std::chrono::steady_clock::now();
        Require(sceNetEpollWait(epoll, &ready, 1, 20000) == 0);
        Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(20));
    }
    if (family == 2) {
        const int listener = sceNetSocket("unconnected-stream-listener", 2, 1, 6);
        std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
        std::uint32_t size = address.size();
        Require(listener >= 0 && sceNetBind_nid_postfix(listener, address.data(), size) == 0 && sceNetListen(listener, 1) == 0);
        Require(sceNetGetsockname(listener, address.data(), &size) == 0);
        Require((kernel ? connect_nid_postfix(stream, address.data(), size) : sceNetConnect(stream, address.data(), size)) == 0);
        Require(sceNetEpollWait(epoll, &ready, 1, 1000000) == 1 && ready.events == 2);
        Require(sceNetSocketClose(listener) == 0);
    }
#ifdef __linux__
    if (kernel) {
        const int listener = socket_nid_postfix(family, 1, 0);
        Require(listener >= 0 && listen_nid_postfix(listener, 1) == 0);
        Require(sceNetEpollControl(epoll, 3, stream, nullptr) == 0);
        registration.events = 1;
        registration.ident = static_cast<std::uint64_t>(listener);
        Require(sceNetEpollControl(epoll, 1, listener, &registration) == 0);
        Require(sceNetEpollWait(epoll, &ready, 1, 0) == 0);
        Require(shutdown_nid_postfix(listener, 2) == -1 && *__error_nid_postfix() == 57);
        Require(sceNetEpollWait(epoll, &ready, 1, 1000000) == 1 && ready.ident == static_cast<std::uint64_t>(listener));
        Require(close_nid_postfix(listener) == 0);
    }
#endif
    Require(sceNetEpollDestroy(epoll) == 0 && (kernel ? close_nid_postfix(stream) : sceNetSocketClose(stream)) == 0);
}

#ifdef __linux__
static std::atomic<std::int64_t> sendWhileConnectStarts{0};
static std::atomic<int> connectWhileConnectStarts{0};

static void SendWhileConnectStarts(int socket) {
    GuestSceNetTest::SetConnectStartForTests_nid_no_patch(nullptr);
    sendWhileConnectStarts = sceNetSend(socket, "x", 1, 0);
    const std::array<std::uint8_t, 16> multicast{16, 2, 0x1f, 0x90, 224, 0, 0, 1};
    connectWhileConnectStarts = sceNetConnect(socket, multicast.data(), multicast.size());
}

static std::array<std::uint8_t, 16> reconnectWhileSendPolls{};
static std::atomic<int> refusedReconnect{0};
static std::atomic<int> pendingReconnect{0};
static std::atomic<int> pendingReconnectError{0};

static void ConnectAgainWhileSendPolls(int socket) {
    GuestSceNetTest::SetSendPolledForTests_nid_no_patch(nullptr);
    refusedReconnect = sceNetConnect(socket, reconnectWhileSendPolls.data(), reconnectWhileSendPolls.size());
    pendingReconnect = sceNetConnect(socket, reconnectWhileSendPolls.data(), reconnectWhileSendPolls.size());
    pendingReconnectError = *sceNetErrnoLoc();
}

static std::array<std::uint8_t, 16> connectWhenSendStarts{};
static std::atomic<int> connectWhenSendStartsResult{0};
static std::atomic<int> connectWhenSendStartsError{0};

static void ConnectWhenSendStarts(int socket) {
    GuestSceNetTest::SetSendStartForTests_nid_no_patch(nullptr);
    connectWhenSendStartsResult = sceNetConnect(socket, connectWhenSendStarts.data(), connectWhenSendStarts.size());
    connectWhenSendStartsError = *sceNetErrnoLoc();
}

static void CheckSendDuringConnect() {
    const int listener = socket_nid_postfix(2, 1, 0);
    Require(listener >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(listener, address.data(), address.size()) == 0 && listen_nid_postfix(listener, 0) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(listener, address.data(), &size) == 0);
    const int on = 1;
    std::vector<int> clients;
    int pending = -1;
    for (int attempt = 0; attempt < 8 && pending < 0; ++attempt) {
        const int client = sceNetSocket("pending-connect", 2, 1, 6);
        Require(client >= 0 && sceNetSetsockopt(client, 0xffff, 0x1200, &on, sizeof(on)) == 0);
        clients.push_back(client);
        sendWhileConnectStarts = 0;
        connectWhileConnectStarts = 0;
        GuestSceNetTest::SetConnectStartForTests_nid_no_patch(SendWhileConnectStarts);
        const int connected = sceNetConnect(client, address.data(), address.size());
        const int connectError = *sceNetErrnoLoc();
        GuestSceNetTest::SetConnectStartForTests_nid_no_patch(nullptr);
        Require(sendWhileConnectStarts == static_cast<int>(0x80410100u | 57));
        Require(connectWhileConnectStarts < 0);
        if (connected == 0) continue;
        Require(connectError == 36);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        std::array<std::uint8_t, 16> peer{};
        std::uint32_t peerSize = peer.size();
        if (sceNetGetpeername(client, peer.data(), &peerSize) != 0) pending = client;
    }
    Require(pending >= 0);
    Require(Failed(sceNetSend(pending, "x", 1, 0), 57));
    Require(Failed(sceNetSendto(pending, "x", 1, 0, nullptr, 0), 57));
    char byte = 'x';
    NetIovec out[] = {{&byte, 1}};
    NetMsghdr message{nullptr, 0, out, 1, nullptr, 0, 0};
    Require(Failed(sceNetSendmsg(pending, &message, 0), 57));
    const int closed = socket_nid_postfix(2, 1, 0);
    std::array<std::uint8_t, 16> closedAddress{16, 2, 0, 0, 127, 0, 0, 1};
    Require(closed >= 0 && bind_nid_postfix(closed, closedAddress.data(), closedAddress.size()) == 0);
    size = closedAddress.size();
    Require(getsockname_nid_postfix(closed, closedAddress.data(), &size) == 0);
    const int stale = sceNetSocket("stale-send", 2, 1, 6);
    Require(stale >= 0 && sceNetSetsockopt(stale, 0xffff, 0x1200, &on, sizeof(on)) == 0);
    Require(Failed(sceNetConnect(stale, closedAddress.data(), closedAddress.size()), 36));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    reconnectWhileSendPolls = address;
    GuestSceNetTest::SetSendPolledForTests_nid_no_patch(ConnectAgainWhileSendPolls);
    const auto staleSend = sceNetSend(stale, "x", 1, 0);
    GuestSceNetTest::SetSendPolledForTests_nid_no_patch(nullptr);
    Require(refusedReconnect < 0 && pendingReconnect < 0 && pendingReconnectError == 36);
    Require(Failed(staleSend, 57));
    Require(Failed(sceNetSend(stale, "x", 1, 0), 57));
    const int late = sceNetSocket("late-connect", 2, 1, 6);
    Require(late >= 0 && Failed(sceNetConnect(late, closedAddress.data(), closedAddress.size()), 61));
    Require(sceNetSetsockopt(late, 0xffff, 0x1200, &on, sizeof(on)) == 0);
    connectWhenSendStarts = address;
    GuestSceNetTest::SetSendStartForTests_nid_no_patch(ConnectWhenSendStarts);
    const auto lateSend = sceNetSend(late, "x", 1, 0);
    GuestSceNetTest::SetSendStartForTests_nid_no_patch(nullptr);
    Require(connectWhenSendStartsResult < 0 && connectWhenSendStartsError == 36);
    Require(Failed(lateSend, 57));
    Require(sceNetSocketClose(late) == 0);
    const int open = socket_nid_postfix(2, 1, 0);
    std::array<std::uint8_t, 16> openAddress{16, 2, 0, 0, 127, 0, 0, 1};
    Require(open >= 0 && bind_nid_postfix(open, openAddress.data(), openAddress.size()) == 0 && listen_nid_postfix(open, 8) == 0);
    size = openAddress.size();
    Require(getsockname_nid_postfix(open, openAddress.data(), &size) == 0);
    const int timed = sceNetSocket("timed-connect", 2, 1, 6);
    const int timeout = 2000000;
    Require(timed >= 0 && sceNetSetsockopt(timed, 0xffff, 0x1109, &timeout, sizeof(timeout)) == 0);
    sendWhileConnectStarts = 0;
    connectWhileConnectStarts = 0;
    GuestSceNetTest::SetConnectStartForTests_nid_no_patch(SendWhileConnectStarts);
    const int timedConnected = sceNetConnect(timed, openAddress.data(), openAddress.size());
    GuestSceNetTest::SetConnectStartForTests_nid_no_patch(nullptr);
    Require(sendWhileConnectStarts == static_cast<int>(0x80410100u | 57));
    Require(connectWhileConnectStarts < 0);
    Require(timedConnected == 0 && sceNetSend(timed, "x", 1, 0) == 1);
    Require(sceNetSocketClose(timed) == 0 && close_nid_postfix(open) == 0);
    Require(sceNetSocketClose(stale) == 0 && close_nid_postfix(closed) == 0);
    for (const int client : clients) Require(sceNetSocketClose(client) == 0);
    Require(close_nid_postfix(listener) == 0);
}
#endif

static void CheckTcpNoDelay() {
    const int stream = sceNetSocket("tcp-nodelay", 2, 1, 6);
    const int datagram = sceNetSocket("tcp-nodelay-udp", 2, 2, 17);
    Require(stream >= 0 && datagram >= 0);
    int value = -1;
    std::uint32_t size = sizeof(value);
    Require(sceNetGetsockopt(stream, 6, 1, &value, &size) == 0 && size == sizeof(value) && value == 0);
    const int on = 1;
    const int off = 0;
    Require(sceNetSetsockopt(stream, 6, 1, &on, sizeof(on)) == 0);
    Require(sceNetGetsockopt(stream, 6, 1, &value, &size) == 0 && value == 4);
    Require(setsockopt_nid_postfix(stream, 6, 1, &off, sizeof(off)) == 0);
    Require(sceNetGetsockopt(stream, 6, 1, &value, &size) == 0 && value == 0);
    Require(Failed(sceNetSetsockopt(stream, 6, 0x7777, &on, sizeof(on)), 42));
    Require(Failed(sceNetGetsockopt(stream, 6, 0x7777, &value, &size), 42));
    Require(Failed(sceNetSetsockopt(datagram, 6, 1, &on, sizeof(on)), 22));
    Require(Failed(sceNetGetsockopt(datagram, 6, 1, &value, &size), 22));
    Require(Failed(sceNetSetsockopt(datagram, 6, 2, &on, sizeof(on)), 22));
    Require(sceNetSocketClose(stream) == 0 && sceNetSocketClose(datagram) == 0);
}

static void CheckTcpFlagOptions() {
    const auto read = [](int socket, int option) {
        int value = -1;
        std::uint32_t size = sizeof(value);
        Require(sceNetGetsockopt(socket, 6, option, &value, &size) == 0 && size == sizeof(value));
        return value;
    };
    const int on = 7;
    const int off = 0;
    const int listener = sceNetSocket("tcp-flags", 2, 1, 6);
    const int client = sceNetSocket("tcp-flags-client", 2, 1, 6);
    const int datagram = sceNetSocket("tcp-flags-udp", 2, 2, 17);
    Require(listener >= 0 && client >= 0 && datagram >= 0);
    for (const auto [option, bit] : {std::array{4, 0x1000}, std::array{8, 0x8}, std::array{0x80, 0x10000}}) {
        Require(read(listener, option) == 0);
        Require(sceNetSetsockopt(listener, 6, option, &on, sizeof(on)) == 0 && read(listener, option) == bit);
        Require(Failed(sceNetSetsockopt(listener, 6, option, &off, sizeof(off) - 1), 22));
        Require(Failed(sceNetSetsockopt(listener, 6, option, nullptr, sizeof(off)), 14) && read(listener, option) == bit);
        Require(sceNetSetsockopt(listener, 6, option, &off, sizeof(off)) == 0 && read(listener, option) == 0);
        int value = 0;
        std::uint32_t size = sizeof(value);
        Require(Failed(sceNetSetsockopt(datagram, 6, option, &on, sizeof(on)), 22) && Failed(sceNetGetsockopt(datagram, 6, option, &value, &size), 22));
        Require(sceNetSetsockopt(listener, 6, option, &on, sizeof(on)) == 0);
    }
    int noDelay = -1;
    std::uint32_t noDelaySize = sizeof(noDelay);
    Require(sceNetGetsockopt(listener, 6, 1, &noDelay, &noDelaySize) == 0 && noDelay == 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    Require(sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 1) == 0);
    Require(sceNetGetsockname(listener, address.data(), &size) == 0 && sceNetConnect(client, address.data(), size) == 0);
    const int accepted = sceNetAccept(listener, nullptr, nullptr);
    Require(accepted >= 0);
    Require(read(accepted, 4) == 0x1000 && read(accepted, 8) == 0 && read(accepted, 0x80) == 0 && read(client, 4) == 0);
    for (const int descriptor : {accepted, client, listener, datagram}) Require(sceNetSocketClose(descriptor) == 0);
}

static bool ipv6Unavailable = false;

static bool HostIpv6LoopbackUnavailable() {
#ifdef _WIN32
    static const bool winsockReady = [] {
        WSADATA data{};
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    Require(winsockReady);
#endif
    const auto hostSocket = ::socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
#ifdef _WIN32
    if (hostSocket == INVALID_SOCKET) {
        const int error = WSAGetLastError();
        return error == WSAEAFNOSUPPORT || error == WSAEPROTONOSUPPORT;
    }
#else
    if (hostSocket < 0) return errno == EAFNOSUPPORT || errno == EPROTONOSUPPORT;
#endif

    sockaddr_in6 loopback{};
    loopback.sin6_family = AF_INET6;
    loopback.sin6_port = htons(9);
    loopback.sin6_addr = in6addr_loopback;
    const char payload = 0;
    const auto sent = ::sendto(hostSocket, &payload, sizeof(payload), 0,
        reinterpret_cast<const sockaddr*>(&loopback), sizeof(loopback));
#ifdef _WIN32
    const int error = sent < 0 ? WSAGetLastError() : 0;
    closesocket(hostSocket);
    return sent < 0 && (error == WSAEADDRNOTAVAIL || error == WSAENETUNREACH || error == WSAEHOSTUNREACH);
#else
    const int error = sent < 0 ? errno : 0;
    close(hostSocket);
    return sent < 0 && (error == EADDRNOTAVAIL || error == ENETUNREACH || error == EHOSTUNREACH);
#endif
}

static void CheckRejectedAddressText(const char* text) {
    std::array<std::uint8_t, 16> address;
    address.fill(0xa5);
    Require(sceNetInetPton(28, text, address.data()) == 0);
    Require(address[0] == 0xa5 && address[15] == 0xa5);
}

static void CheckStreamMulticast() {
    for (const int family : {2, 28}) {
        if (family == 28 && ipv6Unavailable) continue;
        const std::uint32_t addressSize = family == 2 ? 16 : 28;
        std::array<std::uint8_t, 28> multicast{};
        multicast[0] = static_cast<std::uint8_t>(addressSize);
        multicast[1] = static_cast<std::uint8_t>(family);
        multicast[2] = 0x1f;
        multicast[3] = 0x90;
        if (family == 2) {
            multicast[4] = 224;
            multicast[7] = 1;
        } else {
            multicast[8] = 0xff;
            multicast[9] = 0x02;
            multicast[23] = 1;
        }
        const int unbound = sceNetSocket("stream-multicast", family, 1, 6);
        Require(unbound >= 0);
        const bool bindRefused = Failed(sceNetBind_nid_postfix(unbound, multicast.data(), addressSize), 47);
        const bool connectRefused = Failed(sceNetConnect(unbound, multicast.data(), addressSize), 47);
        std::array<std::uint8_t, 28> loopback{};
        loopback[0] = static_cast<std::uint8_t>(addressSize);
        loopback[1] = static_cast<std::uint8_t>(family);
        if (family == 2) {
            loopback[4] = 127;
            loopback[7] = 1;
        } else {
            loopback[23] = 1;
        }
        const int listener = sceNetSocket("stream-multicast-listener", family, 1, 6);
        Require(listener >= 0 && sceNetBind_nid_postfix(listener, loopback.data(), addressSize) == 0 && sceNetListen(listener, 4) == 0);
        std::uint32_t size = loopback.size();
        Require(sceNetGetsockname(listener, loopback.data(), &size) == 0);
        const int client = sceNetSocket("stream-multicast-client", family, 1, 6);
        Require(client >= 0 && sceNetConnect(client, loopback.data(), addressSize) == 0);
        const bool connectedKeepsEisconn = Failed(sceNetConnect(client, multicast.data(), addressSize), 56);
        for (const int descriptor : {client, listener, unbound}) Require(sceNetSocketClose(descriptor) == 0);
        Require(bindRefused && connectRefused && connectedKeepsEisconn);
    }
}

static void CheckLinkLocalAllNodesIpv6() {
    Require(reinterpret_cast<std::uintptr_t>(sce_net_in6addr_linklocal_allnodes) % alignof(std::uint32_t) == 0);
    std::array<std::uint8_t, 16> address{};
    Require(sceNetInetPton(28, "ff02::1", address.data()) == 1);
    Require(std::memcmp(sce_net_in6addr_linklocal_allnodes, address.data(), address.size()) == 0);
    std::array<char, 9> text;
    text.fill('x');
    Require(sceNetInetNtop(28, sce_net_in6addr_linklocal_allnodes, text.data(), 7) == nullptr && *sceNetErrnoLoc() == 28);
    Require(sceNetInetNtop(28, sce_net_in6addr_linklocal_allnodes, text.data(), 8) == text.data());
    Require(std::strcmp(text.data(), "ff02::1") == 0 && text[8] == 'x');
    address.fill(0xa5);
    Require(sceNetInetPton(28, text.data(), address.data()) == 1);
    Require(std::memcmp(sce_net_in6addr_linklocal_allnodes, address.data(), address.size()) == 0);
}

template <std::size_t TSize>
static bool Untouched(const std::array<std::uint8_t, TSize>& bytes, std::uint32_t from) {
    return std::all_of(bytes.begin() + from, bytes.end(), [](auto byte) { return byte == 0xa5; });
}

static void CheckDatagramAddressLengths(int family) {
    if (family == 28 && ipv6Unavailable) return;
    const std::uint32_t addressSize = family == 2 ? 16 : 28;
    std::array<std::uint8_t, 28> destination{};
    destination[0] = static_cast<std::uint8_t>(addressSize);
    destination[1] = static_cast<std::uint8_t>(family);
    if (family == 2) { destination[4] = 127; destination[7] = 1; }
    else destination[23] = 1;
    const int receiver = sceNetSocket("length-receiver", family, 2, 17);
    const int sender = sceNetSocket("length-sender", family, 2, 17);
    Require(receiver >= 0 && sender >= 0);
    Require(sceNetBind_nid_postfix(receiver, destination.data(), addressSize) == 0);
    std::uint32_t size = destination.size();
    Require(sceNetGetsockname(receiver, destination.data(), &size) == 0 && size == addressSize);
    Require(sceNetConnect(sender, destination.data(), addressSize) == 0);
    std::array<std::uint8_t, 28> source{};
    size = source.size();
    Require(sceNetGetsockname(sender, source.data(), &size) == 0 && size == addressSize);
    const char payload[] = "address length";
    Require(sceNetSend(sender, payload, sizeof(payload), 0) == sizeof(payload));
    std::array<std::uint8_t, 28> faultAddress{};
    char first[sizeof(payload)]{};
    Require(Failed(sceNetRecvfrom(receiver, first, sizeof(first), 0, faultAddress.data(), reinterpret_cast<std::uint32_t*>(0x10)), 14));
    size = addressSize;
    Require(Failed(sceNetRecvfrom(receiver, first, sizeof(first), 2, reinterpret_cast<void*>(0x10), &size), 14));
    Require(size == addressSize);
    Require(sceNetRecvfrom(receiver, first, sizeof(first), 0, faultAddress.data(), &size) == sizeof(payload));
    Require(std::memcmp(first, payload, sizeof(payload)) == 0);
    for (const std::uint32_t capacity : {0u, 1u, 2u, addressSize - 1, addressSize, 32u, UINT32_MAX}) {
        const auto copied = std::min(capacity, addressSize);
        std::array<std::uint8_t, 32> address;
        address.fill(0xa5);
        size = capacity;
        Require(sceNetGetsockname(receiver, address.data(), &size) == 0 && size == copied);
        Require(std::memcmp(address.data(), destination.data(), copied) == 0 && Untouched(address, copied));
        char received[sizeof(payload)]{};
        Require(sceNetSend(sender, payload, sizeof(payload), 0) == sizeof(payload));
        address.fill(0xa5);
        size = capacity;
        Require(sceNetRecvfrom(receiver, received, sizeof(received), 2, address.data(), &size) == sizeof(payload));
        Require(size == copied && std::memcmp(address.data(), source.data(), copied) == 0 && Untouched(address, copied));
        address.fill(0xa5);
        NetIovec in[] = {{received, sizeof(received)}};
        NetMsghdr message{address.data(), capacity, in, 1, nullptr, 0, -1};
        Require(sceNetRecvmsg(receiver, &message, 0) == sizeof(payload) && std::memcmp(received, payload, sizeof(payload)) == 0);
        Require(message.name_length == copied && std::memcmp(address.data(), source.data(), copied) == 0 && Untouched(address, copied));
    }
    Require(sceNetSocketClose(sender) == 0 && sceNetSocketClose(receiver) == 0);
}

static void CheckRecvmsgOversizedNameCapacity(int family) {
    if (family == 28 && (ipv6Unavailable || HostIpv6LoopbackUnavailable())) return;
    constexpr std::size_t page = 0x4000;
    const std::uint32_t addressSize = family == 2 ? 16 : 28;
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &physical) == 0);
    void* mapping = nullptr;
    Require(sceKernelMapDirectMemory(&mapping, page * 2, 3, 0, physical, 0) == 0);
    auto* boundary = static_cast<std::uint8_t*>(mapping) + page;
    Require(sceKernelMprotect(boundary, page, 0) == 0);
    auto* name = boundary - addressSize - 8;
    std::memset(name - 8, 0xa5, 8 + addressSize + 8);
    const int receiver = sceNetSocket("recvmsg-oversized-name-receiver", family, 2, 17);
    const int sender = sceNetSocket("recvmsg-oversized-name-sender", family, 2, 17);
    Require(receiver >= 0 && sender >= 0);
    std::array<std::uint8_t, 28> destination{};
    destination[0] = static_cast<std::uint8_t>(addressSize);
    destination[1] = static_cast<std::uint8_t>(family);
    if (family == 2) {
        destination[4] = 127;
        destination[7] = 1;
    } else {
        destination[23] = 1;
    }
    Require(sceNetBind_nid_postfix(receiver, destination.data(), addressSize) == 0);
    std::uint32_t size = destination.size();
    Require(sceNetGetsockname(receiver, destination.data(), &size) == 0 && size == addressSize);
    Require(sceNetConnect(sender, destination.data(), addressSize) == 0);
    std::array<std::uint8_t, 28> source{};
    size = source.size();
    Require(sceNetGetsockname(sender, source.data(), &size) == 0 && size == addressSize);
    const char payload[] = "oversized name";
    char received[sizeof(payload)]{};
    NetIovec vectors[]{{received, sizeof(received)}};
    NetMsghdr message{name, 64, vectors, 1, nullptr, 0, -1};
    Require(sceNetSend(sender, payload, sizeof(payload), 0) == sizeof(payload));
    Require(sceNetRecvmsg(receiver, &message, 0) == static_cast<std::int64_t>(sizeof(payload)));
    Require(message.name_length == addressSize && message.flags == 0 && message.control_length == 0);
    Require(std::memcmp(received, payload, sizeof(payload)) == 0);
    Require(std::memcmp(name, source.data(), addressSize) == 0);
    Require(std::all_of(name - 8, name, [](std::uint8_t byte) { return byte == 0xa5; }));
    Require(std::all_of(name + addressSize, name + addressSize + 8, [](std::uint8_t byte) { return byte == 0xa5; }));
    Require(sceKernelMprotect(boundary, page, 3) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(physical, page * 2) == 0);
    Require(sceNetSocketClose(sender) == 0 && sceNetSocketClose(receiver) == 0);
}

static void CheckRecvmsgHugeNameCapacity(int family) {
    if (family == 28 && (ipv6Unavailable || HostIpv6LoopbackUnavailable())) return;
    constexpr std::size_t page = 0x4000;
    constexpr std::uint32_t requested = 4096;
    const std::uint32_t addressSize = family == 2 ? 16 : 28;
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &physical) == 0);
    void* mapping = nullptr;
    Require(sceKernelMapDirectMemory(&mapping, page * 2, 3, 0, physical, 0) == 0);
    auto* boundary = static_cast<std::uint8_t*>(mapping) + page;
    Require(sceKernelMprotect(boundary, page, 0) == 0);
    auto* name = boundary - requested;
    std::memset(name, 0xa5, requested);
    const int receiver = sceNetSocket("recvmsg-huge-name-receiver", family, 2, 17);
    const int sender = sceNetSocket("recvmsg-huge-name-sender", family, 2, 17);
    Require(receiver >= 0 && sender >= 0);
    std::array<std::uint8_t, 28> destination{};
    destination[0] = static_cast<std::uint8_t>(addressSize);
    destination[1] = static_cast<std::uint8_t>(family);
    if (family == 2) {
        destination[4] = 127;
        destination[7] = 1;
    } else {
        destination[23] = 1;
    }
    Require(sceNetBind_nid_postfix(receiver, destination.data(), addressSize) == 0);
    std::uint32_t size = destination.size();
    Require(sceNetGetsockname(receiver, destination.data(), &size) == 0 && size == addressSize);
    Require(sceNetConnect(sender, destination.data(), addressSize) == 0);
    std::array<std::uint8_t, 28> source{};
    size = source.size();
    Require(sceNetGetsockname(sender, source.data(), &size) == 0 && size == addressSize);
    const char payload[] = "huge name";
    char received[sizeof(payload)]{};
    NetIovec vectors[]{{received, sizeof(received)}};
    NetMsghdr message{name, requested, vectors, 1, nullptr, 0, -1};
    Require(sceNetSend(sender, payload, sizeof(payload), 0) == sizeof(payload));
    Require(sceNetRecvmsg(receiver, &message, 0) == static_cast<std::int64_t>(sizeof(payload)));
    Require(message.name_length == addressSize && message.flags == 0 && message.control_length == 0);
    Require(std::memcmp(received, payload, sizeof(payload)) == 0);
    Require(std::memcmp(name, source.data(), addressSize) == 0);
    Require(std::all_of(name + addressSize, name + requested, [](std::uint8_t byte) { return byte == 0xa5; }));
    Require(sceKernelMprotect(boundary, page, 3) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(physical, page * 2) == 0);
    Require(sceNetSocketClose(sender) == 0 && sceNetSocketClose(receiver) == 0);
}

static bool CheckRecvmsgControlMessages(int family) {
    if (family == 28 && (ipv6Unavailable || HostIpv6LoopbackUnavailable())) return false;
    constexpr int SolSocket = 0xffff;
    constexpr int SoTimestamp = 0x400;
    constexpr int SoBintime = 0x2000;
    constexpr int MsgCtrunc = 0x20;
    constexpr int MsgPeek = 2;
    constexpr int MsgWaitAll = 0x40;
    const std::uint32_t addressSize = family == 2 ? 16u : 28u;
    const int receiver = sceNetSocket("recvmsg-control-receiver", family, 2, 17);
    const int sender = sceNetSocket("recvmsg-control-sender", family, 2, 17);
    Require(receiver >= 0 && sender >= 0);
    std::array<std::uint8_t, 28> destination{};
    destination[0] = static_cast<std::uint8_t>(addressSize);
    destination[1] = static_cast<std::uint8_t>(family);
    if (family == 2) {
        destination[4] = 127;
        destination[7] = 1;
    } else {
        destination[23] = 1;
    }
    Require(sceNetBind_nid_postfix(receiver, destination.data(), addressSize) == 0);
    std::uint32_t size = destination.size();
    Require(sceNetGetsockname(receiver, destination.data(), &size) == 0 && size == addressSize);
    Require(sceNetConnect(sender, destination.data(), addressSize) == 0);
    const char payload[] = "stamped";
    char received[sizeof(payload)]{};
    NetIovec vectors[]{{received, sizeof(received)}};
    for (const int options : {0, SoTimestamp, SoBintime, SoTimestamp | SoBintime}) {
        for (const int option : {SoTimestamp, SoBintime}) {
            const int enabled = (options & option) != 0 ? 1 : 0;
            Require(sceNetSetsockopt(receiver, SolSocket, option, &enabled, sizeof(enabled)) == 0);
        }
        const bool binary = family == 2 && (options & SoBintime) != 0;
        const bool micro = (options & SoTimestamp) != 0;
        const std::uint32_t expected = (binary ? 32u : 0u) + (micro ? 32u : 0u);
        for (const std::uint32_t capacity : {0u, 8u, 16u, 40u, 64u, 80u}) {
            Require(sceNetSend(sender, payload, sizeof(payload), 0) == sizeof(payload));
            std::array<std::uint8_t, 80> control{};
            control.fill(0xa5);
            std::memset(received, 0, sizeof(received));
            NetMsghdr message{nullptr, 0, vectors, 1, control.data(), capacity, -1};
            KernelTimespec before{};
            Require(clock_gettime_nid_postfix(0, &before) == 0);
            Require(sceNetRecvmsg(receiver, &message, 0) == static_cast<std::int64_t>(sizeof(payload)));
            KernelTimespec after{};
            Require(clock_gettime_nid_postfix(0, &after) == 0);
            Require(std::memcmp(received, payload, sizeof(payload)) == 0);
            const std::uint32_t copied = std::min(capacity, expected);
            Require(message.control_length == copied);
            Require(message.flags == (capacity < expected ? MsgCtrunc : 0));
            Require(std::all_of(control.begin() + copied, control.end(), [](std::uint8_t byte) { return byte == 0xa5; }));
            constexpr std::uint64_t BintimeFractionPerNanosecond = 18446744073ull;
            std::uint32_t at = 0;
            for (const int type : {4, 2}) {
                if ((type == 4 && !binary) || (type == 2 && !micro)) continue;
                if (at >= copied) break;
                const std::uint32_t record = std::min(copied - at, std::uint32_t{32});
                if (record >= 4) {
                    std::uint32_t length = 0;
                    std::memcpy(&length, control.data() + at, sizeof(length));
                    Require(length == 32);
                }
                if (record >= 8) {
                    int level = 0;
                    std::memcpy(&level, control.data() + at + 4, sizeof(level));
                    Require(level == SolSocket);
                }
                if (record >= 12) {
                    int kind = 0;
                    std::memcpy(&kind, control.data() + at + 8, sizeof(kind));
                    Require(kind == type);
                }
                if (record >= 16) {
                    Require(std::all_of(control.begin() + at + 12, control.begin() + at + 16,
                        [](std::uint8_t byte) { return byte == 0; }));
                }
                if (record >= 24) {
                    std::int64_t seconds = 0;
                    std::memcpy(&seconds, control.data() + at + 16, sizeof(seconds));
                    Require(seconds >= before.tv_sec && seconds <= after.tv_sec);
                    if (record >= 32) {
                        std::uint64_t fraction = 0;
                        std::memcpy(&fraction, control.data() + at + 24, sizeof(fraction));
                        if (type == 4) {
                            const auto beforeFraction = static_cast<std::uint64_t>(before.tv_nsec) * BintimeFractionPerNanosecond;
                            const auto afterFraction = static_cast<std::uint64_t>(after.tv_nsec) * BintimeFractionPerNanosecond;
                            Require(seconds > before.tv_sec || fraction >= beforeFraction);
                            Require(seconds < after.tv_sec || fraction <= afterFraction);
                        } else {
                            Require(fraction < 1000000);
                            const auto beforeFraction = static_cast<std::uint64_t>(before.tv_nsec) / 1000;
                            const auto afterFraction = static_cast<std::uint64_t>(after.tv_nsec) / 1000;
                            Require(seconds > before.tv_sec || fraction >= beforeFraction);
                            Require(seconds < after.tv_sec || fraction <= afterFraction);
                        }
                    }
                }
                at += 32;
            }
        }
        Require(sceNetSend(sender, payload, sizeof(payload), 0) == sizeof(payload));
        std::memset(received, 0, sizeof(received));
        NetMsghdr nullControl{nullptr, 0, vectors, 1, nullptr, 80, -1};
        Require(sceNetRecvmsg(receiver, &nullControl, 0) == static_cast<std::int64_t>(sizeof(payload)));
        Require(nullControl.control_length == 0 && nullControl.flags == 0);
    }
    const int enabled = 1;
    const int disabled = 0;
    Require(sceNetSetsockopt(receiver, SolSocket, SoTimestamp, &enabled, sizeof(enabled)) == 0);
    Require(sceNetSetsockopt(receiver, SolSocket, SoBintime, &disabled, sizeof(disabled)) == 0);
    {
        std::array<std::uint8_t, 32> peekControl{};
        peekControl.fill(0xa5);
        std::memset(received, 0, sizeof(received));
        NetMsghdr peekMessage{nullptr, 0, vectors, 1, peekControl.data(), 32, -1};
        Require(sceNetSend(sender, payload, sizeof(payload), 0) == sizeof(payload));
        Require(sceNetRecvmsg(receiver, &peekMessage, MsgPeek) == static_cast<std::int64_t>(sizeof(payload)));
        Require(peekMessage.control_length == 32 && peekMessage.flags == MsgPeek);
        Require(std::memcmp(received, payload, sizeof(payload)) == 0);
        std::uint32_t length = 0;
        int level = 0;
        int kind = 0;
        std::memcpy(&length, peekControl.data(), sizeof(length));
        std::memcpy(&level, peekControl.data() + 4, sizeof(level));
        std::memcpy(&kind, peekControl.data() + 8, sizeof(kind));
        Require(length == 32 && level == SolSocket && kind == 2);
        std::memset(received, 0, sizeof(received));
        peekControl.fill(0);
        NetMsghdr realMessage{nullptr, 0, vectors, 1, peekControl.data(), 32, -1};
        Require(sceNetRecvmsg(receiver, &realMessage, 0) == static_cast<std::int64_t>(sizeof(payload)));
        Require(realMessage.control_length == 32 && realMessage.flags == 0);
        Require(std::memcmp(received, payload, sizeof(payload)) == 0);
    }
    {
        const int listener = sceNetSocket("recvmsg-control-listener", family, 1, 6);
        const int client = sceNetSocket("recvmsg-control-client", family, 1, 6);
        Require(listener >= 0 && client >= 0);
        std::array<std::uint8_t, 28> listenerAddress{};
        listenerAddress[0] = static_cast<std::uint8_t>(addressSize);
        listenerAddress[1] = static_cast<std::uint8_t>(family);
        if (family == 2) {
            listenerAddress[4] = 127;
            listenerAddress[7] = 1;
        } else {
            listenerAddress[23] = 1;
        }
        Require(sceNetBind_nid_postfix(listener, listenerAddress.data(), addressSize) == 0);
        std::uint32_t listenerSize = listenerAddress.size();
        Require(sceNetGetsockname(listener, listenerAddress.data(), &listenerSize) == 0 && listenerSize == addressSize);
        Require(sceNetListen(listener, 1) == 0 && sceNetConnect(client, listenerAddress.data(), addressSize) == 0);
        const int accepted = sceNetAccept(listener, nullptr, nullptr);
        Require(accepted >= 0);
        Require(sceNetSetsockopt(accepted, SolSocket, SoTimestamp, &enabled, sizeof(enabled)) == 0);
        Require(sceNetSetsockopt(accepted, SolSocket, SoBintime, &enabled, sizeof(enabled)) == 0);
        char streamPayload[sizeof(payload)]{};
        NetIovec streamVector{streamPayload, sizeof(streamPayload)};
        std::array<std::uint8_t, 64> streamControl{};
        streamControl.fill(0xa5);
        NetMsghdr streamMessage{nullptr, 0, &streamVector, 1, streamControl.data(), static_cast<std::uint32_t>(streamControl.size()), -1};
        Require(sceNetSend(client, payload, sizeof(payload), 0) == sizeof(payload));
        Require(sceNetRecvmsg(accepted, &streamMessage, MsgWaitAll) == static_cast<std::int64_t>(sizeof(payload)));
        Require(streamMessage.control_length == 0 && streamMessage.flags == MsgWaitAll);
        Require(std::all_of(streamControl.begin(), streamControl.end(), [](std::uint8_t byte) { return byte == 0xa5; }));
        Require(std::memcmp(streamPayload, payload, sizeof(payload)) == 0);
        for (const int descriptor : {accepted, client, listener}) Require(sceNetSocketClose(descriptor) == 0);
    }
    Require(sceNetSetsockopt(receiver, SolSocket, SoTimestamp, &enabled, sizeof(enabled)) == 0);
    Require(sceNetSetsockopt(receiver, SolSocket, SoBintime, &disabled, sizeof(disabled)) == 0);
    {
        constexpr std::size_t page = 0x4000;
        std::int64_t physical = 0;
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &physical) == 0);
        void* mapping = nullptr;
        Require(sceKernelMapDirectMemory(&mapping, page, 3, 0, physical, 0) == 0);
        auto* controlPage = static_cast<std::uint8_t*>(mapping) + 16;
        std::memset(controlPage, 0xa5, 32);
        Require(sceKernelMprotect(mapping, page, 1) == 0);
        NetMsghdr faultMessage{nullptr, 0, vectors, 1, controlPage, 32, -1};
        Require(sceNetSend(sender, payload, sizeof(payload), 0) == sizeof(payload));
        Require(Failed(sceNetRecvmsg(receiver, &faultMessage, 0), 14));
        Require(faultMessage.flags == -1 && faultMessage.control_length == 32 && faultMessage.name_length == 0);
        Require(std::all_of(controlPage, controlPage + 32, [](std::uint8_t byte) { return byte == 0xa5; }));
        Require(sceKernelMprotect(mapping, page, 3) == 0);
        std::array<std::uint8_t, 32> recovered{};
        recovered.fill(0);
        NetMsghdr recoveryMessage{nullptr, 0, vectors, 1, recovered.data(), 32, -1};
        Require(sceNetSend(sender, payload, sizeof(payload), 0) == sizeof(payload));
        Require(sceNetRecvmsg(receiver, &recoveryMessage, 0) == static_cast<std::int64_t>(sizeof(payload)));
        Require(recoveryMessage.control_length == 32 && recoveryMessage.flags == 0);
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), page) == 0);
        Require(sceKernelReleaseDirectMemory(physical, page) == 0);
    }
    Require(sceNetSocketClose(sender) == 0 && sceNetSocketClose(receiver) == 0);
    return true;
}

static void CheckStreamAddressLengths() {
    const int listener = sceNetSocket("length-listener", 2, 1, 6);
    Require(listener >= 0);
    std::array<std::uint8_t, 16> listening{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(listener, listening.data(), listening.size()) == 0 && sceNetListen(listener, 1) == 0);
    std::uint32_t size = listening.size();
    Require(sceNetGetsockname(listener, listening.data(), &size) == 0 && size == 16);
    const int client = sceNetSocket("length-client", 2, 1, 6);
    Require(client >= 0 && sceNetConnect(client, listening.data(), listening.size()) == 0);
    std::array<std::uint8_t, 16> clientAddress{};
    size = clientAddress.size();
    Require(sceNetGetsockname(client, clientAddress.data(), &size) == 0 && size == 16);
    std::array<std::uint8_t, 28> peer;
    peer.fill(0xa5);
    size = 1;
    Require(Failed(sceNetAccept(listener, peer.data(), reinterpret_cast<std::uint32_t*>(0x10)), 14));
    Require(Untouched(peer, 0));
    const int accepted = sceNetAccept(listener, peer.data(), &size);
    Require(accepted >= 0 && size == 1 && peer[0] == 16 && Untouched(peer, 1));
    for (const std::uint32_t capacity : {0u, 1u, 15u, 16u, 28u, UINT32_MAX}) {
        const auto copied = std::min(capacity, std::uint32_t{16});
        peer.fill(0xa5);
        size = capacity;
        Require(sceNetGetpeername(accepted, peer.data(), &size) == 0 && size == copied);
        Require(std::memcmp(peer.data(), clientAddress.data(), copied) == 0 && Untouched(peer, copied));
    }
    const char payload[] = "stream";
    Require(sceNetSend(client, payload, sizeof(payload), 0) == sizeof(payload));
    char received[sizeof(payload)]{};
    Require(Failed(sceNetRecvfrom(accepted, received, sizeof(received), 0, peer.data(),
                                 reinterpret_cast<std::uint32_t*>(0x10)), 14));
    size = peer.size();
    Require(sceNetRecvfrom(accepted, received, sizeof(received), 0, reinterpret_cast<void*>(0x10), &size) == sizeof(payload));
    Require(size == 0 && std::memcmp(received, payload, sizeof(payload)) == 0);
    const int second = sceNetSocket("fault-client", 2, 1, 6);
    Require(second >= 0 && sceNetConnect(second, listening.data(), listening.size()) == 0);
    const int count = sceNetGetSockInfo(-1, nullptr, 0, 0);
    size = peer.size();
    Require(Failed(sceNetAccept(listener, reinterpret_cast<void*>(0x10), &size), 14));
    Require(size == peer.size() && sceNetGetSockInfo(-1, nullptr, 0, 0) == count);
    for (const int descriptor : {second, accepted, client, listener}) Require(sceNetSocketClose(descriptor) == 0);
}

static void CheckExactAddressLengths() {
    for (const int family : {2, 28}) {
        if (family == 28 && ipv6Unavailable) continue;
        const std::uint32_t size = family == 2 ? 16 : 28;
        std::array<std::uint8_t, 64> address{};
        address[0] = static_cast<std::uint8_t>(size);
        address[1] = static_cast<std::uint8_t>(family);
        if (family == 2) {
            address[4] = 127;
            address[7] = 1;
        } else {
            address[23] = 1;
        }
        auto wrong = address;
        wrong[1] = static_cast<std::uint8_t>(family == 2 ? 28 : 2);
        for (const int type : {1, 2}) {
            const int socket = sceNetSocket("exact-length", family, type, 0);
            Require(socket >= 0);
            for (const std::uint32_t length : {2u, size - 1, size + 1, 32u, 64u}) {
                Require(Failed(sceNetBind_nid_postfix(socket, address.data(), length), 22));
                Require(Failed(sceNetConnect(socket, address.data(), length), 22));
                if (type == 2) Require(Failed(sceNetSendto(socket, "x", 1, 0, address.data(), length), 22));
            }
            Require(Failed(sceNetBind_nid_postfix(socket, wrong.data(), size), 47));
            Require(Failed(sceNetConnect(socket, wrong.data(), size), 47));
            if (type == 2) Require(Failed(sceNetSendto(socket, "x", 1, 0, wrong.data(), size), 47));
            Require(sceNetSocketClose(socket) == 0);
        }
    }
    const int dissolving = sceNetSocket("exact-length-unspec", 2, 2, 17);
    const int peer = sceNetSocket("exact-length-peer", 2, 2, 17);
    std::array<std::uint8_t, 16> peerAddress{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t peerSize = peerAddress.size();
    Require(dissolving >= 0 && peer >= 0 && sceNetBind_nid_postfix(peer, peerAddress.data(), peerAddress.size()) == 0);
    Require(sceNetGetsockname(peer, peerAddress.data(), &peerSize) == 0 && sceNetConnect(dissolving, peerAddress.data(), peerSize) == 0);
    const std::array<std::uint8_t, 2> unspecified{2, 0};
    Require(Failed(sceNetConnect(dissolving, unspecified.data(), unspecified.size()), 22));
    Require(sceNetSocketClose(dissolving) == 0 && sceNetSocketClose(peer) == 0);
    if (ipv6Unavailable) return;
    const int dual = sceNetSocket("exact-length-mapped", 28, 2, 17);
    const int off = 0;
    Require(dual >= 0 && sceNetSetsockopt(dual, 41, 27, &off, sizeof(off)) == 0);
    std::array<std::uint8_t, 32> mapped{28, 28};
    mapped[18] = 0xff;
    mapped[19] = 0xff;
    mapped[20] = 127;
    mapped[23] = 1;
    Require(Failed(sceNetSendto(dual, "x", 1, 0, mapped.data(), mapped.size()), 22));
    Require(sceNetBind_nid_postfix(dual, mapped.data(), mapped.size()) == 0);
    Require(sceNetSocketClose(dual) == 0);
}

static void CheckAddressTooLong() {
    for (const int family : {2, 28}) {
        if (family == 28 && ipv6Unavailable) continue;
        std::array<std::uint8_t, 256> address{};
        address[0] = family == 2 ? 16 : 28;
        address[1] = static_cast<std::uint8_t>(family);
        if (family == 2) {
            address[4] = 127;
            address[7] = 1;
        } else {
            address[23] = 1;
        }
        const int stream = sceNetSocket("long-stream", family, 1, 6);
        const int datagram = sceNetSocket("long-datagram", family, 2, 17);
        Require(stream >= 0 && datagram >= 0);
        Require(Failed(sceNetBind_nid_postfix(stream, address.data(), 256), 63));
        Require(Failed(sceNetConnect(stream, address.data(), 256), 63));
        Require(Failed(sceNetBind_nid_postfix(datagram, address.data(), UINT32_MAX), 63));
        Require(Failed(sceNetConnect(datagram, address.data(), 256), 63));
        Require(Failed(sceNetSendto(datagram, "x", 1, 0, address.data(), 256), 63));
        Require(Failed(sceNetSendto(datagram, "x", 1, 0, reinterpret_cast<const void*>(0x10), 256), 63));
        Require(sceNetSocketClose(stream) == 0 && sceNetSocketClose(datagram) == 0);
    }
}

static void CheckKernelSocketOption() {
    const int kernel = socket_nid_postfix(2, 1, 0);
    Require(kernel >= 0);
    const int size = 65536;
    Require(sceNetSetsockopt(kernel, 0xffff, 0x1001, &size, sizeof(size)) == 0);
    const int one = 1;
    Require(sceNetSetsockopt(kernel, 6, 1, &one, sizeof(one)) == 0);
    Require(close_nid_postfix(kernel) == 0);
    Require(Failed(sceNetSetsockopt(kernel, 0xffff, 0x1001, &size, sizeof(size)), 9));
}

static void CheckIpLevelOptions() {
    constexpr int IpTos = 3;
    constexpr int IpTtl = 4;
    constexpr int IpMulticastInterface = 9;
    constexpr int IpMulticastTtl = 10;
    constexpr int IpMulticastLoop = 11;
    constexpr int IpDropMembership = 13;
    const auto read = [](int socket, int option) {
        int value = -1;
        std::uint32_t size = sizeof(value);
        return sceNetGetsockopt(socket, 0, option, &value, &size) == 0 && size == sizeof(value) ? value : -1;
    };
    const int datagram = sceNetSocket("ip-options-udp", 2, 2, 17);
    const int listener = sceNetSocket("ip-options-listener", 2, 1, 6);
    const int client = sceNetSocket("ip-options-client", 2, 1, 6);
    Require(datagram >= 0 && listener >= 0 && client >= 0);
    Require(read(datagram, IpTtl) == 64 && read(datagram, IpTos) == 0 && read(datagram, IpMulticastTtl) == 1 && read(datagram, IpMulticastLoop) == 1);
    for (const auto& [option, value] : {std::pair{IpTtl, 32}, std::pair{IpTos, 0x10}, std::pair{IpMulticastTtl, 4}, std::pair{IpMulticastLoop, 0}}) {
        Require(sceNetSetsockopt(datagram, 0, option, &value, sizeof(value)) == 0 && read(datagram, option) == value);
    }
    std::uint8_t byte = 0xaa;
    std::uint32_t size = 1;
    Require(sceNetGetsockopt(datagram, 0, IpMulticastTtl, &byte, &size) == 0 && size == 1 && byte == 4);
    std::array<std::uint8_t, 4> interfaceAddress{0xaa, 0xaa, 0xaa, 0xaa};
    size = interfaceAddress.size();
    Require(sceNetGetsockopt(datagram, 0, IpMulticastInterface, interfaceAddress.data(), &size) == 0 && size == 4 &&
        interfaceAddress == std::array<std::uint8_t, 4>{});
    const int loopbackIndex = sceNetGetNameToIndex(0);
    Require(loopbackIndex > 0);
    std::array<std::uint8_t, 12> interfaceRequest{};
    std::memcpy(interfaceRequest.data() + 8, &loopbackIndex, sizeof(loopbackIndex));
    Require(sceNetSetsockopt(datagram, 0, IpMulticastInterface, interfaceRequest.data(), interfaceRequest.size()) == 0);
    std::array<std::uint8_t, 12> selectedInterface{};
    size = selectedInterface.size();
    Require(sceNetGetsockopt(datagram, 0, IpMulticastInterface, selectedInterface.data(), &size) == 0 && size == 12 &&
        std::memcmp(selectedInterface.data() + 8, &loopbackIndex, sizeof(loopbackIndex)) == 0);
    const int kernelDatagram = socket_nid_postfix(2, 2, 0);
    Require(kernelDatagram >= 0 && setsockopt_nid_postfix(kernelDatagram, 0, IpMulticastInterface, interfaceRequest.data(), interfaceRequest.size()) == 0);
    std::array<std::uint8_t, 12> kernelInterface{};
    size = kernelInterface.size();
    Require(getsockopt_nid_postfix(kernelDatagram, 0, IpMulticastInterface, kernelInterface.data(), &size) == 0 && size == 12 && kernelInterface == selectedInterface);
    Require(close_nid_postfix(kernelDatagram) == 0);
    const std::array<std::uint8_t, 8> neverJoined{224, 0, 0, 253, 0, 0, 0, 0};
    Require(Failed(sceNetSetsockopt(datagram, 0, IpDropMembership, neverJoined.data(), neverJoined.size()), 49));
    const int on = 1;
    Require(Failed(sceNetSetsockopt(listener, 0, IpMulticastTtl, &on, sizeof(on)), 45));
    Require(Failed(sceNetSetsockopt(datagram, 0, 0x7777, &on, sizeof(on)), 42));
    if (!ipv6Unavailable) {
        const int ipv6 = sceNetSocket("ip-options-ipv6", 28, 2, 17);
        Require(ipv6 >= 0 && Failed(sceNetSetsockopt(ipv6, 0, IpTtl, &on, sizeof(on)), 22) && sceNetSocketClose(ipv6) == 0);
    }
    const int inherited = 33;
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    size = address.size();
    Require(sceNetSetsockopt(listener, 0, IpTtl, &inherited, sizeof(inherited)) == 0);
    Require(sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 1) == 0);
    Require(sceNetGetsockname(listener, address.data(), &size) == 0 && sceNetConnect(client, address.data(), size) == 0);
    const int accepted = sceNetAccept(listener, nullptr, nullptr);
    Require(accepted >= 0 && read(accepted, IpTtl) == inherited && read(client, IpTtl) == 64);
    for (const int socket : {accepted, client, listener, datagram}) Require(sceNetSocketClose(socket) == 0);
}

static void CheckCallsOnKernelSockets() {
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    const int listener = socket_nid_postfix(2, 1, 0);
    const int client = socket_nid_postfix(2, 1, 0);
    Require(listener >= 0 && client >= 0);
    Require(sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 1) == 0);
    Require(sceNetGetsockname(listener, address.data(), &size) == 0 && size == address.size() && (address[2] | address[3]) != 0);
    Require(sceNetConnect(client, address.data(), address.size()) == 0);
    std::array<std::uint8_t, 16> from{};
    size = from.size();
    const int accepted = sceNetAccept(listener, from.data(), &size);
    Require(accepted >= 0 && size == from.size());
    std::array<std::uint8_t, 16> local{};
    Require(sceNetGetsockname(client, local.data(), &size) == 0 && local == from);
    Require(sceNetGetpeername(client, local.data(), &size) == 0 && local == address);
    Require(sceNetSend(client, "ab", 2, 0) == 2);
    char tail[] = "cd";
    NetIovec output{tail, 2};
    NetMsghdr sent{nullptr, 0, &output, 1, nullptr, 0, 0};
    Require(sceNetSendmsg(client, &sent, 0) == 2);
    char received[4]{};
    Require(sceNetRecv(accepted, received, 2, 0x40) == 2 && std::memcmp(received, "ab", 2) == 0);
    NetIovec input{received, 2};
    NetMsghdr message{nullptr, 0, &input, 1, nullptr, 0, 0};
    Require(sceNetRecvmsg(accepted, &message, 0x40) == 2 && std::memcmp(received, "cd", 2) == 0 && message.flags == 0);
    Require(Failed(sceNetRecv(accepted, received, 1, 0x80), 35));
    Require(sceNetShutdown(client, 1) == 0 && sceNetRecv(accepted, received, 1, 0) == 0);
    Require(Failed(sceNetSend(client, "x", 1, 0), 32));
    for (const int socket : {accepted, client, listener}) Require(sceNetSocketClose(socket) == 0);

    const int receiver = socket_nid_postfix(2, 2, 0);
    const int sender = socket_nid_postfix(2, 2, 0);
    address = {16, 2, 0, 0, 127, 0, 0, 1};
    size = address.size();
    Require(receiver >= 0 && sender >= 0 && sceNetBind_nid_postfix(receiver, address.data(), address.size()) == 0);
    Require(sceNetGetsockname(receiver, address.data(), &size) == 0);
    Require(sceNetSendto(sender, "data", 4, 0, address.data(), address.size()) == 4);
    size = from.size();
    Require(sceNetRecvfrom(receiver, received, sizeof(received), 0, from.data(), &size) == 4);
    Require(std::memcmp(received, "data", 4) == 0 && size == from.size() && from[1] == 2 && from[4] == 127);
    Require(sceNetSocketClose(sender) == 0 && sceNetSocketClose(receiver) == 0);
    Require(Failed(sceNetSend(sender, "x", 1, 0), 9) && Failed(sceNetRecv(receiver, received, 1, 0), 9));
    Require(Failed(sceNetBind_nid_postfix(receiver, address.data(), address.size()), 9) && Failed(sceNetShutdown(receiver, 1), 9));
}

static void CheckEpollKernelSocket() {
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    const int receiver = socket_nid_postfix(2, 2, 0);
    const int sender = socket_nid_postfix(2, 2, 0);
    const int unpolled = socket_nid_postfix(2, 2, 0);
    Require(receiver >= 0 && sender >= 0 && unpolled >= 0);
    Require(GuestSocketIsOpen_nid_no_patch(receiver) && GuestSocketIsOpen_nid_no_patch(sender));
    Require(bind_nid_postfix(receiver, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(receiver, address.data(), &size) == 0 && size == address.size());
    const int epoll = sceNetEpollCreate("epoll-kernel-socket", 0);
    Require(epoll >= 0);
    NetEpollEvent registration{};
    registration.events = 1;
    registration.data.u32 = 77;
    Require(sceNetEpollControl(epoll, 1, receiver, &registration) == 0);
    Require(Failed(sceNetEpollControl(epoll, 1, receiver, &registration), 48));
    NetEpollEvent ready{};
    Require(sceNetEpollWait(epoll, &ready, 1, 0) == 0);
    const char payload[] = "kernel";
    Require(sendto_nid_postfix(sender, payload, sizeof(payload), 0, address.data(), address.size()) == sizeof(payload));
    Require(sceNetEpollWait(epoll, &ready, 1, 1000000) == 1);
    Require(ready.events == 1 && ready.ident == static_cast<std::uint64_t>(receiver) && ready.data.u32 == 77);
    char received[sizeof(payload)]{};
    Require(recv_nid_postfix(receiver, received, sizeof(received), 0) == sizeof(payload));
    Require(sceNetEpollWait(epoll, &ready, 1, 0) == 0);
    registration.events = 2;
    registration.data.u32 = 78;
    Require(sceNetEpollControl(epoll, 2, receiver, &registration) == 0);
    Require(sceNetEpollWait(epoll, &ready, 1, 1000000) == 1);
    Require(ready.events == 2 && ready.ident == static_cast<std::uint64_t>(receiver) && ready.data.u32 == 78);
    Require(sceNetEpollControl(epoll, 3, receiver, nullptr) == 0);
    Require(Failed(sceNetEpollControl(epoll, 3, receiver, nullptr), 2));
    Require(Failed(sceNetEpollControl(epoll, 2, receiver, &registration), 2));
    Require(sceNetEpollWait(epoll, &ready, 1, 0) == 0);

    Require(sceNetEpollControl(epoll, 1, sender, &registration) == 0);
    Require(sceNetEpollControl(epoll, 1, unpolled, &registration) == 0);
    Require(close_nid_postfix(sender) == 0);
    Require(sceKernelClose(unpolled) == 0);
    Require(sceNetEpollWait(epoll, &ready, 1, 1000) == 0);
    Require(sceNetEpollWait(epoll, &ready, 1, 0) == 0);
    Require(Failed(sceNetEpollControl(epoll, 3, sender, nullptr), 9));
    Require(Failed(sceNetEpollControl(epoll, 1, unpolled, &registration), 9));
    Require(Failed(sceNetEpollControl(epoll, 1, 0x7ffffff0, &registration), 9));
    const int stale = socket_nid_postfix(2, 2, 0);
    Require(stale >= 0);
    registration.events = 1;
    registration.data.u32 = 79;
    Require(sceNetEpollControl(epoll, 1, stale, &registration) == 0);
    Require(sceKernelClose(stale) == 0);
    std::vector<int> spare;
    int reused = -1;
    for (int attempt = 0; attempt < 64 && reused != stale; ++attempt) {
        reused = socket_nid_postfix(2, 2, 0);
        Require(reused >= 0);
        if (reused != stale) spare.push_back(reused);
    }
    Require(reused == stale);
    std::array<std::uint8_t, 16> reusedAddress{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(reused, reusedAddress.data(), reusedAddress.size()) == 0);
    size = reusedAddress.size();
    Require(getsockname_nid_postfix(reused, reusedAddress.data(), &size) == 0 && size == reusedAddress.size());
    const int reusedSender = socket_nid_postfix(2, 2, 0);
    Require(reusedSender >= 0);
    Require(sendto_nid_postfix(reusedSender, payload, sizeof(payload), 0, reusedAddress.data(), reusedAddress.size()) == sizeof(payload));
    Require(sceNetEpollWait(epoll, &ready, 1, 100000) == 0);
    registration.data.u32 = 80;
    Require(sceNetEpollControl(epoll, 1, reused, &registration) == 0);
    Require(sceNetEpollWait(epoll, &ready, 1, 1000000) == 1);
    Require(ready.events == 1 && ready.ident == static_cast<std::uint64_t>(reused) && ready.data.u32 == 80);
    Require(close_nid_postfix(reusedSender) == 0);
    Require(close_nid_postfix(reused) == 0);
    for (const int descriptor : spare) Require(close_nid_postfix(descriptor) == 0);
    Require(sceNetEpollDestroy(epoll) == 0);
    Require(close_nid_postfix(receiver) == 0);
}

static void CheckSendtoPortZero() {
    const char payload[] = "port zero";
    const std::array<std::uint8_t, 16> loopbackZero{16, 2, 0, 0, 127, 0, 0, 1};
    const std::array<std::uint8_t, 16> anyZero{16, 2, 0, 0, 0, 0, 0, 0};
    const int unbound = sceNetSocket("port-zero-unbound", 2, 2, 17);
    const int bound = sceNetSocket("port-zero-bound", 2, 2, 17);
    Require(unbound >= 0 && bound >= 0);
    Require(Failed(sceNetSendto(unbound, payload, sizeof(payload), 0, loopbackZero.data(), loopbackZero.size()), 49));
    Require(Failed(sceNetSendto(unbound, reinterpret_cast<const void*>(0x10), 1, 0, loopbackZero.data(), loopbackZero.size()), 14));
    std::array<std::uint8_t, 16> local{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(bound, local.data(), local.size()) == 0);
    Require(sceNetSendto(bound, payload, sizeof(payload), 0, loopbackZero.data(), loopbackZero.size()) == sizeof(payload));
    Require(Failed(sceNetSendto(bound, payload, sizeof(payload), 0, anyZero.data(), anyZero.size()), 49));
    for (const int descriptor : {unbound, bound}) Require(sceNetSocketClose(descriptor) == 0);
    if (ipv6Unavailable) return;
    std::array<std::uint8_t, 28> v6Zero{};
    v6Zero[0] = 28;
    v6Zero[1] = 28;
    v6Zero[23] = 1;
    std::array<std::uint8_t, 28> unknownScope{};
    unknownScope[0] = 28;
    unknownScope[1] = 28;
    unknownScope[8] = 0xfe;
    unknownScope[9] = 0x80;
    unknownScope[23] = 1;
    const std::uint32_t scope = 0x7ffffff0;
    std::memcpy(unknownScope.data() + 24, &scope, sizeof(scope));
    const int sender = sceNetSocket("port-zero-v6", 28, 2, 17);
    const int receiver = sceNetSocket("port-zero-v6-receiver", 28, 2, 17);
    Require(sender >= 0 && receiver >= 0);
    Require(Failed(sceNetSendto(sender, payload, sizeof(payload), 0, v6Zero.data(), v6Zero.size()), 49));
    Require(Failed(sceNetSendto(sender, payload, sizeof(payload), 0, unknownScope.data(), unknownScope.size()), 6));
    std::array<std::uint8_t, 28> peer = v6Zero;
    Require(sceNetBind_nid_postfix(receiver, peer.data(), peer.size()) == 0);
    std::uint32_t size = peer.size();
    Require(sceNetGetsockname(receiver, peer.data(), &size) == 0 && sceNetConnect(sender, peer.data(), size) == 0);
    Require(Failed(sceNetSendto(sender, payload, sizeof(payload), 0, v6Zero.data(), v6Zero.size()), 49));
    for (const int descriptor : {sender, receiver}) Require(sceNetSocketClose(descriptor) == 0);
}

static void CheckKeptSocketOptions() {
    const auto read = [](int socket, int option) {
        int value = -1;
        std::uint32_t size = sizeof(value);
        Require(sceNetGetsockopt(socket, 0xffff, option, &value, &size) == 0 && size == sizeof(value));
        return value;
    };
    const auto write = [](int socket, int option, int value) { return sceNetSetsockopt(socket, 0xffff, option, &value, sizeof(value)); };
    const std::array<int, 5> flags{0x1, 0x40, 0x400, 0x800, 0x2000};
    for (const int type : {1, 2}) {
        const int socket = sceNetSocket("kept-options", 2, type, type == 1 ? 6 : 17);
        Require(socket >= 0);
        for (const int option : flags) {
            Require(read(socket, option) == 0);
            Require(write(socket, option, 7) == 0 && read(socket, option) == option);
            for (const int other : flags) Require(other == option || read(socket, other) == 0);
            const int seven = 7;
            Require(Failed(sceNetSetsockopt(socket, 0xffff, option, &seven, sizeof(seven) - 1), 22));
            Require(Failed(sceNetSetsockopt(socket, 0xffff, option, nullptr, sizeof(seven)), 14));
            int value = 0x5a5a5a5a;
            std::uint32_t size = 2;
            Require(sceNetGetsockopt(socket, 0xffff, option, &value, &size) == 0 && size == 2 && value == (0x5a5a0000 | option));
            Require(write(socket, option, 0) == 0 && read(socket, option) == 0);
        }
        for (const int option : {0x4000, 0x8000}) {
            int value = 0;
            std::uint32_t size = sizeof(value);
            Require(write(socket, option, 1) == 0 && Failed(sceNetGetsockopt(socket, 0xffff, option, &value, &size), 42));
        }
        Require(read(socket, 0x1003) == 2048 && read(socket, 0x1004) == 1);
        Require(Failed(write(socket, 0x1003, 0), 22) && Failed(write(socket, 0x1004, -1), 22));
        Require(write(socket, 0x1003, 1000000) == 0 && read(socket, 0x1003) == read(socket, 0x1001));
        Require(write(socket, 0x1004, 1000000) == 0 && read(socket, 0x1004) == read(socket, 0x1002));
        Require(write(socket, 0x1001, 4096) == 0 && read(socket, 0x1001) == 4096 && read(socket, 0x1003) == 4096);
        Require(write(socket, 0x1002, 8192) == 0 && read(socket, 0x1002) == 8192 && read(socket, 0x1004) == 8192);
        Require(write(socket, 0x1001, 16384) == 0 && read(socket, 0x1003) == 4096);
        Require(setsockopt_nid_postfix(socket, 0xffff, 0x800, &type, sizeof(type)) == 0 && read(socket, 0x800) == 0x800);
        Require(sceNetSocketClose(socket) == 0);
    }
    const int listener = sceNetSocket("kept-listener", 2, 1, 6);
    const int client = sceNetSocket("kept-client", 2, 1, 6);
    Require(listener >= 0 && client >= 0);
    for (const int option : {0x1, 0x400, 0x800}) Require(write(listener, option, 1) == 0);
    Require(write(listener, 0x1001, 20000) == 0 && write(listener, 0x1002, 30000) == 0);
    Require(write(listener, 0x1003, 1234) == 0 && write(listener, 0x1004, 56) == 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    Require(sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 1) == 0);
    Require(sceNetGetsockname(listener, address.data(), &size) == 0 && sceNetConnect(client, address.data(), size) == 0);
    const int accepted = sceNetAccept(listener, nullptr, nullptr);
    Require(accepted >= 0);
    for (const int option : flags) Require(read(accepted, option) == (option == 0x1 || option == 0x400 || option == 0x800 ? option : 0));
    Require(read(accepted, 0x1001) == 20000 && read(accepted, 0x1002) == 30000);
    Require(read(accepted, 0x1003) == 1234 && read(accepted, 0x1004) == 56 && read(client, 0x1003) == 2048 && read(client, 0x1) == 0);
    for (const int descriptor : {accepted, client, listener}) Require(sceNetSocketClose(descriptor) == 0);
}

static void CheckBufferSizes() {
    const int socket = sceNetSocket("buffer-sizes", 2, 2, 17);
    Require(socket >= 0);
    for (const int option : {0x1001, 0x1002}) {
        int value = -1;
        std::uint32_t size = sizeof(value);
        Require(sceNetGetsockopt(socket, 0xffff, option, &value, &size) == 0 && size == sizeof(value) && value > 0);
    }
    for (const auto [option, requested] : {std::array{0x1001, 32768}, std::array{0x1002, 65536}}) {
        Require(sceNetSetsockopt(socket, 0xffff, option, &requested, sizeof(requested)) == 0);
        int value = -1;
        std::uint32_t size = sizeof(value);
        Require(sceNetGetsockopt(socket, 0xffff, option, &value, &size) == 0 && size == sizeof(value) && value == requested);
    }
    Require(sceNetSocketClose(socket) == 0);
}

static void CheckReceiveAfterShutdown() {
    for (const int how : {0, 2, -1}) {
        const int listener = sceNetSocket("shut-listener", 2, 1, 6);
        const int client = sceNetSocket("shut-client", 2, 1, 6);
        const int sender = sceNetSocket("shut-sender", 2, 2, 17);
        const int receiver = sceNetSocket("shut-receiver", 2, 2, 17);
        Require(listener >= 0 && client >= 0 && sender >= 0 && receiver >= 0);
        std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
        std::uint32_t size = address.size();
        Require(sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 1) == 0);
        Require(sceNetGetsockname(listener, address.data(), &size) == 0);
        Require(sceNetConnect(client, address.data(), size) == 0);
        const int accepted = sceNetAccept(listener, nullptr, nullptr);
        Require(accepted >= 0);
        std::array<std::uint8_t, 16> peer{16, 2, 0, 0, 127, 0, 0, 1};
        size = peer.size();
        Require(sceNetBind_nid_postfix(sender, peer.data(), peer.size()) == 0 && sceNetGetsockname(sender, peer.data(), &size) == 0);
        Require(sceNetConnect(receiver, peer.data(), size) == 0);
        for (const int socket : {accepted, receiver}) {
            char buffer[4]{};
            if (how < 0) {
                Require(sceNetSocketAbort(socket, 0) == 0);
#ifdef _WIN32
                Require(sceNetRecv(socket, buffer, sizeof(buffer), 0) < 0);
#endif
                continue;
            }
            Require(sceNetShutdown(socket, how) == 0);
            std::array<std::uint8_t, 16> source{};
            source.fill(0xaa);
            std::uint32_t sourceSize = source.size();
            NetIovec vector{buffer, sizeof(buffer)};
            NetMsghdr message{source.data(), static_cast<std::uint32_t>(source.size()), &vector, 1, nullptr, 0, -1};
            Require(sceNetRecv(socket, buffer, sizeof(buffer), 0) == 0);
            Require(sceNetRecvfrom(socket, buffer, sizeof(buffer), 0, source.data(), &sourceSize) == 0 && sourceSize == 0);
            Require(sceNetRecvmsg(socket, &message, 0) == 0 && message.name_length == 0 && message.flags == 0);
        }
        for (const int socket : {receiver, sender, accepted, client, listener}) Require(sceNetSocketClose(socket) == 0);
    }
}

static void CheckOnesBroadcast() {
    const auto read = [](int socket) {
        int value = -1;
        std::uint32_t size = sizeof(value);
        Require(sceNetGetsockopt(socket, 0xffff, 0x10000, &value, &size) == 0 && size == sizeof(value));
        return value;
    };
    const int socket = sceNetSocket("ones-broadcast", 2, 2, 17);
    const int other = sceNetSocket("ones-broadcast-other", 2, 2, 17);
    Require(socket >= 0 && other >= 0);
    Require(read(socket) == 0);
    for (const int requested : {1, 0, 7}) {
        Require(sceNetSetsockopt(socket, 0xffff, 0x10000, &requested, sizeof(requested)) == 0);
        Require(read(socket) == (requested != 0 ? 0x10000 : 0));
    }
    Require(read(other) == 0);
    const std::uint8_t truncated = 1;
    Require(Failed(sceNetSetsockopt(socket, 0xffff, 0x10000, &truncated, sizeof(truncated)), 22));
    Require(read(socket) == 0x10000);
    for (const int descriptor : {socket, other}) Require(sceNetSocketClose(descriptor) == 0);
}

static void CheckUnspecifiedIpv6() {
    std::array<std::uint8_t, 16> unspecified{};
    Require(sceNetInetPton(28, "::", unspecified.data()) == 1);
    Require(std::memcmp(sce_net_in6addr_any, unspecified.data(), unspecified.size()) == 0);
    char text[4] = {'x', 'x', 'x', 'x'};
    Require(sceNetInetNtop(28, sce_net_in6addr_any, text, 3) == text);
    Require(std::strcmp(text, "::") == 0 && text[3] == 'x');

    const int receiver = sceNetSocket("ipv6-any", 28, 2, 17);
    if (receiver < 0 && *sceNetErrnoLoc() == 47) {
        ipv6Unavailable = true;
        return;
    }
    const int sender = sceNetSocket("ipv6-loopback", 28, 2, 17);
    Require(receiver >= 0 && sender >= 0);
    std::array<std::uint8_t, 28> address{28, 28};
    std::memcpy(address.data() + 8, sce_net_in6addr_any, 16);
    Require(sceNetBind_nid_postfix(receiver, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    address.fill(0xa5);
    Require(sceNetGetsockname(receiver, address.data(), &size) == 0 && size == address.size());
    Require(address[0] == 28 && address[1] == 28 && (address[2] != 0 || address[3] != 0));
    Require(std::memcmp(address.data() + 8, unspecified.data(), unspecified.size()) == 0);
    Require(sceNetInetPton(28, "::1", address.data() + 8) == 1);

    const char payload[] = "IPv6 wildcard receive";
    const auto sent = sceNetSendto(sender, payload, sizeof(payload), 0, address.data(), address.size());
    if (sent < 0 && (*sceNetErrnoLoc() == 49 || *sceNetErrnoLoc() == 51 || *sceNetErrnoLoc() == 65) && HostIpv6LoopbackUnavailable()) {
        Require(sceNetSocketClose(sender) == 0);
        Require(sceNetSocketClose(receiver) == 0);
        ipv6Unavailable = true;
        return;
    }
    Require(sent == sizeof(payload));
    char received[sizeof(payload)]{};
    std::array<std::uint8_t, 28> peer{};
    size = peer.size();
    Require(sceNetRecvfrom(receiver, received, sizeof(received), 0, peer.data(), &size) == sizeof(received));
    Require(std::memcmp(received, payload, sizeof(payload)) == 0 && size == peer.size() && peer[1] == 28);
    Require(std::memcmp(peer.data() + 8, address.data() + 8, 16) == 0);
    address[0] = 0;
    Require(sceNetSendto(sender, payload, sizeof(payload), 0, address.data(), address.size()) == sizeof(payload));
    Require(sceNetRecvfrom(receiver, received, sizeof(received), 0, nullptr, nullptr) == sizeof(received));
    Require(std::memcmp(sce_net_in6addr_any, unspecified.data(), unspecified.size()) == 0);
    Require(sceNetSocketClose(sender) == 0);
    Require(sceNetSocketClose(receiver) == 0);
}

static void CheckAcceptedNonblocking(int family, bool nonblocking) {
    const auto addressSize = family == 2 ? 16u : 28u;
    std::array<std::uint8_t, 28> address{};
    address[0] = static_cast<std::uint8_t>(addressSize);
    address[1] = static_cast<std::uint8_t>(family);
    if (family == 2) { address[4] = 127; address[7] = 1; }
    else address[23] = 1;
    const int listener = sceNetSocket("accept-mode", family, 1, 6);
    Require(listener >= 0 && sceNetBind_nid_postfix(listener, address.data(), addressSize) == 0);
    Require(sceNetListen(listener, 1) == 0);
    const int mode = nonblocking ? 1 : 0;
    Require(sceNetSetsockopt(listener, 0xffff, 0x1200, &mode, sizeof(mode)) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(listener, address.data(), &size) == 0 && size == addressSize);
    const int client = sceNetSocket("accept-client", family, 1, 6);
    Require(client >= 0 && sceNetConnect(client, address.data(), addressSize) == 0);
    int accepted = -1;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    do {
        accepted = sceNetAccept(listener, nullptr, nullptr);
        if (accepted >= 0) break;
        Require(nonblocking && Failed(accepted, 35));
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::steady_clock::now() < deadline);
    Require(accepted >= 0);
    int inherited = -1;
    size = sizeof(inherited);
    Require(sceNetGetsockopt(accepted, 0xffff, 0x1200, &inherited, &size) == 0 && size == sizeof(inherited));
    const int status = fcntl_nid_postfix(accepted, 3);
    std::printf("Accepted IPv%d mode=%d SO_NBIO=%d F_GETFL=%d\n", family == 2 ? 4 : 6, mode, inherited, status);
    std::fflush(stdout);
    const int readback = nonblocking ? 0x100 : 0;
    Require(inherited == readback && status == (2 | (nonblocking ? 4 : 0)));
    const int changed = 1 - mode;
    Require(sceNetSetsockopt(listener, 0xffff, 0x1200, &changed, sizeof(changed)) == 0);
    size = sizeof(inherited);
    Require(sceNetGetsockopt(accepted, 0xffff, 0x1200, &inherited, &size) == 0 && inherited == readback);
    struct ReceiveResult { std::int64_t bytes; int error; char value; };
    auto receive = std::async(std::launch::async, [accepted] {
        char byte = '?';
        const auto received = sceNetRecv(accepted, &byte, sizeof(byte), 0);
        return ReceiveResult{received, *sceNetErrnoLoc(), byte};
    });
    const bool ready = receive.wait_for(nonblocking ? std::chrono::milliseconds(2000) : std::chrono::milliseconds(50)) == std::future_status::ready;
    const char payload = 'n';
    Require(sceNetSend(client, &payload, sizeof(payload), 0) == sizeof(payload));
    const auto received = receive.get();
    Require(ready == nonblocking);
    if (nonblocking) {
        Require(received.bytes == static_cast<int>(0x80410123) && received.error == 35 && received.value == '?');
        char byte = '?';
        std::int64_t count = -1;
        const auto arrival = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        do {
            count = sceNetRecv(accepted, &byte, sizeof(byte), 0);
            if (count >= 0) break;
            Require(Failed(count, 35));
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } while (std::chrono::steady_clock::now() < arrival);
        Require(count == sizeof(byte) && byte == payload);
    } else {
        Require(received.bytes == sizeof(payload) && received.value == payload);
    }
    for (const int descriptor : {accepted, client, listener}) Require(sceNetSocketClose(descriptor) == 0);
}

static void CheckIpv6SocketsAreIpv6Only() {
    const int inet = sceNetSocket("ipv4-any", 2, 2, 17);
    Require(inet >= 0);
    std::array<std::uint8_t, 16> any{16, 2};
    Require(sceNetBind_nid_postfix(inet, any.data(), any.size()) == 0);
    std::uint32_t size = any.size();
    Require(sceNetGetsockname(inet, any.data(), &size) == 0 && size == any.size());
    const int inet6 = sceNetSocket("ipv6-any-same-port", 28, 2, 17);
    Require(inet6 >= 0);
    std::array<std::uint8_t, 28> any6{28, 28, any[2], any[3]};
    if (sceNetBind_nid_postfix(inet6, any6.data(), any6.size()) != 0) {
        std::fprintf(stderr, "sceNetBind of [::]:%d failed with errno %d while an IPv4 socket holds 0.0.0.0:%d\n",
            (any[2] << 8) | any[3], *sceNetErrnoLoc(), (any[2] << 8) | any[3]);
        std::abort();
    }
    Require(sceNetSocketClose(inet6) == 0);
    Require(sceNetSocketClose(inet) == 0);
}

static void CheckConnectUnspecified() {
    for (const int family : {2, 28}) {
        if (family == 28 && ipv6Unavailable) continue;
#ifdef __APPLE__
        if (family == 2) continue;
#endif
        const std::uint32_t addressSize = family == 2 ? 16 : 28;
        std::array<std::uint8_t, 28> loopback{};
        loopback[0] = static_cast<std::uint8_t>(addressSize);
        loopback[1] = static_cast<std::uint8_t>(family);
        if (family == 2) {
            loopback[4] = 127;
            loopback[7] = 1;
        } else {
            loopback[23] = 1;
        }
        const int listener = sceNetSocket("unspecified-listener", family, 1, 6);
        Require(listener >= 0 && sceNetBind_nid_postfix(listener, loopback.data(), addressSize) == 0 && sceNetListen(listener, 4) == 0);
        std::uint32_t size = loopback.size();
        Require(sceNetGetsockname(listener, loopback.data(), &size) == 0 && size == addressSize);
        std::array<std::uint8_t, 28> unspecified{};
        std::memcpy(unspecified.data(), loopback.data(), 4);
        const int client = sceNetSocket("unspecified-client", family, 1, 6);
        Require(client >= 0);
        const int connected = sceNetConnect(client, unspecified.data(), addressSize);
        std::array<std::uint8_t, 28> peer{};
        size = peer.size();
        const bool reachedLoopback = connected == 0 && sceNetGetpeername(client, peer.data(), &size) == 0 && size == addressSize &&
            std::memcmp(peer.data(), loopback.data(), family == 2 ? 8 : 24) == 0;
        const int accepted = connected == 0 ? sceNetAccept(listener, nullptr, nullptr) : -1;
        for (const int descriptor : {accepted, client, listener}) {
            if (descriptor >= 0) Require(sceNetSocketClose(descriptor) == 0);
        }
        Require(reachedLoopback && accepted >= 0);
    }
#ifdef _WIN32
    const int receiver = sceNetSocket("unspecified-receiver", 2, 2, 17);
    const int sender = sceNetSocket("unspecified-sender", 2, 2, 17);
    Require(receiver >= 0 && sender >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(receiver, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(receiver, address.data(), &size) == 0);
    std::array<std::uint8_t, 16> unspecified{16, 2, address[2], address[3], 0, 0, 0, 0};
    const char payload[] = "unspecified";
    char received[sizeof(payload)]{};
    const auto sent = sceNetSendto(sender, payload, sizeof(payload), 0, unspecified.data(), unspecified.size());
    const auto got = sent == sizeof(payload) ? sceNetRecvfrom(receiver, received, sizeof(received), 0, nullptr, nullptr) : -1;
    for (const int descriptor : {sender, receiver}) Require(sceNetSocketClose(descriptor) == 0);
    Require(sent == sizeof(payload) && got == sizeof(payload) && std::memcmp(received, payload, sizeof(payload)) == 0);
#endif
}

static void CheckSocketError() {
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    const int listener = sceNetSocket(nullptr, 2, 1, 6);
    Require(listener >= 0 && sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 1) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(listener, address.data(), &size) == 0 && size == address.size());
    const int connected = sceNetSocket(nullptr, 2, 1, 6);
    Require(connected >= 0 && sceNetConnect(connected, address.data(), address.size()) == 0);
    int error = -1;
    size = sizeof(error);
    Require(sceNetGetsockopt(connected, 0xffff, 0x1007, &error, &size) == 0 && size == sizeof(error) && error == 0);
    for (const int descriptor : {connected, listener}) Require(sceNetSocketClose(descriptor) == 0);

    const int refused = sceNetSocket(nullptr, 2, 1, 6);
    const int nonblocking = 1;
    Require(refused >= 0 && sceNetSetsockopt(refused, 0xffff, 0x1200, &nonblocking, sizeof(nonblocking)) == 0);
    const int started = sceNetConnect(refused, address.data(), address.size());
    Require(started == static_cast<int>(0x80410124) && *sceNetErrnoLoc() == 36);
    error = 0;
    for (int attempt = 0; attempt < 500 && error == 0; ++attempt) {
        size = sizeof(error);
        Require(sceNetGetsockopt(refused, 0xffff, 0x1007, &error, &size) == 0 && size == sizeof(error));
        if (error == 0) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    Require(error == 61);
    size = sizeof(error);
    Require(sceNetGetsockopt(refused, 0xffff, 0x1007, &error, &size) == 0 && error == 0);
    Require(sceNetSocketClose(refused) == 0);
}

static void CheckCloseKernelSocket() {
    const int kernel = socket_nid_postfix(2, 1, 0);
    Require(kernel >= 0 && GuestSocketIsOpen_nid_no_patch(kernel));
    Require(sceNetSocketClose(kernel) == 0);
    Require(!GuestSocketIsOpen_nid_no_patch(kernel));
    Require(Failed(sceNetSocketClose(kernel), 9));
}

static void CheckListenConnected() {
    const int listener = sceNetSocket("listen-connected-listener", 2, 1, 6);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(listener >= 0 && sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 4) == 0);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(listener, address.data(), &size) == 0);
    const int client = sceNetSocket("listen-connected-client", 2, 1, 6);
    Require(client >= 0 && sceNetConnect(client, address.data(), address.size()) == 0);
    const int accepted = sceNetAccept(listener, nullptr, nullptr);
    Require(accepted >= 0);
    const bool clientRefused = Failed(sceNetListen(client, 4), 22);
    const bool acceptedRefused = Failed(sceNetListen(accepted, 4), 22);
    for (const int descriptor : {accepted, client, listener}) Require(sceNetSocketClose(descriptor) == 0);
    Require(clientRefused && acceptedRefused);
}

static void CheckKernelSocketGetOption() {
    const int kernel = socket_nid_postfix(2, 1, 0);
    Require(kernel >= 0);
    const int requested = 65536;
    Require(sceNetSetsockopt(kernel, 0xffff, 0x1001, &requested, sizeof(requested)) == 0);
    int value = 0;
    std::uint32_t size = sizeof(value);
    Require(sceNetGetsockopt(kernel, 0xffff, 0x1001, &value, &size) == 0 && size == sizeof(value) && value > 0);
    int expected = 0;
    std::uint32_t expectedSize = sizeof(expected);
    Require(getsockopt_nid_postfix(kernel, 0xffff, 0x1001, &expected, &expectedSize) == 0 && value == expected);
    value = 0x5a5a5a5a;
    size = 0x80000000u;
    Require(Failed(sceNetGetsockopt(kernel, 0xffff, 0x1001, &value, &size), 22) && size == 0x80000000u && value == 0x5a5a5a5a);
    const int one = 1;
    Require(sceNetSetsockopt(kernel, 6, 1, &one, sizeof(one)) == 0);
    value = 0;
    size = sizeof(value);
    Require(sceNetGetsockopt(kernel, 6, 1, &value, &size) == 0 && value != 0);
    Require(Failed(sceNetGetsockopt(kernel, 1234, 1, &value, &size), 22));
    Require(close_nid_postfix(kernel) == 0);
    Require(Failed(sceNetGetsockopt(kernel, 0xffff, 0x1001, &value, &size), 9));
}

static std::array<std::uint8_t, 0xa0> RequireSockInfo(int socket, int type, int flags, const std::array<std::uint8_t, 16>& local,
    const std::array<std::uint8_t, 16>& remote) {
    std::array<std::uint8_t, 0x140> records;
    records.fill(0xa5);
    Require(sceNetGetSockInfo(socket, records.data(), 2, 0) == 1);
    std::array<std::uint8_t, 0xa0> expected{};
    std::memcpy(expected.data() + 0x24, &socket, sizeof(socket));
    expected[0x28] = static_cast<std::uint8_t>(type);
    expected[0x2a] = 0x10;
    std::memcpy(expected.data() + 0x34, local.data() + 4, 4);
    std::memcpy(expected.data() + 0x38, remote.data() + 4, 4);
    std::memcpy(expected.data() + 0x3c, local.data() + 2, 2);
    std::memcpy(expected.data() + 0x3e, remote.data() + 2, 2);
    std::memcpy(expected.data() + 0x48, &flags, sizeof(flags));
    for (const auto [offset, option] : {std::array{0x64, 0x1002}, std::array{0x68, 0x1001}}) {
        int size = 0;
        std::uint32_t length = sizeof(size);
        Require(sceNetGetsockopt(socket, 0xffff, option, &size, &length) == 0 && size > 0);
        std::memcpy(expected.data() + offset, &size, sizeof(size));
    }
    Require(std::equal(expected.begin(), expected.end(), records.begin()));
    Require(std::all_of(records.begin() + 0xa0, records.end(), [](auto byte) { return byte == 0xa5; }));
    return expected;
}

static std::vector<int> RequireSockInfoList(int flags) {
    const int count = sceNetGetSockInfo(-1, nullptr, 0, flags);
    Require(count >= 0);
    std::vector<std::uint8_t> records(static_cast<std::size_t>(count + 1) * 0xa0, 0xa5);
    Require(sceNetGetSockInfo(-1, records.data(), count + 1, flags) == count);
    Require(std::all_of(records.end() - 0xa0, records.end(), [](auto byte) { return byte == 0xa5; }));
    std::vector<int> sockets;
    for (int index = 0; index < count; ++index) {
        const auto listed = records.begin() + index * 0xa0;
        int socket = 0;
        std::memcpy(&socket, &listed[0x24], sizeof(socket));
        Require(sockets.empty() || socket > sockets.back());
        alignas(NetSockInfo6) std::array<std::uint8_t, 0xa0> single;
        Require(sceNetGetSockInfo(socket, single.data(), 1, 0) == 1 && std::equal(single.begin(), single.end(), listed));
        sockets.push_back(socket);
    }
    const int one = std::min(count, 1);
    std::array<std::uint8_t, 0x140> first;
    first.fill(0xa5);
    Require(sceNetGetSockInfo(-1, first.data(), 1, flags) == one && std::equal(first.begin(), first.begin() + one * 0xa0, records.begin()));
    Require(std::all_of(first.begin() + one * 0xa0, first.end(), [](auto byte) { return byte == 0xa5; }));
    return sockets;
}

static void CheckSockInfo() {
    const auto earlier = RequireSockInfoList(0);
    const std::array<std::uint8_t, 16> unnamed{};
    const int datagram = sceNetSocket("sockinfo-datagram", 2, 2, 17);
    Require(datagram >= 0);
    RequireSockInfo(datagram, 2, 1, unnamed, unnamed);
    std::array<std::uint8_t, 16> datagramAddress{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(datagram, datagramAddress.data(), datagramAddress.size()) == 0);
    std::uint32_t size = datagramAddress.size();
    Require(sceNetGetsockname(datagram, datagramAddress.data(), &size) == 0 && size == 16);
    RequireSockInfo(datagram, 2, 1, datagramAddress, unnamed);
    const int listener = sceNetSocket("sockinfo-listener", 2, 1, 6);
    std::array<std::uint8_t, 16> listening{16, 2, 0, 0, 127, 0, 0, 1};
    Require(listener >= 0 && sceNetBind_nid_postfix(listener, listening.data(), listening.size()) == 0 && sceNetListen(listener, 1) == 0);
    size = listening.size();
    Require(sceNetGetsockname(listener, listening.data(), &size) == 0 && size == 16);
    RequireSockInfo(listener, 1, 1, listening, unnamed);
    const int client = sceNetSocket("sockinfo-client", 2, 1, 6);
    Require(client >= 0 && sceNetConnect(client, listening.data(), listening.size()) == 0);
    const int accepted = sceNetAccept(listener, nullptr, nullptr);
    Require(accepted >= 0);
    std::array<std::uint8_t, 16> clientAddress{};
    size = clientAddress.size();
    Require(sceNetGetsockname(client, clientAddress.data(), &size) == 0 && size == 16);
    RequireSockInfo(client, 1, 1, clientAddress, listening);
    RequireSockInfo(accepted, 1, 1, listening, clientAddress);
    const char queued[] = "queued";
    constexpr auto queuedLength = static_cast<std::int32_t>(sizeof(queued));
    Require(sceNetSend(client, queued, sizeof(queued), 0) == queuedLength);
    std::array<std::uint8_t, 0xa0> pending{};
    std::int32_t pendingLength = 0;
    for (int attempt = 0; attempt < 500 && pendingLength != queuedLength; ++attempt) {
        Require(sceNetGetSockInfo(accepted, pending.data(), 1, 0) == 1);
        std::memcpy(&pendingLength, pending.data() + 0x2c, sizeof(pendingLength));
        if (pendingLength != queuedLength) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    Require(pendingLength == queuedLength);
    char drained[sizeof(queued)] = {};
    Require(sceNetRecv(accepted, drained, sizeof(drained), 0) == queuedLength && std::memcmp(drained, queued, sizeof(queued)) == 0);
    RequireSockInfo(accepted, 1, 1, listening, clientAddress);
    Require(sceNetConnect(datagram, listening.data(), listening.size()) == 0);
    RequireSockInfo(datagram, 2, 1, datagramAddress, listening);
    const int nonblocking = 1;
    const std::array<int, 2> buffers{65536, 32768};
    Require(sceNetSetsockopt(datagram, 0xffff, 0x1200, &nonblocking, sizeof(nonblocking)) == 0);
    Require(sceNetSetsockopt(datagram, 0xffff, 0x1002, &buffers[0], sizeof(buffers[0])) == 0);
    Require(sceNetSetsockopt(datagram, 0xffff, 0x1001, &buffers[1], sizeof(buffers[1])) == 0);
    const auto configured = RequireSockInfo(datagram, 2, 0x200001, datagramAddress, listening);
    Require(std::memcmp(configured.data() + 0x64, buffers.data(), sizeof(buffers)) == 0);
    alignas(NetSockInfo6) std::array<std::uint8_t, 0xa0> record;
    record.fill(0xa5);
    Require(Failed(sceNetGetSockInfo(datagram, nullptr, 1, 0), 22));
    void* const badRecord = reinterpret_cast<void*>(0x10);
    Require(Failed(sceNetGetSockInfo(datagram, badRecord, 1, 0), 14));
    Require(Failed(sceNetGetSockInfo(-1, badRecord, 1, 0), 14));
    Require(sceNetGetSockInfo(datagram, record.data(), 0, 0) == 0);
    Require(Failed(sceNetGetSockInfo(-1, record.data(), 0, 0), 22));
    for (const int flags : {1, 0x41, 0x1000}) {
        Require(Failed(sceNetGetSockInfo(datagram, record.data(), 1, flags), 22));
        Require(Failed(sceNetGetSockInfo(-1, nullptr, 0, flags), 22));
    }
    const int inet6 = sceNetSocket("sockinfo-inet6", 28, 2, 17);
    Require(inet6 >= 0 ? Failed(sceNetGetSockInfo(inet6, record.data(), 1, 0), 47) : *sceNetErrnoLoc() == 47);
    Require(std::all_of(record.begin(), record.end(), [](auto byte) { return byte == 0xa5; }));
    const int kernel = socket_nid_postfix(2, 2, 0);
    std::array<std::uint8_t, 16> kernelAddress{16, 2, 0, 0, 127, 0, 0, 1};
    Require(kernel >= 0 && bind_nid_postfix(kernel, kernelAddress.data(), kernelAddress.size()) == 0);
    size = kernelAddress.size();
    Require(getsockname_nid_postfix(kernel, kernelAddress.data(), &size) == 0 && size == 16);
    std::array<std::uint8_t, 0xa0> kernelRecord;
    kernelRecord.fill(0xa5);
    Require(sceNetGetSockInfo(kernel, kernelRecord.data(), 1, 0) == 1);
    std::array<std::uint8_t, 0xa0> kernelExpected{};
    std::memcpy(kernelExpected.data() + 0x24, &kernel, sizeof(kernel));
    kernelExpected[0x28] = 2;
    kernelExpected[0x2a] = 0x10;
    std::memcpy(kernelExpected.data() + 0x34, kernelAddress.data() + 4, 4);
    std::memcpy(kernelExpected.data() + 0x3c, kernelAddress.data() + 2, 2);
    kernelExpected[0x48] = 1;
    std::memcpy(kernelExpected.data() + 0x64, kernelRecord.data() + 0x64, 8);
    Require(std::equal(kernelExpected.begin(), kernelExpected.end(), kernelRecord.begin()));
    std::int32_t kernelBuffers[2] = {};
    std::memcpy(kernelBuffers, kernelRecord.data() + 0x64, sizeof(kernelBuffers));
    Require(kernelBuffers[0] > 0 && kernelBuffers[1] > 0);
    std::vector<int> expected = earlier;
    expected.insert(expected.end(), {datagram, listener, client, accepted, kernel});
    std::sort(expected.begin(), expected.end());
    Require(RequireSockInfoList(0) == expected && RequireSockInfoList(0x40) == expected);
    Require(sceNetGetSockInfo(datagram, record.data(), 1, 0x40) == 1 && std::equal(configured.begin(), configured.end(), record.begin()));
    if (inet6 >= 0) Require(sceNetSocketClose(inet6) == 0);
    for (const int descriptor : {accepted, client, listener, datagram}) Require(sceNetSocketClose(descriptor) == 0);
    Require(Failed(sceNetGetSockInfo(datagram, record.data(), 1, 0), 9));
    Require(close_nid_postfix(kernel) == 0);
    Require(Failed(sceNetGetSockInfo(kernel, record.data(), 1, 0), 9));
    Require(RequireSockInfoList(0) == earlier);
}

static std::array<std::uint8_t, 0xa0> RequireSockInfo6(int socket, int type, bool ipv6, bool nonblock, const std::array<std::uint8_t, 28>& local,
    const std::array<std::uint8_t, 28>& remote, int requestFlags) {
    std::array<std::uint8_t, 0x140> records;
    records.fill(0xa5);
    Require(sceNetGetSockInfo6(socket, reinterpret_cast<NetSockInfo6*>(records.data()), 2, requestFlags) == 1);
    std::array<std::uint8_t, 0xa0> expected{};
    std::memcpy(expected.data() + 0x24, &socket, sizeof(socket));
    expected[0x28] = static_cast<std::uint8_t>(type);
    if (ipv6) {
        std::memcpy(expected.data() + 0x6c, local.data() + 8, 16);
        std::memcpy(expected.data() + 0x7c, remote.data() + 8, 16);
    } else {
        std::memcpy(expected.data() + 0x34, local.data() + 4, 4);
        std::memcpy(expected.data() + 0x38, remote.data() + 4, 4);
    }
    std::memcpy(expected.data() + 0x3c, local.data() + 2, 2);
    std::memcpy(expected.data() + 0x3e, remote.data() + 2, 2);
    const int flags = 1 | (nonblock ? 0x200000 : 0) | (ipv6 ? 0x400000 : 0);
    std::memcpy(expected.data() + 0x48, &flags, sizeof(flags));
    for (const auto [offset, option] : {std::array{0x64, 0x1002}, std::array{0x68, 0x1001}}) {
        int size = 0;
        std::uint32_t length = sizeof(size);
        Require(sceNetGetsockopt(socket, 0xffff, option, &size, &length) == 0 && size > 0);
        std::memcpy(expected.data() + offset, &size, sizeof(size));
    }
    Require(std::equal(expected.begin(), expected.end(), records.begin()));
    Require(std::all_of(records.begin() + 0xa0, records.end(), [](auto byte) { return byte == 0xa5; }));
    return expected;
}

static std::vector<int> RequireSockInfo6List(int flags) {
    const int count = sceNetGetSockInfo6(-1, nullptr, 0, flags);
    Require(count >= 0);
    std::vector<std::uint8_t> records(static_cast<std::size_t>(count + 1) * 0xa0, 0xa5);
    Require(sceNetGetSockInfo6(-1, reinterpret_cast<NetSockInfo6*>(records.data()), count + 1, flags) == count);
    Require(std::all_of(records.end() - 0xa0, records.end(), [](auto byte) { return byte == 0xa5; }));
    std::vector<std::uint8_t> unbounded(records.size(), 0xa5);
    Require(sceNetGetSockInfo6(-1, reinterpret_cast<NetSockInfo6*>(unbounded.data()), INT32_MAX, flags) == count && unbounded == records);
    std::vector<int> sockets;
    for (int index = 0; index < count; ++index) {
        const auto listed = records.begin() + index * 0xa0;
        int socket = 0;
        int status = 0;
        std::memcpy(&socket, &listed[0x24], sizeof(socket));
        std::memcpy(&status, &listed[0x48], sizeof(status));
        Require(sockets.empty() || socket > sockets.back());
        Require((flags & 0x1000) != 0 || (status & 0x400000) != 0);
        alignas(NetSockInfo6) std::array<std::uint8_t, 0xa0> single;
        Require(sceNetGetSockInfo6(socket, reinterpret_cast<NetSockInfo6*>(single.data()), 1, flags) == 1 && std::equal(single.begin(), single.end(), listed));
        sockets.push_back(socket);
    }
    for (const int limit : {1, 2}) {
        const int written = std::min(count, limit);
        std::vector<std::uint8_t> limited(records.size(), 0xa5);
        Require(sceNetGetSockInfo6(-1, reinterpret_cast<NetSockInfo6*>(limited.data()), limit, flags) == written);
        Require(std::equal(limited.begin(), limited.begin() + written * 0xa0, records.begin()));
        Require(std::all_of(limited.begin() + written * 0xa0, limited.end(), [](auto byte) { return byte == 0xa5; }));
    }
    return sockets;
}

static std::vector<int> WithSockets(std::vector<int> sockets, std::initializer_list<int> added) {
    sockets.insert(sockets.end(), added);
    std::sort(sockets.begin(), sockets.end());
    return sockets;
}

static void CheckSockInfo6() {
    const auto earlier = RequireSockInfo6List(0);
    const auto earlierAll = RequireSockInfo6List(0x1000);
    Require(RequireSockInfo6List(0x40) == earlier && RequireSockInfo6List(0x1040) == earlierAll);
    Require(std::includes(earlierAll.begin(), earlierAll.end(), earlier.begin(), earlier.end()));

    const std::array<std::uint8_t, 28> unnamed{};
    const int datagram = sceNetSocket("sockinfo6-inet", 2, 2, 17);
    Require(datagram >= 0);
    std::array<std::uint8_t, 28> inetAddress{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(datagram, inetAddress.data(), 16) == 0);
    std::uint32_t size = 16;
    Require(sceNetGetsockname(datagram, inetAddress.data(), &size) == 0 && size == 16);
    const int nonblocking = 1;
    Require(sceNetSetsockopt(datagram, 0xffff, 0x1200, &nonblocking, sizeof(nonblocking)) == 0);
    RequireSockInfo6(datagram, 2, false, true, inetAddress, unnamed, 0x1000);
    RequireSockInfo6(datagram, 2, false, true, inetAddress, unnamed, 0x1040);

    alignas(NetSockInfo6) std::array<std::uint8_t, 0xa0> record;
    record.fill(0xa5);
    const auto untouched = [&record] { return std::all_of(record.begin(), record.end(), [](auto byte) { return byte == 0xa5; }); };
    Require(Failed(sceNetGetSockInfo6(datagram, nullptr, 1, 0x1000), 22));
    auto* const badRecord = reinterpret_cast<NetSockInfo6*>(0x10);
    Require(Failed(sceNetGetSockInfo6(datagram, badRecord, 1, 0x1000), 14));
    Require(Failed(sceNetGetSockInfo6(-1, badRecord, 1, 0x1000), 14));
    Require(Failed(sceNetGetSockInfo6(datagram, reinterpret_cast<NetSockInfo6*>(record.data()), 0, 0x1000), 22));
    Require(Failed(sceNetGetSockInfo6(datagram, reinterpret_cast<NetSockInfo6*>(record.data()), -1, 0x1000), 22));
    Require(Failed(sceNetGetSockInfo6(-1, reinterpret_cast<NetSockInfo6*>(record.data()), 0, 0), 22));
    Require(Failed(sceNetGetSockInfo6(-1, reinterpret_cast<NetSockInfo6*>(record.data()), -5, 0x1000), 22));
    for (const int flags : {1, 0x41, 0x80, 0x1001, 0x2000, 0x400000, 0x1048}) {
        Require(Failed(sceNetGetSockInfo6(datagram, reinterpret_cast<NetSockInfo6*>(record.data()), 1, flags), 22));
        Require(Failed(sceNetGetSockInfo6(-1, nullptr, 0, flags), 22));
        Require(Failed(sceNetGetSockInfo6(-1, reinterpret_cast<NetSockInfo6*>(record.data()), 1, flags), 22));
    }
    Require(Failed(sceNetGetSockInfo6(datagram, reinterpret_cast<NetSockInfo6*>(record.data()), 1, 0), 47));
    Require(Failed(sceNetGetSockInfo6(datagram, reinterpret_cast<NetSockInfo6*>(record.data()), 1, 0x40), 47));
    Require(untouched());
    const int closed = sceNetSocket("sockinfo6-closed", 2, 2, 17);
    Require(closed >= 0 && sceNetSocketClose(closed) == 0);
    for (const int flags : {0, 0x40, 0x1000, 0x1040}) {
        Require(Failed(sceNetGetSockInfo6(closed, reinterpret_cast<NetSockInfo6*>(record.data()), 1, flags), 9));
        Require(Failed(sceNetGetSockInfo6(INT32_MAX, reinterpret_cast<NetSockInfo6*>(record.data()), 1, flags), 9));
    }
    Require(untouched());
    Require(RequireSockInfo6List(0) == earlier);
    Require(RequireSockInfo6List(0x1000) == WithSockets(earlierAll, {datagram}));

    const int kernel = socket_nid_postfix(2, 2, 0);
    std::array<std::uint8_t, 16> kernelAddress{16, 2, 0, 0, 127, 0, 0, 1};
    Require(kernel >= 0 && bind_nid_postfix(kernel, kernelAddress.data(), kernelAddress.size()) == 0);
    size = kernelAddress.size();
    Require(getsockname_nid_postfix(kernel, kernelAddress.data(), &size) == 0 && size == 16);
    Require(RequireSockInfo6List(0) == earlier);
    Require(RequireSockInfo6List(0x1000) == WithSockets(earlierAll, {datagram, kernel}));
    Require(RequireSockInfo6List(0x1040) == WithSockets(earlierAll, {datagram, kernel}));
    Require(Failed(sceNetGetSockInfo6(kernel, reinterpret_cast<NetSockInfo6*>(record.data()), 1, 0), 47));
    Require(sceNetGetSockInfo6(kernel, reinterpret_cast<NetSockInfo6*>(record.data()), 1, 0x1000) == 1);
    std::array<std::uint8_t, 0xa0> kernelExpected{};
    std::memcpy(kernelExpected.data() + 0x24, &kernel, sizeof(kernel));
    kernelExpected[0x28] = 2;
    std::memcpy(kernelExpected.data() + 0x34, kernelAddress.data() + 4, 4);
    std::memcpy(kernelExpected.data() + 0x3c, kernelAddress.data() + 2, 2);
    kernelExpected[0x48] = 1;
    std::int32_t kernelBuffers[2] = {};
    std::memcpy(kernelBuffers, record.data() + 0x64, sizeof(kernelBuffers));
    Require(kernelBuffers[0] > 0 && kernelBuffers[1] > 0);
    std::memcpy(kernelExpected.data() + 0x64, record.data() + 0x64, 8);
    Require(std::equal(kernelExpected.begin(), kernelExpected.end(), record.begin()));

    if (ipv6Unavailable) {
        Require(sceNetSocketClose(datagram) == 0);
        Require(Failed(sceNetGetSockInfo6(datagram, reinterpret_cast<NetSockInfo6*>(record.data()), 1, 0x1000), 9));
        Require(close_nid_postfix(kernel) == 0);
        Require(RequireSockInfo6List(0x1000) == earlierAll);
        return;
    }

    const int udp = sceNetSocket("sockinfo6-datagram", 28, 2, 17);
    Require(udp >= 0);
    RequireSockInfo6(udp, 2, true, false, unnamed, unnamed, 0);
    std::array<std::uint8_t, 28> udpAddress{28, 28};
    udpAddress[23] = 1;
    Require(sceNetBind_nid_postfix(udp, udpAddress.data(), udpAddress.size()) == 0);
    size = udpAddress.size();
    Require(sceNetGetsockname(udp, udpAddress.data(), &size) == 0 && size == udpAddress.size());
    Require(udpAddress[2] != 0 || udpAddress[3] != 0);
    RequireSockInfo6(udp, 2, true, false, udpAddress, unnamed, 0);
    RequireSockInfo6(udp, 2, true, false, udpAddress, unnamed, 0x40);
    RequireSockInfo6(udp, 2, true, false, udpAddress, unnamed, 0x1000);
    RequireSockInfo6(udp, 2, true, false, udpAddress, unnamed, 0x1040);

    const int listener = sceNetSocket("sockinfo6-listener", 28, 1, 6);
    std::array<std::uint8_t, 28> listening{28, 28};
    listening[23] = 1;
    Require(listener >= 0 && sceNetBind_nid_postfix(listener, listening.data(), listening.size()) == 0 && sceNetListen(listener, 1) == 0);
    size = listening.size();
    Require(sceNetGetsockname(listener, listening.data(), &size) == 0 && size == listening.size());
    RequireSockInfo6(listener, 1, true, false, listening, unnamed, 0);
    const int client = sceNetSocket("sockinfo6-client", 28, 1, 6);
    Require(client >= 0 && sceNetConnect(client, listening.data(), listening.size()) == 0);
    const int accepted = sceNetAccept(listener, nullptr, nullptr);
    Require(accepted >= 0);
    std::array<std::uint8_t, 28> clientAddress{};
    size = clientAddress.size();
    Require(sceNetGetsockname(client, clientAddress.data(), &size) == 0 && size == clientAddress.size());
    Require(clientAddress[2] != 0 || clientAddress[3] != 0);
    RequireSockInfo6(client, 1, true, false, clientAddress, listening, 0);
    RequireSockInfo6(accepted, 1, true, false, listening, clientAddress, 0);

    const int peer = sceNetSocket("sockinfo6-peer", 28, 2, 17);
    std::array<std::uint8_t, 28> peerAddress{28, 28};
    peerAddress[23] = 1;
    Require(peer >= 0 && sceNetBind_nid_postfix(peer, peerAddress.data(), peerAddress.size()) == 0);
    size = peerAddress.size();
    Require(sceNetGetsockname(peer, peerAddress.data(), &size) == 0 && size == peerAddress.size());
    Require(sceNetConnect(peer, udpAddress.data(), udpAddress.size()) == 0);
    RequireSockInfo6(peer, 2, true, false, peerAddress, udpAddress, 0);
    const std::array<int, 2> buffers{65536, 32768};
    Require(sceNetSetsockopt(peer, 0xffff, 0x1200, &nonblocking, sizeof(nonblocking)) == 0);
    Require(sceNetSetsockopt(peer, 0xffff, 0x1002, &buffers[0], sizeof(buffers[0])) == 0);
    Require(sceNetSetsockopt(peer, 0xffff, 0x1001, &buffers[1], sizeof(buffers[1])) == 0);
    const auto configured = RequireSockInfo6(peer, 2, true, true, peerAddress, udpAddress, 0);
    Require(std::memcmp(configured.data() + 0x64, buffers.data(), sizeof(buffers)) == 0);
    Require(std::all_of(configured.begin() + 0x34, configured.begin() + 0x3c, [](auto byte) { return byte == 0; }));
    Require(sceNetGetSockInfo6(peer, reinterpret_cast<NetSockInfo6*>(record.data()), 1, 0x1040) == 1 && std::equal(configured.begin(), configured.end(), record.begin()));

    Require(RequireSockInfo6List(0) == WithSockets(earlier, {udp, listener, client, accepted, peer}));
    Require(RequireSockInfo6List(0x40) == WithSockets(earlier, {udp, listener, client, accepted, peer}));
    Require(RequireSockInfo6List(0x1000) == WithSockets(earlierAll, {datagram, kernel, udp, listener, client, accepted, peer}));
    Require(Failed(sceNetGetSockInfo6(datagram, reinterpret_cast<NetSockInfo6*>(record.data()), 1, 0), 47));

    for (const int descriptor : {peer, accepted, client, listener, udp}) Require(sceNetSocketClose(descriptor) == 0);
    Require(Failed(sceNetGetSockInfo6(udp, reinterpret_cast<NetSockInfo6*>(record.data()), 1, 0), 9));
    Require(RequireSockInfo6List(0) == earlier);
    Require(sceNetSocketClose(datagram) == 0);
    Require(close_nid_postfix(kernel) == 0);
    Require(Failed(sceNetGetSockInfo6(kernel, reinterpret_cast<NetSockInfo6*>(record.data()), 1, 0x1000), 9));
    Require(RequireSockInfo6List(0x1000) == earlierAll);
}

static void CheckConnectPortZero() {
    for (const int family : {2, 28}) {
        if (family == 28 && ipv6Unavailable) continue;
        const std::uint32_t addressSize = family == 2 ? 16 : 28;
        std::array<std::uint8_t, 28> loopback{};
        loopback[0] = static_cast<std::uint8_t>(addressSize);
        loopback[1] = static_cast<std::uint8_t>(family);
        if (family == 2) {
            loopback[4] = 127;
            loopback[7] = 1;
        } else {
            loopback[23] = 1;
        }
        const std::array<std::uint8_t, 28> portZero = loopback;
        const int listener = sceNetSocket("port-zero-listener", family, 1, 6);
        if (listener < 0 && family == 28 && *sceNetErrnoLoc() == 47) continue;
        const int receiver = sceNetSocket("port-zero-receiver", family, 2, 17);
        Require(listener >= 0 && receiver >= 0);
        if (sceNetBind_nid_postfix(listener, loopback.data(), addressSize) != 0) {
            Require(family == 28);
            for (const int descriptor : {listener, receiver}) Require(sceNetSocketClose(descriptor) == 0);
            continue;
        }
        std::uint32_t size = loopback.size();
        Require(sceNetListen(listener, 4) == 0 && sceNetGetsockname(listener, loopback.data(), &size) == 0);
        std::array<std::uint8_t, 28> datagram = portZero;
        Require(sceNetBind_nid_postfix(receiver, datagram.data(), addressSize) == 0);
        size = datagram.size();
        Require(sceNetGetsockname(receiver, datagram.data(), &size) == 0);
        std::array<std::uint8_t, 28> peer{};
        for (const int type : {1, 2}) {
            const int unconnected = sceNetSocket("port-zero", family, type, type == 1 ? 6 : 17);
            Require(unconnected >= 0);
            const bool refused = Failed(sceNetConnect(unconnected, portZero.data(), addressSize), 49);
            size = peer.size();
            const bool stayedUnconnected = Failed(sceNetGetpeername(unconnected, peer.data(), &size), 57);
            Require(sceNetSocketClose(unconnected) == 0);
            Require(refused && stayedUnconnected);
        }
        const int udp = sceNetSocket("port-zero-udp", family, 2, 17);
        Require(udp >= 0 && sceNetConnect(udp, datagram.data(), addressSize) == 0);
        Require(Failed(sceNetConnect(udp, portZero.data(), addressSize), 49));
        size = peer.size();
        Require(Failed(sceNetGetpeername(udp, peer.data(), &size), 57));
        const int tcp = sceNetSocket("port-zero-tcp", family, 1, 6);
        Require(tcp >= 0 && sceNetConnect(tcp, loopback.data(), addressSize) == 0);
        Require(Failed(sceNetConnect(tcp, portZero.data(), addressSize), 56));
        size = peer.size();
        Require(sceNetGetpeername(tcp, peer.data(), &size) == 0 && size == addressSize);
        for (const int descriptor : {tcp, udp, receiver, listener}) Require(sceNetSocketClose(descriptor) == 0);
    }
#ifdef _WIN32
    std::array<std::uint8_t, 16> closedAddress{16, 2, 0, 0, 127, 0, 0, 1};
    const int closed = sceNetSocket("port-zero-closed", 2, 1, 6);
    Require(closed >= 0 && sceNetBind_nid_postfix(closed, closedAddress.data(), closedAddress.size()) == 0);
    std::uint32_t size = closedAddress.size();
    Require(sceNetGetsockname(closed, closedAddress.data(), &size) == 0);
    const int refused = sceNetSocket("port-zero-refused", 2, 1, 6);
    const int on = 1;
    Require(refused >= 0 && sceNetSetsockopt(refused, 0xffff, 0x1200, &on, sizeof(on)) == 0);
    Require(Failed(sceNetConnect(refused, closedAddress.data(), closedAddress.size()), 36));
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    int result = 0;
    do {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        result = sceNetConnect(refused, closedAddress.data(), closedAddress.size());
    } while (Failed(result, 37) && std::chrono::steady_clock::now() < limit);
    const bool refusalSeen = Failed(result, 61);
    std::array<std::uint8_t, 16> portZero{16, 2, 0, 0, 127, 0, 0, 1};
    const bool refusalFirst = Failed(sceNetConnect(refused, portZero.data(), portZero.size()), 61);
    for (const int descriptor : {refused, closed}) Require(sceNetSocketClose(descriptor) == 0);
    Require(refusalSeen && refusalFirst);
#endif
}

static void CheckDatagramDisconnect() {
    const int peer = sceNetSocket("disconnect-peer", 2, 2, 17);
    const int other = sceNetSocket("disconnect-other", 2, 2, 17);
    const int dissolved = sceNetSocket("disconnect", 2, 2, 17);
    Require(peer >= 0 && other >= 0 && dissolved >= 0);
    std::array<std::uint8_t, 16> peerAddress{16, 2, 0, 0, 127, 0, 0, 1};
    std::array<std::uint8_t, 16> dissolvedAddress{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(peer, peerAddress.data(), peerAddress.size()) == 0);
    Require(sceNetBind_nid_postfix(dissolved, dissolvedAddress.data(), dissolvedAddress.size()) == 0);
    std::uint32_t size = peerAddress.size();
    Require(sceNetGetsockname(peer, peerAddress.data(), &size) == 0);
    size = dissolvedAddress.size();
    Require(sceNetGetsockname(dissolved, dissolvedAddress.data(), &size) == 0);
    Require(sceNetConnect(dissolved, peerAddress.data(), peerAddress.size()) == 0);
    std::array<std::uint8_t, 16> name{};
    size = name.size();
    Require(sceNetGetpeername(dissolved, name.data(), &size) == 0 && name[2] == peerAddress[2] && name[3] == peerAddress[3]);
    const std::array<std::uint8_t, 16> unspecified{16, 0};
    Require(Failed(sceNetConnect(dissolved, unspecified.data(), unspecified.size()), 47));
    size = name.size();
    Require(Failed(sceNetGetpeername(dissolved, name.data(), &size), 57));
    std::array<std::uint8_t, 16> local{};
    size = local.size();
    Require(sceNetGetsockname(dissolved, local.data(), &size) == 0 && local[2] == dissolvedAddress[2] && local[3] == dissolvedAddress[3]);
#ifndef _WIN32
    Require(local[4] == 0 && local[5] == 0 && local[6] == 0 && local[7] == 0);
#endif
    const int timeout = 2000000;
    Require(sceNetSetsockopt(dissolved, 0xffff, 0x1106, &timeout, sizeof(timeout)) == 0);
    const char unrelated[] = "unrelated sender";
    Require(sceNetSendto(other, unrelated, sizeof(unrelated), 0, dissolvedAddress.data(), dissolvedAddress.size()) == sizeof(unrelated));
    char buffer[32]{};
    Require(sceNetRecvfrom(dissolved, buffer, sizeof(buffer), 0, nullptr, nullptr) == sizeof(unrelated));
    Require(std::strcmp(buffer, unrelated) == 0);
    for (const int descriptor : {peer, other, dissolved}) Require(sceNetSocketClose(descriptor) == 0);
}

static void RequireGuestType(int socket, int type) {
    int value = 0;
    std::uint32_t size = sizeof(value);
    Require(sceNetGetsockopt(socket, 0xffff, 0x1008, &value, &size) == 0 && size == sizeof(value) && value == type);
    std::array<std::uint8_t, 0xa0> record{};
    Require(sceNetGetSockInfo(socket, record.data(), 1, 0) == 1 && record[0x28] == type);
}

static void RequireSocketOption(int socket, int option, int expected) {
    int value = -1;
    std::uint32_t size = sizeof(value);
    Require(sceNetGetsockopt(socket, 0xffff, option, &value, &size) == 0 && size == sizeof(value) && value == expected);
}

static void CheckPeerSocketTypes() {
    Require(Failed(sceNetSocket("peer", 2, 6, 17), 43));
    Require(Failed(sceNetSocket("peer", 2, 6, 6), 43));
    const int stream = sceNetSocket("peer", 2, 10, 0);
    const int streamTcp = sceNetSocket("peer", 2, 10, 6);
    Require(stream >= 0 && streamTcp >= 0);
    RequireGuestType(stream, 10);
    RequireGuestType(streamTcp, 10);
    Require(sceNetSocketClose(stream) == 0 && sceNetSocketClose(streamTcp) == 0);

    const int datagram = sceNetSocket("UDPP2P", 2, 6, 0);
    Require(datagram >= 0);
    RequireGuestType(datagram, 6);
    const int one = 1;
    const int zero = 0;
    const int buffer = 0x20000;
    Require(sceNetSetsockopt(datagram, 0xffff, 0x20, &one, sizeof(one)) == 0);
    Require(sceNetSetsockopt(datagram, 0xffff, 0x4, &zero, sizeof(zero)) == 0);
    Require(sceNetSetsockopt(datagram, 0xffff, 0x200, &zero, sizeof(zero)) == 0);
    Require(sceNetSetsockopt(datagram, 0xffff, 0x1002, &buffer, sizeof(buffer)) == 0);
    Require(sceNetSetsockopt(datagram, 0xffff, 0x1001, &buffer, sizeof(buffer)) == 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1, 0x1e, 0x61};
    Require(sceNetBind_nid_postfix(datagram, address.data(), address.size()) == 0);
    Require(sceNetSetsockopt(datagram, 0xffff, 0x1200, &one, sizeof(one)) == 0);
    address.fill(0xa5);
    std::uint32_t size = address.size();
    Require(sceNetGetsockname(datagram, address.data(), &size) == 0 && size == address.size());
    Require(address[0] == 16 && address[1] == 2 && (address[2] != 0 || address[3] != 0));
    Require(address[4] == 127 && address[7] == 1 && address[8] == 0x1e && address[9] == 0x61);
    Require(std::all_of(address.begin() + 10, address.end(), [](auto byte) { return byte == 0; }));
    std::array<char, 1024> received{};
    Require(Failed(sceNetRecvfrom(datagram, received.data(), received.size(), 0, nullptr, nullptr), 35));
    RequireSocketOption(datagram, 0x20000, 0);
    RequireSocketOption(datagram, 0x40000, 0);
    Require(sceNetSetsockopt(datagram, 0xffff, 0x20000, &one, sizeof(one)) == 0);
    RequireSocketOption(datagram, 0x20000, 1);
    RequireSocketOption(datagram, 0x40000, 0);
    Require(sceNetSetsockopt(datagram, 0xffff, 0x40000, &one, sizeof(one)) == 0);
    Require(sceNetSetsockopt(datagram, 0xffff, 0x20000, &zero, sizeof(zero)) == 0);
    RequireSocketOption(datagram, 0x20000, 0);
    RequireSocketOption(datagram, 0x40000, 1);
    Require(Failed(sceNetSetsockopt(datagram, 0xffff, 0x20000, &one, 1), 22));
    Require(sceNetSocketClose(datagram) == 0);

    Require(Failed(sceNetSocket("peer", 2, 10, 17), 43));
    const int unbound = sceNetSocket("peer", 2, 10, 0);
    Require(unbound >= 0);
    std::array<std::uint8_t, 16> loopback{16, 2, 0, 0, 127, 0, 0, 1};
    const char payload = 0;
    Require(Throws([&] { sceNetBind_nid_postfix(unbound, loopback.data(), loopback.size()); }));
    Require(Throws([&] { sceNetListen(unbound, 1); }));
    Require(Throws([&] { sceNetAccept(unbound, nullptr, nullptr); }));
    Require(Throws([&] { sceNetConnect(unbound, loopback.data(), loopback.size()); }));
    Require(Throws([&] { sceNetSend(unbound, &payload, 1, 0); }));
    Require(sceNetSocketClose(unbound) == 0);

    const int receiver = sceNetSocket("peer", 2, 6, 0);
    const int sender = sceNetSocket("plain", 2, 2, 0);
    Require(receiver >= 0 && sender >= 0);
    Require(sceNetBind_nid_postfix(receiver, loopback.data(), loopback.size()) == 0);
    std::uint32_t loopbackSize = loopback.size();
    Require(sceNetGetsockname(receiver, loopback.data(), &loopbackSize) == 0 && loopbackSize == loopback.size());
    Require(Throws([&] { sceNetConnect(receiver, loopback.data(), loopback.size()); }));
    Require(Throws([&] { sceNetSend(receiver, &payload, 1, 0); }));
    Require(Throws([&] { sceNetSendto(receiver, &payload, 1, 0, loopback.data(), loopback.size()); }));
    char incoming = 1;
    Require(sceNetSendto(sender, &payload, 1, 0, loopback.data(), loopback.size()) == 1);
    Require(Throws([&] { sceNetRecvfrom(receiver, &incoming, 1, 0, nullptr, nullptr); }));
    Require(sceNetSendto(sender, &payload, 1, 0, loopback.data(), loopback.size()) == 1);
    Require(Throws([&] { sceNetRecv(receiver, &incoming, 1, 0); }));
    Require(sceNetSocketClose(sender) == 0 && sceNetSocketClose(receiver) == 0);
}

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "--connect-timeout-expiry") == 0) {
        CheckConnectTimeoutExpiry();
        return 0;
    }
#ifdef _WIN32
    if (argc == 2 && std::strcmp(argv[1], "--connect-abort") == 0) {
        CheckConnectEndsWithItsSocket(false);
        CheckConnectEndsWithItsSocket(true);
        CheckConnectEndsWithItsSocket(false, true);
        CheckAcceptEndsWithItsSocket(false);
        CheckAcceptEndsWithItsSocket(true);
        CheckAcceptEndsWithItsSocket(false, true);
        return 0;
    }
#endif
    if (argc == 2 && std::strcmp(argv[1], "--inet-pton-source-faults") == 0) {
        CheckInetPtonSourceFaults();
        CheckInetPtonWhitespace();
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "--ether-pointer-faults") == 0) {
        CheckEtherPointerFaults();
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "--recvmsg-name-faults") == 0) {
        CheckRecvmsgNameFaults();
        CheckRecvmsgStreamNameSkip();
        CheckRecvmsgOversizedNameCapacity(2);
        CheckRecvmsgOversizedNameCapacity(28);
        CheckRecvmsgHugeNameCapacity(2);
        CheckRecvmsgHugeNameCapacity(28);
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[1], "--recvmsg-control") == 0) {
        const int family = std::atoi(argv[2]);
        Require(family == 2 || family == 28);
        if (CheckRecvmsgControlMessages(family)) return 0;
        std::puts("skipped the IPv6 recvmsg control-message checks, the host has no usable IPv6 loopback");
        return 77;
    }
    CheckEtherAddress();
    CheckEtherNtostrErrors();
    CheckEtherPointerFaults();
    const auto epoch = std::chrono::steady_clock::time_point{};
    Require(KernelSocketSelect::DeadlineAfter(epoch, 2, 250000) == epoch + std::chrono::milliseconds(2250));
    Require(KernelSocketSelect::DeadlineAfter(epoch, INT64_MAX, 0) == std::chrono::steady_clock::time_point::max());
    Require(KernelSocketSelect::DeadlineAfter(epoch, 10000000000LL, 0) == std::chrono::steady_clock::time_point::max());
    const auto almostMax = std::chrono::steady_clock::time_point::max() - std::chrono::microseconds(1);
    Require(KernelSocketSelect::DeadlineAfter(almostMax, 0, 1) == std::chrono::steady_clock::time_point::max());
    Require(KernelSocketSelect::DeadlineAfter(almostMax, 0, 2) == std::chrono::steady_clock::time_point::max());
    for (int i = 0; i < 16; ++i) {
        Require(in6addr_any_nid_postfix[i] == 0);
        Require(in6addr_loopback_nid_postfix[i] == (i == 15 ? 1 : 0));
        Require(sce_net_in6addr_loopback_nid_postfix[i] == (i == 15 ? 1 : 0));
        Require(sce_net_in6addr_nodelocal_allnodes_nid_postfix[i] == (i == 0 ? 0xff : i == 1 || i == 15 ? 1 : 0));
        Require(sce_net_in6addr_linklocal_allrouters_nid_postfix[i] == (i == 0 ? 0xff : i == 1 || i == 15 ? 2 : 0));
    }
    Require(sce_net_dummy_nid_postfix == 0);
    Require(&sce_net_in6addr_loopback_nid_postfix[0] != &in6addr_loopback_nid_postfix[0]);
    for (const int flags : {0, 1, -1}) {
        Require(sceNetClearDnsCache(flags) == static_cast<int>(0x804101C8));
        Require(*sceNetErrnoLoc() == 200);
    }
    std::uint32_t randomOutput = 0x12345678;
    Require(Failed(sceNetGetRandom(&randomOutput), 200));
    Require(randomOutput == 0x12345678);
    Require(Failed(sceNetGetRandom(nullptr), 200));
    Require(Failed(sceNetUsleep(0), 200));
    Require(Failed(sceNetUsleep(-1), 200));
    Require(Failed(sceNetShowNetstat(), 200));
    Require(Failed(sceNetShowIfconfig(), 200));
    Require(sceNetGetNameToIndex(0) > 0);
    Require(Failed(sceNetGetIfnameNumList(nullptr, 0, 0), 200));
    Require(sceNetInit_nid_postfix() == 0);
    CheckInitParam();
    CheckEpollWritable();
    CheckSocketHostErrors();
    CheckSocketArgumentErrors();
    CheckPoolStats();
    CheckPoolErrors();
    CheckStatisticsInfo();
    CheckInterfaceStats();
    CheckIfName();
    CheckExForwards();
    CheckSysctl();
    CheckScopeIdText();
    CheckIfNameIndex();
    CheckRandom();
    CheckByteOrderConversion();
    CheckNetMemory();
    CheckNetstat();
    CheckEmptyEpoll();
    CheckResolverEpoll();
    CheckIfFlags();
    CheckSendNeverConnected();
    CheckRejectedArguments();
    CheckDontWait();
    CheckNoSignal();
    CheckAcceptWaitsPastReceiveTimeout();
#ifdef __linux__
    CheckConnectWaitsPastSendTimeout();
    CheckSendDuringConnect();
#endif
    CheckAddressText(2, "127.0.0.1");
    CheckAddressText(2, "255.255.255.255");
    CheckAddressText(28, "::1");
    CheckAddressText(28, "::ffff:0.0.0.1");
    CheckAddressText(28, "::ffff:0:102:304");
    CheckAddressText(28, "fe80::5efe:102:304");
    CheckRejectedAddressText("::01.2.3.4");
    CheckRejectedAddressText("::ffff:01.2.3.4");
    CheckAddressText(28, "1234:5678:9abc:def0:1234:5678:9abc:def0");
    CheckInetNtopGuestPointers();
    CheckInetPtonWhitespace();
    CheckInetPtonSourceFaults();
    CheckInetPtonExParts();
    CheckInetPtonEx();
    CheckUsleep();
    CheckSendErrors();
    CheckSystemTime();
    CheckAcceptLengthFirst();
    CheckEpollIdent();
    CheckEmptyDatagramReceive();
    CheckEpollClosedStream(false);
    CheckEpollClosedStream(true);
    CheckConnectedStreamSendto();
    CheckTcpNoDelay();
    CheckTcpFlagOptions();
    CheckLinkLocalAllNodesIpv6();
    CheckUnboundSocketName();
#ifdef _WIN32
    CheckKernelFcntlKeepsSocketPlaceholder();
#endif
    CheckUnboundDatagramReceive();
    CheckConnectedDatagramSendto();
    CheckReceiveWaitAll();
    CheckUnboundDatagramShutdown();
#ifndef __APPLE__
    CheckUnconnectedDatagramShutdown();
#ifdef __linux__
    CheckConcurrentShutdown();
#endif
    CheckListenerShutdown();
#endif
    CheckUnboundDatagramLaterAddress();
    CheckUnboundDatagramTimeoutAfterAddress();
    CheckUnspecifiedIpv6();
    CheckKeptSocketOptions();
    if (!ipv6Unavailable) CheckIpv6SocketsAreIpv6Only();
    for (const bool kernel : {false, true}) {
        CheckEpollUnconnectedStream(2, kernel);
        if (!ipv6Unavailable) CheckEpollUnconnectedStream(28, kernel);
    }
    for (const int family : {2, 28}) {
        if (family == 28 && ipv6Unavailable) continue;
        CheckAcceptedNonblocking(family, false);
        CheckAcceptedNonblocking(family, true);
    }
    CheckDatagramDisconnect();
    CheckCloseKernelSocket();
    CheckKernelSocketGetOption();
    CheckListenConnected();
    CheckSockInfo();
    CheckSockInfo6();
    CheckConnectUnspecified();

    const int closed = sceNetSocket("closed-by-kernel", 2, 2, 17);
    Require(closed >= 0);
    const int enabled = 1;
    Require(setsockopt_nid_postfix(closed, 0xffff, 0x20, &enabled, sizeof(enabled)) == 0);
    Require(sceNetSetsockopt(closed, 0xffff, 0x20, &enabled, sizeof(enabled)) == 0);
    Require(sceNetSetsockopt(closed, 0xffff, 0x4, &enabled, sizeof(enabled)) == 0);
    int option = 0;
    std::uint32_t optionSize = sizeof(option);
    Require(sceNetGetsockopt(closed, 0xffff, 0x20, &option, &optionSize) == 0 && option == 0x20 && optionSize == sizeof(option));
    Require(sceNetGetsockopt(closed, 0xffff, 0x4, &option, &optionSize) == 0 && option == 0x4);
    option = 0;
    optionSize = sizeof(option);
    Require(getsockopt_nid_postfix(closed, 0xffff, 0x20, &option, &optionSize) == 0 && option == 0x20 && optionSize == sizeof(option));
    option = 0x5a5a5a5a;
    optionSize = 0xffffffffu;
    Require(getsockopt_nid_postfix(closed, 0xffff, 0x20, &option, &optionSize) == -1 && *__error_nid_postfix() == 22);
    Require(optionSize == 0xffffffffu && option == 0x5a5a5a5a);
    KernelTimeval receiveTimeout{0, 250000};
    Require(setsockopt_nid_postfix(closed, 0xffff, 0x1006, &receiveTimeout, sizeof(receiveTimeout)) == 0);
    receiveTimeout = {};
    std::uint32_t timeoutSize = sizeof(receiveTimeout);
    Require(getsockopt_nid_postfix(closed, 0xffff, 0x1006, &receiveTimeout, &timeoutSize) == 0 && timeoutSize == sizeof(receiveTimeout));
    Require(receiveTimeout.tv_sec == 0 && receiveTimeout.tv_usec == 250000);
    Require(close_nid_postfix(closed) == 0);
    Require(Failed(sceNetSocketClose(closed), 9));
    CheckKernelTimeouts();
    CheckConnectPortZero();
    CheckSocketError();
    CheckKernelStatusFlags();
    CheckIoctl();
    CheckStreamMulticast();

    const int listener = sceNetSocket(nullptr, 2, 1, 6);
    Require(listener >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0);
    Require(sceNetListen(listener, 4) == 0);
    std::uint32_t address_size = address.size();
    Require(sceNetGetsockname(listener, address.data(), &address_size) == 0 && address_size == 16);
    Require(address[2] != 0 || address[3] != 0);
    Require(Failed(sceNetConnect(listener, address.data(), address.size()), 45));
    const std::array<std::uint8_t, 28> other_family{28, 28};
    Require(Failed(sceNetConnect(listener, other_family.data(), other_family.size()), 45));

    const int client = sceNetSocket(nullptr, 2, 1, 6);
    Require(client >= 0);
    Require(sceNetConnect(client, address.data(), address.size()) == 0);
    std::array<std::uint8_t, 16> peer{};
    address_size = peer.size();
    const int accepted = sceNetAccept(listener, peer.data(), &address_size);
    Require(accepted >= 0 && address_size == 16);
    Require(sceNetConnect(client, address.data(), address.size()) == static_cast<int>(0x80410138) && *sceNetErrnoLoc() == 56);
    const int nonblocking = 1;
    Require(sceNetSetsockopt(accepted, 0xffff, 0x1200, &nonblocking, sizeof(nonblocking)) == 0);
    char pending = 0;
    Require(sceNetRecv(accepted, &pending, sizeof(pending), 0) == static_cast<int>(0x80410123) && *sceNetErrnoLoc() == 35);
    const int connecting = sceNetSocket(nullptr, 2, 1, 6);
    Require(connecting >= 0);
    Require(sceNetSetsockopt(connecting, 0xffff, 0x1200, &nonblocking, sizeof(nonblocking)) == 0);
    const int started = sceNetConnect(connecting, address.data(), address.size());
    Require(started == 0 || (started == static_cast<int>(0x80410124) && *sceNetErrnoLoc() == 36));
    Require(sceNetSocketClose(connecting) == 0);

    CheckDatagramAddressLengths(2);
    CheckDatagramAddressLengths(28);
    CheckStreamAddressLengths();
    CheckSendtoPortZero();
    CheckBufferSizes();
    CheckOnesBroadcast();
    CheckReceiveAfterShutdown();
    CheckKernelSocketOption();
    CheckAddressTooLong();
    CheckExactAddressLengths();
    CheckEpollKernelSocket();
    CheckCallsOnKernelSockets();
    CheckIpLevelOptions();

    const int epoll = sceNetEpollCreate("guest-sce-net", 0);
    Require(epoll >= 0);
    NetEpollEvent registration{};
    registration.events = 1;
    registration.ident = static_cast<std::uint64_t>(accepted);
    registration.data.u32 = 77;
    NetEpollEvent ready{};
    auto waiter = std::async(std::launch::async, [&] { return sceNetEpollWait(epoll, &ready, 1, -1); });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Require(sceNetEpollControl(epoll, 1, accepted, &registration) == 0);
    const char request[] = "guest tcp loopback";
    char response[sizeof(request)]{};
    Require(sceNetSend(client, request, sizeof(request), 0) == sizeof(request));
    Require(waiter.wait_for(std::chrono::seconds(1)) == std::future_status::ready);
    const int ready_count = waiter.get();
    Require(ready_count == 1 && (ready.events & 1) && ready.ident == static_cast<std::uint64_t>(accepted) && ready.data.u32 == 77);
    Require(sceNetEpollWait(epoll, &ready, 1, 1000000) == 1);
    Require(sceNetRecv(accepted, response, sizeof(response), 0) == sizeof(response));
    Require(std::strcmp(request, response) == 0);
    char reply[] = "stream reply";
    NetIovec reply_out[] = {{reply, 7}, {reply + 7, sizeof(reply) - 7}};
    NetMsghdr reply_send{nullptr, 0, reply_out, 2, nullptr, 0, 0};
    Require(sceNetSendmsg(accepted, &reply_send, 0) == sizeof(reply));
    char reply_result[sizeof(reply)]{};
    NetIovec reply_in[] = {{reply_result, sizeof(reply_result)}};
    std::array<std::uint8_t, 16> reply_name{};
    NetMsghdr reply_receive{reply_name.data(), 16, reply_in, 1, nullptr, 0, -1};
    Require(sceNetRecvmsg(client, &reply_receive, 0) == sizeof(reply));
    Require(std::strcmp(reply, reply_result) == 0 && reply_receive.flags == 0 && reply_receive.name_length == 0);
    Require(sceNetSend(client, request, sizeof(request), 0) == sizeof(request));
    ready = {};
    Require(sceNetEpollWait(epoll, &ready, 1, 1000000) == 1 && (ready.events & 1) && ready.ident == static_cast<std::uint64_t>(accepted));
    Require(sceNetShutdown(accepted, 1) == 0);
    Require(Failed(sceNetSend(accepted, request, sizeof(request), 0), 32));
    registration.data.u32 = 78;
    Require(sceNetEpollControl(epoll, 2, accepted, &registration) == 0);
    Require(Failed(sceNetEpollControl(epoll, 2, accepted, nullptr), 22));
    Require(sceNetEpollControl(epoll, 3, accepted, nullptr) == 0);
    Require(Failed(sceNetEpollControl(epoll, 3, accepted, nullptr), 2));
    Require(Failed(sceNetEpollControl(epoll, 2, accepted, &registration), 2));
    Require(sceNetEpollDestroy(epoll) == 0);
    Require(sceNetSocketClose(accepted) == 0);
    bool send_failed = false;
    for (int attempt = 0; attempt < 100 && !send_failed; ++attempt) {
        send_failed = sceNetSend(client, request, sizeof(request), 0) < 0;
        if (!send_failed) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Require(send_failed);
    Require(sceNetSocketClose(client) == 0);
    Require(sceNetSocketClose(listener) == 0);
    *__error_nid_postfix() = 0;
    Require(sceNetSocketClose(listener) == static_cast<int>(0x80410109) && *sceNetErrnoLoc() == 9);
    Require(*__error_nid_postfix() == 9);

    const int udp_receiver = sceNetSocket(nullptr, 2, 2, 17);
    const int udp_sender = sceNetSocket(nullptr, 2, 2, 17);
    Require(udp_receiver >= 0 && udp_sender >= 0 && udp_receiver < 1024 && udp_sender < 1024);
    address = {16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(udp_receiver, address.data(), address.size()) == 0);
    address_size = address.size();
    Require(sceNetGetsockname(udp_receiver, address.data(), &address_size) == 0);
    const char datagram[] = "guest udp loopback";
    char datagram_result[sizeof(datagram)]{};
    Require(sceNetSendto(udp_sender, datagram, sizeof(datagram), 0, address.data(), address.size()) == sizeof(datagram));
    std::array<std::uint8_t, 16> source{};
    address_size = source.size();
    Require(sceNetRecvfrom(udp_receiver, datagram_result, sizeof(datagram_result), 0,
        source.data(), &address_size) == sizeof(datagram_result));
    Require(std::strcmp(datagram, datagram_result) == 0 && source[1] == 2);
    std::array<std::uint8_t, 16> unsized = address;
    unsized[0] = 0;
    Require(sceNetSendto(udp_sender, datagram, sizeof(datagram), 0, unsized.data(), unsized.size()) == sizeof(datagram));
    Require(sceNetRecvfrom(udp_receiver, datagram_result, sizeof(datagram_result), 0, nullptr, nullptr) == sizeof(datagram_result));
    std::uint64_t readable[16]{};
    readable[udp_receiver / 64] |= std::uint64_t{1} << (udp_receiver % 64);
    const std::int64_t poll_now[2]{0, 0};
    Require(select_nid_postfix(udp_receiver + 1, readable, nullptr, nullptr, poll_now) == 0);
    Require(readable[udp_receiver / 64] == 0);
    Require(sceNetSendto(udp_sender, datagram, sizeof(datagram), 0, address.data(), address.size()) == sizeof(datagram));
    readable[udp_receiver / 64] |= std::uint64_t{1} << (udp_receiver % 64);
    const std::int64_t wait_second[2]{1, 0};
    Require(select_nid_postfix(udp_receiver + 1, readable, nullptr, nullptr, wait_second) == 1);
    Require(((readable[udp_receiver / 64] >> (udp_receiver % 64)) & 1u) != 0);
    Require(sceNetRecvfrom(udp_receiver, datagram_result, sizeof(datagram_result), 0, nullptr, nullptr) == sizeof(datagram_result));
    const std::int64_t bad_timeout[2]{0, 1000000};
    Require(select_nid_postfix(udp_receiver + 1, readable, nullptr, nullptr, bad_timeout) == -1 && *__error_nid_postfix() == 22);
    Require(select_nid_postfix(1025, nullptr, nullptr, nullptr, poll_now) == 0);
    const int random = open_nid_postfix("/dev/urandom", 0, 0);
    Require(random >= 0 && random < 1024);
    std::uint64_t random_readable[16]{};
    std::uint64_t random_urgent[16]{};
    random_readable[random / 64] |= std::uint64_t{1} << (random % 64);
    random_readable[udp_receiver / 64] |= std::uint64_t{1} << (udp_receiver % 64);
    random_urgent[random / 64] |= std::uint64_t{1} << (random % 64);
    Require(select_nid_postfix(std::max(random, udp_receiver) + 1, random_readable, nullptr, random_urgent, nullptr) == 1);
    Require(((random_readable[random / 64] >> (random % 64)) & 1u) != 0);
    Require(((random_readable[udp_receiver / 64] >> (udp_receiver % 64)) & 1u) == 0);
    Require(random_urgent[random / 64] == 0);
    Require(close_nid_postfix(random) == 0);
    const int kernel_socket = socket_nid_postfix(2, 2, 0);
    Require(kernel_socket >= 0 && kernel_socket < 1024 && kernel_socket != udp_receiver && kernel_socket != udp_sender);
    std::array<std::uint8_t, 16> kernel_address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(kernel_socket, kernel_address.data(), kernel_address.size()) == 0);
    std::uint64_t mixed_writable[16]{};
    mixed_writable[kernel_socket / 64] |= std::uint64_t{1} << (kernel_socket % 64);
    mixed_writable[udp_sender / 64] |= std::uint64_t{1} << (udp_sender % 64);
    Require(select_nid_postfix(std::max(kernel_socket, udp_sender) + 1, nullptr, mixed_writable, nullptr, wait_second) == 2);
    Require(((mixed_writable[kernel_socket / 64] >> (kernel_socket % 64)) & 1u) != 0);
    Require(((mixed_writable[udp_sender / 64] >> (udp_sender % 64)) & 1u) != 0);
    GuestPollDescriptor net_read{udp_receiver, 1, 0};
    Require(poll_nid_postfix(&net_read, 1, 0) == 0 && net_read.revents == 0);
    Require(sceNetSendto(udp_sender, datagram, sizeof(datagram), 0, address.data(), address.size()) == sizeof(datagram));
    Require(poll_nid_postfix(&net_read, 1, 1000) == 1 && net_read.revents == 1);
    Require(sceNetRecvfrom(udp_receiver, datagram_result, sizeof(datagram_result), 0, nullptr, nullptr) == sizeof(datagram_result));
    GuestPollDescriptor mixed_poll[2]{{kernel_socket, 4, 0}, {udp_sender, 4, 0}};
    Require(poll_nid_postfix(mixed_poll, 2, 1000) == 2 && mixed_poll[0].revents == 4 && mixed_poll[1].revents == 4);
    Require(close_nid_postfix(kernel_socket) == 0);
    std::uint64_t stdio_readable[16]{1};
    std::uint64_t stdio_writable[16]{6};
    const int stdio_ready = select_nid_postfix(3, stdio_readable, stdio_writable, nullptr, poll_now);
    Require((stdio_readable[0] & ~std::uint64_t{1}) == 0 && (stdio_writable[0] & ~std::uint64_t{6}) == 0);
    Require(stdio_ready == static_cast<int>((stdio_readable[0] & 1) +
        ((stdio_writable[0] >> 1) & 1) + ((stdio_writable[0] >> 2) & 1)));
    stdio_readable[0] = 1;
    const int stdin_ready = select_nid_postfix(1, stdio_readable, nullptr, nullptr, poll_now);
    Require(stdio_readable[0] <= 1 && stdin_ready == static_cast<int>(stdio_readable[0]));
    CheckReceiveTimeout(udp_receiver, udp_sender, address);
    CheckStreamReceiveTimeout();
    CheckConnectTimeout();
    CheckMicrosecondTimeouts(udp_receiver);
    CheckMessages(udp_receiver, udp_sender, address);
    CheckOverlappingReceiveVectors(udp_receiver, udp_sender, address);
    CheckEmptyReceiveVectors(udp_receiver, udp_sender, address);
    CheckRecvmsgNameFaults();
    CheckRecvmsgStreamNameSkip();
    CheckRecvmsgOversizedNameCapacity(2);
    CheckRecvmsgOversizedNameCapacity(28);
    CheckRecvmsgHugeNameCapacity(2);
    CheckRecvmsgHugeNameCapacity(28);
    CheckRecvmsgControlMessages(2);
    if (!CheckRecvmsgControlMessages(28)) ipv6Unavailable = true;
    Require(sceNetSocketClose(udp_sender) == 0);
    Require(sceNetSocketClose(udp_receiver) == 0);

    const int resolver = sceNetResolverCreate("guest-sce-net", 0, 0);
    Require(resolver >= 0);
    int resolver_error = -1;
    Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == 0);
    std::array<std::uint8_t, 4> ipv4{};
    ipv4.fill(0xA5);
    {
        ScopedResolverLookupOverride lookupOverride(FailResolverLookup);
        Require(sceNetResolverStartNtoa(resolver, "guest-sce-net.invalid.", ipv4.data(), 5000000, 1, 0) ==
            static_cast<int>(0x804101E1));
    }
    Require(std::all_of(ipv4.begin(), ipv4.end(), [](std::uint8_t byte) { return byte == 0xA5; }));
    Require(sceNetResolverGetError(resolver, &resolver_error) == 0 &&
        resolver_error == static_cast<int>(0x804101E1));
    Require(sceNetResolverStartNtoa(resolver, nullptr, ipv4.data(), 5000000, 1, 0) == static_cast<int>(0x80410116));
    Require(sceNetResolverGetError(resolver, &resolver_error) == 0 &&
        resolver_error == static_cast<int>(0x804101E1));
    Require(Failed(sceNetResolverStartNtoa(resolver, "localhost", reinterpret_cast<void*>(0x10), 5000000, 1, 0), 14));
    Require(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), 5000000, 1, 0) == 0);
    Require(ipv4[0] == 127);
    std::array<std::uint8_t, 16> resolved6{};
    resolved6.fill(0xA5);
    Require(Failed(sceNetResolverStartNtoa6(resolver, "::1", reinterpret_cast<void*>(0x10), 5000000, 1, 0), 14));
    Require(sceNetResolverStartNtoa6(resolver, "::1", resolved6.data(), 5000000, 1, 0) == 0);
    Require(std::all_of(resolved6.begin(), resolved6.end() - 1, [](std::uint8_t byte) { return byte == 0; }) && resolved6[15] == 1);
    for (const int timeout : {0, 1000000}) Require(sceNetResolverStartNtoa6(resolver, "::1", resolved6.data(), timeout, 0, 0) == 0);
    for (const int timeout : {-1, 1, 999999}) Require(Failed(sceNetResolverStartNtoa6(-1, "::1", resolved6.data(), timeout, 0, 0), 22));
    Require(Failed(sceNetResolverStartNtoa6(-1, "::1", resolved6.data(), 0, -1, 0), 22));
    for (const int flags : {0x10, 0x11}) Require(Failed(sceNetResolverStartNtoa6(-1, "::1", resolved6.data(), 0, 0, flags), 22));
    for (const int flags : {0x1, 0x10000}) Require(Failed(sceNetResolverStartNtoa6(-1, "::1", resolved6.data(), 0, 0, flags), 9));
    Require(Failed(sceNetResolverStartNtoa6(-1, nullptr, resolved6.data(), 0, 0, 0), 9));
    Require(Failed(sceNetResolverStartNtoa6(-1, "::1", nullptr, 0, 0, 0), 9));
    Require(Throws([&] { sceNetResolverStartNtoa6(resolver, "::1", resolved6.data(), 0, 0, 0x1); }));
    Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == 0);
    Require(sceNetResolverStartNtoa6(resolver, nullptr, resolved6.data(), 5000000, 1, 0) == static_cast<int>(0x80410116));
    const auto resolved6BeforeFailure = resolved6;
    Require(sceNetResolverStartNtoa6(resolver, "127.0.0.1", resolved6.data(), 5000000, 1, 0) == static_cast<int>(0x804101E1));
    Require(resolved6 == resolved6BeforeFailure);
    Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == static_cast<int>(0x804101E1));
    Require(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), 5000000, 1, 0) == 0);
    Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == 0);
    alignas(NetResolverInfo) std::array<std::uint8_t, 512> records{};
    records.fill(0xA5);
    Require(Failed(sceNetResolverStartNtoaMultipleRecordsEx(resolver, "localhost", reinterpret_cast<NetResolverInfo*>(0x10), 5000000, 1, 0), 14));
    Require(sceNetResolverStartNtoaMultipleRecordsEx(resolver, "localhost", reinterpret_cast<NetResolverInfo*>(records.data()), 5000000, 1, 0) == 0);
    std::int32_t record_family = 0;
    std::int32_t record_count = 0;
    std::int32_t record_count4 = 0;
    std::memcpy(&record_family, records.data() + 16, sizeof(record_family));
    std::memcpy(&record_count, records.data() + 320, sizeof(record_count));
    std::memcpy(&record_count4, records.data() + 324, sizeof(record_count4));
    Require(records[0] == 127 && record_family == 2 && record_count >= 1 && record_count <= 10 && record_count4 == record_count);
    Require(std::all_of(records.begin() + 32 * record_count, records.begin() + 320, [](std::uint8_t byte) { return byte == 0; }));
    Require(std::all_of(records.begin() + 328, records.begin() + 384, [](std::uint8_t byte) { return byte == 0; }));
    Require(std::all_of(records.begin() + 384, records.end(), [](std::uint8_t byte) { return byte == 0xA5; }));
    const auto resolvedRecords = records;
    for (int first = 0; first < record_count; ++first) {
        for (int second = first + 1; second < record_count; ++second) {
            Require(std::memcmp(records.data() + 32 * first, records.data() + 32 * second, 4) != 0);
        }
    }
    const auto resolved = records;
    Require(sceNetResolverStartNtoaMultipleRecordsEx(resolver, nullptr, reinterpret_cast<NetResolverInfo*>(records.data()), 5000000, 1, 0) ==
        static_cast<int>(0x80410116) && *sceNetErrnoLoc() == 22 && records == resolved);
    Require(sceNetResolverStartNtoaMultipleRecordsEx(resolver, "localhost", nullptr, 5000000, 1, 0) ==
        static_cast<int>(0x80410116) && *sceNetErrnoLoc() == 22);
    {
        ScopedResolverLookupOverride lookupOverride(FailResolverLookup);
        Require(sceNetResolverStartNtoaMultipleRecordsEx(resolver, "guest-sce-net.invalid.", reinterpret_cast<NetResolverInfo*>(records.data()), 5000000, 1, 0) ==
            static_cast<int>(0x804101E1));
    }
    Require(records == resolvedRecords);

    alignas(NetResolverInfo) std::array<std::uint8_t, 512> plain{};
    plain.fill(0xA5);
    Require(sceNetResolverStartNtoaMultipleRecords(resolver, "localhost", reinterpret_cast<NetResolverInfo*>(plain.data()), 5000000, 1, 0) == 0);
    Require(plain == resolved);
    Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == 0);
    Require(sceNetResolverStartNtoaMultipleRecords(resolver, nullptr, reinterpret_cast<NetResolverInfo*>(plain.data()), 5000000, 1, 0) ==
        static_cast<int>(0x80410116) && *sceNetErrnoLoc() == 22 && plain == resolved);
    Require(sceNetResolverStartNtoaMultipleRecords(resolver, "localhost", nullptr, 5000000, 1, 0) ==
        static_cast<int>(0x80410116) && *sceNetErrnoLoc() == 22);
    plain.fill(0xA5);
    Require(sceNetResolverStartNtoaMultipleRecords(resolver, "localhost", reinterpret_cast<NetResolverInfo*>(plain.data()), 0, 0, 0x10000) == 0);
    Require(plain == resolved);
    Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == 0);
    Require(sceNetResolverStartNtoaMultipleRecords(resolver, nullptr, reinterpret_cast<NetResolverInfo*>(plain.data()), 0, 0, 0x10000) ==
        static_cast<int>(0x80410116) && plain == resolved);
    Require(Failed(sceNetResolverStartNtoaMultipleRecords(resolver, reinterpret_cast<const char*>(0x10), reinterpret_cast<NetResolverInfo*>(plain.data()), 0, 0, 0x10000), 14) && plain == resolved);
    const auto rejectsRecords = [&](auto lookup, const char* hostname, int flags) {
        bool threw = false;
        try { lookup(resolver, hostname, reinterpret_cast<NetResolverInfo*>(plain.data()), 0, 0, flags); }
        catch (const std::runtime_error&) { threw = true; }
        return threw && plain == resolved;
    };
    for (const int flags : {0x1, 0x2, 0x10001, 0x20000}) Require(rejectsRecords(&sceNetResolverStartNtoaMultipleRecords, "localhost", flags));
    for (const char* literal : {"127.0.0.1", "::1"}) Require(rejectsRecords(&sceNetResolverStartNtoaMultipleRecords, literal, 0x10000));
    Require(rejectsRecords(&sceNetResolverStartNtoaMultipleRecordsEx, "localhost", 0x10000));
    const auto resolvedPlain = plain;
    {
        ScopedResolverLookupOverride lookupOverride(FailResolverLookup);
        Require(sceNetResolverStartNtoaMultipleRecords(resolver, "guest-sce-net.invalid", reinterpret_cast<NetResolverInfo*>(plain.data()), 5000000, 1, 0) ==
            static_cast<int>(0x804101E1));
    }
    Require(plain == resolvedPlain);
    Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == static_cast<int>(0x804101E1));

    const std::array<std::uint8_t, 4> loopback{127, 0, 0, 1};
    char reverse[256]{};
    Require(sceNetResolverAbort(resolver, 0) == 0);
    Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == static_cast<int>(0x804101E1));
    Require(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), 5000000, 1, 0) == 0);
    Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == 0);
    Require(sceNetResolverAbort(resolver, 1) == 0);
    Require(sceNetResolverAbort(resolver, 1) == 0);
    Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == 0);
    const int reverse_result = sceNetResolverStartAton(resolver, loopback.data(), reverse, sizeof(reverse), 5000000, 1, 0);
    Require(reverse_result == 0 || reverse_result == static_cast<int>(0x804101E1));
    {
        ScopedResolverReverseLookupOverride lookupOverride(NamedLoopbackReverseLookup);
        std::array<char, NI_MAXHOST> output{};
        output.fill('Z');
        Require(sceNetResolverStartAton(resolver, loopback.data(), output.data(), std::numeric_limits<int>::max(), 5000000, 1, 0) == 0);
        Require(std::strcmp(output.data(), "localhost") == 0 && output[sizeof("localhost")] == 'Z');
        Require(reverseLookupLastCapacity.load() == NI_MAXHOST);
        Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == 0);
    }
    const auto* unreadableAddress = reinterpret_cast<const void*>(std::uintptr_t{0x10});
    auto* unwritableName = reinterpret_cast<char*>(std::uintptr_t{0x10});
    char invalidOutput[256];
    std::memset(invalidOutput, 0x5A, sizeof(invalidOutput));
    Require(sceNetResolverStartAton(resolver, unreadableAddress, invalidOutput, sizeof(invalidOutput), 5000000, 1, 0) ==
        static_cast<int>(0x8041010E) && *sceNetErrnoLoc() == 14 && static_cast<unsigned char>(invalidOutput[0]) == 0x5A);
    Require(sceNetResolverStartAton(resolver, unreadableAddress, invalidOutput, 0, 5000000, 1, 0) ==
        static_cast<int>(0x80410116) && *sceNetErrnoLoc() == 22);
    {
        ScopedResolverReverseLookupOverride lookupOverride(NamedLoopbackReverseLookup);
        const int before = reverseLookupCalls.load();
        Require(sceNetResolverStartAton(resolver, loopback.data(), unwritableName, sizeof(reverse), 5000000, 1, 0) ==
            static_cast<int>(0x8041010E) && *sceNetErrnoLoc() == 14);
        Require(reverseLookupCalls.load() == before + 1);
        Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == 0);
    }
    Require(sceNetResolverStartNtoa(resolver, nullptr, ipv4.data(), 5000000, 1, 0) == static_cast<int>(0x80410116));
    ipv4.fill(0xA5);
    Require(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), 5000000, 1, 0) == static_cast<int>(0x80410104) &&
        *sceNetErrnoLoc() == 4 && ipv4[0] == 0xA5);
    Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == static_cast<int>(0x80410104));
    Require(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), 5000000, 1, 0) == 0 && ipv4[0] == 127);
    Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == 0);
    Require(sceNetResolverAbort(resolver, 1) == 0);
    Require(sceNetResolverStartNtoaMultipleRecords(resolver, "localhost", reinterpret_cast<NetResolverInfo*>(plain.data()), 5000000, 1, 0) ==
        static_cast<int>(0x80410104) && *sceNetErrnoLoc() == 4);
    Require(sceNetResolverStartNtoaMultipleRecords(resolver, "localhost", reinterpret_cast<NetResolverInfo*>(plain.data()), 5000000, 1, 0) == 0 && plain == resolved);
    Require(sceNetResolverAbort(resolver, 2) == 0);
    Require(sceNetResolverStartNtoaMultipleRecordsEx(resolver, "localhost", reinterpret_cast<NetResolverInfo*>(records.data()), 5000000, 1, 0) == 0 && records == resolved);
    std::memset(reverse, 0x5A, sizeof(reverse));
    Require(sceNetResolverStartAton(resolver, loopback.data(), reverse, sizeof(reverse), 5000000, 1, 0) ==
        static_cast<int>(0x80410104) && *sceNetErrnoLoc() == 4 && reverse[0] == 0x5A);
    Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == static_cast<int>(0x80410104));
    Require(sceNetResolverStartAton(resolver, loopback.data(), reverse, sizeof(reverse), 5000000, 1, 0) == reverse_result);
    Require(sceNetResolverAbort(resolver, 3) == 0);
    Require(sceNetResolverStartAton(resolver, loopback.data(), reverse, sizeof(reverse), 5000000, 1, 0) ==
        static_cast<int>(0x80410104) && *sceNetErrnoLoc() == 4);
    Require(sceNetResolverStartNtoaMultipleRecordsEx(resolver, "localhost", reinterpret_cast<NetResolverInfo*>(records.data()), 5000000, 1, 0) ==
        static_cast<int>(0x80410104) && *sceNetErrnoLoc() == 4 && records == resolved);
    Require(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), 5000000, 1, 0) == 0);
    for (const int flags : {0x4, -1}) {
        bool threw = false;
        try { sceNetResolverAbort(resolver, flags); } catch (const std::runtime_error&) { threw = true; }
        Require(threw);
    }
    Require(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), 5000000, 1, 0) == 0);

    std::array<std::uint8_t, 16> loopback6{};
    loopback6[15] = 1;
    std::memset(reverse, 0x5A, sizeof(reverse));
    const int reverse6_result = sceNetResolverStartAton6(resolver, loopback6.data(), reverse, sizeof(reverse), 5000000, 1, 0);
    Require(reverse6_result == 0 || reverse6_result == static_cast<int>(0x804101E1));
    {
        ScopedResolverReverseLookupOverride lookupOverride(NamedLoopbackReverseLookup);
        std::array<char, NI_MAXHOST> output{};
        output.fill('Z');
        Require(sceNetResolverStartAton6(resolver, loopback6.data(), output.data(), std::numeric_limits<int>::max(), 5000000, 1, 0) == 0);
        Require(std::strcmp(output.data(), "localhost") == 0 && output[sizeof("localhost")] == 'Z');
        Require(reverseLookupLastCapacity.load() == NI_MAXHOST);
        Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == 0);
    }
    std::memset(invalidOutput, 0x5A, sizeof(invalidOutput));
    Require(sceNetResolverStartAton6(resolver, unreadableAddress, invalidOutput, sizeof(invalidOutput), 5000000, 1, 0) ==
        static_cast<int>(0x8041010E) && *sceNetErrnoLoc() == 14 && static_cast<unsigned char>(invalidOutput[0]) == 0x5A);
    Require(sceNetResolverStartAton6(resolver, unreadableAddress, invalidOutput, 0, 5000000, 1, 0) ==
        static_cast<int>(0x80410116) && *sceNetErrnoLoc() == 22);
    {
        ScopedResolverReverseLookupOverride lookupOverride(NamedLoopbackReverseLookup);
        const int before = reverseLookupCalls.load();
        Require(sceNetResolverStartAton6(resolver, loopback6.data(), unwritableName, sizeof(reverse), 5000000, 1, 0) ==
            static_cast<int>(0x8041010E) && *sceNetErrnoLoc() == 14);
        Require(reverseLookupCalls.load() == before + 1);
    }
    Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == 0);
    char host_reverse6[256]{};
    sockaddr_in6 host_loopback6{};
    host_loopback6.sin6_family = AF_INET6;
    std::memcpy(&host_loopback6.sin6_addr, loopback6.data(), loopback6.size());
    const bool host_named6 = ::getnameinfo(reinterpret_cast<const sockaddr*>(&host_loopback6), sizeof(host_loopback6),
        host_reverse6, sizeof(host_reverse6), nullptr, 0, NI_NAMEREQD) == 0;
    Require(host_named6 == (reverse6_result == 0));
    if (reverse6_result == 0) {
        Require(std::strcmp(reverse, host_reverse6) == 0);
        const auto name_length = static_cast<int>(std::strlen(host_reverse6));
        char exact[256];
        std::memset(exact, 0x5A, sizeof(exact));
        Require(sceNetResolverStartAton6(resolver, loopback6.data(), exact, name_length + 1, 5000000, 1, 0) == 0 &&
            std::strcmp(exact, host_reverse6) == 0 && static_cast<unsigned char>(exact[name_length + 1]) == 0x5A);
        std::memset(exact, 0x5A, sizeof(exact));
        Require(sceNetResolverStartAton6(resolver, loopback6.data(), exact, name_length, 5000000, 1, 0) ==
            static_cast<int>(0x804101E1) && static_cast<unsigned char>(exact[0]) == 0x5A);
    } else {
        Require(static_cast<unsigned char>(reverse[0]) == 0x5A);
    }
    std::memset(reverse, 0x5A, sizeof(reverse));
    Require(sceNetResolverAbort(resolver, 2) == 0);
    Require(sceNetResolverStartAton6(resolver, loopback6.data(), reverse, sizeof(reverse), 5000000, 1, 0) ==
        static_cast<int>(0x80410104) && *sceNetErrnoLoc() == 4 && static_cast<unsigned char>(reverse[0]) == 0x5A);
    Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == static_cast<int>(0x80410104));
    Require(sceNetResolverAbort(resolver, 1) == 0);
    Require(sceNetResolverStartAton6(resolver, loopback6.data(), reverse, sizeof(reverse), 5000000, 1, 0) == reverse6_result);
    Require(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), 5000000, 1, 0) == static_cast<int>(0x80410104));
    Require(sceNetResolverStartAton6(resolver, nullptr, reverse, sizeof(reverse), 5000000, 1, 0) == static_cast<int>(0x80410116) &&
        *sceNetErrnoLoc() == 22);
    Require(sceNetResolverStartAton6(resolver, loopback6.data(), nullptr, sizeof(reverse), 5000000, 1, 0) == static_cast<int>(0x80410116));
    Require(sceNetResolverStartAton6(resolver, loopback6.data(), reverse, 0, 5000000, 1, 0) == static_cast<int>(0x80410116));
    Require(sceNetResolverStartAton6(resolver + 1000, loopback6.data(), reverse, sizeof(reverse), 5000000, 1, 0) ==
        static_cast<int>(0x80410109) && *sceNetErrnoLoc() == 9);
    for (const int flags : {0x1, 0x10000, -1}) {
        bool threw = false;
        try { sceNetResolverStartAton6(resolver, loopback6.data(), reverse, sizeof(reverse), 5000000, 1, flags); }
        catch (const std::runtime_error&) { threw = true; }
        Require(threw);
    }

    const int other = sceNetResolverCreate("guest-sce-net-other", 0, 0);
    Require(other >= 0 && other != resolver);
    Require(sceNetResolverAbort(other, 3) == 0);
    Require(sceNetResolverStartNtoaMultipleRecords(resolver, "localhost", reinterpret_cast<NetResolverInfo*>(plain.data()), 5000000, 1, 0) == 0);
    Require(sceNetResolverDestroy(other) == 0);
    Require(sceNetResolverAbort(other, 0) == static_cast<int>(0x80410109) && *sceNetErrnoLoc() == 9);
    Require(sceNetResolverAbort(-1, 1) == static_cast<int>(0x80410109) && *sceNetErrnoLoc() == 9);
    Require(sceNetResolverGetError(resolver, nullptr) == static_cast<int>(0x80410116) && *sceNetErrnoLoc() == 22);
    errno = 71;
    *sceNetErrnoLoc() = 73;
    Require(Faults([&] { sceNetResolverGetError(resolver, reinterpret_cast<int*>(std::uintptr_t{0x10})); }) &&
        errno == 71 && *sceNetErrnoLoc() == 73);
    constexpr std::size_t statusPage = 0x4000;
    std::int64_t statusPhysical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, statusPage * 2, 0, 0, &statusPhysical) == 0);
    void* statusMapping = nullptr;
    Require(sceKernelMapDirectMemory(&statusMapping, statusPage * 2, 3, 0, statusPhysical, 0) == 0);
    auto* statusBase = static_cast<unsigned char*>(statusMapping);
    auto* statusBoundary = statusBase + statusPage;
    std::memset(statusBase, 0x5A, statusPage * 2);
    Require(sceKernelMprotect(statusBoundary, statusPage, 1) == 0);
    errno = 71;
    *sceNetErrnoLoc() = 73;
    Require(Faults([&] { sceNetResolverGetError(resolver, reinterpret_cast<int*>(statusBoundary)); }) &&
        errno == 71 && *sceNetErrnoLoc() == 73);
    Require(std::all_of(statusBoundary, statusBoundary + sizeof(int), [](unsigned char value) { return value == 0x5A; }));
    errno = 71;
    *sceNetErrnoLoc() = 73;
    Require(Faults([&] { sceNetResolverGetError(resolver, reinterpret_cast<int*>(statusBoundary - 2)); }) &&
        errno == 71 && *sceNetErrnoLoc() == 73);
    Require(statusBoundary[-2] == 0x5A && statusBoundary[-1] == 0x5A);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(statusMapping), statusPage * 2) == 0);
    Require(sceKernelReleaseDirectMemory(statusPhysical, statusPage * 2) == 0);
    Require(sceNetClearDnsCache(0) == 0);
    ipv4.fill(0xA5);
    Require(sceNetResolverStartNtoa(resolver, "localhost", ipv4.data(), 5000000, 1, 0) == 0 && ipv4[0] == 127);
    Require(sceNetResolverGetError(resolver, &resolver_error) == 0 && resolver_error == 0);
    for (const int flags : {1, 2, 0x10000, -1}) {
        Require(sceNetClearDnsCache(flags) == static_cast<int>(0x80410116));
        Require(*sceNetErrnoLoc() == 22);
    }
    Require(sceNetResolverDestroy(resolver) == 0);
    resolver_error = -1;
    Require(sceNetResolverGetError(resolver, &resolver_error) == static_cast<int>(0x80410109) &&
        *sceNetErrnoLoc() == 9 && resolver_error == -1);
    Require(sceNetResolverStartNtoaMultipleRecordsEx(resolver, "localhost", reinterpret_cast<NetResolverInfo*>(records.data()), 5000000, 1, 0) ==
        static_cast<int>(0x80410109) && *sceNetErrnoLoc() == 9 && records == resolved);
    Require(sceNetResolverStartNtoaMultipleRecords(resolver, "localhost", reinterpret_cast<NetResolverInfo*>(plain.data()), 5000000, 1, 0) ==
        static_cast<int>(0x80410109) && *sceNetErrnoLoc() == 9 && plain == resolved);
    Require(sceNetResolverAbort(resolver, 1) == static_cast<int>(0x80410109) && *sceNetErrnoLoc() == 9);

    std::array<std::uint8_t, 16> ipv6{};
    Require(sceNetInetPton(28, "::1", ipv6.data()) == 1);
    char text[64]{};
    Require(sceNetInetNtop(28, ipv6.data(), text, sizeof(text)) == text);
    Require(std::strcmp(text, "::1") == 0);

    CheckStreamSender(2);
    if (!ipv6Unavailable) CheckStreamSender(28);

    int state = -1;
    Require(sceNetCtlInit() == 0);
    Require(sceNetCtlGetState(&state) == 0);
    Require(state == 0 || state == 3);
    Require(sceNetCtlGetIfStat(nullptr) == static_cast<int>(0x80412107));
    CheckDefaultRoute();
    {
        const char* counterPath = "guest_sce_net_byte_counter.txt";
        std::FILE* counter = std::fopen(counterPath, "w");
        Require(counter != nullptr);
        Require(std::fputs("1099511627776", counter) >= 0);
        Require(std::fclose(counter) == 0);
        Require(NetCtlReadByteCounter_nid_no_patch(counterPath) == 1099511627776ull);
        Require(std::remove(counterPath) == 0);
        bool missing = false;
        try {
            NetCtlReadByteCounter_nid_no_patch(counterPath);
        } catch (const std::runtime_error&) {
            missing = true;
        }
        Require(missing);
    }
    {
        std::array<std::uint32_t, 3> dns{};
        dns.fill(0xA5A5A5A5u);
        const int count = sceNetGetDnsInfo(reinterpret_cast<NetDnsInfo*>(dns.data()), 0);
        Require(count >= 0 && count <= 2 && dns[2] == 0xA5A5A5A5u);
        Require(count == 0 || state == 3);
        for (int index = count; index < 2; ++index) Require(dns[index] == 0);
        for (int index = 0; index < 2; ++index) {
            NetCtlInfo info{};
            const int result = sceNetCtlGetInfo(17 + index, &info);
            if (result != 0) {
                Require(result == static_cast<int>(0x80412108) && count == 0);
                continue;
            }
            const auto* bytes = reinterpret_cast<const std::uint8_t*>(&dns[index]);
            char text[16] = {};
            std::snprintf(text, sizeof(text), "%u.%u.%u.%u", static_cast<unsigned>(bytes[0]), static_cast<unsigned>(bytes[1]), static_cast<unsigned>(bytes[2]), static_cast<unsigned>(bytes[3]));
            Require(std::strcmp(text, reinterpret_cast<const char*>(info.opaque)) == 0);
        }
        for (const int flags : {0x1, -1}) {
            const auto before = dns;
            Require(Failed(sceNetGetDnsInfo(reinterpret_cast<NetDnsInfo*>(dns.data()), flags), 22));
            Require(dns == before);
        }
        Require(Failed(sceNetGetDnsInfo(nullptr, 0), 22));
        Require(errno == 22);
        errno = 71;
        Require(Failed(sceNetGetDnsInfo(reinterpret_cast<NetDnsInfo*>(std::uintptr_t{0x10}), 0), 14));
        Require(errno == 14);
        NetDnsInfo validDns{};
        errno = 71;
        Require(sceNetGetDnsInfo(&validDns, 0) >= 0);
        Require(errno == 71);
        Require(Failed(sceNetGetDns6Info(nullptr, 0), 22));
        Require(errno == 22);
        errno = 71;
        Require(Failed(sceNetGetDns6Info(reinterpret_cast<NetDns6Info*>(std::uintptr_t{0x10}), 0), 14));
        Require(errno == 14);
        NetDns6Info validDns6{};
        errno = 71;
        Require(sceNetGetDns6Info(&validDns6, 0) >= 0);
        Require(errno == 71);
    }
    NetCtlIfStat first{};
    first.device = 7;
    first.reserved[7] = 7;
    const int statResult = sceNetCtlGetIfStat(&first);
    Require(statResult == (state == 3 ? 0 : static_cast<int>(0x80412108)));
    if (statResult == 0) {
        Require(first.device == 0 && first.reserved[7] == 0);
        NetCtlIfStat second{};
        Require(sceNetCtlGetIfStat(&second) == 0);
        Require(second.tx_bytes >= first.tx_bytes && second.rx_bytes >= first.rx_bytes);
    }
    {
        int cid = -1;
        Require(sceNetCtlRegisterCallbackV6(nullptr, nullptr, &cid) == static_cast<int>(0x80412107));
        Require(sceNetCtlRegisterCallbackV6(IgnoreNetCtlEvent, nullptr, nullptr) == static_cast<int>(0x80412107));
        int cids[8] = {};
        for (int i = 0; i < 8; ++i) {
            Require(sceNetCtlRegisterCallbackV6(IgnoreNetCtlEvent, nullptr, &cids[i]) == 0);
            Require(cids[i] == i);
        }
        Require(sceNetCtlRegisterCallbackV6(IgnoreNetCtlEvent, nullptr, &cid) == static_cast<int>(0x80412103));
        Require(sceNetCtlUnregisterCallbackV6(-1) == static_cast<int>(0x80412105));
        Require(sceNetCtlUnregisterCallbackV6(8) == static_cast<int>(0x80412105));
        Require(sceNetCtlUnregisterCallbackV6(3) == 0);
        Require(sceNetCtlRegisterCallbackV6(IgnoreNetCtlEvent, nullptr, &cid) == 0);
        Require(cid == 3);
        for (int i = 0; i < 8; ++i) {
            Require(sceNetCtlUnregisterCallbackV6(i) == 0);
        }
    }
    {
        int cid = -1;
        Require(sceNetCtlRegisterCallback(nullptr, nullptr, &cid) == static_cast<int>(0x80412107));
        Require(sceNetCtlRegisterCallback(IgnoreNetCtlEvent, nullptr, nullptr) == static_cast<int>(0x80412107));
        int cids[8] = {};
        for (int i = 0; i < 8; ++i) {
            Require(sceNetCtlRegisterCallback(IgnoreNetCtlEvent, nullptr, &cids[i]) == 0);
            Require(cids[i] == i);
        }
        Require(sceNetCtlRegisterCallback(IgnoreNetCtlEvent, nullptr, &cid) == static_cast<int>(0x80412103));
        Require(sceNetCtlRegisterCallbackV6(IgnoreNetCtlEvent, nullptr, &cid) == 0);
        Require(sceNetCtlUnregisterCallback(-1) == static_cast<int>(0x80412105));
        Require(sceNetCtlUnregisterCallback(8) == static_cast<int>(0x80412105));
        Require(sceNetCtlUnregisterCallback(3) == 0);
        Require(sceNetCtlRegisterCallback(IgnoreNetCtlEvent, nullptr, &cid) == 0);
        Require(cid == 3);
        for (int i = 0; i < 8; ++i) {
            Require(sceNetCtlUnregisterCallback(i) == 0);
        }
        Require(sceNetCtlUnregisterCallbackV6(0) == 0);
    }
    {
        int cid = -1;
        Require(sceNetCtlRegisterCallbackForNpToolkit(nullptr, nullptr, &cid) == static_cast<int>(0x80412107));
        Require(sceNetCtlRegisterCallbackForNpToolkit(IgnoreNetCtlEvent, nullptr, nullptr) == static_cast<int>(0x80412107));
        int cids[8] = {};
        for (int i = 0; i < 8; ++i) {
            Require(sceNetCtlRegisterCallbackForNpToolkit(IgnoreNetCtlEvent, nullptr, &cids[i]) == 0);
            Require(cids[i] == i);
        }
        Require(sceNetCtlRegisterCallbackForNpToolkit(IgnoreNetCtlEvent, nullptr, &cid) == static_cast<int>(0x80412103));
        Require(sceNetCtlRegisterCallback(IgnoreNetCtlEvent, nullptr, &cid) == 0 && cid == 0);
        Require(sceNetCtlUnregisterCallback(0) == 0);
        Require(sceNetCtlUnregisterCallbackForNpToolkit(-1) == static_cast<int>(0x80412105));
        Require(sceNetCtlUnregisterCallbackForNpToolkit(8) == static_cast<int>(0x80412105));
        Require(sceNetCtlUnregisterCallbackForNpToolkit(3) == 0);
        Require(sceNetCtlRegisterCallbackForNpToolkit(IgnoreNetCtlEvent, nullptr, &cid) == 0);
        Require(cid == 3);
        for (int i = 0; i < 8; ++i) {
            Require(sceNetCtlUnregisterCallbackForNpToolkit(i) == 0);
        }

        NetCtlEventRecord toolkit;
        NetCtlEventRecord plain;
        Require(sceNetCtlRegisterCallbackForNpToolkit(RecordNetCtlEvent, &toolkit, &cid) == 0 && cid == 0);
        Require(sceNetCtlCheckCallback() == 0 && toolkit.calls == 0);
        Require(sceNetCtlCheckCallbackForNpToolkit() == 0);
        Require(toolkit.calls == 1 && toolkit.arg == &toolkit && (toolkit.event == 1 || toolkit.event == 3));
        int current = -1;
        Require(sceNetCtlGetState(&current) == 0 && toolkit.event == (current == 3 ? 3 : 1));
        Require(sceNetCtlCheckCallbackForNpToolkit() == 0 && toolkit.calls == 1);
        int plainCid = -1;
        Require(sceNetCtlRegisterCallback(RecordNetCtlEvent, &plain, &plainCid) == 0);
        Require(sceNetCtlCheckCallbackForNpToolkit() == 0 && plain.calls == 0);
        Require(sceNetCtlCheckCallback() == 0 && plain.calls == 1 && toolkit.calls == 1);
        Require(sceNetCtlUnregisterCallback(plainCid) == 0);
        Require(sceNetCtlUnregisterCallbackForNpToolkit(cid) == 0);
        Require(sceNetCtlRegisterCallbackForNpToolkit(RecordNetCtlEvent, &toolkit, &cid) == 0);
        Require(sceNetCtlCheckCallbackForNpToolkit() == 0 && toolkit.calls == 2);
        Require(sceNetCtlUnregisterCallbackForNpToolkit(cid) == 0);
    }
    CheckPeerSocketTypes();
    if (ipv6Unavailable) {
        std::puts("skipped the IPv6 socket checks, the host has no usable IPv6 loopback");
        return 77;
    }
}
