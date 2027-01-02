#include "prx/libSceFios2/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <stdexcept>
#include <string>
#include <thread>

static void Require(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "guest_fios2_pending_operations check failed at line %d\n", line);
    std::_Exit(1);
}
#define REQUIRE(condition) Require((condition), __LINE__)

static std::string g_fixture;
static std::string g_written;

struct Hook {
    std::function<void()> onComplete;
    std::thread::id thread;
    std::int32_t error = SCE_FIOS_ERROR_UNKNOWN;
    std::string failure;
    std::atomic<int> completions{0};
    std::atomic<int> deletions{0};
};

static int APS5_VABI RunHook(void* context, SceFiosOp, SceFiosOpEvent event, int error) {
    auto& hook = *static_cast<Hook*>(context);
    if (event == SCE_FIOS_OPEVENT_DELETE) ++hook.deletions;
    if (event != SCE_FIOS_OPEVENT_COMPLETE) return 0;
    hook.thread = std::this_thread::get_id();
    hook.error = error;
    try {
        if (hook.onComplete) hook.onComplete();
    } catch (const std::exception& exception) {
        hook.failure = exception.what();
    }
    ++hook.completions;
    return 0;
}

static SceFiosOpAttr Attributes(Hook& hook) {
    SceFiosOpAttr attr{};
    attr.pCallback = RunHook;
    attr.pCallbackContext = &hook;
    return attr;
}

static std::string Contents(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

static void CheckPollFromCompletionCallback() {
    SceFiosOp other = 0;
    int polled = 0;
    int waited = 0;
    std::chrono::steady_clock::duration elapsed{};
    Hook hook;
    hook.onComplete = [&] {
        polled = sceFiosOpWaitUntil(other, 0);
        const auto start = std::chrono::steady_clock::now();
        waited = sceFiosOpWaitUntil(other, sceFiosTimeGetCurrent() + 30'000'000);
        elapsed = std::chrono::steady_clock::now() - start;
    };
    const SceFiosOpAttr attr = Attributes(hook);
    char byte = 'x';
    sceFiosSuspend();
    const SceFiosOp first = sceFiosFileGetSize(&attr, g_fixture.c_str());
    other = sceFiosFileRead(nullptr, g_fixture.c_str(), &byte, 1, 3);
    sceFiosResume();
    REQUIRE(sceFiosOpWait(first) == SCE_FIOS_OK);
    std::fprintf(stderr, "callback poll=0x%08x timed wait=0x%08x failure='%s'\n", static_cast<unsigned>(polled), static_cast<unsigned>(waited), hook.failure.c_str());
    REQUIRE(hook.failure.empty() && hook.thread != std::this_thread::get_id());
    REQUIRE(polled == SCE_FIOS_ERROR_TIMEOUT && waited == SCE_FIOS_ERROR_TIMEOUT);
    REQUIRE(elapsed >= std::chrono::milliseconds(30) && elapsed < std::chrono::seconds(5));
    REQUIRE(sceFiosOpWait(other) == SCE_FIOS_OK && byte == '3');
    sceFiosOpDelete(first);
    sceFiosOpDelete(other);
}

static void CheckEndlessWaitFromCompletionCallback() {
    SceFiosOp other = 0;
    Hook hook;
    hook.onComplete = [&] { sceFiosOpWait(other); };
    const SceFiosOpAttr attr = Attributes(hook);
    sceFiosSuspend();
    const SceFiosOp first = sceFiosFileGetSize(&attr, g_fixture.c_str());
    other = sceFiosFileGetSize(nullptr, g_fixture.c_str());
    sceFiosResume();
    REQUIRE(sceFiosOpWait(first) == SCE_FIOS_OK);
    REQUIRE(hook.failure == "Wait not implemented");
    REQUIRE(sceFiosOpWait(other) == SCE_FIOS_OK);
    sceFiosOpDelete(first);
    sceFiosOpDelete(other);
}

static void CheckWaitsFromSyncCallback() {
    enum class Action { Wait, WaitUntil, SyncWait, Delete };
    for (const Action action : {Action::Wait, Action::WaitUntil, Action::SyncWait, Action::Delete}) {
        Hook otherHook;
        const SceFiosOpAttr otherAttr = Attributes(otherHook);
        char byte = 'x';
        std::int64_t result = SCE_FIOS_ERROR_UNKNOWN;
        Hook hook;
        hook.onComplete = [&] {
            const SceFiosOp other = sceFiosFileRead(&otherAttr, g_fixture.c_str(), &byte, 1, 5);
            if (action == Action::Wait) result = sceFiosOpWait(other);
            if (action == Action::WaitUntil) result = sceFiosOpWaitUntil(other, sceFiosTimeGetCurrent() + 5'000'000'000);
            if (action == Action::SyncWait) result = sceFiosOpSyncWaitForIO(other) == 1 ? SCE_FIOS_OK : SCE_FIOS_ERROR_UNKNOWN;
            if (action == Action::Delete) result = SCE_FIOS_OK;
            if (action != Action::SyncWait) sceFiosOpDelete(other);
        };
        const SceFiosOpAttr attr = Attributes(hook);
        REQUIRE(sceFiosFileGetSizeSync(&attr, g_fixture.c_str()) == 10);
        std::fprintf(stderr, "sync callback action %d: result=0x%08x byte=%c failure='%s'\n", static_cast<int>(action), static_cast<unsigned>(result), byte, hook.failure.c_str());
        REQUIRE(hook.thread == std::this_thread::get_id() && hook.failure.empty());
        REQUIRE(result == SCE_FIOS_OK && byte == '5');
        REQUIRE(otherHook.completions == 1 && otherHook.deletions == 1 && otherHook.error == SCE_FIOS_OK);
    }
}

static void CheckDeleteFinishesPendingOperation() {
    Hook hook;
    const SceFiosOpAttr attr = Attributes(hook);
    std::filesystem::remove(g_written);
    sceFiosSuspend();
    const SceFiosOp unrelated = sceFiosFileGetSize(nullptr, g_fixture.c_str());
    const SceFiosOp write = sceFiosFileWrite(&attr, g_written.c_str(), "saved", 5, 0);
    sceFiosOpDelete(write);
    std::fprintf(stderr, "deleted write: contents='%s' error=0x%08x\n", Contents(g_written).c_str(), static_cast<unsigned>(hook.error));
    REQUIRE(!sceFiosIsValidHandle(write) && hook.completions == 1 && hook.deletions == 1);
    REQUIRE(hook.error == SCE_FIOS_OK && Contents(g_written) == "saved");
    REQUIRE(sceFiosIsSuspended() && !sceFiosOpIsDone(unrelated));
    sceFiosResume();
    REQUIRE(sceFiosOpWait(unrelated) == SCE_FIOS_OK);
    sceFiosOpDelete(unrelated);

    char byte = 'x';
    Hook cancelled;
    const SceFiosOpAttr cancelledAttr = Attributes(cancelled);
    sceFiosSuspend();
    const SceFiosOp read = sceFiosFileRead(&cancelledAttr, g_fixture.c_str(), &byte, 1, 0);
    sceFiosOpCancel(read);
    sceFiosOpDelete(read);
    sceFiosResume();
    REQUIRE(cancelled.error == SCE_FIOS_ERROR_CANCELLED && cancelled.deletions == 1 && byte == 'x');
}

static void CheckWaitForLaterCancellation() {
    SceFiosOp other = 0;
    int waited = SCE_FIOS_OK;
    int polled = SCE_FIOS_OK;
    int completionsAfterPoll = -1;
    SceFiosOp last = 0;
    Hook lastHook;
    Hook hook;
    hook.onComplete = [&] {
        waited = sceFiosOpWait(other);
        polled = sceFiosOpWaitUntil(last, 0);
        completionsAfterPoll = lastHook.completions;
    };
    const SceFiosOpAttr attr = Attributes(hook);
    const SceFiosOpAttr lastAttr = Attributes(lastHook);
    sceFiosSuspend();
    const SceFiosOp first = sceFiosFileGetSize(&attr, g_fixture.c_str());
    other = sceFiosFileGetSize(nullptr, g_fixture.c_str());
    last = sceFiosFileGetSize(&lastAttr, g_fixture.c_str());
    sceFiosCancelAllOps();
    sceFiosResume();
    std::fprintf(stderr, "later cancellation: wait=0x%08x poll=0x%08x failure='%s'\n", static_cast<unsigned>(waited), static_cast<unsigned>(polled), hook.failure.c_str());
    REQUIRE(hook.failure.empty() && hook.thread == std::this_thread::get_id());
    REQUIRE(waited == SCE_FIOS_ERROR_CANCELLED && polled == SCE_FIOS_ERROR_TIMEOUT);
    REQUIRE(completionsAfterPoll == 0 && lastHook.completions == 1 && lastHook.error == SCE_FIOS_ERROR_CANCELLED);
    for (const SceFiosOp op : {first, other, last}) {
        REQUIRE(sceFiosOpWait(op) == SCE_FIOS_ERROR_CANCELLED);
        sceFiosOpDelete(op);
    }
}

static void CheckCallbacksThatWaitForEachOther() {
    for (const bool workerWaitsFirst : {true, false}) {
        const auto pause = [](bool wait) { if (wait) std::this_thread::sleep_for(std::chrono::milliseconds(100)); };
        std::atomic<bool> workerBusy{false};
        std::atomic<bool> cancelling{false};
        std::atomic<SceFiosOp> cancelled{0};
        SceFiosOp queued = 0;
        int workerResult = SCE_FIOS_OK;
        int callerResult = SCE_FIOS_ERROR_UNKNOWN;
        Hook workerHook;
        Hook cancelledHook;
        workerHook.onComplete = [&] {
            workerBusy = true;
            while (!cancelling) std::this_thread::yield();
            pause(!workerWaitsFirst);
            workerResult = sceFiosOpWait(cancelled);
        };
        cancelledHook.onComplete = [&] {
            queued = sceFiosFileGetSize(nullptr, g_fixture.c_str());
            cancelling = true;
            pause(workerWaitsFirst);
            callerResult = sceFiosOpWait(queued);
        };
        const SceFiosOpAttr workerAttr = Attributes(workerHook);
        const SceFiosOpAttr cancelledAttr = Attributes(cancelledHook);
        const SceFiosOp first = sceFiosFileGetSize(&workerAttr, g_fixture.c_str());
        while (!workerBusy) std::this_thread::yield();
        cancelled = sceFiosFileGetSize(&cancelledAttr, g_fixture.c_str());
        sceFiosOpCancel(cancelled);
        REQUIRE(sceFiosOpWait(first) == SCE_FIOS_OK && sceFiosOpWait(queued) == SCE_FIOS_OK);
        std::fprintf(stderr, "worker 0x%08x '%s', caller 0x%08x '%s'\n", static_cast<unsigned>(workerResult), workerHook.failure.c_str(), static_cast<unsigned>(callerResult), cancelledHook.failure.c_str());
        REQUIRE(workerHook.failure.empty() != cancelledHook.failure.empty());
        REQUIRE(workerHook.failure.empty() ? workerResult == SCE_FIOS_ERROR_CANCELLED : workerHook.failure == "Wait not implemented");
        REQUIRE(cancelledHook.failure.empty() ? callerResult == SCE_FIOS_OK : cancelledHook.failure == "Wait not implemented");
        for (const SceFiosOp op : {first, cancelled.load(), queued}) sceFiosOpDelete(op);
    }
}

int main(int argc, char** argv) {
    REQUIRE(argc == 2);
    const std::string mode = argv[1];
    const std::string directory = "fios2_pending_" + mode;
    std::filesystem::create_directories(directory);
    g_fixture = directory + "/data.bin";
    g_written = directory + "/written.bin";
    std::ofstream(g_fixture, std::ios::binary) << "0123456789";
    std::uint32_t params[16] = {sizeof(params) << 1};
    REQUIRE(sceFiosInitialize(reinterpret_cast<const SceFiosParams*>(params)) == SCE_FIOS_OK);
    if (mode == "poll") CheckPollFromCompletionCallback();
    else if (mode == "endless") CheckEndlessWaitFromCompletionCallback();
    else if (mode == "sync-callback") CheckWaitsFromSyncCallback();
    else if (mode == "delete") CheckDeleteFinishesPendingOperation();
    else if (mode == "cancel") CheckWaitForLaterCancellation();
    else if (mode == "mutual") CheckCallbacksThatWaitForEachOther();
    else REQUIRE(false);
    REQUIRE(sceFiosIsIdle() && sceFiosGetAllOps(nullptr, 0) == 0);
    sceFiosTerminate();
    std::printf("guest_fios2_pending_operations %s passed\n", mode.c_str());
    return 0;
}
