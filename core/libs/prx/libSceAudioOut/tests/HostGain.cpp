#include "prx/libSceAudioOut/include/TrophyChime.hpp"
#include "prx/libSceAudioOut/include/HostGain.hpp"

#include <cstdint>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

std::vector<std::int16_t> constantS16(std::size_t frames, unsigned channels, std::int16_t value) {
    return std::vector<std::int16_t>(frames * channels, value);
}

void s16BypassAtUnity() {
    for (const unsigned channels : {1u, 2u, 8u}) {
        std::vector<std::int16_t> samples(256 * channels);
        for (std::size_t index = 0; index < samples.size(); ++index) samples[index] = static_cast<std::int16_t>(static_cast<int>(index * 7919u % 65536u) - 32768);
        const auto before = samples;
        HostGainRamp ramp;
        require(ramp.Bypass(HostGainRamp::Unity), "a ramp at unity with a unity target bypasses");
        ramp.Apply(samples.data(), 256, channels, HostGainRamp::Unity);
        require(std::memcmp(before.data(), samples.data(), samples.size() * sizeof(std::int16_t)) == 0, "unity leaves 16-bit samples bit-identical");
        require(ramp.Current() == HostGainRamp::Unity, "bypass keeps the gain at unity");
    }
}

void s16FirstSampleOfRamp() {
    HostGainRamp ramp;
    require(ramp.Step() == 136, "a 480 frame ramp steps 136 per frame");
    auto samples = constantS16(1, 1, 10000);
    ramp.Apply(samples.data(), 1, 1, 32768);
    require(ramp.Current() == 65536 - 136, "the first frame moves one step");
    require(samples[0] == 9979, "the first frame is scaled by the first step");
}

void s16RampReachesTargetExactly() {
    HostGainRamp ramp;
    auto samples = constantS16(2000, 1, 10000);
    ramp.Apply(samples.data(), 2000, 1, 32768);
    require(ramp.Current() == 32768, "the ramp lands exactly on the target");
    std::size_t firstAtTarget = 0;
    while (firstAtTarget < samples.size() && samples[firstAtTarget] != 5000) ++firstAtTarget;
    require(firstAtTarget == 240, "the ramp takes the 241 frames its step needs");
    for (std::size_t index = firstAtTarget; index < samples.size(); ++index) require(samples[index] == 5000, "samples stay at the target after the ramp");
}

void s16RampHasNoDiscontinuity() {
    HostGainRamp ramp;
    auto samples = constantS16(2000, 1, 32000);
    ramp.Apply(samples.data(), 2000, 1, 0);
    int largest = 0;
    int previous = 32000;
    for (const auto sample : samples) {
        require(sample <= previous, "a ramp down never rises");
        largest = std::max(largest, previous - sample);
        previous = sample;
    }
    require(largest <= 67, "no step of a full-scale ramp exceeds its per-frame slope");
    require(samples.back() == 0, "the ramp ends in silence");
}

void s16RampContinuesAcrossBuffers() {
    auto whole = constantS16(3000, 2, 20000);
    HostGainRamp wholeRamp;
    wholeRamp.Apply(whole.data(), 3000, 2, 16384);
    auto split = constantS16(3000, 2, 20000);
    HostGainRamp splitRamp;
    std::size_t done = 0;
    for (const std::size_t chunk : {1u, 7u, 100u, 333u, 1u, 900u, 1658u}) {
        splitRamp.Apply(split.data() + done * 2, chunk, 2, 16384);
        done += chunk;
    }
    require(done == 3000, "the chunks cover the buffer");
    require(std::memcmp(whole.data(), split.data(), whole.size() * sizeof(std::int16_t)) == 0, "a ramp split across buffers equals the same ramp in one buffer");
    require(wholeRamp.Current() == splitRamp.Current(), "both ramps end at the same gain");
}

void s16SaturatesAboveUnity() {
    HostGainRamp ramp(1);
    auto samples = constantS16(4, 1, 30000);
    samples[1] = -30000;
    samples[2] = 8000;
    ramp.Apply(samples.data(), 4, 1, 4 * HostGainRamp::Unity);
    require(samples[0] == 32767, "a positive overshoot saturates at 32767");
    require(samples[1] == -32768, "a negative overshoot saturates at -32768");
    require(samples[2] == 32000, "a sample inside the range is scaled");
}

void s16ChannelsShareTheFrameGain() {
    for (const unsigned channels : {1u, 2u, 8u}) {
        HostGainRamp ramp;
        auto samples = constantS16(600, channels, 12345);
        ramp.Apply(samples.data(), 600, channels, 0);
        for (std::size_t frame = 0; frame < 600; ++frame) {
            for (unsigned channel = 1; channel < channels; ++channel) require(samples[frame * channels + channel] == samples[frame * channels], "every channel of a frame gets the same gain");
        }
        require(samples[599 * channels] == 0, "the last frame is silent");
    }
}

void s16SilentTargetSilencesAfterRamp() {
    HostGainRamp ramp(1);
    auto samples = constantS16(8, 2, -32768);
    ramp.Apply(samples.data(), 8, 2, 0);
    for (const auto sample : samples) require(sample == 0, "a zero gain writes zeros");
    require(!ramp.Bypass(0), "a silent target is never bypassed");
    auto again = constantS16(8, 2, 1000);
    ramp.Apply(again.data(), 8, 2, 0);
    for (const auto sample : again) require(sample == 0, "a settled silent gain stays silent");
}

void s16ReturnToUnityBypassesAgain() {
    HostGainRamp ramp;
    auto samples = constantS16(2000, 2, 9000);
    ramp.Apply(samples.data(), 2000, 2, 0);
    auto back = constantS16(2000, 2, 9000);
    ramp.Apply(back.data(), 2000, 2, HostGainRamp::Unity);
    require(ramp.Current() == HostGainRamp::Unity, "the ramp returns to exactly unity");
    require(ramp.Bypass(HostGainRamp::Unity), "once back at unity the stream bypasses again");
    auto steady = constantS16(64, 2, 9000);
    const auto before = steady;
    ramp.Apply(steady.data(), 64, 2, HostGainRamp::Unity);
    require(steady == before, "samples after the return are bit-identical");
}

void s16RoundsHalfUp() {
    HostGainRamp ramp(1);
    auto samples = constantS16(4, 1, 1);
    samples[1] = 3;
    samples[2] = -1;
    samples[3] = -3;
    ramp.Apply(samples.data(), 4, 1, 32768);
    require(samples[0] == 1 && samples[1] == 2, "a half rounds up for positive samples");
    require(samples[2] == 0 && samples[3] == -1, "a half rounds toward positive for negative samples");
}

void s16RampUpLandsExactly() {
    HostGainRamp ramp;
    auto silence = constantS16(1000, 1, 0);
    ramp.Apply(silence.data(), 1000, 1, 0);
    require(ramp.Current() == 0, "the ramp reached silence");
    auto samples = constantS16(2000, 1, 10000);
    ramp.Apply(samples.data(), 2000, 1, HostGainRamp::Unity);
    require(ramp.Current() == HostGainRamp::Unity, "a ramp up lands exactly on unity");
    int previous = 0;
    int largest = 0;
    for (const auto sample : samples) {
        require(sample >= previous, "a ramp up never falls");
        largest = std::max(largest, sample - previous);
        previous = sample;
    }
    require(largest <= 22, "no step of a ramp up exceeds its per-frame slope");
    require(samples.back() == 10000, "samples return to the title's own values");
}

void s16SettledGainScalesEveryValue() {
    for (const std::uint32_t target : {0u, 1u, 32768u, 65535u, 65536u, 262144u, UINT32_MAX}) {
        for (const unsigned channels : {1u, 2u, 8u}) {
            HostGainRamp ramp(0);
            ramp.Apply(static_cast<std::int16_t*>(nullptr), 65536, 0, target);
            require(ramp.Current() == target, "a ramp with no channels still reaches its target");
            std::vector<std::int16_t> samples(65536);
            for (std::size_t index = 0; index < samples.size(); ++index) samples[index] = static_cast<std::int16_t>(static_cast<int>(index) - 32768);
            ramp.Apply(samples.data(), samples.size() / channels, channels, target);
            for (std::size_t index = 0; index < samples.size(); ++index) {
                const double scaled = std::floor((static_cast<double>(static_cast<int>(index) - 32768) * target + 32768.0) / 65536.0);
                const auto expected = static_cast<std::int16_t>(std::clamp(scaled, -32768.0, 32767.0));
                require(samples[index] == expected, "settled gain preserves rounding and saturation for every 16-bit input");
            }
            require(ramp.Current() == target, "a settled buffer leaves the gain unchanged");
        }
    }
}

void f32SettledGainPreservesSpecialValues() {
    HostGainRamp ramp(0);
    ramp.Apply(static_cast<float*>(nullptr), 1, 0, 32768);
    const auto infinity = std::numeric_limits<float>::infinity();
    float samples[]{infinity, -infinity, std::numeric_limits<float>::quiet_NaN(), 0.0f, -0.0f, 0.75f, -0.75f, std::numeric_limits<float>::min()};
    ramp.Apply(samples, 4, 2, 32768);
    require(samples[0] == infinity && samples[1] == -infinity && std::isnan(samples[2]), "settled nonzero float gain preserves nonfinite samples");
    require(samples[3] == 0.0f && !std::signbit(samples[3]) && samples[4] == 0.0f && std::signbit(samples[4]), "settled nonzero gain preserves signed zeros");
    require(samples[5] == 0.375f && samples[6] == -0.375f && samples[7] == std::numeric_limits<float>::min() / 2, "settled float gain scales finite and subnormal results");
    ramp.Apply(static_cast<float*>(nullptr), 1, 0, 0);
    ramp.Apply(samples, 4, 2, 0);
    for (const auto sample : samples) require(sample == 0.0f && !std::signbit(sample), "settled mute replaces every input with positive zero");
}

std::vector<float> constantF32(std::size_t frames, unsigned channels, float value) {
    return std::vector<float>(frames * channels, value);
}

void f32BypassAtUnity() {
    for (const unsigned channels : {1u, 2u, 8u}) {
        std::vector<float> samples(256 * channels);
        for (std::size_t index = 0; index < samples.size(); ++index) samples[index] = static_cast<float>(static_cast<int>(index % 2001) - 1000) / 777.0f;
        const auto before = samples;
        HostGainRamp ramp;
        ramp.Apply(samples.data(), 256, channels, HostGainRamp::Unity);
        require(std::memcmp(before.data(), samples.data(), samples.size() * sizeof(float)) == 0, "unity leaves float samples bit-identical");
    }
}

void f32FirstSampleAndLanding() {
    HostGainRamp ramp;
    auto samples = constantF32(2000, 1, 1.0f);
    ramp.Apply(samples.data(), 2000, 1, 32768);
    require(samples[0] == static_cast<float>(65536 - 136) / 65536.0f, "the first float frame is scaled by the first step");
    require(samples[240] == 0.5f && samples[239] != 0.5f, "the float ramp lands on the target at the same frame as the 16-bit one");
    require(samples.back() == 0.5f, "float samples stay at the target after the ramp");
}

void f32RampHasNoDiscontinuity() {
    HostGainRamp ramp;
    auto samples = constantF32(1000, 2, 1.0f);
    ramp.Apply(samples.data(), 1000, 2, 0);
    float previous = 1.0f;
    for (std::size_t frame = 0; frame < 1000; ++frame) {
        require(samples[frame * 2] == samples[frame * 2 + 1], "both channels get the same gain");
        require(previous - samples[frame * 2] <= 136.0f / 65536.0f + 1e-6f, "no float step exceeds the ramp slope");
        require(samples[frame * 2] <= previous, "a float ramp down never rises");
        previous = samples[frame * 2];
    }
    require(previous == 0.0f, "the float ramp ends in silence");
}

void f32RampContinuesAcrossBuffers() {
    auto whole = constantF32(3000, 8, 0.75f);
    HostGainRamp wholeRamp;
    wholeRamp.Apply(whole.data(), 3000, 8, 16384);
    auto split = constantF32(3000, 8, 0.75f);
    HostGainRamp splitRamp;
    std::size_t done = 0;
    for (const std::size_t chunk : {5u, 1u, 480u, 481u, 2033u}) {
        splitRamp.Apply(split.data() + done * 8, chunk, 8, 16384);
        done += chunk;
    }
    require(done == 3000, "the float chunks cover the buffer");
    require(std::memcmp(whole.data(), split.data(), whole.size() * sizeof(float)) == 0, "a float ramp split across buffers equals the same ramp in one buffer");
}

void f32MuteSilencesNonfiniteSamples() {
    HostGainRamp ramp(1);
    const auto infinity = std::numeric_limits<float>::infinity();
    float samples[]{infinity, -infinity, std::numeric_limits<float>::quiet_NaN(), 0.75f};
    ramp.Apply(samples, 2, 2, 0);
    for (float sample : samples) require(sample == 0.0f, "zero gain silences every float channel");
}

void f32DoesNotClamp() {
    HostGainRamp ramp(1);
    auto samples = constantF32(2, 1, 0.75f);
    ramp.Apply(samples.data(), 2, 1, 4 * HostGainRamp::Unity);
    require(samples[0] == 1.5f && samples[1] == 2.25f, "float samples above one are left for the device to clip");
}

void mixedFormatsFollowReversalsAndZeroFrameBoundaries() {
    HostGainRamp ramp(4);
    std::int16_t firstDown[]{16384, -16384};
    ramp.Apply(firstDown, 1, 2, 0);
    require(ramp.Current() == 49152, "the first frame moves down by one step");

    float zeroFrame[]{0.25f, -0.25f};
    ramp.Apply(zeroFrame, 0, 2, HostGainRamp::Unity);
    require(ramp.Current() == 49152, "a zero-frame target change does not advance the ramp");

    float secondDown[]{0.25f, -0.25f};
    ramp.Apply(secondDown, 1, 2, 0);
    require(ramp.Current() == 32768, "the second frame reaches half gain");
    std::int16_t firstUp[]{16384, -16384};
    ramp.Apply(firstUp, 1, 2, HostGainRamp::Unity);
    require(ramp.Current() == 49152, "reversing direction advances from the current gain");
    float secondUp[]{0.25f, -0.25f};
    ramp.Apply(secondUp, 1, 2, HostGainRamp::Unity);
    require(ramp.Current() == HostGainRamp::Unity, "the reversed ramp lands exactly at unity");
    require(ramp.Bypass(HostGainRamp::Unity), "unity bypass returns after the reversal");

    require(firstDown[0] == 12288 && firstDown[1] == -12288, "S16 samples use the first down-ramp gain and rounding");
    require(secondDown[0] == 0.125f && secondDown[1] == -0.125f, "float samples use the second down-ramp gain");
    require(firstUp[0] == 12288 && firstUp[1] == -12288, "S16 samples use the first up-ramp gain and rounding");
    require(secondUp[0] == 0.25f && secondUp[1] == -0.25f, "float samples use the final unity gain");
}

void splitGainReversalsPreserveBoundaryBehavior() {
    HostGainRamp split(4);
    std::int16_t down[]{16384, -16384, 16384, -16384};
    split.Apply(down, 2, 2, 0);
    float up[]{0.25f, -0.25f, 0.25f, -0.25f};
    split.Apply(up, 2, 2, HostGainRamp::Unity);
    require(split.Current() == HostGainRamp::Unity, "split blocks preserve the same reversal sequence");
    require(down[0] == 12288 && down[2] == 8192, "split S16 frames use the expected gains");
    require(up[0] == 0.1875f && up[2] == 0.25f, "split float frames use the expected gains");

    HostGainRamp shortDistance(4);
    shortDistance.Apply(static_cast<std::int16_t*>(nullptr), 0, 0, HostGainRamp::Unity - 1);
    require(shortDistance.Current() == HostGainRamp::Unity, "a zero-frame short-distance target does not advance");
    std::int16_t oneFrame[]{16384};
    shortDistance.Apply(oneFrame, 1, 1, HostGainRamp::Unity - 1);
    require(shortDistance.Current() == HostGainRamp::Unity - 1, "a target less than one step away lands exactly");
}

void filterPassesTheTitleBufferAtUnity() {
    std::vector<std::int16_t> title = constantS16(64, 2, 4321);
    std::vector<std::uint8_t> scratch;
    HostGainRamp ramp;
    const void* out = HostGainFilter(ramp, HostGainRamp::Unity, title.data(), false, 64, 2, scratch);
    require(out == title.data(), "at unity the filter returns the title's own pointer");
    require(scratch.empty(), "at unity the filter copies nothing");
    std::vector<float> titleFloat = constantF32(64, 8, 0.25f);
    out = HostGainFilter(ramp, HostGainRamp::Unity, titleFloat.data(), true, 64, 8, scratch);
    require(out == titleFloat.data() && scratch.empty(), "the same holds for float");
}

void filterLeavesTheTitleBufferUntouched() {
    std::vector<std::int16_t> title = constantS16(64, 2, 4321);
    const auto before = title;
    std::vector<std::uint8_t> scratch;
    HostGainRamp ramp(1);
    const void* out = HostGainFilter(ramp, 0, title.data(), false, 64, 2, scratch);
    require(out == scratch.data(), "a changed gain returns the scratch copy");
    require(title == before, "the title's buffer is never written");
    const auto* result = static_cast<const std::int16_t*>(out);
    for (std::size_t index = 0; index < title.size(); ++index) require(result[index] == 0, "the copy is silent");
}

void filterWorksInPlaceOnTheScratchBuffer() {
    std::vector<std::uint8_t> scratch(64 * 2 * sizeof(float));
    auto* floats = reinterpret_cast<float*>(scratch.data());
    for (std::size_t index = 0; index < 128; ++index) floats[index] = 1.0f;
    HostGainRamp ramp(1);
    const void* out = HostGainFilter(ramp, 0, scratch.data(), true, 64, 2, scratch);
    require(out == scratch.data(), "in place keeps the scratch pointer");
    for (std::size_t index = 0; index < 128; ++index) require(floats[index] == 0.0f, "in place applies the gain");
}

}

int main() try {
    s16BypassAtUnity();
    s16FirstSampleOfRamp();
    s16RampReachesTargetExactly();
    s16RampHasNoDiscontinuity();
    s16RampContinuesAcrossBuffers();
    s16SaturatesAboveUnity();
    s16ChannelsShareTheFrameGain();
    s16SilentTargetSilencesAfterRamp();
    s16ReturnToUnityBypassesAgain();
    s16RoundsHalfUp();
    s16RampUpLandsExactly();
    s16SettledGainScalesEveryValue();
    f32SettledGainPreservesSpecialValues();
    f32BypassAtUnity();
    f32FirstSampleAndLanding();
    f32RampHasNoDiscontinuity();
    f32RampContinuesAcrossBuffers();
    f32MuteSilencesNonfiniteSamples();
    f32DoesNotClamp();
    mixedFormatsFollowReversalsAndZeroFrameBoundaries();
    splitGainReversalsPreserveBoundaryBehavior();
    TrophyChime chime;
    std::vector<float> stereo(96000);
    chime.Play();
    chime.Mix(&stereo, stereo.data(), 48000, 48000, 2);
    require(*std::max_element(stereo.begin(), stereo.end()) > 0.08f, "the bell is audible");
    auto other = constantS16(16000, 1, 0);
    chime.Mix(&other, other.data(), 16000, 16000, 1);
    require(*std::max_element(other.begin(), other.end()) == 0, "only one stream plays the bell");
    chime.Mix(&stereo, stereo.data(), 48000, 48000, 2);
    require(!chime.Active(), "the bell stops");
    chime.Play();
    chime.Mix(&other, other.data(), 16000, 16000, 1);
    require(*std::max_element(other.begin(), other.end()) > 2000, "a later notice plays on integer output");
    std::vector<float> loud(96000, 0.99f);
    chime.Play();
    chime.Mix(&loud, loud.data(), 48000, 48000, 2);
    require(*std::max_element(loud.begin(), loud.end()) == 1.0f && *std::min_element(loud.begin(), loud.end()) < 0.99f, "the bell stays within full scale on a loud float stream");
    auto loudS16 = constantS16(48000, 1, 32700);
    chime.Play();
    chime.Mix(&loudS16, loudS16.data(), 48000, 48000, 1);
    require(*std::max_element(loudS16.begin(), loudS16.end()) == 32767 && *std::min_element(loudS16.begin(), loudS16.end()) > 0, "the bell wrapped a loud integer stream");
    std::vector<float> surround(8 * 4800);
    chime.Play();
    chime.Mix(&surround, surround.data(), 48000, 4800, 8);
    bool front = false;
    for (std::size_t i = 0; i < surround.size(); ++i) {
        if (i % 8 < 2) front = front || surround[i] != 0;
        else require(surround[i] == 0, "the bell reached a channel other than front left and right");
    }
    require(front, "the bell is missing from the front channels");
    TrophyChime idle;
    std::vector<float> untouched(960, 0.25f);
    idle.Mix(&untouched, untouched.data(), 48000, 480, 2);
    require(untouched == std::vector<float>(960, 0.25f), "an idle bell changed the stream");
    filterPassesTheTitleBufferAtUnity();
    filterLeavesTheTitleBufferUntouched();
    filterWorksInPlaceOnTheScratchBuffer();
    std::puts("host gain tests passed");
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
