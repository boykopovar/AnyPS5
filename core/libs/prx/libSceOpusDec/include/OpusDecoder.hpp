#ifndef CORE_LIBS_PRX_LIBSCEOPUSDEC_INCLUDE_OPUSDECODER_HPP
#define CORE_LIBS_PRX_LIBSCEOPUSDEC_INCLUDE_OPUSDECODER_HPP

#include "prx/libc/include/General.hpp"
#include <type_traits>
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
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

class OpusDecoderLibrary {
public:
    OpusDecoderLibrary(const char* libraryName, bool celtPacketsOnly) : name(libraryName), celtOnly(celtPacketsOnly) {}

    int Initialize(std::uint32_t* context) {
        if (!context) return error(13);
        std::lock_guard lock(mutex);
        for (const auto& [id, owner] : contexts)
            if (owner == context) fail("context already initialized");
        if (nextContext == 0) fail("context identifiers exhausted");
        const auto id = nextContext;
        const int savedErrno = errno;
        const bool copied = GuestCopyOut_nid_no_patch(context, &id, sizeof(id));
        errno = savedErrno;
        if (!copied) return error(13);
        ++nextContext;
        contexts.emplace(id, context);
        return 0;
    }

    int Terminate(const std::uint32_t* context) {
        if (!context) fail("null context");
        std::uint32_t id = 0;
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&id, context, sizeof(id));
        errno = savedErrno;
        if (!copied) fail("unreadable context");
        std::lock_guard lock(mutex);
        if (!contexts.contains(id)) fail("unknown context");
        for (const auto& [state, decoder] : decoders)
            if (decoder->context == id) fail("termination with live decoders is not implemented");
        for (const auto& [state, decoder] : multistreamDecoders)
            if (decoder->context == id) NotImplemented_nid_no_patch(__func__);
        contexts.erase(id);
        if (!celtOnly && id == moduleContext) moduleContext = 0;
        return 0;
    }

    int GetSize(int channels) {
        if (channels != 1 && channels != 2) return error(3);
        return 640;
    }

    static constexpr std::size_t SingleContextOffset = 0x88;
    static constexpr std::size_t MultistreamContextOffset = 0x90;

    int GetAjmContext(const void* state, std::uint32_t* output, std::size_t offset) const {
        if (!state) return error(0);
        if (!output) return 0;
        const auto* field = reinterpret_cast<const void*>(contextAddress(state, offset));
        std::uint32_t id = 0;
        if (!GuestCopyIn_nid_no_patch(&id, field, sizeof(id))) fail("unreadable decoder context");
        if (!GuestCopyOut_nid_no_patch(output, &id, sizeof(id))) fail("unwritable context output");
        return 0;
    }

    int CreateEx(const std::uint32_t* context, void* state, int sampleRate, int channels) {
        if (!context || !state) return error(0);
        if (celtOnly && channels != 1 && channels != 2) return error(3);
        if (sampleRate != 8000 && sampleRate != 12000 && sampleRate != 16000 && sampleRate != 24000 && sampleRate != 48000) return error(2);
        if (channels != 1 && channels != 2) return error(3);
        std::uint32_t contextId = 0;
        if (!GuestCopyIn_nid_no_patch(&contextId, context, sizeof(contextId))) fail("unreadable context");
        context = &contextId;
        std::lock_guard lock(mutex);
        if (!contexts.contains(*context)) fail("unknown context");
        if (decoders.contains(state)) fail("state already owns a decoder");
        auto decoder = std::make_shared<Decoder>();
        decoder->context = *context;
        decoder->channels = channels;
        decoder->sampleRate = sampleRate;
        int error = OPUS_OK;
        decoder->codec.reset(opus_decoder_create(sampleRate, channels, &error));
        if (error == OPUS_ALLOC_FAIL) throw std::bad_alloc();
        if (!decoder->codec || error != OPUS_OK) fail("cannot create libopus decoder");
        registerDecoder(decoders, state, std::move(decoder), SingleContextOffset);
        return 0;
    }

    int Create(void* state, int sampleRate, int channels) {
        if (!state) return error(0);
        std::uint32_t context = 0;
        {
            std::lock_guard lock(mutex);
            if (moduleContext == 0) {
                if (nextContext == 0) fail("context identifiers exhausted");
                moduleContext = nextContext++;
                contexts.emplace(moduleContext, nullptr);
            }
            context = moduleContext;
        }
        return CreateEx(&context, state, sampleRate, channels);
    }

    template <typename Sample>
    int Decode(void* state, const std::uint8_t* data, int bytes, Sample* pcm, int capacity) {
        if (!state) return error(0);
        if (bytes != 0 && !data) return error(6);
        if (bytes < 0) return error(7);
        if (!pcm) return error(8);
        if (capacity < 0) return error(9);
        std::shared_ptr<Decoder> decoderPtr;
        {
            std::lock_guard lock(mutex);
            const auto found = decoders.find(state);
            if (found == decoders.end()) return error(1);
            decoderPtr = found->second;
        }
        auto& decoder = *decoderPtr;
        std::lock_guard decoderLock(decoder.mutex);
        if (decoder.destroyed) return error(1);
        if (decoder.unknownFlag != 0) NotImplemented_nid_no_patch(__func__);
        const int frameBytes = decoder.channels * static_cast<int>(sizeof(Sample));
        const auto decode = [&decoder](const std::uint8_t* packetBytes, int length, Sample* output, int frames) {
            if constexpr (std::is_same_v<Sample, float>) {
                return opus_decode_float(decoder.codec.get(), packetBytes, length, output, frames, 0);
            } else {
                return opus_decode(decoder.codec.get(), packetBytes, length, output, frames, 0);
            }
        };
        int samples;
        auto& decoded = [&]() -> auto& {
            if constexpr (std::is_same_v<Sample, float>) {
                return decoder.floatScratch;
            } else {
                return decoder.int16Scratch;
            }
        }();
        std::vector<std::uint8_t> packet;
        if (bytes == 0) {
            const int plcFrameSamples = decoder.sampleRate / 400;
            opus_int32 lastDuration = 0;
            if (opus_decoder_ctl(decoder.codec.get(), OPUS_GET_LAST_PACKET_DURATION(&lastDuration)) != OPUS_OK) fail("libopus did not report the last packet duration");
            if (lastDuration == 0) lastDuration = decoder.sampleRate / 50;
            const int fittingSamples = capacity / frameBytes;
            samples = std::min(static_cast<int>(lastDuration), fittingSamples);
            samples -= samples % plcFrameSamples;
            if (samples == 0) fail("PCM buffer is too small");
            decoded.resize(static_cast<std::size_t>(samples) * decoder.channels);
            if (!GuestWritable_nid_no_patch(pcm, static_cast<std::size_t>(samples) * static_cast<std::size_t>(frameBytes)))
                GuestFault_nid_no_patch(__func__);
            samples = decode(nullptr, 0, decoded.data(), samples);
            if (samples < 0) fail("libopus rejected the packet loss concealment duration");
        } else {
            std::uint8_t header[2]{};
            const int savedHeaderErrno = errno;
            const bool copiedToc = GuestCopyIn_nid_no_patch(header, data, 1);
            errno = savedHeaderErrno;
            if (!copiedToc) GuestFault_nid_no_patch(__func__);
            if ((header[0] & 0x3) == 0x3 && bytes >= 2) {
                const int savedFrameErrno = errno;
                const bool copiedFrameCount = GuestCopyIn_nid_no_patch(header + 1, data + 1, 1);
                errno = savedFrameErrno;
                if (!copiedFrameCount) GuestFault_nid_no_patch(__func__);
            }
            if (celtOnly && (header[0] >> 3) < 16) fail("SILK and hybrid packets are not implemented");
            samples = opus_packet_get_nb_samples(header, bytes, decoder.sampleRate);
            if (samples <= 0) fail("invalid packet duration");
            const int packetOutputBytes = samples * frameBytes;
            if (capacity < packetOutputBytes) fail("PCM buffer is too small");
            if (!GuestReadable_nid_no_patch(data, static_cast<std::size_t>(bytes))) GuestFault_nid_no_patch(__func__);
            if (!GuestWritable_nid_no_patch(pcm, static_cast<std::size_t>(packetOutputBytes))) GuestFault_nid_no_patch(__func__);
            try {
                packet.resize(static_cast<std::size_t>(bytes));
            } catch (const std::bad_alloc&) {
                throw;
            }
            const int savedErrno = errno;
            const bool copied = GuestCopyIn_nid_no_patch(packet.data(), data, static_cast<std::size_t>(bytes));
            errno = savedErrno;
            if (!copied) GuestFault_nid_no_patch(__func__);
            if (celtOnly && (packet[0] >> 3) < 16) fail("SILK and hybrid packets are not implemented");
            samples = opus_packet_get_nb_samples(packet.data(), bytes, decoder.sampleRate);
            if (samples <= 0) fail("invalid packet duration");
            const int stagedOutputBytes = samples * frameBytes;
            if (capacity < stagedOutputBytes) fail("PCM buffer is too small");
            if (!GuestWritable_nid_no_patch(pcm, static_cast<std::size_t>(stagedOutputBytes))) GuestFault_nid_no_patch(__func__);
            decoded.resize(static_cast<std::size_t>(samples) * decoder.channels);
            const int result = decode(packet.data(), bytes, decoded.data(), samples);
            if (result < 0) fail("libopus rejected the packet");
            if (result != samples) fail("unexpected libopus PCM duration");
        }
        const int outputBytes = samples * frameBytes;
        if (capacity < outputBytes) fail("PCM buffer is too small");
        opus_uint32 range = 0;
        if (opus_decoder_ctl(decoder.codec.get(), OPUS_GET_FINAL_RANGE(&range)) != OPUS_OK) fail("libopus did not report the final range");
        decoder.finalRange = range;
        decoder.decoded = true;
        const int savedErrno = errno;
        const bool copiedOut = GuestCopyOut_nid_no_patch(pcm, decoded.data(), static_cast<std::size_t>(outputBytes));
        errno = savedErrno;
        if (!copiedOut) GuestFault_nid_no_patch(__func__);
        return outputBytes;
    }

    struct CtlArguments {
        std::int32_t value = 0;
        std::int32_t* output = nullptr;
        std::int32_t* second = nullptr;
    };

    template <typename TReadValue, typename TReadPointer>
    static CtlArguments ReadCtlArguments(int request, TReadValue readValue, TReadPointer readPointer) {
        CtlArguments arguments;
        switch (request) {
        case OPUS_SET_GAIN_REQUEST:
        case OPUS_SET_PHASE_INVERSION_DISABLED_REQUEST:
        case OPUS_SET_INBAND_FEC_REQUEST:
        case unknownFlagSet: arguments.value = readValue(); break;
        case OPUS_GET_SAMPLE_RATE_REQUEST:
        case OPUS_GET_FINAL_RANGE_REQUEST:
        case OPUS_GET_GAIN_REQUEST:
        case OPUS_GET_PHASE_INVERSION_DISABLED_REQUEST:
        case OPUS_GET_INBAND_FEC_REQUEST:
        case unknownFlagGet: arguments.output = readPointer(); break;
        case -1:
            arguments.output = readPointer();
            arguments.second = readPointer();
            break;
        }
        return arguments;
    }

    int Ctl(void* state, int request, const CtlArguments& arguments) {
        if (!state) return error(0);
        std::shared_ptr<Decoder> decoderPtr;
        {
            std::lock_guard lock(mutex);
            const auto found = decoders.find(state);
            if (found == decoders.end()) return error(1);
            decoderPtr = found->second;
        }
        auto& decoder = *decoderPtr;
        std::lock_guard decoderLock(decoder.mutex);
        if (decoder.destroyed) return error(1);
        const auto value = arguments.value;
        auto* output = arguments.output;
        const auto get = [&](std::int32_t current) {
            if (!output || !GuestWritable_nid_no_patch(output, sizeof(*output)) ||
                !GuestCopyOut_nid_no_patch(output, &current, sizeof(current)))
                return error(13);
            return 0;
        };
        switch (request) {
        case OPUS_RESET_STATE:
            decoder.inbandFec = 0;
            decoder.gain = 0;
            decoder.unknownFlag = 0;
            decoder.phaseInversionDisabled = 0;
            if (opus_decoder_ctl(decoder.codec.get(), OPUS_RESET_STATE) != OPUS_OK) fail("libopus did not reset");
            apply(decoder);
            return 0;
        case OPUS_GET_SAMPLE_RATE_REQUEST: return get(decoder.sampleRate);
        case OPUS_GET_FINAL_RANGE_REQUEST: return get(static_cast<std::int32_t>(decoder.finalRange));
        case OPUS_SET_GAIN_REQUEST:
            if (value < -32768 || value > 32767) return error(12);
            decoder.gain = value;
            apply(decoder);
            return 0;
        case OPUS_GET_GAIN_REQUEST: return get(decoder.gain);
        case OPUS_SET_PHASE_INVERSION_DISABLED_REQUEST:
            if (static_cast<std::uint32_t>(value) > 1) return error(celtOnly ? 17 : 27);
            decoder.phaseInversionDisabled = value;
            apply(decoder);
            return 0;
        case OPUS_GET_PHASE_INVERSION_DISABLED_REQUEST: return get(decoder.phaseInversionDisabled);
        case -1: {
            auto* second = arguments.second;
            if (!output || !second) return error(13);
            if (decoder.decoded) NotImplemented_nid_no_patch(__func__);
            if (!GuestWritable_nid_no_patch(output, sizeof(*output)) ||
                !GuestWritable_nid_no_patch(second, sizeof(*second)))
                return error(13);
            const std::int32_t zero = 0;
            if (!GuestCopyOut_nid_no_patch(output, &zero, sizeof(zero)) ||
                !GuestCopyOut_nid_no_patch(second, &zero, sizeof(zero)))
                return error(13);
            return 0;
        }
        }
        if (!celtOnly) {
            switch (request) {
            case OPUS_SET_INBAND_FEC_REQUEST:
                if (static_cast<std::uint32_t>(value) > 1) return error(16);
                decoder.inbandFec = value;
                return 0;
            case OPUS_GET_INBAND_FEC_REQUEST: return get(decoder.inbandFec);
            case unknownFlagSet:
                if (static_cast<std::uint32_t>(value) > 1) return error(17);
                decoder.unknownFlag = value;
                return 0;
            case unknownFlagGet: return get(decoder.unknownFlag);
            }
        }
        return error(14);
    }

    int Destroy(void* state) {
        if (!state) return error(0);
        std::shared_ptr<Decoder> decoder;
        {
            std::lock_guard lock(mutex);
            const auto found = decoders.find(state);
            if (found == decoders.end()) return error(1);
            decoder = std::move(found->second);
            decoders.erase(found);
        }
        std::lock_guard decoderLock(decoder->mutex);
        decoder->destroyed = true;
        return 0;
    }

    int CreateMultistreamEx(const std::uint32_t* context, void* state, int sampleRate, int channels, std::uint32_t mappingFamily, int streams, int coupledStreams, const std::uint8_t* mapping) {
        if (!context || !state) return error(0);
        if (sampleRate != 8000 && sampleRate != 12000 && sampleRate != 16000 && sampleRate != 24000 && sampleRate != 48000) return error(2);
        if (channels < 1 || channels > 12) return error(3);
        if (streams < 1 || streams > 12) return error(0x16);
        if (coupledStreams < 0 || coupledStreams > streams) return error(0x17);
        if (streams + coupledStreams > 12) return error(3);
        std::array<std::uint8_t, 12> table{0, 1};
        if (const int result = readChannelMapping(channels, mappingFamily, streams, coupledStreams, mapping, table)) return result;
        std::uint32_t contextId = 0;
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&contextId, context, sizeof(contextId));
        errno = savedErrno;
        if (!copied) return error(0);
        std::lock_guard lock(mutex);
        if (!contexts.contains(contextId)) fail("unknown context");
        if (multistreamDecoders.contains(state)) fail("state already owns a decoder");
        auto decoder = std::make_shared<MultistreamDecoder>();
        decoder->context = contextId;
        decoder->channels = channels;
        decoder->sampleRate = sampleRate;
        int opusError = OPUS_OK;
        decoder->codec.reset(opus_multistream_decoder_create(sampleRate, channels, streams, coupledStreams, table.data(), &opusError));
        if (opusError == OPUS_ALLOC_FAIL) throw std::bad_alloc();
        if (!decoder->codec || opusError != OPUS_OK) fail("cannot create libopus multistream decoder");
        registerDecoder(multistreamDecoders, state, std::move(decoder), MultistreamContextOffset);
        return 0;
    }

    int CreateMultistream(void* state, int sampleRate, int channels, std::uint32_t mappingFamily, int streams, int coupledStreams, const std::uint8_t* mapping) {
        if (!state) return error(0);
        if (sampleRate != 8000 && sampleRate != 12000 && sampleRate != 16000 && sampleRate != 24000 && sampleRate != 48000) return error(2);
        if (channels < 1 || channels > 12) return error(3);
        if (streams < 1 || streams > 12) return error(0x16);
        if (coupledStreams < 0 || coupledStreams > streams) return error(0x17);
        if (streams + coupledStreams > 12) return error(3);
        std::uint32_t contextId = 0;
        {
            std::lock_guard lock(mutex);
            if (moduleContext == 0) {
                if (nextContext == 0) fail("context identifiers exhausted");
                moduleContext = nextContext++;
                contexts.emplace(moduleContext, nullptr);
            }
            contextId = moduleContext;
        }
        return CreateMultistreamEx(&contextId, state, sampleRate, channels, mappingFamily, streams, coupledStreams, mapping);
    }

    int DecodeMultistream(void* state, const void* data, std::uint32_t bytes, void* pcm, int capacity, bool asFloat) {
        if (!state) return error(0);
        if (bytes != 0 && !data) return error(6);
        if (bytes > 0x1f4bu) return error(7);
        if (!pcm) return error(8);
        if (capacity <= 0) return error(9);
        std::array<std::uint8_t, 0x1f4bu> packet;
        if (bytes != 0) {
            const int savedErrno = errno;
            const bool copied = GuestCopyIn_nid_no_patch(packet.data(), data, bytes);
            errno = savedErrno;
            if (!copied) return error(6);
        }
        const std::shared_ptr<MultistreamDecoder> decoderPtr = AcquireMultistream(state);
        if (!decoderPtr) return error(1);
        auto& decoder = *decoderPtr;
        std::lock_guard decoderLock(decoder.mutex);
        if (decoder.destroyed) return error(1);
        if (decoder.unknownFlag != 0) NotImplemented_nid_no_patch(__func__);
        const int sampleBytes = asFloat ? static_cast<int>(sizeof(float)) : static_cast<int>(sizeof(std::int16_t));
        const int frameBytes = decoder.channels * sampleBytes;
        const int maxFrameSamples = capacity / frameBytes;
        if (maxFrameSamples <= 0) fail("PCM buffer is too small");
        int samples = 0;
        if (bytes == 0) {
            const int plcFrameSamples = decoder.sampleRate / 400;
            opus_int32 lastDuration = 0;
            if (opus_multistream_decoder_ctl(decoder.codec.get(), OPUS_GET_LAST_PACKET_DURATION(&lastDuration)) != OPUS_OK) fail("libopus did not report the last packet duration");
            if (lastDuration == 0) lastDuration = decoder.sampleRate / 50;
            samples = std::min(static_cast<int>(lastDuration), maxFrameSamples);
            samples -= samples % plcFrameSamples;
            if (samples == 0) fail("PCM buffer is too small");
        } else {
            const int maxOpusFrameSamples = (decoder.sampleRate / 25) * 3;
            samples = std::min(maxFrameSamples, maxOpusFrameSamples);
        }
        int decodedSamples = 0;
        const auto requiredSamples = static_cast<std::size_t>(samples) * static_cast<std::size_t>(decoder.channels);
        const void* outputPtr = nullptr;
        if (asFloat) {
            if (decoder.floatScratch.size() < requiredSamples) decoder.floatScratch.resize(requiredSamples);
            decodedSamples = opus_multistream_decode_float(
                decoder.codec.get(), bytes == 0 ? nullptr : packet.data(), static_cast<opus_int32>(bytes), decoder.floatScratch.data(), samples, 0);
            if (decodedSamples < 0) fail("libopus rejected the multistream packet");
            outputPtr = decoder.floatScratch.data();
        } else {
            if (decoder.int16Scratch.size() < requiredSamples) decoder.int16Scratch.resize(requiredSamples);
            decodedSamples = opus_multistream_decode(
                decoder.codec.get(), bytes == 0 ? nullptr : packet.data(), static_cast<opus_int32>(bytes), decoder.int16Scratch.data(), samples, 0);
            if (decodedSamples < 0) fail("libopus rejected the multistream packet");
            outputPtr = decoder.int16Scratch.data();
        }
        const std::size_t outBytes = static_cast<std::size_t>(decodedSamples) * static_cast<std::size_t>(frameBytes);
        opus_uint32 range = 0;
        if (opus_multistream_decoder_ctl(decoder.codec.get(), OPUS_GET_FINAL_RANGE(&range)) != OPUS_OK) fail("libopus did not report the final range");
        decoder.finalRange = range;
        decoder.decoded = true;
        const int savedErrno = errno;
        const bool copiedOut = GuestCopyOut_nid_no_patch(pcm, outputPtr, outBytes);
        errno = savedErrno;
        if (!copiedOut) return error(8);
        return static_cast<int>(outBytes);
    }

    int CtlMultistream(void* state, int request, const CtlArguments& arguments) {
        if (!state) return error(0);
        const std::shared_ptr<MultistreamDecoder> decoderPtr = AcquireMultistream(state);
        if (!decoderPtr) return error(1);
        auto& decoder = *decoderPtr;
        std::lock_guard decoderLock(decoder.mutex);
        if (decoder.destroyed) return error(1);
        const auto value = arguments.value;
        auto* output = arguments.output;
        const auto get = [&](std::int32_t current) {
            if (!output) return error(13);
            const int savedErrno = errno;
            const bool copied = GuestCopyOut_nid_no_patch(output, &current, sizeof(current));
            errno = savedErrno;
            return copied ? 0 : error(13);
        };
        switch (request) {
        case OPUS_RESET_STATE:
            decoder.inbandFec = 0;
            decoder.gain = 0;
            decoder.unknownFlag = 0;
            decoder.phaseInversionDisabled = 0;
            decoder.finalRange = 0;
            if (opus_multistream_decoder_ctl(decoder.codec.get(), OPUS_RESET_STATE) != OPUS_OK) fail("libopus did not reset");
            applyMultistream(decoder);
            return 0;
        case OPUS_GET_SAMPLE_RATE_REQUEST: return get(decoder.sampleRate);
        case OPUS_GET_FINAL_RANGE_REQUEST: return get(static_cast<std::int32_t>(decoder.finalRange));
        case OPUS_SET_GAIN_REQUEST:
            if (value < -32768 || value > 32767) return error(12);
            decoder.gain = value;
            applyMultistream(decoder);
            return 0;
        case OPUS_GET_GAIN_REQUEST: return get(decoder.gain);
        case OPUS_SET_PHASE_INVERSION_DISABLED_REQUEST:
            if (static_cast<std::uint32_t>(value) > 1) return error(27);
            decoder.phaseInversionDisabled = value;
            applyMultistream(decoder);
            return 0;
        case OPUS_GET_PHASE_INVERSION_DISABLED_REQUEST: return get(decoder.phaseInversionDisabled);
        case OPUS_SET_INBAND_FEC_REQUEST:
            if (static_cast<std::uint32_t>(value) > 1) return error(16);
            decoder.inbandFec = value;
            return 0;
        case OPUS_GET_INBAND_FEC_REQUEST: return get(decoder.inbandFec);
        case unknownFlagSet:
            if (static_cast<std::uint32_t>(value) > 1) return error(17);
            decoder.unknownFlag = value;
            return 0;
        case unknownFlagGet: return get(decoder.unknownFlag);
        case -1: {
            auto* second = arguments.second;
            if (!output || !second) return error(13);
            if (decoder.decoded) NotImplemented_nid_no_patch(__func__);
            const std::int32_t zero = 0;
            const int savedErrno = errno;
            const bool ok = GuestCopyOut_nid_no_patch(output, &zero, sizeof(zero)) && GuestCopyOut_nid_no_patch(second, &zero, sizeof(zero));
            errno = savedErrno;
            return ok ? 0 : error(13);
        }
        }
        return error(14);
    }

    int DestroyMultistream(void* state) {
        if (!state) return error(0);
        std::shared_ptr<MultistreamDecoder> decoder;
        {
            std::lock_guard lock(mutex);
            const auto found = multistreamDecoders.find(state);
            if (found == multistreamDecoders.end() || found->second->destroying) return error(1);
            found->second->destroying = true;
            decoder = found->second;
        }
        {
            std::lock_guard decoderLock(decoder->mutex);
            decoder->destroyed = true;
        }
        {
            std::lock_guard lock(mutex);
            const auto found = multistreamDecoders.find(state);
            if (found != multistreamDecoders.end() && found->second == decoder) multistreamDecoders.erase(found);
        }
        return 0;
    }

    int CancelMultistream(void* state) {
        if (!state) return error(0);
        std::lock_guard lock(mutex);
        const auto found = multistreamDecoders.find(state);
        if (found == multistreamDecoders.end() || found->second->destroying) return error(1);
        return 0;
    }

private:
    int readChannelMapping(int channels, std::uint32_t family, int streams, int coupledStreams, const std::uint8_t* mapping, std::array<std::uint8_t, 12>& table) const {
        constexpr std::uint8_t silentChannel = 255;
        const bool monoOrStereo = channels <= 2 && streams == 1 && coupledStreams == channels - 1;
        const bool supported = family == 0 ? monoOrStereo : mapping && (family == 1 ? channels <= 8 : family == 255);
        if (!supported) NotImplemented_nid_no_patch(__func__);
        if (mapping) {
            const int savedErrno = errno;
            const bool copied = GuestCopyIn_nid_no_patch(table.data(), mapping, static_cast<std::size_t>(channels));
            errno = savedErrno;
            if (!copied) GuestFault_nid_no_patch(__func__);
        }
        const bool valid = std::all_of(table.begin(), table.begin() + channels, [&](std::uint8_t source) { return source < streams + coupledStreams || source == silentChannel; });
        return valid ? 0 : error(0x18);
    }

    std::uintptr_t contextAddress(const void* state, std::size_t offset) const {
        const auto base = reinterpret_cast<std::uintptr_t>(state);
        if (base > UINTPTR_MAX - offset) fail("invalid context address");
        return base + offset;
    }

    template <typename TRegistry>
    void registerDecoder(TRegistry& registry, void* state, typename TRegistry::mapped_type decoder, std::size_t offset) {
        const auto entry = registry.emplace(state, std::move(decoder)).first;
        if (celtOnly) return;
        try {
            auto* field = reinterpret_cast<void*>(contextAddress(state, offset));
            const auto id = entry->second->context;
            if (!GuestWritable_nid_no_patch(field, sizeof(id)) || !GuestCopyOut_nid_no_patch(field, &id, sizeof(id)))
                fail("unwritable decoder context");
        } catch (...) {
            registry.erase(entry);
            throw;
        }
    }

    struct Decoder {
        std::uint32_t context;
        int channels;
        int sampleRate;
        std::mutex mutex;
        std::unique_ptr<OpusDecoder, void (*)(OpusDecoder*)> codec{nullptr, opus_decoder_destroy};
        std::vector<std::int16_t> int16Scratch;
        std::vector<float> floatScratch;
        std::uint32_t finalRange = 0;
        bool decoded = false;
        bool destroyed = false;
        std::int32_t inbandFec = 0;
        std::int32_t gain = 0;
        std::int32_t unknownFlag = 0;
        std::int32_t phaseInversionDisabled = 0;
    };

    struct MultistreamDecoder {
        std::uint32_t context;
        int channels;
        int sampleRate;
        std::mutex mutex;
        std::unique_ptr<OpusMSDecoder, void (*)(OpusMSDecoder*)> codec{nullptr, opus_multistream_decoder_destroy};
        std::vector<std::int16_t> int16Scratch;
        std::vector<float> floatScratch;
        std::uint32_t finalRange = 0;
        bool decoded = false;
        bool destroying = false;
        bool destroyed = false;
        std::int32_t inbandFec = 0;
        std::int32_t gain = 0;
        std::int32_t unknownFlag = 0;
        std::int32_t phaseInversionDisabled = 0;
    };

    std::shared_ptr<MultistreamDecoder> AcquireMultistream(void* state) {
        std::lock_guard lock(mutex);
        const auto found = multistreamDecoders.find(state);
        return (found == multistreamDecoders.end() || found->second->destroying) ? nullptr : found->second;
    }

    static constexpr int unknownFlagSet = 4050;
    static constexpr int unknownFlagGet = 4051;

    const char* name;
    bool celtOnly;
    std::mutex mutex;
    std::unordered_map<std::uint32_t, std::uint32_t*> contexts;
    std::unordered_map<void*, std::shared_ptr<Decoder>> decoders;
    std::unordered_map<void*, std::shared_ptr<MultistreamDecoder>> multistreamDecoders;
    std::uint32_t nextContext = 1;
    std::uint32_t moduleContext = 0;

    int error(std::uint32_t offset) const {
        return static_cast<int>((celtOnly ? 0x81400000u : 0x81740000u) + offset);
    }

    void apply(Decoder& decoder) const {
        if (opus_decoder_ctl(decoder.codec.get(), OPUS_SET_GAIN(decoder.gain)) != OPUS_OK ||
            opus_decoder_ctl(decoder.codec.get(), OPUS_SET_PHASE_INVERSION_DISABLED(decoder.phaseInversionDisabled)) != OPUS_OK)
            fail("libopus rejected a decoder setting");
    }

    void applyMultistream(MultistreamDecoder& decoder) const {
        if (opus_multistream_decoder_ctl(decoder.codec.get(), OPUS_SET_GAIN(decoder.gain)) != OPUS_OK ||
            opus_multistream_decoder_ctl(decoder.codec.get(), OPUS_SET_PHASE_INVERSION_DISABLED(decoder.phaseInversionDisabled)) != OPUS_OK)
            fail("libopus rejected a multistream decoder setting");
    }

    [[noreturn]] void fail(const char* message) const {
        throw std::runtime_error(std::string(name) + ": " + message);
    }
};

} // namespace

#endif
