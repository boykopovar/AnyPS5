#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <source_location>

extern "C" int APS5_VABI sigqueue_nid_postfix(int pid, int guest, void* value);

namespace {

constexpr int Esrch = 3;
constexpr int Einval = 22;
constexpr int Eagain = 35;
constexpr std::int32_t SiQueue = 0x10002;
constexpr int SigBlock = 1;
constexpr int SigUnblock = 2;
constexpr int SaSiginfo = 0x40;

struct Info {
    std::int32_t signo;
    std::int32_t error;
    std::int32_t code;
    std::int32_t pid;
    std::uint32_t uid;
    std::int32_t status;
    std::uintptr_t address;
    std::uint64_t value;
    std::int64_t band;
    std::int32_t spare[7];
    std::int32_t tail;
};
static_assert(sizeof(Info) == 80);

using Sigqueue = int (APS5_VABI *)(int, int, void*);
using Handler = void (APS5_VABI *)(int);

volatile int received = 0;
Info delivered{};

void APS5_VABI Plain(int guest) { received = guest; }
void APS5_VABI Detailed(int guest, Info* info, void*) {
    received = guest;
    delivered = *info;
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u (guest errno %d)\n", static_cast<unsigned>(location.line()), *__error_nid_postfix());
    std::exit(1);
}

int Error() { return *__error_nid_postfix(); }

void* Value(std::uintptr_t value) { return reinterpret_cast<void*>(value); }

void Checks(Sigqueue send) {
    const int self = getpid_nid_postfix();
    Require(send(self, 0, nullptr) == 0);
    for (const int guest : {-1, 129}) {
        Require(send(self, guest, nullptr) == -1 && Error() == Einval);
        Require(send(self + 1, guest, nullptr) == -1 && Error() == Einval);
    }
    for (const int target : {0, -1, -self}) Require(send(target, 15, nullptr) == -1 && Error() == Einval);
    for (const int guest : {0, 15}) Require(send(self + 1, guest, nullptr) == -1 && Error() == Esrch);
    Require(signal_nid_postfix(30, reinterpret_cast<Handler>(std::uintptr_t{1})) != reinterpret_cast<Handler>(static_cast<std::uintptr_t>(-1)));
    received = 0;
    Require(send(self, 30, Value(7)) == 0 && received == 0);
    signal_nid_postfix(30, Plain);
    Require(send(self, 30, Value(7)) == 0 && received == 30);
}

void Siginfo(Sigqueue send) {
    GuestSigaction action{};
    action.handler = reinterpret_cast<std::uintptr_t>(&Detailed);
    action.flags = SaSiginfo;
    Require(sigaction_nid_postfix(30, &action, nullptr) == 0);
    received = 0;
    delivered = {};
    Require(send(getpid_nid_postfix(), 30, Value(0x123456789abcull)) == 0);
    Require(received == 30 && delivered.signo == 30 && delivered.code == SiQueue);
    Require(delivered.pid == getpid_nid_postfix() && delivered.value == 0x123456789abcull);
}

void Queued(Sigqueue send) {
    const int self = getpid_nid_postfix();
    GuestSignalSet set{};
    set.bits[0] = 1u << 29;
    Require(sigprocmask_nid_postfix(SigBlock, &set, nullptr) == 0);
    for (std::uintptr_t value = 1; value <= 128; ++value) Require(send(self, 30, Value(value)) == 0);
    Require(send(self, 30, Value(129)) == -1 && Error() == Eagain);
    const KernelTimespec none{};
    for (std::uintptr_t value = 1; value <= 128; ++value) {
        Info info{};
        Require(sigtimedwait_nid_postfix(&set, &info, &none) == 30);
        Require(info.code == SiQueue && info.value == value);
    }
    Require(sigtimedwait_nid_postfix(&set, nullptr, &none) == -1);
    Require(sigprocmask_nid_postfix(SigUnblock, &set, nullptr) == 0);
}

}

int main() {
    for (const Sigqueue send : {&sigqueue_nid_postfix, &sigqueue_nid_disambig1_nid_postfix}) {
        Checks(send);
        Siginfo(send);
        Queued(send);
    }
    return 0;
}
