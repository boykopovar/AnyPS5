#include "prx/libSceOpusCeltDec/libSceOpusCeltDec.hpp"
#include "prx/libSceOpusDec/libSceOpusDec.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

#include <opus.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef far
#undef near
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool value) { if (!value) std::abort(); }

using Ctl = int (APS5_VABI*)(void*, int, ...);

struct Api {
    bool celt;
    std::uint32_t errorBase;
    int (APS5_VABI* initialize)(std::uint32_t*);
    int (APS5_VABI* terminate)(const std::uint32_t*);
    int (APS5_VABI* createEx)(const std::uint32_t*, void*, int, int);
    int (APS5_VABI* decode)(void*, const std::uint8_t*, int, std::int16_t*, int);
    Ctl ctl;
    int (APS5_VABI* destroy)(void*);
    int error(std::uint32_t offset) const { return static_cast<int>(errorBase + offset); }
};

std::vector<std::vector<std::uint8_t>> Packets(int count) {
    int error = 0;
    std::unique_ptr<OpusEncoder, void (*)(OpusEncoder*)> encoder(opus_encoder_create(48000, 2, OPUS_APPLICATION_RESTRICTED_LOWDELAY, &error), opus_encoder_destroy);
    Require(encoder && error == OPUS_OK);
    Require(opus_encoder_ctl(encoder.get(), OPUS_SET_BITRATE(24000)) == OPUS_OK);
    std::vector<std::vector<std::uint8_t>> packets;
    std::array<std::int16_t, 960 * 2> pcm{};
    for (int frame = 0; frame < count; ++frame) {
        for (int i = 0; i < 960; ++i) {
            const double t = (frame * 960 + i) / 48000.0;
            pcm[i * 2] = static_cast<std::int16_t>(9000 * std::sin(2 * 3.14159265 * 440 * t));
            pcm[i * 2 + 1] = static_cast<std::int16_t>(9000 * std::sin(2 * 3.14159265 * 440 * t + 2.5));
        }
        std::array<std::uint8_t, 1500> packet{};
        const int bytes = opus_encode(encoder.get(), pcm.data(), 960, packet.data(), packet.size());
        Require(bytes > 1 && (packet[0] >> 3) >= 16);
        packets.emplace_back(packet.begin(), packet.begin() + bytes);
    }
    return packets;
}

struct Reference {
    std::unique_ptr<OpusDecoder, void (*)(OpusDecoder*)> decoder{nullptr, opus_decoder_destroy};
    explicit Reference(int rate) {
        int error = 0;
        decoder.reset(opus_decoder_create(rate, 2, &error));
        Require(decoder && error == OPUS_OK);
    }
    std::vector<std::int16_t> Decode(const std::vector<std::uint8_t>& packet, opus_uint32* range) {
        std::vector<std::int16_t> pcm(5760 * 2);
        const int samples = opus_decode(decoder.get(), packet.data(), static_cast<int>(packet.size()), pcm.data(), 5760, 0);
        Require(samples > 0);
        pcm.resize(static_cast<std::size_t>(samples) * 2);
        Require(opus_decoder_ctl(decoder.get(), OPUS_GET_FINAL_RANGE(range)) == OPUS_OK);
        return pcm;
    }
};

std::vector<std::int16_t> Decode(const Api& api, void* state, const std::vector<std::uint8_t>& packet, int samples) {
    std::vector<std::int16_t> pcm(static_cast<std::size_t>(samples) * 2);
    Require(api.decode(state, packet.data(), static_cast<int>(packet.size()), pcm.data(), samples * 4) == samples * 4);
    return pcm;
}

std::int32_t Get(const Api& api, void* state, int request) {
    std::int32_t value = 0x5A5A5A5A;
    Require(api.ctl(state, request, &value) == 0);
    return value;
}

void RequireRequests(const Api& api) {
    std::uint32_t context = 0;
    Require(api.initialize(&context) == 0);
    std::array<std::uint8_t, 640> state{}, unknown{};
    Require(api.createEx(&context, state.data(), 24000, 2) == 0);
    std::int32_t value = 0;
    Require(api.ctl(nullptr, OPUS_GET_GAIN_REQUEST, &value) == api.error(0));
    Require(api.ctl(unknown.data(), OPUS_GET_GAIN_REQUEST, &value) == api.error(1));
    for (int request : {-2, 0, 4000, 4011, 4014, 4027, 4030, 4032, 4033, 4035, 4044, 4048, 4049, 4052, 4100, 5000, std::numeric_limits<int>::min()})
        Require(api.ctl(state.data(), request, &value) == api.error(14));
    for (int request : {0, 4100, -2}) Require(api.ctl(state.data(), request) == api.error(14));
    if (api.celt)
        for (int request : {OPUS_SET_INBAND_FEC_REQUEST, OPUS_GET_INBAND_FEC_REQUEST, 4050, 4051})
            Require(api.ctl(state.data(), request, &value) == api.error(14));
    for (int request : {OPUS_GET_SAMPLE_RATE_REQUEST, OPUS_GET_FINAL_RANGE_REQUEST, OPUS_GET_GAIN_REQUEST, OPUS_GET_PHASE_INVERSION_DISABLED_REQUEST})
        Require(api.ctl(state.data(), request, static_cast<std::int32_t*>(nullptr)) == api.error(13));
    if (!api.celt)
        for (int request : {OPUS_GET_INBAND_FEC_REQUEST, 4051})
            Require(api.ctl(state.data(), request, static_cast<std::int32_t*>(nullptr)) == api.error(13));
    std::int32_t first = 0, second = 0;
    Require(api.ctl(state.data(), -1, &first, static_cast<std::int32_t*>(nullptr)) == api.error(13));
    Require(api.ctl(state.data(), -1, static_cast<std::int32_t*>(nullptr), &second) == api.error(13));
    first = second = 0x5A5A5A5A;
    Require(api.ctl(state.data(), -1, &first, &second) == 0 && first == 0 && second == 0);

    Require(Get(api, state.data(), OPUS_GET_SAMPLE_RATE_REQUEST) == 24000);
    Require(Get(api, state.data(), OPUS_GET_FINAL_RANGE_REQUEST) == 0);
    Require(Get(api, state.data(), OPUS_GET_GAIN_REQUEST) == 0);
    for (int gain : {32768, -32769, 0x10000, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()})
        Require(api.ctl(state.data(), OPUS_SET_GAIN_REQUEST, gain) == api.error(12));
    for (int gain : {-32768, 32767, -300})
        Require(api.ctl(state.data(), OPUS_SET_GAIN_REQUEST, gain) == 0 && Get(api, state.data(), OPUS_GET_GAIN_REQUEST) == gain);
    for (int flag : {2, -1, std::numeric_limits<int>::max()})
        Require(api.ctl(state.data(), OPUS_SET_PHASE_INVERSION_DISABLED_REQUEST, flag) == api.error(api.celt ? 17 : 27));
    Require(api.ctl(state.data(), OPUS_SET_PHASE_INVERSION_DISABLED_REQUEST, 1) == 0);
    Require(Get(api, state.data(), OPUS_GET_PHASE_INVERSION_DISABLED_REQUEST) == 1);
    if (!api.celt) {
        Require(api.ctl(state.data(), OPUS_SET_INBAND_FEC_REQUEST, 2) == api.error(16));
        Require(api.ctl(state.data(), OPUS_SET_INBAND_FEC_REQUEST, 1) == 0 && Get(api, state.data(), OPUS_GET_INBAND_FEC_REQUEST) == 1);
        for (int flag : {2, -1})
            Require(api.ctl(state.data(), 4050, flag) == api.error(17));
        Require(api.ctl(state.data(), 4050, 0) == 0 && Get(api, state.data(), 4051) == 0);
        Require(api.ctl(state.data(), 4050, 1) == 0 && Get(api, state.data(), 4051) == 1);
    }
    Require(api.ctl(state.data(), OPUS_RESET_STATE) == 0);
    Require(Get(api, state.data(), OPUS_GET_GAIN_REQUEST) == 0 && Get(api, state.data(), OPUS_GET_PHASE_INVERSION_DISABLED_REQUEST) == 0);
    Require(Get(api, state.data(), OPUS_GET_SAMPLE_RATE_REQUEST) == 24000);
    if (!api.celt) Require(Get(api, state.data(), OPUS_GET_INBAND_FEC_REQUEST) == 0 && Get(api, state.data(), 4051) == 0);
    Require(api.destroy(state.data()) == 0);
    Require(api.terminate(&context) == 0);
}

std::size_t PageBytes() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long page = sysconf(_SC_PAGESIZE);
    Require(page > 0);
    return static_cast<std::size_t>(page);
#endif
}

std::uint8_t* MapPages(std::size_t bytes) {
#ifdef _WIN32
    return static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
    void* memory = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return memory == MAP_FAILED ? nullptr : static_cast<std::uint8_t*>(memory);
#endif
}

void UnmapPages(std::uint8_t* memory, std::size_t bytes) {
#ifdef _WIN32
    (void)bytes;
    VirtualFree(memory, 0, MEM_RELEASE);
#else
    munmap(memory, bytes);
#endif
}

bool ProtectReadOnly(std::uint8_t* memory, std::size_t bytes) {
#ifdef _WIN32
    DWORD previous = 0;
    return VirtualProtect(memory, bytes, PAGE_READONLY, &previous) != 0;
#else
    return mprotect(memory, bytes, PROT_READ) == 0;
#endif
}

bool UnmapSecondPage(std::uint8_t* memory, std::size_t page) {
#ifdef _WIN32
    return VirtualFree(memory + page, page, MEM_DECOMMIT) != 0;
#else
    return munmap(memory + page, page) == 0;
#endif
}

void RequireOutputPointers(const Api& api, const std::vector<std::uint8_t>& packet) {
    std::uint32_t context = 0;
    Require(api.initialize(&context) == 0);
    std::array<std::uint8_t, 640> state{};
    Require(api.createEx(&context, state.data(), 48000, 2) == 0);
    Require(api.ctl(state.data(), OPUS_SET_GAIN_REQUEST, -300) == 0);
    Require(api.ctl(state.data(), OPUS_SET_PHASE_INVERSION_DISABLED_REQUEST, 1) == 0);
    if (!api.celt) {
        Require(api.ctl(state.data(), OPUS_SET_INBAND_FEC_REQUEST, 1) == 0);
        Require(api.ctl(state.data(), 4050, 1) == 0);
    }

    auto* unmapped = reinterpret_cast<std::int32_t*>(0x10);
    auto* wraparound = reinterpret_cast<std::int32_t*>(std::numeric_limits<std::uintptr_t>::max() - 1);
    const std::size_t page = PageBytes();
    Require(page >= sizeof(std::int32_t) * 2);

    std::vector<int> getRequests{
        OPUS_GET_SAMPLE_RATE_REQUEST,
        OPUS_GET_FINAL_RANGE_REQUEST,
        OPUS_GET_GAIN_REQUEST,
        OPUS_GET_PHASE_INVERSION_DISABLED_REQUEST,
    };
    if (!api.celt) {
        getRequests.push_back(OPUS_GET_INBAND_FEC_REQUEST);
        getRequests.push_back(4051);
    }

    std::uint8_t* readOnly = MapPages(page);
    Require(readOnly != nullptr);
    std::memset(readOnly, 0x5a, page);
    Require(ProtectReadOnly(readOnly, page));

    std::uint8_t* partial = MapPages(page * 2);
    Require(partial != nullptr);
    std::memset(partial, 0x5a, page);
    Require(UnmapSecondPage(partial, page));
    auto* partialStraddle = reinterpret_cast<std::int32_t*>(partial + page - 2);

    std::uint8_t* mixed = MapPages(page * 2);
    Require(mixed != nullptr);
    std::memset(mixed, 0x5a, page * 2);
    Require(ProtectReadOnly(mixed + page, page));
    auto* mixedStraddle = reinterpret_cast<std::int32_t*>(mixed + page - 2);

    std::uint8_t* writableTwo = MapPages(page * 2);
    Require(writableTwo != nullptr);
    std::memset(writableTwo, 0x5a, page * 2);
    auto* mappedStraddle = reinterpret_cast<std::int32_t*>(writableTwo + page - 2);

    for (int request : getRequests) {
        errno = 71;
        Require(api.ctl(state.data(), request, unmapped) == api.error(13) && errno == 71);
        errno = 71;
        Require(api.ctl(state.data(), request, wraparound) == api.error(13) && errno == 71);
        errno = 71;
        Require(api.ctl(state.data(), request, reinterpret_cast<std::int32_t*>(readOnly)) == api.error(13) && errno == 71);
        Require(readOnly[0] == 0x5a && readOnly[1] == 0x5a && readOnly[2] == 0x5a && readOnly[3] == 0x5a);
        errno = 71;
        Require(api.ctl(state.data(), request, partialStraddle) == api.error(13) && errno == 71);
        Require(partial[page - 2] == 0x5a && partial[page - 1] == 0x5a);
        errno = 71;
        Require(api.ctl(state.data(), request, mixedStraddle) == api.error(13) && errno == 71);
        Require(mixed[page - 2] == 0x5a && mixed[page - 1] == 0x5a && mixed[page] == 0x5a && mixed[page + 1] == 0x5a);
    }

    Require(api.ctl(state.data(), OPUS_GET_SAMPLE_RATE_REQUEST, mappedStraddle) == 0);
    std::int32_t sampleRate = 0;
    std::memcpy(&sampleRate, mappedStraddle, sizeof(sampleRate));
    Require(sampleRate == 48000);
    Require(writableTwo[page - 3] == 0x5a && writableTwo[page + 2] == 0x5a);

    std::int32_t sentinel = 0x5a5a5a5a;
    errno = 71;
    Require(api.ctl(state.data(), -1, unmapped, &sentinel) == api.error(13) && errno == 71 && sentinel == 0x5a5a5a5a);
    errno = 71;
    Require(api.ctl(state.data(), -1, &sentinel, unmapped) == api.error(13) && errno == 71 && sentinel == 0x5a5a5a5a);
    errno = 71;
    Require(api.ctl(state.data(), -1, wraparound, &sentinel) == api.error(13) && errno == 71 && sentinel == 0x5a5a5a5a);
    errno = 71;
    Require(api.ctl(state.data(), -1, &sentinel, wraparound) == api.error(13) && errno == 71 && sentinel == 0x5a5a5a5a);
    errno = 71;
    Require(api.ctl(state.data(), -1, reinterpret_cast<std::int32_t*>(readOnly), &sentinel) == api.error(13) && errno == 71 && sentinel == 0x5a5a5a5a);
    Require(readOnly[0] == 0x5a && readOnly[1] == 0x5a && readOnly[2] == 0x5a && readOnly[3] == 0x5a);
    errno = 71;
    Require(api.ctl(state.data(), -1, &sentinel, reinterpret_cast<std::int32_t*>(readOnly)) == api.error(13) && errno == 71 && sentinel == 0x5a5a5a5a);
    Require(readOnly[0] == 0x5a && readOnly[1] == 0x5a && readOnly[2] == 0x5a && readOnly[3] == 0x5a);
    errno = 71;
    Require(api.ctl(state.data(), -1, partialStraddle, &sentinel) == api.error(13) && errno == 71 && sentinel == 0x5a5a5a5a);
    Require(partial[page - 2] == 0x5a && partial[page - 1] == 0x5a);
    errno = 71;
    Require(api.ctl(state.data(), -1, &sentinel, partialStraddle) == api.error(13) && errno == 71 && sentinel == 0x5a5a5a5a);
    Require(partial[page - 2] == 0x5a && partial[page - 1] == 0x5a);
    errno = 71;
    Require(api.ctl(state.data(), -1, mixedStraddle, &sentinel) == api.error(13) && errno == 71 && sentinel == 0x5a5a5a5a);
    Require(mixed[page - 2] == 0x5a && mixed[page - 1] == 0x5a && mixed[page] == 0x5a && mixed[page + 1] == 0x5a);
    errno = 71;
    Require(api.ctl(state.data(), -1, &sentinel, mixedStraddle) == api.error(13) && errno == 71 && sentinel == 0x5a5a5a5a);
    Require(mixed[page - 2] == 0x5a && mixed[page - 1] == 0x5a && mixed[page] == 0x5a && mixed[page + 1] == 0x5a);

    std::int32_t aliased = 0x5a5a5a5a;
    Require(api.ctl(state.data(), -1, &aliased, &aliased) == 0 && aliased == 0);
    std::int32_t zero = 123;
    std::memcpy(mappedStraddle, &zero, sizeof(zero));
    Require(api.ctl(state.data(), -1, mappedStraddle, &zero) == 0 && zero == 0);
    std::memcpy(&zero, mappedStraddle, sizeof(zero));
    Require(zero == 0);
    Require(writableTwo[page - 3] == 0x5a && writableTwo[page + 2] == 0x5a);

    if (!api.celt) Require(api.ctl(state.data(), 4050, 0) == 0);
    std::vector<std::int16_t> pcm(960 * 2);
    Require(api.decode(state.data(), packet.data(), static_cast<int>(packet.size()), pcm.data(), 960 * 4) == 960 * 4);
    const std::int32_t range = Get(api, state.data(), OPUS_GET_FINAL_RANGE_REQUEST);
    Require(range != 0);
    Require(api.ctl(state.data(), OPUS_GET_FINAL_RANGE_REQUEST, mappedStraddle) == 0);
    std::int32_t straddledRange = 0;
    std::memcpy(&straddledRange, mappedStraddle, sizeof(straddledRange));
    Require(straddledRange == range);
    bool threwAfterDecode = false;
    try {
        api.ctl(state.data(), -1, unmapped, &sentinel);
    } catch (const std::runtime_error&) {
        threwAfterDecode = true;
    }
    Require(threwAfterDecode && sentinel == 0x5a5a5a5a);

    UnmapPages(writableTwo, page * 2);
    UnmapPages(mixed, page * 2);
    UnmapPages(partial, page);
    UnmapPages(readOnly, page);

    Require(Get(api, state.data(), OPUS_GET_SAMPLE_RATE_REQUEST) == 48000);
    Require(Get(api, state.data(), OPUS_GET_GAIN_REQUEST) == -300);
    Require(Get(api, state.data(), OPUS_GET_PHASE_INVERSION_DISABLED_REQUEST) == 1);
    if (!api.celt) {
        Require(Get(api, state.data(), OPUS_GET_INBAND_FEC_REQUEST) == 1);
        Require(Get(api, state.data(), 4051) == 0);
    }
    Require(api.destroy(state.data()) == 0);
    Require(api.terminate(&context) == 0);
}

void RequireDecoding(const Api& api, const std::vector<std::vector<std::uint8_t>>& packets) {
    std::uint32_t context = 0;
    Require(api.initialize(&context) == 0);
    std::array<std::uint8_t, 640> state{};
    Require(api.createEx(&context, state.data(), 48000, 2) == 0);
    Reference reference(48000);
    opus_uint32 range = 0;
    bool gainChanged = false;
    for (std::size_t index = 0; index < 4; ++index) {
        const auto expected = reference.Decode(packets[index], &range);
        const auto plain = Decode(api, state.data(), packets[index], 960);
        Require(plain == expected && static_cast<opus_uint32>(Get(api, state.data(), OPUS_GET_FINAL_RANGE_REQUEST)) == range);
    }
    Require(api.ctl(state.data(), OPUS_SET_GAIN_REQUEST, -1536) == 0);
    Require(api.ctl(state.data(), OPUS_SET_PHASE_INVERSION_DISABLED_REQUEST, 1) == 0);
    Require(opus_decoder_ctl(reference.decoder.get(), OPUS_SET_GAIN(-1536)) == OPUS_OK);
    Require(opus_decoder_ctl(reference.decoder.get(), OPUS_SET_PHASE_INVERSION_DISABLED(1)) == OPUS_OK);
    Reference unscaled(48000);
    opus_uint32 unscaledRange = 0;
    for (std::size_t index = 0; index < 4; ++index) unscaled.Decode(packets[index], &unscaledRange);
    for (std::size_t index = 4; index < 8; ++index) {
        const auto expected = reference.Decode(packets[index], &range);
        const auto scaled = Decode(api, state.data(), packets[index], 960);
        Require(scaled == expected && static_cast<opus_uint32>(Get(api, state.data(), OPUS_GET_FINAL_RANGE_REQUEST)) == range);
        gainChanged = gainChanged || scaled != unscaled.Decode(packets[index], &unscaledRange);
    }
    Require(gainChanged);
    Require(api.ctl(state.data(), OPUS_RESET_STATE) == 0);
    Require(static_cast<opus_uint32>(Get(api, state.data(), OPUS_GET_FINAL_RANGE_REQUEST)) == range);
    Reference fresh(48000);
    for (std::size_t index = 8; index < packets.size(); ++index) {
        const auto expected = fresh.Decode(packets[index], &range);
        Require(Decode(api, state.data(), packets[index], 960) == expected);
    }
    Require(api.destroy(state.data()) == 0);
    Require(api.terminate(&context) == 0);
}

void RequireInterleavedStreams(const Api& api, const std::vector<std::vector<std::uint8_t>>& packets) {
    std::uint32_t context = 0;
    Require(api.initialize(&context) == 0);
    std::array<std::uint8_t, 640> stateA{}, stateB{};
    Require(api.createEx(&context, stateA.data(), 48000, 2) == 0);
    Require(api.createEx(&context, stateB.data(), 48000, 2) == 0);
    Reference referenceA(48000);
    Reference unscaledA(48000);
    Reference referenceB(48000);
    opus_uint32 rangeA = 0;
    opus_uint32 unscaledRangeA = 0;
    opus_uint32 rangeB = 0;
    for (std::size_t index = 0; index < 4; ++index) {
        const auto expectedA = referenceA.Decode(packets[index], &rangeA);
        Require(Decode(api, stateA.data(), packets[index], 960) == expectedA);
        Require(static_cast<opus_uint32>(Get(api, stateA.data(), OPUS_GET_FINAL_RANGE_REQUEST)) == rangeA);
        Require(unscaledA.Decode(packets[index], &unscaledRangeA) == expectedA);
        const auto expectedB = referenceB.Decode(packets[index], &rangeB);
        Require(Decode(api, stateB.data(), packets[index], 960) == expectedB);
        Require(static_cast<opus_uint32>(Get(api, stateB.data(), OPUS_GET_FINAL_RANGE_REQUEST)) == rangeB);
    }
    Require(Get(api, stateA.data(), OPUS_GET_GAIN_REQUEST) == 0);
    Require(Get(api, stateB.data(), OPUS_GET_GAIN_REQUEST) == 0);
    Require(api.ctl(stateA.data(), OPUS_SET_GAIN_REQUEST, -1536) == 0);
    Require(opus_decoder_ctl(referenceA.decoder.get(), OPUS_SET_GAIN(-1536)) == OPUS_OK);
    Require(Get(api, stateA.data(), OPUS_GET_GAIN_REQUEST) == -1536);
    Require(Get(api, stateB.data(), OPUS_GET_GAIN_REQUEST) == 0);
    bool gainChanged = false;
    for (std::size_t index = 4; index < 8; ++index) {
        const auto expectedA = referenceA.Decode(packets[index], &rangeA);
        const auto actualA = Decode(api, stateA.data(), packets[index], 960);
        Require(actualA == expectedA);
        Require(static_cast<opus_uint32>(Get(api, stateA.data(), OPUS_GET_FINAL_RANGE_REQUEST)) == rangeA);
        gainChanged = gainChanged || actualA != unscaledA.Decode(packets[index], &unscaledRangeA);

        const auto expectedB = referenceB.Decode(packets[index], &rangeB);
        Require(Decode(api, stateB.data(), packets[index], 960) == expectedB);
        Require(static_cast<opus_uint32>(Get(api, stateB.data(), OPUS_GET_FINAL_RANGE_REQUEST)) == rangeB);
        Require(Get(api, stateB.data(), OPUS_GET_GAIN_REQUEST) == 0);
    }
    Require(gainChanged);
    Require(api.ctl(stateA.data(), OPUS_RESET_STATE) == 0);
    Require(Get(api, stateA.data(), OPUS_GET_GAIN_REQUEST) == 0);
    Require(Get(api, stateB.data(), OPUS_GET_GAIN_REQUEST) == 0);
    Reference freshA(48000);
    for (std::size_t index = 8; index < packets.size(); ++index) {
        const auto expectedA = freshA.Decode(packets[index], &rangeA);
        Require(Decode(api, stateA.data(), packets[index], 960) == expectedA);
        Require(static_cast<opus_uint32>(Get(api, stateA.data(), OPUS_GET_FINAL_RANGE_REQUEST)) == rangeA);

        const auto expectedB = referenceB.Decode(packets[index], &rangeB);
        Require(Decode(api, stateB.data(), packets[index], 960) == expectedB);
        Require(static_cast<opus_uint32>(Get(api, stateB.data(), OPUS_GET_FINAL_RANGE_REQUEST)) == rangeB);
        Require(Get(api, stateB.data(), OPUS_GET_GAIN_REQUEST) == 0);
    }
    Require(api.destroy(stateA.data()) == 0);
    Require(api.destroy(stateB.data()) == 0);
    Require(api.terminate(&context) == 0);
}

} // namespace

int main() {
    const Api opus{false, 0x81740000u, sceOpusDecInitialize, sceOpusDecTerminate, sceOpusDecCreateEx, sceOpusDecDecode, sceOpusDecCtl, sceOpusDecDestroy};
    const Api celt{true, 0x81400000u, sceOpusCeltDecInitialize, sceOpusCeltDecTerminate, sceOpusCeltDecCreateEx, sceOpusCeltDecDecode, sceOpusCeltDecCtl, sceOpusCeltDecDestroy};
    const auto packets = Packets(12);
    for (const auto* api : {&opus, &celt}) {
        RequireRequests(*api);
        RequireOutputPointers(*api, packets[0]);
        RequireDecoding(*api, packets);
    }
    RequireInterleavedStreams(opus, packets);
}
