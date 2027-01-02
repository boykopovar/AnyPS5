#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/DocumentAbi.hpp"
#include "prx/libSceNKWebKit/src/DomTree.hpp"

extern "C" {

NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore15HTMLFormElement6actionEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore15HTMLFormElement6methodEv(const NKWebKit::WebCoreAbi::Element* self);
const NKWebKit::WtfAbi::AtomString* APS5_VABI _ZNK7WebCore15HTMLFormElement12autocompleteEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore22HTMLFormControlElement10formActionEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore22HTMLFormControlElement11formEnctypeEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore22HTMLFormControlElement10formMethodEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore22HTMLFormControlElement12autocompleteEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore22HTMLFormControlElement12willValidateEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore26HTMLTextFormControlElement26isInnerTextElementEditableEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore19HTMLTextAreaElement12defaultValueEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::Dom::Ref<NKWebKit::WebCoreAbi::Element> APS5_VABI _ZNK7WebCore16HTMLLabelElement7controlEv(const NKWebKit::WebCoreAbi::Element* self);

}
