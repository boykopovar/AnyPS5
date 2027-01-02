#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstdint>
#include <cstdio>
#include <string_view>

namespace {

using NKWebKit::WtfAbi::String;

struct Program {
    std::uint32_t sdkVersion;
    bool hasWebP;
    bool acceptsAliases;
    bool isWebKit616;
};

constexpr Program programs[] = {
    {0x03000000, false, true, false},
    {0x04510000, false, true, false},
    {0x04ffffff, false, true, false},
    {0x05000000, true, true, false},
    {0x05500000, true, true, false},
    {0x06000000, true, false, false},
    {0x08600000, true, false, false},
    {0, true, false, false},
    {0x09000000, true, true, true},
    {0x12000000, true, true, true},
};

constexpr const char* aliases[] = {
    "application/ico", "image/ico", "image/icon", "image/jpg", "IMAGE/JPG", "image/pjpeg", "image/vnd.rim.png", "image/x-bitmap",
    "image/x-bmp", "image/x-ms-bitmap", "image/x-ms-bmp", "image/x-png", "image/x-windows-bmp", "text/ico",
};
constexpr const char* webPTypes[] = {"image/webp", "IMAGE/WebP"};
constexpr const char* commonTypes[] = {
    "image/apng", "image/bmp", "image/gif", "image/jpeg", "Image/JPEG", "image/png", "image/vnd.microsoft.icon", "image/x-icon", "image/x-xbitmap",
};
constexpr const char* otherTypes[] = {"image/tiff", "image/jp2", "image/avif", "image/", "image", "a"};

int failures = 0;

String MakeString(const char* text) {
    return _ZN3WTF6String8fromUTF8EPKh(reinterpret_cast<const unsigned char*>(text));
}

void Expect(bool condition, const Program& program, const char* function, const char* input) {
    if (condition) return;
    std::fprintf(stderr, "SDK version %08x: %s of \"%s\"\n", program.sdkVersion, function, input);
    ++failures;
}

void ExpectImage(const Program& program, const char* type, bool isImage) {
    const String name = MakeString(type);
    Expect(_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(name) == isImage, program, "isSupportedImageMIMEType", type);
    Expect(_ZN7WebCore16MIMETypeRegistry34isSupportedImageVideoOrSVGMIMETypeERKN3WTF6StringE(name) == isImage, program, "isSupportedImageVideoOrSVGMIMEType", type);
}

void ExpectType(const Program& program, const char* type, bool isImage) {
    ExpectImage(program, type, isImage);
    const bool isText = std::string_view(type).starts_with("text/");
    Expect(_ZN7WebCore16MIMETypeRegistry15canShowMIMETypeERKN3WTF6StringE(MakeString(type)) == (isImage || isText), program, "canShowMIMEType", type);
}

void ExpectText(const Program& program, const String& text, std::string_view expected, const char* function, const char* input) {
    Expect(text.impl && std::string_view(static_cast<const char*>(text.impl->data), text.impl->length) == expected, program, function, input);
}

void TestWebPExtension(const Program& program) {
    for (const char* type : webPTypes)
        ExpectText(program, _ZN7WebCore16MIMETypeRegistry29preferredExtensionForMIMETypeERKN3WTF6StringE(MakeString(type)), program.hasWebP ? "webp" : "", "preferredExtensionForMIMEType", type);
    for (const char* extension : {"webp", "WebP"})
        ExpectText(program, _ZN7WebCore16MIMETypeRegistry20mimeTypeForExtensionERKN3WTF6StringE(MakeString(extension)), program.hasWebP ? "image/webp" : "", "mimeTypeForExtension", extension);
    ExpectText(program, _ZN7WebCore16MIMETypeRegistry15mimeTypeForPathERKN3WTF6StringE(MakeString("a/b.webp")), program.hasWebP ? "image/webp" : "application/octet-stream", "mimeTypeForPath", "a/b.webp");
}

void TestTextTypes(const Program& program) {
    for (const char* type : {"text/json", "TEXT/Json"})
        Expect(_ZN7WebCore16MIMETypeRegistry23isSupportedJSONMIMETypeERKN3WTF6StringE(MakeString(type)) == program.isWebKit616, program, "isSupportedJSONMIMEType", type);
    for (const char* type : {"text/xsl", "Text/XSL"})
        Expect(_ZN7WebCore16MIMETypeRegistry13isXMLMIMETypeERKN3WTF6StringE(MakeString(type)) != program.isWebKit616, program, "isXMLMIMEType", type);
    Expect(_ZN7WebCore16MIMETypeRegistry14isTextMIMETypeERKN3WTF6StringE(MakeString("text/json")), program, "isTextMIMEType", "text/json");
    Expect(!_ZN7WebCore16MIMETypeRegistry14isTextMIMETypeERKN3WTF6StringE(MakeString("text/xsl")), program, "isTextMIMEType", "text/xsl");
    for (const char* type : {"application/postscript", "APPLICATION/PDF"})
        Expect(_ZN7WebCore16MIMETypeRegistry25isPDFOrPostScriptMIMETypeERKN3WTF6StringE(MakeString(type)), program, "isPDFOrPostScriptMIMEType", type);
    const bool isBefore6 = program.sdkVersion && program.sdkVersion < 0x06000000;
    Expect(_ZN7WebCore16MIMETypeRegistry25isPDFOrPostScriptMIMETypeERKN3WTF6StringE(MakeString("application/PostScript")) != isBefore6, program, "isPDFOrPostScriptMIMEType", "application/PostScript");
}

}  // namespace

int main() {
    for (const Program& program : programs) {
        ProgramSdkVersion::Set(program.sdkVersion);
        for (const char* type : aliases) ExpectType(program, type, program.acceptsAliases);
        for (const char* type : webPTypes) ExpectType(program, type, program.hasWebP);
        for (const char* type : commonTypes) ExpectType(program, type, true);
        for (const char* type : otherTypes) ExpectImage(program, type, false);
        TestWebPExtension(program);
        TestTextTypes(program);
    }
    return failures != 0;
}
