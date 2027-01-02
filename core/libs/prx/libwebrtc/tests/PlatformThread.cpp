#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/General.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc PlatformThread check failed at line %u\n", location.line());
    std::abort();
}

template<typename TException, typename TAction> void RequireThrows(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const TException&) {
        return;
    }
    Require(false, location);
}

template<typename TAction>
void RequireFault(TAction action, const char* function, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const GuestFaultError& error) {
        Require(std::strstr(error.what(), function) != nullptr && std::strstr(error.what(), "faults on") != nullptr, location);
        return;
    }
    Require(false, location);
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_READONLY, &oldProtect) != 0);
        Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base + pageSize, pageSize, PROT_READ) == 0);
        Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 3);
#endif
    }

    void WriteReadOnly(std::size_t offset, const void* data, std::size_t size) const {
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(ReadOnly(), pageSize, PAGE_READWRITE, &oldProtect) != 0);
        std::memcpy(ReadOnly() + offset, data, size);
        Require(VirtualProtect(ReadOnly(), pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        Require(mprotect(ReadOnly(), pageSize, PROT_READ | PROT_WRITE) == 0);
        std::memcpy(ReadOnly() + offset, data, size);
        Require(mprotect(ReadOnly(), pageSize, PROT_READ) == 0);
#endif
    }

    unsigned char* ReadOnly() const { return base + pageSize; }
    unsigned char* Guard() const { return base + pageSize * 2; }
};

const int vtable = 0;
void* joined = nullptr;
int joins = 0;
int joinResult = 0;

int APS5_VABI RecordJoin(void* thread, void**) {
    joined = thread;
    ++joins;
    return joinResult;
}

void ResetJoins(int result) {
    joined = nullptr;
    joins = 0;
    joinResult = result;
}

WebRtcPlatformThread Thread(void* handle, bool hasHandle, bool joinable) {
    WebRtcPlatformThread thread;
    std::memset(&thread, 0xA5, sizeof(thread));
    thread.vtable = &vtable;
    thread.handle = handle;
    thread.hasHandle = hasHandle;
    thread.joinable = joinable;
    return thread;
}

void TestFinalize() {
    int handle = 0;
    WebRtcPlatformThread empty = Thread(nullptr, false, true);
    _ZN3rtc14PlatformThread8FinalizeEv_nid_postfix(&empty);
    Require(!empty.hasHandle && empty.joinable);

    WebRtcPlatformThread detached = Thread(&handle, true, false);
    _ZN3rtc14PlatformThread8FinalizeEv_nid_postfix(&detached);
    Require(!detached.hasHandle && detached.handle == &handle && !detached.joinable);
    _ZN3rtc14PlatformThread8FinalizeEv_nid_postfix(&detached);
    Require(!detached.hasHandle);

    ResetJoins(0);
    _ZN3rtc14PlatformThread8FinalizeEv_nid_postfix(&detached);
    Require(joins == 0 && detached.vtable == &vtable);
}

void TestJoin() {
    int handle = 0;
    ResetJoins(0);
    WebRtcPlatformThread joinable = Thread(&handle, true, true);
    _ZN3rtc14PlatformThread8FinalizeEv_nid_postfix(&joinable);
    Require(joins == 1 && joined == &handle && !joinable.hasHandle && joinable.joinable && joinable.vtable == &vtable);
    _ZN3rtc14PlatformThread8FinalizeEv_nid_postfix(&joinable);
    Require(joins == 1);

    ResetJoins(0);
    WebRtcPlatformThread destroyed = Thread(&handle, true, true);
    _ZN3rtc14PlatformThreadD1Ev_nid_postfix(&destroyed);
    Require(joins == 1 && joined == &handle && !destroyed.hasHandle);

    ResetJoins(3);
    WebRtcPlatformThread failing = Thread(&handle, true, true);
    RequireThrows<std::runtime_error>([&] { _ZN3rtc14PlatformThread8FinalizeEv_nid_postfix(&failing); });
    Require(joins == 1);
}

void TestDestructor() {
    int handle = 0;
    WebRtcPlatformThread detached = Thread(&handle, true, false);
    _ZN3rtc14PlatformThreadD1Ev_nid_postfix(&detached);
    Require(!detached.hasHandle);
    WebRtcPlatformThread empty = Thread(nullptr, false, false);
    _ZN3rtc14PlatformThreadD1Ev_nid_postfix(&empty);
    Require(!empty.hasHandle);
}

void TestMoveAssignment() {
    int first = 0;
    int second = 0;
    WebRtcPlatformThread target = Thread(&first, true, false);
    WebRtcPlatformThread source = Thread(&second, true, true);
    Require(_ZN3rtc14PlatformThreadaSEOS0__nid_postfix(&target, &source) == &target);
    Require(target.handle == &second && target.hasHandle && target.joinable);
    Require(!source.hasHandle && source.joinable);

    WebRtcPlatformThread emptyTarget = Thread(nullptr, false, false);
    WebRtcPlatformThread emptySource = Thread(nullptr, false, true);
    _ZN3rtc14PlatformThreadaSEOS0__nid_postfix(&emptyTarget, &emptySource);
    Require(!emptyTarget.hasHandle && emptyTarget.joinable && !emptySource.hasHandle);

    Require(target.vtable == &vtable && source.vtable == &vtable);

    ResetJoins(0);
    WebRtcPlatformThread busy = Thread(&first, true, true);
    WebRtcPlatformThread other = Thread(&second, true, false);
    _ZN3rtc14PlatformThreadaSEOS0__nid_postfix(&busy, &other);
    Require(joins == 1 && joined == &first);
    Require(busy.handle == &second && busy.hasHandle && !busy.joinable && !other.hasHandle);
}

void TestNullThreadsThrow() {
    WebRtcPlatformThread thread = Thread(nullptr, false, false);
    RequireThrows<std::invalid_argument>([] { _ZN3rtc14PlatformThread8FinalizeEv_nid_postfix(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZN3rtc14PlatformThreadD1Ev_nid_postfix(nullptr); });
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc14PlatformThreadaSEOS0__nid_postfix(nullptr, &thread); });
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc14PlatformThreadaSEOS0__nid_postfix(&thread, nullptr); });
}

void TestFaults() {
    GuardedPages pages;
    int handle = 0;
    int second = 0;
    WebRtcPlatformThread source = Thread(&second, true, true);
    unsigned char sourceBefore[sizeof(source)];
    std::memcpy(sourceBefore, &source, sizeof(source));
    ResetJoins(0);
    errno = 71;
    RequireFault([&] { _ZN3rtc14PlatformThread8FinalizeEv_nid_postfix(reinterpret_cast<WebRtcPlatformThread*>(pages.Guard())); }, "PlatformThread::Finalize requires a thread");
    Require(errno == 71 && joins == 0);
    errno = 71;
    RequireFault([&] { _ZN3rtc14PlatformThreadD1Ev_nid_postfix(reinterpret_cast<WebRtcPlatformThread*>(pages.Guard())); }, "PlatformThread::~PlatformThread requires a thread");
    Require(errno == 71 && joins == 0);
    errno = 71;
    RequireFault([&] { _ZN3rtc14PlatformThreadaSEOS0__nid_postfix(reinterpret_cast<WebRtcPlatformThread*>(pages.Guard()), &source); }, "PlatformThread::operator= requires a thread");
    Require(errno == 71 && joins == 0 && std::memcmp(&source, sourceBefore, sizeof(source)) == 0);

    WebRtcPlatformThread joinable = Thread(&handle, true, true);
    unsigned char joinableBefore[sizeof(joinable)];
    std::memcpy(joinableBefore, &joinable, sizeof(joinable));
    errno = 71;
    RequireFault([&] { _ZN3rtc14PlatformThreadaSEOS0__nid_postfix(&joinable, reinterpret_cast<WebRtcPlatformThread*>(pages.Guard())); }, "PlatformThread::operator= requires a source");
    Require(errno == 71 && joins == 0 && std::memcmp(&joinable, joinableBefore, sizeof(joinable)) == 0);

    WebRtcPlatformThread detached = Thread(&handle, true, false);
    pages.WriteReadOnly(0, &detached, sizeof(detached));
    auto* const readOnlyTarget = reinterpret_cast<WebRtcPlatformThread*>(pages.ReadOnly());
    unsigned char detachedBefore[sizeof(detached)];
    std::memcpy(detachedBefore, readOnlyTarget, sizeof(detached));
    ResetJoins(0);
    errno = 71;
    RequireFault([&] { _ZN3rtc14PlatformThreadaSEOS0__nid_postfix(readOnlyTarget, &source); }, "PlatformThread::operator= requires a thread");
    Require(errno == 71 && joins == 0 && std::memcmp(readOnlyTarget, detachedBefore, sizeof(detachedBefore)) == 0);
    Require(std::memcmp(&source, sourceBefore, sizeof(source)) == 0);

    WebRtcPlatformThread empty = Thread(nullptr, false, false);
    pages.WriteReadOnly(0, &empty, sizeof(empty));
    unsigned char emptyBefore[sizeof(empty)];
    std::memcpy(emptyBefore, readOnlyTarget, sizeof(empty));
    errno = 71;
    RequireFault([&] { _ZN3rtc14PlatformThreadaSEOS0__nid_postfix(readOnlyTarget, &source); }, "PlatformThread::operator= requires a thread");
    Require(errno == 71 && joins == 0 && std::memcmp(readOnlyTarget, emptyBefore, sizeof(emptyBefore)) == 0);
    Require(std::memcmp(&source, sourceBefore, sizeof(source)) == 0);
}

}

int main() {
    RegisterPthreadJoin_nid_no_patch(RecordJoin);
    TestFinalize();
    TestJoin();
    TestDestructor();
    TestMoveAssignment();
    TestNullThreadsThrow();
    TestFaults();
    return 0;
}
