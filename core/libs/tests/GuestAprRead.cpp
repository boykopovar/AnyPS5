#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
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

void TestResolve() {
    const std::filesystem::path directory = "apr_resolve";
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    std::filesystem::create_directories(directory / "sub");
    WriteBytes(directory / "a.bin", 3);
    WriteBytes(directory / "B.bin", 5);
    WriteBytes(directory / "sub" / "c.bin", 7);
    std::array<const char*, 3> paths{"/apr_resolve/a.bin", "/apr_resolve/b.BIN", "/apr_resolve/sub/c.bin"};
    std::array<std::uint32_t, 3> ids{};
    std::array<std::uint64_t, 3> sizes{};
    std::uint32_t failed = 0;
    std::uint32_t again = 0;
    std::uint64_t size = 0;
    Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(paths.data(), 3, ids.data(), sizes.data(), &failed) == 0, "APR did not resolve absolute paths");
    Require(sizes == std::array<std::uint64_t, 3>{3, 5, 7}, "APR resolved wrong file sizes");
    Require(ids[0] != ids[1] && ids[1] != ids[2] && ids[0] != ids[2], "APR gave two files the same id");
    for (std::size_t index = 0; index < ids.size(); ++index) CheckResolved(ids[index], sizes[index]);
    const std::string longName = "/apr_resolve/" + std::string(256, 'n');
    const char* tooLong = longName.c_str();
    failed = 7;
    Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(&tooLong, 1, &again, &size, &failed) == -1 && failed == 0 && size == 0, "APR resolved a name longer than the guest limit");
    Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(paths.data(), 1, &again, &size, &failed) == 0 && again == ids[0] && size == 3, "APR resolved a path again to another id");
    WriteBytes(directory / "d.bin", 11);
    const char* created = "/apr_resolve/d.bin";
    Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(&created, 1, &again, &size, &failed) == 0 && size == 11, "APR did not resolve a file created after its directory was listed");
    std::array<const char*, 2> missing{"/apr_resolve/a.bin", "/apr_resolve/none.bin"};
    std::array<std::uint32_t, 2> missingIds{};
    std::array<std::uint64_t, 2> missingSizes{};
    failed = 0;
    Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(missing.data(), 2, missingIds.data(), missingSizes.data(), &failed) == -1 && failed == 1 && missingSizes[1] == 0, "APR resolved a missing file");
    std::filesystem::create_directories(directory / "case");
    WriteBytes(directory / "case" / "E.bin", 13);
    WriteBytes(directory / "case" / "e.bin", 17);
    if (std::distance(std::filesystem::directory_iterator(directory / "case"), std::filesystem::directory_iterator()) == 2) {
        std::array<const char*, 2> cased{"/apr_resolve/case/E.bin", "/apr_resolve/case/e.bin"};
        std::array<std::uint32_t, 2> casedIds{};
        std::array<std::uint64_t, 2> casedSizes{};
        Require(sceKernelAprResolveFilepathsToIdsAndFileSizes(cased.data(), 2, casedIds.data(), casedSizes.data(), &failed) == 0 && casedSizes == std::array<std::uint64_t, 2>{13, 17}, "APR mixed up two names that differ only in case");
        CheckResolved(casedIds[0], 13);
        CheckResolved(casedIds[1], 17);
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
void TestLongEof() {
    constexpr std::size_t payloadBytes = 100;
    std::vector<std::filesystem::path> directories{std::filesystem::current_path() / "apr_long"};
    while (directories.back().native().size() < MAX_PATH + 16) directories.push_back(directories.back() / std::wstring(40, L'a'));
    const auto extended = [](const std::filesystem::path& path) { return L"\\\\?\\" + path.wstring(); };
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
    DeleteFileW(extended(file).c_str());
    for (auto it = directories.rbegin(); it != directories.rend(); ++it) RemoveDirectoryW(extended(*it).c_str());
    Require(wrote, "cannot write the long path file");
    Require(resolved, "cannot resolve the long path APR file");
    Require(error.empty(), "APR read of the long path file failed");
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
    const auto bytes = static_cast<std::uint32_t>(memory.size() - 1);
    const Apr::CommandBufferObject buffer{Apr::BufferType::Generic, 0, bytes, 7, bytes, memory.data() + 1};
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
    Require((address >> 40u) == 0u, "APR compact write-address test needs a target below 2^40");
    const auto marker = [address](std::uint32_t code, std::uint32_t value) {
        return code | (value << 12u) | (static_cast<std::uint32_t>((address >> 32u) & 0xffu) << 16u);
    };
    const auto submit = [target](const void* data, std::size_t bytes, std::uint32_t value, const char* why) {
        std::atomic_ref<std::uint64_t>(*target).store(0xCCCCCCCCCCCCCCCCull, std::memory_order_release);
        alignas(8) std::array<std::uint8_t, 16> memory{};
        std::memcpy(memory.data(), data, bytes);
        const auto size = static_cast<std::uint32_t>(bytes);
        const Apr::CommandBufferObject buffer{Apr::BufferType::Generic, 0, size, 1, size, memory.data()};
        Require(sceKernelAprSubmitCommandBuffer(&buffer, 0) == 0, why);
        Require(LoadValue(target) == value, why);
    };
    for (const std::uint32_t value : {std::uint32_t{0}, std::uint32_t{4}, std::uint32_t{15}}) {
        const std::array<std::uint32_t, 3> wide{marker(0x205u, value), static_cast<std::uint32_t>(address), 0u};
        submit(wide.data(), sizeof(wide), value, "APR 12-byte compact write-address wrote the wrong value or none at all");
        const std::array<std::uint32_t, 2> narrow{marker(0x105u, value), static_cast<std::uint32_t>(address)};
        submit(narrow.data(), sizeof(narrow), value, "APR 8-byte compact write-address wrote the wrong value or none at all");
    }
    const std::array<std::uint32_t, 3> framed{0x2002u, marker(0x105u, 7u), static_cast<std::uint32_t>(address)};
    submit(framed.data(), sizeof(framed), 7u, "APR did not consume the 4-byte framing record before the write");
    const std::array<std::uint32_t, 3> fenced{marker(0x105u, 3u), static_cast<std::uint32_t>(address), 0x1006u};
    submit(fenced.data(), sizeof(fenced), 3u, "APR did not consume the trailing 4-byte fence record after the write");
    const auto reject = [](const void* data, std::size_t bytes, const char* why) {
        alignas(8) std::array<std::uint8_t, 16> memory{};
        std::memcpy(memory.data(), data, bytes);
        const auto size = static_cast<std::uint32_t>(bytes);
        const Apr::CommandBufferObject buffer{Apr::BufferType::Generic, 0, size, 1, size, memory.data()};
        bool rejected = false;
        try {
            sceKernelAprSubmitCommandBuffer(&buffer, 0);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        Require(rejected, why);
    };
    const std::array<std::uint32_t, 2> shortWide{marker(0x205u, 1u), static_cast<std::uint32_t>(address)};
    reject(shortWide.data(), sizeof(shortWide), "APR accepted a truncated 12-byte compact write-address command");
    const std::array<std::uint32_t, 1> shortNarrow{marker(0x105u, 1u)};
    reject(shortNarrow.data(), sizeof(shortNarrow), "APR accepted a truncated 8-byte compact write-address command");
    std::atomic_ref<std::uint64_t>(*target).store(0xCCCCCCCCCCCCCCCCull, std::memory_order_release);
    const Apr::WriteAddressCommand full = WriteValue(target, 9u);
    alignas(8) std::array<std::uint8_t, sizeof(full)> fullMemory{};
    std::memcpy(fullMemory.data(), &full, sizeof(full));
    const Apr::CommandBufferObject fullBuffer{Apr::BufferType::Generic, 0, sizeof(full), 1, sizeof(full), fullMemory.data()};
    Require(sceKernelAprSubmitCommandBuffer(&fullBuffer, 0) == 0 && LoadValue(target) == 9u, "APR consumed a full WriteAddress command (opcode 2) as a compact framing record");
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
#endif

}

int main(int argc, char** argv) {
    try {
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
            TestResolve();
        } else if (mode == "priorities") {
            TestPriorities();
        } else if (mode == "order") {
            TestSubmitOrder();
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
