#include "prx/libSceSaveData/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

static void Require(bool value, const char* message) {
    if (!value) {
        std::fprintf(stderr, "Unchanged save-data memory: %s\n", message);
        std::exit(1);
    }
}

static std::vector<char> Read(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    Require(file.is_open(), "open a file to read");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

static void Write(const std::filesystem::path& path, const std::vector<char>& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    Require(static_cast<bool>(file), "write a file");
}

static std::filesystem::file_time_type Age(const std::filesystem::path& path) {
    std::filesystem::last_write_time(path, std::filesystem::last_write_time(path) - std::chrono::hours(1));
    return std::filesystem::last_write_time(path);
}

static bool WrittenSince(const std::filesystem::path& path, std::filesystem::file_time_type aged) {
    return std::filesystem::last_write_time(path) != aged;
}

static std::vector<char> Journal(std::uint64_t offset, std::string_view text) {
    std::vector<char> journal{'A', 'P', 'S', '5', 'M', 'J', 'N', '1'};
    const std::uint64_t size = text.size();
    const auto append = [&](const void* data, std::size_t bytes) {
        const auto* const from = static_cast<const char*>(data);
        journal.insert(journal.end(), from, from + bytes);
    };
    append(&offset, sizeof(offset));
    append(&size, sizeof(size));
    append(text.data(), text.size());
    return journal;
}

int main() {
    const auto previous = std::filesystem::current_path();
    const auto root = std::filesystem::temp_directory_path() /
        ("anyps5-memory-unchanged-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directory(root), "create the save root");
    std::filesystem::current_path(root);
    constexpr std::int32_t userId = 7533;
    const auto memoryPath = std::filesystem::path("_sd_mem/u7533/slot0.bin");
    const auto journalPath = std::filesystem::path("_sd_mem/u7533/slot0.journal");
    const auto paramPath = std::filesystem::path("_sd_mem/u7533/slot0.param");

    Require(sceSaveDataInitialize3(nullptr) == 0, "initialize save data");
    SaveDataMemorySetup2 setup{};
    setup.user_id = userId;
    setup.memory_size = 64;
    SaveDataMemorySetupResult result{};
    Require(sceSaveDataSetupSaveDataMemory2(&setup, &result) == 0, "set up the memory");
    std::vector<char> expected(64, 0);

    std::array<char, 8> first{'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h'};
    std::array<char, 4> second{'w', 'x', 'y', 'z'};
    std::array<SaveDataMemoryData, 2> data{{{first.data(), first.size(), 8}, {second.data(), second.size(), 60}}};
    SaveDataParam param{};
    param.user_param = 17;
    SaveDataMemorySet2 set{};
    set.user_id = userId;
    set.data = data.data();
    set.data_num = static_cast<std::uint32_t>(data.size());
    set.param = &param;
    const auto store = [&](const char* message) {
        Require(sceSaveDataSetSaveDataMemory2(&set) == 0, message);
        Require(Read(memoryPath) == expected, message);
        const auto stored = Read(paramPath);
        Require(stored.size() == sizeof(param) && std::memcmp(stored.data(), &param, sizeof(param)) == 0, message);
        Require(!std::filesystem::exists(journalPath), message);
    };
    std::copy(first.begin(), first.end(), expected.begin() + 8);
    std::copy(second.begin(), second.end(), expected.begin() + 60);
    store("store new data and a new param");

    auto memoryAged = Age(memoryPath);
    auto paramAged = Age(paramPath);
    store("store the same data and param again");
    Require(!WrittenSince(memoryPath, memoryAged), "the memory file was written again with the bytes it holds");
    Require(!WrittenSince(paramPath, paramAged), "the param file was written again with the bytes it holds");

    second[1] = '!';
    expected[61] = '!';
    store("change one byte of the second range");
    Require(WrittenSince(memoryPath, memoryAged), "a changed byte reaches the memory file");
    Require(!WrittenSince(paramPath, paramAged), "the param file was written again beside changed data");

    memoryAged = Age(memoryPath);
    param.user_param = 24;
    store("change only the param");
    Require(!WrittenSince(memoryPath, memoryAged), "the memory file was written again beside a changed param");
    Require(WrittenSince(paramPath, paramAged), "a changed param reaches its file");

    set.data = nullptr;
    paramAged = Age(paramPath);
    store("store the same param without data");
    Require(!WrittenSince(paramPath, paramAged), "the param file was written again without data");
    Require(std::filesystem::remove(paramPath), "remove the param file");
    store("store the param again after its file is gone");
    set.data = data.data();

    std::array<char, 8> replaced{'1', '2', '3', '4', '5', '6', '7', '8'};
    std::array<char, 4> restored{'a', 'b', 'c', 'd'};
    data = {{{replaced.data(), replaced.size(), 8}, {restored.data(), restored.size(), 8}}};
    std::copy_n("5678", 4, expected.begin() + 12);
    store("keep a later range that restores bytes an earlier range replaces");

    data = {{{first.data(), first.size(), 8}, {second.data(), second.size(), 60}}};
    std::copy(first.begin(), first.end(), expected.begin() + 8);
    store("store the first data again");
    auto foreign = expected;
    foreign[9] = '?';
    Write(memoryPath, foreign);
    store("store over bytes another program changed");
    Write(journalPath, Journal(8, "jour"));
    store("store over the bytes of a journal that is still pending");

    Require(sceSaveDataTerminate() == 0, "terminate save data");
    std::filesystem::current_path(previous);
    std::filesystem::remove_all(root);
    return 0;
}
