#pragma once

#include <cstddef>
#include <cstdint>

namespace NKWebKit::WtfDumpAbi {

struct StringPrintStream {
    const void* const* vtable;
    char* buffer;
    std::uint64_t next;
    std::uint64_t size;
    char inlineBuffer[128];
};

static_assert(sizeof(StringPrintStream) == 160);
static_assert(offsetof(StringPrintStream, buffer) == 8);
static_assert(offsetof(StringPrintStream, next) == 16);
static_assert(offsetof(StringPrintStream, size) == 24);
static_assert(offsetof(StringPrintStream, inlineBuffer) == 32);

}  // namespace NKWebKit::WtfDumpAbi
