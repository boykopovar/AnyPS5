#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
extern "C" _invalid_parameter_handler _set_thread_local_invalid_parameter_handler(_invalid_parameter_handler);
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

static void Require(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Aio check failed at line %d\n", line);
        std::abort();
    }
}
#define Check(value) Require((value), __LINE__)

static void WaitAio(std::int32_t id) {
    std::int32_t state = 0;
    Check(sceKernelAioWaitRequest(id, &state, nullptr) == 0 && (state == 3 || state == 0x10003));
}

static void DeleteAio(std::int32_t id) {
    std::int32_t removed = -1;
    Check(sceKernelAioDeleteRequest(id, &removed) == 0 && removed == 0);
}

#ifndef _WIN32
static void CheckExternalRecordLock(const char* path, bool blocked) {
    const pid_t child = ::fork();
    Check(child >= 0);
    if (child == 0) {
        const int fd = ::open(path, O_RDWR);
        if (fd < 0) ::_exit(2);
        struct flock lock{};
        lock.l_type = F_WRLCK;
        lock.l_whence = SEEK_SET;
        const int result = ::fcntl(fd, F_SETLK, &lock);
        if (result == 0) ::_exit(0);
        ::_exit(errno == EACCES || errno == EAGAIN ? 1 : 2);
    }
    int status = 0;
    Check(::waitpid(child, &status, 0) == child && WIFEXITED(status));
    Check(WEXITSTATUS(status) == (blocked ? 1 : 0));
}

static void CheckRecordLockThroughCompletion(const std::filesystem::path& file) {
    constexpr int SetLock = 12;
    constexpr std::int16_t Unlock = 2;
    constexpr std::int16_t WriteLock = 3;
    struct {
        std::int64_t start;
        std::int64_t length;
        std::int32_t pid;
        std::int16_t type;
        std::int16_t whence;
        std::int32_t system;
    } lock{0, 0, 0, WriteLock, 0, 0};
    const int lockFd = sceKernelOpen(file.c_str(), SCE_KERNEL_O_RDWR, 0);
    const int aioFd = sceKernelOpen(file.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Check(lockFd >= 0 && aioFd >= 0);
    Check(sceKernelFcntl(lockFd, SetLock, &lock) == 0);
    CheckExternalRecordLock(file.c_str(), true);

    for (int i = 0; i < 2; ++i) {
        char byte = 0;
        KernelAioResult result{-1, 0};
        KernelAioRwRequest request{0, 1, &byte, &result, aioFd};
        std::int32_t id = 0;
        Check(sceKernelAioSubmitReadCommands(&request, 1, 1, &id) == 0);
        WaitAio(id);
        Check(result.state == 3 && result.return_value == 1 && byte == '0');
        CheckExternalRecordLock(file.c_str(), true);
        DeleteAio(id);
    }

    lock.type = Unlock;
    Check(sceKernelFcntl(lockFd, SetLock, &lock) == 0);
    CheckExternalRecordLock(file.c_str(), false);
    Check(sceKernelClose(aioFd) == 0);
    Check(sceKernelClose(lockFd) == 0);
}
#endif

static void* MapReadOnlyPage() {
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READONLY);
    Check(page != nullptr);
#else
    void* page = mmap(nullptr, 4096, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Check(page != MAP_FAILED);
#endif
    return page;
}

static void UnmapReadOnlyPage(void* page) {
#ifdef _WIN32
    Check(VirtualFree(page, 0, MEM_RELEASE) != 0);
#else
    Check(munmap(page, 4096) == 0);
#endif
}

#ifdef _WIN32
static int g_parameterReports = 0;
static void CountParameterReport(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, std::uintptr_t) {
    ++g_parameterReports;
}
static void CheckBadPositionedDescriptors() {
    const auto file = std::filesystem::path("anyps5-aio-bad-descriptor-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    { std::ofstream stream(file, std::ios::binary); stream << "data"; Check(static_cast<bool>(stream)); }
    const int closed = sceKernelOpen(file.string().c_str(), SCE_KERNEL_O_RDWR, 0);
    Check(closed >= 0 && sceKernelClose(closed) == 0);
    const auto previous = _set_thread_local_invalid_parameter_handler(CountParameterReport);
    for (int descriptor : {-1, closed}) {
        for (std::size_t count : {std::size_t{0}, std::size_t{1}}) {
            char buffer = 'x';
            Check(sceKernelPread(descriptor, &buffer, count, 0) == SCE_KERNEL_ERROR_EBADF);
            Check(sceKernelPwrite(descriptor, &buffer, count, 0) == SCE_KERNEL_ERROR_EBADF);
            for (bool write : {false, true}) {
                KernelAioResult result{-1, 0};
                KernelAioRwRequest request{0, count, &buffer, &result, descriptor};
                std::int32_t id = 0;
                Check((write ? sceKernelAioSubmitWriteCommands(&request, 1, 1, &id)
                             : sceKernelAioSubmitReadCommands(&request, 1, 1, &id)) == 0);
                WaitAio(id);
                Check(result.state == 3 && result.return_value == SCE_KERNEL_ERROR_EBADF);
                std::int32_t removed = -1;
                Check(sceKernelAioDeleteRequest(id, &removed) == 0);
            }
            Check(buffer == 'x');
            Check(g_parameterReports == 0);
        }
    }
    Check(::_get_osfhandle(closed) == -1);
    Check(g_parameterReports == 1);
    Check(_set_thread_local_invalid_parameter_handler(previous) == CountParameterReport);
    Check(std::filesystem::remove(file));
}
#endif
static std::array<KernelAioResult, 2> g_completionResults;
static std::array<unsigned, 2> g_completionWrites;

static void NoticeCompletionWrite(std::uintptr_t address, std::size_t bytes) {
    for (std::size_t index = 0; index < g_completionResults.size(); ++index) {
        if (address == reinterpret_cast<std::uintptr_t>(&g_completionResults[index]) && bytes == sizeof(KernelAioResult)) ++g_completionWrites[index];
    }
}

static void CheckCompletionWrites() {
    const auto file = std::filesystem::path("anyps5-aio-completion-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    { std::ofstream stream(file, std::ios::binary); stream << "abcd"; Check(static_cast<bool>(stream)); }
    const int fd = sceKernelOpen(file.string().c_str(), SCE_KERNEL_O_RDWR, 0);
    Check(fd >= 0);
    for (const auto submit : {sceKernelAioSubmitReadCommands, sceKernelAioSubmitWriteCommands,
            sceKernelAioSubmitReadCommandsMultiple, sceKernelAioSubmitWriteCommandsMultiple}) {
        std::array<char, 2> bytes{'a', 'b'};
        KernelAioRwRequest requests[2]{{0, 1, &bytes[0], &g_completionResults[0], fd},
            {1, 1, &bytes[1], &g_completionResults[1], fd}};
        g_completionResults = {{{-7, 7}, {-7, 7}}};
        g_completionWrites = {};
        std::int32_t ids[2]{-7, -7};
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(NoticeCompletionWrite);
        const int submitted = submit(requests, 2, 1, ids);
        Check(submitted == 0);
        for (const auto id : ids) if (id > 0) WaitAio(id);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        for (std::size_t index = 0; index < 2; ++index) {
            Check(g_completionResults[index].return_value == 1 && g_completionResults[index].state == 3);
            Check(g_completionWrites[index] == 1);
            if (ids[index] > 0) DeleteAio(ids[index]);
        }
        Check(bytes[0] == 'a' && bytes[1] == 'b');
        for (auto& request : requests) request.fd = -1;
        g_completionResults = {{{-7, 7}, {-7, 7}}};
        g_completionWrites = {};
        ids[0] = ids[1] = -7;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(NoticeCompletionWrite);
        const int failedTransfers = submit(requests, 2, 1, ids);
        Check(failedTransfers == 0);
        for (const auto id : ids) if (id > 0) WaitAio(id);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        for (std::size_t index = 0; index < 2; ++index) {
            Check(g_completionResults[index].return_value == SCE_KERNEL_ERROR_EBADF && g_completionResults[index].state == 3);
            Check(g_completionWrites[index] == 1);
            if (ids[index] > 0) DeleteAio(ids[index]);
        }
    }
    void* readOnly = MapReadOnlyPage();
    for (auto* bad : {static_cast<KernelAioResult*>(readOnly), reinterpret_cast<KernelAioResult*>(std::uintptr_t{1})}) {
        for (const auto submit : {sceKernelAioSubmitReadCommands, sceKernelAioSubmitWriteCommands,
                sceKernelAioSubmitReadCommandsMultiple, sceKernelAioSubmitWriteCommandsMultiple}) {
            for (int iteration = 0; iteration < 520; ++iteration) {
                char byte = 'z';
                KernelAioResult untouched{-7, 7};
                KernelAioRwRequest requests[2]{{0, 1, &byte, bad, fd}, {1, 1, &byte, &untouched, fd}};
                std::int32_t ids[2]{-7, -7};
                Check(submit(requests, 2, 1, ids) == SCE_KERNEL_ERROR_EFAULT);
                Check(ids[0] == -7 && ids[1] == -7 && byte == 'z');
                Check(untouched.return_value == -7 && untouched.state == 7);
            }
        }
    }
    for (const auto submit : {sceKernelAioSubmitReadCommands, sceKernelAioSubmitWriteCommands,
            sceKernelAioSubmitReadCommandsMultiple, sceKernelAioSubmitWriteCommandsMultiple}) {
        char first = 'a';
        char second = 'z';
        KernelAioResult completed{-7, 7};
        KernelAioRwRequest requests[2]{{0, 1, &first, &completed, fd},
            {1, 1, &second, static_cast<KernelAioResult*>(readOnly), fd}};
        std::int32_t ids[2]{-7, -7};
        Check(submit(requests, 2, 1, ids) == SCE_KERNEL_ERROR_EFAULT);
        Check(completed.return_value == -7 && completed.state == 7 && second == 'z');
        Check(ids[0] == -7 && ids[1] == -7);
    }
    UnmapReadOnlyPage(readOnly);
    std::array<char, 4> contents{};
    Check(sceKernelPread(fd, contents.data(), contents.size(), 0) == 4);
    Check(std::memcmp(contents.data(), "abcd", 4) == 0);
    KernelAioResult result{-7, 7};
    KernelAioRwRequest request{0, 0, nullptr, &result, fd};
    std::int32_t id = -7;
    Check(sceKernelAioSubmitReadCommands(&request, 1, 1, &id) == 0 && id > 0);
    WaitAio(id);
    DeleteAio(id);
    Check(sceKernelClose(fd) == 0 && std::filesystem::remove(file));
}

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "completion-writes") == 0) { CheckCompletionWrites(); return 0; }
#ifdef _WIN32
    if (argc > 1 && std::strcmp(argv[1], "bad-descriptors") == 0) {
        CheckBadPositionedDescriptors();
        return 0;
    }
#endif
    const auto root = std::filesystem::path("anyps5-aio-test-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Check(std::filesystem::create_directory(root));
    const auto file = root / "data.bin";
    const std::string seed = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    { std::ofstream stream(file, std::ios::binary); stream << seed; }
#ifndef _WIN32
    CheckRecordLockThroughCompletion(file);
#endif
    static_assert(sizeof(KernelAioSchedulingParam) == 20);
    std::array<KernelAioSchedulingParam, 3> defaults{};
    defaults.fill({7, 7, 7, 7, 7});
    sceKernelAioInitializeParam(defaults.data());
    Check(defaults[0].schedulingWindowSize == 32 && defaults[0].delayedCountLimit == 32 && defaults[0].enableSplit == 1);
    Check(defaults[0].splitSize == 0x100000 && defaults[0].splitChunkSize == 0x100000);
    Check(defaults[1].schedulingWindowSize == 32 && defaults[1].delayedCountLimit == 32 && defaults[1].enableSplit == 1);
    Check(defaults[1].splitSize == 0x100000 && defaults[1].splitChunkSize == 0x100000);
    Check(defaults[2].schedulingWindowSize == 32 && defaults[2].delayedCountLimit == 32 && defaults[2].enableSplit == 0);
    Check(defaults[2].splitSize == 0 && defaults[2].splitChunkSize == 0);
    Check(sceKernelAioInitializeImpl(defaults.data(), 0x3c) == 0);
    KernelAioSchedulingParam consoleParam{7, 7, 7, 7, 7};
    Check(sceKernelAioSetParam(&consoleParam, 1, 1, 0, 0, 0) == 0);
    Check(consoleParam.schedulingWindowSize == 1 && consoleParam.delayedCountLimit == 1 && consoleParam.enableSplit == 0);
    Check(consoleParam.splitSize == 0 && consoleParam.splitChunkSize == 0);
    Check(sceKernelAioSetParam(&consoleParam, 4, 4, 1, 4096, 4096) == 0);
    Check(consoleParam.schedulingWindowSize == 4 && consoleParam.delayedCountLimit == 4 && consoleParam.enableSplit == 1);
    Check(consoleParam.splitSize == 4096 && consoleParam.splitChunkSize == 4096);
    std::array<KernelAioSchedulingParam, 3> schedulingParams{};
    schedulingParams.fill({7, 7, 7, 7, 7});
    Check(sceKernelAioSetParam(&schedulingParams[1], 64, 16, 1, 0x200000, 0x40000) == 0);
    Check(schedulingParams[1].schedulingWindowSize == 64 && schedulingParams[1].delayedCountLimit == 16);
    Check(schedulingParams[1].enableSplit == 1 && schedulingParams[1].splitSize == 0x200000 && schedulingParams[1].splitChunkSize == 0x40000);
    Check(schedulingParams[0].schedulingWindowSize == 7 && schedulingParams[0].splitChunkSize == 7);
    Check(schedulingParams[2].schedulingWindowSize == 7 && schedulingParams[2].splitChunkSize == 7);
    Check(sceKernelAioSetParam(&schedulingParams[2], 128, 128, 0, 0x1000000, 0x1000000) == 0);
    Check(schedulingParams[2].schedulingWindowSize == 128 && schedulingParams[2].delayedCountLimit == 128);
    Check(schedulingParams[2].enableSplit == 0 && schedulingParams[2].splitSize == 0x1000000 && schedulingParams[2].splitChunkSize == 0x1000000);
    const auto setParamRefuses = [&](std::int32_t window, std::int32_t delayed, std::uint32_t split, std::uint32_t size, std::uint32_t chunk) {
        KernelAioSchedulingParam untouchedParam{7, 7, 7, 7, 7};
        return sceKernelAioSetParam(&untouchedParam, window, delayed, split, size, chunk) == SCE_KERNEL_ERROR_EINVAL &&
            untouchedParam.schedulingWindowSize == 7 && untouchedParam.delayedCountLimit == 7 &&
            untouchedParam.enableSplit == 7 && untouchedParam.splitSize == 7 && untouchedParam.splitChunkSize == 7;
    };
    Check(setParamRefuses(129, 32, 1, 0x100000, 0x100000));
    Check(setParamRefuses(0x7fffffff, 32, 0, 0, 0));
    Check(setParamRefuses(-1, 32, 1, 0x100000, 0x100000));
    Check(setParamRefuses(32, 129, 1, 0x100000, 0x100000));
    Check(setParamRefuses(32, -1, 1, 0x100000, 0x100000));
    Check(setParamRefuses(32, 32, 2, 0x100000, 0x100000));
    Check(setParamRefuses(32, 32, 0xffffffffu, 0x100000, 0x100000));
    Check(setParamRefuses(32, 32, 1, 0x1000001, 0x100000));
    Check(setParamRefuses(32, 32, 1, 0x100000, 0x1000001));
    Check(setParamRefuses(32, 32, 1, 0, 0x100000));
    Check(setParamRefuses(32, 32, 1, 0x100000, 0));
    KernelAioSchedulingParam accepted{7, 7, 7, 7, 7};
    Check(sceKernelAioSetParam(&accepted, 0, 0, 0, 0, 0) == 0 && accepted.schedulingWindowSize == 0 && accepted.splitSize == 0);
    Check(sceKernelAioSetParam(&accepted, 1, 1, 0, 0xffffffffu, 0x1000001) == 0 && accepted.splitSize == 0xffffffffu && accepted.splitChunkSize == 0x1000001);
    Check(sceKernelAioSetParam(&accepted, 1, 1, 1, 1, 0x20000) == 0 && accepted.splitSize == 1 && accepted.splitChunkSize == 0x20000);
    Check(sceKernelAioSetParam(&accepted, 1, 1, 1, 0x10001, 0x1000000) == 0 && accepted.splitSize == 0x10001);
    bool nullThrew = false;
    try { sceKernelAioSetParam(nullptr, 32, 32, 1, 0x100000, 0x100000); } catch (const std::invalid_argument&) { nullThrew = true; }
    Check(nullThrew);
    auto* const badParam = reinterpret_cast<KernelAioSchedulingParam*>(1);
    Check(sceKernelAioSetParam(badParam, 32, 32, 1, 0x100000, 0x100000) == SCE_KERNEL_ERROR_EFAULT);
    Check(sceKernelAioSetParam(badParam, -1, 32, 1, 0x100000, 0x100000) == SCE_KERNEL_ERROR_EINVAL);
    bool initializeThrew = false;
    try { sceKernelAioInitializeParam(badParam); } catch (const std::invalid_argument&) { initializeThrew = true; }
    Check(initializeThrew);
    Check(sceKernelAioInitializeImpl(schedulingParams.data(), static_cast<std::int32_t>(sizeof(schedulingParams))) == 0);
    std::array<KernelAioSchedulingParam, 4> initParam{};
    initParam.fill({7, 7, 7, 7, 7});
    sceKernelAioInitializeParam(initParam.data());
    for (int index = 0; index < 2; ++index) {
        Check(initParam[index].schedulingWindowSize == 32 && initParam[index].delayedCountLimit == 32 && initParam[index].enableSplit == 1 &&
            initParam[index].splitSize == 0x100000 && initParam[index].splitChunkSize == 0x100000);
    }
    Check(initParam[2].schedulingWindowSize == 32 && initParam[2].delayedCountLimit == 32 && initParam[2].enableSplit == 0 &&
        initParam[2].splitSize == 0 && initParam[2].splitChunkSize == 0);
    Check(initParam[3].schedulingWindowSize == 7 && initParam[3].splitChunkSize == 7);
    for (const auto submit : {sceKernelAioSubmitReadCommands, sceKernelAioSubmitWriteCommands,
                             sceKernelAioSubmitReadCommandsMultiple, sceKernelAioSubmitWriteCommandsMultiple}) {
        auto* const unreadable = reinterpret_cast<KernelAioRwRequest*>(1);
        std::int32_t untouchedId = -1;
        Check(submit(unreadable, 0, 1, &untouchedId) == SCE_KERNEL_ERROR_EINVAL && untouchedId == -1);
        Check(submit(unreadable, 1, 1, &untouchedId) == SCE_KERNEL_ERROR_EFAULT && untouchedId == -1);
    }
    const int fd = sceKernelOpen(file.string().c_str(), SCE_KERNEL_O_RDONLY, 0);
    Check(fd >= 0);
    std::array<char, 16> first{};
    std::array<char, 16> second{};
    KernelAioResult firstResult{-1, 0};
    KernelAioResult secondResult{-1, 0};
    KernelAioRwRequest requests[2] = {
        {0, first.size(), first.data(), &firstResult, fd},
        {32, second.size(), second.data(), &secondResult, fd},
    };
    std::int32_t id = 0;
    Check(sceKernelAioSubmitReadCommands(requests, 2, 1, &id) == 0);
    Check(id > 0);
    std::int32_t state = 0;
    Check(sceKernelAioWaitRequest(id, &state, nullptr) == 0);
    Check(state == 3);
    Check(firstResult.state == 3 && firstResult.return_value == 16);
    Check(secondResult.state == 3 && secondResult.return_value == 16);
    Check(std::memcmp(first.data(), seed.data(), 16) == 0);
    Check(std::memcmp(second.data(), seed.data() + 32, 16) == 0);
    KernelAioResult invalidReadResult{-1, 0};
    KernelAioRwRequest invalidReadRequest{-1, first.size(), first.data(), &invalidReadResult, fd};
    std::int32_t invalidReadId = 0;
    Check(sceKernelAioSubmitReadCommands(&invalidReadRequest, 1, 1, &invalidReadId) == 0);
    std::int32_t invalidReadState = 0;
    Check(sceKernelAioWaitRequest(invalidReadId, &invalidReadState, nullptr) == 0);
    Check(invalidReadState == 3);
    Check(invalidReadResult.state == 3 && invalidReadResult.return_value == SCE_KERNEL_ERROR_EINVAL);
    std::array<char, 4> aggregateReadBuffer{};
    KernelAioResult aggregateReadSuccessResult{-1, 0};
    KernelAioResult aggregateReadErrorResult{-1, 0};
    KernelAioRwRequest aggregateReads[2] = {
        {4, aggregateReadBuffer.size(), aggregateReadBuffer.data(), &aggregateReadSuccessResult, fd},
        {-1, aggregateReadBuffer.size(), aggregateReadBuffer.data(), &aggregateReadErrorResult, fd},
    };
    std::int32_t aggregateReadId = 0;
    Check(sceKernelAioSubmitReadCommands(aggregateReads, 2, 1, &aggregateReadId) == 0);
    std::int32_t aggregateReadState = 0;
    Check(sceKernelAioWaitRequest(aggregateReadId, &aggregateReadState, nullptr) == 0);
    Check(aggregateReadState == 3);
    Check(aggregateReadSuccessResult.state == 3 && aggregateReadSuccessResult.return_value == 4);
    Check(aggregateReadErrorResult.state == 3 && aggregateReadErrorResult.return_value == SCE_KERNEL_ERROR_EINVAL);
    Check(std::memcmp(aggregateReadBuffer.data(), seed.data() + 4, aggregateReadBuffer.size()) == 0);
    std::int32_t pollFirstId = 0;
    Check(sceKernelAioSubmitReadCommands(requests, 1, 1, &pollFirstId) == 0);
    std::int32_t pollFirst = 0;
    std::int32_t cancelFirst = 0;
    do {
        Check(sceKernelAioPollRequest(pollFirstId, &pollFirst) == 0);
    } while (pollFirst == 2);
    Check(pollFirst == 3);
    Check(sceKernelAioPollRequest(pollFirstId, &pollFirst) == 0 && pollFirst == 0x10003);
    Check(sceKernelAioCancelRequest(pollFirstId, &cancelFirst) == 0 && cancelFirst == 3);
    Check(sceKernelAioDeleteRequest(pollFirstId, &cancelFirst) == 0 && cancelFirst == 0);
    std::int32_t polled = 0;
    Check(sceKernelAioPollRequest(id, &polled) == 0);
    Check(polled == 0x10003);
    Check(sceKernelAioWaitRequest(id, &state, nullptr) == 0 && state == 0x10003);
    std::int32_t deleted = -1;
    Check(sceKernelAioDeleteRequest(id, &deleted) == 0);
    Check(deleted == 0);
    Check(sceKernelClose(fd) == 0);
    const int writeFd = sceKernelOpen(file.string().c_str(), SCE_KERNEL_O_RDWR, 0);
    Check(writeFd >= 0);
    std::array<char, 5> written = {'H', 'E', 'L', 'L', 'O'};
    KernelAioResult writeResult{-1, 0};
    KernelAioRwRequest writeRequest{0, written.size(), written.data(), &writeResult, writeFd};
    std::int32_t writeId = 0;
    Check(sceKernelAioSubmitWriteCommands(&writeRequest, 1, 1, &writeId) == 0);
    std::int32_t writeState = 0;
    Check(sceKernelAioWaitRequest(writeId, &writeState, nullptr) == 0);
    Check(writeState == 3 && writeResult.state == 3 && writeResult.return_value == 5);
    KernelAioResult invalidWriteResult{-1, 0};
    KernelAioRwRequest invalidWriteRequest{-1, written.size(), written.data(), &invalidWriteResult, writeFd};
    std::int32_t invalidWriteId = 0;
    Check(sceKernelAioSubmitWriteCommands(&invalidWriteRequest, 1, 1, &invalidWriteId) == 0);
    std::int32_t invalidWriteState = 0;
    Check(sceKernelAioWaitRequest(invalidWriteId, &invalidWriteState, nullptr) == 0);
    Check(invalidWriteState == 3);
    Check(invalidWriteResult.state == 3 && invalidWriteResult.return_value == SCE_KERNEL_ERROR_EINVAL);
    std::array<char, 4> aggregateWriteBuffer = {'G', 'O', 'O', 'D'};
    KernelAioResult aggregateWriteSuccessResult{-1, 0};
    KernelAioResult aggregateWriteErrorResult{-1, 0};
    KernelAioRwRequest aggregateWrites[2] = {
        {8, aggregateWriteBuffer.size(), aggregateWriteBuffer.data(), &aggregateWriteSuccessResult, writeFd},
        {-1, aggregateWriteBuffer.size(), aggregateWriteBuffer.data(), &aggregateWriteErrorResult, writeFd},
    };
    std::int32_t aggregateWriteId = 0;
    Check(sceKernelAioSubmitWriteCommands(aggregateWrites, 2, 1, &aggregateWriteId) == 0);
    std::int32_t aggregateWriteState = 0;
    Check(sceKernelAioWaitRequest(aggregateWriteId, &aggregateWriteState, nullptr) == 0);
    Check(aggregateWriteState == 3);
    Check(aggregateWriteSuccessResult.state == 3 && aggregateWriteSuccessResult.return_value == 4);
    Check(aggregateWriteErrorResult.state == 3 && aggregateWriteErrorResult.return_value == SCE_KERNEL_ERROR_EINVAL);
    Check(sceKernelClose(writeFd) == 0);
    { std::ifstream stream(file, std::ios::binary); std::string contents; std::getline(stream, contents);
      Check(contents.rfind("HELLO", 0) == 0); }
    Check(std::filesystem::file_size(file) == seed.size());
    { std::ifstream stream(file, std::ios::binary);
      std::string contents{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
      Check(contents.size() == seed.size());
      Check(contents.substr(8, aggregateWriteBuffer.size()) == "GOOD");
      Check(contents.substr(12, 4) == seed.substr(12, 4)); }
    Check(sceKernelAioSubmitReadCommands(nullptr, 1, 1, &id) == SCE_KERNEL_ERROR_EFAULT);
    Check(sceKernelAioSubmitReadCommands(requests, 0, 1, &id) == SCE_KERNEL_ERROR_EINVAL);
    Check(sceKernelAioSubmitReadCommands(requests, 1, 1, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    state = 7;
    Check(sceKernelAioWaitRequest(9999, &state, nullptr) == 0 && state == SCE_KERNEL_ERROR_ESRCH);
    Check(sceKernelAioWaitRequest(id, nullptr, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Check(sceKernelAioPollRequest(id, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    for (const std::int32_t unknown : {0, -1, 511, 512, 100000}) {
        polled = 7;
        Check(sceKernelAioPollRequest(unknown, &polled) == 0 && polled == SCE_KERNEL_ERROR_ESRCH);
    }
    Check(sceKernelAioDeleteRequest(id, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    const int batchFd = sceKernelOpen(file.string().c_str(), SCE_KERNEL_O_RDWR, 0);
    Check(batchFd >= 0);
    Check(sceKernelLseek(batchFd, 2, 0) == 2);
    std::array<char, 4> batchReadBuffer{};
    KernelAioResult batchReadSuccessResult{-1, 0};
    KernelAioResult batchReadErrorResult{-1, 0};
    KernelAioRwRequest batchReads[2] = {
        {0, batchReadBuffer.size(), batchReadBuffer.data(), &batchReadSuccessResult, batchFd},
        {-1, batchReadBuffer.size(), batchReadBuffer.data(), &batchReadErrorResult, batchFd},
    };
    std::int32_t batchReadIds[2] = {0, 0};
    Check(sceKernelAioSubmitReadCommandsMultiple(batchReads, 2, 1, batchReadIds) == 0);
    Check(batchReadIds[0] > 0 && batchReadIds[1] > 0 && batchReadIds[0] != batchReadIds[1]);
    std::int32_t batchReadStates[2] = {0, 0};
    Check(sceKernelAioWaitRequests(batchReadIds, 2, batchReadStates, 1, nullptr) == 0);
    Check(batchReadStates[0] == 3 && batchReadStates[1] == 3);
    Check(batchReadSuccessResult.state == 3 && batchReadSuccessResult.return_value == 4);
    Check(batchReadErrorResult.state == 3 && batchReadErrorResult.return_value == SCE_KERNEL_ERROR_EINVAL);
    std::array<char, 4> batchWriteData = {'A', 'B', 'C', 'D'};
    KernelAioResult batchWriteSuccessResult{-1, 0};
    KernelAioResult batchWriteErrorResult{-1, 0};
    KernelAioRwRequest batchWrites[2] = {
        {12, batchWriteData.size(), batchWriteData.data(), &batchWriteSuccessResult, batchFd},
        {-1, batchWriteData.size(), batchWriteData.data(), &batchWriteErrorResult, batchFd},
    };
    std::int32_t batchWriteIds[2] = {0, 0};
    Check(sceKernelAioSubmitWriteCommandsMultiple(batchWrites, 2, 1, batchWriteIds) == 0);
    Check(batchWriteIds[0] > 0 && batchWriteIds[1] > 0 && batchWriteIds[0] != batchWriteIds[1]);
    std::int32_t batchWriteStates[2] = {0, 0};
    Check(sceKernelAioWaitRequests(batchWriteIds, 2, batchWriteStates, 1, nullptr) == 0);
    Check(batchWriteStates[0] == 3 && batchWriteStates[1] == 3);
    Check(batchWriteSuccessResult.state == 3 && batchWriteSuccessResult.return_value == 4);
    Check(batchWriteErrorResult.state == 3 && batchWriteErrorResult.return_value == SCE_KERNEL_ERROR_EINVAL);
    std::array<char, 4> patch = {'W', 'X', 'Y', 'Z'};
    KernelAioResult patchResult{-1, 0};
    KernelAioResult badResult{-1, 0};
    KernelAioRwRequest writeBatch[2] = {
        {8, patch.size(), patch.data(), &patchResult, batchFd},
        {0, patch.size(), patch.data(), &badResult, -1},
    };
    std::int32_t writeIds[2] = {0, 0};
    Check(sceKernelAioSubmitWriteCommandsMultiple(writeBatch, 2, 1, writeIds) == 0);
    Check(sceKernelLseek(batchFd, 0, 1) == 2);
    Check(writeIds[0] > 0 && writeIds[1] > 0 && writeIds[0] != writeIds[1]);
    std::int32_t writeStates[2] = {0, 0};
    Check(sceKernelAioWaitRequests(writeIds, 2, writeStates, 1, nullptr) == 0);
    Check(writeStates[0] == 3 && writeStates[1] == 3);
    Check(patchResult.state == 3 && patchResult.return_value == 4);
    Check(badResult.state == 3 && badResult.return_value == SCE_KERNEL_ERROR_EBADF);
    std::int32_t polledStates[2] = {0, 0};
    Check(sceKernelAioPollRequests(writeIds, 2, polledStates) == 0);
    Check(polledStates[0] == 0x10003 && polledStates[1] == 0x10003);
    std::array<char, 4> readBack{};
    std::array<char, 4> tail{};
    KernelAioResult readBackResult{-1, 0};
    KernelAioResult tailResult{-1, 0};
    KernelAioRwRequest readBatch[2] = {
        {8, readBack.size(), readBack.data(), &readBackResult, batchFd},
        {60, tail.size(), tail.data(), &tailResult, batchFd},
    };
    std::int32_t readIds[2] = {0, 0};
    Check(sceKernelAioSubmitReadCommandsMultiple(readBatch, 2, 1, readIds) == 0);
    Check(readIds[0] > 0 && readIds[1] > 0 && readIds[0] != readIds[1]);
    std::int32_t readStates[2] = {0, 0};
    Check(sceKernelAioWaitRequests(readIds, 2, readStates, 1, nullptr) == 0);
    Check(readStates[0] == 3 && readStates[1] == 3);
    Check(readBackResult.state == 3 && readBackResult.return_value == 4);
    Check(std::memcmp(readBack.data(), "WXYZ", 4) == 0);
    Check(tailResult.state == 3 && tailResult.return_value == 4);
    Check(std::memcmp(tail.data(), seed.data() + 60, 4) == 0);
    std::int32_t cancelled = 0;
    Check(sceKernelAioCancelRequest(readIds[0], &cancelled) == 0);
    Check(cancelled == 3);
    Check(sceKernelAioPollRequest(readIds[0], &polled) == 0);
    Check(polled == 0x10003);
    Check(sceKernelAioCancelRequest(0, &cancelled) == 0);
    Check(cancelled == SCE_KERNEL_ERROR_ESRCH);
    std::int32_t cancelIds[2] = {0, readIds[1]};
    std::int32_t cancelStates[2] = {0, 0};
    Check(sceKernelAioCancelRequests(cancelIds, 2, cancelStates) == 0);
    Check(cancelStates[0] == SCE_KERNEL_ERROR_ESRCH && cancelStates[1] == 3);
    Check(sceKernelAioPollRequest(readIds[1], &polled) == 0);
    Check(polled == 0x10003);
    Check(sceKernelAioCancelRequest(readIds[1], &cancelled) == 0 && cancelled == 3);
    Check(sceKernelAioPollRequests(readIds, 2, polledStates) == 0);
    Check(polledStates[0] == 0x10003 && polledStates[1] == 0x10003);
    std::int32_t deletedRets[2] = {-1, -1};
    Check(sceKernelAioDeleteRequests(writeIds, 2, deletedRets) == 0);
    Check(deletedRets[0] == 0 && deletedRets[1] == 0);
    Check(sceKernelAioPollRequest(writeIds[0], &polled) == 0);
    Check(polled == SCE_KERNEL_ERROR_ESRCH);
    Check(sceKernelAioDeleteRequests(writeIds, 2, deletedRets) == 0);
    Check(deletedRets[0] == SCE_KERNEL_ERROR_ESRCH && deletedRets[1] == SCE_KERNEL_ERROR_ESRCH);
    std::int32_t deletedRet = 7;
    Check(sceKernelAioDeleteRequest(writeIds[0], &deletedRet) == 0 && deletedRet == SCE_KERNEL_ERROR_ESRCH);
    std::uint32_t unknownTimeout = 1000;
    Check(sceKernelAioWaitRequests(writeIds, 2, polledStates, 1, &unknownTimeout) == 0);
    Check(polledStates[0] == SCE_KERNEL_ERROR_ESRCH && polledStates[1] == SCE_KERNEL_ERROR_ESRCH);
    Check(sceKernelAioDeleteRequests(writeIds, 0, deletedRets) == SCE_KERNEL_ERROR_EINVAL);
    Check(sceKernelClose(batchFd) == 0);
    std::int32_t badIds[2] = {readIds[0], 9999};
    std::int32_t untouched[2] = {7, 7};
    Check(sceKernelAioSubmitReadCommandsMultiple(nullptr, 1, 1, readIds) == SCE_KERNEL_ERROR_EFAULT);
    Check(sceKernelAioSubmitReadCommandsMultiple(readBatch, 1, 1, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Check(sceKernelAioSubmitWriteCommandsMultiple(writeBatch, 0, 1, writeIds) == SCE_KERNEL_ERROR_EINVAL);
    KernelAioRwRequest noResult{0, 1, readBack.data(), nullptr, batchFd};
    Check(sceKernelAioSubmitWriteCommandsMultiple(&noResult, 1, 1, writeIds) == SCE_KERNEL_ERROR_EFAULT);
    std::array<KernelAioRwRequest, 129> unread{};
    std::array<std::int32_t, 129> unreadIds{};
    unreadIds.fill(7);
    for (const auto submit : {sceKernelAioSubmitReadCommandsMultiple, sceKernelAioSubmitWriteCommandsMultiple, sceKernelAioSubmitReadCommands, sceKernelAioSubmitWriteCommands}) {
        Check(submit(unread.data(), 129, 1, unreadIds.data()) == SCE_KERNEL_ERROR_EINVAL);
        for (const std::int32_t priority : {0, 4, -1}) Check(submit(unread.data(), 1, priority, unreadIds.data()) == SCE_KERNEL_ERROR_EINVAL);
        Check(unreadIds[0] == 7);
    }
    Check(sceKernelAioWaitRequests(readIds, 2, nullptr, 1, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Check(sceKernelAioWaitRequests(nullptr, 2, readStates, 1, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Check(sceKernelAioWaitRequests(readIds, -1, readStates, 1, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Check(sceKernelAioWaitRequests(badIds, 2, untouched, 1, nullptr) == 0);
    Check(untouched[0] == 0x10003 && untouched[1] == SCE_KERNEL_ERROR_ESRCH);
    untouched[0] = untouched[1] = 7;
    Check(sceKernelAioPollRequests(readIds, 2, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Check(sceKernelAioPollRequests(nullptr, 2, readStates) == SCE_KERNEL_ERROR_EFAULT);
    Check(sceKernelAioPollRequests(readIds, -1, readStates) == SCE_KERNEL_ERROR_EINVAL);
    Check(sceKernelAioPollRequests(badIds, 2, untouched) == 0);
    Check(untouched[0] == 0x10003 && untouched[1] == SCE_KERNEL_ERROR_ESRCH);
    untouched[0] = untouched[1] = 7;
    Check(sceKernelAioPollRequests(readIds, 0, untouched) == SCE_KERNEL_ERROR_EINVAL);
    Check(sceKernelAioWaitRequests(readIds, 0, untouched, 1, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Check(sceKernelAioCancelRequests(readIds, 0, untouched) == SCE_KERNEL_ERROR_EINVAL);
    Check(sceKernelAioDeleteRequests(readIds, 0, untouched) == SCE_KERNEL_ERROR_EINVAL);
    Check(untouched[0] == 7 && untouched[1] == 7);
    for (const std::uint32_t mode : {0u, 3u, 4u, 0x100u, 0xffffffffu}) {
        Check(sceKernelAioWaitRequests(readIds, 2, untouched, mode, nullptr) == SCE_KERNEL_ERROR_EINVAL);
        Check(untouched[0] == 7 && untouched[1] == 7);
    }
    std::array<std::int32_t, 129> manyIds{};
    std::array<std::int32_t, 129> manyStates{};
    manyIds.fill(readIds[0]);
    manyStates.fill(7);
    Check(sceKernelAioDeleteRequests(manyIds.data(), 129, manyStates.data()) == SCE_KERNEL_ERROR_EINVAL);
    Check(sceKernelAioPollRequests(manyIds.data(), 129, manyStates.data()) == SCE_KERNEL_ERROR_EINVAL);
    Check(sceKernelAioWaitRequests(manyIds.data(), 129, manyStates.data(), 1, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Check(sceKernelAioCancelRequests(manyIds.data(), 129, manyStates.data()) == SCE_KERNEL_ERROR_EINVAL);
    Check(manyStates[0] == 7);
    Check(sceKernelAioPollRequests(manyIds.data(), 128, manyStates.data()) == 0 && manyStates[127] == manyStates[0]);
    Check(sceKernelAioCancelRequest(9999, &cancelled) == 0 && cancelled == SCE_KERNEL_ERROR_ESRCH);
    Check(sceKernelAioCancelRequest(readIds[0], nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Check(sceKernelAioCancelRequests(badIds, 2, untouched) == 0);
    Check(untouched[0] == 3 && untouched[1] == SCE_KERNEL_ERROR_ESRCH);
    Check(sceKernelAioCancelRequests(cancelIds, 2, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Check(sceKernelAioDeleteRequests(badIds, 2, untouched) == 0);
    Check(untouched[0] == 0 && untouched[1] == SCE_KERNEL_ERROR_ESRCH);
    Check(sceKernelAioDeleteRequests(writeIds, 2, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    const int faultFd = sceKernelOpen(file.string().c_str(), SCE_KERNEL_O_RDONLY, 0);
    Check(faultFd >= 0);
    const int retained = RetainAioDescriptor_nid_no_patch(faultFd);
    Check(retained >= 0 && retained != faultFd);
    Check(sceKernelClose(retained) == SCE_KERNEL_ERROR_EBADF);
    Check(close_nid_postfix(retained) == -1 && *__error_nid_postfix() == (SCE_KERNEL_ERROR_EBADF & 0xffff));
    Check(dup_nid_postfix(retained) == -1 && *__error_nid_postfix() == (SCE_KERNEL_ERROR_EBADF & 0xffff));
    Check(dup2_nid_postfix(faultFd, retained) == -1 && *__error_nid_postfix() == (SCE_KERNEL_ERROR_EBUSY & 0xffff));
    ReleaseAioDescriptor_nid_no_patch(retained);
    std::array<char, 4> faultBuffer{};
    KernelAioResult faultResult{-1, 0};
    KernelAioRwRequest faultRequest{0, faultBuffer.size(), faultBuffer.data(), &faultResult, faultFd};
    const auto finished = [&] {
        std::int32_t requestId = 0;
        Check(sceKernelAioSubmitReadCommands(&faultRequest, 1, 1, &requestId) == 0);
        KernelAioResult fenceResult{-1, 0};
        KernelAioRwRequest fence{0, 0, nullptr, &fenceResult, -1};
        std::int32_t fenceId = 0;
        Check(sceKernelAioSubmitReadCommands(&fence, 1, 1, &fenceId) == 0);
        WaitAio(fenceId);
        DeleteAio(fenceId);
        Check(faultResult.state == 3);
        return requestId;
    };
    auto* unreadable = reinterpret_cast<std::int32_t*>(0x10);
    std::int32_t kept[2] = {7, 7};
    Check(sceKernelAioPollRequests(unreadable, 0, kept) == SCE_KERNEL_ERROR_EINVAL);
    Check(sceKernelAioPollRequests(unreadable, 2, kept) == SCE_KERNEL_ERROR_EFAULT);
    Check(sceKernelAioCancelRequests(unreadable, 2, kept) == SCE_KERNEL_ERROR_EFAULT);
    Check(sceKernelAioDeleteRequests(unreadable, 2, kept) == SCE_KERNEL_ERROR_EFAULT);
    Check(sceKernelAioWaitRequests(unreadable, 2, kept, 1, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Check(kept[0] == 7 && kept[1] == 7);
    void* readOnly = MapReadOnlyPage();
    const int submitFd = sceKernelOpen(file.string().c_str(), SCE_KERNEL_O_RDWR, 0);
    Check(submitFd >= 0);
    const auto fileContents = [&] {
        std::ifstream stream(file, std::ios::binary);
        return std::string{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    };
    const std::string beforeSubmits = fileContents();
    for (void* bad : {static_cast<void*>(unreadable), readOnly}) {
        for (const auto submit : {sceKernelAioSubmitReadCommands, sceKernelAioSubmitWriteCommands,
                                 sceKernelAioSubmitReadCommandsMultiple, sceKernelAioSubmitWriteCommandsMultiple}) {
            for (const std::int32_t size : {1, 2}) {
                std::array<char, 4> marker = {'m', 'n', 'o', 'p'};
                KernelAioResult markerResults[2] = {{-1, 0}, {-1, 0}};
                KernelAioRwRequest markerRequests[2] = {
                    {0, marker.size(), marker.data(), &markerResults[0], submitFd},
                    {16, marker.size(), marker.data(), &markerResults[1], submitFd},
                };
                Check(submit(markerRequests, size, 1, static_cast<std::int32_t*>(bad)) == SCE_KERNEL_ERROR_EFAULT);
                Check(std::string(marker.data(), marker.size()) == "mnop");
                for (const auto& markerResult : markerResults) Check(markerResult.state == 0 && markerResult.return_value == -1);
            }
        }
    }
    Check(fileContents() == beforeSubmits);
    Check(sceKernelClose(submitFd) == 0);
    for (void* bad : {static_cast<void*>(unreadable), readOnly}) {
        auto* badState = static_cast<std::int32_t*>(bad);
        const std::int32_t pollId = finished();
        Check(sceKernelAioPollRequest(pollId, badState) == SCE_KERNEL_ERROR_EFAULT);
        Check(sceKernelAioPollRequest(pollId, &polled) == 0 && polled == 0x10003);
        const std::int32_t cancelId = finished();
        Check(sceKernelAioCancelRequest(cancelId, badState) == SCE_KERNEL_ERROR_EFAULT);
        Check(sceKernelAioPollRequest(cancelId, &polled) == 0 && polled == 3);
        const std::int32_t deleteId = finished();
        Check(sceKernelAioDeleteRequest(deleteId, badState) == SCE_KERNEL_ERROR_EFAULT);
        std::int32_t removed = 7;
        Check(sceKernelAioDeleteRequest(deleteId, &removed) == 0 && removed == SCE_KERNEL_ERROR_ESRCH);
        const std::int32_t waitId = finished();
        Check(sceKernelAioWaitRequest(waitId, badState, nullptr) == SCE_KERNEL_ERROR_EFAULT);
        Check(sceKernelAioPollRequest(waitId, &polled) == 0 && polled == 0x10003);
        std::int32_t waitIds[2] = {finished(), finished()};
        std::int32_t waitStates[2] = {7, 7};
        Check(sceKernelAioWaitRequests(waitIds, 2, badState, 1, nullptr) == SCE_KERNEL_ERROR_EFAULT);
        Check(sceKernelAioPollRequests(waitIds, 2, waitStates) == 0 && waitStates[0] == 0x10003 && waitStates[1] == 0x10003);
        Check(sceKernelAioDeleteRequests(waitIds, 2, waitStates) == 0 && waitStates[0] == 0 && waitStates[1] == 0);
        std::int32_t batchIds[2] = {finished(), finished()};
        std::int32_t batchStates[2] = {7, 7};
        Check(sceKernelAioPollRequests(batchIds, 2, badState) == SCE_KERNEL_ERROR_EFAULT);
        Check(sceKernelAioCancelRequests(batchIds, 2, badState) == SCE_KERNEL_ERROR_EFAULT);
        Check(sceKernelAioPollRequests(batchIds, 2, batchStates) == 0 && batchStates[0] == 0x10003 && batchStates[1] == 0x10003);
        Check(sceKernelAioDeleteRequests(batchIds, 2, badState) == SCE_KERNEL_ERROR_EFAULT);
        Check(sceKernelAioDeleteRequests(batchIds, 2, batchStates) == 0);
        Check(batchStates[0] == SCE_KERNEL_ERROR_ESRCH && batchStates[1] == SCE_KERNEL_ERROR_ESRCH);
        DeleteAio(pollId);
        DeleteAio(cancelId);
        DeleteAio(waitId);
    }
    Check(*static_cast<std::int32_t*>(readOnly) == 0);
    UnmapReadOnlyPage(readOnly);
    const std::int32_t twiceId = finished();
    std::int32_t twice[2] = {twiceId, twiceId};
    std::int32_t twiceStates[2] = {7, 7};
    Check(sceKernelAioPollRequests(twice, 2, twiceStates) == 0 && twiceStates[0] == 3 && twiceStates[1] == 0x10003);
    Check(sceKernelAioDeleteRequests(twice, 2, twiceStates) == 0 && twiceStates[0] == 0 && twiceStates[1] == SCE_KERNEL_ERROR_ESRCH);
    Check(sceKernelClose(faultFd) == 0);
    const auto shared = root / "shared.bin";
    std::string sharedContents;
    for (char letter : {'A', 'B', 'C', 'D'}) sharedContents.append(1024, letter);
    { std::ofstream stream(shared, std::ios::binary); stream << sharedContents; }
    const int sharedFd = sceKernelOpen(shared.string().c_str(), SCE_KERNEL_O_RDONLY, 0);
    Check(sharedFd >= 0);
    std::atomic<bool> misread{false};
    std::vector<std::thread> readers;
    for (std::int64_t offset = 0; offset < 4096; offset += 1024) {
        readers.emplace_back([&, offset] {
            for (int i = 0; i < 2000 && !misread; ++i) {
                std::array<char, 16> bytes{};
                KernelAioResult result{-1, 0};
                KernelAioRwRequest request{offset, bytes.size(), bytes.data(), &result, sharedFd};
                std::int32_t requestId = 0;
                if (sceKernelAioSubmitReadCommands(&request, 1, 1, &requestId) != 0) {
                    misread = true;
                    return;
                }
                WaitAio(requestId);
                if (result.state != 3 || result.return_value != 16 || std::memcmp(bytes.data(), sharedContents.data() + offset, 16) != 0) {
                    misread = true;
                }
                DeleteAio(requestId);
            }
        });
    }
    for (auto& reader : readers) reader.join();
    Check(!misread);
    Check(sceKernelClose(sharedFd) == 0);
    const auto appendFile = root / "append.bin";
    { std::ofstream stream(appendFile, std::ios::binary); stream << seed; }
    const int appendFd = sceKernelOpen(appendFile.string().c_str(), SCE_KERNEL_O_RDWR | SCE_KERNEL_O_APPEND, 0);
    Check(appendFd >= 0);
    std::array<char, 4> appendBuffer = {'T', 'A', 'I', 'L'};
    KernelAioResult appendResult{-1, 0};
    KernelAioRwRequest appendRequest{0, appendBuffer.size(), appendBuffer.data(), &appendResult, appendFd};
    std::int32_t appendId = 0;
    Check(sceKernelAioSubmitWriteCommands(&appendRequest, 1, 1, &appendId) == 0);
    std::int32_t appendState = 0;
    Check(sceKernelAioWaitRequest(appendId, &appendState, nullptr) == 0);
    Check(appendState == 3 && appendResult.state == 3 && appendResult.return_value == 4);
    Check(sceKernelClose(appendFd) == 0);
    { std::ifstream stream(appendFile, std::ios::binary);
      std::string contents{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
      Check(contents == seed + "TAIL"); }
    Check(std::filesystem::remove_all(root) > 0);
}
