#ifndef CORE_LIBS_PRX_LIBKERNEL_FILE_NATIVESTAT_HPP
#define CORE_LIBS_PRX_LIBKERNEL_FILE_NATIVESTAT_HPP

#include <cstdint>
#include <filesystem>
#include <functional>
#include "SceTypes.hpp"

namespace File {

constexpr std::uint32_t GuestFilesystemBlockSize = 0x10000;

struct FileIdentity {
    std::uint64_t device;
    std::uint64_t file;
    bool archived;
    bool operator==(const FileIdentity&) const = default;
};

void FillFileStat(const std::filesystem::path& nativePath, FileStat* sb);
bool TryFillFileStat(const std::filesystem::path& nativePath, FileStat* sb);
void FillFileStat(int nativeDescriptor, FileStat* sb);
bool FillFileStatFromDescriptor(int fd, FileStat* sb);
bool FillLinkStat(const std::filesystem::path& nativePath, FileStat* sb);
#ifndef __APPLE__
bool SetLinkMode(const std::filesystem::path& nativePath, std::uint16_t mode);
#ifndef _WIN32
int KeepLinkMode(const std::filesystem::path& nativePath, const std::function<int()>& change);
#endif
#endif
bool TryReadFileIdentity(const std::filesystem::path& nativePath, FileIdentity* identity);

}

extern "C" bool GuestPathIdentity_nid_no_patch(const char* path, File::FileIdentity* identity);

#endif
