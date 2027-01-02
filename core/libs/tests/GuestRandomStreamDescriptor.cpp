#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define Require(condition) RequireAt((condition), __LINE__)

static void RequireAt(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "failed at line %d, errno %d\n", line, *__error_nid_postfix());
    std::fflush(stderr);
    std::_Exit(1);
}

static constexpr std::uint32_t FileTypeMask = 0170000;
static constexpr std::uint32_t CharacterDevice = 0020000;
static constexpr int GuestEbadf = 9;
static constexpr char Text[] = "plain file";
static constexpr std::int64_t TextLength = sizeof(Text) - 1;

static bool HoldsEntropy(const std::array<unsigned char, 64>& bytes) {
    return std::any_of(bytes.begin(), bytes.end(), [](unsigned char byte) { return byte != 0; });
}

static void RequireReadsEntropy(int descriptor) {
    std::array<unsigned char, 64> bytes{};
    Require(read_nid_postfix(descriptor, bytes.data(), bytes.size()) == static_cast<std::int64_t>(bytes.size()));
    Require(HoldsEntropy(bytes));
}

static void RequireStreamsEntropy(FileStream* stream) {
    std::array<unsigned char, 64> bytes{};
    Require(fread_nid_postfix(bytes.data(), 1, bytes.size(), stream) == bytes.size());
    Require(HoldsEntropy(bytes));
    Require(fgetc_nid_postfix(stream) >= 0);
    Require(feof_nid_postfix(stream) == 0 && ferror_nid_postfix(stream) == 0);
}

static void RequireReadsText(int descriptor) {
    std::array<char, 64> bytes{};
    Require(read_nid_postfix(descriptor, bytes.data(), bytes.size()) == TextLength);
    Require(std::memcmp(bytes.data(), Text, sizeof(Text) - 1) == 0);
}

static void CheckStreamDescriptor(const char* device, const char* file) {
    FileStream* const stream = fopen_nid_postfix(device, "rb");
    Require(stream != nullptr);
    *__error_nid_postfix() = 71;
    const int descriptor = fileno_nid_postfix(stream);
    Require(descriptor > 2 && fileno_unlocked_nid_postfix(stream) == descriptor && *__error_nid_postfix() == 71);
    FileStat status{};
    Require(_fstat_nid_postfix(descriptor, &status) == 0 && (status.st_mode & FileTypeMask) == CharacterDevice);
    Require(setvbuf_nid_postfix(stream, nullptr, 2, 0) == 0);
    RequireStreamsEntropy(stream);
    RequireReadsEntropy(descriptor);
    const int duplicate = dup_nid_postfix(descriptor);
    Require(duplicate >= 0);
    Require(fclose_nid_postfix(stream) == 0);
    std::array<unsigned char, 64> bytes{};
    Require(read_nid_postfix(descriptor, bytes.data(), bytes.size()) == -1 && *__error_nid_postfix() == GuestEbadf);
    RequireReadsEntropy(duplicate);
    const int reused = open_nid_postfix(file, 0, 0);
    Require(reused == descriptor);
    RequireReadsText(reused);
    Require(close_nid_postfix(reused) == 0 && close_nid_postfix(duplicate) == 0);
}

static void CheckStreamFromDescriptor(const char* device) {
    const int descriptor = open_nid_postfix(device, 0, 0);
    Require(descriptor >= 0);
    FileStream* const stream = fdopen_nid_postfix(descriptor, "rb");
    Require(stream != nullptr && fileno_nid_postfix(stream) == descriptor);
    RequireStreamsEntropy(stream);
    RequireReadsEntropy(descriptor);
    Require(fclose_nid_postfix(stream) == 0);
    std::array<unsigned char, 64> bytes{};
    Require(read_nid_postfix(descriptor, bytes.data(), bytes.size()) == -1 && *__error_nid_postfix() == GuestEbadf);
}

static void CheckReopen(const char* device, const char* file) {
    FileStream* stream = fopen_nid_postfix(file, "rb");
    Require(stream != nullptr);
    stream = freopen_nid_postfix(device, "rb", stream);
    Require(stream != nullptr);
    RequireReadsEntropy(fileno_nid_postfix(stream));
    RequireStreamsEntropy(stream);
    stream = freopen_nid_postfix(file, "rb", stream);
    Require(stream != nullptr);
    RequireReadsText(fileno_nid_postfix(stream));
    Require(fclose_nid_postfix(stream) == 0);
}

int main(int argc, char** argv) {
    Require(argc == 2);
    const char* const file = argv[1];
    FileStream* const text = fopen_nid_postfix(file, "wb");
    Require(text != nullptr && fwrite_nid_postfix(Text, 1, sizeof(Text) - 1, text) == sizeof(Text) - 1 && fclose_nid_postfix(text) == 0);
    for (const char* device : {"/dev/urandom", "/dev/random"}) {
        CheckStreamDescriptor(device, file);
        CheckStreamFromDescriptor(device);
        CheckReopen(device, file);
    }
    Require(unlink_nid_postfix(file) == 0);
    return 0;
}
