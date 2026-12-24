#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#endif

using NKWebKit::ProxyAbi::ProxyServer;
using NKWebKit::ProxyAbi::ProxyServerVector;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::URL;

namespace {

const auto ToString = &_ZN7WebCore8toStringERKN3WTF6VectorINS_11ProxyServerELm0ENS0_15CrashOnOverflowELm16ENS0_10FastMallocEEE;
const auto ForURL = &_ZN7WebCore18proxyServersForURLERKN3WTF3URLE;

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "ProxyServer check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

StringImpl Narrow(const char* text) {
    return StringImpl{2, static_cast<unsigned>(std::strlen(text)), text, 4};
}

StringImpl Wide(const std::u16string& text) {
    return StringImpl{2, static_cast<unsigned>(text.size()), text.data(), 0};
}

bool Is8Bit(const String& value) {
    return value.impl && (value.impl->hashAndFlags & 4) != 0;
}

std::u16string Text(const String& value) {
    Require(value.impl != nullptr);
    std::u16string text;
    for (unsigned index = 0; index < value.impl->length; ++index) {
        text.push_back(Is8Bit(value) ? static_cast<const unsigned char*>(value.impl->data)[index]
                                     : static_cast<const char16_t*>(value.impl->data)[index]);
    }
    return text;
}

String Convert(std::vector<ProxyServer>& servers) {
    ProxyServerVector vector{servers.data(), static_cast<unsigned>(servers.size()), static_cast<unsigned>(servers.size())};
    return ToString(&vector);
}

template<typename TAction> bool ThrowsInvalidArgument(TAction action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

unsigned char* MapReadOnlyPage() {
#ifdef _WIN32
    auto* page = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(page != nullptr);
    std::memset(page, 0xa5, 4096);
    DWORD previous = 0;
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &previous) != 0);
#else
    void* mapped = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* page = static_cast<unsigned char*>(mapped);
    std::memset(page, 0xa5, 4096);
    Require(mprotect(page, 4096, PROT_READ) == 0);
#endif
    return page;
}

void UnmapPage(unsigned char* page) {
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(page, 4096) == 0);
#endif
}

void TestEmpty() {
    ProxyServerVector none{nullptr, 0, 0};
    const String direct = ToString(&none);
    Require(Text(direct) == u"DIRECT" && Is8Bit(direct));

    ProxyServer unused{NKWebKit::ProxyAbi::ProxyTypeSOCKS, nullptr, 9};
    ProxyServerVector reserved{&unused, 1, 0};
    const String alsoDirect = ToString(&reserved);
    Require(Text(alsoDirect) == u"DIRECT" && Is8Bit(alsoDirect));
}

void TestTypes() {
    StringImpl host = Narrow("proxy.example");
    const unsigned before = host.refCount;
    std::vector<ProxyServer> servers{{NKWebKit::ProxyAbi::ProxyTypeHTTP, &host, 8080}};
    String text = Convert(servers);
    Require(Text(text) == u"PROXY proxy.example:8080" && Is8Bit(text));

    servers[0].type = NKWebKit::ProxyAbi::ProxyTypeHTTPS;
    text = Convert(servers);
    Require(Text(text) == u"PROXY proxy.example:8080");

    servers[0].type = NKWebKit::ProxyAbi::ProxyTypeSOCKS;
    text = Convert(servers);
    Require(Text(text) == u"SOCKS proxy.example:8080");

    servers[0].type = NKWebKit::ProxyAbi::ProxyTypeDirect;
    text = Convert(servers);
    Require(Text(text) == u"DIRECT");

    for (const std::int32_t type : {4, 7, -1, INT_MIN, INT_MAX}) {
        servers[0].type = type;
        text = Convert(servers);
        Require(Text(text) == u" proxy.example:8080");
    }
    Require(host.refCount == before);
}

void TestList() {
    StringImpl first = Narrow("a");
    StringImpl second = Narrow("b.example");
    std::vector<ProxyServer> servers{
        {NKWebKit::ProxyAbi::ProxyTypeHTTP, &first, 1},
        {NKWebKit::ProxyAbi::ProxyTypeDirect, &second, 77},
        {NKWebKit::ProxyAbi::ProxyTypeSOCKS, &second, 1080},
        {NKWebKit::ProxyAbi::ProxyTypeHTTPS, &first, 443},
    };
    const String text = Convert(servers);
    Require(Text(text) == u"PROXY a:1; DIRECT; SOCKS b.example:1080; PROXY a:443" && Is8Bit(text));
}

void TestHostAndPort() {
    StringImpl empty = Narrow("");
    StringImpl host = Narrow("h");
    std::vector<ProxyServer> servers{{NKWebKit::ProxyAbi::ProxyTypeHTTP, nullptr, 80}};
    String text = Convert(servers);
    Require(Text(text) == u"PROXY :80" && Is8Bit(text));

    servers[0].hostName = &empty;
    text = Convert(servers);
    Require(Text(text) == u"PROXY :80");

    servers[0].hostName = &host;
    servers[0].port = -1;
    text = Convert(servers);
    Require(Text(text) == u"PROXY h:-1");
    servers[0].port = 0;
    text = Convert(servers);
    Require(Text(text) == u"PROXY h:0");
    servers[0].port = INT_MAX;
    text = Convert(servers);
    Require(Text(text) == u"PROXY h:2147483647");
    servers[0].port = INT_MIN;
    text = Convert(servers);
    Require(Text(text) == u"PROXY h:-2147483648");
}

void TestWidth() {
    StringImpl latin1 = Narrow("caf\xE9");
    std::vector<ProxyServer> servers{{NKWebKit::ProxyAbi::ProxyTypeHTTP, &latin1, 1}};
    String text = Convert(servers);
    Require(Text(text) == std::u16string(u"PROXY caf") + char16_t(0xE9) + u":1" && Is8Bit(text));

    const std::u16string asciiWide = u"ab";
    StringImpl wide = Wide(asciiWide);
    servers[0].hostName = &wide;
    text = Convert(servers);
    Require(Text(text) == u"PROXY ab:1" && !Is8Bit(text));

    const std::u16string oneLatin1 = std::u16string(1, char16_t(0xE9));
    StringImpl single = Wide(oneLatin1);
    servers[0].hostName = &single;
    text = Convert(servers);
    Require(Text(text) == std::u16string(u"PROXY ") + char16_t(0xE9) + u":1" && Is8Bit(text));

    const std::u16string oneWide = std::u16string(1, char16_t(0x0100));
    StringImpl singleWide = Wide(oneWide);
    servers[0].hostName = &singleWide;
    text = Convert(servers);
    Require(Text(text) == std::u16string(u"PROXY ") + char16_t(0x0100) + u":1" && !Is8Bit(text));

    const std::u16string emptyWide;
    StringImpl none = Wide(emptyWide);
    servers[0].hostName = &none;
    text = Convert(servers);
    Require(Text(text) == u"PROXY :1" && Is8Bit(text));

    StringImpl narrow = Narrow("n");
    std::vector<ProxyServer> mixed{
        {NKWebKit::ProxyAbi::ProxyTypeHTTP, &narrow, 1},
        {NKWebKit::ProxyAbi::ProxyTypeSOCKS, &wide, 2},
        {NKWebKit::ProxyAbi::ProxyTypeHTTP, &single, 3},
        {NKWebKit::ProxyAbi::ProxyTypeDirect, nullptr, 4},
    };
    text = Convert(mixed);
    Require(Text(text) == std::u16string(u"PROXY n:1; SOCKS ab:2; PROXY ") + char16_t(0xE9) + u":3; DIRECT" && !Is8Bit(text));
}

template<typename TAction> bool ThrowsLengthError(TAction action) {
    try {
        action();
    } catch (const std::length_error&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

std::uintptr_t g_rangeAddress = 0;
std::size_t g_rangeBytes = 0;
bool g_rangeSeen = false;

void RangeReadHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_rangeAddress && bytes == g_rangeBytes) g_rangeSeen = true;
}

void TestLongHost() {
    const std::string longNarrow(5000, 'a');
    StringImpl narrow{2, static_cast<unsigned>(longNarrow.size()), longNarrow.data(), 4};
    std::vector<ProxyServer> servers{{NKWebKit::ProxyAbi::ProxyTypeHTTP, &narrow, 80}};
    g_rangeAddress = reinterpret_cast<std::uintptr_t>(narrow.data);
    g_rangeBytes = longNarrow.size();
    g_rangeSeen = false;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&RangeReadHook);
    const String text = Convert(servers);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    Require(g_rangeSeen);
    Require(Text(text) == u"PROXY " + std::u16string(longNarrow.begin(), longNarrow.end()) + u":80" && Is8Bit(text));

    std::u16string longWide(5000, u'b');
    longWide[2500] = char16_t(0x0100);
    StringImpl wide{2, static_cast<unsigned>(longWide.size()), longWide.data(), 0};
    servers[0].hostName = &wide;
    const String wideText = Convert(servers);
    Require(Text(wideText) == u"PROXY " + longWide + u":80" && !Is8Bit(wideText));
}

void TestInvalid() {
    Require(ThrowsInvalidArgument([] { String text = ToString(nullptr); }));
    ProxyServerVector broken{nullptr, 0, 2};
    Require(ThrowsInvalidArgument([&] { String text = ToString(&broken); }));
    Require(ThrowsInvalidArgument([] { String text = ToString(reinterpret_cast<const ProxyServerVector*>(std::uintptr_t{0x10})); }));
    ProxyServerVector unreadableBuffer{reinterpret_cast<ProxyServer*>(std::uintptr_t{0x10}), 1, 1};
    Require(ThrowsInvalidArgument([&] { String text = ToString(&unreadableBuffer); }));
    StringImpl badHost{2, 3, reinterpret_cast<const void*>(std::uintptr_t{0x10}), 4};
    std::vector<ProxyServer> servers{{NKWebKit::ProxyAbi::ProxyTypeHTTP, &badHost, 80}};
    Require(ThrowsInvalidArgument([&] { String text = Convert(servers); }));
    StringImpl hugeHost{2, 0x7fffffff, "abc", 0};
    std::vector<ProxyServer> hugeServers{{NKWebKit::ProxyAbi::ProxyTypeHTTP, &hugeHost, 80}};
    Require(ThrowsLengthError([&] { String text = Convert(hugeServers); }));
}

void TestProxyServersForURL() {
    ProxyServer placeholder{};
    ProxyServerVector result{&placeholder, 5, 3};
    URL url{};
    Require(ForURL(&result, &url) == &result);
    Require(result.buffer == nullptr && result.capacity == 0 && result.size == 0);

    result = {&placeholder, 5, 3};
    Require(ForURL(&result, nullptr) == &result);
    Require(result.buffer == nullptr && result.capacity == 0 && result.size == 0);

    const String text = ToString(&result);
    Require(Text(text) == u"DIRECT");
    Require(ThrowsInvalidArgument([&] { ForURL(nullptr, &url); }));
    unsigned char* page = MapReadOnlyPage();
    auto* readOnly = reinterpret_cast<ProxyServerVector*>(page);
    Require(ThrowsInvalidArgument([&] { ForURL(readOnly, &url); }));
    UnmapPage(page);
}

}

int main() {
    TestEmpty();
    TestTypes();
    TestList();
    TestHostAndPort();
    TestWidth();
    TestLongHost();
    TestInvalid();
    TestProxyServersForURL();
    return 0;
}
