#pragma once

#include "prx/libSceNKWebKit/tests/PageLoadFileScene.hpp"

namespace PageLoadPreloadScene {

using namespace PageLoadFileScene;
using NKWebKit::ProgramWebKitVersion;
using NKWebKit::WebKitVersion;

constexpr std::string_view kPage = "Content-Type: text/html\r\n";

inline bool Is616() { return ProgramWebKitVersion() == WebKitVersion::V616; }

inline std::string Preload(const std::string& destination, const std::string& address, const std::string& attributes = "") {
    return "<link rel=preload as='" + destination + "' href=" + address + " " + attributes + ">";
}

inline std::string Module(const std::string& address, const std::string& attributes = "") {
    return "<link rel=modulepreload href=" + address + " " + attributes + ">";
}

inline void ServeOthers() {
    for (const char* name : {"a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k"}) server->Serve(name, {PageOf("x", "Content-Type: text/plain\r\n")});
}

}  // namespace PageLoadPreloadScene
