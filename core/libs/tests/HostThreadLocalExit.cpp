#include "prx/libc/include/HostThreadLocal.hpp"

#include <cstdio>
#include <cstdlib>
#include <windows.h>

namespace {

constexpr unsigned DestroyedExitCode = 86;

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "HostThreadLocal exit check failed at line %d\n", line);
        std::abort();
    }
}

struct ExecutableValue {
    unsigned data = 42;
    ~ExecutableValue() { TerminateProcess(GetCurrentProcess(), DestroyedExitCode); }
};

void TouchExecutableValue() {
    Check(HostThreadLocal<ExecutableValue, ExecutableValue>().data == 42, __LINE__);
}

struct Worker {
    void (*touch)();
    HANDLE ready;
};

}

int main(int argc, char** argv) {
    Check(argc <= 2, __LINE__);
    static Worker state{&TouchExecutableValue, CreateEventA(nullptr, TRUE, FALSE, nullptr)};
    Check(state.ready, __LINE__);
    if (argc == 2) {
        const auto library = LoadLibraryA(argv[1]);
        Check(library != nullptr, __LINE__);
        state.touch = reinterpret_cast<void (*)()>(GetProcAddress(library, "TouchHostThreadLocal"));
        const auto terminate = reinterpret_cast<void (*)(unsigned)>(GetProcAddress(library, "TerminateOnDestroyedHostThreadLocal"));
        Check(state.touch && terminate, __LINE__);
        terminate(DestroyedExitCode);
    }
    const auto worker = CreateThread(nullptr, 0, +[](void* pointer) -> DWORD {
        const auto& state = *static_cast<Worker*>(pointer);
        state.touch();
        Check(SetEvent(state.ready), __LINE__);
        Sleep(INFINITE);
        return 0;
    }, &state, 0, nullptr);
    Check(worker && WaitForSingleObject(state.ready, 5000) == WAIT_OBJECT_0, __LINE__);
    std::exit(0);
}
