#ifndef CORE_LIBS_PRX_LIBSCEAUDIOOUT_SRC_AUDIOOUT2SPATIAL_HPP
#define CORE_LIBS_PRX_LIBSCEAUDIOOUT_SRC_AUDIOOUT2SPATIAL_HPP

#include <cstdint>
#include <optional>

#include "SceTypes.hpp"

static constexpr std::uint32_t AUDIO_OUT2_AMBISONICS_ACN_FLAG = 0x40;
static constexpr std::uint32_t AUDIO_OUT2_AMBISONICS_ACN_ORDER_MAX = 5;
static constexpr std::uint32_t AUDIO_OUT2_AMBISONICS_ACN_CHANNELS = (AUDIO_OUT2_AMBISONICS_ACN_ORDER_MAX + 1) * (AUDIO_OUT2_AMBISONICS_ACN_ORDER_MAX + 1);
static constexpr std::uint32_t AUDIO_OUT2_AMBISONICS_FUMA_CHANNELS = 16;

struct AudioOut2FumaChannel {
    std::uint32_t acn;
    double weight;
};

struct AudioOut2StereoGain {
    float left = 1.0f;
    float right = 1.0f;
};

struct AudioOut2ObjectPlacement {
    std::optional<AudioOut2Position> position;
    std::uint32_t passthrough = 0;
    std::uint32_t ambisonics = 0xFFFFFFFF;
};

const AudioOut2FumaChannel& AudioOut2FumaChannelAt(std::uint32_t channel);
float AudioOut2Sn3d(std::uint32_t acn, const AudioOut2Position& direction);
AudioOut2Position AudioOut2AmbisonicsAxes(const AudioOut2Position& direction);
bool AudioOut2IsAmbisonicsChannel(std::uint32_t channel);
bool AudioOut2PansByPosition(const AudioOut2ObjectPlacement& placement);
AudioOut2StereoGain AudioOut2PanDirection(const AudioOut2Position& direction);
AudioOut2StereoGain AudioOut2DecodeAmbisonicsChannel(std::uint32_t channel);
AudioOut2StereoGain AudioOut2ObjectGain(const AudioOut2ObjectPlacement& placement);

#endif
