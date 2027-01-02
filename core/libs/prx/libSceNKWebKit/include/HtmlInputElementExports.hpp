#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/DocumentAbi.hpp"
#include "prx/libSceNKWebKit/src/WebCoreTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfVector.hpp"

extern "C" {

NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore16HTMLInputElement3altEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore16HTMLInputElement12defaultValueEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore16HTMLInputElement8multipleEv(const NKWebKit::WebCoreAbi::Element* self);
unsigned APS5_VABI _ZNK7WebCore16HTMLInputElement4sizeEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::Vector<WebCore::Color> APS5_VABI _ZNK7WebCore16HTMLInputElement15suggestedColorsEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore16HTMLInputElement6isTextEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore16HTMLInputElement11isTextFieldEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore16HTMLInputElement12isEmailFieldEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore16HTMLInputElement12isFileUploadEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore16HTMLInputElement13isNumberFieldEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore16HTMLInputElement15isPasswordFieldEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore16HTMLInputElement13isSearchFieldEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore16HTMLInputElement16isTelephoneFieldEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore16HTMLInputElement10isURLFieldEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore16HTMLInputElement11isDateFieldEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore16HTMLInputElement20isDateTimeLocalFieldEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore16HTMLInputElement12isMonthFieldEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore16HTMLInputElement11isTimeFieldEv(const NKWebKit::WebCoreAbi::Element* self);
bool APS5_VABI _ZNK7WebCore16HTMLInputElement11isWeekFieldEv(const NKWebKit::WebCoreAbi::Element* self);

}
