#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestDirectory.hpp"
#include "prx/libc/include/RenameDot.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool value) { if (!value) std::abort(); }

static const char* UnreadablePage() {
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS);
    Require(page != nullptr);
#else
    void* page = mmap(nullptr, static_cast<std::size_t>(sysconf(_SC_PAGESIZE)), PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED);
#endif
    return static_cast<const char*>(page);
}
static std::map<std::string, std::uint32_t> ReadFileNumbers(void* directory) {
    std::map<std::string, std::uint32_t> numbers;
    rewinddir_nid_postfix(directory);

    while (auto* entry = readdir_nid_postfix(directory)) {
        Require(entry->fileNumber != 0);
        numbers[entry->name] = entry->fileNumber;
    }
    return numbers;
}
static std::uint32_t FileNumber(const std::filesystem::path& path) {
    FileStat status{};
    Require(lstat_nid_postfix(path.string().c_str(), &status) == 0);
    return static_cast<std::uint32_t>(status.st_ino);
}
static bool CreateLinks(const std::filesystem::path& root) {
#ifdef _WIN32
    if (CreateSymbolicLinkW((root / "file-link").c_str(), L"sample.txt", SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) == 0) {
        Require(GetLastError() == ERROR_PRIVILEGE_NOT_HELD);
        std::fprintf(stderr, "Windows readdir link checks skipped: creating symbolic links needs Developer Mode or administrator rights\n");
        return false;
    }
    Require(CreateSymbolicLinkW((root / "directory-link").c_str(), L"subdirectory",
        SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0);
#else
    std::filesystem::create_symlink("sample.txt", root / "file-link");
    std::filesystem::create_directory_symlink("subdirectory", root / "directory-link");
#endif
    return true;
}
static int g_descriptorBatch = 0;

static std::uint16_t WriteDescriptorRecord(char* destination, std::uint32_t fileNumber, std::uint8_t type, const char* name) {
    const std::size_t nameLength = std::strlen(name);
    const std::uint16_t recordLength = static_cast<std::uint16_t>(8 + ((nameLength + 1 + 3) & ~std::size_t{3}));
    GuestDirectoryEntry entry{};
    entry.fileNumber = fileNumber;
    entry.recordLength = recordLength;
    entry.type = type;
    entry.nameLength = static_cast<std::uint8_t>(nameLength);
    std::memcpy(entry.name, name, nameLength + 1);
    std::memcpy(destination, &entry, recordLength);
    return recordLength;
}

static int APS5_VABI TestReadDescriptor(int descriptor, char* buffer, int size) {
    if (descriptor == 1) {
        if (g_descriptorBatch == 0) {
            ++g_descriptorBatch;
            int offset = WriteDescriptorRecord(buffer, 0, 8, "deleted-one");
            offset += WriteDescriptorRecord(buffer + offset, 0, 4, "deleted-two");
            return offset;
        }
        if (g_descriptorBatch == 1) {
            ++g_descriptorBatch;
            return WriteDescriptorRecord(buffer, 77, 8, "after-deleted");
        }
        return 0;
    }
    if (descriptor == 2) {
        Require(size == static_cast<int>(sizeof(GuestDirectoryEntry)));
        const std::string paddedName(251, 'p');
        const int offset = WriteDescriptorRecord(buffer, 1, 8, paddedName.c_str());
        Require(offset == size - 4);
        std::memset(buffer + offset, 0x5a, 4);
        return size;
    }
    return 0;
}

static std::int64_t APS5_VABI TestSeekDescriptor(int descriptor, std::int64_t offset, int whence) {
    if (descriptor == 1 && whence == 0 && offset == 0) {
        g_descriptorBatch = 0;
        return 0;
    }
    if (descriptor == 2 && whence == 0 && offset == 0) return 0;
    if (descriptor == 3 && whence == 1 && offset == 0) {
        *__error_nid_postfix() = 9;
        return -1;
    }
    return 0;
}

int main() {
    const auto root = std::filesystem::path("anyps5-directory-test-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directory(root));
    Require(std::filesystem::create_directory(root / "subdirectory"));
    { std::ofstream file(root / "sample.txt"); file << "test"; }
    const bool links = CreateLinks(root);
    std::vector<const char*> numbered{"sample.txt", "subdirectory"};
    if (links) numbered.insert(numbered.end(), {"file-link", "directory-link"});
    void* directory = opendir_nid_postfix(root.string().c_str());
    Require(directory != nullptr);
    std::map<std::string, int> entries;
    std::map<std::string, std::uint32_t> fileNumbers;
    *__error_nid_postfix() = 13;
    while (auto* entry = readdir_nid_postfix(directory)) {
        Require(entry->nameLength == std::strlen(entry->name));
        Require(entry->recordLength == 8 + ((entry->nameLength + 4) & ~3));
        Require(entry->recordLength <= sizeof(*entry));
        entries[entry->name] = entry->type;
        Require(entry->fileNumber != 0);
        fileNumbers[entry->name] = entry->fileNumber;
    }
    Require(*__error_nid_postfix() == 13); // EOF preserves errno.
    for (const char* name : numbered) Require(fileNumbers.at(name) == FileNumber(root / name));
    if (links) Require(fileNumbers.at("file-link") != fileNumbers.at("sample.txt"));
    { std::ofstream file(root / "created.txt"); file << "new"; }
    auto changed = ReadFileNumbers(directory);
    Require(changed.at("created.txt") == FileNumber(root / "created.txt"));
    Require(changed.at("sample.txt") == fileNumbers.at("sample.txt"));
    Require(std::filesystem::remove(root / "created.txt"));
    changed = ReadFileNumbers(directory);
    Require(changed.count("created.txt") == 0 && changed == fileNumbers);
#ifdef _WIN32
    const HANDLE pending = CreateFileW((root / "pending.txt").c_str(), GENERIC_WRITE | DELETE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, CREATE_NEW, 0, nullptr);
    Require(pending != INVALID_HANDLE_VALUE);
    FILE_DISPOSITION_INFO disposition{TRUE};
    Require(SetFileInformationByHandle(pending, FileDispositionInfo, &disposition, sizeof(disposition)) != 0);
    FileStat pendingStatus{};
    Require(lstat_nid_postfix((root / "pending.txt").string().c_str(), &pendingStatus) == -1);
    changed = ReadFileNumbers(directory);
    Require(changed.count("pending.txt") == 1 && changed.at("sample.txt") == fileNumbers.at("sample.txt"));
    Require(CloseHandle(pending) != 0);
    Require(ReadFileNumbers(directory) == fileNumbers);
#endif
    Require(entries.at("sample.txt") == 8);
    Require(entries.at("subdirectory") == 4);
    Require(entries.at(".") == 4 && entries.at("..") == 4);
    rewinddir_nid_postfix(directory);

    std::size_t count = 0;
    while (readdir_nid_postfix(directory)) ++count;
    Require(count == entries.size());
    rewinddir_nid_postfix(directory);

    std::map<std::string, int> copies;
    GuestDirectoryEntry buffer;
    GuestDirectoryEntry* result = nullptr;
    *__error_nid_postfix() = 13;
    for (;;) {
        std::memset(&buffer, 0x7f, sizeof(buffer));
        Require(readdir_r_nid_postfix(directory, &buffer, &result) == 0);
        if (!result) break;
        Require(result == &buffer);
        Require(buffer.nameLength == std::strlen(buffer.name));
        Require(buffer.recordLength == 8 + ((buffer.nameLength + 4) & ~3));
        for (std::size_t i = buffer.recordLength; i < sizeof(buffer); ++i)
            Require(reinterpret_cast<const unsigned char*>(&buffer)[i] == 0x7f);
        copies[buffer.name] = buffer.type;
    }
    Require(copies == entries);
    Require(*__error_nid_postfix() == 13);
    result = &buffer;
    Require(readdir_r_nid_postfix(directory, &buffer, &result) == 0 && result == nullptr);
    rewinddir_nid_postfix(directory);

    *__error_nid_postfix() = 13;
    auto* first = readdir_nid_postfix(directory);
    Require(first != nullptr);
    const std::string firstName = first->name;
    Require(readdir_r_nid_postfix(directory, &buffer, &result) == 0 && result == &buffer);
    Require(firstName != buffer.name && entries.count(buffer.name) == 1);
    result = &buffer;
    Require(readdir_r_nid_postfix(nullptr, &buffer, &result) == 9);
    Require(result == &buffer && *__error_nid_postfix() == 13);
    bool nullEntryThrows = false;
    try {
        readdir_r_nid_postfix(directory, nullptr, &result);

    } catch (const std::invalid_argument&) {
        nullEntryThrows = true;
    }
    Require(nullEntryThrows);
    bool nullResultThrows = false;
    try {
        readdir_r_nid_postfix(directory, &buffer, nullptr);

    } catch (const std::invalid_argument&) {
        nullResultThrows = true;
    }
    Require(nullResultThrows);
    for (const char* unusable : {reinterpret_cast<const char*>(0x10), UnreadablePage()}) {
        rewinddir_nid_postfix(directory);
        GuestDirectoryEntry entry{};
        *__error_nid_postfix() = 13;
        Require(readdir_r_nid_postfix(directory, reinterpret_cast<GuestDirectoryEntry*>(const_cast<char*>(unusable)), &result) == 14);
        Require(*__error_nid_postfix() == 13);
        rewinddir_nid_postfix(directory);
        *__error_nid_postfix() = 13;
        Require(readdir_r_nid_postfix(directory, &entry, reinterpret_cast<GuestDirectoryEntry**>(const_cast<char*>(unusable))) == 14);
        Require(*__error_nid_postfix() == 13);
    }
    rewinddir_nid_postfix(directory);

    Require(readdir_nid_postfix(directory) != nullptr);
    const std::int64_t second = telldir_nid_postfix(directory);
    Require(second != -1);
    auto* entryAfterTell = readdir_nid_postfix(directory);
    Require(entryAfterTell != nullptr);
    const std::string secondName = entryAfterTell->name;
    while (readdir_nid_postfix(directory)) {}
    seekdir_nid_postfix(directory, second);

    auto* entryAfterSeek = readdir_nid_postfix(directory);
    Require(entryAfterSeek != nullptr && secondName == entryAfterSeek->name);
    Require(entryAfterSeek->fileNumber == fileNumbers.at(secondName));
    *__error_nid_postfix() = 0;
    Require(telldir_nid_postfix(nullptr) == -1 && *__error_nid_postfix() == 9);
    *__error_nid_postfix() = 0;
    seekdir_nid_postfix(nullptr, second);

    Require(*__error_nid_postfix() == 9);
    Require(closedir_nid_postfix(directory) == 0);
    for (void* badHandle : {static_cast<void*>(const_cast<char*>(UnreadablePage())), directory}) {
        *__error_nid_postfix() = 0;
        Require(readdir_nid_postfix(badHandle) == nullptr && *__error_nid_postfix() == 9);
        *__error_nid_postfix() = 13;
        Require(readdir_r_nid_postfix(badHandle, &buffer, &result) == 9 && *__error_nid_postfix() == 13);
        *__error_nid_postfix() = 0;
        Require(closedir_nid_postfix(badHandle) == -1 && *__error_nid_postfix() == 9);
        *__error_nid_postfix() = 0;
        rewinddir_nid_postfix(badHandle);
        Require(*__error_nid_postfix() == 9);
        *__error_nid_postfix() = 0;
        Require(telldir_nid_postfix(badHandle) == -1 && *__error_nid_postfix() == 9);
        *__error_nid_postfix() = 0;
        seekdir_nid_postfix(badHandle, 0);
        Require(*__error_nid_postfix() == 9);
    }
    {
        const auto requireInvalidArg = [](auto&& action) {
            bool threw = false;
            try {
                action();
            } catch (const std::invalid_argument&) {
                threw = true;
            }
            Require(threw);
        };
        GuestDirectoryEntry validEntry{};
        std::strcpy(validEntry.name, "alpha");
        const GuestDirectoryEntry* validPtr = &validEntry;
        const GuestDirectoryEntry* badEntryPtr = reinterpret_cast<const GuestDirectoryEntry*>(UnreadablePage());
        const GuestDirectoryEntry* nullEntryPtr = nullptr;
        const auto* badOuter = reinterpret_cast<const GuestDirectoryEntry* const*>(UnreadablePage());
        requireInvalidArg([&] { alphasort_nid_postfix(nullptr, &validPtr); });
        requireInvalidArg([&] { alphasort_nid_postfix(&validPtr, nullptr); });
        requireInvalidArg([&] { alphasort_nid_postfix(badOuter, &validPtr); });
        requireInvalidArg([&] { alphasort_nid_postfix(&validPtr, badOuter); });
        requireInvalidArg([&] { alphasort_nid_postfix(&badEntryPtr, &validPtr); });
        requireInvalidArg([&] { alphasort_nid_postfix(&validPtr, &badEntryPtr); });
        requireInvalidArg([&] { alphasort_nid_postfix(&nullEntryPtr, &validPtr); });
        requireInvalidArg([&] { alphasort_nid_postfix(&validPtr, &nullEntryPtr); });
    }
    {
        g_descriptorBatch = 0;
        void* skippedBatchDir = OpenDescriptorDirectory_nid_no_patch("", 1, nullptr, 0, TestReadDescriptor, TestSeekDescriptor);
        Require(skippedBatchDir != nullptr);
        *__error_nid_postfix() = 13;
        auto* afterDeleted = readdir_nid_postfix(skippedBatchDir);
        Require(afterDeleted != nullptr && afterDeleted->fileNumber == 77 && std::strcmp(afterDeleted->name, "after-deleted") == 0);
        Require(*__error_nid_postfix() == 13);
        Require(readdir_nid_postfix(skippedBatchDir) == nullptr && *__error_nid_postfix() == 13);
        rewinddir_nid_postfix(skippedBatchDir);
        GuestDirectoryEntry descEntry{};
        GuestDirectoryEntry* descResult = nullptr;
        *__error_nid_postfix() = 13;
        Require(readdir_r_nid_postfix(skippedBatchDir, &descEntry, &descResult) == 0);
        Require(descResult == &descEntry && descEntry.fileNumber == 77 && std::strcmp(descEntry.name, "after-deleted") == 0);
        Require(*__error_nid_postfix() == 13);
        Require(readdir_r_nid_postfix(skippedBatchDir, &descEntry, &descResult) == 0 && descResult == nullptr && *__error_nid_postfix() == 13);
        Require(closedir_nid_postfix(skippedBatchDir) == 0);

        void* shortRecordDir = OpenDescriptorDirectory_nid_no_patch("", 2, nullptr, 0, TestReadDescriptor, TestSeekDescriptor);
        Require(shortRecordDir != nullptr);
        GuestDirectoryEntry shortEntry{};
        GuestDirectoryEntry* shortResult = &shortEntry;
        *__error_nid_postfix() = 13;
        Require(readdir_r_nid_postfix(shortRecordDir, &shortEntry, &shortResult) == 5);
        Require(shortResult == &shortEntry && *__error_nid_postfix() == 5);
        rewinddir_nid_postfix(shortRecordDir);
        *__error_nid_postfix() = 13;
        Require(readdir_nid_postfix(shortRecordDir) == nullptr && *__error_nid_postfix() == 5);
        Require(closedir_nid_postfix(shortRecordDir) == 0);

        void* seekErrorDir = OpenDescriptorDirectory_nid_no_patch("", 3, nullptr, 0, TestReadDescriptor, TestSeekDescriptor);
        Require(seekErrorDir != nullptr);
        *__error_nid_postfix() = 0;
        Require(telldir_nid_postfix(seekErrorDir) == -1 && *__error_nid_postfix() == 9);
        Require(closedir_nid_postfix(seekErrorDir) == 0);
    }
    for (int round = 0; round < 32; ++round) {
        void* concurrent = opendir_nid_postfix(root.string().c_str());
        Require(concurrent != nullptr);
        std::atomic<bool> ready{false};
        std::thread reader([&] {
            ready.store(true, std::memory_order_release);
            GuestDirectoryEntry localEntry{};
            GuestDirectoryEntry* localResult = nullptr;
            for (int iter = 0; iter < 64; ++iter) {
                const int rc = readdir_r_nid_postfix(concurrent, &localEntry, &localResult);
                if (rc == 9) break;
                rewinddir_nid_postfix(concurrent);
                (void)telldir_nid_postfix(concurrent);
                seekdir_nid_postfix(concurrent, 0);
            }
        });
        while (!ready.load(std::memory_order_acquire)) {}
        Require(closedir_nid_postfix(concurrent) == 0);
        reader.join();
    }
    Require(opendir_nid_postfix((root / "missing").string().c_str()) == nullptr);
    Require(*__error_nid_postfix() == 2);
    const auto symlinkLoop = root / "symlink-loop";
#ifdef _WIN32
    if (links) {
        Require(CreateSymbolicLinkW(symlinkLoop.c_str(), L"symlink-loop", SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0);
        Require(opendir_nid_postfix(symlinkLoop.string().c_str()) == nullptr);
        Require(*__error_nid_postfix() == 62);
        Require(DeleteFileW(symlinkLoop.c_str()) != 0);
        const auto directoryLoop = root / "directory-loop";
        Require(CreateSymbolicLinkW(directoryLoop.c_str(), L"directory-loop", SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0);
        Require(opendir_nid_postfix(directoryLoop.string().c_str()) == nullptr);
        Require(*__error_nid_postfix() == 62);
        Require(RemoveDirectoryW(directoryLoop.c_str()) != 0);
    }
#else
    std::filesystem::create_symlink("symlink-loop", symlinkLoop);
    Require(opendir_nid_postfix(symlinkLoop.string().c_str()) == nullptr);
    Require(*__error_nid_postfix() == 62);
    Require(std::filesystem::remove(symlinkLoop));
#endif
    Require(opendir_nid_postfix((root / "sample.txt").string().c_str()) == nullptr);
    Require(*__error_nid_postfix() == 20);
    Require(opendir_nid_postfix("") == nullptr && *__error_nid_postfix() == 2);
    Require(closedir_nid_postfix(nullptr) == -1 && *__error_nid_postfix() == 9);
    *__error_nid_postfix() = 0;
    Require(opendir_nid_postfix(nullptr) == nullptr && *__error_nid_postfix() == 14);
    *__error_nid_postfix() = 0;
    Require(chdir_nid_postfix(nullptr) == -1 && *__error_nid_postfix() == 14);
    for (const char* unusable : {reinterpret_cast<const char*>(0x10), UnreadablePage()}) {
        *__error_nid_postfix() = 0;
        Require(opendir_nid_postfix(unusable) == nullptr && *__error_nid_postfix() == 14);
        *__error_nid_postfix() = 0;
        Require(chdir_nid_postfix(unusable) == -1 && *__error_nid_postfix() == 14);
    }
    const std::string tooLong(1024, 'a');
    *__error_nid_postfix() = 0;
    Require(opendir_nid_postfix(tooLong.c_str()) == nullptr && *__error_nid_postfix() == 63);
    *__error_nid_postfix() = 0;
    Require(chdir_nid_postfix(tooLong.c_str()) == -1 && *__error_nid_postfix() == 63);
    *__error_nid_postfix() = 0;
    Require(readdir_nid_postfix(nullptr) == nullptr && *__error_nid_postfix() == 9);
    *__error_nid_postfix() = 0;
    rewinddir_nid_postfix(nullptr);
    Require(*__error_nid_postfix() == 9);
    const std::u8string folder = u8"セーブ";
    const std::u8string file = u8"été.txt";
    Require(std::filesystem::create_directory(root / std::filesystem::path(folder)));
    { std::ofstream stream(root / std::filesystem::path(folder) / std::filesystem::path(file)); stream << "x"; }
    const std::string guestFolder = root.string() + "/" + std::string(folder.begin(), folder.end());
    void* unicode = opendir_nid_postfix(guestFolder.c_str());
    Require(unicode != nullptr);
    std::map<std::string, int> names;
    while (auto* entry = readdir_nid_postfix(unicode)) {
        Require(entry->nameLength == std::strlen(entry->name));
        names[entry->name] = entry->type;
    }
    Require(names.at(std::string(file.begin(), file.end())) == 8 && names.size() == 3);
    Require(closedir_nid_postfix(unicode) == 0);
    const std::string nonDirDot = (root / "sample.txt").string() + "/sub/.";
    const std::string nonDirDotDot = (root / "sample.txt").string() + "/sub/..";
    const std::string movedTarget = (root / "moved").string();
    *__error_nid_postfix() = 0;
    Require(rename_nid_postfix(nonDirDot.c_str(), movedTarget.c_str()) == -1 && *__error_nid_postfix() == 20);
    *__error_nid_postfix() = 0;
    Require(rename_nid_postfix(nonDirDotDot.c_str(), movedTarget.c_str()) == -1 && *__error_nid_postfix() == 20);
    Require(sceKernelRename(nonDirDot.c_str(), movedTarget.c_str()) == static_cast<int>(0x80020014u));
    Require(sceKernelRename(nonDirDotDot.c_str(), movedTarget.c_str()) == static_cast<int>(0x80020014u));
    Require(TrimTrailingSeparators_nid_no_patch("/") == "/");
    Require(TrimTrailingSeparators_nid_no_patch("a/b///") == "a/b");
#ifdef _WIN32
    Require(TrimTrailingSeparators_nid_no_patch("C:/") == "C:/");
    Require(TrimTrailingSeparators_nid_no_patch("C:/sub///") == "C:/sub");
    const std::string utf8UncPath("//\xC3\xA9/sub///");
    Require(TrimTrailingSeparators_nid_no_patch(utf8UncPath) == "//\xC3\xA9/sub");
#endif
    std::filesystem::remove_all(root / std::filesystem::path(folder));
    if (links) {
        std::filesystem::remove(root / "file-link");
        std::filesystem::remove(root / "directory-link");
    }
    std::filesystem::remove(root / "sample.txt");
    std::filesystem::remove(root / "subdirectory");
    std::filesystem::remove(root);
}
