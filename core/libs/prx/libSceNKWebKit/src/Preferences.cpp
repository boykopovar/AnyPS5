#include "prx/libSceNKWebKit/src/Preferences.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include <atomic>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace NKWebKit {
namespace {

std::atomic<bool> wasKeygenElementEnabled{false};
std::atomic<bool> wasFocusVisibleSwitchedOff{false};
std::atomic<bool> wasHasSwitchedOff{false};

enum class FeatureKind { None, Boolean, Experimental, Internal, Unverified };

struct Default {
    Preferences::Value value;
    FeatureKind feature;
};

class Definition {
public:
    Definition(Preferences::Value value, FeatureKind feature) : Definition({value, feature}, {value, feature}) {}
    Definition(Default earlier, Default v616) : v610(earlier), v613(std::move(earlier)), v616(std::move(v616)) {}
    Definition(Default v610, Default v613, Default v616) : v610(std::move(v610)), v613(std::move(v613)), v616(std::move(v616)) {}

    const Default& OfProgram() const {
        switch (ProgramWebKitVersion()) {
            case WebKitVersion::V610:
                return v610;
            case WebKitVersion::V616:
                return v616;
            default:
                return v613;
        }
    }

private:
    Default v610;
    Default v613;
    Default v616;
};

const std::map<std::u16string_view, Definition, std::less<>>& Definitions() {
    using enum FeatureKind;
    static const std::map<std::u16string_view, Definition, std::less<>> definitions{
        {u"AbortSignalAnyOperationEnabled", {{false, None}, {false, Experimental}}},
        {u"AcceleratedCompositingEnabled", {true, Boolean}},
        {u"AcceleratedCompositingForFixedPositionEnabled", {false, Boolean}},
        {u"AcceleratedDrawingEnabled", {{true, None}, {true, Internal}}},
        {u"AccentColorEnabled", {{false, None}, {false, Experimental}, {false, Experimental}}},
        {u"AccessHandleEnabled", {{false, None}, {false, Experimental}, {false, Experimental}}},
        {u"AccessibilityObjectModelEnabled", {false, Experimental}},
        {u"AdClickAttributionDebugModeEnabled", {{false, Experimental}, {false, None}, {false, None}}},
        {u"AdClickAttributionEnabled", {{false, Experimental}, {false, None}, {false, None}}},
        {u"AggressiveTileRetentionEnabled", {false, Boolean}},
        {u"AllowContentSecurityPolicySourceStarToMatchAnyProtocol", {false, Boolean}},
        {u"AllowCrossOriginSubresourcesToAskForCredentials", {false, Boolean}},
        {u"AllowDisplayOfInsecureContent", {false, Boolean}},
        {u"AllowFileAccessFromFileURLs", {false, Boolean}},
        {u"AllowMediaContentTypesRequiringHardwareSupportAsFallback", {false, Boolean}},
        {u"AllowMultiElementImplicitSubmission", {false, Boolean}},
        {u"AllowRunningOfInsecureContent", {false, Boolean}},
        {u"AllowSettingAnyXHRHeaderFromFileURLs", {false, Boolean}},
        {u"AllowTopNavigationToDataURLs", {false, Boolean}},
        {u"AllowUniversalAccessFromFileURLs", {false, Boolean}},
        {u"AllowsInlineMediaPlayback", {true, Boolean}},
        {u"AllowsInlineMediaPlaybackAfterFullscreen", {false, Boolean}},
        {u"AllowsPictureInPictureMediaPlayback", {false, Boolean}},
        {u"AlwaysUseAcceleratedOverflowScroll", {false, None}},
        {u"AnimatedImageAsyncDecodingEnabled", {true, Boolean}},
        {u"AppBadgeEnabled", {{false, None}, {false, Internal}}},
        {u"AppleMailPaginationQuirkEnabled", {false, Boolean}},
        {u"ApplicationChromeModeEnabled", {false, None}},
        {u"AriaReflectionEnabled", {{true, Internal}, {false, Experimental}}},
        {u"AriaReflectionForElementReferencesEnabled", {{false, None}, {true, Experimental}}},
        {u"AspectRatioEnabled", {{false, None}, {true, Experimental}, {true, Experimental}}},
        {u"AspectRatioOfImgFromWidthAndHeightEnabled", {true, Experimental}},
        {u"AsyncClipboardAPIEnabled", {false, Experimental}},
        {u"AsyncFrameScrollingEnabled", {true, Internal}},
        {u"AsyncOverflowScrollingEnabled", {{false, Internal}, {true, Internal}, {true, Internal}}},
        {u"AsynchronousSpellCheckingEnabled", {false, Boolean}},
        {u"AudioControlsScaleWithPageZoom", {{false, None}, {true, Boolean}}},
        {u"AudioDescriptionsEnabled", {{false, None}, {false, Experimental}}},
        {u"AuthorAndUserStylesEnabled", {true, Boolean}},
        {u"AutomaticLiveResizeEnabled", {{false, None}, {false, Internal}}},
        {u"AutostartOriginPlugInSnapshottingEnabled", {{true, None}, {false, None}, {false, None}}},
        {u"BackForwardCacheSupportsPlugins", {{true, None}, {false, None}, {false, None}}},
        {u"BackspaceKeyNavigationEnabled", {true, Boolean}},
        {u"BeaconAPIEnabled", {{true, None}, {true, Experimental}}},
        {u"BlankAnchorTargetImpliesNoOpenerEnabled", {{true, Experimental}, {false, None}}},
        {u"BlobRegistryTopOriginPartitioningEnabled", {{false, None}, {false, Internal}}},
        {u"BlockingOfSmallPluginsEnabled", {{true, Internal}, {false, None}, {false, None}}},
        {u"BroadcastChannelEnabled", {{false, None}, {true, Experimental}, {true, Experimental}}},
        {u"BroadcastChannelOriginPartitioningEnabled", {{false, None}, {true, Experimental}, {true, Experimental}}},
        {u"CSS3DTransformInteroperabilityEnabled", {{false, None}, {false, Experimental}, {true, Experimental}}},
        {u"CSSCascadeLayersEnabled", {{false, None}, {true, Experimental}, {true, Experimental}}},
        {u"CSSColor4", {{false, None}, {true, Experimental}, {true, Experimental}}},
        {u"CSSColorContrastEnabled", {{false, None}, {false, Experimental}, {false, Experimental}}},
        {u"CSSColorMixEnabled", {{false, None}, {false, Experimental}, {true, Experimental}}},
        {u"CSSContainIntrinsicSizeEnabled", {{false, None}, {true, Experimental}}},
        {u"CSSContainerQueriesEnabled", {{false, None}, {false, Experimental}, {true, Experimental}}},
        {u"CSSContainmentEnabled", {{false, None}, {true, Experimental}, {true, Experimental}}},
        {u"CSSContentVisibilityEnabled", {{false, None}, {false, Experimental}}},
        {u"CSSCounterStyleAtRuleImageSymbolsEnabled", {{false, None}, {false, Experimental}, {false, Experimental}}},
        {u"CSSCounterStyleAtRulesEnabled", {{false, None}, {false, Experimental}, {true, Experimental}}},
        {u"CSSCustomPropertiesAndValuesEnabled", {{false, Experimental}, {true, Experimental}}},
        {u"CSSFontFaceSizeAdjustEnabled", {{false, None}, {true, Experimental}}},
        {u"CSSGradientInterpolationColorSpacesEnabled", {{false, None}, {false, Experimental}, {true, Experimental}}},
        {u"CSSGradientPremultipliedAlphaInterpolationEnabled", {{false, None}, {true, Experimental}, {true, Experimental}}},
        {u"CSSIndividualTransformPropertiesEnabled", {{false, None}, {true, Experimental}, {true, Experimental}}},
        {u"CSSInputSecurityEnabled", {{false, None}, {false, Experimental}, {false, Experimental}}},
        {u"CSSLogicalEnabled", {{false, Internal}, {false, None}}},
        {u"CSSMarginTrimEnabled", {{false, None}, {true, Experimental}}},
        {u"CSSMotionPathEnabled", {{false, None}, {false, Experimental}, {true, Experimental}}},
        {u"CSSNestingEnabled", {{false, None}, {true, Experimental}}},
        {u"CSSOMViewScrollingAPIEnabled", {{true, Internal}, {false, Experimental}}},
        {u"CSSOMViewSmoothScrollingEnabled", {false, Experimental}},
        {u"CSSRelativeColorSyntaxEnabled", {{false, None}, {false, Experimental}, {true, Experimental}}},
        {u"CSSRhythmicSizingEnabled", {{false, None}, {false, Experimental}}},
        {u"CSSScrollAnchoringEnabled", {{false, None}, {false, Experimental}}},
        {u"CSSScrollbarColorEnabled", {{false, None}, {false, Experimental}}},
        {u"CSSScrollbarGutterEnabled", {{false, None}, {false, Experimental}}},
        {u"CSSScrollbarWidthEnabled", {{false, None}, {false, Experimental}}},
        {u"CSSShadowPartsEnabled", {{true, Experimental}, {false, None}, {false, None}}},
        {u"CSSTextAlignLastEnabled", {{false, None}, {true, Experimental}}},
        {u"CSSTextBoxTrimEnabled", {{false, None}, {false, Experimental}}},
        {u"CSSTextGroupAlignEnabled", {{false, None}, {false, Experimental}}},
        {u"CSSTextJustifyEnabled", {{false, None}, {false, Experimental}}},
        {u"CSSTextSpacingEnabled", {{false, None}, {false, Experimental}}},
        {u"CSSTextUnderlinePositionLeftRightEnabled", {{false, None}, {false, Internal}}},
        {u"CSSTextWrapNewValuesEnabled", {{false, None}, {false, Experimental}}},
        {u"CSSTypedOMColorEnabled", {{false, None}, {false, Experimental}}},
        {u"CSSTypedOMEnabled", {{false, None}, {true, Experimental}}},
        {u"CSSWhiteSpaceLonghandsEnabled", {{false, None}, {false, Experimental}}},
        {u"CSSWordBreakAutoEnabled", {{false, None}, {false, Experimental}}},
        {u"CacheAPIEnabled", {true, Boolean}},
        {u"CanvasColorSpaceEnabled", {{false, None}, {false, Experimental}, {false, Experimental}}},
        {u"CanvasFiltersEnabled", {{false, None}, {false, Internal}}},
        {u"CanvasUsesAcceleratedDrawing", {true, Boolean}},
        {u"CaretBrowsingEnabled", {false, Boolean}},
        {u"ClearSiteDataHTTPHeaderEnabled", {{false, None}, {true, Experimental}}},
        {u"ClientBadgeEnabled", {{false, None}, {false, Internal}}},
        {u"ColorFilterEnabled", {false, Boolean}},
        {u"CompositingBordersVisible", {{false, None}, {false, Internal}}},
        {u"CompositingRepaintCountersVisible", {{false, None}, {false, Internal}}},
        {u"CompressionStreamEnabled", {{false, None}, {true, Experimental}}},
        {u"ConstantPropertiesEnabled", {true, Boolean}},
        {u"ConstructableStylesheetsEnabled", {{false, None}, {true, Experimental}}},
        {u"ContactPickerAPIEnabled", {{false, None}, {false, Experimental}, {false, Experimental}}},
        {u"ContentDispositionAttachmentSandboxEnabled", {false, Boolean}},
        {u"CookieConsentAPIEnabled", {{false, None}, {false, Internal}, {false, Internal}}},
        {u"CookieEnabled", {true, Boolean}},
        {u"CookieStoreAPIEnabled", {{false, None}, {false, Experimental}}},
        {u"CoreMathMLEnabled", {{false, Experimental}, {false, Internal}}},
        {u"CrossOriginEmbedderPolicyEnabled", {{false, None}, {true, Experimental}, {true, Experimental}}},
        {u"CrossOriginOpenerPolicyEnabled", {{false, None}, {true, Experimental}, {true, Experimental}}},
        {u"CrossOriginResourcePolicyEnabled", {{true, None}, {false, None}, {false, None}}},
        {u"CursiveFontFamily", {Preferences::StringValue{u"Comic Sans MS"}, None}},
        {u"CustomElementsEnabled", {{true, None}, {false, None}, {false, None}}},
        {u"CustomPasteboardDataEnabled", {false, Boolean}},
        {u"DNSPrefetchingEnabled", {false, Boolean}},
        {u"DOMPasteAccessRequestsEnabled", {false, Internal}},
        {u"DOMPasteAllowed", {false, Boolean}},
        {u"DOMTestingAPIsEnabled", {{false, None}, {false, Internal}}},
        {u"DOMTimersThrottlingEnabled", {true, Boolean}},
        {u"DataTransferItemsEnabled", {false, Boolean}},
        {u"DatabasesEnabled", {true, Boolean}},
        {u"DeclarativeShadowDOMEnabled", {{false, None}, {true, Experimental}}},
        {u"DeclarativeShadowDOMInDOMParserEnabled", {{false, None}, {false, Experimental}}},
        {u"DefaultARIAForCustomElementsEnabled", {{false, None}, {true, Experimental}}},
        {u"DefaultFixedFontSize", {double{13}, None}},
        {u"DefaultFontSize", {double{16}, None}},
        {u"DefaultTextEncodingName", {Preferences::StringValue{u"ISO-8859-1"}, None}},
        {u"DeferredCSSParserEnabled", {false, Boolean}},
        {u"DeprecateRSAESPKCSWebCryptoEnabled", {{false, None}, {true, Experimental}}},
        {u"DeprecationReportingEnabled", {{false, None}, {false, Experimental}}},
        {u"DeveloperExtrasEnabled", {false, Boolean}},
        {u"DeviceHeight", {std::uint32_t{0}, None}},
        {u"DeviceWidth", {std::uint32_t{0}, None}},
        {u"DiagnosticLoggingEnabled", {false, Boolean}},
        {u"DialogElementEnabled", {{false, Experimental}, {true, Experimental}, {true, Experimental}}},
        {u"DirPseudoEnabled", {{false, None}, {true, Experimental}}},
        {u"DirectoryUploadEnabled", {false, Boolean}},
        {u"DisabledAdaptationsMetaTagEnabled", {false, Boolean}},
        {u"DisallowSyncXHRDuringPageDismissalEnabled", {true, Experimental}},
        {u"DisplayListDrawingEnabled", {{false, None}, {false, Internal}}},
        {u"DoNotTrackEnabled", {false, None}},
        {u"EditableLinkBehavior", {std::uint32_t{4}, None}},
        {u"EmbedElementEnabled", {{false, None}, {true, Experimental}}},
        {u"EnableInheritURIQueryComponent", {false, Boolean}},
        {u"EncryptedMediaAPIEnabled", {{std::monostate{}, None}, {false, None}, {std::monostate{}, Unverified}}},
        {u"EnterKeyHintEnabled", {false, Internal}},
        {u"EnumeratingAllNetworkInterfacesEnabled", {{false, None}, {false, Internal}}},
        {u"EnumeratingVisibleNetworkInterfacesEnabled", {{false, None}, {false, Internal}}},
        {u"EventHandlerDrivenSmoothKeyboardScrollingEnabled", {{false, None}, {false, Internal}, {false, Internal}}},
        {u"ExperimentalPlugInSandboxProfilesEnabled", {{false, Internal}, {false, None}, {false, None}}},
        {u"ExtendedAudioDescriptionsEnabled", {{false, None}, {false, Experimental}}},
        {u"FTPDirectoryTemplatePath", {Preferences::StringValue{u""}, None}},
        {u"FTPEnabled", {{false, None}, {false, Experimental}, {false, Boolean}}},
        {u"FantasyFontFamily", {Preferences::StringValue{u"Impact"}, None}},
        {u"FetchAPIEnabled", {{true, None}, {false, None}, {true, Experimental}}},
        {u"FetchAPIKeepAliveEnabled", {true, Experimental}},
        {u"FetchMetadataEnabled", {{false, None}, {true, Experimental}}},
        {u"FetchPriorityEnabled", {{false, None}, {false, Experimental}}},
        {u"FileReaderAPIEnabled", {{false, None}, {true, Boolean}}},
        {u"FileSystemAccessEnabled", {{false, None}, {false, Experimental}, {false, Experimental}}},
        {u"FixedFontFamily", {Preferences::StringValue{u"Courier New"}, None}},
        {u"FlexFormattingContextIntegrationEnabled", {{false, None}, {false, Internal}}},
        {u"FocusVisibleEnabled", {{false, None}, {true, Experimental}, {true, Experimental}}},
        {u"ForceCompositingMode", {false, Boolean}},
        {u"ForceFTPDirectoryListings", {false, Boolean}},
        {u"ForceWebGLUsesLowPower", {false, Boolean}},
        {u"FormAssociatedCustomElementsEnabled", {{false, None}, {true, Experimental}}},
        {u"FrameFlatteningEnabled", {{false, Internal}, {false, Boolean}}},
        {u"FullScreenEnabled", {{false, Internal}, {false, Boolean}}},
        {u"FullscreenRequirementForScreenOrientationLockingEnabled", {{false, None}, {true, Boolean}}},
        {u"GenericCueAPIEnabled", {true, Experimental}},
        {u"GoogleAntiFlickerOptimizationQuirkEnabled", {true, Experimental}},
        {u"HDRMediaCapabilitiesEnabled", {{true, Experimental}, {false, None}}},
        {u"HTTPEquivEnabled", {{true, None}, {true, Experimental}}},
        {u"HTTPSUpgradeEnabled", {{false, Experimental}, {false, None}, {false, None}}},
        {u"HasPseudoClassEnabled", {{false, None}, {true, Experimental}, {true, Experimental}}},
        {u"HiddenPageCSSAnimationSuspensionEnabled", {false, Boolean}},
        {u"HiddenPageDOMTimerThrottlingAutoIncreases", {false, Boolean}},
        {u"HiddenPageDOMTimerThrottlingEnabled", {false, Boolean}},
        {u"HighlightAPIEnabled", {false, Experimental}},
        {u"HyperlinkAuditingEnabled", {true, Boolean}},
        {u"ICECandidateFilteringEnabled", {{true, None}, {true, Internal}, {true, Internal}}},
        {u"ImageBitmapEnabled", {{false, Experimental}, {true, Experimental}, {false, None}}},
        {u"ImperativeSlotAPIEnabled", {{false, None}, {true, Experimental}}},
        {u"InProcessCookieCacheEnabled", {{true, Experimental}, {false, None}}},
        {u"InactiveMediaCaptureSteamRepromptIntervalInMinutes", {double{10}, None}},
        {u"IncompleteImageBorderEnabled", {false, Boolean}},
        {u"IncrementalRenderingSuppressionTimeout", {double{5}, None}},
        {u"IndexedDBAPIEnabled", {{false, None}, {true, Boolean}}},
        {u"IndexedDBAPIExposeIndexedDBToWindowOrWorkerEnabled", {{false, None}, {false, Internal}}},
        {u"InertAttributeEnabled", {{false, None}, {false, Experimental}, {true, Experimental}}},
        {u"InlineFormattingContextIntegrationEnabled", {{false, None}, {true, Experimental}}},
        {u"InlineMediaPlaybackRequiresPlaysInlineAttribute", {false, Boolean}},
        {u"InlinePredictionsEnabled", {false, Boolean}},
        {u"InputEventsEnabled", {{true, None}, {false, None}}},
        {u"InspectorAdditionsEnabled", {false, Boolean}},
        {u"InspectorAttachedHeight", {std::uint32_t{500}, None}},
        {u"InspectorAttachedWidth", {std::uint32_t{750}, None}},
        {u"InspectorAttachmentSide", {std::uint32_t{0}, None}},
        {u"InspectorStartsAttached", {true, Boolean}},
        {u"InspectorUsesWebKitUserInterface", {false, None}},
        {u"InspectorWindowFrame", {Preferences::StringValue{u""}, None}},
        {u"InteractionRegionInlinePadding", {{0.0, None}, {double{4}, None}}},
        {u"InteractionRegionMinimumCornerRadius", {{0.0, None}, {double{8}, None}}},
        {u"InteractiveFormValidationEnabled", {true, Boolean}},
        {u"IntersectionObserverEnabled", {true, Experimental}},
        {u"InvisibleAutoplayNotPermitted", {false, Boolean}},
        {u"IsFirstPartyWebsiteDataRemovalDisabled", {{false, Experimental}, {false, Boolean}}},
        {u"IsFirstPartyWebsiteDataRemovalLiveOnTestingEnabled", {{false, Internal}, {false, Boolean}}},
        {u"IsFirstPartyWebsiteDataRemovalReproTestingEnabled", {{false, Internal}, {false, Boolean}}},
        {u"IsITPDatabaseEnabled", {{true, Internal}, {false, None}, {false, Boolean}}},
        {u"IsLoggedInAPIEnabled", {false, Experimental}},
        {u"IsNSURLSessionWebSocketEnabled", {false, Boolean}},
        {u"IsSameSiteStrictEnforcementEnabled", {{false, Experimental}, {false, Internal}}},
        {u"IsSecureContextAttributeEnabled", {{true, None}, {false, None}, {false, None}}},
        {u"IsThirdPartyCookieBlockingDisabled", {{false, Experimental}, {false, Boolean}}},
        {u"ItpDebugModeEnabled", {false, Boolean}},
        {u"JavaEnabled", {false, None}},
        {u"JavaEnabledForLocalFiles", {false, None}},
        {u"JavaScriptCanAccessClipboard", {false, Boolean}},
        {u"JavaScriptCanOpenWindowsAutomatically", {true, Boolean}},
        {u"JavaScriptEnabled", {{true, None}, {true, Experimental}}},
        {u"JavaScriptMarkupEnabled", {true, Boolean}},
        {u"JavaScriptRuntimeFlags", {std::uint32_t{0}, None}},
        {u"KeygenElementEnabled", {{false, Internal}, {false, None}}},
        {u"LargeImageAsyncDecodingEnabled", {true, Boolean}},
        {u"LayoutFallbackWidth", {std::uint32_t{980}, None}},
        {u"LayoutFormattingContextEnabled", {{false, None}, {false, Internal}}},
        {u"LayoutViewportHeightExpansionFactor", {double{0}, None}},
        {u"LazyIframeLoadingEnabled", {{false, None}, {false, Experimental}, {true, Experimental}}},
        {u"LazyImageLoadingEnabled", {{false, Experimental}, {true, Experimental}, {true, Experimental}}},
        {u"LegacyLineLayoutVisualCoverageEnabled", {{false, None}, {false, Internal}}},
        {u"LineHeightUnitsEnabled", {{false, Internal}, {true, Experimental}}},
        {u"LinkModulePreloadEnabled", {{false, None}, {true, Experimental}}},
        {u"LinkPreconnect", {false, Boolean}},
        {u"LinkPreconnectEarlyHintsEnabled", {{false, None}, {false, Experimental}}},
        {u"LinkPrefetchEnabled", {false, Experimental}},
        {u"LinkPreloadEnabled", {true, Boolean}},
        {u"LinkPreloadResponsiveImagesEnabled", {false, Experimental}},
        {u"LinkSanitizerEnabled", {{false, None}, {false, Experimental}, {false, Internal}}},
        {u"LiveRangeSelectionEnabled", {{false, None}, {false, Internal}, {true, Experimental}}},
        {u"LoadDeferringEnabled", {{false, None}, {true, None}, {true, Boolean}}},
        {u"LoadsImagesAutomatically", {true, Boolean}},
        {u"LoadsSiteIconsIgnoringImageLoadingPreference", {false, None}},
        {u"LocalFileContentSniffingEnabled", {{false, None}, {false, Internal}}},
        {u"LocalStorageEnabled", {{true, None}, {true, Experimental}}},
        {u"LogsPageMessagesToSystemConsoleEnabled", {{false, None}, {false, Internal}}},
        {u"LongRunningMediaCaptureStreamRepromptIntervalInHours", {double{24}, None}},
        {u"LowPowerVideoAudioBufferSizeEnabled", {true, Boolean}},
        {u"MainContentUserGestureOverrideEnabled", {false, Boolean}},
        {u"ManagedMediaSourceEnabled", {{false, None}, {false, Experimental}}},
        {u"ManagedMediaSourceHighThreshold", {{0.0, None}, {30.0, None}}},
        {u"ManagedMediaSourceLowThreshold", {{0.0, None}, {10.0, None}}},
        {u"MasonryEnabled", {{false, None}, {false, Experimental}}},
        {u"MasonryTrackAlignmentEnabled", {{false, None}, {false, Experimental}}},
        {u"MaxParseDuration", {double{-1}, None}},
        {u"MediaAudioCodecIDsAllowedInLockdownMode", {Preferences::StringValue{u"aac ,zaac,qaac,caac,.mp3,mp4a"}, None}},
        {u"MediaCapabilitiesEnabled", {true, Boolean}},
        {u"MediaCapabilitiesExtensionsEnabled", {true, Experimental}},
        {u"MediaCaptionFormatTypesAllowedInLockdownMode", {Preferences::StringValue{u"c608,wvtt"}, None}},
        {u"MediaCodecTypesAllowedInLockdownMode", {Preferences::StringValue{u"mp4a.40,avc1"}, None}},
        {u"MediaContainerTypesAllowedInLockdownMode", {Preferences::StringValue{u"video/mp4,audio/mp4,video/x-m4v,audio/x-m4a,audio/mp3,application/x-mpegURL,application/vnd.apple.mpegURL,video/mp2t,video/iso.segment,audio/aac,audio/mpeg,audio/ac3,audio/eac3,video/mpeg2,text/vtt"}, None}},
        {u"MediaContentTypesRequiringHardwareSupport", {Preferences::StringValue{u""}, None}},
        {u"MediaControlsScaleWithPageZoom", {true, Boolean}},
        {u"MediaDataLoadsAutomatically", {true, Boolean}},
        {u"MediaEnabled", {true, Boolean}},
        {u"MediaPlayable", {true, Boolean}},
        {u"MediaPreferredFullscreenWidth", {{0.0, None}, {double{960}, None}}},
        {u"MediaPreloadingEnabled", {false, Boolean}},
        {u"MediaSourceEnabled", {{true, None}, {false, None}, {std::monostate{}, Boolean}}},
        {u"MediaUserGestureInheritsFromDocument", {false, Boolean}},
        {u"MediaVideoCodecIDsAllowedInLockdownMode", {Preferences::StringValue{u"avc1,zavc,qavc,cavc"}, None}},
        {u"MenuItemElementEnabled", {false, Boolean}},
        {u"MinimumFontSize", {double{0}, None}},
        {u"MinimumLogicalFontSize", {double{9}, None}},
        {u"MockCaptureDevicesPromptEnabled", {true, Boolean}},
        {u"MockScrollbarsControllerEnabled", {false, Boolean}},
        {u"MockScrollbarsEnabled", {false, Boolean}},
        {u"ModernMediaControlsEnabled", {{false, None}, {true, None}, {true, Boolean}}},
        {u"MomentumScrollingAnimatorEnabled", {{false, None}, {true, Internal}, {true, Internal}}},
        {u"NeedsAdobeFrameReloadingQuirk", {false, Boolean}},
        {u"NeedsFrameNameFallbackToIdQuirk", {false, Boolean}},
        {u"NeedsInAppBrowserPrivacyQuirks", {false, None}},
        {u"NeedsKeyboardEventDisambiguationQuirks", {false, Boolean}},
        {u"NeedsSiteSpecificQuirks", {true, Boolean}},
        {u"NeedsStorageAccessFromFileURLsQuirk", {true, Boolean}},
        {u"OfflineWebApplicationCacheEnabled", {true, Boolean}},
        {u"OverflowClipEnabled", {{false, None}, {false, Experimental}, {true, Experimental}}},
        {u"OverscrollBehaviorEnabled", {{false, None}, {false, Experimental}, {true, Experimental}}},
        {u"PageAtRuleSupportEnabled", {{false, Experimental}, {false, Internal}}},
        {u"PageVisibilityBasedProcessSuppressionEnabled", {{true, None}, {true, Internal}}},
        {u"PaginateDuringLayoutEnabled", {false, None}},
        {u"PaintTimingEnabled", {{false, Experimental}, {true, Experimental}, {true, Experimental}}},
        {u"PassiveTouchListenersAsDefaultOnDocument", {true, Boolean}},
        {u"PassiveWheelListenersAsDefaultOnDocument", {{false, None}, {true, Experimental}, {true, Boolean}}},
        {u"PasswordEchoDuration", {double{2}, None}},
        {u"PasswordEchoEnabled", {false, Boolean}},
        {u"PerformanceNavigationTimingAPIEnabled", {{false, None}, {true, Experimental}, {true, Experimental}}},
        {u"PerformanceResourceTimingSensitivePropertiesEnabled", {{false, None}, {false, Experimental}, {true, Experimental}}},
        {u"PermissionsAPIEnabled", {{false, None}, {false, Experimental}, {false, Experimental}}},
        {u"PictographFontFamily", {Preferences::StringValue{u"Times"}, None}},
        {u"PitchCorrectionAlgorithm", {std::uint32_t{0}, None}},
        {u"PlayStationMediaPlayerEnabled", {true, Boolean}},
        {u"PluginsEnabled", {false, Boolean}},
        {u"PopoverAttributeEnabled", {{false, None}, {false, Experimental}}},
        {u"PreferPageRenderingUpdatesNear60FPSEnabled", {{false, None}, {true, Experimental}, {true, Boolean}}},
        {u"PreferSandboxedMediaParsing", {{false, None}, {true, Internal}}},
        {u"PrimaryPlugInSnapshotDetectionEnabled", {{true, None}, {false, None}, {false, None}}},
        {u"PrivateClickMeasurementDebugModeEnabled", {{false, None}, {false, Experimental}, {false, Boolean}}},
        {u"PrivateClickMeasurementEnabled", {{false, None}, {true, None}, {true, Boolean}}},
        {u"PrivateClickMeasurementFraudPreventionEnabled", {{false, None}, {false, Experimental}, {false, Experimental}}},
        {u"ProcessSwapOnCrossSiteNavigationEnabled", {false, Experimental}},
        {u"ProcessSwapOnCrossSiteWindowOpenEnabled", {{false, None}, {false, Internal}}},
        {u"PunchOutWhiteBackgroundsInDarkMode", {false, Boolean}},
        {u"ReadableByteStreamAPIEnabled", {false, Experimental}},
        {u"ReferrerPolicyAttributeEnabled", {true, Experimental}},
        {u"RenderCanvasInGPUProcessEnabled", {{false, Internal}, {false, None}, {false, None}}},
        {u"ReportingEnabled", {{false, None}, {false, Experimental}}},
        {u"RequestAnimationFrameEnabled", {{true, None}, {false, None}}},
        {u"RequestIdleCallbackEnabled", {{false, Experimental}, {false, Internal}}},
        {u"RequestSubmitEnabled", {{false, None}, {false, Experimental}, {true, Experimental}}},
        {u"RequestVideoFrameCallbackEnabled", {{false, None}, {false, Experimental}, {false, Experimental}}},
        {u"RequiresPageVisibilityToPlayAudio", {false, Boolean}},
        {u"RequiresUserGestureForAudioPlayback", {false, Boolean}},
        {u"RequiresUserGestureForMediaPlayback", {false, Boolean}},
        {u"RequiresUserGestureForVideoPlayback", {false, Boolean}},
        {u"RequiresUserGestureToLoadVideo", {false, Boolean}},
        {u"ResizeObserverEnabled", {true, Experimental}},
        {u"ResolutionMediaFeatureEnabled", {{false, None}, {false, Experimental}, {false, None}}},
        {u"ResourceLoadSchedulingEnabled", {{false, None}, {true, Internal}, {true, Internal}}},
        {u"ResourceTimingEnabled", {{true, None}, {false, None}, {false, None}}},
        {u"ResourceUsageOverlayVisible", {{false, None}, {false, Internal}}},
        {u"RestrictedHTTPResponseAccess", {true, Internal}},
        {u"SKAttributionEnabled", {{false, None}, {true, Boolean}}},
        {u"SafeBrowsingEnabled", {true, Boolean}},
        {u"SampledPageTopColorMaxDifference", {double{0}, None}},
        {u"SampledPageTopColorMinHeight", {double{0}, None}},
        {u"SansSerifFontFamily", {Preferences::StringValue{u"Helvetica"}, None}},
        {u"ScreenOrientationAPIEnabled", {{false, None}, {false, Experimental}}},
        {u"ScreenOrientationLockingAPIEnabled", {{false, None}, {false, Experimental}}},
        {u"ScreenWakeLockAPIEnabled", {{false, None}, {true, Experimental}}},
        {u"ScrollAnimatorEnabled", {{true, None}, {false, None}, {false, Boolean}}},
        {u"ScrollToTextFragmentEnabled", {{false, None}, {false, Experimental}, {true, Experimental}}},
        {u"ScrollToTextFragmentIndicatorEnabled", {{false, None}, {true, Boolean}}},
        {u"ScrollingPerformanceTestingEnabled", {{false, None}, {false, Internal}, {false, Internal}}},
        {u"SecureContextChecksEnabled", {true, Internal}},
        {u"SelectTrailingWhitespaceEnabled", {false, Boolean}},
        {u"SelectionAPIForShadowDOMEnabled", {{false, None}, {true, Experimental}}},
        {u"SelectionAcrossShadowBoundariesEnabled", {{true, Internal}, {false, None}}},
        {u"SelectionFlippingEnabled", {{false, None}, {true, Internal}, {true, Boolean}}},
        {u"SelectionPaintingWithoutSelectionGapsEnabled", {false, Boolean}},
        {u"SendMouseEventsToDisabledFormControlsEnabled", {{false, None}, {false, Experimental}}},
        {u"SerifFontFamily", {Preferences::StringValue{u"Times"}, None}},
        {u"ServerTimingEnabled", {{false, Experimental}, {true, Experimental}}},
        {u"ServiceWorkerEntitlementDisabledForTesting", {false, None}},
        {u"ShadowDOMEnabled", {{true, None}, {false, None}, {false, None}}},
        {u"ShapeDetection", {{false, None}, {false, Experimental}}},
        {u"SharedWorkerEnabled", {{false, None}, {false, Experimental}, {true, Experimental}}},
        {u"ShouldAllowUserInstalledFonts", {true, Boolean}},
        {u"ShouldConvertInvalidURLsToBlank", {{false, None}, {true, None}, {true, Boolean}}},
        {u"ShouldConvertPositionStyleOnCopy", {false, Boolean}},
        {u"ShouldDecidePolicyBeforeLoadingQuickLookPreview", {false, Boolean}},
        {u"ShouldDeferAsynchronousScriptsUntilAfterDocumentLoadOrFirstPaint", {true, Experimental}},
        {u"ShouldDisplayCaptions", {false, Boolean}},
        {u"ShouldDisplaySubtitles", {false, Boolean}},
        {u"ShouldDisplayTextDescriptions", {false, Boolean}},
        {u"ShouldDropNearSuspendedAssertionAfterDelay", {{false, None}, {false, Internal}}},
        {u"ShouldIgnoreMetaViewport", {false, Boolean}},
        {u"ShouldPrintBackgrounds", {false, Boolean}},
        {u"ShouldRespectImageOrientation", {false, Boolean}},
        {u"ShouldRestrictBaseURLSchemes", {false, Boolean}},
        {u"ShouldSuppressTextInputFromEditingDuringProvisionalNavigation", {false, Boolean}},
        {u"ShouldTakeNearSuspendedAssertions", {{false, None}, {true, Internal}}},
        {u"ShouldUseServiceWorkerShortTimeout", {false, Boolean}},
        {u"ShowMediaStatsContextMenuItemEnabled", {false, Boolean}},
        {u"ShowModalDialogEnabled", {false, Boolean}},
        {u"ShowsToolTipOverTruncatedText", {false, Boolean}},
        {u"ShowsURLsInToolTipsEnabled", {false, Boolean}},
        {u"ShrinksStandaloneImagesToFit", {{false, None}, {true, None}, {true, Boolean}}},
        {u"SimpleLineLayoutDebugBordersEnabled", {false, Boolean}},
        {u"SimpleLineLayoutEnabled", {{true, Internal}, {true, Boolean}}},
        {u"SiteIsolationEnabled", {{false, None}, {false, Internal}}},
        {u"SmartInsertDeleteEnabled", {true, Boolean}},
        {u"SourceBufferChangeTypeEnabled", {{true, None}, {false, None}, {std::monostate{}, Unverified}}},
        {u"SpatialNavigationEnabled", {false, Boolean}},
        {u"SpeechRecognitionEnabled", {{false, None}, {false, Experimental}, {false, Experimental}}},
        {u"SpeechSynthesisAPIEnabled", {{false, None}, {true, Boolean}}},
        {u"SpringTimingFunctionEnabled", {{false, Experimental}, {false, Internal}}},
        {u"Standalone", {false, Boolean}},
        {u"StandardFontFamily", {Preferences::StringValue{u"Times"}, None}},
        {u"StorageAPIEnabled", {{false, None}, {false, Experimental}, {false, Experimental}}},
        {u"StorageAPIEstimateEnabled", {{false, None}, {false, Experimental}}},
        {u"StorageAccessAPIEnabled", {{true, None}, {true, Experimental}}},
        {u"StorageBlockingPolicy", {std::uint32_t{1}, None}},
        {u"StrictSecureDecodingForAllObjC", {{false, None}, {true, Internal}}},
        {u"SubgridEnabled", {{false, None}, {true, Experimental}}},
        {u"SubpixelAntialiasedLayerTextEnabled", {false, None}},
        {u"SubresourceIntegrityEnabled", {{true, None}, {false, None}}},
        {u"SuppressesIncrementalRendering", {false, Boolean}},
        {u"SyntheticEditingCommandsEnabled", {true, Experimental}},
        {u"SystemLayoutDirection", {std::uint32_t{0}, None}},
        {u"TabsToLinks", {false, Boolean}},
        {u"TelephoneNumberParsingEnabled", {false, Boolean}},
        {u"TemporaryTileCohortRetentionEnabled", {true, Boolean}},
        {u"TextAreasAreResizable", {true, Boolean}},
        {u"TextInteractionEnabled", {{false, None}, {true, None}, {true, Boolean}}},
        {u"ThirdPartyIframeRedirectBlockingEnabled", {true, Experimental}},
        {u"ThreadedScrollingEnabled", {true, Boolean}},
        {u"TiledScrollingIndicatorVisible", {{false, None}, {false, Internal}}},
        {u"TrackConfigurationEnabled", {{false, None}, {false, Experimental}, {false, Experimental}}},
        {u"TransformStreamAPIEnabled", {{false, None}, {true, Experimental}, {true, Experimental}}},
        {u"TreatsAnyTextCSSLinkAsStylesheet", {false, Boolean}},
        {u"UndoManagerAPIEnabled", {false, Internal}},
        {u"UnprefixedFullscreenAPIEnabled", {{false, None}, {true, Experimental}}},
        {u"UpgradeKnownHostsToHTTPSEnabled", {{false, None}, {true, Internal}, {true, Internal}}},
        {u"UseGeneralDirectoryForStorage", {{false, None}, {true, Internal}}},
        {u"UseGiantTiles", {false, Boolean}},
        {u"UseImageDocumentForSubframePDF", {false, Boolean}},
        {u"UseLegacyBackgroundSizeShorthandBehavior", {false, Boolean}},
        {u"UseLegacyTextAlignPositionedElementBehavior", {false, Boolean}},
        {u"UsePreHTML5ParserQuirks", {false, Boolean}},
        {u"UserActivationAPIEnabled", {{false, None}, {true, Experimental}}},
        {u"UserGesturePromisePropagationEnabled", {{true, Experimental}, {true, Internal}}},
        {u"UserInterfaceDirectionPolicy", {std::uint32_t{0}, None}},
        {u"UserTimingEnabled", {{true, None}, {false, None}, {false, None}}},
        {u"UsesBackForwardCache", {true, Boolean}},
        {u"UsesEncodingDetector", {false, Boolean}},
        {u"VerifyWindowOpenUserGestureFromUIProcess", {{false, None}, {false, Experimental}}},
        {u"VerticalFormControlsEnabled", {{false, None}, {false, Experimental}}},
        {u"VideoPresentationModeAPIEnabled", {{false, None}, {true, Boolean}}},
        {u"VideoQualityIncludesDisplayCompositingEnabled", {false, Boolean}},
        {u"ViewGestureDebuggingEnabled", {false, Boolean}},
        {u"ViewportFitEnabled", {{true, None}, {false, None}}},
        {u"VisibleDebugOverlayRegions", {std::uint32_t{0}, None}},
        {u"VisualViewportAPIEnabled", {true, Experimental}},
        {u"VisualViewportEnabled", {{false, None}, {true, None}, {true, Boolean}}},
        {u"WantsBalancedSetDefersLoadingBehavior", {false, Boolean}},
        {u"WebAPIStatisticsEnabled", {false, Internal}},
        {u"WebAPIsInShadowRealmEnabled", {{false, None}, {false, Internal}}},
        {u"WebAnimationsCSSIntegrationEnabled", {{true, Experimental}, {true, None}, {true, Experimental}}},
        {u"WebAnimationsCompositeOperationsEnabled", {{false, Experimental}, {true, Experimental}}},
        {u"WebAnimationsCustomEffectsEnabled", {{false, None}, {false, Experimental}, {false, Experimental}}},
        {u"WebAnimationsCustomFrameRateEnabled", {{false, None}, {false, Experimental}, {false, Experimental}}},
        {u"WebAnimationsEnabled", {{true, Experimental}, {true, None}, {true, Experimental}}},
        {u"WebAnimationsIterationCompositeEnabled", {{false, None}, {true, Experimental}}},
        {u"WebAnimationsMutableTimelinesEnabled", {{false, Experimental}, {true, Experimental}}},
        {u"WebAuthenticationLocalAuthenticatorEnabled", {false, Boolean}},
        {u"WebCryptoSafeCurvesEnabled", {{false, None}, {false, Experimental}}},
        {u"WebGLDraftExtensionsEnabled", {{false, None}, {false, Internal}}},
        {u"WebGLEnabled", {{true, None}, {true, Experimental}}},
        {u"WebGLTimerQueriesEnabled", {false, Boolean}},
        {u"WebGPU", {false, None}},
        {u"WebGPUEnabled", {{false, None}, {false, Internal}}},
        {u"WebInspectorEngineeringSettingsAllowed", {{false, None}, {false, Internal}}},
        {u"WebLocksAPIEnabled", {{false, None}, {true, Experimental}, {true, Experimental}}},
        {u"WebMParserEnabled", {{false, None}, {std::monostate{}, Unverified}}},
        {u"WebMusicPlayerEnabled", {false, Boolean}},
        {u"WebRTCAudioLatencyAdaptationEnabled", {{false, None}, {true, Internal}}},
        {u"WebRTCLegacyAPIEnabled", {false, None}},
        {u"WebRTCMDNSICECandidatesEnabled", {false, Boolean}},
        {u"WebSQLDisabled", {{true, Experimental}, {false, None}, {false, None}}},
        {u"WebSecurityEnabled", {true, Boolean}},
        {u"WebShareEnabled", {false, Boolean}},
        {u"WebShareFileAPIEnabled", {false, Experimental}},
        {u"WebSocketEnabled", {{false, None}, {true, Boolean}}},
        {u"WheelEventGesturesBecomeNonBlocking", {{false, None}, {true, Experimental}, {true, Experimental}}},
        {u"WindowFocusRestricted", {{false, None}, {true, None}, {true, Boolean}}},
        {u"WirelessPlaybackTargetAPIEnabled", {{false, None}, {true, Boolean}}},
        {u"WritableStreamAPIEnabled", {{false, Experimental}, {false, None}, {false, None}}},
        {u"XSSAuditorEnabled", {{true, None}, {false, None}, {false, None}}},
    };
    return definitions;
}

bool IsFeatureOf(FeatureKind list, std::u16string_view key) {
    const auto it = Definitions().find(key);
    if (it == Definitions().end()) return false;
    const auto feature = it->second.OfProgram().feature;
    if (feature == FeatureKind::Unverified) throw std::runtime_error("WKPreferences: media feature availability is unknown");
    return ProgramWebKitVersion() == WebKitVersion::V616 ? feature != FeatureKind::None : feature == list;
}

}

Preferences::Preferences(StringValue identifier) : identifier(std::move(identifier)) {
    if (ProgramWebKitVersion() != WebKitVersion::V610) values.emplace(u"ShouldRestrictBaseURLSchemes", true);
    if (ProgramWebKitVersion() != WebKitVersion::V616) {
        overriddenDefaults.emplace(u"JavaEnabled", true);
        overriddenDefaults.emplace(u"JavaEnabledForLocalFiles", true);
    }
    overriddenDefaults.emplace(u"PluginsEnabled", true);
    overriddenDefaults.emplace(u"StorageBlockingPolicy", std::uint32_t{0});
}

Preferences::Preferences(const Preferences& other) : values(other.values), overriddenDefaults(other.overriddenDefaults) {
    if (ProgramWebKitVersion() != WebKitVersion::V610) values.insert_or_assign(u"ShouldRestrictBaseURLSchemes", true);
}

const Preferences::Value* Preferences::findValue(std::u16string_view key, std::size_t type) const {
    if (const auto it = values.find(key); it != values.end() && it->second.index() == type) return &it->second;
    if (const auto it = overriddenDefaults.find(key); it != overriddenDefaults.end() && it->second.index() == type) return &it->second;
    const auto it = Definitions().find(key);
    if (it == Definitions().end()) return nullptr;
    const auto& value = it->second.OfProgram().value;
    if (std::holds_alternative<std::monostate>(value))
        throw std::runtime_error("WKPreferences: proprietary PlayStation media-player build configuration is unknown");
    return &value;
}

bool Preferences::GetBool(std::u16string_view key) const {
    const auto* value = findValue(key, 0);
    if (value) {
        if (const auto* result = std::get_if<bool>(value)) return *result;
    }
    return false;
}

std::uint32_t Preferences::GetUInt32(std::u16string_view key) const {
    const auto* value = findValue(key, 1);
    if (value) {
        if (const auto* result = std::get_if<std::uint32_t>(value)) return *result;
    }
    return 0;
}

double Preferences::GetDouble(std::u16string_view key) const {
    const auto* value = findValue(key, 2);
    if (value) {
        if (const auto* result = std::get_if<double>(value)) return *result;
    }
    return 0;
}

Preferences::StringValue Preferences::GetString(std::u16string_view key) const {
    const auto* value = findValue(key, 3);
    if (value) {
        if (const auto* result = std::get_if<StringValue>(value)) return *result;
    }
    return std::nullopt;
}

bool Preferences::assign(std::u16string_view key, Value value) {
    const Value* existing = nullptr;
    if (const auto it = values.find(key); it != values.end() && it->second.index() == value.index())
        existing = &it->second;
    if (!existing) {
        if (const auto it = overriddenDefaults.find(key); it != overriddenDefaults.end() && it->second.index() == value.index())
            existing = &it->second;
    }
    if (!existing) {
        if (const auto it = Definitions().find(key); it != Definitions().end()) {
            const auto& start = it->second.OfProgram().value;
            if (start.index() == value.index()) existing = &start;
            else if (std::holds_alternative<std::monostate>(start)) {
                values.insert_or_assign(std::u16string(key), std::move(value));
                return true;
            }
        }
    }
    if (existing && *existing == value) return false;
    if (!existing && (value == Value(false) || value == Value(std::uint32_t{0})
        || value == Value(double{0}) || value == Value(StringValue{}))) return false;
    values.insert_or_assign(std::u16string(key), std::move(value));
    return true;
}

void Preferences::didChange() const {
    for (auto* page : pages) page->PreferencesDidChange();
}

void Preferences::Set(std::u16string_view key, Value value) {
    if (assign(key, std::move(value))) didChange();
}

void Preferences::SetExperimentalFeature(std::u16string_view key, bool value) {
    if (!IsFeatureOf(FeatureKind::Experimental, key)) return;
    if (!value && key == u"FocusVisibleEnabled") wasFocusVisibleSwitchedOff = true;
    if (!value && key == u"HasPseudoClassEnabled") wasHasSwitchedOff = true;
    Set(key, value);
}

bool Preferences::WasKeygenElementEnabled() {
    return wasKeygenElementEnabled;
}

bool Preferences::WasFocusVisibleSwitchedOff() {
    return wasFocusVisibleSwitchedOff;
}

bool Preferences::WasHasSwitchedOff() {
    return wasHasSwitchedOff;
}

void Preferences::SetInternalDebugFeature(std::u16string_view key, bool value) {
    if (value && key == u"KeygenElementEnabled") wasKeygenElementEnabled = true;
    if (IsFeatureOf(FeatureKind::Internal, key)) Set(key, value);
}

void Preferences::EnableAllExperimentalFeatures() {
    bool hasChanged = false;
    for (const auto& [key, definition] : Definitions()) {
        if (definition.OfProgram().feature == FeatureKind::Experimental) hasChanged |= assign(key, true);
    }
    if (hasChanged) didChange();
}

void Preferences::ResetAllInternalDebugFeatures() {
    bool hasChanged = false;
    for (const auto& [key, definition] : Definitions()) {
        if (definition.OfProgram().feature == FeatureKind::Internal) hasChanged |= assign(key, definition.OfProgram().value);
    }
    if (hasChanged) didChange();
}

Retained<Preferences> Preferences::ExactCopy() const {
    auto copy = Make<Preferences>();
    copy->values = values;
    copy->overriddenDefaults = overriddenDefaults;
    return copy;
}

}  // namespace NKWebKit

namespace {

NKWebKit::Preferences* PreferencesFromRef(const void* ref, const char* function) {
    return NKWebKit::Cast<NKWebKit::Preferences>(ref, function);
}

bool GetBefore(NKWebKit::WebKitVersion constantSince, const void* ref, const char* function, std::u16string_view key, bool constant) {
    if (!ref || NKWebKit::ProgramWebKitVersion() >= constantSince) return constant;
    return PreferencesFromRef(ref, function)->GetBool(key);
}

void SetBefore(NKWebKit::WebKitVersion constantSince, const void* ref, const char* function, std::u16string_view key, bool enabled) {
    if (ref && NKWebKit::ProgramWebKitVersion() < constantSince) PreferencesFromRef(ref, function)->Set(key, enabled);
}

std::u16string_view ScrollingPerformanceKey() {
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610 ? u"ScrollingPerformanceLoggingEnabled" : u"ScrollingPerformanceTestingEnabled";
}

std::u16string_view TabToLinksKey() {
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610 ? u"TabToLinksEnabled" : u"TabsToLinks";
}

NKWebKit::Preferences::StringValue StringFromRef(const void* ref, const char* function) {
    const auto* string = NKWebKit::CastOrNull<NKWebKit::String>(ref, function);
    if (!string || string->null) return std::nullopt;
    return string->characters;
}

std::uint32_t FontSize(double value) {
    if (!std::isfinite(value) || value <= -1 || value >= double{std::numeric_limits<std::uint32_t>::max()} + 1)
        throw std::out_of_range("WKPreferences: font size cannot be represented by uint32_t");
    return static_cast<std::uint32_t>(value);
}

}

extern "C" {
const void* APS5_VABI WKPreferencesCreate() {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::Preferences>());
}

const void* APS5_VABI WKPreferencesCreateWithIdentifier(const void* identifierRef) {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::Preferences>(StringFromRef(identifierRef, __func__)));
}

const void* APS5_VABI WKPreferencesCreateCopy(const void* preferencesRef) {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::Preferences>(*PreferencesFromRef(preferencesRef, __func__)));
}

void APS5_VABI WKPreferencesEnableAllExperimentalFeatures(const void* preferencesRef) {
    PreferencesFromRef(preferencesRef, __func__)->EnableAllExperimentalFeatures();
}

void APS5_VABI WKPreferencesSetExperimentalFeatureForKey(const void* preferencesRef, bool value, const void* experimentalFeatureKey) {
    auto* preferences = PreferencesFromRef(preferencesRef, __func__);
    const auto key = StringFromRef(experimentalFeatureKey, __func__);
    if (key) preferences->SetExperimentalFeature(*key, value);
}

void APS5_VABI WKPreferencesResetAllInternalDebugFeatures(const void* preferencesRef) {
    PreferencesFromRef(preferencesRef, __func__)->ResetAllInternalDebugFeatures();
}

void APS5_VABI WKPreferencesSetInternalDebugFeatureForKey(const void* preferencesRef, bool value, const void* internalDebugFeatureKey) {
    auto* preferences = PreferencesFromRef(preferencesRef, __func__);
    const auto key = StringFromRef(internalDebugFeatureKey, __func__);
    if (key) preferences->SetInternalDebugFeature(*key, value);
}

void APS5_VABI WKPreferencesResetTestRunnerOverrides(const void* preferencesRef) {
    PreferencesFromRef(preferencesRef, __func__);
}

void APS5_VABI WKPreferencesSetJavaScriptEnabled(const void* preferencesRef, bool javaScriptEnabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"JavaScriptEnabled", javaScriptEnabled);
}

bool APS5_VABI WKPreferencesGetJavaScriptEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"JavaScriptEnabled");
}

void APS5_VABI WKPreferencesSetJavaScriptMarkupEnabled(const void* preferencesRef, bool javaScriptMarkupEnabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"JavaScriptMarkupEnabled", javaScriptMarkupEnabled);
}

bool APS5_VABI WKPreferencesGetJavaScriptMarkupEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"JavaScriptMarkupEnabled");
}

void APS5_VABI WKPreferencesSetLoadsImagesAutomatically(const void* preferencesRef, bool loadsImagesAutomatically) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"LoadsImagesAutomatically", loadsImagesAutomatically);
}

bool APS5_VABI WKPreferencesGetLoadsImagesAutomatically(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"LoadsImagesAutomatically");
}

void APS5_VABI WKPreferencesSetOfflineWebApplicationCacheEnabled(const void* preferencesRef, bool offlineWebApplicationCacheEnabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"OfflineWebApplicationCacheEnabled", offlineWebApplicationCacheEnabled);
}

bool APS5_VABI WKPreferencesGetOfflineWebApplicationCacheEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"OfflineWebApplicationCacheEnabled");
}

void APS5_VABI WKPreferencesSetLocalStorageEnabled(const void* preferencesRef, bool localStorageEnabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"LocalStorageEnabled", localStorageEnabled);
}

bool APS5_VABI WKPreferencesGetLocalStorageEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"LocalStorageEnabled");
}

void APS5_VABI WKPreferencesSetDatabasesEnabled(const void* preferencesRef, bool databasesEnabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"DatabasesEnabled", databasesEnabled);
}

bool APS5_VABI WKPreferencesGetDatabasesEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"DatabasesEnabled");
}

void APS5_VABI WKPreferencesSetDeferredCSSParserEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"DeferredCSSParserEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetDeferredCSSParserEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"DeferredCSSParserEnabled");
}

void APS5_VABI WKPreferencesSetFrameFlatteningEnabled(const void* preferencesRef, bool frameFlatteningEnabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"FrameFlatteningEnabled", frameFlatteningEnabled);
}

bool APS5_VABI WKPreferencesGetFrameFlatteningEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"FrameFlatteningEnabled");
}

void APS5_VABI WKPreferencesSetPluginsEnabled(const void* preferencesRef, bool pluginsEnabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"PluginsEnabled", pluginsEnabled);
}

bool APS5_VABI WKPreferencesGetPluginsEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"PluginsEnabled");
}

void APS5_VABI WKPreferencesSetJavaScriptCanOpenWindowsAutomatically(const void* preferencesRef, bool javaScriptCanOpenWindowsAutomatically) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"JavaScriptCanOpenWindowsAutomatically", javaScriptCanOpenWindowsAutomatically);
}

bool APS5_VABI WKPreferencesGetJavaScriptCanOpenWindowsAutomatically(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"JavaScriptCanOpenWindowsAutomatically");
}

void APS5_VABI WKPreferencesSetHyperlinkAuditingEnabled(const void* preferencesRef, bool hyperlinkAuditingEnabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"HyperlinkAuditingEnabled", hyperlinkAuditingEnabled);
}

bool APS5_VABI WKPreferencesGetHyperlinkAuditingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"HyperlinkAuditingEnabled");
}

void APS5_VABI WKPreferencesSetStandardFontFamily(const void* preferencesRef, const void* family) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"StandardFontFamily", StringFromRef(family, __func__));
}

const void* APS5_VABI WKPreferencesCopyStandardFontFamily(const void* preferencesRef) {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(PreferencesFromRef(preferencesRef, __func__)->GetString(u"StandardFontFamily").value_or(std::u16string())));
}

void APS5_VABI WKPreferencesSetFixedFontFamily(const void* preferencesRef, const void* family) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"FixedFontFamily", StringFromRef(family, __func__));
}

const void* APS5_VABI WKPreferencesCopyFixedFontFamily(const void* preferencesRef) {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(PreferencesFromRef(preferencesRef, __func__)->GetString(u"FixedFontFamily").value_or(std::u16string())));
}

void APS5_VABI WKPreferencesSetSerifFontFamily(const void* preferencesRef, const void* family) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"SerifFontFamily", StringFromRef(family, __func__));
}

const void* APS5_VABI WKPreferencesCopySerifFontFamily(const void* preferencesRef) {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(PreferencesFromRef(preferencesRef, __func__)->GetString(u"SerifFontFamily").value_or(std::u16string())));
}

void APS5_VABI WKPreferencesSetSansSerifFontFamily(const void* preferencesRef, const void* family) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"SansSerifFontFamily", StringFromRef(family, __func__));
}

const void* APS5_VABI WKPreferencesCopySansSerifFontFamily(const void* preferencesRef) {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(PreferencesFromRef(preferencesRef, __func__)->GetString(u"SansSerifFontFamily").value_or(std::u16string())));
}

void APS5_VABI WKPreferencesSetCursiveFontFamily(const void* preferencesRef, const void* family) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"CursiveFontFamily", StringFromRef(family, __func__));
}

const void* APS5_VABI WKPreferencesCopyCursiveFontFamily(const void* preferencesRef) {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(PreferencesFromRef(preferencesRef, __func__)->GetString(u"CursiveFontFamily").value_or(std::u16string())));
}

void APS5_VABI WKPreferencesSetFantasyFontFamily(const void* preferencesRef, const void* family) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"FantasyFontFamily", StringFromRef(family, __func__));
}

const void* APS5_VABI WKPreferencesCopyFantasyFontFamily(const void* preferencesRef) {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(PreferencesFromRef(preferencesRef, __func__)->GetString(u"FantasyFontFamily").value_or(std::u16string())));
}

void APS5_VABI WKPreferencesSetPictographFontFamily(const void* preferencesRef, const void* family) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"PictographFontFamily", StringFromRef(family, __func__));
}

const void* APS5_VABI WKPreferencesCopyPictographFontFamily(const void* preferencesRef) {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(PreferencesFromRef(preferencesRef, __func__)->GetString(u"PictographFontFamily").value_or(std::u16string())));
}

void APS5_VABI WKPreferencesSetDefaultFontSize(const void* preferencesRef, std::uint32_t size) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"DefaultFontSize", static_cast<double>(size));
}

std::uint32_t APS5_VABI WKPreferencesGetDefaultFontSize(const void* preferencesRef) {
    return FontSize(PreferencesFromRef(preferencesRef, __func__)->GetDouble(u"DefaultFontSize"));
}

void APS5_VABI WKPreferencesSetDefaultFixedFontSize(const void* preferencesRef, std::uint32_t size) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"DefaultFixedFontSize", static_cast<double>(size));
}

std::uint32_t APS5_VABI WKPreferencesGetDefaultFixedFontSize(const void* preferencesRef) {
    return FontSize(PreferencesFromRef(preferencesRef, __func__)->GetDouble(u"DefaultFixedFontSize"));
}

void APS5_VABI WKPreferencesSetMinimumFontSize(const void* preferencesRef, std::uint32_t size) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"MinimumFontSize", static_cast<double>(size));
}

std::uint32_t APS5_VABI WKPreferencesGetMinimumFontSize(const void* preferencesRef) {
    return FontSize(PreferencesFromRef(preferencesRef, __func__)->GetDouble(u"MinimumFontSize"));
}

void APS5_VABI WKPreferencesSetCookieEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"CookieEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetCookieEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"CookieEnabled");
}

void APS5_VABI WKPreferencesSetEditableLinkBehavior(const void* preferencesRef, WKEditableLinkBehavior wkBehavior) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"EditableLinkBehavior", static_cast<std::uint32_t>(wkBehavior >= 0 && wkBehavior <= 4 ? wkBehavior : kWKEditableLinkBehaviorNeverLive));
}

WKEditableLinkBehavior APS5_VABI WKPreferencesGetEditableLinkBehavior(const void* preferencesRef) {
    const auto value = PreferencesFromRef(preferencesRef, __func__)->GetUInt32(u"EditableLinkBehavior");
    return static_cast<WKEditableLinkBehavior>(value <= 4 ? value : 4);
}

void APS5_VABI WKPreferencesSetDefaultTextEncodingName(const void* preferencesRef, const void* name) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"DefaultTextEncodingName", StringFromRef(name, __func__));
}

const void* APS5_VABI WKPreferencesCopyDefaultTextEncodingName(const void* preferencesRef) {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(PreferencesFromRef(preferencesRef, __func__)->GetString(u"DefaultTextEncodingName").value_or(std::u16string())));
}

void APS5_VABI WKPreferencesSetDeveloperExtrasEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"DeveloperExtrasEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetDeveloperExtrasEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"DeveloperExtrasEnabled");
}

void APS5_VABI WKPreferencesSetJavaScriptRuntimeFlags(const void* preferencesRef, std::uint32_t javaScriptRuntimeFlagSet) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"JavaScriptRuntimeFlags", static_cast<std::uint32_t>(javaScriptRuntimeFlagSet));
}

std::uint32_t APS5_VABI WKPreferencesGetJavaScriptRuntimeFlags(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetUInt32(u"JavaScriptRuntimeFlags");
}

void APS5_VABI WKPreferencesSetTextAreasAreResizable(const void* preferencesRef, bool resizable) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"TextAreasAreResizable", resizable);
}

bool APS5_VABI WKPreferencesGetTextAreasAreResizable(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"TextAreasAreResizable");
}

void APS5_VABI WKPreferencesSetSubpixelAntialiasedLayerTextEnabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V616, preferencesRef, __func__, u"SubpixelAntialiasedLayerTextEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetSubpixelAntialiasedLayerTextEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V616, preferencesRef, __func__, u"SubpixelAntialiasedLayerTextEnabled", false);
}

void APS5_VABI WKPreferencesSetAcceleratedDrawingEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"AcceleratedDrawingEnabled", flag);
}

bool APS5_VABI WKPreferencesGetAcceleratedDrawingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"AcceleratedDrawingEnabled");
}

void APS5_VABI WKPreferencesSetAccelerated2DCanvasEnabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"Accelerated2dCanvasEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetAccelerated2DCanvasEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"Accelerated2dCanvasEnabled", false);
}

void APS5_VABI WKPreferencesSetCanvasUsesAcceleratedDrawing(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"CanvasUsesAcceleratedDrawing", flag);
}

bool APS5_VABI WKPreferencesGetCanvasUsesAcceleratedDrawing(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"CanvasUsesAcceleratedDrawing");
}

void APS5_VABI WKPreferencesSetAcceleratedCompositingEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"AcceleratedCompositingEnabled", flag);
}

bool APS5_VABI WKPreferencesGetAcceleratedCompositingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"AcceleratedCompositingEnabled");
}

void APS5_VABI WKPreferencesSetCompositingBordersVisible(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"CompositingBordersVisible", flag);
}

bool APS5_VABI WKPreferencesGetCompositingBordersVisible(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"CompositingBordersVisible");
}

void APS5_VABI WKPreferencesSetCompositingRepaintCountersVisible(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"CompositingRepaintCountersVisible", flag);
}

bool APS5_VABI WKPreferencesGetCompositingRepaintCountersVisible(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"CompositingRepaintCountersVisible");
}

void APS5_VABI WKPreferencesSetTiledScrollingIndicatorVisible(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"TiledScrollingIndicatorVisible", flag);
}

bool APS5_VABI WKPreferencesGetTiledScrollingIndicatorVisible(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"TiledScrollingIndicatorVisible");
}

void APS5_VABI WKPreferencesSetWebGLEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"WebGLEnabled", flag);
}

bool APS5_VABI WKPreferencesGetWebGLEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"WebGLEnabled");
}

void APS5_VABI WKPreferencesSetWebRTCLegacyAPIEnabled(const void*, bool) {
}

bool APS5_VABI WKPreferencesGetWebRTCLegacyAPIEnabled(const void*) {
    return false;
}

void APS5_VABI WKPreferencesSetWebRTCMDNSICECandidatesEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"WebRTCMDNSICECandidatesEnabled", flag);
}

bool APS5_VABI WKPreferencesGetWebRTCMDNSICECandidatesEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"WebRTCMDNSICECandidatesEnabled");
}

void APS5_VABI WKPreferencesSetNeedsSiteSpecificQuirks(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"NeedsSiteSpecificQuirks", flag);
}

bool APS5_VABI WKPreferencesGetNeedsSiteSpecificQuirks(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"NeedsSiteSpecificQuirks");
}

void APS5_VABI WKPreferencesSetForceFTPDirectoryListings(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ForceFTPDirectoryListings", flag);
}

bool APS5_VABI WKPreferencesGetForceFTPDirectoryListings(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ForceFTPDirectoryListings");
}

void APS5_VABI WKPreferencesSetFTPDirectoryTemplatePath(const void* preferencesRef, const void* pathRef) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"FTPDirectoryTemplatePath", StringFromRef(pathRef, __func__));
}

const void* APS5_VABI WKPreferencesCopyFTPDirectoryTemplatePath(const void* preferencesRef) {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(PreferencesFromRef(preferencesRef, __func__)->GetString(u"FTPDirectoryTemplatePath").value_or(std::u16string())));
}

void APS5_VABI WKPreferencesSetTabsToLinks(const void* preferencesRef, bool tabsToLinks) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"TabsToLinks", tabsToLinks);
}

bool APS5_VABI WKPreferencesGetTabsToLinks(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"TabsToLinks");
}

void APS5_VABI WKPreferencesSetDoNotTrackEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"DoNotTrackEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetDoNotTrackEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"DoNotTrackEnabled");
}

void APS5_VABI WKPreferencesSetLazyImageLoadingEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"LazyImageLoadingEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetLazyImageLoadingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"LazyImageLoadingEnabled");
}
void APS5_VABI WKPreferencesSetTabToLinksEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(TabToLinksKey(), enabled);
}

bool APS5_VABI WKPreferencesGetTabToLinksEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(TabToLinksKey());
}

void APS5_VABI WKPreferencesSetDNSPrefetchingEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"DNSPrefetchingEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetDNSPrefetchingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"DNSPrefetchingEnabled");
}

void APS5_VABI WKPreferencesSetAuthorAndUserStylesEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"AuthorAndUserStylesEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetAuthorAndUserStylesEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"AuthorAndUserStylesEnabled");
}

void APS5_VABI WKPreferencesSetShouldPrintBackgrounds(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ShouldPrintBackgrounds", flag);
}

bool APS5_VABI WKPreferencesGetShouldPrintBackgrounds(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ShouldPrintBackgrounds");
}

void APS5_VABI WKPreferencesSetDOMTimersThrottlingEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"DOMTimersThrottlingEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetDOMTimersThrottlingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"DOMTimersThrottlingEnabled");
}

void APS5_VABI WKPreferencesSetWebAnimationsCSSIntegrationEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"WebAnimationsCSSIntegrationEnabled", flag);
}

bool APS5_VABI WKPreferencesGetWebAnimationsCSSIntegrationEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"WebAnimationsCSSIntegrationEnabled");
}

void APS5_VABI WKPreferencesSetWebAnimationsEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"WebAnimationsEnabled", flag);
}

bool APS5_VABI WKPreferencesGetWebAnimationsEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"WebAnimationsEnabled");
}

void APS5_VABI WKPreferencesSetWebArchiveDebugModeEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"WebArchiveDebugModeEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetWebArchiveDebugModeEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"WebArchiveDebugModeEnabled");
}

void APS5_VABI WKPreferencesSetLocalFileContentSniffingEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"LocalFileContentSniffingEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetLocalFileContentSniffingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"LocalFileContentSniffingEnabled");
}

void APS5_VABI WKPreferencesSetPageCacheEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"UsesBackForwardCache", enabled);
}

bool APS5_VABI WKPreferencesGetPageCacheEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"UsesBackForwardCache");
}

void APS5_VABI WKPreferencesSetPageCacheSupportsPlugins(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"BackForwardCacheSupportsPlugins", enabled);
}

bool APS5_VABI WKPreferencesGetPageCacheSupportsPlugins(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"BackForwardCacheSupportsPlugins", false);
}

void APS5_VABI WKPreferencesSetDOMPasteAllowed(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"DOMPasteAllowed", enabled);
}

bool APS5_VABI WKPreferencesGetDOMPasteAllowed(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"DOMPasteAllowed");
}

void APS5_VABI WKPreferencesSetJavaScriptCanAccessClipboard(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"JavaScriptCanAccessClipboard", enabled);
}

bool APS5_VABI WKPreferencesGetJavaScriptCanAccessClipboard(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"JavaScriptCanAccessClipboard");
}

void APS5_VABI WKPreferencesSetFullScreenEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"FullScreenEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetFullScreenEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"FullScreenEnabled");
}

void APS5_VABI WKPreferencesSetAsynchronousSpellCheckingEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"AsynchronousSpellCheckingEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetAsynchronousSpellCheckingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"AsynchronousSpellCheckingEnabled");
}

void APS5_VABI WKPreferencesSetAVFoundationEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"AVFoundationEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetAVFoundationEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"AVFoundationEnabled");
}

void APS5_VABI WKPreferencesSetWebSecurityEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"WebSecurityEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetWebSecurityEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"WebSecurityEnabled");
}

void APS5_VABI WKPreferencesSetUniversalAccessFromFileURLsAllowed(const void* preferencesRef, bool allowed) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"AllowUniversalAccessFromFileURLs", allowed);
}

bool APS5_VABI WKPreferencesGetUniversalAccessFromFileURLsAllowed(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"AllowUniversalAccessFromFileURLs");
}

void APS5_VABI WKPreferencesSetFileAccessFromFileURLsAllowed(const void* preferencesRef, bool allowed) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"AllowFileAccessFromFileURLs", allowed);
}

bool APS5_VABI WKPreferencesGetFileAccessFromFileURLsAllowed(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"AllowFileAccessFromFileURLs");
}

void APS5_VABI WKPreferencesSetTopNavigationToDataURLsAllowed(const void* preferencesRef, bool allowed) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"AllowTopNavigationToDataURLs", allowed);
}

bool APS5_VABI WKPreferencesGetTopNavigationToDataURLsAllowed(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"AllowTopNavigationToDataURLs");
}

void APS5_VABI WKPreferencesSetNeedsStorageAccessFromFileURLsQuirk(const void* preferencesRef, bool needsQuirk) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"NeedsStorageAccessFromFileURLsQuirk", needsQuirk);
}

bool APS5_VABI WKPreferencesGetNeedsStorageAccessFromFileURLsQuirk(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"NeedsStorageAccessFromFileURLsQuirk");
}

void APS5_VABI WKPreferencesSetMediaPlaybackRequiresUserGesture(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"RequiresUserGestureForMediaPlayback", flag);
}

bool APS5_VABI WKPreferencesGetMediaPlaybackRequiresUserGesture(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"RequiresUserGestureForMediaPlayback");
}

void APS5_VABI WKPreferencesSetVideoPlaybackRequiresUserGesture(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"RequiresUserGestureForVideoPlayback", flag);
}

bool APS5_VABI WKPreferencesGetVideoPlaybackRequiresUserGesture(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"RequiresUserGestureForVideoPlayback");
}

void APS5_VABI WKPreferencesSetAudioPlaybackRequiresUserGesture(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"RequiresUserGestureForAudioPlayback", flag);
}

bool APS5_VABI WKPreferencesGetAudioPlaybackRequiresUserGesture(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"RequiresUserGestureForAudioPlayback");
}

void APS5_VABI WKPreferencesSetMainContentUserGestureOverrideEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"MainContentUserGestureOverrideEnabled", flag);
}

bool APS5_VABI WKPreferencesGetMainContentUserGestureOverrideEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"MainContentUserGestureOverrideEnabled");
}

void APS5_VABI WKPreferencesSetMediaPlaybackAllowsInline(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"AllowsInlineMediaPlayback", flag);
}

bool APS5_VABI WKPreferencesGetMediaPlaybackAllowsInline(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"AllowsInlineMediaPlayback");
}

void APS5_VABI WKPreferencesSetInlineMediaPlaybackRequiresPlaysInlineAttribute(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"InlineMediaPlaybackRequiresPlaysInlineAttribute", flag);
}

bool APS5_VABI WKPreferencesGetInlineMediaPlaybackRequiresPlaysInlineAttribute(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"InlineMediaPlaybackRequiresPlaysInlineAttribute");
}

void APS5_VABI WKPreferencesSetInspectorAdditionsEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"InspectorAdditionsEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetInspectorAdditionsEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"InspectorAdditionsEnabled");
}

void APS5_VABI WKPreferencesSetInspectorUsesWebKitUserInterface(const void*, bool) {
}

bool APS5_VABI WKPreferencesGetInspectorUsesWebKitUserInterface(const void*) {
    return false;
}
void APS5_VABI WKPreferencesSetBeaconAPIEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"BeaconAPIEnabled", flag);
}

bool APS5_VABI WKPreferencesGetBeaconAPIEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"BeaconAPIEnabled");
}

void APS5_VABI WKPreferencesSetDirectoryUploadEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"DirectoryUploadEnabled", flag);
}

bool APS5_VABI WKPreferencesGetDirectoryUploadEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"DirectoryUploadEnabled");
}

void APS5_VABI WKPreferencesSetDialogElementEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"DialogElementEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetDialogElementEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"DialogElementEnabled");
}

void APS5_VABI WKPreferencesSetMediaControlsScaleWithPageZoom(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"MediaControlsScaleWithPageZoom", flag);
}

bool APS5_VABI WKPreferencesGetMediaControlsScaleWithPageZoom(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"MediaControlsScaleWithPageZoom");
}

void APS5_VABI WKPreferencesSetWebAuthenticationEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"WebAuthenticationEnabled", flag);
}

bool APS5_VABI WKPreferencesGetWebAuthenticationEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"WebAuthenticationEnabled");
}

void APS5_VABI WKPreferencesSetWebAuthenticationLocalAuthenticatorEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"WebAuthenticationLocalAuthenticatorEnabled", flag);
}

bool APS5_VABI WKPreferencesGetWebAuthenticationLocalAuthenticatorEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"WebAuthenticationLocalAuthenticatorEnabled");
}

void APS5_VABI WKPreferencesSetInvisibleMediaAutoplayPermitted(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"InvisibleAutoplayNotPermitted", !flag);
}

bool APS5_VABI WKPreferencesGetInvisibleMediaAutoplayPermitted(const void* preferencesRef) {
    return !PreferencesFromRef(preferencesRef, __func__)->GetBool(u"InvisibleAutoplayNotPermitted");
}

void APS5_VABI WKPreferencesSetShowsToolTipOverTruncatedText(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ShowsToolTipOverTruncatedText", flag);
}

bool APS5_VABI WKPreferencesGetShowsToolTipOverTruncatedText(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ShowsToolTipOverTruncatedText");
}

void APS5_VABI WKPreferencesSetMockScrollbarsEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"MockScrollbarsEnabled", flag);
}

bool APS5_VABI WKPreferencesGetMockScrollbarsEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"MockScrollbarsEnabled");
}

void APS5_VABI WKPreferencesSetModernMediaControlsEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ModernMediaControlsEnabled", flag);
}

bool APS5_VABI WKPreferencesGetModernMediaControlsEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ModernMediaControlsEnabled");
}

void APS5_VABI WKPreferencesSetAttachmentElementEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"AttachmentElementEnabled", flag);
}

bool APS5_VABI WKPreferencesGetAttachmentElementEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"AttachmentElementEnabled");
}

void APS5_VABI WKPreferencesSetWebAudioEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"WebAudioEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetWebAudioEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"WebAudioEnabled");
}

void APS5_VABI WKPreferencesSetSuppressesIncrementalRendering(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"SuppressesIncrementalRendering", enabled);
}

bool APS5_VABI WKPreferencesGetSuppressesIncrementalRendering(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"SuppressesIncrementalRendering");
}

void APS5_VABI WKPreferencesSetBackspaceKeyNavigationEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"BackspaceKeyNavigationEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetBackspaceKeyNavigationEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"BackspaceKeyNavigationEnabled");
}

void APS5_VABI WKPreferencesSetCaretBrowsingEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"CaretBrowsingEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetCaretBrowsingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"CaretBrowsingEnabled");
}

void APS5_VABI WKPreferencesSetShouldDisplaySubtitles(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ShouldDisplaySubtitles", enabled);
}

bool APS5_VABI WKPreferencesGetShouldDisplaySubtitles(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ShouldDisplaySubtitles");
}

void APS5_VABI WKPreferencesSetShouldDisplayCaptions(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ShouldDisplayCaptions", enabled);
}

bool APS5_VABI WKPreferencesGetShouldDisplayCaptions(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ShouldDisplayCaptions");
}

void APS5_VABI WKPreferencesSetShouldDisplayTextDescriptions(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ShouldDisplayTextDescriptions", enabled);
}

bool APS5_VABI WKPreferencesGetShouldDisplayTextDescriptions(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ShouldDisplayTextDescriptions");
}

void APS5_VABI WKPreferencesSetNotificationsEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"NotificationsEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetNotificationsEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"NotificationsEnabled");
}

void APS5_VABI WKPreferencesSetShouldRespectImageOrientation(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ShouldRespectImageOrientation", enabled);
}

bool APS5_VABI WKPreferencesGetShouldRespectImageOrientation(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ShouldRespectImageOrientation");
}

void APS5_VABI WKPreferencesSetRequestAnimationFrameEnabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V616, preferencesRef, __func__, u"RequestAnimationFrameEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetRequestAnimationFrameEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V616, preferencesRef, __func__, u"RequestAnimationFrameEnabled", true);
}

void APS5_VABI WKPreferencesSetStorageBlockingPolicy(const void* preferencesRef, WKStorageBlockingPolicy policy) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"StorageBlockingPolicy", static_cast<std::uint32_t>(policy >= 0 && policy <= 2 ? policy : kWKAllowAllStorage));
}

WKStorageBlockingPolicy APS5_VABI WKPreferencesGetStorageBlockingPolicy(const void* preferencesRef) {
    const auto value = PreferencesFromRef(preferencesRef, __func__)->GetUInt32(u"StorageBlockingPolicy");
    return static_cast<WKStorageBlockingPolicy>(value <= 2 ? value : 0);
}

void APS5_VABI WKPreferencesSetDiagnosticLoggingEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"DiagnosticLoggingEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetDiagnosticLoggingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"DiagnosticLoggingEnabled");
}

void APS5_VABI WKPreferencesSetAsynchronousPluginInitializationEnabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"AsynchronousPluginInitializationEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetAsynchronousPluginInitializationEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"AsynchronousPluginInitializationEnabled", false);
}

void APS5_VABI WKPreferencesSetAsynchronousPluginInitializationEnabledForAllPlugins(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"AsynchronousPluginInitializationEnabledForAllPlugins", enabled);
}

bool APS5_VABI WKPreferencesGetAsynchronousPluginInitializationEnabledForAllPlugins(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"AsynchronousPluginInitializationEnabledForAllPlugins", false);
}

void APS5_VABI WKPreferencesSetArtificialPluginInitializationDelayEnabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"ArtificialPluginInitializationDelayEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetArtificialPluginInitializationDelayEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"ArtificialPluginInitializationDelayEnabled", false);
}

void APS5_VABI WKPreferencesSetInteractiveFormValidationEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"InteractiveFormValidationEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetInteractiveFormValidationEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"InteractiveFormValidationEnabled");
}

void APS5_VABI WKPreferencesSetScrollingPerformanceLoggingEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(ScrollingPerformanceKey(), enabled);
}

bool APS5_VABI WKPreferencesGetScrollingPerformanceLoggingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(ScrollingPerformanceKey());
}

void APS5_VABI WKPreferencesSetPlugInSnapshottingEnabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"PlugInSnapshottingEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetPlugInSnapshottingEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"PlugInSnapshottingEnabled", false);
}

void APS5_VABI WKPreferencesSetPluginSandboxProfilesEnabledForAllPlugins(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"ExperimentalPlugInSandboxProfilesEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetPluginSandboxProfilesEnabledForAllPlugins(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"ExperimentalPlugInSandboxProfilesEnabled", false);
}

void APS5_VABI WKPreferencesSetSnapshotAllPlugIns(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"SnapshotAllPlugIns", enabled);
}

bool APS5_VABI WKPreferencesGetSnapshotAllPlugIns(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"SnapshotAllPlugIns", false);
}

void APS5_VABI WKPreferencesSetAutostartOriginPlugInSnapshottingEnabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"AutostartOriginPlugInSnapshottingEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetAutostartOriginPlugInSnapshottingEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"AutostartOriginPlugInSnapshottingEnabled", false);
}

void APS5_VABI WKPreferencesSetPrimaryPlugInSnapshotDetectionEnabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"PrimaryPlugInSnapshotDetectionEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetPrimaryPlugInSnapshotDetectionEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"PrimaryPlugInSnapshotDetectionEnabled", false);
}

void APS5_VABI WKPreferencesSetPDFPluginEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"PDFPluginEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetPDFPluginEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"PDFPluginEnabled");
}

void APS5_VABI WKPreferencesSetEncodingDetectorEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"UsesEncodingDetector", enabled);
}

bool APS5_VABI WKPreferencesGetEncodingDetectorEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"UsesEncodingDetector");
}

void APS5_VABI WKPreferencesSetTextAutosizingEnabled(const void* preferencesRef, bool textAutosizingEnabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"TextAutosizingEnabled", textAutosizingEnabled);
}

bool APS5_VABI WKPreferencesGetTextAutosizingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"TextAutosizingEnabled");
}

void APS5_VABI WKPreferencesSetTextAutosizingUsesIdempotentMode(const void* preferencesRef, bool textAutosizingUsesIdempotentModeEnabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"TextAutosizingUsesIdempotentMode", textAutosizingUsesIdempotentModeEnabled);
}

bool APS5_VABI WKPreferencesGetTextAutosizingUsesIdempotentMode(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"TextAutosizingUsesIdempotentMode");
}

void APS5_VABI WKPreferencesSetAggressiveTileRetentionEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"AggressiveTileRetentionEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetAggressiveTileRetentionEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"AggressiveTileRetentionEnabled");
}

void APS5_VABI WKPreferencesSetLogsPageMessagesToSystemConsoleEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"LogsPageMessagesToSystemConsoleEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetLogsPageMessagesToSystemConsoleEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"LogsPageMessagesToSystemConsoleEnabled");
}

void APS5_VABI WKPreferencesSetPageVisibilityBasedProcessSuppressionEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"PageVisibilityBasedProcessSuppressionEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetPageVisibilityBasedProcessSuppressionEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"PageVisibilityBasedProcessSuppressionEnabled");
}

void APS5_VABI WKPreferencesSetSmartInsertDeleteEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"SmartInsertDeleteEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetSmartInsertDeleteEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"SmartInsertDeleteEnabled");
}

void APS5_VABI WKPreferencesSetSelectTrailingWhitespaceEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"SelectTrailingWhitespaceEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetSelectTrailingWhitespaceEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"SelectTrailingWhitespaceEnabled");
}

void APS5_VABI WKPreferencesSetSelectionPaintingWithoutSelectionGapsEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"SelectionPaintingWithoutSelectionGapsEnabled", flag);
}

bool APS5_VABI WKPreferencesGetSelectionPaintingWithoutSelectionGapsEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"SelectionPaintingWithoutSelectionGapsEnabled");
}

void APS5_VABI WKPreferencesSetShowsURLsInToolTipsEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ShowsURLsInToolTipsEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetShowsURLsInToolTipsEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ShowsURLsInToolTipsEnabled");
}

void APS5_VABI WKPreferencesSetSimpleLineLayoutDebugBordersEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"SimpleLineLayoutDebugBordersEnabled", flag);
}

bool APS5_VABI WKPreferencesGetSimpleLineLayoutDebugBordersEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"SimpleLineLayoutDebugBordersEnabled");
}

void APS5_VABI WKPreferencesSetSimpleLineLayoutEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"SimpleLineLayoutEnabled", flag);
}

bool APS5_VABI WKPreferencesGetSimpleLineLayoutEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"SimpleLineLayoutEnabled");
}

void APS5_VABI WKPreferencesSetHiddenPageDOMTimerThrottlingEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"HiddenPageDOMTimerThrottlingEnabled", enabled);
}

void APS5_VABI WKPreferencesSetHiddenPageDOMTimerThrottlingAutoIncreases(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"HiddenPageDOMTimerThrottlingAutoIncreases", enabled);
}

bool APS5_VABI WKPreferencesGetHiddenPageDOMTimerThrottlingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"HiddenPageDOMTimerThrottlingEnabled");
}

bool APS5_VABI WKPreferencesGetHiddenPageDOMTimerThrottlingAutoIncreases(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"HiddenPageDOMTimerThrottlingAutoIncreases");
}

void APS5_VABI WKPreferencesSetHiddenPageCSSAnimationSuspensionEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"HiddenPageCSSAnimationSuspensionEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetHiddenPageCSSAnimationSuspensionEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"HiddenPageCSSAnimationSuspensionEnabled");
}

void APS5_VABI WKPreferencesSetIncrementalRenderingSuppressionTimeout(const void* preferencesRef, double timeout) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"IncrementalRenderingSuppressionTimeout", static_cast<double>(timeout));
}

double APS5_VABI WKPreferencesGetIncrementalRenderingSuppressionTimeout(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetDouble(u"IncrementalRenderingSuppressionTimeout");
}

void APS5_VABI WKPreferencesSetThreadedScrollingEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ThreadedScrollingEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetThreadedScrollingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ThreadedScrollingEnabled");
}

void APS5_VABI WKPreferencesSetContentChangeObserverEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ContentChangeObserverEnabled", flag);
}

bool APS5_VABI WKPreferencesGetContentChangeObserverEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ContentChangeObserverEnabled");
}

void APS5_VABI WKPreferencesSetUseGiantTiles(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"UseGiantTiles", flag);
}

bool APS5_VABI WKPreferencesGetUseGiantTiles(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"UseGiantTiles");
}

void APS5_VABI WKPreferencesSetMediaDevicesEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"MediaDevicesEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetMediaDevicesEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"MediaDevicesEnabled");
}

void APS5_VABI WKPreferencesSetMediaStreamEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"MediaStreamEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetMediaStreamEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"MediaStreamEnabled");
}

void APS5_VABI WKPreferencesSetPeerConnectionEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"PeerConnectionEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetPeerConnectionEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"PeerConnectionEnabled");
}

void APS5_VABI WKPreferencesSetSpatialNavigationEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"SpatialNavigationEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetSpatialNavigationEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"SpatialNavigationEnabled");
}

void APS5_VABI WKPreferencesSetMediaSourceEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"MediaSourceEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetMediaSourceEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"MediaSourceEnabled");
}

void APS5_VABI WKPreferencesSetSourceBufferChangeTypeEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"SourceBufferChangeTypeEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetSourceBufferChangeTypeEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"SourceBufferChangeTypeEnabled");
}

void APS5_VABI WKPreferencesSetViewGestureDebuggingEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ViewGestureDebuggingEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetViewGestureDebuggingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ViewGestureDebuggingEnabled");
}

void APS5_VABI WKPreferencesSetShouldConvertPositionStyleOnCopy(const void* preferencesRef, bool convert) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ShouldConvertPositionStyleOnCopy", convert);
}

bool APS5_VABI WKPreferencesGetShouldConvertPositionStyleOnCopy(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ShouldConvertPositionStyleOnCopy");
}

void APS5_VABI WKPreferencesSetTelephoneNumberParsingEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"TelephoneNumberParsingEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetTelephoneNumberParsingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"TelephoneNumberParsingEnabled");
}

void APS5_VABI WKPreferencesSetEnableInheritURIQueryComponent(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"EnableInheritURIQueryComponent", enabled);
}

bool APS5_VABI WKPreferencesGetEnableInheritURIQueryComponent(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"EnableInheritURIQueryComponent");
}

void APS5_VABI WKPreferencesSetServiceControlsEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ServiceControlsEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetServiceControlsEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ServiceControlsEnabled");
}

void APS5_VABI WKPreferencesSetImageControlsEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ImageControlsEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetImageControlsEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ImageControlsEnabled");
}

void APS5_VABI WKPreferencesSetGamepadsEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"GamepadsEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetGamepadsEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"GamepadsEnabled");
}

void APS5_VABI WKPreferencesSetHighlightAPIEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"HighlightAPIEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetHighlightAPIEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"HighlightAPIEnabled");
}

void APS5_VABI WKPreferencesSetMinimumZoomFontSize(const void* preferencesRef, double size) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"MinimumZoomFontSize", static_cast<double>(size));
}

double APS5_VABI WKPreferencesGetMinimumZoomFontSize(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetDouble(u"MinimumZoomFontSize");
}

void APS5_VABI WKPreferencesSetVisibleDebugOverlayRegions(const void* preferencesRef, std::uint32_t visibleRegions) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"VisibleDebugOverlayRegions", static_cast<std::uint32_t>(visibleRegions));
}

std::uint32_t APS5_VABI WKPreferencesGetVisibleDebugOverlayRegions(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetUInt32(u"VisibleDebugOverlayRegions");
}

void APS5_VABI WKPreferencesSetMetaRefreshEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"HTTPEquivEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetMetaRefreshEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"HTTPEquivEnabled");
}

void APS5_VABI WKPreferencesSetHTTPEquivEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"HTTPEquivEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetHTTPEquivEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"HTTPEquivEnabled");
}

void APS5_VABI WKPreferencesSetAllowsAirPlayForMediaPlayback(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"AllowsAirPlayForMediaPlayback", enabled);
}

bool APS5_VABI WKPreferencesGetAllowsAirPlayForMediaPlayback(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"AllowsAirPlayForMediaPlayback");
}

void APS5_VABI WKPreferencesSetUserInterfaceDirectionPolicy(const void* preferencesRef, _WKUserInterfaceDirectionPolicy userInterfaceDirectionPolicy) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"UserInterfaceDirectionPolicy", static_cast<std::uint32_t>(userInterfaceDirectionPolicy));
}

_WKUserInterfaceDirectionPolicy APS5_VABI WKPreferencesGetUserInterfaceDirectionPolicy(const void* preferencesRef) {
    return static_cast<_WKUserInterfaceDirectionPolicy>(PreferencesFromRef(preferencesRef, __func__)->GetUInt32(u"UserInterfaceDirectionPolicy"));
}

void APS5_VABI WKPreferencesSetResourceUsageOverlayVisible(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ResourceUsageOverlayVisible", enabled);
}

bool APS5_VABI WKPreferencesGetResourceUsageOverlayVisible(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ResourceUsageOverlayVisible");
}

void APS5_VABI WKPreferencesSetMockCaptureDevicesEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"MockCaptureDevicesEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetMockCaptureDevicesEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"MockCaptureDevicesEnabled");
}

void APS5_VABI WKPreferencesSetICECandidateFilteringEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ICECandidateFilteringEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetICECandidateFilteringEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ICECandidateFilteringEnabled");
}

void APS5_VABI WKPreferencesSetEnumeratingAllNetworkInterfacesEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"EnumeratingAllNetworkInterfacesEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetEnumeratingAllNetworkInterfacesEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"EnumeratingAllNetworkInterfacesEnabled");
}

void APS5_VABI WKPreferencesSetMediaCaptureRequiresSecureConnection(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"MediaCaptureRequiresSecureConnection", enabled);
}

bool APS5_VABI WKPreferencesGetMediaCaptureRequiresSecureConnection(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"MediaCaptureRequiresSecureConnection");
}

void APS5_VABI WKPreferencesSetInactiveMediaCaptureSteamRepromptIntervalInMinutes(const void* preferencesRef, double interval) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"InactiveMediaCaptureSteamRepromptIntervalInMinutes", static_cast<double>(interval));
}

double APS5_VABI WKPreferencesGetInactiveMediaCaptureSteamRepromptIntervalInMinutes(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetDouble(u"InactiveMediaCaptureSteamRepromptIntervalInMinutes");
}

void APS5_VABI WKPreferencesSetDataTransferItemsEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"DataTransferItemsEnabled", flag);
}

bool APS5_VABI WKPreferencesGetDataTransferItemsEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"DataTransferItemsEnabled");
}

void APS5_VABI WKPreferencesSetCustomPasteboardDataEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"CustomPasteboardDataEnabled", flag);
}

bool APS5_VABI WKPreferencesGetCustomPasteboardDataEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"CustomPasteboardDataEnabled");
}

void APS5_VABI WKPreferencesSetWebShareEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"WebShareEnabled", flag);
}

bool APS5_VABI WKPreferencesGetWebShareEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"WebShareEnabled");
}

void APS5_VABI WKPreferencesSetDownloadAttributeEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"DownloadAttributeEnabled", flag);
}

bool APS5_VABI WKPreferencesGetDownloadAttributeEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"DownloadAttributeEnabled");
}

void APS5_VABI WKPreferencesSetIntersectionObserverEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"IntersectionObserverEnabled", flag);
}

bool APS5_VABI WKPreferencesGetIntersectionObserverEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"IntersectionObserverEnabled");
}

void APS5_VABI WKPreferencesSetMenuItemElementEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"MenuItemElementEnabled", flag);
}

bool APS5_VABI WKPreferencesGetMenuItemElementEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"MenuItemElementEnabled");
}

void APS5_VABI WKPreferencesSetPaintTimingEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"PaintTimingEnabled", flag);
}

bool APS5_VABI WKPreferencesGetPaintTimingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"PaintTimingEnabled");
}

void APS5_VABI WKPreferencesSetIsAccessibilityIsolatedTreeEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"IsAccessibilityIsolatedTreeEnabled", flag);
}

bool APS5_VABI WKPreferencesGetIsAccessibilityIsolatedTreeEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"IsAccessibilityIsolatedTreeEnabled");
}

void APS5_VABI WKPreferencesSetFetchAPIKeepAliveEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"FetchAPIKeepAliveEnabled", flag);
}

bool APS5_VABI WKPreferencesGetFetchAPIKeepAliveEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"FetchAPIKeepAliveEnabled");
}

void APS5_VABI WKPreferencesSetAllowsPictureInPictureMediaPlayback(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"AllowsPictureInPictureMediaPlayback", enabled);
}

bool APS5_VABI WKPreferencesGetAllowsPictureInPictureMediaPlayback(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"AllowsPictureInPictureMediaPlayback");
}

bool APS5_VABI WKPreferencesGetApplePayEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ApplePayEnabled");
}

void APS5_VABI WKPreferencesSetApplePayEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ApplePayEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetApplePayCapabilityDisclosureAllowed(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ApplePayCapabilityDisclosureAllowed");
}

void APS5_VABI WKPreferencesSetApplePayCapabilityDisclosureAllowed(const void* preferencesRef, bool allowed) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ApplePayCapabilityDisclosureAllowed", allowed);
}

void APS5_VABI WKPreferencesSetLinkPreloadEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"LinkPreloadEnabled", flag);
}

bool APS5_VABI WKPreferencesGetLinkPreloadEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"LinkPreloadEnabled");
}

void APS5_VABI WKPreferencesSetMediaPreloadingEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"MediaPreloadingEnabled", flag);
}

bool APS5_VABI WKPreferencesGetMediaPreloadingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"MediaPreloadingEnabled");
}

void APS5_VABI WKPreferencesSetLargeImageAsyncDecodingEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"LargeImageAsyncDecodingEnabled", flag);
}

bool APS5_VABI WKPreferencesGetLargeImageAsyncDecodingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"LargeImageAsyncDecodingEnabled");
}

void APS5_VABI WKPreferencesSetAnimatedImageAsyncDecodingEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"AnimatedImageAsyncDecodingEnabled", flag);
}

bool APS5_VABI WKPreferencesGetAnimatedImageAsyncDecodingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"AnimatedImageAsyncDecodingEnabled");
}

void APS5_VABI WKPreferencesSetEncryptedMediaAPIEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"EncryptedMediaAPIEnabled", flag);
}

bool APS5_VABI WKPreferencesGetEncryptedMediaAPIEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"EncryptedMediaAPIEnabled");
}

void APS5_VABI WKPreferencesSetShouldSuppressKeyboardInputDuringProvisionalNavigation(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ShouldSuppressTextInputFromEditingDuringProvisionalNavigation", flag);
}

bool APS5_VABI WKPreferencesGetShouldSuppressKeyboardInputDuringProvisionalNavigation(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ShouldSuppressTextInputFromEditingDuringProvisionalNavigation");
}

void APS5_VABI WKPreferencesSetMediaUserGestureInheritsFromDocument(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"MediaUserGestureInheritsFromDocument", flag);
}

bool APS5_VABI WKPreferencesGetMediaUserGestureInheritsFromDocument(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"MediaUserGestureInheritsFromDocument");
}

void APS5_VABI WKPreferencesSetMediaContentTypesRequiringHardwareSupport(const void* preferencesRef, const void* codecs) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"MediaContentTypesRequiringHardwareSupport", StringFromRef(codecs, __func__));
}

const void* APS5_VABI WKPreferencesCopyMediaContentTypesRequiringHardwareSupport(const void* preferencesRef) {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(PreferencesFromRef(preferencesRef, __func__)->GetString(u"MediaContentTypesRequiringHardwareSupport").value_or(std::u16string())));
}

bool APS5_VABI WKPreferencesGetLegacyEncryptedMediaAPIEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"LegacyEncryptedMediaAPIEnabled");
}

void APS5_VABI WKPreferencesSetLegacyEncryptedMediaAPIEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"LegacyEncryptedMediaAPIEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetAllowMediaContentTypesRequiringHardwareSupportAsFallback(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"AllowMediaContentTypesRequiringHardwareSupportAsFallback");
}

void APS5_VABI WKPreferencesSetAllowMediaContentTypesRequiringHardwareSupportAsFallback(const void* preferencesRef, bool allow) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"AllowMediaContentTypesRequiringHardwareSupportAsFallback", allow);
}

void APS5_VABI WKPreferencesSetStorageAccessAPIEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"StorageAccessAPIEnabled", flag);
}

bool APS5_VABI WKPreferencesGetStorageAccessAPIEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"StorageAccessAPIEnabled");
}

void APS5_VABI WKPreferencesSetSyntheticEditingCommandsEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"SyntheticEditingCommandsEnabled", flag);
}

bool APS5_VABI WKPreferencesGetSyntheticEditingCommandsEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"SyntheticEditingCommandsEnabled");
}

void APS5_VABI WKPreferencesSetCSSOMViewScrollingAPIEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"CSSOMViewScrollingAPIEnabled", flag);
}

bool APS5_VABI WKPreferencesGetCSSOMViewScrollingAPIEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"CSSOMViewScrollingAPIEnabled");
}

void APS5_VABI WKPreferencesSetShouldAllowUserInstalledFonts(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ShouldAllowUserInstalledFonts", flag);
}

bool APS5_VABI WKPreferencesGetShouldAllowUserInstalledFonts(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ShouldAllowUserInstalledFonts");
}

void APS5_VABI WKPreferencesSetMediaCapabilitiesEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"MediaCapabilitiesEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetMediaCapabilitiesEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"MediaCapabilitiesEnabled");
}

void APS5_VABI WKPreferencesSetAllowCrossOriginSubresourcesToAskForCredentials(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"AllowCrossOriginSubresourcesToAskForCredentials", flag);
}

bool APS5_VABI WKPreferencesGetAllowCrossOriginSubresourcesToAskForCredentials(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"AllowCrossOriginSubresourcesToAskForCredentials");
}

void APS5_VABI WKPreferencesSetRestrictedHTTPResponseAccess(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"RestrictedHTTPResponseAccess", flag);
}

bool APS5_VABI WKPreferencesGetRestrictedHTTPResponseAccess(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"RestrictedHTTPResponseAccess");
}

void APS5_VABI WKPreferencesSetServerTimingEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ServerTimingEnabled", flag);
}

bool APS5_VABI WKPreferencesGetServerTimingEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ServerTimingEnabled");
}

void APS5_VABI WKPreferencesSetColorFilterEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ColorFilterEnabled", flag);
}

bool APS5_VABI WKPreferencesGetColorFilterEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ColorFilterEnabled");
}

void APS5_VABI WKPreferencesSetProcessSwapOnNavigationEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ProcessSwapOnCrossSiteNavigationEnabled", flag);
}

bool APS5_VABI WKPreferencesGetProcessSwapOnNavigationEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ProcessSwapOnCrossSiteNavigationEnabled");
}

void APS5_VABI WKPreferencesSetPunchOutWhiteBackgroundsInDarkMode(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"PunchOutWhiteBackgroundsInDarkMode", flag);
}

bool APS5_VABI WKPreferencesGetPunchOutWhiteBackgroundsInDarkMode(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"PunchOutWhiteBackgroundsInDarkMode");
}

void APS5_VABI WKPreferencesSetCaptureAudioInUIProcessEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"CaptureAudioInUIProcessEnabled", flag);
}

bool APS5_VABI WKPreferencesGetCaptureAudioInUIProcessEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"CaptureAudioInUIProcessEnabled");
}

void APS5_VABI WKPreferencesSetCaptureAudioInGPUProcessEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"CaptureAudioInGPUProcessEnabled", flag);
}

bool APS5_VABI WKPreferencesGetCaptureAudioInGPUProcessEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"CaptureAudioInGPUProcessEnabled");
}

void APS5_VABI WKPreferencesSetCaptureVideoInUIProcessEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"CaptureVideoInUIProcessEnabled", flag);
}

bool APS5_VABI WKPreferencesGetCaptureVideoInUIProcessEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"CaptureVideoInUIProcessEnabled");
}

void APS5_VABI WKPreferencesSetCaptureVideoInGPUProcessEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"CaptureVideoInGPUProcessEnabled", flag);
}

bool APS5_VABI WKPreferencesGetCaptureVideoInGPUProcessEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"CaptureVideoInGPUProcessEnabled");
}

void APS5_VABI WKPreferencesSetReferrerPolicyAttributeEnabled(const void* preferencesRef, bool flag) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ReferrerPolicyAttributeEnabled", flag);
}

bool APS5_VABI WKPreferencesGetReferrerPolicyAttributeEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ReferrerPolicyAttributeEnabled");
}

bool APS5_VABI WKPreferencesGetRemotePlaybackEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"RemotePlaybackEnabled");
}

void APS5_VABI WKPreferencesSetRemotePlaybackEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"RemotePlaybackEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetShouldUseServiceWorkerShortTimeout(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"ShouldUseServiceWorkerShortTimeout");
}

void APS5_VABI WKPreferencesSetShouldUseServiceWorkerShortTimeout(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"ShouldUseServiceWorkerShortTimeout", enabled);
}

void APS5_VABI WKPreferencesSetAVFoundationNSURLSessionEnabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V616, preferencesRef, __func__, u"AVFoundationNSURLSessionEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetAVFoundationNSURLSessionEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V616, preferencesRef, __func__, u"AVFoundationNSURLSessionEnabled", true);
}

void APS5_VABI WKPreferencesSetPrivateBrowsingEnabled(const void*, bool) {
}

bool APS5_VABI WKPreferencesGetPrivateBrowsingEnabled(const void*) {
    return false;
}

void APS5_VABI WKPreferencesSetIgnoreViewportScalingConstraints(const void*, bool) {
}

bool APS5_VABI WKPreferencesGetIgnoreViewportScalingConstraints(const void*) {
    return false;
}

void APS5_VABI WKPreferencesSetKeygenElementEnabled(const void* preferencesRef, bool enabled) {
    if (preferencesRef && NKWebKit::ProgramWebKitVersion() < NKWebKit::WebKitVersion::V616) PreferencesFromRef(preferencesRef, __func__)->SetInternalDebugFeature(u"KeygenElementEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetKeygenElementEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V616, preferencesRef, __func__, u"KeygenElementEnabled", false);
}

void APS5_VABI WKPreferencesSetNewBlockInsideInlineModelEnabled(const void*, bool) {
}

bool APS5_VABI WKPreferencesGetNewBlockInsideInlineModelEnabled(const void*) {
    return false;
}

void APS5_VABI WKPreferencesSetLongMousePressEnabled(const void*, bool) {
}

bool APS5_VABI WKPreferencesGetLongMousePressEnabled(const void*) {
    return false;
}

void APS5_VABI WKPreferencesSetAntialiasedFontDilationEnabled(const void*, bool) {
}

bool APS5_VABI WKPreferencesGetAntialiasedFontDilationEnabled(const void*) {
    return false;
}

void APS5_VABI WKPreferencesSetHixie76WebSocketProtocolEnabled(const void*, bool) {
}

bool APS5_VABI WKPreferencesGetHixie76WebSocketProtocolEnabled(const void*) {
    return false;
}

void APS5_VABI WKPreferencesSetFetchAPIEnabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"FetchAPIEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetFetchAPIEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"FetchAPIEnabled", true);
}

void APS5_VABI WKPreferencesSetIsSecureContextAttributeEnabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"IsSecureContextAttributeEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetIsSecureContextAttributeEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"IsSecureContextAttributeEnabled", true);
}

void APS5_VABI WKPreferencesSetUserTimingEnabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"UserTimingEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetUserTimingEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"UserTimingEnabled", true);
}

void APS5_VABI WKPreferencesSetResourceTimingEnabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"ResourceTimingEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetResourceTimingEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"ResourceTimingEnabled", true);
}

void APS5_VABI WKPreferencesSetCrossOriginResourcePolicyEnabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"CrossOriginResourcePolicyEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetCrossOriginResourcePolicyEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"CrossOriginResourcePolicyEnabled", true);
}

void APS5_VABI WKPreferencesSetSubpixelCSSOMElementMetricsEnabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"SubpixelCSSOMElementMetricsEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetSubpixelCSSOMElementMetricsEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"SubpixelCSSOMElementMetricsEnabled", false);
}

void APS5_VABI WKPreferencesSetWebSQLDisabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"WebSQLDisabled", enabled);
}

bool APS5_VABI WKPreferencesGetWebSQLDisabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"WebSQLDisabled", true);
}

void APS5_VABI WKPreferencesSetXSSAuditorEnabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"XSSAuditorEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetXSSAuditorEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V613, preferencesRef, __func__, u"XSSAuditorEnabled", false);
}

void APS5_VABI WKPreferencesSetJavaEnabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V616, preferencesRef, __func__, u"JavaEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetJavaEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V616, preferencesRef, __func__, u"JavaEnabled", false);
}

void APS5_VABI WKPreferencesSetJavaEnabledForLocalFiles(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V616, preferencesRef, __func__, u"JavaEnabledForLocalFiles", enabled);
}

bool APS5_VABI WKPreferencesGetJavaEnabledForLocalFiles(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V616, preferencesRef, __func__, u"JavaEnabledForLocalFiles", false);
}

void APS5_VABI WKPreferencesSetPaginateDuringLayoutEnabled(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V616, preferencesRef, __func__, u"PaginateDuringLayoutEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetPaginateDuringLayoutEnabled(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V616, preferencesRef, __func__, u"PaginateDuringLayoutEnabled", false);
}

void APS5_VABI WKPreferencesSetLoadsSiteIconsIgnoringImageLoadingPreference(const void* preferencesRef, bool enabled) {
    SetBefore(NKWebKit::WebKitVersion::V616, preferencesRef, __func__, u"LoadsSiteIconsIgnoringImageLoadingPreference", enabled);
}

bool APS5_VABI WKPreferencesGetLoadsSiteIconsIgnoringImageLoadingPreference(const void* preferencesRef) {
    return GetBefore(NKWebKit::WebKitVersion::V616, preferencesRef, __func__, u"LoadsSiteIconsIgnoringImageLoadingPreference", false);
}

void APS5_VABI WKPreferencesSetMediaPlayable(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"MediaPlayable", enabled);
}

bool APS5_VABI WKPreferencesGetMediaPlayable(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"MediaPlayable");
}

bool APS5_VABI WKPreferencesGetAccessibilityObjectModelEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"AccessibilityObjectModelEnabled");
}

void APS5_VABI WKPreferencesSetAccessibilityObjectModelEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"AccessibilityObjectModelEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetAriaReflectionEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"AriaReflectionEnabled");
}

void APS5_VABI WKPreferencesSetAriaReflectionEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"AriaReflectionEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetIsITPDatabaseEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"IsITPDatabaseEnabled");
}

void APS5_VABI WKPreferencesSetIsITPDatabaseEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"IsITPDatabaseEnabled", enabled);
}

bool APS5_VABI WKPreferencesGetIsNSURLSessionWebSocketEnabled(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"IsNSURLSessionWebSocketEnabled");
}

void APS5_VABI WKPreferencesSetIsNSURLSessionWebSocketEnabled(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"IsNSURLSessionWebSocketEnabled", enabled);
}

bool APS5_VABI WKPreferencesUseLegacyTextAlignPositionedElementBehavior(const void* preferencesRef) {
    return PreferencesFromRef(preferencesRef, __func__)->GetBool(u"UseLegacyTextAlignPositionedElementBehavior");
}

void APS5_VABI WKPreferencesSetUseLegacyTextAlignPositionedElementBehavior(const void* preferencesRef, bool enabled) {
    PreferencesFromRef(preferencesRef, __func__)->Set(u"UseLegacyTextAlignPositionedElementBehavior", enabled);
}

void APS5_VABI WKPreferencesSetApplicationChromeModeEnabled(const void*, bool) {
}

bool APS5_VABI WKPreferencesGetApplicationChromeModeEnabled(const void*) {
    return false;
}

}
