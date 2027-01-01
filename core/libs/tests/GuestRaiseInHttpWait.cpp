#include "RaiseWhileBlocked.hpp"
#include "prx/libSceHttp/include/Http.hpp"

#include <cstddef>
#include <string_view>

using RaiseWhileBlocked::Require;

static constexpr int Aborted = static_cast<int>(0x80431080);
static constexpr int WaitTime = 60000000;

int main(int argc, char** argv) {
    Require(argc == 2, "usage: unlimited | timeout");
    const std::string_view mode = argv[1];
    Require(mode == "unlimited" || mode == "timeout", "unknown mode");
    const int timeout = mode == "timeout" ? WaitTime : -1;
    const int context = sceHttpInit_nid_postfix(1, 1, 1024 * 1024);
    Require(context > 0, "sceHttpInit failed");
    HttpEpollHandle epoll = nullptr;
    Require(sceHttpCreateEpoll(context, &epoll) == 0, "sceHttpCreateEpoll failed");
    int result = 0;
    RaiseWhileBlocked::Run(
        [&] {
            alignas(std::max_align_t) std::byte event[64]{};
            result = sceHttpWaitRequest(epoll, reinterpret_cast<HttpNBEvent*>(event), 1, timeout);
        },
        [&] { Require(sceHttpAbortWaitRequest(epoll) == 0, "sceHttpAbortWaitRequest failed"); });
    Require(result == Aborted, "the wait lost its abort");
    Require(sceHttpDestroyEpoll(context, epoll) == 0, "sceHttpDestroyEpoll failed");
    Require(sceHttpTerm_nid_postfix(context) == 0, "sceHttpTerm failed");
    return 0;
}
