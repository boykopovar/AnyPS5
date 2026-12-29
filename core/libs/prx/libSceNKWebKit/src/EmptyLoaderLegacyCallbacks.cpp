#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/EmptyLoaderLegacyCallbackExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <bit>
#include <cstdint>
#include <memory>
#include <stdexcept>

using NKWebKit::WebCoreAbi::OptionalIdentifier;
using NKWebKit::WebCoreAbi::ReturnedPair;
using NKWebKit::WebCoreAbi::WidgetRefPtr;
using NKWebKit::WtfAbi::String;

namespace {

ReturnedPair ReturnNoIdentifier(void* first) {
    if (NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V610) return {};
    if (!first) throw std::invalid_argument("null result of an EmptyFrameLoaderClient identifier");
    std::construct_at(static_cast<OptionalIdentifier*>(first));
    return {std::bit_cast<std::uint64_t>(first), 0};
}

}

extern "C" {

void APS5_VABI _ZN7WebCore22EmptyFrameLoaderClient13committedLoadEPNS_14DocumentLoaderEPKci(void*, void*, const char*, int) {
}

void APS5_VABI _ZN7WebCore22EmptyFrameLoaderClient21dispatchDidCommitLoadEN3WTF8OptionalINS_18HasInsecureContentEEENS2_INS_13UsedLegacyTLSEEE(void*) {
}

void* APS5_VABI _ZN7WebCore22EmptyFrameLoaderClient18dispatchCreatePageERKNS_16NavigationActionE(void*, const void*) {
    return nullptr;
}

String APS5_VABI _ZNK7WebCore22EmptyFrameLoaderClient29generatedMIMETypeForURLSchemeERKN3WTF6StringE(const void*, const String*) {
    return String(NKWebKit::WtfAbi::EmptyStringImpl());
}

ReturnedPair APS5_VABI _ZNK7WebCore22EmptyFrameLoaderClient6pageIDEv(void* first) {
    return ReturnNoIdentifier(first);
}

ReturnedPair APS5_VABI _ZNK7WebCore22EmptyFrameLoaderClient7frameIDEv(void* first) {
    return ReturnNoIdentifier(first);
}

WidgetRefPtr APS5_VABI _ZN7WebCore22EmptyFrameLoaderClient22createJavaAppletWidgetERKNS_7IntSizeERNS_17HTMLAppletElementERKN3WTF3URLERKNS6_6VectorINS6_6StringELm0ENS6_15CrashOnOverflowELm16ENS6_10FastMallocEEESG_(void*, const void*, void*, const void*, const void*, const void*) {
    return {};
}

}
