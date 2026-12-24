#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include "tests/AioTest.hpp"

static void Require(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Aio check failed at line %d\n", line);
        std::abort();
    }
}
#define Check(value) Require((value), __LINE__)

static void DeleteAio(std::int32_t id) {
    std::int32_t removed = -1;
    Check(sceKernelAioDeleteRequest(id, &removed) == 0 && removed == 0);
}

static std::int32_t SubmitEmptyAio() {
    KernelAioResult result{-1, 0};
    KernelAioRwRequest request{0, 0, nullptr, &result, -1};
    std::int32_t id = 0;
    Check(sceKernelAioSubmitReadCommands(&request, 1, 1, &id) == 0);
    std::int32_t state = 0;
    do { Check(sceKernelAioPollRequest(id, &state) == 0); } while (state == 2);
    Check(state == 3 && result.state == 3 && result.return_value == SCE_KERNEL_ERROR_EBADF);
    return id;
}

static void CheckAioIdentity() {
    const auto retained = SubmitEmptyAio();
    std::int32_t state = 0;
    Check(sceKernelAioPollRequest(retained, &state) == 0 && state == 0x10003);
    auto previous = retained;
    for (int iteration = 0; iteration < 1100; ++iteration) {
        const auto id = SubmitEmptyAio();
        Check(id > previous);
        previous = id;
        DeleteAio(id);
        Check(sceKernelAioPollRequest(retained, &state) == 0 && state == 0x10003);
    }
    DeleteAio(retained);
    for (int iteration = 0; iteration < 1100; ++iteration) {
        const auto id = SubmitEmptyAio();
        Check(id > previous);
        previous = id;
        DeleteAio(id);
    }
    Check(sceKernelAioPollRequest(retained, &state) == 0 && state == SCE_KERNEL_ERROR_ESRCH);
}

static void CheckAioAdmission() {
    const auto file = std::filesystem::path("anyps5-aio-admission-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    { std::ofstream stream(file, std::ios::binary); stream << 'Z'; Check(static_cast<bool>(stream)); }
    const int fd = sceKernelOpen(file.string().c_str(), SCE_KERNEL_O_RDWR, 0);
    Check(fd >= 0);
    std::vector<std::int32_t> retained;
    for (int index = 0; index < 510; ++index) retained.push_back(SubmitEmptyAio());
    std::array<KernelAioResult, 2> results{{{-7, 7}, {-7, 7}}};
    char byte = 'X';
    KernelAioRwRequest requests[2]{{0, 1, &byte, &results[0], fd}, {0, 1, &byte, &results[1], fd}};
    std::int32_t state = 0;
    Check(sceKernelAioPollRequest(retained[0], &state) == 0 && state == 0x10003);
    for (const auto submit : {sceKernelAioSubmitReadCommandsMultiple, sceKernelAioSubmitWriteCommandsMultiple}) {
        std::int32_t ids[2]{-7, -7};
        bool refused = false;
        try { submit(requests, 2, 1, ids); } catch (const std::runtime_error&) { refused = true; }
        Check(refused && ids[0] == -7 && ids[1] == -7);
        Check(results[0].state == 7 && results[0].return_value == -7 && results[1].state == 7 && results[1].return_value == -7);
    }
    retained.push_back(SubmitEmptyAio());
    for (const auto submit : {sceKernelAioSubmitReadCommands, sceKernelAioSubmitWriteCommands}) {
        std::int32_t id = -7;
        bool refused = false;
        try { submit(requests, 1, 1, &id); } catch (const std::runtime_error&) { refused = true; }
        Check(refused && id == -7 && results[0].state == 7 && results[0].return_value == -7);
    }
    Check(sceKernelAioPollRequest(retained[0], &state) == 0 && state == 0x10003);
    { std::ifstream stream(file, std::ios::binary); Check(stream.get() == 'Z' && stream.get() == std::char_traits<char>::eof()); }
    for (const auto id : retained) DeleteAio(id);
    std::int32_t ids[2]{};
    Check(sceKernelAioSubmitReadCommandsMultiple(requests, 2, 1, ids) == 0);
    std::int32_t states[2]{};
    Check(sceKernelAioWaitRequests(ids, 2, states, 1, nullptr) == 0);
    Check(ids[0] != ids[1] && results[0].state == 3 && results[1].state == 3);
    for (const auto id : ids) DeleteAio(id);
    Check(sceKernelClose(fd) == 0 && std::filesystem::remove(file));
}

static int g_aioSourceCalls = 0;
static std::uintptr_t g_aioSourceAddress = 0;

static void FailAioSource(std::uintptr_t address, std::size_t) {
    if (address != g_aioSourceAddress) return;
    ++g_aioSourceCalls;
    throw std::runtime_error("AIO source fault injection");
}

static void CheckAioRollback() {
    const auto file = std::filesystem::path("anyps5-aio-rollback-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    { std::ofstream stream(file, std::ios::binary); stream << "zzz"; Check(static_cast<bool>(stream)); }
    const int fd = sceKernelOpen(file.string().c_str(), SCE_KERNEL_O_RDWR, 0);
    Check(fd >= 0);
    std::array<KernelAioResult, 3> results{};
    char byte = 'A';
    char failingByte = 'B';
    g_aioSourceAddress = reinterpret_cast<std::uintptr_t>(&failingByte);
    KernelAioRwRequest requests[3]{
        {0, 1, &byte, &results[0], fd},
        {1, 1, &failingByte, &results[1], fd},
        {2, 1, &byte, &results[2], fd},
    };
    for (const auto submit : {sceKernelAioSubmitWriteCommands, sceKernelAioSubmitWriteCommandsMultiple}) {
        GuestArena::GuestArenaSetHostReadHook_nid_no_patch(FailAioSource);
        for (int iteration = 0; iteration < 600; ++iteration) {
            results.fill({-7, 7});
            std::int32_t ids[3]{-7, -7, -7};
            const auto calls = g_aioSourceCalls;
            Check(submit(requests, 3, 1, ids) == 0 && ids[0] > 0);
            const auto idCount = submit == sceKernelAioSubmitWriteCommandsMultiple ? 3 : 1;
            std::int32_t states[3]{};
            Check(sceKernelAioWaitRequests(ids, idCount, states, 1, nullptr) == 0);
            for (int index = 0; index < idCount; ++index) {
                Check(states[index] == 3);
                DeleteAio(ids[index]);
            }
            Check(g_aioSourceCalls == calls + 1);
            Check(results[0].state == 3 && results[0].return_value == 1);
            Check(results[1].state == 3 && results[1].return_value == SCE_KERNEL_ERROR_EIO);
            Check(results[2].state == 3 && results[2].return_value == 1);
        }
        GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    }
    Check(sceKernelClose(fd) == 0);
    { std::ifstream stream(file, std::ios::binary); Check(stream.get() == 'A' && stream.get() == 'z' && stream.get() == 'A' && stream.get() == std::char_traits<char>::eof()); }
    Check(std::filesystem::remove(file));
    CheckAioAdmission();
}

static void CheckAioIdentityExhaustion() {
    const auto maximum = std::numeric_limits<std::int32_t>::max();
    AioAdvanceIdentityForTest_nid_no_patch(maximum);
    std::array<KernelAioResult, 2> results{{{-7, 7}, {-7, 7}}};
    KernelAioRwRequest requests[2]{{0, 0, nullptr, &results[0], -1}, {0, 0, nullptr, &results[1], -1}};
    std::int32_t ids[2]{-7, -7};
    bool refused = false;
    try { sceKernelAioSubmitReadCommandsMultiple(requests, 2, 1, ids); } catch (const std::runtime_error&) { refused = true; }
    Check(refused && ids[0] == -7 && ids[1] == -7 && results[0].state == 7 && results[1].state == 7);
    const auto final = SubmitEmptyAio();
    Check(final == maximum);
    DeleteAio(final);
    refused = false;
    try { sceKernelAioSubmitReadCommands(requests, 1, 1, ids); } catch (const std::runtime_error&) { refused = true; }
    Check(refused && ids[0] == -7 && results[0].state == 7);
    std::int32_t state = 0;
    Check(sceKernelAioPollRequest(final, &state) == 0 && state == SCE_KERNEL_ERROR_ESRCH);
}

static std::mutex g_aioGateMutex;
static std::condition_variable g_aioGateChanged;
static bool g_aioGateEntered = false;
static bool g_aioGateReleased = false;
static bool g_aioGateFails = false;
static std::uintptr_t g_aioGateSource = 0;

static void HoldAioSource(std::uintptr_t address, std::size_t) {
    if (address != g_aioGateSource) return;
    std::unique_lock lock(g_aioGateMutex);
    g_aioGateEntered = true;
    g_aioGateChanged.notify_all();
    Check(g_aioGateChanged.wait_for(lock, std::chrono::seconds(5), [] { return g_aioGateReleased; }));
    if (g_aioGateFails) throw std::runtime_error("AIO gated transfer failure");
}

static void CheckAioProcessingOwnership(bool fail) {
    g_aioGateFails = fail;
    const auto maximum = std::numeric_limits<std::int32_t>::max();
    AioAdvanceIdentityForTest_nid_no_patch(maximum - 4);
    const auto completed = SubmitEmptyAio();
    const auto pending = completed + 1;
    KernelAioResult result{-7, 7};
    const auto stem = "anyps5-aio-owned-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto original = stem + "-original";
    const auto replacement = stem + "-replacement";
    { std::ofstream stream(original, std::ios::binary); stream << 'a'; Check(static_cast<bool>(stream)); }
    { std::ofstream stream(replacement, std::ios::binary); stream << 'b'; Check(static_cast<bool>(stream)); }
    const int fd = sceKernelOpen(original.c_str(), SCE_KERNEL_O_RDWR, 0);
    const int replacementFd = sceKernelOpen(replacement.c_str(), SCE_KERNEL_O_RDWR, 0);
    Check(fd >= 0 && replacementFd >= 0);
    char byte = 'x';
    KernelAioRwRequest request{0, 1, &byte, &result, fd};
    std::int32_t submittedId = -7;
    g_aioGateSource = reinterpret_cast<std::uintptr_t>(&byte);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(HoldAioSource);
    Check(sceKernelAioSubmitWriteCommands(&request, 1, 1, &submittedId) == 0 && submittedId == pending);
    {
        std::unique_lock lock(g_aioGateMutex);
        Check(g_aioGateChanged.wait_for(lock, std::chrono::seconds(5), [] { return g_aioGateEntered; }));
    }
    std::int32_t state = -7;
    Check(sceKernelAioPollRequest(pending, &state) == 0 && state == 2);
    Check(sceKernelAioPollRequest(completed, &state) == 0 && state == 0x10003);
    Check(sceKernelAioPollRequest(pending, &state) == 0 && state == 2);
    std::int32_t waitOrIds[]{completed, pending};
    std::int32_t waitOrStates[]{-7, -7};
    Check(sceKernelAioWaitRequests(waitOrIds, 2, waitOrStates, 2, nullptr) == 0);
    Check(waitOrStates[0] == 0x10003 && waitOrStates[1] == 2);
    std::uint32_t timeout = 1000;
    Check(sceKernelAioWaitRequest(pending, &state, &timeout) == SCE_KERNEL_ERROR_ETIMEDOUT && state == 2);
    std::int32_t pendingIds[1]{pending};
    state = -7;
    Check(sceKernelAioWaitRequests(pendingIds, 1, &state, 1, &timeout) == SCE_KERNEL_ERROR_ETIMEDOUT && state == 2);
    auto* unreadableTimeout = reinterpret_cast<std::uint32_t*>(0x10);
    auto* unwritableState = reinterpret_cast<std::int32_t*>(0x10);
    state = -7;
    Check(sceKernelAioWaitRequest(pending, &state, unreadableTimeout) == SCE_KERNEL_ERROR_EFAULT && state == -7);
    Check(sceKernelAioWaitRequests(pendingIds, 1, &state, 1, unreadableTimeout) == SCE_KERNEL_ERROR_EFAULT && state == -7);
    Check(sceKernelAioWaitRequest(pending, unwritableState, &timeout) == SCE_KERNEL_ERROR_EFAULT);
    Check(sceKernelAioWaitRequests(pendingIds, 1, unwritableState, 1, &timeout) == SCE_KERNEL_ERROR_EFAULT);
    std::int32_t completedIds[1]{completed};
    Check(sceKernelAioWaitRequest(completed, &state, unreadableTimeout) == 0 && state == 0x10003);
    state = -7;
    Check(sceKernelAioWaitRequests(completedIds, 1, &state, 1, unreadableTimeout) == 0 && state == 0x10003);
    std::atomic<bool> waiterDone{false};
    std::int32_t waited = -7;
    std::thread waiter([&] {
        Check(sceKernelAioWaitRequest(pending, &waited, nullptr) == 0);
        waiterDone.store(true);
    });
    const auto waiterDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (AioProcessingWaitersForTest_nid_no_patch() == 0 && std::chrono::steady_clock::now() < waiterDeadline) std::this_thread::yield();
    Check(AioProcessingWaitersForTest_nid_no_patch() == 1);
    KernelAioResult concurrentResult{-7, 7};
    KernelAioRwRequest concurrentRequest{0, 0, nullptr, &concurrentResult, -1};
    std::int32_t concurrent = -7;
    Check(sceKernelAioSubmitReadCommands(&concurrentRequest, 1, 1, &concurrent) == 0 && concurrent > pending);
    Check(!waiterDone.load() && result.state == 7);
    Check(sceKernelClose(fd) == 0);
    Check(dup2_nid_postfix(replacementFd, fd) == fd);
    KernelAioResult deleteSingleResult{-7, 7};
    KernelAioRwRequest deleteSingleRequest{0, 0, nullptr, &deleteSingleResult, -1};
    std::int32_t deleteSingle = -7;
    Check(sceKernelAioSubmitReadCommands(&deleteSingleRequest, 1, 1, &deleteSingle) == 0 && deleteSingle > concurrent);
    KernelAioResult deleteMultiResult{-7, 7};
    KernelAioRwRequest deleteMultiRequest{0, 0, nullptr, &deleteMultiResult, -1};
    std::int32_t deleteMulti = -7;
    Check(sceKernelAioSubmitReadCommands(&deleteMultiRequest, 1, 1, &deleteMulti) == 0 && deleteMulti > deleteSingle);
    std::atomic<bool> cancelDone{false};
    std::int32_t cancelState = -7;
    std::thread cancelThread([&] {
        Check(sceKernelAioCancelRequest(pending, &cancelState) == 0);
        cancelDone.store(true);
    });
    std::atomic<bool> cancelMultiDone{false};
    std::int32_t cancelMultiIds[]{completed, pending};
    std::int32_t cancelMultiStates[]{-7, -7};
    std::thread cancelMultiThread([&] {
        Check(sceKernelAioCancelRequests(cancelMultiIds, 2, cancelMultiStates) == 0);
        cancelMultiDone.store(true);
    });
    std::atomic<bool> deleteDone{false};
    std::int32_t deleteState = -7;
    std::thread deleteThread([&] {
        Check(sceKernelAioDeleteRequest(deleteSingle, &deleteState) == 0);
        deleteDone.store(true);
    });
    std::atomic<bool> deleteMultiDone{false};
    std::int32_t deleteMultiIds[]{deleteMulti};
    std::int32_t deleteMultiStates[]{-7};
    std::thread deleteMultiThread([&] {
        Check(sceKernelAioDeleteRequests(deleteMultiIds, 1, deleteMultiStates) == 0);
        deleteMultiDone.store(true);
    });
    std::int32_t waitAllIds[]{completed, concurrent};
    std::int32_t waitAllStates[]{-7, -7};
    std::thread multiWaiter([&] {
        Check(sceKernelAioWaitRequests(waitAllIds, 2, waitAllStates, 1, nullptr) == 0);
    });
    const auto multiWaiterDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (AioProcessingWaitersForTest_nid_no_patch() < 6 && std::chrono::steady_clock::now() < multiWaiterDeadline) std::this_thread::yield();
    Check(AioProcessingWaitersForTest_nid_no_patch() == 6);
    Check(!cancelDone.load() && !cancelMultiDone.load() && !deleteDone.load() && !deleteMultiDone.load());
    {
        std::lock_guard lock(g_aioGateMutex);
        g_aioGateReleased = true;
        g_aioGateChanged.notify_all();
    }
    waiter.join();
    multiWaiter.join();
    cancelThread.join();
    cancelMultiThread.join();
    deleteThread.join();
    deleteMultiThread.join();
    Check(waitAllStates[0] == 0x10003 && waitAllStates[1] == 3);
    Check(cancelDone.load() && cancelState == 3);
    Check(cancelMultiDone.load() && cancelMultiStates[0] == 3 && cancelMultiStates[1] == 3);
    Check(deleteDone.load() && deleteState == 0);
    Check(deleteMultiDone.load() && deleteMultiStates[0] == 0);
    Check(sceKernelAioPollRequest(deleteSingle, &state) == 0 && state == SCE_KERNEL_ERROR_ESRCH);
    Check(sceKernelAioPollRequest(deleteMulti, &state) == 0 && state == SCE_KERNEL_ERROR_ESRCH);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    Check(waiterDone.load() && waited == 3 && submittedId == pending);
    Check(AioProcessingWaitersForTest_nid_no_patch() == 0);
    Check(result.state == 3 && result.return_value == (fail ? SCE_KERNEL_ERROR_EIO : 1));
    Check(sceKernelAioPollRequest(pending, &state) == 0 && state == 0x10003);
    for (const auto id : {completed, pending, concurrent}) DeleteAio(id);
    Check(sceKernelAioPollRequest(pending, &state) == 0 && state == SCE_KERNEL_ERROR_ESRCH);
    Check(sceKernelClose(fd) == 0 && sceKernelClose(replacementFd) == 0);
    { std::ifstream stream(original, std::ios::binary); Check(stream.get() == (fail ? 'a' : 'x')); }
    { std::ifstream stream(replacement, std::ios::binary); Check(stream.get() == 'b'); }
    Check(std::filesystem::remove(original) && std::filesystem::remove(replacement));
}

int main(int argc, char** argv) {
    Check(argc == 2);
    if (argc > 1 && std::strcmp(argv[1], "identity") == 0) { CheckAioIdentity(); return 0; }
    if (argc > 1 && std::strcmp(argv[1], "admission") == 0) { CheckAioAdmission(); return 0; }
    if (argc > 1 && std::strcmp(argv[1], "rollback") == 0) { CheckAioRollback(); return 0; }
    if (argc > 1 && std::strcmp(argv[1], "identity-exhaustion") == 0) { CheckAioIdentityExhaustion(); return 0; }
    if (argc > 1 && std::strcmp(argv[1], "processing") == 0) { CheckAioProcessingOwnership(false); return 0; }
    if (argc > 1 && std::strcmp(argv[1], "processing-rollback") == 0) { CheckAioProcessingOwnership(true); return 0; }
    Check(false);
}
