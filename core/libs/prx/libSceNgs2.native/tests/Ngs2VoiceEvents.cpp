#include "Ngs2Test.hpp"

#include <cstdint>
#include <vector>

static const Ngs2SamplerVoiceSetupParam SamplerSetup{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}};

static Ngs2VoiceEventParam PlayParam() {
    return {{sizeof(Ngs2VoiceEventParam), 0, SCE_NGS2_VOICE_PARAM_EVENT}, SCE_NGS2_VOICE_EVENT_PLAY};
}

static uintptr_t Sampler(uintptr_t system) {
    const auto master = Mastering(system, 1);
    const auto voice = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER));
    Patch(voice, master);
    return voice;
}

static void TestPlayWithoutSetup() {
    const auto system = CreateSystem();
    const auto voice = Sampler(system);
    const auto play = PlayParam();
    const Ngs2VoiceCommand playCommand{2, 0, 4, 0, {.u = SCE_NGS2_VOICE_EVENT_PLAY}};
    Event(voice, SCE_NGS2_VOICE_EVENT_STOP_IMM);
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, nullptr, 0, 0, nullptr});
    Require(sceNgs2VoiceControl(voice, &play.header) == SCE_NGS2_ERROR_INVALID_VOICE_ACCESS);
    Require(sceNgs2VoiceRunCommands(voice, &playCommand, 1) == SCE_NGS2_ERROR_INVALID_VOICE_ACCESS);

    std::vector<float> out(Grain, -1.0f);
    const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
    for (int grain = 0; grain < 3; grain++) {
        Require(Flags(voice) == 0);
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        for (float sample : out) Require(sample == 0.0f);
    }
    Require(Flags(voice) == 0);

    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, SamplerSetup);
    Require(sceNgs2VoiceRunCommands(voice, &playCommand, 1) == SCE_NGS2_OK);
    Require(Flags(voice) == SCE_NGS2_VOICE_STATE_FLAG_INUSE);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestEmptyFormatKeepsTheSetup() {
    const auto system = CreateSystem();
    const auto voice = Sampler(system);
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, SamplerSetup);
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{});
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
    Require(Flags(voice) == SCE_NGS2_VOICE_STATE_FLAG_INUSE);

    const auto bare = Sampler(system);
    Control(bare, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{});
    const auto play = PlayParam();
    Require(sceNgs2VoiceControl(bare, &play.header) == SCE_NGS2_ERROR_INVALID_VOICE_ACCESS);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestPlayAfterSetupInOneList() {
    const auto system = CreateSystem();
    const auto voice = Sampler(system);
    struct List {
        Ngs2SamplerVoiceSetupParam setup;
        Ngs2VoiceEventParam play;
    };
    List list{SamplerSetup, PlayParam()};
    list.setup.header = {sizeof(list.setup), static_cast<std::int16_t>(sizeof(list.setup)), SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP};
    Require(sceNgs2VoiceControl(voice, &list.setup.header) == SCE_NGS2_OK);
    Require(Flags(voice) == SCE_NGS2_VOICE_STATE_FLAG_INUSE);

    const auto other = Sampler(system);
    struct Reversed {
        Ngs2VoiceEventParam play;
        Ngs2SamplerVoiceSetupParam setup;
    };
    Reversed reversed{PlayParam(), SamplerSetup};
    reversed.play.header = {sizeof(reversed.play), static_cast<std::int16_t>(sizeof(reversed.play)), SCE_NGS2_VOICE_PARAM_EVENT};
    reversed.setup.header = {sizeof(reversed.setup), 0, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP};
    Require(sceNgs2VoiceControl(other, &reversed.play.header) == SCE_NGS2_ERROR_INVALID_VOICE_ACCESS);
    Require(Flags(other) == 0);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestNeverSetUpVoicesOfOtherRacks() {
    const auto system = CreateSystem();
    const auto play = PlayParam();
    for (const auto rackId : {SCE_NGS2_RACK_ID_SUBMIXER, SCE_NGS2_RACK_ID_REVERB, SCE_NGS2_RACK_ID_MASTERING}) {
        const auto voice = Voice(CreateRack(system, rackId));
        Require(sceNgs2VoiceControl(voice, &play.header) == SCE_NGS2_ERROR_INVALID_VOICE_ACCESS);
        Require(Flags(voice) == 0);
    }
    const auto master = Mastering(system, 1);
    Require(Flags(master) == SCE_NGS2_VOICE_STATE_FLAG_INUSE);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void Render(uintptr_t system) {
    std::vector<float> out(Grain, -1.0f);
    const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
}

static void TestReplayPausedSamplerDecodesFirstGrain() {
    std::vector<std::int16_t> pcm(4096, 0);
    const auto system = CreateSystem();
    const auto voice = Sampler(system);
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 0, 0, static_cast<std::uint32_t>(pcm.size()), 0, 0};
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, SamplerSetup);
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS,
        Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), SCE_NGS2_WAVEFORM_BLOCKS_FLAG_CONTINUE, 1, &block});
    const Ngs2SamplerVoiceFilterParam filter{{sizeof(Ngs2SamplerVoiceFilterParam), 0, SCE_NGS2_SAMPLER_VOICE_PARAM_FILTER}, 0, 1, 1, 1, 1000.0f, 1.0f, 1.0f, 0};
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_FILTER, filter);
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
    Render(system);
    Event(voice, SCE_NGS2_VOICE_EVENT_PAUSE);
    for (int grain = 0; grain < 3; grain++) Render(system);

    Ngs2SamplerVoiceState before{};
    before.voice_state.header = {sizeof(before), 0, SCE_NGS2_VOICE_STATE_SAMPLER};
    Require(sceNgs2VoiceGetState(voice, &before.voice_state, sizeof(before)) == SCE_NGS2_OK);

    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
    Event(voice, SCE_NGS2_VOICE_EVENT_PAUSE);
    Render(system);

    Ngs2SamplerVoiceState after{};
    after.voice_state.header = {sizeof(after), 0, SCE_NGS2_VOICE_STATE_SAMPLER};
    Require(sceNgs2VoiceGetState(voice, &after.voice_state, sizeof(after)) == SCE_NGS2_OK);
    Require(after.voice_state.state_flags & SCE_NGS2_VOICE_STATE_FLAG_INUSE);
    Require(after.voice_state.state_flags & SCE_NGS2_VOICE_STATE_FLAG_PAUSED);
    Require(after.num_decoded_samples == Grain);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

#ifdef APS5_NGS2_PS4_LIBRARY

static void TestPs4PausedSamplerKeepsPausedFlags() {
    static std::vector<std::int16_t> pcm(4096, 1000);
    const auto system = CreateSystem();
    const auto voice = Sampler(system);
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 0, 0, static_cast<std::uint32_t>(pcm.size()), 0, 0};
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, SamplerSetup);
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), SCE_NGS2_WAVEFORM_BLOCKS_FLAG_CONTINUE, 1, &block});
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
    Render(system);
    Event(voice, SCE_NGS2_VOICE_EVENT_PAUSE);
    for (int grain = 0; grain < 2; grain++) {
        Render(system);
        Require(Flags(voice) == (SCE_NGS2_VOICE_STATE_FLAG_INUSE | SCE_NGS2_VOICE_STATE_FLAG_PAUSED));
    }
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestPs4StarvedSamplerReportsEmptyOnly() {
    const auto system = CreateSystem();
    const auto voice = Sampler(system);
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, SamplerSetup);
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, nullptr,
        SCE_NGS2_WAVEFORM_BLOCKS_FLAG_RESET | SCE_NGS2_WAVEFORM_BLOCKS_FLAG_CONTINUE, 0, nullptr});
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
    for (int grain = 0; grain < 2; grain++) {
        Render(system);
        Require(Flags(voice) == (SCE_NGS2_VOICE_STATE_FLAG_INUSE | SCE_NGS2_VOICE_STATE_FLAG_EMPTY));
    }
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}
#endif

int main() {
    TestPlayWithoutSetup();
    TestEmptyFormatKeepsTheSetup();
    TestPlayAfterSetupInOneList();
    TestNeverSetUpVoicesOfOtherRacks();
    TestReplayPausedSamplerDecodesFirstGrain();
#ifdef APS5_NGS2_PS4_LIBRARY
    TestPs4PausedSamplerKeepsPausedFlags();
    TestPs4StarvedSamplerReportsEmptyOnly();
#endif
    return 0;
}
