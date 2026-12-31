#include "prx/libSceNKWebKit/include/MimeExports.hpp"
#include "prx/libSceNKWebKit/include/MimeTypeCacheExports.hpp"
#include "prx/libSceNKWebKit/tests/CutGuest.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"
#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <new>
#include <stdexcept>
#include <string_view>

using namespace NKWebKit::MimeTypeCacheAbi;
using NKWebKit::WebCoreAbi::ContentType;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringView;
using NKWebKit::WtfAbi::Vector;

static void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "MimeTypeCache check failed at line %d\n", line);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

static String Make(const char* text) {
    return _ZN3WTF6String8fromUTF8EPKh(reinterpret_cast<const unsigned char*>(text));
}

static bool IsText(const String& string, const char* expected) {
    return string.impl && string.impl->length == std::strlen(expected) && !std::memcmp(string.impl->data, expected, string.impl->length);
}

static void Add(MimeTypeCache* cache, std::initializer_list<const char*> types) {
    Vector<String> list;
    for (const char* const type : types) list.append(Make(type));
    _ZN7WebCore13MIMETypeCache17addSupportedTypesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(cache, list);
}

static SupportsType Decode(MimeTypeCache* cache, const char* type) {
    return _ZN7WebCore13MIMETypeCache13canDecodeTypeERKN3WTF6StringE(cache, Make(type));
}

static bool Supports(MimeTypeCache* cache, const char* type) {
    return _ZN7WebCore13MIMETypeCache21supportsContainerTypeERKN3WTF6StringE(cache, Make(type));
}

enum class Callback { None, IsAvailable, IsUnsupportedContainerType, IsStaticContainerType, InitializeCache, CanDecodeExtendedType };

class Overrides final : public MimeTypeCache {
public:
    bool isAvailable = true;
    bool initializes = false;
    Callback failing = Callback::None;
    unsigned initializations = 0;
    mutable unsigned availabilityChecks = 0;

    APS5_VABI ~Overrides() noexcept(false) override {}

    bool APS5_VABI IsAvailable() const override {
        ++availabilityChecks;
        Enter(Callback::IsAvailable);
        return isAvailable;
    }
    SupportsType APS5_VABI CanDecodeType(const String& type) override { return _ZN7WebCore13MIMETypeCache13canDecodeTypeERKN3WTF6StringE(this, type); }
    TypeSet& APS5_VABI SupportedTypes() override { return _ZN7WebCore13MIMETypeCache14supportedTypesEv(this); }
    bool APS5_VABI IsStaticContainerType(StringView type) override {
        Enter(Callback::IsStaticContainerType);
        return type.length == 12 && type.is8Bit;
    }
    bool APS5_VABI IsUnsupportedContainerType(const String& type) override {
        Enter(Callback::IsUnsupportedContainerType);
        return IsText(type, "video/none");
    }
    void APS5_VABI InitializeCache(TypeSet& types) override {
        ++initializations;
        if (failing == Callback::InitializeCache) types.Add(Make("video/half"));
        Enter(Callback::InitializeCache);
        if (initializes) types.Add(Make("video/none"));
    }
    bool APS5_VABI CanDecodeExtendedType(const ContentType& type) override {
        Enter(Callback::CanDecodeExtendedType);
        return IsText(type.type, "static/video; codecs=good");
    }

private:
    void Enter(Callback callback) const {
        if (callback == failing) throw std::runtime_error("failing callback");
    }
};

template<typename TFunction>
static bool FailsInCallback(TFunction function) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()) == "failing callback";
    }
    return false;
}

static void TestBase(bool isQuadratic) {
    alignas(MimeTypeCache) std::byte storage[3][sizeof(MimeTypeCache)];
    auto* const cache = reinterpret_cast<MimeTypeCache*>(storage[0]);
    auto* const copy = reinterpret_cast<MimeTypeCache*>(storage[1]);
    auto* const other = reinterpret_cast<MimeTypeCache*>(storage[2]);
    const auto pointerAt = [&](std::size_t offset) {
        void* pointer = nullptr;
        std::memcpy(&pointer, storage[0] + offset, sizeof(pointer));
        return pointer;
    };
    std::memset(storage, 0xAA, sizeof(storage));
    _ZN7WebCore13MIMETypeCacheC1Ev(cache);
    Require(pointerAt(0) && storage[0][16] == std::byte{0} && storage[0][32] == std::byte{0});
    Require(!_ZNK7WebCore13MIMETypeCache7isEmptyEv(cache));
    const TypeSet& types = _ZN7WebCore13MIMETypeCache14supportedTypesEv(cache);
    Require(_ZNK7WebCore13MIMETypeCache7isEmptyEv(cache) && !types.table);

    Add(cache, {"video/mp4", "audio/mpeg", "Video/MP4", "a/b", "c/d", "e/f"});
    Require(!_ZNK7WebCore13MIMETypeCache7isEmptyEv(cache) && types.KeyCount() == 5 && types.TableSize() == 8);
    Require(IsText(*types.Find(Make("VIDEO/mp4")), "video/mp4"));
    Require(IsText(types.table[3], "c/d") && IsText(types.table[6], "a/b") && IsText(types.table[isQuadratic ? 2 : 7], "e/f"));
    Require(pointerAt(8) == types.table && storage[0][16] == std::byte{1} && storage[0][32] == std::byte{0});
    Require(Supports(cache, "AUDIO/MPEG") && !Supports(cache, "video/webm") && !Supports(cache, ""));
    Require(!_ZN7WebCore13MIMETypeCache21supportsContainerTypeERKN3WTF6StringE(cache, String()));

    Require(Decode(cache, "video/mp4") == SupportsType::MayBeSupported);
    Require(pointerAt(24) && pointerAt(24) != types.table && storage[0][32] == std::byte{1});
    Require(Decode(cache, "video/mp4; codecs=\",,\"") == SupportsType::MayBeSupported);
    Require(Decode(cache, "video/mp4; codecs=\" \"") == SupportsType::MayBeSupported);
    Require(Decode(cache, "video/mp4; codecs=\" ,\"") == SupportsType::MayBeSupported);
    Require(Decode(cache, "video/mp4; codecs=\"x, ,\"") == SupportsType::IsNotSupported);
    Require(Decode(cache, "video/mp4; codecs=mp3") == SupportsType::IsNotSupported);
    Require(Decode(cache, "Audio/mpeg; codecs=\" mp3 \"") == SupportsType::IsSupported);
    Require(Decode(cache, "audio/mpeg; codecs=\", mp3\"") == SupportsType::IsSupported);
    Require(Decode(cache, "audio/mpeg; codecs=\"mp3, mp3\"") == SupportsType::IsNotSupported);
    Require(Decode(cache, "audio/mpeg; codecs=MP3x") == SupportsType::IsNotSupported);
    Require(Decode(cache, "video/webm") == SupportsType::IsNotSupported);

    _ZN7WebCore13MIMETypeCacheC1ERKS0_(copy, *cache);
    const TypeSet& copied = _ZN7WebCore13MIMETypeCache14supportedTypesEv(copy);
    Require(copied.KeyCount() == 5 && copied.TableSize() == 16 && copied.Find(Make("a/b"))->impl == types.Find(Make("a/b"))->impl);
    Add(copy, {"video/webm"});
    Require(Supports(copy, "video/webm") && Supports(copy, "a/b") && !Supports(cache, "video/webm"));
    Require(Decode(copy, "VIDEO/WEBM") == SupportsType::IsNotSupported);
    _ZN7WebCore13MIMETypeCacheC2Ev(other);
    Require(&_ZN7WebCore13MIMETypeCacheaSERKS0_(copy, *other) == copy);
    Require(!_ZNK7WebCore13MIMETypeCache7isEmptyEv(copy) && Decode(copy, "VIDEO/WEBM") == SupportsType::IsNotSupported);
    Add(copy, {"video/webm"});
    Require(_ZN7WebCore13MIMETypeCache14supportedTypesEv(copy).KeyCount() == 1);
    Require(!_ZNK7WebCore13MIMETypeCache7isEmptyEv(other));
    Add(other, {});
    Require(_ZNK7WebCore13MIMETypeCache7isEmptyEv(other));
    _ZN7WebCore13MIMETypeCacheaSERKS0_(copy, *other);
    Require(_ZNK7WebCore13MIMETypeCache7isEmptyEv(copy) && !_ZN7WebCore13MIMETypeCache14supportedTypesEv(copy).table);
    Add(other, {"a/d", "b/d", "b/h", "b/j"});
    const TypeSet& colliding = _ZN7WebCore13MIMETypeCache14supportedTypesEv(other);
    Require(IsText(colliding.table[1], "a/d") && IsText(colliding.table[isQuadratic ? 2 : 6], "b/d"));
    Require(IsText(colliding.table[isQuadratic ? 4 : 2], "b/h") && IsText(colliding.table[isQuadratic ? 7 : 3], "b/j"));
    const String& kept = *types.Find(Make("a/b"));
    const String held = kept;
    const unsigned references = held.impl->refCount;
    for (MimeTypeCache* const object : {cache, copy, other}) _ZN7WebCore13MIMETypeCacheD2Ev(object);
    Require(held.impl->refCount == references - 2);
}

static void TestOverrides() {
    Overrides cache;
    cache.initializes = true;
    Require(!Supports(&cache, "video/none") && !cache.initializations);
    Require(Supports(&cache, "static/video") && !cache.initializations);
    Require(!Supports(&cache, "video/other") && !Supports(&cache, "video/other") && cache.initializations == 1);
    Require(_ZN7WebCore13MIMETypeCache14supportedTypesEv(&cache).KeyCount() == 1);
    cache.availabilityChecks = 0;
    Require(Decode(&cache, "static/video; codecs=good") == SupportsType::IsSupported && cache.availabilityChecks == 2);
    Require(Decode(&cache, "static/video; codecs=bad") == SupportsType::IsNotSupported);
    cache.isAvailable = false;
    Require(!Supports(&cache, "static/video"));
    Require(Decode(&cache, "static/video") == SupportsType::IsNotSupported);
    Require(Decode(&cache, "static/video; codecs=good") == SupportsType::IsSupported);
}

static void TestFailedInitialization() {
    Overrides cache;
    cache.initializes = true;
    cache.failing = Callback::InitializeCache;
    for (const unsigned initializations : {1U, 2U}) {
        Require(FailsInCallback([&] { Supports(&cache, "video/other"); }));
        Require(cache.initializations == initializations && !_ZNK7WebCore13MIMETypeCache7isEmptyEv(&cache));
    }
    cache.failing = Callback::None;
    Require(_ZN7WebCore13MIMETypeCache14supportedTypesEv(&cache).KeyCount() == 1 && cache.initializations == 3);
}

static void TestFailingCallbacks() {
    Overrides cache;
    const String type = Make("static/video; codecs=good");
    const auto decode = [&] { return _ZN7WebCore13MIMETypeCache13canDecodeTypeERKN3WTF6StringE(&cache, type); };
    const unsigned references = type.impl->refCount;
    for (const Callback callback : {Callback::IsAvailable, Callback::IsUnsupportedContainerType, Callback::IsStaticContainerType, Callback::CanDecodeExtendedType}) {
        cache.failing = callback;
        Require(FailsInCallback(decode) && type.impl->refCount == references);
    }
    cache.failing = Callback::None;
    Require(decode() == SupportsType::IsSupported);
    cache.failing = Callback::IsAvailable;
    Require(decode() == SupportsType::IsSupported);
}

static void TestNullType() {
    MimeTypeCache cache;
    Vector<String> types;
    types.append(Make("video/mp4"));
    types.append(String());
    bool isFault = false;
    try {
        _ZN7WebCore13MIMETypeCache17addSupportedTypesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(&cache, types);
    } catch (const std::runtime_error& error) {
        isFault = std::string_view(error.what()).starts_with("WebCore::MIMETypeCache::addSupportedTypes(WTF::Vector<WTF::String> const&) called with ");
    }
    Require(isFault && Supports(&cache, "video/mp4"));
}

template<typename TFunction>
static bool Stops(TFunction function) {
    const auto before = NotImplementedCalls_nid_no_patch();
    try {
        function();
    } catch (const std::runtime_error&) {
        return NotImplementedCalls_nid_no_patch() == before + 1;
    }
    return false;
}

static void TestBefore6() {
    ProgramSdkVersion::Set(0x05000000);
    alignas(MimeTypeCache) std::byte storage[2][sizeof(MimeTypeCache)]{};
    auto* const cache = reinterpret_cast<MimeTypeCache*>(storage[0]);
    const auto& other = *reinterpret_cast<const MimeTypeCache*>(storage[1]);
    Require(Stops([&] { _ZN7WebCore13MIMETypeCacheC1Ev(cache); }) && Stops([&] { _ZN7WebCore13MIMETypeCacheC2Ev(cache); }));
    Require(Stops([&] { _ZN7WebCore13MIMETypeCacheC1ERKS0_(cache, other); }) && Stops([&] { _ZN7WebCore13MIMETypeCacheC2ERKS0_(cache, other); }));
    Require(Stops([&] { _ZN7WebCore13MIMETypeCacheD2Ev(cache); }) && Stops([&] { _ZN7WebCore13MIMETypeCacheD0Ev(cache); }));
    Require(Stops([&] { _ZN7WebCore13MIMETypeCacheaSERKS0_(cache, other); }) && Stops([&] { Decode(cache, "video/mp4"); }));
    Require(Stops([&] { _ZN7WebCore13MIMETypeCache14supportedTypesEv(cache); }) && Stops([&] { Add(cache, {"video/mp4"}); }));
    Require(Stops([&] { Supports(cache, "video/mp4"); }) && Stops([&] { _ZNK7WebCore13MIMETypeCache7isEmptyEv(cache); }));
}

static void TestUnreachableObjects() {
    alignas(MimeTypeCache) std::byte storage[sizeof(MimeTypeCache)];
    auto* const cache = reinterpret_cast<MimeTypeCache*>(storage);
    _ZN7WebCore13MIMETypeCacheC1Ev(cache);
    CutGuest<MimeTypeCache> cut;
    CutGuest<String> cutType;
    CutGuest<Vector<String>> cutList;
    const auto refusesCache = [&](auto function) { Require(RefusesGuest([&] { function(cut.Get()); }) && cut.IsUntouched()); };
    refusesCache(&_ZN7WebCore13MIMETypeCacheC1Ev);
    refusesCache(&_ZN7WebCore13MIMETypeCacheC2Ev);
    refusesCache(&_ZN7WebCore13MIMETypeCacheD0Ev);
    refusesCache(&_ZN7WebCore13MIMETypeCacheD2Ev);
    refusesCache(&_ZN7WebCore13MIMETypeCache14supportedTypesEv);
    refusesCache(&_ZNK7WebCore13MIMETypeCache7isEmptyEv);
    refusesCache([](MimeTypeCache* self) { Decode(self, "video/mp4"); });
    refusesCache([](MimeTypeCache* self) { Supports(self, "video/mp4"); });
    refusesCache([](MimeTypeCache* self) { Add(self, {"video/mp4"}); });
    refusesCache([&](MimeTypeCache* self) { _ZN7WebCore13MIMETypeCacheaSERKS0_(self, *cache); });
    Require(RefusesGuest([&] { _ZN7WebCore13MIMETypeCacheaSERKS0_(cache, *cut); }));
    for (const auto copy : {&_ZN7WebCore13MIMETypeCacheC1ERKS0_, &_ZN7WebCore13MIMETypeCacheC2ERKS0_}) {
        refusesCache([&](MimeTypeCache* self) { copy(self, *cache); });
        Require(RefusesGuest([&] { copy(cache, *cut); }));
    }
    Require(RefusesGuest([&] { _ZN7WebCore13MIMETypeCache13canDecodeTypeERKN3WTF6StringE(cache, *cutType); }));
    Require(RefusesGuest([&] { cache->CanDecodeType(*cutType); }));
    Require(RefusesGuest([&] { _ZN7WebCore13MIMETypeCache21supportsContainerTypeERKN3WTF6StringE(cache, *cutType); }));
    Require(RefusesGuest([&] { _ZN7WebCore13MIMETypeCache17addSupportedTypesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(cache, *cutList); }));
    GuestPages pages;
    Vector<String> list;
    list.buffer = reinterpret_cast<String*>(pages.LastBytes(sizeof(String)));
    list.size = 2;
    Require(RefusesGuest([&] { _ZN7WebCore13MIMETypeCache17addSupportedTypesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(cache, list); }));
    list.buffer = nullptr;
    list.size = 0;
    Require(!_ZNK7WebCore13MIMETypeCache7isEmptyEv(cache) && !Supports(cache, "video/mp4"));
    _ZN7WebCore13MIMETypeCacheD2Ev(cache);
}

int main() {
    for (const bool isQuadratic : {false, true}) {
        ProgramSdkVersion::Set(isQuadratic ? 0x09000000 : 0x08000000);
        TestBase(isQuadratic);
        TestOverrides();
        TestFailedInitialization();
        TestFailingCallbacks();
        TestNullType();
        TestUnreachableObjects();
    }
    TestBefore6();
    ProgramSdkVersion::Set(0x08000000);
}
