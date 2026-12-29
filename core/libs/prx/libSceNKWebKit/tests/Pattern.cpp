#include "prx/libSceNKWebKit/include/PatternExports.hpp"
#include "prx/libSceNKWebKit/tests/CutGuest.hpp"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "Pattern check failed at line %d\n", line);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

template<typename TValue>
static TValue Read(const void* object, std::size_t offset) {
    TValue value;
    std::memcpy(&value, static_cast<const char*>(object) + offset, sizeof(value));
    return value;
}

int main() {
    using NKWebKit::PatternAbi::Pattern;
    using WebCore::AffineTransform;
    Pattern pattern{};
    pattern.repeatY = true;
    _ZN7WebCore7Pattern24setPatternSpaceTransformERKNS_15AffineTransformE(&pattern, {{6, 5, 4, 3, 2, 1}});
    Require(Read<double>(&pattern, 16) == 6 && Read<double>(&pattern, 56) == 1 && Read<bool>(&pattern, 65) && !Read<bool>(&pattern, 64) && !pattern.tileImage);

    CutGuest<AffineTransform> cutTransform;
    Require(RefusesGuest([&] { _ZN7WebCore7Pattern24setPatternSpaceTransformERKNS_15AffineTransformE(&pattern, *cutTransform); }) && Read<double>(&pattern, 16) == 6);
    GuestPages pages;
    auto* const locked = reinterpret_cast<Pattern*>(pages.LastBytes(sizeof(Pattern)));
    pages.MakeReadOnly();
    const AffineTransform identity{{1, 0, 0, 1, 0, 0}};
    for (Pattern* const refused : {locked, static_cast<Pattern*>(nullptr)}) {
        Require(RefusesGuest([&] { _ZN7WebCore7Pattern24setPatternSpaceTransformERKNS_15AffineTransformE(refused, identity); }));
    }
}
