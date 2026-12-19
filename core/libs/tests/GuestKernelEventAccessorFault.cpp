#include "SceTypes.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool condition) {
    if (!condition) {
        std::fprintf(stderr, "event accessor guest copy check failed");
        std::fputc(10, stderr);
        std::abort();
    }
}

template <typename Call>
static bool Faults(Call call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), "faults on") != nullptr;
    }
    return false;
}

template <typename Call>
static bool Throws(Call call) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

static std::size_t PageBytes() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0);
    return static_cast<std::size_t>(size);
#endif
}

static void* UnreadablePage() {
    const std::size_t bytes = PageBytes();
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_NOACCESS);
    Require(page != nullptr);
#else
    void* page = mmap(nullptr, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED);
#endif
    return page;
}

int main() {
    KernelEvent event{};
    event.ident = 42;
    event.filter = -11;
    event.flags = 0x4000;
    event.fflags = 5;
    event.data = -7;
    event.udata = &event;
    errno = 33;
    Require(sceKernelGetEventId(&event) == 42);
    Require(sceKernelGetEventFilter(&event) == -11);
    Require(sceKernelGetEventFflags(&event) == 5);
    Require(sceKernelGetEventData(&event) == -7);
    Require(sceKernelGetEventUserData(&event) == &event);
    Require(sceKernelGetEventError(&event) == static_cast<int>(0x80020005));
    Require(errno == 33);

    void* const unreadable = UnreadablePage();
    const auto* const bad = static_cast<const KernelEvent*>(unreadable);
    const auto* const low = reinterpret_cast<const KernelEvent*>(static_cast<std::uintptr_t>(0x10));
    Require(Faults([&] { sceKernelGetEventData(bad); }));
    Require(Faults([&] { sceKernelGetEventError(bad); }));
    Require(Faults([&] { sceKernelGetEventFflags(bad); }));
    Require(Faults([&] { sceKernelGetEventFilter(bad); }));
    Require(Faults([&] { sceKernelGetEventId(bad); }));
    Require(Faults([&] { sceKernelGetEventUserData(bad); }));
    Require(Faults([&] { sceKernelGetEventData(low); }));
    Require(Faults([&] { sceKernelGetEventError(low); }));
    Require(Faults([&] { sceKernelGetEventFflags(low); }));
    Require(Faults([&] { sceKernelGetEventFilter(low); }));
    Require(Faults([&] { sceKernelGetEventId(low); }));
    Require(Faults([&] { sceKernelGetEventUserData(low); }));
    Require(Throws([&] { sceKernelGetEventData(nullptr); }));
    Require(Throws([&] { sceKernelGetEventError(nullptr); }));
    Require(Throws([&] { sceKernelGetEventFflags(nullptr); }));
    Require(Throws([&] { sceKernelGetEventFilter(nullptr); }));
    Require(Throws([&] { sceKernelGetEventId(nullptr); }));
    Require(Throws([&] { sceKernelGetEventUserData(nullptr); }));
    return 0;
}
