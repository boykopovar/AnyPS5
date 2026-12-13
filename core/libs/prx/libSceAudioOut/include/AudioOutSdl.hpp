#ifndef CORE_LIBS_PRX_LIBSCEAUDIOOUT_INCLUDE_AUDIOOUTSDL_HPP
#define CORE_LIBS_PRX_LIBSCEAUDIOOUT_INCLUDE_AUDIOOUTSDL_HPP

#include <cerrno>
#include <cstring>
#include <string>

#include "SDL.h"

int InitializeSdlAudio_nid_no_patch();
bool WasapiDefaultOutputAbsent_nid_no_patch();

inline bool SdlAudioReportsNoOutputEndpoint(const char* driver, int outputDevices) {
    return outputDevices == 0 && driver != nullptr && std::strcmp(driver, "wasapi") == 0 && WasapiDefaultOutputAbsent_nid_no_patch();
}

inline std::string SdlDefaultOutputDeviceName() {
    struct DefaultOutputNameGuard {
        int savedErrno = errno;
        char* name = nullptr;
        ~DefaultOutputNameGuard() {
            if (name != nullptr) SDL_free(name);
            errno = savedErrno;
        }
    } guard;
    SDL_AudioSpec spec{};
    if (SDL_GetDefaultAudioInfo(&guard.name, &spec, 0) != 0 || guard.name == nullptr) return {};
    return std::string(guard.name);
}

#endif
