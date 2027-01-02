#include "SceTypes.hpp"
#include "prx/libSceHttp2/Transport.hpp"
#include "prx/libSceHttp2/include/Http2.hpp"
#include "prx/libSceNet/include/Net.hpp"
#include "prx/libSceSsl/include/Ssl.hpp"
#include "prx/libSceUserService/UserService.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <thread>

#ifdef _WIN32
#include <ws2tcpip.h>
#else
#include <netdb.h>
#endif

namespace {

std::atomic<int> g_lookups{0};
std::atomic<int> g_events{0};

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

int FailLookup(const char*) {
    ++g_lookups;
    return EAI_AGAIN;
}

void APS5_VABI CountEvent(const SceUserServiceEvent*, void*) {
    ++g_events;
}

void LookUpHost() {
    Http2SetLookupHook_nid_no_patch(FailLookup);
    Require(sceNetInit_nid_postfix() == 0, "sceNetInit failed");
    const int ssl = sceSslInit_nid_postfix(8 * 1024 * 1024);
    Require(ssl > 0, "sceSslInit failed");
    const int context = sceHttp2Init(1, ssl, 1024 * 1024, 4);
    Require(context > 0, "sceHttp2Init failed");
    const int settings = sceHttp2CreateTemplate(context, "exit-agent", 3, 0);
    Require(settings > 0, "sceHttp2CreateTemplate failed");
    Require(sceHttp2SetResolveRetry(settings, 0) == 0, "sceHttp2SetResolveRetry failed");
    const int request = sceHttp2CreateRequestWithURL(settings, "GET", "https://127.0.0.1:1/", 0);
    Require(request > 0, "sceHttp2CreateRequestWithURL failed");
    Require(sceHttp2SendRequest(request, nullptr, 0) < 0, "a send whose lookup failed succeeded");
    Require(g_lookups > 0, "the request did not reach the resolver");
}

void ReceiveUserEvent() {
    Require(sceUserServiceInitialize(nullptr) == 0, "sceUserServiceInitialize failed");
    Require(sceUserServiceRegisterEventCallback(CountEvent, nullptr) == 0, "sceUserServiceRegisterEventCallback failed");
    UserServiceSetUserConnected_nid_postfix(1, true);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (g_events == 0) {
        Require(std::chrono::steady_clock::now() < deadline, "the login event was not delivered");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

}

int main(int argc, char** argv) {
    Require(argc == 2, "expected one scenario");
    const std::string_view scenario = argv[1];
    if (scenario == "--http2-lookup") LookUpHost();
    else if (scenario == "--user-event") ReceiveUserEvent();
    else Require(false, "unknown scenario");
    std::puts("Guest exit follows");
    std::fflush(stdout);
    exit_nid_postfix(0);
    return 1;
}
