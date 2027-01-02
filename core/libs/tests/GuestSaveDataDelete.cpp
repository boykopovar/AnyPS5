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
#include <span>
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
#if defined(__linux__) && defined(__x86_64__)
#include <cstddef>
#include <cstdint>
#include <fcntl.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <thread>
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

std::array<std::filesystem::path, 6> WriteSaveWithBackup(const std::filesystem::path& work) {
    const auto save = work / "_sd" / "half";
    const auto backup = work / "_sd_backup" / "half" / "save";
    const std::array files{save / "a.bin", save / "nested" / "b.bin", work / "_sd" / "half.param", work / "_sd" / "half.blocks", backup / "a.bin", backup / "nested" / "b.bin"};
    for (const auto& file : files) Write(file);
    return files;
}

bool Whole(const std::filesystem::path& file) {
    return Read(file) == std::vector<char>{'d', 'a', 't', 'a'};
}

void CheckDeleted(const std::filesystem::path& work, std::span<const std::filesystem::path> files, const std::string& when) {
    for (const auto& file : files) Check(!std::filesystem::exists(file), "the delete removes " + file.string() + when);
    Check(!std::filesystem::exists(work / "_sd" / "half"), "the delete removes the directory" + when);
    Check(!std::filesystem::exists(work / "_sd_backup" / "half"), "the delete removes the directory of the backup" + when);
}

#if defined(__linux__) && defined(__x86_64__)
int DeleteWithRefusedCall(const char* data, std::size_t size, std::uint32_t call, std::uint32_t argument, std::uint32_t bits, std::uint32_t error) {
    int result = 0;
    std::thread([&] {
        sock_filter filter[] = {
            BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, call, 0, 3),
            BPF_STMT(BPF_LD | BPF_W | BPF_ABS, static_cast<std::uint32_t>(offsetof(struct seccomp_data, args) + argument * sizeof(std::uint64_t))),
            BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, bits, 0, 1),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | error),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
        };
        sock_fprog program{static_cast<unsigned short>(std::size(filter)), filter};
        const bool installed = prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == 0 && prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) == 0;
        Check(installed, "the system call filter is installed");
        if (installed) result = Delete(data, size);
    }).join();
    return result;
}
#endif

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
    {
        const auto files = WriteSaveWithBackup(work);
        const auto taken = [&work](int name) { return work / "_sd_transaction" / std::to_string(name); };
        for (int name = 1; name != 10; ++name) Write(taken(name));
        Check(Delete("half", sizeof("half")) == static_cast<int>(0x809F000Bu), "the delete fails when a file has the name of its transaction folder");
        for (const auto& file : files) Check(Whole(file), "the failed delete keeps " + file.string());
        for (int name = 1; name != 10; ++name) std::filesystem::remove(taken(name));
        Check(Delete("half", sizeof("half")) == 0, "the kept save is deleted once its transaction folder can be made");
        CheckDeleted(work, files, " once its transaction folder can be made");
    }
    for (const char* slot : {"slot", "slot.param"}) {
        SceSaveDataDirName name{};
        std::snprintf(name.data, sizeof(name.data), "%s", slot);
        SaveDataMount3 mount{};
        mount.dir_name = &name;
        mount.mount_mode = 2 | 4;
        SaveDataMountResult result{};
        Check(sceSaveDataMount3(&mount, &result) == 0, std::string("create save ") + slot);
        Check(sceSaveDataUmount2(0, &result.mount_point) == 0, std::string("unmount save ") + slot);
    }
    Check(Delete("slot", sizeof("slot")) == static_cast<int>(0x809F000Bu), "a sibling save at the parameter path blocks metadata removal");
    Check(!std::filesystem::exists(work / "_sd" / "slot"), "the requested save is gone");
    Check(std::filesystem::is_directory(work / "_sd" / "slot.param"), "the empty sibling save survives");
    Check(Delete("slot.param", sizeof("slot.param")) == 0, "the sibling save can be deleted by name");
#ifdef _WIN32
    {
        const auto files = WriteSaveWithBackup(work);
        for (const std::size_t held : {std::size_t{1}, std::size_t{5}}) {
            const HANDLE blocker = CreateFileW(files[held].c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            Check(blocker != INVALID_HANDLE_VALUE, "a file of the save or its backup is held");
            Check(Delete("half", sizeof("half")) == static_cast<int>(0x809F000Bu), "deleting a held save or backup fails");
            CloseHandle(blocker);
            for (std::size_t index = held == 1 ? 0 : 4; index < files.size(); ++index) Check(Whole(files[index]), "a failed delete keeps " + files[index].string());
        }
        Check(Delete("half", sizeof("half")) == 0, "deleting the released save succeeds");
        CheckDeleted(work, files, " once it is released");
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
#elif defined(__linux__) && defined(__x86_64__)
    struct RefusedCall {
        const char* when;
        std::uint32_t call;
        std::uint32_t argument;
        std::uint32_t bits;
        std::uint32_t error;
    };
    for (const auto& [when, call, argument, bits, error] : {RefusedCall{" when no directory can be removed", SYS_unlinkat, 2, AT_REMOVEDIR, EIO}, RefusedCall{" when no directory can be made", SYS_mkdir, 1, 0777, ENOSPC}, RefusedCall{" when the quota is used up", SYS_mkdir, 1, 0777, EDQUOT}, RefusedCall{" when making a directory is not allowed", SYS_mkdir, 1, 0777, EACCES}, RefusedCall{" when the save is on another volume", SYS_rename, 0, ~0u, EXDEV}, RefusedCall{" when the save cannot be moved", SYS_rename, 0, ~0u, EACCES}}) {
        const bool kept = error == EACCES;
        const auto files = WriteSaveWithBackup(work);
        Check(DeleteWithRefusedCall("half", sizeof("half"), call, argument, bits, error) == (kept ? static_cast<int>(0x809F000Bu) : 0), std::string("the delete ") + (kept ? "fails" : "succeeds") + when);
        if (!kept) CheckDeleted(work, files, when);
        else for (const auto& file : files) Check(Whole(file), "the delete keeps " + file.string() + when);
    }
    Check(Delete("half", sizeof("half")) == 0 && !std::filesystem::exists(work / "_sd" / "half"), "the kept save is deleted later");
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
