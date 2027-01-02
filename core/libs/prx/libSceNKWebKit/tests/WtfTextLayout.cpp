#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"
#include "tests/GuardedBuffer.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using NKWebKit::JsonAbi::Value;
using NKWebKit::WebCoreAbi::SVGPathStringBuilder;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringBuilder;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::TextStream;

constexpr std::size_t StringOffset = 0;
constexpr std::size_t BufferOffset = 8;
constexpr unsigned HugeLength = 0x7FFFFFF0;
constexpr std::uint32_t Sdk500 = 0x05000000;
unsigned char guard = 0xA5;

struct Current {
    using Flags = std::uint8_t;
    static constexpr bool IsLegacy = false;
    static constexpr std::size_t BuilderSize = 24;
    static constexpr std::size_t StreamSize = 40;
    static constexpr std::size_t Length = 16;
    static constexpr std::size_t CrashFlag = 20;
    static constexpr std::size_t Indent = 24;
    static constexpr std::size_t FormattingFlags = 28;
    static constexpr std::size_t MultiLine = 29;
};

struct Legacy {
    using Flags = unsigned;
    static constexpr bool IsLegacy = true;
    static constexpr std::size_t BuilderSize = 40;
    static constexpr std::size_t StreamSize = 56;
    static constexpr std::size_t Characters = 16;
    static constexpr std::size_t Overflowed = 24;
    static constexpr std::size_t CrashFlag = 25;
    static constexpr std::size_t Length = 28;
    static constexpr std::size_t Is8Bit = 32;
    static constexpr std::size_t FormattingFlags = 40;
    static constexpr std::size_t Indent = 44;
    static constexpr std::size_t MultiLine = 48;
};

void Check(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "WTF text layout test failed at line %u\n", location.line());
        std::abort();
    }
}

template<typename Layout, std::size_t Size = Layout::BuilderSize> struct Object {
    alignas(8) unsigned char bytes[Size + 64];

    explicit Object(bool shouldCrashOnOverflow = true) {
        std::memset(bytes, 0, Size);
        std::memset(bytes + Size, guard, sizeof(bytes) - Size);
        bytes[Layout::CrashFlag] = shouldCrashOnOverflow;
        if constexpr (Layout::IsLegacy) bytes[Layout::Is8Bit] = 1;
    }

    ~Object() {
        NKWebKit::WtfAbi::Release(Get<StringImpl*>(BufferOffset));
        NKWebKit::WtfAbi::Release(Get<StringImpl*>(StringOffset));
    }

    Object(const Object&) = delete;
    Object& operator=(const Object&) = delete;

    template<typename T> T Get(std::size_t offset) const {
        T value;
        std::memcpy(&value, bytes + offset, sizeof(value));
        return value;
    }

    template<typename T> void Set(std::size_t offset, T value) { std::memcpy(bytes + offset, &value, sizeof(value)); }

    StringBuilder* Builder() { return reinterpret_cast<StringBuilder*>(bytes); }
    TextStream* Stream() { return reinterpret_cast<TextStream*>(bytes); }
    unsigned Length() const { return Get<unsigned>(Layout::Length); }
    const StringImpl* Buffer() const { return Get<const StringImpl*>(BufferOffset); }
    const StringImpl* Reified() const { return Get<const StringImpl*>(StringOffset); }

    void CheckState(bool shouldCrashOnOverflow = true, std::source_location location = std::source_location::current()) const {
        for (std::size_t i = Size; i < sizeof(bytes); ++i) Check(bytes[i] == guard, location);
        Check(bytes[Layout::CrashFlag] == shouldCrashOnOverflow, location);
        if constexpr (Layout::IsLegacy) {
            const auto* impl = Buffer() ? Buffer() : Reified();
            Check(Get<const void*>(Layout::Characters) == (Buffer() ? Buffer()->data : nullptr), location);
            Check(bytes[Layout::Is8Bit] == (!impl || (impl->hashAndFlags & 4)), location);
            Check(!bytes[Layout::Overflowed], location);
        }
    }

    std::u16string Text() const {
        const auto* characters = Reified() ? Reified() : Buffer();
        Check(characters && Length() <= characters->length);
        std::u16string result;
        for (unsigned i = 0; i < Length(); ++i) {
            if (characters->hashAndFlags & 4) result += static_cast<const unsigned char*>(characters->data)[i];
            else result += static_cast<const char16_t*>(characters->data)[i];
        }
        return result;
    }

    void AppendInline(char character) {
        auto* buffer = Get<StringImpl*>(BufferOffset);
        const auto length = Length();
        Check(buffer && length < buffer->length && !Reified());
        static_cast<char*>(const_cast<void*>(buffer->data))[length] = character;
        Set(Layout::Length, length + 1);
    }

    void AppendInline(const String& string) {
        Check(string.impl && !Buffer() && !Reified() && !Length());
        string.impl->refCount += 2;
        Set(StringOffset, string.impl);
        Set(Layout::Length, string.impl->length);
        if constexpr (Layout::IsLegacy) bytes[Layout::Is8Bit] = (string.impl->hashAndFlags & 4) != 0;
    }

    void ClearInline() {
        NKWebKit::WtfAbi::Release(Get<StringImpl*>(BufferOffset));
        NKWebKit::WtfAbi::Release(Get<StringImpl*>(StringOffset));
        Set(StringOffset, std::uint64_t{0});
        Set(BufferOffset, std::uint64_t{0});
        Set(Layout::Length, 0u);
        if constexpr (Layout::IsLegacy) {
            Set(Layout::Characters, std::uint64_t{0});
            bytes[Layout::Is8Bit] = 1;
        }
    }
};

template<typename Layout> using StreamObject = Object<Layout, Layout::StreamSize>;

template<typename T> void Append(T& object, const char* text) {
    _ZN3WTF13StringBuilder16appendCharactersEPKhj(object.Builder(), reinterpret_cast<const unsigned char*>(text), static_cast<unsigned>(std::strlen(text)));
}

template<typename T> void AppendWide(T& object, std::u16string_view text) {
    _ZN3WTF13StringBuilder16appendCharactersEPKDsj(object.Builder(), text.data(), static_cast<unsigned>(text.size()));
}

String NarrowString(const char* text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text), static_cast<unsigned>(std::strlen(text)));
}

String WideString(std::u16string_view text) {
    return _ZN3WTF10StringImpl6createEPKDsj(text.data(), static_cast<unsigned>(text.size()));
}

template<typename Layout> void TestStringBuilder(bool shouldCrashOnOverflow) {
    Object<Layout> builder(shouldCrashOnOverflow);
    Append(builder, "abc");
    builder.CheckState(shouldCrashOnOverflow);
    Check(builder.Text() == u"abc" && builder.Buffer()->length == 16);
    builder.AppendInline('d');
    Append(builder, "e");
    builder.CheckState(shouldCrashOnOverflow);
    Check(builder.Text() == u"abcde");
    _ZN3WTF13StringBuilder15reserveCapacityEj(builder.Builder(), 40);
    builder.CheckState(shouldCrashOnOverflow);
    builder.AppendInline('f');
    _ZNK3WTF13StringBuilder11reifyStringEv(builder.Builder());
    builder.CheckState(shouldCrashOnOverflow);
    Check(builder.Text() == u"abcdef" && builder.Reified()->length == 6);
    AppendWide(builder, u"g");
    builder.CheckState(shouldCrashOnOverflow);
    Check(!builder.Reified() && builder.Buffer()->length == 40 && (builder.Buffer()->hashAndFlags & 4) && builder.Text() == u"abcdefg");
    _ZN3WTF13StringBuilder12appendNumberEf(builder.Builder(), 1.5f);
    builder.CheckState(shouldCrashOnOverflow);
    Check(builder.Text() == u"abcdefg1.5");
    _ZN3WTF13StringBuilder11shrinkToFitEv(builder.Builder());
    builder.CheckState(shouldCrashOnOverflow);
    Check(!builder.Buffer() && builder.Text() == u"abcdefg1.5");
    AppendWide(builder, u"\x3b1\x3b2");
    builder.CheckState(shouldCrashOnOverflow);
    Check(!(builder.Buffer()->hashAndFlags & 4) && builder.Text() == u"abcdefg1.5\x3b1\x3b2");
    Append(builder, "h");
    builder.CheckState(shouldCrashOnOverflow);
    Check(builder.Text() == u"abcdefg1.5\x3b1\x3b2h");
    builder.ClearInline();
    Append(builder, "i");
    builder.CheckState(shouldCrashOnOverflow);
    Check(builder.Text() == u"i");
}

template<typename Layout> void TestEmptyStringBuilder(bool shouldCrashOnOverflow) {
    Object<Layout> untouched(shouldCrashOnOverflow);
    Append(untouched, "");
    _ZN3WTF13StringBuilder11shrinkToFitEv(untouched.Builder());
    untouched.CheckState(shouldCrashOnOverflow);
    Check(!untouched.Length() && !untouched.Buffer() && !untouched.Reified());
    _ZNK3WTF13StringBuilder11reifyStringEv(untouched.Builder());
    untouched.CheckState(shouldCrashOnOverflow);
    Check(untouched.Reified() && !untouched.Reified()->length && !untouched.Length());
    Append(untouched, "a");
    untouched.CheckState(shouldCrashOnOverflow);
    Check(untouched.Text() == u"a");

    Object<Layout> wide(shouldCrashOnOverflow);
    AppendWide(wide, u"\x3b1");
    wide.CheckState(shouldCrashOnOverflow);
    Check(wide.Text() == u"\x3b1");

    Object<Layout> reserved(shouldCrashOnOverflow);
    _ZN3WTF13StringBuilder15reserveCapacityEj(reserved.Builder(), 5);
    reserved.CheckState(shouldCrashOnOverflow);
    Check(reserved.Buffer()->length == 5 && !reserved.Length());

    Object<Layout> number(shouldCrashOnOverflow);
    _ZN3WTF13StringBuilder12appendNumberEf(number.Builder(), -2.5f);
    number.CheckState(shouldCrashOnOverflow);
    Check(number.Text() == u"-2.5");

    Object<Layout> quoted(shouldCrashOnOverflow);
    _ZN3WTF13StringBuilder22appendQuotedJSONStringERKNS_6StringE(quoted.Builder(), NarrowString("a\"b"));
    quoted.CheckState(shouldCrashOnOverflow);
    Check(quoted.Text() == u"\"a\\\"b\"");
}

template<typename Layout> void TestAdoptedString(bool shouldCrashOnOverflow) {
    Object<Layout> narrow(shouldCrashOnOverflow);
    narrow.AppendInline(NarrowString("abc"));
    _ZNK3WTF13StringBuilder11reifyStringEv(narrow.Builder());
    narrow.CheckState(shouldCrashOnOverflow);
    Append(narrow, "d");
    narrow.CheckState(shouldCrashOnOverflow);
    Check(!narrow.Reified() && narrow.Text() == u"abcd");

    Object<Layout> wide(shouldCrashOnOverflow);
    wide.AppendInline(WideString(u"\x3b1\x3b2"));
    _ZN3WTF13StringBuilder15reserveCapacityEj(wide.Builder(), 8);
    wide.CheckState(shouldCrashOnOverflow);
    Check(wide.Buffer()->length == 8 && wide.Text() == u"\x3b1\x3b2");
}

String StringWithSeparateCharacters(std::string_view text) {
    auto* const characters = static_cast<char*>(_ZN3WTF10fastMallocEm(text.size()));
    std::memcpy(characters, text.data(), text.size());
    auto* const impl = static_cast<StringImpl*>(_ZN3WTF10fastMallocEm(sizeof(StringImpl)));
    return String(new (impl) StringImpl{2, static_cast<unsigned>(text.size()), characters, 5});
}

template<typename Layout, std::size_t Size> const String& OwnString(Object<Layout, Size>& object) {
    if (!object.Reified()) _ZNK3WTF13StringBuilder11reifyStringEv(object.Builder());
    return *reinterpret_cast<const String*>(object.bytes + StringOffset);
}

template<typename Layout> std::u16string BufferText(const Object<Layout>& builder) {
    const auto* const buffer = builder.Buffer();
    Check(buffer && builder.Length() <= buffer->length);
    if (buffer->hashAndFlags & 4) {
        const auto* const characters = static_cast<const unsigned char*>(buffer->data);
        return {characters, characters + builder.Length()};
    }
    return {static_cast<const char16_t*>(buffer->data), builder.Length()};
}

template<typename Layout> void TestQuoteOfOwnString(bool shouldCrashOnOverflow) {
    const auto quote = [&](Object<Layout>& builder, const String& string) {
        _ZN3WTF13StringBuilder22appendQuotedJSONStringERKNS_6StringE(builder.Builder(), string);
        builder.CheckState(shouldCrashOnOverflow);
    };
    Object<Layout> grown(shouldCrashOnOverflow);
    Append(grown, "abc");
    quote(grown, OwnString(grown));
    Check(!grown.Reified() && BufferText(grown) == u"abc\"\"");

    Object<Layout> wide(shouldCrashOnOverflow);
    AppendWide(wide, u"\x3b1\x3b2\x3b3");
    quote(wide, OwnString(wide));
    Check(!wide.Reified() && BufferText(wide) == u"\x3b1\x3b2\x3b3\"\"");

    Object<Layout> adopted(shouldCrashOnOverflow);
    adopted.AppendInline(StringWithSeparateCharacters("abcdefgh"));
    quote(adopted, OwnString(adopted));
    Check(!adopted.Reified() && BufferText(adopted) == u"abcdefgh\"\"");

    const std::string text(4 << 20, 'a');
    Object<Layout> large(shouldCrashOnOverflow);
    large.AppendInline(StringWithSeparateCharacters(text));
    quote(large, OwnString(large));
    Check(!large.Reified() && BufferText(large) == std::u16string(text.size(), u'a') + u"\"\"");

    Object<Layout> kept(shouldCrashOnOverflow);
    Append(kept, "abc");
    const String copy = OwnString(kept);
    quote(kept, copy);
    Check(!kept.Reified() && BufferText(kept) == u"abc\"abc\"");
}

template<typename Layout> void TestQuoteWithinCapacity(bool clearsString) {
    Object<Layout> own;
    Append(own, "abc");
    _ZN3WTF13StringBuilder15reserveCapacityEj(own.Builder(), 64);
    _ZN3WTF13StringBuilder22appendQuotedJSONStringERKNS_6StringE(own.Builder(), OwnString(own));
    own.CheckState();
    Check(!own.Reified() == clearsString && own.Buffer()->length == 64);
    Check(BufferText(own) == (clearsString ? u"abc\"\"" : u"abc\"abc\""));

    Object<Layout> other;
    Append(other, "abc");
    _ZN3WTF13StringBuilder15reserveCapacityEj(other.Builder(), 64);
    OwnString(other);
    _ZN3WTF13StringBuilder22appendQuotedJSONStringERKNS_6StringE(other.Builder(), NarrowString("d"));
    other.CheckState();
    Check(!other.Reified() == clearsString && BufferText(other) == u"abc\"d\"");
}

template<typename Layout> void TestStreamOfOwnString() {
    const auto append = [](StreamObject<Layout>& stream) {
        _ZN3WTF10TextStreamlsERKNS_6StringE(stream.Stream(), OwnString(stream));
        stream.CheckState();
    };
    StreamObject<Layout> grown;
    Append(grown, "abcdefghij");
    append(grown);
    Check(!grown.Reified() && grown.Text() == u"abcdefghijabcdefghij");

    StreamObject<Layout> reserved;
    Append(reserved, "abc");
    append(reserved);
    Check(!reserved.Reified() && reserved.Text() == u"abcabc");

    StreamObject<Layout> adopted;
    adopted.AppendInline(StringWithSeparateCharacters("abcdefgh"));
    append(adopted);
    Check(!adopted.Reified() && adopted.Text() == u"abcdefghabcdefgh");

    const std::string text(4 << 20, 'a');
    StreamObject<Layout> large;
    large.AppendInline(StringWithSeparateCharacters(text));
    append(large);
    Check(!large.Reified() && large.Text() == std::u16string(2 * text.size(), u'a'));
}

template<typename Layout> void TestFormattedNumberAfterOverflow() {
    StreamObject<Layout> stream(false);
    if constexpr (Layout::IsLegacy) stream.bytes[Layout::Overflowed] = 1;
    else stream.Set(Layout::Length, 0xFFFFFFFF);
    bool isRejected = false;
    try {
        _ZN3WTF10TextStreamlsEd(stream.Stream(), 1.5);
    } catch (const std::length_error&) {
        isRejected = true;
    }
    Check(isRejected && !stream.Buffer() && !stream.Reified() && !stream.bytes[Layout::CrashFlag]);
}

void TestStaleCharacters() {
    Object<Legacy> builder;
    Append(builder, "abc");
    _ZN3WTF13StringBuilder11shrinkToFitEv(builder.Builder());
    Check(!builder.Buffer() && builder.Reified());
    builder.Set(Legacy::Characters, builder.Reified()->data);
    Append(builder, "d");
    builder.CheckState();
    Check(builder.Text() == u"abcd");

    Object<Legacy> wideEmpty;
    wideEmpty.bytes[Legacy::Is8Bit] = 0;
    AppendWide(wideEmpty, u"\x3b1");
    wideEmpty.CheckState();
    Check(wideEmpty.Text() == u"\x3b1");

    Object<Legacy> wideReserved;
    wideReserved.bytes[Legacy::Is8Bit] = 0;
    _ZN3WTF13StringBuilder15reserveCapacityEj(wideReserved.Builder(), 5);
    wideReserved.CheckState();
    AppendWide(wideReserved, u"\x3b1");
    wideReserved.CheckState();
    Check(wideReserved.Text() == u"\x3b1");

    const char stale[] = "stale";
    for (const bool shouldCrashOnOverflow : {true, false}) {
        for (const std::uint64_t characters : {static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(stale)), std::uint64_t{0x700000000}}) {
            Object<Legacy> emptied(shouldCrashOnOverflow);
            emptied.Set(Legacy::Characters, characters);
            Append(emptied, "e");
            emptied.CheckState(shouldCrashOnOverflow);
            Check(emptied.Text() == u"e");
        }
    }
}

void TestOlderBytesBehind() {
    const auto setOlderTail = [](Object<Current>& builder, unsigned length) {
        builder.bytes[Legacy::Overflowed] = 0;
        builder.bytes[Legacy::CrashFlag] = 1;
        builder.Set(Legacy::Length, length);
        builder.bytes[Legacy::Is8Bit] = 1;
    };
    Object<Current> adopted;
    adopted.AppendInline(NarrowString("abc"));
    setOlderTail(adopted, 3);
    Append(adopted, "d");
    Check(adopted.Text() == u"abcd");

    Object<Current> overflowed(false);
    overflowed.Set(Current::Length, 0xFFFFFFFF);
    setOlderTail(overflowed, 0);
    Append(overflowed, "x");
    Check(!overflowed.Buffer() && !overflowed.Reified() && overflowed.Length() == 0xFFFFFFFF);

    for (const std::size_t offset : {Legacy::Overflowed, Legacy::CrashFlag, Legacy::Length, Legacy::Is8Bit}) {
        Object<Current> recording(false);
        setOlderTail(recording, 0);
        recording.bytes[offset] = 2;
        Append(recording, "a");
        Check(recording.Text() == u"a");
    }
}

void TestEmptiedWideBuilderOfOlderProgram() {
    ProgramSdk::Use(ProgramSdk::Sdk300);
    for (const bool hasEmptyString : {false, true}) {
        Object<Legacy> emptied(false);
        if (hasEmptyString) _ZNK3WTF13StringBuilder11reifyStringEv(emptied.Builder());
        emptied.bytes[Legacy::Is8Bit] = 0;
        Append(emptied, "abc");
        emptied.CheckState(false);
        Check(emptied.Text() == u"abc");
    }
    for (const bool shouldCrashOnOverflow : {true, false}) {
        TestStringBuilder<Legacy>(shouldCrashOnOverflow);
        TestEmptyStringBuilder<Legacy>(shouldCrashOnOverflow);
        TestAdoptedString<Legacy>(shouldCrashOnOverflow);
    }
    TestStringBuilder<Current>(true);
    TestEmptyStringBuilder<Current>(true);
    ProgramSdk::Use(0);
}

void TestOlderBytesBehindNewerBuilder() {
    for (const std::uint32_t version : {ProgramSdk::Sdk800, ProgramSdk::Sdk900}) {
        ProgramSdk::Use(version);
        for (const bool hasEmptyString : {false, true}) {
            Object<Current> recording(false);
            if (hasEmptyString) _ZNK3WTF13StringBuilder11reifyStringEv(recording.Builder());
            const unsigned char older[] = {0, 1, 0, 0, 0, 0, 0, 0, 1};
            std::memcpy(recording.bytes + Legacy::Overflowed, older, sizeof(older));
            Append(recording, "abc");
            Check(recording.Text() == u"abc" && !std::memcmp(recording.bytes + Legacy::Overflowed, older, sizeof(older)));
        }
    }
    ProgramSdk::Use(0);
}

void TestNewerBuilderAtEndOfMemory() {
    for (const std::uint32_t version : {std::uint32_t{0}, ProgramSdk::Sdk300, ProgramSdk::Sdk800, ProgramSdk::Sdk900}) {
        ProgramSdk::Use(version);
        GuardedBuffer memory;
        auto* builder = new (memory.At(Current::BuilderSize)) StringBuilder{};
        builder->shouldCrashOnOverflow = false;
        _ZN3WTF13StringBuilder16appendCharactersEPKhj(builder, reinterpret_cast<const unsigned char*>("abc"), 3);
        Check(builder->length == 3 && builder->buffer && !std::memcmp(builder->buffer->data, "abc", 3));
        NKWebKit::WtfAbi::Release(builder->buffer);
    }
    ProgramSdk::Use(0);
}

template<typename Operation> bool IsRejected(Operation operation) {
    try {
        operation();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void TestStreamInProtectedMemory() {
    WebCore::Region region;
    _ZN7WebCore6RegionC1ERKNS_7IntRectE(&region, {{1, 2}, {3, 4}});
    const WebCore::VelocityData velocity{1.0f, 0.0f, 0.0f, {2.0}};
    WebCore::TranslateTransformOperation translation;
    _ZN7WebCore27TranslateTransformOperationC1ERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE(&translation, {}, {}, {}, WebCore::TransformOperation::Type::Translate);
    const auto dump = [&](TextStream& stream, int output) {
        if (output == 0) _ZN7WebCorelsERN3WTF10TextStreamERKNS_6RegionE(stream, region);
        else if (output == 1) _ZN7WebCorelsERN3WTF10TextStreamERKNS_12VelocityDataE(stream, velocity);
        else _ZNK7WebCore27TranslateTransformOperation4dumpERN3WTF10TextStreamE(&translation, stream);
    };
    for (int output = 0; output < 3; ++output) {
        GuardedBuffer readOnly;
        auto* const other = readOnly.At(Legacy::StreamSize);
        readOnly.ReadOnly();
        Check(IsRejected([&] { dump(*reinterpret_cast<TextStream*>(other), output); }));
        GuardedBuffer end;
        auto* const newer = end.At(Current::StreamSize);
        std::memset(newer, 0, Current::StreamSize);
        newer[Current::CrashFlag] = 1;
        dump(*reinterpret_cast<TextStream*>(newer), output);
        Check(String(_ZN3WTF10TextStream7releaseEv(reinterpret_cast<TextStream*>(newer))).impl->length);
        for (const std::size_t size : {Legacy::StreamSize, Legacy::MultiLine}) {
            GuardedBuffer memory;
            unsigned char older[Legacy::StreamSize]{};
            older[Legacy::CrashFlag] = 1;
            older[Legacy::Is8Bit] = 1;
            older[Legacy::MultiLine] = 1;
            auto* bytes = memory.At(size);
            std::memcpy(bytes, older, size);
            auto& stream = *reinterpret_cast<TextStream*>(bytes);
            const bool isRejected = IsRejected([&] { dump(stream, output); });
            Check(isRejected == (size < Legacy::StreamSize));
            if (isRejected) Check(!std::memcmp(bytes, older, size));
            else Check(String(_ZN3WTF10TextStream7releaseEv(&stream)).impl->length);
        }
    }
    constexpr const char* names[] = {"_ZN7WebCorelsERN3WTF10TextStreamERKNS_6RegionE", "_ZN7WebCorelsERN3WTF10TextStreamERKNS_12VelocityDataE", "_ZNK7WebCore27TranslateTransformOperation4dumpERN3WTF10TextStreamE"};
    ProgramSdk::Use(Sdk500);
    for (int output = 0; output < 3; ++output) {
        GuardedBuffer memory;
        auto* const bytes = memory.At(Legacy::MultiLine);
        std::memset(bytes, 0xAA, Legacy::MultiLine);
        std::string refusal;
        try {
            dump(*reinterpret_cast<TextStream*>(bytes), output);
        } catch (const std::runtime_error& error) {
            refusal = error.what();
        }
        Check(refusal == std::string(names[output]) + " not implemented");
        Check(std::all_of(bytes, bytes + Legacy::MultiLine, [](unsigned char byte) { return byte == 0xAA; }));
        StreamObject<Legacy> stream;
        dump(*stream.Stream(), output);
        stream.CheckState();
        Check(stream.Length());
    }
    ProgramSdk::Use(0);
    _ZN7WebCore6RegionD1Ev(&region);
}

template<typename Layout> void TestCrashingOverflow() {
    StringImpl huge{4, HugeLength, "", 4};
    Object<Layout> builder(true);
    builder.Set(BufferOffset, &huge);
    builder.Set(Layout::Length, HugeLength);
    if constexpr (Layout::IsLegacy) builder.Set(Layout::Characters, huge.data);
    bool hasOverflowed = false;
    try {
        Append(builder, "sixteen letters.");
    } catch (const std::length_error&) {
        hasOverflowed = true;
    }
    Check(hasOverflowed && builder.Buffer() == &huge && !builder.Reified() && builder.bytes[Layout::CrashFlag] == 1);
    if constexpr (Layout::IsLegacy) Check(builder.bytes[Layout::Overflowed] == 1 && builder.Length() == HugeLength);
    else Check(builder.Length() == 0xFFFFFFFF);
    builder.Set(BufferOffset, std::uint64_t{0});
}

template<typename Layout> void TestOverflow() {
    StringImpl huge{4, HugeLength, "", 4};
    Object<Layout> builder(false);
    builder.Set(BufferOffset, &huge);
    builder.Set(Layout::Length, HugeLength);
    if constexpr (Layout::IsLegacy) builder.Set(Layout::Characters, huge.data);
    Append(builder, "sixteen letters.");
    const auto checkOverflowed = [&](std::source_location location = std::source_location::current()) {
        if constexpr (Layout::IsLegacy) Check(builder.bytes[Layout::Overflowed] == 1 && builder.Length() == HugeLength, location);
        else Check(builder.Length() == 0xFFFFFFFF, location);
        Check(builder.Buffer() == &huge && !builder.Reified() && huge.refCount == 4 && !builder.bytes[Layout::CrashFlag], location);
    };
    checkOverflowed();
    AppendWide(builder, u"x");
    _ZN3WTF13StringBuilder15reserveCapacityEj(builder.Builder(), 0x7FFFFFFF);
    _ZN3WTF13StringBuilder11shrinkToFitEv(builder.Builder());
    checkOverflowed();
    builder.Set(BufferOffset, std::uint64_t{0});
    if constexpr (Layout::IsLegacy) builder.Set(Layout::Characters, std::uint64_t{0});
    Append(builder, "y");
    Check(!builder.Buffer() && !builder.Reified());
    if constexpr (Layout::IsLegacy) Check(builder.bytes[Layout::Overflowed] == 1);
    else Check(builder.Length() == 0xFFFFFFFF);
}

StringBuilder* nestedOutput;

void APS5_VABI RecordOutput(const Value*, StringBuilder& output) {
    nestedOutput = &output;
}

template<typename Layout> void TestWriteJSON() {
    auto array = _ZN3WTF8JSONImpl5Array6createEv();
    _ZN3WTF8JSONImpl9ArrayBase11pushBooleanEb(array.Get(), true);
    _ZN3WTF8JSONImpl9ArrayBase11pushIntegerEi(array.Get(), 7);
    auto object = _ZN3WTF8JSONImpl6Object6createEv();
    auto value = _ZN3WTF8JSONImpl5Value6createEi(-3);
    const auto write = [](const auto* source, auto writeJSON, std::u16string_view expected) {
        Object<Layout> builder;
        source->vptr->writeJSON(source, *builder.Builder());
        builder.CheckState();
        Check(builder.Text() == expected);
        writeJSON(source, builder.Builder());
        builder.CheckState();
        Check(builder.Text() == std::u16string(expected) + std::u16string(expected));
    };
    const auto throughVtable = [](const Value* source, StringBuilder* output) { source->vptr->writeJSON(source, *output); };
    write(array.Get(), &_ZNK3WTF8JSONImpl9ArrayBase9writeJSONERNS_13StringBuilderE, u"[true,7]");
    write(object.Get(), throughVtable, u"{}");
    write(value.Get(), &_ZNK3WTF8JSONImpl5Value9writeJSONERNS_13StringBuilderE, u"-3");

    auto& vptr = array->elements.buffer[1].ptr->vptr;
    const auto original = vptr;
    NKWebKit::JsonAbi::ValueVtable recording{};
    recording.writeJSON = &RecordOutput;
    vptr = &recording;
    Object<Layout> builder;
    array->vptr->writeJSON(array.Get(), *builder.Builder());
    builder.CheckState();
    Check(nestedOutput == builder.Builder() && builder.Text() == u"[true,]");
    nestedOutput = nullptr;
    _ZNK3WTF8JSONImpl9ArrayBase9writeJSONERNS_13StringBuilderE(array.Get(), builder.Builder());
    vptr = original;
    builder.CheckState();
    Check(nestedOutput == builder.Builder() && builder.Text() == u"[true,][true,]");
}

template<typename Layout> void TestTextStream() {
    StreamObject<Layout> stream;
    stream.bytes[Layout::MultiLine] = 1;
    stream.Set(Layout::FormattingFlags, typename Layout::Flags{2});
    auto* self = stream.Stream();
    const auto checkFields = [&](int indent, std::source_location location = std::source_location::current()) {
        stream.CheckState(true, location);
        Check(stream.template Get<int>(Layout::Indent) == indent && stream.bytes[Layout::MultiLine] == 1, location);
        Check(stream.template Get<typename Layout::Flags>(Layout::FormattingFlags) == 2, location);
    };
    _ZN3WTF10TextStreamlsEi(self, 1);
    _ZN3WTF10TextStream10startGroupEv(self);
    checkFields(1);
    _ZN3WTF10TextStreamlsEd(self, 3.0);
    _ZN3WTF10TextStream8nextLineEv(self);
    _ZN3WTF10TextStream8endGroupEv(self);
    checkFields(0);
    Check(stream.Text() == u"1\n(3\n  )");
    String released = _ZN3WTF10TextStream7releaseEv(self);
    checkFields(0);
    Check(released.impl && released.impl->length == 8 && !stream.Length() && !stream.Buffer() && !stream.Reified());

    stream.Set(Layout::FormattingFlags, typename Layout::Flags{0});
    _ZN3WTF10TextStreamlsEd(self, 3.0);
    stream.bytes[Layout::MultiLine] = 0;
    stream.Set(Layout::Indent, 3);
    _ZN3WTF10TextStream8nextLineEv(self);
    _ZN3WTF10TextStream11writeIndentEv(self);
    Check(stream.Text() == u"3.00 ");
    stream.bytes[Layout::MultiLine] = 1;
    _ZN3WTF10TextStream11writeIndentEv(self);
    Check(stream.Text() == u"3.00       " && stream.template Get<int>(Layout::Indent) == 3);
}

template<typename Layout> void TestTextStreamStrings() {
    const String narrow = NarrowString("abc");
    StreamObject<Layout> adopted;
    _ZN3WTF10TextStreamlsERKNS_6StringE(adopted.Stream(), narrow);
    adopted.CheckState();
    Check(adopted.Reified() == narrow.impl && !adopted.Buffer() && adopted.Text() == u"abc");

    StreamObject<Layout> reserved;
    _ZN3WTF13StringBuilder15reserveCapacityEj(reserved.Builder(), 32);
    const auto* buffer = reserved.Buffer();
    _ZN3WTF10TextStreamlsERKNS_6StringE(reserved.Stream(), narrow);
    reserved.CheckState();
    Check(reserved.Buffer() == buffer && !reserved.Reified() && reserved.Text() == u"abc");
    _ZN3WTF10TextStreamlsERKNS_6StringE(reserved.Stream(), narrow);
    _ZN3WTF10TextStreamlsEc(reserved.Stream(), 'd');
    reserved.CheckState();
    Check(reserved.Buffer() == buffer && reserved.Text() == u"abcabcd");

    StreamObject<Layout> address;
    _ZN3WTFlsERNS_10TextStreamERKNS_3URLE(*address.Stream(), _ZN3WTF13aboutBlankURLEv());
    address.CheckState();
    Check(address.Text() == u"about:blank");
}

void TestSVGPathStringBuilder() {
    alignas(8) unsigned char bytes[96];
    std::memset(bytes, guard, sizeof(bytes));
    const auto checkGuard = [&](std::source_location location = std::source_location::current()) {
        for (std::size_t i = 32; i < sizeof(bytes); ++i) Check(bytes[i] == guard, location);
    };
    const auto length = [&] {
        unsigned value;
        std::memcpy(&value, bytes + 8 + Current::Length, sizeof(value));
        return value;
    };
    auto* self = reinterpret_cast<SVGPathStringBuilder*>(bytes);
    _ZN7WebCore20SVGPathStringBuilderC1Ev(self);
    checkGuard();
    Check(length() == 0 && bytes[8 + Current::CrashFlag] == 1);
    _ZN7WebCore20SVGPathStringBuilder9closePathEv(self);
    String result = _ZN7WebCore20SVGPathStringBuilder6resultEv(self);
    checkGuard();
    Check(result.impl && result.impl->length == 1 && length() == 1);
    _ZN7WebCore20SVGPathStringBuilderD1Ev(self);
    checkGuard();
}

template<typename Layout> void TestLayout() {
    for (const bool shouldCrashOnOverflow : {true, false}) {
        TestStringBuilder<Layout>(shouldCrashOnOverflow);
        TestEmptyStringBuilder<Layout>(shouldCrashOnOverflow);
        TestAdoptedString<Layout>(shouldCrashOnOverflow);
        TestQuoteOfOwnString<Layout>(shouldCrashOnOverflow);
    }
    for (const std::uint32_t version : {std::uint32_t{0}, ProgramSdk::Sdk300, ProgramSdk::Sdk800, ProgramSdk::Sdk900}) {
        if (Layout::IsLegacy && version > ProgramSdk::Sdk300) continue;
        ProgramSdk::Use(version);
        TestQuoteWithinCapacity<Layout>(version == ProgramSdk::Sdk900);
    }
    ProgramSdk::Use(0);
    TestStreamOfOwnString<Layout>();
    TestFormattedNumberAfterOverflow<Layout>();
    TestOverflow<Layout>();
    TestCrashingOverflow<Layout>();
    TestWriteJSON<Layout>();
    TestTextStream<Layout>();
    TestTextStreamStrings<Layout>();
}

}  // namespace

int main() {
    ProgramSdk::Install();
    for (const unsigned char value : {0x00, 0x02, 0xA5, 0xFF}) {
        guard = value;
        TestLayout<Current>();
        TestLayout<Legacy>();
        TestStaleCharacters();
        TestOlderBytesBehind();
        TestEmptiedWideBuilderOfOlderProgram();
        TestOlderBytesBehindNewerBuilder();
        TestNewerBuilderAtEndOfMemory();
        TestStreamInProtectedMemory();
        TestSVGPathStringBuilder();
    }
    return 0;
}
