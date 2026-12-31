#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/DocumentAbi.hpp"

extern "C" {

NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore17HTMLOptionElement4textEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore17HTMLOptionElement5valueEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore17HTMLOptionElement5labelEv(const NKWebKit::WebCoreAbi::Element* self);
int APS5_VABI _ZNK7WebCore17HTMLOptionElement5indexEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WebCoreAbi::Element* APS5_VABI _ZNK7WebCore17HTMLOptionElement18ownerSelectElementEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore17HTMLOptionElement21isDisabledFormControlEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore19HTMLOptGroupElement14groupLabelTextEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WebCoreAbi::Element* APS5_VABI _ZNK7WebCore19HTMLOptGroupElement18ownerSelectElementEv(const NKWebKit::WebCoreAbi::Element* self);
unsigned APS5_VABI _ZNK7WebCore17HTMLSelectElement6lengthEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WebCoreAbi::Element* APS5_VABI _ZN7WebCore17HTMLSelectElement4itemEj(const NKWebKit::WebCoreAbi::Element* self, unsigned index);
NKWebKit::WebCoreAbi::Element* APS5_VABI _ZN7WebCore17HTMLSelectElement9namedItemERKN3WTF10AtomStringE(const NKWebKit::WebCoreAbi::Element* self, const NKWebKit::WtfAbi::AtomString* name);

}
