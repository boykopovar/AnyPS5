#pragma once

#include "prx/libSceNKWebKit/src/JscApi.hpp"
#include "../../../../../3rdparty/quickjs/quickjs.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace JscDetail {

template <class K, class V>
class FlatSortedMap {
public:
    using Entry = std::pair<K, V>;
    using iterator = typename std::vector<Entry>::iterator;
    using const_iterator = typename std::vector<Entry>::const_iterator;

    bool empty() const noexcept { return items_.empty(); }
    std::size_t size() const noexcept { return items_.size(); }
    void clear() noexcept { items_.clear(); }
    iterator begin() noexcept { return items_.begin(); }
    iterator end() noexcept { return items_.end(); }
    const_iterator begin() const noexcept { return items_.begin(); }
    const_iterator end() const noexcept { return items_.end(); }

    iterator find(const K& key) {
        if (items_.size() <= 16) {
            for (auto it = items_.begin(); it != items_.end(); ++it) {
                if (it->first == key) return it;
                if (key < it->first) return items_.end();
            }
            return items_.end();
        }
        auto it = std::lower_bound(items_.begin(), items_.end(), key, [](const Entry& a, const K& b) { return a.first < b; });
        return (it != items_.end() && it->first == key) ? it : items_.end();
    }

    const_iterator find(const K& key) const {
        if (items_.size() <= 16) {
            for (auto it = items_.begin(); it != items_.end(); ++it) {
                if (it->first == key) return it;
                if (key < it->first) return items_.end();
            }
            return items_.end();
        }
        auto it = std::lower_bound(items_.begin(), items_.end(), key, [](const Entry& a, const K& b) { return a.first < b; });
        return (it != items_.end() && it->first == key) ? it : items_.end();
    }

    V& operator[](const K& key) {
        auto it = std::lower_bound(items_.begin(), items_.end(), key, [](const Entry& a, const K& b) { return a.first < b; });
        if (it == items_.end() || it->first != key) it = items_.emplace(it, key, V{});
        return it->second;
    }

    V& operator[](K&& key) {
        auto it = std::lower_bound(items_.begin(), items_.end(), key, [](const Entry& a, const K& b) { return a.first < b; });
        if (it == items_.end() || it->first != key) it = items_.emplace(it, std::move(key), V{});
        return it->second;
    }

    iterator erase(const_iterator it) { return items_.erase(it); }

    std::size_t erase(const K& key) {
        auto it = find(key);
        if (it == items_.end()) return 0u;
        items_.erase(it);
        return 1u;
    }

private:
    std::vector<Entry> items_;
};

template <class T>
class FlatSortedSet {
public:
    using const_iterator = typename std::vector<T>::const_iterator;

    bool empty() const noexcept { return items_.empty(); }
    std::size_t size() const noexcept { return items_.size(); }
    void clear() noexcept { items_.clear(); }
    const_iterator begin() const noexcept { return items_.begin(); }
    const_iterator end() const noexcept { return items_.end(); }

    const_iterator find(const T& key) const {
        if (items_.size() <= 16) {
            for (auto it = items_.begin(); it != items_.end(); ++it) {
                if (*it == key) return it;
                if (key < *it) return items_.end();
            }
            return items_.end();
        }
        auto it = std::lower_bound(items_.begin(), items_.end(), key);
        return (it != items_.end() && *it == key) ? it : items_.end();
    }

    std::size_t count(const T& key) const { return find(key) != items_.end() ? 1u : 0u; }

    std::pair<const_iterator, bool> insert(const T& value) {
        auto it = std::lower_bound(items_.begin(), items_.end(), value);
        if (it != items_.end() && *it == value) return {it, false};
        it = items_.insert(it, value);
        return {it, true};
    }

    std::pair<const_iterator, bool> insert(T&& value) {
        auto it = std::lower_bound(items_.begin(), items_.end(), value);
        if (it != items_.end() && *it == value) return {it, false};
        it = items_.insert(it, std::move(value));
        return {it, true};
    }

    std::size_t erase(const T& value) {
        auto it = find(value);
        if (it == items_.end()) return 0u;
        items_.erase(it);
        return 1u;
    }

private:
    std::vector<T> items_;
};

template <class K, class V>
class FlatPointerMap {
    struct Slot {
        std::pair<K, V> kv{};
        std::uint8_t state = 0;
    };

public:
    class iterator {
    public:
        iterator(FlatPointerMap* owner, std::size_t idx) : owner_(owner), idx_(idx) {}
        std::pair<K, V>& operator*() const { return owner_->slots_[idx_].kv; }
        std::pair<K, V>* operator->() const { return &owner_->slots_[idx_].kv; }
        iterator& operator++() {
            idx_ = owner_->NextOccupied(idx_ + 1);
            return *this;
        }
        bool operator==(const iterator& other) const noexcept { return idx_ == other.idx_; }
        bool operator!=(const iterator& other) const noexcept { return idx_ != other.idx_; }

    private:
        friend class FlatPointerMap;
        FlatPointerMap* owner_;
        std::size_t idx_;
    };

    class const_iterator {
    public:
        const_iterator(const FlatPointerMap* owner, std::size_t idx) : owner_(owner), idx_(idx) {}
        const std::pair<K, V>& operator*() const { return owner_->slots_[idx_].kv; }
        const std::pair<K, V>* operator->() const { return &owner_->slots_[idx_].kv; }
        const_iterator& operator++() {
            idx_ = owner_->NextOccupied(idx_ + 1);
            return *this;
        }
        bool operator==(const const_iterator& other) const noexcept { return idx_ == other.idx_; }
        bool operator!=(const const_iterator& other) const noexcept { return idx_ != other.idx_; }

    private:
        friend class FlatPointerMap;
        const FlatPointerMap* owner_;
        std::size_t idx_;
    };

    bool empty() const noexcept { return count_ == 0; }
    std::size_t size() const noexcept { return count_; }

    void clear() noexcept {
        slots_.clear();
        count_ = 0;
        tombstones_ = 0;
    }

    iterator begin() { return iterator(this, NextOccupied(0)); }
    iterator end() { return iterator(this, slots_.size()); }
    const_iterator begin() const { return const_iterator(this, NextOccupied(0)); }
    const_iterator end() const { return const_iterator(this, slots_.size()); }

    iterator find(K key) {
        const std::size_t idx = FindSlot(key);
        return iterator(this, idx);
    }

    const_iterator find(K key) const {
        const std::size_t idx = FindSlot(key);
        return const_iterator(this, idx);
    }

    V& operator[](K key) {
        EnsureCapacity();
        const std::size_t mask = slots_.size() - 1;
        std::size_t pos = HashKey(key) & mask;
        std::size_t firstTomb = slots_.size();
        for (;;) {
            auto& s = slots_[pos];
            if (s.state == 0) {
                const std::size_t target = firstTomb < slots_.size() ? firstTomb : pos;
                auto& dst = slots_[target];
                if (dst.state == 2) --tombstones_;
                dst.kv.first = key;
                dst.kv.second = V{};
                dst.state = 1;
                ++count_;
                return dst.kv.second;
            }
            if (s.state == 1 && s.kv.first == key) return s.kv.second;
            if (s.state == 2 && firstTomb == slots_.size()) firstTomb = pos;
            pos = (pos + 1) & mask;
        }
    }

    iterator erase(iterator pos) {
        const std::size_t idx = pos.idx_;
        if (idx < slots_.size() && slots_[idx].state == 1) {
            slots_[idx].state = 2;
            slots_[idx].kv = {};
            --count_;
            ++tombstones_;
        }
        return iterator(this, NextOccupied(idx + 1));
    }

    std::size_t erase(K key) {
        const std::size_t idx = FindSlot(key);
        if (idx >= slots_.size()) return 0u;
        slots_[idx].state = 2;
        slots_[idx].kv = {};
        --count_;
        ++tombstones_;
        return 1u;
    }

private:
    static std::size_t HashKey(K key) noexcept {
        std::uintptr_t v = reinterpret_cast<std::uintptr_t>(key) >> 4;
        v = (v ^ (v >> 30)) * 11400714819323198485ull;
        return static_cast<std::size_t>(v ^ (v >> 27));
    }

    std::size_t NextOccupied(std::size_t idx) const noexcept {
        while (idx < slots_.size() && slots_[idx].state != 1) ++idx;
        return idx;
    }

    std::size_t FindSlot(K key) const noexcept {
        if (count_ == 0) return slots_.size();
        const std::size_t mask = slots_.size() - 1;
        std::size_t pos = HashKey(key) & mask;
        for (;;) {
            const auto& s = slots_[pos];
            if (s.state == 0) return slots_.size();
            if (s.state == 1 && s.kv.first == key) return pos;
            pos = (pos + 1) & mask;
        }
    }

    void EnsureCapacity() {
        if (slots_.empty()) {
            Rehash(16);
            return;
        }
        if ((count_ + tombstones_ + 1) * 10 >= slots_.size() * 7) {
            Rehash(count_ * 2 >= slots_.size() ? slots_.size() * 2 : slots_.size());
        }
    }

    void Rehash(std::size_t newCap) {
        std::vector<Slot> next(newCap);
        const std::size_t mask = newCap - 1;
        for (auto& s : slots_) {
            if (s.state != 1) continue;
            std::size_t pos = HashKey(s.kv.first) & mask;
            while (next[pos].state == 1) pos = (pos + 1) & mask;
            next[pos].kv = std::move(s.kv);
            next[pos].state = 1;
        }
        slots_ = std::move(next);
        tombstones_ = 0;
    }

    std::vector<Slot> slots_;
    std::size_t count_ = 0;
    std::size_t tombstones_ = 0;
};

template <class K>
class FlatPointerSet {
public:
    std::size_t size() const noexcept { return map_.size(); }
    bool empty() const noexcept { return map_.empty(); }
    void clear() noexcept { map_.clear(); }
    std::size_t count(K key) const { return map_.find(key) != map_.end() ? 1u : 0u; }

    std::pair<bool, bool> insert(K key) {
        if (map_.find(key) != map_.end()) return {false, false};
        map_[key] = 1;
        return {true, true};
    }

    std::size_t erase(K key) { return map_.erase(key); }

private:
    FlatPointerMap<K, std::uint8_t> map_;
};

}

namespace NKWebKit {

struct StaticValueEntry {
    std::string name;
    JSObjectGetPropertyCallback getProperty = nullptr;
    JSObjectSetPropertyCallback setProperty = nullptr;
    JSPropertyAttributes attributes = kJSPropertyAttributeNone;
    JSStringRef propertyNameRef = nullptr;
};

struct StaticFunctionEntry {
    std::string name;
    JSObjectCallAsFunctionCallback callAsFunction = nullptr;
    JSPropertyAttributes attributes = kJSPropertyAttributeNone;
};

struct OpaqueJSClass {
    std::atomic<std::uint32_t> refCount{1};
    JSClassAttributes attributes = kJSClassAttributeNone;
    std::string className;
    OpaqueJSClass* parentClass = nullptr;
    std::vector<StaticValueEntry> staticValues;
    std::vector<StaticFunctionEntry> staticFunctions;
    JSObjectInitializeCallback initialize = nullptr;
    JSObjectFinalizeCallback finalize = nullptr;
    JSObjectHasPropertyCallback hasProperty = nullptr;
    JSObjectGetPropertyCallback getProperty = nullptr;
    JSObjectSetPropertyCallback setProperty = nullptr;
    JSObjectDeletePropertyCallback deleteProperty = nullptr;
    JSObjectGetPropertyNamesCallback getPropertyNames = nullptr;
    JSObjectCallAsFunctionCallback callAsFunction = nullptr;
    JSObjectCallAsConstructorCallback callAsConstructor = nullptr;
    JSObjectHasInstanceCallback hasInstance = nullptr;
    JSObjectConvertToTypeCallback convertToType = nullptr;
    std::unique_ptr<OpaqueJSClass> prototypeClass;

    void DestroyInPlace();
    bool HasCallAsFunction() const;
    bool HasCallAsConstructor() const;
    bool HasConvertToType() const;
    bool HasInstanceCallback() const;
    const StaticValueEntry* FindStaticValue(const std::string& propName) const;
    const StaticFunctionEntry* FindStaticFunction(const std::string& propName) const;
};

struct OpaqueJSValue {
    OpaqueJSContextGroup* group = nullptr;
    OpaqueJSContext* ctx = nullptr;
    JSValue qval = JS_UNDEFINED;
    JSValue qweak = JS_UNDEFINED;
    void* objPtr = nullptr;
    std::uint32_t protectCount = 0;
    bool ephemeralPinned = false;
    bool alive = true;
    bool isObjectHandle = false;
};

struct PrivatePropertySlot {
    OpaqueJSValue* handle = nullptr;
    JSValue strongVal = JS_UNDEFINED;
};

struct CallbackObjectData {
    OpaqueJSContextGroup* group = nullptr;
    OpaqueJSContext* ctx = nullptr;
    OpaqueJSValue* handle = nullptr;
    OpaqueJSClass* jsClass = nullptr;
    void* privateData = nullptr;
    JSValue propStore = JS_UNDEFINED;
    JscDetail::FlatSortedMap<std::string, PrivatePropertySlot> privateProperties;
    JscDetail::FlatSortedSet<std::string> dynamicEnumeratedNames;
    JSObjectCallAsFunctionCallback directFunctionCallback = nullptr;
    JSObjectCallAsConstructorCallback directConstructorCallback = nullptr;
    bool isDirectFunction = false;
    bool isDirectConstructor = false;
    bool isGlobalInterceptor = false;
    bool finalized = false;
};

struct OpaqueJSContextGroup {
    std::atomic<std::uint32_t> refCount{1};
    JSRuntime* rt = nullptr;
    JSContext* utilityCtx = nullptr;
    JSValue weakRefCtor = JS_UNDEFINED;
    JSValue weakRefDerefFunc = JS_UNDEFINED;
    JSClassID callbackObjectClassId = 0;
    JSClassID callbackCallableClassId = 0;
    JSClassID dateConstructorClassId = 0;
    JSAtom toStringTagAtom = JS_ATOM_NULL;
    JSAtom toPrimitiveAtom = JS_ATOM_NULL;
    JSAtom hasInstanceAtom = JS_ATOM_NULL;
    OpaqueJSValue undefinedHandle{};
    OpaqueJSValue nullHandle{};
    OpaqueJSValue trueHandle{};
    OpaqueJSValue falseHandle{};
    std::vector<OpaqueJSContext*> contexts;
    std::vector<OpaqueJSContext*> releasedContexts;
    std::vector<OpaqueJSValue*> allHandles;
    JscDetail::FlatPointerMap<void*, OpaqueJSValue*> objectHandles;
    JscDetail::FlatPointerMap<void*, CallbackObjectData*> callbackDataByPtr;
    JscDetail::FlatPointerSet<OpaqueJSValue*> activeCallbackPins;
    std::vector<OpaqueJSWeak*> weakRefs;
    std::vector<OpaqueJSWeakObjectMap*> weakMaps;
    std::vector<std::pair<JSHeapFinalizer, void*>> heapFinalizers;
    std::vector<std::pair<JSMarkingConstraint, void*>> markingConstraints;
    std::size_t extraMemorySize = 0;
    bool hasTimeLimit = false;
    double timeLimitSeconds = 0.0;
    std::chrono::steady_clock::time_point deadline{};
    double cpuDeadlineSeconds = 0.0;
    bool deadlineArmed = false;
    int vmEntryDepth = 0;
    JSShouldTerminateCallback terminateCallback = nullptr;
    void* terminateContext = nullptr;
    OpaqueJSContext* activeContext = nullptr;
    bool inGarbageCollect = false;
    bool shuttingDown = false;

    OpaqueJSContextGroup();
    ~OpaqueJSContextGroup();

    OpaqueJSContext* DefaultContext() const;
    void DestroyReleasedContexts();
    OpaqueJSValue* ToHandle(OpaqueJSContext* ctx, JSValue v);
    OpaqueJSValue* BorrowHandle(OpaqueJSContext* ctx, JSValueConst v);
    CallbackObjectData* FindCallbackData(const OpaqueJSValue* handle) const;
    CallbackObjectData* FindCallbackDataByPtr(void* ptr) const;
    void NotifyObjectFinalized(void* ptr, OpaqueJSValue* handle);
    void CollectGarbage();
    void DrainMicrotasks();
    void RefreshDeadline();
    void EnterVm();
    void ExitVm();
    void UpdateStackLimit();
};

struct VmEntryScope {
    OpaqueJSContextGroup* group;

    explicit VmEntryScope(OpaqueJSContextGroup* grp) : group(grp) {
        if (group) group->EnterVm();
    }
    VmEntryScope(const VmEntryScope&) = delete;
    VmEntryScope& operator=(const VmEntryScope&) = delete;
    ~VmEntryScope() {
        if (group) group->ExitVm();
    }
};

struct OpaqueJSContext {
    std::atomic<std::uint32_t> refCount{1};
    OpaqueJSContextGroup* group = nullptr;
    JSContext* qctx = nullptr;
    OpaqueJSValue* globalObject = nullptr;
    JSValue globalExoticInterceptor = JS_UNDEFINED;
    JSValue dateConstructor = JS_UNDEFINED;
    JSValue errorConstructor = JS_UNDEFINED;
    JSValue regExpConstructor = JS_UNDEFINED;
    JSValue reflectSet = JS_UNDEFINED;
    JscDetail::FlatPointerMap<OpaqueJSClass*, OpaqueJSValue*> classPrototypes;
    OpaqueJSValue* unhandledRejectionCallback = nullptr;
    std::vector<std::pair<JSValue, JSValue>> pendingUnhandledRejections;
    std::string name;
    bool hasName = false;
    bool remoteInspectionEnabled = true;
    bool includesNativeCallStack = true;

    OpaqueJSContext(OpaqueJSContextGroup* grp, OpaqueJSClass* globalObjectClass);
    ~OpaqueJSContext();
};

struct OpaqueJSPropertyNameArray {
    std::atomic<std::uint32_t> refCount{1};
    std::vector<JSStringRef> names;

    ~OpaqueJSPropertyNameArray();
};

struct OpaqueJSPropertyNameAccumulator {
    std::vector<JSStringRef> names;
    JscDetail::FlatSortedSet<std::string> seen;

    ~OpaqueJSPropertyNameAccumulator();
    void AddName(JSStringRef name);
};

struct OpaqueJSScript {
    std::atomic<std::uint32_t> refCount{1};
    OpaqueJSContextGroup* group = nullptr;
    std::string url;
    int startingLineNumber = 1;
    std::string source;

    ~OpaqueJSScript();
};

struct OpaqueJSWeak {
    std::atomic<std::uint32_t> refCount{1};
    OpaqueJSContextGroup* group = nullptr;
    OpaqueJSValue* object = nullptr;
};

struct OpaqueJSWeakObjectMap {
    OpaqueJSContextGroup* group = nullptr;
    void* privateData = nullptr;
    JSWeakMapDestroyedCallback destroyedCallback = nullptr;
    JscDetail::FlatPointerMap<void*, OpaqueJSValue*> entries;

    ~OpaqueJSWeakObjectMap();
};

struct CallbackPinScope {
    OpaqueJSContextGroup* group = nullptr;
    std::vector<OpaqueJSValue*> newlyPinned;

    explicit CallbackPinScope(OpaqueJSContextGroup* grp) : group(grp) {}
    void Pin(const OpaqueJSValue* val) {
        if (!group || !val) return;
        auto* mutVal = const_cast<OpaqueJSValue*>(val);
        if (group->activeCallbackPins.insert(mutVal).second) {
            newlyPinned.push_back(mutVal);
        }
    }
    ~CallbackPinScope() {
        if (!group) return;
        for (auto* val : newlyPinned) {
            group->activeCallbackPins.erase(val);
        }
    }
};

std::string JsStringToUtf8(const GuestJSString* str);
GuestJSString* Utf8ToJsString(const std::string& utf8);
GuestJSString* JsValueToJsString(JSContext* qctx, JSValueConst val);
JSValue JsStringToJsValue(JSContext* qctx, const GuestJSString* str);
void InstallErrorInfo(JSContext* qctx, JSValueConst global);
JSAtom JsStringToAtom(JSContext* qctx, const GuestJSString* str);
GuestJSString* AtomToJsString(JSContext* qctx, JSAtom atom);
std::string AtomToUtf8(JSContext* qctx, JSAtom atom);

OpaqueJSWeakObjectMap* CreateWeakObjectMap(OpaqueJSContext* ctx, void* privateData, JSWeakMapDestroyedCallback callback);

void CapturePendingException(OpaqueJSContext* ctx, JSValueRef* exception);
void InstallDateConstructor(OpaqueJSContextGroup* group, JSContext* qctx);
void SetExceptionValue(OpaqueJSContext* ctx, JSValueRef* exception, JSValue excVal);
void InstallRegExpLegacyProperties(JSContext* qctx);
void RegisterCallbackClasses(OpaqueJSContextGroup* group);
void DefineToPrimitive(OpaqueJSContext* ctx, JSValueConst target, bool forGlobalObject);
void RunClassInitialize(OpaqueJSContext* ctx, OpaqueJSValue* objHandle, OpaqueJSClass* jsClass);
void RunClassFinalize(CallbackObjectData* data);
OpaqueJSValue* GetOrCreateClassPrototype(OpaqueJSContext* ctx, OpaqueJSClass* jsClass);
void DefineConsoleObject(OpaqueJSContext* ctx, JSValueConst global);
OpaqueJSValue* MakeCallbackObject(OpaqueJSContext* ctx, OpaqueJSClass* jsClass, void* data);
bool IsObjectCallable(const OpaqueJSContext* ctx, OpaqueJSValue* object);

inline JSValueConst ValueOrNull(const OpaqueJSValue* value) {
    return value ? value->qval : JS_NULL;
}

}  // namespace NKWebKit
