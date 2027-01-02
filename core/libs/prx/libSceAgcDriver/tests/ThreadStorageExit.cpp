#if defined(_WIN32) && defined(__x86_64__) && defined(__GNUC__) && !defined(__clang__)

#include <windows.h>
#include <psapi.h>
#include <array>
#include <cstdio>

namespace {

struct Block {
    std::array<unsigned char, 1u << 20u> bytes;
};

thread_local Block block;

DWORD WINAPI TouchBlock(void*) {
    block.bytes[0] = 1u;
    block.bytes[block.bytes.size() - 1u] = 1u;
    return block.bytes[0] == 1u ? 0u : 1u;
}

SIZE_T PrivateBytes() {
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (!K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters))) return 0;
    return counters.PrivateUsage;
}

bool RunThread() {
    const auto thread = CreateThread(nullptr, 0, TouchBlock, nullptr, 0, nullptr);
    if (thread == nullptr) return false;
    WaitForSingleObject(thread, INFINITE);
    DWORD code = 1;
    GetExitCodeThread(thread, &code);
    CloseHandle(thread);
    return code == 0;
}

}

int main() {
    for (int warm = 0; warm < 8; ++warm) {
        if (!RunThread()) {
            std::fprintf(stderr, "thread storage: a warm-up thread failed\n");
            return 1;
        }
    }
    const auto before = PrivateBytes();
    if (before == 0) {
        std::fprintf(stderr, "thread storage: cannot read the process memory counters\n");
        return 77;
    }
    constexpr int Threads = 256;
    for (int index = 0; index < Threads; ++index) {
        if (!RunThread()) {
            std::fprintf(stderr, "thread storage: thread %d failed\n", index);
            return 1;
        }
    }
    const auto after = PrivateBytes();
    const auto grown = after > before ? after - before : 0u;
    if (grown > static_cast<SIZE_T>(64u) << 20u) {
        std::fprintf(stderr, "thread storage: %d exited threads kept %zu MiB of thread-local blocks\n", Threads, static_cast<std::size_t>(grown >> 20u));
        return 1;
    }
    return 0;
}

#else

int main() {
    return 77;
}

#endif
