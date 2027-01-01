#include "prx/libSceNKWebKit/include/JscExports.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libc/include/General.hpp"

#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "BundleFrameTree test failed at line %u\n", location.line());
        std::abort();
    }
}

template<class Function>
void RequireInvalidArgument(Function function, std::source_location location = std::source_location::current()) {
    bool threw = false;
    try {
        function();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, location);
}

template<class Function>
void RequireNotImplemented(Function function, std::source_location location = std::source_location::current()) {
    const auto before = NotImplementedCalls_nid_no_patch();
    bool threw = false;
    try {
        function();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw && NotImplementedCalls_nid_no_patch() == before + 1, location);
}

template<class Function>
void RequireGuestFault(Function function, std::source_location location = std::source_location::current()) {
    bool threw = false;
    try {
        function();
    } catch (const GuestFaultError&) {
        threw = true;
    }
    Require(threw, location);
}

NKWebKit::Retained<NKWebKit::BundleFrame> AddChild(NKWebKit::BundleFrame& parent) {
    auto child = NKWebKit::Make<NKWebKit::BundleFrame>();
    child->parentFrame = &parent;
    child->page = parent.page;
    parent.childFrames.push_back(child);
    return child;
}

void RequireDetached(const NKWebKit::BundleFrame& frame, std::source_location location = std::source_location::current()) {
    const void* children = WKBundleFrameCopyChildFrames(&frame);
    Require(children && WKArrayGetSize(children) == 0, location);
    WKRelease(children);
    const void* name = WKBundleFrameCopyName(&frame);
    Require(name && WKStringIsEqualToUTF8CString(name, ""), location);
    WKRelease(name);
    Require(!WKBundleFrameCopyURL(&frame), location);
    Require(!WKBundleFrameCopyProvisionalURL(&frame), location);
    Require(!WKBundleFrameCopySecurityOrigin(&frame), location);
    Require(!WKBundleFrameGetPage(&frame), location);
    Require(!WKBundleFrameGetParentFrame(&frame), location);
    Require(!WKBundleFrameIsMainFrame(&frame), location);
    Require(WKBundleFrameGetFrameLoadState(&frame) == 2, location);
    Require(WKBundleFrameGetPendingUnloadCount(&frame) == 0, location);
    WKBundleFrameStopLoading(&frame);
}

void TestDetachedFrame() {
    RequireDetached(*NKWebKit::Make<NKWebKit::BundleFrame>());
}

void TestSubtreeOutlivesItsParent() {
    auto page = NKWebKit::Make<NKWebKit::BundlePage>();
    auto main = NKWebKit::Make<NKWebKit::BundleFrame>();
    main->page = page.Get();
    auto child = AddChild(*main);
    auto nested = AddChild(*child);
    for (auto* frame : {child.Get(), nested.Get()}) {
        frame->name = u"frame";
        frame->loadState = 1;
        frame->pendingUnloadCount = 2;
        frame->url = NKWebKit::Make<NKWebKit::URL>("https://example.com/a");
        frame->provisionalURL = NKWebKit::Make<NKWebKit::URL>("https://example.com/b");
        frame->securityOrigin = NKWebKit::Retained<NKWebKit::SecurityOrigin>::Adopt(const_cast<NKWebKit::SecurityOrigin*>(
            static_cast<const NKWebKit::SecurityOrigin*>(WKSecurityOriginCreateFromString(WKStringCreateWithUTF8CString("https://example.com")))));
    }
    main = nullptr;
    RequireDetached(*child);
    RequireDetached(*nested);
}

void TestTree() {
    auto page = NKWebKit::Make<NKWebKit::BundlePage>();
    auto main = NKWebKit::Make<NKWebKit::BundleFrame>();
    main->page = page.Get();
    auto first = AddChild(*main);
    auto second = AddChild(*main);
    auto nested = AddChild(*second);

    Require(WKBundleFrameIsMainFrame(main.Get()));
    Require(!WKBundleFrameIsMainFrame(first.Get()));
    Require(!WKBundleFrameIsMainFrame(nested.Get()));
    Require(WKBundleFrameGetPage(main.Get()) == page.Get());
    Require(WKBundleFrameGetPage(nested.Get()) == page.Get());
    Require(!WKBundleFrameGetParentFrame(main.Get()));
    Require(WKBundleFrameGetParentFrame(first.Get()) == main.Get());
    Require(WKBundleFrameGetParentFrame(nested.Get()) == second.Get());

    const void* children = WKBundleFrameCopyChildFrames(main.Get());
    Require(WKArrayGetSize(children) == 2);
    Require(WKArrayGetItemAtIndex(children, 0) == first.Get());
    Require(WKArrayGetItemAtIndex(children, 1) == second.Get());
    main->childFrames.pop_back();
    second->Detach();
    Require(WKArrayGetSize(children) == 2);
    const void* fewer = WKBundleFrameCopyChildFrames(main.Get());
    Require(WKArrayGetSize(fewer) == 1);
    WKRelease(fewer);

    RequireDetached(*second);
    RequireDetached(*nested);
    Require(WKBundleFrameGetPage(first.Get()) == page.Get());

    main = nullptr;
    RequireDetached(*first);
    first = nullptr;
    Require(WKGetTypeID(WKArrayGetItemAtIndex(children, 0)) == WKBundleFrameGetTypeID());
    WKRelease(children);
}

void TestProperties() {
    auto frame = NKWebKit::Make<NKWebKit::BundleFrame>();
    frame->name = u"<!--frame1-->";
    frame->pendingUnloadCount = 3;
    frame->url = NKWebKit::Make<NKWebKit::URL>("https://example.com/a");
    frame->provisionalURL = NKWebKit::Make<NKWebKit::URL>("https://example.com/b");
    frame->securityOrigin = NKWebKit::Retained<NKWebKit::SecurityOrigin>::Adopt(const_cast<NKWebKit::SecurityOrigin*>(
        static_cast<const NKWebKit::SecurityOrigin*>(WKSecurityOriginCreateFromString(WKStringCreateWithUTF8CString("https://example.com")))));

    const void* name = WKBundleFrameCopyName(frame.Get());
    const void* url = WKBundleFrameCopyURL(frame.Get());
    const void* provisional = WKBundleFrameCopyProvisionalURL(frame.Get());
    const void* origin = WKBundleFrameCopySecurityOrigin(frame.Get());
    Require(WKBundleFrameGetPendingUnloadCount(frame.Get()) == 3);
    frame = nullptr;

    Require(WKStringIsEqualToUTF8CString(name, "<!--frame1-->"));
    const void* urlText = WKURLCopyString(url);
    Require(WKStringIsEqualToUTF8CString(urlText, "https://example.com/a"));
    const void* provisionalText = WKURLCopyString(provisional);
    Require(WKStringIsEqualToUTF8CString(provisionalText, "https://example.com/b"));
    const void* host = WKSecurityOriginCopyHost(origin);
    Require(WKStringIsEqualToUTF8CString(host, "example.com"));
    for (const void* value : {name, url, provisional, origin, urlText, provisionalText, host}) WKRelease(value);
}

void TestLoadState() {
    auto main = NKWebKit::Make<NKWebKit::BundleFrame>();
    auto child = AddChild(*main);
    auto nested = AddChild(*child);
    for (std::uint32_t state : {0u, 1u}) {
        nested->loadState = state;
        Require(WKBundleFrameGetFrameLoadState(nested.Get()) == state);
        Require(WKBundleFrameGetFrameLoadState(main.Get()) == 2);
        RequireNotImplemented([&] { WKBundleFrameStopLoading(nested.Get()); });
        RequireNotImplemented([&] { WKBundleFrameStopLoading(main.Get()); });
    }
    nested->loadState = 2;
    WKBundleFrameStopLoading(main.Get());
    Require(WKBundleFrameGetFrameLoadState(main.Get()) == 2);
}

void TestJavaScriptContext() {
    NKWebKit::JSGlobalContextRef context = JSGlobalContextCreate(nullptr);
    Require(!WKBundleFrameForJavaScriptContext(context));
    JSGlobalContextRelease(context);
    RequireGuestFault([] { WKBundleFrameForJavaScriptContext(nullptr); });
}

void TestInvalidFrames() {
    auto page = NKWebKit::Make<NKWebKit::BundlePage>();
    for (const void* value : {static_cast<const void*>(nullptr), static_cast<const void*>(page.Get())}) {
        RequireInvalidArgument([&] { WKBundleFrameCopyChildFrames(value); });
        RequireInvalidArgument([&] { WKBundleFrameCopyName(value); });
        RequireInvalidArgument([&] { WKBundleFrameCopyProvisionalURL(value); });
        RequireInvalidArgument([&] { WKBundleFrameCopySecurityOrigin(value); });
        RequireInvalidArgument([&] { WKBundleFrameCopyURL(value); });
        RequireInvalidArgument([&] { WKBundleFrameGetFrameLoadState(value); });
        RequireInvalidArgument([&] { WKBundleFrameGetPage(value); });
        RequireInvalidArgument([&] { WKBundleFrameGetParentFrame(value); });
        RequireInvalidArgument([&] { WKBundleFrameGetPendingUnloadCount(value); });
        RequireInvalidArgument([&] { WKBundleFrameIsMainFrame(value); });
        RequireInvalidArgument([&] { WKBundleFrameStopLoading(value); });
    }
}

}

int main() {
    TestDetachedFrame();
    TestTree();
    TestSubtreeOutlivesItsParent();
    TestProperties();
    TestLoadState();
    TestJavaScriptContext();
    TestInvalidFrames();
    return 0;
}
