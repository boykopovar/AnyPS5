#pragma once

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace NKWebKit {

inline void RequireWebKitFrom610(const char* name) {
    constexpr std::size_t prosperoSdkVersionOffset = 0x14;
    constexpr std::uint32_t firstSdkVersionWithWebKit610 = 0x03000000;
    std::uint32_t sdkVersion;
    std::memcpy(&sdkVersion, ProgramParameters() + prosperoSdkVersionOffset, sizeof(sdkVersion));
    if (sdkVersion && sdkVersion < firstSdkVersionWithWebKit610) NotImplemented_nid_no_patch(name);
}

inline void RequireWebKit610(const char* name) {
    if (ProgramWebKitVersion() != WebKitVersion::V610) NotImplemented_nid_no_patch(name);
}

inline void RequireWebKitAfter610(const char* name) {
    if (ProgramWebKitVersion() == WebKitVersion::V610) NotImplemented_nid_no_patch(name);
}

inline void RequireWebKitBefore616(const char* name) {
    if (ProgramWebKitVersion() == WebKitVersion::V616) NotImplemented_nid_no_patch(name);
}

inline void RequireWebKit613(const char* name) {
    if (ProgramWebKitVersion() != WebKitVersion::V613) NotImplemented_nid_no_patch(name);
}

}  // namespace NKWebKit
