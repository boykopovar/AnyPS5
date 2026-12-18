#include <atomic>
#include <cstdint>
#include <stdexcept>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif
#include "prx/libc/include/Shutdown.hpp"
#include "AudioOutShutdown.hpp"

namespace {

std::atomic<std::uint32_t> inside{0};
std::atomic<bool> stopping{false};

#ifdef _WIN32
struct ThreadDepthSlot final {
    DWORD key;
    ThreadDepthSlot() : key(TlsAlloc()) {}
    ~ThreadDepthSlot() {
        if (key != TLS_OUT_OF_INDEXES) TlsFree(key);
    }
};

DWORD DepthSlot() {
    static const ThreadDepthSlot slot;
    return slot.key;
}

std::uint64_t ReadTlsPair() {
    const DWORD slot = DepthSlot();
    if (slot == TLS_OUT_OF_INDEXES) return 0;
    const DWORD lastError = GetLastError();
    const auto raw = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(TlsGetValue(slot)));
    SetLastError(lastError);
    return raw;
}

bool WriteTlsPair(std::uint32_t depth, std::uint32_t suspended) {
    const DWORD slot = DepthSlot();
    if (slot == TLS_OUT_OF_INDEXES) return false;
    const DWORD lastError = GetLastError();
    const auto packed = static_cast<std::uintptr_t>((static_cast<std::uint64_t>(suspended) << 32u) | depth);
    const BOOL ok = TlsSetValue(slot, reinterpret_cast<void*>(packed));
    SetLastError(lastError);
    return ok != 0;
}

std::uint32_t GetThreadDepth() {
    return static_cast<std::uint32_t>(ReadTlsPair());
}

bool SetThreadDepth(std::uint32_t depth) {
    return WriteTlsPair(depth, static_cast<std::uint32_t>(ReadTlsPair() >> 32u));
}

std::uint32_t GetSuspendedDepth() {
    return static_cast<std::uint32_t>(ReadTlsPair() >> 32u);
}

bool SetSuspendedDepth(std::uint32_t suspended) {
    return WriteTlsPair(static_cast<std::uint32_t>(ReadTlsPair()), suspended);
}
#else
thread_local std::uint32_t threadDepth{0};
thread_local std::uint32_t suspendedDepth{0};

std::uint32_t GetThreadDepth() {
    return threadDepth;
}

bool SetThreadDepth(std::uint32_t depth) {
    threadDepth = depth;
    return true;
}

std::uint32_t GetSuspendedDepth() {
    return suspendedDepth;
}

bool SetSuspendedDepth(std::uint32_t suspended) {
    suspendedDepth = suspended;
    return true;
}
#endif

void Leave() {
    if (inside.fetch_sub(1) == 1 || stopping.load()) inside.notify_all();
}

void SuspendForShutdown() {
    const auto depth = GetThreadDepth();
    if (depth == 0) return;
    if (!SetSuspendedDepth(depth)) return;
    inside.fetch_sub(depth);
    inside.notify_all();
}

void ResumeAfterShutdown() {
    const auto depth = GetSuspendedDepth();
    if (depth == 0) return;
    if (!SetSuspendedDepth(0)) return;
    inside.fetch_add(depth);
}

void Stop() {
    stopping.store(true);
    const auto depth = GetThreadDepth();
    for (auto count = inside.load(); count > depth; count = inside.load()) inside.wait(count);
}

}

AudioOutCall::AudioOutCall() {
    static const bool registered = LibcTryRegisterShutdownWithWaitHooks_nid_no_patch(Stop, SuspendForShutdown, ResumeAfterShutdown);
    if (!registered) throw ProcessShutdown{};
    if (!SetThreadDepth(GetThreadDepth() + 1))
        throw std::runtime_error("AudioOutCall: failed to record Windows TLS thread depth");
    inside.fetch_add(1);
    if (stopping.load() || LibcShutdownToken_nid_postfix().stop_requested()) {
        SetThreadDepth(GetThreadDepth() - 1);
        Leave();
        throw ProcessShutdown{};
    }
}

AudioOutCall::~AudioOutCall() {
    SetThreadDepth(GetThreadDepth() - 1);
    Leave();
}

std::uint32_t AudioOutCall::ActiveCount() {
    return inside.load();
}

std::uint32_t AudioOutCall::ThreadDepth() {
    return GetThreadDepth();
}
