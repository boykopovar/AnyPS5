#include "prx/libSceIme/include/Api.hpp"
#include "SceTypes.hpp"
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static_assert(sizeof(Param) == 96);
static_assert(offsetof(Param, option) == 32);
static_assert(offsetof(Param, reserved) == 88);

static constexpr int NotOpened = static_cast<int>(0x80bc0002u);

static void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

template <typename TCall>
static void RequireNotImplemented(TCall call, const std::string& name) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        Require(std::string(error.what()) == name + " not implemented", "a pending ime function threw another error");
        return;
    }
    Require(false, "a pending ime function returned");
}

static void CheckInitialization() {
    struct GuardedParam {
        std::array<unsigned char, 8> before;
        Param param;
        std::array<unsigned char, 8> after;
    } guarded;
    std::memset(&guarded, 0xa5, sizeof(guarded));
    sceImeParamInit(nullptr);
    sceImeParamInit(&guarded.param);

    Require(guarded.param.user_id == -1, "initial user must be invalid");
    const auto* bytes = reinterpret_cast<const unsigned char*>(&guarded.param);
    for (size_t i = sizeof(guarded.param.user_id); i < sizeof(Param); ++i) {
        Require(bytes[i] == 0, "all remaining parameter bytes must be cleared");
    }
    for (unsigned char value : guarded.before) Require(value == 0xa5, "parameter underrun");
    for (unsigned char value : guarded.after) Require(value == 0xa5, "parameter overrun");
    guarded.param.type = 4;
    guarded.param.option = 0x4000;
    guarded.param.max_text_length = 32;
    sceImeParamInit(&guarded.param);

    Require(guarded.param.user_id == -1 && guarded.param.type == 0 &&
            guarded.param.option == 0 && guarded.param.max_text_length == 0,
            "reinitialization must reset previous values");
    sceImeParamInit(reinterpret_cast<Param*>(0x10));
}

static void CheckPanelSizes() {
    Param param;
    std::memset(&param, 0xa5, sizeof(param));
    for (uint32_t type = 0; type <= 4; ++type) {
        for (uint32_t options : {0u, 0x4000u, 0x7bffu}) {
            param.type = type;
            param.option = options;
            const Param original = param;
            struct GuardedSize { uint32_t before; uint32_t value; uint32_t after; };
            GuardedSize width{0x12345678, 0, 0x87654321};
            GuardedSize height = width;
            Require(sceImeGetPanelSize(&param, &width.value, &height.value) == 0,
                    "valid panel query failed");
            const bool scaled = (options & 0x4000) != 0;
            Require(width.value == (type == 4 ? (scaled ? 740u : 370u) : (scaled ? 1586u : 793u)),
                    "incorrect panel width");
            Require(height.value == (type == 4 ? (scaled ? 804u : 402u) : (scaled ? 816u : 408u)),
                    "incorrect panel height");
            Require(width.before == 0x12345678 && width.after == 0x87654321 &&
                    height.before == 0x12345678 && height.after == 0x87654321,
                    "panel query wrote outside its outputs");
            Require(std::memcmp(&param, &original, sizeof(param)) == 0,
                    "panel query modified parameters");
        }
    }
}

static void CheckErrors() {
    constexpr int InvalidAddress = static_cast<int>(0x80bc0031u);
    constexpr int InvalidType = static_cast<int>(0x80bc0011u);
    constexpr int InvalidOption = static_cast<int>(0x80bc0015u);
    Param param{};
    uint32_t width = 0x12345678;
    uint32_t height = 0x87654321;
    Require(sceImeGetPanelSize(nullptr, &width, &height) == InvalidAddress, "null parameter");
    Require(sceImeGetPanelSize(&param, nullptr, &height) == InvalidAddress, "null width");
    Require(sceImeGetPanelSize(&param, &width, nullptr) == InvalidAddress, "null height");
    Require(sceImeGetPanelSize(reinterpret_cast<const Param*>(0x10), &width, &height) == InvalidAddress,
            "unwritable parameter");
    Require(sceImeGetPanelSize(&param, reinterpret_cast<uint32_t*>(0x10), &height) == InvalidAddress,
            "unwritable width");
    uint32_t unwritableWidth = width;
    Require(sceImeGetPanelSize(&param, &unwritableWidth, reinterpret_cast<uint32_t*>(0x10)) == InvalidAddress,
            "unwritable height");
    Require(unwritableWidth == width, "width changed on unwritable height");
    for (uint32_t type : {5u, 0xffffffffu}) {
        param.type = type;
        Require(sceImeGetPanelSize(&param, &width, &height) == InvalidType, "invalid type");
    }
    param.type = 0;
    for (uint32_t bit = 0; bit < 32; ++bit) {
        param.option = 1u << bit;
        const bool valid = (param.option & 0x7bffu) != 0;
        uint32_t queriedWidth = width;
        uint32_t queriedHeight = height;
        Require(sceImeGetPanelSize(&param, &queriedWidth, &queriedHeight) == (valid ? 0 : InvalidOption),
                "option bit validation");
        if (!valid) Require(queriedWidth == width && queriedHeight == height, "outputs changed on invalid option");
    }
    param.type = 5;
    param.option = 0x80000000;
    Require(sceImeGetPanelSize(&param, &width, &height) == InvalidType, "type error precedence");
    Require(sceImeGetPanelSize(&param, nullptr, &height) == InvalidAddress, "address error precedence");
    Require(width == 0x12345678 && height == 0x87654321, "outputs changed on error");
}

static void CheckClosedPanel() {
    constexpr int notOpened = static_cast<int>(0x80bc0002u);
    Caret caret{};
    TextGeometry geometry{};
    const char16_t text[] = u"text";
    Require(sceImeSetCaret(&caret) == notOpened, "caret needs an open panel");
    Require(sceImeSetCaret(nullptr) == notOpened, "caret checks the panel first");
    Require(sceImeSetText(text, 4) == notOpened, "text needs an open panel");
    Require(sceImeSetText(nullptr, 4) == notOpened, "null text checks open panel first");
    Require(sceImeSetTextGeometry(TextAreaMode::Edit, &geometry) == notOpened, "geometry needs an open panel");
    Require(sceImeSetTextGeometry(TextAreaMode::Edit, nullptr) == notOpened, "null geometry checks open panel first");
    Require(sceImeClose_nid_postfix() == notOpened, "closing needs an open panel");
    Require(sceImeDisableController() == notOpened, "disabling the controller needs an open panel");
    PositionAndForm form;
    std::memset(&form, 0xa5, sizeof(form));
    Require(sceImeGetPanelPositionAndForm(&form) == notOpened, "panel position needs an open panel");
    Require(sceImeGetPanelPositionAndForm(nullptr) == notOpened, "panel position checks the panel first");
    Require(sceImeGetPanelPositionAndForm(reinterpret_cast<PositionAndForm*>(0x10)) == notOpened,
            "unwritable form checks the panel first");
    const auto* formBytes = reinterpret_cast<const unsigned char*>(&form);
    for (size_t i = 0; i < sizeof(form); ++i) Require(formBytes[i] == 0xa5, "panel position written without an open panel");
}

static void APS5_VABI IgnoreEvent(void*, const ImeEvent*) {}

static void CheckOpenPanel() {
    constexpr int InvalidAddress = static_cast<int>(0x80bc0031u);
    char16_t text[64] = {};
    alignas(16) unsigned char work[0x5000] = {};
    Param param{};
    sceImeParamInit(&param);
    param.user_id = 1;
    param.max_text_length = 32;
    param.input_text_buffer = text;
    param.work = work;
    param.handler = IgnoreEvent;
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open ime panel");
    Require(sceImeGetPanelPositionAndForm(reinterpret_cast<PositionAndForm*>(0x10)) == InvalidAddress,
            "unwritable panel position and form");
    PositionAndForm form{};
    Require(sceImeGetPanelPositionAndForm(&form) == 0, "valid panel position and form");
    RequireNotImplemented([] { sceImeDisableController(); }, "sceImeDisableController");
    RequireNotImplemented([] { sceImeDisableController(); }, "sceImeDisableController");
    Require(sceImeGetPanelPositionAndForm(&form) == 0, "panel still open after the controller release threw");
    Require(sceImeClose_nid_postfix() == 0, "close ime panel");
    Require(sceImeDisableController() == NotOpened, "disabling the controller needs an open panel after close");
}

static void CheckKeyboardResourceIds() {
    constexpr int ConnectionFailed = static_cast<int>(0x80bc0004u);
    constexpr int InvalidAddress = static_cast<int>(0x80bc0031u);
    KeyboardResourceIdArray ids;
    const auto* bytes = reinterpret_cast<const unsigned char*>(&ids);
    for (const int32_t user : {1, -1, 0, 0x12345678}) {
        std::memset(&ids, 0xa5, sizeof(ids));
        Require(sceImeKeyboardGetResourceId(user, &ids) == NotOpened, "keyboard not opened");
        for (size_t i = 0; i < sizeof(ids); ++i) Require(bytes[i] == 0xa5, "outputs changed without an open keyboard");
    }
    Require(sceImeKeyboardGetResourceId(1, nullptr) == NotOpened, "null resource id array without an open keyboard");
    KeyboardParam param{};
    Require(sceImeKeyboardOpen(1, &param) == 0, "keyboard open failed");
    Require(sceImeKeyboardGetResourceId(1, nullptr) == InvalidAddress, "null resource id array");
    Require(sceImeKeyboardGetResourceId(1, reinterpret_cast<KeyboardResourceIdArray*>(0x10)) == InvalidAddress,
            "unwritable resource id array");
    std::memset(&ids, 0xa5, sizeof(ids));
    Require(sceImeKeyboardGetResourceId(1, &ids) == ConnectionFailed, "a keyboard was reported as connected");
    Require(ids.user_id == 1, "user not reported");
    for (uint32_t id : ids.resource_id) Require(id == 0, "resource id reported without a keyboard");
    std::memset(&ids, 0xa5, sizeof(ids));
    Require(sceImeKeyboardGetResourceId(2, &ids) == NotOpened, "keyboard of another user reported as opened");
    for (size_t i = 0; i < sizeof(ids); ++i) Require(bytes[i] == 0xa5, "outputs changed for another user");
    Require(sceImeKeyboardClose(1) == 0, "keyboard close failed");
    std::memset(&ids, 0xa5, sizeof(ids));
    Require(sceImeKeyboardGetResourceId(1, &ids) == NotOpened, "closed keyboard reported as opened");
    for (size_t i = 0; i < sizeof(ids); ++i) Require(bytes[i] == 0xa5, "outputs changed after the close");
}

static void CheckConsecutiveClauseConversion() {
    const std::uint8_t values[] = {0, 1, 2, 0xff};
    for (const std::uint8_t value : values) {
        Require(sceImeSetConsecutiveClauseConversionEnabled(value) == 0, "any value must succeed");
    }
}

static void CheckTextInfo() {
    constexpr int InvalidRange = -3;
    char16_t text[] = u"abcd";
    ImeEditText info{};
    info.str = text;
    info.caret_index = 4;
    info.area_num = 1;
    info.text_area[0] = {TextAreaMode::Preedit, 1, 2};
    Require(sceImeCheckUpdateTextInfo(&info, 0) == 0, "valid text range");

    info.text_area[0].index = 3;
    info.text_area[0].length = 2;
    const ImeEditText invalid = info;
    Require(sceImeCheckUpdateTextInfo(&info, 0) == InvalidRange, "invalid range must be reported");
    Require(std::memcmp(&info, &invalid, sizeof(info)) == 0, "check-only mode changed text info");

    info.caret_index = 8;
    Require(sceImeCheckUpdateTextInfo(&info, 1) == 0, "repair mode");
    Require(info.caret_index == 4 && info.text_area[0].index == 0, "repair did not reset invalid positions");

    info.text_area[0] = {TextAreaMode::Edit, 5, 8};
    info.caret_index = 4;
    Require(sceImeCheckUpdateTextInfo(&info, 0) == 0, "disabled edit range must not be checked");

    ImeEvent event{};
    event.id = 1;
    event.param.text = info;
    event.param.text.text_area[0].mode = TextAreaMode::Preedit;
    Require(sceImeCheckRemoteEventParam(&event, 0) == InvalidRange, "update-text event must validate its range");
    event.id = 2;
    Require(sceImeCheckRemoteEventParam(&event, 1) == 0, "unrelated event must be ignored");

    RequireNotImplemented([] { sceImeCheckUpdateTextInfo(nullptr, 0); }, "sceImeCheckUpdateTextInfo");
    RequireNotImplemented([] { sceImeCheckRemoteEventParam(nullptr, 0); }, "sceImeCheckRemoteEventParam");
}

static void CheckPanelSizePartialWrites() {
    constexpr int InvalidAddress = static_cast<int>(0x80bc0031u);
    struct GuardedPair {
        uint8_t* data = nullptr;
        size_t page = 0;

        GuardedPair() {
#ifdef _WIN32
            SYSTEM_INFO info{};
            GetSystemInfo(&info);
            page = info.dwPageSize;
            data = static_cast<uint8_t*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
            Require(data != nullptr, "VirtualAlloc failed");
            DWORD previous = 0;
            Require(VirtualProtect(data + page, page, PAGE_NOACCESS, &previous) != 0, "VirtualProtect guard failed");
#else
            const long pageSize = sysconf(_SC_PAGESIZE);
            Require(pageSize > 0, "sysconf page size failed");
            page = static_cast<size_t>(pageSize);
            void* mapping = mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            Require(mapping != MAP_FAILED, "mmap failed");
            data = static_cast<uint8_t*>(mapping);
            Require(mprotect(data + page, page, PROT_NONE) == 0, "mprotect guard failed");
#endif
        }

        ~GuardedPair() {
#ifdef _WIN32
            if (data) VirtualFree(data, 0, MEM_RELEASE);
#else
            if (data) munmap(data, page * 2);
#endif
        }

        void SetFirstPageReadOnly(bool readOnly) const {
#ifdef _WIN32
            DWORD previous = 0;
            Require(VirtualProtect(data, page, readOnly ? PAGE_READONLY : PAGE_READWRITE, &previous) != 0,
                    "VirtualProtect page mode failed");
#else
            Require(mprotect(data, page, readOnly ? PROT_READ : (PROT_READ | PROT_WRITE)) == 0,
                    "mprotect page mode failed");
#endif
        }

        uint8_t* Guard() const { return data + page; }
    };

    GuardedPair pair;
    Param param{};
    constexpr uint32_t SentinelWidth = 0x12345678u;
    constexpr uint32_t SentinelHeight = 0x87654321u;

    uint8_t* const straddlingBytes = pair.Guard() - 2;
    auto* const straddling = reinterpret_cast<uint32_t*>(straddlingBytes);
    std::array<uint8_t, 2> savedPrefix{0xa5u, 0x5au};

    uint32_t width = SentinelWidth;
    std::memcpy(straddlingBytes, savedPrefix.data(), savedPrefix.size());
    errno = 71;
    Require(sceImeGetPanelSize(&param, &width, straddling) == InvalidAddress, "straddling height must fail");
    Require(errno == 71, "straddling height must preserve errno");
    Require(width == SentinelWidth, "width changed on straddling height");
    Require(std::memcmp(straddlingBytes, savedPrefix.data(), savedPrefix.size()) == 0,
            "straddling height prefix was modified");

    uint32_t height = SentinelHeight;
    std::memcpy(straddlingBytes, savedPrefix.data(), savedPrefix.size());
    errno = 71;
    Require(sceImeGetPanelSize(&param, straddling, &height) == InvalidAddress, "straddling width must fail");
    Require(errno == 71, "straddling width must preserve errno");
    Require(height == SentinelHeight, "height changed on straddling width");
    Require(std::memcmp(straddlingBytes, savedPrefix.data(), savedPrefix.size()) == 0,
            "straddling width prefix was modified");

    auto* const readOnlyWord = reinterpret_cast<uint32_t*>(pair.data);
    *readOnlyWord = 0xdeadbeefu;
    pair.SetFirstPageReadOnly(true);

    width = SentinelWidth;
    errno = 71;
    Require(sceImeGetPanelSize(&param, &width, readOnlyWord) == InvalidAddress, "read-only height must fail");
    Require(errno == 71, "read-only height must preserve errno");
    Require(width == SentinelWidth, "width changed on read-only height");

    height = SentinelHeight;
    errno = 71;
    Require(sceImeGetPanelSize(&param, readOnlyWord, &height) == InvalidAddress, "read-only width must fail");
    Require(errno == 71, "read-only width must preserve errno");
    Require(height == SentinelHeight, "height changed on read-only width");

    pair.SetFirstPageReadOnly(false);
}

int main() {
    CheckInitialization();
    CheckPanelSizes();
    CheckErrors();
    CheckPanelSizePartialWrites();
    CheckClosedPanel();
    CheckOpenPanel();
    CheckKeyboardResourceIds();
    CheckConsecutiveClauseConversion();
    CheckTextInfo();
}
