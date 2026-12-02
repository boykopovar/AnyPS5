#include "prx/libSceFreeTypeOt/libSceFreeTypeOt.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <initializer_list>
#include <limits>

namespace {

using FreeType::GuestLibrary;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libSceFreeTypeOt debug hook: %s\n", message);
    std::exit(1);
}

int APS5_VABI GuestHook(void*) {
    return 0;
}

bool Throws(GuestLibrary* library, std::uint32_t hookIndex, void* debugHook) {
    try {
        FT_Set_Debug_Hook_nid_postfix(library, hookIndex, debugHook);
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

}

int main() {
    void* const hook = reinterpret_cast<void*>(&GuestHook);
    auto* const unreadable = reinterpret_cast<GuestLibrary*>(std::uintptr_t{1});
    GuestLibrary* library = nullptr;
    Require(FT_Init_FreeType_nid_postfix(&library) == 0 && library, "init library");

    for (std::uint32_t index : {0u, 3u, 4u, std::numeric_limits<std::uint32_t>::max()}) {
        Require(!Throws(nullptr, index, hook), "null library is ignored");
        Require(!Throws(library, index, nullptr), "null hook is ignored");
        Require(!Throws(unreadable, index, nullptr), "null hook does not read the library");
    }
    for (std::uint32_t index : {4u, 5u, std::numeric_limits<std::uint32_t>::max()}) {
        Require(!Throws(library, index, hook), "out-of-range index is ignored");
        Require(!Throws(unreadable, index, hook), "out-of-range index does not read the library");
    }
    for (std::uint32_t index : {0u, 1u, 2u, 3u}) Require(Throws(library, index, hook), "guest hook throws");

    Require(FT_Done_FreeType_nid_postfix(library) == 0, "release library");
}
