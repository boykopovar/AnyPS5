#include "prx/libSceNpCommon/include/Api.hpp"
#include "prx/libSceRegMgr/include/Api.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>

static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (!value) {
        std::fprintf(stderr, "check failed at line %u\n", location.line());
        std::abort();
    }
}

struct FlagKey {
    int (APS5_VABI* getter)(void);
    std::int64_t key;
};

static void SetKey(std::int64_t key, std::int32_t value) {
    Require(sceRegMgrNonSysSetInt(key, 0, value) == 0);
}

static void CheckFlag(const FlagKey& flag) {
    Require(flag.getter() == 0);
    SetKey(flag.key, 1);
    Require(flag.getter() == 1);
    SetKey(flag.key, 7);
    Require(flag.getter() == 1);
    SetKey(flag.key, -3);
    Require(flag.getter() == 1);
    SetKey(flag.key, 0);
    Require(flag.getter() == 0);
}

static void CheckNonSysFlags() {
    const FlagKey flags[] = {
        {sceNpUtilGetNpDebug, 0x17bb623a5a405a93},
        {sceNpUtilGetTrcNotify, 0x0d49671adfd5eb34},
        {sceNpUtilGetNpTestPatch, 0x0c44671a5fb18a34},
        {sceNpUtilGetIgnoreNpTitleId, 0x25d46a554ae1f780},
        {sceNpUtilGetFakeDisplayNameMode, 0x26096a557fe1f780},
        {sceNpUtilGetWebApi2FakeRateLimit, 0x67346eec5878b547},
    };
    for (const FlagKey& flag : flags) CheckFlag(flag);

    constexpr std::int64_t webTrace = 0x4fc369bd4b80c7ac;
    const unsigned char blob[4] = {1, 0, 0, 0};
    Require(sceNpUtilGetWebTraceSetting() == 0);
    Require(sceRegMgrNonSysSetBin(webTrace, 0, blob, sizeof(blob)) == 0);
    Require(sceNpUtilGetWebTraceSetting() == 0);
}

static void CheckDateSetAuto() {
    constexpr std::int32_t option = 0x05050000;
    Require(sceNpUtilGetDateSetAuto() == 0);
    Require(sceRegMgrSetStr(option, "1", 2) == 0);
    Require(sceNpUtilGetDateSetAuto() == 0);
    Require(sceRegMgrResetVal(option, 0) == 0);
    Require(sceRegMgrSetInt(option, 1) == 0);
    Require(sceNpUtilGetDateSetAuto() == 1);
    Require(sceRegMgrSetInt(option, 9) == 0);
    Require(sceNpUtilGetDateSetAuto() == 1);
    Require(sceRegMgrSetInt(option, 0) == 0);
    Require(sceNpUtilGetDateSetAuto() == 0);
}

static void CheckShareTitleCheck() {
    constexpr std::int32_t option = 0x37810000;
    Require(sceNpUtilGetShareTitleCheck() == 0);
    Require(sceRegMgrSetStr(option, "5", 2) == 0);
    Require(sceNpUtilGetShareTitleCheck() == 0);
    Require(sceRegMgrResetVal(option, 0) == 0);
    Require(sceRegMgrSetInt(option, 5) == 0);
    Require(sceNpUtilGetShareTitleCheck() == 5);
    Require(sceRegMgrSetInt(option, -2) == 0);
    Require(sceNpUtilGetShareTitleCheck() == -2);
    Require(sceRegMgrSetInt(option, 0) == 0);
    Require(sceNpUtilGetShareTitleCheck() == 0);
}

static void CheckFakeRateLimit() {
    constexpr std::int64_t key = 0x3307608300dd59b1;
    Require(sceNpUtilGetFakeRateLimit() == 100);
    SetKey(key, 250);
    Require(sceNpUtilGetFakeRateLimit() == 250);
    SetKey(key, 0);
    Require(sceNpUtilGetFakeRateLimit() == 0);
    SetKey(key, -5);
    Require(sceNpUtilGetFakeRateLimit() == -5);
}

static void CheckSandboxMode() {
    constexpr std::int64_t key = 0x2abb6169a0b3c2dd;
    Require(sceNpUtilGetSandboxMode() == 0);
    Require(sceNpGetSandboxMode() == 0);
    SetKey(key, 3);
    Require(sceNpUtilGetSandboxMode() == 3);
    Require(sceNpGetSandboxMode() == 1);
    SetKey(key, 9);
    Require(sceNpUtilGetSandboxMode() == 3);
    SetKey(key, 0);
    Require(sceNpUtilGetSandboxMode() == 3);
}

int main() {
    CheckNonSysFlags();
    CheckDateSetAuto();
    CheckShareTitleCheck();
    CheckFakeRateLimit();
    CheckSandboxMode();
    return 0;
}
