#include "prx/libSceAppContent/include/Api.hpp"
#include <cstdint>
#include <cstddef>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/RemoveTree.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libkernel/AppMetadata/include/AppMetadata.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/KernelStatfs.hpp"
#include "prx/libSceNpEntitlementAccess/EntitlementsIni.hpp"
#include <algorithm>
#include <cerrno>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <limits>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

static constexpr int SCE_APP_CONTENT_ERROR_NOT_INITIALIZED = static_cast<int>(0x80D90001);
static constexpr int SCE_APP_CONTENT_ERROR_PARAMETER = static_cast<int>(0x80D90002);
static constexpr int SCE_APP_CONTENT_ERROR_BUSY = static_cast<int>(0x80D90003);
static constexpr int SCE_APP_CONTENT_ERROR_NOT_MOUNTED = static_cast<int>(0x80D90004);
static constexpr int SCE_APP_CONTENT_ERROR_NOT_FOUND = static_cast<int>(0x80D90005);
static constexpr int SCE_APP_CONTENT_ERROR_DRM_NO_ENTITLEMENT = static_cast<int>(0x80D90007);
static constexpr int SCE_APP_CONTENT_ERROR_GET_STORE_COUNTRY = static_cast<int>(0x80D91000);
static constexpr uint32_t APPPARAM_ID_SKU_FLAG = 0;
static constexpr int32_t SKU_FLAG_FULL = 3;

static constexpr char TEMPORARY_MOUNT_POINT[] = "/temp0";
static constexpr char DOWNLOAD_MOUNT_POINT[] = "/download0";
static constexpr uint32_t TEMPORARY_DATA_OPTION_FORMAT = 1;

namespace {

std::atomic_bool initialized{false};
std::mutex initializationMutex;

bool validEntitlementLabel(const NpUnifiedEntitlementLabel& label, std::uint32_t minimumSdkVersion) {
    return ApplicationCompiledSdkVersion() < minimumSdkVersion || std::all_of(std::begin(label.padding), std::end(label.padding), [](char value) { return value == 0; });
}

std::optional<NpUnifiedEntitlementLabel> CopyEntitlementLabel(const NpUnifiedEntitlementLabel* label) {
    if (label == nullptr) return std::nullopt;
    NpUnifiedEntitlementLabel copy{};
    const bool copied = GuestCopyIn_nid_no_patch(&copy, label, sizeof(copy));
    if (!copied) return std::nullopt;
    return copy;
}

std::optional<AppContentMountPoint> CopyMountPoint(const AppContentMountPoint* mountPoint) {
    if (mountPoint == nullptr) return std::nullopt;
    AppContentMountPoint copy{};
    const bool copied = GuestCopyIn_nid_no_patch(&copy, mountPoint, sizeof(copy));
    if (!copied) return std::nullopt;
    return copy;
}

std::string MountAliasIdentity(const std::string& mountPoint) {
    std::size_t start = 0;
    while (start < mountPoint.size() && (mountPoint[start] == '/' || mountPoint[start] == '\\')) ++start;
    std::size_t end = mountPoint.size();
    while (end > start && (mountPoint[end - 1] == '/' || mountPoint[end - 1] == '\\')) --end;
    std::string identity = mountPoint.substr(start, end - start);
    std::transform(identity.begin(), identity.end(), identity.begin(), [](unsigned char value) {
        return value >= 'A' && value <= 'Z' ? static_cast<char>(value + ('a' - 'A')) : static_cast<char>(value);
    });
    return identity;
}

struct TemporaryData {
    std::mutex mutex;
    const std::filesystem::path directory = ResolvePath_nid_no_patch(TEMPORARY_MOUNT_POINT);
    bool mounted = false;

    TemporaryData() { BlockPathAlias_nid_no_patch(TEMPORARY_MOUNT_POINT); }
};

TemporaryData& Temporary() {
    static TemporaryData state;
    return state;
}

bool IsTemporaryMountPoint(const AppContentMountPoint& mountPoint) {
    return std::strncmp(mountPoint.data, TEMPORARY_MOUNT_POINT, sizeof(mountPoint.data)) == 0;
}

std::atomic<std::uint64_t> download1QuotaBytes{0};
std::atomic<std::uint64_t> download2QuotaBytes{0};

std::atomic<std::uint64_t>& Download0QuotaMiB() {
    static std::atomic<std::uint64_t> quota{GetAppDownloadDataSizeMiB_nid_postfix()};
    return quota;
}

int UpdateDownloadQuota(const char* mountPoint, std::atomic<std::uint64_t>& quota, std::uint64_t requested, bool expand) {
    if (expand) {
        const auto directory = ResolvePath_nid_no_patch(mountPoint);
        if (std::filesystem::create_directories(directory)) RecordWrittenPath_nid_no_patch(directory);
    }
    std::uint64_t current = quota.load();
    while ((expand ? requested > current : requested < current) && !quota.compare_exchange_weak(current, requested)) {}
    return 0;
}

bool IsDownloadMountPoint(const AppContentMountPoint& mountPoint) {
    for (const char* prefix : {"/download0", "/download1", "/download2"}) {
        if (std::strncmp(mountPoint.data, prefix, sizeof(mountPoint.data)) == 0) return true;
    }
    return false;
}

}

struct AddonEntry {
    AppContentAddcontInfo info;
    std::string mount_point;
    std::string alias_identity;
    std::filesystem::path host_path;
    bool has_host_path = false;
    bool mounted = false;
};

std::mutex addcontMutex;

std::vector<AddonEntry>& AddonEntries() {
    static auto entries = [] {
        std::vector<AddonEntry> list;
        const auto rawEntries = AnyPS5::Entitlements::ParseEntries();
        std::size_t index = 0;
        for (const auto& raw : rawEntries) {
            AddonEntry entry{};
            std::memcpy(entry.info.entitlement_label.data, raw.label.data(), raw.label.size());
            entry.info.status = 4;
            if (!raw.target.empty()) {
                entry.mount_point = raw.target;
            } else {
                char defaultMount[16];
                std::snprintf(defaultMount, sizeof(defaultMount), "/addcont%zu", index);
                entry.mount_point = defaultMount;
            }
            entry.alias_identity = MountAliasIdentity(entry.mount_point);
            std::error_code ec;
            const auto resolved = ResolveDiskPath_nid_no_patch(entry.mount_point.c_str());
            if (std::filesystem::is_directory(resolved, ec)) {
                entry.host_path = resolved;
                entry.has_host_path = true;
            }
            list.push_back(entry);
            ++index;
        }
        for (const auto& entry : list) {
            if (entry.has_host_path) BlockPathAlias_nid_no_patch(entry.mount_point.c_str());
        }
        return list;
    }();
    return entries;
}

static const AddonEntry* FindAddon(const char* label) {
    for (const auto& addon : AddonEntries()) {
        if (std::strncmp(addon.info.entitlement_label.data, label, sizeof(addon.info.entitlement_label.data)) == 0) return &addon;
    }
    return nullptr;
}

static std::optional<std::string> CopyEntitlementId(const char* entitlementId) {
    std::string copy;
    const int savedErrno = errno;
    const int status = CopyGuestString_nid_no_patch(entitlementId, sizeof(NpUnifiedEntitlementLabel::data), copy);
    errno = savedErrno;
    if (status == EFAULT) return std::nullopt;
    return copy;
}

static int MountAddon(const char* label, AppContentMountPoint* mount_point) {
    std::lock_guard lock(addcontMutex);
    auto& addons = AddonEntries();
    for (auto& addon : addons) {
        if (std::strncmp(addon.info.entitlement_label.data, label, sizeof(addon.info.entitlement_label.data)) == 0) {
            if (!addon.has_host_path) return SCE_APP_CONTENT_ERROR_NOT_FOUND;
            if (std::any_of(addons.begin(), addons.end(), [&](const AddonEntry& other) {
                    return other.mounted && other.alias_identity == addon.alias_identity;
                })) return SCE_APP_CONTENT_ERROR_BUSY;
            AppContentMountPoint output{};
            std::memcpy(output.data, addon.mount_point.data(), addon.mount_point.size());
            const bool copied = GuestCopyOut_nid_no_patch(mount_point, &output, sizeof(output));
            if (!copied) return SCE_APP_CONTENT_ERROR_PARAMETER;
            addon.mounted = true;
            AddPathAlias_nid_no_patch(addon.mount_point.c_str(), addon.host_path.string().c_str());
            return 0;
        }
    }
    return SCE_APP_CONTENT_ERROR_NOT_FOUND;
}

static void ClearDirectory(const std::filesystem::path& directory) {
    for (const auto& entry : std::filesystem::directory_iterator(directory)) RemoveTree(entry.path());
    RecordWrittenPath_nid_no_patch(directory);
}

static void RejectHostFailure(const std::filesystem::path& path, const std::error_code& error) {
    bool vanished = !error || error == std::errc::no_such_file_or_directory || error == std::errc::not_a_directory ||
        error == std::errc::is_a_directory || error == std::errc::not_supported;
#ifdef _WIN32
    vanished = vanished || error == std::errc::permission_denied || error == std::errc::invalid_argument;
#endif
    if (!vanished) throw std::filesystem::filesystem_error("AppContent: cannot measure the download data", path, error);
}

static std::uint64_t UsedKb(const std::filesystem::path& root) {
    std::uint64_t used = 0;
    std::vector<std::filesystem::path> pending{root};
    while (!pending.empty()) {
        const auto directory = std::move(pending.back());
        pending.pop_back();
        std::error_code error;
        for (std::filesystem::directory_iterator entry(directory, error), end; !error && entry != end; entry.increment(error)) {
            std::error_code entryError;
            const auto status = entry->symlink_status(entryError);
            if (std::filesystem::is_directory(status)) {
                pending.push_back(entry->path());
                continue;
            }
            std::uintmax_t size = 0;
            if (!entryError && entry->is_regular_file(entryError)) size = entry->file_size(entryError);
            if (entryError) RejectHostFailure(entry->path(), entryError);
            else used += (size + 1023u) / 1024u;
        }
        RejectHostFailure(directory, error);
    }
    return used;
}

extern "C" {

int APS5_VABI sceAppContentCheckBundleLicenseOnDisc(uint32_t serviceLabel, const NpUnifiedEntitlementLabel* entitlementLabel) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    (void)serviceLabel;
    const auto label = CopyEntitlementLabel(entitlementLabel);
    if (!label || !validEntitlementLabel(*label, 0x03500000)) return SCE_APP_CONTENT_ERROR_PARAMETER;
    return SCE_APP_CONTENT_ERROR_NOT_FOUND;
}

int APS5_VABI sceAppContentDownloadDataGetBlockSize(const AppContentMountPoint* mountPoint, size_t* blockSize) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (!blockSize) return SCE_APP_CONTENT_ERROR_PARAMETER;
    const auto mount = CopyMountPoint(mountPoint);
    if (!mount) return SCE_APP_CONTENT_ERROR_PARAMETER;
    if (!IsDownloadMountPoint(*mount)) return SCE_APP_CONTENT_ERROR_NOT_MOUNTED;

    const int savedErrno = errno;
    const auto directory = ResolvePath_nid_no_patch(mount->data);
    if (std::filesystem::create_directories(directory)) RecordWrittenPath_nid_no_patch(directory);
    KernelStatfs filesystem{};
    const int status = PosixStatfs_nid_no_patch(mount->data, &filesystem);
    errno = savedErrno;
    if (status != 0 || filesystem.f_bsize == 0 || filesystem.f_bsize > std::numeric_limits<size_t>::max()) {
        throw std::runtime_error("sceAppContentDownloadDataGetBlockSize: no usable block size for " + directory.string());
    }
    const auto size = static_cast<size_t>(filesystem.f_bsize);
    return GuestCopyOut_nid_no_patch(blockSize, &size, sizeof(size)) ? 0 : SCE_APP_CONTENT_ERROR_PARAMETER;
}

int APS5_VABI sceAppContentGetGameTrialsFlag(uint32_t* gameTrialsFlag) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (!gameTrialsFlag) return SCE_APP_CONTENT_ERROR_PARAMETER;
    const uint32_t flag = 0;
    const bool copied = GuestCopyOut_nid_no_patch(gameTrialsFlag, &flag, sizeof(flag));
    if (!copied) return SCE_APP_CONTENT_ERROR_PARAMETER;
    return 0;
}

int APS5_VABI sceAppContentGetPlayableStatus(uint32_t serviceLabel, const NpUnifiedEntitlementLabel* entitlementLabel, uint32_t* playableStatus) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    (void)serviceLabel;
    if (!playableStatus) return SCE_APP_CONTENT_ERROR_PARAMETER;
    const auto label = CopyEntitlementLabel(entitlementLabel);
    if (!label || !validEntitlementLabel(*label, 0x03500000)) return SCE_APP_CONTENT_ERROR_PARAMETER;
    std::lock_guard lock(addcontMutex);
    if (!FindAddon(label->data)) return SCE_APP_CONTENT_ERROR_NOT_FOUND;
    const std::uint32_t playable = 1;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(playableStatus, &playable, sizeof(playable));
    errno = savedErrno;
    return copied ? 0 : SCE_APP_CONTENT_ERROR_PARAMETER;
}


int APS5_VABI sceAppContentAddcontMount(uint32_t service_label, const NpUnifiedEntitlementLabel* entitlement_label, AppContentMountPoint* mount_point) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    (void)service_label;
    if (!mount_point) return SCE_APP_CONTENT_ERROR_PARAMETER;
    const auto label = CopyEntitlementLabel(entitlement_label);
    if (!label || !validEntitlementLabel(*label, 0x01500000)) return SCE_APP_CONTENT_ERROR_PARAMETER;
    return MountAddon(label->data, mount_point);
}

int APS5_VABI sceAppContentAddcontUnmount(const AppContentMountPoint* mount_point) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    const auto mount = CopyMountPoint(mount_point);
    if (!mount) return SCE_APP_CONTENT_ERROR_PARAMETER;
    std::lock_guard lock(addcontMutex);
    for (auto& addon : AddonEntries()) {
        if (addon.mounted && std::strncmp(addon.mount_point.c_str(), mount->data, sizeof(mount->data)) == 0) {
            RemovePathAlias_nid_no_patch(addon.mount_point.c_str());
            BlockPathAlias_nid_no_patch(addon.mount_point.c_str());
            addon.mounted = false;
            return 0;
        }
    }
    return SCE_APP_CONTENT_ERROR_NOT_FOUND;
}

int APS5_VABI sceAppContentGetAddcontInfo(uint32_t service_label, const NpUnifiedEntitlementLabel* entitlement_label, AppContentAddcontInfo* info) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    (void)service_label;
    if (!info) return SCE_APP_CONTENT_ERROR_PARAMETER;
    const auto label = CopyEntitlementLabel(entitlement_label);
    if (!label || !validEntitlementLabel(*label, 0x01500000)) return SCE_APP_CONTENT_ERROR_PARAMETER;
    std::lock_guard lock(addcontMutex);
    for (const auto& addon : AddonEntries()) {
        if (std::strncmp(addon.info.entitlement_label.data, label->data, sizeof(label->data)) == 0) {
            const bool copied = GuestCopyOut_nid_no_patch(info, &addon.info, sizeof(addon.info));
            return copied ? 0 : SCE_APP_CONTENT_ERROR_PARAMETER;
        }
    }
    return SCE_APP_CONTENT_ERROR_DRM_NO_ENTITLEMENT;
}

int APS5_VABI sceAppContentGetAddcontInfoList(uint32_t serviceLabel, AppContentAddcontInfo* list, uint32_t listNum, uint32_t* hitNum) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    (void)serviceLabel;
    if (!hitNum) return SCE_APP_CONTENT_ERROR_PARAMETER;
    std::lock_guard lock(addcontMutex);
    const auto& entries = AddonEntries();
    std::uint32_t hits = static_cast<std::uint32_t>(entries.size());
    const int savedErrno = errno;
    if (!GuestWritable_nid_no_patch(hitNum, sizeof(hits))) {
        return SCE_APP_CONTENT_ERROR_PARAMETER;
    }
    if (list && listNum > 0) {
        const auto count = std::min<std::size_t>(listNum, entries.size());
        if (count > 0) {
            const std::size_t listBytes = count * sizeof(AppContentAddcontInfo);
            if (!GuestWritable_nid_no_patch(list, listBytes)) {
                return SCE_APP_CONTENT_ERROR_PARAMETER;
            }
            std::vector<AppContentAddcontInfo> infos;
            infos.reserve(count);
            for (std::size_t i = 0; i < count; ++i) infos.push_back(entries[i].info);
            if (!GuestCopyOut_nid_no_patch(list, infos.data(), listBytes)) {
                errno = savedErrno;
                return SCE_APP_CONTENT_ERROR_PARAMETER;
            }
        }
        hits = static_cast<std::uint32_t>(count);
    }
    const bool copied = GuestCopyOut_nid_no_patch(hitNum, &hits, sizeof(hits));
    errno = savedErrno;
    return copied ? 0 : SCE_APP_CONTENT_ERROR_PARAMETER;
}

int APS5_VABI sceAppContentAppParamGetInt(uint32_t param_id, int32_t* value) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (!value) return SCE_APP_CONTENT_ERROR_PARAMETER;
    int32_t result;
    switch (param_id) {
    case APPPARAM_ID_SKU_FLAG:
        result = SKU_FLAG_FULL;
        break;
    case 1: case 2: case 3: case 4: {
        const int savedErrno = errno;
        try {
            result = GetAppUserDefinedParam_nid_postfix(param_id - 1);
        } catch (const AppMetadataNotFound&) {
            errno = savedErrno;
            return SCE_APP_CONTENT_ERROR_NOT_FOUND;
        }
        errno = savedErrno;
        break;
    }
    default:
        return SCE_APP_CONTENT_ERROR_PARAMETER;
    }
    const bool copied = GuestCopyOut_nid_no_patch(value, &result, sizeof(result));
    if (!copied) return SCE_APP_CONTENT_ERROR_PARAMETER;
    return 0;
}

int APS5_VABI sceAppContentDownloadDataFormat(const AppContentMountPoint* mount_point) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    const auto mount = CopyMountPoint(mount_point);
    if (!mount) return SCE_APP_CONTENT_ERROR_PARAMETER;
    if (!IsDownloadMountPoint(*mount)) return SCE_APP_CONTENT_ERROR_NOT_MOUNTED;
    const auto directory = ResolvePath_nid_no_patch(mount->data);
    if (std::filesystem::create_directories(directory)) RecordWrittenPath_nid_no_patch(directory);
    ClearDirectory(directory);
    return 0;
}

int APS5_VABI sceAppContentDownloadDataGetAvailableSpaceKb(const AppContentMountPoint* mountPoint, size_t* availableSpaceKb) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (!availableSpaceKb) return SCE_APP_CONTENT_ERROR_PARAMETER;
    const auto mount = CopyMountPoint(mountPoint);
    if (!mount) return SCE_APP_CONTENT_ERROR_PARAMETER;
    if (!IsDownloadMountPoint(*mount)) return SCE_APP_CONTENT_ERROR_NOT_MOUNTED;
    const int savedErrno = errno;
    std::uint64_t quotaKb = 0;
    if (std::strncmp(mount->data, DOWNLOAD_MOUNT_POINT, sizeof(mount->data)) == 0) {
        const std::uint64_t quotaMiB = Download0QuotaMiB().load();
        if (quotaMiB > std::numeric_limits<std::uint64_t>::max() / 1024u) throw std::overflow_error("AppContent download quota exceeds KiB range");
        quotaKb = quotaMiB * 1024u;
    } else if (std::strncmp(mount->data, "/download1", sizeof(mount->data)) == 0) {
        quotaKb = download1QuotaBytes.load() / 1024u;
    } else if (std::strncmp(mount->data, "/download2", sizeof(mount->data)) == 0) {
        quotaKb = download2QuotaBytes.load() / 1024u;
    }
    const auto writeOut = [&](std::size_t value) {
        const bool copied = GuestCopyOut_nid_no_patch(availableSpaceKb, &value, sizeof(value));
        errno = savedErrno;
        return copied;
    };
    if (quotaKb == 0) {
        return writeOut(0) ? 0 : SCE_APP_CONTENT_ERROR_PARAMETER;
    }
    const auto directory = ResolvePath_nid_no_patch(mount->data);
    if (std::filesystem::create_directories(directory)) RecordWrittenPath_nid_no_patch(directory);
    const std::uint64_t usedKb = UsedKb(directory);
    const std::uint64_t hostKb = std::filesystem::space(directory).available / 1024u;
    const auto result = static_cast<size_t>(std::min(quotaKb - std::min(quotaKb, usedKb), hostKb));
    return writeOut(result) ? 0 : SCE_APP_CONTENT_ERROR_PARAMETER;
}

int APS5_VABI sceAppContentInitialize(const AppContentInitParam* initParam, AppContentBootParam* bootParam) {
    std::lock_guard lock(initializationMutex);
    const auto sdkVersion = ApplicationCompiledSdkVersion();
    const int savedErrno = errno;
    AppContentInitParam localInit{};
    AppContentBootParam localBoot{};
    if (sdkVersion >= 0x01500000) {
        if (initialized.load()) return SCE_APP_CONTENT_ERROR_BUSY;
        if (initParam == nullptr || bootParam == nullptr) return SCE_APP_CONTENT_ERROR_PARAMETER;
        const bool copiedInit = GuestCopyIn_nid_no_patch(&localInit, initParam, sizeof(localInit));
        errno = savedErrno;
        if (!copiedInit) {
            return SCE_APP_CONTENT_ERROR_PARAMETER;
        }
        const bool copiedBootIn = GuestCopyIn_nid_no_patch(&localBoot, bootParam, sizeof(localBoot));
        errno = savedErrno;
        if (!copiedBootIn) {
            return SCE_APP_CONTENT_ERROR_PARAMETER;
        }
        if (!std::all_of(std::begin(localInit.reserved), std::end(localInit.reserved), [](char value) { return value == 0; }) || !std::all_of(std::begin(localBoot.reserved1), std::end(localBoot.reserved1), [](char value) { return value == 0; }) || !std::all_of(std::begin(localBoot.reserved2), std::end(localBoot.reserved2), [](char value) { return value == 0; })) return SCE_APP_CONTENT_ERROR_PARAMETER;
    }
    if (bootParam == nullptr) return SCE_APP_CONTENT_ERROR_PARAMETER;
    Temporary();
    AppContentBootParam clearedBoot{};
    const bool copiedBootOut = GuestCopyOut_nid_no_patch(bootParam, &clearedBoot, sizeof(clearedBoot));
    errno = savedErrno;
    if (!copiedBootOut) {
        return SCE_APP_CONTENT_ERROR_PARAMETER;
    }
    initialized = true;
    return 0;
}

int APS5_VABI sceAppContentTemporaryDataFormat(const AppContentMountPoint* mountPoint) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    const auto mount = CopyMountPoint(mountPoint);
    if (!mount) return SCE_APP_CONTENT_ERROR_PARAMETER;
    auto& state = Temporary();
    std::lock_guard lock(state.mutex);
    if (!state.mounted || !IsTemporaryMountPoint(*mount)) return SCE_APP_CONTENT_ERROR_NOT_MOUNTED;
    ClearDirectory(state.directory);
    return 0;
}

int APS5_VABI sceAppContentTemporaryDataGetAvailableSpaceKb(const AppContentMountPoint* mountPoint, size_t* availableSpaceKb) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (!mountPoint || !availableSpaceKb) return SCE_APP_CONTENT_ERROR_PARAMETER;
    AppContentMountPoint localMountPoint{};
    const int savedErrno = errno;
    const bool copiedMount = GuestCopyIn_nid_no_patch(&localMountPoint, mountPoint, sizeof(localMountPoint));
    errno = savedErrno;
    if (!copiedMount) {
        return SCE_APP_CONTENT_ERROR_PARAMETER;
    }
    size_t probe = 0;
    const bool copiedProbe = GuestCopyIn_nid_no_patch(&probe, availableSpaceKb, sizeof(probe));
    errno = savedErrno;
    if (!copiedProbe) {
        return SCE_APP_CONTENT_ERROR_PARAMETER;
    }
    auto& state = Temporary();
    std::lock_guard lock(state.mutex);
    if (!state.mounted || !IsTemporaryMountPoint(localMountPoint)) return SCE_APP_CONTENT_ERROR_NOT_MOUNTED;
    const size_t spaceKb = static_cast<size_t>(std::filesystem::space(state.directory).available / 1024);
    const bool copiedSpace = GuestCopyOut_nid_no_patch(availableSpaceKb, &spaceKb, sizeof(spaceKb));
    errno = savedErrno;
    if (!copiedSpace) {
        return SCE_APP_CONTENT_ERROR_PARAMETER;
    }
    return 0;
}

int APS5_VABI sceAppContentTemporaryDataMount2(uint32_t option, AppContentMountPoint* mountPoint) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (!mountPoint || option > TEMPORARY_DATA_OPTION_FORMAT) return SCE_APP_CONTENT_ERROR_PARAMETER;
    auto& state = Temporary();
    std::lock_guard lock(state.mutex);
    if (state.mounted) return SCE_APP_CONTENT_ERROR_BUSY;
    AppContentMountPoint output{};
    std::memcpy(output.data, TEMPORARY_MOUNT_POINT, sizeof(TEMPORARY_MOUNT_POINT));
    const bool copied = GuestCopyOut_nid_no_patch(mountPoint, &output, sizeof(output));
    if (!copied) return SCE_APP_CONTENT_ERROR_PARAMETER;
    if (std::filesystem::create_directories(state.directory)) RecordWrittenPath_nid_no_patch(state.directory);
    if (option == TEMPORARY_DATA_OPTION_FORMAT) ClearDirectory(state.directory);
    AddPathAlias_nid_no_patch(TEMPORARY_MOUNT_POINT, state.directory.string().c_str());
    state.mounted = true;
    return 0;
}

int APS5_VABI sceAppContentTemporaryDataUnmount(const AppContentMountPoint* mountPoint) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    const auto mount = CopyMountPoint(mountPoint);
    if (!mount) return SCE_APP_CONTENT_ERROR_PARAMETER;
    auto& state = Temporary();
    std::lock_guard lock(state.mutex);
    if (!state.mounted || !IsTemporaryMountPoint(*mount)) return SCE_APP_CONTENT_ERROR_NOT_MOUNTED;
    BlockPathAlias_nid_no_patch(TEMPORARY_MOUNT_POINT);
    state.mounted = false;
    return 0;
}

int APS5_VABI sceAppContentAddcontEnqueueDownload(uint32_t service_label, const NpUnifiedEntitlementLabel* entitlement_label) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    (void)service_label;
    const auto label = CopyEntitlementLabel(entitlement_label);
    if (!label || !validEntitlementLabel(*label, 0x01500000)) return SCE_APP_CONTENT_ERROR_PARAMETER;
    return SCE_APP_CONTENT_ERROR_NOT_FOUND;
}

int APS5_VABI sceAppContentAddcontDelete(uint32_t service_label, const NpUnifiedEntitlementLabel* entitlement_label) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    (void)service_label;
    const auto label = CopyEntitlementLabel(entitlement_label);
    if (!label || !validEntitlementLabel(*label, 0x03500000)) return SCE_APP_CONTENT_ERROR_PARAMETER;
    return SCE_APP_CONTENT_ERROR_NOT_FOUND;
}

int APS5_VABI sceAppContentGetAddcontDownloadProgress(uint32_t service_label, const NpUnifiedEntitlementLabel* entitlement_label, void* progress) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    (void)service_label;
    if (!progress) return SCE_APP_CONTENT_ERROR_PARAMETER;
    const auto label = CopyEntitlementLabel(entitlement_label);
    if (!label || !validEntitlementLabel(*label, 0x03500000)) return SCE_APP_CONTENT_ERROR_PARAMETER;
    std::lock_guard lock(addcontMutex);
    if (!FindAddon(label->data)) return SCE_APP_CONTENT_ERROR_NOT_FOUND;
    const std::uint64_t complete[2]{1, 1};
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(progress, complete, sizeof(complete));
    errno = savedErrno;
    return copied ? 0 : SCE_APP_CONTENT_ERROR_PARAMETER;
}
int APS5_VABI sceAppContentAddcontEnqueueDownloadByEntitlemetId(const char* entitlementId) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (!entitlementId) return SCE_APP_CONTENT_ERROR_PARAMETER;
    return SCE_APP_CONTENT_ERROR_NOT_FOUND;
}

int APS5_VABI sceAppContentAddcontEnqueueDownloadSp(uint32_t serviceLabel, const NpUnifiedEntitlementLabel* entitlementLabel) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    (void)serviceLabel;
    const auto label = CopyEntitlementLabel(entitlementLabel);
    if (!label || !validEntitlementLabel(*label, 0x03500000)) return SCE_APP_CONTENT_ERROR_PARAMETER;
    if (!validEntitlementLabel(*label, 0)) throw std::runtime_error("sceAppContentAddcontEnqueueDownloadSp: padded entitlement label before SDK 0x03500000");
    return SCE_APP_CONTENT_ERROR_NOT_FOUND;
}

int APS5_VABI sceAppContentAddcontMountByEntitlemetId(const char* entitlementId, AppContentMountPoint* mountPoint) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (!entitlementId || !mountPoint) return SCE_APP_CONTENT_ERROR_PARAMETER;
    const auto id = CopyEntitlementId(entitlementId);
    if (!id) return SCE_APP_CONTENT_ERROR_PARAMETER;
    return MountAddon(id->c_str(), mountPoint);
}

int APS5_VABI sceAppContentAddcontShrink(uint32_t serviceLabel, const NpUnifiedEntitlementLabel* entitlementLabel) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    (void)serviceLabel;
    const auto label = CopyEntitlementLabel(entitlementLabel);
    if (!label || !validEntitlementLabel(*label, 0x03500000)) return SCE_APP_CONTENT_ERROR_PARAMETER;
    if (!validEntitlementLabel(*label, 0)) throw std::runtime_error("sceAppContentAddcontShrink: padded entitlement label before SDK 0x03500000");
    return SCE_APP_CONTENT_ERROR_NOT_FOUND;
}

int APS5_VABI sceAppContentAppParamGetString(uint32_t paramId, char* value, size_t valueSize) {
    (void)paramId;
    (void)valueSize;
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (!value) return SCE_APP_CONTENT_ERROR_PARAMETER;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceAppContentDownload0Expand(size_t size) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (size == 0) NotImplemented_nid_no_patch(__func__);
    return UpdateDownloadQuota(DOWNLOAD_MOUNT_POINT, Download0QuotaMiB(), size, true);
}

int APS5_VABI sceAppContentDownload0Shrink(size_t size) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (size == 0) NotImplemented_nid_no_patch(__func__);
    return UpdateDownloadQuota(DOWNLOAD_MOUNT_POINT, Download0QuotaMiB(), size, false);
}

int APS5_VABI sceAppContentDownload1Expand(size_t size) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (size == 0) return SCE_APP_CONTENT_ERROR_PARAMETER;
    return UpdateDownloadQuota("/download1", download1QuotaBytes, size, true);
}

int APS5_VABI sceAppContentDownload1Shrink(size_t size) {
    (void)size;
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceAppContentDownload2Expand(size_t size) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (size == 0) return SCE_APP_CONTENT_ERROR_PARAMETER;
    return UpdateDownloadQuota("/download2", download2QuotaBytes, size, true);
}

int APS5_VABI sceAppContentDownload2Shrink(size_t size) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (size == 0) return SCE_APP_CONTENT_ERROR_PARAMETER;
    NotImplemented_nid_no_patch(__func__);
}

APS5_EXPORT("SWVxsi-ZBlw", sceAppContentUnknown_SWVxsi_ZBlw);
int APS5_VABI sceAppContentUnknown_SWVxsi_ZBlw(const void* mdid, bool* matches) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (mdid == nullptr || matches == nullptr) return SCE_APP_CONTENT_ERROR_PARAMETER;
    std::uint8_t localMdid[16]{};
    const int savedErrno = errno;
    const bool input = GuestCopyIn_nid_no_patch(localMdid, mdid, sizeof(localMdid));
    errno = savedErrno;
    if (!input) return SCE_APP_CONTENT_ERROR_PARAMETER;
    const bool match = true;
    const bool output = GuestCopyOut_nid_no_patch(matches, &match, sizeof(match));
    errno = savedErrno;
    if (!output) return SCE_APP_CONTENT_ERROR_PARAMETER;
    return 0;
}

int APS5_VABI sceAppContentGetAddcontInfoByEntitlementId(const char* entitlementId, AppContentAddcontInfo* info) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (!entitlementId || !info) return SCE_APP_CONTENT_ERROR_PARAMETER;
    const auto id = CopyEntitlementId(entitlementId);
    if (!id) return SCE_APP_CONTENT_ERROR_PARAMETER;
    std::lock_guard lock(addcontMutex);
    const auto* addon = FindAddon(id->c_str());
    if (!addon) return SCE_APP_CONTENT_ERROR_DRM_NO_ENTITLEMENT;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(info, &addon->info, sizeof(addon->info));
    errno = savedErrno;
    return copied ? 0 : SCE_APP_CONTENT_ERROR_PARAMETER;
}

int APS5_VABI sceAppContentGetAddcontInfoListByIroTag(uint32_t iroTag, AppContentAddcontInfo* list, uint32_t listNum, uint32_t* hitNum) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    (void)iroTag;
    if ((!list || listNum == 0) && !hitNum) return SCE_APP_CONTENT_ERROR_PARAMETER;
    if (hitNum != nullptr) {
        const uint32_t zero = 0;
        const int savedErrno = errno;
        const bool copied = GuestCopyOut_nid_no_patch(hitNum, &zero, sizeof(zero));
        errno = savedErrno;
        if (!copied) {
            return SCE_APP_CONTENT_ERROR_PARAMETER;
        }
    }
    return 0;
}

int APS5_VABI sceAppContentGetDownloadedStoreCountry(uint32_t serviceLabel, const NpUnifiedEntitlementLabel* entitlementLabel, void* storeCountry) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    (void)serviceLabel;
    if (!storeCountry) return SCE_APP_CONTENT_ERROR_PARAMETER;
    const auto label = CopyEntitlementLabel(entitlementLabel);
    if (!label || !validEntitlementLabel(*label, 0x01500000)) return SCE_APP_CONTENT_ERROR_PARAMETER;
    return SCE_APP_CONTENT_ERROR_GET_STORE_COUNTRY;
}

int APS5_VABI sceAppContentGetEntitlementKey(uint32_t serviceLabel, const NpUnifiedEntitlementLabel* entitlementLabel, AppContentEntitlementKey* key) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    (void)serviceLabel;
    if (!key) return SCE_APP_CONTENT_ERROR_PARAMETER;
    const auto label = CopyEntitlementLabel(entitlementLabel);
    if (!label || !validEntitlementLabel(*label, 0x01500000)) return SCE_APP_CONTENT_ERROR_PARAMETER;
    return SCE_APP_CONTENT_ERROR_DRM_NO_ENTITLEMENT;
}

int APS5_VABI sceAppContentGetPftFlag(uint32_t* pftFlag) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (!pftFlag) return SCE_APP_CONTENT_ERROR_PARAMETER;
    const uint32_t flag = 0;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(pftFlag, &flag, sizeof(flag));
    errno = savedErrno;
    if (!copied) {
        return SCE_APP_CONTENT_ERROR_PARAMETER;
    }
    return 0;
}

int APS5_VABI sceAppContentGetRegion(void* region) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (!region) return SCE_APP_CONTENT_ERROR_PARAMETER;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceAppContentRequestPatchInstall(const char* text) {
    if (!initialized.load()) return SCE_APP_CONTENT_ERROR_NOT_INITIALIZED;
    if (!text) return SCE_APP_CONTENT_ERROR_PARAMETER;
    std::string copy;
    if (CopyGuestString_nid_no_patch(text, 0x100, copy) != 0) return SCE_APP_CONTENT_ERROR_PARAMETER;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceAppContentTemporaryDataMount(AppContentMountPoint* mountPoint) {
    return sceAppContentTemporaryDataMount2(TEMPORARY_DATA_OPTION_FORMAT, mountPoint);
}

}
