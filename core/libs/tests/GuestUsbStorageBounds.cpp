#include "prx/libSceUsbStorage/libSceUsbStorage.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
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

constexpr int32_t Stale32 = 0x5A5A5A5A;
constexpr uint64_t Stale64 = 0x5A5A5A5A5A5A5A5Aull;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "USB_STORAGE_BOUNDS: %s\n", message);
    std::abort();
}

template <typename Call>
bool ThrowsWith(Call&& call, std::string_view expected) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find(expected) != std::string_view::npos;
    }
    return false;
}

void ClobberErrno(std::uintptr_t, std::size_t) {
    errno = 99;
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0, "page size");
    return static_cast<std::size_t>(size);
#endif
}

struct GuardSpan {
    std::uint8_t* base = nullptr;
    std::size_t page = 0;

    GuardSpan() : page(PageSize()) {
#ifdef _WIN32
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "guard VirtualAlloc");
        DWORD previous = 0;
        Require(VirtualProtect(base + page, page, PAGE_NOACCESS, &previous) != 0, "guard VirtualProtect");
#else
        void* mapped = mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "guard mmap");
        base = static_cast<std::uint8_t*>(mapped);
        Require(mprotect(base + page, page, PROT_NONE) == 0, "guard mprotect");
#endif
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        Require(VirtualFree(base, 0, MEM_RELEASE) != 0, "guard VirtualFree");
#else
        Require(munmap(base, page * 2) == 0, "guard munmap");
#endif
    }

    std::uint8_t* End() const { return base + page; }
};

struct ReadOnlyPage {
    std::uint8_t* base = nullptr;
    std::size_t page = 0;

    ReadOnlyPage(const void* data, std::size_t bytes) : page(PageSize()) {
        Require(bytes <= page, "readonly size");
#ifdef _WIN32
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "readonly VirtualAlloc");
        if (bytes > 0) std::memcpy(base, data, bytes);
        DWORD previous = 0;
        Require(VirtualProtect(base, page, PAGE_READONLY, &previous) != 0, "readonly VirtualProtect");
#else
        void* mapped = mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "readonly mmap");
        base = static_cast<std::uint8_t*>(mapped);
        if (bytes > 0) std::memcpy(base, data, bytes);
        Require(mprotect(base, page, PROT_READ) == 0, "readonly mprotect");
#endif
    }

    ~ReadOnlyPage() {
        if (!base) return;
#ifdef _WIN32
        Require(VirtualFree(base, 0, MEM_RELEASE) != 0, "readonly VirtualFree");
#else
        Require(munmap(base, page) == 0, "readonly munmap");
#endif
    }

    template <typename T>
    T* Ptr(std::size_t offset = 0) const {
        return reinterpret_cast<T*>(base + offset);
    }
};

struct FolderVolumeGuard {
    std::filesystem::path root;

    FolderVolumeGuard() {
        root = std::filesystem::temp_directory_path() / ("anyps5_usb_bounds_" + std::to_string(std::random_device{}()));
        std::filesystem::create_directories(root / "SubDir");
        std::ofstream file(root / "SubDir" / "sample.txt", std::ios::binary);
        file << "sample";
        file.close();
        Require(static_cast<bool>(file), "write sample file");
#ifdef _WIN32
        Require(_putenv_s("APS5_USB_STORAGE_PASSTHROUGH", "") == 0, "clear passthrough env");
        const auto wide = root.wstring();
        Require(_wputenv_s(L"ANYPS5_STORAGE_FOLDER", wide.c_str()) == 0, "set storage folder env");
#else
        Require(::unsetenv("APS5_USB_STORAGE_PASSTHROUGH") == 0, "clear passthrough env");
        const auto utf8 = root.u8string();
        const std::string text(utf8.begin(), utf8.end());
        Require(::setenv("ANYPS5_STORAGE_FOLDER", text.c_str(), 1) == 0, "set storage folder env");
#endif
    }

    ~FolderVolumeGuard() {
        sceUsbStorageTerm();
#ifdef _WIN32
        _wputenv_s(L"ANYPS5_STORAGE_FOLDER", L"");
#else
        ::unsetenv("ANYPS5_STORAGE_FOLDER");
#endif
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }
};

void CheckDeviceListAndInfoBounds(const GuardSpan& span) {
    std::array<std::uint32_t, UsbStorage::MaxDevices> validDevices{};
    std::int32_t validCount = Stale32;
    const std::array<std::uint32_t, UsbStorage::MaxDevices> roDevicesInit{7, 7, 7, 7, 7, 7, 7, 7};
    const ReadOnlyPage roDevices(roDevicesInit.data(), sizeof(roDevicesInit));
    const ReadOnlyPage roCount(&Stale32, sizeof(Stale32));

    auto* guardDevices = reinterpret_cast<std::uint32_t*>(span.End() - 2);
    auto* guardCount = reinterpret_cast<std::int32_t*>(span.End() - 2);
    auto* exactDevices = reinterpret_cast<std::uint32_t*>(span.End() - sizeof(std::uint32_t));
    auto* exactCount = reinterpret_cast<std::int32_t*>(span.End() - sizeof(std::int32_t));

    errno = 71;
    Require(sceUsbStorageGetDeviceList(guardDevices, &validCount) == UsbStorage::InvalidArgument, "GetDeviceList: guard devices");
    Require(errno == 71, "GetDeviceList: guard devices errno");
    Require(sceUsbStorageGetDeviceList(roDevices.Ptr<std::uint32_t>(), &validCount) == UsbStorage::InvalidArgument, "GetDeviceList: readonly devices");
    Require(*roDevices.Ptr<std::uint32_t>() == 7, "GetDeviceList: readonly devices intact");

    Require(sceUsbStorageGetDeviceList(validDevices.data(), guardCount) == UsbStorage::InvalidArgument, "GetDeviceList: guard count");
    Require(sceUsbStorageGetDeviceList(validDevices.data(), roCount.Ptr<std::int32_t>()) == UsbStorage::InvalidArgument, "GetDeviceList: readonly count");
    Require(*roCount.Ptr<std::int32_t>() == Stale32, "GetDeviceList: readonly count intact");

    *exactCount = Stale32;
    Require(sceUsbStorageGetDeviceList(validDevices.data(), exactCount) == 0, "GetDeviceList: exact count");
    Require(*exactCount == 1 && validDevices[0] == 0, "GetDeviceList: exact count values");

    validCount = Stale32;
    Require(sceUsbStorageGetDeviceList(exactDevices, &validCount) == 0, "GetDeviceList: exact devices");
    Require(validCount == 1 && exactDevices[0] == 0, "GetDeviceList: exact devices values");

    UsbStorageDeviceInfo sentinelInfo{};
    sentinelInfo.vendorId = 0xBEEF;
    const ReadOnlyPage roInfo(&sentinelInfo, sizeof(sentinelInfo));
    auto* guardInfo = reinterpret_cast<UsbStorageDeviceInfo*>(span.End() - sizeof(UsbStorageDeviceInfo) / 2);
    auto* exactInfo = reinterpret_cast<UsbStorageDeviceInfo*>(span.End() - sizeof(UsbStorageDeviceInfo));

    errno = 71;
    Require(sceUsbStorageGetDeviceInfo(0, guardInfo) == UsbStorage::InvalidArgument, "GetDeviceInfo: guard");
    Require(errno == 71, "GetDeviceInfo: guard errno");
    Require(sceUsbStorageGetDeviceInfo(0, roInfo.Ptr<UsbStorageDeviceInfo>()) == UsbStorage::InvalidArgument, "GetDeviceInfo: readonly");
    Require(roInfo.Ptr<UsbStorageDeviceInfo>()->vendorId == 0xBEEF, "GetDeviceInfo: readonly intact");
    std::memset(exactInfo, 0x5A, sizeof(*exactInfo));
    Require(sceUsbStorageGetDeviceInfo(0, exactInfo) == 0, "GetDeviceInfo: exact");
}

void CheckMountAndExistsBounds(const GuardSpan& span) {
    std::array<char, UsbStorage::MountPointSize> roMountInit{};
    roMountInit.fill(0x5A);
    const ReadOnlyPage roMount(roMountInit.data(), roMountInit.size());
    auto* guardMount = reinterpret_cast<char*>(span.End() - 9);
    auto* exactMount = reinterpret_cast<char*>(span.End() - 10);

    Require(sceUsbStorageGetMountPointOfShellCore(0, guardMount) == UsbStorage::InvalidArgument, "GetMountPoint: guard");
    Require(sceUsbStorageGetMountPointOfShellCore(0, roMount.Ptr<char>()) == UsbStorage::InvalidArgument, "GetMountPoint: readonly");
    Require(roMount.Ptr<char>()[0] == 0x5A, "GetMountPoint: readonly intact");
    std::memset(exactMount, 0x5A, 10);
    Require(sceUsbStorageGetMountPointOfShellCore(0, exactMount) == 0, "GetMountPoint: exact");
    Require(std::string_view(exactMount) == "/mnt/usb0", "GetMountPoint: exact value");

    const std::uint8_t staleByte = 0x5A;
    const ReadOnlyPage roExists(&staleByte, sizeof(staleByte));
    const ReadOnlyPage roSubDir("SubDir", 7);
    auto* guardExists = span.End();
    auto* exactExists = span.End() - 1;

    Require(ThrowsWith([&] { sceUsbStorageIsExist(0, "SubDir", guardExists); },
                       "sceUsbStorageIsExist: an unwritable output is not implemented"),
            "IsExist: guard exists");
    Require(ThrowsWith([&] { sceUsbStorageIsExist(0, "SubDir", roExists.Ptr<std::uint8_t>()); },
                       "sceUsbStorageIsExist: an unwritable output is not implemented"),
            "IsExist: readonly exists");
    Require(*roExists.Ptr<std::uint8_t>() == 0x5A, "IsExist: readonly exists intact");
    *exactExists = 0;
    Require(sceUsbStorageIsExist(0, roSubDir.Ptr<const char>(), exactExists) && *exactExists == 1, "IsExist: exact");
}

void CheckMapBounds(const GuardSpan& span) {
    std::array<char, UsbStorage::MountPointSize> mountBuf{};
    std::uint64_t mountId = Stale64;
    std::int32_t status = Stale32;

    std::array<char, UsbStorage::MountPointSize> roMountInit{};
    roMountInit.fill(0x5A);
    const ReadOnlyPage roMount(roMountInit.data(), roMountInit.size());
    const ReadOnlyPage roId(&Stale64, sizeof(Stale64));
    const ReadOnlyPage roStatus(&Stale32, sizeof(Stale32));
    const ReadOnlyPage roSubDir("SubDir", 7);

    auto* guardMount = reinterpret_cast<char*>(span.End() - 16);
    auto* exactMount = reinterpret_cast<char*>(span.End() - 17);
    auto* guardId = reinterpret_cast<std::uint64_t*>(span.End() - 4);
    auto* exactId = reinterpret_cast<std::uint64_t*>(span.End() - sizeof(std::uint64_t));
    auto* guardStatus = reinterpret_cast<std::int32_t*>(span.End() - 2);
    auto* exactStatus = reinterpret_cast<std::int32_t*>(span.End() - sizeof(std::int32_t));

    Require(sceUsbStorageRequestMap(0, roSubDir.Ptr<const char>(), 0, 0, guardMount, &mountId) == UsbStorage::InvalidArgument, "RequestMap: guard mount");
    Require(sceUsbStorageRequestMap(0, "SubDir", 0, 0, roMount.Ptr<char>(), &mountId) == UsbStorage::InvalidArgument, "RequestMap: readonly mount");
    Require(roMount.Ptr<char>()[0] == 0x5A, "RequestMap: readonly mount intact");
    errno = 71;
    Require(sceUsbStorageRequestMap(0, "SubDir", 0, 0, mountBuf.data(), guardId) == UsbStorage::InvalidArgument, "RequestMap: guard id");
    Require(errno == 71, "RequestMap: guard id errno");
    errno = 71;
    Require(sceUsbStorageRequestMap(0, "SubDir", 0, 0, mountBuf.data(), roId.Ptr<std::uint64_t>()) == UsbStorage::InvalidArgument, "RequestMap: readonly id");
    Require(errno == 71, "RequestMap: readonly id errno");
    Require(*roId.Ptr<std::uint64_t>() == Stale64, "RequestMap: readonly id intact");

    *exactId = Stale64;
    Require(sceUsbStorageRequestMap(0, "SubDir", 0, 0, mountBuf.data(), exactId) == 0, "RequestMap: exact id");
    Require(std::string_view(mountBuf.data()) == "/mnt/usb0/SubDir" && *exactId == 0, "RequestMap: exact id values");
    Require(sceUsbStorageRequestUnmap(0, "/mnt/usb0/SubDir") == 0, "RequestMap: unmap 1");

    std::memset(exactMount, 0x5A, 17);
    Require(sceUsbStorageRequestMap(0, roSubDir.Ptr<const char>(), 0, 0, exactMount, nullptr) == 0, "RequestMap: exact mount");
    Require(std::string_view(exactMount) == "/mnt/usb0/SubDir", "RequestMap: exact mount value");
    Require(sceUsbStorageRequestUnmap(0, "/mnt/usb0/SubDir") == 0, "RequestMap: unmap 2");

    Require(sceUsbStorageRequestMapWSB(0, roSubDir.Ptr<const char>(), 0, 0, guardMount, &status) == UsbStorage::InvalidArgument, "RequestMapWSB: guard mount");
    Require(sceUsbStorageRequestMapWSB(0, "SubDir", 0, 0, roMount.Ptr<char>(), &status) == UsbStorage::InvalidArgument, "RequestMapWSB: readonly mount");
    errno = 71;
    Require(sceUsbStorageRequestMapWSB(0, "SubDir", 0, 0, mountBuf.data(), guardStatus) == UsbStorage::InvalidArgument, "RequestMapWSB: guard status");
    Require(errno == 71, "RequestMapWSB: guard status errno");
    errno = 71;
    Require(sceUsbStorageRequestMapWSB(0, "SubDir", 0, 0, mountBuf.data(), roStatus.Ptr<std::int32_t>()) == UsbStorage::InvalidArgument, "RequestMapWSB: readonly status");
    Require(errno == 71, "RequestMapWSB: readonly status errno");
    Require(*roStatus.Ptr<std::int32_t>() == Stale32, "RequestMapWSB: readonly status intact");

    *exactStatus = Stale32;
    Require(sceUsbStorageRequestMapWSB(0, "SubDir", 0, 0, mountBuf.data(), exactStatus) == 0, "RequestMapWSB: exact status");
    Require(std::string_view(mountBuf.data()) == "/mnt/usb0/SubDir" && *exactStatus == 0, "RequestMapWSB: exact status value");
    Require(sceUsbStorageRequestUnmap(0, "/mnt/usb0/SubDir") == 0, "RequestMapWSB: unmap 1");

    std::memset(exactMount, 0x5A, 17);
    Require(sceUsbStorageRequestMapWSB(0, roSubDir.Ptr<const char>(), 0, 0, exactMount, nullptr) == 0, "RequestMapWSB: exact mount");
    Require(std::string_view(exactMount) == "/mnt/usb0/SubDir", "RequestMapWSB: exact mount value");
    Require(sceUsbStorageRequestUnmap(0, "/mnt/usb0/SubDir") == 0, "RequestMapWSB: unmap 2");
}

void CheckGetdentsBounds(const GuardSpan& span) {
    const ReadOnlyPage roFd(&Stale32, sizeof(Stale32));
    const ReadOnlyPage roBufSize(&Stale64, sizeof(Stale64));
    const ReadOnlyPage roBytesRead(&Stale64, sizeof(Stale64));
    std::array<std::uint8_t, 512> roBufInit{};
    roBufInit.fill(0x5A);
    const ReadOnlyPage roBuffer(roBufInit.data(), roBufInit.size());

    std::int32_t fd = -1;
    std::uint64_t bufSize = 0;
    auto* guardFd = reinterpret_cast<std::int32_t*>(span.End() - 2);
    auto* exactFd = reinterpret_cast<std::int32_t*>(span.End() - sizeof(std::int32_t));
    auto* guardBufSize = reinterpret_cast<std::uint64_t*>(span.End() - 4);
    auto* exactBufSize = reinterpret_cast<std::uint64_t*>(span.End() - sizeof(std::uint64_t));

    Require(sceUsbStorageGetdentsOpen(0, guardFd, &bufSize) == UsbStorage::InvalidArgument, "GetdentsOpen: guard fd");
    Require(sceUsbStorageGetdentsOpen(0, roFd.Ptr<std::int32_t>(), &bufSize) == UsbStorage::InvalidArgument, "GetdentsOpen: readonly fd");
    Require(*roFd.Ptr<std::int32_t>() == Stale32, "GetdentsOpen: readonly fd intact");
    Require(sceUsbStorageGetdentsOpen(0, &fd, guardBufSize) == UsbStorage::InvalidArgument, "GetdentsOpen: guard bufSize");
    Require(sceUsbStorageGetdentsOpen(0, &fd, roBufSize.Ptr<std::uint64_t>()) == UsbStorage::InvalidArgument, "GetdentsOpen: readonly bufSize");
    Require(*roBufSize.Ptr<std::uint64_t>() == Stale64, "GetdentsOpen: readonly bufSize intact");

    *exactFd = -1;
    Require(sceUsbStorageGetdentsOpen(0, exactFd, &bufSize) == 0 && *exactFd >= 0 && bufSize > 0, "GetdentsOpen: exact fd");
    fd = *exactFd;

    *exactBufSize = 0;
    Require(sceUsbStorageGetdentsOpen(0, &fd, exactBufSize) == 0 && fd >= 0 && *exactBufSize > 0, "GetdentsOpen: exact bufSize");

    std::vector<std::uint8_t> validBuf(static_cast<std::size_t>(*exactBufSize > 512 ? 512 : *exactBufSize), 0);
    std::uint64_t bytesRead = Stale64;
    auto* guardBytesRead = reinterpret_cast<std::uint64_t*>(span.End() - 4);
    auto* exactBytesRead = reinterpret_cast<std::uint64_t*>(span.End() - sizeof(std::uint64_t));
    auto* guardBuffer = span.End() - 4;
    auto* exactBuffer = span.End() - 16;

    errno = 71;
    Require(sceUsbStorageGetdentsRead(fd, guardBuffer, 256, &bytesRead) == UsbStorage::InvalidArgument, "GetdentsRead: guard buffer");
    Require(errno == 71, "GetdentsRead: guard buffer errno");
    errno = 71;
    Require(sceUsbStorageGetdentsRead(fd, roBuffer.Ptr<void>(), roBufInit.size(), &bytesRead) == UsbStorage::InvalidArgument,
            "GetdentsRead: readonly buffer");
    Require(errno == 71, "GetdentsRead: readonly buffer errno");
    Require(roBuffer.Ptr<std::uint8_t>()[0] == 0x5A, "GetdentsRead: readonly buffer intact");

    bytesRead = Stale64;
    Require(sceUsbStorageGetdentsRead(fd, exactBuffer, 16, &bytesRead) == 0 && bytesRead == 16, "GetdentsRead: exact buffer");
    Require(sceUsbStorageGetdentsClose(fd) == 0, "GetdentsClose: 1");

    std::int32_t fd2 = -1;
    Require(sceUsbStorageGetdentsOpen(0, &fd2, &bufSize) == 0 && fd2 >= 0, "GetdentsOpen: fd2");
    errno = 71;
    Require(sceUsbStorageGetdentsRead(fd2, validBuf.data(), validBuf.size(), guardBytesRead) == UsbStorage::InvalidArgument,
            "GetdentsRead: guard bytesRead");
    Require(errno == 71, "GetdentsRead: guard bytesRead errno");
    Require(sceUsbStorageGetdentsClose(fd2) == 0, "GetdentsClose: 2");

    std::int32_t fd3 = -1;
    Require(sceUsbStorageGetdentsOpen(0, &fd3, &bufSize) == 0 && fd3 >= 0, "GetdentsOpen: fd3");
    errno = 71;
    Require(sceUsbStorageGetdentsRead(fd3, validBuf.data(), validBuf.size(), roBytesRead.Ptr<std::uint64_t>()) == UsbStorage::InvalidArgument,
            "GetdentsRead: readonly bytesRead");
    Require(errno == 71, "GetdentsRead: readonly bytesRead errno");
    Require(*roBytesRead.Ptr<std::uint64_t>() == Stale64, "GetdentsRead: readonly bytesRead intact");
    Require(sceUsbStorageGetdentsClose(fd3) == 0, "GetdentsClose: 3");

    std::int32_t fd4 = -1;
    Require(sceUsbStorageGetdentsOpen(0, &fd4, &bufSize) == 0 && fd4 >= 0, "GetdentsOpen: fd4");
    *exactBytesRead = Stale64;
    Require(sceUsbStorageGetdentsRead(fd4, validBuf.data(), validBuf.size(), exactBytesRead) == 0 && *exactBytesRead == 16,
            "GetdentsRead: exact bytesRead");
    Require(sceUsbStorageGetdentsClose(fd4) == 0, "GetdentsClose: 4");
}

}

int main() {
    const FolderVolumeGuard folder;
    Require(sceUsbStorageInit(nullptr) == 0, "Init");
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
    const GuardSpan span;
    CheckDeviceListAndInfoBounds(span);
    CheckMountAndExistsBounds(span);
    CheckMapBounds(span);
    CheckGetdentsBounds(span);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(sceUsbStorageTerm() == 0, "Term");
    std::puts("UsbStorage bounds tests passed");
    return 0;
}
