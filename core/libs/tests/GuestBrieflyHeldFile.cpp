#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "SceTypes.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <source_location>
#include <string>
#include <thread>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace {

constexpr int WriteTruncate = 0x0401;
constexpr int NoEntry = 2;
unsigned failures = 0;

void Require(bool value, const std::source_location& location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "held file check failed at line %u\n", location.line());
    std::abort();
}

void Expect(const char* call, int result, bool succeeds) {
    if ((result >= 0) == succeeds) return;
    std::fprintf(stderr, "%s returned 0x%x\n", call, static_cast<unsigned>(result));
    ++failures;
}

void Write(const char* name, const std::string& text) {
    std::ofstream file(name, std::ios::binary | std::ios::trunc);
    file << text;
    Require(static_cast<bool>(file.flush()));
}

std::string Read(const char* name) {
    std::ifstream file(name, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

template<class TCall>
int WhileHeld(const char* name, bool release, TCall call) {
    const HANDLE reader = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    Require(reader != INVALID_HANDLE_VALUE);
    std::thread releaser([&] {
        if (!release) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        CloseHandle(reader);
    });
    const int result = call();
    releaser.join();
    if (!release) CloseHandle(reader);
    return result;
}

void Check(bool release) {
    Write("held.bin", "old");
    const int opened = WhileHeld("held.bin", release, [] { return sceKernelOpen("/held.bin", WriteTruncate, 0777); });
    Expect("sceKernelOpen", opened, release);
    if (opened >= 0) Require(sceKernelClose(opened) == 0 && Read("held.bin").empty());

    Write("held.bin", "old");
    const int streamed = WhileHeld("held.bin", release, [] {
        auto* const stream = fopen_nid_postfix("/held.bin", "wb");
        return stream != nullptr ? fclose_nid_postfix(stream) : -1;
    });
    Expect("fopen", streamed, release);
    if (streamed == 0) Require(Read("held.bin").empty());

    Write("held.bin", "old");
    Expect("remove", WhileHeld("held.bin", release, [] { return remove_nid_postfix("/held.bin"); }), release);
    Require(std::filesystem::exists("held.bin") != release);

    Write("held.bin", "old");
    Write("next.bin", "new");
    const int renamed = WhileHeld("held.bin", release, [] { return sceKernelRename("/next.bin", "/held.bin"); });
    Expect("sceKernelRename", renamed, release);
    if (renamed == 0) Require(Read("held.bin") == "new" && !std::filesystem::exists("next.bin"));

    Write("source.bin", "moved");
    const int moved = WhileHeld("source.bin", release, [] { return sceKernelRename("/source.bin", "/absent.bin"); });
    Expect("sceKernelRename to a new name", moved, release);
    Require(std::filesystem::exists("source.bin") == (moved != 0) && std::filesystem::exists("absent.bin") == (moved == 0));
    std::filesystem::remove("absent.bin");

    const int removed = WhileHeld("held.bin", release, [] { return sceKernelUnlink("/held.bin"); });
    Expect("sceKernelUnlink", removed, release);
    Require(std::filesystem::exists("held.bin") == (removed != 0));

    Write("held.bin", "longer");
    const int truncated = WhileHeld("held.bin", release, [] { return truncate_nid_postfix("/held.bin", 4); });
    Expect("truncate", truncated, release);
    Require(Read("held.bin") == (truncated == 0 ? "long" : "longer"));

    Require(std::filesystem::is_directory("held") || std::filesystem::create_directory("held"));
    const int emptied = WhileHeld("held", release, [] { return sceKernelRmdir("/held"); });
    Expect("sceKernelRmdir", emptied, release);
    Require(std::filesystem::exists("held") == (emptied != 0));
}

void CheckSharedDirectory() {
    std::atomic<bool> stop{false};
    std::atomic<int> unexpected{0};
    const auto turn = [&] {
        while (!stop.load()) {
            mkdir_nid_postfix("/shared", 0777);
            if (rmdir_nid_postfix("/shared") != 0 && *__error_nid_postfix() != NoEntry) unexpected = *__error_nid_postfix();
        }
    };
    std::thread first(turn);
    std::thread second(turn);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    stop = true;
    first.join();
    second.join();
    if (unexpected.load() == 0) return;
    std::fprintf(stderr, "rmdir of a directory two threads create and remove failed with %d\n", unexpected.load());
    ++failures;
}

}

int main() {
    const auto previous = std::filesystem::current_path();
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-held-file-" + std::to_string(std::random_device{}()));
    Require(std::filesystem::create_directory(root));
    std::filesystem::current_path(root);
    Check(true);
    Check(false);
    CheckSharedDirectory();
    std::filesystem::current_path(previous);
    std::filesystem::remove_all(root);
    return failures == 0 ? 0 : 1;
}
