#include "prx/libSceNKWebKitRequirements/libSceNKWebKitRequirements.hpp"
#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "Assertion failed: %s\n", message);
        std::abort();
    }
}

template<typename TAction>
void RequireGuestFault(TAction action) {
    try {
        action();
    } catch (const GuestFaultError&) {
        return;
    }
    Require(false, "expected GuestFaultError");
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

unsigned char* MapPages(std::size_t bytes) {
#ifdef _WIN32
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr, "VirtualAlloc failed");
    return pages;
#else
    void* mapped = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED, "mmap failed");
    return static_cast<unsigned char*>(mapped);
#endif
}

void UnmapPages(unsigned char* pages, std::size_t bytes) {
#ifdef _WIN32
    static_cast<void>(bytes);
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0, "VirtualFree failed");
#else
    Require(munmap(pages, bytes) == 0, "munmap failed");
#endif
}

void ProtectNone(unsigned char* address, std::size_t bytes) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(address, bytes, PAGE_NOACCESS, &previous) != 0, "VirtualProtect none failed");
#else
    Require(mprotect(address, bytes, PROT_NONE) == 0, "mprotect none failed");
#endif
}

void ProtectReadOnly(unsigned char* address, std::size_t bytes) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(address, bytes, PAGE_READONLY, &previous) != 0, "VirtualProtect readonly failed");
#else
    Require(mprotect(address, bytes, PROT_READ) == 0, "mprotect readonly failed");
#endif
}

void FillCreateObject(NKWebKit::GuestJpegDecompress* cinfo, NKWebKit::GuestJpegErrorMgr* err, void* clientData) {
    std::memset(static_cast<void*>(cinfo), 0xA5, sizeof(*cinfo));
    cinfo->err = err;
    cinfo->client_data = clientData;
}

void CheckCreated(const NKWebKit::GuestJpegDecompress* cinfo, NKWebKit::GuestJpegErrorMgr* err, void* clientData) {
    Require(cinfo->err == err, "jpeg_CreateDecompress should keep err");
    Require(cinfo->client_data == clientData, "jpeg_CreateDecompress should keep client_data");
    Require(cinfo->src == nullptr, "jpeg_CreateDecompress should clear src");
    Require(cinfo->progress == nullptr, "jpeg_CreateDecompress should clear progress");
    Require(cinfo->is_decompressor == 1, "jpeg_CreateDecompress should mark a decompressor");
}

void TestValid() {
    NKWebKit::GuestJpegErrorMgr err{};
    jpeg_std_error_nid_postfix(&err);
    int clientData = 0;
    NKWebKit::GuestJpegDecompress cinfo{};
    FillCreateObject(&cinfo, &err, &clientData);
    jpeg_CreateDecompress_nid_postfix(&cinfo, 62, sizeof(cinfo));
    CheckCreated(&cinfo, &err, &clientData);
    jpeg_destroy_decompress_nid_postfix(&cinfo);
}

void TestNull() {
    bool rejected = false;
    try {
        jpeg_CreateDecompress_nid_postfix(nullptr, 62, sizeof(NKWebKit::GuestJpegDecompress));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected, "null cinfo should throw std::invalid_argument");
}

void TestUnmapped() {
    RequireGuestFault([] {
        jpeg_CreateDecompress_nid_postfix(reinterpret_cast<NKWebKit::GuestJpegDecompress*>(std::uintptr_t{0x10}), 62,
            sizeof(NKWebKit::GuestJpegDecompress));
    });
    const std::size_t page = PageSize();
    unsigned char* pages = MapPages(page);
    ProtectNone(pages, page);
    RequireGuestFault([&] {
        jpeg_CreateDecompress_nid_postfix(reinterpret_cast<NKWebKit::GuestJpegDecompress*>(pages), 62,
            sizeof(NKWebKit::GuestJpegDecompress));
    });
    UnmapPages(pages, page);
}

void TestReadOnly() {
    const std::size_t page = PageSize();
    const std::size_t bytes = page * 2;
    unsigned char* pages = MapPages(bytes);
    NKWebKit::GuestJpegErrorMgr err{};
    jpeg_std_error_nid_postfix(&err);
    int clientData = 0;
    auto* cinfo = reinterpret_cast<NKWebKit::GuestJpegDecompress*>(pages);
    FillCreateObject(cinfo, &err, &clientData);
    ProtectReadOnly(pages, bytes);
    RequireGuestFault([&] { jpeg_CreateDecompress_nid_postfix(cinfo, 62, sizeof(*cinfo)); });
    UnmapPages(pages, bytes);
}

void TestStraddleWritable() {
    const std::size_t page = PageSize();
    const std::size_t bytes = page * 2;
    Require(sizeof(NKWebKit::GuestJpegDecompress) > 64, "decompress object should span the chosen split");
    unsigned char* pages = MapPages(bytes);
    NKWebKit::GuestJpegErrorMgr err{};
    jpeg_std_error_nid_postfix(&err);
    int clientData = 0;
    auto* cinfo = reinterpret_cast<NKWebKit::GuestJpegDecompress*>(pages + page - 64);
    FillCreateObject(cinfo, &err, &clientData);
    jpeg_CreateDecompress_nid_postfix(cinfo, 62, sizeof(*cinfo));
    CheckCreated(cinfo, &err, &clientData);
    jpeg_destroy_decompress_nid_postfix(cinfo);
    UnmapPages(pages, bytes);
}

void TestStraddleUnmapped() {
    const std::size_t page = PageSize();
    const std::size_t bytes = page * 2;
    unsigned char* pages = MapPages(bytes);
    NKWebKit::GuestJpegErrorMgr err{};
    jpeg_std_error_nid_postfix(&err);
    int clientData = 0;
    auto* cinfo = reinterpret_cast<NKWebKit::GuestJpegDecompress*>(pages + page - 64);
    FillCreateObject(cinfo, &err, &clientData);
    ProtectNone(pages + page, page);
    RequireGuestFault([&] { jpeg_CreateDecompress_nid_postfix(cinfo, 62, sizeof(*cinfo)); });
    UnmapPages(pages, bytes);
}

}

int main() {
    TestValid();
    TestNull();
    TestUnmapped();
    TestReadOnly();
    TestStraddleWritable();
    TestStraddleUnmapped();
    std::puts("JPEG create guest access passed");
    return 0;
}
