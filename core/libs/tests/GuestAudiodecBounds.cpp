#include "SceTypes.hpp"
#include "prx/libSceAudiodec/include/Api.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::uint32_t kTypeMp3 = 2;
constexpr std::int32_t kWordSize16Bit = 1;
constexpr std::int32_t kErrInvalidParamSize = static_cast<std::int32_t>(0x807F0004u);
constexpr std::int32_t kErrInvalidBsiInfoSize = static_cast<std::int32_t>(0x807F0005u);
constexpr std::int32_t kErrInvalidCtrlPointer = static_cast<std::int32_t>(0x807F0008u);
constexpr std::int32_t kErrInvalidParamPointer = static_cast<std::int32_t>(0x807F0009u);
constexpr std::int32_t kErrInvalidBsiInfoPointer = static_cast<std::int32_t>(0x807F000Au);
constexpr std::int32_t kErrInvalidAuInfoPointer = static_cast<std::int32_t>(0x807F000Bu);
constexpr std::int32_t kErrInvalidPcmItemPointer = static_cast<std::int32_t>(0x807F000Cu);
constexpr std::int32_t kErrInvalidAuPointer = static_cast<std::int32_t>(0x807F000Du);
constexpr std::int32_t kErrInvalidPcmPointer = static_cast<std::int32_t>(0x807F000Eu);
constexpr std::uint8_t kSentinel = 0xA5;

constexpr std::uint8_t kMp3Frame[96] = {
    0xFF, 0xFB, 0x14, 0x64, 0x00, 0x00, 0x00, 0x66, 0x05, 0x54, 0x85, 0x24, 0x00, 0x0A, 0x00, 0x00,
    0x0D, 0x20, 0xA0, 0x00, 0x01, 0x03, 0x84, 0x1D, 0x54, 0xB9, 0x91, 0x00, 0x00, 0x00, 0x00, 0x34,
    0x83, 0x00, 0x00, 0x00, 0x15, 0x8A, 0xD1, 0xC8, 0x80, 0x10, 0x04, 0x01, 0x02, 0x4D, 0x8E, 0x1E,
    0x3C, 0x09, 0x24, 0x00, 0x00, 0x19, 0x90, 0x05, 0xE8, 0x64, 0xC1, 0x96, 0x3E, 0x04, 0xAC, 0x59,
    0x9A, 0xC4, 0x40, 0xF8, 0xB0, 0x7F, 0x2E, 0xA6, 0xC1, 0x5C, 0x24, 0x7B, 0x2C, 0xD5, 0x6B, 0x71,
    0x91, 0x14, 0x67, 0xCC, 0xC5, 0xEA, 0x77, 0xAD, 0xEE, 0xC8, 0xA8, 0xC0, 0xD7, 0x00, 0x02, 0xB2,
};

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "Audiodec bounds check failed at line %u\n", location.line());
        std::abort();
    }
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

struct GuardSpan {
    std::byte* base = nullptr;
    std::size_t rwBytes = 0;
    std::size_t pageSize = PageSize();

    explicit GuardSpan(std::size_t rwPages = 1) : rwBytes(rwPages * PageSize()) {
        const std::size_t totalBytes = rwBytes + pageSize;
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, totalBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(static_cast<std::byte*>(region) + rwBytes, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, totalBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        Require(mprotect(static_cast<std::byte*>(region) + rwBytes, pageSize, PROT_NONE) == 0);
        base = static_cast<std::byte*>(region);
#endif
        std::memset(base, kSentinel, rwBytes);
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, rwBytes + pageSize);
#endif
    }

    GuardSpan(const GuardSpan&) = delete;
    GuardSpan& operator=(const GuardSpan&) = delete;

    std::byte* Guard() const {
        return base + rwBytes;
    }
};

struct ReadOnlyPage {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    explicit ReadOnlyPage(const void* initialData, std::size_t initialSize) {
        Require(initialSize <= pageSize);
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        base = static_cast<std::byte*>(region);
        std::memset(base, kSentinel, pageSize);
        if (initialData && initialSize > 0) std::memcpy(base, initialData, initialSize);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        base = static_cast<std::byte*>(region);
        std::memset(base, kSentinel, pageSize);
        if (initialData && initialSize > 0) std::memcpy(base, initialData, initialSize);
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }

    ~ReadOnlyPage() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize);
#endif
    }

    ReadOnlyPage(const ReadOnlyPage&) = delete;
    ReadOnlyPage& operator=(const ReadOnlyPage&) = delete;
};

int32_t TestCreateDecoderBounds() {
    GuardSpan ctrlSpan;
    GuardSpan paramSpan;
    GuardSpan infoSpan;

    errno = 71;
    Require(sceAudiodecCreateDecoder(nullptr, kTypeMp3) == kErrInvalidCtrlPointer);
    Require(errno == 71);

    errno = 71;
    Require(sceAudiodecCreateDecoder(reinterpret_cast<AudiodecCtrl*>(ctrlSpan.Guard()), kTypeMp3) == kErrInvalidCtrlPointer);
    Require(errno == 71);

    errno = 71;
    Require(sceAudiodecCreateDecoder(reinterpret_cast<AudiodecCtrl*>(ctrlSpan.Guard() - sizeof(AudiodecCtrl) + 1), kTypeMp3) == kErrInvalidCtrlPointer);
    Require(errno == 71);

    AudiodecParamMp3 validParam{};
    validParam.ui_size = sizeof(AudiodecParamMp3);
    validParam.i_bw_pcm = kWordSize16Bit;
    auto* exactParam = paramSpan.Guard() - sizeof(AudiodecParamMp3);
    std::memcpy(exactParam, &validParam, sizeof(validParam));

    AudiodecMp3Info validInfo{};
    validInfo.ui_size = sizeof(AudiodecMp3Info);
    auto* exactInfo = infoSpan.Guard() - sizeof(AudiodecMp3Info);
    std::memcpy(exactInfo, &validInfo, sizeof(validInfo));

    auto* exactCtrl = ctrlSpan.Guard() - sizeof(AudiodecCtrl);
    AudiodecCtrl ctrl{};

    ctrl.pParam = nullptr;
    ctrl.pBsiInfo = exactInfo;
    std::memcpy(exactCtrl, &ctrl, sizeof(ctrl));
    errno = 71;
    Require(sceAudiodecCreateDecoder(reinterpret_cast<AudiodecCtrl*>(exactCtrl), kTypeMp3) == kErrInvalidParamPointer);
    Require(errno == 71);

    ctrl.pParam = paramSpan.Guard();
    std::memcpy(exactCtrl, &ctrl, sizeof(ctrl));
    errno = 71;
    Require(sceAudiodecCreateDecoder(reinterpret_cast<AudiodecCtrl*>(exactCtrl), kTypeMp3) == kErrInvalidParamPointer);
    Require(errno == 71);

    ctrl.pParam = paramSpan.Guard() - 2;
    std::memcpy(exactCtrl, &ctrl, sizeof(ctrl));
    errno = 71;
    Require(sceAudiodecCreateDecoder(reinterpret_cast<AudiodecCtrl*>(exactCtrl), kTypeMp3) == kErrInvalidParamPointer);
    Require(errno == 71);

    ctrl.pParam = paramSpan.Guard() - sizeof(AudiodecParamMp3) + 1;
    std::memcpy(paramSpan.Guard() - sizeof(AudiodecParamMp3) + 1, &validParam, sizeof(AudiodecParamMp3) - 1);
    std::memcpy(exactCtrl, &ctrl, sizeof(ctrl));
    errno = 71;
    const auto straddleParamErr = sceAudiodecCreateDecoder(reinterpret_cast<AudiodecCtrl*>(exactCtrl), kTypeMp3);
    Require(straddleParamErr == kErrInvalidParamPointer || straddleParamErr == kErrInvalidParamSize);
    Require(errno == 71);

    std::memcpy(exactParam, &validParam, sizeof(validParam));
    ctrl.pParam = exactParam;
    ctrl.pBsiInfo = infoSpan.Guard();
    std::memcpy(exactCtrl, &ctrl, sizeof(ctrl));
    errno = 71;
    Require(sceAudiodecCreateDecoder(reinterpret_cast<AudiodecCtrl*>(exactCtrl), kTypeMp3) == kErrInvalidBsiInfoPointer);
    Require(errno == 71);

    ctrl.pBsiInfo = infoSpan.Guard() - sizeof(AudiodecMp3Info) + 1;
    std::memcpy(infoSpan.Guard() - sizeof(AudiodecMp3Info) + 1, &validInfo, sizeof(AudiodecMp3Info) - 1);
    std::memcpy(exactCtrl, &ctrl, sizeof(ctrl));
    errno = 71;
    const auto straddleInfoErr = sceAudiodecCreateDecoder(reinterpret_cast<AudiodecCtrl*>(exactCtrl), kTypeMp3);
    Require(straddleInfoErr == kErrInvalidBsiInfoPointer || straddleInfoErr == kErrInvalidBsiInfoSize);
    Require(errno == 71);

    std::memcpy(exactInfo, &validInfo, sizeof(validInfo));
    ctrl.pBsiInfo = exactInfo;
    std::memcpy(exactCtrl, &ctrl, sizeof(ctrl));
    errno = 71;
    const int32_t handle = sceAudiodecCreateDecoder(reinterpret_cast<AudiodecCtrl*>(exactCtrl), kTypeMp3);
    Require(handle > 0);
    Require(errno == 71);
    return handle;
}

void TestDecodeBounds(int32_t handle) {
    GuardSpan ctrlSpan;
    GuardSpan paramSpan;
    GuardSpan infoSpan;
    GuardSpan auInfoSpan;
    GuardSpan pcmItemSpan;
    GuardSpan auDataSpan;
    GuardSpan pcmDataSpan(2);

    AudiodecParamMp3 param{};
    param.ui_size = sizeof(AudiodecParamMp3);
    param.i_bw_pcm = kWordSize16Bit;
    auto* exactParam = paramSpan.Guard() - sizeof(AudiodecParamMp3);
    std::memcpy(exactParam, &param, sizeof(param));

    AudiodecMp3Info info{};
    info.ui_size = sizeof(AudiodecMp3Info);
    auto* exactInfo = infoSpan.Guard() - sizeof(AudiodecMp3Info);
    std::memcpy(exactInfo, &info, sizeof(info));

    auto* exactAuData = auDataSpan.Guard() - sizeof(kMp3Frame);
    std::memcpy(exactAuData, kMp3Frame, sizeof(kMp3Frame));
    auto* exactPcmData = pcmDataSpan.Guard() - 4608;

    AudiodecAuInfo auInfo{};
    auInfo.ui_size = sizeof(AudiodecAuInfo);
    auInfo.p_au_addr = exactAuData;
    auInfo.ui_au_size = sizeof(kMp3Frame);
    auto* exactAuInfo = auInfoSpan.Guard() - sizeof(AudiodecAuInfo);
    std::memcpy(exactAuInfo, &auInfo, sizeof(auInfo));

    AudiodecPcmItem pcmItem{};
    pcmItem.ui_size = sizeof(AudiodecPcmItem);
    pcmItem.p_pcm_addr = exactPcmData;
    pcmItem.ui_pcm_size = 4608;
    auto* exactPcmItem = pcmItemSpan.Guard() - sizeof(AudiodecPcmItem);
    std::memcpy(exactPcmItem, &pcmItem, sizeof(pcmItem));

    ReadOnlyPage roInfoPage(&info, sizeof(info));
    ReadOnlyPage roAuPage(&auInfo, sizeof(auInfo));
    ReadOnlyPage roPcmItemPage(&pcmItem, sizeof(pcmItem));
    ReadOnlyPage roPcmDataPage(nullptr, 0);

    auto* exactCtrl = ctrlSpan.Guard() - sizeof(AudiodecCtrl);
    AudiodecCtrl ctrl{};

    errno = 71;
    Require(sceAudiodecDecode(handle, reinterpret_cast<AudiodecCtrl*>(ctrlSpan.Guard())) == kErrInvalidCtrlPointer);
    Require(errno == 71);

    errno = 71;
    Require(sceAudiodecDecode(handle, reinterpret_cast<AudiodecCtrl*>(ctrlSpan.Guard() - sizeof(AudiodecCtrl) + 1)) == kErrInvalidCtrlPointer);
    Require(errno == 71);

    ctrl.pParam = exactParam;
    ctrl.pBsiInfo = exactInfo;
    ctrl.pAuInfo = reinterpret_cast<AudiodecAuInfo*>(auInfoSpan.Guard());
    ctrl.pPcmItem = reinterpret_cast<AudiodecPcmItem*>(exactPcmItem);
    std::memcpy(exactCtrl, &ctrl, sizeof(ctrl));
    errno = 71;
    Require(sceAudiodecDecode(handle, reinterpret_cast<AudiodecCtrl*>(exactCtrl)) == kErrInvalidAuInfoPointer);
    Require(errno == 71);

    ctrl.pAuInfo = reinterpret_cast<AudiodecAuInfo*>(auInfoSpan.Guard() - sizeof(AudiodecAuInfo) + 1);
    std::memcpy(exactCtrl, &ctrl, sizeof(ctrl));
    errno = 71;
    Require(sceAudiodecDecode(handle, reinterpret_cast<AudiodecCtrl*>(exactCtrl)) == kErrInvalidAuInfoPointer);
    Require(errno == 71);

    ctrl.pAuInfo = reinterpret_cast<AudiodecAuInfo*>(exactAuInfo);
    ctrl.pPcmItem = reinterpret_cast<AudiodecPcmItem*>(pcmItemSpan.Guard());
    std::memcpy(exactCtrl, &ctrl, sizeof(ctrl));
    errno = 71;
    Require(sceAudiodecDecode(handle, reinterpret_cast<AudiodecCtrl*>(exactCtrl)) == kErrInvalidPcmItemPointer);
    Require(errno == 71);

    ctrl.pPcmItem = reinterpret_cast<AudiodecPcmItem*>(pcmItemSpan.Guard() - sizeof(AudiodecPcmItem) + 1);
    std::memcpy(exactCtrl, &ctrl, sizeof(ctrl));
    errno = 71;
    Require(sceAudiodecDecode(handle, reinterpret_cast<AudiodecCtrl*>(exactCtrl)) == kErrInvalidPcmItemPointer);
    Require(errno == 71);

    ctrl.pPcmItem = reinterpret_cast<AudiodecPcmItem*>(exactPcmItem);
    auInfo.p_au_addr = auDataSpan.Guard();
    std::memcpy(exactAuInfo, &auInfo, sizeof(auInfo));
    std::memcpy(exactCtrl, &ctrl, sizeof(ctrl));
    errno = 71;
    Require(sceAudiodecDecode(handle, reinterpret_cast<AudiodecCtrl*>(exactCtrl)) == kErrInvalidAuPointer);
    Require(errno == 71);

    auInfo.p_au_addr = auDataSpan.Guard() - sizeof(kMp3Frame) + 1;
    std::memcpy(auInfo.p_au_addr, kMp3Frame, sizeof(kMp3Frame) - 1);
    std::memcpy(exactAuInfo, &auInfo, sizeof(auInfo));
    errno = 71;
    Require(sceAudiodecDecode(handle, reinterpret_cast<AudiodecCtrl*>(exactCtrl)) == kErrInvalidAuPointer);
    Require(errno == 71);

    std::memcpy(exactAuData, kMp3Frame, sizeof(kMp3Frame));
    auInfo.p_au_addr = exactAuData;
    std::memcpy(exactAuInfo, &auInfo, sizeof(auInfo));

    ctrl.pBsiInfo = roInfoPage.base;
    std::memcpy(exactCtrl, &ctrl, sizeof(ctrl));
    errno = 71;
    Require(sceAudiodecDecode(handle, reinterpret_cast<AudiodecCtrl*>(exactCtrl)) == kErrInvalidBsiInfoPointer);
    Require(errno == 71);

    ctrl.pBsiInfo = exactInfo;
    ctrl.pAuInfo = reinterpret_cast<AudiodecAuInfo*>(roAuPage.base);
    std::memcpy(exactCtrl, &ctrl, sizeof(ctrl));
    errno = 71;
    Require(sceAudiodecDecode(handle, reinterpret_cast<AudiodecCtrl*>(exactCtrl)) == kErrInvalidAuInfoPointer);
    Require(errno == 71);

    ctrl.pAuInfo = reinterpret_cast<AudiodecAuInfo*>(exactAuInfo);
    ctrl.pPcmItem = reinterpret_cast<AudiodecPcmItem*>(roPcmItemPage.base);
    std::memcpy(exactCtrl, &ctrl, sizeof(ctrl));
    errno = 71;
    Require(sceAudiodecDecode(handle, reinterpret_cast<AudiodecCtrl*>(exactCtrl)) == kErrInvalidPcmItemPointer);
    Require(errno == 71);

    ctrl.pPcmItem = reinterpret_cast<AudiodecPcmItem*>(exactPcmItem);
    std::memcpy(exactCtrl, &ctrl, sizeof(ctrl));

    pcmItem.p_pcm_addr = pcmDataSpan.Guard();
    std::memcpy(exactPcmItem, &pcmItem, sizeof(pcmItem));
    errno = 71;
    Require(sceAudiodecDecode(handle, reinterpret_cast<AudiodecCtrl*>(exactCtrl)) == kErrInvalidPcmPointer);
    Require(errno == 71);

    pcmItem.p_pcm_addr = pcmDataSpan.Guard() - 4607;
    std::memcpy(exactPcmItem, &pcmItem, sizeof(pcmItem));
    errno = 71;
    Require(sceAudiodecDecode(handle, reinterpret_cast<AudiodecCtrl*>(exactCtrl)) == kErrInvalidPcmPointer);
    Require(errno == 71);

    pcmItem.p_pcm_addr = roPcmDataPage.base;
    pcmItem.ui_pcm_size = 2304;
    std::memcpy(exactPcmItem, &pcmItem, sizeof(pcmItem));
    errno = 71;
    Require(sceAudiodecDecode(handle, reinterpret_cast<AudiodecCtrl*>(exactCtrl)) == kErrInvalidPcmPointer);
    Require(errno == 71);
    Require(roPcmDataPage.base[0] == std::byte{kSentinel});

    pcmItem.p_pcm_addr = exactPcmData;
    pcmItem.ui_pcm_size = 4608;
    std::memcpy(exactPcmItem, &pcmItem, sizeof(pcmItem));
    errno = 71;
    Require(sceAudiodecDecode(handle, reinterpret_cast<AudiodecCtrl*>(exactCtrl)) == 0);
    Require(errno == 71);

    AudiodecAuInfo outAu{};
    AudiodecPcmItem outPcm{};
    std::memcpy(&outAu, exactAuInfo, sizeof(outAu));
    std::memcpy(&outPcm, exactPcmItem, sizeof(outPcm));
    Require(outAu.ui_au_size == sizeof(kMp3Frame));
    Require(outPcm.ui_pcm_size == 4608);
}

}

int main() {
    Require(sceAudiodecInitLibrary(kTypeMp3) == 0);
    const int32_t handle = TestCreateDecoderBounds();
    TestDecodeBounds(handle);
    Require(sceAudiodecDeleteDecoder(handle) == 0);
    Require(sceAudiodecTermLibrary(kTypeMp3) == 0);
    return 0;
}
