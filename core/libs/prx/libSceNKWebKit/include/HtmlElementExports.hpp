#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/include/DocumentStateExports.hpp"
#include "prx/libSceNKWebKit/src/HtmlElementAbi.hpp"

extern "C" {

NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore11HTMLElement5titleEv(const NKWebKit::WebCoreAbi::Element* self);
const NKWebKit::WtfAbi::AtomString* APS5_VABI _ZNK7WebCore11HTMLElement3dirEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore11HTMLElement9translateEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore11HTMLElement10spellcheckEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore11HTMLElement15contentEditableEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WebCoreAbi::InputMode APS5_VABI _ZNK7WebCore11HTMLElement18canonicalInputModeEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WebCoreAbi::EnterKeyHint APS5_VABI _ZNK7WebCore11HTMLElement21canonicalEnterKeyHintEv(const NKWebKit::WebCoreAbi::Element* self);
void APS5_VABI _ZN7WebCore11HTMLElement6setDirERKN3WTF10AtomStringE(NKWebKit::WebCoreAbi::Element* self, const NKWebKit::WtfAbi::AtomString* value);
void APS5_VABI _ZN7WebCore11HTMLElement12setTranslateEb(NKWebKit::WebCoreAbi::Element* self, bool isTranslated);
void APS5_VABI _ZN7WebCore11HTMLElement13setSpellcheckEb(NKWebKit::WebCoreAbi::Element* self, bool isChecked);
void APS5_VABI _ZN7WebCore11HTMLElement12setDraggableEb(NKWebKit::WebCoreAbi::Element* self, bool isDraggable);
NKWebKit::WebCoreAbi::ExceptionOrVoid APS5_VABI _ZN7WebCore11HTMLElement18setContentEditableERKN3WTF6StringE(NKWebKit::WebCoreAbi::Element* self, const NKWebKit::WtfAbi::String* state);
NKWebKit::WebCoreAbi::Element* APS5_VABI _ZNK7WebCore11HTMLElement4formEv(const NKWebKit::WebCoreAbi::Element* self);

}
