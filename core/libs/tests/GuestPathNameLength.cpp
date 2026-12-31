#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <filesystem>
#include <string>

namespace {

constexpr int ErrorNoEntry = 2;
constexpr int ErrorNameTooLong = 63;

void Require(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "%s (errno %d)\n", what, *__error_nid_postfix());
    std::abort();
}

bool Fails(long result, int error) { return result == -1 && *__error_nid_postfix() == error; }

bool TooLong(const std::string& path) {
    unsigned char status[256];
    return Fails(stat_nid_postfix(path.c_str(), reinterpret_cast<FileStat*>(status)), ErrorNameTooLong);
}

void RequireSceTooLong(const std::string& path, const char* what) {
    unsigned char status[256];
    const char* name = path.c_str();
    const int results[] = {sceKernelStat(name, reinterpret_cast<FileStat*>(status)), sceKernelUnlink(name), sceKernelMkdir(name, 0755), sceKernelRmdir(name), sceKernelChmod_nid_postfix(name, 0644), sceKernelTruncate_nid_postfix(name, 0), sceKernelUtimes_nid_postfix(name, nullptr)};
    const char* calls[] = {"sceKernelStat", "sceKernelUnlink", "sceKernelMkdir", "sceKernelRmdir", "sceKernelChmod", "sceKernelTruncate", "sceKernelUtimes"};
    for (int index = 0; index < 7; ++index) {
        if (results[index] == SCE_KERNEL_ERROR_ENAMETOOLONG) continue;
        std::fprintf(stderr, "%s: %s returned 0x%X\n", what, calls[index], static_cast<unsigned>(results[index]));
        std::abort();
    }
}

}

int main() {
    unsigned char status[256];
    const std::string longName(256, 'n');
    const std::string longPath(1100, 'p');
    const std::string maxName(255, 'm');
    Require(Fails(stat_nid_postfix(longName.c_str(), reinterpret_cast<FileStat*>(status)), ErrorNameTooLong), "stat of a name above NAME_MAX (255) must fail with ENAMETOOLONG (63)");
    rmdir_nid_postfix("anyps5_name_length");

    Require(mkdir_nid_postfix("anyps5_name_length", 0755) == 0, "mkdir of the test directory failed");
    Require(Fails(stat_nid_postfix(("anyps5_name_length/" + longName).c_str(), reinterpret_cast<FileStat*>(status)), ErrorNameTooLong), "stat of a long final component below an existing directory must fail with ENAMETOOLONG (63)");
    Require(Fails(stat_nid_postfix(("anyps5_name_length/missing/" + longName).c_str(), reinterpret_cast<FileStat*>(status)), ErrorNoEntry), "stat of a long component below a missing directory must fail with ENOENT (2), the lookup stops there first");
    const std::string below = "anyps5_name_length/";
    const std::string name255(255, 'n');
    Require(!TooLong(below + name255), "a final component of exactly 255 bytes must not be too long");
    Require(!TooLong(below + name255 + "/x"), "a middle component of exactly 255 bytes must not be too long");
    Require(TooLong(below + longName + "/x"), "a middle component of 256 bytes must fail with ENAMETOOLONG (63)");
    Require(TooLong(below + longName + "/"), "a long component followed by a trailing slash must fail with ENAMETOOLONG (63)");
    Require(TooLong(below + std::string(200, 'n') + "\\" + std::string(100, 'n')), "a backslash is a name character for NAME_MAX, so a 301-byte name containing one must fail with ENAMETOOLONG (63)");
    Require(!TooLong(below + std::string(127, 'n') + "\\" + std::string(127, 'n')), "a 255-byte name containing a backslash must not be too long");
    std::string undecodable = longName;
    undecodable[100] = '\xff';
    Require(TooLong(below + undecodable), "a 256-byte component containing a byte that is not UTF-8 must fail with ENAMETOOLONG (63)");
    Require(Fails(access_nid_postfix((below + undecodable).c_str(), 0), ErrorNameTooLong), "access of a 256-byte component containing a byte that is not UTF-8 must fail with ENAMETOOLONG (63)");
#ifdef _WIN32
    const std::string native = std::filesystem::current_path().make_preferred().string() + "\\anyps5_name_length\\";
    Require(!TooLong(native + std::string(200, 'n') + "\\" + std::string(100, 'n')), "a backslash separates components of a native Windows path, so 200 + 100 bytes around it must not be too long");
    Require(TooLong(native + longName + "\\x"), "a 256-byte component of a native Windows path must fail with ENAMETOOLONG (63)");
    Require(TooLong(native + undecodable), "a 256-byte component of a native Windows path containing a byte that is not UTF-8 must fail with ENAMETOOLONG (63)");
    Require(!TooLong(native + std::string(200, 'n') + "\\" + undecodable.substr(0, 101)), "a backslash separates components of a native Windows path containing a byte that is not UTF-8, so 200 + 101 bytes around it must not be too long");
    const std::string slashed = std::filesystem::current_path().generic_string() + "/anyps5_name_length/";
    Require(!TooLong(slashed + std::string(200, 'n') + "\\" + undecodable.substr(0, 101)), "a backslash separates components of a native Windows path written with slashes containing a byte that is not UTF-8, so 200 + 101 bytes around it must not be too long");
    Require(TooLong("//" + below + std::string(200, 'n') + "\\" + std::string(101, 'n')), "two leading slashes do not make a path native, so a 302-byte name containing a backslash must fail with ENAMETOOLONG (63)");
    Require(TooLong("//" + below + std::string(200, 'n') + "\\" + undecodable.substr(0, 101)), "two leading slashes do not make a path that is not UTF-8 native either, so a 302-byte name containing a backslash must fail with ENAMETOOLONG (63)");
    Require(TooLong(std::string("\xff:\\") + std::string(200, 'n') + "\\" + std::string(200, 'n')), "only an ASCII letter before a colon makes a path that is not UTF-8 a native drive path, so the backslashes of this one are name characters and its 404-byte name must fail with ENAMETOOLONG (63)");
#endif
    const std::string block = name255 + "/";
#ifndef __APPLE__
    Require(!TooLong(block + block + block + name255), "a path of exactly 1023 bytes must not be too long");
#endif
    Require(TooLong(block + block + block + block), "a path of exactly 1024 bytes must fail with ENAMETOOLONG (63)");
    RequireSceTooLong(block + block + block + block, "the sce path calls must fail a path of exactly 1024 bytes with SCE_KERNEL_ERROR_ENAMETOOLONG");
    Require(rmdir_nid_postfix("anyps5_name_length") == 0, "rmdir of the test directory failed");
    Require(Fails(stat_nid_postfix((longName + "/x").c_str(), reinterpret_cast<FileStat*>(status)), ErrorNameTooLong), "stat of a long first component must fail with ENAMETOOLONG (63)");
    Require(Fails(stat_nid_postfix(longPath.c_str(), reinterpret_cast<FileStat*>(status)), ErrorNameTooLong), "stat of a path of 1100 bytes must fail with ENAMETOOLONG (63)");
    RequireSceTooLong(longPath, "the sce path calls must fail a path of 1100 bytes with SCE_KERNEL_ERROR_ENAMETOOLONG");
    Require(Fails(access_nid_postfix(longName.c_str(), 0), ErrorNameTooLong), "access of a long name must fail with ENAMETOOLONG (63)");
    Require(Fails(chflags_nid_postfix(longName.c_str(), 0), ErrorNameTooLong), "chflags of a long name must fail with ENAMETOOLONG (63)");
    Require(Fails(unlink_nid_postfix(longName.c_str()), ErrorNameTooLong), "unlink of a long name must fail with ENAMETOOLONG (63)");
    Require(Fails(mkdir_nid_postfix(longName.c_str(), 0755), ErrorNameTooLong), "mkdir of a long name must fail with ENAMETOOLONG (63)");
    Require(Fails(rmdir_nid_postfix(longName.c_str()), ErrorNameTooLong), "rmdir of a long name must fail with ENAMETOOLONG (63)");
    Require(Fails(open_nid_postfix(longName.c_str(), 0, 0), ErrorNameTooLong), "open of a long name must fail with ENAMETOOLONG (63)");
    Require(Fails(rename_nid_postfix(longName.c_str(), "anyps5_name_length_target"), ErrorNameTooLong), "rename from a long name must fail with ENAMETOOLONG (63)");
    Require(Fails(rename_nid_postfix("anyps5_name_length_source", longName.c_str()), ErrorNameTooLong), "rename to a long name must fail with ENAMETOOLONG (63)");
    {
        std::ofstream blocker("anyps5_name_length_blocker");
        blocker << "x";
        Require(blocker.good(), "creating the blocker file failed");
    }
    Require(Fails(rename_nid_postfix("anyps5_name_length_source", "anyps5_name_length_blocker/../anyps5_name_length_target"), ErrorNoEntry), "rename from a missing source must fail with ENOENT (2) before the destination is looked up");
    Require(unlink_nid_postfix("anyps5_name_length_blocker") == 0, "unlink of the blocker file failed");

    Require(Fails(stat_nid_postfix(maxName.c_str(), reinterpret_cast<FileStat*>(status)), ErrorNoEntry), "a name of exactly 255 bytes is not too long");
    return 0;
}
