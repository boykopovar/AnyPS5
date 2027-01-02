#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include "prx/libSceNet/include/Net.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/libkernel.hpp"

#define Require(condition) RequireAt((condition), __LINE__)

static bool g_net = false;
static int g_type = 1;
static int g_option = 0;

static void RequireAt(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "failed at line %d with %s sockets of type %d and option 0x%x, errno %d\n", line,
        g_net ? "libSceNet" : "libkernel", g_type, static_cast<unsigned>(g_option), *__error_nid_postfix());
    std::fflush(stderr);
    std::_Exit(1);
}

static constexpr int SocketLevel = 0xffff;
static constexpr int ReuseAddress = 0x4;
static constexpr int ReusePort = 0x200;
static constexpr int AddressInUse = 48;

using Address = std::array<unsigned char, 16>;

static int Open() {
    const int descriptor = g_net ? sceNetSocket("taken", 2, g_type, 0) : socket_nid_postfix(2, g_type, 0);
    Require(descriptor >= 0);
    return descriptor;
}

static void Close(int descriptor) {
    Require((g_net ? sceNetSocketClose(descriptor) : close_nid_postfix(descriptor)) == 0);
}

static int Bind(int descriptor, const Address& address) {
    return g_net ? sceNetBind_nid_postfix(descriptor, address.data(), address.size()) : bind_nid_postfix(descriptor, address.data(), address.size());
}

static int LastError() {
    return g_net ? *sceNetErrnoLoc() : *__error_nid_postfix();
}

static void CheckTakenPort() {
    const int holder = Open();
    Address address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(Bind(holder, address) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(holder, address.data(), &size) == 0);
    const int second = Open();
    const int enabled = 1;
    if (g_option != 0) {
        Require((g_net ? sceNetSetsockopt(second, SocketLevel, g_option, &enabled, sizeof(enabled))
            : setsockopt_nid_postfix(second, SocketLevel, g_option, &enabled, sizeof(enabled))) == 0);
    }
    Require(Bind(second, address) < 0 && LastError() == AddressInUse);
    address[2] = address[3] = 0;
    Require(Bind(second, address) == 0);
    Close(second);
    Close(holder);
}

int main() {
    Require(sceNetInit_nid_postfix() == 0);
    for (const bool net : {false, true}) {
        for (const int type : {1, 2}) {
            for (const int option : {0, ReuseAddress, ReusePort}) {
                g_net = net;
                g_type = type;
                g_option = option;
                CheckTakenPort();
            }
        }
    }
    return 0;
}
