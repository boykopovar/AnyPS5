#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "SceTypes.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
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

#define RequireEq(a, b) RequireEqual(a, b, __LINE__)

int main() {
    CheckRemainingForwarders();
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
    return 0;
}
