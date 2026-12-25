#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc LogSink default OnLogMessage check failed at line %u\n", location.line());
    std::abort();
}

int allocations = 0;
int frees = 0;

void* APS5_VABI TestAllocate(std::size_t size) { ++allocations; return std::malloc(size); }
void APS5_VABI TestFree(void* pointer) { if (pointer) ++frees; std::free(pointer); }
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { ++allocations; return std::calloc(count, size); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { ++allocations; return std::malloc(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    ++allocations;
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

int Outstanding() { return allocations - frees; }

struct Call {
    WebRtcLogSink* sink;
    int slot;
    std::string text;
    std::size_t capacity;
    std::int32_t severity;
};

std::vector<Call> calls;
bool throwFromSink = false;

void APS5_VABI Unexpected() { std::abort(); }

void APS5_VABI StringSeverity(WebRtcLogSink* sink, const WebRtcGuestString* message, std::int32_t severity) {
    calls.push_back({sink, 3, std::string(WebRtcGuestStringData(*message), message->size), message->capacity, severity});
    if (throwFromSink) throw std::runtime_error("sink");
}

void APS5_VABI StringOnly(WebRtcLogSink* sink, const WebRtcGuestString* message) {
    calls.push_back({sink, 4, std::string(WebRtcGuestStringData(*message), message->size), message->capacity, -1});
    if (throwFromSink) throw std::runtime_error("sink");
}

std::array<const void*, 9> Vtable() {
    std::array<const void*, 9> slots{};
    slots.fill(reinterpret_cast<const void*>(&Unexpected));
    slots[3] = reinterpret_cast<const void*>(&StringSeverity);
    slots[4] = reinterpret_cast<const void*>(&StringOnly);
    return slots;
}

void StringTagged(WebRtcLogSink* sink, const WebRtcGuestString* message, std::int32_t severity, const char* tag) {
    _ZN3rtc7LogSink12OnLogMessageERKNSt8__sce_v212basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEENS_15LoggingSeverityEPKc_nid_postfix(sink, message, severity, tag);
}

void ViewTagged(WebRtcLogSink* sink, WebRtcStringView message, std::int32_t severity, const char* tag) {
    _ZN3rtc7LogSink12OnLogMessageENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEENS_15LoggingSeverityEPKc_nid_postfix(sink, message, severity, tag);
}

void ViewOnly(WebRtcLogSink* sink, WebRtcStringView message) {
    _ZN3rtc7LogSink12OnLogMessageENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEE_nid_postfix(sink, message);
}

WebRtcGuestString InlineString(const char* text) {
    WebRtcGuestString string{};
    string.size = std::strlen(text);
    string.capacity = WebRtcGuestStringInlineCapacity;
    std::memcpy(string.buffer, text, string.size + 1);
    return string;
}

WebRtcGuestString HeapString(char* data, std::size_t capacity) {
    WebRtcGuestString string{};
    string.pointer = data;
    string.size = std::strlen(data);
    string.capacity = capacity;
    return string;
}

class NoAccessPage {
public:
    NoAccessPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        _size = info.dwPageSize != 0 ? info.dwPageSize : 4096u;
        _page = VirtualAlloc(nullptr, _size, MEM_COMMIT | MEM_RESERVE, PAGE_NOACCESS);
        Require(_page != nullptr);
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        _size = pageSize > 0 ? static_cast<std::size_t>(pageSize) : 4096u;
        _page = mmap(nullptr, _size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(_page != MAP_FAILED);
#endif
    }

    ~NoAccessPage() {
#ifdef _WIN32
        VirtualFree(_page, 0, MEM_RELEASE);
#else
        munmap(_page, _size);
#endif
    }

    NoAccessPage(const NoAccessPage&) = delete;
    NoAccessPage& operator=(const NoAccessPage&) = delete;

    char* Get() const { return static_cast<char*>(_page); }

private:
    void* _page = nullptr;
    std::size_t _size = 0;
};

template<typename TCall> bool ThrowsInvalid(TCall call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

void TestStringSeverityTag(WebRtcLogSink& sink) {
    const int before = Outstanding();
    calls.clear();
    errno = 61;
    const WebRtcGuestString shortMessage = InlineString("ready");
    StringTagged(&sink, &shortMessage, WebRtcLsWarning, "net");
    Require(calls.size() == 1 && calls[0].sink == &sink && calls[0].slot == 3);
    Require(calls[0].text == "net: ready" && calls[0].severity == WebRtcLsWarning && calls[0].capacity == WebRtcGuestStringInlineCapacity);
    Require(errno == 61);

    char heapText[] = "a message longer than the inline buffer";
    const WebRtcGuestString longMessage = HeapString(heapText, 47);
    StringTagged(&sink, &longMessage, WebRtcLsError, "");
    Require(calls.size() == 2 && calls[1].text == std::string(": ") + heapText && calls[1].severity == WebRtcLsError);
    Require(calls[1].capacity == 47);
    Require(Outstanding() == before);
}

void TestViewSeverityTag(WebRtcLogSink& sink) {
    const int before = Outstanding();
    calls.clear();
    const char text[] = "abcdef";
    ViewTagged(&sink, {text, 3}, WebRtcLsVerbose, "t");
    Require(calls.size() == 1 && calls[0].slot == 3 && calls[0].text == "t: abc" && calls[0].severity == WebRtcLsVerbose);
    ViewTagged(&sink, {nullptr, 0}, WebRtcLsInfo, "tag");
    Require(calls.size() == 2 && calls[1].text == "tag: " && calls[1].severity == WebRtcLsInfo);
    const char embedded[] = {'x', '\0', 'y'};
    ViewTagged(&sink, {embedded, 3}, WebRtcLsInfo, "z");
    Require(calls.size() == 3 && calls[2].text == std::string("z: x\0y", 6));
    Require(Outstanding() == before);
}

void TestViewOnly(WebRtcLogSink& sink) {
    const int before = Outstanding();
    calls.clear();
    errno = 62;
    const char text[] = "xyz and more";
    ViewOnly(&sink, {text, 3});
    Require(calls.size() == 1 && calls[0].slot == 4 && calls[0].text == "xyz" && calls[0].capacity == WebRtcGuestStringInlineCapacity);
    const std::string longText(40, 'q');
    ViewOnly(&sink, {longText.data(), longText.size()});
    Require(calls.size() == 2 && calls[1].text == longText && calls[1].capacity == 47);
    ViewOnly(&sink, {nullptr, 0});
    Require(calls.size() == 3 && calls[2].text.empty());
    Require(errno == 62);
    Require(Outstanding() == before);
}

void TestRejects(WebRtcLogSink& sink) {
    const int before = Outstanding();
    calls.clear();
    const NoAccessPage page;
    const WebRtcGuestString message = InlineString("m");
    const char text[] = "text";
    errno = 63;

    Require(ThrowsInvalid([&] { StringTagged(&sink, &message, WebRtcLsInfo, nullptr); }));
    Require(ThrowsInvalid([&] { ViewTagged(&sink, {text, 4}, WebRtcLsInfo, nullptr); }));
    Require(ThrowsInvalid([&] { StringTagged(&sink, &message, WebRtcLsInfo, page.Get()); }));
    Require(ThrowsInvalid([&] { ViewTagged(&sink, {text, 4}, WebRtcLsInfo, page.Get()); }));
    Require(ThrowsInvalid([&] { StringTagged(&sink, nullptr, WebRtcLsInfo, "t"); }));
    Require(ThrowsInvalid([&] { StringTagged(&sink, reinterpret_cast<const WebRtcGuestString*>(page.Get()), WebRtcLsInfo, "t"); }));
    WebRtcGuestString hidden{};
    hidden.capacity = 31;
    hidden.pointer = page.Get();
    hidden.size = 20;
    Require(ThrowsInvalid([&] { StringTagged(&sink, &hidden, WebRtcLsInfo, "t"); }));
    WebRtcGuestString oversized = InlineString("abc");
    oversized.size = 16;
    Require(ThrowsInvalid([&] { StringTagged(&sink, &oversized, WebRtcLsInfo, "t"); }));
    Require(ThrowsInvalid([&] { ViewTagged(&sink, {page.Get(), 4}, WebRtcLsInfo, "t"); }));
    Require(ThrowsInvalid([&] { ViewTagged(&sink, {nullptr, 4}, WebRtcLsInfo, "t"); }));
    Require(ThrowsInvalid([&] { ViewOnly(&sink, {page.Get(), 4}); }));
    Require(ThrowsInvalid([&] { ViewOnly(&sink, {nullptr, 1}); }));

    Require(ThrowsInvalid([&] { ViewOnly(nullptr, {text, 4}); }));
    Require(ThrowsInvalid([&] { ViewTagged(nullptr, {text, 4}, WebRtcLsInfo, "t"); }));
    WebRtcLogSink noVtable{nullptr, nullptr, WebRtcLsInfo};
    Require(ThrowsInvalid([&] { ViewOnly(&noVtable, {text, 4}); }));
    Require(ThrowsInvalid([&] { StringTagged(&noVtable, &message, WebRtcLsInfo, "t"); }));
    auto missing = Vtable();
    missing[3] = nullptr;
    missing[4] = nullptr;
    WebRtcLogSink noSlot{missing.data(), nullptr, WebRtcLsInfo};
    Require(ThrowsInvalid([&] { ViewOnly(&noSlot, {text, 4}); }));
    Require(ThrowsInvalid([&] { ViewTagged(&noSlot, {text, 4}, WebRtcLsInfo, "t"); }));
    WebRtcLogSink unreadable{page.Get(), nullptr, WebRtcLsInfo};
    Require(ThrowsInvalid([&] { ViewOnly(&unreadable, {text, 4}); }));
    Require(ThrowsInvalid([&] { ViewOnly(reinterpret_cast<WebRtcLogSink*>(page.Get()), {text, 4}); }));

    Require(errno == 63);
    Require(calls.empty());
    Require(Outstanding() == before);
    (void)sink;
}

void TestSinkExceptionReleasesString(WebRtcLogSink& sink) {
    const int before = Outstanding();
    calls.clear();
    throwFromSink = true;
    const std::string longText(30, 'r');
    bool threw = false;
    try {
        ViewOnly(&sink, {longText.data(), longText.size()});
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw && calls.size() == 1 && calls[0].capacity == 31);
    threw = false;
    try {
        ViewTagged(&sink, {longText.data(), longText.size()}, WebRtcLsInfo, "tag");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw && calls.size() == 2 && calls[1].text == "tag: " + longText);
    throwFromSink = false;
    Require(Outstanding() == before);
}

}

int main() {
    const std::array<void*, 10> api {
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());

    const auto slots = Vtable();
    WebRtcLogSink sink{slots.data(), nullptr, WebRtcLsInfo};
    TestStringSeverityTag(sink);
    TestViewSeverityTag(sink);
    TestViewOnly(sink);
    TestRejects(sink);
    TestSinkExceptionReleasesString(sink);
    std::puts("libwebrtc LogSink default OnLogMessage tests passed");
    return 0;
}
