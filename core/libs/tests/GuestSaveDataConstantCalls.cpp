#include "SceTypes.hpp"
#include "prx/libSceSaveData/SaveDataFile.hpp"
#include "prx/libSceSaveData/include/Api.hpp"
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <system_error>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace {

void Require(bool value) { if (!value) std::abort(); }

struct SandboxCleanup {
    std::filesystem::path root;
    ~SandboxCleanup() {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
};

std::string ReadFileText(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    Require(input.is_open());
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

std::size_t CountDirectoryEntries(const std::filesystem::path& dir) {
    std::size_t count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        (void)entry;
        ++count;
    }
    return count;
}

void TestSaveDataFile() {
    std::random_device random;
    const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto sandbox = std::filesystem::temp_directory_path() /
                         ("anyps5_savedata_file_test_" + std::to_string(ticks) + "_" + std::to_string(random()));
    SandboxCleanup cleanup{sandbox};
    Require(std::filesystem::create_directories(sandbox));

    const char sample[] = "payload";
    int callback_calls = 0;
    auto move_callback = [&](const std::filesystem::path& temporary, const std::filesystem::path& destination) {
        ++callback_calls;
        return savedata::move_replacing(temporary, destination);
    };

    Require(!savedata::replace_file_with(std::filesystem::path(), sample, sizeof(sample) - 1, move_callback));
    Require(callback_calls == 0);

    Require(!savedata::replace_file_with(sandbox / "stray_trailing" / "", sample, sizeof(sample) - 1, move_callback));
    Require(callback_calls == 0);
    Require(!std::filesystem::exists(sandbox / "stray_trailing"));

    Require(!savedata::replace_file_with(sandbox / "stray_dot" / ".", sample, sizeof(sample) - 1, move_callback));
    Require(callback_calls == 0);
    Require(!std::filesystem::exists(sandbox / "stray_dot"));

    Require(!savedata::replace_file_with(sandbox / "stray_dotdot" / "..", sample, sizeof(sample) - 1, move_callback));
    Require(callback_calls == 0);
    Require(!std::filesystem::exists(sandbox / "stray_dotdot"));

    const auto existing_dir = sandbox / "existing_dir";
    Require(std::filesystem::create_directory(existing_dir));
    Require(!savedata::replace_file_with(existing_dir, sample, sizeof(sample) - 1, move_callback));
    Require(callback_calls == 0);
    Require(std::filesystem::is_directory(existing_dir));

    const auto nested_dir = sandbox / "nested" / "sub";
    const auto target_file = nested_dir / "save.bin";
    const std::string initial_bytes = "initial-save-data";
    Require(savedata::replace_file(target_file, initial_bytes.data(), initial_bytes.size()));
    Require(std::filesystem::is_regular_file(target_file));
    Require(ReadFileText(target_file) == initial_bytes);
    Require(CountDirectoryEntries(nested_dir) == 1);

    const std::string updated_bytes = "updated-save-payload-v2";
    Require(savedata::replace_file(target_file, updated_bytes.data(), updated_bytes.size()));
    Require(ReadFileText(target_file) == updated_bytes);
    Require(CountDirectoryEntries(nested_dir) == 1);

    int failing_callback_calls = 0;
    const std::string aborted_bytes = "should-not-overwrite";
    Require(!savedata::replace_file_with(
        target_file, aborted_bytes.data(), aborted_bytes.size(),
        [&](const std::filesystem::path& temporary, const std::filesystem::path& destination) {
            ++failing_callback_calls;
            Require(std::filesystem::is_regular_file(temporary));
            Require(destination == target_file);
            return false;
        }));
    Require(failing_callback_calls == 1);
    Require(ReadFileText(target_file) == updated_bytes);
    Require(CountDirectoryEntries(nested_dir) == 1);

    Require(!savedata::move_replacing(std::filesystem::path(), target_file));
    Require(!savedata::move_replacing(target_file, std::filesystem::path()));
    Require(std::filesystem::is_regular_file(target_file));
    Require(ReadFileText(target_file) == updated_bytes);

    std::filesystem::permissions(target_file, std::filesystem::perms::owner_write,
                                 std::filesystem::perm_options::remove);
    const std::string readonly_updated_bytes = "updated-readonly-save-payload-v3";
    Require(savedata::replace_file(target_file, readonly_updated_bytes.data(), readonly_updated_bytes.size()));
    Require(ReadFileText(target_file) == readonly_updated_bytes);
    Require(CountDirectoryEntries(nested_dir) == 1);

    std::filesystem::permissions(target_file, std::filesystem::perms::owner_write,
                                 std::filesystem::perm_options::remove);
    const auto staged_source = nested_dir / "staged_source.bin";
    const std::string moved_bytes = "moved-onto-readonly-target-v4";
    {
        std::ofstream staged_output(staged_source, std::ios::binary);
        Require(staged_output.is_open());
        staged_output.write(moved_bytes.data(), static_cast<std::streamsize>(moved_bytes.size()));
        staged_output.close();
        Require(staged_output.good());
    }
    Require(savedata::move_replacing(staged_source, target_file));
    Require(!std::filesystem::exists(staged_source));
    Require(ReadFileText(target_file) == moved_bytes);
    Require(CountDirectoryEntries(nested_dir) == 1);

#ifdef _WIN32
    const auto locked_target = sandbox / "locked_readonly.bin";
    const std::string locked_bytes = "locked-readonly-save-data";
    Require(savedata::replace_file(locked_target, locked_bytes.data(), locked_bytes.size()));
    std::filesystem::permissions(locked_target, std::filesystem::perms::owner_write,
                                 std::filesystem::perm_options::remove);
    const DWORD initial_locked_attributes = ::GetFileAttributesW(locked_target.c_str());
    Require(initial_locked_attributes != INVALID_FILE_ATTRIBUTES);
    Require((initial_locked_attributes & FILE_ATTRIBUTE_READONLY) != 0);

    const auto locked_source = sandbox / "locked_source.bin";
    const std::string locked_source_bytes = "should-not-replace-locked-file";
    Require(savedata::replace_file(locked_source, locked_source_bytes.data(), locked_source_bytes.size()));

    const HANDLE lock_handle = ::CreateFileW(locked_target.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Require(lock_handle != INVALID_HANDLE_VALUE);
    const bool moved_locked = savedata::move_replacing(locked_source, locked_target);
    Require(::CloseHandle(lock_handle) != 0);
    Require(!moved_locked);

    const DWORD remaining_attributes = ::GetFileAttributesW(locked_target.c_str());
    Require(remaining_attributes != INVALID_FILE_ATTRIBUTES);
    Require((remaining_attributes & FILE_ATTRIBUTE_READONLY) != 0);
    Require(ReadFileText(locked_target) == locked_bytes);
    Require(std::filesystem::exists(locked_source));
    Require(ReadFileText(locked_source) == locked_source_bytes);
    std::filesystem::permissions(locked_target, std::filesystem::perms::owner_write,
                                 std::filesystem::perm_options::add);

    for (const bool readonly : {false, true}) {
        if (readonly) std::filesystem::permissions(locked_target, std::filesystem::perms::owner_write, std::filesystem::perm_options::remove);
        const std::string released_bytes = readonly ? "readonly-target-released" : "target-released";
        const HANDLE reader = ::CreateFileW(locked_target.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        Require(reader != INVALID_HANDLE_VALUE);
        std::thread release([reader] {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            ::CloseHandle(reader);
        });
        const bool replaced = savedata::replace_file(locked_target, released_bytes.data(), released_bytes.size());
        release.join();
        Require(replaced);
        Require(ReadFileText(locked_target) == released_bytes);
    }
#endif
}

}

int main() {
    for (int call = 0; call < 3; ++call) {
        Require(sceSaveDataGetSavePoint() == 2);
        Require(sceSaveDataGetClientThreadPriority() == 0);
        Require(sceSaveDataDebugGetThreadId() == 0);
    }
    TestSaveDataFile();
    return 0;
}
