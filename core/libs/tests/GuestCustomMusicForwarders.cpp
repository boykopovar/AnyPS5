#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "SceTypes.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <limits>
#include <string>
#include <thread>
#include <utility>
#include <stdexcept>

#include "prx/libSceCustomMusicSysCallWrapper/libSceCustomMusicSysCallWrapper.hpp"
#include "prx/libSceAudiodec/libSceAudiodec.hpp"
#include "prx/libSceAudiodecCpu/libSceAudiodecCpu.hpp"
#include "prx/libSceNet/libSceNet.hpp"
#include "prx/libSceNetCtl/libSceNetCtl.hpp"
#include "prx/libkernel/libkernel.hpp"

namespace {

void Require(bool value, unsigned line) {
    if (!value) {
        std::fprintf(stderr, "libSceCustomMusicSysCallWrapper mismatch at line %u\n", line);
        std::abort();
    }
}

void RequireEqual(auto wrapper, auto callee, unsigned line) {
    Require(wrapper == callee, line);
}

template <typename Wrapper, typename Callee, typename... Args>
void RequireSameOutcome(Wrapper wrapper, Callee callee, unsigned line, Args&&... args) {
    std::int64_t wrapper_result = 0;
    std::int64_t callee_result = 0;
    bool wrapper_threw = false;
    bool callee_threw = false;
    try {
        wrapper_result = static_cast<std::int64_t>(wrapper(std::forward<Args>(args)...));
    } catch (const std::exception&) {
        wrapper_threw = true;
    }
    try {
        callee_result = static_cast<std::int64_t>(callee(std::forward<Args>(args)...));
    } catch (const std::exception&) {
        callee_threw = true;
    }
    Require(wrapper_threw == callee_threw && (wrapper_threw || wrapper_result == callee_result), line);
}

struct DetachTarget {
    std::atomic<bool> release{false};
    std::atomic<bool> finished{false};
};

void* APS5_VABI WaitAndFinish(void* opaque) {
    auto* target = static_cast<DetachTarget*>(opaque);
    while (!target->release.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    target->finished.store(true, std::memory_order_release);
    return opaque;
}

void CheckPthreadDetach() {
    Require(sceCustomMusicPthreadDetach(nullptr) == SCE_KERNEL_ERROR_EINVAL, __LINE__);
    Require(sceCustomMusicPthreadDetach(nullptr) == scePthreadDetach(nullptr), __LINE__);

    const auto invalid_thread = reinterpret_cast<Pthread>(0x10);
    Require(sceCustomMusicPthreadDetach(invalid_thread) == SCE_KERNEL_ERROR_ESRCH, __LINE__);
    Require(sceCustomMusicPthreadDetach(invalid_thread) == scePthreadDetach(invalid_thread), __LINE__);

    DetachTarget detached;
    Pthread detached_thread = nullptr;
    Require(scePthreadCreate(&detached_thread, nullptr, WaitAndFinish, &detached, "music-detach") == 0 && detached_thread != nullptr, __LINE__);
    Require(sceCustomMusicPthreadDetach(detached_thread) == 0, __LINE__);
    Require(sceCustomMusicPthreadDetach(detached_thread) == SCE_KERNEL_ERROR_EINVAL, __LINE__);
    Require(scePthreadDetach(detached_thread) == SCE_KERNEL_ERROR_EINVAL, __LINE__);
    Require(scePthreadJoin(detached_thread, nullptr) == SCE_KERNEL_ERROR_EINVAL, __LINE__);
    detached.release.store(true, std::memory_order_release);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!detached.finished.load(std::memory_order_acquire)) {
        Require(std::chrono::steady_clock::now() < deadline, __LINE__);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    DetachTarget joined;
    joined.release.store(true, std::memory_order_release);
    Pthread joined_thread = nullptr;
    Require(scePthreadCreate(&joined_thread, nullptr, WaitAndFinish, &joined, "music-joined") == 0 && joined_thread != nullptr, __LINE__);
    void* join_result = nullptr;
    Require(scePthreadJoin(joined_thread, &join_result) == 0 && join_result == &joined, __LINE__);
    Require(sceCustomMusicPthreadDetach(joined_thread) == SCE_KERNEL_ERROR_ESRCH, __LINE__);
    Require(sceCustomMusicPthreadDetach(joined_thread) == scePthreadDetach(joined_thread), __LINE__);
}

}

static void CheckRemainingForwarders() {
    {
        PthreadAttr wrapper_attr = nullptr;
        PthreadAttr callee_attr = nullptr;
        Require(sceCustomMusicPthreadAttrInit(&wrapper_attr) == scePthreadAttrInit(&callee_attr), __LINE__);
        Require(wrapper_attr != nullptr && callee_attr != nullptr, __LINE__);
        Require(sceCustomMusicPthreadAttrDestroy(&wrapper_attr) == scePthreadAttrDestroy(&callee_attr), __LINE__);
        Require(wrapper_attr == nullptr && callee_attr == nullptr, __LINE__);
        RequireSameOutcome(sceCustomMusicPthreadAttrInit, scePthreadAttrInit, __LINE__, static_cast<PthreadAttr*>(nullptr));
        RequireSameOutcome(sceCustomMusicPthreadAttrDestroy, scePthreadAttrDestroy, __LINE__, static_cast<PthreadAttr*>(nullptr));
    }
    {
        PthreadMutex wrapper_mutex = nullptr;
        PthreadMutex callee_mutex = nullptr;
        Require(sceCustomMusicPthreadMutexInit(&wrapper_mutex, nullptr, nullptr) == scePthreadMutexInit(&callee_mutex, nullptr, nullptr), __LINE__);
        Require(wrapper_mutex != nullptr && callee_mutex != nullptr, __LINE__);
        const PthreadMutex initialized_wrapper_mutex = wrapper_mutex;
        const PthreadMutex initialized_callee_mutex = callee_mutex;
        Require(sceCustomMusicPthreadMutexDestroy(&wrapper_mutex) == scePthreadMutexDestroy(&callee_mutex), __LINE__);
        Require(wrapper_mutex != initialized_wrapper_mutex && callee_mutex != initialized_callee_mutex, __LINE__);
        Require(wrapper_mutex == callee_mutex, __LINE__);
        PthreadCond wrapper_cond = nullptr;
        PthreadCond callee_cond = nullptr;
        Require(sceCustomMusicPthreadCondInit(&wrapper_cond, nullptr, nullptr) == scePthreadCondInit(&callee_cond, nullptr, nullptr), __LINE__);
        Require(wrapper_cond != nullptr && callee_cond != nullptr, __LINE__);
        const PthreadCond initialized_wrapper_cond = wrapper_cond;
        const PthreadCond initialized_callee_cond = callee_cond;
        Require(sceCustomMusicPthreadCondDestroy(&wrapper_cond) == scePthreadCondDestroy(&callee_cond), __LINE__);
        Require(wrapper_cond != initialized_wrapper_cond && callee_cond != initialized_callee_cond, __LINE__);
        Require(wrapper_cond == callee_cond, __LINE__);
        RequireSameOutcome(sceCustomMusicPthreadMutexInit, scePthreadMutexInit, __LINE__, static_cast<PthreadMutex*>(nullptr), static_cast<const PthreadMutexattr*>(nullptr), static_cast<const char*>(nullptr));
        RequireSameOutcome(sceCustomMusicPthreadCondInit, scePthreadCondInit, __LINE__, static_cast<PthreadCond*>(nullptr), static_cast<const PthreadCondattr*>(nullptr), static_cast<const char*>(nullptr));
    }
    {
        std::array<char, 46> wrapper_point {};
        std::array<char, 46> callee_point {};
        Require(sceCustomMusicNetInetPton(2, "192.0.2.5", wrapper_point.data()) == sceNetInetPton(2, "192.0.2.5", callee_point.data()), __LINE__);
        Require(std::memcmp(wrapper_point.data(), callee_point.data(), 4) == 0, __LINE__);
        Require(sceCustomMusicNetInetPton(2, "999.0.0.1", wrapper_point.data()) == sceNetInetPton(2, "999.0.0.1", callee_point.data()), __LINE__);
        RequireSameOutcome(sceCustomMusicNetInetPton, sceNetInetPton, __LINE__, 2, static_cast<const char*>(nullptr), wrapper_point.data());
    }
    {
        const int missing_resolver = sceNetResolverDestroy(-1);
        const int wrapper_resolver = sceCustomMusicNetResolverCreate(nullptr, 0, 0);
        const int callee_resolver = sceNetResolverCreate(nullptr, 0, 0);
        Require(wrapper_resolver >= 0 && callee_resolver >= 0, __LINE__);
        Require(sceCustomMusicNetResolverDestroy(wrapper_resolver) == 0, __LINE__);
        Require(sceNetResolverDestroy(callee_resolver) == 0, __LINE__);
        Require(sceNetResolverDestroy(wrapper_resolver) == missing_resolver, __LINE__);
        Require(sceNetResolverDestroy(callee_resolver) == missing_resolver, __LINE__);
    }
    RequireSameOutcome(sceCustomMusicNetListen, sceNetListen, __LINE__, -1, 0);
    RequireSameOutcome(sceCustomMusicNetSend, sceNetSend, __LINE__, -1, static_cast<const void*>(nullptr), std::size_t{0}, 0);
    RequireSameOutcome(sceCustomMusicNetSetsockopt, sceNetSetsockopt, __LINE__, -1, 0, 0, static_cast<const void*>(nullptr), 0U);
    RequireSameOutcome(sceCustomMusicNetSocketClose, sceNetSocketClose, __LINE__, -1);
    RequireSameOutcome(sceCustomMusicNetResolverAbort, sceNetResolverAbort, __LINE__, -1, 0);
    RequireSameOutcome(sceCustomMusicNetResolverDestroy, sceNetResolverDestroy, __LINE__, -1);
    RequireSameOutcome(sceCustomMusicFileClose, sceKernelClose, __LINE__, -1);
    RequireSameOutcome(sceCustomMusicAudiodecDecode, sceAudiodecDecode, __LINE__, -1, static_cast<AudiodecCtrl*>(nullptr));
}

struct PthreadCreatePayload {
    std::uint32_t magic;
    Pthread self;
    std::array<char, 64> observedName;
};

static void* APS5_VABI PthreadCreateEntry(void* arg) {
    auto* payload = static_cast<PthreadCreatePayload*>(arg);
    payload->self = scePthreadSelf();
    payload->observedName.fill('\0');
    if (scePthreadGetname(payload->self, payload->observedName.data()) != 0) {
        return nullptr;
    }
    payload->magic ^= 0x5A5A1234u;
    return arg;
}

static void CheckPthreadCreateForwarder() {
    RequireSameOutcome(sceCustomMusicPthreadCreate, scePthreadCreate, __LINE__, static_cast<Pthread*>(nullptr), static_cast<const PthreadAttr*>(nullptr), PthreadCreateEntry, nullptr, "null-thread");
    {
        Pthread dummy = nullptr;
        RequireSameOutcome(sceCustomMusicPthreadCreate, scePthreadCreate, __LINE__, &dummy, static_cast<const PthreadAttr*>(nullptr), static_cast<PthreadEntry>(nullptr), nullptr, "null-entry");
        Require(dummy == nullptr, __LINE__);
    }
    Require(sceCustomMusicPthreadCreate(reinterpret_cast<Pthread*>(0x10), nullptr, PthreadCreateEntry, nullptr, "bad-out") == SCE_KERNEL_ERROR_EFAULT, __LINE__);
    RequireSameOutcome(sceCustomMusicPthreadCreate, scePthreadCreate, __LINE__, reinterpret_cast<Pthread*>(0x10), static_cast<const PthreadAttr*>(nullptr), PthreadCreateEntry, nullptr, "bad-out");

    const Pthread sentinel = reinterpret_cast<Pthread>(static_cast<std::uintptr_t>(1));
    {
        Pthread wrapperThread = sentinel;
        Pthread calleeThread = sentinel;
        Require(sceCustomMusicPthreadCreate(&wrapperThread, reinterpret_cast<const PthreadAttr*>(0x10), PthreadCreateEntry, nullptr, nullptr) == SCE_KERNEL_ERROR_EFAULT, __LINE__);
        Require(scePthreadCreate(&calleeThread, reinterpret_cast<const PthreadAttr*>(0x10), PthreadCreateEntry, nullptr, nullptr) == SCE_KERNEL_ERROR_EFAULT, __LINE__);
        Require(wrapperThread == sentinel && calleeThread == sentinel, __LINE__);
    }
    {
        Pthread wrapperThread = sentinel;
        Pthread calleeThread = sentinel;
        Require(sceCustomMusicPthreadCreate(&wrapperThread, nullptr, PthreadCreateEntry, nullptr, reinterpret_cast<const char*>(0x10)) == SCE_KERNEL_ERROR_EFAULT, __LINE__);
        Require(scePthreadCreate(&calleeThread, nullptr, PthreadCreateEntry, nullptr, reinterpret_cast<const char*>(0x10)) == SCE_KERNEL_ERROR_EFAULT, __LINE__);
        Require(wrapperThread == nullptr && calleeThread == nullptr, __LINE__);
    }
    {
        const std::string overlongName(32, 'x');
        Pthread wrapperThread = sentinel;
        Pthread calleeThread = sentinel;
        Require(sceCustomMusicPthreadCreate(&wrapperThread, nullptr, PthreadCreateEntry, nullptr, overlongName.c_str()) == SCE_KERNEL_ERROR_ENAMETOOLONG, __LINE__);
        Require(scePthreadCreate(&calleeThread, nullptr, PthreadCreateEntry, nullptr, overlongName.c_str()) == SCE_KERNEL_ERROR_ENAMETOOLONG, __LINE__);
        Require(wrapperThread == nullptr && calleeThread == nullptr, __LINE__);
    }
    {
        const std::string maxName(31, 'm');
        PthreadCreatePayload payload{0x12345678u, nullptr, {}};
        Pthread thread = nullptr;
        Require(sceCustomMusicPthreadCreate(&thread, nullptr, PthreadCreateEntry, &payload, maxName.c_str()) == 0, __LINE__);
        Require(thread != nullptr, __LINE__);
        void* retval = nullptr;
        Require(sceCustomMusicPthreadJoin(thread, &retval) == 0, __LINE__);
        Require(retval == &payload, __LINE__);
        Require(payload.self == thread, __LINE__);
        Require(payload.magic == (0x12345678u ^ 0x5A5A1234u), __LINE__);
        Require(std::strcmp(payload.observedName.data(), maxName.c_str()) == 0, __LINE__);
    }
    {
        PthreadAttr attr = nullptr;
        Require(sceCustomMusicPthreadAttrInit(&attr) == 0 && attr != nullptr, __LINE__);
        Require(scePthreadAttrSetstacksize(&attr, 65536) == 0, __LINE__);
        PthreadCreatePayload attrPayload{0xCAFEBABEu, nullptr, {}};
        Pthread attrThread = nullptr;
        Require(sceCustomMusicPthreadCreate(&attrThread, &attr, PthreadCreateEntry, &attrPayload, nullptr) == 0, __LINE__);
        Require(attrThread != nullptr, __LINE__);
        void* attrRetval = nullptr;
        Require(scePthreadJoin(attrThread, &attrRetval) == 0, __LINE__);
        Require(attrRetval == &attrPayload, __LINE__);
        Require(attrPayload.self == attrThread, __LINE__);
        Require(attrPayload.magic == (0xCAFEBABEu ^ 0x5A5A1234u), __LINE__);
        Require(attrPayload.observedName[0] == '\0', __LINE__);
        Require(sceCustomMusicPthreadAttrDestroy(&attr) == 0, __LINE__);
    }
}

#define RequireEq(a, b) RequireEqual(a, b, __LINE__)

int main() {
    CheckRemainingForwarders();
    CheckPthreadCreateForwarder();
    KernelTimeval wrapper_tv {};
    KernelTimeval callee_tv {};
    RequireEq(sceCustomMusicAudiodecClearContext(1), sceAudiodecClearContext(1));
    RequireEq(sceCustomMusicAudiodecClearContext(0), sceAudiodecClearContext(0));
    {
        const auto root = std::filesystem::temp_directory_path() / "anyps5-custom-music-forwarder-open";
        std::filesystem::remove_all(root);
        Require(std::filesystem::create_directories(root), __LINE__);
        AddPathAlias_nid_no_patch("custom-music-forwarder-open", std::filesystem::absolute(root).string().c_str());
        const char* const fresh = "/custom-music-forwarder-open/suppressed";
        const int suppressed = sceCustomMusicFileOpenRead(fresh, SCE_KERNEL_O_CREAT | SCE_KERNEL_O_RDWR, 0600);
        Require(suppressed < 0, __LINE__);
        Require(!std::filesystem::exists(root / "suppressed"), __LINE__);
        const int created = sceKernelOpen(fresh, SCE_KERNEL_O_CREAT | SCE_KERNEL_O_RDWR, 0600);
        Require(created >= 0, __LINE__);
        Require(std::filesystem::exists(root / "suppressed"), __LINE__);
        Require(sceKernelClose(created) == 0, __LINE__);
        const char* const present = "/custom-music-forwarder-open/suppressed";
        const int byWrapper = sceCustomMusicFileOpenRead(present, SCE_KERNEL_O_WRONLY, 0);
        const int byWrapperOtherMode = sceCustomMusicFileOpenRead(present, SCE_KERNEL_O_WRONLY, 0777);
        Require(byWrapper >= 0 && byWrapperOtherMode >= 0, __LINE__);
        Require(sceKernelClose(byWrapper) == 0 && sceKernelClose(byWrapperOtherMode) == 0, __LINE__);
        Require(sceCustomMusicFileOpenRead(present, SCE_KERNEL_O_CREAT | SCE_KERNEL_O_WRONLY, 0600) >= 0, __LINE__);
        Require(sceKernelClose(sceCustomMusicFileOpenRead(present, 0, 0555)) == 0, __LINE__);
    }
    {
        const auto root = std::filesystem::temp_directory_path() / "anyps5-custom-music-forwarder-lseek";
        std::filesystem::remove_all(root);
        Require(std::filesystem::create_directories(root), __LINE__);
        AddPathAlias_nid_no_patch("custom-music-forwarder-lseek", std::filesystem::absolute(root).string().c_str());
        const char* const path = "/custom-music-forwarder-lseek/sample.bin";
        const int writer = sceKernelOpen(path, SCE_KERNEL_O_CREAT | SCE_KERNEL_O_TRUNC | SCE_KERNEL_O_RDWR, 0600);
        Require(writer >= 0, __LINE__);
        constexpr char payload[] = "0123456789";
        Require(sceKernelWrite(writer, payload, 10) == 10, __LINE__);
        Require(sceKernelClose(writer) == 0, __LINE__);
        const int wrapper_fd = sceCustomMusicFileOpenRead(path, 0, 0555);
        const int callee_fd = sceKernelOpen(path, SCE_KERNEL_O_RDONLY, 0555);
        Require(wrapper_fd >= 0 && callee_fd >= 0, __LINE__);
        Require(sceCustomMusicFileLseek(wrapper_fd, 4, SEEK_SET) == 4, __LINE__);
        Require(sceKernelLseek(callee_fd, 4, SEEK_SET) == 4, __LINE__);
        char ch = 0;
        Require(sceCustomMusicFileRead(wrapper_fd, &ch, 1) == 1 && ch == '4', __LINE__);
        Require(sceKernelRead(callee_fd, &ch, 1) == 1 && ch == '4', __LINE__);
        Require(sceCustomMusicFileLseek(wrapper_fd, 2, SEEK_CUR) == 7, __LINE__);
        Require(sceKernelLseek(callee_fd, 2, SEEK_CUR) == 7, __LINE__);
        Require(sceCustomMusicFileLseek(wrapper_fd, -3, SEEK_CUR) == 4, __LINE__);
        Require(sceKernelLseek(callee_fd, -3, SEEK_CUR) == 4, __LINE__);
        Require(sceCustomMusicFileLseek(wrapper_fd, 0, SEEK_END) == 10, __LINE__);
        Require(sceKernelLseek(callee_fd, 0, SEEK_END) == 10, __LINE__);
        Require(sceCustomMusicFileLseek(wrapper_fd, -2, SEEK_END) == 8, __LINE__);
        Require(sceKernelLseek(callee_fd, -2, SEEK_END) == 8, __LINE__);
        char tail[2] {};
        Require(sceCustomMusicFileRead(wrapper_fd, tail, sizeof(tail)) == 2 && tail[0] == '8' && tail[1] == '9', __LINE__);
        const std::int64_t invalid_offset = sceCustomMusicFileLseek(wrapper_fd, -1, SEEK_SET);
        Require(invalid_offset < 0 && invalid_offset == sceKernelLseek(callee_fd, -1, SEEK_SET), __LINE__);
        const std::int64_t invalid_cur = sceCustomMusicFileLseek(wrapper_fd, -11, SEEK_CUR);
        Require(invalid_cur < 0 && invalid_cur == sceKernelLseek(callee_fd, -11, SEEK_CUR), __LINE__);
        const std::int64_t invalid_whence_neg = sceCustomMusicFileLseek(wrapper_fd, 0, -1);
        Require(invalid_whence_neg < 0 && invalid_whence_neg == sceKernelLseek(callee_fd, 0, -1), __LINE__);
        const std::int64_t invalid_whence_high = sceCustomMusicFileLseek(wrapper_fd, 0, 99);
        Require(invalid_whence_high < 0 && invalid_whence_high == sceKernelLseek(callee_fd, 0, 99), __LINE__);
        const std::int64_t invalid_fd = sceCustomMusicFileLseek(-1, 0, SEEK_SET);
        Require(invalid_fd < 0 && invalid_fd == sceKernelLseek(-1, 0, SEEK_SET), __LINE__);
        Require(sceKernelClose(wrapper_fd) == 0 && sceKernelClose(callee_fd) == 0, __LINE__);
        RemovePathAlias_nid_no_patch("custom-music-forwarder-lseek");
        std::filesystem::remove_all(root);
    }
    Require(sceCustomMusicKernelGettimeofday(&wrapper_tv) == sceKernelGettimeofday(&callee_tv), __LINE__);
    RequireEq(sceCustomMusicKernelGettimeofday(nullptr), sceKernelGettimeofday(nullptr));
    const int pool_a = sceCustomMusicNetPoolCreate("anyps5-music-pool", 0, 0);
    const int pool_b = sceNetPoolCreate("anyps5-music-pool", 0, 0);
    Require((pool_a < 0) == (pool_b < 0) && (pool_a < 0 ? pool_a == pool_b : true), __LINE__);
    {
        const int valid_pool = sceCustomMusicNetPoolCreate("anyps5-music-pool-destroy", 0x1000, 0);
        Require(valid_pool > 0, __LINE__);
        Require(sceCustomMusicNetPoolDestroy(valid_pool) == 0, __LINE__);
        *sceCustomMusicNetErrnoLoc() = 33;
        Require(sceCustomMusicNetPoolDestroy(valid_pool) < 0 && *sceCustomMusicNetErrnoLoc() == 9, __LINE__);
        *sceNetErrnoLoc() = 33;
        Require(sceNetPoolDestroy(valid_pool) < 0 && *sceNetErrnoLoc() == 9, __LINE__);
        const int net_pool = sceNetPoolCreate("anyps5-net-pool-destroy", 0x1000, 0);
        Require(net_pool > 0 && net_pool != valid_pool, __LINE__);
        Require(sceCustomMusicNetPoolDestroy(net_pool) == 0, __LINE__);
        for (const int invalid_id : {0, -1, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()}) {
            *sceCustomMusicNetErrnoLoc() = 33;
            const int wrapper_result = sceCustomMusicNetPoolDestroy(invalid_id);
            const int wrapper_errno = *sceCustomMusicNetErrnoLoc();
            *sceNetErrnoLoc() = 33;
            const int callee_result = sceNetPoolDestroy(invalid_id);
            const int callee_errno = *sceNetErrnoLoc();
            Require(wrapper_result < 0 && wrapper_result == callee_result, __LINE__);
            Require(wrapper_errno == 9 && wrapper_errno == callee_errno, __LINE__);
        }
    }
    {
        bool wrapper_threw = false;
        bool callee_threw = false;
        try { sceCustomMusicPthreadMutexLock(nullptr); } catch (const std::invalid_argument&) { wrapper_threw = true; }
        try { scePthreadMutexLock(nullptr); } catch (const std::invalid_argument&) { callee_threw = true; }
        Require(wrapper_threw && callee_threw, __LINE__);
    }
    {
        Pthread wrapper_self = sceCustomMusicPthreadSelf();
        Pthread callee_self = scePthreadSelf();
        Require(wrapper_self != nullptr && callee_self != nullptr && wrapper_self == callee_self, __LINE__);
    }
    sceCustomMusicPthreadYield();
    scePthreadYield();
    Require(sceCustomMusicNetCtlInit() == sceNetCtlInit(), __LINE__);
    sceCustomMusicNetCtlTerm();
    RequireSameOutcome(sceCustomMusicNetShutdown, sceNetShutdown, __LINE__, -1, 0);
    RequireSameOutcome(sceCustomMusicNetSocketAbort, sceNetSocketAbort, __LINE__, -1, 0);
    RequireSameOutcome(sceCustomMusicAudiodecDeleteDecoder, sceAudiodecDeleteDecoder, __LINE__, -1);
    RequireSameOutcome(sceCustomMusicAudiodecCpuDecode, sceAudiodecCpuDecode, __LINE__, nullptr, nullptr, 0);
    RequireSameOutcome(sceCustomMusicKernelNanosleep, sceKernelNanosleep, __LINE__, nullptr, nullptr);
    {
        const Pthread self = scePthreadSelf();
        Require(self != nullptr, __LINE__);
        int saved = 0;
        Require(scePthreadGetprio(self, &saved) == 0, __LINE__);
        Require(sceCustomMusicPthreadSetprio(self, 2) == 0, __LINE__);
        int applied = 0;
        Require(scePthreadGetprio(self, &applied) == 0 && applied == 256, __LINE__);
        Require(scePthreadSetprio(self, 2) < 0, __LINE__);
        const int belowRange = sceCustomMusicPthreadSetprio(self, 1);
        Require(belowRange < 0 && belowRange == scePthreadSetprio(self, 255), __LINE__);
        const int aboveRange = sceCustomMusicPthreadSetprio(self, 514);
        Require(aboveRange < 0 && aboveRange == scePthreadSetprio(self, 768), __LINE__);
        const int atEdge = sceCustomMusicPthreadSetprio(self, 0x7FFFFFFF - 254);
        Require(atEdge < 0 && atEdge == scePthreadSetprio(self, 0x7FFFFFFF), __LINE__);
        const int wrappingMax = sceCustomMusicPthreadSetprio(self, 0x7FFFFFFF);
        const int wrappingMaxArg = static_cast<int>(static_cast<std::uint32_t>(0x7FFFFFFF) + 254u);
        Require(wrappingMax < 0 && wrappingMax == scePthreadSetprio(self, wrappingMaxArg), __LINE__);
        const int wrappingMin = sceCustomMusicPthreadSetprio(self, static_cast<int>(0x80000000u));
        const int wrappingMinArg = static_cast<int>(static_cast<std::uint32_t>(0x80000000u) + 254u);
        Require(wrappingMin < 0 && wrappingMin == scePthreadSetprio(self, wrappingMinArg), __LINE__);
        Require(scePthreadSetprio(self, saved) == 0, __LINE__);
    }
    Require(sceCustomMusicNetCtlInit() == 0, __LINE__);
    {
        const unsigned char address[4] = {192, 0, 2, 5};
        std::array<char, 46> wrapper_text {};
        std::array<char, 46> callee_text {};
        Require(sceCustomMusicNetInetNtop(2, address, wrapper_text.data(), static_cast<std::uint32_t>(wrapper_text.size())) == wrapper_text.data(), __LINE__);
        Require(sceNetInetNtop(2, address, callee_text.data(), static_cast<std::uint32_t>(callee_text.size())) == callee_text.data(), __LINE__);
        Require(std::strcmp(wrapper_text.data(), "192.0.2.5") == 0, __LINE__);
        Require(std::strcmp(wrapper_text.data(), callee_text.data()) == 0, __LINE__);
        Require(sceCustomMusicNetInetNtop(2, address, wrapper_text.data(), 3) == nullptr, __LINE__);
        Require(sceCustomMusicNetInetNtop(2, nullptr, wrapper_text.data(), static_cast<std::uint32_t>(wrapper_text.size())) == nullptr, __LINE__);
    }
    Require(sceCustomMusicNetErrnoLoc() == sceNetErrnoLoc(), __LINE__);
    Require(sceCustomMusicNetErrnoLoc() != nullptr, __LINE__);
    RequireSameOutcome(sceCustomMusicNetBind, sceNetBind_nid_postfix, __LINE__, -1, static_cast<const void*>(nullptr), 0U);
    {
        std::array<std::uint8_t, 16> scratchAddr {};
        RequireSameOutcome(sceCustomMusicNetAccept, sceNetAccept, __LINE__, -1, static_cast<void*>(nullptr), static_cast<std::uint32_t*>(nullptr));
        RequireSameOutcome(sceCustomMusicNetAccept, sceNetAccept, __LINE__, -1, static_cast<void*>(scratchAddr.data()), static_cast<std::uint32_t*>(nullptr));
        Require(sceCustomMusicNetAccept(-1, nullptr, nullptr) < 0, __LINE__);
        Require(sceCustomMusicNetAccept(-1, scratchAddr.data(), nullptr) < 0, __LINE__);

        const int listener = sceNetSocket(nullptr, 2, 1, 6);
        Require(listener >= 0, __LINE__);
        RequireSameOutcome(sceCustomMusicNetAccept, sceNetAccept, __LINE__, listener, static_cast<void*>(nullptr), static_cast<std::uint32_t*>(nullptr));

        std::array<std::uint8_t, 16> bindAddr {};
        bindAddr[0] = 16;
        bindAddr[1] = 2;
        bindAddr[4] = 127;
        bindAddr[7] = 1;
        Require(sceNetBind_nid_postfix(listener, bindAddr.data(), static_cast<std::uint32_t>(bindAddr.size())) == 0, __LINE__);
        Require(sceNetListen(listener, 2) == 0, __LINE__);

        std::array<std::uint8_t, 16> boundAddr {};
        std::uint32_t boundSize = static_cast<std::uint32_t>(boundAddr.size());
        Require(sceNetGetsockname(listener, boundAddr.data(), &boundSize) == 0 && boundSize == 16, __LINE__);

        const int client1 = sceNetSocket(nullptr, 2, 1, 6);
        Require(client1 >= 0, __LINE__);
        Require(sceNetConnect(client1, boundAddr.data(), boundSize) == 0, __LINE__);

        std::array<std::uint8_t, 16> peerAddr {};
        std::uint32_t peerLen = static_cast<std::uint32_t>(peerAddr.size());
        const int accepted1 = sceCustomMusicNetAccept(listener, peerAddr.data(), &peerLen);
        Require(accepted1 >= 0, __LINE__);
        Require(peerLen == 16, __LINE__);
        Require(peerAddr[1] == 2 && peerAddr[4] == 127 && peerAddr[5] == 0 && peerAddr[6] == 0 && peerAddr[7] == 1, __LINE__);

        const char ping[] = "ok";
        char pong[sizeof(ping)] {};
        Require(sceNetSend(client1, ping, sizeof(ping), 0) == sizeof(ping), __LINE__);
        Require(sceNetRecv(accepted1, pong, sizeof(pong), 0) == sizeof(ping), __LINE__);
        Require(std::strcmp(pong, ping) == 0, __LINE__);

        const int client2 = sceNetSocket(nullptr, 2, 1, 6);
        Require(client2 >= 0, __LINE__);
        Require(sceNetConnect(client2, boundAddr.data(), boundSize) == 0, __LINE__);
        const int accepted2 = sceCustomMusicNetAccept(listener, nullptr, nullptr);
        Require(accepted2 >= 0, __LINE__);

        Require(sceCustomMusicNetAccept(listener, scratchAddr.data(), nullptr) < 0, __LINE__);
        Require(sceCustomMusicNetAccept(client1, nullptr, nullptr) < 0, __LINE__);

        Require(sceNetSocketClose(accepted2) == 0, __LINE__);
        Require(sceNetSocketClose(client2) == 0, __LINE__);
        Require(sceNetSocketClose(accepted1) == 0, __LINE__);
        Require(sceNetSocketClose(client1) == 0, __LINE__);
        Require(sceNetSocketClose(listener) == 0, __LINE__);
    }
    RequireSameOutcome(sceCustomMusicSelect, select_nid_postfix, __LINE__, -1, static_cast<void*>(nullptr), static_cast<void*>(nullptr), static_cast<void*>(nullptr), static_cast<const void*>(nullptr));
    {
        const Pthread self = sceCustomMusicPthreadSelf();
        Require(self != nullptr, __LINE__);
        PthreadAttr wrapper_attr = nullptr;
        PthreadAttr callee_attr = nullptr;
        Require(scePthreadAttrInit(&wrapper_attr) == 0 && wrapper_attr != nullptr, __LINE__);
        Require(scePthreadAttrInit(&callee_attr) == 0 && callee_attr != nullptr, __LINE__);
        Require(scePthreadAttrSetstacksize(&wrapper_attr, 65536) == 0, __LINE__);
        Require(scePthreadAttrSetguardsize(&wrapper_attr, 8192) == 0, __LINE__);
        Require(sceCustomMusicPthreadAttrGet(self, &wrapper_attr) == 0, __LINE__);
        Require(scePthreadAttrGet(self, &callee_attr) == 0, __LINE__);
        std::size_t wrapper_stack = 0;
        std::size_t callee_stack = 0;
        std::size_t wrapper_guard = 0;
        std::size_t callee_guard = 0;
        int wrapper_detach = -1;
        int callee_detach = -1;
        int wrapper_policy = -1;
        int callee_policy = -1;
        int wrapper_inherit = -1;
        int callee_inherit = -1;
        KernelSchedParam wrapper_sched {};
        KernelSchedParam callee_sched {};
        void* wrapper_addr = nullptr;
        void* callee_addr = nullptr;
        Require(scePthreadAttrGetstacksize(&wrapper_attr, &wrapper_stack) == 0 && scePthreadAttrGetstacksize(&callee_attr, &callee_stack) == 0 && wrapper_stack == callee_stack, __LINE__);
        Require(scePthreadAttrGetguardsize(&wrapper_attr, &wrapper_guard) == 0 && scePthreadAttrGetguardsize(&callee_attr, &callee_guard) == 0 && wrapper_guard == callee_guard, __LINE__);
        Require(scePthreadAttrGetdetachstate(&wrapper_attr, &wrapper_detach) == 0 && scePthreadAttrGetdetachstate(&callee_attr, &callee_detach) == 0 && wrapper_detach == callee_detach, __LINE__);
        Require(scePthreadAttrGetschedpolicy(&wrapper_attr, &wrapper_policy) == 0 && scePthreadAttrGetschedpolicy(&callee_attr, &callee_policy) == 0 && wrapper_policy == callee_policy, __LINE__);
        Require(scePthreadAttrGetinheritsched(&wrapper_attr, &wrapper_inherit) == 0 && scePthreadAttrGetinheritsched(&callee_attr, &callee_inherit) == 0 && wrapper_inherit == callee_inherit, __LINE__);
        Require(scePthreadAttrGetschedparam(&wrapper_attr, &wrapper_sched) == 0 && scePthreadAttrGetschedparam(&callee_attr, &callee_sched) == 0 && wrapper_sched.sched_priority == callee_sched.sched_priority, __LINE__);
        Require(scePthreadAttrGetstackaddr(&wrapper_attr, &wrapper_addr) == 0 && scePthreadAttrGetstackaddr(&callee_attr, &callee_addr) == 0 && wrapper_addr == callee_addr, __LINE__);
        const int null_attr_err = sceCustomMusicPthreadAttrGet(self, nullptr);
        Require(null_attr_err < 0 && null_attr_err == scePthreadAttrGet(self, nullptr), __LINE__);
        PthreadAttr uninit_attr = nullptr;
        const int uninit_attr_err = sceCustomMusicPthreadAttrGet(self, &uninit_attr);
        Require(uninit_attr_err < 0 && uninit_attr_err == scePthreadAttrGet(self, &uninit_attr), __LINE__);
        const int null_thread_err = sceCustomMusicPthreadAttrGet(nullptr, &wrapper_attr);
        Require(null_thread_err < 0 && null_thread_err == scePthreadAttrGet(nullptr, &callee_attr), __LINE__);
        const int bad_attr_err = sceCustomMusicPthreadAttrGet(nullptr, reinterpret_cast<PthreadAttr*>(0x10));
        Require(bad_attr_err < 0 && bad_attr_err == scePthreadAttrGet(nullptr, reinterpret_cast<PthreadAttr*>(0x10)), __LINE__);
        Require(scePthreadAttrDestroy(&wrapper_attr) == 0 && scePthreadAttrDestroy(&callee_attr) == 0, __LINE__);
    }
    {
        const int missing_socket = sceNetSocketClose(-1);
        const int wrapper_tcp = sceCustomMusicNetSocket("anyps5-music-tcp", 2, 1, 0);
        const int callee_tcp = sceNetSocket("anyps5-music-tcp", 2, 1, 0);
        Require(wrapper_tcp >= 0 && callee_tcp >= 0 && wrapper_tcp != callee_tcp, __LINE__);
        Require(sceCustomMusicNetSocketClose(wrapper_tcp) == 0, __LINE__);
        Require(sceNetSocketClose(callee_tcp) == 0, __LINE__);
        Require(sceNetSocketClose(wrapper_tcp) == missing_socket, __LINE__);
        Require(sceNetSocketClose(callee_tcp) == missing_socket, __LINE__);

        const int wrapper_udp = sceCustomMusicNetSocket(nullptr, 2, 2, 0);
        const int callee_udp = sceNetSocket(nullptr, 2, 2, 0);
        Require(wrapper_udp >= 0 && callee_udp >= 0 && wrapper_udp != callee_udp, __LINE__);
        Require(sceNetSocketClose(wrapper_udp) == 0, __LINE__);
        Require(sceNetSocketClose(callee_udp) == 0, __LINE__);

        int* const net_errno = sceCustomMusicNetErrnoLoc();
        Require(net_errno != nullptr, __LINE__);
        auto check_socket_error = [&](const char* name, int family, int type, int protocol, unsigned line) {
            *net_errno = 0;
            const int wrapper_ret = sceCustomMusicNetSocket(name, family, type, protocol);
            const int wrapper_err = *net_errno;
            *net_errno = 0;
            const int callee_ret = sceNetSocket(name, family, type, protocol);
            const int callee_err = *net_errno;
            Require(wrapper_ret < 0 && wrapper_ret == callee_ret, line);
            Require(wrapper_err > 0 && wrapper_err == callee_err, line);
            return wrapper_ret;
        };
        const int bad_family_ret = check_socket_error("bad-family", -1, 1, 0, __LINE__);
        const int bad_type_ret = check_socket_error("bad-type", 2, 99, 0, __LINE__);
        const int zero_type_ret = check_socket_error("zero-type", 2, 0, 0, __LINE__);
        const int p2p_proto_ret = check_socket_error("p2p-bad-proto", 2, 6, 17, __LINE__);
        Require(bad_family_ret != bad_type_ret && bad_type_ret != zero_type_ret && p2p_proto_ret == zero_type_ret, __LINE__);
    }
    {
        constexpr std::uint32_t codecMp3 = 2;
        constexpr std::uint32_t codecM4aac = 3;
        constexpr std::int32_t errorInvalidType = static_cast<std::int32_t>(0x807F0001);
        constexpr std::int32_t errorArg = static_cast<std::int32_t>(0x807F0002);
        constexpr std::int32_t errorInvalidParamSize = static_cast<std::int32_t>(0x807F0004);
        constexpr std::int32_t errorInvalidCtrlPointer = static_cast<std::int32_t>(0x807F0008);
        constexpr std::int32_t errorInvalidParamPointer = static_cast<std::int32_t>(0x807F0009);
        constexpr std::int32_t errorInvalidBsiInfoPointer = static_cast<std::int32_t>(0x807F000A);

        AudiodecParamMp3 mp3Param {sizeof(AudiodecParamMp3), 1};
        AudiodecMp3Info mp3Info {};
        mp3Info.ui_size = sizeof(mp3Info);
        AudiodecCtrl mp3Ctrl {&mp3Param, &mp3Info, nullptr, nullptr};

        Require(sceCustomMusicAudiodecCreateDecoder(nullptr, codecMp3) == errorInvalidCtrlPointer, __LINE__);
        RequireSameOutcome(sceCustomMusicAudiodecCreateDecoder, sceAudiodecCreateDecoder, __LINE__, nullptr, codecMp3);
        Require(sceCustomMusicAudiodecCreateDecoder(&mp3Ctrl, 0) == errorInvalidType, __LINE__);
        RequireSameOutcome(sceCustomMusicAudiodecCreateDecoder, sceAudiodecCreateDecoder, __LINE__, &mp3Ctrl, 0u);
        Require(sceCustomMusicAudiodecCreateDecoder(&mp3Ctrl, codecMp3) == errorArg, __LINE__);
        RequireSameOutcome(sceCustomMusicAudiodecCreateDecoder, sceAudiodecCreateDecoder, __LINE__, &mp3Ctrl, codecMp3);

        AudiodecCtrl nullParamCtrl {nullptr, &mp3Info, nullptr, nullptr};
        Require(sceCustomMusicAudiodecCreateDecoder(&nullParamCtrl, codecMp3) == errorInvalidParamPointer, __LINE__);
        RequireSameOutcome(sceCustomMusicAudiodecCreateDecoder, sceAudiodecCreateDecoder, __LINE__, &nullParamCtrl, codecMp3);

        AudiodecCtrl nullInfoCtrl {&mp3Param, nullptr, nullptr, nullptr};
        Require(sceCustomMusicAudiodecCreateDecoder(&nullInfoCtrl, codecMp3) == errorInvalidBsiInfoPointer, __LINE__);
        RequireSameOutcome(sceCustomMusicAudiodecCreateDecoder, sceAudiodecCreateDecoder, __LINE__, &nullInfoCtrl, codecMp3);

        AudiodecParamMp3 badSizeParam {0, 1};
        AudiodecCtrl badSizeCtrl {&badSizeParam, &mp3Info, nullptr, nullptr};
        Require(sceCustomMusicAudiodecCreateDecoder(&badSizeCtrl, codecMp3) == errorInvalidParamSize, __LINE__);
        RequireSameOutcome(sceCustomMusicAudiodecCreateDecoder, sceAudiodecCreateDecoder, __LINE__, &badSizeCtrl, codecMp3);

        Require(sceAudiodecInitLibrary(codecMp3) == 0, __LINE__);
        const std::int32_t mp3Handle = sceCustomMusicAudiodecCreateDecoder(&mp3Ctrl, codecMp3);
        Require(mp3Handle > 0, __LINE__);
        Require(sceCustomMusicAudiodecClearContext(mp3Handle) == 0, __LINE__);
        Require(sceCustomMusicAudiodecDeleteDecoder(mp3Handle) == 0, __LINE__);
        Require(sceAudiodecDeleteDecoder(mp3Handle) < 0, __LINE__);
        Require(sceAudiodecTermLibrary(codecMp3) == 0, __LINE__);

        Require(sceAudiodecInitLibrary(codecM4aac) == 0, __LINE__);
        AudiodecParamM4aac aacParam {sizeof(AudiodecParamM4aac), 1, 1, 3, 2, 0};
        AudiodecM4aacInfo aacInfo {sizeof(AudiodecM4aacInfo), 0, 0, 0, -1};
        AudiodecCtrl aacCtrl {&aacParam, &aacInfo, nullptr, nullptr};
        const std::int32_t aacHandle = sceCustomMusicAudiodecCreateDecoder(&aacCtrl, codecM4aac);
        Require(aacHandle > 0, __LINE__);
        Require(aacInfo.ui_sampling_freq > 0 && aacInfo.ui_number_of_channels == 2 && aacInfo.i_result == 0, __LINE__);
        Require(sceCustomMusicAudiodecDeleteDecoder(aacHandle) == 0, __LINE__);
        Require(sceAudiodecTermLibrary(codecM4aac) == 0, __LINE__);
    }
    {
        struct CondHolder {
            PthreadMutex mutex = nullptr;
            std::atomic<bool> locked{false};
            std::atomic<bool> release{false};
        };
        const auto hold_mutex = +[](void* arg) APS5_VABI -> void* {
            auto& holder = *static_cast<CondHolder*>(arg);
            Require(sceCustomMusicPthreadMutexLock(&holder.mutex) == 0, __LINE__);
            holder.locked.store(true);
            while (!holder.release.load()) {
                std::this_thread::yield();
            }
            Require(scePthreadMutexUnlock(&holder.mutex) == 0, __LINE__);
            return nullptr;
        };
        PthreadCond cond = nullptr;
        Require(sceCustomMusicPthreadCondInit(&cond, nullptr, nullptr) == 0, __LINE__);
        PthreadMutex owned_mutex = nullptr;
        Require(sceCustomMusicPthreadMutexInit(&owned_mutex, nullptr, nullptr) == 0, __LINE__);
        Require(sceCustomMusicPthreadMutexLock(&owned_mutex) == 0, __LINE__);
        {
            bool wrapper_threw = false;
            bool callee_threw = false;
            try { sceCustomMusicPthreadCondWait(nullptr, nullptr); } catch (const std::invalid_argument&) { wrapper_threw = true; }
            try { scePthreadCondWait(nullptr, nullptr); } catch (const std::invalid_argument&) { callee_threw = true; }
            Require(wrapper_threw && callee_threw, __LINE__);
        }
        {
            bool wrapper_threw = false;
            bool callee_threw = false;
            try { sceCustomMusicPthreadCondWait(nullptr, &owned_mutex); } catch (const std::invalid_argument&) { wrapper_threw = true; }
            try { scePthreadCondWait(nullptr, &owned_mutex); } catch (const std::invalid_argument&) { callee_threw = true; }
            Require(wrapper_threw && callee_threw, __LINE__);
        }
        {
            bool wrapper_threw = false;
            bool callee_threw = false;
            try { sceCustomMusicPthreadCondWait(&cond, nullptr); } catch (const std::invalid_argument&) { wrapper_threw = true; }
            try { scePthreadCondWait(&cond, nullptr); } catch (const std::invalid_argument&) { callee_threw = true; }
            Require(wrapper_threw && callee_threw, __LINE__);
        }
        PthreadMutex unlocked_mutex = nullptr;
        Require(sceCustomMusicPthreadMutexInit(&unlocked_mutex, nullptr, nullptr) == 0, __LINE__);
        const int unlocked_err = sceCustomMusicPthreadCondWait(&cond, &unlocked_mutex);
        Require(unlocked_err == SCE_KERNEL_ERROR_EPERM && unlocked_err == scePthreadCondWait(&cond, &unlocked_mutex), __LINE__);
        Require(sceCustomMusicPthreadMutexDestroy(&unlocked_mutex) == 0, __LINE__);
        PthreadMutex uninit_mutex = nullptr;
        const int uninit_err = sceCustomMusicPthreadCondWait(&cond, &uninit_mutex);
        Require(uninit_err == SCE_KERNEL_ERROR_EPERM && uninit_err == scePthreadCondWait(&cond, &uninit_mutex), __LINE__);
        PthreadMutex adaptive_mutex = reinterpret_cast<PthreadMutex>(std::uintptr_t{1});
        const int adaptive_err = sceCustomMusicPthreadCondWait(&cond, &adaptive_mutex);
        Require(adaptive_err == SCE_KERNEL_ERROR_EPERM && adaptive_err == scePthreadCondWait(&cond, &adaptive_mutex), __LINE__);
        PthreadMutex destroyed_mutex = nullptr;
        Require(sceCustomMusicPthreadMutexInit(&destroyed_mutex, nullptr, nullptr) == 0, __LINE__);
        Require(sceCustomMusicPthreadMutexDestroy(&destroyed_mutex) == 0, __LINE__);
        const int destroyed_mutex_err = sceCustomMusicPthreadCondWait(&cond, &destroyed_mutex);
        Require(destroyed_mutex_err == SCE_KERNEL_ERROR_EINVAL && destroyed_mutex_err == scePthreadCondWait(&cond, &destroyed_mutex), __LINE__);
        {
            CondHolder holder;
            Require(sceCustomMusicPthreadMutexInit(&holder.mutex, nullptr, nullptr) == 0, __LINE__);
            Pthread thread = nullptr;
            Require(sceCustomMusicPthreadCreate(&thread, nullptr, hold_mutex, &holder, nullptr) == 0, __LINE__);
            while (!holder.locked.load()) {
                std::this_thread::yield();
            }
            const int other_owner_err = sceCustomMusicPthreadCondWait(&cond, &holder.mutex);
            Require(other_owner_err == SCE_KERNEL_ERROR_EPERM && other_owner_err == scePthreadCondWait(&cond, &holder.mutex), __LINE__);
            holder.release.store(true);
            Require(sceCustomMusicPthreadJoin(thread, nullptr) == 0, __LINE__);
            Require(sceCustomMusicPthreadMutexDestroy(&holder.mutex) == 0, __LINE__);
        }
        Require(sceCustomMusicPthreadCondDestroy(&cond) == 0, __LINE__);
        const int destroyed_cond_err = sceCustomMusicPthreadCondWait(&cond, &owned_mutex);
        Require(destroyed_cond_err == SCE_KERNEL_ERROR_EINVAL && destroyed_cond_err == scePthreadCondWait(&cond, &owned_mutex), __LINE__);
        Require(scePthreadMutexUnlock(&owned_mutex) == 0, __LINE__);
        Require(sceCustomMusicPthreadMutexDestroy(&owned_mutex) == 0, __LINE__);
        struct WaitState {
            PthreadCond cond = nullptr;
            PthreadMutex mutex = nullptr;
            bool ready = false;
            int payload = 0;
            std::array<int, 3> trace{};
            std::size_t trace_count = 0;
        };
        const auto signal_waiter = +[](void* arg) APS5_VABI -> void* {
            auto& state = *static_cast<WaitState*>(arg);
            Require(sceCustomMusicPthreadMutexLock(&state.mutex) == 0, __LINE__);
            state.trace[state.trace_count++] = 2;
            state.payload = 42;
            state.ready = true;
            Require(scePthreadCondSignal(&state.cond) == 0, __LINE__);
            Require(scePthreadMutexUnlock(&state.mutex) == 0, __LINE__);
            return nullptr;
        };
        WaitState state;
        Require(sceCustomMusicPthreadCondInit(&state.cond, nullptr, nullptr) == 0, __LINE__);
        Require(sceCustomMusicPthreadMutexInit(&state.mutex, nullptr, nullptr) == 0, __LINE__);
        Require(sceCustomMusicPthreadMutexLock(&state.mutex) == 0, __LINE__);
        state.trace[state.trace_count++] = 1;
        Pthread signaler = nullptr;
        Require(sceCustomMusicPthreadCreate(&signaler, nullptr, signal_waiter, &state, nullptr) == 0, __LINE__);
        while (!state.ready) {
            Require(sceCustomMusicPthreadCondWait(&state.cond, &state.mutex) == 0, __LINE__);
        }
        state.trace[state.trace_count++] = 3;
        const int observed_payload = state.payload;
        Require(scePthreadMutexUnlock(&state.mutex) == 0, __LINE__);
        Require(sceCustomMusicPthreadJoin(signaler, nullptr) == 0, __LINE__);
        Require(state.trace_count == 3 && state.trace[0] == 1 && state.trace[1] == 2 && state.trace[2] == 3, __LINE__);
        Require(observed_payload == 42, __LINE__);
        Require(scePthreadMutexTrylock(&state.mutex) == 0, __LINE__);
        Require(scePthreadMutexUnlock(&state.mutex) == 0, __LINE__);
        Require(sceCustomMusicPthreadCondDestroy(&state.cond) == 0, __LINE__);
        Require(sceCustomMusicPthreadMutexDestroy(&state.mutex) == 0, __LINE__);
        PthreadMutexattr rec_attr = nullptr;
        Require(scePthreadMutexattrInit(&rec_attr) == 0, __LINE__);
        Require(scePthreadMutexattrSettype(&rec_attr, 2) == 0, __LINE__);
        WaitState rec_state;
        Require(sceCustomMusicPthreadCondInit(&rec_state.cond, nullptr, nullptr) == 0, __LINE__);
        Require(sceCustomMusicPthreadMutexInit(&rec_state.mutex, &rec_attr, nullptr) == 0, __LINE__);
        Require(scePthreadMutexattrDestroy(&rec_attr) == 0, __LINE__);
        Require(sceCustomMusicPthreadMutexLock(&rec_state.mutex) == 0, __LINE__);
        Require(sceCustomMusicPthreadMutexLock(&rec_state.mutex) == 0, __LINE__);
        rec_state.trace[rec_state.trace_count++] = 1;
        Pthread rec_signaler = nullptr;
        Require(sceCustomMusicPthreadCreate(&rec_signaler, nullptr, signal_waiter, &rec_state, nullptr) == 0, __LINE__);
        while (!rec_state.ready) {
            Require(sceCustomMusicPthreadCondWait(&rec_state.cond, &rec_state.mutex) == 0, __LINE__);
        }
        rec_state.trace[rec_state.trace_count++] = 3;
        Require(rec_state.trace_count == 3 && rec_state.trace[0] == 1 && rec_state.trace[1] == 2 && rec_state.trace[2] == 3, __LINE__);
        Require(rec_state.payload == 42, __LINE__);
        Require(scePthreadMutexUnlock(&rec_state.mutex) == 0, __LINE__);
        Require(scePthreadMutexUnlock(&rec_state.mutex) == 0, __LINE__);
        Require(scePthreadMutexUnlock(&rec_state.mutex) == SCE_KERNEL_ERROR_EPERM, __LINE__);
        Require(sceCustomMusicPthreadJoin(rec_signaler, nullptr) == 0, __LINE__);
        Require(sceCustomMusicPthreadCondDestroy(&rec_state.cond) == 0, __LINE__);
        Require(sceCustomMusicPthreadMutexDestroy(&rec_state.mutex) == 0, __LINE__);
    }
    CheckPthreadDetach();
    return 0;
}
