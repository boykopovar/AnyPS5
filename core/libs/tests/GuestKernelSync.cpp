#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <afunix.h>
#include <windows.h>
#else
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Kernel sync check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)
static bool Recorded(const char* guest) {
    const auto paths = WrittenPaths_nid_no_patch();
    return std::find(paths.begin(), paths.end(), ResolvePath_nid_no_patch(guest).lexically_normal()) != paths.end();
}
static bool RecordedHost(const std::filesystem::path& path) {
    const auto paths = WrittenPaths_nid_no_patch();
    return std::find(paths.begin(), paths.end(), path.lexically_normal()) != paths.end();
}
static bool SyncFails() {
    try {
        sceKernelSync();
    } catch (const std::system_error&) {
        return true;
    }
    return false;
}
static void PassClockTick() {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
}
static void CreateSocketFile(const char* path) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    Require(std::strlen(path) < sizeof(address.sun_path));
    std::strcpy(address.sun_path, path);
    const auto handle = ::socket(AF_UNIX, SOCK_STREAM, 0);
#ifdef _WIN32
    Require(handle != INVALID_SOCKET);
#else
    Require(handle >= 0);
#endif
    Require(::bind(handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0);
#ifdef _WIN32
    Require(::closesocket(handle) == 0);
#else
    Require(::close(handle) == 0);
#endif
}
static void TestFailedPath() {
    const std::filesystem::path directory = "kernel_sync_failure";
    const auto unflushable = directory / "a_socket";
    const auto removed = directory / "b_removed";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directory(directory);
    CreateSocketFile("kernel_sync_failure/a_socket");
    PassClockTick();

    RecordWrittenPath_nid_no_patch(unflushable);
    RecordWrittenPath_nid_no_patch(removed);
    Require(SyncFails());
    Require(RecordedHost(unflushable));
    Require(!RecordedHost(removed));
    PassClockTick();
    Require(SyncFails());

    Require(std::filesystem::remove(unflushable));
    Require(!SyncFails());
    Require(!RecordedHost(unflushable));
    std::filesystem::remove_all(directory);
}
static void TestFailedParent() {
    const std::filesystem::path directory = "kernel_sync_failure";
    const auto parent = directory / "a_socket";
    const auto child = parent / "child";
    const auto removed = directory / "b_removed";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directory(directory);
    PassClockTick();
    Require(!SyncFails());
    PassClockTick();
    CreateSocketFile("kernel_sync_failure/a_socket");
    PassClockTick();

    RecordWrittenPath_nid_no_patch(child);
    RecordWrittenPath_nid_no_patch(removed);
    Require(SyncFails());
    Require(RecordedHost(child));
    Require(!RecordedHost(removed));
    PassClockTick();
    Require(SyncFails());

    Require(std::filesystem::remove(parent));
    Require(!SyncFails());
    Require(!RecordedHost(child));
    std::filesystem::remove_all(directory);
}
static void TestParentChangedBeforeSync(const char* spelling) {
    const std::filesystem::path directory = "kernel_sync_failure";
    const auto parent = directory / "a_socket";
    const auto child = parent / "child";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directory(directory);
    CreateSocketFile("kernel_sync_failure/a_socket");
    PassClockTick();
    Require(!SyncFails());
    PassClockTick();

    RecordWrittenPath_nid_no_patch(parent / spelling);
    Require(RecordedHost(child));
    Require(SyncFails());
    Require(RecordedHost(child));

    Require(std::filesystem::remove(parent));
    Require(!SyncFails());
    Require(!RecordedHost(child));
    std::filesystem::remove_all(directory);
}
#ifndef _WIN32
static void TestUnchangedAncestor() {
    const std::filesystem::path directory = "kernel_sync_failure";
    const auto child = directory / "a_socket" / "parent" / "child";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directory(directory);
    CreateSocketFile("kernel_sync_failure/a_socket");
    PassClockTick();
    Require(!SyncFails());
    PassClockTick();

    RecordWrittenPath_nid_no_patch(child);
    Require(!SyncFails());
    Require(!RecordedHost(child));
    std::filesystem::remove_all(directory);
}
static void TestFailedAncestor() {
    const std::filesystem::path directory = "kernel_sync_failure";
    const auto ancestor = directory / "a_socket";
    const auto child = ancestor / "parent" / "child";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directory(directory);
    PassClockTick();
    Require(!SyncFails());
    PassClockTick();
    CreateSocketFile("kernel_sync_failure/a_socket");
    PassClockTick();

    RecordWrittenPath_nid_no_patch(child);
    Require(SyncFails());
    PassClockTick();
    Require(SyncFails());

    Require(std::filesystem::remove(ancestor));
    Require(!SyncFails());
    Require(!RecordedHost(child));
    std::filesystem::remove_all(directory);
}
static void TestStopsAtUnchangedDirectory() {
    const std::filesystem::path directory = "kernel_sync_failure";
    const auto child = directory / "a_socket" / "unchanged" / "parent" / "child";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directory(directory);
    PassClockTick();
    Require(!SyncFails());
    PassClockTick();
    CreateSocketFile("kernel_sync_failure/a_socket");
    PassClockTick();

    RecordWrittenPath_nid_no_patch(child);
    Require(!SyncFails());
    Require(!RecordedHost(child));
    std::filesystem::remove_all(directory);
}
#endif
int main() {
#ifdef _WIN32
    WSADATA sockets;
    Require(WSAStartup(MAKEWORD(2, 2), &sockets) == 0);
#endif
    TestFailedPath();
    TestFailedParent();
    TestParentChangedBeforeSync("child");
    TestParentChangedBeforeSync("child/");
    TestParentChangedBeforeSync("child/.");
#ifndef _WIN32
    TestUnchangedAncestor();
    TestFailedAncestor();
    TestStopsAtUnchangedDirectory();
#endif
    std::filesystem::remove_all("kernel_sync_probe");
    Require(sceKernelMkdir("", 0777) == static_cast<int>(0x80020002u));
    Require(sceKernelMkdir("/", 0777) == static_cast<int>(0x80020011u));
    Require(sceKernelMkdir("kernel_sync_probe", 0777) == 0);
    Require(Recorded("kernel_sync_probe"));
    std::ofstream("kernel_sync_probe/existing.bin") << "existing";
    Require(sceKernelMkdir("kernel_sync_probe/nested/", 0777) == 0);
    Require(std::filesystem::is_directory("kernel_sync_probe/nested") && Recorded("kernel_sync_probe/nested"));
    Require(sceKernelMkdir("kernel_sync_probe/nested/", 0777) == static_cast<int>(0x80020011u));
    Require(sceKernelMkdir("kernel_sync_probe/./", 0777) == static_cast<int>(0x80020011u));
    Require(sceKernelMkdir("kernel_sync_probe/existing.bin/child", 0777) == static_cast<int>(0x80020014u));
    const int reader = sceKernelOpen("kernel_sync_probe/existing.bin", 0x0, 0);
    Require(reader >= 0 && sceKernelClose(reader) == 0);
    FileStream* stream = fopen_nid_postfix("kernel_sync_probe/existing.bin", "r");
    Require(stream != nullptr && fclose_nid_postfix(stream) == 0);
    Require(!Recorded("kernel_sync_probe/existing.bin"));
    stream = fopen_nid_postfix("kernel_sync_probe/existing.bin", "a");
    Require(stream != nullptr && fclose_nid_postfix(stream) == 0);
    Require(Recorded("kernel_sync_probe/existing.bin"));
    const int writer = sceKernelOpen("kernel_sync_probe/data.bin", 0x1 | 0x200 | 0x400, 0644);
    Require(writer >= 0 && sceKernelWrite(writer, "data", 4) == 4 && sceKernelClose(writer) == 0);
    Require(Recorded("kernel_sync_probe/data.bin"));
    Require(sceKernelRename("kernel_sync_probe/data.bin", "kernel_sync_probe/moved.bin") == 0);
    Require(Recorded("kernel_sync_probe/moved.bin"));
    Require(sceKernelUnlink("kernel_sync_probe/moved.bin") == 0);
    sceKernelSync();

    Require(!Recorded("kernel_sync_probe/data.bin") && !Recorded("kernel_sync_probe/moved.bin"));
    sceKernelSync();

    const int locked = sceKernelOpen("kernel_sync_probe/read_only.bin", 0x1 | 0x200, 0644);
    Require(locked >= 0 && sceKernelWrite(locked, "data", 4) == 4 && sceKernelClose(locked) == 0);
    Require(sceKernelChmod_nid_postfix("kernel_sync_probe/read_only.bin", 0444) == 0);
    Require(Recorded("kernel_sync_probe/read_only.bin"));
    sceKernelSync();

    Require(sceKernelChmod_nid_postfix("kernel_sync_probe/read_only.bin", 0644) == 0);
#ifdef _WIN32
    const auto exclusive = CreateFileW(ResolvePath_nid_no_patch("kernel_sync_probe/read_only.bin").c_str(), GENERIC_READ, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Require(exclusive != INVALID_HANDLE_VALUE);
    sceKernelSync();

    CloseHandle(exclusive);
#endif
    sceKernelSync();

    const int synced = sceKernelOpen("kernel_sync_probe/synced.bin", 0x1 | 0x200 | 0x400, 0644);
    Require(synced >= 0 && sceKernelWrite(synced, "data", 4) == 4 && sceKernelClose(synced) == 0);
    Require(Recorded("kernel_sync_probe/synced.bin"));
    Require(sceKernelUnlink("kernel_sync_probe/synced.bin") == 0);
    sync_nid_postfix();

    Require(!Recorded("kernel_sync_probe/synced.bin"));
    std::filesystem::remove_all("kernel_sync_probe");
}
