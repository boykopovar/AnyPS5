#include "prx/libSceNgs2.native/tests/Ngs2Test.hpp"
#include "Ngs2Test.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iterator>
#include <numbers>
#include <numeric>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef APS5_NGS2_PS4_LIBRARY
static constexpr bool Ps4Library = true;
#else
static constexpr bool Ps4Library = false;
#endif

static uintptr_t Sampler(uintptr_t system, const std::vector<std::int16_t>& pcm, std::uint32_t repeats, uintptr_t* rack = nullptr) {
    const auto created = CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER);
    if (rack != nullptr) *rack = created;
    const auto voice = Voice(created);
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), repeats, 0, static_cast<std::uint32_t>(pcm.size()), 0, 0x55};
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
    return voice;
}

static std::vector<std::uint32_t> callbackFlags;
static void APS5_VABI OnBlock(const Ngs2VoiceCallbackInfo* info) {
    Require(info->callback_data == 7 && info->user_data == 0x55);
    callbackFlags.push_back(info->flag);
}

static std::vector<std::int16_t> RenderI16(uintptr_t system, std::uint32_t grain = Grain) {
    std::vector<std::int16_t> out(grain, -1);
    const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(std::int16_t), SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1};
    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
    return out;
}

static std::int16_t TowardZero(std::int16_t sample) {
    return static_cast<std::int16_t>(sample > 0 ? sample - 1 : sample < 0 ? sample + 1 : 0);
}

static std::int16_t Ps5I16(float sample) {
    return static_cast<std::int16_t>(std::clamp(sample * 32767.0f, -32767.0f, 32767.0f));
}

static void TestErrorsAndInfo() {
    Ngs2SystemOption option{};
    Require(sceNgs2SystemResetOption(&option) == SCE_NGS2_OK);
    Require(option.size == sizeof(option) && option.max_grain_samples == 512 && option.num_grain_samples == 256 && option.sample_rate == 48000);
    Require(sceNgs2SystemQueryBufferSize(&option, nullptr) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_SAMPLER, nullptr, nullptr) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);

    Ngs2SystemInfo info{};
    Require(sceNgs2SystemGetInfo(0x1234, &info, sizeof(info)) == static_cast<int>(0x804A8201u));
    Require(sceNgs2RackDestroy(0x1234, nullptr) == static_cast<int>(0x804A8202u));

    const auto system = CreateSystem();
    const auto rack = CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER);
    Ngs2RackInfo rackInfo{};
    Require(sceNgs2RackGetInfo(0x1234, &rackInfo, sizeof(rackInfo)) == SCE_NGS2_ERROR_INVALID_RACK_HANDLE);
    Require(sceNgs2RackGetInfo(rack, nullptr, sizeof(rackInfo)) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    Require(sceNgs2RackGetInfo(rack, &rackInfo, sizeof(rackInfo) - 1) == SCE_NGS2_ERROR_INVALID_OUT_SIZE);
    Require(sceNgs2RackGetInfo(rack, &rackInfo, sizeof(rackInfo)) == SCE_NGS2_OK);
    Require(rackInfo.rack_handle == rack && rackInfo.owner_system_handle == system && rackInfo.rack_id == SCE_NGS2_RACK_ID_SAMPLER && rackInfo.type == 0);
    Require(rackInfo.uid != 0 && rackInfo.max_voices == 256 && rackInfo.max_channel_works == 256 && rackInfo.max_grain_samples == 512);
    Require(rackInfo.max_ports == 8 && rackInfo.max_matrices == 1 && rackInfo.active_voice_count == 0 && rackInfo.name[0] == '\0');
    Ngs2SubmixerRackOption named{};
    named.rack_option.size = sizeof(named);
    for (auto& c : named.rack_option.name) c = 'n';
    named.rack_option.max_grain_samples = 256;
    named.rack_option.max_voices = 2;
    named.rack_option.max_matrices = 1;
    named.rack_option.max_ports = 2;
    named.max_channels = 2;
    named.max_inputs = 3;
    named.num_peak_meter_blocks = 8;
    Ngs2ContextBufferInfo namedQuery{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_SUBMIXER, &named.rack_option, &namedQuery) == SCE_NGS2_OK);
    const auto namedBuffer = Buffer(namedQuery);
    uintptr_t namedRack = 0;
    Require(TestRackCreate(system, SCE_NGS2_RACK_ID_SUBMIXER, &named.rack_option, &namedBuffer, &namedRack) == SCE_NGS2_OK);
    Ngs2RackInfo namedInfo{};
    Require(sceNgs2RackGetInfo(namedRack, &namedInfo, sizeof(namedInfo)) == SCE_NGS2_OK);
    Require(namedInfo.name[0] == 'n' && namedInfo.name[62] == 'n' && namedInfo.name[63] == '\0');
    Require(namedInfo.type == 1 && namedInfo.rack_id == SCE_NGS2_RACK_ID_SUBMIXER && namedInfo.uid != rackInfo.uid && namedInfo.max_grain_samples == 256);
    Require(namedInfo.max_voices == 2 && namedInfo.max_ports == 2 && namedInfo.max_inputs == 3 && namedInfo.max_channel_works == 4);
    Require(namedInfo.buffer_info.host_buffer == namedBuffer.host_buffer && namedInfo.render_count == 0);
    uintptr_t named0 = 0;
    Require(sceNgs2RackGetVoiceHandle(namedRack, 0, &named0) == SCE_NGS2_OK);
    Control(named0, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, 2, 0});
    Event(named0, SCE_NGS2_VOICE_EVENT_PLAY);
    Require(sceNgs2RackGetInfo(namedRack, &namedInfo, sizeof(namedInfo)) == SCE_NGS2_OK && namedInfo.active_voice_count == 1);
    Ngs2VoiceChannelsInfo stereoInfo{};
    Require(sceNgs2VoiceQueryInfo(named0, SCE_NGS2_VOICE_INFO_CHANNELS, &stereoInfo, sizeof(stereoInfo)) == SCE_NGS2_OK && stereoInfo.num_channels == 2);
    Require(sceNgs2SystemGetInfo(system, nullptr, sizeof(info)) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    Require(sceNgs2SystemGetInfo(system, &info, sizeof(info) - 1) == SCE_NGS2_ERROR_INVALID_OUT_SIZE);
    Require(sceNgs2SystemGetInfo(system, &info, sizeof(info)) == SCE_NGS2_OK);
    Require(info.system_handle == system && info.uid != 0 && info.rack_count == 2 && info.sample_rate == 48000);
    Require(info.num_grain_samples == Grain && info.max_grain_samples == 512 && info.render_count == 0);

    Ngs2ContextBufferInfo released{};
    Require(sceNgs2SystemDestroy(system, &released) == SCE_NGS2_OK && released.host_buffer != nullptr);
    Require(sceNgs2SystemGetInfo(system, &info, sizeof(info)) == SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE);
}

static void TestPcmBlockEnd() {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 1);
    std::vector<std::int16_t> pcm;
    for (int i = 0; i < static_cast<int>(Grain) + 4; i++) pcm.push_back(static_cast<std::int16_t>(i * 1000 - 4000));
    const auto sampler = Sampler(system, pcm, 0);
    Patch(sampler, master);
    Ngs2VoicePortInfo portInfo{};
    Require(sceNgs2VoiceGetPortInfo(sampler, 0, nullptr, sizeof(portInfo)) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    Require(sceNgs2VoiceGetPortInfo(sampler, 0, &portInfo, sizeof(portInfo) - 1) == SCE_NGS2_ERROR_INVALID_OUT_SIZE);
    Require(sceNgs2VoiceGetPortInfo(sampler, 0, &portInfo, sizeof(portInfo)) == SCE_NGS2_OK);
    Require(portInfo.dest_handle == master && portInfo.matrix_id == -1 && portInfo.volume == 1.0f);
    Control(sampler, SCE_NGS2_VOICE_PARAM_PORT_VOLUME, Ngs2VoicePortVolumeParam{{}, 0, 0.5f});
    Control(sampler, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
    Require(sceNgs2VoiceGetPortInfo(sampler, 0, &portInfo, sizeof(portInfo)) == SCE_NGS2_OK);
    Require(portInfo.dest_handle == master && portInfo.matrix_id == 0 && portInfo.volume == 0.5f);
    Control(sampler, SCE_NGS2_VOICE_PARAM_PORT_VOLUME, Ngs2VoicePortVolumeParam{{}, 0, 1.0f});
    Control(sampler, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, -1});
    Require(sceNgs2VoiceGetPortInfo(sampler, 1, &portInfo, sizeof(portInfo)) == SCE_NGS2_OK && portInfo.dest_handle == 0);
    bool portOutOfRange = false;
    try { sceNgs2VoiceGetPortInfo(sampler, 8, &portInfo, sizeof(portInfo)); } catch (const std::invalid_argument&) { portOutOfRange = true; }
    Require(portOutOfRange);
    Ngs2VoiceChannelsInfo channelsInfo{};
    Require(sceNgs2VoiceQueryInfo(sampler, SCE_NGS2_VOICE_INFO_CHANNELS, nullptr, sizeof(channelsInfo)) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    Require(sceNgs2VoiceQueryInfo(sampler, SCE_NGS2_VOICE_INFO_CHANNELS, &channelsInfo, sizeof(channelsInfo) - 1) == SCE_NGS2_ERROR_INVALID_OUT_SIZE);
    Require(sceNgs2VoiceQueryInfo(sampler, SCE_NGS2_VOICE_INFO_CHANNELS, &channelsInfo, sizeof(channelsInfo)) == SCE_NGS2_OK);
    Require(channelsInfo.num_channels == 1 && channelsInfo.reserved == 0);
    bool unknownInfo = false;
    try { sceNgs2VoiceQueryInfo(sampler, 0x4000, &channelsInfo, sizeof(channelsInfo)); } catch (const std::runtime_error&) { unknownInfo = true; }
    Require(unknownInfo);
    Control(sampler, SCE_NGS2_VOICE_PARAM_CALLBACK, Ngs2VoiceCallbackParam{{}, OnBlock, 7, SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END, 0});
    Require(Flags(sampler) == 0);
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    Require(Flags(sampler) == SCE_NGS2_VOICE_STATE_FLAG_INUSE);

    callbackFlags.clear();
    auto out = RenderI16(system);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i] == (i < 3 ? 0 : TowardZero(pcm[i - 3])));
    Require(Flags(sampler) == (SCE_NGS2_VOICE_STATE_FLAG_INUSE | SCE_NGS2_VOICE_STATE_FLAG_PLAYING) && callbackFlags.empty());

    Ngs2SamplerVoiceState state{};
#ifdef APS5_NGS2_PS4_LIBRARY
    Require(sceNgs2VoiceGetState(sampler, &state.voice_state, sizeof(Ngs2VoiceState) + 1) == SCE_NGS2_ERROR_INVALID_OUT_SIZE);
#else
    Require(sceNgs2VoiceGetState(sampler, &state.voice_state, sizeof(state) - 8) == SCE_NGS2_ERROR_INVALID_OUT_SIZE);
#endif
    Require(sceNgs2VoiceGetState(sampler, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
    Require(state.num_decoded_samples == Grain && state.decoded_data_size == Grain * 2 && state.user_data == 0x55);
    Require(state.waveform_data == pcm.data() + Grain);
#ifdef APS5_NGS2_PS4_LIBRARY
    {
        struct GuardedVoiceState {
            std::uint64_t before;
            Ngs2VoiceState state;
            std::uint64_t after;
        } common{UINT64_MAX, {UINT32_MAX, -1}, UINT64_MAX};
        Require(sceNgs2VoiceGetState(sampler, &common.state, sizeof(common.state)) == SCE_NGS2_OK);
        Require(common.state.state_flags == state.voice_state.state_flags && common.state.error_code == state.voice_state.error_code);
        Require(common.before == UINT64_MAX && common.after == UINT64_MAX);
        struct GuardedPs4State {
            std::uint64_t before;
            Ngs2Ps4SamplerVoiceState state;
            std::uint64_t after;
        } ps4{UINT64_MAX, {}, UINT64_MAX};
        Require(sceNgs2VoiceGetState(sampler, reinterpret_cast<Ngs2VoiceState*>(&ps4.state), sizeof(ps4.state)) == SCE_NGS2_OK);
        Require(ps4.state.num_decoded_samples == Grain && ps4.state.decoded_data_size == Grain * 2 && ps4.state.user_data == 0x55);
        Require(ps4.state.waveform_data == pcm.data() + Grain);
        Require(ps4.before == UINT64_MAX && ps4.after == UINT64_MAX);
    }
#endif

    out = RenderI16(system);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i] == (Grain + i - 3 < pcm.size() ? TowardZero(pcm[Grain + i - 3]) : 0));
    Require(callbackFlags.size() == 1 && callbackFlags[0] == SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END);
    Require(Flags(sampler) == 0);
    Require(sceNgs2VoiceGetState(sampler, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
    Require(state.num_decoded_samples == 0 && state.waveform_data == nullptr);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestPatchToRackHandle() {
    const auto system = CreateSystem();
    const auto masteringRack = CreateRack(system, SCE_NGS2_RACK_ID_MASTERING);
    const auto master = Voice(masteringRack);
    Control(master, SCE_NGS2_MASTERING_VOICE_PARAM_SETUP, Ngs2MasteringVoiceSetupParam{{}, 1, 0});
    Control(master, SCE_NGS2_MASTERING_VOICE_PARAM_OUTPUT, Ngs2MasteringVoiceOutputParam{{}, 0, 0});
    Event(master, SCE_NGS2_VOICE_EVENT_PLAY);

    const std::vector<std::int16_t> pcm(Grain, 16384);
    const auto sampler = Sampler(system, pcm, 0);
    Control(sampler, SCE_NGS2_VOICE_PARAM_PATCH, Ngs2VoicePatchParam{{}, 0, 0, masteringRack});

    Ngs2VoicePortInfo port{};
    Require(sceNgs2VoiceGetPortInfo(sampler, 0, &port, sizeof(port)) == SCE_NGS2_OK);
    Require(port.dest_handle == master && port.dest_input_id == 0);
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    const auto out = RenderI16(system);
    for (std::uint32_t i = 0; i < Grain; ++i) Require(out[i] == (i < 3 ? 0 : TowardZero(pcm[i - 3])));
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static bool Near(float a, float b) {
    return std::fabs(a - b) < 1e-4f;
}

static bool PanThrows(Ngs2PanWork* work, const Ngs2PanParam* params, std::uint32_t numParams, std::uint32_t format) {
    float out[64] = {};
    try { sceNgs2PanGetVolumeMatrix(work, params, numParams, format, out); } catch (const std::exception&) { return true; }
    return false;
}

static bool PanInitThrows(Ngs2PanWork* work, const float* angles, float unitAngle, std::uint32_t numSpeakers) {
    try { sceNgs2PanInit(work, angles, unitAngle, numSpeakers); } catch (const std::exception&) { return true; }
    return false;
}

struct PanCase {
    std::vector<float> angles;
    float unitAngle;
    std::uint32_t numSpeakers;
    std::vector<Ngs2PanParam> params;
    std::uint32_t format;
    std::vector<float> expected;
};

static void TestPan() {
    const float pi = std::numbers::pi_v<float>;
    Ngs2PanWork work{};
    Require(sceNgs2PanInit(&work, nullptr, 360.0f, 2) == SCE_NGS2_OK);
    Require(work.num_speakers == 2 && work.unit_angle == 360.0f);
    Require(work.speaker_angles[0] == 90.0f && work.speaker_angles[1] == 270.0f && work.speaker_angles[2] == 450.0f);
    Require(sceNgs2PanInit(&work, nullptr, 2.0f * pi, 2) == SCE_NGS2_OK && work.unit_angle == 2.0f * pi);
    Require(work.speaker_angles[0] == 90.0f / 180.0f * pi && work.speaker_angles[1] == 270.0f / 180.0f * pi && work.speaker_angles[2] == 450.0f);
    Require(sceNgs2PanInit(&work, nullptr, 100.0f, 4) == SCE_NGS2_OK && work.unit_angle == 360.0f && work.speaker_angles[4] == 400.0f);
    const float frontBack[] = {-30.0f, 30.0f, 0.0f, -110.0f, 470.0f};
    Require(sceNgs2PanInit(&work, frontBack, 360.0f, 5) == SCE_NGS2_OK);
    const float circle[] = {0.0f, 30.0f, 110.0f, 250.0f, 330.0f, 360.0f};
    for (std::uint32_t i = 0; i < 6; i++) Require(work.speaker_angles[i] == circle[i]);

    const std::vector<PanCase> cases = {
        {{}, 360.0f, 2, {{0, 1, 1, 0}, {45, 1, 1, 0}, {90, 1, 1, 0}, {135, 1, 1, 0}, {180, 1, 1, 0}, {225, 1, 1, 0}, {270, 1, 1, 0}, {315, 1, 1, 0}}, 2,
         {0.707106769f, 0.382683456f, 0.0f, 0.382683456f, 0.707106769f, 0.923879504f, 1.0f, 0.923879504f, 0.707106769f, 0.923879504f, 1.0f, 0.923879504f, 0.707106769f, 0.382683456f, 0.0f, 0.382683456f}},
        {{}, 360.0f, 2, {{30, 0, 1, 0}, {30, -1, 1, 0}, {30, 0.5f, 0.5f, 0}, {30, 3, 1, 0}, {-30, -0.25f, 1, 0}}, 2,
         {0.965925813f, 0.866025448f, 0.39667666f, 0.49999997f, 0.896872759f, 0.965925813f, 0.49999997f, 0.495722443f, 0.866025448f, 0.997858942f}},
        {{}, 360.0f, 2, {{30, -3, 1, 0}}, 2, {0.866025448f, 0.49999997f}},
        {{}, 360.0f, 2, {{60, 1, 1, 0.5f}}, 1, {0.866025388f}},
        {{}, 360.0f, 2, {{60, 1, 1, 0.5f}}, 6, {0.258819073f, 0.965925813f, 0.0f, 0.0f, 0.0f, 0.0f}},
        {{}, 2.0f * pi, 2, {{0.25f * pi, 1, 1, 0}, {1.5f * pi, 1, 1, 0}}, 2, {0.999965429f, 1.0f, 0.00831161533f, 0.0f}},
        {{}, 360.0f, 4, {{100, 1, 1, 0.25f}}, 6, {0.0f, 0.222520918f, 0.0f, 0.25f, 0.0f, 0.974927902f}},
        {{}, 360.0f, 4, {{100, 1, 1, 0.25f}}, 2, {0.0f, 0.709984899f}},
        {{}, 360.0f, 5, {{70, 1, 0.8f, 0.5f}, {200, 0.5f, 1, 0}}, 6,
         {0.0f, 0.0f, 0.625465155f, 0.270598054f, 0.0f, 0.270598054f, 0.5f, 0.0f, 0.0f, 0.782271147f, 0.498791903f, 0.491533577f}},
        {{}, 360.0f, 5, {{70, 1, 0.8f, 0.5f}}, 1, {0.691666603f}},
        {{}, 360.0f, 5, {{70, 1, 0.8f, 0.5f}, {200, 0.5f, 1, 0}}, 2, {0.0f, 0.582477272f, 0.874861121f, 0.707706571f}},
        {{}, 360.0f, 7, {{180, 1, 1, 0.25f}}, 8, {0.0f, 0.0f, 0.0f, 0.25f, 0.0f, 0.0f, 0.707106769f, 0.707106769f}},
        {{}, 360.0f, 7, {{180, 1, 1, 0.25f}}, 6, {0.0f, 0.0f, 0.0f, 0.25f, 0.707106769f, 0.707106769f}},
        {{}, 360.0f, 7, {{180, 1, 1, 0.25f}}, 2, {0.353553385f, 0.353553385f}},
        {{-pi / 6, pi / 6, 0, -110 * pi / 180, 110 * pi / 180}, 2.0f * pi, 5, {{1.0f, 1, 1, 0}, {-2.5f, 0.2f, 1, 0.1f}}, 6,
         {0.0f, 0.0f, 0.859783232f, 0.582614243f, 0.0f, 0.0f, 0.0f, 0.100000001f, 0.0f, 0.753403723f, 0.510659218f, 0.372568965f}},
        {{-30, 30, 0, -90, 90, -150, 150}, 360.0f, 7, {{-120, 1, 1, 0}}, 1, {0.707106769f}},
        {{-45, 45}, 360.0f, 2, {{10, 1, 1, 0}, {720 + 170, 1, 1, 0}}, 2, {0.57357651f, 0.664795876f, 0.819152057f, 0.747025073f}},
        {{-40, 40, -120, 120}, 360.0f, 4, {{-80, 0.75f, 1, 0}}, 8, {0.69351995f, 0.0746578425f, 0.0f, 0.0f, 0.69351995f, 0.180239946f, 0.0f, 0.0f}},
    };
    for (const auto& panCase : cases) {
        Require(sceNgs2PanInit(&work, panCase.angles.empty() ? nullptr : panCase.angles.data(), panCase.unitAngle, panCase.numSpeakers) == SCE_NGS2_OK);
        std::vector<float> out(panCase.expected.size(), -1.0f);
        Require(sceNgs2PanGetVolumeMatrix(&work, panCase.params.data(), static_cast<std::uint32_t>(panCase.params.size()), panCase.format, out.data()) == SCE_NGS2_OK);
        for (std::size_t i = 0; i < out.size(); i++) Require(std::fabs(out[i] - panCase.expected[i]) < 1e-6f);
    }

    const Ngs2PanParam front{0.0f, 1.0f, 1.0f, 0.0f};
    float out[2] = {-1.0f, -1.0f};
    Require(sceNgs2PanInit(&work, nullptr, 360.0f, 2) == SCE_NGS2_OK);
    Require(sceNgs2PanGetVolumeMatrix(&work, &front, 1, 2, nullptr) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    Require(sceNgs2PanGetVolumeMatrix(&work, &front, 0, 2, out) == SCE_NGS2_OK && out[0] == -1.0f && out[1] == -1.0f);
    Require(SCE_NGS2_ERROR_INVALID_PAN_UNIT_ANGLE == static_cast<int>(0x804A8450) && SCE_NGS2_ERROR_INVALID_PAN_SPEAKER == static_cast<int>(0x804A8451));
    Require(SCE_NGS2_ERROR_INVALID_PAN_MATRIX_FORMAT == static_cast<int>(0x804A8452) && SCE_NGS2_ERROR_INVALID_PAN_WORK == static_cast<int>(0x804A8453));
    Require(SCE_NGS2_ERROR_INVALID_PAN_PARAM == static_cast<int>(0x804A8454));
    float guard[32];
    const auto panResult = [&](Ngs2PanWork* panWork, const Ngs2PanParam* params, std::uint32_t numParams, std::uint32_t format) {
        std::fill(std::begin(guard), std::end(guard), -1.0f);
        const int result = sceNgs2PanGetVolumeMatrix(panWork, params, numParams, format, guard);
        Require(result == SCE_NGS2_OK || std::all_of(std::begin(guard), std::end(guard), [](float level) { return level == -1.0f; }));
        return result;
    };
    const Ngs2PanParam many[9] = {};
    Require(panResult(nullptr, &front, 1, 2) == SCE_NGS2_ERROR_INVALID_PAN_WORK && panResult(nullptr, nullptr, 1, 2) == SCE_NGS2_ERROR_INVALID_PAN_WORK);
    Require(sceNgs2PanGetVolumeMatrix(nullptr, &front, 1, 2, nullptr) == SCE_NGS2_ERROR_INVALID_PAN_WORK);
    Require(panResult(&work, nullptr, 0, 2) == SCE_NGS2_ERROR_INVALID_PAN_PARAM && panResult(&work, nullptr, 1, 3) == SCE_NGS2_ERROR_INVALID_PAN_PARAM);
    Require(sceNgs2PanGetVolumeMatrix(&work, nullptr, 1, 2, nullptr) == SCE_NGS2_ERROR_INVALID_PAN_PARAM);
    Require(sceNgs2PanGetVolumeMatrix(&work, &front, 1, 3, nullptr) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    Require(panResult(&work, &front, 1, 4) == SCE_NGS2_ERROR_INVALID_PAN_MATRIX_FORMAT && panResult(&work, &front, 1, 3) == SCE_NGS2_ERROR_INVALID_PAN_MATRIX_FORMAT);
    Require(panResult(&work, many, 9, 3) == SCE_NGS2_ERROR_INVALID_PAN_MATRIX_FORMAT && panResult(&work, &front, 1, 8) == SCE_NGS2_OK);
    Require(panResult(&work, many, 9, 2) == SCE_NGS2_ERROR_INVALID_NUM_CHANNELS && panResult(&work, many, 8, 2) == SCE_NGS2_OK);
    Ngs2PanWork badWork = work;
    badWork.num_speakers = 3;
    Require(panResult(&badWork, &front, 1, 2) == SCE_NGS2_ERROR_INVALID_PAN_SPEAKER && panResult(&badWork, &front, 1, 3) == SCE_NGS2_ERROR_INVALID_PAN_MATRIX_FORMAT);
    Require(panResult(&badWork, many, 9, 2) == SCE_NGS2_ERROR_INVALID_PAN_SPEAKER);
    badWork.unit_angle = 100.0f;
    Require(panResult(&badWork, &front, 1, 2) == SCE_NGS2_ERROR_INVALID_PAN_SPEAKER);
    badWork.num_speakers = 2;
    Require(panResult(&badWork, &front, 1, 2) == SCE_NGS2_ERROR_INVALID_PAN_UNIT_ANGLE && panResult(&badWork, many, 9, 2) == SCE_NGS2_ERROR_INVALID_PAN_UNIT_ANGLE);
    Require(sceNgs2PanGetVolumeMatrix(&badWork, &front, 1, 2, nullptr) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    const Ngs2PanParam nanAngle{NAN, 1.0f, 1.0f, 0.0f};
    Require(panResult(&work, &nanAngle, 1, 2) == SCE_NGS2_OK && guard[0] == 0.0f && guard[1] == 0.0f);
    const Ngs2PanParam laterNan[2] = {front, nanAngle};
    Require(panResult(&work, laterNan, 2, 2) == SCE_NGS2_OK);
    Require(std::fabs(guard[0] - 0.707106769f) < 1e-6f && guard[1] == 0.0f && std::fabs(guard[2] - 0.707106769f) < 1e-6f && guard[3] == 0.0f);
    Ngs2PanWork sevenWork{};
    Require(sceNgs2PanInit(&sevenWork, nullptr, 360.0f, 7) == SCE_NGS2_OK);
    const Ngs2PanParam nanEach[4] = {{NAN, 1.0f, 1.0f, 0.5f}, {30.0f, NAN, 1.0f, 0.5f}, {30.0f, 1.0f, NAN, 0.5f}, {30.0f, 1.0f, 1.0f, NAN}};
    Require(panResult(&sevenWork, nanEach, 4, 8) == SCE_NGS2_OK);
    for (std::uint32_t channel = 0; channel < 8; channel++) {
        Require(guard[channel * 4] == (channel == 3 ? 0.5f : 0.0f));
        for (std::uint32_t p = 1; p < 4; p++) Require(std::isnan(guard[channel * 4 + p]));
    }
    Ngs2PanWork radianWork{};
    const float radianPair[] = {-0.52359879f, 0.52359879f};
    Require(sceNgs2PanInit(&radianWork, radianPair, 2.0f * pi, 2) == SCE_NGS2_OK && radianWork.speaker_angles[0] == 0.52359879f);
    const Ngs2PanParam belowFirst{0.523598731f, 1.0f, 1.0f, 0.0f};
    const Ngs2PanParam aboveFirst{0.52359885f, 1.0f, 1.0f, 0.0f};
    Require(std::nextafter(0.52359879f, 0.0f) == belowFirst.angle && PanThrows(&radianWork, &belowFirst, 1, 1));
    Require(panResult(&radianWork, &aboveFirst, 1, 1) == SCE_NGS2_OK && std::fabs(guard[0] - 0.707106769f) < 1e-6f);
    const Ngs2PanParam huge{1e30f, 1.0f, 1.0f, 0.0f};
    Require(PanThrows(&work, &huge, 1, 2));
    const float hugeSpeaker[] = {1e30f, 30.0f};
    const float hugeNegative[] = {-1e30f, 30.0f};
    Require(PanInitThrows(&work, hugeSpeaker, 360.0f, 2) && PanInitThrows(&work, hugeNegative, 360.0f, 2));
    Require(sceNgs2PanInit(&work, nullptr, 360.0f, 2) == SCE_NGS2_OK);
    work.speaker_angles[0] = -INFINITY;
    Require(PanThrows(&work, &front, 1, 2));
    work.speaker_angles[0] = NAN;
    const Ngs2PanParam right{30.0f, 1.0f, 1.0f, 0.0f};
    Require(panResult(&work, &right, 1, 2) == SCE_NGS2_OK && guard[0] == 0.0f && guard[1] == 0.0f);
    Require(sceNgs2PanInit(&work, nullptr, 360.0f, 2) == SCE_NGS2_OK);
    Ngs2PanWork marked;
    std::memset(&marked, 0x5a, sizeof(marked));
    Ngs2PanWork expected;
    std::memcpy(&expected, &marked, sizeof(marked));
    const auto unchanged = [&] { return std::memcmp(&marked, &expected, sizeof(marked)) == 0; };
    const float pair[] = {-30.0f, 30.0f};
    Require(sceNgs2PanInit(nullptr, nullptr, 360.0f, 2) == static_cast<int>(0x804A8010));
    Require(sceNgs2PanInit(nullptr, pair, 180.0f, 3) == static_cast<int>(0x804A8010));
    Require(sceNgs2PanInit(nullptr, nullptr, 100.0f, 3) == static_cast<int>(0x804A8010));
    for (std::uint32_t count : {1u, 3u, 6u, 8u, 255u}) {
        Require(sceNgs2PanInit(&marked, nullptr, 360.0f, count) == static_cast<int>(0x804A8451));
        Require(unchanged());
    }
    const float sevenDegrees[] = {0.0f, 40.0f, 110.0f, 150.0f, 210.0f, 250.0f, 320.0f, 360.0f};
    for (const float unitAngle : {360.0f, 2.0f * pi, 180.0f, NAN}) {
        Ngs2PanWork seven;
        std::memset(&seven, 0x5a, sizeof(seven));
        Require(sceNgs2PanInit(&seven, nullptr, unitAngle, 0) == SCE_NGS2_OK && seven.num_speakers == 7);
        Require(seven.unit_angle == (unitAngle == 2.0f * pi ? 2.0f * pi : 360.0f));
        for (std::uint32_t i = 0; i < 8; i++) Require(seven.speaker_angles[i] == sevenDegrees[i]);
    }
    for (std::uint32_t count : {0u, 1u, 3u, 6u, 8u, 255u}) {
        Require(sceNgs2PanInit(&marked, pair, 360.0f, count) == static_cast<int>(0x804A8451));
        Require(sceNgs2PanInit(&marked, pair, 2.0f * pi, count) == static_cast<int>(0x804A8451));
        Require(unchanged());
    }
    for (const float unitAngle : {180.0f, 0.0f, 359.0f, 361.0f, 90.0f, pi}) {
        Require(sceNgs2PanInit(&marked, pair, unitAngle, 2) == static_cast<int>(0x804A8450));
        Require(sceNgs2PanInit(&marked, pair, unitAngle, 3) == static_cast<int>(0x804A8450));
        Require(unchanged());
    }
    Require(sceNgs2PanInit(&work, pair, 2.0f * pi, 2) == SCE_NGS2_OK);
    const float nanSpeaker[] = {0.0f, NAN};
    Require(sceNgs2PanInit(&work, nanSpeaker, 360.0f, 2) == SCE_NGS2_OK && work.num_speakers == 2 && work.unit_angle == 360.0f);
    Require(std::isnan(work.speaker_angles[0]) && work.speaker_angles[1] == 0.0f && std::isnan(work.speaker_angles[2]));
    const float onUnit[] = {720.0f, 30.0f};
    const float belowZero[] = {-360.0f, 30.0f};
    Require(PanInitThrows(&work, onUnit, 360.0f, 2) && !PanInitThrows(&work, belowZero, 360.0f, 2));
    work.unit_angle = 100.0f;
    Require(panResult(&work, &front, 1, 2) == SCE_NGS2_ERROR_INVALID_PAN_UNIT_ANGLE);
}

static void TestPanExplicitAnglesAndNanDistance() {
    Ngs2PanWork work;
    std::memset(&work, 0x5a, sizeof(work));
    Ngs2PanWork filled;
    std::memcpy(&filled, &work, sizeof(work));
    const float pair[] = {-30.0f, 30.0f};
    Require(sceNgs2PanInit(&work, pair, 360.0f, 2) == SCE_NGS2_OK && work.num_speakers == 2 && work.unit_angle == 360.0f);
    Require(work.speaker_angles[0] == 30.0f && work.speaker_angles[1] == 330.0f && work.speaker_angles[2] == 390.0f);
    Require(std::memcmp(&work.speaker_angles[3], &filled.speaker_angles[3], 5 * sizeof(float)) == 0);
    Require(sceNgs2PanInit(&work, nullptr, 360.0f, 2) == SCE_NGS2_OK);
    for (std::uint32_t i = 3; i < 8; i++) Require(work.speaker_angles[i] == 0.0f);
    const Ngs2PanParam params[2] = {{0.0f, 1.0f, 1.0f, 0.0f}, {30.0f, NAN, 1.0f, 0.0f}};
    float out[4] = {};
    Require(sceNgs2PanGetVolumeMatrix(&work, params, 2, 2, out) == SCE_NGS2_OK);
    Require(std::fabs(out[0] - 0.707106769f) < 1e-6f && std::isnan(out[1]) && std::fabs(out[2] - 0.707106769f) < 1e-6f && std::isnan(out[3]));
}

static void TestPitchAndRepeat() {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 1);
    const std::vector<std::int16_t> pcm{0, 1000, 2000, 3000};
    const auto sampler = Sampler(system, pcm, 2);
    Patch(sampler, master);
    Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_PITCH, Ngs2SamplerVoicePitchParam{{}, 0.5f});
    Control(sampler, SCE_NGS2_VOICE_PARAM_CALLBACK,
            Ngs2VoiceCallbackParam{{}, OnBlock, 7, SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END | SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_REPEAT, 0});
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);

    callbackFlags.clear();
    const std::int16_t expected[] = {0, 0, 0, 0, 0, -30, 0, 469,
        999, 1499, 1999, 2621, 2999, 1499, 0, 378,
        999, 1499, 1999, 2621, 2999, 1530, 0, -90};
    auto out = RenderI16(system);
    for (std::uint32_t i = 0; i < Grain; ++i) Require(out[i] == (i < std::size(expected) ? expected[i] : 0));
    Require(callbackFlags == (std::vector<std::uint32_t>{SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_REPEAT, SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END}));
    out = RenderI16(system);
    for (const auto sample : out) Require(sample == 0);
    Require(callbackFlags.size() == 2 && Flags(sampler) == 0);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestSetupClearsCallback() {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 1);
    const std::vector<std::int16_t> pcm{1000, 2000, 3000, 4000};
    const auto sampler = Sampler(system, pcm, 0);
    Control(sampler, SCE_NGS2_VOICE_PARAM_CALLBACK, Ngs2VoiceCallbackParam{{}, OnBlock, 7, SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END, 0});
    Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
    const Ngs2WaveformBlock oneShot{0, pcm.size() * sizeof(std::int16_t), 0, 0, static_cast<std::uint32_t>(pcm.size()), 0, 0};
    Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &oneShot});
    Patch(sampler, master);
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);

    callbackFlags.clear();
    auto out = RenderI16(system);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i] == (i >= 3 && i - 3 < pcm.size() ? TowardZero(pcm[i - 3]) : 0));
    Require(callbackFlags.empty() && Flags(sampler) == 0);

    Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
    Patch(sampler, master);
    Control(sampler, SCE_NGS2_VOICE_PARAM_CALLBACK, Ngs2VoiceCallbackParam{{}, OnBlock, 7, SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END, 0});
    const Ngs2WaveformBlock stream{0, pcm.size() * sizeof(std::int16_t), 0, 0, static_cast<std::uint32_t>(pcm.size()), 0, 0x55};
    Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &stream});
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    out = RenderI16(system);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i] == (i >= 3 && i - 3 < pcm.size() ? TowardZero(pcm[i - 3]) : 0));
    Require(callbackFlags.size() == 1 && callbackFlags[0] == SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

struct PcmResetCallback {
    std::vector<std::int16_t> pcm;
    std::uint32_t flag;
    int calls = 0;
    std::uint32_t waveformFlags = SCE_NGS2_WAVEFORM_BLOCKS_FLAG_RESET;
    bool pause = false;
};

static void APS5_VABI ResetPcm(const Ngs2VoiceCallbackInfo* info) {
    auto& callback = *reinterpret_cast<PcmResetCallback*>(info->callback_data);
    if (++callback.calls != 1) return;
    Require(info->flag == callback.flag);
    const Ngs2WaveformBlock block{0, callback.pcm.size() * sizeof(std::int16_t), 0, 0, static_cast<std::uint32_t>(callback.pcm.size()), 0, 0};
    Control(info->voice_handle, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS,
            Ngs2SamplerVoiceWaveformBlocksParam{{}, callback.pcm.data(), callback.waveformFlags, 1, &block});
    if (callback.pause) Event(info->voice_handle, SCE_NGS2_VOICE_EVENT_PAUSE);
}

static void TestPcmCallbackReset() {
    for (const auto flag : {SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END, SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_REPEAT}) {
        const auto system = CreateSystem();
        const std::vector<std::int16_t> pcm{16384};
        const auto sampler = Sampler(system, pcm, flag == SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_REPEAT ? 2 : 0);
        Patch(sampler, Mastering(system, 1));
        Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_PITCH, Ngs2SamplerVoicePitchParam{{}, 2.0f});
        PcmResetCallback callback{{}, flag};
        for (std::uint32_t frame = 0; frame < Grain * 2 + 2; ++frame) callback.pcm.push_back(static_cast<std::int16_t>(1000 + frame * 100));
        Control(sampler, SCE_NGS2_VOICE_PARAM_CALLBACK,
                Ngs2VoiceCallbackParam{{}, ResetPcm, reinterpret_cast<std::uintptr_t>(&callback), flag, 0});
        Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
        const auto first = RenderI16(system);
        Require(callback.calls == 1);
        Ngs2SamplerVoiceState state{};
        Require(sceNgs2VoiceGetState(sampler, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
        Require(state.num_decoded_samples == 0 && state.decoded_data_size == 0 && state.waveform_data == nullptr);
        for (std::uint32_t frame = 0; frame < Grain; ++frame) Require(first[frame] == (flag == SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_REPEAT && frame == 2 ? 16383 : 0));
        Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
        const auto second = RenderI16(system);
        for (std::uint32_t frame = 0; frame < Grain; ++frame) Require(second[frame] == (frame < 2 ? 0 : TowardZero(callback.pcm[frame * 2 - 3])));
        Require(callback.calls == 1);
        Require(sceNgs2VoiceGetState(sampler, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
        Require(state.num_decoded_samples == Grain * 2 && state.waveform_data == callback.pcm.data() + Grain * 2);
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }
}

static void TestPcmCallbackRefill() {
    for (const bool pause : {false, true}) {
        const auto system = CreateSystem();
        constexpr std::uint32_t RenderGrain = 64;
        Require(sceNgs2SystemSetGrainSamples(system, RenderGrain) == SCE_NGS2_OK);
        const auto sampler = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER));
        Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
        Patch(sampler, Mastering(system, 1));
        const std::int16_t pcm = 16384;
        const Ngs2WaveformBlock block{0, sizeof(pcm), 0, 0, 1, 0, 0};
        Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS,
                Ngs2SamplerVoiceWaveformBlocksParam{{}, &pcm, SCE_NGS2_WAVEFORM_BLOCKS_FLAG_CONTINUE, 1, &block});
        PcmResetCallback callback{{}, SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END, 0, 0, pause};
        for (std::uint32_t frame = 0; frame < RenderGrain * 2; ++frame) callback.pcm.push_back(static_cast<std::int16_t>(1000 + frame * 100));
        Control(sampler, SCE_NGS2_VOICE_PARAM_CALLBACK,
                Ngs2VoiceCallbackParam{{}, ResetPcm, reinterpret_cast<std::uintptr_t>(&callback), callback.flag, 0});
        Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
        const auto first = RenderI16(system, RenderGrain);
        Require(callback.calls == 1);
        for (std::uint32_t frame = 0; frame < RenderGrain; ++frame) Require(first[frame] == (frame == 3 ? TowardZero(pcm) : 0));
        Ngs2SamplerVoiceState state{};
        Require(sceNgs2VoiceGetState(sampler, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
        Require(state.num_decoded_samples == 1 && state.waveform_data == nullptr);
        const auto second = RenderI16(system, RenderGrain);
        for (std::uint32_t frame = 0; frame < RenderGrain; ++frame) {
            const float gain = pause ? static_cast<float>(64 - frame) / 64.0f : 1.0f;
            Require(second[frame] == Ps5I16(callback.pcm[frame + 1] / 32768.0f * gain));
        }
        if (pause) Event(sampler, SCE_NGS2_VOICE_EVENT_RESUME);
        const auto third = RenderI16(system, RenderGrain);
        for (std::uint32_t frame = 0; frame < RenderGrain; ++frame) {
            const float gain = pause ? static_cast<float>(frame) / 64.0f : 1.0f;
            const float source = frame < 63 ? callback.pcm[65 + frame] : 0.0f;
            Require(third[frame] == Ps5I16(source / 32768.0f * gain));
        }
        Require(callback.calls == 2 && Flags(sampler) == 0);
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }
}

struct PcmSetupCallback {
    uintptr_t master;
    std::uint32_t channels;
    std::uint32_t flag;
    std::vector<std::int16_t> pcm;
    int calls = 0;
};

static void APS5_VABI SetupPcm(const Ngs2VoiceCallbackInfo* info) {
    auto& callback = *reinterpret_cast<PcmSetupCallback*>(info->callback_data);
    if (++callback.calls != 1) return;
    Require(info->flag == callback.flag);
    Control(info->voice_handle, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP,
            Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, callback.channels, 48000, 0, 0, 0}});
    const Ngs2WaveformBlock block{0, callback.pcm.size() * sizeof(std::int16_t), 0, 0, Grain * 2, 0, 0};
    Control(info->voice_handle, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS,
            Ngs2SamplerVoiceWaveformBlocksParam{{}, callback.pcm.data(), 0, 1, &block});
    Patch(info->voice_handle, callback.master);
    Event(info->voice_handle, SCE_NGS2_VOICE_EVENT_PLAY);
}

static void TestPcmCallbackSetup() {
    for (const auto channels : {2u, 8u}) {
        for (const auto flag : {SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END, SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_REPEAT}) {
            const auto system = CreateSystem();
            const std::vector<std::int16_t> pcm{16384};
            const auto sampler = Sampler(system, pcm, flag == SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_REPEAT ? 2 : 0);
            PcmSetupCallback callback{Mastering(system, channels), channels, flag, {}};
            for (std::uint32_t frame = 0; frame < Grain * 2; ++frame) {
                for (std::uint32_t channel = 0; channel < channels; ++channel) callback.pcm.push_back(static_cast<std::int16_t>(1000 + frame * 25 + channel * 100));
            }
            Patch(sampler, callback.master);
            Control(sampler, SCE_NGS2_VOICE_PARAM_CALLBACK,
                    Ngs2VoiceCallbackParam{{}, SetupPcm, reinterpret_cast<std::uintptr_t>(&callback), flag, 0});
            Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
            std::vector<std::int16_t> output(Grain * channels, -1);
            const Ngs2RenderBufferInfo info{output.data(), output.size() * sizeof(std::int16_t), SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, channels};
            Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
            Require(callback.calls == 1);
            for (std::uint32_t i = 0; i < output.size(); ++i) {
                const auto frame = i / channels;
                const auto channel = i % channels;
                const auto expected = frame >= 3 && frame < (flag == SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_REPEAT ? 5u : 4u)
                    ? channels == 2 ? Ps5I16(0.5f * (std::numbers::sqrt2_v<float> / 2.0f))
                                    : channel == 2 ? 16383 : 0 : 0;
                Require(output[i] == expected);
            }
            Ngs2SamplerVoiceState state{};
            Require(sceNgs2VoiceGetState(sampler, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
            Require(state.num_decoded_samples == 0 && state.decoded_data_size == 0 && state.waveform_data == nullptr);
            Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
            Require(callback.calls == 1);
            for (std::uint32_t i = 0; i < output.size(); ++i) Require(output[i] == (i < channels * 3 ? 0 : TowardZero(callback.pcm[i - channels * 3])));
            Require(sceNgs2VoiceGetState(sampler, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
            Require(state.num_decoded_samples == Grain && state.decoded_data_size == Grain * channels * sizeof(std::int16_t));
            Require(state.waveform_data == callback.pcm.data() + Grain * channels);
            Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
        }
    }
}

static int APS5_VABI EnablePeakMeters(Ngs2UserFxProcessContext* context) {
    const auto enable = [](uintptr_t voice, std::uint32_t id) {
        Ngs2VoicePeakMeterParam peak{{sizeof(peak), 0, id}, 1, 0};
        Require(sceNgs2VoiceControl(voice, &peak.header) == SCE_NGS2_OK);
        peak.detect_type = 3;
        Require(sceNgs2VoiceControl(voice, &peak.header) == SCE_NGS2_ERROR_INVALID_PEAK_METER_MODE);
    };
    enable(context->user_data0, SCE_NGS2_SAMPLER_VOICE_PARAM_PEAK_METER);
    enable(context->user_data1, SCE_NGS2_SUBMIXER_VOICE_PARAM_PEAK_METER);
    return SCE_NGS2_OK;
}

static void TestStandardMasteringVoiceState() {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    std::vector<float> out(Grain * 2);
    const Ngs2RenderBufferInfo buffer{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 2};
    Require(sceNgs2SystemRender(system, &buffer, 1) == SCE_NGS2_OK);

    std::array<std::uint32_t, 24> words{};
    words.fill(0xa5a5a5a5u);
    auto* state = reinterpret_cast<Ngs2VoiceState*>(words.data());
    bool queried = false;
    try {
        queried = sceNgs2VoiceGetState(master, state, sizeof(Ngs2VoiceState)) == SCE_NGS2_OK;
    } catch (const std::runtime_error&) {
    }
    Require(queried);
    Require(state->state_flags == 3 && state->error_code == 0 && words[2] == 0xa5a5a5a5u);
    for (const std::size_t size : {16, 24, 32, 48, 96}) Require(sceNgs2VoiceGetState(master, state, size) == SCE_NGS2_ERROR_INVALID_OUT_SIZE);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestPeakMeter() {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);

    const auto submixerRack = CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER);
    const auto submixer = Voice(submixerRack);
    Control(submixer, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, 2, 0});
    Patch(submixer, master);
    Event(submixer, SCE_NGS2_VOICE_EVENT_PLAY);

    const std::vector<std::int16_t> pcm(Grain, 16384);
    uintptr_t samplerRack = 0;
    const auto sampler = Sampler(system, pcm, 8, &samplerRack);
    Patch(sampler, submixer);
    const float levels[2] = {1.0f, 1.0f};
    Control(sampler, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, 0, 2, levels});
    Control(sampler, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);

    const auto render = [&system] {
        std::vector<float> out(Grain * 2, -1.0f);
        const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 2};
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
    };

    Ngs2VoicePeakMeterParam peak{{}, 1, 0};
    Control(submixer, SCE_NGS2_SUBMIXER_VOICE_PARAM_PEAK_METER, peak);
    Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_PEAK_METER, peak);
    render();
    Ngs2SubmixerVoiceState submixerState{};
    Require(sceNgs2VoiceGetState(submixer, &submixerState.voice_state, sizeof(submixerState)) == SCE_NGS2_OK);
    Require(submixerState.peak_height == 0.5f);
    Ngs2SamplerVoiceState samplerState{};
    Require(sceNgs2VoiceGetState(sampler, &samplerState.voice_state, sizeof(samplerState)) == SCE_NGS2_OK);
    Require(samplerState.peak_height == 0.5f);

    peak.detect_type = 2;
    Control(submixer, SCE_NGS2_SUBMIXER_VOICE_PARAM_PEAK_METER, peak);
    render();
    Require(sceNgs2VoiceGetState(submixer, &submixerState.voice_state, sizeof(submixerState)) == SCE_NGS2_OK);
    Require(submixerState.peak_height == 0.5f);

    peak.detect_type = 0;
    Control(submixer, SCE_NGS2_SUBMIXER_VOICE_PARAM_PEAK_METER, peak);
    render();
    Require(sceNgs2VoiceGetState(submixer, &submixerState.voice_state, sizeof(submixerState)) == SCE_NGS2_OK);
    Require(submixerState.peak_height == 0.0f);

    peak.detect_type = 3;
    peak.header = {sizeof(peak), 0, SCE_NGS2_SUBMIXER_VOICE_PARAM_PEAK_METER};
    Require(sceNgs2VoiceControl(submixer, &peak.header) == SCE_NGS2_ERROR_INVALID_PEAK_METER_MODE);

    peak.detect_type = 0;
    Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_PEAK_METER, peak);
    Control(submixer, SCE_NGS2_SUBMIXER_VOICE_PARAM_USER_FX, Ngs2SubmixerVoiceUserFxParam{{}, EnablePeakMeters, sampler, submixer, 0});
    for (const float expected : {0.0f, 0.5f}) {
        render();
        Require(sceNgs2VoiceGetState(sampler, &samplerState.voice_state, sizeof(samplerState)) == SCE_NGS2_OK);
        Require(sceNgs2VoiceGetState(submixer, &submixerState.voice_state, sizeof(submixerState)) == SCE_NGS2_OK);
        Require(samplerState.peak_height == expected && submixerState.peak_height == expected);
    }

    Ngs2SubmixerRackOption invalid{};
    invalid.rack_option.size = sizeof(invalid);
    invalid.rack_option.max_grain_samples = 256;
    invalid.rack_option.max_voices = 1;
    invalid.max_channels = 2;
    invalid.max_inputs = 1;
    std::vector<std::uint64_t> storage(512);
    Ngs2ContextBufferInfo buffer{};
    buffer.host_buffer = storage.data();
    buffer.host_buffer_size = storage.size() * sizeof(std::uint64_t);
    uintptr_t rejectedRack = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_SUBMIXER, &invalid.rack_option, &buffer, &rejectedRack) == SCE_NGS2_ERROR_INVALID_PEAK_METER_BLOCKS);
    invalid.num_peak_meter_blocks = 257;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_SUBMIXER, &invalid.rack_option, &buffer, &rejectedRack) == SCE_NGS2_ERROR_INVALID_PEAK_METER_BLOCKS);
    invalid.num_peak_meter_blocks = 8;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_SUBMIXER, &invalid.rack_option, &buffer, &rejectedRack) == SCE_NGS2_OK);
    Require(sceNgs2RackDestroy(rejectedRack, nullptr) == SCE_NGS2_OK);

    Ngs2SamplerRackOption invalidSampler{};
    invalidSampler.rack_option.size = sizeof(invalidSampler);
    invalidSampler.rack_option.max_grain_samples = 256;
    invalidSampler.rack_option.max_voices = 1;
    invalidSampler.max_channel_works = 1;
    invalidSampler.max_waveform_blocks = 4;
    uintptr_t rejectedSampler = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_SAMPLER, &invalidSampler.rack_option, &buffer, &rejectedSampler) == SCE_NGS2_ERROR_INVALID_PEAK_METER_BLOCKS);
    invalidSampler.num_peak_meter_blocks = 8;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_SAMPLER, &invalidSampler.rack_option, &buffer, &rejectedSampler) == SCE_NGS2_OK);
    Require(sceNgs2RackDestroy(rejectedSampler, nullptr) == SCE_NGS2_OK);

    Require(sceNgs2RackDestroy(samplerRack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2RackDestroy(submixerRack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestClosedWaveformCode() {
#ifdef APS5_NGS2_PS4_LIBRARY
    constexpr int closed = static_cast<int>(0x804A0151u);
#else
    constexpr int closed = static_cast<int>(0x804A8054u);
#endif
    const auto system = CreateSystem();
    const auto rack = CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER);
    const auto voice = Voice(rack);
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
    const std::int16_t pcm[4] = {1, 2, 3, 4};
    const Ngs2WaveformBlock block{0, sizeof(pcm), 0, 0, 4, 0, 0};
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm, 0, 1, &block});
    const Ngs2SamplerVoiceWaveformBlocksParam again{{sizeof(Ngs2SamplerVoiceWaveformBlocksParam), 0, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS}, pcm, 0, 1, &block};
    Require(sceNgs2VoiceControl(voice, &again.header) == closed);
    const Ngs2SamplerVoiceWaveformBlocksParam empty{{sizeof(Ngs2SamplerVoiceWaveformBlocksParam), 0, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS}, pcm, 0, 0, &block};
    Require(sceNgs2VoiceControl(voice, &empty.header) == closed);
    uintptr_t queued = 0;
    Require(sceNgs2RackGetVoiceHandle(rack, 1, &queued) == SCE_NGS2_OK);
    Control(queued, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
    for (int i = 0; i < 4; ++i) Control(queued, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm, SCE_NGS2_WAVEFORM_BLOCKS_FLAG_CONTINUE, 1, &block});
    const Ngs2SamplerVoiceWaveformBlocksParam fifth{{sizeof(Ngs2SamplerVoiceWaveformBlocksParam), 0, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS}, pcm, SCE_NGS2_WAVEFORM_BLOCKS_FLAG_CONTINUE, 1, &block};
    Require(sceNgs2VoiceControl(queued, &fifth.header) == closed);
#ifdef APS5_NGS2_PS4_LIBRARY
    uintptr_t bare = 0;
    Require(sceNgs2RackGetVoiceHandle(rack, 2, &bare) == SCE_NGS2_OK);
    for (std::uint32_t flags : {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 0xCu, 0x10u, 0x20u}) {
        const Ngs2SamplerVoiceWaveformBlocksParam neverSetUp{{sizeof(Ngs2SamplerVoiceWaveformBlocksParam), 0, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS}, pcm, flags, 1, &block};
        Require(sceNgs2VoiceControl(bare, &neverSetUp.header) == closed);
    }
    const Ngs2SamplerVoiceWaveformBlocksParam noBlocks{{sizeof(Ngs2SamplerVoiceWaveformBlocksParam), 0, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS}, pcm, 0, 0, &block};
    Require(sceNgs2VoiceControl(bare, &noBlocks.header) == SCE_NGS2_OK);
#endif
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestPeakMeterHistory() {
    const auto samplerFor = [](uintptr_t system, std::uint32_t blocks, const std::vector<std::int16_t>& pcm) {
        Ngs2SamplerRackOption option{};
        option.rack_option.size = sizeof(option);
        option.rack_option.max_grain_samples = 512;
        option.rack_option.max_voices = 1;
        option.rack_option.max_matrices = 1;
        option.rack_option.max_ports = 8;
        option.max_channel_works = 1;
        option.max_codec_caches = 1;
        option.max_waveform_blocks = 4;
        option.max_envelope_points = 1;
        option.max_filters = 1;
        option.max_atrac9_decoders = 1;
        option.max_atrac9_channel_works = 1;
        option.num_peak_meter_blocks = blocks;
        Ngs2ContextBufferInfo query{};
        Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_SAMPLER, &option.rack_option, &query) == SCE_NGS2_OK);
        const auto buffer = Buffer(query);
        uintptr_t rack = 0;
        Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_SAMPLER, &option.rack_option, &buffer, &rack) == SCE_NGS2_OK && rack != 0);
        const auto voice = Voice(rack);
        Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
        const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 0, 0, static_cast<std::uint32_t>(pcm.size()), 0, 0x55};
        Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
        return voice;
    };

    std::vector<std::int16_t> pcm;
    for (int gain = 0; gain < 3; gain++) {
        for (std::uint32_t i = 0; i < Grain; i++) pcm.push_back(static_cast<std::int16_t>(16384 >> gain));
    }

    std::vector<float> delayed(3, 0.0f);
    for (int gain = 0; gain < 3; gain++) {
        for (std::uint32_t i = 0; i < Grain; i++) delayed.push_back(0.5f / static_cast<float>(1 << gain));
    }
    const auto energy = [&delayed](std::uint32_t grainIndex) {
        float sum = 0.0f;
        for (std::uint32_t i = 0; i < Grain; i++) sum += delayed[grainIndex * Grain + i] * delayed[grainIndex * Grain + i];
        return sum;
    };
    const auto largest = [&delayed](std::uint32_t grainIndex) {
        float peak = 0.0f;
        for (std::uint32_t i = 0; i < Grain; i++) peak = std::max(peak, delayed[grainIndex * Grain + i]);
        return peak;
    };

    {
        const auto system = CreateSystem();
        const auto master = Mastering(system, 1);
        const auto sampler = samplerFor(system, 2, pcm);
        Patch(sampler, master);
        Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_PEAK_METER, Ngs2VoicePeakMeterParam{{}, 2, 0});
        Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
        Ngs2SamplerVoiceState state{};
        const auto height = [&sampler, &state] {
            Require(sceNgs2VoiceGetState(sampler, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
            return state.peak_height;
        };
        RenderI16(system);
        Require(Near(height(), std::sqrt(energy(0) / Grain)));
        RenderI16(system);
        Require(Near(height(), std::sqrt((energy(0) + energy(1)) / (2 * Grain))));
        RenderI16(system);
        Require(Near(height(), std::sqrt((energy(1) + energy(2)) / (2 * Grain))));
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }

    {
        const auto system = CreateSystem();
        const auto master = Mastering(system, 1);
        const auto sampler = samplerFor(system, 2, pcm);
        Patch(sampler, master);
        Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_PEAK_METER, Ngs2VoicePeakMeterParam{{}, 1, 0});
        Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
        Ngs2SamplerVoiceState state{};
        const auto height = [&sampler, &state] {
            Require(sceNgs2VoiceGetState(sampler, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
            return state.peak_height;
        };
        RenderI16(system);
        Require(height() == largest(0));
        RenderI16(system);
        Require(height() == std::max(largest(0), largest(1)));
        RenderI16(system);
        Require(height() == std::max(largest(1), largest(2)));
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }

    {
        const auto system = CreateSystem();
        const auto master = Mastering(system, 1);
        std::vector<std::int16_t> levels(256 + 64 + 128 + 128, 8192);
        std::fill_n(levels.begin(), 256 + 64 - 3, 16384);
        const auto sampler = samplerFor(system, 2, levels);
        Patch(sampler, master);
        Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_PEAK_METER, Ngs2VoicePeakMeterParam{{}, 2, 0});
        Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
        const auto renderRms = [&](std::uint32_t frames) {
            Require(sceNgs2SystemSetGrainSamples(system, frames) == SCE_NGS2_OK);
            RenderI16(system, frames);
            Ngs2SamplerVoiceState state{};
            Require(sceNgs2VoiceGetState(sampler, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
            return state.peak_height;
        };
        Require(Near(renderRms(256), std::sqrt(253 * 0.25f / 256)));
        Require(Near(renderRms(64), std::sqrt(317 * 0.25f / 320)));
        Require(Near(renderRms(128), std::sqrt((64 * 0.25f + 128 * 0.0625f) / 192)));
        Require(Near(renderRms(128), 0.25f));
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }

    {
        std::vector<std::int16_t> half(Grain, 0);
        for (std::uint32_t i = 0; i < Grain / 2; i++) half[i] = static_cast<std::int16_t>(16384);
        const auto system = CreateSystem();
        const auto master = Mastering(system, 1);
        const auto sampler = samplerFor(system, 2, half);
        Patch(sampler, master);
        Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_PEAK_METER, Ngs2VoicePeakMeterParam{{}, 2, 0});
        Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
        Ngs2SamplerVoiceState state{};
        const auto height = [&sampler, &state] {
            Require(sceNgs2VoiceGetState(sampler, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
            return state.peak_height;
        };
        RenderI16(system);
        Require(Near(height(), std::sqrt(0.125f)));
        Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
        Require(height() == 0.0f);
        const Ngs2WaveformBlock block{0, half.size() * sizeof(std::int16_t), 0, 0, Grain, 0, 0x55};
        Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, half.data(), 0, 1, &block});
        Patch(sampler, master);
        Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
        RenderI16(system);
        Require(height() == 0.0f);
        Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
        Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, half.data(), 0, 1, &block});
        Patch(sampler, master);
        Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
        Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_PEAK_METER, Ngs2VoicePeakMeterParam{{}, 2, 0});
        RenderI16(system);
        Require(Near(height(), std::sqrt(0.125f)));
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }
}

static std::vector<float> EightLaneRamp(float from, float to, std::uint32_t grain) {
    const float step = (to - from) / static_cast<float>(grain);
    std::vector<float> ramp(grain);
    for (std::uint32_t lane = 0; lane < 8; lane++) {
        float value = from + static_cast<float>(lane) * step;
        for (std::uint32_t frame = lane; frame < grain; frame += 8) {
            ramp[frame] = value;
            value += 8.0f * step;
        }
    }
    return ramp;
}

struct GainRig {
    std::uint32_t grain;
    std::uint32_t channels;
    std::vector<std::int16_t> pcm;
    uintptr_t system = 0;
    uintptr_t sampler = 0;
    uintptr_t master = 0;

    GainRig(std::uint32_t grainFrames, std::uint32_t channelCount, std::int16_t amplitude, std::uint32_t blockFrames)
        : grain(grainFrames), channels(channelCount) {
        system = CreateSystem();
        Require(sceNgs2SystemSetGrainSamples(system, grain) == SCE_NGS2_OK);
        master = Mastering(system, channels);
        sampler = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER));
        Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, channels, 48000, 0, 0, 0}});
        pcm.assign(static_cast<std::size_t>(blockFrames) * channels, amplitude);
        const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 0, 0, blockFrames, 0, 0};
        Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
        Patch(sampler, master);
        Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    }
    ~GainRig() {
        if (system != 0) sceNgs2SystemDestroy(system, nullptr);
    }
    GainRig(const GainRig&) = delete;
    GainRig& operator=(const GainRig&) = delete;

    void Volume(float volume) { Control(sampler, SCE_NGS2_VOICE_PARAM_PORT_VOLUME, Ngs2VoicePortVolumeParam{{}, 0, volume}); }

    void Levels(std::uint32_t matrix, const std::vector<float>& levels) {
        Control(sampler, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, matrix, static_cast<std::uint32_t>(levels.size()), levels.data()});
    }

    void Matrix(std::int32_t matrix) { Control(sampler, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, matrix}); }

    std::vector<float> Render() {
        std::vector<float> out(static_cast<std::size_t>(grain) * channels, -1.0f);
        const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, channels};
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        return out;
    }
};

static void ExpectRampFrames(const std::vector<float>& out, std::uint32_t channels, float source, float from, float to, std::uint32_t grain, std::uint32_t firstFrame = 0) {
    const auto ramp = EightLaneRamp(from, to, grain);
    for (std::uint32_t frame = firstFrame; frame < grain; frame++) {
        for (std::uint32_t channel = 0; channel < channels; channel++) Require(out[frame * channels + channel] == source * ramp[frame]);
    }
}

static void ExpectFlatFrames(const std::vector<float>& out, std::uint32_t channels, float value, std::uint32_t firstFrame, std::uint32_t grain) {
    for (std::uint32_t frame = firstFrame; frame < grain; frame++) {
        for (std::uint32_t channel = 0; channel < channels; channel++) Require(out[frame * channels + channel] == value);
    }
}

static void ExpectMeasuredGains(const std::vector<float>& out, std::uint32_t channels, float source, const std::vector<std::uint32_t>& frames, const std::vector<float>& gains) {
    for (std::size_t i = 0; i < frames.size(); i++) Require(out[frames[i] * channels] == source * gains[i]);
}

static void TestStandardMasteringGainRamp() {
    constexpr std::uint32_t channels = 6;
    for (const std::uint32_t grain : {128u, 192u, 256u}) {
        GainRig rig(grain, channels, 8192, 7 * grain);
        const auto gain = [&](float fbw, float lfe) {
            Control(rig.master, SCE_NGS2_MASTERING_VOICE_PARAM_GAIN, Ngs2MasteringVoiceGainParam{{}, fbw, lfe});
        };
        const auto expect = [&](float oldFbw, float newFbw, float oldLfe, float newLfe) {
            const auto out = rig.Render();
            const auto fbw = EightLaneRamp(oldFbw, newFbw, grain);
            const auto lfe = EightLaneRamp(oldLfe, newLfe, grain);
            for (std::uint32_t frame = 0; frame < grain; frame++) {
                for (std::uint32_t channel = 0; channel < channels; channel++) {
                    Require(out[frame * channels + channel] == 0.25f * (channel == 3 ? lfe[frame] : fbw[frame]));
                }
            }
        };

        rig.Render();
        gain(0.3f, 0.75f);
        expect(0.3f, 0.3f, 0.75f, 0.75f);
        gain(0.61f, -0.2f);
        expect(0.3f, 0.61f, 0.75f, -0.2f);
        expect(0.61f, 0.61f, -0.2f, -0.2f);
        gain(0.61f, 0.0f);
        expect(0.61f, 0.61f, -0.2f, 0.0f);
        Control(rig.master, SCE_NGS2_MASTERING_VOICE_PARAM_SETUP, Ngs2MasteringVoiceSetupParam{{}, channels, 0});
        Event(rig.master, SCE_NGS2_VOICE_EVENT_PLAY);
        gain(0.5f, 2.0f);
        expect(0.5f, 0.5f, 2.0f, 2.0f);
    }
}

static void APS5_VABI SetGainAfterBlock(const Ngs2VoiceCallbackInfo* info) {
    Require(info->flag == SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END);
    Control(info->callback_data, SCE_NGS2_MASTERING_VOICE_PARAM_GAIN, Ngs2MasteringVoiceGainParam{{}, 1.5f, 1.0f});
}

static void TestStandardMasteringGainAfterCallback() {
    const auto system = CreateSystem();
    const std::vector<std::int16_t> silence{0};
    const std::vector<std::int16_t> pcm(3 * Grain, 8192);
    const auto trigger = Sampler(system, silence, 0);
    const auto source = Sampler(system, pcm, 0);
    const auto master = Mastering(system, 1);
    Patch(trigger, master);
    Patch(source, master);
    Control(master, SCE_NGS2_MASTERING_VOICE_PARAM_GAIN, Ngs2MasteringVoiceGainParam{{}, 0.5f, 1.0f});
    Control(trigger, SCE_NGS2_VOICE_PARAM_CALLBACK, Ngs2VoiceCallbackParam{{}, SetGainAfterBlock, master, SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END, 0});
    Event(trigger, SCE_NGS2_VOICE_EVENT_PLAY);
    Event(source, SCE_NGS2_VOICE_EVENT_PLAY);
    std::vector<float> out(Grain);
    const Ngs2RenderBufferInfo output{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
    Require(sceNgs2SystemRender(system, &output, 1) == SCE_NGS2_OK);
    Require(out.back() == 0.125f);
    Require(sceNgs2SystemRender(system, &output, 1) == SCE_NGS2_OK);
    for (std::uint32_t frame = 0; frame < Grain; frame++) Require(out[frame] == 0.25f * (0.5f + static_cast<float>(frame) / Grain));
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestPortVolumeRampLikePs5() {
    for (const std::uint32_t grain : {256u, 128u, 512u}) {
        GainRig rig(grain, 1, 16384, grain * 4);
        rig.Volume(1.0f);
        ExpectFlatFrames(rig.Render(), 1, 0.5f, 3, grain);
        rig.Volume(0.25f);
        ExpectRampFrames(rig.Render(), 1, 0.5f, 1.0f, 0.25f, grain);
        ExpectFlatFrames(rig.Render(), 1, 0.125f, 0, grain);
    }

    const std::vector<std::uint32_t> frames{1, 2, 8, 128, 254, 255};
    GainRig down(256, 1, 16384, 256 * 4);
    down.Volume(1.0f);
    down.Render();
    down.Volume(0.25f);
    ExpectMeasuredGains(down.Render(), 1, 0.5f, frames, {0.997070312f, 0.994140625f, 0.9765625f, 0.625f, 0.255859375f, 0.252929688f});

    const std::vector<std::uint32_t> narrowFrames{1, 2, 8, 64, 126, 127};
    GainRig narrow(128, 1, 16384, 128 * 4);
    narrow.Volume(1.0f);
    narrow.Render();
    narrow.Volume(0.25f);
    ExpectMeasuredGains(narrow.Render(), 1, 0.5f, narrowFrames, {0.994140625f, 0.98828125f, 0.953125f, 0.625f, 0.26171875f, 0.255859375f});

    const std::vector<std::uint32_t> wideFrames{1, 2, 8, 256, 510, 511};
    GainRig wide(512, 1, 16384, 512 * 4);
    wide.Volume(1.0f);
    wide.Render();
    wide.Volume(0.25f);
    ExpectMeasuredGains(wide.Render(), 1, 0.5f, wideFrames, {0.998535156f, 0.997070312f, 0.98828125f, 0.625f, 0.252929688f, 0.251464844f});

    GainRig odd(256, 1, 16384, 256 * 4);
    odd.Volume(0.3f);
    odd.Render();
    odd.Volume(0.7f);
    ExpectMeasuredGains(odd.Render(), 1, 0.5f, {0, 1, 128, 254, 255}, {0.300000012f, 0.301562518f, 0.499999821f, 0.696874678f, 0.698437154f});
}

static void TestPortMatrixLevelRampLikePs5() {
    GainRig rig(256, 1, 8192, 256 * 4);
    rig.Matrix(0);
    ExpectFlatFrames(rig.Render(), 1, 0.25f, 3, 256);
    rig.Levels(0, {0.25f});
    const auto fall = rig.Render();
    ExpectRampFrames(fall, 1, 0.25f, 1.0f, 0.25f, 256);
    ExpectMeasuredGains(fall, 1, 0.25f, {1, 2, 8, 128, 254, 255}, {0.997070312f, 0.994140625f, 0.9765625f, 0.625f, 0.255859375f, 0.252929688f});
    ExpectFlatFrames(rig.Render(), 1, 0.0625f, 0, 256);

    GainRig back(256, 1, 8192, 256 * 4);
    back.Matrix(0);
    back.Levels(0, {0.25f});
    back.Render();
    back.Levels(0, {1.0f});
    const auto rise = back.Render();
    ExpectRampFrames(rise, 1, 0.25f, 0.25f, 1.0f, 256);
    ExpectMeasuredGains(rise, 1, 0.25f, {1, 2, 8, 128, 254, 255}, {0.252929688f, 0.255859375f, 0.2734375f, 0.625f, 0.994140625f, 0.997070312f});

    GainRig product(256, 1, 8192, 256 * 4);
    product.Matrix(0);
    product.Levels(0, {1.0f});
    product.Volume(1.0f);
    product.Render();
    product.Levels(0, {0.5f});
    product.Volume(0.25f);
    const auto ramped = product.Render();
    ExpectRampFrames(ramped, 1, 0.25f, 1.0f, 0.125f, 256);
    ExpectMeasuredGains(ramped, 1, 0.25f, {0, 1, 2, 4, 8, 128, 254, 255}, {1.0f, 0.996582032f, 0.993164064f, 0.986328124f, 0.972656248f, 0.5625f, 0.1318359376f, 0.1284179688f});
    ExpectFlatFrames(product.Render(), 1, 0.03125f, 0, 256);
}

static void APS5_VABI ResumePausedSampler(const Ngs2VoiceCallbackInfo* info) {
    Event(info->callback_data, SCE_NGS2_VOICE_EVENT_RESUME);
    Event(info->callback_data, SCE_NGS2_VOICE_EVENT_PAUSE);
    Event(info->callback_data, SCE_NGS2_VOICE_EVENT_RESUME);
}

static void TestSamplerResumeAfterPause() {
    for (const bool restart : {false, true}) {
        GainRig rig(256, 1, 8192, 256 * 6);
        rig.Render();
        Event(rig.sampler, SCE_NGS2_VOICE_EVENT_PAUSE);
        rig.Render();
        if (restart) {
            Event(rig.sampler, SCE_NGS2_VOICE_EVENT_STOP_IMM);
            Event(rig.sampler, SCE_NGS2_VOICE_EVENT_PLAY);
        } else {
            Event(rig.sampler, SCE_NGS2_VOICE_EVENT_RESUME);
        }
        Event(rig.sampler, SCE_NGS2_VOICE_EVENT_PAUSE);
        Event(rig.sampler, SCE_NGS2_VOICE_EVENT_RESUME);
        const auto out = rig.Render();
        for (std::uint32_t frame = restart ? 3 : 0; frame < 64; frame++) Require(out[frame] == 0.25f * frame / 64.0f);
        ExpectFlatFrames(out, 1, 0.25f, 64, 256);
    }
}

static void TestResumeFromEarlierRackCallback() {
    const auto system = CreateSystem();
    Require(sceNgs2SystemSetGrainSamples(system, 256) == SCE_NGS2_OK);
    const auto master = Mastering(system, 1);
    const std::vector<std::int16_t> silence{0};
    const std::vector<std::int16_t> pcm(256 * 6, 8192);
    const auto trigger = Sampler(system, silence, 0);
    const auto target = Sampler(system, pcm, 0);
    Patch(trigger, master);
    Patch(target, master);
    Control(trigger, SCE_NGS2_VOICE_PARAM_CALLBACK,
            Ngs2VoiceCallbackParam{{}, ResumePausedSampler, target, SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END, 0});
    Event(target, SCE_NGS2_VOICE_EVENT_PLAY);
    Require(RenderI16(system, 256).back() == Ps5I16(0.25f));
    Event(target, SCE_NGS2_VOICE_EVENT_PAUSE);
    Event(trigger, SCE_NGS2_VOICE_EVENT_PLAY);
    Require(RenderI16(system, 256).back() == Ps5I16(0.25f / 64.0f));
    const auto out = RenderI16(system, 256);
    for (std::uint32_t i = 0; i < 256; ++i) Require(out[i] == Ps5I16(i < 64 ? 0.25f * i / 64.0f : 0.25f));
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestPortGainRampResetsLikePs5() {
    {
        GainRig rig(256, 1, 8192, 256 * 4);
        rig.Volume(0.5f);
        rig.Render();
        rig.Volume(0.25f);
        Event(rig.sampler, SCE_NGS2_VOICE_EVENT_STOP_IMM);
        Event(rig.sampler, SCE_NGS2_VOICE_EVENT_PLAY);
        ExpectFlatFrames(rig.Render(), 1, 0.0625f, 3, 256);
    }
    {
        GainRig rig(256, 1, 8192, 256 * 4);
        rig.Volume(0.5f);
        rig.Render();
        rig.Volume(0.25f);
        Event(rig.sampler, SCE_NGS2_VOICE_EVENT_KILL);
        Event(rig.sampler, SCE_NGS2_VOICE_EVENT_PLAY);
        ExpectFlatFrames(rig.Render(), 1, 0.0625f, 3, 256);
    }
    {
        GainRig rig(256, 1, 8192, 256 * 4);
        rig.Volume(0.5f);
        rig.Render();
        rig.Volume(0.25f);
        Event(rig.sampler, SCE_NGS2_VOICE_EVENT_PAUSE);
        Event(rig.sampler, SCE_NGS2_VOICE_EVENT_RESUME);
        ExpectRampFrames(rig.Render(), 1, 0.25f, 0.5f, 0.25f, 256, Ps4Library ? 64 : 0);
    }
    {
        GainRig rig(256, 1, 8192, 256 * 4);
        rig.Volume(0.5f);
        rig.Render();
        rig.Volume(0.25f);
        Patch(rig.sampler, rig.master);
        ExpectRampFrames(rig.Render(), 1, 0.25f, 0.5f, 0.25f, 256);
    }
    {
        GainRig rig(256, 1, 8192, 256 * 4);
        rig.Volume(0.5f);
        rig.Render();
        Patch(rig.sampler, 0);
        rig.Volume(0.25f);
        Patch(rig.sampler, rig.master);
        if (Ps4Library) ExpectFlatFrames(rig.Render(), 1, 0.0625f, 0, 256);
        else ExpectRampFrames(rig.Render(), 1, 0.25f, 0.5f, 0.25f, 256);
    }
    {
        GainRig rig(256, 1, 8192, 256 * 4);
        rig.Volume(1.0f);
        rig.Render();
        rig.Volume(4.0f);
        rig.Volume(0.25f);
        ExpectRampFrames(rig.Render(), 1, 0.25f, 1.0f, 0.25f, 256);
    }
    {
        GainRig rig(256, 1, 8192, 256 * 4);
        rig.Volume(0.5f);
        rig.Render();
        rig.Volume(0.25f);
        rig.Volume(0.5f);
        ExpectFlatFrames(rig.Render(), 1, 0.125f, 0, 256);
    }
}

static void TestPortGainRampFromZeroLikePs5() {
    GainRig rig(256, 1, 8192, 256 * 4);
    rig.Volume(0.0f);
    ExpectFlatFrames(rig.Render(), 1, 0.0f, 0, 256);
    rig.Volume(1.0f);
    ExpectRampFrames(rig.Render(), 1, 0.25f, 0.0f, 1.0f, 256);
    rig.Volume(0.0f);
    ExpectRampFrames(rig.Render(), 1, 0.25f, 1.0f, 0.0f, 256);
}

static void TestMutedPatchCycleRenders() {
    const auto firstBuffer = usedBuffers;
    const auto system = CreateSystem();
    const auto first = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER));
    const auto second = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER));
    Control(first, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, 1, 0});
    Control(second, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, 1, 0});
    Patch(first, second);
    Patch(second, first);
    Control(first, SCE_NGS2_VOICE_PARAM_PORT_VOLUME, Ngs2VoicePortVolumeParam{{}, 0, 0.0f});
    Control(second, SCE_NGS2_VOICE_PARAM_PORT_VOLUME, Ngs2VoicePortVolumeParam{{}, 0, 0.0f});
    Event(first, SCE_NGS2_VOICE_EVENT_PLAY);
    Event(second, SCE_NGS2_VOICE_EVENT_PLAY);
    std::vector<float> out(Grain, -1.0f);
    const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    ResetBuffers(firstBuffer);
}

static void TestMutedPatchAfterGainReset() {
    const std::vector<std::int16_t> pcm(2 * Grain, 8192);
    for (const auto channels : {1u, 2u}) {
        const auto firstBuffer = usedBuffers;
        const auto system = CreateSystem();
        const auto master = Mastering(system, 1);
        const auto first = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER));
        const auto second = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER));
        Control(first, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, channels, 0});
        Control(second, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, 1, 0});
        const auto sampler = Sampler(system, pcm, 0);
        Patch(sampler, first);
        Patch(first, second);
        Patch(second, master);
        for (const auto voice : {sampler, first, second}) Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
        Require(RenderI16(system).back() == 8191);

        if (channels == 1) {
            Event(second, SCE_NGS2_VOICE_EVENT_STOP_IMM);
            Event(second, SCE_NGS2_VOICE_EVENT_PLAY);
        }
        Control(second, SCE_NGS2_VOICE_PARAM_PORT_VOLUME, Ngs2VoicePortVolumeParam{{}, 0, 0.0f});
        Patch(second, first);
        Control(second, SCE_NGS2_VOICE_PARAM_PATCH, Ngs2VoicePatchParam{{}, 1, 0, master});
        for (auto sample : RenderI16(system)) Require(sample == 8191);
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
        ResetBuffers(firstBuffer);
    }
}

static void TestPortGainFusedSumLikePs5() {
    GainRig rig(256, 2, 9830, 256 * 4);
    rig.Levels(0, {0.3f, 0.61f, 0.0f, 0.0f});
    rig.Matrix(0);
    const auto out = rig.Render();
    for (std::uint32_t frame = 3; frame < 256; frame++) Require(out[frame * 2] == 0.272988885641098f && out[frame * 2 + 1] == 0.0f);
    rig.Volume(0.5f);
    const auto ramped = rig.Render();
    const auto left = EightLaneRamp(0.3f, 0.15f, 256);
    const auto right = EightLaneRamp(0.61f, 0.305f, 256);
    const float source = 9830.0f / 32768.0f;
    for (std::uint32_t frame = 0; frame < 256; frame++) Require(ramped[frame * 2] == std::fma(source, right[frame], std::fma(source, left[frame], 0.0f)));
}

static void TestSubmixerMatrix() {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    const auto submixer = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER));
    Control(submixer, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, 2, 0});
    Patch(submixer, master);
    const Ngs2VoiceCommand play{2, 0, 4, 0, {.u = SCE_NGS2_VOICE_EVENT_PLAY}};
    Require(sceNgs2VoiceRunCommands(submixer, &play, 1) == SCE_NGS2_OK);

    const std::vector<std::int16_t> pcm(Grain, 16384);
    const auto sampler = Sampler(system, pcm, 0);
    Patch(sampler, submixer);
    const float levels[2] = {1.0f, 0.5f};
    Control(sampler, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, 0, 2, levels});
    Control(sampler, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
    Control(sampler, SCE_NGS2_VOICE_PARAM_PORT_VOLUME, Ngs2VoicePortVolumeParam{{}, 0, 0.5f});
    Require(sceNgs2VoiceRunCommands(sampler, &play, 1) == SCE_NGS2_OK);

    std::vector<float> out(Grain * 2, -1.0f);
    const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 2};
    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == (i < 3 ? 0.0f : 0.25f) && out[i * 2 + 1] == (i < 3 ? 0.0f : 0.125f));

    Ngs2SubmixerVoiceState state{};
    Require(sceNgs2VoiceGetState(submixer, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
    Require(state.voice_state.state_flags == (SCE_NGS2_VOICE_STATE_FLAG_INUSE | SCE_NGS2_VOICE_STATE_FLAG_PLAYING));

    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
    for (std::uint32_t i = 0; i < Grain; ++i) Require(out[i * 2] == (i < 3 ? 0.25f : 0.0f) && out[i * 2 + 1] == (i < 3 ? 0.125f : 0.0f));
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static std::vector<float> MatrixLevelFrame(const std::vector<float>& levels, bool command) {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    const std::vector<std::int16_t> pcm(Grain, 16384);
    const auto sampler = Sampler(system, pcm, 0);
    Patch(sampler, master);
    if (command) {
        const Ngs2VoiceCommand set{5, 0, 0x11, static_cast<std::uint16_t>(levels.size()), {.levels = levels.data()}};
        Require(sceNgs2VoiceRunCommands(sampler, &set, 1) == SCE_NGS2_OK);
    } else {
        Control(sampler, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, 0, static_cast<std::uint32_t>(levels.size()), levels.data()});
    }
    Control(sampler, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    std::vector<float> out(Grain * 2, -1.0f);
    const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 2};
    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    return {out[6], out[7]};
}

static void TestMatrixLevelClamp() {
    const float inf = INFINITY;
    for (bool command : {false, true}) {
        Require(MatrixLevelFrame({4.0f, -4.0f}, command) == (std::vector<float>{2.0f, -2.0f}));
        Require(MatrixLevelFrame({4.0001f, -4.5f}, command) == (std::vector<float>{2.0f, -2.0f}));
        Require(MatrixLevelFrame({100.0f, -100.0f}, command) == (std::vector<float>{2.0f, -2.0f}));
        Require(MatrixLevelFrame({inf, -inf}, command) == (std::vector<float>{2.0f, -2.0f}));
        Require(MatrixLevelFrame({3.5f, -0.25f}, command) == (std::vector<float>{1.75f, -0.125f}));
        const auto nan = MatrixLevelFrame({NAN, 0.5f}, command);
        Require(std::isnan(nan[0]) && nan[1] == 0.25f);
    }

    const auto system = CreateSystem();
    const std::vector<std::int16_t> silence(Grain, 0);
    const auto sampler = Sampler(system, silence, 0);
    const float levels[2] = {1.0f, 1.0f};
    bool empty = false;
    try { Control(sampler, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, 0, 0, levels}); } catch (const std::invalid_argument&) { empty = true; }
    Require(empty);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static Ngs2VoiceCommand PortVolumeCommand(std::uint32_t port, float volume, std::uint8_t type = 1) {
    return Ngs2VoiceCommand{(port << 24) | 6, 0, type, 0, {.f = volume}};
}

static float PortVolume(uintptr_t voice, std::uint32_t port) {
    Ngs2VoicePortInfo info{};
    Require(sceNgs2VoiceGetPortInfo(voice, port, &info, sizeof(info)) == SCE_NGS2_OK);
    return info.volume;
}

static bool SameBits(float a, float b) {
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

static void TestPortVolumeClampedLikePs5() {
    const std::vector<std::int16_t> pcm(Grain, 16384);
    const float inf = INFINITY;
    const float nan = std::bit_cast<float>(0x7fc00000u);
    const float negativeNan = std::bit_cast<float>(0xffc00000u);
    const float tiny = std::bit_cast<float>(0x000116c2u);
    const auto check = [&](bool command, float sent, float stored) {
        const auto system = CreateSystem();
        const auto sampler = Sampler(system, pcm, 0);
        Patch(sampler, Mastering(system, 1));
        if (command) {
            const auto set = PortVolumeCommand(0, sent);
            Require(sceNgs2VoiceRunCommands(sampler, &set, 1) == SCE_NGS2_OK);
        } else {
            Control(sampler, SCE_NGS2_VOICE_PARAM_PORT_VOLUME, Ngs2VoicePortVolumeParam{{}, 0, sent});
        }
        Require(SameBits(PortVolume(sampler, 0), stored));
        Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
        std::vector<float> out(Grain, -1.0f);
        const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        for (std::size_t i = 0; i < out.size(); ++i) Require(std::isnan(stored) ? std::isnan(out[i]) : out[i] == (i < 3 ? 0.0f : 0.5f * stored) && !std::signbit(out[i]));
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    };
    for (const bool command : {false, true}) {
        for (const auto& [sent, stored] : std::vector<std::pair<float, float>>{
                 {0.0f, 0.0f}, {0.5f, 0.5f}, {1.0f, 1.0f}, {32.0f, 32.0f}, {33.0f, 32.0f}, {inf, 32.0f}, {-1.0f, 0.0f}, {-inf, 0.0f},
                 {-0.0f, -0.0f}, {tiny, tiny}, {-1e-40f, 0.0f}, {nan, nan}, {negativeNan, negativeNan}}) {
            check(command, sent, stored);
        }
    }
    for (const auto& [sent, stored] : std::vector<std::pair<float, float>>{{2.0f, 2.0f}, {31.0f, 31.0f}, {32.5f, 32.0f}, {64.0f, 32.0f}, {1e30f, 32.0f}, {-0.5f, 0.0f}, {-1e30f, 0.0f}}) {
        check(false, sent, stored);
    }

    const auto preset = [&](uintptr_t& system) {
        system = CreateSystem();
        const auto sampler = Sampler(system, pcm, 0);
        Patch(sampler, Mastering(system, 1));
        const auto set = PortVolumeCommand(0, 0.5f);
        Require(sceNgs2VoiceRunCommands(sampler, &set, 1) == SCE_NGS2_OK);
        return sampler;
    };
    const auto run = [&](const std::vector<Ngs2VoiceCommand>& commands, int result, float port0, std::uint32_t port = 1, float other = 1.0f) {
        uintptr_t system = 0;
        const auto sampler = preset(system);
        Require(sceNgs2VoiceRunCommands(sampler, commands.data(), commands.size()) == result);
        Require(SameBits(PortVolume(sampler, 0), port0) && SameBits(PortVolume(sampler, port), other));
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    };
    for (const std::uint8_t type : {0x11, 0x02, 0x03, 0x04, 0x00}) run({PortVolumeCommand(0, 2.0f, type)}, SCE_NGS2_OK, 2.0f);
    auto realDouble = PortVolumeCommand(0, 0.0f, 0x02);
    const double two = 2.0;
    std::memcpy(&realDouble.value, &two, sizeof(two));
    run({realDouble}, SCE_NGS2_OK, 0.0f);
    auto counted = PortVolumeCommand(0, 2.0f);
    counted.count = 1;
    run({counted}, SCE_NGS2_OK, 2.0f);
    auto flagged = PortVolumeCommand(0, 2.0f);
    flagged.flags = 1;
    run({flagged}, SCE_NGS2_OK, 2.0f);
    run({PortVolumeCommand(1, 2.0f)}, SCE_NGS2_OK, 0.5f, 1, 2.0f);
    run({PortVolumeCommand(7, 2.0f)}, SCE_NGS2_OK, 0.5f, 7, 2.0f);
    run({PortVolumeCommand(8, 2.0f)}, SCE_NGS2_ERROR_INVALID_VOICE_OUTPUT_INDEX, 0.5f);
    run({PortVolumeCommand(255, 2.0f)}, SCE_NGS2_ERROR_INVALID_VOICE_OUTPUT_INDEX, 0.5f);
    run({PortVolumeCommand(0, 2.0f), PortVolumeCommand(8, 3.0f), PortVolumeCommand(1, 4.0f)}, SCE_NGS2_ERROR_INVALID_VOICE_OUTPUT_INDEX, 0.5f);
    run({PortVolumeCommand(0, 2.0f), PortVolumeCommand(0, 40.0f)}, SCE_NGS2_OK, 32.0f);
    run({PortVolumeCommand(0, 2.0f), PortVolumeCommand(0, 3.0f, 0x03)}, SCE_NGS2_OK, 3.0f);
    run({PortVolumeCommand(0, 3.0f, 0x03), PortVolumeCommand(0, 2.0f)}, SCE_NGS2_OK, 2.0f);

    uintptr_t system = 0;
    const auto sampler = preset(system);
    const std::vector<Ngs2VoiceCommand> mixed{Ngs2VoiceCommand{2, 0, 4, 0, {.u = SCE_NGS2_VOICE_EVENT_PLAY}}, PortVolumeCommand(8, 2.0f)};
    Require(sceNgs2VoiceRunCommands(sampler, mixed.data(), mixed.size()) == SCE_NGS2_ERROR_INVALID_VOICE_OUTPUT_INDEX);
    Require(SameBits(PortVolume(sampler, 0), 0.5f));
    const auto master = Mastering(system, 1);
    const auto masterVolume = PortVolumeCommand(0, 2.0f);
    Require(sceNgs2VoiceRunCommands(master, &masterVolume, 1) == SCE_NGS2_ERROR_INVALID_VOICE_OUTPUT_INDEX);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static int allocations = 0;
static std::int32_t APS5_VABI Allocate(Ngs2ContextBufferInfo* info) {
    Require(info->host_buffer == nullptr && info->host_buffer_size != 0 && info->user_data == 9);
    info->host_buffer = std::calloc(1, info->host_buffer_size);
    allocations++;
    return SCE_NGS2_OK;
}
static std::int32_t APS5_VABI Release(Ngs2ContextBufferInfo* info) {
    Require(info->host_buffer != nullptr && info->user_data == 9);
    std::free(info->host_buffer);
    allocations--;
    return SCE_NGS2_OK;
}

struct ReverbFrame {
    std::uint32_t frame;
    std::vector<float> samples;
};

struct ReverbCase {
    std::uint32_t channels;
    float amplitude;
    bool noise;
    Ngs2ReverbI3DL2Param params;
    std::int32_t changeGrain;
    Ngs2ReverbI3DL2Param change;
    std::vector<ReverbFrame> expected;
};

static std::vector<float> RenderReverb(const ReverbCase& reverbCase, std::uint32_t frames) {
    const auto firstBuffer = usedBuffers;
    const auto system = CreateSystem();
    Require(sceNgs2SystemSetGrainSamples(system, 256) == SCE_NGS2_OK);
    const auto channels = reverbCase.channels;
    const auto master = Mastering(system, channels);
    const auto reverb = Voice(CreateRack(system, SCE_NGS2_RACK_ID_REVERB));
    Control(reverb, SCE_NGS2_REVERB_VOICE_PARAM_SETUP, Ngs2ReverbVoiceSetupParam{{}, channels, channels, 0, 0});
    Control(reverb, SCE_NGS2_REVERB_VOICE_PARAM_I3DL2, Ngs2ReverbVoiceI3DL2Param{{}, reverbCase.params});
    Patch(reverb, master);
    Event(reverb, SCE_NGS2_VOICE_EVENT_PLAY);
    std::vector<std::int16_t> pcm(4096 * channels, 0);
    std::uint32_t seed = 1;
    for (std::uint32_t i = 0; reverbCase.noise && i + 3 * channels < pcm.size(); i++) {
        seed = seed * 1664525u + 1013904223u;
        if (i < 3000 * channels) pcm[i] = static_cast<std::int16_t>(static_cast<std::int32_t>((seed >> 16) & 0x3fff) - 0x2000);
    }
    for (std::uint32_t c = 0; !reverbCase.noise && c < channels; c++) pcm[c] = static_cast<std::int16_t>((16384 - 4000 * static_cast<std::int32_t>(c)) * reverbCase.amplitude);
    const auto sampler = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER));
    Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, channels, 48000, 0, 0, 0}});
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 0, 0, 4096, 0, 0};
    Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
    Patch(sampler, reverb);
    std::vector<float> identity(channels * channels, 0.0f);
    for (std::uint32_t c = 0; c < channels; c++) identity[c * channels + c] = 1.0f;
    Control(sampler, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, 0, channels * channels, identity.data()});
    Control(sampler, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    std::vector<float> all;
    std::vector<float> out(256 * channels);
    for (std::uint32_t grain = 0; grain * 256 < frames; grain++) {
        if (static_cast<std::int32_t>(grain) == reverbCase.changeGrain) Control(reverb, SCE_NGS2_REVERB_VOICE_PARAM_I3DL2, Ngs2ReverbVoiceI3DL2Param{{}, reverbCase.change});
        const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, channels};
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        all.insert(all.end(), out.begin(), out.end());
    }
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    ResetBuffers(firstBuffer);
    return all;
}

static void TestReverb() {
    const Ngs2ReverbI3DL2Param cave{1.0f, 0.0f, -1000, 0, 0, 2.91f, 1.3f, -602, 0.015f, -302, 0.022f, 100.0f, 100.0f, 5000.0f, {}};
    auto changed = cave;
    changed.reflection_pattern = 5;
    changed.decay_time = 0.7f;
    changed.decay_hf_ratio = 0.6f;
    changed.reflections_delay = 0.004f;
    changed.reverb_delay = 0.03f;
    changed.room_hf = -900;
    changed.wet = 0.6f;
    changed.dry = 0.4f;
    auto denser = cave;
    denser.density = 99.999f;
    const std::vector<ReverbCase> cases = {
        {2, 1.0f, false, cave, -1, {}, {{100, {0, 0}}, {723, {0.0687032491f, 0.0687032491f}}, {1055, {0.0392590016f, 0.0392590016f}}, {1417, {0.0131517649f, 0.0131517649f}},
            {1779, {0.0098147504f, 0.0098147504f}}, {2500, {0, 0}}, {4000, {1.45101382e-07f, -1.15403088e-06f}}, {6000, {0.000655628915f, 3.03641864e-05f}},
            {9000, {0.000400578661f, -0.000684358703f}}, {12000, {0.000191548112f, 0.000220489033f}}, {16000, {0.000210488462f, 0.000146183695f}},
            {20000, {2.41150738e-05f, -0.000864534522f}}, {26000, {0.000125532999f, -0.000234790568f}}, {32000, {-0.000462158496f, 4.56995949e-05f}}}},
        {2, 1.0f, false, {1.0f, 0.0f, -500, -800, 3, 1.2f, 0.5f, -300, 0.01f, 0, 0.03f, 80.0f, 60.0f, 3000.0f, {}}, -1, {},
            {{100, {0, 0}}, {723, {0.000166983227f, 0.000166983227f}}, {1055, {-3.41919585e-05f, -3.41919585e-05f}}, {1417, {0, 0}}, {1779, {0, 0}},
            {2500, {0, 1.55222626e-08f}}, {4000, {-0.000106364969f, 9.90879998e-05f}}, {6000, {0.00013573296f, 7.22560799e-06f}},
            {9000, {-7.91876082e-05f, 0.000225067721f}}, {12000, {0.000150469248f, 0.00036288987f}}, {16000, {-7.86288219e-05f, -0.000195921995f}},
            {20000, {1.01910318e-05f, 5.79599109e-05f}}, {26000, {2.14232614e-06f, -2.05506512e-05f}}, {32000, {-4.31467561e-06f, 2.34100444e-05f}}}},
        {6, 1.0f, false, {1.0f, 0.2f, -200, -300, 12, 1.0f, 0.9f, -100, 0.03f, -100, 0.04f, 70.0f, 90.0f, 4000.0f, {}}, -1, {},
            {{6000, {-0.000167909253f, -0.000179917421f, -0.000647808949f, 0, 3.22720189e-05f, 0.000213803389f}},
            {9000, {8.47857882e-05f, 8.62322413e-05f, -0.000100753634f, 0, 0.000109430795f, -0.000122895101f}},
            {12000, {4.37544441e-05f, 3.58103216e-06f, -0.00013746327f, 0, 9.3237948e-05f, -0.00013529828f}},
            {16000, {8.63046807e-08f, 1.62214419e-05f, 8.89167641e-05f, 0, 1.02178528e-05f, 0.000201705057f}},
            {20000, {-9.6526619e-06f, -2.73812566e-05f, -1.92096536e-07f, 0, -0.000116049101f, 6.94858772e-06f}},
            {26000, {1.27750207e-06f, -1.59169917e-06f, 5.30674515e-05f, 0, -3.59285696e-05f, 5.16466662e-06f}},
            {32000, {3.5737969e-06f, 4.19655044e-06f, -2.30460955e-07f, 0, 1.16596939e-05f, 1.14889262e-05f}}}},
        {2, 1.0f, false, cave, 6, changed, {{723, {0.0687032491f, 0.0687032491f}}, {1055, {0.0392590016f, 0.0392590016f}}, {1417, {0.0131517649f, 0.0131517649f}},
            {1779, {4.38156894e-05f, 4.38156894e-05f}}, {2500, {0, 0}}, {4000, {-1.60370582e-05f, -4.44955149e-05f}}, {6000, {1.02755057e-05f, 8.34046841e-06f}},
            {9000, {1.1641363e-05f, -4.69685165e-06f}}, {12000, {3.57917179e-06f, -2.34550089e-06f}}, {16000, {-8.00212234e-08f, 3.19533115e-06f}},
            {20000, {5.66619519e-07f, 4.26969848e-07f}}, {26000, {1.46052287e-07f, -2.44572629e-08f}}, {32000, {-4.45668853e-08f, 1.51349102e-08f}}}},
        {2, 0.02f, false, {40.0f, -3.0f, 5000, 500, 20, 50.0f, 5.0f, 3000, 0.9f, 5000, 0.9f, 300.0f, 300.0f, 50000.0f, {}}, -1, {},
            {{14403, {0.877262115f, 0.877262115f}}, {14500, {0, 0}}, {15000, {0, 0}}, {15500, {0, 7.50572099e-07f}}, {16000, {4.95207075e-07f, 6.37215771e-06f}},
            {20000, {0.00482429564f, -0.00149071764f}}, {26000, {-0.0096597122f, 0.00718426611f}}, {32000, {0.0107425917f, -0.000738018774f}}}},
        {2, 1.0f, false, {1.0f, 0.3f, 0, -200, 15, 0.8f, 1.0f, 0, 0.002f, -500, 0.004f, 60.0f, 80.0f, 6000.0f, {}}, -1, {},
            {{60, {0, 0}}, {99, {0.0947210863f, 0.0947210863f}}, {100, {0.0472047739f, 0.0472047739f}}, {150, {0, 0}}, {200, {0, 0}}, {300, {0, 0}},
            {2000, {-9.86956729e-06f, 7.96923473e-07f}}, {3000, {-0.000152820328f, -4.59704825e-06f}}, {5000, {0.000203833857f, -0.000208990226f}},
            {8000, {-3.69777154e-05f, -0.000259475899f}}}},
        {2, 1.0f, true, cave, 6, changed, {{1540, {0.0222691782f, 0.0242232569f}}, {1600, {0.0201471522f, 0.0186609477f}}, {1700, {-0.0211425349f, -0.0235042125f}},
            {1780, {-0.0168117173f, 0.00417749817f}}, {1800, {-0.0866222829f, -0.0945812687f}}, {2000, {0.0131965755f, -0.0707511827f}},
            {2500, {0.0942443311f, -0.100531064f}}, {3500, {0.000985965831f, 0.000946713379f}}, {8000, {-0.000968122098f, 0.000556072395f}},
            {15000, {0.000227724231f, 0.000151095577f}}}},
        {2, 1.0f, true, cave, 20, denser, {{5200, {-0.00942458585f, -0.0064059021f}}, {6000, {0.00248076022f, 0.00317249796f}},
            {8000, {0.00102439919f, 0.00105210941f}}, {12000, {1.63059376e-05f, 6.10309735e-06f}}, {20000, {-1.08853078e-06f, -2.99162899e-08f}}}},
    };
    for (const auto& reverbCase : cases) {
        const auto out = RenderReverb(reverbCase, 32256);
        for (const auto& expected : reverbCase.expected) {
            for (std::uint32_t c = 0; c < reverbCase.channels; c++) {
                if (c == 3) continue;
                const float value = out[expected.frame * reverbCase.channels + c];
                Require(std::fabs(value - expected.samples[c]) <= 2e-7f + std::fabs(expected.samples[c]) * 1e-5f);
            }
        }
    }
}

static std::vector<float> RenderReverbChannels(std::uint32_t inputs, std::uint32_t outputs, const Ngs2ReverbI3DL2Param& params, const std::vector<std::int16_t>& pcm, std::uint32_t frames) {
    const auto firstBuffer = usedBuffers;
    const auto system = CreateSystem();
    Require(sceNgs2SystemSetGrainSamples(system, 256) == SCE_NGS2_OK);
    const auto master = Mastering(system, outputs);
    const auto reverb = Voice(CreateRack(system, SCE_NGS2_RACK_ID_REVERB));
    Control(reverb, SCE_NGS2_REVERB_VOICE_PARAM_SETUP, Ngs2ReverbVoiceSetupParam{{}, inputs, outputs, 0, 0});
    Control(reverb, SCE_NGS2_REVERB_VOICE_PARAM_I3DL2, Ngs2ReverbVoiceI3DL2Param{{}, params});
    Patch(reverb, master);
    Event(reverb, SCE_NGS2_VOICE_EVENT_PLAY);
    const auto sampler = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER));
    Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, inputs, 48000, 0, 0, 0}});
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 0, 0, static_cast<std::uint32_t>(pcm.size() / inputs), 0, 0};
    Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
    Patch(sampler, reverb);
    std::vector<float> identity(inputs * inputs, 0.0f);
    for (std::uint32_t c = 0; c < inputs; c++) identity[c * inputs + c] = 1.0f;
    Control(sampler, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, 0, inputs * inputs, identity.data()});
    Control(sampler, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    std::vector<float> all;
    std::vector<float> out(256 * outputs);
    for (std::uint32_t grain = 0; grain * 256 < frames; grain++) {
        const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, outputs};
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        all.insert(all.end(), out.begin(), out.end());
    }
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    ResetBuffers(firstBuffer);
    return all;
}

static void TestReverbConversion() {
    Ngs2ReverbI3DL2Param mixed{1.0f, 1.0f, -1000, 0, 0, 2.91f, 1.3f, -602, 0.015f, -302, 0.022f, 100.0f, 100.0f, 5000.0f, {}};
    std::vector<std::int16_t> stereo(4096 * 2, 0);
    std::uint32_t seed = 1;
    for (std::uint32_t i = 0; i < 3000 * 2; i++) {
        seed = seed * 1664525u + 1013904223u;
        stereo[i] = static_cast<std::int16_t>(static_cast<std::int32_t>((seed >> 16) & 0x3fff) - 0x2000);
    }
    const auto same = RenderReverbChannels(2, 2, mixed, stereo, 8192);
    for (std::uint32_t outputs : {6u, 8u}) {
        const auto surround = RenderReverbChannels(2, outputs, mixed, stereo, 8192);
        float sides = 0.0f;
        float lfe = 0.0f;
        for (std::uint32_t frame = 0; frame < 8192; frame++) {
            for (std::uint32_t c = 0; c < 2; c++) Require(std::fabs(surround[frame * outputs + c] - same[frame * 2 + c]) <= 1e-7f + std::fabs(same[frame * 2 + c]) * 1e-5f);
            for (std::uint32_t c = 2; c < outputs; c++) {
                if (c != 3) sides = std::max(sides, std::fabs(surround[frame * outputs + c]));
            }
            lfe = std::max(lfe, std::fabs(surround[frame * outputs + 3]));
        }
        Require(sides > 1e-4f && lfe == 0.0f);
    }

    auto dry = mixed;
    dry.wet = 0.0f;
    const std::int16_t levels[6] = {8192, 4096, 2048, 1024, 512, 256};
    std::vector<std::int16_t> six(4096 * 6);
    for (std::size_t i = 0; i < six.size(); i++) six[i] = levels[i % 6];
    const auto down = RenderReverbChannels(6, 2, dry, six, 2048);
    const float half = std::numbers::sqrt2_v<float> / 2.0f;
    const float left = (8192.0f + 2048.0f * half + 512.0f * 0.5f) / 32768.0f;
    const float right = (4096.0f + 2048.0f * half + 256.0f * 0.5f) / 32768.0f;
    Require(std::fabs(down[1024 * 2] - left) <= left * 1e-5f && std::fabs(down[1024 * 2 + 1] - right) <= right * 1e-5f);
}

static void TestReverbSetup() {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    const auto reverb = Voice(CreateRack(system, SCE_NGS2_RACK_ID_REVERB));
    Control(reverb, SCE_NGS2_REVERB_VOICE_PARAM_SETUP, Ngs2ReverbVoiceSetupParam{{}, 1, 2, 0, 0});
    Control(reverb, SCE_NGS2_REVERB_VOICE_PARAM_SETUP, Ngs2ReverbVoiceSetupParam{{}, 2, 2, 0, 0});
    Ngs2ReverbI3DL2Param invalid{1.0f, 0.0f, 0, 0, 0, 1.0f, 1.0f, 0, 0.0f, 0, 0.0f, 100.0f, 100.0f, 5000.0f, {}};
    invalid.decay_time = NAN;
    bool nan = false;
    try { Control(reverb, SCE_NGS2_REVERB_VOICE_PARAM_I3DL2, Ngs2ReverbVoiceI3DL2Param{{}, invalid}); } catch (const std::invalid_argument&) { nan = true; }
    Require(nan);
    Patch(reverb, master);
    Event(reverb, SCE_NGS2_VOICE_EVENT_PLAY);
    const std::vector<std::int16_t> pcm(Grain * 64, 16384);
    const auto sampler = Sampler(system, pcm, 0);
    Patch(sampler, reverb);
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    std::vector<float> out(Grain * 2);
    const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 2};
    float loudest = 0.0f;
    for (std::uint32_t grain = 0; grain < 600; grain++) {
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        for (float sample : out) loudest = std::max(loudest, std::fabs(sample));
    }
    Require(loudest > 0.0f && loudest < 1e-8f);
    Ngs2VoiceState state{};
    Require(sceNgs2VoiceGetState(reverb, &state, sizeof(state)) == SCE_NGS2_OK && (state.state_flags & SCE_NGS2_VOICE_STATE_FLAG_INUSE) != 0);
    Require(sceNgs2SystemSetSampleRate(system, 7000) == SCE_NGS2_ERROR_INVALID_SAMPLE_RATE);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);

    Ngs2ReverbRackOption option{};
    option.rack_option.size = sizeof(option);
    option.rack_option.max_grain_samples = 512;
    option.rack_option.max_voices = 1;
    option.rack_option.max_input_delay_blocks = 1;
    option.rack_option.max_matrices = 1;
    option.rack_option.max_ports = 8;
    option.max_channels = 8;
    option.reverb_size = 1;
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_REVERB, &option.rack_option, &query) == SCE_NGS2_OK);
    for (std::uint32_t size : {0u, 2u}) {
        option.reverb_size = size;
        bool unsupported = false;
        try { sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_REVERB, &option.rack_option, &query); } catch (const std::runtime_error&) { unsupported = true; }
        Require(unsupported);
    }
}

static void TestSampleRate() {
    const auto system = CreateSystem();
    Require(sceNgs2SystemSetSampleRate(0x1234, 96000) == SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE);
    Require(sceNgs2SystemSetSampleRate(system, 0) == SCE_NGS2_ERROR_INVALID_SAMPLE_RATE);
    Require(sceNgs2SystemSetSampleRate(system, 96000) == SCE_NGS2_OK);
    Ngs2SystemInfo info{};
    Require(sceNgs2SystemGetInfo(system, &info, sizeof(info)) == SCE_NGS2_OK && info.sample_rate == 96000);

    const auto master = Mastering(system, 1);
    const std::vector<std::int16_t> pcm{0, 1000, 2000, 3000};
    const auto sampler = Sampler(system, pcm, 2);
    Patch(sampler, master);
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    const std::int16_t expected[] = {0, 0, 0, 0, 0, -30, 0, 469,
        999, 1499, 1999, 2621, 2999, 1499, 0, 378,
        999, 1499, 1999, 2621, 2999, 1530, 0, -90};
    const auto out = RenderI16(system);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i] == (i < std::size(expected) ? expected[i] : 0));
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static bool SystemOptionThrows(const Ngs2SystemOption& option) {
    Ngs2ContextBufferInfo query{};
    try {
        sceNgs2SystemQueryBufferSize(&option, &query);

    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

static void TestSystemOptionFlags() {
    Ngs2SystemOption option{};
    Require(sceNgs2SystemResetOption(&option) == SCE_NGS2_OK && option.flags == 0);
    option.flags = 0x2;
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2SystemQueryBufferSize(&option, &query) == SCE_NGS2_OK && query.host_buffer_size != 0);
    const auto info = Buffer(query);
    uintptr_t system = 0;
    Require(sceNgs2SystemCreate(&option, &info, &system) == SCE_NGS2_OK && system != 0);
    Require(sceNgs2SystemSetGrainSamples(system, Grain) == SCE_NGS2_OK);
    const auto master = Mastering(system, 1);
    const std::vector<std::int16_t> pcm{1000, 2000, 3000, 4000};
    const auto sampler = Sampler(system, pcm, 2);
    Patch(sampler, master);
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    const auto out = RenderI16(system);
    for (std::uint32_t i = 0; i < Grain; ++i) Require(out[i] == (i < 3 || i - 3 >= pcm.size() * 2 ? 0 : TowardZero(pcm[(i - 3) % pcm.size()])));
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);

    for (const std::uint32_t flags : {0x1u, 0x3u, 0x4u, 0x80000000u, 0x80000002u}) {
        option.flags = flags;
        Require(SystemOptionThrows(option));
    }
}

static void TestUserData() {
    uintptr_t value = 1;
    Require(sceNgs2SystemSetUserData(0x1234, 5) == SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE);
    Require(sceNgs2SystemGetUserData(0x1234, &value) == SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE && value == 1);
    const auto system = CreateSystem();
    Require(sceNgs2SystemGetUserData(system, &value) == SCE_NGS2_OK && value == 0);
    Require(sceNgs2SystemSetUserData(system, 0xfedcba9876543210) == SCE_NGS2_OK);
    Require(sceNgs2SystemGetUserData(system, &value) == SCE_NGS2_OK && value == 0xfedcba9876543210);
    bool threw = false;
    try {
        sceNgs2SystemGetUserData(system, nullptr);

    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    threw = false;
    try {
        sceNgs2SystemGetUserData(system, reinterpret_cast<uintptr_t*>(0x10));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    Require(sceNgs2RackSetUserData(0x1234, 5) == SCE_NGS2_ERROR_INVALID_RACK_HANDLE);
    Require(sceNgs2RackSetUserData(system, 5) == SCE_NGS2_ERROR_INVALID_RACK_HANDLE);
    value = 1;
    Require(sceNgs2RackGetUserData(0x1234, &value) == SCE_NGS2_ERROR_INVALID_RACK_HANDLE && value == 1);
    Require(sceNgs2RackGetUserData(system, &value) == SCE_NGS2_ERROR_INVALID_RACK_HANDLE && value == 1);
    Require(sceNgs2RackGetUserData(0x1234, nullptr) == SCE_NGS2_ERROR_INVALID_RACK_HANDLE);
    const auto rack = CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER);
    const auto other = CreateRack(system, SCE_NGS2_RACK_ID_MASTERING);
    Require(sceNgs2RackGetUserData(rack, &value) == SCE_NGS2_OK && value == 0);
    Require(sceNgs2RackSetUserData(rack, 0x0123456789abcdef) == SCE_NGS2_OK);
    Require(sceNgs2RackGetUserData(rack, &value) == SCE_NGS2_OK && value == 0x0123456789abcdef);
    Require(sceNgs2RackGetUserData(other, &value) == SCE_NGS2_OK && value == 0);
    Require(sceNgs2SystemGetUserData(system, &value) == SCE_NGS2_OK && value == 0xfedcba9876543210);
    Require(sceNgs2RackSetUserData(other, 0) == SCE_NGS2_OK);
    Require(sceNgs2RackGetUserData(rack, &value) == SCE_NGS2_OK && value == 0x0123456789abcdef);
    threw = false;
    try {
        sceNgs2RackGetUserData(rack, nullptr);

    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    threw = false;
    try {
        sceNgs2RackGetUserData(rack, reinterpret_cast<uintptr_t*>(0x10));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    value = 1;
    Require(sceNgs2RackGetUserData(rack, &value) == SCE_NGS2_ERROR_INVALID_RACK_HANDLE && value == 1);
    Require(sceNgs2RackSetUserData(rack, 5) == SCE_NGS2_ERROR_INVALID_RACK_HANDLE);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestMasteringGain() {
    const auto system = CreateSystem();
    const auto stereo = Mastering(system, 2);
    const auto surround = Mastering(system, 6);
    const std::uint32_t quadChannels = Ps4Library ? 2 : 4;
    const auto quad = Mastering(system, quadChannels);
    Control(stereo, SCE_NGS2_MASTERING_VOICE_PARAM_GAIN, Ngs2MasteringVoiceGainParam{{}, 0.5f, 1.0f});
    Control(surround, SCE_NGS2_MASTERING_VOICE_PARAM_GAIN, Ngs2MasteringVoiceGainParam{{}, 0.5f, 0.25f});
    Control(surround, SCE_NGS2_MASTERING_VOICE_PARAM_OUTPUT, Ngs2MasteringVoiceOutputParam{{}, 1});
    Control(quad, SCE_NGS2_MASTERING_VOICE_PARAM_GAIN, Ngs2MasteringVoiceGainParam{{}, 0.5f, 0.25f});
    Control(quad, SCE_NGS2_MASTERING_VOICE_PARAM_OUTPUT, Ngs2MasteringVoiceOutputParam{{}, 2});
    const std::vector<std::int16_t> pcm(Grain, 16384);
    const auto toStereo = Sampler(system, pcm, 0);
    const float stereoLevels[2] = {1.0f, 0.5f};
    Control(toStereo, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, 0, 2, stereoLevels});
    Control(toStereo, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
    Patch(toStereo, stereo);
    Event(toStereo, SCE_NGS2_VOICE_EVENT_PLAY);
    const auto toSurround = Sampler(system, pcm, 0);
    const float surroundLevels[6] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    Control(toSurround, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, 0, 6, surroundLevels});
    Control(toSurround, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
    Patch(toSurround, surround);
    Event(toSurround, SCE_NGS2_VOICE_EVENT_PLAY);
    const auto toQuad = Sampler(system, pcm, 0);
    Control(toQuad, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, 0, quadChannels, surroundLevels});
    Control(toQuad, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
    Patch(toQuad, quad);
    Event(toQuad, SCE_NGS2_VOICE_EVENT_PLAY);

    std::vector<float> outStereo(Grain * 2, -1.0f);
    std::vector<float> outSurround(Grain * 6, -1.0f);
    std::vector<float> outQuad(Grain * quadChannels, -1.0f);
    const Ngs2RenderBufferInfo info[3] = {
        {outStereo.data(), outStereo.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 2},
        {outSurround.data(), outSurround.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 6},
        {outQuad.data(), outQuad.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, quadChannels},
    };
    Require(sceNgs2SystemRender(system, info, 3) == SCE_NGS2_OK);
    for (std::uint32_t i = 0; i < Grain; i++) {
        Require(outStereo[i * 2] == (i < 3 ? 0.0f : 0.25f) && outStereo[i * 2 + 1] == (i < 3 ? 0.0f : 0.125f));
        for (std::uint32_t channel = 0; channel < 6; channel++) {
            if (Ps4Library && channel == 3) continue;
            Require(outSurround[i * 6 + channel] == (i < 3 ? 0.0f : channel == 3 ? 0.125f : 0.25f));
        }
        for (std::uint32_t channel = 0; channel < quadChannels; channel++) Require(outQuad[i * quadChannels + channel] == (i < 3 ? 0.0f : channel == 3 ? 0.125f : 0.25f));
    }
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);

    const auto loudSystem = CreateSystem();
    const auto loud = Mastering(loudSystem, 1);
    Control(loud, SCE_NGS2_MASTERING_VOICE_PARAM_GAIN, Ngs2MasteringVoiceGainParam{{}, 2.0f, 2.0f});
    const std::vector<std::int16_t> loudPcm(Grain * 2, 24576);
    const auto toLoud = Sampler(loudSystem, loudPcm, 0);
    Patch(toLoud, loud);
    Event(toLoud, SCE_NGS2_VOICE_EVENT_PLAY);
    auto clipped = RenderI16(loudSystem);
    for (std::uint32_t i = 0; i < Grain; ++i) Require(clipped[i] == (i < 3 ? 0 : 32767));
    Control(loud, SCE_NGS2_MASTERING_VOICE_PARAM_SETUP, Ngs2MasteringVoiceSetupParam{{}, 1, 0});
    Event(loud, SCE_NGS2_VOICE_EVENT_PLAY);
    auto reset = RenderI16(loudSystem);
    for (std::int16_t sample : reset) Require(sample == 24575);
    Require(sceNgs2SystemDestroy(loudSystem, nullptr) == SCE_NGS2_OK);
}

static int ControlMasteringEffect(uintptr_t voice, std::uint32_t id, std::uint16_t size, std::uint32_t enable, std::uint32_t value) {
    std::array<std::uint32_t, 6> bytes{};
    auto& param = reinterpret_cast<Ngs2MasteringVoiceEffectParam&>(bytes);
    param = {{size, 0, id}, enable, value};
    return sceNgs2VoiceControl(voice, &param.header);
}

static std::vector<float> RenderMasteringEffects(bool withParams) {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 6);
    const std::vector<std::int16_t> pcm(Grain * 2, 16384);
    const auto source = Sampler(system, pcm, 0);
    const std::vector<float> levels(6, 1.0f);
    Control(source, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, 0, 6, levels.data()});
    Control(source, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
    Patch(source, master);
    Event(source, SCE_NGS2_VOICE_EVENT_PLAY);
    if (withParams) {
        Require(ControlMasteringEffect(master, SCE_NGS2_MASTERING_VOICE_PARAM_PEAK_METER, 16, 1, 1) == SCE_NGS2_OK);
        Require(ControlMasteringEffect(master, SCE_NGS2_MASTERING_VOICE_PARAM_LFE, 16, 0, 40) == SCE_NGS2_OK);
        Require(ControlMasteringEffect(master, SCE_NGS2_MASTERING_VOICE_PARAM_LIMITER, 16, 1, 0x7fc00000) == SCE_NGS2_OK);
    }
    std::vector<float> out(Grain * 6, -1.0f);
    const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 6};
    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    return out;
}

static void TestMasteringEffectParams() {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 6);
    const std::uint32_t effects[] = {SCE_NGS2_MASTERING_VOICE_PARAM_LFE, SCE_NGS2_MASTERING_VOICE_PARAM_LIMITER, SCE_NGS2_MASTERING_VOICE_PARAM_PEAK_METER};
    for (const auto id : effects) {
        Require(ControlMasteringEffect(master, id, 8, 0, 0) == SCE_NGS2_ERROR_INVALID_VOICE_CONTROL_SIZE);
        Require(ControlMasteringEffect(master, id, 16, 0, 0) == SCE_NGS2_OK);
        Require(ControlMasteringEffect(master, id, 24, 0, 0) == SCE_NGS2_OK);
    }
    for (const std::uint32_t mode : {0u, 1u, 2u}) {
        Require(ControlMasteringEffect(master, SCE_NGS2_MASTERING_VOICE_PARAM_PEAK_METER, 16, mode, 1) == SCE_NGS2_OK);
    }
    for (const std::uint32_t mode : {3u, 0xffffffffu}) {
        Require(ControlMasteringEffect(master, SCE_NGS2_MASTERING_VOICE_PARAM_PEAK_METER, 16, mode, 0) == SCE_NGS2_ERROR_INVALID_PEAK_METER_MODE);
    }
    for (const std::uint32_t enable : {1u, 2u, 0xffffffffu}) {
        Require(ControlMasteringEffect(master, SCE_NGS2_MASTERING_VOICE_PARAM_LFE, 16, enable, 40) == SCE_NGS2_OK);
        Require(ControlMasteringEffect(master, SCE_NGS2_MASTERING_VOICE_PARAM_LIMITER, 24, enable, 0x3f800000) == SCE_NGS2_OK);
    }
    Require(ControlMasteringEffect(master, SCE_NGS2_MASTERING_VOICE_PARAM_LFE, 16, 0, 0xffffffffu) == SCE_NGS2_OK);
    bool threw = false;
    try { ControlMasteringEffect(master, SCE_NGS2_MASTERING_VOICE_PARAM_LFE, 16, 1, 0xffffffffu); }
    catch (const std::runtime_error&) { threw = true; }
    Require(threw);
    Require(ControlMasteringEffect(master, SCE_NGS2_MASTERING_VOICE_PARAM_LIMITER, 16, 1, 0x7fc00000) == SCE_NGS2_OK);
    Require(ControlMasteringEffect(master, SCE_NGS2_MASTERING_VOICE_PARAM_LIMITER, 16, 0, 0x3f800000) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    Require(RenderMasteringEffects(true) == RenderMasteringEffects(false));
}

static int APS5_VABI WriteMasteringImpulse(Ngs2UserFxProcessContext* context) {
    for (std::uint32_t channel = 0; channel < context->num_channels; channel++) context->channel_data[channel][0] = 1.0f;
    return SCE_NGS2_OK;
}

static void TestMasteringLfe() {
    constexpr auto lfe = SCE_NGS2_MASTERING_VOICE_PARAM_LFE;
    enum class Update { None, BypassGrain, Setup, ChangeCutoff };
    const auto render = [&](std::uint32_t channels, std::uint32_t rate, std::uint32_t cutoff, Update update = Update::None) {
        const auto firstBuffer = usedBuffers;
        const auto system = CreateSystem();
        Require(sceNgs2SystemSetSampleRate(system, rate) == SCE_NGS2_OK);
        const auto master = Mastering(system, channels);
        const auto source = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER));
        Control(source, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, channels, 0});
        Control(source, SCE_NGS2_SUBMIXER_VOICE_PARAM_USER_FX, Ngs2SubmixerVoiceUserFxParam{{}, WriteMasteringImpulse, 0, 0, 0});
        Patch(source, master);
        Event(source, SCE_NGS2_VOICE_EVENT_PLAY);
        Require(ControlMasteringEffect(master, lfe, 16, 1, cutoff) == SCE_NGS2_OK);

        std::vector<float> response(4096);
        std::vector<float> output(Grain * channels);
        const Ngs2RenderBufferInfo buffer{output.data(), output.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, channels};
        for (std::size_t start = 0; start < response.size(); start += Grain) {
            if (start == Grain) {
                Event(source, SCE_NGS2_VOICE_EVENT_STOP_IMM);
                if (update == Update::Setup) {
                    Control(master, SCE_NGS2_MASTERING_VOICE_PARAM_SETUP, Ngs2MasteringVoiceSetupParam{{}, channels, 0});
                    Event(master, SCE_NGS2_VOICE_EVENT_PLAY);
                } else {
                    if (update == Update::ChangeCutoff) cutoff = 120;
                    Require(ControlMasteringEffect(master, lfe, 24, update == Update::BypassGrain ? 0u : 2u, cutoff) == SCE_NGS2_OK);
                }
            }
            if (start == 2 * Grain) Require(ControlMasteringEffect(master, lfe, 16, 1, cutoff) == SCE_NGS2_OK);
            Require(sceNgs2SystemRender(system, &buffer, 1) == SCE_NGS2_OK);
            for (std::uint32_t i = 0; i < Grain; i++) {
                response[start + i] = output[i * channels + 3];
                for (std::uint32_t channel = 0; channel < channels; channel++) {
                    if (channel != 3) Require(output[i * channels + channel] == (start + i == 0 ? 1.0f : 0.0f));
                }
            }
        }
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
        ResetBuffers(firstBuffer);
        return response;
    };
    const auto checkImpulse = [](const auto& response, std::array<float, 4> first, std::size_t peakIndex, float peak, double sum) {
        for (std::size_t i = 0; i < first.size(); i++) Require(std::abs(response[i] - first[i]) < first[i] * 0.005f);
        Require(static_cast<std::size_t>(std::max_element(response.begin(), response.end()) - response.begin()) == peakIndex);
        Require(std::abs(response[peakIndex] - peak) < peak * 0.001f);
        Require(std::abs(std::accumulate(response.begin(), response.end(), 0.0) - sum) < 0.002);
    };
    const auto low = render(6, 48000, 80);
    const auto high = render(6, 48000, 81);
    checkImpulse(low, {6.10e-10f, 4.87e-9f, 1.94e-8f, 5.32e-8f}, 276, 0.00452897f, 0.988);
    checkImpulse(high, {3.07e-9f, 2.45e-8f, 9.75e-8f, 2.67e-7f}, 184, 0.00680154f, 0.989);
    Require(render(4, 48000, 0) == low);
    Require(render(8, 48000, 1000000000u) == high);
    const auto highRate = render(6, 88200, 120);
    Require(highRate != high && highRate == render(6, 96000, 120));
    for (const auto rate : {11025u, 12000u, 22050u, 24000u, 44100u, 88200u, 176400u, 192000u}) {
        const auto response = render(6, rate, 120);
        const auto peak = std::max_element(response.begin(), response.end()) - response.begin();
        Require(std::abs(peak - 184.0 * rate / 48000.0) < 3.0);
    }
    const auto switched = render(6, 48000, 80, Update::ChangeCutoff);
    Require(std::equal(switched.begin(), switched.begin() + Grain, low.begin()));
    Require(switched[Grain] > 0.0f && switched[2 * Grain] != low[2 * Grain]);
    const auto reset = render(6, 48000, 80, Update::Setup);
    Require(std::equal(low.begin(), low.begin() + Grain, reset.begin()));
    Require(std::all_of(reset.begin() + Grain, reset.end(), [](float value) { return value == 0.0f; }));
    const auto bypass = render(6, 48000, 80, Update::BypassGrain);
    Require(std::all_of(bypass.begin() + Grain, bypass.begin() + 2 * Grain, [](float value) { return value == 0.0f; }));
    Require(std::equal(bypass.begin() + 2 * Grain, bypass.end(), low.begin() + Grain));

    for (const auto channels : {1u, 2u, 3u}) {
        const auto system = CreateSystem();
        const auto master = Mastering(system, channels);
        Require(ControlMasteringEffect(master, lfe, 16, 1, 80) == SCE_NGS2_OK);
        std::vector<float> output(Grain * channels);
        const Ngs2RenderBufferInfo buffer{output.data(), output.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, channels};
        bool threw = false;
        try { sceNgs2SystemRender(system, &buffer, 1); } catch (const std::runtime_error&) { threw = true; }
        Require(threw);
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }
}

static void TestMasteringLimiter() {
    constexpr auto limiter = SCE_NGS2_MASTERING_VOICE_PARAM_LIMITER;
    constexpr float threshold = 0.25f;
    constexpr std::size_t numGrains = 4;
    constexpr std::size_t channels = 2;
    std::vector<std::int16_t> pcm(Grain * numGrains, 4096);
    std::fill_n(pcm.begin(), Grain, 24576);
    for (std::uint32_t i = 0; i < Grain; i++) {
        pcm[Grain + i] = static_cast<std::int16_t>(24576.0 * std::sin(i * std::numbers::pi / 16.0));
    }

    std::fill_n(pcm.begin() + 3 * Grain, Grain, 24576);

    const auto render = [&](float configuredThreshold, bool resetSetup = false) {
        const auto system = CreateSystem();
        const auto master = Mastering(system, channels);
        const auto source = Sampler(system, pcm, 0);
        const std::array levels{1.0f, 0.125f};
        Control(source, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, 0, levels.size(), levels.data()});
        Control(source, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
        Patch(source, master);
        Event(source, SCE_NGS2_VOICE_EVENT_PLAY);
        Require(ControlMasteringEffect(master, limiter, 16, 1, std::bit_cast<std::uint32_t>(configuredThreshold)) == SCE_NGS2_OK);

        std::vector<float> output(pcm.size() * channels);
        for (std::size_t grain = 0; grain < numGrains; grain++) {
            if (grain == 3) {
                if (resetSetup) {
                    Control(master, SCE_NGS2_MASTERING_VOICE_PARAM_SETUP, Ngs2MasteringVoiceSetupParam{{}, channels, 0});
                    Event(master, SCE_NGS2_VOICE_EVENT_PLAY);
                } else {
                    Require(ControlMasteringEffect(master, limiter, 16, 1, 0x7fc00000) == SCE_NGS2_OK);
                }
            }
            const Ngs2RenderBufferInfo info{output.data() + grain * Grain * channels, Grain * channels * sizeof(float),
                SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, channels};
            Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        }
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
        return output;
    };

    const auto dry = render(NAN);
    const auto wet = render(threshold);
    const auto afterSetup = render(threshold, true);
    const auto zero = render(0.0f);
    Require(zero != dry);
    Require(render(-1.0f) == zero);
    Require(render(-INFINITY) == zero);
    Require(render(2.0f) == render(1.0f));
    Require(render(INFINITY) == render(1.0f));
    double gain = 1.0;
    const std::size_t activeSamples = (numGrains - 1) * Grain;
    for (std::size_t start = 0; start < activeSamples; start += 32) {
        double peak = 0.0;
        for (std::size_t i = 0; i < 32 * channels; i++) {
            peak = std::max(peak, std::abs(static_cast<double>(dry[start * channels + i])));
        }
        const double target = peak > threshold ? threshold / peak : 1.0;
        const double timeSamples = target < gain ? 480.0 : 4800.0;
        const double initialGain = gain;
        for (std::size_t i = 0; i < 32; i++) {
            gain = target + (initialGain - target) * std::exp(-static_cast<double>(i + 1) / timeSamples);
            for (std::size_t channel = 0; channel < channels; channel++) {
                const auto index = (start + i) * channels + channel;
                Require(std::abs(wet[index] - dry[index] * gain) < 0.00003);
            }
        }
        if (std::abs(gain - target) <= 0.01) gain = target;
    }
    Require(std::equal(afterSetup.begin(), afterSetup.begin() + activeSamples * channels, wet.begin()));
    Require(std::equal(afterSetup.begin() + activeSamples * channels, afterSetup.end(), dry.begin() + activeSamples * channels));
    Require(std::equal(wet.begin() + activeSamples * channels, wet.end(), dry.begin() + activeSamples * channels));
}

static void TestMasteringGainClampedLikePs5() {
    std::deque<std::vector<std::int16_t>> waveforms;
    const auto chain = [&waveforms](std::uint32_t channels, std::uint32_t grains, uintptr_t& master) {
        const auto system = CreateSystem();
        master = Mastering(system, channels);
        const auto& pcm = waveforms.emplace_back(Grain * grains, 16384);
        const auto source = Sampler(system, pcm, 0);
        const std::vector<float> levels(channels, 1.0f);
        Control(source, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, 0, channels, levels.data()});
        Control(source, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
        Patch(source, master);
        Event(source, SCE_NGS2_VOICE_EVENT_PLAY);
        return system;
    };
    const auto render = [](uintptr_t system, std::uint32_t channels) {
        std::vector<float> out(Grain * channels, -1.0f);
        const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, channels};
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        return out;
    };
    const auto expect = [](const std::vector<float>& out, std::uint32_t channels, float fbwOut, float lfeOut, bool startup = false) {
        for (std::uint32_t i = 0; i < Grain; i++) {
            for (std::uint32_t channel = 0; channel < channels; channel++) {
                const float level = channel == 3 && channels >= 6 ? lfeOut : fbwOut;
                const float sample = out[i * channels + channel];
                Require(std::isnan(level) ? std::isnan(sample) : sample == (startup && i < 3 ? 0.0f : 0.5f) * level);
            }
        }
    };
    const auto gain = [&](std::uint32_t channels, float fbw, float lfe, float fbwOut, float lfeOut) {
        uintptr_t master = 0;
        const auto system = chain(channels, 1, master);
        Control(master, SCE_NGS2_MASTERING_VOICE_PARAM_GAIN, Ngs2MasteringVoiceGainParam{{}, fbw, lfe});
        expect(render(system, channels), channels, fbwOut, lfeOut, true);
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    };
    const float inf = INFINITY;
    for (const std::uint32_t channels : {6u, 8u}) {
        gain(channels, 32.0f, 1.0f, 32.0f, 1.0f);
        gain(channels, 33.0f, 1.0f, 32.0f, 1.0f);
        gain(channels, 64.0f, 1.0f, 32.0f, 1.0f);
        gain(channels, 1e30f, 1.0f, 32.0f, 1.0f);
        gain(channels, inf, 1.0f, 32.0f, 1.0f);
        gain(channels, -32.0f, 1.0f, -32.0f, 1.0f);
        gain(channels, -33.0f, 1.0f, -32.0f, 1.0f);
        gain(channels, -inf, 1.0f, -32.0f, 1.0f);
        gain(channels, NAN, 1.0f, NAN, 1.0f);
        gain(channels, 1.0f, 32.0f, 1.0f, 32.0f);
        gain(channels, 1.0f, 33.0f, 1.0f, 32.0f);
        gain(channels, 1.0f, 1e30f, 1.0f, 32.0f);
        gain(channels, 1.0f, inf, 1.0f, 32.0f);
        gain(channels, 1.0f, -33.0f, 1.0f, -32.0f);
        gain(channels, 1.0f, -inf, 1.0f, -32.0f);
        gain(channels, 1.0f, NAN, 1.0f, NAN);
    }
    gain(1, 0.5f, 2.0f, 0.5f, 0.5f);
    gain(1, inf, NAN, 32.0f, 32.0f);
    gain(2, -inf, 1e30f, -32.0f, -32.0f);
    gain(2, 2.0f, 0.5f, 2.0f, 2.0f);

    uintptr_t master = 0;
    const auto system = chain(6, 4, master);
    expect(render(system, 6), 6, 1.0f, 1.0f, true);
    Control(master, SCE_NGS2_MASTERING_VOICE_PARAM_GAIN, Ngs2MasteringVoiceGainParam{{}, 0.5f, 0.25f});
    expect(render(system, 6), 6, 0.5f, 0.25f);
    Event(master, SCE_NGS2_VOICE_EVENT_STOP_IMM);
    Event(master, SCE_NGS2_VOICE_EVENT_PLAY);
    expect(render(system, 6), 6, 0.5f, 0.25f);
    Control(master, SCE_NGS2_MASTERING_VOICE_PARAM_SETUP, Ngs2MasteringVoiceSetupParam{{}, 6, 0});
    Event(master, SCE_NGS2_VOICE_EVENT_PLAY);
    expect(render(system, 6), 6, 1.0f, 1.0f);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static uintptr_t RackVoice(uintptr_t rack, std::uint32_t index) {
    uintptr_t voice = 0;
    Require(sceNgs2RackGetVoiceHandle(rack, index, &voice) == SCE_NGS2_OK && voice != 0);
    return voice;
}

static void TestTwoVoiceGainOrder() {
    constexpr std::uint32_t grain = 128;
    const auto firstBuffer = usedBuffers;
    const auto system = CreateSystem();
    Require(sceNgs2SystemSetGrainSamples(system, grain) == SCE_NGS2_OK);
    const auto master = Mastering(system, 1);
    const auto rack = CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER);
    std::vector<std::int16_t> low(2 * grain, 2571);
    std::iota(low.begin() + grain, low.end(), 2572);
    const std::vector<std::int16_t> high(2 * grain, 12345);
    const auto play = [&](std::uint32_t index, const std::vector<std::int16_t>& pcm, float volume) {
        const auto voice = RackVoice(rack, index);
        Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
        const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 0, 0, 2 * grain, 0, 0};
        Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
        Control(voice, SCE_NGS2_VOICE_PARAM_PORT_VOLUME, Ngs2VoicePortVolumeParam{{}, 0, volume});
        Patch(voice, master);
        Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
        return voice;
    };
    const auto first = play(0, low, 0.7f);
    const auto second = play(1, high, 0.12f);
    const auto initial = RenderI16(system, grain);
    for (std::uint32_t i = 0; i < grain; ++i) Require(initial[i] == (i < 3 ? 0 : 3281));

    Control(first, SCE_NGS2_VOICE_PARAM_PORT_VOLUME, Ngs2VoicePortVolumeParam{{}, 0, 0.3f});
    Control(second, SCE_NGS2_VOICE_PARAM_PORT_VOLUME, Ngs2VoicePortVolumeParam{{}, 0, 0.61f});
    std::array<float, grain> out{};
    const Ngs2RenderBufferInfo info{out.data(), sizeof(out), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
    const auto a = EightLaneRamp(0.7f, 0.3f, grain);
    const auto b = EightLaneRamp(0.12f, 0.61f, grain);
    for (std::uint32_t i = 0; i < grain; ++i) {
        const auto frame = grain + i - 3;
        const float prior = std::fma(high[frame] / 32768.0f, b[i], 0.0f);
        Require(out[i] == std::fma(low[frame] / 32768.0f, a[i], prior));
    }
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    ResetBuffers(firstBuffer);
}

static uintptr_t MasteringRack(uintptr_t system, std::uint32_t voices) {
    Ngs2MasteringRackOption option{};
    option.rack_option.size = sizeof(option);
    option.rack_option.max_grain_samples = 512;
    option.rack_option.max_voices = voices;
    option.rack_option.max_input_delay_blocks = 1;
    option.rack_option.max_matrices = 1;
    option.rack_option.max_ports = 8;
    option.max_channels = 8;
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_MASTERING, &option.rack_option, &query) == SCE_NGS2_OK);
    const auto buffer = Buffer(query);
    uintptr_t rack = 0;
    Require(TestRackCreate(system, SCE_NGS2_RACK_ID_MASTERING, &option.rack_option, &buffer, &rack) == SCE_NGS2_OK && rack != 0);
    return rack;
}

static void StereoSource(uintptr_t voice, const std::vector<std::int16_t>& pcm, uintptr_t master) {
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 0, 0, static_cast<std::uint32_t>(pcm.size()), 0, 0};
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
    const float levels[2] = {1.0f, 0.5f};
    Control(voice, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, 0, 2, levels});
    Control(voice, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
    Patch(voice, master);
}

static void TestStereoIntoSurround() {
    const auto system = CreateSystem();
    const auto masteringRack = MasteringRack(system, 3);
    const auto samplerRack = CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER);
    uintptr_t masters[3];
    for (std::uint32_t i = 0; i < 3; i++) {
        masters[i] = RackVoice(masteringRack, i);
        Control(masters[i], SCE_NGS2_MASTERING_VOICE_PARAM_SETUP, Ngs2MasteringVoiceSetupParam{{}, 2, 0});
        Control(masters[i], SCE_NGS2_MASTERING_VOICE_PARAM_OUTPUT, Ngs2MasteringVoiceOutputParam{{}, i, 0});
        Event(masters[i], SCE_NGS2_VOICE_EVENT_PLAY);
    }
    const std::vector<std::int16_t> pcm(Grain, 16384);
    for (std::uint32_t i = 0; i < 2; i++) {
        const auto source = RackVoice(samplerRack, i);
        StereoSource(source, pcm, masters[i]);
        Event(source, SCE_NGS2_VOICE_EVENT_PLAY);
    }
    std::vector<float> outFive(Grain * 6, -1.0f);
    std::vector<float> outSeven(Grain * 8, -1.0f);
    std::vector<float> outQuad(Grain * 4, -1.0f);
    const Ngs2RenderBufferInfo info[3] = {
        {outFive.data(), outFive.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 6},
        {outSeven.data(), outSeven.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 8},
        {outQuad.data(), outQuad.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 4},
    };
    Require(sceNgs2SystemRender(system, info, Ps4Library ? 2 : 3) == SCE_NGS2_OK);
    for (std::uint32_t i = 0; i < Grain; i++) {
        Require(outFive[i * 6] == (i < 3 ? 0.0f : 0.5f) && outFive[i * 6 + 1] == (i < 3 ? 0.0f : 0.25f));
        for (std::uint32_t channel = 2; channel < 6; channel++) Require(outFive[i * 6 + channel] == 0.0f);
        Require(outSeven[i * 8] == (i < 3 ? 0.0f : 0.5f) && outSeven[i * 8 + 1] == (i < 3 ? 0.0f : 0.25f));
        for (std::uint32_t channel = 2; channel < 8; channel++) Require(outSeven[i * 8 + channel] == 0.0f);
    }

    if (Ps4Library) Require(sceNgs2SystemRender(system, info, 3) == static_cast<int>(0x804A0052));
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static bool AnsweredWithin(const std::atomic<bool>& answered, std::chrono::milliseconds limit = std::chrono::seconds(2)) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!answered && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return answered;
}

static void TestRackLockLeavesQueries() {
    const auto system = CreateSystem();
    const auto rack = CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER);
    const auto voice = Voice(rack);
    Require(sceNgs2RackLock(0x1234) == SCE_NGS2_ERROR_INVALID_RACK_HANDLE);
    Require(sceNgs2RackLock(rack) == SCE_NGS2_OK);
    Require(sceNgs2RackLock(rack) == SCE_NGS2_OK);
    std::atomic<bool> answered = false;
    std::thread query([&] {
        std::uint32_t flags = 0;
        Require(sceNgs2VoiceGetStateFlags(voice, &flags) == SCE_NGS2_OK);
        answered = true;
    });
    const bool answeredWhileLocked = AnsweredWithin(answered);
    std::atomic<bool> rendered = false;
    std::thread render([&] {
        RenderI16(system);
        rendered = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const bool renderedWhileLocked = rendered;
    Require(sceNgs2RackUnlock(rack) == SCE_NGS2_OK);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const bool renderedWhileLockedOnce = rendered;
    Require(sceNgs2RackUnlock(rack) == SCE_NGS2_OK);
    query.join();
    render.join();
    Require(answeredWhileLocked);
    Require(!renderedWhileLocked && !renderedWhileLockedOnce && rendered);
    Require(sceNgs2RackUnlock(rack) == SCE_NGS2_ERROR_INVALID_RACK_HANDLE);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

struct QueryInCallback {
    uintptr_t voice = 0;
    std::atomic<bool> answered = false;
    bool answeredInCallback = false;
    std::thread query;
};

static void APS5_VABI QueryFromAnotherThread(const Ngs2VoiceCallbackInfo* info) {
    auto& callback = *reinterpret_cast<QueryInCallback*>(info->callback_data);
    callback.query = std::thread([&callback] {
        std::uint32_t flags = 0;
        Require(sceNgs2VoiceGetStateFlags(callback.voice, &flags) == SCE_NGS2_OK);
        callback.answered = true;
    });
    callback.answeredInCallback = AnsweredWithin(callback.answered);
}

static void TestVoiceCallbackLeavesQueries() {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 1);
    const std::vector<std::int16_t> pcm(Grain / 2, 1000);
    const auto sampler = Sampler(system, pcm, 0);
    Patch(sampler, master);
    QueryInCallback callback;
    callback.voice = sampler;
    Control(sampler, SCE_NGS2_VOICE_PARAM_CALLBACK, Ngs2VoiceCallbackParam{{}, QueryFromAnotherThread, reinterpret_cast<std::uintptr_t>(&callback), SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END, 0});
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    RenderI16(system);
    Require(callback.query.joinable());
    callback.query.join();
    Require(callback.answered && callback.answeredInCallback);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

struct RackLockInCallback {
    uintptr_t rack = 0;
    std::atomic<bool> locked = false;
    std::atomic<bool> callbackReturned = false;
    std::atomic<bool> release = false;
    bool lockedDuringCallback = false;
    std::thread locker;
};

static void APS5_VABI LockFromAnotherThread(const Ngs2VoiceCallbackInfo* info) {
    auto& callback = *reinterpret_cast<RackLockInCallback*>(info->callback_data);
    callback.locker = std::thread([&callback] {
        Require(sceNgs2RackLock(callback.rack) == SCE_NGS2_OK);
        callback.lockedDuringCallback = !callback.callbackReturned;
        callback.locked = true;
        while (!callback.release) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        Require(sceNgs2RackUnlock(callback.rack) == SCE_NGS2_OK);
    });
    static_cast<void>(AnsweredWithin(callback.locked, std::chrono::milliseconds(200)));
    callback.callbackReturned = true;
}

static void TestRackLockWaitsForRender() {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 1);
    const std::vector<std::int16_t> pcm(Grain / 2, 1000);
    RackLockInCallback callback;
    const auto sampler = Sampler(system, pcm, 0, &callback.rack);
    Patch(sampler, master);
    Control(sampler, SCE_NGS2_VOICE_PARAM_CALLBACK, Ngs2VoiceCallbackParam{{}, LockFromAnotherThread, reinterpret_cast<std::uintptr_t>(&callback), SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END, 0});
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    RenderI16(system);
    const bool lockedAfterRender = AnsweredWithin(callback.locked);
    callback.release = true;
    Require(callback.locker.joinable());
    callback.locker.join();
    Require(lockedAfterRender && !callback.lockedDuringCallback);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

struct CrossSystemCallback {
    uintptr_t otherRack = 0;
    std::atomic<bool>* entered = nullptr;
    const std::atomic<bool>* awaited = nullptr;
};

static void APS5_VABI LockAnotherSystem(const Ngs2VoiceCallbackInfo* info) {
    auto& callback = *reinterpret_cast<CrossSystemCallback*>(info->callback_data);
    *callback.entered = true;
    static_cast<void>(AnsweredWithin(*callback.awaited, std::chrono::milliseconds(200)));
    Require(sceNgs2RackLock(callback.otherRack) == SCE_NGS2_OK);
    Require(sceNgs2RackUnlock(callback.otherRack) == SCE_NGS2_OK);
}

static uintptr_t CallbackSampler(uintptr_t system, CrossSystemCallback& callback, uintptr_t* rack) {
    static const std::vector<std::int16_t> pcm(Grain / 2, 1000);
    const auto sampler = Sampler(system, pcm, 0, rack);
    Patch(sampler, Mastering(system, 1));
    Control(sampler, SCE_NGS2_VOICE_PARAM_CALLBACK, Ngs2VoiceCallbackParam{{}, LockAnotherSystem, reinterpret_cast<std::uintptr_t>(&callback), SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END, 0});
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    return sampler;
}

static void TestCallbacksLockEachOthersSystem() {
    const auto first = CreateSystem();
    const auto second = CreateSystem();
    std::atomic<bool> firstEntered = false;
    std::atomic<bool> secondEntered = false;
    CrossSystemCallback firstCallback{0, &firstEntered, &secondEntered};
    CrossSystemCallback secondCallback{0, &secondEntered, &firstEntered};
    uintptr_t firstRack = 0;
    uintptr_t secondRack = 0;
    CallbackSampler(first, firstCallback, &firstRack);
    CallbackSampler(second, secondCallback, &secondRack);
    firstCallback.otherRack = secondRack;
    secondCallback.otherRack = firstRack;
    std::atomic<bool> firstRendered = false;
    std::atomic<bool> secondRendered = false;
    std::thread firstRender([&] {
        RenderI16(first);
        firstRendered = true;
    });
    std::thread secondRender([&] {
        RenderI16(second);
        secondRendered = true;
    });
    Require(AnsweredWithin(firstRendered) && AnsweredWithin(secondRendered));
    firstRender.join();
    secondRender.join();
    Require(firstEntered && secondEntered);
    Require(sceNgs2SystemDestroy(first, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(second, nullptr) == SCE_NGS2_OK);
}

static void TestRackLocksAcrossSystemsAndRender() {
    const auto first = CreateSystem();
    const auto second = CreateSystem();
    const auto heldRack = CreateRack(second, SCE_NGS2_RACK_ID_SAMPLER);
    std::atomic<bool> entered = false;
    const std::atomic<bool> never = false;
    CrossSystemCallback callback{heldRack, &entered, &never};
    uintptr_t renderedRack = 0;
    CallbackSampler(first, callback, &renderedRack);
    std::atomic<bool> holding = false;
    std::atomic<bool> released = false;
    std::thread locker([&] {
        Require(sceNgs2RackLock(heldRack) == SCE_NGS2_OK);
        holding = true;
        static_cast<void>(AnsweredWithin(entered, std::chrono::milliseconds(200)));
        Require(sceNgs2RackLock(renderedRack) == SCE_NGS2_OK);
        Require(sceNgs2RackUnlock(renderedRack) == SCE_NGS2_OK);
        Require(sceNgs2RackUnlock(heldRack) == SCE_NGS2_OK);
        released = true;
    });
    Require(AnsweredWithin(holding));
    std::atomic<bool> rendered = false;
    std::thread render([&] {
        RenderI16(first);
        rendered = true;
    });
    Require(AnsweredWithin(released) && AnsweredWithin(rendered));
    locker.join();
    render.join();
    Require(entered);
    Require(sceNgs2SystemDestroy(first, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(second, nullptr) == SCE_NGS2_OK);
}

static void TestRackDestroyWaitsForLock() {
    const auto system = CreateSystem();
    const auto rack = CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER);
    Require(sceNgs2RackLock(rack) == SCE_NGS2_OK);
    std::atomic<bool> destroyed = false;
    std::thread destroyer([&] {
        Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
        destroyed = true;
    });
    const bool destroyedWhileLocked = AnsweredWithin(destroyed, std::chrono::milliseconds(200));
    Require(!destroyedWhileLocked && sceNgs2RackUnlock(rack) == SCE_NGS2_OK);
    Require(AnsweredWithin(destroyed));
    destroyer.join();
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

struct DestroyInCallback {
    uintptr_t handle = 0;
    bool system = false;
};

static void APS5_VABI DestroyFromCallback(const Ngs2VoiceCallbackInfo* info) {
    const auto& destroy = *reinterpret_cast<const DestroyInCallback*>(info->callback_data);
    static_cast<void>(destroy.system ? sceNgs2SystemDestroy(destroy.handle, nullptr) : sceNgs2RackDestroy(destroy.handle, nullptr));
}

static void APS5_VABI RenderFromCallback(const Ngs2VoiceCallbackInfo* info) {
    static_cast<void>(RenderI16(info->callback_data));
}

struct CreateInCallback {
    uintptr_t system = 0;
    std::uint32_t calls = 0;
};

static void APS5_VABI CreateRacksFromCallback(const Ngs2VoiceCallbackInfo* info) {
    auto& create = *reinterpret_cast<CreateInCallback*>(info->callback_data);
    ++create.calls;
    for (int i = 0; i < 16; ++i) CreateRack(create.system, SCE_NGS2_RACK_ID_SAMPLER);
}

static void APS5_VABI CountCallback(const Ngs2VoiceCallbackInfo* info) {
    ++*reinterpret_cast<std::uint32_t*>(info->callback_data);
}

static void TestRackCreateDuringVoiceCallback() {
    const auto system = CreateSystem();
    const std::vector<std::int16_t> pcm(Grain / 2, 1000);
    CreateInCallback create{system};
    std::array<std::uint32_t, 2> calls{};
    const auto first = Sampler(system, pcm, 0);
    const auto mastering = Mastering(system, 1);
    const std::array<uintptr_t, 2> later{Sampler(system, pcm, 0), Sampler(system, pcm, 0)};
    Patch(first, mastering);
    Control(first, SCE_NGS2_VOICE_PARAM_CALLBACK, Ngs2VoiceCallbackParam{{}, CreateRacksFromCallback, reinterpret_cast<std::uintptr_t>(&create), SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END, 0});
    Event(first, SCE_NGS2_VOICE_EVENT_PLAY);
    for (std::size_t i = 0; i < later.size(); ++i) {
        Patch(later[i], mastering);
        Control(later[i], SCE_NGS2_VOICE_PARAM_CALLBACK, Ngs2VoiceCallbackParam{{}, CountCallback, reinterpret_cast<std::uintptr_t>(&calls[i]), SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END, 0});
        Event(later[i], SCE_NGS2_VOICE_EVENT_PLAY);
    }
    RenderI16(system);
    Require(create.calls == 1);
    Require(calls[0] == 1 && calls[1] == 1);
    RenderI16(system);
    Require(create.calls == 1 && calls[0] == 1 && calls[1] == 1);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestDestroyDuringOwnRenderThrows() {
    for (const bool destroySystem : {false, true}) {
        const auto system = CreateSystem();
        uintptr_t rack = 0;
        const std::vector<std::int16_t> pcm(Grain / 2, 1000);
        const auto sampler = Sampler(system, pcm, 0, &rack);
        Patch(sampler, Mastering(system, 1));
        const DestroyInCallback destroy{destroySystem ? system : rack, destroySystem};
        Control(sampler, SCE_NGS2_VOICE_PARAM_CALLBACK, Ngs2VoiceCallbackParam{{}, DestroyFromCallback, reinterpret_cast<std::uintptr_t>(&destroy), SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END, 0});
        Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
        bool refused = false;
        try {
            RenderI16(system);
        } catch (const std::runtime_error& error) {
            refused = std::string(error.what()).find("is not implemented") != std::string::npos;
        }
        Require(refused);
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }
    for (const bool destroySystem : {false, true}) {
        const auto outer = CreateSystem();
        const auto inner = CreateSystem();
        uintptr_t outerRack = 0;
        const std::vector<std::int16_t> pcm(Grain / 2, 1000);
        const auto outerSampler = Sampler(outer, pcm, 0, &outerRack);
        Patch(outerSampler, Mastering(outer, 1));
        const auto innerSampler = Sampler(inner, pcm, 0);
        Patch(innerSampler, Mastering(inner, 1));
        const DestroyInCallback destroy{destroySystem ? outer : outerRack, destroySystem};
        Control(outerSampler, SCE_NGS2_VOICE_PARAM_CALLBACK, Ngs2VoiceCallbackParam{{}, RenderFromCallback, inner, SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END, 0});
        Control(innerSampler, SCE_NGS2_VOICE_PARAM_CALLBACK, Ngs2VoiceCallbackParam{{}, DestroyFromCallback, reinterpret_cast<std::uintptr_t>(&destroy), SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END, 0});
        Event(outerSampler, SCE_NGS2_VOICE_EVENT_PLAY);
        Event(innerSampler, SCE_NGS2_VOICE_EVENT_PLAY);
        bool refused = false;
        try {
            RenderI16(outer);
        } catch (const std::runtime_error& error) {
            refused = std::string(error.what()).find("is not implemented") != std::string::npos;
        }
        Require(refused);
        Require(sceNgs2SystemDestroy(inner, nullptr) == SCE_NGS2_OK);
        Require(sceNgs2SystemDestroy(outer, nullptr) == SCE_NGS2_OK);
    }
}

static void TestLock() {
    const auto system = CreateSystem();
    const auto voice = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER));
    Require(sceNgs2SystemLock(0x1234) == SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE);
    Require(sceNgs2SystemUnlock(0x1234) == SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE);
    Require(sceNgs2SystemUnlock(system) == SCE_NGS2_OK);

    Ngs2SystemInfo info{};
    Require(sceNgs2SystemLock(system) == SCE_NGS2_OK);
    Require(sceNgs2SystemLock(system) == SCE_NGS2_OK);
    std::atomic<bool> otherDone = false;
    std::thread other([&] {
        Ngs2SystemInfo otherInfo{};
        std::uint32_t flags = 0;
        Require(sceNgs2SystemGetInfo(system, &otherInfo, sizeof(otherInfo)) == SCE_NGS2_OK);
        Require(sceNgs2VoiceGetStateFlags(voice, &flags) == SCE_NGS2_OK);
        std::vector<std::int16_t> out(Grain * 2, -1);
        const Ngs2RenderBufferInfo buffer{out.data(), out.size() * sizeof(std::int16_t), SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1};
        Require(sceNgs2SystemRender(system, &buffer, 1) == SCE_NGS2_OK);
        Require(std::all_of(out.begin(), out.begin() + Grain, [](std::int16_t sample) { return sample == 0; }));
        Require(std::all_of(out.begin() + Grain, out.end(), [](std::int16_t sample) { return sample == -1; }));
        Require(sceNgs2SystemGetInfo(system, &otherInfo, sizeof(otherInfo)) == SCE_NGS2_OK && otherInfo.render_count == 0);
        otherDone = true;
    });
    for (int i = 0; i < 200 && !otherDone; i++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    Require(otherDone);
    other.join();
    RenderI16(system);
    Require(sceNgs2SystemGetInfo(system, &info, sizeof(info)) == SCE_NGS2_OK && info.render_count == 1);

    std::atomic<bool> done = false;
    std::thread blocked([&] {
        Require(sceNgs2SystemLock(system) == SCE_NGS2_OK);
        done = true;
        RenderI16(system);
        Require(sceNgs2SystemUnlock(system) == SCE_NGS2_OK);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    Require(!done);
    Require(sceNgs2SystemUnlock(system) == SCE_NGS2_OK);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    Require(!done);
    Require(sceNgs2SystemUnlock(system) == SCE_NGS2_OK);
    blocked.join();
    Require(done);
    Require(sceNgs2SystemGetInfo(system, &info, sizeof(info)) == SCE_NGS2_OK && info.render_count == 2);

    Require(sceNgs2SystemLock(system) == SCE_NGS2_OK);
    std::thread unlocker([&] { Require(sceNgs2SystemUnlock(system) == SCE_NGS2_OK); });
    unlocker.join();
    std::thread renderer([&] { RenderI16(system); });
    renderer.join();
    Require(sceNgs2SystemGetInfo(system, &info, sizeof(info)) == SCE_NGS2_OK && info.render_count == 3);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

struct I16Sweep {
    std::vector<std::pair<float, std::int16_t>> cases;
    std::uint32_t offset = 0;
};

static int APS5_VABI WriteSweep(Ngs2UserFxProcessContext* context) {
    auto& sweep = *reinterpret_cast<I16Sweep*>(context->user_data0);
    for (std::uint32_t channel = 0; channel < context->num_channels; ++channel) {
        for (std::uint32_t i = 0; i < context->num_grain_samples; ++i) context->channel_data[channel][i] = sweep.cases[(sweep.offset + i + channel) % sweep.cases.size()].first;
    }
    sweep.offset += context->num_grain_samples;
    return SCE_NGS2_OK;
}

static void TestI16RenderConversionLikePs5() {
    const float inf = INFINITY;
    const std::vector<std::pair<float, std::int16_t>> cases{
        {0.0f, 0}, {-0.0f, 0}, {std::bit_cast<float>(0x000116c2u), 0}, {std::bit_cast<float>(0x800116c2u), 0},
        {0.25f / 32768.0f, 0}, {0.5f / 32768.0f, 0}, {0.75f / 32768.0f, 0}, {-0.75f / 32768.0f, 0},
        {std::bit_cast<float>(0x38000100u), 1}, {std::bit_cast<float>(0xb8000100u), -1}, {1.5f / 32768.0f, 1}, {2.5f / 32768.0f, 2},
        {std::bit_cast<float>(0x38c00180u), 3}, {3.5f / 32768.0f, 3}, {-3.5f / 32768.0f, -3},
        {0.1f, 3276}, {-0.1f, -3276}, {0.25f, 8191}, {1.0f / 3.0f, 10922}, {std::bit_cast<float>(0x3efc01f8u), 16128},
        {0.5f, 16383}, {-0.5f, -16383}, {0.75f, 24575}, {-0.75f, -24575}, {std::bit_cast<float>(0x3f7fbfffu), 32735},
        {32766.5f / 32768.0f, 32765}, {32767.0f / 32768.0f, 32766}, {32767.5f / 32768.0f, 32766}, {-32767.5f / 32768.0f, -32766},
        {1.0f, 32767}, {1.25f, 32767}, {2.0f, 32767}, {1e10f, 32767}, {3e38f, 32767}, {inf, 32767},
        {-1.0f, -32767}, {-1.25f, -32767}, {-3e38f, -32767}, {-inf, -32767},
        {std::bit_cast<float>(0x7fc00000u), 0}, {std::bit_cast<float>(0xffc00000u), 0}, {std::bit_cast<float>(0x7f800001u), 0}, {std::bit_cast<float>(0x7fffffffu), 0},
    };
    for (const std::uint32_t channels : {1u, 2u, 6u, 8u}) {
        const auto system = CreateSystem();
        const auto master = Mastering(system, channels);
        const auto voice = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER));
        Control(voice, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, channels, 0});
        I16Sweep sweep{cases};
        Control(voice, SCE_NGS2_SUBMIXER_VOICE_PARAM_USER_FX, Ngs2SubmixerVoiceUserFxParam{{}, WriteSweep, reinterpret_cast<std::uintptr_t>(&sweep), 0, 0});
        Patch(voice, master);
        Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
        for (std::uint32_t first = 0; first < cases.size(); first += Grain) {
            std::vector<std::int16_t> out(Grain * channels, 0x5a5a);
            const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(std::int16_t), SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, channels};
            Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
            for (std::uint32_t i = 0; i < Grain; ++i) {
                for (std::uint32_t channel = 0; channel < channels; ++channel) Require(out[i * channels + channel] == cases[(first + i + channel) % cases.size()].second);
            }
        }
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }
}

static constexpr float HalfPower = std::numbers::sqrt2_v<float> / 2.0f;
static constexpr float Ps4LfeSkipped = 0.0f;

static std::vector<float> MixFrame(std::uint32_t sourceChannels, std::uint32_t sourceChannel, std::uint32_t destChannels) {
    const auto firstBuffer = usedBuffers;
    const auto system = CreateSystem();
    const auto master = Mastering(system, destChannels);
    const auto voice = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER));
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, sourceChannels, 48000, 0, 0, 0}});
    std::vector<std::int16_t> frames(Grain * sourceChannels, 0);
    for (std::uint32_t i = 0; i < Grain; i++) frames[i * sourceChannels + sourceChannel] = 16384;
    const Ngs2WaveformBlock block{0, frames.size() * sizeof(std::int16_t), 0, 0, Grain, 0, 0};
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, frames.data(), 0, 1, &block});
    Patch(voice, master);
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
    std::vector<float> out(Grain * destChannels, -1.0f);
    const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, destChannels};
    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    ResetBuffers(firstBuffer);
    std::vector<float> frame(out.begin() + 3 * destChannels, out.begin() + 4 * destChannels);
    if (Ps4Library && (destChannels == 6 || destChannels == 8)) frame[3] = 0.0f;
    return frame;
}

static uintptr_t CustomMastering(uintptr_t system, std::uint32_t channels) {
    Ngs2CustomMasteringRackOption option{};
    auto& common = option.custom_rack_option.rack_option;
    common.size = sizeof(option);
    common.max_grain_samples = 512;
    common.max_voices = 1;
    common.max_matrices = 0;
    common.max_ports = 0;
    option.custom_rack_option.num_buffers = 1;
    option.custom_rack_option.num_modules = 0;
    option.custom_rack_option.state_size = SCE_NGS2_CUSTOM_MASTERING_MIN_STATE_SIZE;
    option.max_channels = 8;
    option.max_inputs = 1;
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_MASTERING, &common, &query) == SCE_NGS2_OK);
    const auto info = Buffer(query);
    uintptr_t rack = 0;
    Require(TestRackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_MASTERING, &common, &info, &rack) == SCE_NGS2_OK);
    const auto voice = Voice(rack);
    Control(voice, SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_SETUP, Ngs2MasteringVoiceSetupParam{{}, channels, 0});
#ifdef APS5_NGS2_PS4_LIBRARY
    Control(voice, SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_OUTPUT, Ngs2MasteringVoiceOutputParam{{}, 0, 0});
#endif
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
    return voice;
}

static std::vector<float> MasterFrame(std::uint32_t channels, std::uint32_t channel, std::uint32_t outputChannels, float fbw,
                                      const std::vector<std::int16_t>* amplitudes = nullptr, bool custom = false, float lfe = 1.0f) {
    const auto firstBuffer = usedBuffers;
    const auto system = CreateSystem();
    const auto master = custom ? CustomMastering(system, channels) : Mastering(system, channels);
    if (!custom) Control(master, SCE_NGS2_MASTERING_VOICE_PARAM_GAIN, Ngs2MasteringVoiceGainParam{{}, fbw, lfe});
    const auto voice = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER));
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, channels, 48000, 0, 0, 0}});
    std::vector<std::int16_t> frames(Grain * channels, 0);
    for (std::uint32_t i = 0; i < Grain; i++) {
        if (amplitudes == nullptr) frames[i * channels + channel] = 16384;
        else for (std::uint32_t k = 0; k < channels; k++) frames[i * channels + k] = (*amplitudes)[k];
    }
    const Ngs2WaveformBlock block{0, frames.size() * sizeof(std::int16_t), 0, 0, Grain, 0, 0};
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, frames.data(), 0, 1, &block});
    std::vector<float> identity(channels * channels, 0.0f);
    for (std::uint32_t i = 0; i < channels; i++) identity[i * channels + i] = 1.0f;
    Control(voice, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, 0, channels * channels, identity.data()});
    Control(voice, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
    Patch(voice, master);
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
    std::vector<float> out(Grain * outputChannels, -1.0f);
    const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, outputChannels};
    bool threw = false;
    try {
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    ResetBuffers(firstBuffer);
    for (std::uint32_t i = 4; !threw && i < Grain; i++) Require(std::equal(out.begin() + 3 * outputChannels, out.begin() + 4 * outputChannels, out.begin() + i * outputChannels));
    return threw ? std::vector<float>{} : std::vector<float>(out.begin() + 3 * outputChannels, out.begin() + 4 * outputChannels);
}

struct PortVolumeFx {
    uintptr_t sampler = 0;
    std::vector<std::pair<float, float>> cases;
    bool command = false;
    std::uint32_t calls = 0;
};

static int APS5_VABI SetPortVolumes(Ngs2UserFxProcessContext* context) {
    auto& fx = *reinterpret_cast<PortVolumeFx*>(context->user_data0);
    if (fx.calls++ != 0) return SCE_NGS2_OK;
    for (const auto& [sent, stored] : fx.cases) {
        if (fx.command) {
            const auto set = PortVolumeCommand(0, sent);
            Require(sceNgs2VoiceRunCommands(fx.sampler, &set, 1) == SCE_NGS2_OK);
        } else {
            Control(fx.sampler, SCE_NGS2_VOICE_PARAM_PORT_VOLUME, Ngs2VoicePortVolumeParam{{}, 0, sent});
        }
        Require(SameBits(PortVolume(fx.sampler, 0), stored));
    }
    return SCE_NGS2_OK;
}

static void TestPortVolumeRangeLikePs4() {
    const std::vector<std::int16_t> pcm(Grain, 4096);
    const float inf = INFINITY;
    const float nan = std::bit_cast<float>(0x7fc00000u);
    const float negativeNan = std::bit_cast<float>(0xffc00000u);
    const float tiny = std::bit_cast<float>(0x000116c2u);
    const float negativeTiny = std::bit_cast<float>(0x800116c2u);
    const float aboveFour = 4.000001f;
    const float belowFour = 3.999999f;
    const auto check = [&](bool command, float sent, float stored, float gain) {
        const auto system = CreateSystem();
        const auto sampler = Sampler(system, pcm, 0);
        Patch(sampler, Mastering(system, 1));
        if (command) {
            const auto set = PortVolumeCommand(0, sent);
            Require(sceNgs2VoiceRunCommands(sampler, &set, 1) == SCE_NGS2_OK);
        } else {
            Control(sampler, SCE_NGS2_VOICE_PARAM_PORT_VOLUME, Ngs2VoicePortVolumeParam{{}, 0, sent});
        }
        Require(SameBits(PortVolume(sampler, 0), stored));
        Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
        std::vector<float> out(Grain, -1.0f);
        const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        for (std::size_t i = 0; i < out.size(); ++i) Require(std::isnan(gain) ? std::isnan(out[i]) : out[i] == (i < 3 ? 0.0f : 0.125f * gain));
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    };
    const std::vector<std::pair<float, float>> cases{
        {0.0f, 0.0f}, {-0.0f, -0.0f}, {0.5f, 0.5f}, {1.0f, 1.0f}, {2.5f, 2.5f}, {belowFour, belowFour}, {4.0f, 4.0f},
        {aboveFour, 4.0f}, {4.01f, 4.0f}, {5.0f, 4.0f}, {8.0f, 4.0f}, {32.0f, 4.0f}, {33.0f, 4.0f}, {1e30f, 4.0f}, {inf, 4.0f},
        {-0.5f, -0.5f}, {-1.0f, -1.0f}, {-3.9f, -3.9f}, {-belowFour, -belowFour}, {-4.0f, -4.0f},
        {-aboveFour, -4.0f}, {-5.0f, -4.0f}, {-16.0f, -4.0f}, {-1e30f, -4.0f}, {-inf, -4.0f},
        {nan, nan}, {negativeNan, negativeNan}};
    for (const bool command : {false, true}) {
        for (const auto& [sent, stored] : cases) check(command, sent, stored, stored);
        check(command, tiny, tiny, 0.0f);
        check(command, negativeTiny, negativeTiny, 0.0f);
    }

    for (const bool command : {false, true}) {
        const auto system = CreateSystem();
        const auto master = Mastering(system, 1);
        const auto fxVoice = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER));
        Control(fxVoice, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, 1, 0});
        const auto sampler = Sampler(system, pcm, 100);
        PortVolumeFx fx{sampler, {{5.0f, 4.0f}, {-5.0f, -4.0f}, {aboveFour, 4.0f}, {33.0f, 4.0f}, {-0.5f, -0.5f}, {-16.0f, -4.0f}}, command};
        Control(fxVoice, SCE_NGS2_SUBMIXER_VOICE_PARAM_USER_FX, Ngs2SubmixerVoiceUserFxParam{{}, SetPortVolumes, reinterpret_cast<std::uintptr_t>(&fx), 0, 0});
        Patch(fxVoice, master);
        Patch(sampler, fxVoice);
        Event(fxVoice, SCE_NGS2_VOICE_EVENT_PLAY);
        Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
        std::vector<float> out(Grain, -1.0f);
        const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        Require(fx.calls == 1 && SameBits(PortVolume(sampler, 0), -4.0f));
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        Require(fx.calls == 3 && SameBits(PortVolume(sampler, 0), -4.0f));
        for (std::size_t i = 0; i < out.size(); ++i) Require(out[i] == 0.125f * -4.0f);
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }

    for (const auto& [sent, stored] : std::vector<std::pair<float, float>>{
             {1.5f, 1.5f}, {belowFour, belowFour}, {4.0f, 4.0f}, {aboveFour, 4.0f}, {5.0f, 4.0f}, {32.0f, 4.0f}, {1e30f, 4.0f}, {inf, 4.0f},
             {-1.0f, -1.0f}, {-belowFour, -belowFour}, {-4.0f, -4.0f}, {-aboveFour, -4.0f}, {-5.0f, -4.0f}, {-16.0f, -4.0f}, {-inf, -4.0f}, {nan, nan}, {-0.0f, -0.0f}}) {
        const auto system = CreateSystem();
        const auto master = Mastering(system, 1);
        const auto submixer = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER));
        Control(submixer, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, 1, 0});
        Patch(submixer, master);
        Event(submixer, SCE_NGS2_VOICE_EVENT_PLAY);
        const auto sampler = Sampler(system, pcm, 100);
        Patch(sampler, submixer);
        Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
        Control(submixer, SCE_NGS2_VOICE_PARAM_PORT_VOLUME, Ngs2VoicePortVolumeParam{{}, 0, sent});
        Require(SameBits(PortVolume(submixer, 0), stored));
        std::vector<float> out(Grain, -1.0f);
        const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
        for (int render = 0; render < 3; ++render) Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        for (std::size_t i = 0; i < out.size(); ++i) Require(std::isnan(stored) ? std::isnan(out[i]) : out[i] == 0.125f * stored);
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }
}

static void TestDefaultChannelMap() {
    const float half = 0.5f * HalfPower;
    const float quarter = 0.5f * (std::numbers::sqrt2_v<float> / 4.0f);
    Require(MixFrame(1, 0, 1) == std::vector<float>{0.5f});
    Require(MixFrame(1, 0, 2) == (std::vector<float>{half, half}));
    Require(MixFrame(1, 0, 6) == (std::vector<float>{0, 0, 0.5f, 0, 0, 0}));
    Require(MixFrame(1, 0, 8) == (std::vector<float>{0, 0, 0.5f, 0, 0, 0, 0, 0}));
    Require(MixFrame(2, 0, 1) == std::vector<float>{half} && MixFrame(2, 1, 1) == std::vector<float>{half});
    Require(MixFrame(2, 1, 2) == (std::vector<float>{0, 0.5f}));
    Require(MixFrame(2, 1, 6) == (std::vector<float>{0, 0.5f, 0, 0, 0, 0}));
    Require(MixFrame(3, 2, 2) == (Ps4Library ? std::vector<float>{0, 0} : std::vector<float>{half, half}));
    Require(MixFrame(3, 2, 6) == (Ps4Library ? std::vector<float>{0, 0, 0, Ps4LfeSkipped, 0, 0} : std::vector<float>{0, 0, 0.5f, 0, 0, 0}));
    Require(MixFrame(4, 2, 1) == std::vector<float>{0.25f});
    Require(MixFrame(4, 2, 2) == (std::vector<float>{half, 0}));
    Require(MixFrame(4, 3, 6) == (std::vector<float>{0, 0, 0, 0, 0, 0.5f}));
    Require(MixFrame(5, 2, 2) == (std::vector<float>{half, half}));
    Require(MixFrame(5, 3, 1) == std::vector<float>{0.25f});
    Require(MixFrame(5, 3, 2) == (Ps4Library ? std::vector<float>{0, 0} : std::vector<float>{half, 0}));
    Require(MixFrame(6, 3, 1) == std::vector<float>{0});
    Require(MixFrame(6, 4, 2) == (std::vector<float>{Ps4Library ? 0.25f : half, 0}));
    Require(MixFrame(6, 5, 8) == (std::vector<float>{0, 0, 0, 0, 0, 0.5f, 0, 0}));
    Require(MixFrame(7, 6, 1) == std::vector<float>{quarter});
    Require(MixFrame(7, 6, 2) == (Ps4Library ? std::vector<float>{quarter, quarter} : std::vector<float>{0.25f, 0.25f}));
    Require(MixFrame(7, 6, 6) == (std::vector<float>{0, 0, 0, 0, half, half}));
    Require(MixFrame(7, 6, 8) == (std::vector<float>{0, 0, 0, 0, 0, 0, half, half}));
    Require(MixFrame(8, 6, 2) == (std::vector<float>{Ps4Library ? 0.25f : half, 0}));
    Require(MixFrame(8, 7, 6) == (std::vector<float>{0, 0, 0, 0, 0, 0.5f}));
    Require(MixFrame(8, 7, 8) == (std::vector<float>{0, 0, 0, 0, 0, 0, 0, 0.5f}));
    if (Ps4Library) return;

    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    const auto submixer = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER));
    Control(submixer, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, 4, 0});
    Patch(submixer, master);
    Event(submixer, SCE_NGS2_VOICE_EVENT_PLAY);
    const std::vector<std::int16_t> pcm(Grain, 16384);
    const auto sampler = Sampler(system, pcm, 0);
    Patch(sampler, submixer);
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    std::vector<float> out(Grain * 2, -1.0f);
    const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 2};
    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == (i < 3 ? 0.0f : half) && out[i * 2 + 1] == (i < 3 ? 0.0f : half));
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static std::vector<float> PortMapGains(std::uint32_t sourceChannels, std::uint32_t destChannels) {
    const auto firstBuffer = usedBuffers;
    const auto system = CreateSystem();
    const auto master = Mastering(system, 8);
    const auto submixer = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER));
    Control(submixer, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, destChannels, 0});
    std::vector<float> identity(8 * destChannels, 0.0f);
    for (std::uint32_t channel = 0; channel < destChannels; channel++) identity[channel * destChannels + channel] = 1.0f;
    Control(submixer, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, 0, static_cast<std::uint32_t>(identity.size()), identity.data()});
    Control(submixer, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
    Patch(submixer, master);
    Event(submixer, SCE_NGS2_VOICE_EVENT_PLAY);
    const auto sampler = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER));
    Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, sourceChannels, 48000, 0, 0, 0}});
    static std::vector<std::int16_t> frames;
    frames.assign(2 * Grain * sourceChannels, 0);
    for (std::uint32_t channel = 0; channel < sourceChannels; channel++) frames[channel * sourceChannels + channel] = 16384;
    const Ngs2WaveformBlock block{0, frames.size() * sizeof(std::int16_t), 0, 0, 2 * Grain, 0, 0};
    Control(sampler, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, frames.data(), 0, 1, &block});
    Patch(sampler, submixer);
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    std::vector<float> out(2 * Grain * 8, -1.0f);
    for (std::uint32_t grain = 0; grain < 2; grain++) {
        const Ngs2RenderBufferInfo info{out.data() + grain * Grain * 8, Grain * 8 * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 8};
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
    }
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    ResetBuffers(firstBuffer);
    for (std::uint32_t frame = 0; frame < 2 * Grain; frame++) {
        if (frame >= 3 && frame < sourceChannels + 3) continue;
        for (std::uint32_t channel = 0; channel < 8; channel++) Require(out[frame * 8 + channel] == 0.0f);
    }
    std::vector<float> gains(8 * sourceChannels);
    for (std::uint32_t dest = 0; dest < 8; dest++) {
        for (std::uint32_t source = 0; source < sourceChannels; source++) gains[dest * sourceChannels + source] = out[(source + 3) * 8 + dest] * 2.0f;
    }
    return gains;
}

struct MeasuredPortMap {
    std::uint32_t sourceChannels;
    std::vector<std::uint32_t> destChannels;
    const char* rows;
};

static std::vector<float> MeasuredGains(std::uint32_t sourceChannels, const char* rows) {
    std::vector<float> gains(8 * sourceChannels, 0.0f);
    for (const char* text = rows; *text != '\0';) {
        const std::uint32_t dest = static_cast<std::uint32_t>(text[0] - '0');
        const std::uint32_t source = static_cast<std::uint32_t>(text[2] - '0');
        Require(text[1] == '<' && dest < 8 && source < sourceChannels);
        text += 3;
        float gain = 1.0f;
        if (*text == '*') {
            gain = text[1] == 'h' ? 0.707106769f : text[1] == 'q' ? 0.353553385f : 0.5f;
            text += 2;
        }
        gains[dest * sourceChannels + source] = gain;
        while (*text == ' ') text++;
    }
    return gains;
}

static void TestOddCountMasteringStage() {
    const float half = 0.5f * HalfPower;
    const auto stage = [&](std::uint32_t channels, std::uint32_t channel) {
        const auto firstBuffer = usedBuffers;
        const auto system = CreateSystem();
        const auto master = Mastering(system, channels);
        const auto voice = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER));
        Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, channels, 48000, 0, 0, 0}});
        std::vector<std::int16_t> frames(Grain * channels, 0);
        for (std::uint32_t i = 0; i < Grain; i++) frames[i * channels + channel] = 16384;
        const Ngs2WaveformBlock block{0, frames.size() * sizeof(std::int16_t), 0, 0, Grain, 0, 0};
        Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, frames.data(), 0, 1, &block});
        std::vector<float> identity(channels * channels, 0.0f);
        for (std::uint32_t i = 0; i < channels; i++) identity[i * channels + i] = 1.0f;
        Control(voice, SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS, Ngs2VoiceMatrixLevelsParam{{}, 0, channels * channels, identity.data()});
        Control(voice, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
        Patch(voice, master);
        Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
        std::vector<float> out(Grain * channels, -1.0f);
        const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, channels};
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
        ResetBuffers(firstBuffer);
        return std::vector<float>(out.begin() + 3 * channels, out.begin() + 4 * channels);
    };
    const auto unit = [](std::uint32_t channels, std::uint32_t channel) {
        std::vector<float> row(channels, 0.0f);
        row[channel] = 0.5f;
        return row;
    };
    for (std::uint32_t channel = 0; channel < 4; channel++) Require(stage(4, channel) == unit(4, channel));
    Require(stage(3, 0) == unit(3, 0) && stage(3, 1) == unit(3, 1) && stage(3, 2) == (std::vector<float>{half, half, 0}));
    for (std::uint32_t channel = 0; channel < 3; channel++) Require(stage(5, channel) == unit(5, channel));
    Require(stage(5, 3) == unit(5, 4) && stage(5, 4) == std::vector<float>(5, 0.0f));
    for (std::uint32_t channel = 0; channel < 6; channel++) Require(stage(7, channel) == unit(7, channel));
    Require(stage(7, 6) == (std::vector<float>{0, 0, 0, 0, 0, 0, half}));
}

static void TestOddChannelPortMaps() {
    const MeasuredPortMap maps[] = {
        {3, {1}, "0<0*h 0<1*h 0<2"},
        {3, {2, 3, 4}, "0<0 0<2*h 1<1 1<2*h"},
        {3, {5, 6, 7, 8}, "0<0 1<1 2<2"},
        {4, {1}, "0<0*h 0<1*h 0<2*5 0<3*5"},
        {4, {2}, "0<0 0<2*h 1<1 1<3*h"},
        {4, {3}, "0<0 1<1 2<2"},
        {4, {4}, "0<0 1<1 2<2 3<3"},
        {4, {5}, "0<0 1<1 4<2"},
        {4, {6, 7, 8}, "0<0 1<1 4<2 5<3"},
        {5, {1}, "0<0*h 0<1*h 0<2 0<3*5 0<4*5"},
        {5, {2}, "0<0 0<2*h 0<3*h 1<1 1<2*h 1<4*h"},
        {5, {3}, "0<0 0<2*h 1<1 1<2*h 2<3"},
        {5, {4}, "0<0 0<2*h 1<1 1<2*h 2<3 3<4"},
        {5, {5}, "0<0 1<1 2<2 4<3"},
        {5, {6, 7, 8}, "0<0 1<1 2<2 4<3 5<4"},
        {7, {1}, "0<0*h 0<1*h 0<2 0<4*5 0<5*5 0<6*q"},
        {7, {2}, "0<0 0<2*h 0<4*h 0<6*5 1<1 1<2*h 1<5*h 1<6*5"},
        {7, {3}, "0<0 0<2*h 1<1 1<2*h 2<4 2<6*h"},
        {7, {4}, "0<0 0<2*h 1<1 1<2*h 2<4 2<6*h 3<5 3<6*h"},
        {7, {5}, "0<0 1<1 2<2 3<3 4<4 4<6*h"},
        {7, {6}, "0<0 1<1 2<2 3<3 4<4 4<6*h 5<5 5<6*h"},
        {7, {7}, "0<0 1<1 2<2 3<3 4<4 5<5 6<6*h"},
        {7, {8}, "0<0 1<1 2<2 3<3 4<4 5<5 6<6*h 7<6*h"},
        {1, {3, 4}, "0<0*h 1<0*h"},
        {1, {5, 7}, "2<0"},
        {2, {3, 4, 5, 7}, "0<0 1<1"},
        {6, {3}, "0<0 0<2*h 1<1 1<2*h 2<4"},
        {6, {4}, "0<0 0<2*h 1<1 1<2*h 2<4 3<5"},
        {6, {5}, "0<0 1<1 2<2 3<3 4<4"},
        {6, {7}, "0<0 1<1 2<2 3<3 4<4 5<5"},
        {8, {3}, "0<0 1<1 2<4 2<6"},
        {8, {4}, "0<0 1<1 2<4 2<6 3<5 3<7"},
        {8, {5}, "0<0 1<1 2<2 3<3 4<4 4<6"},
        {8, {7}, "0<0 1<1 2<2 3<3 4<4 5<5 6<6"},
    };
    std::uint32_t pairs = 0;
    for (const auto& map : maps) {
        for (std::uint32_t destChannels : map.destChannels) {
            Require(PortMapGains(map.sourceChannels, destChannels) == MeasuredGains(map.sourceChannels, map.rows));
            pairs++;
        }
    }
    Require(pairs == 48);

    const float half = 0.5f * 0.707106769f;
    Require(MixFrame(3, 2, 3) == (std::vector<float>{half, half, 0}));
    Require(MixFrame(4, 3, 4) == (std::vector<float>{0, 0, 0, 0.5f}));
    Require(MixFrame(5, 3, 5) == (std::vector<float>{0, 0, 0, 0, 0}));
    Require(MixFrame(6, 3, 5) == (std::vector<float>{0, 0, 0, 0, 0.5f}));
    Require(MixFrame(8, 4, 3) == (std::vector<float>{half, half, 0}));
    Require(MixFrame(7, 6, 7) == (std::vector<float>{0, 0, 0, 0, 0, 0, 0.5f * 0.49999997f}));
    Require(MixFrame(1, 0, 7) == (std::vector<float>{0, 0, 0.5f, 0, 0, 0, 0}));
}

static void TestUnsetMatrix() {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 2);
    const auto submixer = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER));
    Control(submixer, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, 2, 0});
    Patch(submixer, master);
    Event(submixer, SCE_NGS2_VOICE_EVENT_PLAY);

    const std::vector<std::int16_t> pcm(Grain, 16384);
    const auto sampler = Sampler(system, pcm, 0);
    Patch(sampler, submixer);
    Control(sampler, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
    Control(sampler, SCE_NGS2_VOICE_PARAM_PORT_VOLUME, Ngs2VoicePortVolumeParam{{}, 0, 0.5f});
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);

    std::vector<float> out(Grain * 2, -1.0f);
    const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 2};
    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
    const float spread = 0.25f * HalfPower;
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == (i < 3 ? 0.0f : spread) && out[i * 2 + 1] == (i < 3 ? 0.0f : spread));
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);

    const auto stereoSystem = CreateSystem();
    const auto stereoMaster = Mastering(stereoSystem, 2);
    const auto stereo = Voice(CreateRack(stereoSystem, SCE_NGS2_RACK_ID_SAMPLER));
    Control(stereo, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 2, 48000, 0, 0, 0}});
    std::vector<std::int16_t> frames;
    for (std::uint32_t i = 0; i < Grain; i++) {
        frames.push_back(16384);
        frames.push_back(8192);
    }
    const Ngs2WaveformBlock block{0, frames.size() * sizeof(std::int16_t), 0, 0, Grain, 0, 0};
    Control(stereo, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, frames.data(), 0, 1, &block});
    Patch(stereo, stereoMaster);
    Control(stereo, SCE_NGS2_VOICE_PARAM_PORT_MATRIX, Ngs2VoicePortMatrixParam{{}, 0, 0});
    Event(stereo, SCE_NGS2_VOICE_EVENT_PLAY);
    Require(sceNgs2SystemRender(stereoSystem, &info, 1) == SCE_NGS2_OK);
    for (std::uint32_t i = 0; i < Grain; i++) Require(out[i * 2] == (i < 3 ? 0.0f : 0.5f) && out[i * 2 + 1] == (i < 3 ? 0.0f : 0.25f));
    Require(sceNgs2SystemDestroy(stereoSystem, nullptr) == SCE_NGS2_OK);
}

static void TestMasteringGainAfterRemap() {
    const auto frame = [](std::uint32_t channels, std::uint32_t channel, std::uint32_t outputs) {
        return MasterFrame(channels, channel, outputs, 2.0f, nullptr, false, 0.25f);
    };
    Require(frame(4, 3, 4) == (std::vector<float>{0, 0, 0, 0.125f}));
    Require(frame(7, 3, 7) == (std::vector<float>{0, 0, 0, 0.125f, 0, 0, 0}));
    Require(frame(6, 3, 8) == (std::vector<float>{0, 0, 0, 0.125f, 0, 0, 0, 0}));
    Require(frame(8, 3, 6) == (std::vector<float>{0, 0, 0, 0.125f, 0, 0}));
    Require(frame(2, 1, 6) == (std::vector<float>{0, 1.0f, 0, 0, 0, 0}));
    const std::vector<std::int16_t> levels{1023, 2045, 4091, 0, 8191, 16381};
    const float mapped = 1023.0f / 32768.0f * HalfPower + 2045.0f / 32768.0f * HalfPower +
        4091.0f / 32768.0f + 8191.0f / 65536.0f + 16381.0f / 65536.0f;
    Require(MasterFrame(6, 0, 1, 0.7f, &levels)[0] == mapped * 0.7f);

    GainRig surround(Grain, 6, 8192, Grain);
    const auto stereo = Mastering(surround.system, 2);
    Control(stereo, SCE_NGS2_MASTERING_VOICE_PARAM_GAIN, Ngs2MasteringVoiceGainParam{{}, NAN, 1.0f});
    const std::vector<std::int16_t> pcm(Grain, 16384);
    const auto source = Sampler(surround.system, pcm, 0);
    Patch(source, stereo);
    Event(source, SCE_NGS2_VOICE_EVENT_PLAY);
    const auto out = surround.Render();
    for (std::uint32_t i = 0; i < Grain; ++i) {
        Require(std::isnan(out[i * 6]) && std::isnan(out[i * 6 + 1]));
        for (std::uint32_t dest = 2; dest < 6; ++dest) Require(out[i * 6 + dest] == (i < 3 ? 0.0f : 0.25f));
    }
}

static void TestDefaultMapLikePs5() {
    const float half = 0.5f * HalfPower;
    Require(MixFrame(6, 4, 2) == (std::vector<float>{half, 0}) && MixFrame(6, 5, 2) == (std::vector<float>{0, half}));
    Require(MixFrame(6, 4, 1) == std::vector<float>{0.25f} && MixFrame(6, 5, 1) == std::vector<float>{0.25f});
    for (std::uint32_t channel = 4; channel < 8; channel++) {
        Require(MixFrame(8, channel, 2) == (channel % 2 == 0 ? std::vector<float>{half, 0} : std::vector<float>{0, half}));
        Require(MixFrame(8, channel, 1) == std::vector<float>{half});
    }

    const auto masterFrame = [](std::uint32_t channels, std::uint32_t channel, std::uint32_t outputChannels, float fbw) { return MasterFrame(channels, channel, outputChannels, fbw); };
    Require(masterFrame(1, 0, 2, 1.0f) == (std::vector<float>{0.5f, 0}));
    Require(masterFrame(1, 0, 6, 1.0f) == (std::vector<float>{0.5f, 0, 0, 0, 0, 0}));
    Require(masterFrame(1, 0, 8, 1.0f) == (std::vector<float>{0.5f, 0, 0, 0, 0, 0, 0, 0}));
    Require(masterFrame(2, 1, 1, 1.0f) == std::vector<float>{half});
    Require(masterFrame(2, 1, 8, 1.0f) == (std::vector<float>{0, 0.5f, 0, 0, 0, 0, 0, 0}));
    Require(masterFrame(6, 0, 1, 1.0f) == std::vector<float>{half});
    Require(masterFrame(6, 2, 1, 1.0f) == std::vector<float>{0.5f});
    Require(masterFrame(6, 3, 1, 1.0f) == std::vector<float>{0});
    Require(masterFrame(6, 4, 1, 1.0f) == std::vector<float>{0.25f});
    Require(masterFrame(6, 2, 2, 1.0f) == (std::vector<float>{half, half}));
    Require(masterFrame(6, 3, 2, 1.0f) == (std::vector<float>{0, 0}));
    Require(masterFrame(6, 5, 2, 1.0f) == (std::vector<float>{0, half}));
    Require(masterFrame(6, 0, 2, 0.5f) == (std::vector<float>{0.25f, 0}));
    Require(masterFrame(6, 3, 8, 1.0f) == (std::vector<float>{0, 0, 0, 0.5f, 0, 0, 0, 0}));
    Require(masterFrame(6, 5, 8, 1.0f) == (std::vector<float>{0, 0, 0, 0, 0, 0.5f, 0, 0}));
    Require(masterFrame(8, 4, 1, 1.0f) == std::vector<float>{half});
    Require(masterFrame(8, 6, 1, 1.0f) == std::vector<float>{half});
    Require(masterFrame(8, 7, 2, 1.0f) == (std::vector<float>{0, half}));
    Require(masterFrame(8, 6, 6, 1.0f) == (std::vector<float>{0, 0, 0, 0, 0.5f, 0}));
    Require(masterFrame(8, 3, 6, 1.0f) == (std::vector<float>{0, 0, 0, 0.5f, 0, 0}));

    for (const auto channels : {1u, 2u, 6u, 8u}) {
        for (const auto outputs : {1u, 2u, 6u, 8u}) {
            for (std::uint32_t channel = 0; channel < channels; channel++) {
                const auto custom = MasterFrame(channels, channel, outputs, 1.0f, nullptr, true);
                Require(custom.size() == outputs);
                for (std::uint32_t dest = 0; dest < outputs; dest++) Require(custom[dest] == (dest == channel ? 0.5f : 0.0f));
            }
        }
    }
}

struct Ps4MasteringMap {
    std::uint32_t channels, outputs;
    std::vector<std::vector<float>> weights;
};

static const std::vector<Ps4MasteringMap>& Ps4MasteringMaps() {
    static const std::vector<Ps4MasteringMap> maps{
        {1, 1, {{1}}},
        {1, 2, {{HalfPower}, {HalfPower}}},
        {1, 6, {{0}, {0}, {1}, {0}, {0}, {0}}},
        {1, 8, {{0}, {0}, {1}, {0}, {0}, {0}, {0}, {0}}},
        {2, 1, {{HalfPower, HalfPower}}},
        {2, 2, {{1, 0}, {0, 1}}},
        {2, 6, {{1, 0}, {0, 1}, {0, 0}, {0, 0}, {0, 0}, {0, 0}}},
        {2, 8, {{1, 0}, {0, 1}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}}},
        {6, 1, {{HalfPower, HalfPower, 1, 0, 0.5f, 0.5f}}},
        {6, 2, {{1, 0, HalfPower, 0, 0.5f, 0}, {0, 1, HalfPower, 0, 0, 0.5f}}},
        {6, 6, {{1, 0, 0, 0, 0, 0}, {0, 1, 0, 0, 0, 0}, {0, 0, 1, 0, 0, 0}, {0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 1, 0}, {0, 0, 0, 0, 0, 1}}},
        {6, 8, {{1, 0, 0, 0, 0, 0}, {0, 1, 0, 0, 0, 0}, {0, 0, 1, 0, 0, 0}, {0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 1, 0}, {0, 0, 0, 0, 0, 1}, {0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0}}},
        {8, 1, {{HalfPower, HalfPower, 1, 0, 0.5f, 0.5f, 0.5f, 0.5f}}},
        {8, 2, {{1, 0, HalfPower, 0, 0.5f, 0, 0.5f, 0}, {0, 1, HalfPower, 0, 0, 0.5f, 0, 0.5f}}},
        {8, 6, {{1, 0, 0, 0, 0, 0, 0, 0}, {0, 1, 0, 0, 0, 0, 0, 0}, {0, 0, 1, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 1, 0, 1, 0}, {0, 0, 0, 0, 0, 1, 0, 1}}},
        {8, 8, {{1, 0, 0, 0, 0, 0, 0, 0}, {0, 1, 0, 0, 0, 0, 0, 0}, {0, 0, 1, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 1, 0, 0, 0}, {0, 0, 0, 0, 0, 1, 0, 0}, {0, 0, 0, 0, 0, 0, 1, 0}, {0, 0, 0, 0, 0, 0, 0, 1}}},
    };
    return maps;
}

static void TestDefaultMapLikePs4() {
    for (const auto& map : Ps4MasteringMaps()) {
        for (std::uint32_t channel = 0; channel < map.channels; channel++) {
            const auto frame = MasterFrame(map.channels, channel, map.outputs, 1.0f);
            Require(frame.size() == map.outputs);
            for (std::uint32_t dest = 0; dest < map.outputs; dest++) {
                if (dest == 3 && (map.channels == 6 || map.channels == 8) && (map.outputs == 6 || map.outputs == 8)) continue;
                Require(frame[dest] == 0.5f * map.weights[dest][channel]);
            }
            const auto custom = MasterFrame(map.channels, channel, map.outputs, 1.0f, nullptr, true);
            Require(custom.size() == map.outputs);
            for (std::uint32_t dest = 0; dest < map.outputs; dest++) Require(custom[dest] == (dest == channel ? 0.5f : 0.0f));
        }
    }
    const std::vector<std::int16_t> sixLevels{1170, 2959, 4802, 4555, 3313, 4176};
    const std::vector<std::int16_t> eightLevels{975, 4656, 2258, 807, 1204, 4052, 3925, 1072};
    const auto inOrder = [](const std::vector<std::int16_t>& levels, const std::vector<float>& weights) {
        float sum = 0.0f;
        for (std::size_t k = 0; k < levels.size(); k++) {
            if (weights[k] != 0.0f) sum += static_cast<float>(levels[k]) / 32768.0f * 1.0f * weights[k];
        }
        return sum;
    };
    const auto& maps = Ps4MasteringMaps();
    const auto weightsOf = [&maps](std::uint32_t channels, std::uint32_t outputs) {
        for (const auto& map : maps) if (map.channels == channels && map.outputs == outputs) return map.weights[0];
        return std::vector<float>{};
    };
    Require(MasterFrame(6, 0, 1, 1.0f, &sixLevels)[0] == inOrder(sixLevels, weightsOf(6, 1)));
    Require(MasterFrame(8, 0, 1, 1.0f, &eightLevels)[0] == inOrder(eightLevels, weightsOf(8, 1)));
    Require(MasterFrame(6, 0, 2, 0.5f)[0] == 0.25f);
    Require(MasterFrame(8, 4, 2, 0.5f)[0] == 0.125f);
    Require(MasterFrame(1, 0, 2, 0.5f) == (std::vector<float>{0.25f * HalfPower, 0.25f * HalfPower}));
}

template <typename TParam>
static int ControlCode(uintptr_t voice, std::uint32_t id, TParam param) {
    param.header = {static_cast<std::uint16_t>(sizeof(TParam)), 0, id};
    return sceNgs2VoiceControl(voice, &param.header);
}

static uintptr_t CustomSubmixerVoice(uintptr_t system) {
    Ngs2CustomSubmixerRackOption option{};
    auto& custom = option.custom_rack_option;
    custom.rack_option.size = sizeof(option);
    custom.rack_option.max_grain_samples = 512;
    custom.rack_option.max_voices = 1;
    custom.rack_option.max_matrices = 1;
    custom.rack_option.max_ports = 1;
    custom.num_buffers = 1;
    custom.state_size = 16;
    custom.port[0].source_buffer_id = 0;
    option.max_channels = 8;
    option.max_inputs = 1;
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, &custom.rack_option, &query) == SCE_NGS2_OK);
    const auto info = Buffer(query);
    uintptr_t rack = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, &custom.rack_option, &info, &rack) == SCE_NGS2_OK);
    return Voice(rack);
}

struct BufferedSetupFx {
    uintptr_t target = 0;
    std::vector<std::pair<std::uint32_t, int>> cases;
    std::uint32_t calls = 0;
};

static int APS5_VABI SetupWhileRendering(Ngs2UserFxProcessContext* context) {
    auto& fx = *reinterpret_cast<BufferedSetupFx*>(context->user_data0);
    if (fx.calls++ != 0) return SCE_NGS2_OK;
    for (const auto& [channels, expected] : fx.cases) {
        Ngs2SubmixerVoiceSetupParam setup{{}, channels, 0};
        setup.header = {sizeof(setup), 0, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP};
        Require(sceNgs2VoiceControl(fx.target, &setup.header) == expected);
    }
    return SCE_NGS2_OK;
}

static void TestOddChannelCountsLikePs4() {
    constexpr int rejected = static_cast<int>(0x804A0052);
    for (const std::uint32_t maxChannels : {2u, 6u}) {
        const auto system = CreateSystem();
        const auto query = [](std::uint32_t rackId, const Ngs2RackOption& option) {
            Ngs2ContextBufferInfo size{};
            Require(sceNgs2RackQueryBufferSize(rackId, &option, &size) == SCE_NGS2_OK);
            return Buffer(size);
        };
        Ngs2SubmixerRackOption submixerOption{};
        submixerOption.rack_option = {sizeof(submixerOption), {}, 0, 512, 1, 0, 1, 2};
        submixerOption.max_channels = maxChannels;
        submixerOption.max_inputs = 3;
        submixerOption.num_peak_meter_blocks = 8;
        auto submixerBuffer = query(SCE_NGS2_RACK_ID_SUBMIXER, submixerOption.rack_option);
        uintptr_t submixerRack = 0;
        Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_SUBMIXER, &submixerOption.rack_option, &submixerBuffer, &submixerRack) == SCE_NGS2_OK);
        Ngs2MasteringRackOption masteringOption{};
        masteringOption.rack_option = {sizeof(masteringOption), {}, 0, 512, 1, 1, 1, 8};
        masteringOption.max_channels = maxChannels;
        auto masteringBuffer = query(SCE_NGS2_RACK_ID_MASTERING, masteringOption.rack_option);
        uintptr_t masteringRack = 0;
        Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_MASTERING, &masteringOption.rack_option, &masteringBuffer, &masteringRack) == SCE_NGS2_OK);
        Ngs2CustomSubmixerRackOption customOption{};
        customOption.custom_rack_option.rack_option = {sizeof(customOption), {}, 0, 512, 1, 0, 1, 1};
        customOption.custom_rack_option.num_buffers = 1;
        customOption.custom_rack_option.state_size = 16;
        customOption.max_channels = maxChannels;
        customOption.max_inputs = 1;
        auto customBuffer = query(SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, customOption.custom_rack_option.rack_option);
        uintptr_t customRack = 0;
        Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, &customOption.custom_rack_option.rack_option, &customBuffer, &customRack) == SCE_NGS2_OK);
        for (std::uint32_t channels = 1; channels <= 8; channels++) {
            const int expected = channels == 3 || channels == 4 || channels == 5 || channels == 7 || channels > maxChannels ? rejected : SCE_NGS2_OK;
            Require(ControlCode(Voice(submixerRack), SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, channels, 0}) == expected);
            Require(ControlCode(Voice(masteringRack), SCE_NGS2_MASTERING_VOICE_PARAM_SETUP, Ngs2MasteringVoiceSetupParam{{}, channels, 0}) == expected);
            Require(ControlCode(Voice(customRack), SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, channels, channels, 0, 0}) == expected);
        }
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }
    for (const std::uint32_t channels : {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u}) {
        const int expected = channels == 3 || channels == 4 || channels == 5 || channels == 7 ? rejected : SCE_NGS2_OK;
        const auto system = CreateSystem();
        const auto mastering = Voice(CreateRack(system, SCE_NGS2_RACK_ID_MASTERING));
        Require(ControlCode(mastering, SCE_NGS2_MASTERING_VOICE_PARAM_SETUP, Ngs2MasteringVoiceSetupParam{{}, channels, 0}) == expected);
        const auto submixer = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER));
        Require(ControlCode(submixer, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, channels, 0}) == expected);
        const auto custom = CustomSubmixerVoice(system);
        Require(ControlCode(custom, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, channels, channels, 0, 0}) == expected);
        const auto reverb = Voice(CreateRack(system, SCE_NGS2_RACK_ID_REVERB));
        Require(ControlCode(reverb, SCE_NGS2_REVERB_VOICE_PARAM_SETUP, Ngs2ReverbVoiceSetupParam{{}, channels, channels, 0, 0}) == expected);
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }

    {
        const auto system = CreateSystem();
        Ngs2CustomMasteringRackOption option{};
        auto& common = option.custom_rack_option.rack_option;
        common.size = sizeof(option);
        common.max_grain_samples = 512;
        common.max_voices = 1;
        common.max_matrices = 0;
        common.max_ports = 0;
        option.custom_rack_option.num_buffers = 1;
        option.custom_rack_option.state_size = SCE_NGS2_CUSTOM_MASTERING_MIN_STATE_SIZE;
        option.max_channels = 8;
        option.max_inputs = 1;
        Ngs2ContextBufferInfo query{};
        Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_MASTERING, &common, &query) == SCE_NGS2_OK);
        const auto info = Buffer(query);
        uintptr_t rack = 0;
        Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_MASTERING, &common, &info, &rack) == SCE_NGS2_OK);
        const auto voice = Voice(rack);
        for (const std::uint32_t channels : {3u, 4u, 5u, 7u}) {
            Require(ControlCode(voice, SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_SETUP, Ngs2MasteringVoiceSetupParam{{}, channels, 0}) == rejected);
        }
        for (const std::uint32_t channels : {1u, 2u, 6u, 8u}) {
            Require(ControlCode(voice, SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_SETUP, Ngs2MasteringVoiceSetupParam{{}, channels, 0}) == SCE_NGS2_OK);
        }
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }

    {
        const auto system = CreateSystem();
        const auto reverb = Voice(CreateRack(system, SCE_NGS2_RACK_ID_REVERB));
        for (const auto& [in, out] : std::vector<std::pair<std::uint32_t, std::uint32_t>>{
                 {2, 4}, {3, 3}, {2, 3}, {2, 5}, {2, 7}, {4, 4}, {4, 2}, {4, 8}, {3, 2}, {5, 5}, {7, 7}, {0, 2}, {2, 0}, {0, 0}, {9, 9}, {2, 9}, {9, 2}}) {
            Require(ControlCode(reverb, SCE_NGS2_REVERB_VOICE_PARAM_SETUP, Ngs2ReverbVoiceSetupParam{{}, in, out, 0, 0}) == rejected);
        }
        for (const auto& [in, out] : std::vector<std::pair<std::uint32_t, std::uint32_t>>{
                 {2, 2}, {2, 8}, {2, 6}, {1, 2}, {2, 1}, {6, 8}, {8, 2}, {1, 8}, {1, 1}, {6, 6}, {8, 8}, {1, 6}, {6, 2}, {8, 6}, {6, 1}, {8, 1}}) {
            Require(ControlCode(reverb, SCE_NGS2_REVERB_VOICE_PARAM_SETUP, Ngs2ReverbVoiceSetupParam{{}, in, out, 0, 0}) == SCE_NGS2_OK);
        }
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);

        for (const std::uint32_t maxChannels : {1u, 2u, 6u}) {
            const auto limited = CreateSystem();
            Ngs2ReverbRackOption option{};
            option.rack_option.size = sizeof(option);
            option.rack_option.max_grain_samples = 512;
            option.rack_option.max_voices = 1;
            option.rack_option.max_input_delay_blocks = 1;
            option.rack_option.max_matrices = 1;
            option.rack_option.max_ports = 8;
            option.max_channels = maxChannels;
            option.reverb_size = 1;
            Ngs2ContextBufferInfo query{};
            Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_REVERB, &option.rack_option, &query) == SCE_NGS2_OK);
            const auto info = Buffer(query);
            uintptr_t rack = 0;
            Require(sceNgs2RackCreate(limited, SCE_NGS2_RACK_ID_REVERB, &option.rack_option, &info, &rack) == SCE_NGS2_OK);
            const auto limitedVoice = Voice(rack);
            for (const std::uint32_t count : {1u, 2u, 6u, 8u}) {
                Require(ControlCode(limitedVoice, SCE_NGS2_REVERB_VOICE_PARAM_SETUP, Ngs2ReverbVoiceSetupParam{{}, count, count, 0, 0}) == (count <= maxChannels ? SCE_NGS2_OK : rejected));
            }
            Require(ControlCode(limitedVoice, SCE_NGS2_REVERB_VOICE_PARAM_SETUP, Ngs2ReverbVoiceSetupParam{{}, 2, 8, 0, 0}) == (maxChannels >= 8 ? SCE_NGS2_OK : rejected));
            Require(ControlCode(limitedVoice, SCE_NGS2_REVERB_VOICE_PARAM_SETUP, Ngs2ReverbVoiceSetupParam{{}, 8, 2, 0, 0}) == (maxChannels >= 8 ? SCE_NGS2_OK : rejected));
            Require(sceNgs2SystemDestroy(limited, nullptr) == SCE_NGS2_OK);
        }
    }

    {
        const auto system = CreateSystem();
        const auto custom = CustomSubmixerVoice(system);
        for (const auto& [in, out, flags] : std::vector<std::array<std::uint32_t, 3>>{
                 {2, 3, 0}, {3, 2, 0}, {0, 2, 0}, {2, 0, 0}, {0, 0, 0}, {9, 9, 0}, {2, 9, 0}, {3, 3, 1}, {2, 3, 1}}) {
            Require(ControlCode(custom, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, in, out, flags, 0}) == rejected);
        }
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }

    for (const std::uint32_t channels : {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u}) {
        const bool refused = channels == 3 || channels == 4 || channels == 5 || channels == 7;
        for (const bool floats : {true, false}) {
            const auto system = CreateSystem();
            const auto master = Mastering(system, 2);
            const std::vector<std::int16_t> pcm(Grain * 16, 16384);
            const auto sampler = Sampler(system, pcm, 0);
            Patch(sampler, master);
            Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
            std::vector<float> floatOut(Grain * channels, 7.0f);
            std::vector<std::int16_t> shortOut(Grain * channels, 123);
            std::vector<float> stereo(Grain * 2, 7.0f);
            const Ngs2RenderBufferInfo buffers[2] = {
                {stereo.data(), stereo.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 2},
                floats ? Ngs2RenderBufferInfo{floatOut.data(), floatOut.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, channels}
                       : Ngs2RenderBufferInfo{shortOut.data(), shortOut.size() * sizeof(std::int16_t), SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, channels}};
            const int result = sceNgs2SystemRender(system, buffers, 2);
            if (!refused) {
                Require(result == SCE_NGS2_OK);
                Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
                continue;
            }
            Require(result == rejected);
            Require(std::all_of(stereo.begin(), stereo.end(), [](float value) { return value == 0.0f; }));
            Require(floats ? std::all_of(floatOut.begin(), floatOut.end(), [](float value) { return value == 0.0f; })
                           : std::all_of(shortOut.begin(), shortOut.end(), [](std::int16_t value) { return value == 0; }));
            std::fill(stereo.begin(), stereo.end(), 7.0f);
            Require(sceNgs2SystemRender(system, buffers, 1) == SCE_NGS2_OK);
            for (std::uint32_t i = 0; i < Grain; i++) Require(stereo[i * 2] == (i < 3 ? 0.0f : 0.5f * HalfPower));
            Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
        }
    }
    {
        constexpr int refused = static_cast<int>(0x804A0052);
        const auto system = CreateSystem();
        const auto master = Mastering(system, 2);
        const auto fxVoice = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER));
        Control(fxVoice, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, 2, 0});
        Ngs2SubmixerRackOption limitedOption{};
        limitedOption.rack_option = {sizeof(limitedOption), {}, 0, 512, 1, 0, 1, 2};
        limitedOption.max_channels = 6;
        limitedOption.max_inputs = 3;
        limitedOption.num_peak_meter_blocks = 8;
        Ngs2ContextBufferInfo limitedSize{};
        Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_SUBMIXER, &limitedOption.rack_option, &limitedSize) == SCE_NGS2_OK);
        const auto limitedBuffer = Buffer(limitedSize);
        uintptr_t limitedRack = 0;
        Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_SUBMIXER, &limitedOption.rack_option, &limitedBuffer, &limitedRack) == SCE_NGS2_OK);
        const auto target = Voice(limitedRack);
        BufferedSetupFx fx{target, {{3, refused}, {4, refused}, {5, refused}, {7, refused}, {8, refused}, {2, SCE_NGS2_OK}, {6, SCE_NGS2_OK}, {7, refused}}};
        Control(fxVoice, SCE_NGS2_SUBMIXER_VOICE_PARAM_USER_FX, Ngs2SubmixerVoiceUserFxParam{{}, SetupWhileRendering, reinterpret_cast<std::uintptr_t>(&fx), 0, 0});
        Patch(fxVoice, master);
        Event(fxVoice, SCE_NGS2_VOICE_EVENT_PLAY);
        std::vector<float> out(Grain * 2, 7.0f);
        const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 2};
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        Require(fx.calls == 1);
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }
    for (const std::uint32_t channels : {3u, 9u}) {
        const auto bare = CreateSystem();
        std::vector<float> wide(Grain * channels, 7.0f);
        const Ngs2RenderBufferInfo wideInfo{wide.data(), wide.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, channels};
        Require(sceNgs2SystemRender(bare, &wideInfo, 1) == rejected);
        Require(std::all_of(wide.begin(), wide.end(), [](float value) { return value == 0.0f; }));
        Require(sceNgs2SystemDestroy(bare, nullptr) == SCE_NGS2_OK);
    }
    {
        const auto system = CreateSystem();
        const auto master = Mastering(system, 2);
        const std::vector<std::int16_t> pcm(Grain * 16, 16384);
        const auto sampler = Sampler(system, pcm, 0);
        Patch(sampler, master);
        Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
        std::vector<float> stereo(Grain * 2, 7.0f);
        std::vector<float> nine(Grain * 9, 7.0f);
        const Ngs2RenderBufferInfo buffers[2] = {
            {stereo.data(), stereo.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 2},
            {nine.data(), nine.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 9}};
        Require(sceNgs2SystemRender(system, buffers, 2) == rejected);
        Require(std::all_of(stereo.begin(), stereo.end(), [](float value) { return value == 0.0f; }) && std::all_of(nine.begin(), nine.end(), [](float value) { return value == 0.0f; }));
        Require(sceNgs2SystemRender(system, buffers, 1) == SCE_NGS2_OK);
        for (std::uint32_t i = 0; i < Grain; i++) Require(stereo[i * 2] == (i < 3 ? 0.0f : 0.5f * HalfPower));
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }
}

template <typename TSample>
static void TestRenderCapacity(std::uint32_t waveformType, std::uint32_t channels) {
    const auto system = CreateSystem();
    const auto samples = Grain * channels;
    const TSample sentinel = 123;
    std::vector<TSample> out(samples * 3, sentinel);
    const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(TSample), waveformType, channels};
    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
    Require(std::all_of(out.begin(), out.begin() + samples, [](TSample value) { return value == 0; }));
    Require(std::all_of(out.begin() + samples, out.end(), [sentinel](TSample value) { return value == sentinel; }));

    const auto master = Mastering(system, channels);
    const std::vector<std::int16_t> pcm(Grain, 16384);
    const auto sampler = Sampler(system, pcm, 0);
    Patch(sampler, master);
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    std::fill(out.begin(), out.end(), sentinel);
    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
    Require(std::all_of(out.begin(), out.begin() + 3 * channels, [](TSample value) { return value == 0; }));
    Require(std::all_of(out.begin() + 3 * channels, out.begin() + samples, [sentinel](TSample value) { return value > 0 && value != sentinel; }));
    Require(std::all_of(out.begin() + samples, out.end(), [sentinel](TSample value) { return value == sentinel; }));

    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
    Require(std::all_of(out.begin(), out.begin() + 3 * channels, [sentinel](TSample value) { return value > 0 && value != sentinel; }));
    Require(std::all_of(out.begin() + 3 * channels, out.begin() + samples, [](TSample value) { return value == 0; }));
    Require(std::all_of(out.begin() + samples, out.end(), [sentinel](TSample value) { return value == sentinel; }));
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestRenderBufferCount() {
    const auto system = CreateSystem();
    std::vector<int16_t> out(Grain);
    Ngs2RenderBufferInfo infos[32];
    for (int i = 0; i < 32; i++) {
        infos[i] = Ngs2RenderBufferInfo{out.data(), out.size() * sizeof(int16_t), SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1};
    }
    Require(sceNgs2SystemRender(system, infos, 31) == SCE_NGS2_OK);
    Require(sceNgs2SystemRender(system, infos, 32) == SCE_NGS2_ERROR_INVALID_NUM_RENDER_BUFFERS);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestRenderBufferTypeValidation() {
    const auto system = CreateSystem();
    std::vector<int16_t> out(Grain);
    Ngs2RenderBufferInfo info0{out.data(), out.size() * sizeof(int16_t), 0x50, 1};
    Require(sceNgs2SystemRender(system, &info0, 1) == SCE_NGS2_ERROR_INVALID_WAVEFORM_TYPE);
    Ngs2RenderBufferInfo valid{out.data(), out.size() * sizeof(int16_t), SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1};
    Ngs2RenderBufferInfo infos[2];
    infos[0] = valid;
    infos[1] = Ngs2RenderBufferInfo{out.data(), out.size() * sizeof(int16_t), 0x50, 1};
    Require(sceNgs2SystemRender(system, infos, 2) == SCE_NGS2_ERROR_INVALID_WAVEFORM_TYPE);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestRenderBufferTypeBeforeNull() {
    const auto system = CreateSystem();
    std::vector<int16_t> out(Grain);
    Ngs2RenderBufferInfo info{nullptr, out.size() * sizeof(int16_t), 0x50, 1};
    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_ERROR_INVALID_WAVEFORM_TYPE);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestRenderBufferNull() {
    const auto system = CreateSystem();
    std::vector<int16_t> out(Grain);
    Ngs2RenderBufferInfo info{nullptr, out.size() * sizeof(int16_t), SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1};
    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_ERROR_INVALID_RENDER_BUFFER);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestRenderRefusedDoesNotRender() {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 1);
    std::vector<std::int16_t> pcm(Grain, 16384);
    const auto sampler = Sampler(system, pcm, 0);
    Patch(sampler, master);
    Event(sampler, SCE_NGS2_VOICE_EVENT_PLAY);
    std::vector<int16_t> out(Grain * 2, 123);
    Ngs2RenderBufferInfo infos[2];
    infos[0] = Ngs2RenderBufferInfo{out.data(), out.size() * sizeof(int16_t), SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1};
    infos[1] = Ngs2RenderBufferInfo{out.data() + Grain, out.size() * sizeof(int16_t), 0x50, 1};
    Require(sceNgs2SystemRender(system, infos, 2) == SCE_NGS2_ERROR_INVALID_WAVEFORM_TYPE);
    Require(std::all_of(out.begin(), out.end(), [](int16_t value) { return value == 123; }));
    Ngs2SamplerVoiceState state{};
    Require(sceNgs2VoiceGetState(sampler, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
    Require(state.num_decoded_samples == 0);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestRenderBigEndianThrows() {
    const auto system = CreateSystem();
    std::vector<int16_t> out(Grain);
    Ngs2RenderBufferInfo infoI16B{out.data(), out.size() * sizeof(int16_t), SCE_NGS2_WAVEFORM_TYPE_PCM_I16B, 1};
    bool i16bThrows = false;
    try { sceNgs2SystemRender(system, &infoI16B, 1); } catch (const std::runtime_error&) { i16bThrows = true; }
    Require(i16bThrows);
    std::vector<float> outF(Grain);
    Ngs2RenderBufferInfo infoF32B{outF.data(), outF.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32B, 1};
    bool f32bThrows = false;
    try { sceNgs2SystemRender(system, &infoF32B, 1); } catch (const std::runtime_error&) { f32bThrows = true; }
    Require(f32bThrows);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestSilentRenderValidation() {
    const auto system = CreateSystem();
    std::vector<float> out(Grain, 123.0f);
    Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float) - 1, SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
    const auto invalid = [&] {
        bool rejected = false;
        try { sceNgs2SystemRender(system, &info, 1); } catch (const std::invalid_argument&) { rejected = true; }
        Require(rejected);
        Require(std::all_of(out.begin(), out.end(), [](float value) { return value == 123.0f; }));
    };
    invalid();
    info.buffer_size++;
    info.num_channels = 0;
    invalid();
    info.num_channels = 1;
    info.waveform_type = UINT32_MAX;
    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_ERROR_INVALID_WAVEFORM_TYPE);
    Require(std::all_of(out.begin(), out.end(), [](float value) { return value == 123.0f; }));
    info.waveform_type = SCE_NGS2_WAVEFORM_TYPE_PCM_F32L;
    info.buffer = nullptr;
    Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_ERROR_INVALID_RENDER_BUFFER);
    Require(std::all_of(out.begin(), out.end(), [](float value) { return value == 123.0f; }));
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestCustomSamplerRackWithoutWaveformBlocks() {
    constexpr int invalid = static_cast<int>(0x804A8053u);
    const auto system = CreateSystem();
    Ngs2CustomSamplerRackOption custom{};
    custom.custom_rack_option.rack_option.size = sizeof(custom);
    custom.custom_rack_option.rack_option.max_grain_samples = 512;
    custom.custom_rack_option.rack_option.max_voices = 1;
    custom.custom_rack_option.rack_option.max_matrices = 1;
    custom.custom_rack_option.rack_option.max_ports = 1;
    custom.custom_rack_option.state_size = 48;
    custom.custom_rack_option.num_buffers = 1;
    custom.custom_rack_option.num_modules = 1;
    custom.custom_rack_option.module[0].module_id = SCE_NGS2_CUSTOM_MODULE_ID_FILTER;
    custom.max_channel_works = 1;
    custom.max_waveform_blocks = 0;
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &custom.custom_rack_option.rack_option, &query) == invalid);
    std::vector<std::uint64_t> storage(4096);
    Ngs2ContextBufferInfo buffer{};
    buffer.host_buffer = storage.data();
    buffer.host_buffer_size = storage.size() * sizeof(std::uint64_t);
    uintptr_t rack = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &custom.custom_rack_option.rack_option, &buffer, &rack) == invalid && rack == 0);
    const Ngs2BufferAllocator allocator{Allocate, Release, 9};
    const auto allocated = allocations;
    Require(sceNgs2RackCreateWithAllocator(system, SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &custom.custom_rack_option.rack_option, &allocator, &rack) == invalid && rack == 0 && allocations == allocated);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void TestAllocator() {
    const Ngs2BufferAllocator allocator{Allocate, Release, 9};
    uintptr_t system = 0;
    Require(sceNgs2SystemCreateWithAllocator(nullptr, &allocator, &system) == SCE_NGS2_OK && allocations == 1);
    uintptr_t sampler = 0;
    uintptr_t master = 0;
    Require(sceNgs2RackCreateWithAllocator(system, SCE_NGS2_RACK_ID_SAMPLER, nullptr, &allocator, &sampler) == SCE_NGS2_OK);
    Require(sceNgs2RackCreateWithAllocator(system, SCE_NGS2_RACK_ID_MASTERING, nullptr, &allocator, &master) == SCE_NGS2_OK && allocations == 3);
    Ngs2ContextBufferInfo released{};
    Require(sceNgs2RackDestroy(sampler, &released) == SCE_NGS2_OK && allocations == 2 && released.host_buffer == nullptr);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK && allocations == 1);
    Require(sceNgs2RackDestroy(master, nullptr) == SCE_NGS2_OK && allocations == 0);
    Require(sceNgs2RackDestroy(master, nullptr) == SCE_NGS2_ERROR_INVALID_RACK_HANDLE);
}

static uintptr_t exitSystem = 0;

static void RenderAfterStaticTeardown() {
    RenderI16(exitSystem);
    Require(sceNgs2SystemDestroy(exitSystem, nullptr) == SCE_NGS2_OK);
}

static void Ps4SamplerFilterRun(std::uint32_t mask, std::uint32_t type) {
    const auto system = CreateSystem();
    const auto master = Mastering(system, 1);
    const auto voice = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER));
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
    const std::vector<std::int16_t> pcm(Grain, 16384);
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 0, 0, Grain, 0, 0};
    Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
    alignas(8) std::uint8_t raw[0x30] = {};
    const Ngs2VoiceParamHeader header{sizeof(raw), 0, SCE_NGS2_SAMPLER_VOICE_PARAM_FILTER};
    const std::uint32_t index = 0, location = 1;
    const std::uint32_t channelMask = mask;
    const float frequency = 10000.0f, q = 0.707f, level = 1.0f;
    std::memcpy(raw, &header, sizeof(header));
    std::memcpy(raw + 0x8, &index, sizeof(index));
    std::memcpy(raw + 0xC, &location, sizeof(location));
    std::memcpy(raw + 0x10, &type, sizeof(type));
    std::memcpy(raw + 0x14, &channelMask, sizeof(channelMask));
    std::memcpy(raw + 0x18, &frequency, sizeof(frequency));
    std::memcpy(raw + 0x1C, &q, sizeof(q));
    std::memcpy(raw + 0x20, &level, sizeof(level));
    Require(sceNgs2VoiceControl(voice, reinterpret_cast<const Ngs2VoiceParamHeader*>(raw)) == SCE_NGS2_OK);
    Patch(voice, master);
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
    std::vector<float> out(Grain, -1.0f);
    const Ngs2RenderBufferInfo renderInfo{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
    Require(sceNgs2SystemRender(system, &renderInfo, 1) == SCE_NGS2_OK);
    Require(out[0] == 0.0f && out[1] == 0.0f && out[2] == 0.0f);
    if (mask == 0 && type == 1) {
        const double w = 2.0 * std::numbers::pi * frequency / 48000.0;
        const double alpha = std::sin(w) / (2.0 * q);
        const double b0 = (1.0 - std::cos(w)) / 2.0 / (1.0 + alpha);
        Require(std::abs(out[3] - 0.5 * b0) <= 1e-4 * 0.5 * b0 && out[Grain - 1] > out[3]);
    } else {
        Require(out[3] == 0.5f && out[Grain - 1] == 0.5f);
    }
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void Ps4CustomFilterRun(std::uint32_t mask) {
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
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &option.custom_rack_option.rack_option, &query) == SCE_NGS2_OK);
    const auto info = Buffer(query);
    uintptr_t rack = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &option.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_OK);
    const auto voice = Voice(rack);
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
    const std::vector<std::int16_t> pcm(Grain, 16384);
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 0, 0, Grain, 0, 0};
    Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
    Ngs2Ps4CustomVoiceFilterParam param{};
    param.header = {sizeof(param), 0, SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER};
    param.type = 1;
    param.channel_mask = mask;
    param.fcq.frequency = 1000.0f;
    param.fcq.q = 0.707f;
    param.fcq.level = 1.0f;
    Require(sceNgs2VoiceControl(voice, &param.header) == SCE_NGS2_OK);
    Patch(voice, master);
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
    std::vector<float> out(Grain, -1.0f);
    const Ngs2RenderBufferInfo renderInfo{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
    Require(sceNgs2SystemRender(system, &renderInfo, 1) == SCE_NGS2_OK);
    Require(out[0] == 0.0f && out[1] == 0.0f && out[2] == 0.0f);
    if (mask == 0) Require(std::abs(out[3] - 0.0019580326f) <= 1e-5f * 0.0019580326f && out[Grain - 1] > out[3]);
    else Require(out[3] == 0.5f && out[Grain - 1] == 0.5f);
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static std::vector<std::uint8_t> RawFilterParam(std::uint32_t id, std::size_t size, std::initializer_list<std::pair<std::size_t, std::uint32_t>> words) {
    std::vector<std::uint8_t> raw(std::max<std::size_t>(size, 0x48), 0);
    const Ngs2VoiceParamHeader header{static_cast<std::uint16_t>(size), 0, id};
    std::memcpy(raw.data(), &header, sizeof(header));
    for (const auto& [offset, word] : words) std::memcpy(raw.data() + offset, &word, sizeof(word));
    return raw;
}

static std::uint32_t FloatBits(float value) {
    return std::bit_cast<std::uint32_t>(value);
}

static std::vector<std::uint8_t> Ps4SamplerFilter(std::uint32_t index, std::uint32_t location, std::uint32_t type, float fc, std::size_t size = 0x30) {
    return RawFilterParam(SCE_NGS2_SAMPLER_VOICE_PARAM_FILTER, size,
                          {{0x8, index}, {0xC, location}, {0x10, type}, {0x14, 0}, {0x18, FloatBits(fc)}, {0x1C, FloatBits(0.707f)}, {0x20, FloatBits(2.0f)}});
}

static std::vector<std::uint8_t> Ps4CustomFilter(std::uint32_t index, std::uint32_t type, float fc, std::size_t size = 0x28) {
    return RawFilterParam(SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER | index, size,
                          {{0x8, type}, {0xC, 0}, {0x10, FloatBits(fc)}, {0x14, FloatBits(0.707f)}, {0x18, FloatBits(2.0f)}});
}

static std::vector<std::uint8_t> Ps5SamplerFilter(std::uint32_t index, std::uint32_t location, std::uint32_t type, float fc) {
    return RawFilterParam(SCE_NGS2_SAMPLER_VOICE_PARAM_FILTER, 0x38,
                          {{0x8, index}, {0xC, location}, {0x10, 0}, {0x14, 0}, {0x18, type}, {0x1C, FloatBits(fc)}, {0x20, FloatBits(0.707f)}, {0x24, FloatBits(2.0f)}});
}

static std::vector<std::uint8_t> Ps5CustomFilter(std::uint32_t index, std::uint32_t type, float fc) {
    return RawFilterParam(SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER | index, 0x30,
                          {{0x8, 0}, {0xC, 0}, {0x10, type}, {0x14, FloatBits(fc)}, {0x18, FloatBits(0.707f)}, {0x1C, FloatBits(2.0f)}});
}

struct Ps4FilterResult {
    std::vector<int> codes;
    std::vector<float> out;
};

static int APS5_VABI WriteConstantFilterInput(Ngs2UserFxProcessContext* context) {
    std::fill_n(context->channel_data[0], context->num_grain_samples, 0.25f);
    return SCE_NGS2_OK;
}

static Ps4FilterResult Ps4FilterRun(bool custom, const std::vector<std::vector<std::uint8_t>>& params, std::uint32_t rate = 48000, bool filterAfterUserFx = false) {
    const auto system = CreateSystem();
    if (rate != 48000) Require(sceNgs2SystemSetSampleRate(system, rate) == SCE_NGS2_OK);
    const auto master = Mastering(system, 1);
    uintptr_t rack = 0;
    std::uintptr_t voice = 0;
    if (custom) {
        Ngs2CustomSamplerRackOption option{};
        option.custom_rack_option.rack_option.size = sizeof(option);
        option.custom_rack_option.rack_option.max_grain_samples = 512;
        option.custom_rack_option.rack_option.max_voices = 1;
        option.custom_rack_option.rack_option.max_matrices = 1;
        option.custom_rack_option.rack_option.max_ports = 1;
        option.custom_rack_option.num_buffers = 1;
        option.custom_rack_option.num_modules = filterAfterUserFx ? 2 : 1;
        option.custom_rack_option.module[0].module_id = filterAfterUserFx ? SCE_NGS2_CUSTOM_MODULE_ID_USER_FX : SCE_NGS2_CUSTOM_MODULE_ID_FILTER;
        if (filterAfterUserFx) option.custom_rack_option.module[1].module_id = SCE_NGS2_CUSTOM_MODULE_ID_FILTER;
        option.max_channel_works = 1;
        option.max_waveform_blocks = 1;
        Ngs2ContextBufferInfo query{};
        Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &option.custom_rack_option.rack_option, &query) == SCE_NGS2_OK);
        const auto info = Buffer(query);
        Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SAMPLER, &option.custom_rack_option.rack_option, &info, &rack) == SCE_NGS2_OK);
        voice = Voice(rack);
        Control(voice, SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
        if (filterAfterUserFx) {
            Control(voice, SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX | 1, Ngs2CustomVoiceUserFxParam{{}, WriteConstantFilterInput, 0, 0, 0});
        }
    } else {
        voice = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER));
        Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
    }
    const std::vector<std::int16_t> pcm(Grain, 16384);
    const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 0, 0, Grain, 0, 0};
    Control(voice, custom ? SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS : SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS,
            Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
    Ps4FilterResult result;
    for (const auto& raw : params) result.codes.push_back(sceNgs2VoiceControl(voice, reinterpret_cast<const Ngs2VoiceParamHeader*>(raw.data())));
    Patch(voice, master);
    Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
    result.out.assign(Grain, -1.0f);
    const Ngs2RenderBufferInfo renderInfo{result.out.data(), result.out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
    Require(sceNgs2SystemRender(system, &renderInfo, 1) == SCE_NGS2_OK);
    if (rack != 0) Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    return result;
}

static void TestPs4FilterParams() {
    constexpr int badSize = static_cast<int>(0x804A030A), badId = static_cast<int>(0x804A0308), badIndex = static_cast<int>(0x804A0600), badLocation = static_cast<int>(0x804A0602);
    const auto none = Ps4FilterRun(false, {}).out;
    const auto canonical = Ps4FilterRun(false, {Ps4SamplerFilter(0, 1, 1, 1000.0f)});
    Require(canonical.codes == std::vector<int>{SCE_NGS2_OK} && canonical.out != none);
    const auto expect = [&](const Ps4FilterResult& run, int code, bool filtered) {
        Require(run.codes.back() == code);
        Require(filtered ? run.out == canonical.out : run.out == none);
    };
    for (std::size_t size = 0x10; size <= 0x48; size += 4) {
        if (size != 0x30 && size != 0x38) expect(Ps4FilterRun(false, {Ps4SamplerFilter(0, 1, 1, 1000.0f, size)}), badSize, false);
    }
    expect(Ps4FilterRun(false, {Ps4SamplerFilter(0, 1, 1, 1000.0f, 0x30)}), SCE_NGS2_OK, true);
    for (const std::uint32_t type : {2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u}) {
        const auto run = Ps4FilterRun(false, {Ps4SamplerFilter(0, 1, type, 1000.0f)});
        Require(run.codes.back() == SCE_NGS2_OK && run.out != none);
    }
    for (const std::uint32_t type : {11u, 12u, 13u, 255u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu}) {
        expect(Ps4FilterRun(false, {Ps4SamplerFilter(0, 1, type, 1000.0f)}), SCE_NGS2_OK, false);
        expect(Ps4FilterRun(false, {Ps4SamplerFilter(0, 1, 1, 1000.0f), Ps4SamplerFilter(0, 1, type, 1000.0f)}), SCE_NGS2_OK, false);
    }
    for (const std::uint32_t index : {1u, 7u}) expect(Ps4FilterRun(false, {Ps4SamplerFilter(index, 1, 1, 1000.0f)}), SCE_NGS2_OK, true);
    for (const std::uint32_t index : {8u, 9u, 255u}) expect(Ps4FilterRun(false, {Ps4SamplerFilter(index, 1, 1, 1000.0f)}), badIndex, false);
    for (const std::uint32_t location : {0u, 1u, 2u}) expect(Ps4FilterRun(false, {Ps4SamplerFilter(0, location, 1, 1000.0f)}), SCE_NGS2_OK, true);
    for (const std::uint32_t location : {3u, 9u, 10u, 17u}) expect(Ps4FilterRun(false, {Ps4SamplerFilter(0, location, 1, 1000.0f)}), SCE_NGS2_OK, false);
    for (const std::uint32_t location : {18u, 20u, 33u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu}) expect(Ps4FilterRun(false, {Ps4SamplerFilter(0, location, 1, 1000.0f)}), badLocation, false);
    expect(Ps4FilterRun(false, {Ps5SamplerFilter(0, 1, 1, 1000.0f)}), SCE_NGS2_OK, true);
    for (const std::uint32_t type : {2u, 9u, 10u}) Require(Ps4FilterRun(false, {Ps5SamplerFilter(0, 1, type, 1000.0f)}).out == Ps4FilterRun(false, {Ps4SamplerFilter(0, 1, type, 1000.0f)}).out);
    expect(Ps4FilterRun(false, {Ps5SamplerFilter(8, 1, 1, 1000.0f)}), badIndex, false);
    expect(Ps4FilterRun(false, {Ps5SamplerFilter(0, 18, 1, 1000.0f)}), badLocation, false);
    expect(Ps4FilterRun(false, {Ps4SamplerFilter(0, 1, 1, 1000.0f), Ps5SamplerFilter(0, 1, 0, 1000.0f)}), SCE_NGS2_OK, false);
    expect(Ps4FilterRun(false, {Ps4SamplerFilter(8, 18, 12, 1000.0f)}), badIndex, false);
    expect(Ps4FilterRun(false, {Ps4SamplerFilter(0, 18, 12, 1000.0f)}), badLocation, false);
    expect(Ps4FilterRun(false, {Ps4SamplerFilter(0, 1, 1, 1000.0f), Ps4SamplerFilter(0, 1, 0, 1000.0f, 0x34)}), badSize, true);
    expect(Ps4FilterRun(false, {Ps4SamplerFilter(0, 1, 1, 1000.0f), Ps4SamplerFilter(8, 1, 0, 1000.0f)}), badIndex, true);
    expect(Ps4FilterRun(false, {Ps4SamplerFilter(0, 1, 1, 1000.0f), Ps4SamplerFilter(0, 18, 0, 1000.0f)}), badLocation, true);
    expect(Ps4FilterRun(false, {Ps4SamplerFilter(0, 1, 1, 1000.0f), Ps4SamplerFilter(0, 1, 0, 1000.0f)}), SCE_NGS2_OK, false);

    for (std::uint32_t type = 1; type <= 10; ++type) {
        const auto atFc = [&](float fc) { return Ps4FilterRun(false, {Ps4SamplerFilter(0, 1, type, fc)}).out; };
        const auto floor = atFc(48.0f);
        Require(floor != none && atFc(0.0f) == floor && atFc(10.0f) == floor && atFc(4.9f) == floor && atFc(47.9f) == floor);
        Require(atFc(48.1f) != floor && atFc(49.0f) != atFc(48.1f));
    }

    for (const std::uint32_t maxFilters : {1u, 4u, 8u}) {
        const auto system = CreateSystem();
        Ngs2SamplerRackOption option{};
        option.rack_option = {sizeof(option), {}, 0, 512, 1, 0, 1, 8};
        option.max_channel_works = 8;
        option.max_codec_caches = 4;
        option.max_waveform_blocks = 4;
        option.max_envelope_points = 4;
        option.max_filters = maxFilters;
        option.num_peak_meter_blocks = 8;
        Ngs2ContextBufferInfo size{};
        Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_SAMPLER, &option.rack_option, &size) == SCE_NGS2_OK);
        const auto buffer = Buffer(size);
        uintptr_t rack = 0;
        Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_SAMPLER, &option.rack_option, &buffer, &rack) == SCE_NGS2_OK);
        const auto voice = Voice(rack);
        Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
        for (const std::uint32_t index : {0u, 1u, 3u, 4u, 5u, 7u, 8u, 9u}) {
            const auto raw = Ps4SamplerFilter(index, 1, 1, 1000.0f);
            Require(sceNgs2VoiceControl(voice, reinterpret_cast<const Ngs2VoiceParamHeader*>(raw.data())) == (index < maxFilters ? SCE_NGS2_OK : badIndex));
        }
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }

    {
        const auto twoPorts = [&](std::uint32_t location) {
            const auto system = CreateSystem();
            const auto first = Mastering(system, 1);
            const auto second = Voice(CreateRack(system, SCE_NGS2_RACK_ID_MASTERING));
            Control(second, SCE_NGS2_MASTERING_VOICE_PARAM_SETUP, Ngs2MasteringVoiceSetupParam{{}, 1, 0});
            Control(second, SCE_NGS2_MASTERING_VOICE_PARAM_OUTPUT, Ngs2MasteringVoiceOutputParam{{}, 1, 0});
            Event(second, SCE_NGS2_VOICE_EVENT_PLAY);
            const auto voice = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER));
            Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
            const std::vector<std::int16_t> pcm(Grain, 16384);
            const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), 0, 0, Grain, 0, 0};
            Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
            Patch(voice, first);
            Control(voice, SCE_NGS2_VOICE_PARAM_PATCH, Ngs2VoicePatchParam{{}, 1, 0, second});
            const auto raw = Ps4SamplerFilter(0, location, 1, 1000.0f);
            Require(sceNgs2VoiceControl(voice, reinterpret_cast<const Ngs2VoiceParamHeader*>(raw.data())) == SCE_NGS2_OK);
            Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);
            std::vector<float> a(Grain, -1.0f), b(Grain, -1.0f);
            const Ngs2RenderBufferInfo info[2] = {{a.data(), a.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1}, {b.data(), b.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1}};
            Require(sceNgs2SystemRender(system, info, 2) == SCE_NGS2_OK);
            Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
            return std::make_pair(a, b);
        };
        const auto unfiltered = twoPorts(4);
        Require(unfiltered.first == none && unfiltered.second == none);
        for (const std::uint32_t location : {0u, 1u}) {
            const auto run = twoPorts(location);
            Require(run.first != none && run.first == run.second && run.first == canonical.out);
        }
        const auto far = twoPorts(17);
        Require(far.first == none && far.second == none);
    }

    for (const std::uint32_t rate : {11025u, 22050u, 24000u, 44100u, 88200u, 96000u, 176400u}) {
        const float floor = 0.001f * static_cast<float>(rate);
        for (std::uint32_t type = 1; type <= 10; ++type) {
            const auto atFc = [&](float fc) { return Ps4FilterRun(false, {Ps4SamplerFilter(0, 1, type, fc)}, rate).out; };
            const auto clamped = atFc(0.0f);
            Require(clamped != Ps4FilterRun(false, {}, rate).out);
            Require(atFc(floor) == clamped && atFc(floor * 0.99f) == clamped);
            Require(atFc(floor * 1.002f) != clamped);
        }
    }
    for (const std::uint32_t maxPorts : {1u, 4u, 16u}) {
        const auto system = CreateSystem();
        Ngs2SamplerRackOption option{};
        option.rack_option = {sizeof(option), {}, 0, 512, 1, 0, 1, maxPorts};
        option.max_channel_works = 8;
        option.max_codec_caches = 4;
        option.max_waveform_blocks = 4;
        option.max_envelope_points = 4;
        option.max_filters = 8;
        option.num_peak_meter_blocks = 8;
        Ngs2ContextBufferInfo size{};
        Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_SAMPLER, &option.rack_option, &size) == SCE_NGS2_OK);
        const auto buffer = Buffer(size);
        uintptr_t rack = 0;
        Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_SAMPLER, &option.rack_option, &buffer, &rack) == SCE_NGS2_OK);
        const auto voice = Voice(rack);
        Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
        for (const std::uint32_t location : {0u, 1u, 2u, 17u, 18u}) {
            const auto raw = Ps4SamplerFilter(0, location, 1, 1000.0f);
            Require(sceNgs2VoiceControl(voice, reinterpret_cast<const Ngs2VoiceParamHeader*>(raw.data())) == (location < 18 ? SCE_NGS2_OK : badLocation));
        }
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }

    const auto customCanonical = Ps4FilterRun(true, {Ps4CustomFilter(0, 1, 1000.0f)});
    Require(customCanonical.codes == std::vector<int>{SCE_NGS2_OK} && customCanonical.out == canonical.out);
    const auto ordered = Ps4FilterRun(true, {Ps4CustomFilter(1, 1, 1000.0f)}, 48000, true);
    const auto bypassed = Ps4FilterRun(true, {Ps4CustomFilter(1, 1, 1000.0f), Ps4CustomFilter(1, 0, 1000.0f)}, 48000, true);
    Require(ordered.codes == std::vector<int>{SCE_NGS2_OK});
    Require(bypassed.codes == std::vector<int>({SCE_NGS2_OK, SCE_NGS2_OK}));
    constexpr std::size_t firstPcmFrame = 3;
    Require(none[firstPcmFrame] > 0.0f);
    const auto onset = std::find_if(bypassed.out.begin(), bypassed.out.end(), [](float sample) { return sample > 0.0f; });
    Require(onset != bypassed.out.end());
    Require(std::abs(bypassed.out.back() - 0.25f) < 0.0001f);
    const float orderedStep = ordered.out[onset - bypassed.out.begin()] / *onset;
    const float referenceStep = canonical.out[firstPcmFrame] / none[firstPcmFrame];
    Require(std::abs(orderedStep - referenceStep) < 0.0001f);
    Require(std::abs(ordered.out.back() - bypassed.out.back()) < 0.005f);
    Require(Ps4FilterRun(true, {}).out == none);
    for (std::size_t size = 0x10; size <= 0x40; size += 4) {
        if (size == 0x28 || size == 0x30) continue;
        const auto run = Ps4FilterRun(true, {Ps4CustomFilter(0, 1, 1000.0f, size)});
        Require(run.codes.back() == badSize && run.out == none);
    }
    for (const std::uint32_t index : {1u, 2u}) {
        for (const std::size_t size : {0x28, 0x30}) {
            const auto run = Ps4FilterRun(true, {Ps4CustomFilter(index, 1, 1000.0f, size)});
            Require(run.codes.back() == badId && run.out == none);
        }
    }
    for (const std::uint32_t type : {2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u}) {
        const auto run = Ps4FilterRun(true, {Ps4CustomFilter(0, type, 1000.0f)});
        Require(run.codes.back() == SCE_NGS2_OK && run.out != none && run.out == Ps4FilterRun(false, {Ps4SamplerFilter(0, 1, type, 1000.0f)}).out);
    }
    for (const std::uint32_t type : {11u, 12u, 255u, 0xFFFFFFFFu}) {
        Require(Ps4FilterRun(true, {Ps4CustomFilter(0, type, 1000.0f)}).out == none);
        Require(Ps4FilterRun(true, {Ps4CustomFilter(0, 1, 1000.0f), Ps4CustomFilter(0, type, 1000.0f)}).out == none);
    }
    Require(Ps4FilterRun(true, {Ps4CustomFilter(0, 1, 1000.0f), Ps4CustomFilter(0, 1, 1000.0f, 0x2C)}).out == canonical.out);
    const auto ps5Custom = Ps4FilterRun(true, {Ps5CustomFilter(0, 1, 1000.0f)});
    Require(ps5Custom.codes == std::vector<int>{SCE_NGS2_OK} && ps5Custom.out == canonical.out);
    Require(Ps4FilterRun(true, {Ps5CustomFilter(0, 9, 1000.0f)}).out == Ps4FilterRun(false, {Ps4SamplerFilter(0, 1, 9, 1000.0f)}).out);
    Require(Ps4FilterRun(true, {Ps5CustomFilter(1, 1, 1000.0f)}).codes.back() == badId);
    Require(Ps4FilterRun(true, {Ps4CustomFilter(0, 1, 1000.0f), Ps5CustomFilter(0, 0, 1000.0f)}).out == none);
    Require(Ps4FilterRun(true, {Ps4CustomFilter(0, 1, 1000.0f), Ps4CustomFilter(1, 0, 1000.0f)}).out == canonical.out);
    for (std::uint32_t type = 1; type <= 10; ++type) {
        const auto atFc = [&](float fc) { return Ps4FilterRun(true, {Ps4CustomFilter(0, type, fc)}).out; };
        Require(atFc(0.0f) == atFc(48.0f) && atFc(10.0f) == atFc(48.0f) && atFc(48.1f) != atFc(48.0f));
    }

    {
        const auto system = CreateSystem();
        Ngs2CustomSubmixerRackOption option{};
        auto& custom = option.custom_rack_option;
        custom.rack_option.size = sizeof(option);
        custom.rack_option.max_grain_samples = 512;
        custom.rack_option.max_voices = 1;
        custom.rack_option.max_matrices = 1;
        custom.rack_option.max_ports = 1;
        custom.num_buffers = 1;
        custom.state_size = 16;
        custom.num_modules = 1;
        custom.module[0].module_id = SCE_NGS2_CUSTOM_MODULE_ID_FILTER;
        custom.port[0].source_buffer_id = 0;
        option.max_channels = 8;
        option.max_inputs = 1;
        Ngs2ContextBufferInfo query{};
        Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, &custom.rack_option, &query) == SCE_NGS2_OK);
        const auto info = Buffer(query);
        uintptr_t rack = 0;
        Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER, &custom.rack_option, &info, &rack) == SCE_NGS2_OK);
        const auto voice = Voice(rack);
        Control(voice, SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP, Ngs2CustomSubmixerVoiceSetupParam{{}, 1, 1, 0, 0});
        const auto send = [&](std::uint32_t index, std::uint32_t type) {
            const auto raw = Ps4CustomFilter(index, type, 1000.0f);
            return sceNgs2VoiceControl(voice, reinterpret_cast<const Ngs2VoiceParamHeader*>(raw.data()));
        };
        for (const std::uint32_t type : {0u, 11u, 12u, 255u, 0xFFFFFFFFu}) Require(send(0, type) == SCE_NGS2_OK);
        for (const std::uint32_t type : {0u, 1u, 11u}) Require(send(1, type) == badId && send(2, type) == badId);
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }

    Require(Ps4FilterRun(true, {Ps4SamplerFilter(0, 1, 1, 1000.0f)}).codes == std::vector<int>{badId});
    for (const std::size_t size : {0x20, 0x28, 0x30, 0x38}) {
        Require(Ps4FilterRun(false, {Ps4CustomFilter(0, 1, 1000.0f, size)}).codes == std::vector<int>{badId});
        Require(Ps4FilterRun(true, {Ps4SamplerFilter(0, 1, 1, 1000.0f, size)}).codes == std::vector<int>{badId});
    }
    Require(Ps4FilterRun(false, {Ps4CustomFilter(0, 1, 1000.0f)}).codes == std::vector<int>{badId});
    Require(Ps4FilterRun(true, {Ps4SamplerFilter(0, 1, 1, 1000.0f)}).out == none && Ps4FilterRun(false, {Ps4CustomFilter(0, 1, 1000.0f)}).out == none);
}

static std::uintptr_t nestedRenderSystem = 0;
static int nestedRenderCalls = 0;
static void APS5_VABI OnBlockNestedRender(const Ngs2VoiceCallbackInfo* info) {
    if ((info->flag & SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END) == 0 || nestedRenderCalls != 0) return;
    ++nestedRenderCalls;
    std::vector<float> nestedOut(Grain, -1.0f);
    const Ngs2RenderBufferInfo buf{nestedOut.data(), nestedOut.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
    Require(sceNgs2SystemRender(nestedRenderSystem, &buf, 1) == SCE_NGS2_OK);
}

static void TestRenderScratchAndChunkedPcm() {
    const auto firstBuf = usedBuffers;
    {
        const auto system = CreateSystem();
        const auto sampRack = CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER);
        Ngs2SubmixerRackOption subOpt{};
        subOpt.rack_option.size = sizeof(subOpt);
        subOpt.rack_option.max_grain_samples = 512;
        subOpt.rack_option.max_voices = 4;
        subOpt.rack_option.max_matrices = 1;
        subOpt.rack_option.max_ports = 4;
        subOpt.max_channels = 2;
        subOpt.max_inputs = 2;
        subOpt.num_peak_meter_blocks = 8;
        Ngs2ContextBufferInfo subQuery{};
        Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_SUBMIXER, &subOpt.rack_option, &subQuery) == SCE_NGS2_OK);
        const auto subBuffer = Buffer(subQuery);
        std::uintptr_t subRack = 0;
        Require(TestRackCreate(system, SCE_NGS2_RACK_ID_SUBMIXER, &subOpt.rack_option, &subBuffer, &subRack) == SCE_NGS2_OK);
        const auto master = Mastering(system, 2);

        std::vector<std::int16_t> pcm(Grain * 4);
        for (std::size_t i = 0; i < pcm.size(); ++i) pcm[i] = static_cast<std::int16_t>((i & 1u) == 0 ? 4096 : -2048);
        const Ngs2WaveformBlock block{0, pcm.size() * sizeof(std::int16_t), UINT32_MAX, 0, static_cast<std::uint32_t>(pcm.size() / 2), 0, 1};

        std::array<std::uintptr_t, 4> subs{};
        for (std::size_t i = 0; i < subs.size(); ++i) {
            Require(sceNgs2RackGetVoiceHandle(subRack, static_cast<std::uint32_t>(i), &subs[i]) == SCE_NGS2_OK);
            Control(subs[i], SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, 2, 0});
            Control(subs[i], SCE_NGS2_VOICE_PARAM_PATCH, Ngs2VoicePatchParam{{}, 0, 0, master});
            Control(subs[i], SCE_NGS2_VOICE_PARAM_PORT_VOLUME, Ngs2VoicePortVolumeParam{{}, 0, 0.25f});
            Event(subs[i], SCE_NGS2_VOICE_EVENT_PLAY);
        }
        for (std::uint32_t i = 0; i < 16; ++i) {
            std::uintptr_t v = 0;
            Require(sceNgs2RackGetVoiceHandle(sampRack, i, &v) == SCE_NGS2_OK);
            Control(v, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 2, 48000, 0, 0, 0}});
            Control(v, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), 0, 1, &block});
            Control(v, SCE_NGS2_VOICE_PARAM_PATCH, Ngs2VoicePatchParam{{}, 0, 0, subs[i % subs.size()]});
            Control(v, SCE_NGS2_VOICE_PARAM_PORT_VOLUME, Ngs2VoicePortVolumeParam{{}, 0, 0.125f});
            if (i == 0) {
                Control(v, SCE_NGS2_VOICE_PARAM_PATCH, Ngs2VoicePatchParam{{}, 1, 0, subs[0]});
                Control(v, SCE_NGS2_VOICE_PARAM_PORT_VOLUME, Ngs2VoicePortVolumeParam{{}, 1, 0.125f});
            }
            Event(v, SCE_NGS2_VOICE_EVENT_PLAY);
        }

        std::vector<float> out0(Grain * 2, 9.0f);
        std::vector<float> out1(Grain * 2, 9.0f);
        const std::array<Ngs2RenderBufferInfo, 2> infos{{
            {out0.data(), out0.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 2},
            {out1.data(), out1.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 2},
        }};
        for (int grainIndex = 0; grainIndex < 4; ++grainIndex) {
            std::fill(out1.begin(), out1.end(), 9.0f);
            Require(sceNgs2SystemRender(system, infos.data(), 2) == SCE_NGS2_OK);
            for (const float s : out1) Require(s == 0.0f);
        }
        const float expectedL = 17.0f * (4096.0f / 32768.0f) * 0.125f * 0.25f;
        const float expectedR = 17.0f * (-2048.0f / 32768.0f) * 0.125f * 0.25f;
        for (std::uint32_t i = 0; i < Grain; ++i) {
            Require(std::abs(out0[i * 2] - expectedL) < 1e-5f);
            Require(std::abs(out0[i * 2 + 1] - expectedR) < 1e-5f);
        }
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }

    {
        const auto system = CreateSystem();
        const auto master = Mastering(system, 1);
        const auto sampRack = CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER);
        const auto voice = Voice(sampRack);
        Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1, 48000, 0, 0, 0}});
        std::vector<std::int16_t> pcm(Grain * 2, 8192);
        const std::array<Ngs2WaveformBlock, 2> blocks{{
            {0, pcm.size() * sizeof(std::int16_t), 1, Grain + 10, Grain - 10, 0, 0x11},
            {0, 0, 1, 0, Grain + 32, 0, 0x22},
        }};
        Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), SCE_NGS2_WAVEFORM_BLOCKS_FLAG_CONTINUE, 1, &blocks[0]});
        Control(voice, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcm.data(), SCE_NGS2_WAVEFORM_BLOCKS_FLAG_SILENCE, 1, &blocks[1]});
        Patch(voice, master);
        Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);

        std::vector<float> out(Grain, 0.0f);
        const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        Ngs2SamplerVoiceState state{};
        Require(sceNgs2VoiceGetState(voice, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
        Require(state.num_decoded_samples == 0 && state.decoded_data_size == Grain * sizeof(std::int16_t));
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        Require(sceNgs2VoiceGetState(voice, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
        Require(state.num_decoded_samples == Grain - 10);
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        Require(sceNgs2VoiceGetState(voice, &state.voice_state, sizeof(state)) == SCE_NGS2_OK);
        Require(state.num_decoded_samples == Grain - 10 + Grain && state.waveform_data == nullptr);
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }

    {
        const auto system = CreateSystem();
        const auto master = Mastering(system, 1);
        const auto sub = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER));
        Control(sub, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, 1, 0});
        Patch(sub, master);
        Ngs2SubmixerVoiceCompressorParam comp{};
        comp.flags = 0;
        comp.threshold = 0.25f;
        comp.ratio = 0.25f;
        comp.attack_time = 0.2f;
        comp.release_time = 0.2f;
        comp.knee = 0.0f;
        comp.level = 1.0f;
        Control(sub, SCE_NGS2_SUBMIXER_VOICE_PARAM_COMPRESSOR, comp);
        Event(sub, SCE_NGS2_VOICE_EVENT_PLAY);

        std::vector<std::int16_t> loud(Grain * 8, 24576);
        const auto voice = Sampler(system, loud, UINT32_MAX);
        Patch(voice, sub);
        Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);

        std::vector<float> slowOut(Grain, 0.0f);
        const Ngs2RenderBufferInfo slowInfo{slowOut.data(), slowOut.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
        Require(sceNgs2SystemRender(system, &slowInfo, 1) == SCE_NGS2_OK);
        const float afterSlow = slowOut.back();

        comp.attack_time = 0.001f;
        Control(sub, SCE_NGS2_SUBMIXER_VOICE_PARAM_COMPRESSOR, comp);
        std::vector<float> fastOut(Grain, 0.0f);
        const Ngs2RenderBufferInfo fastInfo{fastOut.data(), fastOut.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
        Require(sceNgs2SystemRender(system, &fastInfo, 1) == SCE_NGS2_OK);
        Require(fastOut.back() < afterSlow - 0.1f);
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }

    {
        const auto system = CreateSystem();
        const auto master = Mastering(system, 1);
        std::vector<std::int16_t> pcm(Grain, 4096);
        const auto voice = Sampler(system, pcm, 1);
        nestedRenderSystem = system;
        nestedRenderCalls = 0;
        Control(voice, SCE_NGS2_VOICE_PARAM_CALLBACK, Ngs2VoiceCallbackParam{{}, OnBlockNestedRender, 0, SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END, 0});
        Patch(voice, master);
        Event(voice, SCE_NGS2_VOICE_EVENT_PLAY);

        std::vector<float> out(Grain, 0.0f);
        const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1};
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        Require(nestedRenderCalls == 1);
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        nestedRenderSystem = 0;
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }

    {
        const auto system = CreateSystem();
        const auto master = Mastering(system, 2);
        const auto rackA = CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER);
        const auto rackB = CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER);
        const auto voiceA = Voice(rackA);
        const auto voiceB = Voice(rackB);
        std::vector<std::int16_t> pcmA(Grain * 4 * 2, 8192);
        std::vector<std::int16_t> pcmB(Grain * 4 * 2, 4096);
        const Ngs2WaveformBlock blockA{0, pcmA.size() * sizeof(std::int16_t), UINT32_MAX, 0, Grain * 4, 0, 1};
        const Ngs2WaveformBlock blockB{0, pcmB.size() * sizeof(std::int16_t), UINT32_MAX, 0, Grain * 4, 0, 2};
        Control(voiceA, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 2, 48000, 0, 0, 0}});
        Control(voiceA, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcmA.data(), 0, 1, &blockA});
        Patch(voiceA, master);
        Event(voiceA, SCE_NGS2_VOICE_EVENT_PLAY);
        Control(voiceB, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 2, 48000, 0, 0, 0}});
        Control(voiceB, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, pcmB.data(), 0, 1, &blockB});
        Patch(voiceB, master);
        Event(voiceB, SCE_NGS2_VOICE_EVENT_PLAY);

        std::vector<float> out(Grain * 2, 0.0f);
        const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(float), SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 2};
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        Require(Near(out[20], 0.375f));

        Control(voiceB, SCE_NGS2_VOICE_PARAM_PATCH, Ngs2VoicePatchParam{{}, 0, 0, 0});
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        Require(Near(out[20], 0.25f));

        Require(sceNgs2RackDestroy(rackA, nullptr) == SCE_NGS2_OK);
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        Require(Near(out[20], 0.0f));
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }

    {
        const auto system = CreateSystem();
        const auto master = Mastering(system, 2);
        const auto sub = Voice(CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER));
        Control(sub, SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP, Ngs2SubmixerVoiceSetupParam{{}, 2, 0});
        Patch(sub, master);
        Ngs2SubmixerVoiceCompressorParam comp{};
        comp.flags = 0;
        comp.threshold = 0.2f;
        comp.ratio = 0.25f;
        comp.attack_time = 0.005f;
        comp.release_time = 0.05f;
        comp.knee = 0.0f;
        comp.level = 1.0f;
        Control(sub, SCE_NGS2_SUBMIXER_VOICE_PARAM_COMPRESSOR, comp);
        Event(sub, SCE_NGS2_VOICE_EVENT_PLAY);

        const auto rack = CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER);
        const auto voiceF32 = Voice(rack);
        uintptr_t voiceU8 = 0;
        Require(sceNgs2RackGetVoiceHandle(rack, 1, &voiceU8) == SCE_NGS2_OK && voiceU8 != 0);
        std::vector<float> f32Data((Grain * 2 + 5) * 2);
        for (std::size_t i = 0; i < Grain * 2 + 5; ++i) {
            f32Data[i * 2] = 0.4f;
            f32Data[i * 2 + 1] = -0.4f;
        }
        const Ngs2WaveformBlock f32Block{0, f32Data.size() * sizeof(float), UINT32_MAX, 0, Grain * 2 + 5, 0, 1};
        Control(voiceF32, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 2, 48000, 0, 0, 0}});
        Control(voiceF32, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, f32Data.data(), 0, 1, &f32Block});
        Control(voiceF32, SCE_NGS2_SAMPLER_VOICE_PARAM_PITCH, Ngs2SamplerVoicePitchParam{{}, 1.25f});
        Patch(voiceF32, sub);
        Event(voiceF32, SCE_NGS2_VOICE_EVENT_PLAY);

        std::vector<std::uint8_t> u8Data((Grain + 3) * 2);
        for (std::size_t i = 0; i < Grain + 3; ++i) {
            u8Data[i * 2] = 192;
            u8Data[i * 2 + 1] = 64;
        }
        const Ngs2WaveformBlock u8Block{0, u8Data.size(), UINT32_MAX, 0, Grain + 3, 0, 2};
        Control(voiceU8, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_U8, 2, 48000, 0, 0, 0}});
        Control(voiceU8, SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS, Ngs2SamplerVoiceWaveformBlocksParam{{}, u8Data.data(), 0, 1, &u8Block});
        Patch(voiceU8, sub);
        Event(voiceU8, SCE_NGS2_VOICE_EVENT_PLAY);

        std::vector<std::int16_t> out(Grain * 2, 0);
        const Ngs2RenderBufferInfo info{out.data(), out.size() * sizeof(std::int16_t), SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 2};
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        Require(sceNgs2SystemRender(system, &info, 1) == SCE_NGS2_OK);
        const float attack = std::exp(-1.0f / static_cast<float>(static_cast<std::int32_t>(0.005f * 48000.0f)));
        const float target = (0.2f + (0.9f - 0.2f) * 0.25f) / 0.9f;
        float expectedGain = 1.0f;
        for (std::uint32_t i = 0; i < Grain; ++i) expectedGain = attack * expectedGain + (1.0f - attack) * target;
        for (std::uint32_t i = 0; i < Grain; ++i) {
            expectedGain = attack * expectedGain + (1.0f - attack) * target;
            if (i >= 8) {
                Require(out[i * 2] > 0 && out[i * 2 + 1] < 0);
                Require(std::abs(static_cast<int>(out[i * 2]) + static_cast<int>(out[i * 2 + 1])) <= 1);
            }
            if (i == 32 || i == 128 || i == Grain - 1) {
                const int expected = static_cast<int>(0.9f * expectedGain * 32767.0f);
                Require(std::abs(static_cast<int>(out[i * 2]) - expected) <= 1);
                Require(std::abs(static_cast<int>(out[i * 2 + 1]) + expected) <= 1);
            }
        }
        Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    }
    ResetBuffers(firstBuf);
}

int main() {
    Require(std::atexit(RenderAfterStaticTeardown) == 0);
    TestErrorsAndInfo();
    if (Ps4Library) {
        Ps4CustomFilterRun(0);
        Ps4CustomFilterRun(1);
        Ps4SamplerFilterRun(0, 1);
        Ps4SamplerFilterRun(1, 1);
        Ps4SamplerFilterRun(0, 0);
        TestPs4FilterParams();
    }
    TestPcmBlockEnd();
    TestPatchToRackHandle();
    TestPan();
    TestPanExplicitAnglesAndNanDistance();
    TestPitchAndRepeat();
    TestPeakMeter();
    TestPeakMeterHistory();
    TestClosedWaveformCode();
    TestSubmixerMatrix();
    TestReverb();
    TestReverbSetup();
    TestReverbConversion();
    TestSampleRate();

    TestMasteringGainClampedLikePs5();

    TestSystemOptionFlags();

    if (!Ps4Library) {
        TestTwoVoiceGainOrder();
        TestStandardMasteringGainRamp();
        TestStandardMasteringGainAfterCallback();
        TestMasteringGainAfterRemap();
        TestDefaultMapLikePs5();
        TestStandardMasteringVoiceState();
    }
    else {
        TestDefaultMapLikePs4();
        TestOddChannelCountsLikePs4();
    }

    TestUserData();
    TestPcmCallbackReset();
    TestPcmCallbackRefill();
    TestPcmCallbackSetup();
    TestSetupClearsCallback();

    TestPortVolumeRampLikePs5();
    TestPortMatrixLevelRampLikePs5();
    TestPortGainRampResetsLikePs5();
    if (!Ps4Library) {
        TestSamplerResumeAfterPause();
        TestResumeFromEarlierRackCallback();
    }
    TestPortGainRampFromZeroLikePs5();
    TestPortGainFusedSumLikePs5();
    TestMutedPatchCycleRenders();
    TestMutedPatchAfterGainReset();

    TestMasteringGain();
    if (!Ps4Library) {
        TestMasteringEffectParams();
        TestMasteringLfe();
        TestMasteringLimiter();
    }
    TestMatrixLevelClamp();

    if (!Ps4Library) TestPortVolumeClampedLikePs5();
    else TestPortVolumeRangeLikePs4();

    TestStereoIntoSurround();
    TestLock();
    TestRackLockLeavesQueries();
    TestVoiceCallbackLeavesQueries();
    TestRackLockWaitsForRender();
    TestCallbacksLockEachOthersSystem();
    TestRackLocksAcrossSystemsAndRender();
    TestRackDestroyWaitsForLock();
    TestDestroyDuringOwnRenderThrows();
    TestRackCreateDuringVoiceCallback();

    TestI16RenderConversionLikePs5();

    TestDefaultChannelMap();
    if (!Ps4Library) TestOddChannelPortMaps();
    if (!Ps4Library) TestOddCountMasteringStage();
    TestUnsetMatrix();
    TestRenderCapacity<float>(SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 1);
    TestRenderCapacity<float>(SCE_NGS2_WAVEFORM_TYPE_PCM_F32L, 2);
    TestRenderCapacity<std::int16_t>(SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 1);
    TestRenderCapacity<std::int16_t>(SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 2);
    TestRenderBufferCount();
    TestRenderBufferTypeValidation();
    TestRenderBufferTypeBeforeNull();
    TestRenderBufferNull();
    TestRenderRefusedDoesNotRender();
    TestRenderBigEndianThrows();
    TestSilentRenderValidation();
    TestAllocator();
    TestCustomSamplerRackWithoutWaveformBlocks();
    TestRenderScratchAndChunkedPcm();
    exitSystem = CreateSystem();
    return 0;
}
