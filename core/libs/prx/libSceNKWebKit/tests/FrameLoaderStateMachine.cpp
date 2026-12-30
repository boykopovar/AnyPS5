#include "prx/libSceNKWebKit/include/FrameLoaderStateMachineExports.hpp"
#include "prx/libSceNKWebKit/tests/GuestPages.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>

namespace {

using Machine = WebCore::FrameLoaderStateMachine;
static_assert(sizeof(Machine) == sizeof(std::uint32_t));

constexpr auto Creating = _ZNK7WebCore23FrameLoaderStateMachine28creatingInitialEmptyDocumentEv;
constexpr auto Displaying = _ZNK7WebCore23FrameLoaderStateMachine32isDisplayingInitialEmptyDocumentEv;
constexpr auto Committing = _ZNK7WebCore23FrameLoaderStateMachine23committingFirstRealLoadEv;
constexpr auto LayoutDone = _ZNK7WebCore23FrameLoaderStateMachine15firstLayoutDoneEv;

struct Expected {
    std::uint32_t state;
    bool creating;
    bool displaying;
    bool committing;
    bool layoutDone;
};

constexpr Expected cases[] = {
    {0, true, false, false, false},
    {1, false, true, true, false},
    {2, false, true, false, false},
    {3, false, false, false, false},
    {4, false, false, false, true},
    {0x100, false, false, false, false},
    {0x101, false, false, false, false},
    {0x104, false, false, false, false},
};

void Require(bool value, std::source_location where = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "FrameLoaderStateMachine check failed at line %u\n", static_cast<unsigned>(where.line()));
    std::abort();
}

void CheckUnreadable(auto predicate, const Machine* self, const char* name) {
    try {
        predicate(self);
    } catch (const std::runtime_error& error) {
        Require(error.what() == std::string(name) + " not implemented");
        return;
    }
    Require(false);
}

void CheckSdk(std::uint32_t sdk) {
    ProgramSdkVersion::Set(sdk);
    for (const auto& row : cases) {
        GuestPages pages;
        auto* bytes = pages.LastBytes(sizeof(row.state));
        std::memcpy(bytes, &row.state, sizeof(row.state));
        pages.MakeReadOnly();
        const auto* self = reinterpret_cast<const Machine*>(bytes);
        Require(Creating(self) == row.creating);
        Require(Displaying(self) == row.displaying);
        Require(Committing(self) == row.committing);
        Require(LayoutDone(self) == row.layoutDone);
    }
    GuestPages pages;
    const Machine* inaccessible[] = {nullptr, reinterpret_cast<const Machine*>(pages.LastBytes(0))};
    for (const auto* self : inaccessible) {
        CheckUnreadable(Creating, self, "_ZNK7WebCore23FrameLoaderStateMachine28creatingInitialEmptyDocumentEv");
        CheckUnreadable(Displaying, self, "_ZNK7WebCore23FrameLoaderStateMachine32isDisplayingInitialEmptyDocumentEv");
        CheckUnreadable(Committing, self, "_ZNK7WebCore23FrameLoaderStateMachine23committingFirstRealLoadEv");
        CheckUnreadable(LayoutDone, self, "_ZNK7WebCore23FrameLoaderStateMachine15firstLayoutDoneEv");
    }
}

}

int main() {
    CheckSdk(0x05ffffff);
    CheckSdk(0x06000000);
    CheckSdk(0x08ffffff);
    CheckSdk(0x09000000);
    CheckSdk(0);
    return 0;
}
