#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string_view>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "Hostname check failed at line %d\n", line);
        std::abort();
    }
}
#define Check(value) Require((value), __LINE__)

static std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

struct MappedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 0;
    std::size_t totalBytes = 0;

    explicit MappedPages(std::size_t count) : pageSize(PageSize()), totalBytes(pageSize * count) {
#ifdef _WIN32
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, totalBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Check(base != nullptr);
#else
        void* mapped = mmap(nullptr, totalBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        Check(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
#endif
    }

    ~MappedPages() {
        if (!base) return;
#ifdef _WIN32
        Check(VirtualFree(base, 0, MEM_RELEASE) != 0);
#else
        Check(munmap(base, totalBytes) == 0);
#endif
    }

    unsigned char* Page(std::size_t index) const {
        return base + index * pageSize;
    }

    void ProtectNoAccess(std::size_t index) const {
        ProtectRange(Page(index), pageSize, false, false);
    }

    void ProtectReadOnly(std::size_t index) const {
        ProtectRange(Page(index), pageSize, true, false);
    }

    static void ProtectRange(void* address, std::size_t bytes, bool readable, bool writable) {
#ifdef _WIN32
        DWORD mode = PAGE_NOACCESS;
        if (readable && writable) mode = PAGE_READWRITE;
        else if (readable) mode = PAGE_READONLY;
        DWORD previous = 0;
        Check(VirtualProtect(address, bytes, mode, &previous) != 0);
#else
        int mode = PROT_NONE;
        if (readable) mode |= PROT_READ;
        if (writable) mode |= PROT_WRITE;
        Check(mprotect(address, bytes, mode) == 0);
#endif
    }
};

struct WriteHookState {
    std::uintptr_t targetStart = 0;
    std::uintptr_t targetEnd = 0;
    void* page = nullptr;
    std::size_t pageSize = 0;
    unsigned hits = 0;
};

static WriteHookState* activeWriteHook = nullptr;

static void TestWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (!activeWriteHook || bytes == 0) return;
    if (address < activeWriteHook->targetEnd && address + bytes > activeWriteHook->targetStart) {
        ++activeWriteHook->hits;
        MappedPages::ProtectRange(activeWriteHook->page, activeWriteHook->pageSize, true, true);
    }
}

static void TestGuestPointers() {
    MappedPages pages(3);
    pages.ProtectNoAccess(0);

    auto* guard = reinterpret_cast<char*>(pages.Page(0));
    *__error_nid_postfix() = 71;
    Check(gethostname_nid_postfix(guard, 0) == -1 && *__error_nid_postfix() == 63);
    *__error_nid_postfix() = 71;
    Check(gethostname_nid_postfix(guard, 1) == -1 && *__error_nid_postfix() == 14);
    *__error_nid_postfix() = 71;
    Check(gethostname_nid_postfix(guard, 256) == -1 && *__error_nid_postfix() == 14);

    auto* readOnly = reinterpret_cast<char*>(pages.Page(1));
    readOnly[0] = '#';
    readOnly[1] = '!';
    pages.ProtectReadOnly(1);
    *__error_nid_postfix() = 71;
    Check(gethostname_nid_postfix(readOnly, 16) == -1 && *__error_nid_postfix() == 14);
    Check(readOnly[0] == '#' && readOnly[1] == '!');

    auto* wrap = reinterpret_cast<char*>(std::numeric_limits<std::uintptr_t>::max());
    *__error_nid_postfix() = 71;
    Check(gethostname_nid_postfix(wrap, 1) == -1 && *__error_nid_postfix() == 14);

    auto* watched = reinterpret_cast<char*>(pages.Page(2));
    watched[0] = '#';
    watched[1] = '!';
    pages.ProtectReadOnly(2);
    WriteHookState hookState{
        reinterpret_cast<std::uintptr_t>(watched),
        reinterpret_cast<std::uintptr_t>(watched) + 1,
        pages.Page(2),
        pages.pageSize,
        0,
    };
    activeWriteHook = &hookState;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&TestWriteHook);
    *__error_nid_postfix() = 71;
    Check(gethostname_nid_postfix(watched, 16) == 0 && *__error_nid_postfix() == 71);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    activeWriteHook = nullptr;
    Check(hookState.hits == 1);
    Check(watched[0] == '\0' && watched[1] == '!');
}

int main() {
    constexpr std::string_view expected = "";
    for (std::size_t length = 0; length <= expected.size() + 2; ++length) {
        std::vector<char> buffer(length + 2, '#');
        *__error_nid_postfix() = 71;
        const int result = gethostname_nid_postfix(buffer.data() + 1, length);
        Check(buffer.front() == '#' && buffer.back() == '#');
        if (length <= expected.size()) {
            Check(result == -1 && *__error_nid_postfix() == 63);
            Check(std::memcmp(buffer.data() + 1, expected.data(), length) == 0);
        } else {
            Check(result == 0 && *__error_nid_postfix() == 71);
            Check(std::strcmp(buffer.data() + 1, expected.data()) == 0);
            for (std::size_t index = expected.size() + 2; index < buffer.size(); ++index) Check(buffer[index] == '#');
        }
    }
    std::array<char, expected.size() + 3> oversized;
    oversized.fill('#');
    *__error_nid_postfix() = 71;
    Check(gethostname_nid_postfix(oversized.data() + 1, std::numeric_limits<std::size_t>::max()) == 0);
    Check(*__error_nid_postfix() == 71);
    Check(std::strcmp(oversized.data() + 1, expected.data()) == 0);
    Check(oversized.front() == '#' && oversized.back() == '#');
    *__error_nid_postfix() = 22;
    Check(gethostname_nid_postfix(nullptr, 0) == 0 && *__error_nid_postfix() == 22);
    Check(gethostname_nid_postfix(nullptr, 1024) == 0 && *__error_nid_postfix() == 22);
    std::thread worker([expected] {
        char byte = '#';
        *__error_nid_postfix() = 0;
        Check(gethostname_nid_postfix(&byte, 0) == -1 && *__error_nid_postfix() == 63 && byte == '#');
        std::array<char, expected.size() + 1> name{};
        Check(gethostname_nid_postfix(name.data(), name.size()) == 0);
        Check(std::strcmp(name.data(), expected.data()) == 0 && *__error_nid_postfix() == 63);
    });
    worker.join();
    Check(*__error_nid_postfix() == 22);
    TestGuestPointers();
}
