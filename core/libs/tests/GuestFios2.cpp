#include "prx/libSceFios2/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

static void Require(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "guest_fios2 check failed at line %d\n", line);
        std::abort();
    }
}
#define REQUIRE(condition) Require((condition), __LINE__)

static std::atomic<int> g_completed{0};
static std::atomic<int> g_deleted{0};
static std::atomic<int> g_lastError{0};
static std::atomic<int> g_lastOp{0};

static int APS5_VABI CountEvents(void* context, SceFiosOp op, SceFiosOpEvent event, int error) {
    REQUIRE(context == reinterpret_cast<void*>(0x1234));
    g_lastOp = op;
    if (event == SCE_FIOS_OPEVENT_COMPLETE) {
        g_lastError = error;
        ++g_completed;
    } else if (event == SCE_FIOS_OPEVENT_DELETE) {
        ++g_deleted;
    }
    return 0;
}

static std::int32_t g_filterModes[8]{};
static int g_filterCalls = 0;

static int APS5_VABI FilterCallback(void*, std::int32_t mode, void*) {
    if (g_filterCalls < 8) g_filterModes[g_filterCalls] = mode;
    ++g_filterCalls;
    return 0;
}

struct OverlayRecordTest {
    std::uint8_t type;
    std::uint8_t order;
    std::uint16_t destinationLength;
    std::uint16_t sourceLength;
    std::uint16_t reserved;
    std::int32_t processId;
    std::int32_t id;
    char destination[292];
    char source[292];
};

static_assert(sizeof(OverlayRecordTest) == 0x258);

struct CacheFilterConfigTest {
    std::uint64_t size;
    std::uint64_t workBufferSize;
    std::uint64_t blockSize;
    void* workBuffer;
    const char* path;
    std::uint64_t flags;
    std::uint64_t reserved[3];
};

struct RamCacheContextTest {
    std::uint64_t size;
    std::uint64_t workBufferSize;
    std::uint64_t blockSize;
    void* workBuffer;
    const char* path;
    std::uint64_t flags;
    std::uint64_t reserved[3];
};

static_assert(sizeof(CacheFilterConfigTest) == 0x48);
static_assert(sizeof(RamCacheContextTest) == 0x48);

static SceFiosOpAttr CountingAttr() {
    SceFiosOpAttr attr{};
    attr.pCallback = CountEvents;
    attr.pCallbackContext = reinterpret_cast<void*>(0x1234);
    return attr;
}

struct ThreadingContext {
    std::thread::id callerThread;
    std::mutex* mutex;
    std::atomic<bool>* ranOnCaller;
    std::atomic<bool>* ranOnWorker;
    std::atomic<Pthread>* workerPthread;
};

static int APS5_VABI ThreadingCallback(void* context, SceFiosOp op, SceFiosOpEvent event, int error) {
    (void)op;
    (void)error;
    if (event == SCE_FIOS_OPEVENT_COMPLETE) {
        auto* c = static_cast<ThreadingContext*>(context);
        if (std::this_thread::get_id() == c->callerThread) {
            c->ranOnCaller->store(true);
            return 0;
        }
        c->workerPthread->store(scePthreadSelf());
        c->mutex->lock();
        c->ranOnWorker->store(true);
        c->mutex->unlock();
    }
    return 0;
}

static void CheckCallbackThreading(const std::string& file) {
    const std::thread::id callerThread = std::this_thread::get_id();
    const Pthread callerPthread = scePthreadSelf();
    std::mutex callerMutex;
    std::atomic<bool> ranOnCaller{false};
    std::atomic<bool> ranOnWorker{false};
    std::atomic<Pthread> workerPthread{nullptr};

    callerMutex.lock();

    ThreadingContext ctx{callerThread, &callerMutex, &ranOnCaller, &ranOnWorker, &workerPthread};

    SceFiosOpAttr attr{};
    attr.pCallbackContext = &ctx;
    attr.pCallback = ThreadingCallback;

    const SceFiosOp op = sceFiosFileGetSize(&attr, file.c_str());
    REQUIRE(op > 0);
    callerMutex.unlock();

    REQUIRE(sceFiosOpWait(op) == SCE_FIOS_OK);
    REQUIRE(ranOnWorker.load());
    REQUIRE(!ranOnCaller.load());
    REQUIRE(workerPthread.load() != nullptr);
    REQUIRE(workerPthread.load() != callerPthread);
    sceFiosOpDelete(op);

    ranOnCaller.store(false);
    ranOnWorker.store(false);
    sceFiosSuspend();
    const SceFiosOp unrequested = sceFiosFileGetSize(nullptr, file.c_str());
    const SceFiosOp suspended = sceFiosFileGetSize(&attr, file.c_str());
    std::mutex waitMutex;
    std::condition_variable finished;
    bool returned = false;
    bool forcedResume = false;
    std::thread resumer([&] {
        std::unique_lock lock(waitMutex);
        if (!finished.wait_for(lock, std::chrono::seconds(2), [&] { return returned; })) {
            forcedResume = true;
            lock.unlock();
            sceFiosResume();
        }
    });
    const auto result = sceFiosOpSyncWait(suspended);
    {
        const std::lock_guard lock(waitMutex);
        returned = true;
    }
    finished.notify_all();
    resumer.join();
    const bool remainedSuspended = sceFiosIsSuspended();
    const bool unrequestedPending = !sceFiosOpIsDone(unrequested);
    if (!forcedResume) sceFiosResume();
    REQUIRE(sceFiosOpSyncWait(unrequested) == SCE_FIOS_OK);
    REQUIRE(!forcedResume && remainedSuspended && unrequestedPending);
    REQUIRE(result == SCE_FIOS_OK && ranOnWorker.load() && !ranOnCaller.load());
}

static void CheckInitialization() {
    REQUIRE(!sceFiosIsInitialized(nullptr));
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 0);
    REQUIRE(sceFiosArchiveSetDecompressorThreadCount(0) == 1);
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 1);
    REQUIRE(sceFiosArchiveSetDecompressorThreadCount(1) == 0);
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 0);
    REQUIRE(sceFiosArchiveSetDecompressorThreadCount(5) == 0);
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 0);
    std::uint32_t params[16] = {};
    params[0] = (sizeof(params) << 1) | 0u;
    params[3] = 0xfeedbeef;
    REQUIRE(sceFiosInitialize(reinterpret_cast<const SceFiosParams*>(params)) == SCE_FIOS_OK);
    REQUIRE(sceFiosIsInitialized(nullptr));
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 2);
    REQUIRE(sceFiosArchiveSetDecompressorThreadCount(0) == 1);
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 1);
    REQUIRE(sceFiosArchiveSetDecompressorThreadCount(1) == 1);
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 1);
    REQUIRE(sceFiosArchiveSetDecompressorThreadCount(2) == 2);
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 2);
    REQUIRE(sceFiosArchiveSetDecompressorThreadCount(3) == 2);
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 2);
    REQUIRE(sceFiosArchiveSetDecompressorThreadCount(5) == 2);
    REQUIRE(sceFiosArchiveSetDecompressorThreadCount(10) == 2);
    REQUIRE(sceFiosArchiveSetDecompressorThreadCount(255) == 2);
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 2);
    std::uint32_t copy[16] = {};
    REQUIRE(sceFiosIsInitialized(reinterpret_cast<SceFiosParams*>(copy)));
    REQUIRE(copy[3] == 0xfeedbeef);
    params[3] = 0x1;
    sceFiosUpdateParameters(reinterpret_cast<const SceFiosParams*>(params));
    REQUIRE(sceFiosIsInitialized(reinterpret_cast<SceFiosParams*>(copy)) && copy[3] == 0x1);
    REQUIRE(sceFiosDLLInitialize() != nullptr);
    REQUIRE(sceFiosDLLTerminate() == 0);
    REQUIRE(sceFiosIsInitialized(nullptr));
}

template <typename Call>
static bool ThrowsNotImplemented(const char* name, Call call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string(error.what()) == std::string(name) + " not implemented";
    }
    return false;
}

static void CheckArchiveExportsThrow(const std::string& directory, const std::string& file) {
    SceFiosSize mountSize = 0;
    SceFiosFH archive = 0;
    const SceFiosOpAttr attr = CountingAttr();
    const SceFiosOp sizeOp = sceFiosArchiveGetMountBufferSize(&attr, file.c_str(), &mountSize);
    REQUIRE(sizeOp > 0 && sceFiosOpSyncWait(sizeOp) == SCE_FIOS_ERROR_BAD_ARCHIVE);
    REQUIRE(sceFiosArchiveGetMountBufferSizeSync(nullptr, file.c_str(), &mountSize) == SCE_FIOS_ERROR_BAD_ARCHIVE);
    const SceFiosOp mountOp = sceFiosArchiveMount(&attr, &archive, file.c_str(), directory.c_str(), nullptr, 0, nullptr);
    REQUIRE(mountOp > 0 && sceFiosOpSyncWait(mountOp) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosArchiveMountSync(nullptr, &archive, file.c_str(), directory.c_str(), nullptr, 0, nullptr) == SCE_FIOS_ERROR_BAD_PTR);
    const SceFiosOp orderOp = sceFiosArchiveMountWithOrder(&attr, &archive, file.c_str(), directory.c_str(), nullptr, 0, nullptr, 0);
    REQUIRE(orderOp > 0 && sceFiosOpSyncWait(orderOp) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosArchiveMountWithOrderSync(nullptr, &archive, file.c_str(), directory.c_str(), nullptr, 0, nullptr, 0) == SCE_FIOS_ERROR_BAD_PTR);
    const SceFiosOp unmountOp = sceFiosArchiveUnmount(&attr, INT32_MAX);
    REQUIRE(unmountOp > 0 && sceFiosOpSyncWait(unmountOp) == SCE_FIOS_ERROR_BAD_FH);
    REQUIRE(sceFiosArchiveUnmountSync(nullptr, INT32_MAX) == SCE_FIOS_ERROR_BAD_FH);
    REQUIRE(mountSize == 0 && archive == 0);
    SceFiosOp ops[4]{};
    REQUIRE(sceFiosGetAllOps(ops, 4) == 0);
}

static void CheckQueries(const std::string& directory, const std::string& file) {
    REQUIRE(sceFiosIOFilterAdd(0, nullptr, nullptr) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosIOFilterAdd(-1, FilterCallback, nullptr) == SCE_FIOS_ERROR_BAD_INDEX);
    REQUIRE(sceFiosIOFilterAdd(256, FilterCallback, nullptr) == SCE_FIOS_ERROR_BAD_INDEX);
    REQUIRE(sceFiosIOFilterAdd(0, FilterCallback, reinterpret_cast<void*>(0x1234)) == SCE_FIOS_OK);
    REQUIRE(g_filterCalls == 1 && g_filterModes[0] == 0);
    REQUIRE(sceFiosIOFilterAdd(0, FilterCallback, reinterpret_cast<void*>(0x5678)) == SCE_FIOS_ERROR_BAD_INDEX);
    REQUIRE(g_filterCalls == 1);
    REQUIRE(sceFiosIOFilterRemove(0) == SCE_FIOS_OK && g_filterCalls == 2 && g_filterModes[1] == 1);
    REQUIRE(sceFiosIOFilterAdd(0, FilterCallback, reinterpret_cast<void*>(0x1234)) == SCE_FIOS_OK && g_filterModes[2] == 0);
    void* filterCallback = nullptr;
    void* filterContext = nullptr;
    REQUIRE(sceFiosIOFilterGetInfo(0, &filterCallback, &filterContext) == SCE_FIOS_OK);
    REQUIRE(filterCallback != nullptr && filterContext == reinterpret_cast<void*>(0x1234));
    REQUIRE(sceFiosIOFilterGetInfo(0, nullptr, nullptr) == SCE_FIOS_OK);
    REQUIRE(sceFiosIOFilterGetInfo(256, &filterCallback, &filterContext) == SCE_FIOS_ERROR_BAD_INDEX);
    std::uint8_t resolveRequest[0x410]{};
    std::uint8_t resolveResult[0x410]{};
    resolveRequest[0] = 0x10;
    REQUIRE(sceFiosResolveSync(nullptr, resolveRequest, resolveResult) == SCE_FIOS_OK);
    REQUIRE(std::memcmp(resolveRequest, resolveResult, sizeof(resolveRequest)) == 0);
    std::memset(resolveResult, 0, sizeof(resolveResult));
    const SceFiosOp resolveOp = sceFiosResolve(nullptr, resolveRequest, resolveResult);
    REQUIRE(resolveOp != 0);
    REQUIRE(sceFiosOpSyncWait(resolveOp) == SCE_FIOS_OK);
    REQUIRE(std::memcmp(resolveRequest, resolveResult, sizeof(resolveRequest)) == 0);
    sceFiosOpDelete(resolveOp);
    int cacheConfig = 0;
    int cacheContext = 0;
    REQUIRE(sceFiosIOFilterCache(nullptr, 0, &cacheContext) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosIOFilterCache(&cacheConfig, 0, &cacheContext) == SCE_FIOS_ERROR_BAD_SIZE);
    REQUIRE(sceFiosIOFilterCache(&cacheConfig, 0, nullptr) == SCE_FIOS_ERROR_BAD_SIZE);
    alignas(64) std::uint8_t psarcWork[0x100]{};
    std::uint64_t psarc[7]{0x38, sizeof(psarcWork), reinterpret_cast<std::uint64_t>(psarcWork), 0, 0, 0, 0};
    std::uint64_t psarcBad[7]{};
    std::memcpy(psarcBad, psarc, sizeof(psarc));
    psarcBad[0] = 0x30;
    REQUIRE(sceFiosIOFilterPsarcDearchiver(psarcBad, 0, nullptr) == SCE_FIOS_ERROR_BAD_SIZE);
    std::memcpy(psarcBad, psarc, sizeof(psarc));
    psarcBad[2] += 8;
    REQUIRE(sceFiosIOFilterPsarcDearchiver(psarcBad, 0, nullptr) == SCE_FIOS_ERROR_BAD_ALIGNMENT);
    std::memcpy(psarcBad, psarc, sizeof(psarc));
    psarcBad[3] = 2;
    REQUIRE(sceFiosIOFilterPsarcDearchiver(psarcBad, 0, nullptr) == SCE_FIOS_ERROR_BAD_FLAGS);
    std::memcpy(psarcBad, psarc, sizeof(psarc));
    psarcBad[6] = 1;
    REQUIRE(sceFiosIOFilterPsarcDearchiver(psarcBad, 0, nullptr) == SCE_FIOS_ERROR_BAD_SIZE);
    REQUIRE(sceFiosIOFilterPsarcDearchiver(psarc, 0, nullptr) == SCE_FIOS_OK);
    char psarcText[0x100]{};
    REQUIRE(sceFiosIOFilterPsarcDearchiver(psarc, 2, psarcText) == SCE_FIOS_OK);
    REQUIRE(std::strcmp(psarcText, "description not implemented") == 0);
    REQUIRE(sceFiosIOFilterPsarcDearchiver(psarc, 2, nullptr) == static_cast<std::int32_t>(0x8082001Du));
    REQUIRE(sceFiosIOFilterPsarcDearchiver(psarc, -1, nullptr) == static_cast<std::int32_t>(0x8082001Du));
    std::uint16_t psarcSlot = 7;
    REQUIRE(sceFiosIOFilterPsarcDearchiver(psarc, -1, &psarcSlot) == SCE_FIOS_OK && psarcSlot == 7);
    REQUIRE(sceFiosIOFilterAdd(1, reinterpret_cast<SceFiosIOFilterCallback>(sceFiosIOFilterPsarcDearchiver), psarc) == SCE_FIOS_OK);
    REQUIRE(sceFiosIOFilterRemove(1) == SCE_FIOS_OK);
    REQUIRE(sceFiosIOFilterPsarcDearchiver(psarc, 3, psarcText) == static_cast<std::int32_t>(0x8082001Du));
    REQUIRE(sceFiosIOFilterPsarcDearchiver(psarc, 1, nullptr) == SCE_FIOS_OK);
    REQUIRE(sceFiosIOFilterPsarcDearchiver(nullptr, 0, nullptr) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosIOFilterPsarcDearchiver(nullptr, 1, nullptr) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosIOFilterPsarcDearchiver(psarc, 2, psarcText) == SCE_FIOS_ERROR_BAD_PTR);
    char overlayResult[0x400]{};
    REQUIRE(sceFiosOverlayResolveSync(0, file.c_str(), overlayResult, sizeof(overlayResult)) == SCE_FIOS_OK && file == overlayResult);
    REQUIRE(sceFiosOverlayResolveSync(1, file.c_str(), overlayResult, sizeof(overlayResult)) == SCE_FIOS_OK && file == overlayResult);
    REQUIRE(sceFiosOverlayResolveSync(0, file.c_str(), overlayResult, 0x401) == SCE_FIOS_ERROR_BAD_SIZE);
    REQUIRE(sceFiosOverlayResolveSync(0, nullptr, overlayResult, sizeof(overlayResult)) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosOverlayResolveSync(0, file.c_str(), nullptr, sizeof(overlayResult)) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosOverlayResolveSync(0, file.c_str(), overlayResult, file.size()) == SCE_FIOS_ERROR_PATH_TOO_LONG);
    std::memset(overlayResult, 0, sizeof(overlayResult));
    REQUIRE(sceFiosOverlayResolveSync(2, file.c_str(), overlayResult, sizeof(overlayResult)) == SCE_FIOS_ERROR_BAD_RESOLVE_FLAG && file == overlayResult);
    REQUIRE(sceFiosOverlayResolveSync(-1, file.c_str(), overlayResult, sizeof(overlayResult)) == SCE_FIOS_ERROR_BAD_RESOLVE_FLAG);
    REQUIRE(sceFiosOverlayResolveSync(0, nullptr, nullptr, 0x401) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosOverlayResolveSync(0, nullptr, overlayResult, 0x401) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosOverlayResolveSync(0, file.c_str(), nullptr, 0x401) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosOverlayResolveSync(2, nullptr, overlayResult, sizeof(overlayResult)) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosOverlayResolveSync(-1, file.c_str(), nullptr, sizeof(overlayResult)) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosOverlayResolveSync(0, file.c_str(), overlayResult, 0) == SCE_FIOS_ERROR_PATH_TOO_LONG);
    REQUIRE(sceFiosOverlayResolveSync(0, file.c_str(), overlayResult, file.size() + 1) == SCE_FIOS_OK && file == overlayResult);
    REQUIRE(sceFiosOverlayResolveSync(0, "", overlayResult, sizeof(overlayResult)) == SCE_FIOS_OK && std::strlen(overlayResult) == 0);
    OverlayRecordTest overlay{};
    overlay.type = 0;
    overlay.order = 1;
    std::memcpy(overlay.destination, directory.c_str(), directory.size() + 1);
    std::memcpy(overlay.source, file.c_str(), file.size() + 1);
    std::int32_t overlayId = 0;
    REQUIRE(sceFiosOverlayAdd(nullptr, &overlayId) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosOverlayAdd(&overlay, &overlayId) == SCE_FIOS_OK);
    REQUIRE(overlayId > 0);
    OverlayRecordTest overlayInfo{};
    REQUIRE(sceFiosOverlayGetInfo(overlayId, &overlayInfo) == SCE_FIOS_OK);
    REQUIRE(overlayInfo.id == overlayId && overlayInfo.type == overlay.type && overlayInfo.order == overlay.order);
    REQUIRE(overlayInfo.destinationLength == directory.size() && overlayInfo.sourceLength == file.size());
    std::int32_t overlayIds[4]{};
    std::uint64_t overlayCount = 0;
    REQUIRE(sceFiosOverlayGetList(overlayIds, 4, &overlayCount) == SCE_FIOS_OK);
    REQUIRE(overlayCount == 1 && overlayIds[0] == overlayId);
    alignas(64) std::uint8_t cacheWork[0x20000]{};
    CacheFilterConfigTest validCacheConfig{sizeof(CacheFilterConfigTest), sizeof(cacheWork), 0x10000, cacheWork, directory.c_str(), 0, {}};
    RamCacheContextTest validCacheContext{sizeof(RamCacheContextTest), sizeof(cacheWork), 0x10000, cacheWork, directory.c_str(), 0, {}};
    REQUIRE(sceFiosIOFilterCache(&validCacheConfig, 0, &validCacheContext) == SCE_FIOS_OK);
    REQUIRE(sceFiosIOFilterCache(&validCacheConfig, 1, &validCacheContext) == SCE_FIOS_ERROR_BAD_INDEX);
    overlay.type = 2;
    REQUIRE(sceFiosOverlayModify(overlayId, &overlay) == SCE_FIOS_OK);
    REQUIRE(sceFiosOverlayGetInfo(overlayId, &overlayInfo) == SCE_FIOS_OK && overlayInfo.type == 2);
    REQUIRE(sceFiosOverlayRemove(overlayId) == SCE_FIOS_OK);
    REQUIRE(sceFiosOverlayGetInfo(overlayId, &overlayInfo) == SCE_FIOS_ERROR_BAD_OVERLAY);
    REQUIRE(sceFiosOverlayRemove(overlayId) == SCE_FIOS_ERROR_BAD_OVERLAY);
    REQUIRE(sceFiosOverlayGetList(overlayIds, 4, &overlayCount) == SCE_FIOS_OK && overlayCount == 0);
    CheckArchiveExportsThrow(directory, file);
    sceFiosCacheFlushSync();
    sceFiosCacheFlushFileSync(file.c_str());
    sceFiosCacheFlushFileRangeSync(file.c_str(), 0, 10);
    REQUIRE(sceFiosCachePrefetchFileSync(nullptr, file.c_str()) == SCE_FIOS_ERROR_UNIMPLEMENTED);
    REQUIRE(sceFiosCachePrefetchFileRangeSync(nullptr, file.c_str(), 0, 10) == SCE_FIOS_OK);
    REQUIRE(sceFiosCachePrefetchFile(nullptr, file.c_str()) == 0);
    REQUIRE(sceFiosCachePrefetchFileRange(nullptr, file.c_str(), 0, 10) == 0);
    REQUIRE(sceFiosCacheContainsFileRangeSync(file.c_str(), 0, 10) == SCE_FIOS_ERROR_BAD_INDEX);
    REQUIRE(sceFiosCacheContainsFileRangeSync((directory + "/missing").c_str(), 0, 1) == SCE_FIOS_ERROR_BAD_INDEX);
    REQUIRE(sceFiosExistsSync(nullptr, file.c_str()));
    REQUIRE(sceFiosExistsSync(nullptr, directory.c_str()));
    REQUIRE(!sceFiosExistsSync(nullptr, (directory + "/missing").c_str()));
    REQUIRE(sceFiosFileExistsSync(nullptr, file.c_str()));
    REQUIRE(!sceFiosFileExistsSync(nullptr, directory.c_str()));
    REQUIRE(sceFiosDirectoryExistsSync(nullptr, directory.c_str()));
    REQUIRE(!sceFiosDirectoryExistsSync(nullptr, file.c_str()));
    REQUIRE(!sceFiosDirectoryExistsSync(nullptr, (directory + "/missing").c_str()));
    REQUIRE(!sceFiosDirectoryExistsSync(nullptr, nullptr));
    REQUIRE(!sceFiosDirectoryExistsSync(nullptr, ""));
    REQUIRE(!sceFiosExistsSync(nullptr, nullptr));
    REQUIRE(!sceFiosExistsSync(nullptr, ""));

    REQUIRE(sceFiosFileGetSizeSync(nullptr, file.c_str()) == 10);
    REQUIRE(sceFiosFileGetSizeSync(nullptr, directory.c_str()) == SCE_FIOS_ERROR_NOT_A_FILE);
    REQUIRE(sceFiosFileGetSizeSync(nullptr, (directory + "/missing").c_str()) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(sceFiosFileGetSizeSync(nullptr, nullptr) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosFileGetSizeSync(nullptr, "") == SCE_FIOS_ERROR_BAD_PATH);
    const std::string tooLong(2000, 'a');
    REQUIRE(sceFiosFileGetSizeSync(nullptr, tooLong.c_str()) == SCE_FIOS_ERROR_PATH_TOO_LONG);
    REQUIRE(!sceFiosDirectoryExistsSync(nullptr, tooLong.c_str()));

    SceFiosStat stat{};
    std::memset(&stat, 0xaa, sizeof(stat));
    REQUIRE(sceFiosStatSync(nullptr, file.c_str(), &stat) == SCE_FIOS_OK);
    REQUIRE(stat.fileSize == 10 && (stat.statFlags & SCE_FIOS_STAT_DIRECTORY) == 0);
    REQUIRE(stat.modificationDate > 1000000000ull * 1000000000ull);
    REQUIRE((stat.mode & 0170000) == 0100000);
    REQUIRE(sceFiosStatSync(nullptr, directory.c_str(), &stat) == SCE_FIOS_OK);
    REQUIRE((stat.statFlags & SCE_FIOS_STAT_DIRECTORY) != 0);
    REQUIRE(sceFiosStatSync(nullptr, (directory + "/missing").c_str(), &stat) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(sceFiosStatSync(nullptr, file.c_str(), nullptr) == SCE_FIOS_ERROR_BAD_PTR);

    SceFiosStat asyncStat{};
    std::memset(&asyncStat, 0xaa, sizeof(asyncStat));
    const SceFiosOp statOp = sceFiosStat(nullptr, file.c_str(), &asyncStat);
    REQUIRE(sceFiosOpWait(statOp) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetError(statOp) == SCE_FIOS_OK && asyncStat.fileSize == 10 && (asyncStat.statFlags & SCE_FIOS_STAT_DIRECTORY) == 0);
    REQUIRE(sceFiosOpSyncWait(statOp) == 0);
    const SceFiosOp directoryStat = sceFiosStat(nullptr, directory.c_str(), &asyncStat);
    REQUIRE(sceFiosOpWait(directoryStat) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetError(directoryStat) == SCE_FIOS_OK && (asyncStat.statFlags & SCE_FIOS_STAT_DIRECTORY) != 0);
    REQUIRE(sceFiosOpSyncWait(directoryStat) == 0);
    const SceFiosOp missingStat = sceFiosStat(nullptr, (directory + "/missing").c_str(), &asyncStat);
    REQUIRE(sceFiosOpWait(missingStat) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(sceFiosOpGetError(missingStat) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(sceFiosOpSyncWait(missingStat) == SCE_FIOS_ERROR_BAD_PATH);
}

static void CheckPathCompare() {
    REQUIRE(sceFiosPathcmp("a/b", "a/b") == 0);
    REQUIRE(sceFiosPathcmp("", "") == 0);
    REQUIRE(sceFiosPathcmp("a", "b") < 0);
    REQUIRE(sceFiosPathcmp("b", "a") > 0);
    REQUIRE(sceFiosPathcmp("A", "a") < 0);
    REQUIRE(sceFiosPathcmp("ab", "a") > 0);
    REQUIRE(sceFiosPathcmp("a", "ab") < 0);
    REQUIRE(sceFiosPathncmp("abcdef", "abcxyz", 3) == 0);
    REQUIRE(sceFiosPathncmp("abcdef", "abcxyz", 4) < 0);
    REQUIRE(sceFiosPathncmp("abcxyz", "abcdef", 4) > 0);
    REQUIRE(sceFiosPathncmp("ab", "ac", 10) < 0);
    REQUIRE(sceFiosPathncmp("abc", "xyz", 0) == 0);
}

static void CheckOpWaitUntilDelegation(const std::string& file) {
    REQUIRE(sceFiosIsInitialized(nullptr));
    const SceFiosOp op = sceFiosFileGetSize(nullptr, file.c_str());
    REQUIRE(op > 0);
    REQUIRE(sceFiosOpWait(op) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpIsDone(op));
    REQUIRE(sceFiosOpWaitUntil(op, 0) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpWaitUntil(op, 1000000000000000000LL) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetError(op) == SCE_FIOS_OK);
    sceFiosOpDelete(op);
    REQUIRE(sceFiosOpWaitUntil(op, 1000000000000000000LL) == SCE_FIOS_ERROR_BAD_OP);

    sceFiosSuspend();
    const SceFiosOp pending = sceFiosFileGetSize(nullptr, file.c_str());
    REQUIRE(pending > 0);
    const auto start = std::chrono::steady_clock::now();
    for (int round = 0; round < 20; ++round) REQUIRE(sceFiosOpWaitUntil(pending, sceFiosTimeGetCurrent() + 1000000) == SCE_FIOS_ERROR_TIMEOUT);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    REQUIRE(elapsed >= std::chrono::milliseconds(20) && elapsed < std::chrono::milliseconds(200));
    sceFiosOpDelete(pending);
    sceFiosResume();
}

static void CheckOperationLifecycle(const std::string& file) {
    const SceFiosOp op = sceFiosFileGetSize(nullptr, file.c_str());
    REQUIRE(op > 0);
    REQUIRE(sceFiosIsValidHandle(op));
    REQUIRE(sceFiosOpWait(op) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpIsDone(op));
    REQUIRE(sceFiosOpGetError(op) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetActualCount(op) == 10);
    REQUIRE(sceFiosOpGetPath(op) != nullptr && file == sceFiosOpGetPath(op));
    REQUIRE(sceFiosOpGetAttr(op) != nullptr && !sceFiosOpIsCancelled(op));
    REQUIRE(sceFiosOpGetOffset(op) == 0);
    std::vector<SceFiosOp> listed(8);
    REQUIRE(sceFiosGetAllOps(listed.data(), UINT32_MAX) >= 1);
    REQUIRE(listed[0] == op);
    REQUIRE(sceFiosOpSyncWaitForIO(op) == 10);
    REQUIRE(!sceFiosIsValidHandle(op));
    REQUIRE(sceFiosOpGetError(op) == SCE_FIOS_ERROR_BAD_OP);
    REQUIRE(sceFiosOpWait(op) == SCE_FIOS_ERROR_BAD_OP);
    REQUIRE(sceFiosOpSyncWait(op) == SCE_FIOS_ERROR_BAD_OP);
    REQUIRE(sceFiosOpGetActualCount(op) == 0);
    REQUIRE(sceFiosOpGetPath(op) == nullptr);
    sceFiosOpDelete(op);

    bool exists = false;
    const SceFiosOp existsOp = sceFiosExists(nullptr, file.c_str(), &exists);
    REQUIRE(sceFiosOpSyncWait(existsOp) == SCE_FIOS_OK);
    REQUIRE(exists);
    const SceFiosOp missingOp = sceFiosExists(nullptr, "fios2_probe/none", &exists);
    REQUIRE(sceFiosOpSyncWait(missingOp) == 0);
    REQUIRE(!exists);

    const SceFiosOp directoryOp = sceFiosDirectoryExists(nullptr, "fios2_probe", &exists);
    REQUIRE(sceFiosOpWait(directoryOp) == SCE_FIOS_OK);
    REQUIRE(exists && sceFiosOpGetActualCount(directoryOp) == 1);
    REQUIRE(sceFiosOpSyncWait(directoryOp) == SCE_FIOS_OK);
    const SceFiosOp fileAsDirectoryOp = sceFiosDirectoryExists(nullptr, file.c_str(), &exists);
    REQUIRE(sceFiosOpWait(fileAsDirectoryOp) == SCE_FIOS_OK);
    REQUIRE(!exists && sceFiosOpSyncWait(fileAsDirectoryOp) == 0);
    const SceFiosOp missingDirOp = sceFiosDirectoryExists(nullptr, "fios2_probe/none", &exists);
    REQUIRE(!exists && sceFiosOpSyncWait(missingDirOp) == 0);

    const SceFiosOp failed = sceFiosFileGetSize(nullptr, "fios2_probe/none");
    REQUIRE(sceFiosOpWait(failed) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(sceFiosOpGetError(failed) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(sceFiosOpSyncWait(failed) == SCE_FIOS_ERROR_BAD_PATH);
}

static void CheckOpBuffer(const std::string& file) {
    char initialBuffer[16]{};
    char updatedBuffer[16]{};
    REQUIRE(sceFiosOpSetBuffer(0, updatedBuffer) == SCE_FIOS_ERROR_BAD_OP);
    REQUIRE(sceFiosOpSetBuffer(-1, updatedBuffer) == SCE_FIOS_ERROR_BAD_OP);
    REQUIRE(sceFiosOpSetBuffer(0, nullptr) == SCE_FIOS_ERROR_BAD_OP);

    sceFiosSuspend();
    const SceFiosOp queued = sceFiosFileRead(nullptr, file.c_str(), initialBuffer, 4, 0);
    REQUIRE(queued > 0);
    REQUIRE(sceFiosOpGetBuffer(queued) == initialBuffer);
    REQUIRE(sceFiosOpSetBuffer(queued, updatedBuffer) == SCE_FIOS_ERROR_BUSY);
    REQUIRE(sceFiosOpSetBuffer(queued, nullptr) == SCE_FIOS_ERROR_BUSY);
    REQUIRE(sceFiosOpGetBuffer(queued) == initialBuffer);
    sceFiosResume();

    REQUIRE(sceFiosOpWait(queued) == SCE_FIOS_OK);
    REQUIRE(std::memcmp(initialBuffer, "0123", 4) == 0);
    REQUIRE(sceFiosOpSetBuffer(queued, updatedBuffer) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetBuffer(queued) == updatedBuffer);
    REQUIRE(sceFiosOpSetBuffer(queued, nullptr) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetBuffer(queued) == nullptr);
    sceFiosOpDelete(queued);
    REQUIRE(sceFiosOpSetBuffer(queued, updatedBuffer) == SCE_FIOS_ERROR_BAD_OP);
    REQUIRE(sceFiosOpGetBuffer(queued) == nullptr);

    const SceFiosOp sizeOp = sceFiosFileGetSize(nullptr, file.c_str());
    REQUIRE(sizeOp > 0);
    REQUIRE(sceFiosOpWait(sizeOp) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetBuffer(sizeOp) == nullptr);
    REQUIRE(sceFiosOpSetBuffer(sizeOp, updatedBuffer) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetBuffer(sizeOp) == updatedBuffer);
    sceFiosOpDelete(sizeOp);
}

static void CheckCallbacks(const std::string& file) {
    g_completed = 0;
    g_deleted = 0;
    const SceFiosOpAttr attr = CountingAttr();
    const SceFiosOp op = sceFiosFileExists(&attr, file.c_str(), nullptr);
    REQUIRE(sceFiosOpWait(op) == SCE_FIOS_OK);
    REQUIRE(g_completed == 1 && g_lastOp == op && g_lastError == SCE_FIOS_OK);
    REQUIRE(g_deleted == 0);
    sceFiosOpDelete(op);
    REQUIRE(g_deleted == 1);
    REQUIRE(sceFiosFileExistsSync(&attr, file.c_str()));
    REQUIRE(g_completed == 2 && g_deleted == 2);

    const SceFiosOp failed = sceFiosFileGetSize(&attr, "fios2_probe/none");
    REQUIRE(sceFiosOpWait(failed) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(g_completed == 3 && g_lastError == SCE_FIOS_ERROR_BAD_PATH);
    sceFiosOpDelete(failed);

    SceFiosOpAttr stored{};
    REQUIRE(!sceFiosGetGlobalDefaultOpAttr(&stored));
    SceFiosOpAttr global = CountingAttr();
    global.userTag = 77;
    sceFiosSetGlobalDefaultOpAttr(&global);
    REQUIRE(sceFiosGetGlobalDefaultOpAttr(&stored) && stored.userTag == 77);
    SceFiosOpAttr effective{};
    sceFiosGetDefaultOpAttr(&effective);
    REQUIRE(effective.userTag == 77);
    const SceFiosOp usesGlobal = sceFiosFileExists(nullptr, file.c_str(), nullptr);
    REQUIRE(sceFiosOpWait(usesGlobal) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetAttr(usesGlobal)->userTag == 77 && g_completed == 4);
    sceFiosOpDelete(usesGlobal);

    SceFiosOpAttr thread = CountingAttr();
    thread.userTag = 88;
    sceFiosSetThreadDefaultOpAttr(&thread);
    REQUIRE(sceFiosGetThreadDefaultOpAttr(&stored) && stored.userTag == 88);
    std::thread other([&] {
        SceFiosOpAttr seen{};
        REQUIRE(!sceFiosGetThreadDefaultOpAttr(&seen));
        sceFiosGetDefaultOpAttr(&seen);
        REQUIRE(seen.userTag == 77);
    });
    other.join();
    const SceFiosOp usesThread = sceFiosFileExists(nullptr, file.c_str(), nullptr);
    REQUIRE(sceFiosOpWait(usesThread) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetAttr(usesThread)->userTag == 88);
    sceFiosOpDelete(usesThread);
    sceFiosSetThreadDefaultOpAttr(nullptr);
    REQUIRE(!sceFiosGetThreadDefaultOpAttr(&stored));
    sceFiosSetGlobalDefaultOpAttr(nullptr);
    REQUIRE(!sceFiosGetGlobalDefaultOpAttr(&stored));
}

static int APS5_VABI NestedOuterCallback(void* context, SceFiosOp op, SceFiosOpEvent event, int error) {
    (void)op;
    (void)error;
    if (event == SCE_FIOS_OPEVENT_COMPLETE) {
        auto* flag = static_cast<std::atomic<bool>*>(context);
        if (sceFiosFileExistsSync(nullptr, "fios2_probe/data.bin")) flag->store(true);
    }
    return 0;
}

struct SyncSubmissionContext {
    const char* path;
    SceFiosOpAttr attr;
    std::thread::id callerThread;
    SceFiosOp nested = 0;
    bool ranOnCaller = false;
};

static int APS5_VABI SubmitFromSyncCallback(void* context, SceFiosOp, SceFiosOpEvent event, int) {
    if (event == SCE_FIOS_OPEVENT_COMPLETE) {
        auto& submission = *static_cast<SyncSubmissionContext*>(context);
        submission.ranOnCaller = std::this_thread::get_id() == submission.callerThread;
        submission.nested = sceFiosFileGetSize(&submission.attr, submission.path);
    }
    return 0;
}

static void CheckNestedCallbacks(const std::string& file) {
    std::atomic<bool> nestedRan{false};
    SceFiosOpAttr outerAttr{};
    outerAttr.pCallbackContext = &nestedRan;
    outerAttr.pCallback = NestedOuterCallback;
    const SceFiosOp op = sceFiosFileGetSize(&outerAttr, file.c_str());
    REQUIRE(op > 0);
    REQUIRE(sceFiosOpWait(op) == SCE_FIOS_OK);
    REQUIRE(nestedRan.load());
    sceFiosOpDelete(op);

    std::mutex callerMutex;
    std::atomic<bool> ranOnCaller{false};
    std::atomic<bool> ranOnWorker{false};
    std::atomic<Pthread> workerPthread{nullptr};
    ThreadingContext threading{std::this_thread::get_id(), &callerMutex, &ranOnCaller, &ranOnWorker, &workerPthread};
    SceFiosOpAttr nestedAttr{};
    nestedAttr.pCallback = ThreadingCallback;
    nestedAttr.pCallbackContext = &threading;
    SyncSubmissionContext submission{file.c_str(), nestedAttr, std::this_thread::get_id()};
    SceFiosOpAttr syncAttr{};
    syncAttr.pCallback = SubmitFromSyncCallback;
    syncAttr.pCallbackContext = &submission;
    std::unique_lock callerLock(callerMutex);
    REQUIRE(sceFiosFileGetSizeSync(&syncAttr, file.c_str()) == 10);
    callerLock.unlock();
    REQUIRE(submission.ranOnCaller && submission.nested > 0);
    const auto deadline = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch() + std::chrono::seconds(2)).count();
    REQUIRE(sceFiosOpWaitUntil(submission.nested, deadline) == SCE_FIOS_OK);
    REQUIRE(ranOnWorker.load() && !ranOnCaller.load());
    REQUIRE(workerPthread.load() != nullptr && workerPthread.load() != scePthreadSelf());
    sceFiosOpDelete(submission.nested);
}

struct SelfDeleteContext {
    std::mutex mutex;
    std::condition_variable cv;
    std::atomic<int> completes{0};
    std::atomic<int> deletes{0};
};

static int APS5_VABI SelfDeleteCallback(void* context, SceFiosOp op, SceFiosOpEvent event, int error) {
    (void)error;
    auto* c = static_cast<SelfDeleteContext*>(context);
    if (event == SCE_FIOS_OPEVENT_COMPLETE) {
        c->completes.fetch_add(1);
        sceFiosOpDelete(op);
    } else if (event == SCE_FIOS_OPEVENT_DELETE) {
        c->deletes.fetch_add(1);
        std::lock_guard lock(c->mutex);
        c->cv.notify_all();
    }
    return 0;
}

struct ExtDeleteContext {
    std::mutex mutex;
    std::condition_variable enteredCv;
    std::condition_variable finishCv;
    bool entered = false;
    bool canFinish = false;
    std::atomic<int> completes{0};
    std::atomic<int> deletes{0};
};

static int APS5_VABI ExtDeleteCallback(void* context, SceFiosOp op, SceFiosOpEvent event, int error) {
    (void)op;
    (void)error;
    auto* c = static_cast<ExtDeleteContext*>(context);
    if (event == SCE_FIOS_OPEVENT_COMPLETE) {
        c->completes.fetch_add(1);
        {
            std::lock_guard lock(c->mutex);
            c->entered = true;
            c->enteredCv.notify_all();
        }
        {
            std::unique_lock lock(c->mutex);
            c->finishCv.wait_for(lock, std::chrono::seconds(2), [&] { return c->canFinish; });
        }
    } else if (event == SCE_FIOS_OPEVENT_DELETE) {
        c->deletes.fetch_add(1);
    }
    return 0;
}

static void CheckSelfDeleteAndExternalDelete(const std::string& file) {
    SelfDeleteContext selfCtx;
    SceFiosOpAttr selfAttr{};
    selfAttr.pCallbackContext = &selfCtx;
    selfAttr.pCallback = SelfDeleteCallback;

    const SceFiosOp selfOp = sceFiosFileGetSize(&selfAttr, file.c_str());
    REQUIRE(selfOp > 0);
    {
        std::unique_lock lock(selfCtx.mutex);
        REQUIRE(selfCtx.cv.wait_for(lock, std::chrono::seconds(2), [&] { return selfCtx.deletes.load() == 1; }));
    }
    sceFiosOpWait(selfOp);
    REQUIRE(selfCtx.completes.load() == 1);
    REQUIRE(selfCtx.deletes.load() == 1);
    REQUIRE(!sceFiosIsValidHandle(selfOp));

    ExtDeleteContext extCtx;
    SceFiosOpAttr extAttr{};
    extAttr.pCallbackContext = &extCtx;
    extAttr.pCallback = ExtDeleteCallback;

    const SceFiosOp extOp = sceFiosFileGetSize(&extAttr, file.c_str());
    REQUIRE(extOp > 0);
    {
        std::unique_lock lock(extCtx.mutex);
        REQUIRE(extCtx.enteredCv.wait_for(lock, std::chrono::seconds(2), [&] { return extCtx.entered; }));
    }
    std::thread deleteThread([extOp] {
        sceFiosOpDelete(extOp);
    });
    {
        std::lock_guard lock(extCtx.mutex);
        extCtx.canFinish = true;
        extCtx.finishCv.notify_all();
    }
    deleteThread.join();
    REQUIRE(extCtx.completes.load() == 1);
    REQUIRE(extCtx.deletes.load() == 1);
    REQUIRE(!sceFiosIsValidHandle(extOp));
}

struct OwnSyncContext {
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    int syncResult = -1;
    std::atomic<int> deleteEvents{0};
};

static int APS5_VABI OwnSyncCallback(void* context, SceFiosOp op, SceFiosOpEvent event, int error) {
    (void)error;
    auto* c = static_cast<OwnSyncContext*>(context);
    if (event == SCE_FIOS_OPEVENT_COMPLETE) {
        c->syncResult = sceFiosOpSyncWait(op);
    } else if (event == SCE_FIOS_OPEVENT_DELETE) {
        c->deleteEvents.fetch_add(1);
        std::lock_guard lock(c->mutex);
        c->done = true;
        c->cv.notify_all();
    }
    return 0;
}

static void CheckOwnSyncWait(const std::string& file) {
    OwnSyncContext ctx;
    SceFiosOpAttr attr{};
    attr.pCallbackContext = &ctx;
    attr.pCallback = OwnSyncCallback;
    const SceFiosOp op = sceFiosFileGetSize(&attr, file.c_str());
    REQUIRE(op > 0);
    {
        std::unique_lock lock(ctx.mutex);
        REQUIRE(ctx.cv.wait_for(lock, std::chrono::seconds(2), [&] { return ctx.done; }));
    }
    sceFiosOpWait(op);
    REQUIRE(ctx.syncResult == SCE_FIOS_OK);
    REQUIRE(ctx.deleteEvents.load() == 1);
    REQUIRE(!sceFiosIsValidHandle(op));
}

struct NestedAncestorContext {
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    int waitResult = -1;
    std::string filePath;
};

struct NestedBContext {
    NestedAncestorContext* parent = nullptr;
    SceFiosOp opA = 0;
};

static int APS5_VABI NestedBCallback(void* context, SceFiosOp op, SceFiosOpEvent event, int error) {
    (void)op;
    (void)error;
    if (event == SCE_FIOS_OPEVENT_COMPLETE) {
        auto* bCtx = static_cast<NestedBContext*>(context);
        bCtx->parent->waitResult = sceFiosOpWait(bCtx->opA);
    }
    return 0;
}

static int APS5_VABI NestedACallback(void* context, SceFiosOp op, SceFiosOpEvent event, int error) {
    (void)error;
    if (event == SCE_FIOS_OPEVENT_COMPLETE) {
        auto* aCtx = static_cast<NestedAncestorContext*>(context);
        NestedBContext bCtx{aCtx, op};
        SceFiosOpAttr bAttr{};
        bAttr.pCallbackContext = &bCtx;
        bAttr.pCallback = NestedBCallback;
        const SceFiosOp opB = sceFiosFileGetSizeSync(&bAttr, aCtx->filePath.c_str());
        (void)opB;
        std::lock_guard lock(aCtx->mutex);
        aCtx->done = true;
        aCtx->cv.notify_all();
    }
    return 0;
}

static void CheckNestedAncestorWait(const std::string& file) {
    NestedAncestorContext ctx;
    ctx.filePath = file;
    SceFiosOpAttr attr{};
    attr.pCallbackContext = &ctx;
    attr.pCallback = NestedACallback;
    const SceFiosOp opA = sceFiosFileGetSize(&attr, file.c_str());
    REQUIRE(opA > 0);
    {
        std::unique_lock lock(ctx.mutex);
        REQUIRE(ctx.cv.wait_for(lock, std::chrono::seconds(2), [&] { return ctx.done; }));
    }
    REQUIRE(ctx.waitResult == SCE_FIOS_OK);
    REQUIRE(sceFiosOpWait(opA) == SCE_FIOS_OK);
    sceFiosOpDelete(opA);
}

struct DeferredDeleteBarrierContext {
    std::mutex mutex;
    std::condition_variable enteredCv;
    std::condition_variable releaseCv;
    bool deleteEntered = false;
    bool canFinishDelete = false;
    std::atomic<bool> deleteCompleted{false};
};

static int APS5_VABI DeferredDeleteBarrierCallback(void* context, SceFiosOp op, SceFiosOpEvent event, int error) {
    (void)error;
    auto* c = static_cast<DeferredDeleteBarrierContext*>(context);
    if (event == SCE_FIOS_OPEVENT_COMPLETE) {
        sceFiosOpDelete(op);
    } else if (event == SCE_FIOS_OPEVENT_DELETE) {
        {
            std::lock_guard lock(c->mutex);
            c->deleteEntered = true;
            c->enteredCv.notify_all();
        }
        {
            std::unique_lock lock(c->mutex);
            c->releaseCv.wait_for(lock, std::chrono::seconds(2), [&] { return c->canFinishDelete; });
        }
        c->deleteCompleted.store(true);
    }
    return 0;
}

static void CheckDeferredDeleteExternalWaitBarrier(const std::string& file) {
    DeferredDeleteBarrierContext ctx;
    SceFiosOpAttr attr{};
    attr.pCallbackContext = &ctx;
    attr.pCallback = DeferredDeleteBarrierCallback;

    const SceFiosOp op = sceFiosFileGetSize(&attr, file.c_str());
    REQUIRE(op > 0);

    {
        std::unique_lock lock(ctx.mutex);
        REQUIRE(ctx.enteredCv.wait_for(lock, std::chrono::seconds(2), [&] { return ctx.deleteEntered; }));
    }

    std::atomic<bool> waitFinished{false};
    std::thread waitThread([op, &waitFinished] {
        sceFiosOpWait(op);
        waitFinished.store(true);
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    REQUIRE(!waitFinished.load());
    REQUIRE(!ctx.deleteCompleted.load());

    {
        std::lock_guard lock(ctx.mutex);
        ctx.canFinishDelete = true;
        ctx.releaseCv.notify_all();
    }

    waitThread.join();
    REQUIRE(waitFinished.load());
    REQUIRE(ctx.deleteCompleted.load());
}

static void CheckConcurrentTermination(const std::string& file) {
    sceFiosSuspend();
    for (int i = 0; i < 10; ++i) {
        const SceFiosOp op = sceFiosFileGetSize(nullptr, file.c_str());
        REQUIRE(op > 0);
    }
    std::thread t1([] { sceFiosTerminate(); });
    std::thread t2([] { sceFiosTerminate(); });
    std::thread t3([] { sceFiosTerminate(); });
    t1.join();
    t2.join();
    t3.join();
    REQUIRE(!sceFiosIsInitialized(nullptr));
}

struct InlineTerminateBarrierContext {
    SceFiosFH fh = 0;
    std::mutex mutex;
    std::condition_variable changed;
    bool callbackEntered = false;
    bool releaseCallback = false;
    bool callbackReleased = false;
    bool terminateStarted = false;
    bool terminateFinished = false;
    bool fhValidInCallback = false;
    SceFiosOp observedOp = 0;
};

static int APS5_VABI InlineTerminateBarrierCallback(void* context, SceFiosOp op, SceFiosOpEvent event, int error) {
    (void)error;
    auto& barrier = *static_cast<InlineTerminateBarrierContext*>(context);
    if (event == SCE_FIOS_OPEVENT_COMPLETE) {
        std::unique_lock lock(barrier.mutex);
        barrier.observedOp = op;
        barrier.callbackEntered = true;
        barrier.changed.notify_all();
        barrier.callbackReleased = barrier.changed.wait_for(lock, std::chrono::seconds(5), [&] { return barrier.releaseCallback; });
        barrier.fhValidInCallback = sceFiosIsValidHandle(barrier.fh);
    }
    return 0;
}

static void CheckInlineWorkTerminateBarrier(const std::string& file) {
    SceFiosOpenParams params{};
    params.openFlags = SCE_FIOS_O_READ;
    SceFiosFH fh = 0;
    REQUIRE(sceFiosFHOpenSync(nullptr, &fh, file.c_str(), &params) == SCE_FIOS_OK);
    REQUIRE(fh > 0);

    InlineTerminateBarrierContext barrier;
    barrier.fh = fh;
    SceFiosOpAttr attr{};
    attr.pCallbackContext = &barrier;
    attr.pCallback = InlineTerminateBarrierCallback;
    SceFiosSize readResult = 0;
    char buffer[16] = {};
    std::exception_ptr readerException;
    std::exception_ptr terminateException;
    std::thread reader([&] {
        try {
            readResult = sceFiosFHPreadSync(&attr, fh, buffer, sizeof(buffer), 0);
        } catch (...) {
            readerException = std::current_exception();
        }
    });
    bool callbackEntered = false;
    {
        std::unique_lock lock(barrier.mutex);
        callbackEntered = barrier.changed.wait_for(lock, std::chrono::seconds(5), [&] { return barrier.callbackEntered; });
    }
    std::thread terminator([&] {
        {
            const std::lock_guard lock(barrier.mutex);
            barrier.terminateStarted = true;
            barrier.changed.notify_all();
        }
        try {
            sceFiosTerminate();
        } catch (...) {
            terminateException = std::current_exception();
        }
        const std::lock_guard lock(barrier.mutex);
        barrier.terminateFinished = true;
        barrier.changed.notify_all();
    });
    bool terminateStarted = false;
    bool finishedBeforeRelease = false;
    {
        std::unique_lock lock(barrier.mutex);
        terminateStarted = barrier.changed.wait_for(lock, std::chrono::seconds(5), [&] { return barrier.terminateStarted; });
        finishedBeforeRelease = barrier.changed.wait_for(lock, std::chrono::milliseconds(50), [&] { return barrier.terminateFinished; });
        barrier.releaseCallback = true;
        barrier.changed.notify_all();
    }
    reader.join();
    terminator.join();
    REQUIRE(callbackEntered && terminateStarted && !finishedBeforeRelease);
    REQUIRE(!readerException && !terminateException);
    REQUIRE(barrier.callbackReleased && barrier.fhValidInCallback);
    REQUIRE(readResult == 10 && std::memcmp(buffer, "0123456789", 10) == 0);
    REQUIRE(barrier.terminateFinished);
    REQUIRE(!sceFiosIsValidHandle(fh));
    REQUIRE(!sceFiosIsValidHandle(barrier.observedOp));
    REQUIRE(!sceFiosIsInitialized(nullptr));
}

struct InlineSelfDeleteContext {
    std::atomic<int> completes{0};
    std::atomic<int> deletes{0};
    SceFiosOp observedOp = 0;
    bool validInCallback = false;
};

static int APS5_VABI InlineSelfDeleteCallback(void* context, SceFiosOp op, SceFiosOpEvent event, int error) {
    (void)error;
    auto* c = static_cast<InlineSelfDeleteContext*>(context);
    if (event == SCE_FIOS_OPEVENT_COMPLETE) {
        c->observedOp = op;
        c->validInCallback = sceFiosIsValidHandle(op);
        c->completes.fetch_add(1);
        sceFiosOpDelete(op);
    } else if (event == SCE_FIOS_OPEVENT_DELETE) {
        c->deletes.fetch_add(1);
    }
    return 0;
}

struct InlineSelfSyncContext {
    std::atomic<int> completes{0};
    std::atomic<int> deletes{0};
    int callbackSyncResult = -1;
    SceFiosOp observedOp = 0;
};

static int APS5_VABI InlineSelfSyncCallback(void* context, SceFiosOp op, SceFiosOpEvent event, int error) {
    (void)error;
    auto* c = static_cast<InlineSelfSyncContext*>(context);
    if (event == SCE_FIOS_OPEVENT_COMPLETE) {
        c->observedOp = op;
        c->completes.fetch_add(1);
        c->callbackSyncResult = sceFiosOpSyncWait(op);
    } else if (event == SCE_FIOS_OPEVENT_DELETE) {
        c->deletes.fetch_add(1);
    }
    return 0;
}

static void CheckInlineSelfDeleteAndSyncWait(const std::string& file) {
    InlineSelfDeleteContext selfCtx;
    SceFiosOpAttr selfAttr{};
    selfAttr.pCallbackContext = &selfCtx;
    selfAttr.pCallback = InlineSelfDeleteCallback;
    const SceFiosSize size = sceFiosFileGetSizeSync(&selfAttr, file.c_str());
    REQUIRE(size == 10);
    REQUIRE(selfCtx.completes.load() == 1);
    REQUIRE(selfCtx.deletes.load() == 1);
    REQUIRE(selfCtx.validInCallback);
    REQUIRE(selfCtx.observedOp > 0);
    REQUIRE(!sceFiosIsValidHandle(selfCtx.observedOp));

    InlineSelfSyncContext syncCtx;
    SceFiosOpAttr syncAttr{};
    syncAttr.pCallbackContext = &syncCtx;
    syncAttr.pCallback = InlineSelfSyncCallback;
    const SceFiosSize syncSize = sceFiosFileGetSizeSync(&syncAttr, file.c_str());
    REQUIRE(syncSize == 10);
    REQUIRE(syncCtx.completes.load() == 1);
    REQUIRE(syncCtx.deletes.load() == 1);
    REQUIRE(syncCtx.callbackSyncResult == SCE_FIOS_OK);
    REQUIRE(syncCtx.observedOp > 0);
    REQUIRE(!sceFiosIsValidHandle(syncCtx.observedOp));
}

struct CancelBatchContext {
    const char* path = nullptr;
    std::mutex mutex;
    std::condition_variable changed;
    SceFiosOp later = 0;
    bool laterFinished = false;
    bool workerProgress = false;
    std::int32_t firstError = SCE_FIOS_ERROR_UNKNOWN;
    char laterByte = 'x';
};

static int APS5_VABI SignalWorkerProgress(void* context, SceFiosOp, SceFiosOpEvent event, int error) {
    auto& batch = *static_cast<CancelBatchContext*>(context);
    if (event == SCE_FIOS_OPEVENT_COMPLETE) {
        const std::lock_guard lock(batch.mutex);
        batch.laterFinished = error == SCE_FIOS_OK;
        batch.changed.notify_one();
    }
    return 0;
}

static int APS5_VABI ResumeDuringCancel(void* context, SceFiosOp, SceFiosOpEvent event, int error) {
    auto& batch = *static_cast<CancelBatchContext*>(context);
    if (event != SCE_FIOS_OPEVENT_COMPLETE) return 0;
    batch.firstError = error;
    sceFiosResume();
    SceFiosOpAttr attr{};
    attr.pCallback = SignalWorkerProgress;
    attr.pCallbackContext = &batch;
    batch.later = sceFiosFileRead(&attr, batch.path, &batch.laterByte, 1, 2);
    std::unique_lock lock(batch.mutex);
    batch.workerProgress = batch.changed.wait_for(lock, std::chrono::seconds(5), [&] { return batch.laterFinished; });
    return 0;
}

static void CheckCancelBatchDuringResume(const std::string& file) {
    CancelBatchContext batch;
    batch.path = file.c_str();
    SceFiosOpAttr attr{};
    attr.pCallback = ResumeDuringCancel;
    attr.pCallbackContext = &batch;
    char firstByte = 'x';
    char secondByte = 'x';
    sceFiosSuspend();
    const SceFiosOp first = sceFiosFileRead(&attr, file.c_str(), &firstByte, 1, 0);
    const SceFiosOp second = sceFiosFileRead(nullptr, file.c_str(), &secondByte, 1, 1);
    REQUIRE(first > 0 && second > 0);
    sceFiosCancelAllOps();
    REQUIRE(batch.workerProgress && batch.later > 0);
    REQUIRE(sceFiosOpWait(batch.later) == SCE_FIOS_OK && batch.laterByte == '2');
    const int firstError = sceFiosOpWait(first);
    const int secondError = sceFiosOpWait(second);
    std::fprintf(stderr, "FIOS2_CANCEL_BATCH first=0x%08x second=0x%08x second_byte=%c later_byte=%c\n",
                 static_cast<unsigned>(firstError), static_cast<unsigned>(secondError), secondByte, batch.laterByte);
    REQUIRE(batch.firstError == SCE_FIOS_ERROR_CANCELLED && firstError == SCE_FIOS_ERROR_CANCELLED && firstByte == 'x');
    REQUIRE(secondError == SCE_FIOS_ERROR_CANCELLED && secondByte == 'x');
    sceFiosOpDelete(first);
    sceFiosOpDelete(second);
    sceFiosOpDelete(batch.later);
    REQUIRE(!sceFiosIsSuspended() && sceFiosIsIdle());
}

enum class CancelBatchAction { Delete, Cancel, SyncWait, SyncWaitForIO };

struct CancelBatchThreadContext {
    std::mutex mutex;
    std::condition_variable changed;
    std::thread caller;
    std::thread::id batchThread = std::this_thread::get_id();
    SceFiosOp target = 0;
    CancelBatchAction action = CancelBatchAction::Delete;
    std::int64_t syncResult = SCE_FIOS_ERROR_UNKNOWN;
    bool callerReturned = false;
    bool progressedInCallback = false;
    bool releaseCompletion = false;
    unsigned completeCalls = 0;
    unsigned deleteCalls = 0;
    std::int32_t completionError = SCE_FIOS_ERROR_UNKNOWN;
};

static int APS5_VABI TrackBatchTarget(void* context, SceFiosOp, SceFiosOpEvent event, int error) {
    auto& batch = *static_cast<CancelBatchThreadContext*>(context);
    std::unique_lock lock(batch.mutex);
    if (event == SCE_FIOS_OPEVENT_COMPLETE) {
        ++batch.completeCalls;
        batch.completionError = error;
        batch.changed.notify_all();
        if (batch.action == CancelBatchAction::Cancel && std::this_thread::get_id() != batch.batchThread) {
            batch.changed.wait_for(lock, std::chrono::seconds(5), [&] { return batch.releaseCompletion; });
        }
    } else if (event == SCE_FIOS_OPEVENT_DELETE) {
        ++batch.deleteCalls;
    }
    return 0;
}

static int APS5_VABI ActOnBatchTarget(void* context, SceFiosOp, SceFiosOpEvent event, int) {
    if (event != SCE_FIOS_OPEVENT_COMPLETE) return 0;
    auto& batch = *static_cast<CancelBatchThreadContext*>(context);
    batch.caller = std::thread([&batch] {
        switch (batch.action) {
        case CancelBatchAction::Delete:
            sceFiosOpDelete(batch.target);
            break;
        case CancelBatchAction::Cancel:
            sceFiosOpCancel(batch.target);
            break;
        case CancelBatchAction::SyncWait:
            batch.syncResult = sceFiosOpSyncWait(batch.target);
            break;
        case CancelBatchAction::SyncWaitForIO:
            batch.syncResult = sceFiosOpSyncWaitForIO(batch.target);
            break;
        }
        const std::lock_guard lock(batch.mutex);
        batch.callerReturned = true;
        batch.changed.notify_all();
    });
    std::unique_lock lock(batch.mutex);
    const bool holdCompletion = batch.action == CancelBatchAction::Cancel;
    batch.changed.wait_for(lock, std::chrono::seconds(5), [&] {
        return batch.callerReturned || (holdCompletion && batch.completeCalls != 0);
    });
    batch.progressedInCallback = holdCompletion ? batch.completeCalls != 0 : batch.callerReturned;
    return 0;
}

static bool CheckCancelBatchFromAnotherThread(const std::string& file, CancelBatchAction action, const char* actionName) {
    CancelBatchThreadContext batch;
    batch.action = action;
    SceFiosOpAttr firstAttr{};
    firstAttr.pCallback = ActOnBatchTarget;
    firstAttr.pCallbackContext = &batch;
    SceFiosOpAttr targetAttr{};
    targetAttr.pCallback = TrackBatchTarget;
    targetAttr.pCallbackContext = &batch;
    char firstByte = 'x';
    char targetByte = 'x';
    sceFiosSuspend();
    const SceFiosOp first = sceFiosFileRead(&firstAttr, file.c_str(), &firstByte, 1, 0);
    batch.target = sceFiosFileRead(&targetAttr, file.c_str(), &targetByte, 1, 1);
    REQUIRE(first > 0 && batch.target > 0);

    sceFiosCancelAllOps();
    {
        const std::lock_guard lock(batch.mutex);
        batch.releaseCompletion = true;
        batch.changed.notify_all();
    }
    batch.caller.join();
    if (action == CancelBatchAction::Cancel) {
        REQUIRE(sceFiosOpWait(batch.target) == SCE_FIOS_ERROR_CANCELLED);
        sceFiosOpDelete(batch.target);
    }
    REQUIRE(!sceFiosIsValidHandle(batch.target));
    REQUIRE(sceFiosOpWait(first) == SCE_FIOS_ERROR_CANCELLED);
    sceFiosOpDelete(first);
    sceFiosResume();

    std::fprintf(stderr, "FIOS2_CANCEL_BATCH_THREAD action=%s progressed=%s completions=%u deletions=%u\n",
                 actionName, batch.progressedInCallback ? "yes" : "no", batch.completeCalls, batch.deleteCalls);
    if (action == CancelBatchAction::SyncWait || action == CancelBatchAction::SyncWaitForIO) {
        REQUIRE(batch.syncResult == SCE_FIOS_ERROR_CANCELLED);
    }
    return batch.progressedInCallback && batch.completeCalls == 1 && batch.deleteCalls == 1 &&
           batch.completionError == SCE_FIOS_ERROR_CANCELLED && firstByte == 'x' && targetByte == 'x' &&
           !sceFiosIsSuspended() && sceFiosIsIdle();
}

static void CheckSuspension(const std::string& file) {
    REQUIRE(!sceFiosIsSuspended() && sceFiosGetSuspendCount() == 0 && sceFiosIsIdle());
    g_completed = 0;
    const SceFiosOpAttr attr = CountingAttr();
    sceFiosSuspend();
    sceFiosSuspend();
    REQUIRE(sceFiosIsSuspended() && sceFiosGetSuspendCount() == 2);
    const SceFiosOp first = sceFiosFileGetSize(&attr, file.c_str());
    const SceFiosOp second = sceFiosFileGetSize(&attr, file.c_str());
    REQUIRE(!sceFiosOpIsDone(first) && !sceFiosOpIsDone(second) && !sceFiosIsIdle());
    sceFiosOpRescheduleWithPriority(first, nullptr, 127);
    sceFiosOpRescheduleWithPriority(second, nullptr, -127);
    REQUIRE(sceFiosOpGetAttr(first)->priority == 127);
    REQUIRE(sceFiosOpGetAttr(second)->priority == -127);
    sceFiosOpReschedule(first, nullptr);
    REQUIRE(sceFiosOpGetAttr(first)->priority == 127);
    sceFiosOpReschedule(INT32_MAX, nullptr);
    REQUIRE(!sceFiosOpIsDone(first) && !sceFiosOpIsDone(second));
    REQUIRE(sceFiosOpGetError(first) == 1 && g_completed == 0);
    sceFiosResume();
    REQUIRE(!sceFiosOpIsDone(first) && sceFiosGetSuspendCount() == 1);
    std::thread resumer([] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        sceFiosResume();
    });
    REQUIRE(sceFiosOpWait(first) == SCE_FIOS_OK);
    resumer.join();
    REQUIRE(sceFiosOpWait(second) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpIsDone(second) && sceFiosIsIdle() && g_completed == 2);
    sceFiosOpRescheduleWithPriority(first, nullptr, 5);
    REQUIRE(sceFiosOpGetAttr(first)->priority == 127);
    REQUIRE(sceFiosOpGetActualCount(first) == 10 && sceFiosOpGetActualCount(second) == 10);
    sceFiosOpDelete(first);
    sceFiosOpDelete(second);
    sceFiosResume();
    REQUIRE(sceFiosGetSuspendCount() == 0);

    sceFiosSuspend();
    const SceFiosOp cancelled = sceFiosFileGetSize(&attr, file.c_str());
    const SceFiosOp alsoCancelled = sceFiosFileGetSize(&attr, file.c_str());
    sceFiosOpCancel(cancelled);
    REQUIRE(sceFiosOpIsDone(cancelled) && sceFiosOpIsCancelled(cancelled));
    REQUIRE(sceFiosOpGetError(cancelled) == SCE_FIOS_ERROR_CANCELLED);
    REQUIRE(g_lastError == SCE_FIOS_ERROR_CANCELLED);
    sceFiosCancelAllOps();
    REQUIRE(sceFiosOpGetError(alsoCancelled) == SCE_FIOS_ERROR_CANCELLED && sceFiosIsIdle());
    sceFiosResume();
    REQUIRE(sceFiosOpSyncWaitForIO(cancelled) == SCE_FIOS_ERROR_CANCELLED);
    sceFiosOpDelete(alsoCancelled);

    sceFiosSuspend();
    const SceFiosOp abandoned = sceFiosFileGetSize(nullptr, file.c_str());
    sceFiosOpDelete(abandoned);
    REQUIRE(!sceFiosIsValidHandle(abandoned));
    sceFiosResume();
    sceFiosResume();
    REQUIRE(sceFiosGetSuspendCount() == 0);

    std::atomic<bool> returned{false};
    std::thread watchdog([&] {
        for (int waited = 0; waited < 200 && !returned.load(); ++waited) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (!returned.load()) {
            std::fputs("guest_fios2: sceFiosFileGetSizeSync did not return while suspended\n", stderr);
            std::_Exit(1);
        }
    });
    sceFiosSuspend();
    const SceFiosSize syncSize = sceFiosFileGetSizeSync(&attr, file.c_str());
    sceFiosResume();
    returned.store(true);
    watchdog.join();
    REQUIRE(syncSize == 10 && sceFiosGetSuspendCount() == 0 && sceFiosIsIdle());
}

static void CheckMutations(const std::string& directory) {
    const std::string sub = directory + "/sub";
    const std::string target = sub + "/a.bin";
    REQUIRE(sceFiosDirectoryCreateSync(nullptr, sub.c_str()) == SCE_FIOS_OK);
    REQUIRE(sceFiosDirectoryCreateSync(nullptr, sub.c_str()) == SCE_FIOS_ERROR_ALREADY_EXISTS);
    REQUIRE(sceFiosDirectoryCreateSync(nullptr, (directory + "/none/deeper").c_str()) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(sceFiosDirectoryCreateSync(nullptr, nullptr) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosDirectoryExistsSync(nullptr, sub.c_str()));

    REQUIRE(sceFiosFileWriteSync(nullptr, target.c_str(), "hello world", 11, 0) == 11);
    char buffer[32] = {};
    REQUIRE(sceFiosFileReadSync(nullptr, target.c_str(), buffer, 11, 0) == 11 && std::memcmp(buffer, "hello world", 11) == 0);
    std::memset(buffer, 0, sizeof(buffer));
    REQUIRE(sceFiosFileReadSync(nullptr, target.c_str(), buffer, 5, 6) == 5 && std::memcmp(buffer, "world", 5) == 0);
    REQUIRE(sceFiosFileReadSync(nullptr, target.c_str(), buffer, 100, 6) == 5);
    REQUIRE(sceFiosFileReadSync(nullptr, target.c_str(), buffer, 4, 500) == 0);
    REQUIRE(sceFiosFileReadSync(nullptr, target.c_str(), buffer, 0, 0) == 0);
    REQUIRE(sceFiosFileReadSync(nullptr, (sub + "/none").c_str(), buffer, 4, 0) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(sceFiosFileReadSync(nullptr, target.c_str(), buffer, -1, 0) == SCE_FIOS_ERROR_BAD_SIZE);
    REQUIRE(sceFiosFileReadSync(nullptr, target.c_str(), buffer, 4, -1) == SCE_FIOS_ERROR_BAD_OFFSET);
    REQUIRE(sceFiosFileReadSync(nullptr, target.c_str(), nullptr, 4, 0) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosFileReadSync(nullptr, sub.c_str(), buffer, 4, 0) < 0);
    REQUIRE(sceFiosFileWriteSync(nullptr, target.c_str(), "xyzzy", 5, 20) == 5);
    REQUIRE(sceFiosFileGetSizeSync(nullptr, target.c_str()) == 25);
    REQUIRE(sceFiosFileWriteSync(nullptr, target.c_str(), nullptr, 5, 0) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosFileWriteSync(nullptr, (sub + "/none/x").c_str(), "a", 1, 0) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(sceFiosFileWriteSync(nullptr, (sub + "/created.bin").c_str(), "a", 1, 0) == 1);
    REQUIRE(sceFiosFileDeleteSync(nullptr, (sub + "/created.bin").c_str()) == SCE_FIOS_OK);

    std::memset(buffer, 0, sizeof(buffer));
    const SceFiosOp read = sceFiosFileRead(nullptr, target.c_str(), buffer, 5, 6);
    REQUIRE(sceFiosOpGetRequestCount(read) == 5 && sceFiosOpGetOffset(read) == 6 && sceFiosOpGetBuffer(read) == buffer);
    REQUIRE(sceFiosOpSyncWaitForIO(read) == 5 && std::memcmp(buffer, "world", 5) == 0);

    REQUIRE(sceFiosFileTruncateSync(nullptr, target.c_str(), 4) == SCE_FIOS_OK);
    REQUIRE(sceFiosFileGetSizeSync(nullptr, target.c_str()) == 4);
    REQUIRE(sceFiosFileTruncateSync(nullptr, target.c_str(), -1) == SCE_FIOS_ERROR_BAD_SIZE);
    REQUIRE(sceFiosFileTruncateSync(nullptr, (sub + "/none").c_str(), 4) == SCE_FIOS_ERROR_BAD_PATH);

    const std::string renamed = sub + "/b.bin";
    REQUIRE(sceFiosRenameSync(nullptr, target.c_str(), renamed.c_str()) == SCE_FIOS_OK);
    REQUIRE(!sceFiosExistsSync(nullptr, target.c_str()) && sceFiosFileExistsSync(nullptr, renamed.c_str()));
    REQUIRE(sceFiosRenameSync(nullptr, target.c_str(), renamed.c_str()) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(sceFiosRenameSync(nullptr, renamed.c_str(), nullptr) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosRenameSync(nullptr, nullptr, renamed.c_str()) == SCE_FIOS_ERROR_BAD_PTR);

    REQUIRE(sceFiosFileDeleteSync(nullptr, sub.c_str()) == SCE_FIOS_ERROR_NOT_A_FILE);
    REQUIRE(sceFiosDirectoryDeleteSync(nullptr, renamed.c_str()) == SCE_FIOS_ERROR_NOT_A_DIRECTORY);
    REQUIRE(sceFiosDirectoryDeleteSync(nullptr, sub.c_str()) == SCE_FIOS_ERROR_ACCESS);
    REQUIRE(sceFiosFileDeleteSync(nullptr, renamed.c_str()) == SCE_FIOS_OK);
    REQUIRE(sceFiosFileDeleteSync(nullptr, renamed.c_str()) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(sceFiosDirectoryDeleteSync(nullptr, sub.c_str()) == SCE_FIOS_OK);
    REQUIRE(sceFiosDirectoryCreateSync(nullptr, sub.c_str()) == SCE_FIOS_OK);
    REQUIRE(sceFiosDeleteSync(nullptr, sub.c_str()) == SCE_FIOS_OK);
    REQUIRE(sceFiosFileWriteSync(nullptr, renamed.c_str(), "a", 1, 0) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(sceFiosFileWriteSync(nullptr, (directory + "/c.bin").c_str(), "a", 1, 0) == 1);
    REQUIRE(sceFiosDeleteSync(nullptr, (directory + "/c.bin").c_str()) == SCE_FIOS_OK);
    REQUIRE(sceFiosDeleteSync(nullptr, (directory + "/c.bin").c_str()) == SCE_FIOS_ERROR_BAD_PATH);

    g_completed = 0;
    const SceFiosOpAttr attr = CountingAttr();
    const SceFiosOp created = sceFiosDirectoryCreate(&attr, sub.c_str());
    REQUIRE(sceFiosOpWait(created) == SCE_FIOS_OK);
    REQUIRE(g_completed == 1 && sceFiosOpGetError(created) == SCE_FIOS_OK);
    sceFiosOpDelete(created);
    const SceFiosOp removed = sceFiosDelete(&attr, sub.c_str());
    REQUIRE(sceFiosOpSyncWait(removed) == SCE_FIOS_OK);
    REQUIRE(g_completed == 2);
}

static void CheckPathMutations(const std::string& directory) {
    const auto holds = [](const std::string& path, const char* expected, std::size_t size) {
        char bytes[16]{};
        const auto count = static_cast<SceFiosSize>(size);
        return sceFiosFileGetSizeSync(nullptr, path.c_str()) == count && sceFiosFileReadSync(nullptr, path.c_str(), bytes, count, 0) == count && std::memcmp(bytes, expected, size) == 0;
    };

    const std::string longWrite(1025, 'x');
    REQUIRE(sceFiosFileWriteSync(nullptr, longWrite.c_str(), "data", 4, 0) == SCE_FIOS_ERROR_PATH_TOO_LONG);

    const std::string dirTarget = directory + "/pm_dir_target";
    REQUIRE(sceFiosDirectoryCreateSync(nullptr, dirTarget.c_str()) == SCE_FIOS_OK);
    REQUIRE(sceFiosFileWriteSync(nullptr, dirTarget.c_str(), "data", 4, 0) == SCE_FIOS_ERROR_NOT_A_FILE);
    REQUIRE(sceFiosDirectoryExistsSync(nullptr, dirTarget.c_str()));
    REQUIRE(sceFiosDirectoryDeleteSync(nullptr, dirTarget.c_str()) == SCE_FIOS_OK);

    const std::string sparse = directory + "/pm_sparse.bin";
    REQUIRE(sceFiosFileWriteSync(nullptr, sparse.c_str(), "tail", 4, 8) == 4);
    REQUIRE(holds(sparse, "\0\0\0\0\0\0\0\0tail", 12));
    REQUIRE(sceFiosDeleteSync(nullptr, sparse.c_str()) == SCE_FIOS_OK);

    const std::string zeroFile = directory + "/pm_zero.bin";
    REQUIRE(!sceFiosExistsSync(nullptr, zeroFile.c_str()));
    REQUIRE(sceFiosFileWriteSync(nullptr, zeroFile.c_str(), "", 0, 0) == 0);
    REQUIRE(sceFiosFileGetSizeSync(nullptr, zeroFile.c_str()) == 0);
    REQUIRE(sceFiosDeleteSync(nullptr, zeroFile.c_str()) == SCE_FIOS_OK);

    const std::string growFile = directory + "/pm_truncate.bin";
    REQUIRE(sceFiosFileWriteSync(nullptr, growFile.c_str(), "hello", 5, 0) == 5);
    REQUIRE(sceFiosFileTruncateSync(nullptr, growFile.c_str(), 10) == SCE_FIOS_OK);
    REQUIRE(holds(growFile, "hello\0\0\0\0\0", 10));
    REQUIRE(sceFiosDeleteSync(nullptr, growFile.c_str()) == SCE_FIOS_OK);

    const std::string overwriteSrc = directory + "/pm_overwrite_src.bin";
    const std::string overwriteDst = directory + "/pm_overwrite_dst.bin";
    REQUIRE(sceFiosFileWriteSync(nullptr, overwriteSrc.c_str(), "new source", 10, 0) == 10);
    REQUIRE(sceFiosFileWriteSync(nullptr, overwriteDst.c_str(), "old dest", 8, 0) == 8);
    REQUIRE(sceFiosRenameSync(nullptr, overwriteSrc.c_str(), overwriteDst.c_str()) == SCE_FIOS_OK);
    REQUIRE(!sceFiosExistsSync(nullptr, overwriteSrc.c_str()));
    REQUIRE(holds(overwriteDst, "new source", 10));
    REQUIRE(sceFiosDeleteSync(nullptr, overwriteDst.c_str()) == SCE_FIOS_OK);

    const std::string renameSrc = directory + "/pm_long_rename.bin";
    const std::string longRename(1025, 'y');
    REQUIRE(sceFiosFileWriteSync(nullptr, renameSrc.c_str(), "keep", 4, 0) == 4);
    REQUIRE(sceFiosRenameSync(nullptr, renameSrc.c_str(), longRename.c_str()) == SCE_FIOS_ERROR_PATH_TOO_LONG);
    REQUIRE(holds(renameSrc, "keep", 4));
    REQUIRE(sceFiosDeleteSync(nullptr, renameSrc.c_str()) == SCE_FIOS_OK);

    const std::string asyncFile = directory + "/pm_async.bin";
    const char* data = "async write test";
    const SceFiosSize length = 16;
    const SceFiosOp op = sceFiosFileWrite(nullptr, asyncFile.c_str(), data, length, 0);
    REQUIRE(op > 0);
    REQUIRE(sceFiosOpWait(op) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetError(op) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetActualCount(op) == length);
    sceFiosOpDelete(op);
    REQUIRE(holds(asyncFile, "async write test", 16));
    REQUIRE(sceFiosDeleteSync(nullptr, asyncFile.c_str()) == SCE_FIOS_OK);
}

static void CheckAsyncPathMutations(const std::string& directory){
    const std::string sub = directory + "/async_sub";
    const std::string target = sub + "/a.bin";
    const std::string renamed = sub + "/b.bin";
    REQUIRE(sceFiosDirectoryCreateSync(nullptr, sub.c_str()) == SCE_FIOS_OK);
    REQUIRE(sceFiosFileWriteSync(nullptr, target.c_str(), "async test", 10, 0) == 10);

    REQUIRE(sceFiosOpSyncWait(sceFiosFileTruncate(nullptr, target.c_str(), 4)) == SCE_FIOS_OK);
    REQUIRE(sceFiosFileGetSizeSync(nullptr, target.c_str()) == 4);
    REQUIRE(sceFiosOpSyncWait(sceFiosFileTruncate(nullptr, target.c_str(), -1)) == SCE_FIOS_ERROR_BAD_SIZE);
    REQUIRE(sceFiosOpSyncWait(sceFiosFileTruncate(nullptr, (sub + "/none").c_str(), 4)) == SCE_FIOS_ERROR_BAD_PATH);

    REQUIRE(sceFiosOpSyncWait(sceFiosRename(nullptr, target.c_str(), renamed.c_str())) == SCE_FIOS_OK);
    REQUIRE(!sceFiosExistsSync(nullptr, target.c_str()) && sceFiosFileExistsSync(nullptr, renamed.c_str()));
    REQUIRE(sceFiosOpSyncWait(sceFiosRename(nullptr, target.c_str(), renamed.c_str())) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(sceFiosOpSyncWait(sceFiosRename(nullptr, renamed.c_str(), nullptr)) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosOpSyncWait(sceFiosRename(nullptr, nullptr, renamed.c_str())) == SCE_FIOS_ERROR_BAD_PTR);
    
    REQUIRE(sceFiosOpSyncWait(sceFiosFileDelete(nullptr, sub.c_str())) == SCE_FIOS_ERROR_NOT_A_FILE);
    REQUIRE(sceFiosOpSyncWait(sceFiosDirectoryDelete(nullptr, renamed.c_str())) == SCE_FIOS_ERROR_NOT_A_DIRECTORY);
    REQUIRE(sceFiosOpSyncWait(sceFiosDirectoryDelete(nullptr, sub.c_str())) == SCE_FIOS_ERROR_ACCESS);
    REQUIRE(sceFiosOpSyncWait(sceFiosFileDelete(nullptr, renamed.c_str())) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpSyncWait(sceFiosFileDelete(nullptr, renamed.c_str())) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(sceFiosOpSyncWait(sceFiosDirectoryDelete(nullptr, sub.c_str())) == SCE_FIOS_OK);
    REQUIRE(!sceFiosExistsSync(nullptr, sub.c_str()));

    g_completed = 0;
    const SceFiosOpAttr attr = CountingAttr();
    REQUIRE(sceFiosOpSyncWait(sceFiosFileDelete(&attr, renamed.c_str())) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(g_completed == 1 && g_lastError == SCE_FIOS_ERROR_BAD_PATH);

    const std::string callbackFile = directory + "/async_callback.bin";
    REQUIRE(sceFiosFileWriteSync(nullptr, callbackFile.c_str(), "a", 1, 0) == 1);
    REQUIRE(sceFiosOpSyncWait(sceFiosFileDelete(&attr, callbackFile.c_str())) == SCE_FIOS_OK);
    REQUIRE(g_completed == 2 && g_lastError == SCE_FIOS_OK);
    REQUIRE(!sceFiosExistsSync(nullptr, callbackFile.c_str()));
}

static void CheckAsyncPathBufferReuse(const std::string& directory) {
    const std::string sub = directory + "/async_reuse";
    const std::string source = sub + "/a.bin";
    const std::string destination = sub + "/b.bin";
    REQUIRE(sceFiosDirectoryCreateSync(nullptr, sub.c_str()) == SCE_FIOS_OK);
    REQUIRE(sceFiosFileWriteSync(nullptr, source.c_str(), "async test", 10, 0) == 10);

    char first[SCE_FIOS_PATH_MAX];
    char second[SCE_FIOS_PATH_MAX];
    const auto fill = [](char (&buffer)[SCE_FIOS_PATH_MAX], const std::string& path) {
        REQUIRE(path.size() < sizeof(buffer));
        std::memcpy(buffer, path.c_str(), path.size() + 1);
    };
    const auto waitAfterOverwrite = [&](SceFiosOp op) {
        REQUIRE(op > 0);
        std::memset(first, 'x', sizeof(first) - 1);
        std::memset(second, 'x', sizeof(second) - 1);
        first[sizeof(first) - 1] = '\0';
        second[sizeof(second) - 1] = '\0';
        REQUIRE(!sceFiosOpIsDone(op));
        sceFiosResume();
        return sceFiosOpSyncWait(op);
    };

    fill(first, source);
    sceFiosSuspend();
    REQUIRE(waitAfterOverwrite(sceFiosFileTruncate(nullptr, first, 4)) == SCE_FIOS_OK);
    REQUIRE(sceFiosFileGetSizeSync(nullptr, source.c_str()) == 4);

    fill(first, source);
    fill(second, destination);
    sceFiosSuspend();
    REQUIRE(waitAfterOverwrite(sceFiosRename(nullptr, first, second)) == SCE_FIOS_OK);
    REQUIRE(!sceFiosExistsSync(nullptr, source.c_str()) && sceFiosFileExistsSync(nullptr, destination.c_str()));

    fill(first, destination);
    sceFiosSuspend();
    REQUIRE(waitAfterOverwrite(sceFiosFileDelete(nullptr, first)) == SCE_FIOS_OK);
    REQUIRE(!sceFiosExistsSync(nullptr, destination.c_str()));

    fill(first, sub);
    sceFiosSuspend();
    REQUIRE(waitAfterOverwrite(sceFiosDirectoryDelete(nullptr, first)) == SCE_FIOS_OK);
    REQUIRE(!sceFiosExistsSync(nullptr, sub.c_str()));
}

static void CheckDirectoryCreateWithModeAnswers(const std::string& directory) {
    REQUIRE(sceFiosIsInitialized(nullptr));
    const std::string withMode = directory + "/mode777";
    const SceFiosOp created = sceFiosDirectoryCreateWithMode(nullptr, withMode.c_str(), 0x1ff);
    REQUIRE(created > 0);
    REQUIRE(sceFiosOpWait(created) == SCE_FIOS_OK);
    sceFiosOpDelete(created);
    REQUIRE(sceFiosDirectoryExistsSync(nullptr, withMode.c_str()));

    const SceFiosOp duplicate = sceFiosDirectoryCreateWithMode(nullptr, withMode.c_str(), 0x1b6);
    REQUIRE(sceFiosOpWait(duplicate) == SCE_FIOS_ERROR_ALREADY_EXISTS);
    sceFiosOpDelete(duplicate);
    REQUIRE(sceFiosDirectoryCreateWithModeSync(nullptr, withMode.c_str(), 0x1b6) == SCE_FIOS_ERROR_ALREADY_EXISTS);

    const std::string syncForm = directory + "/mode666";
    REQUIRE(sceFiosDirectoryCreateWithModeSync(nullptr, syncForm.c_str(), 0x1b6) == SCE_FIOS_OK);
    REQUIRE(sceFiosDirectoryExistsSync(nullptr, syncForm.c_str()));

    REQUIRE(sceFiosDirectoryDeleteSync(nullptr, withMode.c_str()) == SCE_FIOS_OK);
    REQUIRE(sceFiosDirectoryDeleteSync(nullptr, syncForm.c_str()) == SCE_FIOS_OK);
}

static void CheckFileHandles(const std::string& directory) {
    const std::string path = directory + "/handle.bin";
    SceFiosOpenParams writer{};
    writer.openFlags = (SCE_FIOS_O_READ | SCE_FIOS_O_WRITE | SCE_FIOS_O_CREAT);
    SceFiosFH fh = 0;
    REQUIRE(sceFiosFHOpenSync(nullptr, &fh, path.c_str(), nullptr) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(sceFiosFHOpenSync(nullptr, nullptr, path.c_str(), &writer) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosFHOpenSync(nullptr, &fh, nullptr, &writer) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosFHOpenSync(nullptr, &fh, directory.c_str(), nullptr) == SCE_FIOS_ERROR_NOT_A_FILE);
    REQUIRE(sceFiosFHOpenSync(nullptr, &fh, path.c_str(), &writer) == SCE_FIOS_OK);
    REQUIRE(fh > 0 && sceFiosIsValidHandle(fh));
    REQUIRE(sceFiosCachePrefetchFHSync(nullptr, fh) == SCE_FIOS_OK);
    REQUIRE(sceFiosCachePrefetchFHRangeSync(nullptr, fh, 0, 6) == SCE_FIOS_OK);
    REQUIRE(sceFiosCachePrefetchFH(nullptr, fh) == 0);
    REQUIRE(sceFiosCachePrefetchFHRange(nullptr, fh, 0, 6) == 0);
    REQUIRE(path == sceFiosFHGetPath(fh) && sceFiosFHGetOpenParams(fh)->openFlags == writer.openFlags);
    REQUIRE(sceFiosFHGetSize(fh) == 0);
    std::uint32_t listed[4] = {};
    REQUIRE(sceFiosGetAllFHs(reinterpret_cast<SceFiosFH*>(listed), 4) == 1 && listed[0] == static_cast<std::uint32_t>(fh));

    REQUIRE(sceFiosFHWriteSync(nullptr, fh, "abcdef", 6) == 6);
    REQUIRE(sceFiosFHTell(fh) == 6 && sceFiosFHGetSize(fh) == 6);
    REQUIRE(sceFiosFHSeek(fh, 1, SCE_FIOS_SEEK_SET) == 1);
    char buffer[16] = {};
    REQUIRE(sceFiosFHReadSync(nullptr, fh, buffer, 3) == 3 && std::memcmp(buffer, "bcd", 3) == 0);
    REQUIRE(sceFiosFHSeek(fh, -1, SCE_FIOS_SEEK_END) == 5 && sceFiosFHSeek(fh, 1, SCE_FIOS_SEEK_CUR) == 6);
    REQUIRE(sceFiosFHReadSync(nullptr, fh, buffer, 3) == 0);
    REQUIRE(sceFiosFHSeek(fh, 0, 7) == SCE_FIOS_ERROR_BAD_OFFSET);
    REQUIRE(sceFiosFHSeek(fh, -100, SCE_FIOS_SEEK_SET) == SCE_FIOS_ERROR_BAD_OFFSET);
    REQUIRE(sceFiosFHPwriteSync(nullptr, fh, "XY", 2, 1) == 2 && sceFiosFHTell(fh) == 6);
    std::memset(buffer, 0, sizeof(buffer));
    REQUIRE(sceFiosFHPreadSync(nullptr, fh, buffer, 6, 0) == 6 && std::memcmp(buffer, "aXYdef", 6) == 0);
    REQUIRE(sceFiosFHPreadSync(nullptr, fh, buffer, 4, -1) == SCE_FIOS_ERROR_BAD_OFFSET);
    REQUIRE(sceFiosFHReadSync(nullptr, fh, buffer, -1) == SCE_FIOS_ERROR_BAD_SIZE);
    REQUIRE(sceFiosFHReadSync(nullptr, fh, nullptr, 4) == SCE_FIOS_ERROR_BAD_PTR);

    char first[2] = {};
    char second[3] = {};
    const SceFiosBuffer reads[2] = {{first, sizeof(first)}, {second, sizeof(second)}};
    REQUIRE(sceFiosFHPreadvSync(nullptr, fh, reads, 2, 1) == 5 && std::memcmp(first, "XY", 2) == 0 && std::memcmp(second, "def", 3) == 0);
    REQUIRE(sceFiosFHSeek(fh, 0, SCE_FIOS_SEEK_SET) == 0);
    REQUIRE(sceFiosFHReadvSync(nullptr, fh, reads, 2) == 5 && std::memcmp(first, "aX", 2) == 0 && std::memcmp(second, "Yde", 3) == 0);
    const SceFiosBuffer writes[2] = {{const_cast<char*>("12"), 2}, {const_cast<char*>("345"), 3}};
    REQUIRE(sceFiosFHPwritevSync(nullptr, fh, writes, 2, 6) == 5 && sceFiosFHGetSize(fh) == 11);
    REQUIRE(sceFiosFHSeek(fh, 0, SCE_FIOS_SEEK_END) == 11);
    REQUIRE(sceFiosFHWritevSync(nullptr, fh, writes, 2) == 5 && sceFiosFHGetSize(fh) == 16);
    REQUIRE(sceFiosFHReadvSync(nullptr, fh, reads, 0) == SCE_FIOS_ERROR_BAD_IOVCNT);
    REQUIRE(sceFiosFHReadvSync(nullptr, fh, reads, 5000) == SCE_FIOS_ERROR_BAD_IOVCNT);
    REQUIRE(sceFiosFHReadvSync(nullptr, fh, nullptr, 1) == SCE_FIOS_ERROR_BAD_PTR);

    SceFiosStat stat{};
    REQUIRE(sceFiosFHStatSync(nullptr, fh, &stat) == SCE_FIOS_OK && stat.fileSize == 16);
    REQUIRE(sceFiosFHStatSync(nullptr, fh, nullptr) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosFHTruncateSync(nullptr, fh, 4) == SCE_FIOS_OK && sceFiosFHGetSize(fh) == 4);
    REQUIRE(sceFiosFHTruncateSync(nullptr, fh, -1) == SCE_FIOS_ERROR_BAD_SIZE);
    REQUIRE(sceFiosFHSyncSync(nullptr, fh) == SCE_FIOS_OK);

    const SceFiosOp op = sceFiosFHPread(nullptr, fh, buffer, 4, 0);
    REQUIRE(sceFiosOpGetRequestCount(op) == 4 && sceFiosOpGetOffset(op) == 0 && path == sceFiosOpGetPath(op));
    REQUIRE(sceFiosOpSyncWaitForIO(op) == 4 && std::memcmp(buffer, "aXYd", 4) == 0);

    REQUIRE(sceFiosFHCloseSync(nullptr, fh) == SCE_FIOS_OK);
    REQUIRE(!sceFiosIsValidHandle(fh) && sceFiosFHGetPath(fh) == nullptr && sceFiosFHGetOpenParams(fh) == nullptr);
    REQUIRE(sceFiosFHCloseSync(nullptr, fh) == SCE_FIOS_ERROR_BAD_FH);
    REQUIRE(sceFiosFHReadSync(nullptr, fh, buffer, 1) == SCE_FIOS_ERROR_BAD_FH);
    REQUIRE(sceFiosFHSeek(fh, 0, 0) == SCE_FIOS_ERROR_BAD_FH && sceFiosFHTell(fh) == SCE_FIOS_ERROR_BAD_FH);
    REQUIRE(sceFiosFHGetSize(fh) == SCE_FIOS_ERROR_BAD_FH);
    REQUIRE(sceFiosFHSeek(999, 0, 0) == SCE_FIOS_ERROR_BAD_FH);
    REQUIRE(sceFiosFHGetSize(999) == SCE_FIOS_ERROR_BAD_FH);
    REQUIRE(sceFiosFHStatSync(nullptr, fh, &stat) == SCE_FIOS_ERROR_BAD_FH);
    REQUIRE(sceFiosFHSyncSync(nullptr, fh) == SCE_FIOS_ERROR_BAD_FH);

    SceFiosOpenParams reader{};
    reader.openFlags = SCE_FIOS_O_READ;
    REQUIRE(sceFiosFHOpenSync(nullptr, &fh, path.c_str(), &reader) == SCE_FIOS_OK);
    REQUIRE(sceFiosFHWriteSync(nullptr, fh, "z", 1) == SCE_FIOS_ERROR_READ_ONLY);
    REQUIRE(sceFiosFHTruncateSync(nullptr, fh, 1) == SCE_FIOS_ERROR_READ_ONLY);
    REQUIRE(sceFiosFHPreadSync(nullptr, fh, buffer, 4, 0) == 4);
    sceFiosCloseAllFiles();
    REQUIRE(!sceFiosIsValidHandle(fh) && sceFiosGetAllFHs(nullptr, 0) == 0);

    SceFiosOpenParams writeOnly{};
    writeOnly.openFlags = SCE_FIOS_O_WRITE | SCE_FIOS_O_TRUNC;
    REQUIRE(sceFiosFHOpenSync(nullptr, &fh, path.c_str(), &writeOnly) == SCE_FIOS_OK);
    REQUIRE(sceFiosFHGetSize(fh) == 0 && sceFiosFHReadSync(nullptr, fh, buffer, 1) == SCE_FIOS_ERROR_WRITE_ONLY);
    REQUIRE(sceFiosFHCloseSync(nullptr, fh) == SCE_FIOS_OK);

    SceFiosOpenParams appender{};
    appender.openFlags = SCE_FIOS_O_WRITE | SCE_FIOS_O_APPEND | SCE_FIOS_O_CREAT;
    const std::string created = directory + "/appended.bin";
    REQUIRE(sceFiosFHOpenWithModeSync(nullptr, &fh, created.c_str(), &appender, 0644) == SCE_FIOS_OK);
    REQUIRE(sceFiosFHWriteSync(nullptr, fh, "ab", 2) == 2 && sceFiosFHWriteSync(nullptr, fh, "cd", 2) == 2);
    REQUIRE(sceFiosFHCloseSync(nullptr, fh) == SCE_FIOS_OK);
    REQUIRE(sceFiosFileGetSizeSync(nullptr, created.c_str()) == 4);

    g_completed = 0;
    const SceFiosOpAttr attr = CountingAttr();
    const SceFiosOp opened = sceFiosFHOpen(&attr, &fh, created.c_str(), &reader);
    REQUIRE(sceFiosOpWait(opened) == SCE_FIOS_OK);
    REQUIRE(g_completed == 1 && sceFiosOpGetError(opened) == SCE_FIOS_OK && sceFiosIsValidHandle(fh));
    sceFiosOpDelete(opened);
    const SceFiosOp closed = sceFiosFHClose(&attr, fh);
    REQUIRE(sceFiosOpSyncWait(closed) == SCE_FIOS_OK);
    REQUIRE(g_completed == 2);

    sceFiosSuspend();
    const SceFiosOp deferred = sceFiosFHOpen(nullptr, &fh, created.c_str(), &reader);
    REQUIRE(!sceFiosOpIsDone(deferred));
    sceFiosResume();
    REQUIRE(sceFiosOpSyncWait(deferred) == SCE_FIOS_OK && sceFiosIsValidHandle(fh));
    sceFiosShutdownAndCancelOps();
    REQUIRE(!sceFiosIsValidHandle(fh));
    REQUIRE(sceFiosDeleteSync(nullptr, created.c_str()) == SCE_FIOS_OK);
    REQUIRE(sceFiosDeleteSync(nullptr, path.c_str()) == SCE_FIOS_OK);
}

static void CheckOpenFlagsAndVectors(const std::string& directory, const std::string& file) {
    REQUIRE(sceFiosIsInitialized(nullptr));
    SceFiosFH opened = 0x1234;
    const SceFiosOp dirOpen = sceFiosFHOpen(nullptr, &opened, directory.c_str(), nullptr);
    REQUIRE(sceFiosOpWait(dirOpen) == SCE_FIOS_ERROR_NOT_A_FILE);
    REQUIRE(opened == 0x1234);
    sceFiosOpDelete(dirOpen);

    const SceFiosOp dirOpenMode = sceFiosFHOpenWithMode(nullptr, &opened, directory.c_str(), nullptr, 0);
    REQUIRE(sceFiosOpWait(dirOpenMode) == SCE_FIOS_ERROR_NOT_A_FILE);
    REQUIRE(opened == 0x1234);
    sceFiosOpDelete(dirOpenMode);

    opened = 0;
    const SceFiosOp fileOpen = sceFiosFHOpen(nullptr, &opened, file.c_str(), nullptr);
    REQUIRE(sceFiosOpWait(fileOpen) == SCE_FIOS_OK && sceFiosIsValidHandle(opened));
    sceFiosOpDelete(fileOpen);

    const SceFiosOp badCount = sceFiosFHReadv(nullptr, opened, nullptr, 0);
    REQUIRE(sceFiosOpWait(badCount) == SCE_FIOS_ERROR_BAD_IOVCNT);
    sceFiosOpDelete(badCount);

    std::vector<std::uint8_t> first(8, 'Z');
    std::vector<std::uint8_t> second(4, 'Z');
    std::vector<std::uint8_t> third(4, 'Z');
    const SceFiosBuffer readVecs[3] = {
        { first.data(), 8 },
        { second.data(), 4 },
        { third.data(), 4 },
    };
    const SceFiosOp readv = sceFiosFHReadv(nullptr, opened, readVecs, 3);
    REQUIRE(sceFiosOpWait(readv) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetActualCount(readv) == 10);
    REQUIRE(std::memcmp(first.data(), "01234567", 8) == 0);
    REQUIRE(second[0] == '8' && second[1] == '9' && second[2] == 'Z' && second[3] == 'Z');
    REQUIRE(third[0] == 'Z' && third[1] == 'Z' && third[2] == 'Z' && third[3] == 'Z');
    sceFiosOpDelete(readv);

    const SceFiosOp badCountWrite = sceFiosFHWritev(nullptr, opened, readVecs, 0);
    REQUIRE(sceFiosOpWait(badCountWrite) == SCE_FIOS_ERROR_BAD_IOVCNT);
    sceFiosOpDelete(badCountWrite);
    REQUIRE(sceFiosFHCloseSync(nullptr, opened) == SCE_FIOS_OK);

    const std::string written = directory + "/vectored.bin";
    SceFiosOpenParams writer{};
    writer.openFlags = SCE_FIOS_O_WRITE | SCE_FIOS_O_CREAT | SCE_FIOS_O_TRUNC;
    opened = 0;
    const SceFiosOp writeOpen = sceFiosFHOpenWithMode(nullptr, &opened, written.c_str(), &writer, 0666);
    REQUIRE(sceFiosOpWait(writeOpen) == SCE_FIOS_OK && sceFiosIsValidHandle(opened));
    sceFiosOpDelete(writeOpen);

    std::vector<std::uint8_t> head(4, 'a');
    std::vector<std::uint8_t> tail(4, 'e');
    const SceFiosBuffer writeVecs[2] = {
        { head.data(), 4 },
        { tail.data(), 4 },
    };
    const SceFiosOp writev = sceFiosFHWritev(nullptr, opened, writeVecs, 2);
    REQUIRE(sceFiosOpWait(writev) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetActualCount(writev) == 8);
    sceFiosOpDelete(writev);
    REQUIRE(sceFiosFHCloseSync(nullptr, opened) == SCE_FIOS_OK);

    std::uint8_t contents[8]{};
    REQUIRE(sceFiosFileReadSync(nullptr, written.c_str(), contents, 8, 0) == 8);
    REQUIRE(std::memcmp(contents, "aaaaeeee", 8) == 0);
    REQUIRE(sceFiosDeleteSync(nullptr, written.c_str()) == SCE_FIOS_OK);
}

static void CheckAsyncHandleAnswers(const std::string& directory, const std::string& file) {
    REQUIRE(sceFiosIsInitialized(nullptr));
    SceFiosFH opened = 0;
    const SceFiosOp open = sceFiosFHOpen(nullptr, &opened, file.c_str(), nullptr);
    REQUIRE(sceFiosOpWait(open) == SCE_FIOS_OK && sceFiosIsValidHandle(opened));
    sceFiosOpDelete(open);

    std::uint8_t buffer[6]{};
    const SceFiosOp firstRead = sceFiosFHRead(nullptr, opened, buffer, 4);
    REQUIRE(sceFiosOpWait(firstRead) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetActualCount(firstRead) == 4);
    REQUIRE(std::memcmp(buffer, "0123", 4) == 0);
    sceFiosOpDelete(firstRead);

    const SceFiosOp secondRead = sceFiosFHRead(nullptr, opened, buffer, 4);
    REQUIRE(sceFiosOpWait(secondRead) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetActualCount(secondRead) == 4);
    REQUIRE(std::memcmp(buffer, "4567", 4) == 0);
    sceFiosOpDelete(secondRead);

    const SceFiosOp sync = sceFiosFHSync(nullptr, opened);
    REQUIRE(sceFiosOpWait(sync) == SCE_FIOS_OK);
    sceFiosOpDelete(sync);

    SceFiosStat status{};
    const SceFiosOp stat = sceFiosFHStat(nullptr, opened, &status);
    REQUIRE(sceFiosOpWait(stat) == SCE_FIOS_OK);
    REQUIRE(status.fileSize == 10);
    REQUIRE((status.statFlags & 1u) == 0);
    sceFiosOpDelete(stat);

    REQUIRE(sceFiosFHCloseSync(nullptr, opened) == SCE_FIOS_OK);

    const std::string scratch = directory + "/asyncfh.bin";
    SceFiosOpenParams writer{};
    writer.openFlags = SCE_FIOS_O_WRITE | SCE_FIOS_O_CREAT | SCE_FIOS_O_TRUNC;
    opened = 0;
    const SceFiosOp writeOpen = sceFiosFHOpenWithMode(nullptr, &opened, scratch.c_str(), &writer, 0666);
    REQUIRE(sceFiosOpWait(writeOpen) == SCE_FIOS_OK && sceFiosIsValidHandle(opened));
    sceFiosOpDelete(writeOpen);

    const SceFiosOp write = sceFiosFHWrite(nullptr, opened, "ABCDE", 5);
    REQUIRE(sceFiosOpWait(write) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetActualCount(write) == 5);
    sceFiosOpDelete(write);

    const SceFiosOp pwrite = sceFiosFHPwrite(nullptr, opened, "xy", 2, 0);
    REQUIRE(sceFiosOpWait(pwrite) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetActualCount(pwrite) == 2);
    sceFiosOpDelete(pwrite);
    REQUIRE(sceFiosFHCloseSync(nullptr, opened) == SCE_FIOS_OK);

    std::uint8_t contents[5]{};
    REQUIRE(sceFiosFileReadSync(nullptr, scratch.c_str(), contents, 5, 0) == 5);
    REQUIRE(std::memcmp(contents, "xyCDE", 5) == 0);

    SceFiosOpenParams plainWriter{};
    plainWriter.openFlags = SCE_FIOS_O_WRITE;
    opened = 0;
    const SceFiosOp reopen = sceFiosFHOpenWithMode(nullptr, &opened, scratch.c_str(), &plainWriter, 0666);
    REQUIRE(sceFiosOpWait(reopen) == SCE_FIOS_OK && sceFiosIsValidHandle(opened));
    sceFiosOpDelete(reopen);

    const SceFiosOp truncate = sceFiosFHTruncate(nullptr, opened, 2);
    REQUIRE(sceFiosOpWait(truncate) == SCE_FIOS_OK);
    sceFiosOpDelete(truncate);
    REQUIRE(sceFiosFHCloseSync(nullptr, opened) == SCE_FIOS_OK);

    REQUIRE(sceFiosFileGetSizeSync(nullptr, scratch.c_str()) == 2);
    REQUIRE(sceFiosDeleteSync(nullptr, scratch.c_str()) == SCE_FIOS_OK);
}

static void CheckCacheContainsFileProbe(const std::string& directory, const std::string& file) {
    REQUIRE(sceFiosIsInitialized(nullptr));
    std::uint64_t cached = 0x7B7B7B7B7B7B7B7BULL;
    REQUIRE(sceFiosCacheContainsFileSync(file.c_str(), &cached) == SCE_FIOS_OK);
    REQUIRE(cached == 0);
    const std::string missing = directory + "/absent.bin";
    REQUIRE(sceFiosCacheContainsFileSync(missing.c_str(), &cached) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(sceFiosCacheContainsFileSync(nullptr, &cached) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosCacheContainsFileSync(file.c_str(), nullptr) == SCE_FIOS_OK);
    REQUIRE(sceFiosCacheContainsFileSync(file.c_str(), reinterpret_cast<std::uint64_t*>(0x10)) == SCE_FIOS_ERROR_BAD_PTR);
}

static void CheckAsyncPositionedVectors(const std::string& directory, const std::string& file) {
    REQUIRE(sceFiosIsInitialized(nullptr));
    SceFiosFH opened = 0;
    const SceFiosOp open = sceFiosFHOpen(nullptr, &opened, file.c_str(), nullptr);
    REQUIRE(sceFiosOpWait(open) == SCE_FIOS_OK && sceFiosIsValidHandle(opened));
    sceFiosOpDelete(open);

    std::vector<std::uint8_t> head(4, 'Z');
    std::vector<std::uint8_t> middle(4, 'Z');
    std::vector<std::uint8_t> tail(4, 'Z');
    const SceFiosBuffer readVecs[3] = {
        { head.data(), 4 },
        { middle.data(), 4 },
        { tail.data(), 4 },
    };
    const SceFiosOp preadv = sceFiosFHPreadv(nullptr, opened, readVecs, 3, 2);
    REQUIRE(sceFiosOpWait(preadv) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetActualCount(preadv) == 8);
    REQUIRE(std::memcmp(head.data(), "2345", 4) == 0);
    REQUIRE(std::memcmp(middle.data(), "6789", 4) == 0);
    REQUIRE(tail[0] == 'Z' && tail[1] == 'Z' && tail[2] == 'Z' && tail[3] == 'Z');
    sceFiosOpDelete(preadv);

    std::uint8_t positionProbe[2]{};
    const SceFiosOp plainRead = sceFiosFHRead(nullptr, opened, positionProbe, 2);
    REQUIRE(sceFiosOpWait(plainRead) == SCE_FIOS_OK);
    REQUIRE(std::memcmp(positionProbe, "01", 2) == 0);
    sceFiosOpDelete(plainRead);

    const SceFiosOp badCount = sceFiosFHPreadv(nullptr, opened, readVecs, 0, 2);
    REQUIRE(sceFiosOpWait(badCount) == SCE_FIOS_ERROR_BAD_IOVCNT);
    sceFiosOpDelete(badCount);

    const SceFiosOp badOffset = sceFiosFHPreadv(nullptr, opened, readVecs, 3, -1);
    REQUIRE(sceFiosOpWait(badOffset) == SCE_FIOS_ERROR_BAD_OFFSET);
    sceFiosOpDelete(badOffset);

    REQUIRE(sceFiosFHCloseSync(nullptr, opened) == SCE_FIOS_OK);

    const std::string scratch = directory + "/pv.bin";
    SceFiosOpenParams writer{};
    writer.openFlags = SCE_FIOS_O_WRITE | SCE_FIOS_O_CREAT | SCE_FIOS_O_TRUNC;
    opened = 0;
    const SceFiosOp writeOpen = sceFiosFHOpenWithMode(nullptr, &opened, scratch.c_str(), &writer, 0666);
    REQUIRE(sceFiosOpWait(writeOpen) == SCE_FIOS_OK && sceFiosIsValidHandle(opened));
    sceFiosOpDelete(writeOpen);

    const SceFiosOp seed = sceFiosFHWrite(nullptr, opened, "XXXXX", 5);
    REQUIRE(sceFiosOpWait(seed) == SCE_FIOS_OK);
    sceFiosOpDelete(seed);

    std::vector<std::uint8_t> first(2, 'a');
    std::vector<std::uint8_t> second(2, 'b');
    const SceFiosBuffer writeVecs[2] = {
        { first.data(), 2 },
        { second.data(), 2 },
    };
    const SceFiosOp pwritev = sceFiosFHPwritev(nullptr, opened, writeVecs, 2, 1);
    REQUIRE(sceFiosOpWait(pwritev) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetActualCount(pwritev) == 4);
    sceFiosOpDelete(pwritev);

    const SceFiosOp badWriteOffset = sceFiosFHPwritev(nullptr, opened, writeVecs, 2, -1);
    REQUIRE(sceFiosOpWait(badWriteOffset) == SCE_FIOS_ERROR_BAD_OFFSET);
    sceFiosOpDelete(badWriteOffset);

    REQUIRE(sceFiosFHCloseSync(nullptr, opened) == SCE_FIOS_OK);
    std::uint8_t contents[5]{};
    REQUIRE(sceFiosFileReadSync(nullptr, scratch.c_str(), contents, 5, 0) == 5);
    REQUIRE(std::memcmp(contents, "Xaabb", 5) == 0);
    REQUIRE(sceFiosDeleteSync(nullptr, scratch.c_str()) == SCE_FIOS_OK);
}

static std::int32_t AddOverlay(std::uint8_t type, std::uint8_t order, const std::string& destination, const std::string& source) {
    OverlayRecordTest overlay{};
    overlay.type = type;
    overlay.order = order;
    std::memcpy(overlay.destination, destination.c_str(), destination.size() + 1);
    std::memcpy(overlay.source, source.c_str(), source.size() + 1);
    std::int32_t id = 0;
    REQUIRE(sceFiosOverlayAdd(&overlay, &id) == SCE_FIOS_OK && id > 0);
    return id;
}

static std::string Resolve(std::int32_t flag, const std::string& path, std::size_t capacity = 0x400) {
    char result[0x400]{};
    REQUIRE(sceFiosOverlayResolveSync(flag, path.c_str(), result, capacity) == SCE_FIOS_OK);
    return result;
}

static void CheckOverlayReads() {
    const std::string root = "fios2-overlay-" + std::to_string(std::random_device{}());
    const std::string base = root + "/base";
    const std::string low = root + "/low";
    const std::string high = root + "/high";
    const std::string file = base + "/state";
    REQUIRE(std::filesystem::create_directory(root));
    for (const auto& path : {base, low, high}) REQUIRE(std::filesystem::create_directory(path));
    std::ofstream(file) << "base";
    std::ofstream(low + "/state") << "low";
    const auto checkRead = [](const std::string& path, const std::string& expected) {
        char data[8]{};
        const auto count = sceFiosFileReadSync(nullptr, path.c_str(), data, sizeof(data), 0);
        REQUIRE(count == static_cast<SceFiosSize>(expected.size()) && std::string(data, expected.size()) == expected);
    };
    const auto check = [&](const std::string& source, const std::string& expected) {
        REQUIRE(Resolve(0, file) == source + "/state");
        checkRead(file, expected);
        const int fd = sceKernelOpen(file.c_str(), 0, 0);
        REQUIRE(fd >= 0);
        char original[8]{};
        REQUIRE(sceKernelRead(fd, original, sizeof(original)) == 4 && std::memcmp(original, "base", 4) == 0);
        REQUIRE(sceKernelClose(fd) == 0);
    };
    check(base, "base");
    for (bool highFirst : {false, true}) {
        const auto first = highFirst ? AddOverlay(1, 2, base, high) : AddOverlay(1, 7, base, low);
        if (highFirst) check(base, "base");
        else check(low, "low");
        const auto second = highFirst ? AddOverlay(1, 7, base, low) : AddOverlay(1, 2, base, high);
        check(low, "low");
        std::ofstream(high + "/state") << "high";
        check(high, "high");
        REQUIRE(std::filesystem::remove(high + "/state"));
        check(low, "low");
        REQUIRE(sceFiosOverlayRemove(highFirst ? second : first) == SCE_FIOS_OK);
        check(base, "base");
        std::ofstream(high + "/state") << "high";
        check(high, "high");
        REQUIRE(sceFiosOverlayRemove(highFirst ? first : second) == SCE_FIOS_OK);
        check(base, "base");
        REQUIRE(std::filesystem::remove(high + "/state"));
    }
    const auto relativeDestination = AddOverlay(1, 1, ".", low);
    REQUIRE(Resolve(0, "state") == low + "/state");
    REQUIRE(Resolve(0, ".") == low);
    REQUIRE(Resolve(0, "/state") == "/state");
    checkRead("./state", "low");
    REQUIRE(sceFiosOverlayRemove(relativeDestination) == SCE_FIOS_OK);

    const auto relativeSource = AddOverlay(0, 1, "/relative", "./");
    REQUIRE(Resolve(0, "/relative") == ".");
    REQUIRE(sceFiosDirectoryExistsSync(nullptr, "/relative"));
    REQUIRE(Resolve(0, "/relative/" + file) == file);
    checkRead("/relative/" + file, "base");
    REQUIRE(sceFiosOverlayRemove(relativeSource) == SCE_FIOS_OK);
    std::filesystem::remove_all(root);
}

static void CheckOverlayResolve(const std::string& directory) {
    const std::string base = directory + "/ovlbase";
    const std::string source = directory + "/ovlsrc";
    std::filesystem::create_directories(base);
    std::filesystem::create_directories(source);
    for (const char* name : {"/a.txt", "/older.txt", "/newer.txt", "/same.txt", "/epoch.txt"}) std::ofstream(source + name) << "source";
    for (const char* name : {"/b.txt", "/older.txt", "/newer.txt", "/same.txt", "/epoch.txt"}) std::ofstream(base + name) << "base";
    const auto now = std::filesystem::last_write_time(source + "/a.txt");
    std::filesystem::last_write_time(base + "/older.txt", now - std::chrono::hours(1));
    std::filesystem::last_write_time(source + "/older.txt", now);
    std::filesystem::last_write_time(base + "/newer.txt", now);
    std::filesystem::last_write_time(source + "/newer.txt", now - std::chrono::hours(1));
    std::filesystem::last_write_time(base + "/same.txt", now);
    std::filesystem::last_write_time(source + "/same.txt", now);
    const KernelTimeval epoch[2]{};
    REQUIRE(sceKernelUtimes_nid_postfix((base + "/epoch.txt").c_str(), epoch) == 0);
    REQUIRE(sceKernelUtimes_nid_postfix((source + "/epoch.txt").c_str(), epoch) == 0);

    std::int32_t opaque = AddOverlay(0, 5, "/app0/ovltest", source);
    REQUIRE(Resolve(0, "/app0/ovltest/a.txt") == source + "/a.txt");
    REQUIRE(Resolve(1, "/app0/ovltest/missing.txt") == source + "/missing.txt");
    REQUIRE(Resolve(0, "/app0/ovltest") == source && Resolve(0, "/app0/ovltest/") == source);
    REQUIRE(Resolve(0, "/app0//ovltest/./a.txt") == source + "/a.txt");
    REQUIRE(Resolve(0, "/app0/ovltestx/a.txt") == "/app0/ovltestx/a.txt");
    REQUIRE(Resolve(0, "/app0/OVLTEST/a.txt") == "/app0/OVLTEST/a.txt");
    REQUIRE(Resolve(0, "ovltest/a.txt") == "ovltest/a.txt");
    char small[0x400]{};
    const std::string tooLong = "/app0/ovltest/a.txt";
    REQUIRE(sceFiosOverlayResolveSync(0, tooLong.c_str(), small, tooLong.size() + 1) == SCE_FIOS_ERROR_PATH_TOO_LONG && tooLong == small);
    const std::int32_t first = AddOverlay(0, 1, "/app0/ovltest/", base + "/");
    const std::int32_t nested = AddOverlay(0, 3, "/app0/ovltest/sub", source);
    REQUIRE(Resolve(0, "/app0/ovltest/sub/b.txt") == base + "/sub/b.txt");
    REQUIRE(Resolve(0, "/app0/ovltest") == base);
    REQUIRE(sceFiosOverlayRemove(first) == SCE_FIOS_OK && sceFiosOverlayRemove(nested) == SCE_FIOS_OK);
    REQUIRE(sceFiosOverlayRemove(opaque) == SCE_FIOS_OK);

    const std::int32_t rootDestination = AddOverlay(0, 0, "/", source);
    REQUIRE(Resolve(0, "/") == source);
    REQUIRE(Resolve(0, "/app0//./asset.bin") == source + "/app0/asset.bin");
    REQUIRE(Resolve(0, "app0/asset.bin") == "app0/asset.bin");
    REQUIRE(sceFiosOverlayRemove(rootDestination) == SCE_FIOS_OK);

    const std::int32_t rootSource = AddOverlay(0, 0, "/virtual/", "/");
    REQUIRE(Resolve(0, "/virtual") == "/");
    REQUIRE(Resolve(0, "/virtual/asset.bin") == "/asset.bin");
    REQUIRE(Resolve(0, "/virtualized/asset.bin") == "/virtualized/asset.bin");
    REQUIRE(sceFiosOverlayRemove(rootSource) == SCE_FIOS_OK);

    const std::int32_t rootToRoot = AddOverlay(0, 0, "/", "/");
    REQUIRE(Resolve(0, "//app0/./asset.bin") == "/app0/asset.bin");
    REQUIRE(sceFiosOverlayRemove(rootToRoot) == SCE_FIOS_OK);

    for (std::uint8_t type : {std::uint8_t{1}, std::uint8_t{2}, std::uint8_t{3}}) {
        const std::int32_t id = AddOverlay(type, 0, base, source);
        REQUIRE(Resolve(0, base + "/a.txt") == source + "/a.txt");
        REQUIRE(Resolve(0, base + "/b.txt") == base + "/b.txt");
        REQUIRE(Resolve(1, base + "/b.txt") == (type == 3 ? source : base) + "/b.txt");
        REQUIRE(Resolve(0, base + "/older.txt") == source + "/older.txt");
        REQUIRE(Resolve(0, base + "/newer.txt") == (type == 2 ? base : source) + "/newer.txt");
        REQUIRE(Resolve(0, base + "/same.txt") == (type == 2 ? base : source) + "/same.txt");
        REQUIRE(Resolve(0, base + "/epoch.txt") == source + "/epoch.txt");
        REQUIRE(sceFiosOverlayRemove(id) == SCE_FIOS_OK);
    }
}

static void CheckOverlayUpdates(const std::string& directory) {
    REQUIRE(Resolve(0, "/overlay-cache/file") == "/overlay-cache/file");
    const auto first = AddOverlay(0, 5, "/overlay-cache", "/first//./");
    REQUIRE(Resolve(0, "/overlay-cache/file") == "/first/file");
    const auto second = AddOverlay(0, 5, "/overlay-cache", "/second");
    REQUIRE(Resolve(0, "/overlay-cache/file") == "/first/file");
    OverlayRecordTest changed{};
    changed.order = 6;
    std::strcpy(changed.destination, "/overlay-cache");
    std::strcpy(changed.source, "/third");
    REQUIRE(sceFiosOverlayModify(first, &changed) == SCE_FIOS_OK);
    REQUIRE(Resolve(0, "/overlay-cache/file") == "/second/file");
    changed.order = 5;
    REQUIRE(sceFiosOverlayModify(first, &changed) == SCE_FIOS_OK);
    REQUIRE(Resolve(0, "/overlay-cache/file") == "/third/file");
    changed.type = 4;
    REQUIRE(sceFiosOverlayModify(first, &changed) == SCE_FIOS_ERROR_BAD_FLAGS);
    REQUIRE(Resolve(0, "/overlay-cache/file") == "/third/file");
    changed.type = 0;
    std::strcpy(changed.destination, "/renamed-cache");
    REQUIRE(sceFiosOverlayModify(first, &changed) == SCE_FIOS_OK);
    REQUIRE(Resolve(0, "/overlay-cache/file") == "/second/file");
    REQUIRE(Resolve(0, "/renamed-cache/file") == "/third/file");
    changed.order = 0x80;
    REQUIRE(sceFiosOverlayModify(first, &changed) == SCE_FIOS_OK);
    REQUIRE(Resolve(0, "/renamed-cache/file") == "/renamed-cache/file");
    changed.order = 0x7f;
    REQUIRE(sceFiosOverlayModify(first, &changed) == SCE_FIOS_OK);
    REQUIRE(Resolve(0, "/renamed-cache/file") == "/third/file");
    REQUIRE(sceFiosOverlayRemove(first) == SCE_FIOS_OK);
    REQUIRE(Resolve(0, "/renamed-cache/file") == "/renamed-cache/file");
    REQUIRE(sceFiosOverlayRemove(second) == SCE_FIOS_OK);
    REQUIRE(Resolve(0, "/overlay-cache/file") == "/overlay-cache/file");

    const std::string base = directory + "/snapshot-base";
    const std::string source = directory + "/snapshot-source";
    std::filesystem::create_directories(base);
    std::filesystem::create_directories(source);
    std::ofstream(base + "/file") << "base";
    for (const std::uint8_t type : {1, 2, 3}) {
        const auto id = AddOverlay(type, 0, base, source);
        REQUIRE(Resolve(0, base + "/file") == base + "/file");
        std::ofstream(source + "/file") << "source";
        const auto originalTime = std::filesystem::last_write_time(base + "/file");
        std::filesystem::last_write_time(source + "/file", originalTime + std::chrono::hours(1));
        REQUIRE(Resolve(0, base + "/file") == source + "/file");
        std::filesystem::remove(source + "/file");
        REQUIRE(Resolve(0, base + "/file") == base + "/file");
        REQUIRE(sceFiosOverlayRemove(id) == SCE_FIOS_OK);
    }
}

static void CheckOverlayPathOperations(const std::string& directory) {
    const std::string source = directory + "/ovlio";
    std::filesystem::create_directories(source);
    std::ofstream(source + "/real.bin", std::ios::binary) << "overlay data";
    const std::string virtualRoot = "/app0/ovlio";
    const std::string virtualFile = virtualRoot + "/real.bin";
    const std::int32_t id = AddOverlay(0, 3, virtualRoot, source);

    REQUIRE(sceFiosFileExistsSync(nullptr, virtualFile.c_str()));
    REQUIRE(sceFiosDirectoryExistsSync(nullptr, virtualRoot.c_str()));
    REQUIRE(sceFiosFileGetSizeSync(nullptr, virtualFile.c_str()) == 12);
    SceFiosStat stat{};
    REQUIRE(sceFiosStatSync(nullptr, virtualFile.c_str(), &stat) == SCE_FIOS_OK && stat.fileSize == 12);
    char read[16]{};
    REQUIRE(sceFiosFileReadSync(nullptr, virtualFile.c_str(), read, sizeof(read), 0) == 12 && std::string(read) == "overlay data");

    SceFiosFH fh = 0;
    REQUIRE(sceFiosFHOpenSync(nullptr, &fh, virtualFile.c_str(), nullptr) == SCE_FIOS_OK);
    REQUIRE(virtualFile == sceFiosFHGetPath(fh));
    char handleRead[16]{};
    REQUIRE(sceFiosFHReadSync(nullptr, fh, handleRead, 7) == 7 && std::string(handleRead) == "overlay");
    REQUIRE(sceFiosFHCloseSync(nullptr, fh) == SCE_FIOS_OK);

    alignas(8) std::uint8_t storage[0x1000]{};
    SceFiosDH dh = 0;
    REQUIRE(sceFiosDHOpenSync(nullptr, &dh, virtualRoot.c_str(), SceFiosBuffer{storage, sizeof(storage)}) == SCE_FIOS_OK);
    SceFiosDirEntry entry{};
    bool listed = false;
    while (sceFiosDHReadSync(nullptr, dh, &entry) == SCE_FIOS_OK) {
        if (std::string(entry.fullPath) == virtualFile) listed = entry.fileSize == 12 && (entry.statFlags & SCE_FIOS_STAT_DIRECTORY) == 0;
    }
    REQUIRE(listed);
    REQUIRE(sceFiosDHCloseSync(nullptr, dh) == SCE_FIOS_OK);

    const std::string written = virtualRoot + "/written.bin";
    REQUIRE(sceFiosFileWriteSync(nullptr, written.c_str(), "abc", 3, 0) == 3);
    REQUIRE(std::filesystem::file_size(source + "/written.bin") == 3);
    REQUIRE(sceFiosRenameSync(nullptr, written.c_str(), (virtualRoot + "/renamed.bin").c_str()) == SCE_FIOS_OK);
    REQUIRE(std::filesystem::exists(source + "/renamed.bin") && !std::filesystem::exists(source + "/written.bin"));
    REQUIRE(sceFiosFileDeleteSync(nullptr, (virtualRoot + "/renamed.bin").c_str()) == SCE_FIOS_OK);
    REQUIRE(!std::filesystem::exists(source + "/renamed.bin"));
    REQUIRE(sceFiosDirectoryCreateSync(nullptr, (virtualRoot + "/sub").c_str()) == SCE_FIOS_OK);
    REQUIRE(std::filesystem::is_directory(source + "/sub"));
    REQUIRE(sceFiosDirectoryDeleteSync(nullptr, (virtualRoot + "/sub").c_str()) == SCE_FIOS_OK);
    REQUIRE(!std::filesystem::exists(source + "/sub"));

    for (const std::string syntax : {"/", "/.", "//"}) {
        const std::string direct = source + "/real.bin" + syntax;
        const std::string overlaid = virtualFile + syntax;
        REQUIRE(!sceFiosFileExistsSync(nullptr, direct.c_str()));
        REQUIRE(!sceFiosFileExistsSync(nullptr, overlaid.c_str()));
        const int directDelete = sceFiosFileDeleteSync(nullptr, direct.c_str());
        REQUIRE(directDelete != SCE_FIOS_OK && std::filesystem::exists(source + "/real.bin"));
        REQUIRE(sceFiosFileDeleteSync(nullptr, overlaid.c_str()) == directDelete);
        REQUIRE(std::filesystem::exists(source + "/real.bin"));
        REQUIRE(sceFiosDirectoryExistsSync(nullptr, (virtualRoot + syntax).c_str()));
    }

    REQUIRE(sceFiosOverlayRemove(id) == SCE_FIOS_OK);
    REQUIRE(!sceFiosFileExistsSync(nullptr, virtualFile.c_str()));
    REQUIRE(sceFiosFHOpenSync(nullptr, &fh, virtualFile.c_str(), nullptr) == SCE_FIOS_ERROR_BAD_PATH);
}

static void CheckDirectories(const std::string& directory) {
    const std::string root = directory + "/listing";
    REQUIRE(sceFiosDirectoryCreateSync(nullptr, root.c_str()) == SCE_FIOS_OK);
    REQUIRE(sceFiosFileWriteSync(nullptr, (root + "/one.bin").c_str(), "12345", 5, 0) == 5);
    REQUIRE(sceFiosFileWriteSync(nullptr, (root + "/two.bin").c_str(), "1", 1, 0) == 1);
    REQUIRE(sceFiosDirectoryCreateSync(nullptr, (root + "/inner").c_str()) == SCE_FIOS_OK);

    SceFiosDH dh = 0;
    char storage[256] = {};
    SceFiosBuffer small{storage, 1};
    SceFiosBuffer none{nullptr, 0};
    SceFiosBuffer big{storage, sizeof(storage)};
    REQUIRE(sceFiosDHOpenSync(nullptr, &dh, root.c_str(), none) == SCE_FIOS_ERROR_BAD_SIZE);
    const SceFiosOp probe = sceFiosDHOpen(nullptr, &dh, root.c_str(), small);
    REQUIRE(sceFiosOpWait(probe) == SCE_FIOS_ERROR_BAD_SIZE);
    const std::int64_t required = sceFiosOpGetActualCount(probe);
    REQUIRE(required > 0 && required <= static_cast<std::int64_t>(sizeof(storage)));
    sceFiosOpDelete(probe);
    REQUIRE(dh == 0 && sceFiosGetAllDHs(nullptr, 0) == 0);
    REQUIRE(sceFiosDHOpenSync(nullptr, &dh, (root + "/missing").c_str(), big) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(sceFiosDHOpenSync(nullptr, &dh, (root + "/one.bin").c_str(), big) == SCE_FIOS_ERROR_NOT_A_DIRECTORY);
    REQUIRE(sceFiosDHOpenSync(nullptr, nullptr, root.c_str(), big) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosDHOpenSync(nullptr, &dh, nullptr, big) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosDHOpenSync(nullptr, &dh, root.c_str(), big) == SCE_FIOS_OK);
    REQUIRE(sceFiosIsValidHandle(dh) && root == sceFiosDHGetPath(dh) && sceFiosGetAllDHs(nullptr, 0) == 1);

    int files = 0, directories = 0;
    SceFiosDirEntry entry{};
    for (;;) {
        std::memset(&entry, 0x7f, sizeof(entry));
        const int result = sceFiosDHReadSync(nullptr, dh, &entry);
        if (result == SCE_FIOS_ERROR_EOF) break;
        REQUIRE(result == SCE_FIOS_OK);
        const std::string name(entry.fullPath + entry.offsetToName, entry.nameLength);
        REQUIRE(std::string(entry.fullPath, entry.fullPathLength) == root + "/" + name && entry.fullPath[entry.fullPathLength] == 0);
        if (name == "inner") {
            ++directories;
            REQUIRE((entry.statFlags & SCE_FIOS_STAT_DIRECTORY) != 0);
        } else {
            ++files;
            REQUIRE(entry.statFlags == 0 && entry.fileSize == (name == "one.bin" ? 5 : 1));
            REQUIRE(name == "one.bin" || name == "two.bin");
        }
    }
    REQUIRE(files == 2 && directories == 1);
    REQUIRE(sceFiosDHReadSync(nullptr, dh, &entry) == SCE_FIOS_ERROR_EOF);
    REQUIRE(sceFiosDHReadSync(nullptr, dh, nullptr) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosDHCloseSync(nullptr, dh) == SCE_FIOS_OK);
    REQUIRE(!sceFiosIsValidHandle(dh) && sceFiosDHGetPath(dh) == nullptr);
    REQUIRE(sceFiosDHCloseSync(nullptr, dh) == SCE_FIOS_ERROR_BAD_DH);
    REQUIRE(sceFiosDHReadSync(nullptr, dh, &entry) == SCE_FIOS_ERROR_BAD_DH);

    g_completed = 0;
    const SceFiosOpAttr attr = CountingAttr();
    const SceFiosOp opened = sceFiosDHOpen(&attr, &dh, (root + "/").c_str(), big);
    REQUIRE(sceFiosOpWait(opened) == SCE_FIOS_OK);
    REQUIRE(g_completed == 1 && sceFiosOpGetError(opened) == SCE_FIOS_OK);
    sceFiosOpDelete(opened);
    const SceFiosOp read = sceFiosDHRead(nullptr, dh, &entry);
    REQUIRE(sceFiosOpWait(read) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetError(read) == SCE_FIOS_OK && entry.fullPathLength > root.size() + 1);
    REQUIRE(entry.fullPath[root.size()] == '/' && entry.fullPath[root.size() + 1] != '/');
    sceFiosOpDelete(read);
    REQUIRE(sceFiosDHCloseSync(nullptr, dh) == SCE_FIOS_OK);
    REQUIRE(sceFiosDHOpenSync(nullptr, &dh, root.c_str(), big) == SCE_FIOS_OK);
    sceFiosTerminate();
    REQUIRE(!sceFiosIsValidHandle(dh));
    REQUIRE(sceFiosDeleteSync(nullptr, (root + "/inner").c_str()) == SCE_FIOS_OK);
    REQUIRE(sceFiosDeleteSync(nullptr, (root + "/one.bin").c_str()) == SCE_FIOS_OK);
    REQUIRE(sceFiosDeleteSync(nullptr, (root + "/two.bin").c_str()) == SCE_FIOS_OK);
    REQUIRE(sceFiosDeleteSync(nullptr, root.c_str()) == SCE_FIOS_OK);
}

static void CheckDates() {
    SceFiosTm tm{};
    tm.tm_year = 124;
    tm.tm_mon = 1;
    tm.tm_mday = 29;
    tm.tm_hour = 13;
    tm.tm_min = 14;
    tm.tm_sec = 15;
    const SceFiosDate date = sceFiosDateFromComponents(&tm);
    REQUIRE(date == 1709212455ull * 1000000000ull);
    SceFiosTm back{};
    REQUIRE(sceFiosDateToComponents(date + 999999999, &back) == &back);
    REQUIRE(back.tm_year == 124 && back.tm_mon == 1 && back.tm_mday == 29 && back.tm_hour == 13 && back.tm_min == 14 && back.tm_sec == 15);
    REQUIRE(back.tm_wday == 4 && back.tm_yday == 59 && back.tm_isdst == 0);
    REQUIRE(sceFiosDateToComponents(0, &back) == &back && back.tm_year == 70 && back.tm_mon == 0 && back.tm_mday == 1 && back.tm_wday == 4 && back.tm_yday == 0);
    REQUIRE(sceFiosDateToComponents(date, nullptr) == nullptr && sceFiosDateFromComponents(nullptr) == 0);
    SceFiosTm overflow{};
    overflow.tm_year = 99;
    overflow.tm_mon = 12;
    overflow.tm_mday = 32;
    overflow.tm_hour = 24;
    overflow.tm_min = 60;
    overflow.tm_sec = 60;
    SceFiosTm normalized{};
    sceFiosDateToComponents(sceFiosDateFromComponents(&overflow), &normalized);
    REQUIRE(normalized.tm_year == 100 && normalized.tm_mon == 1 && normalized.tm_mday == 2 && normalized.tm_hour == 1 && normalized.tm_min == 1 && normalized.tm_sec == 0);
    SceFiosTm far{};
    far.tm_year = 500;
    far.tm_mday = 1;
    const SceFiosDate farDate = sceFiosDateFromComponents(&far);
    SceFiosTm farBack{};
    REQUIRE(farDate != 0 && sceFiosDateToComponents(farDate, &farBack) == &farBack && farBack.tm_year == 500 && farBack.tm_mon == 0 && farBack.tm_mday == 1);
    far.tm_year = 1000;
    REQUIRE(sceFiosDateFromComponents(&far) == 0);
    SceFiosTm negative{};
    negative.tm_year = 70;
    negative.tm_mon = -1;
    negative.tm_mday = 1;
    REQUIRE(sceFiosDateFromComponents(&negative) == 0);
    const SceFiosDate now = sceFiosDateGetCurrent();
    REQUIRE(now > 1700000000ull * 1000000000ull && sceFiosDateGetCurrent() >= now);
    REQUIRE(sceFiosTimeIntervalFromNanoseconds(-5) == -5 && sceFiosTimeIntervalToNanoseconds(123456789012) == 123456789012);
}

static void CheckBadPointers(const std::string& file) {
    const auto badAttr = reinterpret_cast<const SceFiosOpAttr*>(0x10);
    REQUIRE(sceFiosFileGetSizeSync(badAttr, file.c_str()) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosFileGetSize(badAttr, file.c_str()) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(!sceFiosFileExistsSync(badAttr, file.c_str()));
    REQUIRE(sceFiosStatSync(badAttr, file.c_str(), nullptr) == SCE_FIOS_ERROR_BAD_PTR);
    sceFiosSetGlobalDefaultOpAttr(badAttr);
    SceFiosOpAttr stored{};
    REQUIRE(!sceFiosGetGlobalDefaultOpAttr(&stored));
    sceFiosSetThreadDefaultOpAttr(badAttr);
    REQUIRE(!sceFiosGetThreadDefaultOpAttr(&stored));

    const auto badParams = reinterpret_cast<const SceFiosOpenParams*>(0x10);
    SceFiosFH fh = 0;
    REQUIRE(sceFiosFHOpenSync(nullptr, &fh, file.c_str(), badParams) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosFHOpenWithModeSync(nullptr, &fh, file.c_str(), badParams, -1) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(fh == 0 && sceFiosGetAllFHs(nullptr, 0) == 0);

    SceFiosOpenParams reader{};
    reader.openFlags = SCE_FIOS_O_READ;
    REQUIRE(sceFiosFHOpenSync(nullptr, &fh, file.c_str(), &reader) == SCE_FIOS_OK);
    const auto badVectors = reinterpret_cast<const SceFiosBuffer*>(0x10);
    REQUIRE(sceFiosFHReadvSync(nullptr, fh, badVectors, 2) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosFHPreadvSync(nullptr, fh, badVectors, 2, 0) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosFHWritevSync(nullptr, fh, badVectors, 2) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosFHCloseSync(nullptr, fh) == SCE_FIOS_OK);

    REQUIRE(sceFiosDateFromComponents(reinterpret_cast<const SceFiosTm*>(0x10)) == 0);
    REQUIRE(sceFiosInitialize(reinterpret_cast<const SceFiosParams*>(0x10)) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(!sceFiosIsInitialized(nullptr));
    sceFiosUpdateParameters(reinterpret_cast<const SceFiosParams*>(0x10));
}

static void CheckTerminateAndReinit(const std::string& file) {
    sceFiosSuspend();
    const SceFiosOp op = sceFiosFileGetSize(nullptr, file.c_str());
    REQUIRE(op > 0);
    REQUIRE(!sceFiosOpIsDone(op));
    sceFiosTerminate();
    REQUIRE(!sceFiosIsValidHandle(op));

    std::uint32_t params[16] = {};
    params[0] = (sizeof(params) << 1) | 0u;
    REQUIRE(sceFiosInitialize(reinterpret_cast<const SceFiosParams*>(params)) == SCE_FIOS_OK);
    const SceFiosOp reinitOp = sceFiosFileGetSize(nullptr, file.c_str());
    REQUIRE(reinitOp > 0);
    REQUIRE(sceFiosOpWait(reinitOp) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetActualCount(reinitOp) == 10);
    sceFiosOpDelete(reinitOp);
    sceFiosTerminate();
}

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "--overlay-reads") == 0) {
        CheckInitialization();
        CheckOverlayReads();
        sceFiosTerminate();
        std::puts("guest_fios2 overlay reads ok");
        return 0;
    }
    const std::filesystem::path directory = "fios2_probe";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);
    const std::string file = (directory / "data.bin").generic_string();
    {
        std::ofstream out(file, std::ios::binary);
        out << "0123456789";
    }
    if (argc > 1 && std::strcmp(argv[1], "--regression-only") == 0) {
        CheckCallbackThreading(file);
        CheckInlineSelfDeleteAndSyncWait(file);
        CheckInlineWorkTerminateBarrier(file);
        std::filesystem::remove_all(directory);
        std::puts("guest_fios2 regression ok");
        return 0;
    }
    CheckCallbackThreading(file);
    CheckInitialization();
    CheckQueries(directory.generic_string(), file);
    CheckPathCompare();
    CheckOperationLifecycle(file);
    CheckOpBuffer(file);
    CheckOpWaitUntilDelegation(file);
    CheckCallbacks(file);
    CheckNestedCallbacks(file);
    CheckSelfDeleteAndExternalDelete(file);
    CheckOwnSyncWait(file);
    CheckNestedAncestorWait(file);
    CheckDeferredDeleteExternalWaitBarrier(file);
    CheckConcurrentTermination(file);
    CheckInitialization();
    CheckSuspension(file);
    CheckCancelBatchDuringResume(file);
    const bool deleteProgressed = CheckCancelBatchFromAnotherThread(file, CancelBatchAction::Delete, "delete");
    const bool cancelProgressed = CheckCancelBatchFromAnotherThread(file, CancelBatchAction::Cancel, "cancel");
    const bool syncWaitProgressed = CheckCancelBatchFromAnotherThread(file, CancelBatchAction::SyncWait, "sync_wait");
    const bool syncWaitForIOProgressed = CheckCancelBatchFromAnotherThread(file, CancelBatchAction::SyncWaitForIO, "sync_wait_for_io");
    REQUIRE(deleteProgressed && cancelProgressed && syncWaitProgressed && syncWaitForIOProgressed);
    CheckMutations(directory.generic_string());
    CheckPathMutations(directory.generic_string());
    CheckAsyncPathMutations(directory.generic_string());
    CheckAsyncPathBufferReuse(directory.generic_string());
    CheckDirectoryCreateWithModeAnswers(directory.generic_string());
    CheckOpenFlagsAndVectors(directory.generic_string(), file);
    CheckAsyncHandleAnswers(directory.generic_string(), file);
    CheckCacheContainsFileProbe(directory.generic_string(), file);
    CheckAsyncPositionedVectors(directory.generic_string(), file);
    CheckFileHandles(directory.generic_string());
    CheckDirectories(directory.generic_string());
    CheckOverlayResolve(directory.generic_string());
    CheckOverlayUpdates(directory.generic_string());
    CheckOverlayPathOperations(directory.generic_string());
    REQUIRE(sceFiosIOFilterGetInfo(0, nullptr, nullptr) == SCE_FIOS_ERROR_BAD_INDEX);
    CheckDates();
    CheckBadPointers(file);
    CheckInlineSelfDeleteAndSyncWait(file);
    CheckInlineWorkTerminateBarrier(file);
    CheckTerminateAndReinit(file);
    sceFiosTerminate();
    REQUIRE(!sceFiosIsInitialized(nullptr));
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 0);
    std::uint32_t params[16] = {};
    params[0] = sizeof(params) << 1;
    params[6] = 7;
    REQUIRE(sceFiosInitialize(reinterpret_cast<const SceFiosParams*>(params)) == SCE_FIOS_OK);
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 3);
    REQUIRE(sceFiosArchiveSetDecompressorThreadCount(0) == 1);
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 1);
    REQUIRE(sceFiosArchiveSetDecompressorThreadCount(1) == 1);
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 1);
    REQUIRE(sceFiosArchiveSetDecompressorThreadCount(2) == 2);
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 2);
    REQUIRE(sceFiosArchiveSetDecompressorThreadCount(3) == 3);
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 3);
    REQUIRE(sceFiosArchiveSetDecompressorThreadCount(4) == 3);
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 3);
    REQUIRE(sceFiosArchiveSetDecompressorThreadCount(9) == 3);
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 3);
    REQUIRE(sceFiosArchiveSetDecompressorThreadCount(100) == 3);
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 3);
    REQUIRE(sceFiosArchiveSetDecompressorThreadCount(255) == 3);
    REQUIRE(sceFiosArchiveGetDecompressorThreadCount() == 3);
    sceFiosTerminate();
    std::filesystem::remove_all(directory);
    std::puts("guest_fios2 ok");
    return 0;
}
