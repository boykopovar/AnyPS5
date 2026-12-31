#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/HtmlElementAbi.hpp"

extern "C" {

unsigned APS5_VABI _ZNK7WebCore15HTMLFormElement6lengthEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WebCoreAbi::Element* APS5_VABI _ZNK7WebCore16HTMLLabelElement4formEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WebCoreAbi::Element* APS5_VABI _ZNK7WebCore17HTMLLegendElement4formEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore16HTMLInputElement18shouldAutocompleteEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WebCoreAbi::AutofillData APS5_VABI _ZNK7WebCore22HTMLFormControlElement12autofillDataEv(const NKWebKit::WebCoreAbi::Element* self);

}
