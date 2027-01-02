#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>
#include "prx/libkernel/Socket/include/SocketPoll.hpp"

struct FileStat;
namespace GuestSockets {
struct WakerState : std::enable_shared_from_this<WakerState> {
    std::mutex mutex;
    std::uintptr_t descriptor = ~std::uintptr_t{0};
    bool active = true;
};
struct Iovec {
    void* base;
    std::size_t length;
};
int Duplicate(int descriptor);
int DuplicateTo(int descriptor, int target);
int Close(int descriptor);
void Forget(int descriptor);
bool IsOpen(int descriptor);
bool Transfers(int descriptor);
bool Releasing(int descriptor);
int Family(int descriptor);
int Type(int descriptor);
bool Listening(int descriptor);
bool Sendable(int descriptor);
bool IsSocket(int descriptor);
std::intptr_t NativeDescriptor(int descriptor);
std::int64_t Read(int descriptor, void* buffer, std::size_t length);
std::int64_t Write(int descriptor, const void* buffer, std::size_t length);
int Stat(int descriptor, FileStat* status);
bool Ready(int descriptor, bool write, std::int64_t* data, bool* eof);
int Poll(KernelSocketPoll::Entry* entries, int count, int timeoutMilliseconds);
#ifdef _WIN32
bool PipeReady(int descriptor, short events, short& revents);
bool PollUnsupported(int descriptor);
struct Traffic {
    std::uint64_t arrived = 0;
    std::uint64_t unsizedReceives = 0;
    std::uint64_t refusedSends = 0;
    bool settled = true;
};
bool MeasureTraffic(int descriptor, bool write, Traffic& traffic);
std::weak_ptr<const void> Identity(int descriptor);
#endif
struct Interest {
    int descriptor;
    bool write;
};
WakerState* CurrentWaker();
bool Wake(const std::weak_ptr<WakerState>& waker);
bool WaitAny(const std::vector<Interest>& interests, std::uint64_t deadlineNanos);
bool PipeReadState(int descriptor, std::int64_t* data, bool* eof);
bool PipeWriteState(int descriptor, std::int64_t* data, bool* eof, bool* writable);
#ifdef _WIN32
bool PipeWriteSpace(void* handle, std::int64_t* space, bool* closed);
#endif
std::int64_t Readv(int descriptor, const Iovec* iov, int iovcnt);
std::int64_t Writev(int descriptor, const Iovec* iov, int iovcnt);
}

extern "C" bool GuestSocketIsOpen_nid_no_patch(int descriptor);
extern "C" bool GuestSocketReadGuest_nid_no_patch(void* destination, const void* source, std::size_t bytes);
extern "C" void GuestSocketConnectStartForTests_nid_no_patch(void (*hook)(int descriptor));
extern "C" void GuestSocketClosingForTests_nid_no_patch(void (*hook)(int descriptor));
extern "C" void GuestSocketWaitEnteredForTests_nid_no_patch(void (*hook)());
extern "C" void GuestSocketReadWaitObserverForTest_nid_no_patch(void (*observer)(std::size_t) noexcept);
extern "C" bool KernelIoActive_nid_no_patch();
extern "C" bool KernelIoInterrupted_nid_no_patch();
extern "C" void KernelIoNoRestart_nid_no_patch();
extern "C" void GuestSocketPollRecordScanForTests_nid_no_patch(void (*hook)());
extern "C" void GuestSocketPollScanBlockedForTests_nid_no_patch(void (*hook)());
extern "C" void GuestSocketReceiveHeldForTests_nid_no_patch(void (*hook)());
