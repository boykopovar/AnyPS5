#include "prx/libSceAudioOut/include/AudioOut2.hpp"
#include "prx/libSceAudioOut/src/AudioOut2Internal.hpp"
#include "SceTypes.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <future>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

namespace {

constexpr std::uint32_t queueDepth = 2;
constexpr std::uint32_t queueCapacity = queueDepth + 1;
constexpr int errorInvalidHandle = static_cast<int>(0x80268001);
constexpr int queueFull = static_cast<int>(0x80260507);
constexpr std::chrono::seconds returnLimit{10};
constexpr std::chrono::milliseconds settle{50};
constexpr int churnRounds = 3000;
constexpr std::chrono::seconds churnTime{10};

void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "%s\n", message);
    std::fflush(stderr);
    std::_Exit(1);
}

void SetEnvironment(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

AudioOut2ContextHandle CreateContext() {
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0, "the context parameters were not reset");
    params.queue_depth = queueDepth;
    AudioOut2ContextHandle handle = 0;
    Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &handle) == 0, "the context was not created");
    return handle;
}

void StopClock(AudioOut2ContextHandle handle) {
    auto& context = *reinterpret_cast<AudioOut2Context*>(handle);
    std::lock_guard lock(context.lock);
    Require(context.device == 0, "the context has an output device");
    context.playHead = std::chrono::steady_clock::now();
    context.clockForTest = context.playHead;
}

template<class Predicate>
void WaitForContext(AudioOut2ContextHandle handle, Predicate predicate, const char* message) {
    auto& context = *reinterpret_cast<AudioOut2Context*>(handle);
    const auto deadline = std::chrono::steady_clock::now() + returnLimit;
    for (;;) {
        {
            std::lock_guard lock(context.lock);
            if (predicate(context)) return;
        }
        Require(std::chrono::steady_clock::now() < deadline, message);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

std::future<int> StartBlockingPush(AudioOut2ContextHandle handle) {
    std::promise<void> started;
    auto running = started.get_future();
    auto push = std::async(std::launch::async, [handle, started = std::move(started)]() mutable {
        started.set_value();
        return sceAudioOut2ContextPush(handle, 1);
    });
    running.wait();
    return push;
}

void DestroyUnderPush(AudioOut2ContextHandle handle, std::future<int>& push, const char* name) {
    std::this_thread::sleep_for(settle);
    Require(push.wait_for(std::chrono::seconds(0)) == std::future_status::timeout, "the push did not block");
    auto destroy = std::async(std::launch::async, [handle] { return sceAudioOut2ContextDestroy(handle); });
    if (destroy.wait_for(returnLimit) != std::future_status::ready) {
        std::fprintf(stderr, "%s: ", name);
        Require(false, "the destroy did not return");
    }
    Require(destroy.get() == 0, "the context was not destroyed");
    if (push.wait_for(returnLimit) != std::future_status::ready) {
        std::fprintf(stderr, "%s: ", name);
        Require(false, "the blocked push did not return after its context was destroyed");
    }
    const int result = push.get();
    if (result != errorInvalidHandle) {
        std::fprintf(stderr, "%s: result 0x%x: ", name, static_cast<unsigned>(result));
        Require(false, "the blocked push did not report the destroyed context");
    }
}

void PushWaitsForRoomAfterItsGrain() {
    const auto handle = CreateContext();
    StopClock(handle);
    for (std::uint32_t grain = 0; grain + 1 < queueCapacity; ++grain) Require(sceAudioOut2ContextPush(handle, 0) == 0, "a push into a free slot failed");
    auto push = StartBlockingPush(handle);
    WaitForContext(handle, [](const AudioOut2Context& context) { return context.queued == queueCapacity; }, "the blocking push did not queue its grain");
    DestroyUnderPush(handle, push, "room after the grain");
}

void PushWaitsForRoomBeforeItsGrain() {
    const auto handle = CreateContext();
    StopClock(handle);
    for (std::uint32_t grain = 0; grain < queueCapacity; ++grain) Require(sceAudioOut2ContextPush(handle, 0) == 0, "a push into a free slot failed");
    auto push = StartBlockingPush(handle);
    DestroyUnderPush(handle, push, "room before the grain");
}

void PushWaitsForAnAdvancedGrain() {
    const auto handle = CreateContext();
    Require(sceAudioOut2ContextAdvance(handle) == 0, "the advance failed");
    Require(sceAudioOut2ContextPush(handle, 1) == 0, "the push of the advanced grain failed");
    auto push = StartBlockingPush(handle);
    DestroyUnderPush(handle, push, "advanced grain");
}

void CallsWhileContextsComeAndGo() {
    std::atomic<AudioOut2ContextHandle> current{0};
    std::atomic<bool> stop{false};
    std::array<std::atomic<bool>, 3> reached{};
    const auto use = [&](std::size_t user, auto call) {
        return std::thread([&, user, call] {
            for (; !stop.load(); std::this_thread::yield()) {
                const auto handle = current.load();
                if (handle == 0) continue;
                const int result = call(handle);
                Require(result == 0 || result == queueFull || result == errorInvalidHandle, "a call on a context that is being destroyed returned an unknown result");
                if (result != errorInvalidHandle) reached[user].store(true);
            }
        });
    };
    std::array<std::thread, 3> users{
        use(0, [](AudioOut2ContextHandle handle) { return sceAudioOut2ContextPush(handle, 0); }),
        use(1, [](AudioOut2ContextHandle handle) {
            std::uint32_t level = 0;
            std::uint32_t available = 0;
            return sceAudioOut2ContextGetQueueLevel(handle, &level, &available);
        }),
        use(2, [](AudioOut2ContextHandle handle) {
            AudioOut2PortParam params{};
            params.data_format = 2u << 8;
            params.sampling_freq = AUDIO_OUT2_SAMPLE_RATE;
            AudioOut2PortHandle port = 0;
            return sceAudioOut2PortCreate(handle, &params, &port);
        }),
    };
    const auto end = std::chrono::steady_clock::now() + churnTime;
    const auto allReached = [&] { return std::ranges::all_of(reached, [](const auto& user) { return user.load(); }); };
    for (int round = 0; !allReached() || (round < churnRounds && std::chrono::steady_clock::now() < end); ++round) {
        const auto handle = CreateContext();
        current.store(handle);
        std::this_thread::yield();
        Require(sceAudioOut2ContextDestroy(handle) == 0, "a context in use was not destroyed");
    }
    stop.store(true);
    for (auto& user : users) user.join();
}

}

int main(int argc, char** argv) {
    const std::string name = argc == 2 ? argv[1] : "";
    SetEnvironment("SDL_AUDIODRIVER", name == "--advanced-grain" ? "dummy" : "disk");
    SetEnvironment("SDL_DISKAUDIOFILE", std::filesystem::temp_directory_path().string());
    if (name == "--room-after") PushWaitsForRoomAfterItsGrain();
    else if (name == "--room-before") PushWaitsForRoomBeforeItsGrain();
    else if (name == "--advanced-grain") PushWaitsForAnAdvancedGrain();
    else if (name == "--churn") CallsWhileContextsComeAndGo();
    else Require(false, "usage: audio_out2_destroy_in_use_tests --room-after | --room-before | --advanced-grain | --churn");
    return 0;
}
