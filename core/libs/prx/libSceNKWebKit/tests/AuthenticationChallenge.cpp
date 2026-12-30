#include "ProgramSdkVersion.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using NKWebKit::WtfAbi::StringImpl;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "AuthenticationChallenge check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

struct Layout {
    std::uint32_t sdk;
    std::size_t client;
    std::size_t isForMainResource;
    std::size_t requestURL;
};

constexpr std::size_t NoClient = 0;
constexpr Layout Layouts[] = {
    {0x03000000u, 448, 456, 464},
    {0x04000000, 560, 568, 576},
    {0x05500000, 560, 568, 576},
    {0x08000000u, 464, 472, 480},
    {0x09000000u, NoClient, 472, 480},
};

struct Storage {
    alignas(16) unsigned char bytes[640];

    explicit Storage(const Layout& layout) {
        std::memset(bytes, 0xAB, sizeof(bytes));
        SetURL(layout, nullptr);
    }

    void SetURL(const Layout& layout, const StringImpl* impl) {
        std::memcpy(bytes + layout.requestURL, &impl, sizeof(impl));
    }
};

static StringImpl Make8(const char* text) {
    return StringImpl{2, static_cast<unsigned>(std::strlen(text)), text, 4};
}

static StringImpl Make16(const char16_t* text) {
    unsigned length = 0;
    while (text[length]) ++length;
    return StringImpl{2, length, text, 0};
}

static void TestIsNull() {
    unsigned char isNull = 0;
    Require(!_ZNK7WebCore27AuthenticationChallengeBase6isNullEv(&isNull));
    isNull = 1;
    Require(_ZNK7WebCore27AuthenticationChallengeBase6isNullEv(&isNull));

    bool threw = false;
    try {
        _ZNK7WebCore27AuthenticationChallengeBase6isNullEv(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

class GuardedMapping {
    unsigned char* base;
    std::size_t pageSize;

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

    unsigned char* ReadOnlyPage() const { return base; }

    void MakeReadOnly() {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }
};

static std::uintptr_t g_expectedHostWriteAddress = 0;
static std::size_t g_expectedHostWriteSize = 0;
static std::size_t g_expectedHostWriteHits = 0;

static void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == g_expectedHostWriteSize)
        ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

static void TestNullify() {
    GuardedMapping writableMapping;
    auto* const lastBytes = writableMapping.GuardPage() - 504;
    std::memset(lastBytes, 0x5A, 504);
    lastBytes[0] = 0;
    _ZN7WebCore27AuthenticationChallengeBase7nullifyEv(lastBytes);
    Require(lastBytes[0] == 1);
    Require(_ZNK7WebCore27AuthenticationChallengeBase6isNullEv(lastBytes));
    for (std::size_t i = 1; i < 504; ++i) Require(lastBytes[i] == 0x5A);

    bool threw = false;
    try {
        _ZN7WebCore27AuthenticationChallengeBase7nullifyEv(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    {
        GuardedMapping mapping;

        bool caught = false;
        int savedErrno = errno;
        errno = 0x42;
        try {
            _ZN7WebCore27AuthenticationChallengeBase7nullifyEv(mapping.GuardPage());
        } catch (const std::invalid_argument&) {
            caught = true;
        }
        Require(caught);
        Require(errno == 0x42);
    }

    {
        GuardedMapping mapping;
        unsigned char* page = mapping.ReadOnlyPage();
        std::memset(page, 0x5A, 0x200);
        mapping.MakeReadOnly();

        bool caught = false;
        {
            const ScopedHostWriteHook hook;
            g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(page);
            g_expectedHostWriteSize = 1;
            g_expectedHostWriteHits = 0;
            errno = 0x43;
            try {
                _ZN7WebCore27AuthenticationChallengeBase7nullifyEv(page);
            } catch (const std::invalid_argument&) {
                caught = true;
            }
            Require(caught);
            Require(g_expectedHostWriteHits == 1 && errno == 0x43);
        }
        for (std::size_t i = 0; i < 0x200; ++i) Require(page[i] == 0x5A);
    }
}

static void TestAuthenticationClient(const Layout& layout) {
    Storage challenge(layout);
    int client = 0;
    int* pointer = &client;
    if (layout.client != NoClient) std::memcpy(challenge.bytes + layout.client, &pointer, sizeof(pointer));
    Require(_ZNK7WebCore23AuthenticationChallenge20authenticationClientEv(challenge.bytes) == (layout.client != NoClient ? pointer : nullptr));
    Require(_ZNK7WebCore23AuthenticationChallenge20authenticationClientEv(nullptr) == nullptr);
}

static bool Same(const Storage& a, const Storage& b) {
    return _ZN7WebCore23AuthenticationChallenge15platformCompareERKS0_S2_(a.bytes, b.bytes);
}

static void TestPlatformCompare(const Layout& layout) {
    Storage a(layout);
    Storage b(layout);
    const auto setURLs = [&](const StringImpl* left, const StringImpl* right) {
        a.SetURL(layout, left);
        b.SetURL(layout, right);
    };
    Require(Same(a, b));
    for (std::size_t offset = 0; offset < sizeof(a.bytes); ++offset) {
        if (offset >= layout.requestURL && offset < layout.requestURL + sizeof(StringImpl*)) continue;
        for (auto* storage : {&a, &b}) {
            storage->bytes[offset] = 0;
            const bool compared = offset == layout.isForMainResource || offset == layout.isForMainResource + 1;
            Require(Same(a, b) == (!compared || storage == &b));
        }
    }

    static const char text[] = "https://example.com/path";
    const auto same = Make8(text);
    const auto other8 = Make8(text);
    const auto other16 = Make16(u"https://example.com/path");
    const auto different = Make8("https://example.org/path");
    const auto shorter = Make8("https://example.com/pat");
    const auto empty = Make8("");
    const auto otherEmpty = Make8("");
    for (const auto* equal : {&same, &other8, &other16}) {
        setURLs(&same, equal);
        Require(Same(a, b));
        setURLs(equal, &same);
        Require(Same(a, b));
    }
    for (const auto* unequal : {&different, &shorter, &empty, static_cast<const StringImpl*>(nullptr)}) {
        setURLs(&same, unequal);
        Require(!Same(a, b));
    }
    setURLs(&empty, &otherEmpty);
    Require(Same(a, b));
    setURLs(&empty, nullptr);
    Require(!Same(a, b));

    for (const auto& [left, right] : {std::pair<const void*, const void*>{nullptr, b.bytes}, std::pair<const void*, const void*>{a.bytes, nullptr}}) {
        bool threw = false;
        try {
            _ZN7WebCore23AuthenticationChallenge15platformCompareERKS0_S2_(left, right);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Require(threw);
    }
}

int main() {
    for (const auto& layout : Layouts) {
        ProgramSdkVersion::Set(layout.sdk);
        TestIsNull();
        TestNullify();
        TestAuthenticationClient(layout);
        TestPlatformCompare(layout);
    }
    return 0;
}
