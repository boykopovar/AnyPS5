#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <stdexcept>

namespace {

void Require(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", what);
    std::abort();
}

template <typename TAction>
bool Faults(const char* function, TAction action) {
    constexpr const char* suffix = " called with an input the console module faults on";
    try {
        action();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        const std::size_t functionLength = std::strlen(function);
        return std::strncmp(message, function, functionLength) == 0
            && std::strncmp(message + functionLength, suffix, std::strlen(suffix)) == 0;
    }
    return false;
}

}

int main() {
    constexpr int invalid = static_cast<int>(0x80020016u);
    int mode = -1;
    Require(sceKernelGetCpumodeGame(&mode) == 0 && mode == 1, "the game CPU mode does not start at 1");
    Require(sceKernelGetCpumode() == 5, "game CPU mode 1 did not give system CPU mode 5");
    Require(sceKernelSetCpumodeGame(0) == 0, "mode 0 was refused");
    Require(sceKernelGetCpumodeGame(&mode) == 0 && mode == 0, "mode 0 was not reported back");
    Require(sceKernelGetCpumode() == 1, "game CPU mode 0 did not give system CPU mode 1");
    for (int refused = 2; refused <= 7; ++refused) {
        Require(sceKernelSetCpumodeGame(refused) == invalid, "a mode from 2 to 7 was not refused with EINVAL");
        Require(sceKernelGetCpumodeGame(&mode) == 0 && mode == 0, "a refused mode changed the game CPU mode");
        Require(sceKernelGetCpumode() == 1, "a refused mode changed the system CPU mode");
    }
    Require(sceKernelSetCpumodeGame(1) == 0, "mode 1 was refused");
    Require(sceKernelGetCpumodeGame(&mode) == 0 && mode == 1, "mode 1 was not reported back");
    Require(sceKernelGetCpumode() == 5, "game CPU mode 1 did not give system CPU mode 5 again");
    for (const int refused : {8, 9, 0x7fffffff, -1, -2, static_cast<int>(0x80000000u)}) {
        Require(sceKernelSetCpumodeGame(refused) == invalid, "a mode outside 0 and 1 was not refused with EINVAL");
        Require(sceKernelGetCpumodeGame(&mode) == 0 && mode == 1, "a refused mode changed the game CPU mode");
    }
    Require(Faults("sceKernelGetCpumodeGame", [] { static_cast<void>(sceKernelGetCpumodeGame(nullptr)); }), "a null output did not fault");
    Require(Faults("sceKernelGetCpumodeGame", [] { static_cast<void>(sceKernelGetCpumodeGame(reinterpret_cast<int*>(0x10))); }), "an unwritable mode did not fault");
    std::puts("game CPU mode tests passed");
    return 0;
}
