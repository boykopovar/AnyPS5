#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <windows.h>

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "HostThreadLocal unload check failed at line %d\n", line);
        std::abort();
    }
}

struct Worker {
    void (*touch)();
    HANDLE ready;
    HANDLE release;
};

}

int main(int argc, char** argv) {
    Check(argc == 2, __LINE__);
    std::atomic<unsigned> destroyed{0};
    for (unsigned i = 0; i < 16; ++i) {
        const auto library = LoadLibraryA(argv[1]);
        Check(library != nullptr, __LINE__);
        const auto touch = reinterpret_cast<void (*)()>(GetProcAddress(library, "TouchHostThreadLocal"));
        const auto track = reinterpret_cast<void (*)(std::atomic<unsigned>*)>(GetProcAddress(library, "TrackDestroyedHostThreadLocals"));
        Check(touch && track, __LINE__);
        track(&destroyed);
        Worker state{touch, CreateEventA(nullptr, TRUE, FALSE, nullptr), CreateEventA(nullptr, TRUE, FALSE, nullptr)};
        Check(state.ready && state.release, __LINE__);
        const auto worker = CreateThread(nullptr, 0, +[](void* pointer) -> DWORD {
            auto& state = *static_cast<Worker*>(pointer);
            state.touch();
            Check(SetEvent(state.ready), __LINE__);
            Check(WaitForSingleObject(state.release, 5000) == WAIT_OBJECT_0, __LINE__);
            return 0;
        }, &state, 0, nullptr);
        Check(worker && WaitForSingleObject(state.ready, 5000) == WAIT_OBJECT_0, __LINE__);
        Check(destroyed == i * 2, __LINE__);
        Check(FreeLibrary(library), __LINE__);
        Check(destroyed == (i + 1) * 2, __LINE__);
        Check(SetEvent(state.release), __LINE__);
        Check(WaitForSingleObject(worker, 5000) == WAIT_OBJECT_0, __LINE__);
        Check(destroyed == (i + 1) * 2, __LINE__);
        CloseHandle(worker);
        CloseHandle(state.ready);
        CloseHandle(state.release);
    }
}
