#ifdef __APPLE__
#define _DARWIN_UNLIMITED_SELECT
#endif
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#include <iphlpapi.h>
#include <fcntl.h>
#include <io.h>
#include "prx/libc/include/WindowsDescriptor.hpp"
#else
#include <sys/socket.h>
#include <sys/ioctl.h>
#ifdef __linux__
#include <linux/sockios.h>
#endif
#include <sys/stat.h>
#include <fcntl.h>
#include <time.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/select.h>
#include <unistd.h>
#include <cerrno>
#ifdef __linux__
#include <sys/uio.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <netinet/tcp_fsm.h>
#include <cstddef>
#endif
#endif
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/PreciseWait.hpp"
#ifdef _WIN32
#include "prx/libc/include/Shutdown.hpp"
#endif
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libkernel/Socket/include/SocketError.hpp"
#include "prx/libkernel/Socket/include/SocketOptions.hpp"
#include "prx/libkernel/Socket/include/SocketRuntime.hpp"
#include "prx/libkernel/File/include/ArchivedFile.hpp"
#include "prx/libkernel/File/include/DescriptorControl.hpp"
#include "prx/libkernel/File/include/DirectoryDescriptor.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "prx/libkernel/Equeue/include/EdgeWatch.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/Pthread/include/Cancel.hpp"
#include "prx/libkernel/System/include/FaultSignals.hpp"
#include "prx/libkernel/File/include/RandomDevice.hpp"
#include "prx/libkernel/Semaphore/include/Ksem.hpp"
#include "prx/libkernel/File/include/SharedMemory.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include "prx/libkernel/Socket/include/SocketPoll.hpp"
#include "prx/libkernel/Socket/include/SocketBorrow.hpp"
#include "prx/libkernel/Socket/include/PendingConnect.hpp"
#include "prx/libkernel/Socket/include/SocketConnect.hpp"
#include "prx/libkernel/Socket/include/SocketDiscard.hpp"
#include "prx/libkernel/Socket/include/SubmittedRecords.hpp"
#include "prx/libkernel/Socket/include/WindowsPoll.hpp"
#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstring>
#include <new>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <optional>
#include <cstdarg>
#include <cstddef>
#include <deque>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef __APPLE__
#include <sys/event.h>
#include <sys/param.h>
#endif

namespace {
#ifdef _WIN32
using NativeSocket = SOCKET;
constexpr auto Invalid = INVALID_SOCKET;
#else
using NativeSocket = int;
constexpr auto Invalid = -1;
#endif
int Fail(int error) { *__error_nid_postfix() = error; return -1; }
constexpr int GuestSocketDescriptorLimit = 1024;
constexpr int SocketCloseCheckMilliseconds = 10;
constexpr int GuestPeek = 0x2;
constexpr int GuestWaitAll = 0x40;
constexpr int GuestDontWait = 0x80;
constexpr int GuestNoSignal = 0x20000;
constexpr int GuestSendFlags = GuestNoSignal | GuestDontWait;
constexpr int GuestReceiveFlags = GuestPeek | GuestWaitAll | GuestDontWait;
constexpr int GuestKeptStatusFlags = 0x8 | 0x40 | 0x80 | 0x200 | 0x10000;
constexpr int GuestPosixSharedMemoryFlag = 0x100;
int NativeSendFlags(int flags) {
#ifdef _WIN32
    static_cast<void>(flags);
    return 0;
#else
    return (flags & GuestNoSignal ? MSG_NOSIGNAL : 0) | (flags & GuestDontWait ? MSG_DONTWAIT : 0);
#endif
}
int NativeReceiveFlags(int flags, int type) {
    const int waitAll = type == 1 && (flags & GuestWaitAll) != 0 ? MSG_WAITALL : 0;
#ifdef _WIN32
    return (flags & GuestPeek ? MSG_PEEK : 0) | waitAll;
#else
    return (flags & GuestPeek ? MSG_PEEK : 0) | (flags & GuestDontWait ? MSG_DONTWAIT : 0) | waitAll;
#endif
}
int NativeError() {
#ifdef _WIN32
    return GuestSockets::GuestErrorFromHost(WSAGetLastError());
#else
    return GuestSockets::GuestErrorFromHost(errno);
#endif
}
int ConnectError() {
#ifdef _WIN32
    if (WSAGetLastError() == WSAEWOULDBLOCK) return 36;
#endif
    return NativeError();
}
int SendError(int type) {
#ifdef _WIN32
    const int error = WSAGetLastError();
    if (type == 2 && error == WSAENOTCONN) return 39;
    if (type == 1 && (error == WSAECONNABORTED || error == WSAECONNRESET)) return 32;
#else
    if (type == 1 && (errno == ECONNRESET || errno == ECONNABORTED)) return 32;
#endif
    return NativeError();
}
#ifdef _WIN32
using PassedGroups = std::vector<std::vector<int>>;
struct Passage {
    std::uint64_t at = 0;
    PassedGroups groups;
};
constexpr int DrainIdleMilliseconds = 1000;
#endif
#ifdef _WIN32
struct SocketReadWait;
#endif
struct Socket : KernelSocketPoll::NativeOwner {
    NativeSocket value;
    int family;
    int type;
    std::mutex modeMutex;
    GuestSockets::SocketOptionState options;
    int statusFlags = 0;
    bool receiveShut = false;
    bool sendShut = false;
    bool listenerShut = false;
    bool localAddressCleared = false;
    bool connectStarted = false;
    bool passedOn = false;
#if defined(_WIN32) || defined(__APPLE__)
    std::mutex acceptMutex;
#endif
#ifdef _WIN32
    SocketReadWait* readWaits = nullptr;
    bool connecting = false;
    int connectFailure = 0;
    std::mutex sendOrder;
    std::atomic<bool> peerClosing{false};
    std::mutex passageMutex;
    std::deque<Passage> passages;
    std::uint64_t sentUnits = 0;
    std::uint64_t receivedUnits = 0;
    mutable std::mutex receiveOrder;
    mutable ArrivalCount arrivals;
    mutable std::atomic<std::uint64_t> unsizedReceives{0};
    mutable std::atomic<std::uint64_t> refusedSends{0};
#endif
#ifdef __linux__
    bool connectPending = false;
    int connectsInHost = 0;
    int connectFailure = 0;
    std::mutex peekMutex;
#endif
    std::uint32_t inode = 0;
    std::weak_ptr<Socket> peer;
    bool externalPeer = false;
    bool pairCreated = false;
    std::optional<GuestSockets::LocalCredentials> peerCredentials;
    bool connectWait = false;
    Socket(NativeSocket value, int family, int type) : value(value), family(family), type(type) {}
    ~Socket() {
        if (value == Invalid) return;
#ifdef _WIN32
        if (pairCreated && type == 1) DiscardUnread();
        else if (type == 1 && !externalPeer) GuestSockets::DiscardUnreadStream(value);
        closesocket(value);
#else
        ::close(value);
#endif
    }
#ifdef _WIN32
    void DiscardUnread() {
        const auto sender = peer.lock();
        if (!sender || LibcExitStarted_nid_no_patch()) return;
        std::array<char, 4096> discarded;
        WSAPOLLFD unread{};
        unread.fd = value;
        unread.events = POLLRDNORM;
        sender->peerClosing = true;
        std::unique_lock order(sender->sendOrder, std::try_to_lock);
        auto lastReceived = std::chrono::steady_clock::now();
        while (!order) {
            if (WSAPoll(&unread, 1, 1) > 0) {
                if (::recv(value, discarded.data(), static_cast<int>(discarded.size()), 0) <= 0) return;
                lastReceived = std::chrono::steady_clock::now();
            } else if (std::chrono::steady_clock::now() - lastReceived > std::chrono::milliseconds(DrainIdleMilliseconds)) {
                return;
            }
            static_cast<void>(order.try_lock());
        }
        ::shutdown(sender->value, SD_SEND);
        while (WSAPoll(&unread, 1, DrainIdleMilliseconds) > 0 && ::recv(value, discarded.data(), static_cast<int>(discarded.size()), 0) > 0) {}
    }
#endif
};
#ifdef _WIN32
struct SocketReadWait {
    Socket& socket;
    void (*wake)(void*) noexcept;
    void* argument;
    SocketReadWait* next = nullptr;
    SocketReadWait(Socket& socket, void (*wake)(void*) noexcept, void* argument)
        : socket(socket), wake(wake), argument(argument) {
        std::lock_guard lock(socket.modeMutex);
        next = socket.readWaits;
        socket.readWaits = this;
        if (socket.receiveShut) wake(argument);
    }
    ~SocketReadWait() {
        std::lock_guard lock(socket.modeMutex);
        auto** entry = &socket.readWaits;
        while (*entry != this) entry = &(*entry)->next;
        *entry = next;
    }
    SocketReadWait(const SocketReadWait&) = delete;
    SocketReadWait& operator=(const SocketReadWait&) = delete;
};
#endif
using ReadWaitObserver = void (*)(std::size_t) noexcept;
std::atomic<ReadWaitObserver> readWaitObserverForTest{nullptr};
void ObserveReadWait(std::size_t progress = 0) noexcept {
    if (const auto observer = readWaitObserverForTest.load()) observer(progress);
}
#ifdef _WIN32
bool StreamIdle(const Socket& socket) {
    WSAPOLLFD entry{};
    entry.fd = socket.value;
    entry.events = POLLRDNORM;
    sockaddr_storage peer{};
    socklen_t size = sizeof(peer);
    return WSAPoll(&entry, 1, 0) == 0 && ::getpeername(socket.value, reinterpret_cast<sockaddr*>(&peer), &size) == 0;
}
template <typename TReceive>
auto ReceiveInOrder(const Socket& socket, TReceive receive) {
    if (socket.type != 1) return receive();
    const std::lock_guard order(socket.receiveOrder);
    if (!StreamIdle(socket)) return receive();
    WSASetLastError(WSAEWOULDBLOCK);
    return decltype(receive()){-1};
}
#endif
template <typename TReceive>
auto CountReceive(const Socket& socket, int flags, TReceive receive) {
#ifdef _WIN32
    if ((flags & GuestPeek) != 0) return receive();
    ArrivalCount::Transfer transfer(socket.arrivals);
    const auto result = ReceiveInOrder(socket, receive);
    EdgeWatch::RunRaceHook();
    if (result > 0) transfer.Took(static_cast<std::uint64_t>(result));
    else if (socket.type != 1 && (result == 0 || WSAGetLastError() == WSAEMSGSIZE)) socket.unsizedReceives.fetch_add(1);
    return result;
#else
    static_cast<void>(socket);
    static_cast<void>(flags);
    return receive();
#endif
}
int RefuseSend(const Socket& socket) {
#ifdef _WIN32
    socket.refusedSends.fetch_add(1);
#else
    static_cast<void>(socket);
#endif
    return 35;
}
int ReceiveError(const Socket& socket) {
#ifdef _WIN32
    if (socket.type == 2 && (socket.family == 2 || socket.family == 28) && WSAGetLastError() == WSAECONNRESET) return 61;
#else
    static_cast<void>(socket);
#endif
    return NativeError();
}
#ifdef _WIN32
bool ReportUnreachable(const Socket& socket, BOOL report) {
    DWORD returned = 0;
    return WSAIoctl(socket.value, SIO_UDP_CONNRESET, &report, sizeof(report), nullptr, 0, &returned, nullptr, nullptr) == 0;
}
#endif
struct Waker {
    NativeSocket value = Invalid;
    std::shared_ptr<GuestSockets::WakerState> state = std::make_shared<GuestSockets::WakerState>();
    Waker() {
#ifdef _WIN32
        static const int startup = [] { WSADATA data{}; return WSAStartup(MAKEWORD(2, 2), &data); }();
        if (startup) throw std::runtime_error("equeue waker: WSAStartup failed, error " + std::to_string(startup));
#endif
        value = ::socket(AF_INET, SOCK_DGRAM, 0);
        if (value != Invalid) state->descriptor = static_cast<std::uintptr_t>(value);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t size = sizeof(address);
#ifdef _WIN32
        u_long nonblocking = 1;
        const bool configured = value != Invalid && ioctlsocket(value, FIONBIO, &nonblocking) == 0;
#else
        const bool configured = value != Invalid && ::fcntl(value, F_SETFL, ::fcntl(value, F_GETFL) | O_NONBLOCK) == 0;
#endif
        if (!configured || bind(value, reinterpret_cast<sockaddr*>(&address), size) != 0 ||
            getsockname(value, reinterpret_cast<sockaddr*>(&address), &size) != 0 ||
            connect(value, reinterpret_cast<sockaddr*>(&address), size) != 0) {
            const int error = NativeError();
            Close();
            throw std::runtime_error("equeue waker: loopback socket setup failed, guest errno " + std::to_string(error));
        }
    }
    ~Waker() { Close(); }
    void Close() {
#ifndef _WIN32
        TimedWait::DeliveryDeferral deferral;
#endif
        std::lock_guard lock(state->mutex);
        state->active = false;
        state->descriptor = ~std::uintptr_t{0};
        if (value == Invalid) return;
#ifdef _WIN32
        closesocket(value);
#else
        ::close(value);
#endif
        value = Invalid;
    }
};
Waker& ThreadWaker() {
    struct WakerTag {};
    return HostThreadLocal<Waker, WakerTag>();
}
void DrainWaker(NativeSocket waker) {
    char drained[16];
    while (recv(waker, drained, sizeof(drained), 0) > 0) {}
}
std::mutex socketsMutex;
std::map<int, std::shared_ptr<Socket>> sockets;
std::set<int> closeOnExecDescriptors;
std::mutex releasingMutex;
std::bitset<GuestSocketDescriptorLimit> releasingNumbers;
#ifdef _WIN32
int ReserveNumber(NativeSocket) {
    const HANDLE placeholder = ::CreateFileW(L"NUL", 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (placeholder == INVALID_HANDLE_VALUE)
        throw std::runtime_error("socket: opening the NUL descriptor placeholder failed, error " + std::to_string(::GetLastError()));
    const int number = ::_open_osfhandle(reinterpret_cast<std::intptr_t>(placeholder), _O_RDONLY);
    if (number < 0) {
        ::CloseHandle(placeholder);
        return Fail(24);
    }
    if (number >= GuestSocketDescriptorLimit) {
        ::_close(number);
        return Fail(24);
    }
    return number;
}
int CopyNumber(int number, int minimum = 0) {
    if (minimum >= GuestSocketDescriptorLimit) return Fail(24);
    std::vector<int> below;
    int copy = -1;
    int error = 0;
    try {
        while ((copy = ::_dup(number)) >= 0 && copy < minimum) below.push_back(copy);
        if (copy < 0) error = errno == EMFILE ? 24 : 9;
    } catch (const std::bad_alloc&) {
        if (copy >= 0) ::_close(copy);
        copy = -1;
        error = 12;
    }
    for (const int temporary : below) ::_close(temporary);
    if (copy < 0) return Fail(error);
    if (copy >= GuestSocketDescriptorLimit) {
        ::_close(copy);
        return Fail(24);
    }
    return copy;
}
int CopyNumberTo(int number, int target) {
    if (target >= GuestSocketDescriptorLimit) return Fail(24);
    return ::_dup2(number, target) != 0 ? Fail(errno == EMFILE ? 24 : 9) : 0;
}
void ReleaseNumber(int number) {
    ::_close(number);
}
#else
int ReserveNumber(NativeSocket native) {
    const int number = ::fcntl(native, F_DUPFD_CLOEXEC, 0);
    if (number < 0) return Fail(NativeError());
    if (number >= GuestSocketDescriptorLimit) {
        ::close(number);
        return Fail(24);
    }
    return number;
}
int CopyNumber(int number, int minimum = 0) {
    if (minimum >= GuestSocketDescriptorLimit) return Fail(24);
    const int copy = ::fcntl(number, F_DUPFD_CLOEXEC, minimum);
    if (copy < 0) return Fail(NativeError());
    if (copy >= GuestSocketDescriptorLimit) {
        ::close(copy);
        return Fail(24);
    }
    return copy;
}
int CopyNumberTo(int number, int target) {
    if (target >= GuestSocketDescriptorLimit) return Fail(24);
    return ::dup2(number, target) < 0 ? Fail(NativeError()) : 0;
}
void ReleaseNumber(int number) {
    ::close(number);
}
#endif
void MarkReleasing(int number) {
    if (number < 0 || number >= GuestSocketDescriptorLimit) return;
    std::lock_guard lock(releasingMutex);
    releasingNumbers.set(static_cast<std::size_t>(number));
}
void ReleaseMarkedNumber(int number) {
    std::lock_guard lock(releasingMutex);
    ReleaseNumber(number);
    if (number >= 0 && number < GuestSocketDescriptorLimit) releasingNumbers.reset(static_cast<std::size_t>(number));
}
int Install(std::shared_ptr<Socket> socket) {
    std::lock_guard lock(socketsMutex);
    const int number = ReserveNumber(socket->value);
    if (number < 0) return -1;
    try {
        sockets.insert_or_assign(number, std::move(socket));
    } catch (const std::bad_alloc&) {
        ReleaseNumber(number);
        return Fail(12);
    }
    return number;
}
std::atomic<const KernelSocketPoll::Forwards*> socketForwards{nullptr};
std::atomic<void (*)(int)> g_connectStartForTests{nullptr};
std::atomic<void (*)(int)> g_closingForTests{nullptr};
std::atomic<void (*)()> g_waitEnteredForTests{nullptr};
std::atomic<void (*)()> g_pollRecordScanForTests{nullptr};
std::atomic<void (*)()> g_pollRecordScanBlockedForTests{nullptr};
std::atomic<void (*)()> g_receiveHeldForTests{nullptr};
struct Forwarded {
    const KernelSocketPoll::Forwards* forwards = nullptr;
    int family = 0;
};
Forwarded ForwardsFor(int descriptor) {
    const auto* forwards = GuestSockets::IsOpen(descriptor) ? nullptr : socketForwards.load(std::memory_order_acquire);
    const int family = forwards == nullptr ? 0 : forwards->family(descriptor);
    return family == 0 ? Forwarded{} : Forwarded{forwards, family};
}
std::int64_t ForwardedReceiveFrom(const KernelSocketPoll::Forwards& forwards, int descriptor, void* buffer,
    std::uint64_t length, int flags, void* address, std::uint32_t* addressLength, int* error) {
    const ThreadCancel::NativeIo operation;
    return forwards.recvfrom(descriptor, buffer, length, flags, address, addressLength, error);
}
std::shared_ptr<Socket> Borrow(int descriptor) {
    {
        std::lock_guard lock(socketsMutex);
        const auto found = sockets.find(descriptor);
        if (found != sockets.end()) return found->second;
    }
    std::shared_ptr<void> owner;
    std::uintptr_t native = 0;
    if (!KernelFindSocketNative_nid_no_patch(descriptor, &owner, &native)) return nullptr;
    int type = 0;
    socklen_t length = sizeof(type);
    if (::getsockopt(static_cast<NativeSocket>(native), SOL_SOCKET, SO_TYPE, reinterpret_cast<char*>(&type), &length) != 0)
        throw std::runtime_error("kevent: reading the type of socket " + std::to_string(descriptor) + " failed, guest errno " + std::to_string(NativeError()));
    const unsigned shut = static_cast<const KernelSocketPoll::NativeOwner*>(owner.get())->shutdownFlags.load();
    auto borrowed = std::make_unique<Socket>(Invalid, ForwardsFor(descriptor).family, type);
    std::shared_ptr<Socket> socket(borrowed.release(), [owner](Socket* view) {
        view->value = Invalid;
        delete view;
    });
    socket->value = static_cast<NativeSocket>(native);
    socket->receiveShut = (shut & KernelSocketPoll::ReceiveShut) != 0;
    socket->sendShut = (shut & KernelSocketPoll::SendShut) != 0;
    return socket;
}
std::shared_ptr<Socket> Lookup(int descriptor) {
    std::lock_guard lock(socketsMutex);
    const auto found = sockets.find(descriptor);
    if (found != sockets.end()) return found->second;
    Fail(descriptor >= 0 && DescriptorIsOpen_nid_no_patch(descriptor) ? 38 : 9);
    return {};
}
int AddressLengthError(const void* input, std::uint32_t length) {
    if (length > 255) return 63;
    if (length < 2) return 22;
    return input ? 0 : 14;
}
bool Address(int family, const void* input, std::uint32_t length, sockaddr_storage& native, socklen_t& size) {
    if (const int error = AddressLengthError(input, length)) { Fail(error); return false; }
    const auto* bytes = static_cast<const unsigned char*>(input);
    const bool wrongLength = (family == 2 && length != 16) || (family == 28 && length != 28);
    if (wrongLength) { Fail(22); return false; }
    if (family == 2 && bytes[1] != 2) { Fail(47); return false; }
    if (family == 2) {
        auto& v4 = reinterpret_cast<sockaddr_in&>(native);
        v4.sin_family = AF_INET;
        std::memcpy(&v4.sin_port, bytes + 2, 2);
        std::memcpy(&v4.sin_addr, bytes + 4, 4);
        size = sizeof(v4);
        return true;
    }
    if (family == 28 && bytes[1] == 28) {
        auto& v6 = reinterpret_cast<sockaddr_in6&>(native);
        v6.sin6_family = AF_INET6;
        std::memcpy(&v6.sin6_port, bytes + 2, 2);
        std::memcpy(&v6.sin6_flowinfo, bytes + 4, 4);
        std::memcpy(&v6.sin6_addr, bytes + 8, 16);
        std::memcpy(&v6.sin6_scope_id, bytes + 24, 4);
        size = sizeof(v6);
        return true;
    }
    Fail(47);
    return false;
}
int LongMappedDualStack(const Socket& socket, const void* address, std::uint32_t length) {
    if (socket.family != 28 || socket.type != 2 || address == nullptr || length <= 28 || length > 255) return 0;
    const auto* bytes = static_cast<const unsigned char*>(address);
    constexpr unsigned char mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
    if (bytes[1] != 28 || std::memcmp(bytes + 8, mapped, sizeof(mapped)) != 0) return 0;
    int ipv6Only = 0;
    socklen_t size = sizeof(ipv6Only);
    if (::getsockopt(socket.value, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<char*>(&ipv6Only), &size)) return Fail(NativeError());
    return ipv6Only ? 0 : 1;
}
std::uint16_t& PortOf(sockaddr_storage& address) {
    return address.ss_family == AF_INET ? reinterpret_cast<sockaddr_in&>(address).sin_port : reinterpret_cast<sockaddr_in6&>(address).sin6_port;
}
bool Listening(const Socket& socket) {
    bool listening = false;
    return GuestSockets::NativeListening(static_cast<std::uintptr_t>(socket.value), listening) && listening;
}
bool PeerConnected(const Socket& socket) {
    sockaddr_storage peer{};
    socklen_t size = sizeof(peer);
    return ::getpeername(socket.value, reinterpret_cast<sockaddr*>(&peer), &size) == 0;
}
bool Multicast(const sockaddr_storage& address) {
    if (address.ss_family == AF_INET) return (reinterpret_cast<const unsigned char*>(&reinterpret_cast<const sockaddr_in&>(address).sin_addr)[0] & 0xf0) == 0xe0;
    return address.ss_family == AF_INET6 && reinterpret_cast<const unsigned char*>(&reinterpret_cast<const sockaddr_in6&>(address).sin6_addr)[0] == 0xff;
}
bool ConnectedDatagramDestination(const Socket& socket, const sockaddr_storage& destination) {
    if (socket.type != 2 || (socket.family != 2 && socket.family != 28)) return false;
    if (destination.ss_family == AF_INET6 && reinterpret_cast<const sockaddr_in6&>(destination).sin6_port == 0) return false;
    return PeerConnected(socket);
}
constexpr std::int64_t NotAnswered = -2;
bool UnknownScope(const sockaddr_in6& address) {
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
std::int64_t ZeroPortSend(const Socket& socket, const sockaddr_storage& destination, std::uint64_t length) {
    if (socket.type == 2 && socket.family == 28 && destination.ss_family == AF_INET6) {
        const auto& remote = reinterpret_cast<const sockaddr_in6&>(destination);
        if (remote.sin6_port != 0) return NotAnswered;
        if (UnknownScope(remote)) return Fail(6);
        int ipv6Only = 0;
        socklen_t size = sizeof(ipv6Only);
        if (IN6_IS_ADDR_V4MAPPED(&remote.sin6_addr)
            && (::getsockopt(socket.value, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<char*>(&ipv6Only), &size) || !ipv6Only)) return NotAnswered;
        return Fail(49);
    }
    if (socket.type != 2 || socket.family != 2 || destination.ss_family != AF_INET) return NotAnswered;
    const auto& remote = reinterpret_cast<const sockaddr_in&>(destination);
    if (remote.sin_port != 0) return NotAnswered;
    sockaddr_storage peer{};
    socklen_t peerSize = sizeof(peer);
    if (::getpeername(socket.value, reinterpret_cast<sockaddr*>(&peer), &peerSize) == 0) return NotAnswered;
    sockaddr_in local{};
    socklen_t localSize = sizeof(local);
    const bool bound = ::getsockname(socket.value, reinterpret_cast<sockaddr*>(&local), &localSize) == 0
        && local.sin_port != 0 && local.sin_addr.s_addr != htonl(INADDR_ANY);
    if (bound && remote.sin_addr.s_addr != htonl(INADDR_ANY) && remote.sin_addr.s_addr != htonl(INADDR_BROADCAST)) return static_cast<std::int64_t>(length);
    return Fail(49);
}
int LocalAddress(Socket& socket, sockaddr_storage& address, socklen_t& size) {
    std::unique_lock lock(socket.modeMutex, std::defer_lock);
    if (socket.type == 2) lock.lock();
    if (::getsockname(socket.value, reinterpret_cast<sockaddr*>(&address), &size)) return -1;
    if (socket.type == 2 && socket.localAddressCleared) {
        if (address.ss_family == AF_INET) reinterpret_cast<sockaddr_in&>(address).sin_addr = {};
        else if (address.ss_family == AF_INET6) {
            auto& v6 = reinterpret_cast<sockaddr_in6&>(address);
            v6.sin6_addr = {};
            v6.sin6_scope_id = 0;
        }
    }
    return 0;
}
int Disconnect(Socket& socket) {
    std::lock_guard lock(socket.modeMutex);
    sockaddr_storage peer{};
    socklen_t peerSize = sizeof(peer);
    if (::getpeername(socket.value, reinterpret_cast<sockaddr*>(&peer), &peerSize) != 0) return 0;
    sockaddr_storage local{};
    socklen_t localSize = sizeof(local);
    if (::getsockname(socket.value, reinterpret_cast<sockaddr*>(&local), &localSize) != 0) return Fail(NativeError());
#ifdef _WIN32
    sockaddr_storage unspecified{};
    unspecified.ss_family = local.ss_family;
    if (!ReportUnreachable(socket, FALSE)) return Fail(NativeError());
    if (::connect(socket.value, reinterpret_cast<sockaddr*>(&unspecified), localSize) != 0) {
        const int error = NativeError();
        ReportUnreachable(socket, TRUE);
        return Fail(error);
    }
#elif defined(__APPLE__)
    sockaddr unspecified{};
    unspecified.sa_family = AF_UNSPEC;
    if (::connect(socket.value, &unspecified, sizeof(unspecified)) != 0) {
        const int error = NativeError();
        peerSize = sizeof(peer);
        if (::getpeername(socket.value, reinterpret_cast<sockaddr*>(&peer), &peerSize) == 0 || errno != ENOTCONN) return Fail(error);
    }
#else
    sockaddr unspecified{};
    unspecified.sa_family = AF_UNSPEC;
    if (::connect(socket.value, &unspecified, sizeof(unspecified)) != 0) {
        const int error = NativeError();
        peerSize = sizeof(peer);
        if (::getpeername(socket.value, reinterpret_cast<sockaddr*>(&peer), &peerSize) == 0 || errno != ENOTCONN) return Fail(error);
    }
#endif
    sockaddr_storage current{};
    socklen_t currentSize = sizeof(current);
    if (::getsockname(socket.value, reinterpret_cast<sockaddr*>(&current), &currentSize) != 0) return Fail(NativeError());
    if (PortOf(current) != 0) {
        socket.localAddressCleared = true;
        return 0;
    }
    sockaddr_storage wildcard{};
    wildcard.ss_family = local.ss_family;
    PortOf(wildcard) = PortOf(local);
    if (::bind(socket.value, reinterpret_cast<sockaddr*>(&wildcard), localSize) != 0) return Fail(NativeError());
    socket.localAddressCleared = true;
    return 0;
}
#ifdef __APPLE__
bool DroppedTcpConnection(const Socket& socket) {
    if (socket.type != 1 || (socket.family != 2 && socket.family != 28)) return false;
    const int saved = errno;
    tcp_connection_info info{};
    socklen_t size = sizeof(info);
    const bool dropped = ::getsockopt(socket.value, IPPROTO_TCP, TCP_CONNECTION_INFO, &info, &size) == 0
        && size >= offsetof(tcp_connection_info, tcpi_state) + sizeof(info.tcpi_state)
        && info.tcpi_state == TCPS_CLOSED;
    errno = saved;
    return dropped;
}
#endif
#if defined(_WIN32) || defined(__APPLE__)
void LoopbackForUnspecifiedInet(sockaddr_storage& native) {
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
bool ZeroPortConnect(Socket& socket, const void* address, std::uint32_t length) {
    if (!address || (socket.type != 1 && socket.type != 2) || (socket.family != 2 && socket.family != 28)) return false;
    const auto* bytes = static_cast<const unsigned char*>(address);
    if (length < (socket.family == 2 ? 16u : 28u) || bytes[1] != socket.family || (bytes[2] | bytes[3]) != 0) return false;
    if (socket.type == 2) {
        if (Disconnect(socket) != 0) return true;
    } else {
        sockaddr_storage peer{};
        socklen_t peerSize = sizeof(peer);
        if (::getpeername(socket.value, reinterpret_cast<sockaddr*>(&peer), &peerSize) == 0) return false;
    }
    Fail(49);
    return true;
}
bool GuestReadable(const void* pointer, std::uint64_t length) {
    if (length == 0) return true;
    constexpr std::uint64_t page = 4096;
    const auto* bytes = static_cast<const unsigned char*>(pointer);
    unsigned char value;
    for (std::uint64_t done = 0; done < length; done += page)
        if (!GuestCopyIn_nid_no_patch(&value, bytes + done, 1)) return false;
    return GuestCopyIn_nid_no_patch(&value, bytes + (length - 1), 1);
}
int ReceiveNative(Socket& socket, void* buffer, int length, int flags, sockaddr* address, socklen_t* addressLength, bool* eof = nullptr);

#ifdef _WIN32
constexpr DWORD ReadableProtection = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
constexpr DWORD WritableProtection = PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
std::uint64_t GuestPrefix(const void* pointer, std::uint64_t length, DWORD allowed) {
    const auto start = reinterpret_cast<std::uintptr_t>(pointer);
    std::uint64_t covered = 0;
    while (covered < length) {
        const auto address = start + covered;
        MEMORY_BASIC_INFORMATION memory{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(address), &memory, sizeof(memory)) != sizeof(memory)) break;
        if (memory.State != MEM_COMMIT || (memory.Protect & PAGE_GUARD) != 0 || (memory.Protect & allowed) == 0) break;
        covered += reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize - address;
    }
    return std::min(covered, length);
}
bool SourceFaults(const void* pointer, std::uint64_t length) {
    if (length == 0) return false;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(pointer, static_cast<std::size_t>(length));
    return GuestPrefix(pointer, length, ReadableProtection) != length;
}
bool PendingFits(Socket& socket, void* buffer, std::uint64_t usable, int flags, int& error) {
    error = 0;
    if (socket.type == 2) {
        sockaddr_storage ignored{};
        socklen_t ignoredSize = sizeof(ignored);
        const auto peeked = ReceiveNative(socket, static_cast<char*>(buffer), static_cast<int>(usable),
            (flags & ~GuestWaitAll) | GuestPeek, reinterpret_cast<sockaddr*>(&ignored), &ignoredSize);
        if (peeked >= 0) return true;
        if (WSAGetLastError() == WSAEMSGSIZE) return false;
        error = ReceiveError(socket);
        if (error == 61 && (flags & GuestPeek) == 0) error = 0;
        return true;
    }
    char probe[1];
    sockaddr_storage ignored{};
    socklen_t ignoredSize = sizeof(ignored);
    const auto first = ReceiveNative(socket, probe, sizeof(probe), (flags & ~GuestWaitAll) | GuestPeek,
        reinterpret_cast<sockaddr*>(&ignored), &ignoredSize);
    if (first < 0) {
        error = NativeError();
        return true;
    }
    if (first == 0) return true;
    unsigned long pending = 0;
    if (ioctlsocket(socket.value, FIONREAD, &pending) != 0) {
        error = NativeError();
        return true;
    }
    return pending <= usable;
}
void DropDatagram(Socket& socket, int flags) {
    if (socket.type != 2 || (flags & GuestPeek) != 0) return;
    char probe[1];
    sockaddr_storage ignored{};
    socklen_t ignoredSize = sizeof(ignored);
    CountReceive(socket, flags, [&] {
        return ReceiveNative(socket, probe, sizeof(probe), flags, reinterpret_cast<sockaddr*>(&ignored), &ignoredSize);
    });
}
#else
bool SourceFaults(const void* pointer, std::uint64_t length) {
    return !GuestReadable(pointer, length);
}
#endif
#ifdef __APPLE__
void DropFaultedDatagram(const Socket& socket, int flags) {
    if (socket.type != 2 || (flags & GuestPeek) != 0) return;
    char probe[1];
    ::recv(socket.value, probe, sizeof(probe), MSG_DONTWAIT);
}
#endif
bool ReportAddress(void* address, std::uint32_t* addressLength, const void* name, std::uint32_t size) {
    return (address == nullptr || GuestCopyOut_nid_no_patch(address, name, size)) && GuestCopyOut_nid_no_patch(addressLength, &size, sizeof(size));
}
void GuestAddress(const sockaddr_storage& native, void* output, std::uint32_t* length) {
    unsigned char bytes[28]{};
    bytes[0] = native.ss_family == AF_INET ? 16 : 28;
    bytes[1] = native.ss_family == AF_INET ? 2 : 28;
    if (native.ss_family == AF_INET) {
        const auto& v4 = reinterpret_cast<const sockaddr_in&>(native);
        std::memcpy(bytes + 2, &v4.sin_port, 2);
        std::memcpy(bytes + 4, &v4.sin_addr, 4);
    } else {
        const auto& v6 = reinterpret_cast<const sockaddr_in6&>(native);
        std::memcpy(bytes + 2, &v6.sin6_port, 2);
        std::memcpy(bytes + 4, &v6.sin6_flowinfo, 4);
        std::memcpy(bytes + 8, &v6.sin6_addr, 16);
        std::memcpy(bytes + 24, &v6.sin6_scope_id, 4);
    }
    const auto copied = std::min<std::uint32_t>(*length, bytes[0]);
    std::memcpy(output, bytes, copied);
    *length = copied;
}
}

#ifdef _WIN32
namespace {
void ReleaseSequencedEnd(std::shared_ptr<Socket> released);
void DisposePassages(const std::shared_ptr<Socket>& released);
}
#endif

int GuestSockets::Close(int descriptor) {
    const GuestDescriptorAccess descriptorLock(descriptor, GuestDescriptorAccess::Mode::Close);
    std::shared_ptr<Socket> released;
    {
        std::lock_guard lock(socketsMutex);
        const auto found = sockets.find(descriptor);
        if (found == sockets.end()) return Fail(9);
        released = std::move(found->second);
        sockets.erase(found);
        closeOnExecDescriptors.erase(descriptor);
        MarkReleasing(descriptor);
    }
    if (const auto hook = g_closingForTests.load()) hook(descriptor);
    EqueueDescriptorClosed(descriptor);
    ReleaseMarkedNumber(descriptor);
#ifdef _WIN32
    DisposePassages(released);
    ReleaseSequencedEnd(std::move(released));
#endif
    return 0;
}

bool GuestSockets::Releasing(int descriptor) {
    if (descriptor < 0 || descriptor >= GuestSocketDescriptorLimit) return false;
    std::lock_guard lock(releasingMutex);
    return releasingNumbers.test(static_cast<std::size_t>(descriptor));
}

void GuestSockets::Forget(int descriptor) {
    std::shared_ptr<Socket> released;
    {
        std::lock_guard lock(socketsMutex);
        const auto found = sockets.find(descriptor);
        if (found == sockets.end()) return;
        released = std::move(found->second);
        sockets.erase(found);
        closeOnExecDescriptors.erase(descriptor);
    }
    EqueueDescriptorClosed(descriptor);
#ifdef _WIN32
    DisposePassages(released);
    ReleaseSequencedEnd(std::move(released));
#endif
}

GuestSockets::WakerState* GuestSockets::CurrentWaker() {
    return ThreadWaker().state.get();
}

bool GuestSockets::Wake(const std::weak_ptr<WakerState>& waker) {
#ifndef _WIN32
    struct DeliverAfterUnlock {
        ~DeliverAfterUnlock() { TimedWait::DeliverDeferred(); }
    } deliverAfterUnlock;
    TimedWait::DeliveryDeferral deferral;
#endif
    const auto state = waker.lock();
    if (!state) return false;
    std::lock_guard lock(state->mutex);
    if (!state->active) return false;
    const char signal = 0;
    if (send(static_cast<NativeSocket>(state->descriptor), &signal, 1, 0) < 0 && NativeError() != 35)
        throw std::runtime_error("equeue waker: send failed, guest errno " + std::to_string(NativeError()));
    return true;
}

bool GuestSockets::WaitAny(const std::vector<Interest>& interests, std::uint64_t deadlineNanos) {
    const NativeSocket waker = ThreadWaker().value;
    std::vector<std::shared_ptr<Socket>> held;
#ifdef _WIN32
    std::vector<WSAPOLLFD> entries;
    constexpr SHORT ReadMask = POLLRDNORM;
    constexpr SHORT WriteMask = POLLWRNORM;
    std::vector<Interest> unheld;
    bool pipes = false;
#else
    std::vector<pollfd> entries;
    constexpr short ReadMask = POLLIN;
    constexpr short WriteMask = POLLOUT;
#endif
    {
        std::lock_guard lock(socketsMutex);
        for (const auto& interest : interests) {
            const auto found = sockets.find(interest.descriptor);
            if (found == sockets.end()) {
#ifdef _WIN32
                unheld.push_back(interest);
#else
                entries.push_back({interest.descriptor, interest.write ? WriteMask : ReadMask, 0});
#endif
                continue;
            }
            held.push_back(found->second);
            entries.push_back({found->second->value, interest.write ? WriteMask : ReadMask, 0});
        }
    }
#ifdef _WIN32
    for (const auto& interest : unheld) {
        if (auto socket = Borrow(interest.descriptor)) {
            entries.push_back({socket->value, interest.write ? WriteMask : ReadMask, 0});
            held.push_back(std::move(socket));
        } else {
            pipes = true;
        }
    }
#endif
    entries.push_back({waker, ReadMask, 0});
    std::uint64_t remaining = 0;
    if (deadlineNanos != 0) {
        const std::uint64_t now = TimedWait::NowNanos();
        if (now >= deadlineNanos) return true;
        remaining = deadlineNanos - now;
    }
    if (const auto hook = g_waitEnteredForTests.load()) hook();
#ifdef _WIN32
    INT timeout = pipes ? 1 : SocketCloseCheckMilliseconds;
    if (deadlineNanos != 0) {
        if (remaining < 1000000) return false;
        timeout = static_cast<INT>(std::min<std::uint64_t>(remaining / 1000000, timeout));
    }
    if (GuestSockets::PollWithRefusals(entries.data(), entries.size(), timeout) == SOCKET_ERROR)
        throw std::runtime_error("equeue wait: WSAPoll failed, guest errno " + std::to_string(NativeError()));
    TimedWait::ReapDeliveryDrain();
#elif defined(__APPLE__)
    const int timeout = deadlineNanos != 0 ? static_cast<int>(std::min<std::uint64_t>((remaining + 999999) / 1000000, INT_MAX)) : -1;
    if (::poll(entries.data(), entries.size(), timeout) < 0 && errno != EINTR)
        throw std::runtime_error("equeue wait: poll failed, guest errno " + std::to_string(NativeError()));
#else
    timespec timeout{static_cast<time_t>(remaining / 1000000000), static_cast<long>(remaining % 1000000000)};
    if (::ppoll(entries.data(), entries.size(), deadlineNanos != 0 ? &timeout : nullptr, nullptr) < 0 && errno != EINTR)
        throw std::runtime_error("equeue wait: ppoll failed, guest errno " + std::to_string(NativeError()));
#endif
    DrainWaker(waker);
    return true;
}

std::intptr_t GuestSockets::NativeDescriptor(int descriptor) {
    const auto socket = Borrow(descriptor);
    return socket ? static_cast<std::intptr_t>(socket->value) : -1;
}

bool GuestSockets::IsSocket(int descriptor) {
    return static_cast<bool>(Borrow(descriptor));
}

bool GuestSockets::IsOpen(int descriptor) {
    std::lock_guard lock(socketsMutex);
    return sockets.contains(descriptor);
}
int GuestSockets::Family(int descriptor) {
    const auto socket = Borrow(descriptor);
    return socket ? socket->family : -1;
}
int GuestSockets::Type(int descriptor) {
    const auto socket = Borrow(descriptor);
    return socket ? socket->type : -1;
}
bool GuestSockets::Listening(int descriptor) {
    const auto socket = Borrow(descriptor);
    return socket && Listening(*socket);
}
bool GuestSockets::Sendable(int descriptor) {
    const auto socket = Borrow(descriptor);
    return socket && (socket->type == 2 || PeerConnected(*socket));
}

bool GuestSockets::Transfers(int descriptor) {
    return IsOpen(descriptor) || ForwardsFor(descriptor).forwards != nullptr;
}

extern "C" bool GuestSocketIsOpen_nid_no_patch(int descriptor) {
    return GuestSockets::IsOpen(descriptor);
}

extern "C" int KernelReserveSocketNumber_nid_no_patch(std::uintptr_t native) {
    const int number = ReserveNumber(static_cast<NativeSocket>(native));
    if (number < 0) return -*__error_nid_postfix();
    File::RememberDescriptor(number, 0);
    return number;
}

extern "C" void KernelReleaseSocketNumber_nid_no_patch(int number) {
    const GuestDescriptorAccess descriptorLock(number, GuestDescriptorAccess::Mode::Change);
    File::ForgetDescriptor(number);
    MarkReleasing(number);
    EqueueDescriptorClosed(number);
    ReleaseMarkedNumber(number);
}

extern "C" void KernelSetSocketForwards_nid_no_patch(const KernelSocketPoll::Forwards* forwards) {
    socketForwards.store(forwards, std::memory_order_release);
}

extern "C" bool KernelIoActive_nid_no_patch() { return ThreadCancel::IoActive(); }
extern "C" bool KernelIoInterrupted_nid_no_patch() { return ThreadCancel::IoInterrupted(); }
extern "C" void KernelIoNoRestart_nid_no_patch() { ThreadCancel::IoNoRestart(); }

namespace {
#ifdef _WIN32
using NativePollDescriptor = WSAPOLLFD;
#else
using NativePollDescriptor = pollfd;
#endif

struct PollFlag {
    short guest;
    short native;
};
constexpr short GuestPollPriority = 0x2;
constexpr short GuestPollInvalid = 0x20;
constexpr short GuestPollAccepted = 0x1 | 0x2 | 0x4 | 0x8 | 0x10 | 0x20 | 0x40 | 0x80 | 0x100;
constexpr short GuestPollIgnoreEof = 0x2000;
constexpr short GuestPollReadBand = 0x80;
#ifdef _WIN32
constexpr short NativePollIn = POLLRDNORM;
constexpr short NativePollPriority = POLLRDBAND;
#else
constexpr short NativePollIn = POLLIN;
constexpr short NativePollPriority = POLLPRI;
#endif
constexpr PollFlag RequestFlags[] = {
    {0x1, NativePollIn}, {GuestPollPriority, NativePollPriority}, {0x4, POLLOUT}, {0x40, POLLRDNORM}, {GuestPollReadBand, POLLRDBAND}};
constexpr PollFlag StatusFlags[] = {{0x8, POLLERR}, {0x10, POLLHUP}, {GuestPollInvalid, POLLNVAL}};
template <typename Descriptor>
bool UrgentPending(Descriptor descriptor) {
#ifdef __APPLE__
    const int value = static_cast<int>(descriptor);
    if (value < 0) return false;
    constexpr int MaskBits = static_cast<int>(sizeof(std::int32_t) * CHAR_BIT);
    std::array<std::int32_t, FD_SETSIZE / MaskBits> fixed{};
    thread_local std::vector<std::int32_t> grown;
    std::int32_t* bits = fixed.data();
    if (value >= FD_SETSIZE) {
        grown.assign(static_cast<std::size_t>(value / MaskBits + 1), 0);
        bits = grown.data();
    }
    bits[value / MaskBits] = static_cast<std::int32_t>(std::uint32_t{1} << (value % MaskBits));
    timeval none{};
    return ::select(value + 1, nullptr, nullptr, reinterpret_cast<fd_set*>(bits), &none) > 0;
#else
    static_cast<void>(descriptor);
    return false;
#endif
}
std::shared_ptr<Socket> Find(int descriptor) {
    std::lock_guard lock(socketsMutex);
    const auto found = sockets.find(descriptor);
    return found != sockets.end() ? found->second : nullptr;
}
std::vector<int> DescriptorsOf(const std::shared_ptr<Socket>& socket) {
    std::lock_guard lock(socketsMutex);
    std::vector<int> descriptors;
    for (const auto& [descriptor, entry] : sockets)
        if (entry == socket) descriptors.push_back(descriptor);
    return descriptors;
}
constexpr short GuestPollReadable = 0x1 | 0x40;
constexpr short GuestPollWritable = 0x4;
constexpr short GuestPollVnodeReady = GuestPollReadable | GuestPollWritable;
constexpr short GuestPollHangUp = 0x10;
constexpr short GuestPollError = 0x8;
#ifdef _WIN32
short ClosedStreamEvents(bool sendShut, short revents, short requested) {
    if ((revents & (POLLHUP | POLLERR)) != POLLHUP) return revents;
    revents = static_cast<short>(revents | (requested & POLLRDNORM));
    return sendShut ? revents : static_cast<short>((revents & ~POLLHUP) | (requested & POLLOUT));
}
short ClosedStreamEvents(int descriptor, short revents, short requested) {
    if ((revents & (POLLHUP | POLLERR)) != POLLHUP) return revents;
    const auto socket = Find(descriptor);
    if (!socket || socket->type != 1) return revents;
    std::lock_guard lock(socket->modeMutex);
    return ClosedStreamEvents(socket->sendShut, revents, requested);
}
bool NativeStream(NativeSocket value) {
    int type = 0;
    int length = sizeof(type);
    return ::getsockopt(value, SOL_SOCKET, SO_TYPE, reinterpret_cast<char*>(&type), &length) == 0 && type == SOCK_STREAM;
}
#elif defined(__APPLE__)
short ClosedStreamEvents(int descriptor, short revents, short requested) {
    if ((revents & (POLLHUP | POLLERR)) != POLLHUP) return revents;
    const auto socket = Find(descriptor);
    if (!socket || socket->type != 1) return revents;
    pollfd received{socket->value, POLLIN, 0};
    pollfd sent{socket->value, POLLOUT, 0};
    if (::poll(&received, 1, 0) < 0 || ::poll(&sent, 1, 0) < 0) return revents;
    revents = static_cast<short>(revents & ~(POLLPRI | POLLRDBAND));
    if ((received.revents & POLLHUP) && (sent.revents & POLLHUP)) return revents;
    revents = static_cast<short>(revents & ~POLLHUP);
    return (sent.revents & (POLLOUT | POLLHUP)) ? static_cast<short>(revents | (requested & POLLOUT)) : revents;
}

short UnrequestedHangUp(int descriptor, int value) {
    const auto socket = Find(descriptor);
    if (!socket || socket->type != 1) return 0;
    pollfd probe{value, POLLIN, 0};
    if (::poll(&probe, 1, 0) <= 0) return 0;
    return ClosedStreamEvents(descriptor, static_cast<short>(probe.revents & (POLLHUP | POLLERR)), 0);
}
#endif
#ifdef __linux__
bool NeverConnectedStream(Socket& socket) {
    if (socket.type != 1 || (socket.family != 2 && socket.family != 28)) return false;
    {
        std::lock_guard lock(socket.modeMutex);
        if (socket.connectStarted) return false;
    }
    const int saved = errno;
    tcp_info info{};
    socklen_t size = sizeof(info);
    const bool closed = ::getsockopt(socket.value, IPPROTO_TCP, TCP_INFO, &info, &size) == 0 && info.tcpi_state == TCP_CLOSE;
    errno = saved;
    return closed;
}
#endif
[[noreturn]] void ThrowReadEndWritable(int descriptor) {
    throw std::runtime_error("poll: POLLOUT on the read end of pipe descriptor " + std::to_string(descriptor) + " is not supported");
}
#ifdef _WIN32
struct PipeIoStatus {
    void* status;
    ULONG_PTR information;
};
struct PipeLocalInformation {
    ULONG type;
    ULONG configuration;
    ULONG maximumInstances;
    ULONG currentInstances;
    ULONG inboundQuota;
    ULONG readDataAvailable;
    ULONG outboundQuota;
    ULONG writeQuotaAvailable;
    ULONG state;
    ULONG end;
};
using QueryInformationFile = LONG(NTAPI*)(HANDLE, PipeIoStatus*, void*, ULONG, int);
constexpr int FileAccessInformationClass = 8;
constexpr int FilePipeLocalInformationClass = 24;
constexpr ULONG PipeClosingState = 4;
constexpr ULONG PipeAtomicBytes = 512;
constexpr int PipeQueryAttempts = 8;
bool QueryPipeHandle(HANDLE handle, const char* function, ACCESS_MASK& access, PipeLocalInformation& pipe) {
    static const auto query = reinterpret_cast<QueryInformationFile>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationFile")));
    if (!query) throw std::runtime_error(std::string(function) + ": NtQueryInformationFile is unavailable");
    PipeIoStatus status{};
    return query(handle, &status, &access, sizeof(access), FileAccessInformationClass) >= 0 &&
        query(handle, &status, &pipe, sizeof(pipe), FilePipeLocalInformationClass) >= 0;
}
bool QueryPipe(int descriptor, const char* function, ACCESS_MASK& access, PipeLocalInformation& pipe) {
    for (int attempt = 0; attempt < PipeQueryAttempts; ++attempt) {
        const auto handle = WindowsDescriptorHandle_nid_no_patch(descriptor);
        if (handle == INVALID_HANDLE_VALUE || GetFileType(handle) != FILE_TYPE_PIPE) return false;
        if (QueryPipeHandle(handle, function, access, pipe)) return true;
        if (WindowsDescriptorHandle_nid_no_patch(descriptor) != handle || GetFileType(handle) != FILE_TYPE_PIPE) return false;
    }
    throw std::runtime_error(std::string(function) + ": querying pipe descriptor " + std::to_string(descriptor) + " failed");
}
bool PipeReadiness(int descriptor, short events, short& revents) {
    ACCESS_MASK access = 0;
    PipeLocalInformation pipe{};
    if (!QueryPipe(descriptor, "poll", access, pipe)) return false;
    if ((events & GuestPollWritable) && !(access & FILE_WRITE_DATA)) ThrowReadEndWritable(descriptor);
    const bool closed = pipe.state == PipeClosingState;
    const bool hungUp = closed && (events & GuestPollIgnoreEof) == 0;
    revents = 0;
    if ((access & FILE_READ_DATA) && pipe.readDataAvailable > 0)
        revents = static_cast<short>(revents | (events & GuestPollReadable));
    if ((access & FILE_WRITE_DATA) && !hungUp && (closed || pipe.writeQuotaAvailable >= PipeAtomicBytes))
        revents = static_cast<short>(revents | (events & GuestPollWritable));
    if (hungUp) revents = static_cast<short>(revents | (events & GuestPollReadable) | GuestPollHangUp);
    return true;
}
#else
bool IsPipe(int descriptor, short events) {
    struct stat status{};
    if (::fstat(descriptor, &status) != 0 || !S_ISFIFO(status.st_mode)) return false;
    const int flags = ::fcntl(descriptor, F_GETFL);
    if (flags < 0 && errno == EBADF) return false;
    if (flags < 0) throw std::runtime_error("poll: querying pipe descriptor " + std::to_string(descriptor) + " failed");
    if ((events & GuestPollWritable) && (flags & O_ACCMODE) == O_RDONLY) ThrowReadEndWritable(descriptor);
    return true;
}
bool PollPipeNow(pollfd& entry) {
    int ready;
    do ready = ::poll(&entry, 1, 0); while (ready < 0 && errno == EINTR);
    return ready >= 0;
}
#endif
}

#ifdef _WIN32
bool GuestSockets::PipeReady(int descriptor, short events, short& revents) {
    return PipeReadiness(descriptor, events, revents);
}
#endif

namespace {
int DuplicateSocket_nid_no_patch(int descriptor, int minimum) {
    if (minimum < 0) return Fail(22);
    std::lock_guard lock(socketsMutex);
    const auto found = sockets.find(descriptor);
    if (found == sockets.end()) return Fail(9);
    const int duplicate = CopyNumber(descriptor, minimum);
    if (duplicate < 0) return -1;
    try {
        sockets.insert_or_assign(duplicate, found->second);
        closeOnExecDescriptors.erase(duplicate);
    } catch (const std::bad_alloc&) {
        sockets.erase(duplicate);
        ReleaseNumber(duplicate);
        return Fail(12);
    }
    return duplicate;
}
}

int GuestSockets::Duplicate(int descriptor) {
    return DuplicateSocket_nid_no_patch(descriptor, 0);
}

int GuestSockets::DuplicateTo(int descriptor, int target) {
    std::shared_ptr<Socket> replaced;
    {
        std::lock_guard lock(socketsMutex);
        const auto found = sockets.find(descriptor);
        if (found == sockets.end()) return Fail(9);
        if (target == descriptor) return target;
        if (CopyNumberTo(descriptor, target) != 0) return -1;
        const auto previous = sockets.find(target);
        if (previous != sockets.end()) {
            replaced = std::move(previous->second);
            previous->second = found->second;
        } else {
            try {
                sockets.emplace(target, found->second);
            } catch (const std::bad_alloc&) {
                ReleaseNumber(target);
                return Fail(12);
            }
        }
    }
#ifdef _WIN32
    EdgeWatch::RunRaceHook();
#endif
    EqueueDescriptorClosed(target);
    {
        std::lock_guard lock(socketsMutex);
        closeOnExecDescriptors.erase(target);
    }
#ifdef _WIN32
    DisposePassages(replaced);
#endif
    return target;
}

namespace {
constexpr int GuestUnix = 1;
constexpr int GuestLocalPeerCredentials = 1;
constexpr int GuestLocalCredentials = 2;
constexpr int GuestLocalConnectWait = 4;
constexpr int GuestCloseOnExec = 0x10000000;
constexpr int GuestNonBlocking = 0x20000000;
constexpr std::uint32_t NoDevice = 0xFFFFFFFFu;
std::uint32_t lastUnixInode = 0;
bool PairPeerGone(const Socket& socket) {
    return socket.family == GuestUnix && !socket.externalPeer && socket.peer.expired();
}
bool RecordOverSendBuffer(Socket& socket, std::uint64_t length) {
    if (socket.family != GuestUnix || (socket.type != 2 && socket.type != 5) || socket.peer.expired()) return false;
    std::lock_guard lock(socket.modeMutex);
    return !socket.sendShut && length > static_cast<std::uint64_t>(GuestSockets::SendBufferSize(socket.options, socket.family, socket.type));
}
int SetNonBlocking(Socket& socket) {
#ifdef _WIN32
    unsigned long value = 1;
    if (ioctlsocket(socket.value, FIONBIO, &value)) return Fail(NativeError());
#else
    int value = 1;
    if (::ioctl(socket.value, FIONBIO, &value)) return Fail(NativeError());
#endif
    socket.options.nonblocking = true;
    return 0;
}
bool ReadableNow(const Socket& socket) {
    NativePollDescriptor entry{};
    entry.fd = socket.value;
#ifdef _WIN32
    entry.events = POLLRDNORM;
    return WSAPoll(&entry, 1, 0) > 0;
#else
    entry.events = POLLIN;
    return ::poll(&entry, 1, 0) > 0;
#endif
}
bool ReceiveShut(Socket& socket) {
    std::lock_guard lock(socket.modeMutex);
    return socket.receiveShut;
}
std::mutex readWatchersMutex;
std::multimap<int, std::weak_ptr<GuestSockets::WakerState>> readWatchers;
struct ReadWatch {
    std::vector<std::multimap<int, std::weak_ptr<GuestSockets::WakerState>>::iterator> entries;
    explicit ReadWatch(const std::vector<int>& descriptors) {
        if (descriptors.empty()) return;
        const std::weak_ptr<GuestSockets::WakerState> waker = ThreadWaker().state;
        entries.reserve(descriptors.size());
        std::lock_guard lock(readWatchersMutex);
        try {
            for (const int descriptor : descriptors) entries.push_back(readWatchers.emplace(descriptor, waker));
        } catch (...) {
            for (const auto entry : entries) readWatchers.erase(entry);
            throw;
        }
    }
    ~ReadWatch() {
        std::lock_guard lock(readWatchersMutex);
        for (const auto entry : entries) readWatchers.erase(entry);
    }
    ReadWatch(const ReadWatch&) = delete;
    ReadWatch& operator=(const ReadWatch&) = delete;
};
void WakeReadWatchers(int descriptor) {
    std::lock_guard lock(readWatchersMutex);
    const auto [first, last] = readWatchers.equal_range(descriptor);
    for (auto entry = first; entry != last;) {
        if (!GuestSockets::Wake(entry->second)) {
            entry = readWatchers.erase(entry);
        } else {
            ++entry;
        }
    }
}
#ifdef _WIN32
constexpr int SequencedHostReceiveBuffer = 1 << 20;
constexpr int GuestReceiveBuffer = 0x1002;
constexpr std::uint64_t LongestLoopbackRecord = 65507;
bool DatagramQueued(const Socket& socket);
bool SequencedPair(const Socket& socket) {
    return socket.family == GuestUnix && socket.type == 5 && !socket.externalPeer;
}
bool SequencedPeerGone(const Socket& socket) {
    return SequencedPair(socket) && socket.peer.expired();
}
bool SequencedPeerSendEnded(const Socket& socket) {
    if (!SequencedPair(socket)) return false;
    const auto peer = socket.peer.lock();
    if (!peer) return true;
    std::lock_guard lock(peer->modeMutex);
    return peer->sendShut;
}
void WakeSequencedReaders(const std::shared_ptr<Socket>& socket) {
    for (const int alias : DescriptorsOf(socket)) {
        EqueueDescriptorReadShut(alias);
        WakeReadWatchers(alias);
    }
}
void ReleaseSequencedEnd(std::shared_ptr<Socket> released) {
    if (!released || !SequencedPair(*released)) return;
    const auto peer = released->peer.lock();
    const std::weak_ptr<Socket> end = released;
    released.reset();
    if (peer && end.expired()) WakeSequencedReaders(peer);
}
int SequencedRoom(Socket& socket, std::uint64_t length, int flags) {
    if (!SequencedPair(socket)) return 0;
    std::int64_t timeout;
    bool nonblocking;
    {
        std::lock_guard lock(socket.modeMutex);
        timeout = socket.options.sendTimeout;
        nonblocking = socket.options.nonblocking || (flags & GuestDontWait) != 0;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeout >> 32) +
        std::chrono::nanoseconds((static_cast<std::int64_t>(static_cast<std::uint32_t>(timeout)) * 1000000000) >> 32);
    for (;;) {
        const auto peer = socket.peer.lock();
        std::uint64_t capacity;
        {
            std::lock_guard lock(socket.modeMutex);
            if (socket.sendShut) return 32;
            capacity = static_cast<std::uint64_t>(GuestSockets::SendBufferSize(socket.options, socket.family, socket.type));
        }
        if (!peer) return 32;
        if (length > LongestLoopbackRecord) throw std::runtime_error("send: a SOCK_SEQPACKET socketpair record over 65507 bytes is not supported on Windows");
        unsigned long queued = 0;
        if (ioctlsocket(peer->value, FIONREAD, &queued)) return NativeError();
        if (queued < capacity) return 0;
        if (nonblocking || (timeout != 0 && std::chrono::steady_clock::now() >= deadline)) return 35;
        Sleep(1);
    }
}
#endif
bool ReceiveEnded(Socket& socket) {
    if (ReceiveShut(socket)) return true;
#ifdef _WIN32
    return SequencedPeerSendEnded(socket) && !DatagramQueued(socket);
#else
    return false;
#endif
}

int ReceiveAnsweredHere(Socket& socket, std::uint64_t length) {
    if (ReceiveEnded(socket)) return 0;
    if (length != 0) return -1;
    if (socket.type != 1) return ReadableNow(socket) ? -1 : 0;
    sockaddr_storage peer{};
    socklen_t size = sizeof(peer);
    return ::getpeername(socket.value, reinterpret_cast<sockaddr*>(&peer), &size) == 0 ? 0 : NativeError();
}

GuestSockets::LocalCredentials CurrentCredentials() {
    GuestSockets::LocalCredentials credentials{};
    credentials.user = static_cast<std::uint32_t>(geteuid_nid_postfix());
    std::vector<std::uint32_t> groups(1024);
    const int count = getgroups_nid_postfix(static_cast<int>(groups.size()), groups.data());
    if (count < 0) throw std::runtime_error("socketpair: cannot read the guest groups, errno " + std::to_string(*__error_nid_postfix()));
    credentials.groupCount = static_cast<std::int16_t>(std::min(count, 16));
    std::copy_n(groups.begin(), credentials.groupCount, credentials.groups);
    return credentials;
}

int UnsupportedLevelError(const Socket& socket, int level, int option, bool set) {
    if (socket.family == GuestUnix) {
        if (level != 0) return 22;
        const bool handledByFreeBsd = (!set && option == GuestLocalPeerCredentials) || option == GuestLocalCredentials || option == GuestLocalConnectWait;
        if (handledByFreeBsd) NotImplemented_nid_no_patch("setsockopt, getsockopt: LOCAL_PEERCRED, LOCAL_CREDS and LOCAL_CONNWAIT on an AF_UNIX socket");
        return set ? 42 : 45;
    }
    const bool ownProtocol = level == 17 && socket.type == 2 && socket.family == 2;
    const bool ownFamily = socket.family == 2 && level == 0;
    return ownProtocol || ownFamily ? 42 : 22;
}
#ifdef __linux__
bool HostConnecting(NativeSocket native) {
    tcp_info info{};
    socklen_t size = sizeof(info);
    return ::getsockopt(native, IPPROTO_TCP, TCP_INFO, &info, &size) == 0 && info.tcpi_state == TCP_SYN_SENT;
}
#endif
bool SendBeforeConnect(Socket& socket) {
    if (socket.type != 1) return false;
    std::lock_guard lock(socket.modeMutex);
#ifdef __linux__
    if (socket.connectPending) {
        if (socket.connectsInHost > 0) return true;
        pollfd entry{socket.value, POLLOUT, 0};
        int ready;
        do ready = ::poll(&entry, 1, 0); while (ready < 0 && errno == EINTR);
        if (ready < 0) throw std::runtime_error("send: polling a pending connect failed, errno " + std::to_string(errno));
        if (ready == 0) return true;
        socket.connectPending = false;
    }
#elif defined(_WIN32)
    int failure = 0;
    if (socket.connecting && GuestSockets::CheckPendingConnect(socket.value, 0, failure) == GuestSockets::ConnectProgress::Waiting) return true;
#endif
    return !socket.connectStarted;
}
bool LocalDatagram(const Socket& socket) {
#ifdef _WIN32
    static_cast<void>(socket);
    return false;
#else
    return socket.family == GuestUnix && socket.type == 2;
#endif
}
int SendError(const Socket& socket) {
    const int error = SendError(socket.type);
    if (error != 35) return error;
    RefuseSend(socket);
    return LocalDatagram(socket) ? 55 : error;
}
int SocketSendFlags(Socket& socket, int flags) {
    std::lock_guard lock(socket.modeMutex);
    const int native = NativeSendFlags(socket.options.noSignal ? flags | GuestNoSignal : flags);
#ifdef _WIN32
    return native;
#else
    return LocalDatagram(socket) ? native | MSG_DONTWAIT : native;
#endif
}
#ifdef _WIN32
bool InternetDatagram(const Socket& socket) {
    return socket.type == 2 && (socket.family == 2 || socket.family == 28);
}
bool WithoutLocalAddress(const Socket& socket) {
    sockaddr_storage name{};
    socklen_t size = sizeof(name);
    return ::getsockname(socket.value, reinterpret_cast<sockaddr*>(&name), &size) != 0 && WSAGetLastError() == WSAEINVAL;
}
bool ReceiveWouldBlock(const Socket& socket) {
    if (socket.type == 1) return PeerConnected(socket);
    if (InternetDatagram(socket)) return true;
    sockaddr_storage name{};
    socklen_t size = sizeof(name);
    return ::getsockname(socket.value, reinterpret_cast<sockaddr*>(&name), &size) == 0;
}
#endif
bool NeverWaits(Socket& socket, int flags) {
    if ((flags & GuestDontWait) != 0) return true;
    std::lock_guard lock(socket.modeMutex);
    return socket.options.nonblocking;
}
#ifdef _WIN32
int AwaitConnection(Socket& socket, int flags, std::chrono::steady_clock::time_point started) {
    if (socket.type != 1) return 0;
    std::int64_t timeout;
    {
        std::lock_guard lock(socket.modeMutex);
        if (!socket.connectStarted) return 57;
        if (!socket.connecting && !socket.connectFailure) return 0;
        timeout = socket.options.receiveTimeout;
    }
    const auto deadline = started + std::chrono::seconds(timeout >> 32) +
        std::chrono::nanoseconds((static_cast<std::int64_t>(static_cast<std::uint32_t>(timeout)) * 1000000000) >> 32);
    for (;;) {
        const bool waits = !NeverWaits(socket, flags);
        int failure = 0;
        const auto progress = GuestSockets::CheckPendingConnect(socket.value, waits ? SocketCloseCheckMilliseconds : 0, failure);
        if (progress == GuestSockets::ConnectProgress::Waiting) {
            if (!waits || (timeout != 0 && std::chrono::steady_clock::now() >= deadline)) return 35;
            if (ReceiveEnded(socket)) return 0;
            TimedWait::ReapDeliveryDrain();
            continue;
        }
        std::lock_guard lock(socket.modeMutex);
        socket.connecting = false;
        if (progress == GuestSockets::ConnectProgress::Failed) socket.connectFailure = GuestSockets::GuestErrorFromHost(WSAECONNREFUSED);
        const bool unreported = progress == GuestSockets::ConnectProgress::Failed && socket.options.reportedError != failure;
        if (unreported && (flags & GuestPeek) != 0) return GuestSockets::GuestErrorFromHost(failure);
        socket.receiveShut = socket.receiveShut || socket.connectFailure != 0;
        if (progress == GuestSockets::ConnectProgress::Connected) return 0;
        if (!unreported) return 0;
        socket.options.reportedError = failure;
        return GuestSockets::GuestErrorFromHost(failure);
    }
}
#endif
bool Ledgered(const Socket& socket);
int WaitForTransfer(Socket& socket, bool send, int flags, int receiver = -1, bool remainder = false) {
#ifdef _WIN32
    if (!send && socket.type != 1 && !Ledgered(socket) && ThreadCancel::IoActive()) return 0;
#endif
    if (send && LocalDatagram(socket)) return 0;
    const auto started = std::chrono::steady_clock::now();
#ifdef _WIN32
    if (!send && !remainder) {
        if (const int unconnected = AwaitConnection(socket, flags, started)) return unconnected;
        if (ReceiveEnded(socket)) return 0;
    }
#endif
    if (!remainder && (flags & GuestDontWait) != 0) {
#ifdef _WIN32
        NativePollDescriptor entry{};
        entry.fd = socket.value;
        entry.events = static_cast<short>(send ? POLLWRNORM : POLLRDNORM);
        if (WSAPoll(&entry, 1, 0) != 0) return 0;
        return send ? RefuseSend(socket) : 35;
#else
        return 0;
#endif
    }
    std::int64_t timeout;
    {
        std::lock_guard lock(socket.modeMutex);
        if (!remainder && socket.options.nonblocking) return 0;
        timeout = send ? socket.options.sendTimeout : socket.options.receiveTimeout;
    }
#ifdef _WIN32
    const bool watched = receiver >= 0 && ReceiveWouldBlock(socket);
#elif defined(__APPLE__)
    const bool watched = receiver >= 0 && socket.type == 2 && !PeerConnected(socket) && !ReadableNow(socket);
#else
    static_cast<void>(receiver);
    constexpr bool watched = false;
#endif
#ifdef __linux__
    if (timeout == 0 && !remainder && (send || socket.type == 1)) return 0;
#else
    if (timeout == 0 && !watched && !remainder) return 0;
#endif
    const ReadWatch watch(watched ? std::vector<int>{receiver} : std::vector<int>{});
    if (timeout != 0) ThreadCancel::IoNoRestart();
    const auto deadline = started + std::chrono::seconds(timeout >> 32) +
        std::chrono::nanoseconds((static_cast<std::int64_t>(static_cast<std::uint32_t>(timeout)) * 1000000000) >> 32);
    for (;;) {
        if (ThreadCancel::IoInterrupted()) return 4;
        if (watched && ReceiveEnded(socket)) return 0;
        int milliseconds = -1;
        if (timeout != 0) {
            const auto left = deadline - std::chrono::steady_clock::now();
            if (left <= std::chrono::steady_clock::duration::zero()) return send ? RefuseSend(socket) : 35;
            milliseconds = static_cast<int>(std::min<std::int64_t>(std::chrono::ceil<std::chrono::milliseconds>(left).count(), INT_MAX));
        }
        NativePollDescriptor entries[2]{};
        entries[0].fd = socket.value;
#ifdef _WIN32
        entries[0].events = static_cast<short>(send ? POLLWRNORM : POLLRDNORM);
        if (watched) {
            entries[1].fd = ThreadWaker().value;
            entries[1].events = POLLRDNORM;
        }
        if (milliseconds < 0 || milliseconds > SocketCloseCheckMilliseconds) milliseconds = SocketCloseCheckMilliseconds;
        if (watched) ObserveReadWait();
        const int ready = WSAPoll(entries, watched ? 2 : 1, milliseconds);
        if (ready < 0 || entries[0].revents != 0) return 0;
        if (entries[1].revents != 0) DrainWaker(entries[1].fd);
        if (TimedWait::ReapDeliveryDrain() && remainder) return 4;
#else
        entries[0].events = static_cast<short>(send ? POLLOUT : POLLIN);
        if (watched) {
            entries[1].fd = ThreadWaker().value;
            entries[1].events = POLLIN;
        }
        const int ready = ThreadCancel::Native([&] { if (!send) ObserveReadWait(); return ::poll(entries, watched ? 2 : 1, milliseconds); });
        if (remainder && ready < 0) return NativeError();
        if (entries[0].revents != 0 || (ready < 0 && errno != EINTR)) return 0;
        if (entries[1].revents != 0) DrainWaker(entries[1].fd);
#endif
    }
}
#ifdef _WIN32
DWORD WaitForReceive(Socket& socket, const HANDLE (&events)[2], DWORD milliseconds) {
    if (!SequencedPair(socket)) return WaitForMultipleObjects(2, events, FALSE, milliseconds);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
    for (;;) {
        if (ReceiveEnded(socket)) return WAIT_OBJECT_0 + 1;
        const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        const auto remaining = milliseconds == INFINITE ? INFINITE : static_cast<DWORD>(std::max<std::int64_t>(left, 0));
        const auto slice = std::min(remaining, static_cast<DWORD>(SocketCloseCheckMilliseconds));
        const DWORD waited = WaitForMultipleObjects(2, events, FALSE, slice);
        if (waited != WAIT_TIMEOUT || slice == remaining) return waited;
    }
}
#endif
int ReceiveNative(Socket& socket, void* buffer, int length, int flags, sockaddr* address, socklen_t* addressLength, bool* eof) {
#ifdef _WIN32
    const bool cancellable = socket.type != 1 && ThreadCancel::IoActive();
    bool nonblocking = (flags & GuestDontWait) != 0;
    std::int64_t timeout = 0;
    {
        std::lock_guard lock(socket.modeMutex);
        nonblocking = nonblocking || socket.options.nonblocking;
        timeout = socket.options.receiveTimeout;
    }
    if (cancellable) {
        if (timeout != 0) ThreadCancel::IoNoRestart();
        const bool waitAll = socket.type == 1 && (flags & GuestWaitAll) != 0 && !nonblocking;
        if (waitAll && (flags & GuestPeek) != 0) {
            WSASetLastError(WSAEOPNOTSUPP);
            return -1;
        }
        int transferred = 0;
        struct Event {
            HANDLE handle;
            ~Event() {
                const int error = WSAGetLastError();
                CloseHandle(handle);
                WSASetLastError(error);
            }
        };
        const Event shut{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
        if (!shut.handle) {
            WSASetLastError(WSAENOBUFS);
            return -1;
        }
        const SocketReadWait shutdownWait(socket, [](void* event) noexcept { SetEvent(static_cast<HANDLE>(event)); }, shut.handle);
        for (;;) {
            if (ReceiveEnded(socket)) {
                if (eof && transferred == 0) *eof = true;
                return transferred;
            }
            OVERLAPPED operation{};
            operation.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!operation.hEvent) {
                WSASetLastError(WSAENOBUFS);
                return transferred != 0 ? transferred : -1;
            }
            const Event event{operation.hEvent};
            struct Pending {
                Socket& socket;
                OVERLAPPED& operation;
                static void Interrupt(void* argument) noexcept {
                    auto& pending = *static_cast<Pending*>(argument);
                    CancelIoEx(reinterpret_cast<HANDLE>(pending.socket.value), &pending.operation);
                }
            } pending{socket, operation};
            DWORD done = 0;
            DWORD nativeFlags = static_cast<DWORD>(NativeReceiveFlags(flags & ~GuestWaitAll, socket.type));
            int result = -1;
            int error = WSAEINTR;
            {
                ThreadCancel::IoWait wait(Pending::Interrupt, &pending);
                if (!ThreadCancel::IoInterrupted()) {
                    WSABUF destination{static_cast<ULONG>(length - transferred),
                        transferred == 0 ? static_cast<char*>(buffer) : static_cast<char*>(buffer) + transferred};
                    const int started = address
                        ? WSARecvFrom(socket.value, &destination, 1, &done, &nativeFlags, address, addressLength, &operation, nullptr)
                        : WSARecv(socket.value, &destination, 1, &done, &nativeFlags, &operation, nullptr);
                    error = started == 0 ? 0 : WSAGetLastError();
                    DWORD waited = WAIT_OBJECT_0;
                    if (error == WSA_IO_PENDING) {
                        ObserveReadWait(static_cast<std::size_t>(transferred));
                        const auto milliseconds = nonblocking ? 0 : timeout == 0 ? INFINITE : static_cast<DWORD>(std::min<std::int64_t>(
                            ((timeout >> 32) * 1000) + ((static_cast<std::uint64_t>(static_cast<std::uint32_t>(timeout)) * 1000 + 0xffffffffu) >> 32), INFINITE - 1));
                        const HANDLE events[]{operation.hEvent, shut.handle};
                        waited = WaitForReceive(socket, events, milliseconds);
                        if (waited != WAIT_OBJECT_0) Pending::Interrupt(&pending);
                        const BOOL completed = WSAGetOverlappedResult(socket.value, &operation, &done, TRUE, &nativeFlags);
                        error = completed ? 0 : WSAGetLastError();
                    }
                    if (error == WSA_OPERATION_ABORTED || error == WSAESHUTDOWN) {
                        if (ThreadCancel::IoInterrupted()) error = WSAEINTR;
                        else if (ReceiveEnded(socket)) {
                            if (eof && transferred == 0) *eof = true;
                            error = 0;
                            done = 0;
                        } else if (waited == WAIT_TIMEOUT && error == WSA_OPERATION_ABORTED) error = WSAEWOULDBLOCK;
                    }
                    if (error == 0) result = static_cast<int>(done);
                }
            }
            WSASetLastError(error);
            if (result < 0) return transferred != 0 ? transferred : result;
            transferred += result;
            if (!waitAll || result == 0 || transferred == length || ThreadCancel::IoInterrupted()) return transferred;
        }
    }
    return address
        ? ::recvfrom(socket.value, static_cast<char*>(buffer), length, NativeReceiveFlags(flags, socket.type), address, addressLength)
        : ::recv(socket.value, static_cast<char*>(buffer), length, NativeReceiveFlags(flags, socket.type));
#else
    static_cast<void>(eof);
    return ThreadCancel::Native([&] { ObserveReadWait(); return address
        ? static_cast<int>(::recvfrom(socket.value, buffer, length, NativeReceiveFlags(flags, socket.type), address, addressLength))
        : static_cast<int>(::recv(socket.value, buffer, length, NativeReceiveFlags(flags, socket.type))); });
#endif
}
#ifdef _WIN32
bool Ledgered(const Socket& socket) {
    return socket.family == GuestUnix && socket.pairCreated && (socket.type == 1 || socket.type == 5);
}
void CloseHeld(PassedGroups& groups) {
    const int error = *__error_nid_postfix();
    const int hostError = WSAGetLastError();
    for (const auto& group : groups)
        for (const int number : group) close_nid_postfix(number);
    groups.clear();
    *__error_nid_postfix() = error;
    WSASetLastError(hostError);
}
void DiscardPassages(Socket& socket) {
    std::deque<Passage> discarded;
    {
        std::lock_guard lock(socket.passageMutex);
        discarded.swap(socket.passages);
    }
    for (auto& passage : discarded) CloseHeld(passage.groups);
}
void DisposePassages(const std::shared_ptr<Socket>& released) {
    if (!released || !Ledgered(*released) || !DescriptorsOf(released).empty()) return;
    DiscardPassages(*released);
}
int HoldPassed(const std::vector<int>& descriptors, const std::vector<std::size_t>& counts, PassedGroups& held) {
    std::size_t at = 0;
    for (const auto count : counts) {
        if (count == 0) continue;
        held.emplace_back();
        for (std::size_t index = 0; index < count; ++index, ++at) {
            const int copy = dup_nid_postfix(descriptors[at]);
            if (copy < 0) {
                const int error = *__error_nid_postfix();
                CloseHeld(held);
                return error;
            }
            held.back().push_back(copy);
        }
    }
    return 0;
}
bool CopyHeld(const PassedGroups& held, PassedGroups& copies) {
    for (const auto& group : held) {
        copies.emplace_back();
        for (const int number : group) {
            const int copy = dup_nid_postfix(number);
            if (copy < 0) return false;
            copies.back().push_back(copy);
        }
    }
    return true;
}
void MarkCloseOnExec(int number) {
    if (!GuestSockets::IsOpen(number)) {
        File::Fcntl(number, 2, 1);
        return;
    }
    std::lock_guard registry(socketsMutex);
    closeOnExecDescriptors.insert(number);
}
void SettleHeld(PassedGroups& held, PassedGroups& copies, bool closeOnExec) {
    for (std::size_t group = 0; group < copies.size(); ++group) {
        for (std::size_t index = 0; index < copies[group].size(); ++index) {
            int& kept = copies[group][index];
            const int original = held[group][index];
            close_nid_postfix(std::max(kept, original));
            kept = std::min(kept, original);
            if (closeOnExec) MarkCloseOnExec(kept);
        }
    }
    held.clear();
}
int LedgerSend(Socket& socket, const char* data, int length, int hostFlags, int guestFlags, PassedGroups* rights = nullptr) {
    if (!Ledgered(socket)) return ::send(socket.value, data, length, hostFlags);
    std::shared_ptr<Socket> peer;
    std::unique_lock order(socket.sendOrder, std::defer_lock);
    if ((guestFlags & GuestDontWait) == 0) {
        order.lock();
    } else if (!order.try_lock()) {
        WSASetLastError(WSAEWOULDBLOCK);
        return -1;
    }
    if (socket.peerClosing) {
        WSASetLastError(WSAESHUTDOWN);
        return -1;
    }
    const bool passing = rights != nullptr && !rights->empty();
    if (passing) {
        peer = socket.peer.lock();
        if (!peer) {
            WSASetLastError(WSAESHUTDOWN);
            return -1;
        }
        std::lock_guard lock(peer->passageMutex);
        peer->passages.push_back(Passage{socket.sentUnits, std::move(*rights)});
        rights->clear();
    }
    const int result = ::send(socket.value, data, length, hostFlags);
    if (result >= 0) {
        socket.sentUnits += socket.type == 1 ? static_cast<std::uint64_t>(result) : 1u;
        return result;
    }
    if (passing) {
        const int error = WSAGetLastError();
        {
            std::lock_guard lock(peer->passageMutex);
            if (!peer->passages.empty() && peer->passages.back().at == socket.sentUnits) {
                *rights = std::move(peer->passages.back().groups);
                peer->passages.pop_back();
            }
        }
        order.unlock();
        peer.reset();
        WSASetLastError(error);
    }
    return -1;
}
bool StreamQueued(const Socket& socket) {
    unsigned long queued = 0;
    return ioctlsocket(socket.value, FIONREAD, &queued) == 0 && queued != 0;
}
int AwaitLedgerData(Socket& socket, int flags, int receiver, bool remainder) {
    if (!remainder && NeverWaits(socket, flags)) return 35;
    if (const int waited = WaitForTransfer(socket, false, flags, receiver, remainder)) return waited;
    if (!ReadableNow(socket) && !ReceiveEnded(socket)) {
        NativePollDescriptor entry{};
        entry.fd = socket.value;
        entry.events = POLLRDNORM;
        WSAPoll(&entry, 1, SocketCloseCheckMilliseconds);
    }
    return 0;
}
std::int64_t LedgerReceive(Socket& socket, char* buffer, std::uint64_t limit, int flags, int receiver, PassedGroups* delivered, bool closeOnExec, int& error) {
    const bool peek = (flags & GuestPeek) != 0;
    const bool stream = socket.type == 1;
    const bool waitAll = stream && !peek && (flags & GuestWaitAll) != 0;
    const int hostFlags = NativeReceiveFlags(flags & ~GuestWaitAll, socket.type);
    std::uint64_t done = 0;
    for (;;) {
        PassedGroups held;
        PassedGroups copies;
        std::int64_t got = 0;
        {
            std::unique_lock lock(socket.passageMutex);
            const bool readable = ReadableNow(socket);
            auto& queue = socket.passages;
            const bool carrying = !queue.empty() && queue.front().at == socket.receivedUnits;
            if (done != 0 && carrying) return static_cast<std::int64_t>(done);
            if (!readable) {
                lock.unlock();
                if (ReceiveEnded(socket)) return static_cast<std::int64_t>(done);
                if (const int waited = AwaitLedgerData(socket, flags, receiver, done != 0)) {
                    if (done != 0) return static_cast<std::int64_t>(done);
                    error = waited;
                    return -1;
                }
                continue;
            }
            std::uint64_t room = limit - done;
            if (stream) {
                const std::size_t next = carrying ? 1 : 0;
                if (queue.size() > next) room = std::min(room, queue[next].at - socket.receivedUnits);
            }
            const bool taking = carrying && !peek && (!stream || room != 0 || StreamQueued(socket));
            if (taking && delivered != nullptr && !CopyHeld(queue.front().groups, copies)) {
                held = std::move(queue.front().groups);
                queue.pop_front();
                if (!stream) {
                    char probe = 0;
                    CountReceive(socket, 0, [&] { return ::recv(socket.value, &probe, 1, 0); });
                    ++socket.receivedUnits;
                }
                lock.unlock();
                CloseHeld(copies);
                CloseHeld(held);
                error = 40;
                return -1;
            }
            if (taking && stream && room == 0) {
                held = std::move(queue.front().groups);
                queue.pop_front();
            } else {
                const auto received = CountReceive(socket, flags, [&] { return ::recv(socket.value, buffer + done, static_cast<int>(room), hostFlags); });
                const bool truncated = received < 0 && !stream && WSAGetLastError() == WSAEMSGSIZE;
                if (received < 0 && !truncated) {
                    error = NativeError();
                    lock.unlock();
                    CloseHeld(copies);
                    if (done != 0) return static_cast<std::int64_t>(done);
                    return -1;
                }
                got = truncated ? static_cast<std::int64_t>(room) : received;
                if (!peek) socket.receivedUnits += stream ? static_cast<std::uint64_t>(got) : 1u;
                if (taking && (got > 0 || !stream)) {
                    held = std::move(queue.front().groups);
                    queue.pop_front();
                }
            }
        }
        if (delivered != nullptr && !held.empty() && !copies.empty()) {
            SettleHeld(held, copies, closeOnExec);
            for (auto& group : copies) delivered->push_back(std::move(group));
        } else {
            CloseHeld(copies);
            CloseHeld(held);
        }
        done += static_cast<std::uint64_t>(got);
        if (!waitAll || got == 0 || done == limit) return static_cast<std::int64_t>(done);
    }
}
#endif
#ifdef _WIN32
bool LoopbackName(NativeSocket socket, sockaddr_in& name) {
    int size = sizeof(name);
    return getsockname(socket, reinterpret_cast<sockaddr*>(&name), &size) == 0;
}
int NativePair(int type, NativeSocket (&pair)[2]) {
    static const int startup = [] { WSADATA data{}; return WSAStartup(MAKEWORD(2, 2), &data); }();
    if (startup) return 5;
    sockaddr_in loopback{};
    loopback.sin_family = AF_INET;
    loopback.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const int nativeType = type == 1 ? SOCK_STREAM : SOCK_DGRAM;
    Socket first(::socket(AF_INET, nativeType, 0), 2, type);
    if (first.value == Invalid) return NativeError();
    const int exclusive = 1;
    setsockopt(first.value, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
    if (bind(first.value, reinterpret_cast<sockaddr*>(&loopback), sizeof(loopback))) return NativeError();
    sockaddr_in firstName{};
    if (!LoopbackName(first.value, firstName)) return NativeError();
    Socket second(::socket(AF_INET, nativeType, 0), 2, type);
    if (second.value == Invalid) return NativeError();
    if (type == 1) {
        if (listen(first.value, 1)) return NativeError();
        if (connect(second.value, reinterpret_cast<sockaddr*>(&firstName), sizeof(firstName))) return NativeError();
        sockaddr_in peer{};
        int peerSize = sizeof(peer);
        Socket accepted(accept(first.value, reinterpret_cast<sockaddr*>(&peer), &peerSize), 2, type);
        if (accepted.value == Invalid) return NativeError();
        sockaddr_in secondName{};
        if (!LoopbackName(second.value, secondName)) return NativeError();
        if (peer.sin_port != secondName.sin_port) return 53;
        const int noDelay = 1;
        setsockopt(second.value, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));
        setsockopt(accepted.value, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));
        pair[0] = second.value;
        pair[1] = accepted.value;
        second.value = Invalid;
        accepted.value = Invalid;
        return 0;
    }
    if (bind(second.value, reinterpret_cast<sockaddr*>(&loopback), sizeof(loopback))) return NativeError();
    if (type == 5) {
        for (const NativeSocket end : {first.value, second.value}) {
            BOOL reportUnreachable = FALSE;
            DWORD returned = 0;
            if (setsockopt(end, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&SequencedHostReceiveBuffer), sizeof(SequencedHostReceiveBuffer)) ||
                WSAIoctl(end, SIO_UDP_CONNRESET, &reportUnreachable, sizeof(reportUnreachable), nullptr, 0, &returned, nullptr, nullptr))
                return NativeError();
        }
    }
    sockaddr_in secondName{};
    if (!LoopbackName(second.value, secondName)) return NativeError();
    if (connect(first.value, reinterpret_cast<sockaddr*>(&secondName), sizeof(secondName))) return NativeError();
    if (connect(second.value, reinterpret_cast<sockaddr*>(&firstName), sizeof(firstName))) return NativeError();
    pair[0] = first.value;
    pair[1] = second.value;
    first.value = Invalid;
    second.value = Invalid;
    return 0;
}
#else
int NativePair(int type, NativeSocket (&pair)[2]) {
#ifdef __APPLE__
    if (type == 5) throw std::runtime_error("socketpair: SOCK_SEQPACKET is not supported on macOS");
#endif
    const int nativeType = type == 1 ? SOCK_STREAM : type == 2 ? SOCK_DGRAM : SOCK_SEQPACKET;
    int native[2];
    if (::socketpair(AF_UNIX, nativeType, 0, native)) return NativeError();
    pair[0] = native[0];
    pair[1] = native[1];
    return 0;
}
#endif
int QueuedBytes(const Socket& socket, int& count) {
#ifdef _WIN32
    unsigned long pending = 0;
    if (ioctlsocket(socket.value, FIONREAD, &pending) != 0) return -1;
    count = static_cast<int>(pending);
    return 0;
#else
#ifdef __APPLE__
    if (socket.type == 2) {
        socklen_t size = sizeof(count);
        return ::getsockopt(socket.value, SOL_SOCKET, SO_NREAD, &count, &size);
    }
#endif
    return ::ioctl(socket.value, FIONREAD, &count);
#endif
}
bool ReceivesRest(const Socket& socket, int flags) {
#ifndef _WIN32
    if (socket.family == GuestUnix) return false;
#endif
    return socket.type == 1 && (flags & (GuestWaitAll | GuestPeek)) == GuestWaitAll;
}
int FirstGuestReceiveFlags(Socket& socket, int flags) {
    int first = ReceivesRest(socket, flags) ? flags & ~GuestWaitAll : flags;
#ifndef _WIN32
    if (socket.type != 1 || (first & GuestWaitAll) == 0) {
        std::lock_guard lock(socket.modeMutex);
        if (socket.options.receiveTimeout != 0) first |= GuestDontWait;
    }
#ifdef __linux__
    if (socket.type != 1) first |= GuestDontWait;
#endif
#endif
    return first;
}
int FirstReceiveFlags(Socket& socket, int flags) {
    return NativeReceiveFlags(FirstGuestReceiveFlags(socket, flags), socket.type);
}
bool LastWouldBlock() {
#ifdef _WIN32
    return WSAGetLastError() == WSAEWOULDBLOCK;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK;
#endif
}
bool WaitsAgain(Socket& socket, int flags) {
    if (NeverWaits(socket, flags)) return false;
#ifdef _WIN32
    return true;
#else
    std::lock_guard lock(socket.modeMutex);
#ifdef __linux__
    if (socket.type != 1) return true;
#endif
    return socket.options.receiveTimeout != 0;
#endif
}
#ifndef _WIN32
void KeepReceiveError(Socket& socket) {
    if (errno == EFAULT) return;
    std::lock_guard lock(socket.modeMutex);
    socket.options.keptError = errno;
}
#endif
#ifdef _WIN32
bool ResetAlreadyReported(Socket& socket, int flags) {
    if (socket.type != 1 || !GuestSockets::IsStreamReset(WSAGetLastError())) return false;
    std::lock_guard lock(socket.modeMutex);
    if (socket.options.reportedError != 0) return true;
    if ((flags & GuestPeek) == 0) socket.options.reportedError = WSAECONNRESET;
    WSASetLastError(WSAECONNRESET);
    return false;
}
#endif
bool MayLoseReset(const Socket& socket) {
    return socket.type == 1 && socket.family != GuestUnix && !socket.passedOn && !socket.sendShut;
}
#ifndef _WIN32
bool FailsWithKeptError(Socket& socket, int flags) {
    std::lock_guard lock(socket.modeMutex);
    const int kept = socket.options.keptError;
    if (kept == 0) return false;
    if ((flags & GuestPeek) == 0) socket.options.keptError = 0;
#ifdef __linux__
    if (GuestSockets::EndsStream(kept) && MayLoseReset(socket)) {
        if (socket.options.reportedError != 0) return false;
        if ((flags & GuestPeek) == 0) socket.options.reportedError = kept;
    }
#endif
    errno = kept;
    return true;
}
#endif
#ifdef __linux__
std::int64_t ReportReset(Socket& socket, int flags, std::int64_t received) {
    const int error = received < 0 ? errno : ECONNRESET;
    if (received > 0 || !GuestSockets::EndsStream(error)) return received;
    std::lock_guard lock(socket.modeMutex);
    if (!MayLoseReset(socket)) return received;
    if (socket.options.reportedError != 0 || (received == 0 && !GuestSockets::StreamWasReset(socket.value))) return 0;
    if ((flags & GuestPeek) == 0) socket.options.reportedError = error;
    errno = error;
    return -1;
}
#endif
std::int64_t WithReportedEnd(Socket& socket, int flags, std::int64_t received) {
#ifdef _WIN32
    return received < 0 && ResetAlreadyReported(socket, flags) ? 0 : received;
#elif defined(__linux__)
    return ReportReset(socket, flags, received);
#else
    static_cast<void>(socket);
    static_cast<void>(flags);
    return received;
#endif
}
bool AtUrgentMark(const Socket& socket) {
#ifdef _WIN32
    static_cast<void>(socket);
    return false;
#else
    return ::sockatmark(socket.value) == 1;
#endif
}
template <typename TReceive>
std::int64_t ReceiveFirst(Socket& socket, int flags, int receiver, TReceive receive) {
#ifndef _WIN32
    if (FailsWithKeptError(socket, flags)) return -1;
#endif
    const auto attempt = [&] {
#ifdef __linux__
        std::unique_lock<std::mutex> peekLock;
        if (socket.type != 1) {
            peekLock = std::unique_lock<std::mutex>(socket.peekMutex);
            if (const auto hook = g_receiveHeldForTests.load()) hook();
        }
#endif
        std::int64_t result = CountReceive(socket, flags, receive);
#ifdef _WIN32
        if (result < 0 && WSAGetLastError() == WSAEINVAL && InternetDatagram(socket)) {
            if (WithoutLocalAddress(socket)) {
                sockaddr_storage wildcard{};
                wildcard.ss_family = socket.family == 2 ? AF_INET : AF_INET6;
                const socklen_t wildcardSize = socket.family == 2 ? sizeof(sockaddr_in) : sizeof(sockaddr_in6);
                if (::bind(socket.value, reinterpret_cast<sockaddr*>(&wildcard), wildcardSize) == 0) result = CountReceive(socket, flags, receive);
                else WSASetLastError(WSAEWOULDBLOCK);
            } else result = CountReceive(socket, flags, receive);
        }
#endif
        return result;
    };
    std::int64_t received = attempt();
    while (received < 0 && LastWouldBlock()) {
        if ((socket.type != 1 && ThreadCancel::IoActive()) || !WaitsAgain(socket, flags) || WaitForTransfer(socket, false, flags, receiver)) {
#ifdef _WIN32
            WSASetLastError(WSAEWOULDBLOCK);
#else
            errno = EAGAIN;
#endif
            break;
        }
        received = ReceiveEnded(socket) ? 0 : attempt();
    }
    return WithReportedEnd(socket, flags, received);
}
bool HungUp(const Socket& socket) {
    NativePollDescriptor entry{};
    entry.fd = socket.value;
    entry.events = NativePollIn;
#ifdef _WIN32
    const int ready = WSAPoll(&entry, 1, 0);
#else
    const int ready = ::poll(&entry, 1, 0);
#endif
    return ready > 0 && (entry.revents & (POLLERR | POLLHUP)) != 0;
}
std::int64_t ReceiveRest(Socket& socket, char* buffer, std::int64_t received, std::uint64_t limit, int flags, int receiver) {
    if (received <= 0 || !ReceivesRest(socket, flags)) return received;
    const int hostFlags = NativeReceiveFlags((flags & ~GuestWaitAll) | GuestDontWait, socket.type);
    while (static_cast<std::uint64_t>(received) < limit && !AtUrgentMark(socket)) {
        if (WaitForTransfer(socket, false, flags, receiver, true) || ReceiveEnded(socket)) break;
        int queued = 0;
        if (QueuedBytes(socket, queued) || (queued == 0 && HungUp(socket))) break;
        const std::int64_t more = CountReceive(socket, flags, [&] {
            return ::recv(socket.value, buffer + received, static_cast<int>(limit - static_cast<std::uint64_t>(received)), hostFlags);
        });
        if (more == 0) break;
        if (more > 0) received += more;
        else if (NativeError() != 35) {
#ifndef _WIN32
            KeepReceiveError(socket);
#endif
            break;
        }
    }
    return received;
}
#ifdef _WIN32
bool DatagramQueued(const Socket& socket) {
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(socket.value, &readable);
    timeval none{};
    return ::select(0, &readable, nullptr, nullptr, &none) > 0;
}
#endif
int UnnamedAddress(void* address, std::uint32_t* length) {
    const unsigned char bytes[16] = {16, GuestUnix};
    *length = std::min<std::uint32_t>(*length, sizeof(bytes));
    std::memcpy(address, bytes, *length);
    return 0;
}
}

static int StatForwarded(int descriptor, FileStat* status) {
    std::shared_ptr<void> owner;
    std::uintptr_t native = 0;
    if (!KernelFindSocketNative_nid_no_patch(descriptor, &owner, &native)) return 9;
    const unsigned shut = static_cast<const KernelSocketPoll::NativeOwner*>(owner.get())->shutdownFlags.load();
    int available = 0;
    if ((shut & KernelSocketPoll::ReceiveShut) == 0 && ioctl_nid_postfix(descriptor, 0x4004667f, &available) != 0) available = 0;
    int sendBuffer = 0;
    std::uint32_t size = sizeof(sendBuffer);
    if (getsockopt_nid_postfix(descriptor, 0xffff, 0x1001, &sendBuffer, &size) != 0) sendBuffer = 0;
    bool peerClosed = false;
    if ((shut & KernelSocketPoll::ReceiveShut) == 0 && available == 0) {
#ifdef _WIN32
        WSAPOLLFD entry{static_cast<NativeSocket>(native), POLLRDNORM, 0};
        peerClosed = WSAPoll(&entry, 1, 0) > 0 && (entry.revents & POLLHUP) != 0;
#elif defined(__APPLE__)
        pollfd entry{static_cast<NativeSocket>(native), POLLIN, 0};
        char byte;
        int type = 0;
        std::uint32_t typeSize = sizeof(type);
        peerClosed = getsockopt_nid_postfix(descriptor, 0xffff, 0x1008, &type, &typeSize) == 0 && type == 1 && ::poll(&entry, 1, 0) > 0 &&
            (entry.revents & POLLIN) != 0 && ::recv(entry.fd, &byte, 1, MSG_PEEK | MSG_DONTWAIT) == 0;
#else
        pollfd entry{static_cast<NativeSocket>(native), POLLIN | POLLRDHUP, 0};
        peerClosed = ::poll(&entry, 1, 0) > 0 && (entry.revents & POLLRDHUP) != 0;
#endif
    }
    *status = FileStat{};
    status->st_mode = 0140000;
    if (((shut & KernelSocketPoll::ReceiveShut) == 0 && !peerClosed) || available > 0) status->st_mode |= 0444;
    if ((shut & KernelSocketPoll::SendShut) == 0) status->st_mode |= 0222;
    status->st_size = available;
    status->st_blksize = static_cast<std::uint32_t>(sendBuffer);
    return 0;
}

int GuestSockets::Stat(int descriptor, FileStat* status) {
    if (ForwardsFor(descriptor).forwards != nullptr) return StatForwarded(descriptor, status);
    std::shared_ptr<Socket> socket;
    std::uint32_t inode = 0;
    {
        std::lock_guard lock(socketsMutex);
        const auto found = sockets.find(descriptor);
        if (found == sockets.end()) return 9;
        socket = found->second;
        if (socket->family == GuestUnix && socket->inode == 0) socket->inode = ++lastUnixInode != 0 ? lastUnixInode : ++lastUnixInode;
        inode = socket->inode;
    }
    bool receiveShut = false;
    bool sendShut = false;
    int sendBuffer = 0;
    {
        std::lock_guard lock(socket->modeMutex);
        receiveShut = socket->receiveShut;
        sendShut = socket->sendShut;
        sendBuffer = GuestSockets::SendBufferSize(socket->options, socket->family, socket->type);
    }
    std::int64_t available = 0;
#ifdef _WIN32
    unsigned long count = 0;
    if (!receiveShut && ioctlsocket(socket->value, FIONREAD, &count) == 0) available = static_cast<std::int64_t>(count);
#else
    int count = 0;
    if (!receiveShut && QueuedBytes(*socket, count) == 0) available = count;
#endif
    bool peerClosed = false;
    if (!receiveShut && available == 0) {
#ifdef _WIN32
        WSAPOLLFD entry{socket->value, POLLRDNORM, 0};
        peerClosed = WSAPoll(&entry, 1, 0) > 0 && (entry.revents & POLLHUP) != 0;
#elif defined(__APPLE__)
        pollfd entry{socket->value, POLLIN, 0};
        char byte;
        peerClosed = socket->type == 1 && ::poll(&entry, 1, 0) > 0 && (entry.revents & POLLIN) != 0 &&
                     ::recv(socket->value, &byte, 1, MSG_PEEK | MSG_DONTWAIT) == 0;
#else
        pollfd entry{socket->value, POLLIN | POLLRDHUP, 0};
        peerClosed = ::poll(&entry, 1, 0) > 0 && (entry.revents & POLLRDHUP) != 0;
#endif
    }
    *status = FileStat{};
    if (socket->family == GuestUnix) {
        status->st_dev = NoDevice;
        status->st_ino = inode;
    }
    status->st_mode = 0140000;
    if ((!receiveShut && !peerClosed) || available > 0) status->st_mode |= 0444;
    if (!sendShut) status->st_mode |= 0222;
    status->st_size = available;
    status->st_blksize = static_cast<std::uint32_t>(sendBuffer);
    return 0;
}

namespace {
#ifdef __APPLE__
int QueryHostEvent(int descriptor, short filter, struct kevent& ready, const char* kind) {
    const auto fail = [&](int error) {
        throw std::runtime_error(std::string("kevent: querying ") + kind + " " + std::to_string(descriptor) + " failed, host errno " + std::to_string(error));
    };
    const int queue = ::kqueue();
    if (queue < 0) fail(errno);
    struct Queue {
        int descriptor;
        ~Queue() { ::close(descriptor); }
    } query{queue};
    if (::fcntl(queue, F_SETFD, FD_CLOEXEC) < 0) fail(errno);
    struct kevent interest{};
    EV_SET(&interest, static_cast<std::uintptr_t>(descriptor), filter, EV_ADD, 0, 0, nullptr);
    const timespec timeout{};
    int count;
    do {
        count = ::kevent(queue, &interest, 1, &ready, 1, &timeout);
    } while (count < 0 && errno == EINTR);
    if (count < 0) fail(errno);
    if (count > 0 && (ready.flags & EV_ERROR)) fail(static_cast<int>(ready.data));
    return count;
}
#endif

std::int64_t ListenQueueLength(NativeSocket socket) {
#ifdef __linux__
    tcp_info info{};
    socklen_t length = sizeof(info);
    if (getsockopt(socket, IPPROTO_TCP, TCP_INFO, &info, &length) == 0 && length >= offsetof(tcp_info, tcpi_unacked) + sizeof(info.tcpi_unacked))
        return info.tcpi_unacked;
#elif defined(__APPLE__)
    struct kevent ready{};
    return QueryHostEvent(socket, EVFILT_READ, ready, "socket") > 0 ? ready.data : 0;
#else
    (void)socket;
#endif
    return 1;
}
#ifdef _WIN32
struct DatagramPeek {
    WSAOVERLAPPED overlapped{};
    WSAEVENT event = WSA_INVALID_EVENT;
    char buffer[65536];
};
using DatagramPeeks = KernelSocketPeek::SubmittedRecords<DatagramPeek>;
DatagramPeeks& PeekPool() {
    static auto* pool = new DatagramPeeks();
    return *pool;
}
std::int64_t NextDatagramSize(const Socket& socket, std::int64_t queued) {
    auto& pool = PeekPool();
    auto* slot = pool.Acquire([](DatagramPeek& peek) { return HasOverlappedIoCompleted(&peek.overlapped); }, [](DatagramPeek& peek) {
        if (peek.event == WSA_INVALID_EVENT) peek.event = WSACreateEvent();
        return peek.event != WSA_INVALID_EVENT;
    });
    if (!slot) return queued;
    auto& peek = slot->record;
    WSAResetEvent(peek.event);
    peek.overlapped = WSAOVERLAPPED{};
    peek.overlapped.hEvent = peek.event;
    WSABUF buffer{sizeof(peek.buffer), peek.buffer};
    DWORD received = 0;
    DWORD flags = MSG_PEEK;
    std::int64_t size = queued;
    bool submitted = false;
    if (WSARecv(socket.value, &buffer, 1, &received, &flags, &peek.overlapped, nullptr) == 0) {
        size = received;
    } else if (WSAGetLastError() == WSA_IO_PENDING) {
        submitted = true;
        CancelIoEx(reinterpret_cast<HANDLE>(socket.value), &peek.overlapped);
        size = WSAGetOverlappedResult(socket.value, &peek.overlapped, &received, FALSE, &flags) ? received : 0;
    }
    pool.Release(slot, submitted);
    return size;
}
#endif
}

bool GuestSockets::Ready(int descriptor, bool write, std::int64_t* data, bool* eof) {
    const auto socket = Borrow(descriptor);
    if (!socket && !write) return PipeReadState(descriptor, data, eof) && (*data > 0 || *eof);
    if (!socket) {
        bool writable = false;
        return PipeWriteState(descriptor, data, eof, &writable) && (writable || *eof);
    }
    const bool sendShut = write && [&] {
        std::lock_guard lock(socket->modeMutex);
        return socket->sendShut;
    }();
    if (!write && ReceiveEnded(*socket) && !Listening(*socket)) {
        *data = 0;
        *eof = true;
        return true;
    }
#ifdef _WIN32
    WSAPOLLFD entry{socket->value, static_cast<SHORT>(write ? POLLWRNORM : POLLRDNORM), 0};
    if (GuestSockets::PollWithRefusals(&entry, 1, 0) <= 0 && !sendShut) return false;
    if (write && socket->type == 1 && socket->family != GuestUnix && (entry.revents & POLLERR) == 0) entry.revents = static_cast<SHORT>(entry.revents & ~POLLHUP);
#elif defined(__APPLE__)
    pollfd entry{socket->value, static_cast<short>(write ? POLLOUT : POLLIN), 0};
    if (::poll(&entry, 1, 0) <= 0 && !sendShut) return false;
    if (!write && socket->type == 1 && (entry.revents & POLLIN)) {
        char byte;
        if (::recv(socket->value, &byte, 1, MSG_PEEK | MSG_DONTWAIT) == 0) entry.revents |= POLLHUP;
    }
#else
    pollfd entry{socket->value, static_cast<short>(write ? POLLOUT : (POLLIN | POLLRDHUP)), 0};
    if (::poll(&entry, 1, 0) <= 0 && !sendShut) return false;
    if (!write && (entry.revents & POLLRDHUP)) entry.revents |= POLLHUP;
#endif
    *eof = sendShut || (entry.revents & (POLLHUP | POLLERR)) != 0;
    *data = 0;
    if (write) {
        int size = 0;
        socklen_t length = sizeof(size);
        if (getsockopt(socket->value, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<char*>(&size), &length) == 0) *data = size;
#ifdef __linux__
        int queued = 0;
        if (*data > 0 && ::ioctl(socket->value, SIOCOUTQ, &queued) == 0) *data = std::max<std::int64_t>(0, *data - queued);
#elif defined(__APPLE__)
        struct kevent ready{};
        *data = QueryHostEvent(socket->value, EVFILT_WRITE, ready, "socket") > 0 ? ready.data : 0;
#endif
    } else if (Listening(*socket)) {
        *data = ListenQueueLength(socket->value);
    } else {
#ifdef _WIN32
        unsigned long available = 0;
        if (ioctlsocket(socket->value, FIONREAD, &available) == 0) *data = static_cast<std::int64_t>(available);
        if (socket->type == 2 && available != 0) *data = NextDatagramSize(*socket, *data);
#else
        int available = 0;
        if (QueuedBytes(*socket, available) == 0) *data = available;
#endif
    }
    return true;
}

#ifdef _WIN32
std::weak_ptr<const void> GuestSockets::Identity(int descriptor) {
    std::lock_guard lock(socketsMutex);
    const auto found = sockets.find(descriptor);
    return found == sockets.end() ? std::weak_ptr<const void>{} : std::weak_ptr<const void>(found->second);
}

bool GuestSockets::MeasureTraffic(int descriptor, bool write, Traffic& traffic) {
    std::shared_ptr<Socket> socket;
    {
        std::lock_guard lock(socketsMutex);
        const auto found = sockets.find(descriptor);
        if (found == sockets.end()) return false;
        socket = found->second;
    }
    if (write) {
        traffic.refusedSends = socket->refusedSends.load();
        const auto peer = SequencedPair(*socket) ? socket->peer.lock() : nullptr;
        if (peer) {
            traffic.arrived = peer->arrivals.Taken();
            traffic.unsizedReceives = peer->unsizedReceives.load();
        }
        return true;
    }
    traffic.settled = socket->arrivals.Measure([&] {
        traffic.unsizedReceives = socket->unsizedReceives.load();
        if (Listening(*socket)) return static_cast<std::uint64_t>(ListenQueueLength(socket->value));
        unsigned long queued = 0;
        return ioctlsocket(socket->value, FIONREAD, &queued) == 0 ? static_cast<std::uint64_t>(queued) : std::uint64_t{0};
    }, traffic.arrived);
    return true;
}
#endif

bool GuestSockets::PipeReadState(int descriptor, std::int64_t* data, bool* eof) {
#ifdef _WIN32
    ACCESS_MASK access = 0;
    PipeLocalInformation pipe{};
    if (!QueryPipe(descriptor, "kevent", access, pipe) || !(access & FILE_READ_DATA)) return false;
    *data = pipe.readDataAvailable;
    *eof = pipe.state == PipeClosingState;
#else
    if (!IsPipe(descriptor, 0) || (::fcntl(descriptor, F_GETFL) & O_ACCMODE) == O_WRONLY) return false;
    pollfd entry{descriptor, POLLIN, 0};
    int available = 0;
    if (!PollPipeNow(entry) || ::ioctl(descriptor, FIONREAD, &available) != 0)
        throw std::runtime_error("kevent: querying pipe descriptor " + std::to_string(descriptor) + " failed");
    *data = available;
    *eof = (entry.revents & POLLHUP) != 0;
#endif
    return true;
}

#ifdef _WIN32
bool GuestSockets::PipeWriteSpace(void* handle, std::int64_t* space, bool* closed) {
    ACCESS_MASK access = 0;
    PipeLocalInformation pipe{};
    if (!QueryPipeHandle(handle, "write", access, pipe) || !(access & FILE_WRITE_DATA)) return false;
    *space = pipe.writeQuotaAvailable;
    *closed = pipe.state == PipeClosingState;
    return true;
}
#endif

bool GuestSockets::PipeWriteState(int descriptor, std::int64_t* data, bool* eof, bool* writable) {
#ifdef _WIN32
    ACCESS_MASK access = 0;
    PipeLocalInformation pipe{};
    if (!QueryPipe(descriptor, "kevent", access, pipe) || !(access & FILE_WRITE_DATA)) return false;
    *eof = pipe.state == PipeClosingState;
    *writable = pipe.writeQuotaAvailable >= PipeAtomicBytes;
    *data = *eof ? 0 : pipe.writeQuotaAvailable;
#elif defined(__linux__)
    if (!IsPipe(descriptor, 0) || (::fcntl(descriptor, F_GETFL) & O_ACCMODE) == O_RDONLY) return false;
    pollfd entry{descriptor, POLLOUT, 0};
    int queued = 0;
    const int capacity = ::fcntl(descriptor, F_GETPIPE_SZ);
    if (!PollPipeNow(entry) || ::ioctl(descriptor, FIONREAD, &queued) != 0 || capacity < 0)
        throw std::runtime_error("kevent: querying pipe descriptor " + std::to_string(descriptor) + " failed");
    *eof = (entry.revents & POLLERR) != 0;
    *writable = (entry.revents & POLLOUT) != 0;
    *data = *eof ? 0 : std::max<std::int64_t>(0, capacity - queued);
#elif defined(__APPLE__)
    if (!IsPipe(descriptor, 0) || (::fcntl(descriptor, F_GETFL) & O_ACCMODE) == O_RDONLY) return false;
    char path[MAXPATHLEN];
    if (::fcntl(descriptor, F_GETPATH, path) >= 0) NotImplemented_nid_no_patch(__func__);
    if (errno != EBADF)
        throw std::runtime_error("kevent: identifying pipe descriptor " + std::to_string(descriptor) + " failed, host errno " + std::to_string(errno));
    struct kevent ready{};
    const int count = QueryHostEvent(descriptor, EVFILT_WRITE, ready, "pipe descriptor");
    *eof = count > 0 && (ready.flags & EV_EOF) != 0;
    *writable = count > 0 && !*eof;
    *data = *writable ? ready.data : 0;
#else
    if (!IsPipe(descriptor, 0) || (::fcntl(descriptor, F_GETFL) & O_ACCMODE) == O_RDONLY) return false;
    NotImplemented_nid_no_patch("kevent: EVFILT_WRITE on a pipe on macOS");
#endif
    return true;
}

int GuestSockets::Poll(KernelSocketPoll::Entry* entries, int count, int timeoutMilliseconds) {
    std::vector<std::shared_ptr<Socket>> held;
    std::vector<NativePollDescriptor> native;
#ifdef _WIN32
    constexpr short NativeReadable = POLLRDNORM;
    constexpr short NativeUrgent = POLLRDBAND;
    constexpr short NativeWritable = POLLWRNORM;
#else
    constexpr short NativeReadable = POLLIN;
    constexpr short NativeUrgent = POLLPRI;
    constexpr short NativeWritable = POLLOUT;
#endif
    std::vector<int> readers;
    for (int index = 0; index < count; ++index) {
        auto socket = Find(entries[index].descriptor);
        if (!socket) return -9;
        NativePollDescriptor request{};
        request.fd = socket->value;
        if (entries[index].events & KernelSocketPoll::Readable) {
            request.events = static_cast<short>(request.events | NativeReadable);
            readers.push_back(entries[index].descriptor);
        }
        if (entries[index].events & KernelSocketPoll::Urgent) request.events = static_cast<short>(request.events | NativeUrgent);
        if (entries[index].events & KernelSocketPoll::Writable) request.events = static_cast<short>(request.events | NativeWritable);
        native.push_back(request);
        held.push_back(std::move(socket));
    }
    if (native.empty()) return 0;
    const auto shutReader = [&](int index) {
        return (entries[index].events & KernelSocketPoll::Readable) != 0 && ReceiveEnded(*held[static_cast<std::size_t>(index)]);
    };
    const ReadWatch watch(readers);
    if (!readers.empty()) {
        NativePollDescriptor request{};
        request.fd = ThreadWaker().value;
        request.events = NativeReadable;
        native.push_back(request);
    }
    for (int index = 0; index < count; ++index)
        if (shutReader(index)) timeoutMilliseconds = 0;
#ifdef __APPLE__
    const bool waitsForUrgent = std::any_of(entries, entries + count, [](const auto& entry) { return (entry.events & KernelSocketPoll::Urgent) != 0; });
#else
    constexpr bool waitsForUrgent = false;
#endif
    const int step = waitsForUrgent ? 1 : SocketCloseCheckMilliseconds;
    std::vector<bool> urgent(waitsForUrgent ? held.size() : 0);
    const auto probeUrgent = [&] {
        bool any = false;
        for (std::size_t index = 0; index < held.size(); ++index) {
            urgent[index] = (entries[index].events & KernelSocketPoll::Urgent) != 0 && UrgentPending(native[index].fd);
            any = any || urgent[index];
        }
        return any;
    };
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMilliseconds < 0 ? 0 : timeoutMilliseconds);
    int result = 0;
    for (;;) {
        for (std::size_t index = 0; index < held.size(); ++index) {
            const auto current = Find(entries[index].descriptor);
            if (current == held[index]) continue;
            if (current || DescriptorIsOpen_nid_no_patch(entries[index].descriptor)) {
                entries[index].revents = KernelSocketPoll::Unknown;
                return 0;
            }
            return -9;
        }
        const bool urgentPending = waitsForUrgent && probeUrgent();
        int slice = step;
        if (urgentPending) slice = 0;
        else if (timeoutMilliseconds >= 0) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
            slice = static_cast<int>(std::clamp<long long>(left, 0, step));
        }
#ifdef __linux__
        for (std::size_t index = 0; index < held.size(); ++index)
            native[index].fd = NeverConnectedStream(*held[index]) && !ReceiveShut(*held[index]) ? -1 : held[index]->value;
#endif
#ifdef _WIN32
        result = GuestSockets::PollWithRefusals(native.data(), native.size(), slice);
#else
        result = ::poll(native.data(), static_cast<nfds_t>(native.size()), slice);
#endif
        if (result < 0) return -NativeError();
        if (urgentPending) {
            for (std::size_t index = 0; index < held.size(); ++index) {
                if (!urgent[index]) continue;
                if (native[index].revents == 0) ++result;
                native[index].revents = static_cast<short>(native[index].revents | NativeUrgent);
            }
        }
        for (std::size_t index = 0; index < held.size(); ++index) {
            const auto current = Find(entries[index].descriptor);
            if (current == held[index]) continue;
            if (current || DescriptorIsOpen_nid_no_patch(entries[index].descriptor)) {
                entries[index].revents = KernelSocketPoll::Unknown;
                return result;
            }
            return -9;
        }
        if (result != 0 || (timeoutMilliseconds >= 0 && std::chrono::steady_clock::now() >= deadline)) break;
    }
    if (!readers.empty() && native[static_cast<std::size_t>(count)].revents != 0) DrainWaker(native[static_cast<std::size_t>(count)].fd);
    int ready = 0;
    for (int index = 0; index < count; ++index) {
#ifdef __APPLE__
        const auto& polled = native[static_cast<std::size_t>(index)];
        short events = ClosedStreamEvents(entries[index].descriptor, polled.revents, polled.events);
        if (waitsForUrgent && urgent[static_cast<std::size_t>(index)]) events = static_cast<short>(events | NativeUrgent);
        if (events & POLLHUP) events = static_cast<short>(events | (polled.events & NativeWritable));
#else
        const short events = native[static_cast<std::size_t>(index)].revents;
#endif
        short revents = 0;
        if ((events & NativeReadable) || shutReader(index)) revents = static_cast<short>(revents | KernelSocketPoll::Readable);
        if (events & NativeUrgent) revents = static_cast<short>(revents | KernelSocketPoll::Urgent);
        if (events & NativeWritable) revents = static_cast<short>(revents | KernelSocketPoll::Writable);
        if (events & (POLLERR | POLLNVAL)) revents = static_cast<short>(revents | KernelSocketPoll::Error);
        if (events & POLLHUP) revents = static_cast<short>(revents | KernelSocketPoll::HangUp);
#ifdef _WIN32
        if (SequencedPeerGone(*held[static_cast<std::size_t>(index)])) revents = static_cast<short>(revents | KernelSocketPoll::HangUp);
#endif
        entries[index].revents = revents;
        if (revents != 0) ++ready;
    }
    return ready;
}

extern "C" bool KernelSocketUrgentPending_nid_no_patch(std::uintptr_t native) {
    return UrgentPending(native);
}

extern "C" bool KernelLookupSocketNative_nid_no_patch(int descriptor, std::shared_ptr<void>* owner, std::uintptr_t* native) {
    if (auto socket = Find(descriptor)) {
        *native = static_cast<std::uintptr_t>(socket->value);
        *owner = std::static_pointer_cast<KernelSocketPoll::NativeOwner>(std::move(socket));
        return true;
    }
    return KernelFindSocketNative_nid_no_patch(descriptor, owner, native);
}

#ifdef __linux__
extern "C" bool KernelSocketNeverConnected_nid_no_patch(int descriptor) {
    const auto socket = Find(descriptor);
    if (!socket || !NeverConnectedStream(*socket)) return false;
    std::lock_guard lock(socket->modeMutex);
    return !socket->receiveShut;
}
#endif

int APS5_VABI sockatmark_nid_postfix(int descriptor) {
    std::shared_ptr<void> owner;
    std::uintptr_t native = 0;
    if (!KernelLookupSocketNative_nid_no_patch(descriptor, &owner, &native))
        return Fail(descriptor >= 0 && DescriptorIsOpen_nid_no_patch(descriptor) ? 25 : 9);
    const auto socket = static_cast<NativeSocket>(native);
    int type = 0;
#ifdef _WIN32
    int length = sizeof(type);
    if (::getsockopt(socket, SOL_SOCKET, SO_TYPE, reinterpret_cast<char*>(&type), &length) != 0) return Fail(NativeError());
#else
    socklen_t length = sizeof(type);
    if (::getsockopt(socket, SOL_SOCKET, SO_TYPE, &type, &length) != 0) return Fail(NativeError());
#endif
    if (type == SOCK_DGRAM) return 0;
#ifdef _WIN32
    unsigned long atmark = 0;
    if (::ioctlsocket(socket, SIOCATMARK, &atmark) != 0) return Fail(NativeError());
    return atmark == 0;
#else
    int atmark = 0;
    if (::ioctl(socket, SIOCATMARK, &atmark) != 0) return Fail(NativeError());
    return atmark != 0;
#endif
}

extern "C" bool KernelDescribeSocket_nid_no_patch(int descriptor, KernelSocketPoll::Description* description) {
    const auto socket = Find(descriptor);
    if (!socket) return false;
    std::lock_guard lock(socket->modeMutex);
    *description = {socket, static_cast<std::uintptr_t>(socket->value), socket->family, socket->type, socket->options.nonblocking};
    return true;
}

extern "C" int KernelBorrowSocketNative_nid_no_patch(std::uintptr_t native, int family, int type, bool nonblocking, std::shared_ptr<void>* owner) {
    try {
        auto socket = std::make_shared<Socket>(Invalid, family, type);
#ifdef _WIN32
        WSAPROTOCOL_INFOW information{};
        if (WSADuplicateSocketW(static_cast<NativeSocket>(native), GetCurrentProcessId(), &information) != 0) return -NativeError();
        socket->value = WSASocketW(FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO, &information, 0, WSA_FLAG_OVERLAPPED);
#else
        socket->value = ::fcntl(static_cast<NativeSocket>(native), F_DUPFD_CLOEXEC, 0);
#endif
        if (socket->value == Invalid) return -NativeError();
        socket->options.nonblocking = nonblocking;
        socket->connectStarted = PeerConnected(*socket);
        socket->externalPeer = true;
        const int number = Install(socket);
        if (number < 0) return -*__error_nid_postfix();
        *owner = std::static_pointer_cast<KernelSocketPoll::NativeOwner>(std::move(socket));
        return number;
    } catch (const std::bad_alloc&) {
        return -12;
    }
}

extern "C" void KernelNoteSocketConnect_nid_no_patch(int descriptor, const std::shared_ptr<void>* owner) {
    const auto socket = Find(descriptor);
    if (!socket || static_cast<KernelSocketPoll::NativeOwner*>(socket.get()) != owner->get()) return;
    std::lock_guard lock(socket->modeMutex);
    socket->connectStarted = true;
}

extern "C" bool KernelReleaseBorrowedSocket_nid_no_patch(int descriptor, const std::shared_ptr<void>* owner) {
    std::shared_ptr<Socket> released;
    {
        std::lock_guard lock(socketsMutex);
        const auto found = sockets.find(descriptor);
        if (found == sockets.end() || static_cast<KernelSocketPoll::NativeOwner*>(found->second.get()) != owner->get()) return false;
        released = std::move(found->second);
        sockets.erase(found);
        closeOnExecDescriptors.erase(descriptor);
        MarkReleasing(descriptor);
    }
    EqueueDescriptorClosed(descriptor);
    ReleaseMarkedNumber(descriptor);
    return true;
}

extern "C" void KernelListSockets_nid_no_patch(std::vector<int>* descriptors) {
    std::lock_guard lock(socketsMutex);
    for (const auto& [descriptor, socket] : sockets) descriptors->push_back(descriptor);
}

extern "C" {
int APS5_VABI fcntl_nid_postfix(int descriptor, int command, ...) {
    const auto type = File::FcntlArgumentOf(command);
    std::intptr_t argument = 0;
    if (type != File::FcntlArgument::None) {
#ifdef _WIN32
        __builtin_sysv_va_list arguments;
        __builtin_sysv_va_start(arguments, command);
        argument = type == File::FcntlArgument::Int ? __builtin_va_arg(arguments, int)
                                                    : reinterpret_cast<std::intptr_t>(__builtin_va_arg(arguments, void*));
        __builtin_sysv_va_end(arguments);
#else
        std::va_list arguments;
        va_start(arguments, command);
        argument = type == File::FcntlArgument::Int ? va_arg(arguments, int)
                                                    : reinterpret_cast<std::intptr_t>(va_arg(arguments, void*));
        va_end(arguments);
#endif
    }
    if (!GuestSockets::IsOpen(descriptor)) {
        int result = 0;
        int netError = 0;
        if (KernelControlSocketStatus_nid_no_patch(descriptor, command, static_cast<int>(argument), &result, &netError)) {
            return netError == 0 ? result : Fail(netError);
        }
        return File::Fcntl(descriptor, command, argument);
    }
    if (command == 0) return DuplicateSocket_nid_no_patch(descriptor, static_cast<int>(argument));
    if (command == 17) return Fail(45);
    if (command == 10) return dup2_nid_postfix(descriptor, static_cast<int>(argument));
    if (command == 18) return DuplicateSocket_nid_no_patch(descriptor, 0);
    const auto socket = Lookup(descriptor);
    if (!socket) return -1;
    std::lock_guard lock(socket->modeMutex);
    if (command == 1) {
        std::lock_guard registry(socketsMutex);
        return closeOnExecDescriptors.count(descriptor) != 0 ? 1 : 0;
    }
    if (command == 2) {
        const int flags = static_cast<int>(argument);
        std::lock_guard registry(socketsMutex);
        if ((flags & 1) != 0) closeOnExecDescriptors.insert(descriptor);
        else closeOnExecDescriptors.erase(descriptor);
        return 0;
    }
    if (command == 3) return 2 | (socket->options.nonblocking ? 4 : 0) | socket->statusFlags;
    if (command == 4) {
        const int flags = static_cast<int>(argument);
        if ((flags & GuestPosixSharedMemoryFlag) != 0) return Fail(45);
#ifdef _WIN32
        unsigned long enabled = (flags & 4) != 0;
        if (ioctlsocket(socket->value, FIONBIO, &enabled)) return Fail(NativeError());
#else
        int enabled = (flags & 4) != 0;
        if (::ioctl(socket->value, FIONBIO, &enabled)) return Fail(NativeError());
#endif
        socket->options.nonblocking = enabled != 0;
        socket->statusFlags = flags & GuestKeptStatusFlags;
        return 0;
    }
    if ((command >= 7 && command <= 9) || (command >= 11 && command <= 13) || command == 15 || command == 16) return Fail(9);
    return Fail(22);
}
int APS5_VABI _fcntl_nid_postfix(int descriptor, int command, ...) {
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, command);
    const auto argument = __builtin_va_arg(arguments, std::uint64_t);
    __builtin_sysv_va_end(arguments);
#else
    std::va_list arguments;
    va_start(arguments, command);
    const auto argument = va_arg(arguments, std::uint64_t);
    va_end(arguments);
#endif
    return fcntl_nid_postfix(descriptor, command, argument);
}
int APS5_VABI setsockopt_nid_postfix(int descriptor, int level, int option,
                                    const void* value, std::uint32_t length) {
    if (!value && length != 0) return Fail(14);
    if (static_cast<std::int32_t>(length) < 0) return Fail(22);
    int netError = 0;
    if (!GuestSockets::IsOpen(descriptor) && KernelSetSocketOption_nid_no_patch(descriptor, level, option, value, length, &netError)) {
        return netError == 0 ? 0 : Fail(netError);
    }
    const auto socket = Lookup(descriptor);
    if (!socket) return -1;
    if (socket->family == GuestUnix && socket->pairCreated && level == 0 && option == GuestLocalConnectWait) {
        if (length < sizeof(int)) return Fail(22);
        int enable = 0;
        if (!GuestCopyIn_nid_no_patch(&enable, value, sizeof(enable))) return Fail(14);
        std::lock_guard lock(socket->modeMutex);
        socket->connectWait = enable != 0;
        return 0;
    }
    if (level != 0xffff && (level != 0 || socket->family == GuestUnix) && level != 6 && level != 41) return Fail(UnsupportedLevelError(*socket, level, option, true));
    std::lock_guard lock(socket->modeMutex);
    const auto native = static_cast<std::uintptr_t>(socket->value);
    const int error = level == 0    ? GuestSockets::SetIpLevelOption(native, socket->options, socket->family == 2, socket->type == 2, option, value, length)
                      : level == 6  ? GuestSockets::SetTcpLevelOption(native, socket->options, socket->family != GuestUnix && socket->type == 1, option, value, length)
                      : level == 41 ? GuestSockets::SetIpv6LevelOption(native, socket->family == 28, option, value, length)
                                    : GuestSockets::SetSocketLevelOption(native, socket->options, socket->family, socket->type, option, value, length);
#ifdef _WIN32
    if (error == 0 && level == 0xffff && option == GuestReceiveBuffer && SequencedPair(*socket) &&
        setsockopt(socket->value, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&SequencedHostReceiveBuffer), sizeof(SequencedHostReceiveBuffer)))
        return Fail(NativeError());
#endif
    return error == 0 ? 0 : Fail(error);
}
int APS5_VABI getsockopt_nid_postfix(int descriptor, int level, int option,
                                    void* value, std::uint32_t* length) {
    std::uint32_t declared = 0;
    if (value && !GuestCopyIn_nid_no_patch(&declared, length, sizeof(declared))) return Fail(14);
    if (static_cast<std::int32_t>(declared) < 0) return Fail(22);
    if (value && !GuestCopyOut_nid_no_patch(length, &declared, sizeof(declared))) return Fail(14);
    int netError = 0;
    if (!GuestSockets::IsOpen(descriptor) && KernelGetSocketOption_nid_no_patch(descriptor, level, option, value, &declared, &netError)) {
        if (netError != 0) return Fail(netError);
        return GuestCopyOut_nid_no_patch(length, &declared, sizeof(declared)) ? 0 : Fail(14);
    }
    const auto socket = Lookup(descriptor);
    if (!socket) return -1;
    if (socket->family == GuestUnix && socket->pairCreated && level == 0 && (option == GuestLocalPeerCredentials || option == GuestLocalCredentials || option == GuestLocalConnectWait)) {
        bool connectWait = false;
        {
            std::lock_guard lock(socket->modeMutex);
            connectWait = socket->connectWait;
        }
        const int error = GuestSockets::GetLocalLevelOption(socket->peerCredentials ? &*socket->peerCredentials : nullptr, socket->type == 1, connectWait, option, value, &declared);
        if (error != 0) return Fail(error);
        return GuestCopyOut_nid_no_patch(length, &declared, sizeof(declared)) ? 0 : Fail(14);
    }
    if (level != 0xffff && (level != 0 || socket->family == GuestUnix) && level != 6 && level != 41) return Fail(UnsupportedLevelError(*socket, level, option, false));
    std::lock_guard lock(socket->modeMutex);
    const auto native = static_cast<std::uintptr_t>(socket->value);
    const int error = level == 0    ? GuestSockets::GetIpLevelOption(socket->options, socket->family == 2, socket->type == 2, option, value, &declared)
                      : level == 6  ? GuestSockets::GetTcpLevelOption(native, socket->options, socket->family != GuestUnix && socket->type == 1, option, value, &declared)
                      : level == 41 ? GuestSockets::GetIpv6LevelOption(native, socket->family == 28, option, value, &declared)
                                    : GuestSockets::GetSocketLevelOption(native, socket->options, socket->family, socket->type, option, value, &declared, MayLoseReset(*socket));
    if (error != 0) return Fail(error);
    return GuestCopyOut_nid_no_patch(length, &declared, sizeof(declared)) ? 0 : Fail(14);
}
int APS5_VABI socket_nid_postfix(int family, int type, int protocol) {
    const bool nonblocking = (type & GuestNonBlocking) != 0;
    const int plainType = type & ~(GuestCloseOnExec | GuestNonBlocking);
    if (family != 2 && family != 28) return Fail(47);
    const int nativeType = plainType == 1 ? SOCK_STREAM : plainType == 2 ? SOCK_DGRAM : -1;
    const int expectedProtocol = plainType == 1 ? 6 : 17;
    const bool inetKnowsType = plainType == 3;
    if (nativeType == -1) return Fail(protocol == 0 && plainType != 0 && !inetKnowsType ? 41 : 43);
    if (protocol != 0 && protocol != expectedProtocol) return Fail(43);
#ifdef _WIN32
    static const int startup = [] { WSADATA data{}; return WSAStartup(MAKEWORD(2, 2), &data); }();
    if (startup) return Fail(5);
#endif
    const auto native = ::socket(family == 2 ? AF_INET : AF_INET6, nativeType, protocol);
    if (native == Invalid) return Fail(NativeError());
    Socket guard(native, family, plainType);
    const int ipv6Only = 1;
    if (family == 28 && ::setsockopt(native, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&ipv6Only), sizeof(ipv6Only)))
        return Fail(NativeError());
#ifdef _WIN32
    BOOL reportUnreachable = FALSE;
    DWORD returned = 0;
    if (nativeType == SOCK_DGRAM && WSAIoctl(native, SIO_UDP_CONNRESET, &reportUnreachable, sizeof(reportUnreachable), nullptr, 0,
            &returned, nullptr, nullptr) != 0)
        return Fail(NativeError());
#endif
    try {
        auto socket = std::make_shared<Socket>(native, family, plainType);
        guard.value = Invalid;
        if (family == 28) socket->options.tcpMaximumSegment = 1220;
        if (nonblocking && SetNonBlocking(*socket)) return -1;
        const int number = Install(std::move(socket));
        if (number >= 0 && (type & GuestCloseOnExec) != 0) {
            std::lock_guard registry(socketsMutex);
            closeOnExecDescriptors.insert(number);
        }
        return number;
    } catch (const std::bad_alloc&) {
        return Fail(12);
    }
}
int APS5_VABI __sys_socketex_nid_postfix(const char* name, int family, int type, int protocol) {
    static_cast<void>(name);
    return socket_nid_postfix(family, type, protocol);
}
int APS5_VABI socketpair_nid_postfix(int family, int type, int protocol, int* descriptors) {
    const bool nonblocking = (type & GuestNonBlocking) != 0;
    const int plainType = type & ~(GuestCloseOnExec | GuestNonBlocking);
    if (family != GuestUnix && family != 2 && family != 28) return Fail(47);
    if (plainType == 0) return Fail(43);
    if (family != GuestUnix) {
        if (plainType != 1 && plainType != 2) return Fail(41);
        return Fail(protocol == 0 || protocol == (plainType == 1 ? 6 : 17) ? 45 : 43);
    }
    if (protocol != 0) return Fail(43);
    if (plainType != 1 && plainType != 2 && plainType != 5) return Fail(41);
    NativeSocket native[2];
    if (const int error = NativePair(plainType, native)) return Fail(error);
    Socket firstGuard(native[0], GuestUnix, plainType);
    Socket secondGuard(native[1], GuestUnix, plainType);
    try {
        auto first = std::make_shared<Socket>(native[0], GuestUnix, plainType);
        firstGuard.value = Invalid;
        auto second = std::make_shared<Socket>(native[1], GuestUnix, plainType);
        secondGuard.value = Invalid;
        first->peer = second;
        second->peer = first;
        first->connectStarted = true;
        second->connectStarted = true;
        first->pairCreated = true;
        second->pairCreated = true;
        if (plainType != 2) {
            const auto credentials = CurrentCredentials();
            first->peerCredentials = credentials;
            second->peerCredentials = credentials;
        }
        if (nonblocking && (SetNonBlocking(*first) || SetNonBlocking(*second))) return -1;
        const int firstDescriptor = Install(std::move(first));
        if (firstDescriptor < 0) return -1;
        const int secondDescriptor = Install(std::move(second));
        if (secondDescriptor < 0) {
            const int error = *__error_nid_postfix();
            GuestSockets::Close(firstDescriptor);
            return Fail(error);
        }
        struct InstalledPair {
            int first;
            int second;
            bool release = true;
            ~InstalledPair() {
                if (!release) return;
                const int error = *__error_nid_postfix();
                for (const int number : {first, second}) {
                    try {
                        GuestSockets::Close(number);
                    } catch (...) {
                    }
                }
                *__error_nid_postfix() = error;
            }
        } installedPair{firstDescriptor, secondDescriptor};
        const int installed[2] = {firstDescriptor, secondDescriptor};
        if (!GuestCopyOut_nid_no_patch(descriptors, installed, sizeof(installed))) return Fail(14);
        if ((type & GuestCloseOnExec) != 0) {
            std::lock_guard registry(socketsMutex);
            closeOnExecDescriptors.insert(firstDescriptor);
            closeOnExecDescriptors.insert(secondDescriptor);
        }
        installedPair.release = false;
        return 0;
    } catch (const std::bad_alloc&) {
        return Fail(12);
    }
}
static bool ListenerShut(Socket& socket) {
    std::lock_guard lock(socket.modeMutex);
    return socket.listenerShut;
}
#ifdef _WIN32
static int ConnectFailure(Socket& socket) {
    std::lock_guard lock(socket.modeMutex);
    if (socket.connecting) {
        int pending = 0;
        int size = sizeof(pending);
        if (::getsockopt(socket.value, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&pending), &size) == 0 && pending != 0) {
            socket.connecting = false;
            socket.connectFailure = GuestSockets::GuestErrorFromHost(WSAECONNREFUSED);
        }
    }
    return socket.connectFailure;
}
static int NoteConnectError(Socket& socket) {
    const int host = WSAGetLastError();
    const int error = ConnectError();
    std::lock_guard lock(socket.modeMutex);
    socket.connecting = host == WSAEWOULDBLOCK || (socket.connecting && host == WSAEALREADY);
    return error;
}
static bool SetNonBlockingByGuest(Socket& socket) {
    std::lock_guard lock(socket.modeMutex);
    return socket.options.nonblocking;
}
static int SetHostNonBlocking(const Socket& socket, unsigned long nonblocking) {
    return ::ioctlsocket(socket.value, FIONBIO, &nonblocking);
}
static int WaitForConnect(const Socket& socket) {
    int ready = 0;
    while (ready == 0) {
        fd_set writable;
        fd_set failed;
        FD_ZERO(&writable);
        FD_ZERO(&failed);
        FD_SET(socket.value, &writable);
        FD_SET(socket.value, &failed);
        const timeval slice{0, SocketCloseCheckMilliseconds * 1000};
        ready = ::select(0, nullptr, &writable, &failed, &slice);
        if (ready == 0) TimedWait::ReapDeliveryDrain();
    }
    int error = 0;
    int size = sizeof(error);
    if (ready < 0 || ::getsockopt(socket.value, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) != 0) return ::WSAGetLastError();
    return error;
}
static int ConnectStream(Socket& socket, const sockaddr* address, socklen_t size) {
    int error = 0;
    bool waits = false;
    {
        std::lock_guard lock(socket.modeMutex);
        waits = !socket.options.nonblocking && SetHostNonBlocking(socket, 1) == 0;
        if (waits && ::connect(socket.value, address, size) != 0) error = ::WSAGetLastError();
    }
    if (!waits) return ::connect(socket.value, address, size);
    if (error == WSAEWOULDBLOCK) error = WaitForConnect(socket);
    {
        std::lock_guard lock(socket.modeMutex);
        if (!socket.options.nonblocking) static_cast<void>(SetHostNonBlocking(socket, 0));
    }
    ::WSASetLastError(error);
    return error == 0 ? 0 : -1;
}
static SOCKET AcceptCounted(Socket& listener, sockaddr* peer, socklen_t* size) {
    ArrivalCount::Transfer transfer(listener.arrivals);
    const auto native = ::accept(listener.value, peer, size);
    if (native != Invalid) transfer.Took(1);
    return native;
}
static SOCKET AcceptStream(Socket& listener, sockaddr* peer, socklen_t* size) {
    if (SetNonBlockingByGuest(listener) || !Listening(listener)) return AcceptCounted(listener, peer, size);
    NativePollDescriptor entry{};
    entry.fd = listener.value;
    entry.events = POLLRDNORM;
    for (;;) {
        const bool shut = ListenerShut(listener);
        if (::WSAPoll(&entry, 1, shut ? 0 : SocketCloseCheckMilliseconds) != 0) {
            std::lock_guard taking(listener.acceptMutex);
            if (::WSAPoll(&entry, 1, 0) != 0) return AcceptCounted(listener, peer, size);
        }
        if (shut) {
            ::WSASetLastError(WSAECONNABORTED);
            return Invalid;
        }
        TimedWait::ReapDeliveryDrain();
    }
}
#elif defined(__APPLE__)
static NativeSocket AcceptStream(Socket& listener, sockaddr* peer, socklen_t* size) {
    if (NeverWaits(listener, 0) || !Listening(listener)) return ::accept(listener.value, peer, size);
    pollfd entry{listener.value, POLLIN, 0};
    for (;;) {
        const bool shut = ListenerShut(listener);
        const int ready = ::poll(&entry, 1, shut ? 0 : SocketCloseCheckMilliseconds);
        if (ready < 0 && errno != EINTR) return Invalid;
        if (ready > 0) {
            std::lock_guard taking(listener.acceptMutex);
            if (::poll(&entry, 1, 0) > 0) return ::accept(listener.value, peer, size);
        }
        if (shut && ready == 0) {
            errno = ECONNABORTED;
            return Invalid;
        }
    }
}
#endif
int APS5_VABI connect_nid_postfix(int descriptor, const void* address, std::uint32_t length) {
    if (const int error = AddressLengthError(address, length)) return Fail(error);
    std::array<unsigned char, 255> addressCopy;
    if (!GuestCopyIn_nid_no_patch(addressCopy.data(), address, length)) return Fail(14);
    address = addressCopy.data();
    if (const auto* forwards = ForwardsFor(descriptor).forwards; forwards != nullptr) {
        if (const int error = forwards->connect(descriptor, address, length)) return Fail(error);
        return 0;
    }
    const auto socket = Lookup(descriptor);
    if (!socket) return -1;
    if (socket->family != GuestUnix && socket->type == 2 && address && length >= 2 && static_cast<const unsigned char*>(address)[1] == 0
        && Disconnect(*socket) != 0)
        return -1;
    if (socket->type == 1 && Listening(*socket)) return Fail(45);
    if (socket->family == GuestUnix && socket->type != 2 && !socket->peer.expired()) return Fail(56);
    const int mapped = LongMappedDualStack(*socket, address, length);
    if (mapped < 0) return -1;
    sockaddr_storage native{};
    socklen_t size;
    if (!Address(socket->family, address, mapped ? 28 : length, native, size)) return -1;
    if (native.ss_family == AF_INET6 && IN6_IS_ADDR_UNSPECIFIED(&reinterpret_cast<sockaddr_in6&>(native).sin6_addr))
        reinterpret_cast<sockaddr_in6&>(native).sin6_addr = in6addr_loopback;
    if (socket->type == 1 && Multicast(native) && !PeerConnected(*socket)) return Fail(47);
    if (ZeroPortConnect(*socket, address, length)) return -1;
#ifdef _WIN32
    LoopbackForUnspecifiedInet(native);
    if (socket->type == 1) {
        if (const int failure = ConnectFailure(*socket)) return Fail(failure);
        RefuseClosedLoopbackAtOnce_nid_no_patch(socket->value, reinterpret_cast<const sockaddr*>(&native));
    }
#endif
    std::unique_lock lock(socket->modeMutex);
#ifdef __linux__
    if (socket->type == 1 && socket->connectFailure) return Fail(socket->connectFailure);
    const bool retried = socket->type == 1 && socket->connectStarted;
#endif
    socket->options.reportedError = 0;
    socket->options.keptError = 0;
    socket->connectStarted = true;
#ifdef __linux__
    if (socket->type == 1) {
        socket->connectPending = true;
        ++socket->connectsInHost;
    }
#endif
    if (socket->type != 2) lock.unlock();
#ifdef __linux__
    if (socket->type == 1) {
        if (const auto hook = g_connectStartForTests.load()) hook(descriptor);
    }
#endif
#ifdef _WIN32
    const bool stream = socket->type == 1 && socket->family != GuestUnix;
    const int connected = stream ? ConnectStream(*socket, reinterpret_cast<sockaddr*>(&native), size) : ::connect(socket->value, reinterpret_cast<sockaddr*>(&native), size);
#else
    const int connected = ::connect(socket->value, reinterpret_cast<sockaddr*>(&native), size);
#endif
    if (connected != 0) {
#ifdef _WIN32
        if (socket->type == 1) return Fail(NoteConnectError(*socket));
#elif defined(__APPLE__)
        if (errno == EISCONN && DroppedTcpConnection(*socket)) return Fail(61);
#endif
#ifdef __linux__
        const int host = errno;
        int error = ConnectError();
        if (socket->type == 1) {
            std::lock_guard ended(socket->modeMutex);
            --socket->connectsInHost;
            socket->connectPending = host == EINPROGRESS || host == EALREADY || host == EINTR || socket->connectsInHost > 0 || HostConnecting(socket->value);
            if (host == ECONNREFUSED || host == ECONNABORTED || host == ETIMEDOUT || host == ECONNRESET) {
                socket->connectFailure = GuestSockets::GuestErrorFromHost(ECONNREFUSED);
                if (retried) error = socket->connectFailure;
            }
        }
        return Fail(error);
#else
        return Fail(ConnectError());
#endif
    }
#ifdef _WIN32
    if (socket->type == 1) {
        std::lock_guard connected(socket->modeMutex);
        socket->connecting = false;
    }
#endif
#ifdef __linux__
    if (socket->type == 1) {
        std::lock_guard connected(socket->modeMutex);
        --socket->connectsInHost;
        socket->connectPending = socket->connectsInHost > 0;
    }
#endif
#ifdef _WIN32
    if (socket->type == 2 && socket->family != GuestUnix && !ReportUnreachable(*socket, TRUE)) return Fail(NativeError());
#endif
    if (socket->type == 2) socket->localAddressCleared = false;
    return 0;
}
#ifdef _WIN32
bool BindUnboundStream(Socket& socket) {
    if (socket.family != 2 && socket.family != 28) return false;
    sockaddr_storage name{};
    socklen_t size = sizeof(name);
    if (::getsockname(socket.value, reinterpret_cast<sockaddr*>(&name), &size) == 0 || ::WSAGetLastError() != WSAEINVAL) return false;
    sockaddr_storage wildcard{};
    wildcard.ss_family = socket.family == 2 ? AF_INET : AF_INET6;
    const socklen_t wildcardSize = socket.family == 2 ? sizeof(sockaddr_in) : sizeof(sockaddr_in6);
    return ::bind(socket.value, reinterpret_cast<sockaddr*>(&wildcard), wildcardSize) == 0;
}
#endif
int APS5_VABI listen_nid_postfix(int descriptor, int backlog) {
    if (const auto* forwards = ForwardsFor(descriptor).forwards; forwards != nullptr) {
        if (const int error = forwards->listen(descriptor, backlog)) return Fail(error);
        return 0;
    }
    const auto socket = Lookup(descriptor);
    if (!socket) return -1;
    if (socket->type != 1) return Fail(45);
#ifdef __APPLE__
    if (backlog > 0) backlog = 3 * std::min(backlog, 128) / 2 + 1;
#endif
    if (::listen(socket->value, backlog) == 0) return 0;
    int error = NativeError();
#ifdef _WIN32
    if (error == 22 && BindUnboundStream(*socket)) {
        if (::listen(socket->value, backlog) == 0) return 0;
        error = NativeError();
    }
#endif
    return Fail(error == 56 ? 22 : error);
}
int APS5_VABI accept_nid_postfix(int descriptor, void* address, std::uint32_t* length) {
    QueueReadyNotesOfWatchedKqueues(static_cast<std::uintptr_t>(descriptor));
    std::uint32_t capacity = 0;
    if (address && !GuestCopyIn_nid_no_patch(&capacity, length, sizeof(capacity))) return Fail(14);
    if (const auto* forwards = ForwardsFor(descriptor).forwards; forwards != nullptr) {
        constexpr std::uint32_t peerCapacity = 28;
        unsigned char peer[peerCapacity]{};
        auto size = peerCapacity;
        int error = 0;
        const int accepted = forwards->accept(descriptor, address ? peer : nullptr, address ? &size : nullptr, &error);
        if (accepted < 0) return Fail(error);
        const auto copied = std::min({capacity, size, peerCapacity});
        if (!address || ReportAddress(address, length, peer, copied)) return accepted;
        int closeError = 0;
        KernelCloseSocket_nid_no_patch(accepted, &closeError);
        return Fail(14);
    }
    const auto listener = Lookup(descriptor);
    if (!listener) return -1;
    if (listener->type != 1) return Fail(22);
    sockaddr_storage peer{};
    socklen_t size = sizeof(peer);
#if defined(_WIN32) || defined(__APPLE__)
    const auto native = AcceptStream(*listener, address ? reinterpret_cast<sockaddr*>(&peer) : nullptr, address ? &size : nullptr);
#else
    const auto native = ::accept(listener->value, address ? reinterpret_cast<sockaddr*>(&peer) : nullptr,
        address ? &size : nullptr);
#endif
    if (native == Invalid) {
        const int error = NativeError();
#ifndef _WIN32
        if ((error == 22 || error == 53) && ListenerShut(*listener)) {
            std::lock_guard lock(listener->modeMutex);
            return Fail(listener->options.nonblocking ? 35 : 53);
        }
#endif
        return Fail(error);
    }
    Socket guard(native, listener->family, listener->type);
    try {
        auto accepted = std::make_shared<Socket>(native, listener->family, listener->type);
        guard.value = Invalid;
        accepted->connectStarted = true;
        if (listener->family == 28) accepted->options.tcpMaximumSegment = 1220;
        bool inheritNonblocking;
        {
            std::lock_guard modeLock(listener->modeMutex);
            inheritNonblocking = listener->options.nonblocking;
            accepted->statusFlags = listener->statusFlags;
            accepted->options.noSignal = listener->options.noSignal;
            accepted->options.keptFlags = listener->options.keptFlags;
            accepted->options.sendTimeout = listener->options.sendTimeout;
            accepted->options.receiveTimeout = listener->options.receiveTimeout;
            accepted->options.sendBuffer = listener->options.sendBuffer;
            accepted->options.receiveBuffer = listener->options.receiveBuffer;
            accepted->options.sendLowWater = listener->options.sendLowWater;
            accepted->options.receiveLowWater = listener->options.receiveLowWater;
            accepted->options.ipTimeToLive = listener->options.ipTimeToLive;
            accepted->options.ipTypeOfService = listener->options.ipTypeOfService;
            accepted->options.tcpKeepIdle = listener->options.tcpKeepIdle;
            accepted->options.tcpKeepInterval = listener->options.tcpKeepInterval;
            accepted->options.tcpKeepCount = listener->options.tcpKeepCount;
            accepted->options.tcpFlags = listener->options.tcpFlags & 0x1000;
        }
        if (inheritNonblocking && SetNonBlocking(*accepted)) return -1;
        const int acceptedDescriptor = Install(std::move(accepted));
        if (acceptedDescriptor < 0) return -1;
        if (!address) return acceptedDescriptor;
        unsigned char name[28]{};
        GuestAddress(peer, name, &capacity);
        if (ReportAddress(address, length, name, capacity)) return acceptedDescriptor;
        GuestSockets::Close(acceptedDescriptor);
        return Fail(14);
    } catch (const std::bad_alloc&) {
        return Fail(12);
    }
}
static std::int64_t SendWithoutSignal(int descriptor, const void* buffer, std::uint64_t length, int flags, std::shared_ptr<Socket>& sender) {
    if (const auto* forwards = ForwardsFor(descriptor).forwards; forwards != nullptr) {
        if ((flags & ~GuestSendFlags) != 0) return Fail(45);
        if (length > INT_MAX) return Fail(40);
        if (!buffer && length) return Fail(14);
        int error = 0;
        const auto sent = forwards->sendto(descriptor, buffer, length, flags, nullptr, 0, &error);
        return error == 0 ? sent : Fail(error);
    }
    sender = Lookup(descriptor);
    const auto socket = sender;
    if (!socket) return -1;
    if ((flags & ~GuestSendFlags) != 0) return Fail(45);
    if (length > INT_MAX) return Fail(40);
    if (SendBeforeConnect(*socket)) return Fail(57);
    if (RecordOverSendBuffer(*socket, length)) return Fail(40);
    if (!buffer && length) return Fail(14);
#ifdef _WIN32
    if (socket->type == 1 && PairPeerGone(*socket)) return Fail(32);
    if (const int refused = SequencedRoom(*socket, length, flags)) return Fail(refused);
#endif
    if (const int waited = WaitForTransfer(*socket, true, flags)) return Fail(waited);
#ifdef _WIN32
    if (SourceFaults(buffer, length)) return Fail(14);
    const auto result = LedgerSend(*socket, static_cast<const char*>(buffer), static_cast<int>(length), SocketSendFlags(*socket, flags), flags);
#else
    const auto result = ::send(socket->value, static_cast<const char*>(buffer), static_cast<int>(length), SocketSendFlags(*socket, flags));
#endif
    return result < 0 ? Fail(SendError(*socket)) : result;
}
static std::int64_t Receive(int descriptor, void* buffer, std::uint64_t length, int flags) {
    QueueReadyNotesOfWatchedKqueues(static_cast<std::uintptr_t>(descriptor));
    if (const auto* forwards = ForwardsFor(descriptor).forwards; forwards != nullptr) {
        if ((flags & ~GuestReceiveFlags) != 0) return Fail(45);
        if (length > INT_MAX) return Fail(40);
        if (!buffer && length) return Fail(14);
        int error = 0;
        const auto received = ForwardedReceiveFrom(*forwards, descriptor, buffer, length, flags, nullptr, nullptr, &error);
        return error == 0 ? received : Fail(error);
    }
    const auto socket = Lookup(descriptor);
    if (!socket) return -1;
    if ((flags & ~GuestReceiveFlags) != 0) return Fail(45);
    if (length > INT_MAX) return Fail(40);
    if (!buffer && length) return Fail(14);
    const GuestArena::HostWrite destination(length == 0 ? nullptr : buffer, static_cast<std::size_t>(length));
    if (!destination.Open()) return Fail(14);
    if (const int answered = ReceiveAnsweredHere(*socket, length); answered >= 0) return answered == 0 ? 0 : Fail(answered);
#ifdef _WIN32
    if (socket->type == 2 && PairPeerGone(*socket) && !DatagramQueued(*socket)) return Fail(54);
#endif
    if (const int waited = WaitForTransfer(*socket, false, flags, descriptor)) return Fail(waited);
    if (ReceiveEnded(*socket)) return 0;
    std::uint64_t limit = length;
#ifdef _WIN32
    if (length != 0 && (limit = GuestPrefix(buffer, length, WritableProtection)) < length) {
        int error = 0;
        if (!PendingFits(*socket, buffer, limit, flags, error)) {
            DropDatagram(*socket, flags);
            return Fail(14);
        }
        if (error) return Fail(error);
    }
#endif
#ifdef _WIN32
    if (Ledgered(*socket)) {
        int error = 0;
        const auto received = LedgerReceive(*socket, static_cast<char*>(buffer), limit, flags, descriptor, nullptr, false, error);
        return received < 0 ? Fail(error) : received;
    }
#endif
    const auto first = ReceiveFirst(*socket, flags, descriptor, [&] {
        return ReceiveNative(*socket, static_cast<char*>(buffer), static_cast<int>(limit), FirstGuestReceiveFlags(*socket, flags), nullptr, nullptr);
    });
    const auto result = ReceiveRest(*socket, static_cast<char*>(buffer), first, limit, flags, descriptor);
#ifdef _WIN32
    if (result < 0 && (socket->type == 2 || socket->type == 5) && WSAGetLastError() == WSAEMSGSIZE) return static_cast<std::int64_t>(limit);
    if (result < 0) return Fail(ReceiveError(*socket));
#endif
    if (result < 0) {
        const int error = NativeError();
#ifdef __APPLE__
        if (error == 14) DropFaultedDatagram(*socket, flags);
#endif
        return Fail(error);
    }
    return result;
}
int APS5_VABI bind_nid_postfix(int descriptor, const void* address, std::uint32_t length) {
    if (const int error = AddressLengthError(address, length)) return Fail(error);
    std::array<unsigned char, 255> addressCopy;
    if (!GuestCopyIn_nid_no_patch(addressCopy.data(), address, length)) return Fail(14);
    address = addressCopy.data();
    if (const auto [forwards, family] = ForwardsFor(descriptor); forwards != nullptr) {
        sockaddr_storage checked{};
        socklen_t checkedSize;
        if (!Address(family, address, length, checked, checkedSize)) return -1;
        const int error = forwards->bind(descriptor, address, length);
        return error == 0 ? 0 : Fail(error);
    }
    const auto socket = Lookup(descriptor);
    if (!socket) return -1;
    sockaddr_storage native{};
    socklen_t size;
    const int mapped = LongMappedDualStack(*socket, address, length);
    if (mapped < 0) return -1;
    if (!Address(socket->family, address, mapped ? 28 : length, native, size)) return -1;
    if (socket->type == 1 && Multicast(native)) return Fail(47);
    std::unique_lock lock(socket->modeMutex, std::defer_lock);
    if (socket->type == 2) lock.lock();
    if (::bind(socket->value, reinterpret_cast<sockaddr*>(&native), size)) return Fail(NativeError());
    if (socket->type == 2) socket->localAddressCleared = false;
    return 0;
}
namespace {
bool AlreadyShut(NativeSocket socket, int how) {
#ifdef __APPLE__
    if (errno != ENOTCONN) return false;
    sockaddr_storage peer{};
    socklen_t size = sizeof(peer);
    if (::getpeername(socket, reinterpret_cast<sockaddr*>(&peer), &size)) {
        errno = ENOTCONN;
        return false;
    }
    return how != SHUT_RDWR || ::shutdown(socket, SHUT_WR) == 0 || errno == ENOTCONN;
#else
    (void)socket;
    (void)how;
    return false;
#endif
}
}

int APS5_VABI shutdown_nid_postfix(int descriptor, int how) {
    if (const auto* forwards = ForwardsFor(descriptor).forwards; forwards != nullptr) {
        if (const int error = forwards->shutdown(descriptor, how)) return Fail(error);
        if (how != 1) {
            EqueueDescriptorReadShut(descriptor);
            WakeReadWatchers(descriptor);
        }
        return 0;
    }
    const auto socket = Lookup(descriptor);
    if (!socket) return -1;
    if (how < 0 || how > 2) return Fail(22);
    sockaddr_storage peer{};
    socklen_t size = sizeof(peer);
    const bool listener = how != 1 && socket->type == 1 && (ListenerShut(*socket) || Listening(*socket));
    const bool unconnected = listener || (socket->type == 2 && ::getpeername(socket->value, reinterpret_cast<sockaddr*>(&peer), &size) != 0);
    {
        std::lock_guard lock(socket->modeMutex);
        if (listener) socket->listenerShut = true;
        if (::shutdown(socket->value, how) && !unconnected && !AlreadyShut(socket->value, how)) return Fail(NativeError());
        if (how != 1) socket->receiveShut = true;
        if (how != 0) socket->sendShut = true;
        socket->shutdownFlags.fetch_or((how != 1 ? KernelSocketPoll::ReceiveShut : 0) | (how != 0 ? KernelSocketPoll::SendShut : 0));
#ifdef _WIN32
        if (how != 1) {
            for (auto* wait = socket->readWaits; wait; wait = wait->next) wait->wake(wait->argument);
        }
#endif
    }
    if (how != 1) {
        for (const int alias : DescriptorsOf(socket)) {
            EqueueDescriptorReadShut(alias);
            WakeReadWatchers(alias);
        }
    }
#ifdef _WIN32
    if (how != 0 && SequencedPair(*socket)) {
        if (const auto peer = socket->peer.lock()) WakeSequencedReaders(peer);
    }
    if (how != 1 && Ledgered(*socket)) DiscardPassages(*socket);
#endif
    return unconnected ? Fail(57) : 0;
}
namespace {
int CopyAddressOut(const sockaddr_storage& native, bool unnamed, void* address, std::uint32_t* length, std::uint32_t size) {
    unsigned char bytes[28]{};
    if (unnamed) UnnamedAddress(bytes, &size);
    else GuestAddress(native, bytes, &size);
    if (size != 0 && !GuestCopyOut_nid_no_patch(address, bytes, size)) return Fail(14);
    if (!GuestCopyOut_nid_no_patch(length, &size, sizeof(size))) return Fail(14);
    return 0;
}
}
int APS5_VABI getsockname_nid_postfix(int descriptor, void* address, std::uint32_t* length) {
    std::uint32_t capacity = 0;
    if (!GuestCopyIn_nid_no_patch(&capacity, length, sizeof(capacity))) return Fail(14);
    if (const auto* forwards = ForwardsFor(descriptor).forwards; forwards != nullptr) {
        unsigned char name[28]{};
        std::uint32_t size = std::min<std::uint32_t>(capacity, sizeof(name));
        if (const int error = forwards->getsockname(descriptor, name, &size)) return Fail(error);
        if (size != 0 && !GuestCopyOut_nid_no_patch(address, name, size)) return Fail(14);
        return GuestCopyOut_nid_no_patch(length, &size, sizeof(size)) ? 0 : Fail(14);
    }
    const auto socket = Lookup(descriptor);
    if (!socket) return -1;
    if (socket->family == GuestUnix) return CopyAddressOut({}, true, address, length, capacity);
    sockaddr_storage native{};
    socklen_t size = sizeof(native);
    if (LocalAddress(*socket, native, size)) {
#ifdef _WIN32
        if (WSAGetLastError() != WSAEINVAL) return Fail(NativeError());
        native = {};
        native.ss_family = socket->family == 2 ? AF_INET : AF_INET6;
#else
        return Fail(NativeError());
#endif
    }
    return CopyAddressOut(native, false, address, length, capacity);
}
int APS5_VABI getpeername_nid_postfix(int descriptor, void* address, std::uint32_t* length) {
    std::uint32_t capacity = 0;
    if (!GuestCopyIn_nid_no_patch(&capacity, length, sizeof(capacity))) return Fail(14);
    std::shared_ptr<void> owner;
    std::uintptr_t foreign = 0;
    const bool forwarded = !GuestSockets::IsOpen(descriptor)
        && KernelFindSocketNative_nid_no_patch(descriptor, &owner, &foreign);
    const auto socket = forwarded ? nullptr : Lookup(descriptor);
    if (!forwarded && !socket) return -1;
    if (socket && socket->family == GuestUnix) {
        if (!socket->externalPeer && socket->peer.expired()) return Fail(57);
        return CopyAddressOut({}, true, address, length, capacity);
    }
    const auto nativeSocket = forwarded ? static_cast<decltype(Socket::value)>(foreign) : socket->value;
    sockaddr_storage native{};
    socklen_t size = sizeof(native);
    if (::getpeername(nativeSocket, reinterpret_cast<sockaddr*>(&native), &size)) return Fail(NativeError());
    return CopyAddressOut(native, false, address, length, capacity);
}
static bool AnsweredBeforeInterfaceCheck(int family, std::uint32_t command) {
    if (command == 0x40047307 || command == 0x80047308 || command == 0x40047309) return true;
    return family == 28 && (command == 0xc050756a || command == 0xc028756b || command == 0x8048756c || command == 0x8048756d);
}
int APS5_VABI ioctl_nid_postfix(int descriptor, std::uint64_t request, void* argument) {
    if (!GuestSockets::IsOpen(descriptor)) {
        const auto command = static_cast<std::uint32_t>(request);
        std::shared_ptr<void> owner;
        std::uintptr_t native = 0;
        if (command == 0x20006601 || command == 0x20006602 || !KernelFindSocketNative_nid_no_patch(descriptor, &owner, &native)) {
            return File::Ioctl(descriptor, request, argument);
        }
        if (File::IoctlRequestMalformed(request)) return Fail(25);
        if (!argument && (request & 0x1fff0000 || !(request & 0x20000000))) return Fail(14);
        int error = 0;
        if (!KernelControlSocketIoctl_nid_no_patch(descriptor, command, argument, &error)) return Fail(9);
        return error == 0 ? 0 : Fail(error);
    }
    if (File::IoctlRequestMalformed(request)) return Fail(25);
    std::vector<unsigned char> input;
    if (!File::CopyIoctlInput(request, argument, input)) return Fail(14);
    const auto socket = Lookup(descriptor);
    if (!socket) return -1;
    const auto command = static_cast<std::uint32_t>(request);
    if (command == 0x20006601 || command == 0x20006602) {
        std::lock_guard registry(socketsMutex);
        if (command == 0x20006601) closeOnExecDescriptors.insert(descriptor);
        else closeOnExecDescriptors.erase(descriptor);
        return 0;
    }
    if (command == 0x40047307 && (socket->family == 2 || socket->family == 28)) {
        const int mark = sockatmark_nid_postfix(descriptor);
        if (mark < 0) return -1;
        return GuestCopyOut_nid_no_patch(argument, &mark, sizeof(mark)) ? 0 : Fail(14);
    }
    if (request != 0x8004667e && request != 0x4004667f) {
        const char group = static_cast<char>((request >> 8) & 0xff);
        if (group == 'i' || group == 'r' || group == 'f') return Fail(25);
        if (AnsweredBeforeInterfaceCheck(socket->family, command)) return Fail(socket->family == 2 || socket->family == 28 ? 49 : 25);
        return Fail(socket->family == 2 ? 49 : 45);
    }
    std::lock_guard lock(socket->modeMutex);
    if (request == 0x4004667f && socket->receiveShut) {
        const int zero = 0;
        return GuestCopyOut_nid_no_patch(argument, &zero, sizeof(zero)) ? 0 : Fail(14);
    }
    unsigned long value = 0;
    if (request == 0x8004667e) {
        int enable = 0;
        std::memcpy(&enable, input.data(), sizeof(enable));
        value = enable != 0;
    }
#ifdef _WIN32
    const auto result = ioctlsocket(socket->value, request == 0x8004667e ? FIONBIO : FIONREAD, &value);
#else
    int nativeValue = static_cast<int>(value);
    const auto result = request == 0x8004667e ? ::ioctl(socket->value, FIONBIO, &nativeValue) : QueuedBytes(*socket, nativeValue);
    value = static_cast<unsigned long>(nativeValue);
#endif
    if (result) return Fail(NativeError());
    if (request == 0x8004667e) socket->options.nonblocking = value != 0;
    if (request == 0x4004667f) {
        const int queued = static_cast<int>(value);
        if (!GuestCopyOut_nid_no_patch(argument, &queued, sizeof(queued))) return Fail(14);
    }
    return 0;
}
int APS5_VABI _ioctl_nid_postfix(int descriptor, std::uint64_t request, void* argument) {
    return ioctl_nid_postfix(descriptor, request, argument);
}
static std::int64_t SendToWithoutSignal(int descriptor, const void* buffer, std::uint64_t length,
    int flags, const void* address, std::uint32_t addressLength, std::shared_ptr<Socket>& sender) {
    std::array<unsigned char, 255> destinationCopy;
    if (address) {
        if (const int error = AddressLengthError(address, addressLength)) return Fail(error);
        if (!GuestCopyIn_nid_no_patch(destinationCopy.data(), address, addressLength)) return Fail(14);
        address = destinationCopy.data();
    }
    if (const auto [forwards, family] = ForwardsFor(descriptor); forwards != nullptr) {
        if ((flags & ~GuestSendFlags) != 0) return Fail(45);
        if (length > INT_MAX) return Fail(40);
        if (!buffer && length) return Fail(14);
        sockaddr_storage checked{};
        socklen_t checkedSize;
        if (address && !Address(family, address, addressLength, checked, checkedSize)) return -1;
        int error = 0;
        const auto sent = forwards->sendto(descriptor, buffer, length, flags, address, addressLength, &error);
        return error == 0 ? sent : Fail(error);
    }
    sender = Lookup(descriptor);
    const auto socket = sender;
    if (!socket) return -1;
    if ((flags & ~GuestSendFlags) != 0) return Fail(45);
    if (length > INT_MAX) return Fail(40);
    if (!address && SendBeforeConnect(*socket)) return Fail(57);
    if (RecordOverSendBuffer(*socket, length)) return Fail(40);
    if (!buffer && length) return Fail(14);
#ifdef _WIN32
    if (!address && socket->type == 1 && PairPeerGone(*socket)) return Fail(32);
#endif
    bool sendShut = false;
    if (address && socket->family == GuestUnix) {
        std::lock_guard lock(socket->modeMutex);
        sendShut = socket->sendShut;
    }
    const bool paired = address && socket->family == GuestUnix && (socket->type != 2 || sendShut || !socket->peer.expired());
    if (paired && socket->type == 2 && !sendShut) return Fail(56);
#ifdef _WIN32
    if (const int refused = SequencedRoom(*socket, length, flags)) return Fail(refused);
#endif
    if (const int waited = WaitForTransfer(*socket, true, flags)) return Fail(waited);
    int result;
    if (!address || paired || (socket->type == 1 && PeerConnected(*socket))) {
        if (!address && addressLength != 0) return Fail(22);
#ifdef _WIN32
        if (SourceFaults(buffer, length)) return Fail(14);
        result = LedgerSend(*socket, static_cast<const char*>(buffer), static_cast<int>(length), SocketSendFlags(*socket, flags), flags);
#else
        result = ::send(socket->value, static_cast<const char*>(buffer), static_cast<int>(length), SocketSendFlags(*socket, flags));
#endif
    } else {
        sockaddr_storage native{};
        socklen_t size;
        if (!Address(socket->family, address, addressLength, native, size)) return socket->type == 2 && SourceFaults(buffer, length) ? Fail(14) : -1;
        if (ConnectedDatagramDestination(*socket, native)) return Fail(SourceFaults(buffer, length) ? 14 : 56);
        if (const auto answered = ZeroPortSend(*socket, native, length); answered != NotAnswered)
            return socket->type == 2 && SourceFaults(buffer, length) ? Fail(14) : answered;
#ifdef _WIN32
        LoopbackForUnspecifiedInet(native);
        if (SourceFaults(buffer, length)) return Fail(14);
#elif defined(__APPLE__)
        LoopbackForUnspecifiedInet(native);
#endif
        result = static_cast<int>(::sendto(socket->value, static_cast<const char*>(buffer), static_cast<int>(length), SocketSendFlags(*socket, flags),
            reinterpret_cast<sockaddr*>(&native), size));
    }
    if (result >= 0) return result;
    const int error = SendError(*socket);
    return socket->type == 2 && address && SourceFaults(buffer, length) ? Fail(14) : Fail(error);
}
static std::int64_t ReceiveFrom(int descriptor, void* buffer, std::uint64_t length,
    int flags, void* address, std::uint32_t* addressLength) {
    QueueReadyNotesOfWatchedKqueues(static_cast<std::uintptr_t>(descriptor));
    std::uint32_t capacity = 0;
    if (addressLength && !GuestCopyIn_nid_no_patch(&capacity, addressLength, sizeof(capacity))) return Fail(14);
    const File::IoDescriptor retained(descriptor);
    if (retained.Value() < 0) return -1;
    if (const auto* forwards = ForwardsFor(descriptor).forwards; forwards != nullptr) {
        if ((flags & ~GuestReceiveFlags) != 0) return Fail(45);
        if (length > INT_MAX) return Fail(40);
        if (!buffer && length) return Fail(14);
        unsigned char name[28]{};
        std::uint32_t reported = std::min<std::uint32_t>(capacity, sizeof(name));
        int error = 0;
        const auto received = ForwardedReceiveFrom(*forwards, descriptor, buffer, length, flags, address ? name : nullptr, address ? &reported : nullptr, &error);
        if (error != 0) return Fail(error);
        if (!addressLength) return received;
        return ReportAddress(address, addressLength, name, address ? reported : capacity) ? received : Fail(14);
    }
    const auto socket = Lookup(descriptor);
    if (!socket) return -1;
    if ((flags & ~GuestReceiveFlags) != 0) return Fail(45);
    if (length > INT_MAX) return Fail(40);
    if (!buffer && length) return Fail(14);
    const GuestArena::HostWrite destination(length == 0 ? nullptr : buffer, static_cast<std::size_t>(length));
    if (!destination.Open()) return Fail(14);
    if (const int answered = ReceiveAnsweredHere(*socket, length); answered >= 0) {
        if (answered > 0) return Fail(answered);
        if (addressLength && !ReportAddress(address, addressLength, nullptr, address ? 0 : capacity)) return Fail(14);
        return 0;
    }
    sockaddr_storage native{};
    socklen_t size = sizeof(native);
    if (const int waited = WaitForTransfer(*socket, false, flags, descriptor)) return Fail(waited);
    if (ReceiveEnded(*socket)) {
        if (addressLength && !ReportAddress(address, addressLength, nullptr, address ? 0 : capacity)) return Fail(14);
        return 0;
    }
    std::uint64_t limit = length;
#ifdef _WIN32
    if (length != 0 && (limit = GuestPrefix(buffer, length, WritableProtection)) < length) {
        int error = 0;
        if (!PendingFits(*socket, buffer, limit, flags, error)) {
            DropDatagram(*socket, flags);
            return Fail(14);
        }
        if (error) return Fail(error);
    }
#endif
    std::int64_t result = 0;
    bool ended = false;
#ifdef _WIN32
    if (Ledgered(*socket)) {
        int error = 0;
        result = LedgerReceive(*socket, static_cast<char*>(buffer), limit, flags, descriptor, nullptr, false, error);
        if (result < 0) return Fail(error);
    } else
#endif
    {
        result = ReceiveFirst(*socket, flags, descriptor, [&] {
            return ReceiveNative(*socket, static_cast<char*>(buffer), static_cast<int>(limit),
                FirstGuestReceiveFlags(*socket, flags), reinterpret_cast<sockaddr*>(&native), &size, &ended);
        });
        result = ReceiveRest(*socket, static_cast<char*>(buffer), result, limit, flags, descriptor);
    }
    if (result == 0 && (ended || ReceiveShut(*socket))) {
        if (addressLength && !ReportAddress(address, addressLength, nullptr, address ? 0 : capacity)) return Fail(14);
        return 0;
    }
#ifdef _WIN32
    if (result < 0 && (socket->type == 2 || socket->type == 5) && WSAGetLastError() == WSAEMSGSIZE) result = static_cast<int>(limit);
#endif
    if (result < 0) {
        const int error = ReceiveError(*socket);
#ifdef __APPLE__
        if (error == 14) DropFaultedDatagram(*socket, flags);
#endif
        return Fail(error);
    }
    if (!addressLength) return result;
    unsigned char name[28]{};
    std::uint32_t reported = address ? 0 : capacity;
    if (address && socket->family == GuestUnix) {
        if (socket->type != 1) {
            reported = capacity;
            UnnamedAddress(name, &reported);
        }
    } else if (address && (native.ss_family == AF_INET || native.ss_family == AF_INET6)) {
        reported = capacity;
        GuestAddress(native, name, &reported);
    }
    return ReportAddress(address, addressLength, name, reported) ? result : Fail(14);
}

static_assert(sizeof(GuestMsghdr) == 48 && offsetof(GuestMsghdr, iov) == 16 && offsetof(GuestMsghdr, control) == 32 && offsetof(GuestMsghdr, flags) == 44);
static std::int64_t MessageLength(const GuestMsghdr* message) {
    if (!message) return Fail(14);
    if (message->iovLength < 0 || message->iovLength > 1024) return Fail(40);
    if (message->iovLength && !message->iov) return Fail(14);
    std::uint64_t total = 0;
    for (int i = 0; i < message->iovLength; ++i) {
        const auto& entry = message->iov[i];
        if (!entry.base && entry.length) return Fail(14);
        if (entry.length > INT_MAX - total) return Fail(22);
        total += entry.length;
    }
    return static_cast<std::int64_t>(total);
}
constexpr int GuestControlCloseOnExec = 0x40000;
constexpr int GuestSocketLevel = 0xffff;
constexpr int GuestRights = 1;
constexpr int GuestMonotonicTime = 6;
constexpr int GuestControlTruncated = 0x20;
constexpr std::size_t GuestControlHeader = 16;
constexpr std::size_t MostPassedDescriptors = 253;
std::size_t GuestControlSpace(std::size_t bytes) {
    return GuestControlHeader + ((bytes + 7u) & ~std::size_t{7});
}
std::vector<unsigned char> RightsRecord(const std::vector<int>& numbers) {
    const auto bytes = numbers.size() * sizeof(int);
    std::vector<unsigned char> record(GuestControlSpace(bytes), 0);
    const auto length = static_cast<std::uint32_t>(GuestControlHeader + bytes);
    std::memcpy(record.data(), &length, sizeof(length));
    std::memcpy(record.data() + 4, &GuestSocketLevel, sizeof(GuestSocketLevel));
    std::memcpy(record.data() + 8, &GuestRights, sizeof(GuestRights));
    std::memcpy(record.data() + GuestControlHeader, numbers.data(), bytes);
    return record;
}
int PassedDescriptors(const GuestMsghdr& message, std::vector<int>& descriptors, std::vector<std::size_t>& counts) {
    const auto* control = static_cast<const unsigned char*>(message.control);
    std::size_t left = message.controlLength;
    std::size_t at = 0;
    while (left != 0) {
        std::uint32_t length = 0;
        int level = 0;
        int type = 0;
        if (left < 12) return 22;
        std::memcpy(&length, control + at, sizeof(length));
        std::memcpy(&level, control + at + 4, sizeof(level));
        std::memcpy(&type, control + at + 8, sizeof(type));
        if (level != GuestSocketLevel || length > left || length < GuestControlHeader) return 22;
        if (type < GuestRights || type > GuestMonotonicTime) return 22;
        if (type != GuestRights) throw std::runtime_error("sendmsg: control message type " + std::to_string(type) + " is not implemented");
        const std::size_t count = (length - GuestControlHeader) / sizeof(int);
        for (std::size_t index = 0; index < count; ++index) {
            int passed = -1;
            std::memcpy(&passed, control + at + GuestControlHeader + index * sizeof(int), sizeof(passed));
            if (passed < 0 || !DescriptorIsOpen_nid_no_patch(passed)) return 9;
            if (IsKqueueDescriptor_nid_no_patch(passed)) return 45;
            File::RefuseArchivedFile(passed, "sendmsg");
            const char* emulated = File::IsRandomDevice(passed) ? "a random device" : File::IsDirectoryDescriptor(passed) ? "a directory" : IsJitSharedMemory(passed) ? "a JIT shared memory" : nullptr;
            if (emulated != nullptr) NotImplemented_nid_no_patch(("sendmsg: passing " + std::string(emulated) + " descriptor, whose state is libkernel's, fd=" + std::to_string(passed)).c_str());
            descriptors.push_back(passed);
        }
        counts.push_back(count);
        const auto space = GuestControlSpace(length - GuestControlHeader);
        if (space >= left) break;
        at += space;
        left -= space;
    }
    return 0;
}
static bool ReadGuest(void* destination, const void* source, std::size_t bytes);
std::int64_t SendPassing(Socket& socket, const GuestMsghdr& message, std::vector<char>& data, int flags) {
    constexpr std::size_t MostControlBytes = 2048;
    if (message.controlLength < 12 || message.controlLength > MostControlBytes) return Fail(22);
    std::vector<unsigned char> controlCopy(message.controlLength);
    if (!ReadGuest(controlCopy.data(), message.control, controlCopy.size())) return Fail(14);
    GuestMsghdr checked = message;
    checked.control = controlCopy.data();
    std::vector<int> descriptors;
    std::vector<std::size_t> counts;
    if (const int error = PassedDescriptors(checked, descriptors, counts)) return Fail(error);
    if ((flags & ~GuestSendFlags) != 0) return Fail(45);
    if (message.name) return Fail(47);
    if (!descriptors.empty() && data.empty() && socket.type == 1) NotImplemented_nid_no_patch("sendmsg: SCM_RIGHTS without data on a stream socket");
#ifdef _WIN32
    if (socket.type == 1 && PairPeerGone(socket)) return Fail(32);
    if (RecordOverSendBuffer(socket, data.size())) return Fail(40);
    if (const int refused = SequencedRoom(socket, data.size(), flags)) return Fail(refused);
    if (const int waited = WaitForTransfer(socket, true, flags)) return Fail(waited);
    PassedGroups held;
    if (const int error = HoldPassed(descriptors, counts, held)) return Fail(error);
    const int result = LedgerSend(socket, data.data(), static_cast<int>(data.size()), SocketSendFlags(socket, flags), flags, &held);
    if (result >= 0) return result;
    const int error = SendError(socket);
    CloseHeld(held);
    return Fail(error);
#else
    if (const int waited = WaitForTransfer(socket, true, flags)) return Fail(waited);
    iovec vector{data.data(), data.size()};
    msghdr host{};
    host.msg_iov = &vector;
    host.msg_iovlen = 1;
    std::vector<char> control(CMSG_SPACE(descriptors.size() * sizeof(int)));
    if (!descriptors.empty()) {
        host.msg_control = control.data();
        host.msg_controllen = control.size();
        auto* header = CMSG_FIRSTHDR(&host);
        header->cmsg_level = SOL_SOCKET;
        header->cmsg_type = SCM_RIGHTS;
        header->cmsg_len = CMSG_LEN(descriptors.size() * sizeof(int));
        std::memcpy(CMSG_DATA(header), descriptors.data(), descriptors.size() * sizeof(int));
    }
    const auto result = ::sendmsg(socket.value, &host, SocketSendFlags(socket, flags));
    return result < 0 ? Fail(SendError(socket)) : result;
#endif
}
#ifndef _WIN32
int GuestFromHostSocket(int domain) {
    return domain == AF_UNIX ? GuestUnix : domain == AF_INET ? 2 : domain == AF_INET6 ? 28 : -1;
}
int GuestFromHostSocketType(int type) {
    return type == SOCK_STREAM ? 1 : type == SOCK_DGRAM ? 2 : type == SOCK_SEQPACKET ? 5 : -1;
}
#ifdef __linux__
std::shared_ptr<Socket> OpenSocketOf(const struct stat& wanted) {
    std::lock_guard lock(socketsMutex);
    for (const auto& [descriptor, socket] : sockets) {
        struct stat own{};
        if (::fstat(socket->value, &own) == 0 && own.st_ino == wanted.st_ino && own.st_dev == wanted.st_dev) return socket;
    }
    return nullptr;
}
#endif
std::shared_ptr<Socket> PassedSocket(int native) {
    struct stat status{};
    if (::fstat(native, &status) != 0) throw std::runtime_error("recvmsg: a received descriptor cannot be queried, errno " + std::to_string(errno));
    if (!S_ISSOCK(status.st_mode)) return nullptr;
#ifdef __linux__
    if (auto open = OpenSocketOf(status)) {
        ::close(native);
        return open;
    }
#endif
    sockaddr_storage address{};
    socklen_t addressLength = sizeof(address);
    int type = 0;
    socklen_t length = sizeof(type);
    if (::getsockname(native, reinterpret_cast<sockaddr*>(&address), &addressLength) != 0 || ::getsockopt(native, SOL_SOCKET, SO_TYPE, &type, &length) != 0)
        throw std::runtime_error("recvmsg: a received socket cannot be queried, errno " + std::to_string(errno));
    const int domain = address.ss_family;
    const int family = GuestFromHostSocket(domain);
    const int guestType = GuestFromHostSocketType(type);
    if (family < 0 || guestType < 0) throw std::runtime_error("recvmsg: a received socket of host domain " + std::to_string(domain) + " and type " + std::to_string(type) + " is not supported");
    auto socket = std::make_shared<Socket>(native, family, guestType);
    sockaddr_storage peer{};
    socklen_t peerLength = sizeof(peer);
    socket->connectStarted = guestType != 1 || ::getpeername(native, reinterpret_cast<sockaddr*>(&peer), &peerLength) == 0;
    socket->passedOn = true;
    return socket;
}
class ReceivedRights {
public:
    ReceivedRights() = default;
    ReceivedRights(const ReceivedRights&) = delete;
    ReceivedRights& operator=(const ReceivedRights&) = delete;
    ~ReceivedRights() { Close(); }
    void Hold(int native) { natives.push_back(native); }
    int Install(bool closeOnExec) {
        while (!natives.empty()) {
            auto socket = PassedSocket(natives.front());
            const int native = natives.front();
            natives.erase(natives.begin());
            if (!socket) {
                numbers.push_back(native);
                continue;
            }
            const int number = ::Install(std::move(socket));
            if (number < 0) return *__error_nid_postfix();
            numbers.push_back(number);
            if (closeOnExec) {
                std::lock_guard lock(socketsMutex);
                closeOnExecDescriptors.insert(number);
            }
        }
        return 0;
    }
    const std::vector<int>& Numbers() const { return numbers; }
    void Close() {
        for (const int number : numbers) {
            if (GuestSockets::IsOpen(number)) GuestSockets::Close(number);
            else ::close(number);
        }
        for (const int native : natives) ::close(native);
        numbers.clear();
        natives.clear();
    }
    void Commit() {
        numbers.clear();
        natives.clear();
    }
private:
    std::vector<int> natives;
    std::vector<int> numbers;
};
#else
class ReceivedRights {
public:
    ReceivedRights() = default;
    ReceivedRights(const ReceivedRights&) = delete;
    ReceivedRights& operator=(const ReceivedRights&) = delete;
    ~ReceivedRights() { CloseHeld(groups); }
    void Commit() { groups.clear(); }
    PassedGroups groups;
};
#endif
static bool ReadGuest(void* destination, const void* source, std::size_t bytes);
static std::int64_t SendMessageWithoutSignal(int descriptor, const GuestMsghdr* message, int flags, std::shared_ptr<Socket>& sender) {
    GuestMsghdr header{};
    if (!message || !ReadGuest(&header, message, sizeof(header))) return Fail(14);
    if (header.iovLength < 0 || header.iovLength > 1024) return Fail(40);
    std::vector<KernelIovec> vectors(static_cast<std::size_t>(header.iovLength));
    if (!ReadGuest(vectors.data(), header.iov, vectors.size() * sizeof(KernelIovec))) return Fail(14);
    header.iov = vectors.data();
    const auto total = MessageLength(&header);
    if (total < 0) return -1;
    unsigned char name[255];
    if (header.name && !ReadGuest(name, header.name, std::min<std::size_t>(header.nameLength, sizeof(name)))) return Fail(14);
    const bool control = header.control && header.controlLength;
    if (ForwardsFor(descriptor).forwards == nullptr) {
        if (!Lookup(descriptor)) return -1;
    } else if (control) {
        throw std::runtime_error("sendmsg: control data on a sceNetSocket socket is not implemented");
    }
    std::shared_ptr<Socket> passing;
    bool streamControl = false;
    if (control) {
        passing = Lookup(descriptor);
        if (!passing) return -1;
        if (passing->family != GuestUnix && passing->type != 1) throw std::runtime_error("sendmsg: control data on an IP datagram socket is not implemented");
        if (passing->family != GuestUnix) {
            if (header.controlLength < 12 || header.controlLength > 2048) return Fail(22);
            std::vector<unsigned char> scratch(header.controlLength);
            if (!ReadGuest(scratch.data(), header.control, scratch.size())) return Fail(14);
            bool sendShut = false;
            {
                std::lock_guard lock(passing->modeMutex);
                sendShut = passing->sendShut;
            }
            if (sendShut || SendBeforeConnect(*passing))
                throw std::runtime_error("sendmsg: control data on an unconnected or shut down TCP socket is not implemented");
            streamControl = true;
        }
#ifdef _WIN32
        if (!streamControl && !Ledgered(*passing))
            throw std::runtime_error("sendmsg: control data on a Windows AF_UNIX socket other than a SOCK_STREAM or SOCK_SEQPACKET socketpair end is not supported");
#endif
    }
    std::vector<char> buffer;
    try {
        buffer.resize(static_cast<std::size_t>(total));
    } catch (const std::bad_alloc&) {
        return Fail(55);
    }
    std::size_t offset = 0;
    for (const auto& vector : vectors) {
        if (!ReadGuest(buffer.data() + offset, vector.base, vector.length)) return Fail(14);
        offset += vector.length;
    }
    if (streamControl) return Fail(22);
    if (passing) {
        sender = passing;
        return SendPassing(*passing, header, buffer, flags);
    }
    return SendToWithoutSignal(descriptor, buffer.data(), buffer.size(), flags, header.name ? name : nullptr, header.name ? header.nameLength : 0u, sender);
}
static std::int64_t SignalBrokenPipe(const std::shared_ptr<Socket>& socket, int flags, std::int64_t result) {
#ifdef _WIN32
    if (!socket || (flags & GuestNoSignal) != 0 || result >= 0 || *__error_nid_postfix() != 32) return result;
    {
        std::lock_guard lock(socket->modeMutex);
        if (socket->options.noSignal) return result;
    }
    RaiseBrokenPipeSignal_nid_no_patch();
    *__error_nid_postfix() = 32;
#else
    static_cast<void>(socket);
    static_cast<void>(flags);
#endif
    return result;
}
std::int64_t APS5_VABI send_nid_postfix(int descriptor, const void* buffer, std::uint64_t length, int flags) {
    std::shared_ptr<Socket> sender;
    const auto result = SendWithoutSignal(descriptor, buffer, length, flags, sender);
    return SignalBrokenPipe(sender, flags, result);
}
std::int64_t APS5_VABI sendto_nid_postfix(int descriptor, const void* buffer, std::uint64_t length,
    int flags, const void* address, std::uint32_t addressLength) {
    std::shared_ptr<Socket> sender;
    const auto result = SendToWithoutSignal(descriptor, buffer, length, flags, address, addressLength, sender);
    return SignalBrokenPipe(sender, flags, result);
}
std::int64_t APS5_VABI sendmsg_nid_postfix(int descriptor, const GuestMsghdr* message, int flags) {
    std::shared_ptr<Socket> sender;
    const auto result = SendMessageWithoutSignal(descriptor, message, flags, sender);
    return SignalBrokenPipe(sender, flags, result);
}
#ifdef _WIN32
static bool GuestPagesAllow(std::uintptr_t start, std::size_t bytes, DWORD allowed) {
    return GuestPrefix(reinterpret_cast<const void*>(start), bytes, allowed) == bytes;
}
#elif defined(__linux__)
static bool Transferred(ssize_t copied, std::size_t bytes, const char* call, int saved) {
    if (copied >= 0) return static_cast<std::size_t>(copied) == bytes;
    if (errno == EFAULT) {
        errno = saved;
        return false;
    }
    throw std::runtime_error(std::string("recvmsg: ") + call + " failed with errno " + std::to_string(errno));
}
#endif
static bool FirstOutputWritable(const std::vector<KernelIovec>& vectors) {
    for (const auto& vector : vectors) {
        if (vector.length == 0) continue;
        const int saved = errno;
        const GuestArena::HostWrite guard(vector.base, 1);
        const bool writable = guard.Open() && GuestWritable_nid_no_patch(vector.base, 1);
        errno = saved;
        return writable;
    }
    return true;
}
static bool GuestRange(const void* pointer, std::size_t bytes) {
    const auto start = reinterpret_cast<std::uintptr_t>(pointer);
    return start != 0 && bytes <= UINTPTR_MAX - start;
}
static bool ReadGuest(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!GuestRange(source, bytes)) return false;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
#ifdef _WIN32
    if (!GuestPagesAllow(reinterpret_cast<std::uintptr_t>(source), bytes,
            PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) return false;
    std::memcpy(destination, source, bytes);
    return true;
#elif defined(__linux__)
    iovec local{destination, bytes};
    iovec remote{const_cast<void*>(source), bytes};
    const int saved = errno;
    return Transferred(::process_vm_readv(::getpid(), &local, 1, &remote, 1, 0), bytes, "process_vm_readv", saved);
#elif defined(__APPLE__)
    mach_vm_size_t copied = 0;
    return ::mach_vm_read_overwrite(::mach_task_self(), reinterpret_cast<mach_vm_address_t>(source), bytes,
        reinterpret_cast<mach_vm_address_t>(destination), &copied) == KERN_SUCCESS && copied == bytes;
#else
    std::memcpy(destination, source, bytes);
    return true;
#endif
}
static bool WriteGuest(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!GuestRange(destination, bytes)) return false;
    const GuestArena::HostWrite guard(destination, bytes);
    if (!guard.Open()) return false;
#ifdef _WIN32
    if (!GuestPagesAllow(reinterpret_cast<std::uintptr_t>(destination), bytes,
            PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) return false;
    std::memcpy(destination, source, bytes);
    return true;
#elif defined(__linux__)
    iovec local{const_cast<void*>(source), bytes};
    iovec remote{destination, bytes};
    const int saved = errno;
    return Transferred(::process_vm_writev(::getpid(), &local, 1, &remote, 1, 0), bytes, "process_vm_writev", saved);
#elif defined(__APPLE__)
    return ::mach_vm_write(::mach_task_self(), reinterpret_cast<mach_vm_address_t>(destination),
        reinterpret_cast<vm_offset_t>(source), static_cast<mach_msg_type_number_t>(bytes)) == KERN_SUCCESS;
#else
    std::memcpy(destination, source, bytes);
    return true;
#endif
}
static std::vector<unsigned char> ArrivalTimestamps(const Socket& socket, int keptFlags) {
    std::vector<unsigned char> records;
    if (socket.type != 2 || (socket.family != 2 && socket.family != 28)) return records;
    const bool binary = socket.family == 2 && (keptFlags & 0x2000) != 0;
    const bool micro = (keptFlags & 0x400) != 0;
    if (!binary && !micro) return records;
    KernelTimespec now{};
    if (clock_gettime_nid_postfix(0, &now) != 0) throw std::runtime_error("recvmsg: reading CLOCK_REALTIME for the arrival time failed");
    const auto append = [&records](int type, std::int64_t seconds, std::uint64_t fraction) {
        constexpr std::uint32_t length = 32;
        constexpr int level = 0xffff;
        const auto at = records.size();
        records.resize(at + length);
        std::memcpy(records.data() + at, &length, sizeof(length));
        std::memcpy(records.data() + at + 4, &level, sizeof(level));
        std::memcpy(records.data() + at + 8, &type, sizeof(type));
        std::memcpy(records.data() + at + 16, &seconds, sizeof(seconds));
        std::memcpy(records.data() + at + 24, &fraction, sizeof(fraction));
    };
    const auto seconds = static_cast<std::int64_t>(now.tv_sec);
    const auto nanoseconds = static_cast<std::uint64_t>(now.tv_nsec);
    if (binary) append(4, seconds, nanoseconds * 18446744073ull);
    if (micro) append(2, seconds, nanoseconds / 1000);
    return records;
}
static std::int64_t ReceiveForwardedMessage(const KernelSocketPoll::Forwards& forwards, int descriptor, GuestMsghdr* message, GuestMsghdr& header,
    const std::vector<KernelIovec>& vectors, std::int64_t total, int flags) {
    const ThreadCancel::NativeIo operation;
    if ((flags & ~GuestReceiveFlags) != 0) return Fail(45);
    int type = 0;
    std::uint32_t typeSize = sizeof(type);
    if (getsockopt_nid_postfix(descriptor, 0xffff, 0x1008, &type, &typeSize) != 0) return -1;
    std::vector<char> buffer;
    try {
        buffer.resize(static_cast<std::size_t>(total) + (type == 1 ? 0u : 1u));
    } catch (const std::bad_alloc&) {
        return Fail(55);
    }
    unsigned char name[28]{};
    std::uint32_t nameLength = sizeof(name);
    int error = 0;
    if (type == 1 && (flags & GuestPeek) == 0 && !FirstOutputWritable(vectors)) {
        char next = 0;
        const auto pending = forwards.recvfrom(descriptor, &next, 1, (flags & ~GuestWaitAll) | GuestPeek, nullptr, nullptr, &error);
        if (error != 0) return Fail(error);
        if (pending > 0) return Fail(14);
    }
    GuestPollDescriptor waiting{descriptor, 1, 0};
    std::int64_t received = 0;
    if (type != 1 && total == 0 && poll_nid_postfix(&waiting, 1, 0) == 0) {
        nameLength = 0;
    } else {
        received = forwards.recvfrom(descriptor, buffer.data(), buffer.size(), flags, name, &nameLength, &error);
        if (error != 0) return Fail(error);
    }
    header.flags = flags;
    if (received > total) {
        received = total;
        header.flags |= 0x10;
    }
    std::size_t offset = 0;
    for (const auto& vector : vectors) {
        if (offset >= static_cast<std::size_t>(received)) break;
        const auto count = std::min<std::size_t>(vector.length, static_cast<std::size_t>(received) - offset);
        if (!WriteGuest(vector.base, buffer.data() + offset, count)) return Fail(14);
        offset += count;
    }
    if (header.name) {
        header.nameLength = std::min(header.nameLength, nameLength);
        if (!WriteGuest(header.name, name, header.nameLength)) return Fail(14);
        if (!WriteGuest(&message->nameLength, &header.nameLength, sizeof(header.nameLength))) return Fail(14);
    }
    header.controlLength = 0;
    constexpr auto results = offsetof(GuestMsghdr, controlLength);
    if (!WriteGuest(reinterpret_cast<char*>(message) + results, reinterpret_cast<const char*>(&header) + results, sizeof(header) - results)) return Fail(14);
    return received;
}

std::int64_t APS5_VABI recvmsg_nid_postfix(int descriptor, GuestMsghdr* message, int flags) {
    return ThreadCancel::Io([&]() -> std::int64_t {
        QueueReadyNotesOfWatchedKqueues(static_cast<std::uintptr_t>(descriptor));
        GuestMsghdr header{};
        if (!message || !ReadGuest(&header, message, sizeof(header))) return Fail(14);
        if (header.iovLength < 0 || header.iovLength > 1024) return Fail(40);
        std::vector<KernelIovec> vectors(static_cast<std::size_t>(header.iovLength));
        if (!ReadGuest(vectors.data(), header.iov, vectors.size() * sizeof(KernelIovec))) return Fail(14);
        header.iov = vectors.data();
        const auto total = MessageLength(&header);
        if (total < 0) return -1;
        const File::IoDescriptor retained(descriptor);
        if (retained.Value() < 0) return -1;
        if (const auto* forwards = ForwardsFor(descriptor).forwards; forwards != nullptr)
            return ReceiveForwardedMessage(*forwards, descriptor, message, header, vectors, total, flags);
        const auto socket = Lookup(descriptor);
        if (!socket) return -1;
        const std::size_t controlCapacity = header.controlLength;
        const bool passing = socket->family == GuestUnix && header.control && header.controlLength && (flags & GuestPeek) == 0;
        if ((flags & ~(GuestReceiveFlags | (passing ? GuestControlCloseOnExec : 0))) != 0) return Fail(45);
        const bool records = socket->type == 2 || socket->type == 5;
        std::vector<char> buffer;
        try {
            buffer.resize(static_cast<std::size_t>(total) + (records ? 1u : 0u));
        } catch (const std::bad_alloc&) {
            return Fail(55);
        }
        sockaddr_storage native{};
        socklen_t size = 0;
        std::int64_t received = 0;
        ReceivedRights rights;
        bool controlTruncated = false;
        bool shut = ReceiveEnded(*socket);
        const bool emptyStream = socket->type == 1 && total == 0 && !passing;
        if (emptyStream && !shut) {
            if (const int error = ReceiveAnsweredHere(*socket, 0)) return Fail(error);
        }
        std::vector<unsigned char> stamps;
        if (!shut && !emptyStream && (total != 0 || socket->type == 1 || ReadableNow(*socket))) {
            size = sizeof(native);
            if (const int waited = WaitForTransfer(*socket, false, flags, descriptor)) return Fail(waited);
            shut = ReceiveEnded(*socket);
            if (socket->type == 1 && !passing && !shut && (flags & GuestPeek) == 0 && !FirstOutputWritable(vectors)) {
                char next = 0;
    #ifndef _WIN32
                if (FailsWithKeptError(*socket, flags)) return Fail(NativeError());
    #endif
                const auto pending = WithReportedEnd(*socket, flags, ReceiveNative(*socket, &next, 1, (flags & ~GuestWaitAll) | GuestPeek, nullptr, nullptr));
                if (pending < 0) return Fail(NativeError());
                if (pending > 0) return Fail(14);
            }
    #ifndef _WIN32
            if (passing) {
                std::vector<char> control(CMSG_SPACE(MostPassedDescriptors * sizeof(int)));
                iovec vector{buffer.data(), buffer.size()};
                msghdr host{};
                host.msg_name = &native;
                host.msg_namelen = size;
                host.msg_iov = &vector;
                host.msg_iovlen = 1;
                host.msg_control = control.data();
                host.msg_controllen = control.size();
    #ifdef MSG_CMSG_CLOEXEC
                constexpr int receiveCloseOnExec = MSG_CMSG_CLOEXEC;
    #else
                constexpr int receiveCloseOnExec = 0;
    #endif
                received = ReceiveFirst(*socket, flags, descriptor, [&] {
                    return ThreadCancel::Native([&] {
                        return ::recvmsg(socket->value, &host, FirstReceiveFlags(*socket, flags) | ((flags & GuestControlCloseOnExec) != 0 ? receiveCloseOnExec : 0));
                    });
                });
                if (received < 0) return Fail(NativeError());
                size = host.msg_namelen;
                controlTruncated = (host.msg_flags & MSG_CTRUNC) != 0;
                for (auto* header = CMSG_FIRSTHDR(&host); header; header = CMSG_NXTHDR(&host, header)) {
                    if (header->cmsg_level != SOL_SOCKET || header->cmsg_type != SCM_RIGHTS) continue;
                    const auto count = (header->cmsg_len - CMSG_LEN(0)) / sizeof(int);
                    for (std::size_t index = 0; index < count; ++index) {
                        int handed = -1;
                        std::memcpy(&handed, CMSG_DATA(header) + index * sizeof(int), sizeof(handed));
                        if constexpr (receiveCloseOnExec == 0) {
                            if ((flags & GuestControlCloseOnExec) != 0) ::fcntl(handed, F_SETFD, FD_CLOEXEC);
                        }
                        rights.Hold(handed);
                    }
                }
                if (const int error = rights.Install((flags & GuestControlCloseOnExec) != 0)) return Fail(error);
            } else
    #endif
    #ifdef _WIN32
            if (!shut && Ledgered(*socket)) {
                int error = 0;
                received = LedgerReceive(*socket, buffer.data(), buffer.size(), flags, descriptor, passing ? &rights.groups : nullptr,
                    (flags & GuestControlCloseOnExec) != 0, error);
                if (received < 0) return Fail(error);
            } else
    #endif
            if (!shut) {
                received = ReceiveFirst(*socket, flags, descriptor, [&] {
                    return ReceiveNative(*socket, buffer.data(), static_cast<int>(buffer.size()),
                        FirstGuestReceiveFlags(*socket, flags), reinterpret_cast<sockaddr*>(&native), &size, &shut);
                });
                received = ReceiveRest(*socket, buffer.data(), received, buffer.size(), flags, descriptor);
            }
            if (received == 0 && (shut || ReceiveShut(*socket))) {
                shut = true;
                size = 0;
            }
            if (received < 0) {
    #ifdef _WIN32
                if (!records || WSAGetLastError() != WSAEMSGSIZE) return Fail(ReceiveError(*socket));
                received = static_cast<std::int64_t>(buffer.size());
    #else
                return Fail(NativeError());
    #endif
            }
            if (header.control && !(received == 0 && ReceiveShut(*socket))) {
                int keptFlags = 0;
                {
                    std::lock_guard lock(socket->modeMutex);
                    keptFlags = socket->options.keptFlags;
                }
                stamps = ArrivalTimestamps(*socket, keptFlags);
            }
        }
        header.flags = flags;
        if (received > total) {
            received = total;
            header.flags |= 0x10;
        }
        std::size_t offset = 0;
        for (const auto& vector : vectors) {
            if (offset >= static_cast<std::size_t>(received)) break;
            const auto count = std::min<std::size_t>(vector.length, static_cast<std::size_t>(received) - offset);
            if (!WriteGuest(vector.base, buffer.data() + offset, count)) return Fail(14);
            offset += count;
        }
        if (header.name) {
            unsigned char address[28]{};
            if (socket->family == GuestUnix) {
                if (socket->type == 1 || shut) header.nameLength = 0; else UnnamedAddress(address, &header.nameLength);
            } else if (size > 0 && (native.ss_family == AF_INET || native.ss_family == AF_INET6)) {
                GuestAddress(native, address, &header.nameLength);
            } else {
                header.nameLength = 0;
            }
            if (!WriteGuest(header.name, address, header.nameLength)) return Fail(14);
            if (!WriteGuest(&message->nameLength, &header.nameLength, sizeof(header.nameLength))) return Fail(14);
        }
        header.controlLength = 0;
    #ifdef _WIN32
        std::size_t written = 0;
        for (std::size_t group = 0; passing && group < rights.groups.size(); ++group) {
            const auto record = RightsRecord(rights.groups[group]);
            if (record.size() > controlCapacity - written) {
                PassedGroups dropped(std::make_move_iterator(rights.groups.begin() + static_cast<std::ptrdiff_t>(group)), std::make_move_iterator(rights.groups.end()));
                rights.groups.resize(group);
                CloseHeld(dropped);
                controlTruncated = true;
                break;
            }
            if (!WriteGuest(static_cast<unsigned char*>(header.control) + written, record.data(), record.size())) return Fail(14);
            written += record.size();
        }
        header.controlLength = static_cast<std::uint32_t>(written);
    #else
        const auto& passed = rights.Numbers();
        if (passing && !passed.empty()) {
            const auto record = RightsRecord(passed);
            const bool fits = record.size() <= controlCapacity;
            if (fits && WriteGuest(header.control, record.data(), record.size())) {
                header.controlLength = static_cast<std::uint32_t>(record.size());
            } else {
                if (fits) return Fail(14);
                rights.Close();
                controlTruncated = true;
            }
        }
    #endif
        if (controlTruncated) header.flags |= GuestControlTruncated;
        if (!stamps.empty()) {
            const std::size_t copied = std::min(stamps.size(), controlCapacity);
            if (copied != 0 && !WriteGuest(header.control, stamps.data(), copied)) return Fail(14);
            if (copied < stamps.size()) header.flags |= 0x20;
            header.controlLength = static_cast<std::uint32_t>(copied);
        }
        constexpr auto results = offsetof(GuestMsghdr, controlLength);
        if (!WriteGuest(reinterpret_cast<char*>(message) + results, reinterpret_cast<const char*>(&header) + results, sizeof(header) - results)) return Fail(14);
        rights.Commit();
        return received;

    });
}

static_assert(sizeof(GuestSendfileHeaders) == 32 && offsetof(GuestSendfileHeaders, trailers) == 16);

static bool SendfileIovecs(const KernelIovec* iov, int count) {
    if (!iov) return true;
    if (count < 0 || count > 1024) return false;
    std::uint64_t total = 0;
    for (int i = 0; i < count; ++i) {
        if (iov[i].length > INT_MAX - total) return false;
        total += iov[i].length;
    }
    return true;
}
static int SendAll(Socket& socket, const void* data, std::uint64_t length, std::int64_t& sent) {
    if (!data && length) return 14;
    const char* bytes = static_cast<const char*>(data);
    while (length) {
#ifdef _WIN32
        const auto result = LedgerSend(socket, bytes, static_cast<int>(std::min<std::uint64_t>(length, INT_MAX)), NativeSendFlags(GuestNoSignal), 0);
#else
        const auto result = ::send(socket.value, bytes, static_cast<int>(std::min<std::uint64_t>(length, INT_MAX)), NativeSendFlags(GuestNoSignal));
#endif
        if (result < 0) {
            const int error = NativeError();
            return error == 35 ? RefuseSend(socket) : error;
        }
        bytes += result;
        length -= static_cast<std::uint64_t>(result);
        sent += result;
    }
    return 0;
}
static int SendIovecs(Socket& socket, const KernelIovec* iov, int count, std::int64_t& sent) {
    for (int i = 0; iov && i < count; ++i) {
        GuestArena::GuestArenaPrepareHostRead_nid_no_patch(iov[i].base, iov[i].length);
        if (const int error = SendAll(socket, iov[i].base, iov[i].length, sent)) return error;
    }
    return 0;
}
int APS5_VABI sendfile_nid_postfix(int file, int descriptor, std::int64_t offset, std::uint64_t length,
    const GuestSendfileHeaders* headers, std::int64_t* sbytes, int flags) {
    (void)flags;
    if (offset < 0) return Fail(22);
    GuestSendfileHeaders localHeaders{};
    std::vector<KernelIovec> headerIovecs;
    std::vector<KernelIovec> trailerIovecs;
    if (headers != nullptr) {
        if (!GuestCopyIn_nid_no_patch(&localHeaders, headers, sizeof(localHeaders))) return Fail(14);
        if (localHeaders.headers != nullptr) {
            if (localHeaders.headerCount < 0 || localHeaders.headerCount > 1024) return Fail(22);
            if (localHeaders.headerCount > 0) {
                try {
                    headerIovecs.resize(localHeaders.headerCount);
                } catch (const std::bad_alloc&) {
                    return Fail(12);
                }
                if (!GuestCopyIn_nid_no_patch(headerIovecs.data(), localHeaders.headers, headerIovecs.size() * sizeof(KernelIovec)))
                    return Fail(14);
                if (!SendfileIovecs(headerIovecs.data(), localHeaders.headerCount)) return Fail(22);
            }
        }
        if (localHeaders.trailers != nullptr) {
            if (localHeaders.trailerCount < 0 || localHeaders.trailerCount > 1024) return Fail(22);
            if (localHeaders.trailerCount > 0) {
                try {
                    trailerIovecs.resize(localHeaders.trailerCount);
                } catch (const std::bad_alloc&) {
                    return Fail(12);
                }
                if (!GuestCopyIn_nid_no_patch(trailerIovecs.data(), localHeaders.trailers, trailerIovecs.size() * sizeof(KernelIovec)))
                    return Fail(14);
                if (!SendfileIovecs(trailerIovecs.data(), localHeaders.trailerCount)) return Fail(22);
            }
        }
    }
    std::int64_t sent = 0;
    const auto finish = [&](int error) {
        if (sbytes != nullptr) GuestCopyOut_nid_no_patch(sbytes, &sent, sizeof(sent));
        return error ? Fail(error) : 0;
    };
    if (DescriptorIsOpen_nid_no_patch(file) && !File::IsVnode(file) && !File::IsSharedMemoryDescriptor_nid_no_patch(file)) return finish(22);
    std::vector<char> chunk;
    try {
        chunk.resize(0x10000);
    } catch (const std::bad_alloc&) {
        return Fail(12);
    }
    const auto read = [&](std::int64_t position, std::uint64_t remaining) {
        const auto result = sceKernelPread(file, chunk.data(), static_cast<std::size_t>(std::min<std::uint64_t>(remaining, chunk.size())), position);
        return result < 0 ? -(result & 0xffff) : result;
    };
    std::uint64_t remaining = length ? length : UINT64_MAX;
    auto received = read(offset, remaining);
    if (received == -9) return Fail(9);
    if (received < 0) return finish(received == -21 || received == -29 ? 22 : static_cast<int>(-received));
    const auto socket = Lookup(descriptor);
    if (!socket) return finish(*__error_nid_postfix());
    if (socket->type != 1) return finish(22);
    sockaddr_storage peer{};
    socklen_t size = sizeof(peer);
    if (::getpeername(socket->value, reinterpret_cast<sockaddr*>(&peer), &size)) return finish(57);
    if (!headerIovecs.empty())
        if (const int error = SendIovecs(*socket, headerIovecs.data(), static_cast<int>(headerIovecs.size()), sent)) return finish(error);
    while (received > 0) {
        if (const int error = SendAll(*socket, chunk.data(), static_cast<std::uint64_t>(received), sent)) return finish(error);
        offset += received;
        remaining -= static_cast<std::uint64_t>(received);
        if (remaining == 0) break;
        received = read(offset, remaining);
        if (received < 0) return finish(static_cast<int>(-received));
    }
    if (!trailerIovecs.empty())
        if (const int error = SendIovecs(*socket, trailerIovecs.data(), static_cast<int>(trailerIovecs.size()), sent)) return finish(error);
    return finish(0);
}
static bool SocketStillHeld(int descriptor, const void* owner) {
    if (auto socket = Find(descriptor)) return socket.get() == owner;
    std::shared_ptr<void> current;
    std::uintptr_t value = 0;
    return KernelFindSocketNative_nid_no_patch(descriptor, &current, &value) && current.get() == owner;
}

[[noreturn]] static void UnsupportedPollEvents(short events, const char* kind) {
    throw std::runtime_error("poll: unsupported event flags " + std::to_string(events) + " on " + kind);
}

static int PollMinimumRecordBytes(const Socket& socket) {
    if (socket.family == 1) return 16;
    return socket.family == 28 ? 28 : 16;
}

static long long PollQueuedBytes(NativeSocket descriptor) {
#ifdef _WIN32
    unsigned long queued = 0;
    if (::ioctlsocket(descriptor, FIONREAD, &queued) != 0)
#else
    int queued = 0;
    if (::ioctl(descriptor, FIONREAD, &queued) != 0)
#endif
        throw std::runtime_error("poll: querying the receive buffer of a socket failed, errno " + std::to_string(NativeError()));
    return static_cast<long long>(queued);
}

#ifdef __linux__
#ifdef SO_PEEK_OFF
constexpr int HostPeekOffset = SO_PEEK_OFF;
#else
constexpr int HostPeekOffset = 42;
#endif

struct PollPeekOffset {
    NativeSocket descriptor;
    int offset;
    ~PollPeekOffset() {
        ::setsockopt(descriptor, SOL_SOCKET, HostPeekOffset, &offset, sizeof(offset));
    }
};

static int PollRecordAddressBytes(const Socket& socket, socklen_t nameLength) {
    if (socket.family == 1) {
        if (socket.type == 5) return 16;
        return nameLength <= 2 ? 16 : static_cast<int>(nameLength);
    }
    return socket.family == 28 ? 28 : 16;
}

static bool PollPeekRecord(const Socket& socket, int offset, ssize_t& length, int& addressBytes) {
    if (::setsockopt(socket.value, SOL_SOCKET, HostPeekOffset, &offset, sizeof(offset)) != 0)
        throw std::runtime_error("poll: setting the peek offset of socket descriptor " + std::to_string(socket.value) + " failed, host errno " + std::to_string(errno));
    for (;;) {
        unsigned char probe = 0;
        iovec vector{&probe, sizeof(probe)};
        sockaddr_storage address{};
        msghdr message{};
        message.msg_name = &address;
        message.msg_namelen = sizeof(address);
        message.msg_iov = &vector;
        message.msg_iovlen = 1;
        length = ::recvmsg(socket.value, &message, MSG_PEEK | MSG_DONTWAIT | MSG_TRUNC);
        if (length < 0 && errno == EINTR) continue;
        if (length < 0) return false;
        addressBytes = PollRecordAddressBytes(socket, message.msg_namelen);
        return true;
    }
}

static bool PollScannedDataQueued(Socket& socket, int lowWater) {
    std::unique_lock<std::mutex> peekLock(socket.peekMutex, std::defer_lock);
    if (const auto hook = g_pollRecordScanBlockedForTests.load()) {
        while (!peekLock.try_lock()) hook();
    } else {
        peekLock.lock();
    }
    int savedOffset = -1;
    socklen_t savedLength = sizeof(savedOffset);
    if (::getsockopt(socket.value, SOL_SOCKET, HostPeekOffset, &savedOffset, &savedLength) != 0)
        throw std::runtime_error("poll: querying the peek offset of socket descriptor " + std::to_string(socket.value) + " failed, host errno " + std::to_string(errno));
    const PollPeekOffset restore{socket.value, savedOffset};
    ssize_t length = 0;
    int addressBytes = 0;
    if (!PollPeekRecord(socket, -1, length, addressBytes)) return false;
    long long total = length + addressBytes;
    if (total >= lowWater) return true;
    const long long queuedData = socket.type == 5 ? PollQueuedBytes(socket.value) : -1;
    long long dataOffset = length;
    if (const auto hook = g_pollRecordScanForTests.load()) hook();
    for (;;) {
        if (queuedData >= 0 && dataOffset >= queuedData) return false;
        if (dataOffset > INT_MAX) return false;
        if (!PollPeekRecord(socket, static_cast<int>(dataOffset), length, addressBytes)) return false;
        total += length + addressBytes;
        dataOffset += length;
        if (total >= lowWater) return true;
    }
}
#endif

static bool PollDataQueued(std::uintptr_t value, bool pipe, short host, int lowWater, Socket* socket) {
    const auto descriptor = static_cast<NativeSocket>(value);
#ifndef _WIN32
    int queued = 0;
    if (pipe) {
        const int flags = ::fcntl(descriptor, F_GETFL);
        if (flags < 0) throw std::runtime_error("poll: querying pipe descriptor " + std::to_string(descriptor) + " failed, host errno " + std::to_string(errno));
        if ((flags & O_ACCMODE) == O_WRONLY) return false;
        if (::ioctl(descriptor, FIONREAD, &queued) != 0) throw std::runtime_error("poll: querying pipe descriptor " + std::to_string(descriptor) + " failed, host errno " + std::to_string(errno));
        return queued > 0;
    }
#endif
    bool listening = false;
    if (GuestSockets::NativeListening(value, listening) && listening) return true;
    if (socket && socket->type == 2) {
        if (lowWater <= PollMinimumRecordBytes(*socket)) return (host & (NativePollIn | POLLRDNORM)) != 0;
#ifdef __linux__
        return PollScannedDataQueued(*socket, lowWater);
#else
        NotImplemented_nid_no_patch("poll: POLLINIGNEOF on a datagram socket whose SO_RCVLOWAT is above the sender-address bytes of a queued datagram");
#endif
    }
    if (socket && socket->type == 5) {
        if (PollQueuedBytes(descriptor) <= 0) return false;
        if (lowWater <= PollMinimumRecordBytes(*socket)) return true;
#ifdef __linux__
        return PollScannedDataQueued(*socket, lowWater);
#else
        NotImplemented_nid_no_patch("poll: POLLINIGNEOF on a sequenced-packet socket whose SO_RCVLOWAT is above the sender-address bytes of a queued record");
#endif
    }
    int type = 0;
#ifdef _WIN32
    static_cast<void>(pipe);
    int length = sizeof(type);
    if (::getsockopt(descriptor, SOL_SOCKET, SO_TYPE, reinterpret_cast<char*>(&type), &length) != 0)
#else
    socklen_t length = sizeof(type);
    if (::getsockopt(descriptor, SOL_SOCKET, SO_TYPE, &type, &length) != 0)
#endif
        throw std::runtime_error("poll: querying the receive buffer of a socket failed, errno " + std::to_string(NativeError()));
    const auto queuedBytes = PollQueuedBytes(descriptor);
    if (type == SOCK_DGRAM) return (host & (NativePollIn | POLLRDNORM)) != 0;
    return queuedBytes >= static_cast<long long>(type == SOCK_STREAM ? lowWater : 1);
}

#ifdef __APPLE__
static bool SocketErrorPending(NativeSocket descriptor) {
    char probe = 0;
    ssize_t received = 0;
    do {
        received = ::recv(descriptor, &probe, sizeof(probe), MSG_PEEK | MSG_DONTWAIT);
    } while (received < 0 && errno == EINTR);
    return received < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != ENOTCONN;
}
#endif

#ifdef _WIN32
static bool HostNullOrClosedDevice(HANDLE handle) {
    struct DeviceInformation {
        ULONG type;
        ULONG characteristics;
    };
    using QueryVolumeInformation = LONG(NTAPI*)(HANDLE, PipeIoStatus*, void*, ULONG, int);
    constexpr int DeviceInformationClass = 4;
    constexpr ULONG NullDeviceType = 0x15;
    constexpr LONG InvalidHandleStatus = static_cast<LONG>(0xC0000008);
    static const auto query = reinterpret_cast<QueryVolumeInformation>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryVolumeInformationFile")));
    if (!query) throw std::runtime_error("poll: NtQueryVolumeInformationFile is unavailable");
    PipeIoStatus status{};
    DeviceInformation device{};
    const LONG result = query(handle, &status, &device, sizeof(device), DeviceInformationClass);
    return result == InvalidHandleStatus || (result >= 0 && device.type == NullDeviceType);
}

static bool PollUnsupported(int descriptor) {
    if (IsMessageQueueDescriptor_nid_no_patch(descriptor)) return true;
    const auto handle = WindowsDescriptorHandle_nid_no_patch(descriptor);
    if (handle == INVALID_HANDLE_VALUE) return false;
    const DWORD type = GetFileType(handle);
    if (type == FILE_TYPE_UNKNOWN && GetLastError() == ERROR_INVALID_HANDLE) return false;
    return type != FILE_TYPE_DISK && type != FILE_TYPE_PIPE && !HostNullOrClosedDevice(handle) && WindowsDescriptorHandle_nid_no_patch(descriptor) == handle;
}

static bool PollKindRecorded(int descriptor) {
    std::shared_ptr<void> owner;
    std::uintptr_t value = 0;
    return Find(descriptor) || KernelFindSocketNative_nid_no_patch(descriptor, &owner, &value) || IsKqueueDescriptor_nid_no_patch(descriptor)
        || IsKsemDescriptor_nid_no_patch(descriptor) || File::IsNullDevice(descriptor) || File::IsRandomDevice(descriptor) || File::IsVnode(descriptor);
}
#endif

static int PollDescriptors(GuestPollDescriptor* descriptors, std::uint32_t count, int timeout) {
    if (timeout < -1) return Fail(22);
    if (count && !descriptors) return Fail(14);
    std::vector<std::shared_ptr<void>> held;
    std::vector<NativePollDescriptor> native;
    std::vector<std::uint32_t> owners;
    std::vector<std::uint32_t> pipes;
    std::vector<std::uint32_t> kqueues;
    std::vector<int> readers;
    std::vector<std::pair<std::size_t, std::shared_ptr<Socket>>> guestSockets;
    std::vector<std::size_t> forwardedSockets;
    int ready = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        auto& entry = descriptors[i];
        entry.revents = 0;
        if (entry.descriptor < 0) continue;
        const bool unknownEvents = (entry.events & ~GuestPollAccepted) != 0;
        std::shared_ptr<void> owner;
        std::uintptr_t value = 0;
        if (auto socket = Find(entry.descriptor)) {
            value = static_cast<std::uintptr_t>(socket->value);
            if (entry.events & GuestPollReadable) readers.push_back(entry.descriptor);
            guestSockets.emplace_back(native.size(), socket);
            owner = std::move(socket);
        } else if (!KernelFindSocketNative_nid_no_patch(entry.descriptor, &owner, &value)) {
            if (!DescriptorIsOpen_nid_no_patch(entry.descriptor)) {
                entry.revents = GuestPollInvalid;
                ++ready;
                continue;
            }
            if (IsKqueueDescriptor_nid_no_patch(entry.descriptor)) {
                kqueues.push_back(i);
                continue;
            }
            if (IsKsemDescriptor_nid_no_patch(entry.descriptor) || File::IsNullDevice(entry.descriptor)) {
                entry.revents = unknownEvents ? GuestPollInvalid : static_cast<short>(entry.events & GuestPollVnodeReady);
                if (entry.revents) ++ready;
                continue;
            }
            if (File::IsRandomDevice(entry.descriptor)) {
                const short readable = static_cast<short>(entry.events & GuestPollReadable);
                entry.revents = readable != 0 ? readable : entry.events;
                if ((entry.revents & GuestPollHangUp) != 0) entry.revents = static_cast<short>(entry.revents & ~GuestPollWritable);
                if (entry.revents) ++ready;
                continue;
            }
            if (File::IsVnode(entry.descriptor)) {
                if (unknownEvents) UnsupportedPollEvents(entry.events, "a file or directory");
                entry.revents = static_cast<short>(entry.events & GuestPollVnodeReady);
                if (entry.revents) ++ready;
                continue;
            }
            if (entry.descriptor <= 2) {
                if (unknownEvents) UnsupportedPollEvents(entry.events, "a standard descriptor");
                entry.revents = static_cast<short>(entry.descriptor == 0 ? 0 : entry.events & GuestPollWritable);
                if (entry.revents) ++ready;
                continue;
            }
#ifdef _WIN32
            short revents = 0;
            if (!PipeReadiness(entry.descriptor, entry.events, revents))
#else
            if (!IsPipe(entry.descriptor, entry.events))
#endif
            {
                if (!DescriptorIsOpen_nid_no_patch(entry.descriptor)) {
                    entry.revents = GuestPollInvalid;
                    ++ready;
                    continue;
                }
#ifdef _WIN32
                if (!PollUnsupported(entry.descriptor)) {
                    if (PollKindRecorded(entry.descriptor) || PipeReadiness(entry.descriptor, entry.events, revents)) --i;
                    else pipes.push_back(i);
                    continue;
                }
#endif
                throw std::runtime_error("poll: descriptor " + std::to_string(entry.descriptor) + " is neither a socket, a pipe, a file, a directory nor a kqueue");
            }
            pipes.push_back(i);
            continue;
        } else {
            if (entry.events & GuestPollReadable) readers.push_back(entry.descriptor);
            forwardedSockets.push_back(native.size());
        }
        NativePollDescriptor request{};
        request.fd = static_cast<decltype(request.fd)>(value);
        for (const auto& flag : RequestFlags)
            if (entry.events & flag.guest) request.events = static_cast<short>(request.events | flag.native);
#ifdef __linux__
        if (entry.events & GuestPollReadBand) request.events = static_cast<short>(request.events | POLLPRI);
#endif
        native.push_back(request);
        owners.push_back(i);
        held.push_back(std::move(owner));
    }
#ifndef _WIN32
    const std::size_t socketCount = native.size();
    for (const auto index : pipes) {
        NativePollDescriptor request{};
        request.fd = descriptors[index].descriptor;
        for (const auto& flag : RequestFlags)
            if (descriptors[index].events & flag.guest) request.events = static_cast<short>(request.events | flag.native);
        native.push_back(request);
        owners.push_back(index);
    }
#endif
    if (native.empty() && pipes.empty() && kqueues.empty()) {
        if (ready || timeout == 0) return ready;
        if (timeout < 0) return pause_nid_postfix();
#ifdef _WIN32
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout);
        for (;;) {
            PreciseSleepUntil(std::min(deadline, std::chrono::steady_clock::now() + std::chrono::milliseconds(SocketCloseCheckMilliseconds)));
            if (TimedWait::ReapDeliveryDrain()) return Fail(4);
            if (std::chrono::steady_clock::now() >= deadline) return 0;
        }
#else
        PreciseSleepUs(static_cast<unsigned long long>(timeout) * 1000);
        return 0;
#endif
    }
    const ReadWatch watch(readers);
    const std::size_t watched = native.size();
    if (!readers.empty()) {
        NativePollDescriptor request{};
        request.fd = ThreadWaker().value;
#ifdef _WIN32
        request.events = POLLRDNORM;
#else
        request.events = POLLIN;
#endif
        native.push_back(request);
    }
    std::vector<short> shutAt(watched, 0);
    std::vector<Socket*> guestAt(watched, nullptr);
    for (const auto& [index, socket] : guestSockets) guestAt[index] = socket.get();
    const auto refreshShut = [&] {
        int shut = 0;
        const auto refresh = [&](std::size_t index, bool receiveShut, bool sendShut) {
            const short events = descriptors[owners[index]].events;
            const short readable = receiveShut ? static_cast<short>(events & GuestPollReadable) : short{0};
            const short hangUp = receiveShut && sendShut ? GuestPollHangUp : short{0};
            if (events & GuestPollIgnoreEof) shutAt[index] = hangUp ? static_cast<short>(events & GuestPollWritable) : short{0};
            else shutAt[index] = static_cast<short>(readable | hangUp);
            if (shutAt[index]) ++shut;
        };
        for (const auto& [index, socket] : guestSockets) {
            bool receiveShut;
            bool sendShut;
            {
                std::lock_guard lock(socket->modeMutex);
                receiveShut = socket->receiveShut;
                sendShut = socket->sendShut;
            }
#ifdef _WIN32
            const bool peerGone = SequencedPeerGone(*socket);
            receiveShut = receiveShut || peerGone || ReceiveEnded(*socket);
            sendShut = sendShut || peerGone;
#endif
            refresh(index, receiveShut, sendShut);
        }
        for (const auto index : forwardedSockets) {
            const auto* socket = static_cast<const KernelSocketPoll::NativeOwner*>(held[index].get());
            const unsigned flags = socket->shutdownFlags.load();
            refresh(index, (flags & KernelSocketPoll::ReceiveShut) != 0, (flags & KernelSocketPoll::SendShut) != 0);
        }
        return shut;
    };
    bool readinessDropped = false;
    const auto collect = [&](std::size_t i, bool pipe) {
        auto& entry = descriptors[owners[i]];
        if (entry.revents == GuestPollInvalid) {
            ++ready;
            return;
        }
        const short host = native[i].revents;
        bool forwardedStream = false;
#ifdef _WIN32
        forwardedStream = !guestAt[i] && (host & (POLLHUP | POLLERR)) != 0 && NativeStream(native[i].fd);
        if (forwardedStream) {
            const bool sendShut = (static_cast<const KernelSocketPoll::NativeOwner*>(held[i].get())->shutdownFlags.load() & KernelSocketPoll::SendShut) != 0;
            native[i].revents = ClosedStreamEvents(sendShut, host, native[i].events);
        }
#endif
#if defined(_WIN32) || defined(__APPLE__)
        if (!pipe) native[i].revents = ClosedStreamEvents(entry.descriptor, native[i].revents, native[i].events);
#elif defined(__linux__)
        if (!pipe && guestAt[i] && NeverConnectedStream(*guestAt[i])) {
            native[i].revents = static_cast<short>(native[i].revents & ~(POLLHUP | POLLOUT | POLLWRNORM));
            if (host && !native[i].revents) readinessDropped = true;
        }
#endif
        short revents = native[i].revents;
        if (!pipe && (entry.events & GuestPollPriority) && (revents & NativePollPriority) == 0 && UrgentPending(native[i].fd)) {
            revents = static_cast<short>(revents | NativePollPriority | POLLRDBAND);
        }
        for (const auto& flag : RequestFlags)
            if ((entry.events & flag.guest) && (revents & flag.native))
                entry.revents = static_cast<short>(entry.revents | flag.guest);
        for (const auto& flag : StatusFlags)
            if (revents & flag.native) entry.revents = static_cast<short>(entry.revents | flag.guest);
#ifdef __linux__
        if (!pipe && (entry.events & GuestPollReadBand) && (revents & POLLPRI)) entry.revents = static_cast<short>(entry.revents | GuestPollReadBand);
#endif
        Socket* const socket = pipe ? nullptr : guestAt[i];
        const bool stream = socket ? socket->type == 1 : forwardedStream;
        if ((pipe || stream) && (entry.revents & GuestPollError)) entry.revents = static_cast<short>((entry.revents & ~GuestPollError) | GuestPollHangUp);
        if ((pipe || stream) && (entry.revents & GuestPollHangUp))
            entry.revents = static_cast<short>((entry.revents & ~GuestPollWritable) | (entry.events & GuestPollReadable));
        if (!pipe) entry.revents = static_cast<short>(entry.revents | shutAt[i]);
#ifndef _WIN32
        if (entry.revents & GuestPollHangUp) entry.revents = static_cast<short>(entry.revents & ~GuestPollWritable);
#else
        if (shutAt[i] & GuestPollHangUp) entry.revents = static_cast<short>(entry.revents & ~GuestPollWritable);
#endif
        if ((entry.events & GuestPollIgnoreEof) && entry.revents) {
            if (entry.revents & GuestPollHangUp)
                entry.revents = static_cast<short>((entry.revents & ~GuestPollHangUp) | (entry.events & GuestPollWritable));
            const bool receiveShut = !pipe && (entry.revents & GuestPollReadable) && (socket ? ReceiveEnded(*socket)
                : (static_cast<const KernelSocketPoll::NativeOwner*>(held[i].get())->shutdownFlags.load() & KernelSocketPoll::ReceiveShut) != 0);
#ifdef _WIN32
            const bool errorPending = (host & POLLERR) != 0 && !receiveShut;
#elif defined(__APPLE__)
            const bool errorPending = !pipe && (entry.revents & GuestPollReadable) && ((host & POLLERR) != 0 || SocketErrorPending(native[i].fd));
#else
            const bool errorPending = !pipe && (host & POLLERR) != 0;
#endif
            if ((entry.revents & GuestPollReadable) && !errorPending) {
                int lowWater = 1;
                if (socket) {
                    std::lock_guard lock(socket->modeMutex);
                    lowWater = std::max(1, socket->options.receiveLowWater);
                }
                if (receiveShut || !PollDataQueued(static_cast<std::uintptr_t>(native[i].fd), pipe, host, lowWater, socket))
                    entry.revents = static_cast<short>(entry.revents & ~GuestPollReadable);
            }
            if (!entry.revents) readinessDropped = true;
        }
        if (entry.revents) ++ready;
    };
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout < 0 ? 0 : timeout);
    const auto repollAfterReuse = [&] {
        if (timeout < 0) return poll_nid_postfix(descriptors, count, -1);
        const auto left = std::chrono::duration_cast<std::chrono::microseconds>(deadline - std::chrono::steady_clock::now()).count();
        return poll_nid_postfix(descriptors, count, static_cast<int>(std::max<long long>(0, (left + 999) / 1000)));
    };
#ifdef __APPLE__
    bool waitsForUrgent = false;
    for (std::size_t i = 0; i < socketCount && !waitsForUrgent; ++i) {
        waitsForUrgent = (descriptors[owners[i]].events & GuestPollPriority) != 0;
    }
#else
    constexpr bool waitsForUrgent = false;
#endif
#ifdef _WIN32
    std::vector<bool> pipeReplaced(pipes.size());
    const bool fastSlices = !pipes.empty() || !kqueues.empty();
#else
    const bool fastSlices = !kqueues.empty() || waitsForUrgent;
#endif
    const bool sliced = fastSlices || !held.empty();
    const int step = fastSlices ? 1 : SocketCloseCheckMilliseconds;
    const auto anyUrgentPending = [&]() -> bool {
#ifdef __APPLE__
        for (std::size_t i = 0; i < socketCount; ++i) {
            const auto& entry = descriptors[owners[i]];
            if ((entry.events & GuestPollPriority) != 0 && (native[i].revents & NativePollPriority) == 0 && UrgentPending(native[i].fd)) return true;
        }
#endif
        return false;
    };
    for (;;) {
        int checkedReady = 0;
        bool closed = false;
        for (std::size_t i = 0; i < held.size(); ++i) {
            if (SocketStillHeld(descriptors[owners[i]].descriptor, held[i].get())) continue;
            if (Find(descriptors[owners[i]].descriptor)) return repollAfterReuse();
            descriptors[owners[i]].revents = GuestPollInvalid;
            closed = true;
        }
        const bool urgent = anyUrgentPending();
#ifdef _WIN32
        for (std::size_t i = 0; i < pipes.size(); ++i) {
            auto& entry = descriptors[pipes[i]];
            const bool replaced = !PipeReadiness(entry.descriptor, entry.events, entry.revents);
            if (replaced && pipeReplaced[i] && (PollUnsupported(entry.descriptor) || PollKindRecorded(entry.descriptor) || !DescriptorIsOpen_nid_no_patch(entry.descriptor)))
                return repollAfterReuse();
            pipeReplaced[i] = replaced;
            if (entry.revents) ++checkedReady;
        }
#endif
        for (const auto index : kqueues) {
            auto& entry = descriptors[index];
            const auto readable = KqueueReadable(entry.descriptor);
            if (!readable && DescriptorIsOpen_nid_no_patch(entry.descriptor)) {
                if (timeout < 0) return poll_nid_postfix(descriptors, count, -1);
                const auto left = std::chrono::duration_cast<std::chrono::microseconds>(deadline - std::chrono::steady_clock::now()).count();
                return poll_nid_postfix(descriptors, count, static_cast<int>(std::max<long long>(0, (left + 999) / 1000)));
            }
            entry.revents = !readable ? GuestPollInvalid : *readable ? static_cast<short>(entry.events & GuestPollReadable) : short{0};
            if (entry.revents) ++checkedReady;
        }
        int slice = 0;
        if (!ready && !checkedReady && !urgent && !closed && !refreshShut()) {
            if (!sliced) {
                const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
                slice = timeout < 0 ? -1 : static_cast<int>(std::clamp<long long>(left, 0, INT_MAX));
            } else if (timeout < 0) slice = step;
            else {
                const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
                slice = static_cast<int>(std::clamp<long long>(left, 0, step));
            }
        }
        if (!native.empty()) {
            for (auto& request : native) request.revents = 0;
#ifdef _WIN32
            if (GuestSockets::PollWithRefusals(native.data(), native.size(), slice) < 0) return Fail(NativeError());
#else
            if (::poll(native.data(), static_cast<nfds_t>(native.size()), slice) < 0) return Fail(NativeError());
#endif
#ifdef __APPLE__
            for (std::size_t i = 0; i < socketCount; ++i)
                if (native[i].events == 0) native[i].revents = static_cast<short>(native[i].revents | UnrequestedHangUp(descriptors[owners[i]].descriptor, native[i].fd));
#endif
        } else if (!ready && !checkedReady && !urgent) {
            const auto wake = std::chrono::steady_clock::now() + std::chrono::milliseconds(1);
            PreciseSleepUntil(timeout < 0 ? wake : std::min(deadline, wake));
        }
        for (std::size_t i = 0; i < held.size(); ++i) {
            if (SocketStillHeld(descriptors[owners[i]].descriptor, held[i].get())) continue;
            if (Find(descriptors[owners[i]].descriptor)) return repollAfterReuse();
            descriptors[owners[i]].revents = GuestPollInvalid;
            closed = true;
        }
        int socketReady = 0;
        for (std::size_t i = 0; i < watched; ++i)
            if (native[i].revents) ++socketReady;
        const bool woken = !readers.empty() && native[watched].revents != 0;
        if (woken) DrainWaker(native[watched].fd);
        const int shutReady = refreshShut();
        const bool expired = timeout >= 0 && std::chrono::steady_clock::now() >= deadline;
        if (ready || checkedReady || urgent || socketReady || shutReady || expired || closed || (!sliced && !woken)) {
            ready += checkedReady;
            readinessDropped = false;
#ifdef _WIN32
            for (std::size_t i = 0; i < watched; ++i) collect(i, false);
            if (!ready && expired && timeout > 0 && TimedWait::ReapDeliveryDrain()) return Fail(4);
#else
            for (std::size_t i = 0; i < watched; ++i) collect(i, i >= socketCount);
#endif
            if (ready || !readinessDropped || expired) return ready;
            for (std::size_t i = 0; i < watched; ++i) descriptors[owners[i]].revents = 0;
            const auto wake = std::chrono::steady_clock::now() + std::chrono::milliseconds(step);
            PreciseSleepUntil(timeout < 0 ? wake : std::min(deadline, wake));
        }
#ifdef _WIN32
        if (TimedWait::ReapDeliveryDrain()) return Fail(4);
#endif
    }
}

int APS5_VABI poll_nid_postfix(GuestPollDescriptor* descriptors, std::uint32_t count, int timeout) {
    if (timeout < -1) return Fail(22);
    if (count > 1024) {
        GuestResourceLimit limit{};
        if (getrlimit_nid_postfix(8, &limit) == 0 && static_cast<std::int64_t>(count) > limit.rlim_max) return Fail(22);
    }
    if (count && !descriptors) return Fail(14);
    std::vector<GuestPollDescriptor> local;
    try {
        local.resize(count);
    } catch (const std::bad_alloc&) {
        return Fail(12);
    }
    const auto bytes = local.size() * sizeof(GuestPollDescriptor);
    if (count && !GuestCopyIn_nid_no_patch(local.data(), descriptors, bytes)) return Fail(14);
    const int result = PollDescriptors(local.data(), count, timeout);
    if (result >= 0 && count && !GuestCopyOut_nid_no_patch(descriptors, local.data(), bytes)) return Fail(14);
    return result;
}
}

extern "C" bool GuestSocketReadGuest_nid_no_patch(void* destination, const void* source, std::size_t bytes) {
    return ::ReadGuest(destination, source, bytes);
}

extern "C" void GuestSocketConnectStartForTests_nid_no_patch(void (*hook)(int descriptor)) {
    g_connectStartForTests.store(hook);
}

extern "C" void GuestSocketClosingForTests_nid_no_patch(void (*hook)(int descriptor)) {
    g_closingForTests.store(hook);
}

extern "C" void GuestSocketWaitEnteredForTests_nid_no_patch(void (*hook)()) {
    g_waitEnteredForTests.store(hook);
}

std::int64_t APS5_VABI recv_nid_postfix(int descriptor, void* buffer, std::uint64_t length, int flags) {
    return ThreadCancel::Io([&] { return File::WithIoDescriptor(descriptor, [&](int descriptor) {
        return Receive(descriptor, buffer, length, flags);
    }); });
}
std::int64_t APS5_VABI recvfrom_nid_postfix(int descriptor, void* buffer, std::uint64_t length,
    int flags, void* address, std::uint32_t* addressLength) {
    return ThreadCancel::Io([&] { return ReceiveFrom(descriptor, buffer, length, flags, address, addressLength); });
}
extern "C" void GuestSocketPollRecordScanForTests_nid_no_patch(void (*hook)()) {
    g_pollRecordScanForTests.store(hook);
}

extern "C" void GuestSocketPollScanBlockedForTests_nid_no_patch(void (*hook)()) {
    g_pollRecordScanBlockedForTests.store(hook);
}

extern "C" void GuestSocketReceiveHeldForTests_nid_no_patch(void (*hook)()) {
    g_receiveHeldForTests.store(hook);
}

#ifdef _WIN32
bool GuestSockets::PollUnsupported(int descriptor) {
    return ::PollUnsupported(descriptor);
}
#endif

std::int64_t GuestSockets::Read(int descriptor, void* buffer, std::size_t length) {
    if (length == 0) return Transfers(descriptor) ? 0 : Fail(9);
    return Receive(descriptor, buffer, std::min<std::size_t>(length, INT_MAX), 0);
}

std::int64_t GuestSockets::Write(int descriptor, const void* buffer, std::size_t length) {
    return send_nid_postfix(descriptor, buffer, length, 0);
}

std::int64_t GuestSockets::Readv(int descriptor, const Iovec* iov, int iovcnt) {
    std::size_t total = 0;
    for (int i = 0; i < iovcnt; ++i) {
        if (iov[i].base == nullptr && iov[i].length != 0) return Fail(14);
        if (iov[i].length > static_cast<std::size_t>(INT_MAX) - total) return Fail(22);
        total += iov[i].length;
    }
    if (total == 0) return Transfers(descriptor) ? 0 : Fail(9);
    std::vector<char> buffer;
    try {
        buffer.resize(total);
    } catch (const std::bad_alloc&) {
        return Fail(12);
    }
    const auto result = Read(descriptor, buffer.data(), total);
    if (result < 0) return result;
    std::size_t copied = 0;
    for (int i = 0; i < iovcnt && copied < static_cast<std::size_t>(result); ++i) {
        const auto amount = std::min(iov[i].length, static_cast<std::size_t>(result) - copied);
        if (amount != 0 && !GuestCopyOut_nid_no_patch(iov[i].base, buffer.data() + copied, amount)) return Fail(14);
        copied += amount;
    }
    return result;
}

std::int64_t GuestSockets::Writev(int descriptor, const Iovec* iov, int iovcnt) {
    std::size_t total = 0;
    for (int i = 0; i < iovcnt; ++i) {
        if (iov[i].base == nullptr && iov[i].length != 0) return Fail(14);
        if (iov[i].length > static_cast<std::size_t>(INT_MAX) - total) return Fail(22);
        total += iov[i].length;
    }
    if (total == 0) return Write(descriptor, nullptr, 0);
    std::vector<char> buffer;
    try {
        buffer.resize(total);
    } catch (const std::bad_alloc&) {
        return Fail(12);
    }
    std::size_t copied = 0;
    for (int i = 0; i < iovcnt; ++i) {
        if (iov[i].length != 0 && !GuestCopyIn_nid_no_patch(buffer.data() + copied, iov[i].base, iov[i].length)) return Fail(14);
        copied += iov[i].length;
    }
    return Write(descriptor, buffer.data(), total);
}

extern "C" {
int APS5_VABI _setsockopt_nid_postfix(int descriptor, int level, int option, const void* value, std::uint32_t length) {
    return setsockopt_nid_postfix(descriptor, level, option, value, length);
}
int APS5_VABI _getsockopt_nid_postfix(int descriptor, int level, int option, void* value, std::uint32_t* length) {
    return getsockopt_nid_postfix(descriptor, level, option, value, length);
}
int APS5_VABI _connect_nid_postfix(int descriptor, const void* address, std::uint32_t length) {
    return connect_nid_postfix(descriptor, address, length);
}
int APS5_VABI _listen_nid_postfix(int descriptor, int backlog) {
    return listen_nid_postfix(descriptor, backlog);
}
int APS5_VABI _accept_nid_postfix(int descriptor, void* address, std::uint32_t* length) {
    return accept_nid_postfix(descriptor, address, length);
}
int APS5_VABI _bind_nid_postfix(int descriptor, const void* address, std::uint32_t length) {
    return bind_nid_postfix(descriptor, address, length);
}
int APS5_VABI _getsockname_nid_postfix(int descriptor, void* address, std::uint32_t* length) {
    return getsockname_nid_postfix(descriptor, address, length);
}
int APS5_VABI _getpeername_nid_postfix(int descriptor, void* address, std::uint32_t* length) {
    return getpeername_nid_postfix(descriptor, address, length);
}
std::int64_t APS5_VABI _sendto_nid_postfix(int descriptor, const void* buffer, std::uint64_t length,
    int flags, const void* address, std::uint32_t addressLength) {
    return sendto_nid_postfix(descriptor, buffer, length, flags, address, addressLength);
}
std::int64_t APS5_VABI _recvfrom_nid_postfix(int descriptor, void* buffer, std::uint64_t length,
    int flags, void* address, std::uint32_t* addressLength) {
    return recvfrom_nid_postfix(descriptor, buffer, length, flags, address, addressLength);
}
std::int64_t APS5_VABI _sendmsg_nid_postfix(int descriptor, const GuestMsghdr* message, int flags) {
    return sendmsg_nid_postfix(descriptor, message, flags);
}
std::int64_t APS5_VABI _recvmsg_nid_postfix(int descriptor, GuestMsghdr* message, int flags) {
    return recvmsg_nid_postfix(descriptor, message, flags);
}
}

extern "C" void GuestSocketReadWaitObserverForTest_nid_no_patch(void (*observer)(std::size_t) noexcept) {
    readWaitObserverForTest.store(observer);
}
