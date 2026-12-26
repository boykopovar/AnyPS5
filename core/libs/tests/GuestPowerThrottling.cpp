#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include <cstdlib>
#include <iostream>
#include <windows.h>

int main() {
    sceKernelUsleep_nid_postfix(1);
    using GetProcessInformationFn = BOOL(WINAPI*)(HANDLE, PROCESS_INFORMATION_CLASS, LPVOID, DWORD);
    const auto query = reinterpret_cast<GetProcessInformationFn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetProcessInformation")));
    PROCESS_POWER_THROTTLING_STATE state{};
    state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    if (query == nullptr || query(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof(state)) == 0) {
        const DWORD error = query == nullptr ? ERROR_INVALID_PARAMETER : GetLastError();
        std::cerr << "GetProcessInformation failed with " << error << std::endl;
        return error == ERROR_INVALID_PARAMETER ? 77 : 1;
    }
    const ULONG expected = PROCESS_POWER_THROTTLING_EXECUTION_SPEED |
        (std::getenv("APS5_NO_TIMER_RESOLUTION") != nullptr ? 0 : PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION);
    if (state.ControlMask != expected || state.StateMask != 0) {
        std::cerr << "power throttling control " << state.ControlMask << " state " << state.StateMask << ", expected control " << expected << " state 0" << std::endl;
        return 1;
    }
    return 0;
}
