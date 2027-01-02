#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/File/include/RandomDevice.hpp"
#include "tests/TemporaryFile.hpp"
#include <array>
#include <iterator>
#include <limits>
#include <memory>
#include <algorithm>
#include <barrier>
#include <cerrno>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#if defined(__linux__) || defined(__APPLE__)
#include <sys/socket.h>
#endif
#include <iostream>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include <algorithm>
#include <cstdio>
#include <atomic>
#include <exception>
#include <fcntl.h>
#if defined(__GLIBC__)
#include <gnu/libc-version.h>
#endif
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <chrono>
#include <future>

extern "C" {
extern FileStream* __stdinp_nid_postfix;
extern FileStream* __stdoutp_nid_postfix;
extern FileStream* __stderrp_nid_postfix;
#ifdef _WIN32
std::FILE* HostStandardErrorFile_nid_no_patch();
std::FILE* HostStandardOutputFile_nid_no_patch();
#endif
}

static void Require(bool condition, const char* message = "File stream check failed") {
    if (!condition) throw std::runtime_error(message);
}

static constexpr std::size_t TransferPage = 0x4000;
static std::uintptr_t g_trappedPage = 0;

static void ProtectTransferPage(void* page, bool open) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, TransferPage, open ? PAGE_READWRITE : PAGE_NOACCESS, &previous) != 0);
#else
    Require(mprotect(page, TransferPage, open ? PROT_READ | PROT_WRITE : PROT_NONE) == 0);
#endif
}

static void OpenTrappedPage(std::uintptr_t address, std::size_t) {
    if (address == g_trappedPage) ProtectTransferPage(reinterpret_cast<void*>(address), true);
}

static void CheckTransferPages(const std::string& base) {
    const std::string path = base + ".transfer-pages";
#ifdef _WIN32
    auto* const pages = static_cast<char*>(VirtualAlloc(nullptr, TransferPage * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
#else
    void* const mapped = mmap(nullptr, TransferPage * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* const pages = static_cast<char*>(mapped);
#endif
    std::memset(pages, 'q', TransferPage);
    ProtectTransferPage(pages, false);
    auto* stream = fopen_nid_postfix(path.c_str(), "w+b");
    Require(stream != nullptr);
    g_trappedPage = reinterpret_cast<std::uintptr_t>(pages);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&OpenTrappedPage);
    std::size_t written = 0;
    try {
        written = fwrite_nid_postfix(pages, 1, TransferPage, stream);
    } catch (const std::runtime_error&) {
    }
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    g_trappedPage = 0;
    const bool trappedWritten = written == TransferPage;
    ProtectTransferPage(pages, true);
    if (!trappedWritten) Require(fwrite_nid_postfix(pages, 1, TransferPage, stream) == TransferPage);
    std::memset(pages, 0, TransferPage);
    ProtectTransferPage(pages + TransferPage, false);
    Require(fseek_nid_postfix(stream, 0, SEEK_SET) == 0);
    std::size_t taken = 0;
    try {
        taken = fread_nid_postfix(pages, 1, TransferPage * 2, stream);
    } catch (const std::runtime_error&) {
    }
    const bool shortRead = taken == TransferPage && pages[0] == 'q' && pages[TransferPage - 1] == 'q';
    Require(fclose_nid_postfix(stream) == 0);
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, TransferPage * 2);
#endif
    std::filesystem::remove(path);
    if (!trappedWritten) std::cerr << "fwrite: a trapped source page was not prepared before the readable check\n";
    if (!shortRead) std::cerr << "fread: a request longer than the file faulted\n";
    Require(trappedWritten && shortRead, "Transfer page check failed");
}

#ifdef _WIN32
static void CheckUpdateShortRead(const std::string& base) {
    const std::string path = base + ".update-short-read";
    const std::array<char, 10> original = {'0','1','2','3','4','5','6','7','8','9'};
    const std::array<char, 2> overwrite = {'x','y'};
    const auto run = [&](bool trapTail) {
        {
            auto* writer = fopen_nid_postfix(path.c_str(), "wb");
            Require(writer != nullptr);
            Require(fwrite_nid_postfix(original.data(), 1, original.size(), writer) == original.size());
            Require(fclose_nid_postfix(writer) == 0);
        }
        auto* const pages = static_cast<char*>(VirtualAlloc(nullptr, TransferPage * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(pages != nullptr);
        auto* stream = fopen_nid_postfix(path.c_str(), "r+b");
        Require(stream != nullptr);
        if (trapTail) ProtectTransferPage(pages + TransferPage, false);
        Require(fwrite_nid_postfix(overwrite.data(), 1, overwrite.size(), stream) == overwrite.size());
        errno = 0;
        const auto count = fread_nid_postfix(pages, 1, TransferPage * 2, stream);
        Require(count == original.size() - overwrite.size() && errno == 0, "update-stream short read");
        Require(std::memcmp(pages, original.data() + overwrite.size(), count) == 0, "update-stream short read content");
        Require(fclose_nid_postfix(stream) == 0);
        if (trapTail) ProtectTransferPage(pages + TransferPage, true);
        VirtualFree(pages, 0, MEM_RELEASE);
    };
    run(false);
    run(true);
    std::filesystem::remove(path);
}

static void CheckReadOnlyShortReadFault(const std::string& base) {
    const std::string path = base + ".read-only-short-read";
    {
        auto* writer = fopen_nid_postfix(path.c_str(), "wb");
        Require(writer != nullptr);
        std::array<char, 0x10000> content{};
        content.fill('r');
        Require(fwrite_nid_postfix(content.data(), 1, content.size(), writer) == content.size());
        Require(fclose_nid_postfix(writer) == 0);
    }
    auto* const pages = static_cast<char*>(VirtualAlloc(nullptr, TransferPage * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    ProtectTransferPage(pages + TransferPage, false);
    auto* stream = fopen_nid_postfix(path.c_str(), "rb");
    Require(stream != nullptr);
    errno = 71;
    bool faulted = false;
    try {
        (void)fread_nid_postfix(pages, 1, TransferPage * 2, stream);
    } catch (const std::runtime_error& error) {
        const std::string_view message = error.what();
        faulted = message.starts_with("fread_nid_postfix") && message.find("faults on") != std::string_view::npos;
    }
    Require(faulted && errno == 71, "read-only prefix fault");
    Require(ftell_nid_postfix(stream) == 0 && ferror_nid_postfix(stream) == 0, "read-only prefix fault consumed stream data");
    Require(fclose_nid_postfix(stream) == 0);
    ProtectTransferPage(pages + TransferPage, true);
    VirtualFree(pages, 0, MEM_RELEASE);
    std::filesystem::remove(path);
}

static void CheckTextModeShortRead(const std::string& base) {
    const std::string path = base + ".text-mode-short-read";
    constexpr std::size_t Prefix = 0x2000;
    constexpr std::size_t RawBytes = 0x4000;
    {
        auto* writer = fopen_nid_postfix(path.c_str(), "wb");
        Require(writer != nullptr);
        std::array<char, RawBytes> lines{};
        for (std::size_t index = 0; index < lines.size(); index += 2) {
            lines[index] = '\r';
            lines[index + 1] = '\n';
        }
        Require(fwrite_nid_postfix(lines.data(), 1, lines.size(), writer) == lines.size());
        Require(fclose_nid_postfix(writer) == 0);
    }
    auto* const pages = static_cast<char*>(VirtualAlloc(nullptr, RawBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    DWORD previousProtection = 0;
    Require(::VirtualProtect(pages + Prefix, RawBytes - Prefix, PAGE_NOACCESS, &previousProtection) != 0);
    auto* text = std::fopen(path.c_str(), "rt");
    Require(text != nullptr);
    {
        FileStream stream(text);
        errno = 0;
        const auto count = fread_nid_postfix(pages, 1, RawBytes, &stream);
        Require(count == Prefix && errno == 0, "text-mode short read");
        for (std::size_t index = 0; index < Prefix; ++index) Require(pages[index] == '\n', "text-mode short read content");
    }
    Require(std::fclose(text) == 0);
    DWORD ignoredProtection = 0;
    Require(::VirtualProtect(pages + Prefix, RawBytes - Prefix, PAGE_READWRITE, &ignoredProtection) != 0);
    VirtualFree(pages, 0, MEM_RELEASE);
    std::filesystem::remove(path);
}

static void CheckEmptyFileEof(const std::string& base) {
    const std::string path = base + ".empty-eof";
    {
        auto* writer = fopen_nid_postfix(path.c_str(), "wb");
        Require(writer != nullptr);
        Require(fclose_nid_postfix(writer) == 0);
    }
    auto* const pages = static_cast<char*>(VirtualAlloc(nullptr, TransferPage * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    ProtectTransferPage(pages + TransferPage, false);
    auto* stream = fopen_nid_postfix(path.c_str(), "rb");
    Require(stream != nullptr);
    errno = 0;
    const auto count = fread_nid_postfix(pages, 1, TransferPage * 2, stream);
    Require(count == 0 && errno == 0, "empty-file read");
    Require(feof_nid_postfix(stream) != 0 && ferror_nid_postfix(stream) == 0, "empty-file EOF");
    Require(fclose_nid_postfix(stream) == 0);
    ProtectTransferPage(pages + TransferPage, true);
    VirtualFree(pages, 0, MEM_RELEASE);
    std::filesystem::remove(path);
}

static void CheckBufferedTruncation(const std::string& base) {
    const std::string path = base + ".buffered-truncation";
    const std::array<char, 10> original = {'0','1','2','3','4','5','6','7','8','9'};
    {
        auto* writer = fopen_nid_postfix(path.c_str(), "wb");
        Require(writer != nullptr);
        Require(fwrite_nid_postfix(original.data(), 1, original.size(), writer) == original.size());
        Require(fclose_nid_postfix(writer) == 0);
    }
    auto* stream = fopen_nid_postfix(path.c_str(), "rb");
    Require(stream != nullptr);
    char first = 0;
    Require(fread_nid_postfix(&first, 1, 1, stream) == 1 && first == original[0], "truncation prefix");
    std::error_code error;
    std::filesystem::resize_file(path, 0, error);
    Require(!error, "truncation resize");
    auto* const pages = static_cast<char*>(VirtualAlloc(nullptr, TransferPage * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    ProtectTransferPage(pages + TransferPage, false);
    errno = 0;
    const auto count = fread_nid_postfix(pages, 1, TransferPage * 2, stream);
    Require(count == original.size() - 1 && errno == 0, "buffered truncation read");
    Require(std::memcmp(pages, original.data() + 1, count) == 0, "buffered truncation content");
    Require(fclose_nid_postfix(stream) == 0);
    ProtectTransferPage(pages + TransferPage, true);
    VirtualFree(pages, 0, MEM_RELEASE);
    std::filesystem::remove(path);
}

static void CheckCappedShortReadEof(const std::string& base) {
    const std::string path = base + ".capped-short-eof";
    const std::array<char, 10> original = {'0','1','2','3','4','5','6','7','8','9'};
    {
        auto* writer = fopen_nid_postfix(path.c_str(), "wb");
        Require(writer != nullptr);
        Require(fwrite_nid_postfix(original.data(), 1, original.size(), writer) == original.size());
        Require(fclose_nid_postfix(writer) == 0);
    }
    const auto run = [&](bool protectTail) {
        auto* const pages = static_cast<char*>(VirtualAlloc(nullptr, TransferPage * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(pages != nullptr);
        if (protectTail) ProtectTransferPage(pages + TransferPage, false);
        auto* stream = fopen_nid_postfix(path.c_str(), "rb");
        Require(stream != nullptr);
        errno = 0;
        const auto count = fread_nid_postfix(pages, 1, TransferPage * 2, stream);
        Require(count == original.size() && errno == 0, "capped short read count");
        Require(feof_nid_postfix(stream) != 0 && ferror_nid_postfix(stream) == 0, "capped short read EOF");
        Require(ftell_nid_postfix(stream) == 10, "capped short read position");
        Require(fclose_nid_postfix(stream) == 0);
        if (protectTail) ProtectTransferPage(pages + TransferPage, true);
        VirtualFree(pages, 0, MEM_RELEASE);
    };
    run(false);
    run(true);
    std::filesystem::remove(path);
}
#endif

static void CheckWriteFlushErrno(const std::string& base) {
    const std::string path = base + ".write-flush-errno";
    {
        auto* stream = fopen_nid_postfix(path.c_str(), "w+b");
        Require(stream != nullptr);
        errno = 35;
        char byte = 'a';
        Require(fwrite_nid_postfix(&byte, 0, 1, stream) == 0 && errno == 35);
        Require(fwrite_nid_postfix(&byte, 1, 0, stream) == 0 && errno == 35);
        Require(fwrite_nid_postfix(&byte, 1, 1, stream) == 1 && errno == 35);
        Require(fputc_nid_postfix('b', stream) == 'b' && errno == 35);
        Require(putc_nid_postfix('c', stream) == 'c' && errno == 35);
        Require(__swbuf_nid_postfix('d', stream) == 'd' && errno == 35);
        Require(putc_unlocked_nid_postfix('e', stream) == 'e' && errno == 35);
        Require(fputc_nid_postfix(-1, stream) == 255 && errno == 35);
        Require(putc_unlocked_nid_postfix(-1, stream) == 255 && errno == 35);
        Require(putc_nid_postfix(0x141, stream) == 0x41 && errno == 35);
        Require(__swbuf_nid_postfix(300, stream) == 44 && errno == 35);
        Require(fputs_nid_postfix("hello", stream) >= 0 && errno == 35);
        Require(fputs_nid_postfix("", stream) >= 0 && errno == 35);
        Require(fflush_nid_postfix(stream) == 0 && errno == 35);
        Require(fflush_nid_postfix(nullptr) == 0 && errno == 35);
        Require(fclose_nid_postfix(stream) == 0 && errno == 35);
        Require(std::remove(path.c_str()) == 0);
    }
#ifndef _WIN32
    int fds[2];
    Require(::pipe(fds) == 0);
    const int readFlags = ::fcntl(fds[0], F_GETFL, 0);
    Require(readFlags >= 0 && ::fcntl(fds[0], F_SETFL, readFlags | O_NONBLOCK) == 0);
    const int writeFlags = ::fcntl(fds[1], F_GETFL, 0);
    Require(writeFlags >= 0 && ::fcntl(fds[1], F_SETFL, writeFlags | O_NONBLOCK) == 0);

    const auto drainPipe = [&] {
        char drain[4096];
        while (::read(fds[0], drain, sizeof(drain)) > 0) {}
    };

    const auto fillPipe = [&] {
        char chunk[4096]{};
        for (int step = 0; step < 1000; ++step) {
            const auto written = ::write(fds[1], chunk, sizeof(chunk));
            if (written < 0) {
                Require(errno == EAGAIN || errno == EWOULDBLOCK, "Filling pipe failed unexpectedly");
                return;
            }
        }
        Require(false, "Pipe did not fill within bounded iterations");
    };

    {
        drainPipe();
        const int writeFd = ::dup(fds[1]);
        Require(writeFd >= 0);
        auto* native = ::fdopen(writeFd, "wb");
        Require(native != nullptr);
        FileStream stream(native);
        errno = 35;
        char buffer[32]{};
        Require(fwrite_nid_postfix(buffer, 1, sizeof(buffer), &stream) == sizeof(buffer));
        Require(errno == 35);
        Require(fflush_nid_postfix(&stream) == 0);
        Require(errno == 35);
        drainPipe();
        Require(stream.Close() == 0);
    }
    {
        fillPipe();
        const int writeFd = ::dup(fds[1]);
        Require(writeFd >= 0);
        auto* native = ::fdopen(writeFd, "wb");
        Require(native != nullptr);
        Require(std::setvbuf(native, nullptr, _IONBF, 0) == 0);
        FileStream stream(native);
        errno = 35;
        char byte = 'q';
        Require(fwrite_nid_postfix(&byte, 0, 1, &stream) == 0 && errno == 35);
        Require(fwrite_nid_postfix(&byte, 1, 0, &stream) == 0 && errno == 35);
        Require(fputs_nid_postfix("", &stream) >= 0 && errno == 35);
        Require(ferror_nid_postfix(&stream) == 0);
        drainPipe();
        Require(stream.Close() == 0);
    }
    struct WriterCase {
        bool (*failWrite)(FileStream*);
        bool (*recoverWrite)(FileStream*);
        char expectedByte;
    };
    const WriterCase writerCases[] = {
        {
            [](FileStream* s) { return fputc_nid_postfix('1', s) == EOF; },
            [](FileStream* s) { return fputc_nid_postfix('A', s) == 'A'; },
            'A'
        },
        {
            [](FileStream* s) { return putc_nid_postfix('2', s) == EOF; },
            [](FileStream* s) { return putc_nid_postfix('B', s) == 'B'; },
            'B'
        },
        {
            [](FileStream* s) { return __swbuf_nid_postfix('3', s) == EOF; },
            [](FileStream* s) { return __swbuf_nid_postfix('C', s) == 'C'; },
            'C'
        },
        {
            [](FileStream* s) { return putc_unlocked_nid_postfix('4', s) == EOF; },
            [](FileStream* s) { return putc_unlocked_nid_postfix('D', s) == 'D'; },
            'D'
        },
        {
            [](FileStream* s) { return fputs_nid_postfix("error-string", s) == EOF; },
            [](FileStream* s) { return fputs_nid_postfix("E", s) >= 0; },
            'E'
        },
        {
            [](FileStream* s) { char b = '5'; return fwrite_nid_postfix(&b, 1, 1, s) == 0; },
            [](FileStream* s) { char b = 'F'; return fwrite_nid_postfix(&b, 1, 1, s) == 1; },
            'F'
        },
        {
            [](FileStream* s) { return fprintf_nid_postfix(s, "%s", "6") == -1; },
            [](FileStream* s) { return fprintf_nid_postfix(s, "%s", "G") == 1; },
            'G'
        },
        {
            [](FileStream* s) { return fprintf_nid_postfix(s, "%.0f", 7.0) == -1; },
            [](FileStream* s) { return fprintf_nid_postfix(s, "%.0f", 8.0) == 1; },
            '8'
        },
        {
            [](FileStream* s) { return fprintf_s_nid_postfix(s, "%s", "9") == -1; },
            [](FileStream* s) { return fprintf_s_nid_postfix(s, "%s", "I") == 1; },
            'I'
        },
        {
            [](FileStream* s) { return fwprintf_nid_postfix(s, u"%d", 1) == -1; },
            [](FileStream* s) { return fwprintf_nid_postfix(s, u"J") == 1; },
            'J'
        },
        {
            [](FileStream* s) { return fwprintf_s_nid_postfix(s, u"%d", 2) == -1; },
            [](FileStream* s) { return fwprintf_s_nid_postfix(s, u"K") == 1; },
            'K'
        },
    };

    for (const auto& testCase : writerCases) {
        fillPipe();
        const int writeFd = ::dup(fds[1]);
        Require(writeFd >= 0);
        auto* native = ::fdopen(writeFd, "wb");
        Require(native != nullptr);
        Require(std::setvbuf(native, nullptr, _IONBF, 0) == 0);
        FileStream stream(native);
        errno = 0;
        Require(testCase.failWrite(&stream));
        Require(errno == 35);
        Require(ferror_nid_postfix(&stream) != 0);
        drainPipe();
        errno = 35;
        Require(testCase.recoverWrite(&stream));
        Require(errno == 35);
        Require(ferror_nid_postfix(&stream) != 0);
        char readByte = 0;
        Require(::read(fds[0], &readByte, 1) == 1 && readByte == testCase.expectedByte);
        clearerr_nid_postfix(&stream);
        Require(ferror_nid_postfix(&stream) == 0);
        drainPipe();
        Require(stream.Close() == 0);
    }
#if defined(__linux__) || defined(__APPLE__)
    {
        fillPipe();
        const auto pageSize = ::sysconf(_SC_PAGESIZE);
        Require(pageSize > 0);
        const auto pageBytes = static_cast<std::size_t>(pageSize);
        std::vector<char> drain(pageBytes);
        const auto drained = ::read(fds[0], drain.data(), drain.size());
        Require(drained > 0 && static_cast<std::size_t>(drained) == drain.size());
        const int writeFd = ::dup(fds[1]);
        Require(writeFd >= 0);
        auto* native = ::fdopen(writeFd, "wb");
        Require(native != nullptr);
        Require(std::setvbuf(native, nullptr, _IONBF, 0) == 0);
        FileStream stream(native);
        std::vector<char> buffer(pageBytes * 3);
        errno = 0;
        Require(fwrite_nid_postfix(buffer.data(), 3, pageBytes, &stream) == pageBytes / 3);
        Require(errno == 35);
        Require(ferror_nid_postfix(&stream) != 0);
        drainPipe();
        Require(stream.Close() == 0);
    }
#endif
    {
        fillPipe();
        const int writeFd = ::dup(fds[1]);
        Require(writeFd >= 0);
        auto* native = ::fdopen(writeFd, "wb");
        Require(native != nullptr);
        char streamBuf[512];
        Require(std::setvbuf(native, streamBuf, _IOFBF, sizeof(streamBuf)) == 0);
        FileStream stream(native);
        char payload[16] = "buffered test";
        errno = 35;
        Require(fwrite_nid_postfix(payload, 1, sizeof(payload), &stream) == sizeof(payload));
        Require(errno == 35);
        errno = 0;
        Require(fflush_nid_postfix(&stream) == EOF);
        Require(errno == 35);
        Require(ferror_nid_postfix(&stream) != 0);
        drainPipe();
        Require(stream.Close() == 0);
    }
    {
        fillPipe();
        const int writeFd = ::dup(fds[1]);
        Require(writeFd >= 0);
        auto* native = ::fdopen(writeFd, "wb");
        Require(native != nullptr);
        char streamBuf[512];
        Require(std::setvbuf(native, streamBuf, _IOFBF, sizeof(streamBuf)) == 0);
        FileStream stream(native);
        char payload[16] = "seek test";
        Require(fwrite_nid_postfix(payload, 1, sizeof(payload), &stream) == sizeof(payload));
        errno = 0;
        Require(fseeko_nid_postfix(&stream, 0, SEEK_SET) == -1);
        Require(errno == 35);
        Require(ferror_nid_postfix(&stream) != 0);
        drainPipe();
        Require(stream.Close() == 0);
    }
    {
        fillPipe();
        const int writeFd = ::dup(fds[1]);
        Require(writeFd >= 0);
        auto* native = ::fdopen(writeFd, "wb");
        Require(native != nullptr);
        char streamBuf[512];
        Require(std::setvbuf(native, streamBuf, _IOFBF, sizeof(streamBuf)) == 0);
        FileStream stream(native);
        char payload[16] = "rewind test";
        Require(fwrite_nid_postfix(payload, 1, sizeof(payload), &stream) == sizeof(payload));
        errno = 0;
        rewind_nid_postfix(&stream);
        Require(errno == 35);
        drainPipe();
        Require(stream.Close() == 0);
    }
    {
        fillPipe();
        const int writeFd = ::dup(fds[1]);
        Require(writeFd >= 0);
        auto* native = ::fdopen(writeFd, "wb");
        Require(native != nullptr);
        char streamBuf[512];
        Require(std::setvbuf(native, streamBuf, _IOFBF, sizeof(streamBuf)) == 0);
        FileStream stream(native);
        char payload[16] = "global test";
        Require(fwrite_nid_postfix(payload, 1, sizeof(payload), &stream) == sizeof(payload));
        errno = 0;
        Require(fflush_nid_postfix(nullptr) == EOF);
        Require(errno == 35);
        drainPipe();
        Require(stream.Close() == 0);
    }
    {
        fillPipe();
        const int writeFd = ::dup(fds[1]);
        Require(writeFd >= 0);
        auto* native = ::fdopen(writeFd, "wb");
        Require(native != nullptr);
        char streamBuf[512];
        Require(std::setvbuf(native, streamBuf, _IOFBF, sizeof(streamBuf)) == 0);
        FileStream stream(native);
        char payload[16] = "close test";
        Require(fwrite_nid_postfix(payload, 1, sizeof(payload), &stream) == sizeof(payload));
        errno = 0;
        Require(fclose_nid_postfix(&stream) == EOF);
        Require(errno == 35, "fclose leaked the native errno of its final flush");
        Require(!stream.IsOpen());
        drainPipe();
    }
    struct LineBufferCase {
        void (*controlWrite)(FileStream*);
        void (*newlineFlushWrite)(FileStream*);
    };
    const LineBufferCase lineCases[] = {
        {
            [](FileStream* s) { Require(fputc_nid_postfix('x', s) == 'x'); },
            [](FileStream* s) { Require(fputc_nid_postfix('\n', s) == EOF); }
        },
        {
            [](FileStream* s) { Require(fputs_nid_postfix("control", s) >= 0); },
            [](FileStream* s) { Require(fputs_nid_postfix("flush\n", s) == EOF); }
        },
        {
            [](FileStream* s) {
                char data[] = "ctrl";
                Require(fwrite_nid_postfix(data, 1, sizeof(data) - 1, s) == sizeof(data) - 1);
            },
            [](FileStream* s) {
                char data[] = "flush\n";
                fwrite_nid_postfix(data, 1, sizeof(data) - 1, s);
            }
        }
    };

    for (const auto& lineCase : lineCases) {
        drainPipe();
        const int writeFd = ::dup(fds[1]);
        Require(writeFd >= 0);
        auto* native = ::fdopen(writeFd, "wb");
        Require(native != nullptr);
        char streamBuf[512];
        Require(std::setvbuf(native, streamBuf, _IOLBF, sizeof(streamBuf)) == 0);
        FileStream stream(native);

        fillPipe();
        errno = 35;
        lineCase.controlWrite(&stream);
        Require(errno == 35);
        Require(ferror_nid_postfix(&stream) == 0);

        errno = 0;
        lineCase.newlineFlushWrite(&stream);
        Require(errno == 35);
        Require(ferror_nid_postfix(&stream) != 0);

        drainPipe();
        Require(stream.Close() == 0);
    }

    drainPipe();
    Require(::close(fds[1]) == 0);
    Require(::close(fds[0]) == 0);
#endif
}

template<typename TAction>
static void ExpectException(TAction action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("Expected a stream exception");
}

template<typename TAction>
static void ExpectFault(TAction action, std::string_view exportName) {
    errno = 71;
    bool faulted = false;
    try {
        action();
    } catch (const std::runtime_error& error) {
        const std::string_view message = error.what();
        faulted = message.starts_with(exportName) && message.find("faults on") != std::string_view::npos;
    }
    if (!faulted || errno != 71) throw std::runtime_error("Expected a guest fault");
}

#ifdef _WIN32
static void CheckRandomDeviceReadOnlyBuffer() {
    auto* const page = static_cast<char*>(VirtualAlloc(nullptr, TransferPage, MEM_RESERVE | MEM_COMMIT, PAGE_READONLY));
    Require(page != nullptr);
    auto* const stream = fopen_nid_postfix("/dev/urandom", "rb");
    Require(stream != nullptr);
    ExpectFault([&] { (void)fread_nid_postfix(page, 1, 16, stream); }, "fread_nid_postfix");
    Require(std::all_of(page, page + 16, [](char byte) { return byte == 0; }), "read-only random buffer changed");
    Require(fclose_nid_postfix(stream) == 0);
    VirtualFree(page, 0, MEM_RELEASE);
}
#endif

static int APS5_VABI ScanList(FileStream* stream, const char* format, ...) {
#ifdef _WIN32
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, format);
#else
    std::va_list args;
    va_start(args, format);
#endif
    const int result = vfscanf_nid_postfix(stream, format, reinterpret_cast<VaList*>(args));
#ifdef _WIN32
    __builtin_sysv_va_end(args);
#else
    va_end(args);
#endif
    return result;
}

static void CheckReadErrnoAndStatus(const char* path) {
    {
        auto* stream = fopen_nid_postfix(path, "wb");
        Require(stream != nullptr);
        constexpr char payload[] = "hello world\n";
        Require(fwrite_nid_postfix(payload, 1, sizeof(payload) - 1, stream) == sizeof(payload) - 1);
        Require(fclose_nid_postfix(stream) == 0);
    }
    {
        auto* stream = fopen_nid_postfix(path, "rb");
        Require(stream != nullptr);
        std::array<char, 32> buffer{};
        errno = 35;
        Require(fread_nid_postfix(buffer.data(), 0, 10, stream) == 0);
        Require(errno == 35);
        Require(fread_nid_postfix(buffer.data(), 10, 0, stream) == 0);
        Require(errno == 35);
        Require(ferror_nid_postfix(stream) == 0);

        Require(fread_nid_postfix(buffer.data(), 1, 5, stream) == 5);
        Require(std::memcmp(buffer.data(), "hello", 5) == 0);
        Require(errno == 35);
        Require(ferror_nid_postfix(stream) == 0);

        Require(fgetc_nid_postfix(stream) == ' ');
        Require(errno == 35);
        Require(ferror_nid_postfix(stream) == 0);

        Require(getc_unlocked_nid_postfix(stream) == 'w');
        Require(errno == 35);
        Require(ferror_unlocked_nid_postfix(stream) == 0);

        std::array<char, 16> lineBuffer{};
        Require(fgets_nid_postfix(lineBuffer.data(), static_cast<int>(lineBuffer.size()), stream) == lineBuffer.data());
        Require(std::strcmp(lineBuffer.data(), "orld\n") == 0);
        Require(errno == 35);
        Require(ferror_nid_postfix(stream) == 0);

        Require(fread_nid_postfix(buffer.data(), 1, buffer.size(), stream) == 0);
        Require(feof_nid_postfix(stream) != 0);
        Require(ferror_nid_postfix(stream) == 0);
        Require(errno == 35);

        Require(fgetc_nid_postfix(stream) == EOF);
        Require(feof_nid_postfix(stream) != 0);
        Require(ferror_nid_postfix(stream) == 0);
        Require(errno == 35);

        Require(getc_unlocked_nid_postfix(stream) == EOF);
        Require(feof_unlocked_nid_postfix(stream) != 0);
        Require(ferror_unlocked_nid_postfix(stream) == 0);
        Require(errno == 35);

        Require(fgets_nid_postfix(lineBuffer.data(), static_cast<int>(lineBuffer.size()), stream) == nullptr);
        Require(feof_nid_postfix(stream) != 0);
        Require(ferror_nid_postfix(stream) == 0);
        Require(errno == 35);

        Require(fclose_nid_postfix(stream) == 0);
    }
#ifndef _WIN32
    {
        int descriptors[2];
        Require(::pipe(descriptors) == 0);
        Require(::fcntl(descriptors[0], F_SETFL, ::fcntl(descriptors[0], F_GETFL) | O_NONBLOCK) == 0);
        {
            FileStream pipe(::fdopen(descriptors[0], "rb"));
            std::array<char, 16> buffer{};
            buffer.fill('Z');
            errno = 0;
            Require(fread_nid_postfix(buffer.data(), 1, buffer.size(), &pipe) == 0);
            Require(errno == 35);
            Require(ferror_nid_postfix(&pipe) != 0);
            Require(feof_nid_postfix(&pipe) == 0);
            Require(buffer[0] == 'Z');
            pipe.Close();
        }
        Require(::close(descriptors[1]) == 0);
    }
    {
        int descriptors[2];
        Require(::pipe(descriptors) == 0);
        Require(::fcntl(descriptors[0], F_SETFL, ::fcntl(descriptors[0], F_GETFL) | O_NONBLOCK) == 0);
        {
            FileStream pipe(::fdopen(descriptors[0], "rb"));
            errno = 0;
            Require(fgetc_nid_postfix(&pipe) == EOF);
            Require(errno == 35);
            Require(ferror_nid_postfix(&pipe) != 0);
            Require(feof_nid_postfix(&pipe) == 0);
            pipe.Close();
        }
        Require(::close(descriptors[1]) == 0);
    }
    {
        int descriptors[2];
        Require(::pipe(descriptors) == 0);
        Require(::fcntl(descriptors[0], F_SETFL, ::fcntl(descriptors[0], F_GETFL) | O_NONBLOCK) == 0);
        {
            FileStream pipe(::fdopen(descriptors[0], "rb"));
            errno = 0;
            Require(getc_unlocked_nid_postfix(&pipe) == EOF);
            Require(errno == 35);
            Require(ferror_unlocked_nid_postfix(&pipe) != 0);
            Require(feof_unlocked_nid_postfix(&pipe) == 0);
            pipe.Close();
        }
        Require(::close(descriptors[1]) == 0);
    }
    for (int scanner = 0; scanner < 7; ++scanner) {
        int descriptors[2];
        Require(::pipe(descriptors) == 0);
        Require(::fcntl(descriptors[0], F_SETFL, ::fcntl(descriptors[0], F_GETFL) | O_NONBLOCK) == 0);
        if (scanner == 6) Require(::write(descriptors[1], "0x", 2) == 2);
        {
            FileStream pipe(::fdopen(descriptors[0], "rb"));
            int number = 123;
            char character = '?';
            float value = 1.5f;
            std::array<char16_t, 4> wide{};
            std::array<char, 4> set{};
            for (int attempt = 0; attempt < 2; ++attempt) {
                errno = 0;
                switch (scanner) {
                case 0: Require(fscanf_nid_postfix(&pipe, "%d", &number) == EOF); break;
                case 1: Require(fscanf_nid_postfix(&pipe, "%c", &character) == EOF); break;
                case 2: Require(ScanList(&pipe, "%ls", wide.data()) == EOF); break;
                case 3: Require(fscanf_s_nid_postfix(&pipe, "%c", &character, 1u) == EOF); break;
                case 4: Require(ScanList(&pipe, "%d", &number) == EOF); break;
                case 5: Require(fscanf_s_nid_postfix(&pipe, "%[a]", set.data(), 4u) == EOF); break;
                case 6: Require(fscanf_s_nid_postfix(&pipe, "%f", &value) == 0); break;
                }
                Require(errno == 35, "Stream scan leaked the native read errno");
                Require(ferror_nid_postfix(&pipe) != 0 && feof_nid_postfix(&pipe) == 0);
            }
            Require(number == 123 && character == '?' && value == 1.5f && wide[0] == u'\0' && set[0] == '\0');
            pipe.Close();
        }
        Require(::close(descriptors[1]) == 0);
    }
#if defined(__GLIBC__)
    {
        struct FailOnce {
            int reads = 0;
        } source;
        cookie_io_functions_t functions{};
        functions.read = [](void* cookie, char* buffer, std::size_t size) -> ssize_t {
            if (static_cast<FailOnce*>(cookie)->reads++ == 0) {
                errno = EAGAIN;
                return -1;
            }
            constexpr char invalid[] = "\xC3(";
            const std::size_t count = std::min(size, sizeof(invalid) - 1);
            std::memcpy(buffer, invalid, count);
            return static_cast<ssize_t>(count);
        };
        auto* native = ::fopencookie(&source, "r", functions);
        Require(native != nullptr);
        FileStream stream(native);
        std::array<char16_t, 4> wide{};
        errno = 0;
        Require(ScanList(&stream, " %ls", wide.data()) == 0 && source.reads == 2);
        Require(errno == 86, "Stream scan translated a guest errno set after a failed read");
        Require(ferror_nid_postfix(&stream) != 0 && wide[0] == u'\0');
        Require(std::fclose(native) == 0);
    }
#endif
    {
        int descriptors[2];
        Require(::pipe(descriptors) == 0);
        Require(::fcntl(descriptors[0], F_SETFL, ::fcntl(descriptors[0], F_GETFL) | O_NONBLOCK) == 0);
        {
            FileStream pipe(::fdopen(descriptors[0], "rb"));
            std::array<char, 16> buffer{};
            buffer.fill('Z');
            errno = 0;
            Require(fgets_nid_postfix(buffer.data(), static_cast<int>(buffer.size()), &pipe) == nullptr);
            Require(errno == 35);
            Require(ferror_nid_postfix(&pipe) != 0);
            Require(feof_nid_postfix(&pipe) == 0);
            pipe.Close();
        }
        Require(::close(descriptors[1]) == 0);
    }
    {
        int descriptors[2];
        Require(::pipe(descriptors) == 0);
        Require(::fcntl(descriptors[0], F_SETFL, ::fcntl(descriptors[0], F_GETFL) | O_NONBLOCK) == 0);
        {
            FileStream pipe(::fdopen(descriptors[0], "rb"));
            std::array<char, 8> buffer{};
            buffer.fill('A');
            errno = 35;
            Require(fread_nid_postfix(buffer.data(), 0, 4, &pipe) == 0);
            Require(errno == 35);
            Require(ferror_nid_postfix(&pipe) == 0);
            Require(fread_nid_postfix(buffer.data(), 4, 0, &pipe) == 0);
            Require(errno == 35);
            Require(ferror_nid_postfix(&pipe) == 0);
            Require(buffer[0] == 'A');
            pipe.Close();
        }
        Require(::close(descriptors[1]) == 0);
    }
    {
        int descriptors[2];
        Require(::pipe(descriptors) == 0);
        Require(::fcntl(descriptors[0], F_SETFL, ::fcntl(descriptors[0], F_GETFL) | O_NONBLOCK) == 0);
        Require(::write(descriptors[1], "ab", 2) == 2);
        {
            FileStream pipe(::fdopen(descriptors[0], "rb"));
            std::array<char, 8> buffer{};
            buffer.fill('Z');
            errno = 0;
            Require(fread_nid_postfix(buffer.data(), 4, 1, &pipe) == 0);
            Require(errno == 35);
            Require(ferror_nid_postfix(&pipe) != 0);
            Require(buffer[0] == 'a' && buffer[1] == 'b' && buffer[2] == 'Z' && buffer[3] == 'Z');
            pipe.Close();
        }
        Require(::close(descriptors[1]) == 0);
    }
    {
        int descriptors[2];
        Require(::pipe(descriptors) == 0);
        Require(::fcntl(descriptors[0], F_SETFL, ::fcntl(descriptors[0], F_GETFL) | O_NONBLOCK) == 0);
        Require(::write(descriptors[1], "abc", 3) == 3);
        {
            FileStream pipe(::fdopen(descriptors[0], "rb"));
            std::array<char, 16> buffer{};
            buffer.fill('?');
            errno = 0;
            char* const result = fgets_nid_postfix(buffer.data(), static_cast<int>(buffer.size()), &pipe);
            Require(errno == 35);
            Require(ferror_nid_postfix(&pipe) != 0);
            if (result != nullptr) {
                Require(result == buffer.data());
                Require(buffer[0] == 'a' && buffer[1] == 'b' && buffer[2] == 'c');
            }
            pipe.Close();
        }
        Require(::close(descriptors[1]) == 0);
    }
    {
        int descriptors[2];
        Require(::pipe(descriptors) == 0);
        Require(::fcntl(descriptors[0], F_SETFL, ::fcntl(descriptors[0], F_GETFL) | O_NONBLOCK) == 0);
        Require(::write(descriptors[1], "hello\n", 6) == 6);
        {
            FileStream pipe(::fdopen(descriptors[0], "rb"));
            std::array<char, 16> buffer{};
            errno = 35;
            Require(fgetc_nid_postfix(&pipe) == 'h');
            Require(errno == 35);
            Require(ferror_nid_postfix(&pipe) == 0);
            Require(getc_unlocked_nid_postfix(&pipe) == 'e');
            Require(errno == 35);
            Require(ferror_unlocked_nid_postfix(&pipe) == 0);
            Require(fread_nid_postfix(buffer.data(), 1, 2, &pipe) == 2);
            Require(buffer[0] == 'l' && buffer[1] == 'l');
            Require(errno == 35);
            Require(ferror_nid_postfix(&pipe) == 0);
            char* const line = fgets_nid_postfix(buffer.data(), static_cast<int>(buffer.size()), &pipe);
            Require(line == buffer.data());
            Require(std::strcmp(buffer.data(), "o\n") == 0);
            Require(errno == 35);
            Require(ferror_nid_postfix(&pipe) == 0);
            pipe.Close();
        }
        Require(::close(descriptors[1]) == 0);
    }
    {
        int descriptors[2];
        Require(::pipe(descriptors) == 0);
        Require(::fcntl(descriptors[0], F_SETFL, ::fcntl(descriptors[0], F_GETFL) | O_NONBLOCK) == 0);
        Require(::close(descriptors[1]) == 0);
        {
            FileStream pipe(::fdopen(descriptors[0], "rb"));
            std::array<char, 16> buffer{};
            errno = 35;
            Require(fread_nid_postfix(buffer.data(), 1, buffer.size(), &pipe) == 0);
            Require(feof_nid_postfix(&pipe) != 0);
            Require(ferror_nid_postfix(&pipe) == 0);
            Require(errno == 35);

            Require(fgetc_nid_postfix(&pipe) == EOF);
            Require(feof_nid_postfix(&pipe) != 0);
            Require(ferror_nid_postfix(&pipe) == 0);
            Require(errno == 35);

            Require(getc_unlocked_nid_postfix(&pipe) == EOF);
            Require(feof_unlocked_nid_postfix(&pipe) != 0);
            Require(ferror_unlocked_nid_postfix(&pipe) == 0);
            Require(errno == 35);

            Require(fgets_nid_postfix(buffer.data(), static_cast<int>(buffer.size()), &pipe) == nullptr);
            Require(feof_nid_postfix(&pipe) != 0);
            Require(ferror_nid_postfix(&pipe) == 0);
            Require(errno == 35);

            pipe.Close();
        }
    }
    {
        int descriptors[2];
        Require(::pipe(descriptors) == 0);
        Require(::fcntl(descriptors[0], F_SETFL, ::fcntl(descriptors[0], F_GETFL) | O_NONBLOCK) == 0);
        {
            FileStream pipe(::fdopen(descriptors[0], "rb"));
            errno = 0;
            Require(fgetc_nid_postfix(&pipe) == EOF);
            Require(errno == 35);
            Require(ferror_nid_postfix(&pipe) != 0);

            Require(::write(descriptors[1], "xy", 2) == 2);
            std::array<char, 4> buffer{};
            errno = 35;
            Require(fread_nid_postfix(buffer.data(), 1, 2, &pipe) == 2);
            Require(buffer[0] == 'x' && buffer[1] == 'y');
            Require(ferror_nid_postfix(&pipe) != 0);
            Require(errno == 35);

            Require(::close(descriptors[1]) == 0);
            descriptors[1] = -1;

            errno = 35;
            Require(fread_nid_postfix(buffer.data(), 1, buffer.size(), &pipe) == 0);
            Require(feof_nid_postfix(&pipe) != 0);
            Require(ferror_nid_postfix(&pipe) != 0);
            Require(errno == 35);

            Require(fgetc_nid_postfix(&pipe) == EOF);
            Require(errno == 35);

            Require(getc_unlocked_nid_postfix(&pipe) == EOF);
            Require(errno == 35);

            Require(fgets_nid_postfix(buffer.data(), static_cast<int>(buffer.size()), &pipe) == nullptr);
            Require(errno == 35);

            pipe.Close();
        }
        if (descriptors[1] >= 0) ::close(descriptors[1]);
    }
#if defined(__linux__) || defined(__APPLE__)
    for (int reader = 0; reader < 6; ++reader) {
        int descriptors[2];
        Require(::socketpair(AF_UNIX, SOCK_STREAM, 0, descriptors) == 0);
        const int flags = ::fcntl(descriptors[0], F_GETFL);
        Require(flags >= 0 && ::fcntl(descriptors[0], F_SETFL, flags | O_NONBLOCK) == 0);
        auto* native = ::fdopen(descriptors[0], "r+");
        Require(native != nullptr);
        std::array<char, 512> nativeBuffer{};
        Require(std::setvbuf(native, nativeBuffer.data(), _IOFBF, nativeBuffer.size()) == 0);
        FileStream stream(native);
        Require(std::fwrite("pending", 1, 7, native) == 7);
        std::array<char, 4096> chunk{};
        bool blocked = false;
        for (int attempt = 0; attempt < 10000; ++attempt) {
            if (::write(descriptors[0], chunk.data(), chunk.size()) < 0) {
                Require(errno == EAGAIN || errno == EWOULDBLOCK);
                blocked = true;
                break;
            }
        }
        Require(blocked);
        std::array<char, 8> buffer{};
        buffer.fill('!');
        errno = 35;
        switch (reader) {
        case 0: Require(fread_nid_postfix(buffer.data(), 1, buffer.size(), &stream) == 0); break;
        case 1: Require(fgetc_nid_postfix(&stream) == EOF); break;
        case 2: Require(getc_unlocked_nid_postfix(&stream) == EOF); break;
        case 3: Require(fgets_nid_postfix(buffer.data(), static_cast<int>(buffer.size()), &stream) == nullptr); break;
        case 4: Require(ungetc_nid_postfix('x', &stream) == EOF); break;
        case 5: Require(ungetwc_nid_postfix(u'x', &stream) == -1); break;
        }
        Require(errno == 35, "Read transition leaked native errno");
        Require(ferror_nid_postfix(&stream) != 0 && feof_nid_postfix(&stream) == 0);
        Require(std::all_of(buffer.begin(), buffer.end(), [](char byte) { return byte == '!'; }));
        static_cast<void>(stream.Close());
        Require(::close(descriptors[1]) == 0);
    }
#endif
#endif
}

static void ReplaceWithReadOnlyDescriptor(FileStream* stream, const char* path) {
#ifdef _WIN32
    const int descriptor = _open(path, _O_RDONLY | _O_BINARY);
    Require(descriptor >= 0 && _dup2(descriptor, _fileno(GetNativeStream(stream))) == 0);
    Require(_close(descriptor) == 0);
#else
    const int descriptor = open(path, O_RDONLY);
    Require(descriptor >= 0 && dup2(descriptor, fileno(GetNativeStream(stream))) >= 0);
    Require(close(descriptor) == 0);
#endif
}

static void CheckLibcxxFilebufOpen(const std::string& base) {
    struct FileBuffer {
        std::byte prefix[0x78];
        FileStream* file;
        std::byte bufferState[0x108];
        std::uint32_t mode;
    };
    static_assert(offsetof(FileBuffer, file) == 0x78 && offsetof(FileBuffer, mode) == 0x188);
    const auto Open = _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE4openEPKcj_nid_postfix;
    const std::string path = base + ".libcxx-filebuf-open";
    auto* seed = fopen_nid_postfix(path.c_str(), "wb");
    Require(seed != nullptr && fwrite_nid_postfix("abc", 1, 3, seed) == 3 && fclose_nid_postfix(seed) == 0);
    FileBuffer buffer{};
    buffer.mode = 0x1234;
    Require(Open(&buffer, nullptr, 0) == nullptr && buffer.file == nullptr && buffer.mode == 0x1234);

    Require(Open(&buffer, path.c_str(), 0x0e) == &buffer && buffer.file != nullptr && buffer.mode == 0x0e);
    Require(ftell_nid_postfix(buffer.file) == 3);
    auto* const original = buffer.file;
    Require(Open(&buffer, nullptr, 0x10) == nullptr && buffer.file == original && buffer.mode == 0x0e);
    Require(fclose_nid_postfix(buffer.file) == 0);
    buffer.file = nullptr;

    Require(Open(&buffer, path.c_str(), 0x54) == nullptr && buffer.file == nullptr && buffer.mode == 0x0e);
    Require(Open(&buffer, path.c_str(), 0x01) == &buffer && buffer.file != nullptr && buffer.mode == 0x01);
    Require(fputc_nid_postfix('d', buffer.file) == 'd' && fclose_nid_postfix(buffer.file) == 0);
    buffer.file = nullptr;

    Require(Open(&buffer, path.c_str(), 0x0c) == &buffer && buffer.file != nullptr && buffer.mode == 0x0c);
    char text[4]{};
    Require(fread_nid_postfix(text, 1, sizeof(text), buffer.file) == sizeof(text) && std::memcmp(text, "abcd", 4) == 0);
    Require(fclose_nid_postfix(buffer.file) == 0);
    Require(std::remove(path.c_str()) == 0);
}

static void CheckExclusiveCppOpen(const std::string& base) {
    constexpr int Out = 0x02, Binary = 0x80, Noreplace = 0x40;
    const std::string path = base + ".exclusive";
    std::remove(path.c_str());
    auto* stream = _ZSt7_FiopenPKcNSt5_IosbIiE9_OpenmodeEi_nid_postfix(path.c_str(), Out | Binary | Noreplace, 0);
    Require(stream != nullptr);
    constexpr char original[] = "keep existing contents";
    Require(fwrite_nid_postfix(original, 1, sizeof(original), stream) == sizeof(original));
    Require(fclose_nid_postfix(stream) == 0);
#ifdef _WIN32
    const auto nativePath = std::filesystem::path(path).wstring();
    const auto writer = CreateFileW(nativePath.c_str(), GENERIC_WRITE, FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Require(writer != INVALID_HANDLE_VALUE);
    auto* refused = _ZSt7_FiopenPKcNSt5_IosbIiE9_OpenmodeEi_nid_postfix(path.c_str(), Out | Binary | Noreplace, 0);
    if (refused) fclose_nid_postfix(refused);
    Require(CloseHandle(writer) != 0);
    Require(refused == nullptr, "C++ noreplace truncated an existing write-shared file");
#endif
    stream = fopen_nid_postfix(path.c_str(), "rb");
    Require(stream != nullptr);
    std::array<char, sizeof(original)> saved{};
    Require(fread_nid_postfix(saved.data(), 1, saved.size(), stream) == saved.size());
    Require(std::memcmp(saved.data(), original, saved.size()) == 0);
    Require(fclose_nid_postfix(stream) == 0 && std::remove(path.c_str()) == 0);
    for (const int mode : {0x42, 0x52, 0x53, 0xc2, 0xd2, 0xd3}) {
        stream = _ZSt7_FiopenPKcNSt5_IosbIiE9_OpenmodeEi_nid_postfix(path.c_str(), mode | 0x04, 0);
        Require(stream != nullptr && ftell_nid_postfix(stream) == 0);
        Require(fwrite_nid_postfix(original, 1, sizeof(original), stream) == sizeof(original));
        Require(fclose_nid_postfix(stream) == 0);
        errno = 0;
        Require(_ZSt7_FiopenPKcNSt5_IosbIiE9_OpenmodeEi_nid_postfix(path.c_str(), mode, 0) == nullptr && errno == EEXIST);
        stream = fopen_nid_postfix(path.c_str(), "rb");
        Require(stream != nullptr && fread_nid_postfix(saved.data(), 1, saved.size(), stream) == saved.size());
        Require(std::memcmp(saved.data(), original, saved.size()) == 0);
        Require(fclose_nid_postfix(stream) == 0 && std::remove(path.c_str()) == 0);
    }
    for (int round = 0; round < 12; ++round) {
        std::array<FileStream*, 2> created{};
        std::barrier start(2);
        const auto create = [&](int index) {
            start.arrive_and_wait();
            created[index] = _ZSt7_FiopenPKcNSt5_IosbIiE9_OpenmodeEi_nid_postfix(path.c_str(), Out | Binary | Noreplace, 0);
        };
        std::thread first(create, 0), second(create, 1);
        first.join();
        second.join();
        const auto winners = static_cast<int>(created[0] != nullptr) + static_cast<int>(created[1] != nullptr);
        for (auto* opened : created) if (opened) Require(fclose_nid_postfix(opened) == 0);
        Require(winners == 1 && std::remove(path.c_str()) == 0);
    }
}

static int APS5_VABI ScanShortCharacterList(FileStream* stream, const char* format, ...) {
#ifdef _WIN32
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, format);
#else
    std::va_list args;
    va_start(args, format);
#endif
    const int result = vfscanf_s_nid_postfix(stream, format, reinterpret_cast<VaList*>(args));
#ifdef _WIN32
    __builtin_sysv_va_end(args);
#else
    va_end(args);
#endif
    return result;
}

struct FilebufCloseFixture {
    struct Vtable {
        std::array<const void*, 3> beforeSetBuffer{};
        void* (APS5_VABI *setBuffer)(void*, char*, std::int64_t);
        std::array<const void*, 2> beforeSync{};
        int (APS5_VABI *sync)(void*);
    };

    const Vtable* vtable;
    std::array<std::byte, 0x70> storage{};
    FileStream* file{};
    int syncResult{};
    int calls{};
    bool throwFromSync{};

    static int APS5_VABI Sync(void* self) {
        auto& buffer = *static_cast<FilebufCloseFixture*>(self);
        Require(buffer.calls++ == 0 && buffer.file != nullptr);
        if (buffer.throwFromSync)
            throw std::runtime_error("filebuf sync fixture");
        return buffer.syncResult;
    }

    static void* APS5_VABI SetBuffer(void* self, char* data, std::int64_t count) {
        auto& buffer = *static_cast<FilebufCloseFixture*>(self);
        Require(buffer.calls++ == 1 && buffer.file == nullptr);
        Require(data == nullptr && count == 0);
        return self;
    }
};

static_assert(offsetof(FilebufCloseFixture, file) == 0x78);

static void CheckLibcxxFilebufClose(const std::string& base) {
    constexpr auto close = _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE5closeEv_nid_postfix;
    const FilebufCloseFixture::Vtable table{{}, FilebufCloseFixture::SetBuffer, {}, FilebufCloseFixture::Sync};
    Require(GuestExecutableAddress_nid_no_patch(reinterpret_cast<std::uintptr_t>(table.sync)));
    Require(GuestExecutableAddress_nid_no_patch(reinterpret_cast<std::uintptr_t>(table.setBuffer)));
    Require(!GuestExecutableAddress_nid_no_patch(reinterpret_cast<std::uintptr_t>(&table)));
    FilebufCloseFixture empty{&table};
    Require(close(&empty) == nullptr && empty.calls == 0);
    const auto path = base + ".libcxx-filebuf-close";
    for (const bool nativeFailure : {false, true}) {
        for (const int syncResult : {0, -1}) {
            FilebufCloseFixture buffer{&table};
            buffer.file = fopen_nid_postfix(path.c_str(), "wb");
            Require(buffer.file != nullptr);
            if (nativeFailure) {
                Require(fputs_nid_postfix("buffered filebuf data", buffer.file) >= 0);
                ReplaceWithReadOnlyDescriptor(buffer.file, path.c_str());
            }
            buffer.syncResult = syncResult;
            errno = 0;
            Require(close(&buffer) == (!nativeFailure && syncResult == 0 ? &buffer : nullptr));
            if (nativeFailure)
                Require(errno != 0);
            Require(buffer.file == nullptr && buffer.calls == 2);
            Require(close(&buffer) == nullptr && buffer.calls == 2);
        }
    }

    const FilebufCloseFixture::Vtable missingReset{{}, nullptr, {}, FilebufCloseFixture::Sync};
    FilebufCloseFixture missing{&missingReset};
    auto* const openFile = fopen_nid_postfix(path.c_str(), "wb");
    Require(openFile != nullptr);
    missing.file = openFile;
    bool rejected = false;
    try {
        close(&missing);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected && missing.file == openFile && missing.calls == 0);
    missing.vtable = &table;
    Require(close(&missing) == &missing && missing.file == nullptr && missing.calls == 2);

    FilebufCloseFixture buffer{&table};
    buffer.file = fopen_nid_postfix(path.c_str(), "wb");
    Require(buffer.file != nullptr);
    buffer.throwFromSync = true;
    bool rethrown = false;
    try {
        close(&buffer);
    } catch (const std::runtime_error& error) {
        rethrown = std::strcmp(error.what(), "filebuf sync fixture") == 0;
    }
    Require(rethrown && buffer.file == nullptr && buffer.calls == 1);

    FilebufCloseFixture refused{&table};
    auto* const kept = fopen_nid_postfix(path.c_str(), "wb");
    Require(kept != nullptr);
    refused.file = kept;
    LibcRegisterClosedDescriptors_nid_no_patch([](int) -> void* { throw std::runtime_error("closing descriptor fixture"); },
                                               [](void*) {});
    bool closeRethrown = false;
    try {
        close(&refused);
    } catch (const std::runtime_error& error) {
        closeRethrown = std::strcmp(error.what(), "closing descriptor fixture") == 0;
    }
    LibcRegisterClosedDescriptors_nid_no_patch(nullptr, nullptr);
    Require(closeRethrown && refused.file == kept && refused.calls == 1);
    refused.calls = 0;
    Require(close(&refused) == &refused && refused.file == nullptr && refused.calls == 2);
    Require(std::remove(path.c_str()) == 0);
}

static void CheckShortCharacterScanLocking(bool secure, int (APS5_VABI* scanner)(FileStream*, const char*, ...)) {
    constexpr std::size_t bytes = 1u << 20;
    auto* native = TemporaryFile::Open();
    Require(native != nullptr);
    std::unique_ptr<std::FILE, int (*)(std::FILE*)> owner(native, std::fclose);
    const std::vector<char> input(bytes, 'a');
    Require(std::fwrite(input.data(), 1, input.size(), native) == input.size());
    std::rewind(native);
    FileStream stream(native);
    std::vector<char> output(bytes + 1, 'Z');
    int result = -1, consumed = -1;
    std::exception_ptr failure;
    std::atomic<bool> finished{false};
    std::barrier start(2);
    std::thread reader([&] {
        start.arrive_and_wait();
        try {
            result = secure ? scanner(&stream, "%1048576c%n", output.data(), output.size(), &consumed) : scanner(&stream, "%1048576c%n", output.data(), &consumed);
        } catch (...) {
            failure = std::current_exception();
        }
        finished.store(true);
    });
    start.arrive_and_wait();
    bool releasedDuringField = false;
    while (!finished.load()) {
        if (ftrylockfile_nid_postfix(&stream) == 0) {
            const auto position = ftell_nid_postfix(&stream);
            releasedDuringField = releasedDuringField || (position > 0 && position < static_cast<long>(bytes));
            funlockfile_nid_postfix(&stream);
        }
        std::this_thread::yield();
    }
    reader.join();
    if (failure) std::rethrow_exception(failure);
    Require(ftrylockfile_nid_postfix(&stream) == 0, "Short stream character scan retained its file lock after returning");
    funlockfile_nid_postfix(&stream);
    Require(std::fclose(owner.release()) == 0);
    Require(!releasedDuringField, "Short stream character scan released its file lock during a field");
    Require(result == 1 && consumed == static_cast<int>(bytes) && output.back() == 'Z');
    Require(std::memcmp(output.data(), input.data(), bytes) == 0);
}

static void CheckShortCharacterScans() {
    CheckShortCharacterScanLocking(true, fscanf_s_nid_postfix);
    CheckShortCharacterScanLocking(true, ScanShortCharacterList);
    using Scanner = int (APS5_VABI*)(FileStream*, const char*, ...);
    for (const Scanner scan : {fscanf_s_nid_postfix, ScanShortCharacterList}) {
        for (const std::string input : {std::string(), std::string("a"), std::string("ab"), std::string("a\0b", 3), std::string("a b")}) {
            for (const unsigned width : {1u, 2u, 8u}) {
                const auto taken = std::min<std::size_t>(input.size(), width);
                for (const bool suppress : {false, true}) {
                    auto* native = TemporaryFile::Open();
                    Require(native != nullptr && std::fwrite(input.data(), 1, input.size(), native) == input.size());
                    std::rewind(native);
                    FileStream stream(native);
                    std::array<char, 32> output;
                    output.fill('Z');
                    int consumed = -1;
                    const std::string format = std::string("%") + (suppress ? "*" : "") + std::to_string(width) + "c%n";
                    const int result = suppress ? scan(&stream, format.c_str(), &consumed) : scan(&stream, format.c_str(), output.data(), 32u, &consumed);
                    Require(result == (taken == 0 ? EOF : (suppress ? 0 : 1)) && consumed == (taken == 0 ? -1 : static_cast<int>(taken)), "Short stream character scan result or consumption");
                    const auto written = suppress ? 0 : taken;
                    Require(std::memcmp(output.data(), input.data(), written) == 0);
                    for (std::size_t i = written; i < output.size(); ++i) Require(output[i] == 'Z', "Short stream character scan destination guard");
                    Require(ftell_nid_postfix(&stream) == static_cast<long>(taken));
                    Require((feof_nid_postfix(&stream) != 0) == (input.size() < width));
                    Require(ferror_nid_postfix(&stream) == 0);
                    Require(std::fclose(native) == 0);
                }
            }
        }
    }
}

static void CheckScanInputFailureErrno(const std::string& path) {
    const int savedError = errno;
    for (const bool variadicList : {false, true}) {
        for (const int seed : {0, 22, 97}) {
            for (const char* input : {"", " "}) {
                for (const char* format : {"%d", "%*d"}) {
                    auto* native = TemporaryFile::Open();
                    Require(native != nullptr);
                    Require(std::fwrite(input, 1, std::strlen(input), native) == std::strlen(input));
                    std::rewind(native);
                    FileStream stream(native);
                    int value = 123;
                    errno = seed;
                    const int result = variadicList ? ScanList(&stream, format, &value) : fscanf_nid_postfix(&stream, format, &value);
                    Require(result == EOF && errno == seed, "Stream scan input exhaustion changed errno");
                    Require(value == 123 && feof_nid_postfix(&stream) != 0 && ferror_nid_postfix(&stream) == 0);
                    Require(std::fclose(native) == 0);
                }
            }
        }
#if defined(__GLIBC__)
        auto* errorNative = TemporaryFile::Open();
        Require(errorNative != nullptr);
        const int writeOnly = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        Require(writeOnly >= 0);
        Require(::dup2(writeOnly, ::fileno(errorNative)) >= 0 && ::close(writeOnly) == 0);
        FileStream readError(errorNative);
        int unchanged = 123;
        errno = 97;
        const int failed = variadicList ? ScanList(&readError, "%d", &unchanged) : fscanf_nid_postfix(&readError, "%d", &unchanged);
        Require(failed == EOF && errno != 97, "Stream scan lost its read error");
        Require(unchanged == 123 && ferror_nid_postfix(&readError) != 0, "Stream scan did not keep its read error indicator");
        Require(std::fclose(errorNative) == 0 && std::remove(path.c_str()) == 0);
#endif
        auto* native = TemporaryFile::Open();
        Require(native != nullptr && std::fputs("1e99999", native) >= 0);
        std::rewind(native);
        FileStream stream(native);
        float value = 0;
        errno = 97;
        const int result = variadicList ? ScanList(&stream, "%f", &value) : fscanf_nid_postfix(&stream, "%f", &value);
        Require(result == 1 && errno == ERANGE, "Stream scan lost its conversion range error");
        Require(std::fclose(native) == 0);
    }
    using Scanner = int (APS5_VABI*)(FileStream*, const char*, ...);
    for (const Scanner scan : {Scanner{fscanf_nid_postfix}, Scanner{ScanList}, Scanner{fscanf_s_nid_postfix}, Scanner{ScanShortCharacterList}}) {
        for (const char* format : {"%f%c", "%f%ls"}) {
            auto* native = TemporaryFile::Open();
            Require(native != nullptr && std::fputs("1e99999 x", native) >= 0);
            std::rewind(native);
            FileStream stream(native);
            float value = 0;
            char character = '?';
            std::array<char16_t, 4> wide{};
            const bool narrow = std::strchr(format, 'l') == nullptr;
            errno = 97;
            const int result = narrow ? scan(&stream, format, &value, &character, 1u) : scan(&stream, format, &value, wide.data(), static_cast<unsigned int>(wide.size()));
            Require(result == 2 && errno == ERANGE, "Stream scan lost its conversion range error");
            Require(ferror_nid_postfix(&stream) == 0 && (narrow ? character == ' ' : wide[0] == u'x'));
            Require(std::fclose(native) == 0);
        }
        for (const char* format : {"%c", "%ls"}) {
            auto* native = TemporaryFile::Open();
            Require(native != nullptr);
            FileStream stream(native);
            char character = '?';
            std::array<char16_t, 4> wide{};
            const bool narrow = std::strchr(format, 'l') == nullptr;
            errno = 97;
            const int result = narrow ? scan(&stream, format, &character, 1u) : scan(&stream, format, wide.data(), static_cast<unsigned int>(wide.size()));
            Require(result == EOF && errno == 97, "Stream scan input exhaustion changed errno");
            Require(feof_nid_postfix(&stream) != 0 && ferror_nid_postfix(&stream) == 0);
            Require(std::fclose(native) == 0);
        }
    }
    errno = savedError;
}

static std::string ReadWhole(const std::string& path) {
    auto* stream = fopen_nid_postfix(path.c_str(), "rb");
    Require(stream != nullptr);
    std::array<char, 64> buffer{};
    const auto size = fread_nid_postfix(buffer.data(), 1, buffer.size(), stream);
    Require(fclose_nid_postfix(stream) == 0);
    return std::string(buffer.data(), size);
}

#if defined(__clang__) && !defined(_WIN32)
#define __builtin_sysv_va_list va_list
#define __builtin_sysv_va_start va_start
#define __builtin_sysv_va_end va_end
#endif

static int APS5_VABI ScanSafeList(FileStream* stream, const char* format, ...) {
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, format);
    const int result = vfscanf_s_nid_postfix(stream, format, reinterpret_cast<VaList*>(args));
    __builtin_sysv_va_end(args);
    return result;
}

static void CheckCharacterScanLengths() {
    using Scanner = int (APS5_VABI*)(FileStream*, const char*, ...);
    const Scanner scanners[]{fscanf_nid_postfix, ScanList, fscanf_s_nid_postfix, ScanSafeList};
    for (std::size_t api = 0; api < std::size(scanners); ++api) {
#ifdef _WIN32
        if (api < 2) continue;
#endif
        for (const char* length : {"hh", "h", "ll", "j", "z", "t", "L"}) {
            for (const char* conversion : {"s", "c", "[a-z]"}) {
                auto* native = TemporaryFile::Open();
                Require(native != nullptr && std::fputs("ab", native) >= 0);
                std::rewind(native);
                FileStream stream(native);
                std::array<char, 32> output;
                output.fill('Z');
                int consumed = -1;
                const std::string format = std::string("%2") + length + conversion + "%n";
                const auto scan = scanners[api];
                const int result = api >= 2 ? scan(&stream, format.c_str(), output.data(), 32u, &consumed) : scan(&stream, format.c_str(), output.data(), &consumed);
                Require(result == 1 && consumed == 2, "Stream character scan ignored-length consumption");
                const bool single = conversion[0] == 'c';
                Require(output[0] == 'a' && output[1] == 'b' && (single || output[2] == 0), "Stream character scan ignored length stored wide data");
                Require(std::all_of(output.begin() + (single ? 2 : 3), output.end(), [](char value) { return value == 'Z'; }));
                Require(std::fclose(native) == 0);
            }
        }
    }
}

static void CheckStreamScansetReadsNul() {
#ifndef _WIN32
    const std::string input("a\0b\n", 4);
    const auto open = [&] {
        auto* native = TemporaryFile::Open();
        Require(native != nullptr && std::fwrite(input.data(), 1, input.size(), native) == input.size());
        std::rewind(native);
        return native;
    };
    using Scanner = int (APS5_VABI*)(FileStream*, const char*, ...);
    for (const Scanner scan : {fscanf_s_nid_postfix, ScanSafeList}) {
        auto* native = open();
        FileStream stream(native);
        std::array<char, 8> output;
        output.fill('Z');
        int consumed = -1;
        Require(scan(&stream, "%[^\n]%n", output.data(), 8u, &consumed) == 1 && consumed == 3, "Secure stream scanset stopped at a NUL byte");
        Require(std::memcmp(output.data(), "a\0b\0Z", 5) == 0);
        Require(std::fclose(native) == 0);
    }
    {
        auto* native = open();
        FileStream stream(native);
        std::array<char, 8> output;
        output.fill('Z');
        int consumed = -1;
        char last = 'Z';
        Require(fscanf_nid_postfix(&stream, "%[^\n]%n%c", output.data(), &consumed, &last) == 2 && consumed == 3 && last == '\n', "Stream scanset before a narrow %c stopped at a NUL byte");
        Require(std::memcmp(output.data(), "a\0b\0Z", 5) == 0);
        Require(std::fclose(native) == 0);
    }
    {
        auto* native = open();
        FileStream stream(native);
        char16_t units[8] = {u'Z', u'Z', u'Z', u'Z', u'Z', u'Z', u'Z', u'Z'};
        int consumed = -1;
        Require(fscanf_nid_postfix(&stream, "%l[^\n]%n", units, &consumed) == 1 && consumed == 3, "16-bit stream scanset stopped at a NUL byte");
        Require(units[0] == u'a' && units[1] == 0 && units[2] == u'b' && units[3] == 0 && units[4] == u'Z');
        Require(std::fclose(native) == 0);
    }
#endif
}

template<typename TRead>
static void CheckReadAfterWrite(const std::string& path, const char* mode, const char* expected, TRead read) {
    auto* stream = fopen_nid_postfix(path.c_str(), "wb");
    Require(stream != nullptr && fputs_nid_postfix("0123456789", stream) >= 0 && fclose_nid_postfix(stream) == 0);
    stream = fopen_nid_postfix(path.c_str(), mode);
    Require(stream != nullptr && fwrite_nid_postfix("AB", 1, 2, stream) == 2);
    read(stream);
    Require(ferror_nid_postfix(stream) == 0, "Read after write on an update stream set the error indicator");
    Require(fclose_nid_postfix(stream) == 0);
    Require(ReadWhole(path) == expected, "Read after write on an update stream changed the file");
}

static void CheckUpdateStreamReadsAfterWrites(const std::string& base) {
    CheckScanInputFailureErrno(base + ".scan-error");
    const std::string path = base + ".update";
    constexpr char overwritten[] = "AB23456789";
    CheckReadAfterWrite(path, "r+b", overwritten, [](FileStream* stream) {
        std::array<char, 4> buffer{};
        Require(fread_nid_postfix(buffer.data(), 1, 3, stream) == 3, "fread after fwrite on an r+ stream");
        Require(std::strcmp(buffer.data(), "234") == 0, "fread after fwrite on an r+ stream read other bytes");
        Require(ftell_nid_postfix(stream) == 5);
    });
    CheckReadAfterWrite(path, "r+b", overwritten, [](FileStream* stream) {
        std::vector<char> buffer(65536);
        Require(fread_nid_postfix(buffer.data(), 1, buffer.size(), stream) == 8, "fread of more than the stream buffer after fwrite on an r+ stream");
        Require(std::string_view(buffer.data(), 8) == "23456789", "fread of more than the stream buffer after fwrite on an r+ stream read other bytes");
        Require(ftell_nid_postfix(stream) == 10);
    });
    CheckReadAfterWrite(path, "r+b", overwritten, [](FileStream* stream) {
        Require(fgetc_nid_postfix(stream) == '2', "fgetc after fwrite on an r+ stream");
    });
    CheckReadAfterWrite(path, "r+b", overwritten, [](FileStream* stream) {
        Require(getc_unlocked_nid_postfix(stream) == '2', "getc_unlocked after fwrite on an r+ stream");
    });
    CheckReadAfterWrite(path, "r+b", overwritten, [](FileStream* stream) {
        std::array<char, 4> buffer{};
        Require(fgets_nid_postfix(buffer.data(), static_cast<int>(buffer.size()), stream) == buffer.data(), "fgets after fwrite on an r+ stream");
        Require(std::strcmp(buffer.data(), "234") == 0, "fgets after fwrite on an r+ stream read other bytes");
    });
    CheckReadAfterWrite(path, "r+b", overwritten, [](FileStream* stream) {
        errno = 35;
        Require(ungetc_nid_postfix('Z', stream) == 'Z', "ungetc after fwrite on an r+ stream");
        Require(errno == 35, "ungetc after fwrite on an r+ stream changed errno");
        Require(fgetc_nid_postfix(stream) == 'Z' && fgetc_nid_postfix(stream) == '2', "ungetc after fwrite on an r+ stream pushed back other bytes");
    });
    CheckReadAfterWrite(path, "r+b", overwritten, [](FileStream* stream) {
        errno = 35;
        Require(ungetwc_nid_postfix(u'Z', stream) == u'Z', "ungetwc after fwrite on an r+ stream");
        Require(errno == 35, "ungetwc after fwrite on an r+ stream changed errno");
        Require(fgetwc_nid_postfix(stream) == u'Z' && fgetwc_nid_postfix(stream) == u'2', "ungetwc after fwrite on an r+ stream pushed back other bytes");
    });
    CheckReadAfterWrite(path, "r+b", overwritten, [](FileStream* stream) {
        std::array<char, 4> buffer{};
        Require(fscanf_nid_postfix(stream, "%3s", buffer.data()) == 1, "fscanf after fwrite on an r+ stream");
        Require(std::strcmp(buffer.data(), "234") == 0, "fscanf after fwrite on an r+ stream read other bytes");
    });
    CheckReadAfterWrite(path, "r+b", overwritten, [](FileStream* stream) {
        std::array<char, 4> buffer{};
        Require(ScanList(stream, "%3s", buffer.data()) == 1, "vfscanf after fwrite on an r+ stream");
        Require(std::strcmp(buffer.data(), "234") == 0, "vfscanf after fwrite on an r+ stream read other bytes");
    });
    CheckReadAfterWrite(path, "w+b", "AB", [](FileStream* stream) {
        std::array<char, 4> buffer{};
        Require(fread_nid_postfix(buffer.data(), 1, buffer.size(), stream) == 0 && feof_nid_postfix(stream) != 0, "fread after fwrite on a w+ stream");
    });
    CheckReadAfterWrite(path, "a+b", "0123456789AB", [](FileStream* stream) {
        Require(fgetc_nid_postfix(stream) == EOF && feof_nid_postfix(stream) != 0, "fgetc after fwrite on an a+ stream");
    });
    auto* stream = fopen_nid_postfix(path.c_str(), "r+b");
    Require(stream != nullptr);
    Require(ungetc_nid_postfix('Z', stream) == 'Z', "ungetc on a new r+ stream");
    Require(fgetc_nid_postfix(stream) == 'Z' && fgetc_nid_postfix(stream) == '0', "ungetc on a new r+ stream pushed back other bytes");
    Require(fseek_nid_postfix(stream, 2, SEEK_SET) == 0 && ungetc_nid_postfix('Y', stream) == 'Y', "ungetc after fseek on an r+ stream");
    Require(fgetc_nid_postfix(stream) == 'Y' && fgetc_nid_postfix(stream) == '2', "ungetc after fseek on an r+ stream pushed back other bytes");
    Require(fclose_nid_postfix(stream) == 0);
    Require(std::remove(path.c_str()) == 0);
}

static void CheckWritesAfterFirstPushback(const std::string& base) {
    const std::string path = base + ".pushback";
    using Access = void (*)(FileStream*);
    for (const Access write : {
             +[](FileStream* stream) { Require(fwrite_nid_postfix("AB", 1, 2, stream) == 2, "fwrite after ungetc on a new stream"); },
             +[](FileStream* stream) { Require(fputs_nid_postfix("AB", stream) >= 0, "fputs after ungetc on a new stream"); },
             +[](FileStream* stream) { Require(fputc_nid_postfix('A', stream) == 'A' && fputc_nid_postfix('B', stream) == 'B', "fputc after ungetc on a new stream"); },
             +[](FileStream* stream) { Require(putc_unlocked_nid_postfix('A', stream) == 'A' && putc_unlocked_nid_postfix('B', stream) == 'B', "putc_unlocked after ungetc on a new stream"); },
             +[](FileStream* stream) { Require(fprintf_nid_postfix(stream, "%s", "AB") == 2, "fprintf after ungetc on a new stream"); },
         }) {
        for (const bool append : {false, true}) {
            for (const bool readBack : {false, true}) {
                for (const int buffering : {-1, 0, 2}) {
                    auto* stream = fopen_nid_postfix(path.c_str(), "wb");
                    Require(stream != nullptr && fputs_nid_postfix("0123456789", stream) >= 0 && fclose_nid_postfix(stream) == 0);
                    std::array<char, 512> buffer{};
                    stream = fopen_nid_postfix(path.c_str(), append ? "a+b" : "r+b");
                    Require(stream != nullptr);
                    if (buffering >= 0) Require(setvbuf_nid_postfix(stream, buffering == 0 ? buffer.data() : nullptr, buffering, buffering == 0 ? buffer.size() : 0) == 0, "setvbuf before ungetc on a new stream");
                    Require(ungetc_nid_postfix('Z', stream) == 'Z', "ungetc before a write on a new stream");
                    if (readBack) Require(fgetc_nid_postfix(stream) == 'Z', "fgetc of a byte pushed back on a new stream");
                    write(stream);
                    Require(fclose_nid_postfix(stream) == 0, "fclose after ungetc and a write on a new stream");
                    std::array<char, 16> contents{};
                    stream = fopen_nid_postfix(path.c_str(), "rb");
                    Require(stream != nullptr);
                    fread_nid_postfix(contents.data(), 1, contents.size() - 1, stream);
                    Require(fclose_nid_postfix(stream) == 0);
                    Require(std::strcmp(contents.data(), append ? "0123456789AB" : "AB23456789") == 0, "a write after ungetc on a new stream left other contents");
                }
            }
        }
    }
    Require(std::remove(path.c_str()) == 0);
}

static void CheckBufferingChangesAfterPushback(const std::string& base) {
    const std::string path = base + ".rebuffered";
    using Access = void (*)(FileStream*);
    const auto check = [&path](const char* expected, int mode, bool guestBuffer, Access before, Access after) {
        auto* stream = fopen_nid_postfix(path.c_str(), "wb");
        Require(stream != nullptr && fputs_nid_postfix("0123456789", stream) >= 0 && fclose_nid_postfix(stream) == 0);
        std::array<char, 512> buffer{};
        stream = fopen_nid_postfix(path.c_str(), "r+b");
        Require(stream != nullptr);
        before(stream);
        Require(setvbuf_nid_postfix(stream, guestBuffer ? buffer.data() : nullptr, mode, mode == 2 ? 0 : buffer.size()) == 0, "setvbuf after ungetc");
        after(stream);
        Require(fclose_nid_postfix(stream) == 0, "fclose after ungetc and setvbuf");
        std::array<char, 16> contents{};
        stream = fopen_nid_postfix(path.c_str(), "rb");
        Require(stream != nullptr);
        fread_nid_postfix(contents.data(), 1, contents.size() - 1, stream);
        Require(fclose_nid_postfix(stream) == 0);
        Require(std::strcmp(contents.data(), expected) == 0, "ungetc and setvbuf left other contents");
    };
    const Access pushBack = [](FileStream* stream) { Require(ungetc_nid_postfix('Z', stream) == 'Z', "ungetc before setvbuf"); };
    const Access readBack = [](FileStream* stream) { Require(ungetc_nid_postfix('Z', stream) == 'Z' && fgetc_nid_postfix(stream) == 'Z', "ungetc and fgetc before setvbuf"); };
    const Access replace = [](FileStream* stream) { Require(fgetc_nid_postfix(stream) == '0' && ungetc_nid_postfix('Z', stream) == 'Z', "fgetc and ungetc before setvbuf"); };
#ifdef __GLIBC__
    const Access same = [](FileStream* stream) { Require(fgetc_nid_postfix(stream) == '0' && fgetc_nid_postfix(stream) == '1' && ungetc_nid_postfix('1', stream) == '1', "ungetc of the byte just read"); };
    const Access sameAndOther = [](FileStream* stream) {
        Require(fgetc_nid_postfix(stream) == '0' && fgetc_nid_postfix(stream) == '1', "fgetc before two pushbacks");
        Require(ungetc_nid_postfix('1', stream) == '1' && ungetc_nid_postfix('Z', stream) == 'Z', "ungetc of the byte just read and another");
    };
    const Access next = [](FileStream* stream) { Require(ftell_nid_postfix(stream) == 2 && fgetc_nid_postfix(stream) == '2', "setvbuf kept a pushed-back byte that matched the file"); };
#endif
    const Access none = [](FileStream*) {};
    const Access read = [](FileStream* stream) { Require(fgetc_nid_postfix(stream) == '0', "setvbuf kept a pushed-back byte"); };
    const Access purge = [](FileStream* stream) { Require(fpurge_nid_postfix(stream) == 0 && fgetc_nid_postfix(stream) == '0', "fpurge restored a byte setvbuf discarded"); };
    const Access write = [](FileStream* stream) { Require(fputs_nid_postfix("AB", stream) >= 0, "fputs after ungetc and setvbuf"); };
    for (const int mode : {0, 1, 2}) {
        for (const bool guestBuffer : {false, true}) {
            for (const Access before : {pushBack, readBack}) {
                check("0123456789", mode, guestBuffer, before, none);
                check("0123456789", mode, guestBuffer, before, read);
                check("0123456789", mode, guestBuffer, before, purge);
                check("AB23456789", mode, guestBuffer, before, write);
            }
            check("0123456789", mode, guestBuffer, replace, none);
#ifdef __GLIBC__
            check("0123456789", mode, guestBuffer, same, next);
            check("0123456789", mode, guestBuffer, sameAndOther, next);
#endif
        }
    }
    for (const int mode : {0, 1, 2}) {
        auto* stream = fopen_nid_postfix(path.c_str(), "wb");
        Require(stream != nullptr && fputs_nid_postfix("\xf0\x9f\x98\x80" "AB", stream) >= 0 && fclose_nid_postfix(stream) == 0);
        stream = fopen_nid_postfix(path.c_str(), "rb");
        Require(stream != nullptr && fgetwc_nid_postfix(stream) == 0xd83d && ungetwc_nid_postfix(u'x', stream) == u'x', "ungetwc between two surrogates");
        Require(setvbuf_nid_postfix(stream, nullptr, mode, mode == 2 ? 0 : 512) == 0 && fgetwc_nid_postfix(stream) == 0xde00, "setvbuf lost the order of a surrogate pair");
        Require(fclose_nid_postfix(stream) == 0);
    }
    Require(std::remove(path.c_str()) == 0);
}

static void CheckUnbufferedStreamReadsAfterWrites(const std::string& base) {
    const std::string path = base + ".unbuffered";
    using Access = void (*)(FileStream*);
    for (const Access write : {
             +[](FileStream* stream) { Require(fwrite_nid_postfix("AB", 1, 2, stream) == 2, "fwrite on an unbuffered r+ stream"); },
             +[](FileStream* stream) { Require(fputs_nid_postfix("AB", stream) >= 0, "fputs on an unbuffered r+ stream"); },
             +[](FileStream* stream) { Require(fputc_nid_postfix('A', stream) == 'A' && fputc_nid_postfix('B', stream) == 'B', "fputc on an unbuffered r+ stream"); },
             +[](FileStream* stream) { Require(putc_unlocked_nid_postfix('A', stream) == 'A' && putc_unlocked_nid_postfix('B', stream) == 'B', "putc_unlocked on an unbuffered r+ stream"); },
             +[](FileStream* stream) { Require(fprintf_nid_postfix(stream, "%s", "AB") == 2, "fprintf on an unbuffered r+ stream"); },
             +[](FileStream* stream) { Require(fputwc_nid_postfix(u'A', stream) == u'A' && fputwc_nid_postfix(u'B', stream) == u'B', "fputwc on an unbuffered r+ stream"); },
             +[](FileStream* stream) {
                 Require(fputc_nid_postfix('A', stream) == 'A' && fputc_nid_postfix('B', stream) == 'B' && fflush_nid_postfix(stream) == 0, "fputc and fflush on an unbuffered r+ stream");
             },
         }) {
        for (const Access read : {
                 +[](FileStream* stream) { Require(fgetc_nid_postfix(stream) == '2', "fgetc after a write on an unbuffered r+ stream"); },
                 +[](FileStream* stream) { Require(getc_unlocked_nid_postfix(stream) == '2', "getc_unlocked after a write on an unbuffered r+ stream"); },
                 +[](FileStream* stream) {
                     char byte = 0;
                     Require(fread_nid_postfix(&byte, 1, 1, stream) == 1 && byte == '2', "fread after a write on an unbuffered r+ stream");
                 },
                 +[](FileStream* stream) {
                     Require(ungetc_nid_postfix('Z', stream) == 'Z' && fgetc_nid_postfix(stream) == 'Z' && fgetc_nid_postfix(stream) == '2', "ungetc after a write on an unbuffered r+ stream");
                 },
             }) {
            auto* stream = fopen_nid_postfix(path.c_str(), "wb");
            Require(stream != nullptr && fputs_nid_postfix("0123456789", stream) >= 0 && fclose_nid_postfix(stream) == 0);
            stream = fopen_nid_postfix(path.c_str(), "r+b");
            Require(stream != nullptr && setvbuf_nid_postfix(stream, nullptr, 2, 0) == 0, "setvbuf to unbuffered on an r+ stream");
            write(stream);
            read(stream);
            Require(ferror_nid_postfix(stream) == 0 && ftell_nid_postfix(stream) == 3, "Read after write on an unbuffered r+ stream set the error indicator or moved elsewhere");
            Require(fclose_nid_postfix(stream) == 0);
            Require(ReadWhole(path) == "AB23456789", "Read after write on an unbuffered r+ stream changed the file");
        }
    }
    Require(std::remove(path.c_str()) == 0);
}

template<typename TAccess>
static void CheckWriteAfterRead(const std::string& path, const char* mode, const char* expected, TAccess access) {
    auto* stream = fopen_nid_postfix(path.c_str(), "wb");
    Require(stream != nullptr && fputs_nid_postfix("0123456789", stream) >= 0 && fclose_nid_postfix(stream) == 0, "Creating the written file");
    stream = fopen_nid_postfix(path.c_str(), mode);
    Require(stream != nullptr, "fopen of the written file");
    access(stream);
    Require(fclose_nid_postfix(stream) == 0, "fclose after a write after read");
    Require(ReadWhole(path) == expected, "Write after read wrote other bytes");
}

static void CheckReadsOnWriteOnlyStreams(const std::string& path) {
    for (const char* mode : {"wb", "ab"}) {
        auto* stream = fopen_nid_postfix(path.c_str(), mode);
        Require(stream != nullptr && fwrite_nid_postfix("abc", 1, 3, stream) == 3, "fwrite on a write-only stream");
        const auto untouched = [stream](auto read, const char* message) {
            errno = 77;
            Require(read() && errno == 77 && ferror_nid_postfix(stream) != 0, message);
            clearerr_nid_postfix(stream);
            Require(ferror_nid_postfix(stream) == 0, "clearerr after a write-only read");
        };
        std::array<char, 4> buffer{};
        std::array<char16_t, 4> wide{};
        int value = 0;
        untouched([&] { return fread_nid_postfix(buffer.data(), 1, buffer.size(), stream) == 0; }, "fread on a write-only stream");
        untouched([&] { return fgetc_nid_postfix(stream) == EOF; }, "fgetc on a write-only stream");
        untouched([&] { return getc_nid_postfix(stream) == EOF; }, "getc on a write-only stream");
        untouched([&] { return getc_unlocked_nid_postfix(stream) == EOF; }, "getc_unlocked on a write-only stream");
        untouched([&] { return fgets_nid_postfix(buffer.data(), static_cast<int>(buffer.size()), stream) == nullptr; }, "fgets on a write-only stream");
        untouched([&] { return fscanf_nid_postfix(stream, "%d", &value) == EOF; }, "fscanf on a write-only stream");
        untouched([&] { return ScanList(stream, "%d", &value) == EOF; }, "vfscanf on a write-only stream");
        untouched([&] { return fgetwc_nid_postfix(stream) == -1; }, "fgetwc on a write-only stream");
        untouched([&] { return fgetws_nid_postfix(wide.data(), static_cast<int>(wide.size()), stream) == nullptr; }, "fgetws on a write-only stream");
        untouched([&] { return fwscanf_nid_postfix(stream, u"%d", &value) == EOF; }, "fwscanf on a write-only stream");
        errno = 0;
        Require(ungetc_nid_postfix('q', stream) == EOF && errno == 0 && ferror_nid_postfix(stream) == 0, "ungetc on a write-only stream");
        Require(ungetwc_nid_postfix(L'q', stream) == -1 && errno == 0 && ferror_nid_postfix(stream) == 0, "ungetwc on a write-only stream");
        Require(fclose_nid_postfix(stream) == 0, "fclose after reads on a write-only stream");
        Require(ReadWhole(path) == "abc", "Reads on a write-only stream changed the file");
        Require(std::remove(path.c_str()) == 0);
    }
}

static void CheckStreamWritesAfterReads(const std::string& base) {
    CheckCharacterScanLengths();
    CheckStreamScansetReadsNul();
    const std::string path = base + ".written";
    constexpr char appended[] = "0123456789XY";
    constexpr char afterReadAhead[] = "0123456789XY";
    constexpr char afterPushBack[] = "0123456789XY";
    using Write = void (*)(FileStream*);
    for (const Write write : {
             +[](FileStream* stream) { Require(fwrite_nid_postfix("XY", 1, 2, stream) == 2, "fwrite after fgetc on an update stream"); },
             +[](FileStream* stream) { Require(fputs_nid_postfix("XY", stream) >= 0, "fputs after fgetc on an update stream"); },
             +[](FileStream* stream) { Require(fputc_nid_postfix('X', stream) == 'X' && fputc_nid_postfix('Y', stream) == 'Y', "fputc after fgetc on an update stream"); },
             +[](FileStream* stream) { Require(putc_unlocked_nid_postfix('X', stream) == 'X' && putc_unlocked_nid_postfix('Y', stream) == 'Y', "putc_unlocked after fgetc on an update stream"); },
             +[](FileStream* stream) { Require(fprintf_nid_postfix(stream, "%s", "XY") == 2, "fprintf after fgetc on an update stream"); },
             +[](FileStream* stream) { Require(fprintf_s_nid_postfix(stream, "%s", "XY") == 2, "fprintf_s after fgetc on an update stream"); },
             +[](FileStream* stream) { Require(fputwc_nid_postfix(u'X', stream) == u'X' && fputwc_nid_postfix(u'Y', stream) == u'Y', "fputwc after fgetc on an update stream"); },
             +[](FileStream* stream) { Require(fputws_nid_postfix(u"XY", stream) >= 0, "fputws after fgetc on an update stream"); },
             +[](FileStream* stream) { Require(fwprintf_nid_postfix(stream, u"XY") == 2, "fwprintf after fgetc on an update stream"); },
         }) {
        for (const char* mode : {"r+b", "a+b"}) {
            CheckWriteAfterRead(path, mode, std::string_view(mode) == "a+b" ? appended : afterReadAhead, [write](FileStream* stream) {
                Require(fseek_nid_postfix(stream, 0, SEEK_SET) == 0 && fgetc_nid_postfix(stream) == '0', "fgetc on an update stream");
                write(stream);
                Require(ferror_nid_postfix(stream) == 0, "Write after fgetc on an update stream set the error indicator");
            });
        }
        CheckWriteAfterRead(path, "r+b", "0XY3456789", [write](FileStream* stream) {
            Require(setvbuf_nid_postfix(stream, nullptr, 2, 0) == 0 && fgetc_nid_postfix(stream) == '0', "fgetc on an unbuffered update stream");
            write(stream);
            Require(ferror_nid_postfix(stream) == 0, "Write after fgetc on an unbuffered update stream set the error indicator");
        });
        CheckWriteAfterRead(path, "r+b", appended, [write](FileStream* stream) {
            std::array<char, 16> buffer{};
            Require(fread_nid_postfix(buffer.data(), 1, buffer.size(), stream) == 10 && feof_nid_postfix(stream) != 0, "fread to the end of an update stream");
            write(stream);
            Require(feof_nid_postfix(stream) == 0 && ferror_nid_postfix(stream) == 0, "Write at the end of an update stream kept the end-of-file indicator");
        });
    }
    CheckWriteAfterRead(path, "r+b", "012XY56789", [](FileStream* stream) {
        std::array<char, 3> buffer{};
        Require(setvbuf_nid_postfix(stream, nullptr, 2, 0) == 0 && fread_nid_postfix(buffer.data(), 1, buffer.size(), stream) == buffer.size(), "fread on an unbuffered update stream");
        Require(fputs_nid_postfix("XY", stream) >= 0 && ferror_nid_postfix(stream) == 0, "fputs after fread on an unbuffered update stream");
    });
    CheckWriteAfterRead(path, "r+b", appended, [](FileStream* stream) {
        std::array<char, 10> buffer{};
        Require(fread_nid_postfix(buffer.data(), 1, buffer.size(), stream) == buffer.size() && feof_nid_postfix(stream) == 0, "fread of every byte of an r+ stream");
        Require(fwrite_nid_postfix("XY", 1, 2, stream) == 2 && ferror_nid_postfix(stream) == 0, "fwrite after reading every byte of an r+ stream");
    });
    CheckWriteAfterRead(path, "r+b", afterReadAhead, [](FileStream* stream) {
        Require(fgetc_nid_postfix(stream) == '0' && fflush_nid_postfix(stream) == 0, "fflush after fgetc on an r+ stream");
        Require(fputs_nid_postfix("XY", stream) >= 0 && ferror_nid_postfix(stream) == 0, "fputs after fgetc and fflush on an r+ stream");
    });
    CheckWriteAfterRead(path, "r+b", afterPushBack, [](FileStream* stream) {
        Require(fgetc_nid_postfix(stream) == '0' && ungetc_nid_postfix('Z', stream) == 'Z', "ungetc after fgetc on an r+ stream");
        Require(fputs_nid_postfix("XY", stream) >= 0 && ferror_nid_postfix(stream) == 0, "fputs after ungetc on an r+ stream");
    });
    CheckWriteAfterRead(path, "r+b", "0XY3456789", [](FileStream* stream) {
        Require(fgetc_nid_postfix(stream) == '0' && fseek_nid_postfix(stream, 0, SEEK_CUR) == 0, "fseek SEEK_CUR after fgetc on an r+ stream");
        Require(fputs_nid_postfix("XY", stream) >= 0 && ferror_nid_postfix(stream) == 0, "fputs after fgetc and fseek SEEK_CUR on an r+ stream");
    });
    CheckWriteAfterRead(path, "r+b", "01XY456789", [](FileStream* stream) {
        Require(fgetc_nid_postfix(stream) == '0' && fseek_nid_postfix(stream, 2, SEEK_SET) == 0, "fseek SEEK_SET inside read buffer on an r+ stream");
        Require(fputs_nid_postfix("XY", stream) >= 0 && ferror_nid_postfix(stream) == 0, "fputs after fseek SEEK_SET inside read buffer on an r+ stream");
    });
    CheckWriteAfterRead(path, "r+b", afterReadAhead, [](FileStream* stream) {
        Require(fgetc_nid_postfix(stream) == '0' && fseek_nid_postfix(stream, 2, SEEK_SET) == 0 && fgetc_nid_postfix(stream) == '2', "fgetc after fseek SEEK_SET inside read buffer on an r+ stream");
        Require(fputs_nid_postfix("XY", stream) >= 0 && ferror_nid_postfix(stream) == 0, "fputs after positioned fgetc on an r+ stream");
    });
    CheckWriteAfterRead(path, "r+b", "01XY456789", [](FileStream* stream) {
        Require(fgetc_nid_postfix(stream) == '0' && fseek_nid_postfix(stream, 2, SEEK_SET) == 0, "fgetc before empty fprintf on an r+ stream");
        Require(fprintf_nid_postfix(stream, "%s", "") == 0 && ferror_nid_postfix(stream) == 0, "empty fprintf after fseek on an r+ stream");
        Require(fputs_nid_postfix("XY", stream) >= 0 && ferror_nid_postfix(stream) == 0, "fputs after empty fprintf on an r+ stream");
    });
    CheckWriteAfterRead(path, "r+b", "01XY456789", [](FileStream* stream) {
        Require(fgetc_nid_postfix(stream) == '0' && fseek_nid_postfix(stream, 2, SEEK_SET) == 0, "fgetc before empty fprintf_s on an r+ stream");
        Require(fprintf_s_nid_postfix(stream, "%s", "") == 0 && ferror_nid_postfix(stream) == 0, "empty fprintf_s after fseek on an r+ stream");
        Require(fputs_nid_postfix("XY", stream) >= 0 && ferror_nid_postfix(stream) == 0, "fputs after empty fprintf_s on an r+ stream");
    });
    CheckWriteAfterRead(path, "r+b", "01XY456789", [](FileStream* stream) {
        Require(fgetc_nid_postfix(stream) == '0' && fseek_nid_postfix(stream, 2, SEEK_SET) == 0, "fgetc before empty fwprintf on an r+ stream");
        Require(fwprintf_nid_postfix(stream, u"") == 0 && ferror_nid_postfix(stream) == 0, "empty fwprintf after fseek on an r+ stream");
        Require(fputws_nid_postfix(u"XY", stream) >= 0 && ferror_nid_postfix(stream) == 0, "fputws after empty fwprintf on an r+ stream");
    });
    CheckWriteAfterRead(path, "r+b", "01XY456789", [](FileStream* stream) {
        Require(fgetc_nid_postfix(stream) == '0' && fseek_nid_postfix(stream, 2, SEEK_SET) == 0, "fgetc before empty fwprintf_s on an r+ stream");
        Require(fwprintf_s_nid_postfix(stream, u"") == 0 && ferror_nid_postfix(stream) == 0, "empty fwprintf_s after fseek on an r+ stream");
        Require(fputws_nid_postfix(u"XY", stream) >= 0 && ferror_nid_postfix(stream) == 0, "fputws after empty fwprintf_s on an r+ stream");
    });
    CheckWriteAfterRead(path, "r+b", "XY23456789", [](FileStream* stream) {
        Require(fgetc_nid_postfix(stream) == '0' && ungetc_nid_postfix('Z', stream) == 'Z' && fseek_nid_postfix(stream, 0, SEEK_CUR) == 0, "fseek SEEK_CUR after ungetc on an r+ stream");
        Require(fputs_nid_postfix("XY", stream) >= 0 && ferror_nid_postfix(stream) == 0, "fputs after ungetc and fseek SEEK_CUR on an r+ stream");
    });
    CheckWriteAfterRead(path, "rb", "0123456789", [](FileStream* stream) {
        Require(fgetc_nid_postfix(stream) == '0', "fgetc on a read-only stream");
        const auto untouched = [stream](auto write, const char* message) {
            errno = 77;
            Require(write() && errno == 77 && ferror_nid_postfix(stream) != 0, message);
            clearerr_nid_postfix(stream);
        };
        untouched([&] { return fputc_nid_postfix('X', stream) == EOF; }, "fputc after fgetc on a read-only stream");
        untouched([&] { return putc_nid_postfix('X', stream) == EOF; }, "putc after fgetc on a read-only stream");
        untouched([&] { return putc_unlocked_nid_postfix('X', stream) == EOF; }, "putc_unlocked after fgetc on a read-only stream");
        untouched([&] { return fputs_nid_postfix("XY", stream) == EOF; }, "fputs after fgetc on a read-only stream");
        untouched([&] { return fwrite_nid_postfix("XY", 1, 2, stream) == 0; }, "fwrite after fgetc on a read-only stream");
        untouched([&] { return fprintf_nid_postfix(stream, "%s", "XY") == -1; }, "fprintf after fgetc on a read-only stream");
        untouched([&] { return fputwc_nid_postfix(u'X', stream) == -1; }, "fputwc after fgetc on a read-only stream");
        untouched([&] { return fputws_nid_postfix(u"XY", stream) == -1; }, "fputws after fgetc on a read-only stream");
        untouched([&] { return fwprintf_nid_postfix(stream, u"%d", 5) == -1; }, "fwprintf after fgetc on a read-only stream");
    });
    CheckReadsOnWriteOnlyStreams(base + ".write-only");
    Require(std::remove(path.c_str()) == 0);
}

static int FreopenAliasesChild([[maybe_unused]] const std::string& base) {
    std::promise<void> finished;
    std::thread watchdog([done = finished.get_future()] {
        if (done.wait_for(std::chrono::seconds(5)) == std::future_status::ready) return;
#ifdef _WIN32
        ::TerminateProcess(::GetCurrentProcess(), 116);
#else
        ::_exit(116);
#endif
    });
    watchdog.detach();
#ifdef _WIN32
    const std::string target = base + ".freopen.aliases";
    static std::FILE* replacement = nullptr;
    replacement = std::fopen(target.c_str(), "w+b");
    if (!replacement) return 110;
    FileStream source(std::tmpfile());
    FileStream alias(source.GetHandle());
    std::FILE* const original = source.GetHandle();
    alias.SetError();
    flockfile_nid_postfix(&source);
    const bool reopened = source.Reopen(target, "w+b", [](const std::filesystem::path&, const std::string&) {
        return ::_dup(::_fileno(replacement));
    });
    const bool sameNative = reopened && source.RawHandle_nid_no_patch() == original;
    const bool aliasesMatch = reopened && alias.RawHandle_nid_no_patch() == source.RawHandle_nid_no_patch()
        && alias.GuestState().flags == source.GuestState().flags;
    if (!sameNative || !aliasesMatch) ::TerminateProcess(::GetCurrentProcess(), 111);
    auto writing = std::async(std::launch::async, [&] { return fputc_nid_postfix('R', &alias); });
    if (writing.wait_for(std::chrono::milliseconds(100)) != std::future_status::timeout)
        ::TerminateProcess(::GetCurrentProcess(), 113);
    funlockfile_nid_postfix(&source);
    if (writing.wait_for(std::chrono::seconds(2)) != std::future_status::ready)
        ::TerminateProcess(::GetCurrentProcess(), 114);
    const int written = writing.get();
    if (replacement) { std::fclose(replacement); replacement = nullptr; }
    if (source.IsOpen()) source.Close();
    std::FILE* const readback = std::fopen(target.c_str(), "rb");
    const bool preservedWrite = readback && std::fgetc(readback) == 'R';
    if (readback) std::fclose(readback);
    std::remove(target.c_str());
    if (written != 'R' || !preservedWrite) return 115;
#endif
    FileStream failing(std::tmpfile());
    FileStream failedAlias(failing.GetHandle());
    const bool unexpectedlyOpened = failing.Reopen(std::filesystem::current_path(), "wb");
    const bool bothClosed = !failing.IsOpen() && !failedAlias.IsOpen();
    if (unexpectedlyOpened) failing.Close();
    failedAlias.Detach();
    finished.set_value();
    return !unexpectedlyOpened && bothClosed ? 0 : 112;
}

template <typename Operation>
static int LockedOperationAfterDetachChild(Operation operation) {
    std::promise<void> finished;
    std::thread watchdog([done = finished.get_future()] {
        if (done.wait_for(std::chrono::seconds(5)) == std::future_status::ready) return;
#ifdef _WIN32
        ::TerminateProcess(::GetCurrentProcess(), 136);
#else
        ::_exit(136);
#endif
    });
    watchdog.detach();
    std::FILE* const native = std::tmpfile();
    if (!native) return 130;
    FileStream stream(native);
#ifdef _WIN32
    ::_lock_file(native);
#else
    ::flockfile(native);
#endif
    std::promise<void> entered;
    auto switching = std::async(std::launch::async, [&] {
        entered.set_value();
        try {
            operation(stream);
            return 1;
        } catch (const std::runtime_error&) {
            return 2;
        }
    });
    entered.get_future().wait();
    if (switching.wait_for(std::chrono::milliseconds(100)) != std::future_status::timeout) return 131;
    stream.Detach();
#ifdef _WIN32
    ::_unlock_file(native);
#else
    ::funlockfile(native);
#endif
    if (switching.wait_for(std::chrono::seconds(2)) != std::future_status::ready) return 132;
    if (switching.get() != 2) return 133;
    auto relocking = std::async(std::launch::async, [native] {
#ifdef _WIN32
        ::_lock_file(native);
        ::_unlock_file(native);
#else
        ::flockfile(native);
        ::funlockfile(native);
#endif
    });
    if (relocking.wait_for(std::chrono::seconds(2)) != std::future_status::ready) {
#ifdef _WIN32
        ::TerminateProcess(::GetCurrentProcess(), 134);
#else
        ::_exit(134);
#endif
    }
    relocking.get();
    std::fclose(native);
    finished.set_value();
    return 0;
}

static int SwitchModeAfterDetachChild() {
    return LockedOperationAfterDetachChild([](FileStream& stream) { stream.SwitchToWriting(); });
}

#ifdef _WIN32
static int PushBackAfterDetachChild() {
    return LockedOperationAfterDetachChild([](FileStream& stream) { stream.PushBack('x'); });
}
#endif

static int FreopenStandardOwnerChild(const std::string& base) {
    const std::string target = base + ".freopen.standard-owner";
    std::promise<void> finished;
    std::thread watchdog([done = finished.get_future()] {
        if (done.wait_for(std::chrono::seconds(5)) == std::future_status::ready) return;
#ifdef _WIN32
        ::TerminateProcess(::GetCurrentProcess(), 125);
#else
        ::_exit(125);
#endif
    });
    watchdog.detach();
    FileStream* const stream = __stderrp_nid_postfix;
    flockfile_nid_postfix(stream);
    std::promise<void> entered;
    auto closing = std::async(std::launch::async, [&] {
        entered.set_value();
        fcloseall_nid_postfix();
    });
    entered.get_future().wait();
    if (closing.wait_for(std::chrono::milliseconds(100)) != std::future_status::timeout) return 120;
    if (freopen_nid_postfix(target.c_str(), "wb", stream) != stream) return 121;
    if (fputc_nid_postfix('S', stream) != 'S') return 122;
    funlockfile_nid_postfix(stream);
    if (closing.wait_for(std::chrono::seconds(2)) != std::future_status::ready) return 123;
    closing.get();
    std::FILE* const check = std::fopen(target.c_str(), "rb");
    const bool written = check && std::fgetc(check) == 'S';
    if (check) std::fclose(check);
    std::remove(target.c_str());
    finished.set_value();
    return written ? 0 : 124;
}

static int FcloseallChild(const std::string& base) {
    const std::string serialPath = base + ".fcloseall.serial";
    FileStream* serial = fopen_nid_postfix(serialPath.c_str(), "wb");
    if (!serial) return 60;
#ifdef _WIN32
    const HANDLE serialHandle = reinterpret_cast<HANDLE>(::_get_osfhandle(::_fileno(serial->GetHandle())));
#else
    const int serialHandle = ::fileno(serial->GetHandle());
#endif
    std::promise<void> entered;
    std::promise<int> completed;
    auto completion = completed.get_future();
    std::unique_lock registryLock(FileStream::RegistryMutex_nid_no_patch());
    std::thread closer([&] {
        entered.set_value();
        completed.set_value(fclose_nid_postfix(serial));
    });
    entered.get_future().wait();
    const bool closedEarly = completion.wait_for(std::chrono::milliseconds(100)) == std::future_status::ready;
#ifdef _WIN32
    DWORD handleFlags = 0;
    const bool stillOpen = ::GetHandleInformation(serialHandle, &handleFlags) != 0;
#else
    const bool stillOpen = ::fcntl(serialHandle, F_GETFD) != -1;
#endif
    registryLock.unlock();
    closer.join();
    const int closeResult = completion.get();
    std::remove(serialPath.c_str());
    if (closedEarly || !stillOpen || closeResult != 0) return 61;
    const std::string pathFlush = base + ".fcloseall.flush";
    const std::string pathReopen = base + ".fcloseall.reopen";
    const std::string pathReopenSecond = base + ".fcloseall.reopen2";
    const std::string pathSentinel = base + ".fcloseall.sentinel";
    std::remove(pathFlush.c_str());
    std::remove(pathReopen.c_str());
    std::remove(pathReopenSecond.c_str());
    std::remove(pathSentinel.c_str());

    constexpr char payload[] = "fcloseall flush";
    constexpr std::size_t payloadLen = sizeof(payload) - 1;

    FileStream* flushStream = fopen_nid_postfix(pathFlush.c_str(), "wb");
    if (!flushStream) return 10;
    if (fwrite_nid_postfix(payload, 1, payloadLen, flushStream) != payloadLen) return 11;

    FileStream* reopenStream = fopen_nid_postfix(pathReopen.c_str(), "wb");
    if (!reopenStream) return 12;
    reopenStream = freopen_nid_postfix(pathReopenSecond.c_str(), "wb", reopenStream);
    if (!reopenStream) return 13;
    if (fwrite_nid_postfix(payload, 1, payloadLen, reopenStream) != payloadLen) return 14;

#ifdef _WIN32
    const int duplicate = ::_dup(::_fileno(stdout));
#else
    const int duplicate = ::dup(::fileno(stdout));
#endif
    if (duplicate < 0) return 15;
    FileStream* dupStream = fdopen_nid_postfix(duplicate, "w");
    if (!dupStream) return 16;
    if (!dupStream->IsOpen()) return 17;
#ifdef _WIN32
    const HANDLE duplicateHandle = reinterpret_cast<HANDLE>(::_get_osfhandle(duplicate));
#endif

    FileStream closedStatic(std::tmpfile());
    if (closedStatic.Close() != 0) return 18;
    if (closedStatic.IsOpen()) return 19;

    if (!__stdoutp_nid_postfix->IsOpen() || !__stderrp_nid_postfix->IsOpen() || !__stdinp_nid_postfix->IsOpen()) return 20;
    if (!_Stdout_nid_postfix.IsOpen() || !_Stderr_nid_postfix.IsOpen()) return 21;

#ifdef _WIN32
    std::FILE* const sentinelFile = std::fopen(pathSentinel.c_str(), "w");
    if (!sentinelFile) return 25;
    const int sentinelFd = ::_dup(::_fileno(sentinelFile));
    if (sentinelFd < 0) { std::fclose(sentinelFile); return 26; }
    if (::_dup2(sentinelFd, ::_fileno(stderr)) != 0) { ::_close(sentinelFd); std::fclose(sentinelFile); return 27; }
    ::_close(sentinelFd);
    std::fclose(sentinelFile);
#else
    std::FILE* const sentinelFile = std::freopen(pathSentinel.c_str(), "w", stderr);
    if (!sentinelFile) return 25;
#endif

    fcloseall_nid_postfix();

#ifdef _WIN32
    DWORD duplicateFlags = 0;
    if (::GetHandleInformation(duplicateHandle, &duplicateFlags) != 0 || ::GetLastError() != ERROR_INVALID_HANDLE) return 36;
#else
    errno = 0;
    if (::fcntl(duplicate, F_GETFD) != -1 || errno != EBADF) return 36;
#endif
    if (__stdoutp_nid_postfix->IsOpen() || __stderrp_nid_postfix->IsOpen() || __stdinp_nid_postfix->IsOpen()) return 30;
    if (_Stdout_nid_postfix.IsOpen() || _Stderr_nid_postfix.IsOpen()) return 31;
    errno = 0;
    if (fputc_nid_postfix('x', __stdoutp_nid_postfix) != -1 || errno != 0) return 32;
    errno = 0;
    if (fputc_nid_postfix('x', __stderrp_nid_postfix) != -1 || errno != 0) return 33;

    fcloseall_nid_postfix();
    if (__stdoutp_nid_postfix->IsOpen() || __stderrp_nid_postfix->IsOpen()) return 34;
    if (closedStatic.IsOpen()) return 35;

    std::FILE* const flushRead = std::fopen(pathFlush.c_str(), "rb");
    if (!flushRead) return 40;
    char buffer[payloadLen + 1]{};
    const std::size_t read = std::fread(buffer, 1, payloadLen, flushRead);
    std::fclose(flushRead);
    if (read != payloadLen || std::memcmp(buffer, payload, payloadLen) != 0) return 41;

    std::FILE* const reopenRead = std::fopen(pathReopenSecond.c_str(), "rb");
    if (!reopenRead) return 42;
    char reopenBuffer[payloadLen + 1]{};
    const std::size_t reopenReadBytes = std::fread(reopenBuffer, 1, payloadLen, reopenRead);
    std::fclose(reopenRead);
    if (reopenReadBytes != payloadLen || std::memcmp(reopenBuffer, payload, payloadLen) != 0) return 43;
    if (std::filesystem::exists(pathReopen)) {
        std::error_code status;
        if (std::filesystem::file_size(pathReopen, status) != 0) return 44;
    }

#ifdef _WIN32
    std::FILE* const hostErr = HostStandardErrorFile_nid_no_patch();
    if (!hostErr || std::fprintf(hostErr, "sentinel\n") < 0 || std::fflush(hostErr) != 0) return 50;
#else
    if (std::fprintf(stderr, "sentinel\n") < 0 || std::fflush(stderr) != 0) return 50;
#endif

    std::FILE* const sentinelCheck = std::fopen(pathSentinel.c_str(), "rb");
    if (!sentinelCheck) return 51;
    char sentinelBuffer[32]{};
    const std::size_t sentinelRead = std::fread(sentinelBuffer, 1, sizeof(sentinelBuffer) - 1, sentinelCheck);
    std::fclose(sentinelCheck);
    if (sentinelRead < 9 || std::strstr(sentinelBuffer, "sentinel") == nullptr) return 52;

    std::remove(pathFlush.c_str());
    std::remove(pathReopen.c_str());
    std::remove(pathReopenSecond.c_str());
    std::remove(pathSentinel.c_str());
    return 0;
}

static int FcloseallFcloseRaceChild(const std::string& base) {
    const std::string racePath = base + ".fcloseall.race";
    FileStream* raced = fopen_nid_postfix(racePath.c_str(), "wb");
    if (!raced) return 80;
    std::promise<void> finished;
    std::thread watchdog([done = finished.get_future()] {
        if (done.wait_for(std::chrono::seconds(5)) == std::future_status::ready) return;
#ifdef _WIN32
        ::TerminateProcess(::GetCurrentProcess(), 85);
#else
        ::_exit(85);
#endif
    });
    watchdog.detach();
    flockfile_nid_postfix(raced);
    std::promise<void> fcloseEntered;
    std::promise<void> fcloseallEntered;
    std::promise<std::pair<int, int>> fcloseResult;
    std::thread fcloseThread([&] {
        fcloseEntered.set_value();
        const int result = fclose_nid_postfix(raced);
        fcloseResult.set_value({result, errno});
    });
    std::thread fcloseallThread([&] {
        fcloseallEntered.set_value();
        fcloseall_nid_postfix();
    });
    fcloseEntered.get_future().wait();
    fcloseallEntered.get_future().wait();
    auto fcloseFuture = fcloseResult.get_future();
    if (fcloseFuture.wait_for(std::chrono::milliseconds(100)) != std::future_status::timeout) return 81;
    funlockfile_nid_postfix(raced);
    if (fcloseFuture.wait_for(std::chrono::seconds(3)) != std::future_status::ready) return 82;
    fcloseThread.join();
    fcloseallThread.join();
    finished.set_value();
    const auto [closeRc, closeError] = fcloseFuture.get();
    if (closeRc != 0 && !(closeRc == -1 && closeError == 9)) return 83;
    std::remove(racePath.c_str());
    return 0;
}

static int FcloseallReadInProgressChild() {
    int descriptors[2];
#ifdef _WIN32
    if (::_pipe(descriptors, 4096, _O_BINARY) != 0) return 60;
    std::FILE* const native = ::_fdopen(descriptors[0], "rb");
#else
    if (::pipe(descriptors) != 0) return 60;
    std::FILE* const native = ::fdopen(descriptors[0], "rb");
#endif
    if (!native) return 61;
    FileStream* const reading = new FileStream(native, true);
    auto readingLease = AcquireFileStreamLease_nid_no_patch(reading);
    if (!readingLease.Valid()) return 71;
    std::promise<void> finished;
    std::thread watchdog([done = finished.get_future()] {
        if (done.wait_for(std::chrono::seconds(10)) == std::future_status::ready) return;
#ifdef _WIN32
        ::TerminateProcess(::GetCurrentProcess(), 69);
#else
        ::_exit(69);
#endif
    });
    watchdog.detach();
    std::array<char, 4> buffer{};
    auto read = std::async(std::launch::async, [&] { return fread_nid_postfix(buffer.data(), 1, buffer.size(), reading); });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    for (;;) {
        if (ftrylockfile_nid_postfix(reading) != 0) break;
        funlockfile_nid_postfix(reading);
        if (std::chrono::steady_clock::now() > deadline) return 62;
        std::this_thread::yield();
    }
    auto closed = std::async(std::launch::async, [] { fcloseall_nid_postfix(); });
    if (closed.wait_for(std::chrono::milliseconds(200)) != std::future_status::timeout) return 63;
    if (!readingLease.Stream()->IsOpen()) return 64;
    constexpr char payload[] = "data";
#ifdef _WIN32
    if (::_write(descriptors[1], payload, 4) != 4) return 65;
#else
    if (::write(descriptors[1], payload, 4) != 4) return 65;
#endif
    if (read.wait_for(std::chrono::seconds(3)) != std::future_status::ready) return 66;
    if (read.get() != buffer.size() || std::memcmp(buffer.data(), payload, buffer.size()) != 0) return 67;
    if (closed.wait_for(std::chrono::seconds(3)) != std::future_status::ready) return 68;
    closed.get();
    errno = 0;
    if (fread_nid_postfix(buffer.data(), 1, buffer.size(), reading) != 0 || errno != 9) return 70;
#ifdef _WIN32
    ::_close(descriptors[1]);
#else
    ::close(descriptors[1]);
#endif
    finished.set_value();
    return 0;
}

static int FreopenLockChild(const std::string& base) {
    const std::string lockedPath = base + ".freopen.locked";
    const std::string reopenPath = base + ".freopen.target";
    FileStream* locked = fopen_nid_postfix(lockedPath.c_str(), "wb");
    if (!locked) return 90;
    std::promise<void> finished;
    std::thread watchdog([done = finished.get_future()] {
        if (done.wait_for(std::chrono::seconds(5)) == std::future_status::ready) return;
#ifdef _WIN32
        ::TerminateProcess(::GetCurrentProcess(), 95);
#else
        ::_exit(95);
#endif
    });
    watchdog.detach();
    flockfile_nid_postfix(locked);
    std::promise<void> entered;
    auto reopened = std::async(std::launch::async, [&] {
        entered.set_value();
        return freopen_nid_postfix(reopenPath.c_str(), "wb", locked);
    });
    entered.get_future().wait();
    if (reopened.wait_for(std::chrono::milliseconds(100)) != std::future_status::timeout) return 91;
    funlockfile_nid_postfix(locked);
    if (reopened.wait_for(std::chrono::seconds(3)) != std::future_status::ready) return 92;
    FileStream* const result = reopened.get();
    if (!result) return 93;
    if (fclose_nid_postfix(result) != 0) return 94;
    finished.set_value();
    std::remove(lockedPath.c_str());
    std::remove(reopenPath.c_str());
    return 0;
}

static int FcloseallLockChild(const std::string& base) {
    const std::string lockedPath = base + ".fcloseall.locked";
    const std::string otherPath = base + ".fcloseall.other";
    FileStream* locked = fopen_nid_postfix(lockedPath.c_str(), "wb");
    if (!locked) return 70;
    std::promise<void> finished;
    std::thread watchdog([done = finished.get_future()] {
        if (done.wait_for(std::chrono::seconds(5)) == std::future_status::ready) return;
#ifdef _WIN32
        ::TerminateProcess(::GetCurrentProcess(), 75);
#else
        ::_exit(75);
#endif
    });
    watchdog.detach();
    flockfile_nid_postfix(locked);
    std::promise<void> entered;
    auto closer = std::async(std::launch::async, [&] {
        entered.set_value();
        fcloseall_nid_postfix();
    });
    entered.get_future().wait();
    if (closer.wait_for(std::chrono::milliseconds(100)) != std::future_status::timeout) return 71;
    FileStream* other = fopen_nid_postfix(otherPath.c_str(), "wb");
    if (!other) return 72;
    if (fclose_nid_postfix(other) != 0) return 73;
    funlockfile_nid_postfix(locked);
    if (closer.wait_for(std::chrono::seconds(2)) != std::future_status::ready) return 74;
    closer.get();
    finished.set_value();
    std::remove(lockedPath.c_str());
    std::remove(otherPath.c_str());
    return 0;
}

static int OwnerLockedCloseChild(const std::string& base) {
    const std::string closeAllPath = base + ".owner-locked.fcloseall";
    const std::string closePath = base + ".owner-locked.fclose";
    const std::string laterPath = base + ".owner-locked.later";
    std::promise<void> finished;
    std::thread watchdog([done = finished.get_future()] {
        if (done.wait_for(std::chrono::seconds(5)) == std::future_status::ready) return;
#ifdef _WIN32
        ::TerminateProcess(::GetCurrentProcess(), 155);
#else
        ::_exit(155);
#endif
    });
    watchdog.detach();
    FileStream* closedByAll = fopen_nid_postfix(closeAllPath.c_str(), "wb");
    if (!closedByAll) return 150;
    flockfile_nid_postfix(closedByAll);
    flockfile_nid_postfix(closedByAll);
    fcloseall_nid_postfix();
    try {
        funlockfile_nid_postfix(closedByAll);
        funlockfile_nid_postfix(closedByAll);
    } catch (const std::exception&) {
        return 151;
    }
    FileStream* closedDirectly = fopen_nid_postfix(closePath.c_str(), "wb");
    if (!closedDirectly) return 152;
    flockfile_nid_postfix(closedDirectly);
    if (fclose_nid_postfix(closedDirectly) != 0) return 153;
    try {
        funlockfile_nid_postfix(closedDirectly);
    } catch (const std::exception&) {
        return 154;
    }
    auto later = std::async(std::launch::async, [&] {
        int reopened = 0;
        for (int i = 0; i < 8; ++i) {
            FileStream* stream = fopen_nid_postfix(laterPath.c_str(), "wb");
            if (!stream) return false;
            const bool written = fputc_nid_postfix('L', stream) == 'L';
            if (fclose_nid_postfix(stream) != 0 || !written) return false;
            ++reopened;
        }
        return reopened == 8;
    });
    if (later.wait_for(std::chrono::seconds(2)) != std::future_status::ready) return 156;
    if (!later.get()) return 157;
    finished.set_value();
    std::remove(closeAllPath.c_str());
    std::remove(closePath.c_str());
    std::remove(laterPath.c_str());
    return 0;
}

static int ClosedStreamReopenChild(const std::string& base) {
    const std::string path = base + ".closed-reopen";
    const std::string missing = base + ".closed-reopen-missing";
    std::remove(path.c_str());
    std::remove(missing.c_str());
    FileStream stream(std::tmpfile());
    if (stream.Close() != 0 || stream.IsOpen()) return 130;
    errno = 0;
    if (freopen_nid_postfix(nullptr, "wb", &stream) != nullptr || errno != 9) return 131;
    if (freopen_nid_postfix(path.c_str(), "wb", &stream) != &stream) return 132;
    if (fputc_nid_postfix('A', &stream) != 'A') return 133;
    if (fclose_nid_postfix(&stream) != 0 || stream.IsOpen()) return 134;
    errno = 0;
    if (freopen_nid_postfix(nullptr, "wb", &stream) != nullptr || errno != 9) return 135;
    if (freopen_nid_postfix(missing.c_str(), "rb", &stream) != nullptr || stream.IsOpen()) return 136;
    if (freopen_nid_postfix(path.c_str(), "ab", &stream) != &stream) return 137;
    if (fputc_nid_postfix('B', &stream) != 'B') return 138;
    fcloseall_nid_postfix();
    if (stream.IsOpen()) return 139;
    if (freopen_nid_postfix(path.c_str(), "ab", &stream) != &stream) return 140;
    if (fputc_nid_postfix('C', &stream) != 'C') return 141;
#ifdef _WIN32
    const HANDLE native = reinterpret_cast<HANDLE>(::_get_osfhandle(::_fileno(stream.GetHandle())));
#else
    const int native = ::fileno(stream.GetHandle());
#endif
    fcloseall_nid_postfix();
    if (stream.IsOpen()) return 142;
#ifdef _WIN32
    DWORD flags = 0;
    if (::GetHandleInformation(native, &flags) != 0 || ::GetLastError() != ERROR_INVALID_HANDLE) return 143;
#else
    errno = 0;
    if (::fcntl(native, F_GETFD) != -1 || errno != EBADF) return 143;
#endif
    std::FILE* const read = std::fopen(path.c_str(), "rb");
    if (!read) return 144;
    char payload[4]{};
    const bool contents = std::fread(payload, 1, sizeof(payload), read) == 3
        && std::memcmp(payload, "ABC", 3) == 0;
    std::fclose(read);
    std::remove(path.c_str());
    return contents ? 0 : 145;
}

static int FcloseallDescriptorReuseChild(const std::string& base) {
    const std::string target = base + ".fcloseall-descriptor-target";
    struct FileCleanup {
        const std::string& target;
        ~FileCleanup() {
            std::remove(target.c_str());
        }
    } cleanup{target};
    {
        std::ofstream file(target, std::ios::binary | std::ios::trunc);
        if (!file) return 171;
        file << "0123456789";
    }
    const int descriptor = sceKernelOpen("/dev/urandom", SCE_KERNEL_O_RDONLY, 0);
    if (descriptor < 0) return 172;
    if (!File::IsRandomDevice(descriptor)) return 181;
    FileStream* const stream = fdopen_nid_postfix(descriptor, "r");
    if (!stream) {
        sceKernelClose(descriptor);
        return 173;
    }
    FileStream alias(stream->GetHandle());
    fcloseall_nid_postfix();
    if (alias.IsOpen()) return 174;
#ifdef _WIN32
    const bool descriptorClosed = ::_get_osfhandle(descriptor) == -1;
#else
    errno = 0;
    const bool descriptorClosed = ::fcntl(descriptor, F_GETFD) == -1 && errno == EBADF;
#endif
    if (!descriptorClosed) return 184;
#ifdef _WIN32
    const int replacementDescriptor = ::_open(target.c_str(), _O_RDONLY | _O_BINARY);
#else
    const int replacementDescriptor = ::open(target.c_str(), O_RDONLY);
#endif
    if (replacementDescriptor < 0) return 175;
    if (replacementDescriptor != descriptor) {
#ifdef _WIN32
        const int placement = ::_dup2(replacementDescriptor, descriptor);
        const int surplusClose = ::_close(replacementDescriptor);
        if (placement != 0) return 176;
#else
        const int placement = ::dup2(replacementDescriptor, descriptor);
        const int surplusClose = ::close(replacementDescriptor);
        if (placement != descriptor) return 176;
#endif
        if (surplusClose != 0) return 183;
    }
    FileStream* const reopened = fdopen_nid_postfix(descriptor, "r");
    if (!reopened) return 185;
    if (fileno_nid_postfix(reopened) != descriptor) {
        fclose_nid_postfix(reopened);
        return 186;
    }
    const bool staleRandomDevice = File::IsRandomDevice(descriptor);
    std::array<char, 10> contents{};
    if (sceKernelRead(descriptor, contents.data(), contents.size()) != static_cast<std::int64_t>(contents.size())) {
        fclose_nid_postfix(reopened);
        return 178;
    }
    if (fclose_nid_postfix(reopened) != 0) return 179;
    if (staleRandomDevice) return 180;
    return std::string_view(contents.data(), contents.size()) == "0123456789" ? 0 : 182;
}

static int ReopenSnapshotChild(const std::string& base) {
    const std::string path = base + ".reopen-snapshot";
    std::remove(path.c_str());
    FileStream stream(std::tmpfile());
    std::uint64_t cursor = std::numeric_limits<std::uint64_t>::max();
    auto [selected, gate] = PinNextFileStream_nid_no_patch(cursor);
    if (selected != &stream || gate != stream.GatePtr_nid_no_patch()) return 150;
    FileStreamLease_nid_no_patch selection(selected, gate);
    std::lock_guard<std::recursive_mutex> gateLock(*gate);
    const std::uint64_t originalSnapshot = cursor + 1;
    if (!IsFileStreamInSnapshot_nid_no_patch(selected, originalSnapshot)) return 151;
    if (fclose_nid_postfix(&stream) != 0) return 152;
    if (AcquireFileStreamLease_nid_no_patch(&stream).Valid()) return 153;
    auto reopenLease = AcquireFileStreamLease_nid_no_patch(&stream, true);
    if (!reopenLease.Valid() || reopenLease.Gate() != gate) return 154;
    const auto reservation = ReserveFileStreamReopen_nid_no_patch(&stream);
    if (!reservation || *reservation == 0) return 155;
    struct ReservationCleanup {
        std::uint64_t reservation;
        ~ReservationCleanup() { CancelFileStreamReopenReservation_nid_no_patch(reservation); }
    } cleanup{*reservation};
    FileStream intervening(std::tmpfile());
    std::uint64_t interveningCursor = std::numeric_limits<std::uint64_t>::max();
    auto [interveningSelection, interveningGate] = PinNextFileStream_nid_no_patch(interveningCursor);
    if (interveningSelection != &intervening) return 156;
    FileStreamLease_nid_no_patch interveningLease(interveningSelection, interveningGate);
    const std::uint64_t reservedSnapshot = interveningCursor + 1;
    if (IsFileStreamInSnapshot_nid_no_patch(selected, reservedSnapshot)) return 157;
#ifdef _WIN32
    if (!stream.Reopen(std::filesystem::path(path), "wb", [](const std::filesystem::path& filename, const std::string&) {
            return ::_wopen(filename.c_str(), _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY, _S_IREAD | _S_IWRITE);
        })) return 158;
#else
    if (!stream.Reopen(std::filesystem::path(path), "wb",
        [](const std::filesystem::path& filename, const std::string& mode) {
            return std::fopen(filename.string().c_str(), mode.c_str());
        })) return 158;
#endif
    PublishFileStreamReopen_nid_no_patch(&stream, *reservation);
    cleanup.reservation = 0;
    if (IsFileStreamInSnapshot_nid_no_patch(selected, originalSnapshot)) return 159;
    if (IsFileStreamInSnapshot_nid_no_patch(selected, reservedSnapshot)) return 160;
    if (!IsFileStreamInSnapshot_nid_no_patch(selected, std::numeric_limits<std::uint64_t>::max())) return 161;
    if (fputc_nid_postfix('R', &stream) != 'R') return 162;
    fcloseall_nid_postfix();
    if (stream.IsOpen() || intervening.IsOpen()) return 163;
    std::FILE* const read = std::fopen(path.c_str(), "rb");
    const bool contents = read && std::fgetc(read) == 'R';
    if (read) std::fclose(read);
    std::remove(path.c_str());
    return contents ? 0 : 164;
}

static std::atomic<int> g_failingClosingDescriptors{0};

static void* FailFirstClosingDescriptor(int) {
    if (g_failingClosingDescriptors.fetch_sub(1) > 0) throw std::bad_alloc();
    return nullptr;
}

static void EndFailedClosingDescriptor(void*) {}

static bool DescriptorOpen(int descriptor) {
#ifdef _WIN32
    return ::_get_osfhandle(descriptor) != -1;
#else
    return ::fcntl(descriptor, F_GETFD) != -1;
#endif
}

#ifdef _WIN32
static int OpenPlaceholderDirectory(const wchar_t*) {
    return ::_open("NUL", _O_RDONLY | _O_BINARY);
}

static std::atomic<int> g_placeholderDirectory{-1};

static int OpenRecordedPlaceholderDirectory(const wchar_t*) {
    const int descriptor = ::_open("NUL", _O_RDONLY | _O_BINARY);
    g_placeholderDirectory = descriptor;
    return descriptor;
}

static int FailDirectoryOpenNameTooLong(const wchar_t*) {
    errno = ENAMETOOLONG;
    return -1;
}

static void ForgetPlaceholderDirectory(int) {}

static void FailDirectoryDuplicate(int, int) {
    throw std::bad_alloc();
}
#endif

static int FreopenExceptionCleanupChild(const std::string& base) {
    const std::string path = base + ".freopen-exception";
    std::remove(path.c_str());
    FileStream* stream = fopen_nid_postfix(path.c_str(), "wb");
    if (!stream) return 190;
    g_failingClosingDescriptors = 1;
    LibcRegisterClosedDescriptors_nid_no_patch(&FailFirstClosingDescriptor, &EndFailedClosingDescriptor);
    errno = 0;
    FileStream* const failed = freopen_nid_postfix(path.c_str(), "rb", stream);
    const int failedError = errno;
    if (g_failingClosingDescriptors.load() > 0) return 191;
    if (failed != nullptr || failedError != 12) return 192;
    if (AcquireFileStreamLease_nid_no_patch(stream).Valid()) return 193;
    stream = fopen_nid_postfix(path.c_str(), "rb");
    if (!stream) return 198;
    g_failingClosingDescriptors = 1;
    errno = 0;
    FileStream* const deviceFailed = freopen_nid_postfix("/dev/urandom", "r", stream);
    const int deviceError = errno;
    if (g_failingClosingDescriptors.load() > 0) return 199;
    if (deviceFailed != nullptr || deviceError != 12) return 180;
    if (AcquireFileStreamLease_nid_no_patch(stream).Valid()) return 181;
    for (const char* target : {path.c_str(), "/dev/urandom"}) {
        stream = fopen_nid_postfix(path.c_str(), "rb");
        if (!stream) return 182;
        g_failingClosingDescriptors = 1000;
        errno = 0;
        FileStream* const persistent = freopen_nid_postfix(target, "rb", stream);
        const int persistentError = errno;
        g_failingClosingDescriptors = 0;
        if (persistent != nullptr || persistentError != 12) return 183;
        if (!AcquireFileStreamLease_nid_no_patch(stream).Valid() || !stream->IsOpen()) return 184;
#ifdef _WIN32
        const int descriptor = ::_fileno(stream->RawHandle_nid_no_patch());
#else
        const int descriptor = ::fileno(stream->RawHandle_nid_no_patch());
#endif
        if (!DescriptorOpen(descriptor)) return 260;
        if (fclose_nid_postfix(stream) != 0) return 261;
        if (DescriptorOpen(descriptor)) return 262;
    }
#ifdef _WIN32
    const std::string directoryName = base + ".freopen-exception.dir";
    std::error_code removed;
    std::filesystem::remove_all(directoryName, removed);
    if (!std::filesystem::create_directory(directoryName)) return 194;
    stream = fopen_nid_postfix(path.c_str(), "rb");
    if (!stream) return 195;
    LibcRegisterDirectoryStreams_nid_no_patch(&OpenPlaceholderDirectory, &ForgetPlaceholderDirectory, &FailDirectoryDuplicate);
    errno = 0;
    FileStream* const directoryFailed = freopen_nid_postfix(directoryName.c_str(), "rb", stream);
    const int directoryError = errno;
    if (directoryFailed != nullptr || directoryError != 12) return 196;
    if (AcquireFileStreamLease_nid_no_patch(stream).Valid()) return 197;
    stream = fopen_nid_postfix(path.c_str(), "rb");
    if (!stream) return 263;
    LibcRegisterDirectoryStreams_nid_no_patch(&FailDirectoryOpenNameTooLong, &ForgetPlaceholderDirectory, &FailDirectoryDuplicate);
    errno = 0;
    FileStream* const longFailed = freopen_nid_postfix(directoryName.c_str(), "rb", stream);
    const int longError = errno;
    if (longFailed != nullptr || longError != 63) {
        std::cerr << "freopen of a directory whose open fails with ENAMETOOLONG set errno " << longError << '\n';
        return 264;
    }
    errno = 0;
    if (fopen_nid_postfix(directoryName.c_str(), "rb") != nullptr || errno != 63) return 265;
    LibcRegisterDirectoryStreams_nid_no_patch(&OpenRecordedPlaceholderDirectory, &ForgetPlaceholderDirectory, &FailDirectoryDuplicate);
    errno = 0;
    FileStream* const standardFailed = freopen_nid_postfix(directoryName.c_str(), "rb", __stdinp_nid_postfix);
    const int standardError = errno;
    if (standardFailed != nullptr || standardError != 12) return 266;
    if (g_placeholderDirectory < 0) return 267;
    if (DescriptorOpen(g_placeholderDirectory)) return 268;
    std::filesystem::remove(directoryName, removed);
#endif
    std::remove(path.c_str());
    return 0;
}

static int FcloseallClosedHostStandardChild() {
#ifdef _WIN32
    static_cast<void>(::_close(1));
    static_cast<void>(::_close(2));
    if (::_get_osfhandle(1) != -1 || ::_get_osfhandle(2) != -1) return 200;
#else
    static_cast<void>(::close(1));
    static_cast<void>(::close(2));
    errno = 0;
    if (::fcntl(1, F_GETFD) != -1 || ::fcntl(2, F_GETFD) != -1 || errno != EBADF) return 200;
#endif
    try {
        fcloseall_nid_postfix();
    } catch (...) {
        return 201;
    }
    if (__stdoutp_nid_postfix->IsOpen() || __stderrp_nid_postfix->IsOpen() || __stdinp_nid_postfix->IsOpen()) return 202;
    return 0;
}

static int FcloseallExhaustedHostStandardChild(const std::string& base) {
#ifdef _WIN32
    const std::string path = base + ".fcloseall.exhausted";
    FileStream* const stream = fopen_nid_postfix(path.c_str(), "wb");
    if (!stream) return 210;
    auto lease = AcquireFileStreamLease_nid_no_patch(stream);
    if (!lease.Valid()) return 214;
    std::vector<std::FILE*> exhaustedStreams;
    const int streamLimit = ::_getmaxstdio();
    exhaustedStreams.reserve(static_cast<std::size_t>(streamLimit));
    for (int i = 0; i < streamLimit; ++i) {
        std::FILE* extra = std::fopen("NUL", "w");
        if (!extra) break;
        exhaustedStreams.push_back(extra);
    }
    bool threw = false;
    try {
        fcloseall_nid_postfix();
    } catch (...) {
        threw = true;
    }
    for (std::FILE* extra : exhaustedStreams) std::fclose(extra);
    std::remove(path.c_str());
    if (threw) return 211;
    if (lease.Stream()->IsOpen()) return 212;
    if (__stdoutp_nid_postfix->IsOpen() || __stderrp_nid_postfix->IsOpen() || __stdinp_nid_postfix->IsOpen()) return 213;
#else
    static_cast<void>(base);
#endif
    return 0;
}

static int ClosedAliasReopenChild(const std::string& base) {
    const std::string first = base + ".closed-alias.first";
    const std::string second = base + ".closed-alias.second";
    std::FILE* const native = std::tmpfile();
    if (!native) return 220;
    FileStream a(native);
    FileStream b(native);
    fcloseall_nid_postfix();
    if (a.IsOpen() || b.IsOpen()) return 221;
    if (freopen_nid_postfix(first.c_str(), "wb", &a) != &a) return 222;
    if (freopen_nid_postfix(second.c_str(), "wb", &b) != &b) return 223;
    if (a.RawHandle_nid_no_patch() == b.RawHandle_nid_no_patch()) return 224;
    if (fputc_nid_postfix('A', &a) != 'A' || fputc_nid_postfix('B', &b) != 'B') return 225;
    if (fclose_nid_postfix(&a) != 0 || fclose_nid_postfix(&b) != 0) return 226;
    std::FILE* const shared = std::tmpfile();
    if (!shared) return 269;
    FileStream source(shared);
    FileStream closedAlias(shared);
    if (fclose_nid_postfix(&source) != 0 || closedAlias.IsOpen()) return 270;
    const std::string third = base + ".closed-alias.third";
    if (freopen_nid_postfix(third.c_str(), "wb", &source) != &source) return 271;
    const bool joined = closedAlias.IsOpen();
    if (fclose_nid_postfix(&source) != 0) return 272;
    std::remove(third.c_str());
    if (joined) return 273;
    const auto contents = [](const std::string& path) {
        std::FILE* const read = std::fopen(path.c_str(), "rb");
        if (!read) return std::string();
        std::string text;
        for (int character; (character = std::fgetc(read)) != EOF;) text.push_back(static_cast<char>(character));
        std::fclose(read);
        return text;
    };
    const bool separate = contents(first) == "A" && contents(second) == "B";
    std::remove(first.c_str());
    std::remove(second.c_str());
    return separate ? 0 : 227;
}

static int FreopenExhaustedSlotsChild(const std::string& base) {
#ifdef _WIN32
    const std::string source = base + ".exhausted-slots.source";
    const std::string target = base + ".exhausted-slots.target";
    std::FILE* const seed = std::fopen(target.c_str(), "wb");
    if (!seed || std::fputs("kept", seed) < 0 || std::fclose(seed) != 0) return 230;
    FileStream* const stream = fopen_nid_postfix(source.c_str(), "wb");
    if (!stream) return 231;
    const int savedLimit = ::_getmaxstdio();
    if (::_setmaxstdio(64) != 64) return 236;
    std::vector<std::FILE*> fillers;
    for (int i = 0; i < 64; ++i) {
        std::FILE* extra = std::fopen("NUL", "w");
        if (!extra) break;
        fillers.push_back(extra);
    }
    const int duplicate = ::_open("NUL", _O_RDONLY);
    const bool descriptorsLeft = duplicate >= 0;
    if (descriptorsLeft) ::_close(duplicate);
    errno = 0;
    FileStream* const reopened = descriptorsLeft ? freopen_nid_postfix(target.c_str(), "wb", stream) : nullptr;
    const int reopenError = errno;
    const bool wrote = reopened && fputc_nid_postfix('Z', reopened) == 'Z';
    for (std::FILE* extra : fillers) std::fclose(extra);
    ::_setmaxstdio(savedLimit);
    if (!descriptorsLeft) return 232;
    if (reopened != stream) {
        std::cerr << "freopen with a full stream table failed, errno " << reopenError << '\n';
        return 233;
    }
    if (!wrote || fclose_nid_postfix(stream) != 0) return 234;
    std::FILE* const read = std::fopen(target.c_str(), "rb");
    const bool replaced = read && std::fgetc(read) == 'Z' && std::fgetc(read) == EOF;
    if (read) std::fclose(read);
    std::remove(source.c_str());
    std::remove(target.c_str());
    return replaced ? 0 : 235;
#else
    static_cast<void>(base);
    return 0;
#endif
}

static int FreopenFailedLockChild(const std::string& base) {
    std::FILE* const recorded = std::tmpfile();
    if (!recorded) return 243;
    NoteExplicitNativeLock_nid_no_patch(recorded);
    const std::uint32_t suspended = SuspendExplicitNativeLocks_nid_no_patch(recorded);
    NoteExplicitNativeLock_nid_no_patch(recorded);
    DropIdleExplicitNativeLocks_nid_no_patch(recorded);
    const bool kept = ForgetExplicitNativeLock_nid_no_patch(recorded);
    const bool single = !ForgetExplicitNativeLock_nid_no_patch(recorded);
    std::fclose(recorded);
    if (suspended != 1 || !kept || !single) return 244;
#if defined(__GLIBC__)
    unsigned major = 0;
    unsigned minor = 0;
    const bool keepsFailedStream = std::sscanf(::gnu_get_libc_version(), "%u.%u", &major, &minor) == 2
        && (major < 2 || (major == 2 && minor < 41));
    if (!keepsFailedStream) return 0;
    const std::string path = base + ".failed-lock";
    const std::string missing = base + ".failed-lock-missing/output";
    FileStream* const stream = fopen_nid_postfix(path.c_str(), "wb");
    if (!stream) return 240;
    std::FILE* const previous = stream->RawHandle_nid_no_patch();
    flockfile_nid_postfix(stream);
    errno = 0;
    if (freopen_nid_postfix(missing.c_str(), "rb", stream) != nullptr) return 241;
    const int lockedElsewhere = std::async(std::launch::async, [previous] {
        const int result = ::ftrylockfile(previous);
        if (result == 0) ::funlockfile(previous);
        return result;
    }).get();
    funlockfile_nid_postfix(stream);
    std::remove(path.c_str());
    return lockedElsewhere != 0 ? 0 : 242;
#endif
    static_cast<void>(base);
    return 0;
}

static int RunFcloseallChild(const char* self, const char* base, const char* mode = "--fcloseall-child") {
#ifdef _WIN32
    static_cast<void>(self);
    wchar_t executable[32768];
    Require(::GetModuleFileNameW(nullptr, executable, 32768) != 0);
    std::wstring widenedBase;
    for (const char character : std::string_view(base)) widenedBase.push_back(static_cast<wchar_t>(static_cast<unsigned char>(character)));
    std::wstring widenedMode;
    for (const char character : std::string_view(mode)) widenedMode.push_back(static_cast<wchar_t>(static_cast<unsigned char>(character)));
    std::wstring command = std::wstring(L"\"") + executable + L"\" \"" + widenedBase + L"\" " + widenedMode;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    Require(::CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process) != 0);
    ::CloseHandle(process.hThread);
    if (::WaitForSingleObject(process.hProcess, 30000) != WAIT_OBJECT_0) {
        ::TerminateProcess(process.hProcess, 99);
        ::CloseHandle(process.hProcess);
        return 99;
    }
    DWORD code = 99;
    ::GetExitCodeProcess(process.hProcess, &code);
    ::CloseHandle(process.hProcess);
    return static_cast<int>(code);
#else
    const pid_t pid = ::fork();
    if (pid < 0) return 97;
    if (pid == 0) {
        char* const arguments[] = {const_cast<char*>(self), const_cast<char*>(base), const_cast<char*>(mode), nullptr};
        ::execv(self, arguments);
        ::_exit(98);
    }
    int status = 0;
    if (::waitpid(pid, &status, 0) != pid) return 99;
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
#endif
}

static void CheckWideStateAfterAliasReopen(const std::string& base) {
    const std::string path = base + ".wide-reopen";
    std::FILE* replacement = std::fopen(path.c_str(), "wb");
    Require(replacement != nullptr && std::fputs("Q", replacement) >= 0 && std::fclose(replacement) == 0, "Seeding the wide reopen replacement");
    FileStream stream(std::tmpfile());
    FileStream alias(stream.GetHandle());
    Require(fputws_nid_postfix(u"\U0001f600", &stream) == 2, "Seeding supplementary wide input");
    rewind_nid_postfix(&stream);
    Require(getwc_nid_postfix(&stream) == 0xd83d, "Leaving a pending low surrogate on the source");
    rewind_nid_postfix(&alias);
    Require(getwc_nid_postfix(&alias) == 0xd83d, "Leaving a pending low surrogate on the alias");
    Require(freopen_nid_postfix(path.c_str(), "rb", &stream) == &stream, "Reopening a source with pending wide state");
    Require(getwc_nid_postfix(&alias) == u'Q', "Reopen must discard the alias's old low surrogate");
    Require(getwc_nid_postfix(&stream) == -1, "Reopen must discard the source's old low surrogate");
    Require(fclose_nid_postfix(&stream) == 0 && !alias.IsOpen(), "Closing the reopened source must detach its alias");
    Require(std::remove(path.c_str()) == 0, "Removing the wide reopen replacement");
}

static void CheckPushbackStateAfterAliasReopen() {
#ifdef _WIN32
    const std::filesystem::path device("NUL");
#else
    const std::filesystem::path device("/dev/null");
#endif
    FileStream stream(std::tmpfile());
    FileStream alias(stream.GetHandle());
    Require(fputs_nid_postfix("AB", &stream) >= 0, "Seeding the alias pushback file");
    rewind_nid_postfix(&alias);
    Require(alias.IsRegularFile(), "The alias of a temporary file must be a regular file");
    Require(fgetc_nid_postfix(&alias) == 'A', "Reading through the alias");
    Require(ungetc_nid_postfix('Q', &alias) == 'Q' && alias.PushbackLive() && alias.PushedBackBytes() == "Q", "Recording a pushed-back byte on the alias");
    Require(stream.Reopen(device, "rb"), "Reopening the source onto the null device");
    Require(!stream.IsRegularFile(), "The reopened source must not be a regular file");
    Require(!alias.IsRegularFile(), "Reopen must reset the alias's regular-file cache");
    Require(!alias.PushbackLive() && alias.PushedBackBytes().empty(), "Reopen must discard the alias's recorded pushback");
    Require(!stream.PushbackLive() && stream.PushedBackBytes().empty(), "Reopen must leave the source without recorded pushback");
    Require(fclose_nid_postfix(&stream) == 0 && !alias.IsOpen(), "Closing the reopened source must detach its alias");
}

static void CheckAliasPositionedWriteAfterRead(const std::string& base) {
#ifdef __GLIBC__
    const std::string path = base + ".alias-positioned";
    FileStream* stream = fopen_nid_postfix(path.c_str(), "wb");
    Require(stream != nullptr && fputs_nid_postfix("0123456789", stream) >= 0 && fclose_nid_postfix(stream) == 0,
        "Creating the alias positioned-write file");
    stream = fopen_nid_postfix(path.c_str(), "r+b");
    Require(stream != nullptr, "Opening the alias positioned-write file");
    FileStream alias(stream->GetHandle());
    Require(fgetc_nid_postfix(stream) == '0' && fseek_nid_postfix(stream, 2, SEEK_SET) == 0,
        "Reading before a positioned alias write");
    Require(fputs_nid_postfix("XY", &alias) >= 0 && ferror_nid_postfix(stream) == 0,
        "Writing through an alias after a positioned read");
    Require(fclose_nid_postfix(stream) == 0 && !alias.IsOpen(), "Closing a stream after a positioned write through its alias");
    Require(ReadWhole(path) == "01XY456789", "Positioned write through an alias landed at the wrong offset");
    Require(std::remove(path.c_str()) == 0, "Removing the alias positioned-write file");
#else
    static_cast<void>(base);
#endif
}

static void CheckClosedAliasesKeepPositionedWriteAcrossReopen(const std::string& base) {
#ifdef __GLIBC__
    const std::string first = base + ".closed-alias-positioned.first";
    const std::string second = base + ".closed-alias-positioned.second";
    auto seed = [](const std::string& path, const char* text) {
        FileStream* stream = fopen_nid_postfix(path.c_str(), "wb");
        Require(stream != nullptr && fputs_nid_postfix(text, stream) >= 0 && fclose_nid_postfix(stream) == 0,
            "Seeding a closed-alias positioned-write file");
    };
    seed(first, "0123456789");
    seed(second, "abcdefghij");
    std::FILE* const native = std::tmpfile();
    Require(native != nullptr, "Creating a shared native stream for closed aliases");
    FileStream a(native);
    FileStream b(native);
    Require(fclose_nid_postfix(&a) == 0 && !a.IsOpen() && !b.IsOpen(), "Closing the shared stream must detach both aliases");
    Require(freopen_nid_postfix(first.c_str(), "r+b", &a) == &a, "Reopening the first closed alias");
    Require(fgetc_nid_postfix(&a) == '0' && fseek_nid_postfix(&a, 2, SEEK_SET) == 0,
        "Positioning the first reopened alias");
    Require(freopen_nid_postfix(second.c_str(), "r+b", &b) == &b, "Reopening the second closed alias");
    Require(fgetc_nid_postfix(&b) == 'a' && fseek_nid_postfix(&b, 3, SEEK_SET) == 0,
        "Positioning the second reopened alias");
    Require(fputs_nid_postfix("XY", &a) >= 0, "Writing through the first reopened alias");
    Require(fclose_nid_postfix(&a) == 0, "Closing the first reopened alias");
    Require(fputs_nid_postfix("ZW", &b) >= 0, "Writing through the second reopened alias after closing the first");
    Require(fclose_nid_postfix(&b) == 0, "Closing the second reopened alias");
    Require(ReadWhole(first) == "01XY456789", "Reopening a sibling alias moved its positioned write");
    Require(ReadWhole(second) == "abcZWfghij", "Reopening a sibling alias lost its own positioned write");
    Require(std::remove(first.c_str()) == 0 && std::remove(second.c_str()) == 0,
        "Removing the closed-alias positioned-write files");
#else
    static_cast<void>(base);
#endif
}

static void CheckSharedGatePositionedStateRace(const std::string& base) {
#ifdef __GLIBC__
    const std::string first = base + ".positioned-race.first";
    const std::string second = base + ".positioned-race.second";
    auto seed = [](const std::string& path) {
        FileStream* stream = fopen_nid_postfix(path.c_str(), "wb");
        Require(stream != nullptr && fputs_nid_postfix("0123456789abcdef", stream) >= 0 && fclose_nid_postfix(stream) == 0,
            "Seeding a positioned-state race file");
    };
    seed(first);
    seed(second);
    std::FILE* const native = std::tmpfile();
    Require(native != nullptr, "Creating a shared native stream for the positioned-state race");
    FileStream a(native);
    FileStream b(native);
    Require(fclose_nid_postfix(&a) == 0 && !a.IsOpen() && !b.IsOpen(), "Closing the shared stream before the positioned-state race");
    Require(freopen_nid_postfix(first.c_str(), "r+b", &a) == &a, "Reopening the first alias for the positioned-state race");
    Require(freopen_nid_postfix(second.c_str(), "r+b", &b) == &b, "Reopening the second alias for the positioned-state race");
    std::barrier start(2);
    std::array<std::exception_ptr, 2> failures{};
    const auto run = [&](FileStream* stream, std::exception_ptr& failure) {
        start.arrive_and_wait();
        try {
            for (int i = 0; i < 30000; ++i) {
                Require(fseek_nid_postfix(stream, i & 7, SEEK_SET) == 0, "Seeking during the positioned-state race");
                Require(putc_unlocked_nid_postfix('a' + (i & 15), stream) == 'a' + (i & 15),
                    "First unlocked write during the positioned-state race");
                Require(putc_unlocked_nid_postfix('A' + (i & 15), stream) == 'A' + (i & 15),
                    "Second unlocked write during the positioned-state race");
            }
        } catch (...) {
            failure = std::current_exception();
        }
    };
    std::thread firstThread([&] { run(&a, failures[0]); });
    std::thread secondThread([&] { run(&b, failures[1]); });
    firstThread.join();
    secondThread.join();
    for (const auto& failure : failures) {
        if (failure) std::rethrow_exception(failure);
    }
    Require(fclose_nid_postfix(&a) == 0 && fclose_nid_postfix(&b) == 0,
        "Closing the reopened aliases after the positioned-state race");
    Require(std::remove(first.c_str()) == 0 && std::remove(second.c_str()) == 0,
        "Removing the positioned-state race files");
#else
    static_cast<void>(base);
#endif
}

static void CheckAliasSynchronizationSkipsLaterRegistrations() {
    FileStream stream(std::tmpfile());
    FileStream alias(stream.GetHandle());
    const std::uint64_t snapshot = FileStreamRegistrySnapshot_nid_no_patch();
    FileStream later(stream.GetHandle());
    Require(later.GatePtr_nid_no_patch() == stream.GatePtr_nid_no_patch(), "A stream on the same native handle shares its gate");
    stream.SetError();
    const auto flags = stream.GuestState().flags;
    Require(alias.GuestState().flags != flags && later.GuestState().flags != flags, "Only the source carries the error before synchronization");
    SynchronizeFileStreamAliases_nid_no_patch(&stream, stream.RawHandle_nid_no_patch(), snapshot);
    Require(alias.GuestState().flags == flags, "Synchronization must update an alias registered before the snapshot");
    Require(later.GuestState().flags != flags, "Synchronization must leave a stream registered after the snapshot unchanged");
    later.Detach();
    alias.Detach();
    Require(fclose_nid_postfix(&stream) == 0, "Closing the synchronization source");
}

static void CheckZeroSizedTransfers(const std::string& base) {
    const std::string path = base + ".zero";
    auto* stream = fopen_nid_postfix(path.c_str(), "w+b");
    Require(stream != nullptr && fwrite_nid_postfix("abcd", 1, 4, stream) == 4, "Creating the zero-sized transfer file");
    Require(fflush_nid_postfix(stream) == 0 && fseek_nid_postfix(stream, 1, SEEK_SET) == 0, "Positioning the zero-sized transfer file");
    std::array<char, 4> buffer{};
    buffer.fill(0x5a);
    Require(fread_nid_postfix(buffer.data(), 0, buffer.size(), stream) == 0, "fread with size 0 must return 0");
    Require(fread_nid_postfix(buffer.data(), 1, 0, stream) == 0, "fread with count 0 must return 0");
    Require(std::memcmp(buffer.data(), "ZZZZ", buffer.size()) == 0, "fread of nothing changed the buffer");
    Require(ftell_nid_postfix(stream) == 1 && feof_nid_postfix(stream) == 0 && ferror_nid_postfix(stream) == 0, "fread of nothing changed the stream");
    Require(fwrite_nid_postfix("xy", 0, 2, stream) == 0, "fwrite with size 0 must return 0");
    Require(fwrite_nid_postfix("xy", 1, 0, stream) == 0, "fwrite with count 0 must return 0");
    Require(ftell_nid_postfix(stream) == 1 && ferror_nid_postfix(stream) == 0, "fwrite of nothing changed the stream");
    Require(fgetc_nid_postfix(stream) == 'b', "Zero-sized transfers moved the stream");
    Require(fclose_nid_postfix(stream) == 0, "fclose after zero-sized transfers");
    stream = fopen_nid_postfix(path.c_str(), "rb");
    Require(stream != nullptr, "fopen of the zero-sized transfer file for reading");
    Require(fwrite_nid_postfix("xy", 1, 0, stream) == 0 && fwrite_nid_postfix("xy", 0, 1, stream) == 0, "fwrite of nothing on a read-only stream must return 0");
    Require(ferror_nid_postfix(stream) == 0, "fwrite of nothing on a read-only stream set the error indicator");
    Require(fclose_nid_postfix(stream) == 0 && std::remove(path.c_str()) == 0, "Removing the zero-sized transfer file");
}

static void CheckZeroSizedTransfersOnNullStream() {
    std::array<char, 4> buffer{};
    buffer.fill(0x5a);
    errno = 97;
    Require(fread_nid_postfix(buffer.data(), 0, buffer.size(), nullptr) == 0, "fread with size 0 on a null stream must return 0");
    Require(fread_nid_postfix(buffer.data(), 1, 0, nullptr) == 0, "fread with count 0 on a null stream must return 0");
    Require(fread_nid_postfix(nullptr, 0, 0, nullptr) == 0, "fread of nothing into nothing must return 0");
    Require(std::memcmp(buffer.data(), "ZZZZ", buffer.size()) == 0, "fread of nothing on a null stream changed the buffer");
    Require(fwrite_nid_postfix("xy", 0, 2, nullptr) == 0, "fwrite with size 0 on a null stream must return 0");
    Require(fwrite_nid_postfix("xy", 1, 0, nullptr) == 0, "fwrite with count 0 on a null stream must return 0");
    Require(fwrite_nid_postfix(nullptr, 0, 0, nullptr) == 0, "fwrite of nothing from nothing must return 0");
    Require(fwrite_nid_postfix(buffer.data(), SIZE_MAX / 2 + 1, 2, nullptr) == 0, "fwrite whose size times count wraps to 0 must return 0");
    Require(errno == 97, "a zero-sized transfer on a null stream changed errno");
}

static void CheckOrdinaryCharacterScans() {
#ifndef _WIN32
    CheckShortCharacterScanLocking(false, fscanf_nid_postfix);
    CheckShortCharacterScanLocking(false, ScanList);
    using Scanner = int (APS5_VABI*)(FileStream*, const char*, ...);
    for (const Scanner scan : {fscanf_nid_postfix, ScanList}) {
        for (const std::string input : {std::string(), std::string("a"), std::string("ab"), std::string("a\0b", 3), std::string("a b")}) {
            for (const unsigned width : {1u, 2u, 8u}) {
                const auto taken = std::min<std::size_t>(input.size(), width);
                for (const bool suppress : {false, true}) {
                    auto* native = TemporaryFile::Open();
                    Require(native != nullptr && std::fwrite(input.data(), 1, input.size(), native) == input.size());
                    std::rewind(native);
                    FileStream stream(native);
                    std::array<char, 32> output;
                    output.fill('Z');
                    int consumed = -1;
                    const std::string format = std::string("%") + (suppress ? "*" : "") + std::to_string(width) + "c%n";
                    const int result = suppress ? scan(&stream, format.c_str(), &consumed) : scan(&stream, format.c_str(), output.data(), &consumed);
                    Require(result == (taken == 0 ? EOF : (suppress ? 0 : 1)) && consumed == (taken == 0 ? -1 : static_cast<int>(taken)), "Ordinary short character scan result or consumption");
                    const auto written = suppress ? 0 : taken;
                    Require(std::memcmp(output.data(), input.data(), written) == 0);
                    for (std::size_t i = written; i < output.size(); ++i) Require(output[i] == 'Z');
                    Require(ftell_nid_postfix(&stream) == static_cast<long>(taken));
                    Require((feof_nid_postfix(&stream) != 0) == (input.size() < width));
                    Require(ferror_nid_postfix(&stream) == 0);
                    Require(std::fclose(native) == 0);
                }
            }
        }
    }
    for (const Scanner scan : {fscanf_nid_postfix, ScanList}) {
        for (const char* format : {"%qd %c%n", "%qi %c%n", "%qu %c%n", "%qo %c%n", "%qx %c%n", "%qX %c%n"}) {
            auto* native = std::tmpfile();
            Require(native != nullptr && std::fputs("12345670123 z!", native) >= 0);
            std::rewind(native);
            FileStream stream(native);
            std::uint64_t value = 0;
            char output = 'Z';
            int count = -77;
            Require(scan(&stream, format, &value, &output, &count) == 0 && value == 0 && output == 'Z' && count == -77, "Ordinary stream scan did not end at the quad length");
            Require(ftell_nid_postfix(&stream) == 0 && fgetc_nid_postfix(&stream) == '1' && ferror_nid_postfix(&stream) == 0);
            Require(std::fclose(native) == 0);
        }
    }
    const struct { const char* width; int taken; } boundaries[] = {
        {"2147483647", 3}, {"2147483648", 1}, {"2147483649", 1}, {"4294967295", 1}, {"4294967296", 1}, {"4294967297", 1}, {"4294967298", 2},
        {"9223372036854775807", 1}, {"9223372036854775808", 1}, {"18446744073709551615", 1}, {"18446744073709551616", 1}, {"99999999999999999999999999999999", 1}
    };
    for (const Scanner scan : {fscanf_nid_postfix, ScanList}) {
        for (const auto& boundary : boundaries) {
            for (const bool suppress : {false, true}) {
                auto* native = std::tmpfile();
                Require(native != nullptr && std::fputs("abc", native) >= 0);
                std::rewind(native);
                FileStream stream(native);
                std::array<char, 4> output{'Z', 'Z', 'Z', 'Z'};
                int count = -1;
                const std::string format = std::string("%") + (suppress ? "*" : "") + boundary.width + "c%n";
                const int result = suppress ? scan(&stream, format.c_str(), &count) : scan(&stream, format.c_str(), output.data(), &count);
                Require(result == (suppress ? 0 : 1) && count == boundary.taken, "Ordinary stream character width changed at its signed boundary");
                const auto written = suppress ? 0 : boundary.taken;
                Require(std::memcmp(output.data(), "abc", written) == 0);
                for (std::size_t i = written; i < output.size(); ++i) Require(output[i] == 'Z');
                Require(ftell_nid_postfix(&stream) == boundary.taken && ferror_nid_postfix(&stream) == 0);
                if (boundary.taken < 3) Require(fgetc_nid_postfix(&stream) == "abc"[boundary.taken]);
                Require(std::fclose(native) == 0);
            }
        }
    }
    const int savedError = errno;
    for (const Scanner scan : {fscanf_nid_postfix, ScanList, fscanf_s_nid_postfix, ScanShortCharacterList}) {
        const bool secure = scan == fscanf_s_nid_postfix || scan == ScanShortCharacterList;
        for (const char* input : {"", " ", "+", "-", ".", "+.", "0x", "infi"}) {
            auto* native = std::tmpfile();
            Require(native != nullptr && std::fwrite(input, 1, std::strlen(input), native) == std::strlen(input));
            std::rewind(native);
            FileStream stream(native);
            float value = 42.0f;
            std::array<char, 4> output{'Z', 'Z', 'Z', 'Z'};
            int count = -77;
            errno = 97;
            const int result = secure ? scan(&stream, "%64f %1c%n", &value, output.data(), 4u, &count) : scan(&stream, "%64f %1c%n", &value, output.data(), &count);
            const int expected = *input == '\0' || std::strcmp(input, " ") == 0 ? EOF : 0;
            Require(result == expected && value == 42.0f && count == -77 && output[0] == 'Z', "Stream scan changed a matching failure to input failure");
            Require(errno == 97 && ferror_nid_postfix(&stream) == 0);
            Require(std::fclose(native) == 0);
        }
        for (const char* input : {"0x.", "nan("}) {
            auto* reference = std::tmpfile();
            Require(reference != nullptr && std::fwrite(input, 1, std::strlen(input), reference) == std::strlen(input));
            std::rewind(reference);
            float hostValue = 42.0f;
            char hostOutput = 'Z';
            int hostCount = -77;
            const int hostResult = std::fscanf(reference, "%64f %1c%n", &hostValue, &hostOutput, &hostCount);
            Require(std::fclose(reference) == 0);
            auto* native = std::tmpfile();
            Require(native != nullptr && std::fwrite(input, 1, std::strlen(input), native) == std::strlen(input));
            std::rewind(native);
            FileStream stream(native);
            float value = 42.0f;
            std::array<char, 4> output{'Z', 'Z', 'Z', 'Z'};
            int count = -77;
            const int result = secure ? scan(&stream, "%64f %1c%n", &value, output.data(), 4u, &count) : scan(&stream, "%64f %1c%n", &value, output.data(), &count);
            Require(result == hostResult, "Stream scan of a host-dependent float field differs from the host libc");
            if (hostResult == 0) Require(value == 42.0f && count == -77 && output[0] == 'Z', "Stream scan changed a matching failure to input failure");
            Require(std::fclose(native) == 0);
        }
    }
    errno = savedError;

#endif
}

static void CheckScanPushbackAcrossRefills() {
    using Scanner = int (APS5_VABI*)(FileStream*, const char*, ...);
    const auto fill = [](const std::string& content, bool buffered) {
        auto* native = TemporaryFile::Open();
        Require(native != nullptr && (buffered || std::setvbuf(native, nullptr, _IONBF, 0) == 0));
        Require(std::fwrite(content.data(), 1, content.size(), native) == content.size());
        std::rewind(native);
        return native;
    };
    constexpr float infinity = std::numeric_limits<float>::infinity();
    const struct { const char* text; float value; } fields[]{{"0.5", 0.5f}, {"-0", -0.0f}, {"+0.25", 0.25f}, {"-1.5", -1.5f}, {"inf", infinity}, {"-infinity", -infinity}};
    for (const Scanner scan : {fscanf_s_nid_postfix, ScanSafeList}) {
        for (const auto& field : fields) {
            for (const std::string tail : {"", "\n"}) {
                for (const std::size_t offset : {0, 4087, 4092, 4093, 4094, 4095, 4096}) {
                    for (const bool buffered : {true, false}) {
                        if (!buffered && offset != 0) continue;
                        auto* native = fill(std::string(offset, ' ') + field.text + tail, buffered);
                        FileStream stream(native);
                        float value = 42.0f;
                        int count = -77;
                        Require(scan(&stream, "%f%n", &value, &count) == 1, "A float field across a buffer refill did not convert");
                        Require(std::memcmp(&value, &field.value, sizeof(value)) == 0, "A float field across a buffer refill changed its value");
                        Require(count == static_cast<int>(offset + std::strlen(field.text)), "A float field across a buffer refill consumed another length");
                        Require(fgetc_nid_postfix(&stream) == (tail.empty() ? EOF : tail[0]) && ferror_nid_postfix(&stream) == 0);
                        Require(std::fclose(native) == 0);
                    }
                }
            }
        }
    }
    for (const Scanner scan : {fscanf_nid_postfix, ScanList, fscanf_s_nid_postfix, ScanSafeList}) {
        const bool secure = scan == fscanf_s_nid_postfix || scan == ScanSafeList;
        for (const std::size_t offset : {0, 4094, 4095, 4096}) {
            auto* native = fill(std::string(offset, ' ') + "\xc3(", true);
            FileStream stream(native);
            std::array<char16_t, 4> output{};
            const int result = secure ? scan(&stream, "%ls", output.data(), 4u) : scan(&stream, "%ls", output.data());
            Require(result == 0, "A malformed wide field across a buffer refill converted");
            Require(fgetc_nid_postfix(&stream) == 0xc3 && fgetc_nid_postfix(&stream) == '(', "A malformed wide field across a buffer refill lost its bytes");
            Require(std::fclose(native) == 0);
        }
    }
}

void CheckReadsAfterEndOfFile(const char* path) {
    const auto readers = std::to_array<std::pair<const char*, bool (*)(FileStream*)>>({
        {"fgetc", [](FileStream* stream) { return fgetc_nid_postfix(stream) != EOF; }},
        {"getc_unlocked", [](FileStream* stream) { return getc_unlocked_nid_postfix(stream) != EOF; }},
        {"fgets", [](FileStream* stream) { char line[8]{}; return fgets_nid_postfix(line, sizeof(line), stream) != nullptr; }},
        {"fread", [](FileStream* stream) { char block[8]{}; return fread_nid_postfix(block, 1, sizeof(block), stream) != 0; }},
        {"fread of more than a buffer", [](FileStream* stream) { std::vector<char> block(1 << 17); return fread_nid_postfix(block.data(), 1, block.size(), stream) != 0; }},
    });
    for (const auto& [name, read] : readers) {
        FileStream* const writer = fopen_nid_postfix(path, "wb");
        Require(writer && fputs_nid_postfix("one", writer) >= 0 && fflush_nid_postfix(writer) == 0, name);
        FileStream* const reader = fopen_nid_postfix(path, "rb");
        std::array<char, 16> buffer{};
        Require(reader && fread_nid_postfix(buffer.data(), 1, buffer.size(), reader) == 3 && feof_nid_postfix(reader) != 0, name);
        Require(fputs_nid_postfix("two", writer) >= 0 && fflush_nid_postfix(writer) == 0, name);
        *__error_nid_postfix() = 71;
        Require(!read(reader) && feof_nid_postfix(reader) != 0 && ferror_nid_postfix(reader) == 0 && *__error_nid_postfix() == 71, name);
        Require(ungetc_nid_postfix('x', reader) == 'x' && feof_nid_postfix(reader) == 0 && fgetc_nid_postfix(reader) == 'x', name);
        Require(fgetc_nid_postfix(reader) == 't', name);
        Require(fread_nid_postfix(buffer.data(), 1, buffer.size(), reader) == 2 && feof_nid_postfix(reader) != 0, name);
        Require(fputs_nid_postfix("three", writer) >= 0 && fflush_nid_postfix(writer) == 0 && !read(reader), name);
        clearerr_nid_postfix(reader);
        Require(fgetc_nid_postfix(reader) == 't' && fread_nid_postfix(buffer.data(), 1, buffer.size(), reader) == 4 && feof_nid_postfix(reader) != 0, name);
        Require(fputs_nid_postfix("four", writer) >= 0 && fflush_nid_postfix(writer) == 0 && !read(reader), name);
        Require(fseek_nid_postfix(reader, 0, SEEK_CUR) == 0 && fgetc_nid_postfix(reader) == 'f', name);
        Require(fclose_nid_postfix(reader) == 0 && fclose_nid_postfix(writer) == 0, name);
    }
}

int main(int argc, char** argv) {
    if (argc == 3 && std::strcmp(argv[2], "--end-of-file") == 0) {
        CheckReadsAfterEndOfFile(argv[1]);
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[2], "--freopen-standard-owner-child") == 0) return FreopenStandardOwnerChild(argv[1]);
    if (argc == 3 && std::strcmp(argv[2], "--freopen-aliases-child") == 0) return FreopenAliasesChild(argv[1]);
    if (argc == 3 && std::strcmp(argv[2], "--fcloseall-child") == 0) return FcloseallChild(argv[1]);
    if (argc == 3 && std::strcmp(argv[2], "--fcloseall-descriptor-reuse-child") == 0) return FcloseallDescriptorReuseChild(argv[1]);
    if (argc == 3 && std::strcmp(argv[2], "--fcloseall-lock-child") == 0) return FcloseallLockChild(argv[1]);
    if (argc == 3 && std::strcmp(argv[2], "--fcloseall-closed-host-standard-child") == 0) return FcloseallClosedHostStandardChild();
    if (argc == 3 && std::strcmp(argv[2], "--fcloseall-exhausted-host-standard-child") == 0) return FcloseallExhaustedHostStandardChild(argv[1]);
    if (argc == 3 && std::strcmp(argv[2], "--fcloseall-fclose-race-child") == 0) return FcloseallFcloseRaceChild(argv[1]);
    if (argc == 3 && std::strcmp(argv[2], "--fcloseall-read-in-progress-child") == 0) return FcloseallReadInProgressChild();
    if (argc == 3 && std::strcmp(argv[2], "--freopen-lock-child") == 0) return FreopenLockChild(argv[1]);
    if (argc == 3 && std::strcmp(argv[2], "--switch-mode-after-detach-child") == 0) return SwitchModeAfterDetachChild();
#ifdef _WIN32
    if (argc == 3 && std::strcmp(argv[2], "--pushback-after-detach-child") == 0) return PushBackAfterDetachChild();
#endif
    if (argc == 3 && std::strcmp(argv[2], "--libcxx-filebuf-open") == 0) {
        CheckLibcxxFilebufOpen(argv[1]);
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[2], "--owner-locked-close-child") == 0) return OwnerLockedCloseChild(argv[1]);
    if (argc == 3 && std::strcmp(argv[2], "--closed-reopen-child") == 0) return ClosedStreamReopenChild(argv[1]);
    if (argc == 3 && std::strcmp(argv[2], "--reopen-snapshot-child") == 0) return ReopenSnapshotChild(argv[1]);
    if (argc == 3 && std::strcmp(argv[2], "--freopen-exception-child") == 0) return FreopenExceptionCleanupChild(argv[1]);
    if (argc == 3 && std::strcmp(argv[2], "--closed-alias-reopen-child") == 0) return ClosedAliasReopenChild(argv[1]);
    if (argc == 3 && std::strcmp(argv[2], "--libcxx-filebuf-close") == 0) {
        CheckLibcxxFilebufClose(argv[1]);
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[2], "--freopen-exhausted-slots-child") == 0) return FreopenExhaustedSlotsChild(argv[1]);
    if (argc == 3 && std::strcmp(argv[2], "--freopen-failed-lock-child") == 0) return FreopenFailedLockChild(argv[1]);
    Require(argc == 2);
    CheckExclusiveCppOpen(argv[1]);
    CheckShortCharacterScans();
    CheckReadErrnoAndStatus(argv[1]);
    CheckOrdinaryCharacterScans();
    CheckScanPushbackAcrossRefills();
    CheckZeroSizedTransfers(argv[1]);
    CheckZeroSizedTransfersOnNullStream();
    CheckWideStateAfterAliasReopen(argv[1]);
    CheckPushbackStateAfterAliasReopen();
    CheckAliasPositionedWriteAfterRead(argv[1]);
    CheckClosedAliasesKeepPositionedWriteAcrossReopen(argv[1]);
    CheckSharedGatePositionedStateRace(argv[1]);
    CheckAliasSynchronizationSkipsLaterRegistrations();
    CheckUpdateStreamReadsAfterWrites(argv[1]);
    CheckUnbufferedStreamReadsAfterWrites(argv[1]);
    CheckWritesAfterFirstPushback(argv[1]);
    CheckBufferingChangesAfterPushback(argv[1]);
    CheckStreamWritesAfterReads(argv[1]);
    CheckWriteFlushErrno(argv[1]);
    CheckTransferPages(argv[1]);
#ifdef _WIN32
    CheckUpdateShortRead(argv[1]);
    CheckReadOnlyShortReadFault(argv[1]);
    CheckRandomDeviceReadOnlyBuffer();
    CheckTextModeShortRead(argv[1]);
    CheckEmptyFileEof(argv[1]);
    CheckBufferedTruncation(argv[1]);
    CheckCappedShortReadEof(argv[1]);
#endif
    Require(_Stdout_nid_postfix.GetHandle() == stdout);
    Require(_Stderr_nid_postfix.GetHandle() == stderr);
    Require(fputs_nid_postfix("stdout object works\n", &_Stdout_nid_postfix) >= 0);
    Require(fputs_nid_postfix("stderr object works\n", &_Stderr_nid_postfix) >= 0);
    Require(fflush_nid_postfix(nullptr) == 0);
    auto* stream = fopen_nid_postfix(argv[1], "w+b");
    constexpr char payload[] = "stream round trip";
    Require(fputs_nid_postfix(payload, stream) >= 0);
    Require(fwrite_nid_postfix(payload, 1, sizeof(payload), stream) == sizeof(payload));
    const auto expectedSize = sizeof(payload) * 2 - 1;
    Require(ftell_nid_postfix(stream) == static_cast<long>(expectedSize));
    Require(fflush_nid_postfix(stream) == 0);
    Require(fseek_nid_postfix(stream, 0, SEEK_SET) == 0);
    std::array<char, sizeof(payload)> buffer{};
    Require(fread_nid_postfix(buffer.data(), 1, sizeof(payload) - 1, stream) == sizeof(payload) - 1);
    Require(std::strcmp(buffer.data(), payload) == 0);
    Require(fread_nid_postfix(buffer.data(), 1, buffer.size(), stream) == buffer.size());
    Require(std::strcmp(buffer.data(), payload) == 0);
    Require(fread_nid_postfix(buffer.data(), 1, buffer.size(), stream) == 0);
    ExpectFault([&] { fputs_nid_postfix(nullptr, stream); }, "fputs_nid_postfix");
    for (const std::size_t bytes : {std::size_t{4}, std::size_t{0x20000}}) {
        Require(fseek_nid_postfix(stream, 0, SEEK_SET) == 0);
        ExpectFault([&] { fread_nid_postfix(nullptr, 1, bytes, stream); }, "fread_nid_postfix");
        Require(fseek_nid_postfix(stream, 0, SEEK_END) == 0);
        ExpectFault([&] { fwrite_nid_postfix(nullptr, 1, bytes, stream); }, "fwrite_nid_postfix");
    }
#ifdef _WIN32
    for (const std::size_t bytes : {std::size_t{4}, std::size_t{0x20000}}) {
        Require(fseek_nid_postfix(stream, 0, SEEK_SET) == 0);
        ExpectFault([&] { fread_nid_postfix(reinterpret_cast<char*>(std::uintptr_t{0x10}), 1, bytes, stream); }, "fread_nid_postfix");
        Require(fseek_nid_postfix(stream, 0, SEEK_END) == 0);
        ExpectFault([&] { fwrite_nid_postfix(reinterpret_cast<const char*>(std::uintptr_t{0x10}), 1, bytes, stream); }, "fwrite_nid_postfix");
    }
#endif
    errno = 777;
    Require(fread_nid_postfix(nullptr, 0, 4, stream) == 0 && fread_nid_postfix(nullptr, 4, 0, nullptr) == 0 && errno == 777);
    Require(fwrite_nid_postfix(nullptr, 0, 4, stream) == 0 && fwrite_nid_postfix(nullptr, 4, 0, nullptr) == 0 && errno == 777);
    Require(ftell_nid_postfix(stream) == static_cast<long>(expectedSize) && ferror_nid_postfix(stream) == 0);
    ExpectFault([&] { fread_nid_postfix(buffer.data(), 1, 4, nullptr); }, "fread_nid_postfix");
    ExpectFault([&] { fwrite_nid_postfix(buffer.data(), 1, 4, nullptr); }, "fwrite_nid_postfix");
    errno = 0;
    Require(fread_nid_postfix(buffer.data(), 2, SIZE_MAX / 2 + 1, stream) == 0 && errno == EINVAL && ferror_nid_postfix(stream) == 0);
    errno = 0;
    Require(fread_nid_postfix(buffer.data(), 2, SIZE_MAX / 2 + 1, nullptr) == 0 && errno == EINVAL);
    Require(fwrite_nid_postfix(buffer.data(), SIZE_MAX / 2 + 1, 2, stream) == 0 && ferror_nid_postfix(stream) == 0);
    errno = 0;
    Require(fseek_nid_postfix(stream, 0, -1) == -1);
    Require(errno == EINVAL);
    Require(fclose_nid_postfix(stream) == 0);
    ExpectException([] { fputs_nid_postfix("invalid stream", nullptr); });
    errno = 777;
    Require(fopen_nid_postfix(nullptr, "r") == nullptr && errno == 777);
    ExpectFault([] { fopen_nid_postfix("file", nullptr); }, "fopen_nid_postfix");
    ExpectFault([] { fopen_nid_postfix(nullptr, nullptr); }, "fopen_nid_postfix");
    ExpectFault([] { fopen_nid_postfix("file", reinterpret_cast<const char*>(std::uintptr_t{0x10})); }, "fopen_nid_postfix");
    FileStream closed(TemporaryFile::Open());
    closed.Close();
    Require(fflush_nid_postfix(&closed) == -1 && errno == 9);
    Require(std::remove(argv[1]) == 0);
    errno = 0;
    Require(fopen_nid_postfix(argv[1], "rb") == nullptr);
    Require(errno == ENOENT);
    const std::string directoryName = std::string(argv[1]) + ".dir";
    Require(std::filesystem::create_directory(directoryName));
    errno = 0;
    Require(fopen_nid_postfix(directoryName.c_str(), "wb") == nullptr);
    Require(errno == EISDIR);
    Require(std::filesystem::remove(directoryName));
    const std::u8string unicodeName = u8"セーブé.tmp";
    const std::string guestName(unicodeName.begin(), unicodeName.end());
    const std::filesystem::path hostName(unicodeName);
    constexpr char unicodePayload[] = "unicode";
    stream = fopen_nid_postfix(guestName.c_str(), "wb");
    Require(stream != nullptr);
    Require(fwrite_nid_postfix(unicodePayload, 1, sizeof(unicodePayload), stream) == sizeof(unicodePayload));
    Require(fclose_nid_postfix(stream) == 0);
    Require(std::filesystem::exists(hostName));
    Require(std::filesystem::file_size(hostName) == sizeof(unicodePayload));
    stream = fopen_nid_postfix(guestName.c_str(), "rb");
    Require(stream != nullptr);
    std::array<char, sizeof(unicodePayload)> unicodeBuffer{};
    Require(fread_nid_postfix(unicodeBuffer.data(), 1, unicodeBuffer.size(), stream) == unicodeBuffer.size());
    Require(std::strcmp(unicodeBuffer.data(), unicodePayload) == 0);
    stream = freopen_nid_postfix(guestName.c_str(), "wb", stream);
    Require(stream != nullptr);
    Require(fclose_nid_postfix(stream) == 0);
    Require(std::filesystem::file_size(hostName) == 0);
    std::filesystem::remove(hostName);
    const std::string heldName = std::string(argv[1]) + ".held";
    const std::string movedName = std::string(argv[1]) + ".moved";
    stream = fopen_nid_postfix(heldName.c_str(), "w+b");
    Require(stream != nullptr && fwrite_nid_postfix(payload, 1, sizeof(payload), stream) == sizeof(payload));
    Require(fflush_nid_postfix(stream) == 0);
    Require(rename_nid_postfix(heldName.c_str(), movedName.c_str()) == 0 && !std::filesystem::exists(heldName));
    Require(remove_nid_postfix(movedName.c_str()) == 0 && !std::filesystem::exists(movedName));
    Require(fseek_nid_postfix(stream, 0, SEEK_SET) == 0);
    std::array<char, sizeof(payload)> heldBuffer{};
    Require(fread_nid_postfix(heldBuffer.data(), 1, heldBuffer.size(), stream) == heldBuffer.size());
    Require(std::strcmp(heldBuffer.data(), payload) == 0 && fclose_nid_postfix(stream) == 0);
    stream = fopen_nid_postfix(heldName.c_str(), "ab");
    Require(stream != nullptr && fputs_nid_postfix("ab", stream) >= 0 && fclose_nid_postfix(stream) == 0);
    stream = fopen_nid_postfix(heldName.c_str(), "ab");
    Require(stream != nullptr && fputs_nid_postfix("cd", stream) >= 0 && fclose_nid_postfix(stream) == 0);
    errno = 0;
    Require(fopen_nid_postfix(heldName.c_str(), "wbx") == nullptr && errno == EEXIST);
    stream = fopen_nid_postfix(heldName.c_str(), "rb");
    std::array<char, 5> appended{};
    Require(stream != nullptr && fread_nid_postfix(appended.data(), 1, 4, stream) == 4 && std::strcmp(appended.data(), "abcd") == 0);
    Require(fclose_nid_postfix(stream) == 0 && remove_nid_postfix(heldName.c_str()) == 0);
    stream = fopen_nid_postfix(heldName.c_str(), "w+b");
    Require(stream != nullptr);
    stream = freopen_nid_postfix(movedName.c_str(), "w+b", stream);
    Require(stream != nullptr && fwrite_nid_postfix(payload, 1, sizeof(payload), stream) == sizeof(payload));
    Require(fflush_nid_postfix(stream) == 0);
    Require(rename_nid_postfix(movedName.c_str(), heldName.c_str()) == 0 && !std::filesystem::exists(movedName));
    Require(remove_nid_postfix(heldName.c_str()) == 0 && !std::filesystem::exists(heldName));
    Require(fseek_nid_postfix(stream, 0, SEEK_SET) == 0);
    std::array<char, sizeof(payload)> reopenedBuffer{};
    Require(fread_nid_postfix(reopenedBuffer.data(), 1, reopenedBuffer.size(), stream) == reopenedBuffer.size());
    Require(std::strcmp(reopenedBuffer.data(), payload) == 0 && fclose_nid_postfix(stream) == 0);
    constexpr char marker[] = "marker";
    stream = fopen_nid_postfix(argv[1], "wb");
    Require(stream != nullptr);
    std::array<char, sizeof(marker)> markerBuffer{};
    Require(fread_nid_postfix(markerBuffer.data(), 1, markerBuffer.size(), stream) == 0);
    Require(ferror_nid_postfix(stream) != 0);
    Require(fclose_nid_postfix(stream) == 0);
    stream = fopen_nid_postfix(argv[1], "rb");
    Require(stream != nullptr);
    Require(fwrite_nid_postfix(marker, 1, sizeof(marker), stream) == 0);
    Require(ferror_nid_postfix(stream) != 0);
    clearerr_nid_postfix(stream);
    Require(fputs_nid_postfix(marker, stream) == EOF);
    Require(ferror_nid_postfix(stream) != 0);
    Require(fclose_nid_postfix(stream) == 0);
    stream = fopen_nid_postfix(argv[1], "wb");
    Require(stream != nullptr && fputs_nid_postfix(marker, stream) >= 0);
    ReplaceWithReadOnlyDescriptor(stream, argv[1]);
    Require(fflush_nid_postfix(stream) == EOF);
    Require(ferror_nid_postfix(stream) != 0);
    static_cast<void>(fclose_nid_postfix(stream));
    Require(std::remove(argv[1]) == 0);
    const int reopenSnapshot = RunFcloseallChild(argv[0], argv[1], "--reopen-snapshot-child");
    Require(reopenSnapshot == 0, "reopen snapshot publication child failed");
    const int closedReopen = RunFcloseallChild(argv[0], argv[1], "--closed-reopen-child");
    Require(closedReopen == 0, "closed-stream reopen and close-all child failed");
    const int descriptorReuse = RunFcloseallChild(argv[0], argv[1], "--fcloseall-descriptor-reuse-child");
    Require(descriptorReuse == 0, "fcloseall descriptor reuse child failed");
    const int childResult = RunFcloseallChild(argv[0], argv[1]);
    Require(childResult == 0, "fcloseall child failed");
    const int lockResult = RunFcloseallChild(argv[0], argv[1], "--fcloseall-lock-child");
    Require(lockResult == 0, "fcloseall locked-stream child failed");
    const int ownerLocked = RunFcloseallChild(argv[0], argv[1], "--owner-locked-close-child");
    if (ownerLocked != 0) std::cerr << "owner-locked close child exit " << ownerLocked << '\n';
    Require(ownerLocked == 0, "closing a stream its own thread has locked child failed");
    const int closedHostStandard = RunFcloseallChild(argv[0], argv[1], "--fcloseall-closed-host-standard-child");
    Require(closedHostStandard == 0, "fcloseall with closed host standard descriptors child failed");
    const int exhaustedHostStandard = RunFcloseallChild(argv[0], argv[1], "--fcloseall-exhausted-host-standard-child");
    Require(exhaustedHostStandard == 0, "fcloseall with exhausted host stream slots child failed");
    const int raceResult = RunFcloseallChild(argv[0], argv[1], "--fcloseall-fclose-race-child");
    Require(raceResult == 0, "fcloseall racing fclose child failed");
    const int readInProgress = RunFcloseallChild(argv[0], argv[1], "--fcloseall-read-in-progress-child");
    Require(readInProgress == 0, "fcloseall waiting for an in-progress read child failed");
    const int freopenLock = RunFcloseallChild(argv[0], argv[1], "--freopen-lock-child");
    Require(freopenLock == 0, "freopen locked-stream child failed");
    const int freopenAliases = RunFcloseallChild(argv[0], argv[1], "--freopen-aliases-child");
    Require(freopenAliases == 0, "freopen alias-state child failed");
    const int switchAfterDetach = RunFcloseallChild(argv[0], argv[1], "--switch-mode-after-detach-child");
    if (switchAfterDetach != 0) std::cerr << "mode switch after detach child exit " << switchAfterDetach << '\n';
    Require(switchAfterDetach == 0, "a mode switch that waited for the stream lock while the stream was detached left the lock held");
#ifdef _WIN32
    const int pushBackAfterDetach = RunFcloseallChild(argv[0], argv[1], "--pushback-after-detach-child");
    if (pushBackAfterDetach != 0) std::cerr << "pushback after detach child exit " << pushBackAfterDetach << '\n';
    Require(pushBackAfterDetach == 0, "an ungetc that waited for the stream lock while the stream was detached left the lock held");
#endif
    const int freopenException = RunFcloseallChild(argv[0], argv[1], "--freopen-exception-child");
    if (freopenException != 0) std::cerr << "freopen exception cleanup child exit " << freopenException << '\n';
    Require(freopenException == 0, "freopen exception cleanup child failed");
    const int closedAlias = RunFcloseallChild(argv[0], argv[1], "--closed-alias-reopen-child");
    if (closedAlias != 0) std::cerr << "closed alias reopen child exit " << closedAlias << '\n';
    Require(closedAlias == 0, "reopening closed aliases joined their new files");
    const int exhaustedSlots = RunFcloseallChild(argv[0], argv[1], "--freopen-exhausted-slots-child");
    if (exhaustedSlots != 0) std::cerr << "freopen exhausted stream slots child exit " << exhaustedSlots << '\n';
    Require(exhaustedSlots == 0, "freopen with a full host stream table failed");
    const int failedLock = RunFcloseallChild(argv[0], argv[1], "--freopen-failed-lock-child");
    if (failedLock != 0) std::cerr << "freopen failed locked-stream child exit " << failedLock << '\n';
    Require(failedLock == 0, "a failed freopen unlocked the replaced native stream");
    const int freopenStandard = RunFcloseallChild(argv[0], argv[1], "--freopen-standard-owner-child");
    Require(freopenStandard == 0, "freopen standard-stream owner child failed");
    {
        auto* stream = fopen_nid_postfix(argv[1], "wb");
        Require(stream != nullptr);
        clearerr_nid_postfix(stream);
        errno = 35;
        char buffer[16]{};
        const auto result = fwrite_nid_postfix(buffer, 2, std::numeric_limits<std::size_t>::max(), stream);
        Require(result == 0 && errno == 35);
        Require(ferror_nid_postfix(stream) == 0);
        Require(fflush_nid_postfix(stream) == 0);
        Require(fclose_nid_postfix(stream) == 0);
        Require(std::filesystem::file_size(argv[1]) == 0);
        Require(std::remove(argv[1]) == 0);
    }
    {
        auto* stream = fopen_nid_postfix(argv[1], "wb");
        Require(stream != nullptr);
        clearerr_nid_postfix(stream);
        errno = 35;
        char buffer[16]{};
        const auto result =
            fwrite_nid_postfix(buffer, std::numeric_limits<std::size_t>::max() / 2 + 1, 2, stream);
        Require(result == 0 && errno == 35);
        Require(ferror_nid_postfix(stream) == 0);
        Require(fclose_nid_postfix(stream) == 0);
        Require(std::filesystem::file_size(argv[1]) == 0);
        Require(std::remove(argv[1]) == 0);
    }
    {
        auto* stream = fopen_nid_postfix(argv[1], "wb");
        Require(stream != nullptr);
        clearerr_nid_postfix(stream);
        errno = 35;
        char buffer[16]{};
        const auto result = fwrite_nid_postfix(
            buffer, std::numeric_limits<std::size_t>::max(), std::numeric_limits<std::size_t>::max(), stream);
        Require(result == 0 && errno == 35);
        Require(ferror_nid_postfix(stream) == 0);
        Require(fclose_nid_postfix(stream) == 0);
        Require(std::filesystem::file_size(argv[1]) == 0);
        Require(std::remove(argv[1]) == 0);
    }
    std::cout << "PASS: stream objects, file operations, EOF and error handling\n";
}
