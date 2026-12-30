#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/System/include/ProcessWait.hpp"
#include <cstdlib>
#include <initializer_list>
#include <limits>
#ifdef __linux__
#include <unistd.h>
#endif

constexpr int noSuchProcess = 3;
constexpr int noChild = 10;
constexpr int invalidArgument = 22;
constexpr int untouched = 0x5a5a5a5a;
static void Require(bool value) { if (!value) std::abort(); }
#ifdef __linux__
static bool NotEarlier(const KernelTimeval& later, const KernelTimeval& earlier) { return later.tv_sec != earlier.tv_sec ? later.tv_sec > earlier.tv_sec : later.tv_usec >= earlier.tv_usec; }
#endif
static void RequireFailure(int pid, int options, int error) {
    int status = untouched;
    *__error_nid_postfix() = 0;
    Require(waitpid_nid_postfix(pid, &status, options) == -1);
    Require(*__error_nid_postfix() == error);
    Require(status == untouched);
    *__error_nid_postfix() = 0;
    Require(waitpid_nid_postfix(pid, nullptr, options) == -1);
    Require(*__error_nid_postfix() == error);
}
int main() {
    const int self = getpid_nid_postfix();
    for (int pid : {-1, 0, 1, self, self + 1, -self}) {
        for (int options : {0, 1, 2, 3, 4, 8, 16, 32, 0x2c, 0x3f, static_cast<int>(0x80000000u), static_cast<int>(0x80000001u), static_cast<int>(0x8000003fu)})
            RequireFailure(pid, options, noChild);
        for (int options : {0x40, 0x41, 0x80, 0x100, 0x40000000, static_cast<int>(0x80000040u), static_cast<int>(0xffffffffu)})
            RequireFailure(pid, options, invalidArgument);
    }
#ifdef __linux__
    const pid_t child = ::fork();
    if (child == 0) ::_exit(7);
    Require(child > 0);
    int kept = untouched;
    Require(waitpid_nid_postfix(child, &kept, 8) == child && kept == 0x700);
    kept = untouched;
    Require(waitpid_nid_postfix(child, &kept, 8 | 1) == child && kept == 0x700);
    GuestResourceUsage usage{};
    kept = untouched;
    Require(WaitProcess_nid_no_patch(child, &kept, 8, &usage) == child && kept == 0x700);
    Require(usage.ru_maxrss > 0);
    GuestResourceUsage reaped{};
    kept = untouched;
    Require(WaitProcess_nid_no_patch(child, &kept, 0, &reaped) == child && kept == 0x700);
    Require(reaped.ru_maxrss == usage.ru_maxrss && reaped.ru_minflt == usage.ru_minflt);
    // The host can still count the child's last context switch and run time after the first wait returned.
    Require(reaped.ru_nvcsw >= usage.ru_nvcsw && NotEarlier(reaped.ru_utime, usage.ru_utime) && NotEarlier(reaped.ru_stime, usage.ru_stime));
    RequireFailure(child, 8, noChild);
    RequireFailure(std::numeric_limits<int>::min(), 8, noSuchProcess);
#endif
    int status = untouched;
    *__error_nid_postfix() = invalidArgument;
    Require(wait_nid_postfix(&status) == -1);
    Require(*__error_nid_postfix() == noChild);
    Require(status == untouched);
    *__error_nid_postfix() = invalidArgument;
    Require(wait_nid_postfix(nullptr) == -1);
    Require(*__error_nid_postfix() == noChild);
}
