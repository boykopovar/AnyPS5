#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <stdexcept>

using NKWebKit::WebCoreAbi::Cursor;
using NKWebKit::WebCoreAbi::CursorType;
using NKWebKit::WebCoreAbi::ImageOrientation;

static std::uint32_t sdkVersion;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WebCore cursor check failed at line %d with SDK version %08x\n", line, sdkVersion);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static bool IsBlank(const Cursor& cursor) {
    return cursor.image == nullptr && cursor.hotSpot.m_x == 0 && cursor.hotSpot.m_y == 0 && cursor.platformCursor == nullptr;
}

static const Cursor& FromType(std::uint32_t value) {
    return _ZN7WebCore6Cursor8fromTypeENS0_4TypeE(static_cast<CursorType>(value));
}

static void TestNamedSingletons() {
    const Cursor& hand = _ZN7WebCore10handCursorEv();
    const Cursor& iBeam = _ZN7WebCore11iBeamCursorEv();
    Require(&hand == &_ZN7WebCore10handCursorEv());
    Require(&iBeam == &_ZN7WebCore11iBeamCursorEv());
    Require(&hand != &iBeam);
    Require(static_cast<std::uint32_t>(hand.type) == 2);
    Require(static_cast<std::uint32_t>(iBeam.type) == 3);
    Require(IsBlank(hand));
    Require(IsBlank(iBeam));
    Require(&FromType(2) == &hand);
    Require(&FromType(3) == &iBeam);
}

static void TestFromType() {
    std::set<const Cursor*> seen;
    for (std::uint32_t value = 0; value < 43; ++value) {
        const Cursor& cursor = FromType(value);
        Require(static_cast<std::uint32_t>(cursor.type) == value);
        Require(IsBlank(cursor));
        Require(&FromType(value) == &cursor);
        Require(seen.insert(&cursor).second);
    }
    const Cursor& pointer = FromType(0);
    Require(&FromType(43) == &pointer);
    Require(&FromType(44) == &pointer);
    Require(&FromType(63) == &pointer);
}

static void TestOutOfRange() {
    for (std::uint32_t value : {64u, 1000u, 0xFFFFFFFFu}) {
        bool threw = false;
        try {
            FromType(value);
        } catch (const std::out_of_range&) {
            threw = true;
        }
        Require(threw);
    }
}

struct FakeImage {
    const void* vtable;
    std::atomic<std::uint32_t> refCount;
    unsigned char rest[36];

    FakeImage() { std::ranges::fill(rest, 0xAA); }
    bool RestIsIntact() const { return std::ranges::all_of(rest, [](unsigned char byte) { return byte == 0xAA; }); }
};

struct Size8 {
    float width, height;
};

struct Size12 {
    bool hasIntrinsicWidth, hasIntrinsicHeight;
    float width, height;
};

struct HotSpot610 {
    bool hasValue;
    int x, y;
};

struct HotSpot {
    int x, y;
    bool hasValue;
};

struct FakeImageState {
    const void* image{nullptr};
    WebCore::FloatSize size{10.0f, 20.0f};
    bool hotSpotHasValue{false};
    WebCore::IntPoint hotSpotValue{2, 3};
    unsigned sizeCalls{0};
    unsigned hotSpotCalls{0};
    std::int32_t lastOrientation{-1};
};

static FakeImageState* CurrentImageState = nullptr;

static void CountSize(const void* image, ImageOrientation orientation) {
    Require(image == CurrentImageState->image);
    CurrentImageState->sizeCalls += 1;
    CurrentImageState->lastOrientation = orientation.orientation;
}

static Size8 APS5_VABI FakeSize8(const void* image, ImageOrientation orientation) {
    CountSize(image, orientation);
    return {CurrentImageState->size.m_width, CurrentImageState->size.m_height};
}

static Size12 APS5_VABI FakeSize12(const void* image, ImageOrientation orientation) {
    CountSize(image, orientation);
    return {true, true, CurrentImageState->size.m_width, CurrentImageState->size.m_height};
}

static void CountHotSpot(const void* image) {
    Require(image == CurrentImageState->image);
    CurrentImageState->hotSpotCalls += 1;
}

static HotSpot610* APS5_VABI FakeHotSpot610(HotSpot610* result, const void* image) {
    CountHotSpot(image);
    *result = {CurrentImageState->hotSpotHasValue, CurrentImageState->hotSpotValue.m_x, CurrentImageState->hotSpotValue.m_y};
    return result;
}

static HotSpot APS5_VABI FakeHotSpot(const void* image) {
    CountHotSpot(image);
    return {CurrentImageState->hotSpotValue.m_x, CurrentImageState->hotSpotValue.m_y, CurrentImageState->hotSpotHasValue};
}

static void APS5_VABI OtherSlot() {
    Require(false);
}

static const void* SizeEntry() {
    return sdkVersion >= 0x06000000 && sdkVersion < 0x09000000 ? reinterpret_cast<const void*>(&FakeSize12) : reinterpret_cast<const void*>(&FakeSize8);
}

static const void* HotSpotEntry() {
    return sdkVersion < 0x06000000 ? reinterpret_cast<const void*>(&FakeHotSpot610) : reinterpret_cast<const void*>(&FakeHotSpot);
}

static const void* const* BuildVtable(const void* sizeEntry, const void* hotSpotEntry) {
    static const void* slots[40];
    std::ranges::fill(slots, reinterpret_cast<const void*>(&OtherSlot));
    const bool isBefore6 = sdkVersion < 0x06000000;
    slots[isBefore6 ? 18 : 19] = sizeEntry;
    slots[isBefore6 ? 19 : 22] = hotSpotEntry;
    return slots;
}

static void MakeImage(FakeImage& image, const void* sizeEntry, const void* hotSpotEntry) {
    image.vtable = BuildVtable(sizeEntry, hotSpotEntry);
    image.refCount = 1;
    CurrentImageState->image = &image;
}

static void MakeImageWithoutVtable(FakeImage& image) {
    image.vtable = nullptr;
    image.refCount = 1;
}

template<typename Function>
static bool Throws(Function function) {
    try {
        function();
    } catch (const std::exception&) {
        return true;
    } catch (...) {
        return true;
    }
    return false;
}

static void TestConstructorWithInsideHotSpot() {
    FakeImageState state;
    CurrentImageState = &state;
    FakeImage image;
    MakeImage(image, SizeEntry(), HotSpotEntry());
    Cursor cursor{};
    WebCore::IntPoint specified{3, 4};
    _ZN7WebCore6CursorC1EPNS_5ImageERKNS_8IntPointE(&cursor, &image, &specified);
    Require(cursor.type == CursorType::Custom);
    Require(cursor.image == &image);
    Require(cursor.hotSpot.m_x == 3 && cursor.hotSpot.m_y == 4);
    Require(cursor.platformCursor == nullptr);
    Require(image.refCount == 2);
    Require(state.sizeCalls == 2);
    Require(state.hotSpotCalls == 0);
    Require(state.lastOrientation == 0);
}

static void TestSecondConstructorSameBehaviour() {
    FakeImageState state;
    CurrentImageState = &state;
    FakeImage image;
    MakeImage(image, SizeEntry(), HotSpotEntry());
    Cursor cursor{};
    WebCore::IntPoint specified{9, 19};
    _ZN7WebCore6CursorC2EPNS_5ImageERKNS_8IntPointE(&cursor, &image, &specified);
    Require(cursor.type == CursorType::Custom);
    Require(cursor.image == &image);
    Require(cursor.hotSpot.m_x == 9 && cursor.hotSpot.m_y == 19);
    Require(cursor.platformCursor == nullptr);
    Require(image.refCount == 2);
}

static void TestIntrinsicHotSpotUsedWhenSpecifiedOutside() {
    FakeImageState state;
    state.hotSpotHasValue = true;
    state.hotSpotValue = {2, 3};
    CurrentImageState = &state;
    FakeImage image;
    MakeImage(image, SizeEntry(), HotSpotEntry());
    Cursor cursor{};
    WebCore::IntPoint specified{50, 50};
    _ZN7WebCore6CursorC1EPNS_5ImageERKNS_8IntPointE(&cursor, &image, &specified);
    Require(cursor.hotSpot.m_x == 2 && cursor.hotSpot.m_y == 3);
    Require(state.hotSpotCalls == 1);
    Require(image.vtable == BuildVtable(SizeEntry(), HotSpotEntry()) && image.refCount == 2 && image.RestIsIntact());
    state.hotSpotValue = {0, 19};
    _ZN7WebCore6CursorC2EPNS_5ImageERKNS_8IntPointE(&cursor, &image, &specified);
    Require(cursor.hotSpot.m_x == 0 && cursor.hotSpot.m_y == 19 && image.refCount == 3 && image.RestIsIntact());
}

static void TestDefaultHotSpotWhenNothingContained() {
    FakeImageState state;
    state.hotSpotHasValue = true;
    state.hotSpotValue = {20, 20};
    CurrentImageState = &state;
    FakeImage image;
    MakeImage(image, SizeEntry(), HotSpotEntry());
    Cursor cursor{};
    WebCore::IntPoint specified{50, 50};
    _ZN7WebCore6CursorC1EPNS_5ImageERKNS_8IntPointE(&cursor, &image, &specified);
    Require(cursor.hotSpot.m_x == 0 && cursor.hotSpot.m_y == 0);
    state.hotSpotHasValue = false;
    state.hotSpotValue = {2, 3};
    Cursor second{};
    _ZN7WebCore6CursorC2EPNS_5ImageERKNS_8IntPointE(&second, &image, &specified);
    Require(second.hotSpot.m_x == 0 && second.hotSpot.m_y == 0);
}

static void TestZeroSizeHasDefaultHotSpotAndSkipsIntrinsic() {
    FakeImageState state;
    state.size = {0.0f, 20.0f};
    state.hotSpotHasValue = true;
    CurrentImageState = &state;
    FakeImage image;
    MakeImage(image, SizeEntry(), HotSpotEntry());
    Cursor cursor{};
    WebCore::IntPoint specified{3, 4};
    _ZN7WebCore6CursorC1EPNS_5ImageERKNS_8IntPointE(&cursor, &image, &specified);
    Require(cursor.hotSpot.m_x == 0 && cursor.hotSpot.m_y == 0);
    Require(state.sizeCalls == 1);
    Require(state.hotSpotCalls == 0);
    Require(cursor.type == CursorType::Custom);
    Require(image.refCount == 2);
    state.size = {10.0f, -1.0f};
    Cursor second{};
    _ZN7WebCore6CursorC2EPNS_5ImageERKNS_8IntPointE(&second, &image, &specified);
    Require(second.hotSpot.m_x == 0 && second.hotSpot.m_y == 0);
    Require(state.hotSpotCalls == 0);
}

static void TestHotSpotRectangleBoundary() {
    FakeImageState state;
    state.hotSpotHasValue = true;
    state.hotSpotValue = {10, 5};
    CurrentImageState = &state;
    FakeImage image;
    MakeImage(image, SizeEntry(), HotSpotEntry());
    Cursor cursor{};
    WebCore::IntPoint onEdge{10, 5};
    _ZN7WebCore6CursorC1EPNS_5ImageERKNS_8IntPointE(&cursor, &image, &onEdge);
    Require(cursor.hotSpot.m_x == 0 && cursor.hotSpot.m_y == 0);
    WebCore::IntPoint inside{9, 5};
    _ZN7WebCore6CursorC2EPNS_5ImageERKNS_8IntPointE(&cursor, &image, &inside);
    Require(cursor.hotSpot.m_x == 9 && cursor.hotSpot.m_y == 5);
}

static void TestSizeWithFraction() {
    FakeImageState state;
    state.size = {31.99f, 19.99f};
    state.hotSpotHasValue = true;
    state.hotSpotValue = {30, 18};
    CurrentImageState = &state;
    FakeImage image;
    MakeImage(image, SizeEntry(), HotSpotEntry());
    Cursor cursor{};
    for (const WebCore::IntPoint& specified : {WebCore::IntPoint{31, 5}, WebCore::IntPoint{5, 19}}) {
        _ZN7WebCore6CursorC1EPNS_5ImageERKNS_8IntPointE(&cursor, &image, &specified);
        Require(cursor.hotSpot.m_x == 30 && cursor.hotSpot.m_y == 18);
    }
    state.size = {0.5f, 0.5f};
    state.sizeCalls = state.hotSpotCalls = 0;
    const WebCore::IntPoint origin{0, 0};
    _ZN7WebCore6CursorC2EPNS_5ImageERKNS_8IntPointE(&cursor, &image, &origin);
    Require(cursor.hotSpot.m_x == 0 && cursor.hotSpot.m_y == 0);
    Require(state.sizeCalls == 2 && state.hotSpotCalls == 1);
}

static void TestLargeSizeClampedToIntMax() {
    FakeImageState state;
    state.size = {5.0e9f, 1.0f};
    CurrentImageState = &state;
    FakeImage image;
    MakeImage(image, SizeEntry(), HotSpotEntry());
    Cursor cursor{};
    WebCore::IntPoint specified{2000000000, 0};
    _ZN7WebCore6CursorC1EPNS_5ImageERKNS_8IntPointE(&cursor, &image, &specified);
    Require(cursor.hotSpot.m_x == 2000000000 && cursor.hotSpot.m_y == 0);
}

static void TestNullSizeSlotThrows() {
    FakeImageState state;
    CurrentImageState = &state;
    FakeImage image;
    MakeImage(image, nullptr, HotSpotEntry());
    Cursor cursor{};
    WebCore::IntPoint specified{3, 4};
    Require(Throws([&] { _ZN7WebCore6CursorC1EPNS_5ImageERKNS_8IntPointE(&cursor, &image, &specified); }));
    Require(image.refCount == 1);
}

static void TestNullHotSpotSlotThrows() {
    FakeImageState state;
    state.hotSpotHasValue = true;
    CurrentImageState = &state;
    FakeImage image;
    MakeImage(image, SizeEntry(), nullptr);
    Cursor cursor{};
    WebCore::IntPoint specified{50, 50};
    Require(Throws([&] { _ZN7WebCore6CursorC1EPNS_5ImageERKNS_8IntPointE(&cursor, &image, &specified); }));
    Require(image.refCount == 1);
}

static void TestInvalidArguments() {
    FakeImageState state;
    CurrentImageState = &state;
    FakeImage image;
    MakeImage(image, SizeEntry(), HotSpotEntry());
    FakeImage badVtable;
    MakeImageWithoutVtable(badVtable);
    Cursor cursor{};
    WebCore::IntPoint specified{3, 4};
    Require(Throws([&] { _ZN7WebCore6CursorC1EPNS_5ImageERKNS_8IntPointE(nullptr, &image, &specified); }));
    Require(Throws([&] { _ZN7WebCore6CursorC1EPNS_5ImageERKNS_8IntPointE(&cursor, nullptr, &specified); }));
    Require(Throws([&] { _ZN7WebCore6CursorC1EPNS_5ImageERKNS_8IntPointE(&cursor, &image, nullptr); }));
    Require(Throws([&] { _ZN7WebCore6CursorC2EPNS_5ImageERKNS_8IntPointE(&cursor, &badVtable, &specified); }));
    Require(image.refCount == 1);
    Require(badVtable.refCount == 1);
    Require(cursor.image == nullptr);
    Require(static_cast<std::uint32_t>(cursor.type) == 0xFFFFFFFFu);
}

static void TestSetAsPlatformCursorDoesNothing() {
    FakeImageState state;
    CurrentImageState = &state;
    FakeImage image;
    MakeImage(image, SizeEntry(), HotSpotEntry());
    Cursor cursor{};
    WebCore::IntPoint specified{3, 4};
    _ZN7WebCore6CursorC1EPNS_5ImageERKNS_8IntPointE(&cursor, &image, &specified);
    Require(cursor.type == CursorType::Custom);
    Require(cursor.image == &image);
    Require(cursor.hotSpot.m_x == 3 && cursor.hotSpot.m_y == 4);
    Require(cursor.platformCursor == nullptr);
    Require(image.refCount == 2);
}

static void TestImageCursors(std::uint32_t version) {
    sdkVersion = version;
    ProgramSdkVersion::Set(version);
    TestConstructorWithInsideHotSpot();
    TestSecondConstructorSameBehaviour();
    TestIntrinsicHotSpotUsedWhenSpecifiedOutside();
    TestDefaultHotSpotWhenNothingContained();
    TestZeroSizeHasDefaultHotSpotAndSkipsIntrinsic();
    TestHotSpotRectangleBoundary();
    TestSizeWithFraction();
    TestLargeSizeClampedToIntMax();
    TestNullSizeSlotThrows();
    TestNullHotSpotSlotThrows();
    TestInvalidArguments();
    TestSetAsPlatformCursorDoesNothing();
}

int main() {
    ProgramSdkVersion::Set(0x09000000);
    TestNamedSingletons();
    TestFromType();
    TestOutOfRange();
    for (const std::uint32_t version : {0x02000000u, 0x05000000u, 0x06000000u, 0x08000000u, 0x09000000u}) TestImageCursors(version);
    std::puts("WebCore cursor tests passed");
    return 0;
}
