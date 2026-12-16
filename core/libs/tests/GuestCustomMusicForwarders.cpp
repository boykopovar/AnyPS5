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
    int wrapper_result = 0;
    int callee_result = 0;
    bool wrapper_threw = false;
    bool callee_threw = false;
    try {
        wrapper_result = static_cast<int>(wrapper(std::forward<Args>(args)...));
    } catch (const std::exception&) {
        wrapper_threw = true;
    }
    try {
        callee_result = static_cast<int>(callee(std::forward<Args>(args)...));
    } catch (const std::exception&) {
        callee_threw = true;
    }
    Require(wrapper_threw == callee_threw && (wrapper_threw || wrapper_result == callee_result), line);
}

}

#define RequireEq(a, b) RequireEqual(a, b, __LINE__)

int main() {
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
    return 0;
}
