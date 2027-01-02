#include "prx/libSceSaveData.native/include/Api.hpp"
#include "prx/libSceSaveData/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "SceTypes.hpp"
#include "tests/CommandLineArgument.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace {

constexpr int Internal = static_cast<int>(0x809F000B);
constexpr int NotFound = static_cast<int>(0x809F0008);
constexpr int Interrupted = 73;
const std::filesystem::path Backup = "_sd_backup/kept";
const std::filesystem::path Old = "_sd_backup_old/kept";
const std::filesystem::path Staged = "_sd_backup_tmp/kept";
const char* stopStep = nullptr;
int stopCall = 1;
int calls = 0;
enum class StepMode { Stop, Fail, Obstruct, Hold, Stuck, LoseParam, LoseBlocks };
StepMode stepMode = StepMode::Stop;
int planted = 0;
bool stuck = false;
int rollbackCall = 0;
int rollbackCalls = 0;

void Require(bool condition, const std::source_location location = std::source_location::current()) {
    if (condition) return;
    throw std::runtime_error("backup recovery requirement failed at line " + std::to_string(location.line()));
}

std::string Read(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    Require(stream.is_open());
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

void Write(const std::filesystem::path& path, const std::string& bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    stream.close();
    Require(static_cast<bool>(stream));
}

using Snapshot = std::map<std::string, std::string>;

Snapshot Tree(const std::filesystem::path& root) {
    Snapshot result;
    if (!std::filesystem::exists(root)) return result;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
        const std::string name = entry.path().lexically_relative(root).generic_string();
        result.emplace(name, entry.is_directory() ? "D" : "F" + Read(entry.path()));
    }
    return result;
}

SceSaveDataDirName Name() {
    SceSaveDataDirName name{};
    std::strcpy(name.data, "kept");
    return name;
}

#ifdef _WIN32
std::jthread holder;

void HoldFiles() {
    std::vector<HANDLE> files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(".")) {
        if (!entry.is_regular_file()) continue;
        const HANDLE file = CreateFileW(entry.path().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) files.push_back(file);
    }
    Require(!files.empty());
    holder = std::jthread([files] {
        Sleep(30);
        for (const HANDLE file : files) CloseHandle(file);
    });
}
#endif

bool Step(const char* step, const char* path) {
    if (stuck) return false;
    if (rollbackCall != 0 && std::strcmp(step, "backup.rollback") == 0 && ++rollbackCalls == rollbackCall) return false;
    if (stopStep == nullptr || (std::strcmp(stopStep, "any") != 0 && std::strcmp(stopStep, step) != 0) || ++calls != stopCall) return true;
    if (stepMode == StepMode::Fail) return false;
    if (stepMode == StepMode::Stuck) {
        stuck = true;
        return false;
    }
    if (stepMode == StepMode::Obstruct) {
        Write(path, "obstacle");
        ++planted;
        return true;
    }
    if (stepMode == StepMode::LoseParam || stepMode == StepMode::LoseBlocks) {
        Require(std::filesystem::remove(Backup / (stepMode == StepMode::LoseParam ? "save.param" : "save.blocks")));
        return true;
    }
#ifdef _WIN32
    if (stepMode == StepMode::Hold) {
        HoldFiles();
        return true;
    }
#endif
    std::_Exit(Interrupted);
}

void SetStep(const char* step, const char* mode = nullptr, int call = 1) {
    stopStep = step;
    stopCall = call;
    calls = 0;
    if (mode == nullptr || std::strcmp(mode, "stop") == 0) stepMode = StepMode::Stop;
    else if (std::strcmp(mode, "fail") == 0) stepMode = StepMode::Fail;
    else if (std::strcmp(mode, "obstruct") == 0) stepMode = StepMode::Obstruct;
    else if (std::strcmp(mode, "hold") == 0) stepMode = StepMode::Hold;
    else if (std::strcmp(mode, "stuck") == 0) stepMode = StepMode::Stuck;
    else if (std::strcmp(mode, "lose-param") == 0) stepMode = StepMode::LoseParam;
    else if (std::strcmp(mode, "lose-blocks") == 0) stepMode = StepMode::LoseBlocks;
    else throw std::runtime_error("unknown step mode");
    SaveDataSetFileStepHook_nid_no_patch(Step);
}

void BackUp(const char* version, bool expectFailure = false) {
    auto name = Name();
    SaveDataMount3 request{};
    request.user_id = 7;
    request.dir_name = &name;
    request.mount_mode = 2 | 32;
    request.blocks = 96;
    SaveDataMountResult result{};
    Require(sceSaveDataMount3(&request, &result) == 0);
    Write("_sd/kept/nested/data.bin", std::string(version) + std::string("\0\xff\x01", 3));
    Write("_sd/kept/empty", "");
    if (std::strcmp(version, "new") == 0) Write("_sd/kept/added", "added");
    Require(sceSaveDataSetParam(&result.mount_point, 1, version, std::strlen(version) + 1) == 0);
    Require(sceSaveDataUmountWithBackup(&result.mount_point) == 0);
    SaveDataEvent event{};
    Require(sceSaveDataGetEventResult(nullptr, &event) == 0);
    Require(event.type == 1 && event.user_id == 7 && std::strcmp(event.dir_name.data, "kept") == 0);
    const bool failed = expectFailure || (stepMode == StepMode::Fail && std::strcmp(stopStep, "backup.cleanup") != 0);
    Require(event.error_code == (failed ? Internal : 0));
    if (stepMode == StepMode::Fail) Require(calls != 0);
    if (stepMode == StepMode::Obstruct) Require(planted == 1);
}

void CheckBackup(const char* expected) {
    auto name = Name();
    SaveDataParam param;
    std::memset(&param, 0xA5, sizeof(param));
    const auto untouched = param;
    SaveDataCheckBackupData request{};
    request.dir_name = &name;
    request.param = &param;
    const int result = sceSaveDataCheckBackupData(&request);
    if (std::strcmp(expected, "missing") == 0 || std::strcmp(expected, "invalid") == 0) {
        Require(result == (std::strcmp(expected, "missing") == 0 ? NotFound : Internal));
        Require(std::memcmp(&param, &untouched, sizeof(param)) == 0);
    } else {
        Require(result == 0);
        Require(std::strcmp(param.title, expected) == 0);
        Require(Read(Backup / "save/nested/data.bin") == std::string(expected) + std::string("\0\xff\x01", 3));
    }
}

void WriteTransaction(const std::string& scenario) {
    const bool shared = scenario == "shared";
    SaveDataPrepareParam prepare[2]{};
    SaveDataMountResult mounted[2]{};
    for (int i : {0, 1}) {
        SceSaveDataDirName name{};
        std::strcpy(name.data, i == 0 ? "slotA" : "slotB");
        prepare[i].resource = shared && i == 1 ? prepare[0].resource : sceSaveDataCreateTransactionResource(0);
        Require(prepare[i].resource > 0);
        SaveDataMount3 request{};
        request.user_id = 7;
        request.dir_name = &name;
        request.mount_mode = 2 | 32;
        request.blocks = 96;
        request.resource = prepare[i].resource;
        Require(sceSaveDataMount3(&request, &mounted[i]) == 0);
        const auto& point = mounted[i].mount_point;
        Write(ResolveDiskPath_nid_no_patch(point.data) / "state", "old-" + std::to_string(i));
        Require(sceSaveDataPrepare(&point, &prepare[i]) == 0);
        Write(ResolveDiskPath_nid_no_patch(point.data) / "state", "first-" + std::to_string(i));
        Require(Read(std::filesystem::path("_sd") / name.data / "state") == "old-" + std::to_string(i));
    }
    Require((prepare[0].resource == prepare[1].resource) == shared);
    if (shared || scenario == "commit-a" || scenario == "commit-b") {
        SaveDataCommitParam commit{};
        commit.resource = prepare[scenario == "commit-b" ? 1 : 0].resource;
        Require(sceSaveDataCommit(&commit) == 0);
    }
    for (int i : {0, 1}) {
        const auto path = ResolveDiskPath_nid_no_patch(mounted[i].mount_point.data) / "state";
        Require(Read(path) == "first-" + std::to_string(i));
        Write(path, "late-" + std::to_string(i));
        Require(Read(path) == "late-" + std::to_string(i));
    }
    for (int i : {1, 0}) {
        Require(sceSaveDataUmount2(scenario == "unmount" ? 0 : 2, &mounted[i].mount_point) == 0);
    }
}

void ReadTransaction(const char* a, const char* b) {
    for (int i : {0, 1}) {
        SceSaveDataDirName name{};
        std::strcpy(name.data, i == 0 ? "slotA" : "slotB");
        SaveDataMount3 request{};
        request.user_id = 7;
        request.dir_name = &name;
        request.mount_mode = 1;
        SaveDataMountResult mounted{};
        Require(sceSaveDataMount3(&request, &mounted) == 0);
        Require(Read(ResolveDiskPath_nid_no_patch(mounted.mount_point.data) / "state") == (i == 0 ? a : b));
        Require(sceSaveDataUmount2(0, &mounted.mount_point) == 0);
    }
}

void ReadSaves(const std::string& operation) {
    if (operation == "search") {
        SaveDataDirNameSearchCond condition{};
        condition.user_id = 7;
        SceSaveDataDirName found{};
        SaveDataDirNameSearchResult result{};
        result.dir_names = &found;
        result.dir_names_num = 1;
        Require(sceSaveDataDirNameSearch(&condition, &result) == 0);
        Require(result.hit_num == 1 && std::strcmp(found.data, "kept") == 0);
    } else if (operation == "count") {
        std::uint32_t count = 0;
        Require(sceSaveDataGetSaveDataCount(0, &count) == 0 && count == 1);
    } else if (operation == "size") {
        std::uint64_t size = 0;
        Require(sceSaveDataGetAllSize(0, &size) == 0 && size != 0);
    } else if (operation == "convert") {
        auto name = Name();
        SaveDataConvert request{};
        request.user_id = 7;
        request.dir_name = &name;
        Require(sceSaveDataConvert(&request) == 0);
    } else if (operation == "backup-live") {
        auto name = Name();
        SaveDataBackup request{};
        request.user_id = 7;
        request.dir_name = &name;
        Require(sceSaveDataBackup(&request) == 0);
        SaveDataEvent event{};
        Require(sceSaveDataGetEventResult(nullptr, &event) == 0);
        Require(event.error_code == 0);
    } else {
        throw std::runtime_error("unknown read operation");
    }
}

int Child(int argc, char** argv) {
    const std::string operation = argv[2];
    if (operation == "write-transaction") Require(std::filesystem::is_empty(std::filesystem::current_path()));
    AddPathAlias_nid_no_patch("/app0", std::filesystem::current_path().string().c_str());
    Require(sceSaveDataInitialize3(nullptr) == 0);
    if (argc > 7) rollbackCall = std::stoi(argv[7]);
    if (argc > 4 && operation != "read-transaction") SetStep(argv[4], argc > 5 ? argv[5] : nullptr, argc > 6 ? std::stoi(argv[6]) : 1);
    if (operation == "write-transaction") {
        WriteTransaction(argv[3]);
    } else if (operation == "read-transaction") {
        Require(argc == 5);
        ReadTransaction(argv[3], argv[4]);
    } else if (operation == "backup") {
        BackUp(argv[3]);
    } else if (operation == "check") {
        CheckBackup(argv[3]);
    } else if (operation == "restore") {
        auto name = Name();
        SaveDataRestoreBackupData request{};
        request.dir_name = &name;
        Require(sceSaveDataRestoreBackupData(&request) == 0);
        Require(Read("_sd/kept/nested/data.bin") == std::string(argv[3]) + std::string("\0\xff\x01", 3));
    } else if (operation == "mount") {
        auto name = Name();
        SaveDataMount3 request{};
        request.user_id = 7;
        request.dir_name = &name;
        request.mount_mode = 1;
        SaveDataMountResult mounted{};
        Require(sceSaveDataMount3(&request, &mounted) == 0);
        Require(sceSaveDataUmount2(0, &mounted.mount_point) == 0);
    } else if (operation == "restore-stuck") {
        auto name = Name();
        SaveDataRestoreBackupData request{};
        request.dir_name = &name;
        Require(sceSaveDataRestoreBackupData(&request) == Internal);
        Require(stuck && !std::filesystem::exists("_sd/kept"));
        stuck = false;
        ReadSaves(argv[3]);
    } else if (operation == "delete") {
        auto name = Name();
        SaveDataDelete request{};
        request.dir_name = &name;
        Require(sceSaveDataDelete(&request) == (std::strcmp(argv[3], "invalid") == 0 ? Internal : 0));
    } else if (operation == "backup-locked" || operation == "backup-obstructed") {
        BackUp(argv[3], true);
    } else if (operation == "restore-failed") {
        auto name = Name();
        SaveDataRestoreBackupData request{};
        request.dir_name = &name;
        Require(sceSaveDataRestoreBackupData(&request) == Internal);
        if (stepMode == StepMode::Obstruct) Require(planted == 1);
    } else {
        throw std::runtime_error("unknown child operation");
    }
    Require(sceSaveDataTerminate() == 0);
    return 0;
}

int Run(const std::filesystem::path& executable, std::initializer_list<const char*> arguments) {
    std::vector<const char*> values{"savedata-backup-recovery", "--child"};
    values.insert(values.end(), arguments.begin(), arguments.end());
#ifdef _WIN32
    std::vector<std::wstring> wide;
    for (const auto value : values) wide.emplace_back(value, value + std::strlen(value));
    std::vector<const wchar_t*> pointers;
    for (const auto& value : wide) pointers.push_back(value.c_str());
    pointers.push_back(nullptr);
    const auto result = _wspawnv(_P_WAIT, executable.c_str(), pointers.data());
    Require(result != -1);
    return static_cast<int>(result);
#else
    values.push_back(nullptr);
    std::vector<char*> writable;
    for (const auto value : values) writable.push_back(const_cast<char*>(value));
    pid_t child = 0;
    Require(posix_spawn(&child, executable.c_str(), nullptr, nullptr, writable.data(), environ) == 0);
    int status = 0;
    Require(waitpid(child, &status, 0) == child);
    Require(WIFEXITED(status));
    return WEXITSTATUS(status);
#endif
}

void CheckTransactionRestart(const std::filesystem::path& executable) {
    const auto root = std::filesystem::current_path();
    const auto check = [&](const char* scenario, const char* a, const char* b) {
        Require(std::filesystem::create_directory(root / scenario));
        std::filesystem::current_path(root / scenario);
        Require(Run(executable, {"write-transaction", scenario}) == 0);
        const auto first = Read("_sd/slotA/state");
        const auto second = Read("_sd/slotB/state");
        if (first != a || second != b) {
            throw std::runtime_error(std::string(scenario) + ": expected " + a + " " + b + ", got " + first + " " + second);
        }
        Require(Run(executable, {"read-transaction", a, b}) == 0);
        std::printf("%s: %s %s\n", scenario, a, b);
    };
    check("shared", "first-0", "first-1");
    check("commit-a", "first-0", "old-1");
    check("commit-b", "old-0", "first-1");
    check("discard", "old-0", "old-1");
    check("unmount", "late-0", "late-1");
    std::filesystem::current_path(root);
}

void Clean() {
    for (const char* root : {"_sd", "_sd_backup", "_sd_backup_old", "_sd_backup_tmp", "_sd_transaction"}) {
        std::filesystem::remove_all(root);
    }
}

Snapshot Start(const std::filesystem::path& executable) {
    Clean();
    Require(Run(executable, {"backup", "old"}) == 0);
    return Tree(Backup);
}

void NoCopies() {
    Require(!std::filesystem::exists(Old) && !std::filesystem::exists(Staged));
}

void NoRestoreCopies() {
    if (!std::filesystem::exists("_sd_transaction")) return;
    for (const auto& entry : std::filesystem::directory_iterator("_sd_transaction")) Require(!entry.is_directory());
}

void NoLiveSave() {
    for (const char* path : {"_sd/kept", "_sd/kept.param", "_sd/kept.blocks"}) Require(!std::filesystem::exists(path));
}

void InterruptedReplacement(const std::filesystem::path& executable) {
    for (const char* step : {"backup.copy", "backup.aside", "backup.place"}) {
        const auto original = Start(executable);
        Require(Run(executable, {"backup", "new", step}) == Interrupted);
        Require(Run(executable, {"check", "old"}) == 0);
        Require(Tree(Backup) == original);
        NoCopies();
        Require(Run(executable, {"check", "old"}) == 0);
    }
}

void InterruptedRecovery(const std::filesystem::path& executable) {
    const auto original = Start(executable);
    Require(Run(executable, {"backup", "new", "backup.place"}) == Interrupted);
    Require(!std::filesystem::exists(Backup) && Tree(Old) == original);
    for (int attempt = 0; attempt < 2; ++attempt) {
        Require(Run(executable, {"check", "old", "backup.recover"}) == Interrupted);
        Require(!std::filesystem::exists(Backup) && Tree(Old) == original);
    }
    Require(Run(executable, {"check", "old", "backup.recover.cleanup"}) == Interrupted);
    Require(Tree(Backup) == original);
    Require(Run(executable, {"check", "old"}) == 0);
    Require(Tree(Backup) == original);
    NoCopies();
}

void RecoveryFailure(const std::filesystem::path& executable) {
    const auto original = Start(executable);
    Require(Run(executable, {"backup", "new", "backup.place"}) == Interrupted);
    const auto staged = Tree(Staged);
    Require(Run(executable, {"check", "invalid", "backup.recover", "fail"}) == 0);
    Require(Tree(Old) == original && Tree(Staged) == staged && !std::filesystem::exists(Backup));
    Require(Run(executable, {"check", "old"}) == 0);
    Require(Tree(Backup) == original);
    NoCopies();
    Write(Staged / "partial", "incomplete");
    const auto partial = Tree(Staged);
    Require(Run(executable, {"check", "invalid", "backup.recover.cleanup", "fail"}) == 0);
    Require(Tree(Backup) == original && Tree(Staged) == partial);
    Require(Run(executable, {"check", "old"}) == 0);
    Require(Tree(Backup) == original);
    NoCopies();
    Require(Run(executable, {"backup", "new", "backup.cleanup", "fail"}) == 0);
    Require(Tree(Old) == original);
    Require(Run(executable, {"check", "new"}) == 0);
    NoCopies();
    for (const char* count : {"1", "2"}) {
        const auto previous = Start(executable);
        Require(Run(executable, {"backup", "new", "backup.flush", "fail", count}) == 0);
        Require(Tree(Backup) == previous);
        NoCopies();
        Require(Run(executable, {"check", "old"}) == 0);
    }
    const auto previous = Start(executable);
    Require(Run(executable, {"backup", "new", "backup.place"}) == Interrupted);
    Require(Run(executable, {"check", "invalid", "backup.flush", "fail"}) == 0);
    Require(Tree(Backup) == previous && !std::filesystem::exists(Old));
    Require(Run(executable, {"check", "old"}) == 0);
    NoCopies();
#ifdef _WIN32
    const auto lockedBackup = Start(executable);
    const HANDLE lock = CreateFileW(Backup.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                   nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    Require(lock != INVALID_HANDLE_VALUE);
    const int status = Run(executable, {"backup-locked", "new"});
    Require(CloseHandle(lock) != 0);
    Require(status == 0);
    Require(Tree(Backup) == lockedBackup);
    NoCopies();
    Require(Run(executable, {"check", "old"}) == 0);
    Require(Run(executable, {"backup", "new"}) == 0);
    Require(Run(executable, {"check", "new"}) == 0);
#endif
}

void Retry(const std::filesystem::path& executable) {
    const auto original = Start(executable);
    Require(Run(executable, {"backup", "new", "backup.place"}) == Interrupted);
    Require(Run(executable, {"backup", "new", "backup.copy", "fail"}) == 0);
    Require(Tree(Backup) == original);
    NoCopies();
    Require(Run(executable, {"check", "old"}) == 0);
    Require(Run(executable, {"backup", "new"}) == 0);
    Require(Run(executable, {"check", "new"}) == 0);
    NoCopies();
}

void Restore(const std::filesystem::path& executable) {
    const auto original = Start(executable);
    Require(Run(executable, {"backup", "new", "backup.place"}) == Interrupted);
    Require(Run(executable, {"restore", "old"}) == 0);
    Require(Tree(Backup) == original);
    Require(Tree("_sd/kept") == Tree(Backup / "save"));
    Require(Read("_sd/kept.param") == Read(Backup / "save.param"));
    Require(Read("_sd/kept.blocks") == Read(Backup / "save.blocks"));
    NoCopies();
}

void InterruptedRestore(const std::filesystem::path& executable) {
    const auto live = [] {
        return std::pair{Tree("_sd/kept"), std::pair{Read("_sd/kept.param"), Read("_sd/kept.blocks")}};
    };
    int call = 1;
    for (;; ++call) {
        const auto backup = Start(executable);
        const auto saved = live();
        Write("_sd/kept/live-only", "not in the backup");
        Write("_sd/kept.param", "live" + saved.second.first.substr(4));
        Write("_sd/kept.blocks", "97\n");
        const auto newer = live();
        const int status = Run(executable, {"restore", "old", "any", "stop", std::to_string(call).c_str()});
        if (status == 0) break;
        Require(status == Interrupted);
        std::printf("interrupted at step %d\n", call);
        std::fflush(stdout);
        Require(Run(executable, {"mount", "kept"}) == 0);
        Require(live() == newer || live() == saved);
        Require(Run(executable, {"restore", "old"}) == 0);
        Require(live() == saved && Tree(Backup) == backup);
    }
    Require(call > 12);
}

void RestoreReaders(const std::filesystem::path& executable) {
    for (const char* reader : {"search", "count", "size", "convert", "backup-live"}) {
        Start(executable);
        Write("_sd/kept/live-only", "not in the backup");
        const auto live = Tree("_sd/kept");
        std::printf("%s after a restore that could not be undone\n", reader);
        std::fflush(stdout);
        Require(Run(executable, {"restore-stuck", reader, "transaction.place", "stuck"}) == 0);
        Require(Tree("_sd/kept") == live);
        if (std::strcmp(reader, "backup-live") == 0) Require(Tree(Backup / "save") == live);
    }
}

void RestoreSidecars(const std::filesystem::path& executable) {
    for (const char* mode : {"lose-param", "lose-blocks"}) {
        Start(executable);
        Write("_sd/kept/live-only", "not in the backup");
        const auto live = Tree("_sd/kept");
        const auto param = Read("_sd/kept.param");
        const auto blocks = Read("_sd/kept.blocks");
        std::printf("%s\n", mode);
        std::fflush(stdout);
        Require(Run(executable, {"restore-failed", "old", "transaction.copy", mode}) == 0);
        Require(Tree("_sd/kept") == live && Read("_sd/kept.param") == param && Read("_sd/kept.blocks") == blocks);
        NoRestoreCopies();
    }
}

#ifdef _WIN32
void HeldFiles(const std::filesystem::path& executable) {
    for (const char* step : {"backup.aside", "backup.place"}) {
        Start(executable);
        Require(Run(executable, {"backup", "new", step, "hold"}) == 0);
        Require(Run(executable, {"check", "new"}) == 0);
    }
    for (const char* step : {"transaction.begin", "transaction.aside", "transaction.place", "transaction.complete"}) {
        Start(executable);
        Require(Run(executable, {"restore", "old", step, "hold"}) == 0);
    }
}

void HeldPublicationLock() {
    const auto hold = [] {
        const HANDLE file = CreateFileW(std::filesystem::path("_sd_transaction/publication.lock").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        Require(file != INVALID_HANDLE_VALUE);
        return file;
    };
    Require(sceSaveDataInitialize3(nullptr) == 0);
    auto name = Name();
    SaveDataPrepareParam prepare{};
    prepare.resource = sceSaveDataCreateTransactionResource(0);
    Require(prepare.resource > 0);
    SaveDataMount3 request{};
    request.user_id = 7;
    request.dir_name = &name;
    request.mount_mode = 2 | 32;
    request.blocks = 96;
    request.resource = prepare.resource;
    SaveDataMountResult mounted{};
    Require(sceSaveDataMount3(&request, &mounted) == 0);
    Require(sceSaveDataPrepare(&mounted.mount_point, &prepare) == 0);
    const auto write = [&](const char* text) { Write(ResolveDiskPath_nid_no_patch(mounted.mount_point.data) / "state", text); };
    SaveDataCommitParam commit{};
    commit.resource = prepare.resource;
    write("first");
    Require(sceSaveDataCommit(&commit) == 0 && Read("_sd/kept/state") == "first");
    write("second");
    {
        const HANDLE brief = hold();
        const std::jthread release([brief] {
            Sleep(30);
            CloseHandle(brief);
        });
        Require(sceSaveDataCommit(&commit) == 0);
    }
    Require(Read("_sd/kept/state") == "second");
    write("third");
    const HANDLE lasting = hold();
    Require(sceSaveDataCommit(&commit) == Internal && Read("_sd/kept/state") == "second");
    CloseHandle(lasting);
    Require(sceSaveDataCommit(&commit) == 0 && Read("_sd/kept/state") == "third");
    Require(sceSaveDataUmount2(2, &mounted.mount_point) == 0 && sceSaveDataTerminate() == 0);
}
#endif

void Delete(const std::filesystem::path& executable) {
    Start(executable);
    Require(Run(executable, {"backup", "new", "backup.place"}) == Interrupted);
    Require(Run(executable, {"delete", "unused"}) == 0);
    NoCopies();
    NoLiveSave();
    Require(Run(executable, {"check", "missing"}) == 0);
    const auto original = Start(executable);
    Require(Run(executable, {"backup", "new", "backup.place"}) == Interrupted);
    const auto staged = Tree(Staged);
    Require(Run(executable, {"delete", "invalid", "backup.delete", "fail"}) == 0);
    Require(Tree(Old) == original && Tree(Staged) == staged);
    NoLiveSave();
    Require(Run(executable, {"delete", "unused"}) == 0);
    Require(!std::filesystem::exists(Backup));
    NoCopies();
    NoLiveSave();
    for (const char* count : {"1", "2"}) {
        const auto previous = Start(executable);
        Require(Run(executable, {"backup", "new", "backup.place"}) == Interrupted);
        Require(Run(executable, {"delete", "unused", "backup.delete", "stop", count}) == Interrupted);
        NoLiveSave();
        Require(Run(executable, {"check", "old"}) == 0);
        Require(Tree(Backup) == previous);
        NoCopies();
    }
    Start(executable);
    Require(Run(executable, {"backup", "new", "backup.cleanup"}) == Interrupted);
    const auto published = Tree(Backup);
    Write(Staged / "incomplete", "partial");
    Require(Run(executable, {"delete", "unused", "backup.delete", "stop", "3"}) == Interrupted);
    NoLiveSave();
    Require(Tree(Backup) == published);
    NoCopies();
    Require(Run(executable, {"check", "new"}) == 0);
    Require(Run(executable, {"delete", "unused"}) == 0);
    NoLiveSave();
    Require(Run(executable, {"check", "missing"}) == 0);
    NoCopies();
    Require(Run(executable, {"check", "missing"}) == 0);
    Require(!std::filesystem::exists(Backup));
}

#ifndef _WIN32
void DeleteFailure(const std::filesystem::path& executable) {
    for (const bool interrupted : {false, true}) {
        const auto original = Start(executable);
        if (interrupted) Require(Run(executable, {"backup", "new", "backup.place"}) == Interrupted);
        const auto protectedDirectory = std::filesystem::path("_sd");
        const auto save = Tree("_sd/kept");
        const auto metadata = Read("_sd/kept.param");
        const auto blocks = Read("_sd/kept.blocks");
        std::filesystem::permissions(protectedDirectory, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);
        int result = -1;
        try {
            result = Run(executable, {"delete", "invalid"});
        } catch (...) {
            std::filesystem::permissions(protectedDirectory, std::filesystem::perms::owner_all);
            throw;
        }
        std::filesystem::permissions(protectedDirectory, std::filesystem::perms::owner_all);
        Require(result == 0);
        Require(Tree("_sd/kept") == save);
        Require(Read("_sd/kept.param") == metadata && Read("_sd/kept.blocks") == blocks);
        Require(Tree(interrupted ? Old : Backup) == original);
        Require(Run(executable, {"check", "old"}) == 0);
        Require(Tree(Backup) == original);
        NoCopies();
        Require(Run(executable, {"delete", "unused"}) == 0);
        NoLiveSave();
        NoCopies();
        Require(!std::filesystem::exists(Backup));
        Require(Run(executable, {"check", "missing"}) == 0);
    }
}
#endif

void Rollback(const std::filesystem::path& executable) {
    for (const char* count : {"1", "2"}) {
        const auto original = Start(executable);
        Require(Run(executable, {"backup", "new", "backup.flush", "fail", "2", count}) == 0);
        Require(Tree(Old) == original);
        const auto expected = std::strcmp(count, "1") == 0 ? "new" : "old";
        const auto selected = std::strcmp(expected, "new") == 0 ? Tree(Backup) : original;
        Require(Run(executable, {"check", expected}) == 0);
        Require(Tree(Backup) == selected);
        NoCopies();
    }
}

void DeleteSidecarFailure(const std::filesystem::path& executable) {
    for (const char* sidecar : {"_sd/kept.param", "_sd/kept.blocks"}) {
        const auto original = Start(executable);
        Require(std::filesystem::remove(sidecar));
        Write(std::filesystem::path(sidecar) / "blocking.bin", "failed removal");
        Require(Run(executable, {"delete", "invalid"}) == 0);
        Require(!std::filesystem::exists("_sd/kept"));
        Require(Read(std::filesystem::path(sidecar) / "blocking.bin") == "failed removal");
        Require(Tree(Backup) == original);
        Require(Run(executable, {"check", "old"}) == 0);
        NoCopies();
        Require(std::filesystem::remove(std::filesystem::path(sidecar) / "blocking.bin"));
        Require(Run(executable, {"delete", "invalid"}) == 0);
        Require(std::filesystem::is_directory(sidecar));
        Require(Tree(Backup) == original);
        Require(std::filesystem::remove(sidecar));
        Require(Run(executable, {"delete", "unused"}) == 0);
        NoLiveSave();
        NoCopies();
        Require(!std::filesystem::exists(Backup));
    }
}

void Invalid(const std::filesystem::path& executable) {
    const auto original = Start(executable);
    Require(Run(executable, {"backup", "new", "backup.place"}) == Interrupted);
    const auto staged = Tree(Staged);
    const auto metadata = Read(Old / "save.param");
    Write(Old / "save.param", "invalid");
    const auto invalid = Tree(Old);
    Require(Run(executable, {"check", "invalid"}) == 0);
    Require(Tree(Old) == invalid && Tree(Staged) == staged && !std::filesystem::exists(Backup));
    Write(Old / "save.param", metadata);
    Write(Backup / "save.param", "invalid published copy");
    const auto published = Tree(Backup);
    Require(Run(executable, {"check", "invalid"}) == 0);
    Require(Tree(Old) == original && Tree(Staged) == staged && Tree(Backup) == published);
    std::filesystem::remove_all(Backup);
    Require(Run(executable, {"check", "old"}) == 0);
    Require(Tree(Backup) == original);
    NoCopies();
}

void Integrity(const std::filesystem::path& executable) {
    const auto original = Start(executable);
    const auto blocks = Read(Backup / "save.blocks");
    Write(Backup / "save.blocks", "corrupt-blocks\n");
    const auto corruptBlocks = Tree(Backup);
    Require(Run(executable, {"check", "invalid"}) == 0);
    Require(Tree(Backup) == corruptBlocks);
    Write("_sd/kept/live-only", "not in the backup");
    const auto live = Tree("_sd/kept");
    const auto param = Read("_sd/kept.param");
    const auto liveBlocks = Read("_sd/kept.blocks");
    Require(Run(executable, {"restore-failed", "old"}) == 0);
    Require(Tree("_sd/kept") == live && Read("_sd/kept.param") == param && Read("_sd/kept.blocks") == liveBlocks);
    Require(Tree(Backup) == corruptBlocks);
    Write(Backup / "save.blocks", blocks);
    Require(Run(executable, {"check", "old"}) == 0);
    Require(Tree(Backup) == original);

    Write(Backup / "save.blocks", "-1\n");
    const auto negativeBlocks = Tree(Backup);
    Require(Run(executable, {"check", "invalid"}) == 0);
    Require(Tree(Backup) == negativeBlocks);
    Require(Run(executable, {"restore-failed", "old"}) == 0);
    Require(Tree("_sd/kept") == live && Read("_sd/kept.param") == param && Read("_sd/kept.blocks") == liveBlocks);
    Write(Backup / "save.blocks", blocks);
    Require(Run(executable, {"check", "old"}) == 0);

    Write(Backup / "save.blocks", std::string("1\x1ax", 3));
    const auto ctrlZBlocks = Tree(Backup);
    Require(Run(executable, {"check", "invalid"}) == 0);
    Require(Tree(Backup) == ctrlZBlocks);
    Require(Run(executable, {"restore-failed", "old"}) == 0);
    Require(Tree("_sd/kept") == live && Read("_sd/kept.param") == param && Read("_sd/kept.blocks") == liveBlocks);
    Write(Backup / "save.blocks", blocks + "\r");
    Require(Run(executable, {"check", "old"}) == 0);
    Write(Backup / "save.blocks", blocks);

    const auto unicodePayload = Backup / "save" / std::filesystem::path(u8"café.bin");
    Write(unicodePayload, "unicode-payload");
    Require(Run(executable, {"check", "old"}) == 0);
    Require(Run(executable, {"restore", "old"}) == 0);
    Require(Read(std::filesystem::path("_sd/kept") / std::filesystem::path(u8"café.bin")) == "unicode-payload");
    Require(std::filesystem::remove(unicodePayload));
    Require(std::filesystem::remove(std::filesystem::path("_sd/kept") / std::filesystem::path(u8"café.bin")));
    Require(Run(executable, {"check", "old"}) == 0);
    Require(Tree(Backup) == original);

    Require(std::filesystem::remove(Backup / "save.blocks"));
    Require(!std::filesystem::exists(Backup / "save.blocks"));
    Require(Run(executable, {"check", "old"}) == 0);
    Require(Run(executable, {"restore", "old"}) == 0);
    Require(Read("_sd/kept/nested/data.bin") == std::string("old") + std::string("\0\xff\x01", 3));
    Write(Backup / "save.blocks", blocks);
    Require(Run(executable, {"check", "old"}) == 0);
    Require(Tree(Backup) == original);

    Require(Run(executable, {"backup", "new", "backup.place"}) == Interrupted);
    const auto staged = Tree(Staged);
    Write(Old / "save.blocks", "0\n");
    const auto invalidOld = Tree(Old);
    Require(Run(executable, {"check", "invalid"}) == 0);
    Require(Tree(Old) == invalidOld && Tree(Staged) == staged && !std::filesystem::exists(Backup));
    Write(Old / "save.blocks", blocks);
    Require(Run(executable, {"check", "old"}) == 0);
    Require(Tree(Backup) == original);
    NoCopies();

    Require(Run(executable, {"backup", "new", "backup.place"}) == Interrupted);
    Require(std::filesystem::remove(Old / "save.blocks"));
    Require(Run(executable, {"check", "old"}) == 0);
    Require(!std::filesystem::exists(Backup / "save.blocks"));
    Require(Run(executable, {"restore", "old"}) == 0);
    NoCopies();

#ifndef _WIN32
    if (geteuid() != 0) {
        Start(executable);
        const auto payload = Backup / "save/nested/data.bin";
        const auto payloadBytes = Read(payload);
        std::filesystem::permissions(payload, std::filesystem::perms::none);
        Require(Run(executable, {"check", "invalid"}) == 0);
        std::filesystem::permissions(payload, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
        Require(Read(payload) == payloadBytes);
        Write("_sd/kept/live-only", "not in the backup");
        const auto unreadLive = Tree("_sd/kept");
        const auto unreadParam = Read("_sd/kept.param");
        const auto unreadBlocks = Read("_sd/kept.blocks");
        std::filesystem::permissions(payload, std::filesystem::perms::none);
        Require(Run(executable, {"restore-failed", "old"}) == 0);
        std::filesystem::permissions(payload, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
        Require(Tree("_sd/kept") == unreadLive && Read("_sd/kept.param") == unreadParam && Read("_sd/kept.blocks") == unreadBlocks);
        Require(Read(payload) == payloadBytes);
        Require(Run(executable, {"check", "old"}) == 0);
        Require(Run(executable, {"restore", "old"}) == 0);
    }
#endif
}

void Published(const std::filesystem::path& executable) {
    Start(executable);
    Require(Run(executable, {"backup", "new"}) == 0);
    const auto complete = Tree(Backup);
    Write(Old / "remaining", "interrupted cleanup");
    Write(Staged / "incomplete", "uncommitted staging");
    Require(Run(executable, {"check", "new"}) == 0);
    Require(Tree(Backup) == complete);
    NoCopies();
    Start(executable);
    Require(Run(executable, {"backup", "new", "backup.cleanup"}) == Interrupted);
    const auto committed = Tree(Backup);
    Require(std::filesystem::exists(Old));
    Require(Run(executable, {"check", "new"}) == 0);
    Require(Tree(Backup) == committed);
    NoCopies();
    std::filesystem::create_directories(Old / "partially-deleted");
    Write(Old / "remaining", "old cleanup was interrupted");
    Write(Staged / "incomplete", "uncommitted staging");
    Require(Run(executable, {"check", "new", "backup.recover.cleanup"}) == Interrupted);
    Require(Tree(Backup) == committed);
    Require(Run(executable, {"check", "new"}) == 0);
    Require(Tree(Backup) == committed);
    NoCopies();
}

void Unpublished(const std::filesystem::path& executable) {
    Clean();
    Require(Run(executable, {"backup", "new", "backup.place"}) == Interrupted);
    Require(!std::filesystem::exists(Backup) && !std::filesystem::exists(Old) && std::filesystem::exists(Staged));
    Require(Run(executable, {"check", "missing"}) == 0);
    NoCopies();
    Require(Run(executable, {"backup", "new"}) == 0);
    Require(Run(executable, {"check", "new"}) == 0);
}

void ObstructedBackup(const std::filesystem::path& executable) {
    for (const char* call : {"1", "2", "3", "4", "5", "7"}) {
        const auto original = Start(executable);
        Require(Run(executable, {"backup-obstructed", "new", "backup.copy", "obstruct", call}) == 0);
        Require(Tree(Backup) == original);
        NoCopies();
        Require(Run(executable, {"check", "old"}) == 0);
        Require(Run(executable, {"backup", "new"}) == 0);
        Require(Run(executable, {"check", "new"}) == 0);
    }
}

void ObstructedRestore(const std::filesystem::path& executable) {
    const std::array<const char*, 3> restoreSteps[] = {
        {"transaction.copy", "obstruct", "1"}, {"transaction.copy", "obstruct", "2"}, {"transaction.copy", "obstruct", "3"},
        {"transaction.copy", "obstruct", "4"}, {"transaction.copy", "obstruct", "5"}, {"transaction.copy", "obstruct", "6"},
        {"transaction.begin", "fail", "1"}, {"transaction.aside", "fail", "1"}, {"transaction.aside", "fail", "2"},
        {"transaction.aside", "fail", "3"}, {"transaction.place", "fail", "1"}, {"transaction.place", "fail", "2"},
        {"transaction.place", "fail", "3"}, {"transaction.complete", "fail", "1"}};
    for (const auto& [step, mode, call] : restoreSteps) {
        const auto original = Start(executable);
        Write("_sd/kept/live-only", "not in the backup");
        const auto live = Tree("_sd/kept");
        const auto param = Read("_sd/kept.param");
        const auto blocks = Read("_sd/kept.blocks");
        Require(Run(executable, {"restore-failed", "old", step, mode, call}) == 0);
        Require(Tree("_sd/kept") == live && Read("_sd/kept.param") == param && Read("_sd/kept.blocks") == blocks);
        Require(Tree(Backup) == original);
        NoRestoreCopies();
        Require(Run(executable, {"restore", "old"}) == 0);
        Require(Tree("_sd/kept") == Tree(Backup / "save"));
        Require(Read("_sd/kept.param") == Read(Backup / "save.param") && Read("_sd/kept.blocks") == Read(Backup / "save.blocks"));
    }
}

#ifndef _WIN32
void Looped(const std::filesystem::path& executable) {
    const auto original = Start(executable);
    const auto param = Read("_sd/kept.param");
    const auto blocks = Read("_sd/kept.blocks");
    std::filesystem::remove_all("_sd/kept");
    std::filesystem::create_symlink("kept", "_sd/kept");
    Require(Run(executable, {"restore-failed", "old"}) == 0);
    Require(Run(executable, {"delete", "invalid"}) == 0);
    Require(std::filesystem::is_symlink("_sd/kept"));
    Require(Read("_sd/kept.param") == param && Read("_sd/kept.blocks") == blocks);
    NoRestoreCopies();
    Require(Tree(Backup) == original);
    NoCopies();
}
#endif

bool Links(const std::filesystem::path& executable) {
    const auto original = Start(executable);
    Require(Run(executable, {"backup", "new", "backup.place"}) == Interrupted);
    const auto victim = std::filesystem::absolute("victim");
    std::filesystem::rename(Old, victim);
    std::error_code error;
    std::filesystem::create_directory_symlink(victim, Old, error);
    if (error) {
        std::filesystem::rename(victim, Old);
        std::fprintf(stderr, "directory symlink unavailable: %s\n", error.message().c_str());
        return false;
    }
    const auto staged = Tree(Staged);
    Require(Run(executable, {"check", "invalid"}) == 0);
    Require(Tree(victim) == original && Tree(Staged) == staged && std::filesystem::is_symlink(Old));
    std::filesystem::remove(Old);
    std::filesystem::rename(victim, Old);
    Require(Run(executable, {"check", "old"}) == 0);
    Require(Tree(Backup) == original);
    NoCopies();
    return true;
}

}

int main(int argc, char** argv) {
    try {
        if (argc >= 4 && std::strcmp(argv[1], "--child") == 0) return Child(argc, argv);
        Require(argc == 2);
        const auto executable = std::filesystem::absolute(ArgumentPath(argv, 0));
        const auto previous = std::filesystem::current_path();
        std::random_device random;
        const auto root = std::filesystem::temp_directory_path() / ("anyps5-backup-recovery-" + std::to_string(random()) + "-" + std::to_string(random()));
        Require(std::filesystem::create_directory(root));
        std::filesystem::current_path(root);
        Write("sce_sys/param.json", "{\"titleId\":\"PPSA00000\",\"localizedParameters\":{\"en-US\":{\"titleName\":\"Recovery fixture\"}}}");
        const std::string operation = argv[1];
        int result = 0;
        if (operation == "transactions") CheckTransactionRestart(executable);
        else if (operation == "replacement") InterruptedReplacement(executable);
        else if (operation == "recovery") InterruptedRecovery(executable);
        else if (operation == "failure") RecoveryFailure(executable);
        else if (operation == "retry") Retry(executable);
        else if (operation == "restore") Restore(executable);
        else if (operation == "interrupted_restore") InterruptedRestore(executable);
        else if (operation == "restore_readers") RestoreReaders(executable);
        else if (operation == "restore_sidecars") RestoreSidecars(executable);
        else if (operation == "delete") Delete(executable);
#ifndef _WIN32
        else if (operation == "delete_failure") {
            if (geteuid() == 0) result = 77;
            else DeleteFailure(executable);
        }
        else if (operation == "looped") Looped(executable);
#else
        else if (operation == "held_files") HeldFiles(executable);
        else if (operation == "held_publication_lock") HeldPublicationLock();
#endif
        else if (operation == "rollback") Rollback(executable);
        else if (operation == "delete_sidecar_failure") DeleteSidecarFailure(executable);
        else if (operation == "invalid") Invalid(executable);
        else if (operation == "integrity") Integrity(executable);
        else if (operation == "published") Published(executable);
        else if (operation == "unpublished") Unpublished(executable);
        else if (operation == "obstructed_backup") ObstructedBackup(executable);
        else if (operation == "obstructed_restore") ObstructedRestore(executable);
        else if (operation == "links") result = Links(executable) ? 0 : 77;
        else throw std::runtime_error("unknown backup recovery operation");
        std::filesystem::current_path(previous);
        std::filesystem::remove_all(root);
        return result;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
