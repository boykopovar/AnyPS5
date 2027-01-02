#include "prx/libSceImeDialog/include/Api.hpp"
#include "prx/libSceIme/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libSceIme/include/ImeInput.hpp"
#include "prx/libSceIme/include/ImeKeyboardView.hpp"
#include "prx/libSceVideoOut/include/ImeTextInput.hpp"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

constexpr unsigned WindowId = 7;
constexpr int StatusRunning = 1;
#ifdef __APPLE__
constexpr unsigned PasteModifier = KMOD_LGUI;
constexpr unsigned WrongModifier = KMOD_LCTRL;
#else
constexpr unsigned PasteModifier = KMOD_LCTRL;
constexpr unsigned WrongModifier = KMOD_LGUI;
#endif

std::string g_clipboard;
bool g_clipboardAvailable = true;
int g_reads = 0;
ImeTextInput g_window;

bool ReadClipboard(std::string& text) {
    ++g_reads;
    if (!g_clipboardAvailable) return false;
    text = g_clipboard;
    return true;
}

void APS5_VABI Ignore(void*, const ImeEvent*) {}

void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

void Edit(const char* utf8, std::int32_t start, std::int32_t length, unsigned windowId = WindowId) {
    SDL_Event event{};
    event.type = SDL_TEXTEDITING;
    event.edit.windowID = windowId;
    std::strncpy(event.edit.text, utf8, sizeof(event.edit.text) - 1);
    event.edit.start = start;
    event.edit.length = length;
    g_window.HandleEvent(event, WindowId);
}

void EditExtended(const char* utf8, std::int32_t start, std::int32_t length, unsigned windowId = WindowId) {
    const int allocations = SDL_GetNumAllocations();
    SDL_Event event{};
    event.type = SDL_TEXTEDITING_EXT;
    event.editExt.windowID = windowId;
    event.editExt.text = SDL_strdup(utf8);
    Require(event.editExt.text != nullptr, "allocate extended preedit");
    event.editExt.start = start;
    event.editExt.length = length;
    g_window.HandleEvent(event, WindowId);
    Require(SDL_GetNumAllocations() == allocations + 1 && std::strcmp(event.editExt.text, utf8) == 0, "the extended preedit handler released or changed text its caller owns");
    SDL_free(event.editExt.text);
}

void Type(const char* utf8) {
    SDL_Event event{};
    event.type = SDL_TEXTINPUT;
    event.text.windowID = WindowId;
    std::strncpy(event.text.text, utf8, sizeof(event.text.text) - 1);
    g_window.HandleEvent(event, WindowId);
}

void Key(SDL_Scancode scancode, SDL_Keycode sym, unsigned modifiers, bool repeat = false, unsigned type = SDL_KEYDOWN, unsigned windowId = WindowId) {
    SDL_Event event{};
    event.type = type;
    event.key.windowID = windowId;
    event.key.keysym.scancode = scancode;
    event.key.keysym.sym = sym;
    event.key.keysym.mod = static_cast<Uint16>(modifiers);
    event.key.repeat = repeat ? 1 : 0;
    g_window.HandleEvent(event, WindowId);
}

Param DialogParam(char16_t* buffer, std::uint32_t maxLength) {
    Param param{};
    param.max_text_length = maxLength;
    param.input_text_buffer = buffer;
    return param;
}

ImeKeyboardView View() {
    ImeKeyboardView view;
    Require(ImeReadKeyboardView_nid_postfix(view), "the dialog shows no keyboard");
    return view;
}

void Open(const Param& param) {
    Require(sceImeDialogInit(&param, nullptr) == 0, "init");
    Require(sceImeDialogGetStatus() == StatusRunning, "not running");
}

void Close() {
    Require(sceImeDialogTerm() == 0, "term");
}

void CheckEditingEvents() {
    char16_t buffer[16] = u"x";
    const Param param = DialogParam(buffer, 8);
    Open(param);
    Edit("k", 1, 0);
    Require(View().preedit == u"k" && View().preeditCursor == 1, "an SDL text editing event is not shown as a preedit");
    Edit("ka", 2, 0);
    Require(View().preedit == u"ka" && View().preeditCursor == 2, "a second edit does not replace the first");
    Edit("\xe3\x81\x8b", 1, 1, WindowId + 1);
    Require(View().preedit == u"ka", "an edit for another window was shown");
    Type("\xe3\x81\x8b");
    Edit("", 0, 0);
    Require(View().preedit.empty() && View().text == u"x\u304B" && std::u16string(buffer) == u"x", "the commit is not the only text and the preedit is not gone");
    Edit("", 0, 0);
    Require(View().text == u"x\u304B", "an empty edit changed the text");
    Edit("ni", 2, 0);
    Edit("", 0, 0);
    Require(View().preedit.empty(), "an empty edit does not clear the composition");
    Key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, 0);
    Require(sceImeDialogGetStatus() == 2, "Escape with no composition does not cancel");
    Close();

    Open(param);
    Edit("ni", 2, 0);
    Key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, 0);
    Require(sceImeDialogGetStatus() == StatusRunning && View().preedit.empty(), "Escape from the keyboard with a composition cancels the dialog");
    Close();

    Edit("late", 0, 0);
    Open(param);
    Require(View().preedit.empty(), "an edit with no dialog was kept");
    Close();
}

void CheckPasteShortcuts() {
    char16_t buffer[64] = u"";
    const Param param = DialogParam(buffer, 32);
    g_window.SetClipboardProvider(&ReadClipboard);
    g_clipboard = "ab";
    Open(param);

    g_reads = 0;
    Key(SDL_SCANCODE_V, SDLK_v, PasteModifier);
    Require(g_reads == 1 && View().text == u"ab", "Ctrl+V does not paste");
    Key(SDL_SCANCODE_INSERT, SDLK_INSERT, KMOD_LSHIFT);
    Require(g_reads == 2 && View().text == u"abab", "Shift+Insert does not paste");
    Key(SDL_SCANCODE_V, SDLK_v, PasteModifier | KMOD_LSHIFT);
    Require(g_reads == 3 && View().text == u"ababab", "Ctrl+Shift+V does not paste");

    Key(SDL_SCANCODE_V, SDLK_v, PasteModifier, true);
    Key(SDL_SCANCODE_INSERT, SDLK_INSERT, KMOD_LSHIFT, true);
    Key(SDL_SCANCODE_V, SDLK_v, PasteModifier | KMOD_LALT);
    Key(SDL_SCANCODE_V, SDLK_v, 0);
    Key(SDL_SCANCODE_V, SDLK_v, WrongModifier);
    Key(SDL_SCANCODE_INSERT, SDLK_INSERT, 0);
    Key(SDL_SCANCODE_V, SDLK_v, PasteModifier, false, SDL_KEYUP);
    Key(SDL_SCANCODE_V, SDLK_v, PasteModifier, false, SDL_KEYDOWN, WindowId + 1);
    Key(SDL_SCANCODE_C, SDLK_c, PasteModifier);
    Key(SDL_SCANCODE_X, SDLK_x, PasteModifier);
    Key(SDL_SCANCODE_A, SDLK_a, PasteModifier);
    Require(g_reads == 3 && View().text == u"ababab", "a key that is not a paste read the clipboard or changed the text");

    g_clipboardAvailable = false;
    Key(SDL_SCANCODE_V, SDLK_v, PasteModifier);
    Require(g_reads == 4 && View().text == u"ababab", "an unavailable clipboard changed the text");
    g_clipboardAvailable = true;
    g_clipboard.clear();
    Key(SDL_SCANCODE_V, SDLK_v, PasteModifier);
    Require(g_reads == 5 && View().text == u"ababab", "an empty clipboard changed the text");
    g_clipboard = "cd";

    Edit("ni", 2, 0);
    Key(SDL_SCANCODE_V, SDLK_v, PasteModifier);
    Require(View().text == u"ababab", "Ctrl+V pasted while a composition was shown");
    Edit("", 0, 0);
    Key(SDL_SCANCODE_V, SDLK_v, PasteModifier);
    Require(View().text == u"abababcd", "Ctrl+V does not paste once the composition ends");
    Require(std::u16string(buffer).empty(), "a paste reached the buffer before accept");
    Close();
}

void CheckEditingRange() {
    char16_t buffer[16] = u"x";
    const Param param = DialogParam(buffer, 8);
    Open(param);
    const std::string text = "a\xf0\x9f\x98\x80\xe4\xbb\x8a\xf0\x9f\x8c\x8dxy";
#ifdef __APPLE__
    constexpr int afterEmoji = 3;
    constexpr int selection = 3;
#else
    constexpr int afterEmoji = 2;
    constexpr int selection = 2;
#endif
    const std::string mixed = std::string(30, 'a') + "\t\xf0\x9f\x98\x80" "a\nbc";
    EditExtended(mixed.c_str(), 30 + afterEmoji, 3);
    const auto range = View();
    Require(range.preedit == std::u16string(30, u'a') + u"\U0001f600abc" && range.preeditCursor == 32 && range.preeditSelection == 2, "extended preedit range shifted when filtering controls");
#ifdef __APPLE__
    Edit("a\t\xf0\x9f\x98\x80\nbc", 2, 3);
    const auto filtered = View();
    Require(filtered.preedit == u"a\U0001f600bc" && filtered.preeditCursor == 1 && filtered.preeditSelection == 2, "filtered controls shifted the Cocoa preedit selection");
#endif
    Edit(text.c_str(), afterEmoji, 0);
    Require(View().preeditCursor == 3 && View().preeditSelection == 0, "a preedit caret after a supplementary character skipped the next character");
    EditExtended((std::string(30, 'a') + text).c_str(), 30 + afterEmoji, selection);
    const auto view = View();
    Require(view.preeditCursor == 33 && view.preeditSelection == 3 && view.preedit.substr(33, 3) == u"\u4eca\U0001f30d", "the preedit selection did not include exactly the two selected characters");
    Require(view.text == u"x" && std::u16string(buffer) == u"x", "moving the preedit selection committed text");
    Close();
}

void CheckExtendedEditingEvents() {
    char16_t buffer[16] = u"x";
    const Param param = DialogParam(buffer, 8);
    const std::string text = std::string(30, 'a') + "\xe3\x81\x8b\xf0\x9f\x98\x80\xe4\xbb\x8a";
    const std::u16string expected = std::u16string(30, u'a') + u"\u304b\U0001f600\u4eca";
    Open(param);
    EditExtended(text.c_str(), 31, 1);
    const auto view = View();
    Require(view.preedit == expected && view.preeditCursor == 31 && view.preeditSelection == 2, "extended preedit was truncated or split inside UTF-8");
    Require(view.text == u"x" && std::u16string(buffer) == u"x", "extended preedit committed text");
    EditExtended("other window", 0, 0, WindowId + 1);
    Require(View().preedit == expected, "extended preedit for another window was shown");
    Edit("legacy", 2, 1);
    Require(View().preedit == u"legacy", "legacy edit does not replace extended preedit");
    EditExtended("", 0, 0);
    Require(View().preedit.empty(), "empty extended edit did not clear preedit");
    EditExtended(text.c_str(), -1, -1);
    Require(View().preedit == expected && View().preeditCursor == 0 && View().preeditSelection == 0, "unknown extended offsets changed the preedit text");
    Type("\xe3\x81\x8b");
    Require(View().preedit.empty() && View().text == u"x\u304b", "committed text did not end extended composition");
    Close();
    EditExtended(text.c_str(), 31, 1);
    Open(param);
    Require(View().preedit.empty(), "extended preedit survived a closed dialog");
    Close();
}

void ThrowPreedit(const char16_t*, std::size_t, std::int32_t, std::int32_t) {
    throw std::runtime_error("preedit sink failure");
}

void CheckExtendedEditingFailure() {
    SDL_Event event{};
    event.type = SDL_TEXTEDITING_EXT;
    event.editExt.windowID = WindowId;
    g_window.HandleEvent(event, WindowId);
    const int allocations = SDL_GetNumAllocations();
    event.editExt.text = SDL_strdup("preedit");
    Require(event.editExt.text != nullptr, "allocate throwing preedit");
    ImeSetHostPreeditSink_nid_no_patch(&ThrowPreedit);
    bool threw = false;
    try {
        g_window.HandleEvent(event, WindowId);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    ImeSetHostPreeditSink_nid_no_patch(nullptr);
    Require(threw && SDL_GetNumAllocations() == allocations + 1, "the extended preedit handler released text its caller owns when its sink threw");
    SDL_free(event.editExt.text);
}

void CheckNothingCaptured() {
    g_window.SetClipboardProvider(&ReadClipboard);
    g_clipboard = "secret";
    g_reads = 0;
    Require(!ImeCapturesKeyboard_nid_postfix(), "something is capturing");
    Key(SDL_SCANCODE_V, SDLK_v, PasteModifier);
    Key(SDL_SCANCODE_INSERT, SDLK_INSERT, KMOD_LSHIFT);
    Require(g_reads == 0, "the clipboard was read while no dialog captures the keyboard");

    char16_t buffer[16] = u"";
    const Param param = DialogParam(buffer, 16);
    Open(param);
    Require(sceImeDialogAbort() == 0, "abort");
    Key(SDL_SCANCODE_V, SDLK_v, PasteModifier);
    Require(g_reads == 0, "the clipboard was read after the dialog finished");
    Close();

    ImeTextInput bare;
    Open(param);
    SDL_Event event{};
    event.type = SDL_KEYDOWN;
    event.key.windowID = WindowId;
    event.key.keysym.scancode = SDL_SCANCODE_V;
    event.key.keysym.sym = SDLK_v;
    event.key.keysym.mod = static_cast<Uint16>(PasteModifier);
    bare.HandleEvent(event, WindowId);
    Require(View().text.empty() && g_reads == 0, "a window with no clipboard provider pasted");
    Close();
}

void CheckHugeClipboard() {
    char16_t buffer[2049] = u"";
    const Param param = DialogParam(buffer, 2048);
    g_window.SetClipboardProvider(&ReadClipboard);
    g_clipboard.assign(4u * 1024u * 1024u, 'x');
    Open(param);
    Key(SDL_SCANCODE_V, SDLK_v, PasteModifier);
    Require(View().text.size() == 2048, "a huge clipboard is not cut at the dialog limit");
    Close();
}

void CheckSession() {
    struct Buffers {
        char16_t text[2049] = {};
        alignas(16) unsigned char work[0x5000] = {};
    } buffers;
    Param param;
    sceImeParamInit(&param);
    param.user_id = 1;
    param.max_text_length = 16;
    param.input_text_buffer = buffers.text;
    param.option = 0x00000001;
    param.work = buffers.work;
    param.handler = Ignore;
    g_window.SetClipboardProvider(&ReadClipboard);
    g_clipboard = "a\r\nb";
    Require(sceImeOpen_nid_postfix(&param, nullptr) == 0, "open");
    Key(SDL_SCANCODE_V, SDLK_v, PasteModifier);
    EditExtended((std::string(30, 'a') + "\xe3\x81\x8b\xf0\x9f\x98\x80").c_str(), 31, 1);
    Key(SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE, 0);
    Key(SDL_SCANCODE_V, SDLK_v, PasteModifier);
    Type("c");
    Require(sceImeUpdate(param.handler) == 0, "update");
    Require(std::u16string(buffers.text) == u"a\nbc", "queued extended preedit did not own its text or suppress editing and paste");
    Require(sceImeClose_nid_postfix() == 0, "close");
}

constexpr int StatusFinished = 2;
constexpr std::uint32_t EndStatusOk = 0;
constexpr std::uint32_t EndStatusUserCanceled = 1;
constexpr std::uint32_t EventOpen = 0;
constexpr std::uint32_t EventUpdateText = 1;
constexpr std::uint32_t EventPressEnter = 5;
constexpr std::uint32_t PadL2 = 0x0100;
constexpr std::uint32_t PadR2 = 0x0200;
constexpr std::uint32_t PadRight = 0x0020;
constexpr std::uint32_t PadCircle = 0x2000;
constexpr std::uint32_t PadCross = 0x4000;

struct SessionBuffers {
    char16_t text[2049] = {};
    alignas(16) unsigned char work[0x5000] = {};
};

std::vector<std::uint32_t> g_sessionEventIds;

void APS5_VABI RecordEventId(void*, const ImeEvent* event) {
    if (event != nullptr) g_sessionEventIds.push_back(event->id);
}

Param SessionParam(SessionBuffers& buffers, std::uint32_t maxLength, std::uint32_t option = 0) {
    Param param{};
    sceImeParamInit(&param);
    param.user_id = 1;
    param.max_text_length = maxLength;
    param.input_text_buffer = buffers.text;
    param.option = option;
    param.work = buffers.work;
    param.handler = RecordEventId;
    return param;
}

std::vector<std::uint32_t> DrainSessionEvents() {
    g_sessionEventIds.clear();
    Require(sceImeUpdate(RecordEventId) == 0, "drain session update");
    return std::exchange(g_sessionEventIds, {});
}

void PublishPad(std::uint32_t buttons) {
    ImePublishPad_nid_postfix({buttons, 128, 128, 0});
}

void TapPad(std::uint32_t button) {
    PublishPad(button);
    PublishPad(0);
}

std::u16string SelectedKeyLabel() {
    const ImeKeyboardView view = View();
    for (const auto& key : view.keys) {
        if (key.selected) return key.label;
    }
    Require(false, "no selected key in keyboard view");
    return {};
}

ImeKeySymbol ShiftKeySymbol() {
    const ImeKeyboardView view = View();
    for (const auto& key : view.keys) {
        if (key.symbol == ImeKeySymbol::ShiftOutline || key.symbol == ImeKeySymbol::ShiftFilled || key.symbol == ImeKeySymbol::CapsLock) {
            return key.symbol;
        }
    }
    Require(false, "no shift key in keyboard view");
    return ImeKeySymbol::None;
}

void CheckDialogOverOpenSession() {
    SessionBuffers sessionBuffers;
    std::memcpy(sessionBuffers.text, u"world", sizeof(u"world"));
    const Param sessionParam = SessionParam(sessionBuffers, 16, 0x00000001);
    Require(sceImeOpen_nid_postfix(&sessionParam, nullptr) == 0, "open session before dialog");
    const auto openEvents = DrainSessionEvents();
    Require(openEvents.size() == 1 && openEvents[0] == EventOpen, "session open event");
    Require(ImeCapturesKeyboard_nid_postfix() && !ImeCapturesHostText_nid_postfix() && ImeCapturesPad_nid_postfix(), "session initial capture flags");

    PublishPad(0);
    TapPad(PadRight);
    TapPad(PadL2);
    TapPad(PadL2);
    Require(SelectedKeyLabel() == u"H" && ShiftKeySymbol() == ImeKeySymbol::CapsLock, "session keyboard keeps CapsLock on H");
    Edit("ko", 2, 0);
    Require(DrainSessionEvents().empty() && View().preedit == u"ko", "session holds active preedit before dialog takeover");

    char16_t dialogBuffer[32] = u"Sign";
    const Param dialogParam = DialogParam(dialogBuffer, 16);
    g_window.SetClipboardProvider(&ReadClipboard);
    g_clipboard = "12\n3";
    g_clipboardAvailable = true;
    Open(dialogParam);
    Require(ImeCapturesKeyboard_nid_postfix() && ImeCapturesHostText_nid_postfix() && ImeCapturesPad_nid_postfix(), "dialog capture flags over open session");
    Require(View().text == u"Sign" && View().preedit.empty(), "dialog view replaces session view while running");

    Type("!");
    Key(SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE, 0);
    Type("?");
    Edit("ka", 2, 0);
    Require(View().preedit == u"ka", "host preedit routes to running dialog over open session");
    Key(SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE, 0);
    EditExtended("ni", 2, 0);
    Require(View().preedit == u"ni", "extended host preedit routes to running dialog over open session");
    Edit("", 0, 0);
    Key(SDL_SCANCODE_V, SDLK_v, PasteModifier);
    PublishPad(0);
    TapPad(PadCross);
    Require(View().text == u"Sign?123g", "host typing, paste and pad route to running dialog");
    Require(DrainSessionEvents().empty() && std::u16string(sessionBuffers.text) == u"world", "open session stays untouched while dialog runs");

    Key(SDL_SCANCODE_RETURN, SDLK_RETURN, 0);
    Require(sceImeDialogGetStatus() == StatusFinished, "host Enter finishes dialog over open session");
    Result dialogResult{};
    Require(sceImeDialogGetResult(&dialogResult) == 0 && dialogResult.endstatus == EndStatusOk, "dialog result after host Enter");
    Require(std::u16string(dialogBuffer) == u"Sign?123g", "dialog commits accepted text");
    Require(DrainSessionEvents().empty() && std::u16string(sessionBuffers.text) == u"world", "dialog Enter did not leak into open session");

    Require(!ImeCapturesHostText_nid_postfix() && ImeCapturesKeyboard_nid_postfix() && ImeCapturesPad_nid_postfix(), "finishing dialog restores session capture flags");
    Require(View().text == u"world" && View().preedit.empty() && SelectedKeyLabel() == u"H" && ShiftKeySymbol() == ImeKeySymbol::CapsLock, "finishing dialog restores session keyboard view without stale preedit");

    Close();
    Require(ImeCapturesKeyboard_nid_postfix() && ImeCapturesPad_nid_postfix() && View().text == u"world", "terminating finished dialog preserves open session panel");

    PublishPad(0);
    TapPad(PadCross);
    Type("!");
    const auto resumedEvents = DrainSessionEvents();
    Require(resumedEvents.size() == 2 && resumedEvents[0] == EventUpdateText && resumedEvents[1] == EventUpdateText, "session resumes receiving pad and host edits after dialog");
    Require(std::u16string(sessionBuffers.text) == u"worldH!", "resumed session committed preserved CapsLock key and host text");

    Edit("queued", 6, 0);
    Open(dialogParam);
    Key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, 0);
    Close();
    Type("?");
    const auto postQueuedEvents = DrainSessionEvents();
    Require(postQueuedEvents.size() == 1 && postQueuedEvents[0] == EventUpdateText && View().preedit.empty(), "undrained preedit cleared on dialog takeover");
    Require(std::u16string(sessionBuffers.text) == u"worldH!?", "typing after undrained preedit takeover commits cleanly");
    Require(sceImeClose_nid_postfix() == 0, "close session after dialog handoff");
    Require(!ImeCapturesKeyboard_nid_postfix() && !ImeCapturesPad_nid_postfix(), "closing session releases all capture");
}

void CheckHeldPadButtonAcrossDialogClose() {
    SessionBuffers sessionBuffers;
    const Param sessionParam = SessionParam(sessionBuffers, 16);
    Require(sceImeOpen_nid_postfix(&sessionParam, nullptr) == 0, "open session for held pad handoff");
    DrainSessionEvents();
    PublishPad(0);

    char16_t dialogBuffer[16] = u"ok";
    const Param dialogParam = DialogParam(dialogBuffer, 8);
    Open(dialogParam);
    PublishPad(0);
    PublishPad(PadR2);
    Require(sceImeDialogGetStatus() == StatusFinished, "R2 press finishes dialog");
    Require(ImeCapturesPad_nid_postfix() && View().text.empty(), "panel hands back to session on pad finish");

    PublishPad(PadR2);
    Require(DrainSessionEvents().empty(), "held R2 from dialog finish does not fire Enter in session");
    PublishPad(0);
    TapPad(PadR2);
    const auto enterEvents = DrainSessionEvents();
    Require(enterEvents.size() == 1 && enterEvents[0] == EventPressEnter, "fresh R2 after release fires Enter in session");
    Close();

    Open(dialogParam);
    Require(sceImeDialogAbort() == 0, "abort running dialog over session");
    Require(ImeCapturesPad_nid_postfix() && View().text.empty(), "abort restores session panel");
    Close();

    Open(dialogParam);
    Require(sceImeDialogTerm() == 0, "term running dialog over session");
    Require(ImeCapturesPad_nid_postfix() && View().text.empty(), "term on running dialog restores session panel");

    Open(dialogParam);
    Require(sceImeDialogForceClose() == 0, "force-close running dialog over session");
    Require(ImeCapturesPad_nid_postfix() && View().text.empty(), "force-close on running dialog restores session panel");

    Require(sceImeClose_nid_postfix() == 0, "close session after held pad checks");
}

void CheckSessionOpenedDuringDialog() {
    char16_t dialogBuffer[16] = u"keep";
    const Param dialogParam = DialogParam(dialogBuffer, 8);
    Open(dialogParam);

    SessionBuffers sessionBuffers;
    std::memcpy(sessionBuffers.text, u"bg", sizeof(u"bg"));
    const Param sessionParam = SessionParam(sessionBuffers, 16);
    Require(sceImeOpen_nid_postfix(&sessionParam, nullptr) == 0, "open session while dialog runs");
    DrainSessionEvents();
    Require(View().text == u"keep", "dialog keeps panel when session opens behind it");

    Type("Z");
    Key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, 0);
    Require(sceImeDialogGetStatus() == StatusFinished, "Escape cancels foreground dialog");
    Result result{};
    Require(sceImeDialogGetResult(&result) == 0 && result.endstatus == EndStatusUserCanceled, "cancelled dialog result");
    Require(std::u16string(dialogBuffer) == u"keep", "cancelled dialog kept buffer");
    Require(DrainSessionEvents().empty() && std::u16string(sessionBuffers.text) == u"bg", "background session unaffected by cancelled dialog");
    Require(ImeCapturesPad_nid_postfix() && View().text == u"bg", "session claims panel once dialog finishes");
    Close();
    Require(ImeCapturesPad_nid_postfix() && View().text == u"bg", "term after late-opened session keeps session panel");
    Require(sceImeClose_nid_postfix() == 0, "close late-opened session");

    Open(dialogParam);
    Key(SDL_SCANCODE_RETURN, SDLK_RETURN, 0);
    Require(sceImeDialogGetStatus() == StatusFinished, "finish dialog before opening session");
    Require(sceImeOpen_nid_postfix(&sessionParam, nullptr) == 0, "open session while dialog is StatusFinished");
    DrainSessionEvents();
    Require(ImeCapturesPad_nid_postfix() && View().text == u"bg", "session claims panel while dialog is StatusFinished");
    Require(sceImeDialogForceClose() == 0, "force-close finished dialog");
    Require(ImeCapturesPad_nid_postfix() && View().text == u"bg", "force-close on finished dialog preserves session panel");
    Require(sceImeClose_nid_postfix() == 0, "close session opened during finished dialog");
}

void CheckDisabledControllerSessionAfterDialog() {
    SessionBuffers sessionBuffers;
    const Param sessionParam = SessionParam(sessionBuffers, 16);
    ExtendedParam noPad{};
    noPad.disable_device = 1;
    ImeKeyboardView view;
    Require(sceImeOpen_nid_postfix(&sessionParam, &noPad) == 0, "open controller-disabled session");
    DrainSessionEvents();
    Require(!ImeCapturesPad_nid_postfix() && !ImeReadKeyboardView_nid_postfix(view), "controller-disabled session claims no panel");

    char16_t dialogBuffer[16] = u"";
    const Param dialogParam = DialogParam(dialogBuffer, 8);
    Open(dialogParam);
    Require(ImeCapturesPad_nid_postfix() && ImeReadKeyboardView_nid_postfix(view), "dialog claims panel over controller-disabled session");
    Key(SDL_SCANCODE_RETURN, SDLK_RETURN, 0);
    Require(sceImeDialogGetStatus() == StatusFinished, "finish dialog over controller-disabled session");
    Require(!ImeCapturesPad_nid_postfix() && !ImeReadKeyboardView_nid_postfix(view), "controller-disabled session stays without panel after dialog");
    Close();
    Type("ok");
    const auto events = DrainSessionEvents();
    Require(events.size() == 1 && events[0] == EventUpdateText && std::u16string(sessionBuffers.text) == u"ok", "controller-disabled session still receives host text after dialog");
    Require(sceImeClose_nid_postfix() == 0, "close controller-disabled session");
}

void CheckConcurrentDialogSessionHandoff() {
    constexpr int minDialogRounds = 200;
    constexpr int minSessionRounds = 50;
    std::atomic<bool> dialogDone{false};
    std::atomic<int> dialogRounds{0};
    std::atomic<int> sessionRounds{0};
    std::thread dialogWorker([&]() {
        char16_t dialogBuffer[16] = u"d";
        const Param dialogParam = DialogParam(dialogBuffer, 8);
        while (dialogRounds.load(std::memory_order_relaxed) < minDialogRounds ||
               sessionRounds.load(std::memory_order_acquire) < minSessionRounds) {
            if (sceImeDialogInit(&dialogParam, nullptr) == 0) {
                const int round = dialogRounds.fetch_add(1, std::memory_order_acq_rel);
                if ((round & 1) == 0) {
                    sceImeDialogAbort();
                    sceImeDialogTerm();
                } else {
                    sceImeDialogForceClose();
                }
            }
        }
        dialogDone.store(true, std::memory_order_release);
    });

    std::thread sessionWorker([&]() {
        SessionBuffers sessionBuffers;
        const Param sessionParam = SessionParam(sessionBuffers, 16);
        while (sessionRounds.load(std::memory_order_relaxed) < minSessionRounds ||
               !dialogDone.load(std::memory_order_acquire)) {
            if (sceImeOpen_nid_postfix(&sessionParam, nullptr) == 0) {
                ImeHostInput hostInput{};
                hostInput.kind = ImeHostInputKind::Text;
                hostInput.text[0] = 'a';
                ImePublishInput_nid_postfix(hostInput);
                ImePublishPreedit_nid_postfix("k", 1, 1, 0);
                ImePublishPreedit_nid_postfix("", 0, 0, 0);
                ImePublishPaste_nid_postfix("b", 1);
                ImePublishPad_nid_postfix({PadCross, 128, 128, 0});
                ImePublishPad_nid_postfix({0, 128, 128, 0});
                ImeKeyboardView view;
                ImeReadKeyboardView_nid_postfix(view);
                sceImeUpdate(RecordEventId);
                sceImeClose_nid_postfix();
                sessionRounds.fetch_add(1, std::memory_order_acq_rel);
            }
        }
    });

    dialogWorker.join();
    sessionWorker.join();
    Require(dialogRounds.load(std::memory_order_acquire) >= minDialogRounds &&
            sessionRounds.load(std::memory_order_acquire) >= minSessionRounds,
            "concurrent dialog and session rounds both ran");
    if (sceImeDialogGetStatus() != 0) sceImeDialogForceClose();
    sceImeClose_nid_postfix();
    g_sessionEventIds.clear();
    ImeKeyboardView view;
    Require(!ImeCapturesKeyboard_nid_postfix() && !ImeCapturesPad_nid_postfix() && !ImeReadKeyboardView_nid_postfix(view), "clean idle state after concurrent handoff");
}

}

int main() {
    CheckEditingEvents();
    CheckEditingRange();
    CheckExtendedEditingEvents();
    CheckExtendedEditingFailure();
    CheckPasteShortcuts();
    CheckNothingCaptured();
    CheckHugeClipboard();
    CheckSession();
    CheckDialogOverOpenSession();
    CheckHeldPadButtonAcrossDialogClose();
    CheckSessionOpenedDuringDialog();
    CheckDisabledControllerSessionAfterDialog();
    CheckConcurrentDialogSessionHandoff();
}
