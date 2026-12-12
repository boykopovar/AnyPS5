#include "prx/libSceNet/include/Net.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int kNetAfInet = 2;
constexpr int kNetAfInet6 = 28;
constexpr int kNetSockDgram = 2;
constexpr int kNetSolSocket = 0xFFFF;
constexpr int kNetSoType = 0x1008;
constexpr int kNetMsgPeek = 0x2;
constexpr int kNetMsgDontwait = 0x80;
constexpr int kEfault = 14;
constexpr int kEinval = 22;
constexpr int kEnospc = 28;
constexpr int kNetErrEinval = static_cast<int>(0x80410100u | kEinval);

void Check(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "Net bounds check failed at line %d\n", line);
    std::abort();
}

#define Require(cond) Check((cond), __LINE__)

#define RequireNetFail(call, expectedErrno)                                   \
    do {                                                                      \
        *sceNetErrnoLoc() = 0;                                                \
        Require((call) == static_cast<int>(0x80410100u | (expectedErrno)));   \
        Require(*sceNetErrnoLoc() == (expectedErrno));                        \
    } while (0)

struct GuardSpan {
    void* base = nullptr;
    std::size_t mappedSize = 0;
    std::size_t pageSize = 0;
    char* page = nullptr;

    GuardSpan() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? info.dwPageSize : 4096;
        mappedSize = pageSize * 2;
        base = VirtualAlloc(nullptr, mappedSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(base != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(static_cast<char*>(base) + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
        const long sysPage = sysconf(_SC_PAGESIZE);
        pageSize = sysPage > 0 ? static_cast<std::size_t>(sysPage) : 4096;
        mappedSize = pageSize * 2;
        base = mmap(nullptr, mappedSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(base != MAP_FAILED);
        Require(mprotect(static_cast<char*>(base) + pageSize, pageSize, PROT_NONE) == 0);
#endif
        page = static_cast<char*>(base);
        std::memset(page, 0x5A, pageSize);
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, mappedSize);
#endif
    }

    char* end() const { return page + pageSize; }
};

struct ReadOnlySpan {
    void* base = nullptr;
    std::size_t pageSize = 0;

    explicit ReadOnlySpan(std::uint8_t fill) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? info.dwPageSize : 4096;
        base = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(base != nullptr);
        std::memset(base, fill, pageSize);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        const long sysPage = sysconf(_SC_PAGESIZE);
        pageSize = sysPage > 0 ? static_cast<std::size_t>(sysPage) : 4096;
        base = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(base != MAP_FAILED);
        std::memset(base, fill, pageSize);
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }

    ~ReadOnlySpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize);
#endif
    }

    char* ptr() const { return static_cast<char*>(base); }
};

}

int main() {
    GuardSpan span;
    ReadOnlySpan ro(0x04);

    char* const splitAddrStr = span.end() - 4;
    std::memcpy(splitAddrStr, "127.", 4);
    std::uint8_t ip4[4]{};
    std::uint8_t ip6[16]{};
    RequireNetFail(sceNetInetPton(kNetAfInet, splitAddrStr, ip4), kEfault);
    RequireNetFail(sceNetInetPton(kNetAfInet, "127.0.0.1", span.end() - 2), kEfault);
    RequireNetFail(sceNetInetPton(kNetAfInet, "127.0.0.1", ro.ptr()), kEfault);
    RequireNetFail(sceNetInetPton(kNetAfInet6, "::1", span.end() - 8), kEfault);
    RequireNetFail(sceNetInetPton(kNetAfInet6, "::1", ro.ptr()), kEfault);
    Require(sceNetInetPton(kNetAfInet, "127.0.0.1", ip4) == 1);
    Require(sceNetInetPton(kNetAfInet6, "::1", ip6) == 1);

    char ntopBuf[64]{};
    *sceNetErrnoLoc() = 0;
    Require(sceNetInetNtop(kNetAfInet, span.end() - 2, ntopBuf, sizeof(ntopBuf)) == nullptr);
    Require(*sceNetErrnoLoc() == kEfault);
    *sceNetErrnoLoc() = 0;
    Require(sceNetInetNtop(kNetAfInet6, span.end() - 8, ntopBuf, sizeof(ntopBuf)) == nullptr);
    Require(*sceNetErrnoLoc() == kEfault);
    *sceNetErrnoLoc() = 0;
    Require(sceNetInetNtop(kNetAfInet, ip4, span.end() - 4, 16) == nullptr);
    Require(*sceNetErrnoLoc() == kEfault);
    *sceNetErrnoLoc() = 0;
    Require(sceNetInetNtop(kNetAfInet, ip4, ro.ptr(), 16) == nullptr);
    Require(*sceNetErrnoLoc() == kEfault);
    *sceNetErrnoLoc() = 0;
    Require(sceNetInetNtop(kNetAfInet, ip4, ntopBuf, 4) == nullptr);
    Require(*sceNetErrnoLoc() == kEnospc);
    Require(sceNetInetNtop(kNetAfInet, ip4, ntopBuf, sizeof(ntopBuf)) == ntopBuf);

    NetEtherAddr mac{};
    RequireNetFail(sceNetGetMacAddress(reinterpret_cast<NetEtherAddr*>(span.end() - 3), 0), kEfault);
    RequireNetFail(sceNetGetMacAddress(reinterpret_cast<NetEtherAddr*>(ro.ptr()), 0), kEfault);
    Require(sceNetGetMacAddress(&mac, 0) == 0);
    Require(sceNetGetMacAddress(reinterpret_cast<NetEtherAddr*>(span.end() - sizeof(NetEtherAddr)), 0) == 0);
    Require(std::memcmp(span.end() - sizeof(NetEtherAddr), &mac, sizeof(mac)) == 0);

    RequireNetFail(sceNetEtherNtostr(reinterpret_cast<const NetEtherAddr*>(span.end() - 3), ntopBuf, sizeof(ntopBuf)), kEfault);
    RequireNetFail(sceNetEtherNtostr(&mac, span.end() - 8, 18), kEfault);
    RequireNetFail(sceNetEtherNtostr(&mac, ro.ptr(), 18), kEfault);
    Require(sceNetEtherNtostr(&mac, ntopBuf, sizeof(ntopBuf)) == 0);
    Require(sceNetEtherNtostr(&mac, span.end() - 18, 18) == 0);
    Require(std::strcmp(span.end() - 18, ntopBuf) == 0);

    char* const splitMacStr = span.end() - 8;
    std::memcpy(splitMacStr, "02:50:53", 8);
    NetEtherAddr parsedMac{};
    RequireNetFail(sceNetEtherStrton(splitMacStr, &parsedMac), kEfault);
    RequireNetFail(sceNetEtherStrton("02:50:53:35:00:01", reinterpret_cast<NetEtherAddr*>(span.end() - 3)), kEfault);
    RequireNetFail(sceNetEtherStrton("02:50:53:35:00:01", reinterpret_cast<NetEtherAddr*>(ro.ptr())), kEfault);

    RequireNetFail(sceNetGetStatisticsInfo(nullptr, 0), kEfault);
    RequireNetFail(sceNetGetStatisticsInfo(reinterpret_cast<NetStatisticsInfo*>(span.end() - 8), 0), kEfault);
    RequireNetFail(sceNetGetStatisticsInfo(reinterpret_cast<NetStatisticsInfo*>(ro.ptr()), 0), kEfault);
    NetStatisticsInfo stats{};
    Require(sceNetGetStatisticsInfo(&stats, 0) == 0);
    Require(sceNetGetStatisticsInfo(reinterpret_cast<NetStatisticsInfo*>(span.end() - sizeof(NetStatisticsInfo)), 0) == 0);

    Require(sceNetInit_nid_postfix() == 0);

    RequireNetFail(sceNetGetIfList(2, reinterpret_cast<NetInterfaceInfo*>(span.end() - 16), 1), kEfault);
    RequireNetFail(sceNetGetIfList(2, reinterpret_cast<NetInterfaceInfo*>(ro.ptr()), 1), kEfault);
    NetInterfaceInfo loInfo{};
    Require(sceNetGetIfList(2, &loInfo, 1) == 1);
    Require(loInfo.interfaceId == 2);
    Require(sceNetGetIfList(2, reinterpret_cast<NetInterfaceInfo*>(span.end() - sizeof(NetInterfaceInfo)), 1) == 1);
    NetInterfaceInfo exactLoInfo{};
    std::memcpy(&exactLoInfo, span.end() - sizeof(NetInterfaceInfo), sizeof(exactLoInfo));
    Require(exactLoInfo.interfaceId == 2);

    char* const splitSockName = span.end() - 4;
    std::memcpy(splitSockName, "sock", 4);
    RequireNetFail(sceNetSocket(splitSockName, kNetAfInet, kNetSockDgram, 0), kEfault);

    const int sock = sceNetSocket("bounds-udp", kNetAfInet, kNetSockDgram, 0);
    Require(sock >= 0);

    RequireNetFail(sceNetBind_nid_postfix(sock, span.end() - 4, 16), kEfault);
    std::array<std::uint8_t, 16> loopbackAddr{};
    loopbackAddr[0] = 16;
    loopbackAddr[1] = static_cast<std::uint8_t>(kNetAfInet);
    loopbackAddr[4] = 127;
    loopbackAddr[7] = 1;
    Require(sceNetBind_nid_postfix(sock, loopbackAddr.data(), 16) == 0);

    std::uint32_t optlen = 4;
    int optval = 0;
    RequireNetFail(sceNetGetsockopt(sock, kNetSolSocket, kNetSoType, &optval, reinterpret_cast<std::uint32_t*>(span.end() - 2)), kEfault);
    RequireNetFail(sceNetGetsockopt(sock, kNetSolSocket, kNetSoType, &optval, reinterpret_cast<std::uint32_t*>(ro.ptr())), kEfault);
    RequireNetFail(sceNetGetsockopt(sock, kNetSolSocket, kNetSoType, span.end() - 2, &optlen), kEfault);
    optlen = 4;
    RequireNetFail(sceNetGetsockopt(sock, kNetSolSocket, kNetSoType, ro.ptr(), &optlen), kEfault);
    optlen = 4;
    Require(sceNetGetsockopt(sock, kNetSolSocket, kNetSoType, &optval, &optlen) == 0);
    Require(optval == kNetSockDgram);
    optlen = 4;
    Require(sceNetGetsockopt(sock, kNetSolSocket, kNetSoType, span.end() - sizeof(int), &optlen) == 0);
    int exactOptval = 0;
    std::memcpy(&exactOptval, span.end() - sizeof(int), sizeof(exactOptval));
    Require(exactOptval == kNetSockDgram);
    Require(optlen == 4);
    const std::uint32_t initOptlen = 4;
    std::memcpy(span.end() - sizeof(std::uint32_t), &initOptlen, sizeof(initOptlen));
    optval = 0;
    Require(sceNetGetsockopt(sock, kNetSolSocket, kNetSoType, &optval, reinterpret_cast<std::uint32_t*>(span.end() - sizeof(std::uint32_t))) == 0);
    Require(optval == kNetSockDgram);
    std::uint32_t exactOptlen = 0;
    std::memcpy(&exactOptlen, span.end() - sizeof(std::uint32_t), sizeof(exactOptlen));
    Require(exactOptlen == 4);

    std::uint8_t sockNameBuf[16]{};
    std::uint32_t sockNameLen = 16;
    RequireNetFail(sceNetGetsockname(sock, sockNameBuf, reinterpret_cast<std::uint32_t*>(span.end() - 2)), kEfault);
    RequireNetFail(sceNetGetsockname(sock, sockNameBuf, reinterpret_cast<std::uint32_t*>(ro.ptr())), kEfault);
    RequireNetFail(sceNetGetsockname(sock, span.end() - 4, &sockNameLen), kEfault);
    sockNameLen = 16;
    RequireNetFail(sceNetGetsockname(sock, ro.ptr(), &sockNameLen), kEfault);
    sockNameLen = 16;
    Require(sceNetGetsockname(sock, sockNameBuf, &sockNameLen) == 0);
    sockNameLen = 16;
    Require(sceNetGetsockname(sock, span.end() - 16, &sockNameLen) == 0);
    Require(sockNameLen == 16);
    Require(std::memcmp(span.end() - 16, sockNameBuf, 16) == 0);

    constexpr char kPing[4] = {'p', 'i', 'n', 'g'};
    RequireNetFail(sceNetSendto(sock, kPing, sizeof(kPing), 0, span.end() - 4, 16), kEfault);

    char recvBuf[16]{};
    std::uint8_t fromAddr[16]{};
    std::uint32_t fromLen = 16;
    RequireNetFail(sceNetRecvfrom(sock, recvBuf, sizeof(recvBuf), kNetMsgDontwait, fromAddr, reinterpret_cast<std::uint32_t*>(span.end() - 2)), kEfault);
    RequireNetFail(sceNetRecvfrom(sock, recvBuf, sizeof(recvBuf), kNetMsgDontwait, fromAddr, reinterpret_cast<std::uint32_t*>(ro.ptr())), kEfault);

    Require(sceNetSendto(sock, kPing, sizeof(kPing), 0, sockNameBuf, sockNameLen) == 4);
    fromLen = 16;
    RequireNetFail(sceNetRecvfrom(sock, recvBuf, sizeof(recvBuf), kNetMsgPeek, span.end() - 4, &fromLen), kEfault);
    fromLen = 16;
    RequireNetFail(sceNetRecvfrom(sock, recvBuf, sizeof(recvBuf), kNetMsgPeek, ro.ptr(), &fromLen), kEfault);
    fromLen = 16;
    Require(sceNetRecvfrom(sock, recvBuf, sizeof(recvBuf), 0, fromAddr, &fromLen) == 4);
    Require(fromLen == 16);
    Require(std::memcmp(recvBuf, kPing, sizeof(kPing)) == 0);

    NetIovec sendVec{span.end() - 4, 16};
    NetMsghdr sendMsg{};
    sendMsg.iov = &sendVec;
    sendMsg.iov_length = 1;
    RequireNetFail(sceNetSendmsg(sock, reinterpret_cast<const NetMsghdr*>(span.end() - 8), 0), kEfault);
    sendMsg.iov = reinterpret_cast<NetIovec*>(span.end() - 4);
    RequireNetFail(sceNetSendmsg(sock, &sendMsg, 0), kEfault);
    sendMsg.iov = &sendVec;
    RequireNetFail(sceNetSendmsg(sock, &sendMsg, 0), kEfault);
    sendVec.base = nullptr;
    sendVec.length = 4;
    RequireNetFail(sceNetSendmsg(sock, &sendMsg, 0), kEfault);
    sendVec.base = ro.ptr();
    sendVec.length = 0;
    Require(sceNetSendmsg(sock, &sendMsg, 0) == kNetErrEinval || *sceNetErrnoLoc() != kEfault);

    NetIovec recvVec{recvBuf, sizeof(recvBuf)};
    NetMsghdr recvMsg{};
    recvMsg.iov = &recvVec;
    recvMsg.iov_length = 1;
    RequireNetFail(sceNetRecvmsg(sock, reinterpret_cast<NetMsghdr*>(span.end() - 8), kNetMsgDontwait), kEfault);
    recvMsg.iov = reinterpret_cast<NetIovec*>(span.end() - 4);
    RequireNetFail(sceNetRecvmsg(sock, &recvMsg, kNetMsgDontwait), kEfault);

    Require(sceNetSocketClose(sock) == 0);
    Require(sceNetTerm() == 0);

    std::puts("guest_net_bounds ok");
    return 0;
}
