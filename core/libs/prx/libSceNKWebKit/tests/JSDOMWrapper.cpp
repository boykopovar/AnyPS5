#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

using NKWebKit::WebCoreAbi::JSCellHeader;
using NKWebKit::WebCoreAbi::JSDOMWrapper;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "dom wrapper toWrapped check failed at line %u\n", location.line());
        std::abort();
    }
}

template<typename Fn>
void ThrowsInvalidArgument(Fn&& fn, int testErrno, std::source_location location = std::source_location::current()) {
    errno = testErrno;
    bool caught = false;
    try {
        fn();
    } catch (const std::invalid_argument&) {
        caught = true;
    }
    Require(caught, location);
    Require(errno == testErrno, location);
}

JSDOMWrapper Cell(std::uint8_t type, void* wrapped) {
    JSDOMWrapper cell{};
    cell.cell.type = type;
    cell.wrapped = wrapped;
    return cell;
}

std::uint64_t Value(const JSDOMWrapper* cell) {
    return reinterpret_cast<std::uintptr_t>(cell);
}

void TestTypes() {
    int target = 0;
    for (unsigned type = 0; type < 256; ++type) {
        const JSDOMWrapper cell = Cell(static_cast<std::uint8_t>(type), &target);
        const std::uint64_t value = Value(&cell);
        Require((_ZN7WebCore10JSDocument9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, value) != nullptr) == (type == 0xf9));
        Require((_ZN7WebCore9JSElement9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, value) != nullptr) == (type == 0xf1));
        Require((_ZN7WebCore7JSEvent9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, value) != nullptr) == (type == 0xef));
        Require((_ZN7WebCore6JSNode9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, value) != nullptr) == (type >= 0xf0));
    }
}

void TestReturnedPointers() {
    int documentTarget = 0, elementTarget = 0, eventTarget = 0, textTarget = 0;
    const JSDOMWrapper document = Cell(0xf9, &documentTarget);
    const JSDOMWrapper element = Cell(0xf1, &elementTarget);
    const JSDOMWrapper event = Cell(0xef, &eventTarget);
    const JSDOMWrapper text = Cell(0xf3, &textTarget);
    Require(_ZN7WebCore10JSDocument9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, Value(&document)) == static_cast<void*>(&documentTarget));
    Require(_ZN7WebCore9JSElement9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, Value(&element)) == static_cast<void*>(&elementTarget));
    Require(_ZN7WebCore7JSEvent9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, Value(&event)) == static_cast<void*>(&eventTarget));
    Require(_ZN7WebCore6JSNode9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, Value(&document)) == static_cast<void*>(&documentTarget));
    Require(_ZN7WebCore6JSNode9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, Value(&element)) == static_cast<void*>(&elementTarget));
    Require(_ZN7WebCore6JSNode9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, Value(&text)) == static_cast<void*>(&textTarget));
    Require(_ZN7WebCore10JSDocument9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, Value(&element)) == nullptr);
    Require(_ZN7WebCore9JSElement9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, Value(&text)) == nullptr);
    Require(_ZN7WebCore7JSEvent9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, Value(&text)) == nullptr);
    Require(_ZN7WebCore6JSNode9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, Value(&event)) == nullptr);
}

void TestNonCellValues() {
    const std::uint64_t values[] = {
        0xfffe000000000000ull,
        0xfffe000000000001ull,
        0xfffe0000deadbeefull,
        0x0000000000000002ull,
        0x000000000000000aull,
        0x0000000000000006ull,
        0x0002000000000000ull,
        0x0001000000000000ull,
        0xffff000000000000ull,
    };
    for (const std::uint64_t value : values) {
        const bool isNotCell = (value & 0xfffe000000000002ull) != 0;
        if (!isNotCell) continue;
        Require(_ZN7WebCore10JSDocument9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, value) == nullptr);
        Require(_ZN7WebCore9JSElement9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, value) == nullptr);
        Require(_ZN7WebCore7JSEvent9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, value) == nullptr);
        Require(_ZN7WebCore6JSNode9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, value) == nullptr);
    }
    Require(_ZN7WebCore10JSDocument9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, 0xfffe000000000002ull) == nullptr);
    Require(_ZN7WebCore6JSNode9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, 0x2) == nullptr);
}

void TestGuestPointerValidation() {
    ThrowsInvalidArgument([] { _ZN7WebCore10JSDocument9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, 0); }, EAGAIN);
    ThrowsInvalidArgument([] { _ZN7WebCore9JSElement9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, 0x8); }, EINVAL);
    ThrowsInvalidArgument([] { _ZN7WebCore7JSEvent9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, 0x10); }, ENOMEM);
    ThrowsInvalidArgument([] { _ZN7WebCore6JSNode9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, 0x1000); }, EFAULT);
}


class GuardedMapping {
public:
    GuardedMapping() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0);
        pageSize = static_cast<std::size_t>(size);
        void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedMapping() {
#ifdef _WIN32
        Require(VirtualFree(base, 0, MEM_RELEASE) != 0);
#else
        Require(munmap(base, pageSize * 2) == 0);
#endif
    }

    GuardedMapping(const GuardedMapping&) = delete;
    GuardedMapping& operator=(const GuardedMapping&) = delete;

    unsigned char* GuardPage() const { return base + pageSize; }

private:
    unsigned char* base = nullptr;
    std::size_t pageSize = 0;
};

std::uint64_t CellBeforeGuard(const GuardedMapping& mapping, std::uint8_t type) {
    unsigned char* cell = mapping.GuardPage() - 16;
    JSCellHeader header{};
    header.type = type;
    std::memset(cell, 0, 16);
    std::memcpy(cell, &header, sizeof(header));
    return reinterpret_cast<std::uintptr_t>(cell);
}

void TestShortCellBeforeGuardPage() {
    GuardedMapping mapping;
    for (const std::uint8_t type : {std::uint8_t{0x00}, std::uint8_t{0x17}, std::uint8_t{0xee}}) {
        const std::uint64_t value = CellBeforeGuard(mapping, type);
        errno = ERANGE;
        Require(_ZN7WebCore10JSDocument9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, value) == nullptr);
        Require(_ZN7WebCore9JSElement9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, value) == nullptr);
        Require(_ZN7WebCore7JSEvent9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, value) == nullptr);
        Require(_ZN7WebCore6JSNode9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, value) == nullptr);
        Require(errno == ERANGE);
    }
    const std::uint64_t document = CellBeforeGuard(mapping, 0xf9);
    Require(_ZN7WebCore9JSElement9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, document) == nullptr);
    Require(_ZN7WebCore7JSEvent9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, document) == nullptr);
    ThrowsInvalidArgument([document] { _ZN7WebCore10JSDocument9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, document); }, EINTR);
    ThrowsInvalidArgument([document] { _ZN7WebCore6JSNode9toWrappedERN3JSC2VMENS1_7JSValueE(nullptr, document); }, EIO);
}

}

int main() {
    TestTypes();
    TestReturnedPointers();
    TestNonCellValues();
    TestGuestPointerValidation();
    TestShortCellBeforeGuardPage();
    return 0;
}
