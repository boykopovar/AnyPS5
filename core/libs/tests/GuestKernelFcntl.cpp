#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>
#include <cstdio>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include "prx/libc/include/WindowsDescriptor.hpp"
#else
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#ifdef __linux__
#include <sys/epoll.h>
#include <sys/eventfd.h>
#endif

static void Require(bool value) { if (!value) std::abort(); }
static constexpr int DuplicateCommand = 0;
static constexpr int GetDescriptorFlags = 1;
static constexpr int SetDescriptorFlags = 2;
static constexpr int GetFlags = 3;
static constexpr int SetFlags = 4;
static constexpr int OldGetLock = 7;
static constexpr int OldSetLock = 8;
static constexpr int OldSetLockWait = 9;
static constexpr int Duplicate2Command = 10;
static constexpr int GetLock = 11;
static constexpr int SetLock = 12;
static constexpr int SetLockWait = 13;
static constexpr int ReadAhead = 15;
static constexpr int DarwinReadAhead = 16;
static constexpr int DuplicateCloseOnExec = 17;
static constexpr int Duplicate2CloseOnExec = 18;
static constexpr int ReadOnly = 0;
static constexpr int WriteOnly = 1;
static constexpr int ReadWrite = 2;
static constexpr int NonBlocking = 4;
static constexpr int CreateFlag = 0x200;
static constexpr int ExclusiveFlag = 0x800;
static constexpr int Append = 8;
static constexpr int AsyncFlag = 0x40;
static constexpr int ReadAheadFlag = 0x200;
static constexpr int CreateReadWrite = 0x202;
static constexpr int CreateWriteAppend = 0x209;
static constexpr int OpenDirectory = 0x20000;
static constexpr std::int16_t ReadLock = 1;
static constexpr std::int16_t Unlock = 2;
static constexpr std::int16_t WriteLock = 3;
static constexpr std::int16_t FromStart = 0;
static constexpr std::int16_t FromCurrent = 1;
static constexpr std::int16_t FromEnd = 2;
static constexpr int GuestEbadf = 9;
static constexpr int GuestEfault = 14;
static constexpr int GuestEinval = 22;
static constexpr int GuestEnotty = 25;
static constexpr int GuestEagain = 35;
static constexpr int GuestEopnotsupp = 45;
static constexpr int GuestEaddrnotavail = 49;
static constexpr int GuestEoverflow = 84;
static constexpr std::uint64_t NonblockingRequest = 0x8004667e;
static constexpr std::uint64_t ReadableRequest = 0x4004667f;
static constexpr std::uint64_t WindowSizeRequest = 0x40087468;
static constexpr std::uint64_t AsyncRequest = 0x8004667d;
static constexpr std::uint64_t DeviceTypeRequest = 0x4004667a;
static constexpr std::uint64_t CloseOnExecRequest = 0x20006601;
static constexpr std::uint64_t KeepOnExecRequest = 0x20006602;
static constexpr std::uint64_t MalformedRequests[] = {0, 123, 0x5401, 0x5413, 0x40007468, 0x20087468, 0x00087468};
static constexpr std::uint64_t IntegerArgumentRequest = 0x20047801;
static constexpr std::uint64_t EmptyInputRequest = 0x8000667f;
static constexpr std::uint64_t InterfaceFlagsRequest = 0xc0206911;
static constexpr std::uint64_t SocketStateRequests[] = {0x40047307, 0x80047308, 0x40047309};
static constexpr std::uint64_t AtMarkRequest = 0x40047307;
static constexpr std::uint64_t SocketOwnerRequests[] = {0x80047308, 0x40047309};
static constexpr std::uint64_t Internet6ControlRequests[] = {0xc050756a, 0xc028756b, 0x8048756c, 0x8048756d};
static constexpr int SceEbadf = static_cast<int>(0x80020009u);
static constexpr int SceEinval = static_cast<int>(0x80020016u);
static constexpr int SceEnotsup = static_cast<int>(0x8002002du);
static constexpr int SceEnotty = static_cast<int>(0x80020019u);

struct GuestLock {
    std::int64_t start;
    std::int64_t length;
    std::int32_t pid;
    std::int16_t type;
    std::int16_t whence;
    std::int32_t system;
};

static void RequireFailure(int result, int error) {
    Require(result == -1);
    Require(*__error_nid_postfix() == error);
}

template <typename TCall> static bool ThrowsWith(TCall call, const std::string& prefix) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string(error.what()).rfind(prefix, 0) == 0;
    }
    return false;
}

static void RequireMalformedRequestsFail(int descriptor) {
    char buffer[16] = {};
    for (const std::uint64_t request : MalformedRequests) {
        RequireFailure(ioctl_nid_postfix(descriptor, request, buffer), GuestEnotty);
        RequireFailure(ioctl_nid_postfix(descriptor, request, nullptr), GuestEnotty);
    }
}

static void SharedMemoryIsNotAFileForLocksAndFlags() {
    const int shared = shm_open_nid_postfix(reinterpret_cast<const char*>(1), ReadWrite, 0600);
    Require(shared >= 0);
    for (const int command : {OldGetLock, OldSetLock, OldSetLockWait, GetLock, SetLock, SetLockWait}) {
        for (const std::int16_t type : {ReadLock, WriteLock, Unlock}) {
            GuestLock lock{0, 0, 0, type, FromStart, 0};
            RequireFailure(fcntl_nid_postfix(shared, command, &lock), GuestEbadf);
            Require(lock.type == type);
        }
        RequireFailure(fcntl_nid_postfix(shared, command, nullptr), GuestEfault);
    }
    for (const int amount : {0, 1, -1}) {
        RequireFailure(fcntl_nid_postfix(shared, ReadAhead, amount), GuestEbadf);
        RequireFailure(fcntl_nid_postfix(shared, DarwinReadAhead, amount), GuestEbadf);
    }
    Require(fcntl_nid_postfix(shared, GetFlags) == ReadWrite);
    for (const int flag : {NonBlocking, Append, AsyncFlag, 0}) {
        RequireFailure(fcntl_nid_postfix(shared, SetFlags, flag), GuestEnotty);
        Require(fcntl_nid_postfix(shared, GetFlags) == (ReadWrite | flag));
    }
    constexpr int GetOwnerCommand = 5;
    constexpr int SetOwnerCommand = 6;
    RequireFailure(fcntl_nid_postfix(shared, GetOwnerCommand), GuestEnotty);
    RequireFailure(fcntl_nid_postfix(shared, SetOwnerCommand, 0), GuestEnotty);
    RequireFailure(fcntl_nid_postfix(shared, 99), GuestEinval);
    Require(fcntl_nid_postfix(shared, GetDescriptorFlags) == 1);
    Require(fcntl_nid_postfix(shared, SetDescriptorFlags, 1) == 0 && fcntl_nid_postfix(shared, GetDescriptorFlags) == 1);
    Require(close_nid_postfix(shared) == 0);
}

static void SocketsKeepTheirPath() {
    const int socket = socket_nid_postfix(2, 2, 0);
    Require(socket >= 0);
    Require(sceKernelFcntl(socket, GetFlags) == ReadWrite);
    Require(sceKernelFcntl(socket, SetFlags, ReadWrite | NonBlocking) == 0);
    Require(sceKernelFcntl(socket, GetFlags) == (ReadWrite | NonBlocking));
    Require(sceKernelFcntl(socket, SetFlags, 0) == 0);
    Require(sceKernelFcntl(socket, GetFlags) == ReadWrite);
    GuestLock lock{};
    Require(sceKernelFcntl(socket, GetLock, &lock) == SceEbadf);
    Require(sceKernelFcntl(socket, GetDescriptorFlags) == 0);
    Require(sceKernelFcntl(socket, SetDescriptorFlags, 1) == 0);
    Require(sceKernelFcntl(socket, GetDescriptorFlags) == 1);
    const int duplicate = sceKernelFcntl(socket, DuplicateCommand, 20);
    Require(duplicate >= 20);
    Require(sceKernelFcntl(duplicate, GetDescriptorFlags) == 0);
    Require(sceKernelFcntl(socket, GetDescriptorFlags) == 1);
    Require(sceKernelFcntl(socket, SetFlags, ReadWrite | NonBlocking) == 0);
    Require(sceKernelFcntl(duplicate, GetFlags) == (ReadWrite | NonBlocking));
    Require(sceKernelFcntl(duplicate, SetFlags, 0) == 0);
    Require(sceKernelFcntl(socket, GetFlags) == ReadWrite);
    Require(sceKernelFcntl(socket, DuplicateCloseOnExec, duplicate + 1) == SceEnotsup);
    RequireFailure(fcntl_nid_postfix(socket, DuplicateCloseOnExec, duplicate + 1), GuestEopnotsupp);
    const int closing = sceKernelFcntl(socket, DuplicateCommand, duplicate + 1);
    Require(closing >= duplicate + 1);
    Require(sceKernelFcntl(closing, SetDescriptorFlags, 1) == 0);
    Require(sceKernelFcntl(closing, GetDescriptorFlags) == 1);
    Require(sceKernelFcntl(socket, SetDescriptorFlags, 0) == 0);
    Require(sceKernelFcntl(socket, GetDescriptorFlags) == 0);
    Require(fcntl_nid_postfix(socket, Duplicate2Command, closing) == closing);
    Require(sceKernelFcntl(closing, GetDescriptorFlags) == 0);
    for (const int target : {closing, socket, -1, -2}) {
        const int copy = sceKernelFcntl(socket, Duplicate2CloseOnExec, target);
        Require(copy >= 0 && copy != target && copy != socket && copy != closing);
        Require(sceKernelFcntl(copy, GetDescriptorFlags) == 0 && sceKernelFcntl(copy, GetFlags) == ReadWrite);
        Require(close_nid_postfix(copy) == 0);
        const int posix = fcntl_nid_postfix(socket, Duplicate2CloseOnExec, target);
        Require(posix >= 0 && posix != target && posix != socket && close_nid_postfix(posix) == 0);
    }
    Require(sceKernelFcntl(closing, GetDescriptorFlags) == 0);
    Require(sceKernelFcntl(socket, GetDescriptorFlags) == 0);
    Require(sceKernelFcntl(socket, SetDescriptorFlags, 1) == 0);
    Require(sceKernelFcntl(socket, Duplicate2Command, socket) == socket);
    Require(sceKernelFcntl(socket, GetDescriptorFlags) == 1);
    Require(sceKernelFcntl(socket, SetDescriptorFlags, 0) == 0);
    int pipe[2] = {-1, -1};
    Require(pipe_nid_postfix(pipe) == 0);
    Require(fcntl_nid_postfix(pipe[0], SetDescriptorFlags, 1) == 0);
    Require(fcntl_nid_postfix(socket, Duplicate2Command, pipe[0]) == pipe[0]);
    Require(sceKernelFcntl(pipe[0], GetFlags) == ReadWrite);
    Require(sceKernelFcntl(pipe[0], GetDescriptorFlags) == 0);
    const int pipeCopy = sceKernelFcntl(socket, Duplicate2CloseOnExec, pipe[1]);
    Require(pipeCopy >= 0 && pipeCopy != pipe[1] && sceKernelFcntl(pipeCopy, GetDescriptorFlags) == 0 && close_nid_postfix(pipeCopy) == 0);
    Require(sceKernelFcntl(pipe[1], GetDescriptorFlags) == 0);
    for (const int end : pipe) {
        const int copy = fcntl_nid_postfix(end, Duplicate2CloseOnExec, 300);
        Require(copy >= 0 && copy != end && copy != 300 && fcntl_nid_postfix(copy, GetDescriptorFlags) == 0 && close_nid_postfix(copy) == 0);
    }
    for (const int end : pipe) RequireFailure(fcntl_nid_postfix(end, DuplicateCloseOnExec, 0), GuestEopnotsupp);
    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0);
    const int shared = shm_open_nid_postfix(reinterpret_cast<const char*>(1), ReadWrite, 0600);
    Require(shared >= 0);
    RequireFailure(fcntl_nid_postfix(shared, DuplicateCloseOnExec, 0), GuestEopnotsupp);
    Require(close_nid_postfix(shared) == 0);
    const int random = sceKernelOpen("/dev/urandom", ReadOnly, 0);
    Require(random >= 0);
    Require(fcntl_nid_postfix(socket, Duplicate2Command, random) == random);
    Require(sceKernelFcntl(random, GetFlags) == ReadWrite);
    Require(close_nid_postfix(random) == 0);
    const int file = sceKernelOpen("kernel_fcntl_socket_dup2.bin", CreateReadWrite, 0644);
    Require(file == random);
    char byte = 0;
    Require(sceKernelRead(file, &byte, 1) == 0);
    const int fileCopy = sceKernelFcntl(file, Duplicate2CloseOnExec, 300);
    Require(fileCopy >= 0 && fileCopy != file && fileCopy != 300);
    Require(sceKernelFcntl(fileCopy, GetDescriptorFlags) == 0 && sceKernelFcntl(fileCopy, GetFlags) == ReadWrite);
    Require(sceKernelLseek(file, 1, 0) == 1 && sceKernelLseek(fileCopy, 0, 1) == 1);
    Require(close_nid_postfix(fileCopy) == 0);
    RequireFailure(fcntl_nid_postfix(-1, Duplicate2CloseOnExec, 300), GuestEbadf);
    RequireFailure(fcntl_nid_postfix(9999, Duplicate2CloseOnExec, 300), GuestEbadf);
    Require(sceKernelFcntl(9999, Duplicate2CloseOnExec, 300) == SceEbadf);
    Require(close_nid_postfix(file) == 0);
    std::remove("kernel_fcntl_socket_dup2.bin");
    RequireFailure(fcntl_nid_postfix(socket, DuplicateCommand, -1), GuestEinval);
    RequireFailure(fcntl_nid_postfix(socket, DuplicateCloseOnExec, -1), GuestEopnotsupp);
    RequireFailure(fcntl_nid_postfix(socket, Duplicate2Command, -1), GuestEbadf);
    Require(sceKernelFcntl(socket, DuplicateCommand, -1) == SceEinval);
    Require(sceKernelFcntl(socket, DuplicateCloseOnExec, -1) == SceEnotsup);
    Require(sceKernelFcntl(socket, Duplicate2Command, -1) == SceEbadf);
    Require(sceKernelFcntl(socket, SetFlags, 0x8000 | AsyncFlag) == 0);
    Require(sceKernelFcntl(socket, GetFlags) == (ReadWrite | AsyncFlag));
    Require(sceKernelFcntl(socket, SetFlags, 0) == 0);
    Require(sceKernelFcntl(socket, GetFlags) == ReadWrite);
    Require(sceKernelFcntl(socket, SetFlags, 0x100 | AsyncFlag) == SceEnotsup);
    Require(sceKernelFcntl(socket, GetFlags) == ReadWrite);
    Require(sceKernelFcntl(socket, 5) == SceEinval);
    Require(sceKernelFcntl(socket + 4096, GetFlags) == SceEbadf);
    GuestLock socketLock{0, 0, 0, WriteLock, FromStart, 0};
    RequireFailure(fcntl_nid_postfix(socket, SetLock, &socketLock), GuestEbadf);
    RequireFailure(fcntl_nid_postfix(socket, GetLock, &socketLock), GuestEbadf);
    RequireFailure(fcntl_nid_postfix(socket, SetLockWait, &socketLock), GuestEbadf);
    Require(sceKernelFcntl(socket, SetLock, &socketLock) == SceEbadf);
    Require(sceKernelFcntl(socket, GetLock, &socketLock) == SceEbadf);
    Require(sceKernelFcntl(socket, SetLockWait, &socketLock) == SceEbadf);
    RequireFailure(fcntl_nid_postfix(socket, ReadAhead, 1), GuestEbadf);
    RequireFailure(fcntl_nid_postfix(socket, DarwinReadAhead, 1), GuestEbadf);
    Require(sceKernelFcntl(socket, ReadAhead, 1) == SceEbadf);
    Require(sceKernelFcntl(socket, DarwinReadAhead, 1) == SceEbadf);
    int queued = -1;
    Require(ioctl_nid_postfix(socket, ReadableRequest, &queued) == 0 && queued == 0);
    Require(ioctl_nid_postfix(socket, CloseOnExecRequest, nullptr) == 0 && fcntl_nid_postfix(socket, GetDescriptorFlags) == 1);
    Require(ioctl_nid_postfix(socket, CloseOnExecRequest, &queued) == 0 && fcntl_nid_postfix(socket, GetDescriptorFlags) == 1);
    Require(ioctl_nid_postfix(socket, KeepOnExecRequest, nullptr) == 0 && fcntl_nid_postfix(socket, GetDescriptorFlags) == 0);
    Require(ioctl_nid_postfix(socket, KeepOnExecRequest, &queued) == 0 && fcntl_nid_postfix(socket, GetDescriptorFlags) == 0);
    RequireMalformedRequestsFail(socket);
    RequireFailure(ioctl_nid_postfix(socket, IntegerArgumentRequest, nullptr), GuestEaddrnotavail);
    RequireFailure(ioctl_nid_postfix(socket, EmptyInputRequest, nullptr), GuestEnotty);
    char windowSize[8] = {};
    RequireFailure(ioctl_nid_postfix(socket, WindowSizeRequest, windowSize), GuestEaddrnotavail);
    RequireFailure(ioctl_nid_postfix(socket, NonblockingRequest, nullptr), GuestEfault);
    RequireFailure(ioctl_nid_postfix(socket, NonblockingRequest, reinterpret_cast<void*>(std::uintptr_t{0x10})), GuestEfault);
    RequireFailure(ioctl_nid_postfix(socket, ReadableRequest, nullptr), GuestEfault);
    RequireFailure(ioctl_nid_postfix(socket, ReadableRequest, reinterpret_cast<void*>(std::uintptr_t{0x10})), GuestEfault);
    RequireFailure(_ioctl_nid_postfix(socket, NonblockingRequest, nullptr), GuestEfault);
    RequireFailure(_ioctl_nid_postfix(socket, NonblockingRequest, reinterpret_cast<void*>(std::uintptr_t{0x10})), GuestEfault);
    RequireFailure(_ioctl_nid_postfix(socket, ReadableRequest, nullptr), GuestEfault);
    RequireFailure(_ioctl_nid_postfix(socket, ReadableRequest, reinterpret_cast<void*>(std::uintptr_t{0x10})), GuestEfault);
    for (const int descriptor : {closing, duplicate, socket}) Require(close_nid_postfix(descriptor) == 0);
    Require(sceKernelFcntl(socket, GetFlags) == SceEbadf);
    Require(sceKernelFcntl(-1, GetFlags) == SceEbadf);
    Require(sceKernelFcntl(12345, GetFlags) == SceEbadf);
    const int named = __sys_socketex_nid_postfix("probe", 2, 1, 0);
    Require(named >= 0 && sceKernelFcntl(named, GetFlags) == ReadWrite && close_nid_postfix(named) == 0);
}

template <std::size_t TCount> static void RequireRequestsFail(int descriptor, const std::uint64_t (&requests)[TCount], int error) {
    for (const std::uint64_t request : requests) {
        unsigned char argument[80] = {};
        RequireFailure(ioctl_nid_postfix(descriptor, request, argument), error);
    }
}

static void RequireProtocolRequestsUnsupported(int descriptor) {
    char windowSize[8] = {};
    RequireFailure(ioctl_nid_postfix(descriptor, WindowSizeRequest, windowSize), GuestEopnotsupp);
    RequireFailure(ioctl_nid_postfix(descriptor, IntegerArgumentRequest, nullptr), GuestEopnotsupp);
}

static void LocalAndInternet6SocketsLeaveProtocolRequestsUnsupported() {
    int pair[2] = {-1, -1};
    Require(socketpair_nid_postfix(1, 1, 0, pair) == 0);
    RequireProtocolRequestsUnsupported(pair[0]);
    RequireRequestsFail(pair[0], SocketStateRequests, GuestEnotty);
    RequireRequestsFail(pair[0], Internet6ControlRequests, GuestEopnotsupp);
    unsigned char attributes[44] = {};
    RequireFailure(tcgetattr_nid_postfix(pair[0], attributes), GuestEopnotsupp);
    int queued = -1;
    Require(ioctl_nid_postfix(pair[0], ReadableRequest, &queued) == 0 && queued == 0);
    char interfaceRequest[32] = {};
    RequireFailure(ioctl_nid_postfix(pair[0], InterfaceFlagsRequest, interfaceRequest), GuestEnotty);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    const int socket = socket_nid_postfix(28, 2, 0);
    Require(socket >= 0);
    RequireProtocolRequestsUnsupported(socket);
    RequireRequestsFail(socket, SocketOwnerRequests, GuestEaddrnotavail);
    RequireRequestsFail(socket, Internet6ControlRequests, GuestEaddrnotavail);
    Require(close_nid_postfix(socket) == 0);
}

static void InternetSocketsAnswerAtMarkLikeSockatmark() {
    for (const int family : {2, 28}) {
        const int datagram = socket_nid_postfix(family, 2, 0);
        Require(datagram >= 0);
        int mark = -1;
        Require(ioctl_nid_postfix(datagram, AtMarkRequest, &mark) == 0 && mark == 0);
        mark = -1;
        Require(_ioctl_nid_postfix(datagram, AtMarkRequest, &mark) == 0 && mark == 0);
        RequireFailure(ioctl_nid_postfix(datagram, AtMarkRequest, nullptr), GuestEfault);
        RequireRequestsFail(datagram, SocketOwnerRequests, GuestEaddrnotavail);
        const int stream = socket_nid_postfix(family, 1, 0);
        Require(stream >= 0);
        Require(sockatmark_nid_postfix(stream) == 0);
        mark = -1;
        Require(ioctl_nid_postfix(stream, AtMarkRequest, &mark) == 0 && mark == 0);
        RequireRequestsFail(stream, SocketOwnerRequests, GuestEaddrnotavail);
        Require(close_nid_postfix(datagram) == 0 && close_nid_postfix(stream) == 0);
    }
}

static void FileFlagsRoundTrip() {
    std::remove("kernel_fcntl_probe.bin");
    const int file = sceKernelOpen("kernel_fcntl_probe.bin", CreateReadWrite, 0644);
    Require(file >= 0);
    Require(sceKernelFcntl(file, GetFlags) == ReadWrite);
    Require(fcntl_nid_postfix(file, SetFlags, ReadWrite | NonBlocking | 0x8000) == 0);
    Require(fcntl_nid_postfix(file, GetFlags) == (ReadWrite | NonBlocking));
    Require(fcntl_nid_postfix(file, SetFlags, 0) == 0);
    Require(fcntl_nid_postfix(file, GetFlags) == ReadWrite);
    Require(fcntl_nid_postfix(file, GetDescriptorFlags) == 0);
    Require(fcntl_nid_postfix(file, SetDescriptorFlags, 1) == 0);
    Require(fcntl_nid_postfix(file, GetDescriptorFlags) == 1);
    Require(sceKernelFcntl(file, SetDescriptorFlags, 0) == 0);
    Require(sceKernelFcntl(file, GetDescriptorFlags) == 0);
    Require(ioctl_nid_postfix(file, CloseOnExecRequest, nullptr) == 0);
    Require(fcntl_nid_postfix(file, GetDescriptorFlags) == 1);
    Require(ioctl_nid_postfix(file, KeepOnExecRequest, nullptr) == 0);
    Require(fcntl_nid_postfix(file, GetDescriptorFlags) == 0);
    Require(fcntl_nid_postfix(file, DarwinReadAhead, 1) == 0);
    Require(fcntl_nid_postfix(file, GetFlags) == (ReadWrite | ReadAheadFlag));
    Require(fcntl_nid_postfix(file, ReadAhead, -1) == 0);
    Require(fcntl_nid_postfix(file, GetFlags) == ReadWrite);
    Require(sceKernelFcntl(file, ReadAhead, 4096) == 0);
    Require(fcntl_nid_postfix(file, GetFlags) == (ReadWrite | ReadAheadFlag));
    Require(sceKernelFcntl(file, ReadAhead, -1) == 0);
    Require(sceKernelFcntl(file, GetFlags) == ReadWrite);
    Require(fcntl_nid_postfix(file, DarwinReadAhead, 1) == 0);

    const int duplicate = fcntl_nid_postfix(file, DuplicateCommand, 20);
    Require(duplicate >= 20);
    Require(fcntl_nid_postfix(duplicate, GetDescriptorFlags) == 0);
    Require(fcntl_nid_postfix(file, SetFlags, NonBlocking) == 0);
    Require(fcntl_nid_postfix(duplicate, GetFlags) == (ReadWrite | NonBlocking));
    for (const int minimum : {0, duplicate, 200, -1}) {
        RequireFailure(fcntl_nid_postfix(file, DuplicateCloseOnExec, minimum), GuestEopnotsupp);
        Require(sceKernelFcntl(file, DuplicateCloseOnExec, minimum) == SceEnotsup);
    }
    RequireFailure(fcntl_nid_postfix(-1, DuplicateCloseOnExec, 0), GuestEbadf);
    RequireFailure(fcntl_nid_postfix(9999, DuplicateCloseOnExec, 0), GuestEbadf);
    Require(sceKernelFcntl(-1, DuplicateCloseOnExec, 0) == SceEbadf);
    Require(fcntl_nid_postfix(file, GetDescriptorFlags) == 0);

    Require(write_nid_postfix(file, "abcde", 5) == 5);
    Require(sceKernelLseek(file, 2, 0) == 2);
    int readable = -1;
    Require(ioctl_nid_postfix(file, ReadableRequest, &readable) == 0 && readable == 3);
    char size[8] = {};
    RequireFailure(ioctl_nid_postfix(file, WindowSizeRequest, size), GuestEnotty);
    RequireFailure(ioctl_nid_postfix(file, EmptyInputRequest, nullptr), GuestEnotty);
    RequireFailure(ioctl_nid_postfix(file, EmptyInputRequest, size), GuestEnotty);
    RequireMalformedRequestsFail(file);
    RequireFailure(ioctl_nid_postfix(file, NonblockingRequest, nullptr), GuestEfault);
    RequireFailure(ioctl_nid_postfix(file, NonblockingRequest, reinterpret_cast<void*>(std::uintptr_t{0x10})), GuestEfault);
    RequireFailure(ioctl_nid_postfix(file, ReadableRequest, nullptr), GuestEfault);
    RequireFailure(ioctl_nid_postfix(file, ReadableRequest, reinterpret_cast<void*>(std::uintptr_t{0x10})), GuestEfault);
    Require(ThrowsWith([file] { int type = 0; ioctl_nid_postfix(file, DeviceTypeRequest, &type); }, "ioctl: request 0x4004667A on a file is not implemented"));

    RequireFailure(fcntl_nid_postfix(file, DuplicateCommand, -1), GuestEinval);
    Require(sceKernelFcntl(file, DuplicateCommand, -1) == SceEinval);
    RequireFailure(fcntl_nid_postfix(file, 99), GuestEinval);
    RequireFailure(fcntl_nid_postfix(file, GetLock, nullptr), GuestEfault);
    RequireFailure(fcntl_nid_postfix(file, GetLock, reinterpret_cast<void*>(std::uintptr_t{0x10})), GuestEfault);
    RequireFailure(fcntl_nid_postfix(file, SetLock, reinterpret_cast<void*>(std::uintptr_t{0x10})), GuestEfault);
    RequireFailure(fcntl_nid_postfix(file, SetLockWait, reinterpret_cast<void*>(std::uintptr_t{0x10})), GuestEfault);
    RequireFailure(fcntl_nid_postfix(file, OldGetLock, reinterpret_cast<void*>(std::uintptr_t{0x10})), GuestEfault);
    RequireFailure(fcntl_nid_postfix(file, OldSetLock, reinterpret_cast<void*>(std::uintptr_t{0x10})), GuestEfault);
    RequireFailure(fcntl_nid_postfix(file, OldSetLockWait, reinterpret_cast<void*>(std::uintptr_t{0x10})), GuestEfault);
    RequireFailure(fcntl_nid_postfix(-1, SetLock, reinterpret_cast<void*>(std::uintptr_t{0x10})), GuestEfault);
    GuestLock lock{0, 0, 0, 3, 0, 0};
    Require(fcntl_nid_postfix(file, SetLock, &lock) == 0);
    GuestLock probe{0, 0, 0, 1, 0, 0};
    Require(fcntl_nid_postfix(file, GetLock, &probe) == 0 && probe.type == 2);
    static GuestLock imageProbe{0, 0, 0, 1, 0, 0};
    Require(_fcntl_nid_postfix(file, GetLock, &imageProbe) == 0 && imageProbe.type == 2);
    Require(_fcntl_nid_postfix(file, SetDescriptorFlags, 1) == 0 && _fcntl_nid_postfix(file, GetDescriptorFlags) == 1);
    Require(_fcntl_nid_postfix(file, SetDescriptorFlags, 0) == 0);
    Require(fcntl_nid_postfix(file, SetDescriptorFlags, 1) == 0 && fcntl_nid_postfix(file, GetDescriptorFlags) == 1);
    Require(fcntl_nid_postfix(file, SetDescriptorFlags, 0) == 0 && fcntl_nid_postfix(file, GetDescriptorFlags) == 0);
    Require(fcntl_nid_postfix(file, GetFlags) >= 0);
    lock.type = 2;
    Require(fcntl_nid_postfix(file, SetLock, &lock) == 0);
    lock.type = 7;
    RequireFailure(fcntl_nid_postfix(file, SetLock, &lock), GuestEinval);

    for (const int descriptor : {duplicate, file}) Require(close_nid_postfix(descriptor) == 0);
    RequireFailure(fcntl_nid_postfix(file, GetDescriptorFlags), GuestEbadf);
    RequireFailure(fcntl_nid_postfix(file, DuplicateCommand, 0), GuestEbadf);
    RequireFailure(ioctl_nid_postfix(file, ReadableRequest, &readable), GuestEbadf);
    RequireMalformedRequestsFail(file);
    RequireMalformedRequestsFail(-1);
    Require(sceKernelFcntl(file, GetFlags) == SceEbadf);

    const int appending = sceKernelOpen("kernel_fcntl_probe.bin", CreateWriteAppend, 0644);
    Require(appending >= 0);
    Require(fcntl_nid_postfix(appending, GetFlags) == (WriteOnly | Append));
    Require(fcntl_nid_postfix(appending, SetFlags, Append | NonBlocking) == 0);
    Require(fcntl_nid_postfix(appending, GetFlags) == (WriteOnly | Append | NonBlocking));
    Require(write_nid_postfix(appending, "ab", 2) == 2);
    Require(fcntl_nid_postfix(appending, SetFlags, 0) == 0);
    Require(fcntl_nid_postfix(appending, GetFlags) == WriteOnly);
    Require(sceKernelLseek(appending, 0, FromStart) == 0);
    Require(write_nid_postfix(appending, "X", 1) == 1);
    const int sharing = fcntl_nid_postfix(appending, DuplicateCommand, 0);
    Require(sharing >= 0);
    Require(fcntl_nid_postfix(sharing, SetFlags, Append) == 0);
    Require(fcntl_nid_postfix(appending, GetFlags) == (WriteOnly | Append));
    Require(sceKernelLseek(appending, 0, FromStart) == 0);
    Require(write_nid_postfix(appending, "c", 1) == 1);
    Require(fcntl_nid_postfix(sharing, SetFlags, 0) == 0);
    Require(sceKernelLseek(appending, 0, FromStart) == 0);
    Require(write_nid_postfix(appending, "Y", 1) == 1);
    Require(close_nid_postfix(sharing) == 0);
    const int reading = sceKernelOpen("kernel_fcntl_probe.bin", ReadOnly, 0);
    Require(reading >= 0);
    char written[16]{};
    Require(sceKernelRead(reading, written, sizeof(written)) == 8 && std::memcmp(written, "Ybcdeabc", 8) == 0);
    Require(sceKernelClose(reading) == 0);
    Require(fcntl_nid_postfix(appending, SetFlags, Append | 0x80) == 0 && fcntl_nid_postfix(appending, GetFlags) == (WriteOnly | Append | 0x80));
    Require(sceKernelClose(appending) == 0);
    std::remove("kernel_fcntl_probe.bin");
}

static bool NoConflict(int fd, GuestLock request) {
    const GuestLock asked = request;
    if (fcntl_nid_postfix(fd, GetLock, &request) != 0) return false;
    return request.type == Unlock && request.start == asked.start && request.length == asked.length && request.pid == asked.pid && request.whence == asked.whence && request.system == asked.system;
}

static void RecordLocksBelongToTheProcess() {
    const int file = sceKernelOpen("kernel_fcntl_locks.bin", CreateReadWrite, 0644);
    Require(file >= 0);
    Require(write_nid_postfix(file, "0123456789", 10) == 10);

    GuestLock whole{0, 0, 0, WriteLock, FromStart, 0};
    Require(fcntl_nid_postfix(file, SetLock, &whole) == 0);
    Require(NoConflict(file, {4, 2, 0, WriteLock, FromStart, 77}));
    GuestLock middle{2, 3, 0, ReadLock, FromStart, 0};
    Require(fcntl_nid_postfix(file, SetLock, &middle) == 0);
    GuestLock tail{5, 0, 0, Unlock, FromStart, 0};
    Require(fcntl_nid_postfix(file, SetLock, &tail) == 0);
    GuestLock merged{0, 10, 0, WriteLock, FromStart, 0};
    Require(fcntl_nid_postfix(file, SetLockWait, &merged) == 0);
    Require(NoConflict(file, {0, 0, 0, WriteLock, FromStart, 0}));

    const int other = sceKernelOpen("kernel_fcntl_locks.bin", ReadWrite, 0);
    Require(other >= 0);
    GuestLock same{0, 10, 0, WriteLock, FromStart, 0};
    Require(fcntl_nid_postfix(other, SetLock, &same) == 0);
    Require(fcntl_nid_postfix(other, SetLockWait, &same) == 0);
    Require(NoConflict(other, {0, 0, 0, WriteLock, FromStart, 0}));

    int threadSet = -1;
    int threadWait = -1;
    bool threadSeesNoConflict = false;
    std::thread thread([&] {
        GuestLock request{3, 4, 0, WriteLock, FromStart, 0};
        threadSet = fcntl_nid_postfix(other, SetLock, &request);
        threadWait = fcntl_nid_postfix(file, SetLockWait, &request);
        threadSeesNoConflict = NoConflict(file, {0, 0, 0, WriteLock, FromStart, 0});
    });
    thread.join();
    Require(threadSet == 0 && threadWait == 0 && threadSeesNoConflict);

    Require(sceKernelLseek(file, 6, 0) == 6);
    GuestLock current{-2, 0, 0, ReadLock, FromCurrent, 5};
    Require(fcntl_nid_postfix(file, GetLock, &current) == 0);
    Require(current.type == Unlock && current.start == 4 && current.whence == FromCurrent && current.length == 0 && current.system == 5);
    GuestLock end{-3, 0, 0, WriteLock, FromEnd, 0};
    Require(fcntl_nid_postfix(file, SetLock, &end) == 0);
    GuestLock backwards{5, -5, 0, ReadLock, FromStart, 0};
    Require(fcntl_nid_postfix(file, SetLock, &backwards) == 0);

    unsigned char old[32];
    std::memset(old, 0xa5, sizeof(old));
    GuestLock oldLock{0, 1, 0, WriteLock, FromStart, 0};
    std::memcpy(old, &oldLock, 24);
    Require(fcntl_nid_postfix(file, OldSetLock, old) == 0);
    Require(fcntl_nid_postfix(file, OldSetLockWait, old) == 0);
    Require(fcntl_nid_postfix(file, OldGetLock, old) == 0);
    std::memcpy(&oldLock, old, 24);
    Require(oldLock.type == Unlock && oldLock.start == 0 && oldLock.length == 1);
    for (std::size_t index = 24; index < sizeof(old); ++index) Require(old[index] == 0xa5);

    GuestLock badType{0, 0, 0, 0, FromStart, 0};
    RequireFailure(fcntl_nid_postfix(file, SetLock, &badType), GuestEinval);
    badType.type = 4;
    RequireFailure(fcntl_nid_postfix(file, SetLock, &badType), GuestEinval);
    badType.type = 7;
    RequireFailure(fcntl_nid_postfix(file, GetLock, &badType), GuestEinval);
    GuestLock negative{-1, 0, 0, WriteLock, FromStart, 0};
    RequireFailure(fcntl_nid_postfix(file, SetLock, &negative), GuestEinval);
    GuestLock beforeStart{0, -1, 0, WriteLock, FromStart, 0};
    RequireFailure(fcntl_nid_postfix(file, SetLock, &beforeStart), GuestEinval);
    GuestLock pastStart{5, -6, 0, WriteLock, FromStart, 0};
    RequireFailure(fcntl_nid_postfix(file, SetLock, &pastStart), GuestEinval);
    GuestLock unknownWhence{0, 0, 0, WriteLock, 3, 0};
    RequireFailure(fcntl_nid_postfix(file, SetLock, &unknownWhence), GuestEinval);
    Require(sceKernelFcntl(file, SetLock, &unknownWhence) == SceEinval);

    const int reader = sceKernelOpen("kernel_fcntl_locks.bin", ReadOnly, 0);
    Require(reader >= 0);
    GuestLock write{0, 0, 0, WriteLock, FromStart, 0};
    RequireFailure(fcntl_nid_postfix(reader, SetLock, &write), GuestEbadf);
    RequireFailure(fcntl_nid_postfix(reader, SetLockWait, &write), GuestEbadf);
    Require(sceKernelFcntl(reader, SetLock, &write) == SceEbadf);
    Require(NoConflict(reader, write));
    GuestLock read{0, 0, 0, ReadLock, FromStart, 0};
    Require(fcntl_nid_postfix(reader, SetLock, &read) == 0);
    const int writer = sceKernelOpen("kernel_fcntl_locks.bin", WriteOnly, 0);
    Require(writer >= 0);
    RequireFailure(fcntl_nid_postfix(writer, SetLock, &read), GuestEbadf);
    Require(fcntl_nid_postfix(writer, SetLock, &write) == 0);
    GuestLock release{0, 0, 0, Unlock, FromStart, 0};
    Require(fcntl_nid_postfix(writer, SetLock, &release) == 0);
    Require(fcntl_nid_postfix(reader, SetLock, &release) == 0);

    Require(NoConflict(file, {0, 0, 0, Unlock, FromStart, 0}));
    Require(NoConflict(reader, {2, 3, 0, Unlock, FromStart, 9}));
    Require(sceKernelLseek(file, 7, 0) == 7);
    GuestLock currentUnlock{-3, 2, 0, Unlock, FromCurrent, 0};
    Require(fcntl_nid_postfix(file, GetLock, &currentUnlock) == 0);
    Require(currentUnlock.type == Unlock && currentUnlock.start == 4 && currentUnlock.length == 2 && currentUnlock.whence == FromCurrent);
#ifdef _WIN32
    GuestLock tooLong{std::numeric_limits<std::int64_t>::max(), 2, 0, WriteLock, FromStart, 0};
    RequireFailure(fcntl_nid_postfix(file, SetLock, &tooLong), GuestEoverflow);
    RequireFailure(fcntl_nid_postfix(file, GetLock, &tooLong), GuestEoverflow);
    GuestLock pastEnd{std::numeric_limits<std::int64_t>::max(), 0, 0, WriteLock, FromEnd, 0};
    RequireFailure(fcntl_nid_postfix(file, SetLock, &pastEnd), GuestEoverflow);
    GuestLock pastCurrent{std::numeric_limits<std::int64_t>::max(), 0, 0, ReadLock, FromCurrent, 0};
    Require(fcntl_nid_postfix(reader, SetLock, &pastCurrent) == 0);
    pastCurrent.type = WriteLock;
    Require(sceKernelLseek(reader, 1, 0) == 1);
    RequireFailure(fcntl_nid_postfix(reader, SetLock, &pastCurrent), GuestEoverflow);
    GuestLock writeBeforeWhence{0, 0, 0, WriteLock, 3, 0};
    RequireFailure(fcntl_nid_postfix(reader, SetLock, &writeBeforeWhence), GuestEbadf);
    RequireFailure(fcntl_nid_postfix(reader, GetLock, &writeBeforeWhence), GuestEinval);

    std::filesystem::create_directory("kernel_fcntl_locks_dir");
    const int directory = sceKernelOpen("kernel_fcntl_locks_dir", OpenDirectory, 0);
    Require(directory >= 0);
    Require(fcntl_nid_postfix(directory, SetLock, &read) == 0);
    RequireFailure(fcntl_nid_postfix(directory, SetLock, &write), GuestEbadf);
    Require(NoConflict(directory, {0, 0, 0, WriteLock, FromCurrent, 0}));
    GuestLock directoryEnd{0, 0, 0, ReadLock, FromEnd, 0};
    Require(ThrowsWith([directory, &directoryEnd] { fcntl_nid_postfix(directory, SetLock, &directoryEnd); }, "fcntl: a record lock from the end on a directory is not implemented"));
    Require(close_nid_postfix(directory) == 0);
    std::filesystem::remove("kernel_fcntl_locks_dir");
#endif

    for (const int descriptor : {writer, reader, other}) Require(close_nid_postfix(descriptor) == 0);
    Require(fcntl_nid_postfix(file, SetLock, &whole) == 0);
    Require(NoConflict(file, {0, 0, 0, WriteLock, FromStart, 0}));
    Require(close_nid_postfix(file) == 0);
    RequireFailure(fcntl_nid_postfix(file, SetLock, &whole), GuestEbadf);
    RequireFailure(fcntl_nid_postfix(file, GetLock, &whole), GuestEbadf);
    std::remove("kernel_fcntl_locks.bin");
}

static void DeviceRecordLocksFollowTheVnodePath() {
    for (const char* path : {"/dev/random", "/dev/urandom"}) {
        const int random = sceKernelOpen(path, ReadOnly, 0);
        Require(random >= 0);
        GuestLock read{0, 0, 0, ReadLock, FromStart, 0};
        Require(fcntl_nid_postfix(random, SetLock, &read) == 0);
        Require(fcntl_nid_postfix(random, SetLockWait, &read) == 0);
        GuestLock write{0, 0, 0, WriteLock, FromStart, 0};
        RequireFailure(fcntl_nid_postfix(random, SetLock, &write), GuestEbadf);
        Require(sceKernelFcntl(random, SetLock, &write) == SceEbadf);
        GuestLock unlock{0, 0, 0, Unlock, FromStart, 0};
        Require(fcntl_nid_postfix(random, SetLock, &unlock) == 0);
        Require(NoConflict(random, {0, 0, 0, WriteLock, FromStart, 7}));
        GuestLock end{-1, 0, 0, ReadLock, FromEnd, 0};
        RequireFailure(fcntl_nid_postfix(random, SetLock, &end), GuestEinval);
        GuestLock endZero{0, 5, 0, ReadLock, FromEnd, 0};
        Require(fcntl_nid_postfix(random, SetLock, &endZero) == 0);
        GuestLock badType{0, 0, 0, 7, FromStart, 0};
        RequireFailure(fcntl_nid_postfix(random, SetLock, &badType), GuestEinval);
        RequireFailure(fcntl_nid_postfix(random, GetLock, &badType), GuestEinval);
        GuestLock badCurrent{0, 0, 0, 7, FromCurrent, 0};
        RequireFailure(fcntl_nid_postfix(random, GetLock, &badCurrent), GuestEinval);
        GuestLock current{0, 0, 0, ReadLock, FromCurrent, 0};
        Require(ThrowsWith([random, &current] { fcntl_nid_postfix(random, SetLock, &current); }, "fcntl: a record lock from the current offset on a random device is not implemented"));
#ifdef _WIN32
        GuestLock huge{std::numeric_limits<std::int64_t>::max(), 2, 0, ReadLock, FromStart, 0};
        RequireFailure(fcntl_nid_postfix(random, SetLock, &huge), GuestEoverflow);
#endif
        unsigned char old[24];
        GuestLock oldLock{0, 1, 0, ReadLock, FromStart, 0};
        std::memcpy(old, &oldLock, sizeof(old));
        Require(fcntl_nid_postfix(random, OldSetLock, old) == 0);
        Require(close_nid_postfix(random) == 0);
    }

    for (const int mode : {ReadOnly, WriteOnly, ReadWrite}) {
        const int null = sceKernelOpen("/dev/null", mode, 0);
        Require(null >= 0);
        GuestLock read{0, 0, 0, ReadLock, FromStart, 0};
        GuestLock write{0, 0, 0, WriteLock, FromStart, 0};
        if (mode == WriteOnly) RequireFailure(fcntl_nid_postfix(null, SetLock, &read), GuestEbadf);
        else Require(fcntl_nid_postfix(null, SetLock, &read) == 0);
        if (mode == ReadOnly) RequireFailure(fcntl_nid_postfix(null, SetLock, &write), GuestEbadf);
        else Require(fcntl_nid_postfix(null, SetLock, &write) == 0);
        Require(NoConflict(null, {0, 0, 0, WriteLock, FromStart, 0}));
        GuestLock end{-1, 0, 0, ReadLock, FromEnd, 0};
        RequireFailure(fcntl_nid_postfix(null, GetLock, &end), GuestEinval);
        Require(NoConflict(null, {0, 0, 0, ReadLock, FromEnd, 0}));
        Require(close_nid_postfix(null) == 0);
    }
}

static void PipeFlagsRoundTrip() {
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    Require(fcntl_nid_postfix(pipe[0], GetFlags) == ReadWrite);
    Require(fcntl_nid_postfix(pipe[1], GetFlags) == ReadWrite);
    const int duplicate = fcntl_nid_postfix(pipe[1], DuplicateCommand, 20);
    Require(duplicate >= 20 && fcntl_nid_postfix(duplicate, GetFlags) == ReadWrite && close_nid_postfix(duplicate) == 0);
    Require(fcntl_nid_postfix(pipe[1], SetDescriptorFlags, 1) == 0);
    Require(fcntl_nid_postfix(pipe[1], GetDescriptorFlags) == 1);
    Require(fcntl_nid_postfix(pipe[0], GetDescriptorFlags) == 0);
    Require(ioctl_nid_postfix(pipe[0], CloseOnExecRequest, nullptr) == 0);
    Require(fcntl_nid_postfix(pipe[0], GetDescriptorFlags) == 1);
    Require(ioctl_nid_postfix(pipe[1], KeepOnExecRequest, nullptr) == 0);
    Require(fcntl_nid_postfix(pipe[1], GetDescriptorFlags) == 0);

    Require(fcntl_nid_postfix(pipe[0], SetFlags, fcntl_nid_postfix(pipe[0], GetFlags) | NonBlocking) == 0);
    Require(fcntl_nid_postfix(pipe[0], GetFlags) == (ReadWrite | NonBlocking));
    char buffer[8] = {};
    RequireFailure(static_cast<int>(read_nid_postfix(pipe[0], buffer, sizeof(buffer))), GuestEagain);
    Require(write_nid_postfix(pipe[1], "abc", 3) == 3);
    int readable = -1;
    Require(ioctl_nid_postfix(pipe[0], ReadableRequest, &readable) == 0 && readable == 3);
    Require(ioctl_nid_postfix(pipe[1], ReadableRequest, &readable) == 0 && readable == 0);
    RequireFailure(ioctl_nid_postfix(pipe[0], ReadableRequest, nullptr), GuestEfault);
    RequireFailure(ioctl_nid_postfix(pipe[0], ReadableRequest, reinterpret_cast<void*>(std::uintptr_t{0x10})), GuestEfault);
    Require(read_nid_postfix(pipe[0], buffer, sizeof(buffer)) == 3);
    RequireFailure(static_cast<int>(read_nid_postfix(pipe[0], buffer, sizeof(buffer))), GuestEagain);

    int off = 0;
    Require(ioctl_nid_postfix(pipe[0], NonblockingRequest, &off) == 0);
    Require(fcntl_nid_postfix(pipe[0], GetFlags) == ReadWrite);
    int on = 1;
    Require(ioctl_nid_postfix(pipe[0], NonblockingRequest, &on) == 0);
    Require(fcntl_nid_postfix(pipe[0], GetFlags) == (ReadWrite | NonBlocking));

    Require(fcntl_nid_postfix(pipe[1], SetFlags, NonBlocking) == 0);
    char block[1024] = {};
    std::int64_t written = 0;
    std::int64_t result = 0;
    while (written < (1 << 22) && (result = write_nid_postfix(pipe[1], block, sizeof(block))) > 0) written += result;
    Require(written > 0);
    RequireFailure(static_cast<int>(result), GuestEagain);

    RequireFailure(fcntl_nid_postfix(pipe[0], DarwinReadAhead, 1), GuestEbadf);
    GuestLock lock{0, 0, 0, 3, 0, 0};
    RequireFailure(fcntl_nid_postfix(pipe[1], SetLock, &lock), GuestEbadf);
    char size[8] = {};
    RequireFailure(ioctl_nid_postfix(pipe[0], WindowSizeRequest, size), GuestEnotty);
    RequireFailure(ioctl_nid_postfix(pipe[0], EmptyInputRequest, nullptr), GuestEnotty);
    RequireMalformedRequestsFail(pipe[0]);
    Require(ThrowsWith([&pipe] { fcntl_nid_postfix(pipe[0], SetFlags, NonBlocking | 0x40); }, "fcntl: O_ASYNC on a pipe is not implemented"));
    for (const int descriptor : pipe) Require(close_nid_postfix(descriptor) == 0);
}

static void AsyncRequestSetsTheStatusFlag() {
    std::filesystem::create_directory("kernel_fcntl_async_dir");
    const int file = sceKernelOpen("kernel_fcntl_async.bin", CreateReadWrite, 0644);
    const int directory = sceKernelOpen("kernel_fcntl_async_dir", OpenDirectory, 0);
    const int random = sceKernelOpen("/dev/urandom", ReadOnly, 0);
    Require(file >= 0 && directory >= 0 && random >= 0);
    const int copy = dup_nid_postfix(file);
    Require(copy >= 0);
    int enable = 1;
    Require(ioctl_nid_postfix(copy, AsyncRequest, &enable) == 0 && (fcntl_nid_postfix(file, GetFlags) & AsyncFlag) != 0);
    enable = 0;
    Require(ioctl_nid_postfix(file, AsyncRequest, &enable) == 0 && (fcntl_nid_postfix(copy, GetFlags) & AsyncFlag) == 0);
    Require(close_nid_postfix(copy) == 0);
    for (const int descriptor : {file, directory, random}) {
        int on = 1;
        int off = 0;
        Require(ioctl_nid_postfix(descriptor, AsyncRequest, &on) == 0);
        Require((fcntl_nid_postfix(descriptor, GetFlags) & AsyncFlag) != 0);
        Require(ioctl_nid_postfix(descriptor, AsyncRequest, &off) == 0);
        Require((fcntl_nid_postfix(descriptor, GetFlags) & AsyncFlag) == 0);
        RequireFailure(ioctl_nid_postfix(descriptor, AsyncRequest, nullptr), GuestEfault);
        Require(close_nid_postfix(descriptor) == 0);
    }
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    int off = 0;
    Require(ioctl_nid_postfix(pipe[0], AsyncRequest, &off) == 0);
    Require(ThrowsWith([&pipe] { int on = 1; ioctl_nid_postfix(pipe[0], AsyncRequest, &on); }, "ioctl: O_ASYNC on a pipe is not implemented"));
    for (const int descriptor : pipe) Require(close_nid_postfix(descriptor) == 0);
    std::remove("kernel_fcntl_async.bin");
    std::filesystem::remove("kernel_fcntl_async_dir");
}

#ifndef _WIN32
static void HostSocketFlags() {
    int sockets[2] = {-1, -1};
    Require(::socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0);
    Require(fcntl_nid_postfix(sockets[0], GetFlags) == ReadWrite);
    Require(fcntl_nid_postfix(sockets[0], SetFlags, NonBlocking) == 0);
    Require(fcntl_nid_postfix(sockets[0], GetFlags) == (ReadWrite | NonBlocking));
    Require((::fcntl(sockets[0], F_GETFL) & O_NONBLOCK) != 0);
    Require(fcntl_nid_postfix(sockets[0], SetDescriptorFlags, 1) == 0);
    Require(fcntl_nid_postfix(sockets[0], GetDescriptorFlags) == 1);
    Require(::write(sockets[1], "abc", 3) == 3);
    int available = 0;
    Require(ioctl_nid_postfix(sockets[0], ReadableRequest, &available) == 0 && available == 3);
    GuestLock lock{0, 0, 0, WriteLock, FromStart, 0};
    RequireFailure(fcntl_nid_postfix(sockets[0], SetLock, &lock), GuestEbadf);
    RequireFailure(fcntl_nid_postfix(sockets[0], DarwinReadAhead, 1), GuestEbadf);
    Require(ThrowsWith([&sockets] { fcntl_nid_postfix(sockets[0], SetFlags, NonBlocking | 0x40); }, "fcntl: O_ASYNC on a socket is not implemented"));
    for (const int socket : sockets) Require(close_nid_postfix(socket) == 0);
}
#endif

#ifdef __linux__
static void HostOnlyDescriptorsAreNotOpenAndSharedMemoryIs() {
    const int descriptors[] = {::epoll_create1(EPOLL_CLOEXEC), ::eventfd(0, EFD_CLOEXEC)};
    for (const int descriptor : descriptors) {
        Require(descriptor >= 0);
        RequireFailure(fcntl_nid_postfix(descriptor, GetDescriptorFlags), GuestEbadf);
        RequireFailure(fcntl_nid_postfix(descriptor, GetFlags), GuestEbadf);
        RequireFailure(fcntl_nid_postfix(descriptor, SetDescriptorFlags, 0), GuestEbadf);
        int available = 0;
        RequireFailure(ioctl_nid_postfix(descriptor, ReadableRequest, &available), GuestEbadf);
        Require(::fcntl(descriptor, F_GETFD) == FD_CLOEXEC);
        Require(::close(descriptor) == 0);
    }
    const std::string name = "/anyps5-fcntl-shm-" + std::to_string(::getpid());
    static_cast<void>(shm_unlink_nid_postfix(name.c_str()));
    const int shared = shm_open_nid_postfix(name.c_str(), ReadWrite | CreateFlag | ExclusiveFlag, 0600);
    Require(shared >= 0);
    Require(fcntl_nid_postfix(shared, GetFlags) == ReadWrite);
    Require(fcntl_nid_postfix(shared, SetDescriptorFlags, 1) == 0);
    Require(fcntl_nid_postfix(shared, GetDescriptorFlags) == 1);
    Require(close_nid_postfix(shared) == 0);
    Require(shm_unlink_nid_postfix(name.c_str()) == 0);
}
#endif

static bool StandardInputTakesNonblocking() {
#ifdef _WIN32
    const HANDLE input = WindowsDescriptorHandle_nid_no_patch(0);
    return ::GetFileType(input) != FILE_TYPE_CHAR || WindowsHandleIsNullDevice_nid_no_patch(input);
#else
    return true;
#endif
}

static bool StandardInputRefusesModeChange() {
#ifdef _WIN32
    const HANDLE input = WindowsDescriptorHandle_nid_no_patch(0);
    DWORD state = 0;
    if (::GetFileType(input) != FILE_TYPE_PIPE || !::GetNamedPipeHandleStateW(input, &state, nullptr, nullptr, nullptr, nullptr, 0)) return false;
    DWORD mode = state & (PIPE_READMODE_MESSAGE | PIPE_NOWAIT);
    return !::SetNamedPipeHandleState(input, &mode, nullptr, nullptr) && ::GetLastError() == ERROR_ACCESS_DENIED;
#else
    return false;
#endif
}

static void StandardInputFlags() {
    const int flags = fcntl_nid_postfix(0, GetFlags);
    Require(flags >= 0);
    Require((flags & 3) != WriteOnly);
    if (StandardInputRefusesModeChange()) {
        Require(ThrowsWith([flags] { fcntl_nid_postfix(0, SetFlags, flags | NonBlocking); }, "fcntl: cannot change the mode of pipe descriptor 0"));
        Require(fcntl_nid_postfix(0, GetFlags) == flags);
    } else if (StandardInputTakesNonblocking()) {
        Require(fcntl_nid_postfix(0, SetFlags, flags | NonBlocking) == 0);
        Require(fcntl_nid_postfix(0, GetFlags) == (flags | NonBlocking));
    } else {
        Require(ThrowsWith([flags] { fcntl_nid_postfix(0, SetFlags, flags | NonBlocking); }, "fcntl: changing O_NONBLOCK on a character device is not implemented"));
        Require(fcntl_nid_postfix(0, GetFlags) == flags);
    }
    Require(fcntl_nid_postfix(0, SetFlags, fcntl_nid_postfix(0, GetFlags) & ~NonBlocking) == 0);
    Require(fcntl_nid_postfix(0, GetFlags) == (flags & ~NonBlocking));
    Require(fcntl_nid_postfix(0, SetDescriptorFlags, 1) == 0);
    Require(fcntl_nid_postfix(0, GetDescriptorFlags) == 1);
    Require(fcntl_nid_postfix(0, SetDescriptorFlags, 0) == 0);
    Require(fcntl_nid_postfix(0, GetDescriptorFlags) == 0);
}

static void PipeOwnerRoundTrips() {
    constexpr int GetOwnerCommand = 5;
    constexpr int SetOwnerCommand = 6;
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    Require(fcntl_nid_postfix(pipe[0], GetOwnerCommand) == 0);
    Require(fcntl_nid_postfix(pipe[0], SetOwnerCommand, 4242) == 0);
    Require(fcntl_nid_postfix(pipe[0], GetOwnerCommand) == 4242);
    Require(fcntl_nid_postfix(pipe[0], SetOwnerCommand, 0) == 0);
    Require(fcntl_nid_postfix(pipe[0], GetOwnerCommand) == 0);
    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0);
}

static void RandomDeviceOwnerFailsWithEnotty() {
    constexpr int GetOwnerCommand = 5;
    constexpr int SetOwnerCommand = 6;
    for (const char* path : {"/dev/random", "/dev/urandom"}) {
        const int random = sceKernelOpen(path, ReadOnly, 0);
        Require(random >= 0);
        RequireFailure(fcntl_nid_postfix(random, GetOwnerCommand), GuestEnotty);
        RequireFailure(fcntl_nid_postfix(random, SetOwnerCommand, 4242), GuestEnotty);
        RequireFailure(fcntl_nid_postfix(random, GetOwnerCommand), GuestEnotty);
        Require(sceKernelFcntl(random, GetOwnerCommand) == SceEnotty);
        Require(sceKernelFcntl(random, SetOwnerCommand, 4242) == SceEnotty);
        Require(close_nid_postfix(random) == 0);
        RequireFailure(fcntl_nid_postfix(random, GetOwnerCommand), GuestEbadf);
    }
}

static void FileAndDirectoryOwnerFailsWithEnotty() {
    constexpr int GetOwnerCommand = 5;
    constexpr int SetOwnerCommand = 6;
    constexpr std::uint64_t SetOwnerRequest = 0x8004667c;
    constexpr std::uint64_t GetOwnerRequest = 0x4004667b;
    std::filesystem::create_directory("kernel_fcntl_owner_dir");
    const int file = sceKernelOpen("kernel_fcntl_owner.bin", CreateReadWrite, 0644);
    const int directory = sceKernelOpen("kernel_fcntl_owner_dir", OpenDirectory, 0);
    Require(file >= 0 && directory >= 0);
    for (const int descriptor : {file, directory}) {
        RequireFailure(fcntl_nid_postfix(descriptor, GetOwnerCommand), GuestEnotty);
        RequireFailure(fcntl_nid_postfix(descriptor, SetOwnerCommand, 4242), GuestEnotty);
        Require(sceKernelFcntl(descriptor, GetOwnerCommand) == SceEnotty);
        Require(sceKernelFcntl(descriptor, SetOwnerCommand, 4242) == SceEnotty);
        int owner = 4242;
        RequireFailure(ioctl_nid_postfix(descriptor, SetOwnerRequest, &owner), GuestEnotty);
        owner = -1;
        RequireFailure(ioctl_nid_postfix(descriptor, GetOwnerRequest, &owner), GuestEnotty);
        Require(owner == -1);
    }
    Require(close_nid_postfix(file) == 0 && close_nid_postfix(directory) == 0);
    std::filesystem::remove("kernel_fcntl_owner.bin");
    std::filesystem::remove("kernel_fcntl_owner_dir");
}

static void PipeOwnerIoctlSharesTheFcntlOwner() {
    constexpr int GetOwnerCommand = 5;
    constexpr int SetOwnerCommand = 6;
    constexpr std::uint64_t SetOwnerRequest = 0x8004667c;
    constexpr std::uint64_t GetOwnerRequest = 0x4004667b;
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    int owner = -1;
    Require(ioctl_nid_postfix(pipe[0], GetOwnerRequest, &owner) == 0 && owner == 0);
    owner = 4242;
    Require(ioctl_nid_postfix(pipe[0], SetOwnerRequest, &owner) == 0);
    Require(fcntl_nid_postfix(pipe[0], GetOwnerCommand) == 4242);
    Require(fcntl_nid_postfix(pipe[0], SetOwnerCommand, 77) == 0);
    owner = -1;
    Require(ioctl_nid_postfix(pipe[0], GetOwnerRequest, &owner) == 0 && owner == 77);
    const int copy = dup_nid_postfix(pipe[0]);
    Require(copy >= 0);
    owner = -1;
    Require(ioctl_nid_postfix(copy, GetOwnerRequest, &owner) == 0 && owner == 77);
    owner = 0;
    Require(ioctl_nid_postfix(copy, SetOwnerRequest, &owner) == 0 && fcntl_nid_postfix(pipe[0], GetOwnerCommand) == 0);
    owner = -1;
    Require(ioctl_nid_postfix(pipe[1], GetOwnerRequest, &owner) == 0 && owner == 0);
    RequireFailure(ioctl_nid_postfix(pipe[0], SetOwnerRequest, nullptr), GuestEfault);
    RequireFailure(ioctl_nid_postfix(pipe[0], GetOwnerRequest, nullptr), GuestEfault);
    Require(close_nid_postfix(copy) == 0);
    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0);
}

static void PipeOwnerIsSharedByDuplicatesMadeBeforeTheFirstCall() {
    constexpr int GetOwnerCommand = 5;
    constexpr int SetOwnerCommand = 6;
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    const int copy = dup_nid_postfix(pipe[0]);
    const int fromCommand = fcntl_nid_postfix(pipe[0], DuplicateCommand, 0);
    Require(copy >= 0 && fromCommand >= 0);
    const int second = std::max({pipe[1], copy, fromCommand}) + 1;
    const int moved = dup2_nid_postfix(pipe[0], second);
    Require(moved == second);
    Require(fcntl_nid_postfix(copy, SetOwnerCommand, 4242) == 0);
    Require(fcntl_nid_postfix(pipe[0], GetOwnerCommand) == 4242);
    Require(fcntl_nid_postfix(moved, GetOwnerCommand) == 4242);
    Require(fcntl_nid_postfix(fromCommand, GetOwnerCommand) == 4242);
    Require(fcntl_nid_postfix(moved, SetOwnerCommand, 77) == 0);
    Require(fcntl_nid_postfix(pipe[0], GetOwnerCommand) == 77 && fcntl_nid_postfix(copy, GetOwnerCommand) == 77);
    Require(close_nid_postfix(copy) == 0 && close_nid_postfix(moved) == 0 && close_nid_postfix(fromCommand) == 0);
    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0);
}

static void HostPipeOwnerIsSharedByDuplicatesMadeBeforeTheFirstCall() {
    constexpr int GetOwnerCommand = 5;
    constexpr int SetOwnerCommand = 6;
    constexpr std::uint64_t GetOwnerRequest = 0x4004667b;
    int host[2];
#ifdef _WIN32
    Require(::_pipe(host, 4096, _O_BINARY) == 0);
#else
    Require(::pipe(host) == 0);
#endif
    const int copy = dup_nid_postfix(host[0]);
    const int second = dup_nid_postfix(host[0]);
    Require(copy > 2 && second > 2);
    Require(fcntl_nid_postfix(copy, SetOwnerCommand, 4242) == 0);
    Require(fcntl_nid_postfix(second, GetOwnerCommand) == 4242);
    Require(fcntl_nid_postfix(host[0], GetOwnerCommand) == 4242);
    int owner = -1;
    Require(ioctl_nid_postfix(second, GetOwnerRequest, &owner) == 0 && owner == 4242);
    Require(fcntl_nid_postfix(host[0], SetOwnerCommand, 77) == 0);
    Require(fcntl_nid_postfix(copy, GetOwnerCommand) == 77 && fcntl_nid_postfix(second, GetOwnerCommand) == 77);
    Require(close_nid_postfix(copy) == 0 && close_nid_postfix(second) == 0);
    Require(close_nid_postfix(host[0]) == 0 && close_nid_postfix(host[1]) == 0);
}

static void RequireNoDeviceType(int device) {
    for (const auto call : {ioctl_nid_postfix, _ioctl_nid_postfix}) {
        int type = 0x5a5a5a5a;
        Require(call(device, DeviceTypeRequest, &type) == 0 && type == 0);
        RequireFailure(call(device, DeviceTypeRequest, nullptr), GuestEfault);
        RequireFailure(call(device, DeviceTypeRequest, reinterpret_cast<void*>(std::uintptr_t{0x10})), GuestEfault);
    }
}

static void CharacterDevicesHaveNoDeviceType() {
#ifdef _WIN32
    const int device = ::_open("NUL", _O_RDONLY | _O_BINARY);
#else
    const int device = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
#endif
    Require(device >= 0);
    RequireNoDeviceType(device);
    Require(close_nid_postfix(device) == 0);
#ifndef _WIN32
    const int terminal = ::posix_openpt(O_RDWR | O_NOCTTY);
    Require(terminal >= 0 && ::isatty(terminal) == 1);
    RequireNoDeviceType(terminal);
    Require(close_nid_postfix(terminal) == 0);
#endif
}

#ifdef _WIN32
static void RequireNonblockingUnimplemented(int descriptor) {
    int enable = 1;
    Require(ThrowsWith([descriptor] { fcntl_nid_postfix(descriptor, SetFlags, NonBlocking); }, "fcntl: changing O_NONBLOCK on a character device is not implemented"));
    Require(ThrowsWith([descriptor, &enable] { ioctl_nid_postfix(descriptor, NonblockingRequest, &enable); }, "ioctl: changing O_NONBLOCK on a character device is not implemented"));
    Require((fcntl_nid_postfix(descriptor, GetFlags) & NonBlocking) == 0);
}

static void NullStandardInputRecordsNonblocking() {
    if (!WindowsHandleIsNullDevice_nid_no_patch(WindowsDescriptorHandle_nid_no_patch(0))) return;
    const int flags = fcntl_nid_postfix(0, GetFlags);
    Require(flags >= 0 && (flags & NonBlocking) == 0);
    const int copy = dup_nid_postfix(0);
    const int fromCommand = fcntl_nid_postfix(0, DuplicateCommand, 20);
    Require(copy >= 0 && fromCommand >= 20);
    const int moved = dup2_nid_postfix(0, fromCommand + 1);
    Require(moved == fromCommand + 1);
    Require(fcntl_nid_postfix(0, SetFlags, flags | NonBlocking) == 0);
    for (const int descriptor : {0, copy, fromCommand, moved}) Require(fcntl_nid_postfix(descriptor, GetFlags) == (flags | NonBlocking));
    char buffer[8] = {};
    Require(read_nid_postfix(0, buffer, sizeof(buffer)) == 0);
    Require(read_nid_postfix(copy, buffer, sizeof(buffer)) == 0);
    Require(sceKernelRead(moved, buffer, sizeof(buffer)) == 0);
    int off = 0;
    int on = 1;
    Require(ioctl_nid_postfix(copy, NonblockingRequest, &off) == 0);
    Require(fcntl_nid_postfix(0, GetFlags) == flags && fcntl_nid_postfix(moved, GetFlags) == flags);
    Require(ioctl_nid_postfix(moved, NonblockingRequest, &on) == 0);
    Require(fcntl_nid_postfix(fromCommand, GetFlags) == (flags | NonBlocking));
    RequireFailure(ioctl_nid_postfix(0, NonblockingRequest, nullptr), GuestEfault);
    Require(ThrowsWith([flags] { fcntl_nid_postfix(0, SetFlags, flags | NonBlocking | AsyncFlag); }, "fcntl: O_ASYNC on a character device is not implemented"));
    Require(ThrowsWith([&on] { ioctl_nid_postfix(0, AsyncRequest, &on); }, "ioctl: O_ASYNC on a character device is not implemented"));
    Require(fcntl_nid_postfix(fromCommand, SetFlags, flags & ~NonBlocking) == 0);
    for (const int descriptor : {0, copy, fromCommand, moved}) Require(fcntl_nid_postfix(descriptor, GetFlags) == flags);
    Require(read_nid_postfix(0, buffer, sizeof(buffer)) == 0);
    Require(close_nid_postfix(moved) == 0 && close_nid_postfix(fromCommand) == 0);
    Require(fcntl_nid_postfix(copy, SetFlags, flags | NonBlocking) == 0);
    Require(fcntl_nid_postfix(0, GetFlags) == (flags | NonBlocking));
    Require(ioctl_nid_postfix(0, NonblockingRequest, &off) == 0);
    Require(close_nid_postfix(copy) == 0);
    Require(fcntl_nid_postfix(0, GetFlags) == flags);
}

static void NullPlaceholdersKeepNonblockingUnimplemented() {
    const int device = ::_open("NUL", _O_RDONLY | _O_BINARY);
    Require(device >= 0);
    const int copy = dup_nid_postfix(device);
    Require(copy >= 0);
    RequireNonblockingUnimplemented(device);
    RequireNonblockingUnimplemented(copy);
    Require(close_nid_postfix(copy) == 0 && close_nid_postfix(device) == 0);
    const int queue = kqueue_nid_postfix();
    Require(queue >= 0);
    RequireFailure(fcntl_nid_postfix(queue, SetFlags, NonBlocking), GuestEnotty);
    Require(close_nid_postfix(queue) == 0);
    std::intptr_t semaphore = 0;
    Require(ksem_init_nid_postfix(&semaphore, 0) == 0);
    RequireFailure(fcntl_nid_postfix(static_cast<int>(semaphore), SetFlags, NonBlocking), GuestEnotty);
    int enable = 1;
    RequireFailure(ioctl_nid_postfix(static_cast<int>(semaphore), NonblockingRequest, &enable), GuestEnotty);
    Require((fcntl_nid_postfix(static_cast<int>(semaphore), GetFlags) & NonBlocking) != 0);
    Require(ksem_destroy_nid_postfix(semaphore) == 0);
}
#endif

int main() {
    SharedMemoryIsNotAFileForLocksAndFlags();
    SocketsKeepTheirPath();
    LocalAndInternet6SocketsLeaveProtocolRequestsUnsupported();
    InternetSocketsAnswerAtMarkLikeSockatmark();
    FileFlagsRoundTrip();
    RecordLocksBelongToTheProcess();
    DeviceRecordLocksFollowTheVnodePath();
    PipeFlagsRoundTrip();
    PipeOwnerRoundTrips();
    RandomDeviceOwnerFailsWithEnotty();
    FileAndDirectoryOwnerFailsWithEnotty();
    PipeOwnerIoctlSharesTheFcntlOwner();
    PipeOwnerIsSharedByDuplicatesMadeBeforeTheFirstCall();
    HostPipeOwnerIsSharedByDuplicatesMadeBeforeTheFirstCall();
    AsyncRequestSetsTheStatusFlag();
#ifndef _WIN32
    HostSocketFlags();
#endif
#ifdef __linux__
    HostOnlyDescriptorsAreNotOpenAndSharedMemoryIs();
#endif
    StandardInputFlags();
    CharacterDevicesHaveNoDeviceType();
#ifdef _WIN32
    NullStandardInputRecordsNonblocking();
    NullPlaceholdersKeepNonblockingUnimplemented();
#endif
    return 0;
}
