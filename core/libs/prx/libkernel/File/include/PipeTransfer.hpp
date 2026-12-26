#ifndef CORE_LIBS_PRX_LIBKERNEL_FILE_PIPETRANSFER_HPP
#define CORE_LIBS_PRX_LIBKERNEL_FILE_PIPETRANSFER_HPP

#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>

namespace File {

class PipeSignal {
public:
    std::uint64_t Changes() const { return _changes.load(std::memory_order_seq_cst); }
    void Notify();
    void WaitForChange(std::uint64_t observed, std::uint64_t nanos);

private:
    std::atomic<std::uint64_t> _changes{0};
    std::atomic<std::uint32_t> _waiters{0};
    std::mutex _mutex;
    TimedWait::Condition _changed;
};

#ifdef _WIN32
constexpr std::size_t PipeAtomicBytes = 512;

class ClosedPipeNotice {
public:
    explicit ClosedPipeNotice(int descriptor);
    ~ClosedPipeNotice();
    ClosedPipeNotice(const ClosedPipeNotice&) = delete;
    ClosedPipeNotice& operator=(const ClosedPipeNotice&) = delete;

private:
    std::shared_ptr<PipeSignal> _signal;
};

class OpenPipe {
public:
    OpenPipe(int descriptor, PositionedTransferLock& positioned);
    ~OpenPipe();
    OpenPipe(const OpenPipe&) = delete;
    OpenPipe& operator=(const OpenPipe&) = delete;
    explicit operator bool() const { return _signal != nullptr; }
    bool HasData() const;
    std::int64_t Read(void* buf, std::size_t nbytes);
    std::int64_t Write(const void* buf, std::size_t nbytes);

private:
    bool Keep();
    template <typename TBlocked>
    bool WaitWhile(TBlocked blocked);
    int Transfer(void* buf, std::size_t nbytes, bool write);

    int _descriptor;
    PositionedTransferLock& _positioned;
    std::shared_ptr<PipeSignal> _signal;
    void* _handle = nullptr;
    bool _kept = false;
};
#endif

}

#endif
