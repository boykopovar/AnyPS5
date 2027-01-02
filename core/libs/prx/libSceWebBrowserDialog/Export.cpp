#include "prx/libc/include/general/ExportMacros.hpp"
#include "prx/libSceWebBrowserDialog/include/InventoryExports.hpp"
#include "prx/libSceWebBrowserDialog/include/Api.hpp"
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <string>
#include "SceTypes.hpp"
#include "prx/libSceCommonDialog/CommonDialog.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceIme/include/PsnDialogNotice.hpp"
#include "prx/libSceSystemService/HostUrlBackends.hpp"

static_assert(sizeof(WebBrowserDialogCookieParam) == 280);
static_assert(offsetof(WebBrowserDialogCookieParam, address) == 8);
static_assert(offsetof(WebBrowserDialogCookieParam, cookie) == 16);
static_assert(sizeof(WebBrowserDialogResetCookieParam) == 264);
static_assert(sizeof(WebBrowserDialogParam) == 0x148);
static_assert(offsetof(WebBrowserDialogParam, size) == 0x30);
static_assert(offsetof(WebBrowserDialogParam, mode) == 0x38);
static_assert(offsetof(WebBrowserDialogParam, userId) == 0x3c);
static_assert(offsetof(WebBrowserDialogParam, url) == 0x40);
static_assert(sizeof(WebBrowserDialogNavigateParam) == 0x140);
static_assert(offsetof(WebBrowserDialogNavigateParam, size) == 0x30);
static_assert(offsetof(WebBrowserDialogNavigateParam, url) == 0x38);
static_assert(offsetof(WebBrowserDialogNavigateParam, reserved) == 0x40);
static_assert(sizeof(WebBrowserDialogZoomParam) == 0x140);
static_assert(offsetof(WebBrowserDialogZoomParam, zoom) == 0x38);
static_assert(offsetof(WebBrowserDialogZoomParam, type) == 0x3c);
static_assert(offsetof(WebBrowserDialogZoomParam, width) == 0x40);
static_assert(offsetof(WebBrowserDialogZoomParam, height) == 0x44);
static_assert(offsetof(WebBrowserDialogZoomParam, reserved) == 0x48);
static_assert(sizeof(WebBrowserDialogEvent) == 0x1130);
static_assert(offsetof(WebBrowserDialogEvent, data) == 0xc);
static_assert(offsetof(WebBrowserDialogEvent, firstString) == 0x30);
static_assert(offsetof(WebBrowserDialogEvent, secondString) == 0x830);
static_assert(offsetof(WebBrowserDialogEvent, reserved) == 0x1030);

namespace {
std::mutex g_mutex;
int g_status = 0;
bool g_open = false;

bool CopyIn(void* dst, const void* src, std::size_t size) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(dst, src, size);
    errno = savedErrno;
    return copied;
}

bool CopyOut(void* dst, const void* src, std::size_t size) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(dst, src, size);
    errno = savedErrno;
    return copied;
}

template <std::size_t N>
bool ReservedClear(const std::uint8_t (&reserved)[N]) {
    for (const auto byte : reserved)
        if (byte != 0) return false;
    return true;
}

bool LengthWithin(const char* text, std::size_t limit) {
    if (!text) return false;
    std::size_t length = 0;
    while (length < limit) {
        char c = '\0';
        if (!CopyIn(&c, text + length, sizeof(c))) return false;
        if (c == '\0') break;
        ++length;
    }
    return length != 0 && length < limit;
}

OpenUrlGateOutcome OpenPageOnHost(const void* param, const char* caller) {
    WebBrowserDialogParam local{};
    if (!CopyIn(&local, param, sizeof(local))) return OpenUrlGateOutcome::Rejected;
    if (local.size != sizeof(local)) return OpenUrlGateOutcome::Rejected;
    const int savedErrno = errno;
    std::string url;
    const bool copied = CopyGuestString_nid_no_patch(local.url, HOST_URL_MAX_LENGTH + 1, url) == 0;
    const OpenUrlGateOutcome outcome = copied ? SystemServiceOpenHostUrl_nid_no_patch(url.c_str(), caller) : OpenUrlGateOutcome::Rejected;
    errno = savedErrno;
    return outcome;
}

void ShowPage(const void* param, const char* caller) {
    const OpenUrlGateOutcome outcome = OpenPageOnHost(param, caller);
    if (outcome == OpenUrlGateOutcome::Launched || outcome == OpenUrlGateOutcome::Declined || outcome == OpenUrlGateOutcome::Busy) return;
    PsnDialogNoticeOffer_nid_postfix(PsnDialogNoticeKind::GenericFeature);
}

int OpenDialog(const void* param, const char* caller) {
    {
        std::lock_guard lock(g_mutex);
        if (g_status == COMMON_DIALOG_STATUS_NONE) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
        if (g_status == COMMON_DIALOG_STATUS_RUNNING) return COMMON_DIALOG_ERROR_INVALID_STATE;
        if (param == nullptr) return COMMON_DIALOG_ERROR_ARG_NULL;
        CommonDialogBaseParam base{};
        if (!CopyIn(&base, param, sizeof(base))) return COMMON_DIALOG_ERROR_ARG_NULL;
        if (!ValidateCommonDialogBaseParam(base, reinterpret_cast<std::uintptr_t>(param))) return COMMON_DIALOG_ERROR_PARAMETER;
        g_status = COMMON_DIALOG_STATUS_FINISHED;
        g_open = true;
    }
    ShowPage(param, caller);
    return 0;
}

bool DialogOpen() {
    return g_status != COMMON_DIALOG_STATUS_NONE && g_open;
}

bool ZoomValid(const WebBrowserDialogZoomParam& param) {
    if (param.type > 2) return false;
    if (param.type == 2) return param.width - 1u < 1920u && param.height - 1u < 1080u;
    return !(param.zoom <= 0.0f) && !(param.zoom > 3.0f);
}
}

extern "C" {

int APS5_VABI sceWebBrowserDialogInitialize(void) {
    std::lock_guard lock(g_mutex);
    if (g_status != COMMON_DIALOG_STATUS_NONE) return COMMON_DIALOG_ERROR_ALREADY_INITIALIZED;
    g_status = COMMON_DIALOG_STATUS_INITIALIZED;
    return 0;
}

int APS5_VABI sceWebBrowserDialogTerminate(void) {
    std::lock_guard lock(g_mutex);
    if (g_status == COMMON_DIALOG_STATUS_INITIALIZED || g_status == COMMON_DIALOG_STATUS_FINISHED) {
        g_status = COMMON_DIALOG_STATUS_NONE;
        g_open = false;
        return 0;
    }
    if (g_status == COMMON_DIALOG_STATUS_NONE) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    return COMMON_DIALOG_ERROR_RESULT_NONE;
}

int APS5_VABI sceWebBrowserDialogClose(void) {
    std::lock_guard lock(g_mutex);
    g_open = false;
    const int status = g_status;
    if (status == COMMON_DIALOG_STATUS_NONE) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    if (status != COMMON_DIALOG_STATUS_RUNNING) return COMMON_DIALOG_ERROR_NOT_RUNNING;
    g_status = COMMON_DIALOG_STATUS_FINISHED;
    return 0;
}

int APS5_VABI sceWebBrowserDialogGetResult(WebBrowserDialogResult* result) {
    if (result == nullptr) return COMMON_DIALOG_ERROR_ARG_NULL;
    WebBrowserDialogResult local{};
    if (!CopyIn(&local, result, sizeof(local))) return COMMON_DIALOG_ERROR_ARG_NULL;
    if (std::any_of(std::begin(local.reserved), std::end(local.reserved), [](std::uint8_t value) { return value != 0; })) return COMMON_DIALOG_ERROR_PARAMETER;
    if (local.extended != nullptr) {
        WebBrowserDialogExtendedResult extended{};
        if (!CopyIn(&extended, local.extended, sizeof(extended))) return COMMON_DIALOG_ERROR_ARG_NULL;
        if (extended.size != sizeof(extended)) return COMMON_DIALOG_ERROR_PARAMETER;
        if (std::any_of(std::begin(extended.reserved0), std::end(extended.reserved0), [](std::uint8_t value) { return value != 0; })) return COMMON_DIALOG_ERROR_PARAMETER;
        if (std::any_of(std::begin(extended.reserved1), std::end(extended.reserved1), [](std::uint8_t value) { return value != 0; })) return COMMON_DIALOG_ERROR_PARAMETER;
    }
    std::lock_guard lock(g_mutex);
    const int status = g_status;
    if (status == COMMON_DIALOG_STATUS_NONE) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    if (status != COMMON_DIALOG_STATUS_FINISHED) return COMMON_DIALOG_ERROR_NOT_FINISHED;
    const std::int32_t canceled = COMMON_DIALOG_RESULT_USER_CANCELED;
    if (!CopyOut(&result->result, &canceled, sizeof(canceled))) return COMMON_DIALOG_ERROR_ARG_NULL;
    return 0;
}

int APS5_VABI sceWebBrowserDialogGetStatus(void) {
    std::lock_guard lock(g_mutex);
    return g_status;
}

int APS5_VABI sceWebBrowserDialogOpen(const void* param) {
    return OpenDialog(param, __func__);
}

int APS5_VABI sceWebBrowserDialogUpdateStatus(void) {
    std::lock_guard lock(g_mutex);
    if (g_status == COMMON_DIALOG_STATUS_FINISHED) g_open = false;
    return g_status;
}

int APS5_VABI sceWebBrowserDialogSetCookie(const WebBrowserDialogCookieParam* param) {
    std::lock_guard lock(g_mutex);
    if (g_status == COMMON_DIALOG_STATUS_NONE) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    if (g_open) return COMMON_DIALOG_ERROR_INVALID_STATE;
    if (param == nullptr) return COMMON_DIALOG_ERROR_ARG_NULL;
    WebBrowserDialogCookieParam local{};
    if (!CopyIn(&local, param, sizeof(local))) return COMMON_DIALOG_ERROR_ARG_NULL;
    if (local.size != sizeof(WebBrowserDialogCookieParam) || !LengthWithin(local.address, 0x800) || !LengthWithin(local.cookie, 0x1000) ||
        !ReservedClear(local.reserved))
        return COMMON_DIALOG_ERROR_PARAMETER;
    return 0;
}

int APS5_VABI sceWebBrowserDialogOpenForPredeterminedContent(const void* param, const WebBrowserDialogAllowList* allowList) {
    std::unique_lock lock(g_mutex);
    const int status = g_status;
    if (status == COMMON_DIALOG_STATUS_NONE) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    if (allowList == nullptr) return COMMON_DIALOG_ERROR_ARG_NULL;
    WebBrowserDialogAllowList localList{};
    if (!CopyIn(&localList, allowList, sizeof(localList))) return COMMON_DIALOG_ERROR_ARG_NULL;
    if (localList.size != sizeof(localList)) return COMMON_DIALOG_ERROR_PARAMETER;
    bool hasAddress = false;
    for (const char* address : localList.addresses) {
        if (address == nullptr) continue;
        hasAddress = true;
        std::size_t length = 0;
        while (length < 256) {
            char c = '\0';
            if (!CopyIn(&c, address + length, sizeof(c))) return COMMON_DIALOG_ERROR_PARAMETER;
            if (c == '\0') break;
            ++length;
        }
        if (length == 0 || length == 256) return COMMON_DIALOG_ERROR_PARAMETER;
    }
    if (!hasAddress || std::any_of(std::begin(localList.reserved), std::end(localList.reserved), [](std::uint8_t value) { return value != 0; })) return COMMON_DIALOG_ERROR_PARAMETER;
    if (param == nullptr) return COMMON_DIALOG_ERROR_ARG_NULL;
    std::uint8_t probe = 0;
    if (!CopyIn(&probe, param, 1)) return COMMON_DIALOG_ERROR_ARG_NULL;
    if (status == COMMON_DIALOG_STATUS_RUNNING) return COMMON_DIALOG_ERROR_INVALID_STATE;
    g_status = COMMON_DIALOG_STATUS_FINISHED;
    g_open = true;
    lock.unlock();
    PsnDialogNoticeOffer_nid_postfix(PsnDialogNoticeKind::GenericFeature);
    return 0;
}

int APS5_VABI sceWebBrowserDialogResetCookie(const WebBrowserDialogResetCookieParam* param) {
    std::lock_guard lock(g_mutex);
    if (g_status == COMMON_DIALOG_STATUS_NONE) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    if (param == nullptr) return COMMON_DIALOG_ERROR_ARG_NULL;
    if (g_open) return COMMON_DIALOG_ERROR_INVALID_STATE;
    WebBrowserDialogResetCookieParam local{};
    if (!CopyIn(&local, param, sizeof(local))) return COMMON_DIALOG_ERROR_ARG_NULL;
    if (local.size != sizeof(WebBrowserDialogResetCookieParam) || !ReservedClear(local.reserved)) return COMMON_DIALOG_ERROR_PARAMETER;
    return 0;
}

int APS5_VABI sceWebBrowserDialogGetEvent(WebBrowserDialogEvent* event) {
    if (event == nullptr) return COMMON_DIALOG_ERROR_ARG_NULL;
    std::lock_guard lock(g_mutex);
    if (!DialogOpen()) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    auto* bytes = reinterpret_cast<std::uint8_t*>(event);
    std::uint64_t size = 0;
    std::uint8_t reserved[sizeof(WebBrowserDialogEvent::reserved)]{};
    if (!CopyIn(&size, bytes + offsetof(WebBrowserDialogEvent, size), sizeof(size)) ||
        !CopyIn(reserved, bytes + offsetof(WebBrowserDialogEvent, reserved), sizeof(reserved)))
        return COMMON_DIALOG_ERROR_ARG_NULL;
    if (size != sizeof(WebBrowserDialogEvent) || !ReservedClear(reserved)) return COMMON_DIALOG_ERROR_PARAMETER;
    static constexpr char empty[sizeof(WebBrowserDialogEvent::firstString)]{};
    if (!CopyOut(bytes + offsetof(WebBrowserDialogEvent, data), empty, sizeof(WebBrowserDialogEvent::data)) ||
        !CopyOut(bytes + offsetof(WebBrowserDialogEvent, firstString), empty, sizeof(WebBrowserDialogEvent::firstString)) ||
        !CopyOut(bytes + offsetof(WebBrowserDialogEvent, secondString), empty, sizeof(WebBrowserDialogEvent::secondString)))
        return COMMON_DIALOG_ERROR_ARG_NULL;
    return 0;
}

int APS5_VABI sceWebBrowserDialogNavigate(const WebBrowserDialogNavigateParam* param) {
    if (param == nullptr) return COMMON_DIALOG_ERROR_ARG_NULL;
    WebBrowserDialogNavigateParam local{};
    if (!CopyIn(&local, param, sizeof(local))) return COMMON_DIALOG_ERROR_ARG_NULL;
    if (!ValidateCommonDialogBaseParam(local.base, reinterpret_cast<std::uintptr_t>(param)) || local.size != sizeof(local) ||
        !LengthWithin(local.url, 0x800) || !ReservedClear(local.reserved))
        return COMMON_DIALOG_ERROR_PARAMETER;
    std::lock_guard lock(g_mutex);
    if (!DialogOpen()) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceWebBrowserDialogSetZoom(const WebBrowserDialogZoomParam* param) {
    if (param == nullptr) return COMMON_DIALOG_ERROR_ARG_NULL;
    WebBrowserDialogZoomParam local{};
    if (!CopyIn(&local, param, sizeof(local))) return COMMON_DIALOG_ERROR_ARG_NULL;
    if (!ValidateCommonDialogBaseParam(local.base, reinterpret_cast<std::uintptr_t>(param)) || local.size != sizeof(local) ||
        !ZoomValid(local) || !ReservedClear(local.reserved))
        return COMMON_DIALOG_ERROR_PARAMETER;
    std::lock_guard lock(g_mutex);
    if (!DialogOpen()) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    NotImplemented_nid_no_patch(__func__);
}

}

extern "C" {

int APS5_VABI libSceWebBrowserDialogUnknown_8r4EJ3FiX4w_nid_no_patch(const void* param) {
    return OpenDialog(param, __func__);
}
APS5_EXPORT("8r4EJ3FiX4w", libSceWebBrowserDialogUnknown_8r4EJ3FiX4w_nid_no_patch);

}
