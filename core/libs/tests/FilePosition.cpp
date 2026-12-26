#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "tests/TemporaryFile.hpp"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <string>
#include <string_view>
#include <thread>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "File position check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

constexpr int UntouchedErrno = 7;

static void CheckFseekBounds() {
    FileStream file(TemporaryFile::Open());
    Require(fwrite_nid_postfix("0123456789", 1, 10, &file) == 10);
    rewind_nid_postfix(&file);
    errno = UntouchedErrno;
    Require(fseek_nid_postfix(&file, -1, SEEK_SET) == -1 && errno == UntouchedErrno);
    errno = 0;
    Require(fseek_nid_postfix(&file, -2, SEEK_SET) == -1 && errno == EINVAL);
    Require(ftello_nid_postfix(&file) == 0);
    Require(fseek_nid_postfix(&file, -3, SEEK_END) == 0 && ftello_nid_postfix(&file) == 7);
    Require(fgetc_nid_postfix(&file) == '7');
    Require(fseek_nid_postfix(&file, 100, SEEK_SET) == 0 && ftello_nid_postfix(&file) == 100);
    Require(fgetc_nid_postfix(&file) == EOF && feof_nid_postfix(&file) != 0);
    file.Close();
}

static void CheckRejectedBufferedSeeks() {
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-failed-seek-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directory(root));
    const auto host = root.string();
    AddPathAlias_nid_no_patch("/failed-seek", host.c_str());
    auto* writer = fopen_nid_postfix("/failed-seek/input", "wb");
    Require(writer != nullptr);
    Require(fwrite_nid_postfix("12345678", 1, 8, writer) == 8);
    Require(fclose_nid_postfix(writer) == 0);
    auto* reader = fopen_nid_postfix("/failed-seek/input", "rb");
    Require(reader != nullptr);
    char buffer[4];
    Require(fread_nid_postfix(buffer, 1, sizeof(buffer), reader) == 4);
    Require(std::string(buffer, sizeof(buffer)) == "1234");
    const int endOfFile = feof_nid_postfix(reader);
    const int error = ferror_nid_postfix(reader);
    const std::int64_t negative = -1;
    const std::int64_t belowNegativeOne = -2;
    for (int attempt = 0; attempt < 7; ++attempt) {
        errno = UntouchedErrno;
        const int result = attempt == 0 ? fsetpos_nid_postfix(reader, &negative) :
            attempt == 1 ? fseeko_nid_postfix(reader, -1, SEEK_SET) :
            attempt == 2 ? fsetpos_nid_postfix(reader, &belowNegativeOne) :
            attempt == 3 ? fseeko_nid_postfix(reader, -2, SEEK_SET) :
            attempt == 4 ? fseek_nid_postfix(reader, -5, SEEK_CUR) :
            attempt == 5 ? fseeko_nid_postfix(reader, -9, SEEK_END) :
            fseeko_nid_postfix(reader, std::numeric_limits<std::int64_t>::max(), SEEK_CUR);
        Require(result == -1);
        Require(errno == (attempt < 2 ? UntouchedErrno : attempt == 6 ? 84 : 22));
        Require(ftello_nid_postfix(reader) == 4);
        Require(feof_nid_postfix(reader) == endOfFile);
        Require(ferror_nid_postfix(reader) == error);
    }
    Require(fgetc_nid_postfix(reader) == '5');
    Require(ungetc_nid_postfix('5', reader) == '5');
    errno = 0;
    Require(fseeko_nid_postfix(reader, -5, SEEK_CUR) == -1 && errno == 22);
    Require(ftello_nid_postfix(reader) == 4);
    Require(feof_nid_postfix(reader) == endOfFile);
    Require(ferror_nid_postfix(reader) == error);
    Require(fgetc_nid_postfix(reader) == '5');
    Require(ungetc_nid_postfix('X', reader) == 'X');
    errno = UntouchedErrno;
    Require(fseeko_nid_postfix(reader, -1, SEEK_SET) == -1 && errno == UntouchedErrno);
    errno = 0;
    Require(fseeko_nid_postfix(reader, -2, SEEK_SET) == -1 && errno == 22);
    Require(ftello_nid_postfix(reader) == 4);
    Require(feof_nid_postfix(reader) == endOfFile);
    Require(ferror_nid_postfix(reader) == error);
    Require(fgetc_nid_postfix(reader) == 'X');
    Require(fgetc_nid_postfix(reader) == '6');
    Require(fclose_nid_postfix(reader) == 0);
    RemovePathAlias_nid_no_patch("/failed-seek");
    Require(std::filesystem::remove(root / "input"));
    Require(std::filesystem::remove(root));
}

static void CheckConcurrentRelativeSeeks() {
    FileStream file(TemporaryFile::Open());
    constexpr int Seeks = 20000;
    std::atomic<int> ready{0};
    std::atomic<bool> failed{false};
    const auto seek = [&] {
        ready.fetch_add(1);
        while (ready.load() < 2) std::this_thread::yield();
        for (int index = 0; index < Seeks; ++index) {
            if (fseeko_nid_postfix(&file, 1, SEEK_CUR) != 0) failed.store(true);
        }
    };
    std::thread first(seek);
    std::thread second(seek);
    first.join();
    second.join();
    Require(!failed.load());
    Require(ftello_nid_postfix(&file) == 2 * Seeks);
    file.Close();
}

static void CheckFailedSeekKeepsPosition() {
    FileStream file(TemporaryFile::Open());
    Require(fwrite_nid_postfix("01234567", 1, 8, &file) == 8);
    rewind_nid_postfix(&file);
    for (const char expected : {'0', '1', '2', '3'}) Require(fgetc_nid_postfix(&file) == expected);
    std::int64_t position = -1;
    Require(fgetpos_nid_postfix(&file, &position) == 0 && position == 4);
    const std::int64_t negative = -1;
    errno = UntouchedErrno;
    Require(fsetpos_nid_postfix(&file, &negative) == -1 && errno == UntouchedErrno);
    const std::int64_t belowNegativeOne = -2;
    errno = 0;
    Require(fsetpos_nid_postfix(&file, &belowNegativeOne) == -1 && errno == EINVAL);
    Require(fgetpos_nid_postfix(&file, &position) == 0 && position == 4);
    Require(fgetc_nid_postfix(&file) == '4');
    errno = 0;
    Require(fseeko_nid_postfix(&file, -6, SEEK_CUR) == -1 && errno == EINVAL);
    Require(fgetpos_nid_postfix(&file, &position) == 0 && position == 5);
    Require(fgetc_nid_postfix(&file) == '5');
    errno = 0;
    Require(fseeko_nid_postfix(&file, -9, SEEK_END) == -1 && errno == EINVAL);
    Require(fgetpos_nid_postfix(&file, &position) == 0 && position == 6);
    Require(fgetc_nid_postfix(&file) == '6');
    Require(ungetc_nid_postfix('X', &file) == 'X');
    errno = 0;
    Require(fseeko_nid_postfix(&file, -9, SEEK_END) == -1 && errno == EINVAL);
    Require(fgetpos_nid_postfix(&file, &position) == 0 && position == 6);
    errno = 0;
    Require(fseeko_nid_postfix(&file, std::numeric_limits<std::int64_t>::max(), SEEK_END) == -1 && errno == 84);
    Require(fgetpos_nid_postfix(&file, &position) == 0 && position == 6);
    Require(fgetc_nid_postfix(&file) == 'X');
    Require(fgetc_nid_postfix(&file) == '7');
    file.Close();
}

static void CheckSeekFromEndAfterBufferedWrite() {
    FileStream file(TemporaryFile::Open());
    Require(fwrite_nid_postfix("01234567", 1, 8, &file) == 8);
    Require(fseeko_nid_postfix(&file, -3, SEEK_END) == 0);
    Require(ftello_nid_postfix(&file) == 5);
    Require(fgetc_nid_postfix(&file) == '5');
    errno = 0;
    Require(fseeko_nid_postfix(&file, -9, SEEK_END) == -1 && errno == EINVAL);
    Require(ftello_nid_postfix(&file) == 6);
    file.Close();
}

#ifdef _WIN32
using Seek = int (APS5_VABI*)(FileStream*, std::int64_t, int);

struct Pipe {
    int ends[2] = {-1, -1};

    Pipe() {
        Require(::_pipe(ends, 4096, _O_BINARY) == 0);
    }
    ~Pipe() { Close(0); Close(1); }
    Pipe(const Pipe&) = delete;
    Pipe& operator=(const Pipe&) = delete;

    void Close(int end) {
        if (ends[end] < 0) return;
        ::_close(ends[end]);
        ends[end] = -1;
    }

    std::FILE* Open(int end) {
        auto* native = ::_fdopen(ends[end], end == 0 ? "rb" : "wb");
        Require(native != nullptr);
        ends[end] = -1;
        return native;
    }

    void Write(std::string_view text) {
        Require(::_write(ends[1], text.data(), static_cast<unsigned>(text.size())) == static_cast<int>(text.size()));
    }

    std::string Read() {
        char bytes[16];
        DWORD ready = 0;
        const auto handle = reinterpret_cast<HANDLE>(::_get_osfhandle(ends[0]));
        Require(::PeekNamedPipe(handle, nullptr, 0, nullptr, &ready, nullptr) != 0);
        const int count = ready == 0 ? 0 : ::_read(ends[0], bytes, sizeof(bytes));
        return count > 0 ? std::string(bytes, static_cast<std::size_t>(count)) : std::string();
    }
};

static void CheckRefused(Seek seek, FileStream& stream, std::int64_t offset, int origin, int expectedErrno) {
    errno = UntouchedErrno;
    Require(seek(&stream, offset, origin) == -1);
    Require(errno == expectedErrno);
}

static void CheckAccepted(Seek seek, FileStream& stream) {
    errno = UntouchedErrno;
    Require(seek(&stream, 0, SEEK_CUR) == 0);
    Require(errno == UntouchedErrno);
    Require(feof_nid_postfix(&stream) == 0 && ferror_nid_postfix(&stream) == 0);
}

constexpr int GuestEpipe = 32;
constexpr int GuestEspipe = 29;

static void CheckPipeReaderSeeks(Seek seek) {
    Pipe pipe;
    FileStream reader(pipe.Open(0));
    CheckAccepted(seek, reader);
    CheckRefused(seek, reader, 1, SEEK_CUR, GuestEspipe);
    CheckRefused(seek, reader, -1, SEEK_CUR, GuestEspipe);
    CheckRefused(seek, reader, 0, SEEK_SET, GuestEspipe);
    CheckRefused(seek, reader, 5, SEEK_SET, GuestEspipe);
    CheckRefused(seek, reader, -1, SEEK_SET, UntouchedErrno);
    CheckRefused(seek, reader, -2, SEEK_SET, GuestEspipe);
    CheckRefused(seek, reader, 0, SEEK_END, GuestEspipe);
    CheckRefused(seek, reader, -1, SEEK_END, GuestEspipe);
    CheckRefused(seek, reader, 0, 3, EINVAL);
    pipe.Write("01");
    CheckAccepted(seek, reader);
    Require(fgetc_nid_postfix(&reader) == '0');
    CheckRefused(seek, reader, 0, SEEK_CUR, GuestEspipe);
    Require(fgetc_nid_postfix(&reader) == '1');
    CheckAccepted(seek, reader);
    Require(ungetc_nid_postfix('Y', &reader) == 'Y');
    CheckRefused(seek, reader, 0, SEEK_CUR, GuestEspipe);
    Require(fgetc_nid_postfix(&reader) == 'Y');
    CheckAccepted(seek, reader);
    pipe.Close(1);
    Require(fgetc_nid_postfix(&reader) == EOF && feof_nid_postfix(&reader) != 0);
    CheckAccepted(seek, reader);
    reader.Close();
}

static void CheckPipeWriterSeeks(Seek seek) {
    Pipe pipe;
    FileStream writer(pipe.Open(1));
    CheckAccepted(seek, writer);
    Require(fwrite_nid_postfix("ab", 1, 2, &writer) == 2);
    Require(pipe.Read().empty());
    CheckAccepted(seek, writer);
    Require(pipe.Read() == "ab");
    Require(fwrite_nid_postfix("cd", 1, 2, &writer) == 2);
    CheckRefused(seek, writer, 0, SEEK_SET, GuestEspipe);
    Require(pipe.Read() == "cd");
    Require(fwrite_nid_postfix("ef", 1, 2, &writer) == 2);
    pipe.Close(0);
    CheckRefused(seek, writer, 0, SEEK_CUR, GuestEpipe);
    Require(ferror_nid_postfix(&writer) != 0);
    writer.Close();
}
#endif

int main() {
#ifdef _WIN32
    for (const Seek seek : {&fseek_nid_postfix, &fseeko_nid_postfix}) {
        CheckPipeReaderSeeks(seek);
        CheckPipeWriterSeeks(seek);
    }
#endif
    CheckRejectedBufferedSeeks();
    CheckConcurrentRelativeSeeks();
    CheckFseekBounds();
    CheckFailedSeekKeepsPosition();
    CheckSeekFromEndAfterBufferedWrite();
    FileStream file(TemporaryFile::Open());
    Require(std::fputs("position", file.GetHandle()) >= 0);
    std::int64_t position = -1;
    Require(fgetpos_nid_postfix(&file, &position) == 0);
    Require(position == 8);
    const std::int64_t beginning = 0;
    Require(fsetpos_nid_postfix(&file, &beginning) == 0);
    Require(std::fgetc(file.GetHandle()) == 'p');
    Require(fgetpos_nid_postfix(&file, &position) == 0 && position == 1);
    file.Close();

    FileStream reread(TemporaryFile::Open());
    Require(std::fputs("position", reread.GetHandle()) >= 0);
    Require(fsetpos_nid_postfix(&reread, &beginning) == 0);
    for (const char expected : {'p', 'o', 's'}) Require(fgetc_nid_postfix(&reread) == expected);
    Require(fgetpos_nid_postfix(&reread, &position) == 0 && position == 3);
    const std::int64_t third = position;
    while (fgetc_nid_postfix(&reread) != EOF) {}
    Require(feof_nid_postfix(&reread) != 0);
    Require(fsetpos_nid_postfix(&reread, &third) == 0);
    Require(feof_nid_postfix(&reread) == 0);
    Require(fgetc_nid_postfix(&reread) == 'i');
    const std::int64_t negative = -2;
    errno = 0;
    Require(fsetpos_nid_postfix(&reread, &negative) != 0);
    Require(errno == EINVAL);
    reread.Close();

    int descriptors[2];
#ifdef _WIN32
    Require(_pipe(descriptors, 4096, _O_BINARY) == 0);
    FileStream pipe(_fdopen(descriptors[0], "rb"));
    Require(_close(descriptors[1]) == 0);
#else
    Require(::pipe(descriptors) == 0);
    FileStream pipe(::fdopen(descriptors[0], "rb"));
    Require(::close(descriptors[1]) == 0);
#endif
    Require(ftello_nid_postfix(&pipe) == -1);
    const int expectedError = errno;
    Require(expectedError != 0);
    position = 123;
    errno = 0;
    Require(fgetpos_nid_postfix(&pipe, &position) != 0);
    Require(errno == expectedError);
    Require(position == 123);
    pipe.Close();

    FileStream probe(TemporaryFile::Open());
    auto* unmapped = reinterpret_cast<std::int64_t*>(std::uintptr_t{0x10});
    bool threw = false;
    try {
        fgetpos_nid_postfix(&probe, unmapped);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    threw = false;
    try {
        fsetpos_nid_postfix(&probe, unmapped);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    probe.Close();
}
