#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNet/include/Net.hpp"
#ifdef __APPLE__
#define __APPLE_USE_RFC_3542 1
#endif
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#include <windows.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#ifdef __APPLE__
#include <netinet/tcp_fsm.h>
#endif
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <poll.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <thread>
#include <array>
#include <atomic>
#include <cerrno>
#include <climits>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstddef>
#include <cstring>
#include <deque>
#include <future>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <random>
#include <vector>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestHeap.hpp"
#include "prx/libc/include/HostThread.hpp"
#include "prx/libkernel/Socket/include/PendingConnect.hpp"
#include "prx/libkernel/Socket/include/SocketError.hpp"
#include "prx/libkernel/Socket/include/SocketPoll.hpp"
#include "prx/libkernel/Socket/include/SocketRuntime.hpp"
#include "prx/libkernel/Socket/include/SocketOptions.hpp"
#include "prx/libkernel/Socket/include/WindowsPoll.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/Pthread/include/Mutex.hpp"
#include "prx/libkernel/Pthread/include/Cond.hpp"
#include "src/ResolverTestHooks.hpp"
#include "common/DnsOverride.hpp"
#include "src/RecvmsgTestHooks.hpp"
#include <unordered_map>

// Guest socket descriptors retain PS5 semantics while their transport is backed by host sockets.

static_assert(sizeof(NetDhcpOptionInfo) == 24);
static_assert(offsetof(NetDhcpOptionInfo, capacity) == 4);
static_assert(offsetof(NetDhcpOptionInfo, data) == 8);
static_assert(offsetof(NetDhcpOptionInfo, size) == 16);

static_assert(sizeof(NetRoutingAddressParameter) == 8);
static_assert(sizeof(NetRoutingServerParameter) == 20);
static_assert(offsetof(NetRoutingServerParameter, remoteAddresses) == 12);
static_assert(sizeof(NetRoutingRule) == 20);
static_assert(offsetof(NetRoutingRule, firstPort) == 8);
static_assert(offsetof(NetRoutingRule, secondAddress) == 12);
static_assert(offsetof(NetRoutingRule, flags) == 18);
static_assert(sizeof(NetRoutingRuleParameter) == 16);
static_assert(offsetof(NetRoutingRuleParameter, rules) == 8);

static_assert(sizeof(NetDhcpdStartParameter) == 24);
static_assert(offsetof(NetDhcpdStartParameter, maxClients) == 20);
static_assert(sizeof(NetPppoeStartParameter) == 272);
static_assert(offsetof(NetPppoeStartParameter, userName) == 8);
static_assert(offsetof(NetPppoeStartParameter, password) == 136);
static_assert(offsetof(NetPppoeStartParameter, mtu) == 264);
static_assert(offsetof(NetPppoeStartParameter, flags) == 268);

static_assert(sizeof(NetInfoDumpParameter) == 72);
static_assert(offsetof(NetInfoDumpParameter, path) == 8);

static_assert(sizeof(NetResolverConnectOption) == 16);
static_assert(offsetof(NetResolverConnectOption, resolverTimeout) == 4);
static_assert(offsetof(NetResolverConnectOption, resolverRetryCount) == 8);
static_assert(offsetof(NetResolverConnectOption, reserved) == 12);

static_assert(sizeof(NetSyncObject) == 24);

static_assert(sizeof(NetIpv6Address) == 16);

static_assert(sizeof(NetDnsInfo) == 8);
static_assert(sizeof(NetDns6Info) == 32);

static_assert(sizeof(NetIpv6InterfaceAddress) == 20);

namespace {
// FreeBSD errno numbers as reported through sceNetErrnoLoc (SCE_NET_ERROR_* is 0x80410100 + errno).
constexpr int NET_ENOENT = 2;
constexpr int NET_ENXIO = 6;
constexpr int NET_EINTR = 4;
constexpr int NET_EBADF = 9;
constexpr int NET_EACCES = 13;
constexpr int NET_EFAULT = 14;
constexpr int NET_EBUSY = 16;
constexpr int NET_EINVAL = 22;
constexpr int NET_ENOTTY = 25;
constexpr int NET_ENOSPC = 28;
constexpr int NET_EPIPE = 32;
constexpr int NET_EDOM = 33;
constexpr int NET_EAGAIN = 35;
constexpr int NET_EINPROGRESS = 36;
constexpr int NET_EALREADY = 37;
constexpr int NET_ENOTSOCK = 38;
constexpr int NET_EDESTADDRREQ = 39;
constexpr int NET_ENOPROTOOPT = 42;
constexpr int NET_EOPNOTSUPP = 45;
constexpr int NET_EPROTONOSUPPORT = 43;
constexpr int NET_EPROTOTYPE = 41;
constexpr int NET_EAFNOSUPPORT = 47;
constexpr int NET_EADDRINUSE = 48;
constexpr int NET_EADDRNOTAVAIL = 49;
constexpr int NET_ENETUNREACH = 51;
constexpr int NET_ECONNABORTED = 53;
constexpr int NET_EISCONN = 56;
constexpr int NET_ENOTCONN = 57;
constexpr int NET_EMSGSIZE = 40;
constexpr int NET_ETIMEDOUT = 60;
constexpr int NET_ECONNREFUSED = 61;
constexpr int NET_EHOSTUNREACH = 65;
constexpr int NET_ENOTINIT = 200;
constexpr int NET_ENODATA = 0xA4;
constexpr int NET_ERROR_BASE = static_cast<int>(0x80410100u);
constexpr int NET_RESOLVER_EBUSY = 221;
constexpr int NET_ERROR_RESOLVER_ENODNS = static_cast<int>(0x804101E1u);
constexpr int NET_CONFIG_ERROR_INVALID_ADDRESS = static_cast<int>(0x8041130Eu);
constexpr int NET_CONFIG_ERROR_NO_ROUTE = static_cast<int>(0x8041130Cu);
constexpr int NET_ENAMETOOLONG = 63;
constexpr int NET_ERROR_DAEMON_INVALID = static_cast<int>(0x80411506u);
constexpr int NET_ERROR_DAEMON_NOT_STARTED = static_cast<int>(0x8041150Au);
constexpr int NET_ERROR_DUPLICATE_IP_INVALID = static_cast<int>(0x80411A01u);
constexpr int NET_ERROR_DUPLICATE_IP_NOT_STARTED = static_cast<int>(0x80411A03u);
constexpr int NET_ERROR_PPPOE_NOT_STARTED = static_cast<int>(0x80411406u);
constexpr int NET_KERNEL_ERROR_TIMEDOUT = static_cast<int>(0x8002003Cu);
constexpr std::uint32_t NET_ANY_INTERFACE = 0xFFFFFFFFu;
constexpr std::int32_t NET_SHOW_BUFFER_SIZE = 0x2000;
constexpr std::size_t NET_RESOLVER_CONNECTION_FLAGS = 0x1D8;
constexpr int NET_RESOLVER_ABORT_FLAG_NTOA_PRESERVATION = 0x1;
constexpr int NET_RESOLVER_ABORT_FLAG_ATON_PRESERVATION = 0x2;
constexpr std::uint32_t NET_IFF_UP = 0x1;
constexpr std::uint32_t NET_IFF_BROADCAST = 0x2;
constexpr std::uint32_t NET_IFF_LOOPBACK = 0x8;
constexpr std::uint32_t NET_IFF_RUNNING = 0x40;
constexpr std::uint32_t NET_IFF_MULTICAST = 0x8000;
constexpr std::uint32_t NET_IF_LO0 = 0;
constexpr std::uint32_t NET_IFF_LO0_DEFAULT =
    NET_IFF_UP | NET_IFF_LOOPBACK | NET_IFF_RUNNING | NET_IFF_MULTICAST;
constexpr std::array<const char*, 10> NET_INTERFACE_NAMES = {
    "lo0", "eth0", "eth1", "dbg0", "wlan0", "wlan1", "gbe0", "bt0", "phone0", "pppoe0"};

constexpr int NET_AF_INET = 2;
constexpr int NET_AF_INET6 = 28;
constexpr int NET_SOCK_STREAM = 1;
constexpr int NET_SOCK_DGRAM = 2;
constexpr int NET_SOCK_RAW = 3;
constexpr int NET_SOCK_DGRAM_P2P = 6;
constexpr int NET_SOCK_STREAM_P2P = 10;
constexpr int NET_EPOLL_CTL_ADD = 1;
constexpr int NET_EPOLL_CTL_MOD = 2;
constexpr int NET_EPOLL_CTL_DEL = 3;
constexpr std::uint32_t NET_EPOLLIN = 0x1;
constexpr std::uint32_t NET_EPOLLHUP = 0x10;
constexpr std::uint32_t NET_EPOLLDESCID = 0x10000;
constexpr int NET_RESOLVER_ASYNC = 0x1;
constexpr int NET_RESOLVER_START_NTOA_DISABLE_IPADDRESS = 0x10000;
constexpr int NET_SOL_SOCKET = 0xFFFF;
constexpr int NET_IPPROTO_IP = 0;
constexpr int NET_IPPROTO_TCP = 6;
constexpr int NET_IPPROTO_UDP = 17;
constexpr int NET_IPPROTO_IPV6 = 41;
constexpr int NET_TCP_NODELAY = 1;
constexpr int NET_TCP_MAXSEG = 2;
constexpr int NET_TCP_NOPUSH = 4;
constexpr int NET_TCP_NOOPT = 8;
constexpr int NET_TCP_OPTION_80 = 0x80;
constexpr int NET_TF_NOPUSH = 0x1000;
constexpr int NET_TCP_KEEPIDLE = 0x100;
constexpr int NET_TCP_KEEPINTVL = 0x200;
constexpr int NET_TCP_KEEPCNT = 0x400;
constexpr int NET_TF_NODELAY = 4;
constexpr int NET_TCP_MINIMUM_SEGMENT = 216;
constexpr int NET_TCP_DEFAULT_MAXSEG = 536;
constexpr int NET_TCP_DEFAULT_MAXSEG6 = 1220;
constexpr std::uint32_t NET_TCP_TICKS_PER_SECOND = 1000;
constexpr std::uint32_t NET_TCP_DEFAULT_KEEPIDLE = 7200;
constexpr std::uint32_t NET_TCP_DEFAULT_KEEPINTVL = 75;
constexpr std::uint32_t NET_TCP_DEFAULT_KEEPCNT = 8;
constexpr int NET_SO_DEBUG = 0x1;
constexpr int NET_SO_USELOOPBACK = 0x40;
constexpr int NET_SO_TIMESTAMP = 0x400;
constexpr int NET_SO_NOSIGPIPE = 0x800;
constexpr int NET_SO_BINTIME = 0x2000;
constexpr int NET_SO_SNDLOWAT = 0x1003;
constexpr int NET_SO_RCVLOWAT = 0x1004;
constexpr int NET_SO_SNDTIMEO = 0x1005;
constexpr int NET_SO_RCVTIMEO = 0x1006;
constexpr int NET_SO_ERROR = 0x1007;
constexpr int NET_SO_PROTOCOL = 0x1016;
constexpr int NET_SO_NBIO = 0x1200;
constexpr int NET_SS_NBIO = 0x100;
constexpr int NET_SO_REUSEADDR = 0x4;
constexpr int NET_SO_REUSEPORT = 0x200;
constexpr int NET_SO_KEEPALIVE = 0x8;
constexpr int NET_SO_DONTROUTE = 0x10;
constexpr int NET_SO_BROADCAST = 0x20;
constexpr int NET_SO_LINGER = 0x80;
constexpr int NET_SO_ONESBCAST = 0x10000;
constexpr int NET_SO_USECRYPTO = 0x20000;
constexpr int NET_SO_OPTION_1017 = 0x1017;
constexpr int NET_SO_OPTION_1108 = 0x1108;
constexpr int NET_SO_POLICY = 0x1201;
constexpr int NET_SO_OPTION_1202 = 0x1202;
constexpr int NET_SO_OPTION_1203 = 0x1203;
constexpr int NET_SO_USESIGNATURE = 0x40000;
constexpr int NET_SO_OOBINLINE = 0x100;
constexpr int NET_SO_SNDBUF = 0x1001;
constexpr int NET_SO_RCVBUF = 0x1002;
constexpr int NET_SO_SCE_SNDTIMEO = 0x1105;
constexpr int NET_SO_SCE_RCVTIMEO = 0x1106;
constexpr int NET_SO_SCE_CONNECTTIMEO = 0x1109;
constexpr int NET_SO_TYPE = 0x1008;
constexpr int NET_SO_ACCEPTCONN = 0x2;
constexpr int NET_MSG_PEEK = 0x2;
constexpr int NET_MSG_TRUNC = 0x10;
constexpr int NET_MSG_WAITALL = 0x40;
constexpr int NET_MSG_DONTWAIT = 0x80;
constexpr int NET_MSG_NOSIGNAL = 0x20000;
constexpr int NET_UIO_MAXIOV = 1024;
constexpr std::uint32_t NET_CONTROL_MAXIMUM = 2048;
constexpr std::uint32_t NET_CMSG_HEADER_BYTES = 12;
constexpr std::uint32_t NET_CMSG_DATA_OFFSET = 16;
constexpr std::uint32_t NET_CMSG_ALIGNMENT = 8;
constexpr int NET_IP_TOS = 3;
constexpr int NET_IP_SENDSRCADDR = 7;
constexpr int NET_IP_FLOWID = 90;
constexpr int NET_IP_FLOWTYPE = 91;
constexpr int NET_IP_RSSBUCKETID = 92;
constexpr int NET_IPV6_2292PKTINFO = 19;
constexpr int NET_IPV6_2292HOPLIMIT = 20;
constexpr int NET_IPV6_2292NEXTHOP = 21;
constexpr int NET_IPV6_2292HOPOPTS = 22;
constexpr int NET_IPV6_2292DSTOPTS = 23;
constexpr int NET_IPV6_2292RTHDR = 24;
constexpr int NET_IPV6_2292PKTOPTIONS = 25;
constexpr int NET_IPV6_RTHDRDSTOPTS = 35;
constexpr int NET_IPV6_USE_MIN_MTU = 42;
constexpr int NET_IPV6_PKTINFO = 46;
constexpr int NET_IPV6_HOPLIMIT = 47;
constexpr int NET_IPV6_NEXTHOP = 48;
constexpr int NET_IPV6_HOPOPTS = 49;
constexpr int NET_IPV6_DSTOPTS = 50;
constexpr int NET_IPV6_RTHDR = 51;
constexpr int NET_IPV6_TCLASS = 61;
constexpr int NET_IPV6_DONTFRAG = 62;
constexpr int NET_IPV6_PREFER_TEMPADDR = 63;

bool KeptSocketOption(int option) {
    switch (option) {
        case NET_SO_DEBUG: case NET_SO_USELOOPBACK: case NET_SO_TIMESTAMP: case NET_SO_NOSIGPIPE: case NET_SO_BINTIME:
        case NET_SO_SNDLOWAT: case NET_SO_RCVLOWAT: return true;
        default: return false;
    }
}

bool WriteOnlySocketOption(int option) { return option == 0x4000 || option == 0x8000; }

int IgnoredSocketOptionError(int family, int type, int option, int value) {
    if (family != NET_AF_INET || (type != NET_SOCK_STREAM && type != NET_SOCK_DGRAM)) return NET_EOPNOTSUPP;
    if (option == NET_SO_USECRYPTO || option == NET_SO_OPTION_1108) return 0;
    const bool known = option == NET_SO_POLICY || option == NET_SO_OPTION_1203 || option == NET_SO_OPTION_1017;
    if (!known || (value != 0x100 && value != 4 && (value < -1 || value > 2))) return NET_EOPNOTSUPP;
    if (option == NET_SO_POLICY) return value == 0x100 ? NET_EINVAL : 0;
    if (option == NET_SO_OPTION_1203) return value == 1 || value == 2 || value == 4 ? 0 : NET_EINVAL;
    return value >= 0 && value <= 2 ? 0 : NET_EINVAL;
}

bool RawProtocolEntry(int family, int protocol) {
    if (family == NET_AF_INET6) {
        switch (protocol) {
        case 4: case 41: case 43: case 44: case 47: case 58: case 60: case 103: case 255: return true;
        default: return false;
        }
    }
    switch (protocol) {
    case 1: case 2: case 4: case 41: case 46: case 47: case 55: case 97: case 103: case 255: return true;
    default: return false;
    }
}

#ifdef _WIN32
using NativeSocket = SOCKET;
using NativeLength = int;
constexpr NativeSocket INVALID_NATIVE_SOCKET = INVALID_SOCKET;
constexpr int NATIVE_SEND_FLAGS = 0;
bool initialize_sockets() {
    static const int result = [] {
        WSADATA data{};
        return WSAStartup(MAKEWORD(2, 2), &data);
    }();
    return result == 0;
}
void close_socket(NativeSocket socket) { closesocket(socket); }
int net_error(int code) { return GuestSockets::GuestErrorFromHost(code); }
int native_error() { return net_error(WSAGetLastError()); }
#else
using NativeSocket = int;
using NativeLength = socklen_t;
constexpr NativeSocket INVALID_NATIVE_SOCKET = -1;
constexpr int NATIVE_SEND_FLAGS = MSG_NOSIGNAL;
bool initialize_sockets() { return true; }
void close_socket(NativeSocket socket) { ::close(socket); }
int net_error(int code) { return GuestSockets::GuestErrorFromHost(code); }
int native_error() { return net_error(errno); }
#endif

#ifdef _WIN32
int TransferSocketForKernel(KernelSocketPoll::NativeOwner* owner, bool send, void* buffer, int length);
#endif

struct NativeSocketHandle : KernelSocketPoll::NativeOwner {
    NativeSocket value;
    const bool stream;
#ifdef _WIN32
    GuestSockets::LingerValue udpLinger;
#endif
    std::atomic<bool> nonblock{false};
    std::mutex statusMutex;
    std::mutex shutdownMutex;
    int status = 0;
    GuestSockets::SocketOptionState ipOptions;
    std::atomic<int> receiveTimeout{0};
    std::atomic<int> sendTimeout{0};
    std::atomic<int> connectTimeout{0};
    std::atomic<bool> connectExpired{false};
#ifdef __APPLE__
    std::atomic<bool> syntheticConnectExpiry{false};
#endif
    NativeSocketHandle(NativeSocket socket, bool stream) : value(socket), stream(stream) {
#ifdef _WIN32
        transfer = &TransferSocketForKernel;
#endif
    }
    ~NativeSocketHandle() {
        if (value != INVALID_NATIVE_SOCKET) close_socket(value);
    }
};

int ReadGuestAddress(const void* address, std::uint32_t length,
                     std::array<std::uint8_t, sizeof(sockaddr_storage)>& snapshot) {
    if (length > 255) return NET_ENAMETOOLONG;
    if (!address || length < 2) return NET_EINVAL;
    if (!GuestSocketReadGuest_nid_no_patch(snapshot.data(), address, std::min<std::size_t>(length, snapshot.size())))
        return NET_EFAULT;
    return 0;
}

bool guest_to_native_address(const void* address, std::uint32_t length,
                             sockaddr_storage& native, NativeLength& native_length) {
    if (!address || length < 2) return false;
    const auto* bytes = static_cast<const std::uint8_t*>(address);
    if (bytes[1] == NET_AF_INET && length >= 16) {
        auto& v4 = reinterpret_cast<sockaddr_in&>(native);
        v4.sin_family = AF_INET;
        std::memcpy(&v4.sin_port, bytes + 2, 2);
        std::memcpy(&v4.sin_addr, bytes + 4, 4);
        native_length = sizeof(v4);
        return true;
    }
    if (bytes[1] == NET_AF_INET6 && length >= 28) {
        auto& v6 = reinterpret_cast<sockaddr_in6&>(native);
        v6.sin6_family = AF_INET6;
        std::memcpy(&v6.sin6_port, bytes + 2, 2);
        std::memcpy(&v6.sin6_flowinfo, bytes + 4, 4);
        std::memcpy(&v6.sin6_addr, bytes + 8, 16);
        std::memcpy(&v6.sin6_scope_id, bytes + 24, 4);
        native_length = sizeof(v6);
        return true;
    }
    return false;
}

bool native_to_guest_address(const sockaddr_storage& native, void* address, std::uint32_t* length) {
    if (!address || !length) return false;
    if (native.ss_family == AF_UNSPEC) {
        *length = 0;
        return true;
    }
    std::uint8_t bytes[28]{};
    if (native.ss_family == AF_INET) {
        const auto& v4 = reinterpret_cast<const sockaddr_in&>(native);
        bytes[0] = 16;
        bytes[1] = NET_AF_INET;
        std::memcpy(bytes + 2, &v4.sin_port, 2);
        std::memcpy(bytes + 4, &v4.sin_addr, 4);
    } else if (native.ss_family == AF_INET6) {
        const auto& v6 = reinterpret_cast<const sockaddr_in6&>(native);
        bytes[0] = 28;
        bytes[1] = NET_AF_INET6;
        std::memcpy(bytes + 2, &v6.sin6_port, 2);
        std::memcpy(bytes + 4, &v6.sin6_flowinfo, 4);
        std::memcpy(bytes + 8, &v6.sin6_addr, 16);
        std::memcpy(bytes + 24, &v6.sin6_scope_id, 4);
    } else {
        return false;
    }
    const auto copied = std::min<std::uint32_t>(*length, bytes[0]);
    std::memcpy(address, bytes, copied);
    *length = copied;
    return true;
}

struct Sock {
    int family = 0;
    int type = 0;
    int guestType = 0;
    int protocol = 0;
    std::shared_ptr<NativeSocketHandle> native;
    bool bound = false;
    bool listening = false;
    bool connectAttempted = false;
#if defined(_WIN32) || defined(__linux__)
    bool connectPending = false;
#endif
#ifdef _WIN32
    bool connectRefused = false;
#endif
#ifdef __linux__
    int connectsInHost = 0;
    std::uint64_t connectAttempt = 0;
#endif
    bool aborted = false;
    std::uint32_t aborts = 0;
    bool unboundReceiveStopped = false;
    bool oobInline = false;
    int reported_error = 0;
    int onesbcast = 0;
    bool useCrypto = false;
    bool useSignature = false;
    std::uint16_t peerVport = 0;
    int reuseFlags = 0;
    int routingFlags = 0;
    int keepalive = 0;
    int tcpMaximumSegment = NET_TCP_DEFAULT_MAXSEG;
    std::uint32_t tcpKeepIdle = 0;
    std::uint32_t tcpKeepInterval = 0;
    std::uint32_t tcpKeepCount = 0;
    int listenBacklog = 0;
    int pendingAccepts = 0;
    std::string name;
};

bool IsPeerSocket(const Sock& socket) {
    return socket.guestType == NET_SOCK_DGRAM_P2P || socket.guestType == NET_SOCK_STREAM_P2P;
}

#ifdef _WIN32
struct HostMutex {
    SRWLOCK native = SRWLOCK_INIT;

    HostMutex() = default;
    HostMutex(const HostMutex&) = delete;
    HostMutex& operator=(const HostMutex&) = delete;

    void lock() { AcquireSRWLockExclusive(&native); }
    void unlock() { ReleaseSRWLockExclusive(&native); }
};
#else
using HostMutex = std::mutex;
#endif

class HostCondition {
public:
    HostCondition() = default;
    HostCondition(const HostCondition&) = delete;
    HostCondition& operator=(const HostCondition&) = delete;

    void NotifyAll() {
#ifdef _WIN32
        WakeAllConditionVariable(&native);
#else
        native.notify_all();
#endif
    }

    void WaitUntil(std::unique_lock<HostMutex>& lock, std::chrono::steady_clock::time_point deadline) {
#ifdef _WIN32
        const auto now = std::chrono::steady_clock::now();
        if (deadline <= now) return;
        const auto milliseconds = std::chrono::ceil<std::chrono::milliseconds>(deadline - now).count();
        if (!SleepConditionVariableSRW(&native, &lock.mutex()->native, static_cast<DWORD>(milliseconds), 0) &&
            GetLastError() != ERROR_TIMEOUT)
            throw std::runtime_error("sceNetEpollWait: native condition wait failed");
#else
        native.wait_until(lock, deadline);
#endif
    }

private:
#ifdef _WIN32
    CONDITION_VARIABLE native = CONDITION_VARIABLE_INIT;
#else
    std::condition_variable native;
#endif
};

template <class K, class V>
class FlatSortedMap {
public:
    using Entry = std::pair<K, V>;
    using iterator = typename std::vector<Entry>::iterator;
    using const_iterator = typename std::vector<Entry>::const_iterator;

    bool empty() const noexcept { return items_.empty(); }
    std::size_t size() const noexcept { return items_.size(); }
    void clear() noexcept { items_.clear(); }
    iterator begin() noexcept { return items_.begin(); }
    iterator end() noexcept { return items_.end(); }
    const_iterator begin() const noexcept { return items_.begin(); }
    const_iterator end() const noexcept { return items_.end(); }

    iterator lower_bound(const K& key) {
        return std::lower_bound(items_.begin(), items_.end(), key, [](const Entry& a, const K& b) { return a.first < b; });
    }

    const_iterator lower_bound(const K& key) const {
        return std::lower_bound(items_.begin(), items_.end(), key, [](const Entry& a, const K& b) { return a.first < b; });
    }

    iterator find(const K& key) {
        if (items_.size() <= 16) {
            for (auto it = items_.begin(); it != items_.end(); ++it) {
                if (it->first == key) return it;
                if (key < it->first) return items_.end();
            }
            return items_.end();
        }
        auto it = lower_bound(key);
        return (it != items_.end() && it->first == key) ? it : items_.end();
    }

    const_iterator find(const K& key) const {
        if (items_.size() <= 16) {
            for (auto it = items_.begin(); it != items_.end(); ++it) {
                if (it->first == key) return it;
                if (key < it->first) return items_.end();
            }
            return items_.end();
        }
        auto it = lower_bound(key);
        return (it != items_.end() && it->first == key) ? it : items_.end();
    }

    std::size_t count(const K& key) const { return find(key) != items_.end() ? 1u : 0u; }
    bool contains(const K& key) const { return find(key) != items_.end(); }

    V& at(const K& key) {
        auto it = find(key);
        if (it == items_.end()) throw std::out_of_range("FlatSortedMap::at");
        return it->second;
    }

    const V& at(const K& key) const {
        auto it = find(key);
        if (it == items_.end()) throw std::out_of_range("FlatSortedMap::at");
        return it->second;
    }

    V& operator[](const K& key) {
        auto it = lower_bound(key);
        if (it == items_.end() || it->first != key) it = items_.emplace(it, key, V{});
        return it->second;
    }

    V& operator[](K&& key) {
        auto it = lower_bound(key);
        if (it == items_.end() || it->first != key) it = items_.emplace(it, std::move(key), V{});
        return it->second;
    }

    template <class M>
    std::pair<iterator, bool> insert_or_assign(const K& key, M&& obj) {
        auto it = lower_bound(key);
        if (it != items_.end() && it->first == key) {
            it->second = std::forward<M>(obj);
            return {it, false};
        }
        it = items_.emplace(it, key, std::forward<M>(obj));
        return {it, true};
    }

    template <class... Args>
    std::pair<iterator, bool> emplace(const K& key, Args&&... args) {
        auto it = lower_bound(key);
        if (it != items_.end() && it->first == key) return {it, false};
        it = items_.emplace(it, key, V(std::forward<Args>(args)...));
        return {it, true};
    }

    iterator erase(const_iterator it) { return items_.erase(it); }

    std::size_t erase(const K& key) {
        auto it = find(key);
        if (it == items_.end()) return 0u;
        items_.erase(it);
        return 1u;
    }

private:
    std::vector<Entry> items_;
};

template <class T>
class FlatSortedSet {
public:
    using const_iterator = typename std::vector<T>::const_iterator;

    bool empty() const noexcept { return items_.empty(); }
    std::size_t size() const noexcept { return items_.size(); }
    void clear() noexcept { items_.clear(); }
    const_iterator begin() const noexcept { return items_.begin(); }
    const_iterator end() const noexcept { return items_.end(); }

    const_iterator find(const T& key) const {
        if (items_.size() <= 16) {
            for (auto it = items_.begin(); it != items_.end(); ++it) {
                if (*it == key) return it;
                if (key < *it) return items_.end();
            }
            return items_.end();
        }
        auto it = std::lower_bound(items_.begin(), items_.end(), key);
        return (it != items_.end() && *it == key) ? it : items_.end();
    }

    std::size_t count(const T& key) const { return find(key) != items_.end() ? 1u : 0u; }

    std::pair<const_iterator, bool> insert(const T& value) {
        auto it = std::lower_bound(items_.begin(), items_.end(), value);
        if (it != items_.end() && *it == value) return {it, false};
        it = items_.insert(it, value);
        return {it, true};
    }

    std::size_t erase(const T& value) {
        auto it = find(value);
        if (it == items_.end()) return 0u;
        items_.erase(it);
        return 1u;
    }

private:
    std::vector<T> items_;
};

HostMutex g_mutex;
HostCondition g_cv;
FlatSortedMap<int, Sock> g_socks;
FlatSortedSet<int> g_epolls;
FlatSortedMap<int, std::string> g_epoll_names;
using EpollRegistrations = FlatSortedMap<int, std::shared_ptr<const NetEpollEvent>>;
FlatSortedMap<int, EpollRegistrations> g_epoll_socks;
FlatSortedMap<int, int> g_epoll_last_reported;
FlatSortedSet<int> g_epoll_aborted;
FlatSortedMap<int, std::size_t> g_pools;

bool IsPeerDescriptor(int s) {
    std::lock_guard lk(g_mutex);
    const auto it = g_socks.find(s);
    return it != g_socks.end() && IsPeerSocket(it->second);
}

struct LookupGeneration {
    std::uint64_t identity = 0;
    std::uint64_t aborts = 0;
    std::shared_ptr<std::atomic<std::uint64_t>> abortCount;

    bool Aborted() const { return abortCount && *abortCount != aborts; }
};

struct HostLookup {
    int result = 0;
    std::vector<std::array<std::uint8_t, 16>> addresses;
};

struct PendingLookup {
    std::future<HostLookup> found;
    void* address = nullptr;
};

struct Resolver {
    std::uint64_t identity = 0;
    int error = 0;
    int running = 0;
    std::shared_ptr<std::atomic<std::uint64_t>> aborts = std::make_shared<std::atomic<std::uint64_t>>(0);
    bool abort_ntoa = false;
    bool abort_aton = false;
    std::uint64_t completions = 0;
    bool hangup = false;
    std::shared_ptr<PendingLookup> pending;
};
FlatSortedMap<int, Resolver> g_resolvers;
std::uint64_t g_nextResolverIdentity = 1;
FlatSortedMap<int, FlatSortedMap<int, std::uint64_t>> g_epoll_resolvers_reported;
int g_next_epoll = 0x4000;
int g_next_pool = 1;
constexpr int NET_RESOLVER_ID_FIRST = 1024;
constexpr int NET_RESOLVER_ID_END = 0x4000;
bool g_net_inited = false;
bool g_net_init_param_set = false;
std::array<std::uint8_t, 32> g_net_init_param{};
std::atomic<GuestSceNetTest::ResolverLookup> g_resolverLookupForTests{nullptr};
std::atomic<GuestSceNetTest::ConnectStart> g_connectStartForTests{nullptr};
std::atomic<GuestSceNetTest::ConnectStart> g_sendPolledForTests{nullptr};
std::atomic<GuestSceNetTest::ConnectStart> g_sendStartForTests{nullptr};
std::atomic<GuestSceNetTest::ConnectStart> g_shutdownStartForTests{nullptr};
std::atomic<GuestSceNetTest::ResolverReverseLookup> g_resolverReverseLookupForTests{nullptr};
std::atomic<GuestSceNetTest::ReceivePeerOverride> g_receivePeerOverrideForTests{nullptr};
std::atomic<std::uint32_t> g_lo0_flags{NET_IFF_LO0_DEFAULT};

int* errno_slot() {
    static thread_local int e = 0;
    return &e;
}

extern "C" std::size_t NetCtlHostDnsServers_nid_no_patch(std::uint32_t* servers, std::size_t capacity);
extern "C" bool NetCtlHostIpv4Address_nid_no_patch(std::uint32_t* address, std::uint32_t* netmask, std::uint32_t* mtu);
extern "C" bool NetCtlHostIpv4Gateway_nid_no_patch(std::uint32_t* gateway);
extern "C" void NetCtlHostTraffic_nid_no_patch(std::uint64_t* sent, std::uint64_t* received);

std::mutex g_dnsLock;
bool g_dnsOverridden = false;
NetDnsInfo g_dnsOverride{};
NetDns6Info g_dns6Override{};

bool IsZeroAddress(const NetIpv6Address& address) {
    return std::all_of(std::begin(address.bytes), std::end(address.bytes), [](std::uint8_t byte) { return byte == 0; });
}

void set_errno(int err) {
    *errno_slot() = err;
    *__error_nid_postfix() = err;
}

int fail(int err) {
    set_errno(err);
    return NET_ERROR_BASE | err;
}

bool kernel_socket(int s) {
    {
        std::lock_guard lk(g_mutex);
        if (g_socks.count(s) != 0) return false;
    }
    return GuestSocketIsOpen_nid_no_patch(s);
}

static_assert(sizeof(NetMsghdr) == sizeof(GuestMsghdr) && offsetof(NetMsghdr, iov) == offsetof(GuestMsghdr, iov) &&
    offsetof(NetMsghdr, control) == offsetof(GuestMsghdr, control) && offsetof(NetMsghdr, flags) == offsetof(GuestMsghdr, flags));

template<typename TResult>
TResult kernel_result(TResult result) {
    return result < 0 ? fail(*__error_nid_postfix()) : result;
}

int fail_with_status(int result) {
    set_errno((result & 0xFF00) == 0x100 ? result & 0xFF : 205);
    return result;
}

bool net_initialized() {
    std::lock_guard lk(g_mutex);
    return g_net_inited;
}

std::array<NetSyncObject, 5> g_net_syncs{};
bool g_net_syncs_created = false;

template <typename T>
T* SyncField(NetSyncObject* sync, std::size_t offset) {
    return reinterpret_cast<T*>(reinterpret_cast<std::uint8_t*>(sync) + offset);
}

bool ReadSyncSignals(NetSyncObject* sync, std::uint32_t& signals) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&signals, SyncField<std::uint32_t>(sync, offsetof(NetSyncObject, signals)), sizeof(signals));
    errno = savedErrno;
    return copied;
}

bool WriteSyncSignals(NetSyncObject* sync, std::uint32_t signals) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(SyncField<std::uint32_t>(sync, offsetof(NetSyncObject, signals)), &signals, sizeof(signals));
    errno = savedErrno;
    return copied;
}

int create_sync(NetSyncObject* sync, std::uint32_t signals, const char* name) {
    auto* mutex = SyncField<PthreadMutex>(sync, offsetof(NetSyncObject, mutex));
    auto* condition = SyncField<PthreadCond>(sync, offsetof(NetSyncObject, condition));
    const PthreadMutex emptyMutex = nullptr;
    if (!GuestCopyOut_nid_no_patch(mutex, &emptyMutex, sizeof(emptyMutex))) return -NET_EFAULT;
    int result = scePthreadMutexInit(mutex, nullptr, name);
    if (result < 0) return result;
    const PthreadCond emptyCondition = nullptr;
    if (!GuestCopyOut_nid_no_patch(condition, &emptyCondition, sizeof(emptyCondition))) {
        scePthreadMutexDestroy(mutex);
        return -NET_EFAULT;
    }
    result = scePthreadCondInit(condition, nullptr, name);
    if (result < 0) {
        scePthreadMutexDestroy(mutex);
        return result;
    }
    if (!WriteSyncSignals(sync, signals)) {
        scePthreadCondDestroy(condition);
        scePthreadMutexDestroy(mutex);
        return -NET_EFAULT;
    }
    return 0;
}

void destroy_sync(NetSyncObject* sync) {
    scePthreadCondDestroy(SyncField<PthreadCond>(sync, offsetof(NetSyncObject, condition)));
    scePthreadMutexDestroy(SyncField<PthreadMutex>(sync, offsetof(NetSyncObject, mutex)));
}

int create_net_syncs() {
    static constexpr std::array<const char*, 5> names = {"SceNetDhcpSync", "SceNetDhcpdSync", "SceNetDupIpDetSync", "SceNetAddrconfig6Sync", "SceNetInfoSync"};
    if (g_net_syncs_created) return 0;
    for (std::size_t created = 0; created < names.size(); ++created) {
        const int result = create_sync(&g_net_syncs[created], 1, names[created]);
        if (result >= 0) continue;
        while (created-- > 0) destroy_sync(&g_net_syncs[created]);
        return result;
    }
    g_net_syncs_created = true;
    return 0;
}

std::optional<std::uint32_t> HostInterfaceByRole(bool loopback) {
#ifdef _WIN32
    const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG size = 0;
    if (GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, nullptr, &size) != ERROR_BUFFER_OVERFLOW) return std::nullopt;
    std::vector<std::uint8_t> storage(size);
    auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data());
    if (GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, adapters, &size) != NO_ERROR) return std::nullopt;
    std::optional<std::uint32_t> primary;
    for (auto* adapter = adapters; adapter != nullptr; adapter = adapter->Next) {
        if (adapter->IfIndex == 0) continue;
        if (adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) {
            if (loopback) return static_cast<std::uint32_t>(adapter->IfIndex);
            continue;
        }
        if (!primary && adapter->OperStatus == IfOperStatusUp && adapter->FirstUnicastAddress != nullptr)
            primary = static_cast<std::uint32_t>(adapter->IfIndex);
    }
    return loopback ? std::nullopt : primary;
#else
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return std::nullopt;
    std::uint32_t loop = 0;
    std::optional<std::uint32_t> primary;
    for (auto* item = list; item != nullptr; item = item->ifa_next) {
        if (item->ifa_name == nullptr || !(item->ifa_flags & IFF_UP)) continue;
        const unsigned int index = if_nametoindex(item->ifa_name);
        if (index == 0) continue;
        if ((item->ifa_flags & IFF_LOOPBACK) != 0) {
            if (loop == 0) loop = index;
            continue;
        }
        if (!primary && item->ifa_addr != nullptr &&
            (item->ifa_addr->sa_family == AF_INET || item->ifa_addr->sa_family == AF_INET6))
            primary = static_cast<std::uint32_t>(index);
    }
    freeifaddrs(list);
    if (loopback) return loop == 0 ? std::nullopt : std::optional<std::uint32_t>(loop);
    return primary;
#endif
}

std::optional<std::uint32_t> HostInterfaceIndex(std::uint32_t interfaceId) {
    if (interfaceId >= NET_INTERFACE_NAMES.size()) return std::nullopt;
    if (interfaceId == 0) return HostInterfaceByRole(true);
    if (interfaceId == 1) return HostInterfaceByRole(false);
    const unsigned int index = if_nametoindex(NET_INTERFACE_NAMES[interfaceId]);
    return index == 0 ? std::nullopt : std::optional<std::uint32_t>(index);
}

void* APS5_VABI RunNetThread(void* param) {
    const auto* thread = static_cast<const NetThreadParameter*>(param);
    thread->entry(thread->arg);
    return nullptr;
}

int set_native_nonblock(NativeSocket native, bool enabled) {
#ifdef _WIN32
    static_cast<void>(native);
    static_cast<void>(enabled);
#else
    const int old_flags = fcntl(native, F_GETFL, 0);
    if (old_flags < 0 || fcntl(native, F_SETFL, enabled ? old_flags | O_NONBLOCK : old_flags & ~O_NONBLOCK) != 0) return native_error();
#endif
    return 0;
}

int set_native_timeout(NativeSocket native, int optname, std::int64_t microseconds) {
    const int native_option = optname == NET_SO_RCVTIMEO ? SO_RCVTIMEO : SO_SNDTIMEO;
#ifdef _WIN32
    const std::int64_t milliseconds = (microseconds + 999) / 1000;
    const DWORD timeout_ms = milliseconds > static_cast<std::int64_t>(MAXDWORD) ? MAXDWORD : static_cast<DWORD>(milliseconds);
    return ::setsockopt(native, SOL_SOCKET, native_option, reinterpret_cast<const char*>(&timeout_ms), sizeof(timeout_ms));
#else
    timeval timeout{};
    timeout.tv_sec = static_cast<time_t>(microseconds / 1000000);
    timeout.tv_usec = static_cast<suseconds_t>(microseconds % 1000000);
    return ::setsockopt(native, SOL_SOCKET, native_option, &timeout, sizeof(timeout));
#endif
}

int set_kernel_timeout(int descriptor, int optname, const void* value, std::uint32_t length) {
    KernelTimeval timeout{};
    if (value == nullptr && length != 0) return NET_EFAULT;
    if (length < sizeof(timeout)) return NET_EINVAL;
    if (!GuestCopyIn_nid_no_patch(&timeout, value, sizeof(timeout))) return NET_EFAULT;
    if (timeout.tv_sec < 0 || timeout.tv_usec < 0 || timeout.tv_usec >= 1000000) return NET_EDOM;
    const std::int64_t microseconds = std::min<std::int64_t>(timeout.tv_sec, INT32_MAX) * 1000000 + timeout.tv_usec;
    Sock socket;
    {
        std::lock_guard lk(g_mutex);
        const auto it = g_socks.find(descriptor);
        if (it == g_socks.end()) return NET_EBADF;
        socket = it->second;
    }
    if (set_native_timeout(socket.native->value, optname, microseconds) != 0) return native_error();
    std::lock_guard lk(g_mutex);
    const auto it = g_socks.find(descriptor);
    if (it != g_socks.end()) {
        const int stored = static_cast<int>(std::min<std::int64_t>(microseconds, INT_MAX));
        if (optname == NET_SO_RCVTIMEO) it->second.native->receiveTimeout = stored;
        else it->second.native->sendTimeout = stored;
    }
    return 0;
}

void finish_async_lookup(Resolver& resolver, int error) {
    resolver.error = error;
    resolver.hangup = error == (NET_ERROR_BASE | NET_EINTR);
    ++resolver.completions;
    g_cv.NotifyAll();
}

void deliver_async_lookup(Resolver& resolver) {
    if (!resolver.pending || !resolver.pending->found.valid() || resolver.pending->found.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    const auto pending = std::move(resolver.pending);
    const auto lookup = pending->found.get();
    int error = 0;
    if (lookup.result != 0 || lookup.addresses.empty()) error = NET_ERROR_RESOLVER_ENODNS;
    else if (!GuestCopyOut_nid_no_patch(pending->address, lookup.addresses.front().data(), sizeof(std::uint32_t))) error = NET_ERROR_BASE | NET_EFAULT;
    finish_async_lookup(resolver, error);
}

int begin_lookup(int rid, bool Resolver::*preservedAbort, LookupGeneration& generation) {
    std::lock_guard lk(g_mutex);
    const auto resolver = g_resolvers.find(rid);
    if (resolver == g_resolvers.end()) return fail(NET_EBADF);
    deliver_async_lookup(resolver->second);
    if (resolver->second.pending) return fail(NET_RESOLVER_EBUSY);
    generation = {resolver->second.identity, *resolver->second.aborts, resolver->second.aborts};
    if (std::exchange(resolver->second.*preservedAbort, false)) {
        resolver->second.error = NET_ERROR_BASE | NET_EINTR;
        return fail(NET_EINTR);
    }
    ++resolver->second.running;
    return 0;
}

int end_lookup(int rid, const LookupGeneration& generation, int error) {
    std::lock_guard lk(g_mutex);
    if (generation.Aborted()) error = fail(NET_EINTR);
    const auto resolver = g_resolvers.find(rid);
    if (resolver == g_resolvers.end() || resolver->second.identity != generation.identity) return error;
    --resolver->second.running;
    resolver->second.error = error;
    return error;
}

template<class TWork>
auto start_lookup(TWork work) -> std::future<decltype(work())> {
    const auto task = std::make_shared<std::packaged_task<decltype(work())()>>(std::move(work));
    auto found = task->get_future();
    try {
        Libc::StartDetachedHostThread([task] { (*task)(); });
    } catch (const std::system_error&) {
        (*task)();
    }
    return found;
}

template<class TWork>
auto run_abortable_lookup(const LookupGeneration& generation, TWork work) -> std::optional<decltype(work())> {
    constexpr auto slice = std::chrono::milliseconds(10);
    auto found = start_lookup(std::move(work));
    while (found.wait_for(slice) == std::future_status::timeout) {
        if (generation.Aborted()) return std::nullopt;
#ifdef _WIN32
        KernelReapRaisedDeliveries_nid_no_patch();
#endif
    }
    return found.get();
}

int complete_async_lookup(int rid, const LookupGeneration& generation, int error) {
    std::lock_guard lk(g_mutex);
    const auto resolver = g_resolvers.find(rid);
    if (resolver == g_resolvers.end() || resolver->second.identity != generation.identity) return error;
    finish_async_lookup(resolver->second, error);
    return 0;
}

void log_soft(const char* func, const char* what) {
    static std::mutex mtx;
    static FlatSortedMap<std::string, int> hits;
    std::lock_guard<std::mutex> lk(mtx);
    if (++hits[func] > 3) {
        return;
    }
    std::fprintf(stderr, "[SOFT-NET] %s -> %s\n", func, what);
    std::fflush(stderr);
}

std::uint16_t swap16(std::uint16_t v) { return static_cast<std::uint16_t>((v << 8) | (v >> 8)); }
std::uint32_t swap32(std::uint32_t v) {
    return (v << 24) | ((v & 0xFF00u) << 8) | ((v >> 8) & 0xFF00u) | (v >> 24);
}

std::uint64_t swap64(std::uint64_t v) {
    return (v << 56) | ((v & 0xFF00u) << 40) | ((v & 0xFF0000u) << 24) | ((v & 0xFF000000u) << 8) |
        ((v >> 8) & 0xFF000000u) | ((v >> 24) & 0xFF0000u) | ((v >> 40) & 0xFF00u) | (v >> 56);
}

static_assert(sizeof(NetMsghdr) == 48 && offsetof(NetMsghdr, iov) == 16 && offsetof(NetMsghdr, control) == 32 &&
    offsetof(NetMsghdr, flags) == 44);

int timeout_option(int optname) {
    if (optname == NET_SO_SCE_SNDTIMEO) return NET_SO_SNDTIMEO;
    if (optname == NET_SO_SCE_RCVTIMEO) return NET_SO_RCVTIMEO;
    return optname;
}

#ifndef _WIN32
constexpr int CONNECT_EXPIRED = -1;

#ifdef __APPLE__
struct GuestLoopbackHolder {
    bool holding = false;
    bool listening = false;
    int descriptor = -1;
};

GuestLoopbackHolder GuestLoopbackSocket(const sockaddr_storage& target) {
    const bool v4 = target.ss_family == AF_INET;
    if (!v4 && target.ss_family != AF_INET6) return {};
    if (v4) {
        if ((ntohl(reinterpret_cast<const sockaddr_in*>(&target)->sin_addr.s_addr) >> 24) != 127) return {};
    } else if (!IN6_IS_ADDR_LOOPBACK(&reinterpret_cast<const sockaddr_in6*>(&target)->sin6_addr)) {
        return {};
    }
    const std::uint16_t port = v4 ? reinterpret_cast<const sockaddr_in*>(&target)->sin_port
                                  : reinterpret_cast<const sockaddr_in6*>(&target)->sin6_port;
    if (port == 0) return {};
    GuestLoopbackHolder holder;
    std::lock_guard lk(g_mutex);
    for (const auto& entry : g_socks) {
        const Sock& candidate = entry.second;
        if (!candidate.bound || candidate.type != NET_SOCK_STREAM) continue;
        if (candidate.family != (v4 ? NET_AF_INET : NET_AF_INET6)) continue;
        sockaddr_storage local{};
        NativeLength length = sizeof(local);
        if (::getsockname(candidate.native->value, reinterpret_cast<sockaddr*>(&local), &length) != 0) continue;
        std::uint16_t boundPort = 0;
        bool wildcard = false;
        bool loopback = false;
        if (v4) {
            boundPort = reinterpret_cast<const sockaddr_in*>(&local)->sin_port;
            wildcard = reinterpret_cast<const sockaddr_in*>(&local)->sin_addr.s_addr == htonl(INADDR_ANY);
            loopback = (ntohl(reinterpret_cast<const sockaddr_in*>(&local)->sin_addr.s_addr) >> 24) == 127;
        } else {
            boundPort = reinterpret_cast<const sockaddr_in6*>(&local)->sin6_port;
            wildcard = IN6_IS_ADDR_UNSPECIFIED(&reinterpret_cast<const sockaddr_in6*>(&local)->sin6_addr);
            loopback = IN6_IS_ADDR_LOOPBACK(&reinterpret_cast<const sockaddr_in6*>(&local)->sin6_addr);
        }
        if (boundPort != port || (!wildcard && !loopback)) continue;
        holder.holding = true;
        holder.listening = candidate.listening;
        holder.descriptor = entry.first;
        if (candidate.listening) break;
    }
    return holder;
}

void NoteGuestListenerConnect(int listener) {
    std::lock_guard lk(g_mutex);
    const auto it = g_socks.find(listener);
    if (it != g_socks.end() && it->second.listening) ++it->second.pendingAccepts;
}
#endif

int connect_within(NativeSocket native, const sockaddr* address, NativeLength length, int microseconds) {
    const int flags = fcntl(native, F_GETFL, 0);
    if (flags < 0 || fcntl(native, F_SETFL, flags | O_NONBLOCK) != 0) return native_error();
    int error = ::connect(native, address, length) == 0 ? 0 : errno;
    if (error == EINPROGRESS) {
        pollfd descriptor{native, POLLOUT, 0};
        const int ready = ::poll(&descriptor, 1, static_cast<int>((static_cast<std::int64_t>(microseconds) + 999) / 1000));
        NativeLength size = sizeof(error);
        if (ready < 0 || (ready > 0 && ::getsockopt(native, SOL_SOCKET, SO_ERROR, &error, &size) != 0)) error = errno;
        else if (ready == 0) error = CONNECT_EXPIRED;
    }
    fcntl(native, F_SETFL, flags);
    return error == 0 || error == CONNECT_EXPIRED ? error : net_error(error);
}
#endif

#ifdef _WIN32
constexpr int CONNECT_ENDED = -2;

bool socket_ended(int s, const Sock& socket) {
    std::lock_guard lock(g_mutex);
    const auto current = g_socks.find(s);
    return current == g_socks.end() || current->second.native != socket.native || current->second.aborts != socket.aborts;
}

int wait_for_connect(int s, const Sock& socket, int microseconds) {
    const NativeSocket native = socket.native->value;
    constexpr std::int64_t slice = 10000;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::microseconds(microseconds);
    for (;;) {
        fd_set writable;
        fd_set failed;
        FD_ZERO(&writable);
        FD_ZERO(&failed);
        FD_SET(native, &writable);
        FD_SET(native, &failed);
        std::int64_t wait = slice;
        if (microseconds > 0) wait = std::clamp<std::int64_t>(std::chrono::ceil<std::chrono::microseconds>(deadline - std::chrono::steady_clock::now()).count(), 0, slice);
        const timeval limit{0, static_cast<long>(wait)};
        const int ready = ::select(0, nullptr, &writable, &failed, &limit);
        if (ready != 0 || wait == 0) return ready;
        if (socket_ended(s, socket)) return CONNECT_ENDED;
        KernelReapRaisedDeliveries_nid_no_patch();
    }
}

short closed_stream_events(int type, const KernelSocketPoll::NativeOwner& owner, short native, short requested) {
    if (type != NET_SOCK_STREAM || (native & (POLLHUP | POLLERR)) != POLLHUP) return native;
    native = static_cast<short>(native | (requested & POLLRDNORM));
    return (owner.shutdownFlags.load() & KernelSocketPoll::SendShut) ? native : static_cast<short>(native & ~POLLHUP);
}

short receive_shut_events(NativeSocket socket, const KernelSocketPoll::NativeOwner& owner, short native, short requested) {
    if ((requested & POLLRDNORM) == 0 || (native & POLLNVAL) != 0 || (owner.shutdownFlags.load() & KernelSocketPoll::ReceiveShut) == 0) return native;
    BOOL listening = FALSE;
    int size = sizeof(listening);
    if (::getsockopt(socket, SOL_SOCKET, SO_ACCEPTCONN, reinterpret_cast<char*>(&listening), &size) == 0 && listening) return native;
    return static_cast<short>(native | POLLRDNORM);
}
#elif defined(__APPLE__)
short closed_stream_events(int type, const KernelSocketPoll::NativeOwner& owner, short native, short requested) {
    if (type != NET_SOCK_STREAM || (native & (POLLHUP | POLLERR)) != POLLHUP || (owner.shutdownFlags.load() & KernelSocketPoll::SendShut)) return native;
    return static_cast<short>((native & ~POLLHUP) | (requested & POLLOUT));
}
#endif

std::int64_t message_length(const NetMsghdr* message) {
    if (!message) return fail(NET_EFAULT);
    if (message->iov_length < 0 || message->iov_length > NET_UIO_MAXIOV) return fail(NET_EMSGSIZE);
    if (message->iov_length && !message->iov) return fail(NET_EFAULT);
    std::uint64_t total = 0;
    for (int i = 0; i < message->iov_length; ++i) {
        const auto& entry = message->iov[i];
        if (!entry.base && entry.length) return fail(NET_EFAULT);
        if (entry.length > INT_MAX - total) return fail(NET_EINVAL);
        total += entry.length;
    }
    return static_cast<std::int64_t>(total);
}

bool message_flags_supported(int flags, int accepted) {
    return (flags & ~accepted) == 0;
}

#ifdef _WIN32
bool receive_shut_down(const Sock& socket) {
    return WSAGetLastError() == WSAESHUTDOWN && (socket.native->shutdownFlags.load() & KernelSocketPoll::ReceiveShut) != 0;
}
#endif

template <typename TOperation>
auto native_transfer(const NativeSocketHandle& socket, int flags, bool send, TOperation operation, bool timed = true, int length = 0,
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now()) {
#ifdef _WIN32
    using Result = decltype(operation(0, flags));
    const bool nonblocking = (flags & NET_MSG_DONTWAIT) != 0 || socket.nonblock.load();
    const int completeLength = send && socket.stream && !nonblocking ? length : 0;
    const int timeout = timed ? (send ? socket.sendTimeout.load() : socket.receiveTimeout.load()) : 0;
    const auto deadline = timeout > 0 ? started + std::chrono::microseconds(timeout)
        : std::chrono::steady_clock::time_point::max();
    int transferred = 0;
    for (;;) {
        const auto result = operation(transferred, flags);
        if (result != static_cast<Result>(-1)) {
            if (completeLength == 0) return result;
            transferred += static_cast<int>(result);
            if (transferred == completeLength || result == 0) return static_cast<Result>(transferred);
        } else if (WSAGetLastError() != WSAEWOULDBLOCK || nonblocking) {
            return transferred > 0 ? static_cast<Result>(transferred) : result;
        }
        int milliseconds = 10;
        if (timeout > 0) {
            const auto remaining = deadline - std::chrono::steady_clock::now();
            if (remaining <= std::chrono::steady_clock::duration::zero()) {
                WSASetLastError(send && completeLength == 0 ? WSAETIMEDOUT : WSAEWOULDBLOCK);
                return transferred > 0 ? static_cast<Result>(transferred) : static_cast<Result>(-1);
            }
            milliseconds = static_cast<int>(std::min<std::int64_t>(std::chrono::ceil<std::chrono::milliseconds>(remaining).count(), milliseconds));
        }
        WSAPOLLFD descriptor{};
        descriptor.fd = socket.value;
        descriptor.events = send ? POLLWRNORM : POLLRDNORM;
        const int ready = WSAPoll(&descriptor, 1, milliseconds);
        if (ready < 0) return transferred > 0 ? static_cast<Result>(transferred) : static_cast<Result>(-1);
        if (ready == 0) KernelReapRaisedDeliveries_nid_no_patch();
    }
#else
    using Result = decltype(operation(0, flags));
    const int timeout = timed && (flags & NET_MSG_DONTWAIT) == 0 && !socket.nonblock.load()
        ? (send ? socket.sendTimeout.load() : socket.receiveTimeout.load()) : 0;
    const auto deadline = started + std::chrono::microseconds(timeout);
    auto result = operation(0, flags);
    if (result != -1 || errno != EINTR || timeout <= 0) return result;
    const int completeLength = send && socket.stream ? length : 0;
#ifdef __linux__
    constexpr short receiveEnded = POLLRDHUP;
#else
    constexpr short receiveEnded = 0;
#endif
    const auto events = static_cast<short>(send ? POLLOUT : POLLIN | receiveEnded);
    int attemptFlags = flags | NET_MSG_DONTWAIT;
    int transferred = 0;
    for (;;) {
        result = operation(transferred, attemptFlags);
        if (result != -1) {
            if (completeLength == 0) return result;
            transferred += static_cast<int>(result);
            if (transferred == completeLength || result == 0) return static_cast<Result>(transferred);
        } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            return transferred > 0 ? static_cast<Result>(transferred) : result;
        }
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        if (remaining <= 0) {
            errno = EAGAIN;
            return transferred > 0 ? static_cast<Result>(transferred) : static_cast<Result>(-1);
        }
        pollfd descriptor{socket.value, events, 0};
        if (::poll(&descriptor, 1, static_cast<int>(remaining)) < 0 && errno != EINTR) return transferred > 0 ? static_cast<Result>(transferred) : static_cast<Result>(-1);
        if (!send && (descriptor.revents & receiveEnded) != 0) attemptFlags = flags;
    }
#endif
}

template <typename TOperation>
auto receive_remainder(const NativeSocketHandle& socket, int flags, TOperation operation) {
    if ((flags & NET_MSG_DONTWAIT) == 0 && !socket.nonblock.load()) return native_transfer(socket, flags, false, operation);
    const int timeout = socket.receiveTimeout.load();
    const auto deadline = timeout > 0 ? std::chrono::steady_clock::now() + std::chrono::microseconds(timeout)
        : std::chrono::steady_clock::time_point::max();
    for (;;) {
        const auto result = operation(0, flags);
#ifdef _WIN32
        if (result != -1 || WSAGetLastError() != WSAEWOULDBLOCK) return result;
        WSAPOLLFD descriptor{socket.value, POLLRDNORM, 0};
#else
        if (result != -1 || (errno != EAGAIN && errno != EWOULDBLOCK)) return result;
        pollfd descriptor{socket.value, POLLIN, 0};
#endif
        int milliseconds = -1;
        if (timeout > 0) {
            const auto remaining = deadline - std::chrono::steady_clock::now();
            if (remaining <= std::chrono::steady_clock::duration::zero()) return result;
            milliseconds = static_cast<int>(std::chrono::ceil<std::chrono::milliseconds>(remaining).count());
        }
#ifdef _WIN32
        const int ready = WSAPoll(&descriptor, 1, milliseconds < 0 ? 10 : std::min(milliseconds, 10));
        if (ready == 0) KernelReapRaisedDeliveries_nid_no_patch();
        else if (ready < 0) return result;
#else
        if (::poll(&descriptor, 1, milliseconds) <= 0) return result;
#endif
    }
}

#ifdef __APPLE__
template <typename TSend>
std::int64_t send_stream_in_chunks(const NativeSocketHandle& socket, int flags, const char* data, std::size_t length, TSend sendChunk) {
    if (!socket.stream || (flags & NET_MSG_DONTWAIT) != 0 || socket.nonblock.load()) return sendChunk(data, length);
    if (length == 0) return sendChunk(data, 0);
    constexpr std::size_t Chunk = 65536;
    std::size_t transferred = 0;
    do {
        const auto request = std::min(Chunk, length - transferred);
        const auto result = sendChunk(data + transferred, request);
        if (result < 0) return transferred > 0 ? static_cast<std::int64_t>(transferred) : -1;
        transferred += static_cast<std::size_t>(result);
        if (static_cast<std::size_t>(result) < request) break;
    } while (transferred < length);
    return static_cast<std::int64_t>(transferred);
}
#endif

#ifdef _WIN32
int TransferSocketForKernel(KernelSocketPoll::NativeOwner* owner, bool send, void* buffer, int length) {
    const auto* socket = static_cast<NativeSocketHandle*>(owner);
    return native_transfer(*socket, 0, send, [&](int offset, int) {
        return send ? ::send(socket->value, offset ? static_cast<const char*>(buffer) + offset : static_cast<const char*>(buffer), length - offset, 0)
            : ::recv(socket->value, static_cast<char*>(buffer), length, 0);
    }, true, length);
}
#endif

int native_message_flags(int flags) {
    int native = (flags & NET_MSG_PEEK) ? MSG_PEEK : 0;
#ifndef _WIN32
    if (flags & NET_MSG_DONTWAIT) native |= MSG_DONTWAIT;
#endif
#ifdef __APPLE__
    constexpr int XnuMessageNonblocking = 0x20000;
    if (flags & NET_MSG_DONTWAIT) native |= XnuMessageNonblocking;
#endif
    return native;
}

constexpr int RECEIVE_NOTHING = -1;

#ifdef __linux__
Sock* stream_that_may_lose_reset(int s, const Sock& socket) {
    const auto it = g_socks.find(s);
    const bool may = it != g_socks.end() && it->second.native == socket.native && it->second.type == NET_SOCK_STREAM && !it->second.aborted &&
        (socket.native->shutdownFlags.load() & KernelSocketPoll::SendShut) == 0;
    return may ? &it->second : nullptr;
}

bool lost_reset(int s, const Sock& socket) {
    std::lock_guard lk(g_mutex);
    return GuestSockets::StreamWasReset(socket.native->value) && stream_that_may_lose_reset(s, socket) != nullptr;
}

int unreported_error(int s, const Sock& socket, int error, bool reports) {
    std::lock_guard lk(g_mutex);
    auto* const stream = stream_that_may_lose_reset(s, socket);
    if (stream == nullptr) return error;
    if (stream->reported_error != 0) return 0;
    if (reports) stream->reported_error = error;
    return error;
}
#endif

bool receive_failed(int s, const Sock& socket, std::int64_t result) {
#ifdef __linux__
    int queued = 0;
    if (result == 0 && lost_reset(s, socket) && ::ioctl(socket.native->value, FIONREAD, &queued) == 0 && queued == 0) {
        errno = ECONNRESET;
        return true;
    }
#else
    static_cast<void>(s);
    static_cast<void>(socket);
#endif
    return result < 0;
}

int receive_error(int s, const Sock& socket, int flags) {
#ifdef _WIN32
    const int error = WSAGetLastError();
    if (receive_shut_down(socket)) return RECEIVE_NOTHING;
    if (socket.type == NET_SOCK_DGRAM && error == WSAECONNRESET) return NET_ECONNREFUSED;
    if (socket.type != NET_SOCK_STREAM || !GuestSockets::IsStreamReset(error)) return net_error(error);
    std::lock_guard lk(g_mutex);
    const auto it = g_socks.find(s);
    if (it == g_socks.end() || it->second.native != socket.native) return net_error(WSAECONNRESET);
    if (it->second.reported_error != 0) return RECEIVE_NOTHING;
    if ((flags & NET_MSG_PEEK) == 0) it->second.reported_error = WSAECONNRESET;
    return net_error(WSAECONNRESET);
#elif defined(__linux__)
    const int error = errno;
    if (!GuestSockets::EndsStream(error)) return net_error(error);
    return unreported_error(s, socket, error, (flags & NET_MSG_PEEK) == 0) == 0 ? RECEIVE_NOTHING : net_error(error);
#else
    static_cast<void>(s);
    static_cast<void>(socket);
    static_cast<void>(flags);
    return native_error();
#endif
}

#ifndef __APPLE__
int empty_stream_receive(const Sock& socket) {
    sockaddr_storage peer{};
    NativeLength length = sizeof(peer);
    if (::getpeername(socket.native->value, reinterpret_cast<sockaddr*>(&peer), &length) != 0) {
        const int error = native_error();
        const bool readShut = (socket.native->shutdownFlags.load() & KernelSocketPoll::ReceiveShut) != 0;
        return !socket.connectAttempted && !socket.aborted && !readShut && error == NET_ENOTCONN ? error : 0;
    }
#ifdef _WIN32
    WSAPOLLFD state{};
    state.fd = socket.native->value;
    state.events = POLLRDNORM;
    return WSAPoll(&state, 1, 0) >= 0 && (state.revents & (POLLERR | POLLHUP | POLLNVAL)) == 0 ? RECEIVE_NOTHING : 0;
#else
    pollfd state{};
    state.fd = socket.native->value;
    state.events = POLLIN;
    return ::poll(&state, 1, 0) >= 0 && (state.revents & (POLLERR | POLLHUP | POLLNVAL)) == 0 ? RECEIVE_NOTHING : 0;
#endif
}
#endif

#if !defined(_WIN32) && !defined(__APPLE__)
int wait_for_local_address(int, const Sock& socket, bool empty, int, std::chrono::steady_clock::time_point) {
    return socket.type == NET_SOCK_STREAM && empty ? empty_stream_receive(socket) : 0;
}
#endif

#if defined(_WIN32) || defined(__APPLE__)
#ifdef __APPLE__
bool has_local_address(NativeSocket native) {
    sockaddr_storage local{};
    NativeLength local_length = sizeof(local);
    if (::getsockname(native, reinterpret_cast<sockaddr*>(&local), &local_length) != 0) return true;
    if (local.ss_family == AF_INET) return reinterpret_cast<const sockaddr_in&>(local).sin_port != 0;
    if (local.ss_family == AF_INET6) return reinterpret_cast<const sockaddr_in6&>(local).sin6_port != 0;
    return true;
}
#else
bool has_local_address(NativeSocket native) {
    sockaddr_storage local{};
    NativeLength local_length = sizeof(local);
    return ::getsockname(native, reinterpret_cast<sockaddr*>(&local), &local_length) == 0 || WSAGetLastError() != WSAEINVAL;
}
#endif

void note_local_address(int s, const Sock& socket) {
    if (socket.type == NET_SOCK_STREAM || socket.bound || !has_local_address(socket.native->value)) return;
    std::lock_guard lk(g_mutex);
    const auto it = g_socks.find(s);
    if (it != g_socks.end() && it->second.native == socket.native) it->second.bound = true;
    g_cv.NotifyAll();
}

int wait_for_datagram(const Sock& socket, std::chrono::steady_clock::time_point deadline) {
    if (deadline == std::chrono::steady_clock::time_point::max()) return 0;
    const auto now = std::chrono::steady_clock::now();
    if (now >= deadline) return NET_EAGAIN;
    const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - now).count();
#ifdef _WIN32
    WSAPOLLFD descriptor{};
    descriptor.fd = socket.native->value;
    descriptor.events = POLLRDNORM;
    return WSAPoll(&descriptor, 1, static_cast<INT>(std::min<long long>(remaining, INT_MAX))) == 0 ? NET_EAGAIN : 0;
#else
    pollfd descriptor{};
    descriptor.fd = socket.native->value;
    descriptor.events = POLLIN;
    return ::poll(&descriptor, 1, static_cast<int>(std::min<long long>(remaining, INT_MAX))) == 0 ? NET_EAGAIN : 0;
#endif
}

#ifdef _WIN32
int await_connection(int s, const Sock& socket, int flags, std::chrono::steady_clock::time_point started) {
    if (!socket.connectAttempted && !socket.aborted) {
        return (socket.native->shutdownFlags.load() & KernelSocketPoll::ReceiveShut) != 0 ? RECEIVE_NOTHING : NET_ENOTCONN;
    }
    if (!socket.connectPending && !socket.connectRefused) return 0;
    const int timeout = socket.native->receiveTimeout;
    const auto deadline = timeout > 0
        ? started + std::chrono::microseconds(timeout)
        : std::chrono::steady_clock::time_point::max();
    for (;;) {
        const bool waits = !socket.native->nonblock.load() && (flags & NET_MSG_DONTWAIT) == 0;
        int failure = 0;
        const auto progress = GuestSockets::CheckPendingConnect(socket.native->value, waits ? 10 : 0, failure);
        {
            std::lock_guard lk(g_mutex);
            const auto it = g_socks.find(s);
            if (it == g_socks.end() || it->second.native != socket.native || it->second.aborted) return 0;
            if ((socket.native->shutdownFlags.load() & KernelSocketPoll::ReceiveShut) != 0) return RECEIVE_NOTHING;
            if (progress == GuestSockets::ConnectProgress::Connected) {
                it->second.connectPending = false;
                return it->second.connectRefused ? RECEIVE_NOTHING : 0;
            }
            if (progress == GuestSockets::ConnectProgress::Failed) {
                it->second.connectPending = false;
                it->second.connectRefused = true;
                if (it->second.reported_error == failure) return RECEIVE_NOTHING;
                if ((flags & NET_MSG_PEEK) == 0) it->second.reported_error = failure;
                return net_error(failure);
            }
        }
        if (!waits || std::chrono::steady_clock::now() >= deadline) return NET_EAGAIN;
        KernelReapRaisedDeliveries_nid_no_patch();
    }
}
#endif

int wait_for_local_address(int s, const Sock& socket, bool empty, int flags, [[maybe_unused]] std::chrono::steady_clock::time_point started) {
    if (socket.type == NET_SOCK_STREAM) {
#ifdef _WIN32
        return empty ? empty_stream_receive(socket) : await_connection(s, socket, flags, started);
#else
        return 0;
#endif
    }
    if (socket.bound) return 0;
    const bool named = has_local_address(socket.native->value);
    if (!named && (socket.unboundReceiveStopped || (socket.native->shutdownFlags.load() & KernelSocketPoll::ReceiveShut) || empty)) return RECEIVE_NOTHING;
    if (!named && (socket.native->nonblock || (flags & NET_MSG_DONTWAIT) != 0)) return NET_EAGAIN;
    const int timeout = socket.native->receiveTimeout;
    const auto deadline = timeout > 0
        ? std::chrono::steady_clock::now() + std::chrono::microseconds(timeout)
        : std::chrono::steady_clock::time_point::max();
    std::unique_lock lk(g_mutex);
    for (bool waited = false;; waited = true) {
        const auto it = g_socks.find(s);
        if (it == g_socks.end() || it->second.native != socket.native || it->second.aborted) return 0;
        if (named || has_local_address(socket.native->value)) {
            it->second.bound = true;
            lk.unlock();
            return waited ? wait_for_datagram(socket, deadline) : 0;
        }
        if (it->second.unboundReceiveStopped || (it->second.native->shutdownFlags.load() & KernelSocketPoll::ReceiveShut)) return RECEIVE_NOTHING;
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) return NET_EAGAIN;
        g_cv.WaitUntil(lk, std::min(deadline, now + std::chrono::milliseconds(10)));
    }
}
#endif

enum class ParseIpv4Result { Valid, Invalid, Fault };

ParseIpv4Result parse_ipv4_parts(const char* text, std::uint32_t& address) {
    auto current = reinterpret_cast<std::uintptr_t>(text);
    const auto readByte = [&](char& out) {
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&out, reinterpret_cast<const void*>(current), sizeof(out));
        errno = savedErrno;
        return copied;
    };
    const auto advance = [&](char& out) {
        if (current == UINTPTR_MAX) return false;
        ++current;
        return readByte(out);
    };
    char c = 0;
    if (!readByte(c)) return ParseIpv4Result::Fault;
    std::array<std::uint32_t, 3> parts{};
    std::size_t count = 0;
    std::uint32_t value = 0;
    for (;;) {
        if (c < '0' || c > '9') return ParseIpv4Result::Invalid;
        std::uint32_t base = 10;
        if (c == '0') {
            if (!advance(c)) return ParseIpv4Result::Fault;
            if (c == 'x' || c == 'X') {
                base = 16;
                if (!advance(c)) return ParseIpv4Result::Fault;
            } else if (c != '9') {
                base = 8;
            }
        }
        value = 0;
        for (;;) {
            if (c >= '0' && c <= '9') {
                if (base == 8 && c >= '8') return ParseIpv4Result::Invalid;
                value = value * base + static_cast<std::uint32_t>(c - '0');
            } else if (base == 16 && ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
                value = value * 16 + static_cast<std::uint32_t>((c | 0x20) - 'a' + 10);
            } else {
                break;
            }
            if (!advance(c)) return ParseIpv4Result::Fault;
        }
        if (c != '.') break;
        if (count == parts.size() || value > 0xff) return ParseIpv4Result::Invalid;
        parts[count++] = value;
        if (!advance(c)) return ParseIpv4Result::Fault;
    }
    if (c != '\0' && std::strchr(" \t\n\v\f\r", c) == nullptr) return ParseIpv4Result::Invalid;
    if (value > (0xffffffffu >> (8 * count))) return ParseIpv4Result::Invalid;
    for (std::size_t i = 0; i < count; ++i) value |= parts[i] << (24 - 8 * i);
    address = value;
    return ParseIpv4Result::Valid;
}

std::optional<std::uint32_t> InterfaceIdOfName(std::string_view name) {
    for (std::uint32_t interfaceId = 0; interfaceId < NET_INTERFACE_NAMES.size(); ++interfaceId) {
        if (name == NET_INTERFACE_NAMES[interfaceId]) return interfaceId;
    }
    return std::nullopt;
}

std::optional<std::uint32_t> InterfaceIdOfHostIndex(std::uint32_t index) {
    for (std::uint32_t interfaceId = 0; interfaceId < NET_INTERFACE_NAMES.size(); ++interfaceId) {
        if (HostInterfaceIndex(interfaceId) == index) return interfaceId;
    }
    return std::nullopt;
}

}  // namespace

void GuestSceNetTest::SetResolverLookupForTests_nid_no_patch(ResolverLookup lookup) noexcept {
    g_resolverLookupForTests.store(lookup);
}

void GuestSceNetTest::SetConnectStartForTests_nid_no_patch(ConnectStart hook) noexcept {
    g_connectStartForTests.store(hook);
}

void GuestSceNetTest::SetSendPolledForTests_nid_no_patch(ConnectStart hook) noexcept {
    g_sendPolledForTests.store(hook);
}

void GuestSceNetTest::SetSendStartForTests_nid_no_patch(ConnectStart hook) noexcept {
    g_sendStartForTests.store(hook);
}

void GuestSceNetTest::SetShutdownStartForTests_nid_no_patch(ConnectStart hook) noexcept {
    g_shutdownStartForTests.store(hook);
}

void GuestSceNetTest::SetResolverReverseLookupForTests_nid_no_patch(ResolverReverseLookup lookup) noexcept {
    g_resolverReverseLookupForTests.store(lookup);
}

void GuestSceNetTest::SetReceivePeerOverrideForTests_nid_no_patch(ReceivePeerOverride override) noexcept {
    g_receivePeerOverrideForTests.store(override);
}

extern "C" {

extern const std::uint32_t sce_net_in6addr_any[4] = {};

alignas(std::uint32_t) extern const std::uint8_t sce_net_in6addr_loopback_nid_postfix[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
alignas(std::uint32_t) extern const std::uint8_t sce_net_in6addr_nodelocal_allnodes_nid_postfix[16] = {0xff, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
alignas(std::uint32_t) extern const std::uint8_t sce_net_in6addr_linklocal_allrouters_nid_postfix[16] = {0xff, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2};
extern const std::uint32_t sce_net_dummy_nid_postfix = 0;

alignas(std::uint32_t) extern const std::uint8_t sce_net_in6addr_linklocal_allnodes[16] = {0xff, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};

int* APS5_VABI sceNetErrnoLoc(void) {
    return errno_slot();
}

int PollSockets(KernelSocketPoll::Entry* entries, int count, int timeoutMilliseconds) {
    std::vector<std::shared_ptr<NativeSocketHandle>> natives(static_cast<std::size_t>(count));
    {
        std::lock_guard lk(g_mutex);
        for (int index = 0; index < count; ++index) {
            const auto socket = g_socks.find(entries[index].descriptor);
            if (socket != g_socks.end()) natives[static_cast<std::size_t>(index)] = socket->second.native;
        }
    }
#ifdef _WIN32
    std::vector<WSAPOLLFD> descriptors;
    constexpr short NativeReadable = POLLRDNORM;
    constexpr short NativeUrgent = POLLRDBAND;
    constexpr short NativeWritable = POLLWRNORM;
#else
    std::vector<pollfd> descriptors;
    constexpr short NativeReadable = POLLIN;
    constexpr short NativeUrgent = POLLPRI;
    constexpr short NativeWritable = POLLOUT;
#endif
    std::vector<int> owners;
    for (int index = 0; index < count; ++index) {
        auto& entry = entries[index];
        if (!natives[static_cast<std::size_t>(index)]) {
            entry.revents = KernelSocketPoll::Unknown;
            continue;
        }
        decltype(descriptors)::value_type descriptor{};
        descriptor.fd = natives[static_cast<std::size_t>(index)]->value;
        if (entry.events & KernelSocketPoll::Readable) descriptor.events |= NativeReadable;
        if (entry.events & KernelSocketPoll::Urgent) descriptor.events |= NativeUrgent;
        if (entry.events & KernelSocketPoll::Writable) descriptor.events |= NativeWritable;
        descriptors.push_back(descriptor);
        owners.push_back(index);
    }
    if (descriptors.empty()) return 0;
    const auto shut = [&](std::size_t index) {
        const auto owner = static_cast<std::size_t>(owners[index]);
        const unsigned flags = natives[owner]->shutdownFlags.load();
        if ((flags & KernelSocketPoll::ReceiveShut) == 0) return short{0};
        const short readable = static_cast<short>(entries[owner].events & KernelSocketPoll::Readable);
        return static_cast<short>(readable | ((flags & KernelSocketPoll::SendShut) != 0 ? KernelSocketPoll::HangUp : 0));
    };
    for (std::size_t index = 0; index < descriptors.size(); ++index)
        if (shut(index) != 0) timeoutMilliseconds = 0;
#ifdef _WIN32
    const int result = GuestSockets::PollWithRefusals(descriptors.data(), descriptors.size(), timeoutMilliseconds);
#elif defined(__APPLE__)
    const bool waitsForUrgent = std::any_of(descriptors.begin(), descriptors.end(), [](const pollfd& descriptor) { return (descriptor.events & NativeUrgent) != 0; });
    std::vector<bool> urgent(waitsForUrgent ? descriptors.size() : 0);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMilliseconds < 0 ? 0 : timeoutMilliseconds);
    int result = 0;
    for (;;) {
        bool urgentPending = false;
        for (std::size_t index = 0; waitsForUrgent && index < descriptors.size(); ++index) {
            urgent[index] = (descriptors[index].events & NativeUrgent) != 0 && KernelSocketUrgentPending_nid_no_patch(static_cast<std::uintptr_t>(descriptors[index].fd));
            urgentPending = urgentPending || urgent[index];
        }
        int slice = timeoutMilliseconds;
        if (urgentPending) slice = 0;
        else if (waitsForUrgent) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
            slice = timeoutMilliseconds < 0 ? 1 : static_cast<int>(std::clamp<long long>(left, 0, 1));
        }
        result = ::poll(descriptors.data(), descriptors.size(), slice);
        if (result < 0) return -native_error();
        for (std::size_t index = 0; urgentPending && index < descriptors.size(); ++index) {
            if (!urgent[index]) continue;
            if (descriptors[index].revents == 0) ++result;
            descriptors[index].revents = static_cast<short>(descriptors[index].revents | NativeUrgent);
        }
        if (result != 0 || !waitsForUrgent || (timeoutMilliseconds >= 0 && std::chrono::steady_clock::now() >= deadline)) break;
    }
#else
    const int result = ::poll(descriptors.data(), descriptors.size(), timeoutMilliseconds);
#endif
    if (result < 0) return -native_error();
    int ready = 0;
    for (std::size_t index = 0; index < descriptors.size(); ++index) {
        const short native = descriptors[index].revents;
        short revents = shut(index);
        if (native & NativeReadable) revents |= KernelSocketPoll::Readable;
        if (native & NativeUrgent) revents |= KernelSocketPoll::Urgent;
        if (native & NativeWritable) revents |= KernelSocketPoll::Writable;
        if (native & (POLLERR | POLLNVAL)) revents |= KernelSocketPoll::Error;
        if (native & POLLHUP) revents |= KernelSocketPoll::HangUp;
        entries[owners[index]].revents = revents;
        if (revents != 0) ++ready;
    }
    return ready;
}

const bool g_socketPollerRegistered = (KernelSetSocketPoller_nid_no_patch(&PollSockets), true);

bool CloseSocketForKernel(int descriptor, int* error) {
    {
        std::lock_guard lk(g_mutex);
        if (g_socks.count(descriptor) == 0) {
            for (auto& epoll : g_epoll_socks) epoll.second.erase(descriptor);
            return false;
        }
    }
    *error = sceNetSocketClose(descriptor) == 0 ? 0 : *errno_slot();
    return true;
}

const bool g_socketCloserRegistered = (KernelSetSocketCloser_nid_no_patch(&CloseSocketForKernel), true);

bool SetSocketOptionForKernel(int descriptor, int level, int option, const void* value, std::uint32_t length, int* error) {
    {
        std::lock_guard lk(g_mutex);
        if (g_socks.count(descriptor) == 0) return false;
    }
    if (level == NET_SOL_SOCKET && (option == NET_SO_RCVTIMEO || option == NET_SO_SNDTIMEO)) {
        *error = set_kernel_timeout(descriptor, option, value, length);
        if (*error != 0) set_errno(*error);
        return true;
    }
    *error = sceNetSetsockopt(descriptor, level, option, value, length) == 0 ? 0 : *errno_slot();
    return true;
}

const bool g_socketOptionSetterRegistered = (KernelSetSocketOptionSetter_nid_no_patch(&SetSocketOptionForKernel), true);

bool GetSocketOptionForKernel(int descriptor, int level, int option, void* value, std::uint32_t* length, int* error) {
    {
        std::lock_guard lk(g_mutex);
        if (g_socks.count(descriptor) == 0) return false;
    }
    std::array<unsigned char, sizeof(KernelTimeval)> result{};
    auto size = std::min<std::uint32_t>(*length, result.size());
    if (sceNetGetsockopt(descriptor, level, option, value ? result.data() : nullptr, &size) != 0) {
        *error = *errno_slot();
    } else if (size != 0 && !GuestCopyOut_nid_no_patch(value, result.data(), size)) {
        *error = NET_EFAULT;
    } else {
        *length = size;
        *error = 0;
    }
    return true;
}

const bool g_socketOptionGetterRegistered = (KernelSetSocketOptionGetter_nid_no_patch(&GetSocketOptionForKernel), true);

int FamilyOfSocket(int descriptor) {
    std::lock_guard lk(g_mutex);
    const auto it = g_socks.find(descriptor);
    return it == g_socks.end() ? 0 : it->second.family;
}

bool IsStreamSocket(int descriptor) {
    std::lock_guard lk(g_mutex);
    const auto it = g_socks.find(descriptor);
    return it != g_socks.end() && it->second.type == NET_SOCK_STREAM;
}

int ErrorOf(std::int64_t result) {
    return result < 0 ? *errno_slot() : 0;
}

constexpr int KernelWaitAll = 0x40;

std::int64_t ReceiveForKernel(int descriptor, void* buffer, std::uint64_t length, int flags, void* address, std::uint32_t* addressLength) {
    const int netFlags = flags & ~KernelWaitAll;
    const auto size = static_cast<size_t>(length);
    if (length == 0 && !IsStreamSocket(descriptor)) {
        KernelSocketPoll::Entry entry{descriptor, KernelSocketPoll::Readable, 0};
        if (PollSockets(&entry, 1, 0) == 0) return 0;
    }
    if (netFlags == flags || (flags & NET_MSG_PEEK) != 0 || !IsStreamSocket(descriptor)) return sceNetRecvfrom(descriptor, buffer, size, netFlags, address, addressLength);
    return sceNetRecvfrom(descriptor, buffer, size, flags, address, addressLength);
}

const KernelSocketPoll::Forwards g_socketForwards{
    FamilyOfSocket,
    [](int descriptor, int backlog) {
        return ErrorOf(sceNetListen(descriptor, backlog));
    },
    [](int descriptor, const void* address, std::uint32_t length) {
        return ErrorOf(sceNetBind_nid_postfix(descriptor, address, length));
    },
    [](int descriptor, const void* address, std::uint32_t length) {
        return ErrorOf(sceNetConnect(descriptor, address, length));
    },
    [](int descriptor, void* address, std::uint32_t* length) {
        return ErrorOf(sceNetGetsockname(descriptor, address, length));
    },
    [](int descriptor, void* address, std::uint32_t* length, int* error) {
        const int accepted = sceNetAccept(descriptor, address, length);
        *error = ErrorOf(accepted);
        return accepted;
    },
    [](int descriptor, const void* buffer, std::uint64_t length, int flags, const void* address, std::uint32_t addressLength, int* error) {
        const std::int64_t result = sceNetSendto(descriptor, buffer, static_cast<size_t>(length), flags, address, addressLength);
        *error = ErrorOf(result);
        return result;
    },
    [](int descriptor, void* buffer, std::uint64_t length, int flags, void* address, std::uint32_t* addressLength, int* error) {
        const std::int64_t result = ReceiveForKernel(descriptor, buffer, length, flags, address, addressLength);
        *error = ErrorOf(result);
        return result;
    },
    [](int descriptor, int how) {
        return ErrorOf(sceNetShutdown(descriptor, how));
    },
};

const bool g_socketForwardsRegistered = (KernelSetSocketForwards_nid_no_patch(&g_socketForwards), true);

constexpr int GuestFcntlGetDescriptorFlags = 1;
constexpr int GuestFcntlSetDescriptorFlags = 2;
constexpr int GuestFcntlGetStatus = 3;
constexpr int GuestFcntlSetStatus = 4;
constexpr int GuestReadWrite = 2;
constexpr int GuestNonblocking = 4;
constexpr int GuestKeptStatusFlags = 0x8 | 0x40 | 0x80 | 0x200 | 0x10000;
constexpr int GuestPosixSharedMemoryFlag = 0x100;

bool ControlSocketStatusForKernel(int descriptor, int command, int flags, int* result, int* error) {
    if (command == GuestFcntlGetDescriptorFlags || command == GuestFcntlSetDescriptorFlags) return false;
    std::shared_ptr<NativeSocketHandle> native;
    {
        std::lock_guard lk(g_mutex);
        const auto it = g_socks.find(descriptor);
        if (it == g_socks.end()) return false;
        native = it->second.native;
    }
    *result = 0;
    *error = 0;
    std::lock_guard statusLock(native->statusMutex);
    if (command == GuestFcntlGetStatus) {
        *result = GuestReadWrite | (native->nonblock ? GuestNonblocking : 0) | native->status;
        return true;
    }
    if (command != GuestFcntlSetStatus) {
        *error = NET_EINVAL;
        return true;
    }
    if ((flags & GuestPosixSharedMemoryFlag) != 0) {
        *error = NET_EOPNOTSUPP;
        return true;
    }
    const bool enabled = (flags & GuestNonblocking) != 0;
    if (const int failure = set_native_nonblock(native->value, enabled)) {
        *error = failure;
        return true;
    }
    native->nonblock = enabled;
    native->status = flags & GuestKeptStatusFlags;
    return true;
}

const bool g_socketStatusControlRegistered = (KernelSetSocketStatusControl_nid_no_patch(&ControlSocketStatusForKernel), true);

bool ControlSocketIoctlForKernel(int descriptor, std::uint32_t request, void* argument, int* error) {
    {
        std::lock_guard lk(g_mutex);
        if (g_socks.find(descriptor) == g_socks.end()) return false;
    }
    *error = sceNetIoctl(descriptor, request, argument) == 0 ? 0 : *errno_slot();
    return true;
}

const bool g_socketIoctlControlRegistered = (KernelSetSocketIoctlControl_nid_no_patch(&ControlSocketIoctlForKernel), true);

bool FindSocketNativeForKernel(int descriptor, std::shared_ptr<void>* owner, std::uintptr_t* native) {
    std::lock_guard lk(g_mutex);
    const auto it = g_socks.find(descriptor);
    if (it == g_socks.end() || !it->second.native) return false;
    *native = static_cast<std::uintptr_t>(it->second.native->value);
    *owner = std::static_pointer_cast<KernelSocketPoll::NativeOwner>(it->second.native);
    return true;
}

const bool g_socketNativeLookupRegistered = (KernelSetSocketNativeLookup_nid_no_patch(&FindSocketNativeForKernel), true);

int APS5_VABI sceNetInit_nid_postfix(void) {
    std::lock_guard lk(g_mutex);
    const int synced = create_net_syncs();
    if (synced < 0) return synced;
    g_net_inited = true;
    return 0;
}

int APS5_VABI sceNetTerm(void) {
    std::lock_guard lk(g_mutex);
    g_net_inited = false;
    return 0;
}

int APS5_VABI sceNetPoolCreate(const char* name, int size, int flags) {
    (void)name;
    (void)flags;
    if (size <= 0) {
        return fail(NET_EINVAL);
    }
    std::lock_guard lk(g_mutex);
    std::uint32_t parameterFlags = 0;
    std::memcpy(&parameterFlags, g_net_init_param.data(), sizeof(parameterFlags));
    const std::size_t capacity = (parameterFlags & 1u) != 0 ? 128 : 32;
    if (g_pools.size() >= capacity) return fail(23);
    const int id = g_next_pool++;
    g_pools.emplace(id, static_cast<std::size_t>(size));
    return id;
}

int APS5_VABI sceNetPoolDestroy(int memid) {
    std::lock_guard lk(g_mutex);
    return g_pools.erase(memid) != 0 ? 0 : fail(NET_EBADF);
}

static int ReadNetworkObjectName(const char* name, std::string& guestName) {
    constexpr std::size_t NameCapacity = 31;
    const int error = CopyGuestString_nid_no_patch(name, NameCapacity, guestName);
    if (error != NET_ENAMETOOLONG) return error;
    std::array<char, NameCapacity> prefix;
    if (!GuestCopyIn_nid_no_patch(prefix.data(), name, prefix.size())) return NET_EFAULT;
    guestName.assign(prefix.begin(), std::find(prefix.begin(), prefix.end(), '\0'));
    return 0;
}

int APS5_VABI sceNetSocket(const char* name, int family, int type, int protocol) {
    if (family != NET_AF_INET && family != NET_AF_INET6) {
        return fail(NET_EAFNOSUPPORT);
    }
    const int guestType = type;
    if (guestType == NET_SOCK_DGRAM_P2P && protocol != 0) return fail(NET_EPROTONOSUPPORT);
    if (guestType == NET_SOCK_DGRAM_P2P) type = NET_SOCK_DGRAM;
    if (guestType == NET_SOCK_STREAM_P2P) type = NET_SOCK_STREAM;
    if (type != NET_SOCK_STREAM && type != NET_SOCK_DGRAM && type != NET_SOCK_RAW) {
        return fail(protocol == 0 && type != 0 ? NET_EPROTOTYPE : NET_EPROTONOSUPPORT);
    }
    if (!initialize_sockets()) return fail(5);
    const NativeSocket native = ::socket(family == NET_AF_INET ? AF_INET : AF_INET6, type, protocol);
    if (native == INVALID_NATIVE_SOCKET) {
#ifdef __APPLE__
        if (errno == EPROTOTYPE) return fail(NET_EPROTONOSUPPORT);
#endif // __APPLE__
        return fail(native_error());
    }
#ifdef _WIN32
    u_long nonblocking = 1;
    if (ioctlsocket(native, FIONBIO, &nonblocking) != 0) {
        const int error = native_error();
        close_socket(native);
        return fail(error);
    }
    if (type == NET_SOCK_DGRAM) {
        BOOL off = FALSE;
        DWORD returned = 0;
        if (WSAIoctl(native, SIO_UDP_CONNRESET, &off, sizeof(off), nullptr, 0, &returned, nullptr, nullptr) != 0) {
            const int error = native_error();
            close_socket(native);
            return fail(error);
        }
    }
#endif
    const int ipv6_only = 1;
    if (family == NET_AF_INET6 &&
        ::setsockopt(native, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&ipv6_only), sizeof(ipv6_only)) != 0) {
        const int error = native_error();
        close_socket(native);
        return fail(error);
    }
    std::shared_ptr<NativeSocketHandle> handle;
    try {
        handle = std::make_shared<NativeSocketHandle>(native, type == NET_SOCK_STREAM);
    } catch (const std::bad_alloc&) {
        close_socket(native);
        return fail(12);
    }
    std::string guestName;
    if (name != nullptr) {
        if (const int error = ReadNetworkObjectName(name, guestName)) return fail(error);
    }
    const int fd = KernelReserveSocketNumber_nid_no_patch(static_cast<std::uintptr_t>(handle->value));
    if (fd < 0) return fail(-fd);
    std::lock_guard lk(g_mutex);
    Sock s;
    s.family = family;
    s.type = type;
    s.guestType = guestType;
    s.protocol = protocol;
    if (protocol == 0 && type == NET_SOCK_STREAM) s.protocol = IPPROTO_TCP;
    if (protocol == 0 && type == NET_SOCK_DGRAM) s.protocol = IPPROTO_UDP;
    if (protocol == 0 && type == NET_SOCK_RAW) s.protocol = IPPROTO_RAW;
    s.tcpMaximumSegment = family == NET_AF_INET6 ? NET_TCP_DEFAULT_MAXSEG6 : NET_TCP_DEFAULT_MAXSEG;
    s.native = std::move(handle);
    s.name = std::move(guestName);
    g_socks[fd] = s;
    return fd;
}

static bool ClosesWithReset(const NativeSocketHandle& native) {
    if (!native.stream) return false;
    linger value{};
#ifdef _WIN32
    int length = sizeof(value);
#else
    socklen_t length = sizeof(value);
#endif
    return ::getsockopt(native.value, SOL_SOCKET, SO_LINGER, reinterpret_cast<char*>(&value), &length) == 0 && value.l_onoff != 0 && value.l_linger == 0;
}

int APS5_VABI sceNetSocketClose(int s) {
    std::shared_ptr<NativeSocketHandle> native;
    bool found = false;
    {
        std::lock_guard lk(g_mutex);
        const auto it = g_socks.find(s);
        if (it != g_socks.end()) {
            native = it->second.native;
            g_socks.erase(it);
            for (auto& epoll : g_epoll_socks) epoll.second.erase(s);
            found = true;
        }
    }
    if (!found) {
        if (!GuestSocketIsOpen_nid_no_patch(s)) return fail(NET_EBADF);
        return close_nid_postfix(s) == 0 ? 0 : fail(*__error_nid_postfix());
    }
    KernelReleaseSocketNumber_nid_no_patch(s);
    if (native && (native.use_count() != 1 || !ClosesWithReset(*native))) {
#ifdef _WIN32
        ::shutdown(native->value, SD_BOTH);
#else
        ::shutdown(native->value, SHUT_RDWR);
#endif
    }
    g_cv.NotifyAll();
    return 0;
}

int APS5_VABI sceNetSocketAbort(int s, int flags) {
    (void)flags;
    std::shared_ptr<NativeSocketHandle> native;
    {
        std::lock_guard lk(g_mutex);
        auto it = g_socks.find(s);
        if (it == g_socks.end()) return fail(NET_EBADF);
        it->second.aborted = true;
        ++it->second.aborts;
        native = it->second.native;
    }
#ifdef _WIN32
    if (native) ::shutdown(native->value, SD_BOTH);
#else
    if (native) ::shutdown(native->value, SHUT_RDWR);
#endif
    g_cv.NotifyAll();
    return 0;
}

static bool MulticastAddress(const sockaddr_storage& address) {
    if (address.ss_family == AF_INET) return (reinterpret_cast<const unsigned char*>(&reinterpret_cast<const sockaddr_in&>(address).sin_addr)[0] & 0xf0) == 0xe0;
    return address.ss_family == AF_INET6 && reinterpret_cast<const unsigned char*>(&reinterpret_cast<const sockaddr_in6&>(address).sin6_addr)[0] == 0xff;
}

static bool PeerConnected(const Sock& socket) {
    sockaddr_storage peer{};
    NativeLength length = sizeof(peer);
    return ::getpeername(socket.native->value, reinterpret_cast<sockaddr*>(&peer), &length) == 0;
}

static int ExpiredConnectError(const Sock& socket) {
#ifdef __APPLE__
    if (socket.native->syntheticConnectExpiry.load()) return NET_EADDRINUSE;
#endif
    const auto value = socket.native->value;
#ifdef _WIN32
    fd_set writable;
    fd_set failed;
    FD_ZERO(&writable);
    FD_ZERO(&failed);
    FD_SET(value, &writable);
    FD_SET(value, &failed);
    timeval now{0, 0};
    const int ready = ::select(0, nullptr, &writable, &failed, &now);
#else
    pollfd descriptor{value, POLLOUT, 0};
    const int ready = ::poll(&descriptor, 1, 0);
#endif
    if (ready < 0) return native_error();
    if (ready == 0) return NET_EADDRINUSE;
    return PeerConnected(socket) ? NET_EISCONN : NET_ECONNREFUSED;
}

static int GuestAddressError(const Sock& socket, const std::array<std::uint8_t, sizeof(sockaddr_storage)>& address,
    std::uint32_t& length, bool mapped) {
    const std::uint32_t expected = socket.family == NET_AF_INET ? 16 : 28;
    if (length != expected) {
        constexpr std::uint8_t prefix[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
        int ipv6Only = 1;
        NativeLength size = sizeof(ipv6Only);
        const bool longMapped = mapped && socket.family == NET_AF_INET6 && socket.type == NET_SOCK_DGRAM && length > expected &&
            address[1] == NET_AF_INET6 && std::memcmp(address.data() + 8, prefix, sizeof(prefix)) == 0 &&
            ::getsockopt(socket.native->value, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<char*>(&ipv6Only), &size) == 0 && ipv6Only == 0;
        if (!longMapped) return NET_EINVAL;
        length = expected;
    }
    return address[1] == socket.family ? 0 : NET_EAFNOSUPPORT;
}

int APS5_VABI sceNetBind_nid_postfix(int s, const void* addr, uint32_t addrlen) {
    if (kernel_socket(s)) return kernel_result(bind_nid_postfix(s, addr, addrlen));
    Sock socket;
    {
        std::lock_guard lk(g_mutex);
        auto it = g_socks.find(s);
        if (it == g_socks.end()) return fail(NET_EBADF);
        socket = it->second;
        if (it->second.bound) return fail(NET_EINVAL);
    }
    if (socket.guestType == NET_SOCK_STREAM_P2P) NotImplemented_nid_no_patch(__func__);
    std::array<std::uint8_t, sizeof(sockaddr_storage)> address{};
    if (const int error = ReadGuestAddress(addr, addrlen, address)) return fail(error);
    if (const int error = GuestAddressError(socket, address, addrlen, true)) return fail(error);
    std::uint16_t vport = 0;
    if (socket.guestType == NET_SOCK_DGRAM_P2P) std::memcpy(&vport, address.data() + 8, sizeof(vport));
    sockaddr_storage native{};
    NativeLength native_length = 0;
    if (!guest_to_native_address(address.data(), addrlen, native, native_length)) return fail(NET_EINVAL);
    if (native.ss_family != (socket.family == NET_AF_INET ? AF_INET : AF_INET6)) return fail(NET_EAFNOSUPPORT);
    if (socket.type == NET_SOCK_STREAM && MulticastAddress(native)) return fail(NET_EAFNOSUPPORT);
    if (::bind(socket.native->value, reinterpret_cast<const sockaddr*>(&native), native_length) != 0)
        return fail(native_error());
    std::lock_guard lk(g_mutex);
    auto it = g_socks.find(s);
    if (it != g_socks.end()) {
        it->second.bound = true;
        it->second.peerVport = vport;
    }
    g_cv.NotifyAll();
    return 0;
}

int APS5_VABI sceNetListen(int s, int backlog) {
    if (kernel_socket(s)) return kernel_result(listen_nid_postfix(s, backlog));
    Sock socket;
    {
        std::lock_guard lk(g_mutex);
        auto it = g_socks.find(s);
        if (it == g_socks.end()) return fail(NET_EBADF);
        socket = it->second;
    }
    if (IsPeerSocket(socket)) NotImplemented_nid_no_patch(__func__);
    if (socket.type != NET_SOCK_STREAM) return fail(NET_EOPNOTSUPP);
    if (::listen(socket.native->value, backlog) != 0) {
        int error = native_error();
#ifdef _WIN32
        if (error == NET_EINVAL && (socket.family == NET_AF_INET || socket.family == NET_AF_INET6) && !has_local_address(socket.native->value)) {
            sockaddr_storage wildcard{};
            wildcard.ss_family = socket.family == NET_AF_INET ? AF_INET : AF_INET6;
            const NativeLength wildcard_length = socket.family == NET_AF_INET ? sizeof(sockaddr_in) : sizeof(sockaddr_in6);
            if (::bind(socket.native->value, reinterpret_cast<const sockaddr*>(&wildcard), wildcard_length) == 0 && ::listen(socket.native->value, backlog) == 0) error = 0;
            else error = native_error();
        }
#endif
        if (error != 0) return fail(error == NET_EISCONN ? NET_EINVAL : error);
    }
    std::lock_guard lk(g_mutex);
    auto it = g_socks.find(s);
    if (it != g_socks.end()) {
        it->second.bound = true;
        it->second.listening = true;
        it->second.listenBacklog = backlog;
    }
    return 0;
}

static bool host_timeout_ended_accept(const NativeSocketHandle& listener) {
#ifdef __linux__
    return (errno == EAGAIN || errno == EINTR) && !listener.nonblock.load() && (listener.shutdownFlags.load() & KernelSocketPoll::ReceiveShut) == 0;
#else
    static_cast<void>(listener);
    return false;
#endif
}

int APS5_VABI sceNetAccept(int s, void* addr, uint32_t* addrlen) {
    if (kernel_socket(s)) return kernel_result(accept_nid_postfix(s, addr, addrlen));
    std::uint32_t capacity = 0;
    if (addr && (!GuestCopyIn_nid_no_patch(&capacity, addrlen, sizeof(capacity)) ||
        !GuestCopyOut_nid_no_patch(addrlen, &capacity, sizeof(capacity)))) return fail(NET_EFAULT);
    Sock listener;
    {
        std::lock_guard lk(g_mutex);
        auto it = g_socks.find(s);
        if (it == g_socks.end()) return fail(NET_EBADF);
        listener = it->second;
    }
    if (IsPeerSocket(listener)) NotImplemented_nid_no_patch(__func__);
    if (!listener.listening) return fail(NET_EINVAL);
    sockaddr_storage peer{};
    NativeLength peer_length = sizeof(peer);
    bool readShut = false;
    const NativeSocket accepted = native_transfer(*listener.native, 0, false, [&](int, int) {
        NativeSocket result;
        do {
            peer_length = sizeof(peer);
            result = ::accept(listener.native->value,
                addr ? reinterpret_cast<sockaddr*>(&peer) : nullptr, addr ? &peer_length : nullptr);
        } while (result == INVALID_NATIVE_SOCKET && host_timeout_ended_accept(*listener.native));
#ifdef _WIN32
        if (result == INVALID_NATIVE_SOCKET && WSAGetLastError() == WSAEWOULDBLOCK && !listener.native->nonblock) {
            const bool ended = socket_ended(s, listener);
            WSASetLastError(ended ? WSAECONNABORTED : WSAEWOULDBLOCK);
            if (ended) return result;
        }
#endif
        if (result != INVALID_NATIVE_SOCKET || (listener.native->shutdownFlags.load() & KernelSocketPoll::ReceiveShut) == 0) return result;
#ifdef _WIN32
        readShut = WSAGetLastError() == WSAEWOULDBLOCK;
        if (readShut) WSASetLastError(WSAECONNABORTED);
#else
        readShut = errno == EINVAL || errno == EAGAIN || errno == EWOULDBLOCK;
#endif
        return result;
    }, false);
    if (accepted == INVALID_NATIVE_SOCKET) return fail(readShut ? (listener.native->nonblock ? NET_EAGAIN : NET_ECONNABORTED) : native_error());
    std::shared_ptr<NativeSocketHandle> handle;
    try {
        handle = std::make_shared<NativeSocketHandle>(accepted, true);
    } catch (const std::bad_alloc&) {
        close_socket(accepted);
        return fail(12);
    }
    Sock connection;
    connection.family = listener.family;
    connection.type = NET_SOCK_STREAM;
    connection.guestType = listener.guestType;
    connection.protocol = listener.protocol;
    connection.connectAttempted = true;
    connection.tcpMaximumSegment = listener.family == NET_AF_INET6 ? NET_TCP_DEFAULT_MAXSEG6 : NET_TCP_DEFAULT_MAXSEG;
    connection.reuseFlags = listener.reuseFlags;
    connection.tcpKeepIdle = listener.tcpKeepIdle;
    connection.tcpKeepInterval = listener.tcpKeepInterval;
    connection.tcpKeepCount = listener.tcpKeepCount;
    connection.native = std::move(handle);
    bool inheritNonblock = false;
    {
        std::lock_guard statusLock(listener.native->statusMutex);
        inheritNonblock = listener.native->nonblock;
        connection.native->ipOptions.tcpFlags = listener.native->ipOptions.tcpFlags & NET_TF_NOPUSH;
        connection.native->status = listener.native->status;
        connection.native->ipOptions.ipTimeToLive = listener.native->ipOptions.ipTimeToLive;
        connection.native->ipOptions.ipTypeOfService = listener.native->ipOptions.ipTypeOfService;
        connection.native->ipOptions.keptFlags = listener.native->ipOptions.keptFlags;
        connection.native->ipOptions.noSignal = listener.native->ipOptions.noSignal;
        connection.native->ipOptions.sendBuffer = listener.native->ipOptions.sendBuffer;
        connection.native->ipOptions.receiveBuffer = listener.native->ipOptions.receiveBuffer;
        connection.native->ipOptions.sendLowWater = listener.native->ipOptions.sendLowWater;
        connection.native->ipOptions.receiveLowWater = listener.native->ipOptions.receiveLowWater;
    }
    connection.native->receiveTimeout = listener.native->receiveTimeout.load();
    connection.native->sendTimeout = listener.native->sendTimeout.load();
    {
        std::lock_guard lk(g_mutex);
        const auto it = g_socks.find(s);
        if (it != g_socks.end() && it->second.pendingAccepts > 0) --it->second.pendingAccepts;
    }
    const int descriptor = KernelReserveSocketNumber_nid_no_patch(static_cast<std::uintptr_t>(connection.native->value));
    if (descriptor < 0) return fail(-descriptor);
    {
        std::lock_guard lk(g_mutex);
        const auto current = g_socks.find(s);
        if (current != g_socks.end() && current->second.native == listener.native) {
            connection.reuseFlags = current->second.reuseFlags;
            connection.tcpKeepIdle = current->second.tcpKeepIdle;
            connection.tcpKeepInterval = current->second.tcpKeepInterval;
            connection.tcpKeepCount = current->second.tcpKeepCount;
        }
        g_socks.emplace(descriptor, connection);
    }
    if (inheritNonblock) {
        const int enabled = 1;
        if (sceNetSetsockopt(descriptor, NET_SOL_SOCKET, NET_SO_NBIO, &enabled, sizeof(enabled)) != 0) {
            const int error = *errno_slot();
            sceNetSocketClose(descriptor);
            return fail(error);
        }
    }
    if (addr) {
        std::array<std::uint8_t, 28> bytes{};
        const bool converted = native_to_guest_address(peer, bytes.data(), &capacity);
        if (!converted || !GuestCopyOut_nid_no_patch(addr, bytes.data(), capacity) ||
            !GuestCopyOut_nid_no_patch(addrlen, &capacity, sizeof(capacity))) {
            sceNetSocketClose(descriptor);
            return fail(converted ? NET_EFAULT : NET_EAFNOSUPPORT);
        }
    }
    return descriptor;
}

static std::uint16_t& native_port(sockaddr_storage& address) {
    return address.ss_family == AF_INET ? reinterpret_cast<sockaddr_in&>(address).sin_port : reinterpret_cast<sockaddr_in6&>(address).sin6_port;
}

static int disconnect_datagram(const Sock& socket) {
    const auto value = socket.native->value;
    sockaddr_storage peer{};
    NativeLength peer_length = sizeof(peer);
    if (::getpeername(value, reinterpret_cast<sockaddr*>(&peer), &peer_length) != 0) return 0;
    sockaddr_storage local{};
    NativeLength local_length = sizeof(local);
    if (::getsockname(value, reinterpret_cast<sockaddr*>(&local), &local_length) != 0) return fail(native_error());
#ifdef _WIN32
    {
        BOOL off = FALSE;
        DWORD returned = 0;
        if (WSAIoctl(value, SIO_UDP_CONNRESET, &off, sizeof(off), nullptr, 0, &returned, nullptr, nullptr) != 0)
            return fail(native_error());
    }
    sockaddr_storage unspecified{};
    unspecified.ss_family = local.ss_family;
    if (::connect(value, reinterpret_cast<const sockaddr*>(&unspecified), local_length) != 0) {
        const int error = native_error();
        BOOL on = TRUE;
        DWORD returned = 0;
        WSAIoctl(value, SIO_UDP_CONNRESET, &on, sizeof(on), nullptr, 0, &returned, nullptr, nullptr);
        return fail(error);
    }
#else
    sockaddr unspecified{};
    unspecified.sa_family = AF_UNSPEC;
    if (::connect(value, &unspecified, sizeof(unspecified)) != 0) {
        const int error = native_error();
        peer_length = sizeof(peer);
        if (::getpeername(value, reinterpret_cast<sockaddr*>(&peer), &peer_length) == 0 || errno != ENOTCONN) return fail(error);
    }
#endif
    sockaddr_storage current{};
    NativeLength current_length = sizeof(current);
    if (::getsockname(value, reinterpret_cast<sockaddr*>(&current), &current_length) != 0) return fail(native_error());
    if (native_port(current) != 0) return 0;
    sockaddr_storage wildcard{};
    wildcard.ss_family = local.ss_family;
    native_port(wildcard) = native_port(local);
    if (::bind(value, reinterpret_cast<const sockaddr*>(&wildcard), local_length) != 0) return fail(native_error());
    return 0;
}

#ifdef _WIN32
extern "C" void RefuseClosedLoopbackAtOnce_nid_no_patch(SOCKET socket, const sockaddr* address);

static void LoopbackForUnspecifiedInet(sockaddr_storage& native) {
    if (native.ss_family == AF_INET) {
        auto& inet = reinterpret_cast<sockaddr_in&>(native);
        if (inet.sin_addr.s_addr == htonl(INADDR_ANY)) inet.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        return;
    }
    if (native.ss_family != AF_INET6) return;
    auto& address = reinterpret_cast<sockaddr_in6&>(native).sin6_addr;
    auto* bytes = address.s6_addr;
    if (IN6_IS_ADDR_V4MAPPED(&address) && (bytes[12] | bytes[13] | bytes[14] | bytes[15]) == 0) {
        bytes[12] = 127;
        bytes[15] = 1;
    }
}
#endif

#ifdef __APPLE__
static bool dropped_tcp_connection(int native) {
    const int saved = errno;
    tcp_connection_info info{};
    socklen_t size = sizeof(info);
    const bool dropped = ::getsockopt(native, IPPROTO_TCP, TCP_CONNECTION_INFO, &info, &size) == 0
        && size >= offsetof(tcp_connection_info, tcpi_state) + sizeof(info.tcpi_state)
        && info.tcpi_state == TCPS_CLOSED;
    errno = saved;
    return dropped;
}
#endif

#ifdef _WIN32
static bool pending_connect_refused(Sock& socket) {
    if (socket.connectPending) {
        int pending = 0;
        int size = sizeof(pending);
        if (::getsockopt(socket.native->value, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&pending), &size) == 0 && pending != 0) {
            socket.connectPending = false;
            socket.connectRefused = true;
        }
    }
    return socket.connectRefused;
}
#endif

#ifdef _WIN32
static void note_connect_pending(int s, const Sock& socket, bool pending) {
    std::lock_guard lock(g_mutex);
    const auto current = g_socks.find(s);
    if (current != g_socks.end() && current->second.native == socket.native) current->second.connectPending = pending;
}
#endif

#ifdef __linux__
static bool host_connecting(int native) {
    tcp_info info{};
    socklen_t size = sizeof(info);
    return ::getsockopt(native, IPPROTO_TCP, TCP_INFO, &info, &size) == 0 && info.tcpi_state == TCP_SYN_SENT;
}

static bool begin_connect(int s, const Sock& socket) {
    std::lock_guard lock(g_mutex);
    const auto current = g_socks.find(s);
    if (current == g_socks.end() || current->second.native != socket.native) return false;
    current->second.connectPending = true;
    ++current->second.connectsInHost;
    ++current->second.connectAttempt;
    return true;
}

static void end_connect(int s, const Sock& socket, bool pending) {
    const int saved = errno;
    std::lock_guard lock(g_mutex);
    const auto current = g_socks.find(s);
    if (current != g_socks.end() && current->second.native == socket.native) {
        if (current->second.connectsInHost > 0) --current->second.connectsInHost;
        current->second.connectPending = pending || current->second.connectsInHost > 0 || host_connecting(socket.native->value);
    }
    errno = saved;
}

static bool connect_still_waits(int s, const Sock& socket) {
    std::lock_guard lock(g_mutex);
    const auto current = g_socks.find(s);
    return current != g_socks.end() && current->second.native == socket.native && !current->second.aborted &&
        !socket.native->nonblock.load() && socket.native->shutdownFlags.load() == 0;
}

static bool send_before_connect(int s, const Sock& snapshot) {
    if (const auto hook = g_sendStartForTests.load()) hook(s);
    for (;;) {
        Sock socket;
        {
            std::lock_guard lock(g_mutex);
            const auto current = g_socks.find(s);
            if (current == g_socks.end() || current->second.native != snapshot.native) return false;
            socket = current->second;
        }
        if (!socket.connectPending) return false;
        if (socket.connectsInHost > 0) return true;
        pollfd entry{socket.native->value, POLLOUT, 0};
        int ready;
        do ready = ::poll(&entry, 1, 0); while (ready < 0 && errno == EINTR);
        if (ready < 0) throw std::runtime_error("sceNetSend: polling a pending connect failed, errno " + std::to_string(errno));
        if (const auto hook = g_sendPolledForTests.load()) hook(s);
        std::lock_guard lock(g_mutex);
        const auto current = g_socks.find(s);
        if (current == g_socks.end() || current->second.native != snapshot.native) return false;
        if (!current->second.connectPending || current->second.connectsInHost != 0 || current->second.connectAttempt != socket.connectAttempt) continue;
        if (ready == 0) return true;
        current->second.connectPending = false;
        return false;
    }
}
#endif

int APS5_VABI sceNetConnect(int s, const void* addr, uint32_t addrlen) {
    if (kernel_socket(s)) return kernel_result(connect_nid_postfix(s, addr, addrlen));
    Sock socket;
    {
        std::lock_guard lk(g_mutex);
        auto it = g_socks.find(s);
        if (it == g_socks.end()) return fail(NET_EBADF);
#ifdef _WIN32
        if (it->second.type == NET_SOCK_STREAM && pending_connect_refused(it->second)) return fail(NET_ECONNREFUSED);
#endif
        it->second.reported_error = 0;
        socket = it->second;
    }
    if (IsPeerSocket(socket)) NotImplemented_nid_no_patch(__func__);
    std::array<std::uint8_t, sizeof(sockaddr_storage)> address{};
    if (const int error = ReadGuestAddress(addr, addrlen, address)) return fail(error);
    if (socket.type == NET_SOCK_DGRAM && address[1] == 0) {
        if (const int error = disconnect_datagram(socket)) return error;
        return fail(GuestAddressError(socket, address, addrlen, true));
    }
    if (socket.listening) return fail(NET_EOPNOTSUPP);
    if (const int error = GuestAddressError(socket, address, addrlen, true)) return fail(error);
    sockaddr_storage native{};
    NativeLength native_length = 0;
    if (!guest_to_native_address(address.data(), addrlen, native, native_length)) return fail(NET_EINVAL);
    if (native.ss_family == AF_INET6 && IN6_IS_ADDR_UNSPECIFIED(&reinterpret_cast<sockaddr_in6&>(native).sin6_addr))
        std::memcpy(&reinterpret_cast<sockaddr_in6&>(native).sin6_addr, sce_net_in6addr_loopback_nid_postfix, sizeof(sce_net_in6addr_loopback_nid_postfix));
#ifdef _WIN32
    LoopbackForUnspecifiedInet(native);
    if (socket.type == NET_SOCK_STREAM) RefuseClosedLoopbackAtOnce_nid_no_patch(socket.native->value, reinterpret_cast<const sockaddr*>(&native));
#endif
    if (socket.type == NET_SOCK_STREAM && MulticastAddress(native) && !PeerConnected(socket)) return fail(NET_EAFNOSUPPORT);
    if (native.ss_family != (socket.family == NET_AF_INET ? AF_INET : AF_INET6)) return fail(NET_EAFNOSUPPORT);
    if ((socket.type == NET_SOCK_STREAM || socket.type == NET_SOCK_DGRAM) && native_port(native) == 0) {
        if (socket.type == NET_SOCK_DGRAM) {
            if (const int error = disconnect_datagram(socket)) return error;
            return fail(NET_EADDRNOTAVAIL);
        }
        sockaddr_storage peer{};
        NativeLength peer_length = sizeof(peer);
        if (::getpeername(socket.native->value, reinterpret_cast<sockaddr*>(&peer), &peer_length) != 0) return fail(NET_EADDRNOTAVAIL);
    }
    if (socket.type == NET_SOCK_STREAM) {
        std::lock_guard lock(g_mutex);
        const auto current = g_socks.find(s);
        if (current != g_socks.end() && current->second.native == socket.native) current->second.connectAttempted = true;
    }
    if (socket.native->connectExpired.load()) return fail(ExpiredConnectError(socket));
    const int connectTimeout = socket.native->connectTimeout;
#ifndef _WIN32
#ifdef __APPLE__
    if (socket.type == NET_SOCK_STREAM && !socket.native->nonblock) {
        const auto holder = GuestLoopbackSocket(native);
        if (holder.holding && !holder.listening) return fail(NET_ECONNREFUSED);
        if (holder.holding && holder.listening && connectTimeout > 0) {
            int backlog = 0;
            int pending = 0;
            {
                std::lock_guard lk(g_mutex);
                const auto it = g_socks.find(holder.descriptor);
                if (it != g_socks.end()) {
                    backlog = it->second.listenBacklog;
                    pending = it->second.pendingAccepts;
                }
            }
            const int effective = backlog < 0 ? 128 : backlog;
            if (pending > 3 * effective / 2) {
                (void)connect_within(socket.native->value, reinterpret_cast<const sockaddr*>(&native), native_length, connectTimeout);
                std::this_thread::sleep_for(std::chrono::microseconds(connectTimeout));
                NoteGuestListenerConnect(holder.descriptor);
                socket.native->syntheticConnectExpiry = true;
                socket.native->connectExpired = true;
                return fail(NET_EAGAIN);
            }
        }
    }
#endif
    if (socket.type == NET_SOCK_STREAM && connectTimeout > 0 && !socket.native->nonblock) {
#ifdef __linux__
        const bool timedBegan = begin_connect(s, socket);
        if (timedBegan) {
            if (const auto hook = g_connectStartForTests.load()) hook(s);
        }
#else
        if (const auto hook = g_connectStartForTests.load()) hook(s);
#endif
        const int error = connect_within(socket.native->value, reinterpret_cast<const sockaddr*>(&native), native_length, connectTimeout);
#ifdef __linux__
        if (timedBegan) end_connect(s, socket, false);
#endif
        if (error == CONNECT_EXPIRED) {
            socket.native->connectExpired = true;
            return fail(NET_EAGAIN);
        }
        if (error != 0) return fail(error);
#ifdef __APPLE__
        note_local_address(s, socket);
        NoteGuestListenerConnect(GuestLoopbackSocket(native).descriptor);
#endif
        return 0;
    }
#endif
#ifdef __linux__
    const bool began = socket.type == NET_SOCK_STREAM && begin_connect(s, socket);
    if (began) {
        if (const auto hook = g_connectStartForTests.load()) hook(s);
    }
#else
    if (socket.type == NET_SOCK_STREAM) {
        if (const auto hook = g_connectStartForTests.load()) hook(s);
    }
#endif
    int connected = ::connect(socket.native->value, reinterpret_cast<const sockaddr*>(&native), native_length);
#ifdef __linux__
    if (began && connected != 0 && errno == EINPROGRESS) {
        while (connected != 0 && (errno == EINPROGRESS || errno == EALREADY) && connect_still_waits(s, socket))
            connected = ::connect(socket.native->value, reinterpret_cast<const sockaddr*>(&native), native_length);
        if (connected != 0 && errno == EALREADY) errno = EINPROGRESS;
    }
#endif
    if (connected == 0) {
#ifdef _WIN32
        if (socket.type == NET_SOCK_STREAM) note_connect_pending(s, socket, false);
        if (socket.type == NET_SOCK_DGRAM) {
            BOOL on = TRUE;
            DWORD returned = 0;
            if (WSAIoctl(socket.native->value, SIO_UDP_CONNRESET, &on, sizeof(on), nullptr, 0, &returned, nullptr, nullptr) != 0)
                return fail(native_error());
        }
#elif defined(__linux__)
        if (began) end_connect(s, socket, false);
#endif
#if defined(_WIN32) || defined(__APPLE__)
        note_local_address(s, socket);
#endif
#ifdef __APPLE__
        if (socket.type == NET_SOCK_STREAM) NoteGuestListenerConnect(GuestLoopbackSocket(native).descriptor);
#endif
        return 0;
    }
#ifdef _WIN32
    const int connectError = WSAGetLastError();
    if (socket.type == NET_SOCK_STREAM) note_connect_pending(s, socket, (connectError == WSAEWOULDBLOCK && socket.native->nonblock) || connectError == WSAEALREADY);
    WSASetLastError(connectError);
    if (connectError == WSAEWOULDBLOCK) {
        if (socket.native->nonblock) return fail(NET_EINPROGRESS);
        const int ready = wait_for_connect(s, socket, connectTimeout);
        if (ready == CONNECT_ENDED) return fail(NET_ECONNABORTED);
        if (ready < 0) return fail(native_error());
        if (ready == 0) {
            socket.native->connectExpired = true;
            return fail(NET_EAGAIN);
        }
        int error = 0;
        int size = sizeof(error);
        if (::getsockopt(socket.native->value, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) != 0)
            return fail(native_error());
        return error == 0 ? 0 : fail(net_error(error));
    }
#elif defined(__APPLE__)
    if (socket.type == NET_SOCK_STREAM && errno == EISCONN && dropped_tcp_connection(socket.native->value)) return fail(NET_ECONNREFUSED);
#elif defined(__linux__)
    if (began) end_connect(s, socket, errno == EINPROGRESS || errno == EALREADY || errno == EINTR);
#endif
    return fail(native_error());
}

static bool datagram_queue_empty(const Sock& socket) {
    if (socket.type != NET_SOCK_DGRAM) return false;
#ifdef _WIN32
    WSAPOLLFD state{};
    state.fd = socket.native->value;
    state.events = POLLRDNORM;
    return WSAPoll(&state, 1, 0) == 0;
#else
    pollfd state{};
    state.fd = socket.native->value;
    state.events = POLLIN;
    return ::poll(&state, 1, 0) == 0;
#endif
}

static int64_t ReceiveStream(int s, void* buf, size_t len, int flags) {
    if (!message_flags_supported(flags, NET_MSG_PEEK | NET_MSG_DONTWAIT)) return fail(NET_EOPNOTSUPP);
    if (!buf && len) return fail(NET_EINVAL);
    if (len > INT_MAX) return fail(NET_EMSGSIZE);
    Sock socket;
    {
        std::lock_guard lk(g_mutex);
        auto it = g_socks.find(s);
        if (it == g_socks.end()) return fail(NET_EBADF);
        socket = it->second;
    }
    const auto started = std::chrono::steady_clock::now();
    if (const int wait = wait_for_local_address(s, socket, len == 0, flags, started)) return wait == RECEIVE_NOTHING ? 0 : fail(wait);
    const GuestArena::HostWrite destination(len == 0 ? nullptr : buf, len);
    if (!destination.Open()) return fail(NET_EFAULT);
    if (len == 0 && datagram_queue_empty(socket)) return 0;
    const int result = native_transfer(*socket.native, flags, false, [&](int, int attemptFlags) {
        return ::recv(socket.native->value, static_cast<char*>(buf), static_cast<int>(len), native_message_flags(attemptFlags));
    }, true, 0, started);
#ifdef _WIN32
    if (result < 0 && socket.type == NET_SOCK_DGRAM && WSAGetLastError() == WSAEMSGSIZE) return static_cast<int64_t>(len);
#endif
    if (!receive_failed(s, socket, result)) return result;
    const int error = receive_error(s, socket, flags);
    return error == RECEIVE_NOTHING ? 0 : fail(error);
}

int64_t APS5_VABI sceNetRecv(int s, void* buf, size_t len, int flags) {
    if (kernel_socket(s)) return kernel_result(recv_nid_postfix(s, buf, len, flags));
    if ((flags & NET_MSG_WAITALL) != 0) return sceNetRecvfrom(s, buf, len, flags, nullptr, nullptr);
    const int64_t result = ReceiveStream(s, buf, len, flags);
    if (result >= 0 && IsPeerDescriptor(s)) NotImplemented_nid_no_patch(__func__);
    return result;
}

int64_t APS5_VABI GuestNetRecv_nid_no_patch(int s, void* buf, size_t len, int flags) {
    return sceNetRecv(s, buf, len, flags);
}

static int64_t ReceiveFrom(int s, void* buf, size_t len, int flags, void* from, uint32_t* fromlen, bool waitForRemainder = false) {
    if (!message_flags_supported(flags, NET_MSG_PEEK | NET_MSG_DONTWAIT)) return fail(NET_EOPNOTSUPP);
    if (!buf && len) return fail(NET_EINVAL);
    if (len > INT_MAX) return fail(NET_EMSGSIZE);
    if (from && !fromlen) return fail(NET_EINVAL);
    Sock socket;
    {
        std::lock_guard lk(g_mutex);
        auto it = g_socks.find(s);
        if (it == g_socks.end()) return fail(NET_EBADF);
        socket = it->second;
    }
    std::uint32_t capacity = 0;
    if (from && (!GuestCopyIn_nid_no_patch(&capacity, fromlen, sizeof(capacity)) ||
        !GuestCopyOut_nid_no_patch(fromlen, &capacity, sizeof(capacity)))) return fail(NET_EFAULT);
    const auto started = std::chrono::steady_clock::now();
    if (const int wait = wait_for_local_address(s, socket, len == 0, flags, started)) {
        if (wait != RECEIVE_NOTHING) return fail(wait);
        constexpr std::uint32_t empty = 0;
        if (from && !GuestCopyOut_nid_no_patch(fromlen, &empty, sizeof(empty))) return fail(NET_EFAULT);
        return 0;
    }
    const bool returnAddress = from != nullptr && socket.type == NET_SOCK_DGRAM;
    const auto addressBytes = returnAddress ?
        std::min<std::uint32_t>(capacity, socket.family == NET_AF_INET ? 16u : 28u) : 0u;
    const GuestArena::HostWrite addressOutput(addressBytes == 0 ? nullptr : from, addressBytes);
    if (!addressOutput.Open()) return fail(NET_EFAULT);
    const GuestArena::HostWrite destination(len == 0 ? nullptr : buf, len);
    if (!destination.Open()) return fail(NET_EFAULT);
    if (len == 0 && datagram_queue_empty(socket)) {
        constexpr std::uint32_t empty = 0;
        if (from && !GuestCopyOut_nid_no_patch(fromlen, &empty, sizeof(empty))) return fail(NET_EFAULT);
        return 0;
    }
    sockaddr_storage peer{};
    NativeLength peer_length = sizeof(peer);
    const auto receive = [&](int, int attemptFlags) {
        peer_length = sizeof(peer);
        return ::recvfrom(socket.native->value, static_cast<char*>(buf), static_cast<int>(len),
            native_message_flags(attemptFlags), returnAddress ? reinterpret_cast<sockaddr*>(&peer) : nullptr, returnAddress ? &peer_length : nullptr);
    };
    int result = waitForRemainder ? receive_remainder(*socket.native, flags, receive)
                                 : native_transfer(*socket.native, flags, false, receive, true, 0, started);
#ifdef _WIN32
    if (result < 0 && socket.type == NET_SOCK_DGRAM && WSAGetLastError() == WSAEMSGSIZE) result = static_cast<int>(len);
#endif
    if (receive_failed(s, socket, result)) {
        const int error = receive_error(s, socket, waitForRemainder ? flags | NET_MSG_PEEK : flags);
        if (error != RECEIVE_NOTHING) return fail(error);
        constexpr std::uint32_t empty = 0;
        if (from && !GuestCopyOut_nid_no_patch(fromlen, &empty, sizeof(empty))) return fail(NET_EFAULT);
        return 0;
    }
    if (from) {
        std::array<std::uint8_t, 28> bytes{};
        if (!returnAddress) capacity = 0;
        else if (!native_to_guest_address(peer, bytes.data(), &capacity)) return fail(NET_EAFNOSUPPORT);
        if (!GuestCopyOut_nid_no_patch(from, bytes.data(), capacity) ||
            !GuestCopyOut_nid_no_patch(fromlen, &capacity, sizeof(capacity))) return fail(NET_EFAULT);
    }
    return result;
}

static int64_t ReceiveAll(int s, void* buf, size_t len, int flags, void* from, uint32_t* fromlen) {
    const int single = flags & ~NET_MSG_WAITALL;
    if ((flags & NET_MSG_PEEK) != 0 || !IsStreamSocket(s)) return ReceiveFrom(s, buf, len, single, from, fromlen);
    size_t received = 0;
    for (;;) {
        const auto result = ReceiveFrom(s, buf == nullptr ? nullptr : static_cast<char*>(buf) + received, len - received, single, from, fromlen, received != 0);
        if (result < 0) return received > 0 ? static_cast<int64_t>(received) : result;
        received += static_cast<size_t>(result);
        if (result == 0 || received == len) return static_cast<int64_t>(received);
    }
}

int64_t APS5_VABI sceNetRecvfrom(int s, void* buf, size_t len, int flags, void* from, uint32_t* fromlen) {
    if (kernel_socket(s)) return kernel_result(recvfrom_nid_postfix(s, buf, len, flags, from, fromlen));
    const int64_t result = (flags & NET_MSG_WAITALL) != 0 ? ReceiveAll(s, buf, len, flags, from, fromlen) : ReceiveFrom(s, buf, len, flags, from, fromlen);
    if (result >= 0 && IsPeerDescriptor(s)) NotImplemented_nid_no_patch(__func__);
    return result;
}

static int send_error(const Sock& socket) {
#ifdef _WIN32
    const int error = WSAGetLastError();
    if (socket.type == NET_SOCK_DGRAM && error == WSAENOTCONN) return NET_EDESTADDRREQ;
    if (socket.type == NET_SOCK_STREAM && (error == WSAECONNABORTED || error == WSAECONNRESET)) return NET_EPIPE;
#else
    if (socket.type == NET_SOCK_STREAM && (errno == ECONNABORTED || errno == ECONNRESET)) return NET_EPIPE;
#endif
    return native_error();
}

int64_t APS5_VABI sceNetSend(int s, const void* buf, size_t len, int flags) {
    if (!message_flags_supported(flags, NET_MSG_DONTWAIT | NET_MSG_NOSIGNAL)) return fail(NET_EOPNOTSUPP);
    if (!buf && len) return fail(NET_EINVAL);
    if (len > INT_MAX) return fail(NET_EMSGSIZE);
    if (kernel_socket(s)) return kernel_result(send_nid_postfix(s, buf, len, flags | NET_MSG_NOSIGNAL));
    Sock socket;
    {
        std::lock_guard lk(g_mutex);
        auto it = g_socks.find(s);
        if (it == g_socks.end()) return fail(NET_EBADF);
        socket = it->second;
    }
    if (IsPeerSocket(socket)) NotImplemented_nid_no_patch(__func__);
    if (socket.type == NET_SOCK_STREAM && !socket.connectAttempted) return fail(NET_ENOTCONN);
#ifdef __linux__
    if (send_before_connect(s, socket)) return fail(NET_ENOTCONN);
#endif
#ifdef __APPLE__
    const auto result = send_stream_in_chunks(*socket.native, flags, static_cast<const char*>(buf), len, [&](const char* data, std::size_t size) {
        return ::send(socket.native->value, data, size, NATIVE_SEND_FLAGS | native_message_flags(flags));
    });
#else
    const int result = native_transfer(*socket.native, flags, true, [&](int offset, int attemptFlags) {
        return ::send(socket.native->value, offset ? static_cast<const char*>(buf) + offset : static_cast<const char*>(buf), static_cast<int>(len) - offset, NATIVE_SEND_FLAGS | native_message_flags(attemptFlags));
    }, true, static_cast<int>(len));
#endif
    return result >= 0 ? result : fail(send_error(socket));
}

int64_t APS5_VABI GuestNetSend_nid_no_patch(int s, const void* buf, size_t len, int flags) {
    return sceNetSend(s, buf, len, flags);
}

static bool GuestBufferReadable(const void* buffer, std::size_t length) {
    if (length == 0) return true;
    constexpr std::size_t page = 4096;
    const auto* bytes = static_cast<const unsigned char*>(buffer);
    unsigned char value;
    for (std::size_t done = 0; done < length; done += page)
        if (!GuestCopyIn_nid_no_patch(&value, bytes + done, 1)) return false;
    return GuestCopyIn_nid_no_patch(&value, bytes + (length - 1), 1);
}

static bool UnknownScope(const sockaddr_in6& address) {
    const auto& host = address.sin6_addr;
    if (address.sin6_scope_id == 0 || (!IN6_IS_ADDR_LINKLOCAL(&host) && !IN6_IS_ADDR_MC_LINKLOCAL(&host) && !IN6_IS_ADDR_MC_NODELOCAL(&host))) return false;
#ifdef _WIN32
    NET_LUID luid{};
    return ConvertInterfaceIndexToLuid(address.sin6_scope_id, &luid) != NO_ERROR;
#else
    char name[IF_NAMESIZE];
    return if_indextoname(address.sin6_scope_id, name) == nullptr;
#endif
}

static int ZeroPortAnswer(const Sock& socket, const sockaddr_storage& destination) {
    constexpr int NotAnswered = -1;
    constexpr int Sent = 0;
    if (socket.type != NET_SOCK_DGRAM) return NotAnswered;
    if (destination.ss_family == AF_INET6) {
        const auto& remote = reinterpret_cast<const sockaddr_in6&>(destination);
        if (remote.sin6_port != 0) return NotAnswered;
        if (UnknownScope(remote)) return NET_ENXIO;
        int ipv6Only = 0;
        NativeLength size = sizeof(ipv6Only);
        if (IN6_IS_ADDR_V4MAPPED(&remote.sin6_addr) &&
            (::getsockopt(socket.native->value, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<char*>(&ipv6Only), &size) || !ipv6Only)) return NotAnswered;
        return NET_EADDRNOTAVAIL;
    }
    if (destination.ss_family != AF_INET) return NotAnswered;
    const auto& remote = reinterpret_cast<const sockaddr_in&>(destination);
    if (remote.sin_port != 0) return NotAnswered;
    sockaddr_storage peer{};
    NativeLength peerSize = sizeof(peer);
    if (::getpeername(socket.native->value, reinterpret_cast<sockaddr*>(&peer), &peerSize) == 0) return NotAnswered;
    sockaddr_in local{};
    NativeLength localSize = sizeof(local);
    const bool bound = ::getsockname(socket.native->value, reinterpret_cast<sockaddr*>(&local), &localSize) == 0 && local.sin_port != 0 &&
        local.sin_addr.s_addr != htonl(INADDR_ANY);
    if (bound && remote.sin_addr.s_addr != htonl(INADDR_ANY) && remote.sin_addr.s_addr != htonl(INADDR_BROADCAST)) return Sent;
    return NET_EADDRNOTAVAIL;
}

static bool ConnectedDatagramDestination(const Sock& socket, const sockaddr_storage& destination) {
    if (socket.type != NET_SOCK_DGRAM) return false;
    if (destination.ss_family == AF_INET6 && reinterpret_cast<const sockaddr_in6&>(destination).sin6_port == 0) return false;
    sockaddr_storage peer{};
    NativeLength length = sizeof(peer);
    return ::getpeername(socket.native->value, reinterpret_cast<sockaddr*>(&peer), &length) == 0;
}

struct SendControl {
    const std::uint8_t* bytes = nullptr;
    std::size_t length = 0;
};

bool NativeDatagramConnected(const Sock& socket) {
    sockaddr_storage peer{};
    NativeLength length = sizeof(peer);
    return ::getpeername(socket.native->value, reinterpret_cast<sockaddr*>(&peer), &length) == 0;
}

bool HostInterfaceIndexExists(std::uint32_t index) {
#ifdef _WIN32
    NET_LUID luid{};
    return ConvertInterfaceIndexToLuid(index, &luid) == NO_ERROR;
#else
    char name[IF_NAMESIZE];
    return if_indextoname(index, name) != nullptr;
#endif
}

#ifndef _WIN32
struct HostInPktinfo {
    std::uint32_t ifindex;
    std::uint8_t specified[4];
    std::uint8_t address[4];
};
static_assert(sizeof(HostInPktinfo) == 12);

struct HostIn6Pktinfo {
    std::uint8_t address[16];
    std::uint32_t ifindex;
};
static_assert(sizeof(HostIn6Pktinfo) == 20);

void AppendHostControl(std::vector<std::uint8_t>& buffer, int level, int type, const void* data, std::size_t size) {
    const std::size_t offset = buffer.size();
    buffer.resize(offset + CMSG_SPACE(size), 0);
    auto* header = reinterpret_cast<cmsghdr*>(buffer.data() + offset);
    header->cmsg_len = CMSG_LEN(size);
    header->cmsg_level = level;
    header->cmsg_type = type;
    if (size != 0) std::memcpy(CMSG_DATA(header), data, size);
}

int NativeSendMessage(NativeSocket native, const void* data, std::size_t length, int flags,
    const sockaddr_storage* destination, NativeLength destinationLength, const std::vector<std::uint8_t>& control) {
    const char empty = 0;
    iovec vector{const_cast<char*>(data ? static_cast<const char*>(data) : &empty), length};
    msghdr message{};
    if (destination != nullptr) {
        message.msg_name = const_cast<sockaddr_storage*>(destination);
        message.msg_namelen = destinationLength;
    }
    message.msg_iov = &vector;
    message.msg_iovlen = 1;
    message.msg_control = control.empty() ? nullptr : const_cast<std::uint8_t*>(control.data());
    message.msg_controllen = control.size();
    return static_cast<int>(::sendmsg(native, &message, NATIVE_SEND_FLAGS | native_message_flags(flags)));
}
#endif

int PrepareIpv4SendControl(const char* apiName, const Sock& socket, const SendControl& control, std::vector<std::uint8_t>& host) {
    static_cast<void>(apiName);
    std::array<std::uint8_t, 4> source{};
    bool hasSource = false;
    std::optional<std::uint8_t> tos;
    std::ptrdiff_t remaining = static_cast<std::ptrdiff_t>(control.length);
    std::size_t offset = 0;
    while (remaining > 0) {
        if (remaining < static_cast<std::ptrdiff_t>(NET_CMSG_HEADER_BYTES)) return NET_EINVAL;
        std::uint32_t cmsgLength = 0;
        int level = 0;
        int type = 0;
        std::memcpy(&cmsgLength, control.bytes + offset, sizeof(cmsgLength));
        std::memcpy(&level, control.bytes + offset + 4, sizeof(level));
        std::memcpy(&type, control.bytes + offset + 8, sizeof(type));
        if (cmsgLength == 0 || static_cast<std::size_t>(cmsgLength) > static_cast<std::size_t>(remaining)) return NET_EINVAL;
        if (level == NET_IPPROTO_IP) {
            switch (type) {
                case NET_IP_SENDSRCADDR:
                    if (cmsgLength != NET_CMSG_DATA_OFFSET + sizeof(std::uint32_t)) return NET_EINVAL;
                    std::memcpy(source.data(), control.bytes + offset + NET_CMSG_DATA_OFFSET, source.size());
                    hasSource = true;
                    break;
                case NET_IP_TOS:
                    if (cmsgLength != NET_CMSG_DATA_OFFSET + sizeof(std::uint8_t)) return NET_EINVAL;
                    tos = control.bytes[offset + NET_CMSG_DATA_OFFSET];
                    break;
                case NET_IP_FLOWID:
                case NET_IP_FLOWTYPE:
                case NET_IP_RSSBUCKETID:
                    if (cmsgLength != NET_CMSG_DATA_OFFSET + sizeof(std::uint32_t)) return NET_EINVAL;
                    break;
                default:
                    return NET_ENOPROTOOPT;
            }
        }
        const std::size_t advance = (static_cast<std::size_t>(cmsgLength) + NET_CMSG_ALIGNMENT - 1) & ~static_cast<std::size_t>(NET_CMSG_ALIGNMENT - 1);
        if (advance >= static_cast<std::size_t>(remaining)) break;
        offset += advance;
        remaining -= static_cast<std::ptrdiff_t>(advance);
    }
    if (hasSource) {
        sockaddr_storage local{};
        NativeLength localLength = sizeof(local);
        if (::getsockname(socket.native->value, reinterpret_cast<sockaddr*>(&local), &localLength) != 0) return NET_EINVAL;
        std::uint16_t localPort = 0;
        bool localWildcard = false;
        if (local.ss_family == AF_INET) {
            const auto& local4 = reinterpret_cast<const sockaddr_in&>(local);
            localPort = local4.sin_port;
            localWildcard = local4.sin_addr.s_addr == htonl(INADDR_ANY);
        } else if (local.ss_family == AF_INET6) {
            const auto& local6 = reinterpret_cast<const sockaddr_in6&>(local);
            localPort = local6.sin6_port;
            if (IN6_IS_ADDR_V4MAPPED(&local6.sin6_addr)) {
                std::uint32_t mappedAddress = 0;
                std::memcpy(&mappedAddress, reinterpret_cast<const std::uint8_t*>(&local6.sin6_addr) + 12, sizeof(mappedAddress));
                localWildcard = mappedAddress == htonl(INADDR_ANY);
            } else if (IN6_IS_ADDR_UNSPECIFIED(&local6.sin6_addr)) {
                localWildcard = true;
            } else {
                return NET_EINVAL;
            }
        } else {
            return NET_EINVAL;
        }
        if (localPort == 0 || !localWildcard) return NET_EINVAL;
        bool sourceZero = true;
        for (const auto byte : source) {
            if (byte != 0) sourceZero = false;
        }
        if (sourceZero) return NET_EINVAL;
#ifndef _WIN32
        HostInPktinfo info{};
        std::memcpy(info.specified, source.data(), source.size());
        AppendHostControl(host, IPPROTO_IP, IP_PKTINFO, &info, sizeof(info));
#else
        NotImplemented_nid_no_patch(apiName);
#endif
    }
    if (tos) {
#ifndef _WIN32
        const int value = static_cast<int>(*tos);
        AppendHostControl(host, IPPROTO_IP, IP_TOS, &value, sizeof(value));
#else
        NotImplemented_nid_no_patch(apiName);
#endif
    }
    return 0;
}

int PrepareIpv6SendControl(const char* apiName, const Sock& socket, const SendControl& control, std::vector<std::uint8_t>& host) {
    static_cast<void>(socket);
    std::optional<std::array<std::uint8_t, 20>> pktinfo;
    std::optional<int> hoplimit;
    std::optional<int> tclass;
    bool dontfrag = false;
    std::ptrdiff_t remaining = static_cast<std::ptrdiff_t>(control.length);
    std::size_t offset = 0;
    while (remaining > 0) {
        if (remaining < static_cast<std::ptrdiff_t>(NET_CMSG_DATA_OFFSET)) return NET_EINVAL;
        std::uint32_t cmsgLength = 0;
        int level = 0;
        int type = 0;
        std::memcpy(&cmsgLength, control.bytes + offset, sizeof(cmsgLength));
        std::memcpy(&level, control.bytes + offset + 4, sizeof(level));
        std::memcpy(&type, control.bytes + offset + 8, sizeof(type));
        if (cmsgLength == 0 || static_cast<std::size_t>(cmsgLength) > static_cast<std::size_t>(remaining)) return NET_EINVAL;
        if (level == NET_IPPROTO_IPV6) {
            const int dataLength = static_cast<int>(cmsgLength) - static_cast<int>(NET_CMSG_DATA_OFFSET);
            const std::uint8_t* data = control.bytes + offset + NET_CMSG_DATA_OFFSET;
            switch (type) {
                case NET_IPV6_2292PKTINFO:
                case NET_IPV6_PKTINFO: {
                    if (dataLength != 20) return NET_EINVAL;
                    if (data[0] == 0xff) return NET_EINVAL;
                    std::uint32_t ifindex = 0;
                    std::memcpy(&ifindex, data + 16, sizeof(ifindex));
                    if (ifindex != 0 && !HostInterfaceIndexExists(ifindex)) return NET_ENXIO;
                    std::array<std::uint8_t, 20> value{};
                    std::memcpy(value.data(), data, value.size());
                    pktinfo = value;
                    break;
                }
                case NET_IPV6_2292HOPLIMIT:
                case NET_IPV6_HOPLIMIT: {
                    if (dataLength != sizeof(int)) return NET_EINVAL;
                    int value = 0;
                    std::memcpy(&value, data, sizeof(value));
                    if (value < -1 || value > 255) return NET_EINVAL;
                    hoplimit = value;
                    break;
                }
                case NET_IPV6_TCLASS: {
                    if (dataLength != sizeof(int)) return NET_EINVAL;
                    int value = 0;
                    std::memcpy(&value, data, sizeof(value));
                    if (value < -1 || value > 255) return NET_EINVAL;
                    tclass = value;
                    break;
                }
                case NET_IPV6_DONTFRAG: {
                    if (dataLength != sizeof(int)) return NET_EINVAL;
                    int value = 0;
                    std::memcpy(&value, data, sizeof(value));
                    dontfrag = value != 0;
                    break;
                }
                case NET_IPV6_2292NEXTHOP:
                case NET_IPV6_NEXTHOP: {
                    if (dataLength == 0) break;
                    if (dataLength < 16 || dataLength < data[0]) return NET_EINVAL;
                    if (data[1] != NET_AF_INET6) return NET_EAFNOSUPPORT;
                    if (data[0] != 28) return NET_EINVAL;
                    bool zero = true;
                    for (int i = 8; i < 24; ++i) {
                        if (data[i] != 0) zero = false;
                    }
                    if (zero || data[8] == 0xff) return NET_EINVAL;
                    NotImplemented_nid_no_patch(apiName);
                }
                case NET_IPV6_2292HOPOPTS:
                case NET_IPV6_HOPOPTS:
                case NET_IPV6_2292DSTOPTS:
                case NET_IPV6_DSTOPTS:
                case NET_IPV6_RTHDRDSTOPTS: {
                    if (dataLength == 0) break;
                    if (dataLength < 2) return NET_EINVAL;
                    const int headerLength = (static_cast<int>(data[1]) + 1) << 3;
                    if (dataLength != headerLength) return NET_EINVAL;
                    NotImplemented_nid_no_patch(apiName);
                }
                case NET_IPV6_2292RTHDR:
                case NET_IPV6_RTHDR: {
                    if (dataLength == 0) break;
                    if (dataLength < 4) return NET_EINVAL;
                    const int headerLength = (static_cast<int>(data[1]) + 1) << 3;
                    if (dataLength != headerLength) return NET_EINVAL;
                    if (data[2] != 0) return NET_EINVAL;
                    if (data[1] == 0 || (data[1] % 2) != 0 || data[1] / 2 != data[3]) return NET_EINVAL;
                    NotImplemented_nid_no_patch(apiName);
                }
                case NET_IPV6_USE_MIN_MTU: {
                    if (dataLength != sizeof(int)) return NET_EINVAL;
                    int value = 0;
                    std::memcpy(&value, data, sizeof(value));
                    if (value < -1 || value > 1) return NET_EINVAL;
                    NotImplemented_nid_no_patch(apiName);
                }
                case NET_IPV6_PREFER_TEMPADDR: {
                    if (dataLength != sizeof(int)) return NET_EINVAL;
                    int value = 0;
                    std::memcpy(&value, data, sizeof(value));
                    if (value < -1 || value > 1) return NET_EINVAL;
                    NotImplemented_nid_no_patch(apiName);
                }
                default:
                    return NET_ENOPROTOOPT;
            }
        }
        const std::size_t advance = (static_cast<std::size_t>(cmsgLength) + NET_CMSG_ALIGNMENT - 1) & ~static_cast<std::size_t>(NET_CMSG_ALIGNMENT - 1);
        if (advance >= static_cast<std::size_t>(remaining)) break;
        offset += advance;
        remaining -= static_cast<std::ptrdiff_t>(advance);
    }
    if (pktinfo) {
        bool specified = false;
        for (int i = 0; i < 16; ++i) {
            if ((*pktinfo)[i] != 0) specified = true;
        }
        std::uint32_t ifindex = 0;
        std::memcpy(&ifindex, pktinfo->data() + 16, sizeof(ifindex));
        if (specified || ifindex != 0) {
#ifndef _WIN32
            HostIn6Pktinfo info{};
            std::memcpy(info.address, pktinfo->data(), 16);
            info.ifindex = ifindex;
            AppendHostControl(host, IPPROTO_IPV6, IPV6_PKTINFO, &info, sizeof(info));
#else
            NotImplemented_nid_no_patch(apiName);
#endif
        }
    }
    if (hoplimit && *hoplimit != -1) {
#ifndef _WIN32
        AppendHostControl(host, IPPROTO_IPV6, IPV6_HOPLIMIT, &*hoplimit, sizeof(*hoplimit));
#else
        NotImplemented_nid_no_patch(apiName);
#endif
    }
    if (tclass && *tclass != -1) {
#ifndef _WIN32
        AppendHostControl(host, IPPROTO_IPV6, IPV6_TCLASS, &*tclass, sizeof(*tclass));
#else
        NotImplemented_nid_no_patch(apiName);
#endif
    }
    if (dontfrag) {
#if !defined(_WIN32) && defined(IPV6_DONTFRAG)
        const int value = 1;
        AppendHostControl(host, IPPROTO_IPV6, IPV6_DONTFRAG, &value, sizeof(value));
#else
        NotImplemented_nid_no_patch(apiName);
#endif
    }
    return 0;
}

int SendControlFamily(const Sock& socket, const sockaddr_storage* destination) {
    if (socket.family == NET_AF_INET) return AF_INET;
    if (socket.family != NET_AF_INET6) return 0;
    sockaddr_storage target{};
    if (destination != nullptr) {
        target = *destination;
    } else {
        NativeLength length = sizeof(target);
        if (::getpeername(socket.native->value, reinterpret_cast<sockaddr*>(&target), &length) != 0) return AF_INET6;
    }
    if (target.ss_family == AF_INET) return AF_INET;
    if (socket.type == NET_SOCK_DGRAM && target.ss_family == AF_INET6 &&
        IN6_IS_ADDR_V4MAPPED(&reinterpret_cast<const sockaddr_in6&>(target).sin6_addr)) {
        int ipv6Only = 1;
        NativeLength size = sizeof(ipv6Only);
        if (::getsockopt(socket.native->value, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<char*>(&ipv6Only), &size) == 0 && ipv6Only == 0) return AF_INET;
    }
    return AF_INET6;
}

int PrepareSendControl(const char* apiName, const Sock& socket, const sockaddr_storage* destination, const SendControl& control, std::vector<std::uint8_t>& host) {
    if (socket.family == NET_AF_INET && socket.type == NET_SOCK_RAW) return 0;
    const int family = SendControlFamily(socket, destination);
    if (family == AF_INET) return PrepareIpv4SendControl(apiName, socket, control, host);
    if (family == AF_INET6) return PrepareIpv6SendControl(apiName, socket, control, host);
    return NET_EOPNOTSUPP;
}

int StreamControlError(const Sock& socket) {
    if ((socket.native->shutdownFlags.load() & KernelSocketPoll::SendShut) != 0) return NET_EPIPE;
    int pending = 0;
    NativeLength length = sizeof(pending);
    if (::getsockopt(socket.native->value, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&pending), &length) != 0 || pending == 0) return NET_EINVAL;
#ifdef _WIN32
    if (pending == WSAECONNRESET || pending == WSAECONNABORTED) return NET_EPIPE;
#else
    if (pending == ECONNRESET || pending == ECONNABORTED) return NET_EPIPE;
#endif
    return net_error(pending);
}

int64_t SendSocketData(const char* apiName, int s, const void* buf, size_t len, int flags, const void* to, uint32_t tolen, const SendControl& control) {
    if (!message_flags_supported(flags, NET_MSG_DONTWAIT | NET_MSG_NOSIGNAL)) return fail(NET_EOPNOTSUPP);
    if (!buf && len) return fail(NET_EINVAL);
    if (len > INT_MAX) return fail(NET_EMSGSIZE);
    if (kernel_socket(s)) return kernel_result(sendto_nid_postfix(s, buf, len, flags | NET_MSG_NOSIGNAL, to, tolen));
    Sock socket;
    {
        std::lock_guard lk(g_mutex);
        auto it = g_socks.find(s);
        if (it == g_socks.end()) return fail(NET_EBADF);
        socket = it->second;
    }
    if (IsPeerSocket(socket)) NotImplemented_nid_no_patch(apiName);
    const bool hasControl = control.bytes != nullptr && control.length != 0;
    std::vector<std::uint8_t> hostControl;
#ifdef __APPLE__
    std::int64_t result;
#else
    int result;
#endif
    if (to && socket.type == NET_SOCK_STREAM) {
        sockaddr_storage peer{};
        NativeLength peerLength = sizeof(peer);
        if (::getpeername(socket.native->value, reinterpret_cast<sockaddr*>(&peer), &peerLength) == 0) {
            if (tolen > 255) return fail(NET_ENAMETOOLONG);
            if (tolen < 2) return fail(NET_EINVAL);
            std::array<std::uint8_t, 255> ignored{};
            if (!GuestSocketReadGuest_nid_no_patch(ignored.data(), to, tolen)) return fail(NET_EFAULT);
            to = nullptr;
            tolen = 0;
        }
    }
    if (!to) {
        if (tolen != 0) return fail(NET_EINVAL);
        if (socket.type == NET_SOCK_STREAM && !socket.connectAttempted) return fail(NET_ENOTCONN);
#ifdef __linux__
        if (send_before_connect(s, socket)) return fail(NET_ENOTCONN);
#endif
        if (hasControl) {
            if (socket.type == NET_SOCK_STREAM) return fail(StreamControlError(socket));
            if (socket.type == NET_SOCK_DGRAM && !NativeDatagramConnected(socket)) return fail(NET_EDESTADDRREQ);
            if (const int error = PrepareSendControl(apiName, socket, nullptr, control, hostControl); error != 0) return fail(error);
        }
#ifndef _WIN32
        if (!hostControl.empty()) {
            result = native_transfer(*socket.native, flags, true, [&](int offset, int attemptFlags) {
                return NativeSendMessage(socket.native->value,
                    offset ? static_cast<const char*>(buf) + offset : buf,
                    static_cast<std::size_t>(static_cast<int>(len) - offset), attemptFlags, nullptr, 0, hostControl);
            }, true, static_cast<int>(len));
        } else
#endif
        {
#ifdef __APPLE__
            result = send_stream_in_chunks(*socket.native, flags, static_cast<const char*>(buf), len, [&](const char* data, std::size_t size) {
                return ::send(socket.native->value, data, size, NATIVE_SEND_FLAGS | native_message_flags(flags));
            });
#else
            result = native_transfer(*socket.native, flags, true, [&](int offset, int attemptFlags) {
                return ::send(socket.native->value, offset ? static_cast<const char*>(buf) + offset : static_cast<const char*>(buf), static_cast<int>(len) - offset, NATIVE_SEND_FLAGS | native_message_flags(attemptFlags));
            }, true, static_cast<int>(len));
#endif
        }
    } else {
        if (tolen > 255) return fail(NET_ENAMETOOLONG);
        if (tolen < 2) return fail(NET_EINVAL);
        std::array<std::uint8_t, sizeof(sockaddr_storage)> address{};
        const auto address_length = std::min<std::uint32_t>(tolen, address.size());
        if (address_length && !GuestSocketReadGuest_nid_no_patch(address.data(), to, address_length)) return fail(NET_EFAULT);
        std::uint32_t checked = tolen;
        if (const int error = GuestAddressError(socket, address, checked, false))
            return fail(socket.type == NET_SOCK_DGRAM && !GuestBufferReadable(buf, len) ? NET_EFAULT : error);
        sockaddr_storage destination{};
        NativeLength destination_length = 0;
        if (!guest_to_native_address(address.data(), address_length, destination, destination_length)) return fail(NET_EINVAL);
        if (destination.ss_family != (socket.family == NET_AF_INET ? AF_INET : AF_INET6)) return fail(NET_EAFNOSUPPORT);
        if (hasControl) {
            if (socket.type == NET_SOCK_STREAM) return fail(StreamControlError(socket));
            if (const int error = PrepareSendControl(apiName, socket, &destination, control, hostControl); error != 0) return fail(error);
        }
        if (ConnectedDatagramDestination(socket, destination)) return fail(GuestBufferReadable(buf, len) ? NET_EISCONN : NET_EFAULT);
        if (const int answer = ZeroPortAnswer(socket, destination); answer >= 0) {
            if (!GuestBufferReadable(buf, len)) return fail(NET_EFAULT);
            return answer == 0 ? static_cast<int64_t>(len) : fail(answer);
        }
#ifndef _WIN32
        if (!hostControl.empty()) {
            result = native_transfer(*socket.native, flags, true, [&](int offset, int attemptFlags) {
                return NativeSendMessage(socket.native->value,
                    offset ? static_cast<const char*>(buf) + offset : buf,
                    static_cast<std::size_t>(static_cast<int>(len) - offset), attemptFlags, &destination, destination_length, hostControl);
            }, true, static_cast<int>(len));
        } else
#endif
        {
#ifdef __APPLE__
            result = send_stream_in_chunks(*socket.native, flags, static_cast<const char*>(buf), len, [&](const char* data, std::size_t size) {
                return ::sendto(socket.native->value, data, size, NATIVE_SEND_FLAGS | native_message_flags(flags),
                    reinterpret_cast<const sockaddr*>(&destination), destination_length);
            });
#else
#ifdef _WIN32
            LoopbackForUnspecifiedInet(destination);
#endif
            result = native_transfer(*socket.native, flags, true, [&](int offset, int attemptFlags) {
                return ::sendto(socket.native->value, offset ? static_cast<const char*>(buf) + offset : static_cast<const char*>(buf), static_cast<int>(len) - offset, NATIVE_SEND_FLAGS | native_message_flags(attemptFlags),
                    reinterpret_cast<const sockaddr*>(&destination), destination_length);
            }, true, static_cast<int>(len));
#endif
        }
    }
    if (result < 0) return fail(send_error(socket));
#if defined(_WIN32) || defined(__APPLE__)
    note_local_address(s, socket);
#endif
    return result;
}

int64_t APS5_VABI sceNetSendto(int s, const void* buf, size_t len, int flags, const void* to, uint32_t tolen) {
    return SendSocketData(__func__, s, buf, len, flags, to, tolen, SendControl{});
}

int64_t APS5_VABI sceNetSendmsg(int s, const NetMsghdr* msg, int flags) {
    if (!msg) return fail(NET_EFAULT);
    NetMsghdr message{};
    if (!GuestSocketReadGuest_nid_no_patch(&message, msg, sizeof(message))) return fail(NET_EFAULT);
    std::vector<NetIovec> vectors;
    if (message.iov && message.iov_length > 0 && message.iov_length <= NET_UIO_MAXIOV) {
        vectors.resize(static_cast<std::size_t>(message.iov_length));
        if (!GuestSocketReadGuest_nid_no_patch(vectors.data(), message.iov, vectors.size() * sizeof(NetIovec))) return fail(NET_EFAULT);
        message.iov = vectors.data();
    }
    const auto total = message_length(&message);
    if (total < 0) return total;
    std::vector<std::uint8_t> control;
    if (message.control) {
        if (message.control_length < NET_CMSG_HEADER_BYTES || message.control_length > NET_CONTROL_MAXIMUM) return fail(NET_EINVAL);
        try {
            control.resize(message.control_length);
        } catch (const std::bad_alloc&) {
            return fail(55);
        }
        if (!GuestSocketReadGuest_nid_no_patch(control.data(), message.control, control.size())) return fail(NET_EFAULT);
    }
    std::vector<char> buffer;
    try {
        buffer.resize(static_cast<std::size_t>(total));
    } catch (const std::bad_alloc&) {
        return fail(55);
    }
    std::size_t offset = 0;
    for (const auto& entry : vectors) {
        if (entry.length && !GuestSocketReadGuest_nid_no_patch(buffer.data() + offset, entry.base, entry.length)) return fail(NET_EFAULT);
        offset += entry.length;
    }
    return SendSocketData(__func__, s, buffer.data(), buffer.size(), flags, message.name, message.name ? message.name_length : 0u,
        SendControl{control.data(), control.size()});
}

static int64_t ReceiveMessage(int s, NetMsghdr* msg, int flags) {
    NetMsghdr header{};
    if (!GuestCopyIn_nid_no_patch(&header, msg, sizeof(header))) return fail(NET_EFAULT);
    std::vector<NetIovec> vectors;
    auto validated = header;
    if (header.iov && header.iov_length > 0 && header.iov_length <= NET_UIO_MAXIOV) {
        vectors.resize(static_cast<std::size_t>(header.iov_length));
        if (!GuestCopyIn_nid_no_patch(vectors.data(), header.iov, vectors.size() * sizeof(NetIovec))) return fail(NET_EFAULT);
        validated.iov = vectors.data();
    }
    const auto total = message_length(&validated);
    if (total < 0) return total;
    if (!message_flags_supported(flags, NET_MSG_PEEK | NET_MSG_DONTWAIT | NET_MSG_WAITALL)) return fail(NET_EOPNOTSUPP);
    const bool waitAll = (flags & NET_MSG_WAITALL) != 0 && (flags & NET_MSG_PEEK) == 0;
    flags &= ~NET_MSG_WAITALL;
    Sock socket;
    {
        std::lock_guard lk(g_mutex);
        auto it = g_socks.find(s);
        if (it == g_socks.end()) return fail(NET_EBADF);
        socket = it->second;
    }
    const GuestArena::HostWrite messageOutput(msg, sizeof(*msg));
    if (!messageOutput.Open()) return fail(NET_EFAULT);
    std::deque<GuestArena::HostWrite> destinations;
    for (const auto& entry : vectors) {
        if (entry.length == 0) continue;
        if (!destinations.emplace_back(entry.base, static_cast<std::size_t>(entry.length)).Open()) return fail(NET_EFAULT);
    }
    const bool datagram = socket.type != NET_SOCK_STREAM;
    const auto started = std::chrono::steady_clock::now();
    if (const int wait = wait_for_local_address(s, socket, total == 0, flags, started)) {
        if (wait != RECEIVE_NOTHING) return fail(wait);
        header.flags = 0;
        if (header.name) header.name_length = 0;
        header.control_length = 0;
        if (!GuestCopyOut_nid_no_patch(msg, &header, sizeof(header))) return fail(NET_EFAULT);
        return 0;
    }
    const std::uint32_t nameCapacity = socket.family == NET_AF_INET ? 16u : 28u;
    const std::uint32_t nameBytes = datagram && header.name ?
        std::min<std::uint32_t>(header.name_length, nameCapacity) : 0u;
    std::vector<char> buffer;
    try {
        buffer.resize(static_cast<std::size_t>(total) + (datagram ? 1u : 0u));
    } catch (const std::bad_alloc&) {
        return fail(55);
    }
    if (total == 0 && datagram_queue_empty(socket)) {
        header.flags = 0;
        if (header.name) header.name_length = 0;
        header.control_length = 0;
        if (!GuestCopyOut_nid_no_patch(msg, &header, sizeof(header))) return fail(NET_EFAULT);
        return 0;
    }
    if (nameBytes != 0) {
        const GuestArena::HostWrite nameOutput(header.name, nameBytes);
        const int savedErrno = errno;
        if (!nameOutput.Open() || !GuestWritable_nid_no_patch(header.name, nameBytes)) {
            char probe{};
            const auto probed = native_transfer(*socket.native, flags, false, [&](int, int attemptFlags) {
                return ::recvfrom(socket.native->value, &probe, sizeof(probe), MSG_PEEK | native_message_flags(attemptFlags), nullptr, nullptr);
            });
#ifdef _WIN32
            if (probed < 0 && WSAGetLastError() == WSAECONNRESET) return fail(NET_ECONNREFUSED);
            if (probed < 0 && WSAGetLastError() != WSAEMSGSIZE) return fail(native_error());
#else
            if (probed < 0) return fail(native_error());
#endif
            return fail(NET_EFAULT);
        }
        errno = savedErrno;
    }
    sockaddr_storage peer{};
    NativeLength peer_length = sizeof(peer);
    std::int64_t received = native_transfer(*socket.native, flags, false, [&](int, int attemptFlags) {
        peer_length = sizeof(peer);
        return ::recvfrom(socket.native->value, buffer.data(), static_cast<int>(buffer.size()),
            native_message_flags(attemptFlags), reinterpret_cast<sockaddr*>(&peer), &peer_length);
    }, true, 0, started);
    while (waitAll && !datagram && received > 0 && received < total) {
        const std::int64_t more = receive_remainder(*socket.native, flags, [&](int, int attemptFlags) {
            return ::recv(socket.native->value, buffer.data() + received, static_cast<int>(total - received), native_message_flags(attemptFlags));
        });
        if (more <= 0) break;
        received += more;
    }
#ifdef _WIN32
    if (received < 0 && datagram && WSAGetLastError() == WSAEMSGSIZE) received = static_cast<std::int64_t>(buffer.size());
#endif
    if (receive_failed(s, socket, received)) {
        const int error = receive_error(s, socket, flags);
        if (error != RECEIVE_NOTHING) return fail(error);
        header.flags = 0;
        if (header.name) header.name_length = 0;
        header.control_length = 0;
        if (!GuestCopyOut_nid_no_patch(msg, &header, sizeof(header))) return fail(NET_EFAULT);
        return 0;
    }
    if (const auto peerOverride = g_receivePeerOverrideForTests.load(std::memory_order_acquire)) peerOverride(peer);
    header.flags = 0;
    if (received > total) {
        received = total;
        header.flags = NET_MSG_TRUNC;
    }
    std::size_t offset = 0;
    for (const auto& entry : vectors) {
        if (offset >= static_cast<std::size_t>(received)) break;
        const auto count = std::min<std::size_t>(entry.length, static_cast<std::size_t>(received) - offset);
        if (!GuestCopyOut_nid_no_patch(entry.base, buffer.data() + offset, count)) return fail(NET_EFAULT);
        offset += count;
    }
    if (header.name) {
        if (!datagram) {
            header.name_length = 0;
        } else {
            std::array<std::uint8_t, 28> bytes{};
            std::uint32_t nameLength = std::min<std::uint32_t>(header.name_length, nameCapacity);
            if (!native_to_guest_address(peer, bytes.data(), &nameLength)) header.name_length = 0;
            else {
                header.name_length = nameLength;
                if (!GuestCopyOut_nid_no_patch(header.name, bytes.data(), nameLength)) return fail(NET_EFAULT);
            }
        }
    }
    header.control_length = 0;
    if (!GuestCopyOut_nid_no_patch(msg, &header, sizeof(header))) return fail(NET_EFAULT);
    return received;
}

int64_t APS5_VABI sceNetRecvmsg(int s, NetMsghdr* msg, int flags) {
    if (kernel_socket(s)) {
        const auto received = kernel_result(recvmsg_nid_postfix(s, reinterpret_cast<GuestMsghdr*>(msg), flags));
        if (received < 0 || flags == 0) return received;
        int reported = 0;
        if (!GuestCopyIn_nid_no_patch(&reported, &msg->flags, sizeof(reported))) return fail(NET_EFAULT);
        reported &= ~flags;
        return GuestCopyOut_nid_no_patch(&msg->flags, &reported, sizeof(reported)) ? received : fail(NET_EFAULT);
    }
    const int64_t result = ReceiveMessage(s, msg, flags);
    if (result >= 0 && IsPeerDescriptor(s)) NotImplemented_nid_no_patch(__func__);
    return result;
}

int APS5_VABI sceNetShutdown(int s, int how) {
    if (kernel_socket(s)) return kernel_result(shutdown_nid_postfix(s, how));
    Sock socket;
    {
        std::lock_guard lk(g_mutex);
        auto it = g_socks.find(s);
        if (it == g_socks.end()) return fail(NET_EBADF);
        socket = it->second;
    }
    if (how < 0 || how > 2) return fail(NET_EINVAL);
    std::lock_guard shutdownLock(socket.native->shutdownMutex);
    sockaddr_storage peer{};
    NativeLength peerLength = sizeof(peer);
    const bool unconnected = socket.listening || (socket.type == NET_SOCK_DGRAM &&
        ::getpeername(socket.native->value, reinterpret_cast<sockaddr*>(&peer), &peerLength) != 0);
    unsigned flags = 0;
    if (how != 1) flags |= KernelSocketPoll::ReceiveShut;
    if (how != 0) flags |= KernelSocketPoll::SendShut;
    const unsigned previous = socket.native->shutdownFlags.fetch_or(flags);
    if (const auto hook = g_shutdownStartForTests.load()) hook(s);
    if (::shutdown(socket.native->value, how) != 0) {
        const int error = native_error();
#if defined(_WIN32) || defined(__APPLE__)
        if (error == NET_ENOTCONN && how != 1 && socket.type == NET_SOCK_DGRAM &&
            !socket.bound && !has_local_address(socket.native->value)) {
            std::lock_guard lk(g_mutex);
            const auto it = g_socks.find(s);
            if (it != g_socks.end() && it->second.native == socket.native) {
                it->second.unboundReceiveStopped = true;
                g_cv.NotifyAll();
            }
        }
#endif
        if (!unconnected) {
            socket.native->shutdownFlags.fetch_and(~(flags & ~previous));
            return fail(error);
        }
    }
    if (how != 1) {
        std::lock_guard lk(g_mutex);
        g_cv.NotifyAll();
    }
    return unconnected ? fail(NET_ENOTCONN) : 0;
}

static int unhandled_level_error(const Sock& socket, int level) {
    if (socket.type != NET_SOCK_STREAM && socket.type != NET_SOCK_DGRAM) return NET_EOPNOTSUPP;
    if (level == NET_IPPROTO_UDP && socket.type == NET_SOCK_DGRAM) return NET_ENOPROTOOPT;
    return NET_EINVAL;
}

static int absent_socket_option_error(int optname, bool set) {
    switch (optname) {
        case NET_SO_REUSEADDR: case NET_SO_KEEPALIVE: case NET_SO_DONTROUTE: case NET_SO_BROADCAST: case NET_SO_LINGER:
        case NET_SO_OOBINLINE: case NET_SO_REUSEPORT: case NET_SO_SNDBUF: case NET_SO_RCVBUF: case NET_SO_SNDTIMEO:
        case NET_SO_RCVTIMEO: case NET_SO_SCE_SNDTIMEO: case NET_SO_SCE_RCVTIMEO: case NET_SO_SCE_CONNECTTIMEO:
        case NET_SO_NBIO: case NET_SO_ONESBCAST:
        case 0x1: case 0x40: case 0x400: case 0x800: case 0x2000: case 0x20000: case 0x40000: case 0x1003: case 0x1004: case 0x1017:
        case 0x1108: case 0x1201: case 0x1203:
            return 0;
        case NET_SO_ACCEPTCONN: case NET_SO_ERROR: case NET_SO_TYPE: case NET_SO_PROTOCOL: case 0x1011: case 0x1012:
        case 0x1013: case 0x1107:
            return set ? NET_ENOPROTOOPT : 0;
        case 0x4000: case 0x8000: case 0x1202:
            return set ? 0 : NET_ENOPROTOOPT;
        case 0x1000:
            return NET_EINVAL;
        case 0x1009:
            return NET_EOPNOTSUPP;
        case 0x1010:
            return set ? NET_ENOPROTOOPT : NET_EOPNOTSUPP;
        case 0x1014:
            return set ? NET_EINVAL : NET_ENOPROTOOPT;
        default:
            return NET_ENOPROTOOPT;
    }
}

int APS5_VABI sceNetSetsockopt(int s, int level, int optname, const void* optval, uint32_t optlen) {
    const bool huge = static_cast<std::int32_t>(optlen) < 0;
    const bool unknown = (level == NET_SOL_SOCKET && absent_socket_option_error(optname, true) == NET_ENOPROTOOPT) ||
        (level == NET_IPPROTO_TCP && optname != NET_TCP_NODELAY && optname != NET_TCP_MAXSEG &&
            optname != NET_TCP_KEEPIDLE && optname != NET_TCP_KEEPINTVL && optname != NET_TCP_KEEPCNT &&
            optname != NET_TCP_NOPUSH && optname != NET_TCP_NOOPT && optname != NET_TCP_OPTION_80) ||
        (level == NET_IPPROTO_IPV6 && optname != 27 && optname != 62) || level == NET_IPPROTO_UDP;
    if (huge && !unknown) return fail(NET_EINVAL);
    if (!huge && optval == nullptr && optlen != 0) return fail(NET_EFAULT);
    Sock socket;
    bool found = false;
    {
        std::lock_guard lk(g_mutex);
        auto it = g_socks.find(s);
        if (it != g_socks.end()) {
            socket = it->second;
            found = true;
        }
    }
    if (!found) {
        if (!GuestSocketIsOpen_nid_no_patch(s)) return fail(NET_EBADF);
        return setsockopt_nid_postfix(s, level, optname, optval, optlen) == 0 ? 0 : fail(*__error_nid_postfix());
    }
    if (level == NET_IPPROTO_IPV6) {
        constexpr int netIpv6V6Only = 27;
        if (socket.family == NET_AF_INET6 && optname == netIpv6V6Only && optlen == sizeof(int)) {
            int value = 0;
            if (!GuestCopyIn_nid_no_patch(&value, optval, sizeof(value))) return fail(NET_EFAULT);
            const int error = GuestSocketSetIpv6LevelOption_nid_no_patch(static_cast<std::uintptr_t>(socket.native->value), true, optname, &value, sizeof(value));
            return error == 0 ? 0 : fail(error);
        }
        const int error = GuestSocketSetIpv6LevelOption_nid_no_patch(static_cast<std::uintptr_t>(socket.native->value), socket.family == NET_AF_INET6, optname, optval, optlen);
        return error == 0 ? 0 : fail(error);
    }
    if (level == NET_IPPROTO_IP) {
        if (!optval) return fail(NET_EINVAL);
        std::lock_guard statusLock(socket.native->statusMutex);
        const int error = GuestSocketSetIpLevelOption_nid_no_patch(static_cast<std::uintptr_t>(socket.native->value), &socket.native->ipOptions,
            socket.family == NET_AF_INET, socket.type == NET_SOCK_DGRAM, optname, optval, optlen);
        return error == 0 ? 0 : fail(error);
    }
    if (level == NET_IPPROTO_TCP && socket.type != NET_SOCK_STREAM) return fail(NET_EINVAL);
    if (level == NET_IPPROTO_TCP && optname == NET_TCP_NODELAY) {
        if (!optval || optlen < sizeof(int)) return fail(NET_EINVAL);
        int value = 0;
        if (!GuestCopyIn_nid_no_patch(&value, optval, sizeof(value))) return fail(NET_EFAULT);
        const int enabled = value != 0;
        if (::setsockopt(socket.native->value, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&enabled), sizeof(enabled)) != 0)
            return fail(native_error());
        return 0;
    }
    if (level == NET_IPPROTO_TCP &&
        (optname == NET_TCP_MAXSEG || optname == NET_TCP_KEEPIDLE || optname == NET_TCP_KEEPINTVL || optname == NET_TCP_KEEPCNT)) {
        if (!optval || optlen < sizeof(std::int32_t)) return fail(NET_EINVAL);
        std::int32_t value = 0;
        if (!GuestCopyIn_nid_no_patch(&value, optval, sizeof(value))) return fail(NET_EFAULT);
        const auto unsignedValue = static_cast<std::uint32_t>(value);
        bool connected = false;
        if (optname == NET_TCP_MAXSEG && !socket.listening) {
            sockaddr_storage peer{};
            NativeLength length = sizeof(peer);
            connected = ::getpeername(socket.native->value, reinterpret_cast<sockaddr*>(&peer), &length) == 0;
        }
        std::lock_guard lk(g_mutex);
        const auto it = g_socks.find(s);
        if (it == g_socks.end() || it->second.native != socket.native) return fail(NET_EBADF);
        if (optname == NET_TCP_MAXSEG) {
            if (!connected || it->second.listening || value <= 0 || value > it->second.tcpMaximumSegment || value + 40 < NET_TCP_MINIMUM_SEGMENT)
                return fail(NET_EINVAL);
            it->second.tcpMaximumSegment = std::max(value, NET_TCP_MINIMUM_SEGMENT);
            return 0;
        }
        if (optname == NET_TCP_KEEPCNT) {
            it->second.tcpKeepCount = unsignedValue;
            return 0;
        }
        if (unsignedValue > UINT32_MAX / NET_TCP_TICKS_PER_SECOND) return fail(NET_EINVAL);
        (optname == NET_TCP_KEEPIDLE ? it->second.tcpKeepIdle : it->second.tcpKeepInterval) = unsignedValue;
        return 0;
    }
    if (level == NET_IPPROTO_TCP && (optname == NET_TCP_NOPUSH || optname == NET_TCP_NOOPT || optname == NET_TCP_OPTION_80)) {
        if (!optval) return fail(NET_EINVAL);
        std::lock_guard statusLock(socket.native->statusMutex);
        const int error = GuestSocketSetTcpLevelOption_nid_no_patch(static_cast<std::uintptr_t>(socket.native->value), &socket.native->ipOptions,
            true, optname, optval, optlen);
        return error == 0 ? 0 : fail(error);
    }
    if (level == NET_IPPROTO_TCP) return fail(NET_ENOPROTOOPT);
    if (level != NET_SOL_SOCKET) return fail(unhandled_level_error(socket, level));
    if (const int absent = absent_socket_option_error(optname, true); absent != 0) return fail(absent);
    if (optname == NET_SO_RCVTIMEO || optname == NET_SO_SNDTIMEO) {
        const int error = set_kernel_timeout(s, optname, optval, optlen);
        return error == 0 ? 0 : fail(error);
    }
    if (KeptSocketOption(optname) || WriteOnlySocketOption(optname)) {
        std::lock_guard statusLock(socket.native->statusMutex);
        const int error = GuestSocketSetSocketLevelOption_nid_no_patch(static_cast<std::uintptr_t>(socket.native->value), &socket.native->ipOptions,
            socket.family, socket.type, optname, optval, optlen);
        return error == 0 ? 0 : fail(error);
    }
    if (optname == NET_SO_OPTION_1202) {
        const bool stream = socket.family == NET_AF_INET && socket.guestType == NET_SOCK_STREAM;
        const bool datagram = socket.family == NET_AF_INET && socket.guestType == NET_SOCK_DGRAM;
        const std::size_t shortest = stream ? 1 : sizeof(int);
        int ignored = 0;
        if (optlen < shortest) return fail(NET_EINVAL);
        if (!GuestCopyIn_nid_no_patch(&ignored, optval, shortest)) return fail(NET_EFAULT);
        return stream || datagram ? 0 : fail(NET_EOPNOTSUPP);
    }
    optname = timeout_option(optname);
    if (!optval || optlen < sizeof(int)) return fail(NET_EINVAL);
    if (optname == NET_SO_LINGER) {
        struct GuestLinger {
            int enabled;
            int seconds;
        };
        static_assert(sizeof(GuestLinger) == 8);
        if (optlen < sizeof(GuestLinger)) return fail(NET_EINVAL);
        GuestLinger lingerValue{};
        if (!GuestCopyIn_nid_no_patch(&lingerValue, optval, sizeof(lingerValue))) return fail(NET_EFAULT);
#ifdef _WIN32
        if (socket.type == NET_SOCK_DGRAM) {
            std::lock_guard lk(g_mutex);
            const int error = GuestSocketSetUdpLinger_nid_no_patch(&socket.native->udpLinger, &lingerValue, sizeof(lingerValue));
            return error == 0 ? 0 : fail(error);
        }
#endif
        const int error = GuestSocketSetLinger_nid_no_patch(static_cast<std::uintptr_t>(socket.native->value), &lingerValue, sizeof(lingerValue));
        return error == 0 ? 0 : fail(error);
    }
    int value = 0;
    if (!GuestCopyIn_nid_no_patch(&value, optval, sizeof(value))) return fail(NET_EFAULT);
    if (optname == NET_SO_REUSEADDR || optname == NET_SO_REUSEPORT) {
        std::lock_guard lk(g_mutex);
        const auto it = g_socks.find(s);
        if (it == g_socks.end() || it->second.native != socket.native) return fail(NET_EBADF);
        const int error = GuestSocketSetReuseFlags_nid_no_patch(static_cast<std::uintptr_t>(socket.native->value),
            optname, value, &it->second.reuseFlags);
        return error == 0 ? 0 : fail(error);
    }
    if (optname == NET_SO_OOBINLINE) {
        const int enabled = value != 0;
        if (socket.type == NET_SOCK_STREAM &&
            ::setsockopt(socket.native->value, SOL_SOCKET, SO_OOBINLINE, reinterpret_cast<const char*>(&enabled), sizeof(enabled)) != 0)
            return fail(native_error());
    } else if (optname == NET_SO_NBIO) {
        std::lock_guard statusLock(socket.native->statusMutex);
        if (const int error = set_native_nonblock(socket.native->value, value != 0)) return fail(error);
        socket.native->nonblock = value != 0;
        return 0;
    } else if (optname == NET_SO_RCVTIMEO || optname == NET_SO_SNDTIMEO) {
        if (value < 0) return fail(NET_EINVAL);
        if (set_native_timeout(socket.native->value, optname, value) != 0) return fail(native_error());
    } else if (optname == NET_SO_SNDBUF || optname == NET_SO_RCVBUF) {
        std::lock_guard statusLock(socket.native->statusMutex);
        const int error = GuestSocketSetSocketLevelOption_nid_no_patch(static_cast<std::uintptr_t>(socket.native->value), &socket.native->ipOptions,
            socket.family, socket.type, optname, &value, sizeof(value));
        if (error != 0) return fail(error);
    } else if (optname == NET_SO_DONTROUTE || optname == NET_SO_BROADCAST) {
        const int native_option = optname == NET_SO_DONTROUTE ? SO_DONTROUTE : SO_BROADCAST;
        if (!(optname == NET_SO_BROADCAST && (socket.family != NET_AF_INET || socket.type != NET_SOCK_DGRAM)) &&
            ::setsockopt(socket.native->value, SOL_SOCKET, native_option, reinterpret_cast<const char*>(&value), sizeof(value)) != 0)
            return fail(native_error());
    } else if (optname == NET_SO_KEEPALIVE) {
        const int enabled = value != 0;
        if (socket.type == NET_SOCK_STREAM &&
            ::setsockopt(socket.native->value, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<const char*>(&enabled), sizeof(enabled)) != 0)
            return fail(native_error());
    } else if (optname == NET_SO_SCE_CONNECTTIMEO) {
        if (value < 0) return fail(NET_EINVAL);
        value = value > 2147483647 - 999 ? 2147483647 : (value + 999) / 1000 * 1000;
    } else if (optname == NET_SO_ONESBCAST) {
    } else if ((optname == NET_SO_USECRYPTO || optname == NET_SO_USESIGNATURE) && IsPeerSocket(socket)) {
    } else {
        const int error = IgnoredSocketOptionError(socket.family, socket.guestType, optname, value);
        return error == 0 ? 0 : fail(error);
    }
    std::lock_guard lk(g_mutex);
    auto it = g_socks.find(s);
    if (it != g_socks.end()) {
        if (optname == NET_SO_OOBINLINE && it->second.native == socket.native) it->second.oobInline = value != 0;
        if (optname == NET_SO_RCVTIMEO) it->second.native->receiveTimeout = value;
        if (optname == NET_SO_SNDTIMEO) it->second.native->sendTimeout = value;
        if (optname == NET_SO_SCE_CONNECTTIMEO) it->second.native->connectTimeout = value;
        if (optname == NET_SO_ONESBCAST) it->second.onesbcast = value != 0 ? NET_SO_ONESBCAST : 0;
        if (optname == NET_SO_USECRYPTO) it->second.useCrypto = value != 0;
        if (optname == NET_SO_USESIGNATURE) it->second.useSignature = value != 0;
        if (optname == NET_SO_KEEPALIVE) it->second.keepalive = value != 0 ? NET_SO_KEEPALIVE : 0;
        if ((optname == NET_SO_DONTROUTE || optname == NET_SO_BROADCAST) && it->second.native == socket.native)
            it->second.routingFlags = value != 0 ? it->second.routingFlags | optname : it->second.routingFlags & ~optname;
    }
    return 0;
}

static int stored_socket_option(const Sock& socket, int option, int& value) {
    std::uint32_t size = sizeof(value);
    std::lock_guard statusLock(socket.native->statusMutex);
    return GuestSocketGetSocketLevelOption_nid_no_patch(static_cast<std::uintptr_t>(socket.native->value), &socket.native->ipOptions,
        socket.family, socket.type, option, &value, &size);
}

int APS5_VABI sceNetGetsockopt(int s, int level, int optname, void* optval, uint32_t* optlen) {
    std::uint32_t supplied = 0;
    if (optlen == nullptr || !GuestCopyIn_nid_no_patch(&supplied, optlen, sizeof(supplied))) return fail(NET_EFAULT);
    const bool unknown = (level == NET_SOL_SOCKET && absent_socket_option_error(optname, false) == NET_ENOPROTOOPT) ||
        (level == NET_IPPROTO_TCP && optname != NET_TCP_NODELAY && optname != NET_TCP_MAXSEG &&
            optname != NET_TCP_KEEPIDLE && optname != NET_TCP_KEEPINTVL && optname != NET_TCP_KEEPCNT &&
            optname != NET_TCP_NOPUSH && optname != NET_TCP_NOOPT && optname != NET_TCP_OPTION_80) ||
        (level == NET_IPPROTO_IPV6 && optname != 27 && optname != 62) || level == NET_IPPROTO_UDP;
    if (static_cast<std::int32_t>(supplied) < 0 && !unknown) return fail(NET_EINVAL);
    const std::uint32_t capacity = optval == nullptr ? 0 : supplied;
    const auto writable = [&](std::size_t size) {
        const auto count = static_cast<std::uint32_t>(std::min<std::size_t>(capacity, size));
        const GuestArena::HostWrite lengthWrite(optlen, sizeof(count));
        const GuestArena::HostWrite valueWrite(count == 0 ? nullptr : optval, count);
        return lengthWrite.Open() && valueWrite.Open() && GuestWritable_nid_no_patch(optlen, sizeof(count)) &&
            GuestWritable_nid_no_patch(optval, count);
    };
    const auto store = [&](const void* data, std::size_t size) {
        const auto count = static_cast<std::uint32_t>(std::min<std::size_t>(capacity, size));
        const GuestArena::HostWrite lengthWrite(optlen, sizeof(count));
        const GuestArena::HostWrite valueWrite(count == 0 ? nullptr : optval, count);
        if (!lengthWrite.Open() || !valueWrite.Open() || !GuestWritable_nid_no_patch(optlen, sizeof(count)) ||
            !GuestWritable_nid_no_patch(optval, count)) return fail(NET_EFAULT);
        if (!GuestCopyOut_nid_no_patch(optlen, &count, sizeof(count))) return fail(NET_EFAULT);
        if (count != 0 && !GuestCopyOut_nid_no_patch(optval, data, count)) return fail(NET_EFAULT);
        return 0;
    };
    Sock socket;
    bool found = false;
    {
        std::lock_guard lk(g_mutex);
        auto it = g_socks.find(s);
        if (it != g_socks.end()) {
            socket = it->second;
            found = true;
        }
    }
    if (!found) {
        if (!GuestSocketIsOpen_nid_no_patch(s)) return fail(NET_EBADF);
        return getsockopt_nid_postfix(s, level, optname, optval, optlen) == 0 ? 0 : fail(*__error_nid_postfix());
    }
    if (level == NET_SOL_SOCKET && optname == NET_SO_LINGER) {
        std::uint8_t linger[8]{};
        std::uint32_t length = sizeof(linger);
#ifdef _WIN32
        if (socket.type == NET_SOCK_DGRAM) {
            int error = 0;
            {
                std::lock_guard lk(g_mutex);
                error = GuestSocketGetUdpLinger_nid_no_patch(&socket.native->udpLinger, linger, &length);
            }
            return error == 0 ? store(linger, length) : fail(error);
        }
#endif
        const int error = GuestSocketGetLinger_nid_no_patch(static_cast<std::uintptr_t>(socket.native->value), linger, &length);
        return error == 0 ? store(linger, length) : fail(error);
    }
    if (level == NET_SOL_SOCKET && (optname == NET_SO_REUSEADDR || optname == NET_SO_REUSEPORT)) {
        const int value = socket.reuseFlags & optname;
        return store(&value, sizeof(value));
    }
    if (level == NET_SOL_SOCKET && (optname == NET_SO_TYPE || optname == NET_SO_ACCEPTCONN)) {
        const int value = optname == NET_SO_TYPE ? socket.guestType : socket.listening ? NET_SO_ACCEPTCONN : 0;
        return store(&value, sizeof(value));
    }
    if (level == NET_SOL_SOCKET && optname == NET_SO_OOBINLINE) {
        int enabled = 0;
        if (socket.type == NET_SOCK_STREAM) {
            NativeLength size = sizeof(enabled);
            if (::getsockopt(socket.native->value, SOL_SOCKET, SO_OOBINLINE, reinterpret_cast<char*>(&enabled), &size) != 0)
                return fail(native_error());
        } else {
            enabled = socket.oobInline;
        }
        const int value = enabled != 0 ? NET_SO_OOBINLINE : 0;
        return store(&value, sizeof(value));
    }
    if (level == NET_SOL_SOCKET && optname == NET_SO_PROTOCOL) {
        const int protocol = socket.type == NET_SOCK_RAW && !RawProtocolEntry(socket.family, socket.protocol) ? 0 : socket.protocol;
        return store(&protocol, sizeof(protocol));
    }
    if (level == NET_IPPROTO_IPV6) {
        int value = 0;
        std::uint32_t length = capacity;
        const int error = GuestSocketGetIpv6LevelOption_nid_no_patch(static_cast<std::uintptr_t>(socket.native->value), socket.family == NET_AF_INET6, optname, &value, &length);
        if (error != 0) return fail(error);
        return store(&value, length);
    }
    if (level == NET_IPPROTO_IP) {
        std::uint8_t buffer[16]{};
        std::uint32_t length = std::min<std::uint32_t>(capacity, sizeof(buffer));
        int error = 0;
        {
            std::lock_guard statusLock(socket.native->statusMutex);
            error = GuestSocketGetIpLevelOption_nid_no_patch(&socket.native->ipOptions, socket.family == NET_AF_INET, socket.type == NET_SOCK_DGRAM,
                optname, buffer, &length);
        }
        if (error != 0) return fail(error);
        return store(buffer, length);
    }
    if (level == NET_SOL_SOCKET && (optname == NET_SO_RCVTIMEO || optname == NET_SO_SNDTIMEO)) {
        const int microseconds = optname == NET_SO_RCVTIMEO ? socket.native->receiveTimeout.load() : socket.native->sendTimeout.load();
        const KernelTimeval timeout{microseconds / 1000000, microseconds % 1000000};
        return store(&timeout, sizeof(timeout));
    }
    if (level == NET_SOL_SOCKET && KeptSocketOption(optname)) {
        int value = 0;
        if (const int error = stored_socket_option(socket, optname, value)) return fail(error);
        return store(&value, sizeof(value));
    }
    if (level == NET_SOL_SOCKET && optname == NET_SO_KEEPALIVE) {
        int enabled = socket.keepalive;
        if (socket.type == NET_SOCK_STREAM) {
            NativeLength size = sizeof(enabled);
            if (::getsockopt(socket.native->value, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<char*>(&enabled), &size) != 0)
                return fail(native_error());
        }
        const int value = enabled != 0 ? NET_SO_KEEPALIVE : 0;
        return store(&value, sizeof(value));
    }
    if (level == NET_IPPROTO_TCP && socket.type != NET_SOCK_STREAM) return fail(NET_EINVAL);
    if (level == NET_IPPROTO_TCP && optname == NET_TCP_NODELAY) {
        int enabled = 0;
        NativeLength size = sizeof(enabled);
        if (::getsockopt(socket.native->value, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<char*>(&enabled), &size) != 0)
            return fail(native_error());
        const int value = enabled != 0 ? NET_TF_NODELAY : 0;
        return store(&value, sizeof(value));
    }
    if (level == NET_IPPROTO_TCP && (optname == NET_TCP_NOPUSH || optname == NET_TCP_NOOPT || optname == NET_TCP_OPTION_80)) {
        std::uint32_t length = 0;
        if (!GuestCopyIn_nid_no_patch(&length, optlen, sizeof(length)) ||
            !GuestCopyOut_nid_no_patch(optlen, &length, sizeof(length))) return fail(NET_EFAULT);
        int error = 0;
        {
            std::lock_guard statusLock(socket.native->statusMutex);
            error = GuestSocketGetTcpLevelOption_nid_no_patch(static_cast<std::uintptr_t>(socket.native->value), &socket.native->ipOptions,
                true, optname, optval, &length);
        }
        if (error != 0) return fail(error);
        return GuestCopyOut_nid_no_patch(optlen, &length, sizeof(length)) ? 0 : fail(NET_EFAULT);
    }
    if (level == NET_IPPROTO_TCP &&
        (optname == NET_TCP_MAXSEG || optname == NET_TCP_KEEPIDLE || optname == NET_TCP_KEEPINTVL || optname == NET_TCP_KEEPCNT)) {
        const std::uint32_t value = optname == NET_TCP_MAXSEG ? static_cast<std::uint32_t>(socket.tcpMaximumSegment)
            : optname == NET_TCP_KEEPIDLE ? (socket.tcpKeepIdle != 0 ? socket.tcpKeepIdle : NET_TCP_DEFAULT_KEEPIDLE)
            : optname == NET_TCP_KEEPINTVL ? (socket.tcpKeepInterval != 0 ? socket.tcpKeepInterval : NET_TCP_DEFAULT_KEEPINTVL)
            : (socket.tcpKeepCount != 0 ? socket.tcpKeepCount : NET_TCP_DEFAULT_KEEPCNT);
        return store(&value, sizeof(value));
    }
    if (level == NET_IPPROTO_TCP) return fail(NET_ENOPROTOOPT);
    if (level != NET_SOL_SOCKET) return fail(unhandled_level_error(socket, level));
    if (const int absent = absent_socket_option_error(optname, false); absent != 0) return fail(absent);
    int value = 0;
    switch (timeout_option(optname)) {
        case NET_SO_DONTROUTE:
        case NET_SO_BROADCAST: {
            if (optname == NET_SO_BROADCAST && (socket.family != NET_AF_INET || socket.type != NET_SOCK_DGRAM)) {
                value = socket.routingFlags & NET_SO_BROADCAST;
                break;
            }
            int enabled = 0;
            NativeLength size = sizeof(enabled);
            const int nativeOption = optname == NET_SO_DONTROUTE ? SO_DONTROUTE : SO_BROADCAST;
            if (::getsockopt(socket.native->value, SOL_SOCKET, nativeOption, reinterpret_cast<char*>(&enabled), &size) != 0)
                return fail(native_error());
            value = enabled != 0 ? optname : 0;
            break;
        }
        case NET_SO_NBIO: value = socket.native->nonblock ? NET_SS_NBIO : 0; break;
        case NET_SO_RCVTIMEO: value = socket.native->receiveTimeout; break;
        case NET_SO_SNDTIMEO: value = socket.native->sendTimeout; break;
        case NET_SO_SCE_CONNECTTIMEO: value = socket.native->connectTimeout; break;
        case NET_SO_ONESBCAST: value = socket.onesbcast; break;
        case NET_SO_USECRYPTO:
            if (IsPeerSocket(socket)) value = socket.useCrypto ? 1 : 0;
            break;
        case NET_SO_USESIGNATURE:
            if (!IsPeerSocket(socket)) return fail(NET_EOPNOTSUPP);
            value = socket.useSignature ? 1 : 0;
            break;
        case NET_SO_OPTION_1017:
        case NET_SO_OPTION_1108:
        case NET_SO_POLICY:
        case NET_SO_OPTION_1203:
        case 0x1011:
        case 0x1012:
        case 0x1013:
        case 0x1107:
            break;
        case NET_SO_ERROR: {
            if (!writable(sizeof(int))) return fail(NET_EFAULT);
            int pending = 0;
            NativeLength size = sizeof(pending);
            if (::getsockopt(socket.native->value, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&pending), &size) != 0)
                return fail(native_error());
#ifdef _WIN32
            std::lock_guard lk(g_mutex);
            auto it = g_socks.find(s);
            if (it == g_socks.end() || it->second.native != socket.native) return fail(NET_EBADF);
            if (socket.type == NET_SOCK_STREAM && (pending == 0 ? GuestSockets::StreamWasReset(socket.native->value) : GuestSockets::IsStreamReset(pending))) pending = WSAECONNRESET;
            if (pending != 0 && pending == it->second.reported_error) pending = 0;
            else if (pending != 0) it->second.reported_error = pending;
#elif defined(__linux__)
            if ((pending == 0 || pending == EPIPE) && lost_reset(s, socket)) pending = ECONNRESET;
            pending = unreported_error(s, socket, pending, true);
#endif
            value = pending == 0 ? 0 : net_error(pending);
            break;
        }
        case NET_SO_SNDBUF:
        case NET_SO_RCVBUF:
            if (const int error = stored_socket_option(socket, optname, value)) return fail(error);
            break;
        default: return fail(NET_EOPNOTSUPP);
    }
    return store(&value, sizeof(value));
}

static int CopyGuestSocketAddress(const sockaddr_storage& native, void* address, std::uint32_t* length, std::uint16_t vport = 0) {
    std::uint32_t capacity = 0;
    if (!GuestCopyIn_nid_no_patch(&capacity, length, sizeof(capacity)) ||
        !GuestCopyOut_nid_no_patch(length, &capacity, sizeof(capacity))) return fail(NET_EFAULT);
    std::array<std::uint8_t, 28> bytes{};
    if (!native_to_guest_address(native, bytes.data(), &capacity)) return fail(NET_EAFNOSUPPORT);
    if (native.ss_family == AF_INET && capacity > 8) std::memcpy(bytes.data() + 8, &vport, std::min<std::uint32_t>(capacity - 8, sizeof(vport)));
    if (!GuestCopyOut_nid_no_patch(address, bytes.data(), capacity) ||
        !GuestCopyOut_nid_no_patch(length, &capacity, sizeof(capacity))) return fail(NET_EFAULT);
    return 0;
}

int APS5_VABI sceNetGetsockname(int s, void* addr, uint32_t* addrlen) {
    if (kernel_socket(s)) return kernel_result(getsockname_nid_postfix(s, addr, addrlen));
    Sock socket;
    {
        std::lock_guard lk(g_mutex);
        auto it = g_socks.find(s);
        if (it == g_socks.end()) return fail(NET_EBADF);
        socket = it->second;
    }
    if (!addr || !addrlen) return fail(NET_EINVAL);
    sockaddr_storage native{};
    NativeLength native_length = sizeof(native);
    if (::getsockname(socket.native->value, reinterpret_cast<sockaddr*>(&native), &native_length) != 0) {
#ifdef _WIN32
        if (WSAGetLastError() != WSAEINVAL) return fail(native_error());
        native = {};
        native.ss_family = socket.family == NET_AF_INET ? AF_INET : AF_INET6;
#else
        return fail(native_error());
#endif
    }
    return CopyGuestSocketAddress(native, addr, addrlen, socket.peerVport);
}

int APS5_VABI sceNetGetpeername(int s, void* addr, uint32_t* addrlen) {
    if (kernel_socket(s)) return kernel_result(getpeername_nid_postfix(s, addr, addrlen));
    Sock socket;
    {
        std::lock_guard lk(g_mutex);
        auto it = g_socks.find(s);
        if (it == g_socks.end()) return fail(NET_EBADF);
        socket = it->second;
    }
    if (!addr || !addrlen) return fail(NET_EINVAL);
    sockaddr_storage native{};
    NativeLength native_length = sizeof(native);
    if (::getpeername(socket.native->value, reinterpret_cast<sockaddr*>(&native), &native_length) != 0)
        return fail(native_error());
    return CopyGuestSocketAddress(native, addr, addrlen);
}

constexpr int NET_SOCKINFO_F_SELF = 0x1;
constexpr int NET_SOCKINFO_F_NONBLOCK = 0x200000;
constexpr int NET_SOCKINFO_F_IPV6 = 0x400000;
constexpr int NET_SOCKINFO_TIME_WAIT = 0x40;
constexpr int NET_SOCKINFO6_IPV46 = 0x1000;
constexpr std::int8_t NET_SOCKINFO_DEFAULT_PRIORITY = 0x10;

struct NetSockInfo {
    char name[32];
    std::int32_t pid;
    std::int32_t s;
    std::int8_t socket_type;
    std::int8_t policy;
    std::int8_t priority;
    std::int8_t reserved8;
    std::int32_t recv_queue_length;
    std::int32_t send_queue_length;
    std::uint32_t local_adr;
    std::uint32_t remote_adr;
    std::uint16_t local_port;
    std::uint16_t remote_port;
    std::uint16_t local_vport;
    std::uint16_t remote_vport;
    std::int32_t state;
    std::int32_t flags;
    std::int32_t tx_bps;
    std::int32_t rx_bps;
    std::int32_t max_tx_bps;
    std::int32_t max_rx_bps;
    std::int32_t tx_vbps;
    std::int32_t rx_vbps;
    std::int32_t recv_buffer_size;
    std::int32_t send_buffer_size;
    std::int32_t reserved6[8];
    std::int32_t tx_drops;
    std::int32_t rx_drops;
    std::int32_t tx_wait;
    std::int32_t reserved[2];
};
static_assert(sizeof(NetSockInfo) == 0xA0 && offsetof(NetSockInfo, s) == 0x24 && offsetof(NetSockInfo, local_adr) == 0x34 &&
    offsetof(NetSockInfo, local_port) == 0x3C && offsetof(NetSockInfo, recv_buffer_size) == 0x64);

static_assert(sizeof(NetSockInfo6) == sizeof(NetSockInfo) && offsetof(NetSockInfo6, s) == offsetof(NetSockInfo, s) &&
    offsetof(NetSockInfo6, local_port) == offsetof(NetSockInfo, local_port) && offsetof(NetSockInfo6, flags) == offsetof(NetSockInfo, flags) &&
    offsetof(NetSockInfo6, recv_buffer_size) == offsetof(NetSockInfo, recv_buffer_size) && offsetof(NetSockInfo6, local_adr6) == 0x6C &&
    offsetof(NetSockInfo6, remote_adr6) == 0x7C && offsetof(NetSockInfo6, tx_drops) == offsetof(NetSockInfo, tx_drops));

struct SockInfoSource {
    std::shared_ptr<void> owner;
    NativeSocket native;
    int family;
    int type;
    bool nonblock;
    int rcv_buffer;
    int snd_buffer;
};

static int describe_sock_info_source(const Sock& socket, int type, SockInfoSource& source) {
    source = {socket.native, socket.native->value, socket.family, type, socket.native->nonblock, 0, 0};
    if (const int error = stored_socket_option(socket, NET_SO_RCVBUF, source.rcv_buffer)) return error;
    return stored_socket_option(socket, NET_SO_SNDBUF, source.snd_buffer);
}

static bool find_sock_info_source(int s, SockInfoSource& source) {
    Sock socket;
    {
        std::lock_guard lk(g_mutex);
        const auto it = g_socks.find(s);
        if (it != g_socks.end()) socket = it->second;
    }
    if (socket.native) return describe_sock_info_source(socket, socket.guestType, source) == 0;
    KernelSocketPoll::Description kernel;
    if (!KernelDescribeSocket_nid_no_patch(s, &kernel)) return false;
    source = {kernel.owner, static_cast<NativeSocket>(kernel.native), kernel.family, kernel.type, kernel.nonblocking, 0, 0};
    return true;
}

static int sock_buffer_size(const SockInfoSource& socket, bool send, std::int32_t& value) {
    value = send ? socket.snd_buffer : socket.rcv_buffer;
    if (value != 0) return 0;
    NativeLength size = sizeof(value);
    return ::getsockopt(socket.native, SOL_SOCKET, send ? SO_SNDBUF : SO_RCVBUF, reinterpret_cast<char*>(&value), &size) == 0 ? 0 : native_error();
}

static int fill_sock_info(int s, NetSockInfo& record) {
    SockInfoSource socket;
    if (!find_sock_info_source(s, socket)) return NET_EBADF;
    if (socket.family != NET_AF_INET) return NET_EAFNOSUPPORT;
    sockaddr_in local{};
    NativeLength length = sizeof(local);
    if (::getsockname(socket.native, reinterpret_cast<sockaddr*>(&local), &length) != 0) {
#ifdef _WIN32
        if (WSAGetLastError() != WSAEINVAL) return native_error();
#else
        return native_error();
#endif
    }
    sockaddr_in remote{};
    length = sizeof(remote);
    if (::getpeername(socket.native, reinterpret_cast<sockaddr*>(&remote), &length) != 0) {
        const int error = native_error();
        if (error != NET_ENOTCONN) return error;
    }
    record = {};
    if (const int error = sock_buffer_size(socket, false, record.recv_buffer_size)) return error;
    if (const int error = sock_buffer_size(socket, true, record.send_buffer_size)) return error;
    record.s = s;
    record.socket_type = static_cast<std::int8_t>(socket.type);
    record.priority = NET_SOCKINFO_DEFAULT_PRIORITY;
    record.local_adr = local.sin_addr.s_addr;
    record.remote_adr = remote.sin_addr.s_addr;
    record.local_port = local.sin_port;
    record.remote_port = remote.sin_port;
    record.flags = NET_SOCKINFO_F_SELF | (socket.nonblock ? NET_SOCKINFO_F_NONBLOCK : 0);
#ifdef _WIN32
    u_long pending = 0;
    if (::ioctlsocket(socket.native, FIONREAD, &pending) == 0) record.recv_queue_length = static_cast<std::int32_t>(pending);
#else
    int pending = 0;
    if (::ioctl(socket.native, FIONREAD, &pending) == 0) {
        record.recv_queue_length = pending;
#ifdef __linux__
        if (socket.type == NET_SOCK_DGRAM) {
            pollfd descriptor{socket.native, POLLIN | POLLRDHUP, 0};
            const bool datagramQueued = pending > 0 ||
                (::poll(&descriptor, 1, 0) == 1 && (descriptor.revents & (POLLIN | POLLRDHUP | POLLHUP)) == POLLIN);
            if (datagramQueued) record.recv_queue_length += static_cast<std::int32_t>(sizeof(sockaddr_in));
        }
#endif
    }
#endif
    return 0;
}

static bool CopySockInfo(void* output, std::size_t index, const void* record, std::size_t recordSize) {
    const auto start = reinterpret_cast<std::uintptr_t>(output);
    if (index > (UINTPTR_MAX - start) / recordSize) return false;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(start + index * recordSize), record, recordSize);
    errno = savedErrno;
    return copied;
}

int APS5_VABI sceNetGetSockInfo(int s, void* info, int n, int flags) {
    if ((flags & ~NET_SOCKINFO_TIME_WAIT) != 0) return fail(NET_EINVAL);
    std::vector<int> listed;
    if (s < 0) {
        {
            std::lock_guard lk(g_mutex);
            for (const auto& [descriptor, socket] : g_socks) {
                if (socket.family == NET_AF_INET) listed.push_back(descriptor);
            }
        }
        std::vector<int> kernel;
        KernelListSockets_nid_no_patch(&kernel);
        for (const int descriptor : kernel) {
            KernelSocketPoll::Description description;
            if (KernelDescribeSocket_nid_no_patch(descriptor, &description) && description.family == NET_AF_INET) listed.push_back(descriptor);
        }
        std::sort(listed.begin(), listed.end());
    }
    if (!info) return s < 0 ? static_cast<int>(listed.size()) : fail(NET_EINVAL);
    if (n < (s >= 0 ? 0 : 1)) return fail(NET_EINVAL);
    NetSockInfo record;
    if (s >= 0) {
        if (const int error = fill_sock_info(s, record)) return fail(error);
        if (n == 0) return 0;
        return CopySockInfo(info, 0, &record, sizeof(record)) ? 1 : fail(NET_EFAULT);
    }
    int written = 0;
    for (const int descriptor : listed) {
        if (written == n) break;
        const int error = fill_sock_info(descriptor, record);
        if (error == NET_EBADF || error == NET_EAFNOSUPPORT) continue;
        if (error != 0) return fail(error);
        if (!CopySockInfo(info, written, &record, sizeof(record))) return fail(NET_EFAULT);
        ++written;
    }
    return written;
}

static int fill_sock_info6(int s, NetSockInfo6& record, bool includeIpv4) {
    SockInfoSource socket;
    if (!find_sock_info_source(s, socket)) return NET_EBADF;
    const bool ipv6 = socket.family == NET_AF_INET6;
    if (!ipv6 && !(includeIpv4 && socket.family == NET_AF_INET)) return NET_EAFNOSUPPORT;
    sockaddr_storage local{};
    NativeLength length = sizeof(local);
    if (::getsockname(socket.native, reinterpret_cast<sockaddr*>(&local), &length) != 0) {
#ifdef _WIN32
        if (WSAGetLastError() != WSAEINVAL) return native_error();
#else
        return native_error();
#endif
    }
    sockaddr_storage remote{};
    length = sizeof(remote);
    if (::getpeername(socket.native, reinterpret_cast<sockaddr*>(&remote), &length) != 0) {
        const int error = native_error();
        if (error != NET_ENOTCONN) return error;
    }
    record = {};
    if (const int error = sock_buffer_size(socket, false, record.recv_buffer_size)) return error;
    if (const int error = sock_buffer_size(socket, true, record.send_buffer_size)) return error;
    record.s = s;
    record.socket_type = static_cast<std::int8_t>(socket.type);
    record.flags = NET_SOCKINFO_F_SELF | (socket.nonblock ? NET_SOCKINFO_F_NONBLOCK : 0);
    if (ipv6) {
        const auto& local6 = reinterpret_cast<const sockaddr_in6&>(local);
        const auto& remote6 = reinterpret_cast<const sockaddr_in6&>(remote);
        std::memcpy(record.local_adr6, &local6.sin6_addr, sizeof(record.local_adr6));
        std::memcpy(record.remote_adr6, &remote6.sin6_addr, sizeof(record.remote_adr6));
        record.local_port = local6.sin6_port;
        record.remote_port = remote6.sin6_port;
        record.flags |= NET_SOCKINFO_F_IPV6;
    } else {
        const auto& local4 = reinterpret_cast<const sockaddr_in&>(local);
        const auto& remote4 = reinterpret_cast<const sockaddr_in&>(remote);
        record.local_adr = local4.sin_addr.s_addr;
        record.remote_adr = remote4.sin_addr.s_addr;
        record.local_port = local4.sin_port;
        record.remote_port = remote4.sin_port;
    }
    return 0;
}

int APS5_VABI sceNetGetSockInfo6(std::int32_t s, NetSockInfo6* info, std::uint32_t capacity, std::uint32_t flags) {
    if ((flags & ~(NET_SOCKINFO_TIME_WAIT | NET_SOCKINFO6_IPV46)) != 0) return fail(NET_EINVAL);
    const bool includeIpv4 = (flags & NET_SOCKINFO6_IPV46) != 0;
    std::vector<int> listed;
    if (s < 0) {
        {
            std::lock_guard lk(g_mutex);
            for (const auto& [descriptor, socket] : g_socks) {
                if (socket.family == NET_AF_INET6 || (includeIpv4 && socket.family == NET_AF_INET)) listed.push_back(descriptor);
            }
        }
        std::vector<int> kernel;
        KernelListSockets_nid_no_patch(&kernel);
        for (const int descriptor : kernel) {
            KernelSocketPoll::Description description;
            if (KernelDescribeSocket_nid_no_patch(descriptor, &description) &&
                (description.family == NET_AF_INET6 || (includeIpv4 && description.family == NET_AF_INET))) listed.push_back(descriptor);
        }
        std::sort(listed.begin(), listed.end());
    }
    if (!info) return s < 0 ? static_cast<int>(listed.size()) : fail(NET_EINVAL);
    if (static_cast<std::int32_t>(capacity) < 1) return fail(NET_EINVAL);
    NetSockInfo6 record;
    if (s >= 0) {
        if (const int error = fill_sock_info6(s, record, includeIpv4)) return fail(error);
        return CopySockInfo(info, 0, &record, sizeof(record)) ? 1 : fail(NET_EFAULT);
    }
    int written = 0;
    for (const int descriptor : listed) {
        if (written == static_cast<std::int32_t>(capacity)) break;
        const int error = fill_sock_info6(descriptor, record, includeIpv4);
        if (error == NET_EBADF || error == NET_EAFNOSUPPORT) continue;
        if (error != 0) return fail(error);
        if (!CopySockInfo(info, written, &record, sizeof(record))) return fail(NET_EFAULT);
        ++written;
    }
    return written;
}

int APS5_VABI sceNetEpollCreate(const char* name, int flags) {
    if (!name || flags != 0) return fail(NET_EINVAL);
    std::string guestName;
    if (const int error = ReadNetworkObjectName(name, guestName)) return fail(error);
    std::lock_guard lk(g_mutex);
    const int id = g_next_epoll++;
    g_epolls.insert(id);
    g_epoll_names[id] = std::move(guestName);
    g_epoll_socks.emplace(id, EpollRegistrations{});
    return id;
}

static std::string endpoint_text(const sockaddr_storage& address) {
    char text[INET6_ADDRSTRLEN] = {};
    std::uint16_t port = 0;
    std::string host;
    if (address.ss_family == AF_INET6) {
        const auto& v6 = reinterpret_cast<const sockaddr_in6&>(address);
        static constexpr in6_addr any{};
        host = std::memcmp(&v6.sin6_addr, &any, sizeof(any)) == 0 || inet_ntop(AF_INET6, &v6.sin6_addr, text, sizeof(text)) == nullptr ? "[*]" : std::string("[") + text + "]";
        port = ntohs(v6.sin6_port);
    } else {
        const auto& v4 = reinterpret_cast<const sockaddr_in&>(address);
        host = address.ss_family != AF_INET || v4.sin_addr.s_addr == 0 || inet_ntop(AF_INET, &v4.sin_addr, text, sizeof(text)) == nullptr ? "*" : std::string(text);
        port = address.ss_family == AF_INET ? ntohs(v4.sin_port) : 0;
    }
    return host + ":" + (port == 0 ? std::string("*") : std::to_string(port));
}

int APS5_VABI sceNetShowNetstat(void) {
    std::vector<std::pair<int, Sock>> sockets;
    std::vector<std::pair<int, std::string>> epolls;
    {
        std::lock_guard lock(g_mutex);
        if (!g_net_inited) return fail(NET_ENOTINIT);
        sockets.assign(g_socks.begin(), g_socks.end());
        epolls.assign(g_epoll_names.begin(), g_epoll_names.end());
    }
    const int pid = getpid_nid_postfix();
    std::printf("--- ID, type, [self/R/S/RE/SE//NB], ... ---\n");
    for (const int type : {NET_SOCK_DGRAM, NET_SOCK_STREAM, NET_SOCK_RAW}) {
        for (auto it = sockets.rbegin(); it != sockets.rend(); ++it) {
            const auto& [id, socket] = *it;
            if (socket.type != type) continue;
            sockaddr_storage local{};
            sockaddr_storage remote{};
            NativeLength length = sizeof(local);
            if (::getsockname(socket.native->value, reinterpret_cast<sockaddr*>(&local), &length) != 0) local = {};
            length = sizeof(remote);
            const bool connected = ::getpeername(socket.native->value, reinterpret_cast<sockaddr*>(&remote), &length) == 0;
            if (!connected) remote = {};
            local.ss_family = remote.ss_family = socket.family == NET_AF_INET6 ? AF_INET6 : AF_INET;
            int send = 0;
            int receive = 0;
            if (stored_socket_option(socket, NET_SO_SNDBUF, send) != 0) send = 0;
            if (stored_socket_option(socket, NET_SO_RCVBUF, receive) != 0) receive = 0;
            const char* kind = type == NET_SOCK_STREAM ? "tcp" : type == NET_SOCK_DGRAM ? "udp" : "raw";
            const char* state = type != NET_SOCK_STREAM ? "OPENED" : socket.listening ? "LISTEN" : connected ? "ESTABLISHED" : "CLOSED";
            std::printf("ID: %4d (%5s,  0) *....-%c %s pid=0x%08x %s\n", id, kind, socket.native->nonblock ? '*' : '.', state, static_cast<unsigned>(pid), socket.name.c_str());
            std::printf("  Local : %s%28s\n", endpoint_text(local).c_str(), "");
            std::printf("  Remote: %s%28s\n", endpoint_text(remote).c_str(), "");
            std::printf("  Send-Q: 0/%d TX: 0bps/0bps, dropped 0 (0) \n", send);
            std::printf("  Recv-Q: 0/%d RX: 0bps/0bps, dropped 0\n", receive);
        }
    }
    for (auto it = epolls.rbegin(); it != epolls.rend(); ++it)
        std::printf("ID: %4d (epoll)        *....-. OPENED pid=0x%08x %s\n", it->first, static_cast<unsigned>(pid), it->second.c_str());
    std::fflush(stdout);
    return 0;
}

int APS5_VABI sceNetShowNetstatWithMemory(int memid) {
    struct SocketStatus { int id; int family; int type; bool nonblock; bool bound; bool listening; };
    std::vector<SocketStatus> sockets;
    std::size_t poolSize = 0;
    {
        std::lock_guard lk(g_mutex);
        const auto pool = g_pools.find(memid);
        if (pool == g_pools.end()) return fail(NET_EBADF);
        poolSize = pool->second;
        sockets.reserve(g_socks.size());
        for (const auto& [id, socket] : g_socks)
            sockets.push_back({id, socket.family, socket.type, socket.native->nonblock, socket.bound, socket.listening});
    }
    std::fprintf(stdout, "sceNet netstat: pool=%d bytes=%zu sockets=%zu\n", memid, poolSize, sockets.size());
    for (const auto& socket : sockets)
        std::fprintf(stdout, "socket=%d family=%d type=%d nonblock=%d bound=%d listening=%d\n", socket.id, socket.family, socket.type, int(socket.nonblock), int(socket.bound), int(socket.listening));
    return 0;
}

int APS5_VABI sceNetGetMemoryPoolStats(int memid, NetMemoryPoolStats* stats) {
    NetMemoryPoolStats output{};
    {
        std::lock_guard lk(g_mutex);
        const auto pool = g_pools.find(memid);
        if (pool == g_pools.end()) {
            return fail(NET_EBADF);
        }
        if (stats == nullptr) {
            return fail(NET_EINVAL);
        }
        output = {pool->second, 4, 4};
    }
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(stats, &output, sizeof(output));
    errno = savedErrno;
    if (!copied) return fail(NET_EFAULT);
    return 0;
}

int APS5_VABI sceNetEpollDestroy(int eid) {
    std::lock_guard lk(g_mutex);
    if (g_epolls.erase(eid) == 0) {
        return fail(NET_EBADF);
    }
    g_epoll_names.erase(eid);
    g_epoll_socks.erase(eid);
    g_epoll_last_reported.erase(eid);
    g_epoll_resolvers_reported.erase(eid);
    g_epoll_aborted.erase(eid);
    g_cv.NotifyAll();
    return 0;
}

int APS5_VABI sceNetEpollAbort(int eid, int flags) {
    (void)flags;
    std::lock_guard lk(g_mutex);
    if (g_epolls.count(eid) == 0) {
        return fail(NET_EBADF);
    }
    g_epoll_aborted.insert(eid);
    g_cv.NotifyAll();
    return 0;
}

int APS5_VABI sceNetEpollControl(int eid, int op, int id, const NetEpollEvent* event) {
    if (op != NET_EPOLL_CTL_ADD && op != NET_EPOLL_CTL_MOD && op != NET_EPOLL_CTL_DEL) return fail(NET_EINVAL);
    if (op != NET_EPOLL_CTL_DEL) {
        if (!event) return fail(NET_EINVAL);
        std::uint32_t mask = 0;
        if (!GuestCopyIn_nid_no_patch(&mask, event, sizeof(mask))) GuestFault_nid_no_patch(__func__);
        if (mask == 0) return fail(NET_EINVAL);
    }
    bool kernel = false;
    {
        std::lock_guard lk(g_mutex);
        kernel = g_socks.count(id) == 0;
    }
    kernel = kernel && GuestSocketIsOpen_nid_no_patch(id);
    std::lock_guard lk(g_mutex);
    if (g_epolls.count(eid) == 0) {
        return fail(NET_EBADF);
    }
    const bool resolver = g_resolvers.count(id) != 0;
    if (!kernel && !resolver && g_socks.count(id) == 0) return fail(NET_EBADF);
    auto& registrations = g_epoll_socks[eid];
    if (op == NET_EPOLL_CTL_DEL) {
        if (registrations.erase(id) == 0) return fail(NET_ENOENT);
        g_epoll_resolvers_reported[eid].erase(id);
    } else {
        const bool adding = op == NET_EPOLL_CTL_ADD;
        const bool exists = registrations.count(id) != 0;
        if (adding && exists) return fail(NET_EADDRINUSE);
        if (!adding && !exists) return fail(NET_ENOENT);
        NetEpollEvent snapshot{};
        if (!GuestCopyIn_nid_no_patch(&snapshot, event, sizeof(snapshot))) GuestFault_nid_no_patch(__func__);
        registrations.insert_or_assign(id, std::make_shared<const NetEpollEvent>(snapshot));
        if (adding && resolver) g_epoll_resolvers_reported[eid][id] = 0;
    }
    g_cv.NotifyAll();
    return 0;
}

static const Resolver* UnreportedLookup(int eid, const EpollRegistrations::Entry& registration) {
    const auto resolver = g_resolvers.find(registration.first);
    if (resolver == g_resolvers.end() || resolver->second.pending || (registration.second->events & NET_EPOLLIN) == 0) return nullptr;
    return g_epoll_resolvers_reported[eid][registration.first] == resolver->second.completions ? nullptr : &resolver->second;
}

int APS5_VABI sceNetEpollWait(int eid, NetEpollEvent* events, int maxevents, int timeout) {
    if (!events || maxevents <= 0) return fail(NET_EINVAL);
    const auto output = reinterpret_cast<std::uintptr_t>(events);
    const auto copyReady = [&](std::size_t index, NetEpollEvent event, int descriptor, std::uint32_t flags) {
        if (index > (UINTPTR_MAX - output) / sizeof(event)) return false;
        event.ident = static_cast<std::uint64_t>(descriptor);
        event.reserved = 0;
        event.events = flags;
        return GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(output + index * sizeof(event)), &event, sizeof(event));
    };
    struct Watch {
        int descriptor;
        std::shared_ptr<const NetEpollEvent> registration;
        Sock socket;
        std::shared_ptr<void> kernelOwner;
        NativeSocket native = INVALID_NATIVE_SOCKET;

        const KernelSocketPoll::NativeOwner* Owner() const {
            return kernelOwner ? static_cast<const KernelSocketPoll::NativeOwner*>(kernelOwner.get()) : socket.native.get();
        }
    };
    const auto deadline = timeout > 0
        ? std::chrono::steady_clock::now() + std::chrono::microseconds(timeout)
        : std::chrono::steady_clock::time_point::max();
    for (;;) {
        std::vector<Watch> watches;
        std::vector<Watch> kernelWatches;
        bool lookupCompleted = false;
        bool lookupPending = false;
        {
            std::lock_guard lk(g_mutex);
            if (g_epolls.count(eid) == 0) return fail(NET_EBADF);
            if (g_epoll_aborted.erase(eid) != 0) return fail(NET_ECONNABORTED);
            const auto registration = g_epoll_socks.find(eid);
            if (registration != g_epoll_socks.end()) {
                for (const auto& entry : registration->second) {
                    if (const auto resolver = g_resolvers.find(entry.first); resolver != g_resolvers.end()) {
                        deliver_async_lookup(resolver->second);
                        if (resolver->second.pending) lookupPending = true;
                        if (UnreportedLookup(eid, entry) != nullptr) lookupCompleted = true;
                        continue;
                    }
                    const auto socket = g_socks.find(entry.first);
                    if (socket == g_socks.end()) kernelWatches.push_back({entry.first, entry.second, Sock{}, nullptr, INVALID_NATIVE_SOCKET});
                    else watches.push_back({entry.first, entry.second, socket->second, nullptr, socket->second.native->value});
                }
            }
        }
        std::vector<Watch> closedWatches;
        for (auto& watch : kernelWatches) {
            std::uintptr_t native = 0;
            if (KernelLookupSocketNative_nid_no_patch(watch.descriptor, &watch.kernelOwner, &native)) {
                watch.native = static_cast<NativeSocket>(native);
                KernelSocketPoll::Description description{};
                if (KernelDescribeSocket_nid_no_patch(watch.descriptor, &description)) watch.socket.type = description.type;
                watches.push_back(std::move(watch));
            } else {
                closedWatches.push_back(std::move(watch));
            }
        }
        if (!closedWatches.empty()) {
            std::lock_guard lk(g_mutex);
            const auto registration = g_epoll_socks.find(eid);
            if (registration != g_epoll_socks.end()) {
                for (const auto& watch : closedWatches) {
                    const auto entry = registration->second.find(watch.descriptor);
                    if (entry != registration->second.end() && entry->second == watch.registration && g_socks.count(watch.descriptor) == 0)
                        registration->second.erase(entry);
                }
            }
        }
        if (watches.empty() && !lookupCompleted) {
            if (timeout == 0) return 0;
            std::unique_lock lk(g_mutex);
            const auto now = std::chrono::steady_clock::now();
            if (timeout > 0 && now >= deadline) return 0;
            const auto slice = std::chrono::milliseconds(lookupPending ? 10 : 100);
            const auto wake = timeout > 0 ? std::min(deadline, now + slice) : now + slice;
            g_cv.WaitUntil(lk, wake);
            continue;
        }

#ifdef _WIN32
        std::vector<WSAPOLLFD> descriptors(watches.size());
        for (std::size_t index = 0; index < descriptors.size(); ++index) {
            descriptors[index].fd = watches[index].native;
            if (watches[index].registration->events & 1) descriptors[index].events |= POLLRDNORM;
            if (watches[index].registration->events & 2) descriptors[index].events |= POLLWRNORM;
        }
#else
        std::vector<pollfd> descriptors(watches.size());
        for (std::size_t index = 0; index < descriptors.size(); ++index) {
            descriptors[index].fd = watches[index].native;
#ifdef __linux__
            const auto& socket = watches[index].socket;
            const bool neverConnected = watches[index].kernelOwner
                ? KernelSocketNeverConnected_nid_no_patch(watches[index].descriptor)
                : socket.type == NET_SOCK_STREAM && !socket.connectAttempted && !socket.listening;
            if (neverConnected) descriptors[index].fd = -1;
#endif
            if (watches[index].registration->events & 1) descriptors[index].events |= POLLIN;
            if (watches[index].registration->events & 2) descriptors[index].events |= POLLOUT;
        }
#endif
        const auto now = std::chrono::steady_clock::now();
        const bool expired = timeout == 0 || (timeout > 0 && now >= deadline);
        int wait_ms = 10;
        if (expired || lookupCompleted) wait_ms = 0;
        else if (timeout > 0) {
            const auto remaining = std::chrono::duration_cast<std::chrono::microseconds>(deadline - now).count();
            wait_ms = static_cast<int>(std::min<std::int64_t>(10, (remaining + 999) / 1000));
        }
#ifdef _WIN32
        const int ready_count = descriptors.empty() ? 0 : GuestSockets::PollWithRefusals(descriptors.data(), descriptors.size(), wait_ms);
        for (std::size_t index = 0; index < descriptors.size(); ++index)
            if (const auto* owner = watches[index].Owner())
                descriptors[index].revents = closed_stream_events(watches[index].socket.type, *owner, descriptors[index].revents, descriptors[index].events);
#else
        const int ready_count = descriptors.empty() ? 0 : ::poll(descriptors.data(), descriptors.size(), wait_ms);
#ifdef __APPLE__
        for (std::size_t index = 0; index < descriptors.size(); ++index)
            if (const auto* owner = watches[index].Owner())
                descriptors[index].revents = closed_stream_events(watches[index].socket.type, *owner, descriptors[index].revents, descriptors[index].events);
#endif
#endif
        if (ready_count < 0) return fail(native_error());
#ifdef _WIN32
        for (std::size_t index = 0; index < descriptors.size(); ++index)
            if (const auto* owner = watches[index].Owner())
                descriptors[index].revents = receive_shut_events(descriptors[index].fd, *owner, descriptors[index].revents, descriptors[index].events);
#endif
        {
            std::lock_guard lk(g_mutex);
            if (g_epolls.count(eid) == 0) return fail(NET_EBADF);
            if (g_epoll_aborted.erase(eid) != 0) return fail(NET_ECONNABORTED);
            struct Ready {
                int descriptor;
                std::shared_ptr<const NetEpollEvent> registration;
                std::uint32_t events;
            };
            std::vector<Ready> ready;
            const auto& registrations = g_epoll_socks.at(eid);
            for (std::size_t index = 0; index < descriptors.size(); ++index) {
                const auto native_events = descriptors[index].revents;
                if (!native_events) continue;
                const auto registration = registrations.find(watches[index].descriptor);
                if (registration == registrations.end() || registration->second != watches[index].registration) continue;
                std::uint32_t guest_events = 0;
#ifdef _WIN32
                if (native_events & (POLLRDNORM | POLLPRI)) guest_events |= 1;
                if (native_events & POLLWRNORM) guest_events |= 2;
#else
                if (native_events & (POLLIN | POLLPRI)) guest_events |= 1;
                if (native_events & POLLOUT) guest_events |= 2;
#endif
                if (native_events & POLLERR) guest_events |= 8;
                if (native_events & POLLHUP) guest_events |= 16;
                ready.push_back({registration->first, registration->second, guest_events});
            }
            for (const auto& entry : registrations) {
                const Resolver* const resolver = UnreportedLookup(eid, entry);
                if (resolver == nullptr) continue;
                ready.push_back({entry.first, entry.second, NET_EPOLLIN | NET_EPOLLDESCID | (resolver->hangup ? NET_EPOLLHUP : 0u)});
            }
            auto& lastReported = g_epoll_last_reported[eid];
            std::sort(ready.begin(), ready.end(), [last = lastReported](const Ready& left, const Ready& right) {
                return std::pair(left.descriptor <= last, left.descriptor) < std::pair(right.descriptor <= last, right.descriptor);
            });
            int count = 0;
            for (const Ready& event : ready) {
                if (count >= maxevents) break;
                if (!copyReady(count, *event.registration, event.descriptor, event.events)) return count != 0 ? count : fail(NET_EFAULT);
                const auto resolver = g_resolvers.find(event.descriptor);
                if (resolver != g_resolvers.end()) g_epoll_resolvers_reported[eid][event.descriptor] = resolver->second.completions;
                lastReported = event.descriptor;
                ++count;
            }
            if (count > 0) return count;
        }
        if (expired) return 0;
#ifdef _WIN32
        KernelReapRaisedDeliveries_nid_no_patch();
#endif
    }
}

// Byte order and text conversion.
uint32_t APS5_VABI sceNetHtonl_nid_postfix(uint32_t host32) { return swap32(host32); }
uint16_t APS5_VABI sceNetHtons_nid_postfix(uint16_t host16) { return swap16(host16); }
uint64_t APS5_VABI sceNetHtonll(std::uint64_t host64) { return swap64(host64); }
uint64_t APS5_VABI sceNetNtohll(std::uint64_t net64) { return swap64(net64); }
uint32_t APS5_VABI sceNetNtohl_nid_postfix(uint32_t net32) { return swap32(net32); }
uint16_t APS5_VABI sceNetNtohs_nid_postfix(uint16_t net16) { return swap16(net16); }

int APS5_VABI sceNetInetPton(int af, const char* src, void* dst) {
    if (src == nullptr) {
        return fail(NET_EINVAL);
    }
    if (af != NET_AF_INET && af != NET_AF_INET6) {
        return fail(NET_EAFNOSUPPORT);
    }
    const auto convert = [](int family, const std::string& text, unsigned char* address) {
#ifdef __APPLE__
        if (family == AF_INET) {
            for (std::size_t i = 0; i + 1 < text.size(); ++i) {
                if (text[i] == '0' && (i == 0 || text[i - 1] == '.') && text[i + 1] >= '0' && text[i + 1] <= '9') return 0;
            }
        }
#endif // __APPLE__
#ifdef _WIN32
        return InetPtonA(family, text.c_str(), address);
#else
        return ::inet_pton(family, text.c_str(), address);
#endif
    };
    std::string head;
    bool whitespace = false;
    for (auto current = reinterpret_cast<std::uintptr_t>(src);; ++current) {
        char byte = 0;
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&byte, reinterpret_cast<const void*>(current), sizeof(byte));
        errno = savedErrno;
        if (!copied) return fail(NET_EFAULT);
        if (byte == '\0') break;
        if (std::string_view(" \t\n\v\f\r").find(byte) != std::string_view::npos) {
            whitespace = true;
            break;
        }
        head.push_back(byte);
        if (current == UINTPTR_MAX) return fail(NET_EFAULT);
    }
    const auto colon = head.rfind(':');
    const bool dottedTail = af == NET_AF_INET6 && colon != std::string::npos && head.find('.', colon) != std::string::npos;
    std::array<unsigned char, 16> address{};
    if (dottedTail && convert(AF_INET, head.substr(colon + 1), address.data()) != 1) {
        return 0;
    }
    if (af == NET_AF_INET6 && !dottedTail && whitespace) return 0;
    const int converted = af == NET_AF_INET6 ? __inet_pton_nid_postfix(af, head.c_str(), address.data()) : convert(AF_INET, head, address.data());
    if (converted == 1 && dst == nullptr && af == NET_AF_INET6) GuestFault_nid_no_patch(__func__);
    if (converted == 1 && dst != nullptr &&
        !GuestCopyOut_nid_no_patch(dst, address.data(), af == NET_AF_INET ? 4 : 16)) return fail(NET_EFAULT);
    return converted;
}

const char* APS5_VABI sceNetInetNtop(int af, const void* src, char* dst, uint32_t size) {
    if (src == nullptr || dst == nullptr) {
        set_errno(NET_EINVAL);
        return nullptr;
    }
    if (af != NET_AF_INET && af != NET_AF_INET6) {
        set_errno(NET_EAFNOSUPPORT);
        return nullptr;
    }
    std::array<std::uint8_t, 16> address{};
    if (!GuestCopyIn_nid_no_patch(address.data(), src, af == NET_AF_INET ? 4 : address.size())) {
        set_errno(NET_EFAULT);
        return nullptr;
    }
    char text[INET6_ADDRSTRLEN];
#ifdef _WIN32
    const auto* result = af == NET_AF_INET6 ? __inet_ntop_nid_postfix(af, address.data(), text, sizeof(text)) : InetNtopA(AF_INET, address.data(), text, sizeof(text));
#else
    const auto* result = af == NET_AF_INET6 ? __inet_ntop_nid_postfix(af, address.data(), text, sizeof(text)) : ::inet_ntop(AF_INET, address.data(), text, sizeof(text));
#endif
    if (!result) {
        set_errno(native_error());
        return nullptr;
    }
    const auto length = std::strlen(text) + 1;
    if (length > size) {
        set_errno(NET_ENOSPC);
        return nullptr;
    }
    if (!GuestCopyOut_nid_no_patch(dst, text, length)) {
        set_errno(NET_EFAULT);
        return nullptr;
    }
    return dst;
}

int APS5_VABI sceNetEtherNtostr(const NetEtherAddr* n, char* str, size_t len) {
    if (n == nullptr || str == nullptr || len < 18) {
        return fail(NET_EINVAL);
    }
    NetEtherAddr address{};
    if (!GuestCopyIn_nid_no_patch(&address, n, sizeof(address))) return fail(NET_EFAULT);
    std::array<char, 18> text{};
    std::snprintf(text.data(), text.size(), "%02x:%02x:%02x:%02x:%02x:%02x", address.data[0], address.data[1], address.data[2],
                  address.data[3], address.data[4], address.data[5]);
    if (!GuestCopyOut_nid_no_patch(str, text.data(), text.size())) return fail(NET_EFAULT);
    return 0;
}

int APS5_VABI sceNetEtherStrton(const char* text, NetEtherAddr* address) {
    if (text == nullptr || address == nullptr) return fail(NET_EINVAL);
    std::array<char, 17> input{};
    for (std::size_t copied = 0; copied < input.size();) {
        const auto address = reinterpret_cast<std::uintptr_t>(text) + copied;
        const std::size_t count = std::min<std::size_t>(input.size() - copied, 4096 - address % 4096);
        if (!GuestCopyIn_nid_no_patch(input.data() + copied, text + copied, count)) return fail(NET_EFAULT);
        if (std::memchr(input.data() + copied, '\0', count) != nullptr) return fail(NET_EINVAL);
        copied += count;
    }
    const auto hexDigit = [](char character) {
        if (character >= '0' && character <= '9') return character - '0';
        if (character >= 'a' && character <= 'z') return character - 'a' + 10;
        if (character >= 'A' && character <= 'Z') return character - 'A' + 10;
        return 0x7f;
    };
    NetEtherAddr parsed{};
    for (std::size_t index = 0; index < sizeof(parsed.data); ++index) {
        if (static_cast<unsigned char>(input[index * 3]) >= 128 || static_cast<unsigned char>(input[index * 3 + 1]) >= 128) {
            NotImplemented_nid_no_patch(__func__);
        }
        parsed.data[index] = static_cast<std::uint8_t>(hexDigit(input[index * 3]) * 16 + hexDigit(input[index * 3 + 1]));
    }
    if (!GuestCopyOut_nid_no_patch(address, &parsed, sizeof(parsed))) return fail(NET_EFAULT);
    return 0;
}

int APS5_VABI sceNetGetMacAddress(NetEtherAddr* addr, int flags) {
    if (addr == nullptr || flags != 0) {
        return fail(NET_EINVAL);
    }
    // Keep guest identity stable without exposing the host adapter address.
    const std::uint8_t mac[6] = {0x02, 0x50, 0x53, 0x35, 0x00, 0x01};
    if (!GuestCopyOut_nid_no_patch(addr, mac, sizeof(mac))) return fail(NET_EFAULT);
    return 0;
}

// Resolver results use the guest IPv4 address format while delegating lookup to host DNS.
int APS5_VABI sceNetResolverCreate(const char* name, int memid, int flags) {
    (void)name;
    (void)memid;
    if (flags != 0) return fail(NET_EINVAL);
    std::lock_guard lk(g_mutex);
    int id = NET_RESOLVER_ID_FIRST;
    for (auto it = g_resolvers.lower_bound(id); it != g_resolvers.end() && it->first == id; ++it) ++id;
    if (id >= NET_RESOLVER_ID_END) throw std::runtime_error("sceNetResolverCreate: more than " + std::to_string(NET_RESOLVER_ID_END - NET_RESOLVER_ID_FIRST) + " live resolvers are not implemented");
    g_resolvers[id] = Resolver{g_nextResolverIdentity++};
    return id;
}

int APS5_VABI sceNetResolverDestroy(int rid) {
    std::lock_guard lk(g_mutex);
    if (g_resolvers.erase(rid) == 0) return fail(NET_EBADF);
    for (auto& epoll : g_epoll_socks) epoll.second.erase(rid);
    for (auto& epoll : g_epoll_resolvers_reported) epoll.second.erase(rid);
    return 0;
}

HostLookup resolve_host(const std::string& hostname, int family) {
    HostLookup found;
    if (const auto lookup = g_resolverLookupForTests.load()) {
        if (!lookup(hostname.c_str(), family, found.addresses) || found.addresses.empty()) found.result = EAI_NONAME;
        return found;
    }
    addrinfo hints{};
    hints.ai_family = family;
    addrinfo* results = nullptr;
    found.result = ::getaddrinfo(hostname.c_str(), nullptr, &hints, &results);
    if (found.result != 0) return found;
    const std::unique_ptr<addrinfo, decltype(&::freeaddrinfo)> owner(results, &::freeaddrinfo);
    for (const addrinfo* entry = results; entry != nullptr; entry = entry->ai_next) {
        if (entry->ai_family != family) continue;
#ifdef __APPLE__
        if (family == AF_INET6 && IN6_IS_ADDR_V4MAPPED(&reinterpret_cast<const sockaddr_in6*>(entry->ai_addr)->sin6_addr)) continue;
#endif
        std::array<std::uint8_t, 16> address{};
        if (family == AF_INET6) std::memcpy(address.data(), &reinterpret_cast<const sockaddr_in6*>(entry->ai_addr)->sin6_addr, 16);
        else std::memcpy(address.data(), &reinterpret_cast<const sockaddr_in*>(entry->ai_addr)->sin_addr, 4);
        if (std::find(found.addresses.begin(), found.addresses.end(), address) == found.addresses.end()) found.addresses.push_back(address);
    }
    return found;
}

int lookup_host(int rid, const char* hostname, const char* func, int family, LookupGeneration& generation,
    std::vector<std::array<std::uint8_t, 16>>& addresses) {
    if (!initialize_sockets()) return fail(5);
    if (const int error = begin_lookup(rid, &Resolver::abort_ntoa, generation)) return error;
    std::string guestHostname;
    if (const int error = CopyGuestString_nid_no_patch(hostname, NI_MAXHOST, guestHostname))
        return end_lookup(rid, generation, fail(error));
    DnsOverride::Address overridden{};
    if (g_resolverLookupForTests.load() == nullptr && DnsOverride::LookupOverride(guestHostname.c_str(), overridden)) {
        if (family == AF_INET) {
            std::array<std::uint8_t, 16> address{};
            std::memcpy(address.data(), overridden.data(), overridden.size());
            if (std::find(addresses.begin(), addresses.end(), address) == addresses.end()) addresses.push_back(address);
        }
        if (addresses.empty()) {
            set_errno(NET_ENOENT);
            return end_lookup(rid, generation, NET_ERROR_RESOLVER_ENODNS);
        }
        return end_lookup(rid, generation, 0);
    }
    auto found = run_abortable_lookup(generation, [name = std::move(guestHostname), family] { return resolve_host(name, family); });
    if (!found) return end_lookup(rid, generation, fail(NET_EINTR));
    if (found->result != 0) {
        set_errno(found->result == EAI_AGAIN ? NET_ETIMEDOUT : NET_ENOENT);
        log_soft(func, "host DNS lookup failed");
        return end_lookup(rid, generation, NET_ERROR_RESOLVER_ENODNS);
    }
    addresses = std::move(found->addresses);
    if (addresses.empty()) {
        set_errno(NET_ENOENT);
        return end_lookup(rid, generation, NET_ERROR_RESOLVER_ENODNS);
    }
    return end_lookup(rid, generation, 0);
}

int lookup_ipv4(int rid, const char* hostname, const char* func, LookupGeneration& generation, std::vector<std::uint32_t>& addresses) {
    std::vector<std::array<std::uint8_t, 16>> found;
    if (const int error = lookup_host(rid, hostname, func, AF_INET, generation, found)) return error;
    for (const auto& address : found) {
        std::uint32_t value = 0;
        std::memcpy(&value, address.data(), sizeof(value));
        addresses.push_back(value);
    }
    return 0;
}

static bool valid_lookup_arguments(int timeout, int retry, int flags) {
    constexpr int minimumTimeout = 1000000;
    return timeout >= 0 && (timeout == 0 || timeout >= minimumTimeout) && retry >= 0 && (static_cast<unsigned>(flags) & 0xfffefffeu) == 0;
}

static bool resolver_exists(int rid) {
    std::lock_guard lk(g_mutex);
    return g_resolvers.find(rid) != g_resolvers.end();
}

bool is_address_literal(const char* hostname) {
    std::string name;
    if (CopyGuestString_nid_no_patch(hostname, NI_MAXHOST, name) != 0 || name.empty() || !initialize_sockets()) return false;
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_flags = AI_NUMERICHOST;
    addrinfo* results = nullptr;
    if (::getaddrinfo(name.c_str(), nullptr, &hints, &results) != 0) return false;
    ::freeaddrinfo(results);
    return true;
}

static int start_async_ntoa(int rid, const std::string& hostname, void* address) {
    const auto reserved = std::make_shared<PendingLookup>();
    reserved->address = address;
    {
        std::lock_guard lk(g_mutex);
        const auto resolver = g_resolvers.find(rid);
        if (resolver == g_resolvers.end()) return fail(NET_EBADF);
        deliver_async_lookup(resolver->second);
        if (resolver->second.pending) return fail(NET_RESOLVER_EBUSY);
        if (std::exchange(resolver->second.abort_ntoa, false)) {
            finish_async_lookup(resolver->second, NET_ERROR_BASE | NET_EINTR);
            return 0;
        }
        resolver->second.error = 0;
        resolver->second.pending = reserved;
    }
    auto found = start_lookup([hostname] { return resolve_host(hostname, AF_INET); });
    std::lock_guard lk(g_mutex);
    reserved->found = std::move(found);
    return 0;
}

int APS5_VABI sceNetResolverStartNtoa(int rid, const char* hostname, void* addr, int timeout, int retry, int flags) {
    if (!valid_lookup_arguments(timeout, retry, flags)) return fail(NET_EINVAL);
    if (!hostname || !addr) return fail(NET_EINVAL);
    if ((flags & NET_RESOLVER_ASYNC) != 0) {
        std::string name;
        DnsOverride::Address overridden{};
        if (CopyGuestString_nid_no_patch(hostname, NI_MAXHOST, name) == 0 && initialize_sockets() && !is_address_literal(hostname) &&
            (g_resolverLookupForTests.load() != nullptr || !DnsOverride::LookupOverride(name.c_str(), overridden))) return start_async_ntoa(rid, name, addr);
    }
    std::vector<std::uint32_t> addresses;
    LookupGeneration generation;
    int error = lookup_ipv4(rid, hostname, __func__, generation, addresses);
    if (error == 0 && !GuestCopyOut_nid_no_patch(addr, addresses.data(), sizeof(addresses[0]))) error = fail(NET_EFAULT);
    return (flags & NET_RESOLVER_ASYNC) != 0 ? complete_async_lookup(rid, generation, error) : error;
}

int APS5_VABI sceNetResolverStartNtoa6(int rid, const char* hostname, void* addr, int timeout, int retry, int flags) {
    if (!valid_lookup_arguments(timeout, retry, flags)) return fail(NET_EINVAL);
    if (!resolver_exists(rid)) return fail(NET_EBADF);
    if (flags != 0) throw std::runtime_error("sceNetResolverStartNtoa6: flags " + std::to_string(flags) + " are not supported");
    if (!hostname || !addr) return fail(NET_EINVAL);
    std::vector<std::array<std::uint8_t, 16>> addresses;
    LookupGeneration generation;
    if (const int error = lookup_host(rid, hostname, __func__, AF_INET6, generation, addresses)) return error;
    return GuestCopyOut_nid_no_patch(addr, addresses.front().data(), addresses.front().size()) ? 0 : fail(NET_EFAULT);
}

static_assert(sizeof(NetResolverRecord) == 32 && offsetof(NetResolverRecord, family) == 16);
static_assert(sizeof(NetResolverInfo) == 384 && offsetof(NetResolverInfo, count) == 320 && offsetof(NetResolverInfo, count4) == 324);

int lookup_records(int rid, const char* hostname, NetResolverInfo* info, int flags, int supportedFlags, const char* func) {
    if ((flags & ~supportedFlags) != 0) throw std::runtime_error(std::string(func) + ": flags " + std::to_string(flags) + " are not supported");
    if (!hostname || !info) return fail(NET_EINVAL);
    if (flags != 0 && is_address_literal(hostname)) throw std::runtime_error(std::string(func) + ": an IP address literal with flags " + std::to_string(flags) + " is not supported");
    std::vector<std::uint32_t> addresses;
    LookupGeneration generation;
    if (const int error = lookup_ipv4(rid, hostname, func, generation, addresses)) return error;
    NetResolverInfo output{};
    output.count = static_cast<std::int32_t>(std::min(addresses.size(), std::size(output.records)));
    output.count4 = output.count;
    for (std::int32_t index = 0; index < output.count; ++index) {
        output.records[index].address = addresses[index];
        output.records[index].family = NET_AF_INET;
    }
    return GuestCopyOut_nid_no_patch(info, &output, sizeof(output)) ? 0 : fail(NET_EFAULT);
}

int APS5_VABI sceNetResolverStartNtoaMultipleRecords(int rid, const char* hostname, NetResolverInfo* info, int timeout,
    int retry, int flags) {
    (void)timeout;
    (void)retry;
    return lookup_records(rid, hostname, info, flags, NET_RESOLVER_START_NTOA_DISABLE_IPADDRESS, __func__);
}

int APS5_VABI sceNetResolverStartNtoaMultipleRecordsEx(int rid, const char* hostname, NetResolverInfo* info, int timeout,
    int retry, int flags) {
    (void)timeout;
    (void)retry;
    return lookup_records(rid, hostname, info, flags, 0, __func__);
}

int reverse_lookup(int rid, const sockaddr* address, NativeLength addressLength, char* hostname, int len, const char* func) {
    if (!initialize_sockets()) return fail(5);
    LookupGeneration generation;
    if (const int error = begin_lookup(rid, &Resolver::abort_aton, generation)) return error;
    sockaddr_storage target{};
    std::memcpy(&target, address, static_cast<std::size_t>(addressLength));
    const auto capacity = std::min<std::size_t>(static_cast<std::size_t>(len), NI_MAXHOST);
    const auto found = run_abortable_lookup(generation, [target, addressLength, capacity] {
        std::pair<int, std::array<char, NI_MAXHOST>> output{};
        auto& [status, text] = output;
        const auto* const source = reinterpret_cast<const sockaddr*>(&target);
        const auto reverseLookup = g_resolverReverseLookupForTests.load();
        status = reverseLookup ? reverseLookup(source, static_cast<std::size_t>(addressLength), text.data(), capacity)
                               : ::getnameinfo(source, addressLength, text.data(), static_cast<NativeLength>(capacity), nullptr, 0, NI_NAMEREQD);
        return output;
    });
    if (!found) return end_lookup(rid, generation, fail(NET_EINTR));
    const auto& [result, name] = *found;
    if (result != 0) {
        set_errno(result == EAI_AGAIN ? NET_ETIMEDOUT : NET_ENOENT);
        log_soft(func, "host reverse DNS lookup failed");
        return end_lookup(rid, generation, NET_ERROR_RESOLVER_ENODNS);
    }
    if (const int error = end_lookup(rid, generation, 0)) return error;
    if (!GuestCopyOut_nid_no_patch(hostname, name.data(), std::strlen(name.data()) + 1)) return fail(NET_EFAULT);
    return 0;
}

int APS5_VABI sceNetResolverStartAton(int rid, const void* addr, char* hostname, int len, int timeout, int retry, int flags) {
    (void)timeout;
    (void)retry;
    (void)flags;
    if (!addr || !hostname || len <= 0) return fail(NET_EINVAL);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    if (!GuestCopyIn_nid_no_patch(&address.sin_addr, addr, sizeof(address.sin_addr))) return fail(NET_EFAULT);
    return reverse_lookup(rid, reinterpret_cast<const sockaddr*>(&address), sizeof(address), hostname, len, __func__);
}

int APS5_VABI sceNetResolverStartAton6(int rid, const void* addr, char* hostname, int len, int timeout, int retry, int flags) {
    (void)timeout;
    (void)retry;
    if (flags != 0) throw std::runtime_error("sceNetResolverStartAton6: flags " + std::to_string(flags) + " are not supported");
    if (!addr || !hostname || len <= 0) return fail(NET_EINVAL);
    sockaddr_in6 address{};
    address.sin6_family = AF_INET6;
    if (!GuestCopyIn_nid_no_patch(&address.sin6_addr, addr, sizeof(address.sin6_addr))) return fail(NET_EFAULT);
    return reverse_lookup(rid, reinterpret_cast<const sockaddr*>(&address), sizeof(address), hostname, len, __func__);
}

int APS5_VABI sceNetResolverGetError(int rid, int* status) {
    if (!status) return fail(NET_EINVAL);
    int error = 0;
    {
        std::lock_guard lk(g_mutex);
        const auto resolver = g_resolvers.find(rid);
        if (resolver == g_resolvers.end()) return fail(NET_EBADF);
        deliver_async_lookup(resolver->second);
        error = resolver->second.error;
    }
    if (!GuestWritable_nid_no_patch(status, sizeof(error)) ||
        !GuestCopyOut_nid_no_patch(status, &error, sizeof(error))) {
        GuestFault_nid_no_patch(__func__);
    }
    return 0;
}

int APS5_VABI sceNetResolverAbort(int rid, int flags) {
    constexpr int preservation = NET_RESOLVER_ABORT_FLAG_NTOA_PRESERVATION | NET_RESOLVER_ABORT_FLAG_ATON_PRESERVATION;
    std::lock_guard lk(g_mutex);
    const auto resolver = g_resolvers.find(rid);
    if (resolver == g_resolvers.end()) return fail(NET_EBADF);
    if ((flags & ~preservation) != 0) throw std::runtime_error("sceNetResolverAbort: flags " + std::to_string(flags) + " are not supported");
    deliver_async_lookup(resolver->second);
    const bool running = resolver->second.running != 0;
    if (running) {
        ++*resolver->second.aborts;
        resolver->second.error = NET_ERROR_BASE | NET_EINTR;
    }
    if (resolver->second.pending) {
        resolver->second.pending.reset();
        finish_async_lookup(resolver->second, NET_ERROR_BASE | NET_EINTR);
        return 0;
    }
    if (running) return 0;
    if ((flags & NET_RESOLVER_ABORT_FLAG_NTOA_PRESERVATION) != 0) resolver->second.abort_ntoa = true;
    if ((flags & NET_RESOLVER_ABORT_FLAG_ATON_PRESERVATION) != 0) resolver->second.abort_aton = true;
    return 0;
}

int APS5_VABI sceNetShowIfconfig() {
    {
        std::lock_guard lock(g_mutex);
        if (!g_net_inited) return fail(NET_ENOTINIT);
    }
    const auto dotted = [](std::uint32_t address) {
        char text[INET_ADDRSTRLEN] = {};
        in_addr value{};
        value.s_addr = address;
        return std::string(inet_ntop(AF_INET, &value, text, sizeof(text)) != nullptr ? text : "0.0.0.0");
    };
    std::uint32_t address = 0;
    std::uint32_t netmask = 0;
    std::uint32_t mtu = 0;
    if (NetCtlHostIpv4Address_nid_no_patch(&address, &netmask, &mtu)) {
        NetEtherAddr mac{};
        sceNetGetMacAddress(&mac, 0);
        std::printf("eth0 (index=1)\n");
        std::printf("   Type:Ethernet HWaddr:%02x:%02x:%02x:%02x:%02x:%02x\n", mac.data[0], mac.data[1], mac.data[2], mac.data[3], mac.data[4], mac.data[5]);
        std::printf("   inet:%s/%s Bcast:%s\n", dotted(address).c_str(), dotted(netmask).c_str(), dotted(address | ~netmask).c_str());
        std::printf("   UP BROADCAST MULTICAST INTERNET CONNECTED MTU:%u(max:%u) \n", mtu, mtu);
    }
    std::printf("lo0 (index=2)\n");
    std::printf("   inet:127.0.0.1/255.0.0.0\n");
    std::printf("   inet6:::1/128\n");
    std::printf("   UP MULTICAST CONNECTED MTU:16384(max:16384) \n");
    std::array<std::uint32_t, 2> servers{};
    NetCtlHostDnsServers_nid_no_patch(servers.data(), servers.size());
    std::printf("dns addresses\n");
    std::printf("   %s, %s\n", dotted(servers[0]).c_str(), dotted(servers[1]).c_str());
    std::printf("   ::, ::\n");
    std::fflush(stdout);
    return 0;
}

extern const std::uint8_t in6addr_any_nid_postfix[16] = {};
extern const std::uint8_t in6addr_loopback_nid_postfix[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};

int APS5_VABI sceNetClearDnsCache(int flags) {
    std::lock_guard lock(g_mutex);
    if (!g_net_inited) return fail(NET_ENOTINIT);
    if (flags != 0) return fail(NET_EINVAL);
    return 0;
}

int APS5_VABI sceNetGetStatisticsInfo(NetStatisticsInfo* info, std::uint32_t flags) {
    if (info == nullptr) return fail(NET_EFAULT);
    constexpr std::int32_t FREE_BYTES = 16 * 1024 * 1024;
    const NetStatisticsInfo stats{FREE_BYTES, FREE_BYTES, 0, 0, FREE_BYTES, FREE_BYTES};
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(info, &stats, sizeof(stats));
    errno = savedErrno;
    if (!copied) return fail(NET_EFAULT);
    return 0;
}

int APS5_VABI sceNetGetInterfaceStats(NetInterfaceStats* stats, std::uint32_t flags) {
    if (stats == nullptr || flags != 0) NotImplemented_nid_no_patch(__func__);
    NetInterfaceStats result{};
    NetCtlHostTraffic_nid_no_patch(&result.txBytes, &result.rxBytes);
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(stats, &result, sizeof(result));
    errno = savedErrno;
    if (!copied) return fail(NET_EFAULT);
    return 0;
}

int APS5_VABI sceNetSetDnsInfo(const NetDnsInfo* info, std::uint32_t flags) {
    if (!g_net_inited) return fail(NET_ENOTINIT);
    if (flags != 0) return fail(NET_EINVAL);
    NetDnsInfo servers{};
    if (info && !GuestSocketReadGuest_nid_no_patch(&servers, info, sizeof(servers))) return fail(NET_EFAULT);
    if (info && servers.primaryAddress == 0) return fail(NET_EINVAL);
    std::lock_guard lock(g_dnsLock);
    g_dnsOverridden = info != nullptr;
    g_dnsOverride = servers;
    return 0;
}

int APS5_VABI sceNetShowIfconfigWithMemory(std::int32_t poolId) {
    std::lock_guard lk(g_mutex);
    if (g_pools.find(poolId) == g_pools.end()) return fail(NET_EBADF);
    return 0;
}

int APS5_VABI sceNetShowPolicy(void) {
    return 0;
}

int APS5_VABI sceNetShowPolicyWithMemory(std::int32_t poolId) {
    std::lock_guard lk(g_mutex);
    if (g_pools.find(poolId) == g_pools.end()) return fail(NET_EBADF);
    return 0;
}

int APS5_VABI sceNetShowRoute(void) {
    return 0;
}

int APS5_VABI sceNetShowRouteWithMemory(std::int32_t poolId) {
    std::lock_guard lk(g_mutex);
    if (g_pools.find(poolId) == g_pools.end()) return fail(NET_EBADF);
    return 0;
}

namespace {

constexpr std::size_t NET_RESOLVER_CONNECTION_SIZE = 0x1E0;

struct ResolverConnectionState {
    std::int32_t socketType{};
    std::atomic<bool> aborted{false};
    bool destroyed{false};
    bool connecting{false};
    std::mutex mutex;
    std::condition_variable cv;
    std::int32_t activeSocket{-1};
};

void CancelResolverConnectionState(ResolverConnectionState& state, bool markDestroyed) {
    std::int32_t activeSock = -1;
    {
        std::lock_guard lk(state.mutex);
        if (markDestroyed) state.destroyed = true;
        state.aborted.store(true);
        activeSock = std::exchange(state.activeSocket, -1);
    }
    state.cv.notify_all();
    if (activeSock >= 0) sceNetSocketClose(activeSock);
}

std::mutex g_resolverConnMutex;
std::unordered_map<const NetResolverConnection*, std::shared_ptr<ResolverConnectionState>> g_resolverConnections;

}

int APS5_VABI sceNetResolverConnectAbort(NetResolverConnection* connection, std::uint32_t flags) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (connection == nullptr || flags > 1) return fail(NET_EINVAL);
    std::shared_ptr<ResolverConnectionState> state;
    {
        std::lock_guard lk(g_resolverConnMutex);
        std::uint8_t createdFlags = 0;
        if (!GuestCopyIn_nid_no_patch(&createdFlags, reinterpret_cast<const std::uint8_t*>(connection) + NET_RESOLVER_CONNECTION_FLAGS, sizeof(createdFlags))) {
            return fail(NET_EFAULT);
        }
        if ((createdFlags & 1) == 0) return fail(NET_EBADF);
        auto it = g_resolverConnections.find(connection);
        if (it != g_resolverConnections.end()) state = it->second;
    }
    if (!state) return fail(NET_EBADF);
    CancelResolverConnectionState(*state, false);
    return 0;
}

int APS5_VABI sceNetResolverConnectCreate(const char* name, std::int32_t socketType, NetResolverConnection* connection, std::uint32_t flags) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (connection == nullptr || flags != 0) return fail(NET_EINVAL);
    if (name != nullptr) {
        char probe = 0;
        if (!GuestCopyIn_nid_no_patch(&probe, name, sizeof(probe))) return fail(NET_EFAULT);
    }
    std::array<std::uint8_t, NET_RESOLVER_CONNECTION_SIZE> zeroBuf{};
    zeroBuf[NET_RESOLVER_CONNECTION_FLAGS] = 1;
    if (!GuestWritable_nid_no_patch(connection, zeroBuf.size())) return fail(NET_EFAULT);
    auto state = std::make_shared<ResolverConnectionState>();
    state->socketType = socketType;
    std::shared_ptr<ResolverConnectionState> previous;
    {
        std::lock_guard lk(g_resolverConnMutex);
        auto [it, inserted] = g_resolverConnections.emplace(connection, state);
        if (!inserted) {
            previous = std::move(it->second);
            it->second = state;
        }
        bool committed = false;
        struct CreateRollback {
            std::unordered_map<const NetResolverConnection*, std::shared_ptr<ResolverConnectionState>>& map;
            std::unordered_map<const NetResolverConnection*, std::shared_ptr<ResolverConnectionState>>::iterator it;
            bool inserted;
            std::shared_ptr<ResolverConnectionState>& previous;
            bool& committed;
            ~CreateRollback() {
                if (committed) return;
                if (inserted) {
                    map.erase(it);
                } else {
                    it->second = std::move(previous);
                }
            }
        } rollback{g_resolverConnections, it, inserted, previous, committed};
        if (!GuestCopyOut_nid_no_patch(connection, zeroBuf.data(), zeroBuf.size())) return fail(NET_EFAULT);
        committed = true;
    }
    if (previous) CancelResolverConnectionState(*previous, true);
    return 0;
}

int APS5_VABI sceNetResolverConnect(NetResolverConnection* connection, const char* hostname, std::uint16_t port, const NetResolverConnectOption* option) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (connection == nullptr || hostname == nullptr) return fail(NET_EINVAL);
    std::shared_ptr<ResolverConnectionState> state;
    {
        std::lock_guard lk(g_resolverConnMutex);
        std::uint8_t createdFlags = 0;
        if (!GuestCopyIn_nid_no_patch(&createdFlags, reinterpret_cast<const std::uint8_t*>(connection) + NET_RESOLVER_CONNECTION_FLAGS, sizeof(createdFlags))) {
            return fail(NET_EFAULT);
        }
        if ((createdFlags & 1) == 0) return fail(NET_EBADF);
        auto it = g_resolverConnections.find(connection);
        if (it != g_resolverConnections.end()) state = it->second;
    }
    if (!state) return fail(NET_EBADF);
    NetResolverConnectOption opt{};
    bool hasOption = false;
    if (option != nullptr) {
        if (!GuestCopyIn_nid_no_patch(&opt, option, sizeof(opt))) return fail(NET_EFAULT);
        hasOption = true;
    }
    std::string hostStr;
    for (std::size_t i = 0; i < 256; ++i) {
        char ch = 0;
        if (!GuestCopyIn_nid_no_patch(&ch, hostname + i, sizeof(ch))) return fail(NET_EFAULT);
        if (ch == '\0') break;
        hostStr.push_back(ch);
    }
    if (hostStr.empty()) return fail(NET_EINVAL);
    {
        std::lock_guard lk(state->mutex);
        if (state->destroyed) return fail(NET_EBADF);
        if (state->connecting) return fail(NET_EBUSY);
        state->connecting = true;
        state->aborted.store(false);
    }
    struct ConnectingGuard {
        std::shared_ptr<ResolverConnectionState> state;
        ~ConnectingGuard() {
            std::lock_guard lk(state->mutex);
            state->connecting = false;
        }
    } connectingGuard{state};
    initialize_sockets();
    struct ResolveResult {
        std::mutex mutex;
        bool done{false};
        int gaiRc{-1};
        struct addrinfo* resList{nullptr};
        bool abandoned{false};
    };
    auto resolveRes = std::make_shared<ResolveResult>();
    int sockType = state->socketType;
    std::string portStr = std::to_string(port);
    Libc::StartDetachedHostThread([resolveRes, hostStr, portStr, sockType, state]() {
        struct addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = (sockType == NET_SOCK_DGRAM || sockType == NET_SOCK_DGRAM_P2P) ? SOCK_DGRAM : SOCK_STREAM;
        struct addrinfo* list = nullptr;
        int rc = getaddrinfo(DnsOverride::LookupNode(hostStr).c_str(), portStr.c_str(), &hints, &list);
        bool freeNow = false;
        {
            std::lock_guard stateLk(state->mutex);
            std::lock_guard lk(resolveRes->mutex);
            if (resolveRes->abandoned) {
                freeNow = true;
            } else {
                resolveRes->gaiRc = rc;
                resolveRes->resList = list;
                resolveRes->done = true;
            }
        }
        if (freeNow && list != nullptr) freeaddrinfo(list);
        state->cv.notify_all();
    });
    {
        std::unique_lock lk(state->mutex);
        state->cv.wait(lk, [&]() {
            if (state->aborted.load()) return true;
            std::lock_guard rlk(resolveRes->mutex);
            return resolveRes->done;
        });
    }
    if (state->aborted.load()) {
        struct addrinfo* listToFree = nullptr;
        {
            std::lock_guard rlk(resolveRes->mutex);
            resolveRes->abandoned = true;
            listToFree = std::exchange(resolveRes->resList, nullptr);
        }
        if (listToFree != nullptr) freeaddrinfo(listToFree);
        return fail(NET_EINTR);
    }
    struct addrinfo* resList = resolveRes->resList;
    if (resolveRes->gaiRc != 0 || resList == nullptr) {
        if (resList != nullptr) freeaddrinfo(resList);
        return fail(NET_ENOENT);
    }
    std::vector<struct addrinfo*> ordered;
    for (auto* p = resList; p != nullptr; p = p->ai_next) {
        if (p->ai_family == AF_INET6) ordered.push_back(p);
    }
    for (auto* p = resList; p != nullptr; p = p->ai_next) {
        if (p->ai_family != AF_INET6) ordered.push_back(p);
    }
    int lastErr = NET_EHOSTUNREACH;
    for (auto* p : ordered) {
        if (state->aborted.load()) {
            freeaddrinfo(resList);
            return fail(NET_EINTR);
        }
        int domain = (p->ai_family == AF_INET6) ? NET_AF_INET6 : NET_AF_INET;
        int sock = sceNetSocket(nullptr, domain, state->socketType, 0);
        if (sock < 0) {
            lastErr = sock & 0xFF;
            continue;
        }
        bool abortedBeforePublish = false;
        {
            std::lock_guard lk(state->mutex);
            if (state->aborted.load()) {
                abortedBeforePublish = true;
            } else {
                state->activeSocket = sock;
            }
        }
        if (abortedBeforePublish) {
            sceNetSocketClose(sock);
            freeaddrinfo(resList);
            return fail(NET_EINTR);
        }
        std::array<std::uint8_t, 28> guestAddr{};
        std::uint32_t addrLen = 0;
        if (p->ai_family == AF_INET && p->ai_addrlen >= sizeof(sockaddr_in)) {
            addrLen = 16;
            guestAddr[0] = 16;
            guestAddr[1] = NET_AF_INET;
            std::memcpy(guestAddr.data() + 2, reinterpret_cast<const std::uint8_t*>(p->ai_addr) + 2, 6);
        } else if (p->ai_family == AF_INET6 && p->ai_addrlen >= sizeof(sockaddr_in6)) {
            addrLen = 28;
            guestAddr[0] = 28;
            guestAddr[1] = NET_AF_INET6;
            std::memcpy(guestAddr.data() + 2, reinterpret_cast<const std::uint8_t*>(p->ai_addr) + 2, 26);
        }
        if (hasOption && opt.connectionTimeout > 0) {
            sceNetSetsockopt(sock, NET_SOL_SOCKET, NET_SO_SCE_CONNECTTIMEO, &opt.connectionTimeout, sizeof(opt.connectionTimeout));
        }
        int rc = (addrLen > 0) ? sceNetConnect(sock, guestAddr.data(), addrLen) : fail(NET_EAFNOSUPPORT);
        bool stillOwned = false;
        bool wasAborted = false;
        {
            std::lock_guard lk(state->mutex);
            wasAborted = state->aborted.load();
            stillOwned = (state->activeSocket == sock) && !wasAborted;
            if (state->activeSocket == sock) state->activeSocket = -1;
        }
        if (rc == 0 && stillOwned) {
            freeaddrinfo(resList);
            return sock;
        }
        if (rc == 0) {
            if (stillOwned) sceNetSocketClose(sock);
            freeaddrinfo(resList);
            return fail(NET_EINTR);
        }
        lastErr = rc & 0xFF;
        if (stillOwned || !wasAborted) sceNetSocketClose(sock);
    }
    freeaddrinfo(resList);
    if (state->aborted.load()) return fail(NET_EINTR);
    return fail(lastErr);
}

int APS5_VABI sceNetResolverConnectDestroy(NetResolverConnection* connection) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (connection == nullptr) return fail(NET_EINVAL);
    std::shared_ptr<ResolverConnectionState> state;
    {
        std::lock_guard lk(g_resolverConnMutex);
        std::uint8_t flags = 0;
        auto* flagsPtr = reinterpret_cast<std::uint8_t*>(connection) + NET_RESOLVER_CONNECTION_FLAGS;
        if (!GuestCopyIn_nid_no_patch(&flags, flagsPtr, sizeof(flags))) {
            return fail(NET_EFAULT);
        }
        if ((flags & 1) == 0) return fail(NET_EBADF);
        flags &= ~std::uint8_t{1};
        if (!GuestCopyOut_nid_no_patch(flagsPtr, &flags, sizeof(flags))) {
            return fail(NET_EFAULT);
        }
        auto it = g_resolverConnections.find(connection);
        if (it != g_resolverConnections.end()) {
            state = std::move(it->second);
            g_resolverConnections.erase(it);
        }
    }
    if (state) CancelResolverConnectionState(*state, true);
    return 0;
}

int APS5_VABI sceNetSetDns6Info(const NetDns6Info* info, std::uint32_t flags) {
    if (!g_net_inited) return fail(NET_ENOTINIT);
    if (flags != 0) return fail(NET_EINVAL);
    NetDns6Info servers{};
    if (info && !GuestSocketReadGuest_nid_no_patch(&servers, info, sizeof(servers))) return fail(NET_EFAULT);
    if (info && IsZeroAddress(servers.primaryAddress)) return fail(NET_EINVAL);
    std::lock_guard lock(g_dnsLock);
    g_dns6Override = servers;
    return 0;
}

int APS5_VABI sceNetShowRoute6(void) {
    return 0;
}

int APS5_VABI sceNetShowRoute6WithMemory(std::int32_t poolId) {
    std::lock_guard lk(g_mutex);
    if (g_pools.find(poolId) == g_pools.end()) return fail(NET_EBADF);
    return 0;
}

NetRouteInfo* APS5_VABI sceNetAllocateAllRouteInfo(std::int32_t interfaceId, std::int32_t* count) {
    if (!net_initialized()) return nullptr;
    NotImplemented_nid_no_patch(__func__);
}

NetRouteInfo* APS5_VABI sceNetAllocateAllRouteInfo6(std::int32_t interfaceId, std::int32_t* count) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetControl(std::uint32_t interfaceId, std::int32_t interfaceIndex, std::uint32_t command, void* data, std::uint32_t dataSize) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (interfaceId == NET_ANY_INTERFACE ? interfaceIndex < 0 : interfaceIndex != 0) return fail(NET_EINVAL);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetDbgInit(NetDebugParameter* parameter, std::uint32_t flags) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetEventCallbackCreate(std::uint32_t interfaceId, NetEventCallback callback, void* userData, std::uint32_t flags) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (callback == nullptr || flags != 0) return fail(NET_EINVAL);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetEventCallbackDestroy(std::uint32_t interfaceId, std::uint32_t flags) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    return fail(NET_EINVAL);
}

int APS5_VABI sceNetEventCallbackGetError(std::uint32_t interfaceId, std::int32_t* error, std::uint32_t flags) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    return fail(NET_EINVAL);
}

int APS5_VABI sceNetEventCallbackWaitCB(std::int32_t timeout, void* waitData, std::uint32_t flags) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    return fail(flags != 0 ? NET_EINVAL : NET_ENOENT);
}

int APS5_VABI sceNetFreeAllRouteInfo(void* routes) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    sceNetMemoryFree(routes);
    return 0;
}

int APS5_VABI sceNetGetArpInfo(NetArpInfo* info, std::uint32_t flags) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (flags > 3) return fail(NET_EINVAL);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetGetAppMemInfo(NetAppMemoryInfo* info, std::uint32_t flags) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetGetDnsInfo(NetDnsInfo* info, std::uint32_t flags) {
    if (!g_net_inited) return fail(NET_ENOTINIT);
    if (flags != 0 || !info) return fail(NET_EINVAL);
    NetDnsInfo output{};
    int count = 0;
    {
        std::lock_guard lock(g_dnsLock);
        if (g_dnsOverridden) {
            output = g_dnsOverride;
            count = output.secondaryAddress == 0 ? 1 : 2;
        }
    }
    if (count == 0) {
        std::array<std::uint32_t, 2> servers{};
        count = static_cast<int>(std::min(NetCtlHostDnsServers_nid_no_patch(servers.data(), servers.size()), servers.size()));
        std::memcpy(&output, servers.data(), sizeof(servers));
    }
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(info, &output, sizeof(output));
    errno = savedErrno;
    if (!copied) return fail(NET_EFAULT);
    return count;
}

int APS5_VABI sceNetGetIfList(std::int32_t interfaceId, NetInterfaceInfo* interfaces, std::uint32_t capacity) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (interfaceId != -1 && (interfaces != nullptr || capacity != 0) && (interfaces == nullptr || capacity != 1)) return fail(NET_EINVAL);
    std::vector<NetInterfaceInfo> records;
    std::uint32_t address = 0;
    std::uint32_t netmask = 0;
    std::uint32_t mtu = 0;
    if (NetCtlHostIpv4Address_nid_no_patch(&address, &netmask, &mtu)) {
        NetInterfaceInfo eth{};
        std::strncpy(eth.name, "eth0", sizeof(eth.name) - 1);
        eth.interfaceId = 1;
        eth.address = address;
        eth.broadcast = address | ~netmask;
        eth.destination = eth.broadcast;
        eth.netmask = netmask;
        eth.flags = static_cast<std::uint16_t>(NET_IFF_UP | NET_IFF_BROADCAST | NET_IFF_RUNNING | NET_IFF_MULTICAST);
        eth.mediaLink = 1;
        NetEtherAddr mac{};
        sceNetGetMacAddress(&mac, 0);
        std::memcpy(eth.mac, mac.data, sizeof(eth.mac));
        eth.mtu = mtu;
        eth.metric = mtu;
        records.push_back(eth);
    }
    NetInterfaceInfo lo{};
    std::strncpy(lo.name, "lo0", sizeof(lo.name) - 1);
    lo.interfaceId = 2;
    const std::uint8_t loopbackOctets[4] = {127, 0, 0, 1};
    const std::uint8_t loopbackMask[4] = {255, 0, 0, 0};
    std::memcpy(&lo.address, loopbackOctets, sizeof(loopbackOctets));
    std::memcpy(&lo.broadcast, loopbackOctets, sizeof(loopbackOctets));
    std::memcpy(&lo.destination, loopbackOctets, sizeof(loopbackOctets));
    std::memcpy(&lo.netmask, loopbackMask, sizeof(loopbackMask));
    lo.flags = static_cast<std::uint16_t>(NET_IFF_UP | NET_IFF_LOOPBACK | NET_IFF_MULTICAST);
    lo.mtu = 16384;
    lo.metric = 16384;
    records.push_back(lo);
    std::uint32_t written = 0;
    for (const auto& record : records) {
        if (interfaceId != -1 && record.interfaceId != static_cast<std::uint32_t>(interfaceId)) continue;
        if (written >= capacity) break;
        if (!GuestCopyOut_nid_no_patch(interfaces + written, &record, sizeof(record))) return fail(NET_EFAULT);
        ++written;
    }
    return static_cast<int>(written);
}

int APS5_VABI sceNetGetIfListEx(std::int32_t interfaceId, NetInterfaceInfo* interfaces, std::uint32_t capacity, std::uint32_t flags) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetGetIfListOnce(std::int32_t interfaceId, NetInterfaceStatistics* statistics, std::uint32_t count) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (interfaceId == -1 || statistics == nullptr || count != 1) return fail(NET_EINVAL);
    NotImplemented_nid_no_patch(__func__);
}

const char* APS5_VABI sceNetGetIfName(std::uint32_t index) {
    if (index >= NET_INTERFACE_NAMES.size()) {
        set_errno(NET_EINVAL);
        return "";
    }
    return NET_INTERFACE_NAMES[index];
}

int APS5_VABI sceNetGetIfnameNumList(std::uint32_t* interfaceIds, std::int32_t capacity, std::uint32_t flags) {
    if (!g_net_inited) return fail(NET_ENOTINIT);
    if (interfaceIds == nullptr || capacity <= 0 || flags > 1) return fail(NET_EINVAL);
    const bool withLoopback = (flags & 1) != 0;
    const std::uint32_t last = withLoopback ? 9 : 8;
    std::int32_t count = 0;
    std::array<std::uint32_t, 10> localIds{};
    const auto add = [&](std::uint32_t interfaceId) {
        if (count < capacity && HostInterfaceIndex(interfaceId)) localIds[count++] = interfaceId;
    };
    if (withLoopback) {
        add(1);
        add(0);
    }
    for (std::uint32_t interfaceId = withLoopback ? 2 : 1; interfaceId <= last; ++interfaceId) add(interfaceId);
    const int savedErrno = errno;
    const bool copied = count == 0 || GuestCopyOut_nid_no_patch(interfaceIds, localIds.data(), count * sizeof(std::uint32_t));
    errno = savedErrno;
    if (!copied) return fail(NET_EFAULT);
    return count;
}

int APS5_VABI sceNetGetNameToIndex(std::uint32_t interfaceId) {
    if (interfaceId == 0xffffffffu) return fail(NET_EINVAL);
    const auto index = HostInterfaceIndex(interfaceId);
    if (!index) return fail(NET_ENODATA);
    return static_cast<int>(*index);
}

int APS5_VABI sceNetGetRandom(std::uint32_t* output) {
    if (!g_net_inited) return fail(NET_ENOTINIT);
    if (output == nullptr) return fail(NET_EINVAL);
    const int savedErrno = errno;
    std::uint32_t value{};
    {
        static std::mutex mutex;
        static std::random_device device;
        const std::lock_guard<std::mutex> lock(mutex);
        value = static_cast<std::uint32_t>(device());
    }
    const bool copied = GuestCopyOut_nid_no_patch(output, &value, sizeof(value));
    errno = savedErrno;
    if (!copied) return fail(NET_EFAULT);
    return 0;
}

int APS5_VABI sceNetGetRouteInfo(std::int32_t family, NetRouteInfo* routes, std::int32_t capacity, std::uint8_t flags) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if ((family != NET_AF_INET && family != NET_AF_INET6) || ((flags & 1) != 0 && (routes == nullptr || capacity != 1))) return fail(NET_EINVAL);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetGetsockoptEx(int socketId, int level, int option, void* value, std::uint32_t* valueSize) {
    return sceNetGetsockopt(socketId, level, option, value, valueSize);
}

void APS5_VABI sceNetGetSystemTime(std::uint64_t* output) {
    if (output == nullptr) return;
    const std::uint64_t time = sceKernelGetProcessTime();
    GuestCopyOut_nid_no_patch(output, &time, sizeof(time));
}

int APS5_VABI sceNetGetSystemMemInfo(NetSystemMemoryInfo* info, std::uint32_t flags) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetInitParam(const NetInitializeParameter* parameter) {
    std::lock_guard lk(g_mutex);
    if (g_net_init_param_set) return fail(NET_EBUSY);
    if (parameter == nullptr) return fail(NET_EINVAL);
    std::array<std::uint8_t, 32> buffer{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(buffer.data(), parameter, buffer.size());
    errno = savedErrno;
    if (!copied) return fail(NET_EFAULT);
    const int synced = create_net_syncs();
    if (synced < 0) return synced;
    g_net_init_param = buffer;
    g_net_init_param_set = true;
    g_net_inited = true;
    return 0;
}

int APS5_VABI sceNetInetPtonEx(int af, const char* src, void* dst, int) {
    if (af != NET_AF_INET) {
        return sceNetInetPton(af, src, dst);
    }
    if (src == nullptr) {
        return fail(NET_EINVAL);
    }
    std::uint32_t address = 0;
    const ParseIpv4Result parsed = parse_ipv4_parts(src, address);
    if (parsed == ParseIpv4Result::Fault) {
        return fail(NET_EFAULT);
    }
    if (parsed == ParseIpv4Result::Invalid) {
        return 0;
    }
    if (dst == nullptr) {
        return 1;
    }
    const std::array<unsigned char, 4> bytes{static_cast<unsigned char>(address >> 24), static_cast<unsigned char>(address >> 16),
                                             static_cast<unsigned char>(address >> 8), static_cast<unsigned char>(address)};
    return GuestCopyOut_nid_no_patch(dst, bytes.data(), bytes.size()) ? 1 : fail(NET_EFAULT);
}

int APS5_VABI sceNetIoctl(int socketId, std::uint32_t command, void* argument) {
    constexpr std::uint32_t nonblockingRequest = 0x8004667e;
    constexpr std::uint32_t readableRequest = 0x4004667f;
    constexpr std::uint32_t requestIn = 0x80000000u;
    constexpr std::uint32_t requestOut = 0x40000000u;
    constexpr std::uint32_t requestVoid = 0x20000000u;
    constexpr std::array<std::uint32_t, 3> socketRequests{0x40047307u, 0x80047308u, 0x40047309u};
    std::shared_ptr<NativeSocketHandle> native;
    int family = 0;
    {
        std::lock_guard lk(g_mutex);
        const auto it = g_socks.find(socketId);
        if (it != g_socks.end()) {
            native = it->second.native;
            family = it->second.family;
        }
    }
    if (!native) {
        if (!GuestSocketIsOpen_nid_no_patch(socketId)) return fail(NET_EBADF);
        return ioctl_nid_postfix(socketId, command, argument) == 0 ? 0 : fail(*__error_nid_postfix());
    }
    if (command != nonblockingRequest && command != readableRequest) {
        const std::uint32_t length = (command >> 16) & 0x1fff;
        if ((command & (requestIn | requestOut | requestVoid)) == 0 || ((command & (requestIn | requestOut)) != 0 && length == 0) ||
            ((command & requestVoid) != 0 && length != 0 && length != sizeof(int)))
            return fail(NET_ENOTTY);
        if ((command & requestIn) != 0 && (command & requestVoid) == 0) {
            std::vector<unsigned char> input(length);
            if (!GuestCopyIn_nid_no_patch(input.data(), argument, length)) return fail(NET_EFAULT);
        }
        const char group = static_cast<char>((command >> 8) & 0xff);
        const std::uint32_t number = command & 0xff;
        if (group == 'i' || group == 'r' || group == 'f' || std::find(socketRequests.begin(), socketRequests.end(), command) != socketRequests.end())
            return fail(NET_ENOTTY);
        if (family == NET_AF_INET) return fail(NET_EADDRNOTAVAIL);
        if (family != NET_AF_INET6 || (group == 'u' && number >= 106 && number <= 109)) return fail(NET_ENOTTY);
        return fail(NET_EOPNOTSUPP);
    }
    if (!argument) return fail(NET_EFAULT);
    if (command == nonblockingRequest) {
        int enable = 0;
        if (!GuestCopyIn_nid_no_patch(&enable, argument, sizeof(enable))) return fail(NET_EFAULT);
        const int enabled = enable != 0;
        return sceNetSetsockopt(socketId, NET_SOL_SOCKET, NET_SO_NBIO, &enabled, sizeof(enabled));
    }
#ifdef _WIN32
    u_long available = 0;
    if (ioctlsocket(native->value, FIONREAD, &available) != 0) return fail(native_error());
#elif defined(__APPLE__)
    int available = 0;
    socklen_t size = sizeof(available);
    const int queried = native->stream ? ::ioctl(native->value, FIONREAD, &available)
                                    : ::getsockopt(native->value, SOL_SOCKET, SO_NREAD, &available, &size);
    if (queried != 0) return fail(native_error());
#else
    int available = 0;
    if (::ioctl(native->value, FIONREAD, &available) != 0) return fail(native_error());
#endif
    const int readable = static_cast<int>(available);
    if (!GuestCopyOut_nid_no_patch(argument, &readable, sizeof(readable))) return fail(NET_EFAULT);
    return 0;
}

void* APS5_VABI sceNetMemoryAllocate(std::int32_t size, int flags) {
    constexpr int zeroFill = 2;
    constexpr std::size_t blockAlignment = 64;
    if (size <= 0) return nullptr;
    void* memory = nullptr;
    try {
        memory = GuestHeap::GuestHeapAlign_nid_postfix(blockAlignment, static_cast<std::size_t>(size));
    } catch (const std::bad_alloc&) {
        return nullptr;
    } catch (const std::length_error&) {
        return nullptr;
    }
    if ((flags & zeroFill) != 0) std::memset(memory, 0, static_cast<std::size_t>(size));
    return memory;
}

void APS5_VABI sceNetMemoryFree(void* memory) {
    constexpr int freedFill = 0xdd;
    GuestHeap::GuestHeapFillAndFree_nid_no_patch(memory, freedFill);
}

int APS5_VABI sceNetSetDnsInfoToKernel(const NetDnsInfo* info, std::uint32_t flags) {
    return sceNetSetDnsInfo(info, flags);
}

int APS5_VABI sceNetSetsockoptEx(int socketId, int level, int option, const void* value, std::uint32_t valueSize) {
    return sceNetSetsockopt(socketId, level, option, value, valueSize);
}

int APS5_VABI sceNetSocketInternal(const char* name, int domain, int type, int protocol) {
    return sceNetSocket(name, domain, type, protocol);
}

int APS5_VABI sceNetSyncCreate(NetSyncObject* sync, std::uint32_t signals, const char* name) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (!sync) return fail(NET_EINVAL);
    const int savedErrno = errno;
    int result = 0;
    bool writable = false;
    {
        const GuestArena::HostWrite write(sync, sizeof(*sync));
        writable = write.Open() && GuestWritable_nid_no_patch(sync, sizeof(*sync));
        if (writable) result = create_sync(sync, signals, name);
    }
    errno = savedErrno;
    if (!writable) {
        return fail(NET_EFAULT);
    }
    return result < 0 ? fail_with_status(result) : result;
}

int APS5_VABI sceNetSyncDestroy(NetSyncObject* sync) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (!sync) return fail(NET_EINVAL);
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite write(sync, sizeof(*sync));
        writable = write.Open() && GuestWritable_nid_no_patch(sync, sizeof(*sync));
        if (writable) destroy_sync(sync);
    }
    errno = savedErrno;
    if (!writable) {
        return fail(NET_EFAULT);
    }
    return 0;
}

NetSyncObject* APS5_VABI sceNetSyncGet(std::uint32_t index) {
    return index < g_net_syncs.size() ? &g_net_syncs[index] : nullptr;
}

int APS5_VABI sceNetSyncSignal(NetSyncObject* sync, std::uint32_t signals) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (!sync) return fail(NET_EINVAL);
    const int savedErrno = errno;
    const GuestArena::HostWrite syncWrite(sync, sizeof(*sync));
    const bool writable = syncWrite.Open() && GuestWritable_nid_no_patch(sync, sizeof(*sync));
    errno = savedErrno;
    if (!writable) return fail(NET_EFAULT);
    auto* mutex = SyncField<PthreadMutex>(sync, offsetof(NetSyncObject, mutex));
    auto* condition = SyncField<PthreadCond>(sync, offsetof(NetSyncObject, condition));
    int result = scePthreadMutexLock(mutex);
    if (result >= 0) {
        std::uint32_t current = 0;
        if (!ReadSyncSignals(sync, current) || !WriteSyncSignals(sync, current | signals)) {
            scePthreadMutexUnlock(mutex);
            return fail(NET_EFAULT);
        }
        result = scePthreadCondSignal(condition);
        if (result >= 0) result = scePthreadMutexUnlock(mutex);
    }
    return result < 0 ? fail_with_status(result) : result;
}

int APS5_VABI sceNetSyncWait(NetSyncObject* sync, std::uint32_t* timeout) {
    if (!sync) return fail(NET_EINVAL);
    std::uint32_t localTimeout = 0;
    const int savedErrno = errno;
    const GuestArena::HostWrite syncWrite(sync, sizeof(*sync));
    const GuestArena::HostWrite timeoutWrite(timeout, timeout ? sizeof(*timeout) : 0);
    const bool syncWritable = syncWrite.Open() && GuestWritable_nid_no_patch(sync, sizeof(*sync));
    const bool timeoutValid = timeout == nullptr || (timeoutWrite.Open() &&
                                                     GuestCopyIn_nid_no_patch(&localTimeout, timeout, sizeof(localTimeout)) &&
                                                     GuestWritable_nid_no_patch(timeout, sizeof(*timeout)));
    errno = savedErrno;
    if (!syncWritable || !timeoutValid) return fail(NET_EFAULT);
    auto* mutex = SyncField<PthreadMutex>(sync, offsetof(NetSyncObject, mutex));
    auto* condition = SyncField<PthreadCond>(sync, offsetof(NetSyncObject, condition));
    if (scePthreadMutexLock(mutex) < 0) return 0;
    std::uint32_t current = 0;
    for (;;) {
        if (!ReadSyncSignals(sync, current)) {
            scePthreadMutexUnlock(mutex);
            return fail(NET_EFAULT);
        }
        if (current != 0) break;
        const int waited = timeout == nullptr ? scePthreadCondWait(condition, mutex)
                                              : scePthreadCondTimedwait(condition, mutex, localTimeout);
        if (waited == 0) continue;
        if (waited == NET_KERNEL_ERROR_TIMEDOUT) {
            const std::uint32_t expired = 0xFFFFFFFFu;
            const int savedExpiredErrno = errno;
            GuestCopyOut_nid_no_patch(timeout, &expired, sizeof(expired));
            errno = savedExpiredErrno;
        }
        scePthreadMutexUnlock(mutex);
        return 0;
    }
    const bool cleared = WriteSyncSignals(sync, 0u);
    scePthreadMutexUnlock(mutex);
    if (!cleared) return fail(NET_EFAULT);
    return static_cast<int>(current);
}

int APS5_VABI sceNetSysctl(const int* name, std::uint32_t nameLength, void* oldValue, std::size_t* oldSize, const void* newValue, std::size_t newSize) {
    if (sysctl_nid_postfix(name, nameLength, oldValue, oldSize, newValue, newSize) == 0) return 0;
    return fail(*__error_nid_postfix());
}

int APS5_VABI sceNetThreadCreate(Pthread* thread, const NetThreadParameter* parameter, const char* name) {
    if (!parameter) return fail(NET_EINVAL);
    if (thread && !GuestWritable_nid_no_patch(thread, sizeof(*thread))) return fail(NET_EFAULT);
    constexpr int DetachDetached = 1;
    PthreadAttr attribute = nullptr;
    int result = thread ? 0 : scePthreadAttrInit(&attribute);
    if (result == 0 && !thread) result = scePthreadAttrSetdetachstate(&attribute, DetachDetached);
    Pthread created = nullptr;
    if (result == 0) result = scePthreadCreate(&created, thread ? nullptr : &attribute, RunNetThread, const_cast<NetThreadParameter*>(parameter), name != nullptr ? name : "");
    if (attribute) scePthreadAttrDestroy(&attribute);
    if (result != 0) return result;
    if (thread && !GuestCopyOut_nid_no_patch(thread, &created, sizeof(created))) return fail(NET_EFAULT);
    return 0;
}

void APS5_VABI sceNetThreadExit() {
    scePthreadExit(nullptr);
}

int APS5_VABI sceNetThreadJoin(void* thread) {
    return scePthreadJoin(static_cast<Pthread>(thread), nullptr);
}

int APS5_VABI sceNetUsleep(int microseconds) {
    if (!g_net_inited) return fail(NET_ENOTINIT);
    if (microseconds < 0) {
        std::fprintf(stdout, "[LIBNET] usleep %d\n", microseconds);
        std::fflush(stdout);
        return fail(NET_EINVAL);
    }
    const int result = sceKernelUsleep_nid_postfix(static_cast<KernelUseconds>(microseconds));
    if (result < 0) set_errno((result & 0xFF00) == 0x100 ? result & 0xFF : 205);
    return result;
}

int APS5_VABI sceNetShowIfconfigForBuffer(char* buffer, std::int32_t bufferSize, std::int32_t poolId) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (buffer != nullptr && bufferSize < NET_SHOW_BUFFER_SIZE) return fail(NET_EINVAL);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetShowRouteForBuffer(char* buffer, std::int32_t bufferSize, std::int32_t poolId) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (buffer != nullptr && bufferSize < NET_SHOW_BUFFER_SIZE) return fail(NET_EINVAL);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetShowNetstatForBuffer(char* buffer, std::int32_t bufferSize, std::int32_t poolId) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (buffer != nullptr && bufferSize < NET_SHOW_BUFFER_SIZE) return fail(NET_EINVAL);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetShowNetstatEx(std::uint32_t flags) {
    return (flags & 0x10000) != 0 ? fail(NET_EINVAL) : 0;
}

int APS5_VABI sceNetShowNetstatExForBuffer(char* buffer, std::int32_t bufferSize, std::int32_t poolId, std::uint32_t flags) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if ((flags & 0x10000) != 0 || (buffer != nullptr && bufferSize < NET_SHOW_BUFFER_SIZE)) return fail(NET_EINVAL);
    NotImplemented_nid_no_patch(__func__);
}

const char* APS5_VABI sceNetInetNtopWithScopeId(std::int32_t family, const void* address, char* text, std::uint32_t size, std::uint32_t scopeId) {
    if (address == nullptr || text == nullptr) {
        set_errno(NET_ENOSPC);
        return nullptr;
    }
    if (family != NET_AF_INET6) {
        set_errno(NET_EAFNOSUPPORT);
        return nullptr;
    }
    std::array<char, 64> unscoped{};
    if (sceNetInetNtop(family, address, unscoped.data(), static_cast<std::uint32_t>(unscoped.size())) == nullptr) return nullptr;
    std::string scoped(unscoped.data());
    if (scopeId != 0) {
        const auto interfaceId = InterfaceIdOfHostIndex(scopeId);
        if (!interfaceId) throw std::runtime_error("sceNetInetNtopWithScopeId: scope " + std::to_string(scopeId) + " matches no interface, and the module's answer for it is not known");
        scoped += '%';
        scoped += NET_INTERFACE_NAMES[*interfaceId];
    }
    if (scoped.size() >= size) {
        set_errno(NET_ENOSPC);
        return nullptr;
    }
    if (!GuestCopyOut_nid_no_patch(text, scoped.c_str(), scoped.size() + 1)) {
        set_errno(NET_EFAULT);
        return nullptr;
    }
    return text;
}

int APS5_VABI sceNetInetPtonWithScopeId(std::int32_t family, const char* text, void* address, std::uint32_t* scopeId) {
    if (family != NET_AF_INET6) return fail(NET_EAFNOSUPPORT);
    if (text == nullptr) return fail(NET_EINVAL);

    std::string copiedText;
    for (auto current = reinterpret_cast<std::uintptr_t>(text);; ++current) {
        char byte = 0;
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&byte, reinterpret_cast<const void*>(current), sizeof(byte));
        errno = savedErrno;
        if (!copied) return fail(NET_EFAULT);
        if (byte == '\0') break;
        copiedText.push_back(byte);
        if (current == UINTPTR_MAX) return fail(NET_EFAULT);
    }

    const char* percent = scopeId != nullptr ? std::strchr(copiedText.c_str(), '%') : nullptr;
    std::uint32_t zone = 0;
    if (percent != nullptr) {
        const auto interfaceId = InterfaceIdOfName(percent + 1);
        if (!interfaceId) return 0;
        const auto index = HostInterfaceIndex(*interfaceId);
        if (!index) return 0;
        zone = *index;
    }
    const std::string unscoped = percent != nullptr ? std::string(copiedText.c_str(), percent) : copiedText;
    std::array<unsigned char, 16> parsed{};
    const int converted = sceNetInetPton(family, unscoped.c_str(), parsed.data());
    if (converted != 1) return converted;
    if (address == nullptr) GuestFault_nid_no_patch(__func__);
    if (!GuestCopyOut_nid_no_patch(address, parsed.data(), parsed.size()) ||
        (scopeId != nullptr && !GuestCopyOut_nid_no_patch(scopeId, &zone, sizeof(zone)))) return fail(NET_EFAULT);
    return 1;
}

int APS5_VABI sceNetGetDns6Info(NetDns6Info* info, std::uint32_t flags) {
    if (!g_net_inited) return fail(NET_ENOTINIT);
    if (flags != 0 || !info) return fail(NET_EINVAL);
    NetDns6Info output{};
    {
        std::lock_guard lock(g_dnsLock);
        output = g_dns6Override;
    }
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(info, &output, sizeof(output));
    errno = savedErrno;
    if (!copied) return fail(NET_EFAULT);
    if (IsZeroAddress(output.primaryAddress)) return 0;
    return IsZeroAddress(output.secondaryAddress) ? 1 : 2;
}

int APS5_VABI sceNetSetDns6InfoToKernel(const NetDns6Info* info, std::uint32_t flags) {
    return sceNetSetDns6Info(info, flags);
}

int APS5_VABI sceNetShowRoute6ForBuffer(char* buffer, std::int32_t bufferSize, std::int32_t poolId) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (buffer != nullptr && bufferSize < NET_SHOW_BUFFER_SIZE) return fail(NET_EINVAL);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetConfigGetIfFlags(std::uint32_t interfaceId, std::uint32_t* flags) {
    if (flags == nullptr) return NET_CONFIG_ERROR_INVALID_ADDRESS;
    if (interfaceId >= 10) return -1;
    if (interfaceId != NET_IF_LO0) throw std::runtime_error("sceNetConfigGetIfFlags: interface " + std::to_string(interfaceId) + " is not implemented");
    const std::uint32_t result = g_lo0_flags.load(std::memory_order_relaxed);
    return GuestCopyOut_nid_no_patch(flags, &result, sizeof(result)) ? 0 : NET_CONFIG_ERROR_INVALID_ADDRESS;
}

int APS5_VABI sceNetConfigSetIfFlags(std::uint32_t interfaceId, std::uint32_t flags) {
    if (interfaceId != NET_IF_LO0 || (flags & ~NET_IFF_UP) != 0) NotImplemented_nid_no_patch(__func__);
    g_lo0_flags.fetch_or(flags, std::memory_order_relaxed);
    return 0;
}

int APS5_VABI sceNetConfigUnsetIfFlags(std::uint32_t interfaceId, std::uint32_t flags) {
    if (interfaceId != NET_IF_LO0 || (flags & ~NET_IFF_UP) != 0) NotImplemented_nid_no_patch(__func__);
    g_lo0_flags.fetch_and(~flags, std::memory_order_relaxed);
    return 0;
}

int APS5_VABI sceNetConfigDelIfaddr(int interfaceId) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigDownInterface(int interfaceId) {
    if (interfaceId != static_cast<int>(NET_IF_LO0)) NotImplemented_nid_no_patch(__func__);
    g_lo0_flags.fetch_and(~NET_IFF_UP, std::memory_order_relaxed);
    return 0;
}

int APS5_VABI sceNetConfigSetDefaultRoute(const std::uint32_t* gateway) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigSetDefaultRouteDev(const std::uint32_t* gateway) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigSetIfaddr(int interfaceId, const std::uint32_t* address, const std::uint32_t* broadcastAddress, const std::uint32_t* netmask) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigSetIfLinkLocalAddr6(std::uint32_t interfaceId) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigUpInterface(int interfaceId) {
    if (interfaceId != static_cast<int>(NET_IF_LO0)) NotImplemented_nid_no_patch(__func__);
    g_lo0_flags.fetch_or(NET_IFF_UP, std::memory_order_relaxed);
    return 0;
}

int APS5_VABI sceNetConfigUpInterfaceWithFlags(std::uint32_t interfaceId, std::uint32_t flags) {
    if (interfaceId != NET_IF_LO0 || (flags & ~NET_IFF_UP) != 0) NotImplemented_nid_no_patch(__func__);
    g_lo0_flags.fetch_or(NET_IFF_UP | flags, std::memory_order_relaxed);
    return 0;
}

int APS5_VABI sceNetConfigCleanUpAllInterfaces(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigFlushRoute(std::uint32_t interfaceId) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigFlushRoute6(std::uint32_t interfaceId) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigAddIfaddr(int interfaceId, const std::uint32_t* address, const std::uint32_t* broadcastAddress, const std::uint32_t* netmask) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigGetIfaddr(std::int32_t interfaceId, NetIpv4InterfaceAddress* addresses, std::int32_t capacity) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigSetIfmtu(std::uint32_t interfaceId, int mtu) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigAddArp(const NetEtherAddr* etherAddress, const std::uint32_t* address) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigAddArpWithInterface(int interfaceId, const NetEtherAddr* etherAddress, const std::uint32_t* address) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigAddMRoute(const std::uint32_t* address) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigAddRoute(const std::uint32_t* destination, const std::uint32_t* gateway, const std::uint32_t* netmask, int hostRoute) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigAddRouteWithInterface(int interfaceId, const std::uint32_t* destination, const std::uint32_t* gateway, const std::uint32_t* netmask, int hostRoute) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigDelArp(const NetEtherAddr* etherAddress, const std::uint32_t* address) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigDelArpWithInterface(int interfaceId, const NetEtherAddr* etherAddress, const std::uint32_t* address) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigDelDefaultRoute(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigDelDefaultRouteDev(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigDelMRoute(const std::uint32_t* address) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigDelRoute(const std::uint32_t* destination, const std::uint32_t* gateway, const std::uint32_t* netmask) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigGetDefaultRoute(std::uint32_t* gateway) {
    if (!g_net_inited) return fail(NET_ENOTINIT);
    std::uint32_t found = 0;
    if (!NetCtlHostIpv4Gateway_nid_no_patch(&found)) return NET_CONFIG_ERROR_NO_ROUTE;
    if (gateway == nullptr) GuestFault_nid_no_patch(__func__);
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(gateway, &found, sizeof(found));
    errno = savedErrno;
    if (!copied) return fail(NET_EFAULT);
    return 1;
}

int APS5_VABI sceNetDhcpGetAutoipInfo(std::int32_t interfaceId, NetAutoIpInfo* parameter) {
    return NET_ERROR_DAEMON_NOT_STARTED;
}

int APS5_VABI sceNetDhcpGetInfo(std::int32_t interfaceId, NetDhcpInfo* parameter) {
    return NET_ERROR_DAEMON_NOT_STARTED;
}

int APS5_VABI sceNetDhcpGetInfoEx(std::int32_t interfaceId, std::int32_t type, NetDhcpOptionInfo* info, std::uint32_t size) {
    return NET_ERROR_DAEMON_NOT_STARTED;
}

int APS5_VABI sceNetDhcpStart(std::uint32_t interfaceId, NetAddressCallback callback, void* userArg, std::int32_t threadParameter1, std::int32_t threadParameter2, NetDhcpStartParameter* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetDhcpStop(int interfaceId) {
    return NET_ERROR_DAEMON_NOT_STARTED;
}

int APS5_VABI sceNetConfigAddIfaddr6(int interfaceId, const NetIpv6Address* address, std::uint8_t prefixLength) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigDelIfaddr6(int interfaceId, const NetIpv6Address* address) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigDelDefaultRoute6(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigSetIfaddr6(int interfaceId, const NetIpv6Address* address, std::uint8_t prefixLength) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigSetIfaddr6WithFlags(int interfaceId, const NetIpv6Address* address, std::uint8_t prefixLength, std::uint32_t flags) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigSetDefaultRoute6(int interfaceId, const NetIpv6Address* gateway) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigGetIfaddr6(int interfaceId, NetIpv6InterfaceAddress* addresses, std::uint32_t count) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigGetDefaultRoute6(NetIpv6Address* gateway) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigDelRoute6(const NetIpv6Address* destination, std::uint8_t prefixLength) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigAddRoute6(const NetIpv6Address* destination, const NetIpv6Address* gateway, std::uint8_t prefixLength) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetAddrConfig6Start(std::uint32_t interfaceId, NetAddressCallback callback, void* userArg, std::int32_t threadParameter1, std::int32_t threadParameter2, const NetAddress6StartParameter* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetAddrConfig6Stop(int interfaceId) {
    return NET_ERROR_DAEMON_NOT_STARTED;
}

int APS5_VABI sceNetAddrConfig6GetInfo(std::int32_t interfaceId, NetAddress6Info* parameter) {
    return NET_ERROR_DAEMON_NOT_STARTED;
}

int APS5_VABI sceNetInfoDumpStart(std::int32_t threadParameter1, std::int32_t threadParameter2, const NetInfoDumpParameter* parameter) {
    if (parameter == nullptr) return -1;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetInfoDumpStop(void) {
    return NET_ERROR_DAEMON_NOT_STARTED;
}

int APS5_VABI sceNetDhcpdStart(std::uint32_t interfaceId, NetAddressCallback callback, void* userArg, std::int32_t threadParameter1, std::int32_t threadParameter2, const NetDhcpdStartParameter* parameter) {
    if (interfaceId > 5 || ((0x32u >> interfaceId) & 1) == 0 || parameter == nullptr) return NET_ERROR_DAEMON_INVALID;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetDhcpdStop(int interfaceId) {
    return NET_ERROR_DAEMON_NOT_STARTED;
}

int APS5_VABI sceNetDuplicateIpStart(std::int32_t interfaceId, NetAddressCallback callback, void* userArg, std::int32_t threadParameter1, std::int32_t threadParameter2) {
    if (interfaceId != 3 || threadParameter1 <= 0) return NET_ERROR_DUPLICATE_IP_INVALID;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetDuplicateIpStop(int interfaceId) {
    return interfaceId != 3 ? NET_ERROR_DUPLICATE_IP_INVALID : NET_ERROR_DUPLICATE_IP_NOT_STARTED;
}

int APS5_VABI sceNetConfigWlanAdhocClearWakeOnWlan(std::uint32_t interfaceId) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanAdhocCreate(std::int32_t interfaceId, NetWlanAdhocParameter* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanAdhocGetWakeOnWlanInfo(std::int32_t interfaceId, NetWlanWakeInfo* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanAdhocJoin(std::int32_t interfaceId, NetWlanAdhocParameter* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanAdhocLeave(int interfaceId) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanAdhocPspEmuClearWakeOnWlan(std::uint32_t interfaceId) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanAdhocPspEmuGetWakeOnWlanInfo(std::int32_t interfaceId, NetWlanPspWakeInfo* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanAdhocPspEmuSetWakeOnWlan(std::int32_t interfaceId, NetWlanPspWakeParameter* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanAdhocScanJoin(std::int32_t interfaceId, const NetWlanAdhocScanParameter* parameter, void* buffer, std::size_t bufferSize, NetWlanJoinResult** result) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanAdhocSetExtInfoElement(std::int32_t interfaceId, NetWlanInformationElement* parameter, std::int32_t size) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanAdhocSetWakeOnWlan(std::int32_t interfaceId, NetWlanWakeParameter* parameter, std::size_t size) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanApStart(std::int32_t interfaceId, NetWlanApParameter* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanApStop(int interfaceId) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanBackgroundScanQuery(std::int32_t interfaceId, void* buffer, std::int32_t size, NetWlanScanResult** results, std::size_t* count) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanBackgroundScanStart(std::int32_t interfaceId, NetWlanScanParameter* parameter, std::uint32_t size) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanBackgroundScanStop(int interfaceId) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanDiagGetDeviceInfo(std::int32_t interfaceId, NetWlanDeviceInfo* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanDiagSetAntenna(std::int32_t interfaceId, NetWlanAntennaParameter* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanDiagSetTxFixedRate(std::int32_t interfaceId, NetWlanRateParameter* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanGetDeviceConfig(std::int32_t interfaceId, NetWlanDeviceConfiguration* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanInfraGetRssiInfo(std::int32_t interfaceId, NetWlanRssiInfo* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanInfraLeave(int interfaceId) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanInfraScanJoin(std::int32_t interfaceId, const NetWlanInfraScanParameter* parameter, void* buffer, std::size_t bufferSize, NetWlanJoinResult** result) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanScan(std::int32_t interfaceId, const NetWlanScanParameter* parameter, std::size_t parameterSize, void* buffer, std::size_t bufferSize, NetWlanScanResult** results, std::size_t* count) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigWlanSetDeviceConfig(std::int32_t interfaceId, NetWlanDeviceConfiguration* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigEtherGetLinkMode(std::uint32_t interfaceId, int* mode) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigEtherPostPlugInOutEvent(std::uint32_t interfaceId) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigEtherSetLinkMode(std::uint32_t interfaceId, int mode) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetPppoeStart(std::uint32_t interfaceId, std::int32_t pppoeInterfaceId, NetAddressCallback callback, void* userArg, std::int32_t threadParameter1, std::int32_t threadParameter2, const NetPppoeStartParameter* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetPppoeStop(void) {
    return NET_ERROR_PPPOE_NOT_STARTED;
}

int APS5_VABI sceNetBandwidthControlSetDefaultParam(const NetBandwidthParameter* parameter, std::uint32_t flags) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (parameter == nullptr || flags != 0) return fail(NET_EINVAL);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetBandwidthControlGetDefaultParam(NetBandwidthParameter* parameter, std::uint32_t flags) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (parameter == nullptr || flags != 0) return fail(NET_EINVAL);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetBandwidthControlGetDataTraffic(std::int32_t interfaceId, NetDataTraffic* traffic, std::uint32_t flags) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (interfaceId != -1 || traffic == nullptr || flags != 0) return fail(NET_EINVAL);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetConfigSetDefaultScope(std::uint32_t interfaceId, const char* interfaceName, std::int32_t scopeId) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigRoutingStart(std::uint32_t firstInterfaceId, std::uint32_t secondInterfaceId, const NetRoutingAddressParameter* addressParameter, NetRoutingServerParameter* serverParameter, const NetRoutingRuleParameter* ruleParameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigRoutingStop(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigRoutingShowRoutingConfig(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetConfigRoutingShowtCtlVar(const char* name) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetGetStatisticsInfoInternal(NetStatisticsInfoInternal* info) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (info == nullptr) return fail(NET_EINVAL);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetDumpAbort(std::int32_t dumpId, std::uint32_t flags) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetDumpCreate(const char* name, std::int32_t bufferSize, std::uint32_t flags) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (name == nullptr) return fail(NET_EINVAL);
    std::string guestName;
    if (const int error = CopyGuestString_nid_no_patch(name, 32, guestName)) return fail(error);
    if (bufferSize < 0x800 || flags > 4 || flags == 3) return fail(NET_EINVAL);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetDumpSetFilterParam(std::int32_t socket, const NetDumpFilterParameter* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNetDumpDestroy(std::int32_t dumpId) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetDumpRead(std::int32_t dumpId, void* buffer, std::int32_t bufferSize, std::uint32_t* flags) {
    if (!net_initialized()) return fail(NET_ENOTINIT);
    if (buffer == nullptr || bufferSize < 0) return fail(NET_EINVAL);
    std::uint32_t requested = 0;
    if (flags != nullptr && !GuestCopyIn_nid_no_patch(&requested, flags, sizeof(requested))) return fail(NET_EFAULT);
    if ((requested & ~0x20u) != 0) return fail(NET_EINVAL);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNetEmulationDebugSettingsSet(const NetEmulationParameter* parameter, std::uint32_t flags) {
    (void)parameter;
    (void)flags;
    return fail(NET_EOPNOTSUPP);
}

int APS5_VABI sceNetEmulationDebugSettingsGet(NetEmulationParameter* parameter, std::uint32_t flags) {
    (void)parameter;
    (void)flags;
    return fail(NET_EOPNOTSUPP);
}

int APS5_VABI sceNetEmulationSet(const NetEmulationParameter*, std::uint32_t) {
    return fail(NET_EOPNOTSUPP);
}

int APS5_VABI sceNetEmulationGet(NetEmulationParameter*, std::uint32_t) {
    return fail(NET_EOPNOTSUPP);
}

}
