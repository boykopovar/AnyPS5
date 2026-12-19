#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/SubmissionRoom.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {

using AgcDriver::DriverDetail::SubmissionRoom;
using AgcDriver::DriverDetail::SubmissionRoomWait;

constexpr std::uint64_t Ahead = 12;
constexpr std::uint64_t AheadAll = 36;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", message);
    std::exit(1);
}

void CheckOneTimeoutPerSerial() {
    SubmissionRoom room;
    Require(!room.GraphicsFull(Ahead, 12, 1), "the graphics limit held the title before queue 0 was twelve submissions behind");
    Require(room.GraphicsFull(Ahead, 13, 1), "the graphics limit did not hold the title twelve submissions past queue 0's oldest");
    room.graphicsExpired = 1;
    Require(!room.GraphicsFull(Ahead, 13, 1), "the graphics limit held the title again on the submission it timed out on");
    Require(!room.AnyFull(AheadAll, 37, 1, 1), "the all-queue limit held the title on the submission the graphics limit timed out on");

    SubmissionRoom other;
    other.anyExpired = 1;
    Require(!other.GraphicsFull(Ahead, 40, 1), "the graphics limit held the title on the submission the all-queue limit timed out on");
}

void CheckLaterSerialsStillHeld() {
    SubmissionRoom room;
    room.graphicsExpired = 1;
    Require(room.GraphicsFull(Ahead, 14, 2), "a later unfinished graphics submission was exempt after the first timed out");
    Require(room.AnyFull(AheadAll, 38, 2, 2), "a later unfinished submission was exempt from the all-queue limit after the first timed out");
    Require(!room.AnyFull(AheadAll, 37, 2, 1), "the all-queue limit held the title on the exempt oldest submission");
}

void CheckDisabledLimits() {
    SubmissionRoom room;
    Require(!room.GraphicsFull(0, 100, 1), "a zero graphics limit held the title");
    Require(!room.AnyFull(0, 100, 1, 1), "a zero all-queue limit held the title");
    Require(room.AnyFull(AheadAll, 100, 1, 1), "the all-queue limit was off while the graphics limit was on");
    Require(!room.AnyFull(AheadAll, 100, 0, 1), "the all-queue limit held the title with no graphics work left");
    Require(!room.GraphicsFull(Ahead, 100, 0), "the graphics limit held the title with no graphics work left");
}

void CheckTimeoutRestartsForNewBlocker() {
    const auto start = SubmissionRoomWait::Clock::time_point{};
    const auto second = SubmissionRoomWait::Timeout;
    SubmissionRoomWait wait(1, 0, start);
    Require(!wait.Expired(1, 0, start + second / 2), "the wait expired before the oldest submission held the title for the timeout");
    Require(!wait.Expired(2, 0, start + second - std::chrono::milliseconds(1)), "the wait did not restart when the oldest submission finished and the next one became oldest");
    Require(wait.graphics == 2, "the wait did not follow the new oldest submission");
    Require(!wait.Expired(2, 0, start + second), "a submission that became oldest just before the deadline inherited the earlier submission's timeout");
    Require(wait.Expired(2, 0, start + second * 2), "the new oldest submission did not time out after holding the title for the full timeout");

    SubmissionRoomWait both(1, 1, start);
    Require(!both.Expired(1, 2, start + second - std::chrono::milliseconds(1)), "the wait did not restart when only the all-queue blocker changed");
    Require(both.Expired(1, 2, start + second * 2), "the wait did not expire for both blockers after the full timeout");
}

}

int main() {
    CheckOneTimeoutPerSerial();
    CheckLaterSerialsStillHeld();
    CheckDisabledLimits();
    CheckTimeoutRestartsForNewBlocker();
    std::puts("a submission that timed out under one submission limit holds the title under neither, later submissions stay limited, and a timeout belongs to the submission that held the title for all of it");
    return 0;
}
