#ifndef CORE_LIBS_PRX_LIBSCEAUDIOOUT_INCLUDE_AUDIOOUTSDL_HPP
#define CORE_LIBS_PRX_LIBSCEAUDIOOUT_INCLUDE_AUDIOOUTSDL_HPP

#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "SDL.h"
#include "prx/libSceAudioOut/include/OutputDevice.hpp"
#include "prx/libc/include/general/LogMacros.hpp"

int InitializeSdlAudio_nid_no_patch();
bool WasapiDefaultOutputAbsent_nid_no_patch();

inline bool SdlAudioReportsNoOutputEndpoint(const char* driver, int outputDevices) {
    return outputDevices == 0 && driver != nullptr && std::strcmp(driver, "wasapi") == 0 && WasapiDefaultOutputAbsent_nid_no_patch();
}

inline std::string SdlDefaultOutputDeviceName() {
    const char* driver = SDL_GetCurrentAudioDriver();
    if (driver != nullptr && std::strcmp(driver, "pulseaudio") == 0) return {};
    char* name = nullptr;
    SDL_AudioSpec spec{};
    if (SDL_GetDefaultAudioInfo(&name, &spec, 0) != 0 || name == nullptr) return {};
    std::string result(name);
    SDL_free(name);
    return result;
}

inline std::optional<std::string> SdlTrackedDefaultOutput(const char* requested, const std::string& selected) {
    if (requested && *requested && selected == requested) return std::nullopt;
    return selected;
}

inline bool SdlDefaultOutputChanged(std::string& previous, const std::string& current) {
    if (current.empty()) return false;
    if (previous.empty()) previous = current;
    return previous != current;
}

inline std::string SdlSelectedOutputDeviceName(const char* requested) {
    if (requested == nullptr || *requested == '\0') return SdlDefaultOutputDeviceName();
    const int count = SDL_GetNumAudioDevices(0);
    std::vector<std::string> names;
    for (int index = 0; index < count; ++index) {
        const char* name = SDL_GetAudioDeviceName(index, 0);
        if (name != nullptr) names.emplace_back(name);
    }
    if (FindOutputDevice(names, requested)) return requested;
    std::string listed;
    for (const auto& name : names) listed += "\n  " + name;
    APS5_LOG_OUT("AudioOut: ANYPS5_AUDIO_DEVICE '%s' is not an output device; using the default. Output devices:%s\n", requested, listed.c_str());
    return SdlDefaultOutputDeviceName();
}

#endif
