#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/include/TreeWalkerExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"
#include "prx/libSceNKWebKit/src/DocumentAbi.hpp"

#include <cstddef>

namespace NKWebKit::WebCoreAbi {

struct RegistrableDomain {
    WtfAbi::String domain;
};

struct ExceptionOrVoid {
    DomException exception{};
    bool hasValue{true};

    ExceptionOrVoid() = default;
    explicit ExceptionOrVoid(DomException error) : exception(error), hasValue(false) {}
    ExceptionOrVoid(const ExceptionOrVoid&) = delete;
    ExceptionOrVoid& operator=(const ExceptionOrVoid&) = delete;
    ~ExceptionOrVoid() { WtfAbi::Release(exception.message); }
};

static_assert(sizeof(RegistrableDomain) == 8);
static_assert(sizeof(ExceptionOrVoid) == 24);
static_assert(offsetof(ExceptionOrVoid, hasValue) == 16);

}

extern "C" {

NKWebKit::WebCoreAbi::Document* APS5_VABI _ZNK7WebCore8Document11topDocumentEv(const NKWebKit::WebCoreAbi::Document* self);
void APS5_VABI _ZN7WebCore8Document23setAsRunningUserScriptsEv(NKWebKit::WebCoreAbi::Document* self);
bool APS5_VABI _ZNK7WebCore8Document20isRunningUserScriptsEv(const NKWebKit::WebCoreAbi::Document* self);
void APS5_VABI _ZN7WebCore8Document24setShouldCreateRenderersEb(NKWebKit::WebCoreAbi::Document* self, bool shouldCreateRenderers);
void APS5_VABI _ZN7WebCore8Document25startTrackingStyleRecalcsEv(NKWebKit::WebCoreAbi::Document* self);
unsigned APS5_VABI _ZNK7WebCore8Document16styleRecalcCountEv(const NKWebKit::WebCoreAbi::Document* self);
void APS5_VABI _ZN7WebCore8Document28setNeedsDOMWindowResizeEventEv(NKWebKit::WebCoreAbi::Document* self);
unsigned APS5_VABI _ZNK7WebCore8Document22wheelEventHandlerCountEv(const NKWebKit::WebCoreAbi::Document* self);
WebCore::ViewportArguments613 APS5_VABI _ZNK7WebCore8Document17viewportArgumentsEv(const NKWebKit::WebCoreAbi::Document* self);
bool APS5_VABI _ZN7WebCore8Document56hasRequestedPageSpecificStorageAccessWithUserInteractionERKNS_17RegistrableDomainE(NKWebKit::WebCoreAbi::Document* self, const NKWebKit::WebCoreAbi::RegistrableDomain* domain);
void APS5_VABI _ZN7WebCore8Document59setHasRequestedPageSpecificStorageAccessWithUserInteractionERKNS_17RegistrableDomainE(NKWebKit::WebCoreAbi::Document* self, const NKWebKit::WebCoreAbi::RegistrableDomain* domain);

void APS5_VABI _ZN7WebCore8Document16setXMLStandaloneEb(NKWebKit::WebCoreAbi::Document* self, bool isStandalone);
NKWebKit::WebCoreAbi::ExceptionOrVoid APS5_VABI _ZN7WebCore8Document13setXMLVersionERKN3WTF6StringE(NKWebKit::WebCoreAbi::Document* self, const NKWebKit::WtfAbi::String* version);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore8Document11contentTypeEv(const NKWebKit::WebCoreAbi::Document* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore8Document10designModeEv(const NKWebKit::WebCoreAbi::Document* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore8Document12lastModifiedEv(const NKWebKit::WebCoreAbi::Document* self);
void APS5_VABI _ZN7WebCore8Document10setCharsetERKN3WTF6StringE(NKWebKit::WebCoreAbi::Document* self, const NKWebKit::WtfAbi::String* charset);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore8Document28characterSetWithUTF8FallbackEv(const NKWebKit::WebCoreAbi::Document* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore8Document31defaultCharsetForLegacyBindingsEv(const NKWebKit::WebCoreAbi::Document* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore8Document31displayStringModifiedByEncodingERKN3WTF6StringE(const NKWebKit::WebCoreAbi::Document* self, const NKWebKit::WtfAbi::String* string);

NKWebKit::WebCoreAbi::Element* APS5_VABI _ZN7WebCore8Document13activeElementEv(NKWebKit::WebCoreAbi::Document* self);
const NKWebKit::WtfAbi::AtomString* APS5_VABI _ZNK7WebCore8Document3dirEv(const NKWebKit::WebCoreAbi::Document* self);
const NKWebKit::WtfAbi::AtomString* APS5_VABI _ZNK7WebCore8Document7bgColorEv(const NKWebKit::WebCoreAbi::Document* self);
const NKWebKit::WtfAbi::AtomString* APS5_VABI _ZNK7WebCore8Document7fgColorEv(const NKWebKit::WebCoreAbi::Document* self);
const NKWebKit::WtfAbi::AtomString* APS5_VABI _ZNK7WebCore8Document10alinkColorEv(const NKWebKit::WebCoreAbi::Document* self);
const NKWebKit::WtfAbi::AtomString* APS5_VABI _ZNK7WebCore8Document10vlinkColorEv(const NKWebKit::WebCoreAbi::Document* self);
const NKWebKit::WtfAbi::AtomString* APS5_VABI _ZNK7WebCore8Document20linkColorForBindingsEv(const NKWebKit::WebCoreAbi::Document* self);
void APS5_VABI _ZN7WebCore8Document6setDirERKN3WTF10AtomStringE(NKWebKit::WebCoreAbi::Document* self, const NKWebKit::WtfAbi::AtomString* value);
void APS5_VABI _ZN7WebCore8Document10setBgColorERKN3WTF6StringE(NKWebKit::WebCoreAbi::Document* self, const NKWebKit::WtfAbi::String* value);
void APS5_VABI _ZN7WebCore8Document10setFgColorERKN3WTF6StringE(NKWebKit::WebCoreAbi::Document* self, const NKWebKit::WtfAbi::String* value);
void APS5_VABI _ZN7WebCore8Document13setAlinkColorERKN3WTF6StringE(NKWebKit::WebCoreAbi::Document* self, const NKWebKit::WtfAbi::String* value);
void APS5_VABI _ZN7WebCore8Document13setVlinkColorERKN3WTF6StringE(NKWebKit::WebCoreAbi::Document* self, const NKWebKit::WtfAbi::String* value);
void APS5_VABI _ZN7WebCore8Document23setLinkColorForBindingsERKN3WTF6StringE(NKWebKit::WebCoreAbi::Document* self, const NKWebKit::WtfAbi::String* value);

}
