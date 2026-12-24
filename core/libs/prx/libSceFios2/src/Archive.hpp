#pragma once

#include "prx/libSceFios2/include/Types.hpp"
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace Fios {

struct DecodedBlock {
    static constexpr std::uint64_t none = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t index = none;
    std::vector<std::uint8_t> bytes;
};

struct ArchiveFile {
    std::shared_ptr<struct MountedArchive> archive;
    std::size_t entryIndex = 0;
    std::uint64_t uncompressedSize = 0;
    DecodedBlock lastBlock;
};

std::int32_t ArchiveQueryMountBufferSize(const std::string& archivePath, std::int64_t& outSize);
std::int32_t ArchiveMount(const std::string& archivePath, const std::string& mountPath, std::uint64_t bufferSize, std::uint32_t order, SceFiosFH& outHandle);
std::int32_t ArchiveUnmount(SceFiosFH handle);
void ArchiveUnmountAll();

bool ArchiveStatPath(const std::string& path, SceFiosStat& outStat);
std::shared_ptr<ArchiveFile> ArchiveOpenFile(const std::string& path, bool* outIsDirectory = nullptr);
std::int64_t ArchiveReadFile(ArchiveFile& file, void* destination, std::uint64_t length, std::int64_t offset);
bool ArchiveListDirectory(const std::string& path, std::vector<std::string>& outNames);

} // namespace Fios
