#include "prx/libSceRegMgr/include/Api.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

namespace {

constexpr int SCE_REG_MGR_ERROR_INVALID_PARAM = static_cast<int>(0x80820001);
constexpr int SCE_REG_MGR_ERROR_NOT_FOUND = static_cast<int>(0x80820002);
constexpr int SCE_REG_MGR_ERROR_BUFFER_TOO_SMALL = static_cast<int>(0x80820004);
constexpr int SCE_REG_MGR_ERROR_INVALID_TYPE = static_cast<int>(0x80820006);
constexpr int SCE_REG_MGR_NONSYS_ERROR_INVALID_PARAM = static_cast<int>(0x800D0202);
constexpr int SCE_REG_MGR_NONSYS_ERROR_UNKNOWN_KEY = static_cast<int>(0x800D0203);
constexpr int SCE_REG_MGR_NONSYS_ERROR_BUFFER_TOO_BIG = static_cast<int>(0x800D0208);
constexpr std::size_t SCE_REG_MGR_NONSYS_MAX_SIZE = 0x800;
constexpr std::size_t SCE_REG_MGR_MAX_STRING_SIZE = 1024 * 1024;

enum EntryType {
    TypeInt = 0,
    TypeStr = 1,
    TypeBin = 2,
};

struct RegEntry {
    EntryType type = TypeInt;
    int32_t intVal = 0;
    std::string strVal;
    std::vector<uint8_t> binVal;
    uint8_t changedMask = 0;
    bool present = false;
};

constexpr std::size_t SCE_REG_MGR_MAX_BINARY_SIZE = 1024 * 1024;

bool CopyOutReg(void* out, const void* src, std::size_t size) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(out, src, size);
    errno = savedErrno;
    return copied;
}

class RegistryStore {
public:
    RegistryStore() = default;

    int getInt(int64_t key, int32_t* out) {
        if (out == nullptr) return SCE_REG_MGR_ERROR_INVALID_PARAM;
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = entries_.find(key);
        if (it == entries_.end() || !it->second.present) return SCE_REG_MGR_ERROR_NOT_FOUND;
        if (it->second.type != TypeInt) return SCE_REG_MGR_ERROR_INVALID_TYPE;
        const int32_t val = it->second.intVal;
        return CopyOutReg(out, &val, sizeof(val)) ? 0 : SCE_REG_MGR_ERROR_INVALID_PARAM;
    }

    int getStr(int64_t key, char* out, int len) {
        if (out == nullptr || len < 0) return SCE_REG_MGR_ERROR_INVALID_PARAM;
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = entries_.find(key);
        if (it == entries_.end() || !it->second.present) return SCE_REG_MGR_ERROR_NOT_FOUND;
        if (it->second.type != TypeStr) return SCE_REG_MGR_ERROR_INVALID_TYPE;
        if (static_cast<size_t>(len) <= it->second.strVal.size()) return SCE_REG_MGR_ERROR_BUFFER_TOO_SMALL;
        return CopyOutReg(out, it->second.strVal.c_str(), it->second.strVal.size() + 1) ? 0 : SCE_REG_MGR_ERROR_INVALID_PARAM;
    }

    int getBin(int64_t key, void* out, int size) {
        if (out == nullptr || size < 0) return SCE_REG_MGR_ERROR_INVALID_PARAM;
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = entries_.find(key);
        if (it == entries_.end() || !it->second.present) return SCE_REG_MGR_ERROR_NOT_FOUND;
        if (it->second.type != TypeBin) return SCE_REG_MGR_ERROR_INVALID_TYPE;
        if (static_cast<size_t>(size) < it->second.binVal.size()) return SCE_REG_MGR_ERROR_BUFFER_TOO_SMALL;
        return CopyOutReg(out, it->second.binVal.data(), it->second.binVal.size()) ? 0 : SCE_REG_MGR_ERROR_INVALID_PARAM;
    }

    int setInt(int64_t key, int32_t value) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto [it, inserted] = entries_.try_emplace(key);
        RegEntry& entry = it->second;
        if (!inserted && entry.present && entry.type != TypeInt) return SCE_REG_MGR_ERROR_INVALID_TYPE;
        const bool changed = inserted || !entry.present || entry.intVal != value;
        entry.type = TypeInt;
        entry.intVal = value;
        entry.strVal.clear();
        entry.binVal.clear();
        entry.present = true;
        if (changed) entry.changedMask = 0xff;
        return 0;
    }

    int setStr(int64_t key, const char* value, size_t length) {
        if (value == nullptr) return SCE_REG_MGR_ERROR_INVALID_PARAM;
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = entries_.find(key);
        if (it != entries_.end() && it->second.present && it->second.type != TypeStr) return SCE_REG_MGR_ERROR_INVALID_TYPE;
        std::array<char, 256> bytes;
        std::string text;
        const int savedErrno = errno;
        const auto address = reinterpret_cast<std::uintptr_t>(value);
        for (std::size_t offset = 0; offset < length;) {
            if (text.size() > SCE_REG_MGR_MAX_STRING_SIZE || offset > UINTPTR_MAX - address) {
                errno = savedErrno;
                return SCE_REG_MGR_ERROR_INVALID_PARAM;
            }
            const std::size_t count = std::min({length - offset, bytes.size(),
                SCE_REG_MGR_MAX_STRING_SIZE + 1 - text.size()});
            const auto current = address + offset;
            if (count - 1 <= UINTPTR_MAX - current && GuestCopyIn_nid_no_patch(bytes.data(),
                    reinterpret_cast<const void*>(current), count)) {
                const auto end = std::find(bytes.begin(), bytes.begin() + count, '\0');
                text.append(bytes.data(), static_cast<std::size_t>(end - bytes.begin()));
                if (end != bytes.begin() + count) break;
                offset += count;
            } else {
                bool terminated = false;
                for (std::size_t index = 0; index < count; ++index) {
                    char character = 0;
                    if (index > UINTPTR_MAX - current || !GuestCopyIn_nid_no_patch(&character,
                            reinterpret_cast<const void*>(current + index), 1)) {
                        errno = savedErrno;
                        return SCE_REG_MGR_ERROR_INVALID_PARAM;
                    }
                    if (character == '\0') {
                        terminated = true;
                        break;
                    }
                    text.push_back(character);
                }
                if (terminated) break;
                offset += count;
            }
        }
        errno = savedErrno;
        if (text.size() > SCE_REG_MGR_MAX_STRING_SIZE) return SCE_REG_MGR_ERROR_INVALID_PARAM;
        if (it == entries_.end()) {
            RegEntry entry;
            entry.type = TypeStr;
            entry.strVal = std::move(text);
            entry.changedMask = 0xff;
            entry.present = true;
            entries_.emplace(key, std::move(entry));
            return 0;
        }
        RegEntry& entry = it->second;
        const bool changed = !entry.present || entry.strVal != text;
        entry.type = TypeStr;
        entry.intVal = 0;
        if (changed) {
            entry.strVal = std::move(text);
            entry.changedMask = 0xff;
        }
        entry.binVal.clear();
        entry.present = true;
        return 0;
    }

    int setBin(int64_t key, const void* value, size_t size) {
        if (value == nullptr) return SCE_REG_MGR_ERROR_INVALID_PARAM;
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = entries_.find(key);
        if (it != entries_.end() && it->second.present && it->second.type != TypeBin) return SCE_REG_MGR_ERROR_INVALID_TYPE;
        if (size > SCE_REG_MGR_MAX_BINARY_SIZE) return SCE_REG_MGR_ERROR_INVALID_PARAM;
        std::array<std::uint8_t, 256> stackBytes;
        std::vector<std::uint8_t> heapBytes;
        std::uint8_t* data = stackBytes.data();
        if (size > stackBytes.size()) {
            heapBytes.resize(size);
            data = heapBytes.data();
        }
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(data, value, size);
        errno = savedErrno;
        if (!copied) return SCE_REG_MGR_ERROR_INVALID_PARAM;
        if (it == entries_.end()) {
            RegEntry entry;
            entry.type = TypeBin;
            if (!heapBytes.empty()) entry.binVal = std::move(heapBytes);
            else entry.binVal.assign(data, data + size);
            entry.changedMask = 0xff;
            entry.present = true;
            entries_.emplace(key, std::move(entry));
            return 0;
        }
        RegEntry& entry = it->second;
        const bool changed = !entry.present || entry.binVal.size() != size ||
                             (size != 0 && std::memcmp(entry.binVal.data(), data, size) != 0);
        entry.type = TypeBin;
        entry.intVal = 0;
        entry.strVal.clear();
        if (changed) {
            if (!heapBytes.empty()) entry.binVal = std::move(heapBytes);
            else entry.binVal.assign(data, data + size);
            entry.changedMask = 0xff;
        }
        entry.present = true;
        return 0;
    }

    int resetVal(uint32_t key) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = entries_.find(key);
        if (it != entries_.end() && it->second.present) {
            it->second.present = false;
            std::string().swap(it->second.strVal);
            std::vector<uint8_t>().swap(it->second.binVal);
            it->second.changedMask = 0xff;
        }
        return 0;
    }

    int isChange(uint32_t key, uint32_t consumer) {
        const uint32_t index = consumer - 0x0d010001u;
        const bool known = (index < 32u && (((0x8000808bu >> index) & 1u) != 0u)) || consumer == 0x0d890080u;
        if (!known) return 0;
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = entries_.find(key);
        if (it == entries_.end()) return 0;
        const auto mask = static_cast<uint8_t>(consumer);
        const bool changed = (it->second.changedMask & mask) != 0;
        it->second.changedMask &= static_cast<uint8_t>(~mask);
        return changed ? 1 : 0;
    }

private:
    std::mutex mutex_;
    std::unordered_map<int64_t, RegEntry> entries_;
};

RegistryStore gStore;

} // namespace

extern "C" {

int APS5_VABI sceRegMgrGetBin(std::int64_t optionId, void* data, int size) {
    return gStore.getBin(optionId, data, size);
}

int APS5_VABI sceRegMgrGetInt(std::int64_t optionId, int32_t* outInt) {
    return gStore.getInt(optionId, outInt);
}

int APS5_VABI sceRegMgrGetStr(std::int64_t optionId, char* outString, int stringLength) {
    return gStore.getStr(optionId, outString, stringLength);
}
int APS5_VABI sceRegMgrSetBin(std::uint32_t optionId, const void* data, std::size_t size) {
    if (size == 0) throw std::runtime_error("sceRegMgrSetBin: a zero-length write is unmeasured");
    return gStore.setBin(optionId, data, size);
}
int APS5_VABI sceRegMgrSetInt(int32_t optionId, int32_t inInt) {
    return gStore.setInt(static_cast<std::uint32_t>(optionId), inInt);
}
int APS5_VABI sceRegMgrSetStr(int32_t optionId, const char* inStirng, std::size_t stringLength) {
    if (stringLength == 0) throw std::runtime_error("sceRegMgrSetStr: a zero-length write is unmeasured");
    return gStore.setStr(static_cast<std::uint32_t>(optionId), inStirng, stringLength);
}
std::int32_t APS5_VABI sceRegMgrNonSysGetInt(std::int64_t key, std::int32_t type, std::int32_t* data) {
    (void)type;
    if (data == nullptr) return SCE_REG_MGR_NONSYS_ERROR_INVALID_PARAM;
    return gStore.getInt(key, data);
}

int APS5_VABI sceRegMgrCheckError(void) {
    return 0;
}

int APS5_VABI sceRegMgrCheckIntVal(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrGetBinInitVal(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrGetIntInitVal(std::uint32_t optionId, std::int32_t* outInt) {
    if (outInt == nullptr) return SCE_REG_MGR_NONSYS_ERROR_INVALID_PARAM;
    if (optionId >= 1 && optionId <= 3) return SCE_REG_MGR_NONSYS_ERROR_UNKNOWN_KEY;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRegMgrGetStrInitVal(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrGetVersion(void) {
    return static_cast<int>(0x01140001);
}

int APS5_VABI sceRegMgrIsChange(std::uint32_t optionId, std::uint32_t consumer) {
    return gStore.isChange(optionId, consumer);
}

int APS5_VABI sceRegMgrEvtGetCnt(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrEvtGetRegId(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrResetVal(std::int32_t optionId, std::int32_t unk) {
    (void)unk;
    return gStore.resetVal(static_cast<std::uint32_t>(optionId));
}

int APS5_VABI sceRegMgrSetInitLevel(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrSrvCnvRegionInt(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrSrvCnvRegionStr(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrSrvGetMachineType(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrSrvGetQAFforReg(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrSrvGetRealMachineType(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrSrvGetRegion(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrSrvGetRegionStr(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrBackupNeedMem(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrBackupPullData(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrBackupPushData(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrBackupPullDataGkp(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrBackupPushDataGkp(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrCntlStart(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrCntlDeleteReg(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrCntlGetFilesCount(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrCntlGetFileName(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrCntSetInitReinst(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrIsInitOK(void) {
    return 1;
}

int APS5_VABI sceRegMgrGetInitError(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrRecoverRegNvs(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrNonSysCheckError(void) {
    return 0;
}

int APS5_VABI sceRegMgrNonSysGetBin(std::int64_t key, std::int32_t type, void* data, std::size_t size) {
    (void)type;
    if (data == nullptr) return SCE_REG_MGR_NONSYS_ERROR_INVALID_PARAM;
    if (size > SCE_REG_MGR_NONSYS_MAX_SIZE) return SCE_REG_MGR_NONSYS_ERROR_BUFFER_TOO_BIG;
    if (size == 0) return SCE_REG_MGR_ERROR_BUFFER_TOO_SMALL;
    return gStore.getBin(key, data, static_cast<int>(size));
}

int APS5_VABI sceRegMgrNonSysGetStr(std::int64_t key, std::int32_t type, char* data, std::size_t size) {
    (void)type;
    if (data == nullptr) return SCE_REG_MGR_NONSYS_ERROR_INVALID_PARAM;
    if (size > SCE_REG_MGR_NONSYS_MAX_SIZE) return SCE_REG_MGR_NONSYS_ERROR_BUFFER_TOO_BIG;
    if (size == 0) return SCE_REG_MGR_ERROR_BUFFER_TOO_SMALL;
    return gStore.getStr(key, data, static_cast<int>(size));
}

int APS5_VABI sceRegMgrNonSysSetBin(std::int64_t key, std::int32_t type, const void* data, std::size_t size) {
    (void)type;
    if (data == nullptr) return SCE_REG_MGR_NONSYS_ERROR_INVALID_PARAM;
    if (size > SCE_REG_MGR_NONSYS_MAX_SIZE) return SCE_REG_MGR_NONSYS_ERROR_BUFFER_TOO_BIG;
    return gStore.setBin(key, data, size);
}

int APS5_VABI sceRegMgrNonSysSetInt(std::int64_t key, std::int32_t type, std::int32_t value) {
    (void)type;
    return gStore.setInt(key, value);
}

int APS5_VABI sceRegMgrNonSysSetStr(std::int64_t key, std::int32_t type, const char* data, std::size_t size) {
    (void)type;
    if (data == nullptr) return SCE_REG_MGR_NONSYS_ERROR_INVALID_PARAM;
    if (size > SCE_REG_MGR_NONSYS_MAX_SIZE) return SCE_REG_MGR_NONSYS_ERROR_BUFFER_TOO_BIG;
    return gStore.setStr(key, data, size);
}

int APS5_VABI sceRegMgrGetVersionForPS4(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrBackupNeedMemForPS4(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrBackupPullDataForPS4(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrBackupPushDataForPS4(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrEvtGetCntForPS4(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrEvtGetRegIdForPS4(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

char* APS5_VABI sceRegMgrStrncpy(char* destination, const char* source, std::size_t size) {
    if (destination == nullptr || source == nullptr)
        return reinterpret_cast<char*>(static_cast<std::uintptr_t>(1));
    if (size == 0) return destination;
    const int savedErrno = errno;
    const auto dstAddress = reinterpret_cast<std::uintptr_t>(destination);
    const auto srcAddress = reinterpret_cast<std::uintptr_t>(source);
    std::array<char, 4096> chunk{};
    bool terminated = false;
    std::size_t offset = 0;
    while (offset < size && !terminated) {
        if (offset > UINTPTR_MAX - srcAddress || offset > UINTPTR_MAX - dstAddress) {
            errno = savedErrno;
            return reinterpret_cast<char*>(static_cast<std::uintptr_t>(1));
        }
        const std::size_t count = std::min(size - offset, chunk.size());
        const auto currentSrc = srcAddress + offset;
        std::size_t readCount = count;
        if (count - 1 <= UINTPTR_MAX - currentSrc &&
            GuestCopyIn_nid_no_patch(chunk.data(), reinterpret_cast<const void*>(currentSrc), count)) {
            const auto end = std::find(chunk.begin(), chunk.begin() + count, '\0');
            if (end != chunk.begin() + count) {
                readCount = static_cast<std::size_t>(end - chunk.begin()) + 1;
                terminated = true;
            }
        } else {
            readCount = 0;
            for (std::size_t index = 0; index < count; ++index) {
                char character = 0;
                if (index > UINTPTR_MAX - currentSrc ||
                    !GuestCopyIn_nid_no_patch(&character, reinterpret_cast<const void*>(currentSrc + index), 1)) {
                    errno = savedErrno;
                    return reinterpret_cast<char*>(static_cast<std::uintptr_t>(1));
                }
                chunk[index] = character;
                ++readCount;
                if (character == '\0') {
                    terminated = true;
                    break;
                }
            }
        }
        if (readCount - 1 > UINTPTR_MAX - (dstAddress + offset) ||
            !GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(dstAddress + offset), chunk.data(), readCount)) {
            errno = savedErrno;
            return reinterpret_cast<char*>(static_cast<std::uintptr_t>(1));
        }
        offset += readCount;
    }
    if (offset < size) {
        chunk.fill('\0');
        while (offset < size) {
            if (offset > UINTPTR_MAX - dstAddress) {
                errno = savedErrno;
                return reinterpret_cast<char*>(static_cast<std::uintptr_t>(1));
            }
            const std::size_t count = std::min(size - offset, chunk.size());
            if (!GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(dstAddress + offset), chunk.data(), count)) {
                errno = savedErrno;
                return reinterpret_cast<char*>(static_cast<std::uintptr_t>(1));
            }
            offset += count;
        }
    }
    errno = savedErrno;
    return destination;
}

void* APS5_VABI sceRegMgrMemset(void* destination, int value, std::size_t size) {
    if (destination == nullptr) return reinterpret_cast<void*>(static_cast<std::uintptr_t>(1));
    if (size == 0) return destination;
    std::array<std::uint8_t, 4096> fill{};
    fill.fill(static_cast<std::uint8_t>(value));
    const int savedErrno = errno;
    const auto base = reinterpret_cast<std::uintptr_t>(destination);
    for (std::size_t offset = 0; offset < size;) {
        if (offset > UINTPTR_MAX - base) {
            errno = savedErrno;
            return reinterpret_cast<void*>(static_cast<std::uintptr_t>(1));
        }
        const std::size_t count = std::min(size - offset, fill.size());
        if (!GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(base + offset), fill.data(), count)) {
            errno = savedErrno;
            return reinterpret_cast<void*>(static_cast<std::uintptr_t>(1));
        }
        offset += count;
    }
    errno = savedErrno;
    return destination;
}

int APS5_VABI sceRegMgrSetbin(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrToolGetUpdateCnt(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrToolGetEntryCnt(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrToolDataCheckGet(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrDrvGetUpdateCnt(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrDrvGetEntCnt(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrDrvDataOpen(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrDrvDataCheckGet(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrDrvDataClose(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrToolGetInfo(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrLogPull(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrCntlStopHdd(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrPrintInfo(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceRegMgrLogStart(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

}
