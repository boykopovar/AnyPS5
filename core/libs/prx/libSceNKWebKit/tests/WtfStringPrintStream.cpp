#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libc/include/Api.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>

using NKWebKit::WtfAbi::CString;
using NKWebKit::WtfAbi::ExpectedString;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfDumpAbi::StringPrintStream;

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTF string print stream check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

using VprintfFunction = void (APS5_VABI*)(StringPrintStream*, const char*, VaList*);
using BeginFunction = StringPrintStream* (APS5_VABI*)(StringPrintStream*);
using DestructorFunction = void (APS5_VABI*)(StringPrintStream*);

template<typename TFunction>
TFunction Slot(StringPrintStream& stream, std::size_t slot) {
    return reinterpret_cast<TFunction>(const_cast<void*>(stream.vtable[slot]));
}

void APS5_VABI Printf_nid_no_patch(StringPrintStream* stream, bool throughVtable, const char* format, ...) {
    const VprintfFunction function = throughVtable ? Slot<VprintfFunction>(*stream, 2) : &_ZN3WTF17StringPrintStream7vprintfEPKcP13__va_list_tag;
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, format);
    function(stream, format, reinterpret_cast<VaList*>(arguments));
    __builtin_sysv_va_end(arguments);
#else
    std::va_list arguments;
    va_start(arguments, format);
    function(stream, format, reinterpret_cast<VaList*>(arguments));
    va_end(arguments);
#endif
}

template<typename TFunction>
bool Throws(TFunction function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

std::string_view Text(const StringPrintStream& stream) {
    return {stream.buffer, static_cast<std::size_t>(stream.next)};
}

std::string_view Text(const CString& string) {
    return {reinterpret_cast<const char*>(string.buffer + 1), static_cast<std::size_t>(string.buffer->length)};
}

std::u16string Characters(const String& string) {
    if (!string.impl) return {};
    std::u16string result;
    const auto* impl = string.impl;
    const bool is8Bit = (impl->hashAndFlags & 4u) != 0;
    for (unsigned index = 0; index < impl->length; ++index)
        result += is8Bit ? static_cast<char16_t>(static_cast<const unsigned char*>(impl->data)[index]) : static_cast<const char16_t*>(impl->data)[index];
    return result;
}

}  // namespace

int main() {
    {
        StringPrintStream stream{};
        _ZN3WTF17StringPrintStreamC1Ev(&stream);
        Require(stream.vtable != nullptr);
        Require(stream.buffer == stream.inlineBuffer);
        Require(stream.next == 0);
        Require(stream.size == 128);
        Require(stream.buffer[0] == 0);
        Require(Slot<BeginFunction>(stream, 4)(&stream) == &stream);

        Printf_nid_no_patch(&stream, false, "%s=%d", "a", 42);
        Printf_nid_no_patch(&stream, true, ",%lld,%.2f", -9ll, 1.5);
        Require(Text(stream) == "a=42,-9,1.50");
        Require(stream.buffer[stream.next] == 0);
        Require(stream.buffer == stream.inlineBuffer);

        const CString cstring = _ZN3WTF17StringPrintStream9toCStringEv(&stream);
        Require(Text(cstring) == "a=42,-9,1.50");
        const String string = _ZN3WTF17StringPrintStream8toStringEv(&stream);
        Require(Characters(string) == u"a=42,-9,1.50");

        _ZN3WTF17StringPrintStream5resetEv(&stream);
        Require(stream.next == 0);
        Require(stream.buffer[0] == 0);
        Require(stream.size == 128);
        _ZN3WTF17StringPrintStreamD1Ev(&stream);
    }
    {
        StringPrintStream stream{};
        _ZN3WTF17StringPrintStreamC2Ev(&stream);
        const std::string first(100, 'x');
        const std::string second(60, 'y');
        Printf_nid_no_patch(&stream, true, "%s", first.c_str());
        Require(stream.buffer == stream.inlineBuffer);
        Printf_nid_no_patch(&stream, true, "%s%d", second.c_str(), 7);
        Require(stream.buffer != stream.inlineBuffer);
        Require(stream.size == (100 + 61 + 1) * 2);
        Require(Text(stream) == first + second + "7");
        Require(stream.buffer[stream.next] == 0);
        const std::string third(400, 'z');
        Printf_nid_no_patch(&stream, false, "%s", third.c_str());
        Require(stream.size == (161 + 400 + 1) * 2);
        Require(Text(stream) == first + second + "7" + third);
        _ZN3WTF17StringPrintStream5resetEv(&stream);
        Require(stream.next == 0);
        Require(stream.buffer != stream.inlineBuffer);
        Printf_nid_no_patch(&stream, false, "%s", "again");
        Require(Text(stream) == "again");
        _ZN3WTF17StringPrintStreamD2Ev(&stream);
    }
    {
        StringPrintStream stream{};
        _ZN3WTF17StringPrintStreamC1Ev(&stream);
        Printf_nid_no_patch(&stream, false, "%s", "caf\xc3\xa9");
        Require(Characters(_ZN3WTF17StringPrintStream8toStringEv(&stream)) == u"café");
        Require(Characters(_ZN3WTF17StringPrintStream26toStringWithLatin1FallbackEv(&stream)) == u"café");
        ExpectedString expected = _ZN3WTF17StringPrintStream11tryToStringEv(&stream);
        Require(expected.has);
        Require(Characters(expected.value) == u"café");

        _ZN3WTF17StringPrintStream5resetEv(&stream);
        Printf_nid_no_patch(&stream, false, "%s", "caf\xe9");
        Require(_ZN3WTF17StringPrintStream8toStringEv(&stream).impl == nullptr);
        Require(Characters(_ZN3WTF17StringPrintStream26toStringWithLatin1FallbackEv(&stream)) == u"café");

        _ZN3WTF17StringPrintStream5resetEv(&stream);
        Require(Characters(_ZN3WTF17StringPrintStream8toStringEv(&stream)).empty());
        const CString empty = _ZN3WTF17StringPrintStream9toCStringEv(&stream);
        Require(Text(empty).empty());
        _ZN3WTF17StringPrintStreamD1Ev(&stream);
    }
    {
        auto* stream = static_cast<StringPrintStream*>(_ZN3WTF10fastMallocEm(sizeof(StringPrintStream)));
        _ZN3WTF17StringPrintStreamC1Ev(stream);
        const std::string text(300, 'w');
        Printf_nid_no_patch(stream, true, "%s", text.c_str());
        Require(Text(*stream) == text);
        Slot<DestructorFunction>(*stream, 1)(stream);
    }
    {
        StringPrintStream corrupt{};
        Require(Throws([] { _ZN3WTF17StringPrintStreamC1Ev(nullptr); }));
        Require(Throws([] { _ZN3WTF17StringPrintStreamD1Ev(nullptr); }));
        Require(Throws([] { _ZN3WTF17StringPrintStream5resetEv(nullptr); }));
        Require(Throws([] { _ZN3WTF17StringPrintStream8toStringEv(nullptr); }));
        Require(Throws([&] { _ZN3WTF17StringPrintStream9toCStringEv(&corrupt); }));
        Require(Throws([&] { Printf_nid_no_patch(&corrupt, false, "%d", 1); }));
    }

    std::puts("WTF string print stream tests passed");
    return 0;
}
