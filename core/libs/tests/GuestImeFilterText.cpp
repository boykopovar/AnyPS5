#include "prx/libSceIme/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libSceIme/include/ImeFilterText.hpp"
#include "prx/libc/include/GuestArena.hpp"
#ifndef _WIN32
#include "prx/libc/include/GuestWriteWatch.hpp"
#endif
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int kInvalidParam = static_cast<int>(0x80bc0030u);
constexpr int kInvalidAddress = static_cast<int>(0x80bc0031u);

void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

struct Result {
    int code;
    std::vector<char16_t> text;
};

Result Run(uint64_t mask, uint32_t type, uint32_t capacity, std::initializer_list<char16_t> input,
           uint32_t length = UINT32_MAX) {
    std::vector<char16_t> src(input);
    src.push_back(0);
    if (length == UINT32_MAX) length = static_cast<uint32_t>(input.size());
    std::vector<char16_t> dst(capacity + 4, 0xcccc);
    std::vector<int32_t> count(1, -1);
    const ime_filter::FilterParam param{mask, type, 0, 0};
    const int code = sceImeFilterText(dst.data(), count.data(), capacity, &param, src.data(), length);
    Result result{code, {}};
    if (code == 0) {
        Require(count[0] >= 0 && static_cast<uint32_t>(count[0]) < capacity, "length must leave room for the terminator");
        Require(dst[static_cast<size_t>(count[0])] == 0, "output must be terminated");
        result.text.assign(dst.begin(), dst.begin() + count[0]);
    }
    return result;
}

void Expect(const Result& result, std::initializer_list<char16_t> expected, const char* message) {
    Require(result.code == 0, message);
    Require(result.text == std::vector<char16_t>(expected), message);
}

void CheckArguments() {
    char16_t dst[4];
    int32_t count = 0;
    const char16_t src[2] = {u'a', 0};
    const ime_filter::FilterParam param{0, 1, 0, 0};
    Require(sceImeFilterText(nullptr, &count, 4, &param, src, 1) == kInvalidAddress, "null destination");
    Require(sceImeFilterText(dst, nullptr, 4, &param, src, 1) == kInvalidAddress, "null length");
    Require(sceImeFilterText(dst, &count, 4, nullptr, src, 1) == kInvalidAddress, "null parameter");
    Require(sceImeFilterText(dst, &count, 4, &param, nullptr, 1) == kInvalidAddress, "null source");
    Require(Run(0, 1, 0, {u'a'}).code == kInvalidParam, "capacity 0");
    Require(Run(0, 1, 1, {u'a'}).code == kInvalidParam, "capacity below 2");
    Require(Run(0, 5, 16, {u'a'}).code == kInvalidParam, "type 5");
    Require(Run(0, 0xff, 16, {u'a'}).code == kInvalidParam, "type 0xff");
    Require(Run(0, 0x104, 16, {u'a'}).code == kInvalidParam, "type 0x104");
    Require(Run(0, 0x200, 16, {u'a'}).code == kInvalidParam, "type 0x200");
}

void CheckSimpleTypes() {
    Expect(Run(0, 1, 16, {0x41, 0x7f, 0x42, 0xe9, 0x20ac, 0x7e}), {0x41, 0x42, 0x7e}, "ascii type");
    Expect(Run(0, 3, 16, {0x41, 0x7f, 0x42}), {0x41, 0x42}, "type 3");
    Expect(Run(0, 0x102, 16, {0x41, 0xe9, 0x7e}), {0x41, 0x7e}, "type 0x102");
    Expect(Run(0, 4, 16, {0x31, 0x2c, 0x41, 0x2e, 0x2d, 0x0a, 0xff11}), {0x31, 0x2c, 0x2e, 0x2d, 0x0a}, "number type");
}

void CheckLatinType() {
    Expect(Run(0, 0x100, 16, {0x41, 0x17e, 0x17f, 0x1a0, 0x218}), {0x41, 0x17e, 0x1a0, 0x218}, "latin type");
    Expect(Run(0x4000001f, 0x100, 16, {0x41, 0x17f, 0x1a0, 0x1af, 0x20ab, 0x300, 0x323, 0x1ea0, 0x218}),
           {0x41, 0x1a0, 0x1af, 0x20ab, 0x300, 0x323, 0x1ea0}, "vietnamese latin");
    Expect(Run(0x8000001f, 0x100, 16, {0x41, 0x218, 0x219, 0x21a, 0x21b, 0x21c}),
           {0x41, 0x218, 0x219, 0x21a, 0x21b}, "romanian latin");
}

void CheckClassifiedType() {
    Expect(Run(0, 0, 32, {0x31, 0x2c, 0x42, 0x39, 0xe9, 0x3b1, 0x430, 0x4e2d, 0x3042, 0xe01, 0x627, 0xac00}),
           {0x31, 0x2c, 0x42, 0x39, 0xe9, 0x3b1, 0x430, 0x4e2d, 0x3042, 0xe01, 0x627, 0xac00}, "default classes");
    Expect(Run(0x400001f, 0, 16, {0x41, 0xe01, 0xe5b, 0xe80, 0x627}), {0x41, 0xe01, 0xe5b}, "thai class");
    Expect(Run(0x20000041full, 0, 16, {0x41, 0x410, 0x411}), {0x41, 0x410, 0x411}, "cyrillic class");
}

void CheckBounds() {
    Expect(Run(0, 1, 4, {0x41, 0x42, 0x43, 0x44, 0x45}), {0x41, 0x42, 0x43}, "capacity limit");
    Expect(Run(0, 1, 16, {0x41, 0, 0x42}), {0x41}, "stops at terminator");
    Expect(Run(0, 1, 16, {0x41, 0x42, 0x43}, 2), {0x41, 0x42}, "source length limit");
    Expect(Run(0, 1, 16, {0x41, 0x42, 0x43}, 0), {}, "empty source");
}

void CheckFilterTextTerminator() {
    Require(sceImeCheckFilterText(nullptr, 0) == -3, "null filter text");

    char16_t shortText[]{u'a', 0};
    Require(sceImeCheckFilterText(shortText, 0) == 0, "terminated filter text");

    std::vector<char16_t> text(0x99, u'x');
    text[0x97] = 0;
    Require(sceImeCheckFilterText(text.data(), 0) == 0, "terminator at the last scanned code unit");
    Require(text[0x98] == u'x', "valid filter text is unchanged");

    std::fill(text.begin(), text.end(), u'x');
    Require(sceImeCheckFilterText(text.data(), 0) == -2, "unterminated filter text without repair");
    Require(text[0x98] == u'x', "validation without repair does not write a terminator");
    Require(sceImeCheckFilterText(text.data(), 1) == 0, "unterminated filter text with repair");
    Require(text[0x98] == 0, "repair terminates the text after the scanned range");
}

std::uintptr_t g_imeHostWriteAddr = 0;
std::size_t g_imeHostWriteBytes = 0;
std::size_t g_imeHostWriteHits = 0;

void ImeHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_imeHostWriteAddr && bytes == g_imeHostWriteBytes) ++g_imeHostWriteHits;
    errno = EIO;
}

void CheckFilterTextHostWrite() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
    void* rwPage = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    void* roPage = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(rwPage != nullptr && roPage != nullptr, "allocate ime host-write test pages");
    DWORD oldProtect = 0;
    Require(VirtualProtect(roPage, pageSize, PAGE_READONLY, &oldProtect) != 0, "protect readonly ime page");
#else
    const long configuredPageSize = sysconf(_SC_PAGESIZE);
    const std::size_t pageSize = static_cast<std::size_t>(configuredPageSize > 0 ? configuredPageSize : 4096);
    void* rwPage = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    void* roPage = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(rwPage != MAP_FAILED && roPage != MAP_FAILED, "allocate ime host-write test pages");
    Require(mprotect(roPage, pageSize, PROT_READ) == 0, "protect readonly ime page");
#endif
    auto* rwDst = static_cast<char16_t*>(rwPage);
    auto* rwCount = reinterpret_cast<int32_t*>(static_cast<unsigned char*>(rwPage) + 64);
    auto* roDst = static_cast<char16_t*>(roPage);
    auto* roCount = reinterpret_cast<int32_t*>(static_cast<unsigned char*>(roPage) + 64);
    const char16_t src[3]{u'A', u'B', 0};
    const ime_filter::FilterParam param{0, 1, 0, 0};

    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ImeHostWriteHook);

    g_imeHostWriteAddr = reinterpret_cast<std::uintptr_t>(roCount);
    g_imeHostWriteBytes = sizeof(*roCount);
    g_imeHostWriteHits = 0;
    errno = 71;
    Require(sceImeFilterText(rwDst, roCount, 8, &param, src, 2) == kInvalidAddress, "readonly out_length is refused");
    Require(errno == 71, "errno preserved on rejected out_length");
    Require(g_imeHostWriteHits == 1, "host-write guard runs before out_length writable check");

    g_imeHostWriteAddr = reinterpret_cast<std::uintptr_t>(roDst);
    g_imeHostWriteBytes = 3 * sizeof(char16_t);
    g_imeHostWriteHits = 0;
    errno = 71;
    Require(sceImeFilterText(roDst, rwCount, 8, &param, src, 2) == kInvalidAddress, "readonly dst is refused");
    Require(errno == 71, "errno preserved on rejected dst");
    Require(g_imeHostWriteHits == 1, "host-write guard runs before dst writable check");

    g_imeHostWriteAddr = reinterpret_cast<std::uintptr_t>(rwDst);
    g_imeHostWriteBytes = 3 * sizeof(char16_t);
    g_imeHostWriteHits = 0;
    *rwCount = -1;
    std::memset(rwDst, 0xcc, 8 * sizeof(char16_t));
    errno = 71;
    Require(sceImeFilterText(rwDst, rwCount, 8, &param, src, 2) == 0, "writable dst and out_length succeed");
    Require(errno == 71, "errno preserved on successful sceImeFilterText");
    Require(g_imeHostWriteHits == 2, "host-write guard runs for dst writable check and copy-out");
    Require(*rwCount == 2 && rwDst[0] == u'A' && rwDst[1] == u'B' && rwDst[2] == 0, "filtered text written");

    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);

#ifndef _WIN32
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(rwPage, pageSize);
        if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage), pageSize)) {
            const auto ignore = [](void*, std::uintptr_t, std::uintptr_t) {};
            *rwCount = -1;
            std::memset(rwDst, 0xdd, 8 * sizeof(char16_t));
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage), pageSize, ignore, nullptr);
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage), pageSize, ignore, nullptr);
            Require(sceImeFilterText(rwDst, rwCount, 8, &param, src, 2) == 0, "tracked page filter text succeeds");
            Require(*rwCount == 2 && rwDst[0] == u'A' && rwDst[1] == u'B' && rwDst[2] == 0, "tracked page filtered text written");
        }
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(rwPage, pageSize);
    }
    munmap(rwPage, pageSize);
    munmap(roPage, pageSize);
#else
    VirtualFree(rwPage, 0, MEM_RELEASE);
    VirtualFree(roPage, 0, MEM_RELEASE);
#endif
}

}

int main() {
    CheckFilterTextHostWrite();
    CheckArguments();
    CheckSimpleTypes();
    CheckLatinType();
    CheckClassifiedType();
    CheckBounds();
    CheckFilterTextTerminator();
    return 0;
}
