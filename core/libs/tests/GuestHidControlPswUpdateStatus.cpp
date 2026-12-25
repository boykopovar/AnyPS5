#include "prx/libSceHidControl/libSceHidControl.hpp"
#include "SceTypes.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

constexpr int ErrorInvalidArgument = static_cast<int>(0x803b3001);
constexpr std::uint64_t StatusCommand = 0x80104867;

struct Transfer {
    std::uint32_t device;
    std::uint32_t mode;
    void* data;
};
static_assert(sizeof(Transfer) == 16);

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
    Require(descriptor == 3 && request == StatusCommand, "ioctl request");
    auto* transfer = static_cast<Transfer*>(argument);
    Require(transfer->device == 7 && transfer->mode == 0 && transfer->data != nullptr, "status transfer layout");
    ++ioctlCalls;
    if (nextResult < 0) return nextResult;
    *static_cast<std::uint32_t*>(transfer->data) = nextReply;
    return nextResult;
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
    std::puts("HidControl PswUpdateGetStatus tests passed");
    return 0;
}
