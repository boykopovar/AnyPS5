#include "prx/libSceFios2/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <zlib.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

void Require(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "guest_fios2_archive check failed at line %d\n", line);
        std::abort();
    }
}

#define REQUIRE(condition) Require((condition), __LINE__)

void WriteBe16(std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xffu));
    out.push_back(static_cast<std::uint8_t>(value & 0xffu));
}

void WriteBe32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>((value >> 24) & 0xffu));
    out.push_back(static_cast<std::uint8_t>((value >> 16) & 0xffu));
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xffu));
    out.push_back(static_cast<std::uint8_t>(value & 0xffu));
}

void WriteBe40(std::vector<std::uint8_t>& out, std::uint64_t value) {
    out.push_back(static_cast<std::uint8_t>((value >> 32) & 0xffu));
    out.push_back(static_cast<std::uint8_t>((value >> 24) & 0xffu));
    out.push_back(static_cast<std::uint8_t>((value >> 16) & 0xffu));
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xffu));
    out.push_back(static_cast<std::uint8_t>(value & 0xffu));
}

struct InputEntry {
    std::string path;
    std::vector<std::uint8_t> data;
    bool compress = false;
};

std::vector<std::uint8_t> BuildPsarc(const std::vector<InputEntry>& files, std::uint32_t blockSize, std::uint32_t flags) {
    std::string manifestText;
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (i != 0) manifestText += '\n';
        manifestText += files[i].path;
    }

    std::vector<InputEntry> allEntries;
    allEntries.push_back({"", std::vector<std::uint8_t>(manifestText.begin(), manifestText.end()), false});
    for (const auto& f : files) allEntries.push_back(f);

    struct BuiltEntry {
        std::uint32_t blockStart = 0;
        std::uint64_t uncompressedSize = 0;
        std::vector<std::uint8_t> payload;
    };

    std::vector<std::uint16_t> blockSizes;
    std::vector<BuiltEntry> built(allEntries.size());

    for (std::size_t i = 0; i < allEntries.size(); ++i) {
        built[i].blockStart = static_cast<std::uint32_t>(blockSizes.size());
        built[i].uncompressedSize = allEntries[i].data.size();
        const auto& src = allEntries[i].data;
        for (std::size_t offset = 0; offset < src.size(); offset += blockSize) {
            const std::size_t chunkLen = std::min<std::size_t>(blockSize, src.size() - offset);
            if (allEntries[i].compress) {
                uLongf destLen = compressBound(static_cast<uLong>(chunkLen));
                std::vector<std::uint8_t> zbuf(destLen);
                REQUIRE(compress2(zbuf.data(), &destLen, src.data() + offset, static_cast<uLong>(chunkLen), Z_BEST_COMPRESSION) == Z_OK);
                if (destLen < chunkLen) {
                    zbuf.resize(destLen);
                    blockSizes.push_back(static_cast<std::uint16_t>(destLen));
                    built[i].payload.insert(built[i].payload.end(), zbuf.begin(), zbuf.end());
                    continue;
                }
            }
            blockSizes.push_back(chunkLen == blockSize ? 0u : static_cast<std::uint16_t>(chunkLen));
            built[i].payload.insert(built[i].payload.end(), src.begin() + static_cast<std::ptrdiff_t>(offset), src.begin() + static_cast<std::ptrdiff_t>(offset + chunkLen));
        }
    }

    const std::uint32_t tocLength = 32u + static_cast<std::uint32_t>(built.size()) * 30u + static_cast<std::uint32_t>(blockSizes.size()) * 2u;
    std::vector<std::uint8_t> image;
    WriteBe32(image, 0x50534152u);
    WriteBe16(image, 1u);
    WriteBe16(image, 4u);
    WriteBe32(image, 0x7a6c6962u);
    WriteBe32(image, tocLength);
    WriteBe32(image, 30u);
    WriteBe32(image, static_cast<std::uint32_t>(built.size()));
    WriteBe32(image, blockSize);
    WriteBe32(image, flags);

    std::uint64_t dataOffset = tocLength;
    for (const auto& entry : built) {
        for (int m = 0; m < 16; ++m) image.push_back(0);
        WriteBe32(image, entry.blockStart);
        WriteBe40(image, entry.uncompressedSize);
        WriteBe40(image, dataOffset);
        dataOffset += entry.payload.size();
    }
    for (const std::uint16_t sz : blockSizes) WriteBe16(image, sz);
    REQUIRE(image.size() == tocLength);
    for (const auto& entry : built) image.insert(image.end(), entry.payload.begin(), entry.payload.end());
    return image;
}

void WriteFile(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    REQUIRE(stream.is_open());
    stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    REQUIRE(stream.good());
}

struct ArchiveCallbackContext {
    const char* path = nullptr;
    SceFiosSize size = 0;
};

int APS5_VABI NestedArchiveSizeCallback(void* ctx, SceFiosOp, SceFiosOpEvent event, int error) {
    if (event == SCE_FIOS_OPEVENT_COMPLETE && error == SCE_FIOS_OK) {
        auto* state = static_cast<ArchiveCallbackContext*>(ctx);
        SceFiosSize nested = 0;
        const SceFiosSize res = sceFiosArchiveGetMountBufferSizeSync(nullptr, state->path, &nested);
        if (res == nested) state->size = nested;
    }
    return 0;
}

} // namespace

int main() {
    const std::filesystem::path tempRoot = "anyps5_fios2_archive_test";
    std::filesystem::remove_all(tempRoot);
    std::filesystem::create_directories(tempRoot);

    const std::string textPayload = "hello from psarc archive!";
    std::vector<std::uint8_t> bigPayload(10000);
    for (std::size_t i = 0; i < bigPayload.size(); ++i) bigPayload[i] = static_cast<std::uint8_t>((i * 13u + (i / 64u)) & 0xffu);

    const auto psarc1Path = tempRoot / "base.psarc";
    WriteFile(psarc1Path, BuildPsarc({
        {"hello.txt", std::vector<std::uint8_t>(textPayload.begin(), textPayload.end()), false},
        {"assets/mesh.bin", bigPayload, true},
    }, 4096u, 1u));

    const std::string overrideText = "override from higher priority archive";
    const auto psarc2Path = tempRoot / "patch.psarc";
    WriteFile(psarc2Path, BuildPsarc({
        {"hello.txt", std::vector<std::uint8_t>(overrideText.begin(), overrideText.end()), true},
    }, 4096u, 1u));

    const auto psarcAbsPath = tempRoot / "abs.psarc";
    WriteFile(psarcAbsPath, BuildPsarc({
        {"/CaseFile.txt", std::vector<std::uint8_t>(textPayload.begin(), textPayload.end()), false},
    }, 4096u, 2u));

    const auto corruptPath = tempRoot / "corrupt.psarc";
    auto corruptBytes = BuildPsarc({
        {"hello.txt", std::vector<std::uint8_t>(textPayload.begin(), textPayload.end()), false},
    }, 4096u, 0u);
    corruptBytes[32 + 20] = 0x10u;
    WriteFile(corruptPath, corruptBytes);

    const std::string psarc1 = psarc1Path.generic_string();
    const std::string psarc2 = psarc2Path.generic_string();

    SceFiosSize mountSize = 0;
    const SceFiosSize returnedSize = sceFiosArchiveGetMountBufferSizeSync(nullptr, psarc1.c_str(), &mountSize);
    REQUIRE(returnedSize > 32 && returnedSize == mountSize);

    std::vector<std::uint8_t> mountBuf1(static_cast<std::size_t>(mountSize));
    SceFiosFH archive1 = 0;
    REQUIRE(sceFiosArchiveMountWithOrderSync(nullptr, &archive1, psarc1.c_str(), "/pak", mountBuf1.data(), mountBuf1.size() - 1, nullptr, 5) == SCE_FIOS_ERROR_BAD_SIZE);
    REQUIRE(sceFiosArchiveMountWithOrderSync(nullptr, &archive1, psarc1.c_str(), "/pak", mountBuf1.data(), mountBuf1.size(), nullptr, 0x80) == SCE_FIOS_ERROR_BAD_ORDER);
    REQUIRE(sceFiosArchiveMountWithOrderSync(nullptr, &archive1, psarc1.c_str(), "/pak", mountBuf1.data(), mountBuf1.size(), nullptr, 5) == SCE_FIOS_OK);
    REQUIRE(archive1 > 0);

    REQUIRE(sceFiosExistsSync(nullptr, "/pak/hello.txt"));
    REQUIRE(sceFiosFileExistsSync(nullptr, "/pak/HELLO.TXT"));
    REQUIRE(sceFiosDirectoryExistsSync(nullptr, "/pak"));
    REQUIRE(sceFiosDirectoryExistsSync(nullptr, "/pak/assets"));
    REQUIRE(sceFiosFileGetSizeSync(nullptr, "/pak/assets/mesh.bin") == static_cast<SceFiosSize>(bigPayload.size()));

    SceFiosStat stat{};
    REQUIRE(sceFiosStatSync(nullptr, "/pak/assets/mesh.bin", &stat) == SCE_FIOS_OK);
    REQUIRE(stat.fileSize == static_cast<SceFiosOffset>(bigPayload.size()) && (stat.statFlags & SCE_FIOS_STAT_DIRECTORY) == 0);

    std::vector<std::uint8_t> readBack(bigPayload.size());
    REQUIRE(sceFiosFileReadSync(nullptr, "/pak/assets/mesh.bin", readBack.data(), static_cast<SceFiosSize>(readBack.size()), 0) == static_cast<SceFiosSize>(bigPayload.size()));
    REQUIRE(readBack == bigPayload);

    SceFiosFH fh = 0;
    SceFiosOpenParams writeParams{};
    writeParams.openFlags = SCE_FIOS_O_WRITE;
    REQUIRE(sceFiosFHOpenSync(nullptr, &fh, "/pak/hello.txt", &writeParams) == SCE_FIOS_ERROR_READ_ONLY);

    REQUIRE(sceFiosFHOpenSync(nullptr, &fh, "/pak/assets/mesh.bin", nullptr) == SCE_FIOS_OK);
    REQUIRE(sceFiosFHGetSize(fh) == static_cast<SceFiosSize>(bigPayload.size()));
    REQUIRE(sceFiosFHSeek(fh, 5000, SCE_FIOS_SEEK_SET) == 5000);
    REQUIRE(sceFiosFHSeek(fh, std::numeric_limits<SceFiosOffset>::max(), SCE_FIOS_SEEK_CUR) == SCE_FIOS_ERROR_BAD_OFFSET);
    REQUIRE(sceFiosFHTell(fh) == 5000);
    std::array<std::uint8_t, 512> slice{};
    REQUIRE(sceFiosFHReadSync(nullptr, fh, slice.data(), static_cast<SceFiosSize>(slice.size())) == static_cast<SceFiosSize>(slice.size()));
    REQUIRE(std::memcmp(slice.data(), bigPayload.data() + 5000, slice.size()) == 0);
    REQUIRE(sceFiosFHTell(fh) == 5512);
    REQUIRE(sceFiosFHPreadSync(nullptr, fh, slice.data(), static_cast<SceFiosSize>(slice.size()), 123) == static_cast<SceFiosSize>(slice.size()));
    REQUIRE(std::memcmp(slice.data(), bigPayload.data() + 123, slice.size()) == 0);
    const auto archivedEnd = static_cast<SceFiosOffset>(bigPayload.size());
    REQUIRE(sceFiosFHPreadSync(nullptr, fh, slice.data(), 1, archivedEnd) == 0);
    REQUIRE(sceFiosOpSyncWait(sceFiosFHPread(nullptr, fh, slice.data(), 1, archivedEnd)) == SCE_FIOS_ERROR_EOF);
    REQUIRE(sceFiosOpSyncWait(sceFiosFileRead(nullptr, "/pak/assets/mesh.bin", slice.data(), 1, archivedEnd)) == SCE_FIOS_ERROR_EOF);
    REQUIRE(sceFiosFHCloseSync(nullptr, fh) == SCE_FIOS_OK);

    SceFiosDH dh = 0;
    std::array<std::uint8_t, 4096> dirBuf{};
    SceFiosBuffer fiosBuf{dirBuf.data(), dirBuf.size()};
    REQUIRE(sceFiosDHOpenSync(nullptr, &dh, "/pak", fiosBuf) == SCE_FIOS_OK);
    std::vector<std::string> listed;
    for (;;) {
        SceFiosDirEntry entry{};
        const int r = sceFiosDHReadSync(nullptr, dh, &entry);
        if (r == SCE_FIOS_ERROR_EOF) break;
        REQUIRE(r == SCE_FIOS_OK);
        listed.emplace_back(entry.fullPath + entry.offsetToName, entry.nameLength);
    }
    REQUIRE(sceFiosDHCloseSync(nullptr, dh) == SCE_FIOS_OK);
    REQUIRE(std::find(listed.begin(), listed.end(), "hello.txt") != listed.end());
    REQUIRE(std::find(listed.begin(), listed.end(), "assets") != listed.end());

    const SceFiosSize size2 = sceFiosArchiveGetMountBufferSizeSync(nullptr, psarc2.c_str(), nullptr);
    REQUIRE(size2 > 32);
    std::vector<std::uint8_t> mountBuf2(static_cast<std::size_t>(size2));
    SceFiosFH archive2 = 0;
    REQUIRE(sceFiosArchiveMountWithOrderSync(nullptr, &archive2, psarc2.c_str(), "/pak", mountBuf2.data(), mountBuf2.size(), nullptr, 1) == SCE_FIOS_OK);
    std::string textOut(overrideText.size(), '\0');
    REQUIRE(sceFiosFileReadSync(nullptr, "/pak/hello.txt", textOut.data(), static_cast<SceFiosSize>(textOut.size()), 0) == static_cast<SceFiosSize>(overrideText.size()));
    REQUIRE(textOut == overrideText);

    REQUIRE(sceFiosArchiveUnmountSync(nullptr, archive2) == SCE_FIOS_OK);
    REQUIRE(sceFiosArchiveUnmountSync(nullptr, archive2) == SCE_FIOS_ERROR_BAD_FH);
    std::string baseOut(textPayload.size(), '\0');
    REQUIRE(sceFiosFileReadSync(nullptr, "/pak/hello.txt", baseOut.data(), static_cast<SceFiosSize>(baseOut.size()), 0) == static_cast<SceFiosSize>(textPayload.size()));
    REQUIRE(baseOut == textPayload);

    REQUIRE(sceFiosArchiveUnmountSync(nullptr, archive1) == SCE_FIOS_OK);
    REQUIRE(!sceFiosExistsSync(nullptr, "/pak/hello.txt"));

    const auto blocksPath = tempRoot / "blocks.psarc";
    auto blocksBytes = BuildPsarc({{"mesh.bin", bigPayload, true}}, 4096u, 1u);
    WriteFile(blocksPath, blocksBytes);
    const std::string blocks = blocksPath.generic_string();
    std::vector<std::uint8_t> blocksBuffer(static_cast<std::size_t>(sceFiosArchiveGetMountBufferSizeSync(nullptr, blocks.c_str(), nullptr)));
    SceFiosFH blocksArchive = 0;
    REQUIRE(sceFiosArchiveMountSync(nullptr, &blocksArchive, blocks.c_str(), "/blocks", blocksBuffer.data(), blocksBuffer.size(), nullptr) == SCE_FIOS_OK);
    REQUIRE(sceFiosFHOpenSync(nullptr, &fh, "/blocks/mesh.bin", nullptr) == SCE_FIOS_OK);
    std::vector<std::uint8_t> pieces(bigPayload.size());
    std::vector<SceFiosBuffer> vectors;
    for (std::size_t offset = 0; offset < pieces.size(); offset += 300) vectors.push_back({pieces.data() + offset, std::min<std::size_t>(300, pieces.size() - offset)});
    REQUIRE(sceFiosFHPreadvSync(nullptr, fh, vectors.data(), static_cast<int>(vectors.size()), 0) == static_cast<SceFiosSize>(pieces.size()));
    REQUIRE(pieces == bigPayload);
    REQUIRE(sceFiosFHPreadSync(nullptr, fh, slice.data(), static_cast<SceFiosSize>(slice.size()), 123) == static_cast<SceFiosSize>(slice.size()));
    const std::size_t tableBytes = static_cast<std::size_t>(blocksBytes[12]) << 24 | static_cast<std::size_t>(blocksBytes[13]) << 16 | static_cast<std::size_t>(blocksBytes[14]) << 8 | blocksBytes[15];
    const auto storedSize = [&](std::size_t blocksFromEnd) {
        const std::size_t at = tableBytes - 2 * blocksFromEnd;
        return static_cast<std::size_t>(blocksBytes[at]) << 8 | blocksBytes[at + 1];
    };
    const std::size_t secondBlock = tableBytes + storedSize(4) + storedSize(3);
    const std::array<std::uint8_t, 2> zlibHeader{blocksBytes[secondBlock], blocksBytes[secondBlock + 1]};
    std::fill(blocksBytes.begin() + static_cast<std::ptrdiff_t>(tableBytes), blocksBytes.end(), std::uint8_t{0});
    std::copy(zlibHeader.begin(), zlibHeader.end(), blocksBytes.begin() + static_cast<std::ptrdiff_t>(secondBlock));
    {
        std::fstream stream(blocksPath, std::ios::binary | std::ios::in | std::ios::out);
        REQUIRE(stream.is_open());
        stream.write(reinterpret_cast<const char*>(blocksBytes.data()), static_cast<std::streamsize>(blocksBytes.size()));
        REQUIRE(stream.good());
    }
    REQUIRE(sceFiosFHPreadSync(nullptr, fh, slice.data(), static_cast<SceFiosSize>(slice.size()), 2048) == static_cast<SceFiosSize>(slice.size()));
    REQUIRE(std::memcmp(slice.data(), bigPayload.data() + 2048, slice.size()) == 0);
    REQUIRE(sceFiosFHPreadSync(nullptr, fh, readBack.data(), 4096, 0) == 4096);
    REQUIRE(std::memcmp(readBack.data(), bigPayload.data(), 4096) == 0);
    REQUIRE(sceFiosFHPreadSync(nullptr, fh, slice.data(), static_cast<SceFiosSize>(slice.size()), 4096) == SCE_FIOS_ERROR_DECOMPRESSION);
    REQUIRE(sceFiosFHPreadSync(nullptr, fh, slice.data(), static_cast<SceFiosSize>(slice.size()), 4096) == SCE_FIOS_ERROR_DECOMPRESSION);
    REQUIRE(sceFiosFHCloseSync(nullptr, fh) == SCE_FIOS_OK);
    REQUIRE(sceFiosArchiveUnmountSync(nullptr, blocksArchive) == SCE_FIOS_OK);

    const std::string psarcAbs = psarcAbsPath.generic_string();
    const SceFiosSize absSize = sceFiosArchiveGetMountBufferSizeSync(nullptr, psarcAbs.c_str(), nullptr);
    REQUIRE(absSize > 32);
    std::vector<std::uint8_t> absBuf(static_cast<std::size_t>(absSize));
    SceFiosFH absArchive = 0;
    REQUIRE(sceFiosArchiveMountWithOrderSync(nullptr, &absArchive, psarcAbs.c_str(), "/abs", absBuf.data(), absBuf.size(), nullptr, 0) == SCE_FIOS_OK);
    REQUIRE(sceFiosFileExistsSync(nullptr, "/abs/CaseFile.txt"));
    REQUIRE(!sceFiosFileExistsSync(nullptr, "/abs/casefile.txt"));
    REQUIRE(sceFiosArchiveUnmountSync(nullptr, absArchive) == SCE_FIOS_OK);

    REQUIRE(sceFiosArchiveMountWithOrderSync(nullptr, &archive1, psarc1.c_str(), "/", mountBuf1.data(), mountBuf1.size(), nullptr, 5) == SCE_FIOS_OK);
    REQUIRE(sceFiosArchiveMountWithOrderSync(nullptr, &archive2, psarc2.c_str(), ".", mountBuf2.data(), mountBuf2.size(), nullptr, 1) == SCE_FIOS_OK);
    REQUIRE(sceFiosFileReadSync(nullptr, "/hello.txt", slice.data(), slice.size(), 0) == static_cast<SceFiosSize>(textPayload.size()));
    REQUIRE(std::memcmp(slice.data(), textPayload.data(), textPayload.size()) == 0);
    REQUIRE(sceFiosFileGetSizeSync(nullptr, "hello.txt") == static_cast<SceFiosSize>(overrideText.size()));
    REQUIRE(sceFiosFHOpenSync(nullptr, &fh, "./hello.txt", nullptr) == SCE_FIOS_OK);
    REQUIRE(sceFiosFHReadSync(nullptr, fh, slice.data(), slice.size()) == static_cast<SceFiosSize>(overrideText.size()));
    REQUIRE(std::memcmp(slice.data(), overrideText.data(), overrideText.size()) == 0);
    REQUIRE(sceFiosFHCloseSync(nullptr, fh) == SCE_FIOS_OK);
    REQUIRE(sceFiosArchiveUnmountSync(nullptr, archive2) == SCE_FIOS_OK);
    REQUIRE(sceFiosArchiveUnmountSync(nullptr, archive1) == SCE_FIOS_OK);

    const auto shadowLowPath = tempRoot / "shadow_low.psarc";
    WriteFile(shadowLowPath, BuildPsarc({
        {"item", std::vector<std::uint8_t>(textPayload.begin(), textPayload.end()), false},
    }, 4096u, 1u));
    const auto shadowHighPath = tempRoot / "shadow_high.psarc";
    WriteFile(shadowHighPath, BuildPsarc({
        {"item/child.txt", std::vector<std::uint8_t>(overrideText.begin(), overrideText.end()), false},
    }, 4096u, 1u));
    const std::string shadowLow = shadowLowPath.generic_string();
    const std::string shadowHigh = shadowHighPath.generic_string();
    const SceFiosSize shadowLowSize = sceFiosArchiveGetMountBufferSizeSync(nullptr, shadowLow.c_str(), nullptr);
    const SceFiosSize shadowHighSize = sceFiosArchiveGetMountBufferSizeSync(nullptr, shadowHigh.c_str(), nullptr);
    REQUIRE(shadowLowSize > 32 && shadowHighSize > 32);
    std::vector<std::uint8_t> shadowLowBuf(static_cast<std::size_t>(shadowLowSize));
    std::vector<std::uint8_t> shadowHighBuf(static_cast<std::size_t>(shadowHighSize));
    SceFiosFH shadowLowFh = 0;
    SceFiosFH shadowHighFh = 0;
    REQUIRE(sceFiosArchiveMountWithOrderSync(nullptr, &shadowLowFh, shadowLow.c_str(), "/shadow", shadowLowBuf.data(), shadowLowBuf.size(), nullptr, 5) == SCE_FIOS_OK);
    REQUIRE(sceFiosArchiveMountWithOrderSync(nullptr, &shadowHighFh, shadowHigh.c_str(), "/shadow", shadowHighBuf.data(), shadowHighBuf.size(), nullptr, 1) == SCE_FIOS_OK);
    REQUIRE(sceFiosDirectoryExistsSync(nullptr, "/shadow/item"));
    REQUIRE(!sceFiosFileExistsSync(nullptr, "/shadow/item"));
    SceFiosFH shadowedFile = 0;
    REQUIRE(sceFiosFHOpenSync(nullptr, &shadowedFile, "/shadow/item", nullptr) == SCE_FIOS_ERROR_NOT_A_FILE);
    REQUIRE(sceFiosArchiveUnmountSync(nullptr, shadowHighFh) == SCE_FIOS_OK);
    REQUIRE(sceFiosArchiveUnmountSync(nullptr, shadowLowFh) == SCE_FIOS_OK);

    const auto hostMixDir = tempRoot / "hostmix";
    std::filesystem::create_directories(hostMixDir);
    WriteFile(hostMixDir / "hello.txt", {'h', 'o', 's', 't'});
    WriteFile(hostMixDir / "onlyhost.txt", {'o', 'n', 'l', 'y'});
    const auto hostMixPsarcPath = tempRoot / "hostmix.psarc";
    WriteFile(hostMixPsarcPath, BuildPsarc({
        {"Hello.txt", {'p', 'a', 'k'}, false},
    }, 4096u, 1u));
    const std::string hostMixPsarc = hostMixPsarcPath.generic_string();
    const std::string hostMixMount = hostMixDir.generic_string();
    const SceFiosSize hostMixSize = sceFiosArchiveGetMountBufferSizeSync(nullptr, hostMixPsarc.c_str(), nullptr);
    REQUIRE(hostMixSize > 32);
    std::vector<std::uint8_t> hostMixBuf(static_cast<std::size_t>(hostMixSize));
    SceFiosFH hostMixArchive = 0;
    REQUIRE(sceFiosArchiveMountWithOrderSync(nullptr, &hostMixArchive, hostMixPsarc.c_str(), hostMixMount.c_str(), hostMixBuf.data(), hostMixBuf.size(), nullptr, 0) == SCE_FIOS_OK);
    const std::string archivedName = hostMixMount + "/hello.txt";
    const std::string hostOnlyName = hostMixMount + "/onlyhost.txt";
    const std::string movedName = hostMixMount + "/moved.txt";
    const std::array<char, 3> replacement{'n', 'e', 'w'};
    REQUIRE(sceFiosFileWriteSync(nullptr, archivedName.c_str(), replacement.data(), replacement.size(), 0) == SCE_FIOS_ERROR_READ_ONLY);
    REQUIRE(sceFiosFileTruncateSync(nullptr, archivedName.c_str(), 0) == SCE_FIOS_ERROR_READ_ONLY);
    REQUIRE(sceFiosFileDeleteSync(nullptr, archivedName.c_str()) == SCE_FIOS_ERROR_READ_ONLY);
    REQUIRE(sceFiosDeleteSync(nullptr, archivedName.c_str()) == SCE_FIOS_ERROR_READ_ONLY);
    REQUIRE(sceFiosRenameSync(nullptr, archivedName.c_str(), movedName.c_str()) == SCE_FIOS_ERROR_READ_ONLY);
    REQUIRE(sceFiosRenameSync(nullptr, hostOnlyName.c_str(), archivedName.c_str()) == SCE_FIOS_ERROR_READ_ONLY);
    REQUIRE(sceFiosFileWriteSync(nullptr, archivedName.c_str(), nullptr, 4, 0) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosFileTruncateSync(nullptr, archivedName.c_str(), -1) == SCE_FIOS_ERROR_BAD_SIZE);
    REQUIRE(sceFiosDirectoryDeleteSync(nullptr, archivedName.c_str()) == SCE_FIOS_ERROR_NOT_A_DIRECTORY);
    REQUIRE(std::filesystem::file_size(hostMixDir / "hello.txt") == 4);
    REQUIRE(std::filesystem::exists(hostMixDir / "onlyhost.txt") && !std::filesystem::exists(hostMixDir / "moved.txt"));
    REQUIRE(sceFiosFileWriteSync(nullptr, movedName.c_str(), replacement.data(), replacement.size(), 0) == static_cast<SceFiosSize>(replacement.size()));
    REQUIRE(sceFiosFileDeleteSync(nullptr, movedName.c_str()) == SCE_FIOS_OK);
    const std::string nestedMount = hostMixMount + "/packs";
    REQUIRE(std::filesystem::create_directory(nestedMount));
    REQUIRE(sceFiosArchiveMountSync(nullptr, &archive1, psarc1.c_str(), nestedMount.c_str(), mountBuf1.data(), mountBuf1.size(), nullptr) == SCE_FIOS_OK);
    REQUIRE(sceFiosDirectoryExistsSync(nullptr, nestedMount.c_str()));
    REQUIRE(sceFiosFileGetSizeSync(nullptr, (nestedMount + "/hello.txt").c_str()) == static_cast<SceFiosSize>(textPayload.size()));
    const auto checkListing = [&](const char* visibleFile) {
        SceFiosDH mixDh = 0;
        REQUIRE(sceFiosDHOpenSync(nullptr, &mixDh, hostMixMount.c_str(), fiosBuf) == SCE_FIOS_OK);
        std::vector<std::string> names;
        for (;;) {
            SceFiosDirEntry entry{};
            const int r = sceFiosDHReadSync(nullptr, mixDh, &entry);
            if (r == SCE_FIOS_ERROR_EOF) break;
            REQUIRE(r == SCE_FIOS_OK);
            names.emplace_back(entry.fullPath + entry.offsetToName, entry.nameLength);
            if (names.back() == "packs") REQUIRE((entry.statFlags & SCE_FIOS_STAT_DIRECTORY) != 0);
        }
        REQUIRE(sceFiosDHCloseSync(nullptr, mixDh) == SCE_FIOS_OK);
        std::sort(names.begin(), names.end());
        REQUIRE((names == std::vector<std::string>{visibleFile, "onlyhost.txt", "packs"}));
    };
    checkListing("Hello.txt");
    REQUIRE(sceFiosArchiveUnmountSync(nullptr, hostMixArchive) == SCE_FIOS_OK);
    checkListing("hello.txt");
    REQUIRE(std::filesystem::remove(nestedMount));
    checkListing("hello.txt");
    REQUIRE(sceFiosArchiveUnmountSync(nullptr, archive1) == SCE_FIOS_OK);

    ArchiveCallbackContext callbackContext{psarc1.c_str(), 0};
    SceFiosOpAttr callbackAttr{};
    callbackAttr.pCallback = NestedArchiveSizeCallback;
    callbackAttr.pCallbackContext = &callbackContext;
    SceFiosSize outerSize = 0;
    const SceFiosOp callbackOp = sceFiosArchiveGetMountBufferSize(&callbackAttr, psarc1.c_str(), &outerSize);
    REQUIRE(callbackOp > 0 && sceFiosOpSyncWaitForIO(callbackOp) == mountSize);
    REQUIRE(outerSize == mountSize && callbackContext.size == mountSize);

    const std::string corrupt = corruptPath.generic_string();
    const SceFiosSize corruptSize = sceFiosArchiveGetMountBufferSizeSync(nullptr, corrupt.c_str(), nullptr);
    REQUIRE(corruptSize > 32);
    std::vector<std::uint8_t> corruptBuf(static_cast<std::size_t>(corruptSize));
    SceFiosFH corruptArchive = 0;
    REQUIRE(sceFiosArchiveMountWithOrderSync(nullptr, &corruptArchive, corrupt.c_str(), "/bad", corruptBuf.data(), corruptBuf.size(), nullptr, 0) == SCE_FIOS_ERROR_BAD_ARCHIVE);

    std::vector<std::uint8_t> lzmaBytes = BuildPsarc({{"alpha.txt", {'o', 'k'}, false}}, 65536, 0);
    lzmaBytes[8] = 'l';
    lzmaBytes[9] = 'z';
    lzmaBytes[10] = 'm';
    lzmaBytes[11] = 'a';
    const std::filesystem::path lzmaPath = tempRoot / "lzma.psarc";
    WriteFile(lzmaPath, lzmaBytes);
    const std::string lzma = lzmaPath.generic_string();
    std::string lzmaFailure;
    try {
        (void)sceFiosArchiveGetMountBufferSizeSync(nullptr, lzma.c_str(), nullptr);
    } catch (const std::exception& error) {
        lzmaFailure = error.what();
    }
    REQUIRE(!lzmaFailure.empty());
    bool lzmaMountThrew = false;
    SceFiosFH lzmaArchive = 0;
    std::vector<std::uint8_t> lzmaBuf(256);
    try {
        (void)sceFiosArchiveMountWithOrderSync(nullptr, &lzmaArchive, lzma.c_str(), "/lzma", lzmaBuf.data(), lzmaBuf.size(), nullptr, 0);
    } catch (const std::exception&) {
        lzmaMountThrew = true;
    }
    REQUIRE(lzmaMountThrew);

    std::vector<std::uint8_t> unknownBytes = lzmaBytes;
    unknownBytes[8] = 'b';
    unknownBytes[9] = 'o';
    unknownBytes[10] = 'g';
    unknownBytes[11] = 'u';
    const std::filesystem::path unknownPath = tempRoot / "unknown.psarc";
    WriteFile(unknownPath, unknownBytes);
    const std::string unknown = unknownPath.generic_string();
    REQUIRE(sceFiosArchiveGetMountBufferSizeSync(nullptr, unknown.c_str(), nullptr) == SCE_FIOS_ERROR_BAD_ARCHIVE);
    REQUIRE(sceFiosArchiveMountWithOrderSync(nullptr, &lzmaArchive, unknown.c_str(), "/unknown", lzmaBuf.data(), lzmaBuf.size(), nullptr, 0) == SCE_FIOS_ERROR_BAD_ARCHIVE);

    bool retainedFailure = false;
    try {
        sceFiosTerminate();
    } catch (const std::exception& error) {
        retainedFailure = lzmaFailure == error.what();
    }
    REQUIRE(retainedFailure);
    std::filesystem::remove_all(tempRoot);
    return 0;
}
