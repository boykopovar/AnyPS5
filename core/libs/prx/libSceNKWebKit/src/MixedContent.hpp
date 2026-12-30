#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"

namespace NKWebKit::Dom {

void CheckFormAction(const Element& form);
bool HasSecureAction(const Element& form);

}
