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
    constexpr int retries = 20;
    constexpr DWORD pauseMilliseconds = 5;
    auto result = attempt();
    for (int retry = 0; retry < retries && held(result); ++retry) {
        Sleep(pauseMilliseconds);
        result = attempt();
    }
    return result;
}

}

#endif
