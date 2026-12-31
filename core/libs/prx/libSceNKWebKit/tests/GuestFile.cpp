#include "prx/libSceNKWebKit/src/GuestFile.hpp"

#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {

using NKWebKit::IsGuestDevice;
using NKWebKit::StaysInGuestFolder;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "libSceNKWebKit guest file check failed at line %d\n", line);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

std::string ProcessNumber() {
#ifdef _WIN32
    return std::to_string(_getpid());
#else
    return std::to_string(getpid());
#endif
}

std::filesystem::path LongForm(std::filesystem::path path) {
#ifdef _WIN32
    return L"\\\\?\\" + path.make_preferred().wstring();
#else
    return path;
#endif
}

std::string DeepFile() {
    std::string path;
    for (int i = 0; i < 10; ++i) path += "/" + std::string(30, 'd');
    return path + "/a.txt";
}

class Folders {
public:
    Folders() {
        removeAll();
        for (const auto& folder : {root / "mount", outside}) {
            std::filesystem::create_directories(folder);
            std::ofstream(folder / "a.txt") << "a";
            std::ofstream(folder / "module.txt.guest.prx") << "a";
            const auto file = folder.string() + DeepFile();
            for (auto end = file.find('/', folder.string().size() + 1); end != std::string::npos; end = file.find('/', end + 1)) std::filesystem::create_directory(LongForm(file.substr(0, end)));
            std::ofstream(LongForm(file)) << "a";
            Require(std::filesystem::exists(LongForm(file)));
        }
        Link(root / "mount" / "link", outside);
        Link(root / "linked", outside);
        Link(linkInRoot, outside);
        for (const auto& [prefix, folder] : otherForms) AddPathAlias_nid_no_patch(prefix.c_str(), folder.c_str());
        AddPathAlias_nid_no_patch("/mount/deep", (outside).string().c_str());
        AddPathAlias_nid_no_patch("/mount", (root / "mount").string().c_str());
        AddPathAlias_nid_no_patch("/linked", (root / "linked").string().c_str());
    }
    Folders(const Folders&) = delete;
    Folders& operator=(const Folders&) = delete;
    ~Folders() {
        for (const auto* prefix : {"/mount/deep", "/mount", "/linked"}) RemovePathAlias_nid_no_patch(prefix);
        for (const auto& [prefix, folder] : otherForms) RemovePathAlias_nid_no_patch(prefix.c_str());
        removeAll();
    }

    const std::filesystem::path root = std::filesystem::absolute("nkwebkit-guest-files");
    const std::filesystem::path outside = std::filesystem::temp_directory_path() / ("nkwebkit-guest-outside-" + ProcessNumber());
    const std::filesystem::path linkInRoot = std::filesystem::absolute("nkwebkit-guest-link");
    const std::vector<std::pair<std::string, std::string>> otherForms = OtherFormsOf(root);

private:
    static std::vector<std::pair<std::string, std::string>> OtherFormsOf(const std::filesystem::path& root) {
        const auto folder = root.string(), mount = (root / "mount").string();
        std::vector<std::pair<std::string, std::string>> forms{
            {"/slash/again", mount}, {"/slash/other", mount + "/"}, {"/slash", mount + "/"}, {"/slashes", mount + "//"}, {"/far/usb0", mount + "/"}, {"/mount/again", mount + "/"},
            {"/doubled", folder + "//mount"}, {"/dotted", folder + "/./mount/."}, {"/dotted-slash", folder + "/mount/./"}, {"/parent", mount + "/../mount/"},
            {"/relative/again", "./nkwebkit-guest-files/mount"}, {"/relative", "nkwebkit-guest-files/mount/"}};
#ifdef _WIN32
        auto upper = mount;
        std::ranges::transform(upper, upper.begin(), [](char letter) { return letter >= 'a' && letter <= 'z' ? static_cast<char>(letter - 'a' + 'A') : letter; });
        std::filesystem::create_directories(mount);
        char shortName[MAX_PATH];
        const auto length = GetShortPathNameA(mount.c_str(), shortName, MAX_PATH);
        Require(length > 0 && length < MAX_PATH);
        for (const std::string& form : {upper, std::string(shortName), "\\\\?\\" + mount}) {
            forms.emplace_back("/windows" + std::to_string(forms.size()), form);
            forms.emplace_back("/windows" + std::to_string(forms.size()), form + "\\");
        }
        forms.insert(forms.begin(), {"/slash/upper", upper + "\\"});
#endif
        return forms;
    }

    void removeAll() const {
        std::error_code error;
        std::filesystem::remove(root / "mount" / "link", error);
        std::filesystem::remove(root / "linked", error);
        std::filesystem::remove(linkInRoot, error);
        for (const auto& folder : {root / "mount", outside}) {
            for (auto file = folder.string() + DeepFile(); file.size() > folder.string().size(); file.resize(file.rfind('/'))) std::filesystem::remove(LongForm(file), error);
        }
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
    for (const auto* path : {"/mount/a.txt", "/mount/./deep/../a.txt", "/mount/../mount/a.txt", "\\mount\\a.txt", "/mount/missing.txt", "/mount/module.txt", "/linked/module.txt", "/linked/a.txt", "/mount/deep/a.txt", "/nkwebkit-guest-link/a.txt"})
        Require(StaysInGuestFolder(path));
    for (const auto* path : {"", "a.txt", "mount/a.txt", "../mount/a.txt", "//mount/a.txt", "\\\\mount\\a.txt", "/mount/link/a.txt", "/mount/link/module.txt", "/mount/link/MODULE.TXT"}) Require(!StaysInGuestFolder(path));
}

void TestOtherFormsOfAFolder(const Folders& folders) {
    bool areRight = true;
    for (const auto& [prefix, folder] : folders.otherForms) {
        const bool isRight = StaysInGuestFolder(prefix + "/a.txt") && !StaysInGuestFolder(prefix + "/link/a.txt");
        if (!isRight) std::fprintf(stderr, "%s is %s\n", prefix.c_str(), folder.c_str());
        areRight = areRight && isRight;
    }
    Require(areRight);
}

void TestLongPaths() {
    Require(StaysInGuestFolder("/mount" + DeepFile()));
    Require(!StaysInGuestFolder("/mount/link" + DeepFile()));
}

void TestWholeDrive([[maybe_unused]] const Folders& folders) {
#ifdef _WIN32
    const auto drive = folders.root.root_name().string();
    const auto path = "/drive/" + (folders.root / "mount" / "a.txt").relative_path().generic_string();
    for (const auto& target : {drive + "/", drive + "\\", "\\\\?\\" + drive + "\\"}) {
        AddPathAlias_nid_no_patch("/drive", target.c_str());
        const bool isInside = StaysInGuestFolder(path);
        RemovePathAlias_nid_no_patch("/drive");
        Require(isInside);
    }
#endif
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
    TestOtherFormsOfAFolder(folders);
    TestLongPaths();
    TestWholeDrive(folders);
    TestHostPaths(folders);
    TestDevices();
    return 0;
}
