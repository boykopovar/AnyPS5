#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_WINDOWSHELDFILE_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_WINDOWSHELDFILE_HPP

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace File {

template<class TAttempt, class THeld>
auto RetryWhileHeld(TAttempt attempt, THeld held) {
    constexpr ULONGLONG limitMilliseconds = 100;
    constexpr DWORD pauseMilliseconds = 5;
    const ULONGLONG start = GetTickCount64();
    auto result = attempt();
    while (held(result) && GetTickCount64() - start < limitMilliseconds) {
        Sleep(pauseMilliseconds);
        result = attempt();
    }
    return result;
}

}

#endif
