#include "Archive.hpp"
#include "Runtime.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include <zlib.h>
#include <LzmaDec.h>
#include <cstdlib>
#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <limits>
#include <mutex>
#include <set>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace Fios {

namespace {

constexpr std::uint32_t PsarcMagic = 0x50534152u;
constexpr std::uint32_t PsarcCompressionZlib = 0x7a6c6962u;
constexpr std::uint32_t PsarcCompressionLzma = 0x6c7a6d61u;
constexpr std::uint32_t PsarcHeaderBytes = 32u;
constexpr std::uint32_t PsarcMinEntryBytes = 30u;
constexpr std::uint32_t PsarcFlagIgnoreCase = 1u;
constexpr std::uint32_t MaxMountOrder = 0x7fu;
constexpr std::uint32_t MaxTocBytes = 64u * 1024u * 1024u;
constexpr std::uint64_t MaxManifestBytes = 64ull * 1024ull * 1024ull;
constexpr std::uint32_t MaxBlockSize = 16u * 1024u * 1024u;

struct PsarcEntry {
    std::uint32_t blockListStart = 0;
    std::uint64_t uncompressedSize = 0;
    std::uint64_t dataOffset = 0;
};

struct PsarcHeader {
    std::uint16_t majorVersion = 0;
    std::uint16_t minorVersion = 0;
    std::uint32_t compression = 0;
    std::uint32_t tocLength = 0;
    std::uint32_t tocEntrySize = 0;
    std::uint32_t tocEntries = 0;
    std::uint32_t blockSize = 0;
    std::uint32_t flags = 0;
};

std::uint16_t ReadBe16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(p[0]) << 8) | p[1]);
}

std::uint32_t ReadBe24(const std::uint8_t* p) {
    return (static_cast<std::uint32_t>(p[0]) << 16) | (static_cast<std::uint32_t>(p[1]) << 8) | p[2];
}

std::uint32_t ReadBe32(const std::uint8_t* p) {
    return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) | p[3];
}

std::uint64_t ReadBe40(const std::uint8_t* p) {
    return (static_cast<std::uint64_t>(p[0]) << 32) | (static_cast<std::uint64_t>(p[1]) << 24) |
           (static_cast<std::uint64_t>(p[2]) << 16) | (static_cast<std::uint64_t>(p[3]) << 8) | p[4];
}

std::size_t BlockEntryWidth(std::uint32_t blockSize) {
    if (blockSize <= 256u) return 1;
    if (blockSize <= 65536u) return 2;
    if (blockSize <= 16777216u) return 3;
    return 4;
}

std::string LowerAscii(std::string_view text) {
    std::string result(text);
    for (char& ch : result) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return result;
}

std::string CleanPath(std::string_view input) {
    std::string temp(input);
    std::replace(temp.begin(), temp.end(), '\\', '/');
    std::vector<std::string_view> parts;
    const bool absolute = !temp.empty() && temp.front() == '/';
    std::size_t start = 0;
    while (start < temp.size()) {
        const std::size_t end = std::min(temp.find('/', start), temp.size());
        const std::string_view part = std::string_view(temp).substr(start, end - start);
        if (part == "..") {
            if (!parts.empty() && parts.back() != "..") parts.pop_back();
            else if (!absolute) parts.push_back(part);
        } else if (!part.empty() && part != ".") {
            parts.push_back(part);
        }
        start = end + 1;
    }
    std::string out = absolute ? "/" : "";
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i != 0) out += '/';
        out += parts[i];
    }
    return out;
}

std::string CleanRelative(std::string_view input) {
    std::string clean = CleanPath(input);
    while (!clean.empty() && clean.front() == '/') clean.erase(clean.begin());
    while (!clean.empty() && clean.back() == '/') clean.pop_back();
    return clean;
}

bool ParseHeader(const std::uint8_t* raw, PsarcHeader& header) {
    if (ReadBe32(raw) != PsarcMagic) return false;
    header.majorVersion = ReadBe16(raw + 4);
    header.minorVersion = ReadBe16(raw + 6);
    header.compression = ReadBe32(raw + 8);
    header.tocLength = ReadBe32(raw + 12);
    header.tocEntrySize = ReadBe32(raw + 16);
    header.tocEntries = ReadBe32(raw + 20);
    header.blockSize = ReadBe32(raw + 24);
    header.flags = ReadBe32(raw + 28);
    if (header.majorVersion != 1) return false;
    if (header.compression != PsarcCompressionZlib && header.compression != PsarcCompressionLzma) return false;
    if (header.tocLength < PsarcHeaderBytes || header.tocLength > MaxTocBytes) return false;
    if (header.tocEntrySize < PsarcMinEntryBytes) return false;
    if (header.tocEntries == 0) return false;
    if (header.blockSize == 0 || header.blockSize > MaxBlockSize) return false;
    const std::uint64_t entriesBytes = static_cast<std::uint64_t>(header.tocEntries) * header.tocEntrySize;
    if (entriesBytes > header.tocLength - PsarcHeaderBytes) return false;
    return true;
}

bool ReadExactKernel(int descriptor, void* buffer, std::size_t length, std::int64_t offset) {
    std::size_t done = 0;
    while (done < length) {
        const std::int64_t count = sceKernelPread(descriptor, static_cast<char*>(buffer) + done, length - done, offset + static_cast<std::int64_t>(done));
        if (count <= 0) return false;
        done += static_cast<std::size_t>(count);
    }
    return true;
}

bool DecodeLzmaBlock(const std::vector<std::uint8_t>& input, std::vector<std::uint8_t>& output) {
    constexpr std::size_t headerSize = LZMA_PROPS_SIZE + sizeof(std::uint64_t);
    if (input.size() <= headerSize) return false;
    std::uint64_t declared = 0;
    for (unsigned i = 0; i < 8; ++i) declared |= std::uint64_t{input[LZMA_PROPS_SIZE + i]} << (8 * i);
    const bool unknownSize = declared == UINT64_MAX;
    if (!unknownSize && declared != output.size()) return false;
    const ISzAlloc allocator{
        [](ISzAllocPtr, std::size_t bytes) { return std::malloc(bytes); },
        [](ISzAllocPtr, void* pointer) { std::free(pointer); }
    };
    SizeT consumed = input.size() - headerSize;
    SizeT written = output.size();
    ELzmaStatus status = LZMA_STATUS_NOT_SPECIFIED;
    const auto result = LzmaDecode(output.data(), &written, input.data() + headerSize, &consumed,
                                   input.data(), LZMA_PROPS_SIZE, LZMA_FINISH_END, &status, &allocator);
    if (result != SZ_OK || written != output.size() || consumed != input.size() - headerSize) return false;
    return status == LZMA_STATUS_FINISHED_WITH_MARK || (!unknownSize && status == LZMA_STATUS_MAYBE_FINISHED_WITHOUT_MARK);
}

bool HasZlibHeader(const std::uint8_t* data, std::size_t size) {
    if (size < 2) return false;
    if ((data[0] & 0x0fu) != 8u) return false;
    const std::uint32_t check = (static_cast<std::uint32_t>(data[0]) << 8) | data[1];
    return (check % 31u) == 0;
}

} // namespace

struct DirectoryListing {
    std::vector<std::string> names;
    std::unordered_set<std::string> seenKeys;
};

struct MountedArchive {
    SceFiosFH handle = 0;
    std::uint32_t order = 0;
    std::uint64_t sequence = 0;
    int descriptor = -1;
    std::mutex ioMutex;
    std::string mountPath;
    bool ignoreCase = false;
    bool lzma = false;
    std::uint32_t blockSize = 0;
    std::vector<PsarcEntry> entries;
    std::vector<std::uint32_t> blockSizes;
    std::vector<std::uint64_t> cumulativeBlockSizes;
    std::unordered_map<std::string, std::size_t> pathToEntry;
    std::unordered_map<std::string, DirectoryListing> directories;
    std::set<std::string> directorySet;

    ~MountedArchive() {
        if (descriptor >= 0) {
            sceKernelClose(descriptor);
            descriptor = -1;
        }
    }

    std::string KeyFor(std::string_view relPath) const {
        return ignoreCase ? LowerAscii(relPath) : std::string(relPath);
    }

    bool ReadEntryBytes(std::size_t entryIndex, std::uint64_t offset, std::uint64_t length, std::vector<std::uint8_t>& out) {
        if (entryIndex >= entries.size()) return false;
        const PsarcEntry& entry = entries[entryIndex];
        if (offset >= entry.uncompressedSize || length == 0) {
            out.clear();
            return true;
        }
        const std::uint64_t totalBlocks = (entry.uncompressedSize - 1) / blockSize + 1;
        if (entry.blockListStart > blockSizes.size() || totalBlocks > blockSizes.size() - entry.blockListStart) return false;
        const std::uint64_t toRead = std::min(length, entry.uncompressedSize - offset);
        if (toRead > std::numeric_limits<std::size_t>::max()) return false;
        out.resize(static_cast<std::size_t>(toRead));

        const std::uint64_t firstBlock = offset / blockSize;
        const std::uint64_t lastBlock = (offset + toRead - 1) / blockSize;

        const std::uint64_t startOffset = cumulativeBlockSizes[entry.blockListStart];
        const std::uint64_t firstOffset = cumulativeBlockSizes[entry.blockListStart + static_cast<std::size_t>(firstBlock)];
        std::uint64_t diskOffset = entry.dataOffset + (firstOffset - startOffset);

        std::vector<std::uint8_t> compressed;
        std::vector<std::uint8_t> blockBuffer;
        std::uint64_t written = 0;
        const std::lock_guard lock(ioMutex);

        for (std::uint64_t b = firstBlock; b <= lastBlock; ++b) {
            const std::uint64_t blockStart = b * blockSize;
            const std::uint64_t expectedSize = std::min<std::uint64_t>(blockSize, entry.uncompressedSize - blockStart);
            const std::uint32_t rawStored = blockSizes[entry.blockListStart + static_cast<std::size_t>(b)];
            const std::uint64_t storedSize = rawStored == 0 ? blockSize : rawStored;

            if (storedSize == expectedSize) {
                blockBuffer.resize(static_cast<std::size_t>(expectedSize));
                if (!ReadExactKernel(descriptor, blockBuffer.data(), blockBuffer.size(), static_cast<std::int64_t>(diskOffset))) return false;
            } else {
                compressed.resize(static_cast<std::size_t>(storedSize));
                if (!ReadExactKernel(descriptor, compressed.data(), compressed.size(), static_cast<std::int64_t>(diskOffset))) return false;
                blockBuffer.resize(static_cast<std::size_t>(expectedSize));
                if (lzma) {
                    if (!DecodeLzmaBlock(compressed, blockBuffer)) return false;
                } else if (HasZlibHeader(compressed.data(), compressed.size())) {
                    uLongf destLen = static_cast<uLongf>(expectedSize);
                    const int zres = uncompress(blockBuffer.data(), &destLen, compressed.data(), static_cast<uLong>(compressed.size()));
                    if (zres != Z_OK || destLen != expectedSize) return false;
                } else {
                    if (compressed.size() != expectedSize) return false;
                    std::memcpy(blockBuffer.data(), compressed.data(), compressed.size());
                }
            }
            diskOffset += storedSize;

            const std::uint64_t sliceStart = (b == firstBlock) ? (offset - blockStart) : 0;
            const std::uint64_t sliceCount = std::min<std::uint64_t>(expectedSize - sliceStart, toRead - written);
            std::memcpy(out.data() + written, blockBuffer.data() + sliceStart, static_cast<std::size_t>(sliceCount));
            written += sliceCount;
        }
        return true;
    }
};

namespace {

struct ArchiveRegistry {
    std::mutex mutex;
    std::vector<std::shared_ptr<MountedArchive>> mounts;
    std::uint64_t nextSequence = 1;
};

ArchiveRegistry& Archives() {
    static ArchiveRegistry registry;
    return registry;
}

bool MatchMountPrefix(const std::string& mountPath, const std::string& path, std::string& relativeOut) {
    if (mountPath.empty() || mountPath == "/") {
        if (path.starts_with('/') != mountPath.starts_with('/')) return false;
        relativeOut = CleanRelative(path);
        return true;
    }
    if (path.size() < mountPath.size()) return false;
    if (path.compare(0, mountPath.size(), mountPath) != 0) return false;
    if (path.size() == mountPath.size()) {
        relativeOut.clear();
        return true;
    }
    if (path[mountPath.size()] != '/') return false;
    relativeOut = CleanRelative(std::string_view(path).substr(mountPath.size() + 1));
    return true;
}

void RegisterDirectoryEntry(MountedArchive& archive, const std::string& parentKey, const std::string& name) {
    auto& listing = archive.directories[parentKey];
    if (listing.seenKeys.insert(archive.KeyFor(name)).second) listing.names.push_back(name);
}

void RegisterDirectoryHierarchy(MountedArchive& archive, const std::string& cleanEntryPath) {
    archive.directorySet.insert(archive.KeyFor(""));
    std::string current;
    std::size_t start = 0;
    while (start < cleanEntryPath.size()) {
        const std::size_t slash = cleanEntryPath.find('/', start);
        const std::string parentKey = archive.KeyFor(current);
        if (slash == std::string::npos) {
            RegisterDirectoryEntry(archive, parentKey, cleanEntryPath.substr(start));
            break;
        }
        const std::string dirName = cleanEntryPath.substr(start, slash - start);
        RegisterDirectoryEntry(archive, parentKey, dirName);
        if (!current.empty()) current += '/';
        current += dirName;
        archive.directorySet.insert(archive.KeyFor(current));
        start = slash + 1;
    }
}

std::vector<std::shared_ptr<MountedArchive>> SnapshotArchives() {
    const std::lock_guard lock(Archives().mutex);
    return Archives().mounts;
}

} // namespace

std::int32_t ArchiveQueryMountBufferSize(const std::string& archivePath, std::int64_t& outSize) {
    const int descriptor = sceKernelOpen(archivePath.c_str(), SCE_KERNEL_O_RDONLY, 0);
    if (descriptor < 0) return FromKernelError(descriptor);
    std::array<std::uint8_t, PsarcHeaderBytes> raw{};
    const bool readOk = ReadExactKernel(descriptor, raw.data(), raw.size(), 0);
    sceKernelClose(descriptor);
    if (!readOk) return SCE_FIOS_ERROR_BAD_ARCHIVE;
    PsarcHeader header{};
    if (!ParseHeader(raw.data(), header)) return SCE_FIOS_ERROR_BAD_ARCHIVE;
    outSize = static_cast<std::int64_t>(header.tocLength);
    return SCE_FIOS_OK;
}

std::int32_t ArchiveMount(const std::string& archivePath, const std::string& mountPath, std::uint64_t bufferSize, std::uint32_t order, SceFiosFH& outHandle) {
    if (order > MaxMountOrder) return SCE_FIOS_ERROR_BAD_ORDER;
    struct ScopedDescriptor {
        int fd = -1;
        ~ScopedDescriptor() {
            if (fd >= 0) sceKernelClose(fd);
        }
        int Release() {
            const int out = fd;
            fd = -1;
            return out;
        }
    };
    ScopedDescriptor descriptor{sceKernelOpen(archivePath.c_str(), SCE_KERNEL_O_RDONLY, 0)};
    if (descriptor.fd < 0) return FromKernelError(descriptor.fd);

    std::array<std::uint8_t, PsarcHeaderBytes> rawHeader{};
    if (!ReadExactKernel(descriptor.fd, rawHeader.data(), rawHeader.size(), 0)) return SCE_FIOS_ERROR_BAD_ARCHIVE;
    PsarcHeader header{};
    if (!ParseHeader(rawHeader.data(), header)) return SCE_FIOS_ERROR_BAD_ARCHIVE;
    if (bufferSize < header.tocLength) return SCE_FIOS_ERROR_BAD_SIZE;

    std::vector<std::uint8_t> toc(header.tocLength);
    if (!ReadExactKernel(descriptor.fd, toc.data(), toc.size(), 0)) return SCE_FIOS_ERROR_BAD_ARCHIVE;

    auto archive = std::make_shared<MountedArchive>();
    archive->descriptor = descriptor.Release();
    archive->order = order;
    archive->mountPath = CleanPath(mountPath);
    archive->ignoreCase = (header.flags & PsarcFlagIgnoreCase) != 0;
    archive->blockSize = header.blockSize;
    archive->lzma = header.compression == PsarcCompressionLzma;
    archive->entries.resize(header.tocEntries);

    for (std::uint32_t i = 0; i < header.tocEntries; ++i) {
        const std::uint8_t* entryPtr = toc.data() + PsarcHeaderBytes + static_cast<std::size_t>(i) * header.tocEntrySize;
        archive->entries[i].blockListStart = ReadBe32(entryPtr + 16);
        archive->entries[i].uncompressedSize = ReadBe40(entryPtr + 20);
        archive->entries[i].dataOffset = ReadBe40(entryPtr + 25);
    }

    const std::size_t blockTableOffset = PsarcHeaderBytes + static_cast<std::size_t>(header.tocEntries) * header.tocEntrySize;
    const std::size_t blockWidth = BlockEntryWidth(header.blockSize);
    const std::size_t blockTableBytes = header.tocLength - blockTableOffset;
    const std::size_t blockCount = blockTableBytes / blockWidth;
    archive->blockSizes.resize(blockCount);
    archive->cumulativeBlockSizes.resize(blockCount + 1, 0);
    for (std::size_t i = 0; i < blockCount; ++i) {
        const std::uint8_t* p = toc.data() + blockTableOffset + i * blockWidth;
        if (blockWidth == 1) archive->blockSizes[i] = p[0];
        else if (blockWidth == 2) archive->blockSizes[i] = ReadBe16(p);
        else if (blockWidth == 3) archive->blockSizes[i] = ReadBe24(p);
        else archive->blockSizes[i] = ReadBe32(p);
        const std::uint32_t stored = archive->blockSizes[i];
        const std::uint64_t step = stored == 0 ? header.blockSize : stored;
        if (step > std::numeric_limits<std::uint64_t>::max() - archive->cumulativeBlockSizes[i]) {
            return SCE_FIOS_ERROR_BAD_ARCHIVE;
        }
        archive->cumulativeBlockSizes[i + 1] = archive->cumulativeBlockSizes[i] + step;
    }

    for (const PsarcEntry& entry : archive->entries) {
        if (entry.uncompressedSize == 0) continue;
        const std::uint64_t totalBlocks = (entry.uncompressedSize - 1) / header.blockSize + 1;
        if (entry.blockListStart > archive->blockSizes.size() || totalBlocks > archive->blockSizes.size() - entry.blockListStart) {
            return SCE_FIOS_ERROR_BAD_ARCHIVE;
        }
        if (entry.uncompressedSize > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            return SCE_FIOS_ERROR_BAD_ARCHIVE;
        }
        const std::uint64_t span = archive->cumulativeBlockSizes[entry.blockListStart + static_cast<std::size_t>(totalBlocks)] -
                                   archive->cumulativeBlockSizes[entry.blockListStart];
        if (span > std::numeric_limits<std::uint64_t>::max() - entry.dataOffset) {
            return SCE_FIOS_ERROR_BAD_ARCHIVE;
        }
    }
    if (archive->entries[0].uncompressedSize > MaxManifestBytes) {
        return SCE_FIOS_ERROR_BAD_ARCHIVE;
    }

    std::vector<std::uint8_t> manifestBytes;
    if (!archive->ReadEntryBytes(0, 0, archive->entries[0].uncompressedSize, manifestBytes)) {
        return SCE_FIOS_ERROR_BAD_ARCHIVE;
    }

    archive->directorySet.insert(archive->KeyFor(""));
    const std::string_view manifest(reinterpret_cast<const char*>(manifestBytes.data()), manifestBytes.size());
    std::size_t entryIndex = 1;
    std::size_t pos = 0;
    while (pos < manifest.size() && entryIndex < archive->entries.size()) {
        std::size_t end = manifest.find('\n', pos);
        if (end == std::string_view::npos) end = manifest.size();
        std::string_view line = manifest.substr(pos, end - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const std::string clean = CleanRelative(line);
        if (clean.size() > SCE_FIOS_PATH_MAX || clean == ".." || clean.rfind("../", 0) == 0) {
            return SCE_FIOS_ERROR_BAD_ARCHIVE;
        }
        if (!clean.empty()) {
            archive->pathToEntry[archive->KeyFor(clean)] = entryIndex;
            RegisterDirectoryHierarchy(*archive, clean);
        }
        ++entryIndex;
        pos = end + 1;
    }

    auto sentinelFile = std::make_shared<FileHandle>();
    sentinelFile->path = archivePath;
    const SceFiosFH handle = AddFile(sentinelFile);
    if (handle < 0) return handle;
    archive->handle = handle;

    {
        const std::lock_guard lock(Archives().mutex);
        archive->sequence = Archives().nextSequence++;
        Archives().mounts.push_back(archive);
        std::stable_sort(Archives().mounts.begin(), Archives().mounts.end(), [](const auto& a, const auto& b) {
            if (a->order != b->order) return a->order < b->order;
            return a->sequence < b->sequence;
        });
    }

    outHandle = handle;
    return SCE_FIOS_OK;
}

std::int32_t ArchiveUnmount(SceFiosFH handle) {
    std::shared_ptr<MountedArchive> removed;
    {
        const std::lock_guard lock(Archives().mutex);
        auto& mounts = Archives().mounts;
        const auto it = std::find_if(mounts.begin(), mounts.end(), [handle](const auto& m) { return m->handle == handle; });
        if (it == mounts.end()) return SCE_FIOS_ERROR_BAD_FH;
        removed = *it;
        mounts.erase(it);
    }
    RemoveFile(handle);
    return SCE_FIOS_OK;
}

void ArchiveUnmountAll() {
    std::vector<SceFiosFH> handles;
    {
        const std::lock_guard lock(Archives().mutex);
        for (const auto& mount : Archives().mounts) handles.push_back(mount->handle);
        Archives().mounts.clear();
    }
    for (const SceFiosFH handle : handles) RemoveFile(handle);
}

bool ArchiveStatPath(const std::string& path, SceFiosStat& outStat) {
    const std::string clean = CleanPath(path);
    for (const auto& archive : SnapshotArchives()) {
        std::string rel;
        if (!MatchMountPrefix(archive->mountPath, clean, rel)) continue;
        const std::string key = archive->KeyFor(rel);
        const auto found = archive->pathToEntry.find(key);
        if (found != archive->pathToEntry.end()) {
            outStat = SceFiosStat{};
            outStat.fileSize = static_cast<SceFiosOffset>(archive->entries[found->second].uncompressedSize);
            outStat.statFlags = 0;
            outStat.mode = 0100444;
            return true;
        }
        if (archive->directorySet.count(key) != 0) {
            outStat = SceFiosStat{};
            outStat.fileSize = 0;
            outStat.statFlags = SCE_FIOS_STAT_DIRECTORY;
            outStat.mode = 0040555;
            return true;
        }
    }
    return false;
}

std::shared_ptr<ArchiveFile> ArchiveOpenFile(const std::string& path, bool* outIsDirectory) {
    if (outIsDirectory != nullptr) *outIsDirectory = false;
    const std::string clean = CleanPath(path);
    for (const auto& archive : SnapshotArchives()) {
        std::string rel;
        if (!MatchMountPrefix(archive->mountPath, clean, rel)) continue;
        const std::string key = archive->KeyFor(rel);
        const auto found = archive->pathToEntry.find(key);
        if (found != archive->pathToEntry.end()) {
            auto file = std::make_shared<ArchiveFile>();
            file->archive = archive;
            file->entryIndex = found->second;
            file->uncompressedSize = archive->entries[found->second].uncompressedSize;
            return file;
        }
        if (archive->directorySet.count(key) != 0) {
            if (outIsDirectory != nullptr) *outIsDirectory = true;
            return nullptr;
        }
    }
    return nullptr;
}

std::int64_t ArchiveReadFile(const ArchiveFile& file, void* destination, std::uint64_t length, std::int64_t offset) {
    if (offset < 0) return SCE_FIOS_ERROR_BAD_OFFSET;
    if (!file.archive) return SCE_FIOS_ERROR_BAD_FH;
    std::vector<std::uint8_t> data;
    if (!file.archive->ReadEntryBytes(file.entryIndex, static_cast<std::uint64_t>(offset), length, data)) {
        return SCE_FIOS_ERROR_DECOMPRESSION;
    }
    if (!data.empty() && !CopyOut(destination, data.data(), data.size())) {
        return SCE_FIOS_ERROR_BAD_PTR;
    }
    return static_cast<std::int64_t>(data.size());
}

bool ArchiveListDirectory(const std::string& path, std::vector<std::string>& outNames) {
    const std::string clean = CleanPath(path);
    const auto archives = SnapshotArchives();
    bool archiveDirectory = false;
    std::unordered_set<std::string> seenNames;
    for (const std::string& existing : outNames) seenNames.insert(existing);
    for (std::size_t i = 0; i < archives.size(); ++i) {
        const auto& archive = archives[i];
        const auto addName = [&](const std::string& name) {
            for (std::size_t j = 0; j < i; ++j) {
                std::string earlierRel;
                if (!MatchMountPrefix(archives[j]->mountPath, clean, earlierRel)) continue;
                const std::string earlierChildKey = archives[j]->KeyFor(earlierRel.empty() ? name : (earlierRel + "/" + name));
                if (archives[j]->pathToEntry.count(earlierChildKey) != 0 || archives[j]->directorySet.count(earlierChildKey) != 0) return;
            }
            if (seenNames.insert(name).second) outNames.push_back(name);
        };
        std::string rel;
        if (!MatchMountPrefix(archive->mountPath, clean, rel)) {
            if (MatchMountPrefix(clean, archive->mountPath, rel) && rel.find('/') == std::string::npos) addName(rel);
            continue;
        }
        const std::string key = archive->KeyFor(rel);
        if (archive->pathToEntry.count(key) != 0) break;
        if (archive->directorySet.count(key) == 0) continue;
        archiveDirectory = true;
        const auto it = archive->directories.find(key);
        if (it == archive->directories.end()) continue;
        for (const std::string& name : it->second.names) addName(name);
    }
    return archiveDirectory;
}

} // namespace Fios
