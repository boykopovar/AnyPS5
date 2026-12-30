#include "prx/libSceJsc/include/Api.hpp"
#include "prx/libSceNKWebKit/tests/InspectorTestSupport.hpp"
#include "prx/libSceNKWebKit/tests/GuestPages.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include "prx/libSceNKWebKit/src/RemoteInspectorAbi.hpp"

#include <algorithm>
#include <array>
#include <barrier>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <thread>
#include <utility>

namespace {

using namespace InspectorTest;
using NKWebKit::ProgramWebKitVersion;
using NKWebKit::WebKitVersion;
using NKWebKit::InspectorAbi::RemoteAutomationTarget;
using NKWebKit::InspectorAbi::RemoteAutomationTargetVtable;
using NKWebKit::InspectorAbi::RemoteControllableTarget;
using NKWebKit::InspectorAbi::RemoteControllableTargetVtable;
using NKWebKit::InspectorAbi::RemoteInspectionTarget;
using NKWebKit::InspectorAbi::RemoteInspectionTarget616;
using NKWebKit::InspectorAbi::RemoteInspectionTargetVtable;
using NKWebKit::InspectorAbi::RemoteInspector;
using NKWebKit::InspectorAbi::RemoteInspectorClient;
using NKWebKit::InspectorAbi::RemoteInspectorClientVtable;
using NKWebKit::InspectorAbi::RemoteInspectorClientVtable610;
using NKWebKit::InspectorAbi::RemoteInspectorClientVtable613;
using NKWebKit::InspectorAbi::RemoteInspectorServer;
using NKWebKit::InspectorAbi::RemoteListingEntry;
using NKWebKit::InspectorAbi::RemoteTargetEntry;
using NKWebKit::InspectorAbi::RemoteTargetType;
using NKWebKit::InspectorAbi::StopSource;
using NKWebKit::JsonAbi::Object;
using NKWebKit::JsonAbi::RefPtr;

std::uint8_t InspectionOf(bool isAllowed) {
    return isAllowed != (ProgramWebKitVersion() == WebKitVersion::V616);
}

struct Page {
    RemoteInspectionTarget616 base{};
    RemoteTargetType type;
    std::string name{"plain"};
    std::string url{"about:blank"};
    bool hasDebugger{false};
    RemoteInspectionTargetVtable table{};

    explicit Page(RemoteTargetType kind = RemoteTargetType::Page, bool isAllowed = true) : type(kind) {
        _ZN9Inspector22RemoteInspectionTargetC2Ev(&base);
        table = *base.vtable;
        table.type = [](const RemoteControllableTarget* self) APS5_VABI { return Of(self).type; };
        table.name = [](const RemoteControllableTarget* self) APS5_VABI { return Make(Of(self).name); };
        table.url = [](const RemoteControllableTarget* self) APS5_VABI { return Make(Of(self).url); };
        table.hasLocalDebugger = [](const RemoteControllableTarget* self) APS5_VABI { return Of(self).hasDebugger; };
        base.vtable = &table;
        base.inspection = InspectionOf(isAllowed);
    }
    Page(const Page&) = delete;
    Page& operator=(const Page&) = delete;

    static const Page& Of(const RemoteControllableTarget* self) { return *reinterpret_cast<const Page*>(self); }
    RemoteControllableTarget* Target() { return reinterpret_cast<RemoteControllableTarget*>(&base); }
    std::string Listing() const {
        const char* typeName = type == RemoteTargetType::WebPage ? "web-page" : type == RemoteTargetType::Page ? "page" : type == RemoteTargetType::JavaScript ? "javascript" : nullptr;
        const std::string address = ",\"url\":\"" + url + "\"";
        const bool isAddressSecond = ProgramWebKitVersion() != WebKitVersion::V610;
        return "{\"name\":\"" + name + "\"" + (isAddressSecond ? address : "") + ",\"targetID\":" + std::to_string(static_cast<int>(base.identifier)) + ",\"hasLocalDebugger\":" + (hasDebugger ? "true" : "false") + (isAddressSecond ? "" : address) + (typeName ? std::string(",\"type\":\"") + typeName + "\"}" : "}");
    }
};

struct Automation {
    RemoteAutomationTarget base{};
    std::string name{"session"};
    RemoteAutomationTargetVtable table{};

    Automation() {
        _ZN9Inspector22RemoteAutomationTargetC2Ev(&base);
        table = *base.vtable;
        table.name = [](const RemoteControllableTarget* self) APS5_VABI { return Make(reinterpret_cast<const Automation*>(self)->name); };
        base.vtable = &table;
    }
    Automation(const Automation&) = delete;
    Automation& operator=(const Automation&) = delete;

    RemoteControllableTarget* Target() { return reinterpret_cast<RemoteControllableTarget*>(&base); }
    std::string Listing() const {
        return "{\"type\":\"automation\",\"name\":\"" + name + "\",\"targetID\":" + std::to_string(base.identifier) + ",\"isPaired\":" + (base.isPaired ? "true" : "false") + "}";
    }
};

struct Client {
    RemoteInspectorClient base{};
    RemoteInspector* inspector{nullptr};
    std::string calls;
    bool isAllowed{true};
    std::string name{"browser"};
    std::string version{"11"};
    RemoteInspectorClientVtable610 table610{};
    RemoteInspectorClientVtable613 table613{};

    Client() {
        _ZN9Inspector15RemoteInspector6ClientC2Ev(&base);
        if (ProgramWebKitVersion() == WebKitVersion::V610) Install(table610);
        else Install(table613);
    }

    template<typename TVtable>
    void Install(TVtable& table) {
        table = *static_cast<const TVtable*>(base.vtable);
        table.remoteAutomationAllowed = [](const RemoteInspectorClient* self) APS5_VABI { return Of(self, 'a').isAllowed; };
        table.browserName = [](const RemoteInspectorClient* self) APS5_VABI { return Make(Of(self, 'n').name); };
        table.browserVersion = [](const RemoteInspectorClient* self) APS5_VABI { return Make(Of(self, 'v').version); };
        table.closeAutomationSession = [](RemoteInspectorClient* self) APS5_VABI {
            const Client& client = Of(self, 'c');
            Require(!client.inspector->enabled && !client.inspector->pushScheduled && !client.inspector->readyToPushListings);
            Require(client.inspector->hasActiveDebugSession);
        };
        base.vtable = &table;
    }
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    static const Client& Of(const RemoteInspectorClient* self, char call) {
        Client& client = *reinterpret_cast<Client*>(const_cast<RemoteInspectorClient*>(self));
        Require(client.inspector->mutex.byte == 1);
        client.calls += call;
        return client;
    }
    std::string TakeCalls() { return std::exchange(calls, {}); }
};

struct Inspector {
    alignas(RemoteInspector) std::array<unsigned char, sizeof(RemoteInspector)> storage;

    Inspector() {
        storage.fill(0xA5);
        _ZN9Inspector15RemoteInspectorC1Ev(Get());
    }
    Inspector(const Inspector&) = delete;
    Inspector& operator=(const Inspector&) = delete;
    ~Inspector() {
        Require(!Get()->mutex.byte);
        _ZN9Inspector15RemoteInspectorD1Ev(Get());
    }
    RemoteInspector* Get() { return reinterpret_cast<RemoteInspector*>(storage.data()); }
    RemoteInspector* operator->() { return Get(); }

    void Register(RemoteControllableTarget* target) { _ZN9Inspector15RemoteInspector14registerTargetEPNS_24RemoteControllableTargetE(Get(), target); }
    void Unregister(RemoteControllableTarget* target) { _ZN9Inspector15RemoteInspector16unregisterTargetEPNS_24RemoteControllableTargetE(Get(), target); }
    void Update(RemoteControllableTarget* target) { _ZN9Inspector15RemoteInspector12updateTargetEPNS_24RemoteControllableTargetE(Get(), target); }
};

template<typename TEntry>
const TEntry* Find(const TEntry* table, unsigned identifier) {
    if (!table) return nullptr;
    const unsigned size = reinterpret_cast<const unsigned*>(table)[-1];
    for (unsigned i = 0; i < size; ++i) {
        if (table[i].identifier == identifier) return &table[i];
    }
    return nullptr;
}

template<typename TEntry>
unsigned Count(const TEntry* table) {
    return table ? reinterpret_cast<const unsigned*>(table)[-3] : 0;
}

std::string ListingOf(Inspector& inspector, unsigned identifier) {
    const RemoteListingEntry* entry = Find(inspector->targetListings, identifier);
    if (!entry) return "<missing>";
    Require(entry->listing->refCount == 1);
    return Serialize(entry->listing.Get());
}

void CheckConstruction() {
    context = "construction";
    using Construct = void (APS5_VABI*)(RemoteInspector*);
    const std::pair<Construct, Construct> pairs[] = {
        {&_ZN9Inspector15RemoteInspectorC1Ev, &_ZN9Inspector15RemoteInspectorD1Ev},
        {&_ZN9Inspector15RemoteInspectorC2Ev, &_ZN9Inspector15RemoteInspectorD2Ev}};
    for (const auto& [construct, destroy] : pairs) {
        alignas(RemoteInspector) unsigned char storage[144];
        std::memset(storage, 0xA5, sizeof(storage));
        RemoteInspector& inspector = *reinterpret_cast<RemoteInspector*>(storage);
        construct(&inspector);
        Require(std::all_of(storage + 136, storage + sizeof(storage), [](unsigned char byte) { return byte == 0xA5; }));
        Require(inspector.vtable && !reinterpret_cast<void* const*>(inspector.vtable)[-1] && !reinterpret_cast<void* const*>(inspector.vtable)[-2]);
        Require(!inspector.parsers && !inspector.parsersLock.byte && !inspector.mutex.byte);
        Require(!inspector.targets && !inspector.targetConnections && !inspector.targetListings);
        Require(!inspector.clientConnection.HasValue() && !inspector.readyToPushListings);
        Require(!inspector.backendCommandsPath.impl && !inspector.client && !inspector.clientCapabilities.HasValue());
        Require(inspector.nextAvailableTargetIdentifier == 1 && !inspector.notifyToken);
        Require(inspector.enabled && !inspector.hasActiveDebugSession && !inspector.pushScheduled);
        Require(!inspector.parentProcessIdentifier && !inspector.shouldSendParentProcessInformation);
        Require(!inspector.automaticInspectionEnabled && !inspector.automaticInspectionPaused && !inspector.automaticInspectionCandidate);
        inspector.backendCommandsPath = Make("path");
        destroy(&inspector);
    }
    RemoteInspector* heap = static_cast<RemoteInspector*>(_Znwm_nid_postfix(sizeof(RemoteInspector)));
    _ZN9Inspector15RemoteInspectorC1Ev(heap);
    Page page;
    _ZN9Inspector15RemoteInspector14registerTargetEPNS_24RemoteControllableTargetE(heap, page.Target());
    Require(guestAllocations.size() == 1);
    heap->vtable->deletingDestructor(heap);
    Require(guestAllocations.empty());
}

void CheckIdentifiers() {
    context = "identifiers";
    Inspector inspector;
    const auto next = [&inspector] { return _ZN9Inspector15RemoteInspector29nextAvailableTargetIdentifierEv(inspector.Get()); };
    Require(next() == 1 && next() == 2 && inspector->nextAvailableTargetIdentifier == 3);
    inspector->nextAvailableTargetIdentifier = std::numeric_limits<unsigned>::max() - 1;
    Require(next() == std::numeric_limits<unsigned>::max() - 1 && next() == 1);
    inspector->nextAvailableTargetIdentifier = 0;
    Require(next() == 1);
    inspector->nextAvailableTargetIdentifier = 1;
    Page first, second;
    inspector.Register(first.Target());
    inspector.Register(second.Target());
    Require(first.base.identifier == 1 && second.base.identifier == 2);
    inspector->nextAvailableTargetIdentifier = std::numeric_limits<unsigned>::max();
    Require(next() == 3);
}

void CheckListings() {
    context = "listings";
    for (const RemoteTargetType type : {RemoteTargetType::ITML, RemoteTargetType::JavaScript, RemoteTargetType::Page, RemoteTargetType::ServiceWorker, RemoteTargetType::WebPage}) {
        for (const bool isAllowed : {true, false}) {
            context = "listing " + std::to_string(static_cast<int>(type)) + " " + std::to_string(isAllowed);
            const bool isListed = isAllowed && type != RemoteTargetType::ServiceWorker;
            Inspector inspector;
            Page page(type, isAllowed);
            page.hasDebugger = type != RemoteTargetType::Page;
            inspector.Register(page.Target());
            Require(page.base.identifier == 1 && Count(inspector->targets) == 1 && Find(inspector->targets, 1)->target == page.Target());
            RequireText(ListingOf(inspector, 1), isListed ? page.Listing() : "<missing>");
            RequireText(Serialize(_ZNK9Inspector15RemoteInspector16listingForTargetERKNS_24RemoteControllableTargetE(inspector.Get(), *page.Target()).Get()), isListed ? page.Listing() : "<none>");
            RequireText(Serialize(_ZNK9Inspector15RemoteInspector26listingForInspectionTargetERKNS_22RemoteInspectionTargetE(inspector.Get(), page.base).Get()), isListed ? page.Listing() : "<none>");

            const std::string before = page.Listing();
            page.name = "changed";
            RequireText(ListingOf(inspector, 1), isListed ? before : "<missing>");
            inspector.Update(page.Target());
            RequireText(ListingOf(inspector, 1), isListed ? page.Listing() : "<missing>");
            page.name = "candidate";
            _ZN9Inspector15RemoteInspector34updateAutomaticInspectionCandidateEPNS_22RemoteInspectionTargetE(inspector.Get(), &page.base);
            RequireText(ListingOf(inspector, 1), isListed ? page.Listing() : "<missing>");

            page.base.inspection = InspectionOf(false);
            _ZN9Inspector15RemoteInspector19updateTargetListingEj(inspector.Get(), 1);
            RequireText(ListingOf(inspector, 1), isListed ? page.Listing() : "<missing>");
            Require(_ZN9Inspector15RemoteInspector15updateTargetMapEPNS_24RemoteControllableTargetE(inspector.Get(), page.Target()));
            Require(ListingOf(inspector, 1) == "<missing>" && Count(inspector->targetListings) == 0);
            page.base.inspection = InspectionOf(true);
            page.url = "again";
            _ZN9Inspector15RemoteInspector19updateTargetListingERKNS_24RemoteControllableTargetE(inspector.Get(), *page.Target());
            RequireText(ListingOf(inspector, 1), type == RemoteTargetType::ServiceWorker ? "<missing>" : page.Listing());
            page.url = "identifier";
            _ZN9Inspector15RemoteInspector19updateTargetListingEj(inspector.Get(), 2);
            Require(type == RemoteTargetType::ServiceWorker || ListingOf(inspector, 1) != page.Listing());
            _ZN9Inspector15RemoteInspector19updateTargetListingEj(inspector.Get(), 1);
            RequireText(ListingOf(inspector, 1), type == RemoteTargetType::ServiceWorker ? "<missing>" : page.Listing());

            inspector.Unregister(page.Target());
            Require(!Count(inspector->targets) && !Count(inspector->targetListings));
            Require(page.base.identifier == 1);
            inspector.Unregister(page.Target());
        }
    }
    context = "automation listing";
    Inspector inspector;
    Automation automation;
    inspector.Register(automation.Target());
    RequireText(ListingOf(inspector, 1), "{\"type\":\"automation\",\"name\":\"session\",\"targetID\":1,\"isPaired\":false}");
    automation.base.isPaired = true;
    inspector.Update(automation.Target());
    RequireText(ListingOf(inspector, 1), "{\"type\":\"automation\",\"name\":\"session\",\"targetID\":1,\"isPaired\":true}");
}

void CheckMissingIdentifier() {
    context = "missing identifier";
    Inspector inspector;
    Page page;
    inspector.Update(page.Target());
    inspector.Unregister(page.Target());
    Require(!_ZN9Inspector15RemoteInspector15updateTargetMapEPNS_24RemoteControllableTargetE(inspector.Get(), page.Target()));
    Require(!inspector->targets && !inspector->targetListings);
    page.base.identifier = 0x80000001U;
    Require(_ZN9Inspector15RemoteInspector15updateTargetMapEPNS_24RemoteControllableTargetE(inspector.Get(), page.Target()));
    RequireText(ListingOf(inspector, 0x80000001U), "{\"name\":\"plain\",\"url\":\"about:blank\",\"targetID\":-2147483647,\"hasLocalDebugger\":false,\"type\":\"page\"}");
}

void CheckManyTargets() {
    Inspector inspector;
    std::vector<std::unique_ptr<Page>> pages;
    for (unsigned i = 0; i < 300; ++i) {
        context = "many targets " + std::to_string(i);
        pages.push_back(std::make_unique<Page>(RemoteTargetType::WebPage, i % 3 != 0));
        inspector.Register(pages.back()->Target());
        Require(pages.back()->base.identifier == i + 1 && Count(inspector->targets) == i + 1);
    }
    Require(Count(inspector->targetListings) == 200);
    for (unsigned i = 0; i < 300; i += 2) inspector.Unregister(pages[i]->Target());
    for (unsigned i = 0; i < 300; ++i) {
        const RemoteTargetEntry* entry = Find(inspector->targets, i + 1);
        Require(!entry == !(i % 2) && (!entry || entry->target == pages[i]->Target()));
        RequireText(ListingOf(inspector, i + 1), i % 2 && i % 3 ? pages[i]->Listing() : "<missing>");
    }
    Require(Count(inspector->targets) == 150 && Count(inspector->targetListings) == 100);
}

template<typename TEntry>
unsigned Size(const TEntry* table) {
    return table ? reinterpret_cast<const unsigned*>(table)[-1] : 0;
}

template<typename TEntry>
unsigned DeletedCount(const TEntry* table) {
    return table ? reinterpret_cast<const unsigned*>(table)[-4] : 0;
}

void CheckTableSizes() {
    Inspector inspector;
    std::vector<std::unique_ptr<Page>> pages;
    const std::pair<unsigned, unsigned> growth[] = {{1, 8}, {6, 16}, {12, 32}, {24, 64}, {48, 128}, {96, 256}, {192, 512}, {384, 1024}, {768, 2048}, {1024, 4096}};
    unsigned size = 0;
    for (unsigned count = 1; count <= 1024; ++count) {
        context = "growth " + std::to_string(count);
        pages.push_back(std::make_unique<Page>());
        inspector.Register(pages.back()->Target());
        for (const auto& [limit, next] : growth) {
            if (limit == count) size = next;
        }
        Require(Count(inspector->targets) == count && Size(inspector->targets) == size && Size(inspector->targetListings) == size);
        Require(!DeletedCount(inspector->targets));
    }
    const std::pair<unsigned, unsigned> reduction[] = {{682, 2048}, {341, 1024}, {170, 512}, {85, 256}, {42, 128}, {21, 64}, {10, 32}, {5, 16}, {2, 8}};
    unsigned deleted = 0;
    for (unsigned count = 1023; count > 0; --count) {
        context = "reduction " + std::to_string(count);
        inspector.Unregister(pages[1023 - count]->Target());
        ++deleted;
        for (const auto& [limit, next] : reduction) {
            if (limit != count) continue;
            size = next;
            deleted = 0;
        }
        Require(Count(inspector->targets) == count && Size(inspector->targets) == size && DeletedCount(inspector->targets) == deleted);
        Require(Find(inspector->targets, 1024)->target == pages[1023]->Target());
    }
}

void CheckDeletedBuckets() {
    context = "deleted buckets";
    Inspector inspector;
    Page first, second;
    inspector.Register(first.Target());
    inspector.Register(second.Target());
    Require(Count(inspector->targets) == 2 && !DeletedCount(inspector->targets));
    inspector.Unregister(first.Target());
    Require(Count(inspector->targets) == 1 && DeletedCount(inspector->targets) == 1);
    inspector->nextAvailableTargetIdentifier = 1;
    inspector.Register(first.Target());
    Require(Count(inspector->targets) == 2 && !DeletedCount(inspector->targets));

    Inspector churned;
    const unsigned deletedCounts[] = {0, 0, 1, 1, 1, 2, 3, 3, 3, 4, 4, 4, 4, 0, 1, 2, 2, 3, 3, 4, 4, 4, 0, 1};
    const unsigned buckets[] = {0, 0, 7, 7, 7, 6, 4, 4, 7, 1, 6, 6, 1, 3, 5, 2, 5, 6, 6, 7, 5, 7, 0, 7};
    for (unsigned i = 0; i < std::size(buckets); ++i) {
        context = "deleted buckets " + std::to_string(i);
        Page page;
        churned.Register(page.Target());
        Require(page.base.identifier == i + 1 && churned->targets[buckets[i]].identifier == i + 1 && churned->targets[buckets[i]].target == page.Target());
        Require(Count(churned->targets) == 1 && Size(churned->targets) == 8 && DeletedCount(churned->targets) == deletedCounts[i]);
        churned.Unregister(page.Target());
    }
}

void CheckThreads() {
    context = "threads";
    constexpr unsigned ThreadCount = 4;
    constexpr unsigned PageCount = 200;
    constexpr unsigned RoundCount = 60;
    Inspector inspector;
    std::vector<std::unique_ptr<Page>> pages;
    for (unsigned i = 0; i < ThreadCount * PageCount; ++i) pages.push_back(std::make_unique<Page>());
    std::barrier start(ThreadCount);
    std::vector<std::thread> threads;
    for (unsigned thread = 0; thread < ThreadCount; ++thread) {
        threads.emplace_back([&, thread] {
            const std::span own(pages.data() + thread * PageCount, PageCount);
            start.arrive_and_wait();
            for (unsigned round = 0; round < RoundCount; ++round) {
                for (const auto& page : own) inspector.Register(page->Target());
                for (const auto& page : own) inspector.Update(page->Target());
                if (round + 1 == RoundCount) break;
                for (const auto& page : own) inspector.Unregister(page->Target());
            }
        });
    }
    for (std::thread& thread : threads) thread.join();
    Require(!inspector->mutex.byte && Count(inspector->targets) == pages.size() && Count(inspector->targetListings) == pages.size());
    for (const auto& page : pages) {
        const RemoteTargetEntry* const entry = Find(inspector->targets, page->base.identifier);
        Require(entry && entry->target == page->Target());
        RequireText(ListingOf(inspector, page->base.identifier), page->Listing());
    }
}

void CheckReceivedState() {
    context = "received state";
    alignas(RemoteInspector) unsigned char storage[sizeof(RemoteInspector)];
    RemoteInspector& inspector = *reinterpret_cast<RemoteInspector*>(storage);
    _ZN9Inspector15RemoteInspectorC1Ev(&inspector);
    int foreign = 0;
    inspector.parsers = &foreign;
    RequireThrows<std::runtime_error>([&inspector] { _ZN9Inspector15RemoteInspectorD1Ev(&inspector); });
    RequireThrows<std::runtime_error>([&inspector] { _ZN9Inspector15RemoteInspectorD2Ev(&inspector); });
    inspector.parsers = nullptr;
    _ZN9Inspector15RemoteInspectorD2Ev(&inspector);
}

constexpr auto Singleton = &_ZN9Inspector15RemoteInspector9singletonEv;
constexpr auto SetClient = &_ZN9Inspector15RemoteInspector9setClientEPNS0_6ClientE;
constexpr auto ClientOf = &_ZNK9Inspector15RemoteInspector6clientEv;

void CheckSharedInspector() {
    context = "shared inspector bridge";
    auto* shared = static_cast<RemoteInspector*>(Singleton());
    Require(shared == &NKWebKit::InspectorAbi::RemoteInspectorSingleton() && shared->enabled);
    Client client;
    client.inspector = shared;
    SetClient(shared, &client.base);
    RequireText(client.TakeCalls(), "anv");
    Require(ClientOf(Singleton()) == reinterpret_cast<std::uintptr_t>(&client.base));
    Page page;
    _ZN9Inspector24RemoteControllableTarget4initEv(page.Target());
    const auto id = page.base.identifier;
    const auto* entry = Find(shared->targets, id);
    Require(id && entry && entry->target == page.Target());
    Require(Find(shared->targetListings, id));
    _ZN9Inspector22RemoteInspectionTargetD1Ev(&page.base);
    Require(!Find(shared->targets, id) && !Find(shared->targetListings, id));
    SetClient(shared, nullptr);
    Require(!ClientOf(shared) && !shared->clientCapabilities.HasValue() && client.TakeCalls().empty());
    _ZN9Inspector15RemoteInspector4stopEv(shared);
    Require(Singleton() == shared && !shared->enabled);
    _ZN9Inspector15RemoteInspector5startEv(shared);
    Require(Singleton() == shared && shared->enabled);
}

void CheckSetClient(std::uint32_t sdk) {
    context = "set client SDK " + std::to_string(sdk);
    ProgramSdkVersion::Set(sdk);
    const bool legacy = sdk && sdk < 0x06000000;
    GuestPages pages;
    Client client;
    Inspector inspector;
    client.inspector = inspector.Get();
    const auto size = legacy ? sizeof(RemoteInspectorClientVtable610) : sizeof(RemoteInspectorClientVtable613);
    auto* table = pages.LastBytes(size);
    RemoteInspectorClientVtable& prefix = legacy ? static_cast<RemoteInspectorClientVtable&>(client.table610)
                                                 : static_cast<RemoteInspectorClientVtable&>(client.table613);
    prefix.completeDestructor = prefix.deletingDestructor = [](RemoteInspectorClient*) APS5_VABI { Require(false); };
    const auto* original = client.base.vtable;
    client.base.vtable = reinterpret_cast<const RemoteInspectorClientVtable*>(table + sizeof(void*));
    std::memcpy(table + sizeof(void*), original, size - sizeof(void*));
    RequireThrows<std::invalid_argument>([&] { SetClient(inspector.Get(), &client.base); });
    Require(!inspector->client && !inspector->mutex.byte && client.calls.empty());
    std::memcpy(table, original, size);
    pages.MakeReadOnly();
    client.base.vtable = reinterpret_cast<const RemoteInspectorClientVtable*>(table);
    auto& capabilities = inspector->clientCapabilities;
    const auto& engaged = inspector.storage[legacy ? 80 : 104];
    SetClient(inspector.Get(), &client.base);
    RequireText(client.TakeCalls(), "anv");
    Require(ClientOf(inspector.Get()) == reinterpret_cast<std::uintptr_t>(&client.base));
    Require(!inspector->mutex.byte && !inspector->pushScheduled && capabilities.HasValue() && engaged == 1);
    Require(capabilities.Value().remoteAutomationAllowed);
    Require(Read(capabilities.Value().browserName.impl) == "browser" && Read(capabilities.Value().browserVersion.impl) == "11");
    const String keptName = capabilities.Value().browserName;
    Require(keptName.impl->refCount == 4);
    client.isAllowed = false;
    client.version = "12";
    _ZN9Inspector15RemoteInspector27clientCapabilitiesDidChangeEv(inspector.Get());
    RequireText(client.TakeCalls(), "anv");
    Require(!capabilities.Value().remoteAutomationAllowed && keptName.impl->refCount == 2);
    const String keptVersion = capabilities.Value().browserVersion;
    Require(Read(keptVersion.impl) == "12" && keptVersion.impl->refCount == 4);
    inspector->hasActiveDebugSession = inspector->readyToPushListings = inspector->pushScheduled = true;
    _ZN9Inspector15RemoteInspector4stopEv(inspector.Get());
    RequireText(client.TakeCalls(), "c");
    Require(!inspector->enabled && !inspector->hasActiveDebugSession && !inspector->mutex.byte);
    SetClient(inspector.Get(), nullptr);
    Require(!ClientOf(inspector.Get()) && !capabilities.HasValue() && !engaged && !inspector->mutex.byte);
    Require(client.TakeCalls().empty() && client.base.vtable == reinterpret_cast<const RemoteInspectorClientVtable*>(table) && keptVersion.impl->refCount == 2);
}

void CheckClientBridge() {
    for (const auto sdk : {0x01000000U, 0x02ffffffU, 0x03000000U, 0x05ffffffU, 0x06000000U, 0x09000000U, 0U})
        CheckSetClient(sdk);

    context = "set client during a connection";
    Client client;
    Inspector inspector;
    client.inspector = inspector.Get();
    inspector->clientConnection.Set(7);
    constexpr auto reason = "Inspector::RemoteInspector::pushListingsSoon with a connected client";
    RequireStop([&] { SetClient(inspector.Get(), &client.base); }, reason);
    RequireText(client.TakeCalls(), "anv");
    Require(!inspector->mutex.byte && !inspector->pushScheduled && inspector->client == &client.base && inspector->clientCapabilities.HasValue());
    RequireStop([&] { SetClient(inspector.Get(), nullptr); }, reason);
    Require(!inspector->mutex.byte && !inspector->client && !inspector->clientCapabilities.HasValue());
}

void CheckInvalidClients() {
    context = "invalid client";
    GuestPages pages;
    Inspector inspector;
    auto* guard = pages.LastBytes(0);
    RequireThrows<std::invalid_argument>([] { SetClient(nullptr, nullptr); });
    RequireThrows<std::invalid_argument>([&] { SetClient(guard, nullptr); });
    RequireThrows<std::invalid_argument>([&] { SetClient(inspector.Get(), guard); });
    RemoteInspectorClient bad{reinterpret_cast<const RemoteInspectorClientVtable*>(guard)};
    RequireThrows<std::invalid_argument>([&] { SetClient(inspector.Get(), &bad); });
    Client client;
    client.inspector = inspector.Get();
    const auto version = client.table613.browserVersion;
    client.table613.browserVersion = nullptr;
    RequireThrows<std::invalid_argument>([&] { SetClient(inspector.Get(), &client.base); });
    client.table613.browserVersion = version;
    client.table613.closeAutomationSession = nullptr;
    RequireThrows<std::invalid_argument>([&] { SetClient(inspector.Get(), &client.base); });
    Require(!inspector->client && !inspector->clientCapabilities.HasValue() && !inspector->mutex.byte && client.calls.empty());
}

void CheckClient() {
    context = "client";
    Inspector inspector;
    Client client;
    client.inspector = inspector.Get();
    auto& capabilities = inspector->clientCapabilities;
    const bool isWebKit610 = ProgramWebKitVersion() == WebKitVersion::V610;
    const unsigned char* bytes = inspector.storage.data() + 80;
    const unsigned char& flag = bytes[isWebKit610 ? 0 : 24];
    const unsigned char* value = bytes + (isWebKit610 ? 8 : 0);
    _ZN9Inspector15RemoteInspector24updateClientCapabilitiesEv(inspector.Get());
    Require(!capabilities.HasValue() && !flag);
    inspector->client = &client.base;
    _ZN9Inspector15RemoteInspector24updateClientCapabilitiesEv(inspector.Get());
    RequireText(client.TakeCalls(), "anv");
    Require(flag == 1 && value[0] == 1 && reinterpret_cast<const unsigned char*>(&capabilities.Value()) == value);
    Require(Read(capabilities.Value().browserName.impl) == "browser" && Read(capabilities.Value().browserVersion.impl) == "11");
    Require(capabilities.Value().browserName.impl->refCount == 2);
    const String kept = capabilities.Value().browserName;
    client.isAllowed = false;
    client.name = "other";
    client.version = "12";
    _ZN9Inspector15RemoteInspector27clientCapabilitiesDidChangeEv(inspector.Get());
    RequireText(client.TakeCalls(), "anv");
    Require(kept.impl->refCount == 2);
    Require(flag == 1 && !value[0]);
    Require(Read(capabilities.Value().browserName.impl) == "other" && Read(capabilities.Value().browserVersion.impl) == "12");
    Require(!inspector->pushScheduled);

    inspector->hasActiveDebugSession = inspector->pushScheduled = inspector->readyToPushListings = true;
    _ZN9Inspector15RemoteInspector4stopEv(inspector.Get());
    RequireText(client.TakeCalls(), "c");
    Require(!inspector->hasActiveDebugSession && !inspector->mutex.byte && flag);
    inspector->client = nullptr;
    _ZN9Inspector15RemoteInspector27clientCapabilitiesDidChangeEv(inspector.Get());
    Require(!capabilities.HasValue() && !flag && client.TakeCalls().empty());

    {
        Inspector destroyed;
        client.inspector = destroyed.Get();
        destroyed->client = &client.base;
        _ZN9Inspector15RemoteInspector24updateClientCapabilitiesEv(destroyed.Get());
        Require(destroyed->clientCapabilities.HasValue());
    }
    client.TakeCalls();

    alignas(8) unsigned char storage[16];
    std::memset(storage, 0xA5, sizeof(storage));
    RemoteInspectorClient* plain = reinterpret_cast<RemoteInspectorClient*>(storage);
    for (int i = 0; i < 2; ++i) {
        plain->vtable = nullptr;
        if (i) _ZN9Inspector15RemoteInspector6ClientC2ERKS1_(plain, &client.base);
        else _ZN9Inspector15RemoteInspector6ClientC2Ev(plain);
        Require(plain->vtable && plain->vtable != client.base.vtable && storage[8] == 0xA5);
        Require(!plain->vtable->browserName(plain).impl && !plain->vtable->browserVersion(plain).impl);
        if (isWebKit610) {
            RequireVtable(plain->vtable, {2, 5, 6}, 7);
        } else {
            static_cast<const RemoteInspectorClientVtable613*>(plain->vtable)->requestedDebuggablesToWakeUp(plain);
            RequireVtable(plain->vtable, {2, 5, 7}, 8);
        }
        RequireGuestFault([plain] { plain->vtable->deletingDestructor(plain); });
        plain->vtable->completeDestructor(plain);
    }
    RequireGuestFault([plain] { _ZN9Inspector15RemoteInspector6ClientD0Ev(plain); });
}

void CheckStartAndStop() {
    for (int source = 0; source < 3; ++source) {
        context = "stop " + std::to_string(source);
        Inspector inspector;
        const auto stop = [&inspector, source] {
            if (source) _ZN9Inspector15RemoteInspector12stopInternalENS0_10StopSourceE(inspector.Get(), static_cast<StopSource>(source - 1));
            else _ZN9Inspector15RemoteInspector4stopEv(inspector.Get());
        };
        Require(_ZNK9Inspector15RemoteInspector7enabledEv(inspector.Get()) && !_ZNK9Inspector15RemoteInspector21hasActiveDebugSessionEv(inspector.Get()));
        inspector->hasActiveDebugSession = inspector->pushScheduled = inspector->readyToPushListings = true;
        Require(_ZNK9Inspector15RemoteInspector21hasActiveDebugSessionEv(inspector.Get()));
        stop();
        Require(!_ZNK9Inspector15RemoteInspector7enabledEv(inspector.Get()) && !_ZNK9Inspector15RemoteInspector21hasActiveDebugSessionEv(inspector.Get()));
        Require(!inspector->pushScheduled && !inspector->readyToPushListings);
        inspector->hasActiveDebugSession = inspector->pushScheduled = inspector->readyToPushListings = true;
        stop();
        Require(inspector->hasActiveDebugSession && inspector->pushScheduled && inspector->readyToPushListings);
        _ZN9Inspector15RemoteInspector5startEv(inspector.Get());
        Require(inspector->enabled && inspector->hasActiveDebugSession && inspector->pushScheduled);
        _ZN9Inspector15RemoteInspector5startEv(inspector.Get());
        Require(inspector->enabled);
        _ZN9Inspector15RemoteInspector27updateHasActiveDebugSessionEv(inspector.Get());
        Require(!inspector->hasActiveDebugSession && inspector->pushScheduled);
    }
}

void CheckSetup() {
    context = "setup";
    Inspector inspector;
    Page page, hidden(RemoteTargetType::Page, false);
    inspector.Register(page.Target());
    inspector.Register(hidden.Target());
    page.name = hidden.name = "later";
    for (unsigned identifier : {0U, 1U, 2U, 3U}) {
        inspector->hasActiveDebugSession = true;
        _ZN9Inspector15RemoteInspector14setupCompletedEj(inspector.Get(), identifier);
        Require(inspector->hasActiveDebugSession && !_ZN9Inspector15RemoteInspector29waitingForAutomaticInspectionEj(inspector.Get(), identifier));
        _ZN9Inspector15RemoteInspector19sendMessageToTargetEjPKc(inspector.Get(), identifier, "text");
        _ZN9Inspector15RemoteInspector19sendMessageToRemoteEjRKN3WTF6StringE(inspector.Get(), identifier, Make("text"));
        if (!identifier) continue;
        _ZN9Inspector15RemoteInspector11setupFailedEj(inspector.Get(), identifier);
        Require(!inspector->hasActiveDebugSession);
        RequireText(ListingOf(inspector, 1), page.Listing());
        Require(ListingOf(inspector, 2) == "<missing>");
    }
}

void CheckAutomaticInspection() {
    context = "automatic inspection";
    using Finish = void (APS5_VABI*)(RemoteInspector*, unsigned);
    const auto waiting = &_ZN9Inspector15RemoteInspector29waitingForAutomaticInspectionEj;
    Inspector inspector;
    unsigned words[34];
    for (const Finish finish : {static_cast<Finish>(&_ZN9Inspector15RemoteInspector14setupCompletedEj), static_cast<Finish>(&_ZN9Inspector15RemoteInspector11setupFailedEj)}) {
        for (const unsigned candidate : {0U, 1U, 7U, 0xffffffffU}) {
            for (const unsigned identifier : {0U, 1U, 2U, 7U, 0xffffffffU}) {
                if (identifier == 0xffffffffU || !identifier) {
                    if (finish != &_ZN9Inspector15RemoteInspector14setupCompletedEj) continue;
                }
                inspector.storage[130] = 1;
                inspector->automaticInspectionCandidate = candidate;
                std::memcpy(words, inspector.Get(), sizeof(words));
                Require(words[33] == candidate);
                inspector->mutex.byte = 1;
                Require(waiting(inspector.Get(), identifier) && waiting(inspector.Get(), candidate));
                inspector->mutex.byte = 0;
                finish(inspector.Get(), identifier);
                Require(waiting(inspector.Get(), identifier) == (identifier != candidate) && inspector.storage[130] == (identifier != candidate));
                Require(inspector->automaticInspectionCandidate == candidate);
            }
        }
    }
    inspector->automaticInspectionPaused = true;
    inspector->enabled = false;
    _ZN9Inspector15RemoteInspector4stopEv(inspector.Get());
    Require(inspector->automaticInspectionPaused);
    inspector->enabled = true;
    _ZN9Inspector15RemoteInspector4stopEv(inspector.Get());
    Require(!inspector->automaticInspectionPaused);

    RemoteInspector& shared = NKWebKit::InspectorAbi::RemoteInspectorSingleton();
    Page page;
    page.base.identifier = 40;
    shared.automaticInspectionPaused = true;
    shared.automaticInspectionCandidate = 40;
    RequireThrows<std::runtime_error>([&page] { page.table.pauseWaitingForAutomaticInspection(page.Target()); });
    page.table.unpauseForInitializedInspector(page.Target());
    Require(!shared.automaticInspectionPaused);
    page.table.pauseWaitingForAutomaticInspection(page.Target());
    shared.automaticInspectionCandidate = 0;
}

void CheckConnectedClient() {
    context = "connected client";
    Inspector inspector;
    _ZN9Inspector15RemoteInspector16pushListingsSoonEv(inspector.Get());
    _ZN9Inspector15RemoteInspector15pushListingsNowEv(inspector.Get());
    Require(!inspector->pushScheduled);
    inspector->readyToPushListings = true;
    _ZN9Inspector15RemoteInspector15pushListingsNowEv(inspector.Get());
    inspector->clientConnection.Set(7);
    const bool isWebKit610 = ProgramWebKitVersion() == WebKitVersion::V610;
    const unsigned char* bytes = inspector.storage.data() + (isWebKit610 ? 48 : 52);
    const unsigned char* value = inspector.storage.data() + (isWebKit610 ? 52 : 48);
    Require(bytes[0] == 1 && value[0] == 7 && !value[1] && !value[2] && !value[3]);
    RequireThrows<std::runtime_error>([&inspector] { _ZN9Inspector15RemoteInspector15pushListingsNowEv(inspector.Get()); });
    RequireThrows<std::runtime_error>([&inspector] { _ZN9Inspector15RemoteInspector16pushListingsSoonEv(inspector.Get()); });
    Require(!inspector->pushScheduled && !inspector->mutex.byte);
    inspector->pushScheduled = true;
    _ZN9Inspector15RemoteInspector16pushListingsSoonEv(inspector.Get());
    inspector->readyToPushListings = false;
    _ZN9Inspector15RemoteInspector15pushListingsNowEv(inspector.Get());
    Page page;
    inspector.Register(page.Target());
    RequireText(ListingOf(inspector, 1), page.Listing());
}

void CheckWebKitVersions() {
    for (const std::uint32_t version : {0x03000000U, 0x04500000U, 0x05500000U, 0x06000000U, 0x09000000U, 0U}) {
        ProgramSdkVersion::Set(version);
        CheckClient();
        CheckListings();
        CheckConnectedClient();
    }
}

void CheckControllableTarget() {
    context = "controllable target";
    RemoteControllableTarget first{}, second{};
    first.identifier = second.identifier = 9;
    _ZN9Inspector24RemoteControllableTargetC2Ev(&first);
    Require(first.vtable && !first.identifier);
    RequireVtable(first.vtable, {2, 3, 4, 5, 6}, 7);
    first.identifier = 5;
    _ZN9Inspector24RemoteControllableTargetC2ERKS0_(&second, &first);
    Require(second.vtable == first.vtable && second.identifier == 5);
    first.identifier = 6;
    second.vtable = nullptr;
    Require(&_ZN9Inspector24RemoteControllableTargetaSERKS0_(&second, &first) == &second && second.identifier == 6 && !second.vtable);
    first.identifier = second.identifier = 0;
    first.vtable->completeDestructor(&first);
    _ZN9Inspector24RemoteControllableTargetD2Ev(&second);
    Require(second.vtable == first.vtable);
    RequireGuestFault([&first] { first.vtable->deletingDestructor(&first); });
    RequireGuestFault([&first] { _ZN9Inspector24RemoteControllableTargetD0Ev(&first); });
}

void CheckInspectionTarget() {
    context = "inspection target";
    alignas(RemoteInspectionTarget) unsigned char storage[2][sizeof(RemoteInspectionTarget)];
    std::memset(storage, 0xA5, sizeof(storage));
    RemoteInspectionTarget& first = *reinterpret_cast<RemoteInspectionTarget*>(storage[0]);
    RemoteInspectionTarget& second = *reinterpret_cast<RemoteInspectionTarget*>(storage[1]);
    _ZN9Inspector22RemoteInspectionTargetC2Ev(&first);
    Require(first.vtable && !first.identifier && !storage[0][12] && storage[0][13] == 0xA5);
    first.identifier = 5;
    storage[0][12] = 1;
    const RemoteInspectionTargetVtable* vtable = first.vtable;
    first.vtable = nullptr;
    _ZN9Inspector22RemoteInspectionTargetC2ERKS0_(&second, &first);
    Require(second.vtable == vtable && second.identifier == 5 && second.inspection == 1 && storage[1][13] == 0xA5);
    first.identifier = 6;
    first.inspection = 0;
    storage[1][13] = 0x5A;
    Require(&_ZN9Inspector22RemoteInspectionTargetaSERKS0_(&second, &first) == &second);
    Require(second.vtable == vtable && second.identifier == 6 && !second.inspection && storage[1][13] == 0x5A);
    first.vtable = vtable;
    RemoteControllableTarget* base = reinterpret_cast<RemoteControllableTarget*>(&first);
    RequireVtable(vtable, {2, 3, 4, 6, 9}, 14);
    Require(!vtable->name(base).impl && !vtable->url(base).impl && !vtable->automaticInspectionAllowed(base));
    vtable->setIndicating(base, true);
    vtable->pauseWaitingForAutomaticInspection(base);
    vtable->unpauseForInitializedInspector(base);
    RequireGuestFault([&] { vtable->deletingDestructor(base); });
    first.identifier = second.identifier = 0;
    vtable->completeDestructor(base);
    Require(static_cast<const void*>(first.vtable) != vtable);
    _ZN9Inspector22RemoteInspectionTargetD2Ev(&second);

    for (const bool isAllowed : {true, false}) {
        for (const bool hasDebugger : {false, true}) {
            Page page(RemoteTargetType::Page, isAllowed);
            page.hasDebugger = hasDebugger;
            Require(page.table.remoteControlAllowed(page.Target()) == (hasDebugger || isAllowed));
        }
    }
}

void CheckInspectionTargetVersions() {
    for (const std::uint32_t version : {0x05000000u, 0x08000000u, 0x08ffffffu, 0x09000000u, 0x13400000u}) {
        context = "inspection target of " + std::to_string(version);
        ProgramSdkVersion::Set(version);
        const bool isNew = version >= 0x09000000;
        alignas(RemoteInspectionTarget616) unsigned char storage[2][sizeof(RemoteInspectionTarget616)];
        std::memset(storage, 0xA5, sizeof(storage));
        RemoteInspectionTarget616& first = *reinterpret_cast<RemoteInspectionTarget616*>(storage[0]);
        RemoteInspectionTarget616& second = *reinterpret_cast<RemoteInspectionTarget616*>(storage[1]);
        _ZN9Inspector22RemoteInspectionTargetC2Ev(&first);
        const RemoteInspectionTargetVtable* vtable = first.vtable;
        Require(storage[0][12] == isNew && storage[0][13] == 0xA5 && storage[0][16] == 0xA5 && storage[0][20] == (isNew ? 0 : 0xA5) && storage[0][21] == 0xA5);
        first.identifier = 5;
        first.inspection = 2;
        first.presentingApplication = {77, true};
        first.vtable = nullptr;
        _ZN9Inspector22RemoteInspectionTargetC2ERKS0_(&second, &first);
        Require(second.vtable == vtable && second.identifier == 5 && second.inspection == 2);
        Require(isNew ? second.presentingApplication.value == 77 && storage[1][20] == 1 : storage[1][16] == 0xA5 && storage[1][20] == 0xA5);
        first.identifier = 6;
        first.inspection = 0;
        first.presentingApplication = {78, false};
        Require(&_ZN9Inspector22RemoteInspectionTargetaSERKS0_(&second, &first) == &second);
        Require(second.vtable == vtable && second.identifier == 6 && !second.inspection);
        Require(storage[1][20] == (isNew ? 0 : 0xA5));

        for (const std::uint8_t inspection : {0, 1, 2}) {
            const bool isAllowed = isNew ? inspection == 0 : inspection != 0;
            for (const bool hasDebugger : {false, true}) {
                Inspector inspector;
                Page page;
                page.base.inspection = inspection;
                page.hasDebugger = hasDebugger;
                Require(page.table.remoteControlAllowed(page.Target()) == (hasDebugger || isAllowed));
                inspector.Register(page.Target());
                RequireText(ListingOf(inspector, 1), isAllowed ? page.Listing() : "<missing>");
                inspector.Unregister(page.Target());
            }
        }
    }
    ProgramSdkVersion::Set(0);
}

void CheckAutomationTarget() {
    context = "automation target";
    RemoteInspector& shared = NKWebKit::InspectorAbi::RemoteInspectorSingleton();
    alignas(RemoteAutomationTarget) unsigned char storage[sizeof(RemoteAutomationTarget)];
    std::memset(storage, 0xA5, sizeof(storage));
    RemoteAutomationTarget& target = *reinterpret_cast<RemoteAutomationTarget*>(storage);
    RemoteControllableTarget* base = reinterpret_cast<RemoteControllableTarget*>(&target);
    _ZN9Inspector22RemoteAutomationTargetC2Ev(&target);
    const RemoteAutomationTargetVtable* vtable = target.vtable;
    Require(!target.identifier && !target.isPaired && !storage[13] && storage[14] == 0xA5);
    RequireVtable(vtable, {2, 3, 6, 7}, 8);
    Require(vtable->type(base) == RemoteTargetType::Automation && vtable->remoteControlAllowed(base));
    RequireGuestFault([&] { vtable->deletingDestructor(base); });
    RequireGuestFault([&] { _ZN9Inspector22RemoteAutomationTargetD0Ev(&target); });
    vtable->completeDestructor(base);
    Require(static_cast<const void*>(target.vtable) != vtable);
    _ZN9Inspector22RemoteAutomationTargetC2Ev(&target);
    _ZN9Inspector22RemoteAutomationTargetD2Ev(&target);

    Automation automation;
    _ZN9Inspector24RemoteControllableTarget4initEv(automation.Target());
    const unsigned identifier = automation.base.identifier;
    Require(identifier && Find(shared.targets, identifier)->target == automation.Target());
    const auto listing = [&shared, identifier] { return Serialize(Find(shared.targetListings, identifier)->listing.Get()); };
    Require(!_ZNK9Inspector22RemoteAutomationTarget8isPairedEv(&automation.base));
    automation.name = "renamed";
    _ZN9Inspector22RemoteAutomationTarget11setIsPairedEb(&automation.base, false);
    Require(listing() != automation.Listing());
    _ZN9Inspector22RemoteAutomationTarget11setIsPairedEb(&automation.base, true);
    Require(_ZNK9Inspector22RemoteAutomationTarget8isPairedEv(&automation.base) && !automation.table.remoteControlAllowed(automation.Target()));
    RequireText(listing(), automation.Listing());
    automation.name = "again";
    _ZN9Inspector22RemoteAutomationTarget11setIsPairedEb(&automation.base, true);
    Require(listing() != automation.Listing());
    _ZN9Inspector24RemoteControllableTarget6updateEv(automation.Target());
    RequireText(listing(), automation.Listing());
    _ZN9Inspector22RemoteAutomationTargetD1Ev(&automation.base);
    Require(!Find(shared.targets, identifier) && !Find(shared.targetListings, identifier));

    Page page;
    _ZN9Inspector24RemoteControllableTarget4initEv(page.Target());
    Require(page.base.identifier == identifier + 1 && Find(shared.targets, page.base.identifier));
    _ZN9Inspector22RemoteInspectionTargetD1Ev(&page.base);
    Require(!Find(shared.targets, page.base.identifier));
}

void CheckSingletons() {
    context = "singletons";
    RemoteInspector& shared = NKWebKit::InspectorAbi::RemoteInspectorSingleton();
    _ZN9Inspector15RemoteInspector13startDisabledEv();
    JSRemoteInspectorDisableAutoStart();
    Require(&shared == &NKWebKit::InspectorAbi::RemoteInspectorSingleton() && shared.enabled);
    RemoteInspectorServer& server = _ZN9Inspector21RemoteInspectorServer9singletonEv();
    Require(&server == &_ZN9Inspector21RemoteInspectorServer9singletonEv() && !server.server.hasValue);
    Require(!reinterpret_cast<void* const*>(server.vtable)[-1] && !reinterpret_cast<void* const*>(server.vtable)[-2]);
    server.vtable->didChangeStatus(&server, nullptr, 1, 2);
}

void CheckNullObjects() {
    context = "null objects";
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector15RemoteInspectorC1Ev(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector15RemoteInspectorD2Ev(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector15RemoteInspector4stopEv(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector24RemoteControllableTargetC2Ev(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector15RemoteInspector6ClientC2Ev(nullptr); });
    Inspector inspector;
    RequireThrows<std::invalid_argument>([&inspector] { inspector.Register(nullptr); });
    Require(!inspector->mutex.byte && inspector->nextAvailableTargetIdentifier == 1);
}

void CreateSharedTables() {
    JSRemoteInspectorDisableAutoStart();
    std::barrier start(2);
    void* first = nullptr;
    std::thread caller([&] {
        start.arrive_and_wait();
        first = Singleton();
    });
    start.arrive_and_wait();
    void* second = Singleton();
    caller.join();
    Require(first && first == second && first == &NKWebKit::InspectorAbi::RemoteInspectorSingleton());
    Page page;
    _ZN9Inspector24RemoteControllableTarget4initEv(page.Target());
    _ZN9Inspector22RemoteInspectionTargetD1Ev(&page.base);
}

}  // namespace

int main() {
    ProgramSdkVersion::Set(0);
    CreateSharedTables();
    RunTests({
        &CheckConstruction,
        &CheckIdentifiers,
        &CheckListings,
        &CheckMissingIdentifier,
        &CheckManyTargets,
        &CheckTableSizes,
        &CheckDeletedBuckets,
        &CheckThreads,
        &CheckReceivedState,
        &CheckAutomaticInspection,
        &CheckSharedInspector,
        &CheckClientBridge,
        &CheckInvalidClients,
        &CheckClient,
        &CheckStartAndStop,
        &CheckSetup,
        &CheckConnectedClient,
        &CheckWebKitVersions,
        &CheckControllableTarget,
        &CheckInspectionTarget,
        &CheckInspectionTargetVersions,
        &CheckAutomationTarget,
        &CheckSingletons,
        &CheckNullObjects,
    });
    std::puts("Inspector::RemoteInspector tests passed");
    return 0;
}
