#include "prx/libSceNgs2.native/tests/Ngs2Test.hpp"
#include "Ngs2Test.hpp"

#include <algorithm>
#include <bit>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

struct Calls {
    std::vector<std::uint32_t> setupVoices;
    std::vector<std::uint32_t> cleanupVoices;
    std::vector<std::uint32_t> processFlags;
    std::vector<int> order;
    int processResult = SCE_NGS2_OK;
    unsigned controls = 0;
};
static Calls calls;

static std::int32_t APS5_VABI Setup(Ngs2UserFx2SetupContext* context) {
    Require(context->common != nullptr && context->param != nullptr && context->work != nullptr);
    Require(context->user_data == 0x77 && context->max_voices == 2);
    std::memset(context->work, 0x5a, 8);
    *static_cast<float*>(context->param) = 1.0f;
    *static_cast<float*>(context->common) = 0.25f;
    calls.setupVoices.push_back(context->voice_index);
    return SCE_NGS2_OK;
}

static std::int32_t APS5_VABI Cleanup(Ngs2UserFx2CleanupContext* context) {
    Require(context->user_data == 0x77 && context->max_voices == 2 && static_cast<std::uint8_t*>(context->work)[7] == 0x5a);
    calls.cleanupVoices.push_back(context->voice_index);
    return SCE_NGS2_OK;
}

static std::int32_t APS5_VABI Gain(Ngs2UserFx2ProcessContext* context) {
    Require(context->user_data == 0x77 && context->num_input_channels == 2 && context->num_output_channels == 2);
    Require(context->num_grain_samples == Grain && context->sample_rate == 48000 && context->state != nullptr);
    Require(static_cast<const std::uint8_t*>(context->work)[0] == 0x5a);
    const float gain = *static_cast<const float*>(context->param);
    for (std::uint32_t c = 0; c < 2; c++) {
        for (std::uint32_t i = 0; i < Grain; i++) context->channel_data[c][i] *= gain;
    }
    *static_cast<float*>(context->common) = 0.125f;
    calls.processFlags.push_back(context->flags);
    calls.order.push_back(0);
    return calls.processResult;
}

static std::int32_t APS5_VABI Offset(Ngs2UserFx2ProcessContext* context) {
    const float offset = *static_cast<const float*>(context->common);
    for (std::uint32_t i = 0; i < Grain; i++) context->channel_data[1][i] += offset;
    calls.order.push_back(1);
    return SCE_NGS2_OK;
}

static std::int32_t APS5_VABI ControlHandler(Ngs2UserFx2ControlContext*) {
    ++calls.controls;
    return SCE_NGS2_OK;
}

static Ngs2CustomUserFx2ModuleOption Module(Ngs2UserFx2ProcessHandler process) {
    return {{sizeof(Ngs2CustomUserFx2ModuleOption)}, Setup, Cleanup, nullptr, process, sizeof(float), sizeof(float), 8, 0x77};
}

static Ngs2CustomSubmixerRackOption RackOption(const Ngs2CustomUserFx2ModuleOption* modules, std::uint32_t count) {
    Ngs2CustomSubmixerRackOption option{};
    auto& common = option.custom_rack_option.rack_option;
    common.size = sizeof(option);
    common.max_grain_samples = 512;
    common.max_voices = 2;
    common.max_matrices = 1;
    common.max_ports = 1;
    option.custom_rack_option.num_buffers = 1;
    option.custom_rack_option.state_size = 16;
    option.custom_rack_option.num_modules = count;
    for (std::uint32_t m = 0; m < count; m++) {
        option.custom_rack_option.module[m].option = &modules[m].custom_module_option;
        option.custom_rack_option.module[m].module_id = SCE_NGS2_CUSTOM_MODULE_ID_USER_FX2;
        option.custom_rack_option.module[m].state_size = 16;
    }
    option.max_channels = 2;
    option.max_inputs = 1;
    return option;
}

template <typename TException>
static bool CreateThrows(const Ngs2CustomSubmixerRackOption& option) {
    Ngs2ContextBufferInfo query{};
    try {
        sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, &option.custom_rack_option.rack_option, &query);

    } catch (const TException&) {
        return true;
    }
    return false;
}

template <typename TException>
static bool CreateSamplerThrows(const Ngs2CustomSamplerRackOption& option) {
    Ngs2ContextBufferInfo query{};
    try {
        sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &option.custom_rack_option.rack_option, &query);

    } catch (const TException&) {
        return true;
    }
    return false;
}

static Ngs2CustomMasteringRackOption MasteringRackOption(std::uint32_t channels, std::uint32_t inputs) {
    Ngs2CustomMasteringRackOption option{};
    auto& common = option.custom_rack_option.rack_option;
    common.size = sizeof(option);
    common.max_grain_samples = 512;
    common.max_voices = 2;
#ifdef APS5_NGS2_PS4_LIBRARY
    common.max_matrices = 1;
    common.max_ports = 1;
#endif
    option.custom_rack_option.num_buffers = 1;
    option.custom_rack_option.num_modules = 0;
    option.custom_rack_option.state_size = SCE_NGS2_CUSTOM_MASTERING_MIN_STATE_SIZE;
    option.max_channels = channels;
    option.max_inputs = inputs;
    return option;
}

template <typename TException, typename TParam>
static bool ControlThrows(uintptr_t voice, std::uint32_t id, TParam param) {
    param.header = {static_cast<std::uint16_t>(sizeof(TParam)), 0, id};
    try {
        sceNgs2VoiceControl(voice, &param.header);

    } catch (const TException&) {
        return true;
    }
    return false;
}

template <typename TParam>
static int ControlResult(uintptr_t voice, std::uint32_t id, TParam param) {
    param.header = {static_cast<std::uint16_t>(sizeof(TParam)), 0, id};
    return sceNgs2VoiceControl(voice, &param.header);
}

struct AnyModuleParam {
    Ngs2VoiceParamHeader header;
    std::uint8_t body[0x100];
};

#ifdef APS5_NGS2_PS4_LIBRARY
static constexpr std::uint32_t FIRST_SAMPLER_POSITION = 1;
#else
static constexpr std::uint32_t FIRST_SAMPLER_POSITION = 0;
#endif

static uintptr_t CustomRack(uintptr_t system, const Ngs2CustomSubmixerRackOption& option) {
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, &option.custom_rack_option.rack_option, &query) == SCE_NGS2_OK);
    const auto info = Buffer(query);
    uintptr_t rack = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, &option.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_OK);
    return rack;
}

static uintptr_t Sampler(uintptr_t system, const std::vector<std::int16_t>& pcm) {
    const auto voice = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER));
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 2, 48000, 0, 0, 0}});
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 0, 0, static_cast<std::uint32_t>(pcm.size() / 2), 0, 0};
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
    return voice;
}

static std::vector<float> Render(uintptr_t system, std::uint32_t grain = Grain) {
    std::vector<float> out(grain * 2, -1.0f);
    const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 2};
    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
    return out;
}

static void TestUserFxChain() {
    calls = {};
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    const Ngs2CustomUserFx2ModuleOption modules[2] = {Module(Gain), Module(Offset)};
    const auto rack = CustomRack(system, RackOption(modules, 2));
    Require(calls.setupVoices == (std::vector<std::uint32_t>{0, 1, 0, 1}));

    const auto custom = Voice(rack);
    Control(custom, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 2, 2, 0, 0});
    const float initial = 1.0f;
    for (unsigned index = 0; index < 2; ++index)
        Control(custom, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | index, Ngs2CustomVoiceUserFx2Param{{}, &initial, sizeof(initial)});
    Patch(custom, master);
    Event(custom, SCE_NGS2_VOICE_EVENT_PLAY);

    std::vector<std::int16_t> pcm(Grain * 2 * 8, 16384);
    const auto sampler = Sampler(system, pcm);
    Patch(sampler, custom);
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);

    auto out = Render(system);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == (i < 3 ? 0.0f : 0.5f) && out[i * 2 + 1] == (i < 3 ? 0.25f : 0.75f));
    Require(calls.processFlags == (std::vector<std::uint32_t>{3}) && calls.order == (std::vector<int>{0, 1}));

    const float gain = 0.5f;
    Control(custom, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 0, Ngs2CustomVoiceUserFx2Param{{}, &gain, sizeof(gain)});
    out = Render(system);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == 0.25f && out[i * 2 + 1] == 0.5f);
    Require(calls.processFlags == (std::vector<std::uint32_t>{3, 2}));
    out = Render(system);
    Require(calls.processFlags == (std::vector<std::uint32_t>{3, 2, 0}));

    Require(ControlThrows<std::invalid_argument>(custom, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 0, Ngs2CustomVoiceUserFx2Param{{}, &gain, sizeof(gain) - 1}));
#ifndef APS5_NGS2_PS4_LIBRARY
    for (const std::uint32_t id : {SCE_NGS2_CUSTOM_VOICE_PARAM_REVERB, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX, SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER, SCE_NGS2_CUSTOM_VOICE_PARAM_GAIN,
                                   SCE_NGS2_CUSTOM_VOICE_PARAM_DELAY | 1, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 2}) {
        Require(ControlResult(custom, id, AnyModuleParam{}) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
    }
#else
    Require(ControlThrows<std::invalid_argument>(custom, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 2, Ngs2CustomVoiceUserFx2Param{{}, &gain, sizeof(gain)}));
#endif
    Require(ControlThrows<std::runtime_error>(custom, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 2, 1, 0, 0}));
    Require(ControlThrows<std::runtime_error>(custom, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 2, 2, 1, 0}));
#ifdef APS5_NGS2_PS4_LIBRARY
    Require(ControlResult(custom, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 3, 3, 0, 0}) == SCE_NGS2_ERROR_PS4_INVALID_NUM_CHANNELS);
#else
    Require(ControlThrows<std::invalid_argument>(custom, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 3, 3, 0, 0}));
#endif
    Require(ControlThrows<std::invalid_argument>(sampler, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 0, Ngs2CustomVoiceUserFx2Param{{}, &gain, sizeof(gain)}));

    calls.processResult = -1;
    bool failed = false;
    try {
        Render(system);
    } catch (const std::runtime_error&) {
        failed = true;
    }
    Require(failed);
    calls.processResult = SCE_NGS2_OK;

    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(calls.cleanupVoices == (std::vector<std::uint32_t>{0, 1, 0, 1}));
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestWideCustomSubmixer() {
    calls = {};
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    auto option = RackOption(nullptr, 0);
    option.max_channels = 12;
    const auto rack = CustomRack(system, option);
    const auto custom = Voice(rack);
#ifdef APS5_NGS2_PS4_LIBRARY
    Require(ControlResult(custom, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 12, 12, 0, 0}) == SCE_NGS2_ERROR_PS4_INVALID_NUM_CHANNELS);
#else
    Require(ControlThrows<std::invalid_argument>(custom, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 12, 12, 0, 0}));
#endif
    Control(custom, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 8, 8, 0, 0});
    const std::vector<float> toMaster {
        1, 0, 0, 0, 0, 0, 0, 0,
        0, 1, 0, 0, 0, 0, 0, 0,
    };
    Control(custom, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, 0, static_cast<std::uint32_t>(toMaster.size()), toMaster.data()});
    Patch(custom, master);
    Control(custom, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
    Event(custom, SCE_NGS2_VOICE_EVENT_PLAY);

    std::vector<std::int16_t> pcm(Grain * 2 * 8, 16384);
    const auto sampler = Sampler(system, pcm);
    const std::vector<float> toCustom {
        1, 0,
        0, 1,
        0, 0,
        0, 0,
        0, 0,
        0, 0,
        0, 0,
        0, 0,
    };
    Control(sampler, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, 0, static_cast<std::uint32_t>(toCustom.size()), toCustom.data()});
    Patch(sampler, custom);
    Control(sampler, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);

    auto out = Render(system);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == (i < 3 ? 0.0f : 0.5f) && out[i * 2 + 1] == (i < 3 ? 0.0f : 0.5f));

    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestRackOptions() {
    calls = {};
    const auto system = CreateSystem();
    const Ngs2CustomUserFx2ModuleOption modules[1] = {Module(Gain)};
    const auto good = RackOption(modules, 1);
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, &good.custom_rack_option.rack_option, &query) == SCE_NGS2_OK);

    auto option = good;
    option.custom_rack_option.num_buffers = 2;
    Require(CreateThrows<std::runtime_error>(option));
    option = good;
    option.custom_rack_option.module[0].module_id = 0x10;
    Require(CreateThrows<std::runtime_error>(option));
    option = good;
    option.custom_rack_option.module[0].dest_buffer_id = 1;
    Require(CreateThrows<std::invalid_argument>(option));
    option = good;
    option.custom_rack_option.port[0].source_buffer_id = 1;
    Require(CreateThrows<std::invalid_argument>(option));
    option = good;
    option.custom_rack_option.num_modules = SCE_NGS2_CUSTOM_MAX_MODULES + 1;
    Require(CreateThrows<std::invalid_argument>(option));
    auto noProcess = Module(nullptr);
    option = RackOption(&noProcess, 1);
    Require(CreateThrows<std::invalid_argument>(option));
    auto badSize = Module(Gain);
    badSize.custom_module_option.size = 8;
    option = RackOption(&badSize, 1);
    Require(CreateThrows<std::invalid_argument>(option));
    bool failed = false;
    try {
        sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, nullptr, &query);

    } catch (const std::runtime_error&) {
        failed = true;
    }
    Require(failed && calls.setupVoices.empty());

    auto withControl = Module(Gain);
    withControl.control_handler = ControlHandler;
    const auto voice = Voice(CustomRack(system, RackOption(&withControl, 1)));
    const float gain = 0.5f;
    Control(voice, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 0, Ngs2CustomVoiceUserFx2Param{{}, &gain, sizeof(gain)});
    Require(calls.controls == 1);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK && calls.cleanupVoices.empty());
    std::uintptr_t owner = 0;
    std::uint32_t index = 99;
    Require(sceNgs2VoiceGetOwner(voice, &owner, &index) == SCE_NGS2_OK);
    Require(sceNgs2RackDestroy(owner, nullptr) == SCE_NGS2_OK);
    Require(calls.cleanupVoices == (std::vector<std::uint32_t>{0, 1}));
}

static void TestCustomFilterResetIndex() {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 1);

    Ngs2CustomSamplerRackOption option{};
    auto& common = option.custom_rack_option.rack_option;
    common.size = sizeof(option);
    common.max_grain_samples = 512;
    common.max_voices = 1;
    common.max_matrices = 1;
    common.max_ports = 1;
    option.custom_rack_option.num_buffers = 1;
    option.custom_rack_option.num_modules = 2;
    for (auto& module : option.custom_rack_option.module) {
        module.module_id = SCE_NGS2_CUSTOM_MODULE_ID_FILTER;
    }
    option.max_waveform_blocks = 1;
    option.max_channel_works = 1;

    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &option.custom_rack_option.rack_option, &query) == SCE_NGS2_OK);
    const auto info = Buffer(query);
    uintptr_t rack = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &option.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_OK);

    const auto voice = Voice(rack);
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_SETUP,
            Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
    const std::vector<std::int16_t> pcm(Grain * 4, 16384);
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 1, 0, static_cast<std::uint32_t>(pcm.size()), 0, 0};
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS,
            Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
    Patch(voice, master);
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);

    Ngs2CustomVoiceFilterParam mute{};
    mute.type = 11;
    Control(voice, SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER | 0, mute);
    std::vector<float> out(Grain, -1.0f);
    const Ngs2RenderBufferInfo renderInfo{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
    Require(sceNgs2SystemRender(system, &renderInfo, 1) == SCE_NGS2_OK);
    for (const float sample : out) Require(sample == 0.0f);

    Control(voice, SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER | 1, Ngs2CustomVoiceFilterParam{});
    out.assign(Grain, -1.0f);
    Require(sceNgs2SystemRender(system, &renderInfo, 1) == SCE_NGS2_OK);
    for (const float sample : out) Require(sample == 0.0f);

    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestCustomSampler() {
    calls = {};
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    const Ngs2CustomUserFx2ModuleOption modules[2] = {Module(Gain), Module(Offset)};

    Ngs2CustomSamplerRackOption option{};
    auto& common = option.custom_rack_option.rack_option;
    common.size = sizeof(option);
    common.max_grain_samples = 512;
    common.max_voices = 2;
    common.max_matrices = 1;
    common.max_ports = 1;
    option.custom_rack_option.num_buffers = 1;
    option.custom_rack_option.num_modules = 2;
    for (std::uint32_t m = 0; m < 2; m++) {
        option.custom_rack_option.module[m].option = &modules[m].custom_module_option;
        option.custom_rack_option.module[m].module_id = SCE_NGS2_CUSTOM_MODULE_ID_USER_FX2;
        option.custom_rack_option.module[m].state_size = 16;
    }
    option.max_channel_works = 4;
    option.max_waveform_blocks = 1;

    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &option.custom_rack_option.rack_option, &query) == SCE_NGS2_OK);
    const auto info = Buffer(query);
    uintptr_t rack = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &option.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_OK);

    Ngs2RackInfo rackInfo{};
    Require(sceNgs2RackGetInfo(rack, &rackInfo, sizeof(rackInfo)) == SCE_NGS2_OK);
    Require(rackInfo.rack_id == SCE_NGS2_RACK_ID_CUSTOM_SAMPLER && rackInfo.type == 0 && rackInfo.max_channel_works == 4);

    const auto voice = Voice(rack);
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 2, 48000, 0, 0, 0}});
    std::vector<std::int16_t> pcm(Grain * 2 * 4, 16384);
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 1, 0, static_cast<std::uint32_t>(pcm.size() / 2), 0, 0};
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_PITCH, Ngs2SamplerVoicePitchParam{{}, 1.0f});
    const Ngs2VoiceParamHeader exitLoop{sizeof(Ngs2VoiceParamHeader), 0, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_EXIT_LOOP};
    Require(sceNgs2VoiceControl(voice, &exitLoop) == SCE_NGS2_OK);
    const float initial = 1.0f;
    for (unsigned index = 0; index < 2; ++index)
        Control(voice, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | index, Ngs2CustomVoiceUserFx2Param{{}, &initial, sizeof(initial)});
    Patch(voice, master);
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);

    const auto out = Render(system);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == (i < 3 ? 0.0f : 0.5f) && out[i * 2 + 1] == (i < 3 ? 0.25f : 0.75f));

    Ngs2CustomSamplerVoiceState state{};
    Require(sceNgs2VoiceGetState(voice, &state.voice_state, sizeof(Ngs2SamplerVoiceState)) == SCE_NGS2_ERROR_INVALID_OUT_SIZE);
    Require(sceNgs2VoiceGetState(voice, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
    Require(state.voice_state.state_flags == (SCE_NGS2_VOICE_STATE_FLAG_INUSE | SCE_NGS2_VOICE_STATE_FLAG_PLAYING) && state.num_decoded_samples == Grain);
    Render(system);
    Require(sceNgs2VoiceGetState(voice, &state.voice_state, sizeof(state)) == SCE_NGS2_OK && state.num_decoded_samples == Grain * 2);

    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestCustomFilter() {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 1);

    Ngs2CustomSamplerRackOption option{};
    option.custom_rack_option.rack_option.size = sizeof(option);
    option.custom_rack_option.rack_option.max_grain_samples = 512;
    option.custom_rack_option.rack_option.max_voices = 1;
    option.custom_rack_option.rack_option.max_matrices = 1;
    option.custom_rack_option.rack_option.max_ports = 1;
    option.custom_rack_option.num_buffers = 1;
    option.custom_rack_option.num_modules = 1;
    option.custom_rack_option.module[0].module_id = SCE_NGS2_CUSTOM_MODULE_ID_FILTER;
    option.max_channel_works = 1;
    option.max_waveform_blocks = 1;

    auto invalid = option;
    invalid.custom_rack_option.module[0].state_size = 4;
    Require(CreateSamplerThrows<std::invalid_argument>(invalid));
    invalid = option;
    invalid.custom_rack_option.module[0].option = reinterpret_cast<const Ngs2CustomModuleOption*>(1);
    Require(CreateSamplerThrows<std::invalid_argument>(invalid));

    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &option.custom_rack_option.rack_option, &query) == SCE_NGS2_OK);
    const auto info = Buffer(query);
    uintptr_t rack = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &option.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_OK);

    const auto voice = Voice(rack);
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_SETUP,
            Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
    const std::vector<std::int16_t> pcm(Grain, 16384);
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 0, 0, static_cast<std::uint32_t>(pcm.size()), 0, 0};
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS,
            Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});

    Ngs2CustomVoiceFilterParam filter{};
    filter.type = 1;
    filter.param.fcq.frequency = 10000.0f;
    filter.param.fcq.q = 0.70710678f;
    filter.param.fcq.level = 1.0f;
    Control(voice, SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER, filter);
    auto past = filter;
    past.header = {sizeof(past), 0, SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER | 1};
    Require(sceNgs2VoiceControl(voice, &past.header) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
    auto shortFilter = filter;
    shortFilter.header = {16, 0, SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER};
    Require(sceNgs2VoiceControl(voice, &shortFilter.header) == SCE_NGS2_ERROR_INVALID_VOICE_CONTROL_SIZE);
    Patch(voice, master);
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);

    std::vector<float> out(Grain, -1.0f);
    const Ngs2RenderBufferInfo renderInfo{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
    Require(sceNgs2SystemRender(system, &renderInfo, 1) == SCE_NGS2_OK);
    Require(out[0] == 0.0f && out[1] == 0.0f && out[2] == 0.0f && out[3] > 0.0f && out[3] < 0.2f && out.back() > out[3]);

    Control(voice, SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER, Ngs2CustomVoiceFilterParam{});
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS,
            Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), SCE_NGS2_WAVEFORM_BLOCKS_FLAG_RESET, 1, &block});
    Require(sceNgs2SystemRender(system, &renderInfo, 1) == SCE_NGS2_OK);
    Require(out[0] > 0.4f);
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

struct ModuleOptionWords {
    std::uint32_t size;
    std::uint32_t words[15];
};

static int allocCalls = 0;

static std::int32_t APS5_VABI CountAlloc(Ngs2ContextBufferInfo* info) {
    allocCalls++;
    info->host_buffer = Buffer(*info).host_buffer;
    return SCE_NGS2_OK;
}

static std::int32_t APS5_VABI CountFree(Ngs2ContextBufferInfo*) {
    return SCE_NGS2_OK;
}

static Ngs2CustomSubmixerRackOption BuiltInRackOption(const Ngs2CustomUserFx2ModuleOption& userFx2, std::uint32_t moduleId,
                                                      const ModuleOptionWords* moduleOption, std::uint32_t stateSize) {
    auto option = RackOption(&userFx2, 1);
    auto& module = option.custom_rack_option.module[0];
    module.module_id = moduleId;
    module.option = reinterpret_cast<const Ngs2CustomModuleOption*>(moduleOption);
    module.state_size = stateSize;
    return option;
}

static void TestCustomRackChecks() {
    calls = {};
    const auto system = CreateSystem();
    const auto userFx2 = Module(Gain);
    const auto good = RackOption(&userFx2, 1);
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, &good.custom_rack_option.rack_option, &query) == SCE_NGS2_OK);
    const auto info = Buffer(query);
    const auto create = [&](const Ngs2CustomSubmixerRackOption& option) {
        uintptr_t rack = 0;
        const int result = sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, &option.custom_rack_option.rack_option, &info, &rack);
        Require(rack == 0);
        return result;
    };

    auto option = good;
    option.custom_rack_option.num_buffers = 0;
    Require(create(option) == SCE_NGS2_ERROR_INVALID_NUM_BUFFERS);
    Require(CreateThrows<std::invalid_argument>(option));
    option.custom_rack_option.num_buffers = SCE_NGS2_CUSTOM_MAX_BUFFERS + 1;
    Require(create(option) == SCE_NGS2_ERROR_INVALID_NUM_BUFFERS);
    option = good;
    option.max_inputs = 2;
    Require(create(option) == SCE_NGS2_ERROR_INVALID_NUM_BUFFERS);
    option.custom_rack_option.num_buffers = 2;
    Require(CreateThrows<std::runtime_error>(option));
    option.custom_rack_option.num_buffers = SCE_NGS2_CUSTOM_MAX_BUFFERS;
    option.custom_rack_option.module[0].dest_buffer_id = SCE_NGS2_CUSTOM_MAX_BUFFERS - 1;
    Require(CreateThrows<std::runtime_error>(option));
    option.custom_rack_option.module[0].dest_buffer_id = SCE_NGS2_CUSTOM_MAX_BUFFERS;
    Require(create(option) == SCE_NGS2_ERROR_INVALID_BUFFER_INDEX);
    option = good;
    option.max_inputs = SCE_NGS2_CUSTOM_SUBMIXER_MAX_INPUTS + 1;
    Require(CreateThrows<std::runtime_error>(option));

    option = good;
    option.max_inputs = 0;
    Require(create(option) == SCE_NGS2_ERROR_INVALID_MAX_INPUTS);
    Require(CreateThrows<std::invalid_argument>(option));
    option.custom_rack_option.num_buffers = 0;
    option.custom_rack_option.rack_option.max_ports = 0;
    option.custom_rack_option.rack_option.max_matrices = 0;
    option.custom_rack_option.state_size = 0;
    Require(create(option) == SCE_NGS2_ERROR_INVALID_MAX_INPUTS);
    option = good;
    option.custom_rack_option.num_buffers = 0;
    option.custom_rack_option.rack_option.max_ports = 0;
    Require(create(option) == SCE_NGS2_ERROR_INVALID_NUM_BUFFERS);
    option = good;
    option.custom_rack_option.rack_option.max_ports = 0;
    option.custom_rack_option.rack_option.max_matrices = 0;
    option.custom_rack_option.state_size = 0;
    Require(create(option) == SCE_NGS2_ERROR_INVALID_MAX_PORTS);
    Require(CreateThrows<std::invalid_argument>(option));
    option = good;
    option.custom_rack_option.rack_option.max_matrices = 0;
    option.custom_rack_option.state_size = 0;
    Require(create(option) == SCE_NGS2_ERROR_INVALID_MAX_MATRICES);
    option = good;
    for (const std::uint32_t stateSize : {0u, 4u, 12u, 15u}) {
        option.custom_rack_option.state_size = stateSize;
        Require(create(option) == SCE_NGS2_ERROR_INVALID_STATE_SIZE);
        Require(CreateThrows<std::invalid_argument>(option));
    }
    option.custom_rack_option.num_modules = 0;
    option.custom_rack_option.state_size = 16;
    Require(sceNgs2RackDestroy(CustomRack(system, option), nullptr) == SCE_NGS2_OK);
    option.custom_rack_option.state_size = 17;
    Require(sceNgs2RackDestroy(CustomRack(system, option), nullptr) == SCE_NGS2_OK);
    option.custom_rack_option.state_size = 0;
    option.custom_rack_option.rack_option.max_matrices = 2;
    Require(CreateThrows<std::runtime_error>(option));
    option.custom_rack_option.state_size = 15;
    Require(CreateThrows<std::runtime_error>(option));
    for (const std::uint32_t stateSize : {16u, 17u}) {
        option.custom_rack_option.state_size = stateSize;
        Require(sceNgs2RackDestroy(CustomRack(system, option), nullptr) == SCE_NGS2_OK);
    }

    option = good;
    option.custom_rack_option.module[0].source_buffer_id = 1;
    Require(create(option) == SCE_NGS2_ERROR_INVALID_BUFFER_INDEX);
    option = good;
    option.custom_rack_option.module[0].extra_buffer_id = 1;
    Require(create(option) == SCE_NGS2_ERROR_INVALID_BUFFER_INDEX);

    option = good;
    option.max_channels = SCE_NGS2_CUSTOM_SUBMIXER_MAX_CHANNELS + 1;
    Require(create(option) == SCE_NGS2_ERROR_INVALID_NUM_CHANNELS);
    option = good;
    option.custom_rack_option.num_modules = 0;
    option.max_channels = 16;
    Require(sceNgs2RackDestroy(CustomRack(system, option), nullptr) == SCE_NGS2_OK);
    option.max_channels = SCE_NGS2_CUSTOM_SUBMIXER_MAX_CHANNELS;
    Require(sceNgs2RackDestroy(CustomRack(system, option), nullptr) == SCE_NGS2_OK);

    Require(create(BuiltInRackOption(userFx2, 0x19, nullptr, 4)) == SCE_NGS2_ERROR_INVALID_STATE_SIZE);
    Require(!CreateThrows<std::runtime_error>(BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_GAIN, nullptr, 0)));
    Require(create(BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_GAIN, nullptr, 4)) == SCE_NGS2_ERROR_INVALID_STATE_SIZE);
    const ModuleOptionWords gainOption{sizeof(Ngs2CustomModuleOption), {}};
    Require(CreateThrows<std::runtime_error>(BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_GAIN, &gainOption, 0)));

    const ModuleOptionWords reverb{SCE_NGS2_CUSTOM_REVERB_OPTION_SIZE, {1}};
    const ModuleOptionWords reverbOff{SCE_NGS2_CUSTOM_REVERB_OPTION_SIZE, {0}};
    const ModuleOptionWords reverbSize{16, {1}};
    const ModuleOptionWords reverbWord{SCE_NGS2_CUSTOM_REVERB_OPTION_SIZE, {2}};
    Require(!CreateThrows<std::runtime_error>(BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_REVERB, &reverb, 0)));
    Require(!CreateThrows<std::runtime_error>(BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_REVERB, &reverbOff, 0)));
    Require(create(BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_REVERB, &reverbSize, 0)) == SCE_NGS2_ERROR_INVALID_OPTION_SIZE);
    Require(create(BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_REVERB, &reverbWord, 0)) == SCE_NGS2_ERROR_INVALID_REVERB_OPTION);
    Require(create(BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_REVERB, &reverb, 4)) == SCE_NGS2_ERROR_INVALID_STATE_SIZE);

    const ModuleOptionWords pitchShift{SCE_NGS2_CUSTOM_PITCH_SHIFT_OPTION_SIZE, {0}};
    const ModuleOptionWords pitchShiftWord{SCE_NGS2_CUSTOM_PITCH_SHIFT_OPTION_SIZE, {1}};
    const auto pitchShiftState = SCE_NGS2_CUSTOM_PITCH_SHIFT_STATE_SIZE;
    for (const auto stateSize : {pitchShiftState, 0u}) {
        const auto pitchOption = BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_PITCH_SHIFT, &pitchShift, stateSize);
        Ngs2ContextBufferInfo pitchQuery{};
        Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, &pitchOption.custom_rack_option.rack_option, &pitchQuery) == SCE_NGS2_OK);
        Require(pitchQuery.host_buffer_size != 0);
    }
    const ModuleOptionWords pitchShiftSize{16, {0}};
    Require(create(BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_PITCH_SHIFT, &pitchShiftSize, 0)) == SCE_NGS2_ERROR_INVALID_OPTION_SIZE);
    Require(create(BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_PITCH_SHIFT, &pitchShift, 4)) == SCE_NGS2_ERROR_INVALID_STATE_SIZE);
    Require(create(BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_PITCH_SHIFT, &pitchShiftWord, pitchShiftState)) == SCE_NGS2_ERROR_INVALID_PITCH_SHIFT_OPTION);

    const ModuleOptionWords convolution{64, {}};
    {
        const auto convOption = BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_CONVOLUTION, &convolution, 64);
        Ngs2ContextBufferInfo convQuery{};
        Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, &convOption.custom_rack_option.rack_option, &convQuery) == SCE_NGS2_OK);
        Require(convQuery.host_buffer_size != 0);
    }
    Require(create(BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_CONVOLUTION, &convolution, 4)) == SCE_NGS2_ERROR_INVALID_STATE_SIZE);
    option = BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_CONVOLUTION, &convolution, 64);
    option.custom_rack_option.module[0].dest_buffer_id = 1;
    Require(create(option) == SCE_NGS2_ERROR_INVALID_BUFFER_INDEX);

    option = BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_GAIN, nullptr, 0);
    option.custom_rack_option.num_modules = 2;
    option.custom_rack_option.module[1] = good.custom_rack_option.module[0];
    option.custom_rack_option.module[1].dest_buffer_id = 1;
    Require(create(option) == SCE_NGS2_ERROR_INVALID_BUFFER_INDEX);

    option = good;
    option.custom_rack_option.num_buffers = 0;
    uintptr_t rack = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, &option.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_ERROR_INVALID_NUM_BUFFERS && rack == 0);
    allocCalls = 0;
    const Ngs2BufferAllocator allocator{CountAlloc, CountFree, 0};
    Require(sceNgs2RackCreateWithAllocator(system, SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, &option.custom_rack_option.rack_option, &allocator, &rack) == SCE_NGS2_ERROR_INVALID_NUM_BUFFERS);
    Require(rack == 0 && allocCalls == 0 && calls.setupVoices.empty());

    Ngs2CustomSamplerRackOption sampler{};
    sampler.custom_rack_option.rack_option.size = sizeof(sampler);
    sampler.custom_rack_option.rack_option.max_grain_samples = 512;
    sampler.custom_rack_option.rack_option.max_voices = 1;
    sampler.custom_rack_option.num_modules = 1;
    sampler.custom_rack_option.module[0].module_id = SCE_NGS2_CUSTOM_MODULE_ID_FILTER;
    sampler.max_channel_works = 1;
    sampler.max_waveform_blocks = 1;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &sampler.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_ERROR_INVALID_NUM_BUFFERS);
    sampler.custom_rack_option.num_buffers = SCE_NGS2_CUSTOM_MAX_BUFFERS + 1;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &sampler.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_ERROR_INVALID_NUM_BUFFERS);
    sampler.custom_rack_option.num_buffers = 2;
    sampler.custom_rack_option.module[0].dest_buffer_id = 2;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &sampler.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_ERROR_INVALID_BUFFER_INDEX);
    sampler.custom_rack_option.module[0].dest_buffer_id = 0;
    sampler.custom_rack_option.num_buffers = 1;
    sampler.custom_rack_option.module[0].extra_buffer_id = 1;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &sampler.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_ERROR_INVALID_BUFFER_INDEX);
    Require(rack == 0);
    sampler.custom_rack_option.module[0].extra_buffer_id = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &sampler.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_OK);
    sampler.custom_rack_option.module[0].module_id = SCE_NGS2_CUSTOM_MODULE_ID_GAIN;
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    rack = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &sampler.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_OK);
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    for (const auto count : {1u, 2u, 24u}) {
        sampler.custom_rack_option.num_modules = count;
        for (std::uint32_t index = 0; index < count; ++index) {
            sampler.custom_rack_option.module[index].module_id = SCE_NGS2_CUSTOM_MODULE_ID_FILTER;
        }
        sampler.custom_rack_option.module[count - 1].module_id = SCE_NGS2_CUSTOM_MODULE_ID_USER_FX;
        Ngs2ContextBufferInfo counted{};
        Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &sampler.custom_rack_option.rack_option, &counted) == SCE_NGS2_OK);
        const auto countedInfo = Buffer(counted);
        rack = 0;
        Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &sampler.custom_rack_option.rack_option, &countedInfo, &rack) == SCE_NGS2_OK);
        Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    }
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

struct LegacyUserFxState {
    std::uint32_t calls = 0;
    std::uint32_t flags = 0;
    std::int32_t result = SCE_NGS2_OK;
    float val0 = 0.25f;
    float val1 = 0.5f;
};

static std::int32_t APS5_VABI ProcessLegacy(Ngs2UserFxProcessContext* context) {
    Require(context->user_data1 == 123 && context->user_data2 == 456);
    Require(context->num_channels == 2 && context->num_grain_samples == Grain && context->sample_rate == 48000);
    auto& state = *reinterpret_cast<LegacyUserFxState*>(context->user_data0);
    state.calls++;
    state.flags = context->flags;
    if (state.result != SCE_NGS2_OK) return state.result;
    for (std::uint32_t i = 0; i < context->num_grain_samples; i++) {
        context->channel_data[0][i] = state.val0;
        context->channel_data[1][i] = state.val1;
    }
    return SCE_NGS2_OK;
}

static Ngs2CustomSubmixerRackOption LegacyRackOption(const Ngs2CustomModuleOption* option, std::uint32_t moduleIndex) {
    Ngs2CustomSubmixerRackOption rack{};
    auto& common = rack.custom_rack_option.rack_option;
    common.size = sizeof(rack);
    common.max_grain_samples = 512;
    common.max_voices = 2;
    common.max_matrices = 1;
    common.max_ports = 1;
    rack.custom_rack_option.num_buffers = 1;
    rack.custom_rack_option.state_size = 16;
    rack.custom_rack_option.num_modules = moduleIndex + 1;
    for (std::uint32_t index = 0; index <= moduleIndex; ++index) {
        rack.custom_rack_option.module[index].option = option;
        rack.custom_rack_option.module[index].module_id = 0x19;
    }
    rack.max_channels = 2;
    rack.max_inputs = 1;
    return rack;
}

static void TestCustomLegacyUserFx(std::uint32_t moduleIndex) {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    const Ngs2CustomModuleOption header{sizeof(Ngs2CustomModuleOption)};
    const auto rack = CustomRack(system, LegacyRackOption(nullptr, moduleIndex));
    const auto custom = Voice(rack);
    Control(custom, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 2, 2, 0, 0});
    Patch(custom, master);
    Event(custom, SCE_NGS2_VOICE_EVENT_PLAY);

    LegacyUserFxState state{};
    Control(custom, 0x40001900 | moduleIndex,
            Ngs2CustomVoiceUserFxParam{{}, ProcessLegacy, reinterpret_cast<std::uintptr_t>(&state), 123, 456});

    auto out = Render(system);
    Require(state.calls == 1 && state.flags == 3);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == 0.25f && out[i * 2 + 1] == 0.5f);

    out = Render(system);
    Require(state.calls == 2 && state.flags == 0);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == 0.25f && out[i * 2 + 1] == 0.5f);

    struct BadSizeParam {
        Ngs2VoiceParamHeader header;
        std::uint8_t dummy[10];
    };
    Require(ControlThrows<std::invalid_argument>(custom, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX | 0, BadSizeParam{}));
#ifndef APS5_NGS2_PS4_LIBRARY
    Require(ControlResult(custom, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX | 31, Ngs2CustomVoiceUserFxParam{{}, ProcessLegacy, 0, 0, 0}) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
#else
    Require(ControlThrows<std::invalid_argument>(custom, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX | 31, Ngs2CustomVoiceUserFxParam{{}, ProcessLegacy, 0, 0, 0}));
#endif

    Require(CreateThrows<std::runtime_error>(LegacyRackOption(&header, moduleIndex)));
#ifndef APS5_NGS2_PS4_LIBRARY
    Require(ControlResult(custom, 0x40001d00, Ngs2CustomVoiceUserFxParam{{}, ProcessLegacy, reinterpret_cast<std::uintptr_t>(&state), 123, 456}) ==
            SCE_NGS2_ERROR_INVALID_PARAM_ID);
#endif

    state.result = -1;
    bool failed = false;
    try {
        Render(system);
    } catch (const std::runtime_error&) {
        failed = true;
    }
    Require(failed);
    state.result = SCE_NGS2_OK;

    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);

    const auto rackNullOpt = CustomRack(system, LegacyRackOption(nullptr, moduleIndex));
    const auto voiceNullOpt = Voice(rackNullOpt);
    Control(voiceNullOpt, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 2, 2, 0, 0});
    Patch(voiceNullOpt, master);
    Event(voiceNullOpt, SCE_NGS2_VOICE_EVENT_PLAY);

    LegacyUserFxState state2{};
    state2.val0 = 0.125f;
    state2.val1 = 0.75f;
    Control(voiceNullOpt, 0x40001900 | moduleIndex,
            Ngs2CustomVoiceUserFxParam{{}, ProcessLegacy, reinterpret_cast<std::uintptr_t>(&state2), 123, 456});
    out = Render(system);
    Require(state2.calls == 1 && state2.flags == 3);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == 0.125f && out[i * 2 + 1] == 0.75f);

    Require(sceNgs2RackDestroy(rackNullOpt, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static Ngs2CustomSamplerRackOption LegacySamplerRackOption(const Ngs2CustomModuleOption* option, std::uint32_t moduleIndex) {
    Ngs2CustomSamplerRackOption rack{};
    auto& common = rack.custom_rack_option.rack_option;
    common.size = sizeof(rack);
    common.max_grain_samples = 512;
    common.max_voices = 1;
    common.max_matrices = 1;
    common.max_ports = 1;
    rack.custom_rack_option.num_buffers = 1;
    rack.custom_rack_option.num_modules = moduleIndex + 1;
    for (std::uint32_t index = 0; index <= moduleIndex; ++index) {
        rack.custom_rack_option.module[index].option = option;
        rack.custom_rack_option.module[index].module_id = SCE_NGS2_CUSTOM_MODULE_ID_USER_FX;
    }
    rack.max_channel_works = 1;
    rack.max_waveform_blocks = 1;
    return rack;
}

static std::int32_t APS5_VABI ReplaceSamplerUserFx(Ngs2UserFxProcessContext* context) {
    const auto id = static_cast<std::uint32_t>(context->user_data1);
    const Ngs2CustomVoiceUserFxParam replacement{{}, ProcessLegacy, context->user_data2, 123, 456};
    Require(!ControlThrows<std::runtime_error>(context->user_data0, id, replacement));
    Require(ControlResult(context->user_data0, id + 1, replacement) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
    return SCE_NGS2_OK;
}

static void TestCustomSamplerLegacyUserFx(std::uint32_t moduleIndex) {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    auto option = LegacySamplerRackOption(nullptr, moduleIndex);
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &option.custom_rack_option.rack_option, &query) == SCE_NGS2_OK);
    const auto info = Buffer(query);
    uintptr_t rack = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &option.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_OK);

    const auto voice = Voice(rack);
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_SETUP,
            Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 2, 48000, 0, 0, 0}});
    std::vector<std::int16_t> pcm(Grain * 2 * 8, 16384);
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 1, 0, static_cast<std::uint32_t>(pcm.size() / 2), 0, 0};
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS,
            Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
    Patch(voice, master);
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);

    LegacyUserFxState state{};
    const auto param = Ngs2CustomVoiceUserFxParam{{}, ProcessLegacy, reinterpret_cast<std::uintptr_t>(&state), 123, 456};
    const auto id = SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX | (moduleIndex + FIRST_SAMPLER_POSITION);
    Control(voice, id, param);
    auto out = Render(system);
    Require(state.calls == 1 && state.flags == 3);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == 0.25f && out[i * 2 + 1] == 0.5f);
    out = Render(system);
    Require(state.calls == 2 && state.flags == 0);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == 0.25f && out[i * 2 + 1] == 0.5f);

    LegacyUserFxState next{};
    next.val0 = 0.125f;
    next.val1 = 0.75f;
    Control(voice, id, Ngs2CustomVoiceUserFxParam{{}, ReplaceSamplerUserFx, voice, id, reinterpret_cast<std::uintptr_t>(&next)});
    out = Render(system);
    Require(next.calls == 0);
    for (float sample : out) Require(sample == 0.5f);
    out = Render(system);
    Require(next.calls == 1 && next.flags == 2);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == next.val0 && out[i * 2 + 1] == next.val1);

    Ngs2CustomVoiceUserFxParam invalid{};
    invalid.header = {sizeof(invalid), 0, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX | (moduleIndex + FIRST_SAMPLER_POSITION + 1)};
    Require(sceNgs2VoiceControl(voice, &invalid.header) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
#ifdef APS5_NGS2_PS4_LIBRARY
    invalid.header.id = SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX | 0;
    Require(sceNgs2VoiceControl(voice, &invalid.header) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
#endif
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

struct DelayOption {
    std::uint32_t size = 20;
    std::uint32_t type = 0;
    std::uint32_t maxTaps = 4;
    float maxLength = 1000.0f;
    std::uint32_t reserved = 0;
};

static Ngs2CustomSubmixerRackOption DelayRackOption(const DelayOption& delay, std::uint32_t count) {
    auto option = LegacyRackOption(nullptr, count - 1);
    option.custom_rack_option.rack_option.max_ports = 8;
    for (std::uint32_t index = 0; index < count; ++index) {
        option.custom_rack_option.module[index].module_id = 0x1d;
        option.custom_rack_option.module[index].option = reinterpret_cast<const Ngs2CustomModuleOption*>(&delay);
    }
    return option;
}

static void TestCustomDelayOptionErrors(std::uint32_t count) {
    const auto system = CreateSystem();
    const DelayOption valid{};
    const auto good = DelayRackOption(valid, count);
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, &good.custom_rack_option.rack_option, &query) == SCE_NGS2_OK);
    const auto info = Buffer(query);
    const Ngs2BufferAllocator allocator{CountAlloc, CountFree, 0};
    allocCalls = 0;
    const auto check = [&](const DelayOption& invalid, int expected) {
        auto option = good;
        option.custom_rack_option.module[count - 1].option = reinterpret_cast<const Ngs2CustomModuleOption*>(&invalid);
        uintptr_t rack = 0x1234;
        Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, &option.custom_rack_option.rack_option, &info, &rack) == expected);
        Require(rack == 0x1234);
        Require(sceNgs2RackCreateWithAllocator(system, SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, &option.custom_rack_option.rack_option, &allocator, &rack) == expected);
        Require(rack == 0x1234 && allocCalls == 0);
    };
    for (const auto size : {0u, 4u, 19u, 21u, 24u, std::numeric_limits<std::uint32_t>::max()}) {
        check(DelayOption{size}, static_cast<int>(0x804a8013u));
    }
    for (const auto type : {2u, std::numeric_limits<std::uint32_t>::max()}) {
        check(DelayOption{20, type}, static_cast<int>(0x804a8095u));
    }
    for (const auto type : {0u, 1u}) {
        for (const auto taps : {0u, 9u, std::numeric_limits<std::uint32_t>::max()}) {
            check(DelayOption{20, type, taps}, static_cast<int>(0x804a8096u));
        }
        for (const auto length : {-std::numeric_limits<float>::max(), -1.0f, 0.0f, std::nextafter(1.0f, 0.0f),
                                  std::nextafter(20000.0f, std::numeric_limits<float>::infinity()), std::numeric_limits<float>::max()}) {
            check(DelayOption{20, type, 4, length}, static_cast<int>(0x804a8097u));
        }
    }
    const auto rack = CustomRack(system, good);
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestCustomDelay(std::uint32_t count, const DelayOption& delay, bool useDefault = false) {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    auto option = DelayRackOption(delay, count);
    if (useDefault) {
        for (std::uint32_t index = 0; index < count; ++index) option.custom_rack_option.module[index].option = nullptr;
    }
    const auto rack = CustomRack(system, option);
    const auto custom = Voice(rack);
    Control(custom, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 2, 2, 0, 0});
    Patch(custom, master);
    Event(custom, SCE_NGS2_VOICE_EVENT_PLAY);
    for (const float sample : Render(system)) Require(sample == 0.0f);

    std::vector<std::int16_t> pcm(Grain * 2 * 8);
    for (std::uint32_t i = 0; i < pcm.size() / 2; ++i) {
        pcm[i * 2] = static_cast<std::int16_t>(1000 + i * 17);
        pcm[i * 2 + 1] = static_cast<std::int16_t>(-2000 + static_cast<int>(i) * 11);
    }
    const auto sampler = Sampler(system, pcm);
    Patch(sampler, custom);
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    const auto checkGrain = [&](std::uint32_t grain) {
        const auto out = Render(system);
        for (std::uint32_t i = 0; i < Grain * 2; ++i) {
            const auto offset = grain * Grain * 2 + i;
            Require(out[i] == (offset < 6 ? 0.0f : static_cast<float>(pcm[offset - 6]) / 32768.0f));
        }
    };
    for (std::uint32_t grain = 0; grain < 3; ++grain) checkGrain(grain);

#ifndef APS5_NGS2_PS4_LIBRARY
    for (std::uint32_t index = 0; index < 256; ++index) {
        Ngs2CustomVoiceDelayParam param{{sizeof(Ngs2CustomVoiceDelayParam), 0, 0x40001d00 | index}, 0, 1.0f, 0.0f, 0.0f, 1.0f};
        if ((index & 0xe0u) == 0 && index >= count) {
            Require(sceNgs2VoiceControl(custom, &param.header) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
            continue;
        }
        if ((index & 0xe0u) != 0) {
            bool rejected = false;
            try {
                sceNgs2VoiceControl(custom, &param.header);
            } catch (const std::runtime_error&) {
                rejected = true;
            }
            Require(rejected);
        }
    }
#endif
    checkGrain(3);
    Event(sampler, SCE_NGS2_VOICE_EVENT_STOP_IMM);
    for (const float sample : Render(system)) Require(sample == 0.0f);

#ifndef APS5_NGS2_PS4_LIBRARY
    if (count == 1 && delay.maxLength >= 10.0f) {
        for (const float delayMs : {0.0f, 1.0f}) {
            const auto delaySystem = CreateSystem();
            const auto delayMaster = Mastering(delaySystem, 2);
            auto delayOpt = DelayRackOption(delay, 1);
            if (useDefault) delayOpt.custom_rack_option.module[0].option = nullptr;
            const auto delayRack = CustomRack(delaySystem, delayOpt);
            const auto delayVoice = Voice(delayRack);
            Control(delayVoice, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 2, 2, 0, 0});
            Patch(delayVoice, delayMaster);
            Event(delayVoice, SCE_NGS2_VOICE_EVENT_PLAY);
            const auto tapIndex = useDefault ? 7u : 0u;
            Control(delayVoice, SCE_NGS2_CUSTOM_VOICE_PARAM_DELAY, Ngs2CustomVoiceDelayParam{{}, tapIndex, delayMs, 0.0f, 0.5f, 0.0f});
            std::vector<std::int16_t> impulse(Grain * 2 * 2, 0);
            impulse[0] = 16384;
            impulse[1] = 16384;
            const auto impSampler = Sampler(delaySystem, impulse);
            Patch(impSampler, delayVoice);
            Event(impSampler, SCE_NGS2_VOICE_EVENT_PLAY);
            const auto out = Render(delaySystem);
            const std::size_t tapSample = delayMs == 0.0f ? 3 : 3 + 48;
            Require(std::fabs(out[tapSample * 2] - 0.25f) < 1e-3f);
            Require(std::fabs(out[(tapSample - 1) * 2]) < 1e-4f);
            Require(sceNgs2RackDestroy(delayRack, nullptr) == SCE_NGS2_OK);
            Require(sceNgs2SystemDestroy(delaySystem, nullptr) == SCE_NGS2_OK);
        }
    }
#endif

    option.custom_rack_option.module[0].state_size = 4;
    Require(CreateThrows<std::runtime_error>(option));
    option.custom_rack_option.module[0].state_size = 0;
    option.custom_rack_option.module[0].state_offset = 4;
    Require(CreateThrows<std::runtime_error>(option));
    Ngs2CustomSamplerRackOption samplerOption{};
    samplerOption.custom_rack_option = DelayRackOption(delay, count).custom_rack_option;
    samplerOption.custom_rack_option.rack_option.size = sizeof(samplerOption);
    samplerOption.max_channel_works = 1;
    samplerOption.max_waveform_blocks = 1;
    Require(CreateSamplerThrows<std::runtime_error>(samplerOption));
    for (const auto invalid : {DelayOption{20, 0, 4, std::numeric_limits<float>::quiet_NaN()},
                               DelayOption{20, 0, 4, std::numeric_limits<float>::infinity()}, DelayOption{20, 0, 4, 1000.0f, 1}}) {
        Require(CreateThrows<std::runtime_error>(DelayRackOption(invalid, count)));
    }
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

#ifndef APS5_NGS2_PS4_LIBRARY
static void TestCustomConvolutionState() {
    const auto system = CreateSystem();
    Require(sceNgs2SystemSetGrainSamples(system, 512) == SCE_NGS2_OK);
    const auto id = SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER;
    const Ngs2BufferAllocator allocator{CountAlloc, CountFree, 0};
    for (const auto index : {0u, 1u}) {
        auto option = RackOption(nullptr, 0);
        auto& custom = option.custom_rack_option;
        custom.rack_option.max_voices = 1;
        custom.state_size = 8 + 64;
        custom.num_modules = index + 1;
        if (index != 0) custom.module[0].module_id = SCE_NGS2_CUSTOM_MODULE_ID_CHANNEL_MIXER;
        auto& module = custom.module[index];
        module.module_id = SCE_NGS2_CUSTOM_MODULE_ID_CONVOLUTION;
        const ModuleOptionWords convolution{64, {}};
        if (index != 0) module.option = reinterpret_cast<const Ngs2CustomModuleOption*>(&convolution);
        module.state_size = 64;

        Ngs2ContextBufferInfo query{};
        Require(sceNgs2RackQueryBufferSize(id, &custom.rack_option, &query) == SCE_NGS2_OK && query.host_buffer_size != 0);
        const auto info = Buffer(query);
        allocCalls = 0;
        uintptr_t rack = 0x1234;
        Require(sceNgs2RackCreate(system, id, &custom.rack_option, &info, &rack) == SCE_NGS2_ERROR_INVALID_STATE_OFFSET);
        Require(rack == 0x1234);
        Require(sceNgs2RackCreateWithAllocator(system, id, &custom.rack_option, &allocator, &rack) == SCE_NGS2_ERROR_INVALID_STATE_OFFSET);
        Require(rack == 0x1234 && allocCalls == 0);

        module.state_offset = 8;
        Require(sceNgs2RackCreate(system, id, &custom.rack_option, &info, &rack) == SCE_NGS2_OK);
        Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
        Require(sceNgs2RackCreateWithAllocator(system, id, &custom.rack_option, &allocator, &rack) == SCE_NGS2_OK);
        Require(allocCalls == 1);
        Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);

        module.state_offset = 0;
        module.state_size = 0;
        Require(sceNgs2RackDestroy(CustomRack(system, option), nullptr) == SCE_NGS2_OK);
    }
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}
static void TestNativeSamplerConvolution(bool gainBefore, bool shortSource) {
    constexpr std::uint32_t grain = 512;
    const auto system = CreateSystem();
    Require(sceNgs2SystemSetGrainSamples(system, grain) == SCE_NGS2_OK);
    const auto master = Mastering(system, 2);
    Ngs2CustomSamplerRackOption option{};
    auto& custom = option.custom_rack_option;
    auto& common = custom.rack_option;
    common.size = sizeof(option);
    common.max_grain_samples = grain;
    common.max_voices = 1;
    common.max_ports = 1;
    common.max_matrices = 1;
    custom.num_buffers = 1;
    custom.state_size = 8 + 64;
    const std::uint32_t index = gainBefore ? 1u : 0u;
    custom.num_modules = index + 1;
    if (gainBefore) custom.module[0].module_id = SCE_NGS2_CUSTOM_MODULE_ID_GAIN;
    const ModuleOptionWords convolution{64, {0x200, 0x0008012c}};
    auto& module = custom.module[index];
    module.module_id = SCE_NGS2_CUSTOM_MODULE_ID_CONVOLUTION;
    module.option = reinterpret_cast<const Ngs2CustomModuleOption*>(&convolution);
    module.state_size = 64;
    option.max_channel_works = 1;
    option.max_waveform_blocks = 1;
    const auto id = SCE_NGS2_RACK_ID_CUSTOM_SAMPLER;
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(id, &common, &query) == SCE_NGS2_OK && query.host_buffer_size != 0);
    const auto buffer = Buffer(query);
    const Ngs2BufferAllocator allocator{CountAlloc, CountFree, 0};
    uintptr_t rack = 0x1234;
    allocCalls = 0;
    Require(sceNgs2RackCreate(system, id, &common, &buffer, &rack) == SCE_NGS2_ERROR_INVALID_STATE_OFFSET && rack == 0x1234);
    Require(sceNgs2RackCreateWithAllocator(system, id, &common, &allocator, &rack) == SCE_NGS2_ERROR_INVALID_STATE_OFFSET && rack == 0x1234 && allocCalls == 0);
    module.state_offset = 8;
    Require(sceNgs2RackCreateWithAllocator(system, id, &common, &allocator, &rack) == SCE_NGS2_OK && allocCalls == 1);
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2RackCreate(system, id, &common, &buffer, &rack) == SCE_NGS2_OK);
    const auto voice = Voice(rack);
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_SETUP,
        Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 2, 48000, 0, 0, 0}});
    std::vector<std::int16_t> pcm(grain * 2 * (shortSource ? 1 : 3), 0);
    const std::uint32_t impulseFrame = grain - 8;
    pcm[impulseFrame * 2] = 16384;
    pcm[impulseFrame * 2 + 1] = -8192;
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 1, 0, static_cast<std::uint32_t>(pcm.size() / 2), 0, 0};
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS,
        Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
    Patch(voice, master);
    std::vector<float> ir(grain + 10, 0.0f);
    ir[10] = 0.5f;
    ir[grain + 9] = -0.25f;
    Ngs2CustomVoiceConvolutionParam control{{sizeof(control), 0, SCE_NGS2_CUSTOM_VOICE_PARAM_CONVOLUTION | (index + 1)}, ir.data(), static_cast<std::uint32_t>(ir.size()), 1.0f, 0.0f};
    Require(sceNgs2VoiceControl(voice, &control.header) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
    control.header.id = SCE_NGS2_CUSTOM_VOICE_PARAM_CONVOLUTION | index;
    Require(sceNgs2VoiceControl(voice, &control.header) == SCE_NGS2_OK);
    if (gainBefore) {
        Ngs2CustomVoiceGainParam gain{};
        gain.gain[0] = 1.0f;
        gain.gain[1] = 1.0f;
        Control(voice, SCE_NGS2_CUSTOM_VOICE_PARAM_GAIN | 0, gain);
    }
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
    bool refused = false;
    for (std::uint32_t frame = 0; frame < 4; ++frame) {
        std::vector<float> out;
        try {
            out = Render(system, grain);
        } catch (const std::runtime_error& error) {
            Require(shortSource && std::string(error.what()).find("Convolution tail after the source ends") != std::string::npos);
            refused = true;
            break;
        }
        if (shortSource) continue;
        for (std::uint32_t sample = 0; sample < grain; ++sample) {
            const auto absolute = frame * grain + sample;
            float expected = 0.0f;
            if (absolute == impulseFrame + 3 + 10) expected = 0.25f;
            if (absolute == impulseFrame + 3 + grain + 9) expected = -0.125f;
            if (gainBefore) expected *= static_cast<float>(impulseFrame + 3) / grain;
            Require(std::fabs(out[sample * 2] - expected) < 1e-3f);
            Require(std::fabs(out[sample * 2 + 1] + expected * 0.5f) < 1e-3f);
        }
    }
    Require(refused == shortSource);
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}
#endif

static void TestCustomConvolution(std::uint32_t grain, bool routed = false, std::vector<std::uint32_t> sizes = {}, std::uint32_t lastTap = 0) {
    const auto system = CreateSystem();
    Require(sceNgs2SystemSetGrainSamples(system, grain) == SCE_NGS2_OK);
    const auto master = Mastering(system, 2);
    Ngs2CustomSubmixerRackOption option{};
    option.custom_rack_option.rack_option.size = sizeof(option);
    option.custom_rack_option.rack_option.max_grain_samples = grain;
    option.custom_rack_option.rack_option.max_voices = 1;
    option.custom_rack_option.rack_option.max_ports = 1;
    option.custom_rack_option.rack_option.max_matrices = 1;
    option.custom_rack_option.num_buffers = routed ? 2 : 1;
    option.custom_rack_option.num_modules = 1;
    option.custom_rack_option.state_size = 8 + 64;
    option.custom_rack_option.module[0].module_id = SCE_NGS2_CUSTOM_MODULE_ID_CONVOLUTION;
    option.custom_rack_option.module[0].state_offset = 8;
    option.custom_rack_option.module[0].state_size = 64;
    option.custom_rack_option.module[0].dest_buffer_id = routed ? 1 : 0;
    option.custom_rack_option.port[0].source_buffer_id = routed ? 1 : 0;
    option.max_channels = 2;
    option.max_inputs = 1;
    const struct {
        Ngs2CustomModuleOption header;
        std::uint8_t extra;
    } unsupportedOption{{5}, 0};
    option.custom_rack_option.module[0].option = &unsupportedOption.header;
    Require(CreateThrows<std::runtime_error>(option));
    option.custom_rack_option.module[0].option = nullptr;
    const auto rack = CustomRack(system, option);
    const auto convVoice = Voice(rack);
    Control(convVoice, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 2, 2, 0, 0});
    Patch(convVoice, master);
    Event(convVoice, SCE_NGS2_VOICE_EVENT_PLAY);

    if (lastTap == 0) lastTap = grain + 9;
    std::vector<float> ir(lastTap + 1, 0.0f);
    ir[10] = 0.5f;
    ir.back() = -0.25f;
    Control(convVoice, SCE_NGS2_CUSTOM_VOICE_PARAM_CONVOLUTION, Ngs2CustomVoiceConvolutionParam{{}, ir.data(), static_cast<std::uint32_t>(ir.size()), 1.0f, 0.0f});
    const auto* unreadableIr = reinterpret_cast<const float*>(std::uintptr_t{0x10});
    Require(ControlThrows<std::runtime_error>(convVoice, SCE_NGS2_CUSTOM_VOICE_PARAM_CONVOLUTION,
            Ngs2CustomVoiceConvolutionParam{{}, unreadableIr, 16u * 48000u + 1u, 1.0f, 0.0f}));
    Require(ControlThrows<std::invalid_argument>(convVoice, SCE_NGS2_CUSTOM_VOICE_PARAM_CONVOLUTION,
            Ngs2CustomVoiceConvolutionParam{{}, unreadableIr, 1, 1.0f, 0.0f}));

    std::vector<std::int16_t> impulse(grain * 2 * 3, 0);
    const std::uint32_t impulseSample = grain - 8;
    impulse[impulseSample * 2] = 16384;
    impulse[impulseSample * 2 + 1] = 16384;
    const auto sampler = Sampler(system, impulse);
    Patch(sampler, convVoice);
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    if (sizes.empty()) sizes.assign(3, grain);
    std::uint32_t absolute = 0;
    for (const auto frames : sizes) {
        Require(sceNgs2SystemSetGrainSamples(system, frames) == SCE_NGS2_OK);
        const auto out = Render(system, frames);
        for (std::uint32_t sample = 0; sample < frames; ++sample, ++absolute) {
            float expected = 0.0f;
            if (absolute == impulseSample + 3 + 10) expected = 0.25f;
            if (absolute == impulseSample + 3 + lastTap) expected = -0.125f;
            Require(std::fabs(out[sample * 2] - expected) < 1e-3f);
            Require(std::fabs(out[sample * 2 + 1] - expected) < 1e-3f);
        }
    }
    Event(sampler, SCE_NGS2_VOICE_EVENT_STOP_IMM);
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    Require(sceNgs2SystemSetGrainSamples(system, grain) == SCE_NGS2_OK);
    Render(system, grain);
    Event(sampler, SCE_NGS2_VOICE_EVENT_STOP_IMM);
    Event(convVoice, SCE_NGS2_VOICE_EVENT_STOP_IMM);
    Event(convVoice, SCE_NGS2_VOICE_EVENT_PLAY);
    for (std::uint32_t frame = 0; frame < 2; ++frame) {
        for (const float sample : Render(system, grain)) Require(std::fabs(sample) < 1e-3f);
    }
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestCustomSamplerGain(std::uint32_t bufferCount) {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);

    Ngs2CustomSamplerRackOption option{};
    auto& common = option.custom_rack_option.rack_option;
    common.size = sizeof(option);
    common.max_grain_samples = 512;
    common.max_voices = 1;
    common.max_matrices = 1;
    common.max_ports = 1;
    option.custom_rack_option.num_buffers = bufferCount;
    option.custom_rack_option.num_modules = 1;
    option.custom_rack_option.module[0].module_id = SCE_NGS2_CUSTOM_MODULE_ID_GAIN;
    option.custom_rack_option.module[0].dest_buffer_id = bufferCount - 1;
    option.custom_rack_option.port[0].source_buffer_id = bufferCount - 1;
    option.max_channel_works = 1;
    option.max_waveform_blocks = 1;

    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &option.custom_rack_option.rack_option, &query) == SCE_NGS2_OK);
    const auto info = Buffer(query);
    uintptr_t rack = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &option.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_OK);

    const auto voice = Voice(rack);
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_SETUP,
            Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 2, 48000, 0, 0, 0}});
    std::vector<std::int16_t> pcm(Grain * 2 * 8, 16384);
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 1, 0, static_cast<std::uint32_t>(pcm.size() / 2), 0, 0};
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS,
            Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
    Patch(voice, master);
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);

    Ngs2CustomVoiceGainParam gain{};
    gain.gain[0] = 2.0f;
    gain.gain[1] = -0.5f;
    Control(voice, SCE_NGS2_CUSTOM_VOICE_PARAM_GAIN | FIRST_SAMPLER_POSITION, gain);
    auto out = Render(system);
    for (std::uint32_t i = 0; i < Grain; i++) {
        Require(out[i * 2] == (i < 3 ? 0.0f : 0.5f) * 2.0f * static_cast<float>(i) / Grain);
        Require(out[i * 2 + 1] == (i < 3 ? 0.0f : 0.5f) * -0.5f * static_cast<float>(i) / Grain);
    }
    out = Render(system);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == 1.0f && out[i * 2 + 1] == -0.25f);

    gain.header = {sizeof(gain), 0, SCE_NGS2_CUSTOM_VOICE_PARAM_GAIN | (FIRST_SAMPLER_POSITION + 1)};
    Require(sceNgs2VoiceControl(voice, &gain.header) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
#ifdef APS5_NGS2_PS4_LIBRARY
    gain.header.id = SCE_NGS2_CUSTOM_VOICE_PARAM_GAIN | 0;
    Require(sceNgs2VoiceControl(voice, &gain.header) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
#endif

    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestCustomGain() {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    const auto userFx2 = Module(Gain);
    const auto rack = CustomRack(system, BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_GAIN, nullptr, 0));
    const auto custom = Voice(rack);
    Control(custom, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 2, 2, 0, 0});
    Patch(custom, master);
    Event(custom, SCE_NGS2_VOICE_EVENT_PLAY);
    std::vector<std::int16_t> pcm(Grain * 2 * 8, 16384);
    const auto sampler = Sampler(system, pcm);
    Patch(sampler, custom);
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);

    Ngs2CustomVoiceGainParam gain{};
    gain.gain[0] = 2.0f;
    gain.gain[1] = -0.5f;
    Control(custom, SCE_NGS2_CUSTOM_VOICE_PARAM_GAIN | 0, gain);
    auto out = Render(system);
    for (std::uint32_t i = 0; i < Grain; i++) {
        Require(out[i * 2] == (i < 3 ? 0.0f : 0.5f) * 2.0f * static_cast<float>(i) / Grain);
        Require(out[i * 2 + 1] == (i < 3 ? 0.0f : 0.5f) * -0.5f * static_cast<float>(i) / Grain);
    }
    out = Render(system);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == 1.0f && out[i * 2 + 1] == -0.25f);

    gain.gain[0] = 1.0f;
    Control(custom, SCE_NGS2_CUSTOM_VOICE_PARAM_GAIN | 0, gain);
    out = Render(system);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == 0.5f * (2.0f - static_cast<float>(i) / Grain));

    auto outside = gain;
    outside.gain[2] = 33.0f;
    Control(custom, SCE_NGS2_CUSTOM_VOICE_PARAM_GAIN | 0, outside);
    gain.header = {sizeof(gain), 0, SCE_NGS2_CUSTOM_VOICE_PARAM_GAIN | 1};
    Require(sceNgs2VoiceControl(custom, &gain.header) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
    gain.header.id = SCE_NGS2_CUSTOM_VOICE_PARAM_GAIN;
    Require(sceNgs2VoiceControl(sampler, &gain.header) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
    struct ShortGainParam {
        Ngs2VoiceParamHeader header;
        float gain[2];
    };
    Require(ControlThrows<std::invalid_argument>(custom, SCE_NGS2_CUSTOM_VOICE_PARAM_GAIN | 0, ShortGainParam{}));

    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestCustomUserFxBuffers() {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    const auto userFx2 = Module(Gain);
    auto option = BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_USER_FX, nullptr, 0);
    option.custom_rack_option.num_buffers = 2;
    option.max_inputs = 2;
    option.custom_rack_option.module[0].source_buffer_id = 1;
    option.custom_rack_option.module[0].dest_buffer_id = 0;
    const auto rack = CustomRack(system, option);
    const auto custom = Voice(rack);
    Control(custom, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 2, 2, 0, 0});
    Patch(custom, master);
    Event(custom, SCE_NGS2_VOICE_EVENT_PLAY);
    const std::vector<std::int16_t> loud(Grain * 2 * 8, 16384);
    const std::vector<std::int16_t> quiet(Grain * 2 * 8, 8192);
    const auto first = Sampler(system, loud);
    const auto second = Sampler(system, quiet);
    Patch(first, custom);
    Control(second, SCE_NGS2_VOICE_PARAM_PATCH, Ngs2VoicePatchParam{{}, 0, 1, custom});
    Event(first, SCE_NGS2_VOICE_EVENT_PLAY);
    Event(second, SCE_NGS2_VOICE_EVENT_PLAY);

    for (int grain = 0; grain < 2; grain++) {
        const auto out = Render(system);
        for (std::uint32_t i = 0; i < Grain; i++) {
            const float expected = grain == 0 && i < 3 ? 0.0f : 0.25f;
            Require(out[i * 2] == expected && out[i * 2 + 1] == expected);
        }
    }

    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestCustomSubmixerFilter() {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    const auto userFx2 = Module(Gain);
    auto option = BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_FILTER, nullptr, 0);
    option.custom_rack_option.num_buffers = 2;
    option.max_inputs = 2;
    option.custom_rack_option.module[0].source_buffer_id = 1;
    option.custom_rack_option.module[0].dest_buffer_id = 0;
    const auto rack = CustomRack(system, option);
    const auto custom = Voice(rack);
    Control(custom, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 2, 2, 0, 0});
    Patch(custom, master);
    Event(custom, SCE_NGS2_VOICE_EVENT_PLAY);
    const std::vector<std::int16_t> loud(Grain * 2 * 8, 16384);
    const auto sampler = Sampler(system, loud);
    Control(sampler, SCE_NGS2_VOICE_PARAM_PATCH, Ngs2VoicePatchParam{{}, 0, 1, custom});
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);

    auto out = Render(system);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == (i < 3 ? 0.0f : 0.5f) && out[i * 2 + 1] == out[i * 2]);

    Ngs2CustomVoiceFilterParam filter{};
    filter.channel_mask = 2;
    filter.type = 11;
    filter.param.direct.i0 = 0.25f;
    filter.param.direct.i1 = 0.5f;
    Control(custom, SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER | 0, filter);
    out = Render(system);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == (i == 0 ? 0.125f : 0.375f) && out[i * 2 + 1] == 0.5f);
    out = Render(system);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == 0.375f && out[i * 2 + 1] == 0.5f);

    auto rejected = filter;
    rejected.type = 12;
    Require(ControlResult(custom, SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER | 0, rejected) == SCE_NGS2_ERROR_INVALID_FILTER_TYPE);
    Require(ControlResult(custom, SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER | 1, filter) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
    Control(custom, SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER | 0, Ngs2CustomVoiceFilterParam{});
    out = Render(system);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == 0.5f && out[i * 2 + 1] == 0.5f);

    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static std::vector<float> RenderFilterAcrossRateChange(bool filterFirst, std::uint32_t type) {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    const auto userFx2 = Module(Gain);
    auto option = BuiltInRackOption(userFx2, SCE_NGS2_CUSTOM_MODULE_ID_FILTER, nullptr, 0);
    option.custom_rack_option.num_buffers = 2;
    option.max_inputs = 2;
    option.custom_rack_option.module[0].source_buffer_id = 1;
    option.custom_rack_option.module[0].dest_buffer_id = 0;
    const auto rack = CustomRack(system, option);
    const auto custom = Voice(rack);
    Control(custom, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 2, 2, 0, 0});
    Patch(custom, master);
    Event(custom, SCE_NGS2_VOICE_EVENT_PLAY);

    Ngs2CustomVoiceFilterParam filter{};
    filter.type = type;
    filter.param.fcq.frequency = 12000.0f;
    filter.param.fcq.q = 1.0f;
    filter.param.fcq.level = 1.0f;
    if (!filterFirst) Require(sceNgs2SystemSetSampleRate(system, 96000) == SCE_NGS2_OK);
    Control(custom, SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER | 0, filter);
    Render(system);
    if (filterFirst) Require(sceNgs2SystemSetSampleRate(system, 96000) == SCE_NGS2_OK);

    std::vector<std::int16_t> pcm(Grain * 2 * 8);
    for (std::size_t i = 0; i < pcm.size(); i++) pcm[i] = (i / 8) % 2 == 0 ? 16384 : -16384;
    const auto sampler = Sampler(system, pcm);
    Control(sampler, SCE_NGS2_VOICE_PARAM_PATCH, Ngs2VoicePatchParam{{}, 0, 1, custom});
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    auto out = Render(system);
    const auto next = Render(system);
    out.insert(out.end(), next.begin(), next.end());
    Require(std::any_of(out.begin(), out.end(), [](float sample) { return sample != 0.0f; }));
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    return out;
}

static void TestCustomFilterRateChange() {
    for (const std::uint32_t type : {1u, 9u, 10u}) {
        Require(RenderFilterAcrossRateChange(true, type) == RenderFilterAcrossRateChange(false, type));
    }
}

template <typename TException>
static bool ModuleInfoThrows(uintptr_t rack, std::uint32_t moduleIndex, std::size_t infoSize) {
    Ngs2CustomModuleInfo info;
    std::memset(&info, 0xa5, sizeof(info));
    bool threw = false;
    try {
        sceNgs2CustomRackGetModuleInfo(rack, moduleIndex, &info, infoSize);

    } catch (const TException&) {
        threw = true;
    }
    const auto* bytes = reinterpret_cast<const unsigned char*>(&info);
    for (std::size_t i = 0; i < sizeof(info); i++) Require(bytes[i] == 0xa5);
    return threw;
}

static Ngs2CustomSubmixerRackOption ModuleInfoRackOption(const Ngs2CustomUserFx2ModuleOption* modules) {
    auto option = RackOption(modules, 2);
    auto& first = option.custom_rack_option.module[0];
    first.state_offset = 0x12340;
    first.reserved = 0x11;
    first.reserved2 = 0x22;
    auto& filter = option.custom_rack_option.module[1];
    filter.option = nullptr;
    filter.module_id = SCE_NGS2_CUSTOM_MODULE_ID_FILTER;
    filter.state_size = 0;
    return option;
}

static void TestCustomModuleInfo() {
    const auto system = CreateSystem();
    const Ngs2CustomUserFx2ModuleOption userFx2{{sizeof(Ngs2CustomUserFx2ModuleOption)}, nullptr, nullptr, nullptr, Gain, sizeof(float), sizeof(float), 8, 0x77};
    const Ngs2CustomUserFx2ModuleOption modules[2] = {userFx2, userFx2};
    const auto rack = CustomRack(system, ModuleInfoRackOption(modules));

    Ngs2CustomModuleInfo info;
    std::memset(&info, 0xa5, sizeof(info));
    Require(sceNgs2CustomRackGetModuleInfo(rack, 0, &info, sizeof(info)) == SCE_NGS2_OK);
    Require(info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_USER_FX2 && info.source_buffer_id == 0 && info.extra_buffer_id == 0 && info.dest_buffer_id == 0);
    Require(info.state_offset == 0x2340 && info.state_size == 16 && info.reserved == 0 && info.reserved2 == 0);
    std::memset(&info, 0xa5, sizeof(info));
    Require(sceNgs2CustomRackGetModuleInfo(rack, 1, &info, sizeof(info)) == SCE_NGS2_OK);
    Require(info.module_id == SCE_NGS2_CUSTOM_MODULE_ID_FILTER && info.state_offset == 0 && info.state_size == 0 && info.reserved == 0 && info.reserved2 == 0);

    Require(sceNgs2CustomRackGetModuleInfo(rack, 0, nullptr, sizeof(info)) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    errno = 71;
    Require(sceNgs2CustomRackGetModuleInfo(rack, 0, reinterpret_cast<Ngs2CustomModuleInfo*>(0x10), sizeof(info)) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS && errno == 71);
    Require(sceNgs2CustomRackGetModuleInfo(0x1234, 0, nullptr, sizeof(info)) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    std::memset(&info, 0xa5, sizeof(info));
    Require(sceNgs2CustomRackGetModuleInfo(0x1234, 0, &info, sizeof(info)) == SCE_NGS2_ERROR_INVALID_RACK_HANDLE);
    Require(sceNgs2CustomRackGetModuleInfo(system, 0, &info, sizeof(info)) == SCE_NGS2_ERROR_INVALID_RACK_HANDLE);
    const auto* bytes = reinterpret_cast<const unsigned char*>(&info);
    for (std::size_t i = 0; i < sizeof(info); i++) Require(bytes[i] == 0xa5);
    Require(ModuleInfoThrows<std::invalid_argument>(rack, 2, sizeof(Ngs2CustomModuleInfo)));
    Require(ModuleInfoThrows<std::invalid_argument>(rack, 0, sizeof(Ngs2CustomModuleInfo) - 1));
    Require(ModuleInfoThrows<std::runtime_error>(rack, 0, sizeof(Ngs2CustomModuleInfo) + 8));
    Require(ModuleInfoThrows<std::invalid_argument>(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER), 0, sizeof(Ngs2CustomModuleInfo)));

    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2CustomRackGetModuleInfo(rack, 0, &info, sizeof(info)) == SCE_NGS2_ERROR_INVALID_RACK_HANDLE);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

#ifndef APS5_NGS2_PS4_LIBRARY
static void TestCustomModuleQuery() {
    const auto system = CreateSystem();
    const Ngs2CustomUserFx2ModuleOption userFx2{{sizeof(Ngs2CustomUserFx2ModuleOption)}, nullptr, nullptr, nullptr, Gain, sizeof(float), sizeof(float), 8, 0x77};
    const Ngs2CustomUserFx2ModuleOption modules[2] = {userFx2, userFx2};
    const auto rack = CustomRack(system, ModuleInfoRackOption(modules));

    constexpr std::uint32_t ModuleQuery = 0xf14002;
    constexpr int InvalidRackModuleIndex = static_cast<int>(0x804a8256u);
    Ngs2CustomModuleInfo queried[2];
    std::memset(queried, 0xa5, sizeof(queried));
    Require(sceNgs2RackQueryInfo(rack, ModuleQuery, &queried[0], sizeof(queried)) == SCE_NGS2_OK);
    Require(queried[0].module_id == SCE_NGS2_CUSTOM_MODULE_ID_USER_FX2 && queried[0].source_buffer_id == 0 && queried[0].extra_buffer_id == 0 && queried[0].dest_buffer_id == 0);
    Require(queried[0].state_offset == 0x2340 && queried[0].state_size == 16 && queried[0].reserved == 0 && queried[0].reserved2 == 0);
    const auto* untouched = reinterpret_cast<const unsigned char*>(&queried[1]);
    for (std::size_t i = 0; i < sizeof(queried[1]); i++) Require(untouched[i] == 0xa5);
    std::memset(queried, 0xa5, sizeof(queried));
    Require(sceNgs2RackQueryInfo(rack, (1u << 24) | ModuleQuery, &queried[0], sizeof(queried[0])) == SCE_NGS2_OK);
    Require(queried[0].module_id == SCE_NGS2_CUSTOM_MODULE_ID_FILTER && queried[0].state_offset == 0 && queried[0].state_size == 0 && queried[0].reserved == 0 && queried[0].reserved2 == 0);
    std::memset(queried, 0xa5, sizeof(queried));
    Require(sceNgs2RackQueryInfo(rack, ModuleQuery, nullptr, sizeof(queried[0]) - 1) == SCE_NGS2_ERROR_INVALID_OUT_SIZE);
    Require(sceNgs2RackQueryInfo(rack, (2u << 24) | ModuleQuery, nullptr, sizeof(queried[0])) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    Require(sceNgs2RackQueryInfo(rack, (2u << 24) | ModuleQuery, &queried[0], sizeof(queried[0])) == InvalidRackModuleIndex);
    Require(sceNgs2RackQueryInfo(rack, ModuleQuery, reinterpret_cast<void*>(0x10), sizeof(queried[0])) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    Require(sceNgs2RackQueryInfo(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER), ModuleQuery, &queried[0], sizeof(queried[0])) == InvalidRackModuleIndex);
    const auto* bytesAfterErrors = reinterpret_cast<const unsigned char*>(queried);
    for (std::size_t i = 0; i < sizeof(queried); i++) Require(bytesAfterErrors[i] == 0xa5);

    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2RackQueryInfo(rack, ModuleQuery, &queried[0], sizeof(queried[0])) == SCE_NGS2_ERROR_INVALID_RACK_HANDLE);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}
#endif

static Ngs2CustomSamplerRackOption CustomSamplerOption(std::uint32_t bufferCount, std::uint32_t ports) {
    Ngs2CustomSamplerRackOption option{};
    auto& custom = option.custom_rack_option;
    custom.rack_option.size = sizeof(option);
    custom.rack_option.max_grain_samples = 512;
    custom.rack_option.max_voices = 2;
    custom.rack_option.max_matrices = 1;
    custom.rack_option.max_ports = ports;
    custom.num_buffers = bufferCount;
    option.max_channel_works = 1;
    option.max_waveform_blocks = 1;
    return option;
}

static uintptr_t CustomSamplerVoice(uintptr_t system, const Ngs2CustomSamplerRackOption& option) {
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &option.custom_rack_option.rack_option, &query) == SCE_NGS2_OK);
    const auto info = Buffer(query);
    uintptr_t rack = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &option.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_OK);
    return Voice(rack);
}

#ifndef APS5_NGS2_PS4_LIBRARY
static void SetPositionModules(Ngs2CustomRackOption& custom, std::initializer_list<std::uint32_t> modules) {
    static const ModuleOptionWords convolution{64, {0x200, 0x0008012c}};
    custom.state_size = 8 + 64;
    custom.num_modules = static_cast<std::uint32_t>(modules.size());
    std::uint32_t position = 0;
    for (const auto id : modules) {
        auto& module = custom.module[position++];
        module.module_id = id;
        if (id != SCE_NGS2_CUSTOM_MODULE_ID_CONVOLUTION) continue;
        module.option = reinterpret_cast<const Ngs2CustomModuleOption*>(&convolution);
        module.state_offset = 8;
        module.state_size = 64;
    }
}

static uintptr_t PositionVoice(uintptr_t system, bool sampler, std::initializer_list<std::uint32_t> modules) {
    if (sampler) {
        auto option = CustomSamplerOption(1, 1);
        SetPositionModules(option.custom_rack_option, modules);
        const auto voice = CustomSamplerVoice(system, option);
        Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 2, 48000, 0, 0, 0}});
        return voice;
    }
    auto option = RackOption(nullptr, 0);
    SetPositionModules(option.custom_rack_option, modules);
    const auto voice = Voice(CustomRack(system, option));
    Control(voice, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 2, 2, 0, 0});
    return voice;
}

template<typename TParam>
static void RequireOnlyPosition(uintptr_t voice, std::uint32_t family, std::uint32_t position, const TParam& param) {
    for (std::uint32_t index = 0; index < 4; ++index) {
        Require(ControlResult(voice, family | index, param) == (index == position ? SCE_NGS2_OK : SCE_NGS2_ERROR_INVALID_PARAM_ID));
    }
}

static void TestModuleParamPositions(bool sampler) {
    const auto system = CreateSystem();
    Ngs2CustomVoiceGainParam gain{};
    std::fill(std::begin(gain.gain), std::end(gain.gain), 1.0f);
    const std::vector<float> impulse(16, 0.5f);
    const Ngs2CustomVoiceConvolutionParam convolution{{}, impulse.data(), static_cast<std::uint32_t>(impulse.size()), 1.0f, 0.0f};
    const auto pair = PositionVoice(system, sampler, {SCE_NGS2_CUSTOM_MODULE_ID_GAIN, SCE_NGS2_CUSTOM_MODULE_ID_CONVOLUTION});
    RequireOnlyPosition(pair, SCE_NGS2_CUSTOM_VOICE_PARAM_GAIN, 0, gain);
    RequireOnlyPosition(pair, SCE_NGS2_CUSTOM_VOICE_PARAM_CONVOLUTION, 1, convolution);
    const auto alone = PositionVoice(system, sampler, {SCE_NGS2_CUSTOM_MODULE_ID_CONVOLUTION});
    RequireOnlyPosition(alone, SCE_NGS2_CUSTOM_VOICE_PARAM_CONVOLUTION, 0, convolution);

    const auto mixed = PositionVoice(system, sampler, {SCE_NGS2_CUSTOM_MODULE_ID_USER_FX, SCE_NGS2_CUSTOM_MODULE_ID_CHANNEL_MIXER, SCE_NGS2_CUSTOM_MODULE_ID_GAIN});
    RequireOnlyPosition(mixed, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX, 0, Ngs2CustomVoiceUserFxParam{});
    RequireOnlyPosition(mixed, SCE_NGS2_CUSTOM_VOICE_PARAM_CHANNEL_MIXER, 1, Ngs2CustomVoiceChannelMixerParam{});
    RequireOnlyPosition(mixed, SCE_NGS2_CUSTOM_VOICE_PARAM_GAIN, 2, gain);
    Require(ControlResult(mixed, SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER, Ngs2CustomVoiceFilterParam{}) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}
#endif

static std::vector<float> SamplerBufferOutput(std::uint32_t bufferCount, std::uint32_t output, bool filtered) {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    auto option = CustomSamplerOption(bufferCount, 2);
    auto& custom = option.custom_rack_option;
    const auto source = bufferCount > 1 ? 1u : 0u;
    if (bufferCount > 1) custom.module[custom.num_modules++] = {nullptr, SCE_NGS2_CUSTOM_MODULE_ID_USER_FX, 0, 0, source};
    const auto dest = bufferCount == 4 ? 2u : bufferCount - 1;
    const auto filterIndex = custom.num_modules;
    custom.module[custom.num_modules++] = {nullptr, SCE_NGS2_CUSTOM_MODULE_ID_FILTER, source, 0, dest};
    if (bufferCount == 4) custom.module[custom.num_modules++] = {nullptr, SCE_NGS2_CUSTOM_MODULE_ID_USER_FX, 2, 1, 3};
    custom.port[1].source_buffer_id = output;
    const auto voice = CustomSamplerVoice(system, option);
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_SETUP,
            Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 2, 48000, 0, 0, 0}});
    std::vector<std::int16_t> pcm(Grain * 2 * 4);
    pcm[2 * (Grain - 5)] = 16384;
    pcm[2 * (Grain - 5) + 1] = -8192;
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 0, 0, static_cast<std::uint32_t>(pcm.size() / 2), 0, 0};
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS,
            Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
    if (filtered) {
        Ngs2CustomVoiceFilterParam filter{};
        filter.type = 1;
        filter.channel_mask = 2;
        filter.param.fcq.frequency = 1000.0f;
        filter.param.fcq.q = 0.707f;
        Control(voice, SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER | filterIndex, filter);
    }
    Control(voice, SCE_NGS2_VOICE_PARAM_PATCH, Ngs2VoicePatchParam{{}, 1, 0, master});
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
    auto out = Render(system);
    const auto next = Render(system);
    out.insert(out.end(), next.begin(), next.end());
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    return out;
}

static void TestCustomSamplerBuffers() {
#ifdef APS5_NGS2_PS4_LIBRARY
    Require(CreateSamplerThrows<std::runtime_error>(CustomSamplerOption(2, 1)));
#else
    const auto dry = SamplerBufferOutput(1, 0, false);
    const auto wet = SamplerBufferOutput(1, 0, true);
    Require(dry[2 * (Grain - 2)] == 0.5f && wet[2 * Grain] != 0.0f);
    Require(wet[2 * (Grain - 2) + 1] == -0.25f);
    for (const auto count : {2u, 3u, 4u}) {
        Require(SamplerBufferOutput(count, count - 1, true) == wet);
        Require(SamplerBufferOutput(count, count - 1, false) == dry);
        Require(SamplerBufferOutput(count, 0, true) == dry);
    }
#endif
}

static void TestSamplerBufferGuards() {
    auto option = CustomSamplerOption(2, 1);
    auto& custom = option.custom_rack_option;
    custom.num_modules = 1;
    custom.module[0].module_id = SCE_NGS2_CUSTOM_MODULE_ID_PITCH_SHIFT;
    Require(CreateSamplerThrows<std::runtime_error>(option));
    custom.module[0] = {nullptr, SCE_NGS2_CUSTOM_MODULE_ID_USER_FX, 0, 0, 1};
    custom.port[0].source_buffer_id = 1;
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    const auto voice = CustomSamplerVoice(system, option);
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_SETUP,
            Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 2, 48000, 0, 0, 0}});
    Patch(voice, master);
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
    Event(voice, SCE_NGS2_VOICE_EVENT_PAUSE);
    bool refused = false;
    try {
        Render(system);
    } catch (const std::runtime_error& error) {
        refused = std::string(error.what()).find("multi-buffer custom sampler transitions") != std::string::npos;
    }
    Require(refused);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestCustomFilterCodes() {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 1);
    auto option = CustomSamplerOption(1, 1);
    option.custom_rack_option.num_modules = 1;
    option.custom_rack_option.module[0].module_id = SCE_NGS2_CUSTOM_MODULE_ID_FILTER;
    const auto voice = CustomSamplerVoice(system, option);
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
    std::vector<std::int16_t> pcm(4 * Grain, 0);
    pcm[0] = 16384;
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 0, 0, static_cast<std::uint32_t>(pcm.size()), 0, 0};
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
    Patch(voice, master);

    Ngs2CustomVoiceFilterParam filter{};
    filter.header = {static_cast<std::uint32_t>(sizeof(Ngs2CustomVoiceFilterParam)), 0, SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER};
    filter.type = 1;
    filter.param.fcq.frequency = 1000.0f;
    filter.param.fcq.q = 0.707f;
    Require(sceNgs2VoiceControl(voice, &filter.header) == SCE_NGS2_OK);
    for (const std::uint32_t type : {12u, 100u}) {
        auto rejected = filter;
        rejected.type = type;
        rejected.param.fcq.frequency = 4000.0f;
        Require(sceNgs2VoiceControl(voice, &rejected.header) == SCE_NGS2_ERROR_INVALID_FILTER_TYPE);
    }
    filter.header.id = SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER | 1;
    Require(sceNgs2VoiceControl(voice, &filter.header) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
    Ngs2SamplerVoiceFilterParam sampler{};
    sampler.header = {sizeof(sampler), 0, SCE_NGS2_SAMPLER_VOICE_PARAM_FILTER};
    sampler.location = 1;
    sampler.type = 1;
    sampler.frequency = 1000.0f;
    sampler.q = 0.707f;
    Require(sceNgs2VoiceControl(voice, &sampler.header) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
    const auto plain = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER));
    filter.header = {sizeof(filter), 0, SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER};
    Require(sceNgs2VoiceControl(plain, &filter.header) == SCE_NGS2_ERROR_INVALID_PARAM_ID);

    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
    std::vector<float> out(Grain, -1.0f);
    const Ngs2RenderBufferInfo renderInfo{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
    Require(sceNgs2SystemRender(system, &renderInfo, 1) == SCE_NGS2_OK);
    const float expected[] = {0.0019580326f, 0.00747051649f, 0.0138923051f, 0.019011084f};
    for (std::size_t i = 0; i < 3; i++) Require(out[i] == 0.0f);
    for (std::size_t i = 0; i < std::size(expected); i++) Require(std::abs(out[3 + i] - expected[i]) <= 1e-5f * expected[i]);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    calls = {};
}

#ifndef APS5_NGS2_PS4_LIBRARY
static void TestCustomPitchShiftState() {
    const auto system = CreateSystem();
    const Ngs2BufferAllocator allocator{CountAlloc, CountFree, 0};
    const ModuleOptionWords pitchShift{SCE_NGS2_CUSTOM_PITCH_SHIFT_OPTION_SIZE, {0}};
    const ModuleOptionWords pitchShiftSize{16, {0}};
    const ModuleOptionWords pitchShiftWord{SCE_NGS2_CUSTOM_PITCH_SHIFT_OPTION_SIZE, {1}};
    const auto check = [&](std::uint32_t rackId, Ngs2CustomRackOption& custom) {
        for (const auto index : {0u, 1u}) {
            custom.num_modules = index + 1;
            if (index != 0) {
                custom.module[0] = {};
                custom.module[0].module_id = SCE_NGS2_CUSTOM_MODULE_ID_GAIN;
            }
            auto& module = custom.module[index];
            module = {};
            module.module_id = SCE_NGS2_CUSTOM_MODULE_ID_PITCH_SHIFT;
            if (index != 0) module.option = reinterpret_cast<const Ngs2CustomModuleOption*>(&pitchShift);

            Ngs2ContextBufferInfo query{};
            Require(sceNgs2RackQueryBufferSize(rackId, &custom.rack_option, &query) == SCE_NGS2_OK && query.host_buffer_size != 0);
            const auto info = Buffer(query);

            for (const auto stateSize : {SCE_NGS2_CUSTOM_PITCH_SHIFT_STATE_SIZE, 16u, 32u, 64u}) {
                module.state_size = stateSize;
                if (stateSize == SCE_NGS2_CUSTOM_PITCH_SHIFT_STATE_SIZE) {
                    Ngs2ContextBufferInfo sizedQuery{};
                    Require(sceNgs2RackQueryBufferSize(rackId, &custom.rack_option, &sizedQuery) == SCE_NGS2_OK && sizedQuery.host_buffer_size != 0);
                }
                allocCalls = 0;
                uintptr_t rack = 0x1234;
                Require(sceNgs2RackCreate(system, rackId, &custom.rack_option, &info, &rack) == SCE_NGS2_ERROR_INVALID_STATE_SIZE);
                Require(rack == 0x1234);
                Require(sceNgs2RackCreateWithAllocator(system, rackId, &custom.rack_option, &allocator, &rack) == SCE_NGS2_ERROR_INVALID_STATE_SIZE);
                Require(rack == 0x1234 && allocCalls == 0);
            }

            module.state_size = SCE_NGS2_CUSTOM_PITCH_SHIFT_STATE_SIZE;
            for (const auto [badOption, expected] : {
                     std::pair{&pitchShiftSize, SCE_NGS2_ERROR_INVALID_OPTION_SIZE},
                     std::pair{&pitchShiftWord, SCE_NGS2_ERROR_INVALID_PITCH_SHIFT_OPTION},
                 }) {
                module.option = reinterpret_cast<const Ngs2CustomModuleOption*>(badOption);
                allocCalls = 0;
                uintptr_t rack = 0x1234;
                Require(sceNgs2RackCreate(system, rackId, &custom.rack_option, &info, &rack) == expected);
                Require(rack == 0x1234);
                Require(sceNgs2RackCreateWithAllocator(system, rackId, &custom.rack_option, &allocator, &rack) == expected);
                Require(rack == 0x1234 && allocCalls == 0);
            }

            module.option = index != 0 ? reinterpret_cast<const Ngs2CustomModuleOption*>(&pitchShift) : nullptr;
            module.state_size = 0;
            allocCalls = 0;
            uintptr_t rack = 0;
            Require(sceNgs2RackCreate(system, rackId, &custom.rack_option, &info, &rack) == SCE_NGS2_OK && rack != 0);
            Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
            rack = 0;
            Require(sceNgs2RackCreateWithAllocator(system, rackId, &custom.rack_option, &allocator, &rack) == SCE_NGS2_OK && rack != 0);
            Require(allocCalls == 1);
            Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
        }
    };

    auto submixer = RackOption(nullptr, 0);
    submixer.custom_rack_option.rack_option.max_voices = 1;
    check(SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, submixer.custom_rack_option);

    auto sampler = CustomSamplerOption(1, 1);
    sampler.custom_rack_option.rack_option.max_voices = 1;
    check(SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, sampler.custom_rack_option);

    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}
#endif

static void TestCustomMastering() {
    const auto system = CreateSystem();
    const auto good = MasteringRackOption(2, 1);

    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_MASTERING, &good.custom_rack_option.rack_option, &query) == SCE_NGS2_OK);
    const auto info = Buffer(query);
    uintptr_t rack = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_MASTERING, &good.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_OK);
    const auto voice = Voice(rack);
    Require(sceNgs2VoiceGetState(voice, reinterpret_cast<Ngs2VoiceState*>(0x10), sizeof(Ngs2VoiceState)) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    {
#ifdef _WIN32
        SYSTEM_INFO systemInfo{};
        GetSystemInfo(&systemInfo);
        const auto page = static_cast<std::size_t>(systemInfo.dwPageSize);
        auto* region = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        DWORD previous = 0;
        Require(region != nullptr && VirtualProtect(region + page, page, PAGE_NOACCESS, &previous) != 0);
#else
        const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapping = mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED);
        auto* region = static_cast<std::uint8_t*>(mapping);
        Require(mprotect(region + page, page, PROT_NONE) == 0);
#endif
        auto* header = reinterpret_cast<Ngs2RackInfo*>(region + page - sizeof(Ngs2RackInfo));
        Require(sceNgs2RackGetInfo(rack, header, sizeof(Ngs2RackInfo) + 4096) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    }

    Control(voice, SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_SETUP, Ngs2MasteringVoiceSetupParam{{}, 2, 0});
#ifdef APS5_NGS2_PS4_LIBRARY
    Require(ControlResult(voice, SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_GAIN, Ngs2MasteringVoiceGainParam{{}, 1.0f, 1.0f}) == SCE_NGS2_ERROR_PS4_INVALID_VOICE_CONTROL_ID);
#else
    Require(ControlResult(voice, SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_GAIN, Ngs2MasteringVoiceGainParam{{}, 1.0f, 1.0f}) == SCE_NGS2_ERROR_INVALID_VOICE_CONTROL_ID);
#endif
#ifdef APS5_NGS2_PS4_LIBRARY
    Control(voice, SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_OUTPUT, Ngs2MasteringVoiceOutputParam{{}, 0, 0});
#else
    for (const std::uint32_t id : {0x40030002u, 0x40030003u, 0x40030005u, 0x40030006u}) {
        Require(ControlResult(voice, id, Ngs2MasteringVoiceOutputParam{{}, 0, 0}) == SCE_NGS2_ERROR_INVALID_VOICE_CONTROL_ID);
    }
#endif
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);

    Ngs2VoiceState state{};
    Require(sceNgs2VoiceGetState(voice, &state, sizeof(state)) == SCE_NGS2_OK);
    Require((state.state_flags & SCE_NGS2_VOICE_STATE_FLAG_INUSE) != 0);
    Require(sceNgs2VoiceGetState(voice, &state, sizeof(state) - 1) == SCE_NGS2_ERROR_INVALID_OUT_SIZE);

    std::vector<std::int16_t> pcm(Grain * 2 * 8, 16384);
    const auto sampler = Sampler(system, pcm);
    Patch(sampler, voice);
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);

    auto out = Render(system);
    Require(out.size() == Grain * 2);
    Require(out[0] == 0.0f && out[6] != 0.0f);

    Require(sceNgs2VoiceGetState(voice, &state, sizeof(state)) == SCE_NGS2_OK);
    Require((state.state_flags & SCE_NGS2_VOICE_STATE_FLAG_PLAYING) != 0);

    auto createMastering = [&](const Ngs2CustomMasteringRackOption& opt) {
        uintptr_t r = 0;
        return sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_MASTERING, &opt.custom_rack_option.rack_option, &info, &r);
    };

    auto invalidChannels = good;
    invalidChannels.max_channels = SCE_NGS2_CUSTOM_SUBMIXER_MAX_CHANNELS + 1;
    Require(createMastering(invalidChannels) == SCE_NGS2_ERROR_INVALID_NUM_CHANNELS);

    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

struct MasteringModule {
    std::uint32_t id;
    std::uint32_t offset;
    std::uint32_t size;
};

static Ngs2CustomMasteringRackOption ModulesRackOption(std::uint32_t channels, std::uint32_t state, const std::vector<MasteringModule>& modules) {
    auto option = MasteringRackOption(channels, 1);
    option.custom_rack_option.state_size = state;
    option.custom_rack_option.num_modules = static_cast<std::uint32_t>(modules.size());
    for (std::size_t m = 0; m < modules.size(); m++) {
        auto& info = option.custom_rack_option.module[m];
        info.module_id = modules[m].id;
        info.state_offset = modules[m].offset;
        info.state_size = modules[m].size;
    }
    return option;
}

static Ngs2CustomMasteringRackOption TitleRackOption(std::uint32_t channels) {
    return ModulesRackOption(channels, 172, {{SCE_NGS2_CUSTOM_MODULE_ID_CHANNEL_MIXER, 0, 0}, {SCE_NGS2_CUSTOM_MODULE_ID_PEAK_METER, 16, 156}});
}

#ifndef APS5_NGS2_PS4_LIBRARY
static Ngs2CustomMasteringRackOption OutputRackOption(std::uint32_t channels) {
    return ModulesRackOption(channels, 172, {{SCE_NGS2_CUSTOM_MODULE_ID_CHANNEL_MIXER, 0, 0}, {SCE_NGS2_CUSTOM_MODULE_ID_PEAK_METER, 16, 156}, {SCE_NGS2_CUSTOM_MODULE_ID_OUTPUT, 0, 0}});
}

static int MasteringQuery(const Ngs2CustomMasteringRackOption& option) {
    Ngs2ContextBufferInfo query{};
    return sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_MASTERING, &option.custom_rack_option.rack_option, &query);
}

static bool MasteringQueryThrows(const Ngs2CustomMasteringRackOption& option) {
    try {
        MasteringQuery(option);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}
#endif

static uintptr_t MasteringModulesRack(uintptr_t system, const Ngs2CustomMasteringRackOption& option) {
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_MASTERING, &option.custom_rack_option.rack_option, &query) == SCE_NGS2_OK);
    const auto info = Buffer(query);
    uintptr_t rack = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_MASTERING, &option.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_OK);
    return rack;
}

#ifndef APS5_NGS2_PS4_LIBRARY
static int MasteringCreate(uintptr_t system, const Ngs2CustomMasteringRackOption& option) {
    const auto good = TitleRackOption(2);
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_MASTERING, &good.custom_rack_option.rack_option, &query) == SCE_NGS2_OK);
    const auto info = Buffer(query);
    uintptr_t rack = 0;
    return sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_MASTERING, &option.custom_rack_option.rack_option, &info, &rack);
}
#endif

template <typename TParam>
static int MasteringControl(uintptr_t voice, std::uint32_t id, TParam param) {
    param.header = {static_cast<std::uint16_t>(sizeof(TParam)), 0, id};
    return sceNgs2VoiceControl(voice, &param.header);
}

static uintptr_t ChannelSampler(uintptr_t system, std::uint32_t channels, const std::vector<std::int16_t>& pcm) {
    const auto voice = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER));
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, channels, 48000, 0, 0, 0}});
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 0, 0, static_cast<std::uint32_t>(pcm.size() / channels), 0, 0};
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
    return voice;
}

static std::vector<float> RenderChannels(uintptr_t system, std::uint32_t channels) {
    std::vector<float> out(Grain * channels, -1.0f);
    const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, channels};
    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
    return out;
}

#ifndef APS5_NGS2_PS4_LIBRARY
struct BufferedUserFx {
    std::uint32_t channels;
    std::uint32_t source;
    std::uint32_t extra;
    std::uint32_t dest;
    std::uint32_t calls = 0;
};

static float UserFxInput(std::uint32_t buffer, std::uint32_t channel) {
    return buffer == 2 ? 0.0f : (4 * buffer + channel + 1) * 0.0625f;
}

static std::int32_t APS5_VABI GenerateUserFxInput(Ngs2UserFxProcessContext* context) {
    for (std::uint32_t c = 0; c < context->num_channels; ++c) {
        const float input = UserFxInput(static_cast<std::uint32_t>(context->user_data0), c);
        for (std::uint32_t i = 0; i < context->num_grain_samples; ++i) context->channel_data[c][i] = input;
    }
    return SCE_NGS2_OK;
}

static std::int32_t APS5_VABI ProcessBufferedUserFx(Ngs2UserFxProcessContext* context) {
    Require(context->user_data0 != 0 && context->user_data1 == 123 && context->user_data2 == 456);
    auto& fx = *reinterpret_cast<BufferedUserFx*>(context->user_data0);
    Require(context->num_channels == fx.channels && context->num_grain_samples == Grain && context->sample_rate == 48000);
    Require(context->flags == (fx.calls == 0 ? 3u : 0u));
    ++fx.calls;

    const bool fallback = fx.source == 0 && fx.extra == 0;
    const auto extraBuffer = fallback ? 1u : fx.extra;
    const auto extraSlot = fallback ? 37u : fx.channels;
    Require(context->channel_data != nullptr);
    const auto afterContext = reinterpret_cast<std::uintptr_t>(context) + sizeof(*context);
    Require((reinterpret_cast<std::uintptr_t>(context->channel_data) == afterContext) == !fallback);
    for (std::uint32_t c = 0; c < fx.channels; ++c) {
        auto* source = context->channel_data[c];
        auto* extra = context->channel_data[extraSlot + c];
        Require(source != nullptr && extra != nullptr);
        Require((source == extra) == (fx.source == extraBuffer));
        const float input = UserFxInput(fx.source, c);
        const float extraInput = extraBuffer == fx.dest ? input : UserFxInput(extraBuffer, c);
        for (std::uint32_t i = 0; i < Grain; ++i) {
            Require(source[i] == input);
            Require(extra[i] == extraInput);
            source[i] *= -static_cast<float>(fx.calls);
            if (extra != source) extra[i] = 0.875f;
        }
    }
    return SCE_NGS2_OK;
}

static void TestBufferedUserFx(std::uint32_t numBuffers, BufferedUserFx fx, bool readSource = false) {
    const auto system = CreateSystem();
    const auto master = Mastering(system, fx.channels);
    auto option = LegacyRackOption(nullptr, 0);
    option.max_channels = fx.channels;
    option.max_inputs = 2;
    auto& custom = option.custom_rack_option;
    custom.num_buffers = numBuffers;
    custom.module[0].source_buffer_id = fx.source;
    custom.module[0].extra_buffer_id = fx.extra;
    custom.module[0].dest_buffer_id = fx.dest;
    custom.port[0].source_buffer_id = readSource ? fx.source : fx.dest;
    const auto rack = CustomRack(system, option);
    const auto voice = Voice(rack);
    Control(voice, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, fx.channels, fx.channels, 0, 0});
    Control(voice, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX,
            Ngs2CustomVoiceUserFxParam{{}, ProcessBufferedUserFx, reinterpret_cast<std::uintptr_t>(&fx), 123, 456});
    Patch(voice, master);
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);

    for (std::uint32_t input = 0; input < option.max_inputs; ++input) {
        const auto generator = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER));
        Control(generator, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, fx.channels, 0});
        Control(generator, SCE_NGS2_SUBMIXER_VOICE_PARAM_USER_FX, Ngs2SubmixerVoiceUserFxParam{{}, GenerateUserFxInput, input, 0, 0});
        Control(generator, SCE_NGS2_VOICE_PARAM_PATCH, Ngs2VoicePatchParam{{}, 0, input, voice});
        Event(generator, SCE_NGS2_VOICE_EVENT_PLAY);
    }
    for (std::uint32_t grain = 1; grain <= 2; ++grain) {
        const auto out = RenderChannels(system, fx.channels);
        Require(fx.calls == grain);
        for (std::uint32_t c = 0; c < fx.channels; ++c) {
            const float expected = -UserFxInput(fx.source, c) * grain;
            for (std::uint32_t i = 0; i < Grain; ++i) Require(out[i * fx.channels + c] == expected);
        }
    }
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}
#endif

struct MasteringFixture {
    uintptr_t system;
    uintptr_t rack;
    uintptr_t voice;
    std::vector<std::int16_t> pcm;

    MasteringFixture(const Ngs2CustomMasteringRackOption& option, std::uint32_t channels, std::uint32_t impulse)
        : system(CreateSystem()), pcm(static_cast<std::size_t>(Grain) * channels * 8, 0) {
        rack = MasteringModulesRack(system, option);
        voice = Voice(rack);
        Control(voice, SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_SETUP, Ngs2MasteringVoiceSetupParam{{}, channels, 0});
        Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
        for (std::size_t frame = 0; frame < pcm.size() / channels; frame++) pcm[frame * channels + impulse] = 16384;
        const auto sampler = ChannelSampler(system, channels, pcm);
        Patch(sampler, voice);
        Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    }

    void Destroy() const {
        Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }
};

#ifdef APS5_NGS2_PS4_LIBRARY
static void TestLegacyMasteringModules() {
    const MasteringFixture fixture(TitleRackOption(2), 2, 0);
    auto out = RenderChannels(fixture.system, 2);
    Require(out[(Grain - 1) * 2] == 0.5f && out[(Grain - 1) * 2 + 1] == 0.0f);

    Ngs2CustomVoiceChannelMixerParam matrix{};
    matrix.level[1][0] = 0.5f;
    Require(MasteringControl(fixture.voice, SCE_NGS2_CUSTOM_VOICE_PARAM_CHANNEL_MIXER | 2, matrix) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
    Require(MasteringControl(fixture.voice, SCE_NGS2_CUSTOM_VOICE_PARAM_CHANNEL_MIXER, matrix) == SCE_NGS2_OK);
    out = RenderChannels(fixture.system, 2);
    Require(out[(Grain - 1) * 2] == 0.0f && out[(Grain - 1) * 2 + 1] == 0.25f);
    fixture.Destroy();
}
#else
static void TestCustomMasteringLimits(uintptr_t system, const Ngs2CustomMasteringRackOption& good) {
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_MASTERING, &good.custom_rack_option.rack_option, &query) == SCE_NGS2_OK);
    const auto info = Buffer(query);
    const Ngs2BufferAllocator allocator{CountAlloc, CountFree, 0};
    allocCalls = 0;
    const auto check = [&](std::uint32_t ports, std::uint32_t matrices, int expected) {
        auto option = good;
        auto& common = option.custom_rack_option.rack_option;
        common.max_ports = ports;
        common.max_matrices = matrices;
        uintptr_t rack = 0x1234;
        Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_MASTERING, &common, &info, &rack) == expected);
        Require(rack == 0x1234);
        Require(sceNgs2RackCreateWithAllocator(system, SCE_NGS2_RACK_ID_CUSTOM_MASTERING, &common, &allocator, &rack) == expected);
        Require(rack == 0x1234 && allocCalls == 0);
    };
    for (const auto count : {1u, std::numeric_limits<std::uint32_t>::max()}) {
        check(count, 0, SCE_NGS2_ERROR_INVALID_MAX_PORTS);
        check(0, count, SCE_NGS2_ERROR_INVALID_MAX_MATRICES);
    }

    uintptr_t rack = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_MASTERING, &good.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_OK);
    Ngs2RackInfo rackInfo{};
    Require(sceNgs2RackGetInfo(rack, &rackInfo, sizeof(rackInfo)) == SCE_NGS2_OK);
    Require(rackInfo.max_ports == 0 && rackInfo.max_matrices == 0);
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
}

static void TestCustomMasteringCreation() {
    const auto system = CreateSystem();
    TestCustomMasteringLimits(system, MasteringRackOption(2, 1));
    TestCustomMasteringLimits(system, TitleRackOption(2));
    auto bare = MasteringRackOption(2, 1);
    Require(MasteringQuery(bare) == SCE_NGS2_OK);
    for (const std::uint32_t state : {0u, SCE_NGS2_CUSTOM_MASTERING_MIN_STATE_SIZE - 1}) {
        bare.custom_rack_option.state_size = state;
        Require(MasteringQuery(bare) == SCE_NGS2_ERROR_INVALID_STATE_SIZE);
        Require(MasteringCreate(system, bare) == SCE_NGS2_ERROR_INVALID_STATE_SIZE);
    }
    const auto title = [](std::uint32_t state) { return ModulesRackOption(2, state, {{0x17, 0, 0}, {0x18, 16, 156}}); };
    for (const std::uint32_t state : {172u, 176u, 1024u}) Require(MasteringQuery(title(state)) == SCE_NGS2_OK);
    Require(MasteringQuery(title(0)) == SCE_NGS2_ERROR_INVALID_STATE_SIZE);
    Require(MasteringQuery(title(16)) == SCE_NGS2_ERROR_INVALID_STATE_OFFSET);
    Require(MasteringQuery(title(171)) == SCE_NGS2_ERROR_INVALID_STATE_OFFSET);
    Require(MasteringQuery(ModulesRackOption(2, 172, {{0x18, 16, 156}, {0x17, 0, 0}})) == SCE_NGS2_OK);
    Require(MasteringQuery(OutputRackOption(2)) == SCE_NGS2_OK);
    Require(MasteringQuery(ModulesRackOption(2, 16, {{0x17, 0, 0}})) == SCE_NGS2_OK);
    Require(MasteringQuery(ModulesRackOption(2, 0, {{0x17, 0, 0}})) == SCE_NGS2_ERROR_INVALID_STATE_SIZE);
    Require(MasteringQuery(ModulesRackOption(2, 32, {{0x17, 16, 16}})) == SCE_NGS2_ERROR_INVALID_STATE_SIZE);
    Require(MasteringQuery(ModulesRackOption(2, 32, {{0x17, 16, 4}})) == SCE_NGS2_ERROR_INVALID_STATE_SIZE);
    Require(MasteringQuery(ModulesRackOption(2, 172, {{0x18, 16, 156}})) == SCE_NGS2_OK);
    Require(MasteringQuery(ModulesRackOption(2, 16, {{0x18, 0, 0}})) == SCE_NGS2_OK);
    Require(MasteringQuery(ModulesRackOption(2, 172, {{0x18, 16, 152}})) == SCE_NGS2_ERROR_INVALID_STATE_SIZE);
    Require(MasteringQuery(ModulesRackOption(2, 172, {{0x18, 16, 160}})) == SCE_NGS2_ERROR_INVALID_STATE_SIZE);
    Require(MasteringQuery(ModulesRackOption(2, 156, {{0x18, 0, 156}})) == SCE_NGS2_ERROR_INVALID_STATE_OFFSET);
    Require(MasteringQuery(ModulesRackOption(2, 16, {{0x1a, 0, 0}})) == SCE_NGS2_OK);
    Require(MasteringQuery(ModulesRackOption(2, 172, {{0x18, 0xfffffff0u, 156}})) == SCE_NGS2_ERROR_INVALID_STATE_OFFSET);
    Require(MasteringQuery(ModulesRackOption(2, 172, {{0x18, 17, 156}})) == SCE_NGS2_ERROR_INVALID_STATE_OFFSET);
    Require(MasteringQuery(ModulesRackOption(2, 172, {{0x18, 16, 156}})) == SCE_NGS2_OK);

    auto withOption = TitleRackOption(2);
    for (const std::uint32_t size : {4u, 8u, 16u, 20u}) {
        const Ngs2CustomModuleOption option{size};
        withOption.custom_rack_option.module[0].option = &option;
        Require(MasteringQuery(withOption) == SCE_NGS2_OK);
    }
    const Ngs2CustomModuleOption meterOption{4};
    withOption.custom_rack_option.module[0].option = nullptr;
    withOption.custom_rack_option.module[1].option = &meterOption;
    Require(MasteringQuery(withOption) == SCE_NGS2_ERROR_INVALID_PEAK_METER_BLOCKS);

    Require(MasteringQueryThrows(ModulesRackOption(2, 16, {{0x16, 0, 0}})));
    Require(MasteringQueryThrows(ModulesRackOption(2, 16, {{SCE_NGS2_CUSTOM_MODULE_ID_GAIN, 0, 0}})));
    Require(MasteringQueryThrows(ModulesRackOption(2, 16, {{0x17, 0, 0}, {0x17, 0, 0}})));

    auto noGrain = TitleRackOption(2);
    noGrain.custom_rack_option.rack_option.max_grain_samples = 0;
    Require(MasteringCreate(system, noGrain) == SCE_NGS2_ERROR_INVALID_MAX_GRAIN_SAMPLES);
    auto noChannels = TitleRackOption(2);
    noChannels.max_channels = 0;
    Require(MasteringCreate(system, noChannels) == SCE_NGS2_ERROR_INVALID_NUM_CHANNELS);
    auto noVoices = TitleRackOption(2);
    noVoices.custom_rack_option.rack_option.max_voices = 0;
    Require(MasteringCreate(system, noVoices) == SCE_NGS2_ERROR_INVALID_MAX_VOICES);
    auto shortOption = TitleRackOption(2);
    shortOption.custom_rack_option.rack_option.size = sizeof(Ngs2CustomRackOption);
    Require(MasteringCreate(system, shortOption) == SCE_NGS2_ERROR_INVALID_OPTION_SIZE);
    auto bareOption = MasteringRackOption(2, 1);
    bareOption.custom_rack_option.rack_option.size = sizeof(Ngs2CustomRackOption);
    bool bareInvalid = false;
    try {
        MasteringCreate(system, bareOption);
    } catch (const std::invalid_argument&) {
        bareInvalid = true;
    }
    Require(bareInvalid);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static Ngs2CustomVoiceChannelMixerParam SixBySixMixer() {
    Ngs2CustomVoiceChannelMixerParam matrix{};
    for (std::uint32_t o = 0; o < 6; o++) {
        for (std::uint32_t i = 0; i < 6; i++) matrix.level[o][i] = 0.1f * static_cast<float>(o + 1) + 0.01f * static_cast<float>(i + 1);
    }
    return matrix;
}

static void TestMasteringChannelMixer() {
    for (std::uint32_t impulse = 0; impulse < 6; impulse++) {
        const MasteringFixture fixture(TitleRackOption(6), 6, impulse);
        auto out = RenderChannels(fixture.system, 6);
        for (std::uint32_t i = 0; i < Grain; i++) {
            for (std::uint32_t o = 0; o < 6; o++) Require(out[i * 6 + o] == (i >= 3 && o == impulse ? 0.5f : 0.0f));
        }
        const auto matrix = SixBySixMixer();
        Require(MasteringControl(fixture.voice, SCE_NGS2_CUSTOM_VOICE_PARAM_CHANNEL_MIXER | 0, matrix) == SCE_NGS2_OK);
        out = RenderChannels(fixture.system, 6);
        for (std::uint32_t i = 0; i < Grain; i++) {
            for (std::uint32_t o = 0; o < 6; o++) Require(out[i * 6 + o] == matrix.level[o][impulse] * 0.5f);
        }
        fixture.Destroy();
    }

    const MasteringFixture fixture(TitleRackOption(2), 2, 0);
    Ngs2CustomVoiceChannelMixerParam extremes{};
    extremes.level[0][1] = std::numeric_limits<float>::quiet_NaN();
    extremes.level[1][0] = -100.0f;
    Require(MasteringControl(fixture.voice, SCE_NGS2_CUSTOM_VOICE_PARAM_CHANNEL_MIXER | 0, extremes) == SCE_NGS2_OK);
    auto out = RenderChannels(fixture.system, 2);
    Require(std::isnan(out[(Grain - 1) * 2]) && out[(Grain - 1) * 2 + 1] == -16.0f);
    for (const auto [level, expected] : {std::pair{100.0f, 16.0f}, std::pair{32.0f, 16.0f}, std::pair{-32.5f, -16.0f}}) {
        Ngs2CustomVoiceChannelMixerParam matrix{};
        matrix.level[0][0] = level;
        Require(MasteringControl(fixture.voice, SCE_NGS2_CUSTOM_VOICE_PARAM_CHANNEL_MIXER | 0, matrix) == SCE_NGS2_OK);
        out = RenderChannels(fixture.system, 2);
        Require(out[(Grain - 1) * 2] == expected);
    }

    struct ShortMixerParam {
        Ngs2VoiceParamHeader header;
        float level[2];
    };
    Require(ControlThrows<std::runtime_error>(fixture.voice, SCE_NGS2_CUSTOM_VOICE_PARAM_CHANNEL_MIXER | 0, ShortMixerParam{}));
    fixture.Destroy();
}

static void TestMasteringModuleParams() {
    const MasteringFixture fixture(OutputRackOption(2), 2, 0);
    const auto voice = fixture.voice;
    Require(MasteringControl(voice, 0x40001700, Ngs2CustomVoiceChannelMixerParam{}) == SCE_NGS2_OK);
    for (const std::uint32_t id : {0x40001801u, 0x40001a02u}) Require(MasteringControl(voice, id, AnyModuleParam{}) == SCE_NGS2_OK);
    for (const std::uint32_t id : {0x40001701u, 0x40001800u, 0x40001802u, 0x40001a00u, 0x40001a01u, 0x40001a03u, 0x40001600u, 0x40001500u}) {
        Require(MasteringControl(voice, id, AnyModuleParam{}) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
    }
    Require(ControlThrows<std::runtime_error>(voice, 0x40030001, AnyModuleParam{}));
    for (std::uint32_t id = 0x40030002; id <= 0x40030006; id++) Require(MasteringControl(voice, id, AnyModuleParam{}) == SCE_NGS2_ERROR_INVALID_VOICE_CONTROL_ID);
    for (const std::uint32_t id : {0x30000002u, 0x30000003u, 0x30000004u, 0x30000006u}) Require(MasteringControl(voice, id, AnyModuleParam{}) == SCE_NGS2_ERROR_INVALID_PARAM_ID);
    Require(ControlThrows<std::runtime_error>(voice, SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_SETUP, Ngs2MasteringVoiceSetupParam{{}, 2, 0}));

    for (const std::uint32_t mode : {0u, 1u, 2u}) Require(MasteringControl(voice, 0x40001801, Ngs2VoicePeakMeterParam{{}, mode, 0}) == SCE_NGS2_OK);
    for (const std::uint32_t mode : {3u, 0xffffffffu}) {
        Require(MasteringControl(voice, 0x40001801, Ngs2VoicePeakMeterParam{{}, mode, 0}) == SCE_NGS2_ERROR_INVALID_PEAK_METER_MODE);
    }
    fixture.Destroy();
}

static void TestMasteringPeakMeterState() {
    const MasteringFixture fixture(TitleRackOption(2), 2, 0);
    const auto voice = fixture.voice;
    std::vector<std::uint8_t> state(1024);
    auto* header = reinterpret_cast<Ngs2VoiceState*>(state.data());
    for (const std::size_t size : {16u, 171u}) Require(sceNgs2VoiceGetState(voice, header, size) == SCE_NGS2_ERROR_INVALID_OUT_SIZE);
    for (const std::size_t size : {8u, 172u, 1024u}) {
        std::fill(state.begin(), state.end(), std::uint8_t{0xaa});
        Require(sceNgs2VoiceGetState(voice, header, size) == SCE_NGS2_OK);
        Require((header->state_flags & SCE_NGS2_VOICE_STATE_FLAG_INUSE) != 0 && header->error_code == 0);
        for (std::size_t i = 8; i < size; i++) Require(state[i] == 0);
        for (std::size_t i = size; i < state.size(); i++) Require(state[i] == 0xaa);
    }
    Require(MasteringControl(voice, 0x40001801, Ngs2VoicePeakMeterParam{{}, 1, 0}) == SCE_NGS2_OK);
    Require(sceNgs2VoiceGetState(voice, header, 8) == SCE_NGS2_OK);
    const auto readWord = [&](std::size_t offset) {
        std::uint32_t word = 0;
        std::memcpy(&word, state.data() + offset, sizeof(word));
        return word;
    };
    const auto readLevel = [&](std::size_t index) { return std::bit_cast<float>(readWord(16 + index * sizeof(float))); };
    const auto peakOutput = RenderChannels(fixture.system, 2);
    Require(peakOutput[(Grain - 1) * 2] == 0.5f);
    Require(sceNgs2VoiceGetState(voice, header, 172) == SCE_NGS2_OK);
    Require(readWord(168) == 2 && readLevel(0) == 0.5f && readLevel(1) == 0.0f && readLevel(2) == 0.5f);
    Require(readLevel(3) == 0.0f);
    Require(MasteringControl(voice, 0x40001801, Ngs2VoicePeakMeterParam{{}, 2, 0}) == SCE_NGS2_OK);
    const auto rmsOutput = RenderChannels(fixture.system, 2);
    float squares = 0.0f;
    for (std::uint32_t sample = 0; sample < Grain; ++sample) squares += rmsOutput[2 * sample] * rmsOutput[2 * sample];
    Require(sceNgs2VoiceGetState(voice, header, 172) == SCE_NGS2_OK);
    Require(readWord(168) == 2 && std::abs(readLevel(0) - std::sqrt(squares / Grain)) < 1e-6f);
    Require(readLevel(1) == 0.0f && readLevel(2) == readLevel(0));
    Require(MasteringControl(voice, 0x40001801, Ngs2VoicePeakMeterParam{{}, 0, 0}) == SCE_NGS2_OK);
    RenderChannels(fixture.system, 2);
    Require(sceNgs2VoiceGetState(voice, header, 172) == SCE_NGS2_OK);
    Require(readWord(168) == 0 && readLevel(0) == 0.0f && readLevel(2) == 0.0f);
    fixture.Destroy();

    const MasteringFixture upstreamMeter(ModulesRackOption(2, 176, {{0x18, 20, 156}, {0x17, 0, 0}}), 2, 0);
    Ngs2CustomVoiceChannelMixerParam matrix{};
    matrix.level[0][0] = 0.25f;
    Require(MasteringControl(upstreamMeter.voice, 0x40001701, matrix) == SCE_NGS2_OK);
    Require(MasteringControl(upstreamMeter.voice, 0x40001800, Ngs2VoicePeakMeterParam{{}, 1, 0}) == SCE_NGS2_OK);
    const auto attenuated = RenderChannels(upstreamMeter.system, 2);
    Require(attenuated[(Grain - 1) * 2] == 0.125f);
    Require(sceNgs2VoiceGetState(upstreamMeter.voice, header, 172) == SCE_NGS2_ERROR_INVALID_OUT_SIZE);
    Require(sceNgs2VoiceGetState(upstreamMeter.voice, header, 176) == SCE_NGS2_OK);
    Require(readWord(16) == 0 && std::bit_cast<float>(readWord(20)) == 0.5f && readWord(24) == 0);
    Require(readWord(172) == 2);
    upstreamMeter.Destroy();

    const MasteringFixture plain(ModulesRackOption(2, 16, {{0x17, 0, 0}}), 2, 0);
    Require(sceNgs2VoiceGetState(plain.voice, header, 172) == SCE_NGS2_ERROR_INVALID_OUT_SIZE);
    plain.Destroy();
}

static void TestMasteringPeakMeterStateLargerThanTheBuffer() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t page = info.dwPageSize;
    auto* region = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    DWORD previous = 0;
    Require(region != nullptr && VirtualProtect(region + page, page, PAGE_NOACCESS, &previous) != 0);
#else
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* mapping = mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapping != MAP_FAILED);
    auto* region = static_cast<std::uint8_t*>(mapping);
    Require(mprotect(region + page, page, PROT_NONE) == 0);
#endif
    const MasteringFixture fixture(TitleRackOption(2), 2, 0);
    for (const std::size_t size : {std::size_t{0x80000000}, std::numeric_limits<std::size_t>::max()}) {
        Require(sceNgs2VoiceGetState(fixture.voice, reinterpret_cast<Ngs2VoiceState*>(region), size) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    }
    fixture.Destroy();
}

static void TestMasteringOutputModule() {
    const MasteringFixture fixture(OutputRackOption(2), 2, 0);
    auto out = RenderChannels(fixture.system, 2);
    Require(out[(Grain - 1) * 2] == 0.5f);
    Require(MasteringControl(fixture.voice, 0x40001a02, Ngs2MasteringVoiceOutputParam{{}, 1, 0}) == SCE_NGS2_OK);
    out = RenderChannels(fixture.system, 2);
    for (const float sample : out) Require(sample == 0.0f);
    Require(MasteringControl(fixture.voice, 0x40001a02, Ngs2MasteringVoiceOutputParam{{}, 0, 0}) == SCE_NGS2_OK);
    out = RenderChannels(fixture.system, 2);
    Require(out[(Grain - 1) * 2] == 0.5f);
    fixture.Destroy();
}

static void TestCustomMasteringModules() {
    TestCustomMasteringCreation();
    TestMasteringChannelMixer();
    TestMasteringModuleParams();
    TestMasteringPeakMeterState();
    TestMasteringPeakMeterStateLargerThanTheBuffer();
    TestMasteringOutputModule();
}
#endif

static void TestUserFx2GuestCopy() {
    struct Pair {
        float gain;
        float bias;
    };
    struct State {
        std::vector<std::uint32_t> flags;
        uintptr_t target = 0;
        uintptr_t zeroTarget = 0;
        void* unreadable = nullptr;
        void* straddling = nullptr;
        void* validSplit = nullptr;
        int tick = 0;
        int zeroCalls = 0;
    };
    static constexpr auto SetupPair = [](Ngs2UserFx2SetupContext* context) APS5_VABI -> std::int32_t {
        *static_cast<Pair*>(context->param) = {0.5f, 0.25f};
        return SCE_NGS2_OK;
    };
    static constexpr auto ProcessPair = [](Ngs2UserFx2ProcessContext* context) APS5_VABI -> std::int32_t {
        auto& state = *reinterpret_cast<State*>(context->user_data);
        const auto* pair = static_cast<const Pair*>(context->param);
        state.flags.push_back(context->flags);
        for (std::uint32_t c = 0; c < context->num_output_channels; ++c) {
            for (std::uint32_t i = 0; i < context->num_grain_samples; ++i) {
                context->channel_data[c][i] = context->channel_data[c][i] * pair->gain + pair->bias;
            }
        }
        return SCE_NGS2_OK;
    };
    static constexpr auto ProcessZero = [](Ngs2UserFx2ProcessContext* context) APS5_VABI -> std::int32_t {
        auto& state = *reinterpret_cast<State*>(context->user_data);
        ++state.zeroCalls;
        return SCE_NGS2_OK;
    };
    static constexpr auto SendDeferred = [](Ngs2UserFxProcessContext* context) APS5_VABI -> int {
        auto& state = *reinterpret_cast<State*>(context->user_data0);
        if (state.tick == 0) {
            errno = EDOM;
            Require(ControlResult(state.target, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 0,
                                  Ngs2CustomVoiceUserFx2Param{{}, state.unreadable, sizeof(Pair)}) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
            Require(errno == EDOM);
            errno = EDOM;
            Require(ControlResult(state.target, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 0,
                                  Ngs2CustomVoiceUserFx2Param{{}, state.straddling, sizeof(Pair)}) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
            Require(errno == EDOM);
            errno = EDOM;
            Require(ControlResult(state.zeroTarget, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 0,
                                  Ngs2CustomVoiceUserFx2Param{{}, state.unreadable, 0}) == SCE_NGS2_OK);
            Require(errno == EDOM);
            errno = EDOM;
            Require(ControlResult(state.zeroTarget, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 0,
                                  Ngs2CustomVoiceUserFx2Param{{}, nullptr, 0}) == SCE_NGS2_OK);
            Require(errno == EDOM);
        } else if (state.tick == 1) {
            const Pair next{0.75f, 0.0625f};
            const Pair poison{9.0f, 9.0f};
            std::memcpy(state.validSplit, &next, sizeof(next));
            errno = EDOM;
            Require(ControlResult(state.target, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 0,
                                  Ngs2CustomVoiceUserFx2Param{{}, state.validSplit, sizeof(Pair)}) == SCE_NGS2_OK);
            Require(errno == EDOM);
            std::memcpy(state.validSplit, &poison, sizeof(poison));
        }
        ++state.tick;
        for (std::uint32_t c = 0; c < context->num_channels; ++c) {
            std::fill_n(context->channel_data[c], context->num_grain_samples, 0.0f);
        }
        return SCE_NGS2_OK;
    };

#ifdef _WIN32
    SYSTEM_INFO sysInfo{};
    GetSystemInfo(&sysInfo);
    const std::size_t page = sysInfo.dwPageSize;
    auto* guarded = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    auto* split = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    DWORD previous = 0;
    Require(guarded != nullptr && split != nullptr);
    Require(VirtualProtect(guarded + page, page, PAGE_NOACCESS, &previous) != 0);
#else
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* guardMap = mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    void* splitMap = mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(guardMap != MAP_FAILED && splitMap != MAP_FAILED);
    auto* guarded = static_cast<std::uint8_t*>(guardMap);
    auto* split = static_cast<std::uint8_t*>(splitMap);
    Require(mprotect(guarded + page, page, PROT_NONE) == 0);
#endif
    const float sentinel = 9.0f;
    std::memcpy(guarded + page - sizeof(float), &sentinel, sizeof(sentinel));
    const Pair initialSplit{0.25f, 0.125f};
    std::memcpy(split + page - sizeof(float), &initialSplit, sizeof(initialSplit));

    State state{};
    state.unreadable = guarded + page;
    state.straddling = guarded + page - sizeof(float);
    state.validSplit = split + page - sizeof(float);

    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    const Ngs2CustomUserFx2ModuleOption pairModule{
        {sizeof(Ngs2CustomUserFx2ModuleOption)}, SetupPair, nullptr, nullptr, ProcessPair, 0, sizeof(Pair), 0, reinterpret_cast<std::uintptr_t>(&state)};
    const Ngs2CustomUserFx2ModuleOption zeroModule{
        {sizeof(Ngs2CustomUserFx2ModuleOption)}, nullptr, nullptr, nullptr, ProcessZero, 0, 0, 0, reinterpret_cast<std::uintptr_t>(&state)};
    const auto pairRack = CustomRack(system, RackOption(&pairModule, 1));
    const auto zeroRack = CustomRack(system, RackOption(&zeroModule, 1));
    const auto target = Voice(pairRack);
    const auto zeroTarget = Voice(zeroRack);
    state.target = target;
    state.zeroTarget = zeroTarget;
    Control(target, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 2, 2, 0, 0});
    Control(zeroTarget, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 2, 2, 0, 0});
    Patch(target, master);
    Patch(zeroTarget, master);
    Event(target, SCE_NGS2_VOICE_EVENT_PLAY);
    Event(zeroTarget, SCE_NGS2_VOICE_EVENT_PLAY);

    std::vector<std::int16_t> pcm(Grain * 2 * 14, 16384);
    const auto sampler = Sampler(system, pcm);
    Patch(sampler, target);
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);

    errno = EDOM;
    Require(ControlResult(target, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 0,
                          Ngs2CustomVoiceUserFx2Param{{}, state.unreadable, sizeof(Pair)}) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    Require(errno == EDOM);
    errno = EDOM;
    Require(ControlResult(target, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 0,
                          Ngs2CustomVoiceUserFx2Param{{}, state.straddling, sizeof(Pair)}) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    Require(errno == EDOM);
    auto out = Render(system);
    Require(out[10 * 2] == 0.5f && out[10 * 2 + 1] == 0.5f);
    Require(state.flags.empty());

    const Pair initialParam{0.5f, 0.25f};
    Control(target, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 0, Ngs2CustomVoiceUserFx2Param{{}, &initialParam, sizeof(initialParam)});
    out = Render(system);
    Require(out[10 * 2] == 0.5f && out[10 * 2 + 1] == 0.5f);
    Require(state.flags == (std::vector<std::uint32_t>{3}));
    out = Render(system);
    Require(out[10 * 2] == 0.5f && state.flags == (std::vector<std::uint32_t>{3, 0}));

    errno = EDOM;
    Require(ControlResult(target, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 0,
                          Ngs2CustomVoiceUserFx2Param{{}, state.unreadable, sizeof(Pair)}) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    Require(errno == EDOM);
    errno = EDOM;
    Require(ControlResult(target, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 0,
                          Ngs2CustomVoiceUserFx2Param{{}, state.straddling, sizeof(Pair)}) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    Require(errno == EDOM);
    errno = EDOM;
    Require(ControlResult(zeroTarget, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 0,
                          Ngs2CustomVoiceUserFx2Param{{}, state.unreadable, 0}) == SCE_NGS2_OK);
    Require(errno == EDOM);
    errno = EDOM;
    Require(ControlResult(zeroTarget, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 0,
                          Ngs2CustomVoiceUserFx2Param{{}, nullptr, 0}) == SCE_NGS2_OK);
    Require(errno == EDOM);
    out = Render(system);
    Require(out[10 * 2] == 0.5f && out[10 * 2 + 1] == 0.5f);
    Require(state.flags == (std::vector<std::uint32_t>{3, 0, 0}));

    errno = EDOM;
    Require(ControlResult(target, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 | 0,
                          Ngs2CustomVoiceUserFx2Param{{}, state.validSplit, sizeof(Pair)}) == SCE_NGS2_OK);
    Require(errno == EDOM);
    out = Render(system);
    Require(out[10 * 2] == 0.25f && out[10 * 2 + 1] == 0.25f);
    Require(state.flags == (std::vector<std::uint32_t>{3, 0, 0, 2}));

    const auto sender = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER));
    Control(sender, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, 2, 0});
    Control(sender, SCE_NGS2_SUBMIXER_VOICE_PARAM_USER_FX,
            Ngs2SubmixerVoiceUserFxParam{{}, SendDeferred, reinterpret_cast<std::uintptr_t>(&state), 0, 0});
    Patch(sender, master);
    Event(sender, SCE_NGS2_VOICE_EVENT_PLAY);

    out = Render(system);
    Require(state.tick == 1 && out[10 * 2] == 0.25f && state.flags == (std::vector<std::uint32_t>{3, 0, 0, 2, 0}));
    out = Render(system);
    Require(state.tick == 2 && out[10 * 2] == 0.25f && state.flags == (std::vector<std::uint32_t>{3, 0, 0, 2, 0, 0}));
    out = Render(system);
    Require(state.tick == 3 && out[10 * 2] == 0.4375f && out[10 * 2 + 1] == 0.4375f);
    Require(state.flags == (std::vector<std::uint32_t>{3, 0, 0, 2, 0, 0, 2}));
    Require(state.zeroCalls > 0);

    Require(sceNgs2RackDestroy(pairRack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2RackDestroy(zeroRack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
#ifdef _WIN32
    Require(VirtualFree(guarded, 0, MEM_RELEASE) != 0);
    Require(VirtualFree(split, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(guarded, 2 * page) == 0);
    Require(munmap(split, 2 * page) == 0);
#endif
}

int main() {
    TestUserFx2GuestCopy();
    for (const auto count : {1u, 2u, 24u}) {
        TestCustomDelayOptionErrors(count);
        for (const auto delay : {DelayOption{}, DelayOption{20, 1, 1, 1.0f, 0}, DelayOption{20, 1, 8, 20000.0f, 0}}) {
            TestCustomDelay(count, delay);
        }
    }
    TestCustomDelay(1, DelayOption{20, 1, 8, 20000.0f, 0}, true);
    TestCustomConvolution(Grain);
    TestCustomConvolution(192);
    TestCustomConvolution(Grain, true);
    for (const bool routed : {false, true}) {
        TestCustomConvolution(512, routed, {512, 64, 320, 256});
        TestCustomConvolution(512, routed, {512, 64, 320, 256, 512, 512, 448}, 2048);
    }
    TestUserFxChain();
    TestWideCustomSubmixer();
    TestRackOptions();
    TestCustomRackChecks();
#ifndef APS5_NGS2_PS4_LIBRARY
    TestCustomConvolutionState();
    TestNativeSamplerConvolution(false, false);
    TestNativeSamplerConvolution(true, false);
    TestNativeSamplerConvolution(false, true);
    TestCustomFilterResetIndex();
#endif
    TestCustomSampler();
#ifndef APS5_NGS2_PS4_LIBRARY
    TestCustomFilter();
#endif
    for (const auto moduleIndex : {0u, 1u, 23u}) TestCustomLegacyUserFx(moduleIndex);
    for (const auto moduleIndex : {0u, 1u}) TestCustomSamplerLegacyUserFx(moduleIndex);
    TestCustomSamplerGain(1);
#ifndef APS5_NGS2_PS4_LIBRARY
    TestModuleParamPositions(false);
    TestModuleParamPositions(true);
    TestCustomSamplerGain(2);
    TestSamplerBufferGuards();
#endif
    TestCustomSamplerBuffers();
    TestCustomGain();
    TestCustomUserFxBuffers();
#ifndef APS5_NGS2_PS4_LIBRARY
    TestBufferedUserFx(2, {2, 0, 1, 1});
    TestBufferedUserFx(2, {4, 0, 1, 0});
    TestBufferedUserFx(2, {2, 1, 0, 0});
    TestBufferedUserFx(2, {2, 1, 0, 0}, true);
    TestBufferedUserFx(2, {2, 1, 1, 1});
    TestBufferedUserFx(2, {2, 0, 0, 1});
    TestBufferedUserFx(3, {2, 0, 0, 2});
    TestBufferedUserFx(3, {2, 0, 2, 0});
    TestCustomSubmixerFilter();
    TestCustomFilterRateChange();
#endif
    TestCustomModuleInfo();
#ifndef APS5_NGS2_PS4_LIBRARY
    TestCustomModuleQuery();
    TestCustomFilterCodes();
    TestCustomPitchShiftState();
#endif
    TestCustomMastering();
#ifdef APS5_NGS2_PS4_LIBRARY
    TestLegacyMasteringModules();
#else
    TestCustomMasteringModules();
#endif
    return 0;
}
