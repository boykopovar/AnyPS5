#pragma once

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libc/include/General.hpp"

namespace NKWebKit {

inline void RequireWebKit610(const char* name) {
    if (ProgramWebKitVersion() != WebKitVersion::V610) NotImplemented_nid_no_patch(name);
}

inline void RequireWebKitAfter610(const char* name) {
    if (ProgramWebKitVersion() == WebKitVersion::V610) NotImplemented_nid_no_patch(name);
}

inline void RequireWebKit613(const char* name) {
    if (ProgramWebKitVersion() != WebKitVersion::V613) NotImplemented_nid_no_patch(name);
}

}  // namespace NKWebKit
