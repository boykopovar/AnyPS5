#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/RecordingTurn.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

using AgcDriver::RecordingTurn;
using namespace std::chrono_literals;

constexpr RecordingTurn::Limits Patient{64, 10s, 20s};

void check(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("recording turn: " + what);
}

void Job(RecordingTurn& turn) {
    turn.Begin();
    turn.End();
}

template<typename TReady>
void Until(TReady&& ready, const std::string& what) {
    for (int wait = 0; wait < 10000; ++wait) {
        if (ready()) return;
        std::this_thread::sleep_for(1ms);
    }
    check(false, what + " did not happen within 10 s");
}

void FreeTurn() {
    RecordingTurn turn(Patient);
    turn.Await();
    Job(turn);
    Job(turn);
    const auto counts = turn.Totals();
    check(counts.turns == 1 && counts.jobs == 2 && counts.waits == 0, "two jobs in a row took " + std::to_string(counts.turns) + " turns");
    turn.Leave();
    turn.Await();
    check(turn.Totals().waits == 0, "the committer waited for a turn that was given back");
}

void HeldTurn(bool byCommitter) {
    RecordingTurn turn(Patient);
    Job(turn);
    std::atomic<bool> started{false}, passed{false};
    std::thread other([&] {
        started = true;
        if (byCommitter) turn.Await();
        else Job(turn);
        passed = true;
        turn.Leave();
    });
    Until([&] { return started.load(); }, "the start of the second thread");
    std::this_thread::sleep_for(30ms);
    const bool early = passed.load();
    Job(turn);
    turn.Leave();
    other.join();
    const std::string who = byCommitter ? "the committer" : "another side queue";
    check(!early, who + " recorded inside a held turn");
    const auto counts = turn.Totals();
    check(counts.expired == 0 && counts.turns == (byCommitter ? 1u : 2u), who + " behind a held turn: " + std::to_string(counts.turns) + " turns, " + std::to_string(counts.expired) + " taken back");
}

void IdleTurn() {
    RecordingTurn turn({64, 5ms, 20s});
    Job(turn);
    turn.Await();
    auto counts = turn.Totals();
    check(counts.expired == 1 && counts.waits == 1 && counts.waitedNs < 5000000000ull, "an idle turn was not taken back");
    Job(turn);
    counts = turn.Totals();
    check(counts.turns == 2, "a job after its turn was taken back did not take a new one");
    turn.Leave();
}

void BusyTurn() {
    RecordingTurn turn({64, 1ms, 60ms});
    turn.Begin();
    const auto start = std::chrono::steady_clock::now();
    std::thread committer([&] { turn.Await(); });
    committer.join();
    check(std::chrono::steady_clock::now() - start >= 55ms, "a turn was taken back while its job was being recorded");
    check(turn.Totals().expired == 1, "a job that never finishes recording kept the turn");
    turn.End();
    Job(turn);
    check(turn.Totals().turns == 2, "the job after an overlong one did not take a new turn");
    turn.Leave();
}

void FullTurn() {
    RecordingTurn turn({2, 10s, 20s});
    Job(turn);
    Job(turn);
    std::atomic<bool> passed{false};
    std::thread committer([&] {
        turn.Await();
        passed = true;
    });
    std::this_thread::sleep_for(30ms);
    const bool early = passed.load();
    Job(turn);
    const bool before = passed.load() || turn.Totals().waits == 1;
    committer.join();
    turn.Leave();
    const auto counts = turn.Totals();
    check(!early, "the committer passed a turn that was not full");
    check(before, "a full turn was taken again before the waiting committer passed");
    check(counts.full == 1 && counts.turns == 2 && counts.jobs == 3, "three jobs with room for two: " + std::to_string(counts.full) + " full, " + std::to_string(counts.turns) + " turns");
}

void NestedJob() {
    RecordingTurn turn({1, 10s, 20s});
    turn.Begin();
    turn.Begin();
    turn.Leave();
    turn.End();
    turn.End();
    const auto counts = turn.Totals();
    check(counts.turns == 1 && counts.jobs == 1, "a job recorded inside another took a turn of its own");
    turn.Leave();
    turn.Await();
    check(turn.Totals().waits == 0, "a nested job left the turn held");
}

void ManyThreads() {
    RecordingTurn turn({8, 200us, 5ms});
    std::atomic<int> inside{0}, worst{0}, jobs{0};
    std::atomic<bool> done{false};
    const auto side = [&] {
        for (int job = 0; job < 2000; ++job) {
            turn.Begin();
            const auto now = inside.fetch_add(1) + 1;
            auto seen = worst.load();
            while (now > seen && !worst.compare_exchange_weak(seen, now)) {}
            inside.fetch_sub(1);
            jobs.fetch_add(1);
            turn.End();
            if (job % 13 == 0) turn.Leave();
        }
        turn.Leave();
    };
    std::thread committer([&] { while (!done.load()) turn.Await(); });
    std::thread first(side), second(side), third(side);
    first.join();
    second.join();
    third.join();
    done = true;
    committer.join();
    check(jobs.load() == 6000, "jobs were lost");
    check(turn.Totals().expired != 0 || worst.load() == 1, std::to_string(worst.load()) + " side queues recorded in one turn");
    std::printf("recording turn: 6000 jobs of three queues in %llu turns, the committer waited %llu times\n", static_cast<unsigned long long>(turn.Totals().turns), static_cast<unsigned long long>(turn.Totals().waits));
}

}

int main() {
    try {
        FreeTurn();
        HeldTurn(true);
        HeldTurn(false);
        IdleTurn();
        BusyTurn();
        FullTurn();
        NestedJob();
        ManyThreads();
        std::puts("recording turn tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
