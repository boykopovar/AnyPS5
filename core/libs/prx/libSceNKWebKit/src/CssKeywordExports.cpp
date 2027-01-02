#include "prx/libSceNKWebKit/include/CssKeywordExports.hpp"

#include "prx/libSceNKWebKit/src/CssKeywords.hpp"
#include "prx/libSceNKWebKit/src/RequiredWebKitVersion.hpp"

using namespace NKWebKit;

extern "C" {

std::uint32_t APS5_VABI _ZN7WebCore17cssValueKeywordIDEN3WTF10StringViewE(WtfAbi::StringView text) {
    RequireWebKitFrom610(__func__);
    return Css::ProgramKeywordNumber(text);
}

}
