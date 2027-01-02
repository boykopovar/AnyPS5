#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>
#ifdef _WIN32
#include "prx/libkernel/Equeue/include/ArrivalCount.hpp"
#endif

namespace KernelSocketPoll {
constexpr short Readable = 0x1;
constexpr short Urgent = 0x2;
constexpr short Writable = 0x4;
constexpr short Error = 0x8;
constexpr short HangUp = 0x10;
constexpr short Unknown = 0x20;

struct Entry {
    int descriptor;
    short events;
    short revents;
};

using Poller = int (*)(Entry* entries, int count, int timeoutMilliseconds);
using Closer = bool (*)(int descriptor, int* error);
using OptionSetter = bool (*)(int descriptor, int level, int option, const void* value, std::uint32_t length, int* error);
using OptionGetter = bool (*)(int descriptor, int level, int option, void* value, std::uint32_t* length, int* error);
using StatusControl = bool (*)(int descriptor, int command, int flags, int* result, int* error);
using IoctlControl = bool (*)(int descriptor, std::uint32_t request, void* argument, int* error);
struct Forwards {
    int (*family)(int descriptor);
    int (*listen)(int descriptor, int backlog);
    int (*bind)(int descriptor, const void* address, std::uint32_t length);
    int (*connect)(int descriptor, const void* address, std::uint32_t length);
    int (*getsockname)(int descriptor, void* address, std::uint32_t* length);
    int (*accept)(int descriptor, void* address, std::uint32_t* length, int* error);
    std::int64_t (*sendto)(int descriptor, const void* buffer, std::uint64_t length, int flags, const void* address, std::uint32_t addressLength, int* error);
    std::int64_t (*recvfrom)(int descriptor, void* buffer, std::uint64_t length, int flags, void* address, std::uint32_t* addressLength, int* error);
    int (*shutdown)(int descriptor, int how);
};
struct NativeOwner {
    int (*transfer)(NativeOwner* owner, bool send, void* buffer, int length) = nullptr;
    std::atomic<unsigned> shutdownFlags{0};
#ifdef _WIN32
    mutable ArrivalCount arrivals;
    mutable std::atomic<std::uint64_t> unsizedReceives{0};
    mutable std::atomic<std::uint64_t> refusedSends{0};
#endif
};
constexpr unsigned ReceiveShut = 1;
constexpr unsigned SendShut = 2;

using NativeLookup = bool (*)(int descriptor, std::shared_ptr<void>* owner, std::uintptr_t* native);

struct Description {
    std::shared_ptr<void> owner;
    std::uintptr_t native;
    int family;
    int type;
    bool nonblocking;
};

inline std::size_t SelectSetBytes(int scanned) {
    return static_cast<std::size_t>((scanned + 63) / 64) * sizeof(std::uint64_t);
}
}

extern "C" void KernelSetSocketForwards_nid_no_patch(const KernelSocketPoll::Forwards* forwards);
extern "C" void KernelSetSocketPoller_nid_no_patch(KernelSocketPoll::Poller poller);
extern "C" void KernelSetSocketCloser_nid_no_patch(KernelSocketPoll::Closer closer);
extern "C" bool KernelCloseSocket_nid_no_patch(int descriptor, int* error);
extern "C" void KernelSetSocketOptionSetter_nid_no_patch(KernelSocketPoll::OptionSetter setter);
extern "C" bool KernelSetSocketOption_nid_no_patch(int descriptor, int level, int option, const void* value, std::uint32_t length, int* error);
extern "C" void KernelSetSocketOptionGetter_nid_no_patch(KernelSocketPoll::OptionGetter getter);
extern "C" bool KernelGetSocketOption_nid_no_patch(int descriptor, int level, int option, void* value, std::uint32_t* length, int* error);
extern "C" void KernelSetSocketStatusControl_nid_no_patch(KernelSocketPoll::StatusControl control);
extern "C" bool KernelControlSocketStatus_nid_no_patch(int descriptor, int command, int flags, int* result, int* error);
extern "C" void KernelSetSocketIoctlControl_nid_no_patch(KernelSocketPoll::IoctlControl control);
extern "C" bool KernelControlSocketIoctl_nid_no_patch(int descriptor, std::uint32_t request, void* argument, int* error);
extern "C" void KernelSetSocketNativeLookup_nid_no_patch(KernelSocketPoll::NativeLookup lookup);
extern "C" bool KernelFindSocketNative_nid_no_patch(int descriptor, std::shared_ptr<void>* owner, std::uintptr_t* native);
extern "C" bool KernelReapRaisedDeliveries_nid_no_patch();
extern "C" bool KernelLookupSocketNative_nid_no_patch(int descriptor, std::shared_ptr<void>* owner, std::uintptr_t* native);
extern "C" bool KernelSocketUrgentPending_nid_no_patch(std::uintptr_t native);
#ifdef __linux__
extern "C" bool KernelSocketNeverConnected_nid_no_patch(int descriptor);
#endif
extern "C" int KernelReserveSocketNumber_nid_no_patch(std::uintptr_t native);
extern "C" void KernelReleaseSocketNumber_nid_no_patch(int number);
extern "C" bool KernelDescribeSocket_nid_no_patch(int descriptor, KernelSocketPoll::Description* description);
extern "C" void KernelListSockets_nid_no_patch(std::vector<int>* descriptors);
extern "C" bool KernelSelectCheckSets_nid_no_patch(int nfds, const void* readfds, const void* writefds, const void* exceptfds, int* scanned, int* error);
extern "C" int KernelSelectCheckedSets_nid_no_patch(int scanned, void* readfds, void* writefds, void* exceptfds, const void* limit);
