#include "prx/libSceNpUniversalDataSystem/include/Api.hpp"
#include <cerrno>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include "NpUniversalDataSystem.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

namespace {

struct Handles {
    std::mutex mutex;
    std::unordered_set<int> live;
    int next = NP_UNIVERSAL_DATA_SYSTEM_HANDLE_DEFAULT;
};

Handles& handles() {
    static Handles table;
    return table;
}

}

extern "C" {

int APS5_VABI sceNpUniversalDataSystemCreateHandle(int* handle) {
    if (handle == nullptr) {
        APS5_INVALID_ARG_EX;
    }
    auto& table = handles();
    std::lock_guard lock(table.mutex);
    if (table.next == std::numeric_limits<int>::max()) {
        throw std::runtime_error(std::string(__func__) + ": handles exhausted");
    }
    const int value = table.next;
    const bool copied = GuestCopyOut_nid_no_patch(handle, &value, sizeof(value));
    if (!copied) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_ARGUMENT;
    table.live.insert(value);
    ++table.next;
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemDestroyHandle(int handle) {
    auto& table = handles();
    std::lock_guard lock(table.mutex);
    if (table.live.erase(handle) == 0) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_HANDLE;
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemAbortHandle(int handle) {
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

}
