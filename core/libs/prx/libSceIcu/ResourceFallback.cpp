#include "prx/libSceIcu/include/ResourceFallback.hpp"
#include "prx/libSceIcu/CanonicalIteratorObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/DateTimePatternGeneratorBackend.hpp"
#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include "prx/libc/include/General.hpp"
#include "resource.h"
#include "unicode/udata.h"
#include "unicode/unistr.h"
#include "unicode/ures.h"
#include "unicode/uversion.h"
#include "uresdata.h"
#include "uresimp.h"
#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using Slot = const void*;

constexpr std::size_t PageSize = 4096;
constexpr std::int32_t Unwritten = std::numeric_limits<std::int32_t>::min();
constexpr std::size_t PutSlot = 3;
constexpr std::size_t ValueSlots = 16;
constexpr std::size_t StringSlots = 11;

struct GuestValue {
    const void* vtable;
    ::ResourceData data;
    Resource resource;
    std::uint32_t tracer;
};

static_assert(sizeof(GuestValue) == 80);
static_assert(offsetof(GuestValue, data) == 8);
static_assert(offsetof(GuestValue, resource) == 72);
static_assert(sizeof(icu::ResourceArray) == 24);
static_assert(sizeof(icu::ResourceTable) == 40);

struct GuestString {
    const void* vtable;
    std::int16_t flags;
    std::uint16_t padding;
    std::int32_t length;
    std::int32_t capacity;
    std::uint32_t gap;
    const char16_t* array;
    std::uint8_t rest[32];
};

static_assert(sizeof(GuestString) == 64);
static_assert(offsetof(GuestString, flags) == 8);
static_assert(offsetof(GuestString, length) == 12);
static_assert(offsetof(GuestString, capacity) == 16);
static_assert(offsetof(GuestString, array) == 24);

constexpr std::size_t StringHead = offsetof(GuestString, rest);
constexpr std::int16_t Bogus = 1;
constexpr std::int16_t StackBuffer = 2;
constexpr std::int16_t RefCounted = 4;
constexpr std::int16_t ReadonlyAlias = 8;
constexpr std::int16_t OpenGetBuffer = 16;
constexpr std::int32_t MaxShortLength = 0x3ff;
constexpr std::int32_t LengthIsLarge = 0xffe0;
constexpr std::int32_t LengthShift = 5;

template<std::size_t Count>
struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    Slot slots[Count];
};

template<class TFunction>
Slot At(TFunction* function) {
    return reinterpret_cast<Slot>(function);
}

class PreservedErrno {
public:
    PreservedErrno() : saved(errno) {}
    ~PreservedErrno() {
        if (active) errno = saved;
    }
    PreservedErrno(const PreservedErrno&) = delete;
    PreservedErrno& operator=(const PreservedErrno&) = delete;

    void Release() {
        errno = saved;
        active = false;
    }

    void Capture() {
        saved = errno;
        active = true;
    }

private:
    int saved;
    bool active = true;
};

void ReadBytes(void* destination, const void* source, std::size_t size, const char* caller) {
    if (!source || !GuestCopyIn_nid_no_patch(destination, source, size)) GuestFault_nid_no_patch(caller);
}

template<class TValue>
TValue Read(const void* source, const char* caller) {
    TValue value{};
    ReadBytes(&value, source, sizeof(value), caller);
    return value;
}

void WriteBytes(void* destination, const void* source, std::size_t size, const char* caller) {
    if (!destination || !GuestCopyOut_nid_no_patch(destination, source, size)) GuestFault_nid_no_patch(caller);
}

template<class TValue>
void Write(void* destination, const TValue& value, const char* caller) {
    WriteBytes(destination, &value, sizeof(value), caller);
}

void RequireWritable(void* destination, std::size_t size, const char* caller) {
    if (!GuestWritable_nid_no_patch(destination, size)) GuestFault_nid_no_patch(caller);
}

void* FieldAt(const UResourceBundle* bundle, std::size_t offset) {
    return reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(bundle) + offset);
}

void RequireString(const char* text, const char* caller) {
    std::array<char, PageSize> page;
    for (;;) {
        const std::size_t size = PageSize - reinterpret_cast<std::uintptr_t>(text) % PageSize;
        ReadBytes(page.data(), text, size, caller);
        if (std::memchr(page.data(), 0, size)) return;
        text += size;
    }
}

class Status {
public:
    Status(std::int32_t* guestStatus, const char* callerName)
        : guest(guestStatus), caller(callerName), stored(Read<std::int32_t>(guestStatus, callerName)),
          code(static_cast<UErrorCode>(stored)) {}

    bool Failed() const {
        return U_FAILURE(code);
    }

    UErrorCode& Host() {
        return code;
    }

    void Fail(UErrorCode error) {
        code = error;
        Store();
    }

    void Store() {
        const auto value = static_cast<std::int32_t>(code);
        if (value == stored) return;
        Write(guest, value, caller);
        stored = value;
    }

    void Load() {
        stored = Read<std::int32_t>(guest, caller);
        code = static_cast<UErrorCode>(stored);
    }

private:
    std::int32_t* guest;
    const char* caller;
    std::int32_t stored;
    UErrorCode code;
};

template<class TLookup>
UResourceBundle* Fill(UResourceBundle* fillIn, const char* caller, TLookup lookup) {
    if (!fillIn || GuestWritable_nid_no_patch(fillIn, sizeof(UResourceBundle))) return lookup(fillIn);
    icu::StackUResourceBundle probe;
    probe.ref().fSize = -1;
    lookup(probe.getAlias());
    if (probe.ref().fSize != -1) GuestFault_nid_no_patch(caller);
    return fillIn;
}

bool CheckTableKey(const UResourceBundle* bundle, const char* key, Status& status, const char* caller) {
    if (!bundle || !key) {
        status.Fail(U_ILLEGAL_ARGUMENT_ERROR);
        return false;
    }
    const auto state = Read<UResourceBundle>(bundle, caller);
    if (URES_IS_TABLE(RES_GET_TYPE(state.fRes))) {
        if (!state.fData) GuestFault_nid_no_patch(caller);
        RequireString(key, caller);
    }
    return true;
}

UResourceBundle* LookUp(const UResourceBundle* bundle, const char* key, UResourceBundle* fillIn, UErrorCode& status,
    const char* caller) {
    if (bundle) {
        const auto type = RES_GET_TYPE(Read<UResourceBundle>(bundle, caller).fRes);
        if (key && URES_IS_TABLE(type)) RequireString(key, caller);
    }
    const std::lock_guard lock(Icu::hostDefaultLocaleMutex);
    const std::string locale = Icu::DefaultLocaleName();
    if (!Icu::DateTimePatternGeneratorBackend::SetDefaultLocale(locale.c_str())) NotImplemented_nid_no_patch(caller);
    icu::StackUResourceBundle found;
    ures_getByKeyWithFallback(bundle, key, found.getAlias(), &status);
    if (U_FAILURE(status)) return fillIn;
    if (fillIn) RequireWritable(fillIn, sizeof(UResourceBundle), caller);
    UErrorCode copied = U_ZERO_ERROR;
    UResourceBundle* const result = ures_copyResb(fillIn, found.getAlias(), &copied);
    if (U_FAILURE(copied)) status = copied;
    return result;
}

std::string PackageName(const char* path) {
    constexpr std::string_view consoleTree = "icudt68l" U_TREE_SEPARATOR_STRING;
    const std::string_view name = path;
    if (!name.starts_with(consoleTree)) return path;
    return std::string(U_ICUDATA_NAME U_TREE_SEPARATOR_STRING).append(name.substr(consoleTree.size()));
}

bool AdvanceIterator(UResourceBundle* bundle, const char* caller) {
    const auto state = Read<UResourceBundle>(bundle, caller);
    if (state.fIndex == state.fSize - 1) return false;
    RequireWritable(FieldAt(bundle, offsetof(UResourceBundle, fIndex)), sizeof(state.fIndex), caller);
    return true;
}

const Vtable<StringSlots>& StringTable() {
    static const Vtable<StringSlots> table{
        0, nullptr,
        {At(&_ZN6icu_6813UnicodeStringD1Ev_nid_postfix), At(&_ZN6icu_6813UnicodeStringD0Ev_nid_postfix),
         At(&_ZNK6icu_6813UnicodeString17getDynamicClassIDEv_nid_postfix), At(&_ZNK6icu_6813UnicodeString14extractBetweenEiiRS0__nid_postfix),
         At(&_ZN6icu_6813UnicodeString20handleReplaceBetweenEiiRKS0__nid_postfix), At(&_ZN6icu_6813UnicodeString4copyEiii_nid_postfix),
         At(&_ZNK6icu_6813UnicodeString11hasMetaDataEv_nid_postfix), At(&_ZNK6icu_6813UnicodeString5cloneEv_nid_postfix),
         At(&_ZNK6icu_6813UnicodeString9getLengthEv_nid_postfix), At(&_ZNK6icu_6813UnicodeString9getCharAtEi_nid_postfix),
         At(&_ZNK6icu_6813UnicodeString11getChar32AtEi_nid_postfix)}};
    return table;
}

void PointAt(GuestString& string, const char16_t* text, std::int32_t length) {
    if (text[length] != 0) {
        string.flags = Bogus;
        string.array = nullptr;
        string.capacity = 0;
        return;
    }
    string.array = text;
    string.capacity = length + 1;
    if (length <= MaxShortLength) {
        string.flags = static_cast<std::int16_t>(ReadonlyAlias | (length << LengthShift));
    } else {
        string.flags = static_cast<std::int16_t>(ReadonlyAlias | LengthIsLarge);
        string.length = length;
    }
}

void AliasString(void* destination, const char16_t* text, std::int32_t length, const char* caller) {
    GuestString string{};
    ReadBytes(&string, destination, StringHead, caller);
    if (string.flags & OpenGetBuffer) return;
    RequireWritable(destination, StringHead, caller);
    if (string.flags & RefCounted) {
        auto* count = reinterpret_cast<std::int32_t*>(const_cast<char16_t*>(string.array)) - 1;
        RequireWritable(count, sizeof(*count), caller);
        if (std::atomic_ref<std::int32_t>(*count).fetch_sub(1) == 1) uprv_free_nid_postfix(count);
    }
    PointAt(string, text, length);
    WriteBytes(destination, &string, StringHead, caller);
}

class Value {
public:
    Value(const void* self, const char* caller) : guest(Read<GuestValue>(self, caller)) {
        host.setData(guest.data);
        host.setResource(guest.resource, icu::ResourceTracer());
    }

    Value(const Value&) = delete;
    Value& operator=(const Value&) = delete;

    const icu::ResourceDataValue* operator->() const {
        return &host;
    }

    const ::ResourceData& Data() const {
        return guest.data;
    }

    Resource Handle() const {
        return guest.resource;
    }

private:
    GuestValue guest;
    icu::ResourceDataValue host;
};

template<auto Method>
auto ReadSized(const void* self, std::int32_t* length, std::int32_t* guestStatus, const char* caller) {
    const PreservedErrno preserved;
    Status status(guestStatus, caller);
    std::int32_t count = 0;
    using Result = decltype((std::declval<const icu::ResourceDataValue&>().*Method)(count, status.Host()));
    if (status.Failed()) return Result{};
    const Value value(self, caller);
    const Result result = (value.operator->()->*Method)(count, status.Host());
    Write(length, count, caller);
    status.Store();
    return result;
}

template<auto Method>
auto ReadScalar(const void* self, std::int32_t* guestStatus, const char* caller) {
    const PreservedErrno preserved;
    Status status(guestStatus, caller);
    using Result = decltype((std::declval<const icu::ResourceDataValue&>().*Method)(status.Host()));
    if (status.Failed()) return Result{};
    const Value value(self, caller);
    const Result result = (value.operator->()->*Method)(status.Host());
    status.Store();
    return result;
}

std::int32_t FillStrings(const Value& value, std::uint8_t* destination, std::int32_t capacity, Status& status, const char* caller) {
    const icu::ResourceArray array = value->getArray(status.Host());
    if (status.Failed()) return 0;
    if (destination ? capacity < 0 : capacity != 0) {
        status.Host() = U_ILLEGAL_ARGUMENT_ERROR;
        return 0;
    }
    const std::int32_t count = array.getSize();
    if (count > capacity) {
        status.Host() = U_BUFFER_OVERFLOW_ERROR;
        return count;
    }
    for (std::int32_t index = 0; index < count; ++index) {
        std::int32_t length = 0;
        const char16_t* text = res_getStringNoTrace(&value.Data(), array.internalGetResource(&value.Data(), index), &length);
        if (!text) {
            status.Host() = U_RESOURCE_TYPE_MISMATCH;
            return 0;
        }
        AliasString(destination + static_cast<std::size_t>(index) * sizeof(GuestString), text, length, caller);
    }
    return count;
}

void APS5_VABI ValueDestroy(void*) {}

void APS5_VABI ValueDelete(void*) {
    GuestFault_nid_no_patch(__func__);
}

const void* APS5_VABI ValueGetDynamicClassId(const void*) {
    return nullptr;
}

std::int32_t APS5_VABI ValueGetType(const void* self) {
    const PreservedErrno preserved;
    return Value(self, __func__)->getType();
}

const char16_t* APS5_VABI ValueGetString(const void* self, std::int32_t* length, std::int32_t* status) {
    return ReadSized<&icu::ResourceDataValue::getString>(self, length, status, __func__);
}

const char16_t* APS5_VABI ValueGetAliasString(const void* self, std::int32_t* length, std::int32_t* status) {
    return ReadSized<&icu::ResourceDataValue::getAliasString>(self, length, status, __func__);
}

std::int32_t APS5_VABI ValueGetInt(const void* self, std::int32_t* status) {
    return ReadScalar<&icu::ResourceDataValue::getInt>(self, status, __func__);
}

std::uint32_t APS5_VABI ValueGetUInt(const void* self, std::int32_t* status) {
    return ReadScalar<&icu::ResourceDataValue::getUInt>(self, status, __func__);
}

const std::int32_t* APS5_VABI ValueGetIntVector(const void* self, std::int32_t* length, std::int32_t* status) {
    return ReadSized<&icu::ResourceDataValue::getIntVector>(self, length, status, __func__);
}

const std::uint8_t* APS5_VABI ValueGetBinary(const void* self, std::int32_t* length, std::int32_t* status) {
    return ReadSized<&icu::ResourceDataValue::getBinary>(self, length, status, __func__);
}

void* APS5_VABI ValueGetArray(void* result, const void* self, std::int32_t* status) {
    const PreservedErrno preserved;
    Write(result, ReadScalar<&icu::ResourceDataValue::getArray>(self, status, __func__), __func__);
    return result;
}

void* APS5_VABI ValueGetTable(void* result, const void* self, std::int32_t* status) {
    const PreservedErrno preserved;
    Write(result, ReadScalar<&icu::ResourceDataValue::getTable>(self, status, __func__), __func__);
    return result;
}

std::int8_t APS5_VABI ValueIsNoInheritanceMarker(const void* self) {
    const PreservedErrno preserved;
    return Value(self, __func__)->isNoInheritanceMarker();
}

std::int32_t APS5_VABI ValueGetStringArray(const void* self, void* destination, std::int32_t capacity, std::int32_t* guestStatus) {
    const PreservedErrno preserved;
    Status status(guestStatus, __func__);
    if (status.Failed()) return 0;
    const Value value(self, __func__);
    const std::int32_t count = FillStrings(value, static_cast<std::uint8_t*>(destination), capacity, status, __func__);
    status.Store();
    return count;
}

std::int32_t APS5_VABI ValueGetStringArrayOrStringAsArray(const void* self, void* destination, std::int32_t capacity,
    std::int32_t* guestStatus) {
    const PreservedErrno preserved;
    Status status(guestStatus, __func__);
    if (status.Failed()) return 0;
    const Value value(self, __func__);
    if (URES_IS_ARRAY(value.Handle())) {
        const std::int32_t count = FillStrings(value, static_cast<std::uint8_t*>(destination), capacity, status, __func__);
        status.Store();
        return count;
    }
    if (destination ? capacity < 0 : capacity != 0) {
        status.Fail(U_ILLEGAL_ARGUMENT_ERROR);
        return 0;
    }
    if (capacity < 1) {
        status.Fail(U_BUFFER_OVERFLOW_ERROR);
        return 1;
    }
    std::int32_t length = 0;
    const char16_t* text = res_getStringNoTrace(&value.Data(), value.Handle(), &length);
    if (!text) {
        status.Fail(U_RESOURCE_TYPE_MISMATCH);
        return 0;
    }
    AliasString(destination, text, length, __func__);
    return 1;
}

void* APS5_VABI ValueGetStringOrFirstOfArray(void* result, const void* self, std::int32_t* guestStatus) {
    const PreservedErrno preserved;
    GuestString string{};
    string.vtable = StringTable().slots;
    string.flags = StackBuffer;
    Status status(guestStatus, __func__);
    if (!status.Failed()) {
        const Value value(self, __func__);
        std::int32_t length = 0;
        const char16_t* text = res_getStringNoTrace(&value.Data(), value.Handle(), &length);
        if (!text) {
            const icu::ResourceArray array = value->getArray(status.Host());
            if (!status.Failed() && array.getSize() > 0) {
                text = res_getStringNoTrace(&value.Data(), array.internalGetResource(&value.Data(), 0), &length);
            }
        }
        if (text) PointAt(string, text, length);
        else status.Host() = U_RESOURCE_TYPE_MISMATCH;
        status.Store();
    }
    Write(result, string, __func__);
    return result;
}

const Vtable<ValueSlots>& ValueTable() {
    static const Vtable<ValueSlots> table{
        0, nullptr,
        {At(&ValueDestroy), At(&ValueDelete), At(&ValueGetDynamicClassId), At(&ValueGetType),
         At(&ValueGetString), At(&ValueGetAliasString), At(&ValueGetInt), At(&ValueGetUInt), At(&ValueGetIntVector),
         At(&ValueGetBinary), At(&ValueGetArray), At(&ValueGetTable), At(&ValueIsNoInheritanceMarker), At(&ValueGetStringArray),
         At(&ValueGetStringArrayOrStringAsArray), At(&ValueGetStringOrFirstOfArray)}};
    return table;
}

struct Item {
    std::optional<std::string> key;
    ::ResourceData data;
    Resource resource;
    std::int8_t noFallback;
};

class Collector : public icu::ResourceSink {
public:
    void put(const char* key, icu::ResourceValue& value, UBool noFallback, UErrorCode&) override {
        const auto& source = static_cast<const icu::ResourceDataValue&>(value);
        items.push_back({key ? std::optional<std::string>(key) : std::nullopt, source.getData(), source.getResource(), noFallback});
    }

    const std::vector<Item>& Items() const {
        return items;
    }

private:
    std::vector<Item> items;
};

void Put(void* sink, const char* key, GuestValue& value, std::int8_t noFallback, std::int32_t* status, PreservedErrno& preserved, const char* caller) {
    using Method = void (APS5_VABI*)(void*, const char*, void*, std::int8_t, std::int32_t*);
    const auto* slots = Read<const Slot*>(sink, caller);
    const auto method = reinterpret_cast<Method>(const_cast<void*>(Read<Slot>(slots + PutSlot, caller)));
    if (!method) GuestFault_nid_no_patch(caller);
    preserved.Release();
    method(sink, key, &value, noFallback, status);
    preserved.Capture();
}

}

extern "C" {

UResourceBundle* APS5_VABI ures_openDirect_nid_postfix(const char* path, const char* localeID, std::int32_t* guestStatus) {
    const PreservedErrno preserved;
    Status status(guestStatus, __func__);
    if (status.Failed()) return nullptr;
    if (path) RequireString(path, __func__);
    if (localeID) RequireString(localeID, __func__);
    const std::string locale = localeID ? localeID : Icu::DefaultLocaleName();
    const std::string package = path ? PackageName(path) : std::string();
    UResourceBundle* const bundle = ures_openDirect(path ? package.c_str() : nullptr, locale.c_str(), &status.Host());
    if (bundle && !localeID) {
        ures_close(bundle);
        GuestFault_nid_no_patch(__func__);
    }
    status.Store();
    return bundle;
}

void APS5_VABI ures_resetIterator_nid_postfix(UResourceBundle* bundle) {
    const PreservedErrno preserved;
    if (bundle) Write(FieldAt(bundle, offsetof(UResourceBundle, fIndex)), std::int32_t{-1}, __func__);
}

UResourceBundle* APS5_VABI ures_getNextResource_nid_postfix(UResourceBundle* bundle, UResourceBundle* fillIn,
    std::int32_t* guestStatus) {
    const PreservedErrno preserved;
    if (!guestStatus) return fillIn;
    Status status(guestStatus, __func__);
    if (status.Failed()) return fillIn;
    if (!bundle) {
        status.Fail(U_ILLEGAL_ARGUMENT_ERROR);
        return fillIn;
    }
    if (!AdvanceIterator(bundle, __func__)) {
        status.Fail(U_INDEX_OUTOFBOUNDS_ERROR);
        return fillIn;
    }
    UResourceBundle* const result = Fill(fillIn, __func__, [&](UResourceBundle* target) {
        return ures_getNextResource(bundle, target, &status.Host());
    });
    status.Store();
    return result;
}

const char16_t* APS5_VABI ures_getNextString_nid_postfix(UResourceBundle* bundle, std::int32_t* length, const char** key,
    std::int32_t* guestStatus) {
    const PreservedErrno preserved;
    if (!guestStatus) return nullptr;
    Status status(guestStatus, __func__);
    if (status.Failed()) return nullptr;
    if (!bundle) {
        status.Fail(U_ILLEGAL_ARGUMENT_ERROR);
        return nullptr;
    }
    if (!AdvanceIterator(bundle, __func__)) {
        status.Fail(U_INDEX_OUTOFBOUNDS_ERROR);
        return nullptr;
    }
    const auto state = Read<UResourceBundle>(bundle, __func__);
    if (!state.fData && state.fRes == 0) {
        Write(FieldAt(bundle, offsetof(UResourceBundle, fIndex)), static_cast<std::int32_t>(static_cast<std::uint32_t>(state.fIndex) + 1u), __func__);
        if (length) Write(length, std::int32_t{0}, __func__);
        static constexpr char16_t empty = 0;
        return &empty;
    }
    std::int32_t foundLength = Unwritten;
    const char* foundKey = nullptr;
    const char16_t* const text = ures_getNextString(bundle, &foundLength, &foundKey, &status.Host());
    if (key && foundKey) Write(key, foundKey, __func__);
    if (length && foundLength != Unwritten) Write(length, foundLength, __func__);
    status.Store();
    return text;
}

UResourceBundle* APS5_VABI ures_getByKey_nid_postfix(const UResourceBundle* bundle, const char* key,
    UResourceBundle* fillIn, std::int32_t* guestStatus) {
    const PreservedErrno preserved;
    if (!guestStatus) return fillIn;
    Status status(guestStatus, __func__);
    if (status.Failed()) return fillIn;
    if (!CheckTableKey(bundle, key, status, __func__)) return fillIn;
    UResourceBundle* const result = Fill(fillIn, __func__, [&](UResourceBundle* target) {
        return ures_getByKey(bundle, key, target, &status.Host());
    });
    status.Store();
    return result;
}

const char16_t* APS5_VABI ures_getStringByKey_nid_postfix(const UResourceBundle* bundle, const char* key,
    std::int32_t* length, std::int32_t* guestStatus) {
    const PreservedErrno preserved;
    if (!guestStatus) return nullptr;
    Status status(guestStatus, __func__);
    if (status.Failed()) return nullptr;
    if (!CheckTableKey(bundle, key, status, __func__)) return nullptr;
    std::int32_t foundLength = Unwritten;
    const char16_t* const text = ures_getStringByKey(bundle, key, &foundLength, &status.Host());
    if (length && foundLength != Unwritten) Write(length, foundLength, __func__);
    status.Store();
    return text;
}

UResourceBundle* APS5_VABI ures_getByKeyWithFallback_nid_postfix(const UResourceBundle* bundle, const char* key,
    UResourceBundle* fillIn, std::int32_t* guestStatus) {
    const PreservedErrno preserved;
    if (!guestStatus) return fillIn;
    Status status(guestStatus, __func__);
    if (status.Failed()) return fillIn;
    UResourceBundle* const result = LookUp(bundle, key, fillIn, status.Host(), __func__);
    status.Store();
    return result;
}

void APS5_VABI ures_getValueWithFallback_nid_postfix(const UResourceBundle* bundle, const char* path, UResourceBundle* fillIn,
    void* value, std::int32_t* guestStatus) {
    const PreservedErrno preserved;
    Status status(guestStatus, __func__);
    if (status.Failed()) return;
    if (!path) {
        status.Fail(U_ILLEGAL_ARGUMENT_ERROR);
        return;
    }
    const UResourceBundle* found = bundle;
    if (Read<char>(path, __func__) != 0) {
        found = LookUp(bundle, path, fillIn, status.Host(), __func__);
        status.Store();
        if (status.Failed()) return;
    }
    const auto state = Read<UResourceBundle>(found, __func__);
    GuestValue result{};
    if (state.fData) result.data = state.getResData();
    result.resource = state.fRes;
    if (!value) GuestFault_nid_no_patch(__func__);
    WriteBytes(static_cast<std::uint8_t*>(value) + offsetof(GuestValue, data), &result.data,
        offsetof(GuestValue, tracer) - offsetof(GuestValue, data), __func__);
}

void APS5_VABI ures_getAllItemsWithFallback_nid_postfix(const UResourceBundle* bundle, const char* path, void* sink,
    std::int32_t* guestStatus) {
    PreservedErrno preserved;
    Status status(guestStatus, __func__);
    if (status.Failed()) return;
    if (!path) {
        status.Fail(U_ILLEGAL_ARGUMENT_ERROR);
        return;
    }
    icu::StackUResourceBundle stack;
    const UResourceBundle* found = bundle;
    if (Read<char>(path, __func__) != 0) {
        found = LookUp(bundle, path, stack.getAlias(), status.Host(), __func__);
        status.Store();
        if (status.Failed()) return;
    }
    const auto state = Read<UResourceBundle>(found, __func__);
    if (!state.fData) GuestFault_nid_no_patch(__func__);
    Collector collector;
    ures_getAllItemsWithFallback(found, "", collector, status.Host());
    status.Store();
    const char* key = state.fKey;
    GuestValue value{};
    for (const Item& item : collector.Items()) {
        if (&item != &collector.Items().front()) key = item.key ? item.key->c_str() : nullptr;
        value = {ValueTable().slots, item.data, item.resource, 0};
        Put(sink, key, value, item.noFallback, guestStatus, preserved, __func__);
        status.Load();
        if (status.Failed()) return;
    }
}

const char* APS5_VABI ures_getVersionNumber_nid_postfix(const UResourceBundle* bundle) {
    const PreservedErrno preserved;
    if (!bundle) return nullptr;
    if (!Read<UResourceBundle>(bundle, __func__).fVersion) {
        RequireWritable(FieldAt(bundle, offsetof(UResourceBundle, fVersion)), sizeof(char*), __func__);
    }
    return ures_getVersionNumberInternal(bundle);
}

void APS5_VABI ures_getVersion_nid_postfix(const UResourceBundle* bundle, std::uint8_t* version) {
    const PreservedErrno preserved;
    if (!bundle) return;
    const char* const number = ures_getVersionNumber_nid_postfix(bundle);
    if (!version) return;
    UVersionInfo parsed{};
    u_versionFromString(parsed, number);
    WriteBytes(version, parsed, sizeof(parsed), __func__);
}

}
