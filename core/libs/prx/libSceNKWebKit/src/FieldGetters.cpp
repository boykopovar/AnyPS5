#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/FieldGettersExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include "prx/libSceNKWebKit/src/InspectorCallStackAbi.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace {

bool IsBuiltAgainstWebKit616() {
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616;
}

void UpdateBehaviorRestrictions(void* self, std::uint32_t mask, bool add, const char* function) {
    if (!self) throw std::invalid_argument(std::string(function) + ": null object");
    const auto address = reinterpret_cast<std::uintptr_t>(self);
    constexpr std::size_t offset = 0x38;
    if (address > std::numeric_limits<std::uintptr_t>::max() - offset)
        throw std::invalid_argument(std::string(function) + ": invalid address");
    auto* const field = reinterpret_cast<std::uint32_t*>(address + offset);
    std::uint32_t value = 0;
    if (!GuestCopyIn_nid_no_patch(&value, field, sizeof(value)))
        throw std::invalid_argument(std::string(function) + ": unreadable object");
    const GuestArena::HostWrite guard(field, sizeof(value));
    if (!guard.Open() || !GuestWritable_nid_no_patch(field, sizeof(value)))
        throw std::invalid_argument(std::string(function) + ": unwritable object");
    value = add ? (value | mask) : (value & ~mask);
    if (!GuestCopyOut_nid_no_patch(field, &value, sizeof(value)))
        throw std::invalid_argument(std::string(function) + ": unwritable object");
}

}  // namespace

extern "C" {

void* APS5_VABI _ZN7WebCore17JSDOMGlobalObject24builtinInternalFunctionsEv(const void* self) {
    return const_cast<char*>(static_cast<const char*>(self)) + 0x940;
}

void* APS5_VABI _ZN7WebCore17JSDOMGlobalObject6gcLockEv(const void* self) {
    return const_cast<char*>(static_cast<const char*>(self)) + 0x931;
}

void* APS5_VABI _ZNK3JSC17DebuggerCallFrame8positionEv(const void* self) {
    return const_cast<char*>(static_cast<const char*>(self)) + 0x18;
}











void* APS5_VABI _ZNK7WebCore18TextureMapperLayer8childrenEv(const void* self) {
    return const_cast<char*>(static_cast<const char*>(self)) + 0x10;
}

void* APS5_VABI _ZNK7WebCore19BlurFilterOperation12stdDeviationEv(const void* self) {
    return const_cast<char*>(static_cast<const char*>(self)) + 0x10;
}






void* APS5_VABI _ZNK7WebCore24CoordinatedGraphicsLayer16compositionLayerEv(const void* self) {
    return const_cast<char*>(static_cast<const char*>(self)) + 0x838;
}

void* APS5_VABI _ZNK7WebCore25DropShadowFilterOperation5colorEv(const void* self) {
    return const_cast<char*>(static_cast<const char*>(self)) + 0x20;
}

void* APS5_VABI _ZNK7WebCore26ISOProtectionSchemeInfoBox17originalFormatBoxEv(const void* self) {
    return const_cast<char*>(static_cast<const char*>(self)) + 0x28;
}

void* APS5_VABI _ZNK7WebCore6Path2D4pathEv(const void* self) {
    return const_cast<char*>(static_cast<const char*>(self)) + 0x8;
}

void* APS5_VABI _ZNK9Inspector14ConsoleMessage3urlEv(const void* self) {
    return const_cast<char*>(static_cast<const char*>(self)) + 0x30;
}

void* APS5_VABI _ZNK9Inspector14ConsoleMessage7messageEv(const void* self) {
    return const_cast<char*>(static_cast<const char*>(self)) + 0x8;
}

void* APS5_VABI _ZNK9Inspector14ConsoleMessage9argumentsEv(const void* self) {
    return const_cast<char*>(static_cast<const char*>(self)) + 0x10;
}

void* APS5_VABI _ZNK9Inspector15ScriptCallFrame9sourceURLEv(const void* self) {
    return const_cast<char*>(static_cast<const char*>(self)) + 0x8;
}

void* APS5_VABI _ZNK9Inspector18InjectedScriptBase20injectedScriptObjectEv(const void* self) {
    if (!IsBuiltAgainstWebKit616()) return const_cast<char*>(static_cast<const char*>(self)) + 0x10;
    void* const* slot = *reinterpret_cast<void* const* const*>(static_cast<const char*>(self) + 0x18);
    return slot ? *slot : nullptr;
}

void* APS5_VABI _ZNK9Inspector18InjectedScriptBase4nameEv(const void* self) {
    return const_cast<char*>(static_cast<const char*>(self)) + 0x8;
}















std::uint64_t APS5_VABI _ZN3JSC4Heap20edenActivityCallbackEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x2c8);
}

std::uint64_t APS5_VABI _ZN3JSC4Heap20fullActivityCallbackEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x2c0);
}

std::uint64_t APS5_VABI _ZN3JSC4Heap7sweeperEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x2d0);
}


std::uint64_t APS5_VABI _ZN7WebCore11CachedFrame23cachedFramePlatformDataEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x48);
}


std::uint64_t APS5_VABI _ZN7WebCore14JSVoidCallback12callbackDataEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZN7WebCore16JSStringCallback12callbackDataEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZN7WebCore17JSDOMGlobalObject5worldEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x928);
}

std::uint64_t APS5_VABI _ZN7WebCore21BlobDataFileReference4sizeEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x20);
}

std::uint64_t APS5_VABI _ZN7WebCore4Page19userContentProviderEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x308);
}

std::uint64_t APS5_VABI _ZN7bmalloc15IsoHeapImplBase14freeableMemoryEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x28);
}

std::uint64_t APS5_VABI _ZN7bmalloc15IsoHeapImplBase9footprintEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x20);
}

std::uint64_t APS5_VABI _ZN9Inspector19InspectorAuditAgent21injectedScriptManagerEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x20);
}

std::uint64_t APS5_VABI _ZN9Inspector21InjectedScriptManager18injectedScriptHostEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x20);
}

std::uint64_t APS5_VABI _ZN9Inspector21InspectorRuntimeAgent21injectedScriptManagerEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK3JSC13RuntimeMethod6methodEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x30);
}

std::uint64_t APS5_VABI _ZNK3JSC14ProtoCallFrame6calleeEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x8);
}

std::uint64_t APS5_VABI _ZNK3JSC14ProtoCallFrame9thisValueEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK3JSC18PropertyDescriptor6getterEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x8);
}

std::uint64_t APS5_VABI _ZNK3JSC18PropertyDescriptor6setterEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x10);
}

std::uint64_t APS5_VABI _ZNK3JSC8Bindings13RuntimeObject19getInternalInstanceEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x10);
}


std::uint64_t APS5_VABI _ZNK7WebCore10JSDocument7wrappedEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}


std::uint64_t APS5_VABI _ZNK7WebCore10ScrollView15fixedLayoutSizeEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0xd8);
}

std::uint64_t APS5_VABI _ZNK7WebCore11FrameLoader17networkingContextEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x140);
}

std::uint64_t APS5_VABI _ZNK7WebCore11JSDOMMatrix7wrappedEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK7WebCore11MediaPlayer13playerPrivateEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x50);
}

std::uint64_t APS5_VABI _ZNK7WebCore11MediaPlayer6clientEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK7WebCore13ImageDocument12imageElementEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x9f0);
}

std::uint64_t APS5_VABI _ZNK7WebCore13JSHTMLElement7wrappedEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK7WebCore14JSVoidCallback22scriptExecutionContextEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x8);
}

std::uint64_t APS5_VABI _ZNK7WebCore14JSWebAnimation7wrappedEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK7WebCore15JSDOMWindowBase5proxyEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x938);
}

std::uint64_t APS5_VABI _ZNK7WebCore15JSDOMWindowBase7wrappedEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0xeb8);
}

std::uint64_t APS5_VABI _ZNK7WebCore15JSSVGSVGElement7wrappedEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK7WebCore16HTMLMediaElement5errorEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x320);
}

std::uint64_t APS5_VABI _ZNK7WebCore16JSStringCallback22scriptExecutionContextEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x8);
}

std::uint64_t APS5_VABI _ZNK7WebCore17JSHTMLLinkElement7wrappedEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK7WebCore17RenderTextControl22textFormControlElementEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x10);
}

std::uint64_t APS5_VABI _ZNK7WebCore18JSHTMLImageElement7wrappedEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK7WebCore18JSHTMLInputElement7wrappedEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK7WebCore18JSHTMLMediaElement7wrappedEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK7WebCore18JSHTMLVideoElement7wrappedEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK7WebCore19JSHTMLSelectElement7wrappedEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}


std::uint64_t APS5_VABI _ZNK7WebCore21JSRemoteDOMWindowBase7wrappedEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0xeb0);
}

std::uint64_t APS5_VABI _ZNK7WebCore21JSTextTrackCueGeneric7wrappedEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK7WebCore21PageOverlayController20viewOverlayRootLayerEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK7WebCore21PageOverlayController24documentOverlayRootLayerEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x10);
}

std::uint64_t APS5_VABI _ZNK7WebCore23ApplicationCacheStorage11maximumSizeEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x20);
}

std::uint64_t APS5_VABI _ZNK7WebCore23ISOSchemeInformationBox18schemeSpecificDataEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x28);
}

std::uint64_t APS5_VABI _ZNK7WebCore24CoordinatedGraphicsLayer13platformLayerEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x838);
}

std::uint64_t APS5_VABI _ZNK7WebCore24CoordinatedGraphicsLayer14primaryLayerIDEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x220);
}

std::uint64_t APS5_VABI _ZNK7WebCore24CoordinatedGraphicsLayer2idEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x220);
}

std::uint64_t APS5_VABI _ZNK7WebCore25DropShadowFilterOperation8locationEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x10);
}

std::uint64_t APS5_VABI _ZNK7WebCore26ISOProtectionSchemeInfoBox13schemeTypeBoxEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x58);
}

std::uint64_t APS5_VABI _ZNK7WebCore26ISOProtectionSchemeInfoBox20schemeInformationBoxEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x60);
}

std::uint64_t APS5_VABI _ZNK7WebCore4Page9sessionIDEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x340);
}

std::uint64_t APS5_VABI _ZNK7WebCore6Cursor14platformCursorEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK7WebCore6JSFile7wrappedEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK7WebCore6JSNode7wrappedEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK7WebCore6Widget14platformWidgetEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x28);
}

std::uint64_t APS5_VABI _ZNK7WebCore9JSDOMRect7wrappedEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK7WebCore9JSElement7wrappedEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK9Inspector15RemoteInspector6clientEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x48);
}

std::uint64_t APS5_VABI _ZNK9Inspector18InjectedScriptBase12globalObjectEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + (IsBuiltAgainstWebKit616() ? 0x10 : 0x18));
}

std::uint64_t APS5_VABI _ZNK9Inspector18InjectedScriptBase20inspectorEnvironmentEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x20);
}

std::uint64_t APS5_VABI _ZNK9Inspector21InjectedScriptManager20inspectorEnvironmentEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint64_t APS5_VABI _ZNK9Inspector22InspectorDebuggerAgent21injectedScriptManagerEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x40);
}



std::uint32_t APS5_VABI _ZN7WebCore18TextureMapperLayer2idEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x2b0);
}

std::uint32_t APS5_VABI _ZNK3JSC14ProtoCallFrame26argumentCountIncludingThisEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x10);
}



std::uint32_t APS5_VABI _ZNK7WebCore11BitmapImage21decodeCountForTestingEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x68);
}

std::uint32_t APS5_VABI _ZNK7WebCore12GridPosition12spanPositionEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x4);
}

std::uint32_t APS5_VABI _ZNK7WebCore12GridPosition15integerPositionEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x4);
}

std::uint32_t APS5_VABI _ZNK7WebCore14StaticNodeList6lengthEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x24);
}

std::uint32_t APS5_VABI _ZNK7WebCore16DocumentTimeline48numberOfAnimationTimelineInvalidationsForTestingEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0xa0);
}

std::uint32_t APS5_VABI _ZNK7WebCore16HTMLMediaElement12networkStateEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x2e4);
}

std::uint32_t APS5_VABI _ZNK7WebCore16ISOSchemeTypeBox10schemeTypeEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x30);
}

std::uint32_t APS5_VABI _ZNK7WebCore16ISOSchemeTypeBox13schemeVersionEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x34);
}


std::uint32_t APS5_VABI _ZNK7WebCore19MediaElementSession20behaviorRestrictionsEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x38);
}

void APS5_VABI _ZN7WebCore19MediaElementSession22addBehaviorRestrictionEj(void* self, std::uint32_t restrictions) {
    constexpr std::uint32_t overrideUserGestureForMainContent = 1u << 12;
    if (restrictions & overrideUserGestureForMainContent) NotImplemented_nid_no_patch(__func__);
    UpdateBehaviorRestrictions(self, restrictions, true, __func__);
}

void APS5_VABI _ZN7WebCore19MediaElementSession25removeBehaviorRestrictionEj(void* self, std::uint32_t restriction) {
    constexpr std::uint32_t requireUserGestureToControlControlsManager = 1u << 13;
    if (restriction & requireUserGestureToControlControlsManager) NotImplemented_nid_no_patch(__func__);
    UpdateBehaviorRestrictions(self, restriction, false, __func__);
}

std::uint32_t APS5_VABI _ZNK7WebCore20ISOOriginalFormatBox10dataFormatEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x28);
}

std::uint32_t APS5_VABI _ZNK7WebCore22DefaultFilterOperation15representedTypeEv(const void* self) {
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616) return *(static_cast<const std::uint8_t*>(self) + 0x0D);
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x10);
}

std::uint32_t APS5_VABI _ZNK7WebCore25DropShadowFilterOperation12stdDeviationEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x18);
}

std::uint32_t APS5_VABI _ZNK7WebCore25DropShadowFilterOperation1xEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x10);
}

std::uint32_t APS5_VABI _ZNK7WebCore25DropShadowFilterOperation1yEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x14);
}

std::uint32_t APS5_VABI _ZNK7WebCore4Page20renderingUpdateCountEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x348);
}

std::uint32_t APS5_VABI _ZNK7bmalloc11IsoTLSEntry4sizeEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x14);
}

std::uint32_t APS5_VABI _ZNK7bmalloc11IsoTLSEntry6offsetEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x10);
}

std::uint32_t APS5_VABI _ZNK9Inspector14ConsoleMessage4lineEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x40);
}

std::uint32_t APS5_VABI _ZNK9Inspector14ConsoleMessage6columnEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x44);
}

std::uint32_t APS5_VABI _ZNK9Inspector14FrontendRouter13frontendCountEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x14);
}

std::uint32_t APS5_VABI _ZNK9Inspector15ScriptArguments13argumentCountEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x1c);
}

std::uint32_t APS5_VABI _ZNK9Inspector15ScriptCallFrame10lineNumberEv(const void* self) {
    return NKWebKit::InspectorAbi::WithScriptCallFrameLayout([self]<typename Frame>(std::type_identity<Frame>) { return static_cast<const Frame*>(self)->lineNumber; });
}

std::uint32_t APS5_VABI _ZNK9Inspector15ScriptCallFrame12columnNumberEv(const void* self) {
    return NKWebKit::InspectorAbi::WithScriptCallFrameLayout([self]<typename Frame>(std::type_identity<Frame>) { return static_cast<const Frame*>(self)->column; });
}

std::uint32_t APS5_VABI _ZNK9Inspector15ScriptCallFrame8sourceIDEv(const void* self) {
    return NKWebKit::InspectorAbi::WithScriptCallFrameLayout([self]<typename Frame>(std::type_identity<Frame>) { return static_cast<std::uint32_t>(static_cast<const Frame*>(self)->sourceID); });
}

std::uint32_t APS5_VABI _ZNK9Inspector15ScriptCallStack4sizeEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x14);
}

std::uint32_t APS5_VABI _ZNK9Inspector24RemoteControllableTarget16targetIdentifierEv(const void* self) {
    return *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(self) + 0x8);
}


std::uint64_t APS5_VABI _ZNK7WebCore10ScrollView12contentsSizeEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0xe0);
}

std::uint64_t APS5_VABI WKAXObjectFrame(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x10);
}

std::uint64_t APS5_VABI WKBundlePageGetMainFrame(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x38);
}

std::uint64_t APS5_VABI WKNotificationGetSecurityOrigin(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0x48);
}

std::uint64_t APS5_VABI _ZThn64_NK7WebCore10ScrollView12contentsSizeEv(const void* self) {
    return *reinterpret_cast<const std::uint64_t*>(static_cast<const char*>(self) + 0xa0);
}
}
