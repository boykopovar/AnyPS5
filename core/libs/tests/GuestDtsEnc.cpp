#include "prx/libSceDtsEnc/libSceDtsEnc.hpp"
#include "prx/libSceAjm.native/include/Api.hpp"
#include "prx/libSceAjmi/include/InventoryExports.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <vector>

namespace {

void Require(bool value, const std::source_location location = std::source_location::current()) {
    if (!value) {
        std::fprintf(stderr, "DTS assertion failed at line %u\n", location.line());
        std::abort();
    }
}

constexpr int invalidHandle = static_cast<int>(0x80FA0001u);
constexpr int notEncoding = static_cast<int>(0x80FA0009u);
constexpr int invalidPointer = static_cast<int>(0x80FA0002u);
constexpr int setupFailed = static_cast<int>(0x80FA0000u);
constexpr int ajmUnavailable = static_cast<int>(0x80FA000Au);
constexpr int codecFatal = static_cast<int>(0xC0000000u);
constexpr std::int32_t handleSentinel = 0x1234;
constexpr std::int32_t statusSentinel = 0x5678;

using EncoderParam = std::array<std::uint32_t, 5>;

EncoderParam With(EncoderParam param, std::size_t index, std::uint32_t value) {
    param[index] = value;
    return param;
}

int Create(const EncoderParam& param) {
    std::int32_t handle = handleSentinel;
    std::int32_t status = statusSentinel;
    const int result = sceDtsEncCreateEncoder(&handle, param.data(), &status);
    Require(handle == handleSentinel && status == statusSentinel);
    return result;
}

void CheckIdle(std::int32_t handle) {
    Require(sceDtsEncDeleteEncoder(handle) == invalidHandle);
    Require(sceDtsEncEncode() == invalidHandle);
    Require(sceDtsEncEncodeAsync() == invalidHandle);
    Require(sceDtsEncFlush() == invalidHandle);
    Require(sceDtsEncWaitEncode() == notEncoding);
    Require(sceDtsEncIsEncoding() == 0);
}

} // namespace

int main() {
    constexpr EncoderParam valid{0, 6, 48000, 1, 0};
    Require(sceDtsEncCreateEncoder(nullptr, valid.data(), nullptr) == invalidPointer);
    Require(sceDtsEncCreateEncoder(nullptr, nullptr, nullptr) == invalidPointer);
    Require(Create(With(valid, 1, 2)) == static_cast<int>(0x80FA0003u));
    Require(Create(With(With(valid, 1, 2), 2, 44100)) == static_cast<int>(0x80FA0003u));
    Require(Create(With(valid, 2, 44100)) == static_cast<int>(0x80FA0004u));
    Require(Create(With(With(valid, 2, 44100), 3, 2)) == static_cast<int>(0x80FA0004u));
    Require(Create(With(valid, 3, 2)) == static_cast<int>(0x80FA0006u));
    Require(Create(With(With(valid, 3, 2), 4, 1)) == static_cast<int>(0x80FA0006u));
    Require(Create(With(valid, 4, 1)) == static_cast<int>(0x80FA0007u));
    CheckIdle(-1);

    std::uint32_t context = 0;
    Require(sceAjmiInitialize(0, &context) == 0);
    std::vector<std::uint32_t> instances(0x4000);
    for (auto& instance : instances) {
        Require(sceAjmiInstanceCreate(context, AJM_CODEC_DTS_ENCODER, 0x31, &instance) == 0);
    }
    Require(Create(valid) == ajmUnavailable);

    const auto slot = instances.back();
    Require(sceAjmiInstanceDestroy(context, slot) == 0);

    auto* unwritable = reinterpret_cast<std::int32_t*>(std::uintptr_t{1});
    std::int32_t status = statusSentinel;
    Require(sceDtsEncCreateEncoder(unwritable, valid.data(), &status) == invalidPointer);
    Require(status == statusSentinel);

    std::int32_t handle = handleSentinel;
    status = statusSentinel;
    Require(sceDtsEncCreateEncoder(&handle, valid.data(), &status) == setupFailed);
    Require(handle == handleSentinel);
    Require(status == codecFatal);
    CheckIdle(static_cast<std::int32_t>(slot));

    Require(sceAjmiInstanceCreate(context, AJM_CODEC_DTS_ENCODER, 0x31, &instances.back()) == 0);
    Require(instances.back() == slot);
    for (const auto instance : instances) {
        Require(sceAjmiInstanceDestroy(context, instance) == 0);
    }
    return 0;
}