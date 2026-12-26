#ifndef CORE_LIBS_PRX_LIBSCEAGC_DCBSTATE_INCLUDE_MARKER_HPP
#define CORE_LIBS_PRX_LIBSCEAGC_DCBSTATE_INCLUDE_MARKER_HPP

#include <cstdint>
#include "SceTypes.hpp"

namespace Agc::Marker {

std::uint32_t* Push(CommandBuffer* buf, const char* str, std::uint32_t color, std::uint32_t tagFlags, const char* function);
std::uint32_t* PushSpan(CommandBuffer* buf, const char* str, std::uint32_t length, std::uint32_t color, std::uint32_t tagFlags, const char* function);
std::uint32_t* Set(CommandBuffer* buf, const char* str, std::uint32_t color, std::uint32_t tagFlags, const char* function);
std::uint32_t* SetSpan(CommandBuffer* buf, const char* str, std::uint32_t length, std::uint32_t color, std::uint32_t tagFlags, const char* function);
std::uint32_t* PopTag(CommandBuffer* buf, std::uint32_t tagFlags, const char* function);

}

#include "SceShaders.hpp"

extern "C" {

uint32_t* APS5_VABI sceAgcDcbSetMarker(CommandBuffer* buf, const char* str, uint32_t color);
uint32_t* APS5_VABI sceAgcDcbPopMarker(CommandBuffer* buf);
uint32_t* APS5_VABI sceAgcDcbPushMarker(CommandBuffer* buf, const char* str, uint32_t color);

std::uint32_t* AgcPushNopMarker_nid_no_patch(CommandBuffer* buf, const char* str, const char* function);

}

#endif
