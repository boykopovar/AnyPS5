#include "prx/libSceNpUniversalDataSystem/include/Api.hpp"
#include "prx/libSceNpTrophy2/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNpTrophy2/include/NpTrophy2Types.hpp"
#include "prx/libSceNpTrophy2/include/TrophyStore.hpp"
#include "tests/ExportLookup.hpp"
#include "tests/CommandLineArgument.hpp"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
#include <utility>
#include <vector>

struct NpUniversalDataSystemEvent;
struct NpUniversalDataSystemEventPropertyObject;

static constexpr int InitialUser = 0x10000000;
static constexpr int InvalidTrophyId = static_cast<int>(0x8055390Au);
static constexpr int IconFileNotFound = static_cast<int>(0x80553911u);
static constexpr int InvalidGroupId = static_cast<int>(0x8055390Bu);

static const char TropConf[] = R"({"defaultLanguage":"en-US","trophies":[
    {"id":"0","grade":"P"},
    {"id":"1","grade":"G","platinumTrophyId":"0","unlockCondition":{"udsStatId":"10","comparator":"ge","targetValue":"10","progressive":false}},
    {"id":"2","grade":"S","platinumTrophyId":"0","unlockCondition":{"udsStatId":"20","comparator":"gt","targetValue":"100"}},
    {"id":"3","grade":"B","platinumTrophyId":"0","unlockCondition":{"udsStatId":"30","comparator":"le","targetValue":"5"}},
    {"id":"4","grade":"B","platinumTrophyId":"0","unlockCondition":{"udsStatId":"30","comparator":"lt","targetValue":"3"}},
    {"id":"5","grade":"B","platinumTrophyId":"0","unlockCondition":{"udsStatId":"40","comparator":"ge","targetValue":"5","progressive":true}},
    {"id":"6","grade":"B","groupId":"1","hidden":true,"hasReward":true},
    {"id":"7","grade":"B","groupId":"1"}
]})";

static const char TropMeta[] = R"({"metadata":{"titleMetadata":{"name":"Synthetic Game"},
    "trophyMetadata":[{"id":"0","name":"All of them"},{"id":"1","name":"Ten","detail":"Reach ten"},{"id":"5","name":"Five steps"},
                      {"id":"6","name":"Secret","detail":"A hidden one","reward":"A hat"}],
    "groupMetadata":[{"id":"1","name":"Expansion"}]}})";

static void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

template <typename TCall>
static bool ThrowsInvalidArgument(TCall call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

template <typename TCall>
static bool ThrowsRuntimeError(TCall call) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

static void PutBigEndian(std::string& data, std::size_t offset, std::uint64_t value, std::size_t size) {
    for (std::size_t i = 0; i < size; ++i) data[offset + i] = static_cast<char>((value >> (8 * (size - 1 - i))) & 0xFF);
}

static std::string Ucp(const std::vector<std::pair<std::string, std::string>>& files) {
    std::size_t offset = 0x60 + files.size() * 0x40;
    std::size_t size = offset;
    for (const auto& file : files) size += file.second.size();
    std::string data(size, '\0');
    PutBigEndian(data, 0, 0xB228C60A, 4);
    PutBigEndian(data, 4, 1, 4);
    PutBigEndian(data, 8, size, 8);
    PutBigEndian(data, 0x10, files.size(), 4);
    PutBigEndian(data, 0x14, 0x40, 4);
    std::size_t entry = 0x60;
    for (const auto& [name, contents] : files) {
        data.replace(entry, name.size(), name);
        PutBigEndian(data, entry + 0x20, offset, 8);
        PutBigEndian(data, entry + 0x28, contents.size(), 8);
        data.replace(offset, contents.size(), contents);
        offset += contents.size();
        entry += 0x40;
    }
    return data;
}

static void Write(const std::filesystem::path& path, const std::string& text) {
    std::filesystem::create_directories(path.parent_path());
    std::FILE* file = std::fopen(path.string().c_str(), "wb");
    Require(file != nullptr, "a test file was not created");
    const bool written = std::fwrite(text.data(), 1, text.size(), file) == text.size();
    Require(std::fclose(file) == 0 && written, "a test file was not written");
}

static void PostUnlock(int trophyId) {
    static int context = 0;
    static int handle = 0;
    if (context == 0) {
        Require(sceNpUniversalDataSystemCreateContext(&context, InitialUser, 0, 0) == 0, "UDS context was not created");
        Require(sceNpUniversalDataSystemCreateHandle(&handle) == 0, "UDS handle was not created");
        Require(sceNpUniversalDataSystemRegisterContext(context, handle, 0) == 0, "UDS context was not registered");
    }
    NpUniversalDataSystemEventPropertyObject* properties = nullptr;
    Require(sceNpUniversalDataSystemCreateEventPropertyObject(&properties) == 0, "property object was not created");
    Require(sceNpUniversalDataSystemEventPropertyObjectSetInt32(properties, "_trophy_id", trophyId) == 0, "trophy id was not set");
    NpUniversalDataSystemEvent* event = nullptr;
    Require(sceNpUniversalDataSystemCreateEvent("_UnlockTrophy", properties, &event, nullptr) == 0, "event was not created");
    Require(sceNpUniversalDataSystemPostEvent(context, handle, event, 0) == 0, "event was not posted");
    Require(sceNpUniversalDataSystemDestroyEvent(event) == 0, "event was not destroyed");
    Require(sceNpUniversalDataSystemDestroyEventPropertyObject(properties) == 0, "property object was not destroyed");
}

static int TrophyContext(std::uint32_t serviceLabel) {
    int context = 0;
    Require(sceNpTrophy2CreateContext(&context, InitialUser, serviceLabel, 0) == 0, "trophy context was not created");
    return context;
}

static NpTrophy2Data Trophy(int context, int trophyId, NpTrophy2Details* details = nullptr) {
    NpTrophy2Data data{};
    Require(sceNpTrophy2GetTrophyInfo(context, 1, trophyId, details, &data) == 0, "trophy info was not returned");
    Require(data.trophy_id == trophyId, "trophy info is for another trophy");
    return data;
}

static NpTrophy2GameData Game(int context, NpTrophy2GameDetails* details = nullptr) {
    NpTrophy2GameData data{};
    Require(sceNpTrophy2GetGameInfo(context, 1, details, &data) == 0, "game info was not returned");
    return data;
}

struct Unlocks {
    std::vector<std::int32_t> trophies;
};

static void Remember(void* context, const NpTrophy2Unlock& unlock) {
    Require(unlock.gameTitle == "Synthetic Game", "the unlock did not carry the localized game title");
    if (unlock.trophyId == 1) Require(unlock.trophyName == "Ten" && unlock.grade == 2 && unlock.icon == "trophy 1 icon", "the gold unlock has the wrong metadata");
    if (unlock.trophyId == 0) Require(unlock.trophyName == "All of them" && unlock.grade == 1 && unlock.icon.empty(), "the platinum unlock has the wrong metadata");
    Require(unlock.titleId == "PPSA00000" && unlock.userId == InitialUser && unlock.serviceLabel == 0 && unlock.tick != 0, "an unlock does not carry its title, user, label and time");
    static_cast<Unlocks*>(context)->trophies.push_back(unlock.trophyId);
}

static void ReportTrophyData(int context) {
    NpTrophy2GameDetails game{};
    const auto progress = Game(context, &game);
    Require(std::strcmp(game.title, "Synthetic Game") == 0 && game.num_groups == 2 && game.num_trophies == 8 && game.num_platinum == 1 && game.num_gold == 1 && game.num_silver == 1 && game.num_bronze == 5,
            "the game details are not the title's");
    Require(progress.unlocked_trophies == 0 && progress.progress_percentage == 0, "the game has unlocks before any event");

    NpTrophy2Details details{};
    Trophy(context, 1, &details);
    Require(std::strcmp(details.name, "Ten") == 0 && std::strcmp(details.description, "Reach ten") == 0 && details.trophy_grade == 2 && details.group_id == -1 && !details.hidden &&
                details.target.type == 0 && details.target.value == 0,
            "trophy 1 does not report its name, grade and group");
    Trophy(context, 6, &details);
    Require(std::strcmp(details.name, "Secret") == 0 && std::strcmp(details.reward, "A hat") == 0 && details.trophy_grade == 4 && details.group_id == 1 && details.hidden && details.has_reward,
            "trophy 6 does not report its hidden flag, reward and group");
    Trophy(context, 0, &details);
    Require(details.trophy_grade == 1 && std::strcmp(details.name, "All of them") == 0, "the platinum is not reported");
    const auto steps = Trophy(context, 5, &details);
    Require(details.target.type == 1 && details.target.value == 5 && !steps.unlocked && steps.progress.type == 1 && steps.progress.value == 0, "the progressive trophy does not report its target");
    const auto untouched = [](const void* bytes, std::size_t size) {
        const auto* first = static_cast<const unsigned char*>(bytes);
        return std::all_of(first, first + size, [](unsigned char byte) { return byte == 0x5a; });
    };
    for (const int unknownId : {8, 99, -1}) {
        NpTrophy2Details unknownDetails{};
        NpTrophy2Data unknown{};
        std::memset(&unknownDetails, 0x5a, sizeof(unknownDetails));
        std::memset(&unknown, 0x5a, sizeof(unknown));
        Require(sceNpTrophy2GetTrophyInfo(context, 1, unknownId, &unknownDetails, &unknown) == InvalidTrophyId, "a trophy that is not in the package did not return the invalid trophy id error");
        Require(untouched(&unknownDetails, sizeof(unknownDetails)) && untouched(&unknown, sizeof(unknown)), "a trophy that is not in the package wrote its details or data");
    }

    std::vector<NpTrophy2Details> list(10);
    std::vector<NpTrophy2Data> listed(10);
    std::uint32_t count = 0;
    Require(sceNpTrophy2GetTrophyInfoArray(context, 1, 0, 10, list.data(), listed.data(), &count) == 0 && count == 8, "the trophy list does not hold every trophy");
    for (std::uint32_t i = 0; i < count; ++i) Require(list[i].trophy_id == static_cast<int>(i) && listed[i].trophy_id == static_cast<int>(i), "the trophy list is not in id order");
    Require(std::strcmp(list[5].name, "Five steps") == 0 && listed[5].progress.type == 1, "the trophy list does not carry names and progress");
    Require(sceNpTrophy2GetTrophyInfoArray(context, 1, 6, 5, list.data(), nullptr, &count) == 0 && count == 2 && list[0].trophy_id == 6 && list[1].trophy_id == 7,
            "the trophy list does not start at its offset");
    Require(sceNpTrophy2GetTrophyInfoArray(context, 1, 8, 5, nullptr, listed.data(), &count) == 0 && count == 0, "the trophy list goes past its end");

    NpTrophy2GroupDetails group{};
    NpTrophy2GroupData groupData{};
    Require(sceNpTrophy2GetGroupInfo(context, 1, 1, &group, &groupData) == 0 && std::strcmp(group.title, "Expansion") == 0 && group.num_trophies == 2 && group.num_bronze == 2 && groupData.group_id == 1,
            "group 1 is not reported");
    for (const int unknownId : {2, 7, -2}) {
        NpTrophy2GroupDetails unknownDetails{};
        NpTrophy2GroupData unknown{};
        std::memset(&unknownDetails, 0x5a, sizeof(unknownDetails));
        std::memset(&unknown, 0x5a, sizeof(unknown));
        Require(sceNpTrophy2GetGroupInfo(context, 1, unknownId, &unknownDetails, &unknown) == InvalidGroupId, "a group that is not in the package did not return the invalid group id error");
        Require(untouched(&unknownDetails, sizeof(unknownDetails)) && untouched(&unknown, sizeof(unknown)), "a group that is not in the package wrote its details or data");
    }
    std::vector<NpTrophy2GroupDetails> groups(4);
    Require(sceNpTrophy2GetGroupInfoArray(context, 1, 0, 4, groups.data(), nullptr, &count) == 0 && count == 2 && groups[0].group_id == -1 && std::strcmp(groups[0].title, "Synthetic Game") == 0 &&
                groups[0].num_trophies == 6 && groups[1].group_id == 1,
            "the group list does not hold the base game and group 1");
}

using IconCall = int (*)(int context, std::int32_t id, void* buffer, std::size_t* size);

static int GameIcon(int context, std::int32_t, void* buffer, std::size_t* size) {
    return sceNpTrophy2GetGameIcon(context, 1, buffer, size);
}

static int GroupIcon(int context, std::int32_t id, void* buffer, std::size_t* size) {
    return sceNpTrophy2GetGroupIcon(context, 1, id, buffer, size);
}

static int TrophyIcon(int context, std::int32_t id, void* buffer, std::size_t* size) {
    return sceNpTrophy2GetTrophyIcon(context, 1, id, buffer, size);
}

static int RewardIcon(int context, std::int32_t id, void* buffer, std::size_t* size) {
    return sceNpTrophy2GetRewardIcon(context, 1, id, buffer, size);
}

static bool IconIs(IconCall call, int context, std::int32_t id, const std::string& icon) {
    std::size_t size = 0;
    if (call(context, id, nullptr, &size) != 0 || size != icon.size()) return false;
    std::string buffer(icon.size() + 4, '\x5a');
    size = buffer.size();
    if (call(context, id, buffer.data(), &size) != 0 || size != icon.size()) return false;
    return buffer.compare(0, icon.size(), icon) == 0 && buffer.substr(icon.size()) == std::string(4, '\x5a');
}

static bool IconMissing(IconCall call, int context, std::int32_t id) {
    std::size_t size = 1234;
    char buffer[8] = {};
    return call(context, id, nullptr, &size) == IconFileNotFound && size == 0 && call(context, id, buffer, nullptr) == IconFileNotFound;
}

static void ReportIcons(int context) {
    Require(IconIs(GameIcon, context, 0, "game icon") && IconIs(GroupIcon, context, 1, "group icon") && IconIs(TrophyIcon, context, 1, "trophy 1 icon"),
            "the game, group 1 or trophy 1 icon was not the package's file");
    Require(IconMissing(GroupIcon, context, -1) && IconMissing(GroupIcon, context, 7) && IconMissing(TrophyIcon, context, 2) && IconMissing(TrophyIcon, context, 99) &&
                IconMissing(RewardIcon, context, 1),
            "an icon that is not in the package was reported");
    char small[4] = {};
    std::size_t smallSize = sizeof(small);
    Require(ThrowsRuntimeError([context, &small, &smallSize] { sceNpTrophy2GetGameIcon(context, 1, small, &smallSize); }), "an icon was copied into a buffer too small for it");
    Require(ThrowsInvalidArgument([context] { sceNpTrophy2GetTrophyIcon(context, 1, 1, nullptr, nullptr); }), "an icon was reported without a size to write");
    auto* const unwritable = reinterpret_cast<std::size_t*>(0x10);
    char buffer[64] = {};
    errno = 71;
    Require(ThrowsInvalidArgument([context, unwritable] { sceNpTrophy2GetGameIcon(context, 1, nullptr, unwritable); }) &&
                ThrowsInvalidArgument([context, unwritable] { sceNpTrophy2GetGroupIcon(context, 1, 7, nullptr, unwritable); }) &&
                ThrowsInvalidArgument([context, unwritable, &buffer] { sceNpTrophy2GetTrophyIcon(context, 1, 1, buffer, unwritable); }) &&
                ThrowsInvalidArgument([context, unwritable] { sceNpTrophy2GetRewardIcon(context, 1, 1, nullptr, unwritable); }) && errno == 71,
            "an icon size was read or written through a pointer that is not guest memory, or errno changed");
    std::size_t capacity = 4096;
    errno = 71;
    Require(ThrowsInvalidArgument([context, &capacity] { sceNpTrophy2GetGameIcon(context, 1, reinterpret_cast<void*>(0x10), &capacity); }) && capacity == 4096 && errno == 71,
            "an icon was copied to a buffer that is not guest memory, its size was written, or errno changed");
    std::size_t hiddenSize = 0;
    Require(ThrowsRuntimeError([context, &hiddenSize] { sceNpTrophy2GetTrophyIcon(context, 1, 6, nullptr, &hiddenSize); }) &&
                ThrowsRuntimeError([context, &hiddenSize] { sceNpTrophy2GetRewardIcon(context, 1, 6, nullptr, &hiddenSize); }),
            "the icon of a hidden trophy that is locked was given out");
}

static void PostUnlocks(int context) {
    Unlocks unlocks;
    const auto listener = NpTrophy2AddUnlockListener_nid_no_patch(Remember, &unlocks);
    for (const int trophyId : {1, 2, 3, 6}) PostUnlock(trophyId);
    const auto partway = Game(context);
    Require(!Trophy(context, 0).unlocked && partway.unlocked_trophies == 4 && partway.unlocked_gold == 1 && partway.unlocked_silver == 1 && partway.unlocked_bronze == 2 &&
                partway.progress_percentage == (6 + 2 + 2) * 100 / (6 + 2 + 5),
            "the game does not count the unlocks by grade");
    PostUnlock(4);
    Require(!Trophy(context, 0).unlocked, "the platinum unlocked before every trophy that names it");
    for (const int trophyId : {5, 0, 42}) PostUnlock(trophyId);
    const auto refused = Game(context);
    Require(!Trophy(context, 5).unlocked && !Trophy(context, 0).unlocked && refused.unlocked_trophies == 5 && refused.unlocked_platinum == 0 && refused.unlocked_bronze == 3 &&
                refused.progress_percentage == (6 + 2 + 3) * 100 / (6 + 2 + 5),
            "a progressive, platinum or unknown trophy posted through UDS unlocked, or changed the counts");
    NpTrophy2RemoveUnlockListener_nid_no_patch(listener);
    Require(unlocks.trophies == (std::vector<std::int32_t>{1, 2, 3, 6, 4}), "the listener did not see each posted unlock once, in order, or saw a refused one");
    Require(IconIs(TrophyIcon, context, 6, "secret icon") && IconIs(RewardIcon, context, 6, "hat icon"), "the icon or reward icon of a hidden trophy was not given out once it unlocked");
}

static void ReportPlaceholders() {
    for (const std::uint32_t serviceLabel : {1u, 2u}) {
        const auto context = TrophyContext(serviceLabel);
        NpTrophy2GameDetails game{};
        Game(context, &game);
        NpTrophy2Details details{};
        Trophy(context, 12, &details);
        std::uint32_t count = 0;
        NpTrophy2Data listed{};
        Require(std::strcmp(game.title, "Game") == 0 && std::strcmp(details.name, "Trophy") == 0 &&
                    sceNpTrophy2GetTrophyInfoArray(context, 1, 0, 10, nullptr, &listed, &count) == 0 && count == 1,
                "a missing or malformed trophy package does not leave the placeholders");
        Require(IconMissing(GameIcon, context, 0) && IconMissing(TrophyIcon, context, 1), "a missing or malformed trophy package reported an icon");
    }
}

static void ReportExportLinked() {
    auto* volatile linked = &sceNpUniversalDataSystemIntInitialize;
    Require(linked != nullptr, "sceNpUniversalDataSystemIntInitialize is not linked");
}

static void ResolveInternalExports(const std::filesystem::path& path) {
    struct Export {
        int (APS5_VABI* function)(void);
        const char* name;
    };
    const Export exports[] = {
        {sceNpUniversalDataSystemIntAbortHandle, "sceNpUniversalDataSystemIntAbortHandle"},
        {sceNpUniversalDataSystemIntCheckNetSyncTitles, "sceNpUniversalDataSystemIntCheckNetSyncTitles"},
        {sceNpUniversalDataSystemIntCreateContext, "sceNpUniversalDataSystemIntCreateContext"},
        {sceNpUniversalDataSystemIntCreateHandle, "sceNpUniversalDataSystemIntCreateHandle"},
        {sceNpUniversalDataSystemIntDeleteAllData, "sceNpUniversalDataSystemIntDeleteAllData"},
        {sceNpUniversalDataSystemIntDeleteUserDataWithServerData, "sceNpUniversalDataSystemIntDeleteUserDataWithServerData"},
        {sceNpUniversalDataSystemIntDestroyContext, "sceNpUniversalDataSystemIntDestroyContext"},
        {sceNpUniversalDataSystemIntDestroyHandle, "sceNpUniversalDataSystemIntDestroyHandle"},
        {sceNpUniversalDataSystemIntNetSyncTitles, "sceNpUniversalDataSystemIntNetSyncTitles"},
        {sceNpUniversalDataSystemIntTerminate, "sceNpUniversalDataSystemIntTerminate"},
    };
    Require(ExportsResolveByName(path, exports, "sceNpUniversalDataSystemIntNotExported"),
            "the internal exports do not all resolve by name");
}

int main(int argc, char** argv) {
    const NpUniversalDataSystemInitParam udsInit{sizeof(NpUniversalDataSystemInitParam), 0x10000};
    Require(sceNpUniversalDataSystemInitialize(&udsInit) == 0, "UDS was not initialized");
    const auto previous = std::filesystem::current_path();
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-trophy-data-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(root);
    std::filesystem::current_path(root);
    Write("app0/sce_sys/param.json", R"({"titleId":"PPSA00000","localizedParameters":{"en-US":{"titleName":"Example"}}})");
    Write("app0/sce_sys/trophy2/trophy00.ucp", Ucp({{"tropconf.json", TropConf}, {"tropmeta_en-US.json", TropMeta}, {"icon0_en-US.png", "game icon"}, {"gr0001_en-US.png", "group icon"},
                                                    {"trop0001.png", "trophy 1 icon"}, {"trop0006.png", "secret icon"}, {"reward0006.png", "hat icon"}}));
    Write("app0/sce_sys/trophy2/trophy02.ucp", "not a package");

    const auto context = TrophyContext(0);
    ReportTrophyData(context);
    ReportIcons(context);
    PostUnlocks(context);
    ReportPlaceholders();
    ReportExportLinked();
    ResolveInternalExports(argc > 1 ? ArgumentPath(argv, 1) : std::filesystem::path());

    std::filesystem::current_path(previous);
    std::filesystem::remove_all(root);
    std::puts("Trophy data tests passed");
    return 0;
}
