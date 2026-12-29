#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/WtfUtf8Error.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

using NKWebKit::WtfDumpAbi::StringPrintStream;

namespace {

constexpr std::uint32_t Sdk1000 = 0x10000000;
constexpr unsigned StrictConversion = 1;
constexpr unsigned MaxUtf16Length = 715827882;

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTF conversion error check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

using Result = std::array<unsigned char, 24>;

template<typename TFunction, typename... TArguments>
Result Call(TFunction function, TArguments... arguments) {
    Result result;
    result.fill(0xcc);
    const auto convert = reinterpret_cast<void* (APS5_VABI*)(void*, TArguments...)>(reinterpret_cast<void*>(function));
    Require(convert(result.data(), arguments...) == result.data());
    Require(result[16] == 0xcc && result[8] == 0);
    return result;
}

void RequireWord(const Result& result, std::uint32_t expected) {
    std::uint32_t error;
    std::memcpy(&error, result.data(), sizeof(error));
    Require(error == expected);
}

void TestErrors(bool hasNone) {
    const std::u16string_view endsWithLead = u"a\xd800";
    const std::u16string_view loneTrail = u"\xdc00";
    const auto fromUtf16 = &_ZN3WTF10StringImpl17utf8ForCharactersEPKDsjNS_14ConversionModeE;
    const auto fromLatin1 = &_ZN3WTF10StringImpl17utf8ForCharactersEPKhj;
    const auto fromStream = &_ZN3WTF17StringPrintStream11tryToStringEv;
    const auto require = [hasNone](const Result& result, std::uint32_t number) {
        if (hasNone) RequireWord(result, number);
        else Require(result[0] == number - 1);
    };

    require(Call(fromUtf16, endsWithLead.data(), 2u, StrictConversion), 3);
    require(Call(fromUtf16, loneTrail.data(), 1u, StrictConversion), 2);
    require(Call(fromUtf16, loneTrail.data(), MaxUtf16Length + 1, StrictConversion), 1);
    const unsigned maxLatin1Length = hasNone ? 715827882 : 1073741823;
    Require(NKWebKit::WtfAbi::MaxUtf8SourceLength(false) == MaxUtf16Length);
    Require(NKWebKit::WtfAbi::MaxUtf8SourceLength(true) == maxLatin1Length);
    require(Call(fromLatin1, reinterpret_cast<const unsigned char*>("a"), maxLatin1Length + 1), 1);

    StringPrintStream stream;
    stream.next = 0x80000000u;
    require(Call(fromStream, &stream), 1);
}

}

int main() {
    ProgramSdk::Install();
    for (const std::uint32_t version : {ProgramSdk::Sdk300, ProgramSdk::Sdk800, 0u}) {
        ProgramSdk::Use(version);
        TestErrors(true);
    }
    for (const std::uint32_t version : {ProgramSdk::Sdk900, Sdk1000}) {
        ProgramSdk::Use(version);
        TestErrors(false);
    }
    return 0;
}
