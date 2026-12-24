#include "GuestSystemServiceOpenUrlFakes.hpp"
#include "prx/libSceSystemService/HostUrlPolicy.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

void Require(bool value) { if (!value) std::abort(); }

void CheckBusy() {
    FakeClock clock;
    OpenUrlGate gate(clock);
    CountingLauncher launcher;
    CountingConfirmation confirmation;
    confirmation.blocking = true;
    OpenUrlGateOutcome first = OpenUrlGateOutcome::Failed;
    std::thread active([&] { first = gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation); });
    confirmation.WaitUntilAsked(1);

    Require(gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Busy);
    Require(gate.Run(OpenUrlMode::Ask, "https://example.com/b", launcher, confirmation) == OpenUrlGateOutcome::Busy);
    Require(gate.Run(OpenUrlMode::Always, "https://example.com/c", launcher, confirmation) == OpenUrlGateOutcome::Busy);
    Require(confirmation.Count() == 1 && launcher.Count() == 0);
    Require(gate.Run(OpenUrlMode::Never, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Disabled);
    Require(gate.Run(OpenUrlMode::Ask, "psno://example.com", launcher, confirmation) == OpenUrlGateOutcome::Rejected);

    confirmation.Release();
    active.join();
    Require(first == OpenUrlGateOutcome::Launched);
    Require(confirmation.Count() == 1 && launcher.Count() == 1);
}

void CheckNever() {
    FakeClock clock;
    OpenUrlGate gate(clock);
    CountingLauncher launcher;
    CountingConfirmation confirmation;
    for (int index = 0; index < 1000; ++index)
        Require(gate.Run(OpenUrlMode::Never, "https://example.com/" + std::to_string(index), launcher, confirmation) == OpenUrlGateOutcome::Disabled);
    Require(confirmation.Count() == 0 && launcher.Count() == 0);
}

void CheckRateCap() {
    FakeClock clock;
    for (const OpenUrlMode mode : {OpenUrlMode::Ask, OpenUrlMode::Always}) {
        OpenUrlGate gate(clock);
        CountingLauncher launcher;
        CountingConfirmation confirmation;
        for (std::size_t index = 0; index < OPEN_URL_MAX_ATTEMPTS; ++index) {
            Require(gate.Run(mode, "https://example.com/" + std::to_string(index), launcher, confirmation) == OpenUrlGateOutcome::Launched);
            clock.Advance(std::chrono::seconds(1));
        }
        for (int index = 0; index < 1000; ++index)
            Require(gate.Run(mode, index % 2 == 0 ? "https://example.com/same" : "https://example.org/" + std::to_string(index), launcher, confirmation) ==
                    OpenUrlGateOutcome::Limited);
        Require(launcher.Count() == OPEN_URL_MAX_ATTEMPTS);
        Require(confirmation.Count() == (mode == OpenUrlMode::Ask ? OPEN_URL_MAX_ATTEMPTS : 0));

        clock.Advance(OPEN_URL_WINDOW - std::chrono::seconds(OPEN_URL_MAX_ATTEMPTS) - std::chrono::seconds(1));
        Require(gate.Run(mode, "https://example.com/late", launcher, confirmation) == OpenUrlGateOutcome::Limited);
        clock.Advance(std::chrono::seconds(1));
        Require(gate.Run(mode, "https://example.com/recovered", launcher, confirmation) == OpenUrlGateOutcome::Launched);
        Require(launcher.Count() == OPEN_URL_MAX_ATTEMPTS + 1);
        Require(gate.Run(mode, "https://example.com/again", launcher, confirmation) == OpenUrlGateOutcome::Limited);
        clock.Advance(std::chrono::seconds(1));
        Require(gate.Run(mode, "https://example.com/again", launcher, confirmation) == OpenUrlGateOutcome::Launched);
        Require(gate.Run(mode, "https://example.com/again2", launcher, confirmation) == OpenUrlGateOutcome::Limited);
        clock.Advance(OPEN_URL_WINDOW);
    }
}

void CheckRejectedAndFailedCount() {
    FakeClock clock;
    OpenUrlGate gate(clock);
    CountingLauncher launcher;
    CountingConfirmation confirmation;
    for (int index = 0; index < 50; ++index)
        Require(gate.Run(OpenUrlMode::Always, "https://u:p@example.com/", launcher, confirmation) == OpenUrlGateOutcome::Rejected);
    Require(launcher.Count() == 0);
    launcher.result = false;
    for (std::size_t index = 0; index < OPEN_URL_MAX_ATTEMPTS; ++index)
        Require(gate.Run(OpenUrlMode::Always, "https://example.com/", launcher, confirmation) == OpenUrlGateOutcome::Failed);
    Require(gate.Run(OpenUrlMode::Always, "https://example.com/", launcher, confirmation) == OpenUrlGateOutcome::Limited);
    Require(launcher.Count() == OPEN_URL_MAX_ATTEMPTS);
}

void CheckDeclineCooldown() {
    FakeClock clock;
    OpenUrlGate gate(clock);
    CountingLauncher launcher;
    CountingConfirmation confirmation;
    confirmation.answer = false;
    Require(gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Declined);
    for (int index = 0; index < 1000; ++index) {
        Require(gate.Run(OpenUrlMode::Ask, index % 2 == 0 ? "https://example.com/a" : "https://example.net/" + std::to_string(index), launcher, confirmation) ==
                OpenUrlGateOutcome::Suppressed);
    }
    Require(gate.Run(OpenUrlMode::Always, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Suppressed);
    Require(confirmation.Count() == 1 && launcher.Count() == 0);

    clock.Advance(OPEN_URL_DECLINE_COOLDOWN - std::chrono::seconds(1));
    Require(gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Suppressed);
    Require(confirmation.Count() == 1);
    clock.Advance(std::chrono::seconds(1));
    confirmation.answer = true;
    Require(gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Launched);
    Require(confirmation.Count() == 2 && launcher.Count() == 1);
    Require(gate.Run(OpenUrlMode::Ask, "https://example.com/b", launcher, confirmation) == OpenUrlGateOutcome::Launched);
}

void CheckUnavailableConfirmation() {
    FakeClock clock;
    OpenUrlGate gate(clock);
    CountingLauncher launcher;
    CountingConfirmation confirmation;
    confirmation.available = false;
    Require(gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Failed);
    Require(confirmation.Count() == 1 && launcher.Count() == 0);
    confirmation.available = true;
    Require(gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Launched);
    Require(confirmation.Count() == 2 && launcher.Count() == 1);
    confirmation.available = false;
    Require(gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Failed);
    Require(gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Limited);
    Require(confirmation.Count() == 3 && launcher.Count() == 1);
}

class AdvancingConfirmation final : public IUrlConfirmation {
public:
    AdvancingConfirmation(FakeClock& clock, std::chrono::seconds delay, bool answer)
        : clock(clock), delay(delay), answer(answer) {}

    UrlConfirmationAnswer Confirm(const std::string&) override {
        ++calls;
        clock.Advance(delay);
        return answer ? UrlConfirmationAnswer::Open : UrlConfirmationAnswer::Cancel;
    }

    FakeClock& clock;
    std::chrono::seconds delay;
    bool answer;
    std::size_t calls = 0;
};

void CheckPostDialogDeclineCooldown() {
    FakeClock clock;
    OpenUrlGate gate(clock);
    CountingLauncher launcher;
    AdvancingConfirmation confirmation(clock, OPEN_URL_DECLINE_COOLDOWN, false);

    Require(gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Declined);
    Require(confirmation.calls == 1 && launcher.Count() == 0);

    Require(gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Suppressed);
    Require(confirmation.calls == 1 && launcher.Count() == 0);

    clock.Advance(OPEN_URL_DECLINE_COOLDOWN - std::chrono::seconds(1));
    Require(gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Suppressed);
    Require(confirmation.calls == 1 && launcher.Count() == 0);

    clock.Advance(std::chrono::seconds(1));
    confirmation.delay = std::chrono::seconds(0);
    confirmation.answer = true;
    Require(gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Launched);
    Require(confirmation.calls == 2 && launcher.Count() == 1);

    FakeClock partialClock;
    OpenUrlGate partialGate(partialClock);
    CountingLauncher partialLauncher;
    const auto halfCooldown = OPEN_URL_DECLINE_COOLDOWN / 2;
    AdvancingConfirmation partialConfirmation(partialClock, halfCooldown, false);

    Require(partialGate.Run(OpenUrlMode::Ask, "https://example.com/a", partialLauncher, partialConfirmation) == OpenUrlGateOutcome::Declined);
    Require(partialConfirmation.calls == 1 && partialLauncher.Count() == 0);

    partialClock.Advance(halfCooldown);
    Require(partialGate.Run(OpenUrlMode::Ask, "https://example.com/a", partialLauncher, partialConfirmation) == OpenUrlGateOutcome::Suppressed);
    Require(partialConfirmation.calls == 1 && partialLauncher.Count() == 0);

    partialClock.Advance(OPEN_URL_DECLINE_COOLDOWN - halfCooldown - std::chrono::seconds(1));
    Require(partialGate.Run(OpenUrlMode::Ask, "https://example.com/a", partialLauncher, partialConfirmation) == OpenUrlGateOutcome::Suppressed);
    Require(partialConfirmation.calls == 1 && partialLauncher.Count() == 0);

    partialClock.Advance(std::chrono::seconds(1));
    partialConfirmation.delay = std::chrono::seconds(0);
    partialConfirmation.answer = true;
    Require(partialGate.Run(OpenUrlMode::Ask, "https://example.com/a", partialLauncher, partialConfirmation) == OpenUrlGateOutcome::Launched);
    Require(partialConfirmation.calls == 2 && partialLauncher.Count() == 1);
}

void CheckRepeatedCancel() {
    FakeClock clock;
    OpenUrlGate gate(clock);
    CountingLauncher launcher;
    CountingConfirmation confirmation;
    confirmation.answer = false;
    for (int round = 0; round < 5; ++round) {
        Require(gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Declined);
        Require(gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Suppressed);
        clock.Advance(OPEN_URL_DECLINE_COOLDOWN);
    }
    Require(confirmation.Count() == 5 && launcher.Count() == 0);
}

void CheckSuppressedDoesNotUseAttempts() {
    FakeClock clock;
    OpenUrlGate gate(clock);
    CountingLauncher launcher;
    CountingConfirmation confirmation;
    confirmation.answer = false;
    Require(gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Declined);
    clock.Advance(OPEN_URL_DECLINE_COOLDOWN - std::chrono::seconds(1));
    for (int index = 0; index < 10; ++index) Require(gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Suppressed);
    clock.Advance(std::chrono::seconds(1));
    confirmation.answer = true;
    for (std::size_t index = 0; index < OPEN_URL_MAX_ATTEMPTS; ++index)
        Require(gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Launched);
    Require(gate.Run(OpenUrlMode::Ask, "https://example.com/a", launcher, confirmation) == OpenUrlGateOutcome::Limited);
}

void CheckDocumentedValues() {
    Require(OPEN_URL_MAX_ATTEMPTS == 3);
    Require(OPEN_URL_WINDOW == std::chrono::seconds(60));
    Require(OPEN_URL_DECLINE_COOLDOWN == std::chrono::seconds(600));
}

}

int main() {
    CheckDocumentedValues();
    CheckBusy();
    CheckNever();
    CheckRateCap();
    CheckRejectedAndFailedCount();
    CheckDeclineCooldown();
    CheckUnavailableConfirmation();
    CheckPostDialogDeclineCooldown();
    CheckRepeatedCancel();
    CheckSuppressedDoesNotUseAttempts();
    return 0;
}
