#include "prx/libSceAcm/include/Api.hpp"
#include "prx/libSceAcm/include/InventoryExports.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <chrono>
#include <cstddef>
#include <cerrno>
#include <cfenv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <future>
#include <initializer_list>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#include "SceTypes.hpp"

static void Require(bool value) {
    if (!value) std::abort();
}

template <typename Callable>
bool Faults(const char* function, Callable&& callable) {
    try {
        callable();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        const std::size_t length = std::strlen(function);
        return std::strncmp(message, function, length) == 0 && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

static void TestForwardTransformExecution() {
    std::uint32_t context = 0;
    Require(sceAcmContextCreate(&context) == 0);
    alignas(128) std::byte commands[512]{};
    alignas(128) float input[512]{};
    alignas(128) float spectrum[513]{};
    input[0] = 1.0f;
    input[256] = 100.0f;
    spectrum[512] = -9.0f;
    const void* sources[] = {input};
    void* outputs[] = {spectrum};
    AcmBatchInfo info{commands, 0, sizeof(commands)};
    Require(sceAcm_FFT(&info, 512, 1, 0, sources, 0, outputs, 1) == 0);
    const AcmBatchInfo* infos[] = {&info};
    std::uint32_t id = 0;
    Require(sceAcmBatchStartBuffers(context, 0, infos, nullptr, &id) == 0 && id != 0);
    Require(sceAcmBatchWait(context, id, 0) == 0);
    for (std::size_t bin = 0; bin < 256; ++bin) {
        Require(std::abs(spectrum[2 * bin] - 1.0f) <= 1e-6f);
        Require(std::abs(spectrum[2 * bin + 1] - (bin == 0 ? 1.0f : 0.0f)) <= 1e-6f);
    }
    Require(spectrum[512] == -9.0f);
#ifdef __linux__
    const auto pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* const writeOnly = static_cast<std::byte*>(mmap(nullptr, pageSize, PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(writeOnly != MAP_FAILED);
    auto* const writeOnlyId = reinterpret_cast<AcmBatchId*>(writeOnly + sizeof(spectrum));
    outputs[0] = writeOnly;
    info.offset = 0;
    Require(sceAcm_FFT(&info, 512, 1, 0, sources, 0, outputs, 1) == 0);
    Require(sceAcmBatchStartBuffer(context, commands, info.offset, nullptr, writeOnlyId) == 0);
    Require(mprotect(writeOnly, pageSize, PROT_READ) == 0);
    Require(*writeOnlyId == id + 1 && sceAcmBatchWait(context, *writeOnlyId, 0) == 0);
    Require(std::memcmp(writeOnly, spectrum, 512 * sizeof(float)) == 0);
    Require(munmap(writeOnly, pageSize) == 0);
#endif
    Require(sceAcmContextDestroy(context) == 0);
}

static void TestHalfOutputRounding() {
    std::uint32_t context = 0;
    Require(sceAcmContextCreate(&context) == 0);
    alignas(128) std::byte commands[512]{};
    alignas(128) float impulse[512]{};
    alignas(128) float dc[512]{};
    alignas(128) std::uint16_t spectrum[512]{};
    alignas(128) std::uint16_t pcm[512]{};
    const void* sources[] = {impulse, dc};
    void* outputs[] = {spectrum, pcm};
    AcmBatchInfo info{commands, 0, sizeof(commands)};
    Require(sceAcm_FFT(&info, 512, 1, 0, sources, 1, outputs, 1) == 0);
    Require(sceAcm_IFFT(&info, 512, 1, 0, sources + 1, 1, outputs + 1, 0) == 0);
    struct Case {
        float value;
        std::uint16_t expected;
    };
    constexpr Case cases[] = {
        {-0x1p-26f, 0x8000}, {0x1p-25f, 0x0000}, {-0x1p-25f, 0x8000},
        {0x1.8p-25f, 0x0001}, {0x1.8p-24f, 0x0002}, {-0x1.8p-24f, 0x8002},
        {0x1.ff8p-15f, 0x03FF}, {0x1.ffcp-15f, 0x0400}, {-0x1.ffcp-15f, 0x8400},
    };
    const int saved = std::fegetround();
    Require(saved >= 0);
    for (int mode : {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO}) {
        Require(std::fesetround(mode) == 0);
        for (const auto& [value, expected] : cases) {
            impulse[0] = value;
            dc[0] = value * 512.0f;
            spectrum[0] = pcm[0] = 0x7E00;
            std::uint32_t id = 0;
            Require(sceAcmBatchStartBuffer(context, commands, info.offset, nullptr, &id) == 0);
            Require(sceAcmBatchWait(context, id, 0) == 0);
            Require(std::fegetround() == mode);
            Require(spectrum[0] == expected && pcm[0] == expected);
        }
    }
    Require(std::fesetround(saved) == 0);
    Require(sceAcmContextDestroy(context) == 0);
}

static void TestInverseTransformExecution(bool useBufferList = false, bool useMultiple = false) {
    std::uint32_t context = 0;
    Require(sceAcmContextCreate(&context) == 0);
    alignas(128) std::byte commands[512]{};
    alignas(128) float input[512]{};
    alignas(128) float spectrum[512]{};
    alignas(128) float pcm[513]{};
    input[0] = 0.125f;
    input[100] = 0.5f;
    input[255] = -0.75f;
    pcm[512] = -9.0f;
    const void* sources[] = {input};
    void* forwardOutputs[] = {spectrum};
    const void* inverseInputs[] = {spectrum};
    void* inverseOutputs[] = {pcm};
    AcmBatchInfo info{commands, 0, sizeof(commands)};
    Require(sceAcm_FFT(&info, 512, 1, 0, sources, 0, forwardOutputs, 1) == 0);
    alignas(128) std::byte inverseCommands[512]{};
    AcmBatchInfo inverseInfo{inverseCommands, 0, sizeof(inverseCommands)};
    Require(sceAcm_IFFT(useBufferList ? &inverseInfo : &info, 512, 1, 0, inverseInputs, 0, inverseOutputs, 0) == 0);
    std::uint32_t id = 0;
    if (useBufferList) {
        const AcmBatchInfo* const invalid[]{&info, nullptr};
        Require(sceAcmBatchStartBuffers(context, 2, invalid, nullptr, &id) != 0 && id == 0 && spectrum[0] == 0.0f);
        const AcmBatchInfo* const batch[]{&info, &inverseInfo};
        const auto submit = useMultiple ? sceAcmBatchStartMultiple : sceAcmBatchStartBuffers;
        Require(submit(context, 2, batch, nullptr, &id) == 0 && id == 1);
    } else {
        Require(sceAcmBatchStartBuffer(context, commands, info.offset, nullptr, &id) == 0 && id != 0);
    }
    Require(sceAcmBatchWait(context, id, 0) == 0);
    for (std::size_t sample = 0; sample < 512; ++sample) {
        Require(std::abs(pcm[sample] - (sample < 256 ? input[sample] : 0.0f)) <= 1e-6f);
    }
    Require(pcm[512] == -9.0f);
    Require(sceAcmContextDestroy(context) == 0);
}

struct PausedAcmWrite {
    std::uintptr_t output;
    unsigned writes = 0;
    std::promise<void> entered;
    std::promise<void> destroyBlocked;
    std::future<void> resume;
};

static PausedAcmWrite* pausedWrite;

static void AcmDestroyBlocked() {
    pausedWrite->destroyBlocked.set_value();
}

static void PauseAcmWrite(std::uintptr_t address, std::size_t) {
    if (address != pausedWrite->output || ++pausedWrite->writes != 2) return;
    pausedWrite->entered.set_value();
    pausedWrite->resume.wait();
}

static void TestIndependentContexts(bool useBuffers) {
    using namespace std::chrono_literals;
    AcmContextId submitting = 0, independent = 0;
    Require(sceAcmContextCreate(&submitting) == 0 && sceAcmContextCreate(&independent) == 0);
    AcmBatchId completed = 0;
    Require(sceAcmBatchStartBuffer(independent, nullptr, 0, nullptr, &completed) == 0 && completed != 0);

    alignas(128) std::byte commands[512]{};
    alignas(128) float spectrum[512]{};
    alignas(128) float output[257]{};
    spectrum[0] = 512.0f;
    output[256] = -9.0f;
    const void* inputs[]{spectrum};
    void* outputs[]{output};
    AcmBatchInfo info{commands, 0, sizeof(commands)};
    Require(sceAcm_IFFT(&info, 512, 1, 0, inputs, 0, outputs, 1) == 0);
    const AcmBatchInfo* infos[]{&info};

    std::promise<void> resume;
    PausedAcmWrite pause{reinterpret_cast<std::uintptr_t>(output), 0, {}, {}, resume.get_future()};
    auto entered = pause.entered.get_future();
    auto destroyBlocked = pause.destroyBlocked.get_future();
    pausedWrite = &pause;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(PauseAcmWrite);
    AcmSetDestroyWaitHook_nid_no_patch(AcmDestroyBlocked);
    AcmBatchId submitted = 0;
    auto submit = std::async(std::launch::async, [&] {
        return useBuffers ? sceAcmBatchStartBuffers(submitting, 0, infos, nullptr, &submitted)
                          : sceAcmBatchStartBuffer(submitting, commands, info.offset, nullptr, &submitted);
    });
    const auto reached = entered.wait_for(5s);
    auto destroy = std::async(std::launch::async, [&] { return sceAcmContextDestroy(submitting); });
    auto wait = std::async(std::launch::async, [&] { return sceAcmBatchWait(independent, completed, 0); });
    const auto independentWait = wait.wait_for(2s);
    const auto sameContextDestroy = destroyBlocked.wait_for(2s);
    resume.set_value();
    const auto submitResult = submit.get();
    const auto destroyResult = destroy.get();
    const auto waitResult = wait.get();
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    AcmSetDestroyWaitHook_nid_no_patch(nullptr);
    pausedWrite = nullptr;

    Require(reached == std::future_status::ready && independentWait == std::future_status::ready && sameContextDestroy == std::future_status::ready);
    Require(submitResult == 0 && submitted != 0 && destroyResult == 0 && waitResult == 0);
    for (std::size_t i = 0; i < 256; ++i) Require(output[i] == 1.0f);
    Require(output[256] == -9.0f);
    Require(sceAcmBatchWait(submitting, submitted, 0) == static_cast<int>(0x81940002));
    Require(sceAcmContextDestroy(independent) == 0);
}

static std::uintptr_t AdvanceRing(std::byte* ring, std::uint32_t capacity, std::uint32_t count, std::uint32_t index, std::uint32_t& nextCount, std::uint32_t& next) {
    std::memcpy(ring + 0x8, &capacity, sizeof(capacity));
    std::memcpy(ring + 0xc, &count, sizeof(count));
    std::memcpy(ring + 0x10, &index, sizeof(index));
    const auto slot = reinterpret_cast<std::uintptr_t>(libSceAcmUnknown_9_plus_f3tPdeyP0_nid_no_patch(ring));
    std::memcpy(&nextCount, ring + 0xc, sizeof(nextCount));
    std::memcpy(&next, ring + 0x10, sizeof(next));
    return slot;
}

static void TestRingAdvance() {
    Require(libSceAcmUnknown_9_plus_f3tPdeyP0_nid_no_patch(nullptr) == nullptr);
    Require(Faults("libSceAcmUnknown_9_plus_f3tPdeyP0_nid_no_patch", [] { libSceAcmUnknown_9_plus_f3tPdeyP0_nid_no_patch(reinterpret_cast<void*>(0x10)); }));
    Require(Faults("libSceAcmUnknown_9_plus_f3tPdeyP0_nid_no_patch", [] { libSceAcmUnknown_9_plus_f3tPdeyP0_nid_no_patch(reinterpret_cast<void*>(~std::uintptr_t{0})); }));
    alignas(8) std::byte ring[0x18];
    std::memset(ring, 0xEE, sizeof(ring));
    const std::uint64_t base = 0x123400000ull;
    std::memcpy(ring, &base, sizeof(base));
    std::uint32_t count = 0;
    std::uint32_t next = 0;
    Require(AdvanceRing(ring, 3, 0, 7, count, next) == base && count == 1 && next == 0);
    Require(AdvanceRing(ring, 3, 1, 0, count, next) == base + 1024 && count == 2 && next == 1);
    Require(AdvanceRing(ring, 3, 2, 1, count, next) == base + 2048 && count == 3 && next == 2);
    Require(AdvanceRing(ring, 3, 3, 2, count, next) == base && count == 3 && next == 0);
    Require(AdvanceRing(ring, 0xffffffffu, 5, 0x00ffffffu, count, next) == base && count == 6 && next == 0x01000000u);
    Require(AdvanceRing(ring, 5, 0xffffffffu, 1, count, next) == base + 2048 && count == 0 && next == 2);
    Require(AdvanceRing(ring, 0, 0, 9, count, next) == base && count == 0 && next == 0);
    Require(ring[0x14] == std::byte{0xEE} && ring[0x17] == std::byte{0xEE});
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t pageSize = info.dwPageSize;
    auto* const pages = static_cast<std::byte*>(VirtualAlloc(nullptr, 2 * pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    DWORD oldProtect = 0;
    Require(VirtualProtect(pages, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
    const long nativePage = sysconf(_SC_PAGESIZE);
    Require(nativePage > 0);
    const std::size_t pageSize = static_cast<std::size_t>(nativePage);
    auto* const pages = static_cast<std::byte*>(mmap(nullptr, 2 * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(pages != MAP_FAILED);
    Require(mprotect(pages, pageSize, PROT_NONE) == 0);
#endif
    std::byte* const writable = pages + pageSize;
    std::byte expected[0x18];
    std::memset(expected, 0, sizeof(expected));
    for (const std::size_t position : {0x0, 0x4, 0x8, 0xc, 0x10}) expected[position] = std::byte{2};
    std::memcpy(writable, expected, sizeof(expected));
    errno = 71;
    Require(Faults("libSceAcmUnknown_9_plus_f3tPdeyP0_nid_no_patch", [&] { libSceAcmUnknown_9_plus_f3tPdeyP0_nid_no_patch(writable - 0x8); }));
    Require(errno == 71 && std::memcmp(writable, expected, sizeof(expected)) == 0);
#ifdef _WIN32
    Require(VirtualProtect(writable, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
    Require(mprotect(writable, pageSize, PROT_READ) == 0);
#endif
    Require(Faults("libSceAcmUnknown_9_plus_f3tPdeyP0_nid_no_patch", [&] { libSceAcmUnknown_9_plus_f3tPdeyP0_nid_no_patch(writable); }));
    Require(errno == 71 && std::memcmp(writable, expected, sizeof(expected)) == 0);
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, 2 * pageSize);
#endif
}

constexpr int BadContext = static_cast<int>(0x81940002);
constexpr int BadPointer = static_cast<int>(0x81940006);
constexpr int BatchFull = static_cast<int>(0x81940009);
constexpr int BadAlignment = static_cast<int>(0x8194000A);

static void TestAudio3dChainEncoders() {
    const auto qword = [](const std::byte* base, std::size_t pos) {
        std::uint64_t val = 0;
        std::memcpy(&val, base + pos, sizeof(val));
        return val;
    };
    const auto dword = [](const std::byte* base, std::size_t pos) {
        std::uint32_t val = 0;
        std::memcpy(&val, base + pos, sizeof(val));
        return val;
    };
    const auto single = [](const std::byte* base, std::size_t pos) {
        float val = 0.0f;
        std::memcpy(&val, base + pos, sizeof(val));
        return val;
    };
    const auto address = [](const void* ptr) {
        return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(ptr));
    };

    alignas(128) std::byte commands[512]{};
    alignas(128) std::byte activateBuf[256]{};
    alignas(128) std::byte inputBuf[256]{};
    alignas(128) std::byte outputBuf[256]{};
    alignas(128) std::byte delayBuf0[128]{};
    alignas(128) std::byte delayBuf1[128]{};
    alignas(128) std::byte state[0x80]{};
    const void* delayBuffers[2]{delayBuf0, delayBuf1};

    alignas(16) std::byte chain[0x80]{};
    const std::int32_t maxChannels = 4;
    const std::uint32_t chain0c = 0x11223344u;
    const std::uint64_t chain20 = address(activateBuf);
    const std::uint64_t chain30 = 0xAABBCCDDEEFF0011ull;
    const std::uint16_t chain50 = 0x100u;
    const std::uint16_t chain58 = 0x18u;
    const std::uint32_t chain5c = 0x00556677u;
    const std::uint32_t chain60 = 0x008899AAu;
    std::memcpy(chain + 0x08, &maxChannels, sizeof(maxChannels));
    std::memcpy(chain + 0x0c, &chain0c, sizeof(chain0c));
    std::memcpy(chain + 0x20, &chain20, sizeof(chain20));
    std::memcpy(chain + 0x30, &chain30, sizeof(chain30));
    chain[0x40] = std::byte{1};
    chain[0x41] = std::byte{0x21};
    chain[0x42] = std::byte{0x22};
    chain[0x44] = std::byte{0x44};
    chain[0x45] = std::byte{0x45};
    chain[0x46] = std::byte{0x31};
    chain[0x47] = std::byte{0x32};
    chain[0x48] = std::byte{0x51};
    chain[0x49] = std::byte{0x52};
    chain[0x4a] = std::byte{0x61};
    chain[0x4b] = std::byte{0x62};
    chain[0x4c] = std::byte{0x4c};
    std::memcpy(chain + 0x50, &chain50, sizeof(chain50));
    std::memcpy(chain + 0x58, &chain58, sizeof(chain58));
    std::memcpy(chain + 0x5c, &chain5c, sizeof(chain5c));
    std::memcpy(chain + 0x60, &chain60, sizeof(chain60));

    auto* const badBatch = reinterpret_cast<AcmBatchInfo*>(0x10);
    const void* const badPtr = reinterpret_cast<const void*>(0x10);
    AcmBatchInfo batch{commands, 0, sizeof(commands)};

    std::memset(commands, 0xCC, sizeof(commands));
    Require(sceAcmChain_Audio3dPO1_Clear(nullptr, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_Clear(&batch, 0, nullptr) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_Clear(&batch, 2, chain) == BadPointer);
    errno = 71;
    Require(sceAcmChain_Audio3dPO1_Clear(badBatch, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_Clear(&batch, 0, badPtr) == BadPointer);
    Require(errno == 71);
    batch = {commands, 0, 15};
    Require(sceAcmChain_Audio3dPO1_Clear(&batch, 0, chain) == BatchFull && batch.offset == 0);
    Require(commands[0] == std::byte{0xCC});
    batch = {commands, 0, sizeof(commands)};
    Require(sceAcmChain_Audio3dPO1_Clear(&batch, 0, chain) == 0 && batch.offset == 16);
    Require(qword(commands, 0) == 0x210Aull && qword(commands, 8) == 0x0100210Aull);
    Require(sceAcmChain_Audio3dPO1_Clear(&batch, 1, chain) == 0 && batch.offset == 32);
    Require(qword(commands, 16) == 0x220Aull && qword(commands, 24) == 0x0100220Aull);

    std::memset(commands, 0xCC, sizeof(commands));
    batch = {commands, 0, sizeof(commands)};
    Require(sceAcmChain_Audio3dPO1_Activate(nullptr, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_Activate(&batch, 0, nullptr) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_Activate(&batch, 2, chain) == BadPointer);
    errno = 71;
    Require(sceAcmChain_Audio3dPO1_Activate(badBatch, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_Activate(&batch, 0, badPtr) == BadPointer);
    Require(errno == 71);
    std::uint64_t zero64 = 0;
    std::memcpy(chain + 0x20, &zero64, sizeof(zero64));
    Require(sceAcmChain_Audio3dPO1_Activate(&batch, 0, chain) == BadPointer);
    const std::uint64_t unalignedPtr = chain20 + 4;
    std::memcpy(chain + 0x20, &unalignedPtr, sizeof(unalignedPtr));
    Require(sceAcmChain_Audio3dPO1_Activate(&batch, 0, chain) == BadAlignment);
    std::memcpy(chain + 0x20, &chain20, sizeof(chain20));
    const std::uint16_t unalignedSize = 0x40u;
    std::memcpy(chain + 0x50, &unalignedSize, sizeof(unalignedSize));
    Require(sceAcmChain_Audio3dPO1_Activate(&batch, 0, chain) == BadAlignment);
    const std::uint64_t wrapPtr = (~std::uint64_t{0}) - 0x7full;
    const std::uint16_t wrapSize = 0x80u;
    std::memcpy(chain + 0x20, &wrapPtr, sizeof(wrapPtr));
    std::memcpy(chain + 0x50, &wrapSize, sizeof(wrapSize));
    Require(sceAcmChain_Audio3dPO1_Activate(&batch, 0, chain) == BadPointer && batch.offset == 0 && commands[0] == std::byte{0xCC});
    const std::uint16_t wrapSizeNonZero = 0x100u;
    std::memcpy(chain + 0x50, &wrapSizeNonZero, sizeof(wrapSizeNonZero));
    Require(sceAcmChain_Audio3dPO1_Activate(&batch, 0, chain) == BadPointer && batch.offset == 0 && commands[0] == std::byte{0xCC});
    std::memcpy(chain + 0x20, &chain20, sizeof(chain20));
    std::memcpy(chain + 0x50, &chain50, sizeof(chain50));
    for (const std::size_t shortSize : {std::size_t{16}, std::size_t{24}, std::size_t{48}, std::size_t{55}}) {
        batch = {commands, 0, shortSize};
        Require(sceAcmChain_Audio3dPO1_Activate(&batch, 0, chain) == BatchFull && batch.offset == 0);
        Require(commands[0] == std::byte{0xCC});
    }
    for (const std::size_t shortSize : {std::size_t{8}, std::size_t{16}, std::size_t{23}}) {
        batch = {commands, 0, shortSize};
        Require(sceAcmChain_Audio3dPO1_Activate(&batch, 1, chain) == BatchFull && batch.offset == 0);
        Require(commands[0] == std::byte{0xCC});
    }
    batch = {commands, 0, sizeof(commands)};
    Require(sceAcmChain_Audio3dPO1_Activate(&batch, 0, chain) == 0 && batch.offset == 56);
    Require(qword(commands, 0) == 0x200ull && qword(commands, 8) == 0x510Full);
    Require(qword(commands, 16) == 0x4C00010002ull && qword(commands, 24) == chain20);
    Require(qword(commands, 32) == 0x4C01010002ull && qword(commands, 40) == chain20 + 0x100);
    Require(qword(commands, 48) == 0x80Aull);
    batch = {commands, 0, sizeof(commands)};
    Require(sceAcmChain_Audio3dPO1_Activate(&batch, 1, chain) == 0 && batch.offset == 24);
    Require(qword(commands, 0) == 0x200ull && qword(commands, 8) == 0x520Full && qword(commands, 16) == 0x80Aull);
    const std::uint16_t zero16 = 0;
    std::memcpy(chain + 0x50, &zero16, sizeof(zero16));
    batch = {commands, 0, sizeof(commands)};
    Require(sceAcmChain_Audio3dPO1_Activate(&batch, 0, chain) == 0 && batch.offset == 24);
    Require(qword(commands, 0) == 0x200ull && qword(commands, 8) == 0x510Full && qword(commands, 16) == 0x80Aull);
    std::memcpy(chain + 0x50, &chain50, sizeof(chain50));

    std::memset(commands, 0xCC, sizeof(commands));
    batch = {commands, 0, sizeof(commands)};
    Require(sceAcmChain_Audio3dPO1_Output(nullptr, outputBuf, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_Output(&batch, nullptr, 0, chain) == BadPointer && batch.offset == 0 && commands[0] == std::byte{0xCC});
    Require(sceAcmChain_Audio3dPO1_Output(&batch, nullptr, 1, chain) == BadPointer && batch.offset == 0 && commands[0] == std::byte{0xCC});
    Require(sceAcmChain_Audio3dPO1_Output(&batch, outputBuf, 0, nullptr) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_Output(&batch, outputBuf, 2, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_Output(&batch, outputBuf + 4, 0, chain) == BadAlignment);
    Require(sceAcmChain_Audio3dPO1_Output(&batch, reinterpret_cast<void*>((~std::uintptr_t{0}) - 0xfffu), 0, chain) == BadPointer && batch.offset == 0 && commands[0] == std::byte{0xCC});
    Require(sceAcmChain_Audio3dPO1_Output(&batch, reinterpret_cast<void*>((~std::uintptr_t{0}) - 0x7ffu), 0, chain) == BadPointer && batch.offset == 0 && commands[0] == std::byte{0xCC});
    errno = 71;
    Require(sceAcmChain_Audio3dPO1_Output(badBatch, outputBuf, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_Output(&batch, outputBuf, 0, badPtr) == BadPointer);
    Require(errno == 71);
    batch = {commands, 0, 31};
    Require(sceAcmChain_Audio3dPO1_Output(&batch, outputBuf, 0, chain) == BatchFull && batch.offset == 0);
    Require(commands[0] == std::byte{0xCC});
    batch = {commands, 0, sizeof(commands)};
    Require(sceAcmChain_Audio3dPO1_Output(&batch, outputBuf, 0, chain) == 0 && batch.offset == 32);
    Require(qword(commands, 0) == 0x6100000004ull && qword(commands, 8) == address(outputBuf));
    Require(qword(commands, 16) == 0x6101000004ull && qword(commands, 24) == address(outputBuf) + 0x1000);
    Require(sceAcmChain_Audio3dPO1_Output(&batch, outputBuf, 1, chain) == 0 && batch.offset == 64);
    Require(qword(commands, 32) == 0x6200000004ull && qword(commands, 48) == 0x6201000004ull);

    std::memset(commands, 0xCC, sizeof(commands));
    batch = {commands, 0, sizeof(commands)};
    Require(sceAcmChain_Audio3dPO2_Activate(nullptr, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO2_Activate(&batch, 0, nullptr) == BadPointer);
    Require(sceAcmChain_Audio3dPO2_Activate(&batch, 2, chain) == BadPointer);
    errno = 71;
    Require(sceAcmChain_Audio3dPO2_Activate(badBatch, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO2_Activate(&batch, 0, badPtr) == BadPointer);
    Require(errno == 71);
    batch = {commands, 0, 15};
    Require(sceAcmChain_Audio3dPO2_Activate(&batch, 0, chain) == BatchFull && batch.offset == 0);
    Require(commands[0] == std::byte{0xCC});
    batch = {commands, 0, sizeof(commands)};
    Require(sceAcmChain_Audio3dPO2_Activate(&batch, 0, chain) == 0 && batch.offset == 16);
    Require(qword(commands, 0) == 0x300ull && qword(commands, 8) == 0x310Full);
    Require(sceAcmChain_Audio3dPO2_Activate(&batch, 1, chain) == 0 && batch.offset == 32);
    Require(qword(commands, 16) == 0x300ull && qword(commands, 24) == 0x320Full);

    std::memset(commands, 0xCC, sizeof(commands));
    std::memset(state, 0x5A, sizeof(state));
    batch = {commands, 0, sizeof(commands)};
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(nullptr, 0, 0, 0, inputBuf, state, 1.0f, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(&batch, 0, 0, -1, inputBuf, state, 1.0f, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(&batch, 0, 0, 4, inputBuf, state, 1.0f, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(&batch, 0, 0, 0, nullptr, state, 1.0f, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(&batch, 0, 0, 0, inputBuf, nullptr, 1.0f, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(&batch, 0, 0, 0, inputBuf, state, 1.0f, 0, nullptr) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(&batch, 2, 0, 0, inputBuf, state, 1.0f, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(&batch, 0, 3, 0, inputBuf, state, 1.0f, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(&batch, 1, 0, 0, inputBuf, state, 1.0f, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(&batch, 0, 0, 0, inputBuf, state, 1.0f, 0x40, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(&batch, 0, 0, 0, inputBuf + 4, state, 1.0f, 0, chain) == BadAlignment);
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(&batch, 0, 0, 0, inputBuf, state + 4, 1.0f, 0, chain) == BadAlignment);
    errno = 71;
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(badBatch, 0, 0, 0, inputBuf, state, 1.0f, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(&batch, 0, 0, 0, inputBuf, state, 1.0f, 0, badPtr) == BadPointer);
    Require(errno == 71);
    batch = {commands, 0, 23};
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(&batch, 0, 0, 0, inputBuf, state, 1.0f, 0, chain) == BatchFull && batch.offset == 0);
    Require(commands[0] == std::byte{0xCC} && state[0] == std::byte{0x5A});
    float prevGain = 1.0f;
    std::memcpy(state + 0x28, &prevGain, sizeof(prevGain));
    batch = {commands, 0, sizeof(commands)};
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(&batch, 1, 2, 3, inputBuf, state, 3.0f, 2, chain) == 0 && batch.offset == 24);
    Require(dword(state, 0x00) == 144u && single(state, 0x24) == 0.0078125f && single(state, 0x28) == 3.0f);
    Require(qword(state, 0x50) == address(inputBuf) && qword(state, 0x60) == chain30 && dword(state, 0x68) == ((2u << 16) | chain0c));
    Require(qword(commands, 0) == 0x0000000100000006ull && qword(commands, 8) == address(state) && qword(commands, 16) == 0x450Aull);
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(&batch, 0, 1, 1, inputBuf, state, 2.0f, 1, chain) == 0 && batch.offset == 48);
    Require(dword(state, 0x00) == 48u && single(state, 0x24) == 0.0f && single(state, 0x28) == 2.0f);
    Require(dword(state, 0x68) == ((1u << 16) | chain0c));

    std::memset(commands, 0xCC, sizeof(commands));
    std::memset(state, 0x5A, sizeof(state));
    batch = {commands, 0, sizeof(commands)};
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(nullptr, 0, 0, 0, inputBuf, state, 1.0f, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&batch, 0, 0, 2, inputBuf, state, 1.0f, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&batch, 0, 0, 0, nullptr, state, 1.0f, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&batch, 0, 0, 0, inputBuf, nullptr, 1.0f, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&batch, 0, 0, 0, inputBuf, state, 1.0f, 0, nullptr) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&batch, 2, 0, 0, inputBuf, state, 1.0f, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&batch, 0, 3, 0, inputBuf, state, 1.0f, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&batch, 1, 0, 0, inputBuf, state, 1.0f, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&batch, 0, 0, 0, inputBuf, state, 1.0f, 0x40, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&batch, 0, 0, 0, inputBuf + 4, state, 1.0f, 0, chain) == BadAlignment);
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&batch, 0, 0, 0, inputBuf, state + 4, 1.0f, 0, chain) == BadAlignment);
    chain[0x40] = std::byte{0};
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&batch, 0, 0, 0, inputBuf, state, 1.0f, 0, chain) == BadPointer);
    chain[0x40] = std::byte{1};
    errno = 71;
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(badBatch, 0, 0, 0, inputBuf, state, 1.0f, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&batch, 0, 0, 0, inputBuf, state, 1.0f, 0, badPtr) == BadPointer);
    Require(errno == 71);
    batch = {commands, 0, 23};
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&batch, 0, 0, 0, inputBuf, state, 1.0f, 0, chain) == BatchFull && batch.offset == 0);
    Require(commands[0] == std::byte{0xCC} && state[0] == std::byte{0x5A});
    std::memcpy(state + 0x28, &prevGain, sizeof(prevGain));
    batch = {commands, 0, sizeof(commands)};
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&batch, 1, 1, 1, inputBuf, state, 5.0f, 0, chain) == 0 && batch.offset == 24);
    Require(dword(state, 0x00) == 1u && single(state, 0x24) == 0.015625f && single(state, 0x28) == 5.0f);
    Require(qword(state, 0x50) == address(inputBuf) && dword(state, 0x68) == ((1u << 31) | (chain5c ^ chain0c)));
    Require(qword(commands, 0) == 0x0000000100000006ull && qword(commands, 8) == address(state) && qword(commands, 16) == 0x440Aull);
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&batch, 0, 0, 0, inputBuf, state, 2.0f, 1, chain) == 0 && batch.offset == 48);
    Require(dword(state, 0x00) == 0u && single(state, 0x24) == 0.0f && single(state, 0x28) == 2.0f);
    Require(dword(state, 0x68) == ((1u << 16) | (chain5c ^ chain0c)));
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&batch, 0, 1, 0, inputBuf, state, 2.0f, 0, chain) == 0 && batch.offset == 72);
    Require(dword(state, 0x68) == (chain5c ^ chain0c));
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&batch, 0, 2, 0, inputBuf, state, 2.0f, 0, chain) == 0 && batch.offset == 96);
    Require(dword(state, 0x68) == (chain5c ^ chain0c));
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&batch, 1, 2, 1, inputBuf, state, 2.0f, 0, chain) == 0 && batch.offset == 120);
    Require(dword(state, 0x68) == ((1u << 31) | (chain5c ^ chain0c)));

    std::memset(commands, 0xCC, sizeof(commands));
    batch = {commands, 0, sizeof(commands)};
    Require(sceAcmChain_Audio3dPO2_RenderDelay(nullptr, 0, 0, inputBuf, outputBuf, delayBuffers, 0, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 0, nullptr, outputBuf, delayBuffers, 0, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 0, inputBuf, nullptr, delayBuffers, 0, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 0, inputBuf, outputBuf, nullptr, 0, 0, chain) == BadPointer);
    const void* nullDelay0[2]{nullptr, delayBuf1};
    const void* nullDelay1[2]{delayBuf0, nullptr};
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 0, inputBuf, outputBuf, nullDelay0, 0, 0, chain) == BadPointer && batch.offset == 0 && batch.buffer_size == sizeof(commands) && commands[0] == std::byte{0xCC});
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 0, inputBuf, outputBuf, nullDelay1, 0, 0, chain) == BadPointer && batch.offset == 0 && batch.buffer_size == sizeof(commands) && commands[0] == std::byte{0xCC});
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 0, inputBuf, outputBuf, delayBuffers, 0, 0, nullptr) == BadPointer);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 2, 0, inputBuf, outputBuf, delayBuffers, 0, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 3, inputBuf, outputBuf, delayBuffers, 0, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 1, 0, inputBuf, outputBuf, delayBuffers, 0, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 0, inputBuf, outputBuf, delayBuffers, 2, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 0, inputBuf, outputBuf, delayBuffers, 0, 0x80, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 0, inputBuf + 4, outputBuf, delayBuffers, 0, 0, chain) == BadAlignment);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 0, inputBuf, outputBuf + 4, delayBuffers, 0, 0, chain) == BadAlignment);
    const void* badAlignDelay0[2]{delayBuf0 + 4, delayBuf1};
    const void* badAlignDelay1[2]{delayBuf0, delayBuf1 + 4};
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 0, inputBuf, outputBuf, badAlignDelay0, 0, 0, chain) == BadAlignment);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 0, inputBuf, outputBuf, badAlignDelay1, 0, 0, chain) == BadAlignment);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 0, reinterpret_cast<const void*>((~std::uintptr_t{0}) - 0xfffu), outputBuf, delayBuffers, 0, 0, chain) == BadPointer && batch.offset == 0 && batch.buffer_size == sizeof(commands) && commands[0] == std::byte{0xCC});
    errno = 71;
    Require(sceAcmChain_Audio3dPO2_RenderDelay(badBatch, 0, 0, inputBuf, outputBuf, delayBuffers, 0, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 0, inputBuf, outputBuf, reinterpret_cast<const void* const*>(0x10), 0, 0, chain) == BadPointer);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 0, inputBuf, outputBuf, delayBuffers, 0, 0, badPtr) == BadPointer);
    Require(errno == 71);
    batch = {commands, 0, 0x97};
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 0, inputBuf, outputBuf, delayBuffers, 0, 0, chain) == BatchFull && batch.offset == 0 && batch.buffer_size == 0x97);
    Require(commands[0] == std::byte{0xCC});
    batch = {commands, 0, sizeof(commands)};
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 0, inputBuf, outputBuf, delayBuffers, 1, 0x7f, chain) == 0);
    Require(batch.offset == 24 && batch.buffer_size == sizeof(commands) - 0x80);
    const std::byte* const delayDesc0 = commands + sizeof(commands) - 0x80;
    Require(qword(commands, 0) == 0x008000000000000Dull && qword(commands, 8) == address(delayDesc0) && qword(commands, 16) == 0x0Aull);
    Require(qword(delayDesc0, 0x00) == address(outputBuf) && qword(delayDesc0, 0x08) == address(inputBuf));
    Require(qword(delayDesc0, 0x10) == address(delayBuf0) && qword(delayDesc0, 0x18) == address(delayBuf1));
    Require(qword(delayDesc0, 0x20) == address(inputBuf) + 0x1800);
    Require(dword(delayDesc0, 0x28) == 0x80u && dword(delayDesc0, 0x2c) == ((0x7fu << 16) | (chain60 ^ chain0c)));
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 1, 2, inputBuf, outputBuf, delayBuffers, 0, 0x03, chain) == 0);
    Require(batch.offset == 48 && batch.buffer_size == sizeof(commands) - 0x100);
    const std::byte* const delayDesc1 = commands + sizeof(commands) - 0x100;
    Require(qword(commands, 24) == 0x008000000000000Dull && qword(commands, 32) == address(delayDesc1) && qword(commands, 40) == 0x0Aull);
    Require(dword(delayDesc1, 0x28) == 0x60u && dword(delayDesc1, 0x2c) == ((0x03u << 16) | (chain5c ^ chain0c)));
    batch = {commands, 0, sizeof(commands)};
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 0, inputBuf, outputBuf, delayBuffers, 0, 0, chain) == 0);
    Require(dword(commands + sizeof(commands) - 0x80, 0x28) == 0u);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 1, inputBuf, outputBuf, delayBuffers, 1, 0, chain) == 0);
    Require(dword(commands + sizeof(commands) - 0x100, 0x28) == 0u);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 1, 1, inputBuf, outputBuf, delayBuffers, 0, 0, chain) == 0);
    Require(dword(commands + sizeof(commands) - 0x180, 0x28) == 0x60u);
    batch = {commands, 0, sizeof(commands)};
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 1, 2, inputBuf, outputBuf, delayBuffers, 1, 0, chain) == 0);
    Require(dword(commands + sizeof(commands) - 0x80, 0x28) == 0u);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&batch, 0, 2, inputBuf, outputBuf, delayBuffers, 0, 0, chain) == 0);
    Require(dword(commands + sizeof(commands) - 0x100, 0x28) == 0u);
    AcmBatchInfo nullBufBatch{nullptr, 0, sizeof(commands)};
    Require(sceAcmChain_Audio3dPO1_Clear(&nullBufBatch, 0, chain) == BadPointer && nullBufBatch.offset == 0);
    Require(sceAcmChain_Audio3dPO1_Output(&nullBufBatch, outputBuf, 0, chain) == BadPointer && nullBufBatch.offset == 0);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&nullBufBatch, 0, 0, inputBuf, outputBuf, delayBuffers, 0, 0, chain) == BadPointer && nullBufBatch.offset == 0 && nullBufBatch.buffer_size == sizeof(commands));
}

struct PausedContextCreate {
    std::uintptr_t target;
    bool protectReadOnly;
    bool hit = false;
    std::promise<void> entered;
    std::future<void> resume;
};

static PausedContextCreate* pausedCreate;

static void PauseContextCreateWrite(std::uintptr_t address, std::size_t) {
    auto* const state = pausedCreate;
    if (!state || state->hit || address != state->target) return;
    state->hit = true;
    state->entered.set_value();
    state->resume.wait();
    if (state->protectReadOnly) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        const auto pageMask = ~(static_cast<std::uintptr_t>(info.dwPageSize) - 1);
        auto* const page = reinterpret_cast<void*>(address & pageMask);
        DWORD oldProtect = 0;
        Require(VirtualProtect(page, info.dwPageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        const auto pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        auto* const page = reinterpret_cast<void*>(address & ~(pageSize - 1));
        Require(mprotect(page, pageSize, PROT_READ) == 0);
#endif
    }
}

static void TestContextCreatePublicationAndBounds() {
    using namespace std::chrono_literals;
    constexpr std::uint32_t noBatch = 0xFFFFFFFFu;
#ifdef _WIN32
    SYSTEM_INFO sysInfo{};
    GetSystemInfo(&sysInfo);
    const std::size_t pageSize = sysInfo.dwPageSize;
    auto* const pages = static_cast<std::byte*>(VirtualAlloc(nullptr, 2 * pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    DWORD oldProtect = 0;
    Require(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
    const long nativePage = sysconf(_SC_PAGESIZE);
    Require(nativePage > 0);
    const std::size_t pageSize = static_cast<std::size_t>(nativePage);
    auto* const pages = static_cast<std::byte*>(mmap(nullptr, 2 * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(pages != MAP_FAILED);
    Require(mprotect(pages + pageSize, pageSize, PROT_NONE) == 0);
#endif
    auto* const straddling = pages + pageSize - sizeof(AcmContextId) / 2;
    straddling[0] = std::byte{0xAB};
    straddling[1] = std::byte{0xCD};
    errno = 71;
    Require(sceAcmContextCreate(reinterpret_cast<AcmContextId*>(straddling)) == BadPointer);
    Require(errno == 71);
    Require(straddling[0] == std::byte{0xAB} && straddling[1] == std::byte{0xCD});

    AcmContextId probe = 0;
    Require(sceAcmContextCreate(&probe) == 0 && probe != 0);
    Require(sceAcmContextDestroy(probe) == 0);

    auto* const created = reinterpret_cast<AcmContextId*>(pages);
    const auto runPaused = [&](AcmContextId expectedId, bool protectReadOnly, AcmContextId sentinel) {
        *created = sentinel;
        std::promise<void> resume;
        PausedContextCreate pause{reinterpret_cast<std::uintptr_t>(created), protectReadOnly, false, {}, resume.get_future()};
        auto entered = pause.entered.get_future();
        pausedCreate = &pause;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(PauseContextCreateWrite);
        int createErrno = 0;
        auto creator = std::async(std::launch::async, [&] {
            errno = 73;
            const int rc = sceAcmContextCreate(created);
            createErrno = errno;
            return rc;
        });
        const auto reached = entered.wait_for(5s);
        const int waitWhilePaused = sceAcmBatchWait(expectedId, noBatch, 0);
        resume.set_value();
        const int createResult = creator.get();
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        pausedCreate = nullptr;
        Require(reached == std::future_status::ready);
        Require(waitWhilePaused == 0);
        Require(createErrno == 73);
        return createResult;
    };

    AcmContextId expectedId = probe + 1;
    if (expectedId == 0) expectedId = 1;
    Require(runPaused(expectedId, false, 0xDEADBEEFu) == 0);
    Require(*created == expectedId);
    Require(sceAcmBatchWait(expectedId, noBatch, 0) == 0);
    Require(sceAcmContextDestroy(expectedId) == 0);

    expectedId = expectedId + 1;
    if (expectedId == 0) expectedId = 1;
    Require(runPaused(expectedId, true, 0xCAFEBABEu) == BadPointer);
    Require(*created == 0xCAFEBABEu);
    Require(sceAcmBatchWait(expectedId, noBatch, 0) == BadContext);
    Require(sceAcmContextDestroy(expectedId) == BadContext);

#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, 2 * pageSize);
#endif
}

int main() {
    TestForwardTransformExecution();
    TestHalfOutputRounding();
    TestInverseTransformExecution();
    TestInverseTransformExecution(true);
    TestInverseTransformExecution(true, true);
    TestIndependentContexts(false);
    TestIndependentContexts(true);
    TestContextCreatePublicationAndBounds();
    auto* badContext = reinterpret_cast<AcmContextId*>(static_cast<std::uintptr_t>(0x10));
    auto* badBatch = reinterpret_cast<AcmBatchId*>(static_cast<std::uintptr_t>(0x10));
    auto* badError = reinterpret_cast<AcmBatchError*>(static_cast<std::uintptr_t>(0x10));
    Require(sceAcmContextCreate(nullptr) == BadPointer);
    Require(sceAcmContextCreate(badContext) == BadPointer);
    Require(sceAcmContextDestroy(0) == BadContext);
    Require(sceAcmContextDestroy(999999) == BadContext);

    std::uint32_t context1 = 0;
    Require(sceAcmContextCreate(&context1) == 0 && context1 != 0);
    errno = 0;
    Require(sceAcmContextCreate(reinterpret_cast<std::uint32_t*>(0x10)) == BadPointer);
    Require(errno == 0);

    std::uint32_t context2 = 0;
    Require(sceAcmContextCreate(&context2) == 0 && context2 != 0 && context2 != context1);

    constexpr std::uint32_t noBatch = 0xFFFFFFFFu;
    Require(sceAcmBatchWait(0, noBatch, noBatch) == BadContext);
    Require(sceAcmBatchWait(999999, noBatch, noBatch) == BadContext);
    Require(sceAcmBatchWait(context2, noBatch, noBatch) == 0);
    for (const std::uint32_t unknown : {0u, 1u, noBatch - 1}) {
        bool refused = false;
        try {
            static_cast<void>(sceAcmBatchWait(context2, unknown, noBatch));
        } catch (const std::exception&) {
            refused = true;
        }
        Require(refused);
    }

    std::uint32_t batch1 = 0;
    AcmBatchError validError{};
    Require(sceAcmBatchStartBuffer(0, nullptr, 0, nullptr, &batch1) == BadContext);
    Require(sceAcmBatchStartBuffer(999999, nullptr, 0, nullptr, &batch1) == BadContext);
    Require(sceAcmBatchStartBuffer(context1, nullptr, 0, nullptr, nullptr) == BadPointer);
    Require(sceAcmBatchStartBuffer(context1, nullptr, 0, badError, &batch1) == BadPointer);
    Require(sceAcmBatchStartBuffer(context1, nullptr, 0, &validError, &batch1) == BadPointer);
    Require(Faults("sceAcmBatchStartBuffer", [&] { sceAcmBatchStartBuffer(context1, nullptr, 0, nullptr, badBatch); }));
    Require(sceAcmBatchStartBuffer(context1, nullptr, 0, nullptr, &batch1) == 0 && batch1 != 0);
    errno = 0;
    Require(Faults("sceAcmBatchStartBuffer", [&] { sceAcmBatchStartBuffer(context1, nullptr, 0, nullptr, reinterpret_cast<std::uint32_t*>(0x10)); }));
    Require(Faults("sceAcmBatchStartBuffer", [&] { sceAcmBatchStartBuffer(context1, nullptr, 8, nullptr, badBatch); }));
    Require(errno == 0);
    Require(sceAcmBatchStartBuffer(context1, nullptr, 0, reinterpret_cast<AcmBatchError*>(0x10), &batch1) == BadPointer);
    Require(errno == 0);

    Require(sceAcmBatchWait(0, batch1, 0) == BadContext);
    Require(sceAcmBatchWait(999999, batch1, 0) == BadContext);
    Require(sceAcmBatchWait(context1, batch1, 0) == 0);
    Require(sceAcmBatchWait(context1, batch1, 0) == 0);

    std::uint32_t batch2 = 0;
    const AcmBatchInfo* const noInfos[1] = {nullptr};
    const AcmBatchInfo emptyInfo{};
    const AcmBatchInfo* const emptyInfos[1] = {&emptyInfo};
    Require(sceAcmBatchStartBuffers(0, 0, nullptr, nullptr, &batch2) == BadPointer);
    Require(sceAcmBatchStartBuffers(context2, 0, nullptr, nullptr, &batch2) == BadPointer && batch2 == 0);
    Require(sceAcmBatchStartBuffers(context2, 1, nullptr, nullptr, &batch2) == BadPointer && batch2 == 0);
    Require(sceAcmBatchStartBuffers(0, 0, noInfos, nullptr, &batch2) == BadContext);
    Require(sceAcmBatchStartBuffers(999999, 0, noInfos, nullptr, &batch2) == BadContext);
    Require(sceAcmBatchStartBuffers(context2, 0, noInfos, nullptr, nullptr) == BadPointer);
    Require(sceAcmBatchStartBuffers(context2, 0, noInfos, badError, &batch2) == BadPointer);
    Require(sceAcmBatchStartBuffers(context2, 0, noInfos, &validError, &batch2) == BadPointer);
    Require(Faults("sceAcmBatchStartBuffers", [&] { sceAcmBatchStartBuffers(context2, 0, noInfos, nullptr, badBatch); }));
    Require(sceAcmBatchStartBuffers(context2, 0, noInfos, nullptr, &batch2) == 0 && batch2 == 1);
    errno = 0;
    Require(Faults("sceAcmBatchStartBuffers", [&] { sceAcmBatchStartBuffers(context2, 0, noInfos, nullptr, reinterpret_cast<std::uint32_t*>(0x10)); }));
    Require(Faults("sceAcmBatchStartBuffers", [&] { sceAcmBatchStartBuffers(context2, 2, noInfos, nullptr, badBatch); }));
    Require(errno == 0);
    Require(sceAcmBatchStartBuffers(context2, 0, noInfos, reinterpret_cast<AcmBatchError*>(0x10), &batch2) == BadPointer);
    Require(errno == 0);
    Require(sceAcmBatchWait(context2, batch2, 0) == 0);
    Require(sceAcmBatchWait(context2, noBatch, noBatch) == 0);
    std::uint32_t nextBatch = 0;
    Require(sceAcmBatchStartBuffer(context1, nullptr, 8, nullptr, &nextBatch) == BadPointer && nextBatch == 0);
    Require(sceAcmBatchStartBuffer(context1, nullptr, 0, nullptr, &nextBatch) == 0 && nextBatch == batch1 + 1);
    bool unknownBatch = false;
    try {
        static_cast<void>(sceAcmBatchWait(context2, nextBatch, 0));
    } catch (const std::exception&) {
        unknownBatch = true;
    }
    Require(unknownBatch);
    Require(sceAcmBatchStartBuffers(context2, 0, emptyInfos, nullptr, &batch2) == 0 && batch2 == 2);

    Require(sceAcm_ConvReverb_SharedInput(nullptr, 0, nullptr, 0, nullptr, nullptr, nullptr) == BadPointer);
    Require(sceAcm_FFT(nullptr, 0, 0, 0, nullptr, 0, nullptr, 0) == BadPointer);
    alignas(128) std::byte commands[256]{};
    alignas(128) std::uint32_t sourceData[512]{};
    alignas(128) const void* sources[16]{sourceData};
    alignas(128) void* outputs[16]{sourceData};
    AcmBatchInfo commandBatch{commands, 0, sizeof(commands)};
    Require(sceAcm_Panner(&commandBatch, 0, sources, 0, 0, 1, sources, sources, nullptr, outputs) == BadPointer);
    sourceData[0] = 2;
    Require(sceAcm_Panner(&commandBatch, 1, sources, 0, 0, 1, sources, sources, nullptr, outputs) == BadPointer);
    sourceData[0] = 0;
    outputs[0] = reinterpret_cast<std::byte*>(sourceData) + 4;
    Require(sceAcm_Panner(&commandBatch, 1, sources, 0, 0, 1, sources, sources, nullptr, outputs) == static_cast<int>(0x8194000A));
    outputs[0] = sourceData;
    Require(sceAcm_Panner(&commandBatch, 1, sources, 2, 1, 1, sources, sources, nullptr, outputs) == 0);
    Require(commandBatch.offset == 32 && commandBatch.buffer_size == 128);
    AcmBatchId pannerBatch = 0;
    Require(sceAcmBatchStartBuffer(context1, commandBatch.buffer, commandBatch.offset, nullptr, &pannerBatch) == 0 && pannerBatch != 0);
    Require(sceAcmBatchWait(context1, pannerBatch, 0) == 0);
    TestRingAdvance();
    TestAudio3dChainEncoders();
    std::uint64_t commandWords[4];
    std::memcpy(commandWords, commands, sizeof(commandWords));
    Require(commandWords[0] == ((std::uint64_t{1} << 34) | (std::uint64_t{1} << 36) | 0x01010300));
    Require(commandWords[1] == 0x8000000000000D && commandWords[2] == reinterpret_cast<std::uintptr_t>(commands + 128) && commandWords[3] == 10);
    std::uint64_t descriptor[16];
    std::memcpy(descriptor, commands + 128, sizeof(descriptor));
    Require(descriptor[0] == 1 && descriptor[1] == 0 && descriptor[2] == reinterpret_cast<std::uintptr_t>(outputs));
    Require(descriptor[3] == reinterpret_cast<std::uintptr_t>(sources) && descriptor[4] == 0x100000002 && descriptor[5] == 1);
    Require(descriptor[6] == reinterpret_cast<std::uintptr_t>(sources) && descriptor[7] == reinterpret_cast<std::uintptr_t>(sources));
    for (std::size_t index = 8; index < 16; ++index) Require(descriptor[index] == 0);
    commandBatch = {commands, 0, sizeof(commands)};
    Require(sceAcm_FFT(&commandBatch, 512, 0, 0, sources, 0, outputs, 0) == BadPointer);
    Require(sceAcm_FFT(&commandBatch, 768, 1, 0, sources, 0, outputs, 0) == BadPointer);
    Require(sceAcm_FFT(&commandBatch, 4096, 1, 0, sources, 0, outputs, 0) == BadPointer);
    Require(sceAcm_FFT(&commandBatch, 512, 1, 2, sources, 0, outputs, 0) == BadPointer);
    Require(sceAcm_FFT(&commandBatch, 512, 1, 0, sources, 2, outputs, 0) == BadPointer);
    Require(sceAcm_FFT(&commandBatch, 512, 1, 0, nullptr, 0, outputs, 0) == BadPointer);
    Require(sceAcm_FFT(&commandBatch, 512, 1, 0, sources, 0, nullptr, 0) == BadPointer);
    Require(sceAcm_FFT(&commandBatch, 2048, 1, 0, sources, 0, outputs, 0) == BadPointer);
    Require(sceAcm_FFT(&commandBatch, 512, 1, 0, sources, 0, outputs, 3) == BadPointer);
    Require(sceAcm_FFT(&commandBatch, 512, 1, 0, sources, 0, outputs, 0) == 0);
    Require(commandBatch.offset == 72 && commandBatch.buffer_size == sizeof(commands));
    std::uint64_t fftWords[9];
    std::memcpy(fftWords, commands, sizeof(fftWords));
    Require(fftWords[0] == 0x38050800 && fftWords[1] == 0xD0A);
    Require(fftWords[2] == 0x800000006 && fftWords[3] == reinterpret_cast<std::uintptr_t>(sourceData));
    Require(fftWords[4] == 0x20A && fftWords[5] == 0xB0A && fftWords[6] == 0x80A);
    Require(fftWords[7] == 0x800000008 && fftWords[8] == reinterpret_cast<std::uintptr_t>(sourceData));
    AcmBatchId submitted = 0;
    Require(sceAcmBatchStartBuffer(context1, commandBatch.buffer, commandBatch.offset, nullptr, &submitted) == 0 && submitted != 0);
    Require(sceAcmBatchWait(context1, submitted, 0) == 0);
    const AcmBatchInfo* const complexDescriptors[]{&commandBatch};
    submitted = 0;
    Require(sceAcmBatchStartBuffers(context1, 0, complexDescriptors, nullptr, &submitted) == 0 && submitted != 0);
    Require(sceAcmBatchWait(context1, submitted, 0) == 0);
    alignas(128) std::byte realCommands[128]{};
    AcmBatchInfo realBatch{realCommands, 0, sizeof(realCommands)};
    Require(sceAcm_FFT(&realBatch, 512, 1, 0, sources, 0, outputs, 1) == 0 && realBatch.offset == 72);
    Require(sceAcmBatchStartBuffer(context1, realBatch.buffer, realBatch.offset, nullptr, &submitted) == 0 && submitted != 0);
    Require(sceAcmBatchWait(context1, submitted, 0) == 0);
    const AcmBatchInfo emptyDescriptor{};
    const AcmBatchInfo* const validDescriptors[]{&commandBatch, &emptyDescriptor};
    submitted = 0;
    Require(sceAcmBatchStartBuffers(context1, 2, validDescriptors, nullptr, &submitted) == 0 && submitted != 0);
    Require(sceAcmBatchWait(context1, submitted, 0) == 0);
    Require(commandBatch.offset == sizeof(fftWords) && commandBatch.buffer_size == sizeof(commands));
    Require(std::memcmp(fftWords, commands, sizeof(fftWords)) == 0);

    const AcmBatchId validSubmission = submitted;
    const AcmBatchInfo shortDescriptor{commands, sizeof(fftWords), sizeof(fftWords) - 1};
    const AcmBatchInfo* const shortDescriptors[]{&commandBatch, &shortDescriptor};
    const AcmBatchInfo* const missingDescriptors[]{&commandBatch, nullptr};
    const AcmBatchInfo* const unreadableDescriptors[]{reinterpret_cast<const AcmBatchInfo*>(0x10)};
    errno = 71;
    Require(sceAcmBatchStartBuffer(context1, nullptr, sizeof(fftWords), nullptr, &submitted) == BadPointer);
    Require(sceAcmBatchStartBuffer(context1, reinterpret_cast<const void*>(0x10), sizeof(fftWords), nullptr, &submitted) == BadPointer);
    Require(sceAcmBatchStartBuffers(context1, 2, shortDescriptors, nullptr, &submitted) == BadPointer);
    Require(sceAcmBatchStartBuffers(context1, 2, missingDescriptors, nullptr, &submitted) == BadPointer);
    Require(sceAcmBatchStartBuffers(context1, 1, unreadableDescriptors, nullptr, &submitted) == BadPointer);
    Require(submitted == validSubmission && errno == 71);
    commandBatch = {commands, 0, 71};
    Require(sceAcm_FFT(&commandBatch, 512, 1, 0, sources, 0, outputs, 0) == static_cast<int>(0x81940009));
    Require(commandBatch.offset == 0);
    commandBatch = {commands, 0, sizeof(commands)};
    Require(sceAcm_FFT(&commandBatch, 2048, 1, 1, sources, 1, outputs, 9) == 0);
    std::memcpy(fftWords, commands, sizeof(fftWords));
    Require(fftWords[0] == 0xA00 && fftWords[1] == 0x80A && fftWords[2] == 0x800000006 && fftWords[4] == 0x20A && fftWords[5] == 0x60A && fftWords[6] == 0x50A);
    commandBatch = {commands, 0, sizeof(commands)};
    Require(sceAcm_FFT(&commandBatch, 256, 1, 0, sources, 0, outputs, 1) == 0 && commandBatch.offset == 72);
    std::memcpy(fftWords, commands, sizeof(fftWords));
    Require(fftWords[0] == 0x39030700 && fftWords[1] == 0xD0A && fftWords[2] == 0x200000006);
    Require(fftWords[4] == 0xA && fftWords[5] == 0xA0A && fftWords[6] == 0x80A && fftWords[7] == 0x400000008);
    std::uint64_t ifftWords[10];
    commandBatch = {commands, 0, sizeof(commands)};
    Require(sceAcm_IFFT(nullptr, 1024, 1, 1, sources, 0, outputs, 1) == BadPointer);
    Require(sceAcm_IFFT(&commandBatch, 1024, 1, 1, sources, 0, outputs, 5) == BadPointer);
    Require(sceAcm_IFFT(&commandBatch, 1024, 1, 1, sources, 0, outputs, 3) == 0 && commandBatch.offset == 88);
    commandBatch = {commands, 0, sizeof(commands)};
    Require(sceAcm_IFFT(&commandBatch, 1024, 1, 1, sources, 0, outputs, 1) == 0 && commandBatch.offset == 80);
    std::memcpy(ifftWords, commands, sizeof(ifftWords));
    Require(ifftWords[0] == 0x32880900 && ifftWords[1] == 0xD0A && ifftWords[2] == 0x800000006 && ifftWords[3] == reinterpret_cast<std::uintptr_t>(sourceData));
    Require(ifftWords[4] == 0x50A && ifftWords[5] == 0xC0A && ifftWords[6] == 0x60A);
    Require(ifftWords[7] == 0x0800001000000009 && ifftWords[8] == 0 && ifftWords[9] == reinterpret_cast<std::uintptr_t>(sourceData));
    commandBatch = {commands, 0, sizeof(commands)};
    Require(sceAcm_IFFT(&commandBatch, 2048, 1, 0, sources, 1, outputs, 0) == 0 && commandBatch.offset == 72);
    std::memcpy(ifftWords, commands, sizeof(ifftWords));
    Require(ifftWords[0] == 0x2C100A00 && ifftWords[1] == 0x80A && ifftWords[4] == 0x10A && ifftWords[5] == 0x70A && ifftWords[6] == 0x50A);
    sources[1] = sourceData;
    outputs[1] = sourceData;
    for (const auto size : {256, 512, 1024, 2048}) {
        for (std::int32_t inputFormat = 0; inputFormat < 2; ++inputFormat) {
            for (std::int32_t outputFormat = 0; outputFormat < 2; ++outputFormat) {
                for (std::int32_t flags = 0; flags < 16; ++flags) {
                    commandBatch = {commands, 0, sizeof(commands)};
                    const auto result = sceAcm_FFT(&commandBatch, size, 1, inputFormat, sources, outputFormat, outputs, flags);
                    if ((flags & 3) == 3 || (size == 2048 && !(flags & 1))) {
                        Require(result == BadPointer && commandBatch.offset == 0);
                    } else {
                        Require(result == 0 && commandBatch.offset == 72 + ((flags & 2) ? 8 : 0) + ((flags & 4) ? 8 : 0));
                    }
                    commandBatch = {commands, 0, sizeof(commands)};
                    const auto inverseResult = sceAcm_IFFT(&commandBatch, size, 1, inputFormat, sources, outputFormat, outputs, flags);
                    if ((flags & 5) == 5) {
                        Require(inverseResult == BadPointer && commandBatch.offset == 0);
                    } else {
                        Require(inverseResult == 0 && commandBatch.offset == 72 + ((flags & 2) ? 8 : 0) + ((flags & 5) ? 8 : 0));
                    }
                }
            }
        }
    }
    commandBatch = {commands, 0, 152};
    Require(sceAcm_Panner(&commandBatch, 1, sources, 0, 0, 1, sources, sources, nullptr, outputs) == static_cast<int>(0x81940009));
    Require(commandBatch.offset == 0 && commandBatch.buffer_size == 152);

    const auto qword = [](const std::byte* base, std::size_t position) { std::uint64_t value; std::memcpy(&value, base + position, sizeof(value)); return value; };
    const auto dword = [](const std::byte* base, std::size_t position) { std::uint32_t value; std::memcpy(&value, base + position, sizeof(value)); return value; };
    const auto single = [](const std::byte* base, std::size_t position) { float value; std::memcpy(&value, base + position, sizeof(value)); return value; };
    const auto address = [](const void* pointer) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)); };
    alignas(128) static std::byte reverbMemory[0x10000];
    alignas(128) static std::byte reverbCommands[4096];
    std::byte* const memory = reverbMemory;
    const std::byte* const descriptor0 = reverbCommands + sizeof(reverbCommands) - 0x280;
    const std::byte* const descriptor1 = reverbCommands + sizeof(reverbCommands) - 0x500;
    AcmReverbBuffer historyBlocks[2]{{memory, nullptr}, {memory + 0x4000, nullptr}};
    const AcmReverbBuffer* historyChannels[2]{&historyBlocks[0], &historyBlocks[1]};
    const void* inputChannels[2]{memory + 0x8000, memory + 0x8080};
    AcmReverbInput reverbInput{512, 4, 2, 0, 0, 0, historyChannels, inputChannels, 0};
    AcmReverbBuffer filterBlocks[4]{{memory + 0x9000, nullptr}, {memory + 0x9080, nullptr}, {memory + 0x9100, nullptr}, {memory + 0x9180, nullptr}};
    const AcmReverbBuffer* filterChannelsA[2]{&filterBlocks[0], &filterBlocks[1]};
    const AcmReverbBuffer* filterChannelsB[2]{&filterBlocks[2], &filterBlocks[3]};
    AcmReverbFilter filterA{512, 3, 2, 0, nullptr, filterChannelsA};
    AcmReverbFilter filterB{512, 5, 2, 0, nullptr, filterChannelsB};
    void* workspaceA[2]{memory + 0xA000, memory + 0xA080};
    void* samplesA[2]{memory + 0xB000, memory + 0xB080};
    void* workspaceB[2]{memory + 0xA100, memory + 0xA180};
    void* samplesB[2]{memory + 0xB100, memory + 0xB180};
    AcmReverbOutput outputA{512, 2, samplesA, workspaceA, 1.0f, 1.0f, nullptr};
    AcmReverbOutput outputB{512, 2, samplesB, workspaceB, 1.0f, 1.0f, nullptr};
    const AcmReverbFilter* reverbFilters[2]{&filterA, &filterB};
    const AcmReverbOutput* reverbOutputs[2]{&outputA, &outputB};
    const float reverbGains[2]{0.5f, 0.25f};
    AcmBatchInfo reverbBatch{reverbCommands, 0, sizeof(reverbCommands)};
    const auto ringIs = [&reverbInput](std::uint32_t current, std::uint32_t available) { return reverbInput.currentBlock == current && reverbInput.availableBlocks == available; };
    const auto reverb = [&](std::uint32_t outputCount, const AcmReverbFilter* const* filters, const AcmReverbOutput* const* outputs) { return sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, &reverbInput, outputCount, filters, reverbGains, outputs); };

    AcmReverbInput unreadableBatchInput = reverbInput;
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(reinterpret_cast<AcmBatchInfo*>(0x10), 1, &unreadableBatchInput, 1, reverbFilters, reverbGains, reverbOutputs); }));
    Require(sceAcm_ConvReverb_SharedInput(nullptr, 1, &reverbInput, 1, reverbFilters, reverbGains, reverbOutputs) == BadPointer);
    Require(sceAcm_ConvReverb_SharedInput(&reverbBatch, 0, &reverbInput, 1, reverbFilters, reverbGains, reverbOutputs) == BadPointer);
    Require(sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, nullptr, 1, reverbFilters, reverbGains, reverbOutputs) == BadPointer);
    Require(reverb(1, nullptr, reverbOutputs) == BadPointer);
    AcmReverbInput guardedInput = reverbInput;
    errno = 0;
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, reinterpret_cast<AcmReverbInput*>(0x10), 1, reverbFilters, reverbGains, reverbOutputs); }));
    Require(errno == 0 && guardedInput.currentBlock == 0 && guardedInput.availableBlocks == 0);
    guardedInput.history = reinterpret_cast<const AcmReverbBuffer* const*>(0x10);
    errno = 0;
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, &guardedInput, 1, reverbFilters, reverbGains, reverbOutputs); }));
    Require(errno == 0 && guardedInput.currentBlock == 3 && guardedInput.availableBlocks == 1);
    guardedInput.history = historyChannels;
    guardedInput.currentBlock = 0;
    guardedInput.availableBlocks = 0;
    guardedInput.inputChannels = reinterpret_cast<const void* const*>(0x10);
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, &guardedInput, 1, reverbFilters, reverbGains, reverbOutputs); }));
    Require(guardedInput.currentBlock == 3 && guardedInput.availableBlocks == 1);
    guardedInput.inputChannels = inputChannels;
    guardedInput.currentBlock = 0;
    guardedInput.availableBlocks = 0;
    historyChannels[0] = reinterpret_cast<const AcmReverbBuffer*>(0x10);
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, &guardedInput, 1, reverbFilters, reverbGains, reverbOutputs); }));
    Require(guardedInput.currentBlock == 3 && guardedInput.availableBlocks == 1);
    historyChannels[0] = &historyBlocks[0];
    guardedInput.currentBlock = 0;
    guardedInput.availableBlocks = 0;
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, &guardedInput, 1, reinterpret_cast<const AcmReverbFilter* const*>(0x10), reverbGains, reverbOutputs); }));
    Require(guardedInput.currentBlock == 0 && guardedInput.availableBlocks == 0);
    const AcmReverbFilter* unreadableFilters[2]{reinterpret_cast<const AcmReverbFilter*>(0x10), &filterB};
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, &guardedInput, 2, unreadableFilters, reverbGains, reverbOutputs); }));
    Require(guardedInput.currentBlock == 0 && guardedInput.availableBlocks == 0);
    guardedInput.currentBlock = 0;
    guardedInput.availableBlocks = 0;
    filterChannelsA[0] = reinterpret_cast<const AcmReverbBuffer*>(0x10);
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, &guardedInput, 1, reverbFilters, reverbGains, reverbOutputs); }));
    Require(guardedInput.currentBlock == 3 && guardedInput.availableBlocks == 1);
    filterChannelsA[0] = &filterBlocks[0];
    guardedInput.currentBlock = 0;
    guardedInput.availableBlocks = 0;
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, &guardedInput, 1, reverbFilters, reinterpret_cast<const float*>(0x10), reverbOutputs); }));
    Require(guardedInput.currentBlock == 3 && guardedInput.availableBlocks == 1);
    guardedInput.currentBlock = 0;
    guardedInput.availableBlocks = 0;
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, &guardedInput, 1, reverbFilters, reverbGains, reinterpret_cast<const AcmReverbOutput* const*>(0x10)); }));
    Require(guardedInput.currentBlock == 3 && guardedInput.availableBlocks == 1);
    const AcmReverbOutput* unreadableOutputs[2]{reinterpret_cast<const AcmReverbOutput*>(0x10), &outputB};
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, &guardedInput, 2, reverbFilters, reverbGains, unreadableOutputs); }));
    Require(reverbBatch.offset == 0 && reverbBatch.buffer_size == sizeof(reverbCommands));
    reverbInput.blockSize = 768;
    Require(reverb(1, reverbFilters, reverbOutputs) == BadPointer);
    reverbInput.blockSize = 512;
    filterA.blockCount = 0;
    Require(reverb(1, reverbFilters, reverbOutputs) == BadPointer);
    filterA.blockCount = 3;
    Require(ringIs(0, 0) && reverbBatch.offset == 0);
    std::byte historyBefore[0x8000];
    std::memcpy(historyBefore, memory, sizeof(historyBefore));
    reverbInput.currentBlock = 5;
    reverbInput.availableBlocks = 1;
    Require(reverb(1, reverbFilters, reverbOutputs) == BadPointer && ringIs(5, 1) && reverbBatch.offset == 0);
    Require(std::memcmp(historyBefore, memory, sizeof(historyBefore)) == 0);
    reverbInput.currentBlock = 0;
    reverbInput.availableBlocks = 0;
    reverbInput.blockCount = 0x100000;
    Require(reverb(1, reverbFilters, reverbOutputs) == BadPointer && ringIs(0, 0) && reverbBatch.offset == 0);
    Require(std::memcmp(historyBefore, memory, sizeof(historyBefore)) == 0);
    reverbInput.blockCount = 4;
    Require(reverb(0, reverbFilters, reverbOutputs) == BadPointer && ringIs(3, 1));
    Require(reverb(1, reverbFilters, nullptr) == BadPointer && ringIs(2, 2));
    reverbInput.currentBlock = 0;
    historyBlocks[1].blockMetadata = memory;
    Require(reverb(1, reverbFilters, reverbOutputs) == BadPointer && ringIs(3, 3));
    historyBlocks[1].blockMetadata = nullptr;
    Require(reverbBatch.offset == 0 && reverbBatch.buffer_size == sizeof(reverbCommands));

    reverbInput.currentBlock = 0;
    reverbInput.availableBlocks = 0;
    std::memset(reverbCommands, 0xCC, sizeof(reverbCommands));
    Require(reverb(1, reverbFilters, reverbOutputs) == 0);
    Require(ringIs(3, 1) && reverbBatch.offset == 216 && reverbBatch.buffer_size == sizeof(reverbCommands) - 2 * 0x280);
    Require(qword(reverbCommands, 0) == 0x900 && qword(reverbCommands, 24) == address(inputChannels[0]) && qword(reverbCommands, 64) == address(memory + 0x3000) && qword(reverbCommands, 80) == address(inputChannels[1]) && qword(reverbCommands, 120) == address(memory + 0x7000));
    Require(qword(reverbCommands, 128) == ((std::uint64_t{3} << 45) | (std::uint64_t{1} << 40) | (std::uint64_t{1} << 34) | (std::uint64_t{1} << 23) | (std::uint64_t{1} << 21) | (std::uint64_t{1} << 19) | 0xD00));
    Require(qword(reverbCommands, 136) == 0x028000000000000D && qword(reverbCommands, 144) == address(descriptor0) && qword(reverbCommands, 152) == 0x1030A && qword(reverbCommands, 160) == 0x10A && qword(reverbCommands, 168) == 0x20A);
    Require(qword(reverbCommands, 176) == 0x028000000000000D && qword(reverbCommands, 184) == address(descriptor1) && qword(reverbCommands, 208) == 0x20A);
    Require(qword(descriptor0, 0) == address(memory) && qword(descriptor0, 8) == address(memory + 0x9000) && qword(descriptor0, 16) == 0);
    Require(dword(descriptor0, 0x48) == 1 && dword(descriptor0, 0x4C) == 1 && dword(descriptor0, 0x6C) == 0 && dword(descriptor0, 0xC8) == 3 * 4096 && dword(descriptor0, 0xCC) == 0);
    Require(dword(descriptor0, 0x148) == 4 * 4096 && dword(descriptor0, 0x14C) == 0xFFFFFFFF && qword(descriptor0, 0x80) == 0 && qword(descriptor0, 0x100) == 0 && descriptor0[0x16C] == std::byte{0});
    Require(dword(descriptor0, 0x174) == 1024 && dword(descriptor0, 0x178) == 3 && dword(descriptor0, 0x17C) == 2);
    Require(qword(descriptor0, 0x180) == address(workspaceA[0]) && qword(descriptor0, 0x188) == 0 && single(descriptor0, 0x1C0) == 0.5f && qword(descriptor0, 0x200) == address(samplesA[0]) && qword(descriptor0, 0x240) == 0);
    Require(qword(descriptor1, 0) == address(memory + 0x4000) && qword(descriptor1, 8) == address(memory + 0x9080) && qword(descriptor1, 0x180) == address(workspaceA[1]) && qword(descriptor1, 0x200) == address(samplesA[1]));
    Require(reverb(1, reverbFilters, reverbOutputs) == 0);
    Require(ringIs(2, 2) && reverbBatch.offset == 432 && reverbBatch.buffer_size == sizeof(reverbCommands) - 4 * 0x280);
    const std::byte* const descriptor2 = reverbCommands + sizeof(reverbCommands) - 0x780;
    Require(qword(reverbCommands, 280) == address(memory + 0x2000) && qword(reverbCommands, 360) == address(descriptor2) && dword(descriptor2, 0x48) == 2 && dword(descriptor2, 0xC8) == 2 * 4096);

    reverbInput.currentBlock = 0;
    reverbInput.availableBlocks = 4;
    reverbBatch = {reverbCommands, 0, sizeof(reverbCommands)};
    Require(reverb(2, reverbFilters, reverbOutputs) == 0);
    Require(ringIs(3, 4) && reverbBatch.offset == 216);
    Require(qword(reverbCommands, 128) == ((std::uint64_t{3} << 45) | (std::uint64_t{1} << 40) | (std::uint64_t{1} << 34) | (std::uint64_t{1} << 29) | (std::uint64_t{1} << 23) | (std::uint64_t{1} << 21) | (std::uint64_t{1} << 19) | 0xD00));
    Require(qword(descriptor0, 8) == address(memory + 0x9100) && qword(descriptor0, 16) == address(memory + 0x9000));
    Require(dword(descriptor0, 0x48) == 4 && dword(descriptor0, 0x4C) == 4 && dword(descriptor0, 0x50) == 3 && descriptor0[0x16C] == std::byte{1} && descriptor0[0x16D] == std::byte{0});
    Require(dword(descriptor0, 0x17C) == 3 && dword(descriptor0, 0x178) == 7 && single(descriptor0, 0x1C0) == 0.25f && single(descriptor0, 0x1C4) == 0.5f);
    Require(qword(descriptor0, 0x180) == address(workspaceB[0]) && qword(descriptor0, 0x188) == address(workspaceA[0]) && qword(descriptor0, 0x200) == address(samplesB[0]) && qword(descriptor0, 0x208) == address(samplesA[0]));

    const AcmReverbBuffer* broadcastChannels[9];
    void* broadcastWorkspace[9];
    void* broadcastSamples[9];
    for (std::size_t index = 0; index < 9; ++index) {
        broadcastChannels[index] = &filterBlocks[index % 4];
        broadcastWorkspace[index] = memory + 0xC000 + 0x80 * index;
        broadcastSamples[index] = memory + 0xD000 + 0x80 * index;
    }
    AcmReverbInput monoInput{512, 2, 1, 0, 0, 0, historyChannels, inputChannels, 0};
    AcmReverbFilter broadcastFilter{512, 2, 9, 1, nullptr, broadcastChannels};
    AcmReverbOutput broadcastOutput{512, 9, broadcastSamples, broadcastWorkspace, 1.0f, 1.0f, nullptr};
    const AcmReverbFilter* broadcastFilters[1]{&broadcastFilter};
    const AcmReverbOutput* broadcastOutputs[1]{&broadcastOutput};
    reverbBatch = {reverbCommands, 0, sizeof(reverbCommands)};
    Require(sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, &monoInput, 1, broadcastFilters, nullptr, broadcastOutputs) == 0);
    Require(reverbBatch.offset == 160 && reverbBatch.buffer_size == sizeof(reverbCommands) - 2 * 0x280 && monoInput.currentBlock == 1 && monoInput.availableBlocks == 1);
    Require(qword(reverbCommands, 72) == ((std::uint64_t{2} << 45) | (std::uint64_t{1} << 43) | (std::uint64_t{1} << 33) | (std::uint64_t{1} << 22) | (std::uint64_t{1} << 21) | (std::uint64_t{1} << 17) | 0xD00));
    Require(dword(descriptor0, 0x17C) == 9 && dword(descriptor0, 0x178) == 1 && qword(descriptor0, 0x238) == address(broadcastSamples[7]) && single(descriptor0, 0x1DC) == 1.0f && descriptor0[0x173] == std::byte{7});
    Require(dword(descriptor1, 0x17C) == 2 && qword(descriptor1, 8) == address(memory + 0x9000) && qword(descriptor1, 0x180) == address(broadcastWorkspace[8]) && qword(descriptor1, 0x200) == address(broadcastSamples[8]));

    AcmReverbInput singleInput{512, 4, 1, 0, 0, 0, historyChannels, inputChannels, 0};
    const AcmReverbBuffer* singleFilterChannels[1]{&filterBlocks[0]};
    AcmReverbFilter singleFilter{512, 3, 1, 0, nullptr, singleFilterChannels};
    void* singleWorkspace[1]{memory + 0xA000};
    void* singleSamples[1]{memory + 0xB000};
    AcmReverbOutput singleOutput{512, 1, singleSamples, singleWorkspace, 1.0f, 1.0f, nullptr};
    const AcmReverbFilter* singleFilters[1]{&singleFilter};
    const AcmReverbOutput* singleOutputs[1]{&singleOutput};
    AcmReverbFilter badChannelsFilter = singleFilter;
    badChannelsFilter.channels = reinterpret_cast<const AcmReverbBuffer* const*>(0x10);
    const AcmReverbFilter* badChannelsFilters[1]{&badChannelsFilter};
    reverbBatch = {reverbCommands, 0, sizeof(reverbCommands)};
    errno = 71;
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, &singleInput, 1, badChannelsFilters, nullptr, singleOutputs); }));
    Require(errno == 71 && singleInput.currentBlock == 3 && singleInput.availableBlocks == 1 && reverbBatch.offset == 0);
    singleInput.currentBlock = 0;
    singleInput.availableBlocks = 0;
    AcmReverbOutput badWorkspaceOutput = singleOutput;
    badWorkspaceOutput.workspace = reinterpret_cast<void* const*>(0x10);
    const AcmReverbOutput* badWorkspaceOutputs[1]{&badWorkspaceOutput};
    reverbBatch = {reverbCommands, 0, sizeof(reverbCommands)};
    errno = 71;
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, &singleInput, 1, singleFilters, nullptr, badWorkspaceOutputs); }));
    Require(errno == 71 && singleInput.currentBlock == 3 && singleInput.availableBlocks == 1 && reverbBatch.offset == 0);
    singleInput.currentBlock = 0;
    singleInput.availableBlocks = 0;
    AcmReverbOutput badSamplesOutput = singleOutput;
    badSamplesOutput.samples = reinterpret_cast<void* const*>(0x10);
    const AcmReverbOutput* badSamplesOutputs[1]{&badSamplesOutput};
    reverbBatch = {reverbCommands, 0, sizeof(reverbCommands)};
    errno = 71;
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, &singleInput, 1, singleFilters, nullptr, badSamplesOutputs); }));
    Require(errno == 71 && singleInput.currentBlock == 3 && singleInput.availableBlocks == 1 && reverbBatch.offset == 0);
#ifdef _WIN32
    SYSTEM_INFO fallbackSysInfo{};
    GetSystemInfo(&fallbackSysInfo);
    const std::size_t fallbackPageSize = fallbackSysInfo.dwPageSize;
    auto* const fallbackMem = static_cast<std::byte*>(VirtualAlloc(nullptr, 2 * fallbackPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(fallbackMem != nullptr);
    DWORD fallbackOldProtect = 0;
    Require(VirtualProtect(fallbackMem + fallbackPageSize, fallbackPageSize, PAGE_NOACCESS, &fallbackOldProtect) != 0);
#else
    const long fallbackNativePage = sysconf(_SC_PAGESIZE);
    Require(fallbackNativePage > 0);
    const std::size_t fallbackPageSize = static_cast<std::size_t>(fallbackNativePage);
    auto* const fallbackMem = static_cast<std::byte*>(mmap(nullptr, 2 * fallbackPageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(fallbackMem != MAP_FAILED);
    Require(mprotect(fallbackMem + fallbackPageSize, fallbackPageSize, PROT_NONE) == 0);
#endif
    auto* const fallbackEnd = fallbackMem + fallbackPageSize - 8;
    const AcmReverbBuffer** fallbackFilterChannels = reinterpret_cast<const AcmReverbBuffer**>(fallbackEnd);
    fallbackFilterChannels[0] = &filterBlocks[0];
    AcmReverbFilter fallbackFilter{512, 2, 9, 1, nullptr, fallbackFilterChannels};
    const AcmReverbFilter* fallbackFilters[1]{&fallbackFilter};
    AcmReverbInput fallbackInput{512, 2, 1, 0, 0, 0, historyChannels, inputChannels, 0};
    reverbBatch = {reverbCommands, 0, sizeof(reverbCommands)};
    errno = 71;
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, &fallbackInput, 1, fallbackFilters, nullptr, broadcastOutputs); }));
    Require(errno == 71 && fallbackInput.currentBlock == 1 && fallbackInput.availableBlocks == 1 && reverbBatch.offset == 0);
    void** fallbackWorkspace = reinterpret_cast<void**>(fallbackEnd);
    fallbackWorkspace[0] = memory + 0xC000;
    AcmReverbOutput fallbackOutput{512, 9, broadcastSamples, fallbackWorkspace, 1.0f, 1.0f, nullptr};
    const AcmReverbOutput* fallbackOutputs[1]{&fallbackOutput};
    fallbackInput.currentBlock = 0;
    fallbackInput.availableBlocks = 0;
    reverbBatch = {reverbCommands, 0, sizeof(reverbCommands)};
    errno = 71;
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, &fallbackInput, 1, broadcastFilters, nullptr, fallbackOutputs); }));
    Require(errno == 71 && fallbackInput.currentBlock == 1 && fallbackInput.availableBlocks == 1 && reverbBatch.offset == 0);
    void** fallbackSamples = reinterpret_cast<void**>(fallbackEnd);
    fallbackSamples[0] = memory + 0xD000;
    AcmReverbOutput fallbackSamplesOutput{512, 9, fallbackSamples, broadcastWorkspace, 1.0f, 1.0f, nullptr};
    const AcmReverbOutput* fallbackSamplesOutputs[1]{&fallbackSamplesOutput};
    fallbackInput.currentBlock = 0;
    fallbackInput.availableBlocks = 0;
    reverbBatch = {reverbCommands, 0, sizeof(reverbCommands)};
    errno = 71;
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&reverbBatch, 1, &fallbackInput, 1, broadcastFilters, nullptr, fallbackSamplesOutputs); }));
    Require(errno == 71 && fallbackInput.currentBlock == 1 && fallbackInput.availableBlocks == 1 && reverbBatch.offset == 0);
#ifdef _WIN32
    VirtualFree(fallbackMem, 0, MEM_RELEASE);
#else
    munmap(fallbackMem, 2 * fallbackPageSize);
#endif

    const AcmReverbBuffer* sharedFilterChannel[1]{&filterBlocks[0]};
    AcmReverbFilter sharedFilter{512, 4, 1, 0, nullptr, sharedFilterChannel};
    const AcmReverbFilter* sharedFilters[1]{&sharedFilter};
    reverbInput.sampleFormat = 1;
    reverbInput.currentBlock = 0;
    reverbInput.availableBlocks = 0;
    reverbBatch = {reverbCommands, 0, sizeof(reverbCommands)};
    Require(reverb(1, sharedFilters, reverbOutputs) == 0 && reverbBatch.offset == 216);
    Require(qword(reverbCommands, 24) == address(inputChannels[1]) && qword(reverbCommands, 64) == address(memory + 0x5800) && qword(reverbCommands, 80) == address(inputChannels[0]) && qword(reverbCommands, 120) == address(memory + 0x1800));
    Require(qword(reverbCommands, 128) == ((std::uint64_t{4} << 45) | (std::uint64_t{1} << 39) | (std::uint64_t{1} << 34) | (std::uint64_t{1} << 23) | (std::uint64_t{1} << 20) | (std::uint64_t{1} << 18) | 0xD00));
    Require(dword(descriptor0, 0xC8) == 3 * 2048 && dword(descriptor0, 0x148) == 4 * 2048 && dword(descriptor0, 0x178) == 2 && qword(descriptor1, 8) == address(memory + 0x9000) && qword(descriptor1, 0x200) == address(samplesA[1]));
    reverbInput.sampleFormat = 0;

    reverbInput.blockSize = 128;
    filterA.blockSize = 128;
    outputA.blockSize = 128;
    reverbInput.currentBlock = 0;
    reverbInput.availableBlocks = 0;
    reverbBatch = {reverbCommands, 0, sizeof(reverbCommands)};
    Require(reverb(1, reverbFilters, reverbOutputs) == 0 && ringIs(3, 1) && reverbBatch.offset == 216 && reverbBatch.buffer_size == sizeof(reverbCommands) - 2 * 0x280);
    Require(qword(reverbCommands, 0) == 0x700 && qword(reverbCommands, 8) == 0xD0A && qword(reverbCommands, 16) == 0x200000006 && qword(reverbCommands, 24) == address(inputChannels[0]));
    Require(qword(reverbCommands, 32) == 0xA && qword(reverbCommands, 40) == 0xA0A && qword(reverbCommands, 48) == 0x80A && qword(reverbCommands, 56) == 0x400000008 && qword(reverbCommands, 64) == address(memory + 0xC00));
    Require(qword(reverbCommands, 120) == address(memory + 0x4C00));
    Require(qword(reverbCommands, 128) == ((std::uint64_t{3} << 45) | (std::uint64_t{1} << 40) | (std::uint64_t{1} << 34) | (std::uint64_t{1} << 23) | (std::uint64_t{1} << 21) | (std::uint64_t{1} << 19) | 0xB00));
    Require(qword(reverbCommands, 136) == 0x028000000000000D && qword(reverbCommands, 144) == address(descriptor0) && qword(reverbCommands, 152) == 0x1030A);
    Require(qword(descriptor0, 0) == address(memory) && dword(descriptor0, 0xC8) == 3 * 1024 && dword(descriptor0, 0x148) == 4 * 1024 && dword(descriptor0, 0x174) == 256);
    reverbInput.blockSize = 512;
    filterA.blockSize = 512;
    outputA.blockSize = 512;

    reverbInput.currentBlock = 0;
    reverbInput.availableBlocks = 0;
    reverbBatch = {reverbCommands, 0, 0x280 + 175};
    Require(reverb(1, reverbFilters, reverbOutputs) == static_cast<int>(0x81940009) && ringIs(3, 1));
    Require(reverbBatch.offset == 0 && reverbBatch.buffer_size == 0x280 + 175);
    reverbBatch = {reverbCommands, 0, sizeof(reverbCommands)};
    samplesA[1] = memory + 0xB084;
    Require(reverb(1, reverbFilters, reverbOutputs) == static_cast<int>(0x8194000A));
    samplesA[1] = memory + 0xB080;
    outputA.channelCount = 1;
    Require(reverb(1, reverbFilters, reverbOutputs) == BadPointer);
    filterA.channelCount = 3;
    outputA.channelCount = 3;
    Require(reverb(1, reverbFilters, reverbOutputs) == BadPointer);
    Require(reverbBatch.offset == 0 && reverbBatch.buffer_size == sizeof(reverbCommands));
    commandBatch = {commands, 0, sizeof(commands)};
    std::memset(commands, 0xCC, sizeof(commands));
    Require(sceAcmBatchJobPriority(nullptr, 0) == BadPointer);
    errno = 71;
    Require(sceAcmBatchJobPriority(reinterpret_cast<AcmBatchInfo*>(0x10), 0) == BadPointer);
    Require(errno == 71);
    commandBatch = {reinterpret_cast<void*>(0x10), 0, sizeof(commands)};
    errno = 71;
    Require(sceAcmBatchJobPriority(&commandBatch, 0) == BadPointer);
    Require(errno == 71);
    Require(commandBatch.offset == 0);
    commandBatch = {commands, 0, sizeof(commands)};
    std::memset(commands, 0xCC, sizeof(commands));
    const void* unreadableParameterList[16]{reinterpret_cast<const void*>(0x1000)};
    errno = 0;
    Require(Faults("sceAcm_Panner", [&] { sceAcm_Panner(&commandBatch, 1, reinterpret_cast<const void* const*>(0x1000), 0, 0, 1, sources, sources, nullptr, outputs); }));
    Require(errno == 0 && commandBatch.offset == 0);
    Require(Faults("sceAcm_Panner", [&] { sceAcm_Panner(&commandBatch, 1, sources, 0, 0, 1, reinterpret_cast<const void* const*>(0x1000), sources, nullptr, outputs); }));
    Require(errno == 0 && commandBatch.offset == 0);
    Require(Faults("sceAcm_Panner", [&] { sceAcm_Panner(&commandBatch, 1, sources, 0, 0, 1, sources, reinterpret_cast<const void* const*>(0x1000), nullptr, outputs); }));
    Require(errno == 0 && commandBatch.offset == 0);
    Require(Faults("sceAcm_Panner", [&] { sceAcm_Panner(&commandBatch, 1, sources, 0, 0, 1, sources, sources, nullptr, reinterpret_cast<void* const*>(0x1000)); }));
    Require(errno == 0 && commandBatch.offset == 0);
    Require(Faults("sceAcm_Panner", [&] { sceAcm_Panner(&commandBatch, 1, sources, 0, 0, 1, sources, sources, reinterpret_cast<const void* const*>(0x1000), outputs); }));
    Require(errno == 0 && commandBatch.offset == 0);
    Require(Faults("sceAcm_Panner", [&] { sceAcm_Panner(&commandBatch, 1, sources, 0, 0, 1, unreadableParameterList, sources, nullptr, outputs); }));
    Require(errno == 0 && commandBatch.offset == 0);
    Require(Faults("sceAcm_Panner", [&] { sceAcm_Panner(reinterpret_cast<AcmBatchInfo*>(0x1000), 1, sources, 0, 0, 1, sources, sources, nullptr, outputs); }));
    Require(errno == 0 && commandBatch.offset == 0 && commands[0] == std::byte{0xCC});
    std::memset(commands, 0xCC, sizeof(commands));
    for (const std::size_t capacity : {std::size_t{8}, std::size_t{152}, std::size_t{159}}) {
        AcmBatchInfo shortCommands{commands, 0, capacity};
        Require(sceAcm_Panner(&shortCommands, 1, sources, 0, 0, 1, sources, sources, nullptr, outputs) == static_cast<int>(0x81940009));
        Require(shortCommands.offset == 0 && shortCommands.buffer_size == capacity);
        for (const auto byte : commands) Require(byte == std::byte{0xCC});
    }
    AcmBatchInfo unreadableCommands{reinterpret_cast<void*>(0x1000), 0, sizeof(commands)};
    Require(Faults("sceAcm_Panner", [&] { sceAcm_Panner(&unreadableCommands, 1, sources, 0, 0, 1, sources, sources, nullptr, outputs); }));
    Require(errno == 0 && unreadableCommands.offset == 0 && unreadableCommands.buffer_size == sizeof(commands));
#ifdef _WIN32
    SYSTEM_INFO acmSysInfo{};
    GetSystemInfo(&acmSysInfo);
    const std::size_t acmPageSize = acmSysInfo.dwPageSize;
    auto* const acmReadOnlyMem = static_cast<std::byte*>(VirtualAlloc(nullptr, acmPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(acmReadOnlyMem != nullptr);
#else
    const long acmNativePage = sysconf(_SC_PAGESIZE);
    Require(acmNativePage > 0);
    const std::size_t acmPageSize = static_cast<std::size_t>(acmNativePage);
    auto* const acmReadOnlyMem = static_cast<std::byte*>(mmap(nullptr, acmPageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(acmReadOnlyMem != MAP_FAILED);
#endif
    auto* const readOnlyBatch = reinterpret_cast<AcmBatchInfo*>(acmReadOnlyMem);
    readOnlyBatch->buffer = commands;
    readOnlyBatch->offset = 0;
    readOnlyBatch->buffer_size = sizeof(commands);
    AcmReverbBuffer roHistoryBlock{memory + 0xE000, nullptr};
    const AcmReverbBuffer* roHistory[1]{&roHistoryBlock};
    const void* roInputChannels[1]{memory + 0x8000};
    AcmReverbBuffer roFilterBlock{memory + 0xE080, nullptr};
    const AcmReverbBuffer* roFilterChannels[1]{&roFilterBlock};
    AcmReverbFilter roFilter{512, 1, 1, 0, nullptr, roFilterChannels};
    void* roWorkspace[1]{memory + 0xE100};
    void* roSamples[1]{memory + 0xE200};
    AcmReverbOutput roOutput{512, 1, roSamples, roWorkspace, 1.0f, 1.0f, nullptr};
    const AcmReverbFilter* roFilters[1]{&roFilter};
    const AcmReverbOutput* roOutputs[1]{&roOutput};
    auto* const readOnlyInput = reinterpret_cast<AcmReverbInput*>(acmReadOnlyMem + 0x40);
    readOnlyInput->blockSize = 512;
    readOnlyInput->blockCount = 4;
    readOnlyInput->channelCount = 1;
    readOnlyInput->sampleFormat = 0;
    readOnlyInput->currentBlock = 0;
    readOnlyInput->availableBlocks = 0;
    readOnlyInput->history = roHistory;
    readOnlyInput->inputChannels = roInputChannels;
    readOnlyInput->pendingBlocks = 0;
#ifdef _WIN32
    DWORD acmOldProtect = 0;
    Require(VirtualProtect(acmReadOnlyMem, acmPageSize, PAGE_READONLY, &acmOldProtect) != 0);
#else
    Require(mprotect(acmReadOnlyMem, acmPageSize, PROT_READ) == 0);
#endif
    errno = 71;
    Require(sceAcmBatchJobPriority(readOnlyBatch, 0) == BadPointer);
    Require(errno == 71);
    Require(readOnlyBatch->offset == 0);
    Require(commands[0] == std::byte{0xCC});
    AcmBatchInfo roBatch{commands, 0, sizeof(commands)};
    errno = 71;
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&roBatch, 1, readOnlyInput, 1, roFilters, nullptr, roOutputs); }));
    Require(errno == 71 && readOnlyInput->currentBlock == 0 && readOnlyInput->availableBlocks == 0 && roBatch.offset == 0);
    errno = 71;
    Require(Faults("sceAcm_Panner", [&] { sceAcm_Panner(readOnlyBatch, 1, sources, 0, 0, 1, sources, sources, nullptr, outputs); }));
    Require(errno == 71 && readOnlyBatch->offset == 0 && readOnlyBatch->buffer_size == sizeof(commands));
    AcmBatchInfo readOnlyCommands{acmReadOnlyMem, 0, acmPageSize};
    errno = 71;
    Require(Faults("sceAcm_Panner", [&] { sceAcm_Panner(&readOnlyCommands, 1, sources, 0, 0, 1, sources, sources, nullptr, outputs); }));
    Require(errno == 71 && readOnlyCommands.offset == 0 && readOnlyCommands.buffer_size == acmPageSize);
    std::memset(commands, 0xCC, sizeof(commands));
    alignas(16) std::byte roChain[0x80]{};
    const std::int32_t roMaxCh = 4;
    std::memcpy(roChain + 0x08, &roMaxCh, sizeof(roMaxCh));
    roChain[0x40] = std::byte{1};
    const void* roDelays[2]{memory, memory + 0x80};
    errno = 71;
    Require(sceAcmChain_Audio3dPO1_Clear(readOnlyBatch, 0, roChain) == BadPointer && errno == 71 && readOnlyBatch->offset == 0);
    Require(sceAcmChain_Audio3dPO1_Activate(readOnlyBatch, 1, roChain) == BadPointer && errno == 71 && readOnlyBatch->offset == 0);
    Require(sceAcmChain_Audio3dPO1_Output(readOnlyBatch, memory, 0, roChain) == BadPointer && errno == 71 && readOnlyBatch->offset == 0);
    Require(sceAcmChain_Audio3dPO2_Activate(readOnlyBatch, 0, roChain) == BadPointer && errno == 71 && readOnlyBatch->offset == 0);
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(readOnlyBatch, 0, 0, 0, memory, memory + 0x100, 1.0f, 0, roChain) == BadPointer && errno == 71 && readOnlyBatch->offset == 0);
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(readOnlyBatch, 0, 0, 0, memory, memory + 0x100, 1.0f, 0, roChain) == BadPointer && errno == 71 && readOnlyBatch->offset == 0);
    Require(sceAcmChain_Audio3dPO2_RenderDelay(readOnlyBatch, 0, 0, memory, memory + 0x100, roDelays, 0, 0, roChain) == BadPointer && errno == 71 && readOnlyBatch->offset == 0);
    AcmBatchInfo roDelayCommands{acmReadOnlyMem, 0, acmPageSize};
    errno = 71;
    Require(sceAcmChain_Audio3dPO2_RenderDelay(&roDelayCommands, 0, 0, memory, memory + 0x100, roDelays, 0, 0, roChain) == BadPointer && errno == 71 && roDelayCommands.offset == 0 && roDelayCommands.buffer_size == acmPageSize);
    AcmBatchInfo roStateBatch{commands, 0, sizeof(commands)};
    void* const readOnlyState = acmReadOnlyMem + 0x100;
    Require(sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(&roStateBatch, 0, 0, 0, memory, readOnlyState, 1.0f, 0, roChain) == BadPointer && errno == 71 && roStateBatch.offset == 0);
    Require(sceAcmChain_Audio3dPO1_RenderPassthroughObject(&roStateBatch, 0, 0, 0, memory, readOnlyState, 1.0f, 0, roChain) == BadPointer && errno == 71 && roStateBatch.offset == 0);
    Require(commands[0] == std::byte{0xCC});
    std::memset(commands, 0xCC, sizeof(commands));
#ifdef _WIN32
    auto* const pannerCommandMem = static_cast<std::byte*>(VirtualAlloc(nullptr, 2 * acmPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pannerCommandMem != nullptr);
    DWORD pannerCommandOldProtect = 0;
    Require(VirtualProtect(pannerCommandMem, acmPageSize, PAGE_READONLY, &pannerCommandOldProtect) != 0);
#else
    auto* const pannerCommandMem = static_cast<std::byte*>(mmap(nullptr, 2 * acmPageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(pannerCommandMem != MAP_FAILED);
    Require(mprotect(pannerCommandMem, acmPageSize, PROT_READ) == 0);
#endif
    AcmBatchInfo pannerCommandBatch{pannerCommandMem, 0, 2 * acmPageSize};
    errno = 71;
    Require(Faults("sceAcm_Panner", [&] { sceAcm_Panner(&pannerCommandBatch, 1, sources, 0, 0, 1, sources, sources, nullptr, outputs); }));
    Require(errno == 71 && pannerCommandBatch.offset == 0 && pannerCommandBatch.buffer_size == 2 * acmPageSize);
#ifdef _WIN32
    VirtualFree(pannerCommandMem, 0, MEM_RELEASE);
    auto* const pannerDescriptorMem = static_cast<std::byte*>(VirtualAlloc(nullptr, 2 * acmPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pannerDescriptorMem != nullptr);
    DWORD pannerDescriptorOldProtect = 0;
    Require(VirtualProtect(pannerDescriptorMem + acmPageSize, acmPageSize, PAGE_READONLY, &pannerDescriptorOldProtect) != 0);
#else
    munmap(pannerCommandMem, 2 * acmPageSize);
    auto* const pannerDescriptorMem = static_cast<std::byte*>(mmap(nullptr, 2 * acmPageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(pannerDescriptorMem != MAP_FAILED);
    Require(mprotect(pannerDescriptorMem + acmPageSize, acmPageSize, PROT_READ) == 0);
#endif
    AcmBatchInfo pannerDescriptorBatch{pannerDescriptorMem, 0, 2 * acmPageSize};
    errno = 71;
    Require(Faults("sceAcm_Panner", [&] { sceAcm_Panner(&pannerDescriptorBatch, 1, sources, 0, 0, 1, sources, sources, nullptr, outputs); }));
    Require(errno == 71 && pannerDescriptorBatch.offset == 0 && pannerDescriptorBatch.buffer_size == 2 * acmPageSize);
#ifdef _WIN32
    VirtualFree(pannerDescriptorMem, 0, MEM_RELEASE);
    auto* const reverbFinalBatchMem = static_cast<std::byte*>(VirtualAlloc(nullptr, 2 * acmPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(reverbFinalBatchMem != nullptr);
#else
    munmap(pannerDescriptorMem, 2 * acmPageSize);
    auto* const reverbFinalBatchMem = static_cast<std::byte*>(mmap(nullptr, 2 * acmPageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(reverbFinalBatchMem != MAP_FAILED);
#endif
    auto* const reverbFinalBatch = reinterpret_cast<AcmBatchInfo*>(reverbFinalBatchMem);
    reverbFinalBatch->buffer = reverbFinalBatchMem + acmPageSize;
    reverbFinalBatch->offset = 0;
    reverbFinalBatch->buffer_size = acmPageSize;
    AcmReverbInput finalBatchInput{512, 4, 1, 0, 0, 0, roHistory, roInputChannels, 0};
#ifdef _WIN32
    DWORD reverbFinalOldProtect = 0;
    Require(VirtualProtect(reverbFinalBatchMem, acmPageSize, PAGE_READONLY, &reverbFinalOldProtect) != 0);
#else
    Require(mprotect(reverbFinalBatchMem, acmPageSize, PROT_READ) == 0);
#endif
    errno = 71;
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(reverbFinalBatch, 1, &finalBatchInput, 1, roFilters, nullptr, roOutputs); }));
    Require(errno == 71 && reverbFinalBatch->offset == 0 && reverbFinalBatch->buffer_size == acmPageSize && finalBatchInput.currentBlock == 3 && finalBatchInput.availableBlocks == 1);
#ifdef _WIN32
    VirtualFree(reverbFinalBatchMem, 0, MEM_RELEASE);
    VirtualFree(acmReadOnlyMem, 0, MEM_RELEASE);
#else
    munmap(reverbFinalBatchMem, 2 * acmPageSize);
    munmap(acmReadOnlyMem, acmPageSize);
#endif
    commandBatch = {commands, 0, sizeof(commands)};
    Require(sceAcmBatchJobPriority(&commandBatch, 4) == BadPointer && commandBatch.offset == 0);
    Require(sceAcmBatchJobPriority(&commandBatch, 0xFFFFFFFFu) == BadPointer && commandBatch.offset == 0);
    Require(sceAcmBatchJobPriority(&commandBatch, 3) == 0 && commandBatch.offset == 8);
    Require(sceAcmBatchJobPriority(&commandBatch, 0) == 0 && commandBatch.offset == 16 && commandBatch.buffer_size == sizeof(commands));
    std::uint64_t priorityWords[3];
    std::memcpy(priorityWords, commands, sizeof(priorityWords));
    Require(priorityWords[0] == 0x310 && priorityWords[1] == 0x10 && priorityWords[2] == 0xCCCCCCCCCCCCCCCCull);
    commandBatch = {commands, sizeof(commands) - 7, sizeof(commands)};
    Require(sceAcmBatchJobPriority(&commandBatch, 1) == static_cast<int>(0x81940009) && commandBatch.offset == sizeof(commands) - 7);
    Require(sceAcmBatchJobPriority(&commandBatch, 4) == BadPointer && commandBatch.offset == sizeof(commands) - 7);
    commandBatch = {commands, sizeof(commands) + 8, sizeof(commands)};
    Require(sceAcmBatchJobPriority(&commandBatch, 1) == static_cast<int>(0x81940009) && commandBatch.offset == sizeof(commands) + 8);
    commandBatch = {commands, sizeof(commands) - 8, sizeof(commands)};
    Require(sceAcmBatchJobPriority(&commandBatch, 1) == 0 && commandBatch.offset == sizeof(commands));
    std::memcpy(priorityWords, commands + sizeof(commands) - 8, sizeof(std::uint64_t));
    Require(priorityWords[0] == 0x110);
    alignas(128) std::byte notification[256];
    std::memset(notification, 0xAB, sizeof(notification));
    std::memset(commands, 0xCC, sizeof(commands));
    commandBatch = {commands, 0, sizeof(commands)};
    Require(sceAcmBatchJobNotification(nullptr, 1, notification) == BadPointer);
    Require(Faults("sceAcmBatchJobNotification", [&] { sceAcmBatchJobNotification(reinterpret_cast<AcmBatchInfo*>(0x10), 1, notification); }));
    Require(notification[0] == std::byte{0xAB});
    commandBatch = {reinterpret_cast<void*>(0x10), 0, sizeof(commands)};
    Require(Faults("sceAcmBatchJobNotification", [&] { sceAcmBatchJobNotification(&commandBatch, 1, notification); }));
    Require(commandBatch.offset == 0 && notification[0] == std::byte{0xAB});
    commandBatch = {commands, 0, sizeof(commands)};
    Require(Faults("sceAcmBatchJobNotification", [&] { sceAcmBatchJobNotification(&commandBatch, 1, reinterpret_cast<void*>(0x80)); }));
    Require(commandBatch.offset == 0 && commands[0] == std::byte{0xCC});
    Require(sceAcmBatchJobNotification(&commandBatch, 0, notification) == BadPointer && commandBatch.offset == 0);
    Require(sceAcmBatchJobNotification(&commandBatch, 1, nullptr) == BadPointer && commandBatch.offset == 0);
    Require(sceAcmBatchJobNotification(&commandBatch, 1, notification + 0x40) == static_cast<int>(0x8194000A) && commandBatch.offset == 0);
    Require(notification[0] == std::byte{0xAB} && notification[0x40] == std::byte{0xAB});
    Require(sceAcmBatchJobNotification(&commandBatch, 0x1A5, notification) == 0 && commandBatch.offset == 16 && commandBatch.buffer_size == sizeof(commands));
    std::uint64_t notificationWords[3];
    std::memcpy(notificationWords, commands, sizeof(notificationWords));
    Require(notificationWords[0] == 0xA500000Eull && notificationWords[1] == reinterpret_cast<std::uintptr_t>(notification) && notificationWords[2] == 0xCCCCCCCCCCCCCCCCull);
    for (std::size_t i = 0; i < 128; ++i) Require(notification[i] == std::byte{0});
    for (std::size_t i = 128; i < sizeof(notification); ++i) Require(notification[i] == std::byte{0xAB});
    commandBatch = {commands, sizeof(commands) - 15, sizeof(commands)};
    Require(sceAcmBatchJobNotification(&commandBatch, 1, notification + 128) == static_cast<int>(0x81940009) && commandBatch.offset == sizeof(commands) - 15);
    Require(notification[128] == std::byte{0xAB});
    commandBatch = {commands, sizeof(commands) - 16, sizeof(commands)};
    Require(sceAcmBatchJobNotification(&commandBatch, 0x100, notification + 128) == 0 && commandBatch.offset == sizeof(commands));
    std::memcpy(notificationWords, commands + sizeof(commands) - 16, 2 * sizeof(std::uint64_t));
    Require(notificationWords[0] == 0xE && notificationWords[1] == reinterpret_cast<std::uintptr_t>(notification + 128));
    Require(notification[128] == std::byte{0} && notification[255] == std::byte{0});

    alignas(128) std::byte guardedBuffer[1024];
    std::memset(guardedBuffer, 0xCC, sizeof(guardedBuffer));
    errno = 71;
    Require(Faults("sceAcm_FFT", [&] { sceAcm_FFT(reinterpret_cast<AcmBatchInfo*>(0x10), 512, 1, 0, sources, 0, outputs, 0); }));
    Require(errno == 71);
    errno = 71;
    Require(Faults("sceAcm_IFFT", [&] { sceAcm_IFFT(reinterpret_cast<AcmBatchInfo*>(0x10), 512, 1, 0, sources, 0, outputs, 0); }));
    Require(errno == 71);
    AcmBatchInfo unmappedBufferBatch{reinterpret_cast<void*>(0x10), 0, sizeof(guardedBuffer)};
    errno = 71;
    Require(Faults("sceAcm_FFT", [&] { sceAcm_FFT(&unmappedBufferBatch, 512, 1, 0, sources, 0, outputs, 0); }));
    Require(unmappedBufferBatch.offset == 0 && unmappedBufferBatch.buffer_size == sizeof(guardedBuffer));
    Require(errno == 71);
    errno = 71;
    Require(Faults("sceAcm_IFFT", [&] { sceAcm_IFFT(&unmappedBufferBatch, 1024, 1, 1, sources, 0, outputs, 1); }));
    Require(unmappedBufferBatch.offset == 0);
    Require(errno == 71);
    commandBatch = {guardedBuffer, 0, sizeof(guardedBuffer)};
    errno = 71;
    Require(Faults("sceAcm_FFT", [&] { sceAcm_FFT(&commandBatch, 512, 1, 0, reinterpret_cast<const void* const*>(0x1000), 0, outputs, 0); }));
    Require(commandBatch.offset == 0);
    Require(errno == 71);
    commandBatch = {guardedBuffer, 0, sizeof(guardedBuffer)};
    errno = 71;
    Require(Faults("sceAcm_FFT", [&] { sceAcm_FFT(&commandBatch, 512, 1, 0, sources, 0, reinterpret_cast<void* const*>(0x1000), 0); }));
    Require(commandBatch.offset == 0);
    Require(errno == 71);
#ifdef _WIN32
    auto* const entryArrayMem = static_cast<std::byte*>(VirtualAlloc(nullptr, 2 * acmPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(entryArrayMem != nullptr);
    DWORD entryOldProtect = 0;
    Require(VirtualProtect(entryArrayMem + acmPageSize, acmPageSize, PAGE_NOACCESS, &entryOldProtect) != 0);
#else
    auto* const entryArrayMem = static_cast<std::byte*>(mmap(nullptr, 2 * acmPageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(entryArrayMem != MAP_FAILED);
    Require(mprotect(entryArrayMem + acmPageSize, acmPageSize, PROT_NONE) == 0);
#endif
    auto* const endOfReadablePage = entryArrayMem + acmPageSize;
    const AcmBatchInfo* const singleDescriptor = &commandBatch;
    auto* const splitDescriptors = endOfReadablePage - sizeof(singleDescriptor);
    std::memcpy(splitDescriptors, &singleDescriptor, sizeof(singleDescriptor));
    const AcmBatchInfo splitCommandBuffer{splitDescriptors, 2 * sizeof(singleDescriptor), 2 * sizeof(singleDescriptor)};
    const AcmBatchInfo* const splitCommandDescriptors[]{&splitCommandBuffer};
    Require(sceAcmBatchStartBuffer(context1, splitCommandBuffer.buffer, splitCommandBuffer.offset, nullptr, &submitted) == BadPointer);
    Require(sceAcmBatchStartBuffers(context1, 1, splitCommandDescriptors, nullptr, &submitted) == BadPointer);
    Require(sceAcmBatchStartBuffers(context1, 2, reinterpret_cast<const AcmBatchInfo* const*>(splitDescriptors), nullptr, &submitted) == BadPointer);
    Require(submitted == validSubmission);
    auto* const splitSources = reinterpret_cast<const void**>(entryArrayMem + acmPageSize - 8);
    splitSources[0] = sourceData;
    commandBatch = {guardedBuffer, 0, sizeof(guardedBuffer)};
    errno = 71;
    Require(Faults("sceAcm_FFT", [&] { sceAcm_FFT(&commandBatch, 512, 1, 0, splitSources, 0, outputs, 2); }));
    Require(commandBatch.offset == 0);
    Require(errno == 71);
    auto* const splitOutputs = reinterpret_cast<void**>(entryArrayMem + acmPageSize - 8);
    splitOutputs[0] = sourceData;
    commandBatch = {guardedBuffer, 0, sizeof(guardedBuffer)};
    errno = 71;
    Require(Faults("sceAcm_FFT", [&] { sceAcm_FFT(&commandBatch, 512, 1, 0, sources, 0, splitOutputs, 4); }));
    Require(commandBatch.offset == 0);
    Require(errno == 71);
    alignas(128) const void* pannerTable[65];
    for (auto& entry : pannerTable) entry = sourceData;
    auto* const splitPannerTable = reinterpret_cast<const void**>(endOfReadablePage) - 64;
    std::memcpy(splitPannerTable, pannerTable, 64 * sizeof(pannerTable[0]));
    for (int split = 0; split < 3; ++split) {
        commandBatch = {guardedBuffer, 0, sizeof(guardedBuffer)};
        errno = 71;
        Require(Faults("sceAcm_Panner", [&] { sceAcm_Panner(&commandBatch, 65, split == 0 ? splitPannerTable : pannerTable, 0, 0, 1, split == 1 ? splitPannerTable : pannerTable, split == 2 ? splitPannerTable : pannerTable, nullptr, outputs); }));
        Require(errno == 71 && commandBatch.offset == 0 && commandBatch.buffer_size == sizeof(guardedBuffer));
    }
    commandBatch = {guardedBuffer, 0, sizeof(guardedBuffer)};
    Require(sceAcm_Panner(&commandBatch, 65, pannerTable, 0, 0, 1, pannerTable, pannerTable, nullptr, outputs) == 0 && commandBatch.offset == 32);
#ifdef _WIN32
    auto* const fftReadOnlyMem = static_cast<std::byte*>(VirtualAlloc(nullptr, acmPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(fftReadOnlyMem != nullptr);
    std::memset(fftReadOnlyMem, 0xCC, acmPageSize);
    DWORD fftOldProtect = 0;
    Require(VirtualProtect(fftReadOnlyMem, acmPageSize, PAGE_READONLY, &fftOldProtect) != 0);
#else
    auto* const fftReadOnlyMem = static_cast<std::byte*>(mmap(nullptr, acmPageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(fftReadOnlyMem != MAP_FAILED);
    std::memset(fftReadOnlyMem, 0xCC, acmPageSize);
    Require(mprotect(fftReadOnlyMem, acmPageSize, PROT_READ) == 0);
#endif
    commandBatch = {fftReadOnlyMem, 0, acmPageSize};
    errno = 71;
    Require(Faults("sceAcm_FFT", [&] { sceAcm_FFT(&commandBatch, 512, 1, 0, sources, 0, outputs, 0); }));
    Require(commandBatch.offset == 0);
    Require(errno == 71);
    for (std::size_t index = 0; index < 72; ++index) Require(fftReadOnlyMem[index] == std::byte{0xCC});
    commandBatch = {fftReadOnlyMem, 0, acmPageSize};
    errno = 71;
    Require(Faults("sceAcm_IFFT", [&] { sceAcm_IFFT(&commandBatch, 1024, 1, 1, sources, 0, outputs, 1); }));
    Require(commandBatch.offset == 0);
    Require(errno == 71);
    AcmReverbInput probeReverbInput{512, 4, 1, 0, 0, 0, roHistory, roInputChannels, 0};
    AcmBatchInfo fftFailBatch{fftReadOnlyMem, 0, acmPageSize};
    errno = 71;
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&fftFailBatch, 1, &probeReverbInput, 1, roFilters, nullptr, roOutputs); }));
    Require(fftFailBatch.offset == 0);
    Require(errno == 71 && probeReverbInput.currentBlock == 3 && probeReverbInput.availableBlocks == 1);
    for (std::size_t index = 0; index < 120; ++index) Require(fftReadOnlyMem[index] == std::byte{0xCC});
    const AcmReverbFilter* overwrittenFilters[257];
    for (auto& filter : overwrittenFilters) filter = &roFilter;
    AcmBatchInfo overwrittenFilterBatch{overwrittenFilters, 0, sizeof(overwrittenFilters)};
    AcmReverbInput overwrittenFilterInput{512, 4, 1, 0, 0, 0, roHistory, roInputChannels, 0};
    errno = 71;
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&overwrittenFilterBatch, 1, &overwrittenFilterInput, 257, overwrittenFilters, nullptr, roOutputs); }));
    Require(errno == 71 && overwrittenFilterBatch.offset == 0 && overwrittenFilterBatch.buffer_size == sizeof(overwrittenFilters));
    Require(overwrittenFilterInput.currentBlock == 3 && overwrittenFilterInput.availableBlocks == 1);
    Require(reinterpret_cast<std::uintptr_t>(overwrittenFilters[0]) == 0x900);
#ifdef _WIN32
    auto* const commitGuardMem = static_cast<std::byte*>(VirtualAlloc(nullptr, acmPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(commitGuardMem != nullptr);
#else
    auto* const commitGuardMem = static_cast<std::byte*>(mmap(nullptr, acmPageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(commitGuardMem != MAP_FAILED);
#endif
    auto* const readOnlyFftBatch = reinterpret_cast<AcmBatchInfo*>(commitGuardMem);
    readOnlyFftBatch->buffer = commands;
    readOnlyFftBatch->offset = 0;
    readOnlyFftBatch->buffer_size = sizeof(commands);
    auto* const readOnlyOffsetBatch = reinterpret_cast<AcmBatchInfo*>(commitGuardMem + 48);
    readOnlyOffsetBatch->buffer = commands;
    readOnlyOffsetBatch->offset = 40;
    readOnlyOffsetBatch->buffer_size = sizeof(commands);
    std::memset(commands, 0xCC, sizeof(commands));
#ifdef _WIN32
    DWORD commitOldProtect = 0;
    Require(VirtualProtect(commitGuardMem, acmPageSize, PAGE_READONLY, &commitOldProtect) != 0);
#else
    Require(mprotect(commitGuardMem, acmPageSize, PROT_READ) == 0);
#endif
    errno = 71;
    Require(Faults("sceAcm_FFT", [&] { sceAcm_FFT(readOnlyFftBatch, 512, 1, 0, sources, 0, outputs, 0); }));
    Require(errno == 71 && readOnlyFftBatch->offset == 0 && readOnlyFftBatch->buffer_size == sizeof(commands));
    std::memcpy(fftWords, commands, sizeof(fftWords));
    Require(fftWords[0] == 0x38050800 && fftWords[1] == 0xD0A);
    Require(fftWords[2] == 0x800000006 && fftWords[3] == reinterpret_cast<std::uintptr_t>(sourceData));
    Require(fftWords[4] == 0x20A && fftWords[5] == 0xB0A && fftWords[6] == 0x80A);
    Require(fftWords[7] == 0x800000008 && fftWords[8] == reinterpret_cast<std::uintptr_t>(sourceData));
    errno = 71;
    Require(Faults("sceAcm_IFFT", [&] { sceAcm_IFFT(readOnlyFftBatch, 1024, 1, 1, sources, 0, outputs, 1); }));
    Require(errno == 71 && readOnlyFftBatch->offset == 0 && readOnlyFftBatch->buffer_size == sizeof(commands));
    std::memcpy(ifftWords, commands, sizeof(ifftWords));
    Require(ifftWords[0] == 0x32880900 && ifftWords[1] == 0xD0A && ifftWords[2] == 0x800000006 && ifftWords[3] == reinterpret_cast<std::uintptr_t>(sourceData));
    Require(ifftWords[4] == 0x50A && ifftWords[5] == 0xC0A && ifftWords[6] == 0x60A);
    Require(ifftWords[7] == 0x0800001000000009 && ifftWords[8] == 0 && ifftWords[9] == reinterpret_cast<std::uintptr_t>(sourceData));
    errno = 71;
    Require(Faults("sceAcm_FFT", [&] { sceAcm_FFT(readOnlyOffsetBatch, 512, 1, 0, sources, 0, outputs, 0); }));
    Require(errno == 71 && readOnlyOffsetBatch->offset == 40 && readOnlyOffsetBatch->buffer_size == sizeof(commands));
    std::memcpy(fftWords, commands + 40, sizeof(fftWords));
    Require(fftWords[0] == 0x38050800 && fftWords[1] == 0xD0A);
    Require(fftWords[2] == 0x800000006 && fftWords[3] == reinterpret_cast<std::uintptr_t>(sourceData));
    Require(fftWords[4] == 0x20A && fftWords[5] == 0xB0A && fftWords[6] == 0x80A);
    Require(fftWords[7] == 0x800000008 && fftWords[8] == reinterpret_cast<std::uintptr_t>(sourceData));
    std::memset(commands, 0xCC, sizeof(commands));
    std::memset(notification, 0xAB, sizeof(notification));
    errno = 71;
    Require(Faults("sceAcmBatchJobNotification", [&] { sceAcmBatchJobNotification(readOnlyFftBatch, 1, notification); }));
    Require(errno == 71 && readOnlyFftBatch->offset == 0 && readOnlyFftBatch->buffer_size == sizeof(commands));
    for (const auto byte : commands) Require(byte == std::byte{0xCC});
    for (const auto byte : notification) Require(byte == std::byte{0xAB});
#ifdef _WIN32
    auto* const reverbJobGuardMem = static_cast<std::byte*>(VirtualAlloc(nullptr, 3 * acmPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(reverbJobGuardMem != nullptr);
#else
    auto* const reverbJobGuardMem = static_cast<std::byte*>(mmap(nullptr, 3 * acmPageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(reverbJobGuardMem != MAP_FAILED);
#endif
    std::memset(reverbJobGuardMem, 0xCC, 3 * acmPageSize);
#ifdef _WIN32
    DWORD jobOldProtect = 0;
    Require(VirtualProtect(reverbJobGuardMem + acmPageSize, acmPageSize, PAGE_READONLY, &jobOldProtect) != 0);
#else
    Require(mprotect(reverbJobGuardMem + acmPageSize, acmPageSize, PROT_READ) == 0);
#endif
    AcmBatchInfo reverbJobGuardBatch{reverbJobGuardMem + acmPageSize - 80, 0, acmPageSize + 80 + 0x280};
    AcmReverbInput jobGuardInput = probeReverbInput;
    jobGuardInput.currentBlock = 0;
    jobGuardInput.availableBlocks = 0;
    errno = 71;
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&reverbJobGuardBatch, 1, &jobGuardInput, 1, roFilters, nullptr, roOutputs); }));
    Require(errno == 71 && reverbJobGuardBatch.offset == 0 && reverbJobGuardBatch.buffer_size == acmPageSize + 80 + 0x280);
    Require(jobGuardInput.currentBlock == 3 && jobGuardInput.availableBlocks == 1);
    Require(reverbJobGuardMem[acmPageSize - 80] != std::byte{0xCC});
    for (std::size_t index = 0; index < acmPageSize - 80; ++index) Require(reverbJobGuardMem[index] == std::byte{0xCC});
    for (std::size_t index = acmPageSize - 8; index < 2 * acmPageSize; ++index) Require(reverbJobGuardMem[index] == std::byte{0xCC});
    std::uint64_t descriptorFirst = 0;
    std::memcpy(&descriptorFirst, reverbJobGuardMem + 2 * acmPageSize, sizeof(descriptorFirst));
    Require(descriptorFirst == reinterpret_cast<std::uintptr_t>(memory + 0xE000));
    for (std::size_t index = 2 * acmPageSize + 0x280; index < 3 * acmPageSize; ++index) Require(reverbJobGuardMem[index] == std::byte{0xCC});
#ifdef _WIN32
    auto* const reverbGuardMem = static_cast<std::byte*>(VirtualAlloc(nullptr, 2 * acmPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(reverbGuardMem != nullptr);
#else
    auto* const reverbGuardMem = static_cast<std::byte*>(mmap(nullptr, 2 * acmPageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(reverbGuardMem != MAP_FAILED);
#endif
    std::memset(reverbGuardMem, 0xCC, 2 * acmPageSize);
    const std::size_t reverbGuardCapacity = acmPageSize + 0x280;
    AcmBatchInfo reverbGuardBatch{reverbGuardMem, 0, reverbGuardCapacity};
    Require(sceAcm_ConvReverb_SharedInput(&reverbGuardBatch, 1, &probeReverbInput, 1, roFilters, nullptr, roOutputs) == 0 && reverbGuardBatch.offset == 120);
    probeReverbInput.currentBlock = 0;
    probeReverbInput.availableBlocks = 0;
    reverbGuardBatch = {reverbGuardMem, 0, reverbGuardCapacity};
    std::memset(reverbGuardMem + acmPageSize, 0xCC, acmPageSize);
#ifdef _WIN32
    DWORD reverbOldProtect = 0;
    Require(VirtualProtect(reverbGuardMem + acmPageSize, acmPageSize, PAGE_READONLY, &reverbOldProtect) != 0);
#else
    Require(mprotect(reverbGuardMem + acmPageSize, acmPageSize, PROT_READ) == 0);
#endif
    errno = 71;
    Require(Faults("sceAcm_ConvReverb_SharedInput", [&] { sceAcm_ConvReverb_SharedInput(&reverbGuardBatch, 1, &probeReverbInput, 1, roFilters, nullptr, roOutputs); }));
    Require(reverbGuardBatch.offset == 0);
    Require(errno == 71 && probeReverbInput.currentBlock == 3 && probeReverbInput.availableBlocks == 1);
    for (std::size_t index = acmPageSize; index < reverbGuardCapacity; ++index) Require(reverbGuardMem[index] == std::byte{0xCC});
#ifdef _WIN32
    VirtualFree(fftReadOnlyMem, 0, MEM_RELEASE);
    VirtualFree(reverbGuardMem, 0, MEM_RELEASE);
    VirtualFree(entryArrayMem, 0, MEM_RELEASE);
    VirtualFree(commitGuardMem, 0, MEM_RELEASE);
    VirtualFree(reverbJobGuardMem, 0, MEM_RELEASE);
#else
    munmap(fftReadOnlyMem, acmPageSize);
    munmap(reverbGuardMem, 2 * acmPageSize);
    munmap(entryArrayMem, 2 * acmPageSize);
    munmap(commitGuardMem, acmPageSize);
    munmap(reverbJobGuardMem, 3 * acmPageSize);
#endif

    AcmBatchInfo initInfo{};
    Require(sceAcmBatchInitialize(nullptr, 256, &initInfo) == BadPointer);
    alignas(128) std::byte initBuffer[256]{};
    Require(sceAcmBatchInitialize(initBuffer, 0, nullptr) == BadPointer);
    Require(sceAcmBatchInitialize(initBuffer, sizeof(initBuffer), &initInfo) == 0);
    Require(initInfo.buffer == initBuffer);
    Require(initInfo.offset == 0);
    Require(initInfo.buffer_size == sizeof(initBuffer));

    AcmBatchInfo liteInfo{};
    Require(sceAcmBatchInitializeLite(nullptr, 256, &liteInfo) == BadPointer);
    Require(sceAcmBatchInitializeLite(initBuffer, 0, nullptr) == BadPointer);
    Require(sceAcmBatchInitializeLite(initBuffer, sizeof(initBuffer), &liteInfo) == 0);
    Require(liteInfo.buffer == initBuffer && liteInfo.offset == 0 && liteInfo.buffer_size == sizeof(initBuffer));

    std::uint32_t startBatch = 0;
    Require(sceAcmBatchStart(0, &initInfo, nullptr, &startBatch) == BadContext);
    Require(sceAcmBatchStart(999999, &initInfo, nullptr, &startBatch) == BadContext);
    Require(sceAcmBatchStart(context1, nullptr, nullptr, &startBatch) == BadPointer);
    Require(sceAcmBatchStart(context1, &initInfo, nullptr, nullptr) == BadPointer);
    Require(sceAcmBatchStart(context1, &initInfo, badError, &startBatch) == BadPointer);
    Require(sceAcmBatchStart(context1, &initInfo, nullptr, &startBatch) == 0 && startBatch != 0);
    Require(sceAcmBatchWait(context1, startBatch, 0) == 0);

    Require(sceAcmBatchProcess(0, &initInfo, nullptr) == BadContext);
    Require(sceAcmBatchProcess(999999, &initInfo, nullptr) == BadContext);
    Require(sceAcmBatchProcess(context1, nullptr, nullptr) == BadPointer);
    Require(sceAcmBatchProcess(context1, &initInfo, badError) == BadPointer);
    Require(sceAcmBatchProcess(context1, &initInfo, nullptr) == 0);

    std::uint32_t multiBatch = 0;
    const AcmBatchInfo* const multiInfos[1] = {&initInfo};
    Require(sceAcmBatchStartMultiple(0, 1, multiInfos, nullptr, &multiBatch) == BadContext);
    Require(sceAcmBatchStartMultiple(999999, 1, multiInfos, nullptr, &multiBatch) == BadContext);
    Require(sceAcmBatchStartMultiple(context1, 1, nullptr, nullptr, &multiBatch) == BadPointer);
    Require(sceAcmBatchStartMultiple(context1, 1, multiInfos, nullptr, nullptr) == BadPointer);
    Require(sceAcmBatchStartMultiple(context1, 1, multiInfos, badError, &multiBatch) == BadPointer);
    Require(sceAcmBatchStartMultiple(context1, 0, multiInfos, nullptr, &multiBatch) == 0 && multiBatch != 0);
    Require(sceAcmBatchStartMultiple(context1, 1, multiInfos, nullptr, &multiBatch) == 0 && multiBatch != 0);
    Require(sceAcmBatchWait(context1, multiBatch, 0) == 0);

    Require(sceAcmContextDestroy(context1) == 0);
    Require(sceAcmContextDestroy(context1) == BadContext);
    Require(sceAcmBatchStartBuffer(context1, nullptr, 0, nullptr, &batch1) == BadContext);
    Require(sceAcmBatchStart(context1, &initInfo, nullptr, &startBatch) == BadContext);
    Require(sceAcmBatchProcess(context1, &initInfo, nullptr) == BadContext);
    Require(sceAcmBatchStartMultiple(context1, 1, multiInfos, nullptr, &multiBatch) == BadContext);
    const AcmBatchInfo* const noInfosAfter[1] = {nullptr};
    Require(sceAcmBatchStartBuffers(context1, 0, noInfosAfter, nullptr, &batch1) == BadContext);
    Require(sceAcmBatchWait(context1, batch1, 0) == BadContext);

    Require(sceAcmContextDestroy(context2) == 0);
    Require(sceAcmContextDestroy(context2) == BadContext);

    return 0;
}
