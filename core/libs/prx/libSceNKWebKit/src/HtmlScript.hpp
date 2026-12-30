#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"

namespace NKWebKit::Html {

void PrepareScript(const Dom::Element& script);
void PrepareScript(const Dom::Element& script, const Dom::ParserEnvironment& environment);

}
