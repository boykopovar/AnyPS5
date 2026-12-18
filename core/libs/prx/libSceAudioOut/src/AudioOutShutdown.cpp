#include <atomic>
#include <cstdint>
#include "prx/libc/include/HostThreadSlot.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "AudioOutShutdown.hpp"

namespace {

std::atomic<std::uint32_t> inside{0};
std::atomic<bool> stopping{false};
using ThreadDepthSlot = HostThreadSlot<std::uint32_t, struct ThreadDepthTag>;
using SuspendedDepthSlot = HostThreadSlot<std::uint32_t, struct SuspendedDepthTag>;

void Leave() {
    if (inside.fetch_sub(1) == 1 || stopping.load()) inside.notify_all();
}

void SuspendForShutdown() {
    const auto depth = ThreadDepthSlot::Get();
    if (depth == 0) return;
    SuspendedDepthSlot::Set(depth);
    inside.fetch_sub(depth);
    inside.notify_all();
}

void ResumeAfterShutdown() {
    const auto depth = SuspendedDepthSlot::Get();
    if (depth == 0) return;
    SuspendedDepthSlot::Set(0);
    inside.fetch_add(depth);
}

void Stop() {
    stopping.store(true);
    const auto depth = ThreadDepthSlot::Get();
    for (auto count = inside.load(); count > depth; count = inside.load()) inside.wait(count);
}

}

AudioOutCall::AudioOutCall() {
    static const bool registered = LibcTryRegisterShutdownWithWaitHooks_nid_no_patch(Stop, SuspendForShutdown, ResumeAfterShutdown);
    if (!registered) throw ProcessShutdown{};
    ThreadDepthSlot::Set(ThreadDepthSlot::Get() + 1);
    inside.fetch_add(1);
    if (stopping.load() || LibcShutdownToken_nid_postfix().stop_requested()) {
        ThreadDepthSlot::Set(ThreadDepthSlot::Get() - 1);
        Leave();
        throw ProcessShutdown{};
    }
}

AudioOutCall::~AudioOutCall() {
    ThreadDepthSlot::Set(ThreadDepthSlot::Get() - 1);
    Leave();
}

std::uint32_t AudioOutCall::ActiveCount() {
    return inside.load();
}

std::uint32_t AudioOutCall::ThreadDepth() {
    return ThreadDepthSlot::Get();
}
