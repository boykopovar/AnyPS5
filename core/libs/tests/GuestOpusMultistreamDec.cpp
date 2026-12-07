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

std::vector<std::uint8_t> EncodeMultistreamFrame(int sampleRate, int channels, int streams, int coupled, int frameSamples) {
    unsigned char mapping[12]{};
    for (int i = 0; i < channels; ++i) mapping[i] = static_cast<unsigned char>(i);
    int error = OPUS_OK;
    OpusMSEncoder* encoder = opus_multistream_encoder_create(sampleRate, channels, streams, coupled, mapping, OPUS_APPLICATION_AUDIO, &error);
    REQUIRE(encoder != nullptr && error == OPUS_OK);
    std::vector<std::int16_t> pcm(static_cast<std::size_t>(frameSamples) * static_cast<std::size_t>(channels));
    for (int i = 0; i < frameSamples; ++i) {
        for (int ch = 0; ch < channels; ++ch) {
            const double freq = 220.0 * (ch + 1);
            const double angle = 2.0 * 3.14159265358979323846 * freq * i / sampleRate;
            pcm[static_cast<std::size_t>(i) * static_cast<std::size_t>(channels) + static_cast<std::size_t>(ch)] = static_cast<std::int16_t>(std::sin(angle) * 12000.0);
        }
    }
    std::vector<std::uint8_t> packet(4096);
    const int encoded = opus_multistream_encode(encoder, pcm.data(), frameSamples, packet.data(), static_cast<opus_int32>(packet.size()));
    opus_multistream_encoder_destroy(encoder);
    REQUIRE(encoded > 0);
    packet.resize(static_cast<std::size_t>(encoded));
    return packet;
}

} // namespace

int main() {
    std::uint32_t context = 0;
    REQUIRE(sceOpusMultistreamDecInitialize(&context) == 0 && context != 0);

    const int stateSize = sceOpusMultistreamDecGetSize(6, 4, 2);
    REQUIRE(stateSize == 0x290);
    std::vector<std::uint8_t> state(static_cast<std::size_t>(stateSize));

    REQUIRE(sceOpusMultistreamDecCreateEx(&context, state.data(), 48000, 6, 1, 4, 2) == 0);

    const auto packet = EncodeMultistreamFrame(48000, 6, 4, 2, 960);
    std::vector<std::int16_t> pcm16(960u * 6u, 0);
    const int bytes16 = sceOpusMultistreamDecDecode(state.data(), packet.data(), static_cast<std::uint32_t>(packet.size()), pcm16.data(), static_cast<std::int32_t>(pcm16.size() * sizeof(std::int16_t)));
    REQUIRE(bytes16 == static_cast<int>(960u * 6u * sizeof(std::int16_t)));

    std::vector<float> pcmFloat(960u * 6u, 0.0f);
    const int bytesFloat = sceOpusMultistreamDecDecodeFloatWithPriority(
        state.data(), packet.data(), static_cast<std::uint32_t>(packet.size()), pcmFloat.data(), static_cast<std::int32_t>(pcmFloat.size() * sizeof(float)), 50);
    REQUIRE(bytesFloat == static_cast<int>(960u * 6u * sizeof(float)));

    const int bytesTimeout = sceOpusMultistreamDecDecodeWithPriorityAndTimeout(
        state.data(), packet.data(), static_cast<std::uint32_t>(packet.size()), pcm16.data(), static_cast<std::int32_t>(pcm16.size() * sizeof(std::int16_t)), 40, 0xFFFFFFFFu, nullptr);
    REQUIRE(bytesTimeout == static_cast<int>(960u * 6u * sizeof(std::int16_t)));

    bool finiteThrew = false;
    try {
        sceOpusMultistreamDecDecodeWithPriorityAndTimeout(
            state.data(), packet.data(), static_cast<std::uint32_t>(packet.size()), pcm16.data(), static_cast<std::int32_t>(pcm16.size() * sizeof(std::int16_t)), 40, 1000u, nullptr);
    } catch (const std::runtime_error&) {
        finiteThrew = true;
    }
    REQUIRE(finiteThrew);

    std::int32_t finalRange = 0;
    REQUIRE(sceOpusMultistreamDecCtl(state.data(), OPUS_GET_FINAL_RANGE_REQUEST, &finalRange) == 0 && finalRange != 0);

    const int plcBytes = sceOpusMultistreamDecDecode(state.data(), nullptr, 0, pcm16.data(), static_cast<std::int32_t>(pcm16.size() * sizeof(std::int16_t)));
    REQUIRE(plcBytes == static_cast<int>(960u * 6u * sizeof(std::int16_t)));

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
    REQUIRE(sceOpusMultistreamDecCreate(defaultState.data(), 48000, 4, 1, 2, 2) == 0);
    const auto quadPacket = EncodeMultistreamFrame(48000, 4, 2, 2, 960);
    std::vector<float> quadFloat(960u * 4u, 0.0f);
    REQUIRE(sceOpusMultistreamDecDecodeFloat(defaultState.data(), quadPacket.data(), static_cast<std::uint32_t>(quadPacket.size()), quadFloat.data(), static_cast<std::int32_t>(quadFloat.size() * sizeof(float))) == static_cast<int>(960u * 4u * sizeof(float)));
    REQUIRE(sceOpusMultistreamDecDestroy(defaultState.data()) == 0);

    return 0;
}
