#include "prx/libSceAc3Enc/libSceAc3Enc.hpp"
#include "prx/libSceAjm.native/include/Api.hpp"
#include "prx/libSceAjmi/include/InventoryExports.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
}

namespace {

void Require(bool value, const std::source_location location = std::source_location::current()) {
    if (!value) {
        std::fprintf(stderr, "AC-3 assertion failed at line %u\n", location.line());
        std::abort();
    }
}

constexpr int SetupFailed = static_cast<int>(0x80E00000u);
constexpr int InvalidHandle = static_cast<int>(0x80E00001u);
constexpr int InvalidPointer = static_cast<int>(0x80E00002u);
constexpr int AlreadyCreated = static_cast<int>(0x80E00008u);
constexpr int NotEncoding = static_cast<int>(0x80E00009u);
constexpr int AjmUnavailable = static_cast<int>(0x80E0000Au);
constexpr int CodecFatal = static_cast<int>(0xC0000000u);
constexpr std::int32_t HandleSentinel = 0x1234;
constexpr std::int32_t StatusSentinel = 0x5678;

using EncoderParam = std::array<std::uint32_t, 6>;

constexpr EncoderParam Valid{0, 6, 48000, 640000, 1, 0};

EncoderParam With(EncoderParam param, std::size_t index, std::uint32_t value) {
    param[index] = value;
    return param;
}

int Create(const EncoderParam& param) {
    std::int32_t handle = HandleSentinel;
    std::int32_t status = StatusSentinel;
    const int result = sceAc3EncCreateEncoder(&handle, param.data(), &status);
    Require(handle == HandleSentinel && status == StatusSentinel);
    return result;
}

void CheckIdle(std::int32_t handle) {
    Require(sceAc3EncDeleteEncoder(handle) == InvalidHandle);
    Require(sceAc3EncEncode(handle) == InvalidHandle);
    Require(sceAc3EncEncodeAsync(handle) == InvalidHandle);
    Require(sceAc3EncFlush(handle) == InvalidHandle);
    Require(sceAc3EncWaitEncode() == NotEncoding);
    Require(sceAc3EncIsEncoding() == 0);
}

void CheckUnsupported(int (APS5_VABI *operation)(std::int32_t), std::int32_t handle) {
    try {
        operation(handle);
    } catch (const std::runtime_error&) {
        return;
    }
    Require(false);
}

void CheckLifecycle(const EncoderParam& param, std::int32_t* status) {
    std::int32_t handle = HandleSentinel;
    Require(sceAc3EncCreateEncoder(&handle, param.data(), status) == 0);
    Require(handle != HandleSentinel && sceAjmiInstanceCodecType(handle) == AJM_CODEC_AC3_ENCODER);
    Require(Create(Valid) == AlreadyCreated);
    Require(sceAc3EncCreateEncoder(nullptr, nullptr, nullptr) == AlreadyCreated);
    CheckIdle(-1);
    CheckIdle(handle ^ 1);
    CheckUnsupported(sceAc3EncEncode, handle);
    CheckUnsupported(sceAc3EncEncodeAsync, handle);
    CheckUnsupported(sceAc3EncFlush, handle);
    Require(sceAc3EncDeleteEncoder(handle) == 0);
    CheckIdle(handle);
}

void CheckSetupFailure(bool encoderAvailable) {
    std::uint32_t context = 0;
    Require(sceAjmiInitialize(0, &context) == 0);
    std::vector<std::uint32_t> instances(0x4000);
    for (auto& instance : instances) {
        Require(sceAjmiInstanceCreate(context, AJM_CODEC_AC3_ENCODER, 0x31, &instance) == 0);
    }
    Require(Create(Valid) == AjmUnavailable);

    const auto slot = instances.back();
    Require(sceAjmiInstanceDestroy(context, slot) == 0);

    std::int32_t status = StatusSentinel;
    if (encoderAvailable) {
        auto* unwritable = reinterpret_cast<std::int32_t*>(std::uintptr_t{1});
        Require(sceAc3EncCreateEncoder(unwritable, Valid.data(), &status) == InvalidPointer);
        Require(status == StatusSentinel);
    } else {
        std::int32_t handle = HandleSentinel;
        Require(sceAc3EncCreateEncoder(&handle, Valid.data(), &status) == SetupFailed);
        Require(handle == HandleSentinel && status == CodecFatal);
    }
    CheckIdle(static_cast<std::int32_t>(slot));

    Require(sceAjmiInstanceCreate(context, AJM_CODEC_AC3_ENCODER, 0x31, &instances.back()) == 0);
    Require(instances.back() == slot);
    for (const auto instance : instances) {
        Require(sceAjmiInstanceDestroy(context, instance) == 0);
    }
}

} // namespace

int main() {
    std::int32_t handle = HandleSentinel;
    Require(sceAc3EncCreateEncoder(nullptr, Valid.data(), nullptr) == InvalidPointer);
    Require(sceAc3EncCreateEncoder(&handle, nullptr, nullptr) == InvalidPointer);
    Require(handle == HandleSentinel);
    Require(Create(With(Valid, 1, 2)) == static_cast<int>(0x80E00003u));
    Require(Create(With(With(Valid, 1, 2), 2, 44100)) == static_cast<int>(0x80E00003u));
    Require(Create(With(Valid, 2, 44100)) == static_cast<int>(0x80E00004u));
    Require(Create(With(With(Valid, 2, 44100), 3, 320000)) == static_cast<int>(0x80E00004u));
    Require(Create(With(Valid, 3, 320000)) == static_cast<int>(0x80E00005u));
    Require(Create(With(With(Valid, 3, 320000), 4, 2)) == static_cast<int>(0x80E00005u));
    Require(Create(With(Valid, 4, 2)) == static_cast<int>(0x80E00006u));
    Require(Create(With(With(Valid, 4, 2), 5, 1)) == static_cast<int>(0x80E00006u));
    Require(Create(With(Valid, 5, 1)) == static_cast<int>(0x80E00007u));
    CheckIdle(-1);

    const bool encoderAvailable = avcodec_find_encoder_by_name("ac3") != nullptr;
    CheckSetupFailure(encoderAvailable);
    if (encoderAvailable) {
        std::int32_t status = StatusSentinel;
        CheckLifecycle(With(With(Valid, 4, 0), 0, 0xffffffffu), &status);
        Require(status == StatusSentinel);
        CheckLifecycle(Valid, nullptr);
        std::puts("Verified both AC-3 setup modes with the FFmpeg encoder");
    } else {
        Require(sceAc3EncCreateEncoder(&handle, Valid.data(), nullptr) == SetupFailed);
        Require(handle == HandleSentinel);
        std::puts("Verified AC-3 setup failure with the encoder absent from FFmpeg");
    }
    return 0;
}
