#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

extern "C" std::int64_t APS5_VABI sceKernelRead(int d, void* buf, std::size_t nbytes);

namespace {

constexpr int PosixEbadf = 9;
constexpr int PosixEfault = 14;
constexpr int PosixEisdir = 21;
constexpr int PosixEinval = 22;
constexpr int PosixEspipe = 29;
constexpr int PosixEnotty = 25;
#ifdef _WIN32
constexpr int PosixEfbig = 27;
constexpr int PosixEnospc = 28;
#endif
constexpr int GuestSeekData = 3;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "%s (errno %d)\n", message, *__error_nid_postfix());
    std::abort();
}

void CheckRandomDeviceNegativeOffset() {
    for (const char* device : {"/dev/urandom", "/dev/random"}) {
        const int random = open_nid_postfix(device, 0, 0);
        Require(random >= 0, "opening a random device failed");
        unsigned char buffer[16]{};
        Require(pread_nid_postfix(random, buffer, sizeof(buffer), -1) == sizeof(buffer), "pread of a random device at offset -1 must read, as FreeBSD passes a character device's offset to its driver");
        Require(sceKernelPread(random, buffer, sizeof(buffer), std::numeric_limits<std::int64_t>::min()) == sizeof(buffer), "sceKernelPread of a random device at the lowest offset must read");
        KernelIovec vector{buffer, sizeof(buffer)};
        Require(sceKernelPreadv(random, &vector, 1, -1) == sizeof(buffer), "sceKernelPreadv of a random device at offset -1 must read");
        Require(preadv_nid_postfix(random, &vector, 1, -5) == sizeof(buffer), "preadv of a random device at offset -5 must read");
        Require(pread_nid_postfix(random, nullptr, 1, -1) == -1 && *__error_nid_postfix() == PosixEfault, "pread of a random device into a null buffer must fail with EFAULT");
        Require(pwrite_nid_disambig1_nid_postfix(random, "A", 1, -1) == -1 && *__error_nid_postfix() == PosixEbadf, "pwrite on a read-only random device must fail with EBADF");
        Require(close_nid_postfix(random) == 0, "closing a random device failed");
    }
}

void CheckRandomDeviceUnwritableBuffer() {
    constexpr std::size_t Page = 0x4000;
    constexpr int Efault = static_cast<int>(0x8002000eu);
    auto* const pages = static_cast<unsigned char*>(mmap_nid_postfix(nullptr, 2 * Page, 3, 0x1002, -1, 0));
    Require(pages != reinterpret_cast<unsigned char*>(-1), "mapping two pages failed");
    Require(mprotect_nid_postfix(pages + Page, Page, 0) == 0, "protecting the second page failed");
    for (const char* device : {"/dev/urandom", "/dev/random"}) {
        const int random = open_nid_postfix(device, 0, 0);
        Require(random >= 0, "opening a random device failed");
        for (unsigned char* const buffer : {pages + Page, pages + Page - 16}) {
            KernelIovec vector{buffer, 32};
            Require(read_nid_postfix(random, buffer, 32) == -1 && *__error_nid_postfix() == PosixEfault, "read of a random device into an unwritable buffer must fail with EFAULT");
            Require(sceKernelRead(random, buffer, 32) == Efault, "sceKernelRead of a random device into an unwritable buffer must fail with EFAULT");
            Require(pread_nid_postfix(random, buffer, 32, 0) == -1 && *__error_nid_postfix() == PosixEfault, "pread of a random device into an unwritable buffer must fail with EFAULT");
            Require(sceKernelPread(random, buffer, 32, 0) == Efault, "sceKernelPread of a random device into an unwritable buffer must fail with EFAULT");
            Require(readv_nid_postfix(random, &vector, 1) == -1 && *__error_nid_postfix() == PosixEfault, "readv of a random device into an unwritable buffer must fail with EFAULT");
            Require(sceKernelPreadv(random, &vector, 1, 0) == Efault, "sceKernelPreadv of a random device into an unwritable buffer must fail with EFAULT");
        }
        std::memset(pages, 0, Page);
        Require(read_nid_postfix(random, pages, Page) == static_cast<std::int64_t>(Page), "read of a random device up to the end of a mapping must succeed");
        Require(std::any_of(pages + Page - 64, pages + Page, [](unsigned char value) { return value != 0; }), "read of a random device must fill the end of the buffer");
        Require(close_nid_postfix(random) == 0, "closing a random device failed");
    }
    Require(munmap_nid_postfix(pages, 2 * Page) == 0, "unmapping the pages failed");
}

void AuditNegativeOffsetRejection(int descriptor) {
    char buffer[16]{};

    Require(pread_nid_postfix(descriptor, buffer, 1, -1) == -1 && *__error_nid_postfix() == PosixEinval,
        "pread negative offset -1 must fail with EINVAL (22)");
    Require(pread_nid_postfix(descriptor, buffer, 1, -100) == -1 && *__error_nid_postfix() == PosixEinval,
        "pread negative offset -100 must fail with EINVAL (22)");
    Require(pread_nid_postfix(descriptor, buffer, 1, std::numeric_limits<std::int64_t>::min()) == -1 && *__error_nid_postfix() == PosixEinval,
        "pread minimum int64 offset must fail with EINVAL (22)");
    Require(pread_nid_postfix(descriptor, nullptr, 0, -1) == -1 && *__error_nid_postfix() == PosixEinval,
        "pread zero-length with negative offset must fail with EINVAL (22)");
    Require(pread_nid_postfix(descriptor, nullptr, 1, -1) == -1 && *__error_nid_postfix() == PosixEinval,
        "pread null pointer with negative offset must fail with EINVAL (22)");

    Require(pwrite_nid_disambig1_nid_postfix(descriptor, "A", 1, -1) == -1 && *__error_nid_postfix() == PosixEinval,
        "pwrite negative offset -1 must fail with EINVAL (22)");
    Require(pwrite_nid_disambig1_nid_postfix(descriptor, "A", 1, -100) == -1 && *__error_nid_postfix() == PosixEinval,
        "pwrite negative offset -100 must fail with EINVAL (22)");
    Require(pwrite_nid_disambig1_nid_postfix(descriptor, "A", 1, std::numeric_limits<std::int64_t>::min()) == -1 && *__error_nid_postfix() == PosixEinval,
        "pwrite minimum int64 offset must fail with EINVAL (22)");
    Require(pwrite_nid_disambig1_nid_postfix(descriptor, nullptr, 0, -1) == -1 && *__error_nid_postfix() == PosixEinval,
        "pwrite zero-length with negative offset must fail with EINVAL (22)");
    Require(pwrite_nid_disambig1_nid_postfix(descriptor, nullptr, 1, -1) == -1 && *__error_nid_postfix() == PosixEinval,
        "pwrite null pointer with negative offset must fail with EINVAL (22)");

    Require(sceKernelPread(descriptor, buffer, 1, -1) == SCE_KERNEL_ERROR_EINVAL,
        "sceKernelPread negative offset -1 must return SCE_KERNEL_ERROR_EINVAL");
    Require(sceKernelPread(descriptor, buffer, 1, -100) == SCE_KERNEL_ERROR_EINVAL,
        "sceKernelPread negative offset -100 must return SCE_KERNEL_ERROR_EINVAL");
    Require(sceKernelPread(descriptor, buffer, 1, std::numeric_limits<std::int64_t>::min()) == SCE_KERNEL_ERROR_EINVAL,
        "sceKernelPread minimum int64 offset must return SCE_KERNEL_ERROR_EINVAL");
    Require(sceKernelPread(descriptor, nullptr, 0, -1) == SCE_KERNEL_ERROR_EINVAL,
        "sceKernelPread zero-length with negative offset must return SCE_KERNEL_ERROR_EINVAL");

    Require(sceKernelPwrite(descriptor, "A", 1, -1) == SCE_KERNEL_ERROR_EINVAL,
        "sceKernelPwrite negative offset -1 must return SCE_KERNEL_ERROR_EINVAL");
    Require(sceKernelPwrite(descriptor, "A", 1, -100) == SCE_KERNEL_ERROR_EINVAL,
        "sceKernelPwrite negative offset -100 must return SCE_KERNEL_ERROR_EINVAL");
    Require(sceKernelPwrite(descriptor, "A", 1, std::numeric_limits<std::int64_t>::min()) == SCE_KERNEL_ERROR_EINVAL,
        "sceKernelPwrite minimum int64 offset must return SCE_KERNEL_ERROR_EINVAL");
    Require(sceKernelPwrite(descriptor, nullptr, 0, -1) == SCE_KERNEL_ERROR_EINVAL,
        "sceKernelPwrite zero-length with negative offset must return SCE_KERNEL_ERROR_EINVAL");
}

void AuditDescriptorValidation(const std::string& readOnlyPath, const std::string& writeOnlyPath) {
    char buffer[16]{};

    Require(pread_nid_postfix(-1, buffer, 1, 0) == -1 && *__error_nid_postfix() == PosixEbadf,
        "pread on fd -1 must fail with EBADF (9)");
    Require(pread_nid_postfix(-1, nullptr, 0, 0) == -1 && *__error_nid_postfix() == PosixEbadf,
        "pread zero-length on fd -1 must fail with EBADF (9)");
    Require(pread_nid_postfix(-1, nullptr, 1, -1) == -1 && *__error_nid_postfix() == PosixEbadf,
        "pread on fd -1 with negative offset must prioritize EBADF (9)");
    Require(pread_nid_postfix(1 << 20, buffer, 1, 0) == -1 && *__error_nid_postfix() == PosixEbadf,
        "pread on unopened fd must fail with EBADF (9)");

    Require(pwrite_nid_disambig1_nid_postfix(-1, "A", 1, 0) == -1 && *__error_nid_postfix() == PosixEbadf,
        "pwrite on fd -1 must fail with EBADF (9)");
    Require(pwrite_nid_disambig1_nid_postfix(-1, nullptr, 0, 0) == -1 && *__error_nid_postfix() == PosixEbadf,
        "pwrite zero-length on fd -1 must fail with EBADF (9)");
    Require(pwrite_nid_disambig1_nid_postfix(-1, nullptr, 1, -1) == -1 && *__error_nid_postfix() == PosixEbadf,
        "pwrite on fd -1 with negative offset must prioritize EBADF (9)");
    Require(pwrite_nid_disambig1_nid_postfix(1 << 20, "A", 1, 0) == -1 && *__error_nid_postfix() == PosixEbadf,
        "pwrite on unopened fd must fail with EBADF (9)");

    Require(sceKernelPread(-1, buffer, 1, 0) == SCE_KERNEL_ERROR_EBADF,
        "sceKernelPread on fd -1 must return SCE_KERNEL_ERROR_EBADF");
    Require(sceKernelPread(-1, nullptr, 0, 0) == SCE_KERNEL_ERROR_EBADF,
        "sceKernelPread zero-length on fd -1 must return SCE_KERNEL_ERROR_EBADF");
    Require(sceKernelPread(-1, nullptr, 1, -1) == SCE_KERNEL_ERROR_EBADF,
        "sceKernelPread on fd -1 with negative offset must prioritize SCE_KERNEL_ERROR_EBADF");
    Require(sceKernelPread(1 << 20, buffer, 1, 0) == SCE_KERNEL_ERROR_EBADF,
        "sceKernelPread on unopened fd must return SCE_KERNEL_ERROR_EBADF");

    Require(sceKernelPwrite(-1, "A", 1, 0) == SCE_KERNEL_ERROR_EBADF,
        "sceKernelPwrite on fd -1 must return SCE_KERNEL_ERROR_EBADF");
    Require(sceKernelPwrite(-1, nullptr, 0, 0) == SCE_KERNEL_ERROR_EBADF,
        "sceKernelPwrite zero-length on fd -1 must return SCE_KERNEL_ERROR_EBADF");
    Require(sceKernelPwrite(-1, nullptr, 1, -1) == SCE_KERNEL_ERROR_EBADF,
        "sceKernelPwrite on fd -1 with negative offset must prioritize SCE_KERNEL_ERROR_EBADF");
    Require(sceKernelPwrite(1 << 20, "A", 1, 0) == SCE_KERNEL_ERROR_EBADF,
        "sceKernelPwrite on unopened fd must return SCE_KERNEL_ERROR_EBADF");

    const int readOnlyFd = open_nid_postfix(readOnlyPath.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(readOnlyFd >= 0, "open readOnly failed");
    Require(pwrite_nid_disambig1_nid_postfix(readOnlyFd, "A", 1, 0) == -1 && *__error_nid_postfix() == PosixEbadf,
        "pwrite on read-only fd must fail with EBADF (9)");
    Require(pwrite_nid_disambig1_nid_postfix(readOnlyFd, nullptr, 1, -1) == -1 && *__error_nid_postfix() == PosixEbadf,
        "pwrite on read-only fd with negative offset must prioritize EBADF (9)");
    Require(sceKernelPwrite(readOnlyFd, "A", 1, 0) == SCE_KERNEL_ERROR_EBADF,
        "sceKernelPwrite on read-only fd must return SCE_KERNEL_ERROR_EBADF");
    Require(close_nid_postfix(readOnlyFd) == 0, "close readOnly failed");

    Require(pread_nid_postfix(readOnlyFd, buffer, 1, 0) == -1 && *__error_nid_postfix() == PosixEbadf,
        "pread on closed fd must fail with EBADF (9)");
    Require(pwrite_nid_disambig1_nid_postfix(readOnlyFd, "A", 1, 0) == -1 && *__error_nid_postfix() == PosixEbadf,
        "pwrite on closed fd must fail with EBADF (9)");
    Require(sceKernelPread(readOnlyFd, buffer, 1, 0) == SCE_KERNEL_ERROR_EBADF,
        "sceKernelPread on closed fd must return SCE_KERNEL_ERROR_EBADF");
    Require(sceKernelPwrite(readOnlyFd, "A", 1, 0) == SCE_KERNEL_ERROR_EBADF,
        "sceKernelPwrite on closed fd must return SCE_KERNEL_ERROR_EBADF");

    const int writeOnlyFd = open_nid_postfix(writeOnlyPath.c_str(), SCE_KERNEL_O_WRONLY, 0);
    Require(writeOnlyFd >= 0, "open writeOnly failed");
    Require(pread_nid_postfix(writeOnlyFd, buffer, 1, 0) == -1 && *__error_nid_postfix() == PosixEbadf,
        "pread on write-only fd must fail with EBADF (9)");
    Require(pread_nid_postfix(writeOnlyFd, nullptr, 1, -1) == -1 && *__error_nid_postfix() == PosixEbadf,
        "pread on write-only fd with negative offset must prioritize EBADF (9)");
    Require(sceKernelPread(writeOnlyFd, buffer, 1, 0) == SCE_KERNEL_ERROR_EBADF,
        "sceKernelPread on write-only fd must return SCE_KERNEL_ERROR_EBADF");
    Require(close_nid_postfix(writeOnlyFd) == 0, "close writeOnly failed");

    const int sock = socket_nid_postfix(2, 1, 0);
    Require(sock >= 0, "socket failed");
    Require(pread_nid_postfix(sock, buffer, 1, 0) == -1 && *__error_nid_postfix() == PosixEspipe,
        "pread on socket must fail with ESPIPE (29)");
    Require(pwrite_nid_disambig1_nid_postfix(sock, "A", 1, 0) == -1 && *__error_nid_postfix() == PosixEspipe,
        "pwrite on socket must fail with ESPIPE (29)");
    Require(sceKernelPread(sock, buffer, 1, 0) == SCE_KERNEL_ERROR_ESPIPE,
        "sceKernelPread on socket must return SCE_KERNEL_ERROR_ESPIPE");
    Require(sceKernelPwrite(sock, "A", 1, 0) == SCE_KERNEL_ERROR_ESPIPE,
        "sceKernelPwrite on socket must return SCE_KERNEL_ERROR_ESPIPE");
    Require(close_nid_postfix(sock) == 0, "close socket failed");
    Require(pread_nid_postfix(sock, buffer, 1, 0) == -1 && *__error_nid_postfix() == PosixEbadf,
        "pread on closed socket must fail with EBADF (9)");
    Require(pwrite_nid_disambig1_nid_postfix(sock, "A", 1, 0) == -1 && *__error_nid_postfix() == PosixEbadf,
        "pwrite on closed socket must fail with EBADF (9)");

    const int nullFd = open_nid_postfix("/dev/null", SCE_KERNEL_O_RDWR, 0);
    Require(nullFd >= 0, "open /dev/null failed");
    char nullBuffer[16]{};
    Require(sceKernelPread(nullFd, nullBuffer, sizeof(nullBuffer), 0) == 0,
        "sceKernelPread on /dev/null must return 0");
    Require(sceKernelPwrite(nullFd, nullBuffer, sizeof(nullBuffer), 0) == static_cast<std::int64_t>(sizeof(nullBuffer)),
        "sceKernelPwrite on /dev/null must return the length");
    const int dupFd = dup_nid_postfix(nullFd);
    Require(dupFd >= 0, "dup of /dev/null failed");
    Require(sceKernelPread(dupFd, nullBuffer, sizeof(nullBuffer), 0) == 0,
        "sceKernelPread on a duplicate of /dev/null must return 0");
    Require(sceKernelPwrite(dupFd, nullBuffer, sizeof(nullBuffer), 0) == static_cast<std::int64_t>(sizeof(nullBuffer)),
        "sceKernelPwrite on a duplicate of /dev/null must return the length");
    Require(lseek_nid_postfix(dupFd, 0, GuestSeekData) == -1 && *__error_nid_postfix() == PosixEnotty,
        "SEEK_DATA on a duplicate of /dev/null must fail with ENOTTY, as on the original descriptor");
    const int targetFd = open_nid_postfix("/dev/null", SCE_KERNEL_O_RDWR, 0);
    Require(targetFd >= 0, "open /dev/null for dup2 failed");
    Require(dup2_nid_postfix(nullFd, targetFd) == targetFd, "dup2 of /dev/null failed");
    Require(sceKernelPwrite(targetFd, nullBuffer, sizeof(nullBuffer), 0) == static_cast<std::int64_t>(sizeof(nullBuffer)),
        "sceKernelPwrite on a dup2 target of /dev/null must return the length");
    Require(lseek_nid_postfix(targetFd, 0, GuestSeekData) == -1 && *__error_nid_postfix() == PosixEnotty,
        "SEEK_DATA on a dup2 target of /dev/null must fail with ENOTTY");
    Require(close_nid_postfix(targetFd) == 0, "close dup2 target of /dev/null failed");
    Require(close_nid_postfix(nullFd) == 0, "close /dev/null failed");
    Require(sceKernelPwrite(dupFd, nullBuffer, sizeof(nullBuffer), 0) == static_cast<std::int64_t>(sizeof(nullBuffer)),
        "sceKernelPwrite on a duplicate of /dev/null must return the length after the original closes");
    Require(close_nid_postfix(dupFd) == 0, "close duplicate of /dev/null failed");
}

void AuditNullBufferValidation(int descriptor) {
    Require(pread_nid_postfix(descriptor, nullptr, 1, 0) == -1 && *__error_nid_postfix() == PosixEfault,
        "pread with null buffer and nbytes > 0 must fail with EFAULT (14)");
    Require(pread_nid_postfix(descriptor, nullptr, 64, 0) == -1 && *__error_nid_postfix() == PosixEfault,
        "pread with null buffer and nbytes=64 must fail with EFAULT (14)");
    Require(pwrite_nid_disambig1_nid_postfix(descriptor, nullptr, 1, 0) == -1 && *__error_nid_postfix() == PosixEfault,
        "pwrite with null buffer and nbytes > 0 must fail with EFAULT (14)");
    Require(pwrite_nid_disambig1_nid_postfix(descriptor, nullptr, 64, 0) == -1 && *__error_nid_postfix() == PosixEfault,
        "pwrite with null buffer and nbytes=64 must fail with EFAULT (14)");

    Require(sceKernelPread(descriptor, nullptr, 1, 0) == SCE_KERNEL_ERROR_EFAULT,
        "sceKernelPread with null buffer must return SCE_KERNEL_ERROR_EFAULT");
    Require(sceKernelPwrite(descriptor, nullptr, 1, 0) == SCE_KERNEL_ERROR_EFAULT,
        "sceKernelPwrite with null buffer must return SCE_KERNEL_ERROR_EFAULT");

    Require(pread_nid_postfix(descriptor, nullptr, 0, 0) == 0,
        "pread with null buffer and nbytes=0 must succeed returning 0");
    Require(pread_nid_postfix(descriptor, nullptr, 0, 10) == 0,
        "pread with null buffer and nbytes=0 at offset 10 must succeed returning 0");
    Require(pwrite_nid_disambig1_nid_postfix(descriptor, nullptr, 0, 0) == 0,
        "pwrite with null buffer and nbytes=0 must succeed returning 0");
    Require(pwrite_nid_disambig1_nid_postfix(descriptor, nullptr, 0, 10) == 0,
        "pwrite with null buffer and nbytes=0 at offset 10 must succeed returning 0");

    Require(sceKernelPread(descriptor, nullptr, 0, 0) == 0,
        "sceKernelPread with null buffer and nbytes=0 must succeed returning 0");
    Require(sceKernelPread(descriptor, nullptr, 0, 10) == 0,
        "sceKernelPread with null buffer and nbytes=0 at offset 10 must succeed returning 0");
    Require(sceKernelPwrite(descriptor, nullptr, 0, 0) == 0,
        "sceKernelPwrite with null buffer and nbytes=0 must succeed returning 0");
    Require(sceKernelPwrite(descriptor, nullptr, 0, 10) == 0,
        "sceKernelPwrite with null buffer and nbytes=0 at offset 10 must succeed returning 0");
}

void AuditOffsetIndependenceFromCursor(int descriptor) {
    Require(lseek_nid_postfix(descriptor, 4, SEEK_SET) == 4, "lseek to 4 failed");
    Require(lseek_nid_postfix(descriptor, 0, SEEK_CUR) == 4, "verify cursor at 4 failed");

    char chunk[8]{};
    Require(pread_nid_postfix(descriptor, chunk, 4, 10) == 4, "pread 4 bytes from offset 10 failed");
    Require(std::memcmp(chunk, "ABCD", 4) == 0, "pread returned unexpected bytes");
    Require(lseek_nid_postfix(descriptor, 0, SEEK_CUR) == 4, "cursor modified by pread");

    Require(pwrite_nid_disambig1_nid_postfix(descriptor, "wxyz", 4, 0) == 4, "pwrite 4 bytes to offset 0 failed");
    Require(lseek_nid_postfix(descriptor, 0, SEEK_CUR) == 4, "cursor modified by pwrite");

    Require(pread_nid_postfix(descriptor, chunk, 4, 0) == 4, "pread 4 bytes from offset 0 failed");
    Require(std::memcmp(chunk, "wxyz", 4) == 0, "pread offset 0 returned unexpected bytes");
    Require(lseek_nid_postfix(descriptor, 0, SEEK_CUR) == 4, "cursor modified by second pread");

    char cursorRead[4]{};
    Require(read_nid_postfix(descriptor, cursorRead, 2) == 2, "read from cursor failed");
    Require(std::memcmp(cursorRead, "45", 2) == 0, "read from cursor returned unexpected bytes");
    Require(lseek_nid_postfix(descriptor, 0, SEEK_CUR) == 6, "cursor not advanced by read");

    Require(pwrite_nid_disambig1_nid_postfix(descriptor, "!!", 2, 8) == 2, "pwrite at offset 8 failed");
    Require(lseek_nid_postfix(descriptor, 0, SEEK_CUR) == 6, "cursor modified by pwrite at 8");

    Require(sceKernelPread(descriptor, chunk, 4, 0) == 4, "sceKernelPread at offset 0 failed");
    Require(std::memcmp(chunk, "wxyz", 4) == 0, "sceKernelPread returned unexpected bytes");
    Require(lseek_nid_postfix(descriptor, 0, SEEK_CUR) == 6, "cursor modified by sceKernelPread");

    Require(sceKernelPwrite(descriptor, "##", 2, 14) == 2, "sceKernelPwrite at offset 14 failed");
    Require(lseek_nid_postfix(descriptor, 0, SEEK_CUR) == 6, "cursor modified by sceKernelPwrite");

    Require(write_nid_postfix(descriptor, "QQ", 2) == 2, "write to cursor failed");
    Require(lseek_nid_postfix(descriptor, 0, SEEK_CUR) == 8, "cursor not advanced by write");

    char full[17]{};
    Require(pread_nid_postfix(descriptor, full, 16, 0) == 16, "pread full contents failed");
    Require(std::memcmp(full, "wxyz45QQ!!ABCD##", 16) == 0, "file contents mismatch after positioned writes");
    Require(lseek_nid_postfix(descriptor, 0, SEEK_CUR) == 8, "cursor modified by final pread");

    Require(pread_nid_postfix(descriptor, chunk, 4, 16) == 0, "pread at EOF must return 0");
    Require(pread_nid_postfix(descriptor, chunk, 4, 100) == 0, "pread beyond EOF must return 0");
    Require(sceKernelPread(descriptor, chunk, 4, 16) == 0, "sceKernelPread at EOF must return 0");
    Require(sceKernelPread(descriptor, chunk, 4, 100) == 0, "sceKernelPread beyond EOF must return 0");
    Require(lseek_nid_postfix(descriptor, 0, SEEK_CUR) == 8, "cursor modified by pread at/beyond EOF");
}

void AuditDirectoryAndLimitBounds(const std::string& directoryPath, int regularFd) {
    char buffer[16]{};
    const int dirFd = open_nid_postfix(directoryPath.c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    if (dirFd >= 0) {
        Require(pread_nid_postfix(dirFd, buffer, 1, 0) == -1 && *__error_nid_postfix() == PosixEisdir,
            "pread on directory descriptor must fail with EISDIR (21)");
        Require(sceKernelPread(dirFd, buffer, 1, 0) == SCE_KERNEL_ERROR_EISDIR,
            "sceKernelPread on directory descriptor must return SCE_KERNEL_ERROR_EISDIR");
        Require(close_nid_postfix(dirFd) == 0, "close directory fd failed");
    }

    constexpr auto oversized = static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max()) + 1;
    Require(pread_nid_postfix(regularFd, buffer, oversized, 0) == -1 && *__error_nid_postfix() == PosixEinval,
        "pread oversized nbytes must fail with EINVAL (22)");
    Require(pwrite_nid_disambig1_nid_postfix(regularFd, "A", oversized, 0) == -1 && *__error_nid_postfix() == PosixEinval,
        "pwrite oversized nbytes must fail with EINVAL (22)");
}

#ifdef _WIN32
void AuditWritesPastHostFileLimit(int descriptor, const std::filesystem::path& file) {
    const auto size = std::filesystem::file_size(file);
    char byte = 'A';
    KernelIovec vector{&byte, sizeof(byte)};
    for (const auto offset : {std::int64_t{1} << 62, std::numeric_limits<std::int64_t>::max()}) {
        Require(pwrite_nid_disambig1_nid_postfix(descriptor, &byte, 1, offset) == -1 && *__error_nid_postfix() == PosixEfbig,
            "pwrite past the largest file size must fail with EFBIG (27)");
        Require(sceKernelPwrite(descriptor, &byte, 1, offset) == SCE_KERNEL_ERROR_EFBIG,
            "sceKernelPwrite past the largest file size must return SCE_KERNEL_ERROR_EFBIG");
        Require(sceKernelPread(descriptor, &byte, 1, offset) == 0,
            "sceKernelPread past the largest file size must return 0");
        Require(sceKernelPreadv(descriptor, &vector, 1, offset) == 0,
            "sceKernelPreadv past the largest file size must return 0");
        Require(sceKernelPwritev(descriptor, &vector, 1, offset) == SCE_KERNEL_ERROR_EFBIG,
            "sceKernelPwritev past the largest file size must return SCE_KERNEL_ERROR_EFBIG");
    }
    constexpr std::int64_t beyondFreeSpace = std::int64_t{1} << 43;
    const auto attributes = GetFileAttributesW(file.c_str());
    Require(attributes != INVALID_FILE_ATTRIBUTES, "GetFileAttributesW on the test file failed");
    const bool allocatesGaps = (attributes & (FILE_ATTRIBUTE_COMPRESSED | FILE_ATTRIBUTE_SPARSE_FILE)) == 0;
    if (allocatesGaps && std::filesystem::space(file.parent_path()).free < static_cast<std::uintmax_t>(beyondFreeSpace)) {
        Require(pwrite_nid_disambig1_nid_postfix(descriptor, &byte, 1, beyondFreeSpace) == -1 && *__error_nid_postfix() == PosixEnospc,
            "pwrite that needs more than the free space must fail with ENOSPC (28)");
    }
    Require(std::filesystem::file_size(file) == size, "a failed positioned write must not change the file size");
}
#endif

} // namespace

int main() {
    CheckRandomDeviceNegativeOffset();
    CheckRandomDeviceUnwritableBuffer();
    const auto root = std::filesystem::path("anyps5-pread-pwrite-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directory(root), "create temporary test root failed");

    const auto dataFile = root / "data.bin";
    const auto roFile = root / "readonly.bin";
    const auto woFile = root / "writeonly.bin";
    const auto subDir = root / "subdir";

    {
        std::ofstream stream(dataFile, std::ios::binary);
        stream << "0123456789ABCDEF";
        Require(stream.good(), "write data.bin failed");
    }
    {
        std::ofstream stream(roFile, std::ios::binary);
        stream << "RO";
        Require(stream.good(), "write readonly.bin failed");
    }
    {
        std::ofstream stream(woFile, std::ios::binary);
        stream << "WO";
        Require(stream.good(), "write writeonly.bin failed");
    }
    Require(std::filesystem::create_directory(subDir), "create subdir failed");

    const int fd = open_nid_postfix(dataFile.string().c_str(), SCE_KERNEL_O_RDWR, 0);
    Require(fd >= 0, "open dataFile failed");

    AuditNegativeOffsetRejection(fd);
    AuditDescriptorValidation(roFile.string(), woFile.string());
    AuditNullBufferValidation(fd);
    AuditOffsetIndependenceFromCursor(fd);
    AuditDirectoryAndLimitBounds(subDir.string(), fd);
#ifdef _WIN32
    AuditWritesPastHostFileLimit(fd, dataFile);
#endif

    Require(close_nid_postfix(fd) == 0, "close dataFile failed");

    std::filesystem::remove_all(root);
    return 0;
}
