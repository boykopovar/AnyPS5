#include "JscHandleSupport.hpp"

#include "prx/libSceNKWebKit/src/WtfScalarKey.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

using namespace InspectorTest;
using NKWebKit::InspectorAbi::GlobalObjectIdentifier;
using NKWebKit::InspectorAbi::InjectedScript;
using NKWebKit::InspectorAbi::InjectedScriptBase;
using NKWebKit::InspectorAbi::InjectedScriptHost;
using NKWebKit::InspectorAbi::InjectedScriptHostRef;
using NKWebKit::InspectorAbi::InjectedScriptManager;
using NKWebKit::InspectorAbi::InspectorEnvironment;
using NKWebKit::InspectorAbi::PerGlobalObjectWrapperWorld;
using NKWebKit::WtfAbi::HashTable;
using NKWebKit::WtfAbi::IntegerKeyTraits;
using NKWebKit::WtfAbi::PointerKeyTraits;

namespace {

struct RawWrapper {
    void* globalObject;
    Slot wrapper;
};

struct RawScript {
    int identifier;
    void* vtable;
    StringImpl* name;
    Slot object;
    void* globalObject;
    void* environment;
};

static_assert(sizeof(RawWrapper) == sizeof(NKWebKit::InspectorAbi::WrapperEntry));
static_assert(sizeof(RawScript) == sizeof(NKWebKit::InspectorAbi::IdentifiedInjectedScript));

using WrapperTable = HashTable<PointerKeyTraits<RawWrapper, &RawWrapper::globalObject>>;
using ScriptTable = HashTable<IntegerKeyTraits<RawScript, &RawScript::identifier>>;
using IdentifierTable = HashTable<PointerKeyTraits<GlobalObjectIdentifier, &GlobalObjectIdentifier::globalObject>>;

void* Global(std::uintptr_t index) {
    return reinterpret_cast<void*>(0x200000 + index * 0x40);
}

void AddWrapper(PerGlobalObjectWrapperWorld& world, void* globalObject, Slot wrapper) {
    WrapperTable table{reinterpret_cast<RawWrapper*>(world.wrappers)};
    table.Add(globalObject).entry->wrapper = wrapper;
    world.wrappers = reinterpret_cast<NKWebKit::InspectorAbi::WrapperEntry*>(table.table);
}

unsigned WrapperTableSize(const PerGlobalObjectWrapperWorld& world) {
    return WrapperTable{reinterpret_cast<RawWrapper*>(world.wrappers)}.TableSize();
}

unsigned WrapperCount(const PerGlobalObjectWrapperWorld& world) {
    return WrapperTable{reinterpret_cast<RawWrapper*>(world.wrappers)}.KeyCount();
}

struct Environment {
    InspectorEnvironment base;
    void* slots[16];
    bool answer;
    int calls;
    void* globalObject;
    static bool APS5_VABI CanAccess(const InspectorEnvironment* self, void* globalObject) {
        Environment& environment = *const_cast<Environment*>(reinterpret_cast<const Environment*>(self));
        ++environment.calls;
        environment.globalObject = globalObject;
        return environment.answer;
    }

    explicit Environment(bool canAccess) : base{}, slots{}, answer(canAccess), calls(0), globalObject(nullptr) {
        auto* const vtable = reinterpret_cast<NKWebKit::InspectorAbi::InspectorEnvironmentVtable*>(slots);
        static_assert(sizeof(*vtable) <= sizeof(slots));
        vtable->canAccessInspectedScriptState = reinterpret_cast<decltype(vtable->canAccessInspectedScriptState)>(reinterpret_cast<void*>(&CanAccess));
        base.vtable = vtable;
    }
};

InjectedScript* Zeroed() {
    return AllocateZeroed<InjectedScript>();
}

using Construct = void (APS5_VABI *)(InjectedScriptBase*, const String&);
using Copy = void (APS5_VABI *)(InjectedScriptBase*, const InjectedScriptBase&);
using Destroy = void (APS5_VABI *)(InjectedScriptBase*);
using Assign = InjectedScriptBase& (APS5_VABI *)(InjectedScriptBase*, const InjectedScriptBase&);

template<typename TTarget, typename TSource>
TTarget As(TSource function) {
    return reinterpret_cast<TTarget>(reinterpret_cast<void*>(function));
}

void CheckScriptFields(const InjectedScriptBase& script, const StringImpl* name, void* globalObject, InspectorEnvironment* environment) {
    Require(script.name.impl == name && script.globalObject == globalObject && script.environment == environment);
}

void CheckConstruction(Construct construct, Destroy destroy, int virtualCount) {
    const String name = Make("Example");
    const unsigned references = name.impl->refCount;
    InjectedScript* const script = Zeroed();
    std::memset(static_cast<void*>(script), 0x5a, sizeof(*script));
    construct(script, name);
    RequireVtable(script->vtable, virtualCount == 2 ? std::initializer_list<int>{} : std::initializer_list<int>{2, 3}, virtualCount);
    CheckScriptFields(*script, name.impl, nullptr, nullptr);
    Require(!script->injectedScriptObject.slot && name.impl->refCount > references);
    Require(_ZNK9Inspector18InjectedScriptBase10hasNoValueEv(script));
    destroy(script);
    Require(name.impl->refCount == references);
    _ZN3WTF8fastFreeEPv(script);
}

void CheckCopy(Copy copy, Destroy destroy, int virtualCount) {
    Handles handles;
    Environment environment(true);
    for (const std::uint64_t value : {std::uint64_t{0}, FirstCell}) {
        for (const bool hasSlot : {false, true}) {
            InjectedScript* const source = Zeroed();
            _ZN9Inspector14InjectedScriptC1Ev(source);
            source->globalObject = Global(1);
            source->environment = &environment.base;
            if (hasSlot) source->injectedScriptObject.slot = value ? handles.Make(value) : handles.MakeImmediate(value);
            const Values listed = handles.Listed();
            const unsigned references = source->name.impl->refCount;

            InjectedScript* const target = Zeroed();
            std::memset(static_cast<void*>(target), 0x5a, sizeof(*target));
            copy(target, *source);
            RequireVtable(target->vtable, virtualCount == 2 ? std::initializer_list<int>{} : std::initializer_list<int>{2, 3}, virtualCount);
            CheckScriptFields(*target, source->name.impl, Global(1), &environment.base);
            Require(source->name.impl->refCount > references);
            const Slot slot = target->injectedScriptObject.slot;
            Require(!!slot == hasSlot && (!slot || (slot != source->injectedScriptObject.slot && *slot == value)));
            Require(handles.Listed().size() == listed.size() * 2 && handles.Immediates() == Values(hasSlot && !value ? 2 : 0, 0));
            Require(_ZNK9Inspector18InjectedScriptBase10hasNoValueEv(target) == !(hasSlot && value));

            destroy(target);
            Require(source->name.impl->refCount == references && handles.Listed() == listed);
            destroy(source);
            handles.RequireUnused();
            _ZN3WTF8fastFreeEPv(target);
            _ZN3WTF8fastFreeEPv(source);
        }
    }
}

void CheckAssignment(Assign assign) {
    Handles handles;
    Environment environment(true);
    for (const std::uint64_t own : {std::uint64_t{0}, FirstCell, JsUndefinedValue}) {
        for (const std::uint64_t other : {std::uint64_t{0}, SecondCell, JsUndefinedValue, JsIntegerValue}) {
            InjectedScript* const target = Zeroed();
            InjectedScript* const source = Zeroed();
            _ZN9Inspector14InjectedScriptC1Ev(target);
            _ZN9Inspector18InjectedScriptBaseC1ERKN3WTF6StringE(source, Make("Other"));
            source->globalObject = Global(2);
            source->environment = &environment.base;
            const auto makeSlot = [&handles](std::uint64_t value) { return value == FirstCell || value == SecondCell ? handles.Make(value) : handles.MakeImmediate(value); };
            if (own) target->injectedScriptObject.slot = makeSlot(own);
            if (other) source->injectedScriptObject.slot = makeSlot(other);
            const Slot ownSlot = target->injectedScriptObject.slot;
            const void* const vtable = target->vtable;

            Require(&assign(target, *source) == target);
            Require(target->vtable == vtable);
            CheckScriptFields(*target, source->name.impl, Global(2), &environment.base);
            const Slot slot = target->injectedScriptObject.slot;
            Require(!!slot == !!other && (!slot || (*slot == other && slot != source->injectedScriptObject.slot)));
            if (own && other) Require(slot == ownSlot);
            const bool isCell = other == SecondCell;
            Require(handles.Listed() == Values(isCell ? 2 : 0, other) && handles.Immediates() == Values(other && !isCell ? 2 : 0, other));
            if (other) {
                const bool keepsItsPlace = own && isCell == (own == FirstCell);
                Require(&(isCell ? handles.set.strongList : handles.set.immediateList).next->value == (keepsItsPlace ? source->injectedScriptObject.slot : slot));
            }

            Require(&assign(target, *target) == target);
            Require(target->injectedScriptObject.slot == slot && (!slot || *slot == other) && target->name.impl == source->name.impl);
            _ZN9Inspector14InjectedScriptD1Ev(target);
            _ZN9Inspector14InjectedScriptD1Ev(source);
            handles.RequireUnused();
            _ZN3WTF8fastFreeEPv(target);
            _ZN3WTF8fastFreeEPv(source);
        }
    }
}

void CheckEmptiedHandle() {
    context = "assignment of an empty handle";
    Handles handles;
    InjectedScript* const target = Zeroed();
    InjectedScript* const source = Zeroed();
    _ZN9Inspector14InjectedScriptC1Ev(target);
    _ZN9Inspector14InjectedScriptC1Ev(source);
    target->injectedScriptObject.slot = handles.Make(FirstCell);
    source->injectedScriptObject.slot = handles.MakeImmediate(0);
    const Slot slot = target->injectedScriptObject.slot;
    _ZN9Inspector14InjectedScriptaSERKS0_(target, *source);
    Require(target->injectedScriptObject.slot == slot && !*slot && handles.Listed().empty() && handles.Immediates() == Values({0, 0}));
    *source->injectedScriptObject.slot = 0;
    _ZN9Inspector14InjectedScriptD1Ev(source);
    source->injectedScriptObject.slot = handles.Make(SecondCell);
    _ZN9Inspector14InjectedScriptaSERKS0_(target, *source);
    Require(target->injectedScriptObject.slot == slot && handles.Listed() == Values({SecondCell, SecondCell}) && handles.Immediates().empty());
    _ZN9Inspector14InjectedScriptD1Ev(target);
    Require(handles.Listed() == Values({SecondCell}));
    _ZN9Inspector14InjectedScriptD1Ev(source);
    handles.RequireUnused();
    _ZN3WTF8fastFreeEPv(target);
    _ZN3WTF8fastFreeEPv(source);
}

void CheckDefaultConstruction() {
    for (const auto construct : {&_ZN9Inspector14InjectedScriptC1Ev, &_ZN9Inspector14InjectedScriptC2Ev}) {
        InjectedScript* const script = Zeroed();
        std::memset(static_cast<void*>(script), 0x5a, sizeof(*script));
        construct(script);
        RequireVtable(script->vtable, {}, 2);
        RequireText(Read(script->name.impl), "InjectedScript");
        Require(!script->injectedScriptObject.slot && !script->globalObject && !script->environment);
        script->vtable->completeDestructor(script);
        _ZN3WTF8fastFreeEPv(script);
    }
}

void CheckDeletion() {
    context = "deleting destructors";
    Handles handles;
    const std::size_t allocations = guestAllocations.size();
    const auto make = [&handles] {
        auto* const script = static_cast<InjectedScript*>(_Znwm_nid_postfix(sizeof(InjectedScript)));
        _ZN9Inspector14InjectedScriptC1Ev(script);
        script->injectedScriptObject.slot = handles.Make(FirstCell);
        return script;
    };
    _ZN9Inspector14InjectedScriptD0Ev(make());
    _ZN9Inspector18InjectedScriptBaseD0Ev(make());
    InjectedScript* const script = make();
    script->vtable->deletingDestructor(script);
    InjectedScript* const module = Zeroed();
    _ZN9Inspector20InjectedScriptModuleC2ERKN3WTF6StringE(module, Make("Module"));
    module->injectedScriptObject.slot = handles.Make(FirstCell);
    RequireGuestFault([module] { module->vtable->deletingDestructor(module); });
    module->vtable->completeDestructor(module);
    _ZN3WTF8fastFreeEPv(module);
    Require(guestAllocations.size() == allocations);
    handles.RequireUnused();
}

void CheckAccess() {
    context = "access";
    InjectedScript* const script = Zeroed();
    _ZN9Inspector14InjectedScriptC1Ev(script);
    script->globalObject = Global(3);
    Require(!_ZNK9Inspector18InjectedScriptBase31hasAccessToInspectedScriptStateEv(script));
    for (const bool answer : {true, false}) {
        Environment environment(answer);
        script->environment = &environment.base;
        Require(_ZNK9Inspector18InjectedScriptBase31hasAccessToInspectedScriptStateEv(script) == answer);
        Require(environment.calls == 1 && environment.globalObject == Global(3));
    }
    _ZN9Inspector14InjectedScriptD1Ev(script);
    _ZN3WTF8fastFreeEPv(script);
}

void CheckScripts() {
    context = "InjectedScriptBase";
    const auto destroyBase = &_ZN9Inspector18InjectedScriptBaseD1Ev;
    CheckConstruction(&_ZN9Inspector18InjectedScriptBaseC1ERKN3WTF6StringE, destroyBase, 2);
    CheckConstruction(&_ZN9Inspector18InjectedScriptBaseC2ERKN3WTF6StringE, &_ZN9Inspector18InjectedScriptBaseD2Ev, 2);
    CheckCopy(&_ZN9Inspector18InjectedScriptBaseC1ERKS0_, destroyBase, 2);
    CheckCopy(&_ZN9Inspector18InjectedScriptBaseC2ERKS0_, &_ZN9Inspector18InjectedScriptBaseD2Ev, 2);
    CheckAssignment(&_ZN9Inspector18InjectedScriptBaseaSERKS0_);
    context = "InjectedScript";
    CheckDefaultConstruction();
    CheckCopy(As<Copy>(&_ZN9Inspector14InjectedScriptC1ERKS0_), As<Destroy>(&_ZN9Inspector14InjectedScriptD1Ev), 2);
    CheckCopy(As<Copy>(&_ZN9Inspector14InjectedScriptC2ERKS0_), As<Destroy>(&_ZN9Inspector14InjectedScriptD2Ev), 2);
    CheckAssignment(As<Assign>(&_ZN9Inspector14InjectedScriptaSERKS0_));
    CheckEmptiedHandle();
    context = "InjectedScriptModule";
    CheckConstruction(&_ZN9Inspector20InjectedScriptModuleC2ERKN3WTF6StringE, As<Destroy>(&_ZN9Inspector20InjectedScriptModuleD1Ev), 4);
    CheckCopy(&_ZN9Inspector20InjectedScriptModuleC2ERKS0_, As<Destroy>(&_ZN9Inspector20InjectedScriptModuleD2Ev), 4);
    RequireGuestFault([] { _ZN9Inspector20InjectedScriptModuleD0Ev(nullptr); });
    CheckDeletion();
    CheckAccess();
}

void CheckWrapperWorld() {
    context = "PerGlobalObjectWrapperWorld";
    for (const auto construct : {&_ZN9Inspector27PerGlobalObjectWrapperWorldC1Ev, &_ZN9Inspector27PerGlobalObjectWrapperWorldC2Ev}) {
        PerGlobalObjectWrapperWorld world{reinterpret_cast<NKWebKit::InspectorAbi::WrapperEntry*>(1)};
        construct(&world);
        Require(!world.wrappers && !_ZN9Inspector27PerGlobalObjectWrapperWorld10getWrapperEPN3JSC14JSGlobalObjectE(&world, Global(1)));
    }

    const struct {
        unsigned count;
        unsigned copiedSize;
    } cases[] = {{0, 0}, {1, 8}, {4, 8}, {5, 16}, {9, 16}, {10, 32}, {40, 128}};
    for (const auto& [count, copiedSize] : cases) {
        Handles handles;
        PerGlobalObjectWrapperWorld world{nullptr};
        for (unsigned i = 0; i < count; ++i) AddWrapper(world, Global(i), handles.Make(FirstCell + i * 0x10));
        const Values listed = handles.Listed();
        PerGlobalObjectWrapperWorld copies[3]{{nullptr}, {nullptr}, {nullptr}};
        _ZN9Inspector27PerGlobalObjectWrapperWorldC1ERKS0_(&copies[0], world);
        _ZN9Inspector27PerGlobalObjectWrapperWorldC2ERKS0_(&copies[1], world);
        AddWrapper(copies[2], Global(100), handles.Make(SecondCell));
        Require(&_ZN9Inspector27PerGlobalObjectWrapperWorldaSERKS0_(&copies[2], world) == &copies[2]);
        Require(handles.Listed().size() == count * 4);
        for (PerGlobalObjectWrapperWorld& copy : copies) {
            Require(WrapperTableSize(copy) == copiedSize && WrapperCount(copy) == count);
            for (unsigned i = 0; i < count; ++i)
                Require(_ZN9Inspector27PerGlobalObjectWrapperWorld10getWrapperEPN3JSC14JSGlobalObjectE(&copy, Global(i)) == FirstCell + i * 0x10);
            Require(!_ZN9Inspector27PerGlobalObjectWrapperWorld10getWrapperEPN3JSC14JSGlobalObjectE(&copy, Global(100)));
        }
        Require(&_ZN9Inspector27PerGlobalObjectWrapperWorldaSERKS0_(&copies[2], copies[2]) == &copies[2] && WrapperCount(copies[2]) == count);
        _ZN9Inspector27PerGlobalObjectWrapperWorldD1Ev(&copies[0]);
        _ZN9Inspector27PerGlobalObjectWrapperWorldD2Ev(&copies[1]);
        _ZN9Inspector27PerGlobalObjectWrapperWorld16clearAllWrappersEv(&copies[2]);
        Require(!copies[2].wrappers && handles.Listed() == listed);
        _ZN9Inspector27PerGlobalObjectWrapperWorld16clearAllWrappersEv(&world);
        Require(!_ZN9Inspector27PerGlobalObjectWrapperWorld10getWrapperEPN3JSC14JSGlobalObjectE(&world, Global(0)));
        handles.RequireUnused();
    }
}

void CheckNewHost(InjectedScriptHost& host) {
    RequireVtable(host.vtable, {}, 5);
    Require(host.refCount == 1 && !host.wrappers.wrappers && !host.savedResultAlias.HasValue());
    Require(host.vtable->subtype(&host, nullptr, FirstCell) == JsUndefinedValue);
    Require(!host.vtable->getInternalProperties(&host, nullptr, nullptr, FirstCell));
    Require(!host.vtable->isHTMLAllCollection(&host, nullptr, FirstCell));
}

void SetAlias(InjectedScriptHost& host, const String& alias, bool isFlagFirst) {
    unsigned char* const place = reinterpret_cast<unsigned char*>(&host) + 24;
    ++alias.impl->refCount;
    ++alias.impl->refCount;
    std::memcpy(place + (isFlagFirst ? 8 : 0), &alias.impl, sizeof(alias.impl));
    place[isFlagFirst ? 0 : 8] = 1;
}

void Fill(InjectedScriptHost& host, Handles& handles, const String& alias) {
    AddWrapper(host.wrappers, Global(1), handles.Make(FirstCell));
    AddWrapper(host.wrappers, Global(2), handles.Make(SecondCell));
    SetAlias(host, alias, false);
}

void CheckHost() {
    context = "InjectedScriptHost";
    Handles handles;
    const String alias = Make("$result");
    const unsigned references = alias.impl->refCount;
    const auto createAt = [](auto construct) {
        auto* const host = AllocateZeroed<InjectedScriptHost>();
        std::memset(static_cast<void*>(host), 0x5a, sizeof(*host));
        construct(host);
        CheckNewHost(*host);
        return host;
    };
    InjectedScriptHost* host = createAt(&_ZN9Inspector18InjectedScriptHostC1Ev);
    Fill(*host, handles, alias);
    _ZN9Inspector18InjectedScriptHost16clearAllWrappersEv(host);
    Require(!host->wrappers.wrappers && host->savedResultAlias.HasValue());
    handles.RequireUnused();
    AddWrapper(host->wrappers, Global(1), handles.Make(FirstCell));
    _ZN9Inspector18InjectedScriptHostD1Ev(host);
    handles.RequireUnused();
    Require(alias.impl->refCount == references);
    _ZN3WTF8fastFreeEPv(host);

    host = createAt(&_ZN9Inspector18InjectedScriptHostC2Ev);
    Fill(*host, handles, alias);
    _ZN9Inspector18InjectedScriptHostD2Ev(host);
    handles.RequireUnused();
    _ZN3WTF8fastFreeEPv(host);

    host = createAt(&_ZN9Inspector18InjectedScriptHostC1Ev);
    Fill(*host, handles, alias);
    _ZN9Inspector18InjectedScriptHostD0Ev(host);
    handles.RequireUnused();

    {
        const InjectedScriptHostRef created = _ZN9Inspector18InjectedScriptHost6createEv();
        CheckNewHost(*created.ptr);
        Fill(*created.ptr, handles, alias);
    }
    handles.RequireUnused();
    Require(alias.impl->refCount == references);
}

void CheckAliasByVersion() {
    const String alias = Make("$result");
    const unsigned references = alias.impl->refCount;
    for (const std::uint32_t version : {0x03000000u, 0x04500000u, 0x05ffffffu, 0x06000000u, 0x08ffffffu, 0x09000000u, 0u}) {
        const bool isFlagFirst = version && version < 0x06000000;
        ProgramSdkVersion::Set(version);
        for (int way = 0; way < 4; ++way) {
            context = "InjectedScriptHost alias " + std::to_string(way) + " for SDK " + std::to_string(version);
            auto* const host = static_cast<InjectedScriptHost*>(_ZN3WTF10fastMallocEm(sizeof(InjectedScriptHost)));
            std::memset(static_cast<void*>(host), 0x5a, sizeof(*host));
            if (way == 1) _ZN9Inspector18InjectedScriptHostC2Ev(host);
            else _ZN9Inspector18InjectedScriptHostC1Ev(host);
            CheckNewHost(*host);
            Require(reinterpret_cast<unsigned char*>(host)[isFlagFirst ? 24 : 32] == 0);
            if (way < 3) SetAlias(*host, alias, isFlagFirst);
            _ZN9Inspector18InjectedScriptHost16clearAllWrappersEv(host);
            Require(alias.impl->refCount == references + (way < 3 ? 2 : 0));
            (way == 0 ? &_ZN9Inspector18InjectedScriptHostD1Ev : way == 1 ? &_ZN9Inspector18InjectedScriptHostD2Ev : &_ZN9Inspector18InjectedScriptHostD0Ev)(host);
            if (way < 2) _ZN3WTF8fastFreeEPv(host);
            Require(alias.impl->refCount == references);
        }
        const InjectedScriptHostRef created = _ZN9Inspector18InjectedScriptHost6createEv();
        CheckNewHost(*created.ptr);
        SetAlias(*created.ptr, alias, isFlagFirst);
    }
    ProgramSdkVersion::Set(0);
    Require(alias.impl->refCount == references);
}

int discards = 0;

void APS5_VABI CountDiscard(InjectedScriptManager*) {
    ++discards;
}

InjectedScriptManager* MakeManager() {
    auto* const manager = AllocateZeroed<InjectedScriptManager>();
    InjectedScriptHostRef host = _ZN9Inspector18InjectedScriptHost6createEv();
    manager->injectedScriptHost = std::exchange(host.ptr, nullptr);
    manager->nextInjectedScriptId = 1;
    return manager;
}

void AddScripts(InjectedScriptManager& manager, Handles& handles) {
    AddWrapper(manager.injectedScriptHost->wrappers, Global(1), handles.Make(FirstCell));
    ScriptTable scripts{reinterpret_cast<RawScript*>(manager.injectedScripts)};
    for (int identifier = 1; identifier <= 3; ++identifier) {
        RawScript& script = *scripts.Add(identifier).entry;
        String name = Make("InjectedScript");
        script.name = std::exchange(name.impl, nullptr);
        script.object = handles.Make(SecondCell);
        Require(_ZN9Inspector21InjectedScriptManager19injectedScriptIdForEPN3JSC14JSGlobalObjectE(&manager, Global(identifier)) >= identifier);
    }
    manager.injectedScripts = reinterpret_cast<NKWebKit::InspectorAbi::IdentifiedInjectedScript*>(scripts.table);
    Require(handles.Listed().size() == 4);
}

void CheckManager() {
    context = "InjectedScriptManager";
    Handles handles;
    InjectedScriptManager* manager = MakeManager();
    for (int round = 0; round < 2; ++round) {
        for (int i = 0; i < 100; ++i)
            Require(_ZN9Inspector21InjectedScriptManager19injectedScriptIdForEPN3JSC14JSGlobalObjectE(manager, Global(i)) == i + 1);
        Require(manager->nextInjectedScriptId == 101);
    }
    Require(IdentifierTable{manager->identifiers}.KeyCount() == 100);

    AddScripts(*manager, handles);
    _ZN9Inspector21InjectedScriptManager22discardInjectedScriptsEv(manager);
    Require(!manager->injectedScripts && !manager->identifiers && !manager->injectedScriptHost->wrappers.wrappers && manager->nextInjectedScriptId == 101);
    handles.RequireUnused();
    Require(_ZN9Inspector21InjectedScriptManager19injectedScriptIdForEPN3JSC14JSGlobalObjectE(manager, Global(7)) == 101);

    const NKWebKit::InspectorAbi::InjectedScriptManagerVtable vtable{nullptr, nullptr, nullptr, nullptr, &CountDiscard, nullptr};
    manager->vtable = &vtable;
    _ZN9Inspector21InjectedScriptManager10disconnectEv(manager);
    Require(discards == 1 && manager->identifiers);

    AddScripts(*manager, handles);
    InjectedScriptHost* const host = manager->injectedScriptHost;
    ++host->refCount;
    _ZN9Inspector21InjectedScriptManagerD1Ev(manager);
    Require(host->refCount == 1 && handles.Listed() == Values({FirstCell}));
    _ZN9Inspector18InjectedScriptHostD0Ev(host);
    handles.RequireUnused();
    _ZN3WTF8fastFreeEPv(manager);

    for (const auto destroy : {&_ZN9Inspector21InjectedScriptManagerD2Ev, &_ZN9Inspector21InjectedScriptManagerD0Ev}) {
        manager = MakeManager();
        AddScripts(*manager, handles);
        destroy(manager);
        handles.RequireUnused();
        if (destroy == &_ZN9Inspector21InjectedScriptManagerD2Ev) _ZN3WTF8fastFreeEPv(manager);
    }
}

void CheckHandleReuse() {
    context = "handle blocks";
    Handles handles;
    InjectedScript* const source = Zeroed();
    _ZN9Inspector14InjectedScriptC1Ev(source);
    source->injectedScriptObject.slot = handles.Make(FirstCell);
    std::vector<InjectedScript*> copies;
    for (std::size_t i = 0; i < HandlesPerBlock; ++i) {
        copies.push_back(Zeroed());
        _ZN9Inspector14InjectedScriptC1ERKS0_(copies.back(), *source);
    }
    Require(handles.set.firstBlock->next == handles.set.lastBlock && handles.Listed() == Values(HandlesPerBlock + 1, FirstCell));
    Require(handles.FreeCount() == HandlesPerBlock - 1);
    for (InjectedScript* const copy : copies) {
        _ZN9Inspector14InjectedScriptD1Ev(copy);
        _ZN3WTF8fastFreeEPv(copy);
    }
    Require(handles.set.freeList->value == FirstCell);
    InjectedScript* const reused = Zeroed();
    _ZN9Inspector14InjectedScriptC1ERKS0_(reused, *source);
    Require(handles.Listed() == Values(2, FirstCell) && handles.Immediates().empty());
    _ZN9Inspector14InjectedScriptD1Ev(reused);
    _ZN3WTF8fastFreeEPv(reused);
    _ZN9Inspector14InjectedScriptD1Ev(source);
    _ZN3WTF8fastFreeEPv(source);
    Require(handles.Listed().empty() && handles.FreeCount() == 2 * HandlesPerBlock);
}

void CheckVersions() {
    context = "versions";
    const std::string_view reason = "Inspector::InjectedScriptBase of WebKit 616";
    Handles handles;
    Environment environment(true);
    InjectedScript* const empty = Zeroed();
    InjectedScript* const filled = Zeroed();
    InjectedScript* const target = Zeroed();
    for (const std::uint32_t version : {0x05ffffffu, 0x06000000u, 0x08ffffffu, 0x09000000u}) {
        ProgramSdkVersion::Set(version);
        _ZN9Inspector14InjectedScriptC1Ev(empty);
        _ZN9Inspector14InjectedScriptC1ERKS0_(target, *empty);
        _ZN9Inspector14InjectedScriptaSERKS0_(target, *empty);
        Require(_ZNK9Inspector18InjectedScriptBase10hasNoValueEv(target) && !_ZNK9Inspector18InjectedScriptBase31hasAccessToInspectedScriptStateEv(target));
        _ZN9Inspector14InjectedScriptD1Ev(target);
        for (const bool hasGlobalObject : {false, true}) {
            _ZN9Inspector14InjectedScriptC1Ev(filled);
            filled->environment = &environment.base;
            if (hasGlobalObject) filled->globalObject = Global(1);
            else filled->injectedScriptObject.slot = handles.Make(FirstCell);
            const auto copy = [&] { _ZN9Inspector14InjectedScriptC1ERKS0_(target, *filled); };
            const auto assign = [&] { _ZN9Inspector14InjectedScriptaSERKS0_(empty, *filled); };
            const auto clear = [&] { _ZN9Inspector14InjectedScriptaSERKS0_(filled, *empty); };
            const auto hasNoValue = [&] { return _ZNK9Inspector18InjectedScriptBase10hasNoValueEv(filled); };
            const auto hasAccess = [&] { return _ZNK9Inspector18InjectedScriptBase31hasAccessToInspectedScriptStateEv(filled); };
            const auto destroy = [&] { _ZN9Inspector14InjectedScriptD1Ev(filled); };
            if (version < 0x06000000 && !hasGlobalObject) {
                Require(!hasNoValue() && hasAccess());
                RequireStop([&copy] { copy(); }, "JSC::HandleSet of another WebKit than 613");
                RequireStop([&destroy] { destroy(); }, "JSC::HandleSet of another WebKit than 613");
                ProgramSdkVersion::Set(0);
                destroy();
                ProgramSdkVersion::Set(version);
                continue;
            }
            if (version < 0x09000000) {
                copy();
                Require(target->globalObject == filled->globalObject);
                _ZN9Inspector14InjectedScriptD1Ev(target);
                Require(hasNoValue() == hasGlobalObject && hasAccess());
                destroy();
                continue;
            }
            const auto check = [&](const auto& call) {
                RequireStop([&call] { call(); }, reason);
                Require(!empty->globalObject && !empty->injectedScriptObject.slot && filled->environment == &environment.base);
            };
            check(copy);
            check(assign);
            check(clear);
            check(hasNoValue);
            check(hasAccess);
            check(destroy);
            ProgramSdkVersion::Set(0);
            destroy();
            ProgramSdkVersion::Set(version);
        }
        _ZN9Inspector14InjectedScriptD1Ev(empty);
        handles.RequireUnused();
    }
    ProgramSdkVersion::Set(0);
    Require(environment.calls == 6);
    for (InjectedScript* const script : {empty, filled, target}) _ZN3WTF8fastFreeEPv(script);
}

void CheckNullObjects() {
    context = "null objects";
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector14InjectedScriptC1Ev(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector14InjectedScriptD0Ev(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZNK9Inspector18InjectedScriptBase10hasNoValueEv(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector27PerGlobalObjectWrapperWorldC1Ev(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector18InjectedScriptHostD1Ev(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector21InjectedScriptManager10disconnectEv(nullptr); });
    InjectedScriptManager* const manager = MakeManager();
    RequireThrows<std::invalid_argument>([manager] { _ZN9Inspector21InjectedScriptManager19injectedScriptIdForEPN3JSC14JSGlobalObjectE(manager, nullptr); });
    Require(manager->nextInjectedScriptId == 1);
    _ZN9Inspector21InjectedScriptManagerD0Ev(manager);
}

}  // namespace

int main() {
    ProgramSdkVersion::Set(0);
    RunTests({&CheckScripts, &CheckWrapperWorld, &CheckHost, &CheckAliasByVersion, &CheckManager, &CheckHandleReuse, &CheckVersions, &CheckNullObjects});
    std::puts("Inspector injected scripts passed");
}
