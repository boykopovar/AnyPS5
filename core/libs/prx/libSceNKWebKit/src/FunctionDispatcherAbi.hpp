#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfFunctionAbi.hpp"

#include <cstddef>

namespace NKWebKit::WtfAbi {

struct FunctionDispatcher;

struct FunctionDispatcherVtable {
    void (APS5_VABI* completeDestructor)(FunctionDispatcher*);
    void (APS5_VABI* deletingDestructor)(FunctionDispatcher*);
    void (APS5_VABI* dispatch)(FunctionDispatcher*, VoidFunction*);
};

struct FunctionDispatcherVtableStorage {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    FunctionDispatcherVtable methods;
};

struct FunctionDispatcher {
    const FunctionDispatcherVtable* vptr;
};

static_assert(sizeof(FunctionDispatcherVtable) == 24);
static_assert(offsetof(FunctionDispatcherVtable, completeDestructor) == 0);
static_assert(offsetof(FunctionDispatcherVtable, deletingDestructor) == 8);
static_assert(offsetof(FunctionDispatcherVtable, dispatch) == 16);
static_assert(sizeof(FunctionDispatcherVtableStorage) == 40);
static_assert(offsetof(FunctionDispatcherVtableStorage, offsetToTop) == 0);
static_assert(offsetof(FunctionDispatcherVtableStorage, typeInfo) == 8);
static_assert(offsetof(FunctionDispatcherVtableStorage, methods) == 16);
static_assert(sizeof(FunctionDispatcher) == 8);
static_assert(offsetof(FunctionDispatcher, vptr) == 0);

} // namespace NKWebKit::WtfAbi
