#include "prx/libSceUsbStorage/include/HostVolumes.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

namespace {

bool correct = true;

void Check(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "USBFOLDER: %s\n", message);
        correct = false;
    }
}

void WriteMountPoint(std::ostream& out, const std::filesystem::path& path) {
    for (const char8_t byte : path.generic_u8string()) {
        switch (byte) {
        case ' ': out << "\\040"; break;
        case '\t': out << "\\011"; break;
        case '\n': out << "\\012"; break;
        case '\\': out << "\\134"; break;
        default: out << static_cast<char>(byte); break;
        }
    }
}

void CheckSysfsReadOnly(const std::filesystem::path& base) {
    const auto sys = base / "read-only-sysfs";
    const auto usb = sys / "dev" / "block";
    const auto interface = usb / "8-18";
    std::filesystem::create_directories(interface);
    std::ofstream(interface / "bInterfaceClass") << "08\n";
    std::ofstream(usb / "idVendor") << "0781\n";
    std::ofstream(usb / "idProduct") << "5581\n";
    std::ofstream(usb / "bcdDevice") << "0100\n";

    const auto mountInfo = base / "mountinfo-read-only";
    const auto checkMount = [&](const char* mountOptions, const char* superOptions, std::optional<bool> readOnly, const char* message) {
        std::ofstream mounts(mountInfo, std::ios::binary);
        mounts << "36 25 8-18 / ";
        WriteMountPoint(mounts, base / "folder");
        mounts << ' ' << mountOptions << " shared:1 - vfat /dev/sdb2" << superOptions << '\n';
        mounts.close();
        Check(static_cast<bool>(mounts), "could not write the read-only mountinfo fixture");
        const auto volumes = UsbStorage::ScanSysfsVolumes(mountInfo, sys);
        Check(readOnly ? volumes.size() == 1 && volumes.front().readOnly == *readOnly : volumes.empty(), message);
    };
    checkMount("rw,noatime", " rw,errors=remount-ro", false, "two writable option lists report a writable volume");
    checkMount("ro,noatime", " rw", true, "a read-only mount reports a read-only volume");
    checkMount("rw,noatime", " ro,errors=continue", true, "a read-only superblock reports a read-only volume");
    checkMount("rw", "", std::nullopt, "a mount without superblock options is ignored");
}

#ifndef _WIN32
void CheckSysfsDuplicateMounts(const std::filesystem::path& base) {
    namespace fs = std::filesystem;
    const auto sys = base / "sys";
    const auto usb = sys / "devices" / "1-1";
    const auto interface = usb / "1-1:1.0";
    const auto partition = interface / "block" / "sdb" / "sdb1";
    fs::create_directories(partition);
    fs::create_directories(sys / "dev" / "block");
    fs::create_directory_symlink(partition, sys / "dev" / "block" / "8:17");
    std::ofstream(interface / "bInterfaceClass") << "08\n";
    std::ofstream(usb / "idVendor") << "0781\n";
    std::ofstream(usb / "idProduct") << "5581\n";
    std::ofstream(usb / "bcdDevice") << "0100\n";

    const auto firstMount = base / "folder";
    const auto secondMount = base / "duplicate";
    fs::create_directory(secondMount);
    const auto mountInfo = base / "mountinfo";
    std::ofstream mounts(mountInfo);
    const auto writeMount = [&](int id, const fs::path& path) {
        mounts << id << " 25 8:17 / ";
        WriteMountPoint(mounts, path);
        mounts << " rw - vfat /dev/sdb1 rw\n";
    };
    writeMount(36, base / "missing");
    writeMount(37, firstMount);
    writeMount(38, secondMount);
    mounts.close();
    Check(static_cast<bool>(mounts), "could not write the mountinfo fixture");

    const auto volumes = UsbStorage::ScanSysfsVolumes(mountInfo, sys);
    Check(volumes.size() == 1 && volumes.front().root == firstMount,
          "sysfs scan did not select the first accessible mount after a stale entry");
}
#endif

}  // namespace

int main() {
    namespace fs = std::filesystem;
    const auto base = fs::temp_directory_path() / "anyps5-usb-folder-test";
    fs::remove_all(base);
    fs::create_directories(base / "folder");
    std::ofstream(base / "file") << "data";

    const auto folder = UsbStorage::HostFolderVolume((base / "folder").string());
    Check(folder.has_value(), "an existing folder is refused");
    Check(folder && folder->root == base / "folder", "a folder is not mounted at its own root");
    Check(folder && folder->fileSystem == UsbStorage::FileSystem::Fat, "a folder is not presented as a FAT volume");
    Check(folder && !folder->key.empty() && folder->key == UsbStorage::HostFolderVolume((base / "folder").string())->key, "a folder key is not stable across scans");
    Check(!UsbStorage::HostFolderVolume((base / "missing").string()).has_value(), "a missing folder is mounted");
    Check(!UsbStorage::HostFolderVolume((base / "file").string()).has_value(), "a regular file is mounted as a folder");
    Check(!UsbStorage::HostFolderVolume("").has_value(), "an empty path is mounted");
    CheckSysfsReadOnly(base);

#ifndef _WIN32
    CheckSysfsDuplicateMounts(base);
    ::unsetenv("ANYPS5_STORAGE_FOLDER");
    Check(UsbStorage::HostFolderVolumes().empty(), "a folder is mounted without ANYPS5_STORAGE_FOLDER");
    ::setenv("ANYPS5_STORAGE_FOLDER", (base / "folder").string().c_str(), 1);
    Check(UsbStorage::HostFolderVolumes().size() == 1, "ANYPS5_STORAGE_FOLDER does not mount its folder");
    ::setenv("ANYPS5_STORAGE_FOLDER", (base / "missing").string().c_str(), 1);
    Check(UsbStorage::HostFolderVolumes().empty(), "ANYPS5_STORAGE_FOLDER mounts a missing folder");
    ::unsetenv("ANYPS5_STORAGE_FOLDER");
#else
    const auto wide = base / L"caf\u00e9\u4e2d";
    fs::create_directories(wide);
    _wputenv_s(L"ANYPS5_STORAGE_FOLDER", wide.c_str());
    const auto mounted = UsbStorage::HostFolderVolumes();
    Check(mounted.size() == 1, "ANYPS5_STORAGE_FOLDER does not mount a folder with non-ASCII characters");
    Check(mounted.size() == 1 && mounted[0].root == wide, "ANYPS5_STORAGE_FOLDER mounts a different folder than it names");
    _wputenv_s(L"ANYPS5_STORAGE_FOLDER", L"");
#endif

    fs::remove_all(base);
    if (correct) std::puts("USB host volume tests passed");
    return correct ? 0 : 1;
}
