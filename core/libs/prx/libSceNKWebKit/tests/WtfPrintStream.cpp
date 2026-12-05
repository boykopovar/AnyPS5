#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libc/include/Api.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

using NKWebKit::WtfAbi::CString;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfDumpAbi::PrintStream;
using NKWebKit::WtfDumpAbi::RawPointer;

namespace {

void Check(bool value, int line) {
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

void APS5_VABI Unexpected(TestStream*) {
    std::abort();
}

void APS5_VABI Vprintf(TestStream* self, const char* format, VaList* arguments) {
    char buffer[512];
    Require(vsnprintf_nid_postfix(buffer, sizeof(buffer), format, arguments) >= 0);
    *self->log += '[';
    *self->log += self->tag;
    *self->log += '|';
    *self->log += format;
    *self->log += '|';
    *self->log += buffer;
    *self->log += ']';
}

TestStream* APS5_VABI Begin(TestStream* self) {
    *self->log += '<';
    *self->log += self->tag;
    return self->target;
}

void APS5_VABI End(TestStream* self) {
    *self->log += self->tag;
    *self->log += '>';
}

void* const testVtable[] = {
    reinterpret_cast<void*>(&Unexpected),
    reinterpret_cast<void*>(&Unexpected),
    reinterpret_cast<void*>(&Vprintf),
    reinterpret_cast<void*>(&Unexpected),
    reinterpret_cast<void*>(&Begin),
    reinterpret_cast<void*>(&End),
};

struct Streams {
    std::string log;
    TestStream inner{testVtable, &log, 'B', nullptr};
    TestStream outer{testVtable, &log, 'A', &inner};

    Streams() {
        inner.target = &inner;
    }

    PrintStream* Out() {
        return reinterpret_cast<PrintStream*>(&outer);
    }
};

template<typename TFunction>
bool Throws(TFunction function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

template<typename TFunction>
std::string Print(TFunction function) {
    Streams streams;
    function(streams.Out());
    return streams.log;
}

String Latin1(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

String Utf16(std::u16string_view text) {
    return _ZN3WTF10StringImpl6createEPKDsj(text.data(), static_cast<unsigned>(text.size()));
}

}  // namespace

int main() {
    Require(Print([](PrintStream* out) { _ZN3WTF11PrintStream6printfEPKcz(out, "%d-%s-%u", -7, "x", 9u); }) == "[A|%d-%s-%u|-7-x-9]");
    Require(Print([](PrintStream* out) { _ZN3WTF11PrintStream20printfVariableFormatEPKcz(out, "%s=%lld", "n", -5ll); }) == "[A|%s=%lld|n=-5]");
    Require(Print([](PrintStream* out) { _ZN3WTF11PrintStream6printfEPKcz(out, "plain"); }) == "[A|plain|plain]");

    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamEPKc(out, "text"); }) == "[A|%s|text]");
    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamEPKc(out, ""); }) == "[A|%s|]");

    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamEb(out, true); }) == "<A[B|%s|true]A>");
    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamEb(out, false); }) == "<A[B|%s|false]A>");

    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamEi(out, std::numeric_limits<int>::min()); }) == "[A|%d|-2147483648]");
    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamEj(out, std::numeric_limits<unsigned>::max()); }) == "[A|%u|4294967295]");
    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamEa(out, static_cast<signed char>(-128)); }) == "[A|%d|-128]");
    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamEh(out, static_cast<unsigned char>(255)); }) == "[A|%u|255]");
    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamEs(out, static_cast<short>(-32768)); }) == "[A|%d|-32768]");
    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamEt(out, static_cast<unsigned short>(65535)); }) == "[A|%u|65535]");
    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamEl(out, std::numeric_limits<std::int64_t>::min()); }) == "[A|%ld|-9223372036854775808]");
    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamEm(out, std::numeric_limits<std::uint64_t>::max()); }) == "[A|%lu|18446744073709551615]");
    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamEx(out, -1234567890123ll); }) == "[A|%lld|-1234567890123]");
    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamEy(out, 1234567890123ull); }) == "[A|%llu|1234567890123]");
    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamEd(out, -2.5); }) == "[A|%lf|-2.500000]");
    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamEf(out, 0.25f); }) == "[A|%lf|0.250000]");
    Require(Print([](PrintStream* out) { _ZN3WTF13dumpCharacterERNS_11PrintStreamEc(out, 'Q'); }) == "[A|%c|Q]");

    {
        int object = 0;
        char expected[64];
        Require(snprintf_nid_postfix(expected, sizeof(expected), "%p", static_cast<const void*>(&object)) > 0);
        Require(Print([&](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamENS_10RawPointerE(out, RawPointer{&object}); }) == std::string("[A|%p|") + expected + "]");
        Require(snprintf_nid_postfix(expected, sizeof(expected), "%p", static_cast<const void*>(nullptr)) >= 0);
        Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamENS_10RawPointerE(out, RawPointer{nullptr}); }) == std::string("[A|%p|") + expected + "]");
    }

    {
        const String text = Latin1("caf\xe9");
        const unsigned before = text.impl->refCount;
        Require(Print([&](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamERKNS_6StringE(out, &text); }) == "[A|%s|caf\xc3\xa9]");
        Require(text.impl->refCount == before);
        const CString utf8 = _ZNK3WTF6String4utf8ENS_14ConversionModeE(&text, 0);
        Require(Print([&](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamERKNS_7CStringE(out, &utf8); }) == "[A|%s|caf\xc3\xa9]");
    }
    {
        const String text = Utf16(u"Ωx");
        Require(Print([&](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamERKNS_6StringE(out, &text); }) == "[A|%s|\xce\xa9x]");
    }
    {
        const String empty;
        Require(Print([&](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamERKNS_6StringE(out, &empty); }) == "[A|%s|]");
    }

    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamENS_9ClockTypeE(out, WTF::ClockType::Wall); }) == "<A[B|%s|Wall]A>");
    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamENS_9ClockTypeE(out, WTF::ClockType::Monotonic); }) == "<A[B|%s|Monotonic]A>");
    Require(Print([](PrintStream* out) { _ZN3WTF13printInternalERNS_11PrintStreamENS_9ClockTypeE(out, WTF::ClockType::Approximate); }) == "<A[B|%s|Approximate]A>");

    {
        Streams streams;
        Require(Throws([&] { _ZN3WTF13printInternalERNS_11PrintStreamENS_9ClockTypeE(streams.Out(), static_cast<WTF::ClockType>(3)); }));
        Require(streams.log.empty());
    }
    {
        Streams streams;
        const String text = Latin1("x");
        Require(Throws([] { _ZN3WTF11PrintStream6printfEPKcz(nullptr, "%d", 1); }));
        Require(Throws([] { _ZN3WTF11PrintStream20printfVariableFormatEPKcz(nullptr, "%d", 1); }));
        Require(Throws([] { _ZN3WTF13printInternalERNS_11PrintStreamEi(nullptr, 1); }));
        Require(Throws([] { _ZN3WTF13printInternalERNS_11PrintStreamEb(nullptr, true); }));
        Require(Throws([&] { _ZN3WTF13printInternalERNS_11PrintStreamERKNS_6StringE(nullptr, &text); }));
        Require(Throws([&] { _ZN3WTF13printInternalERNS_11PrintStreamERKNS_6StringE(streams.Out(), nullptr); }));
        Require(Throws([&] { _ZN3WTF13printInternalERNS_11PrintStreamERKNS_7CStringE(streams.Out(), nullptr); }));
        Require(Throws([] { _ZN3WTF13printInternalERNS_11PrintStreamENS_9ClockTypeE(nullptr, WTF::ClockType::Wall); }));
        Require(streams.log.empty());
    }

    std::puts("WTF print stream tests passed");
    return 0;
}
