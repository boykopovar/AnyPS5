#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <climits>
#include <cstdlib>

static void Require(bool value) { if (!value) std::abort(); }

int main() {
    const int self = getpid_nid_postfix();
    Require(sceKernelGetProcessAbiType(self) == 1);
    Require(sceKernelGetProcessAbiType(-1) == 1);
    Require(sceKernelGetProcessAbiType(0) == 0);

    const int parent = getppid_nid_postfix();
    if (parent > 0) Require(sceKernelGetProcessAbiType(parent) == 1);
    const auto other = [&](int pid) { return pid != self && pid != parent; };
    *__error_nid_postfix() = 71;
    for (const int pid : {1, 50}) {
        if (other(pid)) Require(sceKernelGetProcessAbiType(pid) == 1);
    }
    for (const int pid : {2, 3, 4, 5, 10}) {
        if (other(pid)) Require(sceKernelGetProcessAbiType(pid) == 0);
    }
    Require(*__error_nid_postfix() == 71);
    for (const int pid : {-2, 100, 77777, 999999, INT_MAX, INT_MIN}) {
        if (!other(pid)) continue;
        *__error_nid_postfix() = 0;
        Require(sceKernelGetProcessAbiType(pid) == SCE_KERNEL_ERROR_ESRCH && *__error_nid_postfix() == 3);
    }
    return 0;
}
