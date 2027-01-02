#include "AudioOut2Spatial.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <numbers>
#include <stdexcept>
#include <string>

namespace {

constexpr double SpeakerAngle = std::numbers::pi / 6;
constexpr int PanIntegrationSteps = 4096;
constexpr std::uint32_t PassthroughLeft = 1;
constexpr std::uint32_t PassthroughRight = 2;
constexpr AudioOut2Position LeftDirection{-1.0f, 0.0f, 0.0f};
constexpr AudioOut2Position RightDirection{1.0f, 0.0f, 0.0f};

const std::array<AudioOut2FumaChannel, AUDIO_OUT2_AMBISONICS_FUMA_CHANNELS> FumaChannels{{
    {0, 1 / std::sqrt(2.0)}, {3, 1}, {1, 1}, {2, 1},
    {6, 1}, {7, 2 / std::sqrt(3.0)}, {5, 2 / std::sqrt(3.0)}, {8, 2 / std::sqrt(3.0)}, {4, 2 / std::sqrt(3.0)},
    {12, 1}, {13, std::sqrt(45.0 / 32.0)}, {11, std::sqrt(45.0 / 32.0)}, {14, 3 / std::sqrt(5.0)}, {10, 3 / std::sqrt(5.0)}, {15, std::sqrt(8.0 / 5.0)}, {9, std::sqrt(8.0 / 5.0)},
}};

double SpeakerGain(double towardsSpeaker) {
    const double azimuth = std::clamp(std::asin(std::clamp(towardsSpeaker, -1.0, 1.0)), -SpeakerAngle, SpeakerAngle);
    const double nearGain = std::sin(SpeakerAngle + azimuth);
    const double farGain = std::sin(SpeakerAngle - azimuth);
    return nearGain / std::hypot(nearGain, farGain);
}

std::array<double, AUDIO_OUT2_AMBISONICS_ACN_ORDER_MAX + 1> PanLegendreSeries() {
    std::array<double, AUDIO_OUT2_AMBISONICS_ACN_ORDER_MAX + 1> series{};
    const double step = 2.0 / PanIntegrationSteps;
    for (int index = 0; index < PanIntegrationSteps; ++index) {
        const double u = -1.0 + (index + 0.5) * step;
        const double gain = SpeakerGain(u);
        double previous = 0.0;
        double current = 1.0;
        for (std::size_t order = 0; order < series.size(); ++order) {
            const auto degree = static_cast<double>(order);
            series[order] += gain * current * step * (2 * degree + 1) * 0.5;
            const double next = ((2 * degree + 1) * u * current - degree * previous) / (degree + 1);
            previous = current;
            current = next;
        }
    }
    return series;
}

std::array<AudioOut2StereoGain, AUDIO_OUT2_AMBISONICS_ACN_CHANNELS> AcnGains() {
    const auto series = PanLegendreSeries();
    const auto leftAxes = AudioOut2AmbisonicsAxes(LeftDirection);
    const auto rightAxes = AudioOut2AmbisonicsAxes(RightDirection);
    std::array<AudioOut2StereoGain, AUDIO_OUT2_AMBISONICS_ACN_CHANNELS> gains;
    for (std::uint32_t order = 0; order < series.size(); ++order) {
        for (std::uint32_t acn = order * order; acn < (order + 1) * (order + 1); ++acn) {
            gains[acn].left = static_cast<float>(series[order] * AudioOut2Sn3d(acn, leftAxes));
            gains[acn].right = static_cast<float>(series[order] * AudioOut2Sn3d(acn, rightAxes));
        }
    }
    return gains;
}

}

const AudioOut2FumaChannel& AudioOut2FumaChannelAt(std::uint32_t channel) {
    return FumaChannels.at(channel);
}

float AudioOut2Sn3d(std::uint32_t acn, const AudioOut2Position& direction) {
    const int n = static_cast<int>(std::sqrt(static_cast<double>(acn)));
    const int m = static_cast<int>(acn) - n * n - n;
    const int am = std::abs(m);
    const double length = std::sqrt(double(direction.x) * direction.x + double(direction.y) * direction.y + double(direction.z) * direction.z);
    const double sinEl = length > 0 ? direction.z / length : 0;
    const double cosEl = std::sqrt(std::max(0.0, 1 - sinEl * sinEl));
    const double azimuth = std::atan2(direction.y, direction.x);
    double legendre = 1;
    for (int i = 1; i <= am; ++i) legendre *= (2 * i - 1) * cosEl;
    if (n > am) {
        double previous = legendre;
        double current = sinEl * (2 * am + 1) * legendre;
        for (int l = am + 2; l <= n; ++l) {
            const double next = (sinEl * (2 * l - 1) * current - (l + am - 1) * previous) / (l - am);
            previous = current;
            current = next;
        }
        legendre = current;
    }
    double ratio = 1;
    for (int i = n - am + 1; i <= n + am; ++i) ratio /= i;
    const double norm = std::sqrt((m == 0 ? 1.0 : 2.0) * ratio);
    return static_cast<float>(norm * legendre * (m < 0 ? std::sin(am * azimuth) : std::cos(am * azimuth)));
}

AudioOut2Position AudioOut2AmbisonicsAxes(const AudioOut2Position& direction) {
    return {direction.z, -direction.x, direction.y};
}

bool AudioOut2IsAmbisonicsChannel(std::uint32_t channel) {
    return channel < AUDIO_OUT2_AMBISONICS_FUMA_CHANNELS ||
        (channel >= AUDIO_OUT2_AMBISONICS_ACN_FLAG && channel - AUDIO_OUT2_AMBISONICS_ACN_FLAG < AUDIO_OUT2_AMBISONICS_ACN_CHANNELS);
}

AudioOut2StereoGain AudioOut2PanDirection(const AudioOut2Position& direction) {
    const double length = std::hypot(double(direction.x), double(direction.y), double(direction.z));
    const double right = std::isfinite(length) && length > 0 ? direction.x / length : 0.0;
    return {static_cast<float>(SpeakerGain(-right)), static_cast<float>(SpeakerGain(right))};
}

AudioOut2StereoGain AudioOut2DecodeAmbisonicsChannel(std::uint32_t channel) {
    static const auto acnGains = AcnGains();
    if (!AudioOut2IsAmbisonicsChannel(channel)) throw std::invalid_argument("unsupported ambisonics channel " + std::to_string(channel));
    if (channel >= AUDIO_OUT2_AMBISONICS_ACN_FLAG) return acnGains[channel - AUDIO_OUT2_AMBISONICS_ACN_FLAG];
    const auto& fuma = FumaChannels[channel];
    const auto& gain = acnGains[fuma.acn];
    return {static_cast<float>(gain.left / fuma.weight), static_cast<float>(gain.right / fuma.weight)};
}

bool AudioOut2PansByPosition(const AudioOut2ObjectPlacement& placement) {
    return placement.position && placement.passthrough != PassthroughLeft && placement.passthrough != PassthroughRight && !AudioOut2IsAmbisonicsChannel(placement.ambisonics);
}

AudioOut2StereoGain AudioOut2ObjectGain(const AudioOut2ObjectPlacement& placement) {
    if (placement.passthrough == PassthroughLeft) return {1.0f, 0.0f};
    if (placement.passthrough == PassthroughRight) return {0.0f, 1.0f};
    if (AudioOut2IsAmbisonicsChannel(placement.ambisonics)) return AudioOut2DecodeAmbisonicsChannel(placement.ambisonics);
    if (placement.position) return AudioOut2PanDirection(*placement.position);
    return {};
}
