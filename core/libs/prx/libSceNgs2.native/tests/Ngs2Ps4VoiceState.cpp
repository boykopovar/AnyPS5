#include "Ngs2Test.hpp"
#include "prx/libSceNgs2.native/include/Api.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <iostream>

static bool Untouched(const std::array<unsigned char, 256>& buffer) {
    return std::all_of(buffer.begin(), buffer.end(), [](auto byte) { return byte == 0xaa; });
}

static void InvalidVoice(uintptr_t voice) {
    std::uint32_t flags = 0xaaaaaaaa;
    Require(sceNgs2VoiceGetStateFlags(voice, &flags) == SCE_NGS2_ERROR_PS4_INVALID_VOICE_HANDLE && flags == 0);
    for (const std::size_t size : {std::size_t{64}, std::size_t{4}, std::size_t{0}, std::size_t{3}}) {
        alignas(16) std::array<unsigned char, 256> buffer;
        buffer.fill(0xaa);
        const int expected = size < 4 ? SCE_NGS2_ERROR_PS4_INVALID_STATE_SIZE : SCE_NGS2_ERROR_PS4_INVALID_VOICE_HANDLE;
        Require(sceNgs2VoiceGetState(voice, reinterpret_cast<Ngs2VoiceState*>(buffer.data()), size) == expected);
        Require(Untouched(buffer));
    }
}

static void CheckFlags(std::uintptr_t voice, std::uint32_t expected) {
    std::uint32_t flags = 0;
    Require(sceNgs2VoiceGetStateFlags(voice, &flags) == SCE_NGS2_OK && flags == expected);
    Ngs2VoiceState common{};
    Require(sceNgs2VoiceGetState(voice, &common, sizeof(common)) == SCE_NGS2_OK);
    Require(common.state_flags == expected);
    Ngs2SamplerVoiceState state{};
    Require(sceNgs2VoiceGetState(voice, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
    Require(state.voice_state.state_flags == expected);
}

static void StarvedSampler() {
    const auto system = CreateSystem();
    const auto mastering = Mastering(system, 1);
    const auto rack = CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER);
    const auto voice = Voice(rack);
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP,
            Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
    Patch(voice, mastering);
    constexpr auto append = SCE_NGS2_WAVEFORM_BLOCKS_FLAG_APPEND;
    constexpr auto cont = SCE_NGS2_WAVEFORM_BLOCKS_FLAG_CONTINUE;
    const std::array<std::int16_t, 4> first{16384, 16384, 16384, 16384};
    std::array<std::int16_t, Grain * 2> next{};
    next.fill(8192);
    const auto add = [&](const auto& data, std::uint32_t frames, std::uint32_t flags) {
        const Ngs2WaveformBlock block{0, data.size() * sizeof(data.front()), 0, 0, frames, 0, 0};
        Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS,
                Ngs2SamplerVoiceWaveformBlocksParam{{}, data.data(), flags, 1, &block});
    };
    add(first, Grain * 2, cont);
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
    std::array<std::int16_t, Grain> output{};
    const Ngs2RenderBufferInfo buffer{output.data(), sizeof(output), SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1};
    const auto render = [&] {
        Require(sceNgs2SystemRender(system, &buffer, 1) == SCE_NGS2_OK);
    };
    render();
    Require(std::any_of(output.begin(), output.end(), [](std::int16_t sample) { return sample != 0; }));
    constexpr std::uint32_t starvedFlags = SCE_NGS2_VOICE_STATE_FLAG_INUSE | SCE_NGS2_VOICE_STATE_FLAG_EMPTY;
    CheckFlags(voice, starvedFlags);
    render();
    Require(std::all_of(output.begin(), output.end(), [](std::int16_t sample) { return sample == 0; }));
    CheckFlags(voice, starvedFlags);

    add(next, static_cast<std::uint32_t>(next.size()), append);
    render();
    Require(std::any_of(output.begin(), output.end(), [](std::int16_t sample) { return sample != 0; }));
    constexpr std::uint32_t playingFlags = SCE_NGS2_VOICE_STATE_FLAG_INUSE | SCE_NGS2_VOICE_STATE_FLAG_PLAYING;
    CheckFlags(voice, playingFlags);
    render();
    CheckFlags(voice, 0);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

int main() {
    try {
        alignas(16) static std::array<unsigned char, 256> zeroedVoice{};
        InvalidVoice(reinterpret_cast<uintptr_t>(zeroedVoice.data()));
        InvalidVoice(0x1234);
        StarvedSampler();
        const auto system = CreateSystem();
        const auto rack = CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER);
        const auto voice = Voice(rack);
        std::uint32_t flags = 0xaaaaaaaa;
        Require(sceNgs2VoiceGetStateFlags(voice, &flags) == SCE_NGS2_OK && flags == 0);
        Ngs2SamplerVoiceState state{};
        Require(sceNgs2VoiceGetState(voice, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
        Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
        InvalidVoice(voice);
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
        std::cout << "NGS2 PS4 voice state checked\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
