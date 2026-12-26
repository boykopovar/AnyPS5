#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"
#include "prx/libc/include/Api.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <string>

using NKWebKit::WtfDumpAbi::PrintStream;
using NKWebKit::WtfDumpAbi::StringPrintStream;
using NKWebKit::WtfDumpAbi::TypedArrayMode;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTF print stream check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

struct TestStream {
    void* const* vtable;
    std::string* log;
    char tag;
    TestStream* target;
};

static void APS5_VABI Unexpected(TestStream*) {
    std::abort();
}

static void APS5_VABI Vprintf(TestStream* self, const char* format, VaList* arguments) {
    char buffer[512];
    Require(vsnprintf_nid_postfix(buffer, sizeof(buffer), format, arguments) >= 0);
    *self->log += std::string("[") + self->tag + ":" + format + ":" + buffer + "]";
}

static TestStream* APS5_VABI Begin(TestStream* self) {
    *self->log += '<';
    *self->log += self->tag;
    return self->target;
}

static void APS5_VABI End(TestStream* self) {
    *self->log += self->tag;
    *self->log += '>';
}

static void* const testVtable[] = {
    reinterpret_cast<void*>(&Unexpected),
    reinterpret_cast<void*>(&Unexpected),
    reinterpret_cast<void*>(&Vprintf),
    reinterpret_cast<void*>(&Unexpected),
    reinterpret_cast<void*>(&Begin),
    reinterpret_cast<void*>(&End),
};

template<typename TFunction, typename... TArguments>
static std::string Log(TFunction function, TArguments... arguments) {
    std::string log;
    TestStream inner{testVtable, &log, 'B', &inner};
    TestStream outer{testVtable, &log, 'A', &inner};
    function(reinterpret_cast<PrintStream*>(&outer), arguments...);
    return log;
}

template<typename TFunction>
static bool Faults(TFunction function) {
    try {
        function();
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

static std::string TextOf(const NKWebKit::WtfAbi::String& string) {
    if (!string.impl) return "(null)";
    std::string text = string.impl->hashAndFlags & 4 ? "8:" : "16:";
    const auto view = NKWebKit::WtfAbi::ViewOf(string.impl);
    for (unsigned index = 0; index < view.length; ++index) {
        const unsigned unit = view.is8Bit ? static_cast<const unsigned char*>(view.data)[index] : static_cast<const char16_t*>(view.data)[index];
        char escaped[8];
        if (unit >= 0x20 && unit < 0x7f) std::snprintf(escaped, sizeof(escaped), "%c", unit);
        else std::snprintf(escaped, sizeof(escaped), "\\%x", unit);
        text += escaped;
    }
    return text;
}

static void TestPrintf() {
    Require(Log(&_ZN3WTF11PrintStream6printfEPKcz, "%d|%s|%.2f|%c", 7, "x", 1.25, 'q') == "[A:%d|%s|%.2f|%c:7|x|1.25|q]");
    Require(Log(&_ZN3WTF11PrintStream20printfVariableFormatEPKcz, "%s %lu", "ab", 5ull) == "[A:%s %lu:ab 5]");
    Require(Log(&_ZN3WTF11PrintStream6printfEPKcz, "%d %d %d %d %d %d %d %f %f", 1, 2, 3, 4, 5, 6, 7, 0.5, 1.5)
        == "[A:%d %d %d %d %d %d %d %f %f:1 2 3 4 5 6 7 0.500000 1.500000]");
}

static void TestValues() {
    Require(Log(&_ZN3WTF13dumpCharacterERNS_11PrintStreamEc, 'Z') == "[A:%c:Z]");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEPKc, "text") == "[A:%s:text]");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEPKc, "") == "[A:%s:]");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEPKc, static_cast<const char*>(nullptr)) == "[A:%s:(null)]");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEb, true) == "<A[B:%s:true]A>");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEb, false) == "<A[B:%s:false]A>");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEa, static_cast<signed char>(-128)) == "[A:%d:-128]");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEh, static_cast<unsigned char>(255)) == "[A:%u:255]");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEs, static_cast<short>(-32768)) == "[A:%d:-32768]");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEt, static_cast<unsigned short>(65535)) == "[A:%u:65535]");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEi, std::numeric_limits<int>::min()) == "[A:%d:-2147483648]");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEj, 4294967295u) == "[A:%u:4294967295]");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEl, std::numeric_limits<std::int64_t>::min()) == "[A:%ld:-9223372036854775808]");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEm, std::numeric_limits<std::uint64_t>::max()) == "[A:%lu:18446744073709551615]");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEx, std::numeric_limits<long long>::min()) == "[A:%lld:-9223372036854775808]");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEy, std::numeric_limits<unsigned long long>::max()) == "[A:%llu:18446744073709551615]");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEf, 0.1f) == "[A:%lf:0.100000]");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEf, 16777216.0f) == "[A:%lf:16777216.000000]");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEd, -2.5) == "[A:%lf:-2.500000]");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamENS_10RawPointerE, reinterpret_cast<const void*>(0x1234abcdull)) == "[A:%p:1234abcd]");

    NKWebKit::WtfAbi::CString text;
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamERKNS_7CStringE, &text) == "[A:%s:(null)]");
    _ZN3WTF7CStringC1EPKc(&text, "bytes");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamERKNS_7CStringE, &text) == "[A:%s:bytes]");
    Require(Faults([] { _ZN3WTF13printInternalERNS_11PrintStreamEi(nullptr, 1); }));
}

static void TestNames() {
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamENS_9ClockTypeE, WTF::ClockType::Wall) == "<A[B:%s:Wall]A>");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamENS_9ClockTypeE, WTF::ClockType::Monotonic) == "<A[B:%s:Monotonic]A>");
    Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamENS_9ClockTypeE, WTF::ClockType::Approximate) == "<A[B:%s:Approximate]A>");
    Require(Faults([] { Log(&_ZN3WTF13printInternalERNS_11PrintStreamENS_9ClockTypeE, static_cast<WTF::ClockType>(3)); }));
}

struct ModeName {
    unsigned value;
    const char* name;
};

static void TestTypedArrayModes(std::uint32_t sdkVersion, unsigned valueMask, std::initializer_list<ModeName> modes) {
    ProgramSdk::Use(sdkVersion);
    unsigned known = 0;
    for (unsigned value = 0; value < 512; ++value) {
        const auto mode = static_cast<TypedArrayMode>(value);
        const char* expected = nullptr;
        for (const auto& entry : modes) {
            if (entry.value == (value & valueMask)) expected = entry.name;
        }
        if (expected) {
            ++known;
            Require(Log(&_ZN3WTF13printInternalERNS_11PrintStreamEN3JSC14TypedArrayModeE, mode) == std::string("<A[B:%s:") + expected + "]A>");
        } else {
            Require(Faults([&] { Log(&_ZN3WTF13printInternalERNS_11PrintStreamEN3JSC14TypedArrayModeE, mode); }));
        }
    }
    Require(known == modes.size() * (512 / (std::min(valueMask, 511u) + 1)));
}

template<typename TMember>
static std::ptrdiff_t OffsetOf(const StringPrintStream& stream, const TMember& member) {
    return reinterpret_cast<const char*>(&member) - reinterpret_cast<const char*>(&stream);
}

static void TestLayout() {
    const StringPrintStream stream;
    Require(OffsetOf(stream, stream.vtable) == 0 && OffsetOf(stream, stream.buffer) == 8 && OffsetOf(stream, stream.next) == 16);
    Require(OffsetOf(stream, stream.size) == 24 && OffsetOf(stream, stream.inlineBuffer) == 32);
}

static void TestStringPrintStream() {
    alignas(StringPrintStream) unsigned char storage[sizeof(StringPrintStream)];
    std::memset(storage, 0xaa, sizeof(storage));
    auto* stream = reinterpret_cast<StringPrintStream*>(storage);
    _ZN3WTF17StringPrintStreamC1Ev(stream);
    Require(stream->buffer == stream->inlineBuffer && !stream->next && stream->size == 128 && !stream->inlineBuffer[0]);
    Require(_ZN3WTF17StringPrintStream9toCStringEv(stream).buffer->length == 0);
    Require(TextOf(_ZN3WTF17StringPrintStream8toStringEv(stream)) == "8:");

    std::string expected;
    for (unsigned round = 0; round < 40; ++round) {
        _ZN3WTF11PrintStream6printfEPKcz(stream, "%u:%s;", round, "abc");
        expected += std::to_string(round) + ":abc;";
        Require(stream->next == expected.size());
        Require(stream->next < stream->size);
        Require(!std::memcmp(stream->buffer, expected.c_str(), expected.size() + 1));
    }
    Require(stream->buffer != stream->inlineBuffer);
    Require(TextOf(_ZN3WTF17StringPrintStream8toStringEv(stream)) == "8:" + expected);
    {
        const NKWebKit::WtfAbi::CString copy = _ZN3WTF17StringPrintStream9toCStringEv(stream);
        Require(copy.buffer->length == expected.size());
        Require(!std::memcmp(copy.buffer + 1, expected.c_str(), expected.size() + 1));
    }
    _ZN3WTF17StringPrintStream5resetEv(stream);
    Require(!stream->next && !stream->buffer[0]);
    Require(stream->buffer != stream->inlineBuffer);
    _ZN3WTF13printInternalERNS_11PrintStreamEb(stream, true);
    Require(TextOf(_ZN3WTF17StringPrintStream8toStringEv(stream)) == "8:true");
    _ZN3WTF17StringPrintStreamD1Ev(stream);

    for (const unsigned length : {126u, 127u, 128u, 129u, 300u}) {
        _ZN3WTF17StringPrintStreamC2Ev(stream);
        const std::string text(length, 'x');
        _ZN3WTF13printInternalERNS_11PrintStreamEPKc(stream, text.c_str());
        Require(stream->next == length);
        Require((stream->buffer == stream->inlineBuffer) == (length < 128));
        Require(stream->size == (length < 128 ? 128 : (length + 1) * 2));
        Require(text == stream->buffer);
        _ZN3WTF17StringPrintStreamD2Ev(stream);
    }

    auto* heap = static_cast<StringPrintStream*>(_ZN3WTF10fastMallocEm(sizeof(StringPrintStream)));
    _ZN3WTF17StringPrintStreamC1Ev(heap);
    _ZN3WTF13printInternalERNS_11PrintStreamEPKc(heap, std::string(500, 'y').c_str());
    reinterpret_cast<void (APS5_VABI*)(StringPrintStream*)>(heap->vtable[1])(heap);
}

static void TestConversions() {
    StringPrintStream* stream = static_cast<StringPrintStream*>(_ZN3WTF10fastMallocEm(sizeof(StringPrintStream)));
    _ZN3WTF17StringPrintStreamC1Ev(stream);
    _ZN3WTF13printInternalERNS_11PrintStreamEPKc(stream, "a\xc3\xa9\xe2\x82\xac");
    Require(TextOf(_ZN3WTF17StringPrintStream8toStringEv(stream)) == "16:a\\e9\\20ac");
    {
        const auto converted = _ZN3WTF17StringPrintStream11tryToStringEv(stream);
        Require(converted.has && TextOf(converted.value) == "16:a\\e9\\20ac");
    }
    _ZN3WTF17StringPrintStream5resetEv(stream);
    _ZN3WTF13printInternalERNS_11PrintStreamEPKc(stream, "a\xff");
    Require(TextOf(_ZN3WTF17StringPrintStream8toStringEv(stream)) == "(null)");
    Require(TextOf(_ZN3WTF17StringPrintStream26toStringWithLatin1FallbackEv(stream)) == "8:a\\ff");
    {
        const auto converted = _ZN3WTF17StringPrintStream11tryToStringEv(stream);
        Require(converted.has && !converted.value.impl);
    }
    const std::size_t next = stream->next;
    stream->next = 0x80000000u;
    {
        const auto converted = _ZN3WTF17StringPrintStream11tryToStringEv(stream);
        Require(!converted.has && converted.error == NKWebKit::WtfDumpAbi::UTF8ConversionError::OutOfMemory);
    }
    stream->next = next;
    _ZN3WTF17StringPrintStreamD0Ev(stream);
}

static void TestTypedArrayModes() {
    const std::initializer_list<ModeName> numbers = {{0, "FastTypedArray"}, {1, "OversizeTypedArray"}, {2, "WastefulTypedArray"}, {3, "DataViewMode"}};
    TestTypedArrayModes(ProgramSdk::Sdk300, ~0u, numbers);
    TestTypedArrayModes(ProgramSdk::Sdk800, ~0u, numbers);
    TestTypedArrayModes(ProgramSdk::Sdk900, 0xff, {
        {0x10, "FastTypedArray"},
        {0x30, "OversizeTypedArray"},
        {0x58, "WastefulTypedArray"},
        {0x5a, "GrowableSharedWastefulTypedArray"},
        {0x5b, "GrowableSharedAutoLengthWastefulTypedArray"},
        {0x5c, "ResizableNonSharedWastefulTypedArray"},
        {0x5d, "ResizableNonSharedAutoLengthWastefulTypedArray"},
        {0x88, "DataViewMode"},
        {0x8a, "GrowableSharedDataViewMode"},
        {0x8b, "GrowableSharedAutoLengthDataViewMode"},
        {0x8c, "ResizableNonSharedDataViewMode"},
        {0x8d, "ResizableNonSharedAutoLengthDataViewMode"},
    });
}

int main() {
    ProgramSdk::Install();
    TestPrintf();
    TestValues();
    TestNames();
    TestTypedArrayModes();
    TestLayout();
    TestStringPrintStream();
    TestConversions();
    std::puts("nkwebkit_wtfprintstream: ok");
    return 0;
}
