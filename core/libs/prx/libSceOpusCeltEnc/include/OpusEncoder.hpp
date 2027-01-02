#ifndef CORE_LIBS_PRX_LIBSCEOPUSCELTENC_INCLUDE_OPUSENCODER_HPP
#define CORE_LIBS_PRX_LIBSCEOPUSCELTENC_INCLUDE_OPUSENCODER_HPP

#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <opus.h>
#include <opus_multistream.h>

namespace {

struct EncoderCodes {
    std::uint32_t baseError;
    std::uint32_t nullErrorOffset;
    std::uint32_t nullSamplesErrorOffset;
    std::uint32_t frameErrorOffset;
    std::uint32_t nullDataErrorOffset;
    std::uint32_t sizeErrorOffset;
    std::uint32_t rateErrorOffset;
    std::uint32_t channelsErrorOffset;
    std::uint32_t applicationErrorOffset;
    std::uint32_t destroyStateErrorOffset;
    std::uint32_t initializeNullErrorOffset;
    std::size_t stateSize;
    std::size_t stateMagicOffset;
    std::size_t stateInstanceOffset;
    std::size_t stateRateOffset;
    std::size_t stateChannelsOffset;
    std::uint16_t stateMagic;
    std::uint8_t frameSteps[6];
    std::size_t frameStepCount;
    void (*setupState)(void* state, std::uint32_t instanceId, int rate, int channels);
};

class OpusEncoderLibrary {
public:
    OpusEncoderLibrary(const char* libraryName, int callerApplication, int codecApplication, const EncoderCodes& libraryCodes) : name(libraryName), requiredApplication(callerApplication), application(codecApplication), codes(libraryCodes), errorBase(libraryCodes.baseError) {}

    int Initialize(std::uint32_t* context) {
        if (!context) return error(codes.initializeNullErrorOffset);
        std::lock_guard lock(mutex);
        for (const auto& [id, owner] : contexts)
            if (owner == context) fail("context already initialized");
        if (nextContext == 0) fail("context identifiers exhausted");
        const auto id = nextContext;
        const int savedErrno = errno;
        const bool copied = GuestCopyOut_nid_no_patch(context, &id, sizeof(id));
        errno = savedErrno;
        if (!copied) return error(codes.initializeNullErrorOffset);
        ++nextContext;
        contexts.emplace(id, context);
        return 0;
    }

    int Terminate(const std::uint32_t* context) {
        if (!context) fail("null context");
        std::uint32_t contextId = 0;
        if (!GuestCopyIn_nid_no_patch(&contextId, context, sizeof contextId)) fail("unreadable context");
        std::lock_guard lock(mutex);
        if (!contexts.contains(contextId)) fail("unknown context");
        for (const auto& [id, encoder] : encoders)
            if (encoder->context == contextId) fail("termination with live encoders is not implemented");
        for (const auto& [state, encoder] : multistreamEncoders)
            if (encoder->context == contextId) fail("termination with live encoders is not implemented");
        contexts.erase(contextId);
        return 0;
    }

    int GetSize(int channels) {
        if (channels != 1 && channels != 2) return error(codes.channelsErrorOffset);
        return static_cast<int>(codes.stateSize);
    }

    int Create(void* state, int sampleRate, int channels, int createApplication) {
        if (!state) return error(codes.nullErrorOffset);
        if (!acceptedRate(sampleRate)) return error(codes.rateErrorOffset);
        if (channels != 1 && channels != 2) return error(codes.channelsErrorOffset);
        if (createApplication != requiredApplication) return error(codes.applicationErrorOffset);
        ReplacedEncoders replaced;
        {
            std::lock_guard lock(mutex);
            replaced = Make(state, 0, sampleRate, channels);
        }
        Retire(replaced);
        return 0;
    }

    int CreateEx(const std::uint32_t* context, void* state, int sampleRate, int channels, int createApplication) {
        if (!context || !state) return error(codes.nullErrorOffset);
        if (!acceptedRate(sampleRate)) return error(codes.rateErrorOffset);
        if (channels != 1 && channels != 2) return error(codes.channelsErrorOffset);
        if (createApplication != requiredApplication) return error(codes.applicationErrorOffset);
        std::uint32_t contextId = 0;
        if (!GuestCopyIn_nid_no_patch(&contextId, context, sizeof contextId)) fail("unreadable context");
        ReplacedEncoders replaced;
        {
            std::lock_guard lock(mutex);
            if (!contexts.contains(contextId)) fail("unknown context");
            replaced = Make(state, contextId, sampleRate, channels);
        }
        Retire(replaced);
        return 0;
    }

    int CreateMultistream(void* state, int sampleRate, int streams, int coupledStreams, const std::uint8_t* mapping) {
        ReplacedEncoders replaced;
        {
            std::lock_guard lock(mutex);
            replaced = MakeMultistream(state, 0, sampleRate, streams, coupledStreams, mapping);
        }
        Retire(replaced);
        return 0;
    }

    int CreateMultistreamEx(const std::uint32_t* context, void* state, int sampleRate, int streams, int coupledStreams, const std::uint8_t* mapping) {
        std::uint32_t contextId = 0;
        if (!GuestCopyIn_nid_no_patch(&contextId, context, sizeof contextId)) fail("unreadable context");
        ReplacedEncoders replaced;
        {
            std::lock_guard lock(mutex);
            if (!contexts.contains(contextId)) fail("unknown context");
            replaced = MakeMultistream(state, contextId, sampleRate, streams, coupledStreams, mapping);
        }
        Retire(replaced);
        return 0;
    }

    int Encode(void* state, const std::int16_t* samples, int frameSize, std::uint8_t* data, int maxDataBytes) {
        if (!state) return error(codes.nullErrorOffset);
        if (!samples) return error(codes.nullSamplesErrorOffset);
        if (!data) return error(codes.nullDataErrorOffset);
        if (maxDataBytes == 0) return error(codes.sizeErrorOffset);
        std::shared_ptr<Encoder> encoder;
        {
            std::lock_guard lock(mutex);
            if (!hasMarker(state)) return error(codes.destroyStateErrorOffset);
            if (!acceptedFrame(stateRate(state), frameSize)) return error(codes.frameErrorOffset);
            const auto found = encoders.find(stateWord(state, codes.stateInstanceOffset));
            if (found == encoders.end()) fail("state does not reference a live encoder");
            encoder = found->second;
        }
        std::lock_guard encoderLock(encoder->mutex);
        if (encoder->destroyed) return error(codes.destroyStateErrorOffset);
        const int bytes = opus_encode(encoder->codec.get(), samples, frameSize, data, maxDataBytes);
        if (bytes < 0) fail("libopus rejected the frame");
        return bytes;
    }

    int EncodeFloat(void* state, const float* samples, int frameSize, std::uint8_t* data, int maxDataBytes) {
        if (!state) return error(codes.nullErrorOffset);
        if (!samples) return error(codes.nullSamplesErrorOffset);
        if (frameSize == 0) return error(codes.frameErrorOffset);
        std::shared_ptr<Encoder> encoder;
        {
            std::lock_guard lock(mutex);
            if (!hasMarker(state)) return error(codes.destroyStateErrorOffset);
            if (frameSize < 0) fail("the converted frame reservation does not fit the stack");
            if (static_cast<std::uint64_t>(frameSize) * stateWord(state, codes.stateChannelsOffset) * 4 > 0x800000) fail("the converted frame reservation does not fit the stack");
            if (!data) return error(codes.nullDataErrorOffset);
            if (maxDataBytes == 0) return error(codes.sizeErrorOffset);
            if (!acceptedFrame(stateRate(state), frameSize)) return error(codes.frameErrorOffset);
            const auto found = encoders.find(stateWord(state, codes.stateInstanceOffset));
            if (found == encoders.end()) fail("state does not reference a live encoder");
            encoder = found->second;
        }
        std::lock_guard encoderLock(encoder->mutex);
        if (encoder->destroyed) return error(codes.destroyStateErrorOffset);
        const int bytes = opus_encode_float(encoder->codec.get(), samples, frameSize, data, maxDataBytes);
        if (bytes < 0) fail("libopus rejected the frame");
        return bytes;
    }

    enum class CtlArgument { None, Value, Unsupported };

    static CtlArgument CtlArgumentKind(int request) {
        switch (request) {
        case OPUS_RESET_STATE: return CtlArgument::None;
        case OPUS_SET_BITRATE_REQUEST:
        case OPUS_SET_MAX_BANDWIDTH_REQUEST:
        case OPUS_SET_VBR_REQUEST:
        case OPUS_SET_BANDWIDTH_REQUEST:
        case OPUS_SET_COMPLEXITY_REQUEST:
        case OPUS_SET_INBAND_FEC_REQUEST:
        case OPUS_SET_PACKET_LOSS_PERC_REQUEST:
        case OPUS_SET_DTX_REQUEST:
        case OPUS_SET_VBR_CONSTRAINT_REQUEST:
        case OPUS_SET_FORCE_CHANNELS_REQUEST:
        case OPUS_SET_SIGNAL_REQUEST:
        case OPUS_SET_LSB_DEPTH_REQUEST:
        case OPUS_SET_EXPERT_FRAME_DURATION_REQUEST:
        case OPUS_SET_PREDICTION_DISABLED_REQUEST:
        case OPUS_SET_PHASE_INVERSION_DISABLED_REQUEST: return CtlArgument::Value;
        }
        return CtlArgument::Unsupported;
    }

    template <typename TReadValue>
    static std::int32_t ReadCtlValue(int request, TReadValue readValue) {
        return CtlArgumentKind(request) == CtlArgument::Value ? readValue() : 0;
    }

    int Ctl(void* state, int request, std::int32_t value) {
        const CtlArgument kind = CtlArgumentKind(request);
        if (kind == CtlArgument::Unsupported) fail(("request " + std::to_string(request) + " is not implemented").c_str());
        std::shared_ptr<Encoder> encoder;
        {
            std::lock_guard lock(mutex);
            if (!hasMarker(state)) return error(codes.destroyStateErrorOffset);
            const auto found = encoders.find(stateWord(state, codes.stateInstanceOffset));
            if (found == encoders.end()) fail("state does not reference a live encoder");
            encoder = found->second;
        }
        std::lock_guard encoderLock(encoder->mutex);
        if (encoder->destroyed) return error(codes.destroyStateErrorOffset);
        OpusEncoder* codec = encoder->codec.get();
        if (kind == CtlArgument::None) {
            if (opus_encoder_ctl(codec, OPUS_RESET_STATE) != OPUS_OK) fail("libopus did not reset the encoder");
            return 0;
        }
        if (opus_encoder_ctl(codec, request, static_cast<opus_int32>(value)) != OPUS_OK) fail(("the answer to request " + std::to_string(request) + " with a value libopus refuses is not known").c_str());
        return 0;
    }

    int Destroy(void* state) {
        if (!state) return error(codes.nullErrorOffset);
        std::shared_ptr<Encoder> encoder;
        {
            std::lock_guard lock(mutex);
            if (!hasMarker(state)) return error(codes.destroyStateErrorOffset);
            if (!GuestWritable_nid_no_patch(static_cast<std::uint8_t*>(state) + codes.stateMagicOffset, sizeof(std::uint32_t)))
                GuestFault_nid_no_patch(__func__);
            const auto found = encoders.find(stateWord(state, codes.stateInstanceOffset));
            if (found != encoders.end()) {
                encoder = std::move(found->second);
                encoders.erase(found);
            }
            setWord(state, codes.stateMagicOffset, 0);
        }
        if (encoder) {
            std::lock_guard encoderLock(encoder->mutex);
            encoder->destroyed = true;
        }
        return 0;
    }

private:
    struct Encoder {
        std::uint32_t context;
        int channels;
        int sampleRate;
        bool destroyed = false;
        std::mutex mutex;
        std::unique_ptr<OpusEncoder, void (*)(OpusEncoder*)> codec{nullptr, opus_encoder_destroy};
    };

    struct MultistreamEncoder {
        std::uint32_t context;
        int streams;
        int coupledStreams;
        int sampleRate;
        bool destroyed = false;
        std::mutex mutex;
        std::unique_ptr<OpusMSEncoder, void (*)(OpusMSEncoder*)> codec{nullptr, opus_multistream_encoder_destroy};
    };

    struct ReplacedEncoders {
        std::shared_ptr<Encoder> encoder;
        std::shared_ptr<MultistreamEncoder> multistream;
        std::uint32_t encoderId = 0;
    };

    ReplacedEncoders MakeMultistream(void* state, std::uint32_t context, int sampleRate, int streams, int coupledStreams, const std::uint8_t* mapping) {
        constexpr std::size_t stateSize = 0x2A0u;
        constexpr std::size_t markerOffset = 0x98u;
        if (!GuestWritable_nid_no_patch(state, stateSize)) GuestFault_nid_no_patch(__func__);
        std::array<std::uint8_t, 12> entries{};
        const int channels = streams + coupledStreams;
        if (!GuestCopyIn_nid_no_patch(entries.data(), mapping, static_cast<std::size_t>(channels))) fail("unreadable channel mapping");
        ReplacedEncoders replaced = FindReplaced(state);
        std::array<std::uint8_t, stateSize> prepared{};
        const std::uint32_t marker = codes.stateMagic;
        std::memcpy(prepared.data() + markerOffset, &marker, sizeof marker);
        if (!GuestCopyOut_nid_no_patch(state, prepared.data(), stateSize)) GuestFault_nid_no_patch(__func__);
        EraseReplaced(state, replaced);
        try {
            auto encoder = std::make_shared<MultistreamEncoder>();
            encoder->context = context;
            encoder->streams = streams;
            encoder->coupledStreams = coupledStreams;
            encoder->sampleRate = sampleRate;
            int opusError = OPUS_OK;
            encoder->codec.reset(opus_multistream_encoder_create(sampleRate, channels, streams, coupledStreams, entries.data(), application, &opusError));
            if (opusError == OPUS_ALLOC_FAIL) throw std::bad_alloc();
            if (!encoder->codec || opusError != OPUS_OK) fail("cannot create libopus multistream encoder");
            multistreamEncoders.emplace(state, std::move(encoder));
        } catch (...) {
            Retire(replaced);
            clearMultistreamState(state);
            throw;
        }
        return replaced;
    }

    void clearMultistreamState(void* state) const {
        constexpr std::array<std::uint8_t, 0x2A0> zeros{};
        if (!GuestCopyOut_nid_no_patch(state, zeros.data(), zeros.size())) GuestFault_nid_no_patch(__func__);
    }

    ReplacedEncoders Make(void* state, std::uint32_t context, int sampleRate, int channels) {
        if (!GuestWritable_nid_no_patch(state, codes.stateSize)) GuestFault_nid_no_patch(__func__);
        ReplacedEncoders replaced = FindReplaced(state);
        const auto instanceId = nextInstanceId++;
        std::vector<std::uint8_t> prepared(codes.stateSize);
        codes.setupState(prepared.data(), instanceId, sampleRate, channels);
        if (!GuestCopyOut_nid_no_patch(state, prepared.data(), codes.stateSize)) GuestFault_nid_no_patch(__func__);
        EraseReplaced(state, replaced);
        try {
            auto encoder = std::make_shared<Encoder>();
            encoder->context = context;
            encoder->channels = channels;
            encoder->sampleRate = sampleRate;
            int opusError = OPUS_OK;
            encoder->codec.reset(opus_encoder_create(sampleRate, channels, application, &opusError));
            if (opusError == OPUS_ALLOC_FAIL) throw std::bad_alloc();
            if (!encoder->codec || opusError != OPUS_OK) fail("cannot create libopus encoder");
            encoders.emplace(instanceId, std::move(encoder));
        } catch (...) {
            Retire(replaced);
            clearState(state);
            throw;
        }
        return replaced;
    }

    ReplacedEncoders FindReplaced(void* state) {
        ReplacedEncoders replaced;
        if (hasMarker(state)) {
            replaced.encoderId = stateWord(state, codes.stateInstanceOffset);
            const auto found = encoders.find(replaced.encoderId);
            if (found != encoders.end()) replaced.encoder = found->second;
        }
        const auto found = multistreamEncoders.find(state);
        if (found != multistreamEncoders.end()) replaced.multistream = found->second;
        return replaced;
    }

    void EraseReplaced(void* state, const ReplacedEncoders& replaced) {
        if (replaced.encoder) encoders.erase(replaced.encoderId);
        if (replaced.multistream) multistreamEncoders.erase(state);
    }

    static void Retire(const ReplacedEncoders& replaced) {
        if (replaced.encoder) {
            std::lock_guard oldLock(replaced.encoder->mutex);
            replaced.encoder->destroyed = true;
        }
        if (replaced.multistream) {
            std::lock_guard oldLock(replaced.multistream->mutex);
            replaced.multistream->destroyed = true;
        }
    }

    static bool acceptedRate(int rate) {
        return rate == 8000 || rate == 12000 || rate == 16000 || rate == 24000 || rate == 48000;
    }

    bool acceptedFrame(int rate, int frameSize) const {
        if (frameSize < 0 || rate <= 0) return false;
        for (std::size_t index = 0; index < codes.frameStepCount; ++index)
            if (frameSize == static_cast<std::int64_t>(rate) * codes.frameSteps[index] / 400) return true;
        return false;
    }

    std::uint32_t stateWord(const void* state, std::size_t offset) const {
        std::uint32_t word = 0;
        if (!GuestCopyIn_nid_no_patch(&word, static_cast<const std::uint8_t*>(state) + offset, sizeof word)) GuestFault_nid_no_patch(__func__);
        return word;
    }

    void setWord(void* state, std::size_t offset, std::uint32_t value) const {
        if (!GuestCopyOut_nid_no_patch(static_cast<std::uint8_t*>(state) + offset, &value, sizeof value)) GuestFault_nid_no_patch(__func__);
    }

    void clearState(void* state) const {
        constexpr std::array<std::uint8_t, 4096> zeros{};
        auto* destination = static_cast<std::uint8_t*>(state);
        for (std::size_t offset = 0; offset < codes.stateSize; offset += zeros.size()) {
            const std::size_t chunk = std::min(zeros.size(), codes.stateSize - offset);
            if (!GuestCopyOut_nid_no_patch(destination + offset, zeros.data(), chunk)) GuestFault_nid_no_patch(__func__);
        }
    }

    int stateRate(void* state) const {
        return static_cast<int>(stateWord(state, codes.stateRateOffset));
    }

    bool hasMarker(void* state) const {
        return stateWord(state, codes.stateMagicOffset) == codes.stateMagic;
    }

    const char* name;
    int requiredApplication;
    int application;
    EncoderCodes codes;
    std::uint32_t errorBase;
    std::mutex mutex;
    std::unordered_map<std::uint32_t, std::uint32_t*> contexts;
    std::unordered_map<std::uint32_t, std::shared_ptr<Encoder>> encoders;
    std::unordered_map<void*, std::shared_ptr<MultistreamEncoder>> multistreamEncoders;
    std::uint32_t nextContext = 1;
    std::uint32_t nextInstanceId = 1;

    int error(std::uint32_t offset) const {
        return static_cast<int>(errorBase + offset);
    }

    [[noreturn]] void fail(const char* message) const {
        throw std::runtime_error(std::string(name) + ": " + message);
    }
};

} // namespace

#endif
