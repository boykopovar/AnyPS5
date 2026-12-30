#pragma once

#include <string>
#include <vector>

namespace NKWebKit {

struct UrlSchemes {
    std::vector<std::string> bypassingCSP;
    std::vector<std::string> secure;
};

UrlSchemes& SchemesOfProgram();

}
