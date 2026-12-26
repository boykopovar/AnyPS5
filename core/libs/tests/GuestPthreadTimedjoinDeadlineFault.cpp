#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include <cstddef>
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
        std::fprintf(stderr, "timedjoin deadline check failed"); std::fputc(10, stderr);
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

int main(int argc, char** argv) {
    const int only = argc > 1 ? std::atoi(argv[1]) : 0;
    const auto selected = [&](int number) { return only == 0 || only == number; };
    void* const unreadable = UnreadablePage();
    Pthread nobody = nullptr;
    if (selected(1)) Require(Faults([&] { pthread_timedjoin_np_nid_postfix(nobody, nullptr, static_cast<const KernelTimespec*>(unreadable)); }));
    if (selected(2)) Require(Faults([&] { pthread_timedjoin_np_nid_postfix(nobody, nullptr, reinterpret_cast<const KernelTimespec*>(0x10)); }));
    if (selected(3)) Require(pthread_timedjoin_np_nid_postfix(nobody, nullptr, nullptr) == 22);
    return 0;
}
