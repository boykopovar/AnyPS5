#ifndef CORE_LIBS_PRX_LIBSCESAVEDATANATIVE_SAVEDATA_HPP
#define CORE_LIBS_PRX_LIBSCESAVEDATANATIVE_SAVEDATA_HPP

#include <array>
#include <cstdint>
#include <mutex>
#include <string>

constexpr int SAVE_DATA_OK = 0;
// Values follow the SDK error table (0x809F0000 + code): 2 OUT_OF_MEMORY, 3 BUSY, 4 NOT_MOUNTED, 7 EXISTS, 8 NOT_FOUND, 0xB INTERNAL, 0xC MOUNT_FULL.
constexpr int SAVE_DATA_ERROR_PARAMETER = -2137063424;
constexpr int SAVE_DATA_ERROR_NOT_INITIALIZED = -2137063423;
constexpr int SAVE_DATA_ERROR_ALREADY_INITIALIZED = -2137063419;  // 0x809F0005
constexpr int SAVE_DATA_ERROR_OUT_OF_MEMORY = -2137063422;
constexpr int SAVE_DATA_ERROR_BUSY = -2137063421;
constexpr int SAVE_DATA_ERROR_BAD_MOUNTED = static_cast<int>(0x809F000D);
constexpr int SAVE_DATA_ERROR_NOT_MOUNTED = -2137063420;
constexpr int SAVE_DATA_ERROR_MOUNT_FULL = -2137063412;
constexpr int SAVE_DATA_ERROR_EXISTS = -2137063417;
constexpr int SAVE_DATA_ERROR_NOT_FOUND = -2137063416;
constexpr int SAVE_DATA_ERROR_NO_SPACE_FS = -2137063414;
constexpr int SAVE_DATA_ERROR_INTERNAL = -2137063413;          // 0x809F000B
constexpr int SAVE_DATA_ERROR_INVALID_LOGIN_USER = -2137063407;  // 0x809F0011
constexpr int SAVE_DATA_ERROR_MEMORY_NOT_READY = -2137063406;  // 0x809F0012
constexpr int SAVE_DATA_ERROR_NOT_SIGNED_IN = -2137030654;  // 0x809F8002

constexpr std::uint32_t SAVE_DATA_MOUNT_MODE_RDONLY = 1;
constexpr std::uint32_t SAVE_DATA_MOUNT_MODE_RDWR = 2;
constexpr std::uint32_t SAVE_DATA_MOUNT_MODE_CREATE = 4;
constexpr std::uint32_t SAVE_DATA_MOUNT_MODE_CREATE2 = 32;
constexpr std::uint32_t SAVE_DATA_UMOUNT_MODE_BACKUP = 0x10000;
constexpr std::uint32_t SAVE_DATA_UMOUNT_MODE_BACKUP_FORCE = 0x1;
constexpr std::uint32_t SAVE_DATA_UMOUNT_MODE_INVALIDATE = 0x2;
constexpr std::uint32_t SAVE_DATA_PREPARE_MODE_MASK = 0x3;
constexpr std::uint32_t SAVE_DATA_MEMORY_SYNC_BLOCKING = 1;
constexpr std::uint32_t SAVE_DATA_COMMIT_MODE_BACKUP = 0x1;

constexpr std::uint64_t SAVE_DATA_BLOCKS_MIN2 = 96;
constexpr std::uint64_t SAVE_DATA_BLOCKS_MAX = 16384;
constexpr std::uint32_t SAVE_DATA_PARAM_TYPE_ALL = 0;
constexpr std::uint32_t SAVE_DATA_PARAM_TYPE_TITLE = 1;
constexpr std::uint32_t SAVE_DATA_PARAM_TYPE_SUB_TITLE = 2;
constexpr std::uint32_t SAVE_DATA_PARAM_TYPE_DETAIL = 3;
constexpr std::uint32_t SAVE_DATA_PARAM_TYPE_USER_PARAM = 4;
constexpr std::uint32_t SAVE_DATA_PARAM_TYPE_MTIME = 5;

constexpr std::uint32_t SAVE_DATA_SORT_KEY_DIRNAME = 0;
constexpr std::uint32_t SAVE_DATA_SORT_KEY_USER_PARAM = 1;
constexpr std::uint32_t SAVE_DATA_SORT_KEY_BLOCKS = 2;
constexpr std::uint32_t SAVE_DATA_SORT_KEY_MTIME = 3;
constexpr std::uint32_t SAVE_DATA_SORT_KEY_FREE_BLOCKS = 5;
constexpr std::uint32_t SAVE_DATA_SORT_ORDER_ASCENT = 0;
constexpr std::uint32_t SAVE_DATA_SORT_ORDER_DESCENT = 1;

constexpr std::size_t SAVE_DATA_MOUNT_SLOTS = 16;

struct MountSlot {
    bool used = false;
    std::int32_t user_id = 0;
    std::string mount_point;
    std::string real_path;
    std::int32_t resource = 0;
    std::string transaction_dir;
    bool committed = false;
    bool read_only = false;

    bool can_write() const {
        return !read_only || !transaction_dir.empty();
    }

    std::string data_path() const {
        return transaction_dir.empty() ? real_path : transaction_dir + "/save";
    }
};

inline std::array<MountSlot, SAVE_DATA_MOUNT_SLOTS> g_slots;
inline std::mutex g_slots_mutex;

inline int find_slot_by_mount_point(const char* mount_point) {
    if (mount_point == nullptr) {
        return -1;
    }
    for (int i = 0; i < static_cast<int>(SAVE_DATA_MOUNT_SLOTS); i++) {
        if (g_slots[i].used && g_slots[i].mount_point == mount_point) {
            return i;
        }
    }
    return -1;
}

inline int find_free_slot() {
    for (int i = 0; i < static_cast<int>(SAVE_DATA_MOUNT_SLOTS); i++) {
        if (!g_slots[i].used) {
            return i;
        }
    }
    return -1;
}

inline bool any_slot_used() {
    for (const auto& s : g_slots) {
        if (s.used) {
            return true;
        }
    }
    return false;
}

#endif
