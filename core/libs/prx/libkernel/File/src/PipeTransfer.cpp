#include "prx/libkernel/File/include/PipeTransfer.hpp"

#ifdef _WIN32
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/WindowsDescriptor.hpp"
#include "prx/libkernel/Equeue/include/EdgeWatch.hpp"
#include "prx/libkernel/File/include/DescriptorControl.hpp"
#include "prx/libkernel/Socket/include/SocketRuntime.hpp"
#include <algorithm>
#include <cerrno>
#include <io.h>
#include <limits>
#include <stdexcept>
#include <string>
#include <windows.h>
#endif

namespace File {

void PipeSignal::Notify() {
    _changes.fetch_add(1, std::memory_order_seq_cst);
    if (_waiters.load(std::memory_order_seq_cst) == 0) return;
    { std::lock_guard lock(_mutex); }
    _changed.NotifyAll();
}

void PipeSignal::WaitForChange(std::uint64_t observed, std::uint64_t nanos) {
#ifdef _WIN32
    for (unsigned spin = 0; spin < TimedWait::PARK_SPINS; ++spin) {
        if (Changes() != observed) return;
        TimedWait::SpinPause();
    }
#endif
    _waiters.fetch_add(1, std::memory_order_seq_cst);
    {
        std::unique_lock lock(_mutex);
        _changed.WaitUntil(lock, TimedWait::NowNanos() + nanos, [&] { return Changes() != observed; });
    }
    _waiters.fetch_sub(1, std::memory_order_relaxed);
}

#ifdef _WIN32
namespace {

constexpr std::uint64_t ShortestRecheckNanos = 1000000;
constexpr std::uint64_t LongestRecheckNanos = 100000000;
constexpr std::size_t LargestTransfer = std::numeric_limits<int>::max();

bool Blocks(HANDLE handle) {
    DWORD state = 0;
    return ::GetNamedPipeHandleStateW(handle, &state, nullptr, nullptr, nullptr, nullptr, 0) && (state & PIPE_NOWAIT) == 0;
}

bool PeekUnread(HANDLE handle, DWORD& unread) {
    return ::PeekNamedPipe(handle, nullptr, 0, nullptr, &unread, nullptr);
}

}

ClosedPipeNotice::ClosedPipeNotice(int descriptor) : _signal(PipeSignalOf(descriptor)) {}

ClosedPipeNotice::~ClosedPipeNotice() {
    if (_signal) _signal->Notify();
}

OpenPipe::OpenPipe(int descriptor, PositionedTransferLock& positioned)
    : _descriptor(descriptor), _positioned(positioned), _signal(PipeSignalOf(descriptor)) {
    if (_signal) _handle = WindowsDescriptorHandle_nid_no_patch(descriptor);
}

OpenPipe::~OpenPipe() {
    if (!_kept) return;
    ::CloseHandle(_handle);
    _signal->Notify();
}

bool OpenPipe::Keep() {
    if (_kept) return true;
    HANDLE copy = nullptr;
    if (!::DuplicateHandle(::GetCurrentProcess(), _handle, ::GetCurrentProcess(), &copy, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        if (::GetLastError() != ERROR_INVALID_HANDLE) throw std::runtime_error("pipe: keeping descriptor " + std::to_string(_descriptor) + " open during a wait failed, error " + std::to_string(::GetLastError()));
        errno = EBADF;
        return false;
    }
    _handle = copy;
    _kept = true;
    return true;
}

template <typename TBlocked>
bool OpenPipe::WaitWhile(TBlocked blocked) {
    std::uint64_t recheck = ShortestRecheckNanos;
    for (;;) {
        const auto observed = _signal->Changes();
        if (_handle == INVALID_HANDLE_VALUE || !blocked() || !Blocks(_handle)) return true;
        if (!Keep()) return false;
        _positioned.unlock();
        _signal->WaitForChange(observed, recheck);
        _positioned.lock();
        recheck = _signal->Changes() != observed ? ShortestRecheckNanos : std::min(recheck * 2, LongestRecheckNanos);
    }
}

int OpenPipe::Transfer(void* buf, std::size_t nbytes, bool write) {
    const auto count = static_cast<unsigned int>(nbytes);
    if (!_kept) {
        const int result = write ? ::_write(_descriptor, buf, count) : ::_read(_descriptor, buf, count);
        if (result < 0 && GuestArena::HostRefusedBuffer(_doserrno)) errno = EFAULT;
        return result;
    }
    DWORD moved = 0;
    const BOOL succeeded = write ? ::WriteFile(_handle, buf, count, &moved, nullptr) : ::ReadFile(_handle, buf, count, &moved, nullptr);
    const DWORD error = succeeded ? ERROR_SUCCESS : ::GetLastError();
    if (!write && error == ERROR_BROKEN_PIPE) return 0;
    if (succeeded && (!write || moved != 0 || count == 0)) return static_cast<int>(moved);
    errno = succeeded ? ENOSPC : GuestArena::HostRefusedBuffer(error) ? EFAULT : EINVAL;
    _set_doserrno(error);
    return -1;
}

bool OpenPipe::HasData() const {
    DWORD unread = 0;
    return PeekUnread(_handle, unread) && unread != 0;
}

std::int64_t OpenPipe::Read(void* buf, std::size_t nbytes) {
    const auto empty = [this] {
        DWORD unread = 0;
        return PeekUnread(_handle, unread) && unread == 0;
    };
    if (nbytes != 0 && !WaitWhile(empty)) return -1;
    EdgeWatch::PipeRead read(_handle);
    const int result = Transfer(buf, std::min(nbytes, LargestTransfer), false);
    read.Took(result);
    if (result < 0 && _doserrno == ERROR_NO_DATA) errno = EAGAIN;
    if (result > 0) _signal->Notify();
    return result;
}

std::int64_t OpenPipe::Write(const void* buf, std::size_t nbytes) {
    auto* const data = static_cast<char*>(const_cast<void*>(buf));
    std::size_t done = 0;
    do {
        std::size_t part = std::min(nbytes - done, LargestTransfer);
        const auto full = [&] {
            std::int64_t space = 0;
            bool closed = false;
            if (!GuestSockets::PipeWriteSpace(_handle, &space, &closed) || closed) return false;
            if (static_cast<std::size_t>(space) < std::min(part, PipeAtomicBytes)) return true;
            part = std::min(part, static_cast<std::size_t>(space));
            return false;
        };
        if (nbytes != 0 && !WaitWhile(full)) return done != 0 ? static_cast<std::int64_t>(done) : -1;
        const int result = Transfer(data + done, part, true);
        if (result < 0) {
            if (done != 0) return static_cast<std::int64_t>(done);
            if (_doserrno == ERROR_NO_DATA || _doserrno == ERROR_BROKEN_PIPE) {
                errno = EPIPE;
                NoteBrokenPipeWrite();
            } else if (errno == ENOSPC && _doserrno == 0) {
                errno = EAGAIN;
            }
            return -1;
        }
        if (result > 0) _signal->Notify();
        done += static_cast<std::size_t>(result);
        if (static_cast<std::size_t>(result) < part) break;
    } while (done < nbytes);
    return static_cast<std::int64_t>(done);
}
#endif

}
