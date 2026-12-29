#pragma once

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"
#include "prx/libSceNKWebKit/tests/ReturnedObject.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <optional>
#include <utility>

namespace ReturnedOptional {

using NKWebKit::WebKitVersion;

struct Program {
    std::uint32_t sdkVersion;
    WebKitVersion version;
};

inline constexpr Program programs[] = {
    {0x03200000, WebKitVersion::V610}, {0x05000000, WebKitVersion::V610}, {0x05ffffff, WebKitVersion::V610},
    {0x06000000, WebKitVersion::V613}, {0x08600000, WebKitVersion::V613}, {0x08ffffff, WebKitVersion::V613},
    {0x09000000, WebKitVersion::V616}, {0x13400000, WebKitVersion::V616}, {0, WebKitVersion::V613},
};

template<typename Test>
void ForEachProgram(Test test) {
    for (const auto& program : programs) {
        ProgramSdkVersion::Set(program.sdkVersion);
        test(program.version);
    }
}

template<typename Value>
struct alignas(Value) Bytes {
    unsigned char bytes[sizeof(Value) + alignof(Value)];
};

template<typename Value, typename Function, typename... Arguments>
std::optional<Value> Read(WebKitVersion version, Function function, Arguments... arguments) {
    const bool isFlagFirst = version == WebKitVersion::V610;
    ReturnedObject<Bytes<Value>> returned(function, arguments...);
    const unsigned char flag = returned->bytes[isFlagFirst ? 0 : sizeof(Value)];
    if (flag > 1) {
        std::fprintf(stderr, "The flag of an optional result is %02x\n", flag);
        std::abort();
    }
    if (!flag) return std::nullopt;
    auto* const value = std::launder(reinterpret_cast<Value*>(returned->bytes + (isFlagFirst ? alignof(Value) : 0)));
    std::optional<Value> taken(std::move(*value));
    std::destroy_at(value);
    return taken;
}

}  // namespace ReturnedOptional
