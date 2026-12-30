#include "prx/libSceIpmi/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::size_t ObjectSize = 0x180;
constexpr std::size_t ClientConfigBytes = 0x158;
constexpr auto UnmappedAddress = static_cast<std::uintptr_t>(1);

struct Store {
    std::size_t offset;
    std::size_t size;
    std::uint64_t value;
};

using Construct = void (APS5_VABI*)(void*);

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libSceIpmi config default: %s\n", message);
    std::abort();
}

template <typename ConstructFn>
void ExpectWithFill(ConstructFn construct, std::initializer_list<Store> stores, unsigned char fill, const char* name) {
    alignas(8) unsigned char object[ObjectSize];
    alignas(8) unsigned char expected[ObjectSize];
    std::memset(object, fill, sizeof(object));
    std::memset(expected, fill, sizeof(expected));
    for (const Store& store : stores) {
        for (std::size_t index = 0; index < store.size; ++index) {
            expected[store.offset + index] = static_cast<unsigned char>(store.value >> (8 * (index % 8)));
        }
    }
    construct(object);
    for (std::size_t index = 0; index < ObjectSize; ++index) {
        if (object[index] != expected[index]) {
            std::fprintf(stderr, "%s: byte 0x%zx is 0x%02x, expected 0x%02x\n", name, index, object[index], expected[index]);
            std::abort();
        }
    }
}

template <typename ConstructFn>
void Expect(ConstructFn construct, std::initializer_list<Store> stores, const char* name) {
    for (const unsigned char fill : {static_cast<unsigned char>(0x00), static_cast<unsigned char>(0x5a), static_cast<unsigned char>(0xff)}) {
        ExpectWithFill(construct, stores, fill, name);
    }
}

template <typename TAction>
bool Faults(TAction&& action) {
    try {
        action();
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

std::size_t PageBytes() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

unsigned char* MapPages(std::size_t bytes, bool writable) {
#ifdef _WIN32
    const DWORD protection = writable ? PAGE_READWRITE : PAGE_READONLY;
    return static_cast<unsigned char*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, protection));
#else
    const int protection = writable ? (PROT_READ | PROT_WRITE) : PROT_READ;
    void* memory = mmap(nullptr, bytes, protection, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return memory == MAP_FAILED ? nullptr : static_cast<unsigned char*>(memory);
#endif
}

void UnmapPages(unsigned char* memory, std::size_t bytes) {
#ifdef _WIN32
    (void)bytes;
    VirtualFree(memory, 0, MEM_RELEASE);
#else
    munmap(memory, bytes);
#endif
}

bool ProtectReadOnly(unsigned char* memory, std::size_t bytes) {
#ifdef _WIN32
    DWORD previous = 0;
    return VirtualProtect(memory, bytes, PAGE_READONLY, &previous) != 0;
#else
    return mprotect(memory, bytes, PROT_READ) == 0;
#endif
}

bool UnmapSecondPage(unsigned char* memory, std::size_t page) {
#ifdef _WIN32
    return VirtualFree(memory + page, page, MEM_DECOMMIT) != 0;
#else
    return munmap(memory + page, page) == 0;
#endif
}

void ExpectFaults(Construct construct, void* self, const char* message) {
    Require(Faults([&] { construct(self); }), message);
}

void CheckConstructorFaults(Construct construct, std::size_t bytes, const char* name) {
    ExpectFaults(construct, nullptr, name);
    ExpectFaults(construct, reinterpret_cast<void*>(UnmappedAddress), name);

    const std::size_t page = PageBytes();
    unsigned char* readOnly = MapPages(page, true);
    Require(readOnly != nullptr, "could not map a config object to protect");
    std::memset(readOnly, 0x5a, page);
    Require(ProtectReadOnly(readOnly, page), "could not make the config object read-only");
    ExpectFaults(construct, readOnly, name);
    Require(readOnly[0] == 0x5a, "a read-only config object was modified");
    UnmapPages(readOnly, page);

    unsigned char* partial = MapPages(page * 2, true);
    Require(partial != nullptr, "could not map a partial config object");
    Require(UnmapSecondPage(partial, page), "could not unmap the second page of a partial config object");
    unsigned char* straddling = partial + page - (bytes / 2);
    std::memset(partial, 0x5a, page);
    ExpectFaults(construct, straddling, name);
#ifdef _WIN32
    VirtualFree(partial, 0, MEM_RELEASE);
#else
    munmap(partial, page);
#endif

    unsigned char* spanning = MapPages(page * 2, true);
    Require(spanning != nullptr, "could not map a straddling writable config object");
    unsigned char* crossing = spanning + page - (bytes / 2);
    std::memset(spanning, 0x5a, page * 2);
    construct(crossing);
    UnmapPages(spanning, page * 2);
}

}

int main() {
    for (auto construct : {_ZN4IPMI6Client6Config26SyncMethodInvocationConfigC1Ev, _ZN4IPMI6Client6Config26SyncMethodInvocationConfigC2Ev,
                           _ZN4IPMI6Client6Config27AsyncMethodInvocationConfigC1Ev, _ZN4IPMI6Client6Config27AsyncMethodInvocationConfigC2Ev}) {
        Expect(construct, {{0x00, 4, 1}, {0x08, 8, 0xf00}, {0x10, 8, 0xf00}}, "method invocation config");
        CheckConstructorFaults(construct, 0x18, "method invocation config rejected an invalid this");
    }
    for (auto construct : {_ZN4IPMI6Client6Config14MsgQueueConfigC1Ev, _ZN4IPMI6Client6Config14MsgQueueConfigC2Ev}) {
        Expect(construct, {{0x00, 4, 0}, {0x08, 0x100, 0}}, "message queue config");
        CheckConstructorFaults(construct, 0x108, "message queue config rejected an invalid this");
    }
    for (auto construct : {_ZN4IPMI6Server6ConfigC1Ev, _ZN4IPMI6Server6ConfigC2Ev}) {
        Expect(construct, {{0x00, 8, 0xf00}, {0x08, 8, 0xf00}, {0x10, 8, 0}, {0x18, 2, 0}, {0x32, 2, 0}}, "server config");
        CheckConstructorFaults(construct, 0x34, "server config rejected an invalid this");
    }
    for (auto construct : {_ZN4IPMI6Client6ConfigC1Ev, _ZN4IPMI6Client6ConfigC2Ev}) {
        Expect(construct,
               {{0x00, 1, 0}, {0x19, 1, 0}, {0x1c, 8, 0x100000000}, {0x28, 8, 0xf00}, {0x30, 8, 0xf00}, {0x38, 4, 1}, {0x40, 8, 0xf00},
                {0x48, 8, 0xf00}, {0x50, 4, 0}, {0x58, 0x100, 0}},
               "client config");
        CheckConstructorFaults(construct, ClientConfigBytes, "client config rejected an invalid this");
    }

    Require(_ZN4IPMI6Client6Config14MsgQueueConfig20estimateMsgQueueSizeEmj(0, 0) == 0, "no messages need no queue");
    Require(_ZN4IPMI6Client6Config14MsgQueueConfig20estimateMsgQueueSizeEmj(0xf00, 0) == 0, "zero messages ignore message size");
    Require(_ZN4IPMI6Client6Config14MsgQueueConfig20estimateMsgQueueSizeEmj(0, 1) == 0x10, "a message carries a 0x10-byte header");
    Require(_ZN4IPMI6Client6Config14MsgQueueConfig20estimateMsgQueueSizeEmj(0xf00, 4) == 0x3c40, "four 0xf00-byte messages");
    Require(_ZN4IPMI6Client6Config14MsgQueueConfig20estimateMsgQueueSizeEmj(0x100000000, 2) == 0x200000020, "the size is not truncated to 32 bits");
    Require(_ZN4IPMI6Client6Config14MsgQueueConfig20estimateMsgQueueSizeEmj(0xfffffffffffffff8, 1) == 8, "the header addition wraps");
    Require(_ZN4IPMI6Client6Config14MsgQueueConfig20estimateMsgQueueSizeEmj(1, 0xffffffff) == 0x10ffffffef, "the count is unsigned");

    std::puts("libSceIpmi config default checks passed");
    return 0;
}
