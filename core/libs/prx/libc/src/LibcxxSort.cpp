#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace {

struct SavedErrno {
    int value = errno;
    ~SavedErrno() { errno = value; }
};

}

extern "C" void APS5_VABI _ZNSt3__16__sortIRNS_6__lessIjjEEPjEEvT0_S5_T__nid_postfix(std::uint32_t* first, std::uint32_t* last, const void*) {
    const auto begin = reinterpret_cast<std::uintptr_t>(first);
    const auto end = reinterpret_cast<std::uintptr_t>(last);
    if (end < begin || (end - begin) % sizeof(std::uint32_t) != 0) throw std::invalid_argument("libc++ unsigned sort: invalid range");
    const auto count = (end - begin) / sizeof(std::uint32_t);
    if (count < 2) return;
    const auto bytes = end - begin;
    bool writable = false;
    {
        SavedErrno savedErrno;
        const GuestArena::HostWrite write(first, bytes);
        writable = write.Open() && GuestWritable_nid_no_patch(first, bytes);
    }
    if (!writable) throw std::invalid_argument("libc++ unsigned sort: unwritable range");
    std::vector<std::uint32_t> values(count);
    if (!GuestCopyIn_nid_no_patch(values.data(), first, count * sizeof(std::uint32_t))) throw std::invalid_argument("libc++ unsigned sort: unreadable range");
    std::sort(values.begin(), values.end());
    bool copied = false;
    {
        SavedErrno savedErrno;
        copied = GuestCopyOut_nid_no_patch(first, values.data(), count * sizeof(std::uint32_t));
    }
    if (!copied) throw std::invalid_argument("libc++ unsigned sort: unwritable range");
}
