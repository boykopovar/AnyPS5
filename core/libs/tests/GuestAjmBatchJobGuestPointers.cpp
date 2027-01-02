#include "prx/libSceAjm.native/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <array>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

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

constexpr int kInvalidParameter = static_cast<int>(0x80930005);

void Require(bool ok, const char* description) {
    if (ok) return;
    std::fprintf(stderr, "AJM batch job guest pointer: %s\n", description);
    std::abort();
}

void ClobberErrno(std::uintptr_t, std::size_t) {
    errno = 99;
}

std::mutex g_waitHookMutex;
std::condition_variable g_waitHookCv;
std::uintptr_t g_hookTargetAddress = 0;
bool g_hookEntered = false;
bool g_startExited = false;
bool g_waiterInWait = false;
bool g_waiterFinished = false;
std::uint32_t g_expectedWaitBatch = 0;

void OnBatchWaitEntered(std::uint32_t batch) {
    std::lock_guard lock(g_waitHookMutex);
    if (!g_hookEntered || batch != g_expectedWaitBatch) return;
    g_waiterInWait = true;
    g_waitHookCv.notify_all();
}

void PauseTargetWriteHook(std::uintptr_t address, std::size_t) {
    errno = 99;
    std::unique_lock lock(g_waitHookMutex);
    if (address != g_hookTargetAddress) return;
    g_hookTargetAddress = 0;
    g_hookEntered = true;
    g_waitHookCv.notify_all();
    const bool checkpointReached = g_waitHookCv.wait_for(lock, std::chrono::milliseconds(5000), []() { return g_waiterInWait || g_waiterFinished; });
    Require(checkpointReached && g_waiterInWait && !g_waiterFinished, "Wait did not reach pending-batch checkpoint");
    Require(!g_waitHookCv.wait_for(lock, std::chrono::milliseconds(20), []() { return g_waiterFinished; }), "Wait returned before batch execution completed");
}

template <typename StartFn>
int RunConcurrentWait(uint32_t context, const void* targetSideband, uint32_t& batchId, AjmBatchError& waitError, StartFn&& startBatch) {
    {
        std::lock_guard lock(g_waitHookMutex);
        g_hookTargetAddress = reinterpret_cast<std::uintptr_t>(targetSideband);
        g_hookEntered = false;
        g_startExited = false;
        g_waiterInWait = false;
        g_waiterFinished = false;
        g_expectedWaitBatch = 0;
    }
    AjmSetBatchWaitEnterHook_nid_no_patch(OnBatchWaitEntered);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(PauseTargetWriteHook);
    int waitResult = -1;
    std::thread waiter([&]() {
        {
            std::unique_lock lock(g_waitHookMutex);
            g_waitHookCv.wait(lock, []() { return g_hookEntered || g_startExited; });
            if (!g_hookEntered) return;
            g_expectedWaitBatch = batchId;
        }
        waitResult = sceAjmBatchWait(context, batchId, 0, &waitError);
        {
            std::lock_guard lock(g_waitHookMutex);
            g_waiterFinished = true;
        }
        g_waitHookCv.notify_all();
    });
    struct WaitScope {
        std::thread& waiter;
        void Finish() {
            {
                std::lock_guard lock(g_waitHookMutex);
                g_startExited = true;
                g_hookTargetAddress = 0;
            }
            g_waitHookCv.notify_all();
            if (waiter.joinable()) waiter.join();
            AjmSetBatchWaitEnterHook_nid_no_patch(nullptr);
            GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
        }
        ~WaitScope() {
            Finish();
        }
    };
    WaitScope cleanup{waiter};
    startBatch();
    cleanup.Finish();
    return waitResult;
}

std::mutex g_waitCopyOutMutex;
std::condition_variable g_waitCopyOutCv;
std::uintptr_t g_waitCopyOutTarget = 0;
bool g_waitCopyOutEntered = false;
bool g_waitCopyOutReleased = false;

void PauseWaitCopyOutWriteHook(std::uintptr_t address, std::size_t) {
    errno = 99;
    std::unique_lock lock(g_waitCopyOutMutex);
    if (address != g_waitCopyOutTarget) return;
    g_waitCopyOutTarget = 0;
    g_waitCopyOutEntered = true;
    g_waitCopyOutCv.notify_all();
    g_waitCopyOutCv.wait(lock, []() { return g_waitCopyOutReleased; });
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0, "get page size");
    return static_cast<std::size_t>(size);
#endif
}

char* GuardedPageEnd() {
    const std::size_t pageSize = PageSize();
#ifdef _WIN32
    auto* bytes = static_cast<char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(bytes != nullptr, "allocate guard pages");
    DWORD previous = 0;
    Require(VirtualProtect(bytes + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0, "protect second page");
#else
    void* memory = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(memory != MAP_FAILED, "allocate guard pages");
    auto* bytes = static_cast<char*>(memory);
    Require(mprotect(bytes + pageSize, pageSize, PROT_NONE) == 0, "protect second page");
#endif
    return bytes + pageSize;
}

char* ReadOnlyPage() {
    const std::size_t pageSize = PageSize();
#ifdef _WIN32
    auto* bytes = static_cast<char*>(VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(bytes != nullptr, "allocate read-only page");
#else
    void* memory = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(memory != MAP_FAILED, "allocate read-only page");
    auto* bytes = static_cast<char*>(memory);
#endif
    return bytes;
}

void ProtectReadOnly(char* page) {
    const std::size_t pageSize = PageSize();
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, pageSize, PAGE_READONLY, &previous) != 0, "protect read-only page");
#else
    Require(mprotect(page, pageSize, PROT_READ) == 0, "protect read-only page");
#endif
}

}

int main() {
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);

    char* end = GuardedPageEnd();
    char* readOnlyMemory = ReadOnlyPage();
    std::array<std::uint8_t, 512> batchBuffer{};
    batchBuffer.fill(0xA5);

    auto* readOnlyInfo = reinterpret_cast<AjmBatchInfo*>(readOnlyMemory);
    readOnlyInfo->p_buffer = batchBuffer.data();
    readOnlyInfo->offset = 0;
    readOnlyInfo->size = batchBuffer.size();
    auto* readOnlyOversizedInfo = reinterpret_cast<AjmBatchInfo*>(readOnlyMemory + sizeof(AjmBatchInfo));
    readOnlyOversizedInfo->p_buffer = batchBuffer.data();
    readOnlyOversizedInfo->offset = 0;
    readOnlyOversizedInfo->size = 8;
    ProtectReadOnly(readOnlyMemory);

    uint32_t context = 0;
    Require(sceAjmInitialize(0, &context) == 0, "initialize AJM context");
    Require(sceAjmModuleRegister(context, 23, 0) == 0, "register PCM codec");
    uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 23, 0, &instance) == 0, "create PCM instance");

    std::uint64_t sidebandResult = 0;
    std::array<std::uint8_t, 16> inputData{};
    std::array<std::uint8_t, 16> outputData{};
    const AjmBuffer oneIn{inputData.data(), inputData.size()};
    const AjmBuffer oneOut{outputData.data(), outputData.size()};

    for (AjmBatchInfo* badInfo : {static_cast<AjmBatchInfo*>(nullptr), reinterpret_cast<AjmBatchInfo*>(0x10), reinterpret_cast<AjmBatchInfo*>(end - 8), readOnlyInfo}) {
        errno = 71;
        Require(sceAjmBatchJobInitialize(badInfo, instance, inputData.data(), 8, &sidebandResult) == kInvalidParameter && errno == 71, "bad info accepted by Initialize");
        Require(sceAjmBatchJobClearContext(badInfo, instance, &sidebandResult) == kInvalidParameter && errno == 71, "bad info accepted by ClearContext");
        Require(sceAjmBatchJobSetGaplessDecode(badInfo, instance, inputData.data(), 1, &sidebandResult) == kInvalidParameter && errno == 71, "bad info accepted by SetGaplessDecode");
        Require(sceAjmBatchJobControl(badInfo, instance, 1ull << 13, nullptr, 0, &sidebandResult, sizeof(sidebandResult)) == kInvalidParameter && errno == 71, "bad info accepted by Control");
        Require(sceAjmBatchJobRunSplit(badInfo, instance, 0, &oneIn, 1, &oneOut, 1, &sidebandResult, sizeof(sidebandResult)) == kInvalidParameter && errno == 71, "bad info accepted by RunSplit");
        Require(sceAjmBatchJobRun(badInfo, instance, 0, inputData.data(), inputData.size(), outputData.data(), outputData.size(), &sidebandResult, sizeof(sidebandResult)) == kInvalidParameter && errno == 71, "bad info accepted by Run");
        Require(sceAjmBatchJobSetResampleParameters(badInfo, instance, 1.0f, 0, &sidebandResult) == kInvalidParameter && errno == 71, "bad info accepted by SetResampleParameters");
        Require(sceAjmBatchJobSetResampleParametersEx(badInfo, instance, 1.0f, 0.0f, 0, &sidebandResult) == kInvalidParameter && errno == 71, "bad info accepted by SetResampleParametersEx");
        Require(sceAjmBatchJobGetResampleInfo(badInfo, instance, &sidebandResult) == kInvalidParameter && errno == 71, "bad info accepted by GetResampleInfo");
        Require(sceAjmBatchJobDecodeSplit(badInfo, instance, &oneIn, 1, &oneOut, 1, &sidebandResult) == kInvalidParameter && errno == 71, "bad info accepted by DecodeSplit");
        Require(sceAjmBatchJobGetGaplessDecode(badInfo, instance, &sidebandResult) == kInvalidParameter && errno == 71, "bad info accepted by GetGaplessDecode");
        Require(sceAjmBatchJobGetInfo(badInfo, instance, &sidebandResult) == kInvalidParameter && errno == 71, "bad info accepted by GetInfo");
        Require(sceAjmBatchJobGetCodecInfo(badInfo, instance, &sidebandResult, sizeof(sidebandResult)) == kInvalidParameter && errno == 71, "bad info accepted by GetCodecInfo");
        Require(sceAjmBatchJobGetStatistics(badInfo, 1.0f, &sidebandResult) == kInvalidParameter && errno == 71, "bad info accepted by GetStatistics");
    }
    Require(batchBuffer[0] == 0xA5, "read-only info mutated batch buffer");
    errno = 71;
    Require(sceAjmBatchJobRunSplit(readOnlyOversizedInfo, instance, 0, &oneIn, 1, &oneOut, 1, &sidebandResult, sizeof(sidebandResult)) == kInvalidParameter && errno == 71, "read-only oversized info accepted by RunSplit");

    AjmBatchInfo info{};
    for (void* badBuffer : {static_cast<void*>(reinterpret_cast<void*>(0x10)), static_cast<void*>(readOnlyMemory), static_cast<void*>(end - 8)}) {
        info.p_buffer = badBuffer;
        info.offset = 0;
        info.size = 256;
        errno = 71;
        Require(sceAjmBatchJobClearContext(&info, instance, &sidebandResult) == kInvalidParameter && info.offset == 0 && errno == 71, "unwritable batch buffer accepted");
    }

    batchBuffer.fill(0xA5);
    Require(sceAjmBatchInitialize(batchBuffer.data(), batchBuffer.size(), &info) == 0, "initialize valid batch info");

    std::memcpy(end - 4, inputData.data(), 4);
    for (const void* badParams : {static_cast<const void*>(reinterpret_cast<const void*>(0x10)), static_cast<const void*>(end - 4)}) {
        errno = 71;
        Require(sceAjmBatchJobInitialize(&info, instance, badParams, 8, &sidebandResult) == kInvalidParameter && info.offset == 0 && errno == 71, "unreadable codec_parameters accepted");
        Require(sceAjmBatchJobSetGaplessDecode(&info, instance, badParams, 1, &sidebandResult) == kInvalidParameter && info.offset == 0 && errno == 71, "unreadable gapless_decode accepted");
    }

    std::memcpy(end - 8, &oneIn, 8);
    for (const AjmBuffer* badList : {reinterpret_cast<const AjmBuffer*>(0x10), reinterpret_cast<const AjmBuffer*>(end - 8)}) {
        errno = 71;
        Require(sceAjmBatchJobRunSplit(&info, instance, 0, badList, 1, &oneOut, 1, &sidebandResult, sizeof(sidebandResult)) == kInvalidParameter && info.offset == 0 && errno == 71, "unreadable input_buffers accepted by RunSplit");
        Require(sceAjmBatchJobRunSplit(&info, instance, 0, &oneIn, 1, badList, 1, &sidebandResult, sizeof(sidebandResult)) == kInvalidParameter && info.offset == 0 && errno == 71, "unreadable output_buffers accepted by RunSplit");
        Require(sceAjmBatchJobDecodeSplit(&info, instance, badList, 1, &oneOut, 1, &sidebandResult) == kInvalidParameter && info.offset == 0 && errno == 71, "unreadable input_buffers accepted by DecodeSplit");
        Require(sceAjmBatchJobDecodeSplit(&info, instance, &oneIn, 1, badList, 1, &sidebandResult) == kInvalidParameter && info.offset == 0 && errno == 71, "unreadable output_buffers accepted by DecodeSplit");
    }

    const std::uint32_t validParams[2] = {1u, 11u};
    std::memcpy(end - sizeof(validParams), validParams, sizeof(validParams));
    errno = 71;
    Require(sceAjmBatchJobInitialize(&info, instance, end - sizeof(validParams), sizeof(validParams), &sidebandResult) == 0 && info.offset == 40 && errno == 71, "valid codec_parameters at page end failed");

    const std::uint64_t gapless[1] = {0x0000000000000400ull};
    std::memcpy(end - sizeof(gapless), gapless, sizeof(gapless));
    errno = 71;
    Require(sceAjmBatchJobSetGaplessDecode(&info, instance, end - sizeof(gapless), 1, &sidebandResult) == 0 && info.offset == 80 && errno == 71, "valid gapless_decode at page end failed");

    std::memcpy(end - sizeof(AjmBuffer), &oneIn, sizeof(AjmBuffer));
    errno = 71;
    Require(sceAjmBatchJobRunSplit(&info, instance, 0, reinterpret_cast<const AjmBuffer*>(end - sizeof(AjmBuffer)), 1, reinterpret_cast<const AjmBuffer*>(end - sizeof(AjmBuffer)), 1, &sidebandResult, sizeof(sidebandResult)) == 0 && info.offset == 144 && errno == 71, "valid RunSplit buffer lists at page end failed");

    std::array<std::uint8_t, 512> startStorage{};
    AjmBatchInfo startInfo{};
    Require(sceAjmBatchInitialize(startStorage.data(), startStorage.size(), &startInfo) == 0, "initialize start batch");
    std::uint64_t initSideband = 0xA5A5A5A5A5A5A5A5ull;
    const std::array<std::uint32_t, 3> pcmParams{0, 1, 48000};
    Require(sceAjmBatchJobInitialize(&startInfo, instance, pcmParams.data(), sizeof(pcmParams), &initSideband) == 0, "queue Initialize job");
    const std::size_t oneJobBytes = startInfo.offset;
    uint32_t batchId = 0;
    AjmBatchError batchError{};

    for (const AjmBatchInfo* badStartInfo : {reinterpret_cast<const AjmBatchInfo*>(std::uintptr_t{0x10}), reinterpret_cast<const AjmBatchInfo*>(end - 8)}) {
        errno = 71;
        Require(sceAjmBatchStart(context, badStartInfo, SCE_AJM_PRIORITY_MIN, &batchError, &batchId) == kInvalidParameter && errno == 71, "bad batch info accepted by Start");
    }
    for (uint32_t* badBatchId : {reinterpret_cast<uint32_t*>(std::uintptr_t{0x10}), reinterpret_cast<uint32_t*>(readOnlyMemory), reinterpret_cast<uint32_t*>(end - 2)}) {
        errno = 71;
        Require(sceAjmBatchStart(context, &startInfo, SCE_AJM_PRIORITY_MIN, &batchError, badBatchId) == kInvalidParameter && errno == 71, "unwritable batch id accepted by Start");
        Require(initSideband == 0xA5A5A5A5A5A5A5A5ull, "Start executed jobs despite batch registration failure");
    }
    for (AjmBatchError* badError : {reinterpret_cast<AjmBatchError*>(std::uintptr_t{0x10}), reinterpret_cast<AjmBatchError*>(readOnlyMemory), reinterpret_cast<AjmBatchError*>(end - 8)}) {
        errno = 71;
        Require(sceAjmBatchStart(context, &startInfo, SCE_AJM_PRIORITY_MIN, badError, &batchId) == kInvalidParameter && errno == 71, "unwritable error accepted by Start");
        Require(initSideband == 0xA5A5A5A5A5A5A5A5ull, "Start executed jobs despite error output failure");
    }

    std::array<std::uint8_t, 512> partialStorage{};
    AjmBatchInfo partialSrc{};
    Require(sceAjmBatchInitialize(partialStorage.data(), partialStorage.size(), &partialSrc) == 0, "initialize two-job batch");
    Require(sceAjmBatchJobInitialize(&partialSrc, instance, pcmParams.data(), sizeof(pcmParams), &initSideband) == 0, "queue first job for partial test");
    std::uint64_t clearSideband = 0xA5A5A5A5A5A5A5A5ull;
    Require(sceAjmBatchJobClearContext(&partialSrc, instance, &clearSideband) == 0, "queue second job for partial test");
    const std::size_t mappedBytes = oneJobBytes + 8;
    std::memcpy(end - mappedBytes, partialStorage.data(), mappedBytes);
    AjmBatchInfo partialInfo{end - mappedBytes, partialSrc.offset, partialStorage.size()};
    errno = 71;
    Require(sceAjmBatchStart(context, &partialInfo, SCE_AJM_PRIORITY_MIN, &batchError, &batchId) == kInvalidParameter && errno == 71, "partially mapped batch accepted by Start");
    Require(initSideband == 0xA5A5A5A5A5A5A5A5ull, "Start executed first job when second job faulted");

    errno = 71;
    Require(sceAjmBatchStart(context, &startInfo, SCE_AJM_PRIORITY_MIN, &batchError, &batchId) == 0 && batchId != 0 && errno == 71, "valid Start failed");
    Require(initSideband == 0, "valid Initialize job did not update sideband");
    for (AjmBatchError* badError : {reinterpret_cast<AjmBatchError*>(std::uintptr_t{0x10}), reinterpret_cast<AjmBatchError*>(readOnlyMemory), reinterpret_cast<AjmBatchError*>(end - 8)}) {
        errno = 71;
        Require(sceAjmBatchWait(context, batchId, 0, badError) == kInvalidParameter && errno == 71, "unwritable error accepted by Wait");
    }
    errno = 71;
    Require(sceAjmBatchWait(context, batchId, 0, &batchError) == 0 && errno == 71, "valid Wait failed after unwritable error probe");
    constexpr int kInvalidBatch = static_cast<int>(0x80930004);
    AjmBatchError sentinelError{0x12345678, reinterpret_cast<const void*>(std::uintptr_t{0x10}), 42, reinterpret_cast<const void*>(std::uintptr_t{0x20})};
    errno = 71;
    Require(sceAjmBatchWait(context, batchId, 0, &sentinelError) == kInvalidBatch && errno == 71, "completed batch stayed registered");
    Require(sentinelError.error_code == 0x12345678 && sentinelError.cmd_offset == 42, "invalid batch Wait overwrote caller error");
    errno = 71;
    Require(sceAjmBatchWait(context, batchId, 0, reinterpret_cast<AjmBatchError*>(std::uintptr_t{0x10})) == kInvalidBatch && errno == 71, "invalid batch Wait prioritized unwritable error over invalid batch");

    const auto appendBufferChunk = [](std::array<std::uint32_t, 32>& words, std::size_t index, std::uint32_t kind, const void* pointer, std::size_t size) {
        words[index] = kind;
        words[index + 1] = static_cast<std::uint32_t>(size);
        const auto address = reinterpret_cast<std::uintptr_t>(pointer);
        words[index + 2] = static_cast<std::uint32_t>(address);
        words[index + 3] = static_cast<std::uint32_t>(address >> 32);
    };
    std::array<std::uint8_t, 24> streamSideband{};
    streamSideband.fill(0xA5);
    std::array<std::uint32_t, 32> consoleJobs{};
    consoleJobs[0] = instance << 6;
    consoleJobs[1] = 56;
    appendBufferChunk(consoleJobs, 2, 1, inputData.data(), sizeof(inputData));
    consoleJobs[6] = 4 | (0x8000u << 6);
    consoleJobs[7] = 0;
    appendBufferChunk(consoleJobs, 8, 17, outputData.data(), sizeof(outputData));
    appendBufferChunk(consoleJobs, 12, 18, streamSideband.data(), streamSideband.size());
    for (std::size_t i = 0; i < 16; ++i) consoleJobs[16 + i] = consoleJobs[i];
    const auto* consoleBytes = reinterpret_cast<const std::uint8_t*>(consoleJobs.data());

    for (const std::uint8_t* badBatch : {reinterpret_cast<const std::uint8_t*>(std::uintptr_t{0x10}), reinterpret_cast<const std::uint8_t*>(end - 4)}) {
        errno = 71;
        Require(sceAjmBatchStartBuffer(context, badBatch, 8, SCE_AJM_PRIORITY_MIN, &batchError, &batchId) == kInvalidParameter && errno == 71, "unreadable buffer accepted by StartBuffer");
    }
    constexpr int kMalformedBatch = static_cast<int>(0x80930011);
    std::memcpy(end - 4, consoleBytes, 4);
    errno = 71;
    Require(sceAjmBatchStartBuffer(context, reinterpret_cast<const std::uint8_t*>(end - 4), 4, SCE_AJM_PRIORITY_MIN, &batchError, &batchId) == kMalformedBatch && errno == 71, "unaligned 4-byte StartBuffer at page end failed alignment check or faulted");
    const std::size_t mappedConsole = 64 + 12;
    std::memcpy(end - mappedConsole, consoleBytes, mappedConsole);
    errno = 71;
    Require(sceAjmBatchStartBuffer(context, reinterpret_cast<const std::uint8_t*>(end - mappedConsole), 128, SCE_AJM_PRIORITY_MIN, &batchError, &batchId) == kInvalidParameter && errno == 71, "second console job faulting in ReadConsoleJob accepted by StartBuffer");
    Require(streamSideband[0] == 0xA5, "StartBuffer executed first console job when second job faulted");

    const std::uint32_t malformedWords[2]{instance << 6, 4};
    for (AjmBatchError* badError : {reinterpret_cast<AjmBatchError*>(std::uintptr_t{0x10}), reinterpret_cast<AjmBatchError*>(readOnlyMemory), reinterpret_cast<AjmBatchError*>(end - 8)}) {
        errno = 71;
        Require(sceAjmBatchStartBuffer(context, reinterpret_cast<const std::uint8_t*>(malformedWords), sizeof(malformedWords), SCE_AJM_PRIORITY_MIN, badError, &batchId) == kInvalidParameter && errno == 71, "malformed StartBuffer wrote unwritable error");
    }
    for (uint32_t* badBatchId : {reinterpret_cast<uint32_t*>(std::uintptr_t{0x10}), reinterpret_cast<uint32_t*>(readOnlyMemory), reinterpret_cast<uint32_t*>(end - 2)}) {
        errno = 71;
        Require(sceAjmBatchStartBuffer(context, consoleBytes, 64, SCE_AJM_PRIORITY_MIN, &batchError, badBatchId) == kInvalidParameter && errno == 71, "StartBuffer accepted unwritable batch id");
        Require(streamSideband[0] == 0xA5, "StartBuffer executed job despite batch registration failure");
    }
    batchId = 0;
    errno = 71;
    Require(sceAjmBatchStartBuffer(context, consoleBytes, 64, SCE_AJM_PRIORITY_MIN, &batchError, &batchId) == 0 && batchId != 0 && errno == 71, "valid StartBuffer failed");
    Require(sceAjmBatchWait(context, batchId, 0, &batchError) == 0, "wait for valid StartBuffer batch failed");
    Require(streamSideband[0] == 0, "valid StartBuffer job did not write sideband");

    std::array<std::uint8_t, 256> throwStorage{};
    AjmBatchInfo throwInfo{};
    Require(sceAjmBatchInitialize(throwStorage.data(), throwStorage.size(), &throwInfo) == 0, "initialize throwing batch");
    Require(sceAjmBatchJobGetStatistics(&throwInfo, 1.0f, reinterpret_cast<void*>(std::uintptr_t{0x10})) == 0, "queue throwing statistics job");
    std::uint32_t thrownStartId = 0;
    bool startThrew = false;
    try {
        sceAjmBatchStart(context, &throwInfo, SCE_AJM_PRIORITY_MIN, &batchError, &thrownStartId);
    } catch (const std::runtime_error&) {
        startThrew = true;
    }
    Require(startThrew && thrownStartId != 0, "Start execution fault did not throw");
    Require(sceAjmBatchWait(context, thrownStartId, 0, nullptr) == kInvalidBatch, "failed Start left batch registered");
    Require(sceAjmBatchCancel(context, thrownStartId) == kInvalidBatch, "failed Start left batch cancellable");

    std::array<std::uint32_t, 32> throwConsole{};
    throwConsole[0] = 0x80000u << 6;
    throwConsole[1] = 24;
    throwConsole[2] = 4;
    throwConsole[3] = 0;
    appendBufferChunk(throwConsole, 4, 18, reinterpret_cast<void*>(std::uintptr_t{0x10}), 24);
    std::uint32_t thrownBufferId = 0;
    bool bufferThrew = false;
    try {
        sceAjmBatchStartBuffer(context, reinterpret_cast<const std::uint8_t*>(throwConsole.data()), 32, SCE_AJM_PRIORITY_MIN, &batchError, &thrownBufferId);
    } catch (const std::runtime_error&) {
        bufferThrew = true;
    }
    Require(bufferThrew && thrownBufferId != 0, "StartBuffer execution fault did not throw");
    Require(sceAjmBatchWait(context, thrownBufferId, 0, nullptr) == kInvalidBatch, "failed StartBuffer left batch registered");
    Require(sceAjmBatchCancel(context, thrownBufferId) == kInvalidBatch, "failed StartBuffer left batch cancellable");

    std::uint64_t syncSideband = 0xA5A5A5A5A5A5A5A5ull;
    AjmBatchInfo syncInfo{};
    std::array<std::uint8_t, 512> syncStorage{};
    Require(sceAjmBatchInitialize(syncStorage.data(), syncStorage.size(), &syncInfo) == 0, "initialize concurrent batch");
    Require(sceAjmBatchJobInitialize(&syncInfo, instance, pcmParams.data(), sizeof(pcmParams), &syncSideband) == 0, "queue Initialize for concurrent Wait");
    std::uint32_t syncBatchId = 0;
    AjmBatchError syncWaitError{0x11223344, reinterpret_cast<const void*>(std::uintptr_t{0x5566}), 99, reinterpret_cast<const void*>(std::uintptr_t{0x7788})};
    int syncStartResult = -1;
    const int syncWaitResult = RunConcurrentWait(context, &syncSideband, syncBatchId, syncWaitError, [&]() {
        syncStartResult = sceAjmBatchStart(context, &syncInfo, SCE_AJM_PRIORITY_MIN, &batchError, &syncBatchId);
    });
    Require(syncStartResult == 0 && syncBatchId != 0 && syncSideband == 0, "concurrent Start failed");
    Require(syncWaitResult == 0 && syncWaitError.error_code == 0 && syncWaitError.job_addr == nullptr && syncWaitError.cmd_offset == 0 && syncWaitError.job_ra == nullptr, "concurrent Wait failed or did not clear error");
    Require(sceAjmBatchWait(context, syncBatchId, 0, nullptr) == kInvalidBatch, "concurrently waited batch stayed registered");

    std::uint64_t throwSyncSideband = 0xA5A5A5A5A5A5A5A5ull;
    AjmBatchInfo concurrentThrowInfo{};
    std::array<std::uint8_t, 512> concurrentThrowStorage{};
    Require(sceAjmBatchInitialize(concurrentThrowStorage.data(), concurrentThrowStorage.size(), &concurrentThrowInfo) == 0, "initialize concurrent throwing batch");
    Require(sceAjmBatchJobInitialize(&concurrentThrowInfo, instance, pcmParams.data(), sizeof(pcmParams), &throwSyncSideband) == 0, "queue Initialize before throwing job");
    Require(sceAjmBatchJobGetStatistics(&concurrentThrowInfo, 1.0f, reinterpret_cast<void*>(std::uintptr_t{0x10})) == 0, "queue throwing statistics job for concurrent Wait");
    std::uint32_t concurrentThrowId = 0;
    AjmBatchError throwWaitError{0x11223344, reinterpret_cast<const void*>(std::uintptr_t{0x5566}), 99, reinterpret_cast<const void*>(std::uintptr_t{0x7788})};
    bool concurrentThrowCaught = false;
    const int throwWaitResult = RunConcurrentWait(context, &throwSyncSideband, concurrentThrowId, throwWaitError, [&]() {
        try {
            sceAjmBatchStart(context, &concurrentThrowInfo, SCE_AJM_PRIORITY_MIN, &batchError, &concurrentThrowId);
        } catch (const std::runtime_error&) {
            concurrentThrowCaught = true;
        }
    });
    Require(concurrentThrowCaught && concurrentThrowId != 0, "concurrent throwing Start did not throw");
    Require(throwWaitResult == kInvalidBatch, "concurrent Wait did not observe aborted batch failure");
    Require(throwWaitError.error_code == 0x11223344 && throwWaitError.cmd_offset == 99, "aborted concurrent Wait overwrote caller error");

    std::uint32_t unusedBatchId = 0;
    bool earlyReturnCompleted = false;
    const int skippedWaitResult = RunConcurrentWait(context, &syncSideband, unusedBatchId, syncWaitError, [&]() {
        earlyReturnCompleted = true;
    });
    Require(earlyReturnCompleted && skippedWaitResult == -1, "early exit RunConcurrentWait failed");

    bool propagatedThrowCaught = false;
    try {
        RunConcurrentWait(context, &syncSideband, unusedBatchId, syncWaitError, [&]() {
            throw std::runtime_error("pre-hook failure");
        });
    } catch (const std::runtime_error&) {
        propagatedThrowCaught = true;
    }
    Require(propagatedThrowCaught, "throwing RunConcurrentWait did not propagate");

    AjmBatchInfo slowInfo{};
    std::array<std::uint8_t, 512> slowStorage{};
    std::uint64_t slowSideband = 0;
    Require(sceAjmBatchInitialize(slowStorage.data(), slowStorage.size(), &slowInfo) == 0, "initialize slow wait batch");
    Require(sceAjmBatchJobClearContext(&slowInfo, instance, &slowSideband) == 0, "queue slow clear job");
    std::uint32_t slowBatchId = 0;
    Require(sceAjmBatchStart(context, &slowInfo, SCE_AJM_PRIORITY_MIN, &batchError, &slowBatchId) == 0, "start slow wait batch");
    AjmBatchError slowWaitError{0x11223344, nullptr, 7, nullptr};
    {
        std::lock_guard lock(g_waitCopyOutMutex);
        g_waitCopyOutTarget = reinterpret_cast<std::uintptr_t>(&slowWaitError);
        g_waitCopyOutEntered = false;
        g_waitCopyOutReleased = false;
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(PauseWaitCopyOutWriteHook);
    int slowWaitResult = -1;
    std::thread slowWaiter([&]() {
        slowWaitResult = sceAjmBatchWait(context, slowBatchId, 0, &slowWaitError);
    });
    {
        std::unique_lock lock(g_waitCopyOutMutex);
        Require(g_waitCopyOutCv.wait_for(lock, std::chrono::milliseconds(5000), []() { return g_waitCopyOutEntered; }), "slow wait did not enter error copy");
    }
    bool cancelCompleted = false;
    int cancelResult = -1;
    std::mutex cancelMutex;
    std::condition_variable cancelCv;
    std::thread cancelWorker([&]() {
        cancelResult = sceAjmBatchCancel(context, slowBatchId);
        {
            std::lock_guard cancelLock(cancelMutex);
            cancelCompleted = true;
        }
        cancelCv.notify_all();
    });
    bool canceledBeforeRelease = false;
    {
        std::unique_lock cancelLock(cancelMutex);
        canceledBeforeRelease = cancelCv.wait_for(cancelLock, std::chrono::milliseconds(5000), [&]() { return cancelCompleted; });
    }
    AjmBatchInfo fastInfo{};
    std::array<std::uint8_t, 512> fastStorage{};
    std::uint64_t fastSideband = 0;
    Require(sceAjmBatchInitialize(fastStorage.data(), fastStorage.size(), &fastInfo) == 0, "initialize concurrent batch while Wait copies error");
    Require(sceAjmBatchJobClearContext(&fastInfo, instance, &fastSideband) == 0, "queue concurrent clear job");
    std::uint32_t fastBatchId = 0;
    std::mutex fastMutex;
    std::condition_variable fastCv;
    bool fastCompleted = false;
    int fastStartResult = -1;
    int fastWaitResult = -1;
    std::thread fastWorker([&]() {
        AjmBatchError fastBatchError{};
        fastStartResult = sceAjmBatchStart(context, &fastInfo, SCE_AJM_PRIORITY_MIN, &fastBatchError, &fastBatchId);
        if (fastStartResult == 0) fastWaitResult = sceAjmBatchWait(context, fastBatchId, 0, &fastBatchError);
        {
            std::lock_guard fastLock(fastMutex);
            fastCompleted = true;
        }
        fastCv.notify_all();
    });
    bool finishedBeforeRelease = false;
    {
        std::unique_lock fastLock(fastMutex);
        finishedBeforeRelease = fastCv.wait_for(fastLock, std::chrono::milliseconds(5000), [&]() { return fastCompleted; });
    }
    {
        std::lock_guard lock(g_waitCopyOutMutex);
        g_waitCopyOutReleased = true;
    }
    g_waitCopyOutCv.notify_all();
    cancelWorker.join();
    fastWorker.join();
    slowWaiter.join();
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
    Require(canceledBeforeRelease && cancelResult == 0, "Cancel blocked by Wait error copy");
    Require(finishedBeforeRelease && fastStartResult == 0 && fastWaitResult == 0, "concurrent Start/Wait blocked by Wait error copy");
    Require(slowWaitResult == 0 && slowWaitError.error_code == 0, "paused slow Wait failed");

    Require(sceAjmInstanceDestroy(context, instance) == 0, "destroy PCM instance");
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    std::puts("AJM batch job guest pointer tests passed");
    return 0;
}
