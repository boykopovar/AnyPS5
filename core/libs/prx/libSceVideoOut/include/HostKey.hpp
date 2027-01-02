#ifndef CORE_LIBS_PRX_LIBSCEVIDEOOUT_HOSTKEY_HPP
#define CORE_LIBS_PRX_LIBSCEVIDEOOUT_HOSTKEY_HPP

#include "SDL_keyboard.h"
#include "SDL_stdinc.h"

inline SDL_Scancode ResolveHostKey(const char* name) {
    if (SDL_strcasecmp(name, "Left Alt") == 0) return SDL_SCANCODE_LALT;
    if (SDL_strcasecmp(name, "Right Alt") == 0) return SDL_SCANCODE_RALT;
    if (SDL_strcasecmp(name, "Left GUI") == 0) return SDL_SCANCODE_LGUI;
    if (SDL_strcasecmp(name, "Right GUI") == 0) return SDL_SCANCODE_RGUI;
    if (SDL_strcasecmp(name, "Application") == 0) return SDL_SCANCODE_APPLICATION;
    return SDL_GetScancodeFromName(name);
}

#endif
