#include "prx/libSceAudioOut/libSceAudioOut.hpp"
#include "prx/libSceAudioOut/src/AudioOut2PadMix.hpp"
#include "SceTypes.hpp"

#include <cerrno>
#include <cstddef>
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
constexpr int errorInvalidParam = static_cast<int>(0x80268001);
constexpr int errorNotInitialized = static_cast<int>(0x80268006);
constexpr int errorInvalidPointer = static_cast<int>(0x8026800C);
constexpr std::uint16_t portTypeMain = 0;
constexpr std::uint16_t outputMain = 1;
constexpr std::int16_t volumeMax = 127;
constexpr std::uint32_t formatFloat = 0;
constexpr std::uint32_t formatS16 = 1;
constexpr std::uint32_t frequency = 48000;

std::uint32_t Format(std::uint32_t channels, std::uint32_t type) {
    return channels << 8 | type;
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

AudioOut2PortState StateOfPort(AudioOut2ContextHandle context, std::uint32_t format) {
    AudioOut2PortParam params{};
    params.port_type = portTypeMain;
    params.data_format = format;
    params.sampling_freq = frequency;
    AudioOut2PortHandle port = 0;
    Require(sceAudioOut2PortCreate(context, &params, &port) == 0);
    AudioOut2PortState state;
    std::memset(&state, 0xAB, sizeof(state));
    Require(sceAudioOut2PortGetState(port, &state) == 0);
    errno = 73;
    Require(sceAudioOut2PortGetState(port, reinterpret_cast<AudioOut2PortState*>(0x10)) == errorInvalidArgument);
    Require(errno == 73);
    Require(sceAudioOut2PortDestroy(port) == 0);
    return state;
}

void PortStateFollowsTheDataFormat(AudioOut2ContextHandle context) {
    struct Case {
        std::uint32_t channels;
        std::uint32_t sampleType;
    };
    for (const Case entry : {Case{1, formatFloat}, Case{2, formatFloat}, Case{2, formatS16}, Case{8, formatFloat}, Case{12, formatS16}}) {
        const auto state = StateOfPort(context, Format(entry.channels, entry.sampleType));
        Require(state.output == outputMain);
        Require(state.num_channels == entry.channels);
        Require(state.volume == volumeMax);
        Require(state.reroute_counter == 0);
        Require(state.flags == 0);
        Require(state.pad1 == 0 && state.pad2 == 0);
        for (const auto word : state.reserved) Require(word == 0);
    }
}

void PortStateRejectsBadArguments(AudioOut2ContextHandle context) {
    AudioOut2PortState state{};
    Require(sceAudioOut2PortGetState(0, &state) == errorInvalidHandle);
    Require(sceAudioOut2PortGetState(0x7fff, &state) == errorInvalidHandle);

    AudioOut2PortParam params{};
    params.port_type = portTypeMain;
    params.data_format = Format(2, formatFloat);
    params.sampling_freq = frequency;
    AudioOut2PortHandle port = 0;
    Require(sceAudioOut2PortCreate(context, &params, &port) == 0);
    Require(sceAudioOut2PortGetState(port, nullptr) == errorInvalidArgument);
    Require(sceAudioOut2PortDestroy(port) == 0);
    Require(sceAudioOut2PortGetState(port, &state) == errorInvalidHandle);
}

void ContextSetAttributesChecksArguments(AudioOut2ContextHandle context) {
    constexpr int errorInvalidParam = static_cast<int>(0x80268001);
    const std::uint32_t one = 1;
    const AudioOut2Attribute attribute{2, 0, &one, sizeof(one)};
    Require(sceAudioOut2ContextSetAttributes(0, &attribute, 1) == 0);
    Require(sceAudioOut2ContextSetAttributes(0, nullptr, 1) == errorInvalidParam);
    {
        const AudioOut2Attribute refused{0x100, 0, &one, sizeof(one)};
        Require(sceAudioOut2ContextSetAttributes(0, &refused, 1) == errorInvalidParam);
    }
    Require(sceAudioOut2ContextSetAttributes(context, nullptr, 1) == errorInvalidParam);
    Require(sceAudioOut2ContextSetAttributes(context, nullptr, 0) == errorInvalidParam);
    Require(sceAudioOut2ContextSetAttributes(context, &attribute, 1) == 0);
    const AudioOut2Attribute first{1, 0, &one, sizeof(one)};
    Require(sceAudioOut2ContextSetAttributes(context, &first, 1) == 0);
    for (const std::uint32_t id : {0u, 3u, 4u, 0x100u, 0xffffffffu}) {
        const AudioOut2Attribute refused{id, 0, &one, sizeof(one)};
        Require(sceAudioOut2ContextSetAttributes(context, &refused, 1) == errorInvalidParam);
    }
    for (const std::uint32_t id : {5u, 6u, 0x101u}) {
        const AudioOut2Attribute unmeasured{id, 0, &one, sizeof(one)};
        Require(sceAudioOut2ContextSetAttributes(context, &unmeasured, 1) == 0);
    }
    const AudioOut2Attribute nullValue{2, 0, nullptr, sizeof(one)};
    Require(sceAudioOut2ContextSetAttributes(context, &nullValue, 1) == errorInvalidParam);
    const AudioOut2Attribute emptyValue{2, 0, &one, 0};
    Require(sceAudioOut2ContextSetAttributes(context, &emptyValue, 1) == errorInvalidParam);
    const AudioOut2Attribute pair[2]{first, emptyValue};
    Require(sceAudioOut2ContextSetAttributes(context, pair, 2) == errorInvalidParam);
}

void SpeakerInfoReportsTheFrontPair() {
    AudioOut2SpeakerInfo info;
    std::memset(&info, 0xAB, sizeof(info));
    Require(sceAudioOut2GetSpeakerInfo(&info, 0) == 0);
    Require(info.type == 0);
    Require(info.available_bits == 0x3);
    Require(info.flags == 0);
    Require(info.speaker_angle[0].azimuth == 30 && info.speaker_angle[0].elevation == 0);
    Require(info.speaker_angle[1].azimuth == -30 && info.speaker_angle[1].elevation == 0);
    for (int index = 2; index < 16; index++) Require(info.speaker_angle[index].azimuth == -360 && info.speaker_angle[index].elevation == -360);
    Require(sceAudioOut2GetSpeakerInfo(nullptr, 0) == errorInvalidPointer);
    auto* const invalidOutput = reinterpret_cast<AudioOut2SpeakerInfo*>(0x10);
    errno = 73;
    Require(sceAudioOut2GetSpeakerInfo(invalidOutput, 0) == errorInvalidPointer);
    Require(errno == 73);
}

void SpeakerInfoRequiresInitialization() {
    AudioOut2SpeakerInfo info;
    std::memset(&info, 0xAB, sizeof(info));
    const AudioOut2SpeakerInfo untouched = info;
    Require(sceAudioOut2GetSpeakerInfo(&info, 0) == errorNotInitialized);
    Require(sceAudioOut2GetSpeakerInfo(nullptr, 0) == errorNotInitialized);
    Require(sceAudioOut2GetSpeakerInfo(&info, 2) == errorNotInitialized);
    Require(std::memcmp(&info, &untouched, sizeof(info)) == 0);
}

void SpeakerInfoAfterAudioOutInit() {
    AudioOut2SpeakerInfo info;
    std::memset(&info, 0xAB, sizeof(info));
    Require(sceAudioOutInit() == 0);
    Require(sceAudioOut2GetSpeakerInfo(&info, 0) == 0);
}

void RepeatedInitializationAfterAudioOutInit() {
    Require(sceAudioOut2Initialize() == static_cast<int>(0x80268004));
    Require(sceAudioOut2Initialize() == static_cast<int>(0x80268004));
    Require(sceAudioOutInit() == static_cast<int>(0x8026000e));
}

void SpeakerInfoRejectsBadFlags() {
    AudioOut2SpeakerInfo info;
    std::memset(&info, 0xAB, sizeof(info));
    const AudioOut2SpeakerInfo untouched = info;
    Require(sceAudioOut2GetSpeakerInfo(&info, 2) == errorInvalidParam);
    Require(sceAudioOut2GetSpeakerInfo(&info, 0x80000000) == errorInvalidParam);
    Require(sceAudioOut2GetSpeakerInfo(nullptr, 2) == errorInvalidPointer);
    Require(sceAudioOut2GetSpeakerInfo(reinterpret_cast<AudioOut2SpeakerInfo*>(0x10), 2) == errorInvalidParam);
    Require(std::memcmp(&info, &untouched, sizeof(info)) == 0);
    Require(sceAudioOut2GetSpeakerInfo(&info, 1) == 0);
    Require(info.type == 0);
    Require(info.available_bits == 0x3);
    Require(info.speaker_angle[0].azimuth == 30 && info.speaker_angle[1].azimuth == -30);
}

void SystemStateIsSilentAndRejectsNull() {
    AudioOut2SystemState state;
    std::memset(&state, 0xAB, sizeof(state));
    Require(sceAudioOut2GetSystemState(&state) == 0);
    Require(state.loudness == 0.0f);
    const auto* bytes = reinterpret_cast<const unsigned char*>(&state);
    for (std::size_t index = sizeof(state.loudness); index < sizeof(state); ++index) Require(bytes[index] == 0xAB);
    Require(sceAudioOut2GetSystemState(nullptr) == errorInvalidArgument);
    errno = 73;
    Require(sceAudioOut2GetSystemState(reinterpret_cast<AudioOut2SystemState*>(0x10)) == errorInvalidArgument);
    Require(errno == 73);
}

}

int main() {
    UnsetEnvironment(AUDIO_PAD_SPEAKER_FALLBACK_ENV);
    const auto path = std::filesystem::temp_directory_path() / ("anyps5_audio_out2_device_state-" + std::to_string(std::random_device{}()) + ".raw");
    std::filesystem::remove(path);
    SetEnvironment("SDL_AUDIODRIVER", "disk");
    SetEnvironment("SDL_DISKAUDIOFILE", path.string());

    SpeakerInfoRequiresInitialization();
    SpeakerInfoAfterAudioOutInit();
    RepeatedInitializationAfterAudioOutInit();

    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0);
    params.num_grains = 256;
    params.queue_depth = 1;
    AudioOut2ContextHandle context = 0;
    Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &context) == 0);

    PortStateFollowsTheDataFormat(context);
    PortStateRejectsBadArguments(context);
    ContextSetAttributesChecksArguments(context);
    SpeakerInfoReportsTheFrontPair();
    SpeakerInfoRejectsBadFlags();
    SystemStateIsSilentAndRejectsNull();

    Require(sceAudioOut2ContextDestroy(context) == 0);
    std::filesystem::remove(path);
    UnsetEnvironment("SDL_AUDIODRIVER");
    UnsetEnvironment("SDL_DISKAUDIOFILE");
    return 0;
}
