#include "prx/libSceVideoOut/include/Buffer.hpp"
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>

#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libSceVideoOut/include/VideoOutDriver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/HmdOutput.hpp"

AgcDriver::DisplayBuffer DescribeVideoOutBuffer(const VideoOutBuffer& buffer, const BufferAttributeGroup& group) {
    const auto& attribute = group.attribute;
    if (attribute.reserved0 != 0 || attribute.pad0 != 0 || attribute.reserved1[0] != 0 || attribute.reserved1[1] != 0 || attribute.reserved1[2] != 0) throw std::runtime_error("VideoOut: reserved buffer attribute bits are set");
    if (attribute.tiling_mode > 1 || (attribute.tiling_mode == 0 && attribute.pitch_in_pixel != 0) || attribute.aspect_ratio != 0 || (attribute.option != VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_NONE && attribute.option != VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_STRICT_COLORIMETRY)) throw std::runtime_error("VideoOut: unsupported tiling " + std::to_string(attribute.tiling_mode) + ", pitch " + std::to_string(attribute.pitch_in_pixel) + ", aspect ratio " + std::to_string(attribute.aspect_ratio) + " or buffer option " + std::to_string(attribute.option));
    const auto hex = [](std::uint64_t value) {
        char text[24];
        std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(value));
        return std::string(text);
    };
    const bool compressed = group.category == VIDEO_OUT_BUFFER_ATTRIBUTE_CATEGORY_COMPRESSED;
    if (!compressed && group.category != VIDEO_OUT_BUFFER_ATTRIBUTE_CATEGORY_UNCOMPRESSED) throw std::runtime_error("VideoOut: unknown buffer category " + std::to_string(group.category));
    if (!compressed && (buffer.metadataAddress != 0 || attribute.dcc_control != 0 || attribute.dcc_cb_register_clear_color != 0)) throw std::runtime_error("VideoOut: uncompressed buffer with DCC metadata " + hex(buffer.metadataAddress) + ", dcc_control " + hex(attribute.dcc_control) + " or DCC clear color " + hex(attribute.dcc_cb_register_clear_color));
    if (compressed && buffer.metadataAddress == 0) throw std::runtime_error("VideoOut: DCC-compressed buffer " + hex(buffer.dataAddress) + " without DCC metadata");
    if (compressed && attribute.tiling_mode != 0) throw std::runtime_error("VideoOut: DCC-compressed buffer " + hex(buffer.dataAddress) + " with linear tiling");
    if (compressed && (attribute.dcc_control & ~VIDEO_OUT_DCC_CONTROL_BLOCK_LAYOUT) != 0) throw std::runtime_error("VideoOut: unsupported DCC control " + hex(attribute.dcc_control) + " (only the block size and independence fields " + hex(VIDEO_OUT_DCC_CONTROL_BLOCK_LAYOUT) + " are known)");
    AgcDriver::DisplayBuffer result{buffer.dataAddress, attribute.pixel_format, attribute.width, attribute.height, attribute.tiling_mode, attribute.pitch_in_pixel, compressed ? buffer.metadataAddress : 0, compressed ? attribute.dcc_cb_register_clear_color : 0};
    if (group.ps4) result.alignment = 4096;
    if (group.ps4 && attribute.tiling_mode == 0) {
        result.tilingMode = AgcDriver::DisplayTilingGcn;
        result.pitchInPixel = group.ps4Pitch;
    }
    static_cast<void>(AgcDriverDisplayBufferSize_nid_postfix(result));
    return result;
}

int CheckBufferSlots_nid_no_patch(const VideoOutConfig& cfg, int setIndex, int bufferIndexStart, int bufferNum) {
    for (int i = 0; i < bufferNum; ++i) {
        if (cfg.buffers[bufferIndexStart + i].Occupied()) return VIDEO_OUT_ERROR_SLOT_OCCUPIED;
    }
    return cfg.groups[setIndex].occupied ? VIDEO_OUT_ERROR_INVALID_VALUE : 0;
}

namespace {

AgcDriver::DisplayBuffer DescribeBufferMemory(const VideoOutBuffer& buffer, BufferAttributeGroup group) {
    if (group.ps4) group.attribute.option &= ~VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_VR;
    return DescribeVideoOutBuffer(buffer, group);
}

void PublishHmdBuffers(const VideoOutConfig& cfg, int setIndex) {
    const auto& group = cfg.groups[setIndex];
    if (!group.hmd2) return;
    for (std::uint32_t index = 0; index < cfg.buffers.size(); ++index) {
        if (cfg.buffers[index].groupIndex != setIndex) continue;
        const auto display = DescribeVideoOutBuffer(cfg.buffers[index], group);
        if (!AgcDriverHmdRegisterBuffer_nid_no_patch(index, &display)) throw std::runtime_error("VideoOut: the headset has no slot for buffer " + std::to_string(index));
    }
}

int CommitBufferGroup(const std::string& function, VideoOutConfig& cfg, int setIndex, int bufferIndexStart, const VideoOutBuffers* buffers, int bufferNum, const BufferAttributeGroup& group) {
    std::unique_lock lock(cfg.mutex);
    cfg.Check();
    if (cfg.closing) {
        throw std::runtime_error(function + ": VIDEO_OUT_ERROR_INVALID_HANDLE");
    }
    if (!group.ps4) {
        const int refused = CheckBufferSlots_nid_no_patch(cfg, setIndex, bufferIndexStart, bufferNum);
        if (refused != 0) return refused;
    }
    if (setIndex < 0) {
        for (int index = 0; index < VIDEO_OUT_BUFFER_ATTRIBUTE_NUM_MAX && setIndex < 0; ++index)
            if (!cfg.groups[index].occupied) setIndex = index;
        if (setIndex < 0) {
            throw std::runtime_error(function + ": VIDEO_OUT_ERROR_NO_EMPTY_SLOT");
        }
    }
    for (int i = 0; i < bufferNum; i++) {
        if (cfg.buffers[bufferIndexStart + i].Occupied()) {
            throw std::runtime_error(function + ": VIDEO_OUT_ERROR_SLOT_OCCUPIED");
        }
    }
    std::array<VideoOutBuffer, VIDEO_OUT_BUFFER_NUM_MAX> registered{};
    for (int i = 0; i < bufferNum; ++i) {
        registered[i] = {setIndex, reinterpret_cast<uint64_t>(buffers[i].data), reinterpret_cast<uint64_t>(buffers[i].metadata)};
        const auto display = DescribeBufferMemory(registered[i], group);
        AgcDriverCheckGuestMemory_nid_postfix(buffers[i].data, AgcDriverDisplayBufferSize_nid_postfix(display), display.alignment);
    }
    cfg.groups[setIndex] = group;
    cfg.width = group.attribute.width;
    cfg.height = group.attribute.height;
    for (int i = 0; i < bufferNum; i++) {
        cfg.buffers[bufferIndexStart + i] = registered[i];
        cfg.buffersEverRegistered.set(bufferIndexStart + i);
        auto& label = cfg.bufferLabels[bufferIndexStart + i];
        AgcDriverStoreGuestLabel_nid_postfix(&label, 0);
    }
    if (group.ps4) cfg.ps4 = true;
    PublishHmdBuffers(cfg, setIndex);
    return setIndex;
}

uint64_t Ps5PixelFormat(uint32_t pixelFormat) {
    if (pixelFormat == 0x80000000u) return 0x8000000000000000ull;
    if (pixelFormat == 0x80002200u) return 0x8000000022000000ull;
    if (pixelFormat == 0x88000000u) return 0x8100000000000000ull;
    char text[96];
    std::snprintf(text, sizeof(text), "sceVideoOutRegisterBuffers: unsupported PS4 pixel format 0x%08x", pixelFormat);
    throw std::runtime_error(text);
}

uint32_t Ps4TiledPitch(uint32_t tilingMode, uint32_t width, uint32_t pitchInPixel) {
    if (tilingMode != 0) return 0;
    return pitchInPixel != 0 ? pitchInPixel : (width + 127u) / 128u * 128u;
}

bool Ps4BufferOptionAccepted(uint32_t option) {
    const std::uint64_t rest = (option & VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_VR) == VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_VR ? option & ~VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_VR : option;
    return rest == VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_NONE || rest == VIDEO_OUT_BUFFER_ATTRIBUTE_OPTION_STRICT_COLORIMETRY;
}

}

extern "C" {

int APS5_VABI sceVideoOutGetBufferLabelAddress(int handle, uintptr_t* address) try {
    if (address == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    auto& driver = VideoOutDriver::Get();
    if (!driver.HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    auto cfg = driver.GetConfig(handle);
    std::lock_guard lock(cfg->mutex);
    cfg->CheckAlive();
    if (cfg->Closed()) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    const auto labels = reinterpret_cast<uintptr_t>(cfg->bufferLabels.data());
    if (!GuestPtr<uintptr_t>(address).CopyOut(labels)) GuestFault_nid_no_patch(__func__);
    return VIDEO_OUT_BUFFER_NUM_MAX;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

uintptr_t VideoOutBufferLabelAddress_nid_postfix(int handle) {
    uintptr_t address = 0;
    if (sceVideoOutGetBufferLabelAddress(handle, &address) != VIDEO_OUT_BUFFER_NUM_MAX) throw std::runtime_error("VideoOut: buffer labels of an invalid handle");
    return address;
}

void APS5_VABI sceVideoOutSetBufferAttribute2(VideoOutBufferAttribute2* attribute, uint64_t pixelFormat, uint32_t tilingMode, uint32_t width, uint32_t height, uint64_t option, uint32_t dccControl, uint64_t dccCbRegisterClearColor) {
    if (attribute == nullptr) GuestFault_nid_no_patch(__func__);
    VideoOutBufferAttribute2 value{};
    std::memset(&value, 0, sizeof(value));
    value.tiling_mode = tilingMode;
    value.aspect_ratio = 0;
    value.width = width;
    value.height = height;
    value.pitch_in_pixel = 0;
    value.option = option;
    value.pixel_format = pixelFormat;
    value.dcc_cb_register_clear_color = dccCbRegisterClearColor;
    value.dcc_control = dccControl;
    if (!GuestPtr<VideoOutBufferAttribute2>(attribute).CopyOut(value)) GuestFault_nid_no_patch(__func__);
}

void APS5_VABI sceVideoOutAddBufferAttributeOption(VideoOutBufferAttribute2* attribute, uint64_t option) {
    if (attribute == nullptr) GuestFault_nid_no_patch(__func__);
    const auto optionAddress = reinterpret_cast<const std::byte*>(attribute) + offsetof(VideoOutBufferAttribute2, option);
    std::uint64_t value = 0;
    if (!GuestBytes(optionAddress).CopyIn(&value, sizeof(value))) GuestFault_nid_no_patch(__func__);
    value |= option;
    if (!GuestBytes(optionAddress).CopyOut(&value, sizeof(value))) GuestFault_nid_no_patch(__func__);
}

void APS5_VABI sceVideoOutRemoveBufferAttributeOption(VideoOutBufferAttribute2* attribute, uint64_t option) {
    if (attribute == nullptr) GuestFault_nid_no_patch(__func__);
    const auto optionAddress = reinterpret_cast<const std::byte*>(attribute) + offsetof(VideoOutBufferAttribute2, option);
    std::uint64_t value = 0;
    if (!GuestBytes(optionAddress).CopyIn(&value, sizeof(value))) GuestFault_nid_no_patch(__func__);
    value &= ~option;
    if (!GuestBytes(optionAddress).CopyOut(&value, sizeof(value))) GuestFault_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutRegisterBuffers2(int handle, int setIndex, int bufferIndexStart, const VideoOutBuffers* buffers, int bufferNum, const VideoOutBufferAttribute2* attribute, int category, void* option) try {
    if (handle <= 0 || handle >= VIDEO_OUT_NUM_MAX) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (handle == VIDEO_OUT_HMD_HANDLE && !VideoOutDriver::Get().HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    if (cfg == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_HANDLE");
    }
    if (buffers == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    if (attribute == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_OPTION");
    }
    if (option != nullptr) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_OPTION");
    }
    if (setIndex < 0 || setIndex >= VIDEO_OUT_BUFFER_ATTRIBUTE_NUM_MAX || bufferIndexStart < 0 || bufferIndexStart >= VIDEO_OUT_BUFFER_NUM_MAX || bufferNum < 1 || bufferNum > VIDEO_OUT_BUFFER_NUM_MAX) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_VALUE");
    }
    if (bufferIndexStart + bufferNum > VIDEO_OUT_BUFFER_NUM_MAX) return VIDEO_OUT_ERROR_INVALID_VALUE;
    const bool hmdCategory = category == VIDEO_OUT_BUFFER_ATTRIBUTE_CATEGORY_HMD2 && cfg->busType == VIDEO_OUT_BUS_TYPE_HMD2_MAIN;
    if (!hmdCategory && category != VIDEO_OUT_BUFFER_ATTRIBUTE_CATEGORY_UNCOMPRESSED && category != VIDEO_OUT_BUFFER_ATTRIBUTE_CATEGORY_COMPRESSED) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_CATEGORY");
    }
    VideoOutBufferAttribute2 attributeValue{};
    if (!GuestPtr<const VideoOutBufferAttribute2>(attribute).CopyIn(attributeValue)) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    std::array<VideoOutBuffers, VIDEO_OUT_BUFFER_NUM_MAX> bufferValues{};
    if (!GuestPtr<const VideoOutBuffers>(buffers).CopyIn(bufferValues.data(), static_cast<std::size_t>(bufferNum))) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    if (hmdCategory) {
        for (int i = 0; i < bufferNum; ++i) {
            std::array<std::uint64_t, 2> pair{};
            std::uint64_t record = 0;
            if (!GuestPtr<const std::uint64_t>(bufferValues[i].data).CopyIn(pair.data(), pair.size()) || pair[1] != 2
                || !GuestPtr<const std::uint64_t>(reinterpret_cast<const void*>(pair[0])).CopyIn(&record, 1)) {
                throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
            }
            bufferValues[i].data = reinterpret_cast<const void*>(record >> 24);
        }
    }
    BufferAttributeGroup group{};
    group.attribute = attributeValue;
    group.category = hmdCategory ? VIDEO_OUT_BUFFER_ATTRIBUTE_CATEGORY_UNCOMPRESSED : category;
    group.occupied = true;
    group.hmd2 = hmdCategory;
    const int committed = CommitBufferGroup(__func__, *cfg, setIndex, bufferIndexStart, bufferValues.data(), bufferNum, group);
    return committed < 0 ? committed : 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

void APS5_VABI sceVideoOutSetBufferAttribute(VideoOutBufferAttribute* attribute, uint32_t pixelFormat, uint32_t tilingMode, uint32_t aspectRatio, uint32_t width, uint32_t height, uint32_t pitchInPixel) {
    if (attribute == nullptr) GuestFault_nid_no_patch(__func__);
    VideoOutBufferAttribute value{};
    std::memset(&value, 0, sizeof(value));
    value.pixel_format = pixelFormat;
    value.tiling_mode = tilingMode;
    value.aspect_ratio = aspectRatio;
    value.width = width;
    value.height = height;
    value.pitch_in_pixel = pitchInPixel;
    if (!GuestPtr<VideoOutBufferAttribute>(attribute).CopyOut(value)) GuestFault_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutRegisterBuffers(int handle, int bufferIndexStart, void* const* addresses, int bufferNum, const VideoOutBufferAttribute* attribute) try {
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    if (cfg == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_HANDLE");
    }
    if (addresses == nullptr || attribute == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    if (bufferIndexStart < 0 || bufferIndexStart >= VIDEO_OUT_BUFFER_NUM_MAX || bufferNum < 1 || bufferNum > VIDEO_OUT_BUFFER_NUM_MAX || bufferIndexStart + bufferNum > VIDEO_OUT_BUFFER_NUM_MAX) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_VALUE");
    }
    VideoOutBufferAttribute attributeValue{};
    if (!GuestPtr<const VideoOutBufferAttribute>(attribute).CopyIn(attributeValue)) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    std::array<void*, VIDEO_OUT_BUFFER_NUM_MAX> addressValues{};
    if (!GuestPtr<void* const>(addresses).CopyIn(addressValues.data(), static_cast<std::size_t>(bufferNum))) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    if (!Ps4BufferOptionAccepted(attributeValue.option) || attributeValue.reserved0 != 0 || attributeValue.reserved1 != 0) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_OPTION");
    }
    if (attributeValue.tiling_mode > 1) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_TILING_MODE");
    }
    BufferAttributeGroup group{};
    group.attribute.pixel_format = Ps5PixelFormat(attributeValue.pixel_format);
    group.attribute.tiling_mode = attributeValue.tiling_mode;
    group.attribute.aspect_ratio = attributeValue.aspect_ratio;
    group.attribute.width = attributeValue.width;
    group.attribute.height = attributeValue.height;
    group.attribute.pitch_in_pixel = attributeValue.tiling_mode == 0 ? 0 : attributeValue.pitch_in_pixel;
    group.attribute.option = attributeValue.option;
    group.ps4Pitch = Ps4TiledPitch(attributeValue.tiling_mode, attributeValue.width, attributeValue.pitch_in_pixel);
    group.category = VIDEO_OUT_BUFFER_ATTRIBUTE_CATEGORY_UNCOMPRESSED;
    group.occupied = true;
    group.ps4 = true;
    std::array<VideoOutBuffers, VIDEO_OUT_BUFFER_NUM_MAX> buffers{};
    for (int i = 0; i < bufferNum; ++i) buffers[i].data = addressValues[i];
    return CommitBufferGroup(__func__, *cfg, -1, bufferIndexStart, buffers.data(), bufferNum, group);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutSubmitChangeBufferAttribute(int handle, int setIndex, const VideoOutBufferAttribute* attribute) try {
    if (attribute == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    auto& driver = VideoOutDriver::Get();
    if (!driver.HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    auto cfg = driver.GetConfig(handle);
    if (setIndex < 0 || setIndex >= VIDEO_OUT_BUFFER_ATTRIBUTE_NUM_MAX) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_INDEX");
    }
    std::unique_lock lock(cfg->mutex);
    cfg->Check();
    if (cfg->closing) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (!cfg->groups[setIndex].occupied) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_INDEX");
    }
    if (!cfg->groups[setIndex].ps4) {
        throw std::runtime_error(std::string(__func__) + ": changing a PS5 buffer group through the PS4 call is not implemented");
    }
    VideoOutBufferAttribute attributeValue{};
    if (!GuestPtr<const VideoOutBufferAttribute>(attribute).CopyIn(attributeValue)) {
        return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    }
    if (attributeValue.reserved0 != 0 || attributeValue.reserved1 != 0) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_OPTION");
    }
    if (attributeValue.aspect_ratio != 0) return VIDEO_OUT_ERROR_INVALID_ASPECT_RATIO;
    if (attributeValue.width > attributeValue.pitch_in_pixel) return VIDEO_OUT_ERROR_INVALID_PITCH;
    if (attributeValue.tiling_mode > 1) return VIDEO_OUT_ERROR_INVALID_TILING_MODE;
    if (!Ps4BufferOptionAccepted(attributeValue.option)) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_OPTION");
    }
    auto group = cfg->groups[setIndex];
    group.attribute = VideoOutBufferAttribute2{};
    group.attribute.pixel_format = Ps5PixelFormat(attributeValue.pixel_format);
    group.attribute.tiling_mode = attributeValue.tiling_mode;
    group.attribute.aspect_ratio = attributeValue.aspect_ratio;
    group.attribute.width = attributeValue.width;
    group.attribute.height = attributeValue.height;
    group.attribute.pitch_in_pixel = attributeValue.tiling_mode == 0 ? 0 : attributeValue.pitch_in_pixel;
    group.attribute.option = attributeValue.option;
    group.ps4Pitch = Ps4TiledPitch(attributeValue.tiling_mode, attributeValue.width, attributeValue.pitch_in_pixel);
    for (int i = 0; i < VIDEO_OUT_BUFFER_NUM_MAX; ++i) {
        if (cfg->buffers[i].groupIndex != setIndex) continue;
        const auto display = DescribeBufferMemory(cfg->buffers[i], group);
        AgcDriverCheckGuestMemory_nid_postfix(reinterpret_cast<const void*>(display.address), AgcDriverDisplayBufferSize_nid_postfix(display), display.alignment);
    }
    cfg->groups[setIndex] = group;
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutSubmitChangeBufferAttribute2(int handle, int setIndex, const VideoOutBufferAttribute2* attribute, void* option) try {
    auto& driver = VideoOutDriver::Get();
    if (!driver.HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    auto cfg = driver.GetConfig(handle);
    if (attribute == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_OPTION");
    }
    if (setIndex < 0 || setIndex >= VIDEO_OUT_BUFFER_ATTRIBUTE_NUM_MAX) return VIDEO_OUT_ERROR_INVALID_INDEX;
    if (option != nullptr) return VIDEO_OUT_ERROR_INVALID_OPTION;
    std::unique_lock lock(cfg->mutex);
    cfg->Check();
    if (cfg->closing) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_INDEX");
    }
    if (!cfg->groups[setIndex].occupied) return VIDEO_OUT_ERROR_INVALID_INDEX;
    VideoOutBufferAttribute2 attributeValue{};
    if (!GuestPtr<const VideoOutBufferAttribute2>(attribute).CopyIn(attributeValue)) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    auto group = cfg->groups[setIndex];
    group.attribute = attributeValue;
    if (group.ps4) group.ps4Pitch = Ps4TiledPitch(attributeValue.tiling_mode, attributeValue.width, attributeValue.pitch_in_pixel);
    for (int i = 0; i < VIDEO_OUT_BUFFER_NUM_MAX; ++i) {
        if (cfg->buffers[i].groupIndex != setIndex) continue;
        const auto display = DescribeVideoOutBuffer(cfg->buffers[i], group);
        AgcDriverCheckGuestMemory_nid_postfix(reinterpret_cast<const void*>(display.address), AgcDriverDisplayBufferSize_nid_postfix(display), display.alignment);
    }
    cfg->groups[setIndex] = group;
    PublishHmdBuffers(*cfg, setIndex);
    lock.unlock();
    if (group.hmd2) AgcDriverHmdWaitUnused_nid_no_patch();
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutUnregisterBuffers(int handle, int setIndex) try {
    if (handle <= 0 || handle >= VIDEO_OUT_NUM_MAX || !VideoOutDriver::Get().HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    if (setIndex < 0 || setIndex >= VIDEO_OUT_BUFFER_ATTRIBUTE_NUM_MAX) return VIDEO_OUT_ERROR_INVALID_VALUE;
    std::unique_lock lock(cfg->mutex);
    cfg->Check();
    if (cfg->closing) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_HANDLE");
    }
    if (!cfg->groups[setIndex].occupied) {
        return VIDEO_OUT_ERROR_INVALID_VALUE;
    }
    const auto shown = cfg->flipStatus.currentBuffer;
    if (cfg->busType == VIDEO_OUT_BUS_TYPE_MAIN && shown >= 0 && shown < VIDEO_OUT_BUFFER_NUM_MAX && cfg->buffers[shown].groupIndex == setIndex) return VIDEO_OUT_ERROR_RESOURCE_BUSY;
    for (int i = 0; i < VIDEO_OUT_BUFFER_NUM_MAX; ++i) {
        if (cfg->buffers[i].groupIndex == setIndex && cfg->bufferPending[i] != 0) throw std::runtime_error("VideoOut: cannot unregister a buffer with a pending flip");
    }
    if (shown >= 0 && shown < VIDEO_OUT_BUFFER_NUM_MAX && cfg->buffers[shown].groupIndex == setIndex) cfg->shownBufferUnregistered = true;
    const bool hmd2 = cfg->groups[setIndex].hmd2;
    cfg->groups[setIndex] = BufferAttributeGroup{};
    for (std::uint32_t index = 0; index < cfg->buffers.size(); ++index) {
        auto& buf = cfg->buffers[index];
        if (buf.groupIndex == setIndex) {
            buf = VideoOutBuffer{};
            if (hmd2) AgcDriverHmdUnregisterBuffer_nid_no_patch(index);
        }
    }
    lock.unlock();
    if (hmd2) AgcDriverHmdWaitUnused_nid_no_patch();
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutSubmitEopFlip(int handle, int index, int flipMode, int64_t flipArg, std::uint32_t* token) try {
    if (token == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    return VideoOutDriver::Get().SubmitEopFlip(handle, index, flipMode, flipArg, token);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutSubmitFlip(int handle, int index, int flipMode, int64_t flipArg) try {
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    if (cfg == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_HANDLE");
    }
    // Every mode is presented at the next vsync; HSYNC/WINDOW variants only change tearing behaviour.
    if (!ValidVideoOutFlipMode(flipMode)) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_VALUE");
    }
    if (index < VIDEO_OUT_BUFFER_INDEX_BLACK || index >= VIDEO_OUT_BUFFER_NUM_MAX) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_INDEX");
    }
    std::unique_lock lock(cfg->mutex);
    cfg->Check();
    if (cfg->closing) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_HANDLE");
    }
    if (!cfg->FlipModeMatchesLink(flipMode)) return VIDEO_OUT_ERROR_INVALID_FLIP_MODE;
    const bool special = (index == VIDEO_OUT_BUFFER_INDEX_BLANK || index == VIDEO_OUT_BUFFER_INDEX_BLACK);
    if (!special && !cfg->buffers[index].Occupied()) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_INDEX");
    }
    lock.unlock();
    return VideoOutDriver::Get().SubmitFlip(handle, index, flipMode, flipArg);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

}
