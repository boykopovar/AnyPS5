#ifndef CORE_LIBS_PRX_LIBSCENGS2_INCLUDE_NGS2TYPES_HPP
#define CORE_LIBS_PRX_LIBSCENGS2_INCLUDE_NGS2TYPES_HPP

#include <cstddef>
#include <cstdint>

#include "prx/libc/include/general/VabiMacros.hpp"

static constexpr int SCE_NGS2_OK = 0;
static constexpr int SCE_NGS2_ERROR_INVALID_OUT_ADDRESS = static_cast<int>(0x804A8010);
static constexpr int SCE_NGS2_ERROR_INVALID_OUT_SIZE = static_cast<int>(0x804A8011);
static constexpr int SCE_NGS2_ERROR_INVALID_BUFFER_INFO = static_cast<int>(0x804A8020);
static constexpr int SCE_NGS2_ERROR_INVALID_BUFFER_ALLOCATOR = static_cast<int>(0x804A8023);
static constexpr int SCE_NGS2_ERROR_INVALID_SAMPLE_RATE = static_cast<int>(0x804A8051);
static constexpr int SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE = static_cast<int>(0x804A8201);
static constexpr int SCE_NGS2_ERROR_INVALID_RACK_HANDLE = static_cast<int>(0x804A8202);
static constexpr int SCE_NGS2_ERROR_INVALID_WAVEFORM_TYPE = static_cast<int>(0x804A8050);
static constexpr int SCE_NGS2_ERROR_INVALID_RENDER_BUFFER = static_cast<int>(0x804A8251);
static constexpr int SCE_NGS2_ERROR_INVALID_NUM_RENDER_BUFFERS = static_cast<int>(0x804A830B);
static constexpr int SCE_NGS2_ERROR_INVALID_VOICE_INDEX = static_cast<int>(0x804A8305);
static constexpr int SCE_NGS2_ERROR_INVALID_NUM_GRAIN_SAMPLES = static_cast<int>(0x804A8310);
static constexpr int SCE_NGS2_ERROR_INVALID_MAX_GRAIN_SAMPLES = static_cast<int>(0x804A8311);
static constexpr int SCE_NGS2_ERROR_INVALID_WAVEFORM_DATA = static_cast<int>(0x804A8430);
static constexpr int SCE_NGS2_ERROR_INVALID_WAVEFORM_FORMAT = static_cast<int>(0x804A8431);
static constexpr int SCE_NGS2_ERROR_UNKNOWN_WAVEFORM_FORMAT = static_cast<int>(0x804A8432);
static constexpr int SCE_NGS2_ERROR_INVALID_PAN_UNIT_ANGLE = static_cast<int>(0x804A8450);
static constexpr int SCE_NGS2_ERROR_INVALID_PAN_SPEAKER = static_cast<int>(0x804A8451);
static constexpr int SCE_NGS2_ERROR_INVALID_PAN_MATRIX_FORMAT = static_cast<int>(0x804A8452);
static constexpr int SCE_NGS2_ERROR_INVALID_PAN_WORK = static_cast<int>(0x804A8453);
static constexpr int SCE_NGS2_ERROR_INVALID_PAN_PARAM = static_cast<int>(0x804A8454);
static constexpr int SCE_NGS2_ERROR_INVALID_VOICE_HANDLE = static_cast<int>(0x804A8203);
static constexpr int SCE_NGS2_ERROR_PS4_INVALID_VOICE_HANDLE = static_cast<int>(0x804A0300);
static constexpr int SCE_NGS2_ERROR_PS4_INVALID_STATE_SIZE = static_cast<int>(0x804A0054);
static constexpr int SCE_NGS2_ERROR_PS4_INVALID_NUM_CHANNELS = static_cast<int>(0x804A0052);
static constexpr int SCE_NGS2_ERROR_PS4_INVALID_VOICE_CONTROL_ID = static_cast<int>(0x804A0308);
static constexpr int SCE_NGS2_ERROR_PS4_INVALID_VOICE_CONTROL_SIZE = static_cast<int>(0x804A030A);
static constexpr int SCE_NGS2_ERROR_PS4_INVALID_FILTER_INDEX = static_cast<int>(0x804A0600);
static constexpr int SCE_NGS2_ERROR_PS4_INVALID_FILTER_LOCATION = static_cast<int>(0x804A0602);
static constexpr int SCE_NGS2_ERROR_PS4_INVALID_NUM_WAVEFORM_BLOCKS = static_cast<int>(0x804A0151);
static constexpr int SCE_NGS2_ERROR_INVALID_VOICE_ACCESS = static_cast<int>(0x804A8351);
static constexpr int SCE_NGS2_ERROR_INVALID_PEAK_METER_BLOCKS = static_cast<int>(0x804A8092);
static constexpr int SCE_NGS2_ERROR_INVALID_PEAK_METER_MODE = static_cast<int>(0x804A8093);
static constexpr int SCE_NGS2_ERROR_FULL_WAVEFORM_BLOCKS = static_cast<int>(0x804A8054);
static constexpr int SCE_NGS2_ERROR_INVALID_VOICE_OUTPUT_INDEX = static_cast<int>(0x804A8357);
static constexpr int SCE_NGS2_ERROR_NULL_PARAM_LIST = static_cast<int>(0x804A8360);
static constexpr int SCE_NGS2_ERROR_INVALID_PARAM_ID = static_cast<int>(0x804A835A);
static constexpr int SCE_NGS2_ERROR_INVALID_VOICE_CONTROL_SIZE = static_cast<int>(0x804A8361);
static constexpr int SCE_NGS2_ERROR_INVALID_VOICE_CONTROL_ID = static_cast<int>(0x804A8362);
static constexpr int SCE_NGS2_ERROR_INVALID_GEOM_LISTENER_ADDRESS = static_cast<int>(0x804A8461);
static constexpr int SCE_NGS2_ERROR_INVALID_GEOM_FLAG = static_cast<int>(0x804A8463);
static constexpr int SCE_NGS2_ERROR_INVALID_OPTION_SIZE = static_cast<int>(0x804A8013);
static constexpr int SCE_NGS2_ERROR_INVALID_NUM_CHANNELS = static_cast<int>(0x804A8052);
static constexpr int SCE_NGS2_ERROR_INVALID_DELAY_TYPE = static_cast<int>(0x804A8095);
static constexpr int SCE_NGS2_ERROR_INVALID_DELAY_MAX_TAPS = static_cast<int>(0x804A8096);
static constexpr int SCE_NGS2_ERROR_INVALID_DELAY_MAX_LENGTH = static_cast<int>(0x804A8097);
static constexpr int SCE_NGS2_ERROR_INVALID_FILTER_TYPE = static_cast<int>(0x804A8060);
static constexpr int SCE_NGS2_ERROR_INVALID_PITCH_SHIFT_OPTION = static_cast<int>(0x804A8098);
static constexpr int SCE_NGS2_ERROR_INVALID_REVERB_OPTION = static_cast<int>(0x804A8099);
static constexpr int SCE_NGS2_ERROR_INVALID_NUM_WAVEFORM_BLOCKS = static_cast<int>(0x804A8053);
static constexpr int SCE_NGS2_ERROR_INVALID_STATE_OFFSET = static_cast<int>(0x804A8301);
static constexpr int SCE_NGS2_ERROR_INVALID_STATE_SIZE = static_cast<int>(0x804A8302);
static constexpr int SCE_NGS2_ERROR_INVALID_MAX_VOICES = static_cast<int>(0x804A8309);
static constexpr int SCE_NGS2_ERROR_INVALID_BUFFER_INDEX = static_cast<int>(0x804A8306);
static constexpr int SCE_NGS2_ERROR_INVALID_MODULE_LOCATION = static_cast<int>(0x804A8308);
static constexpr int SCE_NGS2_ERROR_INVALID_NUM_BUFFERS = static_cast<int>(0x804A830B);
static constexpr int SCE_NGS2_ERROR_INVALID_MAX_INPUTS = static_cast<int>(0x804A830D);
static constexpr int SCE_NGS2_ERROR_INVALID_MAX_PORTS = static_cast<int>(0x804A830E);
static constexpr int SCE_NGS2_ERROR_INVALID_MAX_MATRICES = static_cast<int>(0x804A830F);

static constexpr std::uint32_t SCE_NGS2_RACK_ID_SAMPLER = 0x1000;
static constexpr std::uint32_t SCE_NGS2_RACK_ID_SUBMIXER = 0x2000;
static constexpr std::uint32_t SCE_NGS2_RACK_ID_REVERB = 0x2001;
static constexpr std::uint32_t SCE_NGS2_RACK_ID_MASTERING = 0x3000;
static constexpr std::uint32_t SCE_NGS2_RACK_ID_CUSTOM_SAMPLER = 0x4001;
static constexpr std::uint32_t SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER = 0x4002;
static constexpr std::uint32_t SCE_NGS2_RACK_ID_CUSTOM_MASTERING = 0x4003;

static constexpr std::uint32_t SCE_NGS2_WAVEFORM_TYPE_PCM_U8 = 0x11;
static constexpr std::uint32_t SCE_NGS2_WAVEFORM_TYPE_PCM_I16L = 0x12;
static constexpr std::uint32_t SCE_NGS2_WAVEFORM_TYPE_PCM_I16B = 0x13;
static constexpr std::uint32_t SCE_NGS2_WAVEFORM_TYPE_PCM_I24L = 0x14;
static constexpr std::uint32_t SCE_NGS2_WAVEFORM_TYPE_PCM_I32L = 0x16;
static constexpr std::uint32_t SCE_NGS2_WAVEFORM_TYPE_PCM_F32L = 0x18;
static constexpr std::uint32_t SCE_NGS2_WAVEFORM_TYPE_PCM_F32B = 0x19;
static constexpr std::uint32_t SCE_NGS2_WAVEFORM_TYPE_PCM_F64L = 0x1a;
static constexpr std::uint32_t SCE_NGS2_WAVEFORM_TYPE_VAG = 0x1c;
static constexpr std::uint32_t SCE_NGS2_WAVEFORM_TYPE_ATRAC9 = 0x40;

static constexpr std::uint32_t SCE_NGS2_VOICE_EVENT_PLAY = 1;
static constexpr std::uint32_t SCE_NGS2_VOICE_EVENT_STOP = 2;
static constexpr std::uint32_t SCE_NGS2_VOICE_EVENT_STOP_IMM = 4;
static constexpr std::uint32_t SCE_NGS2_VOICE_EVENT_KILL = 8;
static constexpr std::uint32_t SCE_NGS2_VOICE_EVENT_PAUSE = 16;
static constexpr std::uint32_t SCE_NGS2_VOICE_EVENT_RESUME = 32;

static constexpr std::uint32_t SCE_NGS2_VOICE_STATE_FLAG_INUSE = 1;
static constexpr std::uint32_t SCE_NGS2_VOICE_STATE_FLAG_PLAYING = 2;
static constexpr std::uint32_t SCE_NGS2_VOICE_STATE_FLAG_PAUSED = 4;
static constexpr std::uint32_t SCE_NGS2_VOICE_STATE_FLAG_STOPPED = 8;
static constexpr std::uint32_t SCE_NGS2_VOICE_STATE_FLAG_EMPTY = 0x20;

static constexpr std::uint32_t SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS = 0x0001;
static constexpr std::uint32_t SCE_NGS2_VOICE_PARAM_PORT_VOLUME = 0x0002;
static constexpr std::uint32_t SCE_NGS2_VOICE_PARAM_PORT_MATRIX = 0x0003;
static constexpr std::uint32_t SCE_NGS2_VOICE_PARAM_PORT_DELAY = 0x0004;
static constexpr std::uint32_t SCE_NGS2_VOICE_PARAM_PATCH = 0x0005;
static constexpr std::uint32_t SCE_NGS2_VOICE_PARAM_EVENT = 0x0006;
static constexpr std::uint32_t SCE_NGS2_VOICE_PARAM_CALLBACK = 0x0007;
static constexpr std::uint32_t SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP = 0x10000000;
static constexpr std::uint32_t SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS = 0x10000001;
static constexpr std::uint32_t SCE_NGS2_SAMPLER_VOICE_PARAM_EXIT_LOOP = 0x10000004;
static constexpr std::uint32_t SCE_NGS2_SAMPLER_VOICE_PARAM_PITCH = 0x10000005;
static constexpr std::uint32_t SCE_NGS2_SAMPLER_VOICE_PARAM_USER_FX = 0x10000008;
static constexpr std::uint32_t SCE_NGS2_SAMPLER_VOICE_PARAM_FILTER = 0x1000000a;
static constexpr std::uint32_t SCE_NGS2_SAMPLER_VOICE_PARAM_PEAK_METER = 0x10000009;
static constexpr std::uint32_t SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP = 0x20000000;
static constexpr std::uint32_t SCE_NGS2_SUBMIXER_VOICE_PARAM_COMPRESSOR = 0x20000002;
static constexpr std::uint32_t SCE_NGS2_SUBMIXER_VOICE_PARAM_USER_FX = 0x20000004;
static constexpr std::uint32_t SCE_NGS2_SUBMIXER_VOICE_PARAM_PEAK_METER = 0x20000005;
static constexpr std::uint32_t SCE_NGS2_SUBMIXER_VOICE_PARAM_FILTER = 0x20000006;
static constexpr std::uint32_t SCE_NGS2_REVERB_VOICE_PARAM_SETUP = 0x20010000;
static constexpr std::uint32_t SCE_NGS2_REVERB_VOICE_PARAM_I3DL2 = 0x20010001;
static constexpr std::uint32_t SCE_NGS2_MASTERING_VOICE_PARAM_SETUP = 0x30000000;
static constexpr std::uint32_t SCE_NGS2_MASTERING_VOICE_PARAM_LFE = 0x30000002;
static constexpr std::uint32_t SCE_NGS2_MASTERING_VOICE_PARAM_LIMITER = 0x30000003;
static constexpr std::uint32_t SCE_NGS2_MASTERING_VOICE_PARAM_GAIN = 0x30000004;
static constexpr std::uint32_t SCE_NGS2_MASTERING_VOICE_PARAM_OUTPUT = 0x30000005;
static constexpr std::uint32_t SCE_NGS2_MASTERING_VOICE_PARAM_PEAK_METER = 0x30000006;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_SETUP = 0x40010000;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS = 0x40010001;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_EXIT_LOOP = 0x40010004;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_PITCH = 0x40010005;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP = 0x40020000;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_SETUP = 0x40030000;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_GAIN = 0x40030004;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_OUTPUT = 0x40030005;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER = 0x40001300;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_VOICE_PARAM_REVERB = 0x40001b00;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_VOICE_PARAM_GAIN = 0x40001500;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_VOICE_PARAM_CHANNEL_MIXER = 0x40001700;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_VOICE_PARAM_PEAK_METER = 0x40001800;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX = 0x40001900;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_VOICE_PARAM_OUTPUT = 0x40001a00;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_VOICE_PARAM_DELAY = 0x40001d00;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 = 0x40001f00;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_VOICE_PARAM_PITCH_SHIFT = 0x40002000;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_VOICE_PARAM_CONVOLUTION = 0x40002300;

static constexpr std::uint32_t SCE_NGS2_CUSTOM_MAX_MODULES = 24;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_MAX_PORTS = 16;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_MAX_BUFFERS = 4;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_SUBMIXER_MAX_CHANNELS = 37;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_SUBMIXER_MAX_INPUTS = 2;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_SUBMIXER_MIN_STATE_SIZE = 16;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_REVERB_OPTION_SIZE = 12;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_PITCH_SHIFT_OPTION_SIZE = 8;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_PITCH_SHIFT_STATE_SIZE = 8;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_MASTERING_MIN_STATE_SIZE = 16;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_PEAK_METER_STATE_SIZE = 156;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_PEAK_METER_VOICE_STATE_SIZE = 172;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_MODULE_ID_FILTER = 0x13;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_MODULE_ID_GAIN = 0x15;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_MODULE_ID_CHANNEL_MIXER = 0x17;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_MODULE_ID_REVERB = 0x1b;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_MODULE_ID_PEAK_METER = 0x18;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_MODULE_ID_USER_FX = 0x19;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_MODULE_ID_OUTPUT = 0x1a;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_MODULE_ID_DELAY = 0x1d;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_MODULE_ID_USER_FX2 = 0x1f;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_MODULE_ID_PITCH_SHIFT = 0x20;
static constexpr std::uint32_t SCE_NGS2_CUSTOM_MODULE_ID_CONVOLUTION = 0x23;

static constexpr std::uint32_t SCE_NGS2_WAVEFORM_BLOCKS_FLAG_CONTINUE = 1;
static constexpr std::uint32_t SCE_NGS2_WAVEFORM_BLOCKS_FLAG_APPEND = 2;
static constexpr std::uint32_t SCE_NGS2_WAVEFORM_BLOCKS_FLAG_RESET = 4;
static constexpr std::uint32_t SCE_NGS2_WAVEFORM_BLOCKS_FLAG_SILENCE = 0x10;

static constexpr std::uint32_t SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END = 1;
static constexpr std::uint32_t SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_REPEAT = 2;

using Ngs2Handle = std::uintptr_t;

struct Ngs2ContextBufferInfo {
    void* host_buffer;
    std::size_t host_buffer_size;
    std::uintptr_t reserved[5];
    std::uintptr_t user_data;
};
static_assert(sizeof(Ngs2ContextBufferInfo) == 64);

using Ngs2BufferAllocHandler = std::int32_t (APS5_VABI *)(Ngs2ContextBufferInfo*);
using Ngs2BufferFreeHandler = std::int32_t (APS5_VABI *)(Ngs2ContextBufferInfo*);

struct Ngs2BufferAllocator {
    Ngs2BufferAllocHandler alloc_handler;
    Ngs2BufferFreeHandler free_handler;
    std::uintptr_t user_data;
};

using Ngs2JobHandler = void (APS5_VABI *)(void*, std::uint32_t);

struct Ngs2JobSchedulerOption {
    std::size_t size;
    std::uintptr_t user_data;
    std::int32_t (APS5_VABI *query_handler)(const Ngs2JobSchedulerOption*, std::uint32_t, Ngs2ContextBufferInfo*);
    std::int32_t (APS5_VABI *init_handler)(const Ngs2JobSchedulerOption*, std::uint32_t, Ngs2ContextBufferInfo*, std::uintptr_t*);
    std::int32_t (APS5_VABI *destroy_handler)(std::uintptr_t);
    std::int32_t (APS5_VABI *submit_handler)(std::uintptr_t, Ngs2JobHandler, void*, std::uint32_t);
    std::int32_t (APS5_VABI *flush_handler)(std::uintptr_t);
    std::int32_t (APS5_VABI *join_handler)(std::uintptr_t);
    std::uintptr_t reserved[4];
    std::uint32_t num_workers;
    std::uint32_t max_jobs;
    std::uintptr_t reserved_tail;
};
static_assert(sizeof(Ngs2JobSchedulerOption) == 112);

struct Ngs2SystemOption {
    std::size_t size;
    char name[64];
    std::uintptr_t job_scheduler_options[4];
    std::uint32_t flags;
    std::uint32_t max_grain_samples;
    std::uint32_t num_grain_samples;
    std::uint32_t sample_rate;
    std::uint32_t max_voice_channels;
    std::uint32_t reserved[5];
};
static_assert(sizeof(Ngs2SystemOption) == 144);

struct Ngs2SystemInfo {
    char name[64];
    Ngs2Handle system_handle;
    Ngs2ContextBufferInfo buffer_info;
    std::uint32_t uid;
    std::uint32_t min_grain_samples;
    std::uint32_t max_grain_samples;
    std::uint32_t state_flags;
    std::uint32_t rack_count;
    float last_render_ratio;
    std::int64_t last_render_tick;
    std::int64_t render_count;
    std::uint32_t sample_rate;
    std::uint32_t num_grain_samples;
};
static_assert(sizeof(Ngs2SystemInfo) == 184);

struct Ngs2RackOption {
    std::size_t size;
    char name[64];
    std::uint32_t flags;
    std::uint32_t max_grain_samples;
    std::uint32_t max_voices;
    std::uint32_t max_input_delay_blocks;
    std::uint32_t max_matrices;
    std::uint32_t max_ports;
    std::uint32_t max_voice_channels;
    std::uint32_t max_output_channels;
    std::uint32_t reserved[18];
};
static_assert(sizeof(Ngs2RackOption) == 176);

struct Ngs2SamplerRackOption {
    Ngs2RackOption rack_option;
    std::uint32_t max_channel_works;
    std::uint32_t max_codec_caches;
    std::uint32_t max_waveform_blocks;
    std::uint32_t max_envelope_points;
    std::uint32_t max_filters;
    std::uint32_t max_atrac9_decoders;
    std::uint32_t max_atrac9_channel_works;
    std::uint32_t max_ajm_atrac9_decoders;
    std::uint32_t num_peak_meter_blocks;
};

struct Ngs2SubmixerRackOption {
    Ngs2RackOption rack_option;
    std::uint32_t max_channels;
    std::uint32_t max_envelope_points;
    std::uint32_t max_filters;
    std::uint32_t max_inputs;
    std::uint32_t num_peak_meter_blocks;
};

struct Ngs2MasteringRackOption {
    Ngs2RackOption rack_option;
    std::uint32_t max_channels;
    std::uint32_t num_peak_meter_blocks;
};

struct Ngs2ReverbRackOption {
    Ngs2RackOption rack_option;
    std::uint32_t max_channels;
    std::uint32_t reverb_size;
};

struct Ngs2CustomModuleOption {
    std::uint32_t size;
};

struct Ngs2CustomDelayModuleOption {
    Ngs2CustomModuleOption custom_module_option;
    std::uint32_t type;
    std::uint32_t max_taps;
    float max_length;
    std::uint32_t reserved;
};
static_assert(sizeof(Ngs2CustomDelayModuleOption) == 20);

struct Ngs2UserFx2SetupContext {
    void* common;
    void* param;
    void* work;
    std::uintptr_t user_data;
    std::uint32_t max_voices;
    std::uint32_t voice_index;
    std::uint64_t reserved[4];
};
static_assert(sizeof(Ngs2UserFx2SetupContext) == 72);

struct Ngs2UserFxProcessContext {
    float** channel_data;
    std::uintptr_t user_data0;
    std::uintptr_t user_data1;
    std::uintptr_t user_data2;
    std::uint32_t flags;
    std::uint32_t num_channels;
    std::uint32_t num_grain_samples;
    std::uint32_t sample_rate;
};
static_assert(sizeof(Ngs2UserFxProcessContext) == 48);

using Ngs2UserFxProcessHandler = std::int32_t (APS5_VABI *)(Ngs2UserFxProcessContext*);

using Ngs2UserFx2CleanupContext = Ngs2UserFx2SetupContext;

struct Ngs2UserFx2ControlContext {
    const void* data;
    std::size_t data_size;
    void* common;
    void* param;
    std::uintptr_t user_data;
    std::uint64_t reserved[4];
};
static_assert(sizeof(Ngs2UserFx2ControlContext) == 72);

struct Ngs2UserFx2ProcessContext {
    float** channel_data;
    void* common;
    const void* param;
    void* work;
    void* state;
    std::uintptr_t user_data;
    std::uint32_t flags;
    std::uint32_t num_input_channels;
    std::uint32_t num_output_channels;
    std::uint32_t num_grain_samples;
    std::uint32_t sample_rate;
    std::uint32_t reserved;
    std::uint64_t reserved2[4];
};
static_assert(sizeof(Ngs2UserFx2ProcessContext) == 104);

using Ngs2UserFx2SetupHandler = std::int32_t (APS5_VABI *)(Ngs2UserFx2SetupContext*);
using Ngs2UserFx2CleanupHandler = std::int32_t (APS5_VABI *)(Ngs2UserFx2CleanupContext*);
using Ngs2UserFx2ControlHandler = std::int32_t (APS5_VABI *)(Ngs2UserFx2ControlContext*);
using Ngs2UserFx2ProcessHandler = std::int32_t (APS5_VABI *)(Ngs2UserFx2ProcessContext*);

struct Ngs2CustomUserFx2ModuleOption {
    Ngs2CustomModuleOption custom_module_option;
    Ngs2UserFx2SetupHandler setup_handler;
    Ngs2UserFx2CleanupHandler cleanup_handler;
    Ngs2UserFx2ControlHandler control_handler;
    Ngs2UserFx2ProcessHandler process_handler;
    std::size_t common_size;
    std::size_t param_size;
    std::size_t work_size;
    std::uintptr_t user_data;
};
static_assert(sizeof(Ngs2CustomUserFx2ModuleOption) == 72);

struct Ngs2CustomRackModuleInfo {
    const Ngs2CustomModuleOption* option;
    std::uint32_t module_id;
    std::uint32_t source_buffer_id;
    std::uint32_t extra_buffer_id;
    std::uint32_t dest_buffer_id;
    std::uint32_t state_offset;
    std::uint32_t state_size;
    std::uint32_t reserved;
    std::uint32_t reserved2;
};
static_assert(sizeof(Ngs2CustomRackModuleInfo) == 40);

struct Ngs2CustomModuleInfo {
    std::uint32_t module_id;
    std::uint32_t source_buffer_id;
    std::uint32_t extra_buffer_id;
    std::uint32_t dest_buffer_id;
    std::uint32_t state_offset;
    std::uint32_t state_size;
    std::uint32_t reserved;
    std::uint32_t reserved2;
};
static_assert(sizeof(Ngs2CustomModuleInfo) == 32);

struct Ngs2CustomRackPortInfo {
    std::uint32_t source_buffer_id;
    std::uint32_t reserved;
};

struct Ngs2CustomRackOption {
    Ngs2RackOption rack_option;
    std::uint32_t state_size;
    std::uint32_t num_buffers;
    std::uint32_t num_modules;
    std::uint32_t reserved;
    Ngs2CustomRackModuleInfo module[SCE_NGS2_CUSTOM_MAX_MODULES];
    Ngs2CustomRackPortInfo port[SCE_NGS2_CUSTOM_MAX_PORTS];
};
static_assert(sizeof(Ngs2CustomRackOption) == 1280);

struct Ngs2CustomSamplerRackOption {
    Ngs2CustomRackOption custom_rack_option;
    std::uint32_t max_channel_works;
    std::uint32_t max_waveform_blocks;
    std::uint32_t max_atrac9_decoders;
    std::uint32_t max_atrac9_channel_works;
    std::uint32_t max_ajm_atrac9_decoders;
    std::uint32_t max_codec_caches;
};
static_assert(sizeof(Ngs2CustomSamplerRackOption) == 1304);

struct Ngs2CustomSubmixerRackOption {
    Ngs2CustomRackOption custom_rack_option;
    std::uint32_t max_channels;
    std::uint32_t max_inputs;
};
static_assert(sizeof(Ngs2CustomSubmixerRackOption) == 1288);

using Ngs2CustomMasteringRackOption = Ngs2CustomSubmixerRackOption;

struct Ngs2RackInfo {
    char name[64];
    Ngs2Handle rack_handle;
    Ngs2ContextBufferInfo buffer_info;
    Ngs2Handle owner_system_handle;
    std::uint32_t type;
    std::uint32_t rack_id;
    std::uint32_t uid;
    std::uint32_t min_grain_samples;
    std::uint32_t max_grain_samples;
    std::uint32_t max_voices;
    std::uint32_t max_channel_works;
    std::uint32_t max_inputs;
    std::uint32_t max_matrices;
    std::uint32_t max_ports;
    std::uint32_t max_voice_channels;
    std::uint32_t max_output_channels;
    std::uint32_t num_modules;
    std::uint32_t num_buffers;
    std::uint32_t state_flags;
    float last_process_ratio;
    std::uint64_t last_processed_tick;
    std::uint64_t render_count;
    std::uint32_t active_voice_count;
    std::uint32_t active_channel_work_count;
};
static_assert(sizeof(Ngs2RackInfo) == 232);

struct Ngs2VoiceParamHeader {
    std::uint16_t size;
    std::int16_t next;
    std::uint32_t id;
};

struct Ngs2VoiceMatrixLevelsParam {
    Ngs2VoiceParamHeader header;
    std::uint32_t matrix_id;
    std::uint32_t num_levels;
    const float* levels;
};

struct Ngs2VoicePortVolumeParam {
    Ngs2VoiceParamHeader header;
    std::uint32_t port;
    float level;
};

struct Ngs2VoicePortMatrixParam {
    Ngs2VoiceParamHeader header;
    std::uint32_t port;
    std::int32_t matrix_id;
};

struct Ngs2VoicePortDelayParam {
    Ngs2VoiceParamHeader header;
    std::uint32_t port;
    std::uint32_t num_samples;
};

struct Ngs2SubmixerVoiceCompressorParam {
    Ngs2VoiceParamHeader header;
    std::uint32_t flags;
    float threshold;
    float ratio;
    float knee;
    float attack_time;
    float release_time;
    float level;
    std::uint32_t reserved;
};
static_assert(sizeof(Ngs2SubmixerVoiceCompressorParam) == 0x28);

struct Ngs2VoicePatchParam {
    Ngs2VoiceParamHeader header;
    std::uint32_t port;
    std::uint32_t dest_input_id;
    Ngs2Handle dest_handle;
};

struct Ngs2VoiceEventParam {
    Ngs2VoiceParamHeader header;
    std::uint32_t event_id;
};

struct Ngs2VoiceCallbackInfo {
    std::uintptr_t callback_data;
    Ngs2Handle voice_handle;
    std::uint32_t flag;
    std::uint32_t reserved;
    std::uintptr_t user_data;
    const void* block_data;
    std::uint32_t block_size;
    std::uint32_t num_repeated;
    std::uint32_t attributes;
    std::uint32_t reserved2;
};
static_assert(sizeof(Ngs2VoiceCallbackInfo) == 56);

using Ngs2VoiceCallbackHandler = void (APS5_VABI *)(const Ngs2VoiceCallbackInfo*);

struct Ngs2VoiceCallbackParam {
    Ngs2VoiceParamHeader header;
    Ngs2VoiceCallbackHandler callback;
    std::uintptr_t callback_data;
    std::uint32_t flags;
    std::uint32_t reserved;
};

struct Ngs2WaveformFormat {
    std::uint32_t waveform_type;
    std::uint32_t num_channels;
    std::uint32_t sample_rate;
    std::uint32_t config_data;
    std::uint32_t frame_offset;
    std::uint32_t frame_margin;
};
static_assert(sizeof(Ngs2WaveformFormat) == 24);

struct Ngs2WaveformBlock {
    std::uint64_t data_offset;
    std::uint64_t data_size;
    std::uint32_t num_repeats;
    std::uint32_t num_skip_samples;
    std::uint32_t num_samples;
    std::uint32_t reserved;
    std::uintptr_t user_data;
};
static_assert(sizeof(Ngs2WaveformBlock) == 40);

struct Ngs2SamplerVoiceSetupParam {
    Ngs2VoiceParamHeader header;
    Ngs2WaveformFormat format;
    std::uint32_t channel_mask;
    std::uint32_t reserved;
};
static_assert(sizeof(Ngs2SamplerVoiceSetupParam) == 40);

struct Ngs2SamplerVoiceWaveformBlocksParam {
    Ngs2VoiceParamHeader header;
    const void* data;
    std::uint32_t flags;
    std::uint32_t num_blocks;
    const Ngs2WaveformBlock* blocks;
};

struct Ngs2SamplerVoicePitchParam {
    Ngs2VoiceParamHeader header;
    float ratio;
    std::uint32_t reserved;
};
static_assert(sizeof(Ngs2SamplerVoicePitchParam) == 16);

struct Ngs2SamplerVoiceFilterParam {
    Ngs2VoiceParamHeader header;
    std::uint32_t index;
    std::uint32_t location;
    std::uint64_t channel_mask;
    std::uint32_t type;
    float frequency;
    float q;
    float level;
    std::uint32_t reserved[3];
};
static_assert(sizeof(Ngs2SamplerVoiceFilterParam) == 56);
static_assert(offsetof(Ngs2SamplerVoiceFilterParam, index) == 0x8);
static_assert(offsetof(Ngs2SamplerVoiceFilterParam, location) == 0xC);
static_assert(offsetof(Ngs2SamplerVoiceFilterParam, channel_mask) == 0x10);
static_assert(offsetof(Ngs2SamplerVoiceFilterParam, type) == 0x18);
static_assert(offsetof(Ngs2SamplerVoiceFilterParam, frequency) == 0x1C);
static_assert(offsetof(Ngs2SamplerVoiceFilterParam, q) == 0x20);
static_assert(offsetof(Ngs2SamplerVoiceFilterParam, level) == 0x24);

struct Ngs2Ps4SamplerVoiceFilterParam {
    Ngs2VoiceParamHeader header;
    std::uint32_t index;
    std::uint32_t location;
    std::uint32_t type;
    std::uint32_t channel_mask;
    struct {
        float frequency;
        float q;
        float level;
        std::uint32_t reserved;
        std::uint32_t reserved2;
    } fcq;
    std::uint32_t reserved3;
};
static_assert(sizeof(Ngs2Ps4SamplerVoiceFilterParam) == 0x30);
static_assert(offsetof(Ngs2Ps4SamplerVoiceFilterParam, index) == 0x8);
static_assert(offsetof(Ngs2Ps4SamplerVoiceFilterParam, location) == 0xC);
static_assert(offsetof(Ngs2Ps4SamplerVoiceFilterParam, type) == 0x10);
static_assert(offsetof(Ngs2Ps4SamplerVoiceFilterParam, channel_mask) == 0x14);
static_assert(offsetof(Ngs2Ps4SamplerVoiceFilterParam, fcq) == 0x18);

struct Ngs2SubmixerVoiceSetupParam {
    Ngs2VoiceParamHeader header;
    std::uint32_t num_io_channels;
    std::uint32_t flags;
};
static_assert(sizeof(Ngs2SubmixerVoiceSetupParam) == 16);

struct Ngs2ReverbVoiceSetupParam {
    Ngs2VoiceParamHeader header;
    std::uint32_t num_input_channels;
    std::uint32_t num_output_channels;
    std::uint32_t flags;
    std::uint32_t reserved;
};
static_assert(sizeof(Ngs2ReverbVoiceSetupParam) == 24);

struct Ngs2ReverbI3DL2Param {
    float wet;
    float dry;
    std::int32_t room;
    std::int32_t room_hf;
    std::uint32_t reflection_pattern;
    float decay_time;
    float decay_hf_ratio;
    std::int32_t reflections;
    float reflections_delay;
    std::int32_t reverb;
    float reverb_delay;
    float diffusion;
    float density;
    float hf_reference;
    std::uint32_t reserved[8];
};
static_assert(sizeof(Ngs2ReverbI3DL2Param) == 88);

struct Ngs2ReverbVoiceI3DL2Param {
    Ngs2VoiceParamHeader header;
    Ngs2ReverbI3DL2Param i3dl2;
};
static_assert(sizeof(Ngs2ReverbVoiceI3DL2Param) == 96);

struct Ngs2SubmixerVoiceUserFxParam {
    Ngs2VoiceParamHeader header;
    Ngs2UserFxProcessHandler handler;
    std::uintptr_t user_data0;
    std::uintptr_t user_data1;
    std::uintptr_t user_data2;
};
static_assert(sizeof(Ngs2SubmixerVoiceUserFxParam) == 40);

using Ngs2SamplerVoiceUserFxParam = Ngs2SubmixerVoiceUserFxParam;

struct Ngs2CustomSubmixerVoiceSetupParam {
    Ngs2VoiceParamHeader header;
    std::uint32_t num_input_channels;
    std::uint32_t num_output_channels;
    std::uint32_t flags;
    std::uint32_t reserved;
};
static_assert(sizeof(Ngs2CustomSubmixerVoiceSetupParam) == 24);

struct Ngs2CustomVoiceUserFxParam {
    Ngs2VoiceParamHeader header;
    Ngs2UserFxProcessHandler handler;
    std::uintptr_t user_data0;
    std::uintptr_t user_data1;
    std::uintptr_t user_data2;
};
static_assert(sizeof(Ngs2CustomVoiceUserFxParam) == 40);

struct Ngs2CustomVoiceUserFx2Param {
    Ngs2VoiceParamHeader header;
    const void* data;
    std::size_t data_size;
};
static_assert(sizeof(Ngs2CustomVoiceUserFx2Param) == 24);

struct Ngs2CustomVoiceGainParam {
    Ngs2VoiceParamHeader header;
    float gain[SCE_NGS2_CUSTOM_SUBMIXER_MAX_CHANNELS];
};
static_assert(sizeof(Ngs2CustomVoiceGainParam) == 156);

struct Ngs2CustomVoiceChannelMixerParam {
    Ngs2VoiceParamHeader header;
    float level[SCE_NGS2_CUSTOM_SUBMIXER_MAX_CHANNELS][SCE_NGS2_CUSTOM_SUBMIXER_MAX_CHANNELS];
};
static_assert(sizeof(Ngs2CustomVoiceChannelMixerParam) == 5484);

struct Ngs2CustomVoicePitchShiftParam {
    Ngs2VoiceParamHeader header;
    std::int32_t cents;
    std::uint32_t reserved;
    std::uint32_t bypass_mask;
    std::uint32_t reserved2;
};
static_assert(sizeof(Ngs2CustomVoicePitchShiftParam) == 24);

struct Ngs2CustomVoiceDelayParam {
    Ngs2VoiceParamHeader header;
    std::uint32_t tap_index;
    float delay_ms;
    float feedback;
    float wet_level;
    float dry_level;
};

struct Ngs2CustomVoiceConvolutionParam {
    Ngs2VoiceParamHeader header;
    const float* impulse_response;
    std::uint32_t ir_length;
    float wet_level;
    float dry_level;
};

struct Ngs2CustomVoiceFilterParam {
    Ngs2VoiceParamHeader header;
    std::uint64_t channel_mask;
    std::uint32_t type;
    union {
        struct {
            float i0;
            float i1;
            float i2;
            float o1;
            float o2;
        } direct;
        struct {
            float frequency;
            float q;
            float level;
            std::uint32_t reserved;
            std::uint32_t reserved2;
        } fcq;
    } param;
    std::uint32_t reserved3;
};
static_assert(sizeof(Ngs2CustomVoiceFilterParam) == 0x30);
static_assert(offsetof(Ngs2CustomVoiceFilterParam, channel_mask) == 0x8);
static_assert(offsetof(Ngs2CustomVoiceFilterParam, type) == 0x10);
static_assert(offsetof(Ngs2CustomVoiceFilterParam, param) == 0x14);
static_assert(offsetof(Ngs2CustomVoiceFilterParam, reserved3) == 0x28);

struct Ngs2Ps4CustomVoiceFilterParam {
    Ngs2VoiceParamHeader header;
    std::uint32_t type;
    std::uint32_t channel_mask;
    struct {
        float frequency;
        float q;
        float level;
        std::uint32_t reserved;
        std::uint32_t reserved2;
    } fcq;
    std::uint32_t reserved3;
};
static_assert(sizeof(Ngs2Ps4CustomVoiceFilterParam) == 40);
static_assert(offsetof(Ngs2Ps4CustomVoiceFilterParam, type) == 8);
static_assert(offsetof(Ngs2Ps4CustomVoiceFilterParam, channel_mask) == 12);
static_assert(offsetof(Ngs2Ps4CustomVoiceFilterParam, fcq) == 16);

struct Ngs2VoicePeakMeterParam {
    Ngs2VoiceParamHeader header;
    std::uint32_t detect_type;
    std::uint32_t reserved;
};
static_assert(sizeof(Ngs2VoicePeakMeterParam) == 16);

struct Ngs2MasteringVoiceSetupParam {
    Ngs2VoiceParamHeader header;
    std::uint32_t num_io_channels;
    std::uint32_t flags;
};

struct Ngs2MasteringVoiceGainParam {
    Ngs2VoiceParamHeader header;
    float fbw_level;
    float lfe_level;
};
static_assert(sizeof(Ngs2MasteringVoiceGainParam) == 16);

struct Ngs2MasteringVoiceEffectParam {
    Ngs2VoiceParamHeader header;
    std::uint32_t enable_flag;
    std::uint32_t value;
};
static_assert(sizeof(Ngs2MasteringVoiceEffectParam) == 16);

struct Ngs2MasteringVoiceOutputParam {
    Ngs2VoiceParamHeader header;
    std::uint32_t output_id;
    std::uint32_t reserved;
};

struct Ngs2VoiceCommand {
    std::uint32_t id;
    std::uint8_t flags;
    std::uint8_t type;
    std::uint16_t count;
    union {
        std::uint32_t u;
        std::int32_t i;
        float f;
        const float* levels;
    } value;
};
static_assert(sizeof(Ngs2VoiceCommand) == 16);

struct Ngs2RenderBufferInfo {
    void* buffer;
    std::size_t buffer_size;
    std::uint32_t waveform_type;
    std::uint32_t num_channels;
};

static constexpr std::uint32_t SCE_NGS2_VOICE_INFO_CHANNELS = 0x4001;

struct Ngs2VoiceChannelsInfo {
    std::uint32_t num_channels;
    std::uint32_t reserved;
};
static_assert(sizeof(Ngs2VoiceChannelsInfo) == 8);

struct Ngs2VoicePortInfo {
    std::int32_t matrix_id;
    float volume;
    std::uint32_t num_delay_samples;
    std::uint32_t dest_input_id;
    Ngs2Handle dest_handle;
};
static_assert(sizeof(Ngs2VoicePortInfo) == 24);

struct Ngs2VoiceMatrixInfo {
    std::uint32_t num_levels;
    float levels[37 * 37];
};
static_assert(sizeof(Ngs2VoiceMatrixInfo) == 5480);

struct Ngs2VoiceState {
    std::uint32_t state_flags;
    std::int32_t error_code;
};
static_assert(sizeof(Ngs2VoiceState) == 8);

struct Ngs2SubmixerVoiceState {
    Ngs2VoiceState voice_state;
    float envelope_height;
    float peak_height;
    float compressor_height;
};
static_assert(sizeof(Ngs2SubmixerVoiceState) == 20);

struct Ngs2SamplerVoiceState {
    Ngs2VoiceState voice_state;
    float envelope_height;
    float peak_height;
    std::uint32_t reserved;
    std::uint64_t num_decoded_samples;
    std::uint64_t decoded_data_size;
    std::uintptr_t user_data;
    const void* waveform_data;
};
static_assert(sizeof(Ngs2SamplerVoiceState) == 56);

struct Ngs2Ps4SamplerVoiceState {
    std::uint32_t state_flags;
    float envelope_height;
    float peak_height;
    std::uint32_t reserved;
    std::uint64_t num_decoded_samples;
    std::uint64_t decoded_data_size;
    std::uintptr_t user_data;
    const void* waveform_data;
};
static_assert(sizeof(Ngs2Ps4SamplerVoiceState) == 48);

struct Ngs2CustomSamplerVoiceState {
    Ngs2VoiceState voice_state;
    std::uint32_t reserved[2];
    std::uint64_t num_decoded_samples;
    std::uint64_t reserved2[3];
};
static_assert(sizeof(Ngs2CustomSamplerVoiceState) == 48);
static_assert(offsetof(Ngs2CustomSamplerVoiceState, num_decoded_samples) == 16);

struct Ngs2WaveformInfo {
    Ngs2WaveformFormat format;
    std::uint32_t data_offset;
    std::uint32_t data_size;
    std::uint32_t loop_begin_position;
    std::uint32_t loop_end_position;
    std::uint32_t num_samples;
    std::uint32_t audio_unit_size;
    std::uint32_t num_audio_unit_samples;
    std::uint32_t num_audio_unit_per_frame;
    std::uint32_t audio_frame_size;
    std::uint32_t num_audio_frame_samples;
    std::uint32_t num_delay_samples;
    std::uint32_t num_blocks;
    Ngs2WaveformBlock block[4];
};
static_assert(sizeof(Ngs2WaveformInfo) == 232);

struct Ngs2PanParam {
    float angle;
    float distance;
    float fbw_level;
    float lfe_level;
};
static_assert(sizeof(Ngs2PanParam) == 16);

struct Ngs2PanWork {
    float speaker_angles[8];
    float unit_angle;
    std::uint32_t num_speakers;
};
static_assert(sizeof(Ngs2PanWork) == 40);

struct Ngs2GeomVector {
    float x;
    float y;
    float z;
};
static_assert(sizeof(Ngs2GeomVector) == 12);

struct Ngs2GeomCone {
    float inner_level;
    float inner_angle;
    float outer_level;
    float outer_angle;
};
static_assert(sizeof(Ngs2GeomCone) == 16);

struct Ngs2GeomRolloff {
    std::uint32_t model;
    float max_distance;
    float rolloff_factor;
    float reference_distance;
};
static_assert(sizeof(Ngs2GeomRolloff) == 16);

struct Ngs2GeomListenerParam {
    Ngs2GeomVector position;
    Ngs2GeomVector orient_front;
    Ngs2GeomVector orient_up;
    Ngs2GeomVector velocity;
    float sound_speed;
    std::uint32_t reserved[2];
};
static_assert(sizeof(Ngs2GeomListenerParam) == 60);

struct Ngs2GeomListenerWork {
    float matrix[4][4];
    Ngs2GeomVector velocity;
    float sound_speed;
    std::uint32_t coordinate;
    std::uint32_t reserved[3];
};
static_assert(sizeof(Ngs2GeomListenerWork) == 96);

struct Ngs2GeomSourceParam {
    Ngs2GeomVector position;
    Ngs2GeomVector velocity;
    Ngs2GeomVector direction;
    Ngs2GeomCone cone;
    Ngs2GeomRolloff rolloff;
    float doppler_factor;
    float fbw_level;
    float lfe_level;
    float max_level;
    float min_level;
    float radius;
    std::uint32_t num_speakers;
    std::uint32_t matrix_format;
    std::uint32_t reserved[2];
};
static_assert(sizeof(Ngs2GeomSourceParam) == 108);

struct Ngs2GeomA3dAttribute {
    Ngs2GeomVector position;
    float volume;
    std::uint32_t reserved[4];
};
static_assert(sizeof(Ngs2GeomA3dAttribute) == 32);

struct Ngs2GeomAttribute {
    float pitch_ratio;
    float level[64];
    Ngs2GeomA3dAttribute a3d_attrib;
    std::uint32_t reserved[4];
};
static_assert(sizeof(Ngs2GeomAttribute) == 308);

struct Ngs2ReportDataHeader {
    std::size_t size;
    Ngs2Handle handle;
    std::uint32_t type;
    std::int32_t result;
};
static_assert(sizeof(Ngs2ReportDataHeader) == 24);

using Ngs2ReportHandler = void (APS5_VABI *)(const Ngs2ReportDataHeader* data, std::uintptr_t user_data);

#endif
