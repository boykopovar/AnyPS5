#pragma once

#include "prx/libSceNKWebKit/src/InspectorProtocol.hpp"

namespace NKWebKit::InspectorAbi::Protocol {

constexpr Field Boolean(const char* name) { return {name, {}, FieldType::Boolean}; }
constexpr Field Integer(const char* name) { return {name, {}, FieldType::Integer}; }
constexpr Field Number(const char* name) { return {name, {}, FieldType::Number}; }
constexpr Field Text(const char* name) { return {name, {}, FieldType::String}; }
constexpr Field Object(const char* name) { return {name, {}, FieldType::Object}; }
constexpr Field List(const char* name) { return {name, {}, FieldType::Array}; }
constexpr Field Enum(const char* name, std::span<const EnumValue> values) { return {name, values, FieldType::Enum}; }

constexpr Field Optional(Field field) {
    field.isOptional = true;
    return field;
}

constexpr Command Async(Command command) {
    command.isAsync = true;
    return command;
}

inline constexpr Command AnimationCommands[] = {
    {"enable"},
    {"disable"},
    {"requestEffectTarget", {Text("animationId")}, {Integer("nodeId")}},
    {"resolveAnimation", {Text("animationId"), Optional(Text("objectGroup"))}, {Object("object")}},
    {"startTracking"},
    {"stopTracking"},
};

inline constexpr Command ApplicationCacheCommands[] = {
    {"getFramesWithManifests", {}, {List("frameIds")}},
    {"enable"},
    {"disable"},
    {"getManifestForFrame", {Text("frameId")}, {Text("manifestURL")}},
    {"getApplicationCacheForFrame", {Text("frameId")}, {Object("applicationCache")}},
};

inline constexpr Command AuditCommands[] = {
    {"setup", {Optional(Integer("contextId"))}},
    {"run", {Text("test"), Optional(Integer("contextId"))}, {Object("result"), Optional(Boolean("wasThrown"))}},
    {"teardown"},
};

inline constexpr Command BrowserCommands[] = {
    {"enable"},
    {"disable"},
};

inline constexpr EnumValue LayoutContextTypeChangedModes[] = {
    {"observed", 46},
    {"all", 47},
};

inline constexpr Command CSSCommands[] = {
    {"enable"},
    {"disable"},
    {"getMatchedStylesForNode",
     {Integer("nodeId"), Optional(Boolean("includePseudo")), Optional(Boolean("includeInherited"))},
     {Optional(List("matchedCSSRules")), Optional(List("pseudoElements")), Optional(List("inherited"))}},
    {"getInlineStylesForNode", {Integer("nodeId")}, {Optional(Object("inlineStyle")), Optional(Object("attributesStyle"))}},
    {"getComputedStyleForNode", {Integer("nodeId")}, {List("computedStyle")}},
    {"getFontDataForNode", {Integer("nodeId")}, {Object("primaryFont")}},
    {"getAllStyleSheets", {}, {List("headers")}},
    {"getStyleSheet", {Text("styleSheetId")}, {Object("styleSheet")}},
    {"getStyleSheetText", {Text("styleSheetId")}, {Text("text")}},
    {"setStyleSheetText", {Text("styleSheetId"), Text("text")}},
    {"setStyleText", {Object("styleId"), Text("text")}, {Object("style")}},
    {"setRuleSelector", {Object("ruleId"), Text("selector")}, {Object("rule")}},
    {"createStyleSheet", {Text("frameId")}, {Text("styleSheetId")}},
    {"addRule", {Text("styleSheetId"), Text("selector")}, {Object("rule")}},
    {"getSupportedCSSProperties", {}, {List("cssProperties")}},
    {"getSupportedSystemFontFamilyNames", {}, {List("fontFamilyNames")}},
    {"forcePseudoState", {Integer("nodeId"), List("forcedPseudoClasses")}},
    {"setLayoutContextTypeChangedMode", {Enum("mode", LayoutContextTypeChangedModes)}},
};

inline constexpr Command CanvasCommands[] = {
    {"enable"},
    {"disable"},
    {"requestNode", {Text("canvasId")}, {Integer("nodeId")}},
    {"requestContent", {Text("canvasId")}, {Text("content")}},
    {"requestClientNodes", {Text("canvasId")}, {List("clientNodeIds")}},
    {"resolveContext", {Text("canvasId"), Optional(Text("objectGroup"))}, {Object("object")}},
    {"setRecordingAutoCaptureFrameCount", {Integer("count")}},
    {"startRecording", {Text("canvasId"), Optional(Integer("frameCount")), Optional(Integer("memoryLimit"))}},
    {"stopRecording", {Text("canvasId")}},
};

inline constexpr EnumValue ChannelSources[] = {
    {"xml", 58},
    {"javascript", 59},
    {"network", 60},
    {"console-api", 61},
    {"storage", 62},
    {"appcache", 63},
    {"rendering", 64},
    {"css", 65},
    {"security", 66},
    {"content-blocker", 67},
    {"media", 68},
    {"mediasource", 69},
    {"webrtc", 70},
    {"itp-debug", 71},
    {"private-click-measurement", 72},
    {"payment-request", 73},
    {"other", 74},
};

inline constexpr EnumValue ChannelLevels[] = {
    {"off", 75},
    {"basic", 76},
    {"verbose", 77},
};

inline constexpr Command ConsoleCommands[] = {
    {"enable"},
    {"disable"},
    {"clearMessages"},
    {"getLoggingChannels", {}, {List("channels")}},
    {"setLoggingChannelLevel", {Enum("source", ChannelSources), Enum("level", ChannelLevels)}},
};

inline constexpr Command DOMCommands[] = {
    {"getDocument", {}, {Object("root")}},
    {"requestChildNodes", {Integer("nodeId"), Optional(Integer("depth"))}},
    {"querySelector", {Integer("nodeId"), Text("selector")}, {Integer("nodeId")}},
    {"querySelectorAll", {Integer("nodeId"), Text("selector")}, {List("nodeIds")}},
    {"setNodeName", {Integer("nodeId"), Text("name")}, {Integer("nodeId")}},
    {"setNodeValue", {Integer("nodeId"), Text("value")}},
    {"removeNode", {Integer("nodeId")}},
    {"setAttributeValue", {Integer("nodeId"), Text("name"), Text("value")}},
    {"setAttributesAsText", {Integer("nodeId"), Text("text"), Optional(Text("name"))}},
    {"removeAttribute", {Integer("nodeId"), Text("name")}},
    {"getSupportedEventNames", {}, {List("eventNames")}},
    {"getEventListenersForNode", {Integer("nodeId")}, {List("listeners")}},
    {"setEventListenerDisabled", {Integer("eventListenerId"), Boolean("disabled")}},
    {"setBreakpointForEventListener", {Integer("eventListenerId"), Optional(Object("options"))}},
    {"removeBreakpointForEventListener", {Integer("eventListenerId")}},
    {"getAccessibilityPropertiesForNode", {Integer("nodeId")}, {Object("properties")}},
    {"getOuterHTML", {Integer("nodeId")}, {Text("outerHTML")}},
    {"setOuterHTML", {Integer("nodeId"), Text("outerHTML")}},
    {"insertAdjacentHTML", {Integer("nodeId"), Text("position"), Text("html")}},
    {"performSearch", {Text("query"), Optional(List("nodeIds")), Optional(Boolean("caseSensitive"))}, {Text("searchId"), Integer("resultCount")}},
    {"getSearchResults", {Text("searchId"), Integer("fromIndex"), Integer("toIndex")}, {List("nodeIds")}},
    {"discardSearchResults", {Text("searchId")}},
    {"requestNode", {Text("objectId")}, {Integer("nodeId")}},
    {"setInspectModeEnabled", {Boolean("enabled"), Optional(Object("highlightConfig")), Optional(Boolean("showRulers"))}},
    {"highlightRect",
     {Integer("x"), Integer("y"), Integer("width"), Integer("height"), Optional(Object("color")), Optional(Object("outlineColor")),
      Optional(Boolean("usePageCoordinates"))}},
    {"highlightQuad", {List("quad"), Optional(Object("color")), Optional(Object("outlineColor")), Optional(Boolean("usePageCoordinates"))}},
    {"highlightSelector", {Object("highlightConfig"), Text("selectorString"), Optional(Text("frameId"))}},
    {"highlightNode", {Object("highlightConfig"), Optional(Integer("nodeId")), Optional(Text("objectId"))}},
    {"highlightNodeList", {List("nodeIds"), Object("highlightConfig")}},
    {"hideHighlight"},
    {"highlightFrame", {Text("frameId"), Optional(Object("contentColor")), Optional(Object("contentOutlineColor"))}},
    {"showGridOverlay",
     {Integer("nodeId"), Object("gridColor"), Optional(Boolean("showLineNames")), Optional(Boolean("showLineNumbers")),
      Optional(Boolean("showExtendedGridLines")), Optional(Boolean("showTrackSizes")), Optional(Boolean("showAreaNames"))}},
    {"hideGridOverlay", {Optional(Integer("nodeId"))}},
    {"pushNodeByPathToFrontend", {Text("path")}, {Integer("nodeId")}},
    {"resolveNode", {Integer("nodeId"), Optional(Text("objectGroup"))}, {Object("object")}},
    {"getAttributes", {Integer("nodeId")}, {List("attributes")}},
    {"moveTo", {Integer("nodeId"), Integer("targetNodeId"), Optional(Integer("insertBeforeNodeId"))}, {Integer("nodeId")}},
    {"undo"},
    {"redo"},
    {"markUndoableState"},
    {"focus", {Integer("nodeId")}},
    {"setInspectedNode", {Integer("nodeId")}},
    {"setAllowEditingUserAgentShadowTrees", {Boolean("allow")}},
};

inline constexpr EnumValue DOMBreakpointTypes[] = {
    {"subtree-modified", 117},
    {"attribute-modified", 118},
    {"node-removed", 119},
};

inline constexpr EnumValue EventBreakpointTypes[] = {
    {"animation-frame", 120},
    {"interval", 121},
    {"listener", 122},
    {"timeout", 123},
};

inline constexpr Command DOMDebuggerCommands[] = {
    {"setDOMBreakpoint", {Integer("nodeId"), Enum("type", DOMBreakpointTypes), Optional(Object("options"))}},
    {"removeDOMBreakpoint", {Integer("nodeId"), Enum("type", DOMBreakpointTypes)}},
    {"setEventBreakpoint", {Enum("breakpointType", EventBreakpointTypes), Optional(Text("eventName")), Optional(Object("options"))}},
    {"removeEventBreakpoint", {Enum("breakpointType", EventBreakpointTypes), Optional(Text("eventName"))}},
    {"setURLBreakpoint", {Text("url"), Optional(Boolean("isRegex")), Optional(Object("options"))}},
    {"removeURLBreakpoint", {Text("url"), Optional(Boolean("isRegex"))}},
};

inline constexpr Command DOMStorageCommands[] = {
    {"enable"},
    {"disable"},
    {"getDOMStorageItems", {Object("storageId")}, {List("entries")}},
    {"setDOMStorageItem", {Object("storageId"), Text("key"), Text("value")}},
    {"removeDOMStorageItem", {Object("storageId"), Text("key")}},
    {"clearDOMStorageItems", {Object("storageId")}},
};

inline constexpr Command DatabaseCommands[] = {
    {"enable"},
    {"disable"},
    {"getDatabaseTableNames", {Text("databaseId")}, {List("tableNames")}},
    Async(Command{"executeSQL", {Text("databaseId"), Text("query")}}),
};

inline constexpr Command DebuggerCommands[] = {
    {"enable"},
    {"disable"},
    {"setAsyncStackTraceDepth", {Integer("depth")}},
    {"setBreakpointsActive", {Boolean("active")}},
    {"setBreakpointByUrl",
     {Integer("lineNumber"), Optional(Text("url")), Optional(Text("urlRegex")), Optional(Integer("columnNumber")), Optional(Object("options"))},
     {Text("breakpointId"), List("locations")}},
    {"setBreakpoint", {Object("location"), Optional(Object("options"))}, {Text("breakpointId"), Object("actualLocation")}},
    {"removeBreakpoint", {Text("breakpointId")}},
    {"continueUntilNextRunLoop"},
    {"continueToLocation", {Object("location")}},
    {"stepNext"},
    {"stepOver"},
    {"stepInto"},
    {"stepOut"},
    {"pause"},
    {"resume"},
    {"searchInContent", {Text("scriptId"), Text("query"), Optional(Boolean("caseSensitive")), Optional(Boolean("isRegex"))}, {List("result")}},
    {"getScriptSource", {Text("scriptId")}, {Text("scriptSource")}},
    {"getFunctionDetails", {Text("functionId")}, {Object("details")}},
    {"setPauseOnDebuggerStatements", {Boolean("enabled"), Optional(Object("options"))}},
    {"setPauseOnExceptions", {Text("state"), Optional(Object("options"))}},
    {"setPauseOnAssertions", {Boolean("enabled"), Optional(Object("options"))}},
    {"setPauseOnMicrotasks", {Boolean("enabled"), Optional(Object("options"))}},
    {"setPauseForInternalScripts", {Boolean("shouldPause")}},
    {"evaluateOnCallFrame",
     {Text("callFrameId"), Text("expression"), Optional(Text("objectGroup")), Optional(Boolean("includeCommandLineAPI")),
      Optional(Boolean("doNotPauseOnExceptionsAndMuteConsole")), Optional(Boolean("returnByValue")), Optional(Boolean("generatePreview")),
      Optional(Boolean("saveResult")), Optional(Boolean("emulateUserGesture"))},
     {Object("result"), Optional(Boolean("wasThrown")), Optional(Integer("savedResultIndex"))}},
    {"setShouldBlackboxURL", {Text("url"), Boolean("shouldBlackbox"), Optional(Boolean("caseSensitive")), Optional(Boolean("isRegex"))}},
};

inline constexpr Command HeapCommands[] = {
    {"enable"},
    {"disable"},
    {"gc"},
    {"snapshot", {}, {Number("timestamp"), Text("snapshotData")}},
    {"startTracking"},
    {"stopTracking"},
    {"getPreview", {Integer("heapObjectId")}, {Optional(Text("string")), Optional(Object("functionDetails")), Optional(Object("preview"))}},
    {"getRemoteObject", {Integer("heapObjectId"), Optional(Text("objectGroup"))}, {Object("result")}},
};

inline constexpr Command InspectorCommands[] = {
    {"enable"},
    {"disable"},
    {"initialized"},
};

inline constexpr Command LayerTreeCommands[] = {
    {"enable"},
    {"disable"},
    {"layersForNode", {Integer("nodeId")}, {List("layers")}},
    {"reasonsForCompositingLayer", {Text("layerId")}, {Object("compositingReasons")}},
};

inline constexpr EnumValue NetworkStages[] = {
    {"request", 164},
    {"response", 165},
};

inline constexpr EnumValue ResourceErrorTypes[] = {
    {"General", 166},
    {"AccessControl", 167},
    {"Cancellation", 168},
    {"Timeout", 169},
};

inline constexpr Command NetworkCommands[] = {
    {"enable"},
    {"disable"},
    {"setExtraHTTPHeaders", {Object("headers")}},
    {"getResponseBody", {Text("requestId")}, {Text("body"), Boolean("base64Encoded")}},
    {"setResourceCachingDisabled", {Boolean("disabled")}},
    Async(Command{"loadResource", {Text("frameId"), Text("url")}}),
    {"getSerializedCertificate", {Text("requestId")}, {Text("serializedCertificate")}},
    {"resolveWebSocket", {Text("requestId"), Optional(Text("objectGroup"))}, {Object("object")}},
    {"setInterceptionEnabled", {Boolean("enabled")}},
    {"addInterception", {Text("url"), Enum("stage", NetworkStages), Optional(Boolean("caseSensitive")), Optional(Boolean("isRegex"))}},
    {"removeInterception", {Text("url"), Enum("stage", NetworkStages), Optional(Boolean("caseSensitive")), Optional(Boolean("isRegex"))}},
    {"interceptContinue", {Text("requestId"), Enum("stage", NetworkStages)}},
    {"interceptWithRequest",
     {Text("requestId"), Optional(Text("url")), Optional(Text("method")), Optional(Object("headers")), Optional(Text("postData"))}},
    {"interceptWithResponse",
     {Text("requestId"), Text("content"), Boolean("base64Encoded"), Optional(Text("mimeType")), Optional(Integer("status")), Optional(Text("statusText")),
      Optional(Object("headers"))}},
    {"interceptRequestWithResponse",
     {Text("requestId"), Text("content"), Boolean("base64Encoded"), Text("mimeType"), Integer("status"), Text("statusText"), Object("headers")}},
    {"interceptRequestWithError", {Text("requestId"), Enum("errorType", ResourceErrorTypes)}},
};

inline constexpr EnumValue PageSettings[] = {
    {"PrivateClickMeasurementDebugModeEnabled", 170},
    {"AuthorAndUserStylesEnabled", 171},
    {"ICECandidateFilteringEnabled", 172},
    {"ITPDebugModeEnabled", 173},
    {"ImagesEnabled", 174},
    {"MediaCaptureRequiresSecureConnection", 175},
    {"MockCaptureDevicesEnabled", 176},
    {"NeedsSiteSpecificQuirks", 177},
    {"ScriptEnabled", 178},
    {"ShowDebugBorders", 179},
    {"ShowRepaintCounter", 180},
    {"WebRTCEncryptionEnabled", 181},
    {"WebSecurityEnabled", 182},
};

inline constexpr EnumValue CoordinateSystems[] = {
    {"Viewport", 183},
    {"Page", 184},
};

inline constexpr Command PageCommands[] = {
    {"enable"},
    {"disable"},
    {"reload", {Optional(Boolean("ignoreCache")), Optional(Boolean("revalidateAllResources"))}},
    {"navigate", {Text("url")}},
    {"overrideUserAgent", {Optional(Text("value"))}},
    {"overrideSetting", {Enum("setting", PageSettings), Optional(Boolean("value"))}},
    {"getCookies", {}, {List("cookies")}},
    {"setCookie", {Object("cookie")}},
    {"deleteCookie", {Text("cookieName"), Text("url")}},
    {"getResourceTree", {}, {Object("frameTree")}},
    {"getResourceContent", {Text("frameId"), Text("url")}, {Text("content"), Boolean("base64Encoded")}},
    {"setBootstrapScript", {Optional(Text("source"))}},
    {"searchInResource",
     {Text("frameId"), Text("url"), Text("query"), Optional(Boolean("caseSensitive")), Optional(Boolean("isRegex")), Optional(Text("requestId"))},
     {List("result")}},
    {"searchInResources", {Text("text"), Optional(Boolean("caseSensitive")), Optional(Boolean("isRegex"))}, {List("result")}},
    {"setShowRulers", {Boolean("result")}},
    {"setShowPaintRects", {Boolean("result")}},
    {"setEmulatedMedia", {Text("media")}},
    {"snapshotNode", {Integer("nodeId")}, {Text("dataURL")}},
    {"snapshotRect",
     {Integer("x"), Integer("y"), Integer("width"), Integer("height"), Enum("coordinateSystem", CoordinateSystems)},
     {Text("dataURL")}},
    {"setScreenSizeOverride", {Optional(Integer("width")), Optional(Integer("height"))}},
};

inline constexpr EnumValue SyntaxErrorTypes[] = {
    {"none", 9},
    {"irrecoverable", 213},
    {"unterminated-literal", 214},
    {"recoverable", 215},
};

inline constexpr Command RuntimeCommands[] = {
    {"parse", {Text("source")}, {Enum("result", SyntaxErrorTypes), Optional(Text("message")), Optional(Object("range"))}},
    {"evaluate",
     {Text("expression"), Optional(Text("objectGroup")), Optional(Boolean("includeCommandLineAPI")),
      Optional(Boolean("doNotPauseOnExceptionsAndMuteConsole")), Optional(Integer("contextId")), Optional(Boolean("returnByValue")),
      Optional(Boolean("generatePreview")), Optional(Boolean("saveResult")), Optional(Boolean("emulateUserGesture"))},
     {Object("result"), Optional(Boolean("wasThrown")), Optional(Integer("savedResultIndex"))}},
    Async(Command{"awaitPromise",
                  {Text("promiseObjectId"), Optional(Boolean("returnByValue")), Optional(Boolean("generatePreview")), Optional(Boolean("saveResult"))}}),
    {"callFunctionOn",
     {Text("objectId"), Text("functionDeclaration"), Optional(List("arguments")), Optional(Boolean("doNotPauseOnExceptionsAndMuteConsole")),
      Optional(Boolean("returnByValue")), Optional(Boolean("generatePreview")), Optional(Boolean("emulateUserGesture"))},
     {Object("result"), Optional(Boolean("wasThrown"))}},
    {"getPreview", {Text("objectId")}, {Object("preview")}},
    {"getProperties",
     {Text("objectId"), Optional(Boolean("ownProperties")), Optional(Integer("fetchStart")), Optional(Integer("fetchCount")),
      Optional(Boolean("generatePreview"))},
     {List("properties"), Optional(List("internalProperties"))}},
    {"getDisplayableProperties",
     {Text("objectId"), Optional(Integer("fetchStart")), Optional(Integer("fetchCount")), Optional(Boolean("generatePreview"))},
     {List("properties"), Optional(List("internalProperties"))}},
    {"getCollectionEntries",
     {Text("objectId"), Optional(Text("objectGroup")), Optional(Integer("fetchStart")), Optional(Integer("fetchCount"))},
     {List("entries")}},
    {"saveResult", {Object("value"), Optional(Integer("contextId"))}, {Optional(Integer("savedResultIndex"))}},
    {"setSavedResultAlias", {Optional(Text("alias"))}},
    {"releaseObject", {Text("objectId")}},
    {"releaseObjectGroup", {Text("objectGroup")}},
    {"enable"},
    {"disable"},
    {"getRuntimeTypesForVariablesAtOffsets", {List("locations")}, {List("types")}},
    {"enableTypeProfiler"},
    {"disableTypeProfiler"},
    {"enableControlFlowProfiler"},
    {"disableControlFlowProfiler"},
    {"getBasicBlocks", {Text("sourceID")}, {List("basicBlocks")}},
};

inline constexpr Command ScriptProfilerCommands[] = {
    {"startTracking", {Optional(Boolean("includeSamples"))}},
    {"stopTracking"},
};

inline constexpr Command TargetCommands[] = {
    {"setPauseOnStart", {Boolean("pauseOnStart")}},
    {"resume", {Text("targetId")}},
    {"sendMessageToTarget", {Text("targetId"), Text("message")}},
};

inline constexpr Command TimelineCommands[] = {
    {"enable"},
    {"disable"},
    {"start", {Optional(Integer("maxCallStackDepth"))}},
    {"stop"},
    {"setAutoCaptureEnabled", {Boolean("enabled")}},
    {"setInstruments", {List("instruments")}},
};

inline constexpr Command WorkerCommands[] = {
    {"enable"},
    {"disable"},
    {"initialized", {Text("workerId")}},
    {"sendMessageToWorker", {Text("workerId"), Text("message")}},
};

inline constexpr Domain Animation{"Animation", AnimationCommands, true};
inline constexpr Domain ApplicationCache{"ApplicationCache", ApplicationCacheCommands};
inline constexpr Domain Audit{"Audit", AuditCommands};
inline constexpr Domain Browser{"Browser", BrowserCommands};
inline constexpr Domain CSS{"CSS", CSSCommands, true};
inline constexpr Domain Canvas{"Canvas", CanvasCommands};
inline constexpr Domain Console{"Console", ConsoleCommands, true};
inline constexpr Domain DOM{"DOM", DOMCommands, true};
inline constexpr Domain DOMDebugger{"DOMDebugger", DOMDebuggerCommands, true};
inline constexpr Domain DOMStorage{"DOMStorage", DOMStorageCommands};
inline constexpr Domain Database{"Database", DatabaseCommands};
inline constexpr Domain Debugger{"Debugger", DebuggerCommands, true};
inline constexpr Domain Heap{"Heap", HeapCommands};
inline constexpr Domain Inspector{"Inspector", InspectorCommands};
inline constexpr Domain LayerTree{"LayerTree", LayerTreeCommands};
inline constexpr Domain Network{"Network", NetworkCommands, true};
inline constexpr Domain Page{"Page", PageCommands, true};
inline constexpr Domain Runtime{"Runtime", RuntimeCommands, true};
inline constexpr Domain ScriptProfiler{"ScriptProfiler", ScriptProfilerCommands};
inline constexpr Domain Target{"Target", TargetCommands};
inline constexpr Domain Timeline{"Timeline", TimelineCommands};
inline constexpr Domain Worker{"Worker", WorkerCommands};

}  // namespace NKWebKit::InspectorAbi::Protocol
