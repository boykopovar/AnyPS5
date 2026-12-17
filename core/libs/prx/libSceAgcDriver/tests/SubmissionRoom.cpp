#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/SubmissionRoom.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {

using AgcDriver::DriverDetail::SubmissionRoom;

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

}

int main() {
    CheckOneTimeoutPerSerial();
    CheckLaterSerialsStillHeld();
    CheckDisabledLimits();
    std::puts("a submission that timed out under one submission limit holds the title under neither, and later submissions stay limited");
    return 0;
}
