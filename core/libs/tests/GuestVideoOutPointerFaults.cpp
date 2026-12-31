#include "prx/libSceVideoOut/include/Buffer.hpp"
#include "prx/libSceVideoOut/include/Event.hpp"
#include "prx/libSceVideoOut/include/InventoryExports.hpp"
#include "prx/libSceVideoOut/include/Output.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "SceTypes.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

constexpr auto Unmapped = static_cast<std::uintptr_t>(1);
constexpr int InvalidAddress = static_cast<int>(0x80290002u);

template <typename TAction>
bool Throws(TAction&& action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

template <typename TAction>
bool Faults(TAction&& action, const char* function) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        return std::strstr(message, function) != nullptr && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

template <typename TAction>
bool Faults(TAction&& action) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        return std::string(error.what()).find("faults on") != std::string::npos;
    }
    return false;
}

void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "VideoOut pointer faults: %s\n", message);
    std::abort();
}

}

int main() {
    VideoOutBufferAttribute2 mapped{};
    mapped.width = 123;
    mapped.option = 1;
    sceVideoOutAddBufferAttributeOption(&mapped, 0x20);
    Require(mapped.option == 0x21 && mapped.width == 123, "AddBufferAttributeOption changed another field");
    sceVideoOutRemoveBufferAttributeOption(&mapped, 1);
    Require(mapped.option == 0x20 && mapped.width == 123, "RemoveBufferAttributeOption changed another field");

    auto* const unmapped = reinterpret_cast<void*>(Unmapped);
    auto* const attribute2 = static_cast<VideoOutBufferAttribute2*>(unmapped);
    auto* const attribute = static_cast<VideoOutBufferAttribute*>(unmapped);
    for (auto* const pointer : {static_cast<void*>(nullptr), reinterpret_cast<void*>(std::uintptr_t{0x10})}) {
        auto* const fault2 = static_cast<VideoOutBufferAttribute2*>(pointer);
        auto* const fault = static_cast<VideoOutBufferAttribute*>(pointer);
        Require(Faults([&] { sceVideoOutSetBufferAttribute2(fault2, 0x8000000000000000ull, 0, 1920, 1080, 0, 0, 0); }), "SetBufferAttribute2 did not fault on a null or unreadable attribute");
        Require(Faults([&] { sceVideoOutSetBufferAttribute(fault, 0x80000000u, 1, 0, 1920, 1080, 1920); }), "SetBufferAttribute did not fault on a null or unreadable attribute");
        Require(Faults([&] { sceVideoOutAddBufferAttributeOption(fault2, 0x40); }), "AddBufferAttributeOption did not fault on a null or unreadable attribute");
        Require(Faults([&] { sceVideoOutRemoveBufferAttributeOption(fault2, 0x4); }), "RemoveBufferAttributeOption did not fault on a null or unreadable attribute");
    }
    auto* const event = static_cast<KernelEvent*>(unmapped);
    auto* const data = static_cast<std::int64_t*>(unmapped);
    auto* const options = static_cast<VideoOutOutputOptions*>(unmapped);
    auto* const color = static_cast<VideoOutColorSettings*>(unmapped);
    auto* const conversion = static_cast<VideoOutColorSpaceConversionSettings*>(unmapped);

    Require(Faults([&] { sceVideoOutSetBufferAttribute2(attribute2, 0x8000000000000000ull, 0, 64, 64, 0, 0, 0); }), "SetBufferAttribute2 wrote an unmapped attribute");
    Require(Faults([&] { sceVideoOutAddBufferAttributeOption(attribute2, 0); }), "AddBufferAttributeOption read an unmapped attribute");
    Require(Faults([&] { sceVideoOutRemoveBufferAttributeOption(attribute2, 0); }), "RemoveBufferAttributeOption read an unmapped attribute");
    Require(Faults([&] { sceVideoOutSetBufferAttribute(attribute, 0x80000000u, 0, 0, 64, 64, 64); }), "SetBufferAttribute wrote an unmapped attribute");
    Require(sceVideoOutGetEventId(event) == InvalidAddress, "GetEventId accepted an unmapped event");
    Require(Throws([&] { sceVideoOutGetEventCount(event); }), "GetEventCount read an unmapped event");
    Require(sceVideoOutGetEventData(event, data) == InvalidAddress, "GetEventData accepted an unmapped event");
    KernelEvent valid{};
    valid.filter = EVFILT_VIDEO_OUT;
    Require(sceVideoOutGetEventData(&valid, data) == InvalidAddress, "GetEventData accepted an unmapped output");
    Require(Throws([&] { sceVideoOutSysInitMode(unmapped); }), "SysInitMode wrote an unmapped mode");
    Require(sceVideoOutSysModeIsHdr(unmapped) == 0, "SysModeIsHdr read an unmapped mode");
    Require(sceVideoOutSysIsModeS3d(unmapped) == 0, "SysIsModeS3d read an unmapped mode");
    Require(sceVideoOutSysModeIsVrLegacy(unmapped) == 0, "SysModeIsVrLegacy read an unmapped mode");
    Require(sceVideoOutSysModeIsVrNative(unmapped) == 0, "SysModeIsVrNative read an unmapped mode");
    Require(sceVideoOutSysModeIsVr(unmapped) == 0, "SysModeIsVr read an unmapped mode");
    Require(sceVideoOutSysModeIsSystemDefault(unmapped) == 1, "SysModeIsSystemDefault read an unmapped mode");
    Require(Faults([&] { sceVideoOutInitializeOutputOptions(options); }, "sceVideoOutInitializeOutputOptions"), "InitializeOutputOptions wrote an unmapped options block");
    Require(Throws([&] { sceVideoOutColorSettingsSetGamma(color, 1.0f); }), "ColorSettingsSetGamma wrote an unmapped setting");
    Require(Throws([&] { sceVideoOutColorSpaceConversionSettingsSetDefaultSdrToHdrConversion(conversion); }), "the conversion defaults wrote an unmapped setting");
    std::puts("VideoOut pointer fault tests passed");
}
