#include "prx/libSceJson2/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "JsonTestAllocator.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>

using namespace SceJson2;

struct Parameter { void* allocator; void* context; std::size_t bufferSize; std::int32_t mode; std::uint32_t reserved[3]; };

static void Require(bool valid, const char* message) {
    if (!valid) { std::fprintf(stderr, "%s\n", message); std::abort(); }
}

template<class TCall>
static void RequireInvalidArgument(TCall&& call, const char* message) {
    bool threw = false;
    try {
        call();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, message);
}

int main() {
    JsonTest::Allocator allocator;
    Parameter parameter{&allocator, nullptr, 0, 0, {}};
    std::uint8_t initializer = 0;
    _ZN3sce4Json11InitializerC1Ev(&initializer);
    Require(_ZN3sce4Json11Initializer10initializeEPKNS0_14InitParameter2E(&initializer, reinterpret_cast<const InitParameter2*>(&parameter)) == 0,
            "Initialize the Json library");

    const char* const unreadable = reinterpret_cast<const char*>(0x10);
    constexpr auto missing = std::numeric_limits<std::size_t>::max();
    String constructed{};
    _ZN3sce4Json6StringC1EPKc(&constructed, unreadable);
    Require(_ZNK3sce4Json6String5emptyEv(&constructed), "An unreadable constructor text must make an empty string like null text");
    _ZN3sce4Json6StringD1Ev(&constructed);

    String text{};
    _ZN3sce4Json6StringC1EPKc(&text, "prefix");
    RequireInvalidArgument([&] { _ZN3sce4Json6String6appendEPKc(&text, unreadable); }, "append must reject unreadable zero-terminated text");
    RequireInvalidArgument([&] { _ZN3sce4Json6String6appendEPKcm(&text, unreadable, 1); }, "append must reject an unreadable counted buffer");
    RequireInvalidArgument([&] { _ZN3sce4Json6StringpLEPKc(&text, unreadable); }, "operator+= must reject unreadable text");
    Require(std::strcmp(_ZNK3sce4Json6String5c_strEv(&text), "prefix") == 0, "Rejected appends must preserve the string");

    Require(!_ZNK3sce4Json6StringeqEPKc(&text, unreadable), "Equality must reject unreadable text without reading it");
    RequireInvalidArgument([&] { static_cast<void>(_ZNK3sce4Json6String7compareEPKc(&text, unreadable)); }, "compare must reject unreadable text");
    Require(_ZNK3sce4Json6String4findEPKcm(&text, unreadable, 0) == missing, "find must reject unreadable zero-terminated text");
    Require(_ZNK3sce4Json6String4findEPKcmm(&text, unreadable, 0, 1) == missing, "find must reject an unreadable counted buffer");
    Require(_ZNK3sce4Json6String5rfindEPKcm(&text, unreadable, missing) == missing, "rfind must reject unreadable zero-terminated text");
    Require(_ZNK3sce4Json6String5rfindEPKcmm(&text, unreadable, missing, 1) == missing, "rfind must reject an unreadable counted buffer");

    Require(_ZN3sce4Json6String6appendEPKcm(&text, unreadable, 0) == &text, "A zero-length append must not read its pointer");
    Require(_ZNK3sce4Json6String4findEPKcmm(&text, unreadable, 2, 0) == 2, "A zero-length find must not read its pointer");
    Require(_ZNK3sce4Json6String5rfindEPKcmm(&text, unreadable, missing, 0) == 6, "A zero-length rfind must not read its pointer");
    Require(std::strcmp(_ZNK3sce4Json6String5c_strEv(&text), "prefix") == 0, "Read-only operations must preserve the string");
    _ZN3sce4Json6StringD1Ev(&text);
    return 0;
}
