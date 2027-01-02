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

template <typename Value>
bool GuestLess(Value left, Value right) {
    if constexpr (sizeof(Value) == 1) return static_cast<signed char>(left) < static_cast<signed char>(right);
    else return left < right;
}

template <typename Value>
void Sort(Value* first, Value* last) {
    const auto begin = reinterpret_cast<std::uintptr_t>(first);
    const auto end = reinterpret_cast<std::uintptr_t>(last);
    if (end < begin || (end - begin) % sizeof(Value) != 0) throw std::invalid_argument("libc++ sort: invalid range");
    const auto count = (end - begin) / sizeof(Value);
    if (count < 2) return;
    const auto bytes = end - begin;
    bool writable = false;
    {
        SavedErrno savedErrno;
        const GuestArena::HostWrite write(first, bytes);
        writable = write.Open() && GuestWritable_nid_no_patch(first, bytes);
    }
    if (!writable) throw std::invalid_argument("libc++ sort: unwritable range");
    std::vector<Value> values(count);
    if (!GuestCopyIn_nid_no_patch(values.data(), first, count * sizeof(Value))) throw std::invalid_argument("libc++ sort: unreadable range");
    std::sort(values.begin(), values.end(), GuestLess<Value>);
    bool copied = false;
    {
        SavedErrno savedErrno;
        copied = GuestCopyOut_nid_no_patch(first, values.data(), count * sizeof(Value));
    }
    if (!copied) throw std::invalid_argument("libc++ sort: unwritable range");
}

}

extern "C" void APS5_VABI _ZNSt3__16__sortIRNS_6__lessIjjEEPjEEvT0_S5_T__nid_postfix(std::uint32_t* first, std::uint32_t* last, const void*) {
    Sort(first, last);
}

extern "C" void APS5_VABI _ZNSt3__16__sortIRNS_6__lessImmEEPmEEvT0_S5_T__nid_postfix(std::uint64_t* first, std::uint64_t* last, const void*) {
    Sort(first, last);
}

extern "C" void APS5_VABI _ZNSt3__16__sortIRNS_6__lessIccEEPcEEvT0_S5_T__nid_postfix(char* first, char* last, const void*) {
    Sort(first, last);
}
