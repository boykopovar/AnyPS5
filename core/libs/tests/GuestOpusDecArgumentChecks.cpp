#include "prx/libSceOpusDec/include/Api.hpp"
#include "prx/libSceOpusDec/include/InventoryExports.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

static void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

constexpr int Base = static_cast<int>(0x81740000u);

using Decode6 = decltype(&sceOpusMultistreamDecDecodeWithPriority);
using Decode8 = decltype(&sceOpusMultistreamDecDecodeWithPriorityAndTimeout);
using Decode5 = decltype(&sceOpusMultistreamDecDecode);

static void CheckDecode8(Decode8 decode, const char* name, void* p) {
    Require(decode(nullptr, p, 1, p, 1, 40, 0xFFFFFFFFu, nullptr) == Base, name);
    Require(decode(p, nullptr, 1, p, 1, 40, 0xFFFFFFFFu, nullptr) == Base + 6, name);
    for (const std::uint32_t bytes : {0x1f4cu, 0xffffffffu}) Require(decode(p, p, bytes, p, 1, 40, 0xFFFFFFFFu, nullptr) == Base + 7, name);
    Require(decode(p, p, 1, nullptr, 1, 40, 0xFFFFFFFFu, nullptr) == Base + 8, name);
    for (const std::int32_t count : {0, -1}) Require(decode(p, p, 1, p, count, 40, 0xFFFFFFFFu, nullptr) == Base + 9, name);
    for (const std::int32_t priority : {19, 101, 0, -1}) Require(decode(p, p, 1, p, 1, priority, 0xFFFFFFFFu, nullptr) == Base + 10, name);
    Require(decode(nullptr, nullptr, 0xffffffffu, nullptr, 0, 0, 0xFFFFFFFFu, nullptr) == Base, name);
    Require(decode(p, nullptr, 0xffffffffu, nullptr, 0, 0, 0xFFFFFFFFu, nullptr) == Base + 6, name);
    Require(decode(p, p, 0xffffffffu, nullptr, 0, 0, 0xFFFFFFFFu, nullptr) == Base + 7, name);
    Require(decode(p, p, 1, nullptr, 0, 0, 0xFFFFFFFFu, nullptr) == Base + 8, name);
    Require(decode(p, p, 1, p, 0, 0, 0xFFFFFFFFu, nullptr) == Base + 9, name);
}

static void CheckDecode6(Decode6 decode, const char* name, void* p) {
    Require(decode(nullptr, p, 1, p, 1, 40) == Base, name);
    Require(decode(p, nullptr, 1, p, 1, 40) == Base + 6, name);
    for (const std::uint32_t bytes : {0x1f4cu, 0xffffffffu}) Require(decode(p, p, bytes, p, 1, 40) == Base + 7, name);
    Require(decode(p, p, 1, nullptr, 1, 40) == Base + 8, name);
    for (const std::int32_t count : {0, -1}) Require(decode(p, p, 1, p, count, 40) == Base + 9, name);
    for (const std::int32_t priority : {19, 101, 0, -1}) Require(decode(p, p, 1, p, 1, priority) == Base + 10, name);
    Require(decode(nullptr, nullptr, 0xffffffffu, nullptr, 0, 0) == Base, name);
    Require(decode(p, nullptr, 0xffffffffu, nullptr, 0, 0) == Base + 6, name);
    Require(decode(p, p, 0xffffffffu, nullptr, 0, 0) == Base + 7, name);
    Require(decode(p, p, 1, nullptr, 0, 0) == Base + 8, name);
    Require(decode(p, p, 1, p, 0, 0) == Base + 9, name);
}

static void CheckDecode5(Decode5 decode, const char* name, void* p) {
    Require(decode(nullptr, p, 1, p, 1) == Base, name);
    Require(decode(p, nullptr, 1, p, 1) == Base + 6, name);
    for (const std::uint32_t bytes : {0x1f4cu, 0xffffffffu}) Require(decode(p, p, bytes, p, 1) == Base + 7, name);
    Require(decode(p, p, 1, nullptr, 1) == Base + 8, name);
    for (const std::int32_t count : {0, -1}) Require(decode(p, p, 1, p, count) == Base + 9, name);
}

int main() {
    unsigned char block[0x400]{};
    void* p = block;

    Require(sceOpusDecCreate(nullptr, 1, 0) == Base, "Create: null state first");
    for (const std::int32_t rate : {0, 7999, 8001, 44100, 96000, -1}) Require(sceOpusDecCreate(p, rate, 1) == Base + 2, "Create: rate");
    for (const std::int32_t channels : {0, 3, -1}) Require(sceOpusDecCreate(p, 48000, channels) == Base + 3, "Create: channels");
    Require(sceOpusDecCancel(nullptr) == Base, "Cancel: null state");
    Require(sceOpusMultistreamDecDestroy(nullptr) == Base, "MultistreamDestroy: null state");
    Require(sceOpusMultistreamDecCtl(nullptr, 0) == Base, "MultistreamCtl: null state");
    Require(sceOpusMultistreamDecCancel(nullptr) == Base, "MultistreamCancel: null state");

    CheckDecode6(sceOpusMultistreamDecDecodeWithPriority, "MultistreamDecodeWithPriority", p);
    CheckDecode6(sceOpusMultistreamDecDecodeFloatWithPriority, "MultistreamDecodeFloatWithPriority", p);
    CheckDecode8(sceOpusMultistreamDecDecodeFloatWithPriorityAndTimeout, "MultistreamDecodeFloatWithPriorityAndTimeout", p);
    CheckDecode8(sceOpusMultistreamDecDecodeWithPriorityAndTimeout, "MultistreamDecodeWithPriorityAndTimeout", p);
    CheckDecode5(sceOpusMultistreamDecDecode, "MultistreamDecode", p);
    CheckDecode5(sceOpusMultistreamDecDecodeFloat, "MultistreamDecodeFloat", p);

    const auto multi = sceOpusMultistreamDecCreateEx;
    Require(multi(nullptr, p, 48000, 1, 0, 1, 0, nullptr) == Base, "MultistreamCreateEx: null first argument");
    Require(multi(p, nullptr, 48000, 1, 0, 1, 0, nullptr) == Base, "MultistreamCreateEx: null state");
    Require(multi(p, p, 44100, 1, 0, 1, 0, nullptr) == Base + 2, "MultistreamCreateEx: rate");
    for (const std::uint32_t channels : {0u, 13u, 0xffffffffu}) Require(multi(p, p, 48000, channels, 0, 1, 0, nullptr) == Base + 3, "MultistreamCreateEx: channels");
    for (const std::uint32_t coupled : {0u, 13u}) Require(multi(p, p, 48000, 1, 0, coupled, 0, nullptr) == Base + 0x16, "MultistreamCreateEx: argument 6");
    Require(multi(p, p, 48000, 2, 0, 2, 3, nullptr) == Base + 0x17, "MultistreamCreateEx: argument 7 above argument 6");
    Require(multi(p, p, 48000, 2, 0, 8, 5, nullptr) == Base + 3, "MultistreamCreateEx: arguments 6 and 7 above 12");

    const auto multiDefault = sceOpusMultistreamDecCreate;
    Require(multiDefault(nullptr, 48000, 1, 0, 1, 0, nullptr) == Base, "MultistreamCreate: null state");
    Require(multiDefault(p, 44100, 1, 0, 1, 0, nullptr) == Base + 2, "MultistreamCreate: rate");
    for (const std::uint32_t channels : {0u, 13u}) Require(multiDefault(p, 48000, channels, 0, 1, 0, nullptr) == Base + 3, "MultistreamCreate: channels");
    for (const std::uint32_t coupled : {0u, 13u}) Require(multiDefault(p, 48000, 1, 0, coupled, 0, nullptr) == Base + 0x16, "MultistreamCreate: argument 5");
    Require(multiDefault(p, 48000, 2, 0, 2, 3, nullptr) == Base + 0x17, "MultistreamCreate: argument 6 above argument 5");
    Require(multiDefault(p, 48000, 2, 0, 8, 5, nullptr) == Base + 3, "MultistreamCreate: arguments 5 and 6 above 12");
    return 0;
}
