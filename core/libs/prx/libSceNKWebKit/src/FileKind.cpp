#include "prx/libSceNKWebKit/src/FileKind.hpp"

#include "prx/libSceNKWebKit/include/MimeExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/UnitText.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <iterator>
#include <string>

namespace NKWebKit {

namespace {

constexpr std::u16string_view kOtherScripts[] = {u"audioworklet", u"paintworklet", u"serviceworker", u"sharedworker", u"worker"};
constexpr std::u16string_view kFontTypes[] = {u"font/otf", u"font/sfnt", u"font/ttf", u"font/woff", u"font/woff2"};

std::optional<FileKind> KindOfDestination(std::u16string_view destination) {
    const bool is616 = ProgramWebKitVersion() == WebKitVersion::V616;
    const auto lowered = Lowered(destination);
    if (lowered == u"fetch") return FileKind::Raw;
    const std::u16string_view name = is616 ? destination : lowered;
    if (name == u"image") return FileKind::Image;
    if (name == u"style") return FileKind::Sheet;
    if (name == u"script") return FileKind::Script;
    if (name == u"font") return FileKind::Font;
    if (name == u"track") return FileKind::Track;
    if (is616 && std::ranges::find(kOtherScripts, name) != std::end(kOtherScripts)) return FileKind::Script;
    return std::nullopt;
}

}  // namespace

bool IsModulePreload(std::u16string_view relation) {
    return relation == u"modulepreload" && ProgramWebKitVersion() == WebKitVersion::V616;
}

std::optional<FileKind> KindOfPreload(std::u16string_view relation, std::u16string_view destination) {
    const auto kind = KindOfDestination(destination);
    if (relation == u"preload") return kind;
    if (!IsModulePreload(relation) || kind.value_or(FileKind::Script) != FileKind::Script) return std::nullopt;
    return FileKind::Script;
}

bool IsPreloadTypeSupported(FileKind kind, std::u16string_view mimeType) {
    if (mimeType.empty()) return true;
    const auto type = WtfAbi::MakeString(mimeType);
    switch (kind) {
    case FileKind::Image:
        return _ZN7WebCore16MIMETypeRegistry34isSupportedImageVideoOrSVGMIMETypeERKN3WTF6StringE(type);
    case FileKind::Script:
        return _ZN7WebCore16MIMETypeRegistry29isSupportedJavaScriptMIMETypeERKN3WTF6StringE(type);
    case FileKind::Track:
        return _ZN7WebCore16MIMETypeRegistry28isSupportedTextTrackMIMETypeERKN3WTF6StringE(type);
    case FileKind::Font:
        return std::ranges::find(kFontTypes, Lowered(mimeType)) != std::end(kFontTypes);
    case FileKind::Raw:
        return true;
    default:
        return Lowered(mimeType) == u"text/css";
    }
}

ContentPolicy::Answer AnswerForFile(const ContentPolicy::PolicySet& policies, FileKind kind, const ContentPolicy::Address& address, std::u16string_view nonce) {
    switch (kind) {
    case FileKind::Image:
        return policies.AllowsImage(address);
    case FileKind::Script:
        return policies.AllowsScript(address, nonce, {});
    case FileKind::Font:
        return policies.AllowsFont(address);
    case FileKind::Track:
        return policies.AllowsMedia(address);
    case FileKind::Raw:
        return policies.AllowsConnection(address);
    default:
        return policies.AllowsStyleSheet(address, nonce);
    }
}

}  // namespace NKWebKit
