#include "prx/libSceOpusDec/include/Api.hpp"
#include "prx/libSceOpusDec/include/InventoryExports.hpp"
#include <opus_multistream.h>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr int ErrorBase = static_cast<int>(0x81740000u);

void Require(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "guest_opus_multistream_dec check failed at line %d\n", line);
        std::abort();
    }
}

#define REQUIRE(condition) Require((condition), __LINE__)

double ChannelRms(const std::vector<float>& pcm, int channels, int channel, int skipSamples) {
    const int frames = static_cast<int>(pcm.size()) / channels;
    double sum = 0.0;
    int count = 0;
    for (int i = skipSamples; i < frames; ++i) {
        const double sample = pcm[static_cast<std::size_t>(i) * static_cast<std::size_t>(channels) + static_cast<std::size_t>(channel)];
        sum += sample * sample;
        ++count;
    }
    return count > 0 ? std::sqrt(sum / count) : 0.0;
}

std::vector<std::vector<std::uint8_t>> EncodeSurroundFrames(int sampleRate, int channels, int frameSamples, int frames, const std::vector<double>& amplitudes) {
    int streams = 0;
    int coupled = 0;
    unsigned char mapping[2]{};
    int error = OPUS_OK;
    OpusMSEncoder* encoder = opus_multistream_surround_encoder_create(sampleRate, channels, 0, &streams, &coupled, mapping, OPUS_APPLICATION_AUDIO, &error);
    REQUIRE(encoder != nullptr && error == OPUS_OK);
    REQUIRE(streams == 1 && coupled == channels - 1);

    std::vector<std::vector<std::uint8_t>> packets;
    for (int f = 0; f < frames; ++f) {
        std::vector<std::int16_t> pcm(static_cast<std::size_t>(frameSamples) * static_cast<std::size_t>(channels));
        for (int i = 0; i < frameSamples; ++i) {
            const int sampleIndex = f * frameSamples + i;
            for (int ch = 0; ch < channels; ++ch) {
                const double angle = 2.0 * 3.14159265358979323846 * 440.0 * sampleIndex / sampleRate;
                pcm[static_cast<std::size_t>(i) * static_cast<std::size_t>(channels) + static_cast<std::size_t>(ch)] =
                    static_cast<std::int16_t>(std::sin(angle) * amplitudes[static_cast<std::size_t>(ch)]);
            }
        }
        std::vector<std::uint8_t> packet(4096);
        const int encoded = opus_multistream_encode(encoder, pcm.data(), frameSamples, packet.data(), static_cast<opus_int32>(packet.size()));
        REQUIRE(encoded > 0);
        packet.resize(static_cast<std::size_t>(encoded));
        packets.push_back(std::move(packet));
    }
    opus_multistream_encoder_destroy(encoder);
    return packets;
}

template <typename Fn>
bool ThrowsRuntimeError(Fn&& fn) {
    try {
        fn();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

struct Layout {
    const char* name;
    std::uint32_t family;
    int streams;
    int coupled;
    std::vector<std::uint8_t> mapping;
    bool passMapping = true;
};

constexpr int EncodedRate = 48000;
constexpr int EncodedFrame = 960;
constexpr double Pi = 3.14159265358979323846;

double ToneFrequency(int codedChannel) { return 300.0 + 250.0 * codedChannel; }

std::vector<std::vector<std::uint8_t>> EncodeTones(int streams, int coupled, int frames) {
    const int channels = streams + coupled;
    std::vector<unsigned char> identity(static_cast<std::size_t>(channels));
    for (int channel = 0; channel < channels; ++channel) identity[static_cast<std::size_t>(channel)] = static_cast<unsigned char>(channel);
    int error = OPUS_OK;
    std::unique_ptr<OpusMSEncoder, void (*)(OpusMSEncoder*)> encoder(
        opus_multistream_encoder_create(EncodedRate, channels, streams, coupled, identity.data(), OPUS_APPLICATION_AUDIO, &error), opus_multistream_encoder_destroy);
    REQUIRE(encoder && error == OPUS_OK);
    std::vector<std::vector<std::uint8_t>> packets;
    for (int frame = 0; frame < frames; ++frame) {
        std::vector<float> pcm(static_cast<std::size_t>(EncodedFrame * channels));
        for (int sample = 0; sample < EncodedFrame; ++sample)
            for (int channel = 0; channel < channels; ++channel)
                pcm[static_cast<std::size_t>(sample * channels + channel)] = static_cast<float>(0.4 * std::sin(2.0 * Pi * ToneFrequency(channel) * (frame * EncodedFrame + sample) / EncodedRate));
        std::vector<std::uint8_t> packet(8011);
        const int bytes = opus_multistream_encode_float(encoder.get(), pcm.data(), EncodedFrame, packet.data(), static_cast<opus_int32>(packet.size()));
        REQUIRE(bytes > 0);
        packet.resize(static_cast<std::size_t>(bytes));
        packets.push_back(std::move(packet));
    }
    return packets;
}

int LoudestTone(const std::vector<float>& pcm, int channels, int channel, int codedChannels, int rate) {
    int loudest = -1;
    double loudestPower = 1.0;
    for (int coded = 0; coded < codedChannels; ++coded) {
        double real = 0.0;
        double imaginary = 0.0;
        for (std::size_t sample = 0; sample * static_cast<std::size_t>(channels) < pcm.size(); ++sample) {
            const double angle = 2.0 * Pi * ToneFrequency(coded) * static_cast<double>(sample) / rate;
            const double value = pcm[sample * static_cast<std::size_t>(channels) + static_cast<std::size_t>(channel)];
            real += value * std::cos(angle);
            imaginary += value * std::sin(angle);
        }
        const double power = real * real + imaginary * imaginary;
        if (power > loudestPower) {
            loudestPower = power;
            loudest = coded;
        }
    }
    return loudest;
}

void CheckLayout(const Layout& layout, const std::uint32_t* context, int rate) {
    const int channels = static_cast<int>(layout.mapping.size());
    const int codedChannels = layout.streams + layout.coupled;
    const int frame = EncodedFrame * rate / EncodedRate;
    const std::uint8_t* mapping = layout.passMapping ? layout.mapping.data() : nullptr;
    std::vector<std::uint8_t> state(0x290);
    std::vector<std::uint8_t> floatState(0x290);
    REQUIRE(sceOpusMultistreamDecCreateEx(context, state.data(), rate, static_cast<std::uint32_t>(channels), layout.family, static_cast<std::uint32_t>(layout.streams), static_cast<std::uint32_t>(layout.coupled), mapping) == 0);
    REQUIRE(sceOpusMultistreamDecCreate(floatState.data(), rate, static_cast<std::uint32_t>(channels), layout.family, static_cast<std::uint32_t>(layout.streams), static_cast<std::uint32_t>(layout.coupled), mapping) == 0);
    std::vector<std::unique_ptr<OpusMSDecoder, void (*)(OpusMSDecoder*)>> references;
    for (int index = 0; index < 2; ++index) {
        int error = OPUS_OK;
        references.emplace_back(opus_multistream_decoder_create(rate, channels, layout.streams, layout.coupled, layout.mapping.data(), &error), opus_multistream_decoder_destroy);
        REQUIRE(references.back() && error == OPUS_OK);
    }
    const std::size_t samples = static_cast<std::size_t>(frame) * static_cast<std::size_t>(channels);
    std::vector<std::int16_t> pcm(samples), expected(samples);
    std::vector<float> floats(samples), expectedFloats(samples), heard;
    const auto compare = [&](const std::uint8_t* data, std::size_t bytes) {
        REQUIRE(opus_multistream_decode(references[0].get(), data, static_cast<opus_int32>(bytes), expected.data(), frame, 0) == frame);
        REQUIRE(opus_multistream_decode_float(references[1].get(), data, static_cast<opus_int32>(bytes), expectedFloats.data(), frame, 0) == frame);
        REQUIRE(sceOpusMultistreamDecDecode(state.data(), data, static_cast<std::uint32_t>(bytes), pcm.data(), static_cast<std::int32_t>(samples * sizeof(std::int16_t))) == static_cast<int>(samples * sizeof(std::int16_t)));
        REQUIRE(sceOpusMultistreamDecDecodeFloat(floatState.data(), data, static_cast<std::uint32_t>(bytes), floats.data(), static_cast<std::int32_t>(samples * sizeof(float))) == static_cast<int>(samples * sizeof(float)));
        if (pcm != expected || floats != expectedFloats) throw std::runtime_error("PCM differs from libopus");
        for (const bool usesFloat : {false, true}) {
            opus_uint32 range = 0;
            std::int32_t reported = 0;
            REQUIRE(opus_multistream_decoder_ctl(references[usesFloat ? 1 : 0].get(), OPUS_GET_FINAL_RANGE(&range)) == OPUS_OK);
            REQUIRE(sceOpusMultistreamDecCtl(usesFloat ? floatState.data() : state.data(), OPUS_GET_FINAL_RANGE_REQUEST, &reported) == 0 && static_cast<opus_uint32>(reported) == range);
        }
    };
    const auto packets = EncodeTones(layout.streams, layout.coupled, 8);
    for (std::size_t index = 0; index < packets.size(); ++index) {
        compare(packets[index].data(), packets[index].size());
        if (index >= 3) heard.insert(heard.end(), floats.begin(), floats.end());
    }
    for (int channel = 0; channel < channels; ++channel) {
        const int source = layout.mapping[static_cast<std::size_t>(channel)];
        const int tone = LoudestTone(heard, channels, channel, codedChannels, rate);
        if (tone != (source == 255 ? -1 : source))
            throw std::runtime_error("channel " + std::to_string(channel) + " plays coded channel " + std::to_string(tone) + ", not " + std::to_string(source));
    }
    compare(nullptr, 0);
    compare(packets.front().data(), packets.front().size());
    REQUIRE(sceOpusMultistreamDecDestroy(state.data()) == 0 && sceOpusMultistreamDecDestroy(floatState.data()) == 0);
}

void CheckLayouts(const std::uint32_t* context) {
    const std::vector<Layout> layouts{
        {"mono", 0, 1, 0, {0}},
        {"stereo", 0, 1, 1, {0, 1}},
        {"stereo without a table", 0, 1, 1, {0, 1}, false},
        {"swapped stereo", 255, 1, 1, {1, 0}},
        {"two mono streams", 255, 2, 0, {0, 1}},
        {"one stream on two channels", 255, 1, 0, {0, 0}},
        {"silent middle channel", 255, 2, 0, {1, 255, 0}},
        {"5.1", 1, 4, 2, {0, 4, 1, 2, 3, 5}},
        {"7.1", 1, 5, 3, {0, 6, 1, 2, 3, 4, 5, 7}},
        {"twelve channels", 255, 8, 4, {11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0}},
    };
    bool passed = true;
    for (const Layout& layout : layouts) {
        for (const int rate : {48000, 16000}) {
            try {
                CheckLayout(layout, context, rate);
            } catch (const std::exception& failure) {
                std::fprintf(stderr, "%s at %d Hz: %s\n", layout.name, rate, failure.what());
                passed = false;
            }
        }
    }
    REQUIRE(passed);
}

void CheckMappingArguments(const std::uint32_t* context) {
    std::vector<std::uint8_t> state(0x290);
    const std::array<std::uint8_t, 12> identity{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    const std::array<std::uint8_t, 6> beyond{0, 4, 1, 2, 3, 6};
    const auto create = [&](std::uint32_t channels, std::uint32_t family, std::uint32_t streams, std::uint32_t coupled, const std::uint8_t* mapping) {
        return sceOpusMultistreamDecCreateEx(context, state.data(), 48000, channels, family, streams, coupled, mapping);
    };
    REQUIRE(create(6, 1, 4, 2, beyond.data()) == ErrorBase + 0x18);
    REQUIRE(sceOpusMultistreamDecCreate(state.data(), 48000, 6, 1, 4, 2, beyond.data()) == ErrorBase + 0x18);
    REQUIRE(ThrowsRuntimeError([&] { create(2, 2, 1, 1, identity.data()); }));
    REQUIRE(ThrowsRuntimeError([&] { create(2, 0, 2, 0, identity.data()); }));
    REQUIRE(ThrowsRuntimeError([&] { create(6, 0, 4, 2, identity.data()); }));
    REQUIRE(ThrowsRuntimeError([&] { create(9, 1, 9, 0, identity.data()); }));
    REQUIRE(ThrowsRuntimeError([&] { create(6, 1, 4, 2, nullptr); }));
    REQUIRE(ThrowsRuntimeError([&] { create(2, 255, 1, 1, reinterpret_cast<const std::uint8_t*>(0x10)); }));
    REQUIRE(sceOpusMultistreamDecDestroy(state.data()) == ErrorBase + 1);
}

void CheckTimeouts(const std::uint32_t* context) {
    constexpr int frame = 960;
    constexpr unsigned char mapping[2]{0, 1};
    std::vector<std::uint8_t> state(0x290);
    std::vector<std::uint8_t> floatState(0x290);
    REQUIRE(sceOpusMultistreamDecCreateEx(context, state.data(), 48000, 2, 0, 1, 1, nullptr) == 0);
    REQUIRE(sceOpusMultistreamDecCreateEx(context, floatState.data(), 48000, 2, 0, 1, 1, nullptr) == 0);
    int error = OPUS_OK;
    OpusMSDecoder* reference = opus_multistream_decoder_create(48000, 2, 1, 1, mapping, &error);
    OpusMSDecoder* floatReference = opus_multistream_decoder_create(48000, 2, 1, 1, mapping, &error);
    REQUIRE(reference != nullptr && floatReference != nullptr);
    std::vector<std::int16_t> pcm(frame * 2), expected(frame * 2);
    std::vector<float> floats(frame * 2), expectedFloats(frame * 2);
    const int pcmBytes = static_cast<int>(pcm.size() * sizeof(std::int16_t));
    const int floatBytes = static_cast<int>(floats.size() * sizeof(float));
    auto packets = EncodeSurroundFrames(48000, 2, frame, 3, {16000.0, 8000.0});
    packets.insert(packets.begin() + 1, std::vector<std::uint8_t>{});
    std::uint32_t batch = 0xA5A5A5A5u;
    for (const std::uint32_t timeout : {0u, 1000u, 0xFFFFFFFFu}) {
        for (const auto& packet : packets) {
            const std::uint8_t* data = packet.empty() ? nullptr : packet.data();
            const auto bytes = static_cast<std::uint32_t>(packet.size());
            pcm.assign(pcm.size(), 12345);
            floats.assign(floats.size(), 2.0f);
            REQUIRE(opus_multistream_decode(reference, data, static_cast<opus_int32>(bytes), expected.data(), frame, 0) == frame);
            REQUIRE(opus_multistream_decode_float(floatReference, data, static_cast<opus_int32>(bytes), expectedFloats.data(), frame, 0) == frame);
            REQUIRE(sceOpusMultistreamDecDecodeWithPriorityAndTimeout(state.data(), data, bytes, pcm.data(), pcmBytes, 40, timeout, &batch) == pcmBytes);
            REQUIRE(sceOpusMultistreamDecDecodeFloatWithPriorityAndTimeout(floatState.data(), data, bytes, floats.data(), floatBytes, 40, timeout, &batch) == floatBytes);
            REQUIRE(pcm == expected && floats == expectedFloats && batch == 0xA5A5A5A5u);
        }
    }
    opus_multistream_decoder_destroy(reference);
    opus_multistream_decoder_destroy(floatReference);
    REQUIRE(sceOpusMultistreamDecDestroy(state.data()) == 0 && sceOpusMultistreamDecDestroy(floatState.data()) == 0);
}

} // namespace

int main() {
    std::uint32_t context = 0;
    REQUIRE(sceOpusMultistreamDecInitialize(&context) == 0 && context != 0);

    const int stateSize = sceOpusMultistreamDecGetSize(2, 1, 1);
    REQUIRE(stateSize == 0x290);
    std::vector<std::uint8_t> state(static_cast<std::size_t>(stateSize));

    CheckMappingArguments(&context);
    CheckLayouts(&context);
    CheckTimeouts(&context);

    REQUIRE(sceOpusMultistreamDecCreateEx(&context, state.data(), 48000, 2, 0, 1, 1, nullptr) == 0);

    const auto stereoPackets = EncodeSurroundFrames(48000, 2, 960, 4, {16000.0, 0.0});
    std::vector<float> pcmFloat(960u * 2u, 0.0f);
    for (const auto& packet : stereoPackets) {
        const int bytesFloat = sceOpusMultistreamDecDecodeFloatWithPriority(
            state.data(), packet.data(), static_cast<std::uint32_t>(packet.size()), pcmFloat.data(), static_cast<std::int32_t>(pcmFloat.size() * sizeof(float)), 50);
        REQUIRE(bytesFloat == static_cast<int>(960u * 2u * sizeof(float)));
    }
    REQUIRE(ChannelRms(pcmFloat, 2, 0, 320) > 0.25);
    REQUIRE(ChannelRms(pcmFloat, 2, 1, 320) < 0.05);

    std::vector<std::int16_t> pcm16(960u * 2u, 0);
    const int bytes16 = sceOpusMultistreamDecDecode(
        state.data(), stereoPackets.back().data(), static_cast<std::uint32_t>(stereoPackets.back().size()), pcm16.data(), static_cast<std::int32_t>(pcm16.size() * sizeof(std::int16_t)));
    REQUIRE(bytes16 == static_cast<int>(960u * 2u * sizeof(std::int16_t)));

    const int bytesHugeCap = sceOpusMultistreamDecDecode(
        state.data(), stereoPackets.back().data(), static_cast<std::uint32_t>(stereoPackets.back().size()), pcm16.data(), 1024 * 1024 * 1024);
    REQUIRE(bytesHugeCap == static_cast<int>(960u * 2u * sizeof(std::int16_t)));

    std::int32_t finalRange = 0;
    REQUIRE(sceOpusMultistreamDecCtl(state.data(), OPUS_GET_FINAL_RANGE_REQUEST, &finalRange) == 0 && finalRange != 0);

    const int plcBytes = sceOpusMultistreamDecDecode(state.data(), nullptr, 0, pcm16.data(), static_cast<std::int32_t>(pcm16.size() * sizeof(std::int16_t)));
    REQUIRE(plcBytes == static_cast<int>(960u * 2u * sizeof(std::int16_t)));

    std::int32_t rate = 0;
    REQUIRE(sceOpusMultistreamDecCtl(state.data(), OPUS_GET_SAMPLE_RATE_REQUEST, &rate) == 0 && rate == 48000);
    REQUIRE(sceOpusMultistreamDecCtl(state.data(), OPUS_SET_GAIN_REQUEST, 256) == 0);
    std::int32_t gain = 0;
    REQUIRE(sceOpusMultistreamDecCtl(state.data(), OPUS_GET_GAIN_REQUEST, &gain) == 0 && gain == 256);
    REQUIRE(sceOpusMultistreamDecCtl(state.data(), OPUS_RESET_STATE) == 0);
    REQUIRE(sceOpusMultistreamDecCtl(state.data(), OPUS_GET_GAIN_REQUEST, &gain) == 0 && gain == 0);

    REQUIRE(sceOpusMultistreamDecCancel(state.data()) == 0);
    REQUIRE(sceOpusMultistreamDecDestroy(state.data()) == 0);
    REQUIRE(sceOpusMultistreamDecDestroy(state.data()) == ErrorBase + 1);
    REQUIRE(sceOpusMultistreamDecCancel(state.data()) == ErrorBase + 1);
    REQUIRE(sceOpusMultistreamDecTerminate(&context) == 0);

    std::vector<std::uint8_t> defaultState(0x290);
    REQUIRE(sceOpusMultistreamDecCreate(defaultState.data(), 48000, 1, 0, 1, 0, nullptr) == 0);
    const auto monoPackets = EncodeSurroundFrames(48000, 1, 960, 2, {14000.0});
    std::vector<float> monoFloat(960u, 0.0f);
    for (const auto& packet : monoPackets) {
        REQUIRE(sceOpusMultistreamDecDecodeFloat(
                    defaultState.data(), packet.data(), static_cast<std::uint32_t>(packet.size()), monoFloat.data(), static_cast<std::int32_t>(monoFloat.size() * sizeof(float))) ==
                static_cast<int>(960u * sizeof(float)));
    }
    REQUIRE(ChannelRms(monoFloat, 1, 0, 320) > 0.2);
    REQUIRE(sceOpusMultistreamDecDestroy(defaultState.data()) == 0);

    return 0;
}
