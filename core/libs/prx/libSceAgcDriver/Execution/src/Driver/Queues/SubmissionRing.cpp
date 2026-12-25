#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/SubmissionRing.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libc/include/FailureReport.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

#ifdef __APPLE__
extern "C" void Aps5RunOnMainThread_nid_no_patch(void (*function)(void*), void* context);
#endif

namespace AgcDriver::DriverDetail {

namespace {

constexpr std::size_t DefaultKeptWords = 512;
constexpr std::size_t MaximumKeptWords = 65536;
constexpr std::size_t MaximumRingWords = std::size_t{1} << 22u;
constexpr int StalePeriods = 4;
constexpr std::size_t MaximumCapacity = 4096;
constexpr std::size_t MaximumStallSeconds = 86400;
constexpr std::size_t MaximumOrderHoldMicroseconds = 1000000;
constexpr std::size_t PayloadWordsShown = 8;

std::chrono::steady_clock::time_point realStallClock() { return std::chrono::steady_clock::now(); }

std::atomic<StallClock> stallClock{realStallClock};
std::atomic<StallPresenter> stallPresenter{ShowStallPrompt};
std::atomic<bool> stallPromptOpen{false};
constexpr int StallQuitExitCode = 124;
constexpr int MaxStallPrompts = 3;

StallChoice askOnMainThread(StallPresenter presenter, const char* message) {
#ifdef __APPLE__
    struct Call {
        StallPresenter presenter;
        const char* message;
        StallChoice choice = StallChoice::Unavailable;
        std::exception_ptr error;
    } call{presenter, message};
    Aps5RunOnMainThread_nid_no_patch([](void* context) {
        auto& call = *static_cast<Call*>(context);
        try {
            call.choice = call.presenter(call.message);
        } catch (...) {
            call.error = std::current_exception();
        }
    }, &call);
    if (call.error) std::rethrow_exception(call.error);
    return call.choice;
#else
    return presenter(message);
#endif
}

struct Entry {
    std::uint64_t tenthsOfMs = 0;
    std::uint64_t serial = 0;
    std::uint64_t guest = 0;
    std::size_t dwords = 0;
    std::size_t kept = 0;
    bool rewindTail = false;
    const std::uint32_t* words = nullptr;
};

struct Ring {
    std::mutex mutex;
    std::once_flag allocated;
    std::atomic<std::uint64_t> recorded{0};
    std::unique_ptr<Entry[]> entries;
    std::unique_ptr<std::uint32_t[]> words;
    std::atomic<std::uint64_t> workSerial{0};
    std::atomic<std::uint64_t> workOffset{0};
    std::atomic<std::uint64_t> workPackets{0};
    std::atomic<bool> working{false};
};

void reportFailure() noexcept;

struct Rings {
    std::array<Ring, SubmissionQueueEnd> queues;
};

Rings& rings() {
    static auto* value = new Rings;
    return *value;
}

struct Registration {
    Registration() { LibcRegisterFailureReport_nid_no_patch(reportFailure); }
    ~Registration() { LibcUnregisterFailureReport_nid_no_patch(reportFailure); }
    Registration(const Registration&) = delete;
    Registration& operator=(const Registration&) = delete;
};

std::size_t environmentCount(const char* name, std::size_t fallback, std::size_t maximum, const char* reason) {
    const char* text = std::getenv(name);
    if (text == nullptr) return fallback;
    const auto* end = text + std::strlen(text);
    std::size_t value = 0;
    const auto [last, error] = std::from_chars(text, end, value);
    require(error == std::errc{} && last == end && value <= maximum, reason);
    return value;
}

std::size_t keptWords() {
    static const std::size_t value = [] {
        const auto words = environmentCount("APS5_PM4_RING_WORDS", DefaultKeptWords, MaximumKeptWords, "APS5_PM4_RING_WORDS must be a number of dwords from 1 to 65536");
        require(words != 0, "APS5_PM4_RING_WORDS must be a number of dwords from 1 to 65536");
        require(SubmissionRingCapacity() * words <= MaximumRingWords, "APS5_PM4_RING times APS5_PM4_RING_WORDS must not exceed 4194304 dwords per queue");
        return words;
    }();
    return value;
}

bool writeLine(const char* text, std::size_t length) {
#ifdef _WIN32
    const HANDLE handle = GetStdHandle(STD_ERROR_HANDLE);
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    return WriteFile(handle, text, static_cast<DWORD>(length), &written, nullptr) != 0 && written == length;
#else
    while (length != 0) {
        const auto written = ::write(2, text, length);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) return false;
        text += written;
        length -= static_cast<std::size_t>(written);
    }
    return true;
#endif
}

class Line {
public:
    void Add(const char* format, ...) {
        if (length >= sizeof(text) - 2) return;
        va_list arguments;
        va_start(arguments, format);
        const int added = std::vsnprintf(text + length, sizeof(text) - 1 - length, format, arguments);
        va_end(arguments);
        if (added > 0) length = std::min(length + static_cast<std::size_t>(added), sizeof(text) - 2);
    }

    bool Write() {
        text[length] = '\n';
        const bool written = writeLine(text, length + 1);
        length = 0;
        return written;
    }

private:
    char text[512];
    std::size_t length = 0;
};

void addName(Line& line, std::uint32_t header) {
    const auto name = Pm4::KnownName(header);
    if (name.empty()) line.Add("UNKNOWN_0x%02x", static_cast<unsigned>((header >> 8u) & 0xffu));
    else line.Add("%.*s", static_cast<int>(name.size()), name.data());
}

bool writePackets(const Entry& entry, Line& line) {
    bool written = true;
    for (std::size_t cursor = 0; cursor < entry.kept;) {
        const auto header = entry.words[cursor];
        line.Add("[pm4 ring]   +0x%04zx ", cursor);
        if (Pm4::FillerPacket(header)) {
            std::size_t run = 1;
            while (cursor + run < entry.kept && Pm4::FillerPacket(entry.words[cursor + run])) ++run;
            addName(line, header);
            line.Add(" x%zu", run);
            written = line.Write() && written;
            cursor += run;
            continue;
        }
        if ((header >> 30u) != 3u) {
            line.Add("not a type-3 header:");
            for (std::size_t i = 0; i <= PayloadWordsShown && cursor + i < entry.kept; ++i) line.Add(" %08x", entry.words[cursor + i]);
            written = line.Write() && written;
            break;
        }
        const auto words = Pm4::PacketWords(header);
        const auto shown = std::min(words, PayloadWordsShown + 1);
        addName(line, header);
        for (std::size_t i = 1; i < shown && cursor + i < entry.kept; ++i) line.Add(" %08x", entry.words[cursor + i]);
        if (cursor + shown > entry.kept) line.Add(" (cut)");
        else if (words > shown) line.Add(" (+%zu dwords)", words - shown);
        written = line.Write() && written;
        cursor += words;
    }
    return written;
}

bool dump(std::string_view reason, bool failing, std::string_view detail = {}) {
    const auto capacity = SubmissionRingCapacity();
    const auto label = static_cast<int>(std::min<std::size_t>(reason.size(), 200));
    Line line;
    if (capacity == 0) {
        line.Add("[pm4 ring] %.*s: disabled (APS5_PM4_RING=0)", label, reason.data());
        return line.Write();
    }
    auto& state = rings();
    std::size_t used = 0;
    for (const auto& ring : state.queues) used += ring.recorded.load(std::memory_order_acquire) != 0 ? 1 : 0;
    if (used == 0) {
        line.Add("[pm4 ring] %.*s: no submissions recorded", label, reason.data());
        return line.Write();
    }
    line.Add("[pm4 ring] %.*s: %zu queue(s), up to %zu submissions each, oldest first", label, reason.data(), used, capacity);
    bool written = line.Write();
    {
        const auto tenthsOfMs = static_cast<std::uint64_t>(std::max(TraceMs(), 0.0) * 10.0 + 0.5);
        line.Add("[pm4 ring] dumped at t=%llu.%llu ms%s%.*s", static_cast<unsigned long long>(tenthsOfMs / 10), static_cast<unsigned long long>(tenthsOfMs % 10), detail.empty() ? "" : "; ",
                 static_cast<int>(std::min<std::size_t>(detail.size(), 200)), detail.data());
        written = line.Write() && written;
    }
    std::array<UnacceptedSubmit, MaximumUnacceptedSubmits> unaccepted;
    const auto waiting = UnacceptedSubmits(unaccepted);
    for (std::size_t index = 0; index < waiting; ++index) {
        char text[200];
        DescribeUnacceptedSubmit(unaccepted[index], text);
        line.Add("[pm4 ring] %s", text);
        written = line.Write() && written;
    }
    if (waiting == 0) {
        line.Add("[pm4 ring] %s", NoUnacceptedSubmitText);
        written = line.Write() && written;
    }
    for (std::size_t queue = 0; queue < state.queues.size(); ++queue) {
        auto& ring = state.queues[queue];
        if (ring.recorded.load(std::memory_order_acquire) == 0) continue;
        std::unique_lock lock(ring.mutex, std::defer_lock);
        if (failing) {
            for (int attempt = 0; attempt < 100 && !lock.try_lock(); ++attempt) std::this_thread::yield();
        } else {
            lock.lock();
        }
        const auto recorded = ring.recorded.load(std::memory_order_acquire);
        if (!lock.owns_lock()) {
            line.Add("[pm4 ring] queue 0x%zx: %llu submissions recorded, ring busy", queue, static_cast<unsigned long long>(recorded));
            written = line.Write() && written;
            continue;
        }
        const auto first = recorded > capacity ? recorded - capacity : 0;
        std::vector<Entry> copied;
        if (!failing) {
            copied.reserve(static_cast<std::size_t>(recorded - first));
            for (auto ordinal = first; ordinal < recorded; ++ordinal) copied.push_back(ring.entries[ordinal % capacity]);
            lock.unlock();
        }
        line.Add("[pm4 ring] queue 0x%zx: %llu submissions recorded, last %llu kept", queue, static_cast<unsigned long long>(recorded), static_cast<unsigned long long>(recorded - first));
        written = line.Write() && written;
        if (const auto packets = ring.workPackets.load(std::memory_order_acquire); packets != 0) {
            line.Add("[pm4 ring] queue 0x%zx worker: %s serial %llu at +0x%04llx, %llu packets started on this queue", queue, ring.working.load(std::memory_order_acquire) ? "inside" : "finished",
                     static_cast<unsigned long long>(ring.workSerial.load(std::memory_order_acquire)), static_cast<unsigned long long>(ring.workOffset.load(std::memory_order_acquire)), static_cast<unsigned long long>(packets));
            written = line.Write() && written;
        }
        for (auto ordinal = first; ordinal < recorded; ++ordinal) {
            const auto& entry = failing ? ring.entries[ordinal % capacity] : copied[static_cast<std::size_t>(ordinal - first)];
            line.Add("[pm4 ring] queue 0x%zx #%llu serial %llu t=%llu.%llu ms: %zu dwords from 0x%llx%s, first %zu kept", queue, static_cast<unsigned long long>(ordinal + 1), static_cast<unsigned long long>(entry.serial),
                     static_cast<unsigned long long>(entry.tenthsOfMs / 10), static_cast<unsigned long long>(entry.tenthsOfMs % 10),
                     entry.dwords, static_cast<unsigned long long>(entry.guest), entry.rewindTail ? " (rewind tail)" : "", entry.kept);
            written = line.Write() && written;
            written = writePackets(entry, line) && written;
        }
    }
    return written;
}

struct OpenSubmit {
    std::atomic<std::uint32_t> state{0};
    std::atomic<std::uint32_t> queue{0};
    std::atomic<std::uint64_t> dwords{0};
    std::atomic<SubmitStage> stage{SubmitStage::Reading};
    std::atomic<std::int64_t> enteredNs{0};
    std::atomic<std::int64_t> stageNs{0};
};

constexpr std::uint32_t SubmitFree = 0;
constexpr std::uint32_t SubmitFilling = 1;
constexpr std::uint32_t SubmitOpen = 2;

std::array<OpenSubmit, MaximumUnacceptedSubmits> openSubmits;

std::int64_t steadyNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

const char* stageText(SubmitStage stage) {
    switch (stage) {
        case SubmitStage::Reading: return "reading its commands";
        case SubmitStage::FlipRoom: return "waiting for flip room";
        case SubmitStage::FlipHold: return "held behind earlier flips";
        case SubmitStage::ShaderPreparation: return "waiting for shader preparation";
        case SubmitStage::Accepting: return "waiting for the submission lock";
    }
    return "in an unknown stage";
}

void reportFailure() noexcept {
    try {
        dump("failure report", true);
    } catch (...) {
        static constexpr char text[] = "[pm4 ring] failure report: dump failed\n";
        writeLine(text, sizeof(text) - 1);
    }
}

}

std::size_t SubmissionRingCapacity() {
    static const std::size_t value = environmentCount("APS5_PM4_RING", 16, MaximumCapacity, "APS5_PM4_RING must be a number of submissions from 0 to 4096");
    return value;
}

std::chrono::seconds StallWatchdogPeriod() {
    static const std::chrono::seconds value(environmentCount("APS5_STALL_WATCHDOG_SECS", 0, MaximumStallSeconds, "APS5_STALL_WATCHDOG_SECS must be a number of seconds from 0 to 86400"));
    return value;
}

std::chrono::microseconds OrderHoldWait() {
    static const std::chrono::microseconds value = [] {
        constexpr auto reason = "APS5_ORDER_HOLD_WAIT_US must be a number of microseconds from 1 to 1000000";
        const auto microseconds = environmentCount("APS5_ORDER_HOLD_WAIT_US", 200, MaximumOrderHoldMicroseconds, reason);
        require(microseconds != 0, reason);
        return std::chrono::microseconds(microseconds);
    }();
    return value;
}

void SetStallClock(StallClock clock) {
    stallClock.store(clock != nullptr ? clock : realStallClock);
}

void SetStallPresenter(StallPresenter presenter) {
    stallPresenter.store(presenter != nullptr ? presenter : ShowStallPrompt);
}

bool StallPromptEnabled() {
    static const bool value = [] {
        const char* text = std::getenv("ANYPS5_STALL_PROMPT");
        if (text == nullptr || std::strcmp(text, "0") == 0) return false;
        require(std::strcmp(text, "1") == 0, "ANYPS5_STALL_PROMPT must be 0 or 1");
        return true;
    }();
    return value;
}

bool ReadSubmissionRingSettings() {
    StallWatchdogPeriod();
    OrderHoldWait();
    StallPromptEnabled();
    if (SubmissionRingCapacity() == 0) return false;
    keptWords();
    return true;
}

void PrepareSubmissionRing(std::uint32_t queue) {
    const auto capacity = SubmissionRingCapacity();
    require(capacity != 0, "the PM4 ring is disabled");
    require(queue < SubmissionQueueEnd, "PM4 ring queue out of range");
    static const Registration registration;
    auto& ring = rings().queues[queue];
    std::call_once(ring.allocated, [&] {
        const auto kept = keptWords();
        ring.words = std::make_unique<std::uint32_t[]>(capacity * kept);
        ring.entries = std::make_unique<Entry[]>(capacity);
        for (std::size_t index = 0; index < capacity; ++index) ring.entries[index].words = ring.words.get() + index * kept;
    });
}

void RecordSubmission(std::uint32_t queue, std::uint64_t serial, std::span<const std::uint32_t> commands, const void* guest, bool rewindTail) {
    const auto capacity = SubmissionRingCapacity();
    require(capacity != 0, "the PM4 ring is disabled");
    require(queue < SubmissionQueueEnd, "PM4 ring queue out of range");
    auto& ring = rings().queues[queue];
    require(ring.entries != nullptr, "PM4 ring recorded before it was prepared");
    const auto tenthsOfMs = static_cast<std::uint64_t>(std::max(TraceMs(), 0.0) * 10.0 + 0.5);
    std::lock_guard lock(ring.mutex);
    const auto recorded = ring.recorded.load(std::memory_order_relaxed);
    auto& entry = ring.entries[recorded % capacity];
    entry.tenthsOfMs = tenthsOfMs;
    entry.serial = serial;
    entry.guest = reinterpret_cast<std::uintptr_t>(guest);
    entry.dwords = commands.size();
    entry.kept = std::min(commands.size(), keptWords());
    entry.rewindTail = rewindTail;
    std::copy_n(commands.begin(), entry.kept, ring.words.get() + (recorded % capacity) * keptWords());
    ring.recorded.store(recorded + 1, std::memory_order_release);
}

SubmitCall::SubmitCall(std::uint32_t queue, std::size_t dwords) {
    for (std::size_t index = 0; index < openSubmits.size(); ++index) {
        auto& entry = openSubmits[index];
        auto expected = SubmitFree;
        if (!entry.state.compare_exchange_strong(expected, SubmitFilling, std::memory_order_acq_rel)) continue;
        const auto now = steadyNs();
        entry.queue.store(queue, std::memory_order_relaxed);
        entry.dwords.store(dwords, std::memory_order_relaxed);
        entry.stage.store(SubmitStage::Reading, std::memory_order_relaxed);
        entry.enteredNs.store(now, std::memory_order_relaxed);
        entry.stageNs.store(now, std::memory_order_relaxed);
        entry.state.store(SubmitOpen, std::memory_order_release);
        slot = static_cast<int>(index);
        return;
    }
}

void SubmitCall::Enter(SubmitStage stage) {
    if (slot < 0) return;
    auto& entry = openSubmits[static_cast<std::size_t>(slot)];
    entry.stageNs.store(steadyNs(), std::memory_order_relaxed);
    entry.stage.store(stage, std::memory_order_release);
}

void SubmitCall::Accepted() {
    if (slot < 0) return;
    openSubmits[static_cast<std::size_t>(slot)].state.store(SubmitFree, std::memory_order_release);
    slot = -1;
}

std::size_t UnacceptedSubmits(std::span<UnacceptedSubmit> out) {
    const auto now = steadyNs();
    std::size_t count = 0;
    for (const auto& entry : openSubmits) {
        if (count == out.size()) break;
        if (entry.state.load(std::memory_order_acquire) != SubmitOpen) continue;
        UnacceptedSubmit submit{};
        submit.queue = entry.queue.load(std::memory_order_relaxed);
        submit.dwords = static_cast<std::size_t>(entry.dwords.load(std::memory_order_relaxed));
        submit.stage = entry.stage.load(std::memory_order_acquire);
        submit.stageTenthsOfMs = static_cast<std::uint64_t>(std::max<std::int64_t>(now - entry.stageNs.load(std::memory_order_relaxed), 0)) / 100000u;
        submit.callTenthsOfMs = static_cast<std::uint64_t>(std::max<std::int64_t>(now - entry.enteredNs.load(std::memory_order_relaxed), 0)) / 100000u;
        if (entry.state.load(std::memory_order_acquire) != SubmitOpen) continue;
        out[count++] = submit;
    }
    return count;
}

void DescribeUnacceptedSubmit(const UnacceptedSubmit& submit, std::span<char> text) {
    if (text.empty()) return;
    std::snprintf(text.data(), text.size(), "submit call not yet accepted: queue 0x%x, %zu dwords, %s for %llu.%llu ms (entered %llu.%llu ms ago)", submit.queue, submit.dwords, stageText(submit.stage),
                  static_cast<unsigned long long>(submit.stageTenthsOfMs / 10), static_cast<unsigned long long>(submit.stageTenthsOfMs % 10), static_cast<unsigned long long>(submit.callTenthsOfMs / 10),
                  static_cast<unsigned long long>(submit.callTenthsOfMs % 10));
}

void DumpSubmissionRings(std::string_view reason, std::string_view detail) {
    require(dump(reason, false, detail), "cannot write the PM4 ring dump to stderr");
}

void NoteWorkerPacket(std::uint32_t queue, std::uint64_t serial, std::size_t offset) noexcept {
    if (queue >= SubmissionQueueEnd) return;
    auto& ring = rings().queues[queue];
    ring.workSerial.store(serial, std::memory_order_relaxed);
    ring.workOffset.store(offset, std::memory_order_relaxed);
    ring.working.store(true, std::memory_order_relaxed);
    ring.workPackets.store(ring.workPackets.load(std::memory_order_relaxed) + 1, std::memory_order_release);
}

void NoteWorkerIdle(std::uint32_t queue) noexcept {
    if (queue >= SubmissionQueueEnd) return;
    rings().queues[queue].working.store(false, std::memory_order_release);
}

void StallWatch::Check(const char* waiter, std::uint64_t value, std::unique_lock<std::mutex>* held) {
    if (finished) return;
    const auto period = StallWatchdogPeriod();
    if (period.count() == 0) return;
    const auto now = stallClock.load()();
    if (began == std::chrono::steady_clock::time_point{}) began = now;
    if (progressed && !staleDumped && !dumped && now - began >= period * StalePeriods) {
        staleDumped = true;
        char reason[224];
        std::snprintf(reason, sizeof(reason), "queue 0x%x %s 0x%llx is still waiting after %lld s although other packets keep resetting its watchdog (APS5_STALL_WATCHDOG_SECS)", queue, waiter, static_cast<unsigned long long>(value),
                      static_cast<long long>(std::chrono::duration_cast<std::chrono::seconds>(now - began).count()));
        char detail[128];
        std::snprintf(detail, sizeof(detail), "this wait began %lld ms ago and last saw progress %lld ms ago", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(now - began).count()),
                      static_cast<long long>(since == std::chrono::steady_clock::time_point{} ? 0 : std::chrono::duration_cast<std::chrono::milliseconds>(now - since).count()));
        DumpSubmissionRings(reason, detail);
    }
    if (since == std::chrono::steady_clock::time_point{}) {
        since = now;
        return;
    }
    if (now - since < period) return;
    char reason[192];
    std::snprintf(reason, sizeof(reason), "queue 0x%x %s 0x%llx has not progressed for %lld s (APS5_STALL_WATCHDOG_SECS)", queue, waiter, static_cast<unsigned long long>(value), static_cast<long long>(period.count()));
    if (!dumped) {
        dumped = true;
        char detail[96];
        std::snprintf(detail, sizeof(detail), "this wait began %lld ms ago", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(now - began).count()));
        DumpSubmissionRings(reason, detail);
    }
    if (!StallPromptEnabled()) {
        finished = true;
        return;
    }
    char message[320];
    std::snprintf(message, sizeof(message), "This title has not made progress for %lld seconds (queue 0x%x %s 0x%llx).\n\nWait keeps it running. Quit stops it; the submission rings are on stderr.", static_cast<long long>(period.count()), queue, waiter, static_cast<unsigned long long>(value));
    if (stallPromptOpen.exchange(true)) return;
    if (held != nullptr) held->unlock();
    const auto choice = askOnMainThread(stallPresenter.load(), message);
    stallPromptOpen.store(false);
    switch (choice) {
        case StallChoice::Wait:
            if (held != nullptr) held->lock();
            if (++prompts == MaxStallPrompts) finished = true;
            since = stallClock.load()();
            return;
        case StallChoice::Quit:
            std::fprintf(stderr, "[stall prompt] quit at a stalled wait; exit code %d (ANYPS5_STALL_PROMPT)\n", StallQuitExitCode);
            std::fflush(stderr);
            LibcTerminate_nid_no_patch(StallQuitExitCode);
        case StallChoice::Unavailable:
            if (held != nullptr) held->lock();
            std::fputs("[stall prompt] no message box is available; the rings are printed only\n", stderr);
            finished = true;
            return;
    }
}

}
