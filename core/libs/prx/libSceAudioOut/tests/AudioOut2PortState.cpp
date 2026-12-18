#include "prx/libSceAudioOut/libSceAudioOut.hpp"
#include "prx/libSceAudioOut/src/AudioOut2PadMix.hpp"
#include "SceTypes.hpp"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>

static void Require(bool value) { if (!value) std::abort(); }

namespace {

constexpr int errorInvalidArgument = static_cast<int>(0x80260502);
constexpr int errorInvalidHandle = static_cast<int>(0x80260503);
constexpr std::int16_t volumeMax = 127;
constexpr std::uint32_t formatFloat = 0;
constexpr std::uint32_t frequency = 48000;

std::uint32_t Format(std::uint32_t channels, std::uint32_t type) {
    return (channels << 8) | type;
}

void SetEnvironment(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

void UnsetEnvironment(const char* name) {
#ifdef _WIN32
    _putenv_s(name, "");
#else
    unsetenv(name);
#endif
}

}

int main() {
    UnsetEnvironment(AUDIO_PAD_SPEAKER_FALLBACK_ENV);
    const auto path = std::filesystem::temp_directory_path() / ("anyps5_audio_out2_port_state-" + std::to_string(std::random_device{}()) + ".raw");
    std::filesystem::remove(path);
    SetEnvironment("SDL_AUDIODRIVER", "disk");
    SetEnvironment("SDL_DISKAUDIOFILE", path.string());

    Require(sceAudioOut2Initialize() == 0);

    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0);
    params.num_grains = 256;
    params.queue_depth = 1;
    AudioOut2ContextHandle context = 0;
    Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &context) == 0);

    struct Case {
        std::uint16_t portType;
        std::uint32_t channels;
        std::uint16_t expectedOutput;
    };
    const Case cases[] = {
        {0x0000, 2, 0x0001},
        {0x0001, 2, 0x0001},
        {0x0002, 1, 0x0040},
        {AUDIO_OUT2_PORT_TYPE_PAD_SPEAKER, 1, 0x0004},
        {0x0004, 1, 0x0040},
        {0x0005, 2, 0x0080},
        {AUDIO_OUT2_PORT_TYPE_PAD_VIBRATION, 2, 0x0004},
        {0x0100, 2, 0x0001},
        {0x0103, 1, 0x0001},
        {0x0106, 2, 0x0001},
    };

    for (const Case entry : cases) {
        AudioOut2PortParam portParam{};
        portParam.port_type = entry.portType;
        portParam.data_format = Format(entry.channels, formatFloat);
        portParam.sampling_freq = frequency;
        AudioOut2PortHandle port = 0;
        Require(sceAudioOut2PortCreate(context, &portParam, &port) == 0);

        AudioOut2PortState state{};
        std::memset(&state, 0xAB, sizeof(state));
        Require(sceAudioOut2PortGetState(port, &state) == 0);
        Require(state.output == entry.expectedOutput);
        Require(state.num_channels == entry.channels);
        Require(state.volume == volumeMax);
        Require(state.reroute_counter == 0);
        Require(state.flags == 0);
        Require(state.pad1 == 0 && state.pad2 == 0);
        for (const auto word : state.reserved) Require(word == 0);

        AudioOut2PortState loState{};
        std::memset(&loState, 0xCD, sizeof(loState));
        std::uint8_t extra = 0xFF;
        Require(sceAudioOut2LoPortGetState(port, &loState) == 0);
        Require(loState.output == entry.expectedOutput);
        Require(sceAudioOut2LoPortGetStateEx(port, &loState, &extra) == 0);
        Require(loState.output == entry.expectedOutput);
        Require(extra == 0);

        Require(sceAudioOut2PortGetState(port, nullptr) == errorInvalidArgument);
        Require(sceAudioOut2PortDestroy(port) == 0);
        Require(sceAudioOut2PortGetState(port, &state) == errorInvalidHandle);
    }

    AudioOut2PortState dummy{};
    Require(sceAudioOut2PortGetState(0, &dummy) == errorInvalidHandle);

    Require(sceAudioOut2ContextDestroy(context) == 0);
    std::filesystem::remove(path);
    UnsetEnvironment("SDL_AUDIODRIVER");
    UnsetEnvironment("SDL_DISKAUDIOFILE");
    return 0;
}
