#pragma once

#include "prx/libSceNKWebKit/src/BlobDataFileReferenceAbi.hpp"
#include "prx/libSceNKWebKit/src/ReturnedPair.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ReturnedSeconds {

using NKWebKit::WebCoreAbi::OptionalWallTime;

using Function = NKWebKit::WebCoreAbi::ReturnedPair(APS5_VABI*)(void*, const void*);

struct Program {
    std::uint32_t sdkVersion;
    bool usesResultPointer;
};

inline constexpr Program programs[] = {
    {0x03200000, true}, {0x05000000, true}, {0x05ffffff, true}, {0x06000000, false},
    {0x08600000, false}, {0x09000000, false}, {0x13400000, false}, {0, false},
};

inline void Check(bool condition, std::uint32_t sdkVersion, int line) {
    if (condition) return;
    std::fprintf(stderr, "Returned seconds check failed at line %d for SDK version %08x\n", line, sdkVersion);
    std::abort();
}

template<typename Argument>
OptionalWallTime ReadAs(const Program& program, Function function, const Argument& argument) {
    constexpr std::uint64_t untouched = 0x5a5a5a5a5a5a5a5a;
    constexpr double unset = 77;
    struct {
        OptionalWallTime time{unset};
        std::uint64_t behind = untouched;
    } result;
    unsigned char before[sizeof(Argument)];
    std::memcpy(before, static_cast<const void*>(&argument), sizeof(before));
    ProgramSdkVersion::Set(program.sdkVersion);
    void* const first = program.usesResultPointer ? static_cast<void*>(&result) : const_cast<Argument*>(&argument);
    const void* const second = program.usesResultPointer ? static_cast<const void*>(&argument) : reinterpret_cast<const void*>(std::uintptr_t{1});
    const auto returned = function(first, second);
    Check(!std::memcmp(before, static_cast<const void*>(&argument), sizeof(before)), program.sdkVersion, __LINE__);
    Check(result.behind == untouched, program.sdkVersion, __LINE__);
    if (program.usesResultPointer) {
        Check(returned.first == std::bit_cast<std::uint64_t>(first), program.sdkVersion, __LINE__);
        Check(result.time.hasValue || !result.time.value, program.sdkVersion, __LINE__);
        return result.time;
    }
    Check(result.time.hasValue && result.time.value == unset, program.sdkVersion, __LINE__);
    const bool hasValue = static_cast<unsigned char>(returned.second) != 0;
    Check(hasValue || !returned.first, program.sdkVersion, __LINE__);
    return hasValue ? OptionalWallTime(std::bit_cast<double>(returned.first)) : OptionalWallTime();
}

template<typename Argument>
OptionalWallTime Read(Function function, const Argument& argument) {
    const OptionalWallTime expected = ReadAs(programs[0], function, argument);
    for (const auto& program : programs) {
        const OptionalWallTime time = ReadAs(program, function, argument);
        Check(time.hasValue == expected.hasValue && time.value == expected.value, program.sdkVersion, __LINE__);
    }
    return expected;
}

}  // namespace ReturnedSeconds
