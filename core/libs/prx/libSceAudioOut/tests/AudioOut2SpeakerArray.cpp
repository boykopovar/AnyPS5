#include "prx/libSceAudioOut/include/AudioOut2.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#undef far
#undef near
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

template<typename TFunction>
static bool RejectsArgument(TFunction&& function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

struct VbapParams {
    const AudioOut2Position* positions;
    std::uint32_t numSpeakers;
    std::uint8_t is3d;
    void* memory;
    std::size_t memorySize;
    std::uint32_t reserved;
};

struct StoredSpeakerArray {
    std::uint32_t magic;
    std::uint32_t numSpeakers;
    AudioOut2Position directions[32];
};

static bool Near(float value, float expected) {
    return std::fabs(value - expected) < 1e-5f;
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 0;
    std::size_t totalSize = 0;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        totalSize = pageSize * 2;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, totalSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "could not allocate guarded test pages");
        DWORD oldProtect = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0, "could not protect guard page");
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0, "could not query page size");
        pageSize = static_cast<std::size_t>(size);
        totalSize = pageSize * 2;
        void* mapped = mmap(nullptr, totalSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "could not map guarded test pages");
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0, "could not protect guard page");
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, totalSize);
#endif
    }

    GuardedPages(const GuardedPages&) = delete;
    GuardedPages& operator=(const GuardedPages&) = delete;
};

int main() {
    const AudioOut2Position square[4] = {{1, 0, 0}, {0, 1, 0}, {-1, 0, 0}, {0, -1, 0}};
    alignas(16) unsigned char memory[512] = {};
    VbapParams params{square, 4, 0, memory, sizeof(memory), 0};
    AudioOut2SpeakerArrayHandle array = nullptr;
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(nullptr, &params, nullptr); }), "a null handle output was accepted");
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(&array, nullptr, nullptr); }), "null parameters were accepted");
    VbapParams none = params;
    none.numSpeakers = 0;
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(&array, &none, nullptr); }), "an array without speakers was accepted");
    VbapParams tooMany = params;
    tooMany.numSpeakers = 33;
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(&array, &tooMany, nullptr); }), "33 speakers were accepted");
    VbapParams small = params;
    small.memorySize = 16;
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(&array, &small, nullptr); }), "memory too small for the array was accepted");
    VbapParams misaligned = params;
    misaligned.memory = memory + 1;
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(&array, &misaligned, nullptr); }), "misaligned memory was accepted");
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(&array, reinterpret_cast<const void*>(0x10), nullptr); }), "unreadable parameters were accepted");
    VbapParams unreadablePositions = params;
    unreadablePositions.positions = reinterpret_cast<const AudioOut2Position*>(0x10);
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(&array, &unreadablePositions, nullptr); }), "unreadable speaker positions were accepted");
    VbapParams unwritableMemory = params;
    unwritableMemory.memory = reinterpret_cast<void*>(0x10);
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(&array, &unwritableMemory, nullptr); }), "unwritable array memory was accepted");
    Require(array == nullptr, "a rejected creation wrote the handle");
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayCreate(reinterpret_cast<AudioOut2SpeakerArrayHandle*>(0x10), &params, nullptr); }), "an unwritable handle output was accepted");
    Require(sceAudioOut2SpeakerArrayCreate(&array, &params, nullptr) == 0 && array == memory, "the array was not placed in the given memory");

    constexpr std::uint32_t ambisonics = 0x40;
    float coefficients[4] = {};
    Require(sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, ambisonics | 0, coefficients, 4) == 0, "W channel coefficients failed");
    for (const float coefficient : coefficients) Require(Near(coefficient, 0.25f), "the W channel is not split evenly over four speakers");
    Require(sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, ambisonics | 1, coefficients, 4) == 0, "Y channel coefficients failed");
    Require(Near(coefficients[0], 0.0f) && Near(coefficients[1], 0.25f) && Near(coefficients[2], 0.0f) && Near(coefficients[3], -0.25f), "the Y channel does not follow the sine of each azimuth");
    Require(sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, ambisonics | 3, coefficients, 4) == 0, "X channel coefficients failed");
    Require(Near(coefficients[0], 0.25f) && Near(coefficients[1], 0.0f) && Near(coefficients[2], -0.25f) && Near(coefficients[3], 0.0f), "the X channel does not follow the cosine of each azimuth");
    Require(sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, ambisonics | 4, coefficients, 4) == 0, "second-order coefficients failed");
    for (const float coefficient : coefficients) Require(coefficient == 0.0f, "four speakers decoded a second-order channel");

    float fourSpeakerThreshold[5] = {9.0f, 9.0f, 9.0f, 9.0f, 9.0f};
    Require(sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, ambisonics | 6, fourSpeakerThreshold, 4) == 0,
        "the four-speaker second-order threshold query failed");
    for (std::size_t speaker = 0; speaker < 4; ++speaker) Require(fourSpeakerThreshold[speaker] == 0.0f, "four speakers decoded ACN 6");
    Require(fourSpeakerThreshold[4] == 9.0f, "the four-speaker coefficient call overwrote its trailing sentinel");

    const AudioOut2Position fiveDirections[5] = {square[0], square[1], square[2], square[3], {1, 1, 0}};
    alignas(16) unsigned char fiveSpeakerMemory[512] = {};
    VbapParams fiveParams = params;
    fiveParams.positions = fiveDirections;
    fiveParams.numSpeakers = 5;
    fiveParams.memory = fiveSpeakerMemory;
    AudioOut2SpeakerArrayHandle fiveSpeakerArray = nullptr;
    Require(sceAudioOut2SpeakerArrayCreate(&fiveSpeakerArray, &fiveParams, nullptr) == 0, "the five-speaker array was not created");
    float fiveSpeakerThreshold[6] = {9.0f, 9.0f, 9.0f, 9.0f, 9.0f, 9.0f};
    Require(sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(fiveSpeakerArray, ambisonics | 6, fiveSpeakerThreshold, 5) == 0,
        "the five-speaker second-order threshold query failed");
    for (std::size_t speaker = 0; speaker < 5; ++speaker) Require(Near(fiveSpeakerThreshold[speaker], -0.1f), "five speakers did not decode ACN 6 at the expected gain");
    Require(fiveSpeakerThreshold[5] == 9.0f, "the five-speaker coefficient call overwrote its trailing sentinel");
    Require(sceAudioOut2SpeakerArrayDestroy(fiveSpeakerArray) == 0, "the five-speaker array was not destroyed");

    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, 0, coefficients, 4); }), "a channel without the ambisonics flag was accepted");
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, ambisonics | 36, coefficients, 4); }), "a sixth-order channel was accepted");
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, ambisonics, coefficients, 3); }), "a coefficient count other than the speaker count was accepted");
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, ambisonics, nullptr, 4); }), "null coefficients were accepted");
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(array, ambisonics, reinterpret_cast<float*>(0x10), 4); }), "unwritable coefficients were accepted");
    alignas(16) unsigned char notArray[512] = {};
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(notArray, ambisonics, coefficients, 4); }), "memory that holds no array was accepted");

    float speakerCoefficients[4] = {3.0f, 3.0f, 3.0f, 3.0f};
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayCoefficients(array, square[0], 0.0f, nullptr, 4, 0, 0.0f); }),
        "null speaker-array coefficients were accepted");
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayCoefficients(array, square[0], 0.0f, coefficients, 3, 0, 0.0f); }),
        "a coefficient count other than the speaker count was accepted for the speaker array");
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayCoefficients(notArray, square[0], 0.0f, coefficients, 4, 0, 0.0f); }),
        "memory that holds no array was accepted for the speaker array");
    errno = 71;
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayCoefficients(array, square[0], 0.0f, reinterpret_cast<float*>(0x10), 4, 0, 0.0f); }) && errno == 71,
        "unwritable speaker-array coefficients were accepted");
    static const float readOnlyCoefficients[4] = {3.0f, 3.0f, 3.0f, 3.0f};
    errno = 71;
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayCoefficients(array, square[0], 0.0f, const_cast<float*>(readOnlyCoefficients), 4, 0, 0.0f); }) &&
        errno == 71 && Near(readOnlyCoefficients[0], 3.0f),
        "read-only speaker-array coefficients were accepted");
    Require(sceAudioOut2GetSpeakerArrayCoefficients(array, square[0], 1.0f, speakerCoefficients, 4, 0, 0.0f) == 0,
        "the speaker-array coefficients failed");
    Require(Near(speakerCoefficients[0], 1.0f) && Near(speakerCoefficients[1], 1.0f), "the front pair is not at full gain");
    Require(Near(speakerCoefficients[2], 0.0f) && Near(speakerCoefficients[3], 0.0f), "a speaker beyond the front pair is not silent");
    const AudioOut2Position far{12345.0f, -6789.0f, 90.0f};
    Require(sceAudioOut2GetSpeakerArrayCoefficients(array, far, -2.5f, speakerCoefficients, 4, 1, 1e9f) == 0,
        "the speaker-array coefficients failed with extreme inputs");
    Require(Near(speakerCoefficients[0], 1.0f) && Near(speakerCoefficients[1], 1.0f) && Near(speakerCoefficients[2], 0.0f) &&
        Near(speakerCoefficients[3], 0.0f), "position, spread, height awareness or the downmix radius changed the coefficients");
    alignas(16) unsigned char monoMemory[512] = {};
    VbapParams mono = params;
    mono.numSpeakers = 1;
    mono.memory = monoMemory;
    AudioOut2SpeakerArrayHandle monoArray = nullptr;
    Require(sceAudioOut2SpeakerArrayCreate(&monoArray, &mono, nullptr) == 0 && monoArray == monoMemory, "a single-speaker array was not created");
    float firstCoefficient = 3.0f;
    Require(sceAudioOut2GetSpeakerArrayCoefficients(monoArray, square[0], 0.0f, &firstCoefficient, 1, 0, 0.0f) == 0,
        "the single-speaker coefficient failed");
    Require(Near(firstCoefficient, 1.0f), "the single speaker is not at full gain");

    Require(sizeof(StoredSpeakerArray) == sceAudioOut2GetSpeakerArrayMemorySize(4, 0, 0),
        "the test speaker array layout does not match the runtime size");
    const auto wrappingHandle = reinterpret_cast<AudioOut2SpeakerArrayHandle>(std::numeric_limits<std::uintptr_t>::max() - 2);
    for (const AudioOut2SpeakerArrayHandle badHandle : {AudioOut2SpeakerArrayHandle{nullptr}, reinterpret_cast<AudioOut2SpeakerArrayHandle>(0x10), wrappingHandle}) {
        errno = 71;
        Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayDestroy(badHandle); }) && errno == 71,
            "an unreadable handle was accepted by destroy");
        errno = 71;
        Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(badHandle, ambisonics, coefficients, 4); }) && errno == 71,
            "an unreadable handle was accepted by ambisonics coefficients");
        errno = 71;
        Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayCoefficients(badHandle, square[0], 0.0f, speakerCoefficients, 4, 0, 0.0f); }) && errno == 71,
            "an unreadable handle was accepted by speaker-array coefficients");
    }

    static const StoredSpeakerArray readOnlyArray{0x53504b41u, 4u, {{1, 0, 0}, {0, 1, 0}, {-1, 0, 0}, {0, -1, 0}}};
    const auto readOnlyHandle = const_cast<StoredSpeakerArray*>(&readOnlyArray);
    Require(sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(readOnlyHandle, ambisonics | 0, coefficients, 4) == 0,
        "a read-only speaker array was rejected by ambisonics coefficients");
    for (const float coefficient : coefficients) Require(Near(coefficient, 0.25f), "read-only ambisonics coefficients were wrong");
    Require(sceAudioOut2GetSpeakerArrayCoefficients(readOnlyHandle, square[0], 0.0f, speakerCoefficients, 4, 0, 0.0f) == 0,
        "a read-only speaker array was rejected by speaker-array coefficients");
    Require(Near(speakerCoefficients[0], 1.0f) && Near(speakerCoefficients[1], 1.0f) &&
        Near(speakerCoefficients[2], 0.0f) && Near(speakerCoefficients[3], 0.0f),
        "read-only speaker-array coefficients were wrong");
    errno = 71;
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayDestroy(readOnlyHandle); }) &&
        errno == 71 && readOnlyArray.magic == 0x53504b41u,
        "a read-only speaker array was accepted or modified by destroy");

    GuardedPages pages;
    unsigned char* const truncatedHandle = pages.base + pages.pageSize - 8;
    const std::uint32_t header[2] = {0x53504b41u, 4u};
    std::memcpy(truncatedHandle, header, sizeof(header));
    errno = 71;
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(truncatedHandle, ambisonics, coefficients, 4); }) && errno == 71,
        "a truncated handle was accepted by ambisonics coefficients");
    errno = 71;
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayCoefficients(truncatedHandle, square[0], 0.0f, speakerCoefficients, 4, 0, 0.0f); }) && errno == 71,
        "a truncated handle was accepted by speaker-array coefficients");

    unsigned char* const straddlingHandle = pages.base + pages.pageSize - 2;
    const std::uint32_t magic = 0x53504b41u;
    std::uint32_t observedMagic = 0;
    std::memcpy(straddlingHandle, &magic, 2);
    errno = 71;
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayDestroy(straddlingHandle); }) && errno == 71,
        "a guard-straddling handle was accepted by destroy");
    std::memcpy(&observedMagic, straddlingHandle, 2);
    Require((observedMagic & 0xffffu) == (magic & 0xffffu),
        "destroy partially overwrote a guard-straddling magic word");

    {
        unsigned char* const secondPage = pages.base + pages.pageSize;
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(secondPage, pages.pageSize, PAGE_READWRITE, &oldProtect) != 0, "could not make second page writable");
        std::memcpy(secondPage, reinterpret_cast<const unsigned char*>(&magic) + 2, 2);
        Require(VirtualProtect(secondPage, pages.pageSize, PAGE_READONLY, &oldProtect) != 0, "could not make second page read-only");
#else
        Require(mprotect(secondPage, pages.pageSize, PROT_READ | PROT_WRITE) == 0, "could not make second page writable");
        std::memcpy(secondPage, reinterpret_cast<const unsigned char*>(&magic) + 2, 2);
        Require(mprotect(secondPage, pages.pageSize, PROT_READ) == 0, "could not make second page read-only");
#endif
    }
    std::memcpy(straddlingHandle, &magic, 2);
    errno = 71;
    Require(RejectsArgument([&] { sceAudioOut2SpeakerArrayDestroy(straddlingHandle); }) && errno == 71,
        "a read-only-straddling handle was accepted by destroy");
    std::memcpy(&observedMagic, straddlingHandle, sizeof(observedMagic));
    Require(observedMagic == magic, "destroy partially overwrote a read-only-straddling magic word");

    StoredSpeakerArray invalidCountArray{};
    invalidCountArray.magic = 0x53504b41u;
    invalidCountArray.numSpeakers = 0u;
    float oversizedCoefficients[33] = {};
    errno = 71;
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(&invalidCountArray, ambisonics, oversizedCoefficients, 0); }) && errno == 71,
        "a zero speaker count was accepted by ambisonics coefficients");
    errno = 71;
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayCoefficients(&invalidCountArray, square[0], 0.0f, oversizedCoefficients, 0, 0, 0.0f); }) && errno == 71,
        "a zero speaker count was accepted by speaker-array coefficients");
    invalidCountArray.numSpeakers = 33u;
    errno = 71;
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients(&invalidCountArray, ambisonics, oversizedCoefficients, 33); }) && errno == 71,
        "an oversized speaker count was accepted by ambisonics coefficients");
    errno = 71;
    Require(RejectsArgument([&] { sceAudioOut2GetSpeakerArrayCoefficients(&invalidCountArray, square[0], 0.0f, oversizedCoefficients, 33, 0, 0.0f); }) && errno == 71,
        "an oversized speaker count was accepted by speaker-array coefficients");
    Require(sceAudioOut2SpeakerArrayDestroy(&invalidCountArray) == 0 && invalidCountArray.magic == 0u,
        "destroy failed to clear the magic word of a corrupted-count handle");

    std::puts("AudioOut2 speaker array tests passed");
    return 0;
}
