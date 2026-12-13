#include "prx/libSceNpTrophy2/include/Api.hpp"
#include <cerrno>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_set>

#include "prx/libSceNpTrophy2/include/NpTrophy2.hpp"
#include "prx/libc/include/General.hpp"

namespace NpTrophy2 {

namespace {

struct Handles {
    std::mutex mutex;
    std::unordered_set<int> active;
    int next = NP_TROPHY2_HANDLE_DEFAULT;
};

Handles& handles() {
    static Handles table;
    return table;
}

int nextHandleId(int id) {
    return id == std::numeric_limits<int>::max() ? NP_TROPHY2_HANDLE_DEFAULT : id + 1;
}

bool copyOutHandle(int* handle, int created) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(handle, &created, sizeof(created));
    errno = savedErrno;
    return copied;
}

bool createHandle(int* handle) {
    auto& table = handles();
    std::lock_guard lock(table.mutex);
    int candidate = table.next < NP_TROPHY2_HANDLE_DEFAULT ? NP_TROPHY2_HANDLE_DEFAULT : table.next;
    const int start = candidate;
    while (table.active.find(candidate) != table.active.end()) {
        candidate = nextHandleId(candidate);
        if (candidate == start) {
            throw std::runtime_error("sceNpTrophy2CreateHandle: handle table exhausted");
        }
    }
    if (!copyOutHandle(handle, candidate)) {
        return false;
    }
    table.active.insert(candidate);
    table.next = nextHandleId(candidate);
    return true;
}

void destroyHandle(int handle) {
    auto& table = handles();
    std::lock_guard lock(table.mutex);
    table.active.erase(handle);
}

}

}

extern "C" {

int APS5_VABI sceNpTrophy2CreateHandle(int* handle) {
    if (handle == nullptr) {
        APS5_INVALID_ARG_EX;
    }
    if (!NpTrophy2::createHandle(handle)) {
        APS5_INVALID_ARG_EX;
    }
    return SCE_NP_TROPHY2_OK;
}

int APS5_VABI sceNpTrophy2DestroyHandle(int handle) {
    NpTrophy2::destroyHandle(handle);
    return SCE_NP_TROPHY2_OK;
}

int APS5_VABI sceNpTrophy2AbortHandle(int handle) {
    (void)handle;
    return SCE_NP_TROPHY2_OK;
}

}
