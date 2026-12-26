#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "RENAMEAT REPLACE: %s (errno %d)\n", message, *__error_nid_postfix());
        std::abort();
    }
}

void Write(const std::string& path, const char* text) {
    const int descriptor = open_nid_postfix(path.c_str(), SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL, 0644);
    Require(descriptor >= 0, "create failed");
    Require(write_nid_postfix(descriptor, text, 3) == 3, "write failed");
    Require(close_nid_postfix(descriptor) == 0, "close failed");
}

std::string Read(int descriptor) {
    char text[4]{};
    Require(read_nid_postfix(descriptor, text, 3) == 3, "read failed");
    return text;
}

std::string ReadPath(const std::string& path) {
    const int descriptor = open_nid_postfix(path.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(descriptor >= 0, "open failed");
    const auto text = Read(descriptor);
    Require(close_nid_postfix(descriptor) == 0, "close failed");
    return text;
}

}

int main() {
    const std::string root = "anyps5-renameat-replace-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::string incoming = root + "/incoming";
    const std::string occupied = root + "/occupied";
    Require(mkdir_nid_postfix(root.c_str(), 0755) == 0, "mkdir root failed");
    const int directory = open_nid_postfix(root.c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0, "open root failed");

    Write(occupied, "old");
    Write(incoming, "new");
    Require(chmod_nid_postfix(occupied.c_str(), 0444) == 0, "chmod failed");
    Require(renameat_nid_postfix(directory, "incoming", directory, "occupied") == 0, "renameat over a read-only file failed");
    Require(!std::filesystem::exists(incoming), "renameat over a read-only file left the source");
    Require(ReadPath(occupied) == "new", "renameat over a read-only file kept the old contents");

    Write(incoming, "two");
    const int held = open_nid_postfix(occupied.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(held >= 0, "open destination failed");
    Require(renameat_nid_postfix(directory, "incoming", directory, "occupied") == 0, "renameat over an open file failed");
    Require(!std::filesystem::exists(incoming), "renameat over an open file left the source");
    Require(ReadPath(occupied) == "two", "renameat over an open file kept the old contents");
    Require(Read(held) == "new", "the open descriptor must keep the replaced file");
    Require(close_nid_postfix(held) == 0, "close destination failed");

    Require(mkdir_nid_postfix((root + "/source").c_str(), 0755) == 0, "mkdir source failed");
    Require(mkdir_nid_postfix((root + "/target").c_str(), 0755) == 0, "mkdir target failed");
    Write(root + "/source/item", "dir");
    Require(renameat_nid_postfix(directory, "source", directory, "target") == 0, "renameat over an empty directory failed");
    Require(ReadPath(root + "/target/item") == "dir", "renameat over an empty directory lost its contents");
    Require(mkdir_nid_postfix((root + "/source").c_str(), 0755) == 0, "mkdir source again failed");
    Require(renameat_nid_postfix(directory, "source", directory, "target") == -1 && *__error_nid_postfix() == 66,
        "renameat over a directory with entries must return ENOTEMPTY");

    Require(close_nid_postfix(directory) == 0, "close root failed");
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::puts("GuestRenameatReplace tests passed");
    return 0;
}
