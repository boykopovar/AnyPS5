#include "prx/libwebrtc/libwebrtc.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#ifdef __linux__
#include "prx/libc/include/specifics/linux/HostMapping.hpp"
#include <fcntl.h>
#include <sys/resource.h>
#endif
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc AudioState::Config check failed at line %u\n", location.line());
    std::abort();
}

void TestConstructorClearsEveryReference() {
    WebRtcAudioStateConfig config;
    std::memset(&config, 0xA5, sizeof(config));
    _ZN6webrtc10AudioState6ConfigC1Ev_nid_postfix(&config);
    Require(config.audioMixer == nullptr);
    Require(config.audioProcessing == nullptr);
    Require(config.audioDeviceModule == nullptr);
    Require(config.asyncAudioProcessingFactory == nullptr);
}

void TestNullConfigThrows() {
    try {
        _ZN6webrtc10AudioState6ConfigC1Ev_nid_postfix(nullptr);
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false);
}

}

struct FakeReference {
    const void* const* vtable;
    char name;
};

char calls[16];
int callCount;

void APS5_VABI FakeAddRef(const FakeReference* object) {
    calls[callCount++] = static_cast<char>(object->name - 'a' + 'A');
}

int APS5_VABI FakeRelease(const FakeReference* object) {
    calls[callCount++] = object->name;
    return 1;
}

const void* const FakeVtable[] = {
    reinterpret_cast<const void*>(&FakeAddRef),
    reinterpret_cast<const void*>(&FakeRelease),
};

void TestDestructorReleasesInReverseOrder() {
    FakeReference mixer{FakeVtable, 'm'};
    FakeReference processing{FakeVtable, 'p'};
    FakeReference device{FakeVtable, 'd'};
    FakeReference factory{FakeVtable, 'f'};
    WebRtcAudioStateConfig config{&mixer, &processing, &device, &factory};
    callCount = 0;
    _ZN6webrtc10AudioState6ConfigD1Ev_nid_postfix(&config);
    Require(callCount == 4);
    Require(std::memcmp(calls, "fdpm", 4) == 0);
}

void TestDestructorSkipsNullReferences() {
    FakeReference processing{FakeVtable, 'p'};
    WebRtcAudioStateConfig config{};
    _ZN6webrtc10AudioState6ConfigC1Ev_nid_postfix(&config);
    callCount = 0;
    _ZN6webrtc10AudioState6ConfigD1Ev_nid_postfix(&config);
    Require(callCount == 0);
    config.audioProcessing = &processing;
    _ZN6webrtc10AudioState6ConfigD1Ev_nid_postfix(&config);
    Require(callCount == 1 && calls[0] == 'p');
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
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
        Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base, pageSize, PROT_READ) == 0);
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

    unsigned char* ReadOnly() const { return base; }
    unsigned char* Guard() const { return base + pageSize * 2; }
};

template<typename Fn>
void RequireThrowsInvalidArgument(Fn&& fn) {
    bool threw = false;
    try {
        fn();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

void TestGuardedPointers() {
    GuardedPages pages;
    auto* guardConfig = reinterpret_cast<WebRtcAudioStateConfig*>(pages.Guard());
    auto* roConfig = reinterpret_cast<WebRtcAudioStateConfig*>(pages.ReadOnly());
    auto* straddlingConfig = reinterpret_cast<WebRtcAudioStateConfig*>(pages.Guard() - sizeof(void*));

    errno = EAGAIN;
    RequireThrowsInvalidArgument([&] { _ZN6webrtc10AudioState6ConfigC1Ev_nid_postfix(guardConfig); });
    RequireThrowsInvalidArgument([&] { _ZN6webrtc10AudioState6ConfigC1Ev_nid_postfix(roConfig); });
    RequireThrowsInvalidArgument([&] { _ZN6webrtc10AudioState6ConfigC1Ev_nid_postfix(straddlingConfig); });
    RequireThrowsInvalidArgument([&] { _ZN6webrtc10AudioState6ConfigD1Ev_nid_postfix(nullptr); });
    RequireThrowsInvalidArgument([&] { _ZN6webrtc10AudioState6ConfigD1Ev_nid_postfix(guardConfig); });
    RequireThrowsInvalidArgument([&] { _ZN6webrtc10AudioState6ConfigD1Ev_nid_postfix(straddlingConfig); });

    FakeReference goodFactory{FakeVtable, 'f'};
    FakeReference badVtableObj{reinterpret_cast<const void* const*>(pages.Guard()), 'm'};
    callCount = 0;
    WebRtcAudioStateConfig badVtableConfig{&badVtableObj, nullptr, nullptr, &goodFactory};
    RequireThrowsInvalidArgument([&] { _ZN6webrtc10AudioState6ConfigD1Ev_nid_postfix(&badVtableConfig); });
    Require(callCount == 0);

    const void* const nonExecVtable[] = {
        reinterpret_cast<const void*>(&FakeAddRef),
        reinterpret_cast<const void*>(pages.ReadOnly()),
    };
    FakeReference nonExecObj{nonExecVtable, 'm'};
    WebRtcAudioStateConfig nonExecConfig{&nonExecObj, nullptr, nullptr, &goodFactory};
    RequireThrowsInvalidArgument([&] { _ZN6webrtc10AudioState6ConfigD1Ev_nid_postfix(&nonExecConfig); });
    Require(callCount == 0);

    WebRtcAudioStateConfig badRefObjConfig{pages.Guard(), nullptr, nullptr, &goodFactory};
    RequireThrowsInvalidArgument([&] { _ZN6webrtc10AudioState6ConfigD1Ev_nid_postfix(&badRefObjConfig); });
    Require(callCount == 0);

    Require(errno == EAGAIN);
}

#ifdef __linux__
void TestDescriptorExhaustion() {
    if (HostMapping::QueryFd() < 0) return;
    rlimit saved{};
    Require(getrlimit(RLIMIT_NOFILE, &saved) == 0);
    rlimit tightened = saved;
    if (tightened.rlim_cur > 64) tightened.rlim_cur = 64;
    if (setrlimit(RLIMIT_NOFILE, &tightened) != 0) return;
    std::vector<int> opened;
    while (true) {
        const int fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
        if (fd < 0) break;
        opened.push_back(fd);
    }
    const bool exhausted = errno == EMFILE;
    FakeReference factory{FakeVtable, 'f'};
    WebRtcAudioStateConfig config{nullptr, nullptr, nullptr, &factory};
    callCount = 0;
    bool threw = false;
    try {
        _ZN6webrtc10AudioState6ConfigD1Ev_nid_postfix(&config);
    } catch (...) {
        threw = true;
    }
    for (int fd : opened) close(fd);
    Require(setrlimit(RLIMIT_NOFILE, &saved) == 0);
    Require(exhausted && !threw && callCount == 1 && calls[0] == 'f');
}
#endif

int main() {
    TestConstructorClearsEveryReference();
    TestNullConfigThrows();
    TestDestructorReleasesInReverseOrder();
    TestDestructorSkipsNullReferences();
    TestGuardedPointers();
#ifdef __linux__
    TestDescriptorExhaustion();
#endif
    return 0;
}
