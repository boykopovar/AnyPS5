#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <source_location>
#include <string>
#include <type_traits>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "GLContext extension check failed at line %u\n", location.line());
        std::abort();
    }
}

using Query = bool (APS5_VABI *)(const char*, const char*);
static_assert(std::is_same_v<decltype(&_ZN7WebCore9GLContext20isExtensionSupportedEPKcS2_), Query>);
constexpr Query IsSupported = &_ZN7WebCore9GLContext20isExtensionSupportedEPKcS2_;

void RequireThrows(const char* list, const char* extension) {
    bool threw = false;
    try {
        IsSupported(list, extension);
    } catch (const std::exception&) {
        threw = true;
    }
    Require(threw);
}

}

int main() {
    try {
        Require(IsSupported("EXT_x", "EXT_x"));
        Require(IsSupported("EXT_a EXT_x EXT_z", "EXT_x"));
        Require(IsSupported("EXT_a EXT_x EXT_z", "EXT_a"));
        Require(IsSupported("EXT_a EXT_x EXT_z", "EXT_z"));
        Require(!IsSupported("EXT_xy", "EXT_x"));
        Require(!IsSupported("EXT_xy EXT_z", "EXT_x"));
        Require(IsSupported("EXT_xy EXT_x", "EXT_x"));
        Require(IsSupported("PREFIX_EXT_x", "EXT_x"));
        Require(!IsSupported("EXT_X", "EXT_x"));
        Require(!IsSupported("", "EXT_x"));
        Require(!IsSupported("EXT_a EXT_z", "EXT_x"));
        Require(!IsSupported("EXT_x\tEXT_z", "EXT_x"));
        Require(IsSupported("  EXT_x  EXT_z ", "EXT_x"));
        Require(IsSupported("EXT_a EXT_z", "EXT_a EXT_z"));
        Require(!IsSupported(nullptr, "EXT_x"));
        Require(!IsSupported(nullptr, nullptr));
        Require(!IsSupported(nullptr, ""));
        Require(IsSupported("", ""));
        Require(IsSupported(" ", ""));
        Require(IsSupported(" EXT_x", ""));
        const std::string longPrefix = "EXT_x " + std::string(70000, 'a');
        Require(IsSupported(longPrefix.c_str(), "EXT_x"));
        const std::string longSuffix = std::string(70000, 'a') + " EXT_x";
        Require(IsSupported(longSuffix.c_str(), "EXT_x"));
        const std::string longMissing(70000, 'a');
        Require(!IsSupported(longMissing.c_str(), "EXT_x"));
        alignas(4096) char straddlingList[8192 + 8] = {};
        std::memset(straddlingList, 'a', sizeof(straddlingList) - 1);
        std::memcpy(straddlingList + 4093, " EXT_x ", 7);
        Require(IsSupported(straddlingList, "EXT_x"));
        RequireThrows("EXT_x", nullptr);
        RequireThrows("", nullptr);
        RequireThrows("EXT_x", "");
        RequireThrows("EXT_x ", "");
        RequireThrows("\tEXT_x", "");
        RequireThrows("EXT_x", reinterpret_cast<const char*>(1));
        RequireThrows("EXT_x EXT_z", reinterpret_cast<const char*>(0xdeadbeefull));
        RequireThrows(reinterpret_cast<const char*>(1), "EXT_x");
        RequireThrows(reinterpret_cast<const char*>(0xdeadbeefull), "EXT_x");
        RequireThrows(reinterpret_cast<const char*>(1), "");
    } catch (const std::exception& error) {
        std::fprintf(stderr, "GLContext extension query unexpectedly threw: %s\n", error.what());
        return 1;
    }
}
