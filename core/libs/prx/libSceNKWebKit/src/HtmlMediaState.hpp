#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"

namespace NKWebKit::Dom {

bool IsMuted(const Element& media);

void KeepMediaState(const Element& element);
void ForgetMediaState(const Element& element);

}
