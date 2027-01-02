#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libc/include/Api.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <windows.h>

namespace {

using Clock = std::chrono::steady_clock;

const char* call = "";

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "RENAME HELD DIRECTORY: %s: %s (errno %d)\n", call, message, *__error_nid_postfix());
    std::fflush(stderr);
    std::_Exit(1);
}

HANDLE Hold(const std::string& path) {
    const HANDLE file = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    Require(file != INVALID_HANDLE_VALUE, "the host cannot hold the file");
    return file;
}

void Check(const std::string& root, const char* name, const std::function<int(const std::string&, const std::string&)>& rename) {
    call = name;
    const auto from = root + "/from";
    const auto to = root + "/to";
    Require(mkdir_nid_postfix(from.c_str(), 0755) == 0, "mkdir failed");
    const int created = open_nid_postfix((from + "/file").c_str(), SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT, 0644);
    Require(created >= 0 && close_nid_postfix(created) == 0, "create failed");

    HANDLE held = Hold(from + "/file");
    const auto started = Clock::now();
    Require(rename("from", "to") == -1 && *__error_nid_postfix() == 13, "a directory held throughout did not fail with EACCES");
    Require(Clock::now() - started < std::chrono::seconds(2), "a directory held throughout took too long");
    std::thread releasing([held] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        CloseHandle(held);
    });
    const int moved = rename("from", "to");
    const int error = *__error_nid_postfix();
    releasing.join();
    *__error_nid_postfix() = error;
    Require(moved == 0, "a directory held for 20 ms was not renamed");
    Require(unlink_nid_postfix((to + "/file").c_str()) == 0, "the moved file is missing");
    Require(rmdir_nid_postfix(to.c_str()) == 0, "rmdir failed");
}

}

int main() {
    const std::string root = "anyps5-rename-held-" + std::to_string(Clock::now().time_since_epoch().count());
    Require(mkdir_nid_postfix(root.c_str(), 0755) == 0, "mkdir of the root failed");
    Check(root, "rename", [&](const std::string& from, const std::string& to) {
        return rename_nid_postfix((root + "/" + from).c_str(), (root + "/" + to).c_str());
    });
    Check(root, "renameat", [&](const std::string& from, const std::string& to) {
        const int directory = open_nid_postfix(root.c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
        const int result = renameat_nid_postfix(directory, from.c_str(), directory, to.c_str());
        const int error = *__error_nid_postfix();
        close_nid_postfix(directory);
        *__error_nid_postfix() = error;
        return result;
    });
    std::filesystem::remove(root);
    return 0;
}
