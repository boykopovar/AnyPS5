#include "prx/libc/include/Api.hpp"
#include "prx/libSceSaveData/include/Api.hpp"
#include "prx/libSceSaveData.native/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "SceTypes.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <system_error>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int SaveDataErrorParameter = -2137063424;
constexpr int SaveDataErrorNotInitialized = -2137063423;
constexpr int SaveDataErrorBusy = -2137063421;
constexpr int SaveDataErrorNotFound = -2137063416;

int failures = 0;

void Check(bool condition, const std::string& what) {
    if (condition) return;
    std::fprintf(stderr, "savedata delete check failed: %s\n", what.c_str());
    ++failures;
}

int Delete(const char* data, std::size_t size) {
    SceSaveDataDirName name{};
    std::memcpy(name.data, data, size);
    SaveDataDelete del{};
    del.dir_name = &name;
    return sceSaveDataDelete(&del);
}

int DeleteUnterminatedBeforeGuardPage() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t page = info.dwPageSize;
    auto* pages = static_cast<char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    DWORD previous = 0;
    if (pages == nullptr || VirtualProtect(pages + page, page, PAGE_NOACCESS, &previous) == 0) {
        Check(false, "the guard page is mapped");
        return 0;
    }
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    const std::size_t page = pageSize > 0 ? static_cast<std::size_t>(pageSize) : 0;
    void* mapping = page != 0 ? mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) : MAP_FAILED;
    auto* pages = static_cast<char*>(mapping);
    if (mapping == MAP_FAILED || mprotect(pages + page, page, PROT_NONE) != 0) {
        Check(false, "the guard page is mapped");
        return 0;
    }
#endif
    auto* name = reinterpret_cast<SceSaveDataDirName*>(pages + page - sizeof(SceSaveDataDirName));
    std::memset(name->data, 'a', sizeof(name->data));
    SaveDataDelete del{};
    del.dir_name = name;
    const int result = sceSaveDataDelete(&del);
#ifdef _WIN32
    Check(VirtualFree(pages, 0, MEM_RELEASE) != 0, "the guard page is released");
#else
    Check(munmap(pages, page * 2) == 0, "the guard page is released");
#endif
    return result;
}

void Write(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path) << "data";
}

void WriteParamJson(const std::filesystem::path& work) {
    const auto paramPath = work / "app0" / "sce_sys" / "param.json";
    std::filesystem::create_directories(paramPath.parent_path());
    std::ofstream(paramPath) << R"({"titleId":"PPSA00000","localizedParameters":{"en-US":{"titleName":"SaveDataDeleteTest"}}})";
}

std::vector<char> Read(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return {};
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

bool WriteMountedFile(const char* payload, std::size_t size) {
    auto* stream = fopen_nid_postfix("/savedata0/data.bin", "wb");
    if (stream == nullptr) return false;
    const bool written = fwrite_nid_postfix(payload, 1, size, stream) == size;
    return fclose_nid_postfix(stream) == 0 && written;
}

bool ReadMountedFile(std::array<char, 32>& buffer, std::size_t expectedSize) {
    auto* stream = fopen_nid_postfix("/savedata0/data.bin", "rb");
    if (stream == nullptr) return false;
    const bool read = fread_nid_postfix(buffer.data(), 1, expectedSize, stream) == expectedSize;
    return fclose_nid_postfix(stream) == 0 && read;
}

}

int main(int, char** argv) {
    const auto executable = std::filesystem::absolute(argv[0]);
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-savedata-delete-" + std::to_string(std::random_device{}()));
    const auto work = root / "work";
    const auto kept = work / "_sd" / "kept" / "data.bin";
    const auto victim = work / "victim" / "important.txt";
    WriteParamJson(work);
    Write(kept);
    Write(victim);
    const auto previous = std::filesystem::current_path();
    std::filesystem::current_path(work);

    Check(DeleteUnterminatedBeforeGuardPage() == SaveDataErrorParameter, "an unterminated name before a guard page is rejected");
    for (const char* invalid : {"../victim", "", ".", "..", "../..", "kept/..", "a\\b", "c:d"}) {
        Check(Delete(invalid, std::strlen(invalid) + 1) == SaveDataErrorParameter, std::string("\"") + invalid + "\" is rejected");
        Check(std::filesystem::exists(kept) && std::filesystem::exists(victim), std::string("\"") + invalid + "\" deletes nothing");
    }
    char unterminated[sizeof(SceSaveDataDirName::data)];
    std::memset(unterminated, 'a', sizeof(unterminated));
    Check(Delete(unterminated, sizeof(unterminated)) == SaveDataErrorParameter, "an unterminated name is rejected");
    Check(sceSaveDataDelete(nullptr) == SaveDataErrorParameter, "null del returns PARAMETER");
    SaveDataDelete nullDirDel{};
    Check(sceSaveDataDelete(&nullDirDel) == SaveDataErrorParameter, "null dir_name returns PARAMETER");
    Check(sceSaveDataDeleteTransactionResource(0) == SaveDataErrorNotInitialized, "delete transaction resource fails before initialization");
    Check(sceSaveDataDeleteTransactionResource(1) == SaveDataErrorNotInitialized, "delete transaction resource 1 fails before initialization");

    constexpr char mountedPayload[] = "live mounted save";
    constexpr char updatedPayload[] = "still mounted";
    Check(sceSaveDataInitialize3(nullptr) == 0, "SaveData initializes");
    Check(sceSaveDataDeleteTransactionResource(0) == 0, "delete transaction resource 0 succeeds after initialization");
    Check(sceSaveDataDeleteTransactionResource(1) == 0, "delete transaction resource 1 succeeds after initialization");
    Check(sceSaveDataDeleteTransactionResource(-1) == 0, "delete transaction resource -1 succeeds after initialization");
#ifdef _WIN32
    {
        const auto half = work / "_sd" / "half";
        const std::array files{half / "a.bin", half / "b.bin", work / "_sd" / "half.param", work / "_sd" / "half.blocks"};
        for (const auto& file : files) Write(file);
        const auto complete = [&files] {
            return std::ranges::all_of(files, [](const auto& file) { return Read(file) == std::vector<char>{'d', 'a', 't', 'a'}; });
        };
        {
            const HANDLE blocker = CreateFileW(files[1].c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            Check(blocker != INVALID_HANDLE_VALUE, "a file of the save is held");
            Check(Delete("half", sizeof("half")) == static_cast<int>(0x809F000Bu), "deleting a held save fails");
            CloseHandle(blocker);
            Check(complete(), "a failed delete keeps the whole save");
        }
        Check(Delete("half", sizeof("half")) == 0, "deleting the released save succeeds");
        for (const auto& file : files) Check(!std::filesystem::exists(file), "the delete removes " + file.filename().string());
        Check(!std::filesystem::exists(half), "the delete removes the directory");
    }
    if (executable.root_name() == work.root_name()) {
        std::printf("savedata delete other volume: not run, the test and the temporary directory share one\n");
    } else {
        const auto elsewhere = executable.parent_path() / root.filename();
        const auto local = work / "_sd_near";
        Write(elsewhere / "moved" / "data.bin");
        std::filesystem::rename(work / "_sd", local);
        const std::string link = "mklink /J \"" + (work / "_sd").string() + "\" \"" + elsewhere.string() + "\" >nul";
        Check(std::system(link.c_str()) == 0, "the save root is on another volume");
        Check(Delete("moved", sizeof("moved")) == 0, "deleting a save on another volume succeeds");
        Check(!std::filesystem::exists(elsewhere / "moved"), "the delete removes the save on another volume");
        Check(RemoveDirectoryW((work / "_sd").c_str()) != 0, "the link to the other volume is removed");
        std::filesystem::rename(local, work / "_sd");
        std::filesystem::remove_all(elsewhere);
    }
#endif
    SceSaveDataDirName dirName{};
    std::memcpy(dirName.data, "kept", sizeof("kept"));
    SaveDataMount3 mount{};
    mount.dir_name = &dirName;
    mount.mount_mode = 2;
    SaveDataMountResult mountResult{};
    const int mountResultCode = sceSaveDataMount3(&mount, &mountResult);
    Check(mountResultCode == 0, "the existing save mounts read/write");
    if (mountResultCode == 0) {
        Check(WriteMountedFile(mountedPayload, sizeof(mountedPayload)), "the guest alias writes the mounted save");
        Check(Delete("absent", sizeof("absent")) == 0, "a missing save can be deleted while another save is mounted");
        std::error_code caseAliasError;
        const auto casePath = work / "_sd" / "Kept";
        const bool caseAlias = std::filesystem::exists(casePath) && std::filesystem::equivalent(kept.parent_path(), casePath, caseAliasError);
        if (caseAliasError && caseAliasError != std::errc::no_such_file_or_directory) {
            Check(false, "case-alias host identity probe has no unexpected filesystem error");
        } else if (caseAlias) {
            std::printf("savedata delete case-alias control: host paths are equivalent\n");
            Check(Delete("Kept", sizeof("Kept")) == SaveDataErrorBusy, "case-variant mounted delete returns BUSY");
            Check(Read(kept) == std::vector<char>(mountedPayload, mountedPayload + sizeof(mountedPayload)), "case-variant mounted delete preserves backing data");
            std::array<char, 32> caseAliasBuffer{};
            const bool readCaseAlias = ReadMountedFile(caseAliasBuffer, sizeof(mountedPayload));
            Check(readCaseAlias && std::memcmp(caseAliasBuffer.data(), mountedPayload, sizeof(mountedPayload)) == 0, "case-variant mounted delete preserves the live guest alias");
        } else {
            std::printf("savedata delete case-alias control: host paths are distinct\n");
        }
        const int deleteResult = Delete("kept", sizeof("kept"));
        Check(deleteResult == SaveDataErrorBusy, "mounted delete returns BUSY");
        Check(Read(kept) == std::vector<char>(mountedPayload, mountedPayload + sizeof(mountedPayload)), "mounted data remains on disk after delete");
        std::array<char, 32> buffer{};
        const bool readMountedData = ReadMountedFile(buffer, sizeof(mountedPayload));
        Check(readMountedData && std::memcmp(buffer.data(), mountedPayload, sizeof(mountedPayload)) == 0, "mounted data remains accessible through /savedata0");
        Check(WriteMountedFile(updatedPayload, sizeof(updatedPayload)), "the live /savedata0 alias remains writable after delete");
        Check(Read(kept) == std::vector<char>(updatedPayload, updatedPayload + sizeof(updatedPayload)), "writes through /savedata0 remain attached to the save");

        SceSaveDataTitleId foreignMountedTitle{};
        std::memcpy(foreignMountedTitle.data, "CUSA99999", sizeof("CUSA99999"));
        SaveDataDelete foreignMountedDel{};
        foreignMountedDel.dir_name = &dirName;
        foreignMountedDel.title_id = &foreignMountedTitle;
        Check(sceSaveDataDelete(&foreignMountedDel) == SaveDataErrorNotFound, "foreign title_id returns NOT_FOUND while mounted");
        Check(Read(kept) == std::vector<char>(updatedPayload, updatedPayload + sizeof(updatedPayload)), "foreign title_id preserves mounted backing data");

        Check(sceSaveDataUmount2(0, &mountResult.mount_point) == 0, "the mounted save unmounts");
    }

    SaveDataMount3 badMount3{};
    badMount3.dir_name = &dirName;
    badMount3.mount_mode = 2;
    Check(sceSaveDataMount3(&badMount3, reinterpret_cast<SaveDataMountResult*>(0x10)) == SaveDataErrorParameter, "unwritable mount3 result returns PARAMETER");

    const auto keptBeforeTitleChecks = Read(kept);
    Check(!keptBeforeTitleChecks.empty(), "kept save data exists before title_id checks");

    errno = 71;
    SaveDataDelete badTitleDel{};
    badTitleDel.dir_name = &dirName;
    badTitleDel.title_id = reinterpret_cast<const SceSaveDataTitleId*>(0x10);
    Check(sceSaveDataDelete(&badTitleDel) == SaveDataErrorParameter, "unreadable title_id returns PARAMETER");
    Check(errno == 71, "unreadable title_id preserves errno");
    Check(std::filesystem::exists(kept) && Read(kept) == keptBeforeTitleChecks, "unreadable title_id leaves _sd/kept/data.bin intact");

    SceSaveDataTitleId foreignTitle{};
    std::memcpy(foreignTitle.data, "CUSA99999", sizeof("CUSA99999"));
    SaveDataDelete foreignDel{};
    foreignDel.dir_name = &dirName;
    foreignDel.title_id = &foreignTitle;
    Check(sceSaveDataDelete(&foreignDel) == SaveDataErrorNotFound, "foreign title_id returns NOT_FOUND after unmount");
    Check(std::filesystem::exists(kept) && Read(kept) == keptBeforeTitleChecks, "foreign title_id leaves _sd/kept/data.bin intact after unmount");

    Check(Delete("kept", 5) == 0, "a valid name is deleted");
    Check(!std::filesystem::exists(kept.parent_path()), "the valid save directory is gone");
    Check(std::filesystem::exists(victim), "the directory beside the save root is untouched");

    const auto dedicated = work / "_sd" / "running_title_save" / "data.bin";
    Write(dedicated);
    SceSaveDataDirName dedicatedDir{};
    std::memcpy(dedicatedDir.data, "running_title_save", sizeof("running_title_save"));
    SceSaveDataTitleId runningTitle{};
    std::memcpy(runningTitle.data, "PPSA00000", sizeof("PPSA00000"));
    SaveDataDelete matchingDel{};
    matchingDel.dir_name = &dedicatedDir;
    matchingDel.title_id = &runningTitle;
    Check(sceSaveDataDelete(&matchingDel) == 0, "matching running title_id succeeds");
    Check(!std::filesystem::exists(dedicated.parent_path()), "matching running title_id deletes dedicated save directory");

    errno = 71;
    Check(sceSaveDataDelete(reinterpret_cast<const SaveDataDelete*>(0x10)) == SaveDataErrorParameter, "unreadable del returns PARAMETER");
    SaveDataDelete badDirDel{};
    badDirDel.dir_name = reinterpret_cast<const SceSaveDataDirName*>(0x10);
    Check(sceSaveDataDelete(&badDirDel) == SaveDataErrorParameter, "unreadable dir_name returns PARAMETER");
    Check(sceSaveDataMount3(reinterpret_cast<const SaveDataMount3*>(0x10), &mountResult) == SaveDataErrorParameter, "unreadable mount3 returns PARAMETER");
    Check(sceSaveDataMount2(reinterpret_cast<const SaveDataMount2*>(0x10), &mountResult) == SaveDataErrorParameter, "unreadable mount2 returns PARAMETER");
    Check(sceSaveDataTransferringMount(nullptr, reinterpret_cast<SaveDataMountResult*>(0x10)) == SaveDataErrorParameter, "unwritable transferringMount result returns PARAMETER");
    Check(sceSaveDataDirNameSearchPs4(reinterpret_cast<const SaveDataDirNameSearchCond*>(0x10), reinterpret_cast<SaveDataDirNameSearchResult*>(0x10)) == SaveDataErrorParameter, "unreadable searchPs4 returns PARAMETER");
    Check(sceSaveDataCheckBackupData(reinterpret_cast<const SaveDataCheckBackupData*>(0x10)) == SaveDataErrorParameter, "unreadable checkBackupData returns PARAMETER");
    Check(sceSaveDataRestoreBackupData(reinterpret_cast<const SaveDataRestoreBackupData*>(0x10)) == SaveDataErrorParameter, "unreadable restoreBackupData returns PARAMETER");
    Check(errno == 71, "guest-copy failures preserve errno");

    Check(sceSaveDataTerminate() == 0, "SaveData terminates");
    Check(sceSaveDataDeleteTransactionResource(0) == SaveDataErrorNotInitialized, "delete transaction resource fails after termination");

    std::filesystem::current_path(previous);
    std::error_code error;
    std::filesystem::remove_all(root, error);
    if (failures != 0) return 1;
    std::printf("savedata delete tests passed\n");
    return 0;
}
