#include "prx/libSceJsc/libSceJsc.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string_view>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "JSC::FreeList check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

using Jsc::HeapAbi::FreeCell;
using Jsc::HeapAbi::FreeList;

FreeList Filled() {
    return {0x1111, 0x2222, reinterpret_cast<char*>(0x3333), 44, 55, 64};
}

template<typename TFunction>
bool Throws(TFunction function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

template<typename Function>
bool GuestFaults(Function function) {
    try {
        function();
    } catch (const GuestFaultError& error) {
        const std::string_view message = error.what();
        return message.find("faults on") != std::string_view::npos && message.find("unwritable FreeList") != std::string_view::npos;
    }
    return false;
}

std::size_t HostPageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

unsigned char* MapPage() {
    const std::size_t bytes = HostPageSize();
#ifdef _WIN32
    void* const page = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(page != nullptr);
#else
    void* const mapped = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    void* const page = mapped;
#endif
    return static_cast<unsigned char*>(page);
}

void ProtectReadOnly(void* page) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, HostPageSize(), PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(page, HostPageSize(), PROT_READ) == 0);
#endif
}

void UnmapPage(void* page) {
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(page, HostPageSize()) == 0);
#endif
}

bool SameFields(const FreeList& left, const FreeList& right) {
    return left.scrambledHead == right.scrambledHead && left.secret == right.secret &&
        left.payloadEnd == right.payloadEnd && left.remaining == right.remaining &&
        left.originalSize == right.originalSize && left.cellSize == right.cellSize;
}

void TestBump() {
    alignas(16) char payload[256]{};
    FreeList list = Filled();
    _ZN3JSC8FreeList14initializeBumpEPcj(&list, payload + 256, 192);
    Require(list.scrambledHead == 0);
    Require(list.secret == 0);
    Require(list.payloadEnd == payload + 256);
    Require(list.remaining == 192);
    Require(list.originalSize == 192);
    Require(list.cellSize == 64);

    list = Filled();
    _ZN3JSC8FreeList14initializeBumpEPcj(&list, nullptr, 0);
    Require(list.scrambledHead == 0 && list.secret == 0 && !list.payloadEnd);
    Require(list.remaining == 0 && list.originalSize == 0 && list.cellSize == 64);
}

void TestList() {
    alignas(16) unsigned char cells[64]{};
    auto* head = reinterpret_cast<FreeCell*>(cells);
    const std::uintptr_t secret = 0xA5A5F00DCAFEBEEFull;
    FreeList list = Filled();
    _ZN3JSC8FreeList14initializeListEPNS_8FreeCellEmj(&list, head, secret, 4096);
    Require(list.scrambledHead == (reinterpret_cast<std::uintptr_t>(head) ^ secret));
    Require((list.scrambledHead ^ list.secret) == reinterpret_cast<std::uintptr_t>(head));
    Require(list.secret == secret);
    Require(!list.payloadEnd);
    Require(list.remaining == 0);
    Require(list.originalSize == 4096);
    Require(list.cellSize == 64);

    list = Filled();
    _ZN3JSC8FreeList14initializeListEPNS_8FreeCellEmj(&list, nullptr, secret, 0);
    Require(list.scrambledHead == secret);
    Require((list.scrambledHead ^ list.secret) == 0);
    Require(list.originalSize == 0 && list.cellSize == 64);

    list = Filled();
    _ZN3JSC8FreeList14initializeListEPNS_8FreeCellEmj(&list, head, 0, 32);
    Require(list.scrambledHead == reinterpret_cast<std::uintptr_t>(head));
    Require(list.secret == 0 && list.originalSize == 32);
}

void TestNull() {
    Require(Throws([] { _ZN3JSC8FreeList14initializeBumpEPcj(nullptr, nullptr, 1); }));
    Require(Throws([] { _ZN3JSC8FreeList14initializeListEPNS_8FreeCellEmj(nullptr, nullptr, 1, 1); }));
}

void TestUnwritable() {
    const FreeList saved = Filled();
    auto* const list = reinterpret_cast<FreeList*>(MapPage());
    *list = saved;
    ProtectReadOnly(list);
    errno = 71;
    Require(GuestFaults([&] { _ZN3JSC8FreeList14initializeBumpEPcj(list, reinterpret_cast<char*>(std::uintptr_t{0x4000}), 128); }));
    Require(errno == 71);
    Require(SameFields(*list, saved));
    errno = 71;
    Require(GuestFaults([&] { _ZN3JSC8FreeList14initializeListEPNS_8FreeCellEmj(list, reinterpret_cast<FreeCell*>(std::uintptr_t{0x5000}), 0x1234, 256); }));
    Require(errno == 71);
    Require(SameFields(*list, saved));
    UnmapPage(list);
}

}  // namespace

int main() {
    TestBump();
    TestList();
    TestNull();
    TestUnwritable();
    std::puts("libSceJsc JSC::FreeList passed");
    return 0;
}
