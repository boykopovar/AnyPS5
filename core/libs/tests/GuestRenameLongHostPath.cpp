#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "tests/LongHostDirectory.hpp"
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#ifdef _WIN32
#include <windows.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "RENAME LONG HOST PATH: %s (errno %d)\n", message, *__error_nid_postfix());
    std::fflush(stderr);
    std::_Exit(1);
}

bool Fails(int result, int error) {
    return result == -1 && *__error_nid_postfix() == error;
}

std::string RealPath(const std::string& path) {
    std::array<char, 1024> resolved{};
    return realpath_nid_postfix(path.c_str(), resolved.data()) == nullptr ? std::string() : std::string(resolved.data());
}

void CheckDirectories(const std::string& folder) {
    const auto from = folder + "/from";
    const auto to = folder + "/to";
    const auto inside = from + "/inside";
    const auto file = from + "/file";
    Require(mkdir_nid_postfix(from.c_str(), 0755) == 0, "mkdir failed");
    const int created = open_nid_postfix(file.c_str(), SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT, 0644);
    Require(created >= 0 && close_nid_postfix(created) == 0, "create failed");
    Require(RealPath(file) == file, "realpath of the file failed");
    Require(RealPath(folder + "/./from/../from/file") == file, "realpath with dots failed");
    Require(RealPath(folder + "/absent").empty() && *__error_nid_postfix() == 2, "realpath of an absent file did not fail with ENOENT");
    Require(Fails(rename_nid_postfix(from.c_str(), inside.c_str()), 22), "rename into itself did not fail with EINVAL");
    Require(rename_nid_postfix(from.c_str(), to.c_str()) == 0, "rename of a directory failed");
    Require(mkdir_nid_postfix(from.c_str(), 0755) == 0, "mkdir of the replaced directory failed");
    Require(rename_nid_postfix(to.c_str(), from.c_str()) == 0, "rename over an empty directory failed");
    Require(sceKernelRename(from.c_str(), to.c_str()) == 0, "sceKernelRename of a directory failed");
    const int directory = open_nid_postfix(folder.c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0, "open of the folder failed");
    Require(Fails(renameat_nid_postfix(directory, "to", directory, "to/inside"), 22), "renameat into itself did not fail with EINVAL");
    Require(renameat_nid_postfix(directory, "to", directory, "from") == 0, "renameat of a directory failed");
    Require(close_nid_postfix(directory) == 0, "close of the folder failed");
    Require(unlink_nid_postfix(file.c_str()) == 0, "the moved file is missing");
    Require(rmdir_nid_postfix(from.c_str()) == 0, "rmdir failed");
}

#ifdef _WIN32
void CheckJunction(const std::filesystem::path& root, const std::string& folder) {
    Require(mkdir_nid_postfix((folder + "/target").c_str(), 0755) == 0, "mkdir of the junction target failed");
    const auto command = L"mklink /J \"" + (root / "link").wstring() + L"\" \"" + (root / "target").wstring() + L"\" >nul";
    Require(_wsystem(command.c_str()) == 0, "mklink failed");
    const int directory = open_nid_postfix(folder.c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0, "open of the folder failed");
    Require(renameat_nid_postfix(directory, "link", directory, "target/link") == 0, "renameat of a junction into its target failed");
    Require(rename_nid_postfix((folder + "/target/link").c_str(), (folder + "/link").c_str()) == 0, "rename of a junction out of its target failed");
    Require(rename_nid_postfix((folder + "/link").c_str(), (folder + "/target/link").c_str()) == 0, "rename of a junction into its target failed");
    Require(close_nid_postfix(directory) == 0, "close of the folder failed");
    Require(RemoveDirectoryW((root / "target" / "link").c_str()) && RemoveDirectoryW((root / "target").c_str()), "cannot remove the junction");
}
#endif

}

int main() {
    const auto root = std::filesystem::absolute("anyps5-rename-long-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directory(root), "cannot create the fixture");
    AddPathAlias_nid_no_patch("/long-rename", root.string().c_str());
    CheckDirectories("/long-rename");
#ifdef _WIN32
    CheckJunction(root, "/long-rename");
#endif
    {
        LongHostDirectory directory(root);
        auto folder = directory.GuestFile("/long-rename", "");
        folder.pop_back();
        Require(ResolvePath_nid_no_patch(folder.c_str()).native().size() > WindowsMaxDirectoryPathLength, "the fixture is not long");
        CheckDirectories(folder);
    }
    RemovePathAlias_nid_no_patch("/long-rename");
    std::filesystem::remove(root);
    return 0;
}
