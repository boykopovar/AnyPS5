#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/libkernel.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define Require(condition) RequireAt((condition), __LINE__)

namespace {

constexpr int Peek = 0x2;
constexpr int WaitAll = 0x40;
constexpr int DontWait = 0x80;
constexpr int WouldBlock = 35;
constexpr short Readable = 1;
constexpr char Message[] = "headerbody";
constexpr std::size_t HeaderBytes = 6;
constexpr std::size_t MessageBytes = sizeof(Message) - 1;

const char* g_case = "";

void RequireAt(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "%s: failed at line %d, errno %d\n", g_case, line, *__error_nid_postfix());
    std::fflush(stderr);
    std::_Exit(1);
}

struct Stream {
    int reader;
    int writer;
};

Stream Connect() {
    std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    const int listener = socket_nid_postfix(2, 1, 0);
    Require(listener >= 0 && bind_nid_postfix(listener, address.data(), address.size()) == 0);
    Require(getsockname_nid_postfix(listener, address.data(), &size) == 0 && listen_nid_postfix(listener, 1) == 0);
    const int reader = socket_nid_postfix(2, 1, 0);
    Require(reader >= 0 && connect_nid_postfix(reader, address.data(), address.size()) == 0);
    const int writer = accept_nid_postfix(listener, nullptr, nullptr);
    Require(writer >= 0 && close_nid_postfix(listener) == 0);
    return {reader, writer};
}

Stream Pair() {
    std::array<int, 2> ends{};
    Require(socketpair_nid_postfix(1, 1, 0, ends.data()) == 0);
    return {ends[0], ends[1]};
}

std::int64_t Receive(int call, int descriptor, char* buffer, std::size_t size, int flags) {
    if (call == 0) return recv_nid_postfix(descriptor, buffer, size, flags);
    if (call == 1) return recvfrom_nid_postfix(descriptor, buffer, size, flags, nullptr, nullptr);
    std::array<KernelIovec, 2> parts{{{buffer, 2}, {buffer + 2, size - 2}}};
    GuestMsghdr message{nullptr, 0, parts.data(), static_cast<int>(parts.size()), nullptr, 0, 0};
    return recvmsg_nid_postfix(descriptor, &message, flags);
}

void Check(const char* name, const Stream& stream) {
    g_case = name;
    std::array<char, MessageBytes> received{};
    for (int call = 0; call < 3; ++call) {
        Require(Receive(call, stream.reader, received.data(), HeaderBytes, Peek | WaitAll | DontWait) == -1);
        Require(*__error_nid_postfix() == WouldBlock);
        Require(send_nid_postfix(stream.writer, Message, MessageBytes, 0) == static_cast<std::int64_t>(MessageBytes));
        GuestPollDescriptor entry{stream.reader, Readable, 0};
        Require(poll_nid_postfix(&entry, 1, 5000) == 1);
        for (const int flags : {Peek | WaitAll, Peek | WaitAll | DontWait}) {
            received.fill(0);
            Require(Receive(call, stream.reader, received.data(), HeaderBytes, flags) == static_cast<std::int64_t>(HeaderBytes));
            Require(std::memcmp(received.data(), Message, HeaderBytes) == 0);
        }
        Require(Receive(call, stream.reader, received.data(), MessageBytes, WaitAll) == static_cast<std::int64_t>(MessageBytes));
        Require(std::memcmp(received.data(), Message, MessageBytes) == 0);
    }
    Require(close_nid_postfix(stream.reader) == 0 && close_nid_postfix(stream.writer) == 0);
}

}

int main() {
    Check("TCP", Connect());
    Check("socketpair", Pair());
    return 0;
}
