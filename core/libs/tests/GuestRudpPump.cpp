#include "prx/libSceRudp/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <chrono>
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

static void Require(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "rudp check failed at line %d\n", line);
        std::abort();
    }
}
#define CHECK(value) Require((value), __LINE__)

static std::uint64_t ElapsedMicroseconds(std::chrono::steady_clock::time_point start) {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count());
}

static int socketEventCount = 0;
static int socketEventId = -1;
static int socketEventSocket = -1;
static void* socketEventArg = nullptr;

static int APS5_VABI RecordSocketEvent(int eventId, int socketId, const std::uint8_t*, std::uint32_t, const void*, std::uint32_t, void* arg) {
    socketEventCount++;
    socketEventId = eventId;
    socketEventSocket = socketId;
    socketEventArg = arg;
    return 0;
}

static int APS5_VABI SlowSocketEvent(int eventId, int socketId, const std::uint8_t*, std::uint32_t, const void*, std::uint32_t, void* arg) {
    RecordSocketEvent(eventId, socketId, nullptr, 0, nullptr, 0, arg);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    return 0;
}

int main() {
    constexpr int notInitialized = static_cast<int>(0x80770001);
    constexpr int invalidArgument = static_cast<int>(0x80770004);
    constexpr int internalIoThreadEnabled = static_cast<int>(0x80770010);
    constexpr int notAcceptable = static_cast<int>(0x80770011);
    constexpr int invalidSocket = static_cast<int>(0x80770019);
    std::uint16_t segmentSize = 0x5a5a;
    CHECK(sceRudpProcessEvents(0) == notInitialized);
    CHECK(sceRudpNetFlush() == notInitialized);
    CHECK(sceRudpNetReceived(0, nullptr, 0, nullptr, 0) == notInitialized);
    CHECK(sceRudpNetReceived(-1, nullptr, 0, nullptr, 0) == notInitialized);
    CHECK(sceRudpEnableInternalIOThread2(0, 0, 0) == notInitialized);
    CHECK(sceRudpGetMaxSegmentSize(&segmentSize) == notInitialized);
    CHECK(segmentSize == 0x5a5a);
    CHECK(sceRudpGetMaxSegmentSize(nullptr) == notInitialized);
    CHECK(sceRudpSetMaxSegmentSize(1200) == notInitialized);

    alignas(8) static unsigned char pool[0xC58];
    CHECK(sceRudpInit_nid_postfix(pool, sizeof(pool)) == 0);
    CHECK(sceRudpProcessEvents(0) == 0);
    const auto immediateStart = std::chrono::steady_clock::now();
    CHECK(sceRudpProcessEvents(125) == 0);
    CHECK(ElapsedMicroseconds(immediateStart) < 500000);
    const auto waitStart = std::chrono::steady_clock::now();
    CHECK(sceRudpProcessEvents(50000) == 0);
    const auto waited = ElapsedMicroseconds(waitStart);
    CHECK(waited >= 48000);
    CHECK(waited < 5000000);
    CHECK(sceRudpNetFlush() == 0);
    const std::uint8_t packet = 0;
    const std::uint8_t address[0x22] = {0x10, 2};
    CHECK(sceRudpNetReceived(-1, nullptr, 0, nullptr, 0) == invalidSocket);
    CHECK(sceRudpNetReceived(0, nullptr, 0, nullptr, 0) == invalidArgument);
    CHECK(sceRudpNetReceived(0, &packet, 0, nullptr, 0) == 0);
    CHECK(sceRudpNetReceived(0, &packet, 1, nullptr, 0) == invalidArgument);
    CHECK(sceRudpNetReceived(7, &packet, 1, reinterpret_cast<const void*>(0x10), 0) == invalidArgument);
    for (const auto length : {0u, 1u, 0x10u, 0x100u}) {
        CHECK(sceRudpNetReceived(7, &packet, 1, address, length) == invalidSocket);
    }
    CHECK(sceRudpEnableInternalIOThread2(0x4000, 0, 0x3) == 0);
    CHECK(sceRudpEnableInternalIOThread2(0, 0, 0) == internalIoThreadEnabled);
    CHECK(sceRudpEnableInternalIOThread(0, 0) == internalIoThreadEnabled);
    CHECK(sceRudpProcessEvents(0) == internalIoThreadEnabled);
    const auto internalStart = std::chrono::steady_clock::now();
    CHECK(sceRudpProcessEvents(50000) == internalIoThreadEnabled);
    CHECK(ElapsedMicroseconds(internalStart) < 500000);
    CHECK(sceRudpGetMaxSegmentSize(nullptr) == invalidArgument);
    CHECK(sceRudpGetMaxSegmentSize(&segmentSize) == 0);
    CHECK(segmentSize == 1410);
    std::uint16_t segment[3] = {0, 0, 0x5a5a};
    CHECK(sceRudpGetMaxSegmentSize(&segment[1]) == 0);
    CHECK(segment[0] == 0 && segment[1] == 1410 && segment[2] == 0x5a5a);
    CHECK(sceRudpSetMaxSegmentSize(1200) == 0);
    int context = -1;
    CHECK(sceRudpCreateContext(nullptr, nullptr, &context) == 0);
    CHECK(sceRudpEnableInternalIOThread2(0, 0, 0) == notAcceptable);
    CHECK(sceRudpEnableInternalIOThread(0, 0) == notAcceptable);
    CHECK(sceRudpSetMaxSegmentSize(1000) == notAcceptable);
    CHECK(sceRudpBind(context, 7, 0x2711, 2) == 0);
    CHECK(sceRudpNetReceived(7, &packet, 0, nullptr, 0) == 0);
    CHECK(sceRudpNetReceived(8, &packet, 1, address, sizeof(address)) == invalidSocket);
    CHECK(sceRudpNetReceived(7, &packet, 1, address, sizeof(address)) == 0);
    CHECK(sceRudpTerminate(context) == 0);
    CHECK(sceRudpSetMaxSegmentSize(1000) == 0);
    CHECK(sceRudpEnd() == 0);
    CHECK(sceRudpInit_nid_postfix(pool, sizeof(pool)) == 0);
    int eventArg = 0;
    CHECK(sceRudpSetEventHandler(RecordSocketEvent, &eventArg) == 0);
    int releaseContext = -1;
    CHECK(sceRudpCreateContext(nullptr, nullptr, &releaseContext) == 0);
    CHECK(sceRudpBind(releaseContext, 7, 0x2711, 2) == 0);
    CHECK(sceRudpTerminate(releaseContext) == 0);
    CHECK(socketEventCount == 0);
    const auto releaseStart = std::chrono::steady_clock::now();
    CHECK(sceRudpProcessEvents(50000) == 0);
    const auto releaseWaited = ElapsedMicroseconds(releaseStart);
    CHECK(releaseWaited >= 48000);
    CHECK(releaseWaited < 5000000);
    CHECK(socketEventCount == 1 && socketEventId == 2 && socketEventSocket == 7 && socketEventArg == &eventArg);
    const int beforeSlow = socketEventCount;
    CHECK(sceRudpSetEventHandler(SlowSocketEvent, &eventArg) == 0);
    int slowContext = -1;
    CHECK(sceRudpCreateContext(nullptr, nullptr, &slowContext) == 0);
    CHECK(sceRudpBind(slowContext, 8, 0x2711, 2) == 0);
    CHECK(sceRudpTerminate(slowContext) == 0);
    const auto slowStart = std::chrono::steady_clock::now();
    CHECK(sceRudpProcessEvents(1500000) == 0);
    const auto slowWaited = ElapsedMicroseconds(slowStart);
    CHECK(slowWaited >= 1400000);
    CHECK(slowWaited < 1800000);
    CHECK(socketEventCount == beforeSlow + 1 && socketEventSocket == 8);
    CHECK(sceRudpProcessEvents(0) == 0);
    CHECK(sceRudpEnableInternalIOThread(0, 0) == 0);
    CHECK(sceRudpEnd() == 0);

    segmentSize = 0x5a5a;
    CHECK(sceRudpGetMaxSegmentSize(&segmentSize) == notInitialized);
    CHECK(segmentSize == 0x5a5a);

    CHECK(sceRudpNetReceived(0, nullptr, 0, nullptr, 0) == notInitialized);
    return 0;
}
