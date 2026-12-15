#include "prx/libSceLibcInternal/include/Api.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool condition) {
    if (!condition) {
        std::fprintf(stderr, "inet6 options check failed\n");
        std::abort();
    }
}

static std::size_t PageBytes() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

static std::uint8_t* AllocatePages(std::size_t bytes) {
#ifdef _WIN32
    void* pages = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(pages != nullptr);
#else
    void* pages = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(pages != MAP_FAILED);
#endif
    return static_cast<std::uint8_t*>(pages);
}

static void ProtectPages(std::uint8_t* pages, std::size_t bytes, bool readable) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(pages, bytes, readable ? PAGE_READONLY : PAGE_NOACCESS, &previous) != 0);
#else
    Require(mprotect(pages, bytes, readable ? PROT_READ : PROT_NONE) == 0);
#endif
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

static void CheckValueCopies(int only) {
    const auto selected = [only](int number) { return only == 0 || only == number; };
    const std::size_t page = PageBytes();
    std::uint8_t* const none = AllocatePages(page * 2);
    ProtectPages(none + page, page, false);
    std::uint8_t* const frozen = AllocatePages(page * 2);
    ProtectPages(frozen + page, page, true);
    std::uint8_t good[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

    if (selected(1)) Require(Faults([&] { inet6_opt_set_val_nid_postfix(good, 0, none + page, 4); }));
    if (selected(2)) Require(Faults([&] { inet6_opt_set_val_nid_postfix(frozen + page, 0, good, 4); }));
    if (selected(3)) Require(Faults([&] { inet6_opt_set_val_nid_postfix(good, 0, none + page - 2, 4); }));
    if (selected(4)) Require(Faults([&] { inet6_opt_set_val_nid_postfix(frozen + page - 2, 0, good, 4); }));
    if (selected(5)) Require(Faults([&] { inet6_opt_get_val_nid_postfix(none + page, 0, good, 4); }));
    if (selected(6)) Require(Faults([&] { inet6_opt_get_val_nid_postfix(good, 0, frozen + page, 4); }));
    if (selected(7)) Require(Faults([&] { inet6_opt_get_val_nid_postfix(none + page - 2, 0, good, 4); }));
    if (selected(8)) Require(Faults([&] { inet6_opt_get_val_nid_postfix(good, 0, frozen + page - 2, 4); }));
    if (selected(9)) {
        Require(Faults([&] { inet6_opt_set_val_nid_postfix(nullptr, 0, good, 4); }));
        Require(Faults([&] { inet6_opt_set_val_nid_postfix(good, 0, nullptr, 4); }));
        Require(Faults([&] { inet6_opt_get_val_nid_postfix(nullptr, 0, good, 4); }));
        Require(Faults([&] { inet6_opt_get_val_nid_postfix(good, 0, nullptr, 4); }));
    }
    if (selected(10)) {
        Require(inet6_opt_set_val_nid_postfix(none + page, 7, none + page, 0) == 7);
        Require(inet6_opt_get_val_nid_postfix(none + page, 7, none + page, 0) == 7);
    }
    if (selected(11)) {
        std::uint8_t big[9000];
        std::uint8_t back[9000];
        for (std::size_t i = 0; i < sizeof(big); ++i) big[i] = static_cast<std::uint8_t>(i * 7 + 3);
        std::uint8_t store[9100] = {};
        Require(inet6_opt_set_val_nid_postfix(store, 5, big, sizeof(big)) == 5 + static_cast<int>(sizeof(big)));
        Require(std::memcmp(store + 5, big, sizeof(big)) == 0);
        Require(inet6_opt_get_val_nid_postfix(store, 5, back, sizeof(back)) == 5 + static_cast<int>(sizeof(back)));
        Require(std::memcmp(back, big, sizeof(big)) == 0);
    }
}

static void CheckOptionWrites(int only) {
    const auto selected = [only](int number) { return only == 0 || only == number; };
    const std::size_t page = PageBytes();
    std::uint8_t* const frozen = AllocatePages(page * 2);
    ProtectPages(frozen + page, page, true);
    std::uint8_t* const guarded = AllocatePages(page * 2);
    ProtectPages(guarded, page, false);
    std::uint8_t good[32] = {};
    void* data = nullptr;

    if (selected(12)) Require(Faults([&] { inet6_opt_init_nid_postfix(frozen + page, 8); }));
    if (selected(13)) Require(inet6_opt_init_nid_postfix(nullptr, 0) == 2 && inet6_opt_init_nid_postfix(nullptr, 5) == 2);
    if (selected(14)) Require(Faults([&] { inet6_opt_append_nid_postfix(frozen + page, 16, 0, 5, 4, 4, &data); }));
    if (selected(15)) Require(Faults([&] { inet6_opt_append_nid_postfix(good, 32, 0, 5, 4, 4, nullptr); }));
    if (selected(16)) Require(Faults([&] { inet6_opt_append_nid_postfix(good, 32, 0, 5, 4, 4, reinterpret_cast<void**>(frozen + page)); }));
    if (selected(17)) Require(Faults([&] { inet6_opt_append_nid_postfix(frozen + page - 1, 16, 0, 5, 4, 4, &data); }));
    if (selected(18)) Require(inet6_opt_append_nid_postfix(nullptr, 0, 0, 5, 4, 4, nullptr) == 8);
    if (selected(19)) Require(Faults([&] { inet6_opt_finish_nid_postfix(frozen + page, 8, 3); }));
    if (selected(20)) Require(Faults([&] { inet6_opt_finish_nid_postfix(frozen + page - 4, 8, 3); }));
    if (selected(21)) Require(Faults([&] { inet6_opt_finish_nid_postfix(guarded + page, 8, -3); }));
    if (selected(22)) Require(inet6_opt_finish_nid_postfix(nullptr, 0, 3) == 8 && inet6_opt_finish_nid_postfix(nullptr, 0, 0) == 0);
    if (selected(24)) {
        std::uint8_t storage[64];
        std::memset(storage, 0xEE, sizeof(storage));
        void* appended = nullptr;
        Require(inet6_opt_append_nid_postfix(storage + 32, 32, -11, 5, 8, 8, &appended) == 8);
        Require(storage[20] == 0xEE && storage[21] == 1 && storage[22] == 7 && storage[23] == 0 && storage[29] == 0);
        Require(storage[30] == 5 && storage[31] == 8 && appended == &storage[32] && storage[32] == 0xEE);
    }
    if (selected(23)) {
        std::uint8_t ext[16];
        std::memset(ext, 0xEE, sizeof(ext));
        int offset = inet6_opt_init_nid_postfix(ext, sizeof(ext));
        Require(offset == 2 && ext[1] == 1);
        offset = inet6_opt_append_nid_postfix(ext, sizeof(ext), offset, 5, 4, 4, &data);
        Require(offset == 8 && data == &ext[4] && ext[2] == 5 && ext[3] == 4);
        offset = inet6_opt_finish_nid_postfix(ext, sizeof(ext), offset + 4);
        Require(offset == 16 && ext[12] == 1 && ext[13] == 2 && ext[14] == 0 && ext[15] == 0);
    }
}

static void CheckOptionReads(int only) {
    const auto selected = [only](int number) { return only == 0 || only == number; };
    const std::size_t page = PageBytes();
    std::uint8_t* const none = AllocatePages(page * 2);
    ProtectPages(none + page, page, false);
    std::uint8_t* const frozen = AllocatePages(page * 2);
    ProtectPages(frozen + page, page, true);
    std::uint8_t* const guarded = AllocatePages(page * 2);
    ProtectPages(guarded, page, false);
    const std::uint8_t header[16] = {0, 1, 5, 2, 0xAA, 0xBB, 1, 2, 0, 0, 7, 0, 1, 2, 0, 0};
    const std::uint8_t pads[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    std::uint8_t good[16];
    std::memcpy(good, header, sizeof(good));
    std::uint8_t type = 0xEE;
    std::uint32_t length = 0xEEEEEEEE;
    void* data = reinterpret_cast<void*>(0x1234);

    if (selected(25)) Require(Faults([&] { inet6_opt_next_nid_postfix(none + page, 8, 0, &type, &length, &data); }));
    if (selected(26)) {
        none[page - 1] = 5;
        Require(Faults([&] { inet6_opt_next_nid_postfix(none + page - 3, 8, 0, &type, &length, &data); }));
    }
    if (selected(27)) Require(Faults([&] { inet6_opt_next_nid_postfix(good, 16, 0, reinterpret_cast<std::uint8_t*>(frozen + page), &length, &data); }));
    if (selected(28)) Require(Faults([&] { inet6_opt_next_nid_postfix(good, 16, 0, &type, reinterpret_cast<std::uint32_t*>(frozen + page), &data); }));
    if (selected(29)) Require(Faults([&] { inet6_opt_next_nid_postfix(good, 16, 0, &type, &length, nullptr); }));
    if (selected(30)) {
        std::uint8_t padded[8];
        std::memcpy(padded, pads, sizeof(padded));
        Require(inet6_opt_next_nid_postfix(padded, 8, 0, &type, &length, &data) == -1 && data == nullptr);
        Require(Faults([&] { inet6_opt_next_nid_postfix(padded, 8, 0, &type, &length, reinterpret_cast<void**>(frozen + page)); }));
    }
    if (selected(31)) Require(Faults([&] { inet6_opt_next_nid_postfix(nullptr, 8, 0, &type, &length, &data); }));
    if (selected(32)) {
        Require(inet6_opt_next_nid_postfix(none + page, 0, 0, nullptr, nullptr, nullptr) == -1);
        Require(inet6_opt_next_nid_postfix(none + page, 5, 0, nullptr, nullptr, nullptr) == -1);
        Require(inet6_opt_find_nid_postfix(none + page, 0, 0, 5, nullptr, nullptr) == -1);
        Require(inet6_opt_find_nid_postfix(none + page, 12, 0, 5, nullptr, nullptr) == -1);
    }
    if (selected(33)) Require(Faults([&] { inet6_opt_find_nid_postfix(none + page, 8, 0, 5, &length, &data); }));
    if (selected(34)) Require(Faults([&] { inet6_opt_find_nid_postfix(good, 16, 0, 5, reinterpret_cast<std::uint32_t*>(frozen + page), &data); }));
    if (selected(35)) Require(Faults([&] { inet6_opt_find_nid_postfix(good, 16, 0, 9, &length, nullptr); }));
    if (selected(36)) {
        Require(inet6_opt_next_nid_postfix(good, 16, 0, &type, &length, &data) == 6 && type == 5 && length == 2 && data == &good[4]);
        Require(good[4] == 0xAA && good[5] == 0xBB);
        Require(inet6_opt_next_nid_postfix(good, 16, 6, &type, &length, &data) == 12 && type == 7 && length == 0 && data == &good[12]);
        data = &good[0];
        Require(inet6_opt_next_nid_postfix(good, 16, 12, &type, &length, &data) == -1 && data == nullptr);
        Require(inet6_opt_find_nid_postfix(good, 16, 0, 7, &length, &data) == 12 && length == 0 && data == &good[12]);
        Require(inet6_opt_find_nid_postfix(good, 16, 0, 5, &length, &data) == 6 && length == 2 && data == &good[4]);
        data = &good[0];
        Require(inet6_opt_find_nid_postfix(good, 16, 0, 9, &length, &data) == -1 && data == nullptr);
    }
    if (selected(37)) Require(Faults([&] { inet6_opt_next_nid_postfix(guarded + page, 8, -4, &type, &length, &data); }));
    if (selected(38)) {
        alignas(16) std::uint8_t buffer[64];
        std::memset(buffer, 0, sizeof(buffer));
        GuestCmsghdr* cmsg = nullptr;
        Require(inet6_option_init_nid_postfix(buffer, &cmsg, 49) == 0);
        const std::uint8_t option[4] = {0x05, 0x02, 0x00, 0x00};
        Require(inet6_option_append_nid_postfix(cmsg, option, 1, 0) == 0);
        std::uint8_t* cursor = nullptr;
        Require(inet6_option_find_nid_postfix(cmsg, &cursor, 5) == 0 && cursor == buffer + 18);
        Require(inet6_option_find_nid_postfix(cmsg, &cursor, 5) == -1 && cursor == nullptr);
        cursor = nullptr;
        Require(inet6_option_next_nid_postfix(cmsg, &cursor) == 0 && cursor == buffer + 18 && cursor[0] == 0x05);
    }
}

int main(int argc, char** argv) {
    if (argc > 1) {
        char* end = nullptr;
        const long selector = std::strtol(argv[1], &end, 10);
        if (end == argv[1] || *end != 0 || selector < 0 || selector > 38) {
            std::fprintf(stderr, "inet6 options: the case selector must be 0 to 38\n");
            return 2;
        }
        CheckValueCopies(static_cast<int>(selector));
        CheckOptionWrites(static_cast<int>(selector));
        CheckOptionReads(static_cast<int>(selector));
        return 0;
    }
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
    CheckValueCopies(0);
    CheckOptionWrites(0);
    CheckOptionReads(0);
    return 0;
}
