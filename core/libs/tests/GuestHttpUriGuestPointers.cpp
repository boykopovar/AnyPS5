#include "prx/libSceHttp/include/Http.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

static void Require(bool value) { if (!value) std::abort(); }

static std::uintptr_t watchedLow = 0;
static std::uintptr_t watchedHigh = 0;
static std::uintptr_t watchedTailEnd = 0;
static bool watchedRead = false;
static bool watchedPastEnd = false;

static void WatchReads(std::uintptr_t address, std::size_t bytes) {
    if (address < watchedHigh && address + bytes > watchedLow) watchedRead = true;
    if (address < watchedTailEnd && address + bytes > watchedHigh) watchedPastEnd = true;
}

int main() {
    constexpr int invalidUrl = static_cast<int>(0x80433060u);

    errno = 71;
    Require(sceHttpUriParse(nullptr, reinterpret_cast<const char*>(0x10), nullptr, nullptr, 0) == invalidUrl);
    Require(errno == 71);

    const std::string longUrl = "http://example.com/" + std::string(0x5000, 'a');
    std::size_t required = 0;
    Require(sceHttpUriParse(nullptr, longUrl.c_str(), nullptr, &required, 0) == 0);
    Require(required > 0x5000);

    errno = 71;
    Require(sceHttpUriParse(nullptr, "http://example.com/", nullptr, reinterpret_cast<std::size_t*>(0x10), 0) == static_cast<int>(0x804311FEu));
    Require(errno == 71);

    constexpr int invalidValue = static_cast<int>(0x804311FEu);
    SceHttpUriElement element{};
    std::uint8_t pool[1024]{};
    errno = 71;
    Require(sceHttpUriParse(reinterpret_cast<SceHttpUriElement*>(0x10), "http://example.com/", pool, nullptr, sizeof(pool)) == invalidValue);
    Require(errno == 71);
    errno = 71;
    Require(sceHttpUriParse(&element, "http://example.com/", reinterpret_cast<void*>(0x10), nullptr, sizeof(pool)) == invalidValue);
    Require(errno == 71);
    Require(sceHttpUriParse(&element, "http://example.com/", pool, nullptr, sizeof(pool)) == 0);
    Require(element.hostname != nullptr && std::string(element.hostname) == "example.com");

    std::memset(&element, 0xAB, sizeof(element));
    std::memset(pool, 0, sizeof(pool));
    errno = 71;
    Require(sceHttpUriCopy(&element, reinterpret_cast<const SceHttpUriElement*>(0x10), pool, sizeof(pool), nullptr) == invalidUrl);
    Require(errno == 71);

    SceHttpUriElement source{};
    source.hostname = const_cast<char*>("example.com");
    source.port = 8080;
    Require(sceHttpUriCopy(&element, &source, pool, sizeof(pool), nullptr) == 0);
    Require(std::string(element.hostname) == "example.com" && element.port == 8080);

    source.hostname = reinterpret_cast<char*>(0x10);
    Require(sceHttpUriCopy(&element, &source, pool, sizeof(pool), nullptr) == invalidUrl);

    source.hostname = const_cast<char*>("example.com");
    errno = 71;
    Require(sceHttpUriCopy(reinterpret_cast<SceHttpUriElement*>(0x10), &source, pool, sizeof(pool), nullptr) == invalidValue);
    Require(errno == 71);
    errno = 71;
    Require(sceHttpUriCopy(&element, &source, reinterpret_cast<void*>(0x10), sizeof(pool), nullptr) == invalidValue);
    Require(errno == 71);
    errno = 71;
    Require(sceHttpUriCopy(nullptr, &source, nullptr, 0, reinterpret_cast<std::size_t*>(0x10)) == invalidValue);
    Require(errno == 71);
    std::size_t copiedRequired = 0;
    Require(sceHttpUriCopy(nullptr, &source, nullptr, 0, &copiedRequired) == 0 && copiedRequired == 16);

    char built[128]{};
    constexpr std::uint32_t buildPath = 0x08;
    errno = 71;
    Require(sceHttpUriBuild(built, nullptr, sizeof(built),
                            reinterpret_cast<const SceHttpUriElement*>(0x10), buildPath) == invalidUrl);
    Require(errno == 71);

    SceHttpUriElement builtElement{};
    builtElement.path = reinterpret_cast<char*>(0x10);
    errno = 71;
    Require(sceHttpUriBuild(built, nullptr, sizeof(built), &builtElement, buildPath) == invalidUrl);
    Require(errno == 71);

    std::memset(built, 'Z', sizeof(built));
    Require(sceHttpUriBuild(built, nullptr, sizeof(built), &builtElement, 0) == 0 &&
            std::string(built) == "//");
    Require(built[2] == 0 && built[3] == 'Z');

    errno = 71;
    Require(sceHttpUriMerge(built, reinterpret_cast<const char*>(0x10), "/x", nullptr, sizeof(built), 0) == invalidUrl);
    Require(errno == 71);
    errno = 71;
    Require(sceHttpUriMerge(built, "http://example.com/a", reinterpret_cast<const char*>(0x10),
                            nullptr, sizeof(built), 0) == invalidUrl);
    Require(errno == 71);
    Require(sceHttpUriMerge(built, "http://example.com/a", "b", nullptr, sizeof(built), 0) == 0 &&
            std::string(built) == "http://example.com/b");

    const std::string longRelative(20000, 'b');
    std::size_t longRequired = 0;
    Require(sceHttpUriMerge(nullptr, "http://example.com/a", longRelative.c_str(), &longRequired, 0, 0) == 0 &&
            longRequired == 32832);

    const std::string longUserinfo = "//u:" + std::string(20000, 'u') + "@host/x";
    std::size_t userinfoRequired = 0;
    Require(sceHttpUriMerge(nullptr, "http://example.com/a", longUserinfo.c_str(), &userinfoRequired, 0, 0) == 0 &&
            userinfoRequired == 32832);

    alignas(16) std::uint8_t relativeBuffer[32] = {};
    std::memcpy(relativeBuffer, "b", 2);
    const char* const relativeText = reinterpret_cast<const char*>(relativeBuffer);
    watchedLow = reinterpret_cast<std::uintptr_t>(relativeBuffer);
    watchedHigh = watchedLow + 2;
    watchedTailEnd = watchedLow + sizeof(relativeBuffer);
    watchedRead = false;
    watchedPastEnd = false;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&WatchReads);
    const int rejected = sceHttpUriMerge(nullptr, "http://[::1/", relativeText, nullptr, 0, 0);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    Require(rejected == invalidUrl && !watchedRead && !watchedPastEnd);

    watchedRead = false;
    watchedPastEnd = false;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&WatchReads);
    std::size_t mergeRequired = 0;
    const int merged = sceHttpUriMerge(nullptr, "http://example.com/a", relativeText, &mergeRequired, 0, 0);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    Require(merged == 0 && watchedRead && !watchedPastEnd);

    alignas(16) std::uint8_t pathBuffer[32] = {};
    std::memcpy(pathBuffer, "/ok", 4);
    builtElement.path = reinterpret_cast<char*>(pathBuffer);
    watchedLow = reinterpret_cast<std::uintptr_t>(pathBuffer);
    watchedHigh = watchedLow + 4;
    watchedTailEnd = watchedLow + sizeof(pathBuffer);
    watchedRead = false;
    watchedPastEnd = false;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&WatchReads);
    const int builtField = sceHttpUriBuild(built, nullptr, sizeof(built), &builtElement, buildPath);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    Require(builtField == 0 && watchedRead && !watchedPastEnd);
    return 0;
}
