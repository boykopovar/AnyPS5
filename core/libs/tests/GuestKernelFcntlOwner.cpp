#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <source_location>

namespace {

constexpr int Esrch = 3;
constexpr int Efault = 14;
constexpr int GetOwner = 5;
constexpr int SetOwner = 6;
constexpr std::uint64_t SetOwnerRequest = 0x8004667c;
constexpr std::uint64_t GetOwnerRequest = 0x4004667b;
constexpr std::uint64_t SetGroupRequest = 0x80047476;
constexpr std::uint64_t GetGroupRequest = 0x40047477;
constexpr std::uint64_t NonblockingRequest = 0x8004667e;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::exit(1);
}

int Error() {
    return *__error_nid_postfix();
}

int IoctlOwner(int descriptor) {
    int owner = 12345;
    Require(ioctl_nid_postfix(descriptor, GetOwnerRequest, &owner) == 0);
    return owner;
}

void Pipes(int process) {
    int ends[2] = {-1, -1};
    Require(pipe_nid_postfix(ends) == 0);
    Require(fcntl_nid_postfix(ends[0], GetOwner) == 0);
    Require(fcntl_nid_postfix(ends[0], SetOwner, process) == 0 && fcntl_nid_postfix(ends[0], GetOwner) == process);
    const int duplicate = dup_nid_postfix(ends[0]);
    Require(duplicate >= 0 && fcntl_nid_postfix(duplicate, GetOwner) == process);
    Require(fcntl_nid_postfix(ends[1], GetOwner) == 0);
    Require(fcntl_nid_postfix(duplicate, SetOwner, -process) == 0 && fcntl_nid_postfix(ends[0], GetOwner) == -process);
    Require(fcntl_nid_postfix(ends[0], SetOwner, 0) == 0 && fcntl_nid_postfix(duplicate, GetOwner) == 0);

    int owner = process;
    Require(ioctl_nid_postfix(ends[1], SetOwnerRequest, &owner) == 0 && IoctlOwner(ends[1]) == process);
    Require(fcntl_nid_postfix(ends[1], GetOwner) == process);
    Require(ioctl_nid_postfix(ends[1], GetOwnerRequest, nullptr) == -1 && Error() == Efault);
    void* const unreadable = reinterpret_cast<void*>(std::uintptr_t{0x10});
    Require(ioctl_nid_postfix(ends[1], SetOwnerRequest, nullptr) == -1 && Error() == Efault && IoctlOwner(ends[1]) == process);
    Require(ioctl_nid_postfix(ends[1], SetOwnerRequest, unreadable) == -1 && Error() == Efault && IoctlOwner(ends[1]) == process);
    Require(ioctl_nid_postfix(ends[1], NonblockingRequest, unreadable) == -1 && Error() == Efault);

    int group = 12345;
    Require(ioctl_nid_postfix(ends[1], GetGroupRequest, &group) == 0 && group == -process);
    group = 0;
    Require(ioctl_nid_postfix(ends[1], SetGroupRequest, &group) == 0 && IoctlOwner(ends[1]) == 0);
    group = process;
    Require(ioctl_nid_postfix(ends[1], SetGroupRequest, &group) == 0 && IoctlOwner(ends[1]) == -process);
    group = process + 1;
    Require(ioctl_nid_postfix(ends[1], SetGroupRequest, &group) == -1 && Error() == Esrch && IoctlOwner(ends[1]) == -process);
    constexpr int lowest = std::numeric_limits<int>::min();
    Require(fcntl_nid_postfix(ends[1], SetOwner, lowest) == 0 && ioctl_nid_postfix(ends[1], GetGroupRequest, &group) == 0 && group == lowest);
    Require(close_nid_postfix(duplicate) == 0 && close_nid_postfix(ends[0]) == 0 && close_nid_postfix(ends[1]) == 0);
}

}

int main() {
    const int process = getpid_nid_postfix();
    Require(process > 1);
    Pipes(process);
    std::puts("guest_kernel_fcntl_owner passed");
    return 0;
}
