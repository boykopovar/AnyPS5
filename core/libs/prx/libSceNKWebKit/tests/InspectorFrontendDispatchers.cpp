#include "InspectorTestSupport.hpp"
#include "GuestPages.hpp"

#include "prx/libSceJsc/include/Api.hpp"
#include "prx/libSceNKWebKit/include/FieldSettersExports.hpp"

#include "prx/libSceNKWebKit/include/InspectorFrontendDispatcherExports.hpp"

#include <limits>

using namespace InspectorTest;

namespace {

using NKWebKit::InspectorAbi::CustomElementState;
using NKWebKit::InspectorAbi::FrontendDispatcher;
using NKWebKit::InspectorAbi::RecordingInitiator;

void TestEveryEvent() {
    Session session;
    const FrontendDispatcher dispatcher{session.router};
    _ZN9Inspector27AnimationFrontendDispatcher13targetChangedERKN3WTF6StringE(&dispatcher, Make("animationId 1"));
    RequireText(session.TakeMessage(), "{\"method\":\"Animation.targetChanged\",\"params\":{\"animationId\":\"animationId 1\"}}");
    _ZN9Inspector27AnimationFrontendDispatcher13trackingStartEd(&dispatcher, 2.5);
    RequireText(session.TakeMessage(), "{\"method\":\"Animation.trackingStart\",\"params\":{\"timestamp\":2.5}}");
    _ZN9Inspector27AnimationFrontendDispatcher16trackingCompleteEd(&dispatcher, 3.5);
    RequireText(session.TakeMessage(), "{\"method\":\"Animation.trackingComplete\",\"params\":{\"timestamp\":3.5}}");
    _ZN9Inspector27AnimationFrontendDispatcher18animationDestroyedERKN3WTF6StringE(&dispatcher, Make("animationId 4"));
    RequireText(session.TakeMessage(), "{\"method\":\"Animation.animationDestroyed\",\"params\":{\"animationId\":\"animationId 4\"}}");
    _ZN9Inspector34ApplicationCacheFrontendDispatcher19networkStateUpdatedEb(&dispatcher, true);
    RequireText(session.TakeMessage(), "{\"method\":\"ApplicationCache.networkStateUpdated\",\"params\":{\"isNowOnline\":true}}");
    _ZN9Inspector34ApplicationCacheFrontendDispatcher29applicationCacheStatusUpdatedERKN3WTF6StringES4_i(&dispatcher, Make("frameId 6"), Make("manifestURL 7"), 8);
    RequireText(session.TakeMessage(), "{\"method\":\"ApplicationCache.applicationCacheStatusUpdated\",\"params\":{\"frameId\":\"frameId 6\",\"manifestURL\":\"manifestURL 7\",\"status\":8}}");
    _ZN9Inspector21CSSFrontendDispatcher17styleSheetChangedERKN3WTF6StringE(&dispatcher, Make("styleSheetId 9"));
    RequireText(session.TakeMessage(), "{\"method\":\"CSS.styleSheetChanged\",\"params\":{\"styleSheetId\":\"styleSheetId 9\"}}");
    _ZN9Inspector21CSSFrontendDispatcher17styleSheetRemovedERKN3WTF6StringE(&dispatcher, Make("styleSheetId 10"));
    RequireText(session.TakeMessage(), "{\"method\":\"CSS.styleSheetRemoved\",\"params\":{\"styleSheetId\":\"styleSheetId 10\"}}");
    _ZN9Inspector21CSSFrontendDispatcher23mediaQueryResultChangedEv(&dispatcher);
    RequireText(session.TakeMessage(), "{\"method\":\"CSS.mediaQueryResultChanged\"}");
    _ZN9Inspector24CanvasFrontendDispatcher13canvasRemovedERKN3WTF6StringE(&dispatcher, Make("canvasId 11"));
    RequireText(session.TakeMessage(), "{\"method\":\"Canvas.canvasRemoved\",\"params\":{\"canvasId\":\"canvasId 11\"}}");
    _ZN9Inspector24CanvasFrontendDispatcher16extensionEnabledERKN3WTF6StringES4_(&dispatcher, Make("canvasId 12"), Make("extension 13"));
    RequireText(session.TakeMessage(), "{\"method\":\"Canvas.extensionEnabled\",\"params\":{\"canvasId\":\"canvasId 12\",\"extension\":\"extension 13\"}}");
    _ZN9Inspector24CanvasFrontendDispatcher16recordingStartedERKN3WTF6StringENS_8Protocol9Recording9InitiatorE(&dispatcher, Make("canvasId 14"), RecordingInitiator::AutoCapture);
    RequireText(session.TakeMessage(), "{\"method\":\"Canvas.recordingStarted\",\"params\":{\"canvasId\":\"canvasId 14\",\"initiator\":\"auto-capture\"}}");
    _ZN9Inspector24CanvasFrontendDispatcher18clientNodesChangedERKN3WTF6StringE(&dispatcher, Make("canvasId 16"));
    RequireText(session.TakeMessage(), "{\"method\":\"Canvas.clientNodesChanged\",\"params\":{\"canvasId\":\"canvasId 16\"}}");
    _ZN9Inspector24CanvasFrontendDispatcher19canvasMemoryChangedERKN3WTF6StringEd(&dispatcher, Make("canvasId 17"), 18.5);
    RequireText(session.TakeMessage(), "{\"method\":\"Canvas.canvasMemoryChanged\",\"params\":{\"canvasId\":\"canvasId 17\",\"memoryCost\":18.5}}");
    _ZN9Inspector21DOMFrontendDispatcher15documentUpdatedEv(&dispatcher);
    RequireText(session.TakeMessage(), "{\"method\":\"DOM.documentUpdated\"}");
    _ZN9Inspector21DOMFrontendDispatcher16attributeRemovedEiRKN3WTF6StringE(&dispatcher, -19, Make("name 20"));
    RequireText(session.TakeMessage(), "{\"method\":\"DOM.attributeRemoved\",\"params\":{\"nodeId\":-19,\"name\":\"name 20\"}}");
    _ZN9Inspector21DOMFrontendDispatcher16childNodeRemovedEii(&dispatcher, -21, 22);
    RequireText(session.TakeMessage(), "{\"method\":\"DOM.childNodeRemoved\",\"params\":{\"parentNodeId\":-21,\"nodeId\":22}}");
    _ZN9Inspector21DOMFrontendDispatcher16shadowRootPoppedEii(&dispatcher, -23, 24);
    RequireText(session.TakeMessage(), "{\"method\":\"DOM.shadowRootPopped\",\"params\":{\"hostId\":-23,\"rootId\":24}}");
    _ZN9Inspector21DOMFrontendDispatcher17attributeModifiedEiRKN3WTF6StringES4_(&dispatcher, -25, Make("name 26"), Make("value 27"));
    RequireText(session.TakeMessage(), "{\"method\":\"DOM.attributeModified\",\"params\":{\"nodeId\":-25,\"name\":\"name 26\",\"value\":\"value 27\"}}");
    _ZN9Inspector21DOMFrontendDispatcher19didAddEventListenerEi(&dispatcher, 28);
    RequireText(session.TakeMessage(), "{\"method\":\"DOM.didAddEventListener\",\"params\":{\"nodeId\":28}}");
    _ZN9Inspector21DOMFrontendDispatcher20pseudoElementRemovedEii(&dispatcher, -29, 30);
    RequireText(session.TakeMessage(), "{\"method\":\"DOM.pseudoElementRemoved\",\"params\":{\"parentId\":-29,\"pseudoElementId\":30}}");
    _ZN9Inspector21DOMFrontendDispatcher21characterDataModifiedEiRKN3WTF6StringE(&dispatcher, -31, Make("characterData 32"));
    RequireText(session.TakeMessage(), "{\"method\":\"DOM.characterDataModified\",\"params\":{\"nodeId\":-31,\"characterData\":\"characterData 32\"}}");
    _ZN9Inspector21DOMFrontendDispatcher21childNodeCountUpdatedEii(&dispatcher, -33, 34);
    RequireText(session.TakeMessage(), "{\"method\":\"DOM.childNodeCountUpdated\",\"params\":{\"nodeId\":-33,\"childNodeCount\":34}}");
    _ZN9Inspector21DOMFrontendDispatcher23willRemoveEventListenerEi(&dispatcher, -35);
    RequireText(session.TakeMessage(), "{\"method\":\"DOM.willRemoveEventListener\",\"params\":{\"nodeId\":-35}}");
    _ZN9Inspector21DOMFrontendDispatcher25customElementStateChangedEiNS_8Protocol3DOM18CustomElementStateE(&dispatcher, 36, CustomElementState::Failed);
    RequireText(session.TakeMessage(), "{\"method\":\"DOM.customElementStateChanged\",\"params\":{\"nodeId\":36,\"customElementState\":\"failed\"}}");
    _ZN9Inspector21DOMFrontendDispatcher34powerEfficientPlaybackStateChangedEidb(&dispatcher, 38, 39.5, false);
    RequireText(session.TakeMessage(), "{\"method\":\"DOM.powerEfficientPlaybackStateChanged\",\"params\":{\"nodeId\":38,\"timestamp\":39.5,\"isPowerEfficient\":false}}");
    _ZN9Inspector21DOMFrontendDispatcher7inspectEi(&dispatcher, -41);
    RequireText(session.TakeMessage(), "{\"method\":\"DOM.inspect\",\"params\":{\"nodeId\":-41}}");
    _ZN9Inspector26DebuggerFrontendDispatcher19globalObjectClearedEv(&dispatcher);
    RequireText(session.TakeMessage(), "{\"method\":\"Debugger.globalObjectCleared\"}");
    _ZN9Inspector26DebuggerFrontendDispatcher19scriptFailedToParseERKN3WTF6StringES4_iiS4_(&dispatcher, Make("url 42"), Make("scriptSource 43"), 44, -45, Make("errorMessage 46"));
    RequireText(session.TakeMessage(), "{\"method\":\"Debugger.scriptFailedToParse\",\"params\":{\"url\":\"url 42\",\"scriptSource\":\"scriptSource 43\",\"startLine\":44,\"errorLine\":-45,\"errorMessage\":\"errorMessage 46\"}}");
    _ZN9Inspector26DebuggerFrontendDispatcher25playBreakpointActionSoundEi(&dispatcher, -47);
    RequireText(session.TakeMessage(), "{\"method\":\"Debugger.playBreakpointActionSound\",\"params\":{\"breakpointActionId\":-47}}");
    _ZN9Inspector26DebuggerFrontendDispatcher7resumedEv(&dispatcher);
    RequireText(session.TakeMessage(), "{\"method\":\"Debugger.resumed\"}");
    _ZN9Inspector22HeapFrontendDispatcher13trackingStartEdRKN3WTF6StringE(&dispatcher, 48.5, Make("snapshotData 49"));
    RequireText(session.TakeMessage(), "{\"method\":\"Heap.trackingStart\",\"params\":{\"timestamp\":48.5,\"snapshotData\":\"snapshotData 49\"}}");
    _ZN9Inspector22HeapFrontendDispatcher16trackingCompleteEdRKN3WTF6StringE(&dispatcher, 50.5, Make("snapshotData 51"));
    RequireText(session.TakeMessage(), "{\"method\":\"Heap.trackingComplete\",\"params\":{\"timestamp\":50.5,\"snapshotData\":\"snapshotData 51\"}}");
    _ZN9Inspector27InspectorFrontendDispatcher25evaluateForTestInFrontendERKN3WTF6StringE(&dispatcher, Make("script 52"));
    RequireText(session.TakeMessage(), "{\"method\":\"Inspector.evaluateForTestInFrontend\",\"params\":{\"script\":\"script 52\"}}");
    _ZN9Inspector27LayerTreeFrontendDispatcher18layerTreeDidChangeEv(&dispatcher);
    RequireText(session.TakeMessage(), "{\"method\":\"LayerTree.layerTreeDidChange\"}");
    _ZN9Inspector25NetworkFrontendDispatcher12dataReceivedERKN3WTF6StringEdii(&dispatcher, Make("requestId 53"), 54.5, -55, 56);
    RequireText(session.TakeMessage(), "{\"method\":\"Network.dataReceived\",\"params\":{\"requestId\":\"requestId 53\",\"timestamp\":54.5,\"dataLength\":-55,\"encodedDataLength\":56}}");
    _ZN9Inspector25NetworkFrontendDispatcher15webSocketClosedERKN3WTF6StringEd(&dispatcher, Make("requestId 57"), 58.5);
    RequireText(session.TakeMessage(), "{\"method\":\"Network.webSocketClosed\",\"params\":{\"requestId\":\"requestId 57\",\"timestamp\":58.5}}");
    _ZN9Inspector25NetworkFrontendDispatcher16webSocketCreatedERKN3WTF6StringES4_(&dispatcher, Make("requestId 59"), Make("url 60"));
    RequireText(session.TakeMessage(), "{\"method\":\"Network.webSocketCreated\",\"params\":{\"requestId\":\"requestId 59\",\"url\":\"url 60\"}}");
    _ZN9Inspector25NetworkFrontendDispatcher19webSocketFrameErrorERKN3WTF6StringEdS4_(&dispatcher, Make("requestId 61"), 62.5, Make("errorMessage 63"));
    RequireText(session.TakeMessage(), "{\"method\":\"Network.webSocketFrameError\",\"params\":{\"requestId\":\"requestId 61\",\"timestamp\":62.5,\"errorMessage\":\"errorMessage 63\"}}");
    _ZN9Inspector22PageFrontendDispatcher13frameDetachedERKN3WTF6StringE(&dispatcher, Make("frameId 64"));
    RequireText(session.TakeMessage(), "{\"method\":\"Page.frameDetached\",\"params\":{\"frameId\":\"frameId 64\"}}");
    _ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd(&dispatcher, 65.5);
    RequireText(session.TakeMessage(), "{\"method\":\"Page.loadEventFired\",\"params\":{\"timestamp\":65.5}}");
    _ZN9Inspector22PageFrontendDispatcher19frameStartedLoadingERKN3WTF6StringE(&dispatcher, Make("frameId 66"));
    RequireText(session.TakeMessage(), "{\"method\":\"Page.frameStartedLoading\",\"params\":{\"frameId\":\"frameId 66\"}}");
    _ZN9Inspector22PageFrontendDispatcher19frameStoppedLoadingERKN3WTF6StringE(&dispatcher, Make("frameId 67"));
    RequireText(session.TakeMessage(), "{\"method\":\"Page.frameStoppedLoading\",\"params\":{\"frameId\":\"frameId 67\"}}");
    _ZN9Inspector22PageFrontendDispatcher20domContentEventFiredEd(&dispatcher, 68.5);
    RequireText(session.TakeMessage(), "{\"method\":\"Page.domContentEventFired\",\"params\":{\"timestamp\":68.5}}");
    _ZN9Inspector22PageFrontendDispatcher24frameScheduledNavigationERKN3WTF6StringEd(&dispatcher, Make("frameId 69"), 70.5);
    RequireText(session.TakeMessage(), "{\"method\":\"Page.frameScheduledNavigation\",\"params\":{\"frameId\":\"frameId 69\",\"delay\":70.5}}");
    _ZN9Inspector32ScriptProfilerFrontendDispatcher13trackingStartEd(&dispatcher, 71.5);
    RequireText(session.TakeMessage(), "{\"method\":\"ScriptProfiler.trackingStart\",\"params\":{\"timestamp\":71.5}}");
    _ZN9Inspector24TargetFrontendDispatcher15targetDestroyedERKN3WTF6StringE(&dispatcher, Make("targetId 72"));
    RequireText(session.TakeMessage(), "{\"method\":\"Target.targetDestroyed\",\"params\":{\"targetId\":\"targetId 72\"}}");
    _ZN9Inspector24TargetFrontendDispatcher25dispatchMessageFromTargetERKN3WTF6StringES4_(&dispatcher, Make("targetId 73"), Make("message 74"));
    RequireText(session.TakeMessage(), "{\"method\":\"Target.dispatchMessageFromTarget\",\"params\":{\"targetId\":\"targetId 73\",\"message\":\"message 74\"}}");
    _ZN9Inspector24TargetFrontendDispatcher26didCommitProvisionalTargetERKN3WTF6StringES4_(&dispatcher, Make("oldTargetId 75"), Make("newTargetId 76"));
    RequireText(session.TakeMessage(), "{\"method\":\"Target.didCommitProvisionalTarget\",\"params\":{\"oldTargetId\":\"oldTargetId 75\",\"newTargetId\":\"newTargetId 76\"}}");
    _ZN9Inspector26TimelineFrontendDispatcher16recordingStartedEd(&dispatcher, 77.5);
    RequireText(session.TakeMessage(), "{\"method\":\"Timeline.recordingStarted\",\"params\":{\"startTime\":77.5}}");
    _ZN9Inspector26TimelineFrontendDispatcher16recordingStoppedEd(&dispatcher, 78.5);
    RequireText(session.TakeMessage(), "{\"method\":\"Timeline.recordingStopped\",\"params\":{\"endTime\":78.5}}");
    _ZN9Inspector26TimelineFrontendDispatcher18autoCaptureStartedEv(&dispatcher);
    RequireText(session.TakeMessage(), "{\"method\":\"Timeline.autoCaptureStarted\"}");
    _ZN9Inspector24WorkerFrontendDispatcher13workerCreatedERKN3WTF6StringES4_S4_(&dispatcher, Make("workerId 79"), Make("url 80"), Make("name 81"));
    RequireText(session.TakeMessage(), "{\"method\":\"Worker.workerCreated\",\"params\":{\"workerId\":\"workerId 79\",\"url\":\"url 80\",\"name\":\"name 81\"}}");
    _ZN9Inspector24WorkerFrontendDispatcher16workerTerminatedERKN3WTF6StringE(&dispatcher, Make("workerId 82"));
    RequireText(session.TakeMessage(), "{\"method\":\"Worker.workerTerminated\",\"params\":{\"workerId\":\"workerId 82\"}}");
    _ZN9Inspector24WorkerFrontendDispatcher25dispatchMessageFromWorkerERKN3WTF6StringES4_(&dispatcher, Make("workerId 83"), Make("message 84"));
    RequireText(session.TakeMessage(), "{\"method\":\"Worker.dispatchMessageFromWorker\",\"params\":{\"workerId\":\"workerId 83\",\"message\":\"message 84\"}}");
}

void TestValues() {
    Session session;
    const FrontendDispatcher dispatcher{session.router};
    const auto created = [&](const String& name) {
        _ZN9Inspector24WorkerFrontendDispatcher13workerCreatedERKN3WTF6StringES4_S4_(&dispatcher, Make(""), String(), name);
        return session.TakeMessage();
    };
    RequireText(created(Make("a\"b\\c\n\x01")), "{\"method\":\"Worker.workerCreated\",\"params\":{\"workerId\":\"\",\"url\":\"\",\"name\":\"a\\\"b\\\\c\\n\\u0001\"}}");
    RequireText(created(Make(std::string(100000, 'q'))), "{\"method\":\"Worker.workerCreated\",\"params\":{\"workerId\":\"\",\"url\":\"\",\"name\":\"" + std::string(100000, 'q') + "\"}}");

    const auto state = [&](CustomElementState value) {
        _ZN9Inspector21DOMFrontendDispatcher25customElementStateChangedEiNS_8Protocol3DOM18CustomElementStateE(&dispatcher, 7, value);
        return session.TakeMessage();
    };
    for (int number : {90, 98, 112}) {
        RequireStop([&] { state(static_cast<CustomElementState>(number - 1)); }, "_ZN9Inspector21DOMFrontendDispatcher25customElementStateChangedEiNS_8Protocol3DOM18CustomElementStateE");
        for (const std::string name : {"builtin", "custom", "waiting", "failed"}) {
            RequireText(state(static_cast<CustomElementState>(number++)), "{\"method\":\"DOM.customElementStateChanged\",\"params\":{\"nodeId\":7,\"customElementState\":\"" + name + "\"}}");
        }
        RequireStop([&] { state(static_cast<CustomElementState>(number)); }, "_ZN9Inspector21DOMFrontendDispatcher25customElementStateChangedEiNS_8Protocol3DOM18CustomElementStateE");
    }
    const auto recorded = [&](int initiator) {
        _ZN9Inspector24CanvasFrontendDispatcher16recordingStartedERKN3WTF6StringENS_8Protocol9Recording9InitiatorE(&dispatcher, Make("c"), static_cast<RecordingInitiator>(initiator));
        return session.TakeMessage();
    };
    for (int number : {185, 193, 222}) {
        RequireStop([&] { recorded(number - 1); }, "_ZN9Inspector24CanvasFrontendDispatcher16recordingStartedERKN3WTF6StringENS_8Protocol9Recording9InitiatorE");
        for (const std::string name : {"frontend", "console", "auto-capture"}) {
            RequireText(recorded(number++), "{\"method\":\"Canvas.recordingStarted\",\"params\":{\"canvasId\":\"c\",\"initiator\":\"" + name + "\"}}");
        }
        RequireStop([&] { recorded(number); }, "_ZN9Inspector24CanvasFrontendDispatcher16recordingStartedERKN3WTF6StringENS_8Protocol9Recording9InitiatorE");
    }

    const auto started = [&](double timestamp) {
        _ZN9Inspector26TimelineFrontendDispatcher16recordingStartedEd(&dispatcher, timestamp);
        return session.TakeMessage();
    };
    RequireText(started(-0.0), "{\"method\":\"Timeline.recordingStarted\",\"params\":{\"startTime\":0}}");
    RequireText(started(std::numeric_limits<double>::infinity()), "{\"method\":\"Timeline.recordingStarted\",\"params\":{\"startTime\":null}}");
    RequireText(started(std::numeric_limits<double>::quiet_NaN()), "{\"method\":\"Timeline.recordingStarted\",\"params\":{\"startTime\":null}}");
}

void TestClearedNavigation() {
    Channel second{{ChannelVtable}, {}};
    Session session(false);
    FrontendDispatcher dispatcher{};
    _ZN9Inspector22PageFrontendDispatcherC1ERNS_14FrontendRouterE(&dispatcher, reinterpret_cast<std::uintptr_t>(session.router));
    const auto clear = [&](const String& id) {
        _ZN9Inspector22PageFrontendDispatcher31frameClearedScheduledNavigationERKN3WTF6StringE(&dispatcher, reinterpret_cast<const Jsc::WtfAbi::String*>(&id));
    };
    const String id = Make(std::string_view("a\"\n\0b", 5));
    const auto references = id.impl->refCount;
    clear(id);
    Require(session.channel.messages.empty());
    _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(session.router, &session.channel.base);
    _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(session.router, &second.base);
    clear(id);
    constexpr auto expected = R"({"method":"Page.frameClearedScheduledNavigation","params":{"frameId":"a\"\n\u0000b"}})";
    RequireText(session.TakeMessage(), expected);
    Require(second.messages.size() == 1 && second.messages.front() == expected);
    Require(id.impl->refCount == references && dispatcher.router == session.router);
    _ZN9Inspector14FrontendRouter18disconnectFrontendERNS_15FrontendChannelE(session.router, &second.base);
    _ZN9Inspector22PageFrontendDispatcherC2ERNS_14FrontendRouterE(&dispatcher, reinterpret_cast<std::uintptr_t>(session.router));
    const String wide = MakeWide(u"Frame-\u03b1");
    _ZN9Inspector22PageFrontendDispatcher24frameScheduledNavigationERKN3WTF6StringEd(&dispatcher, wide, 2);
    RequireText(session.TakeMessage(), R"({"method":"Page.frameScheduledNavigation","params":{"frameId":"Frame-\u03B1","delay":2}})");
    clear(wide);
    RequireText(session.TakeMessage(), R"({"method":"Page.frameClearedScheduledNavigation","params":{"frameId":"Frame-\u03B1"}})");
    clear(String{});
    RequireText(session.TakeMessage(), R"({"method":"Page.frameClearedScheduledNavigation","params":{"frameId":""}})");
    Require(second.messages.size() == 1);
}

void TestInvalidNavigation() {
    GuestPages pages;
    Session session;
    FrontendDispatcher dispatcher{session.router};
    const auto send = &_ZN9Inspector22PageFrontendDispatcher31frameClearedScheduledNavigationERKN3WTF6StringE;
    const String id = Make("x");
    const auto* valid = reinterpret_cast<const Jsc::WtfAbi::String*>(&id);
    const auto* guard = pages.LastBytes(0);
    RequireThrows<std::invalid_argument>([&] { send(guard, valid); });
    RequireThrows<std::invalid_argument>([&] { send(&dispatcher, reinterpret_cast<const Jsc::WtfAbi::String*>(guard)); });
    const StringImpl* impl = reinterpret_cast<const StringImpl*>(guard);
    const auto* bad = reinterpret_cast<const Jsc::WtfAbi::String*>(&impl);
    RequireThrows<std::invalid_argument>([&] { send(&dispatcher, bad); });
    const StringImpl unreadable{2, 1, guard, 4};
    impl = &unreadable;
    RequireThrows<std::invalid_argument>([&] { send(&dispatcher, bad); });
    const FrontendDispatcher noRouter{};
    RequireThrows<std::invalid_argument>([&] { send(&noRouter, valid); });
    FrontendRouter oversized = *session.router;
    oversized.size = oversized.capacity + 1;
    const FrontendDispatcher badRouter{&oversized};
    RequireThrows<std::invalid_argument>([&] { send(&badRouter, valid); });
    void* const missingSlot[4]{};
    FrontendChannel invalid{missingSlot};
    _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(session.router, &invalid);
    RequireThrows<std::invalid_argument>([&] { send(&dispatcher, valid); });
    _ZN9Inspector14FrontendRouter18disconnectFrontendERNS_15FrontendChannelE(session.router, &invalid);
    Require(session.channel.messages.empty());
}

void TestFrontends() {
    Session session(false);
    const FrontendDispatcher dispatcher{session.router};
    _ZN9Inspector21DOMFrontendDispatcher15documentUpdatedEv(&dispatcher);
    Require(session.channel.messages.empty());
    Channel second{{ChannelVtable}, {}};
    _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(session.router, &session.channel.base);
    _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(session.router, &second.base);
    _ZN9Inspector21DOMFrontendDispatcher15documentUpdatedEv(&dispatcher);
    RequireText(session.TakeMessage(), "{\"method\":\"DOM.documentUpdated\"}");
    Require(second.messages.size() == 1 && second.messages[0] == "{\"method\":\"DOM.documentUpdated\"}");
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector21DOMFrontendDispatcher15documentUpdatedEv(nullptr); });
    const FrontendDispatcher unconnected{nullptr};
    RequireThrows<std::invalid_argument>([&unconnected] { _ZN9Inspector21DOMFrontendDispatcher15documentUpdatedEv(&unconnected); });
}

}  // namespace

int main() {
    RunTests({&TestEveryEvent, &TestValues, &TestClearedNavigation, &TestInvalidNavigation, &TestFrontends});
}
