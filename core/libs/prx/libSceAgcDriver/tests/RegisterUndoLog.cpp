#include "prx/libSceAgcDriver/Execution/include/QueueState.hpp"

#include <cstdio>
#include <thread>

using AgcDriver::RegisterUndoLog;
using AgcDriver::Registers;

namespace {

int failures = 0;

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
}

void UndoRestoresWrites() {
    Registers shader, context, userConfig;
    context.insert_or_assign(4u, 1u);
    RegisterUndoLog log;
    log.Track(&shader, &context, &userConfig);
    Expect(RegisterUndoLog::Current() == nullptr, "no log is current before one is set");
    RegisterUndoLog::SetActive(&log);
    Expect(RegisterUndoLog::Current() == &log, "the set log is current on its thread");
    const auto start = log.Position();
    context.insert_or_assign(4u, 2u);
    context.insert_or_assign(8u, 3u);
    shader.erase(12u);
    Expect(log.Position() == start + 2u, "two register changes are logged");
    log.Undo(start);
    Expect(context.at(4u) == 1u, "undo restores the old value");
    Expect(!context.contains(8u), "undo removes an added register");
    Expect(log.Position() == start + 2u, "undo leaves the log entries");
    log.Redo(start);
    Expect(context.at(4u) == 2u && context.at(8u) == 3u, "redo applies the writes again");
    RegisterUndoLog::SetActive(nullptr);
    Expect(RegisterUndoLog::Current() == nullptr, "no log is current after it is cleared");
    context.insert_or_assign(4u, 5u);
    Expect(log.Position() == start + 2u, "a write after the log is cleared is not logged");
}

void WholeChangeIsNoted() {
    Registers shader, context, userConfig, other;
    other.insert_or_assign(1u, 1u);
    RegisterUndoLog log;
    log.Track(&shader, &context, &userConfig);
    RegisterUndoLog::SetActive(&log);
    context = other;
    Expect(log.WholeChanged(), "assigning a tracked set is a whole change");
    RegisterUndoLog::SetActive(nullptr);
}

void OtherThreadsDoNotLog() {
    Registers shader, context, userConfig;
    RegisterUndoLog log;
    log.Track(&shader, &context, &userConfig);
    RegisterUndoLog::SetActive(&log);
    const auto start = log.Position();
    bool sawLog = true;
    std::thread other([&] {
        sawLog = RegisterUndoLog::Current() != nullptr;
        Registers local;
        local.insert_or_assign(1u, 1u);
    });
    other.join();
    Expect(!sawLog, "another thread sees no current log");
    context.insert_or_assign(16u, 7u);
    Expect(log.Position() == start + 1u, "the owning thread still logs while another thread ran");
    RegisterUndoLog::SetActive(&log);
    RegisterUndoLog::SetActive(nullptr);
    RegisterUndoLog::SetActive(nullptr);
    Expect(RegisterUndoLog::Current() == nullptr, "setting the same log twice and clearing twice leaves no current log");
    RegisterUndoLog::SetActive(&log);
    Expect(RegisterUndoLog::Current() == &log, "a log set again after repeated clears is current");
    RegisterUndoLog::SetActive(nullptr);
}

}

int main() {
    UndoRestoresWrites();
    WholeChangeIsNoted();
    OtherThreadsDoNotLog();
    if (failures != 0) return 1;
    std::puts("register undo log tests passed");
    return 0;
}
