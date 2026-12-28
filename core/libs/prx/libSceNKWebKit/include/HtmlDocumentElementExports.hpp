#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/DocumentAbi.hpp"

extern "C" {

NKWebKit::WebCoreAbi::OwnedUrl APS5_VABI _ZNK7WebCore17HTMLAnchorElement4hrefEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore17HTMLAnchorElement6originEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::String APS5_VABI _ZN7WebCore17HTMLAnchorElement4textEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore15HTMLBaseElement4hrefEv(const NKWebKit::WebCoreAbi::Element* self);
const NKWebKit::WtfAbi::AtomString* APS5_VABI _ZNK7WebCore15HTMLLinkElement3relEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore15HTMLLinkElement11crossOriginEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore17HTMLScriptElement11crossOriginEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore16HTMLTitleElement4textEv(const NKWebKit::WebCoreAbi::Element* self);

}
