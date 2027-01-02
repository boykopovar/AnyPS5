#include "prx/libSceImeDialog/include/Api.hpp"
#include "prx/libSceImeDialog/include/PadKeyboard.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstddef>
#include <stdexcept>
#include <mutex>
#include <string>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceIme/include/ImeComposition.hpp"
#include "prx/libSceIme/include/ImeInput.hpp"
#include "prx/libSceIme/include/ImeKeyboardView.hpp"

namespace {

bool CopyInPreservingErrno(void* destination, const void* source, std::size_t size) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, size);
    errno = savedErrno;
    return copied;
}

bool CopyOutPreservingErrno(void* destination, const void* source, std::size_t size) {
    const int savedErrno = errno;
    bool copied = false;
    {
        const GuestArena::HostWrite guard(destination, size);
        copied = guard.Open() &&
            GuestWritable_nid_no_patch(destination, size) &&
            GuestCopyOut_nid_no_patch(destination, source, size);
    }
    errno = savedErrno;
    return copied;
}

constexpr int StatusNone = 0;
constexpr int StatusRunning = 1;
constexpr int StatusFinished = 2;
constexpr std::uint32_t EndStatusOk = 0;
constexpr std::uint32_t EndStatusUserCanceled = 1;
constexpr std::uint32_t EndStatusAborted = 2;
constexpr std::uint32_t MaxTextLength = 2048;
constexpr int ErrorBusy = static_cast<int>(0x80bc0001u);
constexpr int ErrorSuspending = static_cast<int>(0x80bc0009u);
constexpr int ErrorNotOpened = static_cast<int>(0x80bc0002u);
constexpr int ErrorNotInUse = static_cast<int>(0x80bc0107u);
constexpr int ErrorInvalidMaxTextLength = static_cast<int>(0x80bc0016u);
constexpr int ErrorInvalidInputTextBuffer = static_cast<int>(0x80bc0017u);
constexpr int ErrorInvalidAddress = static_cast<int>(0x80bc0031u);
constexpr int ErrorInternal = static_cast<int>(0x80bc00ffu);
constexpr std::size_t SubInfoWordOffset = 0x10;
constexpr std::uint32_t OptionMultiline = 0x00000001;
constexpr std::uint32_t ExtendedSetPriority = 0x00000002;
constexpr std::uint32_t ExtendedPriorityShift = 0x00000004;
constexpr std::uint32_t PrioritySymbol = 2;
constexpr std::uint32_t PriorityAccent = 3;
constexpr std::uint32_t DisableController = 0x00000001;

struct Dialog {
    int status = StatusNone;
    std::uint32_t endStatus = EndStatusOk;
    char16_t* buffer = nullptr;
    std::uint32_t maxLength = 0;
    std::u16string text;
    std::size_t caret = 0;
    ImeDialog::PadKeyboardState keyboard;
    ImeComposition composition;
};

std::mutex g_mutex;
Dialog g_dialog;

bool IsHighSurrogate(char16_t unit) { return unit >= 0xd800 && unit <= 0xdbff; }
bool IsLowSurrogate(char16_t unit) { return unit >= 0xdc00 && unit <= 0xdfff; }

bool IsEditPair(char16_t first, char16_t second) {
    return (IsHighSurrogate(first) && IsLowSurrogate(second)) || (first == u'\r' && second == u'\n');
}

std::size_t UnitsBefore(const Dialog& dialog) {
    if (dialog.caret == 0) return 0;
    return dialog.caret >= 2 && IsEditPair(dialog.text[dialog.caret - 2], dialog.text[dialog.caret - 1]) ? 2 : 1;
}

std::size_t UnitsAfter(const Dialog& dialog) {
    if (dialog.caret >= dialog.text.size()) return 0;
    return dialog.caret + 1 < dialog.text.size() && IsEditPair(dialog.text[dialog.caret], dialog.text[dialog.caret + 1]) ? 2 : 1;
}

void ReleaseInput() {
    ImeSetHostTextSink_nid_no_patch(nullptr);
    ImeSetHostPreeditSink_nid_no_patch(nullptr);
    ImeSetHostPadSink_nid_no_patch(nullptr);
    ImeSetKeyboardViewProvider_nid_no_patch(nullptr);
}

void Finish(std::uint32_t endStatus) {
    g_dialog.endStatus = endStatus;
    g_dialog.status = StatusFinished;
    g_dialog.composition.Clear();
    ReleaseInput();
}

void Insert(Dialog& dialog, const char16_t* units, std::size_t length) {
    std::u16string accepted;
    for (std::size_t i = 0; i < length; ++i) {
        if (units[i] != u'\n' && units[i] != u'\r') accepted.push_back(units[i]);
    }
    std::size_t count = std::min<std::size_t>(accepted.size(), dialog.maxLength - dialog.text.size());
    if (count > 0 && count < accepted.size() && IsHighSurrogate(accepted[count - 1])) --count;
    dialog.text.insert(dialog.caret, accepted, 0, count);
    dialog.caret += count;
}

void Apply(Dialog& dialog, ImeHostInputKind kind, const char16_t* units, std::size_t length) {
    if (ImeRouteWhileComposing(dialog.composition, kind) == ImeCompositionRoute::Swallow) return;
    switch (kind) {
        case ImeHostInputKind::Text:
            Insert(dialog, units, length);
            return;
        case ImeHostInputKind::Backspace:
        case ImeHostInputKind::Delete: {
            const bool backward = kind == ImeHostInputKind::Backspace;
            const std::size_t count = backward ? UnitsBefore(dialog) : UnitsAfter(dialog);
            if (backward) dialog.caret -= count;
            dialog.text.erase(dialog.caret, count);
            if (dialog.caret > 0 && dialog.caret < dialog.text.size() &&
                IsEditPair(dialog.text[dialog.caret - 1], dialog.text[dialog.caret])) {
                --dialog.caret;
            }
            return;
        }
        case ImeHostInputKind::Left:
            dialog.caret -= UnitsBefore(dialog);
            return;
        case ImeHostInputKind::Right:
            dialog.caret += UnitsAfter(dialog);
            return;
        case ImeHostInputKind::Home:
            dialog.caret = 0;
            return;
        case ImeHostInputKind::End:
            dialog.caret = dialog.text.size();
            return;
        case ImeHostInputKind::Enter: {
            std::u16string output = dialog.text;
            output.push_back(u'\0');
            const bool written = CopyOutPreservingErrno(dialog.buffer, output.data(), output.size() * sizeof(char16_t));
            Finish(written ? EndStatusOk : EndStatusAborted);
            return;
        }
        case ImeHostInputKind::Escape:
            Finish(EndStatusUserCanceled);
            return;
        case ImeHostInputKind::Paste:
            Insert(dialog, units, length);
            return;
        case ImeHostInputKind::Preedit:
            return;
    }
}

void Receive(ImeHostInputKind kind, const char16_t* units, std::size_t length) {
    std::lock_guard lock(g_mutex);
    if (g_dialog.status != StatusRunning) return;
    Apply(g_dialog, kind, units, length);
}

void ReceivePreedit(const char16_t* units, std::size_t length, std::int32_t start, std::int32_t selected) {
    std::lock_guard lock(g_mutex);
    if (g_dialog.status != StatusRunning) return;
    g_dialog.composition.Set(std::u16string(units, length), start, selected);
}

void ReceivePad(const ImeHostPad& pad) {
    std::lock_guard lock(g_mutex);
    Dialog& dialog = g_dialog;
    if (dialog.status != StatusRunning) return;
    const auto result = ImeDialog::PadKeyboardStep(dialog.keyboard, {pad.buttons, pad.leftX, pad.leftY, pad.l2}, ImeDialog::PadKeyboardState::Clock::now());
    switch (result.edit) {
        case ImeDialog::PadEdit::None:
            break;
        case ImeDialog::PadEdit::Insert: {
            const auto before = dialog.text.size();
            Apply(dialog, ImeHostInputKind::Paste, result.text.data(), result.text.size());
            ImeDialog::PadKeyboardNoteInsert(dialog.keyboard, dialog.text.size() != before);
            break;
        }
        case ImeDialog::PadEdit::Backspace:
            Apply(dialog, ImeHostInputKind::Backspace, nullptr, 0);
            break;
        case ImeDialog::PadEdit::Clear:
            if (ImeRouteWhileComposing(dialog.composition, ImeHostInputKind::Backspace) == ImeCompositionRoute::Apply) {
                dialog.text.clear();
                dialog.caret = 0;
            }
            break;
        case ImeDialog::PadEdit::CaretLeft:
            Apply(dialog, ImeHostInputKind::Left, nullptr, 0);
            break;
        case ImeDialog::PadEdit::CaretRight:
            Apply(dialog, ImeHostInputKind::Right, nullptr, 0);
            break;
        case ImeDialog::PadEdit::CaretHome:
            Apply(dialog, ImeHostInputKind::Home, nullptr, 0);
            break;
        case ImeDialog::PadEdit::CaretEnd:
            Apply(dialog, ImeHostInputKind::End, nullptr, 0);
            break;
    }
    if (result.finish == ImeDialog::PadFinish::Done) Apply(dialog, ImeHostInputKind::Enter, nullptr, 0);
    else if (result.finish == ImeDialog::PadFinish::Cancel) Apply(dialog, ImeHostInputKind::Escape, nullptr, 0);
}

ImeKeySymbol Symbol(const ImeDialog::PadKeyboardState& keyboard, ImeDialog::PadKeyGlyph glyph) {
    switch (glyph) {
        case ImeDialog::PadKeyGlyph::Shift:
            return keyboard.caseState == ImeDialog::PadKeyboardCase::Upper ? ImeKeySymbol::ShiftFilled : keyboard.caseState == ImeDialog::PadKeyboardCase::CapsLock ? ImeKeySymbol::CapsLock : ImeKeySymbol::ShiftOutline;
        case ImeDialog::PadKeyGlyph::Backspace: return ImeKeySymbol::Backspace;
        case ImeDialog::PadKeyGlyph::ArrowLeft: return ImeKeySymbol::ArrowLeft;
        case ImeDialog::PadKeyGlyph::ArrowRight: return ImeKeySymbol::ArrowRight;
        case ImeDialog::PadKeyGlyph::ArrowUp: return ImeKeySymbol::ArrowUp;
        case ImeDialog::PadKeyGlyph::ArrowDown: return ImeKeySymbol::ArrowDown;
        case ImeDialog::PadKeyGlyph::None: break;
    }
    return ImeKeySymbol::None;
}

bool ProvideView(ImeKeyboardView& view) {
    std::lock_guard lock(g_mutex);
    const Dialog& dialog = g_dialog;
    if (dialog.status != StatusRunning) return false;
    view.text = dialog.text;
    view.caret = dialog.caret;
    view.preedit = dialog.composition.text;
    view.preeditCursor = dialog.composition.cursor;
    view.preeditSelection = dialog.composition.selection;
    view.rows = ImeDialog::PadKeyboardRows(dialog.keyboard);
    view.columns = ImeDialog::PadKeyboardColumns();
    view.keys.clear();
    const ImeDialog::PadKey* selected = ImeDialog::PadKeyboardSelected(dialog.keyboard);
    for (const auto& key : ImeDialog::PadKeyboardKeys(dialog.keyboard)) {
        view.keys.push_back({key.row, key.column, key.columnSpan, key.rowSpan, ImeDialog::PadKeyboardLabel(dialog.keyboard, key), Symbol(dialog.keyboard, key.glyph), key.badge != nullptr ? std::u16string(key.badge) : std::u16string(), &key == selected});
    }
    return true;
}

ImeDialog::PadKeyboardOptions KeyboardOptions(const Param& param, const ExtendedParam* extended) {
    ImeDialog::PadKeyboardOptions options;
    options.controller = extended == nullptr || (extended->disable_device & DisableController) == 0;
    options.multiline = (param.option & OptionMultiline) != 0;
    options.currency = ImeDialog::PadKeyboardCurrencyFor(param.supported_languages);
    options.enterLabel = param.enter_label;
    if (extended != nullptr && (extended->option & ExtendedSetPriority) != 0) {
        options.family = extended->priority == PrioritySymbol ? ImeDialog::PadKeyboardFamily::Symbols : extended->priority == PriorityAccent ? ImeDialog::PadKeyboardFamily::Specials : ImeDialog::PadKeyboardFamily::Latin;
        if ((extended->option & ExtendedPriorityShift) != 0 && options.family != ImeDialog::PadKeyboardFamily::Symbols) options.caseState = ImeDialog::PadKeyboardCase::CapsLock;
    }
    return options;
}

}

namespace {

int OpenDialog(const Param* param, const ExtendedParam* extended, bool withSubInfo, const void* subInfo) {
    std::lock_guard lock(g_mutex);
    if (g_dialog.status != StatusNone) return ErrorBusy;
    if (param == nullptr) return ErrorInvalidAddress;
    Param localParam{};
    if (!CopyInPreservingErrno(&localParam, param, sizeof(localParam))) return ErrorInvalidAddress;
    ExtendedParam localExtended{};
    if (extended != nullptr && !CopyInPreservingErrno(&localExtended, extended, sizeof(localExtended))) return ErrorInvalidAddress;
    if (withSubInfo) {
        std::uint32_t subInfoWord = 0;
        if (subInfo == nullptr || !CopyInPreservingErrno(&subInfoWord, static_cast<const std::uint8_t*>(subInfo) + SubInfoWordOffset, sizeof(subInfoWord))) {
            GuestFault_nid_no_patch("sceImeDialogInitInternalWithSubInfo");
        }
    }
    if (localParam.max_text_length == 0 || localParam.max_text_length > MaxTextLength) return ErrorInvalidMaxTextLength;
    if (localParam.input_text_buffer == nullptr) return ErrorInvalidInputTextBuffer;
    std::u16string initialText;
    for (std::uint32_t i = 0; i < localParam.max_text_length; ++i) {
        char16_t unit = u'\0';
        if (!CopyInPreservingErrno(&unit, localParam.input_text_buffer + i, sizeof(unit))) return ErrorInvalidInputTextBuffer;
        if (unit == u'\0') break;
        initialText.push_back(unit);
    }
    if (initialText.size() == localParam.max_text_length && IsHighSurrogate(initialText.back())) initialText.pop_back();
    g_dialog = Dialog{};
    g_dialog.buffer = localParam.input_text_buffer;
    g_dialog.maxLength = localParam.max_text_length;
    g_dialog.text = initialText;
    g_dialog.caret = initialText.size();
    g_dialog.keyboard = ImeDialog::PadKeyboardOpen(KeyboardOptions(localParam, extended != nullptr ? &localExtended : nullptr));
    g_dialog.status = StatusRunning;
    ImeSetHostPreeditSink_nid_no_patch(&ReceivePreedit);
    ImeSetHostTextSink_nid_no_patch(&Receive);
    ImeSetHostPadSink_nid_no_patch(&ReceivePad);
    ImeSetKeyboardViewProvider_nid_no_patch(&ProvideView);
    return 0;
}

}

extern "C" {

int APS5_VABI sceImeDialogAbort(void) {
    std::lock_guard lock(g_mutex);
    if (g_dialog.status == StatusNone) return ErrorNotInUse;
    if (g_dialog.status != StatusRunning) return ErrorNotOpened;
    Finish(EndStatusAborted);
    return 0;
}

int APS5_VABI sceImeDialogGetPanelPositionAndForm(PositionAndForm* form) {
    std::lock_guard lock(g_mutex);
    if (g_dialog.status == StatusNone) return ErrorNotOpened;
    if (form == nullptr) return ErrorInvalidAddress;
    PositionAndForm localForm{};
    localForm.width = 1920;
    localForm.height = 1080;
    if (!CopyOutPreservingErrno(form, &localForm, sizeof(localForm))) return ErrorInvalidAddress;
    return 0;
}

int APS5_VABI sceImeDialogGetPanelSize(const Param* param, uint32_t* width, uint32_t* height) {
    (void)param;
    constexpr uint32_t defaultWidth = 1920;
    constexpr uint32_t defaultHeight = 1080;
    if (width == nullptr || height == nullptr) return ErrorInvalidAddress;
    uint32_t savedWidth{};
    uint32_t heightProbe{};
    const int savedErrno = errno;
    const bool readWidth = GuestCopyIn_nid_no_patch(&savedWidth, width, sizeof(savedWidth));
    const bool readHeight = readWidth && GuestCopyIn_nid_no_patch(&heightProbe, height, sizeof(heightProbe));
    (void)heightProbe;
    if (!readHeight) {
        errno = savedErrno;
        return ErrorInvalidAddress;
    }
    const GuestArena::HostWrite widthGuard(width, sizeof(defaultWidth));
    const GuestArena::HostWrite heightGuard(height, sizeof(defaultHeight));
    if (!widthGuard.Open() || !heightGuard.Open() ||
        !GuestWritable_nid_no_patch(width, sizeof(defaultWidth)) ||
        !GuestWritable_nid_no_patch(height, sizeof(defaultHeight))) {
        errno = savedErrno;
        return ErrorInvalidAddress;
    }
    const bool wroteWidth = GuestCopyOut_nid_no_patch(width, &defaultWidth, sizeof(defaultWidth));
    if (!wroteWidth) {
        errno = savedErrno;
        return ErrorInvalidAddress;
    }
    if (!GuestCopyOut_nid_no_patch(height, &defaultHeight, sizeof(defaultHeight))) {
        GuestCopyOut_nid_no_patch(width, &savedWidth, sizeof(savedWidth));
        errno = savedErrno;
        return ErrorInvalidAddress;
    }
    errno = savedErrno;
    return 0;
}

int APS5_VABI sceImeDialogGetPanelSizeExtended(const Param* param, const ExtendedParam* extended, uint32_t* width, uint32_t* height) {
    (void)extended;
    return sceImeDialogGetPanelSize(param, width, height);
}

int APS5_VABI sceImeDialogGetResult(Result* result) {
    Result res{};
    {
        std::lock_guard lock(g_mutex);
        if (result != nullptr && g_dialog.status == StatusNone) return ErrorNotInUse;
        if (result == nullptr || g_dialog.status != StatusFinished) return ErrorNotOpened;
        res.endstatus = g_dialog.endStatus;
    }
    if (!CopyOutPreservingErrno(result, &res, sizeof(res))) return ErrorNotOpened;
    return 0;
}

int APS5_VABI sceImeDialogGetStatus(void) {
    std::lock_guard lock(g_mutex);
    return g_dialog.status;
}

int APS5_VABI sceImeDialogInit(const Param* param, const ExtendedParam* extended) {
    return OpenDialog(param, extended, false, nullptr);
}

int APS5_VABI sceImeDialogTerm(void) {
    std::lock_guard lock(g_mutex);
    if (g_dialog.status == StatusNone) return ErrorNotInUse;
    if (g_dialog.status == StatusRunning) ReleaseInput();
    g_dialog = Dialog{};
    return 0;
}

int APS5_VABI sceImeDialogForTestFunction() {
    return ErrorInternal;
}

int APS5_VABI sceImeDialogForceClose(void) {
    std::lock_guard lock(g_mutex);
    if (g_dialog.status == StatusNone) return ErrorNotInUse;
    if (g_dialog.status == StatusRunning) ReleaseInput();
    g_dialog = Dialog{};
    return 0;
}

int APS5_VABI sceImeDialogGetCurrentStarState(int64_t state) {
    std::lock_guard lock(g_mutex);
    if (g_dialog.status == StatusNone) return ErrorNotInUse;
    if (state == 0) return ErrorInvalidAddress;
    const std::uint32_t value = 0;
    if (!CopyOutPreservingErrno(reinterpret_cast<void*>(static_cast<std::uintptr_t>(state)), &value, sizeof(value))) return ErrorInvalidAddress;
    return 0;
}

int APS5_VABI sceImeDialogInitInternal(const Param* param, const ExtendedParam* extended) {
    return sceImeDialogInit(param, extended);
}

int APS5_VABI sceImeDialogSetPanelPosition(int32_t, int32_t) {
    std::lock_guard lock(g_mutex);
    return g_dialog.status == StatusNone ? ErrorNotInUse : ErrorSuspending;
}

int APS5_VABI sceImeDialogInitInternalWithSubInfo(const Param* param, const ExtendedParam* extended, const void* subInfo) {
    return OpenDialog(param, extended, true, subInfo);
}

}
