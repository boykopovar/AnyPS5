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
    Require(!room.AnyFull(AheadAll, 37, 1), "the all-queue limit held the title on the submission the graphics limit timed out on");

    SubmissionRoom other;
    other.anyExpired = 1;
    Require(!other.GraphicsFull(Ahead, 40, 1), "the graphics limit held the title on the submission the all-queue limit timed out on");
}

void CheckLaterSerialsStillHeld() {
    SubmissionRoom room;
    room.graphicsExpired = 1;
    Require(room.GraphicsFull(Ahead, 14, 2), "a later unfinished graphics submission was exempt after the first timed out");
    Require(room.AnyFull(AheadAll, 38, 2), "a later unfinished submission was exempt from the all-queue limit after the first timed out");
    Require(!room.AnyFull(AheadAll, 37, 1), "the all-queue limit held the title on the exempt oldest submission");
}

void CheckDisabledLimits() {
    SubmissionRoom room;
    Require(!room.GraphicsFull(0, 100, 1), "a zero graphics limit held the title");
    Require(!room.AnyFull(0, 100, 1), "a zero all-queue limit held the title");
    Require(room.AnyFull(AheadAll, 100, 1), "the all-queue limit was off while the graphics limit was on");
    Require(!room.AnyFull(AheadAll, 36, 1), "the all-queue limit held the title before the oldest unfinished submission was thirty-six behind");
    Require(!room.GraphicsFull(Ahead, 100, 0), "the graphics limit held the title with no graphics work left");
}

void CheckComputeBehindWithGraphicsIdle() {
    SubmissionRoom room;
    Require(!room.GraphicsFull(Ahead, 100, 0), "the graphics limit held the title with queue 0 idle");
    Require(room.AnyFull(AheadAll, 100, 1), "the all-queue limit let the title run ahead of an unfinished compute submission while queue 0 was idle");
}

void CheckTimeoutRestartsForNewBlocker() {
    const auto start = SubmissionRoomWait::Clock::time_point{};
    const auto second = SubmissionRoomWait::Timeout;
    SubmissionRoom room;
    SubmissionRoomWait wait(1, 0, start);
    wait.Expire(room, 1, 0, start + second / 2);
    Require(room.graphicsExpired == 0, "the wait expired before the oldest submission held the title for the timeout");
    wait.Expire(room, 2, 0, start + second - std::chrono::milliseconds(1));
    Require(room.graphicsExpired == 0 && wait.graphics.serial == 2, "the wait did not follow the new oldest submission");
    wait.Expire(room, 2, 0, start + second);
    Require(room.graphicsExpired == 0, "a submission that became oldest just before the deadline inherited the earlier submission's timeout");
    wait.Expire(room, 2, 0, start + second * 2);
    Require(room.graphicsExpired == 2 && room.anyExpired == 0, "the new oldest submission did not time out after holding the title for the full timeout");
}

void CheckLimitsTimeOutSeparately() {
    const auto start = SubmissionRoomWait::Clock::time_point{};
    const auto second = SubmissionRoomWait::Timeout;
    SubmissionRoom room;
    SubmissionRoomWait wait(5, 1, start);
    wait.Expire(room, 6, 1, start + second / 2);
    wait.Expire(room, 7, 1, start + second - std::chrono::milliseconds(1));
    Require(room.anyExpired == 0, "the all-queue blocker timed out early");
    wait.Expire(room, 8, 1, start + second);
    Require(room.anyExpired == 1, "queue 0 progress restarted the timeout of an unchanged all-queue blocker");
    Require(room.graphicsExpired == 0, "the graphics limit timed out while queue 0 kept finishing its oldest submission");

    SubmissionRoom other;
    SubmissionRoomWait both(1, 1, start);
    both.Expire(other, 1, 2, start + second - std::chrono::milliseconds(1));
    both.Expire(other, 1, 2, start + second);
    Require(other.graphicsExpired == 1 && other.anyExpired == 0, "a new all-queue blocker restarted the unchanged graphics blocker's timeout");
    both.Expire(other, 0, 2, start + second * 2);
    Require(other.anyExpired == 2, "the new all-queue blocker did not time out after the full timeout");
}

}

int main() {
    CheckOneTimeoutPerSerial();
    CheckLaterSerialsStillHeld();
    CheckDisabledLimits();
    CheckComputeBehindWithGraphicsIdle();
    CheckTimeoutRestartsForNewBlocker();
    CheckLimitsTimeOutSeparately();
    std::puts("a submission that timed out under one submission limit holds the title under neither, later submissions stay limited, the all-queue limit holds the title behind compute work while queue 0 is idle, a timeout belongs to the submission that held the title for all of it, and each limit times out on its own blocker");
    return 0;
}
