// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/scripts/codegen/generate_cpp_frontend_dispatcher_implementation.py
/*
 * Copyright (c) 2014-2016 Apple Inc. All rights reserved.
 * Copyright (c) 2014 University of Washington. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/include/InspectorFrontendDispatcherExports.hpp"

#include "prx/libSceJsc/include/ApiBridgeExports.hpp"
#include "prx/libSceNKWebKit/include/InspectorFrontendRouterExports.hpp"
#include "prx/libSceNKWebKit/include/JsonExports.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"

#include <array>
#include <stdexcept>
#include <utility>

namespace NKWebKit::InspectorAbi {

namespace {

JsonAbi::RefPtr<JsonAbi::Value> Adopt(JsonAbi::Ref<JsonAbi::Value>&& value) {
    return JsonAbi::RefPtr<JsonAbi::Value>::Adopt(value.Leak());
}

}  // namespace

EventField::EventField(std::string_view fieldName, bool boolean) : name(fieldName), value(Adopt(_ZN3WTF8JSONImpl5Value6createEb(boolean))) {}
EventField::EventField(std::string_view fieldName, int integer) : name(fieldName), value(Adopt(_ZN3WTF8JSONImpl5Value6createEi(integer))) {}
EventField::EventField(std::string_view fieldName, double number) : name(fieldName), value(Adopt(_ZN3WTF8JSONImpl5Value6createEd(number))) {}
EventField::EventField(std::string_view fieldName, std::string_view text) : EventField(fieldName, JsonAbi::MakeString({text})) {}
EventField::EventField(std::string_view fieldName, const WtfAbi::String& text) : name(fieldName), value(Adopt(_ZN3WTF8JSONImpl5Value6createERKNS_6StringE(text))) {}
EventField::EventField(std::string_view fieldName, JsonAbi::RefPtr<JsonAbi::Value>&& optionalValue) : name(fieldName), value(std::move(optionalValue)) {}

JsonAbi::RefPtr<JsonAbi::Object> MakeObject(std::initializer_list<EventField> fields) {
    JsonAbi::Ref<JsonAbi::Object> object = _ZN3WTF8JSONImpl6Object6createEv();
    for (const EventField& field : fields) {
        if (field.value) JsonAbi::SetValue(*object, JsonAbi::MakeString({field.name}), JsonAbi::Ref<JsonAbi::Value>::Adopt(JsonAbi::RefPtr<JsonAbi::Value>(field.value).Leak()));
    }
    return JsonAbi::RefPtr<JsonAbi::Object>::Adopt(object.Leak());
}

void SendEvent(const FrontendDispatcher* dispatcher, std::string_view method, std::initializer_list<EventField> fields) {
    if (!dispatcher) throw std::invalid_argument("null Inspector frontend dispatcher");
    JsonAbi::Ref<JsonAbi::Object> message = _ZN3WTF8JSONImpl6Object6createEv();
    JsonAbi::SetValue(*message, JsonAbi::MakeString({"method"}), _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(JsonAbi::MakeString({method})));
    if (fields.size()) JsonAbi::SetValue(*message, JsonAbi::MakeString({"params"}), JsonAbi::Ref<JsonAbi::Value>::Adopt(MakeObject(fields).Leak()));
    const WtfAbi::String text = JsonAbi::ToJSONString(*message);
    _ZNK9Inspector14FrontendRouter9sendEventERKN3WTF6StringE(dispatcher->router, &text);
}

}  // namespace NKWebKit::InspectorAbi

namespace {

using NKWebKit::InspectorAbi::CustomElementState;
using NKWebKit::InspectorAbi::EnumName;
using NKWebKit::InspectorAbi::FrontendDispatcher;
using NKWebKit::InspectorAbi::RecordingInitiator;
using NKWebKit::InspectorAbi::SendEvent;
using NKWebKit::WtfAbi::String;

String CopyFrameId(const Jsc::WtfAbi::String* frameId) {
    const NKWebKit::WtfAbi::StringImpl* impl = nullptr;
    if (!GuestCopyIn_nid_no_patch(&impl, frameId, sizeof(impl))) throw std::invalid_argument("unreadable frame identifier");
    if (!impl) return {};
    NKWebKit::WtfAbi::StringImpl header{};
    if (!GuestCopyIn_nid_no_patch(&header, impl, sizeof(header))) throw std::invalid_argument("unreadable frame string");
    const auto view = NKWebKit::WtfAbi::ViewOf(&header);
    if (!view.length) return {};
    const std::size_t bytes = view.length * (view.is8Bit ? 1 : sizeof(char16_t));
    if (!GuestReadable_nid_no_patch(view.data, bytes)) throw std::invalid_argument("unreadable frame characters");
    void* data = nullptr;
    String copy(NKWebKit::WtfAbi::CreateUninitialized(view.length, view.is8Bit, data));
    if (!GuestCopyIn_nid_no_patch(data, view.data, bytes)) throw std::invalid_argument("unreadable frame characters");
    return copy;
}

template<typename T>
bool Aligned(const T* pointer) {
    return reinterpret_cast<std::uintptr_t>(pointer) % alignof(T) == 0;
}

void FrameClearedScheduledNavigation(const void* self, const Jsc::WtfAbi::String* frameId) {
    FrontendDispatcher dispatcher{};
    NKWebKit::InspectorAbi::FrontendRouter router{};
    if (!GuestCopyIn_nid_no_patch(&dispatcher, self, sizeof(dispatcher)) ||
        !Aligned(dispatcher.router) || !GuestCopyIn_nid_no_patch(&router, dispatcher.router, sizeof(router)) ||
        router.size > router.capacity || !Aligned(router.buffer) ||
        !GuestReadable_nid_no_patch(router.buffer, router.size * sizeof(*router.buffer)))
        throw std::invalid_argument("invalid Inspector page frontend");
    for (unsigned i = 0; i < router.size; ++i) {
        NKWebKit::InspectorAbi::FrontendChannel channel{};
        void* slots[4]{};
        if (!Aligned(router.buffer[i]) || !GuestCopyIn_nid_no_patch(&channel, router.buffer[i], sizeof(channel)) ||
            !Aligned(channel.vtable) || !GuestCopyIn_nid_no_patch(slots, channel.vtable, sizeof(slots)) ||
            !GuestExecutableAddress_nid_no_patch(reinterpret_cast<std::uintptr_t>(slots[3])))
            throw std::invalid_argument("invalid Inspector page channel");
    }
    SendEvent(&dispatcher, "Page.frameClearedScheduledNavigation", {{"frameId", CopyFrameId(frameId)}});
}

struct PageEventRegistration {
    PageEventRegistration() { RegisterPageNavigationCleared_nid_no_patch(&FrameClearedScheduledNavigation); }
    ~PageEventRegistration() { RegisterPageNavigationCleared_nid_no_patch(nullptr); }
};

const PageEventRegistration pageEventRegistration{};

constexpr std::array<int, 3> CustomElementStateStarts = {90, static_cast<int>(CustomElementState::Builtin), 112};
constexpr std::array<int, 3> RecordingInitiatorStarts = {185, static_cast<int>(RecordingInitiator::Frontend), 222};
constexpr std::array<std::string_view, 4> CustomElementStateNames = {"builtin", "custom", "waiting", "failed"};
constexpr std::array<std::string_view, 3> RecordingInitiatorNames = {"frontend", "console", "auto-capture"};

}  // namespace

extern "C" {

void APS5_VABI _ZN9Inspector27AnimationFrontendDispatcher13targetChangedERKN3WTF6StringE(const FrontendDispatcher* self, const String& animationId) {
    SendEvent(self, "Animation.targetChanged", {{"animationId", animationId}});
}

void APS5_VABI _ZN9Inspector27AnimationFrontendDispatcher13trackingStartEd(const FrontendDispatcher* self, double timestamp) {
    SendEvent(self, "Animation.trackingStart", {{"timestamp", timestamp}});
}

void APS5_VABI _ZN9Inspector27AnimationFrontendDispatcher16trackingCompleteEd(const FrontendDispatcher* self, double timestamp) {
    SendEvent(self, "Animation.trackingComplete", {{"timestamp", timestamp}});
}

void APS5_VABI _ZN9Inspector27AnimationFrontendDispatcher18animationDestroyedERKN3WTF6StringE(const FrontendDispatcher* self, const String& animationId) {
    SendEvent(self, "Animation.animationDestroyed", {{"animationId", animationId}});
}

void APS5_VABI _ZN9Inspector34ApplicationCacheFrontendDispatcher19networkStateUpdatedEb(const FrontendDispatcher* self, bool isNowOnline) {
    SendEvent(self, "ApplicationCache.networkStateUpdated", {{"isNowOnline", isNowOnline}});
}

void APS5_VABI _ZN9Inspector34ApplicationCacheFrontendDispatcher29applicationCacheStatusUpdatedERKN3WTF6StringES4_i(const FrontendDispatcher* self, const String& frameId, const String& manifestURL, int status) {
    SendEvent(self, "ApplicationCache.applicationCacheStatusUpdated", {{"frameId", frameId}, {"manifestURL", manifestURL}, {"status", status}});
}

void APS5_VABI _ZN9Inspector21CSSFrontendDispatcher17styleSheetChangedERKN3WTF6StringE(const FrontendDispatcher* self, const String& styleSheetId) {
    SendEvent(self, "CSS.styleSheetChanged", {{"styleSheetId", styleSheetId}});
}

void APS5_VABI _ZN9Inspector21CSSFrontendDispatcher17styleSheetRemovedERKN3WTF6StringE(const FrontendDispatcher* self, const String& styleSheetId) {
    SendEvent(self, "CSS.styleSheetRemoved", {{"styleSheetId", styleSheetId}});
}

void APS5_VABI _ZN9Inspector21CSSFrontendDispatcher23mediaQueryResultChangedEv(const FrontendDispatcher* self) {
    SendEvent(self, "CSS.mediaQueryResultChanged");
}

void APS5_VABI _ZN9Inspector24CanvasFrontendDispatcher13canvasRemovedERKN3WTF6StringE(const FrontendDispatcher* self, const String& canvasId) {
    SendEvent(self, "Canvas.canvasRemoved", {{"canvasId", canvasId}});
}

void APS5_VABI _ZN9Inspector24CanvasFrontendDispatcher16extensionEnabledERKN3WTF6StringES4_(const FrontendDispatcher* self, const String& canvasId, const String& extension) {
    SendEvent(self, "Canvas.extensionEnabled", {{"canvasId", canvasId}, {"extension", extension}});
}

void APS5_VABI _ZN9Inspector24CanvasFrontendDispatcher16recordingStartedERKN3WTF6StringENS_8Protocol9Recording9InitiatorE(const FrontendDispatcher* self, const String& canvasId, RecordingInitiator initiator) {
    SendEvent(self, "Canvas.recordingStarted", {{"canvasId", canvasId}, {"initiator", EnumName(__func__, RecordingInitiatorNames, RecordingInitiatorStarts, initiator)}});
}

void APS5_VABI _ZN9Inspector24CanvasFrontendDispatcher18clientNodesChangedERKN3WTF6StringE(const FrontendDispatcher* self, const String& canvasId) {
    SendEvent(self, "Canvas.clientNodesChanged", {{"canvasId", canvasId}});
}

void APS5_VABI _ZN9Inspector24CanvasFrontendDispatcher19canvasMemoryChangedERKN3WTF6StringEd(const FrontendDispatcher* self, const String& canvasId, double memoryCost) {
    SendEvent(self, "Canvas.canvasMemoryChanged", {{"canvasId", canvasId}, {"memoryCost", memoryCost}});
}

void APS5_VABI _ZN9Inspector21DOMFrontendDispatcher15documentUpdatedEv(const FrontendDispatcher* self) {
    SendEvent(self, "DOM.documentUpdated");
}

void APS5_VABI _ZN9Inspector21DOMFrontendDispatcher16attributeRemovedEiRKN3WTF6StringE(const FrontendDispatcher* self, int nodeId, const String& name) {
    SendEvent(self, "DOM.attributeRemoved", {{"nodeId", nodeId}, {"name", name}});
}

void APS5_VABI _ZN9Inspector21DOMFrontendDispatcher16childNodeRemovedEii(const FrontendDispatcher* self, int parentNodeId, int nodeId) {
    SendEvent(self, "DOM.childNodeRemoved", {{"parentNodeId", parentNodeId}, {"nodeId", nodeId}});
}

void APS5_VABI _ZN9Inspector21DOMFrontendDispatcher16shadowRootPoppedEii(const FrontendDispatcher* self, int hostId, int rootId) {
    SendEvent(self, "DOM.shadowRootPopped", {{"hostId", hostId}, {"rootId", rootId}});
}

void APS5_VABI _ZN9Inspector21DOMFrontendDispatcher17attributeModifiedEiRKN3WTF6StringES4_(const FrontendDispatcher* self, int nodeId, const String& name, const String& value) {
    SendEvent(self, "DOM.attributeModified", {{"nodeId", nodeId}, {"name", name}, {"value", value}});
}

void APS5_VABI _ZN9Inspector21DOMFrontendDispatcher19didAddEventListenerEi(const FrontendDispatcher* self, int nodeId) {
    SendEvent(self, "DOM.didAddEventListener", {{"nodeId", nodeId}});
}

void APS5_VABI _ZN9Inspector21DOMFrontendDispatcher20pseudoElementRemovedEii(const FrontendDispatcher* self, int parentId, int pseudoElementId) {
    SendEvent(self, "DOM.pseudoElementRemoved", {{"parentId", parentId}, {"pseudoElementId", pseudoElementId}});
}

void APS5_VABI _ZN9Inspector21DOMFrontendDispatcher21characterDataModifiedEiRKN3WTF6StringE(const FrontendDispatcher* self, int nodeId, const String& characterData) {
    SendEvent(self, "DOM.characterDataModified", {{"nodeId", nodeId}, {"characterData", characterData}});
}

void APS5_VABI _ZN9Inspector21DOMFrontendDispatcher21childNodeCountUpdatedEii(const FrontendDispatcher* self, int nodeId, int childNodeCount) {
    SendEvent(self, "DOM.childNodeCountUpdated", {{"nodeId", nodeId}, {"childNodeCount", childNodeCount}});
}

void APS5_VABI _ZN9Inspector21DOMFrontendDispatcher23willRemoveEventListenerEi(const FrontendDispatcher* self, int nodeId) {
    SendEvent(self, "DOM.willRemoveEventListener", {{"nodeId", nodeId}});
}

void APS5_VABI _ZN9Inspector21DOMFrontendDispatcher25customElementStateChangedEiNS_8Protocol3DOM18CustomElementStateE(const FrontendDispatcher* self, int nodeId, CustomElementState customElementState) {
    SendEvent(self, "DOM.customElementStateChanged", {{"nodeId", nodeId}, {"customElementState", EnumName(__func__, CustomElementStateNames, CustomElementStateStarts, customElementState)}});
}

void APS5_VABI _ZN9Inspector21DOMFrontendDispatcher34powerEfficientPlaybackStateChangedEidb(const FrontendDispatcher* self, int nodeId, double timestamp, bool isPowerEfficient) {
    SendEvent(self, "DOM.powerEfficientPlaybackStateChanged", {{"nodeId", nodeId}, {"timestamp", timestamp}, {"isPowerEfficient", isPowerEfficient}});
}

void APS5_VABI _ZN9Inspector21DOMFrontendDispatcher7inspectEi(const FrontendDispatcher* self, int nodeId) {
    SendEvent(self, "DOM.inspect", {{"nodeId", nodeId}});
}

void APS5_VABI _ZN9Inspector26DebuggerFrontendDispatcher19globalObjectClearedEv(const FrontendDispatcher* self) {
    SendEvent(self, "Debugger.globalObjectCleared");
}

void APS5_VABI _ZN9Inspector26DebuggerFrontendDispatcher19scriptFailedToParseERKN3WTF6StringES4_iiS4_(const FrontendDispatcher* self, const String& url, const String& scriptSource, int startLine, int errorLine, const String& errorMessage) {
    SendEvent(self, "Debugger.scriptFailedToParse", {{"url", url}, {"scriptSource", scriptSource}, {"startLine", startLine}, {"errorLine", errorLine}, {"errorMessage", errorMessage}});
}

void APS5_VABI _ZN9Inspector26DebuggerFrontendDispatcher25playBreakpointActionSoundEi(const FrontendDispatcher* self, int breakpointActionId) {
    SendEvent(self, "Debugger.playBreakpointActionSound", {{"breakpointActionId", breakpointActionId}});
}

void APS5_VABI _ZN9Inspector26DebuggerFrontendDispatcher7resumedEv(const FrontendDispatcher* self) {
    SendEvent(self, "Debugger.resumed");
}

void APS5_VABI _ZN9Inspector22HeapFrontendDispatcher13trackingStartEdRKN3WTF6StringE(const FrontendDispatcher* self, double timestamp, const String& snapshotData) {
    SendEvent(self, "Heap.trackingStart", {{"timestamp", timestamp}, {"snapshotData", snapshotData}});
}

void APS5_VABI _ZN9Inspector22HeapFrontendDispatcher16trackingCompleteEdRKN3WTF6StringE(const FrontendDispatcher* self, double timestamp, const String& snapshotData) {
    SendEvent(self, "Heap.trackingComplete", {{"timestamp", timestamp}, {"snapshotData", snapshotData}});
}

void APS5_VABI _ZN9Inspector27InspectorFrontendDispatcher25evaluateForTestInFrontendERKN3WTF6StringE(const FrontendDispatcher* self, const String& script) {
    SendEvent(self, "Inspector.evaluateForTestInFrontend", {{"script", script}});
}

void APS5_VABI _ZN9Inspector27LayerTreeFrontendDispatcher18layerTreeDidChangeEv(const FrontendDispatcher* self) {
    SendEvent(self, "LayerTree.layerTreeDidChange");
}

void APS5_VABI _ZN9Inspector25NetworkFrontendDispatcher12dataReceivedERKN3WTF6StringEdii(const FrontendDispatcher* self, const String& requestId, double timestamp, int dataLength, int encodedDataLength) {
    SendEvent(self, "Network.dataReceived", {{"requestId", requestId}, {"timestamp", timestamp}, {"dataLength", dataLength}, {"encodedDataLength", encodedDataLength}});
}

void APS5_VABI _ZN9Inspector25NetworkFrontendDispatcher15webSocketClosedERKN3WTF6StringEd(const FrontendDispatcher* self, const String& requestId, double timestamp) {
    SendEvent(self, "Network.webSocketClosed", {{"requestId", requestId}, {"timestamp", timestamp}});
}

void APS5_VABI _ZN9Inspector25NetworkFrontendDispatcher16webSocketCreatedERKN3WTF6StringES4_(const FrontendDispatcher* self, const String& requestId, const String& url) {
    SendEvent(self, "Network.webSocketCreated", {{"requestId", requestId}, {"url", url}});
}

void APS5_VABI _ZN9Inspector25NetworkFrontendDispatcher19webSocketFrameErrorERKN3WTF6StringEdS4_(const FrontendDispatcher* self, const String& requestId, double timestamp, const String& errorMessage) {
    SendEvent(self, "Network.webSocketFrameError", {{"requestId", requestId}, {"timestamp", timestamp}, {"errorMessage", errorMessage}});
}

void APS5_VABI _ZN9Inspector22PageFrontendDispatcher13frameDetachedERKN3WTF6StringE(const FrontendDispatcher* self, const String& frameId) {
    SendEvent(self, "Page.frameDetached", {{"frameId", frameId}});
}

void APS5_VABI _ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd(const FrontendDispatcher* self, double timestamp) {
    SendEvent(self, "Page.loadEventFired", {{"timestamp", timestamp}});
}

void APS5_VABI _ZN9Inspector22PageFrontendDispatcher19frameStartedLoadingERKN3WTF6StringE(const FrontendDispatcher* self, const String& frameId) {
    SendEvent(self, "Page.frameStartedLoading", {{"frameId", frameId}});
}

void APS5_VABI _ZN9Inspector22PageFrontendDispatcher19frameStoppedLoadingERKN3WTF6StringE(const FrontendDispatcher* self, const String& frameId) {
    SendEvent(self, "Page.frameStoppedLoading", {{"frameId", frameId}});
}

void APS5_VABI _ZN9Inspector22PageFrontendDispatcher20domContentEventFiredEd(const FrontendDispatcher* self, double timestamp) {
    SendEvent(self, "Page.domContentEventFired", {{"timestamp", timestamp}});
}

void APS5_VABI _ZN9Inspector22PageFrontendDispatcher24frameScheduledNavigationERKN3WTF6StringEd(const FrontendDispatcher* self, const String& frameId, double delay) {
    SendEvent(self, "Page.frameScheduledNavigation", {{"frameId", frameId}, {"delay", delay}});
}

void APS5_VABI _ZN9Inspector32ScriptProfilerFrontendDispatcher13trackingStartEd(const FrontendDispatcher* self, double timestamp) {
    SendEvent(self, "ScriptProfiler.trackingStart", {{"timestamp", timestamp}});
}

void APS5_VABI _ZN9Inspector24TargetFrontendDispatcher15targetDestroyedERKN3WTF6StringE(const FrontendDispatcher* self, const String& targetId) {
    SendEvent(self, "Target.targetDestroyed", {{"targetId", targetId}});
}

void APS5_VABI _ZN9Inspector24TargetFrontendDispatcher25dispatchMessageFromTargetERKN3WTF6StringES4_(const FrontendDispatcher* self, const String& targetId, const String& message) {
    SendEvent(self, "Target.dispatchMessageFromTarget", {{"targetId", targetId}, {"message", message}});
}

void APS5_VABI _ZN9Inspector24TargetFrontendDispatcher26didCommitProvisionalTargetERKN3WTF6StringES4_(const FrontendDispatcher* self, const String& oldTargetId, const String& newTargetId) {
    SendEvent(self, "Target.didCommitProvisionalTarget", {{"oldTargetId", oldTargetId}, {"newTargetId", newTargetId}});
}

void APS5_VABI _ZN9Inspector26TimelineFrontendDispatcher16recordingStartedEd(const FrontendDispatcher* self, double startTime) {
    SendEvent(self, "Timeline.recordingStarted", {{"startTime", startTime}});
}

void APS5_VABI _ZN9Inspector26TimelineFrontendDispatcher16recordingStoppedEd(const FrontendDispatcher* self, double endTime) {
    SendEvent(self, "Timeline.recordingStopped", {{"endTime", endTime}});
}

void APS5_VABI _ZN9Inspector26TimelineFrontendDispatcher18autoCaptureStartedEv(const FrontendDispatcher* self) {
    SendEvent(self, "Timeline.autoCaptureStarted");
}

void APS5_VABI _ZN9Inspector24WorkerFrontendDispatcher13workerCreatedERKN3WTF6StringES4_S4_(const FrontendDispatcher* self, const String& workerId, const String& url, const String& name) {
    SendEvent(self, "Worker.workerCreated", {{"workerId", workerId}, {"url", url}, {"name", name}});
}

void APS5_VABI _ZN9Inspector24WorkerFrontendDispatcher16workerTerminatedERKN3WTF6StringE(const FrontendDispatcher* self, const String& workerId) {
    SendEvent(self, "Worker.workerTerminated", {{"workerId", workerId}});
}

void APS5_VABI _ZN9Inspector24WorkerFrontendDispatcher25dispatchMessageFromWorkerERKN3WTF6StringES4_(const FrontendDispatcher* self, const String& workerId, const String& message) {
    SendEvent(self, "Worker.dispatchMessageFromWorker", {{"workerId", workerId}, {"message", message}});
}

}
