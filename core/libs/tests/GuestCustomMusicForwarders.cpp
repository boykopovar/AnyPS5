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
        std::array<char, 16> recvBuf {};
        const std::int64_t badFdWrapper = sceCustomMusicNetRecv(-1, recvBuf.data(), recvBuf.size(), 0);
        const int badFdErrno = *sceCustomMusicNetErrnoLoc();
        const std::int64_t badFdCallee = sceNetRecv(-1, recvBuf.data(), recvBuf.size(), 0);
        Require(badFdWrapper < 0 && badFdWrapper == badFdCallee && badFdErrno == *sceNetErrnoLoc(), __LINE__);

        const std::int64_t nullWrapper = sceCustomMusicNetRecv(-1, nullptr, 4, 0);
        const int nullErrno = *sceCustomMusicNetErrnoLoc();
        const std::int64_t nullCallee = sceNetRecv(-1, nullptr, 4, 0);
        Require(nullWrapper < 0 && nullWrapper == nullCallee && nullErrno == *sceNetErrnoLoc(), __LINE__);

        const std::int64_t badFlagsWrapper = sceCustomMusicNetRecv(-1, recvBuf.data(), recvBuf.size(), 0x100000);
        const int badFlagsErrno = *sceCustomMusicNetErrnoLoc();
        const std::int64_t badFlagsCallee = sceNetRecv(-1, recvBuf.data(), recvBuf.size(), 0x100000);
        Require(badFlagsWrapper < 0 && badFlagsWrapper == badFlagsCallee && badFlagsErrno == *sceNetErrnoLoc(), __LINE__);

        constexpr std::size_t oversizedLen = static_cast<std::size_t>(0x7fffffff) + 1u;
        const std::int64_t bigLenWrapper = sceCustomMusicNetRecv(-1, recvBuf.data(), oversizedLen, 0);
        const int bigLenErrno = *sceCustomMusicNetErrnoLoc();
        const std::int64_t bigLenCallee = sceNetRecv(-1, recvBuf.data(), oversizedLen, 0);
        Require(bigLenWrapper < 0 && bigLenWrapper == bigLenCallee && bigLenErrno == *sceNetErrnoLoc(), __LINE__);
    }
    {
        Require(sceNetInit_nid_postfix() == 0, __LINE__);
        const int listener = sceNetSocket("custom-music-recv-listener", 2, 1, 6);
        const int client = sceNetSocket("custom-music-recv-client", 2, 1, 6);
        Require(listener >= 0 && client >= 0, __LINE__);
        std::array<std::uint8_t, 16> loopback {16, 2, 0, 0, 127, 0, 0, 1};
        Require(sceNetBind_nid_postfix(listener, loopback.data(), static_cast<std::uint32_t>(loopback.size())) == 0, __LINE__);
        Require(sceNetListen(listener, 1) == 0, __LINE__);
        std::uint32_t loopbackLen = static_cast<std::uint32_t>(loopback.size());
        Require(sceNetGetsockname(listener, loopback.data(), &loopbackLen) == 0 && loopbackLen == loopback.size(), __LINE__);
        Require(sceNetConnect(client, loopback.data(), static_cast<std::uint32_t>(loopback.size())) == 0, __LINE__);
        const int accepted = sceNetAccept(listener, nullptr, nullptr);
        Require(accepted >= 0, __LINE__);

        const std::int64_t connNullWrapper = sceCustomMusicNetRecv(accepted, nullptr, 4, 0);
        const int connNullErrno = *sceCustomMusicNetErrnoLoc();
        const std::int64_t connNullCallee = sceNetRecv(accepted, nullptr, 4, 0);
        Require(connNullWrapper < 0 && connNullWrapper == connNullCallee && connNullErrno == 22 && connNullErrno == *sceNetErrnoLoc(), __LINE__);

        const std::array<char, 11> payload {'c', 'u', 's', 't', 'o', 'm', '-', 'r', 'e', 'c', 'v'};
        Require(sceNetSend(client, payload.data(), payload.size(), 0) == static_cast<std::int64_t>(payload.size()), __LINE__);
        std::array<char, 11> received {};
        std::size_t totalReceived = 0;
        while (totalReceived < received.size()) {
            const std::int64_t chunk = sceCustomMusicNetRecv(
                accepted,
                received.data() + totalReceived,
                received.size() - totalReceived,
                0);
            Require(chunk > 0, __LINE__);
            totalReceived += static_cast<std::size_t>(chunk);
        }
        Require(totalReceived == payload.size(), __LINE__);
        Require(std::memcmp(received.data(), payload.data(), payload.size()) == 0, __LINE__);

        Require(sceNetSocketClose(client) == 0, __LINE__);
        char eofByte = 0;
        Require(sceCustomMusicNetRecv(accepted, &eofByte, 1, 0) == 0, __LINE__);
        Require(sceNetSocketClose(accepted) == 0, __LINE__);
        Require(sceNetSocketClose(listener) == 0, __LINE__);
    }
    return 0;
}
