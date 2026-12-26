#include "prx/libkernel/include/LibKernelSysProviders.hpp"
#include "prx/libkernel_sys/include/AdditionalExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace {

constexpr int GuestEsrch = 3;
constexpr int GuestEinval = 22;
constexpr int GuestEagain = 35;
constexpr std::size_t NameCapacity = 32;
constexpr std::uint32_t FirstId = 1;
constexpr std::uint32_t LastId = 0xFFFF;
constexpr std::uint16_t TypeTag = 0x1000;
constexpr std::uint32_t OccupiedFlag = 0x10000u;

std::mutex namedObjectMutex;
std::vector<std::uint32_t> slotTypes;
std::vector<std::uint32_t> releasedIds;
std::uint32_t nextUnusedId = FirstId;

int Fail(int error) {
    *__error_nid_no_patch() = error;
    return -1;
}

}

extern "C" {

int GuestNamedObjectCreate_nid_no_patch(const char* name, void* object, std::uint32_t type) {
    static_cast<void>(object);
    if (name == nullptr) return Fail(GuestEinval);
    std::string copy;
    if (const int error = CopyGuestString_nid_no_patch(name, NameCapacity, copy)) return Fail(error);
    std::lock_guard lock(namedObjectMutex);
    std::uint32_t id = 0;
    if (!releasedIds.empty()) {
        std::pop_heap(releasedIds.begin(), releasedIds.end(), std::greater<std::uint32_t>{});
        id = releasedIds.back();
        releasedIds.pop_back();
    } else {
        if (nextUnusedId > LastId) return Fail(GuestEagain);
        id = nextUnusedId++;
        if (id >= slotTypes.size()) {
            slotTypes.resize(std::min<std::size_t>(LastId + 1, std::max<std::size_t>(slotTypes.size() * 2, 256)), 0);
        }
    }
    slotTypes[id] = static_cast<std::uint32_t>(static_cast<std::uint16_t>(type)) | OccupiedFlag;
    return static_cast<int>(id);
}

int APS5_VABI __sys_namedobj_create_nid_postfix(const char* name, void* object, std::uint32_t type) {
    return GuestNamedObjectCreate_nid_no_patch(name, object, type);
}

int GuestNamedObjectDelete_nid_no_patch(std::uint32_t id, std::uint32_t type) {
    std::lock_guard lock(namedObjectMutex);
    if (id >= slotTypes.size()) return Fail(GuestEsrch);
    const std::uint32_t entry = slotTypes[id];
    if ((entry & OccupiedFlag) == 0) return Fail(GuestEsrch);
    if ((static_cast<std::uint16_t>(entry) | TypeTag) != (static_cast<std::uint16_t>(type) | TypeTag)) return Fail(GuestEsrch);
    releasedIds.push_back(id);
    std::push_heap(releasedIds.begin(), releasedIds.end(), std::greater<std::uint32_t>{});
    slotTypes[id] = 0;
    return 0;
}

int APS5_VABI __sys_namedobj_delete_nid_postfix(std::uint32_t id, std::uint32_t type) {
    return GuestNamedObjectDelete_nid_no_patch(id, type);
}

}
