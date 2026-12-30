#include "prx/libSceAudioOut/include/AudioOut2.hpp"
#include "prx/libSceAudioOut/include/AudioOut.hpp"
#include "prx/libSceAudio3d/include/Audio3d.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <deque>
#include <iterator>
#include <list>
#include <map>
#include <mutex>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>
#include "Mixer.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/HostThreadSlot.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libkernel_sys/include/AdditionalExports.hpp"

namespace {

constexpr int AUDIO3D_ERROR_INVALID_PORT = static_cast<int>(0x80EA0002);
constexpr int AUDIO3D_ERROR_INVALID_OBJECT = static_cast<int>(0x80EA0003);
constexpr int AUDIO3D_ERROR_INVALID_PARAMETER = static_cast<int>(0x80EA0004);
constexpr int AUDIO3D_ERROR_OUT_OF_MEMORY = static_cast<int>(0x80EA0005);
constexpr int AUDIO3D_ERROR_NOT_SUPPORTED = static_cast<int>(0x80EA0008);
constexpr int AUDIO3D_ERROR_OUT_OF_RESOURCES = static_cast<int>(0x80EA0006);
constexpr int AUDIO3D_ERROR_NOT_READY = static_cast<int>(0x80EA0007);
constexpr int AUDIO_OUT_ERROR_INVALID_PORT = static_cast<int>(0x80260003);
constexpr int AUDIO_OUT_ERROR_INVALID_FORMAT = static_cast<int>(0x80260007);
constexpr int AUDIO_OUT_ERROR_INVALID_PORT_TYPE = static_cast<int>(0x8026000A);
constexpr int AUDIO_OUT_ERROR_ALREADY_INIT = static_cast<int>(0x8026000E);

constexpr int AUDIO3D_USER_ID_SYSTEM = 0xFF;
constexpr std::uint32_t AUDIO3D_PORT_ID = 0;
constexpr std::uint32_t AUDIO3D_OBJECT_INVALID = 0xFFFFFFFF;
constexpr std::uint32_t AUDIO3D_RATE_48000 = 0;
constexpr std::uint32_t AUDIO3D_SAMPLE_RATE = 48000;
constexpr std::uint32_t AUDIO3D_DEFAULT_MAX_OBJECTS = 512;
constexpr std::uint32_t AUDIO3D_DEFAULT_QUEUE_DEPTH = 2;
constexpr std::uint32_t AUDIO3D_BUFFER_NO_ADVANCE = 0;
constexpr std::uint32_t AUDIO3D_BUFFER_ADVANCE_NO_PUSH = 1;
constexpr std::uint32_t AUDIO3D_BUFFER_ADVANCE_AND_PUSH = 2;
constexpr int AUDIO3D_AUDIO_OUT_PORT_TYPE = 126;
constexpr int AUDIO_OUT_PORT_TYPE_COUNT = 5;
constexpr int AUDIO_OUT_PORT_TYPE_PERSONAL = 3;
constexpr std::uint32_t AUDIO_OUT_PARAM_BIT_17 = 1u << 17;
constexpr std::uint32_t AUDIO_OUT_FORMAT_S16_8CH = 2;
constexpr std::uint32_t AUDIO_OUT_FORMAT_FLOAT_8CH = 5;
constexpr std::uint32_t AUDIO_OUT_FORMAT_S16_8CH_STD = 6;
constexpr std::uint32_t AUDIO_OUT_FORMAT_FLOAT_8CH_STD = 7;
constexpr int AUDIO_OUT_PORT_TYPE_AUX = 127;
constexpr std::uint32_t AUDIO_OUT_FORMAT_LAST = 7;
constexpr std::uint32_t AUDIO3D_AUDIO_OUT_FORMAT_STEREO = 1;
constexpr std::uint32_t AUDIO3D_BLOCKING_ASYNC = 0;
constexpr std::uint32_t AUDIO3D_BLOCKING_SYNC = 1;
constexpr std::uint32_t AUDIO3D_OBJECT_ATTRIBUTE_PCM = 1;
constexpr std::uint32_t AUDIO3D_OBJECT_ATTRIBUTE_PRIORITY = 2;
constexpr std::uint32_t AUDIO3D_OBJECT_ATTRIBUTE_POSITION = 3;
constexpr std::uint32_t AUDIO3D_OBJECT_ATTRIBUTE_SPREAD = 4;
constexpr std::uint32_t AUDIO3D_OBJECT_ATTRIBUTE_GAIN = 5;
constexpr std::uint32_t AUDIO3D_OBJECT_ATTRIBUTE_PASSTHROUGH = 6;
constexpr std::uint32_t AUDIO3D_OBJECT_ATTRIBUTE_RESET_STATE = 7;
constexpr std::uint32_t AUDIO3D_OBJECT_ATTRIBUTE_APPLICATION_SPECIFIC = 8;
constexpr std::uint32_t AUDIO3D_OBJECT_ATTRIBUTE_AMBISONICS = 9;
constexpr std::uint32_t AUDIO3D_OBJECT_ATTRIBUTE_RESTRICTED = 10;
constexpr std::uint32_t AUDIO3D_OBJECT_ATTRIBUTE_OUTPUT_ROUTE = 11;
constexpr std::uint32_t AUDIO3D_PASSTHROUGH_NONE = 0;
constexpr std::uint32_t AUDIO3D_AMBISONICS_NONE = 0xFFFFFFFF;
constexpr std::uint32_t AUDIO3D_OBJECT_ID_MASK = 0x7FFFFFFF;
constexpr std::uint64_t AUDIO3D_MAX_OBJECT_ATTRIBUTES = 1024;
constexpr std::uint32_t AUDIO3D_ATTRIBUTE_LATE_REVERB_LEVEL = 0x10001;
constexpr std::uint32_t AUDIO3D_ATTRIBUTE_DOWNMIX_SPREAD_RADIUS = 0x10002;
constexpr std::uint32_t AUDIO3D_ATTRIBUTE_DOWNMIX_SPREAD_HEIGHT_AWARE = 0x10003;
constexpr std::uint32_t AUDIO3D_FORMAT_S16 = 0;
constexpr std::uint32_t AUDIO3D_FORMAT_FLOAT = 1;
constexpr std::uint32_t AUDIO3D_OUTPUT_ROUTE_BOTH = 0;
constexpr std::uint32_t AUDIO3D_OUTPUT_ROUTE_HMU_ONLY = 1;
constexpr std::uint32_t AUDIO3D_OUTPUT_ROUTE_TV_ONLY = 2;
constexpr std::uint32_t AUDIO3D_STATUS_DOWNMIX = 1;
constexpr std::uint32_t AUDIO3D_PORT_INVALID = 0xFFFFFFFF;
constexpr std::uint32_t AUDIO3D_REPORT_TYPES = 4;
constexpr std::uint32_t AUDIO3D_REPORT_SLOTS = 8;
constexpr std::uint32_t AUDIO3D_REPORT_TYPE_CALL = 0;
constexpr std::uint64_t AUDIO3D_REPORT_HANDLE_INVALID = 0xFFFFFFFF;
constexpr int AUDIO3D_REPORT_ERROR_INVALID_HANDLE = -1;
constexpr int AUDIO3D_REPORT_ERROR_INVALID_HANDLER = -2;
constexpr int AUDIO3D_REPORT_ERROR_FULL = -3;
constexpr int AUDIO3D_REPORT_ERROR_INVALID_TYPE = -4;

static_assert(sizeof(Audio3dReport) == 0x40);

static_assert(offsetof(Audio3dPcm, num_samples) == 0x10);
struct Audio3dReportSlot {
    Audio3dReportHandler handler = nullptr;
    void* user_data = nullptr;
};

struct Audio3dAudioOut {
    std::uint64_t generation = 0;
    std::size_t buffer_bytes = 0;
    std::list<std::vector<std::uint8_t>> pending;
    std::size_t flushing = 0;
};

struct Audio3dBed {
    std::vector<std::uint8_t> pcm;
    std::uint32_t channels = 0;
    std::uint32_t format = 0;
    std::uint32_t samples = 0;
};

struct Audio3dObjectPcm {
    std::vector<std::uint8_t> pcm;
    std::uint32_t format = 0;
    std::uint32_t samples = 0;
    std::uint64_t seq = 0;
};

struct Audio3dObjectAttributes {
    std::optional<AudioOut2Position> position;
    float gain = 1.0f;
    float spread = 0.0f;
    std::uint32_t priority = 0;
    bool restricted = false;
    std::uint32_t passthrough = AUDIO3D_PASSTHROUGH_NONE;
    std::uint32_t ambisonics = AUDIO3D_AMBISONICS_NONE;
    std::uint32_t output_route = AUDIO3D_OUTPUT_ROUTE_BOTH;
};

struct Audio3dObject {
    Audio3dObjectAttributes attributes;
    std::list<Audio3dObjectPcm> pcm_queue;
};

struct Audio3dPort {
    bool open = false;
    std::uint32_t queue_depth = 0;
    std::uint32_t parameter_granularity = 0;
    std::uint32_t parameter_buffer_mode = 0;
    std::uint32_t frame_samples = 0;
    std::uint32_t max_objects = 0;
    std::uint32_t num_beds = 0;
    std::uint32_t next_object_id = 0;
    std::uint64_t next_pcm_seq = 0;
    std::uint64_t flushing_pcm_seq = 0;
    GuestAudio3dTest::FlushGate* flush_gate = nullptr;
    float late_reverb_level = 0.0f;
    float downmix_spread_radius = 1.0f;
    std::map<std::uint32_t, Audio3dObject> objects;
    std::deque<Audio3dBed> beds;
    std::vector<Audio3dInternal::Source> source_scratch;
    std::vector<float> mix_scratch;
    std::list<std::vector<std::int16_t>> mixed;
    std::size_t flushing_mixed = 0;
    int audio_out_handle = 0;
    std::uint64_t audio_out_generation = 0;
    std::map<int, Audio3dAudioOut> audio_out_ports;
};

std::mutex g_mutex;
std::mutex g_submission_mutex;
std::condition_variable g_flush_complete;
bool g_initialized = false;
std::atomic<bool> g_ps4_process{false};
Audio3dPort g_port;
std::uint64_t g_port_generation = 0;
std::map<int, std::uint64_t> g_closed_port_audio_outs;
std::mutex g_report_mutex;
Audio3dReportSlot g_report_slots[AUDIO3D_REPORT_TYPES][AUDIO3D_REPORT_SLOTS];
std::atomic<std::uint32_t> g_call_report_handlers{0};

[[noreturn]] void Unsupported(const char* function, const std::string& what) {
    throw std::runtime_error(std::string(function) + ": " + what);
}

bool PortIsOpen(std::uint32_t port_id) {
    return port_id == AUDIO3D_PORT_ID && g_port.open;
}

bool Ps4Process() {
    return g_ps4_process.load();
}

bool CallReportsRegistered() {
    return g_call_report_handlers.load() != 0;
}

std::uint32_t ReportedPortId(const std::uint32_t* id) {
    std::uint32_t portId = AUDIO3D_PORT_INVALID;
    if (id != nullptr) {
        const bool copied = GuestCopyIn_nid_no_patch(&portId, id, sizeof(portId));
        if (copied) return portId;
    }
    return AUDIO3D_PORT_INVALID;
}

bool StorePort(std::uint32_t queue_depth, std::uint32_t granularity, std::uint32_t buffer_mode, std::uint32_t max_objects, std::uint32_t num_beds, std::uint32_t* id) {
    constexpr std::uint32_t portId = AUDIO3D_PORT_ID;
    const bool copied = GuestCopyOut_nid_no_patch(id, &portId, sizeof(portId));
    if (!copied) {
        return false;
    }
    g_port = Audio3dPort{};
    ++g_port_generation;
    g_port.open = true;
    g_port.queue_depth = queue_depth;
    g_port.parameter_granularity = granularity;
    g_port.parameter_buffer_mode = buffer_mode;
    g_port.frame_samples = granularity;
    g_port.max_objects = max_objects;
    g_port.num_beds = num_beds;
    return true;
}

int OpenPs5Port(int user_id, const Audio3dOpenParameters* parameters, std::uint32_t* id) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return AUDIO3D_ERROR_NOT_READY;
    if (parameters == nullptr || id == nullptr) return AUDIO3D_ERROR_INVALID_PARAMETER;
    std::uint64_t sizeThis = 0;
    const bool copiedSize = GuestCopyIn_nid_no_patch(&sizeThis, parameters, sizeof(sizeThis));
    if (!copiedSize) return AUDIO3D_ERROR_INVALID_PARAMETER;
    if (sizeThis != 0x20 && sizeThis != 0x28) return AUDIO3D_ERROR_INVALID_PARAMETER;
    Audio3dOpenParameters localParameters{};
    const bool copiedParameters = GuestCopyIn_nid_no_patch(&localParameters, parameters, static_cast<std::size_t>(sizeThis));
    if (!copiedParameters) return AUDIO3D_ERROR_INVALID_PARAMETER;
    g_port.parameter_granularity = localParameters.granularity;
    g_port.parameter_buffer_mode = localParameters.buffer_mode;
    if (user_id != AUDIO3D_USER_ID_SYSTEM) return AUDIO3D_ERROR_INVALID_PARAMETER;
    if (localParameters.rate != AUDIO3D_RATE_48000) return AUDIO3D_ERROR_INVALID_PARAMETER;
    if (localParameters.granularity < 0x100 || (localParameters.granularity & 0xFF) != 0) return AUDIO3D_ERROR_INVALID_PARAMETER;
    if (localParameters.max_objects == 0 || localParameters.queue_depth == 0) return AUDIO3D_ERROR_INVALID_PARAMETER;
    if (localParameters.buffer_mode != AUDIO3D_BUFFER_ADVANCE_AND_PUSH) return AUDIO3D_ERROR_INVALID_PARAMETER;
    if (g_port.open) return AUDIO3D_ERROR_OUT_OF_RESOURCES;
    const std::uint32_t num_beds = sizeThis == 0x28 ? localParameters.num_beds : 2;
    if (!StorePort(localParameters.queue_depth, localParameters.granularity, localParameters.buffer_mode, localParameters.max_objects, num_beds, id)) {
        return AUDIO3D_ERROR_INVALID_PARAMETER;
    }
    return 0;
}

int OpenPs4Port(const char* function, int user_id, const Audio3dOpenParameters* parameters, std::uint32_t* id) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return AUDIO3D_ERROR_NOT_READY;
    if (parameters == nullptr) return AUDIO3D_ERROR_INVALID_PARAMETER;
    std::uint64_t sizeThis = 0;
    const bool copiedSize = GuestCopyIn_nid_no_patch(&sizeThis, parameters, sizeof(sizeThis));
    if (!copiedSize) return AUDIO3D_ERROR_INVALID_PARAMETER;
    Audio3dOpenParameters localParameters{};
    if (sizeThis != 0x10 && sizeThis != 0x18 && sizeThis != 0x20 && sizeThis != 0x28) return AUDIO3D_ERROR_INVALID_PARAMETER;
    const bool copiedParameters = GuestCopyIn_nid_no_patch(&localParameters, parameters, static_cast<std::size_t>(sizeThis));
    if (!copiedParameters) return AUDIO3D_ERROR_INVALID_PARAMETER;
    std::uint32_t max_objects = AUDIO3D_DEFAULT_MAX_OBJECTS;
    std::uint32_t queue_depth = AUDIO3D_DEFAULT_QUEUE_DEPTH;
    std::uint32_t buffer_mode = AUDIO3D_BUFFER_NO_ADVANCE;
    std::uint32_t num_beds = 2;
    switch (sizeThis) {
    case 0x10:
        break;
    case 0x18:
        max_objects = localParameters.max_objects;
        queue_depth = localParameters.queue_depth;
        buffer_mode = AUDIO3D_BUFFER_ADVANCE_NO_PUSH;
        break;
    case 0x28:
        num_beds = localParameters.num_beds;
        [[fallthrough]];
    case 0x20:
        max_objects = localParameters.max_objects;
        queue_depth = localParameters.queue_depth;
        buffer_mode = localParameters.buffer_mode;
        break;
    default:
        return AUDIO3D_ERROR_INVALID_PARAMETER;
    }
    g_port.parameter_granularity = localParameters.granularity;
    g_port.parameter_buffer_mode = buffer_mode;
    if (user_id != AUDIO3D_USER_ID_SYSTEM || id == nullptr) return AUDIO3D_ERROR_INVALID_PARAMETER;
    if (localParameters.rate != AUDIO3D_RATE_48000) return AUDIO3D_ERROR_INVALID_PARAMETER;
    if (localParameters.granularity < 0x100 || (localParameters.granularity & 0xFF) != 0) return AUDIO3D_ERROR_INVALID_PARAMETER;
    if (max_objects == 0 || queue_depth == 0) return AUDIO3D_ERROR_INVALID_PARAMETER;
    if (buffer_mode > AUDIO3D_BUFFER_ADVANCE_AND_PUSH) return AUDIO3D_ERROR_INVALID_PARAMETER;
    if (num_beds != 2 && num_beds != 3) return AUDIO3D_ERROR_INVALID_PARAMETER;
    if (g_port.open) return AUDIO3D_ERROR_OUT_OF_RESOURCES;
    if (buffer_mode != AUDIO3D_BUFFER_ADVANCE_AND_PUSH) Unsupported(function, "buffer mode " + std::to_string(buffer_mode));
    if (num_beds != 2) Unsupported(function, "3 beds");
    if (!StorePort(queue_depth, localParameters.granularity, buffer_mode, max_objects, num_beds, id)) {
        return AUDIO3D_ERROR_INVALID_PARAMETER;
    }
    return 0;
}

std::uint32_t QueueLevel() {
    return static_cast<std::uint32_t>(g_port.mixed.size() + g_port.flushing_mixed);
}

int CheckFloatAttribute(const void* attribute, std::size_t attribute_size, float minimum, float maximum, float& outValue) {
    if (attribute == nullptr || attribute_size != sizeof(float)) return AUDIO3D_ERROR_INVALID_PARAMETER;
    float value = 0.0f;
    const bool copied = GuestCopyIn_nid_no_patch(&value, attribute, sizeof(value));
    if (!copied) return AUDIO3D_ERROR_INVALID_PARAMETER;
    if (!std::isfinite(value) || value < minimum || value > maximum) return AUDIO3D_ERROR_INVALID_PARAMETER;
    outValue = value;
    return 0;
}

std::size_t AudioOutBufferBytes(std::uint32_t len, std::uint32_t param) {
    static constexpr std::uint32_t channels[] = {1, 2, 8, 1, 2, 8, 8, 8};
    static constexpr std::uint32_t sample_size[] = {2, 2, 2, 4, 4, 4, 2, 4};
    const std::uint32_t format = param & 0xFF;
    if (format >= std::size(channels)) return 0;
    return static_cast<std::size_t>(len) * channels[format] * sample_size[format];
}

using SubmissionHookSlot = HostThreadSlot<GuestAudio3dTest::SubmissionHook, struct SubmissionHookTag>;
using SubmissionHookDataSlot = HostThreadSlot<void*, struct SubmissionHookDataTag>;

int DrainAssociatedAudioOuts() {
    std::unique_lock lock(g_mutex);
    for (auto& [handle, output] : g_port.audio_out_ports) {
        for (auto remaining = output.pending.size(); remaining != 0; --remaining) {
            const auto& frame = output.pending.front();
            lock.unlock();
            if (const auto hook = SubmissionHookSlot::Get()) hook(handle, SubmissionHookDataSlot::Get());
            const int result = AudioOutOutput_nid_no_patch(handle, output.generation, frame.data(), frame.size());
            if (result < 0) return result;
            lock.lock();
            output.pending.pop_front();
        }
    }
    return 0;
}

template<typename Frames>
int SubmitFrames(int handle, std::uint64_t generation, Frames& frames, bool drain) {
    while (!frames.empty()) {
        const auto& frame = frames.front();
        const int result = AudioOutOutput_nid_no_patch(handle, generation, frame.data(), frame.size() * sizeof(*frame.data()));
        if (result < 0) return result;
        frames.pop_front();
    }
    if (!drain) return 0;
    const int result = AudioOutOutput_nid_no_patch(handle, generation, nullptr, 0);
    return result < 0 ? result : 0;
}

void APS5_VABI DispatchReport_nid_no_patch(std::uint32_t type, std::uint32_t port_id, std::uint32_t object_id, int result, const char* function, const char* argument_types, ...) {
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, argument_types);
#else
    std::va_list arguments;
    va_start(arguments, argument_types);
#endif
    static_assert(sizeof(arguments) == sizeof(Audio3dReportArguments));
    Audio3dReport report{sizeof(Audio3dReport), port_id, object_id, type, result, function, argument_types, {}};
    std::memcpy(&report.arguments, arguments, sizeof(report.arguments));
    Audio3dReportSlot slots[AUDIO3D_REPORT_SLOTS];
    {
        std::lock_guard lock(g_report_mutex);
        std::copy(std::begin(g_report_slots[type]), std::end(g_report_slots[type]), slots);
    }
    for (const Audio3dReportSlot& slot : slots) {
        if (slot.handler != nullptr) slot.handler(&report, slot.user_data);
    }
#ifdef _WIN32
    __builtin_sysv_va_end(arguments);
#else
    va_end(arguments);
#endif
}

template <typename T>
std::uint64_t ReportArgument(T value) {
    if constexpr (std::is_pointer_v<T>) {
        return reinterpret_cast<std::uintptr_t>(value);
    } else {
        return static_cast<std::make_unsigned_t<T>>(value);
    }
}

template <typename... Arguments>
void Report(std::uint32_t port_id, std::uint32_t object_id, int result, const char* function, const char* argument_types, Arguments... arguments) {
    if (g_call_report_handlers.load() == 0) return;
    DispatchReport_nid_no_patch(AUDIO3D_REPORT_TYPE_CALL, port_id, object_id, result, function, argument_types, ReportArgument(arguments)...);
}

bool CopyOutU32(std::uint32_t* dst, std::uint32_t value) {
    if (dst == nullptr) return true;
    const bool copied = GuestCopyOut_nid_no_patch(dst, &value, sizeof(value));
    return copied;
}

}

void GuestAudio3dTest::SetSubmissionHook_nid_no_patch(SubmissionHook hook, void* data) {
    SubmissionHookSlot::Set(hook);
    SubmissionHookDataSlot::Set(data);
}

extern "C" {

void APS5_VABI sceAudio3dGetDefaultOpenParameters(Audio3dOpenParameters* p) {
    if (p == nullptr) APS5_INVALID_ARG_EX;
    constexpr Audio3dOpenParameters defaults{0x20, 256, 0, 512, 2, 2, 0, 0};
    static_assert(offsetof(Audio3dOpenParameters, num_beds) == 0x20);
    static_assert(sizeof(Audio3dOpenParameters) == 0x28);
    const bool copied = GuestCopyOut_nid_no_patch(p, &defaults, defaults.size_this);
    if (!copied) APS5_INVALID_ARG_EX;
}

int APS5_VABI sceAudio3dInitialize(int64_t reserved) {
    const int result = [&] {
        g_ps4_process = sceKernelIsPs4Process() != 0;
        std::lock_guard lock(g_mutex);
        if (g_ps4_process && g_initialized) return AUDIO3D_ERROR_NOT_READY;
        if (reserved != 0) return AUDIO3D_ERROR_INVALID_PARAMETER;
        if (g_initialized) return AUDIO3D_ERROR_NOT_READY;
        g_initialized = true;
        return 0;
    }();
    Report(AUDIO3D_PORT_INVALID, AUDIO3D_OBJECT_INVALID, result, __func__, "");
    return result;
}

int APS5_VABI sceAudio3dTerminate() {
    const int result = [&] {
        std::lock_guard lock(g_mutex);
        if (!g_initialized || g_port.open) return AUDIO3D_ERROR_NOT_READY;
        g_initialized = false;
        return 0;
    }();
    Report(AUDIO3D_PORT_INVALID, AUDIO3D_OBJECT_INVALID, result, __func__, "");
    return result;
}

int APS5_VABI sceAudio3dPortAdvance(uint32_t port_id) {
    const int result = [&] {
        std::unique_lock lock(g_mutex);
        if (auto* gate = std::exchange(g_port.flush_gate, nullptr)) gate->advance.release();
        for (;;) {
            if (!PortIsOpen(port_id)) return AUDIO3D_ERROR_INVALID_PORT;
            if (g_port.parameter_buffer_mode != AUDIO3D_BUFFER_ADVANCE_AND_PUSH) return AUDIO3D_ERROR_NOT_SUPPORTED;
            if (QueueLevel() >= g_port.queue_depth) return AUDIO3D_ERROR_NOT_READY;
            if (g_port.flushing_pcm_seq == 0 || std::none_of(g_port.objects.begin(), g_port.objects.end(), [](const auto& entry) {
                    const auto& queue = entry.second.pcm_queue;
                    return !queue.empty() && queue.front().seq <= g_port.flushing_pcm_seq;
                })) break;
            const auto generation = g_port_generation;
            g_flush_complete.wait(lock);
            if (generation != g_port_generation) return AUDIO3D_ERROR_INVALID_PORT;
        }
        auto& sources = g_port.source_scratch;
        sources.clear();
        if (!g_port.beds.empty()) {
            const Audio3dBed& bed = g_port.beds.front();
            sources.push_back(Audio3dInternal::Source{
                bed.pcm.data(),
                bed.samples,
                bed.channels,
                bed.format == AUDIO3D_FORMAT_FLOAT,
                {},
            });
        }
        for (const auto& [objId, obj] : g_port.objects) {
            (void)objId;
            if (obj.pcm_queue.empty()) continue;
            const Audio3dObjectPcm& block = obj.pcm_queue.front();
            const auto& attributes = obj.attributes;
            const AudioOut2ObjectPlacement placement{attributes.position, attributes.passthrough, attributes.ambisonics};
            sources.push_back(Audio3dInternal::Source{
                block.pcm.data(),
                block.samples,
                1,
                block.format == AUDIO3D_FORMAT_FLOAT,
                Audio3dInternal::ObjectGain(placement, attributes.gain, attributes.spread, g_port.downmix_spread_radius),
            });
        }
        std::vector<std::int16_t> frame;
        Audio3dInternal::MixFrame(sources.empty() ? nullptr : sources.data(), sources.size(), g_port.frame_samples, frame,
                                  &g_port.mix_scratch);
        g_port.mixed.push_back(std::move(frame));
        if (!g_port.beds.empty()) g_port.beds.pop_front();
        for (auto& [objId, obj] : g_port.objects) {
            (void)objId;
            if (!obj.pcm_queue.empty()) obj.pcm_queue.pop_front();
        }
        return 0;
    }();
    Report(port_id, AUDIO3D_OBJECT_INVALID, result, __func__, "H", port_id);
    return result;
}

int APS5_VABI sceAudio3dPortClose(uint32_t port_id) {
    const int result = [&] {
        std::lock_guard submissionLock(g_submission_mutex);
        int handle = 0;
        std::uint64_t generation = 0;
        {
            std::lock_guard lock(g_mutex);
            if (!PortIsOpen(port_id)) return AUDIO3D_ERROR_INVALID_PORT;
            handle = g_port.audio_out_handle;
            generation = g_port.audio_out_generation;
            for (const auto& [outputHandle, output] : g_port.audio_out_ports)
                g_closed_port_audio_outs.insert_or_assign(outputHandle, output.generation);
            g_port = Audio3dPort{};
        }
        if (handle != 0) AudioOutClose_nid_no_patch(handle, generation);
        return 0;
    }();
    Report(port_id, AUDIO3D_OBJECT_INVALID, result, __func__, "H", port_id);
    return result;
}

int APS5_VABI sceAudio3dPortGetQueueLevel(uint32_t port_id, uint32_t* queue_level, uint32_t* queue_available) {
    std::lock_guard lock(g_mutex);
    if (!PortIsOpen(port_id)) return AUDIO3D_ERROR_INVALID_PORT;
    if (queue_level == nullptr && queue_available == nullptr) return AUDIO3D_ERROR_INVALID_PARAMETER;
    const std::uint32_t level = QueueLevel();
    const std::uint32_t avail = g_port.queue_depth - level;
    if (!CopyOutU32(queue_level, level) || !CopyOutU32(queue_available, avail)) {
        return AUDIO3D_ERROR_INVALID_PARAMETER;
    }
    return 0;
}

int APS5_VABI sceAudio3dPortGetAttributesSupported(uint32_t portId, uint32_t* attributes, uint32_t* numAttributes) {
    std::lock_guard lock(g_mutex);
    if (!PortIsOpen(portId)) return AUDIO3D_ERROR_INVALID_PORT;
    if (numAttributes == nullptr) return AUDIO3D_ERROR_INVALID_PARAMETER;
    constexpr std::uint32_t supported[]{
        AUDIO3D_ATTRIBUTE_LATE_REVERB_LEVEL,
        AUDIO3D_ATTRIBUTE_DOWNMIX_SPREAD_RADIUS,
        AUDIO3D_ATTRIBUTE_DOWNMIX_SPREAD_HEIGHT_AWARE,
    };
    const std::uint32_t count = std::size(supported);
    const bool copiedCount = GuestCopyOut_nid_no_patch(numAttributes, &count, sizeof(count));
    if (!copiedCount) {
        return AUDIO3D_ERROR_INVALID_PARAMETER;
    }
    if (attributes != nullptr) {
        const bool copiedAttributes = GuestCopyOut_nid_no_patch(attributes, supported, sizeof(supported));
        if (!copiedAttributes) return AUDIO3D_ERROR_INVALID_PARAMETER;
    }
    return 0;
}

int APS5_VABI sceAudio3dPortOpen(int user_id, const Audio3dOpenParameters* parameters, uint32_t* id) {
    const int result = Ps4Process() ? OpenPs4Port(__func__, user_id, parameters, id) : OpenPs5Port(user_id, parameters, id);
    if (CallReportsRegistered()) Report(ReportedPortId(id), AUDIO3D_OBJECT_INVALID, result, __func__, "I&HD", user_id, id, parameters);
    return result;
}

int APS5_VABI sceAudio3dPortPush(uint32_t port_id, uint32_t blocking) {
    const int result = [&] {
        std::lock_guard submissionLock(g_submission_mutex);
        int handle = 0;
        std::uint32_t frame_samples = 0;
        {
            std::lock_guard lock(g_mutex);
            if (!PortIsOpen(port_id)) return AUDIO3D_ERROR_INVALID_PORT;
            if (blocking != AUDIO3D_BLOCKING_ASYNC && blocking != AUDIO3D_BLOCKING_SYNC) {
                Unsupported("sceAudio3dPortPush", "blocking mode " + std::to_string(blocking));
            }
            handle = g_port.audio_out_handle;
            frame_samples = g_port.frame_samples;
        }
        if (handle == 0) {
            std::uint64_t generation = 0;
            const int opened = AudioOutOpen_nid_no_patch(AUDIO3D_AUDIO_OUT_PORT_TYPE,
                frame_samples, AUDIO3D_SAMPLE_RATE, AUDIO3D_AUDIO_OUT_FORMAT_STEREO, &generation);
            if (opened < 0) return AUDIO3D_ERROR_OUT_OF_RESOURCES;
            std::lock_guard lock(g_mutex);
            g_port.audio_out_handle = opened;
            g_port.audio_out_generation = generation;
        }
        std::list<std::vector<std::int16_t>> frames;
        std::uint64_t generation = 0;
        {
            std::lock_guard lock(g_mutex);
            handle = g_port.audio_out_handle;
            generation = g_port.audio_out_generation;
            const std::size_t target = blocking == AUDIO3D_BLOCKING_SYNC ? 0 : g_port.queue_depth - 1;
            while (g_port.mixed.size() > target) {
                frames.splice(frames.end(), g_port.mixed, g_port.mixed.begin());
            }
            g_port.flushing_mixed = frames.size();
        }
        const auto finish = [&](int submitted) {
            std::lock_guard lock(g_mutex);
            g_port.mixed.splice(g_port.mixed.begin(), frames);
            g_port.flushing_mixed = 0;
            if (submitted == AUDIO_OUT_ERROR_INVALID_PORT) g_port.audio_out_handle = 0;
        };
        int submitted = 0;
        try {
            submitted = SubmitFrames(handle, generation, frames, false);
        } catch (...) {
            finish(0);
            throw;
        }
        finish(submitted);
        if (submitted < 0) return submitted;
        return DrainAssociatedAudioOuts();
    }();
    Report(port_id, AUDIO3D_OBJECT_INVALID, result, __func__, "HI", port_id, blocking);
    return result;
}

int APS5_VABI sceAudio3dPortSetAttribute(uint32_t port_id, uint32_t attribute_id, const void* attribute, size_t attribute_size) {
    const int result = [&] {
        std::lock_guard lock(g_mutex);
        if (!PortIsOpen(port_id)) return AUDIO3D_ERROR_INVALID_PORT;
        switch (attribute_id) {
        case AUDIO3D_ATTRIBUTE_LATE_REVERB_LEVEL: {
            float value = 0.0f;
            const int status = CheckFloatAttribute(attribute, attribute_size, 0.0f, 1.0f, value);
            if (status == 0) g_port.late_reverb_level = value;
            return status;
        }
        case AUDIO3D_ATTRIBUTE_DOWNMIX_SPREAD_RADIUS: {
            float value = 0.0f;
            const int status = CheckFloatAttribute(attribute, attribute_size, 0.1f, 2.0f, value);
            if (status == 0) g_port.downmix_spread_radius = value;
            return status;
        }
        case AUDIO3D_ATTRIBUTE_DOWNMIX_SPREAD_HEIGHT_AWARE:
            return attribute == nullptr ? AUDIO3D_ERROR_INVALID_PARAMETER : 0;
        default:
            return AUDIO3D_ERROR_INVALID_PARAMETER;
        }
    }();
    Report(port_id, AUDIO3D_OBJECT_INVALID, result, __func__, "HUM", port_id, attribute_id, attribute, attribute_size);
    return result;
}

int APS5_VABI sceAudio3dObjectReserve(uint32_t port_id, uint32_t* object_id) {
    uint32_t outId = AUDIO3D_OBJECT_INVALID;
    const int result = [&] {
        std::lock_guard lock(g_mutex);
        if (!PortIsOpen(port_id)) return AUDIO3D_ERROR_INVALID_PORT;
        if (object_id == nullptr) return AUDIO3D_ERROR_INVALID_PARAMETER;
        const bool initialOk = GuestCopyOut_nid_no_patch(object_id, &outId, sizeof(outId));
        if (!initialOk) return AUDIO3D_ERROR_INVALID_PARAMETER;
        if (g_port.objects.size() >= g_port.max_objects) return AUDIO3D_ERROR_OUT_OF_RESOURCES;
        do {
            ++g_port.next_object_id;
        } while (g_port.next_object_id == 0 || g_port.next_object_id == AUDIO3D_OBJECT_INVALID || g_port.objects.contains(g_port.next_object_id));
        g_port.objects.emplace(g_port.next_object_id, Audio3dObject{});
        outId = g_port.next_object_id;
        const bool copied = GuestCopyOut_nid_no_patch(object_id, &outId, sizeof(outId));
        if (!copied) return AUDIO3D_ERROR_INVALID_PARAMETER;
        return 0;
    }();
    Report(port_id, result == 0 ? outId : AUDIO3D_OBJECT_INVALID, result, __func__, "H&O", port_id, object_id);
    return result;
}

int APS5_VABI sceAudio3dObjectUnreserve(uint32_t port_id, uint32_t object_id) {
    const int result = [&] {
        std::lock_guard lock(g_mutex);
        if (!PortIsOpen(port_id)) return AUDIO3D_ERROR_INVALID_PORT;
        if (g_port.objects.erase(object_id) == 0) return AUDIO3D_ERROR_INVALID_OBJECT;
        return 0;
    }();
    Report(port_id, object_id, result, __func__, "HO", port_id, object_id);
    return result;
}

int APS5_VABI sceAudio3dObjectSetAttributes(uint32_t port_id, uint32_t object_id, uint64_t num_attributes, const Audio3dAttribute* attribute_array) {
    const int result = [&] {
        if (num_attributes == 0 || attribute_array == nullptr) return AUDIO3D_ERROR_INVALID_PARAMETER;
        std::lock_guard lock(g_mutex);
        if (!PortIsOpen(port_id)) return AUDIO3D_ERROR_INVALID_PORT;
        const auto address = reinterpret_cast<std::uintptr_t>(attribute_array);
        if (num_attributes > AUDIO3D_MAX_OBJECT_ATTRIBUTES || num_attributes > (UINTPTR_MAX - address) / sizeof(Audio3dAttribute)) return AUDIO3D_ERROR_INVALID_PARAMETER;
        const auto copyIn = [](void* destination, const void* source, std::size_t size) {
            return GuestCopyIn_nid_no_patch(destination, source, size);
        };
        try {
            std::vector<Audio3dAttribute> attributes;
            attributes.reserve(static_cast<std::size_t>(num_attributes));
            std::vector<Audio3dPcm> pcmDescriptors;
            bool missingValue = false;
            for (std::uint64_t i = 0; i < num_attributes; ++i) {
                Audio3dAttribute attribute{};
                const auto* source = reinterpret_cast<const void*>(address + i * sizeof(Audio3dAttribute));
                if (!copyIn(&attribute, source, sizeof(attribute))) return AUDIO3D_ERROR_INVALID_PARAMETER;
                if (attribute.attribute_id < AUDIO3D_OBJECT_ATTRIBUTE_PCM || attribute.attribute_id > AUDIO3D_OBJECT_ATTRIBUTE_OUTPUT_ROUTE) return AUDIO3D_ERROR_INVALID_PARAMETER;
                if (attribute.attribute_id != AUDIO3D_OBJECT_ATTRIBUTE_RESET_STATE && attribute.value == nullptr) missingValue = true;
                if (attribute.attribute_id == AUDIO3D_OBJECT_ATTRIBUTE_PCM) {
                    Audio3dPcm pcm{};
                    if (attribute.value == nullptr || !copyIn(&pcm, attribute.value, sizeof(pcm)) ||
                        pcm.num_samples == 0 || pcm.num_samples > g_port.frame_samples ||
                        pcm.format > AUDIO3D_FORMAT_FLOAT) return AUDIO3D_ERROR_INVALID_PARAMETER;
                    pcmDescriptors.push_back(pcm);
                }
                attributes.push_back(attribute);
            }
            const auto objIter = g_port.objects.find(object_id & AUDIO3D_OBJECT_ID_MASK);
            if (objIter == g_port.objects.end()) return AUDIO3D_ERROR_INVALID_OBJECT;
            if (missingValue) return AUDIO3D_ERROR_INVALID_PARAMETER;

            auto& object = objIter->second;
            auto updated = object.attributes;
            std::list<Audio3dObjectPcm> queuedPcm;
            bool resetPcm = false;
            std::uint64_t nextPcmSeq = g_port.next_pcm_seq;
            std::size_t pcmIndex = 0;
            for (const Audio3dAttribute& attribute : attributes) {
                switch (attribute.attribute_id) {
                case AUDIO3D_OBJECT_ATTRIBUTE_PCM: {
                    const Audio3dPcm& pcm = pcmDescriptors[pcmIndex++];
                    if (pcm.sample_buffer != nullptr) {
                        const std::size_t sampleSize = pcm.format == AUDIO3D_FORMAT_S16 ? sizeof(std::int16_t) : sizeof(float);
                        const std::size_t bytes = static_cast<std::size_t>(pcm.num_samples) * sampleSize;
                        Audio3dObjectPcm entry;
                        entry.pcm.resize(bytes);
                        if (!copyIn(entry.pcm.data(), pcm.sample_buffer, bytes)) return AUDIO3D_ERROR_INVALID_PARAMETER;
                        entry.format = pcm.format;
                        entry.samples = pcm.num_samples;
                        entry.seq = ++nextPcmSeq;
                        if (queuedPcm.size() >= g_port.queue_depth) queuedPcm.pop_front();
                        queuedPcm.push_back(std::move(entry));
                    }
                    break;
                }
                case AUDIO3D_OBJECT_ATTRIBUTE_PRIORITY: {
                    if (attribute.value_size >= sizeof(std::uint32_t)) {
                        std::uint32_t value = 0;
                        if (!copyIn(&value, attribute.value, sizeof(value))) return AUDIO3D_ERROR_INVALID_PARAMETER;
                        updated.priority = value;
                    }
                    break;
                }
                case AUDIO3D_OBJECT_ATTRIBUTE_POSITION: {
                    if (attribute.value_size >= sizeof(float) * 3) {
                        float pos[3]{};
                        if (!copyIn(pos, attribute.value, sizeof(pos))) return AUDIO3D_ERROR_INVALID_PARAMETER;
                        if (std::isfinite(pos[0]) && std::isfinite(pos[1]) && std::isfinite(pos[2])) {
                            updated.position = AudioOut2Position{pos[0], pos[1], pos[2]};
                        }
                    }
                    break;
                }
                case AUDIO3D_OBJECT_ATTRIBUTE_SPREAD: {
                    if (attribute.value_size >= sizeof(float)) {
                        float value = 0.0f;
                        if (!copyIn(&value, attribute.value, sizeof(value))) return AUDIO3D_ERROR_INVALID_PARAMETER;
                        if (std::isfinite(value)) {
                            updated.spread = std::clamp(value, 0.0f, 1.0f);
                        }
                    }
                    break;
                }
                case AUDIO3D_OBJECT_ATTRIBUTE_GAIN: {
                    if (attribute.value_size >= sizeof(float)) {
                        float value = 0.0f;
                        if (!copyIn(&value, attribute.value, sizeof(value))) return AUDIO3D_ERROR_INVALID_PARAMETER;
                        if (std::isfinite(value)) {
                            updated.gain = std::max(0.0f, value);
                        }
                    }
                    break;
                }
                case AUDIO3D_OBJECT_ATTRIBUTE_RESTRICTED: {
                    if (attribute.value_size >= sizeof(std::uint8_t)) {
                        std::uint8_t value = 0;
                        if (!copyIn(&value, attribute.value, sizeof(value))) return AUDIO3D_ERROR_INVALID_PARAMETER;
                        updated.restricted = value != 0;
                    }
                    break;
                }
                case AUDIO3D_OBJECT_ATTRIBUTE_RESET_STATE:
                    updated = Audio3dObjectAttributes{};
                    queuedPcm.clear();
                    resetPcm = true;
                    break;
                case AUDIO3D_OBJECT_ATTRIBUTE_PASSTHROUGH: {
                    if (attribute.value_size >= sizeof(std::uint32_t)) {
                        std::uint32_t value = 0;
                        if (!copyIn(&value, attribute.value, sizeof(value))) return AUDIO3D_ERROR_INVALID_PARAMETER;
                        updated.passthrough = value;
                    }
                    break;
                }
                case AUDIO3D_OBJECT_ATTRIBUTE_AMBISONICS: {
                    if (attribute.value_size >= sizeof(std::uint32_t)) {
                        std::uint32_t value = 0;
                        if (!copyIn(&value, attribute.value, sizeof(value))) return AUDIO3D_ERROR_INVALID_PARAMETER;
                        updated.ambisonics = value;
                    }
                    break;
                }
                case AUDIO3D_OBJECT_ATTRIBUTE_OUTPUT_ROUTE: {
                    if (attribute.value_size >= sizeof(std::uint32_t)) {
                        std::uint32_t value = 0;
                        if (!copyIn(&value, attribute.value, sizeof(value))) return AUDIO3D_ERROR_INVALID_PARAMETER;
                        updated.output_route = value;
                    }
                    break;
                }
                default:
                    break;
                }
            }
            object.attributes = updated;
            if (resetPcm) object.pcm_queue.clear();
            while (object.pcm_queue.size() > g_port.queue_depth - queuedPcm.size()) object.pcm_queue.pop_front();
            object.pcm_queue.splice(object.pcm_queue.end(), queuedPcm);
            g_port.next_pcm_seq = nextPcmSeq;
            return 0;
        } catch (const std::bad_alloc&) {
            return AUDIO3D_ERROR_OUT_OF_MEMORY;
        }
    }();
    Report(port_id, object_id, result, __func__, "HOA", port_id, object_id, num_attributes, attribute_array);
    return result;
}

int APS5_VABI sceAudio3dPortFlush(uint32_t port_id) {
    const int result = [&] {
        std::lock_guard submissionLock(g_submission_mutex);
        struct AssociatedFrames {
            int handle;
            Audio3dAudioOut* port;
            std::list<std::vector<std::uint8_t>> frames;
        };
        std::list<std::vector<std::int16_t>> mixed;
        std::vector<AssociatedFrames> associated;
        int handle = 0;
        std::uint64_t generation = 0;
        std::uint32_t frameSamples = 0;
        {
            std::lock_guard lock(g_mutex);
            if (!PortIsOpen(port_id)) return AUDIO3D_ERROR_INVALID_PORT;
            handle = g_port.audio_out_handle;
            generation = g_port.audio_out_generation;
            if (handle == 0 && !g_port.mixed.empty()) frameSamples = g_port.frame_samples;
        }
        if (frameSamples != 0) {
            const int opened = AudioOutOpen_nid_no_patch(AUDIO3D_AUDIO_OUT_PORT_TYPE,
                frameSamples, AUDIO3D_SAMPLE_RATE, AUDIO3D_AUDIO_OUT_FORMAT_STEREO, &generation);
            if (opened < 0) return AUDIO3D_ERROR_OUT_OF_RESOURCES;
            std::lock_guard lock(g_mutex);
            handle = g_port.audio_out_handle = opened;
            g_port.audio_out_generation = generation;
        }
        GuestAudio3dTest::FlushGate* gate = nullptr;
        {
            std::lock_guard lock(g_mutex);
            associated.reserve(g_port.audio_out_ports.size());
            for (auto& [outputHandle, port] : g_port.audio_out_ports) {
                associated.push_back({outputHandle, &port, {}});
            }
            for (auto& output : associated) {
                output.frames.splice(output.frames.end(), output.port->pending);
                output.port->flushing = output.frames.size();
            }
            if (handle != 0) {
                mixed.splice(mixed.end(), g_port.mixed);
                g_port.flushing_mixed = mixed.size();
            }
            g_port.flushing_pcm_seq = g_port.next_pcm_seq;
            gate = g_port.flush_gate;
        }
        const auto finish = [&](bool completed, bool staleMixedOutput) {
            std::lock_guard lock(g_mutex);
            g_port.mixed.splice(g_port.mixed.begin(), mixed);
            g_port.flushing_mixed = 0;
            if (staleMixedOutput) g_port.audio_out_handle = 0;
            for (auto& output : associated) {
                output.port->pending.splice(output.port->pending.begin(), output.frames);
                output.port->flushing = 0;
            }
            if (completed) {
                for (auto& [objId, obj] : g_port.objects) {
                    (void)objId;
                    while (!obj.pcm_queue.empty() && obj.pcm_queue.front().seq <= g_port.flushing_pcm_seq) {
                        obj.pcm_queue.pop_front();
                    }
                }
            }
            g_port.flushing_pcm_seq = 0;
            g_flush_complete.notify_all();
        };
        int submitted = 0;
        bool staleMixedOutput = false;
        try {
            if (gate != nullptr) {
                gate->snapshot.release();
                if (!gate->advance.try_acquire_for(std::chrono::seconds(10))) throw std::runtime_error("Audio3d: timed out waiting for the test advance");
            }
            if (handle != 0) {
                submitted = SubmitFrames(handle, generation, mixed, true);
                staleMixedOutput = submitted == AUDIO_OUT_ERROR_INVALID_PORT;
            }
            for (auto& output : associated) {
                if (submitted < 0) break;
                submitted = SubmitFrames(output.handle, output.port->generation, output.frames, true);
            }
        } catch (...) {
            finish(false, staleMixedOutput);
            throw;
        }
        finish(submitted == 0, staleMixedOutput);
        return submitted;
    }();
    Report(port_id, AUDIO3D_OBJECT_INVALID, result, __func__, "H", port_id);
    return result;
}

int APS5_VABI sceAudio3dBedWrite2(uint32_t port_id, uint32_t num_channels, uint32_t format, const void* buffer, uint32_t num_samples, uint32_t output_route, bool) {
    std::uint32_t reported_format = format;
    const int result = [&] {
        std::lock_guard lock(g_mutex);
        if (!PortIsOpen(port_id)) return AUDIO3D_ERROR_INVALID_PORT;
        if (num_channels != 2 && num_channels != 6 && num_channels != 8 && (num_channels != 24 || Ps4Process())) return AUDIO3D_ERROR_INVALID_PARAMETER;
        if (format > AUDIO3D_FORMAT_FLOAT) return AUDIO3D_ERROR_INVALID_PARAMETER;
        const bool route_supported = Ps4Process()
            ? output_route <= AUDIO3D_OUTPUT_ROUTE_TV_ONLY && !(output_route == AUDIO3D_OUTPUT_ROUTE_HMU_ONLY && g_port.num_beds == 2)
            : output_route == AUDIO3D_OUTPUT_ROUTE_BOTH;
        if (!route_supported) return AUDIO3D_ERROR_INVALID_PARAMETER;
        if (buffer == nullptr || num_samples == 0) return AUDIO3D_ERROR_INVALID_PARAMETER;
        const std::size_t sample_size = format == AUDIO3D_FORMAT_S16 ? 2u : 4u;
        const auto bufferAddress = reinterpret_cast<std::uintptr_t>(buffer);
        if (bufferAddress % sample_size != 0) return AUDIO3D_ERROR_INVALID_PARAMETER;
        reported_format = format ^ 1;
        const std::uint32_t samples = std::min(num_samples, g_port.frame_samples);
        const std::size_t bytes = static_cast<std::size_t>(samples) * num_channels * sample_size;
        if (g_port.beds.size() >= g_port.queue_depth) return AUDIO3D_ERROR_NOT_READY;
        if (bytes > UINTPTR_MAX - bufferAddress) return AUDIO3D_ERROR_INVALID_PARAMETER;
        constexpr std::size_t copyChunk = 0x10000;
        Audio3dBed bed;
        bool copied = true;
        for (std::size_t offset = 0; copied && offset < bytes; offset += copyChunk) {
            const std::size_t length = std::min(copyChunk, bytes - offset);
            bed.pcm.resize(offset + length);
            copied = GuestCopyIn_nid_no_patch(bed.pcm.data() + offset, reinterpret_cast<const void*>(bufferAddress + offset), length);
        }
        if (!copied) return AUDIO3D_ERROR_INVALID_PARAMETER;
        bed.channels = num_channels;
        bed.format = format;
        bed.samples = samples;
        g_port.beds.push_back(std::move(bed));
        return 0;
    }();
    Report(port_id, AUDIO3D_OBJECT_INVALID, result, __func__, "HUUPU", port_id, num_channels, reported_format, buffer, num_samples);
    return result;
}

int APS5_VABI sceAudio3dBedWrite(uint32_t port_id, uint32_t num_channels, uint32_t format, const void* buffer, uint32_t num_samples) {
    const int result = sceAudio3dBedWrite2(port_id, num_channels, format, buffer, num_samples, AUDIO3D_OUTPUT_ROUTE_BOTH, false);
    Report(port_id, AUDIO3D_OBJECT_INVALID, result, __func__, "HUUPU", port_id, num_channels, format, buffer, num_samples);
    return result;
}

int APS5_VABI sceAudio3dAudioOutOpen(uint32_t port_id, int user_id, std::int32_t type, std::int32_t index, uint32_t len, uint32_t freq, uint32_t param) {
    const int result = [&] {
        std::lock_guard submissionLock(g_submission_mutex);
        {
            std::lock_guard lock(g_mutex);
            if (!PortIsOpen(port_id)) return AUDIO3D_ERROR_INVALID_PORT;
            if (type < 0 || len != g_port.frame_samples) return AUDIO3D_ERROR_INVALID_PARAMETER;
        }
        const int initialized = sceAudioOutInit();
        if (initialized != 0 && initialized != AUDIO_OUT_ERROR_ALREADY_INIT) return initialized;
        if (type >= AUDIO_OUT_PORT_TYPE_COUNT && type != AUDIO_OUT_PORT_TYPE_AUX) return AUDIO_OUT_ERROR_INVALID_PORT_TYPE;
        const bool ps4 = Ps4Process();
        if (ps4 && type == AUDIO_OUT_PORT_TYPE_PERSONAL && (param & AUDIO_OUT_PARAM_BIT_17) != 0) return AUDIO_OUT_ERROR_INVALID_FORMAT;
        const std::uint32_t format = param & 0xFF;
        if (format > AUDIO_OUT_FORMAT_LAST) return AUDIO_OUT_ERROR_INVALID_FORMAT;
        std::uint32_t outputParam = param;
        if (ps4 && (format == AUDIO_OUT_FORMAT_S16_8CH_STD || format == AUDIO_OUT_FORMAT_FLOAT_8CH_STD)) {
            std::int32_t sdk = 0;
            const int sdkResult = sceKernelGetPs4CompiledSdkVersion_nid_no_patch(&sdk);
            if (sdkResult != 0) return sdkResult;
            if (static_cast<std::uint32_t>(sdk) < 0x04000000u) {
                const auto legacyFormat = format == AUDIO_OUT_FORMAT_S16_8CH_STD ? AUDIO_OUT_FORMAT_S16_8CH : AUDIO_OUT_FORMAT_FLOAT_8CH;
                outputParam = (param & ~0xffu) | legacyFormat;
            }
        }
        std::uint64_t generation = 0;
        const int handle = AudioOutOpen_nid_no_patch(type, len, freq, outputParam, &generation);
        if (handle < 0) return handle;
        bool registered = false;
        try {
            std::lock_guard lock(g_mutex);
            if (PortIsOpen(port_id)) {
                g_port.audio_out_ports.insert_or_assign(handle, Audio3dAudioOut{generation, AudioOutBufferBytes(len, outputParam)});
                g_closed_port_audio_outs.erase(handle);
                registered = true;
            }
        } catch (...) {
            AudioOutClose_nid_no_patch(handle, generation);
            throw;
        }
        if (!registered) {
            AudioOutClose_nid_no_patch(handle, generation);
            return AUDIO3D_ERROR_INVALID_PORT;
        }
        return handle;
    }();
    Report(port_id, AUDIO3D_OBJECT_INVALID, result < 0 ? result : 0, __func__, "HUIIUUU", port_id, user_id, type, index, len, freq, param);
    return result;
}

int APS5_VABI sceAudio3dAudioOutClose(std::int32_t handle) {
    const int result = [&] {
        std::lock_guard submissionLock(g_submission_mutex);
        std::uint64_t generation = 0;
        {
            std::lock_guard lock(g_mutex);
            const auto opened = g_port.audio_out_ports.extract(handle);
            if (!opened.empty()) {
                generation = opened.mapped().generation;
            } else {
                const auto closed = g_closed_port_audio_outs.extract(handle);
                if (closed.empty()) return AUDIO3D_ERROR_INVALID_PORT;
                generation = closed.mapped();
            }
        }
        return AudioOutClose_nid_no_patch(handle, generation);
    }();
    if (result == AUDIO3D_ERROR_INVALID_PORT) return result;
    Report(AUDIO3D_PORT_INVALID, AUDIO3D_OBJECT_INVALID, result, __func__, "I", handle);
    return result;
}

int APS5_VABI sceAudio3dAudioOutOutput(std::int32_t handle, const void* ptr) {
    const int result = [&] {
        if (ptr == nullptr) return AUDIO3D_ERROR_INVALID_PARAMETER;
        std::lock_guard lock(g_mutex);
        const auto port = g_port.audio_out_ports.find(handle);
        if (port == g_port.audio_out_ports.end()) return AUDIO3D_ERROR_INVALID_PORT;
        if (port->second.pending.size() + port->second.flushing >= g_port.queue_depth) return AUDIO3D_ERROR_NOT_READY;
        std::vector<std::uint8_t> block(port->second.buffer_bytes);
        const bool copied = GuestCopyIn_nid_no_patch(block.data(), ptr, block.size());
        if (!copied) return AUDIO3D_ERROR_INVALID_PARAMETER;
        port->second.pending.push_back(std::move(block));
        return 0;
    }();
    Report(AUDIO3D_PORT_INVALID, AUDIO3D_OBJECT_INVALID, result, __func__, "IP", handle, ptr);
    return result;
}

int APS5_VABI sceAudio3dAudioOutOutputs(AudioOutOutputParam* param, uint32_t num) {
    std::uint32_t i = 0;
    const auto address = reinterpret_cast<std::uintptr_t>(param);
    const int result = [&] {
        if (param == nullptr || num == 0) return AUDIO3D_ERROR_INVALID_PARAMETER;
        if (num > (UINTPTR_MAX - address) / sizeof(AudioOutOutputParam)) return AUDIO3D_ERROR_INVALID_PARAMETER;
        for (; i < num; ++i) {
            AudioOutOutputParam entry{};
            const auto* source = reinterpret_cast<const void*>(address + static_cast<std::uintptr_t>(i) * sizeof(AudioOutOutputParam));
            const bool copied = GuestCopyIn_nid_no_patch(&entry, source, sizeof(entry));
            if (!copied) return AUDIO3D_ERROR_INVALID_PARAMETER;
            const int output = sceAudio3dAudioOutOutput(entry.handle, entry.ptr);
            if (output < 0) return output;
        }
        return 0;
    }();
    const AudioOutOutputParam* reportedParam = param != nullptr
        ? reinterpret_cast<const AudioOutOutputParam*>(address + static_cast<std::uintptr_t>(i) * sizeof(AudioOutOutputParam))
        : nullptr;
    Report(AUDIO3D_PORT_INVALID, AUDIO3D_OBJECT_INVALID, result, __func__, "PU", reportedParam, num);
    return result;
}

const char* APS5_VABI sceAudio3dStrError(std::int32_t error) {
    static constexpr const char* descriptions[]{
        "port does not exist", "object does not exist", "invalid parameter",
        "out of memory", "out of resources", "not ready"
    };
    const auto index = static_cast<std::uint32_t>(error) - 0x80EA0002u;
    return index < std::size(descriptions) ? descriptions[index] : "(unknown)";
}

int APS5_VABI sceAudio3dPortOpenEx(int user_id, const Audio3dOpenParameters* parameters, uint32_t* id) {
    return sceAudio3dPortOpen(user_id, parameters, id);
}

int APS5_VABI sceAudio3dPortCreate(uint32_t granularity, uint32_t rate, int64_t reserved, uint32_t* id) {
    const int result = [&] {
        if (reserved != 0) return AUDIO3D_ERROR_INVALID_PARAMETER;
        Audio3dOpenParameters parameters{};
        parameters.size_this = 0x10;
        parameters.granularity = granularity;
        parameters.rate = rate;
        return sceAudio3dPortOpen(AUDIO3D_USER_ID_SYSTEM, &parameters, id);
    }();
    if (CallReportsRegistered()) {
        const std::uint32_t port_id = ReportedPortId(id);
        Report(port_id, AUDIO3D_OBJECT_INVALID, result, __func__, "H", port_id);
    }
    return result;
}

int APS5_VABI sceAudio3dPortDestroy(uint32_t port_id) {
    const int result = [&] {
        {
            std::lock_guard lock(g_mutex);
            if (!PortIsOpen(port_id)) return AUDIO3D_ERROR_INVALID_PORT;
        }
        return sceAudio3dPortClose(port_id);
    }();
    Report(port_id, AUDIO3D_OBJECT_INVALID, result, __func__, "H", port_id);
    return result;
}

int APS5_VABI sceAudio3dPortGetStatus(uint32_t port_id, uint32_t* status, char* description, size_t description_size) {
    const int result = [&] {
        std::lock_guard lock(g_mutex);
        if (!PortIsOpen(port_id)) return AUDIO3D_ERROR_INVALID_PORT;
        if (status != nullptr) {
            const uint32_t val = AUDIO3D_STATUS_DOWNMIX;
            const bool copied = GuestCopyOut_nid_no_patch(status, &val, sizeof(val));
            if (!copied) return AUDIO3D_ERROR_INVALID_PARAMETER;
        }
        if (description != nullptr && description_size != 0) {
            constexpr char text[] = "Downmix ()";
            const std::size_t length = std::min(description_size - 1, sizeof(text) - 1);
            char localDesc[sizeof(text)]{};
            std::memcpy(localDesc, text, length);
            localDesc[length] = '\0';
            const bool copied = GuestCopyOut_nid_no_patch(description, localDesc, length + 1);
            if (!copied) return AUDIO3D_ERROR_INVALID_PARAMETER;
        }
        return 0;
    }();
    Report(port_id, AUDIO3D_OBJECT_INVALID, result, __func__, "H", port_id);
    return result;
}

int APS5_VABI sceAudio3dReportRegisterHandler(uint32_t type, Audio3dReportHandler handler, void* user_data, uint64_t* handle) {
    if (type >= AUDIO3D_REPORT_TYPES) return AUDIO3D_REPORT_ERROR_INVALID_TYPE;
    if (handler == nullptr) return AUDIO3D_REPORT_ERROR_INVALID_HANDLER;
    int result = AUDIO3D_REPORT_ERROR_FULL;
    std::uint64_t registered = AUDIO3D_REPORT_HANDLE_INVALID;
    {
        std::lock_guard lock(g_report_mutex);
        Audio3dReportSlot* const slot = std::find_if(std::begin(g_report_slots[type]), std::end(g_report_slots[type]),
            [](const Audio3dReportSlot& candidate) { return candidate.handler == nullptr; });
        if (slot != std::end(g_report_slots[type])) {
            *slot = Audio3dReportSlot{handler, user_data};
            if (type == AUDIO3D_REPORT_TYPE_CALL) ++g_call_report_handlers;
            registered = reinterpret_cast<std::uintptr_t>(slot);
            result = 0;
        }
        if (handle != nullptr) {
            const bool copied = GuestCopyOut_nid_no_patch(handle, &registered, sizeof(registered));
            if (!copied) {
                if (result == 0) {
                    *slot = Audio3dReportSlot{};
                    if (type == AUDIO3D_REPORT_TYPE_CALL) --g_call_report_handlers;
                }
                throw std::runtime_error("sceAudio3dReportRegisterHandler: unwritable guest handle");
            }
        }
    }
    return result;
}

int APS5_VABI sceAudio3dReportUnregisterHandler(uint64_t handle) {
    if (handle == AUDIO3D_REPORT_HANDLE_INVALID) return AUDIO3D_REPORT_ERROR_INVALID_HANDLE;
    std::lock_guard lock(g_report_mutex);
    for (std::uint32_t type = 0; type < AUDIO3D_REPORT_TYPES; ++type) {
        for (Audio3dReportSlot& slot : g_report_slots[type]) {
            if (reinterpret_cast<std::uintptr_t>(&slot) != handle || slot.handler == nullptr) continue;
            slot = Audio3dReportSlot{};
            if (type == AUDIO3D_REPORT_TYPE_CALL) --g_call_report_handlers;
            return 0;
        }
    }
    return AUDIO3D_REPORT_ERROR_INVALID_HANDLE;
}

static_assert(sizeof(Audio3dSpeakerArrayParameters) == 0x20);

size_t APS5_VABI sceAudio3dGetSpeakerArrayMemorySize(uint32_t num_speakers, uint8_t is_3d) {
    return sceAudioOut2GetSpeakerArrayMemorySize(num_speakers, is_3d, 0);
}

int APS5_VABI sceAudio3dCreateSpeakerArray(AudioOut2SpeakerArrayHandle* handle, const Audio3dSpeakerArrayParameters* parameters) {
    if (!handle || !parameters) return AUDIO3D_ERROR_INVALID_PARAMETER;
    unsigned char extended[0x28] = {};
    const bool copiedIn = GuestCopyIn_nid_no_patch(extended, parameters, sizeof(*parameters));
    if (!copiedIn) return AUDIO3D_ERROR_INVALID_PARAMETER;
    AudioOut2SpeakerArrayHandle localHandle = nullptr;
    const int result = sceAudioOut2SpeakerArrayCreate(&localHandle, extended, nullptr);
    if (result != 0) return result;
    const bool copiedOut = GuestCopyOut_nid_no_patch(handle, &localHandle, sizeof(localHandle));
    if (!copiedOut) {
        sceAudioOut2SpeakerArrayDestroy(localHandle);
        return AUDIO3D_ERROR_INVALID_PARAMETER;
    }
    return 0;
}

int APS5_VABI sceAudio3dDeleteSpeakerArray(AudioOut2SpeakerArrayHandle handle) {
    return sceAudioOut2SpeakerArrayDestroy(handle);
}

int APS5_VABI sceAudio3dGetSpeakerArrayMixCoefficients(AudioOut2SpeakerArrayHandle handle, AudioOut2Position pos, float spread, float* coefficients, uint32_t num_coefficients) {
    return sceAudioOut2GetSpeakerArrayCoefficients(handle, pos, spread, coefficients, num_coefficients, 0, 0.1f);
}

int APS5_VABI sceAudio3dGetSpeakerArrayMixCoefficients2(AudioOut2SpeakerArrayHandle handle, AudioOut2Position pos, float spread, float* coefficients, uint32_t num_coefficients, uint8_t height_aware, float downmix_spread_radius) {
    return sceAudioOut2GetSpeakerArrayCoefficients(handle, pos, spread, coefficients, num_coefficients, height_aware, downmix_spread_radius);
}

}

void GuestAudio3dTest::SetFlushGate_nid_no_patch(FlushGate* gate) {
    std::lock_guard lock(g_mutex);
    g_port.flush_gate = gate;
}
