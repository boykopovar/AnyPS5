#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "POSIX scalar I/O check failed at line %d (guest errno %d)\n", line, *__error_nid_postfix());
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

#ifndef _WIN32
static constexpr int GuestEagain = 35;
static constexpr int GuestEisdir = 21;
#endif

template <typename Operation>
static void CheckPosixFailure(Operation operation, int expectedError, int line) {
    std::int64_t result = 0;
    try {
        result = operation();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "POSIX syscall threw instead of returning -1: %s\n", error.what());
        Check(false, line);
        return;
    }
    Check(result == -1 && *__error_nid_postfix() == expectedError, line);
}

#define RequirePosixFailure(operation, error) CheckPosixFailure((operation), (error), __LINE__)

static void CheckInaccessibleBuffer(int reader, int writer, bool positioned) {
    constexpr std::size_t Page = 0x4000;
    constexpr std::int32_t KernelEfault = static_cast<std::int32_t>(0x8002000eu);
    auto* const pages = static_cast<char*>(mmap_nid_postfix(nullptr, 2 * Page, 3, 0x1002, -1, 0));
    Require(pages != reinterpret_cast<char*>(-1) && mprotect_nid_postfix(pages + Page, Page, 0) == 0);
#ifdef _WIN32
    const std::array<char*, 2> buffers{pages + Page, pages + Page - 2};
#else
    const std::array<char*, 1> buffers{pages + Page};
#endif
    for (char* const buffer : buffers) {
        const KernelIovec vector{buffer, 4};
        RequirePosixFailure([&] { return write_nid_postfix(writer, buffer, 4); }, EFAULT);
        RequirePosixFailure([&] { return writev_nid_postfix(writer, &vector, 1); }, EFAULT);
        Require(sceKernelWrite(writer, buffer, 4) == KernelEfault && sceKernelWritev(writer, &vector, 1) == KernelEfault);
        if (reader >= 0) {
            RequirePosixFailure([&] { return read_nid_postfix(reader, buffer, 4); }, EFAULT);
            RequirePosixFailure([&] { return readv_nid_postfix(reader, &vector, 1); }, EFAULT);
            Require(sceKernelRead(reader, buffer, 4) == KernelEfault && sceKernelReadv(reader, &vector, 1) == KernelEfault);
        }
        if (!positioned) continue;
        RequirePosixFailure([&] { return pwrite_nid_disambig1_nid_postfix(writer, buffer, 4, 0); }, EFAULT);
        RequirePosixFailure([&] { return pwritev_nid_postfix(writer, &vector, 1, 0); }, EFAULT);
        Require(sceKernelPwrite(writer, buffer, 4, 0) == KernelEfault && sceKernelPwritev(writer, &vector, 1, 0) == KernelEfault);
        RequirePosixFailure([&] { return pread_nid_postfix(reader, buffer, 4, 0); }, EFAULT);
        RequirePosixFailure([&] { return preadv_nid_postfix(reader, &vector, 1, 0); }, EFAULT);
        Require(sceKernelPread(reader, buffer, 4, 0) == KernelEfault && sceKernelPreadv(reader, &vector, 1, 0) == KernelEfault);
    }
    Require(munmap_nid_postfix(pages, 2 * Page) == 0);
}

static void CheckInaccessibleBuffers(const char* path) {
    char data[8]{};
    for (const int flags : {SCE_KERNEL_O_RDWR | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_TRUNC, SCE_KERNEL_O_RDWR | SCE_KERNEL_O_APPEND}) {
        const int file = sceKernelOpen(path, flags, 0600);
        Require(file >= 0 && sceKernelPwrite(file, "12345678", 8, 0) == 8 && lseek_nid_postfix(file, 0, SEEK_SET) == 0);
        CheckInaccessibleBuffer(file, file, true);
        Require(lseek_nid_postfix(file, 0, SEEK_CUR) == 0 && read_nid_postfix(file, data, 8) == 8 && std::memcmp(data, "12345678", 8) == 0);
        Require(close_nid_postfix(file) == 0);
    }
    Require(unlink_nid_postfix(path) == 0);
    const int shared = shm_open_nid_postfix(reinterpret_cast<const char*>(1), 2, 0600);
    Require(shared >= 0 && ftruncate_nid_postfix(shared, 0x4000) == 0);
    CheckInaccessibleBuffer(shared, shared, true);
    Require(close_nid_postfix(shared) == 0);
    int ends[2]{};
    Require(pipe_nid_postfix(ends) == 0 && write_nid_postfix(ends[1], "12345678", 8) == 8);
    CheckInaccessibleBuffer(ends[0], ends[1], false);
    Require(read_nid_postfix(ends[0], data, 8) == 8 && std::memcmp(data, "12345678", 8) == 0);
    Require(close_nid_postfix(ends[0]) == 0 && close_nid_postfix(ends[1]) == 0);
    const int null = sceKernelOpen("/dev/null", SCE_KERNEL_O_RDWR, 0);
    auto* const page = static_cast<char*>(mmap_nid_postfix(nullptr, 0x4000, 0, 0x1002, -1, 0));
    const KernelIovec discarded{page, 4};
    Require(null >= 0 && page != reinterpret_cast<char*>(-1));
    Require(write_nid_postfix(null, page, 4) == 4 && sceKernelWrite(null, page, 4) == 4 && writev_nid_postfix(null, &discarded, 1) == 4);
    Require(munmap_nid_postfix(page, 0x4000) == 0 && close_nid_postfix(null) == 0);
#ifdef _WIN32
    CheckInaccessibleBuffer(-1, 1, false);
    CheckInaccessibleBuffer(-1, 2, false);
#endif
}

static constexpr int SeekData = 3;
static constexpr int SeekHole = 4;
static constexpr int GuestEnxio = 6;
static constexpr int GuestEnotty = 25;

static void CheckRegion(int descriptor, std::int64_t offset, int whence, std::int64_t expected, int line) {
    for (const bool posix : {false, true}) {
        Check(sceKernelLseek(descriptor, 0, SEEK_SET) == 0, line);
        Check((posix ? lseek_nid_postfix(descriptor, offset, whence) : sceKernelLseek(descriptor, offset, whence)) == expected, line);
        Check(sceKernelLseek(descriptor, 0, SEEK_CUR) == expected, line);
    }
}

static void CheckRegionFailure(int descriptor, std::int64_t offset, int whence, int error, int line) {
    const std::int64_t position = sceKernelLseek(descriptor, 0, SEEK_CUR);
    Check(sceKernelLseek(descriptor, offset, whence) == static_cast<std::int32_t>(0x80020000u + error), line);
    CheckPosixFailure([&] { return lseek_nid_postfix(descriptor, offset, whence); }, error, line);
    Check(sceKernelLseek(descriptor, 0, SEEK_CUR) == position, line);
}

#define RequireRegion(descriptor, offset, whence, expected) CheckRegion((descriptor), (offset), (whence), (expected), __LINE__)
#define RequireRegionFailure(descriptor, offset, whence, error) CheckRegionFailure((descriptor), (offset), (whence), (error), __LINE__)

static bool HostKeepsHoles(const std::filesystem::path& file) {
#ifdef _WIN32
    DWORD flags = 0;
    std::array<wchar_t, 1024> volume{};
    Require(GetVolumePathNameW(std::filesystem::absolute(file).c_str(), volume.data(), static_cast<DWORD>(volume.size())));
    Require(GetVolumeInformationW(volume.data(), nullptr, 0, nullptr, nullptr, &flags, nullptr, 0));
    return (flags & FILE_SUPPORTS_SPARSE_FILES) != 0;
#else
    const int host = ::open(file.c_str(), O_RDONLY);
    Require(host >= 0);
    const auto hole = ::lseek(host, 0, SEEK_HOLE);
    const auto size = ::lseek(host, 0, SEEK_END);
    Require(::close(host) == 0);
    return hole >= 0 && hole < size;
#endif
}

static void SeeksDataAndHoles(const std::filesystem::path& root) {
    const auto file = root / "regions.bin";
    const auto name = file.string();
    const int descriptor = open_nid_postfix(name.c_str(), SCE_KERNEL_O_RDWR | SCE_KERNEL_O_CREAT, 0600);
    Require(descriptor >= 0);
    for (const int whence : {SeekData, SeekHole}) {
        RequireRegionFailure(descriptor, 0, whence, GuestEnxio);
    }
    Require(write_nid_postfix(descriptor, "abc", 3) == 3);
    const int writer = open_nid_postfix(name.c_str(), SCE_KERNEL_O_WRONLY, 0);
    Require(writer >= 0);
    for (const int opened : {descriptor, writer}) {
        RequireRegion(opened, 0, SeekData, 0);
        RequireRegion(opened, 2, SeekData, 2);
        RequireRegion(opened, 0, SeekHole, 3);
        RequireRegion(opened, 2, SeekHole, 3);
        Require(sceKernelLseek(opened, 1, SEEK_SET) == 1);
        for (const int whence : {SeekData, SeekHole}) {
            for (const std::int64_t offset : {std::int64_t{3}, std::int64_t{4}, std::int64_t{-1}, std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::max()}) {
                RequireRegionFailure(opened, offset, whence, GuestEnxio);
            }
        }
    }
    Require(close_nid_postfix(writer) == 0);
    constexpr std::int64_t island = std::int64_t{4} << 20;
    constexpr std::int64_t end = std::int64_t{8} << 20;
    Require(ftruncate_nid_postfix(descriptor, end) == 0);
    Require(pwrite_nid_disambig1_nid_postfix(descriptor, "island", 6, island) == 6);
    RequireRegion(descriptor, 0, SeekData, 0);
    RequireRegion(descriptor, island + 3, SeekData, island + 3);
    if (HostKeepsHoles(file)) {
        const std::int64_t first = sceKernelLseek(descriptor, 0, SeekHole);
        Require(first >= 3 && first < island);
        RequireRegion(descriptor, first, SeekHole, first);
        RequireRegion(descriptor, first + 1, SeekHole, first + 1);
        const std::int64_t data = sceKernelLseek(descriptor, first, SeekData);
        Require(data > first && data <= island);
        RequireRegion(descriptor, first + 1, SeekData, data);
        const std::int64_t second = sceKernelLseek(descriptor, island, SeekHole);
        Require(second >= island + 6 && second < end);
        RequireRegionFailure(descriptor, second, SeekData, GuestEnxio);
    } else {
        RequireRegion(descriptor, 0, SeekHole, end);
    }
    Require(close_nid_postfix(descriptor) == 0);
    Require(std::filesystem::remove(file));

    const auto directoryName = root.string();
    const int directory = open_nid_postfix(directoryName.c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    const int shared = shm_open_nid_postfix(reinterpret_cast<const char*>(1), 2, 0600);
    Require(shared >= 0 && ftruncate_nid_postfix(shared, 16) == 0);
    for (const int whence : {SeekData, SeekHole}) {
        RequireRegionFailure(directory, 0, whence, GuestEnotty);
        RequireRegionFailure(directory, -1, whence, GuestEnotty);
        RequireRegionFailure(shared, 0, whence, EINVAL);
        RequireRegionFailure(shared, 16, whence, EINVAL);
    }
    Require(close_nid_postfix(shared) == 0);
    Require(close_nid_postfix(directory) == 0);
}

int main() {
    const auto root = std::filesystem::path("anyps5-posix-scalar-io-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directory(root));
    SeeksDataAndHoles(root);
    CheckInaccessibleBuffers((root / "inaccessible.txt").string().c_str());
    const auto file = root / "scalar.txt";
    { std::ofstream stream(file, std::ios::binary); stream << "posix"; }
    const auto fileName = file.string();
    const int descriptor = open_nid_postfix(fileName.c_str(), SCE_KERNEL_O_RDWR, 0);
    Require(descriptor >= 0);
    int* guestErrno = __error_nid_postfix();
    char buffer[3]{};
    *guestErrno = EACCES;
    Require(lseek_nid_postfix(descriptor, 0, SEEK_SET) == 0);
    Require(*guestErrno == EACCES);
    *guestErrno = EACCES;
    Require(read_nid_postfix(descriptor, buffer, 1) == 1 && buffer[0] == 'p');
    Require(*guestErrno == EACCES);
    *guestErrno = EACCES;
    Require(_read_nid_postfix(descriptor, buffer + 1, 1) == 1 && buffer[1] == 'o');
    Require(*guestErrno == EACCES);
    constexpr std::int64_t sparseOffset = (std::int64_t{1} << 32) + 17;
    *guestErrno = EACCES;
    Require(lseek_nid_postfix(descriptor, sparseOffset, SEEK_SET) == sparseOffset);
    Require(*guestErrno == EACCES);
    *guestErrno = EACCES;
    Require(lseek_nid_postfix(descriptor, 0, SEEK_SET) == 0);
    Require(*guestErrno == EACCES);
    const char payload[] = {'P', 'S'};
    *guestErrno = EACCES;
    Require(write_nid_postfix(descriptor, payload, 1) == 1);
    Require(*guestErrno == EACCES);
    *guestErrno = EACCES;
    Require(_write_nid_postfix(descriptor, payload + 1, 1) == 1);
    Require(*guestErrno == EACCES);
    *guestErrno = EACCES;
    Require(lseek_nid_postfix(descriptor, 0, SEEK_SET) == 0);
    Require(*guestErrno == EACCES);
    Require(_read_nid_postfix(descriptor, buffer, 2) == 2 && buffer[0] == 'P' && buffer[1] == 'S');
    RequirePosixFailure([&] { return read_nid_postfix(-1, buffer, 1); }, EBADF);
    RequirePosixFailure([&] { return _read_nid_postfix(-1, buffer, 1); }, EBADF);
    RequirePosixFailure([&] { return write_nid_postfix(-1, payload, 1); }, EBADF);
    RequirePosixFailure([&] { return _write_nid_postfix(-1, payload, 1); }, EBADF);
    RequirePosixFailure([&] { return lseek_nid_postfix(-1, 0, SEEK_SET); }, EBADF);
    RequirePosixFailure([&] { return lseek_nid_postfix(descriptor, 0, -1); }, EINVAL);
    RequirePosixFailure([&] { return lseek_nid_postfix(descriptor, 0, 5); }, EINVAL);
    RequirePosixFailure([&] { return read_nid_postfix(descriptor, nullptr, 1); }, EFAULT);
    RequirePosixFailure([&] { return _read_nid_postfix(descriptor, nullptr, 1); }, EFAULT);
    RequirePosixFailure([&] { return write_nid_postfix(descriptor, nullptr, 1); }, EFAULT);
    RequirePosixFailure([&] { return _write_nid_postfix(descriptor, nullptr, 1); }, EFAULT);
    Require(read_nid_postfix(descriptor, nullptr, 0) == 0);
    Require(_read_nid_postfix(descriptor, nullptr, 0) == 0);
    Require(write_nid_postfix(descriptor, nullptr, 0) == 0);
    Require(_write_nid_postfix(descriptor, nullptr, 0) == 0);
    RequirePosixFailure([&] { return read_nid_postfix(-1, nullptr, 0); }, EBADF);
    RequirePosixFailure([&] { return _read_nid_postfix(-1, nullptr, 0); }, EBADF);
    RequirePosixFailure([&] { return write_nid_postfix(-1, nullptr, 0); }, EBADF);
    RequirePosixFailure([&] { return _write_nid_postfix(-1, nullptr, 0); }, EBADF);
    constexpr auto oversized = static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max()) + 1;
    RequirePosixFailure([&] { return read_nid_postfix(descriptor, buffer, oversized); }, EINVAL);
    RequirePosixFailure([&] { return _read_nid_postfix(descriptor, buffer, oversized); }, EINVAL);
    RequirePosixFailure([&] { return write_nid_postfix(descriptor, payload, -1); }, EINVAL);
    RequirePosixFailure([&] { return write_nid_postfix(descriptor, payload, std::numeric_limits<std::int64_t>::min()); }, EINVAL);
    RequirePosixFailure([&] { return _write_nid_postfix(descriptor, payload, oversized); }, EINVAL);
    RequirePosixFailure([&] { return pread_nid_postfix(descriptor, buffer, oversized, 0); }, EINVAL);
    RequirePosixFailure([&] { return pwrite_nid_disambig1_nid_postfix(descriptor, payload, oversized, 0); }, EINVAL);
    RequirePosixFailure([&] { return read_nid_postfix(-1, buffer, oversized); }, EINVAL);
    RequirePosixFailure([&] { return write_nid_postfix(-1, payload, -1); }, EINVAL);
    {
        constexpr auto kernelEinval = static_cast<std::int32_t>(0x80020016u);
        int ends[2]{};
        const int null = sceKernelOpen("/dev/null", SCE_KERNEL_O_RDWR, 0);
        Require(pipe_nid_postfix(ends) == 0 && null >= 0);
        for (const auto count : {oversized, std::numeric_limits<std::size_t>::max()}) {
            for (const int source : {descriptor, ends[0], null, 0, -1}) {
                *guestErrno = EACCES;
                Require(sceKernelRead(source, buffer, count) == kernelEinval && *guestErrno == EINVAL);
                *guestErrno = EACCES;
                Require(sceKernelPread(source, buffer, count, 0) == kernelEinval && *guestErrno == EINVAL);
            }
            for (const int target : {descriptor, ends[1], null, 1, -1}) {
                *guestErrno = EACCES;
                Require(sceKernelWrite(target, payload, count) == kernelEinval && *guestErrno == EINVAL);
                *guestErrno = EACCES;
                Require(sceKernelPwrite(target, payload, count, 0) == kernelEinval && *guestErrno == EINVAL);
            }
        }
        Require(close_nid_postfix(ends[0]) == 0 && close_nid_postfix(ends[1]) == 0 && close_nid_postfix(null) == 0);
    }
    RequirePosixFailure([&] { return pread_nid_postfix(-1, buffer, 1, 0); }, EBADF);
    RequirePosixFailure([&] { return pwrite_nid_disambig1_nid_postfix(-1, payload, 1, 0); }, EBADF);
    RequirePosixFailure([&] { return pread_nid_postfix(descriptor, buffer, 1, -1); }, EINVAL);
    RequirePosixFailure([&] { return pwrite_nid_disambig1_nid_postfix(descriptor, payload, 1, -1); }, EINVAL);
    RequirePosixFailure([&] { return pread_nid_postfix(descriptor, nullptr, 1, 0); }, EFAULT);
    RequirePosixFailure([&] { return pwrite_nid_disambig1_nid_postfix(descriptor, nullptr, 1, 0); }, EFAULT);
    Require(pread_nid_postfix(descriptor, nullptr, 0, 0) == 0);
    Require(pwrite_nid_disambig1_nid_postfix(descriptor, nullptr, 0, 0) == 0);
    RequirePosixFailure([&] { return pread_nid_postfix(-1, nullptr, 0, 0); }, EBADF);
    RequirePosixFailure([&] { return pwrite_nid_disambig1_nid_postfix(-1, nullptr, 0, 0); }, EBADF);
#ifdef _WIN32
    int ends[2]{};
    Require(::_pipe(ends, 64, _O_BINARY) == 0);
    errno = EACCES;
    bool limitDiagnosticPreserved = false;
    try {
        write_nid_postfix(ends[1], payload, static_cast<std::int64_t>(std::numeric_limits<unsigned int>::max()) + 1);

    } catch (const std::runtime_error& error) {
        limitDiagnosticPreserved = std::string(error.what()).find("nbytes exceeds platform limit") != std::string::npos;
    }
    Require(limitDiagnosticPreserved && errno == EACCES);
    Require(::_close(ends[0]) == 0 && ::_close(ends[1]) == 0);
#endif
    char direct[1]{};
    Require(sceKernelRead(-1, direct, 1) == static_cast<std::int32_t>(0x80020009u));
    Require(sceKernelWrite(-1, direct, 1) == static_cast<std::int32_t>(0x80020009u));
    Require(sceKernelLseek(-1, 0, 0) == static_cast<std::int32_t>(0x80020009u));
    Require(sceKernelLseek(-1, 0, 5) == static_cast<std::int32_t>(0x80020009u));
    Require(sceKernelLseek(-1, 0, 3) == static_cast<std::int32_t>(0x80020009u));
    Require(sceKernelLseek(descriptor, 0, 5) == static_cast<std::int32_t>(0x80020016u));
    Require(sceKernelLseek(descriptor, 0, -1) == static_cast<std::int32_t>(0x80020016u));
    RequirePosixFailure([&] { return lseek_nid_postfix(-1, 0, 5); }, EBADF);
    const int shared = shm_open_nid_postfix(reinterpret_cast<const char*>(1), 2, 0600);
    Require(shared >= 0);
    Require(sceKernelLseek(shared, 0, 5) == static_cast<std::int32_t>(0x80020016u));
    RequirePosixFailure([&] { return lseek_nid_postfix(shared, 0, -1); }, EINVAL);
    Require(close_nid_postfix(shared) == 0);
    for (const char* path : {"/dev/urandom", "/dev/random", "/dev/null"}) {
        const int device = sceKernelOpen(path, SCE_KERNEL_O_RDONLY, 0);
        Require(device >= 0);
        for (const int whence : {3, 4}) {
            for (const std::int64_t offset : {std::int64_t{0}, std::int64_t{7}, std::int64_t{-1}}) {
                Require(sceKernelLseek(device, offset, whence) == static_cast<std::int32_t>(0x80020019u));
                RequirePosixFailure([&] { return lseek_nid_postfix(device, offset, whence); }, 25);
            }
        }
        Require(sceKernelLseek(device, 0, 5) == static_cast<std::int32_t>(0x80020016u));
        RequirePosixFailure([&] { return lseek_nid_postfix(device, 0, 5); }, EINVAL);
        Require(sceKernelClose(device) == 0);
    }
    {
        const int null = sceKernelOpen("/dev/null", SCE_KERNEL_O_RDWR, 0);
        Require(null >= 0);
        Require(sceKernelLseek(null, 0, 3) == static_cast<std::int32_t>(0x80020019u));
        RequirePosixFailure([&] { return lseek_nid_postfix(null, 0, 4); }, 25);
        Require(sceKernelClose(null) == 0);
    }
    Require(sceKernelRead(descriptor, nullptr, 1) == static_cast<std::int32_t>(0x8002000eu));
    Require(sceKernelWrite(descriptor, nullptr, 1) == static_cast<std::int32_t>(0x8002000eu));
    Require(sceKernelRead(descriptor, nullptr, 0) == 0);
    Require(sceKernelWrite(descriptor, nullptr, 0) == 0);
    Require(sceKernelRead(-1, nullptr, 0) == static_cast<std::int32_t>(0x80020009u));
    Require(sceKernelWrite(-1, nullptr, 0) == static_cast<std::int32_t>(0x80020009u));
    Require(sceKernelPread(-1, direct, 1, 0) == static_cast<std::int32_t>(0x80020009u));
    Require(sceKernelPwrite(-1, direct, 1, 0) == static_cast<std::int32_t>(0x80020009u));
    Require(sceKernelPread(descriptor, nullptr, 1, 0) == static_cast<std::int32_t>(0x8002000eu));
    Require(sceKernelPwrite(descriptor, nullptr, 1, 0) == static_cast<std::int32_t>(0x8002000eu));
    Require(sceKernelPread(descriptor, direct, 1, -1) == static_cast<std::int32_t>(0x80020016u));
    Require(sceKernelPwrite(descriptor, direct, 1, -1) == static_cast<std::int32_t>(0x80020016u));
    Require(sceKernelPread(descriptor, nullptr, 0, 0) == 0);
    Require(sceKernelPwrite(descriptor, nullptr, 0, 0) == 0);
    FileStat nullStat{};
    Require(sceKernelStat(nullptr, &nullStat) == static_cast<std::int32_t>(0x8002000eu));
    Require(sceKernelStat(nullptr, nullptr) == static_cast<std::int32_t>(0x8002000eu));
    Require(sceKernelUnlink(nullptr) == static_cast<std::int32_t>(0x8002000eu));
    Require(sceKernelTruncate_nid_postfix(nullptr, 0) == static_cast<std::int32_t>(0x8002000eu));
    Require(sceKernelUtimes_nid_postfix(nullptr, nullptr) == static_cast<std::int32_t>(0x8002000eu));
    Require(sceKernelMkdir(nullptr, 0777) == static_cast<std::int32_t>(0x8002000eu));
    Require(sceKernelRmdir(nullptr) == static_cast<std::int32_t>(0x8002000eu));
    Require(sceKernelRename(nullptr, "dest") == static_cast<std::int32_t>(0x8002000eu));
    Require(sceKernelRename("src", nullptr) == static_cast<std::int32_t>(0x80020002u));
    Require(sceKernelRename(nullptr, nullptr) == static_cast<std::int32_t>(0x8002000eu));
    Require(close_nid_postfix(descriptor) == 0);
    const int readOnly = open_nid_postfix(fileName.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(readOnly >= 0);
    RequirePosixFailure([&] { return write_nid_postfix(readOnly, payload, 1); }, EBADF);
    RequirePosixFailure([&] { return _write_nid_postfix(readOnly, payload, 1); }, EBADF);
    Require(close_nid_postfix(readOnly) == 0);
    const int writeOnly = open_nid_postfix(fileName.c_str(), SCE_KERNEL_O_WRONLY, 0);
    Require(writeOnly >= 0);
    RequirePosixFailure([&] { return read_nid_postfix(writeOnly, buffer, 1); }, EBADF);
    RequirePosixFailure([&] { return _read_nid_postfix(writeOnly, buffer, 1); }, EBADF);
    Require(close_nid_postfix(writeOnly) == 0);
    int descriptors[2] = {-1, -1};
    Require(pipe_nid_postfix(descriptors) == 0);
    const char pipePayload[] = {'p', 'i', 'p', 'e'};
    Require(write_nid_postfix(descriptors[1], pipePayload, sizeof(pipePayload)) == sizeof(pipePayload));
    Require(close_nid_postfix(descriptors[1]) == 0);
    char pipeBuffer[sizeof(pipePayload)]{};
    Require(_read_nid_postfix(descriptors[0], pipeBuffer, sizeof(pipeBuffer)) == sizeof(pipeBuffer));
    Require(std::memcmp(pipeBuffer, pipePayload, sizeof(pipePayload)) == 0);
    Require(close_nid_postfix(descriptors[0]) == 0);
    int capacityDescriptors[2] = {-1, -1};
    Require(pipe_nid_postfix(capacityDescriptors) == 0);
    std::string largePayload(8192, 'x');
    Require(write_nid_postfix(capacityDescriptors[1], largePayload.data(), largePayload.size()) == static_cast<std::int64_t>(largePayload.size()));
    Require(close_nid_postfix(capacityDescriptors[1]) == 0);
    std::string largeBuffer(8192, '\0');
    Require(_read_nid_postfix(capacityDescriptors[0], largeBuffer.data(), largeBuffer.size()) == static_cast<std::int64_t>(largeBuffer.size()));
    Require(largeBuffer == largePayload);
    Require(close_nid_postfix(capacityDescriptors[0]) == 0);
#ifdef _WIN32
    constexpr int GuestEpipe = 32;
    int brokenPipe[2] = {-1, -1};
    Require(pipe_nid_postfix(brokenPipe) == 0);
    Require(close_nid_postfix(brokenPipe[0]) == 0);
    RequirePosixFailure([&] { return write_nid_postfix(brokenPipe[1], pipePayload, 1); }, GuestEpipe);
    RequirePosixFailure([&] { return _write_nid_postfix(brokenPipe[1], pipePayload, 1); }, GuestEpipe);
    Require(sceKernelWrite(brokenPipe[1], pipePayload, 1) == static_cast<std::int32_t>(0x80020000u | GuestEpipe));
    char brokenByte = 'b';
    const KernelIovec brokenVector{&brokenByte, 1};
    RequirePosixFailure([&] { return writev_nid_postfix(brokenPipe[1], &brokenVector, 1); }, GuestEpipe);
    Require(sceKernelWritev(brokenPipe[1], &brokenVector, 1) == static_cast<std::int32_t>(0x80020000u | GuestEpipe));
    Require(close_nid_postfix(brokenPipe[1]) == 0);
#endif
#ifndef _WIN32
    int nonBlockingPipe[2] = {-1, -1};
    Require(pipe_nid_postfix(nonBlockingPipe) == 0);
    const int pipeFlags = fcntl(nonBlockingPipe[0], F_GETFL);
    Require(pipeFlags >= 0 && fcntl(nonBlockingPipe[0], F_SETFL, pipeFlags | O_NONBLOCK) == 0);
    RequirePosixFailure([&] { return read_nid_postfix(nonBlockingPipe[0], buffer, 1); }, GuestEagain);
    RequirePosixFailure([&] { return _read_nid_postfix(nonBlockingPipe[0], buffer, 1); }, GuestEagain);
    Require(sceKernelRead(nonBlockingPipe[0], direct, 1) == static_cast<std::int32_t>(0x80020000u | GuestEagain));
    Require(close_nid_postfix(nonBlockingPipe[0]) == 0);
    Require(close_nid_postfix(nonBlockingPipe[1]) == 0);
#endif
#ifndef _WIN32
    const std::string rootName = root.string();
    const int directory = open_nid_postfix(rootName.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(directory >= 0);
    RequirePosixFailure([&] { return read_nid_postfix(directory, buffer, 1); }, GuestEisdir);
    RequirePosixFailure([&] { return _read_nid_postfix(directory, buffer, 1); }, GuestEisdir);
    Require(close_nid_postfix(directory) == 0);
#endif
    Require(std::filesystem::remove_all(root) == 2);
    return 0;
}
