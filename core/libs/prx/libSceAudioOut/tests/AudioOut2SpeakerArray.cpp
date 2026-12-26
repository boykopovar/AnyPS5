#include "prx/libSceAudioOut/include/AudioOut2.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

static void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

template<typename TFunction>
static bool RejectsArgument(TFunction&& function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

struct VbapParams {
    const AudioOut2Position* positions;
    std::uint32_t numSpeakers;
    std::uint8_t is3d;
    void* memory;
    std::size_t memorySize;
    std::uint32_t reserved;
};

static bool Near(float value, float expected) {
    return std::fabs(value - expected) < 1e-5f;
}

int main() {
    const AudioOut2Position square[4] = {{1, 0, 0}, {0, 1, 0}, {-1, 0, 0}, {0, -1, 0}};
    alignas(16) unsigned char memory[512] = {};
    VbapParams params{square, 4, 0, memory, sizeof(memory), 0};
    AudioOut2SpeakerArrayHandle array = nullptr;
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(nullptr, &params, nullptr); }), "a null handle output was accepted");
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(&array, nullptr, nullptr); }), "null parameters were accepted");
    VbapParams none = params;
    none.numSpeakers = 0;
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(&array, &none, nullptr); }), "an array without speakers was accepted");
    VbapParams tooMany = params;
    tooMany.numSpeakers = 33;
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(&array, &tooMany, nullptr); }), "33 speakers were accepted");
    VbapParams small = params;
    small.memorySize = 16;
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(&array, &small, nullptr); }), "memory too small for the array was accepted");
    VbapParams misaligned = params;
    misaligned.memory = memory + 1;
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(&array, &misaligned, nullptr); }), "misaligned memory was accepted");
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(&array, reinterpret_cast<const void*>(0x10), nullptr); }), "unreadable parameters were accepted");
    VbapParams unreadablePositions = params;
    unreadablePositions.positions = reinterpret_cast<const AudioOut2Position*>(0x10);
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(&array, &unreadablePositions, nullptr); }), "unreadable speaker positions were accepted");
    VbapParams unwritableMemory = params;
    unwritableMemory.memory = reinterpret_cast<void*>(0x10);
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(&array, &unwritableMemory, nullptr); }), "unwritable array memory was accepted");
    Require(array == nullptr, "a rejected creation wrote the handle");
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(reinterpret_cast<AudioOut2SpeakerArrayHandle*>(0x10), &params, nullptr); }), "an unwritable handle output was accepted");
    Require(sceAudioOut2SpeakerArrayCreate(&array, &params, nullptr) == 0 && array == memory, "the array was not placed in the given memory");

    constexpr std::uint32_t ambisonics = 0x40;
    float coefficients[4] = {};
    Require(sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, ambisonics | 0, coefficients, 4) == 0, "W channel coefficients failed");
    for (const float coefficient : coefficients) Require(Near(coefficient, 0.25f), "the W channel is not split evenly over four speakers");
    Require(sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, ambisonics | 1, coefficients, 4) == 0, "Y channel coefficients failed");
    Require(Near(coefficients[0], 0.0f) && Near(coefficients[1], 0.25f) && Near(coefficients[2], 0.0f) && Near(coefficients[3], -0.25f), "the Y channel does not follow the sine of each azimuth");
    Require(sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, ambisonics | 3, coefficients, 4) == 0, "X channel coefficients failed");
    Require(Near(coefficients[0], 0.25f) && Near(coefficients[1], 0.0f) && Near(coefficients[2], -0.25f) && Near(coefficients[3], 0.0f), "the X channel does not follow the cosine of each azimuth");
    Require(sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, ambisonics | 4, coefficients, 4) == 0, "second-order coefficients failed");
    for (const float coefficient : coefficients) Require(coefficient == 0.0f, "four speakers decoded a second-order channel");

    float fourSpeakerThreshold[5] = {9.0f, 9.0f, 9.0f, 9.0f, 9.0f};
    Require(sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, ambisonics | 6, fourSpeakerThreshold, 4) == 0,
        "the four-speaker second-order threshold query failed");
    for (std::size_t speaker = 0; speaker < 4; ++speaker) Require(fourSpeakerThreshold[speaker] == 0.0f, "four speakers decoded ACN 6");
    Require(fourSpeakerThreshold[4] == 9.0f, "the four-speaker coefficient call overwrote its trailing sentinel");

    const AudioOut2Position fiveDirections[5] = {square[0], square[1], square[2], square[3], {1, 1, 0}};
    alignas(16) unsigned char fiveSpeakerMemory[512] = {};
    VbapParams fiveParams = params;
    fiveParams.positions = fiveDirections;
    fiveParams.numSpeakers = 5;
    fiveParams.memory = fiveSpeakerMemory;
    AudioOut2SpeakerArrayHandle fiveSpeakerArray = nullptr;
    Require(sceAudioOut2SpeakerArrayCreate(&fiveSpeakerArray, &fiveParams, nullptr) == 0, "the five-speaker array was not created");
    float fiveSpeakerThreshold[6] = {9.0f, 9.0f, 9.0f, 9.0f, 9.0f, 9.0f};
    Require(sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(fiveSpeakerArray, ambisonics | 6, fiveSpeakerThreshold, 5) == 0,
        "the five-speaker second-order threshold query failed");
    for (std::size_t speaker = 0; speaker < 5; ++speaker) Require(Near(fiveSpeakerThreshold[speaker], -0.1f), "five speakers did not decode ACN 6 at the expected gain");
    Require(fiveSpeakerThreshold[5] == 9.0f, "the five-speaker coefficient call overwrote its trailing sentinel");
    Require(sceAudioOut2SpeakerArrayDestroy(fiveSpeakerArray) == 0, "the five-speaker array was not destroyed");

    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, 0, coefficients, 4); }), "a channel without the ambisonics flag was accepted");
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, ambisonics | 36, coefficients, 4); }), "a sixth-order channel was accepted");
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, ambisonics, coefficients, 3); }), "a coefficient count other than the speaker count was accepted");
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, ambisonics, nullptr, 4); }), "null coefficients were accepted");
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, ambisonics, reinterpret_cast<float*>(0x10), 4); }), "unwritable coefficients were accepted");
    alignas(16) unsigned char notArray[512] = {};
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(notArray, ambisonics, coefficients, 4); }), "memory that holds no array was accepted");

    float speakerCoefficients[4] = {3.0f, 3.0f, 3.0f, 3.0f};
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayCoefficients(array, square[0], 0.0f, nullptr, 4, 0, 0.0f); }),
        "null speaker-array coefficients were accepted");
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayCoefficients(array, square[0], 0.0f, coefficients, 3, 0, 0.0f); }),
        "a coefficient count other than the speaker count was accepted for the speaker array");
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayCoefficients(notArray, square[0], 0.0f, coefficients, 4, 0, 0.0f); }),
        "memory that holds no array was accepted for the speaker array");
    errno = 71;
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayCoefficients(array, square[0], 0.0f, reinterpret_cast<float*>(0x10), 4, 0, 0.0f); }) && errno == 71,
        "unwritable speaker-array coefficients were accepted");
    static const float readOnlyCoefficients[4] = {3.0f, 3.0f, 3.0f, 3.0f};
    errno = 71;
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayCoefficients(array, square[0], 0.0f, const_cast<float*>(readOnlyCoefficients), 4, 0, 0.0f); }) &&
        errno == 71 && Near(readOnlyCoefficients[0], 3.0f),
        "read-only speaker-array coefficients were accepted");
    Require(sceAudioOut2GetSpeakerArrayCoefficients(array, square[0], 1.0f, speakerCoefficients, 4, 0, 0.0f) == 0,
        "the speaker-array coefficients failed");
    Require(Near(speakerCoefficients[0], 1.0f) && Near(speakerCoefficients[1], 1.0f), "the front pair is not at full gain");
    Require(Near(speakerCoefficients[2], 0.0f) && Near(speakerCoefficients[3], 0.0f), "a speaker beyond the front pair is not silent");
    const AudioOut2Position far{12345.0f, -6789.0f, 90.0f};
    Require(sceAudioOut2GetSpeakerArrayCoefficients(array, far, -2.5f, speakerCoefficients, 4, 1, 1e9f) == 0,
        "the speaker-array coefficients failed with extreme inputs");
    Require(Near(speakerCoefficients[0], 1.0f) && Near(speakerCoefficients[1], 1.0f) && Near(speakerCoefficients[2], 0.0f) &&
        Near(speakerCoefficients[3], 0.0f), "position, spread, height awareness or the downmix radius changed the coefficients");
    alignas(16) unsigned char monoMemory[512] = {};
    VbapParams mono = params;
    mono.numSpeakers = 1;
    mono.memory = monoMemory;
    AudioOut2SpeakerArrayHandle monoArray = nullptr;
    Require(sceAudioOut2SpeakerArrayCreate(&monoArray, &mono, nullptr) == 0 && monoArray == monoMemory, "a single-speaker array was not created");
    float firstCoefficient = 3.0f;
    Require(sceAudioOut2GetSpeakerArrayCoefficients(monoArray, square[0], 0.0f, &firstCoefficient, 1, 0, 0.0f) == 0,
        "the single-speaker coefficient failed");
    Require(Near(firstCoefficient, 1.0f), "the single speaker is not at full gain");

    std::puts("AudioOut2 speaker array tests passed");
    return 0;
}
