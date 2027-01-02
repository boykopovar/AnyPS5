// SPDX-FileCopyrightText: Copyright 2024-2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "prx/libSceAvPlayer/include/AvPlayer.hpp"
#include "prx/libc/include/HostThread.hpp"
#include "prx/libSceAvPlayer/include/HttpStream.hpp"
#include "prx/libSceAvPlayer/include/FileReplacementStream.hpp"
#include "prx/libSceVideodec2/AvcMetadata.hpp"
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/FilesystemError.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavformat/avio.h>
#include <libavutil/common.h>
#include <libavutil/mathematics.h>
#include <libavutil/mem.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

namespace AvPlayer {

namespace {

std::atomic<void (*)(std::uint64_t, std::uint64_t)> bufferWaitObserver = nullptr;

constexpr std::uint32_t Ps5VideoPitchAlignment = 256;
constexpr std::uint32_t Ps4VideoPitchAlignment = 64;
constexpr std::uint32_t VideoBufferPitchAlignment = std::max(Ps5VideoPitchAlignment, Ps4VideoPitchAlignment);
constexpr std::uint32_t VideoHeightAlignment = 16;
constexpr std::uint32_t VideoBufferAlignment = 0x100;
constexpr std::uint32_t AudioBufferAlignment = 0x10;
constexpr std::uint32_t AudioChunkSamples = 1024;
constexpr std::uint32_t AudioMaxChannels = 8;
constexpr std::uint32_t VideoDecodeAheadFrames = 4;
constexpr std::uint32_t UnsyncedVideoDecodeAheadFrames = 12;
constexpr std::uint32_t VideoHeldFrames = 4;
constexpr std::uint64_t LoopVideoTailToleranceMs = 100;
constexpr std::size_t VideoPacketLimit = 30;
constexpr std::size_t AudioPacketLimit = 8;
constexpr std::size_t AudioOnlyPacketLimit = 30;

std::uint64_t AlignUp64(std::uint64_t value, std::uint64_t alignment) {
    return (value + alignment - 1) / alignment * alignment;
}

std::uint32_t AlignUp(std::uint32_t value, std::uint32_t alignment) {
    return static_cast<std::uint32_t>(AlignUp64(value, alignment));
}

std::uint64_t ToMillis(std::int64_t timestamp, AVRational timeBase) {
    if (timestamp == AV_NOPTS_VALUE || timestamp <= 0 || timeBase.num <= 0 || timeBase.den <= 0) return 0;
    const auto millis = av_rescale_q(timestamp, timeBase, AVRational{1, 1000});
    return millis > 0 ? static_cast<std::uint64_t>(millis) : 0;
}

std::uint64_t StreamDuration(const AVFormatContext& format, const AVStream& stream) {
    const auto duration = ToMillis(stream.duration, stream.time_base);
    return duration != 0 ? duration : ToMillis(format.duration, AVRational{1, AV_TIME_BASE});
}

std::int64_t SourceStart(const AVFormatContext& format) {
    return format.start_time == AV_NOPTS_VALUE ? 0 : format.start_time;
}

std::int64_t FramePts(const AVFrame& frame) {
    auto timestamp = frame.best_effort_timestamp;
    if (timestamp == AV_NOPTS_VALUE) timestamp = frame.pts;
    if (timestamp == AV_NOPTS_VALUE) timestamp = frame.pkt_dts;
    return timestamp;
}

std::int64_t FrameMicros(const AVFormatContext& format, std::int64_t timestamp, AVRational timeBase) {
    if (timestamp == AV_NOPTS_VALUE || timeBase.num <= 0 || timeBase.den <= 0) return 0;
    const auto micros = av_rescale_q(timestamp, timeBase, AVRational{1, AV_TIME_BASE});
    return av_sat_sub64(micros, SourceStart(format));
}

int FirstAudioSample(const AVFrame& frame, AVRational timeBase, std::int64_t pts, std::int64_t origin, std::uint64_t targetMs) {
    if (targetMs == 0) return 0;
    using Wide = __int128;
    Wide elapsed = static_cast<Wide>(targetMs) * 1000;
    if (pts != AV_NOPTS_VALUE && timeBase.num > 0 && timeBase.den > 0) {
        elapsed = (elapsed + origin) * timeBase.den - static_cast<Wide>(pts) * timeBase.num * AV_TIME_BASE;
    } else {
        timeBase.den = 1;
    }
    if (elapsed <= 0) return 0;
    const Wide unitsPerSecond = static_cast<Wide>(AV_TIME_BASE) * timeBase.den;
    if (elapsed > frame.nb_samples * unitsPerSecond / frame.sample_rate) return frame.nb_samples;
    return static_cast<int>((elapsed * frame.sample_rate + unitsPerSecond - 1) / unitsPerSecond);
}

bool IsStreamSupported(const AVStream& stream) {
    const auto codec = stream.codecpar->codec_id;
    return codec == AV_CODEC_ID_H264 || codec == AV_CODEC_ID_HEVC || codec == AV_CODEC_ID_AAC || codec == AV_CODEC_ID_VP9 || codec == AV_CODEC_ID_OPUS;
}

bool HasAspect(AVRational sampleAspect) {
    return sampleAspect.num > 0 && sampleAspect.den > 0;
}

float SampleAspect(AVRational sampleAspect) {
    return HasAspect(sampleAspect) ? static_cast<float>(av_q2d(sampleAspect)) : 0.0f;
}

std::optional<float> AvcStreamSampleAspect(const AVCodecParameters& parameters, bool ps4Process) {
    if (ps4Process || parameters.codec_id != AV_CODEC_ID_H264 || !parameters.extradata || parameters.extradata_size <= 0) return std::nullopt;
    const std::span<const std::uint8_t> config(parameters.extradata, static_cast<std::size_t>(parameters.extradata_size));
    const auto aspect = Videodec2Avc::ReadConfigurationAspect_nid_no_patch(config);
    if (!aspect) return std::nullopt;
    const auto [width, height] = *aspect;
    if (height == 0) return 0.0f;
    const auto millionths = std::uint64_t{width} * 1'000'000 / height;
    return static_cast<float>(static_cast<double>(millionths) / 1'000'000.0);
}

class Clock {
public:
    double Now() const {
        if (overrideTime >= 0.0) return overrideTime;
        if (!running || paused) return base;
        const std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - wall;
        return std::max(0.0, base + elapsed.count() * speed / NormalSpeed);
    }

    void SetOverrideForTest(double milliseconds) {
        overrideTime = milliseconds;
    }

    bool Running() const { return running && !paused; }

    void Rebase(double milliseconds) {
        base = milliseconds;
        wall = std::chrono::steady_clock::now();
        running = true;
        if (overrideTime >= 0.0) overrideTime = milliseconds;
    }

    void Reset(double milliseconds) {
        base = milliseconds;
        running = false;
        paused = false;
    }

    void Pause() {
        base = Now();
        paused = true;
    }

    void Resume() {
        wall = std::chrono::steady_clock::now();
        paused = false;
    }

    void SetSpeed(std::int32_t percent) {
        base = Now();
        wall = std::chrono::steady_clock::now();
        speed = percent;
    }

private:
    double base = 0.0;
    std::chrono::steady_clock::time_point wall{};
    std::int32_t speed = NormalSpeed;
    bool running = false;
    bool paused = false;
    double overrideTime = -1.0;
};

enum class PacketKind { Data, Flush, Drain, End, Reopen };

struct PacketItem {
    PacketKind kind = PacketKind::Data;
    AVPacket* packet = nullptr;
    std::uint64_t epoch = 0;
    std::uint64_t skipBefore = 0;
    int stream = -1;
};

struct Frame {
    std::uint8_t* buffer = nullptr;
    AvPlayerFrameInfoEx info{};
    std::uint64_t epoch = 0;
    bool seamless = false;
    std::uint64_t skipBefore = 0;
};

struct Decoder {
    std::atomic<int> stream = -1;
    int activeStream = -1;
    int switchTo = -1;
    bool video = false;
    AVCodecContext* context = nullptr;
    std::deque<PacketItem> packets;
    std::uint64_t queuedBytes = 0;
    std::deque<Frame> frames;
    std::deque<std::uint8_t*> free;
    std::vector<std::uint8_t*> allocated;
    std::optional<Frame> current;
    std::deque<std::uint8_t*> handedOut;
    std::size_t retained = 0;
    std::uint32_t bufferSize = 0;
    float streamAspect = 0.0f;
    std::uint64_t epoch = 0;
    std::uint64_t skipBefore = 0;
    bool seamless = false;
    bool ended = false;
    std::thread thread;
};

std::int32_t APS5_VABI ReadArchive(void* object, std::uint8_t* buffer, std::uint64_t offset, std::uint32_t length) {
    const auto& node = *static_cast<const AppArchiveNode*>(object);
    try {
        return static_cast<std::int32_t>(AppArchiveRead_nid_no_patch(node.Handle, offset, buffer, length));
    } catch (const std::exception& error) {
        APS5_LOG_ERR("Could not read archived media: %s", error.what());
        return -1;
    }
}

class FfmpegSource final : public ISource {
public:
    FfmpegSource(const SourceSettings& sourceSettings, ISourceEvents& sourceEvents) : settings(sourceSettings), events(sourceEvents) {
        video.video = true;
    }

    ~FfmpegSource() override {
        Stop();
        avformat_close_input(&format);
        replacement.reset();
    }

    FfmpegSource(const FfmpegSource&) = delete;
    FfmpegSource& operator=(const FfmpegSource&) = delete;

    bool Open(const std::string& path) {
        format = avformat_alloc_context();
        if (!format) return false;
        std::string url;
        if (settings.file.open) {
            replacement = std::make_unique<FileReplacementStream>(settings.file);
            if (!replacement->Open(path)) {
                avformat_free_context(format);
                format = nullptr;
                return false;
            }
        } else if (path.find("://") != std::string::npos) {
            std::string scheme = path.substr(0, path.find(':'));
            for (char& byte : scheme) if (byte >= 'A' && byte <= 'Z') byte += 'a' - 'A';
            if (scheme != "http" && scheme != "https") NotImplemented_nid_no_patch("AvPlayer source URI scheme");
            remote = std::make_unique<HttpStream>();
            if (!remote->Open(path)) return false;
            format->pb = remote->Context();
            format->flags |= AVFMT_FLAG_CUSTOM_IO;
        } else {
            std::filesystem::path hostPath;
            if (ResolvePathError_nid_no_patch(path.c_str(), hostPath, false, true) != 0) return false;
            if (AppArchiveOnly_nid_no_patch(hostPath)) {
                if (!AppArchiveLookup_nid_no_patch(hostPath, &archive) || archive.Directory) return false;
                const AvPlayerFileReplacement reader{&archive, nullptr, nullptr, ReadArchive, nullptr};
                replacement = std::make_unique<FileReplacementStream>(reader);
                if (!replacement->OpenWithSize(archive.Size)) return false;
            } else {
                const auto resolved = hostPath.u8string();
                url = "file:" + std::string(resolved.begin(), resolved.end());
            }
        }
        if (replacement) {
            format->pb = replacement->Context();
            format->flags |= AVFMT_FLAG_CUSTOM_IO;
        }
        const int error = avformat_open_input(&format, replacement || remote ? nullptr : url.c_str(), nullptr, nullptr);
        if (remote) remote->Rethrow();
        if (error < 0) {
            char reason[AV_ERROR_MAX_STRING_SIZE]{};
            av_strerror(error, reason, sizeof(reason));
            APS5_LOG_ERR("Could not open %s: %s", path.c_str(), reason);
            return false;
        }
        const int streamResult = avformat_find_stream_info(format, nullptr);
        if (remote) remote->Rethrow();
        if (streamResult < 0) return true;
        for (unsigned index = 0; index < format->nb_streams; ++index) {
            const auto* stream = format->streams[index];
            if (!IsStreamSupported(*stream)) continue;
            const auto avcAspect = AvcStreamSampleAspect(*stream->codecpar, settings.ps4Process);
            const auto basic = createStreamInfo(*stream, avcAspect);
            streams.push_back({static_cast<int>(index), basic, createStreamInfoEx(*stream, basic), avcAspect.has_value()});
        }
        for (const auto& stream : streams) duration = std::max(duration, stream.info.duration);
        return true;
    }

    std::uint32_t StreamCount() const override { return static_cast<std::uint32_t>(streams.size()); }

    bool GetStreamInfo(std::uint32_t index, AvPlayerStreamInfo& info) const override {
        if (index >= streams.size()) return false;
        info = streams[index].info;
        return true;
    }

    bool GetStreamInfoEx(std::uint32_t index, AvPlayerStreamInfoEx& info) const override {
        if (index >= streams.size()) return false;
        info = streams[index].infoEx;
        return true;
    }

    bool EnableStream(std::uint32_t index) override {
        if (index >= streams.size() || started) return false;
        const auto type = streams[index].info.type;
        if (type == StreamTypeVideo) video.stream = streams[index].stream;
        if (type == StreamTypeAudio) audio.stream = streams[index].stream;
        return true;
    }

    bool DisableStream(std::uint32_t index) override {
        if (index >= streams.size() || started) return false;
        const auto stream = streams[index].stream;
        if (video.stream == stream) video.stream = -1;
        if (audio.stream == stream) audio.stream = -1;
        return true;
    }

    bool ChangeStream(std::uint32_t from, std::uint32_t to) override {
        if (from >= streams.size() || to >= streams.size()) return false;
        const auto& current = streams[from];
        const auto& next = streams[to];
        if (current.info.type != next.info.type) return false;
        auto& decoder = current.info.type == StreamTypeVideo ? video : audio;
        const auto* parameters = format->streams[next.stream]->codecpar;
        {
            std::lock_guard lock(mutex);
            const int active = decoder.switchTo >= 0 ? decoder.switchTo : decoder.stream.load();
            if (active != current.stream) return false;
            if (current.stream == next.stream) return true;
            if (!started) {
                decoder.stream = next.stream;
                return true;
            }
            if (decoder.video && (AlignUp(static_cast<std::uint32_t>(parameters->width), VideoBufferPitchAlignment) > bufferPitch || AlignUp(static_cast<std::uint32_t>(parameters->height), VideoHeightAlignment) > bufferHeight)) return false;
            if (!decoder.video && (parameters->ch_layout.nb_channels <= 0 || parameters->ch_layout.nb_channels > static_cast<int>(AudioMaxChannels))) return false;
            decoder.switchTo = next.stream;
            if (!reposition) reposition = Reposition{clockMillis(), false};
        }
        condition.NotifyAll();
        return true;
    }

    bool StartAccepted(std::uint64_t startTime) const override {
        return (duration == 0 || startTime <= duration) && (video.stream >= 0 || audio.stream >= 0);
    }

    int Start(std::uint64_t startTime) override {
        if (!StartAccepted(startTime)) return SCE_AVPLAYER_ERROR_OPERATION_FAILED;
        if (remote) remote->Start();
        for (auto* decoder : {&video, &audio}) {
            if (decoder->stream < 0) continue;
            const int result = openDecoder(*decoder);
            if (result != SCE_OK) {
                releaseDecoders();
                return result;
            }
        }
        addOptionalVideoBuffers();
        const auto start = startTime != 0 ? startTime : startOffset;
        startOffset = 0;
        seek(start);
        {
            std::lock_guard lock(mutex);
            stopping = false;
            reposition.reset();
            demuxState = DemuxState::Reading;
            looping = requestedLooping;
            demuxEpoch = 1;
            minEpoch = 1;
            clockEpoch = 0;
            deferredLoopError = false;
            loopEpochs.clear();
            loopWarning.reset();
            audioDriving = false;
            audioTaken = false;
            audioSkipped = false;
            presented = false;
            lastPresented = 0;
            audioHasTimestamp = false;
            lastAudioTimestamp = 0.0;
            earlyAudioEpoch.reset();
            reconciledAudioClock = false;
            presentationClock.Reset(static_cast<double>(start));
            for (auto* decoder : {&video, &audio}) {
                decoder->switchTo = -1;
                decoder->epoch = 1;
                decoder->skipBefore = start;
                decoder->seamless = false;
                decoder->ended = decoder->stream < 0;
            }
        }
        started = true;
        for (auto* decoder : {&video, &audio}) {
            if (decoder->stream >= 0) decoder->thread = Libc::StartHostThread([this, decoder] { decodeLoop(*decoder); });
        }
        demuxer = Libc::StartHostThread([this] { demuxLoop(); });
        return SCE_OK;
    }

    void Stop() override {
        if (!started) return;
        {
            std::lock_guard lock(mutex);
            stopping = true;
        }
        condition.NotifyAll();
        if (remote) remote->Stop();
        demuxer.join();
        for (auto* decoder : {&video, &audio}) {
            if (decoder->thread.joinable()) decoder->thread.join();
        }
        if (format->pb) format->pb->error = 0;
        releaseDecoders();
        for (auto* decoder : {&video, &audio}) {
            if (decoder->switchTo >= 0) decoder->stream = decoder->switchTo;
            decoder->switchTo = -1;
        }
        started = false;
        paused = false;
    }

    void Pause() override {
        std::lock_guard lock(mutex);
        paused = true;
        presentationClock.Pause();
    }

    void Resume() override {
        {
            std::lock_guard lock(mutex);
            paused = false;
            presentationClock.Resume();
        }
        condition.NotifyAll();
    }

    void Jump(std::uint64_t milliseconds) override {
        {
            std::lock_guard lock(mutex);
            if (!started) {
                startOffset = milliseconds;
                return;
            }
            reposition = Reposition{milliseconds, true};
        }
        condition.NotifyAll();
    }

    void SetLooping(bool enabled) override {
        {
            std::lock_guard lock(mutex);
            requestedLooping = enabled;
            if (enabled && (reposition || finishedLocked())) return;
            looping = enabled;
            if (enabled && demuxState == DemuxState::End) demuxState = DemuxState::Loop;
            if (enabled && started && deferredLoopError) {
                deferredLoopError = false;
                events.OnError();
            }
        }
        condition.NotifyAll();
    }

    void SetSpeed(std::int32_t percent) override {
        {
            std::lock_guard lock(mutex);
            const bool forwardAgain = speed < 0 && percent > 0;
            speed = percent;
            presentationClock.SetSpeed(percent);
            if (percent != NormalSpeed) audioDriving = false;
            if (forwardAgain && started && !reposition) reposition = Reposition{clockMillis(), false};
        }
        condition.NotifyAll();
    }

    void SetSyncMode(std::uint32_t mode) override {
        {
            std::lock_guard lock(mutex);
            syncMode = mode;
        }
        condition.NotifyAll();
    }

    void SetDemuxVideoBufferSize(std::uint32_t bytes) override {
        {
            std::lock_guard lock(mutex);
            demuxVideoBytes = bytes;
        }
        condition.NotifyAll();
    }

    void SetClockTimeForTest(double milliseconds) override {
        std::lock_guard lock(mutex);
        presentationClock.SetOverrideForTest(milliseconds);
    }

    void SetHoldAudioEofForTest(bool hold) override {
        std::lock_guard lock(mutex);
        holdAudioEof = hold;
        condition.NotifyAll();
    }

    bool AudioEofHeldForTest() override {
        std::lock_guard lock(mutex);
        return audioEofHeld;
    }

    bool AudioEndedForTest() override {
        std::lock_guard lock(mutex);
        return audio.stream >= 0 && audio.ended;
    }

    bool HasDeferredLoopErrorForTest() override {
        std::lock_guard lock(mutex);
        return deferredLoopError;
    }

    int QueuedAudioForTest() override {
        std::lock_guard lock(mutex);
        return static_cast<int>(audio.frames.size());
    }

    bool NextQueuedAudioTimestampForTest(std::uint64_t& timestamp) override {
        std::lock_guard lock(mutex);
        if (audio.frames.empty()) return false;
        timestamp = audio.frames.front().info.timestamp;
        return true;
    }

    bool GetVideoData(AvPlayerFrameInfoEx& info) override {
        bool taken = false;
        {
            std::lock_guard lock(mutex);
            taken = takeVideo(info);
        }
        condition.NotifyAll();
        return taken;
    }

    bool GetAudioData(AvPlayerFrameInfo& info) override {
        AvPlayerFrameInfoEx extended{};
        bool taken = false;
        {
            std::lock_guard lock(mutex);
            taken = takeAudio(extended);
        }
        condition.NotifyAll();
        if (!taken) return false;
        info = {};
        info.p_data = static_cast<std::uint8_t*>(extended.p_data);
        info.timestamp = extended.timestamp;
        info.details.audio.channel_count = extended.details.audio.channel_count;
        info.details.audio.sample_rate = extended.details.audio.sample_rate;
        info.details.audio.size = extended.details.audio.size;
        std::memcpy(info.details.audio.language_code, extended.details.audio.language_code, sizeof(info.details.audio.language_code));
        return true;
    }

    std::uint64_t CurrentTime() override {
        std::lock_guard lock(mutex);
        reconcileExhaustedAudioClock();
        return clockMillis();
    }

    bool Finished() override {
        std::lock_guard lock(mutex);
        return finishedLocked();
    }

private:
    enum class DemuxState { Reading, Loop, End, Error };

    bool demuxEnded() const {
        return demuxState == DemuxState::End || demuxState == DemuxState::Error;
    }

    bool cancelledLoop(std::uint64_t epoch) const {
        return !looping && !loopEpochs.empty() && epoch >= loopEpochs.front() && (!loopWarning || epoch > loopWarning->first);
    }

    bool drained(const Decoder& decoder) const {
        return cancelledLoop(decoder.epoch) || (demuxEnded() && decoder.ended && decoder.packets.empty());
    }

    bool pendingLocked(const Decoder& decoder, std::uint64_t firstEpoch) const {
        if (!drained(decoder)) return true;
        for (const auto& frame : decoder.frames) {
            if (frame.epoch >= firstEpoch && !cancelledLoop(frame.epoch)) return true;
        }
        return false;
    }

    bool finishedLocked() const {
        if (!started || reposition || demuxBusy) return false;
        const bool atEnd = demuxState == DemuxState::End || (demuxState == DemuxState::Reading && cancelledLoop(demuxEpoch));
        for (const auto* decoder : {&video, &audio}) {
            if (decoder->stream < 0) continue;
            if (decoder == &audio && !audioHasTimestamp && video.stream >= 0 && atEnd &&
                !looping && followsClockLocked() && duration != 0 && clockMillis() >= duration) continue;
            if (pendingLocked(*decoder, minEpoch)) return false;
        }
        return true;
    }

    struct StreamEntry {
        int stream;
        AvPlayerStreamInfo info;
        AvPlayerStreamInfoEx infoEx;
        bool useAvcSpsAspect;
    };

    struct Reposition {
        std::uint64_t target;
        bool announce;
        bool operator==(const Reposition&) const = default;
    };

    std::uint64_t clockMillis() const {
        if (!started) return 0;
        const auto now = presentationClock.Now();
        constexpr auto latest = std::numeric_limits<std::uint64_t>::max();
        const auto milliseconds = now < static_cast<double>(latest) ? static_cast<std::uint64_t>(now) : latest;
        return duration != 0 ? std::min(milliseconds, duration) : milliseconds;
    }

    bool followsClockLocked() const {
        return started && !paused && presented && speed == NormalSpeed && syncMode == SyncModeDefault && presentationClock.Running();
    }

    bool lateForClockLocked(const Decoder& decoder, std::uint64_t timestamp, std::uint64_t epoch) const {
        if (!followsClockLocked() || epoch != clockEpoch || decoder.frames.empty() || decoder.frames.back().epoch != epoch) return false;
        return static_cast<double>(timestamp + frameDuration()) < presentationClock.Now();
    }

    void recycleLateLocked(Decoder& decoder) {
        if (!followsClockLocked()) return;
        const auto now = presentationClock.Now();
        auto& frames = decoder.frames;
        while (frames.size() > 1 && frames.front().epoch == clockEpoch && frames[1].epoch == clockEpoch && static_cast<double>(frames[1].info.timestamp) <= now) recycleFront(decoder);
    }

    bool audioExhausted() const {
        return audioHasTimestamp && !reposition && drained(audio) && (audio.frames.empty() || cancelledLoop(audio.frames.front().epoch));
    }

    bool audioClockReconciled() const {
        return reconciledAudioClock && reconciledAudioEpoch == clockEpoch;
    }

    void markAudioClockReconciled() {
        reconciledAudioClock = true;
        reconciledAudioEpoch = clockEpoch;
    }

    bool videoPending() const {
        const auto first = syncMode == SyncModeDefault ? std::max(minEpoch, clockEpoch) : minEpoch;
        return video.stream >= 0 && pendingLocked(video, first);
    }

    void reconcileExhaustedAudioClock() {
        if (!audioDriving || !audioExhausted() || audioClockReconciled()) return;
        const bool cancelled = cancelledLoop(audio.epoch);
        const bool early = earlyAudioEpoch == clockEpoch && (demuxState == DemuxState::End || cancelled);
        const bool ahead = presentationClock.Now() < lastAudioTimestamp;
        if (early && ahead && videoPending()) return;
        if (ahead || (!early && (!cancelled || video.stream < 0))) presentationClock.Rebase(lastAudioTimestamp);
        markAudioClockReconciled();
    }

    bool staleLocked(const Decoder& decoder, std::uint64_t epoch) const {
        return epoch < minEpoch || (!decoder.video && !audioTaken && epoch < clockEpoch);
    }

    void skipUnheardAudioLocked() {
        if (audio.stream < 0 || audioTaken) return;
        audioSkipped = true;
        while (!audio.frames.empty() && staleLocked(audio, audio.frames.front().epoch)) recycleFront(audio);
        std::erase_if(audio.packets, [&](PacketItem& item) {
            if ((item.kind != PacketKind::Data && item.kind != PacketKind::Drain) || !staleLocked(audio, item.epoch)) return false;
            if (item.packet) audio.queuedBytes -= static_cast<std::uint64_t>(item.packet->size);
            av_packet_free(&item.packet);
            return true;
        });
    }

    void waitBeforeAudioEof() {
        std::unique_lock lock(mutex);
        if (!holdAudioEof || stopping) return;
        audioEofHeld = true;
        condition.NotifyAll();
        condition.Wait(lock, [&] { return stopping || !holdAudioEof; });
        audioEofHeld = false;
    }

    bool takeVideo(AvPlayerFrameInfoEx& info) {
        if (!started || video.stream < 0 || speed < 0 || (reposition && reposition->announce)) return false;
        if (!paused && speed != NormalSpeed) dropLateAudio();
        auto& frames = video.frames;
        const bool synced = syncMode == SyncModeDefault;
        const auto stale = synced ? std::max(minEpoch, clockEpoch) : minEpoch;
        while (!frames.empty() && frames.front().epoch < stale) recycleFront(video);
        if (frames.empty() || cancelledLoop(frames.front().epoch)) return false;
        const auto& front = frames.front();
        if (paused && video.current && video.current->epoch >= minEpoch) return false;
        const bool firstPicture = front.epoch > clockEpoch;
        if (firstPicture) {
            if (synced && audioDriving && speed == NormalSpeed) return false;
            if (synced && front.seamless && presented && presentationClock.Now() < static_cast<double>(lastPresented + frameDuration())) return false;
            if (holdForLoopWarning(front.epoch)) return false;
            const auto timestamp = static_cast<double>(std::max(front.info.timestamp, front.skipBefore));
            const bool pausedPreview = paused && front.epoch == minEpoch;
            presentationClock.Rebase(pausedPreview ? std::max(presentationClock.Now(), timestamp) : timestamp);
            const bool nextPass = clockEpoch >= minEpoch;
            clockEpoch = front.epoch;
            if (nextPass) skipUnheardAudioLocked();
        }
        if (synced || audioDriving) {
            const auto now = presentationClock.Now();
            const double syncTolerance = static_cast<double>(frameDuration()) * 0.75;
            if (synced && static_cast<double>(front.info.timestamp) > now + syncTolerance) return false;
            const bool atSeekTarget = firstPicture && front.info.timestamp < front.skipBefore && std::floor(now) == static_cast<double>(front.skipBefore);
            while (!atSeekTarget && frames.size() > 1 && frames[1].epoch == frames.front().epoch && static_cast<double>(frames[1].info.timestamp) <= now) recycleFront(video);
        }
        present(video, info);
        presented = true;
        lastPresented = info.timestamp;
        return true;
    }

    bool loopsBeforeVideoEnds(const Frame& next) const {
        if (!next.seamless || next.epoch <= clockEpoch || clockEpoch < minEpoch || video.stream < 0 || !followsClockLocked()) return false;
        const auto endsLater = [&](std::uint64_t end) { return presentationClock.Now() + static_cast<double>(LoopVideoTailToleranceMs) < static_cast<double>(end); };
        const auto& frames = video.frames;
        const bool decoderAdvances = !video.free.empty() || (frames.size() > 1 && frames[0].epoch == clockEpoch && frames[1].epoch == clockEpoch);
        if (video.epoch < next.epoch && decoderAdvances) {
            const auto entry = std::ranges::find(streams, video.stream.load(), &StreamEntry::stream);
            return entry == streams.end() || entry->info.duration == 0 || endsLater(entry->info.duration);
        }
        const auto queued = std::find_if(frames.rbegin(), frames.rend(), [&](const Frame& frame) { return frame.epoch == clockEpoch; });
        const Frame* last = queued != frames.rend() ? &*queued : video.current ? &*video.current : nullptr;
        return last && last->epoch == clockEpoch && endsLater(last->info.timestamp + frameDuration());
    }

    bool takeAudio(AvPlayerFrameInfoEx& info) {
        if (!started || paused || audio.stream < 0 || (reposition && reposition->announce)) return false;
        if (speed != NormalSpeed) {
            if (speed > 0 && video.stream < 0 && !looping) dropLateAudio();
            return false;
        }
        auto& frames = audio.frames;
        while (!frames.empty() && staleLocked(audio, frames.front().epoch)) recycleFront(audio);
        if (audioSkipped) {
            const auto now = presentationClock.Now();
            while (!frames.empty() && frames.front().epoch == clockEpoch && static_cast<double>(frames.front().info.timestamp) <= now) recycleFront(audio);
        }
        if (frames.empty() || cancelledLoop(frames.front().epoch)) {
            reconcileExhaustedAudioClock();
            return false;
        }
        if (loopsBeforeVideoEnds(frames.front())) return false;
        if (holdForLoopWarning(frames.front().epoch)) return false;
        const auto epoch = frames.front().epoch;
        const bool unsynced = syncMode != SyncModeDefault;
        present(audio, info);
        const auto currentClock = presentationClock.Now();
        const auto timestamp = static_cast<double>(info.timestamp);
        lastAudioTimestamp = timestamp;
        audioHasTimestamp = true;
        const bool drifted = currentClock > timestamp + 50.0 || (!unsynced && timestamp > currentClock + 50.0);
        const bool exhausted = audioExhausted() && !audioClockReconciled();
        const bool early = unsynced && audioDriving && epoch == clockEpoch && timestamp > currentClock && videoPending();
        earlyAudioEpoch = early ? std::optional{epoch} : std::nullopt;
        const bool shouldRebase = !audioDriving || epoch > clockEpoch || drifted || (exhausted && !early);
        audioDriving = true;
        audioTaken = true;
        audioSkipped = false;
        clockEpoch = std::max(clockEpoch, epoch);
        if (shouldRebase) {
            presentationClock.Rebase(timestamp);
            if (exhausted) markAudioClockReconciled();
        } else if (exhausted) {
            reconcileExhaustedAudioClock();
        }
        return true;
    }

    std::uint32_t videoPitch(std::uint32_t width) const {
        return AlignUp(width, settings.ps4Process ? Ps4VideoPitchAlignment : Ps5VideoPitchAlignment);
    }

    AvPlayerStreamInfo createStreamInfo(const AVStream& stream, std::optional<float> avcAspect) const {
        AvPlayerStreamInfo info{};
        const auto* parameters = stream.codecpar;
        info.type = parameters->codec_type == AVMEDIA_TYPE_VIDEO ? StreamTypeVideo : StreamTypeAudio;
        info.duration = StreamDuration(*format, stream);
        char language[4]{};
        if (const auto* entry = av_dict_get(stream.metadata, "language", nullptr, 0)) std::strncpy(language, entry->value, 3);
        if (info.type == StreamTypeVideo) {
            info.details.video.width = AlignUp(static_cast<std::uint32_t>(parameters->width), VideoHeightAlignment);
            info.details.video.height = AlignUp(static_cast<std::uint32_t>(parameters->height), VideoHeightAlignment);
            info.details.video.aspect_ratio = avcAspect.value_or(SampleAspect(parameters->sample_aspect_ratio));
            std::memcpy(info.details.video.language_code, language, sizeof(language));
        } else {
            info.details.audio.channel_count = static_cast<std::uint16_t>(parameters->ch_layout.nb_channels);
            info.details.audio.sample_rate = static_cast<std::uint32_t>(parameters->sample_rate);
            info.details.audio.size = 0;
            std::memcpy(info.details.audio.language_code, language, sizeof(language));
        }
        return info;
    }

    AvPlayerStreamInfoEx createStreamInfoEx(const AVStream& stream, const AvPlayerStreamInfo& basic) const {
        AvPlayerStreamInfoEx info{};
        info.type = basic.type;
        info.duration = basic.duration;
        const auto* parameters = stream.codecpar;
        if (info.type == StreamTypeVideo) {
            auto& picture = info.details.video;
            const auto width = static_cast<std::uint32_t>(parameters->width);
            const auto height = static_cast<std::uint32_t>(parameters->height);
            const auto streamPitch = videoPitch(width);
            picture.width = basic.details.video.width;
            picture.height = basic.details.video.height;
            picture.aspect_ratio = basic.details.video.aspect_ratio;
            std::memcpy(picture.language_code, basic.details.video.language_code, sizeof(picture.language_code));
            picture.crop_right_offset = streamPitch - width;
            picture.crop_bottom_offset = picture.height - height;
            picture.pitch = streamPitch;
            picture.luma_bit_depth = 8;
            picture.chroma_bit_depth = 8;
            picture.video_full_range_flag = parameters->color_range == AVCOL_RANGE_JPEG;
            const auto rate = av_guess_frame_rate(format, const_cast<AVStream*>(&stream), nullptr);
            picture.frame_rate = rate.num > 0 && rate.den > 0 ? av_q2d(rate) : 0.0;
        } else {
            auto& sound = info.details.audio;
            sound.channel_count = basic.details.audio.channel_count;
            sound.sample_rate = basic.details.audio.sample_rate;
            std::memcpy(sound.language_code, basic.details.audio.language_code, sizeof(sound.language_code));
        }
        return info;
    }

    int openContext(Decoder& decoder, int index) {
        const auto* stream = format->streams[index];
        const auto* codec = avcodec_find_decoder(stream->codecpar->codec_id);
        if (!codec) return SCE_AVPLAYER_ERROR_NOT_SUPPORTED;
        decoder.context = avcodec_alloc_context3(codec);
        if (!decoder.context) return SCE_AVPLAYER_ERROR_NO_MEMORY;
        if (avcodec_parameters_to_context(decoder.context, stream->codecpar) < 0) return SCE_AVPLAYER_ERROR_OPERATION_FAILED;
        decoder.context->pkt_timebase = stream->time_base;
        if (decoder.video) {
            decoder.context->thread_count = static_cast<int>(std::clamp(std::thread::hardware_concurrency(), 1u, 4u));
            const auto entry = std::ranges::find(streams, index, &StreamEntry::stream);
            decoder.streamAspect = entry != streams.end() ? entry->info.details.video.aspect_ratio : 0.0f;
            if (entry != streams.end() && entry->useAvcSpsAspect) decoder.context->sample_aspect_ratio = {0, 1};
        }
        if (avcodec_open2(decoder.context, codec, nullptr) < 0) return SCE_AVPLAYER_ERROR_OPERATION_FAILED;
        decoder.activeStream = index;
        return SCE_OK;
    }

    int openDecoder(Decoder& decoder) {
        if (const int result = openContext(decoder, decoder.stream); result != SCE_OK) return result;
        std::uint32_t count = 0;
        bool texture = false;
        std::uint32_t alignment = 0;
        if (decoder.video) {
            if (decoder.context->width <= 0 || decoder.context->height <= 0) return SCE_AVPLAYER_ERROR_NOT_SUPPORTED;
            const std::uint64_t alignedPitch = AlignUp64(static_cast<std::uint32_t>(decoder.context->width), VideoBufferPitchAlignment);
            const std::uint64_t alignedHeight = AlignUp64(static_cast<std::uint32_t>(decoder.context->height), VideoHeightAlignment);
            if (alignedPitch > std::numeric_limits<std::uint32_t>::max() ||
                alignedHeight > std::numeric_limits<std::uint32_t>::max() ||
                (alignedHeight != 0 && alignedPitch > std::numeric_limits<std::uint64_t>::max() / alignedHeight)) {
                return SCE_AVPLAYER_ERROR_NOT_SUPPORTED;
            }
            const std::uint64_t pixels = alignedPitch * alignedHeight;
            if (pixels > std::numeric_limits<std::uint64_t>::max() / 3 || pixels * 3 / 2 > std::numeric_limits<std::uint32_t>::max()) {
                return SCE_AVPLAYER_ERROR_NOT_SUPPORTED;
            }
            bufferPitch = static_cast<std::uint32_t>(alignedPitch);
            bufferHeight = static_cast<std::uint32_t>(alignedHeight);
            decoder.bufferSize = static_cast<std::uint32_t>(pixels * 3 / 2);
            count = settings.videoBuffers;
            decoder.retained = settings.videoBuffers > 3 ? settings.videoBuffers - 3 : 0;
            texture = true;
            alignment = VideoBufferAlignment;
        } else {
            if (decoder.context->ch_layout.nb_channels <= 0 || decoder.context->ch_layout.nb_channels > static_cast<int>(AudioMaxChannels)) return SCE_AVPLAYER_ERROR_NOT_SUPPORTED;
            decoder.bufferSize = AudioMaxChannels * AudioChunkSamples * sizeof(std::int16_t);
            count = settings.videoBuffers * 2;
            alignment = AudioBufferAlignment;
        }
        const auto& memory = settings.memory;
        for (std::uint32_t index = 0; index < count; ++index) {
            void* buffer = texture ? memory.allocate_texture(memory.object_ptr, alignment, decoder.bufferSize) : memory.allocate(memory.object_ptr, alignment, decoder.bufferSize);
            if (!buffer) return SCE_AVPLAYER_ERROR_NO_MEMORY;
            decoder.allocated.push_back(static_cast<std::uint8_t*>(buffer));
            decoder.free.push_back(static_cast<std::uint8_t*>(buffer));
        }
        return SCE_OK;
    }

    void addOptionalVideoBuffers() {
        if (video.stream < 0) return;
        if (syncMode != SyncModeDefault && addVideoBuffers(UnsyncedVideoDecodeAheadFrames)) {
            if (addVideoBuffers(VideoHeldFrames)) video.retained = std::max<std::size_t>(video.retained, VideoHeldFrames);
            return;
        }
        if (!addVideoBuffers(VideoDecodeAheadFrames)) return;
        if (addVideoBuffers(VideoHeldFrames)) video.retained = std::max<std::size_t>(video.retained, VideoHeldFrames);
    }

    bool addVideoBuffers(std::uint32_t count) {
        const auto& memory = settings.memory;
        std::vector<std::uint8_t*> extra;
        extra.reserve(count);
        for (std::uint32_t index = 0; index < count; ++index) {
            auto* buffer = static_cast<std::uint8_t*>(memory.allocate_texture(
                memory.object_ptr, VideoBufferAlignment, video.bufferSize));
            if (!buffer) {
                for (auto* allocated : extra) memory.deallocate_texture(memory.object_ptr, allocated);
                return false;
            }
            extra.push_back(buffer);
        }
        for (auto* buffer : extra) {
            video.allocated.push_back(buffer);
            video.free.push_back(buffer);
        }
        return true;
    }

    void releaseDecoders() {
        const auto& memory = settings.memory;
        for (auto* decoder : {&video, &audio}) {
            for (auto& item : decoder->packets) av_packet_free(&item.packet);
            decoder->packets.clear();
            decoder->queuedBytes = 0;
            decoder->frames.clear();
            decoder->current.reset();
            decoder->handedOut.clear();
            decoder->free.clear();
            for (auto* buffer : decoder->allocated) {
                if (decoder->video) {
                    memory.deallocate_texture(memory.object_ptr, buffer);
                } else {
                    memory.deallocate(memory.object_ptr, buffer);
                }
            }
            decoder->allocated.clear();
            avcodec_free_context(&decoder->context);
        }
        sws_freeContext(scaler);
        scaler = nullptr;
        swr_free(&resampler);
        av_channel_layout_uninit(&resamplerLayout);
        resamplerFormat = -1;
        resamplerRate = 0;
    }

    bool canSeekFromAudio(int index) const {
        const auto* sound = format->streams[index];
        const std::string_view demuxer = format->iformat->name;
        if (demuxer != "mov,mp4,m4a,3gp,3g2,mj2" && (demuxer != "matroska,webm" || sound->codecpar->codec_id == AV_CODEC_ID_AAC)) return false;
        const int picture = video.stream.load();
        if (picture < 0) return true;
        const auto* image = format->streams[picture];
        return sound->start_time != AV_NOPTS_VALUE && image->start_time != AV_NOPTS_VALUE &&
               av_compare_ts(sound->start_time, sound->time_base, image->start_time, image->time_base) <= 0;
    }

    int seek(std::uint64_t milliseconds) {
        const auto position = static_cast<std::int64_t>(std::min<std::uint64_t>(milliseconds, static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max() / 1000)) * 1000);
        const auto origin = SourceStart(*format);
        int reference = position == 0 ? audio.stream.load() : -1;
        if (reference >= 0 && !canSeekFromAudio(reference)) reference = -1;
        auto target = reference >= 0 ? av_sat_sub64(origin, AV_TIME_BASE) : av_sat_add64(origin, position);
        if (reference >= 0) target = av_rescale_q(target, AVRational{1, AV_TIME_BASE}, format->streams[reference]->time_base);
        const auto result = avformat_seek_file(format, reference, std::numeric_limits<std::int64_t>::min(), target, target, 0);
        if (result >= 0) return result;
        return avformat_seek_file(format, -1, std::numeric_limits<std::int64_t>::min(), origin, origin, 0);
    }

    std::uint64_t frameDuration(int streamIndex) const {
        if (streamIndex < 0 || static_cast<unsigned>(streamIndex) >= format->nb_streams) return 0;
        const auto* stream = format->streams[streamIndex];
        const auto rate = stream->avg_frame_rate.num > 0 && stream->avg_frame_rate.den > 0 ? stream->avg_frame_rate : stream->r_frame_rate;
        if (rate.num <= 0 || rate.den <= 0) return 0;
        return static_cast<std::uint64_t>(av_rescale(1000, rate.den, rate.num));
    }

    bool videoEndsBeforeTarget(int index, const AVFrame& frame, std::uint64_t timestamp, std::uint64_t target) const {
        if (target == 0) return false;
        const auto timeBase = format->streams[index]->time_base;
        const auto pts = frame.best_effort_timestamp != AV_NOPTS_VALUE ? frame.best_effort_timestamp : frame.pts;
        if (frame.duration <= 0 || pts == AV_NOPTS_VALUE || timeBase.num <= 0 || timeBase.den <= 0) {
            return timestamp + frameDuration(index) <= target;
        }
        using Wide = __int128;
        const Wide end = (static_cast<Wide>(pts) + frame.duration) * timeBase.num * AV_TIME_BASE;
        const Wide targetMicros = static_cast<Wide>(target) * 1000 + SourceStart(*format);
        return end <= targetMicros * timeBase.den;
    }

    std::uint64_t frameDuration() const {
        return frameDuration(video.stream.load());
    }

    static void recycleFront(Decoder& decoder) {
        decoder.free.push_back(decoder.frames.front().buffer);
        decoder.frames.pop_front();
    }

    void returnBuffer(Decoder& decoder, std::uint8_t* buffer) {
        {
            std::lock_guard lock(mutex);
            decoder.free.push_back(buffer);
        }
        condition.NotifyAll();
    }

    void present(Decoder& decoder, AvPlayerFrameInfoEx& info) {
        if (decoder.current) decoder.handedOut.push_back(decoder.current->buffer);
        while (decoder.handedOut.size() > decoder.retained) {
            decoder.free.push_back(decoder.handedOut.front());
            decoder.handedOut.pop_front();
        }
        decoder.current = std::move(decoder.frames.front());
        decoder.frames.pop_front();
        info = decoder.current->info;
        while (!loopEpochs.empty() && loopEpochs.front() <= decoder.current->epoch) loopEpochs.pop_front();
    }

    bool holdForLoopWarning(std::uint64_t epoch) {
        if (std::find(loopEpochs.begin(), loopEpochs.end(), epoch) == loopEpochs.end()) return false;
        if (!loopWarning || loopWarning->first != epoch) loopWarning = std::pair{epoch, events.OnWarning(SCE_AVPLAYER_ERROR_WAR_LOOPING_BACK)};
        return !events.WarningDelivered(loopWarning->second);
    }

    void dropLateAudio() {
        if (audio.stream < 0) return;
        const auto now = presentationClock.Now();
        const auto current = std::max(minEpoch, clockEpoch);
        while (!audio.frames.empty()) {
            const auto& frame = audio.frames.front();
            if (cancelledLoop(frame.epoch) || (video.stream >= 0 && frame.epoch > current)) break;
            if (frame.epoch >= current && static_cast<double>(frame.info.timestamp) > now) break;
            recycleFront(audio);
        }
    }

    bool demuxerSaturated() const {
        const bool videoFull = video.stream < 0 || (demuxVideoBytes != 0 ? video.queuedBytes >= demuxVideoBytes : video.packets.size() > VideoPacketLimit);
        const bool audioFull = audio.stream < 0 || audio.packets.size() > (video.stream < 0 ? AudioOnlyPacketLimit : AudioPacketLimit);
        return videoFull && audioFull;
    }

    void pushAll(PacketKind kind, std::uint64_t epoch, std::uint64_t skipBefore) {
        for (auto* decoder : {&video, &audio}) {
            if (decoder->stream < 0) continue;
            decoder->packets.push_back({kind, nullptr, epoch, skipBefore});
        }
    }

    void demuxLoop() {
        AVPacket* packet = av_packet_alloc();
        bool endQueued = false;
        bool awaitingPacket = false;
        const auto finish = [&](DemuxState state) {
            if (!endQueued) pushAll(PacketKind::End, demuxEpoch, 0);
            endQueued = true;
            demuxState = state;
            reconcileExhaustedAudioClock();
            condition.NotifyAll();
        };
        for (;;) {
            std::optional<Reposition> requested;
            bool repeat = false;
            {
                std::unique_lock lock(mutex);
                demuxBusy = false;
                condition.Wait(lock, [&] {
                    return stopping || reposition.has_value() || (demuxState == DemuxState::Loop && !audioEofHeld) ||
                           (demuxState == DemuxState::Reading && !cancelledLoop(demuxEpoch) && !demuxerSaturated());
                });
                if (stopping) break;
                requested = reposition;
                if (!requested && demuxState == DemuxState::Loop) {
                    if (!looping) {
                        finish(DemuxState::End);
                        continue;
                    }
                    demuxState = DemuxState::Reading;
                    repeat = true;
                }
                demuxBusy = true;
            }
            if (requested) {
                const auto result = seek(requested->target);
                awaitingPacket = false;
                {
                    std::lock_guard lock(mutex);
                    if (reposition != requested) continue;
                    reposition.reset();
                    if (result < 0 && (requested->announce || deferredLoopError)) {
                        deferredLoopError = false;
                        minEpoch = ++demuxEpoch;
                        events.OnError();
                        finish(DemuxState::Error);
                        continue;
                    }
                    endQueued = false;
                    presentationClock.Rebase(static_cast<double>(requested->target));
                    earlyAudioEpoch.reset();
                    ++demuxEpoch;
                    minEpoch = demuxEpoch;
                    looping = requestedLooping;
                    deferredLoopError = false;
                    loopEpochs.clear();
                    loopWarning.reset();
                    for (auto* decoder : {&video, &audio}) {
                        if (decoder->stream < 0) continue;
                        for (auto& item : decoder->packets) {
                            if (item.kind == PacketKind::Reopen && decoder->switchTo < 0) decoder->switchTo = item.stream;
                            av_packet_free(&item.packet);
                        }
                        decoder->packets.clear();
                        decoder->queuedBytes = 0;
                        while (!decoder->frames.empty()) recycleFront(*decoder);
                    }
                    for (auto* decoder : {&video, &audio}) {
                        if (decoder->switchTo < 0) continue;
                        decoder->stream = decoder->switchTo;
                        decoder->packets.push_back({PacketKind::Reopen, nullptr, demuxEpoch, 0, decoder->switchTo});
                        decoder->switchTo = -1;
                    }
                    pushAll(PacketKind::Flush, demuxEpoch, requested->target);
                    demuxState = DemuxState::Reading;
                    audioDriving = false;
                    audioTaken = false;
                    audioSkipped = false;
                    reconciledAudioClock = false;
                }
                condition.NotifyAll();
                if (requested->announce) events.OnWarning(SCE_AVPLAYER_ERROR_WAR_JUMP_COMPLETE);
                continue;
            }
            int result = 0;
            if (repeat) {
                awaitingPacket = true;
                result = seek(0);
            }
            if (result >= 0) result = av_read_frame(format, packet);
            if (result < 0) {
                const int ioError = format->pb ? format->pb->error : 0;
                const bool failed = result != AVERROR_EOF || (ioError < 0 && ioError != AVERROR_EOF);
                if (failed) APS5_LOG_ERR("Could not read a packet: %d", result);
                std::lock_guard lock(mutex);
                const bool cancelled = awaitingPacket ? !looping : cancelledLoop(demuxEpoch);
                if (failed && cancelled && format->pb) format->pb->error = 0;
                if (failed && (!awaitingPacket || !endQueued)) {
                    if (cancelled) deferredLoopError = true;
                    else events.OnError();
                }
                if (!failed && looping && !awaitingPacket) demuxState = DemuxState::Loop;
                else finish(failed || awaitingPacket ? DemuxState::Error : DemuxState::End);
                continue;
            }
            Decoder* target = packet->stream_index == video.stream ? &video : packet->stream_index == audio.stream ? &audio : nullptr;
            if (!target) {
                av_packet_unref(packet);
                continue;
            }
            AVPacket* owned = av_packet_alloc();
            av_packet_move_ref(owned, packet);
            {
                std::lock_guard lock(mutex);
                if (awaitingPacket) {
                    if (!looping) {
                        av_packet_free(&owned);
                        awaitingPacket = false;
                        finish(DemuxState::End);
                        continue;
                    }
                    ++demuxEpoch;
                    loopEpochs.push_back(demuxEpoch);
                    pushAll(PacketKind::Drain, demuxEpoch, 0);
                    awaitingPacket = false;
                    endQueued = false;
                }
                target->packets.push_back({PacketKind::Data, owned, demuxEpoch, 0});
                target->queuedBytes += static_cast<std::uint64_t>(owned->size);
            }
            condition.NotifyAll();
        }
        av_packet_free(&packet);
    }

    void decoderError(std::uint64_t epoch) {
        std::lock_guard lock(mutex);
        if (epoch < minEpoch) return;
        if (cancelledLoop(epoch)) deferredLoopError = true;
        else events.OnError();
    }

    void decodeLoop(Decoder& decoder) {
        AVFrame* frame = av_frame_alloc();
        for (;;) {
            PacketItem item;
            {
                std::unique_lock lock(mutex);
                condition.Wait(lock, [&] { return stopping || (!decoder.packets.empty() && !cancelledLoop(decoder.epoch)); });
                if (stopping) break;
                item = decoder.packets.front();
                decoder.packets.pop_front();
                if (item.packet) decoder.queuedBytes -= static_cast<std::uint64_t>(item.packet->size);
            }
            switch (item.kind) {
            case PacketKind::Data:
                if (!decoder.context) break;
                for (;;) {
                    const int result = avcodec_send_packet(decoder.context, item.packet);
                    if (result == AVERROR(EAGAIN) && receiveFrames(decoder, frame)) continue;
                    if (result < 0 && result != AVERROR(EAGAIN)) APS5_LOG_ERR("Could not decode a packet: %d", result);
                    if (result >= 0) receiveFrames(decoder, frame);
                    break;
                }
                break;
            case PacketKind::Reopen:
                avcodec_free_context(&decoder.context);
                if (openContext(decoder, item.stream) != SCE_OK) {
                    avcodec_free_context(&decoder.context);
                    events.OnError();
                }
                break;
            case PacketKind::Flush: {
                if (decoder.context) avcodec_flush_buffers(decoder.context);
                std::lock_guard lock(mutex);
                decoder.epoch = item.epoch;
                decoder.skipBefore = item.skipBefore;
                decoder.seamless = false;
                decoder.ended = false;
                break;
            }
            case PacketKind::Drain:
            case PacketKind::End: {
                if (decoder.context && !decoder.ended) {
                    avcodec_send_packet(decoder.context, nullptr);
                    receiveFrames(decoder, frame);
                    avcodec_flush_buffers(decoder.context);
                }
                if (item.kind == PacketKind::End && !decoder.video) waitBeforeAudioEof();
                std::lock_guard lock(mutex);
                if (item.kind == PacketKind::End) {
                    decoder.ended = true;
                    if (!decoder.video) reconcileExhaustedAudioClock();
                } else {
                    decoder.epoch = item.epoch;
                    decoder.skipBefore = 0;
                    decoder.seamless = true;
                    decoder.ended = false;
                }
                break;
            }
            }
            av_packet_free(&item.packet);
            condition.NotifyAll();
        }
        av_frame_free(&frame);
    }

    bool receiveFrames(Decoder& decoder, AVFrame* frame) {
        for (;;) {
            const int result = avcodec_receive_frame(decoder.context, frame);
            if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) return true;
            if (result < 0) {
                APS5_LOG_ERR("Could not receive a decoded frame: %d", result);
                decoderError(decoder.epoch);
                return false;
            }
            const bool delivered = decoder.video ? deliverVideo(decoder, *frame) : deliverAudio(decoder, *frame);
            av_frame_unref(frame);
            if (!delivered) return false;
        }
    }

    enum class Acquire { Buffer, Stale, Stopping };

    Acquire acquireBuffer(Decoder& decoder, std::uint64_t epoch, std::uint8_t*& buffer) {
        std::unique_lock lock(mutex);
        const auto ready = [&] {
            if (cancelledLoop(epoch)) return stopping || staleLocked(decoder, epoch);
            if (decoder.video && decoder.free.empty()) recycleLateLocked(decoder);
            return stopping || !decoder.free.empty() || staleLocked(decoder, epoch);
        };
        while (!ready()) {
            const auto period = decoder.video && !cancelledLoop(epoch) && followsClockLocked() ? frameDuration() : 0;
            if (period != 0) {
                const auto observer = bufferWaitObserver.load(std::memory_order_acquire);
                const auto start = observer != nullptr ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
                const bool notified = condition.WaitUntil(lock, TimedWait::DeadlineNanos(period * 1000));
                if (observer != nullptr && !notified) {
                    const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
                    observer(period, static_cast<std::uint64_t>(elapsed));
                }
            } else condition.Wait(lock);
        }
        if (stopping) return Acquire::Stopping;
        if (staleLocked(decoder, epoch)) return Acquire::Stale;
        buffer = decoder.free.front();
        decoder.free.pop_front();
        return Acquire::Buffer;
    }

    void publish(Decoder& decoder, Frame frame) {
        {
            std::lock_guard lock(mutex);
            if (staleLocked(decoder, frame.epoch)) {
                decoder.free.push_back(frame.buffer);
            } else {
                decoder.frames.push_back(frame);
            }
        }
        condition.NotifyAll();
    }

    bool deliverVideo(Decoder& decoder, const AVFrame& frame) {
        const int index = decoder.activeStream;
        const auto timestamp = ToMillis(FrameMicros(*format, FramePts(frame), format->streams[index]->time_base), AVRational{1, AV_TIME_BASE});
        std::uint64_t epoch = 0;
        std::uint64_t skipBefore = 0;
        bool seamless = false;
        {
            std::lock_guard lock(mutex);
            epoch = decoder.epoch;
            skipBefore = decoder.skipBefore;
            seamless = decoder.seamless;
            decoder.seamless = false;
        }
        if (videoEndsBeforeTarget(index, frame, timestamp, skipBefore)) {
            std::lock_guard lock(mutex);
            decoder.seamless = seamless;
            return true;
        }
        {
            std::lock_guard lock(mutex);
            if (lateForClockLocked(decoder, timestamp, epoch)) {
                decoder.seamless = seamless;
                return true;
            }
        }
        if (frame.width <= 0 || frame.height <= 0) {
            decoderError(decoder.epoch);
            return false;
        }
        const auto width = static_cast<std::uint32_t>(frame.width);
        const auto height = static_cast<std::uint32_t>(frame.height);
        if (AlignUp64(width, VideoBufferPitchAlignment) > bufferPitch || AlignUp64(height, VideoHeightAlignment) > bufferHeight) {
            APS5_LOG_ERR("Video frame %ux%u exceeds the %ux%u output buffers", width, height, bufferPitch, bufferHeight);
            decoderError(decoder.epoch);
            return false;
        }
        const auto pitch = videoPitch(width);
        const auto alignedHeight = AlignUp(height, VideoHeightAlignment);
        std::uint8_t* buffer = nullptr;
        if (const auto acquired = acquireBuffer(decoder, epoch, buffer); acquired != Acquire::Buffer) return acquired == Acquire::Stale;
        auto* chroma = buffer + static_cast<std::size_t>(pitch) * alignedHeight;
        const auto samples = frame.format == AV_PIX_FMT_YUVJ420P ? AV_PIX_FMT_YUV420P : static_cast<AVPixelFormat>(frame.format);
        scaler = sws_getCachedContext(scaler, frame.width, frame.height, samples, frame.width, frame.height, AV_PIX_FMT_NV12, SWS_BILINEAR, nullptr, nullptr, nullptr);
        std::uint8_t* planes[4] = {buffer, chroma, nullptr, nullptr};
        const int strides[4] = {static_cast<int>(pitch), static_cast<int>(pitch), 0, 0};
        if (!scaler || sws_scale(scaler, frame.data, frame.linesize, 0, frame.height, planes, strides) < 0) {
            APS5_LOG_CHARS_ERR("Could not convert a video frame to NV12");
            returnBuffer(decoder, buffer);
            decoderError(decoder.epoch);
            return false;
        }
        const auto chromaHeight = (height + 1) / 2;
        const auto chromaBytes = AlignUp(width, 2);
        for (std::uint32_t row = 0; row < height; ++row) {
            auto* padding = buffer + static_cast<std::size_t>(row) * pitch + width;
            std::memset(padding, padding[-1], pitch - width);
        }
        for (std::uint32_t row = 0; row < chromaHeight; ++row) {
            auto* line = chroma + static_cast<std::size_t>(row) * pitch;
            for (std::uint32_t column = chromaBytes; column < pitch; column += 2) std::memcpy(line + column, line + chromaBytes - 2, 2);
        }
        for (std::uint32_t row = height; row < alignedHeight; ++row) std::memcpy(buffer + static_cast<std::size_t>(row) * pitch, buffer + static_cast<std::size_t>(height - 1) * pitch, pitch);
        for (std::uint32_t row = chromaHeight; row < alignedHeight / 2; ++row) std::memcpy(chroma + static_cast<std::size_t>(row) * pitch, chroma + static_cast<std::size_t>(chromaHeight - 1) * pitch, pitch);
        Frame output{buffer, {}, epoch, seamless};
        output.skipBefore = skipBefore;
        auto& info = output.info;
        const auto alignedWidth = AlignUp(width, VideoHeightAlignment);
        info.p_data = buffer;
        info.timestamp = timestamp;
        info.details.video.width = alignedWidth;
        info.details.video.height = alignedHeight;
        info.details.video.aspect_ratio = HasAspect(frame.sample_aspect_ratio) ? SampleAspect(frame.sample_aspect_ratio) : decoder.streamAspect;
        std::memcpy(info.details.video.language_code, streamLanguage(index), sizeof(info.details.video.language_code));
        info.details.video.crop_left_offset = static_cast<std::uint32_t>(frame.crop_left);
        info.details.video.crop_right_offset = static_cast<std::uint32_t>(frame.crop_right) + pitch - width;
        info.details.video.crop_top_offset = static_cast<std::uint32_t>(frame.crop_top);
        info.details.video.crop_bottom_offset = static_cast<std::uint32_t>(frame.crop_bottom) + alignedHeight - height;
        info.details.video.pitch = pitch;
        info.details.video.luma_bit_depth = 8;
        info.details.video.chroma_bit_depth = 8;
        info.details.video.video_full_range_flag = frame.color_range == AVCOL_RANGE_JPEG;
        const auto rate = av_guess_frame_rate(format, format->streams[index], nullptr);
        info.details.video.frame_rate = rate.num > 0 && rate.den > 0 ? av_q2d(rate) : 0.0;
        publish(decoder, output);
        return true;
    }

    bool deliverAudio(Decoder& decoder, const AVFrame& frame) {
        const int index = decoder.activeStream;
        const auto channels = frame.ch_layout.nb_channels;
        if (channels <= 0 || channels > static_cast<int>(AudioMaxChannels) || frame.sample_rate <= 0) {
            decoderError(decoder.epoch);
            return false;
        }
        std::uint64_t epoch = 0;
        std::uint64_t skipBefore = 0;
        bool seamless = false;
        {
            std::lock_guard lock(mutex);
            epoch = decoder.epoch;
            skipBefore = decoder.skipBefore;
            seamless = decoder.seamless;
        }
        const auto timeBase = format->streams[index]->time_base;
        const auto pts = FramePts(frame);
        const auto firstSample = FirstAudioSample(frame, timeBase, pts, SourceStart(*format), skipBefore);
        if (firstSample >= frame.nb_samples) return true;
        const auto frameStart = FrameMicros(*format, pts, timeBase);
        if (!resampler || resamplerFormat != frame.format || resamplerRate != frame.sample_rate || av_channel_layout_compare(&resamplerLayout, &frame.ch_layout) != 0) {
            swr_free(&resampler);
            av_channel_layout_uninit(&resamplerLayout);
            if (swr_alloc_set_opts2(&resampler, &frame.ch_layout, AV_SAMPLE_FMT_S16, frame.sample_rate, &frame.ch_layout, static_cast<AVSampleFormat>(frame.format), frame.sample_rate, 0, nullptr) < 0 || swr_init(resampler) < 0) {
                swr_free(&resampler);
                decoderError(decoder.epoch);
                return false;
            }
            av_channel_layout_copy(&resamplerLayout, &frame.ch_layout);
            resamplerFormat = frame.format;
            resamplerRate = frame.sample_rate;
        }
        sampleBuffer.resize(static_cast<std::size_t>(frame.nb_samples) * static_cast<std::size_t>(channels));
        auto* output = reinterpret_cast<std::uint8_t*>(sampleBuffer.data());
        const int converted = swr_convert(resampler, &output, frame.nb_samples, frame.extended_data, frame.nb_samples);
        if (converted < 0) {
            decoderError(decoder.epoch);
            return false;
        }
        for (int offset = firstSample; offset < converted; offset += static_cast<int>(AudioChunkSamples)) {
            const auto samples = std::min<int>(converted - offset, static_cast<int>(AudioChunkSamples));
            std::uint8_t* buffer = nullptr;
            if (const auto acquired = acquireBuffer(decoder, epoch, buffer); acquired != Acquire::Buffer) return acquired == Acquire::Stale;
            const auto size = static_cast<std::uint32_t>(samples * channels * static_cast<int>(sizeof(std::int16_t)));
            std::memcpy(buffer, sampleBuffer.data() + static_cast<std::size_t>(offset) * static_cast<std::size_t>(channels), size);
            Frame chunk{buffer, {}, epoch, seamless};
            chunk.info.p_data = buffer;
            const auto offsetMicros = av_rescale(offset, AV_TIME_BASE, frame.sample_rate);
            chunk.info.timestamp = ToMillis(av_sat_add64(frameStart, offsetMicros), AVRational{1, AV_TIME_BASE});
            chunk.info.details.audio.channel_count = static_cast<std::uint16_t>(channels);
            chunk.info.details.audio.sample_rate = static_cast<std::uint32_t>(frame.sample_rate);
            chunk.info.details.audio.size = size;
            std::memcpy(chunk.info.details.audio.language_code, streamLanguage(index), sizeof(chunk.info.details.audio.language_code));
            publish(decoder, chunk);
        }
        return true;
    }

    const std::uint8_t* streamLanguage(int index) const {
        for (const auto& stream : streams) {
            if (stream.stream != index) continue;
            return reinterpret_cast<const std::uint8_t*>(stream.info.type == StreamTypeVideo ? stream.info.details.video.language_code : stream.info.details.audio.language_code);
        }
        static constexpr std::uint8_t none[4]{};
        return none;
    }

    SourceSettings settings;
    ISourceEvents& events;
    AppArchiveNode archive{};
    std::unique_ptr<FileReplacementStream> replacement;
    std::unique_ptr<HttpStream> remote;
    AVFormatContext* format = nullptr;
    std::vector<StreamEntry> streams;
    std::uint64_t duration = 0;

    std::mutex mutex;
    TimedWait::Condition condition;
    Decoder video;
    Decoder audio;
    std::thread demuxer;
    bool started = false;
    bool stopping = false;
    bool paused = false;
    DemuxState demuxState = DemuxState::Reading;
    bool demuxBusy = false;
    bool deferredLoopError = false;
    bool requestedLooping = false;
    bool looping = false;
    std::atomic<std::uint32_t> syncMode = SyncModeDefault;
    std::int32_t speed = NormalSpeed;
    std::optional<Reposition> reposition;
    std::uint32_t demuxVideoBytes = 0;
    std::uint64_t startOffset = 0;
    std::uint64_t demuxEpoch = 0;
    std::uint64_t minEpoch = 0;
    std::uint64_t clockEpoch = 0;
    std::deque<std::uint64_t> loopEpochs;
    std::optional<std::pair<std::uint64_t, std::uint64_t>> loopWarning;
    bool audioDriving = false;
    bool audioTaken = false;
    bool audioSkipped = false;
    bool audioHasTimestamp = false;
    double lastAudioTimestamp = 0.0;
    std::optional<std::uint64_t> earlyAudioEpoch;
    bool reconciledAudioClock = false;
    std::uint64_t reconciledAudioEpoch = 0;
    bool holdAudioEof = false;
    bool audioEofHeld = false;
    bool presented = false;
    std::uint64_t lastPresented = 0;
    Clock presentationClock;

    std::uint32_t bufferPitch = 0;
    std::uint32_t bufferHeight = 0;
    SwsContext* scaler = nullptr;
    SwrContext* resampler = nullptr;
    AVChannelLayout resamplerLayout{};
    int resamplerFormat = -1;
    int resamplerRate = 0;
    std::vector<std::int16_t> sampleBuffer;
};

}

void SetBufferWaitObserverForTest(void (*observer)(std::uint64_t, std::uint64_t)) {
    bufferWaitObserver.store(observer, std::memory_order_release);
}

std::unique_ptr<ISource> OpenSource(const SourceSettings& settings, const std::string& path, ISourceEvents& events) {
    auto source = std::make_unique<FfmpegSource>(settings, events);
    if (!source->Open(path)) return nullptr;
    return source;
}

}
