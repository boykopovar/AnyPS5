#include "prx/libSceIme/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libSceIme/include/ImeInput.hpp"
#include "prx/libSceIme/include/ImeKeyboardView.hpp"
#include "prx/libSceVideoOut/include/ImeTextInput.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>
#include <string_view>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "prx/libc/include/GuestArena.hpp"
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int Busy = static_cast<int>(0x80bc0001u);
constexpr int NotOpened = static_cast<int>(0x80bc0002u);
constexpr int InvalidText = static_cast<int>(0x80bc0006u);
constexpr int InvalidUserId = static_cast<int>(0x80bc0010u);
constexpr int InvalidType = static_cast<int>(0x80bc0011u);
constexpr int InvalidEnterLabel = static_cast<int>(0x80bc0013u);
constexpr int InvalidInputMethod = static_cast<int>(0x80bc0014u);
constexpr int InvalidOption = static_cast<int>(0x80bc0015u);
constexpr int InvalidMaxTextLength = static_cast<int>(0x80bc0016u);
constexpr int InvalidInputTextBuffer = static_cast<int>(0x80bc0017u);
constexpr int InvalidPosX = static_cast<int>(0x80bc0018u);
constexpr int InvalidPosY = static_cast<int>(0x80bc0019u);
constexpr int InvalidHorizontalAlignment = static_cast<int>(0x80bc001au);
constexpr int InvalidVerticalAlignment = static_cast<int>(0x80bc001bu);
constexpr int InvalidExtended = static_cast<int>(0x80bc001cu);
constexpr int InvalidWork = static_cast<int>(0x80bc0020u);
constexpr int InvalidHandler = static_cast<int>(0x80bc0022u);
constexpr int InvalidParam = static_cast<int>(0x80bc0030u);
constexpr int InvalidAddress = static_cast<int>(0x80bc0031u);
constexpr int InvalidReserved = static_cast<int>(0x80bc0032u);

constexpr uint32_t EventOpen = 0;
constexpr uint32_t EventUpdateText = 1;
constexpr uint32_t EventUpdateCaret = 2;
constexpr uint32_t EventPressClose = 4;
constexpr uint32_t EventPressEnter = 5;

struct Recorded {
    uint32_t id;
    void* arg;
    ImeEventParam param;
    std::u16string text;
};

std::vector<Recorded> g_events;
bool g_closeOnPressClose = false;
int g_reentrantClose = 1;

void APS5_VABI Record(void* arg, const ImeEvent* event) {
    Recorded recorded{event->id, arg, event->param, {}};
    if (event->id == EventUpdateText || event->id == EventPressEnter || event->id == EventPressClose) {
        recorded.text = event->param.text.str;
    }
    g_events.push_back(recorded);
    if (g_closeOnPressClose && event->id == EventPressClose) g_reentrantClose = sceImeClose_nid_postfix();
}

std::int32_t APS5_VABI TextFilter(char16_t*, std::uint32_t*, const char16_t*, std::uint32_t) {
    std::abort();
}

void APS5_VABI Other(void*, const ImeEvent*) {
    std::abort();
}

int32_t APS5_VABI UpperFilter(char16_t* outText, uint32_t* outTextLength, const char16_t* sourceText, uint32_t sourceTextLength) {
    for (uint32_t i = 0; i < sourceTextLength; ++i) {
        const char16_t unit = sourceText[i];
        outText[i] = unit >= u'a' && unit <= u'z' ? static_cast<char16_t>(unit - u'a' + u'A') : unit;
    }
    *outTextLength = sourceTextLength;
    return 0;
}

int32_t APS5_VABI FailingFilter(char16_t*, uint32_t*, const char16_t*, uint32_t) {
    return 1;
}

int32_t APS5_VABI StripXFilter(char16_t* outText, uint32_t* outTextLength, const char16_t* sourceText, uint32_t sourceTextLength) {
    uint32_t length = 0;
    for (uint32_t i = 0; i < sourceTextLength; ++i) {
        if (sourceText[i] != u'x') outText[length++] = sourceText[i];
    }
    *outTextLength = length;
    return 0;
}

char16_t g_strippedUnit = u'\0';

int32_t APS5_VABI StripUnitFilter(char16_t* outText, uint32_t* outTextLength, const char16_t* sourceText, uint32_t sourceTextLength) {
    uint32_t length = 0;
    for (uint32_t i = 0; i < sourceTextLength; ++i) {
        if (sourceText[i] != g_strippedUnit) outText[length++] = sourceText[i];
    }
    *outTextLength = length;
    return 0;
}

int32_t APS5_VABI InvalidOutputFilter(char16_t* outText, uint32_t* outTextLength, const char16_t*, uint32_t) {
    outText[0] = 0xdc00;
    *outTextLength = 1;
    return 0;
}

int32_t APS5_VABI TooLongFilter(char16_t*, uint32_t* outTextLength, const char16_t*, uint32_t) {
    *outTextLength = 9;
    return 0;
}

int32_t APS5_VABI ShortenFilter(char16_t* outText, uint32_t* outTextLength, const char16_t*, uint32_t) {
    outText[0] = u'a';
    *outTextLength = 1;
    return 0;
}

int32_t APS5_VABI PairAtCaretFilter(char16_t* outText, uint32_t* outTextLength, const char16_t*, uint32_t) {
    outText[0] = u'a';
    outText[1] = u'b';
    outText[2] = 0xd83d;
    outText[3] = 0xde00;
    *outTextLength = 4;
    return 0;
}

int APS5_VABI ExtNoop(const ImeKeycode*, std::uint16_t*, std::uint32_t*, void*) {
    return 0;
}

bool g_sawCaptureInsideFilter = false;
int g_setInsideRc = -1;

int32_t APS5_VABI LockingFilter(char16_t* outText, uint32_t* outTextLength, const char16_t* sourceText, uint32_t sourceTextLength) {
    g_sawCaptureInsideFilter = ImeCapturesKeyboard_nid_postfix();
    for (uint32_t i = 0; i < sourceTextLength; ++i) {
        outText[i] = sourceText[i];
    }
    *outTextLength = sourceTextLength;
    return 0;
}

int32_t APS5_VABI SetInsideFilter(char16_t* outText, uint32_t* outTextLength, const char16_t* sourceText, uint32_t sourceTextLength) {
    g_setInsideRc = sceImeSetText(u"zz", 2);
    for (uint32_t i = 0; i < sourceTextLength; ++i) {
        outText[i] = sourceText[i];
    }
    *outTextLength = sourceTextLength;
    return 0;
}

bool g_setSameInsideFirstCall = true;

int32_t APS5_VABI SetSameTextInsideFilter(char16_t* outText, uint32_t* outTextLength, const char16_t* sourceText,
                                          uint32_t sourceTextLength) {
    if (g_setSameInsideFirstCall) {
        g_setSameInsideFirstCall = false;
        g_setInsideRc = sceImeSetText(sourceText, sourceTextLength);
    }
    for (uint32_t i = 0; i < sourceTextLength; ++i) {
        outText[i] = sourceText[i];
    }
    *outTextLength = sourceTextLength;
    return 0;
}

bool g_caretInsideFirstCall = true;
int g_caretInsideRc = -1;

int32_t APS5_VABI SetCaretInsideFilter(char16_t* outText, uint32_t* outTextLength, const char16_t* sourceText, uint32_t sourceTextLength) {
    if (g_caretInsideFirstCall) {
        g_caretInsideFirstCall = false;
        const Caret caret{0.0f, 0.0f, 0, 0};
        g_caretInsideRc = sceImeSetCaret(&caret);
    }
    for (uint32_t i = 0; i < sourceTextLength; ++i) {
        outText[i] = sourceText[i];
    }
    *outTextLength = sourceTextLength;
    return 0;
}

void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

struct Buffers {
    char16_t text[2049] = {};
    alignas(16) unsigned char work[0x5000] = {};
    int arg = 0;
};

Param MakeParam(Buffers& buffers, uint32_t maxLength) {
    Param param;
    sceImeParamInit(&param);

    param.user_id = 1;
    param.max_text_length = maxLength;
    param.input_text_buffer = buffers.text;
    param.posx = 100.0f;
    param.posy = 200.0f;
    param.work = buffers.work;
    param.arg = &buffers.arg;
    param.handler = Record;
    return param;
}

std::vector<Recorded> Drain() {
    g_events.clear();
    Require(sceImeUpdate(Record) == 0, "update failed");
    return g_events;
}

void Publish(ImeHostInputKind kind, const char* text = "") {
    ImeHostInput input{};
    input.kind = kind;
    std::strncpy(input.text, text, sizeof(input.text) - 1);
    ImePublishInput_nid_postfix(input);
}

void RequireText(const Recorded& event, uint32_t id, const std::u16string& text, uint32_t caret, uint32_t index, int32_t delta) {
    Require(event.id == id, "event id");
    Require(event.text == text, "event text");
    Require(event.param.text.caret_index == caret, "event caret");
    Require(event.param.text.area_num == 1, "event area count");
    Require(event.param.text.text_area[0].mode == TextAreaMode::Edit, "event area mode");
    Require(event.param.text.text_area[0].index == index, "event edit index");
    Require(event.param.text.text_area[0].length == delta, "event edit length");
}

void RequireCaretSteps(const std::vector<Recorded>& events, uint32_t direction, std::size_t count) {
    Require(events.size() == count, "caret step count");
    for (const auto& event : events) {
        Require(event.id == EventUpdateCaret && event.param.caret_move == direction, "caret step");
    }
}

void CheckValidation() {
    Buffers buffers;
    Require(sceImeOpen_nid_postfix(nullptr, nullptr) == InvalidAddress, "null param");
    errno = 71;
    Require(sceImeOpen_nid_postfix(reinterpret_cast<const Param*>(0x10), nullptr) == InvalidAddress, "unmapped param");
    Require(errno == 71, "preserve errno on unmapped param");
    Param validParam = MakeParam(buffers, 16);
    errno = 71;
    Require(sceImeOpen_nid_postfix(&validParam, reinterpret_cast<const ExtendedParam*>(0x10)) == InvalidAddress, "unmapped extended param");
    Require(errno == 71, "preserve errno on unmapped extended param");
    validParam.input_text_buffer = reinterpret_cast<char16_t*>(0x10);
    errno = 71;
    Require(sceImeOpen_nid_postfix(&validParam, nullptr) == InvalidAddress, "unmapped input text buffer");
    Require(errno == 71, "preserve errno on unmapped input text buffer");
    Require(sceImeUpdate(nullptr) == NotOpened, "null handler with nothing open");
    auto expect = [&](auto change, int error, const char* message) {
        Param param = MakeParam(buffers, 16);
        change(param);
        Require(sceImeOpen_nid_postfix(&param, nullptr) == error, message);
    };
    expect([](Param& p) { p.user_id = -1; }, InvalidUserId, "invalid user");
    expect([](Param& p) { p.type = 5; }, InvalidType, "invalid type");
    expect([](Param& p) { p.enter_label = 4; }, InvalidEnterLabel, "invalid enter label");
    expect([](Param& p) { p.input_method = 1; }, InvalidInputMethod, "invalid input method");
    expect([](Param& p) { p.option = 0x80000000u; }, InvalidOption, "invalid option");
    expect([](Param& p) { p.max_text_length = 0; }, InvalidMaxTextLength, "zero length");
    expect([](Param& p) { p.max_text_length = 2049; }, InvalidMaxTextLength, "long length");
    expect([](Param& p) { p.input_text_buffer = nullptr; }, InvalidInputTextBuffer, "null buffer");
    expect([](Param& p) { p.posx = -1.0f; }, InvalidPosX, "negative x");
    expect([](Param& p) { p.posx = 1920.0f; }, InvalidPosX, "x past 1080p");
    expect([](Param& p) { p.posy = 1080.0f; }, InvalidPosY, "y past 1080p");
    expect([](Param& p) { p.horizontal_alignment = 3; }, InvalidHorizontalAlignment, "horizontal alignment");
    expect([](Param& p) { p.vertical_alignment = 3; }, InvalidVerticalAlignment, "vertical alignment");
    expect([](Param& p) { p.work = nullptr; }, InvalidWork, "null work");
    expect([&](Param& p) { p.work = buffers.work + 2; }, InvalidWork, "misaligned work");
    expect([](Param& p) { p.handler = nullptr; }, InvalidHandler, "null handler");
    expect([](Param& p) { p.reserved[7] = 1; }, InvalidReserved, "reserved bytes");
    buffers.text[0] = 0xdc00;
    expect([](Param&) {}, InvalidText, "lone low surrogate");
    buffers.text[0] = u'\n';
    expect([](Param&) {}, InvalidText, "newline without multiline");
    buffers.text[0] = 0;

    Param param = MakeParam(buffers, 16);
    ExtendedParam extended{};
    extended.priority = 4;
    Require(sceImeOpen_nid_postfix(&param, &extended) == InvalidExtended, "extended priority");
    extended.priority = 0;
    extended.reserved[59] = 1;
    Require(sceImeOpen_nid_postfix(&param, &extended) == InvalidExtended, "extended reserved");

    param.posx = 3000.0f;
    param.option = 0x4000;
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "over-2K coordinates");
    Require(sceImeClose_nid_postfix() == 0, "close after over-2K open");

    param = MakeParam(buffers, 16);
    param.filter = reinterpret_cast<ImeTextFilter>(&UpperFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open with a text filter");
    Require(ImeCapturesKeyboard_nid_postfix(), "text filter session not open");
    Require(sceImeClose_nid_postfix() == 0, "close the text filter session");

    param = MakeParam(buffers, 16);
    ExtendedParam extFilters{};
    extFilters.ext_keyboard_filter = reinterpret_cast<ImeExtKeyboardFilter>(&ExtNoop);
    Require(sceImeOpen_nid_postfix(&param, &extFilters) == 0, "open with an external keyboard filter");
    Require(ImeCapturesKeyboard_nid_postfix(), "external keyboard filter session not open");
    Require(sceImeClose_nid_postfix() == 0, "close the external keyboard filter session");
}

struct GuardedTextPages {
    std::uint8_t* base = nullptr;
    std::size_t pageSize = 0;

    GuardedTextPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "guarded VirtualAlloc failed");
        DWORD previous = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0, "guarded VirtualProtect failed");
#else
        const long page = sysconf(_SC_PAGESIZE);
        Require(page > 0, "sysconf page size failed");
        pageSize = static_cast<std::size_t>(page);
        void* mapping = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED, "guarded mmap failed");
        base = static_cast<std::uint8_t*>(mapping);
        Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0, "guarded mprotect failed");
#endif
    }

    ~GuardedTextPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    char16_t* AtEnd(std::size_t unitsBeforeBoundary) const {
        return reinterpret_cast<char16_t*>(base + pageSize - unitsBeforeBoundary * sizeof(char16_t));
    }
};

void CheckGuardedSetText(Buffers& buffers) {
    errno = 71;
    Require(sceImeSetText(reinterpret_cast<const char16_t*>(0x10), 1) == InvalidAddress, "unmapped set text");
    Require(errno == 71, "preserve errno on unmapped set text");
    Require(std::u16string(buffers.text) == u"hello", "unmapped set text left input buffer");
    Require(std::u16string(reinterpret_cast<const char16_t*>(buffers.work)) == u"hello", "unmapped set text left work buffer");

    GuardedTextPages guarded;
    char16_t* exactEnd = guarded.AtEnd(3);
    exactEnd[0] = u'a';
    exactEnd[1] = u'b';
    exactEnd[2] = u'c';
    Require(sceImeSetText(exactEnd, 3) == 0, "exact-length set text at page end");
    Require(std::u16string(buffers.text) == u"abc", "exact-length set text value");

    char16_t* terminatedEnd = guarded.AtEnd(3);
    terminatedEnd[0] = u'o';
    terminatedEnd[1] = u'k';
    terminatedEnd[2] = u'\0';
    Require(sceImeSetText(terminatedEnd, 16) == 0, "nul-terminated set text at page end");
    Require(std::u16string(buffers.text) == u"ok", "nul-terminated set text value");

    char16_t* crossing = guarded.AtEnd(2);
    crossing[0] = u'x';
    crossing[1] = u'y';
    errno = EDOM;
    Require(sceImeSetText(crossing, 4) == InvalidAddress, "crossing set text");
    Require(errno == EDOM, "preserve errno on crossing set text");
    Require(std::u16string(buffers.text) == u"ok", "crossing set text left input buffer");
    Require(std::u16string(reinterpret_cast<const char16_t*>(buffers.work)) == u"ok", "crossing set text left work buffer");

    Require(sceImeSetText(u"hello", 5) == 0, "restore text after guarded set text checks");
}

struct GuestPage {
    std::uint8_t* base = nullptr;
    std::size_t pageSize = 0;

    GuestPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "page VirtualAlloc failed");
#else
        const long page = sysconf(_SC_PAGESIZE);
        Require(page > 0, "sysconf page size failed");
        pageSize = static_cast<std::size_t>(page);
        void* mapping = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED, "page mmap failed");
        base = static_cast<std::uint8_t*>(mapping);
#endif
    }

    void MakeReadOnly() {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &previous) != 0, "read-only VirtualProtect failed");
#else
        Require(mprotect(base, pageSize, PROT_READ) == 0, "read-only mprotect failed");
#endif
    }

    ~GuestPage() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize);
#endif
    }
};

void CheckGuardedOpen() {
    GuardedTextPages guarded;
    Buffers buffers;
    Param param = MakeParam(buffers, 16);
    param.work = guarded.base + guarded.pageSize;
    errno = 71;
    Require(sceImeOpen_nid_postfix(&param, nullptr) == InvalidAddress, "unmapped work");
    Require(errno == 71, "preserve errno on unmapped work");
    Require(std::u16string(buffers.text).empty(), "unmapped work left input buffer");
    Require(!ImeCapturesKeyboard_nid_postfix(), "unmapped work claimed the keyboard");

    GuestPage readOnlyText;
    readOnlyText.MakeReadOnly();
    param = MakeParam(buffers, 16);
    param.input_text_buffer = reinterpret_cast<char16_t*>(readOnlyText.base);
    errno = 71;
    Require(sceImeOpen_nid_postfix(&param, nullptr) == InvalidAddress, "unwritable input text buffer");
    Require(errno == 71, "preserve errno on unwritable input text buffer");
    Require(!ImeCapturesKeyboard_nid_postfix(), "unwritable input text buffer claimed the keyboard");
    Require(sceImeSetText(u"a", 1) == NotOpened, "set text after a refused open");
}

void CheckGuardedSetTextDestination() {
    GuestPage workPage;
    char16_t text[2049] = {};
    Buffers buffers;
    Param param = MakeParam(buffers, 16);
    param.input_text_buffer = text;
    param.work = workPage.base;
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open with a writable work page");
    workPage.MakeReadOnly();
    errno = 71;
    Require(sceImeSetText(u"abc", 3) == InvalidAddress, "unwritable work on set text");
    Require(errno == 71, "preserve errno on unwritable work set text");
    Require(text[0] == u'\0', "unwritable work left input buffer");
    Require(sceImeClose_nid_postfix() == 0, "close after a refused set text");
}

void CheckGuardedEdit() {
    GuestPage workPage;
    char16_t text[2049] = {};
    Buffers buffers;
    Param param = MakeParam(buffers, 16);
    param.input_text_buffer = text;
    param.work = workPage.base;
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open for a guarded edit");
    Drain();
    g_events.clear();
    workPage.MakeReadOnly();
    Publish(ImeHostInputKind::Text, "a");
    errno = 71;
    Require(sceImeUpdate(Record) == InvalidAddress, "unwritable work on a host edit");
    Require(errno == 71, "preserve errno on unwritable work edit");
    Require(text[0] == u'\0', "unwritable edit left input buffer");
    ImeKeyboardView view;
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text.empty(), "unwritable edit changed the session text");
    Require(sceImeClose_nid_postfix() == 0, "close after a refused edit");
}

void CheckEditing() {
    Buffers buffers;
    std::memcpy(buffers.text, u"ab", sizeof(u"ab"));
    Param param = MakeParam(buffers, 8);
    Require(!ImeCapturesKeyboard_nid_postfix(), "keyboard captured before open");
    Require(sceImeUpdate(Record) == NotOpened && g_events.empty(), "update before open");
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open");
    Require(sceImeOpen_nid_postfix(&param, nullptr) == Busy, "second open");
    Require(ImeCapturesKeyboard_nid_postfix(), "keyboard not captured");
    Require(sceImeUpdate(Other) == 0, "update with another handler");

    auto events = Drain();
    Require(events.size() == 1 && events[0].id == EventOpen, "open event");
    Require(events[0].arg == &buffers.arg, "handler argument");
    Require(events[0].param.rect.x == 100.0f && events[0].param.rect.y == 200.0f, "open position");
    Require(events[0].param.rect.width == 793 && events[0].param.rect.height == 408, "open size");
    Require(Drain().empty(), "events delivered twice");

    PositionAndForm form{};
    Require(sceImeGetPanelPositionAndForm(nullptr) == InvalidAddress, "null panel form");
    Require(sceImeGetPanelPositionAndForm(&form) == 0, "panel form");
    Require(form.posx == 100.0f && form.posy == 200.0f && form.width == 793 && form.height == 408, "panel form values");

    Publish(ImeHostInputKind::Text, "c");
    events = Drain();
    Require(events.size() == 1, "one text event");
    RequireText(events[0], EventUpdateText, u"abc", 3, 2, 1);
    Require(std::u16string(buffers.text) == u"abc", "input buffer");
    Require(std::u16string(reinterpret_cast<const char16_t*>(buffers.work)) == u"abc", "work copy");

    Publish(ImeHostInputKind::Text, "\xc3\xa9\xf0\x9f\x98\x80");
    events = Drain();
    RequireText(events.at(0), EventUpdateText, u"abcé\U0001F600", 6, 3, 3);

    Publish(ImeHostInputKind::Left);
    RequireCaretSteps(Drain(), 1, 2);
    Publish(ImeHostInputKind::Backspace);
    events = Drain();
    RequireText(events.at(0), EventUpdateText, u"abc\U0001F600", 3, 3, -1);
    Publish(ImeHostInputKind::Delete);
    events = Drain();
    RequireText(events.at(0), EventUpdateText, u"abc", 3, 3, -2);
    Publish(ImeHostInputKind::Delete);
    Require(Drain().empty(), "delete at the end");
    Publish(ImeHostInputKind::Home);
    RequireCaretSteps(Drain(), 1, 3);
    Publish(ImeHostInputKind::Left);
    Require(Drain().empty(), "left at the start");
    Publish(ImeHostInputKind::Backspace);
    Require(Drain().empty(), "backspace at the start");
    Publish(ImeHostInputKind::Right);
    RequireCaretSteps(Drain(), 2, 1);
    Publish(ImeHostInputKind::End);
    RequireCaretSteps(Drain(), 2, 2);

    Publish(ImeHostInputKind::Text, "x\ny");
    events = Drain();
    RequireText(events.at(0), EventUpdateText, u"abcxy", 5, 3, 2);
    Publish(ImeHostInputKind::Text, "12\xf0\x9f\x98\x80");
    events = Drain();
    RequireText(events.at(0), EventUpdateText, u"abcxy12", 7, 5, 2);
    Publish(ImeHostInputKind::Text, "\xf0\x9f\x98\x80");
    Require(Drain().empty(), "a pair past the limit must not be split");
    Publish(ImeHostInputKind::Text, "z");
    events = Drain();
    RequireText(events.at(0), EventUpdateText, u"abcxy12z", 8, 7, 1);
    Publish(ImeHostInputKind::Text, "q");
    Require(Drain().empty(), "text past the limit");

    Require(sceImeSetText(nullptr, 1) == InvalidAddress, "null text");
    Require(sceImeSetText(u"a\nb", 3) == InvalidText, "newline in single-line text");
    Require(sceImeSetText(u"hello", 5) == 0, "set text");
    Require(std::u16string(buffers.text) == u"hello", "set text buffer");
    Require(Drain().empty(), "set text queued an event");
    CheckGuardedSetText(buffers);
    Caret caret{};
    caret.index = 6;
    Require(sceImeSetCaret(nullptr) == InvalidAddress, "null caret");
    errno = 71;
    Require(sceImeSetCaret(reinterpret_cast<const Caret*>(0x10)) == InvalidAddress, "unmapped caret");
    Require(errno == 71, "preserve errno on unmapped caret");
    Require(sceImeSetCaret(&caret) == InvalidParam, "caret past the text");
    caret.index = 1;
    Require(sceImeSetCaret(&caret) == 0, "set caret");
    Publish(ImeHostInputKind::Text, "X");
    events = Drain();
    RequireText(events.at(0), EventUpdateText, u"hXello", 2, 1, 1);

    Publish(ImeHostInputKind::Enter);
    events = Drain();
    RequireText(events.at(0), EventPressEnter, u"hXello", 2, 2, 0);
    g_closeOnPressClose = true;
    Publish(ImeHostInputKind::Escape);
    Publish(ImeHostInputKind::Enter);
    events = Drain();
    g_closeOnPressClose = false;
    Require(events.size() == 1, "events after a close inside the handler");
    RequireText(events[0], EventPressClose, u"hXello", 2, 2, 0);
    Require(g_reentrantClose == 0, "close inside the handler");
    Require(!ImeCapturesKeyboard_nid_postfix(), "keyboard captured after close");
    Require(sceImeClose_nid_postfix() == NotOpened, "second close");
    Publish(ImeHostInputKind::Text, "ignored");
    Require(std::u16string(buffers.text) == u"hXello", "input after close");
    Require(sceImeSetText(u"a", 1) == NotOpened, "set text after close");
    Require(sceImeSetText(reinterpret_cast<const char16_t*>(0x10), 1) == NotOpened, "unmapped set text checks open panel first");
}

int32_t APS5_VABI NormalizeLfFilter(char16_t* outText, uint32_t* outTextLength,
                                    const char16_t* sourceText, uint32_t sourceTextLength) {
    const uint32_t capacity = *outTextLength;
    uint32_t written = 0;
    for (uint32_t i = 0; i < sourceTextLength; ++i) {
        if (sourceText[i] == u'\n' && (i == 0 || sourceText[i - 1] != u'\r')) {
            if (written >= capacity) return -1;
            outText[written++] = u'\r';
        }
        if (written >= capacity) return -1;
        outText[written++] = sourceText[i];
    }
    *outTextLength = written;
    return 0;
}

void CheckMultiline() {
    Buffers buffers;
    Param param = MakeParam(buffers, 16);
    param.option = 1;
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "multiline open");
    Drain();
    Publish(ImeHostInputKind::Text, "a");
    Publish(ImeHostInputKind::Enter);
    Publish(ImeHostInputKind::Text, "b\nc");
    const auto events = Drain();
    Require(events.size() == 3, "multiline events");
    RequireText(events[0], EventUpdateText, u"a", 1, 0, 1);
    RequireText(events[1], EventUpdateText, u"a\n", 2, 1, 1);
    RequireText(events[2], EventUpdateText, u"a\nb\nc", 5, 2, 3);
    Require(sceImeSetText(u"x\ny", 3) == 0, "multiline set text");
    Caret caret{};
    caret.index = 1;
    Require(sceImeSetCaret(&caret) == 0, "place caret before LF");
    Publish(ImeHostInputKind::Text, "\r");
    Publish(ImeHostInputKind::Text, "X");
    const auto joined = Drain();
    Require(joined.size() == 2, "joined line break events");
    RequireText(joined[0], EventUpdateText, u"x\r\ny", 3, 1, 1);
    RequireText(joined[1], EventUpdateText, u"x\r\nXy", 4, 3, 1);
    Require(sceImeClose_nid_postfix() == 0, "multiline close");

    buffers = Buffers{};
    param = MakeParam(buffers, 16);
    param.option = 1;
    param.filter = reinterpret_cast<ImeTextFilter>(&NormalizeLfFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "filtered multiline open");
    Drain();
    Publish(ImeHostInputKind::Text, "a");
    Publish(ImeHostInputKind::Enter);
    Publish(ImeHostInputKind::Text, "X");
    const auto filtered = Drain();
    Require(filtered.size() == 3, "filtered multiline events");
    RequireText(filtered[0], EventUpdateText, u"a", 1, 0, 1);
    RequireText(filtered[1], EventUpdateText, u"a\r\n", 3, 1, 2);
    RequireText(filtered[2], EventUpdateText, u"a\r\nX", 4, 3, 1);
    Require(sceImeClose_nid_postfix() == 0, "filtered multiline close");
}

void CheckCaretSurrogateBoundary() {
    Buffers buffers;
    Param param = MakeParam(buffers, 16);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "surrogate caret open");
    Drain();

    Require(sceImeSetText(u"A\U0001F600B", 4) == 0, "set text with a surrogate pair");
    Caret caret{};
    caret.index = 2;
    Require(sceImeSetCaret(&caret) == 0, "set caret within a surrogate pair");
    Publish(ImeHostInputKind::Text, "X");
    auto events = Drain();
    Require(events.size() == 1, "caret edit event count");
    RequireText(events[0], EventUpdateText, u"A\U0001F600XB", 4, 3, 1);
    Require(std::u16string(buffers.text) == u"A\U0001F600XB", "caret edit preserves the surrogate pair");

    Require(sceImeSetText(u"a", 1) == 0, "set short text before a surrogate pair");
    caret.index = 1;
    Require(sceImeSetCaret(&caret) == 0, "set caret at the short text end");
    Require(sceImeSetText(u"\U0001F600", 2) == 0, "replace text around the existing caret");
    Publish(ImeHostInputKind::Text, "Y");
    events = Drain();
    Require(events.size() == 1, "replacement edit event count");
    RequireText(events[0], EventUpdateText, u"\U0001F600Y", 3, 2, 1);
    Require(std::u16string(buffers.text) == u"\U0001F600Y", "replacement edit preserves the surrogate pair");
    Require(sceImeClose_nid_postfix() == 0, "surrogate caret close");
}

void CheckTextFilter() {
    Buffers buffers;
    std::memcpy(buffers.text, u"ab", sizeof(u"ab"));
    Param param = MakeParam(buffers, 8);
    param.filter = reinterpret_cast<ImeTextFilter>(&UpperFilter);
    ExtendedParam extFilters{};
    extFilters.ext_keyboard_filter = reinterpret_cast<ImeExtKeyboardFilter>(&ExtNoop);
    Require(sceImeOpen_nid_postfix(&param, &extFilters) == 0, "open with both filters");
    Drain();

    Publish(ImeHostInputKind::Text, "c");
    RequireText(Drain().at(0), EventUpdateText, u"ABC", 3, 0, 1);
    Require(std::u16string(buffers.text) == u"ABC", "filtered input buffer");
    Require(std::u16string(reinterpret_cast<const char16_t*>(buffers.work)) == u"ABC", "filtered work copy");

    Publish(ImeHostInputKind::Backspace);
    RequireText(Drain().at(0), EventUpdateText, u"AB", 2, 2, -1);

    Publish(ImeHostInputKind::Left);
    RequireCaretSteps(Drain(), 1, 1);
    Publish(ImeHostInputKind::Delete);
    RequireText(Drain().at(0), EventUpdateText, u"A", 1, 1, -1);

    Require(sceImeSetText(u"xy", 2) == 0, "set text with a filter");
    Require(std::u16string(buffers.text) == u"xy", "set text is not filtered");
    Require(Drain().empty(), "set text with a filter queued an event");
    Require(sceImeClose_nid_postfix() == 0, "close the filtered session");

    buffers = Buffers{};
    param = MakeParam(buffers, 8);
    param.filter = reinterpret_cast<ImeTextFilter>(&StripXFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open with a stripping filter");
    Drain();
    Publish(ImeHostInputKind::Text, "x");
    Require(Drain().empty(), "a stripped edit sends no event");
    Require(std::u16string(buffers.text).empty(), "a stripped edit leaves the buffers");
    Publish(ImeHostInputKind::Text, "b");
    RequireText(Drain().at(0), EventUpdateText, u"b", 1, 0, 1);
    Publish(ImeHostInputKind::Text, "x");
    Require(Drain().empty(), "a stripped edit sends no event again");
    Require(std::u16string(buffers.text) == u"b", "buffers after a stripped edit");
    Require(sceImeClose_nid_postfix() == 0, "close the stripping session");

    param = MakeParam(buffers, 8);
    std::memcpy(buffers.text, u"ab", sizeof(u"ab"));
    param.filter = reinterpret_cast<ImeTextFilter>(&FailingFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open with a failing filter");
    Drain();
    Publish(ImeHostInputKind::Text, "c");
    RequireText(Drain().at(0), EventUpdateText, u"abc", 3, 2, 1);
    Require(std::u16string(buffers.text) == u"abc", "a failed filter keeps the edit");
    Require(sceImeClose_nid_postfix() == 0, "close the failing session");

    param = MakeParam(buffers, 8);
    std::memcpy(buffers.text, u"ab", sizeof(u"ab"));
    param.filter = reinterpret_cast<ImeTextFilter>(&InvalidOutputFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open with an invalid-output filter");
    Drain();
    Publish(ImeHostInputKind::Text, "c");
    RequireText(Drain().at(0), EventUpdateText, u"abc", 3, 2, 1);
    Require(std::u16string(buffers.text) == u"abc", "an invalid filter output keeps the edit");
    Require(sceImeClose_nid_postfix() == 0, "close the invalid-output session");

    param = MakeParam(buffers, 8);
    std::memcpy(buffers.text, u"ab", sizeof(u"ab"));
    param.filter = reinterpret_cast<ImeTextFilter>(&TooLongFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open with a too-long filter");
    Drain();
    Publish(ImeHostInputKind::Text, "c");
    RequireText(Drain().at(0), EventUpdateText, u"abc", 3, 2, 1);
    Require(std::u16string(buffers.text) == u"abc", "an overlong filter output keeps the edit");
    Require(sceImeClose_nid_postfix() == 0, "close the too-long session");

    param = MakeParam(buffers, 8);
    std::memcpy(buffers.text, u"ab", sizeof(u"ab"));
    param.filter = reinterpret_cast<ImeTextFilter>(&ShortenFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open with a shortening filter");
    Drain();
    Publish(ImeHostInputKind::Text, "c");
    RequireText(Drain().at(0), EventUpdateText, u"a", 1, 1, -1);
    Require(sceImeClose_nid_postfix() == 0, "close the shortening session");

    param = MakeParam(buffers, 8);
    std::memcpy(buffers.text, u"ab", sizeof(u"ab"));
    param.filter = reinterpret_cast<ImeTextFilter>(&PairAtCaretFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open with a pair filter");
    Drain();
    Publish(ImeHostInputKind::Text, "c");
    RequireText(Drain().at(0), EventUpdateText, u"ab\U0001F600", 4, 2, 2);
    Require(sceImeClose_nid_postfix() == 0, "close the pair session");

    buffers = Buffers{};
    param = MakeParam(buffers, 8);
    param.filter = reinterpret_cast<ImeTextFilter>(&LockingFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open with a filter that calls sceIme*");
    Drain();
    g_sawCaptureInsideFilter = false;
    Publish(ImeHostInputKind::Text, "c");
    RequireText(Drain().at(0), EventUpdateText, u"c", 1, 0, 1);
    Require(g_sawCaptureInsideFilter, "the filter can call back into sceIme*");
    Require(sceImeClose_nid_postfix() == 0, "close the locking session");

    buffers = Buffers{};
    param = MakeParam(buffers, 8);
    std::memcpy(buffers.text, u"ab", sizeof(u"ab"));
    param.filter = reinterpret_cast<ImeTextFilter>(&SetInsideFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open with a filter that sets the text");
    Drain();
    g_setSameInsideFirstCall = true;
    g_setInsideRc = -1;
    Publish(ImeHostInputKind::Text, "c");
    Require(Drain().empty(), "an edit whose filter set the text sends no event");
    Require(g_setInsideRc == 0, "sceImeSetText inside the filter returns 0");
    Require(std::u16string(buffers.text) == u"zz", "the setText inside the filter wins");
    Require(std::u16string(reinterpret_cast<const char16_t*>(buffers.work)) == u"zz", "the setText inside the filter wins in the work copy");
    Require(sceImeClose_nid_postfix() == 0, "close the set-inside session");

    buffers = Buffers{};
    param = MakeParam(buffers, 8);
    std::memcpy(buffers.text, u"ab", sizeof(u"ab"));
    param.filter = reinterpret_cast<ImeTextFilter>(&SetSameTextInsideFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open with a filter that commits filterText");
    Drain();
    g_setSameInsideFirstCall = true;
    g_setInsideRc = -1;
    Publish(ImeHostInputKind::Text, "c");
    Require(Drain().empty(), "an edit whose filter committed filterText sends no update event");
    Require(g_setInsideRc == 0, "sceImeSetText with filterText inside the filter returns 0");
    Require(std::u16string(buffers.text) == u"abc", "same-text setText inside the filter stays in input buffer");
    Require(std::u16string(reinterpret_cast<const char16_t*>(buffers.work)) == u"abc",
            "same-text setText inside the filter stays in work copy");
    ImeKeyboardView sameView;
    Require(ImeReadKeyboardView_nid_postfix(sameView) && sameView.text == u"abc" && sameView.caret == 3,
            "same-text setText inside the filter keeps session text");
    Publish(ImeHostInputKind::Text, "d");
    RequireText(Drain().at(0), EventUpdateText, u"abcd", 4, 3, 1);
    Require(sceImeClose_nid_postfix() == 0, "close the same-text set-inside session");

    buffers = Buffers{};
    param = MakeParam(buffers, 8);
    std::memcpy(buffers.text, u"ab", sizeof(u"ab"));
    param.filter = reinterpret_cast<ImeTextFilter>(&SetCaretInsideFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open with a filter that moves the caret");
    Drain();
    g_caretInsideFirstCall = true;
    g_caretInsideRc = -1;
    Publish(ImeHostInputKind::Text, "c");
    Require(Drain().empty(), "an edit whose filter moved the caret sends no event");
    Require(g_caretInsideRc == 0, "sceImeSetCaret inside the filter returns 0");
    Require(std::u16string(buffers.text) == u"ab", "the discarded edit is not in the buffer");
    Publish(ImeHostInputKind::Text, "d");
    RequireText(Drain().at(0), EventUpdateText, u"dab", 1, 0, 1);
    Require(std::u16string(buffers.text) == u"dab", "the edit after the discard builds on the old text");
    Require(std::u16string(reinterpret_cast<const char16_t*>(buffers.work)) == u"dab", "the edit after the discard reaches the work copy");
    Require(sceImeClose_nid_postfix() == 0, "close the caret-inside session");
}

void CheckRefusedFilterKeepsCaret() {
    Buffers buffers;
    std::memcpy(buffers.text, u"ab", sizeof(u"ab"));
    Param param = MakeParam(buffers, 8);
    param.filter = reinterpret_cast<ImeTextFilter>(&StripXFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open with a filter refusing a character");
    Drain();
    Caret caret{};
    caret.index = 1;
    Require(sceImeSetCaret(&caret) == 0, "caret between two characters");
    Publish(ImeHostInputKind::Text, "x");
    Require(Drain().empty(), "a refused character sends no event");
    ImeKeyboardView view;
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"ab", "a refused character leaves the text");
    Require(view.caret == 1, "a refused character moved the caret");
    Publish(ImeHostInputKind::Text, "c");
    RequireText(Drain().at(0), EventUpdateText, u"acb", 2, 1, 1);
    Require(sceImeClose_nid_postfix() == 0, "close the refused character session");

    buffers = Buffers{};
    std::memcpy(buffers.text, u"a", sizeof(u"a"));
    param = MakeParam(buffers, 8);
    param.filter = reinterpret_cast<ImeTextFilter>(&ShortenFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open with a filter refusing a backspace");
    Drain();
    Publish(ImeHostInputKind::Backspace);
    Require(Drain().empty(), "a refused backspace sends no event");
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"a", "a refused backspace leaves the text");
    Require(view.caret == 1, "a refused backspace moved the caret");
    Require(sceImeClose_nid_postfix() == 0, "close the refused backspace session");
}
void CheckHostEvents() {
    Buffers buffers;
    Param param = MakeParam(buffers, 16);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "host events open");
    Drain();
    ImeTextInput input;
    SDL_Event event{};
    event.type = SDL_TEXTINPUT;
    event.text.windowID = 7;
    std::strcpy(event.text.text, "hi");
    input.HandleEvent(event, 7);
    event.text.windowID = 8;
    input.HandleEvent(event, 7);
    event = {};
    event.type = SDL_KEYDOWN;
    event.key.windowID = 7;
    event.key.keysym.scancode = SDL_SCANCODE_BACKSPACE;
    event.key.repeat = 1;
    input.HandleEvent(event, 7);
    event.key.keysym.scancode = SDL_SCANCODE_RETURN;
    input.HandleEvent(event, 7);
    event.key.repeat = 0;
    input.HandleEvent(event, 7);
    event.key.keysym.scancode = SDL_SCANCODE_A;
    input.HandleEvent(event, 7);
    event.type = SDL_KEYUP;
    event.key.keysym.scancode = SDL_SCANCODE_ESCAPE;
    input.HandleEvent(event, 7);
    const auto events = Drain();
    Require(events.size() == 3, "host event count");
    RequireText(events[0], EventUpdateText, u"hi", 2, 0, 2);
    RequireText(events[1], EventUpdateText, u"h", 1, 1, -1);
    Require(events[2].id == EventPressEnter, "host enter");
    Require(sceImeClose_nid_postfix() == 0, "host events close");
}

int32_t APS5_VABI ReinsertMiddleFilter(char16_t* outText, uint32_t* outTextLength, const char16_t*, uint32_t) {
    std::memcpy(outText, u"a\rY\nb", sizeof(u"a\rY\nb"));
    *outTextLength = 5;
    return 0;
}

void CheckMultilineHostNavigation() {
    Buffers buffers;
    Param param = MakeParam(buffers, 16);
    param.option = 1;
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "host navigation open");
    Drain();

    ImeTextInput input;
    SDL_Event key{};
    key.type = SDL_KEYDOWN;
    key.key.windowID = 7;
    SDL_Event text{};
    text.type = SDL_TEXTINPUT;
    text.text.windowID = 7;
    std::strcpy(text.text.text, "X");

    const auto check = [&](SDL_Scancode scancode, uint16_t mods, const char16_t* expected, const char* message) {
        Require(sceImeSetText(u"a\r\nbc\nd", 7) == 0, "host navigation set text");
        Caret caret{};
        caret.index = 4;
        Require(sceImeSetCaret(&caret) == 0, "host navigation set caret");
        key.key.keysym.scancode = scancode;
        key.key.keysym.mod = mods;
        input.HandleEvent(key, 7);
        input.HandleEvent(text, 7);
        Drain();
        Require(std::u16string(buffers.text) == expected, message);
    };

    check(SDL_SCANCODE_HOME, KMOD_NONE, u"a\r\nXbc\nd", "Home moves to the start of the current line");
    check(SDL_SCANCODE_END, KMOD_NONE, u"a\r\nbcX\nd", "End moves to the end of the current line");
    check(SDL_SCANCODE_HOME, KMOD_LCTRL, u"Xa\r\nbc\nd", "Ctrl+Home moves to the start of the buffer");
    check(SDL_SCANCODE_END, KMOD_RCTRL, u"a\r\nbc\ndX", "Ctrl+End moves to the end of the buffer");

    const auto edit = [&](uint32_t index, SDL_Scancode scancode, const char16_t* initial = u"a\r\nb") {
        Require(sceImeSetText(initial, static_cast<uint32_t>(std::char_traits<char16_t>::length(initial))) == 0, "set line break text");
        Caret caret{};
        caret.index = index;
        Require(sceImeSetCaret(&caret) == 0, "set caret beside CRLF");
        key.key.keysym.scancode = scancode;
        key.key.keysym.mod = KMOD_NONE;
        input.HandleEvent(key, 7);
        return Drain();
    };
    RequireCaretSteps(edit(3, SDL_SCANCODE_LEFT), 1, 2);
    input.HandleEvent(text, 7);
    Drain();
    Require(std::u16string(buffers.text) == u"aX\r\nb", "Left crosses the entire CRLF");
    RequireCaretSteps(edit(1, SDL_SCANCODE_RIGHT), 2, 2);
    input.HandleEvent(text, 7);
    Drain();
    Require(std::u16string(buffers.text) == u"a\r\nXb", "Right crosses the entire CRLF");
    for (const auto scancode : {SDL_SCANCODE_BACKSPACE, SDL_SCANCODE_DELETE}) {
        const auto events = edit(scancode == SDL_SCANCODE_BACKSPACE ? 3 : 1, scancode);
        Require(events.size() == 1, "deleting CRLF sends one edit");
        RequireText(events[0], EventUpdateText, u"ab", 1, 1, -2);

        const auto joined = edit(scancode == SDL_SCANCODE_BACKSPACE ? 3 : 2, scancode, u"a\rZ\nb");
        Require(joined.size() == 1, "joining CR and LF sends one edit");
        RequireText(joined[0], EventUpdateText, u"a\r\nb", 1, 2, -1);
        input.HandleEvent(text, 7);
        const auto typed = Drain();
        Require(typed.size() == 1, "typing after joining CRLF sends one edit");
        RequireText(typed[0], EventUpdateText, u"aX\r\nb", 2, 1, 1);
    }
    const auto joinedPair = edit(4, SDL_SCANCODE_BACKSPACE, u"a\r\U0001F600\nb");
    Require(joinedPair.size() == 1, "deleting a surrogate pair sends one edit");
    RequireText(joinedPair[0], EventUpdateText, u"a\r\nb", 1, 2, -2);
    const auto secondBreak = edit(5, SDL_SCANCODE_BACKSPACE, u"a\r\n\r\nb");
    Require(secondBreak.size() == 1, "deleting one of two line breaks sends one edit");
    RequireText(secondBreak[0], EventUpdateText, u"a\r\nb", 3, 3, -2);
    const auto loneCr = edit(0, SDL_SCANCODE_DELETE, u"\rA");
    Require(loneCr.size() == 1, "deleting a lone CR sends one edit");
    RequireText(loneCr[0], EventUpdateText, u"A", 0, 0, -1);
    const auto loneLf = edit(2, SDL_SCANCODE_BACKSPACE, u"A\n");
    Require(loneLf.size() == 1, "deleting a lone LF sends one edit");
    RequireText(loneLf[0], EventUpdateText, u"A", 1, 1, -1);
    Require(sceImeClose_nid_postfix() == 0, "host navigation close");

    param.filter = reinterpret_cast<ImeTextFilter>(&UpperFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open with uppercase filter");
    Drain();
    const auto filtered = edit(3, SDL_SCANCODE_BACKSPACE, u"A\rZ\nB");
    Require(filtered.size() == 1, "filtered deletion sends one edit");
    RequireText(filtered[0], EventUpdateText, u"A\r\nB", 1, 2, -1);
    Require(sceImeClose_nid_postfix() == 0, "close with uppercase filter");

    param.filter = reinterpret_cast<ImeTextFilter>(&ReinsertMiddleFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open with replacement filter");
    Drain();
    const auto replaced = edit(3, SDL_SCANCODE_BACKSPACE, u"a\rZ\nb");
    Require(replaced.size() == 1, "filtered replacement sends one edit");
    RequireText(replaced[0], EventUpdateText, u"a\rY\nb", 2, 2, 0);
    Require(sceImeClose_nid_postfix() == 0, "close with replacement filter");
}

void CheckMalformedHostText() {
    Buffers buffers;
    Param param = MakeParam(buffers, 16);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "malformed text open");
    Drain();

    Publish(ImeHostInputKind::Text, "\xc0\x80");
    auto events = Drain();
    Require(events.size() == 1, "overlong text event");
    RequireText(events[0], EventUpdateText, u"\ufffd\ufffd", 2, 0, 2);

    Publish(ImeHostInputKind::Text, "\xed\xa0\x80");
    events = Drain();
    Require(events.size() == 1, "surrogate text event");
    RequireText(events[0], EventUpdateText, u"\ufffd\ufffd\ufffd", 3, 2, 1);

    Publish(ImeHostInputKind::Text, "\xf4\x90\x80\x80");
    events = Drain();
    Require(events.size() == 1, "out-of-range text event");
    RequireText(events[0], EventUpdateText, u"\ufffd\ufffd\ufffd\ufffd", 4, 3, 1);

    Publish(ImeHostInputKind::Text, "\xe3\x81");
    events = Drain();
    Require(events.size() == 1, "truncated text event");
    RequireText(events[0], EventUpdateText, u"\ufffd\ufffd\ufffd\ufffd\ufffd", 5, 4, 1);
    Require(std::u16string(buffers.text) == u"\ufffd\ufffd\ufffd\ufffd\ufffd", "malformed text buffer");
    Require(sceImeClose_nid_postfix() == 0, "malformed text close");
}

constexpr std::uint32_t PadL2 = 0x0100;
constexpr std::uint32_t PadR2 = 0x0200;
constexpr std::uint32_t PadL1 = 0x0400;
constexpr std::uint32_t PadR1 = 0x0800;
constexpr std::uint32_t PadTriangle = 0x1000;
constexpr std::uint32_t PadCircle = 0x2000;
constexpr std::uint32_t PadCross = 0x4000;
constexpr std::uint32_t PadSquare = 0x8000;

int g_foreignPads = 0;

void ForeignPad(const ImeHostPad&) {
    ++g_foreignPads;
}

void Pad(std::uint32_t buttons) {
    ImePublishPad_nid_postfix({buttons, 128, 128, 0});
}

void Press(std::uint32_t button) {
    Pad(button);
    Pad(0);
}

std::u16string SelectedLabel() {
    ImeKeyboardView view;
    Require(ImeReadKeyboardView_nid_postfix(view), "keyboard view");
    for (const auto& key : view.keys) {
        if (key.selected) return key.label;
    }
    Require(false, "no selected key");
    return {};
}

ImeKeySymbol ShiftSymbol() {
    ImeKeyboardView view;
    Require(ImeReadKeyboardView_nid_postfix(view), "keyboard view for shift");
    for (const auto& key : view.keys) {
        if (key.symbol == ImeKeySymbol::ShiftOutline || key.symbol == ImeKeySymbol::ShiftFilled || key.symbol == ImeKeySymbol::CapsLock) {
            return key.symbol;
        }
    }
    Require(false, "no shift key");
    return ImeKeySymbol::None;
}

void CheckPadKeyboard() {
    Buffers buffers;
    Param param = MakeParam(buffers, 8);
    ImeKeyboardView view;
    Require(!ImeCapturesPad_nid_postfix() && !ImeReadKeyboardView_nid_postfix(view), "panel before open");
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "pad open");
    Require(ImeCapturesPad_nid_postfix(), "pad not captured");
    Require(ImeReadKeyboardView_nid_postfix(view) && view.rows != 0 && view.columns != 0 && !view.keys.empty(), "panel layout");
    Require(view.text.empty() && view.caret == 0, "panel text at open");
    Drain();

    Pad(0);
    const std::u16string key = SelectedLabel();
    Require(key.size() == 1, "selected key label");
    g_events.clear();
    Press(PadCross);
    Require(g_events.empty(), "pad edit delivered outside update");
    auto events = Drain();
    Require(events.size() == 1, "pad key event");
    RequireText(events[0], EventUpdateText, key, 1, 0, 1);
    Require(std::u16string(buffers.text) == key, "pad key buffer");
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == key && view.caret == 1, "panel text after a key");

    Press(PadTriangle);
    events = Drain();
    Require(events.size() == 1, "pad space event");
    RequireText(events[0], EventUpdateText, key + u" ", 2, 1, 1);

    Press(PadL1);
    RequireCaretSteps(Drain(), 1, 1);
    Press(PadR1);
    RequireCaretSteps(Drain(), 2, 1);

    Press(PadSquare);
    events = Drain();
    Require(events.size() == 1, "pad backspace event");
    RequireText(events[0], EventUpdateText, key, 1, 1, -1);

    Press(PadL2);
    const std::u16string upper = SelectedLabel();
    Require(upper != key, "shift changes the selected key");
    Press(PadCross);
    events = Drain();
    Require(events.size() == 1, "pad shifted key event");
    RequireText(events[0], EventUpdateText, key + upper, 2, 1, 1);
    Require(SelectedLabel() == key, "shift ends after one key");

    Pad(PadL1);
    Pad(PadL1 | PadSquare);
    Pad(0);
    events = Drain();
    Require(events.size() == 2, "pad clear events");
    Require(events[0].id == EventUpdateCaret && events[0].param.caret_move == 1, "pad clear caret step");
    RequireText(events[1], EventUpdateText, u"", 0, 0, -2);
    Require(buffers.text[0] == u'\0', "pad clear buffer");
    Pad(PadL1);
    Pad(PadL1 | PadSquare);
    Pad(0);
    Require(Drain().empty(), "clearing empty text");

    Press(PadR2);
    events = Drain();
    Require(events.size() == 1, "pad done event");
    RequireText(events[0], EventPressEnter, u"", 0, 0, 0);
    Press(PadCircle);
    events = Drain();
    Require(events.size() == 1, "pad cancel event");
    RequireText(events[0], EventPressClose, u"", 0, 0, 0);

    Require(sceImeClose_nid_postfix() == 0, "pad close");
    Require(!ImeCapturesPad_nid_postfix() && !ImeReadKeyboardView_nid_postfix(view), "panel after close");
}

void CheckPadKeyboardMultiline() {
    Buffers buffers;
    Param param = MakeParam(buffers, 8);
    param.option = 1;
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "pad multiline open");
    Drain();
    Pad(0);
    Press(PadR2);
    const auto events = Drain();
    Require(events.size() == 1, "pad multiline done event");
    RequireText(events[0], EventPressEnter, u"", 0, 0, 0);
    Require(buffers.text[0] == u'\0', "pad multiline done inserted text");
    Require(sceImeClose_nid_postfix() == 0, "pad multiline close");
}

void CheckPadKeyboardDisabled() {
    Buffers buffers;
    Param param = MakeParam(buffers, 8);
    ExtendedParam extended{};
    extended.disable_device = 1;
    ImeKeyboardView view;
    Require(sceImeOpen_nid_postfix(&param, &extended) == 0, "disabled pad open");
    Require(!ImeCapturesPad_nid_postfix() && !ImeReadKeyboardView_nid_postfix(view), "disabled pad shows a panel");
    Drain();
    Press(PadCross);
    Require(Drain().empty(), "disabled pad typed");
    Publish(ImeHostInputKind::Text, "a");
    Require(Drain().size() == 1, "host typing with the pad disabled");
    Require(sceImeClose_nid_postfix() == 0, "disabled pad close");
}

void CheckPadKeyboardForeignSink() {
    Buffers buffers;
    Param param = MakeParam(buffers, 8);
    ImeKeyboardView view;
    ImeSetHostPadSink_nid_no_patch(&ForeignPad);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "foreign sink open");
    Require(!ImeReadKeyboardView_nid_postfix(view), "panel shown over a foreign sink");
    Drain();
    Press(PadCross);
    Require(g_foreignPads == 2 && Drain().empty(), "foreign sink lost the pad");
    Require(sceImeClose_nid_postfix() == 0, "foreign sink close");
    Require(ImeCapturesPad_nid_postfix(), "close removed a foreign sink");
    ImeSetHostPadSink_nid_no_patch(nullptr);
}

void CheckPadKeyboardOneShotShift() {
    Buffers buffers;
    Param param = MakeParam(buffers, 8);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "one-shot shift open");
    Drain();

    Pad(0);
    const std::u16string lower = SelectedLabel();
    Press(PadL2);
    const std::u16string upper = SelectedLabel();
    Require(upper != lower && ShiftSymbol() == ImeKeySymbol::ShiftFilled, "one-shot shift activates");

    Press(PadCross);
    Require(SelectedLabel() == lower && ShiftSymbol() == ImeKeySymbol::ShiftOutline, "one-shot shift ends before update");
    Press(PadCross);
    auto events = Drain();
    Require(events.size() == 2, "two keys between updates deliver two events");
    RequireText(events[0], EventUpdateText, upper, 1, 0, 1);
    RequireText(events[1], EventUpdateText, upper + lower, 2, 1, 1);
    Require(std::u16string(buffers.text) == upper + lower, "second key between updates is lower case");

    Press(PadL2);
    Press(PadL2);
    Require(SelectedLabel() == upper && ShiftSymbol() == ImeKeySymbol::CapsLock, "caps lock activates");
    Press(PadCross);
    Press(PadCross);
    events = Drain();
    Require(events.size() == 2, "caps lock delivers two events");
    RequireText(events[0], EventUpdateText, upper + lower + upper, 3, 2, 1);
    RequireText(events[1], EventUpdateText, upper + lower + upper + upper, 4, 3, 1);
    Require(SelectedLabel() == upper && ShiftSymbol() == ImeKeySymbol::CapsLock, "caps lock stays active");
    Require(sceImeClose_nid_postfix() == 0, "one-shot shift close");

    buffers = Buffers{};
    param = MakeParam(buffers, 1);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "full-buffer shift open");
    Drain();
    Pad(0);
    Press(PadL2);
    Press(PadCross);
    Require(SelectedLabel() == lower && ShiftSymbol() == ImeKeySymbol::ShiftOutline, "shift ends when the queued key fits");
    Press(PadL2);
    Press(PadCross);
    Require(SelectedLabel() == upper && ShiftSymbol() == ImeKeySymbol::ShiftFilled, "shift stays active when queued input fills the limit");
    events = Drain();
    Require(events.size() == 1, "only the fitting key produces an event");
    RequireText(events[0], EventUpdateText, upper, 1, 0, 1);
    Require(SelectedLabel() == upper && ShiftSymbol() == ImeKeySymbol::ShiftFilled, "shift stays active after draining full buffer");
    Require(sceImeClose_nid_postfix() == 0, "full-buffer shift close");

    buffers = Buffers{};
    param = MakeParam(buffers, 8);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "composing shift open");
    Drain();
    Pad(0);
    Publish(ImeHostInputKind::Preedit, "ni");
    Press(PadL2);
    Press(PadCross);
    Require(SelectedLabel() == upper && ShiftSymbol() == ImeKeySymbol::ShiftFilled, "shift stays active while a preedit is queued");
    Require(Drain().empty() && buffers.text[0] == u'\0', "queued preedit swallows controller key");
    Require(SelectedLabel() == upper && ShiftSymbol() == ImeKeySymbol::ShiftFilled, "shift stays active after swallowed key");
    Publish(ImeHostInputKind::Preedit, "");
    Press(PadCross);
    Require(SelectedLabel() == lower && ShiftSymbol() == ImeKeySymbol::ShiftOutline, "shift ends once composition clears");
    events = Drain();
    Require(events.size() == 1, "key after composition clears produces one event");
    RequireText(events[0], EventUpdateText, upper, 1, 0, 1);
    Require(sceImeClose_nid_postfix() == 0, "composing shift close");

    buffers = Buffers{};
    param = MakeParam(buffers, 8);
    g_strippedUnit = upper[0];
    param.filter = reinterpret_cast<ImeTextFilter>(&StripUnitFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "filtered shift open");
    Drain();
    Pad(0);
    Press(PadL2);
    Press(PadCross);
    Require(SelectedLabel() == lower && ShiftSymbol() == ImeKeySymbol::ShiftOutline, "shift drops tentatively before filter");
    Require(Drain().empty() && buffers.text[0] == u'\0', "filter strips the shifted key");
    Require(SelectedLabel() == upper && ShiftSymbol() == ImeKeySymbol::ShiftFilled, "rejected filtered key restores one-shot shift");
    Require(sceImeClose_nid_postfix() == 0, "filtered shift close");

    buffers = Buffers{};
    param = MakeParam(buffers, 2);
    param.filter = reinterpret_cast<ImeTextFilter>(&StripXFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "freed-capacity shift open");
    Drain();
    Pad(0);
    Publish(ImeHostInputKind::Text, "xx");
    Press(PadL2);
    Press(PadCross);
    Require(SelectedLabel() == upper && ShiftSymbol() == ImeKeySymbol::ShiftFilled, "projected full buffer keeps shift before filter frees room");
    events = Drain();
    Require(events.size() == 1, "shifted key commits once filter frees capacity");
    RequireText(events[0], EventUpdateText, upper, 1, 0, 1);
    Require(SelectedLabel() == lower && ShiftSymbol() == ImeKeySymbol::ShiftOutline, "committed shifted key consumes one-shot shift");
    Press(PadCross);
    events = Drain();
    Require(events.size() == 1, "next key after reconciled shift is lower case");
    RequireText(events[0], EventUpdateText, upper + lower, 2, 1, 1);
    Require(sceImeClose_nid_postfix() == 0, "freed-capacity shift close");
}

int32_t APS5_VABI ExpandFilter(char16_t* outText, uint32_t* outTextLength, const char16_t* sourceText, uint32_t sourceTextLength) {
    constexpr char16_t prefix[] = u"xxxxxx";
    constexpr uint32_t prefixLength = 6;
    const uint32_t limit = *outTextLength;
    uint32_t written = 0;
    for (uint32_t i = 0; i < prefixLength && written < limit; ++i) {
        outText[written++] = prefix[i];
    }
    for (uint32_t i = 0; i < sourceTextLength && written < limit; ++i) {
        outText[written++] = sourceText[i];
    }
    *outTextLength = written;
    return 0;
}

GuestPage* g_reprotectPage = nullptr;
int g_nestedUpdateRc = -1;

int32_t APS5_VABI ReprotectAndRejectFilter(char16_t*, uint32_t*, const char16_t*, uint32_t) {
    if (g_reprotectPage != nullptr) g_reprotectPage->MakeReadOnly();
    return 1;
}

int32_t APS5_VABI NavigateReprotectAndRejectFilter(char16_t*, uint32_t*, const char16_t*, uint32_t) {
    g_nestedUpdateRc = sceImeUpdate(Record);
    if (g_reprotectPage != nullptr) g_reprotectPage->MakeReadOnly();
    return 1;
}

int32_t APS5_VABI UpdateAndRejectXFilter(char16_t* outText, uint32_t* outTextLength, const char16_t* sourceText, uint32_t sourceTextLength) {
    if (std::u16string_view(sourceText, sourceTextLength).find(u'x') != std::u16string_view::npos) {
        g_nestedUpdateRc = sceImeUpdate(Record);
        return 1;
    }
    return StripXFilter(outText, outTextLength, sourceText, sourceTextLength);
}

void CheckRefusedFilterKeepsNestedCommit() {
    Buffers buffers;
    std::memcpy(buffers.text, u"ab", sizeof(u"ab"));
    Param param = MakeParam(buffers, 8);
    param.filter = reinterpret_cast<ImeTextFilter>(&UpdateAndRejectXFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open with a filter that updates before refusing");
    Drain();
    Caret caret{};
    caret.index = 1;
    Require(sceImeSetCaret(&caret) == 0, "caret before the nested commit");
    g_nestedUpdateRc = -1;
    Publish(ImeHostInputKind::Text, "x");
    Publish(ImeHostInputKind::Backspace);
    const auto events = Drain();
    Require(g_nestedUpdateRc == 0 && events.size() == 1, "nested update delivers its commit");
    RequireText(events[0], EventUpdateText, u"ab", 1, 1, -1);
    ImeKeyboardView view;
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"ab", "refusal keeps the nested commit text");
    Require(view.caret == 1, "refusal moved the caret of a nested commit");
    Publish(ImeHostInputKind::Text, "c");
    RequireText(Drain().at(0), EventUpdateText, u"acb", 2, 1, 1);
    Require(sceImeClose_nid_postfix() == 0, "close the nested commit session");
}

int g_failedSetInsideRc = 0;

int32_t APS5_VABI FailingSetInsideAndStripFilter(char16_t* outText, uint32_t* outTextLength, const char16_t*, uint32_t) {
    g_failedSetInsideRc = sceImeSetText(u"wxyz", 4);
    outText[0] = u'a';
    *outTextLength = 1;
    return 0;
}

enum class OuterFilterResult {
    StripToOldText,
    AcceptStaleEdit,
    Fail,
};

OuterFilterResult g_outerFilterResult = OuterFilterResult::StripToOldText;
bool g_outerFilterRan = false;

int32_t APS5_VABI NestedCommitFilter(char16_t* outText, uint32_t* outTextLength, const char16_t* sourceText,
                                     uint32_t sourceTextLength) {
    const std::u16string_view source(sourceText, sourceTextLength);
    if (source.find(u'y') == std::u16string_view::npos) {
        g_outerFilterRan = true;
        g_nestedUpdateRc = sceImeUpdate(Record);
        if (g_outerFilterResult == OuterFilterResult::Fail) return 1;
        uint32_t length = 0;
        for (const char16_t unit : source) {
            if (g_outerFilterResult == OuterFilterResult::StripToOldText && unit == u'x') continue;
            outText[length++] = (g_outerFilterResult == OuterFilterResult::AcceptStaleEdit && unit == u'x') ? u'X' : unit;
        }
        *outTextLength = length;
        return 0;
    }
    return StripXFilter(outText, outTextLength, sourceText, sourceTextLength);
}

int32_t APS5_VABI UpdateOnJoinedBreak(char16_t* outText, uint32_t* outTextLength, const char16_t* sourceText,
                                      uint32_t sourceTextLength) {
    std::u16string_view text(sourceText, sourceTextLength);
    if (text == u"a\n\r\nb" || text == u"a\r\nb" || text == u"a\r\n\r\nb" || text == u"ab\r\nb") {
        g_nestedUpdateRc = sceImeUpdate(Record);
    }
    if (text == u"a\r\n\r\nb") text = u"a\rZ\n\r\nb";
    if (text == u"ab\r\nb") text.remove_prefix(2);
    if (text == u"abc\r\ny" || text == u"abc\r\n") {
        g_nestedUpdateRc = sceImeUpdate(Record);
        text = text.size() == 5 ? u"abc\n" : u"abc\ny";
    }
    std::memcpy(outText, text.data(), text.size() * sizeof(char16_t));
    *outTextLength = static_cast<uint32_t>(text.size());
    return 0;
}

int32_t APS5_VABI RestoreNestedText(char16_t* outText, uint32_t* outTextLength, const char16_t* sourceText,
                                    uint32_t sourceTextLength) {
    std::u16string_view text(sourceText, sourceTextLength);
    if (text == u"a" || text == u"aa") Require(sceImeUpdate(Record) == 0, "run nested tentative edit");
    if (text == u"a") text = u"aa";
    else if (text == u"aa") text = u"a";
    else if (text == u"aax") text = u"aa";
    std::memcpy(outText, text.data(), text.size() * sizeof(char16_t));
    *outTextLength = static_cast<uint32_t>(text.size());
    return 0;
}

void CheckNestedRollbackCaret() {
    Buffers buffers;
    Param param = MakeParam(buffers, 16);
    param.filter = reinterpret_cast<ImeTextFilter>(&RestoreNestedText);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open for nested rollback");
    Drain();
    Require(sceImeSetText(u"aa", 2) == 0, "set repeated text");
    Caret caret{};
    Require(sceImeSetCaret(&caret) == 0, "start before the first letter");
    Publish(ImeHostInputKind::Delete);
    Publish(ImeHostInputKind::End);
    Publish(ImeHostInputKind::Text, "a");
    Publish(ImeHostInputKind::Text, "x");
    RequireCaretSteps(Drain(), 2, 1);
    ImeKeyboardView view;
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"aa" && view.caret == 1,
            "host and guest agree after nested rollback");
    Require(sceImeClose_nid_postfix() == 0, "close after nested rollback");
}

int32_t APS5_VABI RestoreAfterCaretChange(char16_t* outText, uint32_t* outTextLength, const char16_t* sourceText,
                                          uint32_t sourceTextLength) {
    const std::u16string_view text(sourceText, sourceTextLength);
    if (text == u"a\rZa\n\r\nb" || text == u"a\rZ\n\r\nba") {
        Caret caret{};
        caret.index = 3;
        Require(sceImeSetCaret(&caret) == 0, "place the caret after Z inside the filter");
    }
    Require(sceImeUpdate(Record) == 0, "process nested input after setting the caret");
    const std::u16string_view restored = text == u"a\rZ\n\r\nb" ? u"a\rZa\n\r\nb" : u"a\rZ\n\r\nb";
    std::memcpy(outText, restored.data(), restored.size() * sizeof(char16_t));
    *outTextLength = static_cast<uint32_t>(restored.size());
    return 0;
}

void CheckNestedRollbackAfterCaretChange() {
    Buffers buffers;
    Param param = MakeParam(buffers, 16);
    param.option = 1;
    param.filter = reinterpret_cast<ImeTextFilter>(&RestoreAfterCaretChange);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open for nested rollback after setting the caret");
    Drain();
    Require(sceImeSetText(u"a\rZ\n\r\nb", 7) == 0, "set separated and paired breaks");
    Caret caret{};
    caret.index = 3;
    Require(sceImeSetCaret(&caret) == 0, "start after Z");
    Publish(ImeHostInputKind::Text, "a");
    Publish(ImeHostInputKind::Delete);
    Publish(ImeHostInputKind::Backspace);
    Publish(ImeHostInputKind::Right);
    const auto events = Drain();
    ImeKeyboardView view;
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"a\rZ\n\r\nb" && view.caret == 4,
            "nested rollback restores the text and places the host caret after LF");
    Require(events.size() == 3, "rollback must correct the guest caret after setting it in a filter");
    RequireCaretSteps({events[0], events[1]}, 2, 2);
    RequireCaretSteps({events[2]}, 1, 1);
    caret.index = 7;
    Require(sceImeSetCaret(&caret) == 0, "start at the end");
    Publish(ImeHostInputKind::Text, "a");
    Require(Drain().empty(), "setting the caret inside a filter needs no extra steps");
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"a\rZ\n\r\nb" && view.caret == 3,
            "rollback keeps the explicit caret after Z");
    Require(sceImeClose_nid_postfix() == 0, "close after nested rollback with a caret change");
}

void CheckDiscardedCrInsertion() {
    Buffers buffers;
    Param param = MakeParam(buffers, 16);
    param.option = 1;
    param.filter = reinterpret_cast<ImeTextFilter>(&UpdateOnJoinedBreak);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open for discarded insertion");
    Drain();
    using Input = ImeHostInputKind;
    constexpr uint32_t left = 1;
    constexpr uint32_t right = 2;
    const auto check = [&](const std::u16string& original, const std::vector<Input>& moves,
                           const std::vector<uint32_t>& steps, uint32_t index) {
        Require(sceImeSetText(original.c_str(), static_cast<uint32_t>(original.size())) == 0, "set text with LF");
        Caret caret{};
        caret.index = 3;
        Require(sceImeSetCaret(&caret) == 0, "place caret before LF");
        g_nestedUpdateRc = -1;
        Publish(Input::Text, "\r");
        for (const auto move : moves) Publish(move);
        const auto events = Drain();
        Require(g_nestedUpdateRc == 0, "navigate during filter");
        ImeKeyboardView view;
        Require(ImeReadKeyboardView_nid_postfix(view) && view.text == original && view.caret == index,
                "discarded CR preserves navigation");
        Require(events.size() == steps.size(), "discarded CR caret event count");
        for (std::size_t i = 0; i < steps.size(); ++i)
            Require(events[i].id == EventUpdateCaret && events[i].param.caret_move == steps[i], "discarded CR caret step");
        Publish(Input::Text, "X");
        const auto marker = Drain();
        Require(marker.size() == 1, "only the marker updates text");
        auto marked = original;
        marked.insert(index, u"X");
        RequireText(marker[0], EventUpdateText, marked, index + 1, index, 1);
    };
    check(u"abc\ny", {Input::Right}, {right}, 4);
    check(u"abc\ny", {Input::Left}, {left, left, right}, 2);
    check(u"abc\ny", {Input::Left, Input::Left}, {left, left, left, right}, 1);
    check(u"abc\n", {Input::Right}, {right}, 4);
    check(u"abc\ny", {Input::End}, {right, right}, 5);
    check(u"abc\ny", {Input::Right, Input::Right}, {right, right}, 5);
    check(u"abc\ny", {Input::End, Input::Left}, {right, left, right}, 4);
    Require(sceImeClose_nid_postfix() == 0, "close after discarded insertion");
}

void CheckNestedEraseAtJoinedBreak() {
    Buffers buffers;
    Param param = MakeParam(buffers, 16);
    param.option = 1;
    param.filter = reinterpret_cast<ImeTextFilter>(&UpdateOnJoinedBreak);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open for nested erase");
    Drain();
    for (const auto second : {ImeHostInputKind::Backspace, ImeHostInputKind::Delete}) {
        Require(sceImeSetText(u"a\rZ\nb", 5) == 0, "set separated CR and LF");
        Caret caret{};
        caret.index = 3;
        Require(sceImeSetCaret(&caret) == 0, "set caret after Z");
        g_nestedUpdateRc = -1;
        Publish(ImeHostInputKind::Backspace);
        Publish(second);
        const auto events = Drain();
        Require(g_nestedUpdateRc == 0 && events.size() == 1, "only the nested erase commits");
        if (second == ImeHostInputKind::Backspace) RequireText(events[0], EventUpdateText, u"\r\nb", 0, 0, -1);
        else RequireText(events[0], EventUpdateText, u"ab", 1, 1, -2);
    }
    Caret caret{};
    caret.index = 3;
    const auto rollback = [&](const std::vector<ImeHostInputKind>& moves, const std::vector<uint32_t>& steps,
                              const std::u16string& marked, uint32_t index) {
        Require(sceImeSetText(u"a\rZ\n\r\nb", 7) == 0, "set separated and paired breaks");
        Require(sceImeSetCaret(&caret) == 0, "set caret before refused erase");
        g_nestedUpdateRc = -1;
        Publish(ImeHostInputKind::Backspace);
        for (const auto move : moves) Publish(move);
        const auto events = Drain();
        Require(g_nestedUpdateRc == 0 && events.size() == steps.size(), "rollback caret step count");
        for (std::size_t i = 0; i < steps.size(); ++i) {
            Require(events[i].id == EventUpdateCaret && events[i].param.caret_move == steps[i], "rollback caret step");
        }
        Require(std::u16string(buffers.text) == u"a\rZ\n\r\nb", "refused erase preserves the original text");
        Publish(ImeHostInputKind::Text, "X");
        const auto marker = Drain();
        Require(marker.size() == 1, "only the marker insertion updates text");
        RequireText(marker[0], EventUpdateText, marked, index + 1, index, 1);
        Require(std::u16string(buffers.text) == marked, "rollback preserves the adjacent CRLF");
    };
    using Input = ImeHostInputKind;
    constexpr uint32_t left = 1;
    constexpr uint32_t right = 2;
    rollback({Input::Right}, {right, right, left}, u"a\rZ\nX\r\nb", 4);
    rollback({Input::End, Input::Left}, {right, right, right, right, right, left, right}, u"a\rZ\n\r\nbX", 7);
    rollback({Input::End, Input::Left, Input::Left}, {right, right, right, right, right, left, left, left}, u"a\rZ\nX\r\nb", 4);
    Require(sceImeSetText(u"\n\r\nb", 4) == 0, "set breaks before nested commit");
    caret.index = 0;
    Require(sceImeSetCaret(&caret) == 0, "start before breaks");
    Publish(Input::Text, "a");
    Publish(Input::Text, "\rZ");
    Publish(Input::Backspace);
    Publish(Input::Right);
    const auto committed = Drain();
    Require(committed.size() == 4, "rollback after nested commit corrects the caret");
    Require(committed[0].id == EventUpdateText && committed[0].param.text.caret_index == 3, "nested commit at Z");
    RequireCaretSteps({committed[1], committed[2]}, right, 2);
    RequireCaretSteps({committed[3]}, left, 1);
    Require(sceImeSetText(u"ab\rZ\nb", 6) == 0, "set text before filtered removal");
    caret.index = 4;
    Require(sceImeSetCaret(&caret) == 0, "set caret before filtered removal");
    g_nestedUpdateRc = -1;
    Publish(ImeHostInputKind::Backspace);
    Publish(ImeHostInputKind::Left);
    const auto filtered = Drain();
    Require(g_nestedUpdateRc == 0 && !filtered.empty(), "nested navigation before filtering");
    RequireText(filtered.back(), EventUpdateText, u"\r\nb", 0, 0, -3);
    Require(sceImeClose_nid_postfix() == 0, "close after nested erase");
}

void CheckStaleOuterFilterAfterNestedCommit() {
    const OuterFilterResult cases[] = {
        OuterFilterResult::StripToOldText,
        OuterFilterResult::AcceptStaleEdit,
        OuterFilterResult::Fail,
    };
    for (const OuterFilterResult mode : cases) {
        Buffers buffers;
        std::memcpy(buffers.text, u"ab", sizeof(u"ab"));
        Param param = MakeParam(buffers, 8);
        param.filter = reinterpret_cast<ImeTextFilter>(&NestedCommitFilter);
        Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open for stale outer filter after nested commit");
        Drain();
        Caret caret{};
        caret.index = 1;
        Require(sceImeSetCaret(&caret) == 0, "caret before stale outer filter edit");
        g_outerFilterResult = mode;
        g_outerFilterRan = false;
        g_nestedUpdateRc = -1;
        Publish(ImeHostInputKind::Text, "x");
        Publish(ImeHostInputKind::Text, "y");
        const auto events = Drain();
        Require(g_outerFilterRan && g_nestedUpdateRc == 0, "outer filter ran nested commit");
        Require(events.size() == 1, "stale outer filter emitted an extra event");
        RequireText(events[0], EventUpdateText, u"ayb", 3, 1, 0);
        Require(std::u16string(buffers.text) == u"ayb", "stale outer filter changed input buffer");
        Require(std::u16string(reinterpret_cast<const char16_t*>(buffers.work)) == u"ayb",
                "stale outer filter changed work buffer");
        ImeKeyboardView view;
        Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"ayb" && view.caret == 3,
                "stale outer filter desynced session view");
        Publish(ImeHostInputKind::Text, "z");
        RequireText(Drain().at(0), EventUpdateText, u"aybz", 4, 3, 1);
        Require(sceImeClose_nid_postfix() == 0, "close after stale outer filter check");
    }

    Buffers buffers;
    std::memcpy(buffers.text, u"ab", sizeof(u"ab"));
    Param param = MakeParam(buffers, 8);
    param.filter = reinterpret_cast<ImeTextFilter>(&NestedCommitFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open for shifted key stale outer filter");
    Drain();
    Caret caret{};
    caret.index = 1;
    Require(sceImeSetCaret(&caret) == 0, "caret before shifted key stale outer filter");
    Pad(0);
    const std::u16string lower = SelectedLabel();
    Press(PadL2);
    const std::u16string upper = SelectedLabel();
    Require(upper != lower && upper != u"x" && upper != u"y" && lower != u"y" &&
                ShiftSymbol() == ImeKeySymbol::ShiftFilled,
            "shift activates before stale outer filter");
    g_outerFilterResult = OuterFilterResult::Fail;
    g_outerFilterRan = false;
    g_nestedUpdateRc = -1;
    Press(PadCross);
    Publish(ImeHostInputKind::Text, "y");
    const std::u16string expected = u"a" + upper + u"yb";
    const auto events = Drain();
    Require(g_outerFilterRan && g_nestedUpdateRc == 0, "shifted key outer filter ran nested commit");
    Require(events.size() == 1, "shifted key stale outer filter emitted an extra event");
    RequireText(events[0], EventUpdateText, expected, 3, 2, 1);
    Require(std::u16string(buffers.text) == expected, "shifted key stale outer filter changed input buffer");
    Require(std::u16string(reinterpret_cast<const char16_t*>(buffers.work)) == expected,
            "shifted key stale outer filter changed work buffer");
    Require(SelectedLabel() == lower && ShiftSymbol() == ImeKeySymbol::ShiftOutline,
            "nested commit retaining shifted key must keep one-shot shift consumed");
    Press(PadCross);
    RequireText(Drain().at(0), EventUpdateText, u"a" + upper + u"y" + lower + u"b", 4, 3, 1);
    Require(sceImeClose_nid_postfix() == 0, "close after shifted key stale outer filter");
}

void CheckGuardedFilteredEditCaretRollback() {
    GuardedTextPages guardedWork;
    char16_t* work = guardedWork.AtEnd(6);
    char16_t text[2049] = {u'a', u'b', u'\0'};
    Buffers buffers;
    Param param = MakeParam(buffers, 8);
    param.input_text_buffer = text;
    param.work = work;
    param.filter = reinterpret_cast<ImeTextFilter>(&ExpandFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open for guarded filtered caret rollback");
    Drain();

    const Caret caretZero{0.0f, 0.0f, 0, 0};
    Require(sceImeSetCaret(&caretZero) == 0, "set caret to zero before refused filtered insert");
    g_events.clear();
    Publish(ImeHostInputKind::Text, "c");
    errno = 71;
    Require(sceImeUpdate(Record) == InvalidAddress, "refused filtered insert");
    Require(errno == 71 && g_events.empty(), "preserve errno and drop events on refused filtered insert");
    Require(std::u16string(text) == u"ab" && std::u16string(work) == u"ab", "refused filtered insert kept buffers");
    ImeKeyboardView view;
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"ab" && view.caret == 0,
            "refused filtered insert restored caret");

    Pad(0);
    const std::u16string lower = SelectedLabel();
    Press(PadL2);
    const std::u16string upper = SelectedLabel();
    Require(upper != lower && ShiftSymbol() == ImeKeySymbol::ShiftFilled, "shift activates before refused filtered pad key");
    Press(PadCross);
    errno = 73;
    Require(sceImeUpdate(Record) == InvalidAddress, "refused filtered pad key");
    Require(errno == 73 && g_events.empty(), "preserve errno on refused filtered pad key");
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"ab" && view.caret == 0,
            "refused filtered pad key restored caret");
    Require(SelectedLabel() == upper && ShiftSymbol() == ImeKeySymbol::ShiftFilled,
            "refused filtered pad key restored one-shot shift");

    Require(sceImeSetText(u"abc", 3) == 0, "set text before refused filtered backspace");
    const Caret caretTwo{0.0f, 0.0f, 0, 2};
    Require(sceImeSetCaret(&caretTwo) == 0, "set caret to two before refused filtered backspace");
    Publish(ImeHostInputKind::Backspace);
    errno = 79;
    Require(sceImeUpdate(Record) == InvalidAddress, "refused filtered backspace");
    Require(errno == 79 && g_events.empty(), "preserve errno on refused filtered backspace");
    Require(std::u16string(text) == u"abc" && std::u16string(work) == u"abc", "refused filtered backspace kept buffers");
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"abc" && view.caret == 2,
            "refused filtered backspace restored caret");

    Pad(PadL1);
    Pad(PadL1 | PadSquare);
    Pad(0);
    g_events.clear();
    errno = 83;
    Require(sceImeUpdate(Record) == InvalidAddress, "refused filtered clear");
    Require(errno == 83, "preserve errno on refused filtered clear");
    RequireCaretSteps(g_events, 1, 1);
    g_events.clear();
    Require(std::u16string(text) == u"abc" && std::u16string(work) == u"abc", "refused filtered clear kept buffers");
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"abc" && view.caret == 1,
            "refused filtered clear restored pre-clear caret");
    Require(sceImeClose_nid_postfix() == 0, "close after guarded filtered caret rollback");

    GuestPage workPage;
    char16_t reprotectText[2049] = {u'a', u'b', u'\0'};
    param = MakeParam(buffers, 8);
    param.input_text_buffer = reprotectText;
    param.work = workPage.base;
    param.filter = reinterpret_cast<ImeTextFilter>(&ReprotectAndRejectFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open for reprotecting filter");
    Drain();
    Require(sceImeSetCaret(&caretZero) == 0, "set caret to zero for reprotecting filter");
    g_reprotectPage = &workPage;
    Publish(ImeHostInputKind::Text, "c");
    g_events.clear();
    errno = 89;
    Require(sceImeUpdate(Record) == InvalidAddress, "reprotected work during filter");
    g_reprotectPage = nullptr;
    Require(errno == 89 && g_events.empty(), "preserve errno when filter reprotects work");
    Require(std::u16string(reprotectText) == u"ab", "reprotected work kept input buffer");
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"ab" && view.caret == 0,
            "reprotected work restored session text and caret");
    Require(sceImeClose_nid_postfix() == 0, "close after reprotecting filter");

    GuestPage navDeleteWorkPage;
    char16_t navDeleteText[2049] = {u'a', u'b', u'c', u'd', u'\0'};
    param = MakeParam(buffers, 8);
    param.input_text_buffer = navDeleteText;
    param.work = navDeleteWorkPage.base;
    param.filter = reinterpret_cast<ImeTextFilter>(&NavigateReprotectAndRejectFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open for navigation during refused filtered delete");
    Drain();
    Require(sceImeSetCaret(&caretTwo) == 0, "set caret to two before navigated refused delete");
    g_reprotectPage = &navDeleteWorkPage;
    g_nestedUpdateRc = -1;
    Publish(ImeHostInputKind::Delete);
    Publish(ImeHostInputKind::Left);
    g_events.clear();
    errno = 91;
    Require(sceImeUpdate(Record) == InvalidAddress, "refused filtered delete after delivered caret move");
    g_reprotectPage = nullptr;
    Require(errno == 91 && g_nestedUpdateRc == 0, "preserve errno on refused delete with nested navigation");
    RequireCaretSteps(g_events, 1, 1);
    Require(std::u16string(navDeleteText) == u"abcd", "refused delete with nested navigation kept input buffer");
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"abcd" && view.caret == 1,
            "refused delete preserved caret move already delivered during filter");
    Require(sceImeClose_nid_postfix() == 0, "close after refused delete with nested navigation");

    GuestPage navInsertWorkPage;
    char16_t navInsertText[2049] = {u'a', u'b', u'c', u'd', u'\0'};
    param = MakeParam(buffers, 8);
    param.input_text_buffer = navInsertText;
    param.work = navInsertWorkPage.base;
    param.filter = reinterpret_cast<ImeTextFilter>(&NavigateReprotectAndRejectFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open for navigation during refused filtered insert");
    Drain();
    Require(sceImeSetCaret(&caretTwo) == 0, "set caret to two before navigated refused insert");
    g_reprotectPage = &navInsertWorkPage;
    g_nestedUpdateRc = -1;
    Publish(ImeHostInputKind::Text, "xy");
    Publish(ImeHostInputKind::Left);
    g_events.clear();
    errno = 97;
    Require(sceImeUpdate(Record) == InvalidAddress, "refused filtered insert after delivered caret move");
    g_reprotectPage = nullptr;
    Require(errno == 97 && g_nestedUpdateRc == 0, "preserve errno on refused insert with nested navigation");
    RequireCaretSteps(g_events, 1, 1);
    Require(std::u16string(navInsertText) == u"abcd", "refused insert with nested navigation kept input buffer");
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"abcd" && view.caret == 1,
            "refused insert preserved relative caret move already delivered during filter");
    Require(sceImeClose_nid_postfix() == 0, "close after refused insert with nested navigation");
    g_events.clear();
}

void CheckFaultSafeSyncBuffers() {
#ifdef _WIN32
    constexpr std::size_t blockBytes = 0x10000;
    constexpr std::size_t subpageBytes = 0x1000;
    struct DirectSubpageGuard {
        HANDLE section = nullptr;
        std::uint8_t* base = nullptr;

        DirectSubpageGuard() {
            section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, blockBytes, nullptr);
            Require(section != nullptr, "CreateFileMappingW failed");
            base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(blockBytes, blockBytes));
            Require(base != nullptr, "GuestArenaAllocate failed");
            GuestArena::GuestArenaMapDirect_nid_postfix(base, blockBytes, section, 0, PAGE_READWRITE);
            DWORD previous = 0;
            Require(VirtualProtect(base + subpageBytes, subpageBytes, PAGE_READONLY, &previous) != 0,
                    "VirtualProtect subpage failed");
        }

        ~DirectSubpageGuard() {
            if (base != nullptr) {
                GuestArena::GuestArenaReset_nid_postfix(base, blockBytes);
                GuestArena::GuestArenaRelease_nid_postfix(base, blockBytes);
            }
            if (section != nullptr) {
                GuestArena::GuestArenaForgetSection_nid_postfix(section);
                CloseHandle(section);
            }
        }

        char16_t* BoundaryUnits(std::size_t unitsBeforeBoundary) const {
            return reinterpret_cast<char16_t*>(base + subpageBytes - unitsBeforeBoundary * sizeof(char16_t));
        }
    };

    DirectSubpageGuard guardedWork;
    char16_t* work = guardedWork.BoundaryUnits(2);
    Buffers buffers;
    char16_t openText[2049] = {u'a', u'b', u'c', u'd', u'\0'};
    Param openParam = MakeParam(buffers, 16);
    openParam.input_text_buffer = openText;
    openParam.work = work;
    errno = 61;
    Require(sceImeOpen_nid_postfix(&openParam, nullptr) == InvalidAddress, "fault-safe open across unwritable subpage");
    Require(errno == 61 && !ImeCapturesKeyboard_nid_postfix(), "fault-safe open preserved errno and claimed nothing");
    Require(std::u16string(openText) == u"abcd", "fault-safe open preserved input buffer");

    char16_t text[2049] = {u'a', u'\0'};
    Param param = MakeParam(buffers, 16);
    param.input_text_buffer = text;
    param.work = work;
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open before fault-safe SyncBuffers checks");
    Drain();

    errno = 67;
    Require(sceImeSetText(u"abcd", 4) == InvalidAddress, "fault-safe setText across unwritable work subpage");
    Require(errno == 67, "fault-safe setText preserved errno");
    Require(std::u16string(text) == u"a", "fault-safe setText rolled back input buffer");
    Require(std::u16string(work) == u"a", "fault-safe setText rolled back writable work prefix");

    const Caret caretZero{0.0f, 0.0f, 0, 0};
    Require(sceImeSetCaret(&caretZero) == 0, "set caret to zero before fault-safe edit");
    Publish(ImeHostInputKind::Text, "xyz");
    g_events.clear();
    errno = 71;
    Require(sceImeUpdate(Record) == InvalidAddress, "fault-safe edit across unwritable work subpage");
    Require(errno == 71 && g_events.empty(), "fault-safe edit preserved errno and queued no event");
    Require(std::u16string(text) == u"a", "fault-safe edit rolled back input buffer");
    Require(std::u16string(work) == u"a", "fault-safe edit rolled back writable work prefix");
    ImeKeyboardView view;
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"a" && view.caret == 0,
            "fault-safe edit restored session text and caret");
    Require(sceImeClose_nid_postfix() == 0, "close after fault-safe work checks");

    DirectSubpageGuard guardedInput;
    char16_t* inputAtBoundary = guardedInput.BoundaryUnits(2);
    inputAtBoundary[0] = u'z';
    inputAtBoundary[1] = u'\0';
    param = MakeParam(buffers, 16);
    param.input_text_buffer = inputAtBoundary;
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open with input buffer near unwritable subpage");
    Drain();
    errno = 73;
    Require(sceImeSetText(u"wxyz", 4) == InvalidAddress, "fault-safe setText across unwritable input subpage");
    Require(errno == 73, "fault-safe input subpage preserved errno");
    Require(std::u16string(inputAtBoundary) == u"z", "fault-safe input subpage rolled back writable prefix");
    Require(std::u16string(reinterpret_cast<const char16_t*>(buffers.work)) == u"z",
            "fault-safe input subpage kept work buffer");
    Require(sceImeClose_nid_postfix() == 0, "close after fault-safe input subpage checks");

    char16_t* workFourUnits = guardedWork.BoundaryUnits(4);
    char16_t filterSetText[2049] = {u'a', u'\0'};
    param = MakeParam(buffers, 16);
    param.input_text_buffer = filterSetText;
    param.work = workFourUnits;
    param.filter = reinterpret_cast<ImeTextFilter>(&FailingSetInsideAndStripFilter);
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open for failing setText inside filter");
    Drain();
    g_failedSetInsideRc = 0;
    Publish(ImeHostInputKind::Text, "bc");
    Require(Drain().empty(), "stripped edit after failing setText inside filter sends no update event");
    Require(g_failedSetInsideRc == InvalidAddress, "setText inside filter failed across unwritable work subpage");
    Require(std::u16string(filterSetText) == u"a", "failing setText inside filter kept committed input text");
    Require(std::u16string(workFourUnits) == u"a", "failing setText inside filter rolled work back to committed text");
    Publish(ImeHostInputKind::Enter);
    const auto enterEvents = Drain();
    Require(enterEvents.size() == 1, "enter after failing setText inside filter");
    RequireText(enterEvents[0], EventPressEnter, u"a", 1, 1, 0);
    Require(sceImeClose_nid_postfix() == 0, "close after failing setText inside filter");
    g_events.clear();
#endif
}

}

int main() {
    CheckValidation();
    CheckGuardedOpen();
    CheckGuardedSetTextDestination();
    CheckGuardedEdit();
    CheckGuardedFilteredEditCaretRollback();
    CheckFaultSafeSyncBuffers();
    CheckEditing();
    CheckMultiline();
    CheckCaretSurrogateBoundary();
    CheckTextFilter();
    CheckRefusedFilterKeepsCaret();
    CheckRefusedFilterKeepsNestedCommit();
    CheckDiscardedCrInsertion();
    CheckNestedEraseAtJoinedBreak();
    CheckNestedRollbackCaret();
    CheckNestedRollbackAfterCaretChange();
    CheckStaleOuterFilterAfterNestedCommit();
    CheckHostEvents();
    CheckMultilineHostNavigation();
    CheckMalformedHostText();
    CheckPadKeyboard();
    CheckPadKeyboardOneShotShift();
    CheckPadKeyboardMultiline();
    CheckPadKeyboardDisabled();
    CheckPadKeyboardForeignSink();
}
