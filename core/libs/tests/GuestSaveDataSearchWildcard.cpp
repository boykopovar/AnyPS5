#include "prx/libSceSaveData/include/Api.hpp"
#include "prx/libSceSaveData.native/include/Api.hpp"
#include "SceTypes.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

bool MatchReference(const std::string& text, const char* pattern) {
    if (pattern == nullptr || pattern[0] == '\0') return true;
    const std::size_t n = text.size();
    const std::size_t m = std::strlen(pattern);
    std::vector<std::uint8_t> previous(m + 1, 0);
    std::vector<std::uint8_t> current(m + 1, 0);
    previous[0] = 1;
    for (std::size_t j = 1; j <= m; ++j) {
        if (pattern[j - 1] == '%') previous[j] = previous[j - 1];
    }
    for (std::size_t i = 1; i <= n; ++i) {
        current[0] = 0;
        for (std::size_t j = 1; j <= m; ++j) {
            const char p = pattern[j - 1];
            if (p == '%') {
                current[j] = static_cast<std::uint8_t>(current[j - 1] || previous[j]);
            } else if (p == '_' || p == text[i - 1]) {
                current[j] = previous[j - 1];
            } else {
                current[j] = 0;
            }
        }
        previous.swap(current);
    }
    return previous[m] != 0;
}

std::vector<std::string> RunSearch(const char* pattern, bool second) {
    SceSaveDataDirName name{};
    SaveDataDirNameSearchCond cond{};
    cond.user_id = 1;
    if (pattern != nullptr) {
        const std::size_t length = std::strlen(pattern);
        Require(length < sizeof(name.data), "test pattern exceeds SceSaveDataDirName capacity");
        std::memcpy(name.data, pattern, length + 1);
        cond.dir_name = &name;
    }
    std::array<SceSaveDataDirName, 16> foundNames{};
    SaveDataDirNameSearchResult result{};
    result.dir_names = foundNames.data();
    result.dir_names_num = static_cast<std::uint32_t>(foundNames.size());
    const int rc = second ? sceSaveDataDirNameSearch2(&cond, &result) : sceSaveDataDirNameSearch(&cond, &result);
    Require(rc == 0, "directory search failed");
    Require(result.hit_num == result.set_num, "result buffer must fit all matching test saves");
    std::vector<std::string> actual;
    for (std::uint32_t i = 0; i < result.set_num; ++i) {
        actual.emplace_back(foundNames[i].data);
    }
    return actual;
}

void VerifyPatterns() {
    const std::string longA(31, 'A');
    const std::vector<std::string> saves{
        "A",
        "AAB",
        "AB",
        "ABA",
        "ABAB",
        "ABCBX",
        "AXB",
        "BA",
        longA,
    };
    for (const auto& save : saves) {
        std::filesystem::create_directories(std::filesystem::path("_sd") / save);
    }
    std::vector<std::string> sortedSaves = saves;
    std::sort(sortedSaves.begin(), sortedSaves.end());

    const std::array<const char*, 34> patterns{
        nullptr,
        "",
        "%",
        "%%",
        "%%%",
        "_",
        "__",
        "_%",
        "%_",
        "%_%",
        "A%",
        "%A",
        "%%A",
        "A%%",
        "A%%B",
        "A%B",
        "A%_%_",
        "A%_%_%",
        "%AB",
        "AB%",
        "%AB%A",
        "%A%B%A",
        "%A_B%",
        "A%B_",
        "%B_",
        "%%%A%%%B%%%",
        "_%B_%",
        "%A%A%A%A%A%A%A%A%A%A%A%A%A%A%AA",
        "%A%A%A%A%A%A%A%A%A%A%A%A%A%A%AZ",
        "%%%%%%%%%%%%%%%Z",
        "_%_%_%_%_%_%_%_%_%_%_%_%_%_%_Z",
        "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
        "%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%",
        "%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%Z",
    };

    for (const char* pattern : patterns) {
        std::vector<std::string> expected;
        for (const auto& save : sortedSaves) {
            if (MatchReference(save, pattern)) expected.push_back(save);
        }
        Require(RunSearch(pattern, false) == expected, "sceSaveDataDirNameSearch wildcard mismatch");
        Require(RunSearch(pattern, true) == expected, "sceSaveDataDirNameSearch2 wildcard mismatch");
    }
}

}

int main() {
    const auto previous = std::filesystem::current_path();
    const auto root = std::filesystem::temp_directory_path() /
        ("anyps5-savedata-wildcard-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(root);
    std::filesystem::current_path(root);
    int status = 0;
    try {
        Require(sceSaveDataInitialize3(nullptr) == 0, "sceSaveDataInitialize3 failed");
        VerifyPatterns();
        Require(sceSaveDataTerminate() == 0, "sceSaveDataTerminate failed");
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        status = 1;
    }
    std::filesystem::current_path(previous);
    std::filesystem::remove_all(root);
    return status;
}
