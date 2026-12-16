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
        static const std::uint8_t kMp3Frame[] = {
            0xFF, 0xFB, 0x14, 0xC4, 0x00, 0x00, 0x03, 0xB0, 0x21, 0x5E, 0xF4, 0x30, 0x80, 0x30, 0x98, 0x88, 0xA9, 0x83, 0x34, 0x70, 0x00, 0x18, 0x89, 0xCB,
            0x20, 0x00, 0x3B, 0xBB, 0xB9, 0x9F, 0xD7, 0x0E, 0x06, 0x06, 0x06, 0x2C, 0x3E, 0xEF, 0x83, 0xE7, 0xF1, 0x00, 0x63, 0x83, 0xFD, 0x4E, 0xFC, 0xFF,
            0x29, 0xE1, 0xF7, 0xD9, 0x87, 0x7E, 0xFF, 0x65, 0x9E, 0x21, 0xAF, 0x46, 0x58, 0xBB, 0x46, 0x58, 0xBA, 0x64, 0x40, 0x21, 0xB2, 0x6C, 0xFA, 0x6C,
            0xF8, 0x42, 0x0E, 0x7C, 0x1E, 0x8F, 0x0D, 0xBF, 0x1B, 0x02, 0xBC, 0x24, 0x0D, 0x37, 0xCA, 0x9D, 0x52, 0xFD, 0x77, 0xE0, 0x16, 0xBA, 0x02, 0x04,
        };
        RequireEq(sceCustomMusicAudiodecDecode(0, nullptr), sceAudiodecDecode(0, nullptr));
        RequireEq(sceCustomMusicAudiodecDecode(-1, nullptr), sceAudiodecDecode(-1, nullptr));
        Require(sceAudiodecInitLibrary(2) == 0, __LINE__);
        AudiodecParamMp3 wrapperParam{sizeof(wrapperParam), 1};
        AudiodecMp3Info wrapperInfo{};
        wrapperInfo.ui_size = sizeof(wrapperInfo);
        AudiodecCtrl wrapperCtrl{&wrapperParam, &wrapperInfo, nullptr, nullptr};
        const std::int32_t wrapperHandle = sceAudiodecCreateDecoder(&wrapperCtrl, 2);
        Require(wrapperHandle > 0, __LINE__);

        AudiodecParamMp3 calleeParam{sizeof(calleeParam), 1};
        AudiodecMp3Info calleeInfo{};
        calleeInfo.ui_size = sizeof(calleeInfo);
        AudiodecCtrl calleeCtrl{&calleeParam, &calleeInfo, nullptr, nullptr};
        const std::int32_t calleeHandle = sceAudiodecCreateDecoder(&calleeCtrl, 2);
        Require(calleeHandle > 0, __LINE__);

        RequireEq(sceCustomMusicAudiodecDecode(wrapperHandle, nullptr), sceAudiodecDecode(calleeHandle, nullptr));
        AudiodecCtrl nullParamCtrl{nullptr, &wrapperInfo, nullptr, nullptr};
        RequireEq(sceCustomMusicAudiodecDecode(wrapperHandle, &nullParamCtrl), sceAudiodecDecode(calleeHandle, &nullParamCtrl));
        AudiodecCtrl nullBsiCtrl{&wrapperParam, nullptr, nullptr, nullptr};
        RequireEq(sceCustomMusicAudiodecDecode(wrapperHandle, &nullBsiCtrl), sceAudiodecDecode(calleeHandle, &nullBsiCtrl));
        RequireEq(sceCustomMusicAudiodecDecode(wrapperHandle, &wrapperCtrl), sceAudiodecDecode(calleeHandle, &calleeCtrl));

        std::array<std::uint8_t, 4096> wrapperOut{};
        std::array<std::uint8_t, 4096> calleeOut{};
        AudiodecAuInfo wrapperAu{sizeof(wrapperAu), const_cast<std::uint8_t*>(kMp3Frame), 0};
        AudiodecPcmItem wrapperPcm{sizeof(wrapperPcm), wrapperOut.data(), static_cast<std::uint32_t>(wrapperOut.size())};
        wrapperCtrl.pAuInfo = &wrapperAu;
        wrapperCtrl.pPcmItem = &wrapperPcm;
        AudiodecAuInfo calleeAu{sizeof(calleeAu), const_cast<std::uint8_t*>(kMp3Frame), 0};
        AudiodecPcmItem calleePcm{sizeof(calleePcm), calleeOut.data(), static_cast<std::uint32_t>(calleeOut.size())};
        calleeCtrl.pAuInfo = &calleeAu;
        calleeCtrl.pPcmItem = &calleePcm;
        RequireEq(sceCustomMusicAudiodecDecode(wrapperHandle, &wrapperCtrl), sceAudiodecDecode(calleeHandle, &calleeCtrl));

        wrapperAu.ui_au_size = static_cast<std::uint32_t>(sizeof(kMp3Frame));
        calleeAu.ui_au_size = static_cast<std::uint32_t>(sizeof(kMp3Frame));
        wrapperPcm.ui_pcm_size = 0;
        calleePcm.ui_pcm_size = 0;
        RequireEq(sceCustomMusicAudiodecDecode(wrapperHandle, &wrapperCtrl), sceAudiodecDecode(calleeHandle, &calleeCtrl));

        wrapperPcm.ui_pcm_size = static_cast<std::uint32_t>(wrapperOut.size());
        calleePcm.ui_pcm_size = static_cast<std::uint32_t>(calleeOut.size());
        RequireEq(sceCustomMusicAudiodecDecode(calleeHandle + 1, &wrapperCtrl), sceAudiodecDecode(calleeHandle + 1, &calleeCtrl));

        Require(sceCustomMusicAudiodecDecode(wrapperHandle, &wrapperCtrl) == 0, __LINE__);
        Require(sceAudiodecDecode(calleeHandle, &calleeCtrl) == 0, __LINE__);
        Require(wrapperAu.ui_au_size == sizeof(kMp3Frame) && wrapperAu.ui_au_size == calleeAu.ui_au_size, __LINE__);
        Require(wrapperPcm.ui_pcm_size == 1152 * 2 && wrapperPcm.ui_pcm_size == calleePcm.ui_pcm_size, __LINE__);
        Require(wrapperInfo.ui_header >> 21 == 0x7FF && wrapperInfo.uc_mode == 3 && wrapperInfo.i_result == 0, __LINE__);
        Require(std::memcmp(wrapperOut.data(), calleeOut.data(), wrapperPcm.ui_pcm_size) == 0, __LINE__);

        wrapperAu.ui_au_size = 10;
        calleeAu.ui_au_size = 10;
        wrapperPcm.ui_pcm_size = static_cast<std::uint32_t>(wrapperOut.size());
        calleePcm.ui_pcm_size = static_cast<std::uint32_t>(calleeOut.size());
        const int wrapperTrunc = sceCustomMusicAudiodecDecode(wrapperHandle, &wrapperCtrl);
        const int calleeTrunc = sceAudiodecDecode(calleeHandle, &calleeCtrl);
        Require(wrapperTrunc < 0 && wrapperTrunc == calleeTrunc, __LINE__);

        Require(sceAudiodecDeleteDecoder(wrapperHandle) == 0, __LINE__);
        Require(sceAudiodecDeleteDecoder(calleeHandle) == 0, __LINE__);
        Require(sceAudiodecTermLibrary(2) == 0, __LINE__);
    }
    return 0;
}
