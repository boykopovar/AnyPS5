#include "AudioOut2PadMix.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>

static constexpr float DEFAULT_PAD_SPEAKER_FALLBACK_GAIN = 1.0f;
static constexpr float PAD_SPEAKER_FALLBACK_MIN_DB = -60.0f;
static constexpr float PAD_SPEAKER_FALLBACK_MAX_DB = 0.0f;

static bool IsAsciiSpace(char value) {
    return value == ' ' || value == '\t' || value == '\n' || value == '\r' || value == '\f' || value == '\v';
}

static bool WordEquals(const char* first, const char* last, const char* word) {
    const auto length = static_cast<std::size_t>(last - first);
    if (std::strlen(word) != length) return false;
    for (std::size_t index = 0; index < length; index++) {
        const char value = first[index] >= 'A' && first[index] <= 'Z' ? static_cast<char>(first[index] + ('a' - 'A')) : first[index];
        if (value != word[index]) return false;
    }
    return true;
}

static bool IsMutedText(const char* text) {
    while (IsAsciiSpace(*text)) text++;
    const char* end = text + std::strlen(text);
    while (end > text && IsAsciiSpace(end[-1])) end--;
    return WordEquals(text, end, "mute") || WordEquals(text, end, "off") || WordEquals(text, end, "-inf");
}

float AudioPadSpeakerFallbackGainFrom(const char* dbText) {
    if (dbText == nullptr) return DEFAULT_PAD_SPEAKER_FALLBACK_GAIN;
    const char* const text = dbText;
    while (IsAsciiSpace(*dbText)) dbText++;
    if (IsMutedText(dbText)) return 0.0f;
    const char* end = dbText + std::strlen(dbText);
    while (end > dbText && IsAsciiSpace(end[-1])) end--;
    const char* number = dbText;
    if (number < end && *number == '+') number++;
    double db = 0.0;
    const auto parsed = std::from_chars(number, end, db, std::chars_format::general);
    if (number == end || parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(db) || db < PAD_SPEAKER_FALLBACK_MIN_DB || db > PAD_SPEAKER_FALLBACK_MAX_DB) {
        throw std::runtime_error(std::string(AUDIO_PAD_SPEAKER_FALLBACK_ENV) + '=' + text + ": expected mute, off, -inf or a number of dB from -60 to 0");
    }
    return static_cast<float>(std::pow(10.0, db / 20.0));
}

float AudioPadSpeakerFallbackGain() {
    return AudioPadSpeakerFallbackGainFrom(std::getenv(AUDIO_PAD_SPEAKER_FALLBACK_ENV));
}

AudioOut2Route AudioOut2RouteForPort(std::uint16_t type, std::uint32_t channels) {
    if (type == AUDIO_OUT2_PORT_TYPE_PAD_SPEAKER && (channels == 1 || channels == 2)) return AudioOut2Route::PadSpeaker;
    if (type == AUDIO_OUT2_PORT_TYPE_PAD_VIBRATION && (channels == 1 || channels == 2)) return AudioOut2Route::PadVibration;
    return AudioOut2Route::Main;
}

bool AudioOut2IsPadAudioDevice(const char* name) {
    if (name == nullptr) return false;
    constexpr char needle[] = "dualsense";
    constexpr std::size_t length = sizeof(needle) - 1;
    for (const char* start = name; *start != '\0'; start++) {
        std::size_t matched = 0;
        while (matched < length && start[matched] != '\0' && (start[matched] | 0x20) == needle[matched]) matched++;
        if (matched == length) return true;
    }
    return false;
}

void AudioOut2AccumulatePadFrame(AudioOut2Route route, const float* in, std::uint32_t channels, const float* volume, float* pad) {
    if (route == AudioOut2Route::Main || (channels != 1 && channels != 2)) throw std::invalid_argument("AudioOut2AccumulatePadFrame: the port does not play on the controller");
    if (in == nullptr || volume == nullptr || pad == nullptr) throw std::invalid_argument("AudioOut2AccumulatePadFrame: null audio buffer");
    const auto left = route == AudioOut2Route::PadSpeaker ? AUDIO_OUT2_PAD_SPEAKER_LEFT : AUDIO_OUT2_PAD_VIBRATION_LEFT;
    const auto right = route == AudioOut2Route::PadSpeaker ? AUDIO_OUT2_PAD_SPEAKER_RIGHT : AUDIO_OUT2_PAD_VIBRATION_RIGHT;
    const auto rightSource = channels == 2 ? 1u : 0u;
    const auto sanitize = [](float value) { return std::isfinite(value) ? value : 0.0f; };
    const auto saturate = [](float value) { return std::isfinite(value) ? value : std::copysign(std::numeric_limits<float>::max(), value); };
    const auto accumulateChannel = [&](std::uint32_t sourceIndex, std::uint32_t padIndex) {
        const float product = saturate(sanitize(in[sourceIndex]) * sanitize(volume[sourceIndex]));
        pad[padIndex] = saturate(sanitize(pad[padIndex]) + product);
    };
    accumulateChannel(0, left);
    accumulateChannel(rightSource, right);
}

void AudioOut2FinishPadMix(float* out, std::uint32_t frames) {
    if (frames == 0) return;
    if (out == nullptr) throw std::invalid_argument("AudioOut2FinishPadMix: null output buffer");
    const auto samples = static_cast<std::size_t>(frames) * AUDIO_OUT2_PAD_CHANNELS;
    for (std::size_t index = 0; index < samples; index++) {
        const auto sample = std::isfinite(out[index]) ? out[index] : 0.0f;
        out[index] = std::clamp(sample, -1.0f, 1.0f);
    }
}

std::array<std::uint8_t, 2> AudioOut2RumbleFromPadFrames(const float* pad, std::uint32_t frames) {
    std::array<std::uint8_t, 2> result{};
    if (pad == nullptr || frames == 0) return result;
    std::array<double, 2> energy{};
    for (std::uint32_t frame = 0; frame < frames; ++frame) {
        for (std::uint32_t channel = 0; channel < energy.size(); ++channel) {
            const auto sample = pad[static_cast<std::size_t>(frame) * AUDIO_OUT2_PAD_CHANNELS + AUDIO_OUT2_PAD_VIBRATION_LEFT + channel];
            energy[channel] += std::isfinite(sample) ? static_cast<double>(sample) * sample : 0.0;
        }
    }
    for (std::uint32_t channel = 0; channel < 2; ++channel) {
        const auto rms = std::sqrt(energy[channel] / frames);
        if (rms >= 0.01) result[channel] = static_cast<std::uint8_t>(std::lround(std::min(1.0, rms * 2.0) * 255));
    }
    return result;
}

AudioOut2PadLayout AudioOut2PadLayoutForDriver(const char* driver) {
    AudioOut2PadLayout layout;
    if (driver != nullptr && std::strcmp(driver, "pulseaudio") == 0) {
        layout.channels = AUDIO_OUT2_PAD_DEVICE_CHANNELS_MAX;
        layout.position[AUDIO_OUT2_PAD_VIBRATION_LEFT] = 4;
        layout.position[AUDIO_OUT2_PAD_VIBRATION_RIGHT] = 5;
    }
    return layout;
}

void AudioOut2WritePadFrames(const float* pad, const AudioOut2PadLayout& layout, float* out, std::uint32_t frames, unsigned vibrationPercent) {
    if (layout.channels < AUDIO_OUT2_PAD_CHANNELS) throw std::invalid_argument("AudioOut2WritePadFrames: layout must have at least 4 channels");
    for (std::uint32_t channel = 0; channel < AUDIO_OUT2_PAD_CHANNELS; channel++) {
        if (layout.position[channel] >= layout.channels) throw std::invalid_argument("AudioOut2WritePadFrames: channel position out of bounds");
        for (std::uint32_t previous = 0; previous < channel; previous++) {
            if (layout.position[channel] == layout.position[previous]) throw std::invalid_argument("AudioOut2WritePadFrames: channel positions must be unique");
        }
    }
    if (frames == 0) return;
    if (pad == nullptr || out == nullptr) throw std::invalid_argument("AudioOut2WritePadFrames: null audio buffer");
    std::fill(out, out + static_cast<std::size_t>(frames) * layout.channels, 0.0f);
    const bool scaled = vibrationPercent < 100;
    const float gain = static_cast<float>(vibrationPercent) / 100.0f;
    for (std::uint32_t frame = 0; frame < frames; frame++) {
        for (std::uint32_t channel = 0; channel < AUDIO_OUT2_PAD_CHANNELS; channel++) {
            const auto sample = pad[static_cast<std::size_t>(frame) * AUDIO_OUT2_PAD_CHANNELS + channel];
            const auto finiteSample = std::isfinite(sample) ? sample : 0.0f;
            if (scaled && (channel == AUDIO_OUT2_PAD_VIBRATION_LEFT || channel == AUDIO_OUT2_PAD_VIBRATION_RIGHT)) {
                if (vibrationPercent != 0) {
                    const auto scaledSample = finiteSample * gain;
                    out[static_cast<std::size_t>(frame) * layout.channels + layout.position[channel]] = std::isfinite(scaledSample) ? scaledSample : 0.0f;
                }
                continue;
            }
            out[static_cast<std::size_t>(frame) * layout.channels + layout.position[channel]] = finiteSample;
        }
    }
}
