#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#ifdef _WIN32
#include "tests/AppArchiveFixture.hpp"
#include <windows.h>
#endif
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

static void Require(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "Posix spawn optional PID check failed at line %d\n", line);
        std::exit(EXIT_FAILURE);
    }
}
#define Check(value) Require((value), __LINE__)

int main(int count, char** arguments) {
#ifdef _WIN32
    constexpr int ChildArgument = 2;
#else
    constexpr int ChildArgument = 1;
#endif
    if (count == ChildArgument + 1 && std::strcmp(arguments[ChildArgument], "spawn-optional-pid-child") == 0) return 43;
#ifdef _WIN32
    constexpr std::array<char, 4> expected{'a', 0, 0x1a, 'b'};
    if (count == ChildArgument + 1 && std::strcmp(arguments[ChildArgument], "spawn-packed-child") == 0) {
        std::array<char, 4> bytes{};
        DWORD received = 0;
        Check(ReadFile(GetStdHandle(STD_INPUT_HANDLE), bytes.data(), bytes.size(), &received, nullptr));
        Check(received == bytes.size() && bytes == expected);
        return 43;
    }
    const auto previous = std::filesystem::current_path();
    const auto root = AppArchiveFixture::EnterFreshRoot("anyps5-spawn-archive");
    AppArchiveFixture::WriteArchive(root / "app0.zar", {{"Data/input.bin", {expected.begin(), expected.end()}}});
    Check(std::filesystem::remove("app0/sce_sys"));
#endif
    std::filesystem::create_directories("app0");
    {
        std::ofstream image("app0/eboot.bin");
        image << "image";
        Check(image.good());
    }
    char program[] = "/app0/eboot.bin";
    char role[] = "spawn-optional-pid-child";
    char* childArguments[] = {program, role, nullptr};
    const std::array spawnFunctions{&posix_spawn_nid_postfix, &posix_spawnp_nid_postfix};
    for (std::size_t index = 0; index < spawnFunctions.size(); ++index) {
        const auto spawn = spawnFunctions[index];
        std::fprintf(stderr, "Spawn wrapper %zu: testing a null PID output\n", index);
        Check(spawn(nullptr, program, nullptr, nullptr, childArguments, nullptr) == 0);
        int status = -1;
        Check(waitpid_nid_postfix(-1, &status, 0) > 0);
        Check((status & 0x7f) == 0 && ((status >> 8) & 0xff) == 43);
#ifdef _WIN32
        PosixSpawnFileActions* actions = nullptr;
        Check(posix_spawn_file_actions_init_nid_postfix(&actions) == 0);
        Check(posix_spawn_file_actions_addopen_nid_postfix(&actions, 0, "/app0/Data/input.bin", 0, 0) == 0);
        char packedRole[] = "spawn-packed-child";
        char* packedArguments[] = {program, packedRole, nullptr};
        Check(spawn(nullptr, program, &actions, nullptr, packedArguments, nullptr) == 0);
        Check(posix_spawn_file_actions_destroy_nid_postfix(&actions) == 0);
        status = -1;
        Check(waitpid_nid_postfix(-1, &status, 0) > 0);
        Check((status & 0x7f) == 0 && ((status >> 8) & 0xff) == 43);
#endif
        Check(spawn(nullptr, "/app0/missing.bin", nullptr, nullptr, childArguments, nullptr) == 2);
        Check(spawn(nullptr, program, nullptr, nullptr, nullptr, nullptr) == 14);
    }
    Check(std::filesystem::remove("app0/eboot.bin"));
    Check(std::filesystem::remove("app0"));
#ifdef _WIN32
    std::filesystem::current_path(previous);
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);
#endif
}
