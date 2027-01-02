#include "prx/libSceAudioOut/include/AudioOut.hpp"
#include "SDL.h"
#include "prx/libSceAudioOut/include/AudioOutSdl.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace {
SDL_AudioDeviceID device = 7;
const char* driver = "wasapi";
int outputDevices = 0;
bool endpointAbsent = false;
bool unplugged = false;
bool failOpen = false;
std::atomic<std::uint64_t> nowUs = 1000000;
std::atomic<bool> holdLookup = false;
std::atomic<bool> lookupHeld = false;
std::atomic<bool> holdOpen = false;
std::atomic<bool> openHeld = false;
std::atomic<bool> holdClose = false;
std::atomic<bool> closeHeld = false;
int probes = 0;
std::atomic<int> opened = 0;
int closed = 0;
int queuedLive = 0;
int queuedDead = 0;
const char* defaultName = nullptr;
std::string openedName;

void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

bool live(SDL_AudioDeviceID id) { return id == device && !unplugged; }

template <typename Work>
bool FinishesWhileHeld(std::thread& held, std::atomic<bool>& release, Work work) {
    std::atomic<bool> done = false;
    std::atomic<bool> failed = false;
    std::thread worker([&] {
        try {
            work();
        } catch (...) {
            failed = true;
        }
        done = true;
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (!done && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool finished = done;
    release = false;
    held.join();
    worker.join();
    return finished && !failed;
}
}

extern "C" std::uint64_t APS5_VABI sceKernelGetProcessTime() { return nowUs; }

int InitializeSdlAudio_nid_no_patch() { return 0; }
bool WasapiDefaultOutputAbsent_nid_no_patch() {
    ++probes;
    return endpointAbsent;
}
extern "C" Uint32 SDLCALL SDL_WasInit(Uint32) { return SDL_INIT_AUDIO; }
extern "C" int SDLCALL SDL_GetNumAudioDevices(int) { return outputDevices; }
extern "C" const char* SDLCALL SDL_GetAudioDeviceName(int, int) { return "Main speakers"; }
extern "C" int SDLCALL SDL_GetAudioDeviceSpec(int, int, SDL_AudioSpec* spec) { *spec = {}; spec->channels = 2; return 0; }
extern "C" const char* SDLCALL SDL_GetCurrentAudioDriver() { return driver; }
extern "C" int SDLCALL SDL_GetDefaultAudioInfo(char** name, SDL_AudioSpec* spec, int capture) {
    Require(capture == 0 && spec != nullptr, "the default output was not queried as an output");
    if (holdLookup) {
        lookupHeld = true;
        while (holdLookup) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (defaultName == nullptr) return -1;
    const auto bytes = std::strlen(defaultName) + 1;
    *name = static_cast<char*>(std::malloc(bytes));
    std::memcpy(*name, defaultName, bytes);
    return 0;
}
extern "C" void SDLCALL SDL_free(void* memory) { std::free(memory); }
extern "C" const char* SDLCALL SDL_GetError() { return "test error"; }
extern "C" SDL_AudioDeviceID SDLCALL SDL_OpenAudioDevice(const char* name, int capture, const SDL_AudioSpec* desired, SDL_AudioSpec* obtained, int) {
    const bool serverChooses = std::string_view(driver) == "pulseaudio" && std::getenv("ANYPS5_AUDIO_DEVICE") == nullptr;
    Require(capture == 0 && (defaultName == nullptr || serverChooses ? name == nullptr : name != nullptr && std::string_view(name) == defaultName), serverChooses ? "the main port was tied to one output of the sound server" : "the main port did not open the default output");
    openedName = name != nullptr ? name : "";
    if (holdOpen) {
        openHeld = true;
        while (holdOpen) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ++opened;
    if (failOpen) return 0;
    device = static_cast<SDL_AudioDeviceID>(6 + opened);
    unplugged = false;
    *obtained = *desired;
    return device;
}
extern "C" void SDLCALL SDL_PauseAudioDevice(SDL_AudioDeviceID id, int) { Require(id == device, "wrong device paused"); }
extern "C" Uint32 SDLCALL SDL_GetQueuedAudioSize(SDL_AudioDeviceID id) { Require(id == device, "wrong queue queried"); return 0; }
extern "C" int SDLCALL SDL_QueueAudio(SDL_AudioDeviceID id, const void*, Uint32) {
    if (!unplugged) Require(id == device, "wrong queue written");
    if (live(id)) ++queuedLive;
    else ++queuedDead;
    return 0;
}
extern "C" void SDLCALL SDL_ClearQueuedAudio(SDL_AudioDeviceID id) { Require(id == device, "wrong queue cleared"); }
extern "C" void SDLCALL SDL_CloseAudioDevice(SDL_AudioDeviceID id) {
    Require(id == device, "wrong device closed");
    if (holdClose) {
        closeHeld = true;
        while (holdClose) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ++closed;
}
extern "C" SDL_AudioStatus SDLCALL SDL_GetAudioDeviceStatus(SDL_AudioDeviceID id) { return live(id) ? SDL_AUDIO_PLAYING : SDL_AUDIO_STOPPED; }

int main(int argc, char** argv) {
    try {
        Require(argc == 2, "invalid test arguments");
        const std::string_view mode = argv[1];
        if (mode == "observe") {
            std::array<std::int16_t, 256 * 2> samples{};
            const int port = sceAudioOutOpen(0x10000000, 0, 0, 256, 48000, 1);
            Require(port > 0, "observation port did not open");
            const int output = sceAudioOutOutput(port, samples.data());
            const int close = sceAudioOutClose(port);
            const int written = std::printf(
                R"({"version":1,"index":0,"function":"sceAudioOutOpen","args":[268435456,0,0,256,48000,1],"result":{"$handle":1}})" "\n"
                R"({"version":1,"index":1,"function":"sceAudioOutOutput","args":[{"$handle":1},{"$pointer":1}],"result":%d})" "\n"
                R"({"version":1,"index":2,"function":"sceAudioOutClose","args":[{"$handle":1}],"result":%d,"complete":true})" "\n",
                output, close);
            Require(written > 0 && std::fflush(stdout) == 0, "could not write the observation");
            Require(output == 256 && close == 0, "unexpected output or close result");
            return 0;
        }
        if (mode == "slow_reopen_multiple") {
            std::array<AudioOutOutputParam, 16> outputs{};
            std::array<std::int16_t, 256 * 2> samples{};
            endpointAbsent = true;
            for (auto& output : outputs) {
                const int port = sceAudioOutOpen(0x10000000, 0, 0, 256, 48000, 1);
                Require(port >= 1, "open initially virtual port");
                output = {port, samples.data()};
            }
            Require(opened == 0, "initially absent endpoint");
            outputDevices = 2;
            endpointAbsent = false;
            failOpen = true;
            holdOpen = true;
            nowUs += 2000000;
            const auto start = std::chrono::steady_clock::now();
            const int result = sceAudioOutOutputs(outputs.data(), outputs.size());
            const auto elapsed = std::chrono::steady_clock::now() - start;
            holdOpen = false;
            for (int attempt = 0; attempt < 400 && opened != static_cast<int>(outputs.size()); ++attempt) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            Require(opened == static_cast<int>(outputs.size()), "each port attempted one reopen");
            for (const auto& output : outputs) Require(sceAudioOutClose(output.handle) == 0, "close virtual port");
            Require(result == 256, "virtual batch output failed");
            Require(elapsed < std::chrono::seconds(1), "each port received a separate reopen wait");
            return 0;
        }
        if (mode == "open_close_unlocked") {
            outputDevices = 2;
            std::array<std::int16_t, 256 * 2> samples{};
            int volume[2] = {16384, 16384};
            failOpen = true;
            const int virtualPort = sceAudioOutOpen(0x10000000, 0, 0, 256, 48000, 1);
            Require(virtualPort >= 1 && opened == 1, "open the port without a host device");
            failOpen = false;
            holdOpen = true;
            defaultName = "Main speakers";
            std::atomic<int> voicePort = 0;
            std::thread opener([&] { voicePort = sceAudioOutOpen(0x10000000, 2, 0, 256, 48000, 1); });
            while (!openHeld) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            Require(FinishesWhileHeld(opener, holdOpen, [&] {
                Require(sceAudioOutOutput(virtualPort, samples.data()) == 256, "output while another port opened");
                Require(sceAudioOutSetVolume(virtualPort, 3, volume) == 0, "volume while another port opened");
            }), "another port's host device open stalled this port");
            Require(voicePort >= 1 && voicePort != virtualPort && opened == 2, "open the port with a host device");
            nowUs += 1000000;
            holdLookup = true;
            int outputResult = 0;
            std::thread lookup([&] { outputResult = sceAudioOutOutput(voicePort, samples.data()); });
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
            while (!lookupHeld && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            Require(FinishesWhileHeld(lookup, holdLookup, [&] {
                Require(lookupHeld, "the default output lookup was not held");
                Require(sceAudioOutOutput(virtualPort, samples.data()) == 256, "output while another port checked the default output");
                Require(sceAudioOutSetVolume(virtualPort, 3, volume) == 0, "volume while another port checked the default output");
            }), "another port's default output check stalled this port");
            Require(outputResult == 256 && opened == 2, "the default output check did not keep the same device");
            holdClose = true;
            std::atomic<int> closeResult = -1;
            std::thread closer([&] { closeResult = sceAudioOutClose(voicePort); });
            while (!closeHeld) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            Require(FinishesWhileHeld(closer, holdClose, [&] {
                Require(sceAudioOutOutput(virtualPort, samples.data()) == 256, "output while another port closed");
            }), "another port's host device close stalled this port");
            Require(closeResult == 0 && closed == 1, "close the port with a host device");
            openHeld = false;
            holdOpen = true;
            std::atomic<int> cancelledPort = 0;
            std::thread canceller([&] { cancelledPort = sceAudioOutOpen(0x10000000, 2, 0, 256, 48000, 1); });
            while (!openHeld) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            const int outputDuringOpen = sceAudioOutOutput(voicePort, samples.data());
            AudioOutOutputParam batch[] = {{virtualPort, samples.data()}, {voicePort, samples.data()}};
            const int batchDuringOpen = sceAudioOutOutputs(batch, 2);
            Require(sceAudioOutClose(voicePort) == 0, "close a port while its host device opens");
            closeHeld = false;
            holdClose = true;
            holdOpen = false;
            while (!closeHeld) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            Require(FinishesWhileHeld(canceller, holdClose, [&] {
                Require(sceAudioOutOutput(virtualPort, samples.data()) == 256, "output while a cancelled open closed its host device");
            }), "the host device close of a port closed while it opened stalled this port");
            Require(outputDuringOpen == -2144993277, "output accepted a port before its initial open completed");
            Require(batchDuringOpen == -2144993277, "batch output accepted a port before its initial open completed");
            Require(cancelledPort == voicePort && opened == 3 && closed == 2, "close the host device of a port closed while it opened");
            Require(sceAudioOutClose(virtualPort) == 0, "close the port without a host device");
            return 0;
        }
        if (mode == "startup_retry") {
            driver = "wasapi";
            outputDevices = 0;
            endpointAbsent = true;
            const int port = sceAudioOutOpen(0x10000000, 0, 0, 256, 48000, 1);
            Require(port >= 1 && probes == 1 && opened == 0, "the port did not start without an output endpoint");

            outputDevices = 2;
            endpointAbsent = false;
            std::array<std::int16_t, 256 * 2> samples{};
            nowUs += 1999999;
            Require(sceAudioOutOutput(port, samples.data()) == 256, "virtual output failed before retry");
            Require(opened == 0 && queuedLive == 0 && queuedDead == 0, "the initial output retried before the interval elapsed");
            ++nowUs;
            Require(sceAudioOutOutput(port, samples.data()) == 256, "output failed when the initial endpoint appeared");
            Require(opened == 1 && queuedLive == 1 && queuedDead == 0, "audio did not start when the initial endpoint appeared");
            Require(sceAudioOutClose(port) == 0, "the recovered guest port did not close");
            return 0;
        }

        bool expectOpen = true;
        if (mode == "zero_default") {
            driver = "alsa";
            outputDevices = 0;
        } else if (mode == "wasapi_zero_default") {
            driver = "wasapi";
            outputDevices = 0;
        } else if (mode == "no_endpoint") {
            driver = "wasapi";
            outputDevices = 0;
            endpointAbsent = true;
            expectOpen = false;
        } else if (mode == "positive") {
            driver = "wasapi";
            outputDevices = 2;
        } else if (mode == "unknown") {
            driver = "wasapi";
            outputDevices = -1;
        } else if (mode == "disconnect" || mode == "slow_reopen" || mode.starts_with("retry_")) {
            driver = "wasapi";
            outputDevices = 2;
        } else if (mode == "named_default" || mode == "default_switch") {
            driver = "wasapi";
            outputDevices = 2;
            defaultName = "Main speakers";
        } else if (mode == "pulse_default" || mode == "pulse_requested") {
            driver = "pulseaudio";
            outputDevices = 2;
            defaultName = "Main speakers";
        } else {
            Require(false, "invalid default open mode");
        }
        if (mode == "slow_reopen") {
            const int port = sceAudioOutOpen(0x10000000, 0, 0, 256, 48000, 1);
            Require(port >= 1 && opened == 1, "initial output did not open");
            std::array<std::int16_t, 256 * 2> samples{};
            unplugged = true;
            holdOpen = true;
            Require(sceAudioOutOutput(port, samples.data()) == 256, "output failed while the replacement output was opening");
            Require(openHeld && queuedLive == 0 && queuedDead == 0, "output did not go on while the replacement output was opening");
            nowUs += 5333;
            Require(sceAudioOutOutput(port, samples.data()) == 256, "a second output failed while the replacement output was opening");
            Require(queuedLive == 0 && queuedDead == 0, "a second output used a device while the replacement output was opening");
            holdOpen = false;
            for (int attempt = 0; attempt < 400 && queuedLive == 0; ++attempt) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                nowUs += 5333;
                Require(sceAudioOutOutput(port, samples.data()) == 256, "output failed after the replacement output opened");
            }
            Require(queuedLive == 1 && queuedDead == 0 && opened == 2 && closed == 1, "audio did not resume on the replacement output");
            Require(sceAudioOutClose(port) == 0 && closed == 2, "the replacement output was not closed with its port");
            std::puts("slow default output reopen tests passed");
            return 0;
        }
        if (mode.starts_with("retry_")) {
            const bool absent = mode.find("absent") != std::string_view::npos;
            const bool multiple = mode.ends_with("multiple");
            const int port = sceAudioOutOpen(0x10000000, 0, 0, 256, 48000, 1);
            Require(port >= 1 && opened == 1, "initial output did not open");
            std::array<std::int16_t, 256 * 2> samples{};
            const auto output = [&] {
                AudioOutOutputParam parameter{port, samples.data()};
                Require((multiple ? sceAudioOutOutputs(&parameter, 1) : sceAudioOutOutput(port, samples.data())) == 256, "output during recovery failed");
            };
            unplugged = true;
            outputDevices = absent ? 0 : 2;
            endpointAbsent = absent;
            failOpen = !absent;
            output();
            Require(closed == 1 && queuedDead == 0 && queuedLive == 0, "removed output was used during recovery");
            const int attempts = opened;
            const int endpointProbes = probes;
            output();
            nowUs += 1999999;
            output();
            Require(opened == attempts && probes == endpointProbes, "recovery retried before the interval elapsed");
            ++nowUs;
            output();
            Require(absent ? probes == endpointProbes + 1 : opened == attempts + 1, "failed recovery was not retried");
            outputDevices = 2;
            endpointAbsent = false;
            failOpen = false;
            nowUs += 2000000;
            output();
            Require(queuedLive == 1 && queuedDead == 0, "audio did not resume after the output returned");
            unplugged = true;
            output();
            Require(queuedLive == 2 && closed == 2, "a later disconnect did not reopen immediately");
            Require(sceAudioOutClose(port) == 0 && closed == 3, "recovered output did not close");
            std::puts("default output recovery tests passed");
            return 0;
        }
        if (mode == "default_switch") {
            const int port = sceAudioOutOpen(0x10000000, 0, 0, 256, 48000, 1);
            Require(port >= 1 && opened == 1 && openedName == "Main speakers", "the main port did not open the default output by name");
            defaultName = "Headset";
            std::array<std::int16_t, 256 * 2> samples{};
            Require(sceAudioOutOutput(port, samples.data()) == 256 && opened == 1, "the default output was checked again within a second");
            nowUs += 1000000;
            Require(sceAudioOutOutput(port, samples.data()) == 256, "output after the host changed its default output failed");
            Require(opened == 2 && closed == 1 && openedName == "Headset", "the port did not follow the new default output");
            Require(queuedLive == 2 && queuedDead == 0, "output was queued to the replaced default output");
            Require(sceAudioOutClose(port) == 0 && closed == 2, "the new default output was not closed with its port");

            defaultName = nullptr;
            const int unnamed = sceAudioOutOpen(0x10000000, 0, 0, 256, 48000, 1);
            Require(unnamed >= 1 && opened == 3 && openedName.empty(), "the default output did not open without a name");
            nowUs += 1000000;
            Require(sceAudioOutOutput(unnamed, samples.data()) == 256 && opened == 3, "an unresolved name replaced a healthy output");
            defaultName = "Main speakers";
            nowUs += 1000000;
            Require(sceAudioOutOutput(unnamed, samples.data()) == 256 && opened == 3, "discovering the name replaced a healthy output");
            defaultName = "Headset";
            nowUs += 1000000;
            Require(sceAudioOutOutput(unnamed, samples.data()) == 256 && opened == 4 && openedName == "Headset", "an initially unnamed port missed a default output switch");
            Require(sceAudioOutClose(unnamed) == 0 && closed == 4, "the replacement for an initially unnamed output did not close");
            std::puts("default output open tests passed");
            return 0;
        }
        if (mode == "pulse_default" || mode == "pulse_requested") {
            const bool requested = mode == "pulse_requested";
#ifdef _WIN32
            _putenv_s("ANYPS5_AUDIO_DEVICE", requested ? defaultName : "");
#else
            if (requested) setenv("ANYPS5_AUDIO_DEVICE", defaultName, 1);
            else unsetenv("ANYPS5_AUDIO_DEVICE");
#endif
            const int port = sceAudioOutOpen(0x10000000, 0, 0, 256, 48000, 1);
            Require(port >= 1 && opened == 1 && openedName == (requested ? "Main speakers" : ""), "the main port did not open its output");
            if (!requested) defaultName = "Headset";
            std::array<std::int16_t, 256 * 2> samples{};
            nowUs += 1000000;
            Require(sceAudioOutOutput(port, samples.data()) == 256, "output after the sound server changed its default output failed");
            Require(opened == 1 && closed == 0 && queuedLive == 1 && queuedDead == 0, "a stream the sound server moves was reopened");
            unplugged = true;
            Require(sceAudioOutOutput(port, samples.data()) == 256, "output after the sound server ended the stream failed");
            Require(opened == 2 && closed == 1 && queuedLive == 2 && queuedDead == 0, "a stream the sound server ended was not reopened");
            Require(sceAudioOutClose(port) == 0 && closed == 2, "the reopened output was not closed with its port");
            std::puts("sound server default output tests passed");
            return 0;
        }
        if (mode == "disconnect") {
            const int port = sceAudioOutOpen(0x10000000, 0, 0, 256, 48000, 1);
            Require(port >= 1 && opened == 1, "the main port did not open the default output");
            unplugged = true;
            std::array<std::int16_t, 256 * 2> samples{};
            Require(sceAudioOutOutput(port, samples.data()) == 256, "output after the host removed the default output failed");
            Require(opened == 2 && closed == 1, "the removed default output was not replaced");
            Require(queuedLive == 1 && queuedDead == 0, "output was queued to the removed default output");
            Require(sceAudioOutClose(port) == 0 && closed == 2, "the replacement output was not closed with its port");
            std::puts("default output open tests passed");
            return 0;
        }
        const int handle = sceAudioOutOpen(0x10000000, 0, 0, 256, 48000, 1);
        Require(handle >= 1, "the main port did not open");
        Require(opened == (expectOpen ? 1 : 0), expectOpen ? "the default output was not opened" : "the default output was opened with no WASAPI endpoint");
        Require(sceAudioOutClose(handle) == 0, "the main port did not close");
        Require(closed == opened, "the default output was not closed with its port");
        Require(probes == (driver == std::string_view("wasapi") && outputDevices == 0 ? 1 : 0), "the default endpoint was probed outside an empty WASAPI list");
        probes = 0;
        Require(SdlAudioReportsNoOutputEndpoint(driver, outputDevices) == !expectOpen, "the no-endpoint predicate disagrees with the mode");
        Require(!SdlAudioReportsNoOutputEndpoint(nullptr, 0), "a missing driver name skipped the default open");
        std::puts("default output open tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
