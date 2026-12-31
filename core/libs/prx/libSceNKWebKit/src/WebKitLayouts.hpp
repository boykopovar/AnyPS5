#pragma once

#include <cstddef>

#define NKWEBKIT_NODE_LAYOUT(X) \
    X(vtable, 0x0) X(wrapper, 0x8) X(weakPtrFactory, 0x10) X(refCountAndParentBit, 0x18) X(nodeFlags, 0x1c) \
    X(parentNode, 0x20) X(treeScope, 0x28) X(previous, 0x30) X(next, 0x38) X(rendererWithStyleFlags, 0x40) \
    X(rareDataWithBitfields, 0x48)

#define NKWEBKIT_CONTAINER_NODE_LAYOUT(X) \
    X(firstChild, 0x50) X(lastChild, 0x58)

#define NKWEBKIT_ELEMENT_LAYOUT(X) \
    X(tagName, 0x60) X(elementData, 0x68) X(hasDuplicateAttribute, 0x70)

#define NKWEBKIT_TEMPLATE_ELEMENT_LAYOUT(X) \
    X(content, 0x78)

#define NKWEBKIT_INPUT_ELEMENT_LAYOUT(X) \
    X(inputType, 0xf8)

#define NKWEBKIT_MEDIA_ELEMENT_LAYOUT(X) \
    X(networkState, 0x2e4) X(error, 0x320)

#define NKWEBKIT_TEMPLATE_CONTENT_LAYOUT(X) \
    X(host, 0x60)

#define NKWEBKIT_CHARACTER_DATA_LAYOUT(X) \
    X(data, 0x50)

#define NKWEBKIT_DOCUMENT_TYPE_LAYOUT(X) \
    X(name, 0x50) X(publicId, 0x58) X(systemId, 0x60)

#define NKWEBKIT_ATTR_LAYOUT(X) \
    X(element, 0x50) X(name, 0x58) X(standaloneValue, 0x60) X(style, 0x68)

#define NKWEBKIT_NAMED_NODE_MAP_LAYOUT(X) \
    X(wrapper, 0x0) X(element, 0x8)

#define NKWEBKIT_DOM_TOKEN_LIST_LAYOUT(X) \
    X(element, 0x0) X(attributeName, 0x8) X(inUpdateAssociatedAttributeFromTokens, 0x10) X(tokensNeedUpdating, 0x11) \
    X(tokens, 0x18) X(isSupportedToken, 0x28)

#define NKWEBKIT_NODE_RARE_DATA_LAYOUT(X) \
    X(unusualTabIndex, 0x0) X(childIndex, 0x4) X(isElementRareData, 0x6) X(nodeLists, 0x8) X(mutationObserverData, 0x10)

#define NKWEBKIT_ELEMENT_RARE_DATA_LAYOUT(X) \
    X(minimumSizeForResizing, 0x18) X(savedLayerScrollPosition, 0x20) X(computedStyle, 0x28) X(dataset, 0x30) \
    X(classList, 0x38) X(shadowRoot, 0x40) X(customElementReactionQueue, 0x48) X(attributeMap, 0x50) \
    X(intersectionObserverData, 0x58) X(resizeObserverData, 0x60) X(animationRareData, 0x68) \
    X(beforePseudoElement, 0x78) X(afterPseudoElement, 0x80) X(partList, 0x88) X(partNames, 0x90) X(nonce, 0x98)

#define NKWEBKIT_ATTRIBUTE_LAYOUT(X) \
    X(name, 0x0) X(value, 0x8)

#define NKWEBKIT_ELEMENT_DATA_LAYOUT(X) \
    X(refCount, 0x0) X(arraySizeAndFlags, 0x4) X(inlineStyle, 0x8) X(classNames, 0x10) X(idForStyleResolution, 0x18)

#define NKWEBKIT_UNIQUE_ELEMENT_DATA_LAYOUT(X) \
    X(presentationalHintStyle, 0x20) X(attributeVector, 0x28)

#define NKWEBKIT_TREE_SCOPE_LAYOUT(X) \
    X(rootNode, 0x0) X(documentScope, 0x8) X(parentTreeScope, 0x10) X(elementsById, 0x18) X(elementsByName, 0x20) \
    X(imageMapsByName, 0x28) X(imagesByUsemap, 0x30) X(labelsByForAttribute, 0x38) X(idTargetObserverRegistry, 0x40) \
    X(radioButtonGroups, 0x48)

#define NKWEBKIT_SECURITY_ORIGIN_POLICY_LAYOUT(X) \
    X(refCount, 0x0) X(securityOrigin, 0x8)

#define NKWEBKIT_CROSS_ORIGIN_POLICY_LAYOUT(X) \
    X(value, 0x0) X(reportingEndpoint, 0x8) X(reportOnlyValue, 0x10) X(reportOnlyReportingEndpoint, 0x18)

#define NKWEBKIT_SCRIPT_EXECUTION_CONTEXT_LAYOUT(X) \
    X(vtable, 0x0) X(securityOriginPolicy, 0x8) X(contentSecurityPolicy, 0x10) X(crossOriginEmbedderPolicy, 0x18) \
    X(creationSandboxFlags, 0x38) X(sandboxFlags, 0x3c) X(mixedContentTypes, 0x40) \
    X(haveInitializedSecurityOrigin, 0x44) X(geolocationAccessed, 0x45) X(secureCookiesAccessed, 0x46) \
    X(isStrictMixedContentMode, 0x47) X(usedLegacyTLS, 0x48) X(weakPtrFactory, 0x50) X(messagePorts, 0x58) \
    X(destructionObservers, 0x60) X(activeDOMObjects, 0x68) X(timeouts, 0x70) X(pendingExceptions, 0x78) \
    X(rejectedPromiseTracker, 0x80) X(reasonForSuspendingActiveDOMObjects, 0x88) X(publicURLManager, 0x90) \
    X(databaseContext, 0x98) X(circularSequentialID, 0xa0) X(timerNestingLevel, 0xa4) \
    X(activeDOMObjectsAreSuspended, 0xa8) X(activeDOMObjectsAreStopped, 0xa9) X(inDispatchErrorEvent, 0xaa) \
    X(activeDOMObjectAdditionForbidden, 0xab) X(willprocessMessageWithMessagePortsSoon, 0xac) \
    X(domainForCachePartition, 0xb0) X(identifier, 0xb8)

#define NKWEBKIT_DOCUMENT_EVENT_TIMING_LAYOUT(X) \
    X(domLoading, 0x0) X(domInteractive, 0x8) X(domContentLoadedEventStart, 0x10) X(domContentLoadedEventEnd, 0x18) \
    X(domComplete, 0x20)

#define NKWEBKIT_TIMER_LAYOUT(X) \
    X(vtable, 0x0) X(unalignedNextFireTime, 0x8) X(repeatInterval, 0x10) X(heapItem, 0x18) X(thread, 0x20) \
    X(function, 0x28)

#define NKWEBKIT_ORIENTATION_NOTIFIER_LAYOUT(X) \
    X(observers, 0x0) X(orientation, 0x10)

#define NKWEBKIT_SVG_DOCUMENT_EXTENSIONS_LAYOUT(X) \
    X(document, 0x0) X(timeContainers, 0x8) X(svgFontFaceElements, 0x10) X(resources, 0x18) X(pendingResources, 0x20) \
    X(pendingResourcesForRemoval, 0x28) X(resourcesCache, 0x30) X(rebuildElements, 0x38) \
    X(useElementsWithPendingShadowTreeUpdate, 0x48) X(areAnimationsPaused, 0x50)

#define NKWEBKIT_STRING_CALLBACK_LAYOUT(X) \
    X(vtable, 0x0) X(scriptExecutionContext, 0x8) X(refCount, 0x10)

#define NKWEBKIT_DOCUMENT_LAYOUT(X) \
    X(scope, 0x60) X(context, 0xb0) X(fontSelectorClientVtable, 0x178) X(frameDestructionObserverVtable, 0x180) \
    X(frame, 0x188) X(supplements, 0x190) X(loggerObserverVtable, 0x198) X(canvasObserverVtable, 0x1a0) \
    X(settings, 0x1a8) X(quirks, 0x1b0) X(domWindow, 0x1b8) X(contextDocument, 0x1c0) X(cachedResourceLoader, 0x1c8) \
    X(parser, 0x1d0) X(parserYieldTokenCount, 0x1d8) X(url, 0x1e0) X(baseURL, 0x208) X(baseURLOverride, 0x230) \
    X(baseElementURL, 0x258) X(cookieURL, 0x280) X(firstPartyForCookies, 0x2a8) X(siteForCookies, 0x2d0) \
    X(documentURI, 0x2f8) X(baseTarget, 0x300) X(overriddenMIMEType, 0x308) X(implementation, 0x310) \
    X(focusNavigationStartingNode, 0x318) X(autofocusCandidates, 0x320) X(focusedElement, 0x340) \
    X(hoveredElement, 0x348) X(activeElement, 0x350) X(documentElement, 0x358) X(userActionElements, 0x360) \
    X(domTreeVersion, 0x368) X(uniqueIdentifier, 0x370) X(nodeIterators, 0x378) X(ranges, 0x380) X(styleScope, 0x388) \
    X(extensionStyleSheets, 0x390) X(styleSheetList, 0x398) X(formController, 0x3a0) X(cachedThemeColor, 0x3a8) \
    X(metaThemeColorElements, 0x3b0) X(activeThemeColorMetaElement, 0x3c8) X(applicationManifestThemeColor, 0x3d0) \
    X(textColor, 0x3d8) X(linkColor, 0x3e0) X(visitedLinkColor, 0x3e8) X(activeLinkColor, 0x3f0) \
    X(visitedLinkState, 0x3f8) X(title, 0x400) X(rawTitle, 0x410) X(titleElement, 0x420) X(axObjectCache, 0x428) \
    X(markers, 0x430) X(styleRecalcTimer, 0x438) X(pendingRenderTreeTextUpdate, 0x468) X(cssTarget, 0x470) \
    X(lazyLoadImageObserver, 0x478) X(pendingStateObject, 0x480) X(scriptRunner, 0x488) X(moduleLoader, 0x490) \
    X(currentScriptStack, 0x498) X(xmlEncoding, 0x4a8) X(xmlVersion, 0x4b0) X(xmlStandalone, 0x4b8) \
    X(hasXMLDeclaration, 0x4b9) X(contentLanguage, 0x4c0) X(decoder, 0x4c8) X(listsInvalidatedAtDocument, 0x4d0) \
    X(collectionsInvalidatedAtDocument, 0x4d8) X(nodeListAndCollectionCounts, 0x4e0) X(xpathEvaluator, 0x500) \
    X(svgExtensions, 0x508) X(canvasesNeedingDisplayPreparation, 0x510) X(cssCanvasElements, 0x518) \
    X(documentSuspensionCallbackElements, 0x520) X(mediaElements, 0x528) X(captionPreferencesChangedElements, 0x530) \
    X(mediaElementShowingTextTrack, 0x538) X(mainArticleElement, 0x540) X(articleElements, 0x548) \
    X(visibilityStateCallbackClients, 0x550) X(accessKeyCache, 0x558) X(constantPropertyMap, 0x560) \
    X(selectorQueryCache, 0x568) X(documentClasses, 0x570) X(renderView, 0x578) X(mediaCanStartListeners, 0x580) \
    X(displayChangedObservers, 0x588) X(fullscreenManager, 0x590) X(dynamicMediaQueryDependentImages, 0x598) \
    X(intersectionObservers, 0x5a0) X(intersectionObserversWithPendingNotifications, 0x5b0) \
    X(intersectionObserversInitialUpdateTimer, 0x5c0) X(intersectionObserverData, 0x5f0) X(resizeObservers, 0x5f8) \
    X(loadEventDelayTimer, 0x608) X(viewportArguments, 0x638) X(disabledAdaptations, 0x674) X(eventTiming, 0x678) \
    X(mediaQueryMatcher, 0x6a0) X(mayHaveRenderedSVGForeignObjects, 0x6a8) X(wheelEventTargets, 0x6b0) \
    X(lastHandledUserGestureTimestamp, 0x6b8) X(userActivatedMediaFinishedPlayingTimestamp, 0x6c0) \
    X(scriptedAnimationController, 0x6c8) X(idleCallbackController, 0x6d0) X(pendingTasksTimer, 0x6d8) \
    X(pendingTasks, 0x708) X(highlightRegister, 0x718) X(visualUpdatesSuppressionTimer, 0x720) \
    X(sharedObjectPoolClearTimer, 0x750) X(sharedObjectPool, 0x780) X(localeCache, 0x788) X(templateDocument, 0x790) \
    X(templateDocumentHost, 0x798) X(documentFragmentForInnerOuterHTML, 0x7a0) X(fontSelector, 0x7a8) \
    X(fontLoader, 0x7b0) X(audioProducers, 0x7b8) X(activeSpeechRecognition, 0x7c0) X(inDocumentShadowRoots, 0x7c8) \
    X(idbConnectionProxy, 0x7e0) X(didAssociateFormControlsTimer, 0x7e8) X(cookieCacheExpiryTimer, 0x818) \
    X(socketProvider, 0x848) X(cachedDOMCookies, 0x850) X(overrideLastModified, 0x858) \
    X(associatedFormControls, 0x868) X(disabledFieldsetElementsCount, 0x870) X(dataListElementCount, 0x874) \
    X(listenerTypes, 0x878) X(referencingNodeCount, 0x87c) X(loadEventDelayCount, 0x880) \
    X(lastStyleUpdateSizeForTesting, 0x884) X(throwOnDynamicMarkupInsertionCount, 0x888) \
    X(ignoreOpensDuringUnloadCount, 0x88c) X(ignoreDestructiveWriteCount, 0x890) X(activeParserCount, 0x894) \
    X(styleRecalcCount, 0x898) X(writeRecursionDepth, 0x89c) X(designMode, 0x8a0) X(mediaState, 0x8a4) \
    X(userHasInteractedWithMediaElement, 0x8a8) X(backForwardCacheState, 0x8ac) X(referrerPolicy, 0x8b0) \
    X(readyState, 0x8b4) X(crossOriginOpenerPolicy, 0x8b8) X(mutationObserverTypes, 0x8d8) \
    X(activeParserWasAborted, 0x8d9) X(writeRecursionIsTooDeep, 0x8da) X(wellFormed, 0x8db) X(createRenderers, 0x8dc) \
    X(hasNodesWithNonFinalStyle, 0x8dd) X(hasNodesWithMissingStyle, 0x8de) X(ignorePendingStylesheets, 0x8df) \
    X(hasElementUsingStyleBasedEditability, 0x8e0) X(focusNavigationStartingNodeIsRemoved, 0x8e1) X(printing, 0x8e2) \
    X(paginatedForScreen, 0x8e3) X(compatibilityMode, 0x8e4) X(compatibilityModeLocked, 0x8e5) \
    X(processingLoadEvent, 0x8e6) X(loadEventFinished, 0x8e7) X(visuallyOrdered, 0x8e8) X(bParsing, 0x8e9) \
    X(needsFullStyleRebuild, 0x8ea) X(inStyleRecalc, 0x8eb) X(inRenderTreeUpdate, 0x8ec) \
    X(isResolvingTreeStyle, 0x8ed) X(gotoAnchorNeededAfterStylesheetsLoad, 0x8ee) X(isDNSPrefetchEnabled, 0x8ef) \
    X(haveExplicitlyDisabledDNSPrefetch, 0x8f0) X(isSynthesized, 0x8f1) X(isNonRenderedPlaceholder, 0x8f2) \
    X(isAutofocusProcessed, 0x8f3) X(sawElementsInKnownNamespaces, 0x8f4) X(isSrcdocDocument, 0x8f5) \
    X(hasInjectedPlugInsScript, 0x8f6) X(renderTreeBeingDestroyed, 0x8f7) X(hasPreparedForDestruction, 0x8f8) \
    X(hasStyleWithViewportUnits, 0x8f9) X(needsDOMWindowResizeEvent, 0x8fa) X(needsVisualViewportResizeEvent, 0x8fb) \
    X(needsVisualViewportScrollEvent, 0x8fc) X(isTimerThrottlingEnabled, 0x8fd) X(isSuspended, 0x8fe) \
    X(scheduledTasksAreSuspended, 0x8ff) X(visualUpdatesAllowed, 0x900) \
    X(areDeviceMotionAndOrientationUpdatesSuspended, 0x901) X(userDidInteractWithPage, 0x902) \
    X(didEnqueueFirstContentfulPaint, 0x903) X(pendingScrollEventTargetList, 0x908) X(updateTitleTaskScheduled, 0x910) \
    X(latestFocusTrigger, 0x911) X(orientationNotifier, 0x918) X(logger, 0x930) X(consoleMessageListener, 0x938) \
    X(timeline, 0x940) X(timelinesController, 0x948) X(eventLoop, 0x950) X(documentTaskGroup, 0x958) \
    X(registrableDomainRequestedPageSpecificStorageAccessWithUserInteraction, 0x960) X(referrerOverride, 0x968) \
    X(CSSRegisteredPropertySet, 0x970) X(numberOfRejectedSyncXHRs, 0x978) X(hasEvaluatedUserAgentScripts, 0x97c) \
    X(isRunningUserScripts, 0x97d) X(mayBeDetachedFromFrame, 0x97e) \
    X(shouldPreventEnteringBackForwardCacheForTesting, 0x97f) X(hasLoadedThirdPartyScript, 0x980) \
    X(hasLoadedThirdPartyFrame, 0x981) X(hasVisuallyNonEmptyCustomContent, 0x982) \
    X(visibilityHiddenDueToDismissal, 0x983) X(undoManager, 0x988) X(textManipulationController, 0x990) \
    X(identifiedElementsMap, 0x998) X(editor, 0x9a0) X(selection, 0x9a8) X(fragmentDirective, 0x9b0) \
    X(topLayerElements, 0x9b8) X(whitespaceCache, 0x9d0) X(modalContainerObserver, 0x9d8)

#define NKWEBKIT_HTML_DOCUMENT_LAYOUT(X) \
    X(documentNamedItem, 0x9e0) X(windowNamedItem, 0x9e8)

#define NKWEBKIT_SETTINGS_LAYOUT(X) \
    X(vtable, 0x0) X(page, 0x8) X(minimumDOMTimerInterval, 0x10) X(imageLoadingSettingsTimer, 0x18) \
    X(mediaContentTypesRequiringHardwareSupport, 0x48) X(refCount, 0x58) X(values, 0x60)

#define NKWEBKIT_SETTINGS_VALUES_LAYOUT(X) \
    X(authorAndUserStylesEnabledInspectorOverride, 0x0) X(iceCandidateFilteringEnabledInspectorOverride, 0x2) \
    X(imagesEnabledInspectorOverride, 0x4) X(mediaCaptureRequiresSecureConnectionInspectorOverride, 0x6) \
    X(mockCaptureDevicesEnabledInspectorOverride, 0x8) X(needsSiteSpecificQuirksInspectorOverride, 0xa) \
    X(scriptEnabledInspectorOverride, 0xc) X(showDebugBordersInspectorOverride, 0xe) \
    X(showRepaintCounterInspectorOverride, 0x10) X(webRTCEncryptionEnabledInspectorOverride, 0x12) \
    X(webSecurityEnabledInspectorOverride, 0x14) X(fontGenericFamilies, 0x18) X(backForwardCacheExpirationInterval, 0x50) \
    X(clipboardAccessPolicy, 0x58) X(defaultFixedFontSize, 0x60) X(defaultFontSize, 0x68) X(defaultTextEncodingName, 0x70) \
    X(defaultVideoPosterURL, 0x78) X(deviceHeight, 0x80) X(deviceWidth, 0x84) X(editableLinkBehavior, 0x88) \
    X(editingBehaviorType, 0x89) X(fontLoadTimingOverride, 0x8a) X(fontRenderingMode, 0x8b) \
    X(forcedColorsAreInvertedAccessibilityValue, 0x8c) X(forcedDisplayIsMonochromeAccessibilityValue, 0x8d) \
    X(forcedPrefersContrastAccessibilityValue, 0x8e) X(forcedPrefersReducedMotionAccessibilityValue, 0x8f) \
    X(forcedSupportsHighDynamicRangeValue, 0x90) X(frameFlattening, 0x91) X(ftpDirectoryTemplatePath, 0x98) \
    X(htmlParserScriptingFlagPolicy, 0xa0) X(incrementalRenderingSuppressionTimeoutInSeconds, 0xa8) \
    X(javaScriptRuntimeFlags, 0xb0) X(layoutFallbackWidth, 0xb4) X(layoutViewportHeightExpansionFactor, 0xb8) \
    X(localStorageDatabasePath, 0xc0) X(maxParseDuration, 0xc8) X(maximumAccelerated2dCanvasSize, 0xd0) \
    X(maximumHTMLParserDOMTreeDepth, 0xd4) X(mediaKeysStorageDirectory, 0xd8) X(mediaTypeOverride, 0xe0) \
    X(minimumAccelerated2dCanvasSize, 0xe8) X(minimumFontSize, 0xf0) X(minimumLogicalFontSize, 0xf8) \
    X(passwordEchoDurationInSeconds, 0x100) X(pdfImageCachingPolicy, 0x108) X(pitchCorrectionAlgorithm, 0x109) \
    X(sampledPageTopColorMaxDifference, 0x110) X(sampledPageTopColorMinHeight, 0x118) X(sessionStorageQuota, 0x120) \
    X(storageBlockingPolicy, 0x124) X(systemLayoutDirection, 0x125) X(textDirectionSubmenuInclusionBehavior, 0x126) \
    X(timeWithoutMouseMovementBeforeHidingControls, 0x128) X(userInterfaceDirectionPolicy, 0x130) \
    X(userStyleSheetLocation, 0x138) X(validationMessageTimerMagnification, 0x160) X(visibleDebugOverlayRegions, 0x164)

namespace NKWebKit::WebKitLayouts {

constexpr std::size_t NodeSize = 0x50;
constexpr std::size_t ContainerNodeSize = 0x60;
constexpr std::size_t ElementSize = 0x78;
constexpr std::size_t TemplateElementSize = 0x80;
constexpr std::size_t InputElementSize = 0x108;
constexpr std::size_t MediaElementSize = 0x540;
constexpr std::size_t VideoElementSize = 0x588;
constexpr std::size_t TemplateContentSize = 0x68;
constexpr std::size_t CharacterDataSize = 0x58;
constexpr std::size_t DocumentTypeSize = 0x68;
constexpr std::size_t AttributeSize = 0x10;
constexpr std::size_t ElementDataSize = 0x20;
constexpr std::size_t UniqueElementDataSize = 0x78;
constexpr std::size_t TreeScopeSize = 0x50;
constexpr std::size_t SecurityOriginPolicySize = 0x10;
constexpr std::size_t CrossOriginPolicySize = 0x20;
constexpr std::size_t ScriptExecutionContextSize = 0xc8;
constexpr std::size_t DocumentEventTimingSize = 0x28;
constexpr std::size_t TimerSize = 0x30;
constexpr std::size_t OrientationNotifierSize = 0x18;
constexpr std::size_t SvgDocumentExtensionsSize = 0x58;
constexpr std::size_t StringCallbackSize = 0x18;
constexpr std::size_t DocumentSize = 0x9e0;
constexpr std::size_t HtmlDocumentSize = 0x9f0;
constexpr std::size_t FontGenericFamiliesSize = 0x38;
constexpr std::size_t SettingsValuesSize = 0x190;
constexpr std::size_t SettingsSize = 0x1f0;

}
