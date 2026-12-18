#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace {

using NKWebKit::InspectorAbi::ConnectionType;
using NKWebKit::InspectorAbi::FrontendChannel;
using NKWebKit::InspectorAbi::FrontendRouter;
using NKWebKit::InspectorAbi::FrontendRouterRef;
using NKWebKit::InspectorAbi::PageFrontendDispatcher;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "Inspector::PageFrontendDispatcher check failed at line %u\n", location.line());
        std::abort();
    }
}

template<class Function>
void RequireThrows(Function function, std::source_location location = std::source_location::current()) {
    bool threw = false;
    try {
        function();
    } catch (const std::exception&) {
        threw = true;
    }
    Require(threw, location);
}

using FrameEvent = void (APS5_VABI*)(PageFrontendDispatcher*, const String*);
using TimestampEvent = void (APS5_VABI*)(PageFrontendDispatcher*, double);
using ScheduledNavigationEvent = void (APS5_VABI*)(PageFrontendDispatcher*, const String*, double);

static_assert(std::is_same_v<decltype(&_ZN9Inspector22PageFrontendDispatcher13frameDetachedERKN3WTF6StringE), FrameEvent>);
static_assert(std::is_same_v<decltype(&_ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd), TimestampEvent>);
static_assert(std::is_same_v<decltype(&_ZN9Inspector22PageFrontendDispatcher19frameStartedLoadingERKN3WTF6StringE), FrameEvent>);
static_assert(std::is_same_v<decltype(&_ZN9Inspector22PageFrontendDispatcher19frameStoppedLoadingERKN3WTF6StringE), FrameEvent>);
static_assert(std::is_same_v<decltype(&_ZN9Inspector22PageFrontendDispatcher20domContentEventFiredEd), TimestampEvent>);
static_assert(std::is_same_v<decltype(&_ZN9Inspector22PageFrontendDispatcher24frameScheduledNavigationERKN3WTF6StringEd), ScheduledNavigationEvent>);

struct CapturedEvent {
    int channelId;
    bool is8Bit;
    std::string bytes;
    std::u16string units;
};

std::vector<CapturedEvent> capturedEvents;

void ClearCaptured() {
    capturedEvents.clear();
}

struct FakeChannel {
    FrontendChannel base;
    int id;
    ConnectionType type;
};

void APS5_VABI FakeDestroyingDestructor(FrontendChannel*) {}

void APS5_VABI FakeDeletingDestructor(FrontendChannel*) {}

ConnectionType APS5_VABI FakeConnectionType(FrontendChannel* self) {
    return reinterpret_cast<FakeChannel*>(self)->type;
}

void APS5_VABI FakeSendMessage(FrontendChannel* self, const String* message) {
    Require(message != nullptr && message->impl != nullptr);
    const StringImpl& impl = *message->impl;
    const bool is8Bit = (impl.hashAndFlags & 4U) != 0;
    CapturedEvent event{reinterpret_cast<FakeChannel*>(self)->id, is8Bit, {}, {}};
    if (is8Bit) {
        const auto* chars = static_cast<const char*>(impl.data);
        event.bytes.assign(chars, impl.length);
    } else {
        const auto* chars = static_cast<const char16_t*>(impl.data);
        event.units.assign(chars, impl.length);
    }
    capturedEvents.push_back(std::move(event));
}

void* const FakeVtable[] = {
    nullptr,
    nullptr,
    reinterpret_cast<void*>(&FakeDestroyingDestructor),
    reinterpret_cast<void*>(&FakeDeletingDestructor),
    reinterpret_cast<void*>(&FakeConnectionType),
    reinterpret_cast<void*>(&FakeSendMessage),
};

FakeChannel MakeChannel(int id, ConnectionType type = ConnectionType::Remote) {
    return FakeChannel{{&FakeVtable[2]}, id, type};
}

String MakeAsciiString(const char* text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text), static_cast<unsigned>(std::strlen(text)));
}

String MakeUtf16String(const char16_t* text, unsigned length) {
    return _ZN3WTF10StringImpl6createEPKDsj(text, length);
}

void RequireSingle8Bit(const char* expected, std::source_location location = std::source_location::current()) {
    Require(capturedEvents.size() == 1, location);
    Require(capturedEvents[0].is8Bit, location);
    Require(capturedEvents[0].bytes == expected, location);
}

void RequireSingle16Bit(const std::u16string& expected, std::source_location location = std::source_location::current()) {
    Require(capturedEvents.size() == 1, location);
    Require(!capturedEvents[0].is8Bit, location);
    Require(capturedEvents[0].units == expected, location);
}

void TestTimestampEvents(PageFrontendDispatcher& dispatcher) {
    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher20domContentEventFiredEd(&dispatcher, 123.5);
    RequireSingle8Bit("{\"method\":\"Page.domContentEventFired\",\"params\":{\"timestamp\":123.5}}");

    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher20domContentEventFiredEd(&dispatcher, 0.0);
    RequireSingle8Bit("{\"method\":\"Page.domContentEventFired\",\"params\":{\"timestamp\":0}}");

    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher20domContentEventFiredEd(&dispatcher, -0.0);
    RequireSingle8Bit("{\"method\":\"Page.domContentEventFired\",\"params\":{\"timestamp\":0}}");

    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher20domContentEventFiredEd(&dispatcher, std::numeric_limits<double>::quiet_NaN());
    RequireSingle8Bit("{\"method\":\"Page.domContentEventFired\",\"params\":{\"timestamp\":null}}");

    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher20domContentEventFiredEd(&dispatcher, std::numeric_limits<double>::infinity());
    RequireSingle8Bit("{\"method\":\"Page.domContentEventFired\",\"params\":{\"timestamp\":null}}");

    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher20domContentEventFiredEd(&dispatcher, -std::numeric_limits<double>::infinity());
    RequireSingle8Bit("{\"method\":\"Page.domContentEventFired\",\"params\":{\"timestamp\":null}}");

    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd(&dispatcher, 456.25);
    RequireSingle8Bit("{\"method\":\"Page.loadEventFired\",\"params\":{\"timestamp\":456.25}}");

    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd(&dispatcher, -3.5);
    RequireSingle8Bit("{\"method\":\"Page.loadEventFired\",\"params\":{\"timestamp\":-3.5}}");

    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd(&dispatcher, std::numeric_limits<double>::quiet_NaN());
    RequireSingle8Bit("{\"method\":\"Page.loadEventFired\",\"params\":{\"timestamp\":null}}");
}

void TestFrameEvents(PageFrontendDispatcher& dispatcher) {
    const String frameId = MakeAsciiString("frame-1");
    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher13frameDetachedERKN3WTF6StringE(&dispatcher, &frameId);
    RequireSingle8Bit("{\"method\":\"Page.frameDetached\",\"params\":{\"frameId\":\"frame-1\"}}");

    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher19frameStartedLoadingERKN3WTF6StringE(&dispatcher, &frameId);
    RequireSingle8Bit("{\"method\":\"Page.frameStartedLoading\",\"params\":{\"frameId\":\"frame-1\"}}");

    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher19frameStoppedLoadingERKN3WTF6StringE(&dispatcher, &frameId);
    RequireSingle8Bit("{\"method\":\"Page.frameStoppedLoading\",\"params\":{\"frameId\":\"frame-1\"}}");

    const String empty;
    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher13frameDetachedERKN3WTF6StringE(&dispatcher, &empty);
    RequireSingle8Bit("{\"method\":\"Page.frameDetached\",\"params\":{\"frameId\":\"\"}}");

    const String emptyNonNull = MakeAsciiString("");
    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher19frameStartedLoadingERKN3WTF6StringE(&dispatcher, &emptyNonNull);
    RequireSingle8Bit("{\"method\":\"Page.frameStartedLoading\",\"params\":{\"frameId\":\"\"}}");

    const String escaped = MakeAsciiString("a\"b\\c\b\f\n\r\t\x01");
    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher19frameStoppedLoadingERKN3WTF6StringE(&dispatcher, &escaped);
    RequireSingle8Bit("{\"method\":\"Page.frameStoppedLoading\",\"params\":{\"frameId\":\"a\\\"b\\\\c\\b\\f\\n\\r\\t\\u0001\"}}");

    const char16_t bmpUnits[] = {u'f', 0x00E9};
    const String bmp = MakeUtf16String(bmpUnits, 2);
    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher13frameDetachedERKN3WTF6StringE(&dispatcher, &bmp);
    RequireSingle16Bit(std::u16string(u"{\"method\":\"Page.frameDetached\",\"params\":{\"frameId\":\"f\u00E9\"}}"));

    const char16_t pairUnits[] = {u'a', 0xD83D, 0xDE00, u'b'};
    const String pair = MakeUtf16String(pairUnits, 4);
    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher19frameStartedLoadingERKN3WTF6StringE(&dispatcher, &pair);
    std::u16string expectedPair(u"{\"method\":\"Page.frameStartedLoading\",\"params\":{\"frameId\":\"a");
    expectedPair.push_back(0xD83D);
    expectedPair.push_back(0xDE00);
    expectedPair.append(u"b\"}}");
    RequireSingle16Bit(expectedPair);

    const char16_t loneUnits[] = {u'x', 0xD800, u'y'};
    const String lone = MakeUtf16String(loneUnits, 3);
    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher19frameStoppedLoadingERKN3WTF6StringE(&dispatcher, &lone);
    RequireSingle16Bit(std::u16string(u"{\"method\":\"Page.frameStoppedLoading\",\"params\":{\"frameId\":\"x\\ud800y\"}}"));

    const std::string longAscii(5000, 'a');
    const String longAsciiString = MakeAsciiString(longAscii.c_str());
    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher13frameDetachedERKN3WTF6StringE(&dispatcher, &longAsciiString);
    RequireSingle8Bit(("{\"method\":\"Page.frameDetached\",\"params\":{\"frameId\":\"" + longAscii + "\"}}").c_str());

    std::u16string longUtf16(5000, u'b');
    longUtf16[4500] = 0x00E9;
    const String longUtf16String = MakeUtf16String(longUtf16.data(), static_cast<unsigned>(longUtf16.size()));
    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher19frameStartedLoadingERKN3WTF6StringE(&dispatcher, &longUtf16String);
    RequireSingle16Bit(u"{\"method\":\"Page.frameStartedLoading\",\"params\":{\"frameId\":\"" + longUtf16 + u"\"}}");
}

void TestScheduledNavigation(PageFrontendDispatcher& dispatcher) {
    const String frameId = MakeAsciiString("main\"1");
    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher24frameScheduledNavigationERKN3WTF6StringEd(&dispatcher, &frameId, 1.25);
    RequireSingle8Bit("{\"method\":\"Page.frameScheduledNavigation\",\"params\":{\"frameId\":\"main\\\"1\",\"delay\":1.25}}");

    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher24frameScheduledNavigationERKN3WTF6StringEd(&dispatcher, &frameId, -0.0);
    RequireSingle8Bit("{\"method\":\"Page.frameScheduledNavigation\",\"params\":{\"frameId\":\"main\\\"1\",\"delay\":0}}");

    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher24frameScheduledNavigationERKN3WTF6StringEd(&dispatcher, &frameId, std::numeric_limits<double>::infinity());
    RequireSingle8Bit("{\"method\":\"Page.frameScheduledNavigation\",\"params\":{\"frameId\":\"main\\\"1\",\"delay\":null}}");
}

void TestRouting() {
    FrontendRouterRef router = _ZN9Inspector14FrontendRouter6createEv();
    PageFrontendDispatcher dispatcher{};
    _ZN9Inspector22PageFrontendDispatcherC1ERNS_14FrontendRouterE(&dispatcher, reinterpret_cast<std::uintptr_t>(router.ptr));
    Require(dispatcher.frontendRouter == router.ptr);

    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd(&dispatcher, 1.0);
    Require(capturedEvents.empty());

    FakeChannel first = MakeChannel(10, ConnectionType::Local);
    FakeChannel second = MakeChannel(20, ConnectionType::Remote);
    _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(router.ptr, &first.base);
    _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(router.ptr, &second.base);

    ClearCaptured();
    _ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd(&dispatcher, 2.5);
    Require(capturedEvents.size() == 2);
    Require(capturedEvents[0].channelId == 10);
    Require(capturedEvents[1].channelId == 20);
    Require(capturedEvents[0].bytes == "{\"method\":\"Page.loadEventFired\",\"params\":{\"timestamp\":2.5}}");
    Require(capturedEvents[1].bytes == "{\"method\":\"Page.loadEventFired\",\"params\":{\"timestamp\":2.5}}");

    _ZN9Inspector14FrontendRouter22disconnectAllFrontendsEv(router.ptr);
}

void TestErrors() {
    const String frameId = MakeAsciiString("f");
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher13frameDetachedERKN3WTF6StringE(nullptr, &frameId); });
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd(nullptr, 0.0); });
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher19frameStartedLoadingERKN3WTF6StringE(nullptr, &frameId); });
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher19frameStoppedLoadingERKN3WTF6StringE(nullptr, &frameId); });
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher20domContentEventFiredEd(nullptr, 0.0); });
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher24frameScheduledNavigationERKN3WTF6StringEd(nullptr, &frameId, 0.0); });

    PageFrontendDispatcher emptyDispatcher{nullptr};
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher13frameDetachedERKN3WTF6StringE(&emptyDispatcher, &frameId); });
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd(&emptyDispatcher, 0.0); });
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher24frameScheduledNavigationERKN3WTF6StringEd(&emptyDispatcher, &frameId, 0.0); });

    FrontendRouterRef router = _ZN9Inspector14FrontendRouter6createEv();
    PageFrontendDispatcher dispatcher{router.ptr};
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher13frameDetachedERKN3WTF6StringE(&dispatcher, nullptr); });
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher19frameStartedLoadingERKN3WTF6StringE(&dispatcher, nullptr); });
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher19frameStoppedLoadingERKN3WTF6StringE(&dispatcher, nullptr); });
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher24frameScheduledNavigationERKN3WTF6StringEd(&dispatcher, nullptr, 0.0); });

    StringImpl nullDataImpl{1U, 4U, nullptr, 4U};
    String nullDataString;
    nullDataString.impl = &nullDataImpl;
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher13frameDetachedERKN3WTF6StringE(&dispatcher, &nullDataString); });
    nullDataString.impl = nullptr;

    unsigned char dummy = 'a';
    StringImpl hugeImpl{1U, 0x10000001U, &dummy, 4U};
    String hugeString;
    hugeString.impl = &hugeImpl;
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher13frameDetachedERKN3WTF6StringE(&dispatcher, &hugeString); });
    hugeString.impl = nullptr;

    auto* const unmappedData = reinterpret_cast<const void*>(std::uintptr_t{0x10});
    StringImpl unreadable8BitImpl{1U, 0x10000000U, unmappedData, 4U};
    String unreadable8BitString;
    unreadable8BitString.impl = &unreadable8BitImpl;
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher13frameDetachedERKN3WTF6StringE(&dispatcher, &unreadable8BitString); });
    unreadable8BitString.impl = nullptr;

    StringImpl unreadable16BitImpl{1U, 0x10000000U, unmappedData, 0U};
    String unreadable16BitString;
    unreadable16BitString.impl = &unreadable16BitImpl;
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher19frameStartedLoadingERKN3WTF6StringE(&dispatcher, &unreadable16BitString); });
    unreadable16BitString.impl = nullptr;

    PageFrontendDispatcher unmappedRouterDispatcher{reinterpret_cast<FrontendRouter*>(std::uintptr_t{0x10})};
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd(&unmappedRouterDispatcher, 0.0); });

    FrontendRouter nullBufferRouter{1U, nullptr, 1U, 1U, {nullptr, nullptr}};
    PageFrontendDispatcher nullBufferDispatcher{&nullBufferRouter};
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd(&nullBufferDispatcher, 0.0); });

    FrontendRouter unmappedBufferRouter{1U, reinterpret_cast<FrontendChannel**>(std::uintptr_t{0x10}), 1U, 1U, {nullptr, nullptr}};
    PageFrontendDispatcher unmappedBufferDispatcher{&unmappedBufferRouter};
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd(&unmappedBufferDispatcher, 0.0); });

    FakeChannel validChannel = MakeChannel(99);
    FakeChannel unmappedVtableChannel{{reinterpret_cast<void* const*>(std::uintptr_t{0x10})}, 100, ConnectionType::Remote};
    void* const nullSendVtable[] = {
        nullptr,
        nullptr,
        reinterpret_cast<void*>(&FakeDestroyingDestructor),
        reinterpret_cast<void*>(&FakeDeletingDestructor),
        reinterpret_cast<void*>(&FakeConnectionType),
        nullptr,
    };
    FakeChannel nullSendChannel{{&nullSendVtable[2]}, 101, ConnectionType::Remote};

    FrontendRouterRef badChannelRouter = _ZN9Inspector14FrontendRouter6createEv();
    _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(badChannelRouter.ptr, &validChannel.base);
    _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(badChannelRouter.ptr, &unmappedVtableChannel.base);
    PageFrontendDispatcher badChannelDispatcher{badChannelRouter.ptr};
    ClearCaptured();
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd(&badChannelDispatcher, 0.0); });
    Require(capturedEvents.empty());

    _ZN9Inspector14FrontendRouter18disconnectFrontendERNS_15FrontendChannelE(badChannelRouter.ptr, &unmappedVtableChannel.base);
    _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(badChannelRouter.ptr, &nullSendChannel.base);
    ClearCaptured();
    RequireThrows([&] { _ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd(&badChannelDispatcher, 0.0); });
    Require(capturedEvents.empty());
    _ZN9Inspector14FrontendRouter22disconnectAllFrontendsEv(badChannelRouter.ptr);
}

}  // namespace

int main() {
    FrontendRouterRef router = _ZN9Inspector14FrontendRouter6createEv();
    FakeChannel channel = MakeChannel(1);
    _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(router.ptr, &channel.base);
    PageFrontendDispatcher dispatcher{};
    _ZN9Inspector22PageFrontendDispatcherC1ERNS_14FrontendRouterE(&dispatcher, reinterpret_cast<std::uintptr_t>(router.ptr));

    TestTimestampEvents(dispatcher);
    TestFrameEvents(dispatcher);
    TestScheduledNavigation(dispatcher);
    _ZN9Inspector14FrontendRouter22disconnectAllFrontendsEv(router.ptr);

    TestRouting();
    TestErrors();
    return 0;
}
