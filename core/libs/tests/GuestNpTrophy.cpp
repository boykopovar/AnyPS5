#include "tests/AppArchiveFixture.hpp"
#include "prx/libSceNpTrophy/include/Api.hpp"
#include <cerrno>
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cerrno>
#include <climits>
#include <cstdint>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#ifdef _WIN32
#include <process.h>
#endif
#include <string>
#include <vector>

namespace {

constexpr int InvalidArgument = static_cast<int>(0x80551604u);
constexpr int InsufficientBuffer = static_cast<int>(0x80551605u);
constexpr int Abort = static_cast<int>(0x80551607u);
constexpr int InvalidHandle = static_cast<int>(0x80551608u);
constexpr int InvalidContext = static_cast<int>(0x80551609u);
constexpr int InvalidTrophyId = static_cast<int>(0x8055160au);
constexpr int AlreadyUnlocked = static_cast<int>(0x8055160cu);
constexpr int NotRegistered = static_cast<int>(0x8055160fu);
constexpr int AlreadyRegistered = static_cast<int>(0x80551610u);
constexpr int ContextAlreadyExists = static_cast<int>(0x80551613u);
constexpr int InvalidTrpFileFormat = static_cast<int>(0x80551616u);
constexpr int TitleConfNotInstalled = static_cast<int>(0x80551626u);
constexpr int TrophyNotUnlocked = static_cast<int>(0x8055161au);
constexpr int InvalidGroupId = static_cast<int>(0x8055160bu);
constexpr int IconFileNotFound = static_cast<int>(0x80551614u);

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "NpTrophy: %s\n", message);
        std::abort();
    }
}

void PutBigEndian(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint64_t value, int width) {
    for (int i = 0; i < width; ++i) bytes[at + i] = static_cast<std::uint8_t>(value >> (8 * (width - 1 - i)));
}

std::vector<std::uint8_t> Package(const std::vector<std::pair<std::string, std::string>>& files) {
    const std::size_t header = 0x60, entry = 0x40;
    std::vector<std::uint8_t> bytes(header + entry * files.size());
    PutBigEndian(bytes, 0, 0xdca24d00u, 4);
    PutBigEndian(bytes, 0x10, files.size(), 4);
    PutBigEndian(bytes, 0x14, entry, 4);
    for (std::size_t i = 0; i < files.size(); ++i) {
        const auto at = header + entry * i;
        std::memcpy(bytes.data() + at, files[i].first.data(), files[i].first.size());
        PutBigEndian(bytes, at + 32, bytes.size(), 8);
        PutBigEndian(bytes, at + 40, files[i].second.size(), 8);
        bytes.insert(bytes.end(), files[i].second.begin(), files[i].second.end());
    }
    return bytes;
}

void WritePackage(const std::filesystem::path& path, const std::vector<std::pair<std::string, std::string>>& files) {
    const auto bytes = Package(files);
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void PatchPackage(const std::filesystem::path& path, std::size_t at, std::uint64_t value, int width) {
    std::vector<std::uint8_t> bytes(width);
    PutBigEndian(bytes, 0, value, width);
    std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
    file.seekp(static_cast<std::streamoff>(at));
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    Require(static_cast<bool>(file), "patch the trophy package");
}

void TestPackageBounds() {
    const std::filesystem::path path("app0/sce_sys/trophy/trophy02.trp");
    const std::vector<std::pair<std::string, std::string>> files{{"TROPCONF.ESFM", "conf"}, {"ICON0.PNG", "game-icon"}, {"TROP000.PNG", "first"}, {"TROP001.PNG", "second"}};
    WritePackage(path, files);
    const auto fileSize = std::filesystem::file_size(path);
    int handle = 0;
    Require(sceNpTrophyCreateHandle(&handle) == 0, "create a package bounds handle");
    for (const auto& [offset, size] : std::vector<std::pair<std::uint64_t, std::uint64_t>>{
             {fileSize + 1, 0}, {fileSize + 1, 1}, {fileSize, 1}, {fileSize - 1, 2}, {UINT64_MAX, 1}, {1, UINT64_MAX}, {fileSize - 1, UINT64_MAX}}) {
        for (const std::size_t index : {0u, 1u, 3u}) {
            WritePackage(path, files);
            PatchPackage(path, 0x60 + index * 0x40 + 32, offset, 8);
            PatchPackage(path, 0x60 + index * 0x40 + 40, size, 8);
            int context = 0;
            Require(sceNpTrophyCreateContext(&context, 1, 2, 0) == 0, "create a package bounds context");
            Require(sceNpTrophyRegisterContext(context, handle, 0) == InvalidTrpFileFormat, "register a package whose entry extends past the file");
            TrophyFlagArray flags{};
            std::uint32_t count = 0;
            Require(sceNpTrophyGetTrophyUnlockState(context, handle, &flags, &count) == NotRegistered, "a rejected package registered its context");
            WritePackage(path, files);
            Require(sceNpTrophyRegisterContext(context, handle, 0) == 0, "retry registration after repairing the package");
            std::uint64_t iconSize = 0;
            Require(sceNpTrophyGetGameIcon(context, handle, nullptr, &iconSize) == 0 && iconSize == 9, "a rejected package left stale icon metadata");
            Require(sceNpTrophyDestroyContext(context) == 0, "destroy a package bounds context");
        }
    }
    for (const std::uint64_t size : {0u, 4u}) {
        WritePackage(path, files);
        PatchPackage(path, 0x60 + 0x40 + 32, fileSize - size, 8);
        PatchPackage(path, 0x60 + 0x40 + 40, size, 8);
        int context = 0;
        Require(sceNpTrophyCreateContext(&context, 1, 2, 0) == 0 && sceNpTrophyRegisterContext(context, handle, 0) == 0, "an entry ending exactly at EOF was rejected");
        std::uint64_t iconSize = 0;
        Require(sceNpTrophyGetGameIcon(context, handle, nullptr, &iconSize) == 0 && iconSize == size, "the EOF entry has the wrong size");
        if (size != 0) {
            char bytes[4]{};
            Require(sceNpTrophyGetGameIcon(context, handle, bytes, &iconSize) == 0 && std::memcmp(bytes, "cond", 4) == 0, "the EOF entry has the wrong bytes");
        }
        Require(sceNpTrophyDestroyContext(context) == 0, "destroy the EOF entry context");
    }
    WritePackage(path, files);
    PatchPackage(path, 0x10, UINT32_MAX, 4);
    int context = 0;
    Require(sceNpTrophyCreateContext(&context, 1, 2, 0) == 0 && sceNpTrophyRegisterContext(context, handle, 0) == InvalidTrpFileFormat, "a table extending past the file was accepted");
    Require(sceNpTrophyDestroyContext(context) == 0 && sceNpTrophyDestroyHandle(handle) == 0, "destroy the package bounds context and handle");
}

}

int main([[maybe_unused]] int argc, [[maybe_unused]] char** argv) {
    const auto previous = std::filesystem::current_path();
#ifdef _WIN32
    if (argc == 1) {
        const auto executable = std::filesystem::absolute(argv[0]);
        const auto directory = AppArchiveFixture::EnterFreshRoot("anyps5-np-trophy");
        const wchar_t* arguments[] = {L"GuestNpTrophy", L"--archive", nullptr};
        const auto status = _wspawnv(_P_WAIT, executable.c_str(), arguments);
        std::filesystem::current_path(previous);
        std::filesystem::remove_all(directory);
        return status == 0 ? 0 : 1;
    }
    if (argc != 2 || std::strcmp(argv[1], "--archive") != 0) return 2;
    const auto root = previous / "fixture";
    if (!std::filesystem::create_directory(root)) return 2;
    std::filesystem::current_path(root);
#else
    const auto root = AppArchiveFixture::EnterFreshRoot("anyps5-np-trophy");
#endif
    WritePackage(root / "app0/sce_sys/trophy/trophy00.trp", {
        {"TROPCONF.ESFM", "conf"}, {"ICON0.PNG", "game-icon"},
        {"TROP000.PNG", "first"}, {"TROP001.PNG", "second"},
        {"GR2147483647.PN", "truncated"}, {"GR2147483647.PNG", "full"},
    });
    const auto package = Package({{"ICON0.PNG", "game"}, {"GR000.PNG", "group"}, {"TROP000.PNG", "trophy"}});
    AppArchiveFixture::WriteArchive(root / "app0.zar", {
        {"sce_sys/trophy/trophy00.trp", {'x'}},
        {"sce_sys/trophy/trophy03.trp", {package.begin(), package.end()}},
        {"sce_sys/trophy/trophy04.trp", {'x'}},
    });

    int context = 0, handle = 0, missing = 0, platinum = 0;
    Require(sceNpTrophyCreateContext(nullptr, 1, 0, 0) == InvalidArgument, "null context");
    errno = 71;
    Require(sceNpTrophyCreateContext(reinterpret_cast<int*>(0x10), 1, 0, 0) == InvalidArgument, "unwritable context");
    Require(errno == 71, "errno preserved");
    Require(sceNpTrophyCreateContext(&context, 1, 0, 1) == InvalidArgument, "context options");
    Require(sceNpTrophyCreateContext(&context, 1, 0, 0) == 0, "create the context");
    Require(sceNpTrophyCreateContext(&missing, 1, 0, 0) == ContextAlreadyExists, "second context for the same user and label");
    Require(sceNpTrophyCreateHandle(&handle) == 0, "create the handle");
    int archived = 0;
    Require(sceNpTrophyCreateContext(&archived, 1, 3, 0) == 0 && sceNpTrophyRegisterContext(archived, handle, 0) == 0, "register archived package");
    char archivedIcon[8]{};
    std::uint64_t capacity = sizeof(archivedIcon);
    Require(sceNpTrophyGetGameIcon(archived, handle, archivedIcon, &capacity) == 0 && capacity == 4 && std::memcmp(archivedIcon, "game", 4) == 0, "archived game icon");
    capacity = sizeof(archivedIcon);
    Require(sceNpTrophyGetGroupIcon(archived, handle, 0, archivedIcon, &capacity) == 0 && capacity == 5 && std::memcmp(archivedIcon, "group", 5) == 0, "archived group icon");
    capacity = sizeof(archivedIcon);
    Require(sceNpTrophyGetTrophyIcon(archived, handle, 0, archivedIcon, &capacity) == TrophyNotUnlocked, "locked archived trophy");
    Require(sceNpTrophyUnlockTrophy(archived, handle, 0, &platinum) == 0, "unlock archived trophy");
    Require(sceNpTrophyGetTrophyIcon(archived, handle, 0, archivedIcon, &capacity) == 0 && capacity == 6 && std::memcmp(archivedIcon, "trophy", 6) == 0, "archived trophy icon");
    Require(sceNpTrophyDestroyContext(archived) == 0, "destroy archived context");
    Require(sceNpTrophyCreateContext(&archived, 1, 4, 0) == 0 && sceNpTrophyRegisterContext(archived, handle, 0) == InvalidTrpFileFormat, "reject short archived package");
    Require(sceNpTrophyDestroyContext(archived) == 0, "destroy invalid archive context");

    std::uint32_t flags[4] = {}, count = 0;
    Require(sceNpTrophyGetTrophyUnlockState(context, handle, reinterpret_cast<TrophyFlagArray*>(flags), &count) == NotRegistered, "state before registration");
    Require(sceNpTrophyGetTrophyUnlockState(context, handle, nullptr, &count) == InvalidArgument, "null unlock flags");
    Require(sceNpTrophyGetTrophyUnlockState(context, handle, reinterpret_cast<TrophyFlagArray*>(flags), nullptr) == InvalidArgument, "null unlock count");
    Require(sceNpTrophyUnlockTrophy(context, handle, 0, nullptr) == InvalidArgument, "null platinum id");
    GameDetails gameDetails{};
    gameDetails.size = sizeof(gameDetails);
    GroupDetails groupDetails{};
    groupDetails.size = sizeof(groupDetails);
    TrophyDetails trophyDetails{};
    trophyDetails.size = sizeof(trophyDetails);
    char unregisteredIcon[16] = {};
    std::uint64_t unregisteredSize = sizeof(unregisteredIcon);
    Require(sceNpTrophyUnlockTrophy(context, handle, 0, &platinum) == NotRegistered, "unlock before registration");
    Require(sceNpTrophyGetGameIcon(context, handle, unregisteredIcon, &unregisteredSize) == NotRegistered, "game icon before registration");
    Require(sceNpTrophyGetGroupIcon(context, handle, 0, unregisteredIcon, &unregisteredSize) == NotRegistered, "group icon before registration");
    Require(sceNpTrophyGetTrophyIcon(context, handle, 0, unregisteredIcon, &unregisteredSize) == NotRegistered, "trophy icon before registration");
    Require(sceNpTrophyGetGroupInfo(context, handle, -1, &groupDetails, nullptr) == NotRegistered, "group info before registration");
    Require(sceNpTrophyGetTrophyInfo(context, handle, 0, &trophyDetails, nullptr) == NotRegistered, "trophy info before registration");
    Require(sceNpTrophyShowTrophyList(context, handle) == NotRegistered, "trophy list before registration");
    Require(sceNpTrophyRegisterContext(context, handle, 0) == 0, "register the context");
    Require(sceNpTrophyShowTrophyList(context, handle) == 0, "trophy list of a registered context");
    Require(sceNpTrophyShowTrophyList(context + 100, handle) == InvalidContext, "trophy list of an unknown context");
    Require(sceNpTrophyShowTrophyList(context, handle + 100) == InvalidHandle, "trophy list through an unknown handle");
    Require(sceNpTrophyShowTrophyList(context + 100, handle + 100) == InvalidContext, "trophy list checks the context before the handle");
    Require(sceNpTrophyShowTrophyList(-1, handle) == InvalidContext && sceNpTrophyShowTrophyList(context, -1) == InvalidHandle, "trophy list with the invalid ids");
    Require(sceNpTrophyRegisterContext(context, handle, 0) == AlreadyRegistered, "register twice");
    errno = 71;
    Require(sceNpTrophyGetTrophyUnlockState(context, handle, reinterpret_cast<TrophyFlagArray*>(0x10), &count) == InvalidArgument, "unwritable flags rejected");
    Require(sceNpTrophyGetTrophyUnlockState(context, handle, reinterpret_cast<TrophyFlagArray*>(flags), reinterpret_cast<std::uint32_t*>(0x10)) == InvalidArgument, "unwritable count rejected");
    Require(errno == 71, "errno preserved");
    Require(sceNpTrophyGetTrophyUnlockState(context, handle, reinterpret_cast<TrophyFlagArray*>(flags), &count) == 0 && count == 2 && flags[0] == 0, "two trophies, none unlocked");

    std::uint64_t size = 0;
    Require(sceNpTrophyGetGameIcon(context, handle, nullptr, &size) == 0 && size == 9, "game icon size");
    char icon[16] = {};
    size = 4;
    Require(sceNpTrophyGetGameIcon(context, handle, icon, &size) == InsufficientBuffer, "game icon into a short buffer");
    size = sizeof(icon);
    Require(sceNpTrophyGetGameIcon(context, handle, icon, &size) == 0 && size == 9 && std::memcmp(icon, "game-icon", 9) == 0, "game icon bytes");

    size = sizeof(icon);
    Require(sceNpTrophyGetTrophyIcon(context, handle, 1, icon, &size) == TrophyNotUnlocked, "icon of a locked trophy");
    Require(sceNpTrophyUnlockTrophy(context, handle, 2, &platinum) == InvalidTrophyId, "unlock a trophy past the count");
    errno = 71;
    Require(sceNpTrophyUnlockTrophy(context, handle, 1, reinterpret_cast<int*>(0x10)) == InvalidArgument && errno == 71, "an unwritable platinum id was taken");
    int notices = 0;
    NpTrophySetNoticeListener_nid_no_patch([](void* owner, int id, const std::filesystem::path& path, std::uint64_t, std::uint64_t) noexcept {
        *static_cast<int*>(owner) += id == 1 && !path.empty() ? 1 : 100;
    }, &notices);
    Require(sceNpTrophyUnlockTrophy(context, handle, 1, &platinum) == 0 && platinum == -1, "unlock trophy 1");
    Require(sceNpTrophyUnlockTrophy(context, handle, 1, &platinum) == AlreadyUnlocked, "unlock trophy 1 twice");
    NpTrophySetNoticeListener_nid_no_patch(nullptr, &notices);
    Require(notices == 1, "legacy unlock did not send exactly one notice");
    Require(sceNpTrophyGetTrophyUnlockState(context, handle, reinterpret_cast<TrophyFlagArray*>(flags), &count) == 0 && flags[0] == 2u, "trophy 1 unlocked");
    size = sizeof(icon);
    Require(sceNpTrophyGetTrophyIcon(context, handle, 1, icon, &size) == 0 && size == 6 && std::memcmp(icon, "second", 6) == 0, "icon of the unlocked trophy");
    Require(sceNpTrophyGetTrophyIcon(context, handle, 2, icon, &size) == InvalidTrophyId, "icon of a trophy past the count");
    Require(sceNpTrophyGetTrophyIcon(context, handle, -1, icon, &size) == InvalidTrophyId, "icon of a negative trophy id");
    Require(sceNpTrophyGetGroupIcon(context, handle, -1, icon, &size) == InvalidGroupId, "icon of a negative group id");
    Require(sceNpTrophyGetGroupIcon(context, handle, 0, icon, &size) == IconFileNotFound, "icon of a group the package lacks");
    Require(sceNpTrophyGetGroupIcon(context, handle, NP_TROPHY_NUM_MAX - 1, icon, &size) == IconFileNotFound, "icon of the last in-range group id is absent");
    Require(sceNpTrophyGetGroupIcon(context, handle, NP_TROPHY_NUM_MAX, icon, &size) == InvalidGroupId, "icon of a group beyond the maximum id");
    Require(sceNpTrophyGetGroupIcon(context, handle, INT_MAX, icon, &size) == InvalidGroupId, "large group id selected a truncated icon name");
    Require(sceNpTrophyGetGameInfo(context + 100, handle, &gameDetails, nullptr) == InvalidContext, "game info for an unknown context");
    Require(sceNpTrophyGetGameInfo(context, handle + 100, &gameDetails, nullptr) == InvalidHandle, "game info for an unknown handle");
    Require(sceNpTrophyGetGameInfo(context + 100, handle + 100, &gameDetails, nullptr) == InvalidContext, "the context is checked before the handle");
    Require(sceNpTrophyGetGroupIcon(-1, handle, 0, icon, &size) == InvalidContext, "group icon for the invalid context id");
    GroupData badGroupData{};
    badGroupData.size = 1;
    Require(sceNpTrophyGetGroupInfo(context, handle, -1, nullptr, &badGroupData) == InvalidArgument, "invalid group data size");
    TrophyData badTrophyData{};
    badTrophyData.size = 1;
    Require(sceNpTrophyGetTrophyInfo(context, handle, 1, nullptr, &badTrophyData) == InvalidArgument, "invalid trophy data size");
    int saved = -1;
    {
        std::ifstream state(root / "_trophy/trophy00.1");
        state >> saved;
    }
    Require(saved == 1, "unlock state saved for the user");

    std::filesystem::create_directories(root / "_trophy/trophy00.1.tmp");
    bool saveFailed = false;
    try {
        sceNpTrophyUnlockTrophy(context, handle, 0, &platinum);
    } catch (const std::exception&) {
        saveFailed = true;
    }
    std::filesystem::remove_all(root / "_trophy/trophy00.1.tmp");
    Require(saveFailed, "an unlock whose state cannot be written reports the failure");
    Require(sceNpTrophyGetTrophyUnlockState(context, handle, reinterpret_cast<TrophyFlagArray*>(flags), &count) == 0 && flags[0] == 2u, "a failed save leaves the trophy locked");
    Require(sceNpTrophyUnlockTrophy(context, handle, 0, &platinum) == 0, "the unlock succeeds once the state can be written");

    Require(sceNpTrophyCreateContext(&missing, 1, 1, 0) == 0, "context for a label without a package");
    Require(sceNpTrophyRegisterContext(missing, handle, 0) == TitleConfNotInstalled, "register without a trophy package");
    Require(sceNpTrophyCreateHandle(nullptr) == InvalidArgument, "null handle creation");
    errno = 71;
    Require(sceNpTrophyCreateHandle(reinterpret_cast<int*>(0x10)) == InvalidArgument && errno == 71, "unwritable handle creation");
    Require(sceNpTrophyCreateContext(nullptr, 1, 0, 0) == InvalidArgument, "null context creation");
    Require(sceNpTrophyGetGameIcon(context, handle, icon, nullptr) == InvalidArgument, "null game icon size pointer");
    Require(sceNpTrophyGetGroupIcon(context, handle, 0, icon, nullptr) == InvalidArgument, "null group icon size pointer");
    Require(sceNpTrophyGetTrophyIcon(context, handle, 0, icon, nullptr) == InvalidArgument, "null trophy icon size pointer");
    errno = 71;
    Require(sceNpTrophyGetGameIcon(context, handle, nullptr, reinterpret_cast<std::uint64_t*>(0x10)) == InvalidArgument && errno == 71, "unwritable game icon size pointer");
    errno = 71;
    Require(sceNpTrophyGetGameIcon(context, handle, icon, reinterpret_cast<std::uint64_t*>(0x10)) == InvalidArgument && errno == 71, "unreadable game icon size pointer");
    errno = 71;
    Require(sceNpTrophyGetTrophyIcon(context, handle, 1, icon, reinterpret_cast<std::uint64_t*>(0x10)) == InvalidArgument && errno == 71, "unreadable trophy icon size pointer");
    errno = 71;
    Require(sceNpTrophyGetGameInfo(context, handle, reinterpret_cast<GameDetails*>(0x10), nullptr) == InvalidArgument, "unmapped game details refused");
    Require(errno == 71, "errno preserved across unmapped game details");
    errno = 71;
    Require(sceNpTrophyGetGroupInfo(context, handle, 0, reinterpret_cast<GroupDetails*>(0x10), nullptr) == InvalidArgument, "unmapped group details refused");
    Require(errno == 71, "errno preserved across unmapped group details");
    errno = 71;
    Require(sceNpTrophyGetTrophyInfo(context, handle, 0, reinterpret_cast<TrophyDetails*>(0x10), nullptr) == InvalidArgument, "unmapped trophy details refused");
    Require(errno == 71, "errno preserved across unmapped trophy details");
    Require(sceNpTrophyGetGameInfo(context, handle, nullptr, nullptr) == InvalidArgument, "null game info pointers");
    Require(sceNpTrophyGetGroupInfo(context, handle, 0, nullptr, nullptr) == InvalidArgument, "null group info pointers");
    Require(sceNpTrophyGetTrophyInfo(context, handle, 0, nullptr, nullptr) == InvalidArgument, "null trophy info pointers");
    GameDetails badGameDetails{};
    badGameDetails.size = 1;
    Require(sceNpTrophyGetGameInfo(context, handle, &badGameDetails, nullptr) == InvalidArgument, "invalid game details size");
    GroupDetails badGroupDetails{};
    badGroupDetails.size = 1;
    Require(sceNpTrophyGetGroupInfo(context, handle, 0, &badGroupDetails, nullptr) == InvalidArgument, "invalid group details size");
    TrophyDetails badTrophyDetails{};
    badTrophyDetails.size = 1;
    Require(sceNpTrophyGetTrophyInfo(context, handle, 0, &badTrophyDetails, nullptr) == InvalidArgument, "invalid trophy details size");
    Require(sceNpTrophyDestroyHandle(-1) == InvalidHandle, "invalid handle destruction");
    Require(sceNpTrophyDestroyContext(missing) == 0, "destroy the second context");
    int live = 0;
    Require(sceNpTrophyCreateHandle(&live) == 0, "second handle");
    Require(sceNpTrophyAbortHandle(handle) == 0, "abort a live handle");
    size = sizeof(icon);
    Require(sceNpTrophyGetTrophyUnlockState(context, handle, reinterpret_cast<TrophyFlagArray*>(flags), &count) == Abort, "unlock state through an aborted handle");
    Require(sceNpTrophyGetGameIcon(context, handle, icon, &size) == Abort, "game icon through an aborted handle");
    Require(sceNpTrophyUnlockTrophy(context, handle, 0, &platinum) == Abort, "unlock through an aborted handle");
    Require(sceNpTrophyRegisterContext(context, handle, 0) == Abort, "register through an aborted handle");
    Require(sceNpTrophyShowTrophyList(context, handle) == Abort, "trophy list through an aborted handle");
    Require(sceNpTrophyShowTrophyList(context, live) == 0, "trophy list through the other handle");
    Require(sceNpTrophyAbortHandle(handle) == 0, "abort the handle again");
    Require(sceNpTrophyGetTrophyUnlockState(context, live, reinterpret_cast<TrophyFlagArray*>(flags), &count) == 0, "the other handle still works");
    Require(sceNpTrophyDestroyHandle(live) == 0, "destroy the second handle");
    Require(sceNpTrophyAbortHandle(999) == InvalidHandle && sceNpTrophyAbortHandle(-1) == InvalidHandle, "abort an unknown handle");
    Require(sceNpTrophyDestroyHandle(handle) == 0 && sceNpTrophyDestroyContext(context) == 0, "destroy the handle and context");
    Require(sceNpTrophyAbortHandle(handle) == InvalidHandle, "abort a destroyed handle");
    Require(sceNpTrophyDestroyContext(context) == InvalidContext, "destroy the context twice");
    Require(sceNpTrophyShowTrophyList(context, handle) == InvalidContext, "trophy list of a destroyed context");

    TestPackageBounds();

#ifndef _WIN32
    std::filesystem::current_path(previous);
    std::filesystem::remove_all(root);
#endif
    return 0;
}
