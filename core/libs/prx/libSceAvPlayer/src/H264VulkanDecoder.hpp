// SPDX-FileCopyrightText: Copyright 2024-2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"

#include <array>
#include <cstdlib>
#include <memory>
#include <mutex>

extern "C" {
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_vulkan.h>
#include <libavutil/imgutils.h>
}

namespace {
struct AvPlayerVulkanProbe {
    std::shared_ptr<AgcDriver::VulkanDevice> device;
    AgcDriver::VulkanDevice::H264ProbeHandles handles{};
    VkPhysicalDeviceVulkan11Features features11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
    VkPhysicalDeviceVulkan12Features features12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan13Features features13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};

    static std::mutex& DecodeQueueMutex() {
        static std::mutex mutex;
        return mutex;
    }

    static void Lock(AVHWDeviceContext* context, std::uint32_t family, std::uint32_t) {
        const auto& self = *static_cast<AvPlayerVulkanProbe*>(context->user_opaque);
        if (family == self.handles.graphicsFamily) AgcDriver::GuestMemory::GpuMutex().lock();
        else DecodeQueueMutex().lock();
    }

    static void Unlock(AVHWDeviceContext* context, std::uint32_t family, std::uint32_t) {
        const auto& self = *static_cast<AvPlayerVulkanProbe*>(context->user_opaque);
        if (family == self.handles.graphicsFamily) AgcDriver::GuestMemory::GpuMutex().unlock();
        else DecodeQueueMutex().unlock();
    }

    static void Free(AVHWDeviceContext* context) {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        delete static_cast<AvPlayerVulkanProbe*>(context->user_opaque);
    }
};

AVPixelFormat SelectAvPlayerVulkanFormat(AVCodecContext* decoder, const AVPixelFormat* choices) {
    for (const auto* format = choices; *format != AV_PIX_FMT_NONE; ++format) {
        if (*format == AV_PIX_FMT_VULKAN) return *format;
    }
    return avcodec_default_get_format(decoder, choices);
}

void TryAvPlayerVulkanDecoder(AVCodecContext& context, const AVCodec& codec) {
    if (codec.id != AV_CODEC_ID_H264 || !std::getenv("ANYPS5_TEST_AVPLAYER_VULKAN")) return;
    for (int i = 0;; ++i) {
        const auto* config = avcodec_get_hw_config(&codec, i);
        if (!config) return;
        if (config->device_type == AV_HWDEVICE_TYPE_VULKAN &&
            (config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) != 0) break;
    }

    auto shared = std::make_unique<AvPlayerVulkanProbe>();
    try {
        shared->device = AgcDriver::DriverDetail::Driver::Get().AcquireH264ProbeDevice();
    } catch (const std::exception& error) {
        APS5_LOG_ERR("AvPlayer Vulkan device probe unavailable: %s", error.what());
        return;
    }
    if (!shared->device) return;
    shared->handles = shared->device->H264DecodeProbeHandles();
    const auto& handles = shared->handles;
    if (handles.decodeFamily == VK_QUEUE_FAMILY_IGNORED) return;

    AVBufferRef* ref = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_VULKAN);
    if (!ref) return;
    auto* hw = reinterpret_cast<AVHWDeviceContext*>(ref->data);
    auto* vk = static_cast<AVVulkanDeviceContext*>(hw->hwctx);
    vk->get_proc_addr = handles.getInstanceProcAddr;
    vk->inst = handles.instance;
    vk->phys_dev = handles.physical;
    vk->act_dev = handles.device;
    vk->device_features = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &shared->features11, handles.features};
    shared->features11.pNext = &shared->features12;
    shared->features11.samplerYcbcrConversion = VK_TRUE;
    shared->features12.pNext = &shared->features13;
    shared->features12.timelineSemaphore = VK_TRUE;
    shared->features12.hostQueryReset = VK_TRUE;
    shared->features13.synchronization2 = VK_TRUE;
    static constexpr std::array extensions{
        VK_KHR_VIDEO_QUEUE_EXTENSION_NAME,
        VK_KHR_VIDEO_DECODE_QUEUE_EXTENSION_NAME,
        VK_KHR_VIDEO_DECODE_H264_EXTENSION_NAME,
    };
    vk->enabled_dev_extensions = extensions.data();
    vk->nb_enabled_dev_extensions = static_cast<int>(extensions.size());
    vk->qf[0] = {static_cast<int>(handles.graphicsFamily), 1,
                static_cast<VkQueueFlagBits>(VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT),
                VK_VIDEO_CODEC_OPERATION_NONE_KHR};
    vk->qf[1] = {static_cast<int>(handles.decodeFamily), 1, VK_QUEUE_VIDEO_DECODE_BIT_KHR,
                VK_VIDEO_CODEC_OPERATION_DECODE_H264_BIT_KHR};
    vk->nb_qf = 2;
#if FF_API_VULKAN_FIXED_QUEUES
    vk->queue_family_index = vk->queue_family_comp_index = vk->queue_family_tx_index = static_cast<int>(handles.graphicsFamily);
    vk->nb_graphics_queues = vk->nb_comp_queues = vk->nb_tx_queues = 1;
    vk->queue_family_decode_index = static_cast<int>(handles.decodeFamily);
    vk->nb_decode_queues = 1;
    vk->queue_family_encode_index = -1;
#endif
    vk->lock_queue = AvPlayerVulkanProbe::Lock;
    vk->unlock_queue = AvPlayerVulkanProbe::Unlock;
    hw->user_opaque = shared.release();
    hw->free = AvPlayerVulkanProbe::Free;
    if (av_hwdevice_ctx_init(ref) < 0) {
        av_buffer_unref(&ref);
        return;
    }
    context.hw_device_ctx = ref;
    context.get_format = SelectAvPlayerVulkanFormat;
    context.thread_count = 1;
}
}
