#include "prx/libSceNpTrophy2/include/TrophyStore.hpp"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <random>
#include <stdexcept>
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

namespace fs = std::filesystem;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void CheckBlockedRecord(const fs::path& directory) {
    constexpr int userId = 0x10000000;
    constexpr unsigned serviceLabel = 0;
    NpTrophy2::TrophyStore store(directory);
    Require(store.Unlock(userId, serviceLabel, 0, 1000), "could not create the initial trophy record");
    const auto record = store.RecordPath(userId, serviceLabel);
    const auto backup = directory / "original";
    fs::rename(record, backup);
    Require(fs::create_directory(record), "could not block the destination path");

    bool updateFailed = false;
    try {
        store.Unlock(userId, serviceLabel, 1, 2000);
    } catch (const std::runtime_error& error) {
        updateFailed = std::string(error.what()).find(record.string()) != std::string::npos;
    }
    Require(updateFailed, "refreshing the obstructed record did not report the record path");
    Require(!store.UnlockTick(userId, serviceLabel, 1), "a failed write published an unlock in memory");
    for (const auto& entry : fs::directory_iterator(directory)) {
        Require(entry.path() == record || entry.path() == backup, "failed trophy record update left a staging file");
    }

    Require(fs::remove(record), "could not unblock the destination path");
    fs::rename(backup, record);
    Require(store.Unlock(userId, serviceLabel, 1, 3000), "retrying the trophy record write failed");
    NpTrophy2::TrophyStore reloaded(directory);
    Require(reloaded.UnlockTick(userId, serviceLabel, 0) == 1000 && reloaded.UnlockTick(userId, serviceLabel, 1) == 3000,
            "the retried write did not persist both unlocks");
}

#ifdef _WIN32
void CheckBriefLock(const fs::path& directory) {
    constexpr int userId = 0x10000000;
    constexpr unsigned serviceLabel = 1;
    NpTrophy2::TrophyStore store(directory);
    Require(store.Unlock(userId, serviceLabel, 0, 1000), "could not create the record to lock");
    const HANDLE reader = CreateFileW(store.RecordPath(userId, serviceLabel).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Require(reader != INVALID_HANDLE_VALUE, "could not open the record as another program does");
    std::thread release([reader] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        CloseHandle(reader);
    });
    bool unlocked = false;
    try {
        unlocked = store.Unlock(userId, serviceLabel, 1, 2000);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
    }
    release.join();
    Require(unlocked, "a reader that closed the record soon after lost the unlock");
    NpTrophy2::TrophyStore reloaded(directory);
    Require(reloaded.UnlockTick(userId, serviceLabel, 0) == 1000 && reloaded.UnlockTick(userId, serviceLabel, 1) == 2000, "the record does not hold both unlocks");
}
#endif

}

int main() try {
    const auto directory = fs::temp_directory_path() / ("anyps5-trophy-write-" + std::to_string(std::random_device{}()));
    Require(fs::create_directory(directory), "could not create the test directory");
    struct Cleanup {
        const fs::path& directory;
        ~Cleanup() {
            std::error_code ignored;
            fs::remove_all(directory, ignored);
        }
    } cleanup{directory};
#ifdef _WIN32
    CheckBriefLock(directory);
    fs::remove_all(directory);
    fs::create_directory(directory);
#endif
    CheckBlockedRecord(directory);
    std::puts("Trophy record write failure tests passed");
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
