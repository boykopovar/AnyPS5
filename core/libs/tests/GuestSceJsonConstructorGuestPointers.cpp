#include "prx/libSceJson/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iterator>
#include <string>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace SceJson;

constexpr int ErrorNotInitialized = static_cast<int>(0x80848110);
constexpr int ErrorAlreadyInitialized = static_cast<int>(0x80848111);

namespace {

long liveAllocations = 0;
long allocatorCalls = 0;
std::function<void()> onAllocate;
std::function<void()> onDeallocate;

void RunOnce(std::function<void()>& callback) {
    if (callback) std::exchange(callback, nullptr)();
}

void Require(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "libSceJson constructor guest pointer test failed at line %d\n", line);
    std::abort();
}

#define CHECK(cond) Require((cond), __LINE__)

template<typename TCall>
bool Faults(TCall&& call) {
    try {
        call();
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

template<typename TCall>
bool FaultsAs(TCall&& call, const char* function) {
    try {
        call();
    } catch (const GuestFaultError& error) {
        return std::string(error.what()).find(function) != std::string::npos;
    }
    return false;
}

void* APS5_VABI TestAllocate(MemAllocator*, std::size_t size, void* userData) {
    CHECK(userData == &liveAllocations);
    RunOnce(onAllocate);
    ++allocatorCalls;
    ++liveAllocations;
    return std::malloc(size);
}

void APS5_VABI TestDeallocate(MemAllocator*, void* pointer, void* userData) {
    CHECK(userData == &liveAllocations);
    RunOnce(onDeallocate);
    if (pointer != nullptr) --liveAllocations;
    std::free(pointer);
}

void* const AllocatorVtable[] = {nullptr, nullptr, reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestDeallocate)};
MemAllocator allocator {AllocatorVtable};

struct GuardedPages {
    std::size_t pageSize = 0;
    std::uint8_t* mapped = nullptr;
    std::uint8_t* unmapped = nullptr;
    std::uint8_t* readOnly = nullptr;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        mapped = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE, PAGE_NOACCESS));
        CHECK(mapped != nullptr);
        CHECK(VirtualAlloc(mapped, pageSize, MEM_COMMIT, PAGE_READWRITE) == mapped);
        unmapped = mapped + pageSize;
        readOnly = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        CHECK(readOnly != nullptr);
        std::memset(readOnly, 0xa5, pageSize);
        DWORD previous = 0;
        CHECK(VirtualProtect(readOnly, pageSize, PAGE_READONLY, &previous) != 0);
#else
        pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* region = mmap(nullptr, pageSize * 2, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        CHECK(region != MAP_FAILED);
        CHECK(mprotect(region, pageSize, PROT_READ | PROT_WRITE) == 0);
        mapped = static_cast<std::uint8_t*>(region);
        unmapped = mapped + pageSize;
        void* readonlyRegion = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        CHECK(readonlyRegion != MAP_FAILED);
        readOnly = static_cast<std::uint8_t*>(readonlyRegion);
        std::memset(readOnly, 0xa5, pageSize);
        CHECK(mprotect(readOnly, pageSize, PROT_READ) == 0);
#endif
        std::memset(mapped, 0xa5, pageSize);
    }

    ~GuardedPages() {
#ifdef _WIN32
        if (mapped) VirtualFree(mapped, 0, MEM_RELEASE);
        if (readOnly) VirtualFree(readOnly, 0, MEM_RELEASE);
#else
        if (mapped) munmap(mapped, pageSize * 2);
        if (readOnly) munmap(readOnly, pageSize);
#endif
    }
};

void CheckRootParamConstructed(const RootParam& root) {
    CHECK(root.callback == nullptr);
    CHECK(root.context == nullptr);
    CHECK(root.nullValue != nullptr);
    CHECK(root.nullValue->type == TypeNull);
}

void CheckBytes(const void* memory, unsigned char expected, std::size_t bytes) {
    const auto* data = static_cast<const unsigned char*>(memory);
    for (std::size_t index = 0; index < bytes; ++index) CHECK(data[index] == expected);
}

void SetPageWritable(void* page, std::size_t size, bool writable) {
#ifdef _WIN32
    DWORD previous = 0;
    CHECK(VirtualProtect(page, size, writable ? PAGE_READWRITE : PAGE_READONLY, &previous) != 0);
#else
    CHECK(mprotect(page, size, writable ? (PROT_READ | PROT_WRITE) : PROT_READ) == 0);
#endif
}

template<typename TObject>
void PlaceObject(void* destination, const TObject& object) {
    std::memcpy(destination, &object, sizeof(object));
}

template<typename TObject>
TObject LoadObject(const void* source) {
    TObject object {};
    std::memcpy(&object, source, sizeof(object));
    return object;
}

void CheckScalarSetters(Value* value) {
    _ZN3sce4Json5Value3setEb_nid_no_patch(value, true);
    CHECK(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(value) == TypeBoolean);
    CHECK(*_ZNK3sce4Json5Value10getBooleanEv_nid_no_patch(value));
    _ZN3sce4Json5Value3setEl_nid_no_patch(value, -7);
    CHECK(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(value) == TypeInteger);
    CHECK(*_ZNK3sce4Json5Value10getIntegerEv_nid_no_patch(value) == -7);
    _ZN3sce4Json5Value3setEm_nid_no_patch(value, 9);
    CHECK(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(value) == TypeUInteger);
    CHECK(*_ZNK3sce4Json5Value11getUIntegerEv_nid_no_patch(value) == 9);
    _ZN3sce4Json5Value3setEd_nid_no_patch(value, 1.5);
    CHECK(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(value) == TypeReal);
    CHECK(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(value) == 1.5);
    _ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch(value, TypeNull);
    CHECK(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(value) == TypeNull);
    _ZN3sce4Json5Value3setEb_nid_no_patch(value, false);
    _ZN3sce4Json5Value5clearEv_nid_no_patch(value);
    CHECK(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(value) == TypeNull);
}

template<typename TCall>
bool FaultsKeepingErrno(TCall&& call, const char* function) {
    errno = 77;
    return FaultsAs(call, function) && errno == 77;
}

struct ValueReader {
    const char* function;
    void (*call)(Value*);
};

struct KeyReader {
    const char* function;
    void (*call)(Value*, const String*);
};

struct ValueConstructor {
    const char* function;
    void (*call)(Value*, const void*);
};

const String emptyKey {0, {}, 0, 15};

#define VALUE_READER(function, ...) {#function, [](Value* value) { static_cast<void>(function(value __VA_OPT__(,) __VA_ARGS__)); }}
#define KEY_READER(function) {#function, [](Value* value, const String* key) { static_cast<void>(function(value, key)); }}
#define VALUE_CONSTRUCTOR(function, Source) {#function, [](Value* self, const void* source) { function(self, static_cast<const Source*>(source)); }}

const ValueReader valueReaders[] = {
    VALUE_READER(_ZN3sce4Json5Value11referStringEv_nid_no_patch),
    VALUE_READER(_ZN3sce4Json5Value10referArrayEv_nid_no_patch),
    VALUE_READER(_ZN3sce4Json5Value11referObjectEv_nid_no_patch),
    VALUE_READER(_ZN3sce4Json5Value12referIntegerEv_nid_no_patch),
    VALUE_READER(_ZN3sce4Json5Value13referUIntegerEv_nid_no_patch),
    VALUE_READER(_ZN3sce4Json5Value9referRealEv_nid_no_patch),
    VALUE_READER(_ZN3sce4Json5Value12referBooleanEv_nid_no_patch),
    VALUE_READER(_ZN3sce4Json5Value10referValueEm_nid_no_patch, 0),
    VALUE_READER(_ZN3sce4Json5Value10referValueERKSbIcSt11char_traitsIcENS0_8StlAllocIcEEE_nid_no_patch, &emptyKey),
    VALUE_READER(_ZNK3sce4Json5Value9getStringEv_nid_no_patch),
    VALUE_READER(_ZNK3sce4Json5Value8getArrayEv_nid_no_patch),
    VALUE_READER(_ZNK3sce4Json5Value9getObjectEv_nid_no_patch),
    VALUE_READER(_ZNK3sce4Json5Value10getIntegerEv_nid_no_patch),
    VALUE_READER(_ZNK3sce4Json5Value11getUIntegerEv_nid_no_patch),
    VALUE_READER(_ZNK3sce4Json5Value7getRealEv_nid_no_patch),
    VALUE_READER(_ZNK3sce4Json5Value10getBooleanEv_nid_no_patch),
    VALUE_READER(_ZNK3sce4Json5Value8getValueEm_nid_no_patch, 0),
    VALUE_READER(_ZNK3sce4Json5Value8getValueERKSbIcSt11char_traitsIcENS0_8StlAllocIcEEE_nid_no_patch, &emptyKey),
};

const KeyReader keyReaders[] = {
    KEY_READER(_ZN3sce4Json5Value10referValueERKSbIcSt11char_traitsIcENS0_8StlAllocIcEEE_nid_no_patch),
    KEY_READER(_ZNK3sce4Json5Value8getValueERKSbIcSt11char_traitsIcENS0_8StlAllocIcEEE_nid_no_patch),
};

struct ValueSetter {
    const char* function;
    void (*call)(Value*, const void*);
};

const ValueConstructor valueConstructors[] = {
    VALUE_CONSTRUCTOR(_ZN3sce4Json5ValueC1ERKSbIcSt11char_traitsIcENS0_8StlAllocIcEEE_nid_no_patch, String),
    VALUE_CONSTRUCTOR(_ZN3sce4Json5ValueC2ERKSbIcSt11char_traitsIcENS0_8StlAllocIcEEE_nid_no_patch, String),
    VALUE_CONSTRUCTOR(_ZN3sce4Json5ValueC1ERKSt4listIS1_NS0_8StlAllocIS1_EEE_nid_no_patch, Array),
    VALUE_CONSTRUCTOR(_ZN3sce4Json5ValueC2ERKSt4listIS1_NS0_8StlAllocIS1_EEE_nid_no_patch, Array),
    VALUE_CONSTRUCTOR(_ZN3sce4Json5ValueC1ERKSt3mapISbIcSt11char_traitsIcENS0_8StlAllocIcEEES1_St4lessIS7_ENS5_ISt4pairIS7_S1_EEEE_nid_no_patch, Object),
    VALUE_CONSTRUCTOR(_ZN3sce4Json5ValueC2ERKSt3mapISbIcSt11char_traitsIcENS0_8StlAllocIcEEES1_St4lessIS7_ENS5_ISt4pairIS7_S1_EEEE_nid_no_patch, Object),
    VALUE_CONSTRUCTOR(_ZN3sce4Json5ValueC1ERKS1__nid_no_patch, Value),
    VALUE_CONSTRUCTOR(_ZN3sce4Json5ValueC2ERKS1__nid_no_patch, Value),
};

const ValueSetter valueSetters[] = {
    {"_ZN3sce4Json5Value3setERKSbIcSt11char_traitsIcENS0_8StlAllocIcEEE_nid_no_patch",
        [](Value* self, const void* source) { _ZN3sce4Json5Value3setERKSbIcSt11char_traitsIcENS0_8StlAllocIcEEE_nid_no_patch(self, static_cast<const String*>(source)); }},
    {"_ZN3sce4Json5Value3setERKSt4listIS1_NS0_8StlAllocIS1_EEE_nid_no_patch",
        [](Value* self, const void* source) { _ZN3sce4Json5Value3setERKSt4listIS1_NS0_8StlAllocIS1_EEE_nid_no_patch(self, static_cast<const Array*>(source)); }},
    {"_ZN3sce4Json5Value3setERKSt3mapISbIcSt11char_traitsIcENS0_8StlAllocIcEEES1_St4lessIS7_ENS5_ISt4pairIS7_S1_EEEE_nid_no_patch",
        [](Value* self, const void* source) { _ZN3sce4Json5Value3setERKSt3mapISbIcSt11char_traitsIcENS0_8StlAllocIcEEES1_St4lessIS7_ENS5_ISt4pairIS7_S1_EEEE_nid_no_patch(self, static_cast<const Object*>(source)); }},
    {"_ZN3sce4Json5Value3setERKS1__nid_no_patch",
        [](Value* self, const void* source) { _ZN3sce4Json5Value3setERKS1__nid_no_patch(self, static_cast<const Value*>(source)); }},
    {"_ZN3sce4Json5ValueaSERKS1__nid_no_patch",
        [](Value* self, const void* source) { CHECK(_ZN3sce4Json5ValueaSERKS1__nid_no_patch(self, static_cast<const Value*>(source)) == self); }},
};

void CheckInitializerAllocator(GuardedPages& pages) {
    const char* const initialize = "_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch";
    void* const withoutAllocate[] = {nullptr, nullptr, nullptr, AllocatorVtable[3]};
    auto* const straddling = pages.unmapped - 3 * sizeof(void*);
    std::memcpy(straddling, AllocatorVtable, 3 * sizeof(void*));
    const long calls = allocatorCalls;
    for (void* const* vtable : {withoutAllocate, reinterpret_cast<void* const*>(pages.unmapped), reinterpret_cast<void* const*>(straddling)}) {
        MemAllocator broken {vtable};
        const InitParameter parameter {&broken, &liveAllocations, 0};
        Initializer self {};
        CHECK(FaultsKeepingErrno([&] { _ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(&self, &parameter); }, initialize));
        CHECK(!self.initialized);
        CHECK(_ZN3sce4Json11s_initparamE_nid_no_patch == nullptr);
        CHECK(allocatorCalls == calls);
    }

    const auto revoke = [&] { SetPageWritable(pages.mapped, pages.pageSize, false); };
    const InitParameter parameter {&allocator, &liveAllocations, 0};
    auto* const self = reinterpret_cast<Initializer*>(pages.mapped);
    self->initialized = false;
    onAllocate = revoke;
    CHECK(FaultsKeepingErrno([&] { _ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(self, &parameter); }, initialize));
    SetPageWritable(pages.mapped, pages.pageSize, true);
    CHECK(!self->initialized);
    CHECK(_ZN3sce4Json11s_initparamE_nid_no_patch == nullptr);
    CHECK(liveAllocations == 0);

    CHECK(_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(self, &parameter) == 0);
    onDeallocate = revoke;
    CHECK(FaultsKeepingErrno([&] { _ZN3sce4Json11Initializer9terminateEv_nid_no_patch(self); }, "_ZN3sce4Json11Initializer9terminateEv_nid_no_patch"));
    SetPageWritable(pages.mapped, pages.pageSize, true);
    CHECK(liveAllocations == 0);
}

void CheckRevokedRootParam(GuardedPages& pages) {
    auto* const root = reinterpret_cast<RootParam*>(pages.mapped);
    for (const auto construct : {&_ZN3sce4Json9RootParamC1Ev_nid_no_patch, &_ZN3sce4Json9RootParamC2Ev_nid_no_patch}) {
        std::memset(root, 0, sizeof(*root));
        const long live = liveAllocations;
        onAllocate = [&] { SetPageWritable(pages.mapped, pages.pageSize, false); };
        errno = 77;
        CHECK(Faults([&] { construct(root); }));
        CHECK(errno == 77);
        SetPageWritable(pages.mapped, pages.pageSize, true);
        CHECK(root->nullValue == nullptr);
        CHECK(liveAllocations == live);
    }
}

void CheckValueConstructors(GuardedPages& pages) {
    Value text {};
    Value array {};
    Value object {};
    _ZN3sce4Json5ValueC1ENS0_9ValueTypeE_nid_no_patch(&text, TypeString);
    _ZN3sce4Json5ValueC1ENS0_9ValueTypeE_nid_no_patch(&array, TypeArray);
    _ZN3sce4Json5ValueC1ENS0_9ValueTypeE_nid_no_patch(&object, TypeObject);
    const void* const sources[] = {text.payload.string, array.payload.array, object.payload.object, &text};
    SetPageWritable(pages.readOnly, pages.pageSize, true);
    std::memset(pages.readOnly, 0xa5, pages.pageSize);
    SetPageWritable(pages.readOnly, pages.pageSize, false);
    auto* const revoked = reinterpret_cast<Value*>(pages.mapped);
    for (std::size_t index = 0; index < std::size(valueConstructors); ++index) {
        const auto& constructor = valueConstructors[index];
        const void* const source = sources[index / 2];
        const long calls = allocatorCalls;
        for (auto* page : {static_cast<std::uint8_t*>(nullptr), pages.unmapped, pages.readOnly})
            CHECK(FaultsKeepingErrno([&] { constructor.call(reinterpret_cast<Value*>(page), source); }, constructor.function));
        for (auto* page : {static_cast<std::uint8_t*>(nullptr), pages.unmapped}) {
            Value self {};
            CHECK(FaultsKeepingErrno([&] { constructor.call(&self, page); }, constructor.function));
            CHECK(self.type == TypeNull);
        }
        CHECK(allocatorCalls == calls);

        const long live = liveAllocations;
        onAllocate = [&] { SetPageWritable(pages.mapped, pages.pageSize, false); };
        CHECK(FaultsKeepingErrno([&] { constructor.call(revoked, source); }, constructor.function));
        SetPageWritable(pages.mapped, pages.pageSize, true);
        CHECK(revoked->type == TypeNull);
        liveAllocations = live;
    }
    CheckBytes(pages.readOnly, 0xa5, sizeof(Value));
    for (Value* value : {&text, &array, &object}) _ZN3sce4Json5ValueD1Ev_nid_no_patch(value);
}

void CheckValueReaders(GuardedPages& pages) {
    SetPageWritable(pages.readOnly, pages.pageSize, true);
    PlaceObject(pages.readOnly, Value {});
    SetPageWritable(pages.readOnly, pages.pageSize, false);
    auto* const readable = reinterpret_cast<Value*>(pages.readOnly);
    auto* const straddlingValue = pages.unmapped - offsetof(Value, type);
    std::memset(straddlingValue, 0, offsetof(Value, type));
    for (const auto& reader : valueReaders) {
        for (auto* page : {static_cast<std::uint8_t*>(nullptr), pages.unmapped, straddlingValue})
            CHECK(FaultsKeepingErrno([&] { reader.call(reinterpret_cast<Value*>(page)); }, reader.function));
        reader.call(readable);
    }
    auto* const straddlingKey = pages.unmapped - offsetof(String, capacity);
    std::memset(straddlingKey, 0, offsetof(String, capacity));
    for (const auto& reader : keyReaders) {
        for (auto* page : {static_cast<std::uint8_t*>(nullptr), pages.unmapped, straddlingKey})
            CHECK(FaultsKeepingErrno([&] { reader.call(readable, reinterpret_cast<const String*>(page)); }, reader.function));
    }
}

void CheckTextKey(GuardedPages& pages) {
    const char* const subscript = "_ZNK3sce4Json5ValueixEPKc_nid_no_patch";
    const std::string document = "{\"abc\":7}";
    Value object {};
    CHECK(_ZN3sce4Json6Parser5parseERNS0_5ValueEPKcm_nid_no_patch(&object, document.data(), document.size()) == 0);
    auto* const lastKey = reinterpret_cast<char*>(pages.unmapped) - 4;
    std::memcpy(lastKey, "abc", 4);
    CHECK(*_ZNK3sce4Json5Value10getIntegerEv_nid_no_patch(_ZNK3sce4Json5ValueixEPKc_nid_no_patch(&object, lastKey)) == 7);
    lastKey[3] = 'd';
    for (const char* key : {static_cast<const char*>(nullptr), reinterpret_cast<const char*>(pages.unmapped), static_cast<const char*>(lastKey)})
        CHECK(FaultsKeepingErrno([&] { _ZNK3sce4Json5ValueixEPKc_nid_no_patch(&object, key); }, subscript));
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&object);
}

void CheckSwap(GuardedPages& pages) {
    const char* const swap = "_ZN3sce4Json5Value4swapERS1__nid_no_patch";
    Value integer {};
    Value real {};
    _ZN3sce4Json5ValueC1El_nid_no_patch(&integer, 5);
    _ZN3sce4Json5ValueC1Ed_nid_no_patch(&real, 1.5);
    const Value before = integer;
    auto* const straddling = pages.unmapped - offsetof(Value, type);
    std::memset(straddling, 0, offsetof(Value, type));
    for (auto* page : {static_cast<std::uint8_t*>(nullptr), pages.unmapped, straddling}) {
        auto* const bad = reinterpret_cast<Value*>(page);
        CHECK(FaultsKeepingErrno([&] { _ZN3sce4Json5Value4swapERS1__nid_no_patch(&integer, bad); }, swap));
        CHECK(FaultsKeepingErrno([&] { _ZN3sce4Json5Value4swapERS1__nid_no_patch(bad, &integer); }, swap));
        CHECK(std::memcmp(&integer, &before, sizeof(Value)) == 0);
    }
    SetPageWritable(pages.readOnly, pages.pageSize, true);
    PlaceObject(pages.readOnly, real);
    SetPageWritable(pages.readOnly, pages.pageSize, false);
    CHECK(FaultsKeepingErrno([&] { _ZN3sce4Json5Value4swapERS1__nid_no_patch(reinterpret_cast<Value*>(pages.readOnly), &integer); }, swap));
    CHECK(std::memcmp(pages.readOnly, &real, sizeof(Value)) == 0);
    CHECK(std::memcmp(&integer, &before, sizeof(Value)) == 0);
}

void CheckSetterResult(const Value& result, ValueType expectedType, const char* expectedText) {
    CHECK(result.type == expectedType);
    if (expectedType == TypeString) {
        const std::size_t expectedSize = std::strlen(expectedText);
        CHECK(result.payload.string != nullptr && result.payload.string->capacity > 15);
        CHECK(result.payload.string->size == expectedSize);
        CHECK(std::memcmp(result.payload.string->storage.pointer, expectedText, expectedSize) == 0);
    } else if (expectedType == TypeArray) {
        CHECK(result.payload.array != nullptr && result.payload.array->size == 2);
        CHECK(*_ZNK3sce4Json5Value10getIntegerEv_nid_no_patch(_ZNK3sce4Json5ValueixEm_nid_no_patch(&result, 0)) == 1);
        CHECK(*_ZNK3sce4Json5Value10getIntegerEv_nid_no_patch(_ZNK3sce4Json5ValueixEm_nid_no_patch(&result, 1)) == 2);
    } else {
        CHECK(result.payload.object != nullptr && result.payload.object->size == 1);
        CHECK(*_ZNK3sce4Json5Value10getIntegerEv_nid_no_patch(_ZNK3sce4Json5ValueixEPKc_nid_no_patch(&result, "k")) == 3);
    }
}

void CheckValueSetters(GuardedPages& pages) {
    const char* const expectedText = "payload string over fifteen";
    Value text {};
    Value array {};
    Value object {};
    CHECK(_ZN3sce4Json6Parser5parseERNS0_5ValueEPKcm_nid_no_patch(&text, "\"payload string over fifteen\"", 29) == 0);
    CHECK(_ZN3sce4Json6Parser5parseERNS0_5ValueEPKcm_nid_no_patch(&array, "[1,2]", 5) == 0);
    CHECK(_ZN3sce4Json6Parser5parseERNS0_5ValueEPKcm_nid_no_patch(&object, "{\"k\":3}", 7) == 0);
    const void* const sources[] = {text.payload.string, array.payload.array, object.payload.object, &text, &object};
    const std::size_t sourceSizes[] = {sizeof(String), sizeof(Array), sizeof(Object), sizeof(Value), sizeof(Value)};
    const ValueType expectedTypes[] = {TypeString, TypeArray, TypeObject, TypeString, TypeObject};

    Value sentinel {};
    _ZN3sce4Json5ValueC1El_nid_no_patch(&sentinel, 42);
    sentinel.parent = &sentinel;
    SetPageWritable(pages.readOnly, pages.pageSize, true);
    PlaceObject(pages.readOnly, sentinel);
    SetPageWritable(pages.readOnly, pages.pageSize, false);
    constexpr std::size_t selfPrefix = sizeof(Value) - 1;
    auto* const straddlingSelf = pages.unmapped - selfPrefix;
    std::memcpy(straddlingSelf, &sentinel, selfPrefix);

    const long baselineLive = liveAllocations;
    for (std::size_t index = 0; index < std::size(valueSetters); ++index) {
        const auto& setter = valueSetters[index];
        const void* const source = sources[index];
        const long calls = allocatorCalls;
        for (auto* page : {static_cast<std::uint8_t*>(nullptr), pages.unmapped, pages.readOnly, straddlingSelf})
            CHECK(FaultsKeepingErrno([&] { setter.call(reinterpret_cast<Value*>(page), source); }, setter.function));
        CHECK(std::memcmp(pages.readOnly, &sentinel, sizeof(Value)) == 0);
        CHECK(std::memcmp(straddlingSelf, &sentinel, selfPrefix) == 0);
        CHECK(allocatorCalls == calls);
        CHECK(liveAllocations == baselineLive);
    }
    std::memset(straddlingSelf, 0xa5, selfPrefix);

    for (std::size_t index = 0; index < std::size(valueSetters); ++index) {
        const auto& setter = valueSetters[index];
        const std::size_t sourcePrefix = sourceSizes[index] - 1;
        auto* const straddlingSource = pages.unmapped - sourcePrefix;
        std::memcpy(straddlingSource, sources[index], sourcePrefix);
        Value target {};
        CHECK(_ZN3sce4Json6Parser5parseERNS0_5ValueEPKcm_nid_no_patch(&target, "\"keep existing payload beyond 15\"", 33) == 0);
        const String* const targetString = target.payload.string;
        CHECK(targetString != nullptr && targetString->capacity > 15);
        const char* const targetData = targetString->storage.pointer;
        const Value targetBefore = target;
        const long targetCalls = allocatorCalls;
        const long targetLive = liveAllocations;
        for (auto* page : {static_cast<std::uint8_t*>(nullptr), pages.unmapped, straddlingSource}) {
            CHECK(FaultsKeepingErrno([&] { setter.call(&target, page); }, setter.function));
            CHECK(std::memcmp(&target, &targetBefore, sizeof(Value)) == 0);
            CHECK(target.payload.string == targetString && target.payload.string->storage.pointer == targetData);
            CHECK(std::memcmp(targetData, "keep existing payload beyond 15", 32) == 0);
        }
        CHECK(allocatorCalls == targetCalls);
        CHECK(liveAllocations == targetLive);
        _ZN3sce4Json5ValueD1Ev_nid_no_patch(&target);
        CHECK(liveAllocations == baselineLive);
        std::memset(straddlingSource, 0xa5, sourcePrefix);
    }

    for (std::size_t index = 0; index < std::size(valueSetters); ++index) {
        const auto& setter = valueSetters[index];
        SetPageWritable(pages.readOnly, pages.pageSize, true);
        std::memcpy(pages.readOnly, sources[index], sourceSizes[index]);
        SetPageWritable(pages.readOnly, pages.pageSize, false);
        Value target {};
        _ZN3sce4Json5ValueC1Ev_nid_no_patch(&target);
        setter.call(&target, pages.readOnly);
        CheckSetterResult(target, expectedTypes[index], expectedText);
        _ZN3sce4Json5ValueD1Ev_nid_no_patch(&target);
    }

    const long selfCalls = allocatorCalls;
    const Object* const objectBefore = object.payload.object;
    _ZN3sce4Json5Value3setERKS1__nid_no_patch(&object, &object);
    CHECK(object.payload.object == objectBefore);
    CheckSetterResult(object, TypeObject, expectedText);
    CHECK(_ZN3sce4Json5ValueaSERKS1__nid_no_patch(&object, &object) == &object);
    CHECK(object.payload.object == objectBefore);
    CheckSetterResult(object, TypeObject, expectedText);
    const String* const stringBefore = text.payload.string;
    const char* const stringDataBefore = stringBefore->storage.pointer;
    _ZN3sce4Json5Value3setERKSbIcSt11char_traitsIcENS0_8StlAllocIcEEE_nid_no_patch(&text, stringBefore);
    CHECK(text.payload.string == stringBefore && text.payload.string->storage.pointer == stringDataBefore);
    CheckSetterResult(text, TypeString, expectedText);
    const Array* const arrayBefore = array.payload.array;
    _ZN3sce4Json5Value3setERKSt4listIS1_NS0_8StlAllocIS1_EEE_nid_no_patch(&array, arrayBefore);
    CHECK(array.payload.array == arrayBefore);
    CheckSetterResult(array, TypeArray, expectedText);
    _ZN3sce4Json5Value3setERKSt3mapISbIcSt11char_traitsIcENS0_8StlAllocIcEEES1_St4lessIS7_ENS5_ISt4pairIS7_S1_EEEE_nid_no_patch(&object, objectBefore);
    CHECK(object.payload.object == objectBefore);
    CheckSetterResult(object, TypeObject, expectedText);
    CHECK(allocatorCalls == selfCalls);

    for (Value* value : {&text, &array, &object}) _ZN3sce4Json5ValueD1Ev_nid_no_patch(value);
}

int openedReads = 0;

void CountOpenedReads(std::uintptr_t, std::uintptr_t) {
    ++openedReads;
}

void CheckTrappedPage(GuardedPages& pages) {
#ifdef _WIN32
    constexpr std::size_t blockBytes = 65536;
    if (!GuestArena::GuestArenaAvailable_nid_postfix()) {
        std::fprintf(stderr, "trapped page not checked: there is no guest arena\n");
        return;
    }
    auto* const page = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(blockBytes, blockBytes));
    CHECK(page != nullptr);
    GuestArena::GuestArenaCommit_nid_postfix(page, blockBytes, PAGE_READWRITE, blockBytes);
    std::memset(page, 0xa5, blockBytes);
    const auto address = reinterpret_cast<std::uintptr_t>(page);
#else
    auto* const page = pages.mapped;
    const auto address = reinterpret_cast<std::uintptr_t>(page);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(page, pages.pageSize);
    if (!GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address, pages.pageSize)) {
        std::fprintf(stderr, "trapped page not checked: the write watch does not cover the page\n");
        return;
    }
#endif
    if (!GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix(&CountOpenedReads)) {
        std::fprintf(stderr, "trapped page not checked: read traps are not available\n");
        return;
    }
    auto* value = reinterpret_cast<Value*>(page);
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(value);
    const auto trapped = [&](auto&& call) {
        openedReads = 0;
        CHECK(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(address, pages.pageSize));
        call();
        CHECK(openedReads == 1);
        GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(address, pages.pageSize);
    };
    trapped([&] { _ZN3sce4Json5Value3setEb_nid_no_patch(value, true); });
    trapped([&] { _ZN3sce4Json5Value3setEl_nid_no_patch(value, -7); });
    trapped([&] { _ZN3sce4Json5Value3setEm_nid_no_patch(value, 9); });
    trapped([&] { _ZN3sce4Json5Value3setEd_nid_no_patch(value, 1.5); });
    CHECK(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(value) == 1.5);
    trapped([&] { _ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch(value, TypeString); });
    trapped([&] { _ZN3sce4Json5Value5clearEv_nid_no_patch(value); });
    CHECK(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(value) == TypeNull);
    Value textSource {};
    Value arraySource {};
    Value objectSource {};
    CHECK(_ZN3sce4Json6Parser5parseERNS0_5ValueEPKcm_nid_no_patch(&textSource, "\"trapped string over fifteen\"", 29) == 0);
    CHECK(_ZN3sce4Json6Parser5parseERNS0_5ValueEPKcm_nid_no_patch(&arraySource, "[1,2]", 5) == 0);
    CHECK(_ZN3sce4Json6Parser5parseERNS0_5ValueEPKcm_nid_no_patch(&objectSource, "{\"k\":3}", 7) == 0);
    const void* const sources[] = {textSource.payload.string, arraySource.payload.array, objectSource.payload.object, &textSource, &objectSource};
    const std::size_t sourceSizes[] = {sizeof(String), sizeof(Array), sizeof(Object), sizeof(Value), sizeof(Value)};
    const ValueType expectedTypes[] = {TypeString, TypeArray, TypeObject, TypeString, TypeObject};
    for (std::size_t index = 0; index < std::size(valueSetters); ++index) {
        _ZN3sce4Json5Value5clearEv_nid_no_patch(value);
        trapped([&] { valueSetters[index].call(value, sources[index]); });
        CheckSetterResult(*value, expectedTypes[index], "trapped string over fifteen");
        Value target {};
        _ZN3sce4Json5ValueC1Ev_nid_no_patch(&target);
        std::memcpy(page + 256, sources[index], sourceSizes[index]);
        trapped([&] { valueSetters[index].call(&target, page + 256); });
        CheckSetterResult(target, expectedTypes[index], "trapped string over fifteen");
        _ZN3sce4Json5ValueD1Ev_nid_no_patch(&target);
    }
    for (Value* source : {&textSource, &arraySource, &objectSource}) _ZN3sce4Json5ValueD1Ev_nid_no_patch(source);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(value);
    auto* root = reinterpret_cast<RootParam*>(page + 128);
    _ZN3sce4Json9RootParamC1Ev_nid_no_patch(root);
    trapped([&] { _ZN3sce4Json9RootParamD1Ev_nid_no_patch(root); });
#ifdef _WIN32
    GuestArena::GuestArenaReset_nid_postfix(page, blockBytes);
    GuestArena::GuestArenaRelease_nid_postfix(page, blockBytes);
#else
    CHECK(GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(page, pages.pageSize));
#endif
    std::puts("trapped page checked");
}

}

int main() {
    GuardedPages pages;
    Initializer initializer {};
    _ZN3sce4Json11InitializerC1Ev_nid_no_patch(&initializer);
    CHECK(!initializer.initialized);
    InitParameter parameter {&allocator, &liveAllocations, 0};

    auto* unmappedInitializer = reinterpret_cast<Initializer*>(pages.unmapped);
    auto* unmappedParameter = reinterpret_cast<InitParameter*>(pages.unmapped);
    CHECK(FaultsAs([&] { _ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(nullptr, &parameter); }, "_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(&initializer, nullptr); }, "_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(unmappedInitializer, &parameter); }, "_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(&initializer, unmappedParameter); }, "_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch"));
    CHECK(!initializer.initialized);
    CHECK(_ZN3sce4Json11s_initparamE_nid_no_patch == nullptr);
    CHECK(liveAllocations == 0);

    Initializer alreadyInitialized {true};
    SetPageWritable(pages.readOnly, pages.pageSize, true);
    PlaceObject(pages.readOnly, alreadyInitialized);
    SetPageWritable(pages.readOnly, pages.pageSize, false);
    CHECK(_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(reinterpret_cast<Initializer*>(pages.readOnly), &parameter) == ErrorAlreadyInitialized);
    CHECK(LoadObject<Initializer>(pages.readOnly).initialized);
    CHECK(_ZN3sce4Json11s_initparamE_nid_no_patch == nullptr);

    Initializer pending {};
    SetPageWritable(pages.readOnly, pages.pageSize, true);
    PlaceObject(pages.readOnly, pending);
    SetPageWritable(pages.readOnly, pages.pageSize, false);
    CHECK(FaultsAs([&] { _ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(reinterpret_cast<Initializer*>(pages.readOnly), &parameter); }, "_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch"));
    CHECK(!LoadObject<Initializer>(pages.readOnly).initialized);
    CHECK(_ZN3sce4Json11s_initparamE_nid_no_patch == nullptr);
    CHECK(liveAllocations == 0);

    SetPageWritable(pages.readOnly, pages.pageSize, true);
    PlaceObject(pages.readOnly, parameter);
    SetPageWritable(pages.readOnly, pages.pageSize, false);
    Initializer readOnlyParameterInitializer {};
    _ZN3sce4Json11InitializerC1Ev_nid_no_patch(&readOnlyParameterInitializer);
    CHECK(_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(&readOnlyParameterInitializer, reinterpret_cast<InitParameter*>(pages.readOnly)) == 0);
    CHECK(readOnlyParameterInitializer.initialized);
    CHECK(_ZN3sce4Json11Initializer9terminateEv_nid_no_patch(&readOnlyParameterInitializer) == 0);
    CHECK(liveAllocations == 0);

    auto* straddlingParameter = pages.mapped + pages.pageSize - 8;
    PlaceObject(pages.mapped + 32, parameter);
    std::memcpy(straddlingParameter, pages.mapped + 32, 8);
    Initializer straddlingParameterInitializer {};
    _ZN3sce4Json11InitializerC1Ev_nid_no_patch(&straddlingParameterInitializer);
    CHECK(FaultsAs([&] { _ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(&straddlingParameterInitializer, reinterpret_cast<InitParameter*>(straddlingParameter)); }, "_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch"));
    CHECK(!straddlingParameterInitializer.initialized);
    CHECK(_ZN3sce4Json11s_initparamE_nid_no_patch == nullptr);
    CHECK(liveAllocations == 0);
    std::memset(pages.mapped + pages.pageSize - 8, 0xa5, 8);

    auto* mappedInitializer = reinterpret_cast<Initializer*>(pages.mapped + 128);
    _ZN3sce4Json11InitializerC1Ev_nid_no_patch(mappedInitializer);
    CHECK(_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(mappedInitializer, &parameter) == 0);
    CHECK(mappedInitializer->initialized);
    CHECK(_ZN3sce4Json11Initializer9terminateEv_nid_no_patch(mappedInitializer) == 0);
    CHECK(!mappedInitializer->initialized);
    CHECK(liveAllocations == 0);

    SetPageWritable(pages.readOnly, pages.pageSize, true);
    std::memset(pages.readOnly, 0xa5, pages.pageSize);
    SetPageWritable(pages.readOnly, pages.pageSize, false);
    std::memset(pages.mapped, 0xa5, pages.pageSize);
    CheckInitializerAllocator(pages);

    CHECK(_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(&initializer, &parameter) == 0);

    RootParam root {};
    std::memset(&root, 0xa5, sizeof(root));
    _ZN3sce4Json9RootParamC1Ev_nid_no_patch(&root);
    CheckRootParamConstructed(root);
    _ZN3sce4Json9RootParamD1Ev_nid_no_patch(&root);

    RootParam rootC2 {};
    std::memset(&rootC2, 0xa5, sizeof(rootC2));
    _ZN3sce4Json9RootParamC2Ev_nid_no_patch(&rootC2);
    CheckRootParamConstructed(rootC2);
    _ZN3sce4Json9RootParamD2Ev_nid_no_patch(&rootC2);

    Initializer initializerC2 {};
    initializerC2.initialized = true;
    _ZN3sce4Json11InitializerC2Ev_nid_no_patch(&initializerC2);
    CHECK(!initializerC2.initialized);

    auto* mappedRoot = reinterpret_cast<RootParam*>(pages.mapped + 64);
    std::memset(mappedRoot, 0xa5, sizeof(RootParam));
    _ZN3sce4Json9RootParamC1Ev_nid_no_patch(mappedRoot);
    CheckRootParamConstructed(*mappedRoot);
    _ZN3sce4Json9RootParamD1Ev_nid_no_patch(mappedRoot);

    mappedInitializer->initialized = true;
    _ZN3sce4Json11InitializerC1Ev_nid_no_patch(mappedInitializer);
    CHECK(!mappedInitializer->initialized);

    auto* lastByteInitializer = reinterpret_cast<Initializer*>(pages.mapped + pages.pageSize - 1);
    *lastByteInitializer = Initializer{true};
    _ZN3sce4Json11InitializerC2Ev_nid_no_patch(lastByteInitializer);
    CHECK(!lastByteInitializer->initialized);
    std::memset(pages.mapped + pages.pageSize - 8, 0xa5, 8);

    const long allocationsBeforeFaults = liveAllocations;

    CHECK(Faults([] { _ZN3sce4Json9RootParamC1Ev_nid_no_patch(nullptr); }));
    CHECK(Faults([] { _ZN3sce4Json9RootParamC2Ev_nid_no_patch(nullptr); }));
    CHECK(FaultsAs([] { _ZN3sce4Json9RootParamD1Ev_nid_no_patch(nullptr); }, "_ZN3sce4Json9RootParamD1Ev_nid_no_patch"));
    CHECK(FaultsAs([] { _ZN3sce4Json9RootParamD2Ev_nid_no_patch(nullptr); }, "_ZN3sce4Json9RootParamD2Ev_nid_no_patch"));
    CHECK(Faults([] { _ZN3sce4Json11InitializerC1Ev_nid_no_patch(nullptr); }));
    CHECK(Faults([] { _ZN3sce4Json11InitializerC2Ev_nid_no_patch(nullptr); }));

    auto* unmappedRoot = reinterpret_cast<RootParam*>(pages.unmapped);
    CHECK(Faults([&] { _ZN3sce4Json9RootParamC1Ev_nid_no_patch(unmappedRoot); }));
    CHECK(Faults([&] { _ZN3sce4Json9RootParamC2Ev_nid_no_patch(unmappedRoot); }));
    CHECK(FaultsAs([&] { _ZN3sce4Json9RootParamD1Ev_nid_no_patch(unmappedRoot); }, "_ZN3sce4Json9RootParamD1Ev_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json9RootParamD2Ev_nid_no_patch(unmappedRoot); }, "_ZN3sce4Json9RootParamD2Ev_nid_no_patch"));
    CHECK(Faults([&] { _ZN3sce4Json11InitializerC1Ev_nid_no_patch(unmappedInitializer); }));
    CHECK(Faults([&] { _ZN3sce4Json11InitializerC2Ev_nid_no_patch(unmappedInitializer); }));

    auto* readOnlyRoot = reinterpret_cast<RootParam*>(pages.readOnly);
    auto* readOnlyInitializer = reinterpret_cast<Initializer*>(pages.readOnly);
    CHECK(Faults([&] { _ZN3sce4Json9RootParamC1Ev_nid_no_patch(readOnlyRoot); }));
    CHECK(Faults([&] { _ZN3sce4Json9RootParamC2Ev_nid_no_patch(readOnlyRoot); }));
    CHECK(Faults([&] { _ZN3sce4Json11InitializerC1Ev_nid_no_patch(readOnlyInitializer); }));
    CHECK(Faults([&] { _ZN3sce4Json11InitializerC2Ev_nid_no_patch(readOnlyInitializer); }));
    CheckBytes(pages.readOnly, 0xa5, sizeof(RootParam));

    auto* straddlingRoot = reinterpret_cast<RootParam*>(pages.mapped + pages.pageSize - 8);
    CHECK(Faults([&] { _ZN3sce4Json9RootParamC1Ev_nid_no_patch(straddlingRoot); }));
    CHECK(Faults([&] { _ZN3sce4Json9RootParamC2Ev_nid_no_patch(straddlingRoot); }));
    CheckBytes(pages.mapped + pages.pageSize - 8, 0xa5, 8);

    CHECK(liveAllocations == allocationsBeforeFaults);

    Value hostValue {};
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(&hostValue);
    CheckScalarSetters(&hostValue);

    auto* mappedValue = pages.mapped + 64;
    PlaceObject(mappedValue, hostValue);
    CheckScalarSetters(reinterpret_cast<Value*>(mappedValue));
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(reinterpret_cast<Value*>(mappedValue));

    auto* unmappedValue = reinterpret_cast<Value*>(pages.unmapped);
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEb_nid_no_patch(nullptr, true); }, "_ZN3sce4Json5Value3setEb_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEb_nid_no_patch(unmappedValue, true); }, "_ZN3sce4Json5Value3setEb_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEl_nid_no_patch(unmappedValue, 1); }, "_ZN3sce4Json5Value3setEl_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEm_nid_no_patch(unmappedValue, 2); }, "_ZN3sce4Json5Value3setEm_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEd_nid_no_patch(unmappedValue, 3.5); }, "_ZN3sce4Json5Value3setEd_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch(unmappedValue, TypeBoolean); }, "_ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value5clearEv_nid_no_patch(unmappedValue); }, "_ZN3sce4Json5Value5clearEv_nid_no_patch"));

    SetPageWritable(pages.readOnly, pages.pageSize, true);
    PlaceObject(pages.readOnly, hostValue);
    SetPageWritable(pages.readOnly, pages.pageSize, false);
    auto* readOnlyValue = reinterpret_cast<Value*>(pages.readOnly);
    const Value readOnlyBefore = LoadObject<Value>(pages.readOnly);
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEb_nid_no_patch(readOnlyValue, true); }, "_ZN3sce4Json5Value3setEb_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEl_nid_no_patch(readOnlyValue, 1); }, "_ZN3sce4Json5Value3setEl_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEm_nid_no_patch(readOnlyValue, 2); }, "_ZN3sce4Json5Value3setEm_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEd_nid_no_patch(readOnlyValue, 3.5); }, "_ZN3sce4Json5Value3setEd_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch(readOnlyValue, TypeInteger); }, "_ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value5clearEv_nid_no_patch(readOnlyValue); }, "_ZN3sce4Json5Value5clearEv_nid_no_patch"));
    CHECK(std::memcmp(pages.readOnly, &readOnlyBefore, sizeof(Value)) == 0);

    auto* straddlingValue = pages.mapped + pages.pageSize - 8;
    std::memcpy(straddlingValue, &hostValue, 8);
    const unsigned char straddlingBefore[8] = {
        straddlingValue[0], straddlingValue[1], straddlingValue[2], straddlingValue[3],
        straddlingValue[4], straddlingValue[5], straddlingValue[6], straddlingValue[7]};
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEb_nid_no_patch(reinterpret_cast<Value*>(straddlingValue), true); }, "_ZN3sce4Json5Value3setEb_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEl_nid_no_patch(reinterpret_cast<Value*>(straddlingValue), 1); }, "_ZN3sce4Json5Value3setEl_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEm_nid_no_patch(reinterpret_cast<Value*>(straddlingValue), 2); }, "_ZN3sce4Json5Value3setEm_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEd_nid_no_patch(reinterpret_cast<Value*>(straddlingValue), 3.5); }, "_ZN3sce4Json5Value3setEd_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch(reinterpret_cast<Value*>(straddlingValue), TypeReal); }, "_ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value5clearEv_nid_no_patch(reinterpret_cast<Value*>(straddlingValue)); }, "_ZN3sce4Json5Value5clearEv_nid_no_patch"));
    CHECK(std::memcmp(straddlingValue, straddlingBefore, 8) == 0);
    std::memset(pages.mapped + pages.pageSize - 8, 0xa5, 8);

    CHECK(FaultsAs([&] { _ZN3sce4Json11Initializer9terminateEv_nid_no_patch(nullptr); }, "_ZN3sce4Json11Initializer9terminateEv_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json11Initializer9terminateEv_nid_no_patch(unmappedInitializer); }, "_ZN3sce4Json11Initializer9terminateEv_nid_no_patch"));
    CHECK(initializer.initialized);
    CHECK(_ZN3sce4Json11s_initparamE_nid_no_patch != nullptr);

    Initializer idle {false};
    SetPageWritable(pages.readOnly, pages.pageSize, true);
    PlaceObject(pages.readOnly, idle);
    SetPageWritable(pages.readOnly, pages.pageSize, false);
    CHECK(_ZN3sce4Json11Initializer9terminateEv_nid_no_patch(reinterpret_cast<Initializer*>(pages.readOnly)) == ErrorNotInitialized);
    CHECK(!LoadObject<Initializer>(pages.readOnly).initialized);

    Initializer live {true};
    SetPageWritable(pages.readOnly, pages.pageSize, true);
    PlaceObject(pages.readOnly, live);
    SetPageWritable(pages.readOnly, pages.pageSize, false);
    CHECK(FaultsAs([&] { _ZN3sce4Json11Initializer9terminateEv_nid_no_patch(reinterpret_cast<Initializer*>(pages.readOnly)); }, "_ZN3sce4Json11Initializer9terminateEv_nid_no_patch"));
    CHECK(LoadObject<Initializer>(pages.readOnly).initialized);
    CHECK(initializer.initialized);
    CHECK(_ZN3sce4Json11s_initparamE_nid_no_patch != nullptr);

    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&hostValue);
    CheckRevokedRootParam(pages);
    CheckValueConstructors(pages);
    CheckValueReaders(pages);
    CheckTextKey(pages);
    CheckSwap(pages);
    CheckValueSetters(pages);
    CheckTrappedPage(pages);
    CHECK(_ZN3sce4Json11Initializer9terminateEv_nid_no_patch(&initializer) == 0);
    _ZN3sce4Json11InitializerD1Ev_nid_no_patch(&initializer);
    CHECK(liveAllocations == 0);
    return 0;
}
