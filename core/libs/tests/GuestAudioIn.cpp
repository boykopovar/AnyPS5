#include "prx/libSceAudioIn/include/AudioIn.hpp"
#include "prx/libSceAudioIn/AudioInCapture.hpp"
#include "prx/libSceAudioIn/AudioInDeviceSelection.hpp"
#include "prx/libSceAudioIn/AudioInOpenWithin.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

static void Require(bool value) { if (!value) std::abort(); }

template<typename TCall>
static bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    return false;
}

static void SetEnvironment(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

namespace {

constexpr int user = 0x10000000;

void TestCaptureDeviceSelection() {
    using audioin::detail::CaptureDeviceMatchKind;
    const std::array<const char*, 3> names{"Microphone A", nullptr, "Microphone B"};
    auto getName = [&names](int index) { return names[static_cast<std::size_t>(index)]; };
    Require(audioin::detail::selectCaptureDevice("", 3, getName).kind == CaptureDeviceMatchKind::Default);
    Require(audioin::detail::selectCaptureDevice("default", 3, getName).kind == CaptureDeviceMatchKind::Default);
    const auto found = audioin::detail::selectCaptureDevice("Microphone B", 3, getName);
    Require(found.kind == CaptureDeviceMatchKind::Found && found.index == 2);
    Require(audioin::detail::selectCaptureDevice("Missing", 3, getName).kind == CaptureDeviceMatchKind::Missing);
    const auto ambiguousNames = [](int index) { return index < 2 ? "USB microphone" : "Other"; };
    Require(audioin::detail::selectCaptureDevice("USB microphone", 3, ambiguousNames).kind == CaptureDeviceMatchKind::Ambiguous);
    Require(audioin::detail::selectCaptureDevice("Microphone A", -1, getName).kind == CaptureDeviceMatchKind::Missing);
}

void TestConfiguredDeviceUnavailable() {
    constexpr int invalidDevice = static_cast<int>(0x8026010f);
    SetEnvironment("SDL_AUDIODRIVER", "none");
    SetEnvironment("ANYPS5_AUDIO_IN_DEVICE", "AnyPS5 missing capture device 7fd5622b");
    Require(sceAudioInOpen(user, 0, 0, 256, 48000, 2) == invalidDevice);
    SetEnvironment("ANYPS5_AUDIO_IN_DEVICE", "");
}

void TestOpenEx() {
    constexpr int invalidSize = static_cast<int>(0x80260102);
    constexpr int invalidFreq = static_cast<int>(0x80260103);
    constexpr int invalidType = static_cast<int>(0x80260104);
    Require(sceAudioInOpenEx(user, 6, 0, 7, 256, 48000, 2) == invalidType);
    Require(sceAudioInOpenEx(user, 0, 0, 7, 512, 48000, 2) == invalidSize);
    constexpr int invalidParam = static_cast<int>(0x80260106);
    Require(sceAudioInOpenEx(user, 0, 0, 7, 256, 44100, 2) == invalidFreq);
    const int port0 = sceAudioInOpenEx(user, 0, 0, 7, 256, 48000, 0);
    Require(port0 > 0 && sceAudioInClose(port0) == 0);
    Require(sceAudioInOpenEx(user, 0, 0, 7, 256, 48000, 3) == invalidParam);
    Require(sceAudioInOpenEx(user, 0, 0, 7, 256, 48000, 4) == invalidParam);
    Require(sceAudioInHqOpenEx(user, 0, 0, 7, 128, 44100, 2) == invalidFreq);
    const int hqPort0 = sceAudioInHqOpenEx(user, 0, 0, 7, 128, 48000, 0);
    Require(hqPort0 > 0 && sceAudioInClose(hqPort0) == 0);
    Require(sceAudioInHqOpenEx(user, 0, 0, 7, 128, 48000, 3) == invalidParam);
    Require(sceAudioInHqOpenEx(user, 0, 0, 7, 128, 48000, 4) == invalidParam);
    int port = sceAudioInOpenEx(user, 0, 0, 7, 256, 48000, 2);
    Require(port > 0 && sceAudioInClose(port) == 0);
    port = sceAudioInHqOpenEx(user, 0, 0, 7, 256, 16000, 2);
    Require(port > 0 && sceAudioInClose(port) == 0);
    Require(sceAudioInSetCompressorPreGain() == 0 && sceAudioInSetNoiseGateThreshold() == 0);
}

void TestActivePortStates(bool hasDevice) {
    const int expectedState = hasDevice ? 0 : 1;
    const int openPort = sceAudioInOpen(user, 0, 0, 256, 48000, 2);
    Require(openPort > 0);
    Require(sceAudioInGetSilentState(openPort) == expectedState);
    Require(sceAudioInClose(openPort) == 0);

    const int openExPort = sceAudioInOpenEx(user, 0, 0, 7, 256, 48000, 2);
    Require(openExPort > 0);
    Require(sceAudioInGetSilentState(openExPort) == expectedState);
    Require(sceAudioInClose(openExPort) == 0);

    const int hqPort = sceAudioInHqOpen(user, 0, 0, 128, 48000, 2);
    Require(hqPort > 0);
    Require(sceAudioInGetSilentState(hqPort) == expectedState);
    Require(sceAudioInClose(hqPort) == 0);

    const int hqExPort = sceAudioInHqOpenEx(user, 0, 0, 7, 128, 48000, 2);
    Require(hqExPort > 0);
    Require(sceAudioInGetSilentState(hqExPort) == expectedState);
    Require(sceAudioInClose(hqExPort) == 0);

    const int asyncPort = sceAudioInAsyncOpen(user, 0, 0, 128, 48000, 2);
    Require(asyncPort > 0);
    Require(sceAudioInGetSilentState(asyncPort) == expectedState);
    Require(sceAudioInClose(asyncPort) == 0);
}

void TestBufferBoundaryFaultRejection() {
    constexpr std::uint8_t guardBefore = 0xAA;
    constexpr std::uint8_t guardAfter = 0x55;

    struct BufferTestConfig {
        std::uint32_t len;
        std::uint32_t freq;
        std::uint32_t param;
        std::size_t frameBytes;
    };

    const BufferTestConfig configs[] = {
        {256, 48000, 2, 4},
        {128, 48000, 1, 2},
        {128, 48000, 0x10, 4},
        {128, 48000, 0x12, 8},
        {256, 16000, 1, 2},
        {256, 16000, 2, 4},
    };

    for (const auto& cfg : configs) {
        const int port = sceAudioInOpen(user, 0, 0, cfg.len, cfg.freq, cfg.param);
        Require(port > 0);
        Require(sceAudioInInput(port, nullptr) == 0);

        const std::size_t payloadBytes = static_cast<std::size_t>(cfg.len) * cfg.frameBytes;
        std::vector<std::uint8_t> buffer(payloadBytes + 32, 0);
        std::fill_n(buffer.begin(), 16, guardBefore);
        std::fill_n(buffer.begin() + 16 + payloadBytes, 16, guardAfter);

        std::uint8_t* dest = buffer.data() + 16;
        Require(sceAudioInInput(port, dest) == static_cast<int>(cfg.len));

        for (std::size_t i = 0; i < 16; ++i) {
            Require(buffer[i] == guardBefore);
        }
        for (std::size_t i = 16 + payloadBytes; i < buffer.size(); ++i) {
            Require(buffer[i] == guardAfter);
        }

        Require(sceAudioInClose(port) == 0);
    }
}

void TestValidation() {
    constexpr int invalidHandle = static_cast<int>(0x80260101);
    constexpr int invalidSize = static_cast<int>(0x80260102);
    constexpr int invalidFreq = static_cast<int>(0x80260103);
    constexpr int invalidType = static_cast<int>(0x80260104);
    constexpr int invalidPointer = static_cast<int>(0x80260105);
    constexpr int invalidParam = static_cast<int>(0x80260106);
    constexpr int invalidState = static_cast<int>(0x80260109);
    Require(sceAudioInOpen(user, 6, 0, 256, 48000, 2) == invalidType);
    Require(sceAudioInOpen(user, 99, 0, 256, 48000, 2) == invalidType);
    Require(sceAudioInOpen(user, 0, 1, 256, 48000, 2) == invalidParam);
    Require(sceAudioInOpen(user, 0, 0, 512, 48000, 2) == invalidSize);
    Require(sceAudioInOpen(user, 0, 0, 256, 44100, 2) == invalidFreq);
    Require(sceAudioInOpen(user, 0, 0, 256, 48000, 3) == invalidParam);
    Require(sceAudioInOpen(user, 0, 0, 256, 48000, 0x20) == invalidParam);
    Require(sceAudioInHqOpen(user, 6, 0, 128, 48000, 2) == invalidType);
    Require(sceAudioInHqOpen(user, 0, 1, 128, 48000, 2) == invalidParam);
    Require(sceAudioInHqOpen(user, 0, 0, 512, 48000, 2) == invalidSize);
    Require(sceAudioInHqOpen(user, 0, 0, 128, 44100, 2) == invalidFreq);
    Require(sceAudioInHqOpen(user, 0, 0, 128, 48000, 3) == invalidParam);
    Require(sceAudioInAsyncOpen(user, 6, 0, 128, 48000, 2) == invalidType);
    Require(sceAudioInAsyncOpen(user, 0, 1, 128, 48000, 2) == invalidParam);
    Require(sceAudioInAsyncOpen(user, 0, 0, 385, 48000, 2) == invalidSize);
    Require(sceAudioInAsyncOpen(user, 0, 0, 200, 48000, 2) == invalidSize);
    Require(sceAudioInAsyncOpen(user, 0, 0, 256, 44100, 2) == invalidFreq);
    Require(sceAudioInAsyncOpen(user, 0, 0, 256, 48000, 0) == invalidSize);
    Require(sceAudioInHqOpen(user, 0, 0, 256, 48000, 2) == invalidSize);
    Require(sceAudioInHqOpen(user, 0, 0, 128, 16000, 2) == invalidFreq);
    for (const int badHandle : {-1, 0, 1, 9, invalidHandle}) {
        float gain = -2.5f;
        Require(sceAudioInGetGain(badHandle, &gain) == invalidHandle && gain == 1.0f);
        Require(sceAudioInGetRerouteCount(badHandle) == invalidHandle);
        Require(sceAudioInGetGain(badHandle, nullptr) == invalidPointer);
        Require(Faults([&] { sceAudioInGetGain(badHandle, reinterpret_cast<float*>(static_cast<std::uintptr_t>(0x10))); }));
        Require(sceAudioInClose(badHandle) == invalidHandle);
        Require(sceAudioInInput(badHandle, nullptr) == invalidHandle);
        Require(sceAudioInGetSilentState(badHandle) == invalidHandle);
    }
    int port = sceAudioInAsyncOpen(user, 0, 0, 128, 48000, 2);
    float gain = 0.0f;
    Require(port > 0 && sceAudioInGetGain(port, &gain) == 0 && gain == 1.0f && sceAudioInGetRerouteCount(port) == 0);
    Require(sceAudioInGetGain(port, nullptr) == invalidPointer);
    Require(Faults([&] { sceAudioInGetGain(port, reinterpret_cast<float*>(static_cast<std::uintptr_t>(0x10))); }));
    Require(sceAudioInClose(port) == 0);
    gain = 0.25f;
    Require(sceAudioInGetGain(port, &gain) == invalidState && gain == 1.0f && sceAudioInGetRerouteCount(port) == invalidState);
    port = sceAudioInOpen(user, 0, 0, 256, 48000, 0x10);
    gain = -1.0f;
    Require(port > 0 && sceAudioInGetGain(port, &gain) == 0 && gain == 1.0f && sceAudioInGetRerouteCount(port) == 0 && sceAudioInClose(port) == 0);
    for (const std::uint32_t format : {0u, 1u, 3u, 0x10u, 0x11u, 0x12u}) Require(sceAudioInHqOpen(user, 0, 0, 128, 48000, format) == invalidParam);
    for (const std::uint32_t size : {0u, 127u, 129u, 256u, 384u}) Require(sceAudioInAsyncOpen(user, 0, 0, size, 48000, 2) == invalidSize);
    Require(sceAudioInHqOpen(user, 2, 1, 256, 16000, 0) == invalidFreq);
    Require(sceAudioInAsyncOpen(user, 2, 1, 256, 16000, 0) == invalidFreq);
    Require(sceAudioInHqOpen(user, 2, 1, 256, 48000, 0) == invalidSize);
    Require(sceAudioInAsyncOpen(user, 2, 1, 256, 48000, 0) == invalidSize);
    port = sceAudioInAsyncOpen(user, 0, 0, 128, 48000, 0x10);
    gain = 0.5f;
    Require(port > 0 && sceAudioInGetGain(port, &gain) == 0 && gain == 1.0f && sceAudioInGetRerouteCount(port) == 0 && sceAudioInClose(port) == 0);
    Require(sceAudioInIsPadEmbeddedMic(1) == static_cast<int32_t>(0x80260109));
    const int mic = sceAudioInOpen(user, 0, 0, 256, 48000, 0x10);
    Require(mic > 0 && sceAudioInIsPadEmbeddedMic(mic) == 0 && sceAudioInClose(mic) == 0);
    Require(sceAudioInIsPadEmbeddedMic(mic) == static_cast<int32_t>(0x80260109));
}

void TestFirmwareSignatures() {
    constexpr int vmicUnavailable = static_cast<int>(0x80260100);
    constexpr int invalidHandle = static_cast<int>(0x80260101);
    constexpr int invalidSize = static_cast<int>(0x80260102);
    constexpr int invalidFreq = static_cast<int>(0x80260103);
    constexpr int invalidType = static_cast<int>(0x80260104);
    constexpr int invalidParam = static_cast<int>(0x80260106);
    constexpr int invalidState = static_cast<int>(0x80260109);
    constexpr int invalidDevice = static_cast<int>(0x8026010f);
    constexpr std::int32_t handleBase = 0x30000000;

    Require(sceAudioInDeviceIdOpen(user, 6, 0, 256, 44100, 3) == invalidType);
    Require(sceAudioInDeviceIdOpen(user, 0, 0, 256, 44100, 3) == invalidFreq);
    Require(sceAudioInDeviceIdOpen(user, 0, 0, 512, 48000, 3) == invalidSize);
    Require(sceAudioInDeviceIdOpen(user, 0, 0, 256, 48000, 3) == invalidParam);
    Require(sceAudioInDeviceIdOpen(user, 0, 0, 256, 48000, 0x20) == invalidParam);
    const int did = sceAudioInDeviceIdOpen(user, 5, 0x1f, 256, 48000, 2);
    Require(did >= handleBase && (did & 0x7f000000) == handleBase && sceAudioInClose(did) == 0);
    const int asyncId = sceAudioInDeviceIdAsyncOpen(user, 0, 7, 128, 16000, 0);
    Require(asyncId >= handleBase && sceAudioInClose(asyncId) == 0);
    const int hqId = sceAudioInDeviceIdHqOpen(user, 0, 3, 256, 16000, 0x12);
    Require(hqId >= handleBase && sceAudioInClose(hqId) == 0);
    const int deviceEx = sceAudioInDeviceOpenEx(user, 4, 0xa, 9, 128, 48000, 0x11);
    Require(deviceEx >= handleBase && sceAudioInClose(deviceEx) == 0);
    Require(sceAudioInDeviceHqOpen(user, 0, 512, 48000, 2) == invalidSize);
    const int deviceHq = sceAudioInDeviceHqOpen(user, 0, 128, 48000, 2);
    Require(deviceHq >= handleBase && sceAudioInClose(deviceHq) == 0);
    const int exPort = sceAudioInOpenEx(user, 0, 0, 999, 256, 16000, 0x12);
    Require(exPort >= handleBase && sceAudioInClose(exPort) == 0);
    Require(sceAudioInOpenEx(user, 0, 1, 0, 256, 48000, 2) == invalidParam);
    const int hqExPort = sceAudioInHqOpenEx(user, 0, 0, 55, 256, 48000, 2);
    Require(hqExPort >= handleBase && sceAudioInClose(hqExPort) == 0);
    const int devPort = sceAudioInDeviceIdOpen(user, 3, 1234, 128, 48000, 0);
    Require(devPort >= handleBase && sceAudioInClose(devPort) == 0);
    const int devAsyncPort = sceAudioInDeviceIdAsyncOpen(user, 2, 5678, 256, 16000, 1);
    Require(devAsyncPort >= handleBase && sceAudioInClose(devAsyncPort) == 0);
    const int devIdHqPort = sceAudioInDeviceIdHqOpen(user, 1, 9999, 128, 48000, 2);
    Require(devIdHqPort >= handleBase && sceAudioInClose(devIdHqPort) == 0);
    Require(sceAudioInDeviceHqOpen(user, 0, 128, 24000, 0) == invalidFreq);
    Require(sceAudioInDeviceHqOpen(user, 0, 64, 48000, 0) == invalidSize);
    const int devHqPort = sceAudioInDeviceHqOpen(user, 42, 256, 48000, 0x10);
    Require(devHqPort >= handleBase && sceAudioInClose(devHqPort) == 0);
    const int devExPort = sceAudioInDeviceOpenEx(user, 0, 77, 88, 128, 48000, 2);
    Require(devExPort >= handleBase && sceAudioInClose(devExPort) == 0);

    Require(sceAudioInIsSharedDevice(8) == invalidState);
    Require(sceAudioInIsSharedDevice(-1) == invalidState);
    Require(sceAudioInIsSharedDevice(0) == invalidState);
    const int shared = sceAudioInOpen(user, 0, 0, 256, 48000, 2);
    Require(shared >= handleBase);
    const int sharedSilent = sceAudioInGetSilentState(shared);
    Require(sharedSilent == 0 || sharedSilent == 1);
    Require(sceAudioInGetHandleStatusInfo(0, nullptr) == invalidHandle);
    Require(sceAudioInGetHandleStatusInfo(shared + 1, nullptr) == invalidHandle);
    Require(sceAudioInClose(shared) == 0);
    Require(sceAudioInGetSilentState(shared) == invalidState);
    Require(sceAudioInGetHandleStatusInfo(shared, nullptr) == invalidState);

    Require(sceAudioInSetMicLevel(1, 0, 101, 0, 0) == invalidParam);
    Require(sceAudioInSetMicLevel(9, 0, 101, 0, 0) == invalidParam);
    Require(sceAudioInSetMicLevel(5, 0, 0, 0, 0) == invalidDevice);
    Require(sceAudioInSetMicLevel(0, 0, 0, 0, 0) == invalidDevice);
    for (const int badMuteType : {0, 5, 8, 9, 10, 20, -1}) {
        Require(sceAudioInSetDeviceMuteStatus(badMuteType, 0, 0) == invalidDevice);
        Require(sceAudioInSetDeviceMuteStatus(badMuteType, 0, 1) == invalidDevice);
        Require(sceAudioInSetUserMute(badMuteType, 0, 0) == invalidDevice);
    }

    Require(sceAudioInVmicCreate(user, 512, 44100, 0) == vmicUnavailable);
    Require(sceAudioInVmicCreate(user, 256, 44100, 0) == vmicUnavailable);
}

void InputSound(int handle, std::vector<std::int16_t>& block, int samples = 256) {
    for (int attempt = 0; attempt < 200; ++attempt) {
        Require(sceAudioInInput(handle, block.data()) == samples);
        if (std::any_of(block.begin(), block.end() - 1, [](std::int16_t sample) { return sample != 0; })) return;
    }
    Require(false);
}

void TestQueuedAudioDiscard() {
    std::array<std::uint8_t, 4096> discard{};
    std::size_t calls = 0;
    audioin::detail::discardQueuedAudio(8192, discard.data(), discard.size(), [&calls](std::uint8_t*, std::uint32_t chunk) {
        ++calls;
        Require(chunk == 4096);
        return std::uint32_t{0};
    });
    Require(calls == 1);
    calls = 0;
    audioin::detail::discardQueuedAudio(8192, discard.data(), discard.size(), [&calls](std::uint8_t*, std::uint32_t) {
        ++calls;
        return std::uint32_t{1024};
    });
    Require(calls == 8);
    calls = 0;
    audioin::detail::discardQueuedAudio(1024, discard.data(), discard.size(), [&calls](std::uint8_t*, std::uint32_t) {
        ++calls;
        return std::uint32_t{2048};
    });
    Require(calls == 1);
}

void TestOpenWithin() {
    using namespace std::chrono_literals;
    const auto fast = audioin::detail::openWithin(1000ms, [] { return std::uint32_t{7}; }, [](std::uint32_t) { std::abort(); });
    Require(fast.device == 7 && !fast.timedOut);
    const auto failed = audioin::detail::openWithin(1000ms, [] { return std::uint32_t{0}; }, [](std::uint32_t) { std::abort(); });
    Require(failed.device == 0 && !failed.timedOut);
    const auto threw = audioin::detail::openWithin(1000ms,
        []() -> std::uint32_t { throw std::runtime_error("open failed"); },
        [](std::uint32_t) { std::abort(); });
    Require(threw.device == 0 && !threw.timedOut && threw.failed);
    auto release = std::make_shared<std::promise<void>>();
    auto closed = std::make_shared<std::promise<std::uint32_t>>();
    auto closedDevice = closed->get_future().share();
    const auto start = std::chrono::steady_clock::now();
    auto abandons = std::make_shared<std::atomic<int>>(0);
    auto settled = std::make_shared<std::promise<bool>>();
    const auto stalled = audioin::detail::openWithin(50ms,
        [gate = release->get_future().share()] { gate.wait(); return std::uint32_t{9}; },
        [closed](std::uint32_t device) { closed->set_value(device); },
        [abandons] { abandons->fetch_add(1); },
        [abandons, closedDevice, settled] {
            settled->set_value(abandons->load() == 1 && closedDevice.wait_for(0ms) == std::future_status::ready);
        });
    const auto elapsed = std::chrono::steady_clock::now() - start;
    Require(stalled.device == 0 && stalled.timedOut);
    Require(elapsed >= 50ms && elapsed < 1000ms);
    Require(abandons->load() == 1);
    auto settledAfter = settled->get_future();
    Require(closedDevice.wait_for(0ms) == std::future_status::timeout);
    Require(settledAfter.wait_for(0ms) == std::future_status::timeout);
    release->set_value();
    Require(settledAfter.wait_for(5s) == std::future_status::ready && settledAfter.get());
    Require(closedDevice.wait_for(5s) == std::future_status::ready && closedDevice.get() == 9);
    auto releaseThrow = std::make_shared<std::promise<void>>();
    auto throwSettled = std::make_shared<std::promise<void>>();
    auto throwSettledFuture = throwSettled->get_future();
    auto throwSettlements = std::make_shared<std::atomic<int>>(0);
    auto throwCloses = std::make_shared<std::atomic<int>>(0);
    const auto stalledThrow = audioin::detail::openWithin(50ms,
        [gate = releaseThrow->get_future().share()]() -> std::uint32_t {
            gate.wait();
            throw std::runtime_error("late open failed");
        },
        [throwCloses](std::uint32_t) { throwCloses->fetch_add(1); },
        [] {},
        [throwSettlements, throwSettled] {
            throwSettlements->fetch_add(1);
            throwSettled->set_value();
        });
    Require(stalledThrow.device == 0 && stalledThrow.timedOut && !stalledThrow.failed);
    releaseThrow->set_value();
    Require(throwSettledFuture.wait_for(5s) == std::future_status::ready);
    Require(throwSettlements->load() == 1 && throwCloses->load() == 0);
    const auto quick = audioin::detail::openWithin(1000ms, [] { return std::uint32_t{5}; }, [](std::uint32_t) { std::abort(); },
        [] { std::abort(); }, [] { std::abort(); });
    Require(quick.device == 5 && !quick.timedOut);
}

void TestOpenStall() {
    using namespace std::chrono_literals;
    const auto path = std::filesystem::temp_directory_path() / ("anyps5_audio_in_stall-" + std::to_string(std::random_device{}()) + ".raw");
    std::ofstream(path, std::ios::binary).write(std::string(4096, 0).data(), 4096);
    SetEnvironment("SDL_AUDIODRIVER", "disk");
    SetEnvironment("SDL_DISKAUDIOFILEIN", path.string());
    for (const char* invalid : {"-1", "5000ms", "10001", "999999999999999999999999"}) {
        SetEnvironment("ANYPS5_TEST_AUDIO_IN_OPEN_STALL_MS", invalid);
        const int handle = sceAudioInOpen(user, 0, 0, 256, 48000, 2);
        Require(handle > 0 && sceAudioInGetSilentState(handle) == 0);
        Require(sceAudioInClose(handle) == 0);
    }
    SetEnvironment("ANYPS5_TEST_AUDIO_IN_OPEN_STALL_MS", "5000");
    const auto start = std::chrono::steady_clock::now();
    const int stalled = sceAudioInOpen(user, 0, 0, 256, 48000, 2);
    const auto waited = std::chrono::steady_clock::now() - start;
    Require(stalled > 0);
    Require(waited >= 2900ms && waited < 4500ms);
    Require(sceAudioInGetSilentState(stalled) == 1);
    const auto pendingStart = std::chrono::steady_clock::now();
    const int pending = sceAudioInOpen(user, 0, 0, 256, 48000, 2);
    Require(std::chrono::steady_clock::now() - pendingStart < 1000ms);
    Require(pending > 0 && pending != stalled && sceAudioInGetSilentState(pending) == 1);
    SetEnvironment("ANYPS5_TEST_AUDIO_IN_OPEN_STALL_MS", "");
    const auto deadline = std::chrono::steady_clock::now() + 8s;
    for (;;) {
        Require(std::chrono::steady_clock::now() < deadline);
        const int retried = sceAudioInOpen(user, 0, 0, 256, 48000, 2);
        Require(retried > 0);
        const int silent = sceAudioInGetSilentState(retried);
        Require(sceAudioInClose(retried) == 0);
        if (silent == 0) break;
        Require(silent == 1);
        std::this_thread::sleep_for(50ms);
    }
    Require(sceAudioInClose(pending) == 0 && sceAudioInClose(stalled) == 0);
    std::filesystem::remove(path);
}

void TestCapture() {
    TestQueuedAudioDiscard();
    const auto path = std::filesystem::temp_directory_path() / ("anyps5_audio_in_capture-" + std::to_string(std::random_device{}()) + ".raw");
    std::vector<std::int16_t> recorded(256 * 2 * 4);
    for (std::size_t i = 0; i < recorded.size(); ++i) recorded[i] = static_cast<std::int16_t>(i * 7 - 3000);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(recorded.data()), static_cast<std::streamsize>(recorded.size() * 2));
    SetEnvironment("SDL_AUDIODRIVER", "disk");
    SetEnvironment("SDL_DISKAUDIOFILEIN", path.string());

    TestValidation();
    TestOpenEx();
    TestFirmwareSignatures();
    TestActivePortStates(true);
    const int handle = sceAudioInOpen(user, 0, 0, 256, 48000, 2);
    Require(handle > 0);
    const int captureSilent = sceAudioInGetSilentState(handle);
    Require(captureSilent == 0 || captureSilent == 1);
    Require(captureSilent == 0);
    std::vector<std::int16_t> block(256 * 2 + 1, 0x5555);
    std::vector<std::int16_t> captured;
    for (int i = 0; i < 4; ++i) {
        InputSound(handle, block);
        captured.insert(captured.end(), block.begin(), block.end() - 1);
        Require(block.back() == 0x5555);
    }
    Require(captured == recorded);
    Require(sceAudioInInput(handle, block.data()) == 256);
    for (std::size_t i = 0; i < 256 * 2; ++i) Require(block[i] == 0);
    Require(sceAudioInClose(handle) == 0);
    constexpr int invalidState = static_cast<int>(0x80260109);
    Require(sceAudioInGetSilentState(handle) == invalidState);
    const int async = sceAudioInAsyncOpen(user, 0, 0, 128, 48000, 2);
    Require(async == handle);
    const int asyncSilent = sceAudioInGetSilentState(async);
    Require(asyncSilent == 0 || asyncSilent == 1);
    Require(asyncSilent == 0);
    block.assign(128 * 2 + 1, 0x5555);
    InputSound(async, block, 128);
    Require(std::equal(block.begin(), block.end() - 1, recorded.begin()) && block.back() == 0x5555);
    Require(sceAudioInClose(async) == 0);
    Require(sceAudioInGetSilentState(async) == invalidState);
    std::filesystem::remove(path);
    TestBufferBoundaryFaultRejection();
}

void TestNoDevice() {
    constexpr int invalidHandle = static_cast<int>(0x80260101);
    constexpr int invalidPointer = static_cast<int>(0x80260105);
    constexpr int invalidState = static_cast<int>(0x80260109);
    constexpr int portFull = static_cast<int>(0x80260107);
    SetEnvironment("SDL_AUDIODRIVER", "none");
    TestConfiguredDeviceUnavailable();
    TestCaptureDeviceSelection();
    TestValidation();
    TestOpenEx();
    TestFirmwareSignatures();
    TestActivePortStates(false);
    TestBufferBoundaryFaultRejection();
    const int handle = sceAudioInOpen(user, 0, 0, 256, 16000, 0x12);
    Require(handle > 0);
    const int handleSilent = sceAudioInGetSilentState(handle);
    Require(handleSilent == 0 || handleSilent == 1);
    Require(handleSilent == 1);
    Require(sceAudioInGetSilentState(handle + 1) == invalidHandle);
    Require(sceAudioInInput(handle + 1, nullptr) == invalidHandle);
    std::vector<std::uint8_t> buffer(256 * 8 + 1, 0xCC);
    const auto start = std::chrono::steady_clock::now();
    for (int block = 0; block < 5; ++block) Require(sceAudioInInput(handle, buffer.data()) == 256);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    Require(elapsed >= std::chrono::milliseconds(4 * 16) && elapsed < std::chrono::milliseconds(1000));
    for (std::size_t i = 0; i < 256 * 8; ++i) Require(buffer[i] == 0);
    Require(buffer[256 * 8] == 0xCC);
    errno = EBUSY;
    Require(sceAudioInInput(handle, reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x10))) == invalidPointer && errno == EBUSY);
    Require(sceAudioInInput(handle, buffer.data()) == 256);
    Require(sceAudioInInput(handle, nullptr) == 0);
    const int hq = sceAudioInHqOpen(user, 0, 0, 128, 48000, 2);
    const int async = sceAudioInAsyncOpen(user, 1, 0, 128, 48000, 0x11);
    Require(hq > 0 && async > 0 && hq != handle && async != handle && hq != async);
    const int hqSilent = sceAudioInGetSilentState(hq);
    const int asyncSilent = sceAudioInGetSilentState(async);
    Require((hqSilent == 0 || hqSilent == 1) && (asyncSilent == 0 || asyncSilent == 1));
    Require(hqSilent == 1 && asyncSilent == 1);
    std::fill(buffer.begin(), buffer.end(), 0xCC);
    Require(sceAudioInInput(hq, buffer.data()) == 128);
    for (std::size_t i = 0; i < 128 * 4; ++i) Require(buffer[i] == 0);
    Require(buffer[128 * 4] == 0xCC);
    std::fill(buffer.begin(), buffer.end(), 0xCC);
    Require(sceAudioInInput(async, buffer.data()) == 128);
    for (std::size_t i = 0; i < 128 * 4; ++i) Require(buffer[i] == 0);
    Require(buffer[128 * 4] == 0xCC);
    Require(sceAudioInInput(async, nullptr) == 0);
    for (int port = 3; port < 8; ++port) Require(sceAudioInOpen(user, 1, 0, 128, 48000, 1) > 0);
    Require(sceAudioInOpen(user, 1, 0, 128, 48000, 1) == portFull);
    Require(sceAudioInHqOpen(user, 1, 0, 128, 48000, 2) == portFull);
    Require(sceAudioInAsyncOpen(user, 1, 0, 128, 48000, 1) == portFull);
    Require(sceAudioInClose(hq) == 0);
    Require(sceAudioInClose(hq) == invalidState);
    Require(sceAudioInGetSilentState(hq) == invalidState);
    Require(sceAudioInAsyncOpen(user, 0, 0, 128, 48000, 2) == hq);
    Require(sceAudioInClose(async) == 0);
    Require(sceAudioInClose(async) == invalidState);
    Require(sceAudioInGetSilentState(async) == invalidState);
    Require(sceAudioInInput(async, buffer.data()) == invalidState);
    Require(sceAudioInHqOpen(user, 1, 0, 128, 48000, 2) == async);
    Require(sceAudioInClose(handle) == 0);
    Require(sceAudioInClose(handle) == invalidState);
    Require(sceAudioInGetSilentState(handle) == invalidState);
    Require(sceAudioInInput(handle, buffer.data()) == invalidState);
    Require(sceAudioInOpen(user, 1, 0, 128, 48000, 0x11) == handle);
}

void TestOpenWithinLateFailedOpen() {
    using namespace std::chrono_literals;
    auto release = std::make_shared<std::promise<void>>();
    auto settledSignal = std::make_shared<std::promise<void>>();
    auto settledFuture = settledSignal->get_future();
    auto stalled = std::make_shared<std::atomic<bool>>(false);
    auto abandons = std::make_shared<std::atomic<int>>(0);
    auto settlements = std::make_shared<std::atomic<int>>(0);
    auto closes = std::make_shared<std::atomic<int>>(0);
    const auto result = audioin::detail::openWithin(50ms,
        [gate = release->get_future().share()] {
            gate.wait();
            return std::uint32_t{0};
        },
        [closes](std::uint32_t) { closes->fetch_add(1); },
        [stalled, abandons] {
            stalled->store(true);
            abandons->fetch_add(1);
        },
        [stalled, settlements, settledSignal] {
            stalled->store(false);
            settlements->fetch_add(1);
            settledSignal->set_value();
        });
    Require(result.device == 0 && result.timedOut);
    Require(abandons->load() == 1 && settlements->load() == 0 && stalled->load());
    release->set_value();
    Require(settledFuture.wait_for(5s) == std::future_status::ready);
    Require(settlements->load() == 1 && closes->load() == 0 && !stalled->load());
    const auto next = audioin::detail::openWithin(1000ms,
        [] { return std::uint32_t{5}; }, [](std::uint32_t) { std::abort(); });
    Require(next.device == 5 && !next.timedOut);
}

}

int main(int argc, char** argv) {
    Require(argc == 2);
    Require(sceAudioInInit() == 0);
    if (std::strcmp(argv[1], "capture") == 0) TestCapture();
    else if (std::strcmp(argv[1], "open-within") == 0) {
        TestOpenWithin();
        TestOpenWithinLateFailedOpen();
    }
    else if (std::strcmp(argv[1], "open-stall") == 0) TestOpenStall();
    else if (std::strcmp(argv[1], "selection") == 0) {
        TestConfiguredDeviceUnavailable();
        TestCaptureDeviceSelection();
    }
    else TestNoDevice();
}
