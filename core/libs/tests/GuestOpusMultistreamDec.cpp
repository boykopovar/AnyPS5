#include "prx/libSceOpusDec/include/Api.hpp"
#include "prx/libSceOpusDec/include/InventoryExports.hpp"
#include <opus_multistream.h>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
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

void CheckTimeouts(const std::uint32_t* context) {
    constexpr int frame = 960;
    constexpr unsigned char mapping[2]{0, 1};
    std::vector<std::uint8_t> state(0x290);
    std::vector<std::uint8_t> floatState(0x290);
    REQUIRE(sceOpusMultistreamDecCreateEx(context, state.data(), 48000, 2, 0, 1, 1) == 0);
    REQUIRE(sceOpusMultistreamDecCreateEx(context, floatState.data(), 48000, 2, 0, 1, 1) == 0);
    int error = OPUS_OK;
    OpusMSDecoder* reference = opus_multistream_decoder_create(48000, 2, 1, 1, mapping, &error);
    OpusMSDecoder* floatReference = opus_multistream_decoder_create(48000, 2, 1, 1, mapping, &error);
    REQUIRE(reference != nullptr && floatReference != nullptr);
    std::vector<std::int16_t> pcm(frame * 2), expected(frame * 2);
    std::vector<float> floats(frame * 2), expectedFloats(frame * 2);
    const int pcmBytes = static_cast<int>(pcm.size() * sizeof(std::int16_t));
    const int floatBytes = static_cast<int>(floats.size() * sizeof(float));
    const auto packets = EncodeSurroundFrames(48000, 2, frame, 3, {16000.0, 8000.0});
    std::uint32_t batch = 0xA5A5A5A5u;
    for (const std::uint32_t timeout : {0u, 1000u, 0xFFFFFFFFu}) {
        for (std::size_t index = 0; index <= packets.size(); ++index) {
            const bool lost = index == packets.size();
            const std::uint8_t* data = lost ? nullptr : packets[index].data();
            const std::uint32_t bytes = lost ? 0u : static_cast<std::uint32_t>(packets[index].size());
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

    REQUIRE(ThrowsRuntimeError([&] { sceOpusMultistreamDecCreateEx(&context, state.data(), 48000, 6, 1, 4, 2); }));
    REQUIRE(ThrowsRuntimeError([&] { sceOpusMultistreamDecCreateEx(&context, state.data(), 48000, 2, 0, 2, 0); }));

    CheckTimeouts(&context);

    REQUIRE(sceOpusMultistreamDecCreateEx(&context, state.data(), 48000, 2, 0, 1, 1) == 0);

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
    REQUIRE(sceOpusMultistreamDecCreate(defaultState.data(), 48000, 1, 0, 1, 0) == 0);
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
