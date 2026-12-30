#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

struct UCharIterator;

extern "C" UCharIterator APS5_VABI _ZN3WTF14createIteratorENS_10StringViewE(NKWebKit::WtfAbi::StringView string);
