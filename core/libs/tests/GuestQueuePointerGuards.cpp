#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#if defined(__linux__) && defined(__x86_64__)
#include "prx/libc/include/specifics/linux/GuestFaultCopy.hpp"
#endif
#include <unistd.h>
#endif

static void Require(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "Queue pointer guard failed at line %d\n", line);
        std::abort();
    }
}
#define Check(value) Require((value), __LINE__)

struct Links {
    void* forward;
    void* back;
};

class Pages {
    unsigned char* allocation;
    std::size_t size;
public:
    Pages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        allocation = static_cast<unsigned char*>(VirtualAlloc(nullptr, size * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Check(allocation != nullptr);
        DWORD previous;
        Check(VirtualProtect(allocation + size, size, PAGE_NOACCESS, &previous) != 0);
#else
        const long page = sysconf(_SC_PAGESIZE);
        Check(page > 0);
        size = static_cast<std::size_t>(page);
        allocation = static_cast<unsigned char*>(mmap(nullptr, size * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Check(allocation != MAP_FAILED);
        Check(mprotect(allocation + size, size, PROT_NONE) == 0);
#endif
        char value = 0;
        Check(!GuestCopyIn_nid_no_patch(&value, End(), 1));
        Check(!GuestWritable_nid_no_patch(End(), 1));
    }
    ~Pages() {
#ifdef _WIN32
        Check(VirtualFree(allocation, 0, MEM_RELEASE) != 0);
#else
        Check(munmap(allocation, size * 2) == 0);
#endif
    }
    unsigned char* Start() { return allocation; }
    unsigned char* End() { return allocation + size; }
    void ReadOnlyTail(const Links& value) {
#ifdef _WIN32
        DWORD previous;
        Check(VirtualProtect(allocation + size, size, PAGE_READWRITE, &previous) != 0);
#else
        Check(mprotect(allocation + size, size, PROT_READ | PROT_WRITE) == 0);
#endif
        std::memcpy(End() - sizeof(void*), &value, sizeof(value));
#ifdef _WIN32
        Check(VirtualProtect(allocation + size, size, PAGE_READONLY, &previous) != 0);
#else
        Check(mprotect(allocation + size, size, PROT_READ) == 0);
#endif
    }
    void ReadOnly() {
#ifdef _WIN32
        DWORD previous;
        Check(VirtualProtect(allocation, size, PAGE_READONLY, &previous) != 0);
#else
        Check(mprotect(allocation, size, PROT_READ) == 0);
#endif
        Check(!GuestWritable_nid_no_patch(Start(), sizeof(Links)));
    }
};

template <typename TCall>
static void Faults(const char* function, TCall call) {
    const auto before = NotImplementedCalls_nid_no_patch();
    errno = 73;
    bool faulted = false;
    try {
        call();
    } catch (const std::runtime_error& error) {
        const std::string_view message(error.what());
        faulted = message.find(function) != std::string_view::npos && message.find("faults on") != std::string_view::npos;
    }
    const int afterErrno = errno;
    Check(faulted);
    Check(afterErrno == 73);
    Check(NotImplementedCalls_nid_no_patch() == before);
}

static void InsqueGuards() {
    Pages pages;
    Links previous{};
    Links next{};
    Links element{&next, &previous};
    auto faults = [&](void* elem, void* pred) {
        Faults("insque_nid_postfix", [&] { insque_nid_postfix(elem, pred); });
    };
    faults(pages.End(), nullptr);
    faults(&element, pages.End());
    Check(element.forward == &next && element.back == &previous);
    void* overflow = reinterpret_cast<void*>(std::numeric_limits<std::uintptr_t>::max() - 3);
    faults(overflow, nullptr);
    faults(&element, overflow);
    for (void* badNext : {static_cast<void*>(pages.End()), static_cast<void*>(pages.End() - sizeof(void*)), overflow}) {
        previous.forward = badNext;
        faults(&element, &previous);
        Check(previous.forward == badNext && previous.back == nullptr);
        Check(element.forward == &next && element.back == &previous);
    }
    void* prefix = &previous;
    auto* split = pages.End() - sizeof(void*);
    std::memcpy(split, &prefix, sizeof(prefix));
    faults(split, nullptr);
    void* observed;
    std::memcpy(&observed, split, sizeof(observed));
    Check(observed == prefix);
    faults(split, &previous);
    std::memcpy(&observed, split, sizeof(observed));
    Check(observed == prefix);

    const Links splitValue{&next, &previous};
    pages.ReadOnlyTail(splitValue);
    faults(split, nullptr);
    Links splitObserved{};
    std::memcpy(&splitObserved, split, sizeof(splitObserved));
    Check(splitObserved.forward == splitValue.forward && splitObserved.back == splitValue.back);

    auto* readonly = reinterpret_cast<Links*>(pages.Start());
    *readonly = Links{&next, &previous};
    pages.ReadOnly();
    faults(readonly, nullptr);
    faults(readonly, &previous);
    previous.forward = readonly;
    faults(&element, &previous);
    Check(previous.forward == readonly && previous.back == nullptr);
    Check(element.forward == &next && element.back == &previous);
    Check(readonly->forward == &next && readonly->back == &previous);
    faults(&element, readonly);
    Check(next.forward == nullptr && next.back == nullptr);
    Check(element.forward == &next && element.back == &previous);
}

static void RemqueGuards() {
    Pages pages;
    Links previous{};
    Links next{};
    Links element{&next, &previous};
    auto faults = [&](void* elem) {
        Faults("remque_nid_postfix", [&] { remque_nid_postfix(elem); });
    };
    faults(pages.End());
    faults(pages.End() - sizeof(void*));
    void* overflow = reinterpret_cast<void*>(std::numeric_limits<std::uintptr_t>::max() - 3);
    faults(overflow);
    for (void* badNext : {static_cast<void*>(pages.End()), static_cast<void*>(pages.End() - sizeof(void*)), overflow}) {
        element.forward = badNext;
        faults(&element);
        Check(previous.forward == nullptr && previous.back == nullptr);
        Check(element.forward == badNext && element.back == &previous);
    }
    element.forward = &next;
    for (void* badPrevious : {static_cast<void*>(pages.End()), overflow}) {
        element.back = badPrevious;
        faults(&element);
        Check(next.forward == nullptr && next.back == nullptr);
        Check(element.forward == &next && element.back == badPrevious);
    }
    auto* readonly = reinterpret_cast<Links*>(pages.Start());
    *readonly = Links{&next, &previous};
    pages.ReadOnly();
    element = Links{readonly, &previous};
    faults(&element);
    Check(previous.forward == nullptr && previous.back == nullptr);
    element = Links{&next, readonly};
    faults(&element);
    Check(next.forward == nullptr && next.back == nullptr);
    Check(readonly->forward == &next && readonly->back == &previous);
    errno = 73;
    remque_nid_postfix(readonly);
    Check(errno == 73);
    Check(previous.forward == &next && next.back == &previous);
    Check(readonly->forward == &next && readonly->back == &previous);
}

static void BoundariesAndAliases() {
    Pages pages;
    auto* field = pages.End() - sizeof(void*);
    void* pointer = nullptr;
    std::memcpy(field, &pointer, sizeof(pointer));
    Links element{};
    errno = 73;
    insque_nid_postfix(&element, field);
    Check(errno == 73);
    std::memcpy(&pointer, field, sizeof(pointer));
    Check(pointer == &element);
    Check(element.forward == nullptr && element.back == field);
    remque_nid_postfix(&element);
    Check(errno == 73);
    std::memcpy(&pointer, field, sizeof(pointer));
    Check(pointer == nullptr);

    Links one{&one, &one};
    insque_nid_postfix(&one, &one);
    Check(one.forward == &one && one.back == &one);
    remque_nid_postfix(&one);
    Check(one.forward == &one && one.back == &one);
    Links two{&one, &one};
    insque_nid_postfix(&two, &one);
    Check(one.forward == &two && one.back == &two);
    Check(two.forward == &one && two.back == &one);
    remque_nid_postfix(&two);
    Check(one.forward == &one && one.back == &one);
    Check(two.forward == &one && two.back == &one);
    Check(errno == 73);
}

static std::size_t hostWrites = 0;

static void CountHostWrite(std::uintptr_t, std::size_t) {
    ++hostWrites;
}

static void CopyCalls() {
    bool faultCopy = false;
#if defined(__linux__) && defined(__x86_64__)
    faultCopy = GuestFaultCopy::Ready();
#endif
    Links previous{};
    Links next{};
    Links element{};
    previous.forward = &next;
    next.back = &previous;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(CountHostWrite);
    hostWrites = 0;
    errno = 73;
    insque_nid_postfix(&element, &previous);
    const auto insertWrites = hostWrites;
    const int insertErrno = errno;
    Check(previous.forward == &element && next.back == &element);
    Check(element.forward == &next && element.back == &previous);
    hostWrites = 0;
    remque_nid_postfix(&element);
    const auto removeWrites = hostWrites;
    const int removeErrno = errno;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Check(previous.forward == &next && next.back == &previous);
    std::printf("queue host-write calls: insque=%zu remque=%zu fault-copy=%d\n", insertWrites, removeWrites, faultCopy);
    std::fflush(stdout);
    Check(insertErrno == 73 && removeErrno == 73);
    Check(insertWrites == (faultCopy ? 3u : 6u));
    Check(removeWrites == (faultCopy ? 2u : 4u));
}

int main(int argc, char** argv) {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
    if (argc != 2) return 2;
    const std::string_view mode(argv[1]);
    std::fprintf(stderr, "Queue pointer guards: %s\n", argv[1]);
    std::fflush(stderr);
    if (mode == "insque") InsqueGuards();
    else if (mode == "remque") RemqueGuards();
    else if (mode == "valid") BoundariesAndAliases();
    else if (mode == "calls") CopyCalls();
    else return 2;
    return 0;
}
