#include "prx/libSceSrcUtl/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "SceTypes.hpp"
#include "ProcessParametersFixture.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <iterator>
#include <new>
#include <stdexcept>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#if defined(__linux__)
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#if defined(__linux__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_LEAK__) && !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
extern "C" bool GuestReadable_nid_no_patch(const void*, std::size_t);
#endif

namespace {

constexpr int INVALID_HANDLE = static_cast<int>(0x815D0000);
constexpr int INVALID_POINTER = static_cast<int>(0x815D0001);
constexpr int INVALID_CHANNELS = static_cast<int>(0x815D0002);
constexpr int INVALID_MODE = static_cast<int>(0x815D0003);
constexpr int INVALID_INPUT_RATE = static_cast<int>(0x815D0004);
constexpr int INVALID_OUTPUT_RATE = static_cast<int>(0x815D0005);
constexpr int AJM = static_cast<int>(0x815D0009);
constexpr int HANDLE_SIZE = 0x9678;
constexpr std::uint64_t MAGIC = 0xDEADBEEFBAADF00Dull;

std::array<std::byte, 64> process{};

void SetProsperoSdkVersion(std::uint32_t version) {
    std::memcpy(process.data() + 0x14, &version, sizeof(version));
}

void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

template <typename TCall>
bool Faults(TCall call, const char* function) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        return std::strstr(message, function) != nullptr && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

void CheckHandleSize() {
    constexpr std::uint32_t inputs[] = {22050, 24000, 32000, 44100, 48000, 64000, 88200, 96000, 128000, 176400, 192000};
    constexpr std::uint32_t outputs[] = {44100, 48000, 96000, 192000};
    constexpr std::uint32_t rates[] = {0, 8000, 11025, 16000, 22050, 24000, 32000, 44100, 48000, 64000, 88200, 96000,
        128000, 176400, 192000, 384000, 0xFFFFFFFF};
    for (std::uint32_t channels = 0; channels <= 9; ++channels) {
        for (std::uint32_t mode = 0; mode <= 3; ++mode) {
            for (const std::uint32_t input : rates) {
                for (const std::uint32_t output : rates) {
                    int expected = HANDLE_SIZE;
                    if (channels == 0 || channels > 8) expected = INVALID_CHANNELS;
                    else if (mode > 2) expected = INVALID_MODE;
                    else if (std::find(std::begin(inputs), std::end(inputs), input) == std::end(inputs)) expected = INVALID_INPUT_RATE;
                    else if (std::find(std::begin(outputs), std::end(outputs), output) == std::end(outputs)) expected = INVALID_OUTPUT_RATE;
                    Require(sceSrcUtilityGetHandleSize(channels, mode, input, output) == expected, "handle size checks");
                }
            }
        }
    }
    Require(sceSrcUtilityGetHandleSize(0xFFFFFFFF, 0xFFFFFFFF, 0, 0) == INVALID_CHANNELS, "channels are checked first");
    Require(sceSrcUtilityGetHandleSize(2, 0xFFFFFFFF, 0, 0) == INVALID_MODE, "the mode is checked second");
    Require(sceSrcUtilityGetHandleSize(2, 0, 22050, 192000) == HANDLE_SIZE, "22050 to 192000");
}

void CheckPriority() {
    Require(sceSrcUtilitySetPriority(nullptr, 1) == INVALID_HANDLE, "set on a null handle");
    std::uint32_t priority = 7;
    Require(sceSrcUtilityGetPriority(nullptr, &priority) == INVALID_HANDLE && priority == 7, "get on a null handle");
    Require(sceSrcUtilitySetPriority(reinterpret_cast<void*>(0x10), 1) == INVALID_HANDLE, "set on an invalid handle pointer");
    Require(sceSrcUtilityGetPriority(reinterpret_cast<const void*>(0x10), &priority) == INVALID_HANDLE && priority == 7, "get on an invalid handle pointer");
    std::vector<std::uint8_t> handle(HANDLE_SIZE, 0xAB);
    const std::vector<std::uint8_t> untouched = handle;
    Require(sceSrcUtilitySetPriority(handle.data(), 1) == INVALID_HANDLE && handle == untouched, "set needs an initialized handle");
    Require(sceSrcUtilityGetPriority(handle.data(), &priority) == INVALID_HANDLE && priority == 7, "get needs an initialized handle");
    Require(sceSrcUtilityGetPriority(handle.data(), nullptr) == INVALID_HANDLE, "the handle is checked before the output");
    std::memcpy(handle.data() + 0x9470, &MAGIC, sizeof(MAGIC));
    std::vector<std::uint8_t> expected = handle;
    Require(sceSrcUtilityGetPriority(handle.data(), nullptr) == INVALID_POINTER, "get needs an output");
    Require(sceSrcUtilitySetPriority(handle.data(), 0x12345678) == 0, "set");
    const std::uint32_t stored = 0x12345678;
    std::memcpy(expected.data() + 0x2C, &stored, sizeof(stored));
    Require(handle == expected, "set writes only the priority field");
    Require(sceSrcUtilityGetPriority(handle.data(), &priority) == 0 && priority == 0x12345678, "get");
    Require(handle == expected, "get leaves the handle unchanged");
    std::uint64_t other = MAGIC ^ 1;
    std::memcpy(handle.data() + 0x9470, &other, sizeof(other));
    priority = 7;
    Require(sceSrcUtilityGetPriority(handle.data(), &priority) == INVALID_HANDLE && priority == 7, "a changed magic is rejected");
}

void CheckGuestPointerAccess() {
    constexpr std::size_t kRegionSize = 0xA000;
    std::uint8_t* page = nullptr;
#ifdef _WIN32
    page = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, kRegionSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
    void* mapped = mmap(nullptr, kRegionSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    page = mapped == MAP_FAILED ? nullptr : static_cast<std::uint8_t*>(mapped);
#endif
    Require(page != nullptr, "a mapped region must be available");
    std::memcpy(page + 0x9470, &MAGIC, sizeof(MAGIC));
#ifdef _WIN32
    DWORD oldProtect = 0;
    Require(VirtualProtect(page, 4096, PAGE_NOACCESS, &oldProtect) != 0, "first page must become no-access");
#else
    Require(mprotect(page, 4096, PROT_NONE) == 0, "first page must become no-access");
#endif
    std::vector<std::uint8_t> handle(HANDLE_SIZE, 0);
    std::memcpy(handle.data() + 0x9470, &MAGIC, sizeof(MAGIC));
    const std::uint32_t stored = 0x0BADF00D;
    std::memcpy(handle.data() + 0x2C, &stored, sizeof(stored));
    errno = 71;
    Require(sceSrcUtilityGetPriority(handle.data(), reinterpret_cast<std::uint32_t*>(page)) == INVALID_POINTER && errno == 71,
            "get must report an unwritable output as the invalid pointer error");
    std::uint32_t outputPriority = 9;
    Require(sceSrcUtilityGetPriority(page, &outputPriority) == INVALID_HANDLE && outputPriority == 9 && errno == 71,
            "get must report an unreadable priority field as invalid handle");
    Require(sceSrcUtilitySetPriority(page, 1) == INVALID_HANDLE && errno == 71,
            "set must report an unwritable handle as invalid handle");
#ifdef _WIN32
    Require(VirtualProtect(page, 4096, PAGE_READWRITE, &oldProtect) != 0, "make first page writable for initialization");
#else
    Require(mprotect(page, 4096, PROT_READ | PROT_WRITE) == 0, "make first page writable for initialization");
#endif
    std::memset(page, 0, kRegionSize);
    Require(sceSrcUtilityInitialize(1, 0, 44100, 48000, page) == 0, "initialize the mapped handle");
#ifdef _WIN32
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &oldProtect) != 0, "make the state field read-only");
#else
    Require(mprotect(page, 4096, PROT_READ) == 0, "make the state field read-only");
#endif
    float output = 0.0f;
    std::uint32_t produced = 0;
    Require(sceSrcUtilityFlush(page, 1, &output, &produced) == INVALID_HANDLE, "flush reports failure to store terminal state");
#ifdef _WIN32
    Require(VirtualProtect(page, 4096, PAGE_READWRITE, &oldProtect) != 0, "restore the writable state field");
#else
    Require(mprotect(page, 4096, PROT_READ | PROT_WRITE) == 0, "restore the writable state field");
#endif
    Require(sceSrcUtilityFlush(page, 1, &output, &produced) == 0, "flush can publish terminal state after restoring write access");
    Require(sceSrcUtilityFinalize(page) == 0, "finalize the mapped handle");
#ifdef _WIN32
    VirtualFree(page, 0, MEM_RELEASE);
#else
    munmap(page, kRegionSize);
#endif
}

void CheckEarlyAnswers() {
    constexpr int FLUSHED = static_cast<int>(0x815D000A);
    std::uint32_t context = 7;
    std::vector<std::uint8_t> handle(HANDLE_SIZE, 0xAB);
    Require(sceSrcUtilityInitializeEx(nullptr) == INVALID_POINTER, "initialize ex needs a context");
    Require(sceSrcUtilityCreateEx(nullptr, 0, 9, 0, 0, nullptr) == INVALID_POINTER, "create ex checks the context first");
    Require(sceSrcUtilityCreateEx(&context, 0, 9, 0, 0, nullptr) == INVALID_HANDLE, "create ex checks the handle second");
    Require(sceSrcUtilityInitialize(0, 9, 0, 0, nullptr) == INVALID_HANDLE, "initialize checks the handle first");
    const std::vector<std::uint8_t> untouched = handle;
    for (std::uint32_t channels = 0; channels <= 9; ++channels) {
        for (std::uint32_t mode = 0; mode <= 3; ++mode) {
            for (const std::uint32_t input : {0u, 22050u, 48000u, 384000u}) {
                for (const std::uint32_t output : {0u, 44100u, 192000u, 22050u}) {
                    const int expected = sceSrcUtilityGetHandleSize(channels, mode, input, output);
                    if (expected == HANDLE_SIZE) continue;
                    Require(sceSrcUtilityCreateEx(&context, channels, mode, input, output, handle.data()) == expected, "create ex checks like the handle size");
                    Require(sceSrcUtilityInitialize(channels, mode, input, output, handle.data()) == expected, "initialize checks like the handle size");
                }
            }
        }
    }
    Require(handle == untouched && context == 7, "failed checks write nothing");

    for (void* bad : {static_cast<void*>(nullptr), static_cast<void*>(handle.data())}) {
        Require(sceSrcUtilityFinalize(bad) == INVALID_HANDLE, "finalize needs an initialized handle");
        Require(sceSrcUtilityDeleteEx(bad) == INVALID_HANDLE, "delete ex needs an initialized handle");
        Require(sceSrcUtilityFlush(bad, -1, nullptr, nullptr) == INVALID_HANDLE, "flush checks the handle first");
        Require(sceSrcUtilityResample(bad, -1, nullptr, 0, nullptr, nullptr) == INVALID_HANDLE, "resample checks the handle first");
    }
    std::memcpy(handle.data() + 0x9470, &MAGIC, sizeof(MAGIC));
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    Require(sceSrcUtilityFlush(handle.data(), -1, &first, &second) == INVALID_POINTER, "flush refuses a negative count");
    Require(sceSrcUtilityFlush(handle.data(), 0, nullptr, &second) == INVALID_POINTER, "flush needs its first pointer");
    Require(sceSrcUtilityFlush(handle.data(), 0, &first, nullptr) == INVALID_POINTER, "flush needs its second pointer");
    const std::uint32_t flushed = 2;
    std::memcpy(handle.data() + 0x30, &flushed, sizeof(flushed));
    Require(sceSrcUtilityFlush(handle.data(), 0, &first, &second) == FLUSHED, "flush after a flush");
    Require(sceSrcUtilityResample(handle.data(), -1, nullptr, 0, nullptr, &second) == INVALID_POINTER, "resample refuses a negative count");
    Require(first == 0 && second == 0, "flush checks write nothing");

    Require(sceSrcUtilityGetAjmContext(nullptr, &context) == INVALID_HANDLE && context == 7, "the context needs a handle");
    Require(sceSrcUtilityGetAjmContext(handle.data(), nullptr) == 0, "a null output is accepted");
    const std::uint32_t stored = 0x13572468;
    std::memcpy(handle.data() + 0x9478, &stored, sizeof(stored));
    Require(sceSrcUtilityGetAjmContext(handle.data(), &context) == 0 && context == stored, "the context is read from the handle");
    std::vector<std::uint8_t> plain(HANDLE_SIZE, 0);
    std::memcpy(plain.data() + 0x9478, &stored, sizeof(stored));
    context = 7;
    Require(sceSrcUtilityGetAjmContext(plain.data(), &context) == 0 && context == stored, "the magic is not checked");

    context = 7;
    errno = 71;
    Require(Faults([&] { sceSrcUtilityGetAjmContext(reinterpret_cast<const void*>(0x10), &context); }, "sceSrcUtilityGetAjmContext"),
            "an unreadable handle faults");
    Require(errno == 71 && context == 7, "an unreadable handle leaves the output and errno");
    Require(Faults([&] { sceSrcUtilityGetAjmContext(plain.data(), reinterpret_cast<std::uint32_t*>(0x10)); }, "sceSrcUtilityGetAjmContext"),
            "an unwritable output faults");
    Require(errno == 71, "an unwritable output leaves errno");
    Require(sceSrcUtilityGetAjmContext(reinterpret_cast<const void*>(0x10), nullptr) == 0, "a null output does not read the handle");
}

void CheckBufferedResample() {
    std::array<float, 882> input{};
    for (std::size_t i = 0; i < input.size(); ++i) input[i] = static_cast<float>(i % 37) / 37.0f;
    const auto run = [&](bool drain, std::size_t expectedFrames = 0) {
        std::vector<std::uint8_t> handle(HANDLE_SIZE, 0);
        Require(sceSrcUtilityInitialize(1, 0, 44100, 48000, handle.data()) == 0, "streaming initialize");
        std::vector<float> result;
        std::array<float, 1024> output{};
        const auto convert = [&](const float* data, int frames, int capacity) {
            std::uint32_t produced = 0;
            Require(sceSrcUtilityResample(handle.data(), frames, data, capacity, output.data(), &produced) == 0, "streaming resample");
            Require(produced > 0 && produced <= static_cast<std::uint32_t>(capacity), "streaming output count");
            result.insert(result.end(), output.begin(), output.begin() + produced);
        };
        convert(input.data(), 441, 128);
        if (drain) convert(nullptr, 0, 512);
        convert(input.data() + 441, 441, 1024);
        std::uint32_t tail = 0;
        if (expectedFrames != 0) {
            while (result.size() < expectedFrames) {
                Require(sceSrcUtilityFlush(handle.data(), 1, output.data(), &tail) == 0 && tail == 1, "flush one remaining frame");
                result.push_back(output[0]);
            }
        } else {
            Require(sceSrcUtilityFlush(handle.data(), 1024, output.data(), &tail) == 0 && tail <= output.size(), "streaming flush");
            result.insert(result.end(), output.begin(), output.begin() + tail);
        }
        constexpr int FLUSHED = static_cast<int>(0x815D000A);
        Require(sceSrcUtilityFlush(handle.data(), 1, output.data(), &tail) == FLUSHED, "flush after the last frame must report flushed");
        Require(sceSrcUtilityResample(handle.data(), 441, input.data(), 1024, output.data(), &tail) == FLUSHED, "resample after the last frame must report flushed");
        Require(sceSrcUtilityFinalize(handle.data()) == 0, "streaming finalize");
        return result;
    };
    const auto uninterrupted = run(false);
    const auto drained = run(true);
    const auto split = run(false, uninterrupted.size());
    Require(split.size() == uninterrupted.size(), "one-frame flushes changed the resampled length");
    Require(uninterrupted.size() == drained.size(), "draining changed the resampled length");
    for (std::size_t i = 0; i < drained.size(); ++i) {
        Require(std::fabs(uninterrupted[i] - drained[i]) < 1e-5f, "draining changed the resampled audio");
        Require(std::fabs(uninterrupted[i] - split[i]) < 1e-5f, "one-frame flushes changed the resampled audio");
    }
}

void CheckResampleAndFlush() {
    constexpr int FLUSHED = static_cast<int>(0x815D000A);
    for (std::uint32_t channels = 1; channels <= 8; ++channels) {
        std::vector<std::uint8_t> handle(HANDLE_SIZE, 0xCC);
        Require(sceSrcUtilityInitialize(channels, 0, 44100, 48000, handle.data()) == 0, "initialize succeeds");
        std::uint64_t magic = 0;
        std::memcpy(&magic, handle.data() + 0x9470, sizeof(magic));
        Require(magic == MAGIC, "initialize writes magic");
        std::uint32_t priority = 0;
        Require(sceSrcUtilityGetPriority(handle.data(), &priority) == 0 && priority == 0x28, "default priority is 0x28");
        std::uint32_t context = 0;
        Require(sceSrcUtilityGetAjmContext(handle.data(), &context) == 0 && context != 0, "ajm context populated");

        constexpr std::uint32_t inFrames = 441;
        std::vector<float> input(static_cast<std::size_t>(inFrames) * channels);
        for (std::uint32_t frame = 0; frame < inFrames; ++frame) {
            for (std::uint32_t ch = 0; ch < channels; ++ch) {
                input[frame * channels + ch] = 0.25f * static_cast<float>(ch + 1) / static_cast<float>(channels);
            }
        }
        std::vector<float> output(1024 * channels, 0.0f);
        std::uint32_t outFrames = 0;
        Require(sceSrcUtilityResample(handle.data(), static_cast<std::int32_t>(inFrames), input.data(), 1024, output.data(), &outFrames) == 0, "upsample succeeds");
        Require(outFrames > 400 && outFrames <= 512, "upsample frame count near 480");

        std::vector<float> flushOut(1024 * channels, 0.0f);
        std::uint32_t flushedFrames = 0;
        Require(sceSrcUtilityFlush(handle.data(), 1024, flushOut.data(), &flushedFrames) == 0, "flush succeeds");
        const std::uint32_t totalFrames = outFrames + flushedFrames;
        Require(totalFrames >= 460 && totalFrames <= 510, "total upsampled frames near 480");

        const float midSample = output[(outFrames / 2) * channels + (channels - 1)];
        Require(std::fabs(midSample - 0.25f) < 0.05f, "dc level preserved on last channel");

        Require(sceSrcUtilityFlush(handle.data(), 1024, flushOut.data(), &flushedFrames) == FLUSHED, "second flush returns flushed");
        Require(sceSrcUtilityResample(handle.data(), static_cast<std::int32_t>(inFrames), input.data(), 1024, output.data(), &outFrames) == FLUSHED, "resample after flush returns flushed");
        Require(sceSrcUtilityFinalize(handle.data()) == 0, "finalize succeeds");
        Require(sceSrcUtilityFinalize(handle.data()) == INVALID_HANDLE, "finalize clears magic");
    }

    std::uint32_t sharedContext = 0;
    Require(sceSrcUtilityInitializeEx(&sharedContext) == 0 && sharedContext != 0, "initialize ex succeeds");
    std::vector<std::uint8_t> handle(HANDLE_SIZE, 0xDD);
    Require(sceSrcUtilityCreateEx(&sharedContext, 2, 1, 48000, 44100, handle.data()) == 0, "create ex succeeds");
    std::uint32_t handleContext = 0;
    Require(sceSrcUtilityGetAjmContext(handle.data(), &handleContext) == 0 && handleContext == sharedContext, "create ex stores shared context");

    constexpr std::uint32_t inFrames = 480;
    std::vector<float> input(inFrames * 2, 0.5f);
    std::vector<float> output(1024 * 2, 0.0f);
    std::uint32_t outFrames = 0;
    Require(sceSrcUtilityResample(handle.data(), static_cast<std::int32_t>(inFrames), input.data(), 1024, output.data(), &outFrames) == 0, "downsample succeeds");
    std::uint32_t flushedFrames = 0;
    Require(sceSrcUtilityFlush(handle.data(), 1024, output.data(), &flushedFrames) == 0, "downsample flush succeeds");
    const std::uint32_t total = outFrames + flushedFrames;
    Require(total >= 420 && total <= 465, "total downsampled frames near 441");
    Require(sceSrcUtilityDeleteEx(handle.data()) == 0, "delete ex succeeds");
    Require(sceSrcUtilityDeleteEx(handle.data()) == INVALID_HANDLE, "delete ex clears magic");
    const std::uint32_t initialized = sharedContext;
    Require(sceSrcUtilityTerminateEx(&sharedContext) == 0 && sharedContext == initialized, "terminate ex ends the shared context");
}

void CheckOversizedCounts() {
    std::vector<std::uint8_t> handle(HANDLE_SIZE, 0);
    const std::uint32_t channels = 8;
    std::memcpy(handle.data() + 0x00, &channels, sizeof(channels));
    std::memcpy(handle.data() + 0x9470, &MAGIC, sizeof(MAGIC));
    std::array<float, 8> buffer{};
    std::uint32_t produced = 0;
    Require(sceSrcUtilityResample(handle.data(), 0x7FFFFFFF, buffer.data(), 0, nullptr, &produced) == INVALID_POINTER,
            "resample refuses an oversized input span");
    Require(sceSrcUtilityResample(handle.data(), 0, nullptr, 0x7FFFFFFF, buffer.data(), &produced) == INVALID_POINTER,
            "resample refuses an oversized output span");
    Require(sceSrcUtilityFlush(handle.data(), 0x7FFFFFFF, buffer.data(), &produced) == INVALID_POINTER,
            "flush refuses an oversized output span");
    Require(produced == 0 && buffer[0] == 0.0f && handle[0x30] == 0, "oversized counts write nothing");
}

std::uintptr_t g_preparedInput = 0;
int g_prepareCalls = 0;

void CountInputPrepare(std::uintptr_t address, std::size_t) {
    if (address == g_preparedInput) ++g_prepareCalls;
}

void TrapInputPage(std::uintptr_t address, std::size_t) {
    if (address != g_preparedInput) return;
    ++g_prepareCalls;
#ifdef _WIN32
    DWORD previous = 0;
    VirtualProtect(reinterpret_cast<void*>(address), 4096, PAGE_READONLY, &previous);
#else
    mprotect(reinterpret_cast<void*>(address), 4096, PROT_READ);
#endif
}

void CheckReadTrapInput() {
#ifdef _WIN32
    auto* input = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS));
#else
    void* mapped = mmap(nullptr, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    auto* input = mapped == MAP_FAILED ? nullptr : static_cast<std::uint8_t*>(mapped);
#endif
    Require(input != nullptr, "a trapped input page must be available");
    std::vector<std::uint8_t> handle(HANDLE_SIZE, 0);
    const std::uint32_t channels = 1;
    std::memcpy(handle.data() + 0x00, &channels, sizeof(channels));
    std::memcpy(handle.data() + 0x9470, &MAGIC, sizeof(MAGIC));
    float output = 0.0f;
    std::uint32_t produced = 0;
    g_preparedInput = reinterpret_cast<std::uintptr_t>(input);
    g_prepareCalls = 0;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&TrapInputPage);
    const int status = sceSrcUtilityResample(handle.data(), 1, input, 1, &output, &produced);
    const int prepares = g_prepareCalls;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    g_preparedInput = 0;
#ifdef _WIN32
    VirtualFree(input, 0, MEM_RELEASE);
#else
    munmap(input, 4096);
#endif
    Require(status == AJM, "a trapped input page must be prepared before the readable probe");
    Require(prepares >= 1, "the host read hook must restore the trapped input page");
}

void CheckOutputRejectedBeforeInput() {
#ifdef _WIN32
    auto* input = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    auto* output = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS));
#else
    void* inputMapped = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    void* outputMapped = mmap(nullptr, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    auto* input = inputMapped == MAP_FAILED ? nullptr : static_cast<std::uint8_t*>(inputMapped);
    auto* output = outputMapped == MAP_FAILED ? nullptr : static_cast<std::uint8_t*>(outputMapped);
#endif
    Require(input != nullptr && output != nullptr, "a readable input and an unwritable output must be available");
    std::vector<std::uint8_t> handle(HANDLE_SIZE, 0);
    const std::uint32_t channels = 1;
    std::memcpy(handle.data() + 0x00, &channels, sizeof(channels));
    std::memcpy(handle.data() + 0x9470, &MAGIC, sizeof(MAGIC));
    std::uint32_t produced = 7;
    g_preparedInput = reinterpret_cast<std::uintptr_t>(input);
    g_prepareCalls = 0;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&CountInputPrepare);
    const int status = sceSrcUtilityResample(handle.data(), 1, input, 1, output, &produced);
    const int prepares = g_prepareCalls;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    g_preparedInput = 0;
#ifdef _WIN32
    VirtualFree(input, 0, MEM_RELEASE);
    VirtualFree(output, 0, MEM_RELEASE);
#else
    munmap(input, 4096);
    munmap(output, 4096);
#endif
    Require(status == INVALID_POINTER, "an unwritable output must be refused");
    Require(prepares == 0, "an unwritable output must be refused before the input span is prepared");
    Require(produced == 7, "a refused output must not write the output sample count");
}

template <typename TFunction>
bool Throws(TFunction function, const char* message) {
    try {
        function();
    } catch (const std::exception& error) {
        return std::strstr(error.what(), message) != nullptr;
    }
    return false;
}

void CheckTerminateEx() {
    std::uint32_t context = 0;
    Require(sceSrcUtilityInitializeEx(&context) == 0 && context != 0, "initialize ex succeeds");
    Require(sceSrcUtilityTerminateEx(&context) == 0, "terminate ex right after initialize ex");
    Require(Throws([] { sceSrcUtilityTerminateEx(nullptr); }, "not implemented"), "terminate ex has no result for a null context");
    Require(Throws([] { sceSrcUtilityTerminateEx(reinterpret_cast<const std::uint32_t*>(1)); }, "called with an input the console module faults on"),
            "terminate ex faults on an unreadable context");
}

#if defined(__linux__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_LEAK__) && !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
unsigned long VmSizeBytes() {
    std::FILE* file = std::fopen("/proc/self/status", "r");
    if (file == nullptr) return 0;
    char line[256];
    unsigned long kb = 0;
    while (std::fgets(line, sizeof(line), file) != nullptr) {
        if (std::strncmp(line, "VmSize:", 7) == 0) {
            kb = std::strtoul(line + 7, nullptr, 10);
            break;
        }
    }
    std::fclose(file);
    return kb * 1024UL;
}

void CheckAllocationFailure() {
    std::fflush(nullptr);
    const pid_t child = fork();
    Require(child >= 0, "fork must succeed");
    if (child == 0) {
        constexpr std::size_t Span = static_cast<std::size_t>(1) << 30;
        void* region = mmap(nullptr, Span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (region == MAP_FAILED) _exit(10);
        if (!GuestReadable_nid_no_patch(region, Span)) _exit(14);
        std::vector<std::uint8_t> handle(HANDLE_SIZE, 0);
        const std::uint32_t channels = 1;
        std::memcpy(handle.data() + 0x00, &channels, sizeof(channels));
        std::memcpy(handle.data() + 0x9470, &MAGIC, sizeof(MAGIC));
        struct rlimit limit {};
        limit.rlim_cur = static_cast<rlim_t>(VmSizeBytes() + (32UL << 20));
        limit.rlim_max = limit.rlim_cur;
        if (setrlimit(RLIMIT_AS, &limit) != 0) _exit(11);
        const std::int32_t samples = static_cast<std::int32_t>(Span / (sizeof(float) * channels));
        std::uint32_t produced = 0;
        if (sceSrcUtilityResample(handle.data(), samples, region, 0, nullptr, &produced) != INVALID_POINTER) _exit(12);
        if (sceSrcUtilityResample(handle.data(), 0, nullptr, samples, region, &produced) != INVALID_POINTER) _exit(13);
        if (sceSrcUtilityFlush(handle.data(), samples, region, &produced) != INVALID_POINTER) _exit(15);
        _exit(0);
    }
    int status = 0;
    Require(waitpid(child, &status, 0) == child, "the child must finish");
    Require(WIFEXITED(status), "the allocation failure must stay inside the export");
    Require(WEXITSTATUS(status) == 0, "the exports must return the invalid pointer error");
}

void CheckProbeFailure() {
    std::fflush(nullptr);
    const pid_t child = fork();
    Require(child >= 0, "fork must succeed");
    if (child == 0) {
        struct rlimit limit {};
        if (getrlimit(RLIMIT_NOFILE, &limit) != 0) _exit(20);
        constexpr rlim_t Ceiling = 64;
        if (limit.rlim_cur > Ceiling) {
            limit.rlim_cur = Ceiling;
            if (setrlimit(RLIMIT_NOFILE, &limit) != 0) _exit(21);
        }
        for (;;) {
            const int fd = open("/dev/null", O_RDONLY);
            if (fd < 0) break;
        }
        if (errno != EMFILE) _exit(22);
        float input = 0.5f;
        bool threw = false;
        try {
            GuestReadable_nid_no_patch(&input, sizeof(input));
        } catch (const std::runtime_error&) {
            threw = true;
        }
        if (!threw) _exit(24);
        std::vector<std::uint8_t> handle(HANDLE_SIZE, 0);
        const std::uint32_t channels = 1;
        std::memcpy(handle.data() + 0x00, &channels, sizeof(channels));
        std::memcpy(handle.data() + 0x9470, &MAGIC, sizeof(MAGIC));
        float output = 0.0f;
        std::uint32_t produced = 0;
        if (sceSrcUtilityFlush(handle.data(), 1, &output, &produced) != INVALID_POINTER) _exit(30);
        if (sceSrcUtilityResample(handle.data(), 1, &input, 0, nullptr, &produced) != INVALID_POINTER) _exit(31);
        if (sceSrcUtilityResample(handle.data(), 0, nullptr, 1, &output, &produced) != INVALID_POINTER) _exit(32);
        _exit(0);
    }
    int status = 0;
    Require(waitpid(child, &status, 0) == child, "the child must finish");
    Require(WIFEXITED(status), "a probe failure must stay inside the export");
    Require(WEXITSTATUS(status) == 0, "the exports must return the invalid pointer error when a probe throws");
}

std::uint8_t* volatile g_residentProbe = nullptr;

void CheckOutputRejectedBeforeAllocation() {
    std::fflush(nullptr);
    constexpr std::size_t Span = static_cast<std::size_t>(256) << 20;
    const pid_t probe = fork();
    Require(probe >= 0, "fork must succeed");
    if (probe == 0) {
        void* reserved = mmap(nullptr, Span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (reserved == MAP_FAILED) _exit(54);
        struct rusage probeBefore {};
        if (getrusage(RUSAGE_SELF, &probeBefore) != 0) _exit(50);
        std::vector<std::uint8_t> resident;
        try {
            resident.resize(Span);
        } catch (const std::bad_alloc&) {
            _exit(51);
        }
        g_residentProbe = resident.data();
        struct rusage probeAfter {};
        if (getrusage(RUSAGE_SELF, &probeAfter) != 0) _exit(52);
        if (probeAfter.ru_maxrss - probeBefore.ru_maxrss < (64L << 10)) _exit(53);
        _exit(0);
    }
    int probeStatus = 0;
    Require(waitpid(probe, &probeStatus, 0) == probe, "the allocation probe must finish");
    Require(WIFEXITED(probeStatus), "the allocation probe must stay inside the test");
    Require(WEXITSTATUS(probeStatus) == 0, "a 256 MiB value-initialising allocation must be granted and raise the peak resident set");
    const pid_t child = fork();
    Require(child >= 0, "fork must succeed");
    if (child == 0) {
        void* region = mmap(nullptr, Span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (region == MAP_FAILED) _exit(40);
        void* blocked = mmap(nullptr, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (blocked == MAP_FAILED) _exit(41);
        struct rusage before {};
        if (getrusage(RUSAGE_SELF, &before) != 0) _exit(42);
        std::vector<std::uint8_t> handle(HANDLE_SIZE, 0);
        const std::uint32_t channels = 1;
        std::memcpy(handle.data() + 0x00, &channels, sizeof(channels));
        std::memcpy(handle.data() + 0x9470, &MAGIC, sizeof(MAGIC));
        const std::int32_t samples = static_cast<std::int32_t>(Span / (sizeof(float) * channels));
        std::uint32_t produced = 0;
        if (sceSrcUtilityResample(handle.data(), samples, region, 1, blocked, &produced) != INVALID_POINTER) _exit(43);
        struct rusage after {};
        if (getrusage(RUSAGE_SELF, &after) != 0) _exit(44);
        if (after.ru_maxrss - before.ru_maxrss >= (64L << 10)) _exit(45);
        _exit(0);
    }
    int status = 0;
    Require(waitpid(child, &status, 0) == child, "the child must finish");
    Require(WIFEXITED(status), "the output refusal must stay inside the export");
    Require(WEXITSTATUS(status) == 0, "an unwritable output must be refused before the input frame vector is allocated");
}

void CheckDelayQueryUnderProbeFailure() {
    SetProsperoSdkVersion(0x04FFFFFFu);
    std::fflush(nullptr);
    const pid_t child = fork();
    Require(child >= 0, "fork must succeed");
    if (child == 0) {
        struct rlimit limit {};
        if (getrlimit(RLIMIT_NOFILE, &limit) != 0) _exit(20);
        constexpr rlim_t Ceiling = 64;
        if (limit.rlim_cur > Ceiling) {
            limit.rlim_cur = Ceiling;
            if (setrlimit(RLIMIT_NOFILE, &limit) != 0) _exit(21);
        }
        for (;;) {
            const int fd = open("/dev/null", O_RDONLY);
            if (fd < 0) break;
        }
        if (errno != EMFILE) _exit(22);
        const int delay = sceSrcUtilityGetDelaySamples(22050, 44100);
        if (delay <= 0) _exit(23);
        _exit(0);
    }
    int status = 0;
    Require(waitpid(child, &status, 0) == child, "the child must finish");
    Require(WIFEXITED(status), "the delay query under probe failure must stay inside the export");
    Require(WEXITSTATUS(status) == 0, "a valid rate-only query must return a delay when the probe cannot read the host map");
}
#endif

}

void CheckDelaySamples() {
    constexpr int InvalidInputRate = static_cast<int>(0x815D0004u);
    constexpr int InvalidOutputRate = static_cast<int>(0x815D0005u);
    SetProsperoSdkVersion(0x04FFFFFFu);
    Require(sceSrcUtilityGetDelaySamples(16000, 48000) == InvalidInputRate, "an unknown input rate was not refused first");
    Require(sceSrcUtilityGetDelaySamples(16000, 12345) == InvalidInputRate, "the input rate was not checked before the output rate");
    Require(sceSrcUtilityGetDelaySamples(-44100, 48000) == InvalidInputRate, "a negative input rate was taken");
    Require(sceSrcUtilityGetDelaySamples(48000, 32000) == InvalidOutputRate, "an unknown output rate was taken");
    Require(sceSrcUtilityGetDelaySamples(48000, -48000) == InvalidOutputRate, "a negative output rate was taken");

    constexpr std::uint32_t inputRates[] = {22050, 24000, 32000, 44100, 48000, 64000, 88200, 96000, 128000, 176400, 192000};
    constexpr std::uint32_t outputRates[] = {44100, 48000, 96000, 192000};
    constexpr std::uint32_t channels = 2;
    std::array<int, std::size(inputRates) * std::size(outputRates)> delays{};
    std::size_t pair = 0;
    for (const std::uint32_t inputRate : inputRates) {
        for (const std::uint32_t outputRate : outputRates) {
            const int delay = sceSrcUtilityGetDelaySamples(static_cast<int>(inputRate), static_cast<int>(outputRate));
            Require(delay >= 0, "a valid rate pair has no delay");
            Require((delay == 0) == (inputRate == outputRate), "only an equal rate pair resamples without a delay");
            delays[pair++] = delay;

            std::vector<std::uint8_t> handle(HANDLE_SIZE, 0);
            Require(sceSrcUtilityInitialize(channels, 0, inputRate, outputRate, handle.data()) == 0, "initialize succeeds");
            const std::vector<float> input(static_cast<std::size_t>(inputRate) * channels, 0.25f);
            std::vector<float> output(static_cast<std::size_t>(outputRate) * channels);
            std::uint32_t produced = 0;
            Require(sceSrcUtilityResample(handle.data(), static_cast<std::int32_t>(inputRate), input.data(), static_cast<std::int32_t>(outputRate), output.data(), &produced) == 0, "a second of input resamples");
            std::uint32_t flushed = 0;
            Require(sceSrcUtilityFlush(handle.data(), static_cast<std::int32_t>(outputRate), output.data(), &flushed) == 0, "the flush succeeds");
            Require(sceSrcUtilityFinalize(handle.data()) == 0, "finalize succeeds");
            if (static_cast<int>(flushed) != delay || produced + flushed != outputRate) {
                std::fprintf(stderr, "%u -> %u Hz: delay %d, but a second of input produced %u and the flush %u\n", inputRate, outputRate, delay, produced, flushed);
                std::exit(1);
            }
        }
    }

    SetProsperoSdkVersion(0x05000000u);
    for (std::size_t index = 0; index < delays.size(); ++index) {
        const std::uint32_t inputRate = inputRates[index / std::size(outputRates)];
        const std::uint32_t outputRate = outputRates[index % std::size(outputRates)];
        Require(sceSrcUtilityGetDelaySamples(static_cast<int>(inputRate), static_cast<int>(outputRate)) == delays[index], "the delay changed with the compiled SDK version");
    }
}

int main() {
    if (!ProcessParametersFixture::Install(process.data(), process.size())) {
        std::fprintf(stderr, "the process parameters fixture could not be installed\n");
        return 2;
    }
#if defined(__linux__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_LEAK__) && !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
    CheckDelayQueryUnderProbeFailure();
#endif
    CheckDelaySamples();
    CheckHandleSize();
    CheckPriority();
    CheckGuestPointerAccess();
    CheckEarlyAnswers();
    CheckResampleAndFlush();
    CheckBufferedResample();
    CheckTerminateEx();
    CheckOversizedCounts();
    CheckReadTrapInput();
    CheckOutputRejectedBeforeInput();
#if defined(__linux__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_LEAK__) && !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
    CheckAllocationFailure();
    CheckProbeFailure();
    CheckOutputRejectedBeforeAllocation();
#endif
}
