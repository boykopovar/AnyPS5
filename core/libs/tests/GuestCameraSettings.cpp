#include "prx/libSceCamera/libSceCamera.hpp"
#include <cerrno>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/mman.h>
#endif

using GetU32 = int(APS5_VABI*)(std::int32_t, std::uint32_t, std::uint32_t*, void*);
using SetU32 = int(APS5_VABI*)(std::int32_t, std::uint32_t, std::uint32_t, const void*);

namespace {

constexpr int ErrorParam = static_cast<int>(0x802E0000u);
constexpr int ErrorNotInit = static_cast<int>(0x802E0002u);
constexpr int ErrorNotOpen = static_cast<int>(0x802E0004u);
constexpr int ErrorNotConnected = static_cast<int>(0x802E0010u);
constexpr int ErrorFatal = static_cast<int>(0x802E00FFu);
constexpr std::uint32_t Channel0 = 1;
constexpr std::uint32_t Channel1 = 2;
constexpr std::uint32_t ChannelBoth = 3;

using AudioGetData = int (APS5_VABI*)(void*);

AudioGetData ResolveAudio(const char* name) {
#ifdef _WIN32
    void* symbol = reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA("libSceCamera.prx"), name));
#else
    void* symbol = dlsym(RTLD_DEFAULT, name);
#endif
    if (!symbol) {
        std::fprintf(stderr, "%s is not exported by libSceCamera\n", name);
        std::abort();
    }
    return reinterpret_cast<AudioGetData>(symbol);
}

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "Camera settings: %s\n", message);
        std::abort();
    }
}

void CheckAudioAfterOpen() {
    std::array<std::uint8_t, 64> data{};
    data.fill(0xA5);
    for (const char* name : {"sceCameraAudioGetData", "sceCameraAudioGetData2"}) {
        const AudioGetData getData = ResolveAudio(name);
        Require(getData(nullptr) == ErrorParam, "camera audio data must reject a null buffer");
        Require(getData(reinterpret_cast<void*>(0x10)) == ErrorParam, "camera audio data must reject an inaccessible buffer");
        errno = 71;
        Require(getData(reinterpret_cast<void*>(0x10)) == ErrorParam, "inaccessible audio buffer");
        Require(errno == 71, "errno preserved");
        Require(getData(data.data()) == 0, "camera audio data must answer 0 after the failed open");
    }
    for (const std::uint8_t byte : data) Require(byte == 0xA5, "camera audio data must not be written");
    Require(sceCameraAudioReset() == 0, "camera audio reset must answer 0");
    Require(sceCameraAudioClose() == 0, "camera audio close must answer 0");
}

void CheckInternalCalls() {
    Require(sceCameraDeviceOpen() == 0, "the device open call must answer 0");
    Require(sceCameraSetAttributeInternal() == 0, "the internal attribute call must answer 0");
}

CameraConfig SizedConfig() {
    CameraConfig config;
    std::memset(&config, 0x5a, sizeof(config));
    config.sizeThis = sizeof(CameraConfig);
    return config;
}

void CheckBeforeOpen() {
    std::uint32_t value = 0;
    CameraConfig config = SizedConfig();
    const CameraDeviceInfo info{sizeof(CameraDeviceInfo), 1, 0, 0};
    Require(sceCameraGetContrast(1, Channel0, &value, nullptr) == ErrorNotOpen, "a getter before open must report NOT_OPEN");
    Require(sceCameraSetContrast(1, Channel0, 1, nullptr) == ErrorNotOpen, "a setter before open must report NOT_OPEN");
    Require(sceCameraGetConfig(1, &config) == ErrorNotOpen, "reading the configuration before open must report NOT_OPEN");
    Require(sceCameraGetDeviceConfigWithoutHandle(&config) == ErrorNotOpen, "reading the device configuration before open must report NOT_OPEN");
    Require(sceCameraGetMmapConnectedCount(&value) == ErrorNotOpen, "the mapped device count before open must report NOT_OPEN");
    Require(sceCameraGetDeviceInfo(0, &info) == ErrorNotInit, "device info before open must report NOT_INIT");
    Require(sceCameraGetProductInfo(&value) == ErrorNotInit, "product info before open must report NOT_INIT");
    Require(sceCameraGetRegistryInfo(&value) == ErrorNotInit, "registry info before open must report NOT_INIT");
    errno = 71;
    Require(sceCameraGetAttribute(1, reinterpret_cast<CameraAttribute*>(0x10)) == ErrorParam, "unmapped attribute pointer must report PARAM");
    Require(errno == 71, "errno preserved");
}

void CheckGetter(GetU32 get, std::uint32_t expected, const char* message) {
    std::uint32_t value = 0x5a5a5a5a;
    Require(get(1, Channel1, &value, nullptr) == 0 && value == expected, message);
    value = 0x5a5a5a5a;
    std::uint32_t option = 0;
    Require(get(0, Channel0, &value, nullptr) == ErrorParam, "a getter must reject handle 0");
    Require(get(99, Channel0, &value, nullptr) == ErrorNotOpen && value == 0x5a5a5a5a, "a fabricated handle must not read settings");
    Require(get(1, 0, &value, nullptr) == ErrorParam, "a getter must reject channel 0");
    Require(get(1, ChannelBoth, &value, nullptr) == ErrorParam, "a getter must reject both channels");
    Require(get(1, 4, &value, nullptr) == ErrorParam, "a getter must reject channel 4");
    Require(get(1, 0xFFFFFFFFu, &value, nullptr) == ErrorParam, "a getter must reject invalid channel");
    Require(get(1, Channel0, nullptr, nullptr) == ErrorParam, "a getter must reject a null result");
    Require(get(1, Channel0, &value, &option) == ErrorParam, "a getter must reject an option");
    Require(value == 0x5a5a5a5a, "a refused getter must not write its result");
    errno = 71;
    Require(get(1, Channel0, reinterpret_cast<std::uint32_t*>(0x10), nullptr) == ErrorParam, "a getter must reject an unmapped pointer");
    Require(errno == 71, "errno preserved");
}

void CheckExposureDefaults(std::uint32_t channel) {
    CameraAttribute attribute{};
    attribute.sizeThis = sizeof(attribute);
    attribute.channel = channel;
    Require(sceCameraGetAttribute(1, &attribute) == 0, "the channel attributes must be readable");
    Require(attribute.exposureGain.exposure == 83 && attribute.exposureGain.gain == 100,
            "the aggregate exposure defaults are wrong");

    CameraExposureGain exposure{9, 9, 9, 9};
    Require(sceCameraGetExposureGain(1, channel, &exposure, nullptr) == 0,
            "the channel exposure must be readable");
    Require(exposure.exposureControl == 0 && exposure.exposure == 20 &&
                exposure.gain == 100 && exposure.mode == 0,
            "the standalone exposure defaults are wrong");
}

void CheckGetters() {
    CheckGetter(sceCameraGetAutoWhiteBalance, 0, "automatic white balance must be off");
    CheckGetter(sceCameraGetDefectivePixelCancellation, 0, "defective pixel cancellation must be off");
    CheckGetter(sceCameraGetLensCorrection, 0, "lens correction must be off");
    CheckGetter(sceCameraGetContrast, 32, "the contrast must be 32");
    CheckGetter(sceCameraGetSaturation, 64, "the saturation must be 64");
    CheckGetter(sceCameraGetSharpness, 1, "the sharpness must be 1");
    std::int32_t hue = 0;
    Require(sceCameraGetHue(1, Channel0, &hue, nullptr) == 0 && hue == 1, "the hue must be 1");
    errno = 71;
    Require(sceCameraGetHue(1, Channel0, reinterpret_cast<std::int32_t*>(0x10), nullptr) == ErrorParam, "an unmapped hue pointer must report PARAM");
    Require(errno == 71, "errno preserved");
    CheckExposureDefaults(Channel0);
    CheckExposureDefaults(Channel1);
    errno = 71;
    Require(sceCameraGetExposureGain(1, Channel0, reinterpret_cast<CameraExposureGain*>(0x10), nullptr) == ErrorParam, "an unmapped exposure pointer must report PARAM");
    Require(errno == 71, "errno preserved");
    CameraWhiteBalance balance{9, 9, 9, 9};
    Require(sceCameraGetWhiteBalance(1, Channel0, &balance, nullptr) == 0, "the white balance must be readable");
    Require(balance.whiteBalanceControl == 0 && balance.gainRed == 768 && balance.gainBlue == 768 && balance.gainGreen == 512, "the white balance defaults are wrong");
    errno = 71;
    Require(sceCameraGetWhiteBalance(1, Channel0, reinterpret_cast<CameraWhiteBalance*>(0x10), nullptr) == ErrorParam, "an unwritable white balance pointer must be rejected");
    Require(errno == 71, "errno was altered on unwritable white balance pointer");
    alignas(16) CameraWhiteBalance balanceBuffer[3] = {{9, 9, 9, 9}, {9, 9, 9, 9}, {9, 9, 9, 9}};
    Require(sceCameraGetWhiteBalance(1, Channel0, &balanceBuffer[1], nullptr) == 0, "reading white balance to buffer failed");
    Require(balanceBuffer[0].whiteBalanceControl == 9 && balanceBuffer[1].whiteBalanceControl == 0 && balanceBuffer[1].gainRed == 768 && balanceBuffer[2].whiteBalanceControl == 9, "adjacent memory was corrupted");
    CameraGamma gamma;
    std::memset(&gamma, 0x5a, sizeof(gamma));
    Require(sceCameraGetGamma(1, Channel0, &gamma, nullptr) == 0 && gamma.gammaControl == 0 && gamma.value == 4 && gamma.reserved[15] == 0, "the gamma defaults are wrong");
    errno = 71;
    Require(sceCameraGetGamma(1, Channel0, reinterpret_cast<CameraGamma*>(0x10), nullptr) == ErrorParam, "an unmapped gamma pointer must report PARAM");
    Require(errno == 71, "errno preserved");
    std::uint32_t enable = 9;
    CameraAutoExposureGainTarget target{sizeof(CameraAutoExposureGainTarget), 0x10};
    Require(sceCameraGetAutoExposureGain(1, Channel0, &enable, &target) == 0 && enable == 0, "automatic exposure must be off");
    Require(target.sizeThis == 0 && target.target == 0, "the automatic exposure target must be cleared");
    target.sizeThis = 4;
    Require(sceCameraGetAutoExposureGain(1, Channel0, &enable, &target) == ErrorParam, "a target of the wrong size must be rejected");
    Require(sceCameraGetAutoExposureGain(1, Channel0, &enable, nullptr) == 0, "automatic exposure must be readable without a target");
    errno = 71;
    Require(sceCameraGetAutoExposureGain(1, Channel0, reinterpret_cast<std::uint32_t*>(0x10), nullptr) == ErrorParam, "an unwritable enable pointer must report PARAM");
    Require(errno == 71, "errno was altered on unwritable enable pointer");
    Require(sceCameraGetAutoExposureGain(1, Channel0, &enable, reinterpret_cast<CameraAutoExposureGainTarget*>(0x10)) == ErrorParam, "an unwritable target pointer must report PARAM");
    Require(errno == 71, "errno was altered on unwritable target pointer");
    alignas(16) std::uint32_t enableBuffer[3] = {0x5a5a5a5a, 0x5a5a5a5a, 0x5a5a5a5a};
    alignas(16) CameraAutoExposureGainTarget targetBuffer[3] = {
        {0x5a5a5a5a, 0x5a5a5a5a},
        {sizeof(CameraAutoExposureGainTarget), 0x10},
        {0x5a5a5a5a, 0x5a5a5a5a}
    };
    Require(sceCameraGetAutoExposureGain(1, Channel0, &enableBuffer[1], &targetBuffer[1]) == 0, "reading auto exposure gain to buffer failed");
    Require(enableBuffer[0] == 0x5a5a5a5a && enableBuffer[1] == 0 && enableBuffer[2] == 0x5a5a5a5a, "adjacent enable memory was corrupted");
    Require(targetBuffer[0].sizeThis == 0x5a5a5a5a && targetBuffer[1].sizeThis == 0 && targetBuffer[1].target == 0 && targetBuffer[2].sizeThis == 0x5a5a5a5a, "adjacent target memory was corrupted");
}

void CheckAttribute() {
    alignas(CameraAttribute) std::array<std::uint8_t, 128> buffer{};
    buffer.fill(0x5a);
    auto* attribute = reinterpret_cast<CameraAttribute*>(buffer.data());
    attribute->sizeThis = sizeof(CameraAttribute);
    attribute->channel = Channel1;
    Require(sceCameraGetAttribute(1, attribute) == 0, "the attributes must be readable");
    Require(attribute->sizeThis == sizeof(CameraAttribute) && attribute->channel == Channel1, "the attribute header must be kept");
    Require(attribute->framePosition.x == 0 && attribute->exposureGain.exposure == 83 && attribute->exposureGain.gain == 100, "the attribute exposure is wrong");
    Require(attribute->whiteBalance.gainRed == 768 && attribute->whiteBalance.gainGreen == 512 && attribute->gamma.value == 4, "the attribute colour defaults are wrong");
    Require(attribute->saturation == 64 && attribute->contrast == 32 && attribute->sharpness == 1 && attribute->hue == 1 && attribute->reserved[3] == 0, "the attribute levels are wrong");
    for (std::size_t i = sizeof(CameraAttribute); i < buffer.size(); ++i) {
        Require(buffer[i] == 0x5a, "bytes after 112-byte struct must stay untouched");
    }
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(page != nullptr, "VirtualAlloc failed");
#else
    void* page = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED, "mmap failed");
#endif
    auto* roAttribute = static_cast<CameraAttribute*>(page);
    roAttribute->sizeThis = sizeof(CameraAttribute);
    roAttribute->channel = Channel0;
#ifdef _WIN32
    DWORD previousProtect;
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &previousProtect) != 0, "VirtualProtect failed");
#else
    Require(mprotect(page, 4096, PROT_READ) == 0, "mprotect failed");
#endif
    errno = 71;
    Require(sceCameraGetAttribute(1, roAttribute) == ErrorParam, "read-only attribute pointer must report PARAM");
    Require(errno == 71, "errno preserved");
#ifdef _WIN32
    VirtualFree(page, 0, MEM_RELEASE);
#else
    munmap(page, 4096);
#endif
    errno = 71;
    Require(sceCameraGetAttribute(1, reinterpret_cast<CameraAttribute*>(0x10)) == ErrorParam, "an unmapped attribute pointer must report PARAM");
    Require(errno == 71, "errno preserved");
    attribute->channel = ChannelBoth;
    Require(sceCameraGetAttribute(1, attribute) == ErrorParam, "reading both channels at once must be rejected");
    Require(sceCameraSetAttribute(1, attribute) == ErrorNotConnected, "writing both channels must report NOT_CONNECTED");
    attribute->channel = 4;
    Require(sceCameraSetAttribute(1, attribute) == ErrorParam, "an unknown channel must be rejected");
    attribute->channel = Channel0;
    attribute->sizeThis = sizeof(CameraAttribute) - 4;
    Require(sceCameraGetAttribute(1, attribute) == ErrorParam && sceCameraSetAttribute(1, attribute) == ErrorParam, "an attribute of the wrong size must be rejected");
    Require(sceCameraGetAttribute(1, nullptr) == ErrorParam && sceCameraSetAttribute(1, nullptr) == ErrorParam, "a null attribute must be rejected");
    errno = 71;
    Require(sceCameraSetAttribute(1, reinterpret_cast<const CameraAttribute*>(0x10)) == ErrorParam, "unreadable attribute rejected");
    Require(errno == 71, "errno preserved");
}

void CheckSetter(SetU32 set, std::uint32_t largestValue) {
    std::uint32_t option = 0;
    Require(set(1, ChannelBoth, largestValue, nullptr) == ErrorNotConnected, "a setter must report NOT_CONNECTED");
    Require(set(0, Channel0, 0, nullptr) == ErrorParam, "a setter must reject handle 0");
    Require(set(1, 0, 0, nullptr) == ErrorParam, "a setter must reject channel 0");
    Require(set(1, 4, 0, nullptr) == ErrorParam, "a setter must reject channel 4");
    Require(set(1, 0xFFFFFFFFu, 0, nullptr) == ErrorParam, "a setter must reject invalid channel");
    Require(set(1, Channel0, 0, &option) == ErrorParam, "a setter must reject an option");
    if (largestValue != UINT32_MAX) Require(set(1, Channel0, largestValue + 1, nullptr) == ErrorParam, "a setter must reject a value past its range");
}

void CheckSetters() {
    CheckSetter(sceCameraSetAutoWhiteBalance, UINT32_MAX);
    CheckSetter(sceCameraSetContrast, UINT32_MAX);
    CheckSetter(sceCameraSetSaturation, UINT32_MAX);
    CheckSetter(sceCameraSetDefectivePixelCancellation, 1);
    CheckSetter(sceCameraSetDefectivePixelCancellationInternal, 2);
    CheckSetter(sceCameraSetLensCorrection, 1);
    CheckSetter(sceCameraSetLensCorrectionInternal, 2);
    CheckSetter(sceCameraSetSharpness, 10);
    Require(sceCameraSetHue(1, Channel0, -5, nullptr) == ErrorNotConnected, "a hue change must report NOT_CONNECTED");
    const CameraExposureGain exposure{};
    const CameraWhiteBalance balance{};
    const CameraGamma gamma{};
    Require(sceCameraSetExposureGain(1, Channel0, &exposure, nullptr) == ErrorNotConnected, "an exposure change must report NOT_CONNECTED");
    Require(sceCameraSetWhiteBalance(1, Channel0, &balance, nullptr) == ErrorNotConnected, "a white balance change must report NOT_CONNECTED");
    Require(sceCameraSetGamma(1, Channel0, &gamma, nullptr) == ErrorNotConnected, "a gamma change must report NOT_CONNECTED");
    Require(sceCameraSetExposureGain(1, Channel0, nullptr, nullptr) == ErrorParam, "a null exposure must be rejected");
    Require(sceCameraSetWhiteBalance(1, Channel0, nullptr, nullptr) == ErrorParam, "a null white balance must be rejected");
    Require(sceCameraSetGamma(1, Channel0, nullptr, nullptr) == ErrorParam, "a null gamma must be rejected");
    errno = 71;
    Require(sceCameraSetExposureGain(1, Channel0, reinterpret_cast<const CameraExposureGain*>(0x10), nullptr) == ErrorParam && errno == 71, "an unmapped exposure must be rejected");
    Require(sceCameraSetWhiteBalance(1, Channel0, reinterpret_cast<const CameraWhiteBalance*>(0x10), nullptr) == ErrorParam && errno == 71, "an unmapped white balance must be rejected");
    Require(sceCameraSetGamma(1, Channel0, reinterpret_cast<const CameraGamma*>(0x10), nullptr) == ErrorParam && errno == 71, "an unmapped gamma must be rejected");
    CameraAutoExposureGainTarget target{sizeof(CameraAutoExposureGainTarget), 0x20};
    Require(sceCameraSetAutoExposureGain(1, Channel0, 1, &target) == ErrorNotConnected, "the largest exposure target must be accepted");
    Require(sceCameraSetAutoExposureGain(1, Channel0, 1, nullptr) == ErrorNotConnected, "automatic exposure without a target must be accepted");
    for (const std::uint32_t accepted : {0x0u, 0x2u, 0x4u, 0x6u, 0x8u, 0x10u, 0x12u, 0x14u, 0x16u, 0x20u}) {
        target.target = accepted;
        Require(sceCameraSetAutoExposureGain(1, Channel0, 1, &target) == ErrorNotConnected, "a listed exposure target must be accepted");
    }
    for (const std::uint32_t refused : {0x1u, 0xAu, 0xCu, 0xEu, 0x11u, 0x18u, 0x1Au, 0x1Cu, 0x1Eu, 0x22u}) {
        target.target = refused;
        Require(sceCameraSetAutoExposureGain(1, Channel0, 1, &target) == ErrorParam, "an unlisted exposure target must be rejected");
    }
    target = {4, 0x10};
    Require(sceCameraSetAutoExposureGain(1, Channel0, 1, &target) == ErrorParam, "an exposure target of the wrong size must be rejected");
    errno = 71;
    Require(sceCameraSetAutoExposureGain(1, Channel0, 1, reinterpret_cast<const CameraAutoExposureGainTarget*>(0x10)) == ErrorParam, "an unmapped exposure target must be rejected");
    Require(errno == 71, "errno must be preserved");
}

void CheckExposureWritePreservesDefaults() {
    CheckExposureDefaults(Channel0);
    CheckExposureDefaults(Channel1);
    const CameraExposureGain requested{1, 37, 41, 2};
    for (const std::uint32_t channel : {Channel0, Channel1}) {
        CameraExposureGain input = requested;
        Require(sceCameraSetExposureGain(1, channel, &input, nullptr) == ErrorNotConnected,
                "an exposure update must report NOT_CONNECTED");
        Require(input.exposureControl == requested.exposureControl && input.exposure == requested.exposure &&
                    input.gain == requested.gain && input.mode == requested.mode,
                "a refused exposure update changed caller input");
    }
    CheckExposureDefaults(Channel0);
    CheckExposureDefaults(Channel1);
}

void CheckConfig() {
    CameraConfig config = SizedConfig();
    Require(sceCameraGetConfig(1, &config) == 0 && config.configType == 1, "the configuration must be type 1");
    for (const CameraConfigExtension& extension : config.extension) {
        Require(extension.formatLevel[0] == 0 && extension.formatLevel[1] == 4 && extension.formatLevel[3] == 4, "the default formats are wrong");
        Require(extension.resolution == 0 && extension.framerate == 60 && extension.width == 0 && extension.baseOption == nullptr, "the default mode is wrong");
    }
    errno = 71;
    Require(sceCameraGetConfig(1, reinterpret_cast<CameraConfig*>(0x10)) == ErrorParam, "an unwritable config pointer must be rejected");
    Require(errno == 71, "errno was altered on unwritable config pointer");
    alignas(16) CameraConfig getConfigBuffer[3];
    std::memset(getConfigBuffer, 0x5a, sizeof(getConfigBuffer));
    getConfigBuffer[1] = SizedConfig();
    Require(sceCameraGetConfig(1, &getConfigBuffer[1]) == 0, "reading config to buffer failed");
    Require(getConfigBuffer[0].sizeThis == 0x5a5a5a5a && getConfigBuffer[1].sizeThis == sizeof(CameraConfig) && getConfigBuffer[1].configType == 1 && getConfigBuffer[2].sizeThis == 0x5a5a5a5a, "adjacent memory was corrupted");
    Require(sceCameraSetConfig(1, &config) == ErrorNotConnected, "a new configuration must report NOT_CONNECTED");
    Require(sceCameraSetConfigInternal(1, &config) == ErrorNotConnected, "an internal configuration must report NOT_CONNECTED");
    errno = 71;
    Require(sceCameraSetConfig(1, reinterpret_cast<CameraConfig*>(0x10)) == ErrorParam, "an unreadable config pointer must be rejected");
    Require(errno == 71, "errno was altered on unreadable config pointer");
    errno = 71;
    Require(sceCameraSetConfigInternal(1, reinterpret_cast<CameraConfig*>(0x10)) == ErrorParam, "an unreadable internal config pointer must be rejected");
    Require(errno == 71, "errno was altered on unreadable internal config pointer");
    config = SizedConfig();
    Require(sceCameraGetDeviceConfig(1, &config) == 0 && config.sizeThis == sizeof(CameraConfig) && config.configType == 0, "the device configuration must be empty");
    Require(config.extension[1].baseOption == nullptr, "the device configuration must be cleared");
    errno = 71;
    Require(sceCameraGetDeviceConfig(1, reinterpret_cast<CameraConfig*>(0x10)) == ErrorParam, "an unwritable device config pointer must be rejected");
    Require(errno == 71, "errno was altered on unwritable device config pointer");
    alignas(16) CameraConfig configBuffer[3];
    std::memset(configBuffer, 0x5a, sizeof(configBuffer));
    configBuffer[1] = SizedConfig();
    Require(sceCameraGetDeviceConfig(1, &configBuffer[1]) == 0, "reading device config to buffer failed");
    Require(configBuffer[0].sizeThis == 0x5a5a5a5a && configBuffer[1].sizeThis == sizeof(CameraConfig) && configBuffer[2].sizeThis == 0x5a5a5a5a, "adjacent memory was corrupted");
    config = SizedConfig();
    Require(sceCameraGetDeviceConfigWithoutHandle(&config) == 0 && config.sizeThis == 0 && config.configType == 0, "the handleless device configuration must be cleared");
    errno = 71;
    Require(sceCameraGetDeviceConfigWithoutHandle(reinterpret_cast<CameraConfig*>(0x10)) == ErrorParam, "an unwritable handleless device config pointer must be rejected");
    Require(errno == 71, "errno was altered on unwritable handleless device config pointer");
    alignas(16) CameraConfig handlelessBuffer[3];
    std::memset(handlelessBuffer, 0x5a, sizeof(handlelessBuffer));
    handlelessBuffer[1] = SizedConfig();
    Require(sceCameraGetDeviceConfigWithoutHandle(&handlelessBuffer[1]) == 0, "reading handleless device config to buffer failed");
    Require(handlelessBuffer[0].sizeThis == 0x5a5a5a5a && handlelessBuffer[1].sizeThis == 0 && handlelessBuffer[2].sizeThis == 0x5a5a5a5a, "adjacent memory was corrupted");
    config = SizedConfig();
    config.sizeThis = 96;
    Require(sceCameraGetConfig(1, &config) == ErrorParam && sceCameraSetConfig(1, &config) == ErrorParam, "a configuration of the wrong size must be rejected");
    Require(sceCameraGetDeviceConfig(1, &config) == ErrorParam && sceCameraGetDeviceConfigWithoutHandle(&config) == ErrorParam, "a device configuration of the wrong size must be rejected");
    Require(sceCameraGetConfig(0, nullptr) == ErrorParam && sceCameraSetConfigInternal(1, nullptr) == ErrorParam, "a missing configuration must be rejected");
}

void CheckDevice() {
    CameraDeviceInfo info{sizeof(CameraDeviceInfo), 1, 0, 0};
    std::array<std::uint8_t, 64> out{};
    Require(sceCameraGetDeviceInfo(0, &info) == ErrorNotConnected, "device info must report NOT_CONNECTED");
    Require(sceCameraGetDeviceInfo(1, &info) == ErrorParam, "a reserved value other than 0 must be rejected");
    info.infoRevision = 2;
    Require(sceCameraGetDeviceInfo(0, &info) == ErrorParam, "an unknown info revision must be rejected");
    Require(sceCameraGetDeviceInfo(0, nullptr) == ErrorParam, "null device info must be rejected");
    Require(sceCameraGetProductInfo(out.data()) == ErrorNotConnected && sceCameraGetRegistryInfo(out.data()) == ErrorNotConnected, "product and registry info must report NOT_CONNECTED");
    Require(sceCameraGetProductInfo(nullptr) == ErrorParam && sceCameraGetRegistryInfo(nullptr) == ErrorParam, "null product or registry info must be rejected");
    std::uint32_t count = 9;
    Require(sceCameraGetMmapConnectedCount(&count) == 0 && count == 0, "no camera may be mapped");
    Require(sceCameraGetMmapConnectedCount(nullptr) == ErrorParam, "a null count must be rejected");
    Require(sceCameraGetCalibDataFromDevice(1, out.data()) == ErrorNotConnected, "device calibration must report NOT_CONNECTED");
    CameraGetCalibrationDataParameter param{sizeof(CameraGetCalibrationDataParameter), 0, 1};
    Require(sceCameraGetCalibrationData(&param, out.data()) == ErrorNotConnected, "calibration data must report NOT_CONNECTED");
    Require(sceCameraGetCalibrationData(&param, nullptr) == ErrorParam && sceCameraGetCalibrationData(nullptr, out.data()) == ErrorParam, "missing calibration arguments must be rejected");
    for (const CameraGetCalibrationDataParameter refused : {CameraGetCalibrationDataParameter{8, 0, 0}, CameraGetCalibrationDataParameter{12, 1, 0}, CameraGetCalibrationDataParameter{12, 0, 2}}) {
        Require(sceCameraGetCalibrationData(&refused, out.data()) == ErrorParam, "a bad calibration request must be rejected");
    }
    Require(sceCameraAudioOpen() == ErrorFatal, "camera audio must fail with FATAL");
    CheckAudioAfterOpen();
}

}

int main() {
    CheckBeforeOpen();
    CheckInternalCalls();
    Require(sceCameraOpen(0xFF, 0, 0, nullptr) == 1, "the camera must open");
    CheckInternalCalls();
    CheckGetters();
    CheckAttribute();
    CheckSetters();
    CheckExposureWritePreservesDefaults();
    CheckConfig();
    CheckDevice();
    Require(sceCameraClose(1) == 0, "the camera must close");
    std::uint32_t value = 0;
    Require(sceCameraGetSharpness(1, Channel0, &value, nullptr) == ErrorNotOpen, "a getter after close must report NOT_OPEN");
    return 0;
}
