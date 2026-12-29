#include "prx/libSceNpCommon/include/Api.hpp"
#include <atomic>
#include <cstdint>
#include <cstddef>
#include <limits>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceRegMgr/include/Api.hpp"

namespace {

constexpr std::int64_t NpDebugKey = 0x17bb623a5a405a93;
constexpr std::int64_t TrcNotifyKey = 0x0d49671adfd5eb34;
constexpr std::int64_t NpTestPatchKey = 0x0c44671a5fb18a34;
constexpr std::int64_t IgnoreNpTitleIdKey = 0x25d46a554ae1f780;
constexpr std::int64_t FakeDisplayNameModeKey = 0x26096a557fe1f780;
constexpr std::int64_t WebTraceSettingKey = 0x4fc369bd4b80c7ac;
constexpr std::int64_t WebApi2FakeRateLimitKey = 0x67346eec5878b547;
constexpr std::int64_t FakeRateLimitKey = 0x3307608300dd59b1;
constexpr std::int64_t SandboxModeKey = 0x2abb6169a0b3c2dd;
constexpr std::int64_t DateSetAutoOption = 0x05050000;
constexpr std::int64_t ShareTitleCheckOption = 0x37810000;
constexpr std::int32_t FakeRateLimitDefault = 100;

constexpr std::int64_t SandboxModeUnknown = std::int64_t{std::numeric_limits<std::int32_t>::min()} - 1;
std::atomic<std::int64_t> gSandboxMode{SandboxModeUnknown};

int NonSysFlag(std::int64_t key) {
    std::int32_t value = 0;
    const std::int32_t status = sceRegMgrNonSysGetInt(key, 0, &value);
    return status >= 0 && value != 0 ? 1 : 0;
}

}

extern "C" {

int APS5_VABI sceNpGetSandboxMode() {
    return sceNpUtilGetSandboxMode() != 0 ? 1 : 0;
}

int APS5_VABI sceNpUtilGetSandboxMode() {
    auto cached = gSandboxMode.load(std::memory_order_relaxed);
    if (cached != SandboxModeUnknown) return static_cast<std::int32_t>(cached);
    std::int32_t value = 0;
    if (sceRegMgrNonSysGetInt(SandboxModeKey, 0, &value) < 0) return 0;
    if (gSandboxMode.compare_exchange_strong(cached, value, std::memory_order_relaxed)) return value;
    return static_cast<std::int32_t>(cached);
}

int APS5_VABI sceNpCloseSema(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpOpenSema(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpUtilGetDateSetAuto(void) {
    std::int32_t value = 0;
    const std::int32_t status = sceRegMgrGetInt(DateSetAutoOption, &value);
    return status >= 0 && value != 0 ? 1 : 0;
}

int APS5_VABI sceNpUtilGetDbgCommerce(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpUtilGetEnv(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpUtilGetFakeDisplayNameMode(void) {
    return NonSysFlag(FakeDisplayNameModeKey);
}

int APS5_VABI sceNpUtilGetFakeRateLimit(void) {
    std::int32_t value = FakeRateLimitDefault;
    const std::int32_t status = sceRegMgrNonSysGetInt(FakeRateLimitKey, 0, &value);
    return status < 0 ? FakeRateLimitDefault : value;
}

int APS5_VABI sceNpUtilGetIgnoreNpTitleId(void) {
    return NonSysFlag(IgnoreNpTitleIdKey);
}

int APS5_VABI sceNpUtilGetNpDebug(void) {
    return NonSysFlag(NpDebugKey);
}

int APS5_VABI sceNpUtilGetNpTestPatch(void) {
    return NonSysFlag(NpTestPatchKey);
}

int APS5_VABI sceNpUtilGetShareTitleCheck(void) {
    std::int32_t value = 0;
    const std::int32_t status = sceRegMgrGetInt(ShareTitleCheckOption, &value);
    return status < 0 ? 0 : value;
}

int APS5_VABI sceNpUtilGetSystemLanguage(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpUtilGetTrcNotify(void) {
    return NonSysFlag(TrcNotifyKey);
}

int APS5_VABI sceNpUtilGetWebApi2FakeRateLimit(void) {
    return NonSysFlag(WebApi2FakeRateLimitKey);
}

int APS5_VABI sceNpUtilGetWebApi2FakeRateLimitTarget(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpUtilGetWebTraceSetting(void) {
    return NonSysFlag(WebTraceSettingKey);
}

}
