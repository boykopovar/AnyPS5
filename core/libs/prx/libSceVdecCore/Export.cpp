// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "prx/libSceVdecCore/include/Api.hpp"
#include "prx/libSceVdecCore/include/Decoder.hpp"
#include "common/VideoFrameCrop.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <deque>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/buffer.h>
#include <libswscale/swscale.h>
}

namespace {

constexpr int VdecCoreErrorInvalidArgument = static_cast<int>(0x80C00001);
constexpr int VdecCoreErrorInvalidCodecType = static_cast<int>(0x80C00003);
constexpr int VdecCoreErrorNoPicture = static_cast<int>(0x80C00010);
constexpr int VdecCoreErrorFatal = static_cast<int>(0x80C00012);
constexpr int VdecCoreErrorDecodeRunning = static_cast<int>(0x80C00018);
constexpr std::int64_t VdecCorePtsInvalid = -1;
constexpr std::uint32_t CodecHevc = 4;
constexpr std::uint32_t MaxCodecType = 4;
constexpr std::uint32_t MaxDecoderType = 8;
constexpr std::int32_t MaxDpbFrameCount = 16;
constexpr std::uint32_t DefaultFrameWidth = 1920;
constexpr std::uint32_t DefaultFrameHeight = 1080;
constexpr std::uint32_t DefaultHorizontalAlign = 256;
constexpr std::uint32_t FrameHeightAlign = 16;
constexpr std::uint32_t FrameWidthAlign = 16;
constexpr std::uint32_t OutputPitchAlign = 64;
constexpr std::uint32_t FrameBufferPadding = 0x1000;
constexpr std::uint32_t FrameBufferGranularity = 0x10000;
constexpr std::uint32_t FrameBufferAlignment = 256;
constexpr std::uint64_t InstanceSize = 0x40000;
constexpr std::uint64_t ComputeSize = 0x10000;
constexpr std::uint32_t ComputeAlignment = 0x10000;
constexpr std::uint64_t MaxAccessUnitSize = static_cast<std::uint64_t>(std::numeric_limits<int>::max() - AV_INPUT_BUFFER_PADDING_SIZE - 1);

struct Geometry {
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t dpb;
    std::uint32_t horizontalAlign;
    std::uint32_t frameBufferSize;
};

struct PictureTimestamps {
    std::int64_t pts;
    std::int64_t dts;
};

struct Command {
    enum class Type {
        Packet,
        Reset,
        Flush,
    };
    Type type = Type::Packet;
    AVPacket* packet = nullptr;
    std::shared_ptr<std::atomic<bool>> done;
};

struct Decoder {
    std::uint32_t codecType = 0;
    Geometry geometry{};
    AVCodecContext* context = nullptr;
    SwsContext* scaler = nullptr;
    AVFrame* decodedFrame = nullptr;
    std::vector<VdecCoreMemoryBlock> mappedBlocks;
    std::vector<void*> frameBufferSlots;
    std::uint32_t currentSlot = 0;
    std::vector<std::uint8_t> fallbackFrameBuffer;
    std::mutex mutex;
    std::mutex outputMutex;
    std::condition_variable inputReady;
    std::condition_variable outputReady;
    std::deque<Command> commands;
    std::deque<AVFrame*> frames;
    bool busy = false;
    bool stopping = false;
    std::jthread worker;

    void Stop() {
        {
            std::lock_guard lock(mutex);
            stopping = true;
            worker.request_stop();
        }
        inputReady.notify_all();
        outputReady.notify_all();
    }

    ~Decoder() {
        Stop();
        if (worker.joinable()) worker.join();
        for (auto& command : commands) av_packet_free(&command.packet);
        commands.clear();
        for (auto* frame : frames) av_frame_free(&frame);
        frames.clear();
        av_frame_free(&decodedFrame);
        avcodec_free_context(&context);
        sws_freeContext(scaler);
    }
};

struct Decoders {
    std::mutex mutex;
    std::unordered_map<const void*, std::shared_ptr<Decoder>> live;
};

Decoders& State() {
    static Decoders decoders;
    return decoders;
}

std::uint32_t AlignUp(std::uint32_t value, std::uint32_t alignment) {
    const std::uint32_t remainder = value % alignment;
    return remainder == 0 ? value : value - remainder + alignment;
}

bool AlignUp64(std::uint64_t value, std::uint64_t alignment, std::uint64_t& out) {
    if (alignment == 0) return false;
    const std::uint64_t remainder = value % alignment;
    if (remainder == 0) {
        out = value;
        return true;
    }
    const std::uint64_t add = alignment - remainder;
    if (value > std::numeric_limits<std::uint64_t>::max() - add) return false;
    out = value + add;
    return true;
}

bool TryFrameGeometry(const VdecCoreConfigInfo& config, Geometry& geometry) {
    if (config.maxFrameWidth < 0 || config.maxFrameHeight < 0 || config.horizontalAlign < 0) return false;
    geometry = {};
    geometry.width = config.maxFrameWidth != 0 ? static_cast<std::uint32_t>(config.maxFrameWidth) : DefaultFrameWidth;
    geometry.height = config.maxFrameHeight != 0 ? static_cast<std::uint32_t>(config.maxFrameHeight) : DefaultFrameHeight;
    geometry.dpb = config.maxDpbFrameCount > 0 && config.maxDpbFrameCount <= MaxDpbFrameCount ? static_cast<std::uint32_t>(config.maxDpbFrameCount) : MaxDpbFrameCount;
    geometry.horizontalAlign = config.horizontalAlign > 0 ? static_cast<std::uint32_t>(config.horizontalAlign) : DefaultHorizontalAlign;
    std::uint64_t pitch = 0;
    std::uint64_t outputPitch = 0;
    std::uint64_t height = 0;
    if (!AlignUp64(geometry.width, geometry.horizontalAlign, pitch) ||
        !AlignUp64(geometry.width, OutputPitchAlign, outputPitch) ||
        !AlignUp64(geometry.height, FrameHeightAlign, height)) return false;
    pitch = std::max(pitch, outputPitch);
    if (pitch > std::numeric_limits<std::uint32_t>::max() || height > std::numeric_limits<std::uint32_t>::max()) return false;
    if (height != 0 && pitch > std::numeric_limits<std::uint64_t>::max() / height) return false;
    const std::uint64_t pixels = pitch * height;
    if (pixels > std::numeric_limits<std::uint64_t>::max() / 3) return false;
    const std::uint64_t nv12Bytes = pixels * 3 / 2;
    if (nv12Bytes > std::numeric_limits<std::uint64_t>::max() - FrameBufferPadding) return false;
    std::uint64_t totalSize = 0;
    if (!AlignUp64(nv12Bytes + FrameBufferPadding, FrameBufferGranularity, totalSize)) return false;
    if (totalSize > std::numeric_limits<std::uint32_t>::max()) return false;
    geometry.frameBufferSize = static_cast<std::uint32_t>(totalSize);
    return true;
}

void OpenCodec(Decoder& decoder) {
    const AVCodec* codec = avcodec_find_decoder(decoder.codecType == CodecHevc ? AV_CODEC_ID_HEVC : AV_CODEC_ID_H264);
    if (codec == nullptr) throw std::runtime_error("VdecCore: decoder is unavailable");
    decoder.context = avcodec_alloc_context3(codec);
    if (decoder.context == nullptr) throw std::runtime_error("VdecCore: cannot allocate codec context");
    decoder.context->width = static_cast<int>(decoder.geometry.width);
    decoder.context->height = static_cast<int>(decoder.geometry.height);
    decoder.context->apply_cropping = 0;
    decoder.context->flags |= AV_CODEC_FLAG_COPY_OPAQUE;
    if (avcodec_open2(decoder.context, codec, nullptr) < 0) throw std::runtime_error("VdecCore: cannot open decoder");
}

std::unordered_map<const void*, std::shared_ptr<Decoder>>::iterator Find(Decoders& state, const void* decoder, const char* caller) {
    const auto found = state.live.find(decoder);
    if (found == state.live.end()) throw std::invalid_argument(std::string(caller) + ": not a decoder sceVdecCoreCreateDecoder returned");
    return found;
}

std::shared_ptr<Decoder> Lookup(const void* decoder, const char* caller) {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    return Find(state, decoder, caller)->second;
}

void DrainFrames(Decoder& decoder) {
    while (true) {
        AVFrame* frame = av_frame_alloc();
        if (frame == nullptr) break;
        if (avcodec_receive_frame(decoder.context, frame) != 0) {
            av_frame_free(&frame);
            break;
        }
        std::lock_guard lock(decoder.mutex);
        decoder.frames.push_back(frame);
    }
}

void RunWorker(std::stop_token stop, Decoder* decoder) {
    while (!stop.stop_requested()) {
        Command command;
        {
            std::unique_lock lock(decoder->mutex);
            decoder->inputReady.wait(lock, [&] { return stop.stop_requested() || !decoder->commands.empty(); });
            if (stop.stop_requested()) break;
            command = std::move(decoder->commands.front());
            decoder->commands.pop_front();
            decoder->busy = true;
        }
        switch (command.type) {
        case Command::Type::Packet: {
            int result = avcodec_send_packet(decoder->context, command.packet);
            if (result == AVERROR_EOF) {
                avcodec_flush_buffers(decoder->context);
                result = avcodec_send_packet(decoder->context, command.packet);
            }
            if (result == AVERROR(EAGAIN)) {
                DrainFrames(*decoder);
                avcodec_send_packet(decoder->context, command.packet);
            }
            av_packet_free(&command.packet);
            DrainFrames(*decoder);
            break;
        }
        case Command::Type::Flush:
            avcodec_send_packet(decoder->context, nullptr);
            DrainFrames(*decoder);
            avcodec_flush_buffers(decoder->context);
            command.done->store(true, std::memory_order_release);
            break;
        case Command::Type::Reset:
            avcodec_flush_buffers(decoder->context);
            {
                std::lock_guard lock(decoder->mutex);
                for (auto* frame : decoder->frames) av_frame_free(&frame);
                decoder->frames.clear();
                decoder->currentSlot = 0;
            }
            command.done->store(true, std::memory_order_release);
            break;
        }
        std::lock_guard lock(decoder->mutex);
        decoder->busy = !decoder->commands.empty();
        decoder->outputReady.notify_all();
    }
}

std::uint32_t RunCommand(Decoder& decoder, Command::Type type) {
    auto done = std::make_shared<std::atomic<bool>>(false);
    std::unique_lock lock(decoder.mutex);
    if (decoder.stopping) return static_cast<std::uint32_t>(decoder.frames.size());
    decoder.commands.push_back({type, nullptr, done});
    decoder.inputReady.notify_one();
    decoder.outputReady.wait(lock, [&] { return decoder.stopping || done->load(std::memory_order_acquire); });
    return static_cast<std::uint32_t>(decoder.frames.size());
}

AVFrame* ConvertNv12(Decoder& decoder, const AVFrame& frame) {
    AVFrame* converted = av_frame_alloc();
    if (converted == nullptr) throw std::runtime_error("VdecCore: cannot allocate an NV12 frame");
    converted->format = AV_PIX_FMT_NV12;
    converted->width = frame.width;
    converted->height = frame.height;
    converted->sample_aspect_ratio = frame.sample_aspect_ratio;
    converted->color_range = frame.color_range;
    if (av_frame_get_buffer(converted, 0) < 0) {
        av_frame_free(&converted);
        throw std::runtime_error("VdecCore: cannot allocate an NV12 frame");
    }
    auto samples = static_cast<AVPixelFormat>(frame.format);
    if (samples == AV_PIX_FMT_YUVJ420P) samples = AV_PIX_FMT_YUV420P;
    else if (samples == AV_PIX_FMT_YUVJ422P) samples = AV_PIX_FMT_YUV422P;
    else if (samples == AV_PIX_FMT_YUVJ444P) samples = AV_PIX_FMT_YUV444P;
    decoder.scaler = sws_getCachedContext(decoder.scaler, frame.width, frame.height, samples, frame.width, frame.height, AV_PIX_FMT_NV12, SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (decoder.scaler == nullptr || sws_scale(decoder.scaler, frame.data, frame.linesize, 0, frame.height, converted->data, converted->linesize) != frame.height) {
        av_frame_free(&converted);
        throw std::runtime_error("VdecCore: cannot convert a decoded picture to NV12");
    }
    return converted;
}

bool CopyGuestOutSafe(void* dst, const void* src, std::size_t size) {
    const int saved = errno;
    const bool ok = GuestCopyOut_nid_no_patch(dst, src, size);
    errno = saved;
    return ok;
}

bool CopyNv12(std::uint8_t* destination, const AVFrame& frame, bool guestDestination) {
    const auto width = static_cast<std::uint32_t>(frame.width);
    const auto height = static_cast<std::uint32_t>(frame.height);
    const std::size_t pitch = AlignUp(width, OutputPitchAlign);
    const std::size_t alignedHeight = AlignUp(height, FrameHeightAlign);
    const std::size_t chromaBytes = AlignUp(width, 2);
    const std::size_t chromaRows = (height + 1) / 2;
    std::uint8_t* luma = destination;
    std::uint8_t* chroma = destination + pitch * alignedHeight;
    const auto lumaRow = [&](std::size_t row) { return frame.data[0] + static_cast<std::ptrdiff_t>(row) * frame.linesize[0]; };
    const auto chromaRow = [&](std::size_t row) { return frame.data[1] + static_cast<std::ptrdiff_t>(row) * frame.linesize[1]; };
    const auto writeRow = [&](std::uint8_t* dst, const std::uint8_t* src, std::size_t bytes) {
        if (!guestDestination) {
            std::memcpy(dst, src, bytes);
            return true;
        }
        return CopyGuestOutSafe(dst, src, bytes);
    };
    for (std::size_t row = 0; row < height; ++row) {
        if (!writeRow(luma + row * pitch, lumaRow(row), width)) return false;
    }
    for (std::size_t row = 0; row < chromaRows; ++row) {
        if (!writeRow(chroma + row * pitch, chromaRow(row), chromaBytes)) return false;
    }
    for (std::size_t row = height; row < alignedHeight && height > 0; ++row) {
        if (!writeRow(luma + row * pitch, lumaRow(height - 1), width)) return false;
    }
    for (std::size_t row = chromaRows; row < alignedHeight / 2 && chromaRows > 0; ++row) {
        if (!writeRow(chroma + row * pitch, chromaRow(chromaRows - 1), chromaBytes)) return false;
    }
    return true;
}

}

extern "C" {

std::uint64_t VdecCoreMaxAccessUnitSize_nid_no_patch() {
    return MaxAccessUnitSize;
}

std::int32_t VdecCoreAccessUnitLength_nid_no_patch(std::uint64_t auSize) {
    if (auSize == 0 || auSize > MaxAccessUnitSize) return -1;
    return static_cast<std::int32_t>(auSize);
}

std::uint32_t VdecCoreFrameBufferSlots_nid_no_patch(const void* decoder, void** slots, std::uint32_t capacity) {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    auto& target = *Find(state, decoder, "VdecCoreFrameBufferSlots")->second;
    std::lock_guard decoderLock(target.mutex);
    const auto& found = target.frameBufferSlots;
    const auto copied = std::min<std::size_t>(capacity, found.size());
    std::copy_n(found.begin(), copied, slots);
    return static_cast<std::uint32_t>(found.size());
}

int APS5_VABI sceVdecCoreQueryMemorySizeSvp() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVdecCoreAnalyzeStream() {
    return 0;
}

static bool CopyGuestIn(void* dst, const void* src, std::size_t size) {
    const int saved = errno;
    const bool ok = GuestCopyIn_nid_no_patch(dst, src, size);
    errno = saved;
    return ok;
}

static bool CopyGuestOut(void* dst, const void* src, std::size_t size) {
    const int saved = errno;
    const bool ok = GuestCopyOut_nid_no_patch(dst, src, size);
    errno = saved;
    return ok;
}

static bool GuestWritable(void* destination, std::size_t size) {
    const int saved = errno;
    bool ok = false;
    {
        const GuestArena::HostWrite write(destination, size);
        ok = write.Open() && GuestWritable_nid_no_patch(destination, size);
    }
    errno = saved;
    return ok;
}

int APS5_VABI sceVdecCoreCreateDecoder(const VdecCoreConfigInfo* config, const VdecCoreMemoryInfo*, void*, void** decoder) {
    if (config == nullptr || decoder == nullptr) return VdecCoreErrorInvalidArgument;
    VdecCoreConfigInfo localConfig{};
    if (!CopyGuestIn(&localConfig, config, sizeof(localConfig))) return VdecCoreErrorInvalidArgument;
    if (localConfig.decoderType > MaxDecoderType) return VdecCoreErrorInvalidArgument;
    if (localConfig.codecType > MaxCodecType) return VdecCoreErrorInvalidCodecType;
    Geometry geometry{};
    if (!TryFrameGeometry(localConfig, geometry)) return VdecCoreErrorInvalidArgument;
    auto created = std::make_shared<Decoder>();
    created->codecType = localConfig.codecType;
    created->geometry = geometry;
    OpenCodec(*created);
    created->decodedFrame = av_frame_alloc();
    created->worker = std::jthread(RunWorker, created.get());
    void* handle = created.get();
    {
        auto& state = State();
        std::lock_guard lock(state.mutex);
        state.live.emplace(handle, std::move(created));
    }
    if (!CopyGuestOut(decoder, &handle, sizeof(handle))) {
        std::shared_ptr<Decoder> removed;
        {
            auto& state = State();
            std::lock_guard lock(state.mutex);
            const auto found = state.live.find(handle);
            if (found != state.live.end()) {
                removed = std::move(found->second);
                state.live.erase(found);
            }
        }
        if (removed) removed->Stop();
        return VdecCoreErrorInvalidArgument;
    }
    return 0;
}

int APS5_VABI sceVdecCoreDeleteDecoder(void* decoder) {
    if (decoder == nullptr) return VdecCoreErrorInvalidArgument;
    std::shared_ptr<Decoder> removed;
    {
        auto& state = State();
        std::lock_guard lock(state.mutex);
        const auto found = Find(state, decoder, __func__);
        removed = std::move(found->second);
        state.live.erase(found);
    }
    if (removed) removed->Stop();
    return 0;
}

int APS5_VABI sceVdecCoreFinalizeComputeResource() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceVdecCoreFlushDecodeOutput(void* decoder, std::uint32_t* count, void*) {
    if (decoder == nullptr) return VdecCoreErrorInvalidArgument;
    const auto target = Lookup(decoder, __func__);
    const std::uint32_t frames = RunCommand(*target, Command::Type::Flush);
    if (count != nullptr && !CopyGuestOut(count, &frames, sizeof(frames))) return VdecCoreErrorInvalidArgument;
    return 0;
}

int APS5_VABI sceVdecCoreGetDecodeOutput(void* decoder, VdecCoreFrameBuffer* frameBuffer, std::uint32_t, VdecCoreOutputInfo* output, void*) {
    if (decoder == nullptr || output == nullptr) return VdecCoreErrorInvalidArgument;
    VdecCoreOutputInfo local{};
    if (!GuestWritable(output, sizeof(local)) || !CopyGuestIn(&local, output, sizeof(local))) return VdecCoreErrorInvalidArgument;
    VdecCoreFrameBuffer localFrameBuffer{};
    if (frameBuffer != nullptr && !CopyGuestIn(&localFrameBuffer, frameBuffer, sizeof(localFrameBuffer))) return VdecCoreErrorInvalidArgument;
    const auto target = Lookup(decoder, __func__);
    std::lock_guard outputLock(target->outputMutex);
    AVFrame* frame = nullptr;
    {
        std::lock_guard lock(target->mutex);
        if (target->frames.empty()) {
            local.frameWidth = target->geometry.width;
            local.framePitch = AlignUp(target->geometry.width, OutputPitchAlign);
            local.frameHeight = target->geometry.height;
            local.pictureCount = 0;
            local.frameBuffer = nullptr;
            local.frameFormat = 0;
            local.reserved0 = 0;
            local.pictures[0].frameBuffer = nullptr;
            local.pictures[1].frameBuffer = nullptr;
            local.lumaBuffer = nullptr;
            local.chromaBuffer = nullptr;
            if (!CopyGuestOut(output, &local, sizeof(local))) return VdecCoreErrorInvalidArgument;
            return VdecCoreErrorNoPicture;
        }
        frame = target->frames.front();
        target->frames.pop_front();
    }
    struct Release {
        AVFrame*& frame;
        ~Release() { av_frame_free(&frame); }
    } release{frame};
    if (!VideoFrameCrop::Apply(frame) || frame->width <= 0 || frame->height <= 0) return VdecCoreErrorFatal;
    PictureTimestamps timestamps{
        frame->pts == AV_NOPTS_VALUE ? VdecCorePtsInvalid : frame->pts,
        frame->pkt_dts == AV_NOPTS_VALUE ? VdecCorePtsInvalid : frame->pkt_dts,
    };
    if (frame->opaque_ref != nullptr && frame->opaque_ref->size == sizeof(timestamps)) {
        std::memcpy(&timestamps, frame->opaque_ref->data, sizeof(timestamps));
    }
    const auto pts = static_cast<std::uint64_t>(timestamps.pts);
    const auto dts = static_cast<std::uint64_t>(timestamps.dts);
    const auto userData = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(frame->opaque));
    if (frame->format != AV_PIX_FMT_NV12) {
        AVFrame* converted = ConvertNv12(*target, *frame);
        av_frame_free(&frame);
        frame = converted;
    }
    const auto width = static_cast<std::uint32_t>(frame->width);
    const auto height = static_cast<std::uint32_t>(frame->height);
    std::uint64_t alignedWidth64 = 0;
    std::uint64_t pitch64 = 0;
    std::uint64_t alignedHeight64 = 0;
    if (!AlignUp64(width, FrameWidthAlign, alignedWidth64) ||
        !AlignUp64(width, OutputPitchAlign, pitch64) ||
        !AlignUp64(height, FrameHeightAlign, alignedHeight64) ||
        alignedWidth64 > std::numeric_limits<std::uint32_t>::max() ||
        pitch64 > std::numeric_limits<std::uint32_t>::max() ||
        alignedHeight64 > std::numeric_limits<std::uint32_t>::max() ||
        (alignedHeight64 != 0 && pitch64 > std::numeric_limits<std::uint64_t>::max() / alignedHeight64)) {
        return VdecCoreErrorFatal;
    }
    const std::uint64_t pixels = pitch64 * alignedHeight64;
    if (pixels > std::numeric_limits<std::uint64_t>::max() / 3 || pixels * 3 / 2 > std::numeric_limits<std::uint32_t>::max()) {
        return VdecCoreErrorFatal;
    }
    const auto alignedWidth = static_cast<std::uint32_t>(alignedWidth64);
    const auto pitch = static_cast<std::uint32_t>(pitch64);
    const auto alignedHeight = static_cast<std::uint32_t>(alignedHeight64);
    const auto pictureSize = static_cast<std::uint32_t>(pixels * 3 / 2);
    const std::uint32_t sarWidth = frame->sample_aspect_ratio.num > 0 ? static_cast<std::uint32_t>(frame->sample_aspect_ratio.num) : 1;
    const std::uint32_t sarHeight = frame->sample_aspect_ratio.den > 0 ? static_cast<std::uint32_t>(frame->sample_aspect_ratio.den) : 1;
    std::uint8_t* destination = nullptr;
    std::uint64_t capacity = 0;
    bool guestDestination = false;
    {
        std::lock_guard lock(target->mutex);
        if (frameBuffer != nullptr && localFrameBuffer.frameBuffer != nullptr) {
            destination = static_cast<std::uint8_t*>(localFrameBuffer.frameBuffer);
            capacity = localFrameBuffer.frameBufferSize > 0 ? localFrameBuffer.frameBufferSize : target->geometry.frameBufferSize;
            guestDestination = true;
        } else if (!target->frameBufferSlots.empty()) {
            destination = static_cast<std::uint8_t*>(target->frameBufferSlots[target->currentSlot % target->frameBufferSlots.size()]);
            ++target->currentSlot;
            capacity = target->geometry.frameBufferSize;
            guestDestination = true;
        } else {
            const std::uint64_t requested = frameBuffer != nullptr && localFrameBuffer.frameBufferSize > 0 ? localFrameBuffer.frameBufferSize : target->geometry.frameBufferSize;
            capacity = std::max<std::uint64_t>(std::uint64_t{pictureSize} + sizeof(VdecCoreHwPictureInfo), requested);
            if (target->fallbackFrameBuffer.size() < capacity) target->fallbackFrameBuffer.resize(static_cast<std::size_t>(capacity));
            destination = target->fallbackFrameBuffer.data();
        }
    }
    if (pictureSize > capacity) throw std::runtime_error("VdecCore: a decoded picture is larger than its frame buffer");
    if (!CopyNv12(destination, *frame, guestDestination)) return VdecCoreErrorInvalidArgument;
    if (capacity - pictureSize >= sizeof(VdecCoreHwPictureInfo)) {
        VdecCoreHwPictureInfo hwInfo{};
        hwInfo.codecType = target->codecType == CodecHevc ? 1 : 0;
        hwInfo.userData = userData;
        hwInfo.pts = pts;
        hwInfo.dts = dts;
        hwInfo.valid = 1;
        hwInfo.width = alignedWidth;
        hwInfo.height = alignedHeight;
        hwInfo.cropLeft = 0;
        hwInfo.cropRight = pitch > width ? (pitch - width) / 2 : 0;
        hwInfo.cropTop = 0;
        hwInfo.cropBottom = alignedHeight > height ? (alignedHeight - height) / 2 : 0;
        hwInfo.sarWidth = sarWidth;
        hwInfo.sarHeight = sarHeight;
        hwInfo.flags = 0x01;
        if (hwInfo.cropRight > 0 || hwInfo.cropBottom > 0) hwInfo.flags |= 0x02;
        std::uint8_t* const infoAddress = destination + capacity - sizeof(VdecCoreHwPictureInfo);
        if (guestDestination) {
            if (!CopyGuestOut(infoAddress, &hwInfo, sizeof(hwInfo))) return VdecCoreErrorInvalidArgument;
        } else {
            std::memcpy(infoAddress, &hwInfo, sizeof(hwInfo));
        }
    }
    local.frameWidth = alignedWidth;
    local.framePitch = pitch;
    local.frameHeight = alignedHeight;
    local.pictureCount = 1;
    local.frameBuffer = destination;
    local.frameFormat = 0;
    local.reserved0 = 0;
    local.pictures[0].flags = target->codecType;
    local.pictures[0].reserved0 = 0;
    local.pictures[0].pts = pts;
    local.pictures[0].dts = dts;
    local.pictures[0].userData = userData;
    local.pictures[0].pictureInfo = nullptr;
    local.pictures[0].frameBuffer = destination;
    local.pictures[0].frameBufferSize = pictureSize;
    local.pictures[0].framePitch = pitch;
    local.pictures[0].reserved1 = 0;
    local.pictures[1].frameBuffer = nullptr;
    local.aspectRatio = 1;
    local.sarWidth = sarWidth;
    local.videoFormat = 5;
    local.colourPrimaries = 1;
    local.transferCharacteristics = 1;
    local.framePitchInBytes = pitch;
    local.lumaBuffer = destination;
    local.chromaBuffer = destination + static_cast<std::size_t>(pitch) * alignedHeight;
    local.videoFullRangeFlag = frame->color_range == AVCOL_RANGE_JPEG ? 1 : 0;
    local.colourDescriptionPresentFlag = 1;
    if (!CopyGuestOut(output, &local, sizeof(local))) return VdecCoreErrorInvalidArgument;
    return 0;
}

int APS5_VABI sceVdecCoreInitializeComputeResource() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceVdecCoreMapMemoryBlock(void* decoder, const VdecCoreMemoryBlock* blocks, std::uint32_t count) {
    if (decoder == nullptr) return VdecCoreErrorInvalidArgument;
    constexpr std::uint32_t MaxMappedBlocks = 4096;
    if (blocks != nullptr && count > MaxMappedBlocks) return VdecCoreErrorInvalidArgument;
    std::vector<VdecCoreMemoryBlock> localBlocks;
    if (blocks != nullptr && count > 0) {
        for (std::uint32_t i = 0; i < count; ++i) {
            VdecCoreMemoryBlock block{};
            if (!CopyGuestIn(&block, blocks + i, sizeof(block))) return VdecCoreErrorInvalidArgument;
            localBlocks.push_back(block);
        }
    }
    auto& state = State();
    std::lock_guard lock(state.mutex);
    auto& target = *Find(state, decoder, __func__)->second;
    if (localBlocks.empty()) return 0;
    std::lock_guard decoderLock(target.mutex);
    for (const VdecCoreMemoryBlock& block : localBlocks) {
        target.mappedBlocks.push_back(block);
        auto* base = static_cast<std::uint8_t*>(block.address);
        const std::uint32_t slotSize = target.geometry.frameBufferSize;
        if (base == nullptr || slotSize == 0 || block.size < slotSize) continue;
        const std::uint64_t slots = block.size / slotSize;
        for (std::uint64_t slot = 0; slot < slots; ++slot) target.frameBufferSlots.push_back(base + slot * slotSize);
    }
    return 0;
}

int APS5_VABI sceVdecCoreQueryComputeResourceInfo(VdecCoreComputeResourceInfo* info) {
    if (info == nullptr) return VdecCoreErrorInvalidArgument;
    VdecCoreComputeResourceInfo localInfo{};
    localInfo.memoryType = 0;
    localInfo.size = ComputeSize;
    localInfo.alignment = ComputeAlignment;
    localInfo.reserved = 0;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(info, &localInfo, sizeof(localInfo));
    errno = savedErrno;
    if (!copied) return VdecCoreErrorInvalidArgument;
    return 0;
}

int APS5_VABI sceVdecCoreQueryFrameBufferInfo(const VdecCoreConfigInfo* config, VdecCoreFrameBufferInfo* info) {
    if (info == nullptr || config == nullptr) return VdecCoreErrorInvalidArgument;
    VdecCoreConfigInfo localConfig{};
    const int savedErrno = errno;
    const bool readConfig = GuestCopyIn_nid_no_patch(&localConfig, config, sizeof(localConfig));
    errno = savedErrno;
    if (!readConfig) return VdecCoreErrorInvalidArgument;
    if (localConfig.codecType > MaxCodecType) return VdecCoreErrorInvalidCodecType;
    if (localConfig.maxDpbFrameCount < -1 || localConfig.maxDpbFrameCount > MaxDpbFrameCount) return VdecCoreErrorInvalidArgument;
    Geometry geometry{};
    if (!TryFrameGeometry(localConfig, geometry)) return VdecCoreErrorInvalidArgument;
    VdecCoreFrameBufferInfo localInfo{};
    localInfo.frameBufferSize = geometry.frameBufferSize;
    localInfo.frameBufferAlignment = FrameBufferAlignment;
    localInfo.minFrameBufferCount = geometry.dpb + 1;
    localInfo.horizontalAlignment = geometry.horizontalAlign;
    localInfo.frameWidth = geometry.width;
    localInfo.frameHeight = geometry.height;
    const bool copied = GuestCopyOut_nid_no_patch(info, &localInfo, sizeof(localInfo));
    errno = savedErrno;
    if (!copied) return VdecCoreErrorInvalidArgument;
    return 0;
}

int APS5_VABI sceVdecCoreQueryInstanceSize(const VdecCoreConfigInfo* config, std::uint64_t* instanceSize, std::uint64_t* computeSize, std::uint64_t* reservedSize) {
    if (config == nullptr) return VdecCoreErrorInvalidArgument;
    VdecCoreConfigInfo localConfig{};
    const int savedErrno = errno;
    const bool readConfig = GuestCopyIn_nid_no_patch(&localConfig, config, sizeof(localConfig));
    errno = savedErrno;
    if (!readConfig) return VdecCoreErrorInvalidArgument;
    if (localConfig.codecType > MaxCodecType) return VdecCoreErrorInvalidCodecType;
    if (instanceSize != nullptr) {
        const std::uint64_t value = InstanceSize;
        const bool copied = GuestCopyOut_nid_no_patch(instanceSize, &value, sizeof(value));
        errno = savedErrno;
        if (!copied) return VdecCoreErrorInvalidArgument;
    }
    if (computeSize != nullptr) {
        const std::uint64_t value = ComputeSize;
        const bool copied = GuestCopyOut_nid_no_patch(computeSize, &value, sizeof(value));
        errno = savedErrno;
        if (!copied) return VdecCoreErrorInvalidArgument;
    }
    if (reservedSize != nullptr) {
        const std::uint64_t value = 0;
        const bool copied = GuestCopyOut_nid_no_patch(reservedSize, &value, sizeof(value));
        errno = savedErrno;
        if (!copied) return VdecCoreErrorInvalidArgument;
    }
    return 0;
}

int APS5_VABI sceVdecCoreResetDecoder(void* decoder, void*) {
    if (decoder == nullptr) return VdecCoreErrorInvalidArgument;
    const auto target = Lookup(decoder, __func__);
    RunCommand(*target, Command::Type::Reset);
    return 0;
}

int APS5_VABI sceVdecCoreSetDecodeInput(void* decoder, const VdecCoreInputData* input, void*, std::uint32_t* status) {
    if (decoder == nullptr || input == nullptr) return VdecCoreErrorInvalidArgument;
    VdecCoreInputData localInput{};
    if (!CopyGuestIn(&localInput, input, sizeof(localInput))) return VdecCoreErrorInvalidArgument;
    const auto target = Lookup(decoder, __func__);
    if (status != nullptr) {
        const std::uint32_t ready[2]{1, 1};
        if (!CopyGuestOut(status, ready, sizeof(ready))) return VdecCoreErrorInvalidArgument;
    }
    const std::int32_t length = VdecCoreAccessUnitLength_nid_no_patch(localInput.auSize);
    if (localInput.auData == nullptr || length < 0) return VdecCoreErrorInvalidArgument;
    const std::int64_t pts = localInput.pts == VdecCorePtsInvalid ? AV_NOPTS_VALUE : localInput.pts;
    const std::int64_t dts = localInput.dts == VdecCorePtsInvalid ? AV_NOPTS_VALUE : localInput.dts;
    AVPacket* packet = av_packet_alloc();
    if (packet == nullptr) return VdecCoreErrorFatal;
    if (av_new_packet(packet, length) < 0) {
        av_packet_free(&packet);
        return VdecCoreErrorFatal;
    }
    if (length > 0 && !CopyGuestIn(packet->data, localInput.auData, static_cast<std::size_t>(length))) {
        av_packet_free(&packet);
        return VdecCoreErrorInvalidArgument;
    }
    const PictureTimestamps timestamps{localInput.pts, localInput.dts};
    packet->opaque_ref = av_buffer_alloc(sizeof(timestamps));
    if (packet->opaque_ref == nullptr) {
        av_packet_free(&packet);
        return VdecCoreErrorFatal;
    }
    std::memcpy(packet->opaque_ref->data, &timestamps, sizeof(timestamps));
    packet->pts = pts;
    packet->dts = dts;
    packet->opaque = reinterpret_cast<void*>(static_cast<std::uintptr_t>(localInput.userData));
    {
        std::lock_guard lock(target->mutex);
        if (target->stopping) {
            av_packet_free(&packet);
            return VdecCoreErrorInvalidArgument;
        }
        target->commands.push_back({Command::Type::Packet, packet, nullptr});
        target->busy = true;
    }
    target->inputReady.notify_one();
    return 0;
}

int APS5_VABI sceVdecCoreSetDecodeOutputSw() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceVdecCoreSyncDecode(void* decoder, std::uint32_t* count) {
    if (decoder == nullptr) return VdecCoreErrorInvalidArgument;
    const auto target = Lookup(decoder, __func__);
    std::unique_lock lock(target->mutex);
    target->outputReady.wait(lock, [&] { return target->stopping || !target->frames.empty() || (!target->busy && target->commands.empty()); });
    if (count != nullptr) {
        const auto frames = static_cast<std::uint32_t>(target->frames.size());
        if (!CopyGuestOut(count, &frames, sizeof(frames))) return VdecCoreErrorInvalidArgument;
    }
    return 0;
}

int APS5_VABI sceVdecCoreSyncDecodeOutputSw() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceVdecCoreSyncDecodeWptr(void* decoder, std::uint32_t* count, void*, void*) {
    return sceVdecCoreSyncDecode(decoder, count);
}

int APS5_VABI sceVdecCoreTrySyncDecode(void* decoder, std::uint32_t* count) {
    if (decoder == nullptr) return VdecCoreErrorInvalidArgument;
    const auto target = Lookup(decoder, __func__);
    std::lock_guard lock(target->mutex);
    if (!target->frames.empty()) {
        if (count != nullptr) {
            const auto frames = static_cast<std::uint32_t>(target->frames.size());
            if (!CopyGuestOut(count, &frames, sizeof(frames))) return VdecCoreErrorInvalidArgument;
        }
        return 0;
    }
    if (count != nullptr) {
        constexpr std::uint32_t zero = 0;
        if (!CopyGuestOut(count, &zero, sizeof(zero))) return VdecCoreErrorInvalidArgument;
    }
    if (target->busy || !target->commands.empty()) return VdecCoreErrorDecodeRunning;
    return 0;
}

int APS5_VABI sceVdecCoreTrySyncDecodeOutputSw() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceVdecCoreTrySyncDecodeWptr(void* decoder, std::uint32_t* count, void*, void*) {
    return sceVdecCoreTrySyncDecode(decoder, count);
}

}
