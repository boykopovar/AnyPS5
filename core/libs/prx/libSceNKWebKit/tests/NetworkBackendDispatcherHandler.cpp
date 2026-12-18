#include "prx/libc/include/Api.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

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
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

struct HandlerBase {
    const void* const* vptr;
};

struct DispatcherEntry {
    String key;
    void* value;
};

struct DispatcherMap {
    DispatcherEntry* table;
};

struct ProtocolError {
    int code;
    String message;
};

struct ProtocolErrorVector {
    ProtocolError* buffer;
    unsigned capacity;
    unsigned size;
};

struct OptionalLong {
    std::int64_t value;
    bool hasValue;
};

struct BackendDispatcher {
    unsigned refCount;
    FrontendRouter* frontendRouter;
    DispatcherMap dispatchers;
    ProtocolErrorVector protocolErrors;
    OptionalLong currentRequestId;
};

struct LoadResourceCallback {
    unsigned refCount;
    BackendDispatcher* backendDispatcher;
    std::int64_t requestId;
    bool alreadySent;
};

using SendSuccess = void (APS5_VABI*)(void*, const String*, const String*, int);
using CallbackDestructor = void (APS5_VABI*)(void*);
using HandlerCopyCtor = void (APS5_VABI*)(void*, const void*);
using HandlerDefaultCtor = void (APS5_VABI*)(void*);
using HandlerDeletingDtor = void (APS5_VABI*)(void*);

static_assert(std::is_same_v<decltype(&_ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i), SendSuccess>);
static_assert(std::is_same_v<decltype(&_ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallbackD1Ev), CallbackDestructor>);
static_assert(std::is_same_v<decltype(&_ZN9Inspector31NetworkBackendDispatcherHandlerC2ERKS0_), HandlerCopyCtor>);
static_assert(std::is_same_v<decltype(&_ZN9Inspector31NetworkBackendDispatcherHandlerC2Ev), HandlerDefaultCtor>);
static_assert(std::is_same_v<decltype(&_ZN9Inspector31NetworkBackendDispatcherHandlerD0Ev), HandlerDeletingDtor>);

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "Inspector::NetworkBackendDispatcherHandler check failed at line %u\n", location.line());
        std::abort();
    }
}

template<class Function>
void RequireThrows(Function function) {
    bool threw = false;
    try {
        function();
    } catch (const std::exception&) {
        threw = true;
    }
    Require(threw);
}

String MakeString8(const char* text) {
    const unsigned length = static_cast<unsigned>(std::strlen(text));
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text), length);
}

String MakeString16(const char16_t* text, unsigned length) {
    return _ZN3WTF10StringImpl6createEPKDsj(text, length);
}

std::u16string ReadString16(const String* value) {
    Require(value != nullptr);
    const StringImpl* impl = value->impl;
    if (!impl || impl->length == 0) return {};
    const bool is8Bit = (impl->hashAndFlags & 4U) != 0;
    std::u16string result;
    result.reserve(impl->length);
    if (is8Bit) {
        const auto* chars = static_cast<const unsigned char*>(impl->data);
        for (unsigned i = 0; i < impl->length; ++i) result.push_back(static_cast<char16_t>(chars[i]));
    } else {
        const auto* chars = static_cast<const char16_t*>(impl->data);
        result.assign(chars, impl->length);
    }
    return result;
}

std::vector<std::u16string> sentMessages;
std::vector<int> sentChannels;
LoadResourceCallback* reentrantCallback = nullptr;
String* reentrantContent = nullptr;
String* reentrantMime = nullptr;

ConnectionType APS5_VABI LocalConnectionType(const FrontendChannel*) {
    return ConnectionType::Local;
}

void APS5_VABI CaptureChannel0(FrontendChannel*, const String* message) {
    sentChannels.push_back(0);
    sentMessages.push_back(ReadString16(message));
    if (reentrantCallback) {
        LoadResourceCallback* callback = reentrantCallback;
        reentrantCallback = nullptr;
        _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i(callback, reentrantContent, reentrantMime, 500);
    }
}

void APS5_VABI CaptureChannel1(FrontendChannel*, const String* message) {
    sentChannels.push_back(1);
    sentMessages.push_back(ReadString16(message));
}

void* const Channel0Vtable[] = {nullptr, nullptr, reinterpret_cast<void*>(&LocalConnectionType), reinterpret_cast<void*>(&CaptureChannel0)};
void* const Channel1Vtable[] = {nullptr, nullptr, reinterpret_cast<void*>(&LocalConnectionType), reinterpret_cast<void*>(&CaptureChannel1)};

void TestHandlerVtableAndLifetime() {
    RequireThrows([] { _ZN9Inspector31NetworkBackendDispatcherHandlerC2Ev(nullptr); });
    RequireThrows([] {
        HandlerBase other{nullptr};
        _ZN9Inspector31NetworkBackendDispatcherHandlerC2ERKS0_(nullptr, &other);
    });
    RequireThrows([] {
        HandlerBase target{nullptr};
        _ZN9Inspector31NetworkBackendDispatcherHandlerC2ERKS0_(&target, nullptr);
    });
    RequireThrows([] { _ZN9Inspector31NetworkBackendDispatcherHandlerD0Ev(nullptr); });

    HandlerBase defaultHandler{nullptr};
    HandlerBase copyHandler{nullptr};
    _ZN9Inspector31NetworkBackendDispatcherHandlerC2Ev(&defaultHandler);
    _ZN9Inspector31NetworkBackendDispatcherHandlerC2ERKS0_(&copyHandler, &defaultHandler);
    Require(defaultHandler.vptr != nullptr);
    Require(copyHandler.vptr == defaultHandler.vptr);

    for (std::size_t slot = 0; slot < 16; ++slot) {
        Require(defaultHandler.vptr[slot] == reinterpret_cast<const void*>(&__cxa_pure_virtual_nid_postfix));
    }

    using CompleteDestructor = void (APS5_VABI*)(HandlerBase*);
    using DeletingDestructor = void (APS5_VABI*)(HandlerBase*);
    auto completeDtor = reinterpret_cast<CompleteDestructor>(const_cast<void*>(defaultHandler.vptr[16]));
    auto deletingDtor = reinterpret_cast<DeletingDestructor>(const_cast<void*>(defaultHandler.vptr[17]));
    Require(completeDtor != nullptr);
    Require(deletingDtor != nullptr);
    RequireThrows([completeDtor] { completeDtor(nullptr); });
    completeDtor(&defaultHandler);

    auto* heapHandler = static_cast<HandlerBase*>(_Znwm_nid_postfix(sizeof(HandlerBase)));
    _ZN9Inspector31NetworkBackendDispatcherHandlerC2Ev(heapHandler);
    _ZN9Inspector31NetworkBackendDispatcherHandlerD0Ev(heapHandler);

    auto* heapHandler2 = static_cast<HandlerBase*>(_Znwm_nid_postfix(sizeof(HandlerBase)));
    _ZN9Inspector31NetworkBackendDispatcherHandlerC2Ev(heapHandler2);
    deletingDtor(heapHandler2);
}

void TestSendSuccess() {
    FrontendRouter router{};
    _ZN9Inspector14FrontendRouterC1Ev(&router);
    FrontendChannel channel0{Channel0Vtable};
    FrontendChannel channel1{Channel1Vtable};

    BackendDispatcher dispatcher{};
    dispatcher.refCount = 2;
    dispatcher.frontendRouter = &router;
    dispatcher.dispatchers.table = nullptr;
    dispatcher.protocolErrors = {};
    dispatcher.currentRequestId = {42LL, true};

    LoadResourceCallback callback{1, &dispatcher, 42LL, false};
    String content = MakeString8("hello");
    String mime = MakeString8("text/plain");

    RequireThrows([&] { _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i(nullptr, &content, &mime, 200); });
    RequireThrows([&] { _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i(&callback, nullptr, &mime, 200); });
    RequireThrows([&] { _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i(&callback, &content, nullptr, 200); });

    LoadResourceCallback nullDispatcher{1, nullptr, 1LL, false};
    RequireThrows([&] { _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i(&nullDispatcher, &content, &mime, 200); });

    BackendDispatcher noRouter{};
    noRouter.refCount = 1;
    noRouter.frontendRouter = nullptr;
    LoadResourceCallback nullRouterCallback{1, &noRouter, 1LL, false};
    RequireThrows([&] { _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i(&nullRouterCallback, &content, &mime, 200); });

    BackendDispatcher withErrors{};
    withErrors.refCount = 1;
    withErrors.frontendRouter = &router;
    withErrors.protocolErrors.size = 1;
    LoadResourceCallback errorCallback{1, &withErrors, 1LL, false};
    RequireThrows([&] { _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i(&errorCallback, &content, &mime, 200); });

    sentMessages.clear();
    sentChannels.clear();
    _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i(&callback, &content, &mime, 200);
    Require(callback.alreadySent);
    Require(sentMessages.empty());

    _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(&router, &channel0);
    _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(&router, &channel1);

    callback.alreadySent = false;
    reentrantCallback = &callback;
    reentrantContent = &content;
    reentrantMime = &mime;
    _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i(&callback, &content, &mime, 200);
    Require(callback.alreadySent);
    Require(sentMessages.size() == 2);
    Require(sentChannels.size() == 2);
    Require(sentChannels[0] == 0);
    Require(sentChannels[1] == 1);
    Require(sentMessages[0] == uR"({"result":{"content":"hello","mimeType":"text/plain","status":200},"id":42})");
    Require(sentMessages[1] == uR"({"result":{"content":"hello","mimeType":"text/plain","status":200},"id":42})");

    sentMessages.clear();
    _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i(&callback, &content, &mime, 404);
    Require(sentMessages.empty());

    _ZN9Inspector14FrontendRouter18disconnectFrontendERNS_15FrontendChannelE(&router, &channel1);

    sentMessages.clear();
    LoadResourceCallback escapedCallback{1, &dispatcher, -9007199254740993LL, false};
    String escapedContent = MakeString8("a\"b\\c\nd\te\rf\x01");
    String emptyMime;
    _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i(&escapedCallback, &escapedContent, &emptyMime, std::numeric_limits<int>::min());
    Require(sentMessages.size() == 1);
    Require(sentMessages[0] == uR"({"result":{"content":"a\"b\\c\nd\te\rf\u0001","mimeType":"","status":-2147483648},"id":-9007199254740993})");

    sentMessages.clear();
    const char16_t wideChars[] = {u'h', 0x00E9, 0x2603, 0xD800};
    String wideContent = MakeString16(wideChars, 4);
    String mime16 = MakeString8("text/html; charset=utf-16");
    LoadResourceCallback wideCallback{1, &dispatcher, 0LL, false};
    _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i(&wideCallback, &wideContent, &mime16, 0);
    Require(sentMessages.size() == 1);
    std::u16string expectedWide = uR"({"result":{"content":"h)";
    expectedWide.push_back(0x00E9);
    expectedWide.push_back(0x2603);
    expectedWide += uR"(\ud800","mimeType":"text/html; charset=utf-16","status":0},"id":0})";
    Require(sentMessages[0] == expectedWide);

    _ZN9Inspector14FrontendRouterD1Ev(&router);
}

void TestCallbackDestructor() {
    RequireThrows([] { _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallbackD1Ev(nullptr); });

    auto* router = static_cast<FrontendRouter*>(_ZN3WTF10fastMallocEm(sizeof(FrontendRouter)));
    _ZN9Inspector14FrontendRouterC1Ev(router);

    auto* dispatcher = static_cast<BackendDispatcher*>(_ZN3WTF16fastZeroedMallocEm(sizeof(BackendDispatcher)));
    dispatcher->refCount = 2;
    dispatcher->frontendRouter = router;

    String domainKey = MakeString8("Network");
    auto* domainImpl = domainKey.impl;
    domainImpl->refCount += 2;
    auto* rawTable = static_cast<unsigned char*>(_ZN3WTF16fastZeroedMallocEm(4 * sizeof(unsigned) + 4 * sizeof(DispatcherEntry)));
    auto* table = reinterpret_cast<DispatcherEntry*>(rawTable + 4 * sizeof(unsigned));
    reinterpret_cast<unsigned*>(table)[-1] = 4;
    table[0].key.impl = domainImpl;
    table[1].key.impl = reinterpret_cast<StringImpl*>(~std::uintptr_t(0));
    dispatcher->dispatchers.table = table;

    String errString = MakeString8("boom");
    auto* errImpl = errString.impl;
    errImpl->refCount += 2;
    auto* errors = static_cast<ProtocolError*>(_ZN3WTF16fastZeroedMallocEm(2 * sizeof(ProtocolError)));
    errors[0].code = 1;
    errors[0].message.impl = errImpl;
    dispatcher->protocolErrors.buffer = errors;
    dispatcher->protocolErrors.capacity = 2;
    dispatcher->protocolErrors.size = 1;

    LoadResourceCallback callback1{1, dispatcher, 7LL, false};
    _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallbackD1Ev(&callback1);
    Require(callback1.backendDispatcher == nullptr);
    Require(dispatcher->refCount == 1);
    Require(router->refCount == 1);
    Require(domainImpl->refCount == 4);
    Require(errImpl->refCount == 4);

    LoadResourceCallback callback2{1, dispatcher, 8LL, false};
    _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallbackD1Ev(&callback2);
    Require(callback2.backendDispatcher == nullptr);
    Require(domainImpl->refCount == 2);
    Require(errImpl->refCount == 2);
}

}  // namespace

int main() {
    TestHandlerVtableAndLifetime();
    TestSendSuccess();
    TestCallbackDestructor();
    return 0;
}
