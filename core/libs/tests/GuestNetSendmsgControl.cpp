#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceNet/libSceNet.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

constexpr int SolSocket = 0xffff;
constexpr int IpProtoIp = 0;
constexpr int IpProtoIpv6 = 41;
constexpr int IpTypeOfService = 3;
constexpr int IpSendSourceAddress = 7;
constexpr int IpFlowId = 90;
constexpr int IpFlowType = 91;
constexpr int IpRssBucketId = 92;
constexpr int Ipv6PktInfo = 46;
constexpr int Ipv6HopLimit = 47;
constexpr int Ipv6TClass = 61;
constexpr int Ipv6DontFrag = 62;
constexpr int Ipv6HopOpts = 49;
constexpr int Ipv6V6Only = 27;
constexpr int ErrorEnxio = 6;
constexpr int ErrorFault = 14;
constexpr int ErrorInvalid = 22;
constexpr int ErrorEnoprotoopt = 42;
constexpr int ErrorWouldBlock = 35;
constexpr int ErrorNotConnected = 57;
constexpr int ErrorBadDescriptor = 9;

bool Failed(std::int64_t result, int error) {
    return result == static_cast<std::int64_t>(static_cast<int>(0x80410100u | static_cast<std::uint32_t>(error))) &&
        *sceNetErrnoLoc() == error;
}

void Require(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "sendmsg control: %s (errno %d)\n", what, *sceNetErrnoLoc());
    std::abort();
}

void RequireFailed(std::int64_t result, int error, const char* what) {
    Require(Failed(result, error), what);
}

struct Payload {
    const char* data;
    std::size_t size;
};

struct Cmsg {
    int level;
    int type;
    std::vector<std::uint8_t> data;
};

std::vector<std::uint8_t> BuildControl(const std::vector<Cmsg>& records) {
    std::vector<std::uint8_t> out;
    for (const auto& record : records) {
        const std::uint32_t length = 16 + static_cast<std::uint32_t>(record.data.size());
        const std::size_t aligned = (record.data.size() + 7) & ~std::size_t{7};
        const std::size_t offset = out.size();
        out.resize(offset + 16 + aligned, 0);
        std::memcpy(out.data() + offset, &length, sizeof(length));
        std::memcpy(out.data() + offset + 4, &record.level, sizeof(record.level));
        std::memcpy(out.data() + offset + 8, &record.type, sizeof(record.type));
        if (!record.data.empty()) std::memcpy(out.data() + offset + 16, record.data.data(), record.data.size());
    }
    return out;
}

std::vector<std::uint8_t> Bytes(const void* data, std::size_t size) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    return std::vector<std::uint8_t>(bytes, bytes + size);
}

std::int64_t SendMessageRaw(int socket, void* address, std::uint32_t addressLength, void* control,
    std::uint32_t controlLength, Payload payload) {
    NetIovec vector{const_cast<char*>(payload.data), payload.size};
    NetMsghdr message{address, addressLength, &vector, 1, control, controlLength, 0};
    return sceNetSendmsg(socket, &message, 0);
}

std::int64_t SendControl(int socket, const std::vector<std::uint8_t>& control, void* address,
    std::uint32_t addressLength, Payload payload) {
    return SendMessageRaw(socket, address, addressLength,
        control.empty() ? nullptr : const_cast<std::uint8_t*>(control.data()),
        static_cast<std::uint32_t>(control.size()), payload);
}

void ReceivePayload(int receiver, Payload payload, const char* what) {
    char buffer[256]{};
    const auto result = sceNetRecv(receiver, buffer, sizeof(buffer), 0);
    Require(result == static_cast<std::int64_t>(payload.size) &&
        (payload.size == 0 || std::memcmp(buffer, payload.data, payload.size) == 0), what);
}

void RequireEmpty(int receiver, const char* what) {
    char buffer[8]{};
    RequireFailed(sceNetRecv(receiver, buffer, sizeof(buffer), 0x80), ErrorWouldBlock, what);
}

const Payload kPayload{"control", 7};

void CheckGenericControl(int sender, int receiver, std::array<std::uint8_t, 16>& address) {
    std::uint8_t marker = 0;
    Require(SendMessageRaw(sender, address.data(), address.size(), nullptr, 16, kPayload) == static_cast<std::int64_t>(kPayload.size),
        "a null control pointer with a non-zero length must send");
    ReceivePayload(receiver, kPayload, "a null control pointer changed the data");
    RequireFailed(SendMessageRaw(sender, address.data(), address.size(), &marker, 0, kPayload), ErrorInvalid,
        "a non-null control pointer with zero length must fail EINVAL");
    RequireEmpty(receiver, "a rejected zero-length control buffer sent data");
    RequireFailed(SendMessageRaw(sender, address.data(), address.size(), &marker, 11, kPayload), ErrorInvalid,
        "a control length below a cmsghdr must fail EINVAL");
    RequireEmpty(receiver, "a rejected short control buffer sent data");
    std::vector<std::uint8_t> tooLong(2049, 0);
    RequireFailed(SendMessageRaw(sender, address.data(), address.size(), tooLong.data(), static_cast<std::uint32_t>(tooLong.size()), kPayload),
        ErrorInvalid, "a control length above MCLBYTES must fail EINVAL");
    RequireEmpty(receiver, "a rejected oversized control buffer sent data");
    RequireFailed(SendMessageRaw(sender, address.data(), address.size(),
        reinterpret_cast<void*>(static_cast<std::uintptr_t>(8)), 16, kPayload), ErrorFault,
        "unreadable control data must fail EFAULT");
    RequireEmpty(receiver, "an unreadable control buffer sent data");
}

void CheckIpv4Control(int sender, int receiver, int boundSender, int wildcardSender, std::array<std::uint8_t, 16>& address) {
    const std::vector<std::uint8_t> zeros12(12, 0);
    RequireFailed(SendControl(sender, zeros12, address.data(), address.size(), kPayload), ErrorInvalid,
        "a cmsg_len of zero must fail EINVAL");
    RequireEmpty(receiver, "a zero cmsg_len record sent data");
    std::vector<std::uint8_t> overflow(16, 0);
    const std::uint32_t longer = 20;
    std::memcpy(overflow.data(), &longer, sizeof(longer));
    RequireFailed(SendControl(sender, overflow, address.data(), address.size(), kPayload), ErrorInvalid,
        "a cmsg_len past the control buffer must fail EINVAL");
    RequireEmpty(receiver, "an overflowing cmsg record sent data");
    Cmsg unknown{IpProtoIp, 99, std::vector<std::uint8_t>(4, 0)};
    RequireFailed(SendControl(sender, BuildControl({unknown}), address.data(), address.size(), kPayload), ErrorEnoprotoopt,
        "an unknown IPPROTO_IP control type must fail ENOPROTOOPT");
    RequireEmpty(receiver, "an unknown IPPROTO_IP control type sent data");
    Cmsg badTos{IpProtoIp, IpTypeOfService, std::vector<std::uint8_t>(4, 0x20)};
    RequireFailed(SendControl(sender, BuildControl({badTos}), address.data(), address.size(), kPayload), ErrorInvalid,
        "IP_TOS with an integer payload must fail EINVAL");
    RequireEmpty(receiver, "a malformed IP_TOS record sent data");
    Cmsg badSource{IpProtoIp, IpSendSourceAddress, std::vector<std::uint8_t>(1, 0x7f)};
    RequireFailed(SendControl(sender, BuildControl({badSource}), address.data(), address.size(), kPayload), ErrorInvalid,
        "IP_SENDSRCADDR with a short payload must fail EINVAL");
    RequireEmpty(receiver, "a malformed IP_SENDSRCADDR record sent data");
    const std::array<std::uint8_t, 4> loopback{127, 0, 0, 1};
    Cmsg source{IpProtoIp, IpSendSourceAddress, Bytes(loopback.data(), loopback.size())};
    const int unbound = sceNetSocket("sendmsg-control-unbound", 2, 2, 17);
    Require(unbound >= 0, "create unbound source sender");
    RequireFailed(SendControl(unbound, BuildControl({source}), address.data(), address.size(), kPayload), ErrorInvalid,
        "IP_SENDSRCADDR on an unbound socket must fail EINVAL");
    RequireEmpty(receiver, "IP_SENDSRCADDR on an unbound socket sent data");
    Require(sceNetSocketClose(unbound) == 0, "close unbound source sender");
    const std::array<std::uint8_t, 4> any{0, 0, 0, 0};
    Cmsg anySource{IpProtoIp, IpSendSourceAddress, Bytes(any.data(), any.size())};
    RequireFailed(SendControl(wildcardSender, BuildControl({anySource}), address.data(), address.size(), kPayload), ErrorInvalid,
        "IP_SENDSRCADDR of 0.0.0.0 on a wildcard-bound socket must fail EINVAL");
    RequireEmpty(receiver, "IP_SENDSRCADDR of 0.0.0.0 sent data");
    Cmsg rights{SolSocket, 1, std::vector<std::uint8_t>(4, 0)};
    Cmsg flowId{IpProtoIp, IpFlowId, std::vector<std::uint8_t>(4, 0)};
    Cmsg flowType{IpProtoIp, IpFlowType, std::vector<std::uint8_t>(4, 0)};
    Cmsg bucket{IpProtoIp, IpRssBucketId, std::vector<std::uint8_t>(4, 0)};
    Require(SendControl(sender, BuildControl({rights}), address.data(), address.size(), kPayload) == static_cast<std::int64_t>(kPayload.size),
        "a SOL_SOCKET control record on UDP must be ignored");
    ReceivePayload(receiver, kPayload, "a SOL_SOCKET control record changed the data");
    for (const Cmsg& cmsg : {flowId, flowType, bucket}) {
        Require(SendControl(sender, BuildControl({cmsg}), address.data(), address.size(), kPayload) == static_cast<std::int64_t>(kPayload.size),
            "a flow control record on UDP must be accepted");
        ReceivePayload(receiver, kPayload, "a flow control record changed the data");
    }
#ifndef _WIN32
    Cmsg tos{IpProtoIp, IpTypeOfService, std::vector<std::uint8_t>{0x20}};
    Require(SendControl(sender, BuildControl({tos}), address.data(), address.size(), kPayload) == static_cast<std::int64_t>(kPayload.size),
        "IP_TOS on UDP must send");
    ReceivePayload(receiver, kPayload, "IP_TOS changed the data");
    RequireFailed(SendControl(boundSender, BuildControl({source}), address.data(), address.size(), kPayload), ErrorInvalid,
        "IP_SENDSRCADDR on a specifically bound socket must fail EINVAL");
    RequireEmpty(receiver, "a rejected IP_SENDSRCADDR on a bound socket sent data");
    Require(SendControl(wildcardSender, BuildControl({source}), address.data(), address.size(), kPayload) == static_cast<std::int64_t>(kPayload.size),
        "IP_SENDSRCADDR on a wildcard-bound socket must send");
    ReceivePayload(receiver, kPayload, "IP_SENDSRCADDR changed the data");
    Require(SendControl(boundSender, BuildControl({rights, tos}), address.data(), address.size(), kPayload) == static_cast<std::int64_t>(kPayload.size),
        "an ignored record before IP_TOS must send");
    ReceivePayload(receiver, kPayload, "an ignored record before IP_TOS changed the data");
#endif
}

void CheckIpv6Control(int sender, int receiver, std::array<std::uint8_t, 28>& address) {
    std::array<std::uint8_t, 16> loopback{};
    Require(sceNetInetPton(28, "::1", loopback.data()) == 1, "convert IPv6 loopback");
    std::array<std::uint8_t, 20> pktinfo{};
    std::memcpy(pktinfo.data(), loopback.data(), loopback.size());
    std::array<std::uint8_t, 16> multicast{};
    Require(sceNetInetPton(28, "ff02::1", multicast.data()) == 1, "convert IPv6 multicast");
    std::array<std::uint8_t, 20> multicastPktinfo{};
    std::memcpy(multicastPktinfo.data(), multicast.data(), multicast.size());
    Cmsg multicastRecord{IpProtoIpv6, Ipv6PktInfo, Bytes(multicastPktinfo.data(), multicastPktinfo.size())};
    RequireFailed(SendControl(sender, BuildControl({multicastRecord}), address.data(), address.size(), kPayload), ErrorInvalid,
        "IPV6_PKTINFO with a multicast address must fail EINVAL");
    RequireEmpty(receiver, "a multicast IPV6_PKTINFO record sent data");
    std::array<std::uint8_t, 20> badIndex = pktinfo;
    const std::uint32_t index = 999999;
    std::memcpy(badIndex.data() + 16, &index, sizeof(index));
    Cmsg indexRecord{IpProtoIpv6, Ipv6PktInfo, Bytes(badIndex.data(), badIndex.size())};
    RequireFailed(SendControl(sender, BuildControl({indexRecord}), address.data(), address.size(), kPayload), ErrorEnxio,
        "IPV6_PKTINFO with an unknown interface index must fail ENXIO");
    RequireEmpty(receiver, "an invalid interface index sent data");
    std::array<std::uint8_t, 20> zeroPktinfo{};
    Cmsg zeroRecord{IpProtoIpv6, Ipv6PktInfo, Bytes(zeroPktinfo.data(), zeroPktinfo.size())};
    RequireFailed(SendControl(sender, BuildControl({indexRecord, zeroRecord}), address.data(), address.size(), kPayload), ErrorEnxio,
        "IPV6_PKTINFO with an unknown interface index before a zero record must fail ENXIO");
    RequireEmpty(receiver, "an invalid interface index before a zero record sent data");
    std::vector<std::uint8_t> unknown(16, 0);
    const std::uint32_t cmsgLength = 16;
    const int ipv6Level = IpProtoIpv6;
    const int unknownType = 99;
    std::memcpy(unknown.data(), &cmsgLength, sizeof(cmsgLength));
    std::memcpy(unknown.data() + 4, &ipv6Level, sizeof(ipv6Level));
    std::memcpy(unknown.data() + 8, &unknownType, sizeof(unknownType));
    RequireFailed(SendControl(sender, unknown, address.data(), address.size(), kPayload), ErrorEnoprotoopt,
        "an unknown IPPROTO_IPV6 control type must fail ENOPROTOOPT");
    RequireEmpty(receiver, "an unknown IPPROTO_IPV6 control type sent data");
    std::vector<std::uint8_t> shortControl(15, 0);
    RequireFailed(SendControl(sender, shortControl, address.data(), address.size(), kPayload), ErrorInvalid,
        "an IPv6 control buffer shorter than CMSG_LEN(0) must fail EINVAL");
    RequireEmpty(receiver, "a short IPv6 control buffer sent data");
    std::vector<std::uint8_t> hopOptions = BuildControl({{IpProtoIpv6, Ipv6HopOpts, std::vector<std::uint8_t>{59, 1, 0, 0, 0, 0, 0, 0}}});
    RequireFailed(SendControl(sender, hopOptions, address.data(), address.size(), kPayload), ErrorInvalid,
        "IPV6_HOPOPTS with a bad header length must fail EINVAL");
    RequireEmpty(receiver, "a malformed IPV6_HOPOPTS record sent data");
    const int oversized = 256;
    Cmsg oversizedHopLimit{IpProtoIpv6, Ipv6HopLimit, Bytes(&oversized, sizeof(oversized))};
    const int negative = -2;
    Cmsg negativeHopLimit{IpProtoIpv6, Ipv6HopLimit, Bytes(&negative, sizeof(negative))};
    RequireFailed(SendControl(sender, BuildControl({oversizedHopLimit}), address.data(), address.size(), kPayload), ErrorInvalid,
        "IPV6_HOPLIMIT above 255 must fail EINVAL");
    RequireFailed(SendControl(sender, BuildControl({negativeHopLimit}), address.data(), address.size(), kPayload), ErrorInvalid,
        "IPV6_HOPLIMIT below -1 must fail EINVAL");
    const std::vector<std::uint8_t> shortHopLimit(1, 0);
    RequireFailed(SendControl(sender, BuildControl({{IpProtoIpv6, Ipv6HopLimit, shortHopLimit}}), address.data(), address.size(), kPayload),
        ErrorInvalid, "IPV6_HOPLIMIT with a byte payload must fail EINVAL");
    const int minusOne = -1;
    Cmsg noHopLimit{IpProtoIpv6, Ipv6HopLimit, Bytes(&minusOne, sizeof(minusOne))};
    Cmsg noTClass{IpProtoIpv6, Ipv6TClass, Bytes(&minusOne, sizeof(minusOne))};
    Require(SendControl(sender, BuildControl({noHopLimit}), address.data(), address.size(), kPayload) == static_cast<std::int64_t>(kPayload.size),
        "IPV6_HOPLIMIT of -1 must be accepted");
    ReceivePayload(receiver, kPayload, "IPV6_HOPLIMIT of -1 changed the data");
    Require(SendControl(sender, BuildControl({noTClass}), address.data(), address.size(), kPayload) == static_cast<std::int64_t>(kPayload.size),
        "IPV6_TCLASS of -1 must be accepted");
    ReceivePayload(receiver, kPayload, "IPV6_TCLASS of -1 changed the data");
    Cmsg rights{SolSocket, 1, std::vector<std::uint8_t>(4, 0)};
    Require(SendControl(sender, BuildControl({rights}), address.data(), address.size(), kPayload) == static_cast<std::int64_t>(kPayload.size),
        "a SOL_SOCKET control record on IPv6 UDP must be ignored");
    ReceivePayload(receiver, kPayload, "a SOL_SOCKET control record on IPv6 UDP changed the data");
#ifndef _WIN32
    Cmsg validPktinfo{IpProtoIpv6, Ipv6PktInfo, Bytes(pktinfo.data(), pktinfo.size())};
    const int hopLimit = 5;
    Cmsg validHopLimit{IpProtoIpv6, Ipv6HopLimit, Bytes(&hopLimit, sizeof(hopLimit))};
    const int tclass = 0x20;
    Cmsg validTClass{IpProtoIpv6, Ipv6TClass, Bytes(&tclass, sizeof(tclass))};
    const int one = 1;
    Cmsg dontFrag{IpProtoIpv6, Ipv6DontFrag, Bytes(&one, sizeof(one))};
    Require(SendControl(sender, BuildControl({validPktinfo}), address.data(), address.size(), kPayload) == static_cast<std::int64_t>(kPayload.size),
        "IPV6_PKTINFO must send");
    ReceivePayload(receiver, kPayload, "IPV6_PKTINFO changed the data");
    Require(SendControl(sender, BuildControl({validHopLimit}), address.data(), address.size(), kPayload) == static_cast<std::int64_t>(kPayload.size),
        "IPV6_HOPLIMIT must send");
    ReceivePayload(receiver, kPayload, "IPV6_HOPLIMIT changed the data");
    Require(SendControl(sender, BuildControl({validTClass}), address.data(), address.size(), kPayload) == static_cast<std::int64_t>(kPayload.size),
        "IPV6_TCLASS must send");
    ReceivePayload(receiver, kPayload, "IPV6_TCLASS changed the data");
    Require(SendControl(sender, BuildControl({dontFrag}), address.data(), address.size(), kPayload) == static_cast<std::int64_t>(kPayload.size),
        "IPV6_DONTFRAG must send");
    ReceivePayload(receiver, kPayload, "IPV6_DONTFRAG changed the data");
#endif
}

void CheckTcpControl(int client, int accepted) {
    Cmsg rights{SolSocket, 1, std::vector<std::uint8_t>(4, 0)};
    const auto control = BuildControl({rights});
    RequireFailed(SendControl(client, control, nullptr, 0, kPayload), ErrorInvalid,
        "control data on a connected TCP socket must fail EINVAL");
    RequireEmpty(accepted, "a rejected TCP control send delivered data");
    Require(sceNetSend(client, "ok", 2, 0) == 2, "plain TCP send after a rejected control send failed");
    char received[8]{};
    Require(sceNetRecv(accepted, received, sizeof(received), 0) == 2 && std::memcmp(received, "ok", 2) == 0,
        "the TCP peer did not receive only the plain send");
    RequireFailed(SendControl(accepted, control, nullptr, 0, kPayload), ErrorInvalid,
        "control data on an accepted TCP socket must fail EINVAL");
    RequireEmpty(client, "an accepted TCP control send delivered data");
    const Payload empty{"", 0};
    RequireFailed(SendControl(client, control, nullptr, 0, empty), ErrorInvalid,
        "a zero-byte TCP send with control data must fail EINVAL");
    RequireEmpty(accepted, "a zero-byte TCP control send delivered data");
    RequireFailed(SendMessageRaw(client, nullptr, 0, reinterpret_cast<void*>(static_cast<std::uintptr_t>(8)), 20, kPayload),
        ErrorFault, "unreadable control data on TCP must fail EFAULT");
    const std::uint8_t shortControl = 0;
    RequireFailed(SendMessageRaw(client, nullptr, 0, const_cast<std::uint8_t*>(&shortControl), 8, kPayload), ErrorInvalid,
        "a short control buffer on TCP must fail EINVAL");
    const int fresh = sceNetSocket("sendmsg-control-fresh-tcp", 2, 1, 0);
    Require(fresh >= 0, "create fresh TCP socket");
    RequireFailed(SendControl(fresh, control, nullptr, 0, kPayload), ErrorNotConnected,
        "control data on a never-connected TCP socket must fail ENOTCONN");
    Require(sceNetSocketClose(fresh) == 0, "close fresh TCP socket");
    Require(sceNetShutdown(client, 1) == 0, "shut the TCP send side");
    RequireFailed(SendControl(client, control, nullptr, 0, kPayload), 32,
        "control data on a TCP socket shut for sending must fail EPIPE");
    RequireFailed(SendControl(12345, control, nullptr, 0, kPayload), ErrorBadDescriptor,
        "control data on an unknown descriptor must fail EBADF");
}

}

std::array<std::uint8_t, 28> MappedAddress(const std::array<std::uint8_t, 16>& address) {
    std::array<std::uint8_t, 28> mapped{};
    mapped[0] = 28;
    mapped[1] = 28;
    mapped[2] = address[2];
    mapped[3] = address[3];
    mapped[18] = 0xff;
    mapped[19] = 0xff;
    mapped[20] = 127;
    mapped[23] = 1;
    return mapped;
}

void CheckMappedBoundSource(int receiver, const std::array<std::uint8_t, 16>& address) {
    auto mapped = MappedAddress(address);
    const int sender = sceNetSocket("sendmsg-control-mapped-bound", 28, 2, 17);
    Require(sender >= 0, "create mapped-bound sender");
    const int off = 0;
    Require(sceNetSetsockopt(sender, IpProtoIpv6, Ipv6V6Only, &off, sizeof(off)) == 0, "clear IPV6_V6ONLY");
    std::array<std::uint8_t, 28> local = mapped;
    local[2] = 0;
    local[3] = 0;
    Require(sceNetBind_nid_postfix(sender, local.data(), local.size()) == 0, "bind mapped local sender");
    const std::array<std::uint8_t, 4> loopback{127, 0, 0, 1};
    Cmsg source{IpProtoIp, IpSendSourceAddress, Bytes(loopback.data(), loopback.size())};
    RequireFailed(SendControl(sender, BuildControl({source}), mapped.data(), mapped.size(), kPayload), ErrorInvalid,
        "IP_SENDSRCADDR on a socket bound to a mapped local address must fail EINVAL");
    RequireEmpty(receiver, "a rejected IP_SENDSRCADDR on a mapped-bound socket sent data");
    Require(sceNetSocketClose(sender) == 0, "close mapped-bound sender");
}

#ifndef _WIN32
void CheckMappedControl(int receiver, const std::array<std::uint8_t, 16>& address) {
    auto mapped = MappedAddress(address);
    const int sender = sceNetSocket("sendmsg-control-mapped", 28, 2, 17);
    Require(sender >= 0, "create dual-stack sender");
    const int off = 0;
    Require(sceNetSetsockopt(sender, IpProtoIpv6, Ipv6V6Only, &off, sizeof(off)) == 0, "clear IPV6_V6ONLY");
    std::array<std::uint8_t, 28> wildcard{};
    wildcard[0] = 28;
    wildcard[1] = 28;
    Require(sceNetBind_nid_postfix(sender, wildcard.data(), wildcard.size()) == 0, "bind wildcard IPv6 sender");
    Cmsg tos{IpProtoIp, IpTypeOfService, std::vector<std::uint8_t>{0x20}};
    Require(SendControl(sender, BuildControl({tos}), mapped.data(), mapped.size(), kPayload) == static_cast<std::int64_t>(kPayload.size),
        "IP_TOS on an IPv4-mapped IPv6 send must send");
    ReceivePayload(receiver, kPayload, "IP_TOS on an IPv4-mapped IPv6 send changed the data");
    const std::array<std::uint8_t, 4> loopback{127, 0, 0, 1};
    Cmsg source{IpProtoIp, IpSendSourceAddress, Bytes(loopback.data(), loopback.size())};
    Require(SendControl(sender, BuildControl({source}), mapped.data(), mapped.size(), kPayload) == static_cast<std::int64_t>(kPayload.size),
        "IP_SENDSRCADDR on a wildcard-bound IPv4-mapped send must send");
    ReceivePayload(receiver, kPayload, "IP_SENDSRCADDR on an IPv4-mapped send changed the data");
    Require(sceNetConnect(sender, mapped.data(), mapped.size()) == 0, "connect dual-stack sender to the mapped address");
    Require(SendControl(sender, BuildControl({tos}), nullptr, 0, kPayload) == static_cast<std::int64_t>(kPayload.size),
        "IP_TOS on a connected IPv4-mapped IPv6 send must send");
    ReceivePayload(receiver, kPayload, "IP_TOS on a connected IPv4-mapped IPv6 send changed the data");
    Require(sceNetSocketClose(sender) == 0, "close dual-stack sender");
}
#endif

int main() {
    Require(sceNetInit_nid_postfix() == 0, "sceNetInit failed");
    const int receiver = sceNetSocket("sendmsg-control-receiver", 2, 2, 17);
    const int sender = sceNetSocket("sendmsg-control-sender", 2, 2, 17);
    Require(receiver >= 0 && sender >= 0, "create IPv4 datagram sockets");
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(receiver, address.data(), address.size()) == 0, "bind IPv4 receiver");
    std::uint32_t addressLength = address.size();
    Require(sceNetGetsockname(receiver, address.data(), &addressLength) == 0 && addressLength == address.size(), "get IPv4 receiver address");
    const int timeout = 100000;
    Require(sceNetSetsockopt(receiver, SolSocket, 0x1106, &timeout, sizeof(timeout)) == 0, "set IPv4 receive timeout");
    const int wildcard = sceNetSocket("sendmsg-control-wildcard", 2, 2, 17);
    std::array<std::uint8_t, 16> wildcardAddress{16, 2, 0, 0, 0, 0, 0, 0};
    Require(wildcard >= 0 && sceNetBind_nid_postfix(wildcard, wildcardAddress.data(), wildcardAddress.size()) == 0, "bind wildcard sender");
    const int bound = sceNetSocket("sendmsg-control-bound", 2, 2, 17);
    std::array<std::uint8_t, 16> boundAddress{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bound >= 0 && sceNetBind_nid_postfix(bound, boundAddress.data(), boundAddress.size()) == 0, "bind source sender");
    std::uint32_t boundLength = boundAddress.size();
    Require(sceNetGetsockname(bound, boundAddress.data(), &boundLength) == 0 && (boundAddress[2] != 0 || boundAddress[3] != 0),
        "get bound sender address");
    CheckGenericControl(sender, receiver, address);
    CheckIpv4Control(sender, receiver, bound, wildcard, address);
    const int listener = sceNetSocket("sendmsg-control-listener", 2, 1, 0);
    std::array<std::uint8_t, 16> listenAddress{16, 2, 0, 0, 127, 0, 0, 1};
    Require(listener >= 0 && sceNetBind_nid_postfix(listener, listenAddress.data(), listenAddress.size()) == 0, "bind TCP listener");
    std::uint32_t listenLength = listenAddress.size();
    Require(sceNetGetsockname(listener, listenAddress.data(), &listenLength) == 0 && sceNetListen(listener, 1) == 0, "listen on TCP");
    const int client = sceNetSocket("sendmsg-control-client", 2, 1, 0);
    Require(client >= 0 && sceNetConnect(client, listenAddress.data(), listenAddress.size()) == 0, "connect TCP client");
    const int accepted = sceNetAccept(listener, nullptr, nullptr);
    Require(accepted >= 0 && sceNetSocketClose(listener) == 0, "accept TCP connection");
    CheckTcpControl(client, accepted);
    Require(sceNetSocketClose(client) == 0 && sceNetSocketClose(accepted) == 0, "close TCP sockets");
    const int receiver6 = sceNetSocket("sendmsg-control-receiver6", 28, 2, 17);
    const int sender6 = sceNetSocket("sendmsg-control-sender6", 28, 2, 17);
    Require(receiver6 >= 0 && sender6 >= 0, "create IPv6 datagram sockets");
    std::array<std::uint8_t, 28> address6{28, 28};
    Require(sceNetInetPton(28, "::1", address6.data() + 8) == 1, "convert IPv6 loopback");
    Require(sceNetBind_nid_postfix(receiver6, address6.data(), address6.size()) == 0, "bind IPv6 receiver");
    std::uint32_t addressLength6 = address6.size();
    Require(sceNetGetsockname(receiver6, address6.data(), &addressLength6) == 0 && addressLength6 == address6.size(), "get IPv6 receiver address");
    Require(sceNetSetsockopt(receiver6, SolSocket, 0x1106, &timeout, sizeof(timeout)) == 0, "set IPv6 receive timeout");
    CheckIpv6Control(sender6, receiver6, address6);
    CheckMappedBoundSource(receiver, address);
#ifndef _WIN32
    CheckMappedControl(receiver, address);
#endif
    Require(sceNetSocketClose(receiver6) == 0 && sceNetSocketClose(sender6) == 0, "close IPv6 datagram sockets");
    Require(sceNetSocketClose(receiver) == 0 && sceNetSocketClose(sender) == 0 &&
        sceNetSocketClose(bound) == 0 && sceNetSocketClose(wildcard) == 0, "close IPv4 datagram sockets");
    std::puts("guest net sendmsg control tests passed");
    return 0;
}
