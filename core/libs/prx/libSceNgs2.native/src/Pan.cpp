#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <stdexcept>

#include "prx/libc/include/General.hpp"
#include "Ngs2Internal.hpp"

static constexpr float DEGREES = 360.0f;
static constexpr float RADIANS = 2.0f * std::numbers::pi_v<float>;
static constexpr std::uint32_t MAX_PAN_PARAMS = 8;
static constexpr std::uint32_t LFE_CHANNEL = 3;

struct PanLayout {
    std::uint32_t inputOrder[7];
    std::uint32_t channels[7];
    float defaultDegrees[7];
    std::uint32_t mixChannels;
};

static constexpr PanLayout STEREO_LAYOUT{{1, 0}, {1, 0}, {90, 270}, 2};
static constexpr PanLayout QUAD_LAYOUT{{1, 3, 2, 0}, {1, 5, 4, 0}, {40, 110, 250, 320}, 6};
static constexpr PanLayout FIVE_LAYOUT{{2, 1, 4, 3, 0}, {2, 1, 5, 4, 0}, {0, 40, 110, 250, 320}, 6};
static constexpr PanLayout SEVEN_LAYOUT{{2, 1, 4, 6, 5, 3, 0}, {2, 1, 5, 7, 6, 4, 0}, {0, 40, 110, 150, 210, 250, 320}, 8};

static const PanLayout* LayoutFor(std::uint32_t numSpeakers) {
    switch (numSpeakers) {
        case 2: return &STEREO_LAYOUT;
        case 4: return &QUAD_LAYOUT;
        case 5: return &FIVE_LAYOUT;
        case 7: return &SEVEN_LAYOUT;
        default: return nullptr;
    }
}

static bool IsUnitAngle(float unitAngle) {
    return unitAngle == DEGREES || unitAngle == RADIANS;
}

static float EqualPower(float position) {
    return std::sin(position * (std::numbers::pi_v<float> / 2.0f));
}

static void AddBetweenSpeakers(const Ngs2PanWork& work, std::uint32_t speaker, float angle, float weight, float* gains) {
    const float from = work.speaker_angles[speaker - 1];
    const float to = work.speaker_angles[speaker];
    if (!(angle >= from) || !(to > angle)) return;
    const float position = (angle - from) / (to - from);
    gains[speaker - 1] += EqualPower(1.0f - position) * weight;
    gains[speaker] += EqualPower(position) * weight;
}

int Ngs2PanInit(Ngs2PanWork* work, const float* speaker_angles, float unit_angle, uint32_t num_speakers) {
    if (work == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    if (speaker_angles != nullptr && !IsUnitAngle(unit_angle)) return SCE_NGS2_ERROR_INVALID_PAN_UNIT_ANGLE;
    Ngs2PanWork localWork{};
    if (speaker_angles == nullptr && num_speakers == 0) {
        const auto* defaultLayout = LayoutFor(7);
        localWork.num_speakers = 7;
        for (std::uint32_t i = 0; i < 7; i++) localWork.speaker_angles[i] = defaultLayout->defaultDegrees[i];
        localWork.speaker_angles[7] = defaultLayout->defaultDegrees[0] + DEGREES;
        localWork.unit_angle = DEGREES;
        if (unit_angle == RADIANS) {
            for (std::uint32_t i = 0; i < 7; i++) localWork.speaker_angles[i] = localWork.speaker_angles[i] / 180.0f * std::numbers::pi_v<float>;
            localWork.unit_angle = RADIANS;
        }
        if (!WriteGuest(work, localWork)) GuestFault_nid_no_patch(__func__);
        return SCE_NGS2_OK;
    }
    const auto* layout = LayoutFor(num_speakers);
    if (layout == nullptr) return SCE_NGS2_ERROR_INVALID_PAN_SPEAKER;
    if (speaker_angles == nullptr) {
        localWork.num_speakers = num_speakers;
        for (std::uint32_t i = 0; i < num_speakers; i++) localWork.speaker_angles[i] = layout->defaultDegrees[i];
        localWork.speaker_angles[num_speakers] = layout->defaultDegrees[0] + DEGREES;
        localWork.unit_angle = DEGREES;
        if (unit_angle == RADIANS) {
            for (std::uint32_t i = 0; i < num_speakers; i++) localWork.speaker_angles[i] = localWork.speaker_angles[i] / 180.0f * std::numbers::pi_v<float>;
            localWork.unit_angle = RADIANS;
        }
        if (!WriteGuest(work, localWork)) GuestFault_nid_no_patch(__func__);
        return SCE_NGS2_OK;
    }
    float localAngles[8]{};
    if (!ReadGuestBytes(localAngles, speaker_angles, static_cast<std::size_t>(num_speakers) * sizeof(float))) GuestFault_nid_no_patch(__func__);
    for (std::uint32_t i = 0; i < num_speakers; i++) {
        float angle = localAngles[layout->inputOrder[i]];
        while (angle < 0.0f) {
            if (angle + unit_angle == angle) throw std::runtime_error("NGS2: pan speaker angles too large to wrap are not implemented (the PS5 library did not return for them within 60 s)");
            angle += unit_angle;
        }
        while (angle >= unit_angle) {
            if (!(unit_angle < angle)) throw std::runtime_error("NGS2: a pan speaker angle that wraps to the unit angle is not implemented (the PS5 library did not return for it within 60 s)");
            if (angle - unit_angle == angle) throw std::runtime_error("NGS2: pan speaker angles too large to wrap are not implemented (the PS5 library did not return for them within 60 s)");
            angle -= unit_angle;
        }
        localWork.speaker_angles[i] = angle;
    }
    localWork.speaker_angles[num_speakers] = localWork.speaker_angles[0] + unit_angle;
    localWork.unit_angle = unit_angle;
    localWork.num_speakers = num_speakers;
    if (!WriteGuest(work, localWork)) GuestFault_nid_no_patch(__func__);
    return SCE_NGS2_OK;
}

int Ngs2PanGetVolumeMatrix(Ngs2PanWork* work, const Ngs2PanParam* params, uint32_t num_params, uint32_t matrix_format, float* out_volume_matrix) {
    if (work == nullptr) return SCE_NGS2_ERROR_INVALID_PAN_WORK;
    if (params == nullptr) return SCE_NGS2_ERROR_INVALID_PAN_PARAM;
    if (out_volume_matrix == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    if (matrix_format != 1 && matrix_format != 2 && matrix_format != 6 && matrix_format != 8) return SCE_NGS2_ERROR_INVALID_PAN_MATRIX_FORMAT;
    Ngs2PanWork localWork{};
    if (!ReadGuest(work, localWork)) GuestFault_nid_no_patch(__func__);
    const auto* layout = LayoutFor(localWork.num_speakers);
    if (layout == nullptr) return SCE_NGS2_ERROR_INVALID_PAN_SPEAKER;
    if (!IsUnitAngle(localWork.unit_angle)) return SCE_NGS2_ERROR_INVALID_PAN_UNIT_ANGLE;
    if (num_params > MAX_PAN_PARAMS) return SCE_NGS2_ERROR_INVALID_NUM_CHANNELS;
    std::vector<Ngs2PanParam> localParams(num_params);
    if (num_params != 0 && !ReadGuestBytes(localParams.data(), params, static_cast<std::size_t>(num_params) * sizeof(Ngs2PanParam))) GuestFault_nid_no_patch(__func__);
    const std::size_t matrixCount = static_cast<std::size_t>(num_params) * matrix_format;
    std::vector<float> localMatrix(matrixCount, 0.0f);
    const std::uint32_t numSpeakers = localWork.num_speakers;
    const float unit = localWork.unit_angle;
    const float first = localWork.speaker_angles[0];
    for (std::uint32_t p = 0; p < num_params; p++) {
        const auto& param = localParams[p];
        const float distance = param.distance > 1.0f ? 1.0f : param.distance < -1.0f ? -1.0f : param.distance;
        const float towardWeight = std::sin((distance + 1.0f) * 0.5f * std::numbers::pi_v<float> * 0.5f);
        const float oppositeWeight = std::sin((1.0f - distance) * 0.5f * std::numbers::pi_v<float> * 0.5f);
        float angle = param.angle;
        while (angle < first || angle >= first + unit) {
            const float before = angle;
            if (angle >= first + unit) angle -= unit;
            if (angle < first) angle += unit;
            if (angle == before) throw std::runtime_error("NGS2: pan angles that do not wrap into one turn are not implemented (the PS5 library did not return for them within 60 s)");
        }
        float opposite = angle + unit * 0.5f;
        if (!(opposite < first + unit)) opposite -= unit;
        float gains[8] = {};
        for (std::uint32_t speaker = 1; speaker <= numSpeakers; speaker++) {
            AddBetweenSpeakers(localWork, speaker, angle, towardWeight, gains);
            AddBetweenSpeakers(localWork, speaker, opposite, oppositeWeight, gains);
        }
        float mix[8] = {};
        mix[layout->channels[0]] = gains[0] + gains[numSpeakers];
        for (std::uint32_t speaker = 1; speaker < numSpeakers; speaker++) mix[layout->channels[speaker]] = gains[speaker];
        for (std::uint32_t channel = 0; channel < 8; channel++) mix[channel] = channel == LFE_CHANNEL ? param.lfe_level : mix[channel] * param.fbw_level;
        for (std::uint32_t dest = 0; dest < matrix_format; dest++) {
            float& level = localMatrix[static_cast<std::size_t>(dest) * num_params + p];
            for (std::uint32_t channel = 0; channel < layout->mixChannels; channel++) level += Ngs2FixedDownmixLevel(layout->mixChannels, channel, matrix_format, dest) * mix[channel];
        }
    }
    if (matrixCount != 0 && !WriteGuestBytes(out_volume_matrix, localMatrix.data(), matrixCount * sizeof(float))) GuestFault_nid_no_patch(__func__);
    return SCE_NGS2_OK;
}
