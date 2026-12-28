#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace {

using NKWebKit::WtfAbi::String;

struct Program {
    std::uint32_t sdkVersion;
    bool isWebKit610;
};

constexpr Program programs[] = {
    {0, false},
    {0x03000000, true},
    {0x05ffffff, true},
    {0x06000000, false},
    {0x08ffffff, false},
    {0x09000000, false},
    {0x13400000, false},
};

constexpr std::string_view javaScriptTypes[] = {
    "application/ecmascript", "application/javascript", "application/x-ecmascript", "application/x-javascript",
    "text/ecmascript", "text/javascript", "text/javascript1.0", "text/javascript1.1", "text/javascript1.2", "text/javascript1.3",
    "text/javascript1.4", "text/javascript1.5", "text/jscript", "text/livescript", "text/x-ecmascript", "text/x-javascript",
};
constexpr std::string_view unsupportedTextTypes[] = {
    "text/calendar", "text/directory", "text/ldif", "text/qif", "text/rtf", "text/vcalendar", "text/vcard",
    "text/x-calendar", "text/x-csv", "text/x-qif", "text/x-vcalendar", "text/x-vcard", "text/x-vcf",
};
constexpr std::string_view modelTypes[] = {"model/usd", "model/vnd.pixar.usd", "model/vnd.reality", "model/vnd.usdz+zip"};

int failures = 0;

void Expect(bool condition, const Program& program, const char* question, std::string_view type) {
    if (condition) return;
    std::fprintf(stderr, "SDK version %08x: %s of \"%.*s\"\n", program.sdkVersion, question, static_cast<int>(type.size()), type.data());
    ++failures;
}

String StringOf(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

bool IsJavaScript(const String& type) {
    return _ZN7WebCore16MIMETypeRegistry29isSupportedJavaScriptMIMETypeERKN3WTF6StringE(type);
}

bool IsText(std::string_view type) {
    return _ZN7WebCore16MIMETypeRegistry14isTextMIMETypeERKN3WTF6StringE(StringOf(type));
}

bool CanShow(std::string_view type) {
    return _ZN7WebCore16MIMETypeRegistry15canShowMIMETypeERKN3WTF6StringE(StringOf(type));
}

bool IsPdfOrPostScript(std::string_view type) {
    return _ZN7WebCore16MIMETypeRegistry25isPDFOrPostScriptMIMETypeERKN3WTF6StringE(StringOf(type));
}

bool IsSystemPreview(std::string_view type) {
    return _ZN7WebCore16MIMETypeRegistry23isSystemPreviewMIMETypeERKN3WTF6StringE(StringOf(type));
}

std::string InCapitals(std::string_view type) {
    std::string result(type);
    for (char& character : result) {
        if (character >= 'a' && character <= 'z') character &= ~0x20;
    }
    return result;
}

std::string WithControlCharacters(std::string_view type) {
    std::string result(type);
    for (char& character : result) {
        if (character < '@') character &= ~0x20;
    }
    return result;
}

void TestJavaScriptTypes(const Program& program) {
    for (const std::string_view type : javaScriptTypes) {
        const std::string odd = WithControlCharacters(type);
        const bool isTextType = type.starts_with("text/");
        Expect(IsJavaScript(StringOf(type)) && IsJavaScript(StringOf(InCapitals(type))), program, "isSupportedJavaScriptMIMEType", type);
        Expect(IsJavaScript(StringOf(odd)) != program.isWebKit610, program, "isSupportedJavaScriptMIMEType with control characters", type);
        Expect(IsText(type) && CanShow(type), program, "isTextMIMEType and canShowMIMEType", type);
        Expect(IsText(odd) == (isTextType || !program.isWebKit610), program, "isTextMIMEType with control characters", type);
        Expect(CanShow(odd) == (isTextType || !program.isWebKit610), program, "canShowMIMEType with control characters", type);
    }
    for (const std::string_view type : {"text/javascript1.6", "text/javascript ", ""}) Expect(!IsJavaScript(StringOf(type)), program, "isSupportedJavaScriptMIMEType", type);
    const auto isWideJavaScript = [](std::u16string_view type) {
        return IsJavaScript(_ZN3WTF10StringImpl6createEPKDsj(type.data(), static_cast<unsigned>(type.size())));
    };
    Expect(isWideJavaScript(u"text/javascript"), program, "isSupportedJavaScriptMIMEType with 16 bits", "text/javascript");
    Expect(!isWideJavaScript(u"\u0174ext/javascript"), program, "isSupportedJavaScriptMIMEType with 16 bits", "U+0174");
}

void TestWideStringsWithControlCharacters(const Program& program) {
    const auto wide = [](std::string_view type) {
        const std::string odd = WithControlCharacters(type);
        const std::u16string text(odd.begin(), odd.end());
        return _ZN3WTF10StringImpl6createEPKDsj(text.data(), static_cast<unsigned>(text.size()));
    };
    constexpr const char* question = "a 16-bit string with control characters";
    Expect(IsJavaScript(wide("text/javascript")) != program.isWebKit610, program, question, "text/javascript");
    Expect(_ZN7WebCore16MIMETypeRegistry15canShowMIMETypeERKN3WTF6StringE(wide("text/calendar")) == program.isWebKit610, program, question, "text/calendar");
    Expect(_ZN7WebCore16MIMETypeRegistry25isPDFOrPostScriptMIMETypeERKN3WTF6StringE(wide("application/pdf")) != program.isWebKit610, program, question, "application/pdf");
    Expect(_ZN7WebCore16MIMETypeRegistry23isSystemPreviewMIMETypeERKN3WTF6StringE(wide("model/usd")) != program.isWebKit610, program, question, "model/usd");
}

void TestOtherLists(const Program& program) {
    for (const std::string_view type : unsupportedTextTypes) {
        Expect(!CanShow(type) && !CanShow(InCapitals(type)), program, "canShowMIMEType", type);
        Expect(CanShow(WithControlCharacters(type)) == program.isWebKit610, program, "canShowMIMEType with control characters", type);
    }
    for (const std::string_view type : {"application/pdf", "text/pdf"}) {
        Expect(IsPdfOrPostScript(type) && IsPdfOrPostScript(InCapitals(type)), program, "isPDFOrPostScriptMIMEType", type);
        Expect(IsPdfOrPostScript(WithControlCharacters(type)) != program.isWebKit610, program, "isPDFOrPostScriptMIMEType with control characters", type);
    }
    for (const std::string_view type : modelTypes) {
        Expect(IsSystemPreview(type) && IsSystemPreview(InCapitals(type)), program, "isSystemPreviewMIMEType", type);
        Expect(IsSystemPreview(WithControlCharacters(type)) != program.isWebKit610, program, "isSystemPreviewMIMEType with control characters", type);
    }
}

}  // namespace

int main() {
    for (const Program& program : programs) {
        ProgramSdkVersion::Set(program.sdkVersion);
        TestJavaScriptTypes(program);
        TestWideStringsWithControlCharacters(program);
        TestOtherLists(program);
    }
    return failures != 0;
}
