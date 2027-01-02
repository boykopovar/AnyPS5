#pragma once

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/NodeAbi.hpp"
#include "prx/libSceNKWebKit/src/PointerSet.hpp"
#include "prx/libSceNKWebKit/src/SecurityOriginAbi.hpp"
#include "prx/libSceNKWebKit/src/WeakPointerSet.hpp"
#include "prx/libSceNKWebKit/src/WebCoreTypes.hpp"
#include "prx/libSceNKWebKit/src/WebKitLayouts.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

namespace NKWebKit::WebCoreAbi {

struct LiveRange;

struct SecurityOriginPolicy {
    std::uint32_t refCount;
    SecurityOrigin* securityOrigin;
};

struct CrossOriginPolicy {
    std::uint8_t value;
    WtfAbi::String reportingEndpoint;
    std::uint8_t reportOnlyValue;
    WtfAbi::String reportOnlyReportingEndpoint;
};

struct ScriptExecutionContextIdentifier {
    std::uint64_t object;
    std::uint64_t processIdentifier;
};

struct OwnedUrl : WtfAbi::URL {
    OwnedUrl() : URL{} {}
    explicit OwnedUrl(WtfAbi::URL adopted) : URL(adopted) {}
    OwnedUrl(const OwnedUrl& other) : URL(other) { if (impl) impl->refCount += 2; }
    OwnedUrl(OwnedUrl&& other) noexcept : URL(std::exchange(static_cast<URL&>(other), URL{})) {}
    OwnedUrl& operator=(OwnedUrl other) noexcept { std::swap(static_cast<URL&>(*this), static_cast<URL&>(other)); return *this; }
    ~OwnedUrl() { WtfAbi::Release(impl); }
};

struct ListHashSet {
    void* table{};
    void* head{};
    void* tail{};
};

struct PointerVector {
    void* buffer{};
    std::uint32_t capacity{};
    std::uint32_t size{};
};

struct OptionalPointerVector {
    PointerVector value{};
    bool hasValue{};
};

struct OptionalTime {
    double value{};
    bool hasValue{};
};

struct OptionalReferrerPolicy {
    std::uint8_t value{};
    bool hasValue{};
};

struct WeakNodeDeque {
    std::size_t start{};
    std::size_t end{};
    PointerVector buffer{};
};

struct DirectionalString {
    WtfAbi::String string{};
    std::uint8_t direction{};
};

struct Settings;

struct Timer {
    const void* vtable{};
    double unalignedNextFireTime{};
    double repeatInterval{};
    void* heapItem{};
    void* thread{};
    void* function{};
};

struct DocumentEventTiming {
    double domLoading{};
    double domInteractive{};
    double domContentLoadedEventStart{};
    double domContentLoadedEventEnd{};
    double domComplete{};
};

struct OrientationNotifier {
    PointerVector observers{};
    std::int32_t orientation{};
};

struct SvgResourcesCache {
    void* cache{};
};

struct SvgDocumentExtensions {
    Document* document{};
    WeakPointerSet timeContainers{};
    WeakPointerSet svgFontFaceElements{};
    void* resources{};
    void* pendingResources{};
    void* pendingResourcesForRemoval{};
    SvgResourcesCache* resourcesCache{};
    PointerVector rebuildElements{};
    WeakPointerSet useElementsWithPendingShadowTreeUpdate{};
    bool areAnimationsPaused{true};
};

struct StringCallback;

struct StringCallbackVtable {
    void (APS5_VABI* contextDestroyed)(StringCallback* self);
    void (APS5_VABI* completeDestructor)(StringCallback* self);
    void (APS5_VABI* deletingDestructor)(StringCallback* self);
};

struct StringCallback {
    const StringCallbackVtable* vtable;
    void* scriptExecutionContext;
    std::uint32_t refCount;
};

enum class XmlStandalone : std::uint8_t { Unspecified, Standalone, NotStandalone };
enum class DesignMode : std::int32_t { Off, On, Inherit };
enum class CompatibilityMode : std::uint8_t { NoQuirks = 1, Quirks = 2, LimitedQuirks = 4 };

constexpr std::uint16_t DocumentClassHTML = 1u << 0;
constexpr std::uint16_t DocumentClassXHTML = 1u << 1;
constexpr std::uint16_t DocumentClassSVG = 1u << 5;
constexpr std::uint16_t DocumentClassText = 1u << 6;
constexpr std::int32_t NoReasonForSuspension = -1;
constexpr std::int32_t ReadyStateLoading = 0;
constexpr std::int32_t ReadyStateComplete = 2;

constexpr WebCore::Color InlineColor(std::uint8_t red, std::uint8_t green, std::uint8_t blue) {
    constexpr std::uint64_t ValidFlag = std::uint64_t{1} << 50;
    constexpr std::uint64_t ColorSpaceSRGB = std::uint64_t{17} << 56;
    return {ColorSpaceSRGB | ValidFlag | std::uint64_t{red} << 24 | std::uint64_t{green} << 16 | std::uint64_t{blue} << 8 | 0xff};
}

struct ScriptExecutionContext {
    const void* vtable{};
    SecurityOriginPolicy* securityOriginPolicy{};
    void* contentSecurityPolicy{};
    CrossOriginPolicy crossOriginEmbedderPolicy{};
    std::int32_t creationSandboxFlags{};
    std::int32_t sandboxFlags{};
    std::uint32_t mixedContentTypes{};
    bool haveInitializedSecurityOrigin{};
    bool geolocationAccessed{};
    bool secureCookiesAccessed{};
    bool isStrictMixedContentMode{};
    bool usedLegacyTLS{};
    WeakNode weakPtrFactory{};
    void* messagePorts{};
    void* destructionObservers{};
    void* activeDOMObjects{};
    void* timeouts{};
    void* pendingExceptions{};
    void* rejectedPromiseTracker{};
    std::int32_t reasonForSuspendingActiveDOMObjects{NoReasonForSuspension};
    void* publicURLManager{};
    void* databaseContext{};
    std::int32_t circularSequentialID{};
    std::int32_t timerNestingLevel{};
    bool activeDOMObjectsAreSuspended{};
    bool activeDOMObjectsAreStopped{};
    bool inDispatchErrorEvent{};
    bool activeDOMObjectAdditionForbidden{};
    bool willprocessMessageWithMessagePortsSoon{};
    WtfAbi::String domainForCachePartition{};
    ScriptExecutionContextIdentifier identifier{};
};

struct DocumentMembers {
    TreeScope scope{};
    ScriptExecutionContext context{};
    const void* fontSelectorClientVtable{};
    const void* frameDestructionObserverVtable{};
    WeakNode frame{};
    void* supplements{};
    const void* loggerObserverVtable{};
    const void* canvasObserverVtable{};
    Settings* settings{};
    void* quirks{};
    void* domWindow{};
    WeakNode contextDocument{};
    void* cachedResourceLoader{};
    void* parser{};
    std::uint32_t parserYieldTokenCount{};
    OwnedUrl url{};
    OwnedUrl baseURL{};
    OwnedUrl baseURLOverride{};
    OwnedUrl baseElementURL{};
    OwnedUrl cookieURL{};
    OwnedUrl firstPartyForCookies{};
    OwnedUrl siteForCookies{};
    WtfAbi::String documentURI{};
    WtfAbi::String baseTarget{};
    WtfAbi::String overriddenMIMEType{};
    void* implementation{};
    Node* focusNavigationStartingNode{};
    WeakNodeDeque autofocusCandidates{};
    Element* focusedElement{};
    Element* hoveredElement{};
    Element* activeElement{};
    Element* documentElement{};
    void* userActionElements{};
    std::uint64_t domTreeVersion{};
    WtfAbi::String uniqueIdentifier{};
    void* nodeIterators{};
    WtfAbi::PointerSet<LiveRange> ranges{};
    void* styleScope{};
    void* extensionStyleSheets{};
    void* styleSheetList{};
    void* formController{};
    WebCore::Color cachedThemeColor{};
    OptionalPointerVector metaThemeColorElements{};
    WeakNode activeThemeColorMetaElement{};
    WebCore::Color applicationManifestThemeColor{};
    WebCore::Color textColor{InlineColor(0, 0, 0)};
    WebCore::Color linkColor{InlineColor(0, 0, 238)};
    WebCore::Color visitedLinkColor{InlineColor(85, 26, 139)};
    WebCore::Color activeLinkColor{InlineColor(255, 0, 0)};
    void* visitedLinkState{};
    DirectionalString title{};
    DirectionalString rawTitle{};
    Element* titleElement{};
    void* axObjectCache{};
    void* markers{};
    Timer styleRecalcTimer{};
    void* pendingRenderTreeTextUpdate{};
    Element* cssTarget{};
    void* lazyLoadImageObserver{};
    void* pendingStateObject{};
    void* scriptRunner{};
    void* moduleLoader{};
    PointerVector currentScriptStack{};
    WtfAbi::String xmlEncoding{};
    WtfAbi::String xmlVersion{};
    XmlStandalone xmlStandalone{};
    bool hasXMLDeclaration{};
    WtfAbi::String contentLanguage{};
    void* decoder{};
    void* listsInvalidatedAtDocument{};
    void* collectionsInvalidatedAtDocument{};
    std::uint32_t nodeListAndCollectionCounts[8]{};
    void* xpathEvaluator{};
    SvgDocumentExtensions* svgExtensions{};
    WeakPointerSet canvasesNeedingDisplayPreparation{};
    void* cssCanvasElements{};
    WeakPointerSet documentSuspensionCallbackElements{};
    WeakPointerSet mediaElements{};
    WeakPointerSet captionPreferencesChangedElements{};
    WeakNode mediaElementShowingTextTrack{};
    WeakNode mainArticleElement{};
    WeakPointerSet articleElements{};
    WeakPointerSet visibilityStateCallbackClients{};
    void* accessKeyCache{};
    void* constantPropertyMap{};
    void* selectorQueryCache{};
    std::uint16_t documentClasses{};
    void* renderView{};
    WeakPointerSet mediaCanStartListeners{};
    WeakPointerSet displayChangedObservers{};
    void* fullscreenManager{};
    WeakPointerSet dynamicMediaQueryDependentImages{};
    PointerVector intersectionObservers{};
    PointerVector intersectionObserversWithPendingNotifications{};
    Timer intersectionObserversInitialUpdateTimer{};
    void* intersectionObserverData{};
    PointerVector resizeObservers{};
    Timer loadEventDelayTimer{};
    WebCore::ViewportArguments613 viewportArguments{};
    std::uint8_t disabledAdaptations{};
    DocumentEventTiming eventTiming{};
    void* mediaQueryMatcher{};
    bool mayHaveRenderedSVGForeignObjects{};
    void* wheelEventTargets{};
    double lastHandledUserGestureTimestamp{};
    double userActivatedMediaFinishedPlayingTimestamp{};
    void* scriptedAnimationController{};
    void* idleCallbackController{};
    Timer pendingTasksTimer{};
    PointerVector pendingTasks{};
    void* highlightRegister{};
    Timer visualUpdatesSuppressionTimer{};
    Timer sharedObjectPoolClearTimer{};
    void* sharedObjectPool{};
    void* localeCache{};
    Document* templateDocument{};
    WeakNode templateDocumentHost{};
    void* documentFragmentForInnerOuterHTML{};
    void* fontSelector{};
    void* fontLoader{};
    WeakPointerSet audioProducers{};
    WeakNode activeSpeechRecognition{};
    ListHashSet inDocumentShadowRoots{};
    void* idbConnectionProxy{};
    Timer didAssociateFormControlsTimer{};
    Timer cookieCacheExpiryTimer{};
    void* socketProvider{};
    WtfAbi::String cachedDOMCookies{};
    OptionalTime overrideLastModified{};
    WeakPointerSet associatedFormControls{};
    std::uint32_t disabledFieldsetElementsCount{};
    std::uint32_t dataListElementCount{};
    std::uint32_t listenerTypes{};
    std::uint32_t referencingNodeCount{};
    std::int32_t loadEventDelayCount{};
    std::uint32_t lastStyleUpdateSizeForTesting{};
    std::uint32_t throwOnDynamicMarkupInsertionCount{};
    std::uint32_t ignoreOpensDuringUnloadCount{};
    std::uint32_t ignoreDestructiveWriteCount{};
    std::uint32_t activeParserCount{};
    std::uint32_t styleRecalcCount{};
    std::uint32_t writeRecursionDepth{};
    DesignMode designMode{DesignMode::Inherit};
    std::uint32_t mediaState{};
    bool userHasInteractedWithMediaElement{};
    std::int32_t backForwardCacheState{};
    OptionalReferrerPolicy referrerPolicy{};
    std::int32_t readyState{ReadyStateComplete};
    CrossOriginPolicy crossOriginOpenerPolicy{};
    std::uint8_t mutationObserverTypes{};
    bool activeParserWasAborted{};
    bool writeRecursionIsTooDeep{};
    bool wellFormed{};
    bool createRenderers{true};
    bool hasNodesWithNonFinalStyle{};
    bool hasNodesWithMissingStyle{};
    bool ignorePendingStylesheets{};
    bool hasElementUsingStyleBasedEditability{};
    bool focusNavigationStartingNodeIsRemoved{};
    bool printing{};
    bool paginatedForScreen{};
    CompatibilityMode compatibilityMode{CompatibilityMode::NoQuirks};
    bool compatibilityModeLocked{};
    bool processingLoadEvent{};
    bool loadEventFinished{};
    bool visuallyOrdered{};
    bool bParsing{};
    bool needsFullStyleRebuild{};
    bool inStyleRecalc{};
    bool inRenderTreeUpdate{};
    bool isResolvingTreeStyle{};
    bool gotoAnchorNeededAfterStylesheetsLoad{};
    bool isDNSPrefetchEnabled{};
    bool haveExplicitlyDisabledDNSPrefetch{};
    bool isSynthesized{};
    bool isNonRenderedPlaceholder{};
    bool isAutofocusProcessed{};
    bool sawElementsInKnownNamespaces{};
    bool isSrcdocDocument{};
    bool hasInjectedPlugInsScript{};
    bool renderTreeBeingDestroyed{};
    bool hasPreparedForDestruction{};
    bool hasStyleWithViewportUnits{};
    bool needsDOMWindowResizeEvent{};
    bool needsVisualViewportResizeEvent{};
    bool needsVisualViewportScrollEvent{};
    bool isTimerThrottlingEnabled{};
    bool isSuspended{};
    bool scheduledTasksAreSuspended{};
    bool visualUpdatesAllowed{true};
    bool areDeviceMotionAndOrientationUpdatesSuspended{};
    bool userDidInteractWithPage{};
    bool didEnqueueFirstContentfulPaint{};
    void* pendingScrollEventTargetList{};
    bool updateTitleTaskScheduled{};
    std::uint8_t latestFocusTrigger{};
    OrientationNotifier orientationNotifier{};
    void* logger{};
    StringCallback* consoleMessageListener{};
    void* timeline{};
    void* timelinesController{};
    void* eventLoop{};
    void* documentTaskGroup{};
    WtfAbi::String registrableDomainRequestedPageSpecificStorageAccessWithUserInteraction{};
    WtfAbi::String referrerOverride{};
    void* CSSRegisteredPropertySet{};
    std::uint32_t numberOfRejectedSyncXHRs{};
    bool hasEvaluatedUserAgentScripts{};
    bool isRunningUserScripts{};
    bool mayBeDetachedFromFrame{true};
    bool shouldPreventEnteringBackForwardCacheForTesting{};
    bool hasLoadedThirdPartyScript{};
    bool hasLoadedThirdPartyFrame{};
    bool hasVisuallyNonEmptyCustomContent{};
    bool visibilityHiddenDueToDismissal{};
    void* undoManager{};
    void* textManipulationController{};
    void* identifiedElementsMap{};
    void* editor{};
    void* selection{};
    WtfAbi::String fragmentDirective{};
    ListHashSet topLayerElements{};
    void* whitespaceCache{};
    void* modalContainerObserver{};
};

struct Document : ContainerNode, DocumentMembers {};

struct HTMLDocumentMembers {
    void* documentNamedItem{};
    void* windowNamedItem{};
};

struct HTMLDocument : Document, HTMLDocumentMembers {};

#define NKWEBKIT_CHECK_SECURITY_ORIGIN_POLICY(member, offset) static_assert(offsetof(SecurityOriginPolicy, member) == offset);
#define NKWEBKIT_CHECK_CROSS_ORIGIN_POLICY(member, offset) static_assert(offsetof(CrossOriginPolicy, member) == offset);
#define NKWEBKIT_CHECK_SCRIPT_EXECUTION_CONTEXT(member, offset) static_assert(offsetof(ScriptExecutionContext, member) == offset);
#define NKWEBKIT_CHECK_DOCUMENT_EVENT_TIMING(member, offset) static_assert(offsetof(DocumentEventTiming, member) == offset);
#define NKWEBKIT_CHECK_TIMER(member, offset) static_assert(offsetof(Timer, member) == offset);
#define NKWEBKIT_CHECK_ORIENTATION_NOTIFIER(member, offset) static_assert(offsetof(OrientationNotifier, member) == offset);
#define NKWEBKIT_CHECK_SVG_DOCUMENT_EXTENSIONS(member, offset) static_assert(offsetof(SvgDocumentExtensions, member) == offset);
#define NKWEBKIT_CHECK_STRING_CALLBACK(member, offset) static_assert(offsetof(StringCallback, member) == offset);
#define NKWEBKIT_CHECK_DOCUMENT(member, offset) static_assert(sizeof(ContainerNode) + offsetof(DocumentMembers, member) == offset);
#define NKWEBKIT_CHECK_HTML_DOCUMENT(member, offset) static_assert(sizeof(Document) + offsetof(HTMLDocumentMembers, member) == offset);

NKWEBKIT_SECURITY_ORIGIN_POLICY_LAYOUT(NKWEBKIT_CHECK_SECURITY_ORIGIN_POLICY)
NKWEBKIT_CROSS_ORIGIN_POLICY_LAYOUT(NKWEBKIT_CHECK_CROSS_ORIGIN_POLICY)
NKWEBKIT_SCRIPT_EXECUTION_CONTEXT_LAYOUT(NKWEBKIT_CHECK_SCRIPT_EXECUTION_CONTEXT)
NKWEBKIT_DOCUMENT_EVENT_TIMING_LAYOUT(NKWEBKIT_CHECK_DOCUMENT_EVENT_TIMING)
NKWEBKIT_TIMER_LAYOUT(NKWEBKIT_CHECK_TIMER)
NKWEBKIT_ORIENTATION_NOTIFIER_LAYOUT(NKWEBKIT_CHECK_ORIENTATION_NOTIFIER)
NKWEBKIT_SVG_DOCUMENT_EXTENSIONS_LAYOUT(NKWEBKIT_CHECK_SVG_DOCUMENT_EXTENSIONS)
NKWEBKIT_STRING_CALLBACK_LAYOUT(NKWEBKIT_CHECK_STRING_CALLBACK)
NKWEBKIT_DOCUMENT_LAYOUT(NKWEBKIT_CHECK_DOCUMENT)
NKWEBKIT_HTML_DOCUMENT_LAYOUT(NKWEBKIT_CHECK_HTML_DOCUMENT)

#undef NKWEBKIT_CHECK_SECURITY_ORIGIN_POLICY
#undef NKWEBKIT_CHECK_CROSS_ORIGIN_POLICY
#undef NKWEBKIT_CHECK_SCRIPT_EXECUTION_CONTEXT
#undef NKWEBKIT_CHECK_DOCUMENT_EVENT_TIMING
#undef NKWEBKIT_CHECK_TIMER
#undef NKWEBKIT_CHECK_ORIENTATION_NOTIFIER
#undef NKWEBKIT_CHECK_SVG_DOCUMENT_EXTENSIONS
#undef NKWEBKIT_CHECK_STRING_CALLBACK
#undef NKWEBKIT_CHECK_DOCUMENT
#undef NKWEBKIT_CHECK_HTML_DOCUMENT

static_assert(sizeof(SecurityOriginPolicy) == WebKitLayouts::SecurityOriginPolicySize);
static_assert(sizeof(CrossOriginPolicy) == WebKitLayouts::CrossOriginPolicySize);
static_assert(sizeof(ScriptExecutionContext) == WebKitLayouts::ScriptExecutionContextSize);
static_assert(sizeof(DocumentEventTiming) == WebKitLayouts::DocumentEventTimingSize);
static_assert(sizeof(Timer) == WebKitLayouts::TimerSize);
static_assert(sizeof(OrientationNotifier) == WebKitLayouts::OrientationNotifierSize);
static_assert(sizeof(SvgDocumentExtensions) == WebKitLayouts::SvgDocumentExtensionsSize);
static_assert(sizeof(StringCallback) == WebKitLayouts::StringCallbackSize);
static_assert(sizeof(Document) == WebKitLayouts::DocumentSize);
static_assert(sizeof(HTMLDocument) == WebKitLayouts::HtmlDocumentSize);

}
