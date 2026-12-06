#include "prx/libScePngParser/include/InventoryExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libSceSysmodule/include/Api.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "png parser export test failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

struct GuestString {
    union {
        char inline_[16];
        const char* data;
    };
    std::uint64_t size;
    std::uint64_t capacity;
};
static_assert(sizeof(GuestString) == 0x20);

struct Value {
    std::int32_t type;
    std::int64_t size;
    std::int64_t payload;
};
static_assert(sizeof(Value) == 0x18);

std::uint32_t Crc(const std::string& bytes) {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const char byte : bytes) {
        crc ^= static_cast<std::uint8_t>(byte);
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return crc ^ 0xFFFFFFFFu;
}

std::string BigEndian(std::uint32_t value) {
    std::string bytes(4, '\0');
    for (int i = 0; i < 4; ++i)
        bytes[i] = static_cast<char>(value >> (24 - 8 * i));
    return bytes;
}

std::string Chunk(const std::string& type, const std::string& data) {
    return BigEndian(static_cast<std::uint32_t>(data.size())) + type + data + BigEndian(Crc(type + data));
}

std::string ValidPng() {
    std::string header = BigEndian(1u) + BigEndian(1u);
    header += static_cast<char>(8);
    header += static_cast<char>(2);
    header += std::string(3, '\0');
    std::string file("\x89PNG\r\n\x1a\n", 8);
    file += Chunk("IHDR", header);
    file += Chunk("IDAT", std::string("\x78\x9c\x63\x00\x00\x00\x01\x00\x01", 9));
    file += Chunk("IEND", "");
    return file;
}

std::string Write(const std::string& path, const std::string& bytes) {
    std::filesystem::create_directories(std::filesystem::path(path).parent_path().empty() ? std::filesystem::path(".") : std::filesystem::path(path).parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    Require(file.good());
    return path;
}

void TestInitialize() {
    const int result = _ZN23sceMetadataReaderWriter9pngParser19pngParserInitializeEv();
    Require(result == 0);
}

void TestMultipleInitializeCalls() {
    for (int i = 0; i < 5; ++i) {
        const int result = _ZN23sceMetadataReaderWriter9pngParser19pngParserInitializeEv();
        Require(result == 0);
    }
}

void TestExtractThumbnailNullPath() {
    const std::string testDir = "png_parser_export_tests";
    std::filesystem::create_directories(testDir);

    struct Thumbnail {
        std::uint32_t width;
        std::uint32_t height;
        std::uint32_t format;
        std::uint64_t data;
    };
    Thumbnail thumb{};

    const int result = _ZN23sceMetadataReaderWriter9pngParser25pngParserExtractThumbnailERKSsRNS_9ThumbnailE(nullptr, &thumb);
    Require(result == static_cast<int>(0x809D4019u));

    std::filesystem::remove_all(testDir);
}

void TestExtractThumbnailNullThumbnail() {
    const std::string testDir = "png_parser_export_tests";
    std::filesystem::create_directories(testDir);

    const std::string pngPath = Write(testDir + "/test.png", ValidPng());
    GuestString pathStr{};
    pathStr.size = pngPath.size();
    if (pngPath.size() <= 15) {
        pngPath.copy(pathStr.inline_, pngPath.size());
        pathStr.capacity = 15;
    }

    const int result = _ZN23sceMetadataReaderWriter9pngParser25pngParserExtractThumbnailERKSsRNS_9ThumbnailE(&pathStr, nullptr);
    Require(result == static_cast<int>(0x809D4019u));

    std::filesystem::remove_all(testDir);
}

void TestExtractThumbnailValidPng() {
    const std::string testDir = "png_parser_export_tests";
    std::filesystem::create_directories(testDir);

    const std::string pngPath = Write(testDir + "/test.png", ValidPng());
    GuestString pathStr{};
    pathStr.size = pngPath.size();
    if (pngPath.size() <= 15) {
        pngPath.copy(pathStr.inline_, pngPath.size());
        pathStr.capacity = 15;
    }

    struct Thumbnail {
        std::uint32_t width;
        std::uint32_t height;
        std::uint32_t format;
        std::uint64_t data;
    };
    Thumbnail thumb{};

    const int result = _ZN23sceMetadataReaderWriter9pngParser25pngParserExtractThumbnailERKSsRNS_9ThumbnailE(&pathStr, &thumb);
    Require(result == static_cast<int>(0x809D4019u));

    std::filesystem::remove_all(testDir);
}

void TestExtractThumbnailInvalidPng() {
    const std::string testDir = "png_parser_export_tests";
    std::filesystem::create_directories(testDir);

    const std::string pngPath = Write(testDir + "/invalid.png", "not a png");
    GuestString pathStr{};
    pathStr.size = pngPath.size();
    if (pngPath.size() <= 15) {
        pngPath.copy(pathStr.inline_, pngPath.size());
        pathStr.capacity = 15;
    }

    struct Thumbnail {
        std::uint32_t width;
        std::uint32_t height;
        std::uint32_t format;
        std::uint64_t data;
    };
    Thumbnail thumb{};

    const int result = _ZN23sceMetadataReaderWriter9pngParser25pngParserExtractThumbnailERKSsRNS_9ThumbnailE(&pathStr, &thumb);
    Require(result == static_cast<int>(0x809D4019u));

    std::filesystem::remove_all(testDir);
}

void TestExtractThumbnailMissingFile() {
    const std::string testDir = "png_parser_export_tests";
    std::filesystem::create_directories(testDir);

    const std::string missingPath = testDir + "/missing.png";
    GuestString pathStr{};
    pathStr.size = missingPath.size();
    if (missingPath.size() <= 15) {
        missingPath.copy(pathStr.inline_, missingPath.size());
        pathStr.capacity = 15;
    }

    struct Thumbnail {
        std::uint32_t width;
        std::uint32_t height;
        std::uint32_t format;
        std::uint64_t data;
    };
    Thumbnail thumb{};

    const int result = _ZN23sceMetadataReaderWriter9pngParser25pngParserExtractThumbnailERKSsRNS_9ThumbnailE(&pathStr, &thumb);
    Require(result == static_cast<int>(0x809D4019u));

    std::filesystem::remove_all(testDir);
}

}

int main() {
    TestInitialize();
    TestMultipleInitializeCalls();
    TestExtractThumbnailNullPath();
    TestExtractThumbnailNullThumbnail();
    TestExtractThumbnailValidPng();
    TestExtractThumbnailInvalidPng();
    TestExtractThumbnailMissingFile();

    std::fprintf(stdout, "All PNG parser export tests passed!\n");
    return 0;
}
