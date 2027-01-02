#include "prx/libc/include/general/ExportMacros.hpp"
#include "prx/libSceIme/include/InventoryExports.hpp"
#include "prx/libSceIme/include/Api.hpp"
#include "prx/libSceIme/include/ImeClipboard.hpp"
#include <atomic>
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <limits>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceIme/include/ImeComposition.hpp"
#include "prx/libSceIme/include/ImeFilterText.hpp"
#include "prx/libSceIme/include/ImeHostText.hpp"
#include "prx/libSceIme/include/ImeInput.hpp"
#include "prx/libSceIme/include/ImeKeyboardView.hpp"
#include "prx/libSceIme/include/ModalDialog.hpp"
#include "prx/libSceImeDialog/include/PadKeyboard.hpp"

static_assert(sizeof(ImeEditText) == 64);
static_assert(offsetof(ImeEvent, param) == 8);
static_assert(sizeof(ImeVshCaretGeometry) == 16);
static_assert(sizeof(ImeVshTextGeometry) == 16);

namespace {

constexpr int ErrorBusy = static_cast<int>(0x80bc0001u);
constexpr int ErrorNotOpened = static_cast<int>(0x80bc0002u);
constexpr int ErrorConnectionFailed = static_cast<int>(0x80bc0004u);
constexpr int ErrorInvalidText = static_cast<int>(0x80bc0006u);
constexpr int ErrorInvalidUserId = static_cast<int>(0x80bc0010u);
constexpr int ErrorInvalidType = static_cast<int>(0x80bc0011u);
constexpr int ErrorInvalidEnterLabel = static_cast<int>(0x80bc0013u);
constexpr int ErrorInvalidInputMethod = static_cast<int>(0x80bc0014u);
constexpr int ErrorInvalidOption = static_cast<int>(0x80bc0015u);
constexpr int ErrorInvalidMaxTextLength = static_cast<int>(0x80bc0016u);
constexpr int ErrorInvalidInputTextBuffer = static_cast<int>(0x80bc0017u);
constexpr int ErrorInvalidPosX = static_cast<int>(0x80bc0018u);
constexpr int ErrorInvalidPosY = static_cast<int>(0x80bc0019u);
constexpr int ErrorInvalidHorizontalAlignment = static_cast<int>(0x80bc001au);
constexpr int ErrorInvalidVerticalAlignment = static_cast<int>(0x80bc001bu);
constexpr int ErrorInvalidExtended = static_cast<int>(0x80bc001cu);
constexpr int ErrorInvalidWork = static_cast<int>(0x80bc0020u);
constexpr int ErrorInvalidHandler = static_cast<int>(0x80bc0022u);
constexpr int ErrorNoResourceId = static_cast<int>(0x80bc0023u);
constexpr int ErrorInvalidMode = static_cast<int>(0x80bc0024u);
constexpr int ErrorInvalidParam = static_cast<int>(0x80bc0030u);
constexpr int ErrorInvalidAddress = static_cast<int>(0x80bc0031u);
constexpr int ErrorInvalidReserved = static_cast<int>(0x80bc0032u);
constexpr int ErrorInternal = static_cast<int>(0x80bc00ffu);
constexpr uint32_t ValidKeyboardModes = 0x0000007f;
constexpr uint32_t TypeNumber = 4;
constexpr uint32_t ValidOptions = 0x00007bff;
constexpr uint32_t OptionMultiline = 0x00000001;
constexpr uint32_t OptionUseOver2K = 0x00004000;
constexpr uint32_t EnterLabelLast = 3;
constexpr uint32_t ExtendedSetPriority = 0x00000002;
constexpr uint32_t ExtendedPriorityShift = 0x00000004;
constexpr uint32_t PrioritySymbol = 2;
constexpr uint32_t PriorityAccent = 3;
constexpr uint32_t DisableController = 0x00000001;
constexpr uint32_t AlignmentLast = 2;
constexpr uint32_t PanelPriorityLast = 3;
constexpr uint32_t MaxTextLength = 2048;
constexpr int32_t UserIdInvalid = -1;

constexpr uint32_t EventOpen = 0;
constexpr uint32_t EventUpdateText = 1;
constexpr uint32_t EventUpdateCaret = 2;
constexpr uint32_t EventPressClose = 4;
constexpr uint32_t EventPressEnter = 5;
#ifdef __APPLE__
constexpr bool kAppleBuild = true;
#else
constexpr bool kAppleBuild = false;
#endif
constexpr uint32_t CaretMoveLeft = 1;
constexpr uint32_t CaretMoveRight = 2;

enum class PendingOneShotShift {
    None,
    Dropped,
    Kept,
};

struct PendingInput {
    ImeHostInput input;
    std::u16string paste;
    bool pad = false;
    bool clear = false;
    PendingOneShotShift oneShotShift = PendingOneShotShift::None;
    std::uint64_t shiftEpoch = 0;
};

struct ProjectedSession {
    std::u16string text;
    std::uint32_t caret = 0;
    ImeComposition composition;
};

struct Session {
    Param param{};
    ImeExtKeyboardFilter extKeyboardFilter = nullptr;
    std::u16string text;
    std::u16string committedText;
    bool hasCommittedText = false;
    std::uint32_t caret = 0;
    std::uint32_t reportedCaret = 0;
    std::size_t filterDepth = 0;
    std::vector<ProjectedSession> joinedBreakRollbacks;
    std::deque<ImeEvent> events;
    std::deque<PendingInput> hostInputs;
    ImeComposition composition;
    ProjectedSession projected;
    bool projectedDirty = false;
    bool controllerEnabled = true;
    ImeDialog::PadKeyboardState keyboard;
    std::uint64_t keyboardCaseEpoch = 0;
    std::uint64_t id = 0;
    std::uint64_t revision = 0;
    std::uint64_t committedRevision = 0;
};

struct DeferredFilter {
    std::u16string oldText;
    std::uint32_t oldCaret = 0;
};

struct EditOutcome {
    std::optional<DeferredFilter> deferred;
    bool invalidAddress = false;
};

std::mutex g_keyboardMutex;
std::set<int32_t> g_openKeyboards;
std::mutex g_imeMutex;
std::optional<Session> g_session;
std::atomic<ImeHostTextSink> g_textSink{nullptr};
std::atomic<ImeHostPreeditSink> g_preeditSink{nullptr};
std::atomic<ImeHostPadSink> g_padSink{nullptr};
std::atomic<ImeHostClipboardSink> g_clipboardSink{nullptr};
std::atomic<ImeKeyboardViewProvider> g_viewProvider{nullptr};
std::uint64_t g_nextSessionId = 0;

void PanelSize(const Param& param, uint32_t* width, uint32_t* height) {
    const uint32_t scale = (param.option & OptionUseOver2K) != 0 ? 2 : 1;
    *width = (param.type == TypeNumber ? 370u : 793u) * scale;
    *height = (param.type == TypeNumber ? 402u : 408u) * scale;
}

bool IsHighSurrogate(char16_t unit) { return unit >= 0xd800 && unit <= 0xdbff; }
bool IsLowSurrogate(char16_t unit) { return unit >= 0xdc00 && unit <= 0xdfff; }

bool ValidText(const char16_t* text, std::size_t length, bool multiline) {
    for (std::size_t i = 0; i < length; ++i) {
        const char16_t unit = text[i];
        if (!multiline && (unit == u'\n' || unit == u'\r')) return false;
        if (IsLowSurrogate(unit)) return false;
        if (IsHighSurrogate(unit)) {
            if (i + 1 >= length || !IsLowSurrogate(text[i + 1])) return false;
            ++i;
        }
    }
    return true;
}

bool ReadGuestText(const char16_t* source, std::size_t limit, std::u16string* outText) {
    outText->clear();
    if (limit == 0) return true;
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    if (base == 0) return false;
    const std::uintptr_t maxAddress = std::numeric_limits<std::uintptr_t>::max();
    const int savedErrno = errno;
    for (std::size_t i = 0; i < limit; ++i) {
        if (i > (maxAddress - base) / sizeof(char16_t)) {
            errno = savedErrno;
            return false;
        }
        char16_t unit = u'\0';
        const bool copied = GuestCopyIn_nid_no_patch(&unit, reinterpret_cast<const char16_t*>(base + i * sizeof(char16_t)), sizeof(unit));
        if (!copied) {
            errno = savedErrno;
            return false;
        }
        if (unit == u'\0') break;
        outText->push_back(unit);
    }
    errno = savedErrno;
    return true;
}

std::u16string DecodeUtf8(const char* text, std::size_t size) {
    std::u16string units;
    for (const char32_t point : ImeHostText::DecodeUtf8Lenient(text, size, false))
        ImeHostText::AppendUtf16(units, point);
    return units;
}

bool TextDestinationsWritable(const Session& session, std::size_t units) {
    const std::size_t bytes = units * sizeof(char16_t);
    return GuestWritable_nid_no_patch(session.param.input_text_buffer, bytes) &&
           GuestWritable_nid_no_patch(session.param.work, bytes);
}

bool CopyBufferOut(void* destination, const char16_t* source, std::size_t units) {
    return GuestCopyOut_nid_no_patch(destination, source, units * sizeof(char16_t));
}

void RestoreBuffer(void* destination, const std::vector<char16_t>& snapshot, bool hasSnapshot,
                   const std::u16string* rollbackText) {
    if (hasSnapshot && CopyBufferOut(destination, snapshot.data(), snapshot.size())) {
        return;
    }
    if (rollbackText != nullptr) {
        std::vector<char16_t> fallback(rollbackText->size() + 1, u'\0');
        if (!rollbackText->empty()) {
            std::memcpy(fallback.data(), rollbackText->data(), rollbackText->size() * sizeof(char16_t));
        }
        CopyBufferOut(destination, fallback.data(), fallback.size());
    }
}

bool SyncBuffers(Session& session, const std::u16string& text) {
    const int savedErrno = errno;
    const std::size_t units = text.size() + 1;
    if (!TextDestinationsWritable(session, units)) {
        errno = savedErrno;
        return false;
    }
    const std::u16string* rollbackText = session.hasCommittedText ? &session.committedText : nullptr;
    const std::size_t bytes = units * sizeof(char16_t);
    std::vector<char16_t> inputSnapshot(units, u'\0');
    const bool hasInputSnapshot = GuestCopyIn_nid_no_patch(inputSnapshot.data(), session.param.input_text_buffer, bytes);
    std::vector<char16_t> workSnapshot(units, u'\0');
    const bool hasWorkSnapshot = GuestCopyIn_nid_no_patch(workSnapshot.data(), session.param.work, bytes);
    std::vector<char16_t> terminated(units, u'\0');
    if (!text.empty()) {
        std::memcpy(terminated.data(), text.data(), text.size() * sizeof(char16_t));
    }
    if (!CopyBufferOut(session.param.input_text_buffer, terminated.data(), units)) {
        RestoreBuffer(session.param.input_text_buffer, inputSnapshot, hasInputSnapshot, rollbackText);
        errno = savedErrno;
        return false;
    }
    if (!CopyBufferOut(session.param.work, terminated.data(), units)) {
        RestoreBuffer(session.param.input_text_buffer, inputSnapshot, hasInputSnapshot, rollbackText);
        RestoreBuffer(session.param.work, workSnapshot, hasWorkSnapshot, rollbackText);
        errno = savedErrno;
        return false;
    }
    session.committedText = text;
    session.hasCommittedText = true;
    session.filterDepth = 0;
    session.joinedBreakRollbacks.clear();
    ++session.committedRevision;
    errno = savedErrno;
    return true;
}

bool SyncBuffers(Session& session) {
    return SyncBuffers(session, session.text);
}

void QueueText(Session& session, uint32_t id, uint32_t index, int32_t delta) {
    ImeEvent event{};
    event.id = id;
    event.param.text.str = static_cast<char16_t*>(session.param.work);
    event.param.text.caret_index = session.caret;
    event.param.text.area_num = 1;
    event.param.text.text_area[0].mode = TextAreaMode::Edit;
    event.param.text.text_area[0].index = index;
    event.param.text.text_area[0].length = delta;
    session.events.push_back(event);
}

void QueueCaretSteps(Session& session, uint32_t direction, std::size_t steps) {
    for (std::size_t i = 0; i < steps; ++i) {
        ImeEvent event{};
        event.id = EventUpdateCaret;
        event.param.caret_move = direction;
        if (direction == CaretMoveLeft && session.reportedCaret > 0) --session.reportedCaret;
        if (direction == CaretMoveRight && session.reportedCaret < session.committedText.size()) ++session.reportedCaret;
        session.events.push_back(event);
    }
}

struct EditDelta {
    std::uint32_t index = 0;
    std::int32_t length = 0;
};

EditDelta ComputeEditDelta(const std::u16string& before, const std::u16string& after) {
    std::size_t prefix = 0;
    while (prefix < before.size() && prefix < after.size() && before[prefix] == after[prefix]) ++prefix;
    std::size_t beforeTail = before.size();
    std::size_t afterTail = after.size();
    while (beforeTail > prefix && afterTail > prefix && before[beforeTail - 1] == after[afterTail - 1]) {
        --beforeTail;
        --afterTail;
    }
    return {static_cast<std::uint32_t>(prefix),
            static_cast<std::int32_t>(afterTail - prefix) - static_cast<std::int32_t>(beforeTail - prefix)};
}

void NormalizeCaret(Session& session) {
    if (session.caret > session.text.size()) session.caret = static_cast<std::uint32_t>(session.text.size());
    if (session.caret > 0 && session.caret < session.text.size() &&
        IsHighSurrogate(session.text[session.caret - 1]) && IsLowSurrogate(session.text[session.caret])) {
        ++session.caret;
    }
}

bool RunTextFilter(ImeTextFilter filter, const std::u16string& text, std::uint32_t maxLength, bool multiline,
                   std::u16string* filtered) {
    std::vector<char16_t> buffer(maxLength + 1, u'\0');
    std::uint32_t length = maxLength;
    if (filter(buffer.data(), &length, text.c_str(), static_cast<std::uint32_t>(text.size())) != 0) {
        return false;
    }
    if (length > maxLength || !ValidText(buffer.data(), length, multiline)) {
        return false;
    }
    filtered->assign(buffer.data(), buffer.data() + length);
    return true;
}

void MoveCaretOutOfCrLf(const std::u16string& text, std::uint32_t& caret, std::uint32_t direction = CaretMoveLeft) {
    if (caret > 0 && caret < text.size() && text[caret - 1] == u'\r' && text[caret] == u'\n') {
        if (direction == CaretMoveRight) ++caret;
        else --caret;
    }
}

void ReconcileReportedCaret(Session& session) {
    const auto reported = session.reportedCaret;
    if (session.filterDepth == 0 && reported != session.caret) {
        if (reported > session.caret) QueueCaretSteps(session, CaretMoveLeft, reported - session.caret);
        else QueueCaretSteps(session, CaretMoveRight, session.caret - reported);
    }
}

void RestoreRefusedFilteredEdit(Session& session, const std::u16string& oldText, std::uint32_t oldCaret,
                                std::int64_t navigated) {
    const std::int64_t restored = std::clamp<std::int64_t>(
        static_cast<std::int64_t>(oldCaret) + navigated, 0, static_cast<std::int64_t>(oldText.size()));
    session.text = oldText;
    session.caret = static_cast<std::uint32_t>(restored);
    if (navigated != 0) MoveCaretOutOfCrLf(session.text, session.caret);
    NormalizeCaret(session);
    ReconcileReportedCaret(session);
}

bool CommitFilteredEdit(Session& session, const std::u16string* filtered, const std::u16string& oldText,
                        std::uint32_t oldCaret, std::uint32_t tentativeCaret, std::uint32_t editCaret,
                        std::optional<std::uint32_t> rollbackCaret) {
    const std::uint32_t currentCaret = session.caret;
    const bool erased = session.text.size() < oldText.size();
    const auto navigated = rollbackCaret ? static_cast<std::int64_t>(*rollbackCaret) - oldCaret
                                         : static_cast<std::int64_t>(currentCaret) - tentativeCaret;
    if (filtered) {
        if (!TextDestinationsWritable(session, filtered->size() + 1)) {
            RestoreRefusedFilteredEdit(session, oldText, oldCaret, navigated);
            return false;
        }
        session.text = *filtered;
        if (currentCaret == tentativeCaret) session.caret = editCaret;
        NormalizeCaret(session);
    }
    if (session.text == oldText) {
        RestoreRefusedFilteredEdit(session, oldText, oldCaret, navigated);
        return true;
    }
    if (!SyncBuffers(session)) {
        RestoreRefusedFilteredEdit(session, oldText, oldCaret, navigated);
        return false;
    }
    MoveCaretOutOfCrLf(session.text, session.caret, erased ? CaretMoveLeft : CaretMoveRight);
    const EditDelta edit = ComputeEditDelta(oldText, session.text);
    QueueText(session, EventUpdateText, edit.index, edit.length);
    return true;
}

EditOutcome CommitEdit(Session& session, const std::u16string& oldText, std::uint32_t oldCaret,
                       std::uint32_t plainIndex, std::int32_t plainDelta) {
    if (session.param.filter) {
        return {DeferredFilter{oldText, oldCaret}, false};
    }
    if (!SyncBuffers(session)) {
        session.text = oldText;
        session.caret = oldCaret;
        NormalizeCaret(session);
        return {std::nullopt, true};
    }
    MoveCaretOutOfCrLf(session.text, session.caret, plainDelta < 0 ? CaretMoveLeft : CaretMoveRight);
    QueueText(session, EventUpdateText, plainIndex, plainDelta);
    return {std::nullopt, false};
}

std::u16string AcceptedInsertUnits(const std::u16string& units, std::size_t currentLength,
                                   std::uint32_t maxTextLength, bool multiline) {
    std::u16string accepted;
    for (const char16_t unit : units) {
        if (!multiline && (unit == u'\n' || unit == u'\r')) continue;
        accepted.push_back(unit);
    }
    const std::size_t room = currentLength < maxTextLength ? maxTextLength - currentLength : 0;
    std::size_t count = std::min(accepted.size(), room);
    if (count > 0 && count < accepted.size() && IsHighSurrogate(accepted[count - 1])) --count;
    accepted.resize(count);
    return accepted;
}

EditOutcome Insert(Session& session, std::u16string units) {
    const bool multiline = (session.param.option & OptionMultiline) != 0;
    const std::u16string accepted = AcceptedInsertUnits(units, session.text.size(), session.param.max_text_length, multiline);
    if (accepted.empty()) return {};
    if (!TextDestinationsWritable(session, session.text.size() + accepted.size() + 1)) return {std::nullopt, true};
    const uint32_t oldCaret = session.caret;
    const std::u16string oldText = session.text;
    session.text.insert(oldCaret, accepted);
    session.caret += static_cast<uint32_t>(accepted.size());
    return CommitEdit(session, oldText, oldCaret, oldCaret, static_cast<int32_t>(accepted.size()));
}

bool IsEditPair(char16_t first, char16_t second) {
    return (IsHighSurrogate(first) && IsLowSurrogate(second)) || (first == u'\r' && second == u'\n');
}

std::size_t UnitsBefore(const std::u16string& text, uint32_t caret) {
    if (caret == 0) return 0;
    return caret >= 2 && IsEditPair(text[caret - 2], text[caret - 1]) ? 2 : 1;
}

std::size_t UnitsBefore(const Session& session) {
    return UnitsBefore(session.text, session.caret);
}

std::size_t UnitsAfter(const std::u16string& text, uint32_t caret) {
    if (caret >= text.size()) return 0;
    return caret + 1 < text.size() && IsEditPair(text[caret], text[caret + 1]) ? 2 : 1;
}

std::size_t UnitsAfter(const Session& session) {
    return UnitsAfter(session.text, session.caret);
}

void StepProjected(ProjectedSession& state, const PendingInput& pending, std::uint32_t maxTextLength, bool multiline) {
    const ImeHostInput& input = pending.input;
    if (input.kind == ImeHostInputKind::Preedit) {
        state.composition.Set(pending.paste, input.start, input.length);
        return;
    }
    if (ImeRouteWhileComposing(state.composition, input.kind) == ImeCompositionRoute::Swallow) return;
    if (pending.clear) {
        state.text.clear();
        state.caret = 0;
        return;
    }
    const auto insertUnits = [&](const std::u16string& units) {
        const std::u16string accepted = AcceptedInsertUnits(units, state.text.size(), maxTextLength, multiline);
        if (accepted.empty()) return;
        state.text.insert(state.caret, accepted);
        state.caret += static_cast<std::uint32_t>(accepted.size());
        MoveCaretOutOfCrLf(state.text, state.caret, CaretMoveRight);
    };
    switch (input.kind) {
        case ImeHostInputKind::Text: {
            std::size_t size = 0;
            while (size < sizeof(input.text) && input.text[size] != '\0') ++size;
            insertUnits(DecodeUtf8(input.text, size));
            return;
        }
        case ImeHostInputKind::Backspace:
        case ImeHostInputKind::Delete: {
            const std::size_t units = input.kind == ImeHostInputKind::Backspace
                                          ? UnitsBefore(state.text, state.caret)
                                          : UnitsAfter(state.text, state.caret);
            if (units == 0) return;
            if (input.kind == ImeHostInputKind::Backspace) state.caret -= static_cast<std::uint32_t>(units);
            state.text.erase(state.caret, units);
            MoveCaretOutOfCrLf(state.text, state.caret);
            return;
        }
        case ImeHostInputKind::Left:
            state.caret -= static_cast<std::uint32_t>(UnitsBefore(state.text, state.caret));
            return;
        case ImeHostInputKind::Right:
            state.caret += static_cast<std::uint32_t>(UnitsAfter(state.text, state.caret));
            return;
        case ImeHostInputKind::Home: {
            std::size_t target = 0;
            if (input.moveToLineBoundary && multiline && state.caret > 0) {
                const std::size_t previous = state.text.find_last_of(u"\r\n", state.caret - 1);
                if (previous != std::u16string::npos) target = previous + 1;
            }
            state.caret = static_cast<std::uint32_t>(target);
            return;
        }
        case ImeHostInputKind::End: {
            std::size_t target = state.text.size();
            if (input.moveToLineBoundary && multiline) {
                const std::size_t next = state.text.find_first_of(u"\r\n", state.caret);
                if (next != std::u16string::npos) target = next;
            }
            state.caret = static_cast<std::uint32_t>(target);
            return;
        }
        case ImeHostInputKind::Enter:
            if (!pending.pad && multiline) insertUnits(u"\n");
            return;
        case ImeHostInputKind::Escape:
        case ImeHostInputKind::Preedit:
            return;
        case ImeHostInputKind::Paste:
            insertUnits(pending.paste);
            return;
    }
}

const ProjectedSession& EnsureProjected(Session& session) {
    if (session.projectedDirty) {
        session.projected = {session.text, session.caret, session.composition};
        const bool multiline = (session.param.option & OptionMultiline) != 0;
        for (const PendingInput& pending : session.hostInputs) {
            StepProjected(session.projected, pending, session.param.max_text_length, multiline);
        }
        session.projectedDirty = false;
    }
    return session.projected;
}

void QueueHostInput(Session& session, PendingInput pending) {
    if (!session.projectedDirty) {
        const bool multiline = (session.param.option & OptionMultiline) != 0;
        StepProjected(session.projected, pending, session.param.max_text_length, multiline);
    }
    session.hostInputs.push_back(std::move(pending));
}

void RefreshProjectedAfterMutation(Session& session) {
    if (session.hostInputs.empty()) {
        session.projected = {session.text, session.caret, session.composition};
        session.projectedDirty = false;
    } else {
        session.projectedDirty = true;
    }
}

void ReconcileOneShotShift(Session& session, PendingOneShotShift shift, std::uint64_t shiftEpoch, bool inserted) {
    if (shift == PendingOneShotShift::None) return;
    if (session.keyboardCaseEpoch != shiftEpoch) return;
    if (session.keyboard.family == ImeDialog::PadKeyboardFamily::Symbols) return;
    if (shift == PendingOneShotShift::Dropped && !inserted &&
        session.keyboard.caseState == ImeDialog::PadKeyboardCase::Lower) {
        session.keyboard.caseState = ImeDialog::PadKeyboardCase::Upper;
        session.keyboard.wrapHold = false;
        ++session.keyboardCaseEpoch;
    } else if (shift == PendingOneShotShift::Kept && inserted &&
               session.keyboard.caseState == ImeDialog::PadKeyboardCase::Upper) {
        session.keyboard.caseState = ImeDialog::PadKeyboardCase::Lower;
        session.keyboard.wrapHold = false;
        ++session.keyboardCaseEpoch;
    }
}

EditOutcome Apply(Session& session, const PendingInput& pending) {
    const ImeHostInput& input = pending.input;
    if (input.kind == ImeHostInputKind::Preedit) {
        session.composition.Set(pending.paste, input.start, input.length);
        return {};
    }
    if (ImeRouteWhileComposing(session.composition, input.kind) == ImeCompositionRoute::Swallow) {
        ReconcileOneShotShift(session, pending.oneShotShift, pending.shiftEpoch, false);
        return {};
    }
    if (pending.clear) {
        if (session.text.empty()) return {};
        if (!TextDestinationsWritable(session, 1)) return {std::nullopt, true};
        const std::u16string oldText = session.text;
        const uint32_t oldCaret = session.caret;
        session.text.clear();
        session.caret = 0;
        return CommitEdit(session, oldText, oldCaret, 0, -static_cast<int32_t>(oldText.size()));
    }
    if (input.kind == ImeHostInputKind::Left || input.kind == ImeHostInputKind::Right ||
        input.kind == ImeHostInputKind::Home || input.kind == ImeHostInputKind::End) {
        for (auto& rollback : session.joinedBreakRollbacks)
            StepProjected(rollback, pending, session.param.max_text_length, true);
    }
    switch (input.kind) {
        case ImeHostInputKind::Text: {
            std::size_t size = 0;
            while (size < sizeof(input.text) && input.text[size] != '\0') ++size;
            return Insert(session, DecodeUtf8(input.text, size));
        }
        case ImeHostInputKind::Backspace:
        case ImeHostInputKind::Delete: {
            const std::size_t units = input.kind == ImeHostInputKind::Backspace ? UnitsBefore(session) : UnitsAfter(session);
            if (units == 0) return {};
            if (!TextDestinationsWritable(session, session.text.size() - units + 1)) return {std::nullopt, true};
            const std::u16string oldText = session.text;
            const uint32_t oldCaret = session.caret;
            if (input.kind == ImeHostInputKind::Backspace) session.caret -= static_cast<uint32_t>(units);
            session.text.erase(session.caret, units);
            return CommitEdit(session, oldText, oldCaret, session.caret, -static_cast<int32_t>(units));
        }
        case ImeHostInputKind::Left: {
            const std::size_t units = UnitsBefore(session);
            session.caret -= static_cast<uint32_t>(units);
            QueueCaretSteps(session, CaretMoveLeft, units);
            return {};
        }
        case ImeHostInputKind::Right: {
            const std::size_t units = UnitsAfter(session);
            session.caret += static_cast<uint32_t>(units);
            QueueCaretSteps(session, CaretMoveRight, units);
            return {};
        }
        case ImeHostInputKind::Home: {
            std::size_t target = 0;
            if (input.moveToLineBoundary && (session.param.option & OptionMultiline) != 0 && session.caret > 0) {
                const std::size_t previous = session.text.find_last_of(u"\r\n", session.caret - 1);
                if (previous != std::u16string::npos) target = previous + 1;
            }
            const std::size_t units = session.caret - target;
            session.caret = static_cast<uint32_t>(target);
            QueueCaretSteps(session, CaretMoveLeft, units);
            return {};
        }
        case ImeHostInputKind::End: {
            std::size_t target = session.text.size();
            if (input.moveToLineBoundary && (session.param.option & OptionMultiline) != 0) {
                const std::size_t next = session.text.find_first_of(u"\r\n", session.caret);
                if (next != std::u16string::npos) target = next;
            }
            const std::size_t units = target - session.caret;
            session.caret = static_cast<uint32_t>(target);
            QueueCaretSteps(session, CaretMoveRight, units);
            return {};
        }
        case ImeHostInputKind::Enter:
            if (!pending.pad && (session.param.option & OptionMultiline) != 0) {
                return Insert(session, u"\n");
            }
            if (const ImeHostClipboardSink clipboardSink = g_clipboardSink.load(); clipboardSink && ImeClipboard::CopyEnabled(std::getenv("ANYPS5_IME_COPY"), kAppleBuild) && !session.text.empty()) {
                const std::string utf8 = ImeClipboard::Utf8(session.text);
                clipboardSink(utf8.c_str(), utf8.size());
            }
            QueueText(session, EventPressEnter, session.caret, 0);
            return {};
        case ImeHostInputKind::Escape:
            QueueText(session, EventPressClose, session.caret, 0);
            return {};
        case ImeHostInputKind::Paste: {
            const std::size_t before = session.text.size();
            const EditOutcome outcome = Insert(session, pending.paste);
            if (!outcome.deferred) {
                ReconcileOneShotShift(session, pending.oneShotShift, pending.shiftEpoch, session.text.size() != before);
            }
            return outcome;
        }
        case ImeHostInputKind::Preedit:
            return {};
    }
    throw std::invalid_argument("IME host input: unknown input kind");
}

void QueuePad(Session& session, ImeHostInputKind kind, std::u16string text = {}, bool clear = false,
              PendingOneShotShift oneShotShift = PendingOneShotShift::None, std::uint64_t shiftEpoch = 0) {
    PendingInput pending;
    pending.input.kind = kind;
    pending.paste = std::move(text);
    pending.pad = true;
    pending.clear = clear;
    pending.oneShotShift = oneShotShift;
    pending.shiftEpoch = shiftEpoch;
    QueueHostInput(session, std::move(pending));
}

void ReceivePad(const ImeHostPad& pad) {
    std::lock_guard lock(g_imeMutex);
    if (!g_session) return;
    Session& session = *g_session;
    const auto familyBefore = session.keyboard.family;
    const auto caseBefore = session.keyboard.caseState;
    ImeDialog::PadKeyboardResult result = ImeDialog::PadKeyboardStep(session.keyboard, {pad.buttons, pad.leftX, pad.leftY, pad.l2}, ImeDialog::PadKeyboardState::Clock::now());
    if (session.keyboard.family != familyBefore || session.keyboard.caseState != caseBefore) {
        ++session.keyboardCaseEpoch;
    }
    switch (result.edit) {
        case ImeDialog::PadEdit::None:
            break;
        case ImeDialog::PadEdit::Insert: {
            const bool typedCharacter = session.keyboard.awaitingInsert;
            const bool wasUpper = session.keyboard.caseState == ImeDialog::PadKeyboardCase::Upper;
            const ProjectedSession& projected = EnsureProjected(session);
            const bool multiline = (session.param.option & OptionMultiline) != 0;
            const bool inserted = !projected.composition.Active() &&
                                  !AcceptedInsertUnits(result.text, projected.text.size(), session.param.max_text_length, multiline).empty();
            ImeDialog::PadKeyboardNoteInsert(session.keyboard, inserted);
            if (typedCharacter) ++session.keyboardCaseEpoch;
            PendingOneShotShift shift = PendingOneShotShift::None;
            if (typedCharacter && wasUpper) {
                shift = session.keyboard.caseState == ImeDialog::PadKeyboardCase::Lower
                            ? PendingOneShotShift::Dropped
                            : PendingOneShotShift::Kept;
            }
            QueuePad(session, ImeHostInputKind::Paste, std::move(result.text), false, shift, session.keyboardCaseEpoch);
            break;
        }
        case ImeDialog::PadEdit::Backspace:
            QueuePad(session, ImeHostInputKind::Backspace);
            break;
        case ImeDialog::PadEdit::Clear:
            QueuePad(session, ImeHostInputKind::Backspace, {}, true);
            break;
        case ImeDialog::PadEdit::CaretLeft:
            QueuePad(session, ImeHostInputKind::Left);
            break;
        case ImeDialog::PadEdit::CaretRight:
            QueuePad(session, ImeHostInputKind::Right);
            break;
        case ImeDialog::PadEdit::CaretHome:
            QueuePad(session, ImeHostInputKind::Home);
            break;
        case ImeDialog::PadEdit::CaretEnd:
            QueuePad(session, ImeHostInputKind::End);
            break;
    }
    if (result.finish == ImeDialog::PadFinish::Done) QueuePad(session, ImeHostInputKind::Enter);
    else if (result.finish == ImeDialog::PadFinish::Cancel) QueuePad(session, ImeHostInputKind::Escape);
}

ImeKeySymbol KeySymbol(const ImeDialog::PadKeyboardState& keyboard, ImeDialog::PadKeyGlyph glyph) {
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
    std::lock_guard lock(g_imeMutex);
    if (!g_session) return false;
    const Session& session = *g_session;
    view.text = session.text;
    view.caret = session.caret;
    view.preedit = session.composition.text;
    view.preeditCursor = session.composition.cursor;
    view.preeditSelection = session.composition.selection;
    view.rows = ImeDialog::PadKeyboardRows(session.keyboard);
    view.columns = ImeDialog::PadKeyboardColumns();
    view.keys.clear();
    const ImeDialog::PadKey* selected = ImeDialog::PadKeyboardSelected(session.keyboard);
    for (const auto& key : ImeDialog::PadKeyboardKeys(session.keyboard)) {
        view.keys.push_back({key.row, key.column, key.columnSpan, key.rowSpan, ImeDialog::PadKeyboardLabel(session.keyboard, key), KeySymbol(session.keyboard, key.glyph), key.badge != nullptr ? std::u16string(key.badge) : std::u16string(), &key == selected});
    }
    return true;
}

ImeDialog::PadKeyboardOptions KeyboardOptions(const Param& param, const ExtendedParam* extended) {
    ImeDialog::PadKeyboardOptions options;
    options.multiline = (param.option & OptionMultiline) != 0;
    options.currency = ImeDialog::PadKeyboardCurrencyFor(param.supported_languages);
    options.enterLabel = param.enter_label;
    if (extended != nullptr && (extended->option & ExtendedSetPriority) != 0) {
        options.family = extended->priority == PrioritySymbol ? ImeDialog::PadKeyboardFamily::Symbols : extended->priority == PriorityAccent ? ImeDialog::PadKeyboardFamily::Specials : ImeDialog::PadKeyboardFamily::Latin;
        if ((extended->option & ExtendedPriorityShift) != 0 && options.family != ImeDialog::PadKeyboardFamily::Symbols) options.caseState = ImeDialog::PadKeyboardCase::CapsLock;
    }
    return options;
}

bool ClaimPanel() {
    ImeHostPadSink noSink = nullptr;
    if (!g_padSink.compare_exchange_strong(noSink, &ReceivePad)) return false;
    ImeKeyboardViewProvider noProvider = nullptr;
    if (g_viewProvider.compare_exchange_strong(noProvider, &ProvideView)) return true;
    ImeHostPadSink sink = &ReceivePad;
    g_padSink.compare_exchange_strong(sink, nullptr);
    return false;
}

void ResetPadInputCapture(ImeDialog::PadKeyboardState& keyboard) {
    keyboard.started = false;
    keyboard.awaitingInsert = false;
    keyboard.heldAtOpen = 0;
    keyboard.stickHeldAtOpen = false;
    keyboard.previous = 0;
    keyboard.crossArmed = false;
    keyboard.l2Armed = true;
    keyboard.cross = {};
    keyboard.left = {};
    keyboard.right = {};
    keyboard.up = {};
    keyboard.down = {};
    keyboard.square = {};
    keyboard.l1 = {};
    keyboard.r1 = {};
    keyboard.triangleNext = 0.0;
    keyboard.previousStick = {};
    keyboard.stickDirection = 0;
    keyboard.stickNext = 0.0;
    keyboard.wrapHold = false;
    keyboard.wrapRow = 0;
    keyboard.wrapColumn = 0;
    keyboard.wrapRelease = 0.0;
}

void RestoreSessionPanelLocked() {
    if (!g_session || !g_session->controllerEnabled) return;
    if (ClaimPanel()) ResetPadInputCapture(g_session->keyboard);
}

void EndSessionCompositionLocked() {
    if (!g_session) return;
    Session& session = *g_session;
    if (!EnsureProjected(session).composition.Active()) return;
    if (session.hostInputs.empty()) {
        session.composition.Clear();
        session.projected.composition.Clear();
        return;
    }
    ImeHostInput clearPreedit;
    clearPreedit.kind = ImeHostInputKind::Preedit;
    QueueHostInput(session, {clearPreedit, {}});
}

void ReleasePanel() {
    ImeHostPadSink sink = &ReceivePad;
    g_padSink.compare_exchange_strong(sink, nullptr);
    ImeKeyboardViewProvider provider = &ProvideView;
    g_viewProvider.compare_exchange_strong(provider, nullptr);
}

int ValidateOpen(const Param* param, const ExtendedParam* extended, Param* outParam = nullptr, ExtendedParam* outExt = nullptr, std::u16string* outText = nullptr) {
    if (!param) return ErrorInvalidAddress;
    Param localParam{};
    const bool copiedParam = GuestCopyIn_nid_no_patch(&localParam, param, sizeof(localParam));
    if (!copiedParam) return ErrorInvalidAddress;
    if (localParam.user_id == UserIdInvalid) return ErrorInvalidUserId;
    if (localParam.type > TypeNumber) return ErrorInvalidType;
    if (localParam.enter_label > EnterLabelLast) return ErrorInvalidEnterLabel;
    if (localParam.input_method != 0) return ErrorInvalidInputMethod;
    if ((localParam.option & ~ValidOptions) != 0) return ErrorInvalidOption;
    if (localParam.max_text_length == 0 || localParam.max_text_length > MaxTextLength) return ErrorInvalidMaxTextLength;
    if (!localParam.input_text_buffer) return ErrorInvalidInputTextBuffer;
    const float maxX = (localParam.option & OptionUseOver2K) != 0 ? 3840.0f : 1920.0f;
    const float maxY = (localParam.option & OptionUseOver2K) != 0 ? 2160.0f : 1080.0f;
    if (!(localParam.posx >= 0.0f && localParam.posx < maxX)) return ErrorInvalidPosX;
    if (!(localParam.posy >= 0.0f && localParam.posy < maxY)) return ErrorInvalidPosY;
    if (localParam.horizontal_alignment > AlignmentLast) return ErrorInvalidHorizontalAlignment;
    if (localParam.vertical_alignment > AlignmentLast) return ErrorInvalidVerticalAlignment;
    ExtendedParam localExt{};
    if (extended) {
        const bool copiedExt = GuestCopyIn_nid_no_patch(&localExt, extended, sizeof(localExt));
        if (!copiedExt) return ErrorInvalidAddress;
        if (localExt.priority > PanelPriorityLast) return ErrorInvalidExtended;
        for (const std::int8_t byte : localExt.reserved) {
            if (byte != 0) return ErrorInvalidExtended;
        }
    }
    if (!localParam.work || (reinterpret_cast<std::uintptr_t>(localParam.work) & 3u) != 0) return ErrorInvalidWork;
    if (!localParam.handler) return ErrorInvalidHandler;
    for (const std::int8_t byte : localParam.reserved) {
        if (byte != 0) return ErrorInvalidReserved;
    }
    std::u16string localText;
    if (!ReadGuestText(localParam.input_text_buffer, localParam.max_text_length, &localText)) return ErrorInvalidAddress;
    if (!ValidText(localText.data(), localText.size(), (localParam.option & OptionMultiline) != 0)) return ErrorInvalidText;
    if (outParam) *outParam = localParam;
    if (outExt) *outExt = localExt;
    if (outText) *outText = std::move(localText);
    return 0;
}

constexpr std::uint32_t ImeCheckTextLengthLimit = 0x800;

bool ReadImeTextLength(const char16_t* text, std::uint32_t& length) {
    if (text == nullptr) {
        length = 0;
        return true;
    }
    const auto base = reinterpret_cast<std::uintptr_t>(text);
    for (std::uint32_t index = 0; index < ImeCheckTextLengthLimit; ++index) {
        const auto offset = static_cast<std::uintptr_t>(index) * sizeof(char16_t);
        if (base > UINTPTR_MAX - offset) return false;
        char16_t unit = u'\0';
        const bool copied = GuestCopyIn_nid_no_patch(&unit, reinterpret_cast<const void*>(base + offset), sizeof(unit));
        if (!copied) return false;
        if (unit == u'\0') {
            length = index;
            return true;
        }
    }
    length = ImeCheckTextLengthLimit;
    return true;
}

int CheckEditTextInfo(const ImeEditText* info, std::uint8_t repair, const char* function) {
    if (info == nullptr) NotImplemented_nid_no_patch(function);
    ImeEditText localInfo{};
    const bool copiedInfo = GuestCopyIn_nid_no_patch(&localInfo, info, sizeof(localInfo));
    if (!copiedInfo) NotImplemented_nid_no_patch(function);

    std::uint32_t textLength = 0;
    if (!ReadImeTextLength(localInfo.str, textLength)) NotImplemented_nid_no_patch(function);

    const std::uint32_t areaCount = std::min(localInfo.area_num, 4u);
    localInfo.area_num = areaCount;
    bool changed = false;
    for (std::uint32_t index = 0; index < areaCount; ++index) {
        ImeTextAreaProperty& area = localInfo.text_area[index];
        const auto mode = static_cast<std::uint32_t>(area.mode);
        if (mode < 2 || mode > 4) continue;
        bool invalid = area.index > textLength;
        if (!invalid) {
            invalid = area.length < 0 || static_cast<std::uint32_t>(area.length) > textLength ||
                      area.index + static_cast<std::uint32_t>(area.length) > textLength;
        }
        if (!invalid) continue;
        if (repair == 0) return -3;
        area.index = 0;
        changed = true;
    }

    if (localInfo.caret_index > textLength) {
        if (repair == 0) return -3;
        localInfo.caret_index = textLength;
        changed = true;
    }

    if (changed && (repair & 1u) != 0) {
        const auto destination = reinterpret_cast<std::uintptr_t>(info);
        if (destination > UINTPTR_MAX - 32u) NotImplemented_nid_no_patch(function);
        const auto* source = reinterpret_cast<const unsigned char*>(&localInfo);
        const int copyErrno = errno;
        const bool copiedTail = GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(destination + 32u), source + 32u, 32u);
        errno = copyErrno;
        if (!copiedTail) NotImplemented_nid_no_patch(function);
        const bool copiedHead = GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(destination), source, 32u);
        errno = copyErrno;
        if (!copiedHead) NotImplemented_nid_no_patch(function);
    }
    return 0;
}

}

extern "C" {

void ImePublishInput_nid_postfix(const ImeHostInput& input) {
    if (input.kind == ImeHostInputKind::Preedit) {
        std::size_t size = 0;
        while (size < sizeof(input.text) && input.text[size] != '\0') ++size;
        ImePublishPreedit_nid_postfix(input.text, size, input.start, input.length);
        return;
    }
    if (const ImeHostTextSink sink = g_textSink.load(); sink != nullptr) {
        std::u16string units;
        if (input.kind == ImeHostInputKind::Text) {
            std::size_t size = 0;
            while (size < sizeof(input.text) && input.text[size] != '\0') ++size;
            units = DecodeUtf8(input.text, size);
        }
        sink(input.kind, units.data(), units.size());
        return;
    }
    std::lock_guard lock(g_imeMutex);
    if (g_session && g_textSink.load() == nullptr) {
        QueueHostInput(*g_session, {input, {}});
    }
}

void ImePublishPreedit_nid_postfix(const char* text, std::size_t size, std::int32_t start, std::int32_t length) {
    if (text == nullptr) return;
    auto preedit = ImeHostText::PreeditUnits(text, size, start, length);
    if (const ImeHostPreeditSink sink = g_preeditSink.load(); sink != nullptr) {
        sink(preedit.units.data(), preedit.units.size(), preedit.start, preedit.length);
        return;
    }
    if (g_textSink.load() != nullptr) return;
    std::lock_guard lock(g_imeMutex);
    if (g_session && g_preeditSink.load() == nullptr && g_textSink.load() == nullptr) {
        ImeHostInput input;
        input.kind = ImeHostInputKind::Preedit;
        input.start = preedit.start;
        input.length = preedit.length;
        QueueHostInput(*g_session, {input, std::move(preedit.units)});
    }
}

void ImePublishPaste_nid_postfix(const char* text, std::size_t size) {
    if (text == nullptr) return;
    if (const ImeHostTextSink sink = g_textSink.load(); sink != nullptr) {
        const std::u16string units = ImeHostText::ClipboardUnits(text, size, false);
        if (!units.empty()) sink(ImeHostInputKind::Paste, units.data(), units.size());
        return;
    }
    std::lock_guard lock(g_imeMutex);
    if (g_session && g_textSink.load() == nullptr) {
        std::u16string units = ImeHostText::ClipboardUnits(text, size, (g_session->param.option & OptionMultiline) != 0);
        if (units.empty()) return;
        ImeHostInput input;
        input.kind = ImeHostInputKind::Paste;
        QueueHostInput(*g_session, {input, std::move(units)});
    }
}

bool ImeCapturesKeyboard_nid_postfix() {
    std::lock_guard lock(g_imeMutex);
    return g_session.has_value() || g_textSink.load() != nullptr;
}

bool ImeCapturesHostText_nid_postfix() {
    return g_textSink.load() != nullptr;
}

void ImeSetHostTextSink_nid_no_patch(ImeHostTextSink sink) {
    std::lock_guard lock(g_imeMutex);
    g_textSink = sink;
    if (sink != nullptr) EndSessionCompositionLocked();
}

void ImeSetHostPreeditSink_nid_no_patch(ImeHostPreeditSink sink) {
    std::lock_guard lock(g_imeMutex);
    g_preeditSink = sink;
    if (sink != nullptr) EndSessionCompositionLocked();
}

bool ImeCapturesPad_nid_postfix() {
    return g_padSink.load() != nullptr;
}

void ImePublishPad_nid_postfix(const ImeHostPad& pad) {
    if (const ImeHostPadSink sink = g_padSink.load()) {
#ifdef libSceIme_EXPORTS
        DisarmModalPad(pad);
#endif
        sink(pad);
    }
}

void ImeSetHostPadSink_nid_no_patch(ImeHostPadSink sink) {
    std::lock_guard lock(g_imeMutex);
    g_padSink = sink;
    if (sink != nullptr) {
        if (sink != &ReceivePad) {
            ImeKeyboardViewProvider provider = &ProvideView;
            g_viewProvider.compare_exchange_strong(provider, nullptr);
        }
        return;
    }
    RestoreSessionPanelLocked();
}

void ImeSetHostClipboardSink_nid_no_patch(ImeHostClipboardSink sink) {
    g_clipboardSink = sink;
}

void ImeSetKeyboardViewProvider_nid_no_patch(ImeKeyboardViewProvider provider) {
    std::lock_guard lock(g_imeMutex);
    g_viewProvider = provider;
    if (provider != nullptr) {
        if (provider != &ProvideView) {
            ImeHostPadSink sink = &ReceivePad;
            g_padSink.compare_exchange_strong(sink, nullptr);
        }
        return;
    }
    RestoreSessionPanelLocked();
}

bool ImeReadKeyboardView_nid_postfix(ImeKeyboardView& view) {
    const ImeKeyboardViewProvider provider = g_viewProvider.load();
    return provider != nullptr && provider(view);
}

int APS5_VABI sceImeOpen_nid_postfix(const Param* param, const ExtendedParam* extended) {
    std::lock_guard lock(g_imeMutex);
    if (g_session) return ErrorBusy;
    Param localParam{};
    ExtendedParam localExt{};
    std::u16string localText;
    if (const int error = ValidateOpen(param, extended, &localParam, &localExt, &localText)) return error;
    Session session;
    session.id = ++g_nextSessionId;
    session.param = localParam;
    session.extKeyboardFilter = extended ? localExt.ext_keyboard_filter : nullptr;
    session.text = std::move(localText);
    session.caret = static_cast<uint32_t>(session.text.size());
    session.projected = {session.text, session.caret, session.composition};
    if (!SyncBuffers(session)) return ErrorInvalidAddress;
    session.controllerEnabled = !extended || (localExt.disable_device & DisableController) == 0;
    session.keyboard = ImeDialog::PadKeyboardOpen(KeyboardOptions(localParam, extended ? &localExt : nullptr));
    ImeEvent open{};
    open.id = EventOpen;
    open.param.rect.x = localParam.posx;
    open.param.rect.y = localParam.posy;
    PanelSize(localParam, &open.param.rect.width, &open.param.rect.height);
    session.events.push_back(open);
    const bool claimPanel = session.controllerEnabled;
    g_session = std::move(session);
    if (claimPanel) ClaimPanel();
    return 0;
}

int APS5_VABI sceImeClose_nid_postfix(void) {
    std::lock_guard lock(g_imeMutex);
    if (!g_session) return ErrorNotOpened;
    g_session.reset();
    ReleasePanel();
    return 0;
}

int APS5_VABI sceImeGetPanelPositionAndForm(PositionAndForm* form) {
    std::lock_guard lock(g_imeMutex);
    if (!g_session) return ErrorNotOpened;
    if (!form) return ErrorInvalidAddress;
    const Param& param = g_session->param;
    PositionAndForm localForm{};
    localForm.type = param.type;
    localForm.posx = param.posx;
    localForm.posy = param.posy;
    localForm.horizontal_alignment = param.horizontal_alignment;
    localForm.vertical_alignment = param.vertical_alignment;
    PanelSize(param, &localForm.width, &localForm.height);
    if (!GuestCopyOut_nid_no_patch(form, &localForm, sizeof(localForm))) return ErrorInvalidAddress;
    return 0;
}

int APS5_VABI sceImeGetPanelSize(const Param* param, uint32_t* width, uint32_t* height) {
    Param localParam{};
    if (!GuestCopyIn_nid_no_patch(&localParam, param, sizeof(localParam))) return ErrorInvalidAddress;
    if (!width || !height) return ErrorInvalidAddress;
    if (localParam.type > TypeNumber) return ErrorInvalidType;
    if ((localParam.option & ~ValidOptions) != 0) return ErrorInvalidOption;
    uint32_t localWidth = 0;
    uint32_t localHeight = 0;
    PanelSize(localParam, &localWidth, &localHeight);
    if (!GuestWritable_nid_no_patch(width, sizeof(localWidth)) ||
        !GuestWritable_nid_no_patch(height, sizeof(localHeight))) {
        return ErrorInvalidAddress;
    }
    if (!GuestCopyOut_nid_no_patch(width, &localWidth, sizeof(localWidth))) return ErrorInvalidAddress;
    if (!GuestCopyOut_nid_no_patch(height, &localHeight, sizeof(localHeight))) return ErrorInvalidAddress;
    return 0;
}

int APS5_VABI sceImeKeyboardClose(int32_t user_id) {
 std::lock_guard lock(g_keyboardMutex);
 if (g_openKeyboards.erase(user_id) == 0) return ErrorNotOpened;
 return 0;
}

int APS5_VABI sceImeKeyboardGetInfo(uint32_t resource_id, KeyboardInfo* info) {
 (void)resource_id;
 if (!info) return ErrorInvalidAddress;
 std::lock_guard lock(g_keyboardMutex);
 return g_openKeyboards.empty() ? ErrorNotOpened : ErrorNoResourceId;
}

int APS5_VABI sceImeKeyboardGetResourceId(int32_t user_id, KeyboardResourceIdArray* resource_ids) {
    {
        std::lock_guard lock(g_keyboardMutex);
        if (!g_openKeyboards.contains(user_id)) return ErrorNotOpened;
    }
    if (!resource_ids) return ErrorInvalidAddress;
    KeyboardResourceIdArray localIds{};
    localIds.user_id = user_id;
    if (!GuestCopyOut_nid_no_patch(resource_ids, &localIds, sizeof(localIds))) return ErrorInvalidAddress;
    return ErrorConnectionFailed;
}

int APS5_VABI sceImeKeyboardOpen(int32_t user_id, const KeyboardParam* param) {
 if (!param) return ErrorInvalidAddress;
 if (user_id == UserIdInvalid) return ErrorInvalidUserId;
 std::lock_guard lock(g_keyboardMutex);
 if (!g_openKeyboards.insert(user_id).second) return ErrorBusy;
 return 0;
}

int APS5_VABI sceImeKeyboardSetMode(int32_t user_id, uint32_t mode) {
 if (user_id == UserIdInvalid) return ErrorInvalidUserId;
 std::lock_guard lock(g_keyboardMutex);
 if (!g_openKeyboards.contains(user_id)) return ErrorNotOpened;
 return (mode & ~ValidKeyboardModes) == 0 ? 0 : ErrorInvalidMode;
}

int APS5_VABI sceImeFilterText(char16_t* dst, int32_t* out_length, uint32_t capacity,
                               const ime_filter::FilterParam* param, const char16_t* src, uint32_t src_length) {
    return static_cast<int>(ime_filter::FilterText(dst, out_length, capacity, param, src, src_length));
}

int APS5_VABI sceImeCheckFilterText(char16_t* text, std::uint8_t repair) {
    if (!text) return -3;
    constexpr std::size_t maxLength = 0x98;
    for (std::size_t index = 0; index < maxLength; ++index) {
        char16_t character = 0;
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&character, text + index, sizeof(character));
        errno = savedErrno;
        if (!copied) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        if (character == 0) return 0;
    }
    if (!repair) return -2;
    constexpr char16_t terminator = 0;
    const bool copied = GuestCopyOut_nid_no_patch(text + maxLength, &terminator, sizeof(terminator));
    if (!copied) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    return 0;
}

void APS5_VABI sceImeParamInit(Param* param) {
    if (!param) return;
    Param localParam{};
    localParam.user_id = -1;
    GuestCopyOut_nid_no_patch(param, &localParam, sizeof(localParam));
}

int APS5_VABI sceImeSetCaret(const Caret* caret) {
    std::lock_guard lock(g_imeMutex);
    if (!g_session) return ErrorNotOpened;
    if (!caret) return ErrorInvalidAddress;
    Caret localCaret{};
    const bool copied = GuestCopyIn_nid_no_patch(&localCaret, caret, sizeof(localCaret));
    if (!copied) return ErrorInvalidAddress;
    if (localCaret.index > g_session->text.size()) return ErrorInvalidParam;
    g_session->caret = localCaret.index;
    NormalizeCaret(*g_session);
    g_session->reportedCaret = std::min(g_session->caret, static_cast<std::uint32_t>(g_session->committedText.size()));
    RefreshProjectedAfterMutation(*g_session);
    ++g_session->revision;
    return 0;
}

int APS5_VABI sceImeSetConsecutiveClauseConversionEnabled(std::uint8_t enabled) {
    (void)enabled;
    return 0;
}

int APS5_VABI sceImeSetText(const char16_t* text, uint32_t length) {
    std::lock_guard lock(g_imeMutex);
    if (!g_session) return ErrorNotOpened;
    if (!text) return ErrorInvalidAddress;
    Session& session = *g_session;
    std::u16string localText;
    if (!ReadGuestText(text, std::min<std::size_t>(length, session.param.max_text_length), &localText)) {
        return ErrorInvalidAddress;
    }
    if (!ValidText(localText.data(), localText.size(), (session.param.option & OptionMultiline) != 0)) {
        return ErrorInvalidText;
    }
    if (!SyncBuffers(session, localText)) return ErrorInvalidAddress;
    session.text = std::move(localText);
    ++session.revision;
    NormalizeCaret(session);
    RefreshProjectedAfterMutation(session);
    return 0;
}

int APS5_VABI sceImeSetTextGeometry(TextAreaMode mode, const TextGeometry* geometry) {
    (void)mode;
    std::lock_guard lock(g_imeMutex);
    if (!g_session) return ErrorNotOpened;
    if (!geometry) return ErrorInvalidAddress;
    return 0;
}

int APS5_VABI sceImeUpdate(EventHandler handler) {
    bool keyboardOpen;
    {
        std::lock_guard lock(g_keyboardMutex);
        keyboardOpen = !g_openKeyboards.empty();
    }
    if (!keyboardOpen) {
        std::lock_guard lock(g_imeMutex);
        if (!g_session) return ErrorNotOpened;
    }
    if (!handler) return ErrorInvalidHandler;
    for (;;) {
        ImeEvent event{};
        void* arg = nullptr;
        bool deliver = false;
        bool runFilter = false;
        ImeTextFilter filter = nullptr;
        std::u16string filterText;
        std::u16string filterOldText;
        std::uint32_t filterOldCaret = 0;
        std::uint32_t filterTentativeCaret = 0;
        std::uint32_t filterEditCaret = 0;
        std::uint32_t filterMaxLength = 0;
        bool filterMultiline = false;
        std::uint64_t sessionId = 0;
        std::uint64_t sessionRevision = 0;
        std::uint64_t sessionCommittedRevision = 0;
        PendingOneShotShift filterOneShotShift = PendingOneShotShift::None;
        std::uint64_t filterShiftEpoch = 0;
        {
            std::lock_guard lock(g_imeMutex);
            if (!g_session || g_session->param.handler != handler) return 0;
            if (!g_session->events.empty()) {
                event = g_session->events.front();
                g_session->events.pop_front();
                arg = g_session->param.arg;
                deliver = true;
            } else if (!g_session->hostInputs.empty()) {
                const PendingInput pending = std::move(g_session->hostInputs.front());
                g_session->hostInputs.pop_front();
                const EditOutcome outcome = Apply(*g_session, pending);
                if (outcome.invalidAddress) {
                    RefreshProjectedAfterMutation(*g_session);
                    return ErrorInvalidAddress;
                }
                if (outcome.deferred) {
                    runFilter = true;
                    filter = g_session->param.filter;
                    filterText = g_session->text;
                    filterOldText = outcome.deferred->oldText;
                    filterOldCaret = outcome.deferred->oldCaret;
                    if (g_session->filterDepth == 0) g_session->reportedCaret = filterOldCaret;
                    ++g_session->filterDepth;
                    filterEditCaret = g_session->caret;
                    MoveCaretOutOfCrLf(filterText, g_session->caret, filterText.size() < filterOldText.size() ? CaretMoveLeft : CaretMoveRight);
                    filterTentativeCaret = g_session->caret;
                    if (filterEditCaret < filterTentativeCaret)
                        g_session->joinedBreakRollbacks.push_back({filterOldText, filterOldCaret, {}});
                    filterMaxLength = g_session->param.max_text_length;
                    filterMultiline = (g_session->param.option & OptionMultiline) != 0;
                    sessionId = g_session->id;
                    sessionRevision = g_session->revision;
                    sessionCommittedRevision = g_session->committedRevision;
                    filterOneShotShift = pending.oneShotShift;
                    filterShiftEpoch = pending.shiftEpoch;
                } else {
                    RefreshProjectedAfterMutation(*g_session);
                }
            } else {
                return 0;
            }
        }
        if (runFilter) {
            std::u16string filtered;
            const bool accepted = RunTextFilter(filter, filterText, filterMaxLength, filterMultiline, &filtered);
            std::lock_guard lock(g_imeMutex);
            if (g_session && g_session->id == sessionId) {
                std::optional<std::uint32_t> rollbackCaret;
                if (g_session->committedRevision == sessionCommittedRevision) {
                    --g_session->filterDepth;
                    if (filterEditCaret < filterTentativeCaret) {
                        rollbackCaret = g_session->joinedBreakRollbacks.back().caret;
                        g_session->joinedBreakRollbacks.pop_back();
                    }
                }
                if (g_session->revision == sessionRevision && g_session->committedRevision == sessionCommittedRevision) {
                    if (!CommitFilteredEdit(*g_session, accepted ? &filtered : nullptr, filterOldText, filterOldCaret,
                                            filterTentativeCaret, filterEditCaret, rollbackCaret)) {
                        ReconcileOneShotShift(*g_session, filterOneShotShift, filterShiftEpoch, false);
                        RefreshProjectedAfterMutation(*g_session);
                        return ErrorInvalidAddress;
                    }
                    ReconcileOneShotShift(*g_session, filterOneShotShift, filterShiftEpoch, g_session->text != filterOldText);
                } else {
                    if (g_session->committedRevision == sessionCommittedRevision && g_session->text == filterText) {
                        g_session->text = filterOldText;
                        NormalizeCaret(*g_session);
                        ReconcileReportedCaret(*g_session);
                    }
                    const bool nestedCommit = g_session->revision == sessionRevision;
                    ReconcileOneShotShift(*g_session, filterOneShotShift, filterShiftEpoch,
                                          nestedCommit && g_session->text != filterOldText);
                }
                RefreshProjectedAfterMutation(*g_session);
            }
            continue;
        }
        if (!deliver) continue;
        handler(arg, &event);
    }
}

int APS5_VABI sceImeVshOpen(ImeVshContext** context, const ImeVshParameter* parameter, const char16_t* text) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeKeyboardUpdate(EventHandler handler) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshUpdate(ImeVshContext* context) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshUpdateContext(ImeVshContext* context, const char16_t* text, std::uint32_t caretIndex) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshClearPreedit(ImeVshContext* context) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshNotifySetText(ImeVshContext* context, const char16_t* text, std::uint32_t length) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshSetCaretGeometry(ImeVshContext* context, const ImeVshCaretGeometry* geometry) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshConfirmPreedit(ImeVshContext* context) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshSetCaretIndexInPreedit(ImeVshContext* context, std::int32_t index) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshSetPreeditGeometry(ImeVshContext* context, const ImeVshTextGeometry* geometry) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshSetSelectGeometry(ImeVshContext* context, const ImeVshTextGeometry* geometry) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshClose(ImeVshContext* context) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshGetPanelPositionAndForm(ImeVshContext* context, PositionAndForm* form) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeSetCandidateIndex(std::int32_t index) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeConfirmCandidate(std::int32_t index) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeDisableController(void) {
    std::lock_guard lock(g_imeMutex);
    if (!g_session) return ErrorNotOpened;
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeSetVoiceDictationEnabled(bool enabled) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeSetEditEventWithRemotePlayEnabled(bool enabled) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeForTestFunction(void) {
    return ErrorInternal;
}

int APS5_VABI sceImeVshInformConfirmdString2(ImeVshContext* context, const char16_t* text, std::int32_t firstParameter, std::int32_t secondParameter, std::int32_t thirdParameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshSetSelectionText(ImeVshContext* context, const char16_t* text, std::uint32_t length) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeCheckUpdateTextInfo(ImeEditText* info, std::uint8_t repair) {
    return CheckEditTextInfo(info, repair, __func__);
}

int APS5_VABI sceImeCheckRemoteEventParam(ImeEvent* event, std::uint8_t repair) {
    if (event == nullptr) NotImplemented_nid_no_patch(__func__);
    std::uint32_t eventId = 0;
    const bool copiedId = GuestCopyIn_nid_no_patch(&eventId, event, sizeof(eventId));
    if (!copiedId) NotImplemented_nid_no_patch(__func__);
    if (eventId != EventUpdateText) return 0;
    const auto address = reinterpret_cast<std::uintptr_t>(event);
    if (address > UINTPTR_MAX - offsetof(ImeEvent, param)) NotImplemented_nid_no_patch(__func__);
    return CheckEditTextInfo(reinterpret_cast<const ImeEditText*>(address + offsetof(ImeEvent, param)), repair, __func__);
}

int APS5_VABI sceImeKeyboardOpenInternal(std::int32_t userId, EventHandler handler, const KeyboardParam* param) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshSetParam(ImeVshContext* context, const ImeVshParameter* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshUpdateContext2(ImeVshContext* context, const char16_t* text, std::uint32_t caretIndex) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshSendTextInfo(ImeVshContext* context, const void* info, std::uint32_t size) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshInformConfirmdString(ImeVshContext* context, const char16_t* text, std::int32_t parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshNotifyCurrentTextInfo(ImeVshContext* context, const char16_t* text, std::int32_t caretIndex, std::int32_t preeditFirst, std::int32_t preeditSecond, std::int32_t selectionFirst, std::int32_t selectionSecond) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshNotifyCurrentTextInfoForReconvertText(ImeVshContext* context, const char16_t* text, std::int32_t caretIndex, std::int32_t preeditFirst, std::int32_t preeditSecond, std::int32_t selectionFirst, std::int32_t selectionSecond, std::int32_t option) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshNotifyDeleteText(ImeVshContext* context, const char16_t* text, std::int32_t length, std::int32_t parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshNotifyUpdateCaretText(ImeVshContext* context, const char16_t* text, std::int32_t length, std::int32_t parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshCheckAutoReConvertingPreeditText(ImeVshContext* context, const char16_t* text) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshSetPanelPosition(ImeVshContext* context, float x, float y, std::int32_t horizontalAlignment, std::int32_t verticalAlignment) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeVshNotifyPreeditMetaInfo(ImeVshContext* context, const ImePreeditMetaInfo* info) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeConfigSet(std::uint64_t unusedArgument, std::uint64_t configuration, std::uint32_t key, std::uint32_t value) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeConfigGet(std::uint64_t unusedArgument, std::uint64_t configuration, std::uint32_t key) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeDicGetWords(std::int32_t userId, std::uint64_t dictionary, ImeDictionaryWord* words) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeDicAddWord(std::int32_t userId, std::uint64_t dictionary, const ImeDictionaryWord* word) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeDicDeleteWord(std::int32_t userId, std::uint64_t dictionary, const ImeDictionaryWord* word) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeDicReplaceWord(std::int32_t userId, std::uint64_t dictionary, const ImeDictionaryWord* oldWord, const ImeDictionaryWord* newWord) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeDicDeleteLearnDics(std::int32_t userId) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceImeDicDeleteUserDics(std::int32_t userId) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}
int APS5_VABI FinalizeImeModule_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI InitializeImeModule_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

}

extern "C" {

int APS5_VABI libSceImeUnknown_NbbzN9GRg_plus_c_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("NbbzN9GRg+c", libSceImeUnknown_NbbzN9GRg_plus_c_nid_no_patch);

int APS5_VABI libSceImeUnknown_aChMGUoc7QI_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("aChMGUoc7QI", libSceImeUnknown_aChMGUoc7QI_nid_no_patch);

}
