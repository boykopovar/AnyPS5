#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestDirectory.hpp"
#include "AppArchiveFixture.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Directory link type check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static constexpr std::uint8_t TypeDirectory = 4;
static constexpr std::uint8_t TypeRegular = 8;
static constexpr std::uint8_t TypeLink = 10;

static std::map<std::string, std::uint8_t> Types(const char* path) {
    const int directory = sceKernelOpen(path, SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    std::array<char, 4096> buffer{};
    std::map<std::string, std::uint8_t> types;
    for (;;) {
        const int read = sceKernelGetdents(directory, buffer.data(), static_cast<int>(buffer.size()));
        Require(read >= 0);
        if (read == 0) break;
        for (int offset = 0; offset < read;) {
            std::uint16_t recordLength = 0;
            std::memcpy(&recordLength, buffer.data() + offset + 4, sizeof(recordLength));
            Require(recordLength != 0 && offset + recordLength <= read);
            types[std::string(buffer.data() + offset + 8)] = static_cast<std::uint8_t>(buffer[offset + 6]);
            offset += recordLength;
        }
    }
    Require(sceKernelClose(directory) == 0);
    return types;
}

static std::map<std::string, std::uint8_t> ReadTypes(void* directory) {
    std::map<std::string, std::uint8_t> types;
    errno = 0;
    while (const auto* entry = readdir_nid_postfix(directory)) types[entry->name] = entry->type;
    Require(errno == 0);
    return types;
}

static std::map<std::string, std::uint8_t> StreamTypes(const char* path) {
    void* directory = opendir_nid_postfix(path);
    Require(directory != nullptr);
    auto types = ReadTypes(directory);
    Require(closedir_nid_postfix(directory) == 0);
    return types;
}

int main(int argc, char** argv) {
    const bool archive = argc == 2 && std::strcmp(argv[1], "archive") == 0;
    Require(argc == 1 || archive);
    const auto root = std::filesystem::temp_directory_path() /
        ("anyps5-directory-link-types-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directories(root / "app0" / "real"));
    Require(std::filesystem::create_directories(root / "dump" / "packed"));
    Require(std::filesystem::create_directories(root / "data"));
    { std::ofstream stream(root / "dump" / "eboot.bin", std::ios::binary); stream << "x"; }
    std::filesystem::create_directory_symlink(root / "dump" / "packed", root / "app0" / "packed");
    std::filesystem::create_symlink(root / "dump" / "eboot.bin", root / "app0" / "eboot.bin");
    std::filesystem::create_symlink(root / "dump" / "missing", root / "app0" / "dangling");
    std::filesystem::create_symlink("/dev/null", root / "app0" / "device");
    std::filesystem::create_symlink(root / "dump" / "eboot.bin", root / "dump" / "packed" / "nested");
    std::filesystem::create_symlink(root / "dump" / "eboot.bin", root / "app0" / "real" / "nested");
    std::filesystem::create_directory_symlink(root / "dump" / "packed", root / "data" / "saved");
    if (archive) AppArchiveFixture::WriteArchive(root / "app0.zar", {{"archived.txt", {'z'}}, {"real/archived.txt", {'z'}}});
    std::filesystem::current_path(root);

    for (const auto list : {&Types, &StreamTypes}) {
        auto app0 = list("/app0");
        Require(app0.contains("archived.txt") == archive);
        Require(app0.contains("real") && app0["real"] == TypeDirectory);
        Require(app0.contains("packed") && app0["packed"] == TypeDirectory);
        Require(app0.contains("eboot.bin") && app0["eboot.bin"] == TypeRegular);
        Require(app0.contains("dangling") && app0["dangling"] == TypeLink);
        Require(app0.contains("device") && app0["device"] == TypeLink);

        auto packed = list("/app0/packed");
        Require(packed.contains("nested") && packed["nested"] == TypeLink);

        auto data = list("/data");
        Require(data.contains("saved") && data["saved"] == TypeLink);
    }

    if (archive) {
        void* directory = opendir_nid_postfix("/app0/real");
        Require(directory != nullptr);
        Require(ReadTypes(directory)["nested"] == TypeRegular);
        std::filesystem::remove_all(root / "app0" / "real");
        std::filesystem::create_directory_symlink(root / "dump" / "packed", root / "app0" / "real");
        rewinddir_nid_postfix(directory);
        Require(ReadTypes(directory)["nested"] == TypeLink);
        Require(closedir_nid_postfix(directory) == 0);
    }

    std::error_code error;
    std::filesystem::current_path(std::filesystem::temp_directory_path(), error);
    std::filesystem::remove_all(root, error);
    std::puts("directory link type tests passed");
    return 0;
}
