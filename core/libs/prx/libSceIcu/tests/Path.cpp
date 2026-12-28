#include "prx/libSceIcu/include/LegacyExports.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <initializer_list>
#include <source_location>
#include <type_traits>

namespace {

static_assert(std::is_same_v<decltype(&uprv_pathIsAbsolute_nid_postfix), std::int8_t (APS5_VABI*)(const char*)>);

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "ICU path check failed at line %u\n", location.line());
    std::abort();
}

bool ThrowsForUnreadable() {
    try {
        uprv_pathIsAbsolute_nid_postfix(reinterpret_cast<const char*>(std::uintptr_t{0x10}));
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

}

int main() {
    errno = 77;
    Require(uprv_pathIsAbsolute_nid_postfix(nullptr) == 0);
    for (const char* path : {"/", "/app0", "//host/share", "/app0/icudt68l.dat"}) Require(uprv_pathIsAbsolute_nid_postfix(path) == 1);
    for (const char* path : {"", "app0/", "./app0", "../app0", " /app0", "C:/data", "c:\\data", "\\data"})
        Require(uprv_pathIsAbsolute_nid_postfix(path) == 0);
    for (int value = 0; value < 256; ++value) {
        const char path[] = {static_cast<char>(value), 0};
        Require(uprv_pathIsAbsolute_nid_postfix(path) == (value == '/' ? 1 : 0));
    }
    Require(errno == 77);
    Require(ThrowsForUnreadable());
    return 0;
}
