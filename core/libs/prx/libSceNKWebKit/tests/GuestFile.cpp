#include "prx/libSceNKWebKit/src/GuestFile.hpp"

#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

using NKWebKit::IsGuestDevice;
using NKWebKit::StaysInGuestFolder;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "libSceNKWebKit guest file check failed at line %d\n", line);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

class Folders {
public:
    Folders() {
        removeAll();
        for (const auto& folder : {root / "mount", outside}) {
            std::filesystem::create_directories(folder);
            std::ofstream(folder / "a.txt") << "a";
        }
        Link(root / "mount" / "link", outside);
        Link(root / "linked", outside);
        Link(linkInRoot, outside);
        AddPathAlias_nid_no_patch("/mount/deep", (outside).string().c_str());
        AddPathAlias_nid_no_patch("/mount", (root / "mount").string().c_str());
        AddPathAlias_nid_no_patch("/linked", (root / "linked").string().c_str());
    }
    Folders(const Folders&) = delete;
    Folders& operator=(const Folders&) = delete;
    ~Folders() {
        for (const auto* prefix : {"/mount/deep", "/mount", "/linked"}) RemovePathAlias_nid_no_patch(prefix);
        removeAll();
    }

    const std::filesystem::path root = std::filesystem::absolute("nkwebkit-guest-files");
    const std::filesystem::path outside = std::filesystem::temp_directory_path() / "nkwebkit-guest-outside";
    const std::filesystem::path linkInRoot = std::filesystem::absolute("nkwebkit-guest-link");

private:
    void removeAll() const {
        std::error_code error;
        std::filesystem::remove(root / "mount" / "link", error);
        std::filesystem::remove(root / "linked", error);
        std::filesystem::remove(linkInRoot, error);
        std::filesystem::remove_all(root, error);
        std::filesystem::remove_all(outside, error);
    }

    static void Link(const std::filesystem::path& link, const std::filesystem::path& target) {
#ifdef _WIN32
        Require(_wsystem((L"cmd /c mklink /J \"" + link.wstring() + L"\" \"" + target.wstring() + L"\" >nul").c_str()) == 0);
#else
        std::filesystem::create_directory_symlink(target, link);
#endif
    }
};

void TestGuestPaths() {
    for (const auto* path : {"/mount/a.txt", "/mount/./deep/../a.txt", "/mount/../mount/a.txt", "\\mount\\a.txt", "/mount/missing.txt", "/linked/a.txt", "/mount/deep/a.txt", "/nkwebkit-guest-link/a.txt"})
        Require(StaysInGuestFolder(path));
    for (const auto* path : {"", "a.txt", "mount/a.txt", "../mount/a.txt", "//mount/a.txt", "\\\\mount\\a.txt", "/mount/link/a.txt"}) Require(!StaysInGuestFolder(path));
}

void TestHostPaths([[maybe_unused]] const Folders& folders) {
#ifdef _WIN32
    const auto host = (folders.root / "mount" / "a.txt").generic_string();
    auto native = host;
    std::ranges::replace(native, '/', '\\');
    const auto share = native.substr(0, 1) + "$" + native.substr(2);
    for (const auto& path : {host, native, "\\\\?\\" + native, "\\\\.\\" + native, "//?/" + host, "\\\\server\\" + share, native.substr(0, 2) + "a.txt"}) Require(!StaysInGuestFolder(path));
#endif
}

void TestDevices() {
    for (const auto* path : {"/dev/urandom", "/dev/null", "/mount/../dev/random", "\\dev\\null"}) Require(IsGuestDevice(path));
    for (const auto* path : {"/mount/dev/null", "/device", "dev/null", "//dev/null", "/dev/../mount/a.txt", ""}) Require(!IsGuestDevice(path));
}

}  // namespace

int main() {
    const Folders folders;
    TestGuestPaths();
    TestHostPaths(folders);
    TestDevices();
    return 0;
}
