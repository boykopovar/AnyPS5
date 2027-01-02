#ifndef CORE_LIBS_TESTS_LONGHOSTDIRECTORY_HPP
#define CORE_LIBS_TESTS_LONGHOSTDIRECTORY_HPP

#include "prx/libc/include/WindowsVerbatimPath.hpp"

#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

class LongHostDirectory {
public:
    explicit LongHostDirectory(const std::filesystem::path& root)
        : full(root / std::string(120, 'd') / std::string(120, 'e')), created{Native(full.parent_path()), Native(full)} {
        for (const auto& directory : created) std::filesystem::create_directory(directory);
    }

    ~LongHostDirectory() {
        for (auto path = created.rbegin(); path != created.rend(); ++path) std::filesystem::remove(*path);
    }

    LongHostDirectory(const LongHostDirectory&) = delete;
    LongHostDirectory& operator=(const LongHostDirectory&) = delete;

    const std::filesystem::path& Path() const { return full; }

    std::filesystem::path File(const std::string& name) {
        created.push_back(Native(full / name));
        return created.back();
    }

    std::string GuestFile(const std::string& mount, const std::string& name) const {
        return mount + "/" + std::string(120, 'd') + "/" + std::string(120, 'e') + "/" + name;
    }

private:
    static std::filesystem::path Native(const std::filesystem::path& path) {
        std::error_code error;
        auto native = NativeVerbatimPath_nid_no_patch(path, error);
        if (error) throw std::filesystem::filesystem_error("long host directory", path, error);
        return native;
    }

    std::filesystem::path full;
    std::vector<std::filesystem::path> created;
};

#endif
