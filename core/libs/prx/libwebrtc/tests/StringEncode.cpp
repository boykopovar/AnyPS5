#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libwebrtc/include/ModuleStorage.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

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

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <set>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#if defined(__linux__)
#include <cerrno>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/wait.h>
extern "C" bool GuestReadable_nid_no_patch(const void*, std::size_t);
#endif

namespace {

std::set<void*> live;

void* APS5_VABI TestAllocate(std::size_t size) {
    void* pointer = std::malloc(size ? size : 1);
    live.insert(pointer);
    return pointer;
}

void APS5_VABI TestFree(void* pointer) {
    if (!pointer) return;
    if (live.erase(pointer) != 1) std::abort();
    std::free(pointer);
}

void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) {
    void* pointer = TestAllocate(count * size);
    std::memset(pointer, 0, count * size);
    return pointer;
}

void* APS5_VABI TestReallocate(void*, std::size_t) { std::abort(); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return TestAllocate(size); }
void* APS5_VABI TestRealign(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = TestAllocate(size);
    return 0;
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc rtc::tokenize check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> void RequireFault(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        Require(std::string_view(error.what()).find("faults on") != std::string_view::npos, location);
        return;
    }
    Require(false, location);
}

template<typename TAction> void RequireInvalid(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::invalid_argument&) {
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

    unsigned char* ReadOnly() const { return base + pageSize; }
    unsigned char* Guard() const { return base + pageSize * 2; }
};

std::size_t Tokenize(std::string_view source, char delimiter, WebRtcGuestStringVector* fields) {
    return _ZN3rtc8tokenizeENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEEcPNS0_6vectorINS0_12basic_stringIcS3_NS0_9allocatorIcEEEENS7_IS9_EEEE_nid_postfix(
        source.data(), source.size(), delimiter, fields);
}

std::string Text(const WebRtcGuestString& string) {
    return std::string(WebRtcGuestStringData(string), string.size);
}

std::size_t Capacity(const WebRtcGuestStringVector& vector) {
    return static_cast<std::size_t>(vector.capacityEnd - vector.begin);
}

void RequireFields(const WebRtcGuestStringVector& vector, std::initializer_list<std::string_view> expected, std::source_location location = std::source_location::current()) {
    Require(static_cast<std::size_t>(vector.end - vector.begin) == expected.size(), location);
    std::size_t index = 0;
    for (std::string_view token : expected) {
        const WebRtcGuestString& string = vector.begin[index++];
        Require(Text(string) == token && WebRtcGuestStringData(string)[string.size] == '\0', location);
        Require(string.capacity == (token.size() <= 15 ? 15 : (token.size() | 15)), location);
    }
}

WebRtcGuestString MakeString(std::string_view text) {
    WebRtcGuestString string{};
    string.size = text.size();
    string.capacity = 15;
    char* data = string.buffer;
    if (text.size() > 15) {
        string.capacity = text.size() | 15;
        data = string.pointer = static_cast<char*>(GuestStringStorage::Allocate(string.capacity + 1));
    }
    std::memcpy(data, text.data(), text.size());
    data[text.size()] = '\0';
    return string;
}

void Destroy(WebRtcGuestStringVector& vector) {
    for (WebRtcGuestString* string = vector.begin; string != vector.end; ++string)
        if (string->capacity > 15)
            GuestStringStorage::Deallocate(string->pointer, string->capacity + 1);
    if (vector.begin)
        WebRtcModuleStorage::Free(vector.begin, Capacity(vector) * sizeof(WebRtcGuestString));
    vector = {};
}

WebRtcGuestStringVector Prefilled(std::initializer_list<std::string_view> texts, std::size_t capacity) {
    auto* storage = static_cast<WebRtcGuestString*>(WebRtcModuleStorage::Allocate(capacity * sizeof(WebRtcGuestString)));
    WebRtcGuestStringVector vector {storage, storage, storage + capacity};
    for (std::string_view text : texts)
        *vector.end++ = MakeString(text);
    return vector;
}

void TestSplitsLikeTheSource() {
    WebRtcGuestStringVector fields{};
    Require(Tokenize("a,b,,c", ',', &fields) == 3);
    RequireFields(fields, {"a", "b", "c"});
    Require(Capacity(fields) == 3);
    Require(Tokenize(",,leading,,trailing,,", ',', &fields) == 2);
    RequireFields(fields, {"leading", "trailing"});
    Require(Tokenize("no-delimiter-in-this-one", ',', &fields) == 1);
    RequireFields(fields, {"no-delimiter-in-this-one"});
    Require(Tokenize("", ',', &fields) == 0 && fields.end == fields.begin && Capacity(fields) == 3);
    Require(Tokenize(",,,", ',', &fields) == 0 && fields.end == fields.begin);
    Require(_ZN3rtc8tokenizeENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEEcPNS0_6vectorINS0_12basic_stringIcS3_NS0_9allocatorIcEEEENS7_IS9_EEEE_nid_postfix(nullptr, 0, ',', &fields) == 0);
    const std::string withNul("x\0y\0\0z", 6);
    Require(Tokenize(withNul, '\0', &fields) == 3);
    RequireFields(fields, {"x", "y", "z"});
    Require(Tokenize("caf\xE9\xE9ol\xE9", '\xE9', &fields) == 2);
    RequireFields(fields, {"caf", "ol"});
    Require(Tokenize("a b  c", ' ', &fields) == 3);
    RequireFields(fields, {"a", "b", "c"});
    Require(Tokenize("exactly15chars!/sixteen-chars-xy/" + std::string(5000, 'L'), '/', &fields) == 3);
    RequireFields(fields, {"exactly15chars!", "sixteen-chars-xy", std::string(5000, 'L')});
    Require(live.count(static_cast<void**>(static_cast<void*>(fields.begin[2].pointer))[-1]) == 1);
    Destroy(fields);
    Require(live.empty());
}

void TestClearsAndGrowsLikeTheConsoleVector() {
    WebRtcGuestStringVector fields = Prefilled({"old-heap-string-number-one", "x", "old-heap-string-number-two", "y"}, 10);
    WebRtcGuestString* const storage = fields.begin;
    Require(Tokenize("p;q;a-token-longer-than-fifteen", ';', &fields) == 3);
    Require(fields.begin == storage && Capacity(fields) == 10);
    RequireFields(fields, {"p", "q", "a-token-longer-than-fifteen"});
    Require(live.size() == 2);
    Destroy(fields);

    fields = Prefilled({"one", "two"}, 2);
    WebRtcGuestString* const small = fields.begin;
    Require(Tokenize("1 2 3 4 5", ' ', &fields) == 5);
    Require(fields.begin != small && live.count(small) == 0 && Capacity(fields) == 6);
    RequireFields(fields, {"1", "2", "3", "4", "5"});
    Destroy(fields);

    std::string many;
    for (int index = 0; index < 100; ++index)
        many += std::to_string(index) + ",";
    Require(Tokenize(many, ',', &fields) == 100);
    std::size_t expected = 0;
    while (expected < 100)
        expected = std::max(expected + 1, expected + expected / 2);
    Require(Capacity(fields) == expected && expected == 141);
    for (int index = 0; index < 100; ++index)
        Require(Text(fields.begin[index]) == std::to_string(index));
    Require(Tokenize("short", ',', &fields) == 1 && Capacity(fields) == 141);
    Destroy(fields);
    Require(live.empty());
}

void TestFaultsAndMalformedVectors() {
    GuardedPages pages;
    WebRtcGuestStringVector fields = Prefilled({"kept-heap-string-value", "kept"}, 4);
    const WebRtcGuestStringVector before = fields;
    const auto liveBefore = live;
    const std::string_view hidden(reinterpret_cast<const char*>(pages.Guard()) - 4, 8);
    RequireFault([&] { Tokenize(hidden, ',', &fields); });
    RequireFault([&] { _ZN3rtc8tokenizeENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEEcPNS0_6vectorINS0_12basic_stringIcS3_NS0_9allocatorIcEEEENS7_IS9_EEEE_nid_postfix(nullptr, 3, ',', &fields); });
    RequireFault([&] { Tokenize("a,b", ',', nullptr); });
    RequireFault([&] { Tokenize("a,b", ',', reinterpret_cast<WebRtcGuestStringVector*>(pages.ReadOnly())); });
    RequireFault([&] { Tokenize("a,b", ',', reinterpret_cast<WebRtcGuestStringVector*>(pages.Guard())); });

    WebRtcGuestStringVector unreadable {reinterpret_cast<WebRtcGuestString*>(pages.Guard()), reinterpret_cast<WebRtcGuestString*>(pages.Guard()) + 1, reinterpret_cast<WebRtcGuestString*>(pages.Guard()) + 2};
    RequireFault([&] { Tokenize("a,b", ',', &unreadable); });
    WebRtcGuestStringVector readOnly {reinterpret_cast<WebRtcGuestString*>(pages.ReadOnly()), reinterpret_cast<WebRtcGuestString*>(pages.ReadOnly()), reinterpret_cast<WebRtcGuestString*>(pages.ReadOnly()) + 4};
    RequireFault([&] { Tokenize("a,b", ',', &readOnly); });
    RequireFault([&] { _ZN3rtc8tokenizeENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEEcPNS0_6vectorINS0_12basic_stringIcS3_NS0_9allocatorIcEEEENS7_IS9_EEEE_nid_postfix("a,b", std::numeric_limits<std::size_t>::max(), ',', &fields); });
    RequireFault([&] { _ZN3rtc8tokenizeENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEEcPNS0_6vectorINS0_12basic_stringIcS3_NS0_9allocatorIcEEEENS7_IS9_EEEE_nid_postfix("a,b", std::size_t{0x3ffffffffffffffeULL}, ',', &fields); });

    WebRtcGuestStringVector reversed {fields.end, fields.begin, fields.capacityEnd};
    RequireInvalid([&] { Tokenize("a,b", ',', &reversed); });
    WebRtcGuestStringVector misaligned {fields.begin, reinterpret_cast<WebRtcGuestString*>(reinterpret_cast<char*>(fields.begin) + 8), fields.capacityEnd};
    RequireInvalid([&] { Tokenize("a,b", ',', &misaligned); });
    WebRtcGuestStringVector noStorage {nullptr, nullptr, fields.capacityEnd};
    RequireInvalid([&] { Tokenize("a,b", ',', &noStorage); });
    fields.begin[1].size = 16;
    RequireInvalid([&] { Tokenize("a,b", ',', &fields); });
    fields.begin[1].size = 4;

    Require(std::memcmp(&fields, &before, sizeof(fields)) == 0 && live == liveBefore);
    Require(Text(fields.begin[0]) == "kept-heap-string-value" && Text(fields.begin[1]) == "kept");
    Destroy(fields);
    Require(live.empty());
}

#if defined(__linux__)
void CheckTokenizeProbeFailure() {
    std::fflush(nullptr);
    const pid_t child = fork();
    Require(child >= 0);
    if (child == 0) {
        struct rlimit limit {};
        if (getrlimit(RLIMIT_NOFILE, &limit) != 0) _exit(20);
        constexpr rlim_t Ceiling = 64;
        if (limit.rlim_cur > Ceiling) {
            limit.rlim_cur = Ceiling;
            if (setrlimit(RLIMIT_NOFILE, &limit) != 0) _exit(21);
        }
        for (;;) {
            const int fd = open("/dev/null", O_RDONLY);
            if (fd < 0) break;
        }
        if (errno != EMFILE) _exit(22);
        const char source = 'x';
        bool threw = false;
        try {
            GuestReadable_nid_no_patch(&source, sizeof(source));
        } catch (const std::runtime_error&) {
            threw = true;
        }
        if (!threw) _exit(23);
        WebRtcGuestStringVector fields{};
        try {
            _ZN3rtc8tokenizeENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEEcPNS0_6vectorINS0_12basic_stringIcS3_NS0_9allocatorIcEEEENS7_IS9_EEEE_nid_postfix(reinterpret_cast<const char*>(1), 1, ',', &fields);
        } catch (const std::runtime_error& error) {
            if (std::string_view(error.what()).find("faults on") != std::string_view::npos) _exit(0);
            std::fprintf(stderr, "rtc::tokenize reported a host mapping error: %s\n", error.what());
            _exit(24);
        }
        _exit(25);
    }
    int status = 0;
    Require(waitpid(child, &status, 0) == child);
    Require(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}
#endif

}

int main() {
    const std::array<void*, 10> api {
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestSplitsLikeTheSource();
    TestClearsAndGrowsLikeTheConsoleVector();
    TestFaultsAndMalformedVectors();
#if defined(__linux__)
    CheckTokenizeProbeFailure();
#endif
    return 0;
}
