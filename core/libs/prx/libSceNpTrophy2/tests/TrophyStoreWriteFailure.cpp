#include "prx/libSceNpTrophy2/include/TrophyStore.hpp"

#include <cstdio>
#include <filesystem>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>

namespace {

namespace fs = std::filesystem;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void CheckFailedRename(const fs::path& directory) {
    constexpr int userId = 0x10000000;
    constexpr unsigned serviceLabel = 0;
    NpTrophy2::TrophyStore store(directory);
    Require(store.Unlock(userId, serviceLabel, 0, 1000), "could not create the initial trophy record");
    const auto record = store.RecordPath(userId, serviceLabel);
    const auto backup = directory / "original";
    fs::rename(record, backup);
    Require(fs::create_directory(record), "could not block the destination path");

    bool renameFailed = false;
    try {
        store.Unlock(userId, serviceLabel, 1, 2000);
    } catch (const fs::filesystem_error& error) {
        renameFailed = error.path2() == record;
    }
    Require(renameFailed, "publishing the trophy record did not fail at rename");
    Require(!store.UnlockTick(userId, serviceLabel, 1), "a failed write published an unlock in memory");
    for (const auto& entry : fs::directory_iterator(directory)) {
        Require(entry.path() == record || entry.path() == backup, "failed trophy record rename left a staging file");
    }

    Require(fs::remove(record), "could not unblock the destination path");
    fs::rename(backup, record);
    Require(store.Unlock(userId, serviceLabel, 1, 3000), "retrying the trophy record write failed");
    NpTrophy2::TrophyStore reloaded(directory);
    Require(reloaded.UnlockTick(userId, serviceLabel, 0) == 1000 && reloaded.UnlockTick(userId, serviceLabel, 1) == 3000,
            "the retried write did not persist both unlocks");
}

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
    CheckFailedRename(directory);
    std::puts("Trophy record write failure tests passed");
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
