#include "prx/libSceAudioOut/include/AudioOut.hpp"
#include <algorithm>
#include <cstdlib>
#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <vector>
#include <prx/libc/include/General.hpp>

#include "SDL.h"
#include "SceTypes.hpp"
#include "prx/libc/include/PreciseWait.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libSceAudioOut/include/AudioOutSdl.hpp"
#include "prx/libSceAudioOut/include/HostGain.hpp"
#include "prx/libScePad/include/HostVolumeControl.hpp"
#include "prx/libSceAudioOut/include/HostPause.hpp"
#include "AudioOutShutdown.hpp"
#include "AudioOut2PadMix.hpp"
#include "prx/libScePad/include/PadState.hpp"
#include "prx/libScePad/include/PadRumbleIntensity.hpp"

#include "prx/libSceAudioOut/include/TrophyChime.hpp"

static constexpr int PORT_TYPE_MAIN = 0;
static constexpr int PORT_TYPE_BGM = 1;
static constexpr int PORT_TYPE_VOICE = 2;
static constexpr int PORT_TYPE_PERSONAL = 3;
static constexpr int PORT_TYPE_PADSPK = 4;
static constexpr int PORT_TYPE_EX = 6;
static constexpr int PORT_TYPE_SYS = 7;
static constexpr int PORT_TYPE_VIBRATION = 10;
static constexpr int PORT_TYPE_AUDIO3D = 126;
static constexpr int PORT_TYPE_AUX = 127;

static constexpr int PORTS_MAX = 32;
static constexpr int DEFAULT_VOLUME = 32768;
static constexpr int DEFAULT_PADSPK_MIX_LEVEL = 11626;
static constexpr std::uint32_t FORMAT_MASK = 0xFFu;
static constexpr std::uint64_t TARGET_LATENCY_US = 40000;
static constexpr std::uint64_t DRAIN_TIMEOUT_US = 200000;
static constexpr std::uint64_t DEFAULT_OUTPUT_CHECK_US = 1000000;
static constexpr std::uint64_t DRAIN_SLEEP_US = 1000;
static constexpr std::uint64_t DEVICE_RETRY_US = 2000000;
static constexpr std::uint64_t DEVICE_OPEN_WAIT_US = 100000;
static constexpr int MONITOR_TYPE_HDMI = 1;
static constexpr std::uint32_t HDMI_MONITOR_INFO_SIZE = 0x180;
static constexpr std::uint32_t EX_MONITOR_INFO_SIZE = 0x400;
static constexpr std::uint32_t EX_OPEN_MODE_MAX = 10;
static constexpr std::uint32_t EX_OPEN_MODES = 0x61F;
static constexpr std::uint32_t EX_CONFIGURE_MODE_DEFAULT = 0xFF;
static constexpr std::uint32_t EX_CONFIGURE_TARGET_DEFAULT = 0xFF;
static constexpr int ERROR_EX_INVALID_MODE = -2144993259;
static constexpr int ERROR_EX_INVALID_CONTROL = -2144960503;
static constexpr std::uint32_t SYS_OPEN_MODE_TRUEHD = 5;
static constexpr std::uint32_t SYS_CONFIGURE_TYPE_HDMI = 1;
static constexpr std::uint32_t SYS_CONFIGURE_TARGET_HDMI = 1;
static constexpr std::uint32_t SYS_PORT_SAMPLES = 1024;
static constexpr std::uint32_t SYS_PORT_FRAME_RATE = 192000;

enum class Format {
    Unknown,
    S16Mono,
    S16Stereo,
    S16_8Ch,
    F32Mono,
    F32Stereo,
    F32_8Ch,
    S16_8ChStd,
    F32_8ChStd,
};

static bool formatIsFloat(Format f) {
    return f == Format::F32Mono || f == Format::F32Stereo ||
           f == Format::F32_8Ch || f == Format::F32_8ChStd;
}

static bool formatIsStd(Format f) {
    return f == Format::S16_8ChStd || f == Format::F32_8ChStd;
}

static int channelsForFormat(Format f) {
    switch (f) {
        case Format::S16Mono:
        case Format::F32Mono:
            return 1;
        case Format::S16Stereo:
        case Format::F32Stereo:
            return 2;
        case Format::S16_8Ch:
        case Format::F32_8Ch:
        case Format::S16_8ChStd:
        case Format::F32_8ChStd:
            return 8;
        default:
            throw std::runtime_error("channelsForFormat: unknown format");
    }
}

static SDL_AudioFormat sdlFormat(Format f) {
    return formatIsFloat(f) ? AUDIO_F32SYS : AUDIO_S16SYS;
}

static std::uint32_t bytesPerSample(Format f) {
    return formatIsFloat(f) ? sizeof(float) : sizeof(std::int16_t);
}

static std::uint32_t checkedBufferSize(std::uint32_t frames, std::uint32_t channels, std::uint32_t bps) {
    const std::uint64_t size = static_cast<std::uint64_t>(frames) * channels * bps;
    if (size > static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max())) {
        throw std::runtime_error("checkedBufferSize: audio buffer size overflows");
    }
    return static_cast<std::uint32_t>(size);
}

struct Port {
    bool used = false;
    int type = 0;
    std::uint32_t samplesNum = 0;
    std::uint32_t freq = 0;
    Format format = Format::Unknown;
    int channels = 0;
    int volume[8] = {};
    int mixLevel = DEFAULT_VOLUME;
    std::uint64_t lastDataOutputTime = 0;
    std::uint64_t virtualQueueEnd = 0;
    std::uint64_t nextDeviceRetry = 0;
    std::uint64_t generation = 0;
    bool openingInitialDevice = false;
    bool opening = false;
    bool hasVirtualHaptics = false;
    AudioOut2PadLayout padLayout;
    SDL_AudioDeviceID device = 0;
    SDL_AudioSpec spec = {};
    std::string defaultOutput;
    std::uint64_t nextDefaultOutputCheck = 0;
    HostGainRamp hostGain;
    std::vector<std::uint8_t> prepareBuf;
    std::vector<float> vibrationBuf;
    std::vector<float> padFramesBuf;
};

struct PortState {
    std::mutex mutex;
    Port ports[PORTS_MAX];
    std::condition_variable deviceOpened;
};

static PortState& Ports() {
    static auto* state = new PortState();
    return *state;
}

static std::array<std::mutex, PORTS_MAX> g_outputMutexes;
static std::atomic<bool> g_sdlInitialized = false;
static std::uint64_t g_portGenerations = 0;

static bool traceEnabled() {
    static const bool enabled = std::getenv("APS5_TRACE_AUDIOOUT") != nullptr;
    return enabled;
}

std::uint64_t AudioOutTraceOccurrence(std::atomic<std::uint64_t>& occurrences) {
    if (!traceEnabled()) return 0;
    const auto occurrence = ++occurrences;
    return std::has_single_bit(occurrence) ? occurrence : 0;
}

static int portHandle(const Port& port) {
    return static_cast<int>(&port - Ports().ports) + 1;
}

static bool ensureSdlAudio() {
    if (g_sdlInitialized) {
        return true;
    }
    if (InitializeSdlAudio_nid_no_patch() < 0) {
        return false;
    }
    g_sdlInitialized = true;
    return true;
}

struct DeviceSettings {
    int type = 0;
    std::uint32_t freq = 0;
    Format format = Format::Unknown;
    int channels = 0;
    std::uint32_t samplesNum = 0;
};

static DeviceSettings deviceSettings(const Port& port) {
    return {port.type, port.freq, port.format, port.channels, port.samplesNum};
}

static SDL_AudioDeviceID openOutputDevice(const DeviceSettings& settings, SDL_AudioSpec& obtained, std::string& defaultOutput) {
    if (SdlAudioReportsNoOutputEndpoint(SDL_GetCurrentAudioDriver(), SDL_GetNumAudioDevices(0))) return 0;
    SDL_AudioSpec desired{};
    desired.freq = static_cast<int>(settings.freq);
    desired.format = sdlFormat(settings.format);
    desired.channels = static_cast<Uint8>(settings.channels);
    desired.samples = static_cast<Uint16>(settings.samplesNum);
    desired.callback = nullptr;
    const char* requested = std::getenv("ANYPS5_AUDIO_DEVICE");
    const auto name = SdlSelectedOutputDeviceName(requested);
    const SDL_AudioDeviceID device = SDL_OpenAudioDevice(name.empty() ? nullptr : name.c_str(), 0, &desired, &obtained, 0);
    if (device != 0) SDL_PauseAudioDevice(device, 0);
    defaultOutput = device != 0 && !(requested != nullptr && name == requested) ? name : std::string();
    return device;
}

static SDL_AudioDeviceID openVibrationDevice(const DeviceSettings& settings, SDL_AudioSpec& obtained, AudioOut2PadLayout& padLayout) {
    const int count = SDL_GetNumAudioDevices(0);
    if (count < 0) throw std::runtime_error(std::string("AudioOut: could not enumerate controller sound cards: ") + SDL_GetError());
    std::string lastOpenError;
    for (int index = 0; index < count; ++index) {
        const char* name = SDL_GetAudioDeviceName(index, 0);
        if (!AudioOut2IsPadAudioDevice(name)) continue;
        const std::string controllerName(name);
        SDL_AudioSpec native{};
        if (SDL_GetAudioDeviceSpec(index, 0, &native) == 0 && native.channels != 0 && native.channels != AUDIO_OUT2_PAD_CHANNELS) continue;
        const auto candidateLayout = AudioOut2PadLayoutForDriver(SDL_GetCurrentAudioDriver());
        SDL_AudioSpec desired{};
        desired.freq = static_cast<int>(settings.freq);
        desired.format = AUDIO_F32SYS;
        desired.channels = static_cast<Uint8>(candidateLayout.channels);
        desired.samples = static_cast<Uint16>(settings.samplesNum);
        const auto device = SDL_OpenAudioDevice(controllerName.c_str(), 0, &desired, &obtained, 0);
        if (device == 0) {
            lastOpenError = "AudioOut: could not open the controller sound card '" + controllerName + "': " + SDL_GetError();
            continue;
        }
        padLayout = candidateLayout;
        SDL_PauseAudioDevice(device, 0);
        return device;
    }
    if (!lastOpenError.empty()) throw std::runtime_error(lastOpenError);
    return 0;
}

static void closeHostDevice(SDL_AudioDeviceID device) {
    if (device != 0 && SDL_WasInit(SDL_INIT_AUDIO) != 0) {
        SDL_ClearQueuedAudio(device);
        SDL_CloseAudioDevice(device);
    }
}

static bool defaultOutputChanged(Port& port, std::unique_lock<std::mutex>& lock) {
    if (port.defaultOutput.empty()) return false;
    const auto now = sceKernelGetProcessTime();
    if (now < port.nextDefaultOutputCheck) return false;
    port.nextDefaultOutputCheck = now + DEFAULT_OUTPUT_CHECK_US;
    lock.unlock();
    const auto current = SdlDefaultOutputDeviceName();
    lock.lock();
    return !current.empty() && current != port.defaultOutput;
}

static void replaceDeviceInBackground(std::size_t index, std::uint64_t generation, DeviceSettings settings, SDL_AudioDeviceID stopped) {
    closeHostDevice(stopped);
    SDL_AudioSpec obtained{};
    std::string defaultOutput;
    AudioOut2PadLayout padLayout{};
    SDL_AudioDeviceID device = 0;
    std::string failure;
    if (settings.type == PORT_TYPE_VIBRATION) {
        try {
            device = openVibrationDevice(settings, obtained, padLayout);
        } catch (const std::runtime_error& error) {
            failure = error.what();
        }
    } else {
        device = openOutputDevice(settings, obtained, defaultOutput);
    }
    bool installed = false;
    {
        std::lock_guard<std::mutex> lock(Ports().mutex);
        Port& port = Ports().ports[index];
        if (port.used && port.generation == generation) {
            port.opening = false;
            port.device = device;
            port.spec = device != 0 ? obtained : SDL_AudioSpec{};
            port.padLayout = padLayout;
            port.nextDeviceRetry = device == 0 ? sceKernelGetProcessTime() + DEVICE_RETRY_US : 0;
            port.defaultOutput = std::move(defaultOutput);
            port.nextDefaultOutputCheck = sceKernelGetProcessTime() + DEFAULT_OUTPUT_CHECK_US;
            installed = true;
            static std::atomic<std::uint64_t> failures{0};
            if (const auto occurrence = device == 0 ? AudioOutTraceOccurrence(failures) : 0)
                std::fprintf(stderr, "[audioout] port %zu: the host device did not reopen (%s); using virtual output until the retry in %llu ms (failure %llu)\n", index + 1, failure.empty() ? SDL_GetError() : failure.c_str(), static_cast<unsigned long long>(DEVICE_RETRY_US / 1000), static_cast<unsigned long long>(occurrence));
        }
    }
    Ports().deviceOpened.notify_all();
    if (!installed) closeHostDevice(device);
}

static void reopenStoppedDevice(Port& port, std::unique_lock<std::mutex>& lock, std::chrono::steady_clock::time_point& deadline) {
    if (port.opening) return;
    SDL_AudioDeviceID stopped = 0;
    if (port.device == 0) {
        if (port.nextDeviceRetry == 0 || sceKernelGetProcessTime() < port.nextDeviceRetry) return;
    } else {
        if (SDL_GetAudioDeviceStatus(port.device) != SDL_AUDIO_STOPPED && !defaultOutputChanged(port, lock)) return;
        stopped = port.device;
        port.device = 0;
        port.spec = {};
        port.defaultOutput.clear();
    }
    if (!ensureSdlAudio()) {
        port.nextDeviceRetry = sceKernelGetProcessTime() + DEVICE_RETRY_US;
        closeHostDevice(stopped);
        static std::atomic<std::uint64_t> failures{0};
        if (const auto occurrence = AudioOutTraceOccurrence(failures))
            std::fprintf(stderr, "[audioout] port %d: SDL audio is unavailable (%s); output is paced and discarded until the retry in %llu ms (failure %llu)\n", portHandle(port), SDL_GetError(), static_cast<unsigned long long>(DEVICE_RETRY_US / 1000), static_cast<unsigned long long>(occurrence));
        return;
    }
    port.opening = true;
    const auto index = static_cast<std::size_t>(&port - Ports().ports);
    const std::uint64_t generation = port.generation;
    try {
        std::thread(replaceDeviceInBackground, index, generation, deviceSettings(port), stopped).detach();
    } catch (const std::system_error&) {
        port.opening = false;
        port.nextDeviceRetry = sceKernelGetProcessTime() + DEVICE_RETRY_US;
        closeHostDevice(stopped);
        return;
    }
    if (deadline == std::chrono::steady_clock::time_point{}) {
        deadline = std::chrono::steady_clock::now() + std::chrono::microseconds(DEVICE_OPEN_WAIT_US);
    }
    Ports().deviceOpened.wait_until(lock, deadline, [&] { return !port.opening || port.generation != generation; });
}

static constexpr std::uint32_t STD_8CH_MAP[8] = {0, 1, 2, 3, 6, 7, 4, 5};

static const void* prepareBuffer(const Port& port, const void* data, std::vector<std::uint8_t>& buf) {
    const auto frames = port.samplesNum;
    const auto ch = static_cast<std::uint32_t>(port.channels);
    const auto bps = bytesPerSample(port.format);
    const auto size = checkedBufferSize(frames, ch, bps);

    bool volumeChanged = port.mixLevel != DEFAULT_VOLUME;
    for (std::uint32_t i = 0; i < ch; i++) {
        if (port.volume[i] != DEFAULT_VOLUME) {
            volumeChanged = true;
            break;
        }
    }

    if (!volumeChanged && !formatIsStd(port.format)) {
        return data;
    }

    buf.resize(size);
    const bool isStd = formatIsStd(port.format) && ch == 8;

    if (formatIsFloat(port.format)) {
        auto* dst = reinterpret_cast<float*>(buf.data());
        const auto* src = static_cast<const float*>(data);
        const float mixLevel = static_cast<float>(port.mixLevel) / static_cast<float>(DEFAULT_VOLUME);
        float volScale[8]{};
        for (std::uint32_t c = 0; c < ch; c++) {
            volScale[c] = (static_cast<float>(port.volume[c]) / static_cast<float>(DEFAULT_VOLUME)) * mixLevel;
        }
        if (isStd) {
            for (std::uint32_t fr = 0; fr < frames; fr++) {
                const float* srcFrame = src + static_cast<std::size_t>(fr) * 8;
                float* dstFrame = dst + static_cast<std::size_t>(fr) * 8;
                for (std::uint32_t c = 0; c < 8; c++) {
                    dstFrame[c] = srcFrame[STD_8CH_MAP[c]] * volScale[c];
                }
            }
        } else {
            for (std::uint32_t fr = 0; fr < frames; fr++) {
                const float* srcFrame = src + static_cast<std::size_t>(fr) * ch;
                float* dstFrame = dst + static_cast<std::size_t>(fr) * ch;
                for (std::uint32_t c = 0; c < ch; c++) {
                    dstFrame[c] = srcFrame[c] * volScale[c];
                }
            }
        }
    } else {
        auto* dst = reinterpret_cast<std::int16_t*>(buf.data());
        const auto* src = static_cast<const std::int16_t*>(data);
        const std::int64_t denom = static_cast<std::int64_t>(DEFAULT_VOLUME) * DEFAULT_VOLUME;
        std::int64_t volMix[8]{};
        for (std::uint32_t c = 0; c < ch; c++) {
            volMix[c] = static_cast<std::int64_t>(port.volume[c]) * port.mixLevel;
        }
        constexpr auto s16Min = static_cast<std::int64_t>(std::numeric_limits<std::int16_t>::min());
        constexpr auto s16Max = static_cast<std::int64_t>(std::numeric_limits<std::int16_t>::max());
        if (isStd) {
            for (std::uint32_t fr = 0; fr < frames; fr++) {
                const auto* srcFrame = src + static_cast<std::size_t>(fr) * 8;
                auto* dstFrame = dst + static_cast<std::size_t>(fr) * 8;
                for (std::uint32_t c = 0; c < 8; c++) {
                    const std::int64_t s = static_cast<std::int64_t>(srcFrame[STD_8CH_MAP[c]]) * volMix[c] / denom;
                    dstFrame[c] = static_cast<std::int16_t>(std::clamp(s, s16Min, s16Max));
                }
            }
        } else {
            for (std::uint32_t fr = 0; fr < frames; fr++) {
                const auto* srcFrame = src + static_cast<std::size_t>(fr) * ch;
                auto* dstFrame = dst + static_cast<std::size_t>(fr) * ch;
                for (std::uint32_t c = 0; c < ch; c++) {
                    const std::int64_t s = static_cast<std::int64_t>(srcFrame[c]) * volMix[c] / denom;
                    dstFrame[c] = static_cast<std::int16_t>(std::clamp(s, s16Min, s16Max));
                }
            }
        }
    }
    return buf.data();
}

template <typename TValue>
struct BorrowedScratch {
    Port& port;
    std::vector<TValue>& slot;
    std::unique_lock<std::mutex>& lock;
    std::vector<TValue> buf;

    BorrowedScratch(Port& port, std::vector<TValue>& slot, std::unique_lock<std::mutex>& lock)
        : port(port), slot(slot), lock(lock), buf(std::move(slot)) {}

    ~BorrowedScratch() {
        if (lock.owns_lock() && port.used && slot.capacity() < buf.capacity()) {
            slot = std::move(buf);
        }
    }
};

static const float* prepareVibration(const Port& port, const void* data, std::vector<std::uint8_t>& prepareBuf, std::vector<float>& vibrationBuf) {
    checkedBufferSize(port.samplesNum, AUDIO_OUT2_PAD_CHANNELS, sizeof(float));
    const auto* samples = prepareBuffer(port, data, prepareBuf);
    const std::size_t padCount = static_cast<std::size_t>(port.samplesNum) * AUDIO_OUT2_PAD_CHANNELS;
    vibrationBuf.resize(padCount);
    std::fill(vibrationBuf.begin(), vibrationBuf.end(), 0.0f);
    float* padData = vibrationBuf.data();
    constexpr float unity[2] = {1.0f, 1.0f};
    if (formatIsFloat(port.format)) {
        const auto* src = static_cast<const float*>(samples);
        for (std::uint32_t frame = 0; frame < port.samplesNum; ++frame) {
            float input[2]{};
            for (int channel = 0; channel < port.channels; ++channel) {
                input[channel] = src[static_cast<std::size_t>(frame) * port.channels + channel];
            }
            AudioOut2AccumulatePadFrame(AudioOut2Route::PadVibration, input, port.channels, unity, padData + static_cast<std::size_t>(frame) * AUDIO_OUT2_PAD_CHANNELS);
        }
    } else {
        const auto* src = static_cast<const std::int16_t*>(samples);
        for (std::uint32_t frame = 0; frame < port.samplesNum; ++frame) {
            float input[2]{};
            for (int channel = 0; channel < port.channels; ++channel) {
                input[channel] = src[static_cast<std::size_t>(frame) * port.channels + channel] * (1.0f / 32768.0f);
            }
            AudioOut2AccumulatePadFrame(AudioOut2Route::PadVibration, input, port.channels, unity, padData + static_cast<std::size_t>(frame) * AUDIO_OUT2_PAD_CHANNELS);
        }
    }
    AudioOut2FinishPadMix(padData, port.samplesNum);
    return padData;
}

static void sleepUs(std::unique_lock<std::mutex>& lock, std::uint64_t us) {
    lock.unlock();
    PreciseSleepUs(us);
    lock.lock();
}

static void clearStalledQueue(const Port& port) {
    static std::atomic<std::uint64_t> stalls{0};
    if (const auto occurrence = AudioOutTraceOccurrence(stalls))
        std::fprintf(stderr, "[audioout] port %d: device %u did not drain in %llu ms; discarded %u queued bytes (stall %llu)\n", portHandle(port), static_cast<unsigned>(port.device), static_cast<unsigned long long>(DRAIN_TIMEOUT_US / 1000), static_cast<unsigned>(SDL_GetQueuedAudioSize(port.device)), static_cast<unsigned long long>(occurrence));
    SDL_ClearQueuedAudio(port.device);
}

static void queueAudio(Port& port, const void* data, std::unique_lock<std::mutex>& lock) {
    if (port.hasVirtualHaptics) {
        PadClearLegacyAudioHaptics_nid_postfix(portHandle(port));
        port.hasVirtualHaptics = false;
    }
    if (data == nullptr) {
        auto lastProgress = sceKernelGetProcessTime();
        auto leastQueued = SDL_GetQueuedAudioSize(port.device);
        while (leastQueued > 0) {
            sleepUs(lock, DRAIN_SLEEP_US);
            const auto queued = SDL_GetQueuedAudioSize(port.device);
            const auto now = sceKernelGetProcessTime();
            if (queued < leastQueued) {
                leastQueued = queued;
                lastProgress = now;
            } else if (now - lastProgress > DRAIN_TIMEOUT_US) {
                clearStalledQueue(port);
                break;
            }
        }
        return;
    }

    BorrowedScratch<std::uint8_t> prepareScratch(port, port.prepareBuf, lock);
    BorrowedScratch<float> vibrationScratch(port, port.vibrationBuf, lock);
    BorrowedScratch<float> padFramesScratch(port, port.padFramesBuf, lock);
    const void* queueData = nullptr;
    std::uint32_t queueSize = 0;
    if (port.type == PORT_TYPE_VIBRATION) {
        queueSize = checkedBufferSize(port.samplesNum, port.padLayout.channels, sizeof(float));
        const float* pad = prepareVibration(port, data, prepareScratch.buf, vibrationScratch.buf);
        padFramesScratch.buf.resize(static_cast<std::size_t>(port.samplesNum) * port.padLayout.channels);
        AudioOut2WritePadFrames(pad, port.padLayout, padFramesScratch.buf.data(), port.samplesNum, Pad::RumblePercent());
        queueData = padFramesScratch.buf.data();
    } else {
        queueData = prepareBuffer(port, data, prepareScratch.buf);
        if (port.type == PORT_TYPE_MAIN && trophyChime.Active()) {
            auto& buffer = prepareScratch.buf;
            if (queueData != buffer.data()) {
                buffer.resize(checkedBufferSize(port.samplesNum, port.channels, bytesPerSample(port.format)));
                std::memcpy(buffer.data(), queueData, buffer.size());
                queueData = buffer.data();
            }
            if (formatIsFloat(port.format)) trophyChime.Mix(&port, reinterpret_cast<float*>(buffer.data()), port.freq, port.samplesNum, port.channels);
            else trophyChime.Mix(&port, reinterpret_cast<std::int16_t*>(buffer.data()), port.freq, port.samplesNum, port.channels);
        }
        queueData = HostGainFilter(port.hostGain, HostVolumeGain_nid_no_patch(), queueData, formatIsFloat(port.format), port.samplesNum, static_cast<unsigned>(port.channels), prepareScratch.buf);
        queueSize = checkedBufferSize(port.samplesNum, static_cast<std::uint32_t>(port.channels), bytesPerSample(port.format));
    }

    const std::uint64_t bufferUs = port.freq != 0
        ? (1000000ULL * port.samplesNum) / port.freq
        : 0;
    const std::uint32_t buffers = bufferUs != 0
        ? static_cast<std::uint32_t>((TARGET_LATENCY_US + bufferUs - 1) / bufferUs)
        : 2u;
    const std::uint32_t minQueued = queueSize * std::clamp(buffers, 2u, 16u);
    const std::uint64_t waitStart = sceKernelGetProcessTime();

    while (SDL_GetQueuedAudioSize(port.device) > minQueued) {
        if (sceKernelGetProcessTime() - waitStart > DRAIN_TIMEOUT_US) {
            clearStalledQueue(port);
            break;
        }
        sleepUs(lock, DRAIN_SLEEP_US);
    }

    std::vector<std::uint8_t> silence;
    if (port.type != PORT_TYPE_VIBRATION) queueData = AudioOutSilenceWhilePaused(queueData, queueSize, silence);
    if (SDL_QueueAudio(port.device, queueData, queueSize) < 0) {
        throw std::runtime_error(std::string("SDL_QueueAudio: ") + SDL_GetError());
    }
    // APS5_LOG_OUT("device=%u type=%d bytes=%u queued=%u", port.device, port.type, queueSize, SDL_GetQueuedAudioSize(port.device));
}

static void paceVirtualPort(Port& port, bool hasData, std::unique_lock<std::mutex>& lock) {
    const std::uint64_t now = sceKernelGetProcessTime();
    const auto queued = static_cast<std::int64_t>(port.virtualQueueEnd - now);
    if (queued <= 0) port.virtualQueueEnd = now;
    if (!hasData) {
        if (queued > 0) sleepUs(lock, static_cast<std::uint64_t>(queued));
        return;
    }
    if (queued > static_cast<std::int64_t>(TARGET_LATENCY_US)) sleepUs(lock, static_cast<std::uint64_t>(queued) - TARGET_LATENCY_US);
    port.virtualQueueEnd += (1000000ULL * port.samplesNum) / port.freq;
}

static void outputVirtualPort(Port& port, const void* data, std::unique_lock<std::mutex>& lock) {
    if (data != nullptr) {
        checkedBufferSize(port.samplesNum, static_cast<std::uint32_t>(port.channels), bytesPerSample(port.format));
    }
    BorrowedScratch<std::uint8_t> prepareScratch(port, port.prepareBuf, lock);
    BorrowedScratch<float> vibrationScratch(port, port.vibrationBuf, lock);
    bool hasPad = false;
    if (port.type == PORT_TYPE_VIBRATION && data != nullptr) {
        prepareVibration(port, data, prepareScratch.buf, vibrationScratch.buf);
        hasPad = !vibrationScratch.buf.empty();
    }
    paceVirtualPort(port, data != nullptr, lock);
    const auto source = portHandle(port);
    if (port.type == PORT_TYPE_VIBRATION && data == nullptr) {
        PadClearLegacyAudioHaptics_nid_postfix(source);
        port.hasVirtualHaptics = false;
    }
    const float* pad = hasPad ? vibrationScratch.buf.data() : nullptr;
    if (pad != nullptr && PadHapticStreamOpen_nid_postfix()) {
        PadSubmitHapticFrames_nid_postfix(pad + AUDIO_OUT2_PAD_VIBRATION_LEFT, pad + AUDIO_OUT2_PAD_VIBRATION_RIGHT, AUDIO_OUT2_PAD_CHANNELS, port.samplesNum, port.freq);
    } else if (pad != nullptr) {
        port.hasVirtualHaptics = true;
        constexpr std::uint32_t grainFrames = 256;
        const auto begin = port.virtualQueueEnd - (1000000ULL * port.samplesNum) / port.freq;
        for (std::uint32_t frame = 0; frame < port.samplesNum;) {
            const auto count = std::min(grainFrames, port.samplesNum - frame);
            const auto start = begin + (1000000ULL * frame) / port.freq;
            const auto end = begin + (1000000ULL * (frame + count)) / port.freq;
            const auto rumble = AudioOut2RumbleFromPadFrames(pad + static_cast<std::size_t>(frame) * AUDIO_OUT2_PAD_CHANNELS, count);
            PadQueueLegacyAudioHaptics_nid_postfix(source, start, end, rumble[0], rumble[1]);
            frame += count;
        }
    }
}

static bool portTypeValid(int type) {
    return (type >= PORT_TYPE_MAIN && type <= PORT_TYPE_PADSPK) ||
           type == PORT_TYPE_VIBRATION ||
           type == PORT_TYPE_AUDIO3D ||
           type == PORT_TYPE_AUX;
}

static Port* getPort(int handle) {
    if (handle <= 0 || handle > PORTS_MAX) return nullptr;
    Port& port = Ports().ports[handle - 1];
    return port.used && !port.openingInitialDevice ? &port : nullptr;
}

static bool g_closedMainHandles[PORTS_MAX];

static int missingPortError(int handle) {
    return handle > 0 && handle <= PORTS_MAX && g_closedMainHandles[handle - 1] ? -2144993279 : -2144993277;
}

static void openPortDevice(int index, std::unique_lock<std::mutex>& lock) {
    Port& port = Ports().ports[index];
    const bool vibration = port.type == PORT_TYPE_VIBRATION;
    if (!vibration && !ensureSdlAudio()) {
        port.nextDeviceRetry = sceKernelGetProcessTime() + DEVICE_RETRY_US;
        return;
    }
    const std::uint64_t generation = port.generation;
    Port request = port;
    port.openingInitialDevice = true;
    lock.unlock();
    SDL_AudioDeviceID device = 0;
    try {
        if (vibration) {
            try {
                if (!ensureSdlAudio()) throw std::runtime_error(std::string("AudioOut: could not initialize controller audio: ") + SDL_GetError());
                device = openVibrationDevice(deviceSettings(request), request.spec, request.padLayout);
            } catch (const std::runtime_error& error) {
                std::fprintf(stderr, "[audioout] port %d: %s; vibration uses virtual output until the retry in %llu ms\n", index + 1, error.what(), static_cast<unsigned long long>(DEVICE_RETRY_US / 1000));
            }
        } else {
            device = openOutputDevice(deviceSettings(request), request.spec, request.defaultOutput);
        }
    } catch (...) {
        lock.lock();
        if (port.used && port.generation == generation) port = Port{};
        Ports().deviceOpened.notify_all();
        throw;
    }
    lock.lock();
    if (!port.used || port.generation != generation) {
        lock.unlock();
        closeHostDevice(device);
        lock.lock();
        return;
    }
    port.openingInitialDevice = false;
    port.device = device;
    port.spec = device != 0 ? request.spec : SDL_AudioSpec{};
    if (vibration) port.padLayout = request.padLayout;
    if (device == 0) port.nextDeviceRetry = sceKernelGetProcessTime() + DEVICE_RETRY_US;
    else if (!vibration) {
        port.defaultOutput = std::move(request.defaultOutput);
        port.nextDefaultOutputCheck = sceKernelGetProcessTime() + DEFAULT_OUTPUT_CHECK_US;
    }
    Ports().deviceOpened.notify_all();
}

static int allocatePort(int type, std::uint32_t len, std::uint32_t freq, Format format, std::uint64_t* generation = nullptr) {
    std::unique_lock<std::mutex> lock(Ports().mutex);
    for (int i = 0; i < PORTS_MAX; i++) {
        if (!Ports().ports[i].used) {
            Port& port = Ports().ports[i];
            port.used = true;
            g_closedMainHandles[i] = false;
            port.generation = ++g_portGenerations;
            if (generation != nullptr) *generation = port.generation;
            port.type = type;
            port.samplesNum = len;
            port.freq = freq;
            port.format = format;
            port.channels = channelsForFormat(format);
            port.lastDataOutputTime = 0;
            port.hostGain = HostGainRamp(freq / 100, HostVolumeGain_nid_no_patch());
            port.virtualQueueEnd = sceKernelGetProcessTime();
            port.mixLevel = type == PORT_TYPE_PADSPK ? DEFAULT_PADSPK_MIX_LEVEL : DEFAULT_VOLUME;
            for (int c = 0; c < port.channels; c++) {
                port.volume[c] = DEFAULT_VOLUME;
            }
            if (type != PORT_TYPE_EX && type != PORT_TYPE_SYS) openPortDevice(i, lock);
            if (traceEnabled()) std::fprintf(stderr, "[audioout] port %d: type %d, %u samples at %u Hz, format %d, device %u\n", i + 1, type, len, freq, static_cast<int>(format), static_cast<unsigned>(port.device));
            return i + 1;
        }
    }
    return -2144993275;
}

static std::atomic<bool> g_audioOut2Initialized{false};
static std::atomic<bool> g_audioOutInitialized{false};
static constexpr int SCE_AUDIO_OUT2_ERROR_ALREADY_INITIALIZED = static_cast<int>(0x80268004);
static constexpr int SCE_AUDIO_OUT_ERROR_ALREADY_INITIALIZED = static_cast<int>(0x8026000e);
static constexpr int SCE_AUDIO_OUT_ERROR_INVALID_FORMAT = static_cast<int>(0x80260007);

bool AudioOut2IsInitialized_nid_no_patch() {
    return g_audioOut2Initialized.load();
}

void AudioOut2MarkInitialized_nid_no_patch() {
    g_audioOut2Initialized.store(true);
}

bool AudioOut2TryInitialize_nid_no_patch() {
    return !g_audioOut2Initialized.exchange(true);
}

extern "C" {

int APS5_VABI sceAudioOut2Initialize(void) {
    return g_audioOut2Initialized.exchange(true) ? SCE_AUDIO_OUT2_ERROR_ALREADY_INITIALIZED : 0;
}

int APS5_VABI sceAudioOutInit() {
    if (g_audioOutInitialized.exchange(true)) return SCE_AUDIO_OUT_ERROR_ALREADY_INITIALIZED;
    AudioOut2MarkInitialized_nid_no_patch();
    return 0;
}

int AudioOutOpen_nid_no_patch(int type, std::uint32_t len, std::uint32_t freq, std::uint32_t param, std::uint64_t* generation, bool rejectHighFormat) {
    if (!portTypeValid(type)) {
        return -2144993270;
    }
    if (len == 0) {
        return -2144993274;
    }
    if (freq == 0) {
        return -2144993272;
    }
    if (rejectHighFormat && type == PORT_TYPE_MAIN && (param & ~0x700F0000u) > 7u) {
        return SCE_AUDIO_OUT_ERROR_INVALID_FORMAT;
    }

    Format format = Format::Unknown;
    switch (param & FORMAT_MASK) {
        case 0: format = Format::S16Mono; break;
        case 1: format = Format::S16Stereo; break;
        case 2: format = Format::S16_8Ch; break;
        case 3: format = Format::F32Mono; break;
        case 4: format = Format::F32Stereo; break;
        case 5: format = Format::F32_8Ch; break;
        case 6: format = Format::S16_8ChStd; break;
        case 7: format = Format::F32_8ChStd; break;
        default:
            return SCE_AUDIO_OUT_ERROR_INVALID_FORMAT;
    }

    if (type == PORT_TYPE_VIBRATION && channelsForFormat(format) > 2) throw std::runtime_error("sceAudioOutOpen: vibration layouts above stereo are not implemented");
    return allocatePort(type, len, freq, format, generation);
}

int APS5_VABI sceAudioOutOpen(int, int type, int, std::uint32_t len, std::uint32_t freq, std::uint32_t param) {
    return AudioOutOpen_nid_no_patch(type, len, freq, param, nullptr, true);
}

int AudioOutClose_nid_no_patch(int handle, std::uint64_t generation) {
    if (handle <= 0 || handle > PORTS_MAX) return -2144993277;
    std::lock_guard<std::mutex> outputLock(g_outputMutexes[handle - 1]);
    SDL_AudioDeviceID device = 0;
    {
        std::lock_guard<std::mutex> lock(Ports().mutex);
        Port& port = Ports().ports[handle - 1];
        if (!port.used || (generation != 0 && port.generation != generation)) return -2144993277;
        const bool wasMain = port.type == PORT_TYPE_MAIN;
        device = port.device;
        if (port.type == PORT_TYPE_VIBRATION) PadClearLegacyAudioHaptics_nid_postfix(handle);
        port = Port{};
        g_closedMainHandles[handle - 1] = wasMain;
    }
    closeHostDevice(device);
    return 0;
}

int APS5_VABI sceAudioOutClose(int handle) {
    return AudioOutClose_nid_no_patch(handle, 0);
}

int AudioOutOutput_nid_no_patch(int handle, std::uint64_t generation, const void* ptr, std::size_t bytes) try {
    const AudioOutCall call;
    if (handle <= 0 || handle > PORTS_MAX) return -2144993277;
    std::lock_guard<std::mutex> outputLock(g_outputMutexes[handle - 1]);
    std::unique_lock<std::mutex> lock(Ports().mutex);
    Port* port = getPort(handle);
    if (port == nullptr || (generation != 0 && port->generation != generation)) return -2144993277;
    if (generation != 0 && ptr != nullptr &&
        bytes != checkedBufferSize(port->samplesNum, static_cast<std::uint32_t>(port->channels), bytesPerSample(port->format))) {
        return -2144993276;
    }

    std::chrono::steady_clock::time_point reopenDeadline{};
    reopenStoppedDevice(*port, lock, reopenDeadline);
    if (port->device == 0) {
        outputVirtualPort(*port, ptr, lock);
    } else {
        queueAudio(*port, ptr, lock);
    }
    if (ptr != nullptr) port->lastDataOutputTime = sceKernelGetProcessTime();
    return static_cast<int>(port->samplesNum);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceAudioOutOutput(int handle, const void* ptr) {
    return AudioOutOutput_nid_no_patch(handle, 0, ptr, 0);
}

int APS5_VABI sceAudioOutOutputs(AudioOutOutputParam* param, std::uint32_t num) try {
    const AudioOutCall call;
    if (param == nullptr || num == 0 || num > 256) {
        return -2144993276;
    }
    const int savedErrno = errno;
    std::vector<AudioOutOutputParam> localParams(num);
    if (!GuestCopyIn_nid_no_patch(localParams.data(), param, num * sizeof(AudioOutOutputParam))) {
        errno = savedErrno;
        return -2144993276;
    }
    errno = savedErrno;

    std::array<bool, PORTS_MAX> selected{};
    for (std::uint32_t i = 0; i < num; ++i) {
        if (localParams[i].handle <= 0 || localParams[i].handle > PORTS_MAX) return -2144993277;
        selected[localParams[i].handle - 1] = true;
    }
    std::array<std::unique_lock<std::mutex>, PORTS_MAX> outputLocks;
    for (int index = 0; index < PORTS_MAX; ++index) {
        if (selected[index]) outputLocks[index] = std::unique_lock<std::mutex>(g_outputMutexes[index]);
    }
    std::unique_lock<std::mutex> lock(Ports().mutex);

    for (std::uint32_t i = 0; i < num; i++) {
        if (getPort(localParams[i].handle) == nullptr) {
            return -2144993277;
        }
    }

    Port& first = *getPort(localParams[0].handle);
    std::chrono::steady_clock::time_point reopenDeadline{};
    for (std::uint32_t i = 0; i < num; i++) {
        Port& port = *getPort(localParams[i].handle);
        reopenStoppedDevice(port, lock, reopenDeadline);
        if (port.device == 0) {
            outputVirtualPort(port, localParams[i].ptr, lock);
        } else {
            queueAudio(port, localParams[i].ptr, lock);
        }
    }

    const std::uint64_t done = sceKernelGetProcessTime();
    for (std::uint32_t i = 0; i < num; i++) {
        if (localParams[i].ptr != nullptr) getPort(localParams[i].handle)->lastDataOutputTime = done;
    }

    return static_cast<int>(first.samplesNum);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceAudioOutSetVolume(int handle, std::uint32_t flag, int* vol) {
    if (vol == nullptr) {
        return -2144993276;
    }
    std::lock_guard<std::mutex> lock(Ports().mutex);
    Port* port = getPort(handle);
    if (port == nullptr) {
        return missingPortError(handle);
    }
    if ((flag & 0xffu) == 0) {
        return -2144993261;
    }
    const bool isStd = formatIsStd(port->format);
    std::array<int, 8> updatedVolumes{};
    std::array<bool, 8> hasUpdated{};
    for (int i = 0; i < port->channels; i++) {
        const std::uint32_t srcIdx = isStd ? STD_8CH_MAP[i] : static_cast<std::uint32_t>(i);
        if ((flag >> srcIdx & 1u) == 0) {
            continue;
        }
        int value = 0;
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&value, vol + srcIdx, sizeof(value));
        errno = savedErrno;
        if (!copied) {
            return -2144993276;
        }
        if (port->type == PORT_TYPE_MAIN && (value < 0 || value > 32768)) {
            return -2144993271;
        }
        updatedVolumes[i] = value;
        hasUpdated[i] = true;
    }
    for (int i = 0; i < port->channels; i++) {
        if (hasUpdated[i]) {
            port->volume[i] = updatedVolumes[i];
        }
    }
    return 0;
}

int APS5_VABI sceAudioOutGetLastOutputTime(int handle, std::uint64_t* outputTime) {
    if (outputTime == nullptr) {
        return -2144993276;
    }
    std::lock_guard<std::mutex> lock(Ports().mutex);
    Port* port = getPort(handle);
    if (port == nullptr) {
        return missingPortError(handle);
    }
    const std::uint64_t time = port->lastDataOutputTime;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(outputTime, &time, sizeof(time));
    errno = savedErrno;
    if (!copied) {
        return -2144993276;
    }
    return 0;
}

int APS5_VABI sceAudioOutGetPortState(int handle, AudioOutPortState* state) {
    if (state == nullptr) {
        return -2144993276;
    }
    std::lock_guard<std::mutex> lock(Ports().mutex);
    Port* port = getPort(handle);
    if (port == nullptr) {
        return missingPortError(handle);
    }
    AudioOutPortState localState{};
    localState.rerouteCounter = 0;
    localState.volume = 127;
    localState.flag = 0;
    localState.activeState = 0;
    localState.reserved[0] = 0;
    switch (port->type) {
        case PORT_TYPE_MAIN:
        case PORT_TYPE_BGM:
        case PORT_TYPE_AUDIO3D:
            localState.output = 1;
            localState.channel = static_cast<std::uint8_t>(port->channels > 2 ? 2 : port->channels);
            break;
        case PORT_TYPE_VOICE:
        case PORT_TYPE_PERSONAL:
            localState.output = 0x40;
            localState.channel = 1;
            break;
        case PORT_TYPE_PADSPK:
        case PORT_TYPE_VIBRATION:
            localState.output = 4;
            localState.channel = 1;
            break;
        case PORT_TYPE_AUX:
            localState.output = 0x80;
            localState.channel = 0;
            break;
        default:
            throw std::runtime_error("sceAudioOutGetPortState: unknown port type");
    }
    static std::atomic<std::uint64_t> queries{0};
    if (const auto occurrence = AudioOutTraceOccurrence(queries))
        std::fprintf(stderr, "[audioout] GetPortState port %d: fixed state output 0x%x, channel %u, volume %u, reroute counter 0, flag 0 (query %llu)\n", handle, static_cast<unsigned>(localState.output), static_cast<unsigned>(localState.channel), static_cast<unsigned>(localState.volume), static_cast<unsigned long long>(occurrence));
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(state, &localState, sizeof(localState));
    errno = savedErrno;
    if (!copied) {
        return -2144993276;
    }
    return 0;
}

int APS5_VABI sceAudioOutDeviceIdOpen(std::uint64_t deviceId, std::int32_t type, std::int32_t index, std::uint32_t length, std::int32_t frequency, std::uint32_t parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutSysClose(int handle) {
    if (handle <= 0 || handle > PORTS_MAX) {
        throw std::runtime_error("sceAudioOutSysClose: handle " + std::to_string(handle) + " is not an open Sys port");
    }
    std::lock_guard<std::mutex> outputLock(g_outputMutexes[handle - 1]);
    std::lock_guard<std::mutex> lock(Ports().mutex);
    Port* port = getPort(handle);
    if (port == nullptr || port->type != PORT_TYPE_SYS) {
        throw std::runtime_error("sceAudioOutSysClose: handle " + std::to_string(handle) + " is not an open Sys port");
    }
    *port = Port{};
    return 0;
}

int APS5_VABI sceAudioOutSysConfigureOutput(int type, std::uint64_t flags, std::uint32_t mode, std::uint32_t target, std::uint64_t option) {
    if (type != SYS_CONFIGURE_TYPE_HDMI) {
        throw std::runtime_error("sceAudioOutSysConfigureOutput: output type " + std::to_string(type) + " not supported");
    }
    if (flags != 0 || option != 0) {
        throw std::runtime_error("sceAudioOutSysConfigureOutput: flags " + std::to_string(flags) + " and option " + std::to_string(option) + " not supported");
    }
    if (mode != SYS_OPEN_MODE_TRUEHD) {
        throw std::runtime_error("sceAudioOutSysConfigureOutput: mode " + std::to_string(mode) + " not supported");
    }
    if (target != SYS_CONFIGURE_TARGET_HDMI) {
        throw std::runtime_error("sceAudioOutSysConfigureOutput: target " + std::to_string(target) + " not supported");
    }
    static std::atomic<std::uint64_t> calls{0};
    if (const auto occurrence = AudioOutTraceOccurrence(calls))
        std::fprintf(stderr, "[audioout] SysConfigureOutput: HDMI TrueHD output accepted; the host output is not reconfigured (call %llu)\n", static_cast<unsigned long long>(occurrence));
    return 0;
}

int APS5_VABI sceAudioOutSysGetHdmiMonitorInfo(int type, void* info, std::uint32_t size) {
    if (info == nullptr) return static_cast<int>(0x80260004);
    if (size != HDMI_MONITOR_INFO_SIZE) return static_cast<int>(0x80260006);
    if (type != MONITOR_TYPE_HDMI && type != 0x10) return static_cast<int>(0x8026000C);
    if (type == 0x10) throw std::runtime_error("sceAudioOutSysGetHdmiMonitorInfo: monitor type 16 not supported");
    const std::array<std::uint8_t, HDMI_MONITOR_INFO_SIZE> empty{};
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(info, empty.data(), empty.size());
    errno = savedErrno;
    if (!copied) return static_cast<int>(0x80260004);
    return 0;
}

int APS5_VABI sceAudioOutSysOpen(int userId, std::uint32_t mode) {
    (void)userId;
    if (mode != SYS_OPEN_MODE_TRUEHD) {
        throw std::runtime_error("sceAudioOutSysOpen: mode " + std::to_string(mode) + " not supported");
    }
    return allocatePort(PORT_TYPE_SYS, SYS_PORT_SAMPLES, SYS_PORT_FRAME_RATE, Format::S16_8Ch);
}

int APS5_VABI sceAudioOutSetMainOutput() {
    return 0;
}

int APS5_VABI sceAudioOutSetMixLevelPadSpk(int handle, std::uint32_t mixLevel) {
    std::lock_guard<std::mutex> lock(Ports().mutex);
    Port* port = getPort(handle);
    if (port == nullptr) {
        return -2144993277;
    }
    if (mixLevel > DEFAULT_VOLUME) {
        return -2144993260;
    }
    if (port->type != PORT_TYPE_PADSPK) {
        return -2144993270;
    }
    port->mixLevel = mixLevel;
    return 0;
}

int APS5_VABI sceAudioOutExClose(int handle) {
    if (handle <= 0 || handle > PORTS_MAX) {
        throw std::runtime_error("sceAudioOutExClose: handle " + std::to_string(handle) + " is not an open Ex port");
    }
    std::lock_guard<std::mutex> outputLock(g_outputMutexes[handle - 1]);
    std::lock_guard<std::mutex> lock(Ports().mutex);
    Port* port = getPort(handle);
    if (port == nullptr || port->type != PORT_TYPE_EX) {
        throw std::runtime_error("sceAudioOutExClose: handle " + std::to_string(handle) + " is not an open Ex port");
    }
    *port = Port{};
    return 0;
}

int APS5_VABI sceAudioOutExConfigureOutput(int control, std::uint64_t flags, std::uint32_t mode, std::uint32_t target, std::uint64_t option) {
    if (control != 0) {
        return ERROR_EX_INVALID_CONTROL;
    }
    if (flags != 0 || option != 0) {
        throw std::runtime_error("sceAudioOutExConfigureOutput: flags " + std::to_string(flags) + " and option " + std::to_string(option) + " not supported");
    }
    if (mode > EX_OPEN_MODE_MAX && mode != EX_CONFIGURE_MODE_DEFAULT) {
        throw std::runtime_error("sceAudioOutExConfigureOutput: mode " + std::to_string(mode) + " not supported");
    }
    if ((target < 1 || target > 3) && target != EX_CONFIGURE_TARGET_DEFAULT) {
        throw std::runtime_error("sceAudioOutExConfigureOutput: target " + std::to_string(target) + " not supported");
    }
    static std::atomic<std::uint64_t> calls{0};
    if (const auto occurrence = AudioOutTraceOccurrence(calls))
        std::fprintf(stderr, "[audioout] ExConfigureOutput: mode 0x%x, target 0x%x accepted; the host output is not reconfigured (call %llu)\n", mode, target, static_cast<unsigned long long>(occurrence));
    return 0;
}

int APS5_VABI sceAudioOutExGetMonitorInfo(int type, int index, void* info, std::uint32_t size) {
    if (type != 0) return static_cast<int>(0x80260003);
    if (info == nullptr) return static_cast<int>(0x80260004);
    if (size != EX_MONITOR_INFO_SIZE) return static_cast<int>(0x80260006);
    const std::array<std::uint8_t, EX_MONITOR_INFO_SIZE> empty{};
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(info, empty.data(), empty.size());
    errno = savedErrno;
    if (!copied) return static_cast<int>(0x80260004);
    static std::atomic<std::uint64_t> queries{0};
    if (const auto occurrence = AudioOutTraceOccurrence(queries))
        std::fprintf(stderr, "[audioout] ExGetMonitorInfo index %d: returned 0x%x zero bytes; no monitor capabilities are read from the host (query %llu)\n", index, EX_MONITOR_INFO_SIZE, static_cast<unsigned long long>(occurrence));
    return 0;
}

int APS5_VABI sceAudioOutExOpen(int userId, std::uint32_t mode) {
    (void)userId;
    if (mode > EX_OPEN_MODE_MAX || ((EX_OPEN_MODES >> mode) & 1) == 0) {
        return ERROR_EX_INVALID_MODE;
    }
    const bool highRate = mode == 3 || mode == 4 || mode == 10;
    return allocatePort(PORT_TYPE_EX, highRate ? 1024 : 256, highRate ? 192000 : 48000, Format::S16Stereo);
}

int APS5_VABI sceAudioOutGetSystemState(AudioOutSystemState* state) {
    if (state == nullptr) {
        return -2144993276;
    }
    AudioOutSystemState localState{};
    localState.loudness = 0.0f;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(state, &localState, sizeof(localState));
    errno = savedErrno;
    if (!copied) {
        return -2144993276;
    }
    static std::atomic<std::uint64_t> queries{0};
    if (const auto occurrence = AudioOutTraceOccurrence(queries))
        std::fprintf(stderr, "[audioout] GetSystemState: reported loudness 0; the host mix is not measured (query %llu)\n", static_cast<unsigned long long>(occurrence));
    return 0;
}

}
