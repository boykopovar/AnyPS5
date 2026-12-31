#include "prx/libSceAudioOut/include/AudioOut2.hpp"
#include "prx/libSceAudioOut/include/InventoryExports.hpp"
#include "prx/libSceAudioOut/src/AudioOut2Internal.hpp"
#include "prx/libSceAudioOut/src/AudioOut2PadMix.hpp"
#include "SceTypes.hpp"

#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

static void Require(bool value) { if (!value) std::abort(); }

static void SetEnvironment(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

static void UnsetEnvironment(const char* name) {
#ifdef _WIN32
    _putenv_s(name, "");
#else
    unsetenv(name);
#endif
}

namespace {

constexpr std::uint32_t grain = 256;
constexpr std::uint32_t queueDepth = 2;
constexpr std::uint32_t queueCapacity = queueDepth + 1;
constexpr std::uint32_t cushionGrains = 8;
constexpr std::uint32_t frequency = 48000;
constexpr std::uint32_t formatMonoFloat = 1u << 8;
constexpr std::uint32_t formatStereoFloat = 2u << 8;
constexpr std::uint32_t attributeData = 0;
constexpr int queueFull = static_cast<int>(0x80260507);
constexpr int errorInvalidArgument = static_cast<int>(0x80260502);
constexpr int errorInvalidHandle = static_cast<int>(0x80268001);
constexpr int errorPortAlreadyDestroyed = static_cast<int>(0x80268009);
constexpr float masterGain = 0.5f;
constexpr float tolerance = 1e-5f;

struct Session {
    std::filesystem::path path;
    AudioOut2ContextHandle context = 0;
    AudioOut2PortHandle port = 0;
    std::vector<std::byte> memory;
    std::vector<float> buffer = std::vector<float>(static_cast<std::size_t>(grain) * 2, 0.0f);

    bool low;

    explicit Session(const char* name, bool lowLatency = false) : path(std::filesystem::temp_directory_path() / (std::to_string(std::random_device{}()) + "-" + name)), low(lowLatency) {
        std::filesystem::remove(path);
        SetEnvironment("SDL_DISKAUDIOFILE", path.string());
        AudioOut2ContextParam params{};
        Require(sceAudioOut2ContextResetParam(&params) == 0);
        params.num_grains = grain;
        params.queue_depth = queueDepth;
        if (low) {
            std::size_t memorySize = 0;
            Require(sceAudioOut2LoContextQueryMemory(&params, &memorySize) == 0);
            memory = std::vector<std::byte>(memorySize);
            Require(sceAudioOut2LoContextCreate(&params, memory.data(), memory.size(), &context) == 0);
        } else {
            Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &context) == 0);
        }
        AudioOut2PortParam port{};
        port.port_type = 0;
        port.data_format = formatStereoFloat;
        port.sampling_freq = frequency;
        Require((low ? sceAudioOut2LoPortCreate : sceAudioOut2PortCreate)(context, &port, &this->port) == 0);
    }

    void Point(const void* data) {
        const AudioOut2Attribute attribute{attributeData, 0, &data, sizeof(data)};
        Require((low ? sceAudioOut2LoPortSetAttributes : sceAudioOut2PortSetAttributes)(port, &attribute, 1) == 0);
    }

    void Fill(float value) {
        for (float& sample : buffer) sample = value;
    }

    std::vector<float> Close() {
        Require((low ? sceAudioOut2LoPortDestroy : sceAudioOut2PortDestroy)(port) == 0);
        Require((low ? sceAudioOut2LoContextDestroy : sceAudioOut2ContextDestroy)(context) == 0);
        std::ifstream file(path, std::ios::binary);
        const std::vector<char> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        file.close();
        std::filesystem::remove(path);
        Require(bytes.size() % sizeof(float) == 0);
        const auto* samples = reinterpret_cast<const float*>(bytes.data());
        return {samples, samples + bytes.size() / sizeof(float)};
    }
};

std::size_t FirstNonZero(const std::vector<float>& played, std::size_t from = 0) {
    while (from < played.size() && played[from] == 0.0f) from++;
    return from;
}

bool Constant(const std::vector<float>& played, std::size_t first, std::size_t count, float value) {
    if (first + count > played.size()) return false;
    for (std::size_t index = first; index < first + count; index++) {
        if (std::fabs(played[index] - value) > tolerance) return false;
    }
    return true;
}

void TestReadAtNextPush() {
    Session session("anyps5_audio_out2_next_push.raw");
    session.Fill(0.25f);
    session.Point(session.buffer.data());
    Require(sceAudioOut2ContextPush(session.context, 1) == 0);
    session.Fill(0.5f);
    Require(sceAudioOut2ContextPush(session.context, 1) == 0);
    session.Fill(0.75f);
    Require(sceAudioOut2ContextPush(session.context, 1) == 0);
    session.Fill(0.0f);
    session.Point(nullptr);
    for (std::uint32_t push = 0; push < cushionGrains * 4; push++) Require(sceAudioOut2ContextPush(session.context, 1) == 0);
    const auto played = session.Close();
    const auto first = FirstNonZero(played);
    const std::size_t samples = static_cast<std::size_t>(grain) * 2;
    Require(Constant(played, first, samples, 0.5f * masterGain));
    Require(Constant(played, first + samples, samples, 0.75f * masterGain));
    Require(FirstNonZero(played, first + 2 * samples) == played.size());
}

void TestRecreatedPort() {
    Session session("anyps5_audio_out2_recreated_port.raw");
    session.Fill(0.5f);
    session.Point(session.buffer.data());
    Require(sceAudioOut2ContextPush(session.context, 1) == 0);
    const auto first = session.port;
    Require(sceAudioOut2PortDestroy(session.port) == 0);
    AudioOut2PortParam mono{};
    mono.port_type = 0;
    mono.data_format = formatMonoFloat;
    mono.sampling_freq = frequency;
    Require(sceAudioOut2PortCreate(session.context, &mono, &session.port) == 0);
    Require(session.port == first);
    const std::vector<float> monoBuffer(grain, 0.75f);
    session.Point(monoBuffer.data());
    Require(sceAudioOut2ContextPush(session.context, 1) == 0);
    session.Point(nullptr);
    for (std::uint32_t push = 0; push < cushionGrains * 4; push++) Require(sceAudioOut2ContextPush(session.context, 1) == 0);
    const auto played = session.Close();
    const auto start = FirstNonZero(played);
    const std::size_t samples = static_cast<std::size_t>(grain) * 2;
    Require(Constant(played, start, samples, 0.75f * masterGain));
    Require(FirstNonZero(played, start + samples) == played.size());
}

void TestLevelExcludesCushion() {
    Session session("anyps5_audio_out2_level.raw");
    session.Point(nullptr);
    std::uint32_t level = 99;
    std::uint32_t available = 99;
    Require(sceAudioOut2ContextGetQueueLevel(session.context, &level, &available) == 0);
    Require(level == 0 && available == queueCapacity);
    std::uint32_t accepted = 0;
    int result = 0;
    while ((result = sceAudioOut2ContextPush(session.context, 0)) == 0) {
        accepted++;
        Require(accepted < 1000);
    }
    Require(result == queueFull);
    Require(accepted >= cushionGrains + queueCapacity);
    session.Close();
}

void TestDeviceLevelDoesNotWaitForTheContext(bool low) {
    Session session("anyps5_audio_out2_level_poll.raw", low);
    auto& context = *reinterpret_cast<AudioOut2Context*>(session.context);
    Require(context.device != 0);
    std::promise<void> started;
    auto ready = started.get_future();
    std::unique_lock lock(context.lock);
    auto poll = std::async(std::launch::async, [&] {
        started.set_value();
        std::uint32_t level = 99;
        std::uint32_t available = 99;
        Require((low ? sceAudioOut2LoContextGetQueueLevel : sceAudioOut2ContextGetQueueLevel)(session.context, &level, &available) == 0);
        return std::pair{level, available};
    });
    ready.wait();
    const bool completed = poll.wait_for(std::chrono::seconds(1)) == std::future_status::ready;
    lock.unlock();
    const auto result = poll.get();
    session.Close();
    Require(completed);
    Require(result.first == 0 && result.second == queueCapacity);
}

void TestLevelWithoutADeviceUsesThePlaybackClock() {
    Session session("anyps5_audio_out2_no_device.raw");
    auto& context = *reinterpret_cast<AudioOut2Context*>(session.context);
    SDL_CloseAudioDevice(std::exchange(context.device, 0));
    context.deviceBacked = false;
    context.queued = queueCapacity;
    context.playHead = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    std::uint32_t level = 99;
    std::uint32_t available = 99;
    Require(sceAudioOut2ContextGetQueueLevel(session.context, &level, &available) == 0);
    Require(level == queueCapacity && available == 0);
    context.playHead = std::chrono::steady_clock::now() - std::chrono::seconds(5);
    Require(sceAudioOut2LoContextGetQueueLevel(session.context, &level, &available) == 0);
    Require(level == 0 && available == queueCapacity);
    session.Close();
}

void TestBlockingPushWaitsForRoomWithoutADevice() {
    SetEnvironment("SDL_DISKAUDIOFILE", std::filesystem::temp_directory_path().string());
    constexpr std::uint32_t paced = 1024;
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0);
    params.num_grains = paced;
    params.queue_depth = queueDepth;
    AudioOut2ContextHandle handle = 0;
    Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &handle) == 0);
    Require(reinterpret_cast<AudioOut2Context*>(handle)->device == 0);
    std::uint32_t level = 99;
    std::uint32_t available = 99;
    for (std::uint32_t round = 0; round < 4; round++) {
        Require(sceAudioOut2ContextPush(handle, 1) == 0);
        Require(sceAudioOut2ContextGetQueueLevel(handle, &level, &available) == 0);
        Require(level < queueCapacity && available > 0);
    }
    Require(sceAudioOut2ContextDestroy(handle) == 0);
}

AudioOut2ContextHandle CreateContextOnATestClock(std::uint32_t depth = queueDepth) {
    SetEnvironment("SDL_DISKAUDIOFILE", std::filesystem::temp_directory_path().string());
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0);
    params.num_grains = grain;
    params.queue_depth = depth;
    AudioOut2ContextHandle handle = 0;
    Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &handle) == 0);
    auto& context = *reinterpret_cast<AudioOut2Context*>(handle);
    std::lock_guard lock(context.lock);
    Require(context.device == 0);
    const auto start = std::chrono::steady_clock::now();
    context.clockForTest = start;
    context.playHead = start;
    return handle;
}

void PlayOneGrainOnTheTestClock(AudioOut2ContextHandle handle) {
    auto& context = *reinterpret_cast<AudioOut2Context*>(handle);
    std::lock_guard lock(context.lock);
    *context.clockForTest += std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(static_cast<double>(grain) / frequency)) + std::chrono::microseconds(1);
}

template<class Predicate>
bool ContextReaches(AudioOut2ContextHandle handle, std::chrono::milliseconds limit, Predicate predicate) {
    auto& context = *reinterpret_cast<AudioOut2Context*>(handle);
    const auto deadline = std::chrono::steady_clock::now() + limit;
    for (;;) {
        {
            std::lock_guard lock(context.lock);
            if (predicate(context)) return true;
        }
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

std::uint32_t QueueLevelNow(AudioOut2ContextHandle handle) {
    std::uint32_t level = 99;
    std::uint32_t available = 99;
    Require(sceAudioOut2ContextGetQueueLevel(handle, &level, &available) == 0);
    Require(level + available == queueCapacity);
    return level;
}

void TestQueueHoldsOneGrainMoreThanItsDepth() {
    for (const std::uint32_t depth : {1u, 2u, 3u, 5u}) {
        const auto handle = CreateContextOnATestClock(depth);
        for (std::uint32_t pushed = 0;; pushed++) {
            std::uint32_t level = 99;
            std::uint32_t available = 99;
            Require(sceAudioOut2ContextGetQueueLevel(handle, &level, &available) == 0);
            Require(level == pushed && available == depth + 1 - pushed);
            if (available == 0) break;
            Require(sceAudioOut2ContextAdvance(handle) == 0);
            Require(sceAudioOut2ContextPush(handle, 0) == 0);
        }
        Require(sceAudioOut2ContextPush(handle, 0) == queueFull);
        PlayOneGrainOnTheTestClock(handle);
        Require(sceAudioOut2ContextPush(handle, 0) == 0);
        Require(sceAudioOut2ContextDestroy(handle) == 0);
    }
}

void TestBlockingPushStaysBlockedUntilPlaybackFreesASlot() {
    const auto handle = CreateContextOnATestClock();
    for (std::uint32_t push = 0; push + 1 < queueCapacity; push++) Require(sceAudioOut2ContextPush(handle, 1) == 0);
    Require(QueueLevelNow(handle) == queueCapacity - 1);
    auto push = std::async(std::launch::async, [handle] { return sceAudioOut2ContextPush(handle, 1); });
    std::uint64_t pushesOnceQueued = 0;
    Require(ContextReaches(handle, std::chrono::seconds(10), [&](const AudioOut2Context& context) {
        pushesOnceQueued = context.pushes;
        return context.queued == queueCapacity;
    }));
    Require(pushesOnceQueued == queueCapacity - 1);
    Require(push.wait_for(std::chrono::seconds(0)) == std::future_status::timeout);
    Require(QueueLevelNow(handle) == queueCapacity);
    PlayOneGrainOnTheTestClock(handle);
    Require(push.get() == 0);
    Require(QueueLevelNow(handle) == queueCapacity - 1);
    Require(sceAudioOut2ContextDestroy(handle) == 0);
}

void TestBlockingPushOnAFullQueueQueuesOnlyOnceASlotIsFree() {
    const auto handle = CreateContextOnATestClock();
    for (std::uint32_t push = 0; push < queueCapacity; push++) Require(sceAudioOut2ContextPush(handle, 0) == 0);
    Require(sceAudioOut2ContextPush(handle, 0) == queueFull);
    auto push = std::async(std::launch::async, [handle] { return sceAudioOut2ContextPush(handle, 1); });
    Require(!ContextReaches(handle, std::chrono::seconds(1), [](const AudioOut2Context& context) { return context.queued > queueCapacity; }));
    Require(push.wait_for(std::chrono::seconds(0)) == std::future_status::timeout);
    PlayOneGrainOnTheTestClock(handle);
    PlayOneGrainOnTheTestClock(handle);
    Require(push.get() == 0);
    Require(QueueLevelNow(handle) == queueCapacity - 1);
    Require(sceAudioOut2ContextDestroy(handle) == 0);
}

void TestPrimingAfterRunningDry() {
    Session session("anyps5_audio_out2_priming.raw");
    session.Fill(0.5f);
    session.Point(session.buffer.data());
    for (std::uint32_t push = 0; push < 12; push++) Require(sceAudioOut2ContextPush(session.context, 1) == 0);
    session.Point(nullptr);
    Require(sceAudioOut2ContextPush(session.context, 1) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    session.Fill(-0.5f);
    session.Point(session.buffer.data());
    for (std::uint32_t push = 0; push < 12; push++) Require(sceAudioOut2ContextPush(session.context, 1) == 0);
    session.Point(nullptr);
    for (std::uint32_t push = 0; push < cushionGrains * 4; push++) Require(sceAudioOut2ContextPush(session.context, 1) == 0);
    const auto played = session.Close();
    const std::size_t burst = static_cast<std::size_t>(grain) * 2 * 12;
    const auto first = FirstNonZero(played);
    Require(Constant(played, first, burst, 0.5f * masterGain));
    const auto second = FirstNonZero(played, first + burst);
    Require(second < played.size() && second - (first + burst) >= static_cast<std::size_t>(grain) * 2);
    Require(Constant(played, second, burst, -0.5f * masterGain));
}

void TestLowLatencyCallsRejectBadArguments() {
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0);
    errno = 73;
    Require(sceAudioOut2ContextResetParam(reinterpret_cast<AudioOut2ContextParam*>(0x10)) == static_cast<int>(0x80260502));
    Require(errno == 73);
    params.num_grains = grain;
    params.queue_depth = queueDepth;
    constexpr int errorInvalidParam = static_cast<int>(0x80268001);
    const std::size_t sizeSentinel = 0x1234;
    std::size_t size = sizeSentinel;
    Require(sceAudioOut2LoContextQueryMemory(nullptr, &size) == errorInvalidParam);
    Require(sceAudioOut2LoContextQueryMemory(&params, nullptr) == 0);
    Require(size == sizeSentinel);
    Require(sceAudioOut2LoContextQueryMemory(&params, &size) == 0);
    errno = 73;
    Require(sceAudioOut2LoContextQueryMemory(&params, reinterpret_cast<std::size_t*>(0x10)) == errorInvalidParam);
    Require(sceAudioOut2LoContextQueryMemoryEx(&params, nullptr, reinterpret_cast<std::size_t*>(0x10)) == errorInvalidParam);
    Require(errno == 73);
    std::size_t standardSize = sizeSentinel;
    Require(sceAudioOut2ContextQueryMemory(&params, &standardSize) == 0);
    Require(size == 0x5b1c && standardSize == 61196 + 2912 * static_cast<std::size_t>(params.max_ports));
    errno = 73;
    Require(sceAudioOut2ContextQueryMemory(&params, reinterpret_cast<std::size_t*>(0x10)) == static_cast<int>(0x80260502));
    Require(errno == 73);

    const AudioOut2ContextHandle contextSentinel = 0x5A5A;
    AudioOut2ContextHandle context = contextSentinel;
    Require(sceAudioOut2LoContextCreate(nullptr, nullptr, 0, &context) == errorInvalidParam);
    Require(context == contextSentinel);
    Require(sceAudioOut2LoContextCreate(&params, nullptr, 0, nullptr) == errorInvalidParam);
    Require(sceAudioOut2LoContextCreate(&params, nullptr, 0, &context) == errorInvalidParam);
    Require(context == contextSentinel);

    Require(sceAudioOut2LoContextDestroy(0) == errorInvalidHandle);
    Require(sceAudioOut2LoContextAdvance(0) == errorInvalidHandle);
    Require(sceAudioOut2LoContextPush(0, 0) == errorInvalidHandle);
    Require(sceAudioOut2LoContextPush(0, 1) == errorInvalidHandle);
    std::uint32_t level = 77;
    std::uint32_t available = 78;
    Require(sceAudioOut2LoContextGetQueueLevel(0, &level, &available) == errorInvalidHandle);
    Require(level == 77 && available == 78);
    const AudioOut2Attribute attribute{0, 0, nullptr, 0};
    Require(sceAudioOut2LoContextSetAttributes(0, &attribute, 1) == errorInvalidHandle);

    AudioOut2PortParam portParams{};
    portParams.port_type = 0;
    portParams.data_format = formatStereoFloat;
    portParams.sampling_freq = frequency;
    const AudioOut2PortHandle portSentinel = 0x6B6B;
    AudioOut2PortHandle port = portSentinel;
    Require(sceAudioOut2LoPortCreate(0, &portParams, &port) == errorInvalidHandle);
    Require(port == portSentinel);
    Require(sceAudioOut2LoPortDestroy(0) == errorInvalidHandle);
    Require(sceAudioOut2LoPortSetAttributes(0, &attribute, 1) == errorInvalidHandle);
    AudioOut2PortState state;
    Require(sceAudioOut2LoPortGetState(0, &state) == errorInvalidHandle);
    uint8_t extra = 0xAA;
    Require(sceAudioOut2LoPortGetStateEx(0, nullptr, &extra) == errorInvalidParam);
    Require(extra == 0xAA);
    Require(sceAudioOut2LoPortGetStateEx(0, &state, &extra) == errorInvalidHandle);
    Require(extra == 0xAA);

    Session session("anyps5_audio_out2_low_arguments.raw", true);
    Require(sceAudioOut2LoPortCreate(session.context, nullptr, &port) == errorInvalidArgument);
    Require(port == portSentinel);
    Require(sceAudioOut2LoPortCreate(session.context, &portParams, nullptr) == errorInvalidArgument);
    Require(sceAudioOut2LoContextSetAttributes(session.context, nullptr, 1) == static_cast<int>(0x80268001));
    Require(sceAudioOut2LoContextSetAttributes(session.context, nullptr, 0) == static_cast<int>(0x80268001));
    Require(sceAudioOut2LoContextSetAttributes(session.context, &attribute, 1) == static_cast<int>(0x80268001));
    const std::uint32_t measuredValue = 1;
    const AudioOut2Attribute measured{2, 0, &measuredValue, sizeof(measuredValue)};
    Require(sceAudioOut2LoContextSetAttributes(session.context, &measured, 1) == 0);
    Require(sceAudioOut2LoPortSetAttributes(session.port, nullptr, 1) == errorInvalidParam);
    Require(sceAudioOut2LoPortSetAttributes(session.port, nullptr, 0) == errorInvalidParam);
    Require(sceAudioOut2LoPortSetAttributes(session.port, &measured, 0) == errorInvalidParam);
    Require(sceAudioOut2PortSetAttributes(session.port, nullptr, 1) == errorInvalidParam);
    Require(sceAudioOut2PortSetAttributesEx(session.port, nullptr, 0) == errorInvalidParam);
    const std::uint32_t attributeValue = 1;
    AudioOut2Attribute checker{};
    checker.value = &attributeValue;
    checker.value_size = sizeof(attributeValue);
    checker.attribute_id = 0x36;
    Require(sceAudioOut2LoPortSetAttributes(session.port, &checker, 1) == 0);
    checker.attribute_id = 0x37;
    Require(sceAudioOut2LoPortSetAttributes(session.port, &checker, 1) == errorInvalidParam);
    Require(sceAudioOut2LoPortSetAttributesEx(session.port, &checker, 1) == errorInvalidParam);
    Require(sceAudioOut2PortSetAttributes(session.port, &checker, 1) == errorInvalidParam);
    Require(sceAudioOut2PortSetAttributesEx(session.port, &checker, 1) == 0);
    checker.attribute_id = 0x39;
    Require(sceAudioOut2PortSetAttributesEx(session.port, &checker, 1) == 0);
    checker.attribute_id = 0x3a;
    Require(sceAudioOut2PortSetAttributesEx(session.port, &checker, 1) == errorInvalidParam);
    checker.attribute_id = 0x0e;
    Require(sceAudioOut2PortSetAttributes(session.port, &checker, 1) == errorInvalidParam);
    checker.attribute_id = 0x1f;
    Require(sceAudioOut2PortSetAttributesEx(session.port, &checker, 1) == errorInvalidParam);
    checker.attribute_id = 6;
    checker.value = nullptr;
    Require(sceAudioOut2PortSetAttributes(session.port, &checker, 1) == 0);
    checker.attribute_id = 1;
    Require(sceAudioOut2PortSetAttributes(session.port, &checker, 1) == errorInvalidParam);
    Require(sceAudioOut2LoPortGetState(session.port, nullptr) == errorInvalidArgument);
    Require(sceAudioOut2LoPortGetStateEx(session.port, nullptr, &extra) == errorInvalidParam);
    Require(extra == 0xAA);
    Require(sceAudioOut2LoContextGetQueueLevel(session.context, nullptr, nullptr) == 0);
    std::memset(&state, 0xAB, sizeof(state));
    Require(sceAudioOut2LoPortGetState(session.port, &state) == 0);
    Require(state.output == 1 && state.num_channels == 2 && state.volume == 127 && state.reroute_counter == 0 && state.flags == 0);
    std::memset(&state, 0xAB, sizeof(state));
    Require(sceAudioOut2LoPortGetStateEx(session.port, &state, nullptr) == 0);
    Require(state.output == 1 && state.num_channels == 2 && state.volume == 127 && state.reroute_counter == 0 && state.flags == 0);
    std::memset(&state, 0xAB, sizeof(state));
    extra = 0x55;
    Require(sceAudioOut2LoPortGetStateEx(session.port, &state, &extra) == 0);
    Require(state.output == 1 && state.num_channels == 2 && state.volume == 127 && state.reroute_counter == 0 && state.flags == 0);
    Require(extra == 0);
    const auto destroyed = session.port;
    Require(sceAudioOut2LoPortDestroy(destroyed) == 0);
    Require(sceAudioOut2LoPortDestroy(destroyed) == errorPortAlreadyDestroyed);
    Require(sceAudioOut2LoPortGetState(destroyed, &state) == errorInvalidHandle);
    extra = 0xBB;
    Require(sceAudioOut2LoPortGetStateEx(destroyed, &state, &extra) == errorInvalidHandle);
    Require(extra == 0xBB);
    Require(sceAudioOut2LoPortSetAttributes(destroyed, &attribute, 1) == errorInvalidHandle);
    Require(sceAudioOut2LoContextDestroy(session.context) == 0);
    std::filesystem::remove(session.path);
}

void TestLowLatencyReadsAtNextPush() {
    Session session("anyps5_audio_out2_low_next_push.raw", true);
    session.Fill(0.25f);
    session.Point(session.buffer.data());
    Require(sceAudioOut2LoContextPush(session.context, 1) == 0);
    session.Fill(0.5f);
    Require(sceAudioOut2LoContextPush(session.context, 1) == 0);
    session.Fill(0.75f);
    Require(sceAudioOut2LoContextPush(session.context, 1) == 0);
    session.Fill(0.0f);
    session.Point(nullptr);
    for (std::uint32_t push = 0; push < cushionGrains * 4; push++) Require(sceAudioOut2LoContextPush(session.context, 1) == 0);
    const auto played = session.Close();
    const auto first = FirstNonZero(played);
    const std::size_t samples = static_cast<std::size_t>(grain) * 2;
    Require(Constant(played, first, samples, 0.5f * masterGain));
    Require(Constant(played, first + samples, samples, 0.75f * masterGain));
    Require(FirstNonZero(played, first + 2 * samples) == played.size());
}

void TestLowLatencyAdvanceKeepsTheAdvancedGrain() {
    Session session("anyps5_audio_out2_low_advance.raw", true);
    session.Fill(0.25f);
    session.Point(session.buffer.data());
    Require(sceAudioOut2LoContextAdvance(session.context) == 0);
    session.Fill(0.75f);
    session.Point(nullptr);
    for (std::uint32_t push = 0; push < cushionGrains * 4; push++) {
        Require(sceAudioOut2LoContextPush(session.context, 1) == 0);
        Require(sceAudioOut2LoContextAdvance(session.context) == 0);
    }
    const auto played = session.Close();
    const auto first = FirstNonZero(played);
    const std::size_t samples = static_cast<std::size_t>(grain) * 2;
    Require(Constant(played, first, samples, 0.25f * masterGain));
    Require(FirstNonZero(played, first + samples) == played.size());
}

void TestLowLatencyQueueLevelFillsToTheCapacity() {
    Session session("anyps5_audio_out2_low_level.raw", true);
    session.Point(nullptr);
    std::uint32_t level = 99;
    std::uint32_t available = 99;
    Require(sceAudioOut2LoContextGetQueueLevel(session.context, &level, &available) == 0);
    Require(level == 0 && available == queueCapacity);
    std::uint32_t accepted = 0;
    int result = 0;
    while ((result = sceAudioOut2LoContextPush(session.context, 0)) == 0) {
        accepted++;
        Require(accepted < 1000);
    }
    Require(result == queueFull);
    Require(accepted >= cushionGrains + queueCapacity);
    Require(sceAudioOut2LoContextGetQueueLevel(session.context, &level, &available) == 0);
    Require(level <= queueCapacity && level + available == queueCapacity);
    session.Close();
}

}

int main() {
    UnsetEnvironment(AUDIO_PAD_SPEAKER_FALLBACK_ENV);
    SetEnvironment("SDL_AUDIODRIVER", "disk");
    TestReadAtNextPush();
    TestRecreatedPort();
    TestLevelExcludesCushion();
    TestDeviceLevelDoesNotWaitForTheContext(false);
    TestDeviceLevelDoesNotWaitForTheContext(true);
    TestLevelWithoutADeviceUsesThePlaybackClock();
    TestQueueHoldsOneGrainMoreThanItsDepth();
    TestBlockingPushStaysBlockedUntilPlaybackFreesASlot();
    TestBlockingPushOnAFullQueueQueuesOnlyOnceASlotIsFree();
    TestBlockingPushWaitsForRoomWithoutADevice();
    TestPrimingAfterRunningDry();
    TestLowLatencyCallsRejectBadArguments();
    TestLowLatencyReadsAtNextPush();
    TestLowLatencyAdvanceKeepsTheAdvancedGrain();
    TestLowLatencyQueueLevelFillsToTheCapacity();
    return 0;
}
