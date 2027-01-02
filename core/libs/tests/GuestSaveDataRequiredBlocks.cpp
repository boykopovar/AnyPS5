#include "prx/libSceSaveData/include/InventoryExports.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

constexpr int RequiredBlocksNull = static_cast<int>(0x809F8004u);

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    std::abort();
}

template <typename Fn>
bool Faults(Fn&& fn) {
    try {
        fn();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        return std::strstr(message, "sceSaveDataGetRequiredBlocksForCdlg") != nullptr &&
            std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

}

int main() {
    Require(sceSaveDataGetRequiredBlocksForCdlg(nullptr) == RequiredBlocksNull, "a null output was not refused with 0x809f8004");
    std::uint64_t blocks = 0x5a5a5a5a5a5a5a5aull;
    Require(sceSaveDataGetRequiredBlocksForCdlg(&blocks) == 0 && blocks == 0, "the required block count was not 0 before any no-space mount");
    errno = 71;
    Require(Faults([&] { sceSaveDataGetRequiredBlocksForCdlg(reinterpret_cast<std::uint64_t*>(0x10)); }), "an unwritable output did not fault");
    Require(errno == 71, "the unwritable output fault changed errno");
    std::puts("guest save data required blocks tests passed");
    return 0;
}
