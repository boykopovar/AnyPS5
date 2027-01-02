#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/Apr/include/AprCommandBuffer.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <thread>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
#else
#include <sys/mman.h>
#endif

namespace {

constexpr std::size_t FileBytes = (16u << 20u) + 257u;
constexpr std::size_t MappingBytes = 17u << 20u;
constexpr const char* FilePath = "apr_read_generated.bin";

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

std::uint8_t FileByte(std::uint64_t offset) {
    return static_cast<std::uint8_t>((offset * 37u) ^ (offset >> 8u) ^ (offset >> 16u));
}

class Fixture {
public:
    Fixture() {
        std::ofstream stream(FilePath, std::ios::binary | std::ios::trunc);
        std::array<char, 65536> chunk;
        for (std::size_t offset = 0; offset < FileBytes; offset += chunk.size()) {
            const auto bytes = std::min(chunk.size(), FileBytes - offset);
            for (std::size_t index = 0; index < bytes; ++index) chunk[index] = static_cast<char>(FileByte(offset + index));
            stream.write(chunk.data(), static_cast<std::streamsize>(bytes));
        }
        stream.close();
        Require(!stream.fail(), "cannot create the synthetic APR file");
        const char* path = FilePath;
        std::uint32_t failed = 0;
        Require(sceKernelAprResolveFilepathsToIds(&path, 1, &id, &failed) == 0 && failed == 0, "cannot resolve the synthetic APR file");
    }

    ~Fixture() {
        std::error_code ignored;
        std::filesystem::remove(FilePath, ignored);
    }

    void Read(void* destination, std::uint64_t bytes, std::uint64_t offset) const { ReadFile(id, destination, bytes, offset); }

    int ReadStatus(void* destination, std::uint64_t bytes, std::uint64_t offset) const { return ReadStatus(id, destination, bytes, offset); }

    std::uint32_t Id() const { return id; }

    static void ReadFile(std::uint32_t fileId, void* destination, std::uint64_t bytes, std::uint64_t offset) {
        const int status = ReadStatus(fileId, destination, bytes, offset);
        if (status != 0) throw std::runtime_error("APR read failed with " + std::to_string(static_cast<unsigned>(status)));
    }

    static int ReadStatus(std::uint32_t fileId, void* destination, std::uint64_t bytes, std::uint64_t offset) {
        const Apr::ReadFileCommand command{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)}, fileId, 0,
            reinterpret_cast<std::uint64_t>(destination), bytes, offset};
        alignas(8) std::array<std::uint8_t, sizeof(command)> memory{};
        std::memcpy(memory.data(), &command, sizeof(command));
        Apr::CommandBufferObject buffer{Apr::BufferType::Generic, 0, sizeof(memory), 1, sizeof(memory), memory.data()};
        std::uint32_t result = 0xFFFFFFFFu;
        std::uint32_t id = 0;
        Require(sceKernelAprSubmitCommandBufferAndGetResult(&buffer, 0, &result, &id) == 0 && id != 0, "APR read submission failed");
        const int waited = sceKernelAprWaitCommandBuffer(id);
        Require(result == 0 && sceKernelAprWaitCommandBuffer(id) == waited, "APR reported different results for one read");
        return waited;
    }

private:
    std::uint32_t id = 0;
};

class DirectBuffer {
public:
    DirectBuffer() {
        Require(sceKernelAllocateDirectMemory(0, 13824ll << 20, MappingBytes, 0x4000, 0, &physical) == 0, "cannot allocate direct memory");
        if (sceKernelMapDirectMemory(&pointer, MappingBytes, 0x33, 0, physical, 0x4000) != 0) {
            sceKernelReleaseDirectMemory(physical, MappingBytes);

            throw std::runtime_error("cannot map direct memory");
        }
    }

    ~DirectBuffer() {
        sceKernelMunmap(reinterpret_cast<std::uint64_t>(pointer), MappingBytes);
        sceKernelReleaseDirectMemory(physical, MappingBytes);

    }

    std::uint8_t* Data() const { return static_cast<std::uint8_t*>(pointer); }

private:
    void* pointer = nullptr;
    std::int64_t physical = 0;
};

class AllocatedDirectBuffer {
public:
    explicit AllocatedDirectBuffer(std::size_t bytes) : mappingBytes(bytes) {
        Require(sceKernelAllocateDirectMemory(0, 13824ll << 20, mappingBytes, 0x4000, 0, &physical) == 0, "cannot allocate direct memory");
        if (sceKernelMapDirectMemory(&pointer, mappingBytes, 0x33, 0, physical, 0x4000) != 0) {
            sceKernelReleaseDirectMemory(physical, mappingBytes);
            throw std::runtime_error("cannot map direct memory");
        }
    }

    ~AllocatedDirectBuffer() {
        sceKernelMunmap(reinterpret_cast<std::uint64_t>(pointer), mappingBytes);
        sceKernelReleaseDirectMemory(physical, mappingBytes);
    }

    std::uint8_t* Data() const { return static_cast<std::uint8_t*>(pointer); }

private:
    std::size_t mappingBytes = 0;
    void* pointer = nullptr;
    std::int64_t physical = 0;
};

void CheckRead(const Fixture& fixture, std::uint8_t* data, std::size_t bytes, std::uint64_t offset) {
    data[-1] = 0xA5;
    data[bytes] = 0x5A;
    fixture.Read(data, bytes, offset);
    Require(data[-1] == 0xA5 && data[bytes] == 0x5A, "APR wrote outside the requested range");
    for (std::size_t index = 0; index < bytes; ++index) {
        const auto expected = offset + index < FileBytes ? FileByte(offset + index) : std::uint8_t{0};
        Require(data[index] == expected, "APR returned incorrect bytes or did not zero-fill EOF");
    }
}

void WriteBytes(const std::filesystem::path& path, std::size_t bytes) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream << std::string(bytes, 'x');
    stream.close();
    Require(!stream.fail(), "cannot create an APR resolve file");
}

void CheckResolved(std::uint32_t id, std::uint64_t bytes) {
    FileStat stat{};
    Require(sceKernelAprGetFileStat(id, &stat) == 0 && stat.st_size == static_cast<std::int64_t>(bytes), "APR could not stat a resolved file");
    std::vector<char> data(bytes + 1, 0);
    const Apr::ReadFileCommand command{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)}, id, 0, reinterpret_cast<std::uint64_t>(data.data()), bytes, 0};
    alignas(8) std::array<std::uint8_t, sizeof(command)> memory{};
    std::memcpy(memory.data(), &command, sizeof(command));
    Apr::CommandBufferObject buffer{Apr::BufferType::Generic, 0, sizeof(memory), 1, sizeof(memory), memory.data()};
    Require(sceKernelAprSubmitCommandBuffer(&buffer, 0) == 0, "APR could not read a resolved file");
    Require(std::string(data.data(), bytes) == std::string(bytes, 'x'), "APR read wrong bytes from a resolved file");
}

void TestResolve(const std::string& root) {
    const std::filesystem::path directory = "apr_resolve";
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    std::filesystem::create_directories(directory / "sub");
    WriteBytes(directory / "a.bin", 3);
    WriteBytes(directory / "B.bin", 5);
    WriteBytes(directory / "sub" / "c.bin", 7);
    const std::array<std::string, 3> names{root + "/apr_resolve/a.bin", root + "/apr_resolve/b.BIN", root + "/apr_resolve/sub/c.bin"};
    std::array<const char*, 3> paths{names[0].c_str(), names[1].c_str(), names[2].c_str()};
    std::array<std::uint32_t, 3> ids{};
    std::array<std::uint64_t, 3> sizes{};
    std::uint32_t failed = 0;
    std::uint32_t again = 0;
    std::uint64_t size = 0;
    Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(paths.data(), 3, ids.data(), sizes.data(), &failed) == 0, "APR did not resolve absolute paths");
    Require(sizes == std::array<std::uint64_t, 3>{3, 5, 7}, "APR resolved wrong file sizes");
    Require(ids[0] != ids[1] && ids[1] != ids[2] && ids[0] != ids[2], "APR gave two files the same id");
    for (std::size_t index = 0; index < ids.size(); ++index) CheckResolved(ids[index], sizes[index]);
    const std::string longName = root + "/apr_resolve/" + std::string(256, 'n');
    const char* tooLong = longName.c_str();
    failed = 7;
    Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(&tooLong, 1, &again, &size, &failed) == -1 && failed == 0 && size == 0, "APR resolved a name longer than the guest limit");
    Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(paths.data(), 1, &again, &size, &failed) == 0 && again == ids[0] && size == 3, "APR resolved a path again to another id");
    WriteBytes(directory / "d.bin", 11);
    const std::string createdName = root + "/apr_resolve/d.bin";
    const char* created = createdName.c_str();
    Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(&created, 1, &again, &size, &failed) == 0 && size == 11, "APR did not resolve a file created after its directory was listed");
    const std::string missingName = root + "/apr_resolve/none.bin";
    std::array<const char*, 2> missing{paths[0], missingName.c_str()};
    std::array<std::uint32_t, 2> missingIds{};
    std::array<std::uint64_t, 2> missingSizes{};
    failed = 0;
    Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(missing.data(), 2, missingIds.data(), missingSizes.data(), &failed) == -1 && failed == 1 && missingSizes[1] == 0, "APR resolved a missing file");
    std::filesystem::create_directories(directory / "case");
    WriteBytes(directory / "case" / "E.bin", 13);
    WriteBytes(directory / "case" / "e.bin", 17);
    if (std::distance(std::filesystem::directory_iterator(directory / "case"), std::filesystem::directory_iterator()) == 2) {
        const std::array<std::string, 2> casedNames{root + "/apr_resolve/case/E.bin", root + "/apr_resolve/case/e.bin"};
        std::array<const char*, 2> cased{casedNames[0].c_str(), casedNames[1].c_str()};
        std::array<std::uint32_t, 2> casedIds{};
        std::array<std::uint64_t, 2> casedSizes{};
        Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(cased.data(), 2, casedIds.data(), casedSizes.data(), &failed) == 0 && casedSizes == std::array<std::uint64_t, 2>{13, 17}, "APR mixed up two names that differ only in case");
        CheckResolved(casedIds[0], 13);
        CheckResolved(casedIds[1], 17);
    }
    const auto upperDirectory = directory / "Assets";
    const auto lowerDirectory = directory / "assets";
    std::filesystem::create_directories(upperDirectory);
    std::filesystem::create_directories(lowerDirectory);
    if (!std::filesystem::equivalent(upperDirectory, lowerDirectory)) {
        WriteBytes(upperDirectory / "data.bin", 19);
        WriteBytes(lowerDirectory / "data.bin", 23);
        const std::array<std::string, 2> casedNames{root + "/apr_resolve/Assets/data.bin", root + "/apr_resolve/assets/data.bin"};
        std::array<const char*, 2> cased{casedNames[0].c_str(), casedNames[1].c_str()};
        std::array<std::uint32_t, 2> casedIds{};
        std::array<std::uint64_t, 2> casedSizes{};
        Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(cased.data(), 2, casedIds.data(), casedSizes.data(), &failed) == 0,
            "APR did not resolve files in case-distinct directories");
        Require(casedIds[0] != casedIds[1] && casedSizes == std::array<std::uint64_t, 2>{19, 23},
            "APR mixed up file sizes from case-distinct directories");
        Require(sceKernelAprGetFileSize(casedIds[1], &size) == 0 && size == 23, "APR stored the other directory's file size");
        CheckResolved(casedIds[0], 19);
        CheckResolved(casedIds[1], 23);
    }
    std::filesystem::create_directories(directory / "first");
    std::filesystem::create_directories(directory / "second");
    WriteBytes(directory / "first" / "x.bin", 3);
    WriteBytes(directory / "second" / "x.bin", 9);
    const char* aliased = "/apr_alias/x.bin";
    AddPathAlias_nid_no_patch("/apr_alias", std::filesystem::absolute(directory / "first").string().c_str());
    std::uint32_t firstId = 0;
    Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(&aliased, 1, &firstId, &size, &failed) == 0 && size == 3, "APR did not resolve a file under an alias");
    RemovePathAlias_nid_no_patch("/apr_alias");
    AddPathAlias_nid_no_patch("/apr_alias", std::filesystem::absolute(directory / "second").string().c_str());
    std::uint32_t secondId = 0;
    Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(&aliased, 1, &secondId, &size, &failed) == 0 && size == 9 && secondId != firstId, "APR kept resolving an alias to its previous directory");
    RemovePathAlias_nid_no_patch("/apr_alias");
    std::filesystem::remove_all(directory, ignored);
}

void TestResolveChanged(const char* path) {
    const std::filesystem::path directory = "apr_changed";
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    std::filesystem::create_directories(directory);
    const auto resolves = [&](std::uint64_t bytes) {
        std::uint32_t id = 0;
        std::uint64_t size = 0;
        std::uint64_t stored = 0;
        std::uint32_t failed = 0;
        Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(&path, 1, &id, &size, &failed) == 0 && size == bytes, "APR resolved a changed file to its earlier size");
        Require(sceKernelAprGetFileSize(id, &stored) == 0 && stored == bytes, "APR stored the earlier size of a changed file");
        CheckResolved(id, bytes);
    };
    WriteBytes(directory / "save.bin", 100);
    resolves(100);
    WriteBytes(directory / "save.bin", 250);
    resolves(250);
    WriteBytes(directory / "save.tmp", 400);
    std::filesystem::rename(directory / "save.tmp", directory / "save.bin");
    resolves(400);
    WriteBytes(directory / "save.bin", 40);
    resolves(40);
    std::filesystem::remove(directory / "save.bin");
    std::uint32_t id = 0;
    std::uint64_t size = 1;
    std::uint32_t failed = 7;
    Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(&path, 1, &id, &size, &failed) == -1 && failed == 0 && size == 0, "APR resolved a deleted file");
    WriteBytes(directory / "save.bin", 60);
    resolves(60);
    std::filesystem::remove_all(directory, ignored);
}

void TestRead(const Fixture& fixture, std::uint8_t* data) {
    CheckRead(fixture, data + 17, (16u << 20u) + 13u, 7);
    for (const auto bytes : {std::size_t{0}, std::size_t{1}, std::size_t{65535}, std::size_t{65536}, std::size_t{65537}}) {
        CheckRead(fixture, data + 17, bytes, 31);
    }
}

void TestEof(const Fixture& fixture) {
    std::vector<std::uint8_t> storage(131200, 0xCC);
    auto* data = storage.data() + 17;
    CheckRead(fixture, data, 131073, FileBytes - 65537);
    CheckRead(fixture, data, 65537, FileBytes);
    CheckRead(fixture, data, 65537, FileBytes + 19);
}

#ifdef _WIN32
bool IsDotOrDotDot(const wchar_t* name) {
    return name[0] == L'.' && (name[1] == 0 || (name[1] == L'.' && name[2] == 0));
}

void RemoveExtendedTree(const std::filesystem::path& root) {
    const auto ext = L"\\\\?\\" + root.wstring();
    const DWORD attrs = GetFileAttributesW(ext.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) return;
    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        Require(DeleteFileW(ext.c_str()) != 0, "cannot delete leftover long path file");
        return;
    }
    if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        Require(RemoveDirectoryW(ext.c_str()) != 0, "cannot remove leftover directory link");
        return;
    }
    WIN32_FIND_DATAW findData{};
    const HANDLE find = FindFirstFileW((ext + L"\\*").c_str(), &findData);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (IsDotOrDotDot(findData.cFileName)) continue;
            RemoveExtendedTree(root / findData.cFileName);
        } while (FindNextFileW(find, &findData) != 0);
        FindClose(find);
    }
    Require(RemoveDirectoryW(ext.c_str()) != 0, "cannot remove leftover long directory");
}

void TestLongEof() {
    constexpr std::size_t payloadBytes = 100;
    std::vector<std::filesystem::path> directories{std::filesystem::current_path() / "apr_long"};
    while (directories.back().native().size() < MAX_PATH + 16) directories.push_back(directories.back() / std::wstring(40, L'a'));
    const auto extended = [](const std::filesystem::path& path) { return L"\\\\?\\" + path.wstring(); };
    RemoveExtendedTree(directories.front());
    for (const auto& directory : directories) Require(CreateDirectoryW(extended(directory).c_str(), nullptr) != 0, "cannot create the long directory");
    const auto file = directories.back() / L"payload.bin";
    const HANDLE handle = CreateFileW(extended(file).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    Require(handle != INVALID_HANDLE_VALUE, "cannot create the long path file");
    std::array<std::uint8_t, payloadBytes> payload{};
    for (std::size_t index = 0; index < payload.size(); ++index) payload[index] = FileByte(index);
    DWORD written = 0;
    const bool wrote = WriteFile(handle, payload.data(), static_cast<DWORD>(payload.size()), &written, nullptr) != 0 && written == payload.size();
    CloseHandle(handle);
    std::array<std::uint8_t, 2 * payloadBytes + 2> storage{};
    storage.fill(0xCC);
    const auto text = file.string();
    const char* path = text.c_str();
    std::uint32_t id = 0;
    std::uint32_t failed = 0;
    const bool resolved = sceKernelAprResolveFilepathsToIds(&path, 1, &id, &failed) == 0 && failed == 0;
    std::string error;
    try {
        if (resolved) Fixture::ReadFile(id, storage.data() + 1, 2 * payloadBytes, 0);
    } catch (const std::exception& caught) {
        error = caught.what();
    }
    const bool deletedFile = DeleteFileW(extended(file).c_str()) != 0;
    bool removedDirs = true;
    for (auto it = directories.rbegin(); it != directories.rend(); ++it) {
        if (RemoveDirectoryW(extended(*it).c_str()) == 0) removedDirs = false;
    }
    Require(wrote, "cannot write the long path file");
    Require(resolved, "cannot resolve the long path APR file");
    Require(error.empty(), "APR read of the long path file failed");
    Require(deletedFile && removedDirs, "cannot clean up the long path APR fixture");
    Require(storage.front() == 0xCC && storage.back() == 0xCC, "APR wrote outside the requested range");
    for (std::size_t index = 0; index < 2 * payloadBytes; ++index) {
        const auto expected = index < payloadBytes ? FileByte(index) : std::uint8_t{0};
        Require(storage[index + 1] == expected, "APR returned incorrect bytes or did not zero-fill the end of a long path file");
    }
}
#endif

void TestErrors(const Fixture& fixture) {
    constexpr int Enoent = static_cast<int>(0x80020002);
    constexpr int Eio = static_cast<int>(0x80020005);
    constexpr int Efault = static_cast<int>(0x8002000E);
    std::array<std::uint8_t, 8> data;
    data.fill(0xA5);
    Require(fixture.ReadStatus(data.data(), data.size(), std::uint64_t{1} << 63u) == Eio, "APR did not fail an unseekable offset with EIO");
    for (const auto byte : data) Require(byte == 0xA5, "failed APR read modified the destination");
    Require(Fixture::ReadStatus(0xFFFFFFFFu, data.data(), data.size(), 0) == Enoent, "APR did not fail an invalid file id with ENOENT");
    Require(fixture.ReadStatus(data.data(), data.size(), 0) == 0 && data[0] == FileByte(0), "a failed APR read broke the next one");
    {
        std::array<std::uint8_t, 8> second;
        second.fill(0xA5);
        const Apr::ReadFileCommand failing{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)}, 0xFFFFFFFFu, 0, reinterpret_cast<std::uint64_t>(data.data()), data.size(), 0};
        const Apr::ReadFileCommand working{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)}, fixture.Id(), 0, reinterpret_cast<std::uint64_t>(second.data()), second.size(), 0};
        alignas(8) std::array<std::uint8_t, sizeof(failing) + sizeof(working)> memory{};
        std::memcpy(memory.data(), &failing, sizeof(failing));
        std::memcpy(memory.data() + sizeof(failing), &working, sizeof(working));
        Apr::CommandBufferObject buffer{Apr::BufferType::Generic, 0, sizeof(memory), 1, sizeof(memory), memory.data()};
        std::uint32_t result = 0;
        std::uint32_t id = 0;
        Require(sceKernelAprSubmitCommandBufferAndGetResult(&buffer, 0, &result, &id) == 0, "APR rejected a buffer with a failing read");
        Require(result == 0 && sceKernelAprWaitCommandBuffer(id) == Enoent, "APR did not report the failing read of a buffer");
        for (std::size_t index = 0; index < second.size(); ++index) Require(second[index] == FileByte(index), "APR stopped a buffer at its failing read");
        Require(sceKernelAprWaitCommandBuffer(id + 1000) == 0, "APR reported a failure for a submission that never happened");
    }
#ifdef _WIN32
    {
        const DirectBuffer storage;
        storage.Data()[17] = 0xA5;
        Require(sceKernelMprotect(storage.Data(), MappingBytes, 0x11) == 0, "cannot protect the direct read buffer");
        Require(fixture.ReadStatus(storage.Data() + 17, 65537, 0) == Efault && storage.Data()[17] == 0xA5, "APR did not reject a read-only guest destination");
    }
#endif
    Require(std::filesystem::remove(FilePath), "cannot remove the synthetic APR file");
    data.fill(0xA5);
    Require(fixture.ReadStatus(data.data(), data.size(), 0) == Enoent, "APR did not fail a missing file with ENOENT");
    for (const auto byte : data) Require(byte == 0xA5, "missing-file APR read modified the destination");
}

void TestStreams(const Fixture& fixture) {
    constexpr int StreamCount = 600;
    std::vector<FileStream*> streams;
    for (int index = 0; index < StreamCount; ++index) {
        FileStream* stream = fopen_nid_postfix(("apr_stream_" + std::to_string(index) + ".tmp").c_str(), "w");
        if (stream == nullptr) break;
        streams.push_back(stream);
    }
    const bool held = streams.size() == StreamCount;
    std::vector<std::uint8_t> storage(131200, 0xCC);
    std::string error;
    try {
        CheckRead(fixture, storage.data() + 17, 65537, 0);
    } catch (const std::runtime_error& failure) {
        error = failure.what();
    }
    for (FileStream* stream : streams) fclose_nid_postfix(stream);
    for (int index = 0; index < StreamCount; ++index) std::filesystem::remove("apr_stream_" + std::to_string(index) + ".tmp");
    Require(error.empty(), ("APR read failed while " + std::to_string(streams.size()) + " guest streams were open: " + error).c_str());
    Require(held, "cannot hold 600 guest fopen streams");
}

void TestQueries() {
    constexpr int GuestEinval = 22;
    constexpr int GuestEnoent = 2;
    constexpr int GuestEfault = 14;
    constexpr int GuestEnotsup = 45;
    const char* names[] = {"generated.bin", "missing.bin"};
    std::array<std::uint32_t, 2> ids{0, 0};
    std::array<std::uint64_t, 2> sizes{1, 1};
    std::uint32_t failed = 7;
    Require(sceKernelAprResolveFilepathsWithPrefixToIdsAndFileSizes("apr_read_", names, 1, ids.data(), sizes.data(), &failed) == 0, "APR did not resolve a prefixed path");
    Require(failed == 7 && sizes[0] == FileBytes, "APR did not report the prefixed file's size");
    const auto id = ids[0];
    ids = {0, 0};
    sizes = {1, 1};
    Require(sceKernelAprResolveFilepathsWithPrefixToIdsAndFileSizes("apr_read_", names, 2, ids.data(), sizes.data(), &failed) == -1 && *__error_nid_postfix() == GuestEnoent, "APR resolved a missing prefixed path");
    Require(failed == 1 && ids[0] == id && sizes[0] == FileBytes && ids[1] == 0xFFFFFFFFu && sizes[1] == 0, "APR did not mark only the missing prefixed path");
    Require(sceKernelAprResolveFilepathsWithPrefixToIdsAndFileSizes("apr_read_", names, 1, reinterpret_cast<std::uint32_t*>(0x10), sizes.data(), &failed) == -1 && *__error_nid_postfix() == GuestEfault, "APR accepted an unwritable prefixed id array");
    Require(sceKernelAprResolveFilepathsWithPrefixToIdsAndFileSizes("apr_read_", names, 1, ids.data(), reinterpret_cast<std::uint64_t*>(0x10), &failed) == -1 && *__error_nid_postfix() == GuestEfault, "APR accepted an unwritable prefixed size array");
    Require(sceKernelAprResolveFilepathsWithPrefixToIdsAndFileSizes("apr_read_", names, 2, ids.data(), sizes.data(), reinterpret_cast<std::uint32_t*>(0x10)) == -1 && *__error_nid_postfix() == GuestEfault, "APR accepted an unwritable prefixed error index");
    const char* paths[] = {"apr_read_generated.bin", "apr_read_missing.bin"};
    ids = {0, 0};
    sizes = {1, 1};
    failed = 7;
    Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(paths, 2, ids.data(), sizes.data(), &failed) == -1 && *__error_nid_postfix() == GuestEnoent, "APR resolved a missing path");
    Require(failed == 1 && ids[0] == id && sizes[0] == FileBytes && ids[1] == 0xFFFFFFFFu && sizes[1] == 0, "APR did not mark only the missing path");
    Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(paths, 1, reinterpret_cast<std::uint32_t*>(0x10), sizes.data(), &failed) == -1 && *__error_nid_postfix() == GuestEfault, "APR accepted an unwritable id array");
    Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(paths, 1, ids.data(), reinterpret_cast<std::uint64_t*>(0x10), &failed) == -1 && *__error_nid_postfix() == GuestEfault, "APR accepted an unwritable size array");
    Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(paths, 2, ids.data(), sizes.data(), reinterpret_cast<std::uint32_t*>(0x10)) == -1 && *__error_nid_postfix() == GuestEfault, "APR accepted an unwritable error index");
    std::uint64_t size = 0;
    Require(sceKernelAprGetFileSize(id, nullptr) == -1 && *__error_nid_postfix() == GuestEinval, "APR accepted a null file size");
    Require(sceKernelAprGetFileSize(id, &size) == 0 && size == FileBytes, "APR reported a wrong file size");
    FileStat stat{};
    Require(sceKernelAprGetFileStat(id, nullptr) == -1 && *__error_nid_postfix() == GuestEinval, "APR accepted a null file stat");
    Require(sceKernelAprGetFileStat(id, &stat) == 0 && stat.st_size == static_cast<std::int64_t>(FileBytes), "APR reported a wrong file stat size");
    for (const std::uint32_t badId : {0xFFFFFFFFu, 0x7FFFFFFFu}) {
        *__error_nid_postfix() = 0;
        Require(sceKernelAprGetFileSize(badId, &size) == -1 && *__error_nid_postfix() == GuestEnotsup, "APR accepted an unknown file id for the size");
        *__error_nid_postfix() = 0;
        Require(sceKernelAprGetFileSize(badId, nullptr) == -1 && *__error_nid_postfix() == GuestEnotsup, "APR did not fail an unknown file id first for the size");
        *__error_nid_postfix() = 0;
        Require(sceKernelAprGetFileStat(badId, &stat) == -1 && *__error_nid_postfix() == GuestEnotsup, "APR accepted an unknown file id for the stat");
        *__error_nid_postfix() = 0;
        Require(sceKernelAprGetFileStat(badId, nullptr) == -1 && *__error_nid_postfix() == GuestEnotsup, "APR did not fail an unknown file id first for the stat");
    }
    for (const bool readable : {true, false}) {
#ifdef _WIN32
        void* page = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, readable ? PAGE_READONLY : PAGE_NOACCESS);
        Require(page != nullptr, "cannot map an unwritable APR destination");
#else
        void* page = mmap(nullptr, 4096, readable ? PROT_READ : PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(page != MAP_FAILED, "cannot map an unwritable APR destination");
#endif
        *__error_nid_postfix() = 0;
        Require(sceKernelAprGetFileSize(id, static_cast<std::uint64_t*>(page)) == -1 && *__error_nid_postfix() == GuestEfault, "APR accepted an unwritable file size");
        *__error_nid_postfix() = 0;
        Require(sceKernelAprGetFileStat(id, static_cast<FileStat*>(page)) == -1 && *__error_nid_postfix() == GuestEfault, "APR accepted an unwritable file stat");
        if (readable) {
            const auto* bytes = static_cast<const std::uint8_t*>(page);
            Require(std::all_of(bytes, bytes + 4096, [](std::uint8_t byte) { return byte == 0; }), "APR wrote into an unwritable destination");
        }
#ifdef _WIN32
        VirtualFree(page, 0, MEM_RELEASE);
#else
        munmap(page, 4096);
#endif
    }
    std::vector<std::uint8_t> data(4096, 0xCC);
    const Apr::ReadFileCommand command{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)}, id, 0, reinterpret_cast<std::uint64_t>(data.data()), data.size(), 100};
    alignas(8) std::array<std::uint8_t, sizeof(command)> memory{};
    std::memcpy(memory.data(), &command, sizeof(command));
    Apr::CommandBufferObject buffer{Apr::BufferType::Generic, 0, sizeof(memory), 1, sizeof(memory), memory.data()};
    std::uint32_t result = 0xFFFFFFFFu;
    std::uint32_t first = 0;
    Require(sceKernelAprSubmitCommandBufferAndGetResult(&buffer, 0, nullptr, &first) == -1 && *__error_nid_postfix() == GuestEinval && first == 0, "APR accepted a null result");
    Require(sceKernelAprSubmitCommandBufferAndGetResult(nullptr, 0, &result, &first) == -1 && *__error_nid_postfix() == GuestEinval, "APR accepted a null command buffer");
    Require(sceKernelAprSubmitCommandBufferAndGetResult(&buffer, 0, &result, nullptr) == -1 && *__error_nid_postfix() == GuestEinval, "APR accepted a null submission id");
    Require(result == 0xFFFFFFFFu && first == 0, "a rejected APR submission wrote its result or id");
    *__error_nid_postfix() = 0;
    Require(sceKernelAprSubmitCommandBufferAndGetId(reinterpret_cast<const Apr::CommandBufferObject*>(0x10), 0, &first) == -1 && *__error_nid_postfix() == GuestEfault, "APR accepted an unreadable command buffer object");
    Apr::CommandBufferObject unreadable{Apr::BufferType::Generic, 0, sizeof(memory), 1, sizeof(memory), nullptr};
    *__error_nid_postfix() = 0;
    Require(sceKernelAprSubmitCommandBufferAndGetId(&unreadable, 0, &first) == -1 && *__error_nid_postfix() == GuestEfault, "APR accepted a command buffer with an unreadable base");
    const Apr::CommandBufferObject oversized{Apr::BufferType::Generic, 0, sizeof(memory) + 1, 1, sizeof(memory), memory.data()};
    *__error_nid_postfix() = 0;
    Require(sceKernelAprSubmitCommandBufferAndGetId(&oversized, 0, &first) == -1 && *__error_nid_postfix() == GuestEfault, "APR accepted a cursor past the command buffer capacity");
    Require(sceKernelAprSubmitCommandBuffer(&oversized, 0) == -1 && *__error_nid_postfix() == GuestEfault, "APR accepted a cursor past the command buffer capacity without an id");
    const Apr::CommandBufferObject zero{Apr::BufferType::Generic, 0, 1, 1, 0, memory.data()};
    *__error_nid_postfix() = 0;
    Require(sceKernelAprSubmitCommandBufferAndGetId(&zero, 0, &first) == -1 && *__error_nid_postfix() == GuestEfault, "APR accepted a cursor past a command buffer without capacity");
    Require(sceKernelAprSubmitCommandBuffer(&zero, 0) == -1 && *__error_nid_postfix() == GuestEfault, "APR accepted a cursor past a command buffer without capacity without an id");
    Require(first == 0 && result == 0xFFFFFFFFu, "a rejected APR submission wrote its result or id");
    Require(sceKernelAprSubmitCommandBufferAndGetResult(&buffer, 0, &result, &first) == 0 && result == 0 && first != 0, "APR did not return a result and an id");
    Require(sceKernelAprWaitCommandBuffer(first) == 0, "APR did not wait for the submission");
    for (std::size_t index = 0; index < data.size(); ++index) Require(data[index] == FileByte(100 + index), "APR read through the submission with a result returned incorrect bytes");
    std::uint32_t second = 0;
    Require(sceKernelAprSubmitCommandBufferAndGetResult(&buffer, 1, &result, &second) == 0 && second == first + 1, "APR submission ids did not count up");
    Require(sceKernelAprWaitCommandBuffer(second) == 0, "APR did not wait for the second submission");
}

template<class TCommand>
void Append(std::vector<std::uint8_t>& memory, const TCommand& command) {
    const auto at = memory.size();
    memory.resize(at + sizeof(command));
    std::memcpy(memory.data() + at, &command, sizeof(command));
}

Apr::WaitCommand WaitAtLeast(const std::uint64_t* address, std::uint64_t reference) {
    Apr::WaitCommand command{};
    command.header = {Apr::Opcode::WaitOnAddress, sizeof(Apr::WaitCommand)};
    command.address = reinterpret_cast<std::uint64_t>(address);
    command.reference = reference;
    command.mask = ~std::uint64_t{0};
    command.compare = 4;
    return command;
}

Apr::WriteAddressCommand WriteValue(std::uint64_t* address, std::uint64_t value) {
    return {{Apr::Opcode::WriteAddress, sizeof(Apr::WriteAddressCommand)}, reinterpret_cast<std::uint64_t>(address), value, 0, 0};
}

std::uint64_t LoadValue(std::uint64_t* address) {
    return std::atomic_ref<std::uint64_t>(*address).load(std::memory_order_acquire);
}

void TestCompletionStore() {
    alignas(std::atomic_ref<std::uint64_t>::required_alignment) std::uint64_t done = 0;
    std::atomic_ref<std::uint64_t> completion(done);
    std::atomic<unsigned> started = 0;
    std::atomic<unsigned> consumed = 0;
    std::vector<std::uint8_t> commands;
    Append(commands, WriteValue(&done, 1));
    const auto bytes = static_cast<std::uint32_t>(commands.size());
    const Apr::CommandBufferObject buffer{Apr::BufferType::Generic, 0, bytes, 1, bytes, commands.data()};
    std::jthread consumer([&](std::stop_token stop) {
        for (unsigned round = 1; !stop.stop_requested(); ++round) {
            while (started.load(std::memory_order_acquire) != round && !stop.stop_requested()) std::this_thread::yield();
            while (completion.load(std::memory_order_acquire) == 0 && !stop.stop_requested()) std::this_thread::yield();
            if (stop.stop_requested()) return;
            completion.store(0, std::memory_order_release);
            consumed.store(round, std::memory_order_release);
        }
    });
    for (unsigned round = 1; round <= 10000; ++round) {
        started.store(round, std::memory_order_release);
        Require(sceKernelAprSubmitCommandBuffer(&buffer, 0) == 0, "cannot submit the APR completion store");
        while (consumed.load(std::memory_order_acquire) != round) std::this_thread::yield();
        Require(completion.load(std::memory_order_acquire) == 0, "APR rewrote a completion after the consumer cleared it");
    }
}

void TestPriorities() {
    alignas(8) static std::uint64_t release = 0;
    alignas(8) static std::uint64_t waiterDone = 0;
    alignas(8) static std::uint64_t releaserDone = 0;
    alignas(8) static std::uint64_t behindDone = 0;
    std::vector<std::uint8_t> waiter;
    Append(waiter, WaitAtLeast(&release, 1));
    Append(waiter, WriteValue(&waiterDone, 1));
    std::vector<std::uint8_t> behind;
    Append(behind, WriteValue(&behindDone, 1));
    std::vector<std::uint8_t> releaser;
    Append(releaser, WriteValue(&release, 1));
    Append(releaser, WriteValue(&releaserDone, 1));
    const auto object = [](std::vector<std::uint8_t>& memory) {
        return Apr::CommandBufferObject{Apr::BufferType::Generic, 0, static_cast<std::uint32_t>(memory.size()), 2, static_cast<std::uint32_t>(memory.size()), memory.data()};
    };
    auto waiterBuffer = object(waiter);
    auto behindBuffer = object(behind);
    auto releaserBuffer = object(releaser);
    std::uint32_t waiterId = 0, behindId = 0, releaserId = 0;
    Require(sceKernelAprSubmitCommandBufferAndGetId(&waiterBuffer, 5, &waiterId) == 0, "the waiting APR buffer was not submitted");
    Require(sceKernelAprSubmitCommandBufferAndGetId(&behindBuffer, 5, &behindId) == 0, "the APR buffer behind the wait was not submitted");
    Require(behindId == waiterId + 1, "APR submission ids did not count up across one priority");
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Require(LoadValue(&waiterDone) == 0 && LoadValue(&behindDone) == 0, "an APR buffer ran past an unsatisfied wait of its own priority");
    Require(sceKernelAprSubmitCommandBufferAndGetId(&releaserBuffer, 1, &releaserId) == 0 && releaserId == behindId + 1, "APR submission ids did not count up across priorities");
    for (int poll = 0; poll < 5000 && LoadValue(&releaserDone) == 0; ++poll) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(LoadValue(&releaserDone) == 1, "an APR buffer at another priority stayed behind a waiting buffer");
    Require(sceKernelAprWaitCommandBuffer(releaserId) == 0 && sceKernelAprWaitCommandBuffer(waiterId) == 0 && sceKernelAprWaitCommandBuffer(behindId) == 0, "APR did not wait for the buffers by id");
    Require(LoadValue(&waiterDone) == 1 && LoadValue(&behindDone) == 1, "the released APR buffers did not finish in order");
}

void TestSubmitOrder() {
    alignas(8) static std::uint64_t idSlot = 0;
    alignas(8) static std::uint64_t resultSlot = 0;
    constexpr std::uint64_t written = 0xA5A5A5A5A5A5A5A5ull;
    std::vector<std::uint8_t> commands;
    Append(commands, WriteValue(&idSlot, written));
    Append(commands, WriteValue(&resultSlot, written));
    Apr::CommandBufferObject buffer{Apr::BufferType::Generic, 0, static_cast<std::uint32_t>(commands.size()), 2, static_cast<std::uint32_t>(commands.size()), commands.data()};
    auto* id = reinterpret_cast<std::uint32_t*>(&idSlot);
    auto* result = reinterpret_cast<std::uint32_t*>(&resultSlot);
    Require(sceKernelAprSubmitCommandBufferAndGetResult(&buffer, 3, result, id) == 0, "the APR buffer that writes its own id and result was not submitted");
    for (int poll = 0; poll < 5000 && (LoadValue(&idSlot) != written || LoadValue(&resultSlot) != written); ++poll) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(LoadValue(&idSlot) == written, "APR wrote the submission id after the commands that write the same memory ran");
    Require(LoadValue(&resultSlot) == written, "APR wrote the submission result after the commands that write the same memory ran");
    idSlot = 0;
    Require(sceKernelAprSubmitCommandBufferAndGetId(&buffer, 3, id) == 0, "the APR buffer that writes its own id was not submitted");
    for (int poll = 0; poll < 5000 && LoadValue(&idSlot) != written; ++poll) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(LoadValue(&idSlot) == written, "APR wrote the submission id after the commands that write the same memory ran");
}

void TestNativeReadFailures(const Fixture& fixture) {
    constexpr int Enoent = static_cast<int>(0x80020002);
    constexpr int Efault = static_cast<int>(0x8002000E);
    std::uintptr_t faultAddress = 0;
#ifdef _WIN32
    const DirectBuffer protectedStorage;
    protectedStorage.Data()[17] = 0xA5;
    Require(sceKernelMprotect(protectedStorage.Data(), MappingBytes, 0x11) == 0, "cannot protect the native read buffer");
    faultAddress = reinterpret_cast<std::uintptr_t>(protectedStorage.Data() + 17);
#endif
    for (const bool wide : {false, true}) {
        for (const bool waitFirst : {false, true}) {
            for (const bool fault : {false, true}) {
#ifndef _WIN32
                if (fault) continue;
#endif
                std::array<std::uint8_t, 8> output;
                output.fill(0xCC);
                const auto address = reinterpret_cast<std::uintptr_t>(output.data() + 1);
                const auto failingAddress = fault ? faultAddress : address;
                const std::array<std::uint32_t, 6> failing{
                    wide ? 0x528u : 0x428u, 0u, fault ? fixture.Id() : 0x7FFFFFFFu,
                    static_cast<std::uint32_t>(failingAddress),
                    static_cast<std::uint32_t>(failingAddress >> 32u), wide ? 1u : 0u};
                const Apr::ReadFileCommand second{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)},
                    fixture.Id(), 0, address, 1, std::uint64_t{1} << 63u};
                const std::array<std::uint32_t, 5> working{
                    0x2428u, 2u, fixture.Id(), static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u)};
                alignas(8) std::uint64_t release = 0;
                const auto wait = WaitAtLeast(&release, 1);
                std::vector<std::uint8_t> memory;
                if (waitFirst) Append(memory, wait);
                const auto packet = reinterpret_cast<const std::uint8_t*>(failing.data());
                memory.insert(memory.end(), packet, packet + (wide ? 24 : 20));
                if (!waitFirst) Append(memory, wait);
                Append(memory, second);
                Append(memory, working);
                const auto bytes = static_cast<std::uint32_t>(memory.size());
                const Apr::CommandBufferObject buffer{Apr::BufferType::Generic, 0, bytes, 4, bytes, memory.data()};
                std::uint32_t result = 0xFFFFFFFFu;
                std::uint32_t id = 0;
                Require(sceKernelAprSubmitCommandBufferAndGetResult(&buffer, 7, &result, &id) == 0 && result == 0 && id != 0,
                    "APR rejected a native read failure before completion");
                const bool untouched = std::all_of(output.begin(), output.end(), [](std::uint8_t byte) { return byte == 0xCC; });
                std::atomic_ref<std::uint64_t>(release).store(1, std::memory_order_release);
                const int expectedStatus = fault ? Efault : Enoent;
                Require(sceKernelAprWaitCommandBuffer(id) == expectedStatus && sceKernelAprWaitCommandBuffer(id) == expectedStatus,
                    "APR lost the first native read failure across deferred completion");
                Require(untouched, "a failing native read changed its destination or ran past its wait");
#ifdef _WIN32
                Require(protectedStorage.Data()[17] == 0xA5, "a failing native read changed protected guest memory");
#endif
                auto expected = output;
                expected.fill(0xCC);
                for (std::size_t index = 0; index < 3; ++index) expected[index + 1] = FileByte(index + 2);
                Require(output == expected, "APR stopped executing native reads after a read failure");
            }
        }
    }
}

void TestNativeReads() {
    constexpr std::uint64_t wideOffset = (std::uint64_t{1} << 32u) + 2u;
    constexpr std::array<char, 7> widePayload{'n', 'a', 't', 'i', 'v', 'e', '!'};
#ifdef _WIN32
    const auto sparseFile = CreateFileW(std::filesystem::path(FilePath).c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, 0, nullptr);
    Require(sparseFile != INVALID_HANDLE_VALUE, "cannot open the native read sparse fixture");
    DWORD returned = 0;
    const bool sparse = DeviceIoControl(sparseFile, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &returned, nullptr) != FALSE;
    const bool closed = CloseHandle(sparseFile) != FALSE;
    Require(sparse && closed, "cannot make the native read fixture sparse");
#endif
    {
        std::fstream stream(FilePath, std::ios::binary | std::ios::in | std::ios::out);
        stream.seekp(static_cast<std::streamoff>(wideOffset));
        stream.write(widePayload.data(), widePayload.size());
        stream.close();
        Require(!stream.fail(), "cannot write the native read sparse payload");
    }
    const char* path = FilePath;
    std::uint32_t fileId = 0;
    std::uint32_t failed = 0;
    Require(sceKernelAprResolveFilepathsToIds(&path, 1, &fileId, &failed) == 0, "cannot resolve the native read fixture");
    std::array<std::uint8_t, 80> output;
    output.fill(0xCC);
    alignas(8) std::uint64_t release = 0;
    const auto firstAddress = reinterpret_cast<std::uintptr_t>(output.data() + 1);
    const auto wideAddress = reinterpret_cast<std::uintptr_t>(output.data() + 40);
    const auto lastAddress = reinterpret_cast<std::uintptr_t>(output.data() + 56);
    const std::array<std::uint32_t, 5> first{
        0x3fffd428u, 6u, fileId, static_cast<std::uint32_t>(firstAddress), static_cast<std::uint32_t>(firstAddress >> 32u)};
    const std::array<std::uint32_t, 6> wide{
        0x00002528u, 6u, fileId, static_cast<std::uint32_t>(wideAddress), static_cast<std::uint32_t>(wideAddress >> 32u), 1u};
    const std::array<std::uint32_t, 5> last{
        0x00002428u, 4u, fileId, static_cast<std::uint32_t>(lastAddress), static_cast<std::uint32_t>(lastAddress >> 32u) | 0x40000u};
    std::vector<std::uint8_t> memory(1, 0xA5);
    Append(memory, first);
    Append(memory, WaitAtLeast(&release, 1));
    Append(memory, Apr::ReadFileCommand{{Apr::Opcode::ReadFileGather, sizeof(Apr::ReadFileCommand)}, 0, 0, 0, 5, 0x40004});
    Append(memory, Apr::ReadFileCommand{{Apr::Opcode::ReadFileScatter, sizeof(Apr::ReadFileCommand)}, 0, 0,
        reinterpret_cast<std::uint64_t>(output.data() + 20), 6, 0});
    Append(memory, Apr::ReadFileCommand{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)}, fileId, 0,
        reinterpret_cast<std::uint64_t>(output.data() + 32), 4, 0x201});
    Append(memory, wide);
    Append(memory, last);
    const auto wideScatterAddress = reinterpret_cast<std::uintptr_t>(output.data() + 64);
    Append(memory, std::array<std::uint32_t, 5>{0x8000001fu | static_cast<std::uint32_t>(wideScatterAddress >> 32u) << 8u, 6u,
        static_cast<std::uint32_t>(wideScatterAddress), 2u, 1u});
    const auto bytes = static_cast<std::uint32_t>(memory.size() - 1);
    const Apr::CommandBufferObject buffer{Apr::BufferType::Generic, 0, bytes, 8, bytes, memory.data() + 1};
    std::uint32_t result = 0xFFFFFFFFu;
    std::uint32_t id = 0;
    Require(sceKernelAprSubmitCommandBufferAndGetResult(&buffer, 7, &result, &id) == 0 && result == 0 && id != 0,
        "native read stream submission failed");
    for (std::size_t index = 0; index < 7; ++index) Require(output[index + 1] == FileByte(0x3fffd + index), "native short read returned incorrect bytes");
    Require(output[8] == 0xCC && output[20] == 0xCC, "native read stream ran past its wait");
    std::fill(memory.begin(), memory.end(), 0x19);
    std::atomic_ref<std::uint64_t>(release).store(1, std::memory_order_release);
    Require(sceKernelAprWaitCommandBuffer(id) == 0, "native read stream did not complete");
    auto expected = output;
    expected.fill(0xCC);
    for (std::size_t index = 0; index < 12; ++index) expected[index + 1] = FileByte(0x3fffd + index);
    for (std::size_t index = 0; index < 6; ++index) expected[index + 20] = FileByte(0x40009 + index);
    for (std::size_t index = 0; index < 4; ++index) expected[index + 32] = FileByte(0x201 + index);
    for (std::size_t index = 0; index < widePayload.size(); ++index) expected[index + 40] = static_cast<std::uint8_t>(widePayload[index]);
    for (std::size_t index = 0; index < 5; ++index) expected[index + 56] = FileByte(0x40002 + index);
    for (std::size_t index = 0; index < widePayload.size(); ++index) expected[index + 64] = static_cast<std::uint8_t>(widePayload[index]);
    Require(output == expected, "mixed native and host reads lost their cursor, copied commands, or destination bounds");

    const auto address = reinterpret_cast<std::uintptr_t>(output.data() + 1);
    const std::array<std::uint32_t, 6> valid{
        0x00001428u, 0u, fileId, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 0u};
    const auto reject = [&](std::array<std::uint32_t, 6> words, std::uint32_t count) {
        output.fill(0xCC);
        std::array<std::uint8_t, sizeof(words) + 1> storage{};
        std::memcpy(storage.data() + 1, words.data(), sizeof(words));
        const Apr::CommandBufferObject malformed{Apr::BufferType::Generic, 0, count, 1, count, storage.data() + 1};
        bool rejected = false;
        try {
            sceKernelAprSubmitCommandBuffer(&malformed, 8);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        Require(rejected, "APR accepted an unsupported or truncated native read packet");
        Require(std::all_of(output.begin(), output.end(), [](std::uint8_t byte) { return byte == 0xCC; }),
            "a malformed native read packet changed its destination");
    };
    for (std::uint32_t bytes = 1; bytes < 20; ++bytes) reject(valid, bytes);
    auto malformed = valid;
    malformed[0] = 0x00001528u;
    for (std::uint32_t bytes = 20; bytes < 24; ++bytes) reject(malformed, bytes);
    for (const auto header : {0x00001328u, 0x00001628u, 0x40001428u, 0x80001428u}) {
        malformed = valid;
        malformed[0] = header;
        reject(malformed, 20);
    }
    malformed = valid;
    malformed[2] |= 0x80000000u;
    reject(malformed, 20);
    malformed = valid;
    malformed[4] |= 0x10000u;
    reject(malformed, 20);
    malformed = valid;
    malformed[4] |= 0x20000u;
    reject(malformed, 20);
    malformed = valid;
    malformed[0] = 0x00001528u;
    malformed[5] = 0x100u;
    reject(malformed, 24);
    malformed = valid;
    malformed[3] = 0;
    malformed[4] = 0xF000u;
    reject(malformed, 20);
}

void TestCompactWriteAddress() {
    const DirectBuffer storage;
    auto* target = reinterpret_cast<std::uint64_t*>(storage.Data() + 0x100);
    const auto address = reinterpret_cast<std::uint64_t>(target);
    if ((address >> 40u) != 0u) {
        Require(GuestArena::GuestAddressOffset != 0, "APR compact write-address test needs a target below 2^40");
        std::puts("APR compact write-address checks skipped: the ASan guest arena offset places guest memory above the 40-bit address field");
        return;
    }
    for (const std::uint32_t value : {std::uint32_t{0}, std::uint32_t{4}, std::uint32_t{15}}) {
        std::atomic_ref<std::uint64_t>(*target).store(0xCCCCCCCCCCCCCCCCull, std::memory_order_release);
        const std::array<std::uint32_t, 3> record{
            0x205u | (value << 12u) | (static_cast<std::uint32_t>((address >> 32u) & 0xffu) << 16u),
            static_cast<std::uint32_t>(address), 0u};
        alignas(8) std::array<std::uint8_t, sizeof(record)> memory{};
        std::memcpy(memory.data(), record.data(), sizeof(record));
        const Apr::CommandBufferObject buffer{Apr::BufferType::Generic, 0, sizeof(memory), 1, sizeof(memory), memory.data()};
        Require(sceKernelAprSubmitCommandBuffer(&buffer, 0) == 0, "APR rejected a compact write-address command buffer");
        Require(LoadValue(target) == value, "APR compact write-address wrote the wrong value or none at all");
    }
}

#ifdef _WIN32
std::uintptr_t faultBegin = 0;
std::size_t faultBytes = 0;
std::size_t faultPage = 0;
std::size_t committedPages = 0;

LONG CALLBACK CommitOnWrite(EXCEPTION_POINTERS* exception) {
    const auto& record = *exception->ExceptionRecord;
    if (record.ExceptionCode != EXCEPTION_ACCESS_VIOLATION || record.NumberParameters < 2 || record.ExceptionInformation[0] != 1) return EXCEPTION_CONTINUE_SEARCH;
    const auto address = static_cast<std::uintptr_t>(record.ExceptionInformation[1]);
    if (address < faultBegin || address - faultBegin >= faultBytes) return EXCEPTION_CONTINUE_SEARCH;
    const auto page = address & ~(static_cast<std::uintptr_t>(faultPage) - 1);
    if (VirtualAlloc(reinterpret_cast<void*>(page), faultPage, MEM_COMMIT, PAGE_READWRITE) == nullptr) return EXCEPTION_CONTINUE_SEARCH;
    ++committedPages;
    return EXCEPTION_CONTINUE_EXECUTION;
}

class FaultBuffer {
public:
    FaultBuffer() {
        SYSTEM_INFO system{};
        GetSystemInfo(&system);
        pointer = VirtualAlloc(nullptr, MappingBytes, MEM_RESERVE, PAGE_NOACCESS);
        Require(pointer != nullptr, "cannot reserve the fault-backed read buffer");
        handler = AddVectoredExceptionHandler(1, CommitOnWrite);
        if (handler == nullptr) {
            VirtualFree(pointer, 0, MEM_RELEASE);
            throw std::runtime_error("cannot install the synthetic page fault handler");
        }
        faultPage = system.dwPageSize;
        faultBytes = MappingBytes;
        faultBegin = reinterpret_cast<std::uintptr_t>(pointer);
        committedPages = 0;
    }

    ~FaultBuffer() {
        faultBytes = 0;
        RemoveVectoredExceptionHandler(handler);
        VirtualFree(pointer, 0, MEM_RELEASE);
    }

    std::uint8_t* Data() const { return static_cast<std::uint8_t*>(pointer); }

private:
    void* pointer = nullptr;
    void* handler = nullptr;
};

struct SmallStackRead {
    const Fixture* fixture = nullptr;
    std::vector<std::uint8_t>* storage = nullptr;
    std::string error;
};

DWORD WINAPI ReadOnSmallStack(void* parameter) {
    auto& read = *static_cast<SmallStackRead*>(parameter);
    try {
        CheckRead(*read.fixture, read.storage->data() + 17, 65537, 0);
    } catch (const std::exception& failure) {
        read.error = failure.what();
    }
    return 0;
}

void TestSmallStack(const Fixture& fixture) {
    std::vector<std::uint8_t> storage(131200, 0xCC);
    SmallStackRead read{&fixture, &storage, {}};
    const HANDLE thread = CreateThread(nullptr, 64u * 1024u, ReadOnSmallStack, &read, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    Require(thread != nullptr, "cannot start the small-stack APR reader");
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    Require(read.error.empty(), read.error.c_str());
}

std::uintptr_t watchedPage = 0;
std::atomic<int> watchedFaults{0};

LONG CALLBACK SeeGuardFault(EXCEPTION_POINTERS* exception) {
    const auto& record = *exception->ExceptionRecord;
    if (record.ExceptionCode != STATUS_GUARD_PAGE_VIOLATION || record.NumberParameters < 2) return EXCEPTION_CONTINUE_SEARCH;
    if ((static_cast<std::uintptr_t>(record.ExceptionInformation[1]) & ~std::uintptr_t{0xFFF}) != watchedPage) return EXCEPTION_CONTINUE_SEARCH;
    if (record.ExceptionInformation[0] == 1) watchedFaults.fetch_add(1);
    return EXCEPTION_CONTINUE_EXECUTION;
}

LONG CALLBACK DisarmOnWrite(EXCEPTION_POINTERS* exception) {
    const auto& record = *exception->ExceptionRecord;
    if (record.ExceptionCode != EXCEPTION_ACCESS_VIOLATION || record.NumberParameters < 2 || record.ExceptionInformation[0] != 1) return EXCEPTION_CONTINUE_SEARCH;
    if ((static_cast<std::uintptr_t>(record.ExceptionInformation[1]) & ~std::uintptr_t{0xFFF}) != watchedPage) return EXCEPTION_CONTINUE_SEARCH;
    DWORD previous = 0;
    if (VirtualProtect(reinterpret_cast<void*>(watchedPage), 0x1000, PAGE_READWRITE, &previous) == 0) return EXCEPTION_CONTINUE_SEARCH;
    watchedFaults.fetch_add(1);
    return EXCEPTION_CONTINUE_EXECUTION;
}

class WatchedPage {
public:
    WatchedPage(std::uint8_t* page, DWORD protection, PVECTORED_EXCEPTION_HANDLER handler) : page(page) {
        watchedPage = reinterpret_cast<std::uintptr_t>(page);
        watchedFaults = 0;
        Require(VirtualProtect(page, 0x1000, protection, &previous) != 0, "cannot protect the watched destination page");
        this->handler = AddVectoredExceptionHandler(1, handler);
        Require(this->handler != nullptr, "cannot install the watched page handler");
    }

    ~WatchedPage() {
        RemoveVectoredExceptionHandler(handler);
        DWORD ignored = 0;
        VirtualProtect(page, 0x1000, previous, &ignored);
        watchedPage = 0;
    }

    static DWORD Protection(const std::uint8_t* page) {
        MEMORY_BASIC_INFORMATION memory{};
        Require(VirtualQuery(page, &memory, sizeof(memory)) == sizeof(memory), "cannot query the watched destination page");
        return memory.Protect;
    }

private:
    std::uint8_t* page = nullptr;
    DWORD previous = 0;
    void* handler = nullptr;
};

void TestGuardPage(const Fixture& fixture) {
    auto* storage = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 0x4000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(storage != nullptr, "cannot allocate the guarded destination");
    std::string error;
    int faults = 0;
    DWORD after = 0;
    try {
        const WatchedPage guard(storage + 0x1000, PAGE_READWRITE | PAGE_GUARD, SeeGuardFault);
        CheckRead(fixture, storage + 17, 0x2000, 7);
        faults = watchedFaults.load();
        after = WatchedPage::Protection(storage + 0x1000);
    } catch (const std::exception& failure) {
        error = failure.what();
    }
    VirtualFree(storage, 0, MEM_RELEASE);
    Require(error.empty(), error.c_str());
    Require(faults == 1, "APR wrote a guarded destination page without the guard fault a user-mode store raises");
    Require((after & PAGE_GUARD) == 0, "the guard of the destination page survived the APR write");
}

void TestArmedPage(const Fixture& fixture) {
    const DirectBuffer storage;
    int faults = 0;
    {
        const WatchedPage armed(storage.Data() + 0x3000, PAGE_READONLY, DisarmOnWrite);
        CheckRead(fixture, storage.Data() + 17, 65537, 7);
        faults = watchedFaults.load();
    }
    Require(faults == 1, "APR wrote a write-tracked guest page without the fault the tracker needs");
}
#endif

Apr::CompactReadFileGatherCommand MakeCompactGather(std::uint64_t offset, std::uint32_t bytes) {
    Apr::CompactReadFileGatherCommand cmd{};
    cmd.opcodeAndOffsetHigh = static_cast<std::uint32_t>(Apr::Opcode::CompactReadFileGather) | (static_cast<std::uint32_t>(offset >> 32u) << 8u);
    cmd.sizeMinusOne = bytes - 1u;
    cmd.offsetLow = static_cast<std::uint32_t>(offset & 0xFFFFFFFFull);
    return cmd;
}

void CheckRange(const std::uint8_t* data, std::uint64_t offset, std::size_t bytes, std::uint64_t fileBytes, const char* context) {
    Require(data[-1] == 0xA5 && data[bytes] == 0x5A, context);
    for (std::size_t i = 0; i < bytes; ++i) {
        const auto expected = offset + i < fileBytes ? FileByte(offset + i) : std::uint8_t{0};
        Require(data[i] == expected, context);
    }
}

#ifdef _WIN32
void WriteUncached(const char* path, const std::uint8_t* data, std::size_t bytes) {
    const HANDLE file = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH, nullptr);
    Require(file != INVALID_HANDLE_VALUE, "cannot create the uncached APR file");
    DWORD written = 0;
    const bool complete = WriteFile(file, data, static_cast<DWORD>(bytes), &written, nullptr) != 0 && written == bytes;
    CloseHandle(file);
    Require(complete, "cannot write the uncached APR file");
}

void TestRemappedTarget() {
    constexpr std::size_t BlockBytes = 2u << 20u;
    constexpr std::size_t ReadBytes = 16u * BlockBytes;
    constexpr std::size_t PageBytes = 0x4000;
    constexpr std::size_t Rounds = 8;
    const std::unique_ptr<std::uint8_t, void (*)(std::uint8_t*)> content(
        static_cast<std::uint8_t*>(VirtualAlloc(nullptr, ReadBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)),
        [](std::uint8_t* memory) { VirtualFree(memory, 0, MEM_RELEASE); });
    Require(content != nullptr, "cannot allocate the content of the uncached APR file");
    std::int64_t allocated = 0;
    Require(sceKernelAllocateDirectMemory(0, 13824ll << 20, Rounds * ReadBytes, BlockBytes, 0, &allocated) == 0, "cannot allocate direct memory");
    std::size_t wrongRounds = 0;
    std::size_t wrongBytes = 0;
    for (std::size_t round = 0; round < Rounds; ++round) {
        for (std::size_t index = 0; index < ReadBytes; ++index) content.get()[index] = static_cast<std::uint8_t>(FileByte(index) + round);
        const auto name = "apr_remapped_" + std::to_string(round) + ".bin";
        WriteUncached(name.c_str(), content.get(), ReadBytes);
        const char* path = name.c_str();
        std::uint32_t id = 0;
        std::uint32_t failed = 0;
        Require(sceKernelAprResolveFilepathsToIds(&path, 1, &id, &failed) == 0, "cannot resolve the uncached APR file");
        const auto physical = allocated + static_cast<std::int64_t>(round * ReadBytes);
        void* target = nullptr;
        Require(sceKernelMapDirectMemory(&target, ReadBytes, 0x33, 0, physical, BlockBytes) == 0, "cannot map the read target");
        Require(Fixture::ReadStatus(id, target, 1, 0) == 0, "cannot read the uncached APR file");
        std::memset(target, 0xCC, ReadBytes);
        std::atomic<bool> started{false};
        std::atomic<bool> finished{false};
        int status = -1;
        std::thread reader([&] {
            started.store(true, std::memory_order_release);
            status = Fixture::ReadStatus(id, target, ReadBytes, 0);
            finished.store(true, std::memory_order_release);
        });
        while (!started.load(std::memory_order_acquire)) std::this_thread::yield();
        std::this_thread::sleep_for(std::chrono::microseconds(500 * round));
        std::vector<void*> aliases;
        int mapped = 0;
        for (std::size_t block = 0; block < ReadBytes / BlockBytes && mapped == 0; ++block) {
            const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(50 * (round + 1));
            while (!finished.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < until) std::this_thread::yield();
            void* alias = nullptr;
            const auto page = (block * 5 + round) % (ReadBytes / BlockBytes) * BlockBytes + BlockBytes / 2;
            mapped = sceKernelMapDirectMemory(&alias, PageBytes, 0x33, 0, physical + static_cast<std::int64_t>(page), PageBytes);
            if (mapped == 0) aliases.push_back(alias);
        }
        reader.join();
        std::size_t wrong = 0;
        for (std::size_t index = 0; index < ReadBytes; ++index) wrong += static_cast<const std::uint8_t*>(target)[index] != content.get()[index];
        for (void* const alias : aliases) sceKernelMunmap(reinterpret_cast<std::uint64_t>(alias), PageBytes);
        sceKernelMunmap(reinterpret_cast<std::uint64_t>(target), ReadBytes);
        std::error_code ignored;
        std::filesystem::remove(name, ignored);
        Require(mapped == 0 && status == 0, "a read or a second mapping of its target failed");
        wrongRounds += wrong != 0;
        wrongBytes += wrong;
    }
    sceKernelReleaseDirectMemory(allocated, Rounds * ReadBytes);
    if (wrongRounds != 0) throw std::runtime_error("a second mapping of the target lost " + std::to_string(wrongBytes) + " bytes in " + std::to_string(wrongRounds) + " of " + std::to_string(Rounds) + " reads");
}
#endif

void TestAliasedDirectBatch(const Fixture& fixture) {
    constexpr std::size_t AliasBytes = 0x10000;
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 13824ll << 20, AliasBytes, 0x4000, 0, &physical) == 0,
            "cannot allocate direct memory for alias test");
    void* aliasA = nullptr;
    void* aliasB = nullptr;
    const auto cleanup = [&] {
        if (aliasB) sceKernelMunmap(reinterpret_cast<std::uint64_t>(aliasB), AliasBytes);
        if (aliasA) sceKernelMunmap(reinterpret_cast<std::uint64_t>(aliasA), AliasBytes);
        sceKernelReleaseDirectMemory(physical, AliasBytes);
    };
    try {
        Require(sceKernelMapDirectMemory(&aliasA, AliasBytes, 0x33, 0, physical, 0x4000) == 0,
                "cannot map first direct memory alias");
        Require(sceKernelMapDirectMemory(&aliasB, AliasBytes, 0x33, 0, physical, 0x4000) == 0,
                "cannot map second direct memory alias");
        Require(aliasA != aliasB, "aliased direct memory mappings did not produce distinct virtual addresses");
        auto* viewA = static_cast<std::uint8_t*>(aliasA);
        auto* viewB = static_cast<std::uint8_t*>(aliasB);
        for (std::size_t round = 0; round < 24; ++round) {
            const std::uint64_t offsetA = ((round * 131071ull) % (FileBytes - AliasBytes));
            const std::uint64_t offsetB = ((offsetA + 262147ull) % (FileBytes - AliasBytes));
            std::memset(viewA, 0xCC, AliasBytes);
            std::vector<std::uint8_t> commands;
            Append(commands, Apr::ReadFileCommand{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)},
                fixture.Id(), 0, reinterpret_cast<std::uint64_t>(viewA), AliasBytes, offsetA});
            Append(commands, Apr::ReadFileCommand{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)},
                fixture.Id(), 0, reinterpret_cast<std::uint64_t>(viewB), AliasBytes, offsetB});
            const auto bytes = static_cast<std::uint32_t>(commands.size());
            Apr::CommandBufferObject buffer{Apr::BufferType::Generic, 0, bytes, 2, bytes, commands.data()};
            std::uint32_t id = 0;
            Require(sceKernelAprSubmitCommandBufferAndGetId(&buffer, 0, &id) == 0 && id != 0,
                    "aliased direct memory batch submit failed");
            Require(sceKernelAprWaitCommandBuffer(id) == 0, "aliased direct memory batch wait failed");
            for (std::size_t i = 0; i < AliasBytes; ++i) {
                const auto expected = FileByte(offsetB + i);
                Require(viewA[i] == expected && viewB[i] == expected,
                        "aliased direct memory batch reads raced instead of executing in submission order");
            }
        }
    } catch (...) {
        cleanup();
        throw;
    }
    cleanup();
}

void TestFlexibleBatch(const Fixture& fixture) {
    constexpr std::size_t SliceBytes = 0x10000;
    constexpr std::size_t SliceCount = 8;
    constexpr std::size_t TotalBytes = SliceBytes * SliceCount;
    void* flex = nullptr;
    Require(sceKernelMapFlexibleMemory(&flex, TotalBytes, 0x33, 0) == 0 && flex != nullptr,
            "cannot map flexible memory for APR batch test");
    const auto cleanup = [&] {
        if (flex) sceKernelReleaseFlexibleMemory(flex, TotalBytes);
    };
    try {
        auto* base = static_cast<std::uint8_t*>(flex);
        for (std::size_t round = 0; round < 4; ++round) {
            std::memset(base, 0xCC, TotalBytes);
            std::vector<std::uint8_t> commands;
            std::array<std::uint64_t, SliceCount> offsets{};
            for (std::size_t i = 0; i < SliceCount; ++i) {
                offsets[i] = ((round * 131071ull + i * 262147ull) % (FileBytes - SliceBytes));
                Append(commands, Apr::ReadFileCommand{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)},
                    fixture.Id(), 0, reinterpret_cast<std::uint64_t>(base + i * SliceBytes), SliceBytes, offsets[i]});
            }
            const auto bytes = static_cast<std::uint32_t>(commands.size());
            Apr::CommandBufferObject buffer{Apr::BufferType::Generic, 0, bytes, static_cast<std::uint32_t>(SliceCount), bytes, commands.data()};
            std::uint32_t id = 0;
            Require(sceKernelAprSubmitCommandBufferAndGetId(&buffer, 0, &id) == 0 && id != 0,
                    "flexible memory batch submit failed");
            Require(sceKernelAprWaitCommandBuffer(id) == 0, "flexible memory batch wait failed");
            for (std::size_t i = 0; i < SliceCount; ++i) {
                const auto* slice = base + i * SliceBytes;
                for (std::size_t b = 0; b < SliceBytes; ++b) {
                    Require(slice[b] == FileByte(offsets[i] + b), "flexible memory batch read mismatch");
                }
            }
        }
    } catch (...) {
        cleanup();
        throw;
    }
    cleanup();
}

void TestAliasedSharedMemoryBatch(const Fixture& fixture) {
    constexpr std::size_t AliasBytes = 0x10000;
    int fdA = -1;
    int fdB = -1;
    void* aliasA = nullptr;
    void* aliasB = nullptr;
    const auto cleanup = [&] {
        if (aliasB) sceKernelMunmap(reinterpret_cast<std::uint64_t>(aliasB), AliasBytes);
        if (aliasA) sceKernelMunmap(reinterpret_cast<std::uint64_t>(aliasA), AliasBytes);
        if (fdB >= 0) close_nid_postfix(fdB);
        if (fdA >= 0) close_nid_postfix(fdA);
    };
    try {
        Require(sceKernelJitCreateSharedMemory("apr_alias", AliasBytes, 0x3, &fdA) == 0 && fdA >= 0,
                "cannot create shared memory for APR alias test");
        Require(sceKernelJitCreateAliasOfSharedMemory(fdA, 0x3, &fdB) == 0 && fdB >= 0,
                "cannot alias shared memory for APR alias test");
        Require(sceKernelJitMapSharedMemory(fdA, 0x3, &aliasA) == 0 && aliasA != nullptr,
                "cannot map first shared memory alias");
        Require(sceKernelJitMapSharedMemory(fdB, 0x3, &aliasB) == 0 && aliasB != nullptr,
                "cannot map second shared memory alias");
        Require(aliasA != aliasB, "aliased shared memory mappings did not produce distinct virtual addresses");
        auto* viewA = static_cast<std::uint8_t*>(aliasA);
        auto* viewB = static_cast<std::uint8_t*>(aliasB);
        for (std::size_t round = 0; round < 24; ++round) {
            const std::uint64_t offsetA = ((round * 131071ull) % (FileBytes - AliasBytes));
            const std::uint64_t offsetB = ((offsetA + 262147ull) % (FileBytes - AliasBytes));
            std::memset(viewA, 0xCC, AliasBytes);
            std::vector<std::uint8_t> commands;
            Append(commands, Apr::ReadFileCommand{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)},
                fixture.Id(), 0, reinterpret_cast<std::uint64_t>(viewA), AliasBytes, offsetA});
            Append(commands, Apr::ReadFileCommand{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)},
                fixture.Id(), 0, reinterpret_cast<std::uint64_t>(viewB), AliasBytes, offsetB});
            const auto bytes = static_cast<std::uint32_t>(commands.size());
            Apr::CommandBufferObject buffer{Apr::BufferType::Generic, 0, bytes, 2, bytes, commands.data()};
            std::uint32_t id = 0;
            Require(sceKernelAprSubmitCommandBufferAndGetId(&buffer, 0, &id) == 0 && id != 0,
                    "aliased shared memory batch submit failed");
            Require(sceKernelAprWaitCommandBuffer(id) == 0, "aliased shared memory batch wait failed");
            for (std::size_t i = 0; i < AliasBytes; ++i) {
                const auto expected = FileByte(offsetB + i);
                Require(viewA[i] == expected && viewB[i] == expected,
                        "aliased shared memory batch reads raced instead of executing in submission order");
            }
        }
    } catch (...) {
        cleanup();
        throw;
    }
    cleanup();
}

void TestConcurrentBatch(const Fixture& fixture) {
    constexpr int Enoent = static_cast<int>(0x80020002);
    constexpr int Eio = static_cast<int>(0x80020005);

    {
        const DirectBuffer storage;
        std::memset(storage.Data(), 0xCC, MappingBytes);
        struct Slice {
            std::uint8_t* ptr;
            std::uint64_t offset;
            std::size_t size;
        };
        std::vector<Slice> slices;
        std::vector<std::uint8_t> commands;
        constexpr std::size_t slotStride = 256u * 1024u;
        for (std::size_t k = 0; k < 20; ++k) {
            std::uint8_t* dst = storage.Data() + 64u + k * slotStride;
            const std::size_t sz = (k == 19) ? 90000u : (513u + k * 4099u);
            const std::uint64_t off = (k == 19) ? (FileBytes - 30000u) : ((k * 700001ull + 17ull) % (FileBytes - 200000u));
            dst[-1] = 0xA5;
            dst[sz] = 0x5A;
            Append(commands, Apr::ReadFileCommand{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)}, fixture.Id(), 0, reinterpret_cast<std::uint64_t>(dst), sz, off});
            slices.push_back({dst, off, sz});
        }
        std::uint8_t* gatherDst = storage.Data() + (6u << 20u) + 64u;
        gatherDst[-1] = 0xA5;
        Append(commands, Apr::ReadFileCommand{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)}, fixture.Id(), 0, reinterpret_cast<std::uint64_t>(gatherDst), 10000u, 100u});
        slices.push_back({gatherDst, 100u, 10000u});
        Append(commands, Apr::ReadFileCommand{{Apr::Opcode::ReadFileGather, sizeof(Apr::ReadFileCommand)}, 0, 0, 0, 20000u, 50000u});
        slices.push_back({gatherDst + 10000u, 50000u, 20000u});
        Append(commands, MakeCompactGather(90000u, 32768u));
        slices.push_back({gatherDst + 30000u, 90000u, 32768u});
        gatherDst[62768u] = 0x5A;
        std::uint8_t* scatterDst = storage.Data() + (7u << 20u) + 64u;
        scatterDst[-1] = 0xA5;
        scatterDst[15000u] = 0x5A;
        Append(commands, Apr::ReadFileCommand{{Apr::Opcode::ReadFileScatter, sizeof(Apr::ReadFileCommand)}, 0, 0, reinterpret_cast<std::uint64_t>(scatterDst), 15000u, 0});
        slices.push_back({scatterDst, 90000u + 32768u, 15000u});
        Append(commands, Apr::ResetGatherScatterStateCommand{{Apr::Opcode::ResetGatherScatterState, sizeof(Apr::ResetGatherScatterStateCommand)}});
        Append(commands, Apr::CommandHeader{Apr::Opcode::PushMarker, sizeof(Apr::CommandHeader)});
        Append(commands, Apr::NopHeader(0));
        Append(commands, Apr::CommandHeader{Apr::Opcode::SetMarker, sizeof(Apr::CommandHeader)});
        Append(commands, Apr::CommandHeader{Apr::Opcode::PopMarker, sizeof(Apr::CommandHeader)});

        alignas(8) std::uint64_t barrierFlag = 0;
        constexpr std::uint64_t barrierMarker = 0x123456789abcdef0ull;
        Append(commands, WriteValue(&barrierFlag, barrierMarker));
        Append(commands, WriteValue(reinterpret_cast<std::uint64_t*>(slices[0].ptr), barrierMarker));

        for (std::size_t k = 0; k < 8; ++k) {
            std::uint8_t* dst = storage.Data() + (8u << 20u) + 64u + k * slotStride;
            const std::size_t sz = 32771u + k * 2048u;
            const std::uint64_t off = (k * 1048573ull + 99ull) % (FileBytes - 100000u);
            dst[-1] = 0xA5;
            dst[sz] = 0x5A;
            Append(commands, Apr::ReadFileCommand{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)}, fixture.Id(), 0, reinterpret_cast<std::uint64_t>(dst), sz, off});
            slices.push_back({dst, off, sz});
        }

        const auto bytes = static_cast<std::uint32_t>(commands.size());
        Apr::CommandBufferObject buffer{Apr::BufferType::Generic, 0, bytes, 1, bytes, commands.data()};
        std::uint32_t id = 0;
        Require(sceKernelAprSubmitCommandBufferAndGetId(&buffer, 0, &id) == 0 && id != 0, "concurrent batch submit failed");
        Require(sceKernelAprWaitCommandBuffer(id) == 0, "concurrent batch returned nonzero status");
        Require(LoadValue(&barrierFlag) == barrierMarker, "concurrent batch barrier write did not run");
        Require(LoadValue(reinterpret_cast<std::uint64_t*>(slices[0].ptr)) == barrierMarker,
                "completion store did not overwrite the read destination");
        Require(slices[0].ptr[-1] == 0xA5 && slices[0].ptr[slices[0].size] == 0x5A, "slice 0 sentinel corrupted");
        for (std::size_t j = 8; j < slices[0].size; ++j) {
            const auto expected = slices[0].offset + j < FileBytes ? FileByte(slices[0].offset + j) : std::uint8_t{0};
            Require(slices[0].ptr[j] == expected, "slice 0 tail mismatch");
        }
        for (std::size_t i = 1; i < 20; ++i) CheckRange(slices[i].ptr, slices[i].offset, slices[i].size, FileBytes, "concurrent batch slice mismatch");
        Require(gatherDst[-1] == 0xA5 && gatherDst[62768u] == 0x5A, "gather chain wrote out of bounds");
        for (std::size_t i = 20; i <= 22; ++i) {
            for (std::size_t j = 0; j < slices[i].size; ++j) Require(slices[i].ptr[j] == FileByte(slices[i].offset + j), "gather chain byte mismatch");
        }
        CheckRange(slices[23].ptr, slices[23].offset, slices[23].size, FileBytes, "scatter read mismatch");
        for (std::size_t i = 24; i < slices.size(); ++i) CheckRange(slices[i].ptr, slices[i].offset, slices[i].size, FileBytes, "post-barrier batch slice mismatch");

        std::uint8_t* overlapDst = storage.Data() + (10u << 20u) + 64u;
        overlapDst[-1] = 0xA5;
        overlapDst[65536u] = 0x5A;
        std::vector<std::uint8_t> overlapCommands;
        Append(overlapCommands, Apr::ReadFileCommand{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)}, fixture.Id(), 0, reinterpret_cast<std::uint64_t>(overlapDst), 65536u, 1234u});
        Append(overlapCommands, Apr::ReadFileCommand{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)}, fixture.Id(), 0, reinterpret_cast<std::uint64_t>(overlapDst + 16384u), 32768u, 987654u});
        Append(overlapCommands, Apr::ReadFileCommand{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)}, fixture.Id(), 0, reinterpret_cast<std::uint64_t>(overlapDst + 8192u), 16384u, 400000u});
        const auto overlapBytes = static_cast<std::uint32_t>(overlapCommands.size());
        Apr::CommandBufferObject overlapBuffer{Apr::BufferType::Generic, 0, overlapBytes, 3, overlapBytes, overlapCommands.data()};
        std::uint32_t overlapId = 0;
        Require(sceKernelAprSubmitCommandBufferAndGetId(&overlapBuffer, 0, &overlapId) == 0, "overlapping batch submit failed");
        Require(sceKernelAprWaitCommandBuffer(overlapId) == 0, "overlapping batch failed");
        Require(overlapDst[-1] == 0xA5 && overlapDst[65536u] == 0x5A, "overlapping batch wrote out of bounds");
        for (std::size_t i = 0; i < 8192u; ++i) Require(overlapDst[i] == FileByte(1234u + i), "overlap prefix mismatch");
        for (std::size_t i = 8192u; i < 24576u; ++i) Require(overlapDst[i] == FileByte(400000u + (i - 8192u)), "overlap third write mismatch");
        for (std::size_t i = 24576u; i < 49152u; ++i) Require(overlapDst[i] == FileByte(987654u + (i - 16384u)), "overlap second write mismatch");
        for (std::size_t i = 49152u; i < 65536u; ++i) Require(overlapDst[i] == FileByte(1234u + i), "overlap tail mismatch");

        std::vector<std::uint8_t> ok0(8192, 0xCC);
        std::vector<std::uint8_t> ok1(8192, 0xCC);
        std::vector<std::uint8_t> unused0(64, 0xA5);
        std::vector<std::uint8_t> unused1(64, 0xA5);
        std::vector<std::uint8_t> errOrderCommands;
        Append(errOrderCommands, Apr::ReadFileCommand{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)}, fixture.Id(), 0, reinterpret_cast<std::uint64_t>(ok0.data()), ok0.size(), 500u});
        Append(errOrderCommands, Apr::ReadFileCommand{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)}, fixture.Id(), 0, reinterpret_cast<std::uint64_t>(unused0.data()), unused0.size(), std::uint64_t{1} << 63u});
        Append(errOrderCommands, Apr::ReadFileCommand{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)}, 0xFFFFFFFFu, 0, reinterpret_cast<std::uint64_t>(unused1.data()), unused1.size(), 0u});
        Append(errOrderCommands, Apr::ReadFileCommand{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)}, fixture.Id(), 0, reinterpret_cast<std::uint64_t>(ok1.data()), ok1.size(), 9500u});
        const auto errBytes = static_cast<std::uint32_t>(errOrderCommands.size());
        Apr::CommandBufferObject errBuffer{Apr::BufferType::Generic, 0, errBytes, 4, errBytes, errOrderCommands.data()};
        std::uint32_t errId = 0;
        Require(sceKernelAprSubmitCommandBufferAndGetId(&errBuffer, 0, &errId) == 0, "error order batch submit failed");
        Require(sceKernelAprWaitCommandBuffer(errId) == Eio, "concurrent batch did not return first failure status");
        for (std::size_t i = 0; i < ok0.size(); ++i) Require(ok0[i] == FileByte(500u + i), "working read before error did not finish");
        for (std::size_t i = 0; i < ok1.size(); ++i) Require(ok1[i] == FileByte(9500u + i), "working read after error did not finish");

        constexpr std::size_t ThreadCount = 4;
        std::vector<std::thread> readers;
        std::array<std::string, ThreadCount> threadErrors;
        for (std::size_t t = 0; t < ThreadCount; ++t) {
            readers.emplace_back([&, t] {
                try {
                    for (std::size_t iter = 0; iter < 12; ++iter) {
                        std::vector<std::uint8_t> tCmds;
                        std::vector<Slice> tSlices;
                        for (std::size_t r = 0; r < 8; ++r) {
                            std::uint8_t* dst = storage.Data() + (11u << 20u) + 64u + (t * 8u + r) * (128u * 1024u);
                            const std::size_t sz = 16384u + r * 4096u;
                            const std::uint64_t off = ((t * 97ull + iter * 31ull + r * 17ull) * 16384ull) % (FileBytes - 65536u);
                            dst[-1] = 0xA5;
                            dst[sz] = 0x5A;
                            Append(tCmds, Apr::ReadFileCommand{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)}, fixture.Id(), 0, reinterpret_cast<std::uint64_t>(dst), sz, off});
                            tSlices.push_back({dst, off, sz});
                        }
                        const auto tBytes = static_cast<std::uint32_t>(tCmds.size());
                        Apr::CommandBufferObject tBuf{Apr::BufferType::Generic, 0, tBytes, 8, tBytes, tCmds.data()};
                        std::uint32_t tid = 0;
                        Require(sceKernelAprSubmitCommandBufferAndGetId(&tBuf, static_cast<std::uint32_t>(t), &tid) == 0, "multi-thread APR submit failed");
                        Require(sceKernelAprWaitCommandBuffer(tid) == 0, "multi-thread APR wait failed");
                        for (const auto& s : tSlices) CheckRange(s.ptr, s.offset, s.size, FileBytes, "multi-thread concurrent read mismatch");
                    }
                } catch (const std::exception& failure) {
                    threadErrors[t] = failure.what();
                }
            });
        }
        for (auto& th : readers) th.join();
        for (std::size_t t = 0; t < ThreadCount; ++t) Require(threadErrors[t].empty(), threadErrors[t].c_str());
    }

    const char* swapPath = "apr_concurrent_swap.bin";
    std::error_code cleanupErr;
    std::filesystem::remove(swapPath, cleanupErr);
    try {
        {
            std::ofstream out(swapPath, std::ios::binary | std::ios::trunc);
            out << std::string(8192, 'A');
            out.close();
            Require(!out.fail(), "cannot create swap test file");
        }
        std::uint32_t swapId = 0;
        std::uint32_t failed = 0;
        Require(sceKernelAprResolveFilepathsToIds(&swapPath, 1, &swapId, &failed) == 0 && failed == 0, "cannot resolve swap test file");
        std::vector<std::uint8_t> buf(4096, 0);
        Fixture::ReadFile(swapId, buf.data(), buf.size(), 0);
        Require(std::all_of(buf.begin(), buf.end(), [](std::uint8_t b) { return b == 'A'; }), "initial swap file read mismatch");
        {
            std::ofstream out(swapPath, std::ios::binary | std::ios::trunc);
            out << std::string(2048, 'Z');
            out.close();
            Require(!out.fail(), "cannot truncate swap test file");
        }
        std::fill(buf.begin(), buf.end(), 0xCC);
        Fixture::ReadFile(swapId, buf.data(), buf.size(), 0);
        for (std::size_t i = 0; i < 2048; ++i) Require(buf[i] == 'Z', "truncated swap file content mismatch");
        for (std::size_t i = 2048; i < 4096; ++i) Require(buf[i] == 0, "truncated swap file tail not zero-filled");
        Require(std::filesystem::remove(swapPath), "cannot remove swap test file");
        Require(Fixture::ReadStatus(swapId, buf.data(), buf.size(), 0) == Enoent, "removed swap file did not fail with ENOENT");
        {
            std::ofstream out(swapPath, std::ios::binary | std::ios::trunc);
            out << std::string(4096, 'Q');
            out.close();
            Require(!out.fail(), "cannot recreate swap test file");
        }
        Fixture::ReadFile(swapId, buf.data(), buf.size(), 0);
        Require(std::all_of(buf.begin(), buf.end(), [](std::uint8_t b) { return b == 'Q'; }), "recreated swap file read mismatch");
    } catch (...) {
        std::filesystem::remove(swapPath, cleanupErr);
        throw;
    }
    std::filesystem::remove(swapPath, cleanupErr);

    const char* replacePath = "apr_replace.bin";
    const char* backupPath = "apr_replace.bak";
    std::filesystem::remove(replacePath, cleanupErr);
    std::filesystem::remove(backupPath, cleanupErr);
    try {
        {
            std::ofstream out(replacePath, std::ios::binary | std::ios::trunc);
            out << std::string(4096, 'A');
            out.close();
            Require(!out.fail(), "cannot create replace test file");
        }
        std::uint32_t replaceId = 0;
        std::uint32_t failed = 0;
        Require(sceKernelAprResolveFilepathsToIds(&replacePath, 1, &replaceId, &failed) == 0 && failed == 0, "cannot resolve replace test file");
        std::vector<std::uint8_t> buf(4096, 0);
        Fixture::ReadFile(replaceId, buf.data(), buf.size(), 0);
        Require(std::all_of(buf.begin(), buf.end(), [](std::uint8_t b) { return b == 'A'; }), "initial replace file read mismatch");
        std::filesystem::rename(replacePath, backupPath);
        {
            std::ofstream out(replacePath, std::ios::binary | std::ios::trunc);
            out << std::string(4096, 'B');
            out.close();
            Require(!out.fail(), "cannot recreate replaced test file");
        }
        std::fill(buf.begin(), buf.end(), 0xCC);
        Fixture::ReadFile(replaceId, buf.data(), buf.size(), 0);
        Require(std::all_of(buf.begin(), buf.end(), [](std::uint8_t b) { return b == 'B'; }), "replaced file still returned old linked content");
    } catch (...) {
        std::filesystem::remove(replacePath, cleanupErr);
        std::filesystem::remove(backupPath, cleanupErr);
        throw;
    }
    std::filesystem::remove(replacePath, cleanupErr);
    std::filesystem::remove(backupPath, cleanupErr);

    const std::filesystem::path dirA = "apr_dir_a";
    const std::filesystem::path dirB = "apr_dir_b";
    std::filesystem::remove_all(dirA, cleanupErr);
    std::filesystem::remove_all(dirB, cleanupErr);
    try {
        std::filesystem::create_directories(dirA);
        {
            std::ofstream out(dirA / "item.bin", std::ios::binary | std::ios::trunc);
            out << std::string(4096, 'D');
            out.close();
            Require(!out.fail(), "cannot create dir rename test file");
        }
        const std::string itemGuest = "apr_dir_a/item.bin";
        const char* itemPtr = itemGuest.c_str();
        std::uint32_t itemId = 0;
        std::uint32_t failed = 0;
        Require(sceKernelAprResolveFilepathsToIds(&itemPtr, 1, &itemId, &failed) == 0 && failed == 0, "cannot resolve dir rename test file");
        std::vector<std::uint8_t> buf(4096, 0);
        Fixture::ReadFile(itemId, buf.data(), buf.size(), 0);
        Require(std::all_of(buf.begin(), buf.end(), [](std::uint8_t b) { return b == 'D'; }), "dir rename file read mismatch");
        Require(sceKernelRename("apr_dir_a", "apr_dir_b") == 0, "directory rename after APR read failed");
        Require(std::filesystem::exists(dirB / "item.bin"), "renamed directory did not contain item.bin");
    } catch (...) {
        std::filesystem::remove_all(dirA, cleanupErr);
        std::filesystem::remove_all(dirB, cleanupErr);
        throw;
    }
    std::filesystem::remove_all(dirA, cleanupErr);
    std::filesystem::remove_all(dirB, cleanupErr);

    const std::filesystem::path appDir = std::filesystem::current_path() / "apr_app0_lru";
    std::filesystem::remove_all(appDir, cleanupErr);
    try {
        std::filesystem::create_directories(appDir);
        constexpr std::size_t fileCount = 70;
        std::vector<std::string> guestPaths;
        std::vector<const char*> pathPtrs;
        std::vector<std::uint32_t> fileIds(fileCount, 0);
        guestPaths.reserve(fileCount);
        pathPtrs.reserve(fileCount);
        for (std::size_t i = 0; i < fileCount; ++i) {
            const std::string name = "f" + std::to_string(i) + ".bin";
            std::ofstream out(appDir / name, std::ios::binary | std::ios::trunc);
            out << std::string(512, static_cast<char>(0x30 + (i % 64)));
            out.close();
            Require(!out.fail(), "cannot create /app0 LRU test file");
            guestPaths.push_back("/app0/" + name);
            pathPtrs.push_back(guestPaths.back().c_str());
        }
        AddPathAlias_nid_no_patch("/app0", appDir.string().c_str());
        std::uint32_t failed = 0;
        Require(sceKernelAprResolveFilepathsToIds(pathPtrs.data(), static_cast<std::uint32_t>(fileCount), fileIds.data(), &failed) == 0 && failed == 0,
                "cannot resolve /app0 LRU test files");
        std::array<std::uint8_t, 512> one{};
        for (std::size_t i = 0; i < fileCount; ++i) {
            one.fill(0);
            Fixture::ReadFile(fileIds[i], one.data(), one.size(), 0);
            const auto expected = static_cast<std::uint8_t>(0x30 + (i % 64));
            Require(std::all_of(one.begin(), one.end(), [expected](std::uint8_t b) { return b == expected; }),
                    "/app0 LRU read content mismatch");
        }
        one.fill(0);
        Fixture::ReadFile(fileIds[0], one.data(), one.size(), 0);
        Require(std::all_of(one.begin(), one.end(), [](std::uint8_t b) { return b == 0x30; }),
                "/app0 evicted entry re-read mismatch");
        RemovePathAlias_nid_no_patch("/app0");
        one.fill(0);
        Fixture::ReadFile(fileIds[0], one.data(), one.size(), 0);
        Require(std::all_of(one.begin(), one.end(), [](std::uint8_t b) { return b == 0x30; }),
                "/app0 post-unbind read content mismatch");
        const std::filesystem::path appDirRenamed = std::filesystem::current_path() / "apr_app0_lru_renamed";
        std::filesystem::remove_all(appDirRenamed, cleanupErr);
        std::filesystem::rename(appDir, appDirRenamed);
        std::filesystem::remove_all(appDirRenamed);
        Fixture::ReadFile(fixture.Id(), one.data(), 16, 0);
    } catch (...) {
        RemovePathAlias_nid_no_patch("/app0");
        std::uint8_t dummy[16]{};
        Fixture::ReadStatus(fixture.Id(), dummy, sizeof(dummy), 0);
        std::filesystem::remove_all(appDir, cleanupErr);
        std::filesystem::remove_all(std::filesystem::current_path() / "apr_app0_lru_renamed", cleanupErr);
        throw;
    }
    TestAliasedDirectBatch(fixture);
    TestFlexibleBatch(fixture);
    TestAliasedSharedMemoryBatch(fixture);
}

std::uint64_t NextRng(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ull;
    std::uint64_t z = state;
    z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27u)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31u);
}

void RunBenchmark(const char* targetFile, std::size_t readSize, std::size_t readsPerBuffer, std::size_t bufferCount, std::uint64_t seed, std::size_t viewBytes) {
    Require(readSize != 0 && readsPerBuffer != 0 && bufferCount != 0, "invalid APR benchmark arguments");
    const std::filesystem::path hostFile(targetFile);
    const std::filesystem::path parentDir = hostFile.has_parent_path() ? hostFile.parent_path() : std::filesystem::current_path();
    const std::string aliasName = "/apr_bench";
    AddPathAlias_nid_no_patch(aliasName.c_str(), parentDir.string().c_str());
    const std::string guestPathString = aliasName + "/" + hostFile.filename().string();
    const char* guestPath = guestPathString.c_str();
    std::uint32_t fileId = 0;
    std::uint64_t fileSize = 0;
    std::uint32_t errorIndex = 0;
    const int resolved = sceKernelAprResolveFilepathsToIdsAndFileSizes(&guestPath, 1, &fileId, &fileSize, &errorIndex);
    RemovePathAlias_nid_no_patch(aliasName.c_str());
    Require(resolved == 0, "APR bench cannot resolve target file");
    Require(fileSize >= readSize, "APR bench target file is smaller than readSize");

    const std::size_t alignedStride = ((readSize + 4095u) / 4096u) * 4096u;
    const std::size_t stripe = std::max(alignedStride, viewBytes / readsPerBuffer / 4096u * 4096u);
    const std::size_t mapBytes = ((readsPerBuffer * stripe + 0x3FFFull) / 0x4000ull) * 0x4000ull;
    const AllocatedDirectBuffer dest(mapBytes);
    std::memset(dest.Data(), 0, mapBytes);

    const std::uint64_t pageCount = (fileSize - readSize) / 4096ull + 1ull;
    const std::uint64_t placements = (stripe - alignedStride) / 4096u + 1u;
    std::uint64_t rng = seed;
    std::vector<std::vector<std::uint8_t>> commandStorage(bufferCount);
    std::vector<std::vector<std::uint8_t*>> slots(bufferCount);
    std::vector<Apr::CommandBufferObject> commandBuffers(bufferCount);
    for (std::size_t b = 0; b < bufferCount; ++b) {
        auto& cmds = commandStorage[b];
        cmds.reserve(readsPerBuffer * sizeof(Apr::ReadFileCommand));
        for (std::size_t r = 0; r < readsPerBuffer; ++r) {
            const std::uint64_t offset = (NextRng(rng) % pageCount) * 4096ull;
            std::uint8_t* slot = dest.Data() + r * stripe + (placements > 1 ? NextRng(rng) % placements * 4096u : 0u);
            slots[b].push_back(slot);
            Append(cmds, Apr::ReadFileCommand{{Apr::Opcode::ReadFile, sizeof(Apr::ReadFileCommand)}, fileId, 0, reinterpret_cast<std::uint64_t>(slot), readSize, offset});
        }
        const auto cmdBytes = static_cast<std::uint32_t>(cmds.size());
        commandBuffers[b] = Apr::CommandBufferObject{Apr::BufferType::Generic, 0, cmdBytes, static_cast<std::uint32_t>(readsPerBuffer), cmdBytes, cmds.data()};
    }

#ifdef _WIN32
    std::uint64_t queries = 0;
    const auto queryStart = std::chrono::steady_clock::now();
    for (const auto& buffer : slots) {
        for (const auto* slot : buffer) {
            const auto end = reinterpret_cast<std::uintptr_t>(slot) + readSize;
            for (auto current = reinterpret_cast<std::uintptr_t>(slot); current < end; ++queries) {
                MEMORY_BASIC_INFORMATION memory{};
                Require(VirtualQuery(reinterpret_cast<const void*>(current), &memory, sizeof(memory)) == sizeof(memory), "APR bench cannot query a destination");
                current = reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize;
            }
        }
    }
    const auto queryNs = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - queryStart).count();
#endif

    std::uint64_t digest = 14695981039346656037ull;
    std::uint64_t totalNs = 0;
    for (std::size_t b = 0; b < bufferCount; ++b) {
        std::uint32_t id = 0;
        const auto t0 = std::chrono::steady_clock::now();
        Require(sceKernelAprSubmitCommandBufferAndGetId(&commandBuffers[b], 0, &id) == 0 && id != 0, "APR bench submit failed");
        Require(sceKernelAprWaitCommandBuffer(id) == 0, "APR bench read failed");
        const auto t1 = std::chrono::steady_clock::now();
        totalNs += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
        for (const auto* slot : slots[b]) {
            for (std::size_t i = 0; i < readSize; ++i) {
                digest ^= slot[i];
                digest *= 1099511628211ull;
            }
        }
    }

    const double elapsedSec = totalNs > 0 ? static_cast<double>(totalNs) / 1e9 : 1e-9;
    const std::uint64_t totalReads = static_cast<std::uint64_t>(bufferCount) * readsPerBuffer;
    const double totalMb = static_cast<double>(totalReads * readSize) / (1024.0 * 1024.0);
    std::printf("APR bench: readSize=%zu readsPerBuffer=%zu buffers=%zu viewBytes=%zu totalReads=%llu elapsedMs=%.2f readsPerSec=%.1f mbPerSec=%.2f digest=0x%016llx\n",
        readSize, readsPerBuffer, bufferCount, mapBytes,
        static_cast<unsigned long long>(totalReads),
        elapsedSec * 1000.0,
        static_cast<double>(totalReads) / elapsedSec,
        totalMb / elapsedSec,
        static_cast<unsigned long long>(digest));
#ifdef _WIN32
    std::printf("APR bench destination queries: queries=%llu queryMs=%.2f queryUsPerRead=%.2f\n",
        static_cast<unsigned long long>(queries),
        static_cast<double>(queryNs) / 1e6,
        static_cast<double>(queryNs) / 1e3 / static_cast<double>(totalReads));
#endif
}

}

int main(int argc, char** argv) {
    try {
        if ((argc == 7 || argc == 8) && std::string(argv[1]) == "bench") {
            RunBenchmark(argv[2], std::stoull(argv[3]), std::stoull(argv[4]), std::stoull(argv[5]), std::stoull(argv[6]), argc == 8 ? std::stoull(argv[7]) << 20u : 0u);
            return 0;
        }
        Require(argc == 2, "expected host, direct, eof, errors, streams, resolve, fault or stack");
        const Fixture fixture;
        const std::string mode = argv[1];
        if (mode == "host") {
            std::vector<std::uint8_t> storage(MappingBytes, 0xCC);
            TestRead(fixture, storage.data());
        } else if (mode == "direct") {
            const DirectBuffer storage;
            TestRead(fixture, storage.Data());
        } else if (mode == "eof") {
            TestEof(fixture);
        } else if (mode == "queries") {
            TestQueries();
        } else if (mode == "errors") {
            TestErrors(fixture);
        } else if (mode == "streams") {
            TestStreams(fixture);
        } else if (mode == "resolve") {
            TestResolve("");
            AddPathAlias_nid_no_patch("/app0", std::filesystem::current_path().string().c_str());
            TestResolve("/app0");
            TestResolveChanged("/app0/..\\apr_changed/save.bin");
            RemovePathAlias_nid_no_patch("/app0");
            TestResolveChanged("/apr_changed/save.bin");
        } else if (mode == "priorities") {
            TestPriorities();
        } else if (mode == "order") {
            TestSubmitOrder();
            TestAliasedDirectBatch(fixture);
            TestFlexibleBatch(fixture);
            TestAliasedSharedMemoryBatch(fixture);
        } else if (mode == "completion_store") {
            TestCompletionStore();
        } else if (mode == "concurrent") {
            TestConcurrentBatch(fixture);
        } else if (mode == "native") {
            TestNativeReadFailures(fixture);
            TestNativeReads();
            TestCompactWriteAddress();
#ifdef _WIN32
        } else if (mode == "fault") {
            const FaultBuffer storage;
            TestRead(fixture, storage.Data());
            Require(committedPages > 2, "APR did not exercise demand-committed destination pages");
        } else if (mode == "stack") {
            TestSmallStack(fixture);
        } else if (mode == "guard") {
            TestGuardPage(fixture);
        } else if (mode == "armed") {
            TestArmedPage(fixture);
        } else if (mode == "remapped") {
            TestRemappedTarget();
        } else if (mode == "longeof") {
            TestLongEof();
#endif
        } else {
            throw std::runtime_error("unknown APR read case");
        }
        std::puts("APR synthetic read checks passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
