#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libSceNKWebKit/include/FunctionDispatcherExports.hpp"
#include "prx/libSceNKWebKit/include/NoOpExports.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

namespace {

using NKWebKit::WtfAbi::FunctionDispatcher;
using NKWebKit::WtfAbi::VoidFunction;

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "FunctionDispatcher check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

template <typename Function>
Function Exported(const char* name, Function linked) {
#ifdef _WIN32
    auto* symbol = reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA("libSceNKWebKit.prx"), name));
    if (!symbol) {
        std::fprintf(stderr, "%s is not exported by libSceNKWebKit\n", name);
        std::abort();
    }
    return reinterpret_cast<Function>(symbol);
#else
    (void)name;
    return linked;
#endif
}

#define ExportedFunction(name) Exported(#name, &name)

template <typename Exception, typename Callable>
bool Throws(Callable&& callable) {
    try {
        callable();
    } catch (const Exception&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

void TestConstructorAndVtable() {
    FunctionDispatcher dispatcher;
    std::memset(static_cast<void*>(&dispatcher), 0xA5, sizeof(dispatcher));
    _ZN3WTF18FunctionDispatcherC2Ev(&dispatcher);
    Require(dispatcher.vptr != nullptr);
    const auto* header = reinterpret_cast<const std::uintptr_t*>(dispatcher.vptr);
    Require(header[-2] == 0);
    Require(header[-1] == 0);
    Require(dispatcher.vptr->completeDestructor != nullptr);
    Require(dispatcher.vptr->deletingDestructor == ExportedFunction(_ZN3WTF18FunctionDispatcherD0Ev));
    Require(dispatcher.vptr->dispatch != nullptr);
    dispatcher.vptr->completeDestructor(&dispatcher);
    VoidFunction task{nullptr};
    Require(Throws<std::logic_error>([&] { dispatcher.vptr->dispatch(&dispatcher, &task); }));
}

void TestDeletingDestructor() {
    auto* direct = static_cast<FunctionDispatcher*>(_Znwm_nid_postfix(sizeof(FunctionDispatcher)));
    std::memset(static_cast<void*>(direct), 0x5A, sizeof(FunctionDispatcher));
    _ZN3WTF18FunctionDispatcherC2Ev(direct);
    Require(direct->vptr != nullptr);
    _ZN3WTF18FunctionDispatcherD0Ev(direct);

    auto* viaVtable = static_cast<FunctionDispatcher*>(_Znwm_nid_postfix(sizeof(FunctionDispatcher)));
    _ZN3WTF18FunctionDispatcherC2Ev(viaVtable);
    viaVtable->vptr->deletingDestructor(viaVtable);
}

void TestNullArguments() {
    Require(Throws<std::invalid_argument>([] { _ZN3WTF18FunctionDispatcherC2Ev(nullptr); }));
    Require(Throws<std::invalid_argument>([] { _ZN3WTF18FunctionDispatcherD0Ev(nullptr); }));
}

} // namespace

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestConstructorAndVtable();
    TestDeletingDestructor();
    TestNullArguments();
    std::puts("FunctionDispatcher tests passed");
    return 0;
}
