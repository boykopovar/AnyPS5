#pragma once

#include "LibraryHeap.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/InspectorBackendDispatcherAbi.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <set>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace InspectorTest {

using NKWebKit::InspectorAbi::BackendDispatcher;
using NKWebKit::InspectorAbi::ConnectionType;
using NKWebKit::InspectorAbi::FrontendChannel;
using NKWebKit::InspectorAbi::FrontendRouter;
using NKWebKit::InspectorAbi::FrontendRouterRef;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

inline std::string context;

inline void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "%s:%u: check failed (%s)\n", location.file_name(), static_cast<unsigned>(location.line()), context.c_str());
    std::exit(1);
}

inline void RequireText(std::string_view actual, std::string_view expected, std::source_location location = std::source_location::current()) {
    if (actual == expected) return;
    std::fprintf(stderr, "actual:   %.*s\nexpected: %.*s\n", static_cast<int>(actual.size()), actual.data(), static_cast<int>(expected.size()), expected.data());
    Require(false, location);
}

inline String Make(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

inline String MakeWide(std::u16string_view text) {
    return _ZN3WTF10StringImpl6createEPKDsj(text.data(), static_cast<unsigned>(text.size()));
}

inline std::string Read(const StringImpl* string) {
    if (!string) return "<null>";
    const NKWebKit::WtfAbi::StringView view = NKWebKit::WtfAbi::ViewOf(string);
    std::string text;
    for (unsigned i = 0; i < view.length; ++i) {
        const unsigned unit = NKWebKit::WtfAbi::CodeUnitAt(view, i);
        if (unit < 0x80) {
            text += static_cast<char>(unit);
        } else {
            char escaped[8];
            std::snprintf(escaped, sizeof(escaped), "<%x>", unit);
            text += escaped;
        }
    }
    return text;
}

inline std::string Serialize(const NKWebKit::JsonAbi::Value* value) {
    if (!value) return "<none>";
    NKWebKit::JsonAbi::StringBuilder output{};
    NKWebKit::WtfAbi::Clear(output);
    output.shouldCrashOnOverflow = true;
    value->vptr->writeJSON(value, output);
    const String text = NKWebKit::WtfAbi::ToString(output);
    NKWebKit::WtfAbi::Clear(output);
    return Read(text.impl);
}

inline void Share(String& target, const String& text) {
    if (text.impl) text.impl->refCount += 2;
    target.impl = text.impl;
}

template<typename TObject>
TObject* AllocateZeroed(std::size_t count = 1) {
    return static_cast<TObject*>(_ZN3WTF16fastZeroedMallocEm(count * sizeof(TObject)));
}

struct Channel {
    FrontendChannel base;
    std::vector<std::string> messages;
};

inline ConnectionType APS5_VABI ReportConnectionType(FrontendChannel*) {
    return ConnectionType::Local;
}

inline void APS5_VABI KeepMessage(FrontendChannel* self, const String* message) {
    reinterpret_cast<Channel*>(self)->messages.push_back(Read(message->impl));
}

inline void APS5_VABI IgnoreDestruction(FrontendChannel*) {}

inline void* const ChannelVtable[] = {
    reinterpret_cast<void*>(&IgnoreDestruction),
    reinterpret_cast<void*>(&IgnoreDestruction),
    reinterpret_cast<void*>(&ReportConnectionType),
    reinterpret_cast<void*>(&KeepMessage),
};

struct Session {
    Channel channel{{ChannelVtable}, {}};
    FrontendRouter* router;
    BackendDispatcher* backend;

    explicit Session(bool isConnected = true) {
        FrontendRouterRef created = _ZN9Inspector14FrontendRouter6createEv();
        router = created.ptr;
        created.ptr = nullptr;
        if (isConnected) _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(router, &channel.base);
        backend = static_cast<BackendDispatcher*>(_ZN3WTF16fastZeroedMallocEm(sizeof(BackendDispatcher)));
        backend->refCount = 1;
        backend->frontendRouter = router;
        ++router->refCount;
    }
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    ~Session() {
        Require(backend->refCount == 1);
        _ZN9Inspector17BackendDispatcherD1Ev(backend);
        _ZN3WTF8fastFreeEPv(backend);
        Require(router->refCount == 1);
        const FrontendRouterRef last(router);
    }

    std::string TakeMessage() {
        if (channel.messages.empty()) return "<none>";
        Require(channel.messages.size() == 1);
        std::string message = std::move(channel.messages.front());
        channel.messages.clear();
        return message;
    }

    std::string Dispatch(std::string_view message) {
        _ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE(backend, Make(message));
        Require(!_ZNK9Inspector17BackendDispatcher17hasProtocolErrorsEv(backend));
        return TakeMessage();
    }
};

struct ExpectedError {
    int code;
    std::string message;
};

inline std::string ErrorResponse(const std::vector<ExpectedError>& errors, std::string_view id) {
    const auto entry = [](const ExpectedError& error) { return "{\"code\":" + std::to_string(error.code) + ",\"message\":\"" + error.message + "\"}"; };
    std::string text = "{\"error\":" + entry(errors.back());
    text.pop_back();
    text += ",\"data\":[";
    for (const ExpectedError& error : errors) text += entry(error) + ",";
    text.back() = ']';
    return text + "},\"id\":" + std::string(id) + "}";
}

inline bool IsPureVirtual(const void* slot) {
#ifdef _WIN32
    static const void* const libraryPureVirtual = slot;
    return slot && slot == libraryPureVirtual;
#else
    return slot == reinterpret_cast<const void*>(&__cxa_pure_virtual_nid_postfix);
#endif
}

inline void RequireVtable(const void* vtable, std::initializer_list<int> pureSlots, int size, std::source_location location = std::source_location::current()) {
    const void* const* slots = static_cast<const void* const*>(vtable);
    Require(slots && !slots[-1] && !slots[-2], location);
    for (int slot = 0; slot < size; ++slot) {
        const bool isPure = std::find(pureSlots.begin(), pureSlots.end(), slot) != pureSlots.end();
        Require(slots[slot] && (isPure ? IsPureVirtual(slots[slot]) : !pureSlots.size() || slots[slot] != slots[*pureSlots.begin()]), location);
    }
}

inline std::set<void*> guestAllocations;

inline void* APS5_VABI AllocateGuest(std::size_t size) {
    void* pointer = std::malloc(size ? size : 1);
    Require(pointer != nullptr);
    guestAllocations.insert(pointer);
    return pointer;
}

inline void APS5_VABI FreeGuest(void* pointer) {
    if (!pointer) return;
    Require(guestAllocations.erase(pointer) == 1);
    std::free(pointer);
}

inline void RegisterGuestHeap() {
    void* api[10] = {reinterpret_cast<void*>(&AllocateGuest), reinterpret_cast<void*>(&FreeGuest)};
    for (int i = 2; i < 7; ++i) api[i] = reinterpret_cast<void*>(+[]() APS5_VABI -> void* { std::abort(); });
    ApplicationHeapRegister_nid_no_patch(api);
}

inline void RunTests(std::initializer_list<void (*)()> tests, std::source_location location = std::source_location::current()) {
    if (CanCountLibraryHeap) Require(CountLibraryHeap(), location);
    else std::puts("skipped: only the Windows test counts the blocks of the library");
    RegisterGuestHeap();
    unsigned number = 0;
    for (void (*const test)() : tests) {
        const std::size_t libraryCount = LibraryAllocationCount();
        const std::size_t guestCount = guestAllocations.size();
        test();
        context = "blocks left by test " + std::to_string(++number) + ": " + std::to_string(LibraryAllocationCount() - libraryCount);
        Require(LibraryAllocationCount() == libraryCount && guestAllocations.size() == guestCount, location);
    }
}

template<typename TException, typename TFunction>
void RequireThrows(TFunction function, std::source_location location = std::source_location::current()) {
    bool threw = false;
    try {
        function();
    } catch (const TException&) {
        threw = true;
    }
    Require(threw, location);
}

template<typename TFunction>
void RequireStop(TFunction function, std::string_view name, std::source_location location = std::source_location::current()) {
    std::string reason;
    try {
        function();
    } catch (const std::runtime_error& error) {
        reason = error.what();
    }
    RequireText(reason, std::string(name) + " not implemented", location);
}

template<typename TFunction>
void RequireGuestFault(TFunction function, std::source_location location = std::source_location::current()) {
    std::string reason;
    try {
        function();
    } catch (const std::runtime_error& error) {
        reason = error.what();
    }
    Require(reason.find(" called with an input the console module faults on") != std::string::npos, location);
}

}  // namespace InspectorTest
