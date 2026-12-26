#include "prx/libSceHidControl/libSceHidControl.hpp"
#include "SceTypes.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

constexpr int ErrorInvalidArgument = static_cast<int>(0x803b3001);
constexpr std::uint64_t StatusCommand = 0x80104867;
constexpr std::uint64_t TelemetryCommand = 0x8018486d;

struct Transfer {
    std::uint32_t device;
    std::uint32_t mode;
    void* data;
};
static_assert(sizeof(Transfer) == 16);

struct Reply {
    std::uint32_t device;
    std::uint32_t reserved0;
    void* reply;
    std::uint32_t mode;
    std::uint32_t reserved1;
};
static_assert(sizeof(Reply) == 24);

int nextResult = 0;
std::uint32_t nextReply = 0;
int ioctlCalls = 0;

void Require(bool ok, const char* message) {
    if (ok) return;
    std::fprintf(stderr, "HID PSW UPDATE STATUS: %s\n", message);
    std::abort();
}

}

extern "C" {

int APS5_VABI open_nid_postfix(const char* path, int, int) {
    Require(std::strcmp(path, "/dev/hid") == 0, "device path");
    return 3;
}

int APS5_VABI ioctl_nid_postfix(int descriptor, std::uint64_t request, void* argument) {
    Require(descriptor == 3, "device descriptor");
    if (request == StatusCommand) {
        auto* transfer = static_cast<Transfer*>(argument);
        Require(transfer->device == 7 && transfer->mode == 0 && transfer->data != nullptr, "status transfer layout");
        ++ioctlCalls;
        if (nextResult < 0) return nextResult;
        *static_cast<std::uint32_t*>(transfer->data) = nextReply;
        return nextResult;
    }
    if (request == TelemetryCommand) {
        auto* reply = static_cast<Reply*>(argument);
        Require(reply->device == 9 && reply->reserved0 == 0 && reply->reply != nullptr && reply->mode == 1 && reply->reserved1 == 0,
                "telemetry request layout");
        ++ioctlCalls;
        if (nextResult < 0) return nextResult;
        std::memset(reply->reply, 0xaa, 0x40);
        std::memcpy(reply->reply, &nextReply, sizeof(nextReply));
        return nextResult;
    }
    Require(false, "ioctl request");
    return -1;
}

}

int main() {
    Require(sceHidControlInit() == 0, "initialization");

    std::uint32_t status = 0x5a5a5a5a;
    nextResult = -9;
    errno = 71;
    Require(sceHidControlPswUpdateGetStatus(7, &status) == -9 && status == 0 && errno == 71,
            "negative ioctl result clears status");

    nextResult = 0;
    nextReply = 0x12345678;
    status = 0x5a5a5a5a;
    errno = 71;
    Require(sceHidControlPswUpdateGetStatus(7, &status) == 0 && status == 0x12345678 && errno == 71,
            "zero ioctl result copies status");

    nextResult = -9;
    errno = 71;
    Require(sceHidControlPswUpdateGetStatus(7, reinterpret_cast<std::uint32_t*>(0x10)) == ErrorInvalidArgument && errno == 71,
            "unmapped status on negative ioctl result");

    nextResult = 0;
    nextReply = 0x87654321;
    errno = 71;
    Require(sceHidControlPswUpdateGetStatus(7, reinterpret_cast<std::uint32_t*>(0x10)) == ErrorInvalidArgument && errno == 71,
            "unmapped status on zero ioctl result");

    Require(ioctlCalls == 4, "all four calls reached the controlled ioctl");

    std::array<std::uint8_t, 0x40> telemetry{};
    telemetry.fill(0x5a);
    nextResult = -9;
    nextReply = 0x11223344;
    errno = 71;
    Require(sceHidControlPswUpdateGetDeviceFirmwareUpdateTelemetryData(9, telemetry.data()) == -9 && telemetry[0] == 0x5a &&
                errno == 71,
            "negative telemetry result leaves the output untouched");
    nextResult = 0;
    telemetry.fill(0x5a);
    errno = 71;
    Require(sceHidControlPswUpdateGetDeviceFirmwareUpdateTelemetryData(9, telemetry.data()) == 0 && telemetry[0] == 0x44 &&
                telemetry[1] == 0x33 && telemetry[2] == 0x22 && telemetry[3] == 0x11 && errno == 71,
            "telemetry result copies the reply prefix");
    Require(std::all_of(telemetry.begin() + 4, telemetry.end(), [](std::uint8_t byte) { return byte == 0; }),
            "telemetry result clears the bytes after the reply prefix");
    nextResult = 1;
    nextReply = 0x55667788;
    telemetry.fill(0x5a);
    Require(sceHidControlPswUpdateGetDeviceFirmwareUpdateTelemetryData(9, telemetry.data()) == 1 && telemetry[0] == 0x88 &&
                telemetry[1] == 0x77 && telemetry[2] == 0x66 && telemetry[3] == 0x55,
            "positive telemetry result copies the reply prefix");
    errno = 71;
    Require(sceHidControlPswUpdateGetDeviceFirmwareUpdateTelemetryData(9, reinterpret_cast<void*>(0x10)) == ErrorInvalidArgument && errno == 71,
            "unwritable telemetry output");
    Require(ioctlCalls == 8, "all telemetry calls reached the controlled ioctl");
    std::puts("HidControl PswUpdateGetStatus tests passed");
    return 0;
}
