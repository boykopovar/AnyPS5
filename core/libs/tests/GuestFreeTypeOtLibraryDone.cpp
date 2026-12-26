#include "prx/libSceFreeTypeOt/libSceFreeTypeOt.hpp"
#include "prx/libSceFreeType/include/Api.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MODULE_H

#include <cstdio>
#include <cstdlib>
#include <source_location>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "FreeType library done check failed at line %u\n", location.line());
    std::abort();
}

}

int main() {
    FreeType::GuestLibrary* guest = nullptr;
    Require(FT_Init_FreeType_nid_postfix(&guest) == 0 && guest);
    FT_Library native = nullptr;
    Require(FT_Init_FreeType(&native) == 0 && native);

    Require(FT_Reference_Library_nid_postfix(guest) == FT_Reference_Library(native));
    Require(FT_Reference_Library_nid_postfix(guest) == FT_Reference_Library(native));

    Require(FT_Done_Library_nid_postfix(guest) == FT_Done_Library(native));
    Require(FT_Done_Library_nid_postfix(guest) == FT_Done_Library(native));

    Require(FT_Reference_Library_nid_postfix(guest) == FT_Reference_Library(native));
    Require(FT_Done_Library_nid_postfix(guest) == FT_Done_Library(native));
    Require(FT_Done_Library_nid_postfix(guest) == FT_Done_Library(native));

    Require(FT_Done_Library_nid_postfix(nullptr) == FT_Done_Library(nullptr));

    std::puts("FreeType library done tests passed");
}
