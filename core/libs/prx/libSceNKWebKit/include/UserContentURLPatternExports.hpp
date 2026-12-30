#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

namespace NKWebKit::WtfAbi {

struct UserContentURLPattern {
    bool invalid{true};
    String scheme;
    String host;
    String path;
    bool matchSubdomains{false};
};

static_assert(sizeof(UserContentURLPattern) == 40);
static_assert(offsetof(UserContentURLPattern, invalid) == 0);
static_assert(offsetof(UserContentURLPattern, scheme) == 8);
static_assert(offsetof(UserContentURLPattern, host) == 16);
static_assert(offsetof(UserContentURLPattern, path) == 24);
static_assert(offsetof(UserContentURLPattern, matchSubdomains) == 32);

}

extern "C" {

bool APS5_VABI _ZN7WebCore21UserContentURLPattern5parseERKN3WTF6StringE(NKWebKit::WtfAbi::UserContentURLPattern* self, const NKWebKit::WtfAbi::String* input);
bool APS5_VABI _ZNK7WebCore21UserContentURLPattern7matchesERKN3WTF3URLE(const NKWebKit::WtfAbi::UserContentURLPattern* self, const NKWebKit::WtfAbi::URL* url);

}
