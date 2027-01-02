#pragma once

#include <cstdint>

#include "SceTypes.hpp"

extern "C" {

int APS5_VABI sceOpusDecGetAjmContext(const void* state, std::uint32_t* ajmContext);
int APS5_VABI sceOpusMultistreamDecInitialize(std::uint32_t* context);
int APS5_VABI sceOpusMultistreamDecTerminate(const std::uint32_t* context);
int APS5_VABI sceOpusMultistreamDecGetSize(std::int32_t channels, std::int32_t streams, std::int32_t coupledStreams);
int APS5_VABI sceOpusMultistreamDecCreate(void* state, std::int32_t sampleRate, std::uint32_t channels, std::uint32_t mappingFamily, std::uint32_t streams, std::uint32_t coupledStreams,
                                         const std::uint8_t* mapping);
int APS5_VABI sceOpusMultistreamDecCreateEx(const void* context, void* state, std::int32_t sampleRate, std::uint32_t channels, std::uint32_t mappingFamily, std::uint32_t streams, std::uint32_t coupledStreams,
                                           const std::uint8_t* mapping);
int APS5_VABI sceOpusMultistreamDecDecode(void* state, const void* data, std::uint32_t bytes, void* pcm, std::int32_t capacity);
int APS5_VABI sceOpusMultistreamDecDecodeFloat(void* state, const void* data, std::uint32_t bytes, void* pcm, std::int32_t capacity);
int APS5_VABI sceOpusMultistreamDecDecodeWithPriority(void* state, const void* data, std::uint32_t bytes, void* pcm, std::int32_t capacity, std::int32_t priority);
int APS5_VABI sceOpusMultistreamDecDecodeFloatWithPriority(void* state, const void* data, std::uint32_t bytes, void* pcm, std::int32_t capacity, std::int32_t priority);
int APS5_VABI sceOpusMultistreamDecDecodeWithPriorityAndTimeout(void* state, const void* data, std::uint32_t bytes, void* pcm, std::int32_t capacity, std::int32_t priority,
                                                               std::uint32_t timeout, std::uint32_t* result);
int APS5_VABI sceOpusMultistreamDecDecodeFloatWithPriorityAndTimeout(void* state, const void* data, std::uint32_t bytes, void* pcm, std::int32_t capacity, std::int32_t priority,
                                                                    std::uint32_t timeout, std::uint32_t* result);
int APS5_VABI sceOpusMultistreamDecDestroy(void* state);
int APS5_VABI sceOpusMultistreamDecCancel(void* state);
int APS5_VABI sceOpusMultistreamDecCtl(void* state, int request, ...);
int APS5_VABI sceOpusMultistreamDecGetAjmContext(const void* state, std::uint32_t* ajmContext);

}
