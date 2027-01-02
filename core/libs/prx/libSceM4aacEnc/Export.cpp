#include "prx/libc/include/general/ExportMacros.hpp"
#include "prx/libSceM4aacEnc/include/InventoryExports.hpp"
#include "prx/libSceM4aacEnc/include/Api.hpp"
#include "prx/libSceAjmi/include/Api.hpp"
#include "prx/libSceAjmi/include/InventoryExports.hpp"
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstddef>
#include <limits>
#include <mutex>
#include <thread>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/PreciseWait.hpp"

namespace {

constexpr int32_t ErrorSetupFailed = static_cast<int32_t>(0x80A90000u);
constexpr int32_t ErrorEncoderState = static_cast<int32_t>(0x80A90001u);
constexpr int32_t ErrorInvalidPointer = static_cast<int32_t>(0x80A90002u);
constexpr int32_t ErrorChannels = static_cast<int32_t>(0x80A90003u);
constexpr int32_t ErrorSamplingRate = static_cast<int32_t>(0x80A90004u);
constexpr int32_t ErrorBitRate = static_cast<int32_t>(0x80A90005u);
constexpr int32_t ErrorInputFormat = static_cast<int32_t>(0x80A90006u);
constexpr int32_t ErrorOutputFormat = static_cast<int32_t>(0x80A90007u);
constexpr int32_t ErrorInputSize = static_cast<int32_t>(0x80A90008u);
constexpr int32_t ErrorAjmUnavailable = static_cast<int32_t>(0x80A9000Au);
constexpr int32_t AjmiErrorWait = static_cast<int32_t>(0x80931006u);
constexpr int32_t AjmiErrorRetry = static_cast<int32_t>(0x80931007u);
constexpr int32_t AjmErrorInvalidInstance = static_cast<int32_t>(0x80930003u);
constexpr int32_t AjmErrorInvalidParameter = static_cast<int32_t>(0x80930005u);
constexpr int32_t AjmErrorMalformedBatch = static_cast<int32_t>(0x80930011u);

constexpr int32_t NoEncoder = -1;
constexpr int32_t SupportedSamplingRate = 48000;
constexpr int32_t MinimumBitRate = 28000;
constexpr uint32_t MaximumBitRatePerChannel = 160000;
constexpr uint32_t MaximumInputBytes = 0x2000;
constexpr uint32_t OutputFormatMask = 0x00010001u;
constexpr uint32_t OutputFormatHighBit = 0x10000u;
constexpr uint32_t ClearContextJobFlags = 0x2001u;
constexpr uint32_t ClearContextJobSize = 0x40u;
constexpr int32_t ClearContextPriority = 0x28;
constexpr std::uint32_t TerminateCodec = 5u;

std::mutex g_mutex;
std::uint32_t g_context = 0;

int32_t MapClearContextError(int32_t result, const AjmBatchError& error) {
    if (result == AjmErrorMalformedBatch && error.error_code == AjmErrorInvalidInstance) {
        return ErrorEncoderState;
    }
    return result;
}

template <typename Operation>
int32_t RetryAjmi(Operation operation) {
    for (;;) {
        const int32_t result = operation();
        if (result != AjmiErrorRetry) return result;
#ifdef _WIN32
        PreciseSleepUs(1000);
#else
        std::this_thread::sleep_for(std::chrono::microseconds(1000));
#endif
    }
}

int32_t InitializeAjmiContext() {
    if (g_context != 0) return 0;
    std::uint32_t context = 0;
    const int32_t initialized = RetryAjmi([&] { return sceAjmiInitialize(0, &context); });
    if (initialized < 0) return initialized;
    g_context = context;
    return 0;
}

int32_t CheckEncoderParameters(int32_t channels, int32_t samplingRate, int32_t bitRate, int32_t inputFormat,
    int32_t outputFormat, int32_t* pInternalError) {
    if (pInternalError == nullptr) {
        return ErrorInvalidPointer;
    }
    const int32_t zero = 0;
    if (!GuestCopyOut_nid_no_patch(pInternalError, &zero, sizeof(zero))) {
        return ErrorInvalidPointer;
    }
    if (channels != 1 && channels != 2) {
        return ErrorChannels;
    }
    if (samplingRate != SupportedSamplingRate) {
        return ErrorSamplingRate;
    }
    if (bitRate < MinimumBitRate || static_cast<uint32_t>(channels) * MaximumBitRatePerChannel < static_cast<uint32_t>(bitRate)) {
        return ErrorBitRate;
    }
    if (static_cast<uint32_t>(inputFormat) > 1) {
        return ErrorInputFormat;
    }
    const auto format = static_cast<uint32_t>(outputFormat);
    if ((format & ~OutputFormatMask) != 0 || (channels == 1 && format >= OutputFormatHighBit)) {
        return ErrorOutputFormat;
    }
    return 0;
}

int32_t CheckEncode(void* pInput, uint32_t inputByte, void* pOutput, uint32_t* pOutputByte, int32_t* pInternalError) {
    if (pInternalError == nullptr) {
        return ErrorInvalidPointer;
    }
    const int32_t zero = 0;
    if (!GuestCopyOut_nid_no_patch(pInternalError, &zero, sizeof(zero))) {
        return ErrorInvalidPointer;
    }
    if (pInput == nullptr || pOutput == nullptr || pOutputByte == nullptr) {
        return ErrorInvalidPointer;
    }
    uint32_t prevOutputByte = 0;
    if (!GuestCopyIn_nid_no_patch(&prevOutputByte, pOutputByte, sizeof(prevOutputByte)) ||
        !GuestCopyOut_nid_no_patch(pOutputByte, &prevOutputByte, sizeof(prevOutputByte))) {
        return ErrorInvalidPointer;
    }
    if (inputByte > MaximumInputBytes) {
        return ErrorInputSize;
    }
    return 0;
}

int32_t CheckFlush(void* pOutput, uint32_t* pOutputByte, int32_t* pInternalError) {
    if (pInternalError == nullptr) {
        return ErrorInvalidPointer;
    }
    const int32_t zero = 0;
    if (!GuestCopyOut_nid_no_patch(pInternalError, &zero, sizeof(zero))) {
        return ErrorInvalidPointer;
    }
    if (pOutput == nullptr || pOutputByte == nullptr) {
        return ErrorInvalidPointer;
    }
    uint32_t prevOutputByte = 0;
    if (!GuestCopyIn_nid_no_patch(&prevOutputByte, pOutputByte, sizeof(prevOutputByte)) ||
        !GuestCopyOut_nid_no_patch(pOutputByte, &prevOutputByte, sizeof(prevOutputByte))) {
        return ErrorInvalidPointer;
    }
    return 0;
}

}

extern "C" {

int32_t APS5_VABI sceM4aacEncClearContext(int32_t m4aacEncHandle) {
    std::lock_guard lock(g_mutex);
    const int32_t initialized = InitializeAjmiContext();
    if (initialized < 0) return initialized;
    std::array<std::uint8_t, ClearContextJobSize> job{};
    std::array<int32_t, 2> status{};
    AjmBatchError error{};
    std::uint32_t batch = 0;
    sceAjmiBatchJobControlBufferRa_nid_no_patch(job.data(), static_cast<std::uint32_t>(m4aacEncHandle), ClearContextJobFlags,
        nullptr, 0, status.data(), sizeof(status), __builtin_return_address(0));
    const int32_t started = sceAjmiBatchStartBuffer(g_context, job.data(), static_cast<std::uint32_t>(job.size()),
        ClearContextPriority, &error, &batch);
    if (started == AjmiErrorRetry) return ErrorAjmUnavailable;
    if (started < 0) return MapClearContextError(started, error);
    const int32_t waited = sceAjmiBatchWait(g_context, batch, std::numeric_limits<std::uint32_t>::max(), &error);
    if (waited == AjmiErrorWait || waited == AjmiErrorRetry) return ErrorAjmUnavailable;
    if (waited < 0) return MapClearContextError(waited, error);
    if (status[0] > 0) NotImplemented_nid_no_patch(__func__);
    if (status[0] < 0) return ErrorSetupFailed;
    return waited;
}

int32_t APS5_VABI sceM4aacEncClearContextEx(int32_t* context) {
    if (context == nullptr) {
        return ErrorInvalidPointer;
    }
    NotImplemented_nid_no_patch(__func__);
}

int32_t APS5_VABI sceM4aacEncCreateEncoder(int32_t channels, int32_t samplingRate, int32_t bitRate, int32_t inputFormat, int32_t outputFormat, int32_t *pInternalError) {
    const int32_t status = CheckEncoderParameters(channels, samplingRate, bitRate, inputFormat, outputFormat, pInternalError);
    if (status != 0) {
        return status;
    }
    NotImplemented_nid_no_patch(__func__);
}

int32_t APS5_VABI sceM4aacEncCreateEncoderEx(int32_t* context, int32_t channels, int32_t samplingRate, int32_t bitRate, int32_t inputFormat, int32_t outputFormat, int32_t* pInternalError) {
    if (context == nullptr) {
        return ErrorInvalidPointer;
    }
    int32_t localContext[2]{};
    if (!GuestCopyIn_nid_no_patch(localContext, context, sizeof(localContext))) {
        return ErrorInvalidPointer;
    }
    if (localContext[1] != NoEncoder) {
        return ErrorEncoderState;
    }
    const int32_t status = CheckEncoderParameters(channels, samplingRate, bitRate, inputFormat, outputFormat, pInternalError);
    if (status != 0) {
        return status;
    }
    NotImplemented_nid_no_patch(__func__);
}

int32_t APS5_VABI sceM4aacEncDeleteEncoder(int32_t m4aacEncHandle, int32_t *pInternalError) {
    (void)m4aacEncHandle;
    if (pInternalError == nullptr) {
        return ErrorInvalidPointer;
    }
    const int32_t zero = 0;
    if (!GuestCopyOut_nid_no_patch(pInternalError, &zero, sizeof(zero))) {
        return ErrorInvalidPointer;
    }
    NotImplemented_nid_no_patch(__func__);
}

int32_t APS5_VABI sceM4aacEncDeleteEncoderEx(int32_t* context, int32_t* pInternalError) {
    if (context == nullptr) {
        return ErrorInvalidPointer;
    }
    int32_t localContext[2]{};
    if (!GuestCopyIn_nid_no_patch(localContext, context, sizeof(localContext))) {
        return ErrorInvalidPointer;
    }
    if (localContext[1] == NoEncoder) {
        return ErrorEncoderState;
    }
    if (pInternalError == nullptr) {
        return ErrorInvalidPointer;
    }
    const int32_t zero = 0;
    if (!GuestCopyOut_nid_no_patch(pInternalError, &zero, sizeof(zero))) {
        return ErrorInvalidPointer;
    }
    NotImplemented_nid_no_patch(__func__);
}

int32_t APS5_VABI sceM4aacEncEncode(int32_t m4aacEncHandle, void *pInput, uint32_t inputByte, void *pOutput, uint32_t *pOutputByte, int32_t *pInternalError) {
    (void)m4aacEncHandle;
    const int32_t status = CheckEncode(pInput, inputByte, pOutput, pOutputByte, pInternalError);
    if (status != 0) {
        return status;
    }
    NotImplemented_nid_no_patch(__func__);
}

int32_t APS5_VABI sceM4aacEncEncodeEx(int32_t* context, void* pInput, uint32_t inputByte, void* pOutput, uint32_t* pOutputByte, int32_t* pInternalError) {
    if (context == nullptr) {
        return ErrorInvalidPointer;
    }
    const int32_t status = CheckEncode(pInput, inputByte, pOutput, pOutputByte, pInternalError);
    if (status != 0) {
        return status;
    }
    NotImplemented_nid_no_patch(__func__);
}

int32_t APS5_VABI sceM4aacEncEncodeWithPriority(int32_t m4aacEncHandle, void* pInput, uint32_t inputByte, void* pOutput, uint32_t* pOutputByte, int32_t* pInternalError, uint32_t priority) {
    (void)m4aacEncHandle;
    (void)priority;
    const int32_t status = CheckEncode(pInput, inputByte, pOutput, pOutputByte, pInternalError);
    if (status != 0) {
        return status;
    }
    NotImplemented_nid_no_patch(__func__);
}

int32_t APS5_VABI sceM4aacEncEncodeWithPriorityEx(int32_t* context, void* pInput, uint32_t inputByte, void* pOutput, uint32_t* pOutputByte, int32_t* pInternalError, uint32_t priority) {
    (void)priority;
    if (context == nullptr) {
        return ErrorInvalidPointer;
    }
    const int32_t status = CheckEncode(pInput, inputByte, pOutput, pOutputByte, pInternalError);
    if (status != 0) {
        return status;
    }
    NotImplemented_nid_no_patch(__func__);
}

int32_t APS5_VABI sceM4aacEncFlush(int32_t m4aacEncHandle, void *pOutput, uint32_t *pOutputByte, int32_t *pInternalError) {
    (void)m4aacEncHandle;
    const int32_t status = CheckFlush(pOutput, pOutputByte, pInternalError);
    if (status != 0) {
        return status;
    }
    NotImplemented_nid_no_patch(__func__);
}

int32_t APS5_VABI sceM4aacEncFlushEx(int32_t* context, void* pOutput, uint32_t* pOutputByte, int32_t* pInternalError) {
    if (context == nullptr) {
        return ErrorInvalidPointer;
    }
    const int32_t status = CheckFlush(pOutput, pOutputByte, pInternalError);
    if (status != 0) {
        return status;
    }
    NotImplemented_nid_no_patch(__func__);
}

int32_t APS5_VABI sceM4aacEncFlushWithPriority(int32_t m4aacEncHandle, void* pOutput, uint32_t* pOutputByte, int32_t* pInternalError, uint32_t priority) {
    (void)m4aacEncHandle;
    (void)priority;
    const int32_t status = CheckFlush(pOutput, pOutputByte, pInternalError);
    if (status != 0) {
        return status;
    }
    NotImplemented_nid_no_patch(__func__);
}

int32_t APS5_VABI sceM4aacEncFlushWithPriorityEx(int32_t* context, void* pOutput, uint32_t* pOutputByte, int32_t* pInternalError, uint32_t priority) {
    (void)priority;
    if (context == nullptr) {
        return ErrorInvalidPointer;
    }
    const int32_t status = CheckFlush(pOutput, pOutputByte, pInternalError);
    if (status != 0) {
        return status;
    }
    NotImplemented_nid_no_patch(__func__);
}

int32_t APS5_VABI sceM4aacEncGetContext(int32_t* context) {
    if (context == nullptr) {
        return ErrorInvalidPointer;
    }
    NotImplemented_nid_no_patch(__func__);
}

int32_t APS5_VABI sceM4aacEncInitialize(int32_t* context) {
    if (context == nullptr) {
        return ErrorInvalidPointer;
    }
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceM4aacEncTerminate(int32_t* context) {
    if (context == nullptr) NotImplemented_nid_no_patch(__func__);
    std::uint32_t ajmContext = 0;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&ajmContext, context, sizeof(ajmContext));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(__func__);
    const int32_t unregistered = RetryAjmi([&] { return sceAjmiModuleUnregister(ajmContext, TerminateCodec); });
    if (unregistered == AjmErrorInvalidParameter) NotImplemented_nid_no_patch(__func__);
    if (unregistered < 0) return unregistered;
    return RetryAjmi([&] { return sceAjmiFinalize(ajmContext); });
}

}

extern "C" {

int32_t APS5_VABI libSceM4aacEncUnknown_dyjd6gEaAXw_nid_no_patch(const int32_t* context, int32_t* value) {
    if (context == nullptr) {
        return ErrorInvalidPointer;
    }
    int32_t localContext = 0;
    if (!GuestCopyIn_nid_no_patch(&localContext, context, sizeof(localContext))) {
        return ErrorInvalidPointer;
    }
    if (value != nullptr) {
        if (!GuestCopyOut_nid_no_patch(value, &localContext, sizeof(localContext))) {
            return ErrorInvalidPointer;
        }
    }
    return 0;
}
APS5_EXPORT("dyjd6gEaAXw", libSceM4aacEncUnknown_dyjd6gEaAXw_nid_no_patch);

}
