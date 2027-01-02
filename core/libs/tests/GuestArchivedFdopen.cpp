#include "AppArchiveFixture.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#define Require(condition) RequireAt((condition), __LINE__)

static void RequireAt(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "failed at line %d, errno %d\n", line, *__error_nid_postfix());
    std::fflush(stderr);
    std::_Exit(1);
}

static constexpr int GuestEbadf = 9;
static constexpr std::size_t FileSize = 200000;
static constexpr std::size_t Skipped = 70001;

static void CheckRead(const std::vector<char>& expected) {
    const int descriptor = open_nid_postfix("/app0/data/blob.bin", 0, 0);
    Require(descriptor >= 0);
    std::vector<char> bytes(FileSize + 1);
    Require(read_nid_postfix(descriptor, bytes.data(), Skipped) == static_cast<std::int64_t>(Skipped));
    FileStream* const stream = fdopen_nid_postfix(descriptor, "rb");
    Require(stream != nullptr && fileno_nid_postfix(stream) == descriptor);
    Require(ftell_nid_postfix(stream) == static_cast<long>(Skipped));
    const std::size_t rest = FileSize - Skipped;
    Require(fread_nid_postfix(bytes.data(), 1, bytes.size(), stream) == rest);
    Require(std::equal(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(rest), expected.begin() + static_cast<std::ptrdiff_t>(Skipped)));
    Require(feof_nid_postfix(stream) != 0 && ferror_nid_postfix(stream) == 0);
    Require(fseek_nid_postfix(stream, 5, 0) == 0 && fgetc_nid_postfix(stream) == static_cast<unsigned char>(expected[5]));
    FileStat status{};
    Require(_fstat_nid_postfix(descriptor, &status) == 0 && status.st_size == static_cast<std::int64_t>(FileSize));
    Require(fclose_nid_postfix(stream) == 0);
    Require(read_nid_postfix(descriptor, bytes.data(), 1) == -1 && *__error_nid_postfix() == GuestEbadf);
}

static void CheckWriteRefused() {
    const int descriptor = open_nid_postfix("/app0/data/blob.bin", 0, 0);
    Require(descriptor >= 0);
    FileStream* const stream = fdopen_nid_postfix(descriptor, "r");
    Require(stream != nullptr);
    Require(fputc_nid_postfix('x', stream) == -1 && ferror_nid_postfix(stream) != 0);
    Require(fclose_nid_postfix(stream) == 0);
}

static void CheckEmpty() {
    const int descriptor = open_nid_postfix("/app0/data/empty.bin", 0, 0);
    Require(descriptor >= 0);
    FileStream* const stream = fdopen_nid_postfix(descriptor, "rb");
    Require(stream != nullptr && fgetc_nid_postfix(stream) == -1 && feof_nid_postfix(stream) != 0);
    Require(fclose_nid_postfix(stream) == 0);
}

int main() {
    const auto root = AppArchiveFixture::EnterFreshRoot("anyps5-archived-fdopen");
    const auto expected = AppArchiveFixture::Pattern(FileSize);
    AppArchiveFixture::WriteArchive(root / "app0.zar", {{"data/blob.bin", expected}, {"data/empty.bin", {}}});
    CheckRead(expected);
    CheckWriteRefused();
    CheckEmpty();
    std::error_code error;
    std::filesystem::current_path(std::filesystem::temp_directory_path(), error);
    std::filesystem::remove_all(root, error);
    return 0;
}
