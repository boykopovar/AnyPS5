#include "prx/libkernel/AppMetadata/include/AppMetadata.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestDirectory.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "tests/CommandLineArgument.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

static void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "mounted directory check failed at line %d\n", line);
    std::abort();
}
#define Require(...) Check((__VA_ARGS__), __LINE__)

static void WriteParamSfo(const std::filesystem::path& path) {
    struct Entry { std::uint16_t key, format; std::uint32_t length, maximum, offset; };
    const std::uint32_t header[5] = {0x46535000, 0x0101, 68, 104, 3};
    const Entry entries[3] = {{0, 0x0404, 4, 4, 0}, {19, 0x0204, 8, 8, 4}, {25, 0x0204, 10, 10, 12}};
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(header), sizeof(header));
    file.write(reinterpret_cast<const char*>(entries), sizeof(entries));
    file << std::string("DOWNLOAD_DATA_SIZE\0TITLE\0TITLE_ID\0\0\0", 36) << std::string("\0\1\0\0Example\0CUSA00000\0", 22);
}

static std::vector<std::string> ListDirectory(const char* path) {
    std::vector<std::string> names;
    void* directory = OpenDirectory_nid_no_patch(path);
    Require(directory != nullptr);
    while (const auto* entry = ReadDirectory_nid_no_patch(directory)) {
        const std::string name = entry->name;
        if (name != "." && name != "..") names.push_back(name);
    }
    Require(CloseDirectory_nid_no_patch(directory) == 0);
    return names;
}

static bool IsApp0(const std::string& path) {
    FileStat app0{};
    FileStat status{};
    const int descriptor = open_nid_postfix("/app0", SCE_KERNEL_O_DIRECTORY | SCE_KERNEL_O_CLOEXEC, 0);
    Require(descriptor >= 0 && fstat_nid_disambig1_nid_postfix(descriptor, &app0) == 0 && close_nid_postfix(descriptor) == 0);
    return stat_nid_postfix(path.c_str(), &status) == 0 && status.st_dev == app0.st_dev && status.st_ino == app0.st_ino;
}

int main(int argc, char** argv) {
    Require(argc == 2);
    const std::string_view mode = argv[1];
    if (mode == "blocked") {
        Require(std::filesystem::is_regular_file("download0") && std::filesystem::is_regular_file("data"));
        Require(std::filesystem::is_regular_file("devlog") && std::filesystem::is_regular_file("mnt"));
        Require(std::strcmp(GetAppTitleId_nid_postfix().value, "PPSA00000") == 0);
        return 0;
    }
    if (mode == "sfo") {
        Require(std::filesystem::current_path().filename() == "download_data_mount_sfo");
        const auto clear = [] {
            for (const char* directory : {"app0", "data", "devlog", "download0", "mnt"}) std::filesystem::remove_all(directory);
        };
        clear();
        std::filesystem::create_directories("app0/sce_sys");
        WriteParamSfo("app0/sce_sys/param.sfo");
#ifdef _WIN32
        const int status = _wsystem((L"\"\"" + ArgumentPath(argv, 0).native() + L"\" sfo-child\"").c_str());
#else
        const int status = std::system(("\"" + std::string(argv[0]) + "\" sfo-child").c_str());
#endif
        clear();
        Require(status == 0);
        return 0;
    }
    Require(std::filesystem::is_directory("download0") == (mode == "declared" || mode == "sfo-child"));
    const bool data = std::filesystem::is_directory("data");
    if (data) Require(mkdir_nid_postfix("/data/homebrew/example", 0777) == 0 && std::filesystem::is_directory("data/homebrew/example"));
    std::filesystem::remove_all("data");
    Require(data == (mode != "missing"));
    const bool devlog = std::filesystem::is_directory("devlog/app");
    Require(devlog == data);
    if (devlog) {
        Require(ResolvePath_nid_no_patch("/devlog/app/debug.log") ==
                (std::filesystem::current_path() / "devlog" / "app" / "debug.log").make_preferred());
        Require(std::ofstream(ResolvePath_nid_no_patch("/devlog/app/debug.log")).good());
        std::filesystem::remove_all("devlog");
    }
    Require(std::filesystem::exists("mnt") == (mode == "declared" || mode == "none" || mode == "sfo-child"));
    Require(!std::filesystem::exists("out_000"));
    if (mode == "missing" || mode == "outside") return 0;
    if (mode == "invalid") {
        bool rejected = false;
        try {
            GetAppTitleId_nid_postfix();
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        Require(rejected);
        return 0;
    }
    const std::string titleId = GetAppTitleId_nid_postfix().value;
    Require(std::strcmp(titleId.c_str(), mode == "sfo-child" ? "CUSA00000" : "PPSA00000") == 0);
    const std::string sandboxApp0 = std::string("/mnt/sandbox/") + titleId + "_000/app0";
    Require(ResolvePath_nid_no_patch(sandboxApp0.c_str()) == (std::filesystem::current_path() / "app0").make_preferred());
    const std::string metadataFile = mode == "sfo-child" ? "param.sfo" : "param.json";
    Require(ResolvePath_nid_no_patch((sandboxApp0 + "/sce_sys/" + metadataFile).c_str()) ==
            (std::filesystem::current_path() / "app0" / "sce_sys" / metadataFile).make_preferred());
    Require(ListDirectory("/mnt/sandbox") == std::vector<std::string>{titleId + "_000"});
    Require(IsApp0(sandboxApp0));
    std::filesystem::remove_all("mnt");
    std::filesystem::remove_all("download0");
}
