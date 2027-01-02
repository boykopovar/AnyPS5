#include "prx/libSceAjm.native/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <vector>

namespace {

constexpr int InvalidContext = static_cast<int>(0x80930002);
constexpr int InvalidInstance = static_cast<int>(0x80930003);
constexpr int InvalidParameter = static_cast<int>(0x80930005);
constexpr int NotRegistered = static_cast<int>(0x8093000A);
constexpr int InvalidFlags = static_cast<int>(0x8093000C);
constexpr std::uint32_t Untouched = 0x5a5a5a5au;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "Ajm instance create: %s\n", message);
    std::abort();
}

template <typename Call>
bool CallsNotImplemented(Call call) {
    const std::uint64_t before = NotImplementedCalls_nid_no_patch();
    try {
        call();
    } catch (const std::runtime_error&) {
        return NotImplementedCalls_nid_no_patch() == before + 1;
    }
    return false;
}

}

int main() {
    std::uint32_t context = 0;
    Require(sceAjmInitialize(0, &context) == 0 && context == 1, "the first context id was not 1");
    errno = 42;
    Require(sceAjmInitialize(0, reinterpret_cast<std::uint32_t*>(0x10)) == InvalidParameter && errno == 42, "an unwritable context output was not rejected");
    std::uint32_t second = 0;
    Require(sceAjmInitialize(0, &second) == 0 && second == 2, "a rejected initialization consumed a context id");
    for (const std::uint32_t codec : {0u, 23u, 24u}) Require(sceAjmModuleRegister(context, codec, 0) == 0, "module registration failed");

    std::uint32_t untouched = Untouched;
    Require(sceAjmInstanceCreate(context, 24, 0, nullptr) == InvalidParameter, "a null instance output was not rejected");
    Require(sceAjmInstanceCreate(context, 24, 0x180, nullptr) == InvalidParameter, "a null instance output did not precede flag validation");
    Require(sceAjmInstanceCreate(0, 24, 0, nullptr) == InvalidParameter, "a null instance output did not precede context validation");
    Require(sceAjmInstanceCreate(0, 24, 0, &untouched) == InvalidContext && untouched == Untouched, "a zero context was not rejected");
    Require(sceAjmInstanceCreate(second + 1, 24, 0, &untouched) == InvalidContext && untouched == Untouched, "an unallocated context was not rejected");
    Require(sceAjmInstanceCreate(context, 24, 0x180, &untouched) == InvalidFlags && untouched == Untouched, "unsupported flags were not rejected");
    Require(sceAjmInstanceCreate(0, 24, 0x180, &untouched) == InvalidFlags && untouched == Untouched, "flags were not checked before the context");
    Require(sceAjmInstanceCreate(context, 1, 0, &untouched) == NotRegistered && untouched == Untouched, "an unregistered codec was not rejected");
    Require(sceAjmInstanceCreate(context, 1, 0, reinterpret_cast<std::uint32_t*>(0x10)) == NotRegistered, "codec registration was not checked before the output copy");

    for (const std::uint32_t codec : {15u, 17u, 25u, 32u, 0xffffffffu}) {
        Require(CallsNotImplemented([&] { sceAjmInstanceCreate(context, codec, 0, &untouched); }), "an unregistrable codec did not throw");
        Require(sceAjmInstanceCreate(0, codec, 0, &untouched) == InvalidContext, "an unregistrable codec was not preceded by context validation");
        Require(sceAjmInstanceCreate(context, codec, 0x180, &untouched) == InvalidFlags, "an unregistrable codec was not preceded by flag validation");
        Require(sceAjmInstanceCreate(context, codec, 0, nullptr) == InvalidParameter, "an unregistrable codec was not preceded by output validation");
    }
    Require(untouched == Untouched, "a rejected creation wrote the instance output");

    for (const std::uint32_t codec : {7u, 10u, 19u}) {
        std::uint32_t instance = Untouched;
        Require(sceAjmInstanceCreate(second, codec, 0, &instance) == 0, "a system codec did not create without registration");
        Require(sceAjmInstanceCodecType(instance) == codec, "the instance id did not carry the system codec");
        Require(sceAjmInstanceDestroy(second, instance) == 0, "destroying a system instance failed");
    }

    std::uint32_t third = 0;
    Require(sceAjmInitialize(0, &third) == 0 && third == 3, "a third context was not allocated");
    Require(sceAjmModuleRegister(third, 23, 0) == 0, "registering a codec in a third context failed");
    std::uint32_t owned = 0;
    Require(sceAjmInstanceCreate(third, 23, 0, &owned) == 0 && owned >> 14 == 23, "creating a registered instance failed");
    Require(sceAjmInstanceCreate(second, 23, 0, &untouched) == NotRegistered && untouched == Untouched, "codec registration leaked across contexts");
    Require(sceAjmInstanceDestroy(second, owned) == InvalidInstance, "a foreign context destroyed an instance");
    Require(sceAjmInstanceDestroy(third, owned) == 0, "the owner could not destroy its instance");
    Require(sceAjmInstanceDestroy(third, owned) == InvalidInstance, "destroying an instance twice succeeded");

    std::uint32_t first = 0;
    Require(sceAjmInstanceCreate(context, 24, 2, &first) == 0 && first >> 14 == 24, "creating a two-channel instance failed");
    errno = 17;
    Require(sceAjmInstanceCreate(context, 24, 2, reinterpret_cast<std::uint32_t*>(0x10)) == InvalidParameter && errno == 17, "an unwritable instance output was not rejected with errno preserved");
    std::uint32_t after = 0;
    Require(sceAjmInstanceCreate(context, 24, 2, &after) == 0, "creating an instance after a rejected output failed");
    Require((after & 0x3FFF) == ((first + 1) & 0x3FFF), "a rejected output copy consumed an instance slot");
    Require(sceAjmInstanceCodecType(after) == 24, "the instance id did not carry the codec");
    Require(sceAjmInstanceDestroy(context, first) == 0 && sceAjmInstanceDestroy(context, after) == 0, "destroying the rollback test instances failed");

    std::vector<std::uint32_t> mp3s(100);
    std::vector<bool> used(0x4000);
    for (std::uint32_t index = 0; index < mp3s.size(); ++index) {
        Require(sceAjmInstanceCreate(context, 0, 2, &mp3s[index]) == 0 && mp3s[index] >> 14 == 0, "creating an MP3 instance with flags 2 failed");
        Require(!used[mp3s[index] & 0x3FFF], "two live instances shared a slot");
        used[mp3s[index] & 0x3FFF] = true;
    }
    for (const std::uint32_t instance : mp3s) Require(sceAjmInstanceDestroy(context, instance) == 0, "destroying an MP3 instance failed");

    Require(sceAjmFinalize(context) == 0 && sceAjmFinalize(second) == 0 && sceAjmFinalize(third) == 0, "finalization failed");
    return 0;
}
