#pragma once

#include "prx/libSceJsc/include/WtfDataLogExports.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace Jsc::WtfAbi {

struct StackTrace {
    std::int32_t size;
    std::int32_t capacity;
    void* skippedFrame1;
    union {
        void** borrowedStack;
        void* stack[1];
    };
};

struct StackTracePtr {
    StackTrace* pointer;
};

struct OptionalDemangleEntry {
    bool hasValue;
    const char* mangledName;
    const char* demangledName;
};

static_assert(sizeof(StackTrace) == 24);
static_assert(offsetof(StackTrace, size) == 0);
static_assert(offsetof(StackTrace, capacity) == 4);
static_assert(offsetof(StackTrace, borrowedStack) == 16);
static_assert(offsetof(StackTrace, stack) == 16);
static_assert(std::is_trivially_copyable_v<StackTrace>);
static_assert(sizeof(StackTracePtr) == 8);
static_assert(sizeof(OptionalDemangleEntry) == 24);
static_assert(offsetof(OptionalDemangleEntry, hasValue) == 0);
static_assert(offsetof(OptionalDemangleEntry, mangledName) == 8);
static_assert(offsetof(OptionalDemangleEntry, demangledName) == 16);

} // namespace Jsc::WtfAbi

extern "C" {

Jsc::WtfAbi::StackTracePtr* APS5_VABI _ZN3WTF10StackTrace17captureStackTraceEii(Jsc::WtfAbi::StackTracePtr* result, int maxFrames, int framesToSkip);
Jsc::WtfAbi::OptionalDemangleEntry* APS5_VABI _ZN3WTF10StackTrace8demangleEPv(Jsc::WtfAbi::OptionalDemangleEntry* result, void* pc);
void APS5_VABI _ZNK3WTF10StackTrace4dumpERNS_11PrintStreamEPKc(const Jsc::WtfAbi::StackTrace* self, Jsc::WtfAbi::PrintStream* out, const char* indentString);

}
