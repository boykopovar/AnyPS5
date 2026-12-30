#include "prx/libkernel/System/include/HostSettings.hpp"
#include "prx/libc/include/HostExecutable.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string_view>

namespace HostSettings {

namespace {

constexpr const char* FileName = "anyps5-settings.ini";

constexpr std::array<std::string_view, 8> Names{
    "ANYPS5_FULLSCREEN", "ANYPS5_WINDOW_MODE", "ANYPS5_WINDOW_SIZE", "ANYPS5_DISPLAY_INDEX",
    "ANYPS5_ASPECT", "ANYPS5_UPSCALE", "ANYPS5_FSR_SHARPNESS", "APS5_OUTPUT_RESOLUTION",
};

std::string_view Trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) return {};
    return text.substr(first, text.find_last_not_of(" \t\r") - first + 1);
}

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() { errno = saved; }
};

}

std::vector<Setting> Parse(std::istream& input, const std::string& source) {
    std::vector<Setting> settings;
    std::string line;
    for (std::size_t number = 1; std::getline(input, line); ++number) {
        const auto fail = [&](const std::string& reason) { throw std::runtime_error(source + ":" + std::to_string(number) + ": " + reason); };
        if (number == 1) {
            if (line.starts_with("\xFF\xFE") || line.starts_with("\xFE\xFF")) fail("save the file as UTF-8");
            if (line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
        }
        if (line.find('\0') != std::string::npos) fail("the line contains a NUL byte");
        const std::string_view text = Trim(std::string_view(line).substr(0, line.find_first_of("#;")));
        if (text.empty()) continue;
        const auto separator = text.find('=');
        const std::string name(Trim(text.substr(0, separator)));
        if (separator == std::string_view::npos || name.empty()) fail("expected NAME=value");
        if (std::ranges::find(Names, name) == Names.end()) fail("unknown setting \"" + name + "\"");
        if (std::ranges::find(settings, name, &Setting::first) != settings.end()) fail(name + " is set twice");
        const std::string_view value = Trim(text.substr(separator + 1));
        if (value.empty()) fail(name + " has no value");
        settings.emplace_back(name, value);
    }
    if (input.bad()) throw std::runtime_error("cannot read " + source);
    return settings;
}

bool Apply(const Setting& setting) {
    const auto& [name, value] = setting;
    if (std::getenv(name.c_str()) != nullptr) return false;
#ifdef _WIN32
    const bool set = _putenv_s(name.c_str(), value.c_str()) == 0;
#else
    const bool set = setenv(name.c_str(), value.c_str(), 0) == 0;
#endif
    if (!set) throw std::runtime_error("cannot set " + name);
    return true;
}

void LoadBesideExecutable() {
    const ErrnoGuard restoreErrno;
    std::filesystem::path path;
    try {
        path = HostExecutable::Own("settings").parent_path() / FileName;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "[settings] %s not read: %s\n", FileName, error.what());
        return;
    }
    std::error_code error;
    const auto status = std::filesystem::status(path, error);
    if (status.type() == std::filesystem::file_type::not_found) return;
    std::ifstream file;
    if (status.type() == std::filesystem::file_type::regular) file.open(path, std::ios::binary);
    if (!file.is_open()) throw std::runtime_error(std::string("cannot read ") + FileName);
    std::string summary;
    for (const auto& setting : Parse(file, FileName)) {
        summary += summary.empty() ? "" : ", ";
        summary += Apply(setting) ? setting.first + "=" + setting.second + " applied" : setting.first + " already set";
    }
    std::fprintf(stderr, "[settings] %s: %s\n", FileName, summary.empty() ? "no settings" : summary.c_str());
}

}
