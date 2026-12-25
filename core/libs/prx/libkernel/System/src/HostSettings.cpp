#include "prx/libkernel/System/include/HostSettings.hpp"
#include "prx/libc/include/HostExecutable.hpp"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace HostSettings {

namespace {

constexpr const char* FileName = "anyps5-settings.ini";

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() { errno = saved; }
};

}

std::vector<Setting> Parse(std::istream& input, const std::string&) {
    std::vector<Setting> settings;
    std::string line;
    while (std::getline(input, line)) {
        const auto separator = line.find('=');
        if (separator != std::string::npos) settings.emplace_back(line.substr(0, separator), line.substr(separator + 1));
    }
    return settings;
}

std::size_t Apply(const std::vector<Setting>& settings) {
    std::size_t applied = 0;
    for (const auto& [name, value] : settings) {
        if (std::getenv(name.c_str()) != nullptr) continue;
#ifdef _WIN32
        const bool set = _putenv_s(name.c_str(), value.c_str()) == 0;
#else
        const bool set = setenv(name.c_str(), value.c_str(), 0) == 0;
#endif
        if (!set) throw std::runtime_error("cannot set " + name);
        ++applied;
    }
    return applied;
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
    const auto settings = Parse(file, FileName);
    const std::size_t applied = Apply(settings);
    std::fprintf(stderr, "[settings] %s: %zu applied, %zu already set\n", FileName, applied, settings.size() - applied);
}

}
