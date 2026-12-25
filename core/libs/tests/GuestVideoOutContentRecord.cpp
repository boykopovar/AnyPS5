#include "prx/libSceVideoOut/include/InventoryExports.hpp"
#include "prx/libSceVideoOut/include/LaterExports.hpp"
#include "prx/libc/include/General.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int InvalidAddress = static_cast<int>(0x80290002u);
constexpr int InvalidValue = static_cast<int>(0x80290001u);
constexpr std::size_t ContentRecordBytes = 0x40;
constexpr auto UnmappedAddress = static_cast<std::uintptr_t>(1);

void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "VideoOut content record: %s\n", message);
    std::abort();
}

template <typename TAction>
bool Faults(TAction&& action) {
    try {
        action();
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

std::size_t PageBytes() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

std::uint8_t* MapPages(std::size_t bytes, bool writable) {
#ifdef _WIN32
    const DWORD protection = writable ? PAGE_READWRITE : PAGE_READONLY;
    return static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, protection));
#else
    const int protection = writable ? (PROT_READ | PROT_WRITE) : PROT_READ;
    void* memory = mmap(nullptr, bytes, protection, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return memory == MAP_FAILED ? nullptr : static_cast<std::uint8_t*>(memory);
#endif
}

void UnmapPages(std::uint8_t* memory, std::size_t bytes) {
#ifdef _WIN32
    (void)bytes;
    VirtualFree(memory, 0, MEM_RELEASE);
#else
    munmap(memory, bytes);
#endif
}

bool ProtectReadOnly(std::uint8_t* memory, std::size_t bytes) {
#ifdef _WIN32
    DWORD previous = 0;
    return VirtualProtect(memory, bytes, PAGE_READONLY, &previous) != 0;
#else
    return mprotect(memory, bytes, PROT_READ) == 0;
#endif
}

void FillValidRecord(std::uint8_t* record) {
    std::memset(record, 0, ContentRecordBytes);
    record[0] = 0x1c;
    record[2] = 0xff;
    record[3] = 2;
    record[4] = 1;
    record[8] = 15;
}

}

int main() {
    Require(sceVideoOutSetContentType(~0u, nullptr) == InvalidAddress, "SetContentType accepted a null record");
    Require(sceVideoOutSetContentDynamicRange(~0u, nullptr) == InvalidAddress, "SetContentDynamicRange accepted a null record");

    const std::size_t page = PageBytes();
    std::uint8_t* mapped = MapPages(page, true);
    Require(mapped != nullptr, "could not map a writable content record");
    FillValidRecord(mapped);
    mapped[2] = 0xff;
    Require(sceVideoOutSetContentType(3, mapped) == 0 && mapped[2] == 3, "SetContentType did not store the type in a writable record");
    Require(sceVideoOutSetContentDynamicRange(0, mapped) == 0 && mapped[4] == 0, "SetContentDynamicRange did not store the range in a writable record");
    mapped[2] = 0xfe;
    std::array<std::uint8_t, ContentRecordBytes> invalid{};
    std::memcpy(invalid.data(), mapped, ContentRecordBytes);
    Require(sceVideoOutSetContentType(0, mapped) == InvalidValue && std::memcmp(mapped, invalid.data(), ContentRecordBytes) == 0,
            "SetContentType modified an invalid writable record");
    UnmapPages(mapped, page);

    auto* const unmapped = reinterpret_cast<void*>(UnmappedAddress);
    Require(Faults([&] { sceVideoOutSetContentType(0, unmapped); }), "SetContentType read an unmapped record");
    Require(Faults([&] { sceVideoOutSetContentDynamicRange(0, unmapped); }), "SetContentDynamicRange read an unmapped record");

    std::uint8_t* readOnly = MapPages(page, true);
    Require(readOnly != nullptr, "could not map a record to protect");
    FillValidRecord(readOnly);
    Require(ProtectReadOnly(readOnly, page), "could not make the content record read-only");
    Require(Faults([&] { sceVideoOutSetContentType(1, readOnly); }), "SetContentType wrote a read-only record");
    Require(Faults([&] { sceVideoOutSetContentDynamicRange(1, readOnly); }), "SetContentDynamicRange wrote a read-only record");
    Require(readOnly[2] == 0xff && readOnly[4] == 1, "a read-only content record was modified");
    UnmapPages(readOnly, page);

    std::uint8_t* partial = MapPages(page * 2, true);
    Require(partial != nullptr, "could not map a partial content record");
#ifdef _WIN32
    Require(VirtualFree(partial + page, page, MEM_DECOMMIT) != 0, "could not unmap the second page of a partial record");
#else
    Require(munmap(partial + page, page) == 0, "could not unmap the second page of a partial record");
#endif
    std::uint8_t* straddling = partial + page - 0x20;
    FillValidRecord(partial);
    std::memset(straddling, 0, 0x20);
    straddling[0] = 0x1c;
    straddling[2] = 0xff;
    straddling[3] = 2;
    straddling[4] = 1;
    straddling[8] = 15;
    Require(Faults([&] { sceVideoOutSetContentType(0, straddling); }), "SetContentType read a record that crosses an unmapped page");
    Require(Faults([&] { sceVideoOutSetContentDynamicRange(0, straddling); }), "SetContentDynamicRange read a record that crosses an unmapped page");
#ifdef _WIN32
    VirtualFree(partial, 0, MEM_RELEASE);
#else
    munmap(partial, page);
#endif

    std::puts("VideoOut content record tests passed");
    return 0;
}
