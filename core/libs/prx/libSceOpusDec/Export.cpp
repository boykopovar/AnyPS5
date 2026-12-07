#include "prx/libSceOpusDec/include/InventoryExports.hpp"
#include "prx/libSceOpusDec/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceOpusDec/include/OpusDecoder.hpp"
#include "prx/libSceOpusDec/include/OpusDecodeVariants.hpp"
#include <cstdarg>
#include <cstdint>
#include "prx/libc/include/General.hpp"

namespace {

OpusDecoderLibrary library("OpusDec", false);

constexpr std::uint32_t ErrorBase = 0x81740000u;

} // namespace

extern "C" {

int APS5_VABI sceOpusDecInitialize(std::uint32_t* context) { return library.Initialize(context); }

int APS5_VABI sceOpusDecTerminate(const std::uint32_t* context) { return library.Terminate(context); }

int APS5_VABI sceOpusDecGetSize(int channels) { return library.GetSize(channels); }

int APS5_VABI sceOpusDecCreateEx(const std::uint32_t* context, void* state, int sampleRate, int channels) {
    return library.CreateEx(context, state, sampleRate, channels);
}

int APS5_VABI sceOpusDecDecode(void* state, const std::uint8_t* data, int bytes, std::int16_t* pcm, int capacity) {
    return library.Decode(state, data, bytes, pcm, capacity);
}

int APS5_VABI sceOpusDecDestroy(void* state) { return library.Destroy(state); }

int APS5_VABI sceOpusDecCancel(void* argument1) {
    if (argument1 == nullptr) return static_cast<int>(ErrorBase);
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceOpusDecCreate(void* argument1, std::int32_t argument2, std::int32_t argument3) {
    return library.Create(argument1, argument2, argument3);
}

int APS5_VABI sceOpusDecCtl(void* state, int request, ...) {
#ifdef _WIN32
    __builtin_sysv_va_list list;
    __builtin_sysv_va_start(list, request);
    const auto arguments = OpusDecoderLibrary::ReadCtlArguments(request, [&] { return __builtin_va_arg(list, int); }, [&] { return __builtin_va_arg(list, std::int32_t*); });
    __builtin_sysv_va_end(list);
#else
    std::va_list list;
    va_start(list, request);
    const auto arguments = OpusDecoderLibrary::ReadCtlArguments(request, [&] { return va_arg(list, int); }, [&] { return va_arg(list, std::int32_t*); });
    va_end(list);
#endif
    return library.Ctl(state, request, arguments);
}

int APS5_VABI sceOpusDecDecodeFloat(void* state, const std::uint8_t* data, int bytes, float* pcm, int capacity) {
    return OpusDecodeVariant(library, ErrorBase, state, data, bytes, pcm, capacity, OpusDefaultDecodePriority, true);
}

int APS5_VABI sceOpusDecDecodeFloatWithPriority(void* state, const std::uint8_t* data, int bytes, float* pcm, int capacity, int priority) {
    return OpusDecodeVariant(library, ErrorBase, state, data, bytes, pcm, capacity, priority, true);
}

int APS5_VABI sceOpusDecDecodeFloatWithPriorityAndTimeout(void* state, const std::uint8_t* data, int bytes, float* pcm, int capacity, int priority,
                                                         std::uint32_t timeout, std::uint32_t*) {
    return OpusDecodeVariantWithTimeout(library, ErrorBase, state, data, bytes, pcm, capacity, priority, true, timeout, __func__);
}

int APS5_VABI sceOpusDecDecodeWithPriority(void* state, const std::uint8_t* data, int bytes, std::int16_t* pcm, int capacity, int priority) {
    return OpusDecodeVariant(library, ErrorBase, state, data, bytes, pcm, capacity, priority, false);
}

int APS5_VABI sceOpusDecDecodeWithPriorityAndTimeout(void* state, const std::uint8_t* data, int bytes, std::int16_t* pcm, int capacity, int priority,
                                                    std::uint32_t timeout, std::uint32_t*) {
    return OpusDecodeVariantWithTimeout(library, ErrorBase, state, data, bytes, pcm, capacity, priority, false, timeout, __func__);
}

}

extern "C" {

int APS5_VABI sceOpusDecGetAjmContext(const void* state, std::uint32_t* ajmContext) {
    if (state == nullptr) return static_cast<int>(ErrorBase);
    if (ajmContext == nullptr) return 0;
    NotImplemented_nid_no_patch(__func__);
}

}

namespace {

int CheckMultistreamCreate(std::int32_t sampleRate, std::uint32_t channels, std::uint32_t streams, std::uint32_t coupledStreams) {
    if (sampleRate != 8000 && sampleRate != 12000 && sampleRate != 16000 && sampleRate != 24000 && sampleRate != 48000) return static_cast<int>(ErrorBase + 0x2);
    if (channels - 1 >= 12) return static_cast<int>(ErrorBase + 0x3);
    if (streams - 1 >= 12) return static_cast<int>(ErrorBase + 0x16);
    if (coupledStreams > streams) return static_cast<int>(ErrorBase + 0x17);
    if (streams + coupledStreams > 12) return static_cast<int>(ErrorBase + 0x3);
    return 0;
}

int CheckMultistreamDecode(const void* state, const void* data, std::uint32_t bytes, const void* pcm, std::int32_t capacity) {
    if (state == nullptr) return static_cast<int>(ErrorBase);
    if (data == nullptr && bytes != 0) return static_cast<int>(ErrorBase + 0x6);
    if (bytes > 0x1f4b) return static_cast<int>(ErrorBase + 0x7);
    if (pcm == nullptr) return static_cast<int>(ErrorBase + 0x8);
    if (capacity <= 0) return static_cast<int>(ErrorBase + 0x9);
    return 0;
}

int CheckMultistreamDecode(const void* state, const void* data, std::uint32_t bytes, const void* pcm, std::int32_t capacity, std::int32_t priority) {
    if (const int result = CheckMultistreamDecode(state, data, bytes, pcm, capacity)) return result;
    if (priority < 20 || priority > 100) return static_cast<int>(ErrorBase + 0xa);
    return 0;
}

} // namespace

extern "C" {

int APS5_VABI sceOpusMultistreamDecInitialize(std::uint32_t* context) { return library.Initialize(context); }

int APS5_VABI sceOpusMultistreamDecTerminate(const std::uint32_t* context) { return library.Terminate(context); }

int APS5_VABI sceOpusMultistreamDecGetSize(std::int32_t channels, std::int32_t streams, std::int32_t coupledStreams) {
    if (channels < 1 || channels > 12) return static_cast<int>(ErrorBase + 0x03);
    if (streams < 1 || streams > 12) return static_cast<int>(ErrorBase + 0x16);
    if (static_cast<std::uint32_t>(coupledStreams) > static_cast<std::uint32_t>(streams)) return static_cast<int>(ErrorBase + 0x17);
    if (static_cast<std::uint32_t>(streams) + static_cast<std::uint32_t>(coupledStreams) >= 13) return static_cast<int>(ErrorBase + 0x03);
    return 0x290;
}

int APS5_VABI sceOpusMultistreamDecCreate(void* state, std::int32_t sampleRate, std::uint32_t channels, std::uint32_t mappingFamily, std::uint32_t streams, std::uint32_t coupledStreams) {
    if (state == nullptr) return static_cast<int>(ErrorBase);
    if (const int result = CheckMultistreamCreate(sampleRate, channels, streams, coupledStreams)) return result;
    return library.CreateMultistream(state, sampleRate, static_cast<int>(channels), mappingFamily, static_cast<int>(streams), static_cast<int>(coupledStreams));
}

int APS5_VABI sceOpusMultistreamDecCreateEx(const void* context, void* state, std::int32_t sampleRate, std::uint32_t channels, std::uint32_t mappingFamily, std::uint32_t streams, std::uint32_t coupledStreams) {
    if (context == nullptr || state == nullptr) return static_cast<int>(ErrorBase);
    if (const int result = CheckMultistreamCreate(sampleRate, channels, streams, coupledStreams)) return result;
    return library.CreateMultistreamEx(static_cast<const std::uint32_t*>(context), state, sampleRate, static_cast<int>(channels), mappingFamily, static_cast<int>(streams), static_cast<int>(coupledStreams));
}

int APS5_VABI sceOpusMultistreamDecDecode(void* state, const void* data, std::uint32_t bytes, void* pcm, std::int32_t capacity) {
    if (const int result = CheckMultistreamDecode(state, data, bytes, pcm, capacity)) return result;
    return library.DecodeMultistream(state, data, bytes, pcm, capacity, false);
}

int APS5_VABI sceOpusMultistreamDecDecodeFloat(void* state, const void* data, std::uint32_t bytes, void* pcm, std::int32_t capacity) {
    if (const int result = CheckMultistreamDecode(state, data, bytes, pcm, capacity)) return result;
    return library.DecodeMultistream(state, data, bytes, pcm, capacity, true);
}

int APS5_VABI sceOpusMultistreamDecDecodeWithPriority(void* state, const void* data, std::uint32_t bytes, void* pcm, std::int32_t capacity, std::int32_t priority) {
    if (const int result = CheckMultistreamDecode(state, data, bytes, pcm, capacity, priority)) return result;
    return library.DecodeMultistream(state, data, bytes, pcm, capacity, false);
}

int APS5_VABI sceOpusMultistreamDecDecodeFloatWithPriority(void* state, const void* data, std::uint32_t bytes, void* pcm, std::int32_t capacity, std::int32_t priority) {
    if (const int result = CheckMultistreamDecode(state, data, bytes, pcm, capacity, priority)) return result;
    return library.DecodeMultistream(state, data, bytes, pcm, capacity, true);
}

int APS5_VABI sceOpusMultistreamDecDecodeWithPriorityAndTimeout(void* state, const void* data, std::uint32_t bytes, void* pcm, std::int32_t capacity, std::int32_t priority,
                                                               std::uint32_t timeout, std::uint32_t*) {
    if (const int result = CheckMultistreamDecode(state, data, bytes, pcm, capacity, priority)) return result;
    if (timeout != OpusInfiniteTimeout) {
        NotImplemented_nid_no_patch(__func__);
        return 0;
    }
    return library.DecodeMultistream(state, data, bytes, pcm, capacity, false);
}

int APS5_VABI sceOpusMultistreamDecDecodeFloatWithPriorityAndTimeout(void* state, const void* data, std::uint32_t bytes, void* pcm, std::int32_t capacity, std::int32_t priority,
                                                                    std::uint32_t timeout, std::uint32_t*) {
    if (const int result = CheckMultistreamDecode(state, data, bytes, pcm, capacity, priority)) return result;
    if (timeout != OpusInfiniteTimeout) {
        NotImplemented_nid_no_patch(__func__);
        return 0;
    }
    return library.DecodeMultistream(state, data, bytes, pcm, capacity, true);
}

int APS5_VABI sceOpusMultistreamDecDestroy(void* state) {
    return library.DestroyMultistream(state);
}

int APS5_VABI sceOpusMultistreamDecCancel(void* state) {
    return library.CancelMultistream(state);
}

int APS5_VABI sceOpusMultistreamDecCtl(void* state, int request, ...) {
#ifdef _WIN32
    __builtin_sysv_va_list list;
    __builtin_sysv_va_start(list, request);
    const auto arguments = OpusDecoderLibrary::ReadCtlArguments(request, [&] { return __builtin_va_arg(list, int); }, [&] { return __builtin_va_arg(list, std::int32_t*); });
    __builtin_sysv_va_end(list);
#else
    std::va_list list;
    va_start(list, request);
    const auto arguments = OpusDecoderLibrary::ReadCtlArguments(request, [&] { return va_arg(list, int); }, [&] { return va_arg(list, std::int32_t*); });
    va_end(list);
#endif
    return library.CtlMultistream(state, request, arguments);
}

int APS5_VABI sceOpusMultistreamDecGetAjmContext(const void* state, std::uint32_t* ajmContext) {
    if (state == nullptr) return static_cast<int>(ErrorBase);
    if (ajmContext == nullptr) return 0;
    NotImplemented_nid_no_patch(__func__);
}

}
