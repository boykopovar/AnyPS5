#include "prx/libSceNKWebKit/tests/InspectorTestSupport.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include "prx/libSceNKWebKit/src/InspectorProtocol.hpp"

#include <array>
#include <cstddef>
#include <cstring>
#include <map>
#include <new>
#include <optional>
#include <stdexcept>
#include <utility>

namespace {

using namespace InspectorTest;
using NKWebKit::InspectorAbi::BackendDispatcherHandler;
using NKWebKit::InspectorAbi::CallbackBase;
using NKWebKit::InspectorAbi::DomainBackendDispatcher;
using NKWebKit::InspectorAbi::DomainBackendDispatcherRef;
using NKWebKit::InspectorAbi::SupplementalBackendDispatcher;
using NKWebKit::JsonAbi::Value;

const char* const Protocol[] = {
    "Animation",
    "enable()",
    "disable()",
    "requestEffectTarget(animationId:string) nodeId:int",
    "resolveAnimation(animationId:string objectGroup:string?) object:object",
    "startTracking()",
    "stopTracking()",
    "ApplicationCache",
    "getFramesWithManifests() frameIds:array",
    "enable()",
    "disable()",
    "getManifestForFrame(frameId:string) manifestURL:string",
    "getApplicationCacheForFrame(frameId:string) applicationCache:object",
    "Audit",
    "setup(contextId:int?)",
    "run(test:string contextId:int?) result:object wasThrown:bool?",
    "teardown()",
    "Browser",
    "enable()",
    "disable()",
    "CSS",
    "enable()",
    "disable()",
    "getMatchedStylesForNode(nodeId:int includePseudo:bool? includeInherited:bool?) matchedCSSRules:array? pseudoElements:array? inherited:array?",
    "getInlineStylesForNode(nodeId:int) inlineStyle:object? attributesStyle:object?",
    "getComputedStyleForNode(nodeId:int) computedStyle:array",
    "getFontDataForNode(nodeId:int) primaryFont:object",
    "getAllStyleSheets() headers:array",
    "getStyleSheet(styleSheetId:string) styleSheet:object",
    "getStyleSheetText(styleSheetId:string) text:string",
    "setStyleSheetText(styleSheetId:string text:string)",
    "setStyleText(styleId:object text:string) style:object",
    "setRuleSelector(ruleId:object selector:string) rule:object",
    "createStyleSheet(frameId:string) styleSheetId:string",
    "addRule(styleSheetId:string selector:string) rule:object",
    "getSupportedCSSProperties() cssProperties:array",
    "getSupportedSystemFontFamilyNames() fontFamilyNames:array",
    "forcePseudoState(nodeId:int forcedPseudoClasses:array)",
    "setLayoutContextTypeChangedMode(mode:LayoutContextTypeChangedMode)",
    "Canvas",
    "enable()",
    "disable()",
    "requestNode(canvasId:string) nodeId:int",
    "requestContent(canvasId:string) content:string",
    "requestClientNodes(canvasId:string) clientNodeIds:array",
    "resolveContext(canvasId:string objectGroup:string?) object:object",
    "setRecordingAutoCaptureFrameCount(count:int)",
    "startRecording(canvasId:string frameCount:int? memoryLimit:int?)",
    "stopRecording(canvasId:string)",
    "Console",
    "enable()",
    "disable()",
    "clearMessages()",
    "getLoggingChannels() channels:array",
    "setLoggingChannelLevel(source:ChannelSource level:ChannelLevel)",
    "DOM",
    "getDocument() root:object",
    "requestChildNodes(nodeId:int depth:int?)",
    "querySelector(nodeId:int selector:string) nodeId:int",
    "querySelectorAll(nodeId:int selector:string) nodeIds:array",
    "setNodeName(nodeId:int name:string) nodeId:int",
    "setNodeValue(nodeId:int value:string)",
    "removeNode(nodeId:int)",
    "setAttributeValue(nodeId:int name:string value:string)",
    "setAttributesAsText(nodeId:int text:string name:string?)",
    "removeAttribute(nodeId:int name:string)",
    "getSupportedEventNames() eventNames:array",
    "getEventListenersForNode(nodeId:int) listeners:array",
    "setEventListenerDisabled(eventListenerId:int disabled:bool)",
    "setBreakpointForEventListener(eventListenerId:int options:object?)",
    "removeBreakpointForEventListener(eventListenerId:int)",
    "getAccessibilityPropertiesForNode(nodeId:int) properties:object",
    "getOuterHTML(nodeId:int) outerHTML:string",
    "setOuterHTML(nodeId:int outerHTML:string)",
    "insertAdjacentHTML(nodeId:int position:string html:string)",
    "performSearch(query:string nodeIds:array? caseSensitive:bool?) searchId:string resultCount:int",
    "getSearchResults(searchId:string fromIndex:int toIndex:int) nodeIds:array",
    "discardSearchResults(searchId:string)",
    "requestNode(objectId:string) nodeId:int",
    "setInspectModeEnabled(enabled:bool highlightConfig:object? showRulers:bool?)",
    "highlightRect(x:int y:int width:int height:int color:object? outlineColor:object? usePageCoordinates:bool?)",
    "highlightQuad(quad:array color:object? outlineColor:object? usePageCoordinates:bool?)",
    "highlightSelector(highlightConfig:object selectorString:string frameId:string?)",
    "highlightNode(highlightConfig:object nodeId:int? objectId:string?)",
    "highlightNodeList(nodeIds:array highlightConfig:object)",
    "hideHighlight()",
    "highlightFrame(frameId:string contentColor:object? contentOutlineColor:object?)",
    "showGridOverlay(nodeId:int gridColor:object showLineNames:bool? showLineNumbers:bool? showExtendedGridLines:bool? showTrackSizes:bool? showAreaNames:bool?)",
    "hideGridOverlay(nodeId:int?)",
    "pushNodeByPathToFrontend(path:string) nodeId:int",
    "resolveNode(nodeId:int objectGroup:string?) object:object",
    "getAttributes(nodeId:int) attributes:array",
    "moveTo(nodeId:int targetNodeId:int insertBeforeNodeId:int?) nodeId:int",
    "undo()",
    "redo()",
    "markUndoableState()",
    "focus(nodeId:int)",
    "setInspectedNode(nodeId:int)",
    "setAllowEditingUserAgentShadowTrees(allow:bool)",
    "DOMDebugger",
    "setDOMBreakpoint(nodeId:int type:DOMBreakpointType options:object?)",
    "removeDOMBreakpoint(nodeId:int type:DOMBreakpointType)",
    "setEventBreakpoint(breakpointType:EventBreakpointType eventName:string? options:object?)",
    "removeEventBreakpoint(breakpointType:EventBreakpointType eventName:string?)",
    "setURLBreakpoint(url:string isRegex:bool? options:object?)",
    "removeURLBreakpoint(url:string isRegex:bool?)",
    "DOMStorage",
    "enable()",
    "disable()",
    "getDOMStorageItems(storageId:object) entries:array",
    "setDOMStorageItem(storageId:object key:string value:string)",
    "removeDOMStorageItem(storageId:object key:string)",
    "clearDOMStorageItems(storageId:object)",
    "Database",
    "enable()",
    "disable()",
    "getDatabaseTableNames(databaseId:string) tableNames:array",
    "executeSQL(databaseId:string query:string) async",
    "Debugger",
    "enable()",
    "disable()",
    "setAsyncStackTraceDepth(depth:int)",
    "setBreakpointsActive(active:bool)",
    "setBreakpointByUrl(lineNumber:int url:string? urlRegex:string? columnNumber:int? options:object?) breakpointId:string locations:array",
    "setBreakpoint(location:object options:object?) breakpointId:string actualLocation:object",
    "removeBreakpoint(breakpointId:string)",
    "continueUntilNextRunLoop()",
    "continueToLocation(location:object)",
    "stepNext()",
    "stepOver()",
    "stepInto()",
    "stepOut()",
    "pause()",
    "resume()",
    "searchInContent(scriptId:string query:string caseSensitive:bool? isRegex:bool?) result:array",
    "getScriptSource(scriptId:string) scriptSource:string",
    "getFunctionDetails(functionId:string) details:object",
    "setPauseOnDebuggerStatements(enabled:bool options:object?)",
    "setPauseOnExceptions(state:string options:object?)",
    "setPauseOnAssertions(enabled:bool options:object?)",
    "setPauseOnMicrotasks(enabled:bool options:object?)",
    "setPauseForInternalScripts(shouldPause:bool)",
    "evaluateOnCallFrame(callFrameId:string expression:string objectGroup:string? includeCommandLineAPI:bool? doNotPauseOnExceptionsAndMuteConsole:bool? returnByValue:bool? generatePreview:bool? saveResult:bool? emulateUserGesture:bool?) result:object wasThrown:bool? savedResultIndex:int?",
    "setShouldBlackboxURL(url:string shouldBlackbox:bool caseSensitive:bool? isRegex:bool?)",
    "Heap",
    "enable()",
    "disable()",
    "gc()",
    "snapshot() timestamp:number snapshotData:string",
    "startTracking()",
    "stopTracking()",
    "getPreview(heapObjectId:int) string:string? functionDetails:object? preview:object?",
    "getRemoteObject(heapObjectId:int objectGroup:string?) result:object",
    "Inspector",
    "enable()",
    "disable()",
    "initialized()",
    "LayerTree",
    "enable()",
    "disable()",
    "layersForNode(nodeId:int) layers:array",
    "reasonsForCompositingLayer(layerId:string) compositingReasons:object",
    "Network",
    "enable()",
    "disable()",
    "setExtraHTTPHeaders(headers:object)",
    "getResponseBody(requestId:string) body:string base64Encoded:bool",
    "setResourceCachingDisabled(disabled:bool)",
    "loadResource(frameId:string url:string) async",
    "getSerializedCertificate(requestId:string) serializedCertificate:string",
    "resolveWebSocket(requestId:string objectGroup:string?) object:object",
    "setInterceptionEnabled(enabled:bool)",
    "addInterception(url:string stage:NetworkStage caseSensitive:bool? isRegex:bool?)",
    "removeInterception(url:string stage:NetworkStage caseSensitive:bool? isRegex:bool?)",
    "interceptContinue(requestId:string stage:NetworkStage)",
    "interceptWithRequest(requestId:string url:string? method:string? headers:object? postData:string?)",
    "interceptWithResponse(requestId:string content:string base64Encoded:bool mimeType:string? status:int? statusText:string? headers:object?)",
    "interceptRequestWithResponse(requestId:string content:string base64Encoded:bool mimeType:string status:int statusText:string headers:object)",
    "interceptRequestWithError(requestId:string errorType:ResourceErrorType)",
    "Page",
    "enable()",
    "disable()",
    "reload(ignoreCache:bool? revalidateAllResources:bool?)",
    "navigate(url:string)",
    "overrideUserAgent(value:string?)",
    "overrideSetting(setting:Setting value:bool?)",
    "getCookies() cookies:array",
    "setCookie(cookie:object)",
    "deleteCookie(cookieName:string url:string)",
    "getResourceTree() frameTree:object",
    "getResourceContent(frameId:string url:string) content:string base64Encoded:bool",
    "setBootstrapScript(source:string?)",
    "searchInResource(frameId:string url:string query:string caseSensitive:bool? isRegex:bool? requestId:string?) result:array",
    "searchInResources(text:string caseSensitive:bool? isRegex:bool?) result:array",
    "setShowRulers(result:bool)",
    "setShowPaintRects(result:bool)",
    "setEmulatedMedia(media:string)",
    "snapshotNode(nodeId:int) dataURL:string",
    "snapshotRect(x:int y:int width:int height:int coordinateSystem:CoordinateSystem) dataURL:string",
    "setScreenSizeOverride(width:int? height:int?)",
    "Runtime",
    "parse(source:string) result:SyntaxErrorType message:string? range:object?",
    "evaluate(expression:string objectGroup:string? includeCommandLineAPI:bool? doNotPauseOnExceptionsAndMuteConsole:bool? contextId:int? returnByValue:bool? generatePreview:bool? saveResult:bool? emulateUserGesture:bool?) result:object wasThrown:bool? savedResultIndex:int?",
    "awaitPromise(promiseObjectId:string returnByValue:bool? generatePreview:bool? saveResult:bool?) async",
    "callFunctionOn(objectId:string functionDeclaration:string arguments:array? doNotPauseOnExceptionsAndMuteConsole:bool? returnByValue:bool? generatePreview:bool? emulateUserGesture:bool?) result:object wasThrown:bool?",
    "getPreview(objectId:string) preview:object",
    "getProperties(objectId:string ownProperties:bool? fetchStart:int? fetchCount:int? generatePreview:bool?) properties:array internalProperties:array?",
    "getDisplayableProperties(objectId:string fetchStart:int? fetchCount:int? generatePreview:bool?) properties:array internalProperties:array?",
    "getCollectionEntries(objectId:string objectGroup:string? fetchStart:int? fetchCount:int?) entries:array",
    "saveResult(value:object contextId:int?) savedResultIndex:int?",
    "setSavedResultAlias(alias:string?)",
    "releaseObject(objectId:string)",
    "releaseObjectGroup(objectGroup:string)",
    "enable()",
    "disable()",
    "getRuntimeTypesForVariablesAtOffsets(locations:array) types:array",
    "enableTypeProfiler()",
    "disableTypeProfiler()",
    "enableControlFlowProfiler()",
    "disableControlFlowProfiler()",
    "getBasicBlocks(sourceID:string) basicBlocks:array",
    "ScriptProfiler",
    "startTracking(includeSamples:bool?)",
    "stopTracking()",
    "Target",
    "setPauseOnStart(pauseOnStart:bool)",
    "resume(targetId:string)",
    "sendMessageToTarget(targetId:string message:string)",
    "Timeline",
    "enable()",
    "disable()",
    "start(maxCallStackDepth:int?)",
    "stop()",
    "setAutoCaptureEnabled(enabled:bool)",
    "setInstruments(instruments:array)",
    "Worker",
    "enable()",
    "disable()",
    "initialized(workerId:string)",
    "sendMessageToWorker(workerId:string message:string)",
};

const char* const Enumerations[] = {
    "LayoutContextTypeChangedMode observed=46 all=47",
    "ChannelSource xml=58 javascript=59 network=60 console-api=61 storage=62 appcache=63 rendering=64 css=65 security=66 content-blocker=67 media=68 mediasource=69 webrtc=70 itp-debug=71 private-click-measurement=72 payment-request=73 other=74",
    "ChannelLevel off=75 basic=76 verbose=77",
    "DOMBreakpointType subtree-modified=117 attribute-modified=118 node-removed=119",
    "EventBreakpointType animation-frame=120 interval=121 listener=122 timeout=123",
    "NetworkStage request=164 response=165",
    "ResourceErrorType General=166 AccessControl=167 Cancellation=168 Timeout=169",
    "Setting PrivateClickMeasurementDebugModeEnabled=170 AuthorAndUserStylesEnabled=171 ICECandidateFilteringEnabled=172 ITPDebugModeEnabled=173 ImagesEnabled=174 MediaCaptureRequiresSecureConnection=175 MockCaptureDevicesEnabled=176 NeedsSiteSpecificQuirks=177 ScriptEnabled=178 ShowDebugBorders=179 ShowRepaintCounter=180 WebRTCEncryptionEnabled=181 WebSecurityEnabled=182",
    "CoordinateSystem Viewport=183 Page=184",
    "SyntaxErrorType none=9 irrecoverable=213 unterminated-literal=214 recoverable=215",
};

using Create = DomainBackendDispatcherRef (APS5_VABI*)(BackendDispatcher&, void*);
using Construct = void (APS5_VABI*)(DomainBackendDispatcher*, BackendDispatcher&, void*);
using Delete = void (APS5_VABI*)(SupplementalBackendDispatcher*);
using ConstructHandler = void (APS5_VABI*)(BackendDispatcherHandler*);
using CopyHandler = void (APS5_VABI*)(BackendDispatcherHandler*, const BackendDispatcherHandler&);
using DeleteHandler = void (APS5_VABI*)(BackendDispatcherHandler*);

struct DomainExports {
    std::string_view name;
    Create create;
    Construct constructComplete;
    Construct constructBase;
    Delete destroyComplete;
    Delete destroyBase;
    Delete destroy;
    ConstructHandler constructHandler;
    CopyHandler copyHandler;
    DeleteHandler destroyHandler;
};

const DomainExports Domains[] = {
    {"Animation",
     &_ZN9Inspector26AnimationBackendDispatcher6createERNS_17BackendDispatcherEPNS_33AnimationBackendDispatcherHandlerE,
     &_ZN9Inspector26AnimationBackendDispatcherC1ERNS_17BackendDispatcherEPNS_33AnimationBackendDispatcherHandlerE,
     &_ZN9Inspector26AnimationBackendDispatcherC2ERNS_17BackendDispatcherEPNS_33AnimationBackendDispatcherHandlerE,
     &_ZN9Inspector26AnimationBackendDispatcherD1Ev,
     &_ZN9Inspector26AnimationBackendDispatcherD2Ev,
     &_ZN9Inspector26AnimationBackendDispatcherD0Ev,
     &_ZN9Inspector33AnimationBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector33AnimationBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector33AnimationBackendDispatcherHandlerD0Ev},
    {"ApplicationCache",
     &_ZN9Inspector33ApplicationCacheBackendDispatcher6createERNS_17BackendDispatcherEPNS_40ApplicationCacheBackendDispatcherHandlerE,
     &_ZN9Inspector33ApplicationCacheBackendDispatcherC1ERNS_17BackendDispatcherEPNS_40ApplicationCacheBackendDispatcherHandlerE,
     &_ZN9Inspector33ApplicationCacheBackendDispatcherC2ERNS_17BackendDispatcherEPNS_40ApplicationCacheBackendDispatcherHandlerE,
     &_ZN9Inspector33ApplicationCacheBackendDispatcherD1Ev,
     &_ZN9Inspector33ApplicationCacheBackendDispatcherD2Ev,
     &_ZN9Inspector33ApplicationCacheBackendDispatcherD0Ev,
     &_ZN9Inspector40ApplicationCacheBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector40ApplicationCacheBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector40ApplicationCacheBackendDispatcherHandlerD0Ev},
    {"Audit",
     &_ZN9Inspector22AuditBackendDispatcher6createERNS_17BackendDispatcherEPNS_29AuditBackendDispatcherHandlerE,
     &_ZN9Inspector22AuditBackendDispatcherC1ERNS_17BackendDispatcherEPNS_29AuditBackendDispatcherHandlerE,
     &_ZN9Inspector22AuditBackendDispatcherC2ERNS_17BackendDispatcherEPNS_29AuditBackendDispatcherHandlerE,
     &_ZN9Inspector22AuditBackendDispatcherD1Ev,
     &_ZN9Inspector22AuditBackendDispatcherD2Ev,
     &_ZN9Inspector22AuditBackendDispatcherD0Ev,
     &_ZN9Inspector29AuditBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector29AuditBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector29AuditBackendDispatcherHandlerD0Ev},
    {"Browser",
     &_ZN9Inspector24BrowserBackendDispatcher6createERNS_17BackendDispatcherEPNS_31BrowserBackendDispatcherHandlerE,
     &_ZN9Inspector24BrowserBackendDispatcherC1ERNS_17BackendDispatcherEPNS_31BrowserBackendDispatcherHandlerE,
     &_ZN9Inspector24BrowserBackendDispatcherC2ERNS_17BackendDispatcherEPNS_31BrowserBackendDispatcherHandlerE,
     &_ZN9Inspector24BrowserBackendDispatcherD1Ev,
     &_ZN9Inspector24BrowserBackendDispatcherD2Ev,
     &_ZN9Inspector24BrowserBackendDispatcherD0Ev,
     &_ZN9Inspector31BrowserBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector31BrowserBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector31BrowserBackendDispatcherHandlerD0Ev},
    {"CSS",
     &_ZN9Inspector20CSSBackendDispatcher6createERNS_17BackendDispatcherEPNS_27CSSBackendDispatcherHandlerE,
     &_ZN9Inspector20CSSBackendDispatcherC1ERNS_17BackendDispatcherEPNS_27CSSBackendDispatcherHandlerE,
     &_ZN9Inspector20CSSBackendDispatcherC2ERNS_17BackendDispatcherEPNS_27CSSBackendDispatcherHandlerE,
     &_ZN9Inspector20CSSBackendDispatcherD1Ev,
     &_ZN9Inspector20CSSBackendDispatcherD2Ev,
     &_ZN9Inspector20CSSBackendDispatcherD0Ev,
     &_ZN9Inspector27CSSBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector27CSSBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector27CSSBackendDispatcherHandlerD0Ev},
    {"Canvas",
     &_ZN9Inspector23CanvasBackendDispatcher6createERNS_17BackendDispatcherEPNS_30CanvasBackendDispatcherHandlerE,
     &_ZN9Inspector23CanvasBackendDispatcherC1ERNS_17BackendDispatcherEPNS_30CanvasBackendDispatcherHandlerE,
     nullptr,
     &_ZN9Inspector23CanvasBackendDispatcherD1Ev,
     &_ZN9Inspector23CanvasBackendDispatcherD2Ev,
     &_ZN9Inspector23CanvasBackendDispatcherD0Ev,
     &_ZN9Inspector30CanvasBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector30CanvasBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector30CanvasBackendDispatcherHandlerD0Ev},
    {"Console",
     &_ZN9Inspector24ConsoleBackendDispatcher6createERNS_17BackendDispatcherEPNS_31ConsoleBackendDispatcherHandlerE,
     &_ZN9Inspector24ConsoleBackendDispatcherC1ERNS_17BackendDispatcherEPNS_31ConsoleBackendDispatcherHandlerE,
     &_ZN9Inspector24ConsoleBackendDispatcherC2ERNS_17BackendDispatcherEPNS_31ConsoleBackendDispatcherHandlerE,
     &_ZN9Inspector24ConsoleBackendDispatcherD1Ev,
     &_ZN9Inspector24ConsoleBackendDispatcherD2Ev,
     nullptr,
     &_ZN9Inspector31ConsoleBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector31ConsoleBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector31ConsoleBackendDispatcherHandlerD0Ev},
    {"DOM",
     &_ZN9Inspector20DOMBackendDispatcher6createERNS_17BackendDispatcherEPNS_27DOMBackendDispatcherHandlerE,
     &_ZN9Inspector20DOMBackendDispatcherC1ERNS_17BackendDispatcherEPNS_27DOMBackendDispatcherHandlerE,
     &_ZN9Inspector20DOMBackendDispatcherC2ERNS_17BackendDispatcherEPNS_27DOMBackendDispatcherHandlerE,
     &_ZN9Inspector20DOMBackendDispatcherD1Ev,
     &_ZN9Inspector20DOMBackendDispatcherD2Ev,
     &_ZN9Inspector20DOMBackendDispatcherD0Ev,
     &_ZN9Inspector27DOMBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector27DOMBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector27DOMBackendDispatcherHandlerD0Ev},
    {"DOMDebugger",
     &_ZN9Inspector28DOMDebuggerBackendDispatcher6createERNS_17BackendDispatcherEPNS_35DOMDebuggerBackendDispatcherHandlerE,
     &_ZN9Inspector28DOMDebuggerBackendDispatcherC1ERNS_17BackendDispatcherEPNS_35DOMDebuggerBackendDispatcherHandlerE,
     &_ZN9Inspector28DOMDebuggerBackendDispatcherC2ERNS_17BackendDispatcherEPNS_35DOMDebuggerBackendDispatcherHandlerE,
     &_ZN9Inspector28DOMDebuggerBackendDispatcherD1Ev,
     &_ZN9Inspector28DOMDebuggerBackendDispatcherD2Ev,
     nullptr,
     &_ZN9Inspector35DOMDebuggerBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector35DOMDebuggerBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector35DOMDebuggerBackendDispatcherHandlerD0Ev},
    {"DOMStorage",
     &_ZN9Inspector27DOMStorageBackendDispatcher6createERNS_17BackendDispatcherEPNS_34DOMStorageBackendDispatcherHandlerE,
     &_ZN9Inspector27DOMStorageBackendDispatcherC1ERNS_17BackendDispatcherEPNS_34DOMStorageBackendDispatcherHandlerE,
     &_ZN9Inspector27DOMStorageBackendDispatcherC2ERNS_17BackendDispatcherEPNS_34DOMStorageBackendDispatcherHandlerE,
     &_ZN9Inspector27DOMStorageBackendDispatcherD1Ev,
     &_ZN9Inspector27DOMStorageBackendDispatcherD2Ev,
     &_ZN9Inspector27DOMStorageBackendDispatcherD0Ev,
     &_ZN9Inspector34DOMStorageBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector34DOMStorageBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector34DOMStorageBackendDispatcherHandlerD0Ev},
    {"Database",
     &_ZN9Inspector25DatabaseBackendDispatcher6createERNS_17BackendDispatcherEPNS_32DatabaseBackendDispatcherHandlerE,
     &_ZN9Inspector25DatabaseBackendDispatcherC1ERNS_17BackendDispatcherEPNS_32DatabaseBackendDispatcherHandlerE,
     &_ZN9Inspector25DatabaseBackendDispatcherC2ERNS_17BackendDispatcherEPNS_32DatabaseBackendDispatcherHandlerE,
     &_ZN9Inspector25DatabaseBackendDispatcherD1Ev,
     &_ZN9Inspector25DatabaseBackendDispatcherD2Ev,
     &_ZN9Inspector25DatabaseBackendDispatcherD0Ev,
     &_ZN9Inspector32DatabaseBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector32DatabaseBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector32DatabaseBackendDispatcherHandlerD0Ev},
    {"Debugger",
     &_ZN9Inspector25DebuggerBackendDispatcher6createERNS_17BackendDispatcherEPNS_32DebuggerBackendDispatcherHandlerE,
     &_ZN9Inspector25DebuggerBackendDispatcherC1ERNS_17BackendDispatcherEPNS_32DebuggerBackendDispatcherHandlerE,
     &_ZN9Inspector25DebuggerBackendDispatcherC2ERNS_17BackendDispatcherEPNS_32DebuggerBackendDispatcherHandlerE,
     &_ZN9Inspector25DebuggerBackendDispatcherD1Ev,
     &_ZN9Inspector25DebuggerBackendDispatcherD2Ev,
     &_ZN9Inspector25DebuggerBackendDispatcherD0Ev,
     &_ZN9Inspector32DebuggerBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector32DebuggerBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector32DebuggerBackendDispatcherHandlerD0Ev},
    {"Heap",
     nullptr,
     &_ZN9Inspector21HeapBackendDispatcherC1ERNS_17BackendDispatcherEPNS_28HeapBackendDispatcherHandlerE,
     &_ZN9Inspector21HeapBackendDispatcherC2ERNS_17BackendDispatcherEPNS_28HeapBackendDispatcherHandlerE,
     &_ZN9Inspector21HeapBackendDispatcherD1Ev,
     &_ZN9Inspector21HeapBackendDispatcherD2Ev,
     nullptr,
     &_ZN9Inspector28HeapBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector28HeapBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector28HeapBackendDispatcherHandlerD0Ev},
    {"Inspector",
     &_ZN9Inspector26InspectorBackendDispatcher6createERNS_17BackendDispatcherEPNS_33InspectorBackendDispatcherHandlerE,
     &_ZN9Inspector26InspectorBackendDispatcherC1ERNS_17BackendDispatcherEPNS_33InspectorBackendDispatcherHandlerE,
     &_ZN9Inspector26InspectorBackendDispatcherC2ERNS_17BackendDispatcherEPNS_33InspectorBackendDispatcherHandlerE,
     &_ZN9Inspector26InspectorBackendDispatcherD1Ev,
     &_ZN9Inspector26InspectorBackendDispatcherD2Ev,
     &_ZN9Inspector26InspectorBackendDispatcherD0Ev,
     &_ZN9Inspector33InspectorBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector33InspectorBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector33InspectorBackendDispatcherHandlerD0Ev},
    {"LayerTree",
     &_ZN9Inspector26LayerTreeBackendDispatcher6createERNS_17BackendDispatcherEPNS_33LayerTreeBackendDispatcherHandlerE,
     &_ZN9Inspector26LayerTreeBackendDispatcherC1ERNS_17BackendDispatcherEPNS_33LayerTreeBackendDispatcherHandlerE,
     &_ZN9Inspector26LayerTreeBackendDispatcherC2ERNS_17BackendDispatcherEPNS_33LayerTreeBackendDispatcherHandlerE,
     &_ZN9Inspector26LayerTreeBackendDispatcherD1Ev,
     &_ZN9Inspector26LayerTreeBackendDispatcherD2Ev,
     &_ZN9Inspector26LayerTreeBackendDispatcherD0Ev,
     &_ZN9Inspector33LayerTreeBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector33LayerTreeBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector33LayerTreeBackendDispatcherHandlerD0Ev},
    {"Network",
     &_ZN9Inspector24NetworkBackendDispatcher6createERNS_17BackendDispatcherEPNS_31NetworkBackendDispatcherHandlerE,
     &_ZN9Inspector24NetworkBackendDispatcherC1ERNS_17BackendDispatcherEPNS_31NetworkBackendDispatcherHandlerE,
     &_ZN9Inspector24NetworkBackendDispatcherC2ERNS_17BackendDispatcherEPNS_31NetworkBackendDispatcherHandlerE,
     &_ZN9Inspector24NetworkBackendDispatcherD1Ev,
     &_ZN9Inspector24NetworkBackendDispatcherD2Ev,
     &_ZN9Inspector24NetworkBackendDispatcherD0Ev,
     &_ZN9Inspector31NetworkBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector31NetworkBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector31NetworkBackendDispatcherHandlerD0Ev},
    {"Page",
     &_ZN9Inspector21PageBackendDispatcher6createERNS_17BackendDispatcherEPNS_28PageBackendDispatcherHandlerE,
     &_ZN9Inspector21PageBackendDispatcherC1ERNS_17BackendDispatcherEPNS_28PageBackendDispatcherHandlerE,
     &_ZN9Inspector21PageBackendDispatcherC2ERNS_17BackendDispatcherEPNS_28PageBackendDispatcherHandlerE,
     &_ZN9Inspector21PageBackendDispatcherD1Ev,
     &_ZN9Inspector21PageBackendDispatcherD2Ev,
     nullptr,
     &_ZN9Inspector28PageBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector28PageBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector28PageBackendDispatcherHandlerD0Ev},
    {"Runtime",
     &_ZN9Inspector24RuntimeBackendDispatcher6createERNS_17BackendDispatcherEPNS_31RuntimeBackendDispatcherHandlerE,
     &_ZN9Inspector24RuntimeBackendDispatcherC1ERNS_17BackendDispatcherEPNS_31RuntimeBackendDispatcherHandlerE,
     &_ZN9Inspector24RuntimeBackendDispatcherC2ERNS_17BackendDispatcherEPNS_31RuntimeBackendDispatcherHandlerE,
     &_ZN9Inspector24RuntimeBackendDispatcherD1Ev,
     &_ZN9Inspector24RuntimeBackendDispatcherD2Ev,
     &_ZN9Inspector24RuntimeBackendDispatcherD0Ev,
     &_ZN9Inspector31RuntimeBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector31RuntimeBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector31RuntimeBackendDispatcherHandlerD0Ev},
    {"ScriptProfiler",
     &_ZN9Inspector31ScriptProfilerBackendDispatcher6createERNS_17BackendDispatcherEPNS_38ScriptProfilerBackendDispatcherHandlerE,
     &_ZN9Inspector31ScriptProfilerBackendDispatcherC1ERNS_17BackendDispatcherEPNS_38ScriptProfilerBackendDispatcherHandlerE,
     &_ZN9Inspector31ScriptProfilerBackendDispatcherC2ERNS_17BackendDispatcherEPNS_38ScriptProfilerBackendDispatcherHandlerE,
     &_ZN9Inspector31ScriptProfilerBackendDispatcherD1Ev,
     &_ZN9Inspector31ScriptProfilerBackendDispatcherD2Ev,
     &_ZN9Inspector31ScriptProfilerBackendDispatcherD0Ev,
     &_ZN9Inspector38ScriptProfilerBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector38ScriptProfilerBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector38ScriptProfilerBackendDispatcherHandlerD0Ev},
    {"Target",
     &_ZN9Inspector23TargetBackendDispatcher6createERNS_17BackendDispatcherEPNS_30TargetBackendDispatcherHandlerE,
     &_ZN9Inspector23TargetBackendDispatcherC1ERNS_17BackendDispatcherEPNS_30TargetBackendDispatcherHandlerE,
     &_ZN9Inspector23TargetBackendDispatcherC2ERNS_17BackendDispatcherEPNS_30TargetBackendDispatcherHandlerE,
     &_ZN9Inspector23TargetBackendDispatcherD1Ev,
     &_ZN9Inspector23TargetBackendDispatcherD2Ev,
     &_ZN9Inspector23TargetBackendDispatcherD0Ev,
     &_ZN9Inspector30TargetBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector30TargetBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector30TargetBackendDispatcherHandlerD0Ev},
    {"Timeline",
     &_ZN9Inspector25TimelineBackendDispatcher6createERNS_17BackendDispatcherEPNS_32TimelineBackendDispatcherHandlerE,
     &_ZN9Inspector25TimelineBackendDispatcherC1ERNS_17BackendDispatcherEPNS_32TimelineBackendDispatcherHandlerE,
     &_ZN9Inspector25TimelineBackendDispatcherC2ERNS_17BackendDispatcherEPNS_32TimelineBackendDispatcherHandlerE,
     &_ZN9Inspector25TimelineBackendDispatcherD1Ev,
     &_ZN9Inspector25TimelineBackendDispatcherD2Ev,
     &_ZN9Inspector25TimelineBackendDispatcherD0Ev,
     nullptr,
     &_ZN9Inspector32TimelineBackendDispatcherHandlerC2ERKS0_,
     nullptr},
    {"Worker",
     &_ZN9Inspector23WorkerBackendDispatcher6createERNS_17BackendDispatcherEPNS_30WorkerBackendDispatcherHandlerE,
     &_ZN9Inspector23WorkerBackendDispatcherC1ERNS_17BackendDispatcherEPNS_30WorkerBackendDispatcherHandlerE,
     &_ZN9Inspector23WorkerBackendDispatcherC2ERNS_17BackendDispatcherEPNS_30WorkerBackendDispatcherHandlerE,
     &_ZN9Inspector23WorkerBackendDispatcherD1Ev,
     &_ZN9Inspector23WorkerBackendDispatcherD2Ev,
     &_ZN9Inspector23WorkerBackendDispatcherD0Ev,
     &_ZN9Inspector30WorkerBackendDispatcherHandlerC2Ev,
     &_ZN9Inspector30WorkerBackendDispatcherHandlerC2ERKS0_,
     &_ZN9Inspector30WorkerBackendDispatcherHandlerD0Ev},
};

enum class Kind { Boolean, Integer, Number, String, Object, Array, Enum };

struct Field {
    std::string name;
    std::string type;
    Kind kind;
    bool isOptional;
};

struct Command {
    std::string domain;
    std::string name;
    std::size_t slot;
    std::vector<Field> parameters;
    std::vector<Field> results;
    bool isAsync;
};

struct EnumEntry {
    std::string name;
    int number;
};

std::vector<std::string> Split(const std::string& text, char separator) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find(separator, start);
        if (end == std::string::npos) end = text.size();
        if (end > start) parts.push_back(text.substr(start, end - start));
        start = end + 1;
    }
    return parts;
}

std::map<std::string, std::vector<EnumEntry>> ReadEnumerations() {
    std::map<std::string, std::vector<EnumEntry>> enumerations;
    for (const char* line : Enumerations) {
        std::vector<std::string> words = Split(line, ' ');
        std::vector<EnumEntry>& entries = enumerations[words[0]];
        for (std::size_t i = 1; i < words.size(); ++i) {
            const std::size_t equals = words[i].find('=');
            entries.push_back({words[i].substr(0, equals), std::atoi(words[i].c_str() + equals + 1)});
        }
    }
    return enumerations;
}

const std::map<std::string, std::vector<EnumEntry>> EnumEntries = ReadEnumerations();

Field ReadField(std::string text) {
    const bool isOptional = text.back() == '?';
    if (isOptional) text.pop_back();
    const std::size_t colon = text.find(':');
    const std::string type = text.substr(colon + 1);
    static const std::map<std::string, Kind> kinds = {{"bool", Kind::Boolean}, {"int", Kind::Integer}, {"number", Kind::Number}, {"string", Kind::String}, {"object", Kind::Object}, {"array", Kind::Array}};
    const auto kind = kinds.find(type);
    return {text.substr(0, colon), type, kind == kinds.end() ? Kind::Enum : kind->second, isOptional};
}

std::vector<Command> ReadCommands() {
    std::vector<Command> commands;
    std::string domain;
    std::size_t slot = 0;
    for (const std::string line : Protocol) {
        const std::size_t open = line.find('(');
        if (open == std::string::npos) {
            domain = line;
            slot = 0;
            continue;
        }
        const std::size_t close = line.find(')');
        Command command{domain, line.substr(0, open), slot++, {}, {}, false};
        for (const std::string& field : Split(line.substr(open + 1, close - open - 1), ' ')) command.parameters.push_back(ReadField(field));
        const std::string results = line.substr(close + 1);
        command.isAsync = results == " async";
        if (!command.isAsync) {
            for (const std::string& field : Split(results, ' ')) command.results.push_back(ReadField(field));
        }
        commands.push_back(command);
    }
    return commands;
}

const std::vector<Command> Commands = ReadCommands();

const DomainExports& ExportsOf(std::string_view name) {
    for (const DomainExports& domain : Domains) {
        if (domain.name == name) return domain;
    }
    Require(false);
    std::abort();
}

enum class Outcome { Success, RequiredOnly, NullText, NullObject, UnknownEnum, Failure, EmptyFailure };
enum class Reply { Failure, Keep, Drop };

const Command* expected;
Outcome outcome;
Reply reply;
std::string call;
CallbackBase* keptCallback;
const DomainBackendDispatcher* calledDispatcher;
std::vector<Value*> givenResults;
unsigned char unwritten = 0xa5;

std::string TextOf(const Value* value) {
    if (!value) return "-";
    const NKWebKit::JsonAbi::ValueType type = value->valueType;
    if (type == NKWebKit::JsonAbi::ValueType::Object) return "object" + std::to_string(static_cast<const NKWebKit::JsonAbi::Object*>(value)->order.size);
    if (type == NKWebKit::JsonAbi::ValueType::Array) return "array" + std::to_string(static_cast<const NKWebKit::JsonAbi::Array*>(value)->elements.size);
    return "other";
}

std::string NameOf(const Field& field, int number) {
    for (const EnumEntry& entry : EnumEntries.at(field.type)) {
        if (entry.number == number) return entry.name;
    }
    return "unknown" + std::to_string(number);
}

std::string DescribeArgument(const Field& field, std::uint64_t word) {
    const void* const pointer = reinterpret_cast<const void*>(word);
    switch (field.kind) {
    case Kind::Boolean: {
        const std::optional<bool> value = field.isOptional ? *static_cast<const std::optional<bool>*>(pointer) : std::optional<bool>(static_cast<bool>(word));
        Require(field.isOptional || word <= 1);
        return !value ? "-" : *value ? "true" : "false";
    }
    case Kind::Integer:
    case Kind::Enum: {
        const std::optional<int> value = field.isOptional ? *static_cast<const std::optional<int>*>(pointer) : std::optional<int>(static_cast<int>(word));
        return !value ? "-" : field.kind == Kind::Enum ? NameOf(field, *value) : std::to_string(*value);
    }
    case Kind::String:
        return Read(static_cast<const String*>(pointer)->impl);
    default:
        return TextOf(*static_cast<Value* const*>(pointer));
    }
}

template<typename T>
void Store(unsigned char* storage, std::size_t offset, T value) {
    std::memcpy(storage + offset, &value, sizeof(value));
}

StringImpl* LeakText(std::string_view text) {
    String string = Make(text);
    return std::exchange(string.impl, nullptr);
}

struct ResultLayout {
    const char* types;
    std::array<std::size_t, 3> offsets;
    std::size_t hasValue;
};

const ResultLayout ResultLayouts[] = {
    {"", {}, 8},
    {"i", {0}, 8},
    {"i?", {0}, 8},
    {"s", {0}, 8},
    {"j", {0}, 8},
    {"jj?", {0, 8}, 16},
    {"j?j?", {0, 8}, 16},
    {"jb?", {0, 8}, 16},
    {"ds", {0, 8}, 16},
    {"sb", {0, 8}, 16},
    {"si", {0, 8}, 16},
    {"sj", {0, 8}, 16},
    {"jb?i?", {0, 8, 12}, 24},
    {"es?j?", {0, 8, 16}, 24},
    {"s?j?j?", {0, 8, 16}, 24},
    {"j?j?j?", {0, 8, 16}, 24},
};

const ResultLayout& LayoutOf(const Command& command) {
    std::string types;
    for (const Field& field : command.results) {
        types += "bidsjje"[static_cast<int>(field.kind)];
        if (field.isOptional) types += '?';
    }
    for (const ResultLayout& layout : ResultLayouts) {
        if (types == layout.types) return layout;
    }
    Require(false);
    std::abort();
}

void StoreResults(unsigned char* storage, const Command& command) {
    const ResultLayout& layout = LayoutOf(command);
    std::memset(storage, unwritten, layout.hasValue + 1);
    if (outcome == Outcome::Failure || outcome == Outcome::EmptyFailure) {
        Store(storage, 0, LeakText(outcome == Outcome::Failure ? "handler failed" : ""));
        storage[layout.hasValue] = 0;
        return;
    }
    storage[layout.hasValue] = 1;
    const bool isInvalid = outcome == Outcome::NullObject || outcome == Outcome::UnknownEnum;
    for (std::size_t i = 0; i < command.results.size(); ++i) {
        const Field& field = command.results[i];
        const std::size_t offset = layout.offsets[i];
        const bool isPresent = !field.isOptional || outcome == Outcome::Success;
        switch (field.kind) {
        case Kind::Boolean:
            if (field.isOptional) Store(storage, offset, isPresent ? std::optional<bool>(true) : std::nullopt);
            else Store(storage, offset, true);
            break;
        case Kind::Integer:
            if (field.isOptional) Store(storage, offset, isPresent ? std::optional<int>(-7) : std::nullopt);
            else Store(storage, offset, -7);
            break;
        case Kind::Number:
            Store(storage, offset, 2.5);
            break;
        case Kind::Enum:
            Store(storage, offset, outcome == Outcome::UnknownEnum ? -1 : EnumEntries.at(field.type).back().number);
            break;
        case Kind::String:
            Store(storage, offset, isPresent && !isInvalid && outcome != Outcome::NullText ? LeakText("text" + std::to_string(i)) : nullptr);
            break;
        case Kind::Object:
        case Kind::Array: {
            Value* value = nullptr;
            if (isPresent && !isInvalid && field.kind == Kind::Object) value = _ZN3WTF8JSONImpl6Object6createEv().Leak();
            if (isPresent && !isInvalid && field.kind == Kind::Array) value = _ZN3WTF8JSONImpl5Array6createEv().Leak();
            if (value) {
                ++value->refCount;
                givenResults.push_back(value);
            }
            Store(storage, offset, value);
        }
        }
    }
}

std::string SuccessResponse(const Command& command, int id) {
    std::string text = "{\"result\":{";
    for (std::size_t i = 0; i < command.results.size(); ++i) {
        const Field& field = command.results[i];
        if (field.isOptional && outcome != Outcome::Success) continue;
        if (text.back() != '{') text += ',';
        const std::string values[] = {"true", "-7", "2.5", outcome == Outcome::NullText ? "\"\"" : "\"text" + std::to_string(i) + "\"", "{}", "[]", field.kind == Kind::Enum ? "\"" + EnumEntries.at(field.type).back().name + "\"" : ""};
        text += "\"" + field.name + "\":" + values[static_cast<int>(field.kind)];
    }
    return text + "},\"id\":" + std::to_string(id) + "}";
}

void ReceiveCallback(CallbackBase** callback) {
    Require((*callback)->refCount == 1 && (*callback)->backendDispatcher->refCount > 1 && !(*callback)->alreadySent);
    if (reply == Reply::Failure) _ZN9Inspector17BackendDispatcher12CallbackBase11sendFailureERKN3WTF6StringE(*callback, Make("later"));
    if (reply == Reply::Keep) keptCallback = std::exchange(*callback, nullptr);
}

std::uint64_t Receive(std::size_t slot, const std::uint64_t* words);

template<std::size_t TSlot>
std::uint64_t APS5_VABI Slot(std::uint64_t a, std::uint64_t b, std::uint64_t c, std::uint64_t d, std::uint64_t e, std::uint64_t f, std::uint64_t g, std::uint64_t h, std::uint64_t i, std::uint64_t j, std::uint64_t k) {
    const std::uint64_t words[] = {a, b, c, d, e, f, g, h, i, j, k};
    return Receive(TSlot, words);
}

template<std::size_t... TSlots>
std::array<const void*, sizeof...(TSlots)> MakeSlots(std::index_sequence<TSlots...>) {
    return {reinterpret_cast<const void*>(&Slot<TSlots>)...};
}

const std::array<const void*, 64> HandlerSlots = MakeSlots(std::make_index_sequence<64>());
BackendDispatcherHandler handler{HandlerSlots.data()};

std::uint64_t Receive(std::size_t slot, const std::uint64_t* words) {
    Require(call.empty() && slot == expected->slot);
    Require(calledDispatcher->refCount == 2);
    const std::uint64_t result = words[0];
    std::size_t next = expected->isAsync ? 0 : 1;
    Require(words[next++] == reinterpret_cast<std::uintptr_t>(&handler));
    call = "called";
    for (const Field& field : expected->parameters) call += " " + DescribeArgument(field, words[next++]);
    if (expected->isAsync) ReceiveCallback(reinterpret_cast<CallbackBase**>(words[next]));
    else StoreResults(reinterpret_cast<unsigned char*>(result), *expected);
    return result;
}

std::string LiteralFor(const Field& field, std::size_t index) {
    switch (field.kind) {
    case Kind::Boolean:
        return index % 2 ? "false" : "true";
    case Kind::Integer:
        return std::to_string(static_cast<int>(index) * 100 - 1);
    case Kind::String:
        return "\"s" + std::to_string(index) + "\"";
    case Kind::Object:
        return "{\"a\":1,\"b\":[]}";
    case Kind::Array:
        return "[1,2,3]";
    default:
        return "\"" + EnumEntries.at(field.type)[0].name + "\"";
    }
}

std::string ArgumentFor(const Field& field, std::size_t index) {
    const std::string literal = LiteralFor(field, index);
    if (field.kind == Kind::Object) return "object2";
    if (field.kind == Kind::Array) return "array3";
    return literal.front() == '"' ? literal.substr(1, literal.size() - 2) : literal;
}

const char* TypeNameOf(const Field& field) {
    const char* const names[] = {"Boolean", "Integer", "Number", "String", "Object", "Array", "String"};
    return names[static_cast<int>(field.kind)];
}

struct Trial {
    std::string request;
    std::string arguments;
};

constexpr std::size_t None = static_cast<std::size_t>(-1);

Trial MakeTrial(const Command& command, int id, bool withOptional, std::size_t omitted = None, std::size_t replaced = None, const std::string& replacement = "", const std::string& replacedArgument = "") {
    Trial trial{"{\"id\":" + std::to_string(id) + ",\"method\":\"" + command.domain + "." + command.name + "\",\"params\":{", "called"};
    for (std::size_t i = 0; i < command.parameters.size(); ++i) {
        const Field& field = command.parameters[i];
        if (i == omitted || (field.isOptional && !withOptional)) {
            trial.arguments += field.kind == Kind::String ? " <null>" : " -";
            continue;
        }
        if (trial.request.back() != '{') trial.request += ',';
        trial.request += "\"" + field.name + "\":" + (i == replaced ? replacement : LiteralFor(field, i));
        trial.arguments += " " + (i == replaced ? replacedArgument : ArgumentFor(field, i));
    }
    trial.request += "}}";
    return trial;
}

struct Target {
    Session session;
    DomainBackendDispatcherRef dispatcher;

    explicit Target(const DomainExports& domain) : dispatcher(Make(domain, *session.backend)) {
        Require(session.backend->refCount == 2 && dispatcher.ptr->refCount == 1 && dispatcher.ptr->backendDispatcher == session.backend && dispatcher.ptr->agent == &handler);
        calledDispatcher = dispatcher.ptr;
    }
    ~Target() { Require(dispatcher.ptr->refCount == 1 && session.backend->refCount == 2); }

    static DomainBackendDispatcherRef Make(const DomainExports& domain, BackendDispatcher& backend) {
        if (domain.create) return domain.create(backend, &handler);
        auto* const storage = static_cast<DomainBackendDispatcher*>(_ZN3WTF10fastMallocEm(sizeof(DomainBackendDispatcher)));
        domain.constructComplete(storage, backend, &handler);
        return DomainBackendDispatcherRef(storage);
    }

    void Check(const std::string& request, const std::string& arguments, const std::string& response) {
        call.clear();
        const std::string actual = session.Dispatch(request);
        RequireText(call, arguments);
        RequireText(actual, response);
        for (Value* value : givenResults) {
            Require(value->refCount == 1);
            NKWebKit::JsonAbi::Deref(value);
        }
        givenResults.clear();
    }
};

void TestCalls(Target& target, const Command& command) {
    reply = Reply::Failure;
    int id = 0;
    for (const unsigned char fill : {0x00, 0xa5}) {
        unwritten = fill;
        for (const Outcome next : {Outcome::Success, Outcome::RequiredOnly, Outcome::NullText, Outcome::Failure, Outcome::EmptyFailure}) {
            outcome = next;
            const Trial trial = MakeTrial(command, ++id, outcome != Outcome::RequiredOnly);
            std::string response = SuccessResponse(command, id);
            if (outcome == Outcome::Failure) response = ErrorResponse({{-32000, "handler failed"}}, std::to_string(id));
            if (outcome == Outcome::EmptyFailure) response = ErrorResponse({{-32000, ""}}, std::to_string(id));
            if (command.isAsync) response = ErrorResponse({{-32000, "later"}}, std::to_string(id));
            target.Check(trial.request, trial.arguments, response);
        }
    }
    outcome = Outcome::Success;
}

void TestParameterErrors(Target& target, const Command& command) {
    const ExpectedError summary{-32602, "Some arguments of method '" + command.domain + "." + command.name + "' can't be processed"};
    const std::string success = command.isAsync ? ErrorResponse({{-32000, "later"}}, "5") : SuccessResponse(command, 5);
    for (std::size_t i = 0; i < command.parameters.size(); ++i) {
        const Field& field = command.parameters[i];
        const std::string type = TypeNameOf(field);
        const Trial omitted = MakeTrial(command, 5, true, i);
        if (field.isOptional) target.Check(omitted.request, omitted.arguments, success);
        else target.Check(omitted.request, "", ErrorResponse({{-32602, "Parameter '" + field.name + "' with type '" + type + "' was not found."}, summary}, "5"));
        const std::string wrong[] = {"5", "\"5\"", "null", "[]", "{}", "true"};
        const std::size_t accepted[] = {5, 0, 0, 1, 4, 3, 1};
        for (std::size_t w = 0; w < std::size(wrong); ++w) {
            if (w == accepted[static_cast<int>(field.kind)]) continue;
            const Trial replaced = MakeTrial(command, 5, true, None, i, wrong[w]);
            target.Check(replaced.request, "", ErrorResponse({{-32602, "Parameter '" + field.name + "' has wrong type. It must be '" + type + "'."}, summary}, "5"));
        }
    }

    std::vector<ExpectedError> missing;
    for (const Field& field : command.parameters) {
        if (!field.isOptional) missing.push_back({-32602, "'params' object must contain required parameter '" + field.name + "' with type '" + TypeNameOf(field) + "'."});
    }
    const std::string head = "{\"id\":5,\"method\":\"" + command.domain + "." + command.name + "\"";
    const Trial bare = MakeTrial(command, 5, false);
    for (const char* const tail : {"}", ",\"params\":null}", ",\"params\":[1]}", ",\"params\":\"nodeId\"}"}) {
        if (missing.empty()) {
            target.Check(head + tail, bare.arguments, success);
            continue;
        }
        std::vector<ExpectedError> errors = missing;
        errors.push_back(summary);
        target.Check(head + tail, "", ErrorResponse(errors, "5"));
    }
}

void TestEnumerations(Target& target, const Command& command) {
    for (std::size_t i = 0; i < command.parameters.size(); ++i) {
        const Field& field = command.parameters[i];
        if (field.kind != Kind::Enum) continue;
        for (const EnumEntry& entry : EnumEntries.at(field.type)) {
            const Trial trial = MakeTrial(command, 6, true, None, i, "\"" + entry.name + "\"", entry.name);
            target.Check(trial.request, trial.arguments, SuccessResponse(command, 6));
        }
        for (const std::string unknown : {"", "Unknown", "none"}) {
            const Trial trial = MakeTrial(command, 6, true, None, i, "\"" + unknown + "\"", "-");
            if (field.isOptional) target.Check(trial.request, trial.arguments, SuccessResponse(command, 6));
            else target.Check(trial.request, "", ErrorResponse({{-32000, "Unknown " + field.name + ": " + unknown}}, "6"));
        }
    }
}

void TestCallbacks(Target& target, const Command& command) {
    if (!command.isAsync) return;
    const Trial trial = MakeTrial(command, 7, true);
    reply = Reply::Drop;
    target.Check(trial.request, trial.arguments, "<none>");
    reply = Reply::Keep;
    target.Check(trial.request, trial.arguments, "<none>");
    Require(keptCallback->refCount == 1 && target.session.backend->refCount == 3 && keptCallback->requestId == 7);
    _ZN9Inspector17BackendDispatcher12CallbackBase11sendFailureERKN3WTF6StringE(keptCallback, Make("kept"));
    RequireText(target.session.TakeMessage(), ErrorResponse({{-32000, "kept"}}, "7"));
    _ZN9Inspector17BackendDispatcher12CallbackBase11sendFailureERKN3WTF6StringE(keptCallback, Make("again"));
    RequireText(target.session.TakeMessage(), "<none>");
    if (command.domain == "Network") _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallbackD1Ev(keptCallback);
    else _ZN9Inspector32DatabaseBackendDispatcherHandler18ExecuteSQLCallbackD1Ev(keptCallback);
    _ZN3WTF8fastFreeEPv(keptCallback);
    Require(target.session.backend->refCount == 2);
}

void TestInvalidResults(Target& target, const Command& command) {
    const auto hasResult = [&command](auto predicate) { return std::any_of(command.results.begin(), command.results.end(), predicate); };
    const auto requireRefusal = [&](Outcome invalid) {
        const Trial trial = MakeTrial(command, 4, true);
        const String request = Make(trial.request);
        outcome = invalid;
        call.clear();
        RequireThrows<std::invalid_argument>([&] { _ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE(target.session.backend, request); });
        outcome = Outcome::Success;
        RequireText(call, trial.arguments);
        RequireText(target.session.TakeMessage(), "<none>");
    };
    if (hasResult([](const Field& field) { return !field.isOptional && (field.kind == Kind::Object || field.kind == Kind::Array); })) requireRefusal(Outcome::NullObject);
    if (hasResult([](const Field& field) { return field.kind == Kind::Enum; })) requireRefusal(Outcome::UnknownEnum);
}

void TestNullHandler(const DomainExports& domain) {
    context = std::string(domain.name) + " null handler";
    Session session;
    DomainBackendDispatcher object{};
    domain.constructComplete(&object, *session.backend, nullptr);
    for (const Command& command : Commands) {
        if (command.domain != domain.name) continue;
        const String request = Make(MakeTrial(command, 4, true).request);
        RequireThrows<std::invalid_argument>([&] { _ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE(session.backend, request); });
        Require(session.channel.messages.empty() && object.refCount == 1);
    }
    object.vtable->completeDestructor(&object);
}

void TestUnknownCommands(Target& target, const std::string& domain) {
    for (const std::string name : {"Enable", "enable2", "enabl", "dispatch", "enable ", "x"}) {
        target.Check("{\"id\":8,\"method\":\"" + domain + "." + name + "\",\"params\":{}}", "", ErrorResponse({{-32601, "'" + domain + "." + name + "' was not found"}}, "8"));
    }
}

void TestLongArguments() {
    context = "long";
    Target target(ExportsOf("Runtime"));
    const std::string text(300000, 'e');
    for (const Command& command : Commands) {
        if (command.domain != "Runtime" || command.name != "evaluate") continue;
        expected = &command;
        const Trial trial = MakeTrial(command, 9, true, None, 0, "\"" + text + "\"", text);
        target.Check(trial.request, trial.arguments, SuccessResponse(command, 9));
    }
    const std::string name(100000, 'n');
    target.Check("{\"id\":8,\"method\":\"Runtime." + name + "\"}", "", ErrorResponse({{-32601, "'Runtime." + name + "' was not found"}}, "8"));
}

void TestPendingErrors() {
    context = "pending errors";
    Target target(ExportsOf("Runtime"));
    for (const Command& command : Commands) {
        if (command.domain != "Runtime" || command.name != "enable") continue;
        expected = &command;
        call.clear();
        _ZN9Inspector17BackendDispatcher19reportProtocolErrorENS0_15CommonErrorCodeERKN3WTF6StringE(target.session.backend, NKWebKit::InspectorAbi::ProtocolErrorCode::ServerError, Make("earlier"));
        const std::string request = "{\"id\":3,\"method\":\"Runtime.enable\"}";
        _ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE(target.session.backend, Make(request));
        RequireText(call, "called");
        const std::vector<std::string> messages = std::exchange(target.session.channel.messages, {});
        Require(messages.size() == 2);
        RequireText(messages[0], SuccessResponse(command, 3));
        RequireText(messages[1], ErrorResponse({{-32000, "earlier"}}, "3"));
    }
}

void TestObjects(const DomainExports& domain) {
    context = std::string(domain.name) + " objects";
    for (const Construct construct : {domain.constructComplete, domain.constructBase}) {
        if (!construct) continue;
        Session session;
        struct {
            DomainBackendDispatcher object;
            std::uint64_t guard;
        } storage{{}, 0x1122334455667788};
        construct(&storage.object, *session.backend, &handler);
        Require(storage.object.refCount == 1 && storage.object.backendDispatcher == session.backend && storage.object.agent == &handler && storage.guard == 0x1122334455667788);
        Require(session.backend->refCount == 2);
        RequireText(session.Dispatch("{\"id\":1,\"method\":\"" + std::string(domain.name) + ".none\"}"), ErrorResponse({{-32601, "'" + std::string(domain.name) + ".none' was not found"}}, "1"));
        Require(storage.object.refCount == 1);
        storage.object.vtable->completeDestructor(&storage.object);
        Require(session.backend->refCount == 1);
        RequireThrows<std::invalid_argument>([&] { construct(nullptr, *session.backend, &handler); });
    }
    for (const Delete destroy : {domain.destroyComplete, domain.destroyBase}) {
        Session session;
        DomainBackendDispatcher object{};
        domain.constructComplete(&object, *session.backend, &handler);
        destroy(&object);
        Require(session.backend->refCount == 1 && !object.backendDispatcher);
    }
    if (domain.destroy) {
        Session session;
        DomainBackendDispatcherRef dispatcher = Target::Make(domain, *session.backend);
        Require(dispatcher.ptr->vtable->deletingDestructor != nullptr);
        domain.destroy(std::exchange(dispatcher.ptr, nullptr));
        Require(session.backend->refCount == 1);
    }

    std::size_t commandCount = 0;
    for (const Command& command : Commands) commandCount += command.domain == domain.name;
    BackendDispatcherHandler constructed{};
    BackendDispatcherHandler copied{};
    if (domain.constructHandler) domain.constructHandler(&constructed);
    domain.copyHandler(&copied, handler);
    Require(!domain.constructHandler || constructed.vtable == copied.vtable);
    Require(!domain.constructHandler == (domain.name == "Timeline"));
    for (std::size_t i = 1; i < commandCount; ++i) Require(copied.vtable[i] == copied.vtable[0]);
    Require(copied.vtable[commandCount] != copied.vtable[0] && copied.vtable[commandCount + 1] != copied.vtable[0] && copied.vtable[commandCount] != copied.vtable[commandCount + 1]);
    Require(copied.vtable[-1] == nullptr && copied.vtable[-2] == nullptr);
    reinterpret_cast<DeleteHandler>(const_cast<void*>(copied.vtable[commandCount]))(&copied);
    RequireGuestFault([&] { reinterpret_cast<DeleteHandler>(const_cast<void*>(copied.vtable[commandCount + 1]))(&copied); });
    if (domain.destroyHandler) RequireGuestFault([&] { domain.destroyHandler(&copied); });
}

void TestDomains() {
    std::size_t commandCount = 0;
    for (const DomainExports& domain : Domains) {
        TestObjects(domain);
        TestNullHandler(domain);
        Target target(domain);
        for (const Command& command : Commands) {
            if (command.domain != domain.name) continue;
            ++commandCount;
            context = command.domain + "." + command.name;
            expected = &command;
            TestCalls(target, command);
            TestParameterErrors(target, command);
            TestEnumerations(target, command);
            TestCallbacks(target, command);
            TestInvalidResults(target, command);
        }
        context = std::string(domain.name) + " unknown";
        TestUnknownCommands(target, std::string(domain.name));
    }
    Require(commandCount == Commands.size() && commandCount == 218);
}

void TestProgramVersions() {
    const std::set<std::string_view> changedInWebKit616 = {"Animation", "CSS", "Console", "DOM", "DOMDebugger", "Debugger", "Network", "Page", "Runtime"};
    for (const std::uint32_t version : {0x05ffffffU, 0x06000000U, 0x08000000U, 0x08ffffffU, 0x09000000U, 0x13400000U}) {
        ProgramSdkVersion::Set(version);
        for (const DomainExports& domain : Domains) {
            context = std::string(domain.name) + " for SDK version " + std::to_string(version >> 24);
            const auto command = std::find_if(std::begin(Commands), std::end(Commands), [&](const Command& candidate) { return candidate.domain == domain.name; });
            expected = &*command;
            Target target(domain);
            if (version >= 0x06000000 && (version < 0x09000000 || !changedInWebKit616.contains(domain.name))) {
                TestCalls(target, *command);
                continue;
            }
            call.clear();
            const String request = Make(MakeTrial(*command, 1, true).request);
            RequireStop([&] { _ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE(target.session.backend, request); }, "_ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE");
            RequireText(call, "");
            RequireText(target.session.TakeMessage(), "<none>");
        }
    }
    ProgramSdkVersion::Set(0);
}

}  // namespace

int main() {
    ProgramSdkVersion::Set(0);
    RunTests({&TestDomains, &TestLongArguments, &TestPendingErrors, &TestProgramVersions});
    std::puts("Inspector protocol: all checks passed");
    return 0;
}
