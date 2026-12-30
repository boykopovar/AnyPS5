#include "prx/libkernel/File/include/File.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "SceTypes.hpp"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <stdexcept>

static void Require(bool value) { if (!value) std::abort(); }

static void CheckRead(const std::string& path, char expected) {
    const int fd = sceKernelOpen(path.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(fd >= 0);
    char value = 0;
    Require(sceKernelRead(fd, &value, 1) == 1 && value == expected);
    Require(sceKernelClose(fd) == 0);
}

int main() {
    const auto host = std::filesystem::canonical(std::filesystem::current_path());
    const auto name = "AnyPS5-Case-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto directory = host / name;
    Require(std::filesystem::create_directories(directory / "Data" / "Nested"));
    { std::ofstream file(directory / "Data" / "Settings.ini"); file << 'x'; }
    auto lower = name;
    for (auto& c : lower) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    CheckRead("/" + lower + "/dAtA/SETTINGS.INI", 'x');
    FileStat stat{};
    Require(sceKernelStat(("/" + lower + "/DATA/settings.INI").c_str(), &stat) == 0);
    Require(chdir_nid_postfix(lower.c_str()) == 0);
    Require(access_nid_postfix("DATA/SETTINGS.ini", 4) == 0);
    auto* stream = fopen_nid_postfix("data\\SETTINGS.INI", "rb");
    char value = 0;
    Require(stream && fread_nid_postfix(&value, 1, 1, stream) == 1 && value == 'x');
    Require(fclose_nid_postfix(stream) == 0);
    Require(chdir_nid_postfix("DATA/../data") == 0);
    CheckRead("settings.INI", 'x');
    Require(chdir_nid_postfix("..") == 0);
    const int created = sceKernelOpen("data/nested/New.DAT", SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL | SCE_KERNEL_O_WRONLY, 0600);
    Require(created >= 0 && sceKernelWrite(created, "y", 1) == 1 && sceKernelClose(created) == 0);
    Require(std::filesystem::exists(directory / "Data" / "Nested" / "New.DAT"));
    CheckRead("DATA/NESTED/new.dat", 'y');
    Require(sceKernelOpen("data/nested/NEW.dat", SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL | SCE_KERNEL_O_WRONLY, 0600) == static_cast<int>(0x80020011u));
    Require(rename_nid_postfix("DATA/NESTED/new.dat", "data/nested/Moved.DAT") == 0);
    Require(remove_nid_postfix("DATA/NESTED/moved.dat") == 0);
    Require(sceKernelOpen("data/nested/missing", SCE_KERNEL_O_RDONLY, 0) == static_cast<int>(0x80020002u));
    AddPathAlias_nid_no_patch("case-mount", (directory / "Data").string().c_str());
    CheckRead("/CASE-MOUNT/settings.INI", 'x');
    const auto data = directory / "Data";
    Require(ResolvePath_nid_no_patch("/case-mount/Absent.bin").native() == (data / "Absent.bin").native());
    Require(ResolvePath_nid_no_patch("/case-mount/Absent/Deeper/File.bin").native() == (data / "Absent" / "Deeper" / "File.bin").native());
    Require(ResolvePath_nid_no_patch("/case-mount/Nested/Absent.bin").native() == (data / "Nested" / "Absent.bin").native());
    Require(ResolvePath_nid_no_patch("/case-mount/Absent/").native() == (data / "Absent" / "").native());
    { std::ofstream file(data / "Absent.bin"); file << 'l'; }
    CheckRead("/case-mount/ABSENT.BIN", 'l');
    std::filesystem::remove(data / "Absent.bin");
    Require(access_nid_postfix("/case-mount/absent.bin", 0) == -1);
    Require(access_nid_postfix("/case-mount-other/Settings.ini", 0) == -1);
    BlockPathAlias_nid_no_patch("CASE-MOUNT");
    Require(access_nid_postfix("/case-mount/settings.ini", 0) == -1);
    AddPathAlias_nid_no_patch("Case-Mount", (directory / "Data").string().c_str());
    CheckRead("/case-MOUNT/settings.INI", 'x');
    RemovePathAlias_nid_no_patch("CASE-mount");
    Require(access_nid_postfix("/case-mount/settings.ini", 0) == -1);
#ifndef _WIN32
    std::filesystem::create_directory_symlink("Data", directory / "Linked");
    CheckRead("linked/SETTINGS.INI", 'x');
    if (!std::filesystem::exists(directory / "Data" / "SETTINGS.INI")) {
        { std::ofstream file(directory / "Data" / "SETTINGS.INI"); file << 'z'; }
        CheckRead("Data/Settings.ini", 'x');
        CheckRead("Data/SETTINGS.INI", 'z');
        Require(sceKernelOpen("data/settings.ini", SCE_KERNEL_O_RDONLY, 0) == static_cast<int>(0x80020002u));
        std::filesystem::remove(directory / "Data" / "SETTINGS.INI");
    }
    std::filesystem::remove(directory / "Data" / "Settings.ini");
    { std::ofstream file(directory / "Data" / "SETTINGS.ini"); file << 'n'; }
    CheckRead("data/settings.ini", 'n');
    std::filesystem::create_symlink("absent", directory / "Dangling");
    Require(sceKernelOpen("dangling", SCE_KERNEL_O_RDONLY, 0) == static_cast<int>(0x80020002u));
#endif
    Require(chdir_nid_postfix("/") == 0);
    Require(std::filesystem::current_path() == host);
    std::filesystem::remove_all(directory);
}
