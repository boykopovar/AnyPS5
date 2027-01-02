#pragma once

#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <cstddef>

namespace NKWebKit::WtfAbi {

struct FastAllocated {
    static void* operator new(std::size_t size) { return _ZN3WTF10fastMallocEm(size); }
    static void* operator new(std::size_t, void* storage) { return storage; }
    static void operator delete(void* storage) { _ZN3WTF8fastFreeEPv(storage); }
};

}  // namespace NKWebKit::WtfAbi
