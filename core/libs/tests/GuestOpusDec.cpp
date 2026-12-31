#include "prx/libSceOpusDec/include/Api.hpp"
#include "prx/libSceOpusDec/include/InventoryExports.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include "prx/libc/include/general/VabiMacros.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <span>
#include <stdexcept>
#include <thread>
#include <opus.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool value) { if (!value) std::abort(); }

template <typename TFunction>
void RequireThrows(TFunction function) {
    try { function(); } catch (const std::runtime_error&) { return; }
    std::abort();
}

template <typename TFunction>
void RequireGuestFault(TFunction function) {
    try {
        function();
    } catch (const GuestFaultError&) {
        return;
    }
    std::abort();
}

std::size_t PageBytes() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

std::uint8_t* MapPages(std::size_t bytes, bool writable) {
#ifdef _WIN32
    const DWORD protection = writable ? PAGE_READWRITE : PAGE_READONLY;
    return static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, protection));
#else
    const int protection = writable ? (PROT_READ | PROT_WRITE) : PROT_READ;
    void* memory = mmap(nullptr, bytes, protection, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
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

const std::uint8_t OPUS_STEREO[] = {
    0x46, 0x00, 0x7C, 0x87, 0xFC, 0xB1, 0x1D, 0xC0, 0xE3, 0x07, 0xD5, 0x9C, 0x4D, 0x91, 0x62, 0x6B, 0x73, 0x86, 0x05, 0xE8, 0xDB, 0xC6, 0x23, 0x6D,
    0x5E, 0x6F, 0x73, 0xF8, 0xF2, 0x47, 0xD9, 0x5E, 0xEA, 0xB3, 0xD2, 0x74, 0x6C, 0xE0, 0xCE, 0xE2, 0x3C, 0xFA, 0x59, 0x4A, 0xBA, 0x8F, 0x76, 0x0F,
    0x15, 0xE1, 0x3E, 0x60, 0xDF, 0x80, 0xC5, 0x44, 0xB1, 0x1B, 0xEF, 0x43, 0x03, 0x4F, 0xF2, 0xDE, 0xE3, 0xAD, 0x8B, 0x20, 0xFF, 0x68, 0x0C, 0x0A,
    0x3F, 0x00, 0x7C, 0x87, 0xFD, 0x45, 0xBD, 0x12, 0x00, 0xA5, 0xB1, 0xA0, 0x0A, 0x62, 0x24, 0x6F, 0x63, 0x70, 0xA5, 0x35, 0x13, 0x03, 0x74, 0x0D,
    0x83, 0xC9, 0x74, 0x1B, 0x79, 0xED, 0xA3, 0x09, 0x83, 0xA5, 0x02, 0xC4, 0x60, 0x49, 0xC9, 0xB6, 0x9A, 0x60, 0xAD, 0x6C, 0x77, 0x84, 0xE5, 0xC2,
    0xCE, 0x2E, 0x71, 0x07, 0x7E, 0x40, 0xCB, 0xDC, 0x13, 0xDF, 0xCF, 0x84, 0x5D, 0x55, 0x3B, 0x6B, 0x6F, 0x44, 0x00, 0x7C, 0x88, 0x01, 0xE8, 0xA1,
    0x2A, 0x12, 0x7D, 0x5E, 0xF6, 0x74, 0x78, 0xB1, 0x27, 0x2B, 0x8C, 0xF0, 0x7F, 0x95, 0x51, 0x71, 0x28, 0x18, 0xEA, 0x66, 0xEB, 0xCA, 0xAC, 0xDF,
    0x6C, 0x9C, 0xFD, 0xED, 0x88, 0x8E, 0x66, 0xD7, 0xDA, 0x36, 0xD7, 0xEB, 0x5F, 0xA6, 0x05, 0x72, 0xDA, 0x52, 0x14, 0x7F, 0xF5, 0x84, 0x54, 0xA1,
    0xA9, 0xF1, 0xAA, 0xA8, 0x73, 0x9A, 0xCC, 0x91, 0x83, 0x92, 0xD0, 0x7F, 0x3B, 0x6B, 0x65, 0x43, 0x00, 0x7C, 0x88, 0x01, 0xE8, 0xA1, 0x2A, 0x12,
    0x7D, 0x5F, 0x04, 0xF8, 0xF5, 0x1F, 0xA0, 0x85, 0x89, 0xED, 0xBA, 0x7C, 0x5F, 0x63, 0x2A, 0x9E, 0x05, 0xE8, 0x63, 0xD1, 0x73, 0x0C, 0xAF, 0xC8,
    0xC9, 0x22, 0xF7, 0x11, 0x1D, 0x8B, 0xA9, 0x9A, 0x90, 0x77, 0xF2, 0x86, 0x49, 0x15, 0x6E, 0xD6, 0x34, 0x1F, 0x50, 0x15, 0xEC, 0x85, 0xC7, 0xF5,
    0xA7, 0xFA, 0x99, 0xF9, 0x47, 0x32, 0x07, 0xAF, 0x24, 0xBF, 0x14, 0xC5,
};

const std::uint8_t OPUS_NARROWBAND[] = {
    11, 0, 0x08, 0x83, 0x9C, 0xE1, 0x7B, 0x2F, 0x52, 0xCA, 0x9E, 0x75, 0xD8,
    13, 0, 0x08, 0x96, 0x51, 0x3A, 0x33, 0x4A, 0xF8, 0x29, 0xF5, 0xBE, 0x40, 0x15, 0x98,
    10, 0, 0x08, 0x85, 0x89, 0x9D, 0x73, 0x0F, 0xC2, 0xB1, 0xE2, 0x48,
};

void CheckContextWords() {
    std::array<std::uint32_t, 0x290 / sizeof(std::uint32_t)> state{};
    state[0x88 / 4] = 0x81234567;
    state[0x90 / 4] = 0xfedcba98;
    std::array<std::uint32_t, 4> result{11, 22, 33, 44};
    Require(sceOpusDecGetAjmContext(state.data(), &result[1]) == 0);
    Require(sceOpusMultistreamDecGetAjmContext(state.data(), &result[2]) == 0);
    Require(result == std::array<std::uint32_t, 4>{11, 0x81234567, 0xfedcba98, 44});
    for (const auto get : {sceOpusDecGetAjmContext, sceOpusMultistreamDecGetAjmContext}) {
        auto* inaccessible = reinterpret_cast<std::uint32_t*>(0x10);
        Require(get(nullptr, nullptr) == static_cast<int>(0x81740000u));
        Require(get(inaccessible, nullptr) == 0);
        errno = 71;
        RequireThrows([&] { get(inaccessible, &result[0]); });
        Require(errno == 71 && result[0] == 11);
        RequireThrows([&] { get(reinterpret_cast<void*>(UINTPTR_MAX - 1), &result[0]); });
        RequireThrows([&] { get(state.data(), inaccessible); });
    }
}

void CheckDecoderContext(bool multistream) {
    const auto init = multistream ? sceOpusMultistreamDecInitialize : sceOpusDecInitialize;
    const auto get = multistream ? sceOpusMultistreamDecGetAjmContext : sceOpusDecGetAjmContext;
    const auto destroy = multistream ? sceOpusMultistreamDecDestroy : sceOpusDecDestroy;
    const auto terminate = multistream ? sceOpusMultistreamDecTerminate : sceOpusDecTerminate;
    const auto create = [&](const std::uint32_t* context, void* state) {
        if (multistream) return sceOpusMultistreamDecCreateEx(context, state, 48000, 2, 0, 1, 1, nullptr);
        return sceOpusDecCreateEx(context, state, 48000, 2);
    };
    const auto createImplicit = [&](void* state) {
        if (multistream) return sceOpusMultistreamDecCreate(state, 8000, 1, 0, 1, 0, nullptr);
        return sceOpusDecCreate(state, 8000, 1);
    };

    std::array<std::uint32_t, 0x290 / sizeof(std::uint32_t)> state;
    state.fill(0xabababab);
    const auto index = (multistream ? 0x90 : 0x88) / sizeof(std::uint32_t);
    std::uint32_t first = 0, second = 0, value = 0;
    Require(init(&first) == 0 && init(&second) == 0 && first != second);
    auto* inaccessible = reinterpret_cast<void*>(0x10);
    if (!multistream) {
        RequireThrows([&] { create(static_cast<const std::uint32_t*>(inaccessible), state.data()); });
        Require(state[index] == 0xabababab);
    }
    RequireThrows([&] { create(&first, inaccessible); });
    Require(destroy(inaccessible) == static_cast<int>(0x81740001u));
    Require(create(&first, state.data()) == 0);
    Require(state[index - 1] == 0xabababab && state[index] == first && state[index + 1] == 0xabababab);
    Require(get(state.data(), &value) == 0 && value == first);
    RequireThrows([&] { create(&second, state.data()); });
    Require(state[index] == first);
    state[index] = 0xf1234567;
    Require(get(state.data(), &value) == 0 && value == 0xf1234567);
    std::array<std::int16_t, 1920> pcm{};
    const int bytes = multistream
        ? sceOpusMultistreamDecDecode(state.data(), OPUS_STEREO + 2, OPUS_STEREO[0], pcm.data(), sizeof(pcm))
        : sceOpusDecDecode(state.data(), OPUS_STEREO + 2, OPUS_STEREO[0], pcm.data(), sizeof(pcm));
    Require(bytes == sizeof(pcm) && std::any_of(pcm.begin(), pcm.end(), [](auto sample) { return sample != 0; }));
    RequireThrows([&] { terminate(&first); });
    Require(destroy(state.data()) == 0);
    Require(terminate(&first) == 0);
    Require(create(&second, state.data()) == 0);
    Require(get(state.data(), &value) == 0 && value == second);
    Require(destroy(state.data()) == 0);
    Require(terminate(&second) == 0);

    std::uint32_t module = 0;
    Require(createImplicit(state.data()) == 0);
    Require(get(state.data(), &module) == 0 && module != 0 && module != second);
    Require(destroy(state.data()) == 0);
    Require(createImplicit(state.data()) == 0);
    Require(get(state.data(), &value) == 0 && value == module);
    Require(destroy(state.data()) == 0);
    Require(terminate(&module) == 0);
    Require(createImplicit(state.data()) == 0);
    Require(get(state.data(), &value) == 0 && value != 0);
    Require(destroy(state.data()) == 0);
    Require(terminate(&value) == 0);
}

void CheckReference(int rate, int channels) {
    std::uint32_t context = 0;
    std::array<std::uint8_t, 640> state{};
    Require(sceOpusDecInitialize(&context) == 0);
    Require(sceOpusDecCreateEx(&context, state.data(), rate, channels) == 0);
    int error = OPUS_OK;
    auto* reference = opus_decoder_create(rate, channels, &error);
    Require(reference && error == OPUS_OK);
    std::array<std::uint8_t, 1500> longPacket{};
    auto* repacketizer = opus_repacketizer_create();
    Require(repacketizer != nullptr);
    for (int i = 0; i < 6; ++i) Require(opus_repacketizer_cat(repacketizer, OPUS_STEREO + 2, OPUS_STEREO[0]) == OPUS_OK);
    const int longSize = opus_repacketizer_out(repacketizer, longPacket.data() + 2, static_cast<opus_int32>(longPacket.size() - 2));
    Require(longSize > 0);
    opus_repacketizer_destroy(repacketizer);
    longPacket[0] = static_cast<std::uint8_t>(longSize);
    longPacket[1] = static_cast<std::uint8_t>(longSize >> 8);
    for (auto packets : {std::span<const std::uint8_t>(OPUS_NARROWBAND), std::span<const std::uint8_t>(OPUS_STEREO),
             std::span<const std::uint8_t>(OPUS_NARROWBAND), std::span<const std::uint8_t>(longPacket.data(), longSize + 2)}) {
        for (std::size_t offset = 0; offset < packets.size();) {
            const int bytes = packets[offset] | (packets[offset + 1] << 8);
            const auto* packet = packets.data() + offset + 2;
            std::array<std::int16_t, 11520> expected{};
            const int samples = opus_decode(reference, packet, bytes, expected.data(), 5760, 0);
            Require(samples > 0);
            const int count = samples * channels;
            std::array<std::int16_t, 11522> actual{};
            actual.fill(12345);
            Require(sceOpusDecDecode(state.data(), packet, bytes, actual.data() + 1, count * 2 + 1) == count * 2);
            if (!std::equal(expected.begin(), expected.begin() + count, actual.begin() + 1)) {
                std::fprintf(stderr, "Opus PCM differs from libopus at %d Hz, %d channels, packet offset %zu\n", rate, channels, offset);
                std::abort();
            }
            Require(actual.front() == 12345 && std::all_of(actual.begin() + count + 1, actual.end(), [](auto value) { return value == 12345; }));
            std::array<std::int16_t, 11520> concealedExpected{};
            Require(opus_decode(reference, nullptr, 0, concealedExpected.data(), samples, 0) == samples);
            actual.fill(12345);
            Require(sceOpusDecDecode(state.data(), nullptr, 0, actual.data() + 1, count * 2 + 1) == count * 2);
            Require(actual.front() == 12345 && std::all_of(actual.begin() + count + 1, actual.end(), [](auto value) { return value == 12345; }));
            Require(std::equal(concealedExpected.begin(), concealedExpected.begin() + count, actual.begin() + 1));
            offset += bytes + 2;
        }
    }
    opus_decoder_destroy(reference);
    Require(sceOpusDecDestroy(state.data()) == 0);
    Require(sceOpusDecTerminate(&context) == 0);
}

void RequireConcurrentDestroyAndIndependentDecoders() {
    std::uint32_t context = 0;
    Require(sceOpusDecInitialize(&context) == 0);
    const int packetBytes = OPUS_STEREO[0] | (OPUS_STEREO[1] << 8);
    const auto* packet = OPUS_STEREO + 2;
    bool sawCompleted = false;
    bool sawDestroyed = false;
    for (int round = 0; round < 64; ++round) {
        std::array<std::uint8_t, 640> state{};
        Require(sceOpusDecCreateEx(&context, state.data(), 48000, 2) == 0);
        std::array<std::int16_t, 1920> pcm{};
        pcm.fill(0x2345);
        std::atomic<bool> started{false};
        int result = 0;
        std::thread worker([&] {
            started.store(true, std::memory_order_release);
            result = sceOpusDecDecode(state.data(), packet, packetBytes, pcm.data(), 3840);
        });
        while (!started.load(std::memory_order_acquire)) {}
        Require(sceOpusDecDestroy(state.data()) == 0);
        pcm.fill(0x5a5a);
        worker.join();
        Require(result == 3840 || result == static_cast<int>(0x81740001u));
        if (result == 3840) sawCompleted = true;
        else sawDestroyed = true;
        Require(std::all_of(pcm.begin(), pcm.end(), [](std::int16_t value) { return value == 0x5a5a; }));
    }
    Require(sawCompleted || sawDestroyed);

    std::array<std::uint8_t, 640> stateA{}, stateB{};
    Require(sceOpusDecCreateEx(&context, stateA.data(), 48000, 2) == 0);
    Require(sceOpusDecCreateEx(&context, stateB.data(), 48000, 2) == 0);
    const auto runWorker = [&](std::uint8_t* decoderState) {
        int opusError = OPUS_OK;
        auto* reference = opus_decoder_create(48000, 2, &opusError);
        Require(reference && opusError == OPUS_OK);
        std::array<std::int16_t, 1920> pcm{}, expected{};
        for (int iter = 0; iter < 16; ++iter) {
            std::size_t offset = 0;
            while (offset < sizeof(OPUS_STEREO)) {
                const int bytes = OPUS_STEREO[offset] | (OPUS_STEREO[offset + 1] << 8);
                const auto* frame = OPUS_STEREO + offset + 2;
                const int got = sceOpusDecDecode(decoderState, frame, bytes, pcm.data(), 3840);
                const int expSamples = opus_decode(reference, frame, bytes, expected.data(), 960, 0);
                Require(expSamples == 960 && got == 3840);
                Require(pcm == expected);
                offset += static_cast<std::size_t>(bytes) + 2u;
            }
        }
        opus_decoder_destroy(reference);
    };
    std::thread threadA(runWorker, stateA.data());
    std::thread threadB(runWorker, stateB.data());
    threadA.join();
    threadB.join();
    Require(sceOpusDecDestroy(stateA.data()) == 0);
    Require(sceOpusDecDestroy(stateB.data()) == 0);
    Require(sceOpusDecTerminate(&context) == 0);
}

void CheckGuestPointers() {
    std::uint32_t context = 0;
    Require(sceOpusDecInitialize(&context) == 0);
    const int packetBytes = OPUS_STEREO[0] | (OPUS_STEREO[1] << 8);
    const auto* packet = OPUS_STEREO + 2;
    std::array<std::uint8_t, 640> referenceState{};
    Require(sceOpusDecCreateEx(&context, referenceState.data(), 48000, 2) == 0);
    std::array<std::int16_t, 1920> expected{};
    Require(sceOpusDecDecode(referenceState.data(), packet, packetBytes, expected.data(), 3840) == 3840);
    Require(sceOpusDecDestroy(referenceState.data()) == 0);

    std::array<std::uint8_t, 640> state{}, floatState{}, priorityState{};
    Require(sceOpusDecCreateEx(&context, state.data(), 48000, 2) == 0);
    Require(sceOpusDecCreateEx(&context, floatState.data(), 48000, 2) == 0);
    Require(sceOpusDecCreateEx(&context, priorityState.data(), 48000, 2) == 0);
    std::array<std::int16_t, 1920> pcm{};
    Require(sceOpusDecDecode(state.data(), nullptr, 1, pcm.data(), 3840) == static_cast<int>(0x81740006u));
    Require(sceOpusDecDecode(state.data(), packet, packetBytes, nullptr, 3840) == static_cast<int>(0x81740008u));
    Require(sceOpusDecDecode(state.data(), nullptr, 0, pcm.data(), 3840) == 3840);
    Require(sceOpusDecDestroy(state.data()) == 0);
    Require(sceOpusDecCreateEx(&context, state.data(), 48000, 2) == 0);

    const auto* unmapped = reinterpret_cast<const std::uint8_t*>(0x10);
    auto* unmappedPcm = reinterpret_cast<std::int16_t*>(0x10);
    auto* unmappedFloat = reinterpret_cast<float*>(0x10);
    RequireGuestFault([&] { sceOpusDecDecode(state.data(), unmapped, packetBytes, pcm.data(), 3840); });
    RequireGuestFault([&] { sceOpusDecDecode(state.data(), packet, packetBytes, unmappedPcm, 3840); });
    RequireGuestFault([&] { sceOpusDecDecodeFloat(floatState.data(), unmapped, packetBytes, unmappedFloat, 7680); });
    RequireGuestFault([&] { sceOpusDecDecodeFloat(floatState.data(), packet, packetBytes, unmappedFloat, 7680); });
    RequireGuestFault([&] { sceOpusDecDecodeWithPriority(priorityState.data(), unmapped, packetBytes, unmappedPcm, 3840, 40); });
    RequireGuestFault([&] { sceOpusDecDecodeWithPriority(priorityState.data(), packet, packetBytes, unmappedPcm, 3840, 40); });
    Require(sceOpusDecDecode(state.data(), packet, packetBytes, pcm.data(), 3840) == 3840);
    Require(pcm == expected);

    const std::size_t page = PageBytes();
    Require(page > 3840);
    std::uint8_t* mappedPacket = MapPages(page, true);
    Require(mappedPacket != nullptr);
    std::memcpy(mappedPacket, packet, static_cast<std::size_t>(packetBytes));
    std::array<std::uint8_t, 640> mappedState{};
    Require(sceOpusDecCreateEx(&context, mappedState.data(), 48000, 2) == 0);
    std::array<std::int16_t, 1920> mappedOut{};
    Require(sceOpusDecDecode(mappedState.data(), mappedPacket, packetBytes, mappedOut.data(), 3840) == 3840);
    Require(mappedOut == expected);
    Require(sceOpusDecDestroy(mappedState.data()) == 0);
    UnmapPages(mappedPacket, page);

    std::uint8_t* readOnlyPacket = MapPages(page, true);
    Require(readOnlyPacket != nullptr);
    std::memcpy(readOnlyPacket, packet, static_cast<std::size_t>(packetBytes));
    Require(ProtectReadOnly(readOnlyPacket, page));
    std::array<std::uint8_t, 640> readOnlyState{};
    Require(sceOpusDecCreateEx(&context, readOnlyState.data(), 48000, 2) == 0);
    std::array<std::int16_t, 1920> readOnlyOut{};
    Require(sceOpusDecDecode(readOnlyState.data(), readOnlyPacket, packetBytes, readOnlyOut.data(), 3840) == 3840);
    Require(readOnlyOut == expected);
    Require(sceOpusDecDestroy(readOnlyState.data()) == 0);
    UnmapPages(readOnlyPacket, page);

    std::array<std::uint8_t, 640> faultState{};
    Require(sceOpusDecCreateEx(&context, faultState.data(), 48000, 2) == 0);
    std::uint8_t* readOnlyPcm = MapPages(page, true);
    Require(readOnlyPcm != nullptr);
    std::memset(readOnlyPcm, 0x5a, page);
    Require(ProtectReadOnly(readOnlyPcm, page));
    RequireGuestFault([&] { sceOpusDecDecode(faultState.data(), packet, packetBytes, reinterpret_cast<std::int16_t*>(readOnlyPcm), 3840); });
    Require(std::all_of(readOnlyPcm, readOnlyPcm + 3840, [](std::uint8_t value) { return value == 0x5a; }));
    UnmapPages(readOnlyPcm, page);
    std::array<std::int16_t, 1920> afterFault{};
    Require(sceOpusDecDecode(faultState.data(), packet, packetBytes, afterFault.data(), 3840) == 3840);
    Require(afterFault == expected);
    Require(sceOpusDecDestroy(faultState.data()) == 0);

    std::array<std::uint8_t, 640> straddleFaultState{};
    Require(sceOpusDecCreateEx(&context, straddleFaultState.data(), 48000, 2) == 0);
    std::uint8_t* partialPacket = MapPages(page * 2, true);
    Require(partialPacket != nullptr);
    Require(UnmapSecondPage(partialPacket, page));
    auto* straddlingPacket = partialPacket + page - static_cast<std::size_t>(packetBytes / 2);
    std::memcpy(straddlingPacket, packet, static_cast<std::size_t>(packetBytes / 2));
    RequireGuestFault([&] { sceOpusDecDecode(straddleFaultState.data(), straddlingPacket, packetBytes, afterFault.data(), 3840); });
#ifdef _WIN32
    VirtualFree(partialPacket, 0, MEM_RELEASE);
#else
    munmap(partialPacket, page);
#endif
    Require(sceOpusDecDecode(straddleFaultState.data(), packet, packetBytes, afterFault.data(), 3840) == 3840);
    Require(afterFault == expected);
    Require(sceOpusDecDestroy(straddleFaultState.data()) == 0);
    Require(sceOpusDecCreateEx(&context, straddleFaultState.data(), 48000, 2) == 0);

    std::uint8_t* mappedStraddlePacketPages = MapPages(page * 2, true);
    Require(mappedStraddlePacketPages != nullptr);
    auto* mappedStraddlePacket = mappedStraddlePacketPages + page - static_cast<std::size_t>(packetBytes / 2);
    std::memcpy(mappedStraddlePacket, packet, static_cast<std::size_t>(packetBytes));
    std::array<std::uint8_t, 640> straddleState{};
    Require(sceOpusDecCreateEx(&context, straddleState.data(), 48000, 2) == 0);
    std::array<std::int16_t, 1920> straddleOut{};
    Require(sceOpusDecDecode(straddleState.data(), mappedStraddlePacket, packetBytes, straddleOut.data(), 3840) == 3840);
    Require(straddleOut == expected);
    UnmapPages(mappedStraddlePacketPages, page * 2);
    Require(sceOpusDecDestroy(straddleState.data()) == 0);

    std::uint8_t* partialPcm = MapPages(page * 2, true);
    Require(partialPcm != nullptr);
    Require(UnmapSecondPage(partialPcm, page));
    auto* straddlingPcm = reinterpret_cast<std::int16_t*>(partialPcm + page - 16);
    RequireGuestFault([&] { sceOpusDecDecode(straddleFaultState.data(), packet, packetBytes, straddlingPcm, 3840); });
#ifdef _WIN32
    VirtualFree(partialPcm, 0, MEM_RELEASE);
#else
    munmap(partialPcm, page);
#endif
    Require(sceOpusDecDecode(straddleFaultState.data(), packet, packetBytes, afterFault.data(), 3840) == 3840);
    Require(afterFault == expected);
    Require(sceOpusDecDestroy(straddleFaultState.data()) == 0);

    std::uint8_t* mappedStraddlePcmPages = MapPages(page * 2, true);
    Require(mappedStraddlePcmPages != nullptr);
    auto* mappedStraddlePcm = reinterpret_cast<std::int16_t*>(mappedStraddlePcmPages + page - 16);
    std::array<std::uint8_t, 640> mappedPcmState{};
    Require(sceOpusDecCreateEx(&context, mappedPcmState.data(), 48000, 2) == 0);
    Require(sceOpusDecDecode(mappedPcmState.data(), packet, packetBytes, mappedStraddlePcm, 3840) == 3840);
    Require(std::equal(expected.begin(), expected.end(), mappedStraddlePcm));
    UnmapPages(mappedStraddlePcmPages, page * 2);

    Require(sceOpusDecDestroy(mappedPcmState.data()) == 0);
    Require(sceOpusDecDestroy(state.data()) == 0);
    Require(sceOpusDecDestroy(floatState.data()) == 0);
    Require(sceOpusDecDestroy(priorityState.data()) == 0);
    Require(sceOpusDecTerminate(&context) == 0);
}

} // namespace

int main() {
    CheckContextWords();
    CheckDecoderContext(false);
    CheckDecoderContext(true);
    constexpr std::uint32_t errorBase = 0x81740000u;
    Require(sceOpusDecInitialize(nullptr) == static_cast<int>(errorBase + 13));
    errno = 71;
    Require(sceOpusDecInitialize(reinterpret_cast<std::uint32_t*>(0x10)) == static_cast<int>(errorBase + 13));
    Require(errno == 71);
    Require(sceOpusDecDestroy(nullptr) == static_cast<int>(errorBase));
    std::array<std::uint8_t, 640> implicitState{};
    Require(sceOpusDecCreate(nullptr, 0, 0) == static_cast<int>(errorBase));
    Require(sceOpusDecCreate(implicitState.data(), 0, 0) == static_cast<int>(errorBase + 2));
    Require(sceOpusDecCreate(implicitState.data(), 48000, 0) == static_cast<int>(errorBase + 3));
    Require(sceOpusDecCreate(implicitState.data(), 48000, 2) == 0);
    Require(sceOpusDecDestroy(implicitState.data()) == 0);
    Require(sceOpusDecCreate(implicitState.data(), 8000, 1) == 0);
    int implicitError = OPUS_OK;
    auto* implicitReference = opus_decoder_create(8000, 1, &implicitError);
    Require(implicitReference && implicitError == OPUS_OK);
    std::array<std::int16_t, 960> implicitExpected{}, implicitActual{};
    const int implicitSamples = opus_decode(implicitReference, OPUS_NARROWBAND + 2, OPUS_NARROWBAND[0], implicitExpected.data(), 960, 0);
    Require(implicitSamples > 0);
    Require(sceOpusDecDecode(implicitState.data(), OPUS_NARROWBAND + 2, OPUS_NARROWBAND[0], implicitActual.data(), 1920) == implicitSamples * 2);
    Require(implicitExpected == implicitActual);
    opus_decoder_destroy(implicitReference);
    Require(sceOpusDecDestroy(implicitState.data()) == 0);
    for (int rate : {8000, 12000, 16000, 24000, 48000})
        for (int channels : {1, 2}) CheckReference(rate, channels);
    std::uint32_t context = 0, otherContext = 0;
    Require(sceOpusDecInitialize(&context) == 0);
    std::array<std::uint8_t, 640> invalidState{};
    std::int16_t output = 12345;
    const std::uint8_t packet = 0;
    Require(sceOpusDecCreateEx(nullptr, invalidState.data(), 0, 0) == static_cast<int>(errorBase));
    Require(sceOpusDecCreateEx(&context, invalidState.data(), 0, 0) == static_cast<int>(errorBase + 2));
    Require(sceOpusDecCreateEx(&context, invalidState.data(), 48000, 0) == static_cast<int>(errorBase + 3));
    Require(sceOpusDecDecode(nullptr, nullptr, -1, nullptr, -1) == static_cast<int>(errorBase));
    Require(sceOpusDecDecode(invalidState.data(), nullptr, -1, nullptr, -1) == static_cast<int>(errorBase + 6));
    Require(sceOpusDecDecode(invalidState.data(), &packet, -1, nullptr, -1) == static_cast<int>(errorBase + 7));
    Require(sceOpusDecDecode(invalidState.data(), &packet, 1, nullptr, -1) == static_cast<int>(errorBase + 8));
    Require(sceOpusDecDecode(invalidState.data(), &packet, 1, &output, -1) == static_cast<int>(errorBase + 9));
    Require(sceOpusDecDecode(invalidState.data(), &packet, 1, &output, 2) == static_cast<int>(errorBase + 1));
    Require(output == 12345);

    Require(sceOpusDecInitialize(&otherContext) == 0 && context != otherContext);
    RequireThrows([&] { sceOpusDecInitialize(&context); });
    Require(sceOpusDecGetSize(1) == 640 && sceOpusDecGetSize(2) == 640);
    std::array<std::uint8_t, 640> state{}, otherState{}, monoState{};
    Require(sceOpusDecCreateEx(&context, state.data(), 48000, 2) == 0);
    Require(sceOpusDecCreateEx(&otherContext, otherState.data(), 48000, 2) == 0);
    Require(sceOpusDecCreateEx(&context, monoState.data(), 48000, 1) == 0);
    RequireThrows([&] { sceOpusDecTerminate(&context); });
    RequireThrows([&] { sceOpusDecCreateEx(&context, state.data(), 48000, 2); });
    Require(sceOpusDecGetSize(3) == static_cast<int>(errorBase + 3));
    std::array<std::uint8_t, 640> unsupported{};
    for (int rate : {0, 22050, 44100, 96000})
        Require(sceOpusDecCreateEx(&context, unsupported.data(), rate, 2) == static_cast<int>(errorBase + 2));
    std::array<std::int16_t, 1922> pcm{}, reference{};
    pcm.fill(12345);
    RequireThrows([&] { sceOpusDecDecode(state.data(), OPUS_STEREO + 2, 70, pcm.data() + 1, 3839); });
    Require(std::all_of(pcm.begin(), pcm.end(), [](auto value) { return value == 12345; }));
    const std::uint8_t malformed[] = {0x7f};
    RequireThrows([&] { sceOpusDecDecode(state.data(), malformed, 1, pcm.data() + 1, 3840); });
    RequireThrows([&] { sceOpusDecDecode(state.data(), nullptr, 0, pcm.data() + 1, 479); });
    Require(std::all_of(pcm.begin(), pcm.end(), [](auto value) { return value == 12345; }));
    std::size_t offset = 0;
    for (int frame = 0; frame < 3; ++frame) {
        const int bytes = OPUS_STEREO[offset] | (OPUS_STEREO[offset + 1] << 8);
        const auto* packet = OPUS_STEREO + offset + 2;
        Require(sceOpusDecDecode(state.data(), packet, bytes, pcm.data() + 1, 3841) == 3840);
        Require(pcm.front() == 12345 && pcm.back() == 12345);
        Require(sceOpusDecDecode(otherState.data(), packet, bytes, reference.data() + 1, 3840) == 3840);
        Require(std::equal(pcm.begin() + 1, pcm.end() - 1, reference.begin() + 1));
        if (frame == 0) {
            std::array<std::uint8_t, 640> plcState{};
            Require(sceOpusDecCreateEx(&context, plcState.data(), 48000, 2) == 0);
            Require(sceOpusDecDecode(plcState.data(), packet, bytes, pcm.data() + 1, 3840) == 3840);
            pcm.fill(12345);
            Require(sceOpusDecDecode(plcState.data(), nullptr, 0, pcm.data() + 1, 3841) == 3840);
            Require(pcm.front() == 12345 && pcm.back() == 12345);
            Require(std::any_of(pcm.begin() + 1, pcm.end() - 1, [](auto value) { return value != 12345; }));
            Require(sceOpusDecDestroy(plcState.data()) == 0);
            std::array<std::uint8_t, 640> widePlcState{};
            Require(sceOpusDecCreateEx(&context, widePlcState.data(), 48000, 2) == 0);
            std::array<std::int16_t, 11522> wide{};
            wide.fill(12345);
            Require(sceOpusDecDecode(widePlcState.data(), packet, bytes, wide.data() + 1, 3840) == 3840);
            int referenceError = OPUS_OK;
            auto* concealReference = opus_decoder_create(48000, 2, &referenceError);
            Require(concealReference && referenceError == OPUS_OK);
            std::array<std::int16_t, 1920> warm{}, concealedExpected{};
            Require(opus_decode(concealReference, packet, bytes, warm.data(), 960, 0) == 960);
            Require(opus_decode(concealReference, nullptr, 0, concealedExpected.data(), 960, 0) == 960);
            wide.fill(12345);
            Require(sceOpusDecDecode(widePlcState.data(), nullptr, 0, wide.data() + 1, 23040) == 3840);
            Require(wide.front() == 12345 && std::all_of(wide.begin() + 1921, wide.end(), [](auto value) { return value == 12345; }));
            Require(std::equal(concealedExpected.begin(), concealedExpected.end(), wide.begin() + 1));
            wide.fill(12345);
            Require(sceOpusDecDecode(widePlcState.data(), nullptr, 0, wide.data() + 1, 3839) == 3360);
            Require(wide.front() == 12345 && std::all_of(wide.begin() + 1681, wide.end(), [](auto value) { return value == 12345; }));
            std::array<std::int16_t, 1680> shortExpected{};
            Require(opus_decode(concealReference, nullptr, 0, shortExpected.data(), 840, 0) == 840);
            Require(std::equal(shortExpected.begin(), shortExpected.end(), wide.begin() + 1));
            opus_decoder_destroy(concealReference);
            Require(sceOpusDecDestroy(widePlcState.data()) == 0);
        }
        if (frame == 1) {
            Require(sceOpusDecCreateEx(&context, unsupported.data(), 48000, 2) == 0);
            std::array<std::int16_t, 1920> fresh{};
            Require(sceOpusDecDecode(unsupported.data(), packet, bytes, fresh.data(), 3840) == 3840);
            Require(!std::equal(fresh.begin(), fresh.end(), pcm.begin() + 1));
            Require(sceOpusDecDestroy(unsupported.data()) == 0);
        }
        if (frame > 0) {
            int peak = 0;
            for (auto it = pcm.begin() + 1; it != pcm.end() - 1; ++it) peak = std::max(peak, std::abs(static_cast<int>(*it)));
            Require(peak > 900 && peak < 1200);
        }
        std::array<std::int16_t, 962> mono{};
        mono.front() = mono.back() = 12345;
        Require(sceOpusDecDecode(monoState.data(), packet, bytes, mono.data() + 1, 1921) == 1920);
        Require(mono.front() == 12345 && mono.back() == 12345);
        Require(std::any_of(mono.begin() + 1, mono.end() - 1, [](auto value) { return value != 0; }));
        offset += bytes + 2;
    }
    for (int rate : {8000, 12000, 16000, 24000}) {
        std::array<std::uint8_t, 640> rateState{};
        Require(sceOpusDecCreateEx(&context, rateState.data(), rate, 2) == 0);
        const int samples = 960 * rate / 48000;
        std::array<std::int16_t, 962> resampled{};
        int peak = 0;
        for (std::size_t at = 0, frame = 0; frame < 3; ++frame) {
            const int bytes = OPUS_STEREO[at] | (OPUS_STEREO[at + 1] << 8);
            resampled.fill(12345);
            RequireThrows([&] { sceOpusDecDecode(rateState.data(), OPUS_STEREO + at + 2, bytes, resampled.data() + 1, samples * 4 - 1); });
            Require(sceOpusDecDecode(rateState.data(), OPUS_STEREO + at + 2, bytes, resampled.data() + 1, samples * 4) == samples * 4);
            Require(resampled[0] == 12345 && resampled[samples * 2 + 1] == 12345);
            for (int index = 1; index <= samples * 2; ++index) peak = std::max(peak, std::abs(static_cast<int>(resampled[index])));
            at += bytes + 2;
        }
        Require(peak > 900 && peak < 1200);
        Require(sceOpusDecDestroy(rateState.data()) == 0);
    }

    Require(sceOpusDecDestroy(state.data()) == 0);
    Require(sceOpusDecDestroy(state.data()) == static_cast<int>(errorBase + 1));
    Require(sceOpusDecDecode(state.data(), OPUS_STEREO + 2, 70, pcm.data(), 3840) == static_cast<int>(errorBase + 1));
    Require(sceOpusDecCreateEx(&context, state.data(), 48000, 2) == 0);
    Require(sceOpusDecDecode(state.data(), OPUS_STEREO + 2, 70, pcm.data(), 3840) == 3840);
    std::array<std::int16_t, 3842> rejected;
    rejected.fill(12345);
    const std::uint8_t invalidFraming[] = {0x7d, 1};
    RequireThrows([&] { sceOpusDecDecode(state.data(), invalidFraming, 2, rejected.data() + 1, 7680); });
    Require(std::all_of(rejected.begin(), rejected.end(), [](auto value) { return value == 12345; }));
    Require(sceOpusDecDestroy(state.data()) == 0);
    Require(sceOpusDecDestroy(monoState.data()) == 0);
    Require(sceOpusDecTerminate(&context) == 0);
    RequireThrows([&] { sceOpusDecTerminate(&context); });
    RequireThrows([&] { sceOpusDecCreateEx(&context, state.data(), 48000, 2); });
    Require(sceOpusDecDecode(otherState.data(), OPUS_STEREO + offset + 2, OPUS_STEREO[offset], reference.data(), 3840) == 3840);
    Require(sceOpusDecDestroy(otherState.data()) == 0);
    Require(sceOpusDecTerminate(&otherContext) == 0);

    std::uint32_t narrowContext = 0;
    std::array<std::uint8_t, 640> narrowState{};
    Require(sceOpusDecInitialize(&narrowContext) == 0);
    Require(sceOpusDecCreateEx(&narrowContext, narrowState.data(), 48000, 1) == 0);
    std::array<std::int16_t, 962> narrow{};
    bool audible = false;
    for (std::size_t at = 0; at < sizeof(OPUS_NARROWBAND);) {
        const int bytes = OPUS_NARROWBAND[at] | (OPUS_NARROWBAND[at + 1] << 8);
        narrow.fill(12345);
        Require(sceOpusDecDecode(narrowState.data(), OPUS_NARROWBAND + at + 2, bytes, narrow.data() + 1, 1920) == 1920);
        Require(narrow.front() == 12345 && narrow.back() == 12345);
        audible = audible || std::any_of(narrow.begin() + 1, narrow.end() - 1, [](auto value) { return value != 0 && value != 12345; });
        at += bytes + 2;
    }
    Require(audible);
    narrow.fill(12345);
    Require(sceOpusDecDecode(narrowState.data(), OPUS_STEREO + 2, 70, narrow.data() + 1, 1920) == 1920);
    Require(narrow.front() == 12345 && narrow.back() == 12345);
    Require(sceOpusDecDestroy(narrowState.data()) == 0);
    Require(sceOpusDecTerminate(&narrowContext) == 0);

    std::uint32_t untouchedValue = 0x5a5a5a5a;
    std::array<std::uint8_t, 0x100> fakeState{};
    Require(sceOpusDecGetAjmContext(nullptr, &untouchedValue) == static_cast<int>(0x81740000));
    Require(sceOpusDecGetAjmContext(fakeState.data(), nullptr) == 0);
    Require(sceOpusMultistreamDecGetAjmContext(nullptr, &untouchedValue) == static_cast<int>(0x81740000));
    Require(sceOpusMultistreamDecGetAjmContext(fakeState.data(), nullptr) == 0);
    Require(untouchedValue == 0x5a5a5a5a);
    Require(sceOpusMultistreamDecInitialize(nullptr) == static_cast<int>(0x8174000d));
    errno = 71;
    Require(sceOpusMultistreamDecInitialize(reinterpret_cast<std::uint32_t*>(0x10)) == static_cast<int>(0x8174000d));
    Require(errno == 71);
    std::uint32_t multistreamContext = 0x5a5a5a5a;
    Require(sceOpusMultistreamDecInitialize(&multistreamContext) == 0);
    Require(multistreamContext != 0x5a5a5a5a);
    RequireThrows([&] { sceOpusMultistreamDecInitialize(&multistreamContext); });
    Require(sceOpusMultistreamDecTerminate(&multistreamContext) == 0);
    RequireThrows([&] { sceOpusMultistreamDecTerminate(&multistreamContext); });
    RequireThrows([&] { sceOpusMultistreamDecTerminate(nullptr); });
    RequireThrows([&] { sceOpusMultistreamDecTerminate(reinterpret_cast<const std::uint32_t*>(0x10)); });
    std::uint32_t liveContext = 0;
    Require(sceOpusDecInitialize(&liveContext) == 0);
    std::array<std::uint8_t, 640> liveState{};
    Require(sceOpusDecCreateEx(&liveContext, liveState.data(), 48000, 2) == 0);
    RequireThrows([&] { sceOpusDecTerminate(&liveContext); });
    Require(sceOpusDecDestroy(liveState.data()) == 0);
    Require(sceOpusDecTerminate(&liveContext) == 0);

    constexpr int sizeArgument = static_cast<int>(0x81740003);
    constexpr int secondArgument = static_cast<int>(0x81740016);
    constexpr int thirdArgument = static_cast<int>(0x81740017);
    Require(sceOpusMultistreamDecGetSize(0, 1, 0) == sizeArgument);
    Require(sceOpusMultistreamDecGetSize(13, 1, 0) == sizeArgument);
    Require(sceOpusMultistreamDecGetSize(-1, 1, 0) == sizeArgument);
    Require(sceOpusMultistreamDecGetSize(1, 0, 0) == secondArgument);
    Require(sceOpusMultistreamDecGetSize(1, 13, 0) == secondArgument);
    Require(sceOpusMultistreamDecGetSize(0, 0, 0) == sizeArgument);
    Require(sceOpusMultistreamDecGetSize(2, 1, 2) == thirdArgument);
    Require(sceOpusMultistreamDecGetSize(2, 1, -1) == thirdArgument);
    Require(sceOpusMultistreamDecGetSize(12, 7, 6) == sizeArgument);
    Require(sceOpusMultistreamDecGetSize(12, 12, 1) == sizeArgument);
    Require(sceOpusMultistreamDecGetSize(1, 1, 0) == 0x290);
    Require(sceOpusMultistreamDecGetSize(1, 1, 1) == 0x290);
    Require(sceOpusMultistreamDecGetSize(12, 6, 6) == 0x290);
    Require(sceOpusMultistreamDecGetSize(12, 12, 0) == 0x290);
    RequireConcurrentDestroyAndIndependentDecoders();
    CheckGuestPointers();
}
