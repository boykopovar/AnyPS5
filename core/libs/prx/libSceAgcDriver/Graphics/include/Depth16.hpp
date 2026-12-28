#pragma once

#include <cfenv>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace AgcDriver::Graphics {

class NearestDepthRounding {
public:
    NearestDepthRounding() {
        if (std::fegetenv(&environment) != 0) throw std::runtime_error("could not save the floating-point environment");
        if (std::fesetround(FE_TONEAREST) != 0) {
            std::fesetenv(&environment);
            throw std::runtime_error("could not set nearest floating-point rounding");
        }
    }

    ~NearestDepthRounding() {
        std::fesetenv(&environment);
    }

    NearestDepthRounding(const NearestDepthRounding&) = delete;
    NearestDepthRounding& operator=(const NearestDepthRounding&) = delete;

private:
    std::fenv_t environment{};
};

namespace detail {

inline std::uint32_t QuantizeDepth16StepNearest(float value) {
    if (!(value > 0.0f)) return 0u;
    if (value >= 1.0f) return 65535u;
    return static_cast<std::uint32_t>(std::rint(value * 65535.0f));
}

}

inline std::uint32_t QuantizeDepth16Step(float value) {
    const NearestDepthRounding rounding;
    return detail::QuantizeDepth16StepNearest(value);
}

inline float QuantizeDepth16(float value) {
    if (std::isnan(value)) return value;
    if (value < 0.0f) return 0.0f;
    if (value == 0.0f) return value;
    if (value >= 1.0f) return 1.0f;
    const NearestDepthRounding rounding;
    return static_cast<float>(detail::QuantizeDepth16StepNearest(value)) * (1.0f / 65535.0f);
}

inline std::pair<float, float> Depth16Bounds(float minValue, float maxValue) {
    const NearestDepthRounding rounding;
    const std::uint32_t minStep = detail::QuantizeDepth16StepNearest(minValue);
    const std::uint32_t maxStep = detail::QuantizeDepth16StepNearest(maxValue);
    if (minStep > maxStep) {
        return {static_cast<float>(minStep) * (1.0f / 65535.0f), static_cast<float>(maxStep) * (1.0f / 65535.0f)};
    }
    const float minBound = minStep == 0u ? 0.0f : (static_cast<float>(minStep) - 0.25f) * (1.0f / 65535.0f);
    const float maxBound = maxStep == 65535u ? 1.0f : (static_cast<float>(maxStep) + 0.25f) * (1.0f / 65535.0f);
    return {minBound, maxBound};
}

}
