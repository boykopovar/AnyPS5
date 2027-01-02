#include "prx/libSceLibcInternal/libSceLibcInternal.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "tests/TemporaryFile.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string_view>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

constexpr std::int64_t BeyondFourGiB = 0x140000000;
constexpr int InvalidWay = 3;
constexpr int NegativeWay = -1;
constexpr int UntouchedErrno = 1234;
constexpr std::string_view Fault = "faults on";
constexpr std::string_view Unsupported = "not implemented";
constexpr std::int32_t HighSurrogate = 0xd83d;
constexpr std::int32_t LowSurrogate = 0xde00;
constexpr std::int64_t SupplementaryBytes = 4;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libc internal file position check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> void RequireThrow(std::string_view text, TAction action, std::source_location location = std::source_location::current()) {
    bool thrown = false;
    try {
        action();
    } catch (const std::runtime_error& error) {
        thrown = std::string_view(error.what()).find(text) != std::string_view::npos;
    }
    Require(thrown, location);
}

std::int64_t* Unmapped() {
    return reinterpret_cast<std::int64_t*>(std::uintptr_t{0x10});
}

void CheckGetPosition() {
    FileStream file(TemporaryFile::Open());
    Require(fwrite_nid_postfix("0123456789", 1, 10, &file) == 10);
    Require(_Fgpos_nid_postfix(&file, nullptr) == 10);
    std::int64_t position[3] = {-1, -1, -1};
    Require(_Fgpos_nid_postfix(&file, position) == 0);
    Require(position[0] == 10);
    Require(fseeko_nid_postfix(&file, BeyondFourGiB, SEEK_SET) == 0);
    Require(_Fgpos_nid_postfix(&file, nullptr) == BeyondFourGiB);
    Require(_Fgpos_nid_postfix(&file, position) == 0);
    Require(position[0] == BeyondFourGiB);
    RequireThrow(Fault, [&] { _Fgpos_nid_postfix(&file, Unmapped()); });
    RequireThrow(Fault, [] { _Fgpos_nid_postfix(nullptr, nullptr); });
    file.Close();
    errno = UntouchedErrno;
    Require(_Fgpos_nid_postfix(&file, Unmapped()) == -1 && errno == UntouchedErrno);
}

void CheckSetPosition() {
    FileStream file(TemporaryFile::Open());
    Require(fwrite_nid_postfix("0123456789", 1, 10, &file) == 10);
    Require(_Fspos_nid_postfix(&file, nullptr, 3, SEEK_SET) == 0);
    Require(ftello_nid_postfix(&file) == 3);
    Require(fgetc_nid_postfix(&file) == '3');
    const std::int64_t two = 2;
    Require(_Fspos_nid_postfix(&file, &two, 4, SEEK_SET) == 0);
    Require(ftello_nid_postfix(&file) == 6);
    Require(_Fspos_nid_postfix(&file, &two, 1, SEEK_CUR) == 0);
    Require(fgetc_nid_postfix(&file) == '9');
    Require(_Fspos_nid_postfix(&file, &two, -5, SEEK_END) == 0);
    Require(fgetc_nid_postfix(&file) == '7');
    Require(_Fspos_nid_postfix(&file, &two, 0, SEEK_SET) == 0);
    Require(fgetc_nid_postfix(&file) == '2');
    Require(_Fspos_nid_postfix(&file, nullptr, 0, SEEK_END) == 0);
    Require(fgetc_nid_postfix(&file) == EOF && feof_nid_postfix(&file) != 0);
    Require(_Fspos_nid_postfix(&file, &two, 0, SEEK_SET) == 0);
    Require(feof_nid_postfix(&file) == 0);
    file.Close();
}

void CheckSetPositionErrors() {
    FileStream file(TemporaryFile::Open());
    Require(fwrite_nid_postfix("0123456789", 1, 10, &file) == 10);
    Require(_Fspos_nid_postfix(&file, nullptr, 4, SEEK_SET) == 0);
    const std::int64_t two = 2;
    errno = 0;
    Require(_Fspos_nid_postfix(&file, &two, -5, SEEK_SET) == -1 && errno == EINVAL);
    Require(ftello_nid_postfix(&file) == 4);
    errno = UntouchedErrno;
    Require(_Fspos_nid_postfix(&file, &two, -3, SEEK_SET) == -1 && errno == UntouchedErrno);
    Require(ftello_nid_postfix(&file) == 4);
    const std::int64_t largest = std::numeric_limits<std::int64_t>::max();
    errno = 0;
    Require(_Fspos_nid_postfix(&file, &largest, 2, SEEK_SET) == -1 && errno == EINVAL);
    for (const int way : {InvalidWay, NegativeWay}) {
        errno = 0;
        Require(_Fspos_nid_postfix(&file, &two, 0, way) == -1 && errno == EINVAL);
        errno = 0;
        Require(_Fspos_nid_postfix(&file, Unmapped(), 0, way) == -1 && errno == EINVAL);
    }
    Require(ftello_nid_postfix(&file) == 4);
    RequireThrow(Fault, [&] { _Fspos_nid_postfix(&file, Unmapped(), 0, SEEK_SET); });
    RequireThrow(Fault, [] { _Fspos_nid_postfix(nullptr, nullptr, 0, SEEK_SET); });
    Require(ftello_nid_postfix(&file) == 4);
    file.Close();
    errno = UntouchedErrno;
    Require(_Fspos_nid_postfix(&file, Unmapped(), 0, SEEK_SET) == -1 && errno == UntouchedErrno);
}

#ifdef _WIN32
void CheckSetPositionOnPipe() {
    constexpr int GuestEspipe = 29;
    int ends[2];
    Require(::_pipe(ends, 4096, _O_BINARY) == 0);
    FileStream reader(::_fdopen(ends[0], "rb"));
    Require(::_write(ends[1], "01", 2) == 2);
    Require(::_close(ends[1]) == 0);
    const std::int64_t two = 2;
    errno = UntouchedErrno;
    Require(_Fspos_nid_postfix(&reader, nullptr, 0, SEEK_CUR) == 0 && errno == UntouchedErrno);
    Require(_Fspos_nid_postfix(&reader, &two, -2, SEEK_CUR) == 0 && errno == UntouchedErrno);
    Require(_Fspos_nid_postfix(&reader, &two, 0, SEEK_CUR) == -1 && errno == GuestEspipe);
    Require(fgetc_nid_postfix(&reader) == '0');
    errno = UntouchedErrno;
    Require(_Fspos_nid_postfix(&reader, nullptr, 0, SEEK_CUR) == -1 && errno == GuestEspipe);
    Require(fgetc_nid_postfix(&reader) == '1');
    reader.Close();
}
#endif

void CheckUnderStreamLock() {
    FileStream file(TemporaryFile::Open());
    Require(fwrite_nid_postfix("0123456789", 1, 10, &file) == 10);
    _Lockfilelock_nid_postfix(&file);
    const std::int64_t five = 5;
    Require(_Fspos_nid_postfix(&file, &five, 0, SEEK_SET) == 0);
    std::int64_t position = 0;
    Require(_Fgpos_nid_postfix(&file, &position) == 0 && position == 5);
    _Unlockfilelock_nid_postfix(&file);
    Require(fgetc_nid_postfix(&file) == '5');
    file.Close();
}

void CheckPendingLowSurrogate() {
    FileStream file(TemporaryFile::Open());
    Require(fputws_nid_postfix(u"\U0001f600X", &file) >= 0);
    rewind_nid_postfix(&file);
    Require(getwc_nid_postfix(&file) == HighSurrogate);
    std::int64_t position = 0;
    RequireThrow(Unsupported, [&] { _Fgpos_nid_postfix(&file, &position); });
    Require(_Fgpos_nid_postfix(&file, nullptr) == SupplementaryBytes);
    Require(getwc_nid_postfix(&file) == LowSurrogate);
    file.Close();
}

}

int main() {
    CheckGetPosition();
    CheckSetPosition();
    CheckSetPositionErrors();
#ifdef _WIN32
    CheckSetPositionOnPipe();
#endif
    CheckUnderStreamLock();
    CheckPendingLowSurrogate();
    std::puts("libc internal file position checks passed");
    return 0;
}
