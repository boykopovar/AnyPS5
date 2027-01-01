#include "GuardedBuffer.hpp"
#include "prx/libSceLibcInternal/include/Api.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

static void Require(bool condition) {
    if (!condition) {
        std::fprintf(stderr, "inet6 rthdr check failed\n");
        std::abort();
    }
}

template <typename Action>
static bool Faults(Action action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

static void CheckUnreadableHeaders() {
    auto* const unmapped = reinterpret_cast<GuestCmsghdr*>(std::uintptr_t{0x10});
    auto* const wrapping = reinterpret_cast<GuestCmsghdr*>(UINTPTR_MAX - 7);
    for (GuestCmsghdr* const cmsg : {static_cast<GuestCmsghdr*>(nullptr), unmapped, wrapping}) {
        Require(Faults([&] { inet6_rthdr_lasthop_nid_postfix(cmsg, 0); }));
        Require(Faults([&] { inet6_rthdr_segments_nid_postfix(cmsg); }));
        Require(Faults([&] { inet6_rthdr_getaddr_nid_postfix(cmsg, 1); }));
        Require(Faults([&] { inet6_rthdr_getflags_nid_postfix(cmsg, 0); }));
    }
}

static void CheckHeaderFields() {
    alignas(16) std::uint8_t control[64] = {};
    auto* const cmsg = reinterpret_cast<GuestCmsghdr*>(control);
    auto* const rthdr = reinterpret_cast<GuestRthdr*>(control + 16);
    rthdr->ip6r_len = 4;
    rthdr->ip6r_segleft = 2;
    Require(inet6_rthdr_lasthop_nid_postfix(cmsg, 0) == 0);
    Require(inet6_rthdr_lasthop_nid_postfix(cmsg, 1) == -1);
    Require(inet6_rthdr_segments_nid_postfix(cmsg) == 2);
    Require(inet6_rthdr_getaddr_nid_postfix(cmsg, 2) == reinterpret_cast<GuestInAddr6*>(control + 40));
    Require(inet6_rthdr_getflags_nid_postfix(cmsg, 2) == 0);
    Require(inet6_rthdr_getflags_nid_postfix(cmsg, 3) == -1);
    rthdr->ip6r_segleft = 24;
    Require(inet6_rthdr_lasthop_nid_postfix(cmsg, 0) == -1);
    rthdr->ip6r_len = 3;
    Require(inet6_rthdr_segments_nid_postfix(cmsg) == -1);
    Require(inet6_rthdr_getaddr_nid_postfix(cmsg, 1) == nullptr);
    rthdr->ip6r_len = 4;
    rthdr->ip6r_segleft = 2;
    rthdr->ip6r_type = 1;
    Require(inet6_rthdr_lasthop_nid_postfix(cmsg, 0) == -1);
    Require(inet6_rthdr_segments_nid_postfix(cmsg) == -1);
    Require(inet6_rthdr_getaddr_nid_postfix(cmsg, 1) == nullptr);
    Require(inet6_rthdr_getflags_nid_postfix(cmsg, 0) == -1);
}

static void CheckInaccessibleBuffers() {
    const GuestInAddr6 address{{7}};
    alignas(16) std::uint8_t header[128] = {};
    auto* const cmsg = reinterpret_cast<GuestCmsghdr*>(header);
    for (void* const bad : {static_cast<void*>(nullptr), reinterpret_cast<void*>(std::uintptr_t{0x10}), reinterpret_cast<void*>(UINTPTR_MAX - 3)}) {
        auto* const badAddress = static_cast<const GuestInAddr6*>(bad);
        Require(Faults([&] { inet6_rthdr_init_nid_postfix(bad, 0); }));
        Require(Faults([&] { inet6_rthdr_add_nid_postfix(static_cast<GuestCmsghdr*>(bad), &address, 0); }));
        Require(Faults([&] { inet6_rthdr_add_nid_postfix(cmsg, badAddress, 0); }));
        Require(Faults([&] { inet6_rth_init_nid_postfix(bad, 40, 0, 2); }));
        Require(Faults([&] { inet6_rth_add_nid_postfix(bad, &address); }));
        Require(Faults([&] { inet6_rth_reverse_nid_postfix(bad, header); }));
        Require(Faults([&] { inet6_rth_reverse_nid_postfix(header, bad); }));
        Require(Faults([&] { inet6_rth_segments_nid_postfix(bad); }));
        Require(Faults([&] { inet6_rth_getaddr_nid_postfix(bad, 0); }));
    }
    Require(inet6_rth_init_nid_postfix(header, 40, 0, 2) == header);
    Require(Faults([&] { inet6_rth_add_nid_postfix(header, nullptr); }) && header[3] == 0);
}

static void CheckGuardedBuffers() {
    const GuestInAddr6 address{{7}};
    GuardedBuffer exact;
    auto* const header = exact.At(40);
    Require(inet6_rth_init_nid_postfix(header, 40, 0, 2) == header);
    const GuestInAddr6 second{{9}};
    Require(inet6_rth_add_nid_postfix(header, &address) == 0 && inet6_rth_add_nid_postfix(header, &second) == 0);
    Require(inet6_rth_reverse_nid_postfix(header, header) == 0 && inet6_rth_segments_nid_postfix(header) == 2);
    Require(std::memcmp(header + 8, &second, sizeof(second)) == 0 && std::memcmp(header + 24, &address, sizeof(address)) == 0);
    GuardedBuffer truncated;
    auto* const partial = truncated.At(24);
    std::memcpy(partial, header, 24);
    alignas(16) std::uint8_t reversed[40] = {};
    Require(Faults([&] { inet6_rth_reverse_nid_postfix(partial, reversed); }) && reversed[1] == 0);
    Require(Faults([&] { inet6_rth_init_nid_postfix(partial, 40, 0, 2); }));
    std::uint8_t kept[24];
    std::memcpy(kept, partial, sizeof(kept));
    header[4] = 0x5a;
    Require(Faults([&] { inet6_rth_reverse_nid_postfix(header, partial); }) && std::memcmp(partial, kept, sizeof(kept)) == 0);
    header[4] = 0;

    GuardedBuffer large;
    auto* const whole = large.Front();
    std::uint8_t expected[2040] = {};
    expected[1] = 254;
    Require(inet6_rth_init_nid_postfix(whole, 2041, 0, 127) == whole);
    Require(std::memcmp(whole, expected, sizeof(expected)) == 0 && whole[2040] == 0 && whole[2041] == 0xa5);

    alignas(16) std::uint8_t control[64];
    std::memset(control, 0xee, sizeof(control));
    Require(inet6_rthdr_init_nid_postfix(control, 1) == nullptr);
    Require(control[0] == 0xee && control[4] == 41 && control[8] == 51 && control[12] == 0xee && control[16] == 0xee);

    std::memset(control, 0, sizeof(control));
    auto* const cmsg = reinterpret_cast<GuestCmsghdr*>(control);
    Require(inet6_rthdr_init_nid_postfix(control, 0) == cmsg);
    Require(inet6_rthdr_add_nid_postfix(cmsg, reinterpret_cast<const GuestInAddr6*>(control + 8), 0) == 0);
    Require(control[19] == 1 && control[35] == 1);
}

int main() {
    CheckHeaderFields();
    CheckUnreadableHeaders();
    CheckInaccessibleBuffers();
    CheckGuardedBuffers();
    Require(inet6_rth_space_nid_postfix(0, 2) == 40);
    Require(inet6_rth_space_nid_postfix(0, 128) == 0);
    Require(inet6_rth_space_nid_postfix(1, 2) == 0);
    Require(inet6_rthdr_space_nid_postfix(0, 1) == 40);
    Require(inet6_rthdr_space_nid_postfix(0, 0) == 0);
    Require(inet6_rthdr_space_nid_postfix(0, 24) == 0);

    alignas(16) std::uint8_t buffer[128];
    std::memset(buffer, 0xee, sizeof(buffer));
    Require(inet6_rth_init_nid_postfix(buffer, 40, 0, 2) == buffer);
    Require(buffer[1] == 4 && buffer[2] == 0 && buffer[3] == 0);
    Require(inet6_rth_init_nid_postfix(buffer, 16, 0, 2) == nullptr);

    GuestInAddr6 first{{1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1}};
    GuestInAddr6 second{{2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2}};
    GuestInAddr6 third{{3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3}};
    Require(inet6_rth_add_nid_postfix(buffer, &first) == 0);
    Require(inet6_rth_add_nid_postfix(buffer, &second) == 0);
    Require(inet6_rth_add_nid_postfix(buffer, &third) == -1);
    Require(buffer[3] == 2);
    Require(std::memcmp(buffer + 8, first.s6_addr, 16) == 0);
    Require(inet6_rth_segments_nid_postfix(buffer) == 2);
    Require(inet6_rth_getaddr_nid_postfix(buffer, 1) == reinterpret_cast<GuestInAddr6*>(buffer + 24));
    Require(inet6_rth_getaddr_nid_postfix(buffer, 2) == nullptr);

    alignas(16) std::uint8_t reversed[128];
    std::memset(reversed, 0, sizeof(reversed));
    Require(inet6_rth_reverse_nid_postfix(buffer, reversed) == 0);
    Require(reversed[3] == 2);
    Require(std::memcmp(reversed + 8, second.s6_addr, 16) == 0);
    Require(std::memcmp(reversed + 24, first.s6_addr, 16) == 0);

    alignas(16) std::uint8_t control[128];
    std::memset(control, 0, sizeof(control));
    auto* cmsg = inet6_rthdr_init_nid_postfix(control, 0);
    Require(cmsg != nullptr && cmsg->cmsg_len == 24 && cmsg->cmsg_level == 41 && cmsg->cmsg_type == 51);
    Require(inet6_rthdr_add_nid_postfix(cmsg, &first, 0) == 0);
    Require(cmsg->cmsg_len == 40);
    Require(inet6_rthdr_segments_nid_postfix(cmsg) == 1);
    Require(inet6_rthdr_getaddr_nid_postfix(cmsg, 1) == reinterpret_cast<GuestInAddr6*>(control + 24));
    Require(inet6_rthdr_getaddr_nid_postfix(cmsg, 0) == nullptr);
    Require(inet6_rthdr_getaddr_nid_postfix(cmsg, 2) == nullptr);
    Require(inet6_rthdr_getflags_nid_postfix(cmsg, 0) == 0);
    Require(inet6_rthdr_add_nid_postfix(cmsg, &second, 1) == -1);
    return 0;
}
