#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/exceptions/Unwind.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <stdexcept>
#include <string>

#ifdef ANYPS5_ENABLE_ASAN
static constexpr std::uintptr_t GuestArenaOffset = 0x0000100000000000ull;
#else
static constexpr std::uintptr_t GuestArenaOffset = 0;
#endif
static constexpr std::uintptr_t ConsoleMainStackTop = 0x00000007EEFFC000ull + GuestArenaOffset;
static constexpr std::uintptr_t SmallestStack = 0x100000;
static int marker = 0;
static bool expectRefusal = false;
static Pthread initialThread = nullptr;

#define Require(value) do { if (!(value)) { std::fprintf(stderr, "GuestMainStack failed at line %d\n", __LINE__); std::_Exit(1); } } while (false)

static char Permissions(std::uintptr_t address) {
    std::FILE* maps = std::fopen("/proc/self/maps", "r");
    Require(maps != nullptr);
    char result = 0;
    char line[512];
    while (std::fgets(line, sizeof(line), maps) != nullptr) {
        unsigned long long low = 0;
        unsigned long long high = 0;
        char permissions[5] = {};
        if (std::sscanf(line, "%llx-%llx %4s", &low, &high, permissions) != 3 || address < low || address >= high) continue;
        result = permissions[0] == 'r' && permissions[1] == 'w' ? 'w' : permissions[0] == 'r' ? 'r' : '-';
        break;
    }
    std::fclose(maps);
    return result;
}

static std::uintptr_t MappingEnd(std::uintptr_t address) {
    std::FILE* maps = std::fopen("/proc/self/maps", "r");
    Require(maps != nullptr);
    char line[512];
    while (std::fgets(line, sizeof(line), maps) != nullptr) {
        unsigned long long low = 0;
        unsigned long long high = 0;
        if (std::sscanf(line, "%llx-%llx", &low, &high) != 2 || address < low || address >= high) continue;
        std::fclose(maps);
        return static_cast<std::uintptr_t>(high);
    }
    std::fclose(maps);
    return 0;
}

struct WorkerContext {
    std::atomic<bool> queried{false};
    void* local = nullptr;
    void* start = nullptr;
    void* end = nullptr;
    int result = -1;
};

static void* APS5_VABI Worker(void* arg) {
    auto& context = *static_cast<WorkerContext*>(arg);
    int local = 0;
    context.local = &local;
    context.result = sceKernelIsStack(&local, &context.start, &context.end);
    Require(MappingEnd(reinterpret_cast<std::uintptr_t>(context.end) - 1) >= reinterpret_cast<std::uintptr_t>(context.end) + 0x10000);
    context.queried.store(true);
    return nullptr;
}

struct Walk {
    unsigned frames = 0;
    std::uintptr_t highestCfa = 0;
    std::uintptr_t lastIp = 0;
};

static _Unwind_Reason_Code APS5_VABI CountFrame(_Unwind_Context* context, void* argument) {
    auto& walk = *static_cast<Walk*>(argument);
    ++walk.frames;
    const auto cfa = static_cast<std::uintptr_t>(_Unwind_GetCFA_nid_postfix(context));
    if (cfa > walk.highestCfa) walk.highestCfa = cfa;
    walk.lastIp = static_cast<std::uintptr_t>(_Unwind_GetIP_nid_postfix(context));
    return _URC_NO_REASON;
}

static void APS5_VABI Entry(void* arguments) {
    Require(!expectRefusal);
    Require(arguments == &marker);
    int local = 0;
    const auto address = reinterpret_cast<std::uintptr_t>(&local);
    void* start = nullptr;
    void* end = nullptr;
    Require(sceKernelIsStack(&local, &start, &end) == 0);
    const auto low = reinterpret_cast<std::uintptr_t>(start);
    const auto high = reinterpret_cast<std::uintptr_t>(end);
    Require(high == ConsoleMainStackTop);
    Require(low <= address && address < high);
    Require(high - low >= SmallestStack);
    Require(Permissions(low) == 'w' && Permissions(high - 1) == 'w');
    Require(Permissions(low - 1) == '-');
    Require(Permissions(high) == 'w');
    Require(MappingEnd(high - 1) >= high + 0x10000);
    auto* const above = reinterpret_cast<volatile unsigned char*>(high);
    const unsigned char saved = *above;
    *above = 0x5a;
    Require(*above == 0x5a);
    *above = saved;

    const auto self = scePthreadSelf();
    Require(!initialThread || self == initialThread);
    PthreadAttr attributes = nullptr;
    Require(scePthreadAttrInit(&attributes) == 0);
    Require(scePthreadAttrGet(self, &attributes) == 0);
    void* reportedStart = nullptr;
    std::size_t reportedSize = 0;
    Require(scePthreadAttrGetstack(&attributes, &reportedStart, &reportedSize) == 0);
    Require(reinterpret_cast<std::uintptr_t>(reportedStart) == low && reportedSize == high - low);
    Require(pthread_attr_get_np_nid_postfix(self, &attributes) == 0);
    Require(pthread_attr_getstack_nid_postfix(&attributes, &reportedStart, &reportedSize) == 0);
    Require(reinterpret_cast<std::uintptr_t>(reportedStart) == low && reportedSize == high - low);
    Require(scePthreadAttrDestroy(&attributes) == 0);

    WorkerContext context;
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Worker, &context, nullptr) == 0);
    Require(scePthreadJoin(thread, nullptr) == 0);
    Require(context.queried.load() && context.result == 0);
    Require(reinterpret_cast<std::uintptr_t>(context.end) <= low || reinterpret_cast<std::uintptr_t>(context.start) >= high);

    Walk walk;
    Require(_Unwind_Backtrace_nid_postfix(CountFrame, &walk) == _URC_END_OF_STACK);
    Require(walk.frames >= 2);
    Require(walk.highestCfa <= high);
    Dl_info outermost{};
    Require(dladdr(reinterpret_cast<void*>(walk.lastIp - 1), &outermost) != 0 && outermost.dli_sname != nullptr);
    Require(std::strcmp(outermost.dli_sname, "Aps5CallOnGuestMainStack_nid_no_patch") == 0);
    std::exit(0);
}

static void RefusesAnOverlap() {
    constexpr std::size_t Bytes = 0x4000;
    constexpr std::uint32_t Pattern = 0xa55a1234u;
    void* sentinel = reinterpret_cast<void*>(ConsoleMainStackTop - 0x10000);
    Require(sceKernelMapFlexibleMemory(&sentinel, Bytes, 3, 0x10) == 0);
    Require(reinterpret_cast<std::uintptr_t>(sentinel) == ConsoleMainStackTop - 0x10000);
    auto* words = static_cast<std::uint32_t*>(sentinel);
    for (std::size_t i = 0; i < Bytes / 4; ++i) words[i] = Pattern;
    bool refused = false;
    expectRefusal = true;
    try {
        EnterGuestMainStack_nid_no_patch(&marker, Entry);
    } catch (const std::runtime_error& error) {
        refused = std::string(error.what()).find("overlaps a guest mapping") != std::string::npos;
    }
    expectRefusal = false;
    Require(refused);
    Require(Permissions(reinterpret_cast<std::uintptr_t>(sentinel)) == 'w');
    for (std::size_t i = 0; i < Bytes / 4; ++i) Require(words[i] == Pattern);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(sentinel), Bytes) == 0);
}

int main(int argc, char** argv) {
    Require(argc == 1 || (argc == 2 && std::string(argv[1]) == "adopted"));
    if (argc == 2) initialThread = scePthreadSelf();
    RefusesAnOverlap();
    EnterGuestMainStack_nid_no_patch(&marker, Entry);
}
