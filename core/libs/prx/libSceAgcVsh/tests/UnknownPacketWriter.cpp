#include "prx/libSceAgcVsh/include/Api.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::uint32_t Sentinel = 0xabcdef01u;
constexpr std::uintptr_t UnmappedAddress = 1;

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

constexpr std::array<std::uint32_t, 39> Expected{
    0xc0032200u, 0xf8110000u, 0x0000000fu, 0x00000000u, 0x22000000u,
    0xc0001200u, 0x00000002u,
    0xc0033700u, 0x038f048eu, 0x070cc102u, 0x00000008u, 0x00000000u,
    0xc0044000u, 0x038f048eu, 0x0c02b303u, 0x0c410807u, 0x00001006u, 0x0000000fu,
    0xc0044000u, 0x100e4100u, 0x0d430286u, 0x07834d06u, 0x058d068cu, 0x0000000fu,
    0xc0044000u, 0x0000002cu, 0x00000624u, 0xffff0458u, 0x000002ccu, 0x0000000fu,
    0xc0071e00u, 0x100e4100u, 0x0d430286u, 0x07834d06u, 0x058d068cu, 0x038f048eu, 0x0c02a803u, 0x0c410807u, 0x00001006u,
};

std::size_t PageBytes() {
#ifdef _WIN32
    return 4096;
#else
    const long page = sysconf(_SC_PAGESIZE);
    return page > 0 ? static_cast<std::size_t>(page) : 4096;
#endif
}

void* MapPages(std::size_t bytes) {
#ifdef _WIN32
    void* mapped = VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    check(mapped != nullptr, "VirtualAlloc failed");
    return mapped;
#else
    void* mapped = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    check(mapped != MAP_FAILED, "mmap failed");
    return mapped;
#endif
}

void UnmapPages(void* mapped, std::size_t bytes) {
#ifdef _WIN32
    (void)bytes;
    check(VirtualFree(mapped, 0, MEM_RELEASE) != 0, "VirtualFree failed");
#else
    check(munmap(mapped, bytes) == 0, "munmap failed");
#endif
}

void ProtectReadOnly(void* mapped, std::size_t bytes) {
#ifdef _WIN32
    DWORD previous = 0;
    check(VirtualProtect(mapped, bytes, PAGE_READONLY, &previous) != 0, "VirtualProtect read-only failed");
#else
    check(mprotect(mapped, bytes, PROT_READ) == 0, "mprotect read-only failed");
#endif
}

void ProtectNone(void* mapped, std::size_t bytes) {
#ifdef _WIN32
    DWORD previous = 0;
    check(VirtualProtect(mapped, bytes, PAGE_NOACCESS, &previous) != 0, "VirtualProtect no-access failed");
#else
    check(mprotect(mapped, bytes, PROT_NONE) == 0, "mprotect no-access failed");
#endif
}

template <typename TAction>
void RequireGuestFault(TAction&& action, const char* message) {
    try {
        action();
    } catch (const GuestFaultError&) {
        return;
    } catch (const std::runtime_error& error) {
        if (std::strstr(error.what(), " called with an input the console module faults on") != nullptr) return;
    }
    throw std::runtime_error(message);
}

void FillStream(CommandBuffer& buffer, std::uint32_t* words, std::size_t count) {
    std::fill(words, words + count, Sentinel);
    buffer = CommandBuffer{words, words + count, words, words + count, nullptr, nullptr, 0};
}

void testNullBuffer() {
    check(sceAgcVshUnknown_Aozdh0bCcO0(nullptr) == nullptr, "null buffer did not return nullptr");
}

void testStream() {
    std::array<std::uint32_t, 64> words{};
    words.fill(Sentinel);
    CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
    auto* packet = sceAgcVshUnknown_Aozdh0bCcO0(&buffer);
    check(packet == words.data(), "the stream did not start at the cursor");
    check(std::equal(Expected.begin(), Expected.end(), packet), "incorrect Vsh packet stream");
    check(buffer.cursor_up == words.data() + Expected.size(), "the cursor did not advance by the stream size");
    check(std::all_of(words.begin() + Expected.size(), words.end(), [](std::uint32_t word) { return word == Sentinel; }), "the stream wrote past its thirty-nine words");
}

bool APS5_VABI growInto(CommandBuffer* buffer, std::uint32_t count, void* userData) {
    auto& grown = *static_cast<std::array<std::uint32_t, 64>*>(userData);
    check(count == 39, "incorrect stream allocation request");
    buffer->bottom = grown.data();
    buffer->top = grown.data() + grown.size();
    buffer->cursor_up = grown.data();
    buffer->cursor_down = grown.data() + grown.size();
    return true;
}

bool APS5_VABI growFail(CommandBuffer*, std::uint32_t, void*) {
    return false;
}

void testGrow() {
    std::array<std::uint32_t, 8> small{};
    std::array<std::uint32_t, 64> large{};
    small.fill(Sentinel);
    large.fill(Sentinel);
    CommandBuffer buffer{small.data(), small.data() + small.size(), small.data(), small.data() + small.size(), growInto, &large, 0};
    auto* packet = sceAgcVshUnknown_Aozdh0bCcO0(&buffer);
    check(packet == large.data(), "the grown stream did not start at the new cursor");
    check(std::equal(Expected.begin(), Expected.end(), packet), "incorrect Vsh packet stream after growth");
    check(buffer.cursor_up == large.data() + Expected.size(), "the cursor did not advance after growth");
}

void testGrowFailure() {
    std::array<std::uint32_t, 8> small{};
    small.fill(Sentinel);
    CommandBuffer buffer{small.data(), small.data() + small.size(), small.data(), small.data() + small.size(), growFail, nullptr, 0};
    auto* packet = sceAgcVshUnknown_Aozdh0bCcO0(&buffer);
    check(packet == nullptr, "a failed grow did not return nullptr");
    check(buffer.cursor_up == small.data(), "a failed grow still advanced the cursor");
    check(std::all_of(small.begin(), small.end(), [](std::uint32_t word) { return word == Sentinel; }), "a failed grow still wrote");
}

void testUnmappedBuffer() {
    auto* unmapped = reinterpret_cast<CommandBuffer*>(UnmappedAddress);
    RequireGuestFault([&] { sceAgcVshUnknown_Aozdh0bCcO0(unmapped); }, "an unmapped buffer did not fault");
}

void testReadOnlyBuffer() {
    const std::size_t page = PageBytes();
    void* mapped = MapPages(page);
    std::array<std::uint32_t, 64> words{};
    words.fill(Sentinel);
    auto* buffer = static_cast<CommandBuffer*>(mapped);
    FillStream(*buffer, words.data(), words.size());
    auto* cursor = buffer->cursor_up;
    ProtectReadOnly(mapped, page);
    RequireGuestFault([&] { sceAgcVshUnknown_Aozdh0bCcO0(buffer); }, "a read-only buffer did not fault");
    check(buffer->cursor_up == cursor, "a read-only buffer still advanced the cursor");
    UnmapPages(mapped, page);
}

void testZeroAlignedCursor() {
    CommandBuffer buffer{};
    auto* cursor = static_cast<std::uint32_t*>(nullptr);
    buffer.bottom = cursor;
    buffer.cursor_up = cursor;
    buffer.cursor_down = cursor + 64;
    buffer.top = buffer.cursor_down;
    RequireGuestFault([&] { sceAgcVshUnknown_Aozdh0bCcO0(&buffer); }, "a zero-aligned cursor did not fault");
    check(buffer.cursor_up == cursor, "a zero-aligned cursor was modified");
}

void testUnmappedPacket() {
    std::array<std::uint32_t, 64> words{};
    CommandBuffer buffer{};
    FillStream(buffer, words.data(), words.size());
    buffer.cursor_up = reinterpret_cast<std::uint32_t*>(UnmappedAddress);
    buffer.cursor_down = buffer.cursor_up + words.size();
    buffer.bottom = buffer.cursor_up;
    buffer.top = buffer.cursor_down;
    RequireGuestFault([&] { sceAgcVshUnknown_Aozdh0bCcO0(&buffer); }, "an unmapped packet did not fault");
    check(buffer.cursor_up == reinterpret_cast<std::uint32_t*>(UnmappedAddress), "an unmapped packet still advanced the cursor");
}

void testReadOnlyPacket() {
    const std::size_t page = PageBytes();
    void* mapped = MapPages(page);
    auto* words = static_cast<std::uint32_t*>(mapped);
    const std::size_t count = page / sizeof(std::uint32_t);
    std::fill(words, words + count, Sentinel);
    CommandBuffer buffer{words, words + count, words, words + count, nullptr, nullptr, 0};
    ProtectReadOnly(mapped, page);
    RequireGuestFault([&] { sceAgcVshUnknown_Aozdh0bCcO0(&buffer); }, "a read-only packet did not fault");
    check(buffer.cursor_up == words, "a read-only packet still advanced the cursor");
    check(words[0] == Sentinel, "a read-only packet was written");
    UnmapPages(mapped, page);
}

void testStraddlingBuffer() {
    const std::size_t page = PageBytes();
    void* mapped = MapPages(page * 2);
    auto* bytes = static_cast<std::uint8_t*>(mapped);
    auto* buffer = reinterpret_cast<CommandBuffer*>(bytes + page - 16);
    std::array<std::uint32_t, 64> words{};
    FillStream(*buffer, words.data(), words.size());
    auto* packet = sceAgcVshUnknown_Aozdh0bCcO0(buffer);
    check(packet == words.data(), "a straddling buffer did not start at the cursor");
    check(std::equal(Expected.begin(), Expected.end(), packet), "incorrect Vsh packet stream from a straddling buffer");
    check(buffer->cursor_up == words.data() + Expected.size(), "a straddling buffer did not advance the cursor");
    UnmapPages(mapped, page * 2);
}

void testStraddlingPacket() {
    const std::size_t page = PageBytes();
    void* mapped = MapPages(page * 2);
    auto* bytes = static_cast<std::uint8_t*>(mapped);
    auto* words = reinterpret_cast<std::uint32_t*>(bytes + page - 16);
    const std::size_t count = 64;
    std::fill(words, words + count, Sentinel);
    CommandBuffer buffer{words, words + count, words, words + count, nullptr, nullptr, 0};
    auto* packet = sceAgcVshUnknown_Aozdh0bCcO0(&buffer);
    check(packet == words, "a straddling packet did not start at the cursor");
    check(std::equal(Expected.begin(), Expected.end(), packet), "incorrect Vsh packet stream across a page boundary");
    check(buffer.cursor_up == words + Expected.size(), "a straddling packet did not advance the cursor");
    UnmapPages(mapped, page * 2);
}

void testStraddlingUnmappedPacket() {
    const std::size_t page = PageBytes();
    void* mapped = MapPages(page * 2);
    auto* bytes = static_cast<std::uint8_t*>(mapped);
    ProtectNone(bytes + page, page);
    auto* words = reinterpret_cast<std::uint32_t*>(bytes + page - 16);
    CommandBuffer buffer{words, words + 64, words, words + 64, nullptr, nullptr, 0};
    RequireGuestFault([&] { sceAgcVshUnknown_Aozdh0bCcO0(&buffer); }, "a packet straddling into an unmapped page did not fault");
    check(buffer.cursor_up == words, "a packet straddling into an unmapped page still advanced the cursor");
    UnmapPages(mapped, page * 2);
}

void testStraddlingUnmappedBuffer() {
    const std::size_t page = PageBytes();
    void* mapped = MapPages(page * 2);
    auto* bytes = static_cast<std::uint8_t*>(mapped);
    ProtectNone(bytes + page, page);
    auto* buffer = reinterpret_cast<CommandBuffer*>(bytes + page - 16);
    RequireGuestFault([&] { sceAgcVshUnknown_Aozdh0bCcO0(buffer); }, "a buffer straddling into an unmapped page did not fault");
    UnmapPages(mapped, page * 2);
}

}

int main() {
    try {
        testNullBuffer();
        testStream();
        testGrow();
        testGrowFailure();
        testUnmappedBuffer();
        testReadOnlyBuffer();
        testZeroAlignedCursor();
        testUnmappedPacket();
        testReadOnlyPacket();
        testStraddlingBuffer();
        testStraddlingPacket();
        testStraddlingUnmappedPacket();
        testStraddlingUnmappedBuffer();
        std::puts("AGC Vsh unknown packet writer tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
