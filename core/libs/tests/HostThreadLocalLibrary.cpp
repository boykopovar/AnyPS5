#include "prx/libc/include/HostThreadLocal.hpp"
#include <atomic>
#include <cstdlib>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

namespace {
std::atomic<unsigned> destroyed{0};
std::atomic<unsigned>* externalDestroyed = nullptr;
#ifdef _WIN32
unsigned destroyedExitCode = 0;
#endif
struct Value {
    std::vector<unsigned> data = std::vector<unsigned>(256, 42);
    ~Value() {
        for (auto item : data) if (item != 42) std::abort();
        ++destroyed;
        if (externalDestroyed) ++*externalDestroyed;
#ifdef _WIN32
        if (destroyedExitCode) TerminateProcess(GetCurrentProcess(), destroyedExitCode);
#endif
    }
};
struct First {};
struct Second {};
}

#ifdef _WIN32
#define TEST_EXPORT __declspec(dllexport)
#else
#define TEST_EXPORT
#endif

extern "C" TEST_EXPORT void TouchHostThreadLocal() {
    auto& first = HostThreadLocal<Value, First>();
    auto& second = HostThreadLocal<Value, Second>();
    if (&first == &second || &first != &HostThreadLocal<Value, First>()) std::abort();
}

extern "C" TEST_EXPORT unsigned DestroyedHostThreadLocals() { return destroyed.load(); }

extern "C" TEST_EXPORT void TrackDestroyedHostThreadLocals(std::atomic<unsigned>* counter) { externalDestroyed = counter; }

#ifdef _WIN32
extern "C" TEST_EXPORT void TerminateOnDestroyedHostThreadLocal(unsigned exitCode) { destroyedExitCode = exitCode; }
#endif
