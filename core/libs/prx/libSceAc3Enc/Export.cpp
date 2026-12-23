#include "prx/libSceAc3Enc/include/Api.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <cstddef>
#include "SceTypes.hpp"
#include "prx/libSceAjm.native/include/Api.hpp"
#include "prx/libSceAjmi/include/Api.hpp"
#include "prx/libSceAjmi/include/InventoryExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/PreciseWait.hpp"
#include <cerrno>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace {

constexpr int SCE_AC3ENC_ERROR_INVALID_HANDLE = static_cast<int>(0x80E00001);
constexpr int SCE_AC3ENC_ERROR_NOT_ENCODING = static_cast<int>(0x80E00009);
constexpr int32_t SCE_AC3ENC_ERROR_INVALID_POINTER = static_cast<int32_t>(0x80E00002u);
constexpr int32_t SCE_AC3ENC_ERROR_SETUP_FAILED = static_cast<int32_t>(0x80E00000u);
constexpr int32_t SCE_AC3ENC_ERROR_ALREADY_CREATED = static_cast<int32_t>(0x80E00008u);
constexpr int32_t SCE_AC3ENC_ERROR_AJM_UNAVAILABLE = static_cast<int32_t>(0x80E0000Au);
constexpr int32_t AJMI_ERROR_RETRY = static_cast<int32_t>(0x80931007u);
constexpr int32_t AJMI_ERROR_WAIT = static_cast<int32_t>(0x80931006u);
constexpr int32_t AJM_ERROR_OUT_OF_RESOURCES = static_cast<int32_t>(0x80930007u);
constexpr std::uint32_t InvalidInstance = std::numeric_limits<std::uint32_t>::max();

std::mutex g_mutex;
std::uint32_t g_context = 0;
std::int32_t g_handle = -1;

int32_t MapAjmError(int32_t error) {
    if (error == AJMI_ERROR_RETRY || error == AJM_ERROR_OUT_OF_RESOURCES) {
        return SCE_AC3ENC_ERROR_AJM_UNAVAILABLE;
    }
    return error;
}

template <typename Operation>
int32_t RetryAjmi(Operation operation) {
    for (;;) {
        const int32_t result = operation();
        if (result != AJMI_ERROR_RETRY) return result;
#ifdef _WIN32
        PreciseSleepUs(1000);
#else
        std::this_thread::sleep_for(std::chrono::microseconds(1000));
#endif
    }
}

int32_t DestroyInstance(std::uint32_t instance) {
    return RetryAjmi([&] { return sceAjmiInstanceDestroy(g_context, instance); });
}

struct PendingEncoder {
    std::uint32_t instance = InvalidInstance;

    ~PendingEncoder() {
        if (instance != InvalidInstance) DestroyInstance(instance);
    }
};

bool WriteOutput(std::int32_t* destination, std::int32_t value) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, &value, sizeof(value));
    errno = savedErrno;
    return copied;
}

bool IsActiveHandle(std::int32_t handle) {
    return handle != -1 && handle == g_handle;
}

int UnsupportedWithHandle(std::int32_t handle, const char* function) {
    std::lock_guard lock(g_mutex);
    if (!IsActiveHandle(handle)) return SCE_AC3ENC_ERROR_INVALID_HANDLE;
    NotImplemented_nid_no_patch(function);
}

std::uint32_t ReadParam(const void* param, std::size_t offset) {
    std::uint32_t value = 0;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&value, static_cast<const std::byte*>(param) + offset, sizeof(value));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("sceAc3EncCreateEncoder: unreadable parameters");
    return value;
}

}

extern "C" {

int32_t APS5_VABI sceAc3EncCreateEncoder(int32_t* handle, const void* param, int32_t* status) {
    std::lock_guard lock(g_mutex);
    if (g_handle != -1) {
        return SCE_AC3ENC_ERROR_ALREADY_CREATED;
    }
    if (handle == nullptr || param == nullptr) {
        return SCE_AC3ENC_ERROR_INVALID_POINTER;
    }
    if (ReadParam(param, 0x04) != 6) {
        return static_cast<int32_t>(0x80E00003u);
    }
    if (ReadParam(param, 0x08) != 48000) {
        return static_cast<int32_t>(0x80E00004u);
    }
    if (ReadParam(param, 0x0c) != 640000) {
        return static_cast<int32_t>(0x80E00005u);
    }
    const std::uint32_t mode = ReadParam(param, 0x10);
    if (mode != 0 && mode != 1) {
        return static_cast<int32_t>(0x80E00006u);
    }
    if (ReadParam(param, 0x14) != 0) {
        return static_cast<int32_t>(0x80E00007u);
    }
    if (g_context == 0) {
        std::uint32_t context = 0;
        const int32_t initialized = RetryAjmi([&] { return sceAjmiInitialize(0, &context); });
        if (initialized < 0) return MapAjmError(initialized);
        g_context = context;
    }

    PendingEncoder encoder;
    const int32_t created = sceAjmiInstanceCreate(g_context, AJM_CODEC_AC3_ENCODER, 0x31u | (mode << 8), &encoder.instance);
    if (created < 0) return MapAjmError(created);

    const AjmAc3EncoderSetup setup{6, 48000, 640000, mode * 2, {0, 1, 1, 0, 0}};
    std::array<std::uint8_t, 0x40> job{};
    std::array<std::int32_t, 2> jobStatus{};
    std::uint32_t batch = 0;
    sceAjmiBatchJobControlBufferRa_nid_no_patch(job.data(), encoder.instance, AJM_AC3_ENCODER_SETUP_FLAGS,
                                               &setup, sizeof(setup), jobStatus.data(), sizeof(jobStatus),
                                               __builtin_return_address(0));
    const int32_t started = sceAjmiBatchStartBuffer(g_context, job.data(), job.size(), 0x28, nullptr, &batch);
    if (started < 0) return MapAjmError(started);

    const int32_t waited = sceAjmiBatchWait(g_context, batch, std::numeric_limits<std::uint32_t>::max(), nullptr);
    if (waited == AJMI_ERROR_WAIT) return SCE_AC3ENC_ERROR_AJM_UNAVAILABLE;
    if (waited < 0) return MapAjmError(waited);
    if (jobStatus[0] != 0 && status && !WriteOutput(status, jobStatus[0])) return SCE_AC3ENC_ERROR_INVALID_POINTER;
    if (jobStatus[0] < 0) return SCE_AC3ENC_ERROR_SETUP_FAILED;

    const auto id = static_cast<std::int32_t>(encoder.instance);
    if (!WriteOutput(handle, id)) return SCE_AC3ENC_ERROR_INVALID_POINTER;
    g_handle = id;
    encoder.instance = InvalidInstance;
    return waited;
}

int APS5_VABI sceAc3EncDeleteEncoder(std::int32_t handle) {
    std::lock_guard lock(g_mutex);
    if (!IsActiveHandle(handle)) return SCE_AC3ENC_ERROR_INVALID_HANDLE;
    const int result = DestroyInstance(static_cast<std::uint32_t>(handle));
    g_handle = -1;
    return result;
}

int APS5_VABI sceAc3EncEncode(std::int32_t handle) {
    return UnsupportedWithHandle(handle, __func__);
}

int APS5_VABI sceAc3EncEncodeAsync(std::int32_t handle) {
    return UnsupportedWithHandle(handle, __func__);
}

int APS5_VABI sceAc3EncFlush(std::int32_t handle) {
    return UnsupportedWithHandle(handle, __func__);
}

int APS5_VABI sceAc3EncIsEncoding() {
    return 0;
}

int APS5_VABI sceAc3EncWaitEncode() {
    return SCE_AC3ENC_ERROR_NOT_ENCODING;
}

}
