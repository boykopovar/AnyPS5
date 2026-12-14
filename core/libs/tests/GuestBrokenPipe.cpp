#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <csignal>
#include <cstdint>
#include <cstdlib>

namespace {

constexpr int Unix = 1;
constexpr int Stream = 1;
constexpr int BrokenPipe = 13;
constexpr int PipeError = 32;
constexpr int TryAgain = 35;
constexpr int SocketLevel = 0xffff;
constexpr int NoSigpipe = 0x800;
constexpr int NoSignal = 0x20000;
volatile std::sig_atomic_t brokenPipeSignals = 0;
volatile std::sig_atomic_t sendSignals = 0;

void Require(bool value) {
    if (!value) std::abort();
}

void APS5_VABI CountBrokenPipe(int signal) {
    if (signal == BrokenPipe) brokenPipeSignals = brokenPipeSignals + 1;
}

void APS5_VABI CountSendSignal(int signal) {
    if (signal == BrokenPipe) sendSignals = sendSignals + 1;
    *__error_nid_postfix() = 0;
}

template <typename TWrite>
void ExpectEpipe(TWrite write, int signals) {
    int pair[2] = {-1, -1};
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    Require(close_nid_postfix(pair[1]) == 0);
    *__error_nid_postfix() = 0;
    Require(write(pair[0]) == -1);
    Require(*__error_nid_postfix() == PipeError && sendSignals == signals);
    Require(close_nid_postfix(pair[0]) == 0);
}

void SendFamilyRaisesUnlessSuppressed() {
    char byte = 'x';
    KernelIovec vector{&byte, 1};
    GuestMsghdr message{};
    message.iov = &vector;
    message.iovLength = 1;
    Require(signal_nid_postfix(BrokenPipe, CountSendSignal) == nullptr);
    ExpectEpipe([&](int socket) { return send_nid_postfix(socket, &byte, 1, 0); }, 1);
    ExpectEpipe([&](int socket) { return sendto_nid_postfix(socket, &byte, 1, 0, nullptr, 0); }, 2);
    ExpectEpipe([&](int socket) { return _sendto_nid_postfix(socket, &byte, 1, 0, nullptr, 0); }, 3);
    ExpectEpipe([&](int socket) { return sendmsg_nid_postfix(socket, &message, 0); }, 4);
    ExpectEpipe([&](int socket) { return _sendmsg_nid_postfix(socket, &message, 0); }, 5);
    ExpectEpipe([&](int socket) { return _write_nid_postfix(socket, &byte, 1); }, 6);
    ExpectEpipe([&](int socket) { return writev_nid_postfix(socket, &vector, 1); }, 7);
    ExpectEpipe([&](int socket) { return send_nid_postfix(socket, &byte, 1, NoSignal); }, 7);
    ExpectEpipe([&](int socket) { return sendto_nid_postfix(socket, &byte, 1, NoSignal, nullptr, 0); }, 7);
    ExpectEpipe([&](int socket) { return sendmsg_nid_postfix(socket, &message, NoSignal); }, 7);
    const int on = 1;
    ExpectEpipe([&](int socket) {
        Require(setsockopt_nid_postfix(socket, SocketLevel, NoSigpipe, &on, sizeof(on)) == 0);
        return send_nid_postfix(socket, &byte, 1, 0);
    }, 7);
    ExpectEpipe([&](int socket) {
        Require(setsockopt_nid_postfix(socket, SocketLevel, NoSigpipe, &on, sizeof(on)) == 0);
        return write_nid_postfix(socket, &byte, 1);
    }, 7);
    int pair[2] = {-1, -1};
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    Require(send_nid_postfix(pair[0], &byte, 1, 0) == 1 && sendSignals == 7);
    for (const int descriptor : pair) Require(close_nid_postfix(descriptor) == 0);
    Require(signal_nid_postfix(BrokenPipe, nullptr) == CountSendSignal);
}

int WriteToClosedPeer() {
    int pair[2] = {-1, -1};
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    Require(close_nid_postfix(pair[1]) == 0);
    *__error_nid_postfix() = 0;
    const bool failed = write_nid_postfix(pair[0], "x", 1) == -1;
    const int error = *__error_nid_postfix();
    Require(close_nid_postfix(pair[0]) == 0);
    return failed ? error : 0;
}

}

int main() {
    const auto ignore = reinterpret_cast<GuestHandler>(std::uintptr_t{1});
    Require(signal_nid_postfix(BrokenPipe, ignore) == nullptr);
    Require(WriteToClosedPeer() == PipeError);
    Require(signal_nid_postfix(BrokenPipe, CountBrokenPipe) == ignore);
    Require(WriteToClosedPeer() == PipeError && brokenPipeSignals == 1);
    GuestSignalSet blocked{};
    blocked.bits[0] = 1u << (BrokenPipe - 1);
    Require(_sigprocmask_nid_postfix(1, &blocked, nullptr) == 0);
    Require(WriteToClosedPeer() == PipeError && brokenPipeSignals == 1);
    GuestSignalSet pending{};
    Require(sigpending_nid_postfix(&pending) == 0 && (pending.bits[0] & blocked.bits[0]) != 0);
    Require(_sigprocmask_nid_postfix(2, &blocked, nullptr) == 0 && brokenPipeSignals == 2);
    const KernelTimespec poll{0, 0};
    Require(_sigprocmask_nid_postfix(1, &blocked, nullptr) == 0);
    Require(WriteToClosedPeer() == PipeError);
    Require(sigtimedwait_nid_postfix(&blocked, nullptr, &poll) == BrokenPipe);
    Require(signal_nid_postfix(BrokenPipe, ignore) == CountBrokenPipe);
    Require(WriteToClosedPeer() == PipeError);
    *__error_nid_postfix() = 0;
    Require(sigtimedwait_nid_postfix(&blocked, nullptr, &poll) == -1 && *__error_nid_postfix() == TryAgain);
    Require(_sigprocmask_nid_postfix(2, &blocked, nullptr) == 0 && brokenPipeSignals == 2);
    Require(signal_nid_postfix(BrokenPipe, nullptr) == ignore);
    SendFamilyRaisesUnlessSuppressed();
    return 0;
}
