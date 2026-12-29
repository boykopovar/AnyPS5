#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfDumpStreamAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace NKWebKit::WtfDumpAbi {

using VprintfFunction = void (APS5_VABI*)(PrintStream*, const char*, VaList*);
using BeginFunction = PrintStream* (APS5_VABI*)(PrintStream*);
using EndFunction = void (APS5_VABI*)(PrintStream*);

template<typename TFunction>
TFunction Slot(PrintStream& out, std::size_t slot) {
    return reinterpret_cast<TFunction>(const_cast<void*>(out.vtable[slot]));
}

void APS5_VABI Printf_nid_no_patch(PrintStream& out, const char* format, ...);

void PrintValue(PrintStream& out, const char* value);
void PrintValue(PrintStream& out, bool value);
void PrintValue(PrintStream& out, int value);
void PrintValue(PrintStream& out, unsigned value);
void PrintValue(PrintStream& out, std::size_t value);
void PrintValue(PrintStream& out, double value);
void PrintValue(PrintStream& out, const void* value);
void PrintValue(PrintStream& out, const WtfAbi::CString& value);

class AtomicPrint {
public:
    explicit AtomicPrint(PrintStream& stream)
        : outer(stream), inner(*Slot<BeginFunction>(stream, PrintStreamBegin)(&stream)) {}
    AtomicPrint(const AtomicPrint&) = delete;
    AtomicPrint& operator=(const AtomicPrint&) = delete;
    ~AtomicPrint() { Slot<EndFunction>(outer, PrintStreamEnd)(&outer); }

    PrintStream& Stream() { return inner; }

private:
    PrintStream& outer;
    PrintStream& inner;
};

template<typename... TValues>
void Print(PrintStream& out, const TValues&... values) {
    AtomicPrint print(out);
    (PrintValue(print.Stream(), values), ...);
}

struct StringPrintStream : PrintStream {
    char* buffer;
    std::size_t next;
    std::size_t size;
    char inlineBuffer[128];

    StringPrintStream();
    StringPrintStream(const StringPrintStream&) = delete;
    StringPrintStream& operator=(const StringPrintStream&) = delete;
    ~StringPrintStream();

    WtfAbi::CString ToCString() const;
    WtfAbi::String ToString() const;
    WtfAbi::String ToStringWithLatin1Fallback() const;
    void Vprintf(const char* format, const VaList& arguments);
    void Reset();

private:
    void increaseSize(std::size_t newSize);
};

enum class UTF8ConversionError : std::uint8_t { OutOfMemory, IllegalSource, SourceExhausted };

struct ExpectedString {
    union {
        WtfAbi::String value;
        UTF8ConversionError error;
    };
    bool has;

    explicit ExpectedString(WtfAbi::String&& string) : value(std::move(string)), has(true) {}
    explicit ExpectedString(UTF8ConversionError code) : error(code), has(false) {}
    ExpectedString(const ExpectedString&) = delete;
    ExpectedString(ExpectedString&& other) noexcept : has(other.has) {
        if (has) new (&value) WtfAbi::String(std::move(other.value));
        else error = other.error;
    }
    ~ExpectedString() {
        if (has) value.~String();
    }
};

static_assert(sizeof(VaList) == 24);
static_assert(sizeof(StringPrintStream) == 160);
static_assert(alignof(StringPrintStream) == 8);
static_assert(sizeof(ExpectedString) == 16);
static_assert(offsetof(ExpectedString, value) == 0);
static_assert(offsetof(ExpectedString, has) == 8);
static_assert(!std::is_trivially_destructible_v<ExpectedString>);

}  // namespace NKWebKit::WtfDumpAbi
