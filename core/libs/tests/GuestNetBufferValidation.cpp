#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libSceNet/include/Net.hpp"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#else
#include <sys/socket.h>
#endif
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/Socket/include/SocketPoll.hpp"

static void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "check failed at line %u\n", location.line());
        std::abort();
    }
}

int main() {
    Require(sceNetInit_nid_postfix() == 0);
    for (const int family : {2, 28}) {
        for (const int type : {1, 2}) {
            const int socket = sceNetSocket("buffer-validation", family, type, type == 1 ? 6 : 17);
            Require(socket >= 0);
            std::shared_ptr<void> owner;
            std::uintptr_t native = 0;
            Require(KernelFindSocketNative_nid_no_patch(socket, &owner, &native));
            for (const int option : {0x1001, 0x1002}) {
                int value = 0;
                std::uint32_t size = sizeof(value);
                Require(sceNetGetsockopt(socket, 0xffff, option, &value, &size) == 0);
                Require(value == (type == 1 ? (option == 0x1001 ? 32768 : 65536) : (option == 0x1001 ? 9216 : 42080)));
                const int capped = 524289;
                Require(sceNetSetsockopt(socket, 0xffff, option, &capped, sizeof(capped)) == 0);
                size = sizeof(value);
                Require(sceNetGetsockopt(socket, 0xffff, option, &value, &size) == 0 && value == 524288);
                const int reserved = 5592406;
                Require(sceNetSetsockopt(socket, 0xffff, option, &reserved, sizeof(reserved)) == static_cast<int>(0x80410137u));
                Require(*sceNetErrnoLoc() == 55);
                size = sizeof(value);
                Require(sceNetGetsockopt(socket, 0xffff, option, &value, &size) == 0 && value == 524288);
            }
            if (family == 2 && type == 1) {
                const int listenerSend = 16384;
                const int listenerReceive = 24576;
                Require(sceNetSetsockopt(socket, 0xffff, 0x1001, &listenerSend, sizeof(listenerSend)) == 0);
                Require(sceNetSetsockopt(socket, 0xffff, 0x1002, &listenerReceive, sizeof(listenerReceive)) == 0);
                std::uint8_t address[16]{16, 2, 0, 0, 127, 0, 0, 1};
                Require(sceNetBind_nid_postfix(socket, address, sizeof(address)) == 0 && sceNetListen(socket, 1) == 0);
                std::uint32_t addressSize = sizeof(address);
                Require(sceNetGetsockname(socket, address, &addressSize) == 0);
                const int client = sceNetSocket("buffer-client", 2, 1, 6);
                Require(client >= 0 && sceNetConnect(client, address, sizeof(address)) == 0);
                const int accepted = sceNetAccept(socket, nullptr, nullptr);
                Require(accepted >= 0);
                int value = 0;
                std::uint32_t size = sizeof(value);
                Require(sceNetGetsockopt(accepted, 0xffff, 0x1001, &value, &size) == 0 && value == listenerSend);
                size = sizeof(value);
                Require(sceNetGetsockopt(accepted, 0xffff, 0x1002, &value, &size) == 0 && value == listenerReceive);
                Require(sceNetSocketClose(accepted) == 0 && sceNetSocketClose(client) == 0);
            }
            for (const int option : {0x1001, 0x1002}) {
                const auto nativeBuffer = [&] {
                    int value = 0;
#ifdef _WIN32
                    int size = sizeof(value);
#else
                    socklen_t size = sizeof(value);
#endif
                    Require(::getsockopt(native, SOL_SOCKET, option == 0x1001 ? SO_SNDBUF : SO_RCVBUF,
                        reinterpret_cast<char*>(&value), &size) == 0);
                    return value;
                };
                const int initial = 32768;
                Require(sceNetSetsockopt(socket, 0xffff, option, &initial, sizeof(initial)) == 0);
                const int originalNative = nativeBuffer();
                for (const int invalid : {0, -1, -4096, INT_MIN}) {
                    Require(sceNetSetsockopt(socket, 0xffff, option, &invalid, sizeof(invalid)) == static_cast<int>(0x80410116u));
                    Require(*sceNetErrnoLoc() == 22);
                    Require(setsockopt_nid_postfix(socket, 0xffff, option, &invalid, sizeof(invalid)) == -1);
                    Require(*__error_nid_postfix() == 22);
                    int value = 0;
                    std::uint32_t size = sizeof(value);
                    Require(sceNetGetsockopt(socket, 0xffff, option, &value, &size) == 0 && value == initial);
                    Require(nativeBuffer() == originalNative);
                }
                Require(sceNetSetsockopt(socket, 0xffff, option, nullptr, sizeof(initial)) == static_cast<int>(0x80410116u));
                Require(sceNetSetsockopt(socket, 0xffff, option, &initial, 3) == static_cast<int>(0x80410116u));
                const int valid = 8192;
                Require(sceNetSetsockopt(socket, 0xffff, option, &valid, sizeof(valid)) == 0);
                int value = 0;
                std::uint32_t size = sizeof(value);
                Require(sceNetGetsockopt(socket, 0xffff, option, &value, &size) == 0 && value == valid);
            }
            Require(sceNetSocketClose(socket) == 0);
        }
    }
    const int zero = 0;
    Require(sceNetSetsockopt(-1, 0xffff, 0x1001, &zero, sizeof(zero)) == static_cast<int>(0x80410109u));
    Require(*sceNetErrnoLoc() == 9);
}
