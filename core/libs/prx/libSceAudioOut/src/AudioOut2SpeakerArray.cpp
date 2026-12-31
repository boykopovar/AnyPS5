#include "prx/libSceAudioOut/include/AudioOut2.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <new>
#include <stdexcept>
#include <string>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "AudioOut2Internal.hpp"
#include "AudioOut2Spatial.hpp"

namespace {

struct GuestVbapParams {
    const AudioOut2Position* positions;
    std::uint32_t numSpeakers;
    std::uint8_t is3d;
    void* memory;
    std::size_t memorySize;
    std::uint32_t reserved;
};

constexpr std::uint32_t MaxSpeakers = 32;

struct SpeakerArray {
    std::uint32_t magic;
    std::uint32_t numSpeakers;
    AudioOut2Position directions[MaxSpeakers];
};
constexpr std::uint32_t SpeakerArrayMagic = 0x53504b41;

constexpr int AmbisonicsErrorInvalidParam = static_cast<int>(0x80268001);
constexpr std::uint32_t AmbisonicsKindAcn = 0;
constexpr std::uint32_t AmbisonicsKindFuma = 1;
constexpr std::int32_t MaxFumaOrder = 3;

struct AmbisonicsEncodeParam {
    std::uint32_t kind;
    std::int32_t order;
};

bool ReadGuest(void* local, const void* guest, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(local, guest, bytes);
    errno = savedErrno;
    return copied;
}

bool WriteGuest(void* guest, const void* local, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(guest, local, bytes);
    errno = savedErrno;
    return copied;
}

SpeakerArray LoadArray(AudioOut2SpeakerArrayHandle handle) {
    SpeakerArray array{};
    if (handle == nullptr || !ReadGuest(&array, handle, sizeof(array)) || array.magic != SpeakerArrayMagic) {
        throw std::invalid_argument("invalid speaker array handle");
    }
    return array;
}

}

extern "C" {

int APS5_VABI sceAudioOut2SpeakerArrayCreate(AudioOut2SpeakerArrayHandle* handle, const void* vbap_params, const void* ambi_params) {
    if (handle == nullptr || vbap_params == nullptr) APS5_INVALID_ARG_EX;
    GuestVbapParams params{};
    if (!ReadGuest(&params, vbap_params, sizeof(params))) APS5_INVALID_ARG_EX;
    if (params.positions == nullptr || params.numSpeakers == 0 || params.numSpeakers > MaxSpeakers || params.memory == nullptr ||
        params.memorySize < sizeof(SpeakerArray) || reinterpret_cast<std::uintptr_t>(params.memory) % alignof(SpeakerArray) != 0) {
        APS5_INVALID_ARG_EX;
    }
    SpeakerArray array{SpeakerArrayMagic, params.numSpeakers, {}};
    if (!ReadGuest(array.directions, params.positions, params.numSpeakers * sizeof(AudioOut2Position))) APS5_INVALID_ARG_EX;
    if (!WriteGuest(params.memory, &array, sizeof(array))) APS5_INVALID_ARG_EX;
    const AudioOut2SpeakerArrayHandle created = params.memory;
    if (!WriteGuest(handle, &created, sizeof(created))) APS5_INVALID_ARG_EX;
    return 0;
}

int APS5_VABI sceAudioOut2SpeakerArrayDestroy(AudioOut2SpeakerArrayHandle handle) {
    std::uint32_t magic = 0;
    if (handle == nullptr || !ReadGuest(&magic, handle, sizeof(magic)) || magic != SpeakerArrayMagic) {
        throw std::invalid_argument("invalid speaker array handle");
    }
    const std::uint32_t cleared = 0;
    if (!GuestWritable_nid_no_patch(handle, sizeof(cleared)) || !WriteGuest(handle, &cleared, sizeof(cleared))) {
        throw std::invalid_argument("invalid speaker array handle");
    }
    return 0;
}

int APS5_VABI sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(AudioOut2SpeakerArrayHandle handle, uint32_t ambisonics_channel, float* coefficients, uint32_t num_coefficients) {
    const SpeakerArray array = LoadArray(handle);
    if (coefficients == nullptr || array.numSpeakers == 0 || array.numSpeakers > MaxSpeakers || num_coefficients != array.numSpeakers) APS5_INVALID_ARG_EX;
    const std::uint32_t acn = ambisonics_channel & ~AUDIO_OUT2_AMBISONICS_ACN_FLAG;
    if ((ambisonics_channel & AUDIO_OUT2_AMBISONICS_ACN_FLAG) == 0 || acn >= AUDIO_OUT2_AMBISONICS_ACN_CHANNELS) {
        throw std::invalid_argument("unsupported ambisonics channel " + std::to_string(ambisonics_channel));
    }
    const auto order = static_cast<std::uint32_t>(std::sqrt(static_cast<double>(acn)));
    const std::uint32_t decodable = std::max<std::uint32_t>(1, (array.numSpeakers - 1) / 2);
    std::array<float, MaxSpeakers> local{};
    for (std::uint32_t speaker = 0; speaker < array.numSpeakers; ++speaker) {
        local[speaker] = order > decodable ? 0.0f : AudioOut2Sn3d(acn, array.directions[speaker]) / static_cast<float>(array.numSpeakers);
    }
    if (!WriteGuest(coefficients, local.data(), array.numSpeakers * sizeof(float))) APS5_INVALID_ARG_EX;
    return 0;
}

int APS5_VABI sceAudioOut2GetSpeakerArrayCoefficients(AudioOut2SpeakerArrayHandle handle, AudioOut2Position pos, float spread, float* coefficients, uint32_t num_coefficients, uint8_t height_aware, float downmix_spread_radius) {
    (void)pos;
    (void)spread;
    (void)height_aware;
    (void)downmix_spread_radius;
    const SpeakerArray array = LoadArray(handle);
    if (coefficients == nullptr || array.numSpeakers == 0 || array.numSpeakers > MaxSpeakers || num_coefficients != array.numSpeakers) APS5_INVALID_ARG_EX;
    std::array<float, MaxSpeakers> local{};
    if (array.numSpeakers > 0) local[0] = 1.0f;
    if (array.numSpeakers > 1) local[1] = 1.0f;
    if (!WriteGuest(coefficients, local.data(), array.numSpeakers * sizeof(float))) APS5_INVALID_ARG_EX;
    return 0;
}

int APS5_VABI sceAudioOut2GetAmbisonicsEncodeCoefficients(const void* params, float* coefficients, AudioOut2Position direction) {
    if (params == nullptr || coefficients == nullptr) return AmbisonicsErrorInvalidParam;
    AmbisonicsEncodeParam localParam{};
    if (!ReadGuest(&localParam, params, sizeof(localParam))) return AmbisonicsErrorInvalidParam;
    const auto* param = &localParam;
    const bool acn = param->kind == AmbisonicsKindAcn;
    const std::int32_t order = param->order;
    if (!acn && param->kind != AmbisonicsKindFuma) return AmbisonicsErrorInvalidParam;
    if (!acn && order > MaxFumaOrder) return AmbisonicsErrorInvalidParam;
    if (!acn && order < 0) throw std::invalid_argument("negative FuMa ambisonics order " + std::to_string(order));
    const float lengthSquared = direction.x * direction.x + direction.y * direction.y + direction.z * direction.z;
    const bool zero = !(lengthSquared > 0.0f);
    if (acn && (order < 0 || order > static_cast<std::int32_t>(AUDIO_OUT2_AMBISONICS_ACN_ORDER_MAX))) {
        if (zero) throw std::invalid_argument("zero direction with ambisonics order " + std::to_string(order));
        return 0;
    }
    const auto channels = static_cast<std::uint32_t>((order + 1) * (order + 1));
    std::array<float, AUDIO_OUT2_AMBISONICS_ACN_CHANNELS> local{};
    if (zero) {
        local[0] = acn ? 1.0f : static_cast<float>(AudioOut2FumaChannelAt(0).weight);
    } else {
        const auto axes = AudioOut2AmbisonicsAxes(direction);
        for (std::uint32_t channel = 0; channel < channels; ++channel) {
            local[channel] = acn ? AudioOut2Sn3d(channel, axes) : static_cast<float>(AudioOut2FumaChannelAt(channel).weight * AudioOut2Sn3d(AudioOut2FumaChannelAt(channel).acn, axes));
        }
    }
    if (!WriteGuest(coefficients, local.data(), channels * sizeof(float))) return AmbisonicsErrorInvalidParam;
    return 0;
}

size_t APS5_VABI sceAudioOut2GetSpeakerArrayMemorySize(uint32_t num_speakers, uint8_t is_3d, uint8_t is_ambisonics) {
    (void)is_3d;
    (void)is_ambisonics;
    if (num_speakers == 0 || num_speakers > MaxSpeakers) APS5_INVALID_ARG_EX;
    return sizeof(SpeakerArray);
}

int APS5_VABI sceAudioOut2GetSpeakerInfo(AudioOut2SpeakerInfo* info, uint32_t flags) {
    constexpr int ErrorInvalidParam = static_cast<int>(0x80268001);
    constexpr int ErrorNotInitialized = static_cast<int>(0x80268006);
    constexpr int ErrorInvalidPointer = static_cast<int>(0x8026800C);
    constexpr std::uint32_t MaxFlags = 1;
    if (!AudioOut2IsInitialized_nid_no_patch()) return ErrorNotInitialized;
    if (!info) return ErrorInvalidPointer;
    if (flags > MaxFlags) return ErrorInvalidParam;
    constexpr std::uint8_t SpeakerTypeTelevision = 0;
    constexpr std::uint32_t FrontLeftAndRight = 0x3;
    constexpr AudioOut2SpeakerAngle NoSpeaker = {-360, -360};
    AudioOut2SpeakerInfo result{};
    result.type = SpeakerTypeTelevision;
    result.available_bits = FrontLeftAndRight;
    for (auto& angle : result.speaker_angle) angle = NoSpeaker;
    result.speaker_angle[0] = {30, 0};
    result.speaker_angle[1] = {-30, 0};
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(info, &result, sizeof(result));
    errno = savedErrno;
    if (!copied) return ErrorInvalidPointer;
    static std::atomic<std::uint64_t> queries{0};
    if (const auto occurrence = AudioOut2TraceOccurrence(queries))
        AUDIOOUT2_TRACE("t=%.3f GetSpeakerInfo flags %u: reported a stereo television at +30 and -30 degrees; the host speaker layout is not read (query %llu)\n", AudioOut2TraceSeconds(), flags, static_cast<unsigned long long>(occurrence));
    return 0;
}

}
