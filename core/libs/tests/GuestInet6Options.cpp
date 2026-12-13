#include "prx/libSceLibcInternal/include/Api.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static void Check(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "GuestInet6Options.cpp:%d: requirement failed\n", line);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

int main() {
    Require(inet6_option_space_nid_postfix(0) == 24);
    Require(inet6_option_space_nid_postfix(6) == 24);
    Require(inet6_option_space_nid_postfix(7) == 32);

    alignas(16) std::uint8_t buffer[64];
    std::memset(buffer, 0, sizeof(buffer));
    GuestCmsghdr* cmsg = nullptr;
    Require(inet6_option_init_nid_postfix(buffer, &cmsg, 49) == 0);
    Require(cmsg == reinterpret_cast<GuestCmsghdr*>(buffer));
    Require(cmsg->cmsg_len == 16 && cmsg->cmsg_level == 41 && cmsg->cmsg_type == 49);
    Require(inet6_option_init_nid_postfix(buffer, &cmsg, 7) == -1);

    const std::uint8_t option[4] = {0x05, 0x02, 0x00, 0x00};
    Require(inet6_option_append_nid_postfix(cmsg, option, 1, 0) == 0);
    Require(cmsg->cmsg_len == 24);
    Require(buffer[1] == 0);
    Require(std::memcmp(&buffer[18], option, sizeof(option)) == 0);
    Require(buffer[22] == 0x01 && buffer[23] == 0x00);

    std::uint8_t* tptr = nullptr;
    Require(inet6_option_next_nid_postfix(cmsg, &tptr) == 0);
    Require(tptr == &buffer[18]);
    Require(inet6_option_next_nid_postfix(cmsg, &tptr) == 0);
    Require(tptr == &buffer[22]);
    Require(inet6_option_next_nid_postfix(cmsg, &tptr) == -1);
    Require(tptr == nullptr);

    tptr = nullptr;
    Require(inet6_option_find_nid_postfix(cmsg, &tptr, 5) == 0);
    Require(tptr == &buffer[18]);

    std::uint8_t extbuf[16];
    std::memset(extbuf, 0, sizeof(extbuf));
    Require(inet6_opt_init_nid_postfix(extbuf, 8) == 2);
    Require(extbuf[1] == 0);
    void* data = nullptr;
    Require(inet6_opt_append_nid_postfix(extbuf, 8, 2, 0x05, 2, 1, &data) == 6);
    Require(data == &extbuf[4]);
    const std::uint8_t value[2] = {0xaa, 0xbb};
    Require(inet6_opt_set_val_nid_postfix(data, 0, const_cast<std::uint8_t*>(value), 2) == 2);
    Require(inet6_opt_finish_nid_postfix(extbuf, 8, 6) == 8);
    Require(extbuf[6] == 0x01 && extbuf[7] == 0x00);

    std::uint8_t type = 0;
    std::uint32_t length = 0;
    void* found = nullptr;
    Require(inet6_opt_next_nid_postfix(extbuf, 8, 0, &type, &length, &found) == 6);
    Require(type == 0x05 && length == 2 && found == &extbuf[4]);
    found = nullptr;
    Require(inet6_opt_find_nid_postfix(extbuf, 8, 0, 0x05, &length, &found) == 6);
    Require(found == &extbuf[4]);
    Require(inet6_opt_find_nid_postfix(extbuf, 8, 0, 0x09, &length, &found) == -1);
    Require(found == nullptr);

    std::uint8_t out[2] = {};
    Require(inet6_opt_get_val_nid_postfix(data, 0, out, 2) == 2);
    Require(out[0] == 0xaa && out[1] == 0xbb);

    alignas(16) std::uint8_t alloc[64];
    std::memset(alloc, 0xa5, sizeof(alloc));
    GuestCmsghdr* allocCmsg = nullptr;
    Require(inet6_option_init_nid_postfix(alloc, &allocCmsg, 49) == 0 && allocCmsg->cmsg_len == 16);
    Require(inet6_option_alloc_nid_postfix(allocCmsg, 4, 3, 0) == nullptr);
    Require(inet6_option_alloc_nid_postfix(allocCmsg, 4, 4, -1) == nullptr);
    Require(inet6_option_alloc_nid_postfix(allocCmsg, 4, 4, 8) == nullptr);
    Require(allocCmsg->cmsg_len == 16 && alloc[16] == 0xa5 && alloc[17] == 0xa5);

    auto* allocExtension = reinterpret_cast<GuestIp6Ext*>(alloc + 16);
    std::uint8_t* first = inet6_option_alloc_nid_postfix(allocCmsg, 4, 4, 0);
    Require(first == alloc + 20);
    Require(allocCmsg->cmsg_len == 24 && allocExtension->ip6e_len == 0);
    Require(alloc[18] == 0x01 && alloc[19] == 0x00);
    Require(alloc[24] == 0xa5);
    first[0] = 0x05;
    first[3] = 0xff;
    Require(alloc[20] == 0x05 && alloc[23] == 0xff);

    std::uint8_t* second = inet6_option_alloc_nid_postfix(allocCmsg, 4, 4, 0);
    Require(second == alloc + 24);
    Require(allocCmsg->cmsg_len == 32 && allocExtension->ip6e_len == 1);
    Require(alloc[28] == 0x01 && alloc[29] == 0x02 && alloc[30] == 0x00 && alloc[31] == 0x00);
    Require(alloc[32] == 0xa5);

    alignas(16) std::uint8_t aligned[64];
    std::memset(aligned, 0xa5, sizeof(aligned));
    GuestCmsghdr* alignedCmsg = nullptr;
    Require(inet6_option_init_nid_postfix(aligned, &alignedCmsg, 49) == 0);
    std::uint8_t* alignedFirst = inet6_option_alloc_nid_postfix(alignedCmsg, 4, 8, 0);
    Require(alignedFirst == aligned + 24 && (alignedFirst - (aligned + 16)) % 8 == 0);
    Require(aligned[18] == 0x01 && aligned[19] == 0x04);
    Require(aligned[20] == 0x00 && aligned[21] == 0x00 && aligned[22] == 0x00 && aligned[23] == 0x00);
    Require(aligned[28] == 0x01 && aligned[29] == 0x02);

    alignas(16) std::uint8_t shifted[64];
    std::memset(shifted, 0xa5, sizeof(shifted));
    GuestCmsghdr* shiftedCmsg = nullptr;
    Require(inet6_option_init_nid_postfix(shifted, &shiftedCmsg, 49) == 0);
    std::uint8_t* shiftedFirst = inet6_option_alloc_nid_postfix(shiftedCmsg, 4, 8, 2);
    Require(shiftedFirst == shifted + 18 && (shiftedFirst - (shifted + 16)) % 8 == 2);
    Require(shifted[18] == 0xa5 && shifted[21] == 0xa5);
    Require(shifted[22] == 0x01 && shifted[23] == 0x00);
    return 0;
}
