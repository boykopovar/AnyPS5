#include "prx/libSceSrcUtl/include/Api.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <memory>
#include <new>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libSceAjm.native/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libkernel_sys/include/AdditionalExports.hpp"
#include "prx/libkernel_sys/include/Api.hpp"

namespace {

constexpr int SRC_UTILITY_ERROR_INVALID_HANDLE = static_cast<int>(0x815D0000);
constexpr int SRC_UTILITY_ERROR_INVALID_POINTER = static_cast<int>(0x815D0001);
constexpr int SRC_UTILITY_ERROR_INVALID_CHANNELS = static_cast<int>(0x815D0002);
constexpr int SRC_UTILITY_ERROR_INVALID_MODE = static_cast<int>(0x815D0003);
constexpr int SRC_UTILITY_ERROR_INVALID_INPUT_RATE = static_cast<int>(0x815D0004);
constexpr int SRC_UTILITY_ERROR_INVALID_OUTPUT_RATE = static_cast<int>(0x815D0005);
constexpr int SRC_UTILITY_ERROR_AJM = static_cast<int>(0x815D0009);
constexpr int SRC_UTILITY_ERROR_FLUSHED = static_cast<int>(0x815D000A);

constexpr int SRC_UTILITY_HANDLE_SIZE = 0x9678;
constexpr std::size_t SRC_UTILITY_CHANNELS_OFFSET = 0x00;
constexpr std::size_t SRC_UTILITY_MODE_OFFSET = 0x04;
constexpr std::size_t SRC_UTILITY_INPUT_RATE_OFFSET = 0x08;
constexpr std::size_t SRC_UTILITY_OUTPUT_RATE_OFFSET = 0x0C;
constexpr std::size_t SRC_UTILITY_OWNS_CONTEXT_OFFSET = 0x10;
constexpr std::size_t SRC_UTILITY_AJM_INSTANCE_OFFSET = 0x14;
constexpr std::size_t SRC_UTILITY_PRIORITY_OFFSET = 0x2C;
constexpr std::size_t SRC_UTILITY_STATE_OFFSET = 0x30;
constexpr std::size_t SRC_UTILITY_MAGIC_OFFSET = 0x9470;
constexpr std::size_t SRC_UTILITY_AJM_CONTEXT_OFFSET = 0x9478;

constexpr std::uint32_t SRC_UTILITY_DEFAULT_PRIORITY = 0x28;
constexpr std::uint32_t SRC_UTILITY_STATE_READY = 0;
constexpr std::uint32_t SRC_UTILITY_STATE_FLUSHED = 2;
constexpr std::uint64_t SRC_UTILITY_MAGIC = 0xDEADBEEFBAADF00Dull;
constexpr std::uint32_t SRC_UTILITY_MAX_CHANNELS = 8;
constexpr std::uint32_t SRC_UTILITY_MAX_MODE = 2;
constexpr std::uint32_t SRC_UTILITY_INPUT_RATES[] = {22050, 24000, 32000, 44100, 48000, 64000, 88200, 96000, 128000, 176400, 192000};
constexpr std::uint32_t SRC_UTILITY_OUTPUT_RATES[] = {44100, 48000, 96000, 192000};

constexpr std::uint32_t AJM_CODEC_SRC = 19;
constexpr std::uint64_t AJM_FORMAT_ENCODING_FLOAT = 2ull << 7u;
constexpr std::uint64_t AJM_CONTROL_INITIALIZE = 1ull << 14u;
constexpr std::uint64_t AJM_SIDEBAND_STREAM = 1ull << 47u;

struct AjmSidebandResult {
    std::int32_t result;
    std::int32_t internalResult;
};

struct AjmSidebandStream {
    std::int32_t inputConsumed;
    std::int32_t outputWritten;
    std::uint64_t totalDecodedSamples;
};

struct AjmSidebandRunResult {
    AjmSidebandResult status;
    AjmSidebandStream stream;
};

struct AjmSidebandResampleInfo {
    float ratio;
    std::int32_t samples;
    std::uint32_t reserved[8];
};

struct AjmSidebandResampleResult {
    AjmSidebandResult status;
    AjmSidebandResampleInfo info;
};

template <std::size_t N>
bool IsRate(const std::uint32_t (&rates)[N], std::uint32_t rate) {
    return std::find(std::begin(rates), std::end(rates), rate) != std::end(rates);
}

template <std::size_t N>
std::size_t RateIndex(const std::uint32_t (&rates)[N], int rate) {
    return static_cast<std::size_t>(std::find(std::begin(rates), std::end(rates), static_cast<std::uint32_t>(rate)) - std::begin(rates));
}

std::array<std::atomic<int>, std::size(SRC_UTILITY_INPUT_RATES) * std::size(SRC_UTILITY_OUTPUT_RATES)> g_delaySamples{};

int ResampleCore(void* handle, std::int32_t inputSamples, const void* inputBuffer, std::int32_t maxOutputSamples, void* outputBuffer, std::uint32_t* outputSamples, bool guestBuffers);

int MeasureDelaySamples(std::uint32_t inputRate, std::uint32_t outputRate, int& delay) {
    std::vector<std::uint8_t> handle(SRC_UTILITY_HANDLE_SIZE);
    const std::vector<float> input(inputRate);
    std::vector<float> output(outputRate);
    if (const int status = sceSrcUtilityInitialize(1, 0, inputRate, outputRate, handle.data())) return status;
    const std::unique_ptr<std::uint8_t, decltype(&sceSrcUtilityFinalize)> finalize(handle.data(), &sceSrcUtilityFinalize);
    std::uint32_t produced = 0;
    const int status = ResampleCore(handle.data(), static_cast<std::int32_t>(inputRate), input.data(), static_cast<std::int32_t>(outputRate), output.data(), &produced, false);
    if (status != 0) return status;
    delay = static_cast<int>(outputRate - produced);
    return 0;
}

bool CopyInPreserveErrno(void* dst, const void* src, std::size_t bytes) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(dst, src, bytes);
    errno = savedErrno;
    return ok;
}

bool CopyOutPreserveErrno(void* dst, const void* src, std::size_t bytes) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(dst, src, bytes);
    errno = savedErrno;
    return ok;
}

bool ProbeGuestReadable(const void* address, std::size_t bytes) {
    try {
        GuestArena::GuestArenaPrepareHostRead_nid_no_patch(address, bytes);
        return GuestReadable_nid_no_patch(address, bytes);
    } catch (...) {
        return false;
    }
}

bool ProbeGuestWritable(void* address, std::size_t bytes) {
    try {
        return GuestWritable_nid_no_patch(address, bytes);
    } catch (...) {
        return false;
    }
}

bool HandleIsInitialized(const void* handle) {
    if (handle == nullptr) return false;
    std::uint64_t magic = 0;
    if (!CopyInPreserveErrno(&magic, static_cast<const std::byte*>(handle) + SRC_UTILITY_MAGIC_OFFSET, sizeof(magic))) return false;
    return magic == SRC_UTILITY_MAGIC;
}

int CheckParameters(std::uint32_t channels, std::uint32_t mode, std::uint32_t inputRate, std::uint32_t outputRate) {
    if (channels == 0 || channels > SRC_UTILITY_MAX_CHANNELS) return SRC_UTILITY_ERROR_INVALID_CHANNELS;
    if (mode > SRC_UTILITY_MAX_MODE) return SRC_UTILITY_ERROR_INVALID_MODE;
    if (!IsRate(SRC_UTILITY_INPUT_RATES, inputRate)) return SRC_UTILITY_ERROR_INVALID_INPUT_RATE;
    if (!IsRate(SRC_UTILITY_OUTPUT_RATES, outputRate)) return SRC_UTILITY_ERROR_INVALID_OUTPUT_RATE;
    return 0;
}

bool ReadHandleWord(const void* handle, std::size_t offset, std::uint32_t& value) {
    return CopyInPreserveErrno(&value, static_cast<const std::byte*>(handle) + offset, sizeof(value));
}

bool WriteHandleWord(void* handle, std::size_t offset, std::uint32_t value) {
    return CopyOutPreserveErrno(static_cast<std::byte*>(handle) + offset, &value, sizeof(value));
}

int EffectivePriority(std::uint32_t priority) {
    if (priority < static_cast<std::uint32_t>(SCE_AJM_PRIORITY_MIN)) return SCE_AJM_PRIORITY_MIN;
    if (priority > static_cast<std::uint32_t>(SCE_AJM_PRIORITY_MAX)) return SCE_AJM_PRIORITY_MAX;
    return static_cast<int>(priority);
}

int QueryDelaySamples(std::uint32_t ajmContext, std::uint32_t ajmInstance, std::uint32_t priority, std::uint32_t& delayOut) {
    alignas(16) std::array<std::uint8_t, 512> batchBuffer{};
    AjmBatchInfo batch{};
    if (sceAjmBatchInitialize(batchBuffer.data(), batchBuffer.size(), &batch) != 0) return SRC_UTILITY_ERROR_AJM;
    AjmSidebandResampleResult sideband{};
    if (sceAjmBatchJobGetResampleInfo(&batch, ajmInstance, &sideband) != 0) return SRC_UTILITY_ERROR_AJM;
    std::uint32_t batchId = 0;
    AjmBatchError error{};
    if (sceAjmBatchStart(ajmContext, &batch, EffectivePriority(priority), &error, &batchId) != 0) return SRC_UTILITY_ERROR_AJM;
    if (sceAjmBatchWait(ajmContext, batchId, 0xFFFFFFFFu, &error) != 0) return SRC_UTILITY_ERROR_AJM;
    if (sideband.status.result != 0) return SRC_UTILITY_ERROR_AJM;
    delayOut = sideband.info.samples > 0 ? static_cast<std::uint32_t>(sideband.info.samples) : 0u;
    return 0;
}

int InitializeHandle(void* handle, std::uint32_t ajmContext, bool ownsContext, std::uint32_t channels, std::uint32_t mode, std::uint32_t inputRate, std::uint32_t outputRate) {
    std::vector<std::uint8_t> zeros(SRC_UTILITY_HANDLE_SIZE, 0);
    if (!CopyOutPreserveErrno(handle, zeros.data(), zeros.size())) return SRC_UTILITY_ERROR_INVALID_HANDLE;

    std::uint32_t instance = 0;
    if (sceAjmInstanceCreate(ajmContext, AJM_CODEC_SRC, AJM_FORMAT_ENCODING_FLOAT, &instance) != 0) return SRC_UTILITY_ERROR_AJM;

    const std::array<std::uint32_t, 4> initParams = {channels, mode, inputRate, outputRate};
    alignas(16) std::array<std::uint8_t, 512> batchBuffer{};
    AjmBatchInfo batch{};
    AjmSidebandResult sideband{};
    std::uint32_t batchId = 0;
    AjmBatchError error{};
    if (sceAjmBatchInitialize(batchBuffer.data(), batchBuffer.size(), &batch) != 0 ||
        sceAjmBatchJobControl(&batch, instance, AJM_CONTROL_INITIALIZE, initParams.data(), sizeof(initParams), &sideband, sizeof(sideband)) != 0 ||
        sceAjmBatchStart(ajmContext, &batch, static_cast<int>(SRC_UTILITY_DEFAULT_PRIORITY), &error, &batchId) != 0 ||
        sceAjmBatchWait(ajmContext, batchId, 0xFFFFFFFFu, &error) != 0 ||
        sideband.result != 0) {
        sceAjmInstanceDestroy(ajmContext, instance);
        return SRC_UTILITY_ERROR_AJM;
    }

    const std::uint64_t magic = SRC_UTILITY_MAGIC;
    if (!WriteHandleWord(handle, SRC_UTILITY_CHANNELS_OFFSET, channels) ||
        !WriteHandleWord(handle, SRC_UTILITY_MODE_OFFSET, mode) ||
        !WriteHandleWord(handle, SRC_UTILITY_INPUT_RATE_OFFSET, inputRate) ||
        !WriteHandleWord(handle, SRC_UTILITY_OUTPUT_RATE_OFFSET, outputRate) ||
        !WriteHandleWord(handle, SRC_UTILITY_OWNS_CONTEXT_OFFSET, ownsContext ? 1u : 0u) ||
        !WriteHandleWord(handle, SRC_UTILITY_AJM_INSTANCE_OFFSET, instance) ||
        !WriteHandleWord(handle, SRC_UTILITY_PRIORITY_OFFSET, SRC_UTILITY_DEFAULT_PRIORITY) ||
        !WriteHandleWord(handle, SRC_UTILITY_STATE_OFFSET, SRC_UTILITY_STATE_READY) ||
        !WriteHandleWord(handle, SRC_UTILITY_AJM_CONTEXT_OFFSET, ajmContext) ||
        !CopyOutPreserveErrno(static_cast<std::byte*>(handle) + SRC_UTILITY_MAGIC_OFFSET, &magic, sizeof(magic))) {
        sceAjmInstanceDestroy(ajmContext, instance);
        return SRC_UTILITY_ERROR_INVALID_HANDLE;
    }
    return 0;
}

int ResampleCore(void* handle, std::int32_t inputSamples, const void* inputBuffer, std::int32_t maxOutputSamples, void* outputBuffer, std::uint32_t* outputSamples, bool guestBuffers) {
    if (!HandleIsInitialized(handle)) return SRC_UTILITY_ERROR_INVALID_HANDLE;
    if (inputSamples < 0 || maxOutputSamples < 0 || outputSamples == nullptr) return SRC_UTILITY_ERROR_INVALID_POINTER;
    if ((inputSamples > 0 && inputBuffer == nullptr) || (maxOutputSamples > 0 && outputBuffer == nullptr)) return SRC_UTILITY_ERROR_INVALID_POINTER;
    std::uint32_t state = 0;
    if (!ReadHandleWord(handle, SRC_UTILITY_STATE_OFFSET, state)) return SRC_UTILITY_ERROR_INVALID_HANDLE;
    if (state == SRC_UTILITY_STATE_FLUSHED) return SRC_UTILITY_ERROR_FLUSHED;

    std::uint32_t channels = 0;
    std::uint32_t ajmInstance = 0;
    std::uint32_t priority = 0;
    std::uint32_t ajmContext = 0;
    if (!ReadHandleWord(handle, SRC_UTILITY_CHANNELS_OFFSET, channels) ||
        !ReadHandleWord(handle, SRC_UTILITY_AJM_INSTANCE_OFFSET, ajmInstance) ||
        !ReadHandleWord(handle, SRC_UTILITY_PRIORITY_OFFSET, priority) ||
        !ReadHandleWord(handle, SRC_UTILITY_AJM_CONTEXT_OFFSET, ajmContext)) {
        return SRC_UTILITY_ERROR_INVALID_HANDLE;
    }
    if (channels == 0 || channels > SRC_UTILITY_MAX_CHANNELS) return SRC_UTILITY_ERROR_INVALID_HANDLE;

    const std::size_t frameBytes = static_cast<std::size_t>(channels) * sizeof(float);
    const std::size_t inBytes = static_cast<std::size_t>(inputSamples) * frameBytes;
    const std::size_t outBytes = static_cast<std::size_t>(maxOutputSamples) * frameBytes;
    if (guestBuffers && outBytes > 0 && !ProbeGuestWritable(outputBuffer, outBytes)) return SRC_UTILITY_ERROR_INVALID_POINTER;
    if (guestBuffers && inBytes > 0 && !ProbeGuestReadable(inputBuffer, inBytes)) return SRC_UTILITY_ERROR_INVALID_POINTER;
    std::vector<std::uint8_t> inLocal;
    try {
        inLocal.resize(inBytes);
    } catch (const std::bad_alloc&) {
        return SRC_UTILITY_ERROR_INVALID_POINTER;
    }
    if (inBytes > 0 && !CopyInPreserveErrno(inLocal.data(), inputBuffer, inBytes)) return SRC_UTILITY_ERROR_INVALID_POINTER;
    std::vector<std::uint8_t> outLocal;
    try {
        outLocal.resize(outBytes);
    } catch (const std::bad_alloc&) {
        return SRC_UTILITY_ERROR_INVALID_POINTER;
    }

    alignas(16) std::array<std::uint8_t, 512> batchBuffer{};
    AjmBatchInfo batch{};
    AjmSidebandRunResult sideband{};
    std::uint32_t batchId = 0;
    AjmBatchError error{};
    if (sceAjmBatchInitialize(batchBuffer.data(), batchBuffer.size(), &batch) != 0 ||
        sceAjmBatchJobRun(&batch, ajmInstance, AJM_SIDEBAND_STREAM, inLocal.data(), inLocal.size(), outLocal.data(), outLocal.size(), &sideband, sizeof(sideband)) != 0 ||
        sceAjmBatchStart(ajmContext, &batch, EffectivePriority(priority), &error, &batchId) != 0 ||
        sceAjmBatchWait(ajmContext, batchId, 0xFFFFFFFFu, &error) != 0 ||
        sideband.status.result != 0) {
        return SRC_UTILITY_ERROR_AJM;
    }

    const std::size_t writtenBytes = sideband.stream.outputWritten > 0 ? static_cast<std::size_t>(sideband.stream.outputWritten) : 0u;
    const std::uint32_t producedSamples = static_cast<std::uint32_t>(writtenBytes / frameBytes);
    if (writtenBytes > 0 && !CopyOutPreserveErrno(outputBuffer, outLocal.data(), writtenBytes)) return SRC_UTILITY_ERROR_INVALID_POINTER;
    if (!CopyOutPreserveErrno(outputSamples, &producedSamples, sizeof(producedSamples))) return SRC_UTILITY_ERROR_INVALID_POINTER;
    return 0;
}

}

extern "C" {

int APS5_VABI sceSrcUtilityCreateEx(const std::uint32_t* context, std::uint32_t channels, std::uint32_t mode, std::uint32_t inputRate, std::uint32_t outputRate, void* handle) {
    if (context == nullptr) return SRC_UTILITY_ERROR_INVALID_POINTER;
    if (handle == nullptr) return SRC_UTILITY_ERROR_INVALID_HANDLE;
    const int status = CheckParameters(channels, mode, inputRate, outputRate);
    if (status != 0) return status;
    std::uint32_t ajmContext = 0;
    if (!CopyInPreserveErrno(&ajmContext, context, sizeof(ajmContext))) return SRC_UTILITY_ERROR_INVALID_POINTER;
    return InitializeHandle(handle, ajmContext, false, channels, mode, inputRate, outputRate);
}

int APS5_VABI sceSrcUtilityDeleteEx(void* handle) {
    if (!HandleIsInitialized(handle)) return SRC_UTILITY_ERROR_INVALID_HANDLE;
    std::uint32_t ajmContext = 0;
    std::uint32_t ajmInstance = 0;
    if (!ReadHandleWord(handle, SRC_UTILITY_AJM_CONTEXT_OFFSET, ajmContext) ||
        !ReadHandleWord(handle, SRC_UTILITY_AJM_INSTANCE_OFFSET, ajmInstance)) {
        return SRC_UTILITY_ERROR_INVALID_HANDLE;
    }
    sceAjmInstanceDestroy(ajmContext, ajmInstance);
    const std::uint64_t clearedMagic = 0;
    if (!CopyOutPreserveErrno(static_cast<std::byte*>(handle) + SRC_UTILITY_MAGIC_OFFSET, &clearedMagic, sizeof(clearedMagic))) {
        return SRC_UTILITY_ERROR_INVALID_HANDLE;
    }
    return 0;
}

int APS5_VABI sceSrcUtilityFinalize(void* handle) {
    if (!HandleIsInitialized(handle)) return SRC_UTILITY_ERROR_INVALID_HANDLE;
    std::uint32_t ajmContext = 0;
    std::uint32_t ajmInstance = 0;
    std::uint32_t ownsContext = 0;
    if (!ReadHandleWord(handle, SRC_UTILITY_AJM_CONTEXT_OFFSET, ajmContext) ||
        !ReadHandleWord(handle, SRC_UTILITY_AJM_INSTANCE_OFFSET, ajmInstance) ||
        !ReadHandleWord(handle, SRC_UTILITY_OWNS_CONTEXT_OFFSET, ownsContext)) {
        return SRC_UTILITY_ERROR_INVALID_HANDLE;
    }
    sceAjmInstanceDestroy(ajmContext, ajmInstance);
    if (ownsContext != 0) sceAjmFinalize(ajmContext);
    const std::uint64_t clearedMagic = 0;
    if (!CopyOutPreserveErrno(static_cast<std::byte*>(handle) + SRC_UTILITY_MAGIC_OFFSET, &clearedMagic, sizeof(clearedMagic))) {
        return SRC_UTILITY_ERROR_INVALID_HANDLE;
    }
    return 0;
}

int APS5_VABI sceSrcUtilityFlush(void* handle, std::int32_t maxOutputSamples, void* outputBuffer, std::uint32_t* outputSamples) {
    if (!HandleIsInitialized(handle)) return SRC_UTILITY_ERROR_INVALID_HANDLE;
    if (maxOutputSamples < 0 || outputBuffer == nullptr || outputSamples == nullptr) return SRC_UTILITY_ERROR_INVALID_POINTER;
    std::uint32_t state = 0;
    if (!ReadHandleWord(handle, SRC_UTILITY_STATE_OFFSET, state)) return SRC_UTILITY_ERROR_INVALID_HANDLE;
    if (state == SRC_UTILITY_STATE_FLUSHED) return SRC_UTILITY_ERROR_FLUSHED;

    std::uint32_t channels = 0;
    std::uint32_t ajmInstance = 0;
    std::uint32_t priority = 0;
    std::uint32_t ajmContext = 0;
    if (!ReadHandleWord(handle, SRC_UTILITY_CHANNELS_OFFSET, channels) ||
        !ReadHandleWord(handle, SRC_UTILITY_AJM_INSTANCE_OFFSET, ajmInstance) ||
        !ReadHandleWord(handle, SRC_UTILITY_PRIORITY_OFFSET, priority) ||
        !ReadHandleWord(handle, SRC_UTILITY_AJM_CONTEXT_OFFSET, ajmContext)) {
        return SRC_UTILITY_ERROR_INVALID_HANDLE;
    }
    if (channels == 0 || channels > SRC_UTILITY_MAX_CHANNELS) return SRC_UTILITY_ERROR_INVALID_HANDLE;

    const std::size_t frameBytes = static_cast<std::size_t>(channels) * sizeof(float);
    const std::size_t outBytes = static_cast<std::size_t>(maxOutputSamples) * frameBytes;
    if (outBytes > 0 && !ProbeGuestWritable(outputBuffer, outBytes)) return SRC_UTILITY_ERROR_INVALID_POINTER;
    std::vector<std::uint8_t> outLocal;
    try {
        outLocal.resize(outBytes);
    } catch (const std::bad_alloc&) {
        return SRC_UTILITY_ERROR_INVALID_POINTER;
    }
    AjmBuffer outAjm{outLocal.data(), outLocal.size()};

    alignas(16) std::array<std::uint8_t, 512> batchBuffer{};
    AjmBatchInfo batch{};
    AjmSidebandRunResult sideband{};
    std::uint32_t batchId = 0;
    AjmBatchError error{};
    if (sceAjmBatchInitialize(batchBuffer.data(), batchBuffer.size(), &batch) != 0 ||
        sceAjmBatchJobRunSplit(&batch, ajmInstance, AJM_SIDEBAND_STREAM, nullptr, 0, &outAjm, 1, &sideband, sizeof(sideband)) != 0 ||
        sceAjmBatchStart(ajmContext, &batch, EffectivePriority(priority), &error, &batchId) != 0 ||
        sceAjmBatchWait(ajmContext, batchId, 0xFFFFFFFFu, &error) != 0 ||
        sideband.status.result != 0) {
        return SRC_UTILITY_ERROR_AJM;
    }

    const std::size_t writtenBytes = sideband.stream.outputWritten > 0 ? static_cast<std::size_t>(sideband.stream.outputWritten) : 0u;
    const std::uint32_t producedSamples = static_cast<std::uint32_t>(writtenBytes / frameBytes);
    if (writtenBytes > 0 && !CopyOutPreserveErrno(outputBuffer, outLocal.data(), writtenBytes)) return SRC_UTILITY_ERROR_INVALID_POINTER;
    if (!CopyOutPreserveErrno(outputSamples, &producedSamples, sizeof(producedSamples))) return SRC_UTILITY_ERROR_INVALID_POINTER;

    std::uint32_t remainingDelay = 0;
    if (producedSamples < static_cast<std::uint32_t>(maxOutputSamples) ||
        (QueryDelaySamples(ajmContext, ajmInstance, priority, remainingDelay) == 0 && remainingDelay == 0)) {
        if (!WriteHandleWord(handle, SRC_UTILITY_STATE_OFFSET, SRC_UTILITY_STATE_FLUSHED)) {
            return SRC_UTILITY_ERROR_INVALID_HANDLE;
        }
    }
    return 0;
}

int APS5_VABI sceSrcUtilityGetAjmContext(const void* handle, std::uint32_t* context) {
    if (handle == nullptr) return SRC_UTILITY_ERROR_INVALID_HANDLE;
    if (context == nullptr) return 0;
    std::uint32_t value = 0;
    if (!ReadHandleWord(handle, SRC_UTILITY_AJM_CONTEXT_OFFSET, value)) GuestFault_nid_no_patch(__func__);
    if (!CopyOutPreserveErrno(context, &value, sizeof(value))) GuestFault_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceSrcUtilityGetDelaySamples(int inputRate, int outputRate) {
    const std::size_t input = RateIndex(SRC_UTILITY_INPUT_RATES, inputRate);
    if (input == std::size(SRC_UTILITY_INPUT_RATES)) return SRC_UTILITY_ERROR_INVALID_INPUT_RATE;
    const std::size_t output = RateIndex(SRC_UTILITY_OUTPUT_RATES, outputRate);
    if (output == std::size(SRC_UTILITY_OUTPUT_RATES)) return SRC_UTILITY_ERROR_INVALID_OUTPUT_RATE;
    if (sceKernelIsPs4Process() == 0) {
        std::int32_t version = 0;
        if (const int status = sceKernelGetProsperoCompiledSdkVersion(&version)) return status;
    }
    auto& cached = g_delaySamples[input * std::size(SRC_UTILITY_OUTPUT_RATES) + output];
    if (const int known = cached.load(std::memory_order_relaxed); known != 0) return known - 1;
    int delay = 0;
    if (const int status = MeasureDelaySamples(SRC_UTILITY_INPUT_RATES[input], SRC_UTILITY_OUTPUT_RATES[output], delay)) return status;
    cached.store(delay + 1, std::memory_order_relaxed);
    return delay;
}

int APS5_VABI sceSrcUtilityGetHandleSize(std::uint32_t channels, std::uint32_t mode, std::uint32_t input_rate, std::uint32_t output_rate) {
    const int status = CheckParameters(channels, mode, input_rate, output_rate);
    return status != 0 ? status : SRC_UTILITY_HANDLE_SIZE;
}

int APS5_VABI sceSrcUtilityGetPriority(const void* handle, std::uint32_t* priority) {
    if (handle == nullptr || !HandleIsInitialized(handle)) return SRC_UTILITY_ERROR_INVALID_HANDLE;
    if (priority == nullptr) return SRC_UTILITY_ERROR_INVALID_POINTER;
    std::uint32_t value = 0;
    if (!ReadHandleWord(handle, SRC_UTILITY_PRIORITY_OFFSET, value)) return SRC_UTILITY_ERROR_INVALID_HANDLE;
    if (!CopyOutPreserveErrno(priority, &value, sizeof(value))) return SRC_UTILITY_ERROR_INVALID_POINTER;
    return 0;
}

int APS5_VABI sceSrcUtilityInitialize(std::uint32_t channels, std::uint32_t mode, std::uint32_t inputRate, std::uint32_t outputRate, void* handle) {
    if (handle == nullptr) return SRC_UTILITY_ERROR_INVALID_HANDLE;
    const int status = CheckParameters(channels, mode, inputRate, outputRate);
    if (status != 0) return status;
    std::uint32_t ajmContext = 0;
    if (sceAjmInitialize(0, &ajmContext) != 0) return SRC_UTILITY_ERROR_AJM;
    const int initStatus = InitializeHandle(handle, ajmContext, true, channels, mode, inputRate, outputRate);
    if (initStatus != 0) {
        sceAjmFinalize(ajmContext);
        return initStatus;
    }
    return 0;
}

int APS5_VABI sceSrcUtilityInitializeEx(std::uint32_t* context) {
    if (context == nullptr) return SRC_UTILITY_ERROR_INVALID_POINTER;
    std::uint32_t ajmContext = 0;
    if (sceAjmInitialize(0, &ajmContext) != 0) return SRC_UTILITY_ERROR_AJM;
    if (!CopyOutPreserveErrno(context, &ajmContext, sizeof(ajmContext))) {
        sceAjmFinalize(ajmContext);
        return SRC_UTILITY_ERROR_INVALID_POINTER;
    }
    return 0;
}

int APS5_VABI sceSrcUtilityResample(void* handle, std::int32_t inputSamples, const void* inputBuffer, std::int32_t maxOutputSamples, void* outputBuffer, std::uint32_t* outputSamples) {
    return ResampleCore(handle, inputSamples, inputBuffer, maxOutputSamples, outputBuffer, outputSamples, true);
}

int APS5_VABI sceSrcUtilitySetPriority(void* handle, std::uint32_t priority) {
    if (handle == nullptr || !HandleIsInitialized(handle)) return SRC_UTILITY_ERROR_INVALID_HANDLE;
    if (!WriteHandleWord(handle, SRC_UTILITY_PRIORITY_OFFSET, priority)) return SRC_UTILITY_ERROR_INVALID_HANDLE;
    return 0;
}

int APS5_VABI sceSrcUtilityTerminateEx(const std::uint32_t* context) {
    if (context == nullptr) NotImplemented_nid_no_patch(__func__);
    std::uint32_t ajmContext = 0;
    if (!CopyInPreserveErrno(&ajmContext, context, sizeof(ajmContext))) GuestFault_nid_no_patch(__func__);
    return sceAjmFinalize(ajmContext);
}

}
