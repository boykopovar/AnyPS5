// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/remote/RemoteInspector.cpp
/*
 * Copyright (C) 2013-2016 Apple Inc. All Rights Reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

// Derived from https://www.playstation.com/en-us/oss/ps5/webkit/ (WebKit-800.zip), Source/JavaScriptCore/inspector/remote/socket/RemoteInspectorSocket.cpp
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/remote/socket/RemoteInspectorServer.cpp
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/remote/socket/RemoteInspectorConnectionClient.cpp
/*
 * Copyright (C) 2019 Sony Interactive Entertainment Inc.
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

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/API/JSRemoteInspector.cpp
/*
 * Copyright (C) 2015-2023 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/include/RemoteInspectorExports.hpp"
#include "prx/libSceJsc/include/ApiBridgeExports.hpp"

#include "prx/libSceNKWebKit/include/JsonExports.hpp"
#include "prx/libSceNKWebKit/include/NoOpExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfParkingLotExports.hpp"
#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <atomic>
#include <cstddef>
#include <limits>
#include <new>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace {

using NKWebKit::InspectorAbi::ClientCapabilities;
using NKWebKit::InspectorAbi::OptionalConnectionId;
using NKWebKit::InspectorAbi::RemoteAutomationTarget;
using NKWebKit::InspectorAbi::RemoteAutomationTargetVtable;
using NKWebKit::InspectorAbi::RemoteControllableTarget;
using NKWebKit::InspectorAbi::RemoteInspectionTarget;
using NKWebKit::InspectorAbi::RemoteInspectionTargetVtable;
using NKWebKit::InspectorAbi::RemoteInspector;
using NKWebKit::InspectorAbi::RemoteInspectorClient;
using NKWebKit::InspectorAbi::RemoteInspectorClientVtable;
using NKWebKit::InspectorAbi::RemoteInspectorClientVtable610;
using NKWebKit::InspectorAbi::RemoteInspectorClientVtable613;
using NKWebKit::InspectorAbi::RemoteInspectorServer;
using NKWebKit::InspectorAbi::RemoteInspectorServerVtable;
using NKWebKit::InspectorAbi::RemoteInspectorVtable;
using NKWebKit::InspectorAbi::RemoteListingEntry;
using NKWebKit::InspectorAbi::RemoteTargetEntry;
using NKWebKit::InspectorAbi::RemoteTargetType;
using NKWebKit::InspectorAbi::StopSource;
using NKWebKit::JsonAbi::Object;
using NKWebKit::JsonAbi::Ref;
using NKWebKit::JsonAbi::RefPtr;
using NKWebKit::JsonAbi::Value;
using NKWebKit::WtfAbi::Lock;
using NKWebKit::WtfAbi::String;

constexpr std::uint8_t HeldLock = 1;

bool startEnabled = true;

bool IsWebKit610() { return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610; }

template<typename T>
T& Checked(T* object) {
    if (!object) throw std::invalid_argument("null Inspector::RemoteInspector object");
    return *object;
}

class Locker {
public:
    explicit Locker(Lock& target) : lock(target) {
        std::uint8_t expected = 0;
        if (!std::atomic_ref(lock.byte).compare_exchange_strong(expected, HeldLock)) _ZN3WTF4Lock8lockSlowEv(&lock);
    }
    Locker(const Locker&) = delete;
    Locker& operator=(const Locker&) = delete;
    ~Locker() {
        std::uint8_t expected = HeldLock;
        if (!std::atomic_ref(lock.byte).compare_exchange_strong(expected, 0)) _ZN3WTF4Lock10unlockSlowEv(&lock);
    }

private:
    Lock& lock;
};

template<typename TEntry>
struct IdentifierTraits {
    using Entry = TEntry;
    using Key = unsigned;

    static bool IsEmpty(const Entry& entry) { return !entry.identifier; }
    static bool IsDeleted(const Entry& entry) { return entry.identifier == std::numeric_limits<unsigned>::max(); }
    static bool Matches(const Entry& entry, Key key) { return entry.identifier == key; }
    static void Store(Entry& entry, Key key) { entry.identifier = key; }
    static void MarkDeleted(Entry& entry) { entry.identifier = std::numeric_limits<unsigned>::max(); }
    static Key KeyOf(const Entry& entry) { return entry.identifier; }
    static unsigned Hash(Key key) {
        key += ~(key << 15);
        key ^= (key >> 10);
        key += (key << 3);
        key ^= (key >> 6);
        key += ~(key << 11);
        key ^= (key >> 16);
        return key;
    }
};

template<typename TEntry>
class IdentifierMap {
public:
    explicit IdentifierMap(TEntry*& storage) : slot(storage), table{storage} {}
    IdentifierMap(const IdentifierMap&) = delete;
    IdentifierMap& operator=(const IdentifierMap&) = delete;
    ~IdentifierMap() { slot = table.table; }

    TEntry* Find(unsigned identifier) const { return table.Find(identifier); }
    TEntry& Add(unsigned identifier) { return *table.Add(identifier).entry; }
    void Destroy() { table.Destroy(); }
    bool Remove(unsigned identifier) {
        TEntry* entry = table.Find(identifier);
        if (entry) table.Remove(entry);
        return entry;
    }

private:
    TEntry*& slot;
    NKWebKit::WtfAbi::HashTable<IdentifierTraits<TEntry>> table;
};

using TargetMap = IdentifierMap<RemoteTargetEntry>;
using ListingMap = IdentifierMap<RemoteListingEntry>;

void RequireNoTargetConnections(const RemoteInspector& inspector) {
    if (inspector.targetConnections) NotImplemented_nid_no_patch("Inspector::RemoteConnectionToTarget");
}

void SetMember(Object& object, std::string_view name, Ref<Value>&& value) {
    NKWebKit::JsonAbi::SetValue(object, NKWebKit::JsonAbi::MakeString({name}), std::move(value));
}

void SetText(Object& object, std::string_view name, const String& text) {
    SetMember(object, name, _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(text));
}

const RemoteControllableTarget* Base(const RemoteInspectionTarget& target) {
    return reinterpret_cast<const RemoteControllableTarget*>(&target);
}

std::string_view TypeName(RemoteTargetType type) {
    switch (type) {
    case RemoteTargetType::WebPage: return "web-page";
    case RemoteTargetType::Page: return "page";
    case RemoteTargetType::JavaScript: return "javascript";
    default: return {};
    }
}

RefPtr<Object> ListingForInspectionTarget(const RemoteInspectionTarget& target) {
    if (!AllowsInspection(target)) return RefPtr<Object>();
    const RemoteInspectionTargetVtable& vtable = *target.vtable;
    const RemoteTargetType type = vtable.type(Base(target));
    if (type == RemoteTargetType::ServiceWorker) return RefPtr<Object>();
    const bool isUrlAfterDebugger = IsWebKit610();
    RefPtr<Object> listing = RefPtr<Object>::Adopt(_ZN3WTF8JSONImpl6Object6createEv().Leak());
    SetText(*listing, "name", vtable.name(Base(target)));
    if (!isUrlAfterDebugger) SetText(*listing, "url", vtable.url(Base(target)));
    SetMember(*listing, "targetID", _ZN3WTF8JSONImpl5Value6createEi(static_cast<int>(target.identifier)));
    SetMember(*listing, "hasLocalDebugger", _ZN3WTF8JSONImpl5Value6createEb(vtable.hasLocalDebugger(Base(target))));
    if (isUrlAfterDebugger) SetText(*listing, "url", vtable.url(Base(target)));
    if (const std::string_view name = TypeName(type); !name.empty()) SetText(*listing, "type", NKWebKit::JsonAbi::MakeString({name}));
    return listing;
}

RefPtr<Object> ListingForAutomationTarget(const RemoteControllableTarget& target) {
    RefPtr<Object> listing = RefPtr<Object>::Adopt(_ZN3WTF8JSONImpl6Object6createEv().Leak());
    SetText(*listing, "type", NKWebKit::JsonAbi::MakeString({"automation"}));
    SetText(*listing, "name", static_cast<const RemoteAutomationTargetVtable*>(target.vtable)->name(&target));
    SetMember(*listing, "targetID", _ZN3WTF8JSONImpl5Value6createEi(static_cast<int>(target.identifier)));
    SetMember(*listing, "isPaired", _ZN3WTF8JSONImpl5Value6createEb(reinterpret_cast<const RemoteAutomationTarget&>(target).isPaired));
    return listing;
}

RefPtr<Object> ListingForTarget(const RemoteControllableTarget& target) {
    if (target.vtable->type(&target) == RemoteTargetType::Automation) return ListingForAutomationTarget(target);
    return ListingForInspectionTarget(reinterpret_cast<const RemoteInspectionTarget&>(target));
}

unsigned NextAvailableTargetIdentifier(RemoteInspector& inspector) {
    unsigned identifier;
    do {
        identifier = inspector.nextAvailableTargetIdentifier++;
    } while (!identifier || identifier == std::numeric_limits<unsigned>::max() || TargetMap(inspector.targets).Find(identifier));
    return identifier;
}

void PushListingsSoon(RemoteInspector& inspector) {
    if (!inspector.clientConnection.HasValue() || inspector.pushScheduled) return;
    NotImplemented_nid_no_patch("Inspector::RemoteInspector::pushListingsSoon with a connected client");
}

void UpdateHasActiveDebugSession(RemoteInspector& inspector) {
    RequireNoTargetConnections(inspector);
    inspector.hasActiveDebugSession = false;
}

void UpdateTargetListing(RemoteInspector& inspector, const RemoteControllableTarget& target) {
    RefPtr<Object> listing = ListingForTarget(target);
    if (!listing) return;
    ListingMap(inspector.targetListings).Add(target.identifier).listing = std::move(listing);
    PushListingsSoon(inspector);
}

void UpdateTargetListing(RemoteInspector& inspector, unsigned identifier) {
    if (const RemoteTargetEntry* entry = TargetMap(inspector.targets).Find(identifier)) UpdateTargetListing(inspector, *entry->target);
}

bool UpdateTargetMap(RemoteInspector& inspector, RemoteControllableTarget& target) {
    const unsigned identifier = target.identifier;
    if (!identifier) return false;
    TargetMap(inspector.targets).Add(identifier).target = &target;
    if (RefPtr<Object> listing = ListingForTarget(target)) ListingMap(inspector.targetListings).Add(identifier).listing = std::move(listing);
    else ListingMap(inspector.targetListings).Remove(identifier);
    return true;
}

template<typename T>
T ReadClientTable(const RemoteInspectorClient* client) {
    RemoteInspectorClient copy{};
    T table{};
    if (!GuestCopyIn_nid_no_patch(&copy, client, sizeof(copy)) || !copy.vtable ||
        !GuestCopyIn_nid_no_patch(&table, copy.vtable, sizeof(table))) {
        throw std::invalid_argument("unreadable Inspector::RemoteInspector client table");
    }
    return table;
}

template<typename Method>
Method ClientCallback(Method method) {
    if (!GuestExecutableAddress_nid_no_patch(reinterpret_cast<std::uintptr_t>(method)))
        throw std::invalid_argument("invalid Inspector::RemoteInspector client callback");
    return method;
}

auto ClientCloseMethod(const RemoteInspectorClient* client) {
    if (IsWebKit610()) return ClientCallback(ReadClientTable<RemoteInspectorClientVtable610>(client).closeAutomationSession);
    return ClientCallback(ReadClientTable<RemoteInspectorClientVtable613>(client).closeAutomationSession);
}

RemoteInspectorClientVtable ClientGetters(const RemoteInspectorClient* client) {
    const auto table = ReadClientTable<RemoteInspectorClientVtable>(client);
    ClientCallback(table.remoteAutomationAllowed);
    ClientCallback(table.browserName);
    ClientCallback(table.browserVersion);
    return table;
}

void UpdateClientCapabilities(RemoteInspector& inspector) {
    const Locker locker(inspector.mutex);
    const RemoteInspectorClient* client = inspector.client;
    if (!client) return inspector.clientCapabilities.Reset();
    const auto vtable = ClientGetters(client);
    inspector.clientCapabilities.Set(ClientCapabilities{vtable.remoteAutomationAllowed(client), vtable.browserName(client), vtable.browserVersion(client)});
}

void Start(RemoteInspector& inspector) {
    const Locker locker(inspector.mutex);
    inspector.enabled = true;
}

void CloseAutomationSession(RemoteInspectorClient& client) {
    const auto closeSession = ClientCloseMethod(&client);
    closeSession(&client);
}

void Stop(RemoteInspector& inspector) {
    if (!inspector.enabled) return;
    RequireNoTargetConnections(inspector);
    inspector.enabled = false;
    inspector.pushScheduled = false;
    inspector.readyToPushListings = false;
    if (inspector.client) CloseAutomationSession(*inspector.client);
    UpdateHasActiveDebugSession(inspector);
    inspector.automaticInspectionPaused = false;
}

void FinishAutomaticInspection(RemoteInspector& inspector, unsigned identifier) {
    if (identifier == inspector.automaticInspectionCandidate) inspector.automaticInspectionPaused = false;
}

void APS5_VABI DidReceive(RemoteInspector*, void*, unsigned, void*) {
    NotImplemented_nid_no_patch(__func__);
}

void APS5_VABI DidClose(RemoteInspector*, void*, unsigned) {
    NotImplemented_nid_no_patch(__func__);
}

void* APS5_VABI DispatchMap(RemoteInspector*) {
    NotImplemented_nid_no_patch(__func__);
}

void APS5_VABI IgnoreWakeUpRequest(RemoteInspectorClient*) {}

void APS5_VABI DestroyServer(RemoteInspectorServer*) {}

void APS5_VABI DeleteServer(RemoteInspectorServer* self) {
    _ZdlPvm_nid_postfix(self, sizeof(RemoteInspectorServer));
}

OptionalConnectionId APS5_VABI AcceptConnection(RemoteInspectorServer*, void*, int) {
    NotImplemented_nid_no_patch(__func__);
}

void APS5_VABI IgnoreStatus(RemoteInspectorServer*, void*, unsigned, std::uint8_t) {}

template<typename TSlot, typename TFunction>
TSlot Slot(TFunction function) {
    return reinterpret_cast<TSlot>(reinterpret_cast<void*>(function));
}

template<typename TSlot>
TSlot PureVirtual() {
    return Slot<TSlot>(&__cxa_pure_virtual_nid_postfix);
}

template<typename TVtable>
struct VtableStorage {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    TVtable dispatch;
};

const VtableStorage<RemoteInspectorVtable> InspectorVtable = {0, nullptr, {
    &_ZN9Inspector15RemoteInspectorD1Ev,
    &_ZN9Inspector15RemoteInspectorD0Ev,
    &DidReceive,
    &DidClose,
    &DispatchMap}};

const VtableStorage<RemoteInspectorServerVtable> ServerVtable = {0, nullptr, {
    &DestroyServer,
    &DeleteServer,
    &AcceptConnection,
    &IgnoreStatus}};

const RemoteInspectorClientVtable ClientCalls = {
    Slot<decltype(RemoteInspectorClientVtable::completeDestructor)>(&_ZN9Inspector15RemoteInspector6ClientD1Ev),
    &_ZN9Inspector15RemoteInspector6ClientD0Ev,
    PureVirtual<decltype(RemoteInspectorClientVtable::remoteAutomationAllowed)>(),
    &_ZNK9Inspector15RemoteInspector6Client11browserNameEv,
    &_ZNK9Inspector15RemoteInspector6Client14browserVersionEv,
    PureVirtual<decltype(RemoteInspectorClientVtable::requestAutomationSession)>()};

const VtableStorage<RemoteInspectorClientVtable610> ClientVtable610 = {0, nullptr, {
    ClientCalls,
    PureVirtual<decltype(RemoteInspectorClientVtable610::closeAutomationSession)>()}};

const VtableStorage<RemoteInspectorClientVtable613> ClientVtable613 = {0, nullptr, {
    ClientCalls,
    &IgnoreWakeUpRequest,
    PureVirtual<decltype(RemoteInspectorClientVtable613::closeAutomationSession)>()}};

}  // namespace

namespace NKWebKit::InspectorAbi {

RemoteInspector& RemoteInspectorSingleton() {
    static union Storage {
        RemoteInspector inspector;
        Storage() { _ZN9Inspector15RemoteInspectorC1Ev(&inspector); }
        ~Storage() {}
    } storage;
    return storage.inspector;
}

}  // namespace NKWebKit::InspectorAbi

namespace {

void* SharedInspector() {
    return &NKWebKit::InspectorAbi::RemoteInspectorSingleton();
}

void SetInspectorClient(void* self, void* client) {
    if (!self || reinterpret_cast<std::uintptr_t>(self) % alignof(RemoteInspector) ||
        !GuestReadable_nid_no_patch(self, sizeof(RemoteInspector)) || !GuestWritable_nid_no_patch(self, sizeof(RemoteInspector)))
        throw std::invalid_argument("invalid Inspector::RemoteInspector object");
    auto& inspector = *static_cast<RemoteInspector*>(self);
    auto* guest = static_cast<RemoteInspectorClient*>(client);
    if (guest) {
        ClientGetters(guest);
        ClientCloseMethod(guest);
    }
    {
        const Locker locker(inspector.mutex);
        inspector.client = guest;
    }
    _ZN9Inspector15RemoteInspector27clientCapabilitiesDidChangeEv(&inspector);
}

constexpr Jsc::RemoteInspectorBridge inspectorBridge{&SharedInspector, &SetInspectorClient};

struct InspectorBridgeRegistration {
    InspectorBridgeRegistration() {
        RegisterRemoteInspectorBridge_nid_no_patch(&inspectorBridge);
    }

    ~InspectorBridgeRegistration() {
        RegisterRemoteInspectorBridge_nid_no_patch(nullptr);
    }
};

const InspectorBridgeRegistration inspectorBridgeRegistration{};

}

extern "C" {

void APS5_VABI _ZN9Inspector15RemoteInspector13startDisabledEv() {
    startEnabled = false;
}

void APS5_VABI _ZN9Inspector15RemoteInspectorC2Ev(RemoteInspector* self) {
    Start(*new (&Checked(self)) RemoteInspector{&InspectorVtable.dispatch});
}

void APS5_VABI _ZN9Inspector15RemoteInspectorC1Ev(RemoteInspector* self) {
    _ZN9Inspector15RemoteInspectorC2Ev(self);
}

void APS5_VABI _ZN9Inspector15RemoteInspectorD2Ev(RemoteInspector* self) {
    RemoteInspector& inspector = Checked(self);
    RequireNoTargetConnections(inspector);
    if (inspector.parsers) NotImplemented_nid_no_patch(__func__);
    ListingMap(inspector.targetListings).Destroy();
    TargetMap(inspector.targets).Destroy();
    inspector.~RemoteInspector();
}

void APS5_VABI _ZN9Inspector15RemoteInspectorD0Ev(RemoteInspector* self) {
    _ZN9Inspector15RemoteInspectorD2Ev(self);
    _ZdlPvm_nid_postfix(self, sizeof(RemoteInspector));
}

bool APS5_VABI _ZNK9Inspector15RemoteInspector7enabledEv(const RemoteInspector* self) {
    return Checked(self).enabled;
}

bool APS5_VABI _ZNK9Inspector15RemoteInspector21hasActiveDebugSessionEv(const RemoteInspector* self) {
    return Checked(self).hasActiveDebugSession;
}

void APS5_VABI _ZN9Inspector15RemoteInspector5startEv(RemoteInspector* self) {
    Start(Checked(self));
}

void APS5_VABI _ZN9Inspector15RemoteInspector4stopEv(RemoteInspector* self) {
    RemoteInspector& inspector = Checked(self);
    const Locker locker(inspector.mutex);
    Stop(inspector);
}

void APS5_VABI _ZN9Inspector15RemoteInspector12stopInternalENS0_10StopSourceE(RemoteInspector* self, StopSource) {
    Stop(Checked(self));
}

unsigned APS5_VABI _ZN9Inspector15RemoteInspector29nextAvailableTargetIdentifierEv(RemoteInspector* self) {
    return NextAvailableTargetIdentifier(Checked(self));
}

void APS5_VABI _ZN9Inspector15RemoteInspector14registerTargetEPNS_24RemoteControllableTargetE(RemoteInspector* self, RemoteControllableTarget* target) {
    RemoteInspector& inspector = Checked(self);
    RemoteControllableTarget& registered = Checked(target);
    const Locker locker(inspector.mutex);
    const unsigned identifier = NextAvailableTargetIdentifier(inspector);
    registered.identifier = identifier;
    TargetMap(inspector.targets).Add(identifier).target = target;
    if (RefPtr<Object> listing = ListingForTarget(registered)) ListingMap(inspector.targetListings).Add(identifier).listing = std::move(listing);
    PushListingsSoon(inspector);
}

void APS5_VABI _ZN9Inspector15RemoteInspector16unregisterTargetEPNS_24RemoteControllableTargetE(RemoteInspector* self, RemoteControllableTarget* target) {
    RemoteInspector& inspector = Checked(self);
    const Locker locker(inspector.mutex);
    const unsigned identifier = Checked(target).identifier;
    if (!identifier) return;
    RequireNoTargetConnections(inspector);
    TargetMap(inspector.targets).Remove(identifier);
    ListingMap(inspector.targetListings).Remove(identifier);
    PushListingsSoon(inspector);
}

void APS5_VABI _ZN9Inspector15RemoteInspector12updateTargetEPNS_24RemoteControllableTargetE(RemoteInspector* self, RemoteControllableTarget* target) {
    RemoteInspector& inspector = Checked(self);
    const Locker locker(inspector.mutex);
    if (UpdateTargetMap(inspector, Checked(target))) PushListingsSoon(inspector);
}

bool APS5_VABI _ZN9Inspector15RemoteInspector15updateTargetMapEPNS_24RemoteControllableTargetE(RemoteInspector* self, RemoteControllableTarget* target) {
    return UpdateTargetMap(Checked(self), Checked(target));
}

void APS5_VABI _ZN9Inspector15RemoteInspector34updateAutomaticInspectionCandidateEPNS_22RemoteInspectionTargetE(RemoteInspector* self, RemoteInspectionTarget* target) {
    _ZN9Inspector15RemoteInspector12updateTargetEPNS_24RemoteControllableTargetE(self, reinterpret_cast<RemoteControllableTarget*>(target));
}

void APS5_VABI _ZN9Inspector15RemoteInspector19updateTargetListingEj(RemoteInspector* self, unsigned targetIdentifier) {
    UpdateTargetListing(Checked(self), targetIdentifier);
}

void APS5_VABI _ZN9Inspector15RemoteInspector19updateTargetListingERKNS_24RemoteControllableTargetE(RemoteInspector* self, const RemoteControllableTarget& target) {
    UpdateTargetListing(Checked(self), target);
}

RefPtr<Object> APS5_VABI _ZNK9Inspector15RemoteInspector16listingForTargetERKNS_24RemoteControllableTargetE(const RemoteInspector*, const RemoteControllableTarget& target) {
    return ListingForTarget(target);
}

RefPtr<Object> APS5_VABI _ZNK9Inspector15RemoteInspector26listingForInspectionTargetERKNS_22RemoteInspectionTargetE(const RemoteInspector*, const RemoteInspectionTarget& target) {
    return ListingForInspectionTarget(target);
}

void APS5_VABI _ZN9Inspector15RemoteInspector16pushListingsSoonEv(RemoteInspector* self) {
    PushListingsSoon(Checked(self));
}

void APS5_VABI _ZN9Inspector15RemoteInspector15pushListingsNowEv(RemoteInspector* self) {
    const RemoteInspector& inspector = Checked(self);
    if (inspector.clientConnection.HasValue() && inspector.readyToPushListings) NotImplemented_nid_no_patch(__func__);
}

void APS5_VABI _ZN9Inspector15RemoteInspector19sendMessageToRemoteEjRKN3WTF6StringE(RemoteInspector* self, unsigned, const String&) {
    if (Checked(self).clientConnection.HasValue()) NotImplemented_nid_no_patch(__func__);
}

void APS5_VABI _ZN9Inspector15RemoteInspector19sendMessageToTargetEjPKc(RemoteInspector* self, unsigned, const char*) {
    RequireNoTargetConnections(Checked(self));
}

void APS5_VABI _ZN9Inspector15RemoteInspector27updateHasActiveDebugSessionEv(RemoteInspector* self) {
    UpdateHasActiveDebugSession(Checked(self));
}

void APS5_VABI _ZN9Inspector15RemoteInspector24updateClientCapabilitiesEv(RemoteInspector* self) {
    UpdateClientCapabilities(Checked(self));
}

void APS5_VABI _ZN9Inspector15RemoteInspector27clientCapabilitiesDidChangeEv(RemoteInspector* self) {
    RemoteInspector& inspector = Checked(self);
    UpdateClientCapabilities(inspector);
    PushListingsSoon(inspector);
}

void APS5_VABI _ZN9Inspector15RemoteInspector11setupFailedEj(RemoteInspector* self, unsigned targetIdentifier) {
    RemoteInspector& inspector = Checked(self);
    const Locker locker(inspector.mutex);
    FinishAutomaticInspection(inspector, targetIdentifier);
    UpdateHasActiveDebugSession(inspector);
    UpdateTargetListing(inspector, targetIdentifier);
    PushListingsSoon(inspector);
}

void APS5_VABI _ZN9Inspector15RemoteInspector14setupCompletedEj(RemoteInspector* self, unsigned targetIdentifier) {
    RemoteInspector& inspector = Checked(self);
    const Locker locker(inspector.mutex);
    FinishAutomaticInspection(inspector, targetIdentifier);
}

bool APS5_VABI _ZN9Inspector15RemoteInspector29waitingForAutomaticInspectionEj(RemoteInspector* self, unsigned) {
    return Checked(self).automaticInspectionPaused;
}

void APS5_VABI _ZN9Inspector15RemoteInspector6ClientC2Ev(RemoteInspectorClient* self) {
    RemoteInspectorClient& client = Checked(self);
    if (IsWebKit610()) client.vtable = &ClientVtable610.dispatch;
    else client.vtable = &ClientVtable613.dispatch;
}

void APS5_VABI _ZN9Inspector15RemoteInspector6ClientC2ERKS1_(RemoteInspectorClient* self, const RemoteInspectorClient*) {
    _ZN9Inspector15RemoteInspector6ClientC2Ev(self);
}

void APS5_VABI _ZN9Inspector15RemoteInspector6ClientD0Ev(RemoteInspectorClient*) {
    GuestFault_nid_no_patch(__func__);
}

String APS5_VABI _ZNK9Inspector15RemoteInspector6Client11browserNameEv(const RemoteInspectorClient*) {
    return String();
}

String APS5_VABI _ZNK9Inspector15RemoteInspector6Client14browserVersionEv(const RemoteInspectorClient*) {
    return String();
}

RemoteInspectorServer& APS5_VABI _ZN9Inspector21RemoteInspectorServer9singletonEv() {
    static RemoteInspectorServer server{&ServerVtable.dispatch, {0, false}};
    return server;
}

}
