#include "prx/libSceAudioIn/include/AudioIn.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libSceAudioIn/AudioInCapture.hpp"
#include "prx/libSceAudioIn/AudioInDeviceSelection.hpp"
#include "prx/libSceAudioIn/AudioInOpenWithin.hpp"
#include <cstdint>
#include <cstddef>
#include <cerrno>
#include <charconv>
#include <cstdlib>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/PreciseWait.hpp"
#include "SDL.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <stdexcept>
#include "prx/libScePad/include/HostAudioInControl.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif


#ifdef ANYPS5_AUDIO_IN_TEST_CLOCK
std::chrono::steady_clock::time_point defaultInputNow();
#else
static std::chrono::steady_clock::time_point defaultInputNow() {
    return std::chrono::steady_clock::now();
}
#endif

namespace {

constexpr int AUDIO_IN_ERROR_VMIC_UNAVAILABLE = static_cast<int>(0x80260100);
constexpr int AUDIO_IN_ERROR_INVALID_HANDLE = static_cast<int>(0x80260101);
constexpr int AUDIO_IN_ERROR_INVALID_SIZE = static_cast<int>(0x80260102);
constexpr int AUDIO_IN_ERROR_INVALID_FREQ = static_cast<int>(0x80260103);
constexpr int AUDIO_IN_ERROR_INVALID_TYPE = static_cast<int>(0x80260104);
constexpr int AUDIO_IN_ERROR_INVALID_POINTER = static_cast<int>(0x80260105);
constexpr int AUDIO_IN_ERROR_INVALID_PARAM = static_cast<int>(0x80260106);
constexpr int AUDIO_IN_ERROR_PORT_FULL = static_cast<int>(0x80260107);
constexpr int AUDIO_IN_ERROR_INVALID_STATE = static_cast<int>(0x80260109);
constexpr int AUDIO_IN_ERROR_BUSY = static_cast<int>(0x8026010A);
constexpr int AUDIO_IN_ERROR_INVALID_DEVICE = static_cast<int>(0x8026010F);
constexpr int AUDIO_IN_SILENT_STATE_DEVICE_NONE = 1;
constexpr int AUDIO_IN_SILENT_STATE_MUTED = 4;
constexpr std::uint32_t HANDLE_BASE = 0x30000000;
constexpr std::uint32_t MAX_QUEUED_BLOCKS = 4;
constexpr std::size_t MAX_CAPTURE_BYTES = 0x100u * 2u * sizeof(float);

using Clock = std::chrono::steady_clock;

struct Format {
    SDL_AudioFormat format;
    std::uint8_t channels;
};

struct Port {
    bool used = false;
    bool busy = false;
    std::uint32_t samples = 0;
    std::uint32_t frameBytes = 0;
    SDL_AudioDeviceID device = 0;
    Clock::duration grain{};
    Clock::time_point next{};
    std::int32_t mode = 0;
    bool opening = false;
    std::uint32_t freq = 0;
    Format format{};
    std::string defaultInput;
    Clock::time_point nextDefaultInputCheck{};
    bool defaultOpenDeferred = false;
    std::optional<std::uint64_t> recoveredMuteState = std::nullopt;
    std::optional<std::string> timedOutDefaultInput = std::nullopt;
    bool followsDefaultInput = false;
};

struct PortBusyGuard {
    Port& port;
    std::unique_lock<std::mutex>& lock;

    ~PortBusyGuard() {
        if (!lock.owns_lock()) lock.lock();
        port.busy = false;
    }
};

bool isOpen(const Port& port) { return port.used && !port.opening; }

constexpr auto DEFAULT_INPUT_CHECK = std::chrono::seconds(1);

std::string defaultInputName() {
    char* name = nullptr;
    SDL_AudioSpec spec{};
    if (SDL_GetDefaultAudioInfo(&name, &spec, 1) != 0 || name == nullptr) return {};
    std::string result(name);
    SDL_free(name);
    return result;
}

std::mutex g_mutex;
std::mutex g_openMutex;
std::array<Port, 8> g_ports{};
bool g_sdlAudio = false;
std::atomic<bool> g_openStalled{false};
std::int32_t g_mode = 0;
constexpr std::chrono::milliseconds OPEN_LIMIT{3000};

audioin::detail::CaptureMuteGenerations g_captureMuteGenerations;

bool formatOf(std::uint32_t param, Format& format) {
    static constexpr std::uint8_t channels[] = {1, 1, 2};
    if ((param & 0xf) > 2) return false;
    const std::uint32_t encoding = param & 0xf0;
    if (encoding != 0 && encoding != 0x10) return false;
    format = {static_cast<SDL_AudioFormat>(encoding == 0x10 ? AUDIO_F32SYS : AUDIO_S16SYS), channels[param & 0xf]};
    return true;
}

struct DeviceOpenResult {
    SDL_AudioDeviceID device = 0;
    std::string defaultInput;
    std::uint64_t muteState = 0;
    std::optional<std::string> timedOutDefaultInput = std::nullopt;
};

DeviceOpenResult openDevice(std::uint32_t freq, std::uint32_t samples, const Format& format, std::string_view requestedName,
                           std::optional<std::string> timedOutDefaultInput = std::nullopt) {
    if (!g_sdlAudio) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0) return {};
        g_sdlAudio = true;
    }
    SDL_AudioSpec desired{};
    desired.freq = static_cast<int>(freq);
    desired.format = format.format;
    desired.channels = format.channels;
    desired.samples = static_cast<Uint16>(samples);
    auto selection = audioin::detail::selectCaptureDevice(requestedName, 0,
        [](int index) { return SDL_GetAudioDeviceName(index, 1); });
    if (selection.kind != audioin::detail::CaptureDeviceMatchKind::Default) {
        selection = audioin::detail::selectCaptureDevice(requestedName, SDL_GetNumAudioDevices(1),
            [](int index) { return SDL_GetAudioDeviceName(index, 1); });
    }
    if (selection.kind == audioin::detail::CaptureDeviceMatchKind::Missing ||
        selection.kind == audioin::detail::CaptureDeviceMatchKind::Ambiguous) return {};
    std::string selectedName;
    const bool named = selection.kind == audioin::detail::CaptureDeviceMatchKind::Found;
    if (g_openStalled.load(std::memory_order_acquire)) return {0, {}, 0, std::move(timedOutDefaultInput)};
    if (named) {
        selectedName = requestedName;
    } else {
        selectedName = defaultInputName();
        if (timedOutDefaultInput && (selectedName.empty() || selectedName == *timedOutDefaultInput))
            return {0, {}, 0, std::move(timedOutDefaultInput)};
    }
    const std::string openName = named || selectedName.empty() ? selectedName :
        audioin::detail::listedDefaultName(selectedName, SDL_GetNumAudioDevices(1),
            [](int index) { return SDL_GetAudioDeviceName(index, 1); });
    std::chrono::milliseconds delay{};
    if (const char* stall = std::getenv("ANYPS5_TEST_AUDIO_IN_OPEN_STALL_MS")) {
        const char* end = stall + std::strlen(stall);
        unsigned int milliseconds = 0;
        const auto parsed = std::from_chars(stall, end, milliseconds);
        if (parsed.ec == std::errc{} && parsed.ptr == end && milliseconds <= 10000) {
            delay = std::chrono::milliseconds(milliseconds);
        }
    }
    const auto muteState = HostAudioInMuteState_nid_no_patch();
    if (std::getenv("ANYPS5_TEST_AUDIO_IN_OPEN_THROW")) throw std::bad_alloc();
    const auto opened = audioin::detail::openWithin(OPEN_LIMIT,
        [openName, desired, delay]() mutable {
            SDL_AudioSpec obtained{};
            if (delay.count() != 0) std::this_thread::sleep_for(delay);
            const char* deviceName = !openName.empty() ? openName.c_str() : nullptr;
            const SDL_AudioDeviceID device = SDL_OpenAudioDevice(deviceName, 1, &desired, &obtained, 0);
            if (device != 0) SDL_PauseAudioDevice(device, 0);
            return static_cast<std::uint32_t>(device);
        },
        [](std::uint32_t device) { SDL_CloseAudioDevice(device); },
        [] { g_openStalled.store(true, std::memory_order_release); },
        [] { g_openStalled.store(false, std::memory_order_release); });
    if (opened.device != 0) {
        try {
            g_captureMuteGenerations.Observe(opened.device, muteState >> 1);
        } catch (...) {
            SDL_CloseAudioDevice(opened.device);
            throw;
        }
        if (!named) return {opened.device, std::move(selectedName), muteState};
    }
    if (!named && opened.timedOut) return {0, {}, 0, std::move(selectedName)};
    return {opened.device};
}

void followDefaultInput(Port& port, std::unique_lock<std::mutex>& lock) {
    if (!port.followsDefaultInput && !port.defaultOpenDeferred && !port.recoveredMuteState) return;
    const auto now = defaultInputNow();
    const bool guardRecovery = port.device == 0 || port.recoveredMuteState.has_value();
    const auto muteState = guardRecovery ? HostAudioInMuteState_nid_no_patch() : 0;
    if ((muteState & 1u) != 0) return;
    const bool restart = port.recoveredMuteState && *port.recoveredMuteState != muteState;
    if (port.device == 0) {
        if (now < port.nextDefaultInputCheck) return;
    } else if (!restart && SDL_GetAudioDeviceStatus(port.device) != SDL_AUDIO_STOPPED) {
        if (now < port.nextDefaultInputCheck) return;
        port.nextDefaultInputCheck = now + DEFAULT_INPUT_CHECK;
        lock.unlock();
        const auto name = defaultInputName();
        lock.lock();
        if (name.empty() || name == port.defaultInput) return;
    }
    const SDL_AudioDeviceID oldDevice = port.device;
    const std::uint32_t freq = port.freq;
    const std::uint32_t samples = port.samples;
    const Format format = port.format;
    auto timedOutDefaultInput = std::move(port.timedOutDefaultInput);
    port.device = 0;
    if (oldDevice != 0) g_captureMuteGenerations.Forget(oldDevice);
    lock.unlock();
    DeviceOpenResult opened;
    {
        std::lock_guard openLock(g_openMutex);
        if (oldDevice != 0) SDL_CloseAudioDevice(oldDevice);
        opened = openDevice(freq, samples, format, {}, std::move(timedOutDefaultInput));
    }
    lock.lock();
    port.device = opened.device;
    port.timedOutDefaultInput = std::move(opened.timedOutDefaultInput);
    if (opened.device != 0) {
        port.defaultInput = std::move(opened.defaultInput);
        port.defaultOpenDeferred = false;
        if (guardRecovery) port.recoveredMuteState = opened.muteState;
    }
    port.nextDefaultInputCheck = defaultInputNow() + DEFAULT_INPUT_CHECK;
}

int findPort(int handle, Port** port) {
    const std::uint32_t raw = static_cast<std::uint32_t>(handle);
    if ((raw & 0x7f000000u) != HANDLE_BASE || (raw & 0xffu) >= g_ports.size()) return AUDIO_IN_ERROR_INVALID_HANDLE;
    Port& candidate = g_ports[raw & 0xffu];
    if (!isOpen(candidate)) return AUDIO_IN_ERROR_INVALID_STATE;
    *port = &candidate;
    return 0;
}

int checkArguments(std::uint32_t type, std::uint32_t index, std::uint32_t len, std::uint32_t freq) {
    if (len != 0x100 && len != 0x80) return AUDIO_IN_ERROR_INVALID_SIZE;
    if (freq != 48000 && freq != 16000) return AUDIO_IN_ERROR_INVALID_FREQ;
    if (type > 5) return AUDIO_IN_ERROR_INVALID_TYPE;
    if (index != 0) return AUDIO_IN_ERROR_INVALID_PARAM;
    return 0;
}

int checkDeviceArguments(std::uint32_t type, std::uint32_t len, std::uint32_t freq) {
    if (type > 5) return AUDIO_IN_ERROR_INVALID_TYPE;
    if (freq != 48000 && freq != 16000) return AUDIO_IN_ERROR_INVALID_FREQ;
    if (len != 0x100 && len != 0x80) return AUDIO_IN_ERROR_INVALID_SIZE;
    return 0;
}

int checkMicLevel(int type, int level) {
    if (static_cast<std::uint32_t>(level) > 100) return AUDIO_IN_ERROR_INVALID_PARAM;
    const std::uint32_t kind = static_cast<std::uint32_t>(type);
    if (kind < 1u || kind > 4u) return AUDIO_IN_ERROR_INVALID_DEVICE;
    return 0;
}

int checkMuteType(int type) {
    const std::uint32_t index = static_cast<std::uint32_t>(type) & 0x7fffffffu;
    if (index - 1 > 6 || !(0x6fu >> (index - 1) & 1u)) return AUDIO_IN_ERROR_INVALID_DEVICE;
    return 0;
}

void applyMode(int mode, int value) {
    if (mode == 0) {
        std::lock_guard lock(g_mutex);
        g_mode = value;
    }
}

bool vmicServiceAvailable() {
    const int shm = shm_open_nid_postfix("/vmicDdShmAin", 0, 0);
    if (shm < 0) return false;
    close_nid_postfix(shm);
    KernelEventFlag flag{};
    if (sceKernelOpenEventFlag(&flag, "/vmicDdEvfAin") != 0) return false;
    sceKernelCloseEventFlag(flag);
    return true;
}

int openPort(std::uint32_t len, std::uint32_t freq, std::uint32_t param) {
    Format format{};
    if (!formatOf(param, format)) return AUDIO_IN_ERROR_INVALID_PARAM;
#ifdef _WIN32
    std::string requestedName;
    if (const auto* configuredName = _wgetenv(L"ANYPS5_AUDIO_IN_DEVICE")) {
        const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, configuredName, -1, nullptr, 0, nullptr, nullptr);
        if (bytes == 0) return AUDIO_IN_ERROR_INVALID_DEVICE;
        requestedName.resize(static_cast<std::size_t>(bytes));
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, configuredName, -1, requestedName.data(), bytes, nullptr, nullptr) != bytes) {
            return AUDIO_IN_ERROR_INVALID_DEVICE;
        }
        requestedName.pop_back();
    }
#else
    const char* const configuredName = std::getenv("ANYPS5_AUDIO_IN_DEVICE");
    const std::string_view requestedName = configuredName ? std::string_view(configuredName) : std::string_view{};
#endif
    const bool explicitDevice = !requestedName.empty() && requestedName != "default";
    std::unique_lock lock(g_mutex);
    std::size_t slot = g_ports.size();
    for (std::size_t i = g_ports.size(); i-- > 0;) {
        if (!g_ports[i].used) {
            slot = i;
            break;
        }
    }
    if (slot == g_ports.size()) return AUDIO_IN_ERROR_PORT_FULL;
    g_ports[slot] = {};
    g_ports[slot].used = true;
    g_ports[slot].opening = true;
    lock.unlock();
    DeviceOpenResult opened;
    try {
        std::lock_guard openLock(g_openMutex);
        opened = openDevice(freq, len, format, requestedName);
    } catch (...) {
        lock.lock();
        g_ports[slot] = {};
        throw;
    }
    lock.lock();
    if (explicitDevice && opened.device == 0) {
        g_ports[slot] = {};
        return AUDIO_IN_ERROR_INVALID_DEVICE;
    }
    const auto frameBytes = static_cast<std::uint32_t>(SDL_AUDIO_BITSIZE(format.format) / 8 * format.channels);
    const auto grain = std::chrono::duration_cast<Clock::duration>(std::chrono::microseconds(1000000ull * len / freq));
    g_ports[slot] = {true, false, len, frameBytes, opened.device, grain, {}, g_mode, false, freq, format,
        std::move(opened.defaultInput), defaultInputNow() + DEFAULT_INPUT_CHECK, opened.device == 0, std::nullopt, std::move(opened.timedOutDefaultInput), !explicitDevice};
    return static_cast<int>(HANDLE_BASE + slot);
}

std::size_t capture(SDL_AudioDeviceID device, std::uint8_t* dest, std::size_t bytes, Clock::time_point deadline) {
    const std::uint64_t muteState = HostAudioInMuteState_nid_no_patch();
    const std::uint64_t generation = muteState >> 1;
    if (g_captureMuteGenerations.Observe(device, generation)) SDL_ClearQueuedAudio(device);
    while (SDL_GetQueuedAudioSize(device) < bytes && Clock::now() < deadline) PreciseSleepUs(1000);
    const std::size_t queued = SDL_GetQueuedAudioSize(device);
    std::array<std::uint8_t, 4096> discard;
    const std::size_t excess = queued > bytes * MAX_QUEUED_BLOCKS ? queued - bytes * MAX_QUEUED_BLOCKS : 0;
    audioin::detail::discardQueuedAudio(excess, discard.data(), discard.size(),
        [device](std::uint8_t* dest, std::uint32_t chunk) { return SDL_DequeueAudio(device, dest, chunk); });
    const std::size_t captured = SDL_DequeueAudio(device, dest, static_cast<Uint32>(bytes));
    const std::uint64_t finalMuteState = HostAudioInMuteState_nid_no_patch();
    const bool muted = (muteState & 1u) != 0 || (finalMuteState & 1u) != 0 || muteState != finalMuteState;
    const std::size_t delivered = audioin::detail::filterCapturedSamples(dest, bytes, captured, muted);
    if (muted) SDL_ClearQueuedAudio(device);
    return delivered;
}

struct ErrnoGuard {
    int saved = errno;
    ErrnoGuard() = default;
    ErrnoGuard(const ErrnoGuard&) = delete;
    ErrnoGuard& operator=(const ErrnoGuard&) = delete;
    ~ErrnoGuard() { errno = saved; }
};

}

extern "C" {

int APS5_VABI sceAudioInInit() {
    return 0;
}

int APS5_VABI sceAudioInGetSilentState(int handle) {
    std::lock_guard lock(g_mutex);
    Port* port;
    if (const int error = findPort(handle, &port)) return error;
    const int deviceState = port->device != 0 ? 0 : AUDIO_IN_SILENT_STATE_DEVICE_NONE;
    const bool muted = (HostAudioInMuteState_nid_no_patch() & 1u) != 0;
    return deviceState | (muted ? AUDIO_IN_SILENT_STATE_MUTED : 0);
}

int APS5_VABI sceAudioInInput(int handle, void* dest) {
    ErrnoGuard errnoGuard;
    std::unique_lock lock(g_mutex);
    Port* port;
    if (const int error = findPort(handle, &port)) return error;
    if (port->busy) return AUDIO_IN_ERROR_BUSY;
    if (!dest) {
        if (port->device != 0) SDL_ClearQueuedAudio(port->device);
        port->next = {};
        return 0;
    }
    const std::size_t bytes = static_cast<std::size_t>(port->samples) * port->frameBytes;
    if (bytes > MAX_CAPTURE_BYTES) throw std::logic_error("AudioIn capture block exceeds supported format");
    port->busy = true;
    [[maybe_unused]] PortBusyGuard busyGuard{*port, lock};
    followDefaultInput(*port, lock);
    const SDL_AudioDeviceID device = port->device;
    const auto now = Clock::now();
    const auto wake = port->next > now ? port->next : now;
    port->next = wake + port->grain;
    const auto deadline = now + port->grain * MAX_QUEUED_BLOCKS;
    const int samples = static_cast<int>(port->samples);
    const auto recoveredMuteState = port->recoveredMuteState;
    lock.unlock();

    const auto captureIsCurrent = [recoveredMuteState] {
        return !recoveredMuteState ||
            ((*recoveredMuteState & 1u) == 0 && HostAudioInMuteState_nid_no_patch() == *recoveredMuteState);
    };
    std::array<std::uint8_t, MAX_CAPTURE_BYTES> block;
    std::size_t captured = 0;
    if (device != 0 && captureIsCurrent()) {
        captured = capture(device, block.data(), bytes, deadline);
        if (!captureIsCurrent()) captured = 0;
    } else {
        if (device != 0) SDL_ClearQueuedAudio(device);
        PreciseSleepUntil(wake);
    }
    std::memset(block.data() + captured, 0, bytes - captured);
    const bool copied = GuestCopyOut_nid_no_patch(dest, block.data(), bytes);
    lock.lock();
    if (!copied) return AUDIO_IN_ERROR_INVALID_POINTER;
    return samples;
}

int APS5_VABI sceAudioInOpen(int user_id, uint32_t type, uint32_t index, uint32_t len, uint32_t freq, uint32_t param) {
    (void)user_id;
    if (const int error = checkArguments(type, index, len, freq); error != 0) return error;
    if (sceKernelIsPs4Process()) {
        if (freq != 16000) return AUDIO_IN_ERROR_INVALID_FREQ;
        if (len != 0x100) return AUDIO_IN_ERROR_INVALID_SIZE;
        if (param > 1) return AUDIO_IN_ERROR_INVALID_PARAM;
    }
    return openPort(len, freq, param);
}

int32_t APS5_VABI sceAudioInClose(int32_t handle) {
    std::lock_guard lock(g_mutex);
    Port* port;
    if (const int error = findPort(handle, &port)) return error;
    if (port->busy) return AUDIO_IN_ERROR_BUSY;
    if (port->device != 0) {
        g_captureMuteGenerations.Forget(port->device);
        SDL_CloseAudioDevice(port->device);
    }
    *port = {};
    return 0;
}

int32_t APS5_VABI sceAudioInHqOpen(int32_t userId, uint32_t type, uint32_t index, uint32_t len, uint32_t freq, uint32_t param) {
    if (freq != 48000) return AUDIO_IN_ERROR_INVALID_FREQ;
    if (len != 128) return AUDIO_IN_ERROR_INVALID_SIZE;
    if (param != 2) return AUDIO_IN_ERROR_INVALID_PARAM;
    if (const int error = checkArguments(type, index, len, freq); error != 0) return error;
    return openPort(len, freq, param);
}

int32_t APS5_VABI sceAudioInAsyncOpen(int32_t userId, uint32_t type, uint32_t index, uint32_t len, uint32_t freq, uint32_t param) {
    if (freq != 48000) return AUDIO_IN_ERROR_INVALID_FREQ;
    if (len != 128) return AUDIO_IN_ERROR_INVALID_SIZE;
    if (const int error = checkArguments(type, index, len, freq); error != 0) return error;
    return openPort(len, freq, param);
}

int32_t APS5_VABI sceAudioInIsPadEmbeddedMic(int32_t handle) {
    const std::uint32_t index = static_cast<std::uint32_t>(handle) & 0xffu;
    std::lock_guard lock(g_mutex);
    if (index >= g_ports.size() || !isOpen(g_ports[index])) return AUDIO_IN_ERROR_INVALID_STATE;
    return 0;
}

int32_t APS5_VABI sceAudioInGetGain(int32_t handle, float* gain) {
    if (!gain) return AUDIO_IN_ERROR_INVALID_POINTER;
    constexpr float defaultGain = 1.0f;
    ErrnoGuard errnoGuard;
    if (!GuestCopyOut_nid_no_patch(gain, &defaultGain, sizeof(defaultGain))) GuestFault_nid_no_patch(__func__);
    std::lock_guard lock(g_mutex);
    Port* port;
    if (const int error = findPort(handle, &port)) return error;
    return 0;
}

int32_t APS5_VABI sceAudioInGetRerouteCount(int32_t handle) {
    std::lock_guard lock(g_mutex);
    Port* port;
    if (const int error = findPort(handle, &port)) return error;
    return 0;
}

int APS5_VABI sceAudioInDeviceIdOpen(int userId, std::uint32_t type, std::uint32_t deviceId, std::uint32_t len, std::uint32_t freq, std::uint32_t param) {
    (void)userId;
    (void)deviceId;
    if (const int error = checkDeviceArguments(type, len, freq)) return error;
    return openPort(len, freq, param);
}

int APS5_VABI sceAudioInDeviceIdAsyncOpen(int userId, std::uint32_t type, std::uint32_t deviceId, std::uint32_t len, std::uint32_t freq, std::uint32_t param) {
    return sceAudioInDeviceIdOpen(userId, type, deviceId, len, freq, param);
}

int APS5_VABI sceAudioInSetUsbGain(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInIsSharedDevice(int handle) {
    const std::uint32_t index = static_cast<std::uint32_t>(handle) & 0xffu;
    {
        std::lock_guard lock(g_mutex);
        if (index >= g_ports.size() || !isOpen(g_ports[index])) return AUDIO_IN_ERROR_INVALID_STATE;
    }
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInDeviceIdHqOpen(int userId, std::uint32_t type, std::uint32_t deviceId, std::uint32_t len, std::uint32_t freq, std::uint32_t param) {
    return sceAudioInDeviceIdOpen(userId, type, deviceId, len, freq, param);
}

int APS5_VABI sceAudioInDeviceHqOpen(int userId, std::uint32_t deviceId, std::uint32_t len, std::uint32_t freq, std::uint32_t param) {
    (void)userId;
    (void)deviceId;
    if (const int error = checkDeviceArguments(4, len, freq)) return error;
    return openPort(len, freq, param);
}

int APS5_VABI sceAudioInSetConnections(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInSetPortConnections(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInSetPortStatuses(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInGetHandleStatusInfo(int handle, void* info) {
    (void)info;
    ErrnoGuard errnoGuard;
    {
        std::lock_guard lock(g_mutex);
        Port* port;
        if (const int error = findPort(handle, &port)) return error;
    }
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInOpenEx(int user_id, uint32_t type, uint32_t index, uint32_t extra, uint32_t len, uint32_t freq, uint32_t param) {
    (void)extra;
    return sceAudioInOpen(user_id, type, index, len, freq, param);
}

int APS5_VABI sceAudioInHqOpenEx(int user_id, uint32_t type, uint32_t index, uint32_t extra, uint32_t len, uint32_t freq, uint32_t param) {
    (void)extra;
    return sceAudioInOpen(user_id, type, index, len, freq, param);
}

int APS5_VABI sceAudioInDeviceOpenEx(int userId, std::uint32_t type, std::uint32_t deviceId, std::uint32_t extra, std::uint32_t len, std::uint32_t freq, std::uint32_t param) {
    (void)extra;
    return sceAudioInDeviceIdOpen(userId, type, deviceId, len, freq, param);
}

int APS5_VABI sceAudioInChangeAppModuleState(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInSetSparkParam(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInSetSparkSideTone(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInSetCompressorPreGain(void) {
    return 0;
}

int APS5_VABI sceAudioInSetNoiseGateThreshold(void) {
    return 0;
}

int APS5_VABI sceAudioInSetMicLevel(int type, std::uint64_t device, int level, int arg4, int arg5) {
    (void)device;
    (void)arg4;
    (void)arg5;
    if (const int error = checkMicLevel(type, level)) return error;
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInSetMicrophoneLevel(int type, std::uint64_t device, int level, int arg) {
    (void)device;
    (void)arg;
    if (const int error = checkMicLevel(type, level)) return error;
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInSetDeviceMuteStatus(int type, std::uint64_t device, int mute) {
    (void)device;
    (void)mute;
    if (const int error = checkMuteType(type)) return error;
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInSetDevConnection(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInCountPorts(std::int16_t type, std::int16_t index, std::int16_t arg3, std::int32_t arg4) {
    (void)type;
    (void)index;
    (void)arg3;
    (void)arg4;
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInSetUserMute(int type, std::uint64_t device, int mute) {
    (void)device;
    (void)mute;
    if (const int error = checkMuteType(type)) return error;
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInVmicCreate(int userId, std::uint32_t len, std::uint32_t freq, std::uint32_t param) {
    (void)userId;
    (void)param;
    if (const int error = sceAudioInInit()) return error;
    if (!vmicServiceAvailable()) return AUDIO_IN_ERROR_VMIC_UNAVAILABLE;
    if (len != 0x100 && len != 0x80) return AUDIO_IN_ERROR_INVALID_SIZE;
    if (freq != 48000 && freq != 16000) return AUDIO_IN_ERROR_INVALID_FREQ;
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInVmicDestroy(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInVmicWrite(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInVmicGetStatus(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInVmicSetMute(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInSetMode2(int mode, int value, void* arg) {
    (void)arg;
    applyMode(mode, value);
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInSetMode(int mode, int value) {
    applyMode(mode, value);
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInExtCtrl(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioInInputs(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

}
