#include "prx/libSceWebBrowserDialog/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

constexpr int NOT_INITIALIZED = static_cast<int>(0x80B80003u);
constexpr int INVALID_STATE = static_cast<int>(0x80B80006u);
constexpr int NOT_RUNNING = static_cast<int>(0x80B8000Bu);
constexpr int PARAM_INVALID = static_cast<int>(0x80B8000Au);
constexpr int ARG_NULL = static_cast<int>(0x80B8000Du);

void ClobberErrno(std::uintptr_t, std::size_t) {
    errno = 99;
}

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    std::abort();
}

WebBrowserDialogCookieParam Cookie(const char* url, const char* cookie) {
    WebBrowserDialogCookieParam param {};
    param.size = sizeof(param);
    param.address = url;
    param.cookie = cookie;
    return param;
}

WebBrowserDialogResetCookieParam Reset() {
    WebBrowserDialogResetCookieParam param {};
    param.size = sizeof(param);
    return param;
}

void CheckSetCookieParameters() {
    auto valid = Cookie("https://example.com", "a=b");
    errno = 71;
    Require(sceWebBrowserDialogSetCookie(&valid) == 0, "valid SetCookie");
    Require(errno == 71, "valid SetCookie errno");
    Require(sceWebBrowserDialogSetCookie(nullptr) == ARG_NULL, "SetCookie null");

    auto wrongSize = valid;
    wrongSize.size = sizeof(WebBrowserDialogResetCookieParam);
    errno = 71;
    Require(sceWebBrowserDialogSetCookie(&wrongSize) == PARAM_INVALID, "SetCookie size");
    Require(errno == 71, "SetCookie size errno");
    wrongSize.size = 0;
    Require(sceWebBrowserDialogSetCookie(&wrongSize) == PARAM_INVALID, "SetCookie zero size");
    wrongSize.size = sizeof(WebBrowserDialogCookieParam) - 1;
    Require(sceWebBrowserDialogSetCookie(&wrongSize) == PARAM_INVALID, "SetCookie undersized");
    errno = 71;
    Require(sceWebBrowserDialogSetCookie(reinterpret_cast<const WebBrowserDialogCookieParam*>(0x10)) == ARG_NULL, "SetCookie unmapped param");
    Require(errno == 71, "SetCookie unmapped param errno");
    auto badAddress = Cookie(reinterpret_cast<const char*>(0x10), "a=b");
    errno = 71;
    Require(sceWebBrowserDialogSetCookie(&badAddress) == PARAM_INVALID, "SetCookie unmapped address");
    Require(errno == 71, "SetCookie unmapped address errno");
    auto badCookie = Cookie("https://example.com", reinterpret_cast<const char*>(0x10));
    errno = 71;
    Require(sceWebBrowserDialogSetCookie(&badCookie) == PARAM_INVALID, "SetCookie unmapped cookie");
    Require(errno == 71, "SetCookie unmapped cookie errno");
    auto noUrl = Cookie(nullptr, "a=b");
    Require(sceWebBrowserDialogSetCookie(&noUrl) == PARAM_INVALID, "SetCookie null url");
    auto emptyUrl = Cookie("", "a=b");
    Require(sceWebBrowserDialogSetCookie(&emptyUrl) == PARAM_INVALID, "SetCookie empty url");
    auto noCookie = Cookie("https://example.com", nullptr);
    Require(sceWebBrowserDialogSetCookie(&noCookie) == PARAM_INVALID, "SetCookie null cookie");
    auto emptyCookie = Cookie("https://example.com", "");
    Require(sceWebBrowserDialogSetCookie(&emptyCookie) == PARAM_INVALID, "SetCookie empty cookie");

    const std::string longestUrl(0x7ff, 'u');
    const std::string longUrl(0x800, 'u');
    auto longest = Cookie(longestUrl.c_str(), "a=b");
    Require(sceWebBrowserDialogSetCookie(&longest) == 0, "SetCookie 2047-byte url");
    auto tooLong = Cookie(longUrl.c_str(), "a=b");
    Require(sceWebBrowserDialogSetCookie(&tooLong) == PARAM_INVALID, "SetCookie 2048-byte url");

    const std::string longestCookie(0xfff, 'c');
    const std::string longCookie(0x1000, 'c');
    auto longestValue = Cookie("https://example.com", longestCookie.c_str());
    Require(sceWebBrowserDialogSetCookie(&longestValue) == 0, "SetCookie 4095-byte cookie");
    auto tooLongValue = Cookie("https://example.com", longCookie.c_str());
    Require(sceWebBrowserDialogSetCookie(&tooLongValue) == PARAM_INVALID, "SetCookie 4096-byte cookie");

    auto reserved = valid;
    reserved.reserved[0] = 1;
    Require(sceWebBrowserDialogSetCookie(&reserved) == PARAM_INVALID, "SetCookie reserved[0]");
    reserved = valid;
    reserved.reserved[255] = 1;
    Require(sceWebBrowserDialogSetCookie(&reserved) == PARAM_INVALID, "SetCookie reserved[255]");
}

void CheckResetCookieParameters() {
    auto valid = Reset();
    errno = 71;
    Require(sceWebBrowserDialogResetCookie(&valid) == 0, "valid ResetCookie");
    Require(errno == 71, "valid ResetCookie errno");
    Require(sceWebBrowserDialogResetCookie(nullptr) == ARG_NULL, "ResetCookie null");
    auto wrongSize = valid;
    wrongSize.size = sizeof(WebBrowserDialogCookieParam);
    errno = 71;
    Require(sceWebBrowserDialogResetCookie(&wrongSize) == PARAM_INVALID, "ResetCookie size");
    Require(errno == 71, "ResetCookie size errno");
    wrongSize.size = 0;
    Require(sceWebBrowserDialogResetCookie(&wrongSize) == PARAM_INVALID, "ResetCookie zero size");
    wrongSize.size = sizeof(WebBrowserDialogResetCookieParam) - 1;
    Require(sceWebBrowserDialogResetCookie(&wrongSize) == PARAM_INVALID, "ResetCookie undersized");
    errno = 71;
    Require(sceWebBrowserDialogResetCookie(reinterpret_cast<const WebBrowserDialogResetCookieParam*>(0x10)) == ARG_NULL, "ResetCookie unmapped param");
    Require(errno == 71, "ResetCookie unmapped param errno");
    auto reserved = valid;
    reserved.reserved[0] = 1;
    Require(sceWebBrowserDialogResetCookie(&reserved) == PARAM_INVALID, "ResetCookie reserved[0]");
    reserved = valid;
    reserved.reserved[127] = 1;
    Require(sceWebBrowserDialogResetCookie(&reserved) == PARAM_INVALID, "ResetCookie reserved[127]");
    reserved = valid;
    reserved.reserved[255] = 1;
    Require(sceWebBrowserDialogResetCookie(&reserved) == PARAM_INVALID, "ResetCookie reserved[255]");
}

void CheckOpenDialog() {
    WebBrowserDialogParam openParam{};
    openParam.base.size = sizeof(openParam.base);
    openParam.base.magic = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&openParam)) - 1060003575u;
    openParam.size = sizeof(openParam);
    const void* open = &openParam;
    auto cookie = Cookie("https://example.com", "a=b");
    auto reset = Reset();
    Require(sceWebBrowserDialogOpen(open) == 0, "Open");
    Require(sceWebBrowserDialogSetCookie(&cookie) == INVALID_STATE, "SetCookie while open");
    Require(sceWebBrowserDialogSetCookie(nullptr) == INVALID_STATE, "SetCookie checks the open dialog before null");
    Require(sceWebBrowserDialogResetCookie(nullptr) == ARG_NULL, "ResetCookie checks null before the open dialog");
    Require(sceWebBrowserDialogResetCookie(&reset) == INVALID_STATE, "ResetCookie while open");
    Require(sceWebBrowserDialogUpdateStatus() == 3, "UpdateStatus finished");
    Require(sceWebBrowserDialogSetCookie(&cookie) == 0, "SetCookie after UpdateStatus");
    Require(sceWebBrowserDialogResetCookie(&reset) == 0, "ResetCookie after UpdateStatus");

    Require(sceWebBrowserDialogOpen(open) == 0, "second Open");
    Require(sceWebBrowserDialogClose() == NOT_RUNNING, "Close of a finished dialog");
    Require(sceWebBrowserDialogSetCookie(&cookie) == 0, "SetCookie after Close");

    Require(sceWebBrowserDialogOpen(open) == 0, "third Open");
    Require(sceWebBrowserDialogTerminate() == 0, "Terminate");
    Require(sceWebBrowserDialogInitialize() == 0, "Initialize again");
    Require(sceWebBrowserDialogResetCookie(&reset) == 0, "ResetCookie after Terminate");
}

}

int main() {
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
    auto cookie = Cookie("https://example.com", "a=b");
    auto reset = Reset();
    Require(sceWebBrowserDialogSetCookie(&cookie) == NOT_INITIALIZED, "SetCookie before Initialize");
    Require(sceWebBrowserDialogSetCookie(nullptr) == NOT_INITIALIZED, "SetCookie null before Initialize");
    Require(sceWebBrowserDialogResetCookie(&reset) == NOT_INITIALIZED, "ResetCookie before Initialize");
    Require(sceWebBrowserDialogResetCookie(nullptr) == NOT_INITIALIZED, "ResetCookie null before Initialize");
    Require(sceWebBrowserDialogClose() == NOT_INITIALIZED, "Close before Initialize");
    Require(sceWebBrowserDialogOpen(nullptr) == NOT_INITIALIZED, "Open before Initialize");
    Require(sceWebBrowserDialogGetStatus() == 0, "GetStatus before Initialize");

    Require(sceWebBrowserDialogInitialize() == 0, "Initialize");
    CheckSetCookieParameters();
    CheckResetCookieParameters();
    CheckOpenDialog();
    Require(sceWebBrowserDialogTerminate() == 0, "final Terminate");
    Require(sceWebBrowserDialogTerminate() == NOT_INITIALIZED, "Terminate when uninitialized");
    Require(sceWebBrowserDialogSetCookie(&cookie) == NOT_INITIALIZED, "SetCookie after Terminate");
    Require(sceWebBrowserDialogSetCookie(nullptr) == NOT_INITIALIZED, "SetCookie null after Terminate");
    Require(sceWebBrowserDialogResetCookie(&reset) == NOT_INITIALIZED, "ResetCookie after Terminate");
    Require(sceWebBrowserDialogResetCookie(nullptr) == NOT_INITIALIZED, "ResetCookie null after Terminate");
    Require(sceWebBrowserDialogClose() == NOT_INITIALIZED, "Close after Terminate");
    Require(sceWebBrowserDialogOpen(nullptr) == NOT_INITIALIZED, "Open after Terminate");
    Require(sceWebBrowserDialogGetStatus() == 0, "GetStatus after Terminate");
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    std::puts("guest web browser dialog cookies: PASS");
    return 0;
}
