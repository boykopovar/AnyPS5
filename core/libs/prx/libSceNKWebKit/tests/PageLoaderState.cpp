#include "GuestObject.hpp"
#include "prx/libSceNKWebKit/include/PageLoaderStateExports.hpp"

using namespace NKWebKit::Tests;

namespace {

void CheckFrameLoader() {
    GuestObject<112> loader;
    int current = 0, provisional = 0;
    loader.Put<void*>(88, &current);
    loader.Put<void*>(96, &provisional);
    for (const std::uint8_t state : {std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{2}}) {
        loader.Put(80, state);
        Require(_ZNK7WebCore11FrameLoader20activeDocumentLoaderEv(loader.Data()) == (state == 0 ? &provisional : &current));
    }
    Require(_ZN7WebCore17FrameLoaderClient11allowScriptEb(nullptr, true));
    Require(!_ZN7WebCore17FrameLoaderClient11allowScriptEb(nullptr, false));
}

void CheckStateMachine() {
    GuestObject<8> machine;
    for (std::uint32_t state = 0; state <= 5; ++state) {
        machine.Put(0, state);
        Require(_ZNK7WebCore23FrameLoaderStateMachine28creatingInitialEmptyDocumentEv(machine.Data()) == (state == 0));
        Require(_ZNK7WebCore23FrameLoaderStateMachine23committingFirstRealLoadEv(machine.Data()) == (state == 1));
        Require(_ZNK7WebCore23FrameLoaderStateMachine32isDisplayingInitialEmptyDocumentEv(machine.Data()) == (state == 1 || state == 2));
        Require(_ZNK7WebCore23FrameLoaderStateMachine15firstLayoutDoneEv(machine.Data()) == (state == 4));
    }
    RequireInvalidArgument([] { _ZNK7WebCore23FrameLoaderStateMachine15firstLayoutDoneEv(nullptr); });
}

void CheckFrameView() {
    GuestObject<432> view;
    view.Put<bool>(417, true);
    Require(!_ZNK7WebCore9FrameView14didFirstLayoutEv(view.Data()));
    view.Put<bool>(417, false);
    Require(_ZNK7WebCore9FrameView14didFirstLayoutEv(view.Data()));
}

void CheckFrontendHost() {
    int client = 0, page = 0;
    for (const auto construct : {_ZN7WebCore21InspectorFrontendHostC1EPNS_23InspectorFrontendClientEPNS_4PageE,
             _ZN7WebCore21InspectorFrontendHostC2EPNS_23InspectorFrontendClientEPNS_4PageE}) {
        GuestObject<48> host;
        construct(host.Data(), &client, &page);
        Require(host.Get<std::uint32_t>(0) == 1 && host.Get<void*>(8) == &client && host.Get<void*>(16) == &page);
        Require(host.bytes[24] == Untouched);
        auto before = host;
        _ZN7WebCore21InspectorFrontendHost16disconnectClientEv(host.Data());
        Require(host.Get<void*>(8) == nullptr && host.Get<void*>(16) == nullptr && OnlyChanged(before, host, 8, 16));
    }
}

void CheckScrollingCoordinator() {
    GuestObject<32> coordinator;
    auto before = coordinator;
    _ZN7WebCore20ScrollingCoordinator13pageDestroyedEv(coordinator.Data());
    Require(coordinator.Get<void*>(16) == nullptr && OnlyChanged(before, coordinator, 16, 8));
}

}

int main() {
    CheckFrameLoader();
    CheckStateMachine();
    CheckFrameView();
    CheckFrontendHost();
    CheckScrollingCoordinator();
}
