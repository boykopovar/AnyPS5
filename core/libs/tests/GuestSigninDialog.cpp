#include "prx/libSceSigninDialog/include/Api.hpp"
#include "prx/libSceUserService/UserService.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "tests/GuardedBuffer.hpp"
#include <cstdint>
#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <cstring>

namespace {

void Require(bool value) { if (!value) std::abort(); }

constexpr int kStatusNone = 0;
constexpr int kStatusInitialized = 1;
constexpr int kStatusFinished = 3;
constexpr int kErrNotInitialized = static_cast<int>(0x81350001);
constexpr int kErrAlreadyInitialized = static_cast<int>(0x81350002);
constexpr int kErrInvalidState = static_cast<int>(0x81350005);
constexpr int kErrParamInvalid = static_cast<int>(0x81350003);
constexpr int kErrInvalidUserId = static_cast<int>(0x81350007);
constexpr int kResultUserCanceled = 1;

struct SigninParam {
    std::int32_t size;
    std::int32_t userId;
    std::int32_t reserved[2];
};

void RequireRejected(const SigninParam& param, int error, int status) {
    Require(sceSigninDialogOpen(&param) == error);
    Require(sceSigninDialogGetStatus() == status);
}

void RequireInvalidParamsRejected(int status) {
    constexpr int user = USER_SERVICE_INITIAL_USER_ID;
    RequireRejected({0, user, {0, 0}}, kErrParamInvalid, status);
    RequireRejected({15, user, {0, 0}}, kErrParamInvalid, status);
    RequireRejected({17, user, {0, 0}}, kErrParamInvalid, status);
    RequireRejected({-1, user, {0, 0}}, kErrParamInvalid, status);
    RequireRejected({16, user, {1, 0}}, kErrParamInvalid, status);
    RequireRejected({16, user, {0, 1}}, kErrParamInvalid, status);
    RequireRejected({16, USER_SERVICE_USER_ID_INVALID, {0, 0}}, kErrInvalidUserId, status);
    RequireRejected({16, 0, {0, 0}}, kErrInvalidUserId, status);
    RequireRejected({16, user + 0x100, {0, 0}}, kErrInvalidUserId, status);
    RequireRejected({0, USER_SERVICE_USER_ID_INVALID, {0, 0}}, kErrParamInvalid, status);

    GuardedBuffer guarded;
    const SigninParam valid{16, user, {0, 0}};
    for (std::size_t readable = 4; readable < sizeof(valid); readable += 4) {
        auto* truncated = guarded.At(readable);
        std::memcpy(truncated, &valid, readable);
        errno = 71;
        Require(sceSigninDialogOpen(truncated) == kErrParamInvalid);
        Require(errno == 71);
        Require(sceSigninDialogGetStatus() == status);
    }
}

}

int main() {
    const SigninParam param{16, USER_SERVICE_INITIAL_USER_ID, {0, 0}};
    std::int32_t result[8]{0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a};

    Require(sceSigninDialogTerminate() == kErrNotInitialized);
    Require(sceSigninDialogOpen(nullptr) == kErrNotInitialized);
    Require(sceSigninDialogOpen(reinterpret_cast<const void*>(0x10)) == kErrNotInitialized);
    Require(sceSigninDialogOpen(&param) == kErrNotInitialized);
    Require(sceSigninDialogClose() == kErrNotInitialized);
    Require(sceSigninDialogGetResult(nullptr) == kErrNotInitialized);
    Require(sceSigninDialogGetResult(result) == kErrNotInitialized);
    Require(sceSigninDialogGetStatus() == kStatusNone);
    Require(sceSigninDialogUpdateStatus() == kStatusNone);

    Require(sceSigninDialogInitialize() == 0);
    Require(sceSigninDialogInitialize() == kErrAlreadyInitialized);
    Require(sceSigninDialogGetStatus() == kStatusInitialized);

    Require(sceSigninDialogOpen(nullptr) == kErrParamInvalid);
    errno = 71;
    Require(sceSigninDialogOpen(reinterpret_cast<const void*>(0x10)) == kErrParamInvalid);
    Require(errno == 71);
    Require(sceSigninDialogGetResult(nullptr) == kErrInvalidState);
    Require(sceSigninDialogGetResult(result) == kErrInvalidState);
    Require(result[0] == 0x5a);
    Require(result[1] == 0x5a);
    Require(result[2] == 0x5a);
    Require(result[3] == 0x5a);
    Require(result[4] == 0x5a);
    Require(result[5] == 0x5a);
    Require(result[6] == 0x5a);
    Require(result[7] == 0x5a);

    RequireRejected(param, kErrInvalidUserId, kStatusInitialized);
    Require(sceUserServiceInitialize(nullptr) == 0);
    RequireInvalidParamsRejected(kStatusInitialized);

    Require(sceSigninDialogOpen(&param) == 0);
    Require(sceSigninDialogGetStatus() == kStatusFinished);
    RequireInvalidParamsRejected(kStatusFinished);
    Require(sceSigninDialogUpdateStatus() == kStatusFinished);
    Require(sceSigninDialogOpen(&param) == 0);
    Require(sceSigninDialogGetStatus() == kStatusFinished);
    Require(sceSigninDialogUpdateStatus() == kStatusFinished);
    Require(sceSigninDialogOpen(nullptr) == kErrParamInvalid);
    Require(sceSigninDialogClose() == 0);
    Require(sceSigninDialogGetStatus() == kStatusFinished);
    Require(sceSigninDialogUpdateStatus() == kStatusFinished);

    Require(sceSigninDialogGetResult(nullptr) == kErrParamInvalid);
    Require(sceSigninDialogGetResult(result) == 0);
    errno = 71;
    Require(sceSigninDialogGetResult(reinterpret_cast<void*>(0x10)) == kErrParamInvalid);
    Require(errno == 71);
    Require(result[0] == kResultUserCanceled);
    Require(result[1] == 0);
    Require(result[2] == 0);
    Require(result[3] == 0);
    Require(result[4] == 0x5a);
    Require(result[5] == 0x5a);
    Require(result[6] == 0x5a);
    Require(result[7] == 0x5a);

    Require(sceSigninDialogClose() == 0);
    Require(sceSigninDialogTerminate() == 0);
    Require(sceSigninDialogTerminate() == kErrNotInitialized);
    Require(sceSigninDialogOpen(nullptr) == kErrNotInitialized);
    Require(sceSigninDialogOpen(&param) == kErrNotInitialized);
    Require(sceSigninDialogClose() == kErrNotInitialized);
    Require(sceSigninDialogGetResult(nullptr) == kErrNotInitialized);
    Require(sceSigninDialogGetResult(result) == kErrNotInitialized);
    Require(sceSigninDialogGetStatus() == kStatusNone);
    Require(sceSigninDialogUpdateStatus() == kStatusNone);

    Require(sceSigninDialogInitialize() == 0);
    Require(sceSigninDialogGetStatus() == kStatusInitialized);
    Require(sceSigninDialogClose() == 0);
    Require(sceSigninDialogGetStatus() == kStatusFinished);
    std::memset(result, 0xa5, sizeof(result));
    Require(sceSigninDialogGetResult(result) == 0);
    Require(result[0] == kResultUserCanceled);
    Require(result[1] == 0);
    Require(result[2] == 0);
    Require(result[3] == 0);
    Require(sceSigninDialogTerminate() == 0);
    Require(sceSigninDialogTerminate() == kErrNotInitialized);
    Require(sceSigninDialogOpen(nullptr) == kErrNotInitialized);
    Require(sceSigninDialogClose() == kErrNotInitialized);
    Require(sceSigninDialogGetStatus() == kStatusNone);
    Require(sceUserServiceTerminate() == 0);
}
