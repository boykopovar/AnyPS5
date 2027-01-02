#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestDirectory.hpp"
#include "prx/libc/include/GuestFileName.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <source_location>
#include <string>
#include <vector>

static constexpr int ErrorEnoent = static_cast<int>(0x80020002u);
static constexpr int CreateFlags = SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL | SCE_KERNEL_O_WRONLY;
static int failures = 0;

static bool Check(bool value, const std::string& name, std::source_location location = std::source_location::current()) {
    if (!value) {
        ++failures;
        std::fprintf(stderr, "Reserved name check failed at line %u for %s\n", static_cast<unsigned>(location.line()), name.c_str());
    }
    return value;
}

static std::string ReadAll(const std::string& path) {
    const int file = sceKernelOpen(path.c_str(), SCE_KERNEL_O_RDONLY, 0);
    if (file < 0) return "open failed";
    std::array<char, 256> bytes{};
    const auto count = sceKernelRead(file, bytes.data(), bytes.size());
    sceKernelClose(file);
    return count < 0 ? "read failed" : std::string(bytes.data(), static_cast<std::size_t>(count));
}

static bool Create(const std::string& path, const std::string& contents) {
    const int file = sceKernelOpen(path.c_str(), CreateFlags, 0666);
    if (file < 0) return false;
    const auto written = sceKernelWrite(file, contents.data(), contents.size());
    sceKernelClose(file);
    return written == static_cast<std::int64_t>(contents.size());
}

static std::vector<std::string> DescriptorNames(const std::string& path) {
    std::vector<std::string> names;
    const int directory = sceKernelOpen(path.c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    if (directory < 0) return names;
    alignas(8) std::array<char, 65536> buffer{};
    for (int size = 0; (size = sceKernelGetdents(directory, buffer.data(), static_cast<int>(buffer.size()))) > 0;) {
        for (int offset = 0; offset < size;) {
            std::uint16_t length = 0;
            std::memcpy(&length, buffer.data() + offset + 4, sizeof(length));
            const auto nameLength = static_cast<std::uint8_t>(buffer[static_cast<std::size_t>(offset) + 7]);
            names.emplace_back(buffer.data() + offset + 8, nameLength);
            offset += length;
        }
    }
    sceKernelClose(directory);
    return names;
}

static std::vector<std::string> StreamNames(const std::string& path) {
    std::vector<std::string> names;
    void* directory = opendir_nid_postfix(path.c_str());
    if (directory == nullptr) return names;
    while (const auto* entry = readdir_nid_postfix(directory)) names.emplace_back(entry->name);
    closedir_nid_postfix(directory);
    return names;
}

static bool Contains(const std::vector<std::string>& names, const std::string& name) {
    return std::ranges::find(names, name) != names.end();
}

static std::string Utf8(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return std::string(text.begin(), text.end());
}

static void CheckOutsideDirectory(const std::string& name) {
    const auto outside = std::filesystem::current_path().parent_path() / "AnyPS5-Reserved-Outside";
    std::filesystem::path resolved;
    Check(ResolvePathInDirectory_nid_no_patch(outside, name.c_str(), resolved) == 0, name);
    Check(resolved.parent_path() == outside && GuestFileName::FromHost(Utf8(resolved.filename())) == name, name);
}

static void CheckMissing(const std::string& root, const std::string& name) {
    FileStat status{};
    const auto path = root + "/" + name;
    Check(sceKernelOpen(path.c_str(), SCE_KERNEL_O_RDONLY, 0) == ErrorEnoent, name);
    Check(sceKernelStat(path.c_str(), &status) == ErrorEnoent, name);
    Check(sceKernelOpen((path + "/ui/textures/left_trigger&[36X36]").c_str(), SCE_KERNEL_O_RDONLY, 0) == ErrorEnoent, name);
    Check(fopen_nid_postfix(path.c_str(), "rb") == nullptr && *__error_nid_postfix() == 2, name);
}

static void CheckFile(const std::string& root, const std::string& name) {
    FileStat status{};
    const auto path = root + "/" + name;
    if (!Check(Create(path, name), name)) return;
    Check(sceKernelStat(path.c_str(), &status) == 0 && status.st_size == static_cast<std::int64_t>(name.size()), name);
    Check(ReadAll(path) == name, name);
    Check(Contains(DescriptorNames(root), name), name);
    Check(Contains(StreamNames(root), name), name);
    const auto stem = name.substr(0, name.find(':'));
    if (stem.size() != name.size()) Check(!Contains(DescriptorNames(root), stem), name);
    const auto moved = path + "|moved";
    Check(sceKernelRename(path.c_str(), moved.c_str()) == 0 && ReadAll(moved) == name, name);
    Check(sceKernelUnlink(moved.c_str()) == 0 && sceKernelStat(moved.c_str(), &status) == ErrorEnoent, name);
}

static void CheckDirectory(const std::string& root, const std::string& name) {
    const auto path = root + "/" + name;
    if (!Check(sceKernelMkdir(path.c_str(), 0777) == 0, name)) return;
    Check(Contains(DescriptorNames(root), name), name);
    Check(Create(path + "/inside", name) && ReadAll(path + "/../" + name + "/inside") == name, name);
    std::array<char, 1024> buffer{};
    Check(chdir_nid_postfix(path.c_str()) == 0, name);
    Check(getcwd_nid_postfix(buffer.data(), buffer.size()) != nullptr && path == buffer.data(), name);
    Check(ReadAll("inside") == name, name);
    Check(chdir_nid_postfix("/") == 0, name);
    Check(realpath_nid_postfix((path + "/inside").c_str(), buffer.data()) != nullptr && path + "/inside" == buffer.data(), name);
    Check(sceKernelUnlink((path + "/inside").c_str()) == 0 && sceKernelRmdir(path.c_str()) == 0, name);
}

int main() {
    using namespace GuestFileName;
    const std::vector<std::string> names{"fb:", "name:stream", "a*b", "a?b", "a<b>c", "a|b", "a\"b", "line\nbreak", "\xC3\xA4:\xE6\x97\xA5", "\xC3\x9C" "bung:1.sav"};
    for (const auto& name : names) {
        const auto host = ToWindows(name);
        Check(std::ranges::none_of(host, [](char character) { return RefusedByWindows(static_cast<unsigned char>(character)); }), name);
        Check(FromWindows(host) == name, name);
    }
    Check(ToWindows("fb:") == "fb\xEF\x80\xBA" && ToWindows("a|b") == "a\xEF\x81\xBC" "b", "encoding");
    for (const std::string kept : {"plain.txt", "\xEF\x80", "\xEF\x81\x81", "\xEF\x82\xBA", "\xEF\xBC\x9A"}) {
        Check(ToWindows(kept) == kept && FromWindows(kept) == kept, kept);
    }

    const auto root = "/AnyPS5-Reserved-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    if (!Check(sceKernelMkdir(root.c_str(), 0777) == 0, root)) return 1;
    Check(Create(root + "/axb", "other"), "axb");
    for (const auto& name : names) {
        CheckOutsideDirectory(name);
        CheckMissing(root, name);
        CheckFile(root, name);
        CheckDirectory(root, name);
    }
    Check(ReadAll(root + "/axb") == "other", "axb");
    std::filesystem::remove_all(std::filesystem::current_path() / root.substr(1));
    return failures == 0 ? 0 : 1;
}
