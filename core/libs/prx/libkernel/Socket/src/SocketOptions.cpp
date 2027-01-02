#if defined(__APPLE__) && !defined(__APPLE_USE_RFC_3542)
#define __APPLE_USE_RFC_3542 1
#endif
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#ifdef __APPLE__
#include <libproc.h>
#include <unistd.h>
#endif
#endif
#include "prx/libkernel/Socket/include/HostInterfaces.hpp"
#include "prx/libkernel/Socket/include/SocketError.hpp"
#include "prx/libkernel/Socket/include/SocketOptions.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <algorithm>
#include <cstring>
#include <utility>
#include <vector>

namespace GuestSockets {
namespace {

constexpr int GuestAcceptConnection = 0x2;
constexpr int GuestReuseAddress = 0x4;
constexpr int GuestKeepAlive = 0x8;
constexpr int GuestDontRoute = 0x10;
constexpr int GuestBroadcast = 0x20;
constexpr int GuestLinger = 0x80;
constexpr int GuestOobInline = 0x100;
constexpr int GuestAcceptFilter = 0x1000;
constexpr std::uint32_t GuestAcceptFilterArgumentSize = 256;
constexpr int GuestNoSigpipe = 0x800;
constexpr int GuestSendBuffer = 0x1001;
constexpr int GuestReceiveBuffer = 0x1002;
constexpr int GuestSendLowWater = 0x1003;
constexpr int GuestReceiveLowWater = 0x1004;
constexpr int GuestSendTimeout = 0x1005;
constexpr int GuestReceiveTimeout = 0x1006;
constexpr int GuestError = 0x1007;
constexpr int GuestType = 0x1008;
constexpr int GuestNonBlocking = 0x1200;
constexpr int GuestNonBlockingState = 0x100;
constexpr int GuestUnix = 1;
constexpr int GuestTcpNoDelay = 1;
constexpr int GuestReusePort = 0x200;
constexpr int KeptFlags = 0x1 | GuestReuseAddress | 0x40 | GuestReusePort | 0x400 | 0x2000 | 0x10000;
constexpr int WriteOnlyFlags = 0x4000 | 0x8000;
constexpr int GuestTcpNoDelayFlag = 4;
constexpr int GuestTcpMaximumSegment = 2;
constexpr int GuestTcpKeepIdle = 0x100;
constexpr int GuestTcpKeepInterval = 0x200;
constexpr int GuestTcpKeepCount = 0x400;
constexpr int GuestTcpNoPush = 4;
constexpr int GuestTcpNoOptions = 8;
constexpr int GuestTcpOption80 = 0x80;
constexpr int MinimumSegment = 216;
constexpr unsigned int TicksPerSecond = 1000;
constexpr unsigned int DefaultKeepIdle = 7200;
constexpr unsigned int DefaultKeepInterval = 75;
constexpr unsigned int DefaultKeepCount = 8;
constexpr int GuestIpv6Only = 27;
constexpr int GuestIpv6DontFrag = 62;
constexpr int GuestIpTypeOfService = 3;
constexpr int GuestIpTimeToLive = 4;
constexpr int GuestIpMulticastTimeToLive = 10;
constexpr int GuestIpMulticastLoop = 11;
constexpr int GuestIpMulticastInterface = 9;
constexpr int GuestIpAddMembership = 12;
constexpr int GuestIpDropMembership = 13;
constexpr int GuestIpReceiveDestination = 7;
constexpr int GuestIpReceiveInterface = 20;
constexpr int GuestIpReceiveTimeToLive = 65;
constexpr int GuestIpDontFrag = 67;
constexpr std::uint32_t MulticastRequestWithIndex = 12;
constexpr int GuestLocalPeerCredentials = 1;
constexpr int GuestLocalConnectWait = 4;
constexpr int ErrorNotSupported = 45;
constexpr int ErrorAddressInUse = 48;
constexpr int ErrorAddressNotAvailable = 49;

constexpr int ErrorNoEntry = 2;
constexpr int ErrorFault = 14;
constexpr int ErrorInvalid = 22;
constexpr int ErrorDomain = 33;
constexpr int ErrorNoProtocolOption = 42;
constexpr int ErrorNoBuffers = 55;
constexpr int ErrorNotConnected = 57;
constexpr int MaximumReservation = 5592405;
constexpr int MaximumBuffer = 524288;
constexpr int MaximumLinger = 65535;
#ifdef __APPLE__
constexpr int LongestHostLinger = 327;
#endif
constexpr std::int64_t LongestTimeout = 0x7fffffffffffffffLL;

static_assert(sizeof(LingerValue) == 8);

struct GuestTimeval {
    std::int64_t seconds;
    std::int64_t microseconds;
};

std::int64_t TimeoutOf(const GuestTimeval& time) {
    if (time.seconds > INT32_MAX) return LongestTimeout;
    return (time.seconds << 32) + static_cast<std::int64_t>((static_cast<std::uint64_t>(time.microseconds) * ((std::uint64_t{1} << 63) / 500000)) >> 32);
}

GuestTimeval TimevalOf(std::int64_t timeout) {
    return {timeout >> 32, (1000000 * static_cast<std::int64_t>(static_cast<std::uint32_t>(timeout))) >> 32};
}

#ifdef _WIN32
using NativeHandle = SOCKET;
using NativeOptionValue = const char*;
using NativeOptionOutput = char*;
int HostError() { return GuestErrorFromHost(WSAGetLastError()); }
#else
using NativeHandle = int;
using NativeOptionValue = const void*;
using NativeOptionOutput = void*;
int HostError() { return GuestErrorFromHost(errno); }
#endif

int NativeSocketType(NativeHandle handle, int& type) {
    socklen_t size = sizeof(type);
    if (::getsockopt(handle, SOL_SOCKET, SO_TYPE, reinterpret_cast<NativeOptionOutput>(&type), &size)) return HostError();
    return 0;
}

int NativeBoolean(int option) {
    switch (option) {
        case GuestKeepAlive: return SO_KEEPALIVE;
        case GuestDontRoute: return SO_DONTROUTE;
        case GuestBroadcast: return SO_BROADCAST;
        case GuestOobInline: return SO_OOBINLINE;
        default: return -1;
    }
}

bool KeptAsBit(int option, int type) {
#ifdef _WIN32
    if (type == 1) return option == GuestBroadcast;
    if (type == 2) return option == GuestKeepAlive || option == GuestOobInline;
    return false;
#else
    static_cast<void>(option);
    static_cast<void>(type);
    return false;
#endif
}

void EnsureBuffers(SocketOptionState& state, int family, int type) {
    if (state.sendBuffer != 0) return;
    if (family == GuestUnix) {
        state.sendBuffer = type == 2 ? 2048 : 8192;
        state.receiveBuffer = type == 2 ? 4096 : 8192;
    } else {
        state.sendBuffer = type == 1 ? 32768 : 9216;
        state.receiveBuffer = type == 1 ? 65536 : 42080;
    }
    state.sendLowWater = std::min(2048, state.sendBuffer);
    state.receiveLowWater = 1;
}

int TcpFlagBit(int option) {
    switch (option) {
        case GuestTcpNoPush: return 0x1000;
        case GuestTcpNoOptions: return 0x8;
        case GuestTcpOption80: return 0x10000;
        default: return 0;
    }
}

int IpReceiveBit(int option) {
    switch (option) {
        case GuestIpReceiveDestination: return 1;
        case GuestIpReceiveInterface: return 2;
        case GuestIpReceiveTimeToLive: return 4;
        default: return 0;
    }
}

int ReadValue(void* destination, const void* source, std::size_t bytes) {
    return GuestCopyIn_nid_no_patch(destination, source, bytes) ? 0 : ErrorFault;
}

int ReadLinger(LingerValue& guest, const void* value, std::uint32_t length) {
    if (length < sizeof(guest)) return ErrorInvalid;
    if (const int fault = ReadValue(&guest, value, sizeof(guest))) return fault;
    return guest.seconds < 0 || guest.seconds > MaximumLinger ? ErrorDomain : 0;
}

int Copy(void* output, std::uint32_t* length, const void* value, std::uint32_t size) {
    std::uint32_t capacity = 0;
    if (!GuestCopyIn_nid_no_patch(&capacity, length, sizeof(capacity))) return ErrorFault;
    const std::uint32_t count = output ? std::min(capacity, size) : 0;
    const GuestArena::HostWrite lengthWrite(length, sizeof(count));
    const GuestArena::HostWrite valueWrite(count == 0 ? nullptr : output, count);
    if (!lengthWrite.Open() || !valueWrite.Open() || !GuestWritable_nid_no_patch(length, sizeof(count)) ||
        !GuestWritable_nid_no_patch(output, count)) return ErrorFault;
    if (!GuestCopyOut_nid_no_patch(length, &count, sizeof(count))) return ErrorFault;
    if (count != 0 && !GuestCopyOut_nid_no_patch(output, value, count)) return ErrorFault;
    return 0;
}

}

int SendBufferSize(SocketOptionState& state, int family, int type) {
    EnsureBuffers(state, family, type);
    return state.sendBuffer;
}

int SetSocketLevelOption(std::uintptr_t native, SocketOptionState& state, int family, int type, int option, const void* value, std::uint32_t length) {
    const auto handle = static_cast<NativeHandle>(native);
    if (option == GuestAcceptFilter) {
        if (value) {
            if (length < GuestAcceptFilterArgumentSize) return ErrorInvalid;
            std::uint8_t argument[GuestAcceptFilterArgumentSize];
            if (const int fault = ReadValue(argument, value, sizeof(argument))) return fault;
            return ErrorNoEntry;
        }
        bool listening = false;
        if (type != 2 && !NativeListening(native, listening)) return HostError();
        return listening ? 0 : ErrorInvalid;
    }
    if (option == GuestLinger) {
#ifdef _WIN32
        if ((family == 2 || family == 28) && type == 2) return GuestSocketSetUdpLinger_nid_no_patch(&state.udpLinger, value, length);
#endif
        LingerValue guest;
        if (const int error = ReadLinger(guest, value, length)) return error;
#ifdef _WIN32
        linger request{};
        request.l_onoff = guest.enabled != 0 ? 1 : 0;
        request.l_linger = static_cast<u_short>(guest.seconds);
#else
        linger request{};
        request.l_onoff = guest.enabled != 0 ? 1 : 0;
        request.l_linger = guest.seconds;
#endif
#ifdef __APPLE__
        if (guest.seconds > LongestHostLinger) NotImplemented_nid_no_patch("setsockopt: SO_LINGER above 327 seconds on macOS");
        if (::setsockopt(handle, SOL_SOCKET, SO_LINGER_SEC, &request, sizeof(request))) return HostError();
#else
        if (::setsockopt(handle, SOL_SOCKET, SO_LINGER, reinterpret_cast<NativeOptionValue>(&request), sizeof(request))) return HostError();
#endif
        return 0;
    }
    if (option == GuestSendTimeout || option == GuestReceiveTimeout) {
        if (length < sizeof(GuestTimeval)) return ErrorInvalid;
        GuestTimeval time;
        if (const int fault = ReadValue(&time, value, sizeof(time))) return fault;
        if (time.seconds < 0 || time.microseconds < 0 || time.microseconds >= 1000000) return ErrorDomain;
        (option == GuestSendTimeout ? state.sendTimeout : state.receiveTimeout) = TimeoutOf(time);
        return 0;
    }
    if (option == GuestNoSigpipe || option == GuestNonBlocking) {
        if (length < sizeof(int)) return ErrorInvalid;
        int number;
        if (const int fault = ReadValue(&number, value, sizeof(number))) return fault;
        if (option == GuestNoSigpipe) {
            state.noSignal = number != 0;
            return 0;
        }
#ifdef _WIN32
        unsigned long enabled = number != 0;
        if (ioctlsocket(handle, FIONBIO, &enabled)) return HostError();
#else
        int enabled = number != 0;
        if (::ioctl(handle, FIONBIO, &enabled)) return HostError();
#endif
        state.nonblocking = enabled != 0;
        return 0;
    }
    const bool native_boolean = NativeBoolean(option) != -1;
    const bool buffer = option == GuestSendBuffer || option == GuestReceiveBuffer;
    const bool lowWater = option == GuestSendLowWater || option == GuestReceiveLowWater;
    if (native_boolean || buffer || lowWater) {
        if (length < sizeof(int)) return ErrorInvalid;
        int number;
        if (const int fault = ReadValue(&number, value, sizeof(number))) return fault;
        if (buffer || lowWater) {
            if (number < 1) return ErrorInvalid;
            EnsureBuffers(state, family, type);
            const bool send = option == GuestSendBuffer || option == GuestSendLowWater;
            int& size = send ? state.sendBuffer : state.receiveBuffer;
            int& mark = send ? state.sendLowWater : state.receiveLowWater;
            if (lowWater) {
                mark = std::min(number, size);
                return 0;
            }
            if (number > MaximumReservation) return ErrorNoBuffers;
            const int nativeOption = send ? SO_SNDBUF : SO_RCVBUF;
            if (::setsockopt(handle, SOL_SOCKET, nativeOption, reinterpret_cast<NativeOptionValue>(&number), sizeof(number))) return HostError();
            size = std::min(number, MaximumBuffer);
            mark = std::min(mark, size);
            return 0;
        }
        const int enabled = number != 0 ? 1 : 0;
        if (KeptAsBit(option, type)) {
            state.keptFlags = enabled != 0 ? state.keptFlags | option : state.keptFlags & ~option;
            return 0;
        }
        if (::setsockopt(handle, SOL_SOCKET, NativeBoolean(option), reinterpret_cast<NativeOptionValue>(&enabled), sizeof(enabled))) return HostError();
        return 0;
    }
    if ((option & (KeptFlags | WriteOnlyFlags)) != 0 && (option & (option - 1)) == 0) {
        if (length < sizeof(int)) return ErrorInvalid;
        int number;
        if (const int fault = ReadValue(&number, value, sizeof(number))) return fault;
        if ((option & KeptFlags) == 0) return 0;
        const int flags = number != 0 ? state.keptFlags | option : state.keptFlags & ~option;
        if (option == GuestReuseAddress || option == GuestReusePort) {
#ifdef _WIN32
            const int reuseAddress = (flags & (GuestReuseAddress | GuestReusePort)) != 0 ? 1 : 0;
#else
            const int reuseAddress = (flags & GuestReuseAddress) != 0 ? 1 : 0;
            const int reusePort = (flags & GuestReusePort) != 0 ? 1 : 0;
            if (::setsockopt(handle, SOL_SOCKET, SO_REUSEPORT, reinterpret_cast<NativeOptionValue>(&reusePort), sizeof(reusePort))) return HostError();
#endif
            if (::setsockopt(handle, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<NativeOptionValue>(&reuseAddress), sizeof(reuseAddress))) return HostError();
        }
        state.keptFlags = flags;
        return 0;
    }
    return ErrorNoProtocolOption;
}

bool NativeListening(std::uintptr_t native, bool& listening) {
#ifdef __APPLE__
    socket_fdinfo info{};
    if (proc_pidfdinfo(getpid(), static_cast<int>(native), PROC_PIDFDSOCKETINFO, &info, sizeof(info)) != static_cast<int>(sizeof(info))) return false;
    listening = (info.psi.soi_options & SO_ACCEPTCONN) != 0;
#else
    int accepting = 0;
    socklen_t size = sizeof(accepting);
    if (::getsockopt(static_cast<NativeHandle>(native), SOL_SOCKET, SO_ACCEPTCONN, reinterpret_cast<NativeOptionOutput>(&accepting), &size)) return false;
    listening = accepting != 0;
#endif
    return true;
}

int GetSocketLevelOption(std::uintptr_t native, SocketOptionState& state, int family, int type, int option, void* value, std::uint32_t* length, bool mayLoseReset, [[maybe_unused]] bool receiveShut) {
    const auto handle = static_cast<NativeHandle>(native);
    if (option == GuestAcceptFilter) {
        bool listening = false;
        if (type != 2 && !NativeListening(native, listening)) return HostError();
        return ErrorInvalid;
    }
    if (option == GuestLinger) {
#ifdef _WIN32
        if ((family == 2 || family == 28) && type == 2) return GuestSocketGetUdpLinger_nid_no_patch(&state.udpLinger, value, length);
#endif
        linger current{};
        socklen_t size = sizeof(current);
#ifdef __APPLE__
        if (::getsockopt(handle, SOL_SOCKET, SO_LINGER_SEC, &current, &size)) return HostError();
#else
        if (::getsockopt(handle, SOL_SOCKET, SO_LINGER, reinterpret_cast<NativeOptionOutput>(&current), &size)) return HostError();
#endif
        const LingerValue guest{current.l_onoff != 0 ? GuestLinger : 0, static_cast<std::int32_t>(current.l_linger)};
        return Copy(value, length, &guest, sizeof(guest));
    }
    if (option == GuestSendTimeout || option == GuestReceiveTimeout) {
        const GuestTimeval time = TimevalOf(option == GuestSendTimeout ? state.sendTimeout : state.receiveTimeout);
        return Copy(value, length, &time, sizeof(time));
    }
    int number = 0;
    if (KeptAsBit(option, type)) {
        number = state.keptFlags & option;
    } else if (const int nativeOption = NativeBoolean(option); nativeOption != -1) {
        int enabled = 0;
        socklen_t size = sizeof(enabled);
        if (::getsockopt(handle, SOL_SOCKET, nativeOption, reinterpret_cast<NativeOptionOutput>(&enabled), &size)) return HostError();
        number = enabled != 0 ? option : 0;
    } else if (option == GuestAcceptConnection) {
        bool listening = false;
        if (!NativeListening(native, listening)) return HostError();
        number = listening ? GuestAcceptConnection : 0;
    } else if (option == GuestType) {
        number = type;
    } else if ((option & KeptFlags) != 0 && (option & (option - 1)) == 0) {
        number = state.keptFlags & option;
    } else if (option == GuestNoSigpipe) {
        number = state.noSignal ? GuestNoSigpipe : 0;
    } else if (option == GuestNonBlocking) {
        number = state.nonblocking ? GuestNonBlockingState : 0;
    } else if (option == GuestError) {
        int pending = 0;
        socklen_t size = sizeof(pending);
        if (::getsockopt(handle, SOL_SOCKET, SO_ERROR, reinterpret_cast<NativeOptionOutput>(&pending), &size)) return HostError();
#ifdef _WIN32
        if (type == 1) pending = StreamPendingError(handle, pending, receiveShut);
        if (pending != 0 && AlreadyReported(pending, state.reportedError)) pending = 0;
        else if (pending != 0) state.reportedError = pending;
#else
        if (pending == 0) pending = std::exchange(state.keptError, 0);
#endif
#ifdef __linux__
        if (mayLoseReset) {
            if (state.reportedError != 0) pending = 0;
            else if ((pending == 0 || pending == EPIPE) && StreamWasReset(handle)) pending = ECONNRESET;
            if (pending != 0) state.reportedError = pending;
        }
#else
        static_cast<void>(mayLoseReset);
#endif
        number = pending == 0 ? 0 : GuestErrorFromHost(pending);
    } else if (option == GuestSendBuffer || option == GuestReceiveBuffer || option == GuestSendLowWater || option == GuestReceiveLowWater) {
        EnsureBuffers(state, family, type);
        number = option == GuestSendBuffer ? state.sendBuffer : option == GuestReceiveBuffer ? state.receiveBuffer
            : option == GuestSendLowWater ? state.sendLowWater : state.receiveLowWater;
    } else {
        return ErrorNoProtocolOption;
    }
    return Copy(value, length, &number, sizeof(number));
}

bool HasPeer(std::uintptr_t native) {
    sockaddr_storage peer{};
    socklen_t size = sizeof(peer);
    return ::getpeername(static_cast<NativeHandle>(native), reinterpret_cast<sockaddr*>(&peer), &size) == 0;
}

int SetTcpLevelOption(std::uintptr_t native, SocketOptionState& state, bool tcp, int option, const void* value, std::uint32_t length) {
    if (!tcp) return ErrorInvalid;
    if (option != GuestTcpNoDelay && option != GuestTcpMaximumSegment && option != GuestTcpKeepIdle && option != GuestTcpKeepInterval &&
        option != GuestTcpKeepCount && TcpFlagBit(option) == 0)
        return ErrorNoProtocolOption;
    if (length < sizeof(int)) return ErrorInvalid;
    int number;
    if (const int fault = ReadValue(&number, value, sizeof(number))) return fault;
    if (const int bit = TcpFlagBit(option); bit != 0) {
        state.tcpFlags = number != 0 ? state.tcpFlags | bit : state.tcpFlags & ~bit;
        return 0;
    }
    const auto unsignedNumber = static_cast<unsigned int>(number);
    if (option == GuestTcpMaximumSegment) {
        if (!HasPeer(native) || number <= 0 || number > state.tcpMaximumSegment || number + 40 < MinimumSegment) return ErrorInvalid;
        state.tcpMaximumSegment = std::max(number, MinimumSegment);
        return 0;
    }
    if (option == GuestTcpKeepCount) {
        state.tcpKeepCount = unsignedNumber;
        return 0;
    }
    if (option == GuestTcpKeepIdle || option == GuestTcpKeepInterval) {
        if (unsignedNumber > UINT32_MAX / TicksPerSecond) return ErrorInvalid;
        (option == GuestTcpKeepIdle ? state.tcpKeepIdle : state.tcpKeepInterval) = unsignedNumber;
        return 0;
    }
    const int enabled = number != 0 ? 1 : 0;
    if (::setsockopt(static_cast<NativeHandle>(native), IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<NativeOptionValue>(&enabled), sizeof(enabled))) return HostError();
    return 0;
}

int GetTcpLevelOption(std::uintptr_t native, SocketOptionState& state, bool tcp, int option, void* value, std::uint32_t* length) {
    if (!tcp) return ErrorInvalid;
    if (option == GuestTcpMaximumSegment || option == GuestTcpKeepIdle || option == GuestTcpKeepInterval || option == GuestTcpKeepCount) {
        const unsigned int number = option == GuestTcpMaximumSegment ? static_cast<unsigned int>(state.tcpMaximumSegment)
            : option == GuestTcpKeepIdle ? (state.tcpKeepIdle != 0 ? state.tcpKeepIdle : DefaultKeepIdle)
            : option == GuestTcpKeepInterval ? (state.tcpKeepInterval != 0 ? state.tcpKeepInterval : DefaultKeepInterval)
            : (state.tcpKeepCount != 0 ? state.tcpKeepCount : DefaultKeepCount);
        return Copy(value, length, &number, sizeof(number));
    }
    if (const int bit = TcpFlagBit(option); bit != 0) {
        const int number = state.tcpFlags & bit;
        return Copy(value, length, &number, sizeof(number));
    }
    if (option != GuestTcpNoDelay) return ErrorNoProtocolOption;
    int enabled = 0;
    socklen_t size = sizeof(enabled);
    if (::getsockopt(static_cast<NativeHandle>(native), IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<NativeOptionOutput>(&enabled), &size)) return HostError();
    const int number = enabled != 0 ? GuestTcpNoDelayFlag : 0;
    return Copy(value, length, &number, sizeof(number));
}

bool MulticastOption(int option) {
    return option == GuestIpMulticastInterface || option == GuestIpMulticastTimeToLive || option == GuestIpMulticastLoop ||
        option == GuestIpAddMembership || option == GuestIpDropMembership;
}

bool ZeroNetworkAddress(const in_addr& address) {
    std::uint32_t bits;
    std::memcpy(&bits, &address, sizeof(bits));
    return bits != 0 && reinterpret_cast<const unsigned char*>(&address)[0] == 0;
}

int SetMulticastInterface(NativeHandle handle, SocketOptionState& state, const void* value, std::uint32_t length) {
    if (length < sizeof(in_addr)) return ErrorInvalid;
    const bool byIndex = length == MulticastRequestWithIndex;
    unsigned char request[MulticastRequestWithIndex]{};
    if (const int fault = ReadValue(request, value, byIndex ? sizeof(request) : sizeof(in_addr))) return fault;
    std::int32_t index = 0;
    std::uint32_t address = 0;
    if (byIndex) std::memcpy(&index, request + 8, sizeof(index));
    else std::memcpy(&address, request, sizeof(address));
    if (index < 0) return ErrorInvalid;
    std::uint32_t selected = 0;
    std::uint32_t source = 0;
    if (index != 0 || address != 0) {
        std::vector<HostInterface> interfaces;
        if (const int error = ReadHostInterfaces(interfaces)) return error;
        const auto wanted = static_cast<std::uint32_t>(index);
        if (byIndex && std::none_of(interfaces.begin(), interfaces.end(), [wanted](const HostInterface& entry) { return entry.index >= wanted; })) return ErrorInvalid;
        const auto found = std::find_if(interfaces.begin(), interfaces.end(), [&](const HostInterface& entry) {
            return byIndex ? entry.index == wanted : std::find(entry.addresses.begin(), entry.addresses.end(), address) != entry.addresses.end();
        });
        if (found == interfaces.end()) return ErrorAddressNotAvailable;
        if (!found->multicast) return ErrorNotSupported;
        selected = found->index;
        if (!found->addresses.empty()) source = found->addresses.front();
    }
#ifdef _WIN32
    static_cast<void>(source);
    const DWORD host = htonl(selected);
#else
    ip_mreqn host{};
    std::memcpy(&host.imr_address, &source, sizeof(source));
    host.imr_ifindex = static_cast<int>(selected);
#endif
#ifdef __APPLE__
    const socklen_t hostLength = selected != 0 ? sizeof(host) : sizeof(in_addr);
#else
    const socklen_t hostLength = sizeof(host);
#endif
    if (::setsockopt(handle, IPPROTO_IP, IP_MULTICAST_IF, reinterpret_cast<NativeOptionValue>(&host), hostLength)) return HostError();
    state.multicastInterfaceIndex = selected;
    return 0;
}

int GetMulticastInterface(const SocketOptionState& state, void* value, std::uint32_t* length) {
    unsigned char request[MulticastRequestWithIndex]{};
    if (state.multicastInterfaceIndex != 0) {
        std::vector<HostInterface> interfaces;
        if (const int error = ReadHostInterfaces(interfaces)) return error;
        const auto found = std::find_if(interfaces.begin(), interfaces.end(), [&](const HostInterface& entry) { return entry.index == state.multicastInterfaceIndex; });
        if (found != interfaces.end()) {
            if (!found->addresses.empty()) std::memcpy(request + 4, &found->addresses.front(), sizeof(std::uint32_t));
            std::memcpy(request + 8, &found->index, sizeof(found->index));
        }
    }
    if (*length == MulticastRequestWithIndex) return Copy(value, length, request, sizeof(request));
    return Copy(value, length, request + 4, sizeof(in_addr));
}

int SetIpLevelOption(std::uintptr_t native, SocketOptionState& state, bool ipv4, bool datagram, int option, const void* value, std::uint32_t length) {
    if (!ipv4) return ErrorInvalid;
    if (MulticastOption(option) && !datagram) return ErrorNotSupported;
    const auto handle = static_cast<NativeHandle>(native);
    if (option == GuestIpAddMembership || option == GuestIpDropMembership) {
        if (length < sizeof(ip_mreq)) return ErrorInvalid;
        ip_mreq request{};
        if (const int fault = ReadValue(&request, value, sizeof(request))) return fault;
        const auto* group = reinterpret_cast<const unsigned char*>(&request.imr_multiaddr);
        if ((group[0] & 0xf0) != 0xe0) return ErrorInvalid;
        std::uint32_t groupBits;
        std::uint32_t interfaceBits;
        std::memcpy(&groupBits, &request.imr_multiaddr, sizeof(groupBits));
        std::memcpy(&interfaceBits, &request.imr_interface, sizeof(interfaceBits));
        const std::uint64_t key = (std::uint64_t{groupBits} << 32) | interfaceBits;
        const bool join = option == GuestIpAddMembership;
        const auto found = join || interfaceBits != 0
            ? std::find(state.memberships.begin(), state.memberships.end(), key)
            : std::find_if(state.memberships.begin(), state.memberships.end(), [groupBits](std::uint64_t joined) { return joined >> 32 == groupBits; });
        if (join && found != state.memberships.end()) return ErrorAddressInUse;
        if (!join && found == state.memberships.end()) return ErrorAddressNotAvailable;
        if (!join) {
            const auto joinedInterface = static_cast<std::uint32_t>(*found);
            std::memcpy(&request.imr_interface, &joinedInterface, sizeof(joinedInterface));
        }
        if (ZeroNetworkAddress(request.imr_interface)) return ErrorAddressNotAvailable;
        if (::setsockopt(handle, IPPROTO_IP, join ? IP_ADD_MEMBERSHIP : IP_DROP_MEMBERSHIP, reinterpret_cast<NativeOptionValue>(&request), sizeof(request))) {
#ifndef _WIN32
            if (errno == ENODEV) return ErrorAddressNotAvailable;
#endif
            return HostError();
        }
        if (join) state.memberships.push_back(key);
        else state.memberships.erase(found);
        return 0;
    }
    if (option == GuestIpMulticastInterface) return SetMulticastInterface(handle, state, value, length);
    if (option == GuestIpDontFrag) {
        if (length < sizeof(int)) return ErrorInvalid;
        int number;
        if (const int fault = ReadValue(&number, value, sizeof(number))) return fault;
        int type;
        if (const int error = NativeSocketType(handle, type)) return error;
        if (type != SOCK_STREAM) {
#ifdef _WIN32
            constexpr int nativeOption = IP_DONTFRAGMENT;
            const int mode = number != 0;
#elif defined(__linux__)
            constexpr int nativeOption = IP_MTU_DISCOVER;
            const int mode = number != 0 ? IP_PMTUDISC_DO : IP_PMTUDISC_DONT;
#else
            constexpr int nativeOption = IP_DONTFRAG;
            const int mode = number != 0;
#endif
            if (::setsockopt(handle, IPPROTO_IP, nativeOption, reinterpret_cast<NativeOptionValue>(&mode), sizeof(mode))) return HostError();
        }
        state.ipDontFrag = number != 0;
        return 0;
    }
    if (const int bit = IpReceiveBit(option); bit != 0) {
        if (length < sizeof(int)) return ErrorInvalid;
        int number;
        if (const int fault = ReadValue(&number, value, sizeof(number))) return fault;
        state.ipReceiveOptions = number != 0 ? state.ipReceiveOptions | bit : state.ipReceiveOptions & ~bit;
        return 0;
    }
    if (option == GuestIpTimeToLive || option == GuestIpTypeOfService) {
        if (length < sizeof(int)) return ErrorInvalid;
        int number;
        if (const int fault = ReadValue(&number, value, sizeof(number))) return fault;
        const int stored = number & 0xff;
        if (option == GuestIpTypeOfService) {
            state.ipTypeOfService = stored;
            return 0;
        }
        if (stored != 0 && ::setsockopt(handle, IPPROTO_IP, IP_TTL, reinterpret_cast<NativeOptionValue>(&stored), sizeof(stored))) return HostError();
        state.ipTimeToLive = stored;
        return 0;
    }
    if (option == GuestIpMulticastTimeToLive || option == GuestIpMulticastLoop) {
        unsigned int number;
        if (length == 1) {
            unsigned char byte;
            if (const int fault = ReadValue(&byte, value, 1)) return fault;
            number = byte;
        } else {
            if (length < sizeof(number)) return ErrorInvalid;
            if (const int fault = ReadValue(&number, value, sizeof(number))) return fault;
            if (option == GuestIpMulticastTimeToLive && number > 255) return ErrorInvalid;
        }
        const int host = option == GuestIpMulticastLoop ? ((number & 0xff) != 0 ? 1 : 0) : static_cast<int>(number);
        const int nativeOption = option == GuestIpMulticastLoop ? IP_MULTICAST_LOOP : IP_MULTICAST_TTL;
        if (::setsockopt(handle, IPPROTO_IP, nativeOption, reinterpret_cast<NativeOptionValue>(&host), sizeof(host))) return HostError();
        if (option == GuestIpMulticastLoop) state.multicastLoop = host != 0;
        else state.multicastTimeToLive = host;
        return 0;
    }
    return ErrorNoProtocolOption;
}

int GetIpLevelOption(SocketOptionState& state, bool ipv4, bool datagram, int option, void* value, std::uint32_t* length) {
    if (!ipv4) return ErrorInvalid;
    if (MulticastOption(option) && option != GuestIpAddMembership && option != GuestIpDropMembership && !datagram) return ErrorNotSupported;
    if (option == GuestIpMulticastInterface) return GetMulticastInterface(state, value, length);
    int number;
    if (const int bit = IpReceiveBit(option); bit != 0) number = (state.ipReceiveOptions & bit) != 0 ? 1 : 0;
    else if (option == GuestIpTimeToLive) number = state.ipTimeToLive;
    else if (option == GuestIpDontFrag) number = state.ipDontFrag;
    else if (option == GuestIpTypeOfService) number = state.ipTypeOfService;
    else if (option == GuestIpMulticastTimeToLive) number = state.multicastTimeToLive;
    else if (option == GuestIpMulticastLoop) number = state.multicastLoop ? 1 : 0;
    else return ErrorNoProtocolOption;
    if ((option == GuestIpMulticastTimeToLive || option == GuestIpMulticastLoop) && *length == 1) {
        const auto byte = static_cast<unsigned char>(number);
        return Copy(value, length, &byte, 1);
    }
    return Copy(value, length, &number, sizeof(number));
}

static int ResolveIpv6Option(NativeHandle handle, int option, int& nativeOption) {
    if (option == GuestIpv6Only) {
        nativeOption = IPV6_V6ONLY;
        return 0;
    }
    if (option != GuestIpv6DontFrag) return ErrorNoProtocolOption;
    int type;
    if (const int error = NativeSocketType(handle, type)) return error;
    nativeOption = type == SOCK_STREAM ? 0 : IPV6_DONTFRAG;
    return 0;
}

int SetIpv6LevelOption(std::uintptr_t native, bool ipv6, int option, const void* value, std::uint32_t length) {
    if (!ipv6) return ErrorInvalid;
    const auto handle = static_cast<NativeHandle>(native);
    int nativeOption;
    if (const int error = ResolveIpv6Option(handle, option, nativeOption)) return error;
    if (length != sizeof(int)) return ErrorInvalid;
    int number;
    if (const int fault = ReadValue(&number, value, sizeof(number))) return fault;
    const int enabled = number != 0 ? 1 : 0;
    if (nativeOption && ::setsockopt(handle, IPPROTO_IPV6, nativeOption, reinterpret_cast<NativeOptionValue>(&enabled), sizeof(enabled))) return HostError();
    return 0;
}

int GetLocalLevelOption(const LocalCredentials* credentials, bool stream, bool connectWait, int option, void* value, std::uint32_t* length) {
    if (option == GuestLocalPeerCredentials) {
        if (credentials == nullptr) return stream ? ErrorNotConnected : ErrorInvalid;
        return Copy(value, length, credentials, sizeof(*credentials));
    }
    const int enabled = option == GuestLocalConnectWait && connectWait ? 1 : 0;
    return Copy(value, length, &enabled, sizeof(enabled));
}

int GetIpv6LevelOption(std::uintptr_t native, bool ipv6, int option, void* value, std::uint32_t* length) {
    if (!ipv6) return ErrorInvalid;
    const auto handle = static_cast<NativeHandle>(native);
    int nativeOption;
    if (const int error = ResolveIpv6Option(handle, option, nativeOption)) return error;
    int enabled = 0;
    socklen_t size = sizeof(enabled);
    if (nativeOption && ::getsockopt(handle, IPPROTO_IPV6, nativeOption, reinterpret_cast<NativeOptionOutput>(&enabled), &size)) return HostError();
    const int number = enabled != 0 ? 1 : 0;
    return Copy(value, length, &number, sizeof(number));
}

}

extern "C" int GuestSocketSetIpv6LevelOption_nid_no_patch(std::uintptr_t native, bool ipv6, int option, const void* value, std::uint32_t length) {
    return GuestSockets::SetIpv6LevelOption(native, ipv6, option, value, length);
}

extern "C" int GuestSocketGetIpv6LevelOption_nid_no_patch(std::uintptr_t native, bool ipv6, int option, void* value, std::uint32_t* length) {
    return GuestSockets::GetIpv6LevelOption(native, ipv6, option, value, length);
}

extern "C" int GuestSocketSetTcpLevelOption_nid_no_patch(std::uintptr_t native, GuestSockets::SocketOptionState* state, bool tcp, int option, const void* value, std::uint32_t length) {
    return GuestSockets::SetTcpLevelOption(native, *state, tcp, option, value, length);
}

extern "C" int GuestSocketGetTcpLevelOption_nid_no_patch(std::uintptr_t native, GuestSockets::SocketOptionState* state, bool tcp, int option, void* value, std::uint32_t* length) {
    return GuestSockets::GetTcpLevelOption(native, *state, tcp, option, value, length);
}

extern "C" int GuestSocketSetIpLevelOption_nid_no_patch(std::uintptr_t native, GuestSockets::SocketOptionState* state, bool ipv4, bool datagram, int option, const void* value, std::uint32_t length) {
    return GuestSockets::SetIpLevelOption(native, *state, ipv4, datagram, option, value, length);
}

extern "C" int GuestSocketGetIpLevelOption_nid_no_patch(GuestSockets::SocketOptionState* state, bool ipv4, bool datagram, int option, void* value, std::uint32_t* length) {
    return GuestSockets::GetIpLevelOption(*state, ipv4, datagram, option, value, length);
}

extern "C" int GuestSocketSetSocketLevelOption_nid_no_patch(std::uintptr_t native, GuestSockets::SocketOptionState* state, int family, int type, int option, const void* value, std::uint32_t length) {
    return GuestSockets::SetSocketLevelOption(native, *state, family, type, option, value, length);
}

extern "C" int GuestSocketGetSocketLevelOption_nid_no_patch(std::uintptr_t native, GuestSockets::SocketOptionState* state, int family, int type, int option, void* value, std::uint32_t* length) {
    return GuestSockets::GetSocketLevelOption(native, *state, family, type, option, value, length);
}

extern "C" int GuestSocketSetLinger_nid_no_patch(std::uintptr_t native, const void* value, std::uint32_t length) {
    GuestSockets::SocketOptionState state;
    return GuestSockets::SetSocketLevelOption(native, state, 0, 0, GuestSockets::GuestLinger, value, length);
}

extern "C" int GuestSocketGetLinger_nid_no_patch(std::uintptr_t native, void* value, std::uint32_t* length) {
    GuestSockets::SocketOptionState state;
    return GuestSockets::GetSocketLevelOption(native, state, 0, 0, GuestSockets::GuestLinger, value, length);
}

#ifdef _WIN32
extern "C" int GuestSocketSetUdpLinger_nid_no_patch(GuestSockets::LingerValue* stored, const void* value, std::uint32_t length) {
    GuestSockets::LingerValue guest;
    if (const int error = GuestSockets::ReadLinger(guest, value, length)) return error;
    *stored = {guest.enabled != 0 ? GuestSockets::GuestLinger : 0, guest.seconds};
    return 0;
}

extern "C" int GuestSocketGetUdpLinger_nid_no_patch(const GuestSockets::LingerValue* stored, void* value, std::uint32_t* length) {
    std::uint32_t capacity;
    if (!GuestCopyIn_nid_no_patch(&capacity, length, sizeof(capacity))) return GuestSockets::ErrorFault;
    const std::uint32_t count = value ? std::min<std::uint32_t>(capacity, sizeof(*stored)) : 0;
    if (count != 0 && !GuestCopyOut_nid_no_patch(value, stored, count)) return GuestSockets::ErrorFault;
    return GuestCopyOut_nid_no_patch(length, &count, sizeof(count)) ? 0 : GuestSockets::ErrorFault;
}
#endif

extern "C" int GuestSocketSetReuseFlags_nid_no_patch(std::uintptr_t native, int option, int value, int* flags) {
    if (flags == nullptr || (option != 0x4 && option != 0x200)) throw std::invalid_argument("Invalid socket reuse state");
    GuestSockets::SocketOptionState state;
    state.keptFlags = *flags;
    const int error = GuestSockets::SetSocketLevelOption(native, state, 0, 0, option, &value, sizeof(value));
    if (error == 0) *flags = state.keptFlags;
    return error;
}
