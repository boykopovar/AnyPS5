#include "prx/libSceFaceTracker/include/Api.hpp"
#include "prx/libSceFace/include/Api.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

extern "C" {

APS5_DUMMY_FUN

}

namespace {

constexpr int kErrInvalid = 0x812a0001;
constexpr int kErrNullContext = 0x812a0002;
constexpr int kErrNotInitialized = 0x812a0003;
constexpr int kErrFull = 0x812a0005;
constexpr int kErrNotFound = 0x812a0006;

constexpr std::size_t kUserDb = 0x1598;
constexpr std::size_t kTrackCount = 0x1778;
constexpr std::size_t kTrackBase = 0x1780;
constexpr std::size_t kInitFlag = 0x180c;
constexpr std::size_t kRecordStride = 0x1340;
constexpr std::size_t kRecordTrackId = 0x18;
constexpr std::size_t kRecordUserId = 0x24;
constexpr std::size_t kUserDbEntries = 0x28;
constexpr std::size_t kUserDbFeatures = 0x30;
constexpr std::size_t kUserDbCount = 0x48;
constexpr std::size_t kUserEntryStride = 0xc;
constexpr std::size_t kFeatureStride = 0x4100;
constexpr int kMaxFeatureSize = 0x4100;
constexpr std::size_t kFeatureElementStride = 0x410;
constexpr int kFeatureElementCount = 0x10;

bool CopyIn(void *destination, const void *source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return ok;
}

bool CopyOut(void *destination, const void *source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return ok;
}

bool CopyFieldIn(const void *object, std::size_t offset, void *destination, std::size_t bytes) {
    const auto base = reinterpret_cast<std::uintptr_t>(object);
    if (base == 0 || offset > UINTPTR_MAX - base) return false;
    return CopyIn(destination, reinterpret_cast<const void *>(base + offset), bytes);
}

bool CopyFieldOut(void *object, std::size_t offset, const void *source, std::size_t bytes) {
    const auto base = reinterpret_cast<std::uintptr_t>(object);
    if (base == 0 || offset > UINTPTR_MAX - base) return false;
    return CopyOut(reinterpret_cast<void *>(base + offset), source, bytes);
}

bool OffsetPointer(const void *base, std::size_t offset, const void *&result) {
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    if (address == 0 || offset > UINTPTR_MAX - address) return false;
    result = reinterpret_cast<const void *>(address + offset);
    return true;
}

bool OffsetPointer(void *base, std::size_t offset, void *&result) {
    const void *address = nullptr;
    if (!OffsetPointer(static_cast<const void *>(base), offset, address)) return false;
    result = const_cast<void *>(address);
    return true;
}

bool CheckContext(const void *context, int &error) {
    if (context == nullptr) {
        error = kErrNullContext;
        return false;
    }
    std::uint8_t initFlag = 0;
    if (!CopyFieldIn(context, kInitFlag, &initFlag, sizeof(initFlag))) {
        error = kErrInvalid;
        return false;
    }
    if (initFlag == 0) {
        error = kErrNotInitialized;
        return false;
    }
    return true;
}

int registerCallback(void *callback, void *userArg, void *context,
                     std::size_t cbOff, std::size_t argOff) {
    if (int error = 0; !CheckContext(context, error)) {
        return error;
    }
    if (!CopyFieldOut(context, cbOff, &callback, sizeof(callback)) ||
        !CopyFieldOut(context, argOff, &userArg, sizeof(userArg))) {
        return kErrInvalid;
    }
    return 0;
}

bool ReadUserEntry(const void *context, int32_t index, std::array<std::uint8_t, kUserEntryStride> &entry) {
    if (index < 0) return false;
    std::uint8_t *entries = nullptr;
    if (!CopyFieldIn(context, kUserDb + kUserDbEntries, &entries, sizeof(entries))) return false;
    const void *address = nullptr;
    if (!OffsetPointer(entries, static_cast<std::size_t>(index) * kUserEntryStride, address)) return false;
    return CopyIn(entry.data(), address, entry.size());
}

bool WriteUserEntry(const void *context, int32_t index, const std::array<std::uint8_t, kUserEntryStride> &entry) {
    if (index < 0) return false;
    std::uint8_t *entries = nullptr;
    if (!CopyFieldIn(context, kUserDb + kUserDbEntries, &entries, sizeof(entries))) return false;
    void *address = nullptr;
    if (!OffsetPointer(entries, static_cast<std::size_t>(index) * kUserEntryStride, address)) return false;
    std::array<std::uint8_t, kUserEntryStride> previous{};
    if (!CopyIn(previous.data(), address, previous.size())) return false;
    if (CopyOut(address, entry.data(), entry.size())) return true;
    CopyOut(address, previous.data(), previous.size());
    return false;
}

bool UserFeatureBlock(const void *context, int32_t index, std::uint8_t *&block) {
    if (index < 0) return false;
    std::uint8_t *features = nullptr;
    if (!CopyFieldIn(context, kUserDb + kUserDbFeatures, &features, sizeof(features))) return false;
    void *address = nullptr;
    if (!OffsetPointer(features, static_cast<std::size_t>(index) * kFeatureStride, address)) return false;
    block = static_cast<std::uint8_t *>(address);
    return true;
}

bool ReadTrackCount(const void *context, int32_t &count) {
    return CopyFieldIn(context, kTrackCount, &count, sizeof(count));
}

bool TrackRecord(const void *context, int32_t index, std::uint8_t *&record) {
    if (index < 0) return false;
    std::uint8_t *base = nullptr;
    if (!CopyFieldIn(context, kTrackBase, &base, sizeof(base))) return false;
    void *address = nullptr;
    if (!OffsetPointer(base, static_cast<std::size_t>(index) * kRecordStride, address)) return false;
    record = static_cast<std::uint8_t *>(address);
    return true;
}

bool ReadRecordI32(const std::uint8_t *record, std::size_t offset, int32_t &value) {
    const void *address = nullptr;
    if (!OffsetPointer(record, offset, address)) return false;
    return CopyIn(&value, address, sizeof(value));
}

bool WriteRecordI32(std::uint8_t *record, std::size_t offset, int32_t previous, int32_t value) {
    const void *address = nullptr;
    if (!OffsetPointer(record, offset, address)) return false;
    if (CopyOut(const_cast<void *>(address), &value, sizeof(value))) return true;
    CopyOut(const_cast<void *>(address), &previous, sizeof(previous));
    return false;
}

int userDbRegister(void *context, int userId, const void *feature, int featureSize) {
    if (userId <= 0 || feature == nullptr || featureSize > kMaxFeatureSize ||
        featureSize <= 0) {
        return kErrInvalid;
    }
    std::vector<std::uint8_t> localFeature(static_cast<std::size_t>(featureSize));
    if (!CopyIn(localFeature.data(), feature, localFeature.size())) {
        return kErrInvalid;
    }
    int32_t count = 0;
    if (!CopyFieldIn(context, kUserDb + kUserDbCount, &count, sizeof(count))) {
        return kErrInvalid;
    }
    if (count <= 0) {
        return kErrFull;
    }
    int32_t freeIndex = -1;
    bool haveFree = false;
    std::array<std::uint8_t, kUserEntryStride> freeEntry{};
    for (int32_t i = 0; i < count; ++i) {
        std::array<std::uint8_t, kUserEntryStride> entry{};
        if (!ReadUserEntry(context, i, entry)) {
            return kErrInvalid;
        }
        if (!haveFree && entry[0] == 0) {
            freeIndex = i;
            freeEntry = entry;
            haveFree = true;
        }
        int32_t existing = 0;
        std::memcpy(&existing, entry.data() + 8, sizeof(existing));
        if (existing == userId) {
            return kErrInvalid;
        }
    }
    if (freeIndex < 0) {
        return kErrFull;
    }
    std::uint8_t *features = nullptr;
    if (!UserFeatureBlock(context, freeIndex, features) ||
        !CopyOut(features, localFeature.data(), localFeature.size())) {
        return kErrInvalid;
    }
    freeEntry[0] = 1;
    std::memcpy(freeEntry.data() + 8, &userId, sizeof(userId));
    return WriteUserEntry(context, freeIndex, freeEntry) ? 0 : kErrInvalid;
}

bool wipeFeature(std::uint8_t *block) {
    const std::uint64_t sentinel = 0x1ffffffff;
    std::array<std::uint8_t, kFeatureElementStride> element{};
    std::memcpy(element.data() + 0x400, &sentinel, sizeof(sentinel));
    for (int i = 0; i < kFeatureElementCount; ++i) {
        void *address = nullptr;
        if (!OffsetPointer(block, static_cast<std::size_t>(i) * kFeatureElementStride, address) ||
            !CopyOut(address, element.data(), element.size())) {
            return false;
        }
    }
    return true;
}

int FindUserEntry(const void *context, int userId, int32_t &index, std::array<std::uint8_t, kUserEntryStride> &entry) {
    if (userId <= 0) {
        return kErrInvalid;
    }
    int32_t count = 0;
    if (!CopyFieldIn(context, kUserDb + kUserDbCount, &count, sizeof(count))) {
        return kErrInvalid;
    }
    if (count <= 0) {
        return kErrNotFound;
    }
    for (int32_t i = 0; i < count; ++i) {
        std::array<std::uint8_t, kUserEntryStride> candidate{};
        if (!ReadUserEntry(context, i, candidate)) {
            return kErrInvalid;
        }
        int32_t existing = 0;
        std::memcpy(&existing, candidate.data() + 8, sizeof(existing));
        if (candidate[0] != 0 && existing == userId) {
            index = i;
            entry = candidate;
            return 0;
        }
    }
    return kErrNotFound;
}

}
extern "C" {

int APS5_VABI sceFaceTrackerRegisterStartTrackingCallback(void *callback, void *userArg, void *context) {
    return registerCallback(callback, userArg, context, 0x1810, 0x1838);
}

int APS5_VABI sceFaceTrackerRegisterFixUserIdCallback(void *callback, void *userArg, void *context) {
    return registerCallback(callback, userArg, context, 0x1818, 0x1840);
}

int APS5_VABI sceFaceTrackerRegisterStopTrackingCallback(void *callback, void *userArg, void *context) {
    return registerCallback(callback, userArg, context, 0x1820, 0x1848);
}

int APS5_VABI sceFaceTrackerRegisterLostTargetCallback(void *callback, void *userArg, void *context) {
    return registerCallback(callback, userArg, context, 0x1828, 0x1850);
}

int APS5_VABI sceFaceTrackerRegisterRecoveryFromLostTargetCallback(void *callback, void *userArg, void *context) {
    return registerCallback(callback, userArg, context, 0x1830, 0x1858);
}

int APS5_VABI sceFaceTrackerStartTracking() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceFaceTrackerStopTracking() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceFaceTrackerReset() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceFaceTrackerRegisterUser(int userId, const void *feature, int featureSize, void *context) {
    if (int error = 0; !CheckContext(context, error)) {
        return error;
    }
    return userDbRegister(context, userId, feature, featureSize);
}

int APS5_VABI sceFaceTrackerUnregisterUser(int userId, void *context) {
    if (int error = 0; !CheckContext(context, error)) {
        return error;
    }
    int32_t index = -1;
    std::array<std::uint8_t, kUserEntryStride> entry{};
    if (const int result = FindUserEntry(context, userId, index, entry); result != 0) {
        return result;
    }
    std::uint8_t *features = nullptr;
    if (!UserFeatureBlock(context, index, features) || !wipeFeature(features)) {
        return kErrInvalid;
    }
    int32_t count = 0;
    if (!ReadTrackCount(context, count)) {
        return kErrInvalid;
    }
    for (int32_t i = 0; i < count; ++i) {
        std::uint8_t *record = nullptr;
        if (!TrackRecord(context, i, record)) {
            return kErrInvalid;
        }
        int32_t current = 0;
        if (!ReadRecordI32(record, kRecordUserId, current)) {
            return kErrInvalid;
        }
        if (current != userId) {
            continue;
        }
        if (!WriteRecordI32(record, kRecordUserId, current, -1)) {
            return kErrInvalid;
        }
    }
    const int32_t neg = -1;
    std::memcpy(entry.data() + 4, &neg, sizeof(neg));
    std::memcpy(entry.data() + 8, &neg, sizeof(neg));
    entry[0] = 0;
    return WriteUserEntry(context, index, entry) ? 0 : kErrInvalid;
}

int APS5_VABI sceFaceTrackerAddUserFeature() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceFaceTrackerGetUserFeature(int userId, void **feature, int *featureSize, void *context) {
    if (int error = 0; !CheckContext(context, error)) {
        return error;
    }
    if (userId <= 0 || !feature || !featureSize) {
        return kErrInvalid;
    }
    const int savedErrno = errno;
    void *probeFeature = nullptr;
    int probeSize = 0;
    const bool probedFeature = GuestCopyIn_nid_no_patch(&probeFeature, feature, sizeof(probeFeature));
    const bool probedSize = GuestCopyIn_nid_no_patch(&probeSize, featureSize, sizeof(probeSize));
    errno = savedErrno;
    if (!probedFeature || !probedSize) {
        return kErrInvalid;
    }
    int32_t count = 0;
    if (!CopyFieldIn(context, kUserDb + kUserDbCount, &count, sizeof(count))) {
        return kErrInvalid;
    }
    if (count <= 0) {
        return kErrNotFound;
    }
    for (int32_t i = 0; i < count; ++i) {
        std::array<std::uint8_t, kUserEntryStride> entry{};
        if (!ReadUserEntry(context, i, entry)) {
            return kErrInvalid;
        }
        int32_t existing = 0;
        std::memcpy(&existing, entry.data() + 8, sizeof(existing));
        if (entry[0] == 0 || existing != userId) {
            continue;
        }
        std::uint8_t *block = nullptr;
        if (!UserFeatureBlock(context, i, block)) {
            return kErrInvalid;
        }
        const int32_t size = kMaxFeatureSize;
        void *featurePointer = block;
        const int savedErrno = errno;
        const bool copiedFeature = GuestCopyOut_nid_no_patch(feature, &featurePointer, sizeof(featurePointer));
        const bool copiedSize = GuestCopyOut_nid_no_patch(featureSize, &size, sizeof(size));
        errno = savedErrno;
        if (!copiedFeature || !copiedSize) {
            return kErrInvalid;
        }
        return 0;
    }
    return kErrNotFound;
}

int APS5_VABI sceFaceTrackerGetUserIdByTrackId(int trackId, void *context) {
    if (int error = 0; !CheckContext(context, error)) {
        return error;
    }
    if (trackId < 0) {
        return kErrInvalid;
    }
    int32_t count = 0;
    if (!ReadTrackCount(context, count)) {
        return kErrInvalid;
    }
    if (count <= 0) {
        return kErrNotFound;
    }
    for (int32_t i = 0; i < count; ++i) {
        std::uint8_t *record = nullptr;
        if (!TrackRecord(context, i, record)) {
            return kErrInvalid;
        }
        int32_t currentTrack = 0;
        if (!ReadRecordI32(record, kRecordTrackId, currentTrack)) {
            return kErrInvalid;
        }
        if (currentTrack == trackId) {
            int32_t currentUser = 0;
            if (!ReadRecordI32(record, kRecordUserId, currentUser)) {
                return kErrInvalid;
            }
            return currentUser;
        }
    }
    return kErrNotFound;
}

int APS5_VABI sceFaceTrackerGetTrackIdByUserId(int userId, void *context) {
    if (int error = 0; !CheckContext(context, error)) {
        return error;
    }
    if (userId <= 0) {
        return kErrInvalid;
    }
    int32_t count = 0;
    if (!ReadTrackCount(context, count)) {
        return kErrInvalid;
    }
    if (count <= 0) {
        return kErrNotFound;
    }
    for (int32_t i = 0; i < count; ++i) {
        std::uint8_t *record = nullptr;
        if (!TrackRecord(context, i, record)) {
            return kErrInvalid;
        }
        int32_t currentUser = 0;
        if (!ReadRecordI32(record, kRecordUserId, currentUser)) {
            return kErrInvalid;
        }
        if (currentUser == userId) {
            int32_t currentTrack = 0;
            if (!ReadRecordI32(record, kRecordTrackId, currentTrack)) {
                return kErrInvalid;
            }
            return currentTrack;
        }
    }
    return kErrNotFound;
}

int APS5_VABI sceFaceTrackerGetDefaultConfig(void *config) {
    if (config == nullptr) {
        return kErrInvalid;
    }
    std::uint32_t param[0x38 / 4] = {};
    std::array<std::uint8_t, 0x7e> localConfig{};
    auto *out = reinterpret_cast<std::uint32_t *>(localConfig.data());
    if (sceFaceDetectionGetDefaultParam(param) == 0) {
        out[0x00 / 4] = param[0x08 / 4];
        out[0x04 / 4] = param[0x10 / 4];
        out[0x08 / 4] = param[0x0c / 4];
        out[0x0c / 4] = 0;
        out[0x10 / 4] = 0;
        out[0x14 / 4] = param[0x1c / 4];
        out[0x18 / 4] = param[0x20 / 4];
        out[0x1c / 4] = 0;
        out[0x20 / 4] = 0;
        out[0x24 / 4] = param[0x2c / 4];
        out[0x28 / 4] = param[0x30 / 4];
        out[0x2c / 4] = 0;
        out[0x30 / 4] = 0x20;
        out[0x34 / 4] = 4;
    }
    out[0x38 / 4] = 0x3f574bc7;
    out[0x3c / 4] = 0x40000000;
    out[0x40 / 4] = 0x40000000;
    out[0x44 / 4] = 2;
    out[0x48 / 4] = 2;
    out[0x4c / 4] = 0x3e99999a;
    out[0x50 / 4] = 4;
    out[0x54 / 4] = 0x42b40000;
    out[0x58 / 4] = 5;
    out[0x5c / 4] = 0x42480000;
    out[0x60 / 4] = 0xa;
    localConfig[0x64] = 1;
    out[0x68 / 4] = 0xf;
    out[0x6c / 4] = 0x42500000;
    out[0x70 / 4] = 0x1e;
    out[0x74 / 4] = 0xf;
    out[0x78 / 4] = 5;
    const std::uint16_t tail = 0x101;
    std::memcpy(localConfig.data() + 0x7c, &tail, sizeof(tail));
    return CopyOut(config, localConfig.data(), localConfig.size()) ? 0 : kErrInvalid;
}

int APS5_VABI sceFaceTrackerGetWorkingMemorySize() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceFaceTrackerInitialize() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceFaceTrackerFinalize() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceFaceTrackerUpdate() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceFaceTrackerSearchTarget() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceFaceTrackerGetResult() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

}
