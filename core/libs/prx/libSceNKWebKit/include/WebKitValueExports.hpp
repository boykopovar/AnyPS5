#pragma once

#include "SceTypes.hpp"
#include "prx/libSceJsc/include/Api.hpp"
#include <cstddef>
#include <cstdint>

namespace NKWebKit {
struct PointValue;
struct SizeValue;
struct RectValue;
struct OpaqueJSContext;
struct OpaqueJSValue;
using JSContextRef = const OpaqueJSContext*;
using JSValueRef = const OpaqueJSValue*;
struct WKGeolocationProviderBase;
}

struct WKContextStatistics {
    std::uint32_t wkViewCount;
    std::uint32_t wkPageCount;
    std::uint32_t wkFrameCount;
};

extern "C" {

typedef void (APS5_VABI *WKResultErrorFunction)(const void* result, const void* error, void* context);
typedef void (APS5_VABI *WKUserContentExtensionStoreFunction)(const void* filter, std::uint32_t error, void* context);

std::uint32_t APS5_VABI WKAXObjectGetTypeID();
const void* APS5_VABI WKAXObjectCopyTitle(const void* objectRef);
const void* APS5_VABI WKAXObjectCopyDescription(const void* objectRef);
const void* APS5_VABI WKAXObjectCopyHelpText(const void* objectRef);
const void* APS5_VABI WKAXObjectCopyURL(const void* objectRef);
std::uint32_t APS5_VABI WKAXObjectButtonState(const void* objectRef);
std::uint32_t APS5_VABI WKAXObjectRole(const void* objectRef);
void APS5_VABI WKApplicationCacheManagerDeleteAllEntries(const void* managerRef);
void APS5_VABI WKApplicationCacheManagerDeleteEntriesForOrigin(const void* managerRef, const void* originRef);
void APS5_VABI WKApplicationCacheManagerGetApplicationCacheOrigins(const void* managerRef, void* context, WKResultErrorFunction callback);
std::uint32_t APS5_VABI WKApplicationCacheManagerGetTypeID();
void APS5_VABI WKArrayAppendItem(void* arrayRef, const void* itemRef);
const void* APS5_VABI WKArrayCreate(const void** values, std::size_t numberOfValues);
const void* APS5_VABI WKArrayCreateAdoptingValues(const void** values, std::size_t numberOfValues);
const void* APS5_VABI WKArrayGetItemAtIndex(const void* arrayRef, std::size_t index);
std::size_t APS5_VABI WKArrayGetSize(const void* arrayRef);
std::uint32_t APS5_VABI WKArrayGetTypeID();
void APS5_VABI WKArrayRemoveItemAtIndex(void* arrayRef, std::size_t index);
const void* APS5_VABI WKAuthenticationChallengCopyRequestURL(const void* authenticationChallengeRef);
std::uint32_t APS5_VABI WKAuthenticationChallengeGetTypeID();
const void* APS5_VABI WKAuthenticationChallengeGetDecisionListener(const void* authenticationChallengeRef);
int APS5_VABI WKAuthenticationChallengeGetPreviousFailureCount(const void* authenticationChallengeRef);
const void* APS5_VABI WKAuthenticationChallengeGetProposedCredential(const void* authenticationChallengeRef);
const void* APS5_VABI WKAuthenticationChallengeGetProtectionSpace(const void* authenticationChallengeRef);
bool APS5_VABI WKAuthenticationChallengeIsForMainResource(const void* authenticationChallengeRef);
bool APS5_VABI WKAuthenticationChallengeIsInMainFrame(const void* authenticationChallengeRef);
void APS5_VABI WKAuthenticationDecisionListenerCancel(const void* decisionListenerRef);
std::uint32_t APS5_VABI WKAuthenticationDecisionListenerGetTypeID();
void APS5_VABI WKAuthenticationDecisionListenerRejectProtectionSpaceAndContinue(const void* decisionListenerRef);
void APS5_VABI WKAuthenticationDecisionListenerUseCredential(const void* decisionListenerRef, const void* credentialRef);
void APS5_VABI WKBackForwardListClear(const void* listRef);
const void* APS5_VABI WKBackForwardListCopyBackListWithLimit(const void* listRef, std::uint32_t limit);
const void* APS5_VABI WKBackForwardListCopyForwardListWithLimit(const void* listRef, std::uint32_t limit);
const void* APS5_VABI WKBackForwardListGetBackItem(const void* listRef);
std::uint32_t APS5_VABI WKBackForwardListGetBackListCount(const void* listRef);
const void* APS5_VABI WKBackForwardListGetCurrentItem(const void* listRef);
const void* APS5_VABI WKBackForwardListGetForwardItem(const void* listRef);
std::uint32_t APS5_VABI WKBackForwardListGetForwardListCount(const void* listRef);
const void* APS5_VABI WKBackForwardListGetItemAtIndex(const void* listRef, int index);
std::uint32_t APS5_VABI WKBackForwardListGetTypeID();
const void* APS5_VABI WKBackForwardListItemCopyOriginalURL(const void* itemRef);
const void* APS5_VABI WKBackForwardListItemCopyTitle(const void* itemRef);
const void* APS5_VABI WKBackForwardListItemCopyURL(const void* itemRef);
std::uint32_t APS5_VABI WKBackForwardListItemGetTypeID();
const void* APS5_VABI WKBooleanCreate(bool value);
std::uint32_t APS5_VABI WKBooleanGetTypeID();
bool APS5_VABI WKBooleanGetValue(const void* booleanRef);
std::uint32_t APS5_VABI WKBundleBackForwardListGetTypeID();
std::uint32_t APS5_VABI WKBundleBackForwardListItemGetTypeID();
std::uint32_t APS5_VABI WKBundleDOMWindowExtensionGetTypeID();
const void* APS5_VABI WKBundleDOMWindowExtensionCreate(const void* frameRef, const void* scriptWorldRef);
const void* APS5_VABI WKBundleDOMWindowExtensionGetFrame(const void* extensionRef);
const void* APS5_VABI WKBundleDOMWindowExtensionGetScriptWorld(const void* extensionRef);
bool APS5_VABI WKBundleFrameAllowsFollowingLink(const void* frameRef, const void* urlRef);
bool APS5_VABI WKBundleFrameCallShouldCloseOnWebView(const void* frameRef);
void APS5_VABI WKBundleFrameClearOpener(const void* frameRef);
bool APS5_VABI WKBundleFrameContainsAnyFormControls(const void* frameRef);
bool APS5_VABI WKBundleFrameContainsAnyFormElements(const void* frameRef);
const void* APS5_VABI WKBundleFrameCopyCounterValue(const void* frameRef, const void* nodeHandleRef);
const void* APS5_VABI WKBundleFrameCopyInnerText(const void* frameRef);
const void* APS5_VABI WKBundleFrameCopyLayerTreeAsText(const void* frameRef);
const void* APS5_VABI WKBundleFrameCopyMIMETypeForResourceWithURL(const void* frameRef, const void* urlRef);
const void* APS5_VABI WKBundleFrameCopySuggestedFilenameForResourceWithURL(const void* frameRef, const void* urlRef);
const void* APS5_VABI WKBundleFrameCreateHitTestResult(const void* frameRef, NKWebKit::PointValue point);
void APS5_VABI WKBundleFrameFocus(const void* frameRef);
NKWebKit::RectValue APS5_VABI WKBundleFrameGetContentBounds(const void* frameRef);
bool APS5_VABI WKBundleFrameGetDocumentBackgroundColor(const void* frameRef, double* red, double* green, double* blue, double* alpha);
NKWebKit::SizeValue APS5_VABI WKBundleFrameGetScrollOffset(const void* frameRef);
std::uint32_t APS5_VABI WKBundleFrameGetTypeID();
NKWebKit::RectValue APS5_VABI WKBundleFrameGetVisibleContentBounds(const void* frameRef);
NKWebKit::RectValue APS5_VABI WKBundleFrameGetVisibleContentBoundsExcludingScrollbars(const void* frameRef);
bool APS5_VABI WKBundleFrameHasHorizontalScrollbar(const void* frameRef);
bool APS5_VABI WKBundleFrameHasVerticalScrollbar(const void* frameRef);
void APS5_VABI WKBundleFrameSetAccessibleName(const void* frameRef, const void* accessibleNameRef);
void APS5_VABI WKBundleFrameSetTextDirection(const void* frameRef, const void* directionRef);
std::uint32_t APS5_VABI WKBundleGetTypeID();
void APS5_VABI WKBundleAddOriginAccessAllowListEntry(const void* bundleRef, const void* sourceOriginRef, const void* destinationProtocolRef, const void* destinationHostRef, bool allowDestinationSubdomains);
void APS5_VABI WKBundleClearHistoryForTesting(const void* bundleRef);
void APS5_VABI WKBundleClearResourceLoadStatistics(const void* bundleRef);
std::size_t APS5_VABI WKBundleGetJavaScriptObjectsCount(const void* bundleRef);
bool APS5_VABI WKBundleIsPageBoxVisible(const void* bundleRef, const void* frameRef, int pageIndex);
int APS5_VABI WKBundleNumberOfPages(const void* bundleRef, const void* frameRef, double pageWidthInPixels, double pageHeightInPixels);
void APS5_VABI WKBundleReleaseMemory(const void* bundleRef);
void APS5_VABI WKBundleRemoveOriginAccessAllowListEntry(const void* bundleRef, const void* sourceOriginRef, const void* destinationProtocolRef, const void* destinationHostRef, bool allowDestinationSubdomains);
void APS5_VABI WKBundleResetOriginAccessAllowLists(const void* bundleRef);
void APS5_VABI WKBundleResourceLoadStatisticsNotifyObserver(const void* bundleRef);
std::uint32_t APS5_VABI WKBundleHitTestResultGetTypeID();
const void* APS5_VABI WKBundleHitTestResultCopyAbsoluteImageURL(const void* hitTestResultRef);
const void* APS5_VABI WKBundleHitTestResultCopyAbsoluteLinkURL(const void* hitTestResultRef);
const void* APS5_VABI WKBundleHitTestResultCopyAbsoluteMediaURL(const void* hitTestResultRef);
const void* APS5_VABI WKBundleHitTestResultCopyAbsolutePDFURL(const void* hitTestResultRef);
const void* APS5_VABI WKBundleHitTestResultCopyLinkLabel(const void* hitTestResultRef);
const void* APS5_VABI WKBundleHitTestResultCopyLinkTitle(const void* hitTestResultRef);
const void* APS5_VABI WKBundleHitTestResultCopyLinkSuggestedFilename(const void* hitTestResultRef);
bool APS5_VABI WKBundleHitTestResultGetIsSelected(const void* hitTestResultRef);
std::uint32_t APS5_VABI WKBundleHitTestResultGetMediaType(const void* hitTestResultRef);
bool APS5_VABI WKBundleHitTestResultIsDownloadableMedia(const void* hitTestResultRef);
bool APS5_VABI WKBundleHitTestResultMediaHasAudio(const void* hitTestResultRef);
bool APS5_VABI WKBundleHitTestResultMediaIsInFullscreen(const void* hitTestResultRef);
const void* APS5_VABI WKBundleHitTestResultCopyNodeHandle(const void* hitTestResultRef);
const void* APS5_VABI WKBundleHitTestResultCopyURLElementHandle(const void* hitTestResultRef);
NKWebKit::RectValue APS5_VABI WKBundleHitTestResultGetImageRect(const void* hitTestResultRef);
const void* APS5_VABI WKBundleHitTestResultCopyImage(const void* hitTestResultRef);
const void* APS5_VABI WKBundleHitTestResultGetFrame(const void* hitTestResultRef);
const void* APS5_VABI WKBundleHitTestResultGetTargetFrame(const void* hitTestResultRef);
std::uint32_t APS5_VABI WKBundleInspectorGetTypeID();
void APS5_VABI WKBundleInspectorClose(const void* inspectorRef);
void APS5_VABI WKBundleInspectorEvaluateScriptForTest(const void* inspectorRef, const void* scriptRef);
void APS5_VABI WKBundleInspectorSetPageProfilingEnabled(const void* inspectorRef, bool enabled);
void APS5_VABI WKBundleInspectorShow(const void* inspectorRef);
std::uint32_t APS5_VABI WKBundleNavigationActionGetTypeID();
std::uint32_t APS5_VABI WKBundleNodeHandleGetTypeID();
const void* APS5_VABI WKBundleNodeHandleCopyDocument(const void* nodeHandleRef);
const void* APS5_VABI WKBundleNodeHandleCopyDocumentFrame(const void* nodeHandleRef);
const void* APS5_VABI WKBundleNodeHandleCopyHTMLIFrameElementContentFrame(const void* nodeHandleRef);
void APS5_VABI WKBundleNodeHandleSetHTMLInputElementAutoFillAvailable(const void* nodeHandleRef, bool autoFillAvailable);
void APS5_VABI WKBundleNodeHandleSetHTMLInputElementAutoFilled(const void* nodeHandleRef, bool autoFilled);
void APS5_VABI WKBundleNodeHandleSetHTMLInputElementAutofilled(const void* nodeHandleRef, bool autofilled);
void APS5_VABI WKBundleNodeHandleSetHTMLInputElementAutoFilledAndViewable(const void* nodeHandleRef, bool autoFilledAndViewable);
void APS5_VABI WKBundleNodeHandleSetHTMLInputElementSpellcheckEnabled(const void* nodeHandleRef, bool enabled);
void APS5_VABI WKBundleNodeHandleSetHTMLInputElementValueForUser(const void* nodeHandleRef, const void* valueRef);
bool APS5_VABI WKBundleNodeHandleGetHTMLInputElementLastChangeWasUserEdit(const void* nodeHandleRef);
bool APS5_VABI WKBundleNodeHandleGetHTMLTextAreaElementLastChangeWasUserEdit(const void* nodeHandleRef);
void APS5_VABI WKBundleNodeHandleSetHTMLInputElementAutoFillButtonEnabledWithButtonType(const void* nodeHandleRef, std::uint8_t autoFillButtonType);
std::uint8_t APS5_VABI WKBundleNodeHandleGetHTMLInputElementAutoFillButtonType(const void* nodeHandleRef);
std::uint8_t APS5_VABI WKBundleNodeHandleGetHTMLInputElementLastAutoFillButtonType(const void* nodeHandleRef);
NKWebKit::RectValue APS5_VABI WKBundleNodeHandleGetElementBounds(const void* nodeHandleRef);
std::uint32_t APS5_VABI WKBundlePageGetTypeID();
const void* APS5_VABI WKBundlePageGetInspector(const void* pageRef);
bool APS5_VABI WKBundlePageCanShowMIMEType(const void* pageRef, const void* mimeTypeRef);
double APS5_VABI WKBundlePageGetBackingScaleFactor(const void* pageRef);
bool APS5_VABI WKBundlePageIsControlledByAutomation(const void* pageRef);
bool APS5_VABI WKBundlePageIsSuspended(const void* pageRef);
bool APS5_VABI WKBundlePageIsUsingEphemeralSession(const void* pageRef);
std::uint64_t APS5_VABI WKBundlePageGetRenderTreeSize(const void* pageRef);
bool APS5_VABI WKBundlePageHasComposition(const void* pageRef);
void APS5_VABI WKBundlePageDidEnterFullScreen(const void* pageRef);
void APS5_VABI WKBundlePageDidExitFullScreen(const void* pageRef);
void APS5_VABI WKBundlePageWillEnterFullScreen(const void* pageRef);
void APS5_VABI WKBundlePageWillExitFullScreen(const void* pageRef);
void APS5_VABI WKBundlePageSetBottomOverhangImage(const void* pageRef, const void* imageRef);
void APS5_VABI WKBundlePageSetTopOverhangImage(const void* pageRef, const void* imageRef);
void APS5_VABI WKBundlePageSetPaintedObjectsCounterThreshold(const void* pageRef, std::uint64_t threshold);
bool APS5_VABI WKBundlePageHasLocalDataForURL(const void* pageRef, const void* urlRef);
bool APS5_VABI WKBundlePageIsUsingDarkAppearance(const void* pageRef);
void APS5_VABI WKBundlePageSetUseDarkAppearance(const void* pageRef, bool useDarkAppearance);
std::uint32_t APS5_VABI WKBundlePageOverlayGetTypeID();
std::uint32_t APS5_VABI WKBundleRangeHandleGetTypeID();
std::uint32_t APS5_VABI WKBundleScriptWorldGetTypeID();
const void* APS5_VABI WKBundleScriptWorldCreateWorld();
const void* APS5_VABI WKBundleScriptWorldNormalWorld();
const void* APS5_VABI WKBundleScriptWorldCopyName(const void* worldRef);
void APS5_VABI WKBundleScriptWorldClearWrappers(const void* worldRef);
void APS5_VABI WKBundleScriptWorldMakeAllShadowRootsOpen(const void* worldRef);
void APS5_VABI WKBundleScriptWorldDisableOverrideBuiltinsBehavior(const void* worldRef);
const void* APS5_VABI WKCertificateInfoCopyCertificateAtIndex(const void* certificateInfoRef, std::size_t index);
const void* APS5_VABI WKCertificateInfoCopyVerificationErrorDescription(const void* certificateInfoRef);
const void* APS5_VABI WKCertificateInfoCreateWithCertficateChain(const void* certificateChainRef);
std::size_t APS5_VABI WKCertificateInfoGetCertificateChainSize(const void* certificateInfoRef);
std::uint32_t APS5_VABI WKCertificateInfoGetTypeID();
int APS5_VABI WKCertificateInfoGetVerificationError(const void* certificateInfoRef);
std::uint32_t APS5_VABI WKConnectionGetTypeID();
const void* APS5_VABI WKContextCreate();
const void* APS5_VABI WKContextCreateWithConfiguration(const void* configurationRef);
const void* APS5_VABI WKContextCreateWithInjectedBundlePath(const void* pathRef);
const void* APS5_VABI WKContextGetGeolocationManager(const void* contextRef);
void APS5_VABI WKContextGetGlobalStatistics(WKContextStatistics* statistics);
std::uint32_t APS5_VABI WKContextGetTypeID();
bool APS5_VABI WKContextGetUsesSingleWebProcess(const void* contextRef);
std::uint32_t APS5_VABI WKContextMenuItemGetTypeID();
void APS5_VABI WKContextSetUsesSingleWebProcess(const void* contextRef, bool usesSingleWebProcess);
std::uint32_t APS5_VABI WKCookieManagerGetTypeID();
std::uint32_t APS5_VABI WKCredentialGetTypeID();
const void* APS5_VABI WKDataCreate(const unsigned char* bytes, std::size_t size);
const unsigned char* APS5_VABI WKDataGetBytes(const void* dataRef);
std::size_t APS5_VABI WKDataGetSize(const void* dataRef);
std::uint32_t APS5_VABI WKDataGetTypeID();
const void* APS5_VABI WKDictionaryCopyKeys(const void* dictionaryRef);
const void* APS5_VABI WKDictionaryCreate(const void** keys, const void** values, std::size_t numberOfValues);
const void* APS5_VABI WKDictionaryGetItemForKey(const void* dictionaryRef, const void* keyRef);
std::size_t APS5_VABI WKDictionaryGetSize(const void* dictionaryRef);
std::uint32_t APS5_VABI WKDictionaryGetTypeID();
bool APS5_VABI WKDictionarySetItem(void* dictionaryRef, const void* keyRef, const void* itemRef);
const void* APS5_VABI WKDoubleCreate(double value);
std::uint32_t APS5_VABI WKDoubleGetTypeID();
double APS5_VABI WKDoubleGetValue(const void* doubleRef);
void APS5_VABI WKDownloadCancel(const void* downloadRef);
const void* APS5_VABI WKDownloadCopyRedirectChain(const void* downloadRef);
const void* APS5_VABI WKDownloadCopyRequest(const void* downloadRef);
std::uint64_t APS5_VABI WKDownloadGetID(const void* downloadRef);
const void* APS5_VABI WKDownloadGetOriginatingPage(const void* downloadRef);
const void* APS5_VABI WKDownloadGetResumeData(const void* downloadRef);
std::uint32_t APS5_VABI WKDownloadGetTypeID();
bool APS5_VABI WKDownloadGetWasUserInitiated(const void* downloadRef);
const void* APS5_VABI WKErrorCopyWKErrorDomain();
std::uint32_t APS5_VABI WKErrorGetTypeID();
std::uint32_t APS5_VABI WKFormSubmissionListenerGetTypeID();
void APS5_VABI WKFormSubmissionListenerContinue(const void* listenerRef);
std::uint32_t APS5_VABI WKFrameGetTypeID();
std::uint64_t APS5_VABI WKFrameHandleGetFrameID(const void* frameHandleRef);
bool APS5_VABI WKFrameCanProvideSource(const void* frameRef);
bool APS5_VABI WKFrameCanShowMIMEType(const void* frameRef, const void* mimeTypeRef);
const void* APS5_VABI WKFrameCopyMIMEType(const void* frameRef);
const void* APS5_VABI WKFrameCopyProvisionalURL(const void* frameRef);
const void* APS5_VABI WKFrameCopyTitle(const void* frameRef);
const void* APS5_VABI WKFrameCopyURL(const void* frameRef);
const void* APS5_VABI WKFrameCopyUnreachableURL(const void* frameRef);
const void* APS5_VABI WKFrameCreateFrameHandle(const void* frameRef);
std::uint32_t APS5_VABI WKFrameGetFrameLoadState(const void* frameRef);
bool APS5_VABI WKFrameIsDisplayingMarkupDocument(const void* frameRef);
bool APS5_VABI WKFrameIsDisplayingStandaloneImageDocument(const void* frameRef);
bool APS5_VABI WKFrameIsMainFrame(const void* frameRef);
bool APS5_VABI WKFrameIsFrameSet(const void* frameRef);
std::uint32_t APS5_VABI WKFrameHandleGetTypeID();
std::uint32_t APS5_VABI WKFrameInfoGetTypeID();
const void* APS5_VABI WKFrameInfoCreateFrameHandleRef(const void* frameInfoRef);
void APS5_VABI WKFramePolicyListenerDownload(const void* policyListenerRef);
std::uint32_t APS5_VABI WKFramePolicyListenerGetTypeID();
void APS5_VABI WKFramePolicyListenerIgnore(const void* policyListenerRef);
void APS5_VABI WKFramePolicyListenerUse(const void* policyListenerRef);
void APS5_VABI WKFramePolicyListenerUseInNewProcess(const void* policyListenerRef);
void APS5_VABI WKFramePolicyListenerUseInNewProcessWithPolicies(const void* policyListenerRef, const void* websitePoliciesRef);
void APS5_VABI WKFramePolicyListenerUseWithPolicies(const void* policyListenerRef, const void* websitePoliciesRef);
std::uint32_t APS5_VABI WKGeolocationManagerGetTypeID();
void APS5_VABI WKGeolocationManagerProviderDidChangePosition(const void* managerRef, const void* positionRef);
void APS5_VABI WKGeolocationManagerProviderDidFailToDeterminePosition(const void* managerRef);
void APS5_VABI WKGeolocationManagerProviderDidFailToDeterminePositionWithErrorMessage(const void* managerRef, const void* errorMessageRef);
void APS5_VABI WKGeolocationManagerSetProvider(const void* managerRef, const NKWebKit::WKGeolocationProviderBase* provider);
void APS5_VABI WKGeolocationPermissionRequestAllow(const void* permissionRequestRef);
void APS5_VABI WKGeolocationPermissionRequestDeny(const void* permissionRequestRef);
std::uint32_t APS5_VABI WKGeolocationPermissionRequestGetTypeID();
std::uint32_t APS5_VABI WKGeolocationPositionGetTypeID();
std::uint32_t APS5_VABI WKGetTypeID(const void* object);
std::uint32_t APS5_VABI WKHTTPCookieStoreGetTypeID();
const void* APS5_VABI WKHitTestResultCopyAbsoluteImageURL(const void* hitTestResultRef);
const void* APS5_VABI WKHitTestResultCopyAbsoluteLinkURL(const void* hitTestResultRef);
const void* APS5_VABI WKHitTestResultCopyAbsoluteMediaURL(const void* hitTestResultRef);
const void* APS5_VABI WKHitTestResultCopyAbsolutePDFURL(const void* hitTestResultRef);
const void* APS5_VABI WKHitTestResultCopyLinkLabel(const void* hitTestResultRef);
const void* APS5_VABI WKHitTestResultCopyLinkTitle(const void* hitTestResultRef);
const void* APS5_VABI WKHitTestResultCopyLookupText(const void* hitTestResultRef);
NKWebKit::RectValue APS5_VABI WKHitTestResultGetElementBoundingBox(const void* hitTestResultRef);
std::uint32_t APS5_VABI WKHitTestResultGetTypeID();
bool APS5_VABI WKHitTestResultIsContentEditable(const void* hitTestResultRef);
void APS5_VABI WKIconDatabaseCheckIntegrityBeforeOpening(const void* iconDatabaseRef);
void APS5_VABI WKIconDatabaseClose(const void* iconDatabaseRef);
const void* APS5_VABI WKIconDatabaseCopyIconDataForPageURL(const void* iconDatabaseRef, const void* pageURLRef);
const void* APS5_VABI WKIconDatabaseCopyIconURLForPageURL(const void* iconDatabaseRef, const void* pageURLRef);
void APS5_VABI WKIconDatabaseEnableDatabaseCleanup(const void* iconDatabaseRef);
std::uint32_t APS5_VABI WKIconDatabaseGetTypeID();
void APS5_VABI WKIconDatabaseReleaseIconForURL(const void* iconDatabaseRef, const void* pageURLRef);
void APS5_VABI WKIconDatabaseRemoveAllIcons(const void* iconDatabaseRef);
void APS5_VABI WKIconDatabaseRetainIconForURL(const void* iconDatabaseRef, const void* pageURLRef);
void APS5_VABI WKIconDatabaseSetIconDataForIconURL(const void* iconDatabaseRef, const void* iconDataRef, const void* iconURLRef);
void APS5_VABI WKIconDatabaseSetIconDatabaseClient(const void* iconDatabaseRef, const void* client);
void APS5_VABI WKIconDatabaseSetIconURLForPageURL(const void* iconDatabaseRef, const void* iconURLRef, const void* pageURLRef);
const void* APS5_VABI WKImageCreate(NKWebKit::SizeValue size, unsigned options);
NKWebKit::SizeValue APS5_VABI WKImageGetSize(const void* imageRef);
std::uint32_t APS5_VABI WKImageGetTypeID();
void APS5_VABI WKInspectorAttach(const void* inspectorRef);
void APS5_VABI WKInspectorClose(const void* inspectorRef);
void APS5_VABI WKInspectorConnect(const void* inspectorRef);
void APS5_VABI WKInspectorDetach(const void* inspectorRef);
enum WKInputLanguage : int {
    InputLanguageUndefined = -1,

    INPUT_LANGUAGE_DANISH,
    INPUT_LANGUAGE_GERMAN,
    INPUT_LANGUAGE_ENGLISH_US,
    INPUT_LANGUAGE_SPANISH,
    INPUT_LANGUAGE_FRENCH,
    INPUT_LANGUAGE_ITALIAN,
    INPUT_LANGUAGE_DUTCH,
    INPUT_LANGUAGE_NORWEGIAN,
    INPUT_LANGUAGE_POLISH,
    INPUT_LANGUAGE_PORTUGUESE_PT,
    INPUT_LANGUAGE_RUSSIAN,
    INPUT_LANGUAGE_FINNISH,
    INPUT_LANGUAGE_SWEDISH,
    INPUT_LANGUAGE_JAPANESE,
    INPUT_LANGUAGE_KOREAN,
    INPUT_LANGUAGE_SIMPLIFIED_CHINESE,
    INPUT_LANGUAGE_TRADITIONAL_CHINESE,
    INPUT_LANGUAGE_PORTUGUESE_BR,
    INPUT_LANGUAGE_ENGLISH_GB,
    INPUT_LANGUAGE_TURKISH,
    INPUT_LANGUAGE_SPANISH_LATIN_AMERICA,
    INPUT_LANGUAGE_ARABIC,
    INPUT_LANGUAGE_CANADIAN_FRENCH,
    INPUT_LANGUAGE_THAI,
    INPUT_LANGUAGE_CZECH,
    INPUT_LANGUAGE_GREEK,
    INPUT_LANGUAGE_INDONESIAN,
    INPUT_LANGUAGE_VIETNAMESE,
    INPUT_LANGUAGE_ROMANIAN,
    INPUT_LANGUAGE_HUNGARIAN,
    INPUT_LANGUAGE_UKRAINIAN,

    InputLanguageCount,
};

enum WKImeEventType : int {
    Open,
    ChangeSize,
    PressClose,
    PressEnter,
    UpdatePreedit,
    ConfirmPreedit,
    InsertText,
    Backspace,
    DeleteAllBeforeCaret,
    DeleteAll,
    CaretMoveLeft,
    CaretMoveRight,
    CaretMoveUp,
    CaretMoveDown,
    StartSelection,
    EndSelection,
    SendSelectionWord,
    MoveDialog,
    GetInputText,
    SetValueToFocusedNode,
};

struct WKImeEvent {
    WKImeEventType imeEventType;
    const char* compositionString;
    int keyCode;
    int caretIndex;
};
WKInputLanguage APS5_VABI WKImeEventGetInputLanguage(const char* languageCode);
WKImeEvent* APS5_VABI WKImeEventMake(WKImeEventType imeEventType, const char* compositionString, int keyCode);
void APS5_VABI WKImeEventRelease(WKImeEvent* imeEvent);
std::uint32_t APS5_VABI WKInspectorGetTypeID();
void APS5_VABI WKInspectorHide(const void* inspectorRef);
bool APS5_VABI WKInspectorIsAttached(const void* inspectorRef);
bool APS5_VABI WKInspectorIsConnected(const void* inspectorRef);
bool APS5_VABI WKInspectorIsElementSelectionActive(const void* inspectorRef);
bool APS5_VABI WKInspectorIsFront(const void* inspectorRef);
bool APS5_VABI WKInspectorIsProfilingPage(const void* inspectorRef);
bool APS5_VABI WKInspectorIsVisible(const void* inspectorRef);
void APS5_VABI WKInspectorShow(const void* inspectorRef);
void APS5_VABI WKInspectorShowConsole(const void* inspectorRef);
void APS5_VABI WKInspectorShowResources(const void* inspectorRef);
void APS5_VABI WKInspectorToggleElementSelection(const void* inspectorRef);
void APS5_VABI WKInspectorTogglePageProfiling(const void* inspectorRef);
std::uint32_t APS5_VABI WKKeyValueStorageManagerGetTypeID();
const void* APS5_VABI WKMediaSessionMetadataCopyAlbum(const void* metadataRef);
const void* APS5_VABI WKMediaSessionMetadataCopyArtist(const void* metadataRef);
const void* APS5_VABI WKMediaSessionMetadataCopyArtworkURL(const void* metadataRef);
const void* APS5_VABI WKMediaSessionMetadataCopyTitle(const void* metadataRef);
std::uint32_t APS5_VABI WKMediaSessionMetadataGetTypeID();
std::uint32_t APS5_VABI WKMessageListenerGetTypeID();
void APS5_VABI WKMessageListenerSendReply(const void* listenerRef, const void* replyRef);
void* APS5_VABI WKMutableArrayCreate();
void* APS5_VABI WKMutableDictionaryCreate();
std::uint32_t APS5_VABI WKNavigationActionGetTypeID();
bool APS5_VABI WKNavigationActionShouldPerformDownload(const void* navigationActionRef);
const void* APS5_VABI WKNavigationDataCopyNavigationDestinationURL(const void* navigationDataRef);
const void* APS5_VABI WKNavigationDataCopyOriginalRequest(const void* navigationDataRef);
const void* APS5_VABI WKNavigationDataCopyTitle(const void* navigationDataRef);
const void* APS5_VABI WKNavigationDataCopyURL(const void* navigationDataRef);
std::uint32_t APS5_VABI WKNavigationDataGetTypeID();
bool APS5_VABI WKNavigationResponseCanShowMIMEType(const void* navigationResponseRef);
std::uint32_t APS5_VABI WKNavigationGetTypeID();
std::uint32_t APS5_VABI WKNavigationResponseGetTypeID();
const void* APS5_VABI WKNotificationCopyBody(const void* notificationRef);
const void* APS5_VABI WKNotificationCopyDir(const void* notificationRef);
const void* APS5_VABI WKNotificationCopyIconURL(const void* notificationRef);
const void* APS5_VABI WKNotificationCopyLang(const void* notificationRef);
const void* APS5_VABI WKNotificationCopyTag(const void* notificationRef);
const void* APS5_VABI WKNotificationCopyTitle(const void* notificationRef);
std::uint64_t APS5_VABI WKNotificationGetID(const void* notificationRef);
std::uint32_t APS5_VABI WKNotificationGetTypeID();
std::uint32_t APS5_VABI WKNotificationManagerGetTypeID();
void APS5_VABI WKNotificationPermissionRequestAllow(const void* permissionRequestRef);
void APS5_VABI WKNotificationPermissionRequestDeny(const void* permissionRequestRef);
std::uint32_t APS5_VABI WKNotificationPermissionRequestGetTypeID();
const void* APS5_VABI WKOpenPanelParametersCopyAcceptedFileExtensions(const void* parametersRef);
const void* APS5_VABI WKOpenPanelParametersCopyAcceptedMIMETypes(const void* parametersRef);
const void* APS5_VABI WKOpenPanelParametersCopyAllowedMIMETypes(const void* parametersRef);
const void* APS5_VABI WKOpenPanelParametersCopySelectedFileNames(const void* parametersRef);
bool APS5_VABI WKOpenPanelParametersGetAllowsDirectories(const void* parametersRef);
bool APS5_VABI WKOpenPanelParametersGetAllowsMultipleFiles(const void* parametersRef);
std::uint32_t APS5_VABI WKOpenPanelParametersGetTypeID();
void APS5_VABI WKOpenPanelResultListenerCancel(const void* listenerRef);
void APS5_VABI WKOpenPanelResultListenerChooseFiles(const void* listenerRef, const void* fileURLsRef, const void* allowedMimeTypesRef);
std::uint32_t APS5_VABI WKOpenPanelResultListenerGetTypeID();
void APS5_VABI WKBundleBackForwardListClear(const void* listRef);
const void* APS5_VABI WKBundleBackForwardListCopyItemAtIndex(const void* listRef, int index);
std::uint32_t APS5_VABI WKBundleBackForwardListGetBackListCount(const void* listRef);
std::uint32_t APS5_VABI WKBundleBackForwardListGetForwardListCount(const void* listRef);
const void* APS5_VABI WKBundleBackForwardListItemCopyChildren(const void* itemRef);
const void* APS5_VABI WKBundleBackForwardListItemCopyOriginalURL(const void* itemRef);
const void* APS5_VABI WKBundleBackForwardListItemCopyTarget(const void* itemRef);
const void* APS5_VABI WKBundleBackForwardListItemCopyTitle(const void* itemRef);
const void* APS5_VABI WKBundleBackForwardListItemCopyURL(const void* itemRef);
bool APS5_VABI WKBundleBackForwardListItemHasCachedPageExpired(const void* itemRef);
bool APS5_VABI WKBundleBackForwardListItemIsInBackForwardCache(const void* itemRef);
bool APS5_VABI WKBundleBackForwardListItemIsSame(const void* item1Ref, const void* item2Ref);
bool APS5_VABI WKBundleBackForwardListItemIsTargetItem(const void* itemRef);
const void* APS5_VABI WKBundlePageGroupCopyIdentifier(const void* groupRef);
std::uint32_t APS5_VABI WKBundlePageGroupGetTypeID();
void APS5_VABI WKFrameGetMainResourceData(const void* frameRef, WKResultErrorFunction callback, void* context);
const void* APS5_VABI WKFrameGetPage(const void* frameRef);
void APS5_VABI WKFrameGetResourceData(const void* frameRef, const void* urlRef, WKResultErrorFunction callback, void* context);
void APS5_VABI WKFrameGetWebArchive(const void* frameRef, WKResultErrorFunction callback, void* context);
void APS5_VABI WKFrameStopLoading(const void* frameRef);
double APS5_VABI WKBundlePageGetPageZoomFactor(const void* pageRef);
double APS5_VABI WKBundlePageGetTextZoomFactor(const void* pageRef);
void APS5_VABI WKBundlePageSetPageZoomFactor(const void* pageRef, double zoomFactor);
void APS5_VABI WKBundlePageSetTextZoomFactor(const void* pageRef, double zoomFactor);
bool APS5_VABI WKPageAreScrollbarAnimationsSuppressed(const void* pageRef);
bool APS5_VABI WKPageCanGoBack(const void* page);
bool APS5_VABI WKPageCanGoForward(const void* page);
void APS5_VABI WKPageGoBack(const void* page);
void APS5_VABI WKPageGoForward(const void* page);
void APS5_VABI WKPageGoToBackForwardListItem(const void* page, const void* itemRef);
using WKPageLoadedSubresourceDomainsFunction = void (APS5_VABI*)(const void* domains, void* context);
void APS5_VABI WKPageLoadedSubresourceDomains(const void* pageRef, WKPageLoadedSubresourceDomainsFunction callback, void* context);
void APS5_VABI WKPageClearLoadedSubresourceDomains(const void* pageRef);
void APS5_VABI WKPageClearUserMediaState(const void* pageRef);
void APS5_VABI WKPageClearWheelEventTestMonitor(const void* pageRef);
std::uint32_t APS5_VABI WKPageConfigurationGetTypeID();
void APS5_VABI WKPageDidAllowPointerLock(const void* pageRef);
void APS5_VABI WKPageDidDenyPointerLock(const void* pageRef);
NKWebKit::SizeValue APS5_VABI WKPageFixedLayoutSize(const void* pageRef);
bool APS5_VABI WKPageGetAddsVisitedLinks(const void* pageRef);
double APS5_VABI WKPageGetGapBetweenPages(const void* pageRef);
const void* APS5_VABI WKPageGetInspector(const void* pageRef);
std::uint32_t APS5_VABI WKPageGetMediaState(const void* pageRef);
double APS5_VABI WKPageGetPageLength(const void* pageRef);
double APS5_VABI WKPageGetBackingScaleFactor(const void* pageRef);
double APS5_VABI WKPageGetPageZoomFactor(const void* pageRef);
double APS5_VABI WKPageGetScaleFactor(const void* pageRef);
void APS5_VABI WKPageSetCustomBackingScaleFactor(const void* pageRef, double customScaleFactor);
const void* APS5_VABI WKPageLookUpFrameFromHandle(const void* pageRef, const void* frameHandleRef);
bool APS5_VABI WKPageGetPaginationBehavesLikeColumns(const void* pageRef);
bool APS5_VABI WKPageGetPaginationLineGridEnabled(const void* pageRef);
std::uint32_t APS5_VABI WKPageGetPaginationMode(const void* pageRef);
std::uint32_t APS5_VABI WKPageGetScrollPinningBehavior(const void* pageRef);
double APS5_VABI WKPageGetTextZoomFactor(const void* pageRef);
std::uint32_t APS5_VABI WKPageGetTypeID();
bool APS5_VABI WKPageIsPinnedToLeftSide(const void* pageRef);
bool APS5_VABI WKPageIsPinnedToRightSide(const void* pageRef);
bool APS5_VABI WKPageIsPinnedToTopSide(const void* pageRef);
bool APS5_VABI WKPageIsPinnedToBottomSide(const void* pageRef);
void APS5_VABI WKPageSetAddsVisitedLinks(const void* pageRef, bool addsVisitedLinks);
void APS5_VABI WKPageSetFixedLayoutSize(const void* pageRef, NKWebKit::SizeValue size);
void APS5_VABI WKPageSetGapBetweenPages(const void* pageRef, double gap);
void APS5_VABI WKPageSetMayStartMediaWhenInWindow(const void* pageRef, bool mayStartMedia);
void APS5_VABI WKPageSetMediaVolume(const void* pageRef, float volume);
void APS5_VABI WKPageSetMuted(const void* pageRef, std::uint32_t muted);
void APS5_VABI WKPageSetEnableHorizontalRubberBanding(const void* pageRef, bool enable);
void APS5_VABI WKPageSetEnableVerticalRubberBanding(const void* pageRef, bool enable);
std::uint32_t APS5_VABI WKPageGroupGetTypeID();
bool APS5_VABI WKPageHasHorizontalScrollbar(const void* pageRef);
bool APS5_VABI WKPageHasVerticalScrollbar(const void* pageRef);
bool APS5_VABI WKPageHorizontalRubberBandingIsEnabled(const void* pageRef);
std::uint32_t APS5_VABI WKPageRequestStorageAccessConfirmResultListenerGetTypeID();
bool APS5_VABI WKPageRubberBandsAtBottom(const void* pageRef);
bool APS5_VABI WKPageRubberBandsAtLeft(const void* pageRef);
bool APS5_VABI WKPageRubberBandsAtRight(const void* pageRef);
bool APS5_VABI WKPageRubberBandsAtTop(const void* pageRef);
std::uint32_t APS5_VABI WKPageRunBeforeUnloadConfirmPanelResultListenerGetTypeID();
std::uint32_t APS5_VABI WKPageRunJavaScriptAlertResultListenerGetTypeID();
std::uint32_t APS5_VABI WKPageRunJavaScriptConfirmResultListenerGetTypeID();
std::uint32_t APS5_VABI WKPageRunJavaScriptPromptResultListenerGetTypeID();
void APS5_VABI WKPageSetPageAndTextZoomFactors(const void* pageRef, double pageZoomFactor, double textZoomFactor);
void APS5_VABI WKPageSetPageContextMenuClient(const void* pageRef, const void* client);
void APS5_VABI WKPageSetPageLength(const void* pageRef, double length);
void APS5_VABI WKPageSetPageZoomFactor(const void* pageRef, double zoomFactor);
void APS5_VABI WKPageSetPaginationBehavesLikeColumns(const void* pageRef, bool behavesLikeColumns);
void APS5_VABI WKPageSetPaginationLineGridEnabled(const void* pageRef, bool lineGridEnabled);
void APS5_VABI WKPageSetPaginationMode(const void* pageRef, std::uint32_t paginationMode);
void APS5_VABI WKPageSetRubberBandsAtBottom(const void* pageRef, bool enable);
void APS5_VABI WKPageSetRubberBandsAtLeft(const void* pageRef, bool enable);
void APS5_VABI WKPageSetRubberBandsAtRight(const void* pageRef, bool enable);
void APS5_VABI WKPageSetRubberBandsAtTop(const void* pageRef, bool enable);
void APS5_VABI WKPageSetScrollPinningBehavior(const void* pageRef, std::uint32_t pinning);
void APS5_VABI WKPageSetSuppressScrollbarAnimations(const void* pageRef, bool suppressAnimations);
void APS5_VABI WKPageSetTextZoomFactor(const void* pageRef, double zoomFactor);
void APS5_VABI WKPageSetUseFixedLayout(const void* pageRef, bool fixed);
bool APS5_VABI WKPageSupportsTextZoom(const void* pageRef);
bool APS5_VABI WKPageIsClosed(const void* pageRef);
void APS5_VABI WKPageClose(const void* pageRef);
void APS5_VABI WKPageSuspendActiveDOMObjectsAndAnimations(const void* pageRef);
void APS5_VABI WKPageResumeActiveDOMObjectsAndAnimations(const void* pageRef);
const void* APS5_VABI WKPageCopyTitle(const void* pageRef);
const void* APS5_VABI WKPageCopyActiveURL(const void* pageRef);
const void* APS5_VABI WKPageCopyProvisionalURL(const void* pageRef);
const void* APS5_VABI WKPageCopyCommittedURL(const void* pageRef);
double APS5_VABI WKPageGetEstimatedProgress(const void* pageRef);
const void* APS5_VABI WKPageCopyApplicationNameForUserAgent(const void* pageRef);
void APS5_VABI WKPageSetApplicationNameForUserAgent(const void* pageRef, const void* applicationNameRef);
const void* APS5_VABI WKPageCopyCustomUserAgent(const void* pageRef);
void APS5_VABI WKPageSetCustomUserAgent(const void* pageRef, const void* userAgentRef);
const void* APS5_VABI WKPageCopyUserAgent(const void* pageRef);
const void* APS5_VABI WKPageCopyStandardUserAgentWithApplicationName(const void* applicationName);
const void* APS5_VABI WKPageCopyCustomTextEncodingName(const void* pageRef);
void APS5_VABI WKPageSetCustomTextEncodingName(const void* pageRef, const void* encodingNameRef);
void APS5_VABI WKPageSetBackgroundExtendsBeyondPage(const void* pageRef, bool backgroundExtendsBeyondPage);
bool APS5_VABI WKPageBackgroundExtendsBeyondPage(const void* pageRef);
bool APS5_VABI WKPageGetIsControlledByAutomation(const void* pageRef);
void APS5_VABI WKPageSetControlledByAutomation(const void* pageRef, bool controlled);
bool APS5_VABI WKPageGetMediaCaptureEnabled(const void* pageRef);
void APS5_VABI WKPageSetMediaCaptureEnabled(const void* pageRef, bool enabled);
bool APS5_VABI WKPageIsContentEditable(const void* pageRef);
bool APS5_VABI WKPageHasSelectedRange(const void* pageRef);
bool APS5_VABI WKPageCanDelete(const void* pageRef);
bool APS5_VABI WKPageIsPlayingAudio(const void* pageRef);
bool APS5_VABI WKPageSupportsTextEncoding(const void* pageRef);
const void* APS5_VABI WKPageGetSessionHistoryURLValueType();
const void* APS5_VABI WKPageGetSessionBackForwardListItemValueType();
bool APS5_VABI WKPageUseFixedLayout(const void* pageRef);
bool APS5_VABI WKPageVerticalRubberBandingIsEnabled(const void* pageRef);
bool APS5_VABI WKPageWillHandleHorizontalScrollEvents(const void* pageRef);
void APS5_VABI WKPageGetBytecodeProfile(const void* pageRef, void* context, WKResultErrorFunction callback);
void APS5_VABI WKPageGetContentsAsMHTMLData(const void* pageRef, void* context, WKResultErrorFunction callback);
void APS5_VABI WKPageGetContentsAsString(const void* pageRef, void* context, WKResultErrorFunction callback);
void APS5_VABI WKPageGetSamplingProfilerOutput(const void* pageRef, void* context, WKResultErrorFunction callback);
void APS5_VABI WKPageGetSelectionAsWebArchiveData(const void* pageRef, void* context, WKResultErrorFunction callback);
void APS5_VABI WKPageGetSourceForFrame(const void* pageRef, const void* frameRef, void* context, WKResultErrorFunction callback);
void APS5_VABI WKPageRenderTreeExternalRepresentation(const void* pageRef, void* context, WKResultErrorFunction callback);
const void* APS5_VABI WKPageCopyRelatedPages(const void* pageRef);
std::int32_t APS5_VABI WKPageGetProcessIdentifier(const void* pageRef);
void APS5_VABI WKPageListenForLayoutMilestones(const void* pageRef, std::uint32_t milestones);
void APS5_VABI WKPageSetMockCameraOrientation(const void* pageRef, std::uint32_t orientation);
void APS5_VABI WKPageTerminate(const void* pageRef);
void APS5_VABI WKPageUpdateWebsitePolicies(const void* pageRef, const void* websitePoliciesRef);
bool APS5_VABI WKPageGetAllowsRemoteInspection(const void* pageRef);
void APS5_VABI WKPageSetAllowsRemoteInspection(const void* pageRef, bool allowsRemoteInspection);
const void* APS5_VABI WKPageCopyPendingAPIRequestURL(const void* pageRef);
const void* APS5_VABI WKPageCopyPageConfiguration(const void* pageRef);
const void* APS5_VABI WKPointCreate(NKWebKit::PointValue point);
std::uint32_t APS5_VABI WKPointGetTypeID();
NKWebKit::PointValue APS5_VABI WKPointGetValue(const void* pointRef);
std::uint32_t APS5_VABI WKPopupMenuItemGetTypeID();
const void* APS5_VABI WKPopupMenuItemCopyText(const void* itemRef);
bool APS5_VABI WKPopupMenuItemIsEnabled(const void* itemRef);
bool APS5_VABI WKPopupMenuItemIsItem(const void* itemRef);
bool APS5_VABI WKPopupMenuItemIsSeparator(const void* itemRef);
std::uint32_t APS5_VABI WKPreferencesGetTypeID();
const void* APS5_VABI WKProtectionSpaceCopyCertificateInfo(const void* protectionSpaceRef);
const void* APS5_VABI WKProtectionSpaceCopyHost(const void* protectionSpaceRef);
const void* APS5_VABI WKProtectionSpaceCopyRealm(const void* protectionSpaceRef);
std::uint32_t APS5_VABI WKProtectionSpaceGetAuthenticationScheme(const void* protectionSpaceRef);
bool APS5_VABI WKProtectionSpaceGetIsProxy(const void* protectionSpaceRef);
int APS5_VABI WKProtectionSpaceGetPort(const void* protectionSpaceRef);
bool APS5_VABI WKProtectionSpaceGetReceivesCredentialSecurely(const void* protectionSpaceRef);
std::uint32_t APS5_VABI WKProtectionSpaceGetServerType(const void* protectionSpaceRef);
std::uint32_t APS5_VABI WKProtectionSpaceGetTypeID();
const void* APS5_VABI WKRectCreate(NKWebKit::RectValue rect);
std::uint32_t APS5_VABI WKRectGetTypeID();
NKWebKit::RectValue APS5_VABI WKRectGetValue(const void* rectRef);
const void* APS5_VABI WKRegistrableDomainCreate(const void* urlRef);
void APS5_VABI WKRelease(const void* object);
const void* APS5_VABI WKRenderLayerCopyElementID(const void* layerRef);
const void* APS5_VABI WKRenderLayerCopyElementTagName(const void* layerRef);
const void* APS5_VABI WKRenderLayerCopyRendererName(const void* layerRef);
NKWebKit::RectValue APS5_VABI WKRenderLayerGetAbsoluteBounds(const void* layerRef);
std::uint32_t APS5_VABI WKRenderLayerGetBackingStoreMemoryEstimate(const void* layerRef);
std::uint32_t APS5_VABI WKRenderLayerGetCompositingLayerType(const void* layerRef);
const void* APS5_VABI WKRenderLayerGetElementClassNames(const void* layerRef);
const void* APS5_VABI WKRenderLayerGetFrameContentsLayer(const void* layerRef);
const void* APS5_VABI WKRenderLayerGetNegativeZOrderList(const void* layerRef);
const void* APS5_VABI WKRenderLayerGetNormalFlowList(const void* layerRef);
const void* APS5_VABI WKRenderLayerGetPositiveZOrderList(const void* layerRef);
const void* APS5_VABI WKRenderLayerGetRenderer(const void* layerRef);
std::uint32_t APS5_VABI WKRenderLayerGetTypeID();
bool APS5_VABI WKRenderLayerIsClipped(const void* layerRef);
bool APS5_VABI WKRenderLayerIsClipping(const void* layerRef);
bool APS5_VABI WKRenderLayerIsReflection(const void* layerRef);
const void* APS5_VABI WKRenderObjectCopyElementID(const void* objectRef);
const void* APS5_VABI WKRenderObjectCopyElementTagName(const void* objectRef);
const void* APS5_VABI WKRenderObjectCopyName(const void* objectRef);
const void* APS5_VABI WKRenderObjectCopyTextSnippet(const void* objectRef);
NKWebKit::PointValue APS5_VABI WKRenderObjectGetAbsolutePosition(const void* objectRef);
const void* APS5_VABI WKRenderObjectGetChildren(const void* objectRef);
const void* APS5_VABI WKRenderObjectGetElementClassNames(const void* objectRef);
NKWebKit::RectValue APS5_VABI WKRenderObjectGetFrameRect(const void* objectRef);
std::uint32_t APS5_VABI WKRenderObjectGetTextLength(const void* objectRef);
std::uint32_t APS5_VABI WKRenderObjectGetTypeID();
std::uint32_t APS5_VABI WKResourceCacheManagerGetTypeID();
const void* APS5_VABI WKRetain(const void* object);
typedef void (APS5_VABI *WKRunLoopFunction)(void* context);
void APS5_VABI WKRunLoopCallOnMainThread(WKRunLoopFunction function, void* context);
void APS5_VABI WKRunLoopInitializeMain();
void APS5_VABI WKRunLoopRunMain();
void APS5_VABI WKRunLoopStopMain();
const void* APS5_VABI WKSecurityOriginCreate(const void* protocol, const void* host, int port);
const void* APS5_VABI WKSecurityOriginCreateFromString(const void* string);
const void* APS5_VABI WKSecurityOriginCopyProtocol(const void* value);
const void* APS5_VABI WKSecurityOriginCopyHost(const void* value);
std::uint16_t APS5_VABI WKSecurityOriginGetPort(const void* value);
const void* APS5_VABI WKSecurityOriginCopyToString(const void* value);
std::uint32_t APS5_VABI WKSecurityOriginGetTypeID();
const void* APS5_VABI WKSecurityOriginCopyDatabaseIdentifier(const void* origin);
const void* APS5_VABI WKSecurityOriginCreateFromDatabaseIdentifier(const void* databaseIdentifier);
std::uint32_t APS5_VABI WKSerializedScriptValueGetTypeID();
const void* APS5_VABI WKSerializedScriptValueCreate(NKWebKit::JSContextRef context, NKWebKit::JSValueRef value, NKWebKit::JSValueRef* exception);
NKWebKit::JSValueRef APS5_VABI WKSerializedScriptValueDeserialize(const void* serializedScriptValueRef, NKWebKit::JSContextRef context, NKWebKit::JSValueRef* exception);
const void* APS5_VABI WKSessionStateCopyData(const void* sessionState);
const void* APS5_VABI WKSessionStateCreateFromData(const void* data);
std::uint32_t APS5_VABI WKSessionStateGetTypeID();
const void* APS5_VABI WKSizeCreate(NKWebKit::SizeValue size);
std::uint32_t APS5_VABI WKSizeGetTypeID();
NKWebKit::SizeValue APS5_VABI WKSizeGetValue(const void* sizeRef);
GuestJSString* APS5_VABI WKStringCopyJSString(const void* stringRef);
const void* APS5_VABI WKStringCreateWithJSString(GuestJSString* jsStringRef);
const void* APS5_VABI WKStringCreateWithUTF8CString(const char* string);
std::size_t APS5_VABI WKStringGetCharacters(const void* stringRef, unsigned short* buffer, std::size_t bufferLength);
std::size_t APS5_VABI WKStringGetLength(const void* stringRef);
std::size_t APS5_VABI WKStringGetMaximumUTF8CStringSize(const void* stringRef);
std::uint32_t APS5_VABI WKStringGetTypeID();
std::size_t APS5_VABI WKStringGetUTF8CString(const void* stringRef, char* buffer, std::size_t bufferSize);
std::size_t APS5_VABI WKStringGetUTF8CStringNonStrict(const void* stringRef, char* buffer, std::size_t bufferSize);
bool APS5_VABI WKStringIsEmpty(const void* stringRef);
bool APS5_VABI WKStringIsEqual(const void* aRef, const void* bRef);
bool APS5_VABI WKStringIsEqualToUTF8CString(const void* aRef, const char* b);
bool APS5_VABI WKStringIsEqualToUTF8CStringIgnoringCase(const void* aRef, const char* b);
const void* APS5_VABI WKUInt64Create(std::uint64_t value);
std::uint32_t APS5_VABI WKUInt64GetTypeID();
std::uint64_t APS5_VABI WKUInt64GetValue(const void* uint64Ref);
const void* APS5_VABI WKURLCopyHostName(const void* urlRef);
const void* APS5_VABI WKURLCopyLastPathComponent(const void* urlRef);
const void* APS5_VABI WKURLCopyPath(const void* urlRef);
const void* APS5_VABI WKURLCopyScheme(const void* urlRef);
const void* APS5_VABI WKURLCopyString(const void* urlRef);
const void* APS5_VABI WKURLCreateWithBaseURL(const void* baseURLRef, const char* relativeURL);
const void* APS5_VABI WKURLCreateWithUTF8CString(const char* string);
std::uint32_t APS5_VABI WKURLGetTypeID();
bool APS5_VABI WKURLIsEqual(const void* aRef, const void* bRef);
const void* APS5_VABI WKURLRequestCopyFirstPartyForCookies(const void* requestRef);
const void* APS5_VABI WKURLRequestCopyHTTPMethod(const void* requestRef);
const void* APS5_VABI WKURLRequestCopySettingHTTPBody(const void* requestRef, const void* bodyRef);
const void* APS5_VABI WKURLRequestCopyURL(const void* requestRef);
const void* APS5_VABI WKURLRequestCreateWithWKURL(const void* urlRef);
std::uint32_t APS5_VABI WKURLRequestGetTypeID();
const void* APS5_VABI WKURLResponseCopyMIMEType(const void* responseRef);
const void* APS5_VABI WKURLResponseCopySuggestedFilename(const void* responseRef);
const void* APS5_VABI WKURLResponseCopyURL(const void* responseRef);
std::uint32_t APS5_VABI WKURLResponseGetExpectedContentLength(const void* responseRef);
std::uint32_t APS5_VABI WKURLResponseGetTypeID();
int APS5_VABI WKURLResponseHTTPStatusCode(const void* responseRef);
bool APS5_VABI WKURLResponseIsAttachment(const void* responseRef);
std::uint32_t APS5_VABI WKUserContentControllerGetTypeID();
void APS5_VABI WKUserContentExtensionStoreCompile(const void* storeRef, const void* identifierRef, const void* jsonSourceRef, void* context, WKUserContentExtensionStoreFunction callback);
const void* APS5_VABI WKUserContentExtensionStoreCreate(const void* pathRef);
std::uint32_t APS5_VABI WKUserContentExtensionStoreGetTypeID();
void APS5_VABI WKUserContentExtensionStoreLookup(const void* storeRef, const void* identifierRef, void* context, WKUserContentExtensionStoreFunction callback);
void APS5_VABI WKUserContentExtensionStoreRemove(const void* storeRef, const void* identifierRef, void* context, WKUserContentExtensionStoreFunction callback);
const void* APS5_VABI WKUserContentURLPatternCopyHost(const void* urlPatternRef);
const void* APS5_VABI WKUserContentURLPatternCopyScheme(const void* urlPatternRef);
const void* APS5_VABI WKUserContentURLPatternCreate(const void* patternRef);
std::uint32_t APS5_VABI WKUserContentURLPatternGetTypeID();
bool APS5_VABI WKUserContentURLPatternIsValid(const void* urlPatternRef);
bool APS5_VABI WKUserContentURLPatternMatchesSubdomains(const void* urlPatternRef);
bool APS5_VABI WKUserContentURLPatternMatchesURL(const void* urlPatternRef, const void* urlRef);
std::uint32_t APS5_VABI WKUserMediaPermissionCheckGetTypeID();
std::uint32_t APS5_VABI WKUserMediaPermissionRequestGetTypeID();
std::uint32_t APS5_VABI WKUserScriptGetTypeID();
void APS5_VABI WKViewDidEnterFullScreen(const void* viewRef);
void APS5_VABI WKViewDidExitFullScreen(const void* viewRef);
double APS5_VABI WKViewGetPageScaleFactor(const void* viewRef);
double APS5_VABI WKViewGetViewScaleFactor(const void* viewRef);
bool APS5_VABI WKViewIsFullScreen(const void* viewRef);
void APS5_VABI WKViewRequestExitFullScreen(const void* viewRef);
void APS5_VABI WKViewSetActive(const void* viewRef, bool active);
void APS5_VABI WKViewSetDrawsBackground(const void* viewRef, bool drawsBackground);
void APS5_VABI WKViewSetFocus(const void* viewRef, bool focused);
void APS5_VABI WKViewSetPageScaleFactor(const void* viewRef, double scale);
void APS5_VABI WKViewSetSize(const void* viewRef, NKWebKit::SizeValue size);
void APS5_VABI WKViewSetViewScaleFactor(const void* viewRef, double scale);
void APS5_VABI WKViewSetVisible(const void* viewRef, bool visible);
void APS5_VABI WKViewWillEnterFullScreen(const void* viewRef);
void APS5_VABI WKViewWillExitFullScreen(const void* viewRef);
std::uint32_t APS5_VABI WKViewportAttributesGetTypeID();
std::uint32_t APS5_VABI WKWebsiteDataStoreConfigurationGetTypeID();
std::uint32_t APS5_VABI WKWebsiteDataStoreGetTypeID();
std::uint32_t APS5_VABI WKWebsitePoliciesGetTypeID();
std::uint32_t APS5_VABI WKWindowFeaturesGetTypeID();

void APS5_VABI WKConnectionPostMessage(const void* connectionRef, const void* messageNameRef, const void* messageBodyRef);
void APS5_VABI WKConnectionSetConnectionClient(const void* connectionRef, const void* client);

void APS5_VABI WKClearMockMediaDevices();
void APS5_VABI WKRemoveMockMediaDevice(const void* persistentIdRef);
void APS5_VABI WKResetMockMediaDevices();
void APS5_VABI WKUserMediaPermissionCheckSetUserMediaAccessInfo(const void* checkRef, const void* userMediaIDRef, bool isAllowed);
void APS5_VABI WKUserMediaPermissionRequestAllow(const void* requestRef);
void APS5_VABI WKUserMediaPermissionRequestDeny(const void* requestRef);
std::uint32_t APS5_VABI WKContextGetCacheModel(const void* contextRef);
void APS5_VABI WKContextSetCacheModel(const void* contextRef, std::uint32_t cacheModel);
bool APS5_VABI WKContextGetAccessibilityEnabled(const void* contextRef);
void APS5_VABI WKContextSetAccessibilityEnabled(const void* contextRef, bool enabled);
void APS5_VABI WKContextDisableProcessTermination(const void* contextRef);
void APS5_VABI WKContextEnableProcessTermination(const void* contextRef);
void APS5_VABI WKContextAddVisitedLink(const void* contextRef, const void* visitedURLRef);
void APS5_VABI WKContextClearVisitedLinks(const void* contextRef);
void APS5_VABI WKContextSetAlwaysUsesComplexTextCodePath(const void* contextRef, bool alwaysUseComplexText);
void APS5_VABI WKContextSetMemoryCacheDisabled(const void* contextRef, bool disabled);
void APS5_VABI WKContextSetHTTPPipeliningEnabled(const void* contextRef, bool enabled);
void APS5_VABI WKContextSetShouldUseFontSmoothing(const void* contextRef, bool useFontSmoothing);
void APS5_VABI WKContextSetPrewarmsProcessesAutomatically(const void* contextRef, bool value);
void APS5_VABI WKContextSetFontAllowList(const void* contextRef, const void* arrayRef);
bool APS5_VABI WKContextJavaScriptConfigurationFileEnabled(const void* contextRef);
void APS5_VABI WKContextSetJavaScriptConfigurationFileEnabled(const void* contextRef, bool enable);
void APS5_VABI WKContextSetJavaScriptGarbageCollectorTimerEnabled(const void* contextRef, bool enable);
void APS5_VABI WKContextGarbageCollectJavaScriptObjects(const void* contextRef);
void APS5_VABI WKContextSetStorageAccessAPIEnabled(const void* contextRef, bool enable);
void APS5_VABI WKContextRegisterURLSchemeAsBypassingContentSecurityPolicy(const void* contextRef, const void* urlSchemeRef);
void APS5_VABI WKContextRegisterURLSchemeAsCachePartitioned(const void* contextRef, const void* urlSchemeRef);
void APS5_VABI WKContextRegisterURLSchemeAsCanDisplayOnlyIfCanRequest(const void* contextRef, const void* urlSchemeRef);
void APS5_VABI WKContextRegisterURLSchemeAsEmptyDocument(const void* contextRef, const void* urlSchemeRef);
void APS5_VABI WKContextRegisterURLSchemeAsSecure(const void* contextRef, const void* urlSchemeRef);
void APS5_VABI WKContextClearCurrentModifierStateForTesting(const void* contextRef);
void APS5_VABI WKContextSetUseSeparateServiceWorkerProcess(const void* contextRef, bool useSeparateServiceWorkerProcess);
void APS5_VABI WKContextWarmInitialProcess(const void* contextRef);
std::uint32_t APS5_VABI WKContextGetMaximumNumberOfProcesses(const void* contextRef);
void APS5_VABI WKContextSetMaximumNumberOfProcesses(const void* contextRef, std::uint32_t numberOfProcesses);
void APS5_VABI WKContextSetProcessModel(const void* contextRef, std::uint32_t processModel);
void APS5_VABI WKContextSetUsesNetworkProcess(const void* contextRef, bool usesNetworkProcess);
void APS5_VABI WKContextSetDiskCacheSpeculativeValidationEnabled(const void* contextRef, bool enabled);
void APS5_VABI WKContextSetCanHandleHTTPSServerTrustEvaluation(const void* contextRef, bool value);
void APS5_VABI WKContextSetCustomWebContentServiceBundleIdentifier(const void* contextRef, const void* bundleIdentifierRef);
void APS5_VABI WKContextTerminateNetworkProcess(const void* contextRef);
const void* APS5_VABI WKContextGetIconDatabase(const void* contextRef);
void APS5_VABI WKContextSetIconDatabasePath(const void* contextRef, const void* iconDatabasePathRef);
void APS5_VABI WKResourceCacheManagerClearCacheForAllOrigins(const void* managerRef, std::uint32_t cachesToClear);
void APS5_VABI WKResourceCacheManagerClearCacheForOrigin(const void* managerRef, const void* originRef, std::uint32_t cachesToClear);
void APS5_VABI WKResourceCacheManagerGetCacheOrigins(const void* managerRef, void* context, WKResultErrorFunction callback);
void APS5_VABI WKBundleAddUserScript(const void* bundleRef, const void* pageGroupRef, const void* scriptWorldRef, const void* sourceRef, const void* urlRef, const void* whitelistRef, const void* blacklistRef, std::uint32_t injectionTimeRef, std::uint32_t injectedFramesRef);
void APS5_VABI WKBundleAddUserStyleSheet(const void* bundleRef, const void* pageGroupRef, const void* scriptWorldRef, const void* sourceRef, const void* urlRef, const void* whitelistRef, const void* blacklistRef, std::uint32_t injectedFramesRef);
void APS5_VABI WKBundleRemoveUserScript(const void* bundleRef, const void* pageGroupRef, const void* scriptWorldRef, const void* urlRef);
void APS5_VABI WKBundleRemoveUserScripts(const void* bundleRef, const void* pageGroupRef, const void* scriptWorldRef);
void APS5_VABI WKBundleRemoveUserStyleSheet(const void* bundleRef, const void* pageGroupRef, const void* scriptWorldRef, const void* urlRef);
void APS5_VABI WKBundleRemoveUserStyleSheets(const void* bundleRef, const void* pageGroupRef, const void* scriptWorldRef);
void APS5_VABI WKBundleRemoveAllUserContent(const void* bundleRef, const void* pageGroupRef);
void APS5_VABI WKBundleSetUserStyleSheetLocation(const void* bundleRef, const void* pageGroupRef, const void* locationRef);

const void* APS5_VABI WKPlugInInformationReplacementObscuredKey();
const void* APS5_VABI WKPluginInformationBundleIdentifierKey();
const void* APS5_VABI WKPluginInformationBundleShortVersionKey();
const void* APS5_VABI WKPluginInformationBundleVersionKey();
const void* APS5_VABI WKPluginInformationDefaultLoadPolicyKey();
const void* APS5_VABI WKPluginInformationDisplayNameKey();
const void* APS5_VABI WKPluginInformationFrameURLKey();
const void* APS5_VABI WKPluginInformationHasSandboxProfileKey();
const void* APS5_VABI WKPluginInformationMIMETypeKey();
const void* APS5_VABI WKPluginInformationPageURLKey();
const void* APS5_VABI WKPluginInformationPathKey();
const void* APS5_VABI WKPluginInformationPluginURLKey();
const void* APS5_VABI WKPluginInformationPluginspageAttributeURLKey();
const void* APS5_VABI WKPluginInformationUpdatePastLastBlockedVersionIsKnownAvailableKey();

void APS5_VABI WKWebsiteDataStoreSetResourceLoadStatisticsEnabled(const void* dataStore, bool enable);
void APS5_VABI WKWebsiteDataStoreSetResourceLoadStatisticsDebugMode(const void* dataStore, bool enable);
void APS5_VABI WKWebsiteDataStoreSetResourceLoadStatisticsDebugModeWithCompletionHandler(const void* dataStore, bool enable, void* context, void (*callback)(void*));
void APS5_VABI WKWebsiteDataStoreSetResourceLoadStatisticsPrevalentResourceForDebugMode(const void* dataStore, const void* hostNameRef, void* context, void (*callback)(void*));
void APS5_VABI WKWebsiteDataStoreSetResourceLoadStatisticsShouldBlockThirdPartyCookiesForTesting(const void* dataStore, bool value, std::uint32_t policy, void* context, void (*callback)(void*));
void APS5_VABI WKWebsiteDataStoreSetResourceLoadStatisticsShouldDowngradeReferrerForTesting(const void* dataStore, bool value, void* context, void (*callback)(void*));
void APS5_VABI WKWebsiteDataStoreSetResourceLoadStatisticsFirstPartyHostCNAMEDomainForTesting(const void* dataStore, const void* firstPartyURLString, const void* cnameURLString, void* context, void (*callback)(void*));
void APS5_VABI WKWebsiteDataStoreSetResourceLoadStatisticsThirdPartyCNAMEDomainForTesting(const void* dataStore, const void* cnameURLString, void* context, void (*callback)(void*));
void APS5_VABI WKWebsiteDataStoreSetResourceLoadStatisticsToSameSiteStrictCookiesForTesting(const void* dataStore, const void* hostNameRef, void* context, void (*callback)(void*));
void APS5_VABI WKWebsiteDataStoreSetResourceLoadStatisticsFirstPartyWebsiteDataRemovalModeForTesting(const void* dataStore, bool value, void* context, void (*callback)(void*));
void APS5_VABI WKWebsiteDataStoreSetStatisticsMinimumTimeBetweenDataRecordsRemoval(const void* dataStore, double seconds);
void APS5_VABI WKWebsiteDataStoreSetStatisticsNotifyPagesWhenDataRecordsWereScanned(const void* dataStore, bool value);
void APS5_VABI WKWebsiteDataStoreSetStatisticsPrevalentResource(const void* dataStore, const void* hostRef, bool value, void* context, void (APS5_VABI *callback)(void*));
void APS5_VABI WKWebsiteDataStoreSetStatisticsPruneEntriesDownTo(const void* dataStore, unsigned entries);
void APS5_VABI WKWebsiteDataStoreSetStatisticsShouldClassifyResourcesBeforeDataRecordsRemoval(const void* dataStore, bool value);
void APS5_VABI WKWebsiteDataStoreSetStatisticsSubframeUnderTopFrameOrigin(const void* dataStore, const void* hostRef, const void* topFrameHostRef);
void APS5_VABI WKWebsiteDataStoreSetStatisticsSubresourceUnderTopFrameOrigin(const void* dataStore, const void* hostRef, const void* topFrameHostRef);
void APS5_VABI WKWebsiteDataStoreSetStatisticsSubresourceUniqueRedirectFrom(const void* dataStore, const void* hostRef, const void* hostRedirectedFromRef);
void APS5_VABI WKWebsiteDataStoreSetStatisticsSubresourceUniqueRedirectTo(const void* dataStore, const void* hostRef, const void* hostRedirectedToRef);
void APS5_VABI WKWebsiteDataStoreSetStatisticsTimeToLiveUserInteraction(const void* dataStore, double seconds, void* context, void (APS5_VABI *callback)(void*));
void APS5_VABI WKWebsiteDataStoreSetStatisticsTopFrameUniqueRedirectFrom(const void* dataStore, const void* hostRef, const void* hostRedirectedFromRef);
void APS5_VABI WKWebsiteDataStoreSetStatisticsTopFrameUniqueRedirectTo(const void* dataStore, const void* hostRef, const void* hostRedirectedToRef);
void APS5_VABI WKWebsiteDataStoreSetStatisticsVeryPrevalentResource(const void* dataStore, const void* hostRef, bool value, void* context, void (APS5_VABI *callback)(void*));

}
