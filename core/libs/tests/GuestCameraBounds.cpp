#include "prx/libSceCamera/libSceCamera.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <source_location>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int kErrParam = static_cast<int>(0x802E0000u);
constexpr int kErrNotOpen = static_cast<int>(0x802E0004u);
constexpr int kErrFormatUnknown = static_cast<int>(0x802E0007u);
constexpr int kErrNotConnected = static_cast<int>(0x802E0010u);
constexpr std::int32_t kSystemUser = 0xFF;
constexpr std::uint8_t kSentinel = 0xA5;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "Camera bounds check failed at line %u\n", location.line());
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
    std::size_t pageSize = PageSize();

    GuardSpan() {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(static_cast<std::byte*>(region) + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        Require(mprotect(static_cast<std::byte*>(region) + pageSize, pageSize, PROT_NONE) == 0);
        base = static_cast<std::byte*>(region);
#endif
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    GuardSpan(const GuardSpan&) = delete;
    GuardSpan& operator=(const GuardSpan&) = delete;

    template <typename T>
    T* ExactEnd() const {
        return reinterpret_cast<T*>(base + pageSize - sizeof(T));
    }

    template <typename T>
    T* Straddle(std::size_t width = sizeof(T), std::size_t overlap = 1) const {
        return reinterpret_cast<T*>(base + pageSize - width + overlap);
    }

    std::byte* Guard() const {
        return base + pageSize;
    }

    template <typename T>
    void WritePrefix(void* target, const T& value) const {
        auto* dst = static_cast<std::byte*>(target);
        const std::size_t readable = static_cast<std::size_t>(Guard() - dst);
        std::memcpy(dst, &value, std::min(sizeof(T), readable));
    }
};

template <typename T>
struct ReadOnlyStruct {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();
    std::array<std::byte, sizeof(T)> snapshot{};

    explicit ReadOnlyStruct(const T& initial) {
        std::memcpy(snapshot.data(), &initial, sizeof(T));
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        base = static_cast<std::byte*>(region);
#endif
        std::memset(base, kSentinel, pageSize);
        std::memcpy(base, snapshot.data(), sizeof(T));
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }

    T* Ptr() const {
        return reinterpret_cast<T*>(base);
    }

    bool IsIntact() const {
        return std::memcmp(base, snapshot.data(), sizeof(T)) == 0;
    }

    ~ReadOnlyStruct() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize);
#endif
    }

    ReadOnlyStruct(const ReadOnlyStruct&) = delete;
    ReadOnlyStruct& operator=(const ReadOnlyStruct&) = delete;
};

struct ReadOnlyPage {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();
    std::uint8_t fill = kSentinel;

    explicit ReadOnlyPage(std::uint8_t byteFill = kSentinel) : fill(byteFill) {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        base = static_cast<std::byte*>(region);
#endif
        std::memset(base, fill, pageSize);
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }

    template <typename T>
    T* As() const {
        return reinterpret_cast<T*>(base);
    }

    bool IsIntact(std::size_t bytes) const {
        for (std::size_t i = 0; i < bytes; ++i) {
            if (static_cast<std::uint8_t>(base[i]) != fill) return false;
        }
        return true;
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

void CheckStartAndSyncBounds(std::int32_t handle, const GuardSpan& span) {
    const CameraStartParameter validStart{sizeof(CameraStartParameter), {1, 1}, nullptr};
    auto* straddleStart = span.Straddle<CameraStartParameter>(sizeof(CameraStartParameter), alignof(CameraStartParameter));
    span.WritePrefix(straddleStart, validStart);

    Require(sceCameraStart(handle, nullptr) == kErrParam);
    Require(sceCameraStart(handle, reinterpret_cast<const CameraStartParameter*>(span.Guard())) == kErrParam);
    Require(sceCameraStart(handle, straddleStart) == kErrParam);
    Require(sceCameraStartByHandle(handle, nullptr) == kErrParam);
    Require(sceCameraStartByHandle(handle, reinterpret_cast<const CameraStartParameter*>(span.Guard())) == kErrParam);
    Require(sceCameraStartByHandle(handle, straddleStart) == kErrParam);

    auto* exactStart = span.ExactEnd<CameraStartParameter>();
    *exactStart = validStart;
    Require(sceCameraStart(handle, exactStart) == kErrNotConnected);
    Require(sceCameraStartByHandle(handle, exactStart) == 0);
    *exactStart = {sizeof(CameraStartParameter), {0, 0}, nullptr};
    Require(sceCameraStart(handle, exactStart) == kErrFormatUnknown);

    const CameraVideoSyncParameter validSync{16, 1, nullptr};
    auto* straddleSync = span.Straddle<CameraVideoSyncParameter>(sizeof(CameraVideoSyncParameter), alignof(CameraVideoSyncParameter));
    span.WritePrefix(straddleSync, validSync);

    errno = 71;
    Require(sceCameraSetVideoSync(handle, nullptr) == kErrParam);
    Require(sceCameraSetVideoSync(handle, reinterpret_cast<const CameraVideoSyncParameter*>(span.Guard())) == kErrParam);
    Require(sceCameraSetVideoSync(handle, straddleSync) == kErrParam);
    Require(errno == 71);

    errno = 71;
    Require(sceCameraSetVideoSyncInternal(handle, nullptr) == kErrParam);
    Require(sceCameraSetVideoSyncInternal(handle, reinterpret_cast<const CameraVideoSyncParameter*>(span.Guard())) == kErrParam);
    Require(sceCameraSetVideoSyncInternal(handle, straddleSync) == kErrParam);
    Require(errno == 71);

    auto* exactOpt = span.ExactEnd<std::uint32_t>();
    *exactOpt = 8;
    CameraVideoSyncParameter badOptSync{16, 1, exactOpt};
    errno = 71;
    Require(sceCameraSetVideoSyncInternal(handle, &badOptSync) == kErrParam);
    badOptSync.modeOption = span.Guard();
    Require(sceCameraSetVideoSyncInternal(handle, &badOptSync) == kErrParam);
    badOptSync.modeOption = span.Straddle<std::uint32_t>();
    Require(sceCameraSetVideoSyncInternal(handle, &badOptSync) == kErrParam);
    Require(errno == 71);
}

void CheckConfigBounds(std::int32_t handle, const GuardSpan& span) {
    CameraConfig initCfg{};
    initCfg.sizeThis = sizeof(CameraConfig);
    const ReadOnlyStruct<CameraConfig> roCfg(initCfg);

    for (auto fn : {sceCameraGetConfig, sceCameraGetDeviceConfig}) {
        errno = 71;
        Require(fn(handle, nullptr) == kErrParam);
        Require(fn(handle, reinterpret_cast<CameraConfig*>(span.Guard())) == kErrParam);
        Require(fn(handle, span.Straddle<CameraConfig>(sizeof(std::uint32_t), 1)) == kErrParam);
        Require(errno == 71);

        errno = 71;
        Require(fn(handle, roCfg.Ptr()) == kErrParam);
        Require(errno == 71);
        Require(roCfg.IsIntact());

        auto* exactCfg = span.ExactEnd<CameraConfig>();
        std::memset(exactCfg, 0, sizeof(*exactCfg));
        exactCfg->sizeThis = sizeof(CameraConfig);
        Require(fn(handle, exactCfg) == 0);
        Require(exactCfg->sizeThis == sizeof(CameraConfig));

        auto* straddleBody = span.Straddle<CameraConfig>(sizeof(CameraConfig), alignof(CameraConfig));
        std::memset(span.base, 0, span.pageSize);
        span.WritePrefix(straddleBody, initCfg);
        errno = 71;
        Require(fn(handle, straddleBody) == kErrParam);
        Require(errno == 71);
    }

    auto* exactSetCfg = span.ExactEnd<CameraConfig>();
    std::memset(exactSetCfg, 0, sizeof(*exactSetCfg));
    exactSetCfg->sizeThis = sizeof(CameraConfig);
    Require(sceCameraSetConfig(handle, exactSetCfg) == kErrNotConnected);
    Require(sceCameraSetConfigInternal(handle, exactSetCfg) == kErrNotConnected);
    Require(sceCameraSetConfig(handle, span.Straddle<CameraConfig>(sizeof(std::uint32_t), 1)) == kErrParam);
    Require(sceCameraSetConfigInternal(handle, reinterpret_cast<const CameraConfig*>(span.Guard())) == kErrParam);

    errno = 71;
    Require(sceCameraGetDeviceConfigWithoutHandle(nullptr) == kErrParam);
    Require(sceCameraGetDeviceConfigWithoutHandle(reinterpret_cast<CameraConfig*>(span.Guard())) == kErrParam);
    Require(sceCameraGetDeviceConfigWithoutHandle(span.Straddle<CameraConfig>(sizeof(std::uint32_t), 1)) == kErrParam);
    Require(sceCameraGetDeviceConfigWithoutHandle(roCfg.Ptr()) == kErrParam);
    Require(errno == 71);
    Require(roCfg.IsIntact());

    auto* straddleWoBody = span.Straddle<CameraConfig>(sizeof(CameraConfig), alignof(CameraConfig));
    std::memset(span.base, 0, span.pageSize);
    span.WritePrefix(straddleWoBody, initCfg);
    errno = 71;
    Require(sceCameraGetDeviceConfigWithoutHandle(straddleWoBody) == kErrParam);
    Require(errno == 71);

    auto* exactWo = span.ExactEnd<CameraConfig>();
    std::memset(exactWo, 0xff, sizeof(*exactWo));
    exactWo->sizeThis = sizeof(CameraConfig);
    Require(sceCameraGetDeviceConfigWithoutHandle(exactWo) == 0);
    Require(exactWo->sizeThis == 0);
}

void CheckAttributeBounds(std::int32_t handle, const GuardSpan& span, const ReadOnlyPage& roPage) {
    CameraAttribute initAttr{};
    initAttr.sizeThis = sizeof(CameraAttribute);
    initAttr.channel = 1;
    const ReadOnlyStruct<CameraAttribute> roAttr(initAttr);

    auto* straddleAttr = span.Straddle<CameraAttribute>(sizeof(CameraAttribute), alignof(CameraAttribute));
    span.WritePrefix(straddleAttr, initAttr);

    errno = 71;
    Require(sceCameraGetAttribute(handle, nullptr) == kErrParam);
    Require(sceCameraGetAttribute(handle, reinterpret_cast<CameraAttribute*>(span.Guard())) == kErrParam);
    Require(sceCameraGetAttribute(handle, straddleAttr) == kErrParam);
    Require(sceCameraGetAttribute(handle, roAttr.Ptr()) == kErrParam);
    Require(errno == 71);
    Require(roAttr.IsIntact());

    auto* exactAttr = span.ExactEnd<CameraAttribute>();
    std::memset(exactAttr, 0, sizeof(*exactAttr));
    exactAttr->sizeThis = sizeof(CameraAttribute);
    exactAttr->channel = 1;
    Require(sceCameraGetAttribute(handle, exactAttr) == 0);
    Require(exactAttr->contrast == 32);

    span.WritePrefix(straddleAttr, initAttr);
    Require(sceCameraSetAttribute(handle, nullptr) == kErrParam);
    Require(sceCameraSetAttribute(handle, reinterpret_cast<const CameraAttribute*>(span.Guard())) == kErrParam);
    Require(sceCameraSetAttribute(handle, straddleAttr) == kErrParam);
    *exactAttr = initAttr;
    Require(sceCameraSetAttribute(handle, exactAttr) == kErrNotConnected);

    const CameraAutoExposureGainTarget initAe{sizeof(CameraAutoExposureGainTarget), 0x10};
    const ReadOnlyStruct<CameraAutoExposureGainTarget> roAe(initAe);
    auto* straddleAeBody = span.Straddle<CameraAutoExposureGainTarget>(
        sizeof(CameraAutoExposureGainTarget), alignof(CameraAutoExposureGainTarget));
    span.WritePrefix(straddleAeBody, initAe);

    errno = 71;
    std::uint32_t validEnable = 0;
    Require(sceCameraGetAutoExposureGain(handle, 1, nullptr, nullptr) == kErrParam);
    Require(sceCameraGetAutoExposureGain(handle, 1, reinterpret_cast<std::uint32_t*>(span.Guard()), nullptr) == kErrParam);
    Require(sceCameraGetAutoExposureGain(handle, 1, span.Straddle<std::uint32_t>(), nullptr) == kErrParam);
    Require(sceCameraGetAutoExposureGain(handle, 1, roPage.As<std::uint32_t>(), nullptr) == kErrParam);
    Require(sceCameraGetAutoExposureGain(handle, 1, &validEnable, reinterpret_cast<CameraAutoExposureGainTarget*>(span.Guard())) == kErrParam);
    Require(sceCameraGetAutoExposureGain(handle, 1, &validEnable, span.Straddle<CameraAutoExposureGainTarget>(sizeof(std::uint32_t), 1)) == kErrParam);
    Require(sceCameraGetAutoExposureGain(handle, 1, &validEnable, straddleAeBody) == kErrParam);
    Require(sceCameraGetAutoExposureGain(handle, 1, &validEnable, roAe.Ptr()) == kErrParam);
    Require(errno == 71);
    Require(roAe.IsIntact());

    auto* exactAe = span.ExactEnd<CameraAutoExposureGainTarget>();
    *exactAe = initAe;
    Require(sceCameraGetAutoExposureGain(handle, 1, &validEnable, exactAe) == 0);
    Require(exactAe->sizeThis == 0 && exactAe->target == 0);

    span.WritePrefix(straddleAeBody, initAe);
    Require(sceCameraSetAutoExposureGain(handle, 1, 0, reinterpret_cast<const CameraAutoExposureGainTarget*>(span.Guard())) == kErrParam);
    Require(sceCameraSetAutoExposureGain(handle, 1, 0, span.Straddle<CameraAutoExposureGainTarget>(sizeof(std::uint32_t), 1)) == kErrParam);
    Require(sceCameraSetAutoExposureGain(handle, 1, 0, straddleAeBody) == kErrParam);
    *exactAe = initAe;
    Require(sceCameraSetAutoExposureGain(handle, 1, 0, exactAe) == kErrNotConnected);

    for (auto fn : {sceCameraGetAutoWhiteBalance, sceCameraGetDefectivePixelCancellation, sceCameraGetLensCorrection, sceCameraGetContrast, sceCameraGetSaturation, sceCameraGetSharpness}) {
        Require(fn(handle, 1, nullptr, nullptr) == kErrParam);
        Require(fn(handle, 1, reinterpret_cast<std::uint32_t*>(span.Guard()), nullptr) == kErrParam);
        Require(fn(handle, 1, span.Straddle<std::uint32_t>(), nullptr) == kErrParam);
        Require(fn(handle, 1, roPage.As<std::uint32_t>(), nullptr) == kErrParam);
        Require(roPage.IsIntact(sizeof(std::uint32_t)));
        auto* out = span.ExactEnd<std::uint32_t>();
        *out = 99;
        Require(fn(handle, 1, out, nullptr) == 0);
    }

    Require(sceCameraGetHue(handle, 1, reinterpret_cast<std::int32_t*>(span.Guard()), nullptr) == kErrParam);
    Require(sceCameraGetHue(handle, 1, span.Straddle<std::int32_t>(), nullptr) == kErrParam);
    Require(sceCameraGetHue(handle, 1, roPage.As<std::int32_t>(), nullptr) == kErrParam);
    auto* exactHue = span.ExactEnd<std::int32_t>();
    Require(sceCameraGetHue(handle, 1, exactHue, nullptr) == 0);
    Require(*exactHue == 1);

    Require(sceCameraGetExposureGain(handle, 1, reinterpret_cast<CameraExposureGain*>(span.Guard()), nullptr) == kErrParam);
    Require(sceCameraGetExposureGain(handle, 1, span.Straddle<CameraExposureGain>(), nullptr) == kErrParam);
    Require(sceCameraGetExposureGain(handle, 1, roPage.As<CameraExposureGain>(), nullptr) == kErrParam);
    auto* exactEg = span.ExactEnd<CameraExposureGain>();
    Require(sceCameraGetExposureGain(handle, 1, exactEg, nullptr) == 0);
    Require(sceCameraSetExposureGain(handle, 1, reinterpret_cast<const CameraExposureGain*>(span.Guard()), nullptr) == kErrParam);
    Require(sceCameraSetExposureGain(handle, 1, span.Straddle<CameraExposureGain>(), nullptr) == kErrParam);
    Require(sceCameraSetExposureGain(handle, 1, exactEg, nullptr) == kErrNotConnected);

    Require(sceCameraGetWhiteBalance(handle, 1, reinterpret_cast<CameraWhiteBalance*>(span.Guard()), nullptr) == kErrParam);
    Require(sceCameraGetWhiteBalance(handle, 1, span.Straddle<CameraWhiteBalance>(), nullptr) == kErrParam);
    Require(sceCameraGetWhiteBalance(handle, 1, roPage.As<CameraWhiteBalance>(), nullptr) == kErrParam);
    auto* exactWb = span.ExactEnd<CameraWhiteBalance>();
    Require(sceCameraGetWhiteBalance(handle, 1, exactWb, nullptr) == 0);
    Require(sceCameraSetWhiteBalance(handle, 1, reinterpret_cast<const CameraWhiteBalance*>(span.Guard()), nullptr) == kErrParam);
    Require(sceCameraSetWhiteBalance(handle, 1, span.Straddle<CameraWhiteBalance>(), nullptr) == kErrParam);
    Require(sceCameraSetWhiteBalance(handle, 1, exactWb, nullptr) == kErrNotConnected);

    Require(sceCameraGetGamma(handle, 1, reinterpret_cast<CameraGamma*>(span.Guard()), nullptr) == kErrParam);
    Require(sceCameraGetGamma(handle, 1, span.Straddle<CameraGamma>(), nullptr) == kErrParam);
    Require(sceCameraGetGamma(handle, 1, roPage.As<CameraGamma>(), nullptr) == kErrParam);
    auto* exactGamma = span.ExactEnd<CameraGamma>();
    Require(sceCameraGetGamma(handle, 1, exactGamma, nullptr) == 0);
    Require(sceCameraSetGamma(handle, 1, reinterpret_cast<const CameraGamma*>(span.Guard()), nullptr) == kErrParam);
    Require(sceCameraSetGamma(handle, 1, span.Straddle<CameraGamma>(), nullptr) == kErrParam);
    Require(sceCameraSetGamma(handle, 1, exactGamma, nullptr) == kErrNotConnected);
    Require(roPage.IsIntact(sizeof(CameraGamma)));
}

void CheckDeviceAndFrameBounds(std::int32_t handle, const GuardSpan& span, const ReadOnlyPage& roPage) {
    const CameraDeviceInfo validInfo{sizeof(CameraDeviceInfo), 1, 0, 0};
    auto* straddleInfo = span.Straddle<CameraDeviceInfo>(sizeof(CameraDeviceInfo), alignof(CameraDeviceInfo));
    span.WritePrefix(straddleInfo, validInfo);
    Require(sceCameraGetDeviceInfo(0, nullptr) == kErrParam);
    Require(sceCameraGetDeviceInfo(0, reinterpret_cast<const CameraDeviceInfo*>(span.Guard())) == kErrParam);
    Require(sceCameraGetDeviceInfo(0, straddleInfo) == kErrParam);
    auto* exactInfo = span.ExactEnd<CameraDeviceInfo>();
    *exactInfo = validInfo;
    Require(sceCameraGetDeviceInfo(0, exactInfo) == kErrNotConnected);

    const CameraGetCalibrationDataParameter validCalib{sizeof(CameraGetCalibrationDataParameter), 0, 1};
    auto* straddleCalib = span.Straddle<CameraGetCalibrationDataParameter>(
        sizeof(CameraGetCalibrationDataParameter), alignof(CameraGetCalibrationDataParameter));
    span.WritePrefix(straddleCalib, validCalib);
    std::uint8_t calibOut[16]{};
    Require(sceCameraGetCalibrationData(nullptr, calibOut) == kErrParam);
    Require(sceCameraGetCalibrationData(reinterpret_cast<const CameraGetCalibrationDataParameter*>(span.Guard()), calibOut) == kErrParam);
    Require(sceCameraGetCalibrationData(straddleCalib, calibOut) == kErrParam);
    auto* exactCalib = span.ExactEnd<CameraGetCalibrationDataParameter>();
    *exactCalib = validCalib;
    Require(sceCameraGetCalibrationData(exactCalib, calibOut) == kErrNotConnected);

    Require(sceCameraGetMmapConnectedCount(nullptr) == kErrParam);
    Require(sceCameraGetMmapConnectedCount(reinterpret_cast<std::uint32_t*>(span.Guard())) == kErrParam);
    Require(sceCameraGetMmapConnectedCount(span.Straddle<std::uint32_t>()) == kErrParam);
    Require(sceCameraGetMmapConnectedCount(roPage.As<std::uint32_t>()) == kErrParam);
    Require(roPage.IsIntact(sizeof(std::uint32_t)));
    auto* exactCount = span.ExactEnd<std::uint32_t>();
    *exactCount = 7;
    Require(sceCameraGetMmapConnectedCount(exactCount) == 0);
    Require(*exactCount == 0);

    CameraFrameData validFrame{};
    validFrame.sizeThis = sizeof(CameraFrameData);
    validFrame.status[0] = 1;
    validFrame.status[1] = 1;
    auto* straddleFrame = span.Straddle<CameraFrameData>(sizeof(CameraFrameData), alignof(CameraFrameData));
    span.WritePrefix(straddleFrame, validFrame);

    Require(sceCameraIsValidFrameData(handle, nullptr) == kErrParam);
    Require(sceCameraIsValidFrameData(handle, reinterpret_cast<const CameraFrameData*>(span.Guard())) == kErrParam);
    Require(sceCameraIsValidFrameData(handle, straddleFrame) == kErrParam);
    auto* exactFrame = span.ExactEnd<CameraFrameData>();
    *exactFrame = validFrame;
    Require(sceCameraIsValidFrameData(handle, exactFrame) == 1);

    const ReadOnlyStruct<CameraFrameData> roFrame(validFrame);
    auto* statusStraddle = reinterpret_cast<CameraFrameData*>(span.Guard() - offsetof(CameraFrameData, status) - 4);
    span.WritePrefix(statusStraddle, validFrame);
    errno = 71;
    Require(sceCameraGetFrameData(handle, nullptr) == kErrParam);
    Require(sceCameraGetFrameData(handle, reinterpret_cast<CameraFrameData*>(span.Guard())) == kErrParam);
    Require(sceCameraGetFrameData(handle, statusStraddle) == kErrParam);
    Require(sceCameraGetFrameData(handle, roFrame.Ptr()) == kErrParam);
    Require(errno == 71);
    Require(roFrame.IsIntact());

    Require(sceCameraGetFrameData(handle, exactFrame) == kErrNotOpen);
    Require(exactFrame->status[0] == UINT32_MAX && exactFrame->status[1] == UINT32_MAX);

    Require(sceCameraAudioGetData(nullptr) == kErrParam);
    Require(sceCameraAudioGetData(span.Guard()) == kErrParam);
    Require(sceCameraAudioGetData(span.Guard() - 1) == 0);
    Require(sceCameraAudioGetData2(nullptr) == kErrParam);
    Require(sceCameraAudioGetData2(span.Guard()) == kErrParam);
    Require(sceCameraAudioGetData2(span.Guard() - 1) == 0);
}

}

int main() {
    const GuardSpan span;
    const ReadOnlyPage roPage;

    const int handle = sceCameraOpen(kSystemUser, 0, 0, nullptr);
    Require(handle > 0);

    CheckStartAndSyncBounds(handle, span);
    CheckConfigBounds(handle, span);
    CheckAttributeBounds(handle, span, roPage);
    CheckDeviceAndFrameBounds(handle, span, roPage);

    Require(sceCameraClose(handle) == 0);
    return 0;
}
