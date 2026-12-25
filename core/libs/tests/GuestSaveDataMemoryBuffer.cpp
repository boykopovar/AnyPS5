#include "prx/libSceSaveData/include/Api.hpp"
#include "prx/libSceSaveData.native/include/Api.hpp"
#include "SceTypes.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

constexpr int SaveDataOk = 0;
constexpr int SaveDataErrorParameter = -2137063424;
constexpr std::int32_t UserId = 41;
constexpr std::size_t MemorySize = 0x1000;
constexpr std::size_t PageSize = 4096;

void Require(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "savedata memory buffer check failed: %s\n", what);
    std::abort();
}

std::uint8_t* AllocateWritableThenUnreadablePages() {
#ifdef _WIN32
    void* pages = VirtualAlloc(nullptr, 2 * PageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    DWORD previous = 0;
    if (pages != nullptr && !VirtualProtect(static_cast<std::uint8_t*>(pages) + PageSize, PageSize, PAGE_NOACCESS, &previous)) {
        VirtualFree(pages, 0, MEM_RELEASE);
        return nullptr;
    }
    return static_cast<std::uint8_t*>(pages);
#else
    void* pages = mmap(nullptr, 2 * PageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (pages == MAP_FAILED) return nullptr;
    if (mprotect(static_cast<std::uint8_t*>(pages) + PageSize, PageSize, PROT_NONE) != 0) {
        munmap(pages, 2 * PageSize);
        return nullptr;
    }
    return static_cast<std::uint8_t*>(pages);
#endif
}

void FreePages(std::uint8_t* pages) {
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, 2 * PageSize);
#endif
}

std::uint8_t* AllocateReadOnlyPage() {
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, PageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (page == nullptr) return nullptr;
    std::memset(page, 0xA5, PageSize);
    DWORD previous = 0;
    if (!VirtualProtect(page, PageSize, PAGE_READONLY, &previous)) {
        VirtualFree(page, 0, MEM_RELEASE);
        return nullptr;
    }
    return static_cast<std::uint8_t*>(page);
#else
    void* page = mmap(nullptr, PageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (page == MAP_FAILED) return nullptr;
    std::memset(page, 0xA5, PageSize);
    if (mprotect(page, PageSize, PROT_READ) != 0) {
        munmap(page, PageSize);
        return nullptr;
    }
    return static_cast<std::uint8_t*>(page);
#endif
}

void FreeReadOnlyPage(std::uint8_t* page) {
#ifdef _WIN32
    VirtualFree(page, 0, MEM_RELEASE);
#else
    munmap(page, PageSize);
#endif
}

}

int main() {
    const auto previous = std::filesystem::current_path();
    const auto root = std::filesystem::temp_directory_path() /
        ("anyps5-savedata-memory-buffer-" + std::to_string(std::random_device{}()));
    Require(std::filesystem::create_directory(root), "create working directory");
    std::filesystem::current_path(root);

    Require(sceSaveDataInitialize3(nullptr) == SaveDataOk, "initialize");
    SaveDataMemorySetup2 setup{};
    setup.user_id = UserId;
    setup.memory_size = MemorySize;
    SaveDataMemorySetupResult setupResult{};
    Require(sceSaveDataSetupSaveDataMemory2(&setup, &setupResult) == SaveDataOk, "setup memory");

    std::array<char, 16> written{'s', 'a', 'v', 'e', '-', 'm', 'e', 'm', 'o', 'r', 'y', '-', 'b', 'u', 'f', '!'};
    SaveDataMemoryData writeData{};
    writeData.buf = written.data();
    writeData.buf_size = written.size();
    writeData.offset = 0x40;
    SaveDataMemorySet2 set{};
    set.user_id = UserId;
    set.data = &writeData;
    set.data_num = 1;
    Require(sceSaveDataSetSaveDataMemory2(&set) == SaveDataOk, "store bytes");

    SaveDataMemoryData unmapped{};
    unmapped.buf = reinterpret_cast<void*>(0x10);
    unmapped.buf_size = written.size();
    unmapped.offset = 0x40;
    SaveDataMemoryGet2 getUnmapped{};
    getUnmapped.user_id = UserId;
    getUnmapped.data = &unmapped;
    errno = 71;
    Require(sceSaveDataGetSaveDataMemory2(&getUnmapped) == SaveDataErrorParameter, "unmapped buffer returns PARAMETER");
    Require(errno == 71, "unmapped buffer preserves errno");
    errno = 72;
    Require(sceSaveDataGetSaveDataMemory(UserId, reinterpret_cast<void*>(0x10), written.size(), 0x40) == SaveDataErrorParameter, "v1 unmapped buffer returns PARAMETER");
    Require(errno == 72, "v1 unmapped buffer preserves errno");

    std::uint8_t* pages = AllocateWritableThenUnreadablePages();
    Require(pages != nullptr, "allocate straddling pages");
    SaveDataMemoryData straddling{};
    straddling.buf = pages + PageSize - 8;
    straddling.buf_size = written.size();
    straddling.offset = 0x40;
    SaveDataMemoryGet2 getStraddling{};
    getStraddling.user_id = UserId;
    getStraddling.data = &straddling;
    errno = 73;
    Require(sceSaveDataGetSaveDataMemory2(&getStraddling) == SaveDataErrorParameter, "straddling buffer returns PARAMETER");
    Require(errno == 73, "straddling buffer preserves errno");
    FreePages(pages);

    std::uint8_t* readOnly = AllocateReadOnlyPage();
    Require(readOnly != nullptr, "allocate read-only page");
    SaveDataMemoryData readOnlyData{};
    readOnlyData.buf = readOnly;
    readOnlyData.buf_size = written.size();
    readOnlyData.offset = 0x40;
    SaveDataMemoryGet2 getReadOnly{};
    getReadOnly.user_id = UserId;
    getReadOnly.data = &readOnlyData;
    errno = 74;
    Require(sceSaveDataGetSaveDataMemory2(&getReadOnly) == SaveDataErrorParameter, "read-only buffer returns PARAMETER");
    Require(errno == 74, "read-only buffer preserves errno");
    Require(readOnly[0] == 0xA5, "read-only buffer stays unchanged");
    FreeReadOnlyPage(readOnly);

    std::array<char, 16> read{};
    SaveDataMemoryData valid{};
    valid.buf = read.data();
    valid.buf_size = read.size();
    valid.offset = 0x40;
    SaveDataMemoryGet2 getValid{};
    getValid.user_id = UserId;
    getValid.data = &valid;
    Require(sceSaveDataGetSaveDataMemory2(&getValid) == SaveDataOk, "writable buffer succeeds");
    Require(read == written, "writable buffer receives stored bytes");
    std::array<char, 16> readV1{};
    Require(sceSaveDataGetSaveDataMemory(UserId, readV1.data(), readV1.size(), 0x40) == SaveDataOk, "v1 writable buffer succeeds");
    Require(readV1 == written, "v1 writable buffer receives stored bytes");

    Require(sceSaveDataTerminate() == SaveDataOk, "terminate");
    std::filesystem::current_path(previous);
    std::filesystem::remove_all(root);
    std::puts("savedata memory buffer tests passed");
    return 0;
}
