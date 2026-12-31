#include "prx/libScePlayerInvitationDialog/libScePlayerInvitationDialog.h"
#include "prx/libSceCommonDialog/include/Api.hpp"
#include "prx/libSceCommonDialog/include/DialogUse.hpp"
#include "prx/libSceUserService/UserService.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

void expect_nid_no_patch(std::int32_t actual, std::int32_t expected) {
    if (actual != expected) {
        std::fprintf(stderr, "expected 0x%08x, got 0x%08x\n", static_cast<unsigned>(expected), static_cast<unsigned>(actual));
        std::abort();
    }
}

std::int32_t loggedInUser_nid_no_patch() {
    UserServiceLoginUserIdList users{};
    expect_nid_no_patch(sceUserServiceInitialize(nullptr), 0);
    expect_nid_no_patch(sceUserServiceGetLoginUserIdList(&users), 0);
    return users.user_id[0];
}

void checkCommonDialogOwnership_nid_no_patch() {
    struct Case {
        bool terminate;
        std::int32_t used;
        std::int32_t acquired;
    };
    const Case cases[] = {
        {false, 1, 0},
        {true, 0, 1},
    };
    expect_nid_no_patch(scePlayerInvitationDialogInitialize(), 0);
    for (const Case& test : cases) {
        if (test.terminate) expect_nid_no_patch(scePlayerInvitationDialogTerminate(), 0);
        expect_nid_no_patch(sceCommonDialogIsUsed(), test.used);
        expect_nid_no_patch(CommonDialogAcquire_nid_no_patch(), test.acquired);
        if (test.acquired != 0) CommonDialogRelease_nid_no_patch();
    }
}

void checkParam_nid_no_patch(const ScePlayerInvitationDialogParam& valid) {
    constexpr auto invalid = static_cast<std::int32_t>(0x80B8000Au);
    constexpr auto argNull = static_cast<std::int32_t>(0x80B8000Du);
    const auto rejects = [&valid](auto change, std::int32_t expected) {
        ScePlayerInvitationDialogSendParam send = *valid.sendParam;
        ScePlayerInvitationDialogParam param = valid;
        param.sendParam = &send;
        change(param, send);
        expect_nid_no_patch(scePlayerInvitationDialogOpen(&param), expected);
    };
    const std::string longest(44, 'a');
    const std::string tooLong(45, 'a');
    rejects([](auto& p, auto&) { p.size = 0; }, invalid);
    rejects([](auto& p, auto&) { p.userId = -1; }, invalid);
    rejects([](auto& p, auto&) { p.userId = 0x7FFFFFFF; }, invalid);
    rejects([](auto& p, auto&) { p.mode = 0; }, invalid);
    rejects([](auto& p, auto&) { p.mode = 2; }, invalid);
    rejects([](auto& p, auto&) { p.sendParam = nullptr; }, invalid);
    rejects([](auto&, auto& s) { s.sessionId = nullptr; }, invalid);
    rejects([&tooLong](auto&, auto& s) { s.sessionId = tooLong.c_str(); }, invalid);
    rejects([](auto&, auto& s) { s.reserved[0] = 1; }, invalid);
    rejects([](auto&, auto& s) { s.reserved[63] = 1; }, invalid);
    rejects([](auto& p, auto&) { p.reserved[0] = 1; }, invalid);
    rejects([](auto& p, auto&) { p.reserved[63] = 1; }, invalid);
    rejects([](auto& p, auto&) { p.sendParam = reinterpret_cast<const ScePlayerInvitationDialogSendParam*>(0x10); }, argNull);
    rejects([](auto&, auto& s) { s.sessionId = reinterpret_cast<const char*>(0x10); }, argNull);
    ScePlayerInvitationDialogSendParam send = *valid.sendParam;
    send.sessionId = longest.c_str();
    ScePlayerInvitationDialogParam param = valid;
    param.sendParam = &send;
    expect_nid_no_patch(scePlayerInvitationDialogOpen(&param), static_cast<std::int32_t>(0x80B80003u));
}

}

int main() {
    using enum PlayerInvitationDialogStatus;
    constexpr auto notInitialized = static_cast<std::int32_t>(0x80B80003u);
    constexpr auto alreadyInitialized = static_cast<std::int32_t>(0x80B80004u);
    constexpr auto notFinished = static_cast<std::int32_t>(0x80B80005u);
    constexpr auto busy = static_cast<std::int32_t>(0x80B80008u);
    constexpr auto argNull = static_cast<std::int32_t>(0x80B8000Du);
    constexpr std::int32_t userCanceled = 1;
    const ScePlayerInvitationDialogSendParam send{"session", {}};
    ScePlayerInvitationDialogParam param{};
    param.size = sizeof(param);
    param.userId = loggedInUser_nid_no_patch();
    param.mode = 1;
    param.sendParam = &send;
    checkParam_nid_no_patch(param);

    ScePlayerInvitationDialogResult result{};
    expect_nid_no_patch(scePlayerInvitationDialogGetResult(&result), notInitialized);
    expect_nid_no_patch(scePlayerInvitationDialogUpdateStatus(), static_cast<std::int32_t>(None));
    expect_nid_no_patch(scePlayerInvitationDialogClose(), 0);
    expect_nid_no_patch(scePlayerInvitationDialogTerminate(), notInitialized);
    expect_nid_no_patch(scePlayerInvitationDialogOpen(nullptr), argNull);

    expect_nid_no_patch(sceCommonDialogInitialize(), 0);
    expect_nid_no_patch(CommonDialogAcquire_nid_no_patch(), 1);
    expect_nid_no_patch(scePlayerInvitationDialogInitialize(), busy);
    expect_nid_no_patch(scePlayerInvitationDialogGetStatus(), static_cast<std::int32_t>(None));
    expect_nid_no_patch(sceCommonDialogIsUsed(), 1);
    CommonDialogRelease_nid_no_patch();

    expect_nid_no_patch(scePlayerInvitationDialogInitialize(), 0);
    expect_nid_no_patch(sceCommonDialogIsUsed(), 1);
    expect_nid_no_patch(CommonDialogAcquire_nid_no_patch(), 0);
    expect_nid_no_patch(scePlayerInvitationDialogInitialize(), alreadyInitialized);
    expect_nid_no_patch(sceCommonDialogIsUsed(), 1);
    expect_nid_no_patch(scePlayerInvitationDialogGetStatus(), static_cast<std::int32_t>(Initialized));
    expect_nid_no_patch(scePlayerInvitationDialogUpdateStatus(), static_cast<std::int32_t>(Initialized));
    expect_nid_no_patch(scePlayerInvitationDialogGetResult(nullptr), argNull);
    expect_nid_no_patch(scePlayerInvitationDialogGetResult(&result), notFinished);

    expect_nid_no_patch(scePlayerInvitationDialogOpen(nullptr), argNull);
    errno = 71;
    expect_nid_no_patch(scePlayerInvitationDialogOpen(reinterpret_cast<const ScePlayerInvitationDialogParam*>(0x10)), argNull);
    expect_nid_no_patch(errno, 71);
    expect_nid_no_patch(scePlayerInvitationDialogGetStatus(), static_cast<std::int32_t>(Initialized));
    expect_nid_no_patch(scePlayerInvitationDialogOpen(&param), 0);
    expect_nid_no_patch(scePlayerInvitationDialogGetStatus(), static_cast<std::int32_t>(Running));
    expect_nid_no_patch(scePlayerInvitationDialogGetResult(&result), notFinished);
    expect_nid_no_patch(scePlayerInvitationDialogUpdateStatus(), static_cast<std::int32_t>(Finished));
    errno = 71;
    expect_nid_no_patch(scePlayerInvitationDialogGetResult(reinterpret_cast<ScePlayerInvitationDialogResult*>(0x10)), argNull);
    expect_nid_no_patch(errno, 71);
    expect_nid_no_patch(scePlayerInvitationDialogGetStatus(), static_cast<std::int32_t>(Finished));
    std::memset(&result, 0xFF, sizeof(result));
    expect_nid_no_patch(scePlayerInvitationDialogGetResult(&result), 0);
    expect_nid_no_patch(result.errorCode, 0);
    expect_nid_no_patch(result.result, userCanceled);
    for (const std::uint8_t byte : result.reserved) expect_nid_no_patch(byte, 0);
    expect_nid_no_patch(scePlayerInvitationDialogUpdateStatus(), static_cast<std::int32_t>(Finished));
    expect_nid_no_patch(scePlayerInvitationDialogOpen(nullptr), argNull);
    expect_nid_no_patch(scePlayerInvitationDialogClose(), 0);
    expect_nid_no_patch(scePlayerInvitationDialogGetStatus(), static_cast<std::int32_t>(Finished));
    expect_nid_no_patch(scePlayerInvitationDialogTerminate(), 0);
    checkCommonDialogOwnership_nid_no_patch();
    expect_nid_no_patch(scePlayerInvitationDialogTerminate(), notInitialized);
    expect_nid_no_patch(sceCommonDialogIsUsed(), 0);
    expect_nid_no_patch(scePlayerInvitationDialogGetStatus(), static_cast<std::int32_t>(None));
    expect_nid_no_patch(scePlayerInvitationDialogGetResult(&result), notInitialized);

    expect_nid_no_patch(scePlayerInvitationDialogOpen(&param), notInitialized);
    expect_nid_no_patch(scePlayerInvitationDialogInitialize(), 0);
    expect_nid_no_patch(sceCommonDialogIsUsed(), 1);
    expect_nid_no_patch(scePlayerInvitationDialogOpen(&param), 0);
    expect_nid_no_patch(scePlayerInvitationDialogGetStatus(), static_cast<std::int32_t>(Running));
    expect_nid_no_patch(scePlayerInvitationDialogUpdateStatus(), static_cast<std::int32_t>(Finished));
    expect_nid_no_patch(scePlayerInvitationDialogTerminate(), 0);
    expect_nid_no_patch(sceCommonDialogIsUsed(), 0);
}
