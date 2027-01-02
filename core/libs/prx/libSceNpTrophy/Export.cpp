#include "prx/libc/include/general/ExportMacros.hpp"
#include <cerrno>
#include "prx/libSceNpTrophy/include/InventoryExports.hpp"
#include <stdexcept>
#include "prx/libSceNpTrophy/include/Api.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/RenameReplacing.hpp"

namespace {

constexpr int NP_TROPHY_ERROR_INVALID_ARGUMENT = static_cast<int>(0x80551604u);
constexpr int NP_TROPHY_ERROR_INSUFFICIENT_BUFFER = static_cast<int>(0x80551605u);
constexpr int NP_TROPHY_ERROR_ABORT = static_cast<int>(0x80551607u);
constexpr int NP_TROPHY_ERROR_INVALID_HANDLE = static_cast<int>(0x80551608u);
constexpr int NP_TROPHY_ERROR_INVALID_CONTEXT = static_cast<int>(0x80551609u);
constexpr int NP_TROPHY_ERROR_INVALID_TROPHY_ID = static_cast<int>(0x8055160au);
constexpr int NP_TROPHY_ERROR_INVALID_GROUP_ID = static_cast<int>(0x8055160bu);
constexpr int NP_TROPHY_ERROR_TROPHY_ALREADY_UNLOCKED = static_cast<int>(0x8055160cu);
constexpr int NP_TROPHY_ERROR_NOT_REGISTERED = static_cast<int>(0x8055160fu);
constexpr int NP_TROPHY_ERROR_ALREADY_REGISTERED = static_cast<int>(0x80551610u);
constexpr int NP_TROPHY_ERROR_CONTEXT_ALREADY_EXISTS = static_cast<int>(0x80551613u);
constexpr int NP_TROPHY_ERROR_ICON_FILE_NOT_FOUND = static_cast<int>(0x80551614u);
constexpr int NP_TROPHY_ERROR_INVALID_TRP_FILE_FORMAT = static_cast<int>(0x80551616u);
constexpr int NP_TROPHY_ERROR_TROPHY_NOT_UNLOCKED = static_cast<int>(0x8055161au);
constexpr int NP_TROPHY_ERROR_TITLE_CONF_NOT_INSTALLED = static_cast<int>(0x80551626u);
constexpr int NP_TROPHY_INVALID_ID = -1;

constexpr int NP_TROPHY_GRADE_UNKNOWN = 0;
constexpr int NP_TROPHY_BASE_GAME_GROUP_ID = -1;
constexpr std::uint32_t TrpMagic = 0xdca24d00u;
constexpr std::size_t TrpHeaderBytes = 0x60;
constexpr std::size_t TrpEntryBytes = 0x40;

static_assert(sizeof(GameDetails) == 0x4a0);

static_assert(sizeof(GameData) == 0x20);

static_assert(sizeof(GroupDetails) == 0x4a0);

static_assert(sizeof(GroupData) == 0x28);

static_assert(sizeof(TrophyDetails) == 0x498);

static_assert(sizeof(TrophyData) == 0x18);

struct TrpEntry {
    std::uint64_t offset;
    std::uint64_t size;
};

struct PackageIndex {
    bool nonEmpty = false;
    std::optional<TrpEntry> gameIcon;
    std::array<std::optional<TrpEntry>, NP_TROPHY_NUM_MAX> groupIcons{};
    std::array<std::optional<TrpEntry>, NP_TROPHY_NUM_MAX> trophyIcons{};
    int trophies = 0;
    int groups = 0;
};

struct Context {
    int userId;
    std::uint32_t serviceLabel;
    bool registered = false;
    std::filesystem::path package;
    std::optional<AppArchiveNode> archivedPackage;
    std::optional<TrpEntry> gameIcon;
    std::array<std::optional<TrpEntry>, NP_TROPHY_NUM_MAX> groupIcons{};
    std::array<std::optional<TrpEntry>, NP_TROPHY_NUM_MAX> trophyIcons{};
    int trophies = 0;
    int groups = 0;
    std::filesystem::path state;
    TrophyFlagArray unlockedFlags{};
    std::uint32_t unlockedCount = 0;
};

std::mutex g_mutex;
TrophyNoticeListener g_notice = nullptr;
void* g_noticeOwner = nullptr;
std::unordered_map<int, Context> g_contexts;
std::unordered_set<int> g_handles;
std::unordered_set<int> g_abortedHandles;
int g_nextContext = 1;
int g_nextHandle = 1;

std::uint32_t BigEndian32(const std::uint8_t* bytes) {
    return (std::uint32_t{bytes[0]} << 24) | (std::uint32_t{bytes[1]} << 16) | (std::uint32_t{bytes[2]} << 8) | bytes[3];
}

std::uint64_t BigEndian64(const std::uint8_t* bytes) {
    return (std::uint64_t{BigEndian32(bytes)} << 32) | BigEndian32(bytes + 4);
}

bool ParseNumberedPng(std::string_view name, std::string_view prefix, int& index) {
    if (name.size() != prefix.size() + 7 || !name.starts_with(prefix) || !name.ends_with(".PNG")) return false;
    int value = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        const char ch = name[prefix.size() + i];
        if (ch < '0' || ch > '9') return false;
        value = value * 10 + (ch - '0');
    }
    index = value;
    return value >= 0 && value < NP_TROPHY_NUM_MAX;
}

PackageIndex ReadPackageIndex(std::uint64_t fileSize, auto read) {
    if (fileSize < TrpHeaderBytes) return {};
    std::array<std::uint8_t, TrpHeaderBytes> header{};
    if (!read(header) || BigEndian32(header.data()) != TrpMagic) return PackageIndex{};
    const auto count = BigEndian32(header.data() + 0x10);
    if (BigEndian32(header.data() + 0x14) != TrpEntryBytes) return PackageIndex{};
    if (count > (fileSize - TrpHeaderBytes) / TrpEntryBytes) return PackageIndex{};
    PackageIndex index;
    for (std::uint32_t i = 0; i < count; ++i) {
        std::array<std::uint8_t, TrpEntryBytes> entry{};
        if (!read(entry)) return PackageIndex{};
        const char* rawName = reinterpret_cast<const char*>(entry.data());
        const std::string_view name(rawName, strnlen(rawName, 32));
        const TrpEntry contents{BigEndian64(entry.data() + 32), BigEndian64(entry.data() + 40)};
        if (contents.offset > fileSize || contents.size > fileSize - contents.offset) return PackageIndex{};
        index.nonEmpty = true;
        int parsed = 0;
        if (name == "ICON0.PNG") index.gameIcon = contents;
        else if (ParseNumberedPng(name, "GR", parsed)) index.groupIcons[parsed] = contents;
        else if (ParseNumberedPng(name, "TROP", parsed)) index.trophyIcons[parsed] = contents;
    }
    while (index.trophies < NP_TROPHY_NUM_MAX && index.trophyIcons[index.trophies]) ++index.trophies;
    while (index.groups < NP_TROPHY_NUM_MAX && index.groupIcons[index.groups]) ++index.groups;
    return index;
}

std::optional<PackageIndex> ReadPackage(Context& context) {
    context.archivedPackage.reset();
    if (AppArchiveOnly_nid_no_patch(context.package)) {
        AppArchiveNode node{};
        if (!AppArchiveLookup_nid_no_patch(context.package, &node) || node.Directory) return PackageIndex{};
        context.archivedPackage = node;
        return ReadPackageIndex(node.Size, [handle = node.Handle, offset = std::uint64_t{0}](auto& bytes) mutable {
            const auto count = AppArchiveRead_nid_no_patch(handle, offset, bytes.data(), bytes.size());
            offset += count;
            return count == bytes.size();
        });
    }
    std::ifstream file(context.package, std::ios::binary | std::ios::ate);
    if (!file) return std::nullopt;
    const auto end = file.tellg();
    if (end < 0) return PackageIndex{};
    file.seekg(0);
    return ReadPackageIndex(static_cast<std::uint64_t>(end), [&](auto& bytes) {
        return static_cast<bool>(file.read(reinterpret_cast<char*>(bytes.data()), bytes.size()));
    });
}

bool IsUnlocked(const TrophyFlagArray& flags, int id) {
    return (flags.bits[id >> 5] & (1u << (id & 31))) != 0;
}

void LoadState(Context& context) {
    TrophyFlagArray flags{};
    std::uint32_t count = 0;
    std::error_code error;
    const bool exists = std::filesystem::exists(context.state, error);
    if (error) throw std::filesystem::filesystem_error("sceNpTrophy: cannot check the unlock state", context.state, error);
    if (!exists) {
        context.unlockedFlags = {};
        context.unlockedCount = 0;
        return;
    }
    if (!std::filesystem::is_regular_file(context.state, error)) throw std::runtime_error("sceNpTrophy: cannot read the unlock state " + context.state.string());
    std::ifstream file(context.state);
    if (!file) throw std::runtime_error("sceNpTrophy: cannot read the unlock state " + context.state.string());
    for (;;) {
        file >> std::ws;
        if (file.bad()) throw std::runtime_error("sceNpTrophy: cannot read the unlock state " + context.state.string());
        if (file.eof()) break;
        int id = 0;
        if (!(file >> id)) throw std::runtime_error("sceNpTrophy: malformed unlock state " + context.state.string());
        if (id >= 0 && id < context.trophies && !IsUnlocked(flags, id)) {
            flags.bits[id >> 5] |= 1u << (id & 31);
            ++count;
        }
    }
    context.unlockedFlags = flags;
    context.unlockedCount = count;
}

void SaveState(const Context& context, const TrophyFlagArray& flags) {
    const auto directory = context.state.parent_path();
    if (std::filesystem::create_directories(directory)) RecordWrittenPath_nid_no_patch(directory);
    const auto temporary = ResolvePath_nid_no_patch(("/_trophy/" + context.state.filename().string() + ".tmp").c_str());
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        for (std::size_t word = 0; word < 4; ++word) {
            for (std::uint32_t bits = flags.bits[word]; bits != 0; bits &= bits - 1) {
                const int id = static_cast<int>((word << 5) | static_cast<std::size_t>(std::countr_zero(bits)));
                file << id << '\n';
            }
        }
        file.flush();
        if (!file) {
            file.close();
            std::error_code removeError;
            std::filesystem::remove(temporary, removeError);
            throw std::runtime_error("sceNpTrophy: cannot write the unlock state " + temporary.string());
        }
    }
    File::RenameReplacing(temporary, context.state);
    RecordWrittenPath_nid_no_patch(context.state);
}

int Lookup(int contextId, int handle, Context*& context) {
    if (contextId == NP_TROPHY_INVALID_ID) return NP_TROPHY_ERROR_INVALID_CONTEXT;
    if (handle == NP_TROPHY_INVALID_ID) return NP_TROPHY_ERROR_INVALID_HANDLE;
    const auto found = g_contexts.find(contextId);
    if (found == g_contexts.end()) return NP_TROPHY_ERROR_INVALID_CONTEXT;
    if (!g_handles.contains(handle)) return NP_TROPHY_ERROR_INVALID_HANDLE;
    context = &found->second;
    return 0;
}

int LookupLive(int contextId, int handle, Context*& context) {
    if (const int error = Lookup(contextId, handle, context)) return error;
    return g_abortedHandles.contains(handle) ? NP_TROPHY_ERROR_ABORT : 0;
}

int Groups(const Context& context) {
    return context.groups;
}

std::uint32_t Progress(const Context& context) {
    return context.trophies == 0 ? 0u : static_cast<std::uint32_t>(static_cast<std::size_t>(context.unlockedCount) * 100 / static_cast<std::size_t>(context.trophies));
}

int CopyIcon(const Context& context, const std::optional<TrpEntry>& entry, void* buffer, std::uint64_t* size) {
    if (!entry) return NP_TROPHY_ERROR_ICON_FILE_NOT_FOUND;
    const std::uint64_t iconSize = entry->size;
    if (buffer == nullptr) {
        const int savedErrno = errno;
        const bool copied = GuestCopyOut_nid_no_patch(size, &iconSize, sizeof(iconSize));
        errno = savedErrno;
        return copied ? 0 : NP_TROPHY_ERROR_INVALID_ARGUMENT;
    }
    std::uint64_t capacity = 0;
    {
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&capacity, size, sizeof(capacity));
        errno = savedErrno;
        if (!copied) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    }
    if (capacity < iconSize) return NP_TROPHY_ERROR_INSUFFICIENT_BUFFER;
    const GuestArena::HostWrite destination(buffer, entry->size);
    if (!destination.Open()) throw std::runtime_error("sceNpTrophy: the icon buffer is not writable");
    if (context.archivedPackage) {
        if (entry->size && AppArchiveRead_nid_no_patch(context.archivedPackage->Handle, entry->offset, buffer, entry->size) != entry->size)
            return NP_TROPHY_ERROR_INVALID_TRP_FILE_FORMAT;
    } else {
        std::ifstream file(context.package, std::ios::binary);
        file.seekg(static_cast<std::streamoff>(entry->offset));
        if (!file.read(static_cast<char*>(buffer), static_cast<std::streamsize>(entry->size))) return NP_TROPHY_ERROR_INVALID_TRP_FILE_FORMAT;
    }
    const bool copied = GuestCopyOut_nid_no_patch(size, &iconSize, sizeof(iconSize));
    return copied ? 0 : NP_TROPHY_ERROR_INVALID_ARGUMENT;
}

}

extern "C" {

int APS5_VABI sceNpTrophyCreateContext(int* context, int userId, std::uint32_t serviceLabel, std::uint64_t options) {
    if (!context || options != 0) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(g_mutex);
    for (const auto& [id, existing] : g_contexts) {
        if (existing.userId == userId && existing.serviceLabel == serviceLabel) return NP_TROPHY_ERROR_CONTEXT_ALREADY_EXISTS;
    }
    const int id = g_nextContext;
    const bool copied = GuestCopyOut_nid_no_patch(context, &id, sizeof(id));
    if (!copied) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    ++g_nextContext;
    g_contexts[id] = Context{userId, serviceLabel};
    return 0;
}

int APS5_VABI sceNpTrophyDestroyContext(int context) {
    std::lock_guard lock(g_mutex);
    return g_contexts.erase(context) == 1 ? 0 : NP_TROPHY_ERROR_INVALID_CONTEXT;
}

int APS5_VABI sceNpTrophyCreateHandle(int* handle) {
    if (!handle) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(g_mutex);
    const int id = g_nextHandle;
    if (!GuestCopyOut_nid_no_patch(handle, &id, sizeof(id))) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    ++g_nextHandle;
    g_handles.insert(id);
    return 0;
}

int APS5_VABI sceNpTrophyDestroyHandle(int handle) {
    std::lock_guard lock(g_mutex);
    g_abortedHandles.erase(handle);
    return g_handles.erase(handle) == 1 ? 0 : NP_TROPHY_ERROR_INVALID_HANDLE;
}

int APS5_VABI sceNpTrophyAbortHandle(int handle) {
    std::lock_guard lock(g_mutex);
    if (!g_handles.contains(handle)) return NP_TROPHY_ERROR_INVALID_HANDLE;
    g_abortedHandles.insert(handle);
    return 0;
}

int APS5_VABI sceNpTrophyRegisterContext(int contextId, int handle, std::uint64_t options) {
    if (options != 0) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(g_mutex);
    Context* context = nullptr;
    if (const int error = LookupLive(contextId, handle, context)) return error;
    if (context->registered) return NP_TROPHY_ERROR_ALREADY_REGISTERED;
    char name[32];
    std::snprintf(name, sizeof(name), "trophy%02u.trp", context->serviceLabel);
    context->package = ResolveArchivedPath_nid_no_patch((std::string("/app0/sce_sys/trophy/") + name).c_str());
    const auto entries = ReadPackage(*context);
    if (!entries) return NP_TROPHY_ERROR_TITLE_CONF_NOT_INSTALLED;
    if (!entries->nonEmpty) return NP_TROPHY_ERROR_INVALID_TRP_FILE_FORMAT;
    context->gameIcon = entries->gameIcon;
    context->groupIcons = entries->groupIcons;
    context->trophyIcons = entries->trophyIcons;
    context->trophies = entries->trophies;
    context->groups = entries->groups;
    std::snprintf(name, sizeof(name), "trophy%02u.%d", context->serviceLabel, context->userId);
    context->state = ResolvePath_nid_no_patch((std::string("/_trophy/") + name).c_str());
    LoadState(*context);
    context->registered = true;
    return 0;
}

int APS5_VABI sceNpTrophyGetTrophyUnlockState(int contextId, int handle, TrophyFlagArray* flags, std::uint32_t* count) {
    if (!flags || !count) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(g_mutex);
    Context* context = nullptr;
    if (const int error = LookupLive(contextId, handle, context)) return error;
    if (!context->registered) return NP_TROPHY_ERROR_NOT_REGISTERED;
    const TrophyFlagArray localFlags = context->unlockedFlags;
    const std::uint32_t localCount = static_cast<std::uint32_t>(context->trophies);
    const int savedErrno = errno;
    if (!GuestCopyOut_nid_no_patch(flags, &localFlags, sizeof(localFlags)) ||
        !GuestCopyOut_nid_no_patch(count, &localCount, sizeof(localCount))) {
        errno = savedErrno;
        return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    }
    errno = savedErrno;
    return 0;
}

void NpTrophySetNoticeListener_nid_no_patch(TrophyNoticeListener listener, void* owner) {
    std::lock_guard lock(g_mutex);
    if (!listener && owner != g_noticeOwner) return;
    g_notice = listener;
    g_noticeOwner = listener ? owner : nullptr;
}

int APS5_VABI sceNpTrophyUnlockTrophy(int contextId, int handle, int trophyId, int* platinumId) {
    if (!platinumId) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(g_mutex);
    Context* context = nullptr;
    if (const int error = LookupLive(contextId, handle, context)) return error;
    if (!context->registered) return NP_TROPHY_ERROR_NOT_REGISTERED;
    if (trophyId < 0 || trophyId >= context->trophies) return NP_TROPHY_ERROR_INVALID_TROPHY_ID;
    if (IsUnlocked(context->unlockedFlags, trophyId)) return NP_TROPHY_ERROR_TROPHY_ALREADY_UNLOCKED;
    const int platinum = NP_TROPHY_INVALID_ID;
    if (!GuestCopyOut_nid_no_patch(platinumId, &platinum, sizeof(platinum))) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    TrophyFlagArray updated = context->unlockedFlags;
    updated.bits[trophyId >> 5] |= 1u << (trophyId & 31);
    SaveState(*context, updated);
    context->unlockedFlags = updated;
    ++context->unlockedCount;
    if (g_notice) {
        const auto icon = context->trophyIcons[trophyId].value_or(TrpEntry{});
        g_notice(g_noticeOwner, trophyId, context->package, icon.offset, icon.size);
    }
    return 0;
}

int APS5_VABI sceNpTrophyGetGameIcon(int contextId, int handle, void* buffer, std::uint64_t* size) {
    if (!size) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(g_mutex);
    Context* context = nullptr;
    if (const int error = LookupLive(contextId, handle, context)) return error;
    if (!context->registered) return NP_TROPHY_ERROR_NOT_REGISTERED;
    return CopyIcon(*context, context->gameIcon, buffer, size);
}

int APS5_VABI sceNpTrophyGetGroupIcon(int contextId, int handle, int groupId, void* buffer, std::uint64_t* size) {
    if (!size) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(g_mutex);
    Context* context = nullptr;
    if (const int error = LookupLive(contextId, handle, context)) return error;
    if (!context->registered) return NP_TROPHY_ERROR_NOT_REGISTERED;
    if (groupId < 0 || groupId >= NP_TROPHY_NUM_MAX) return NP_TROPHY_ERROR_INVALID_GROUP_ID;
    return CopyIcon(*context, context->groupIcons[groupId], buffer, size);
}

int APS5_VABI sceNpTrophyGetTrophyIcon(int contextId, int handle, int trophyId, void* buffer, std::uint64_t* size) {
    if (!size) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(g_mutex);
    Context* context = nullptr;
    if (const int error = LookupLive(contextId, handle, context)) return error;
    if (!context->registered) return NP_TROPHY_ERROR_NOT_REGISTERED;
    if (trophyId < 0 || trophyId >= context->trophies) return NP_TROPHY_ERROR_INVALID_TROPHY_ID;
    if (!IsUnlocked(context->unlockedFlags, trophyId)) return NP_TROPHY_ERROR_TROPHY_NOT_UNLOCKED;
    return CopyIcon(*context, context->trophyIcons[trophyId], buffer, size);
}

int APS5_VABI sceNpTrophyGetGameInfo(int contextId, int handle, GameDetails* details, GameData* data) {
    if (!details && !data) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    if (details) {
        std::uint64_t detailsSize = 0;
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&detailsSize, &details->size, sizeof(detailsSize));
        errno = savedErrno;
        if (!copied || detailsSize != sizeof(GameDetails)) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    }
    if (data) {
        std::uint64_t dataSize = 0;
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&dataSize, &data->size, sizeof(dataSize));
        errno = savedErrno;
        if (!copied || dataSize != sizeof(GameData)) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    }
    std::lock_guard lock(g_mutex);
    Context* context = nullptr;
    if (const int error = LookupLive(contextId, handle, context)) return error;
    if (!context->registered) return NP_TROPHY_ERROR_NOT_REGISTERED;
    if (details) {
        GameDetails localDetails{};
        localDetails.size = sizeof(GameDetails);
        localDetails.numGroups = static_cast<std::uint32_t>(Groups(*context));
        localDetails.numTrophies = static_cast<std::uint32_t>(context->trophies);
        const int savedErrno = errno;
        const bool copied = GuestCopyOut_nid_no_patch(details, &localDetails, sizeof(localDetails));
        errno = savedErrno;
        if (!copied) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    }
    if (data) {
        GameData localData{};
        localData.size = sizeof(GameData);
        localData.unlockedTrophies = context->unlockedCount;
        localData.progressPercentage = Progress(*context);
        const bool copied = GuestCopyOut_nid_no_patch(data, &localData, sizeof(localData));
        if (!copied) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    }
    return 0;
}

int APS5_VABI sceNpTrophyGetGroupInfo(int contextId, int handle, int groupId, GroupDetails* details, GroupData* data) {
    if (!details && !data) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    if (details) {
        std::uint64_t detailsSize = 0;
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&detailsSize, &details->size, sizeof(detailsSize));
        errno = savedErrno;
        if (!copied || detailsSize != sizeof(GroupDetails)) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    }
    if (data) {
        std::uint64_t dataSize = 0;
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&dataSize, &data->size, sizeof(dataSize));
        errno = savedErrno;
        if (!copied || dataSize != sizeof(GroupData)) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    }
    std::lock_guard lock(g_mutex);
    Context* context = nullptr;
    if (const int error = LookupLive(contextId, handle, context)) return error;
    if (!context->registered) return NP_TROPHY_ERROR_NOT_REGISTERED;
    if (groupId != NP_TROPHY_BASE_GAME_GROUP_ID) {
        if (groupId < 0 || groupId >= Groups(*context)) return NP_TROPHY_ERROR_INVALID_GROUP_ID;
        NotImplemented_nid_no_patch(__func__);
    }
    if (details) {
        GroupDetails localDetails{};
        localDetails.size = sizeof(GroupDetails);
        localDetails.groupId = groupId;
        localDetails.numTrophies = static_cast<std::uint32_t>(context->trophies);
        const int savedErrno = errno;
        const bool copied = GuestCopyOut_nid_no_patch(details, &localDetails, sizeof(localDetails));
        errno = savedErrno;
        if (!copied) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    }
    if (data) {
        GroupData localData{};
        localData.size = sizeof(GroupData);
        localData.groupId = groupId;
        localData.unlockedTrophies = context->unlockedCount;
        localData.progressPercentage = Progress(*context);
        const bool copied = GuestCopyOut_nid_no_patch(data, &localData, sizeof(localData));
        if (!copied) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    }
    return 0;
}

int APS5_VABI sceNpTrophyGetTrophyInfo(int contextId, int handle, int trophyId, TrophyDetails* details, TrophyData* data) {
    if (!details && !data) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    if (details) {
        std::uint64_t detailsSize = 0;
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&detailsSize, &details->size, sizeof(detailsSize));
        errno = savedErrno;
        if (!copied || detailsSize != sizeof(TrophyDetails)) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    }
    if (data) {
        std::uint64_t dataSize = 0;
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&dataSize, &data->size, sizeof(dataSize));
        errno = savedErrno;
        if (!copied || dataSize != sizeof(TrophyData)) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    }
    std::lock_guard lock(g_mutex);
    Context* context = nullptr;
    if (const int error = LookupLive(contextId, handle, context)) return error;
    if (!context->registered) return NP_TROPHY_ERROR_NOT_REGISTERED;
    if (trophyId < 0 || trophyId >= context->trophies) return NP_TROPHY_ERROR_INVALID_TROPHY_ID;
    if (Groups(*context) != 0) NotImplemented_nid_no_patch(__func__);
    if (details) {
        TrophyDetails localDetails{};
        localDetails.size = sizeof(TrophyDetails);
        localDetails.trophyId = trophyId;
        localDetails.trophyGrade = NP_TROPHY_GRADE_UNKNOWN;
        localDetails.groupId = NP_TROPHY_BASE_GAME_GROUP_ID;
        const int savedErrno = errno;
        const bool copied = GuestCopyOut_nid_no_patch(details, &localDetails, sizeof(localDetails));
        errno = savedErrno;
        if (!copied) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    }
    if (data) {
        TrophyData localData{};
        localData.size = sizeof(TrophyData);
        localData.trophyId = trophyId;
        localData.unlocked = IsUnlocked(context->unlockedFlags, trophyId);
        const bool copied = GuestCopyOut_nid_no_patch(data, &localData, sizeof(localData));
        if (!copied) return NP_TROPHY_ERROR_INVALID_ARGUMENT;
    }
    return 0;
}

int APS5_VABI sceNpTrophyCaptureScreenshot(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyConfigGetTrophyDetails(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyConfigGetTrophyFlagArray(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyConfigGetTrophyGroupArray(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyConfigGetTrophyGroupDetails(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyConfigGetTrophySetInfo(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyConfigGetTrophySetInfoInGroup(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyConfigGetTrophySetVersion(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyConfigGetTrophyTitleDetails(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyConfigHasGroupFeature(const std::uint8_t* config) {
    std::uint8_t features = 0;
    if (!config || !GuestCopyIn_nid_no_patch(&features, config + 0x90, sizeof(features))) return 0;
    return features & 1;
}

int APS5_VABI sceNpTrophyGroupArrayGetNum(const std::uint32_t* groupArray) {
    std::uint32_t groups = 0;
    const bool copied = GuestCopyIn_nid_no_patch(&groups, groupArray, sizeof(groups));
    if (!copied) GuestFault_nid_no_patch(__func__);
    return std::popcount(groups);
}

int APS5_VABI sceNpTrophyIntAbortHandle(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyIntCheckNetSyncTitles(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyIntCreateHandle(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyIntDestroyHandle(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyIntGetLocalTrophySummary(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyIntGetProgress(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyIntGetRunningTitle(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyIntGetRunningTitles(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyIntGetTrpIconByUri(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyIntNetSyncTitle(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyIntNetSyncTitles(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophyNumInfoGetTotal(const std::uint32_t* numInfo) {
    std::array<std::uint32_t, 4> counts{};
    const bool copied = GuestCopyIn_nid_no_patch(counts.data(), numInfo, sizeof(counts));
    if (!copied) GuestFault_nid_no_patch(__func__);
    return static_cast<int>(counts[0] + counts[1] + counts[2] + counts[3]);
}

int APS5_VABI sceNpTrophySetInfoGetTrophyFlagArray(const std::uint8_t* setInfo, std::uint8_t* flagArray) {
    std::array<std::uint8_t, 64> localInput{};
    const int savedErrno = errno;
    const bool read = GuestCopyIn_nid_no_patch(localInput.data(), setInfo, localInput.size());
    errno = savedErrno;
    if (!read) GuestFault_nid_no_patch(__func__);
    std::array<std::uint8_t, 16> localFlags{};
    int count = 0;
    for (std::size_t index = 0; index < 16; ++index) {
        localFlags[index] = localInput[index] | localInput[16 + index] | localInput[32 + index] | localInput[48 + index];
        count += std::popcount(localFlags[index]);
    }
    const bool written = GuestCopyOut_nid_no_patch(flagArray, localFlags.data(), localFlags.size());
    errno = savedErrno;
    if (!written) GuestFault_nid_no_patch(__func__);
    return count;
}

int APS5_VABI sceNpTrophySetInfoGetTrophyNum(const std::uint8_t* setInfo) {
    std::array<std::uint8_t, 64> flags{};
    const bool copied = GuestCopyIn_nid_no_patch(flags.data(), setInfo, sizeof(flags));
    if (!copied) GuestFault_nid_no_patch(__func__);
    int count = 0;
    for (std::size_t index = 0; index < 64; ++index) count += std::popcount(flags[index]);
    return count;
}

int APS5_VABI sceNpTrophyShowTrophyList(int contextId, int handle) {
    std::lock_guard lock(g_mutex);
    Context* context = nullptr;
    if (const int error = LookupLive(contextId, handle, context)) return error;
    return context->registered ? 0 : NP_TROPHY_ERROR_NOT_REGISTERED;
}

int APS5_VABI sceNpTrophySystemAbortHandle(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemBuildGroupIconUri(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemBuildNetTrophyIconUri(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemBuildTitleIconUri(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemBuildTrophyIconUri(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemCheckCallback(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemCheckNetSyncTitles(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemCheckRecoveryRequired(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemCloseStorage(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemCreateContext(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemCreateHandle(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemDbgCtl(void) {
    return static_cast<int>(0x80551692);
}

int APS5_VABI sceNpTrophySystemDebugLockTrophy(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemDebugUnlockTrophy(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemDestroyContext(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemDestroyHandle(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemDestroyTrophyConfig(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemGetDbgParam(void) {
    return static_cast<int>(0x80551692);
}

int APS5_VABI sceNpTrophySystemGetDbgParamInt(void) {
    return static_cast<int>(0x80551692);
}

int APS5_VABI sceNpTrophySystemGetGroupIcon(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemGetLocalTrophySummary(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemGetNextTitleFileEntryStatus(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemGetProgress(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemGetTitleFileStatus(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemGetTitleIcon(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemGetTitleSyncStatus(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemGetTrophyConfig(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemGetTrophyData(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemGetTrophyGroupData(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemGetTrophyIcon(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemGetTrophyTitleData(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemGetUserFileInfo(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemGetUserFileStatus(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemIsServerAvailable(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemNetSyncTitle(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemNetSyncTitles(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemOpenStorage(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemPerformRecovery(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemRegisterTitleSyncedCallback(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemRegisterTitleUpdateCallback(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemRemoveAll(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemRemoveTitleData(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemRemoveUserData(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemSetDbgParam(void) {
    return static_cast<int>(0x80551692);
}

int APS5_VABI sceNpTrophySystemSetDbgParamInt(void) {
    return static_cast<int>(0x80551692);
}

int APS5_VABI sceNpTrophySystemUnregisterTitleSyncedCallback(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemUnregisterTitleUpdateCallback(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemWrapDebugLockTrophy(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemWrapDebugUnlockTrophy(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemWrapGetGroupDetails(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemWrapGetPlayedTrophyTitles(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemWrapGetTitleDetails(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemWrapGetTrophyDetailsArray(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemWrapGetTrophyTitleIdsByNpTitleId(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemWrapRemoveAll(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemWrapRemoveTitleData(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemWrapRemoveUserData(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceNpTrophySystemWrapGetGroupData() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNpTrophySystemWrapGetGroupDataArray() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNpTrophySystemWrapGetGroupDetailsArray() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNpTrophySystemWrapGetTitleData() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNpTrophySystemWrapGetTrophyData() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNpTrophySystemWrapGetTrophyDataArray() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNpTrophySystemWrapGetTrophyDetails() {
    NotImplemented_nid_no_patch(__func__);
}

}

namespace {

constexpr std::array<std::uint32_t, 20> NpTrophySharedResultCodes = {
    0x8002002du, 0x80020060u, 0x80551611u, 0x80551615u, 0x80551616u,
    0x80551618u, 0x80551627u, 0x8055168cu, 0x805516a2u, 0x805516a3u,
    0x805516a7u, 0x805516aeu, 0x805516b2u, 0x805516b7u, 0x805516b8u,
    0x805516c4u, 0x805516ceu, 0x805516e9u, 0x805516f4u, 0x805516fbu
};

bool IsNpTrophySharedResultCode(std::uint32_t code) {
    return std::find(NpTrophySharedResultCodes.begin(), NpTrophySharedResultCodes.end(), code) != NpTrophySharedResultCodes.end();
}

}


extern "C" {

bool APS5_VABI libSceNpTrophyUnknown__plus_O9vU1CpGZA_nid_no_patch(int result) {
    const auto code = static_cast<std::uint32_t>(result);
    return code == 0x8055169bu || code == 0x805516d1u;
}
APS5_EXPORT("+O9vU1CpGZA", libSceNpTrophyUnknown__plus_O9vU1CpGZA_nid_no_patch);

bool APS5_VABI libSceNpTrophyUnknown__plus_not13BEdVI_nid_no_patch(int result) {
    const auto code = static_cast<std::uint32_t>(result);
    return IsNpTrophySharedResultCode(code) || code == 0x805516b4u;
}
APS5_EXPORT("+not13BEdVI", libSceNpTrophyUnknown__plus_not13BEdVI_nid_no_patch);

bool APS5_VABI libSceNpTrophyUnknown_FJZW2oHUHFk_nid_no_patch(int result) {
    return static_cast<std::uint32_t>(result) == 0x80551612u;
}
APS5_EXPORT("FJZW2oHUHFk", libSceNpTrophyUnknown_FJZW2oHUHFk_nid_no_patch);

int APS5_VABI libSceNpTrophyUnknown_bGnKq23jqek_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("bGnKq23jqek", libSceNpTrophyUnknown_bGnKq23jqek_nid_no_patch);

int APS5_VABI libSceNpTrophyUnknown_lX611WLCvX0_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("lX611WLCvX0", libSceNpTrophyUnknown_lX611WLCvX0_nid_no_patch);

bool APS5_VABI libSceNpTrophyUnknown_n4AHGHb_minus_pfY_nid_no_patch(int result) {
    return IsNpTrophySharedResultCode(static_cast<std::uint32_t>(result));
}
APS5_EXPORT("n4AHGHb-pfY", libSceNpTrophyUnknown_n4AHGHb_minus_pfY_nid_no_patch);

}
