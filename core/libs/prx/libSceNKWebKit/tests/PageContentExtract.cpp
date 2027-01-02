#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/PageLoadExports.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "tests/ProcessParametersFixture.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

namespace {

std::array<std::byte, 0x60> processParameters{};

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "WKPage content extract check failed at line %u\n", location.line());
        std::abort();
    }
}

template<class Function>
void RequireInvalidArgument(Function function) {
    bool threw = false;
    try {
        function();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

struct CallbackState {
    std::uint32_t type = 0;
    std::uint64_t size = 0;
    int callCount = 0;
};

void APS5_VABI OnResult(const void* result, const void* error, void* context) {
    Require(error == nullptr);
    auto* state = static_cast<CallbackState*>(context);
    state->type = result ? WKGetTypeID(result) : 0;
    if (state->type == WKStringGetTypeID()) state->size = WKStringGetLength(result);
    state->callCount++;
}

void APS5_VABI OnResultWithError(const void* result, const void* error, void* context) {
    Require(WKGetTypeID(error) == WKErrorGetTypeID() && WKErrorGetErrorCode(error) == 0);
    OnResult(result, nullptr, context);
}

void APS5_VABI StopLoop(void*) {
    WKRunLoopStopMain();
}

void RunLoopOnce() {
    WKRunLoopCallOnMainThread(StopLoop, nullptr);
    WKRunLoopRunMain();
}

}

int main() {
    Require(ProcessParametersFixture::Install(processParameters.data(), processParameters.size()));
    const auto startProgram = [](std::uint32_t sdkVersion) { std::memcpy(processParameters.data() + 0x14, &sdkVersion, sizeof(sdkVersion)); };
    WKRunLoopInitializeMain();
    auto page = NKWebKit::Make<NKWebKit::Page>();
    const void* pageRef = page.Get();
    auto frame = NKWebKit::Make<NKWebKit::Frame>();

    constexpr decltype(&WKPageGetContentsAsString) stringQueries[] = {WKPageGetContentsAsString, WKPageRenderTreeExternalRepresentation, WKPageGetBytecodeProfile, WKPageGetSamplingProfilerOutput};

    for (const bool isClosed : {false, true}) {
        page->isClosed = isClosed;
        for (const auto query : stringQueries) {
            CallbackState state{};
            query(pageRef, &state, OnResult);
            Require(state.callCount == 0);
            RunLoopOnce();
            Require(state.callCount == 1);
            Require(state.type == WKStringGetTypeID());
            Require(state.size == 0);
            query(pageRef, nullptr, nullptr);
        }

        {
            CallbackState state{};
            WKPageGetSourceForFrame(pageRef, frame.Get(), &state, OnResult);
            Require(state.callCount == 0);
            RunLoopOnce();
            Require(state.callCount == 1 && state.type == WKStringGetTypeID() && state.size == 0);
            WKPageGetSourceForFrame(pageRef, frame.Get(), nullptr, nullptr);
        }

        {
            CallbackState state{};
            WKPageGetSelectionAsWebArchiveData(pageRef, &state, OnResult);
            Require(state.callCount == 0);
            RunLoopOnce();
            Require(state.callCount == 1);
            Require(state.type == 0);
            WKPageGetSelectionAsWebArchiveData(pageRef, nullptr, nullptr);
        }

        {
            CallbackState state{};
            WKPageGetContentsAsMHTMLData(pageRef, &state, OnResult);
            WKPageGetContentsAsMHTMLData(pageRef, nullptr, nullptr);
            RunLoopOnce();
            Require(state.callCount == 0);
        }
    }

    startProgram(0x05000000);
    for (const bool isClosed : {false, true}) {
        page->isClosed = isClosed;
        for (const auto query : stringQueries) {
            CallbackState state{};
            query(pageRef, &state, OnResultWithError);
            Require(state.callCount == 1 && state.type == WKStringGetTypeID() && state.size == 0);
        }
        CallbackState state{};
        WKPageGetSelectionAsWebArchiveData(pageRef, &state, OnResultWithError);
        Require(state.callCount == 1 && state.type == 0);
        WKPageGetContentsAsMHTMLData(pageRef, &state, OnResultWithError);
        RunLoopOnce();
        Require(state.callCount == 1);
    }
    startProgram(0);
    page->isClosed = false;

    RequireInvalidArgument([] { WKPageGetContentsAsString(nullptr, nullptr, nullptr); });
    RequireInvalidArgument([] { WKPageRenderTreeExternalRepresentation(nullptr, nullptr, nullptr); });
    RequireInvalidArgument([] { WKPageGetBytecodeProfile(nullptr, nullptr, nullptr); });
    RequireInvalidArgument([] { WKPageGetSamplingProfilerOutput(nullptr, nullptr, nullptr); });
    RequireInvalidArgument([] { WKPageGetContentsAsMHTMLData(nullptr, nullptr, nullptr); });
    RequireInvalidArgument([] { WKPageGetSelectionAsWebArchiveData(nullptr, nullptr, nullptr); });

    RequireInvalidArgument([&] { WKPageGetSourceForFrame(nullptr, frame.Get(), nullptr, nullptr); });
    RequireInvalidArgument([&] { WKPageGetSourceForFrame(pageRef, nullptr, nullptr, nullptr); });
    RequireInvalidArgument([&] { WKPageGetSourceForFrame(pageRef, pageRef, nullptr, nullptr); });

    RequireInvalidArgument([&] { WKPageGetContentsAsString(frame.Get(), nullptr, nullptr); });
    RequireInvalidArgument([&] { WKPageRenderTreeExternalRepresentation(frame.Get(), nullptr, nullptr); });
    RequireInvalidArgument([&] { WKPageGetBytecodeProfile(frame.Get(), nullptr, nullptr); });
    RequireInvalidArgument([&] { WKPageGetSamplingProfilerOutput(frame.Get(), nullptr, nullptr); });
    RequireInvalidArgument([&] { WKPageGetContentsAsMHTMLData(frame.Get(), nullptr, nullptr); });
    RequireInvalidArgument([&] { WKPageGetSelectionAsWebArchiveData(frame.Get(), nullptr, nullptr); });

    return 0;
}
