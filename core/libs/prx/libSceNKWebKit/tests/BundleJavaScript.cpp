#include "prx/libSceNKWebKit/include/JscExports.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Jsc.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libc/include/General.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <vector>

using namespace NKWebKit;

namespace {

int finalized = 0;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "BundleJavaScript test failed at line %u\n", location.line());
        std::abort();
    }
}

template<class Error, class Function>
void RequireThrow(Function function, std::source_location location = std::source_location::current()) {
    bool threw = false;
    try {
        function();
    } catch (const Error&) {
        threw = true;
    }
    Require(threw, location);
}

void APS5_VABI CountFinalize(JSObjectRef) {
    ++finalized;
}

JSValueRef Evaluate(JSContextRef context, const char* source) {
    JSStringRef script = JSStringCreateWithUTF8CString_nid_postfix(source);
    JSValueRef value = JSEvaluateScript(context, script, nullptr, nullptr, 1, nullptr);
    JSStringRelease_nid_postfix(script);
    Require(value != nullptr);
    return value;
}

std::vector<std::uint8_t> CopiedBytes(const void* bundle, JSContextRef context, const char* source) {
    const void* data = WKBundleCreateWKDataFromUInt8Array(bundle, context, Evaluate(context, source));
    Require(WKGetTypeID(data) == WKDataGetTypeID());
    auto bytes = Cast<Data>(data, __func__)->bytes;
    WKRelease(data);
    return bytes;
}

void TestData(const void* bundle, JSContextRef context) {
    using Bytes = std::vector<std::uint8_t>;
    Require(CopiedBytes(bundle, context, "new Uint8Array([1, 2, 255])") == Bytes{1, 2, 255});
    Require(CopiedBytes(bundle, context, "new Uint8Array([1, 2, 3, 4, 5]).subarray(1, 4)") == Bytes{2, 3, 4});
    Require(CopiedBytes(bundle, context, "new Uint8Array(0)").empty());
    Require(CopiedBytes(bundle, context, "var resizable = new Uint8Array(new ArrayBuffer(2, {maxByteLength: 4})); resizable[0] = 9; resizable.buffer.resize(3); resizable") == Bytes{9, 0, 0});
    Require(CopiedBytes(bundle, context, "var shrunk = new Uint8Array(new ArrayBuffer(8, {maxByteLength: 8}), 1); shrunk[1] = 4; shrunk.buffer.resize(3); shrunk") == Bytes{0, 4});
    Require(CopiedBytes(bundle, context, "var outside = new Uint8Array(new ArrayBuffer(8, {maxByteLength: 8}), 2, 4); outside.buffer.resize(5); outside").empty());
    Require(CopiedBytes(bundle, context, "var detached = new Uint8Array([7]); detached.buffer.transfer(); detached").empty());

    JSValueRef array = Evaluate(context, "var later = new Uint8Array([5]); later");
    const void* data = WKBundleCreateWKDataFromUInt8Array(bundle, context, array);
    Evaluate(context, "later[0] = 6");
    Require(Cast<Data>(data, __func__)->bytes == Bytes{5});
    WKRelease(data);

    for (const char* source : {"[1, 2]", "'12'", "7", "null", "undefined", "({})", "new ArrayBuffer(2)", "new Uint8ClampedArray(2)", "new Int8Array(2)", "new DataView(new ArrayBuffer(2))", "new Uint8Array(new SharedArrayBuffer(2))"}) {
        JSValueRef value = Evaluate(context, source);
        RequireThrow<GuestFaultError>([&] { WKBundleCreateWKDataFromUInt8Array(bundle, context, value); });
    }
    RequireThrow<GuestFaultError>([&] { WKBundleCreateWKDataFromUInt8Array(bundle, context, nullptr); });
    RequireThrow<GuestFaultError>([&] { WKBundleCreateWKDataFromUInt8Array(bundle, nullptr, array); });
    RequireThrow<std::invalid_argument>([&] { WKBundleCreateWKDataFromUInt8Array(nullptr, context, array); });
}

JSValueRef APS5_VABI CopyWhileTheLimitIsPassed(JSContextRef context, JSObjectRef, JSObjectRef, std::size_t, const JSValueRef* arguments, JSValueRef*) {
    auto bundle = Make<Bundle>();
    JSObjectGetTypedArrayByteLength(context, JSValueToObject(context, arguments[0], nullptr), nullptr);
    for (int copy = 0; copy < 12000; ++copy) {
        const void* data = WKBundleCreateWKDataFromUInt8Array(bundle.Get(), context, arguments[0]);
        Require(Cast<Data>(data, __func__)->bytes == std::vector<std::uint8_t>{2, 3});
        WKRelease(data);
    }
    return JSValueMakeUndefined(context);
}

void TestDataUnderATimeLimit() {
    JSContextGroupRef group = JSContextGroupCreate();
    JSGlobalContextRef context = JSGlobalContextCreateInGroup(group, nullptr);
    JSValueRef array = Evaluate(context, "var view = new Uint8Array([1, 2, 3]).subarray(1); view");
    JSObjectRef copy = JSObjectMakeFunctionWithCallback(context, nullptr, &CopyWhileTheLimitIsPassed);
    JSValueProtect(context, copy);
    JSContextGroupSetExecutionTimeLimit(group, 0.0, nullptr, nullptr);
    for (int shift = 0; shift < 3; ++shift) {
        Require(JSObjectCallAsFunction(context, copy, nullptr, 1, &array, nullptr) != nullptr);
    }
    JSContextGroupClearExecutionTimeLimit(group);
    JSValueUnprotect(context, copy);
    JSGlobalContextRelease(context);
    JSContextGroupRelease(group);
}

void TestCollection(const void* bundle, JSGlobalContextRef context) {
    JSClassDefinition definition = kJSClassDefinitionEmpty;
    definition.finalize = &CountFinalize;
    JSClassRef countedClass = JSClassCreate(&definition);
    JSObjectRef kept = JSObjectMake(context, countedClass, nullptr);
    JSValueProtect(context, kept);
    int expected = 0;
    for (int kind : {0, 1, 2}) {
        JSObjectMake(context, countedClass, nullptr);
        Require(finalized == expected);
        if (kind == 0) WKBundleGarbageCollectJavaScriptObjects(bundle);
        if (kind == 1) WKBundleGarbageCollectJavaScriptObjectsOnAlternateThreadForDebugging(bundle, true);
        if (kind == 2) WKBundleGarbageCollectJavaScriptObjectsOnAlternateThreadForDebugging(bundle, false);
        Require(finalized == ++expected);
    }
    JSValueUnprotect(context, kept);
    WKBundleGarbageCollectJavaScriptObjects(bundle);
    Require(finalized == expected + 1);
    JSClassRelease(countedClass);

    auto unused = Make<Bundle>();
    WKBundleGarbageCollectJavaScriptObjects(unused.Get());
    WKBundleGarbageCollectJavaScriptObjectsOnAlternateThreadForDebugging(unused.Get(), true);
    Require(!unused->context);
    auto frame = Make<BundleFrame>();
    for (const void* value : {static_cast<const void*>(nullptr), static_cast<const void*>(frame.Get())}) {
        RequireThrow<std::invalid_argument>([&] { WKBundleGarbageCollectJavaScriptObjects(value); });
        RequireThrow<std::invalid_argument>([&] { WKBundleGarbageCollectJavaScriptObjectsOnAlternateThreadForDebugging(value, true); });
    }
}

void TestNodeHandle(JSContextRef context) {
    for (const char* source : {"({})", "[]", "(function() {})", "globalThis"}) {
        Require(!WKBundleNodeHandleCreate(context, Evaluate(context, source)));
    }
    Require(!WKBundleNodeHandleCreate(nullptr, Evaluate(context, "({})")));
    RequireThrow<GuestFaultError>([&] { WKBundleNodeHandleCreate(context, nullptr); });
}

}

int main() {
    auto bundle = Make<Bundle>();
    bundle->context = JSGlobalContextCreate(nullptr);
    TestData(bundle.Get(), bundle->context);
    TestDataUnderATimeLimit();
    TestCollection(bundle.Get(), bundle->context);
    TestNodeHandle(bundle->context);
    return 0;
}
