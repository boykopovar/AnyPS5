#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include <algorithm>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#ifdef _WIN32
#include <malloc.h>
#endif

namespace {

void* AllocateAligned(std::size_t size, std::size_t alignment) noexcept {
#ifdef _WIN32
    return _aligned_malloc(size, alignment);
#else
    void* pointer = nullptr;
    return posix_memalign(&pointer, alignment, size) == 0 ? pointer : nullptr;
#endif
}

struct AlignedDelete {
    void operator()(void* pointer) const noexcept {
#ifdef _WIN32
        _aligned_free(pointer);
#else
        std::free(pointer);
#endif
    }
};

using Allocation = std::unique_ptr<void, AlignedDelete>;

class ThreadInstances {
    struct Entry {
        std::uintptr_t index;
        void* block;
    };

    Entry* entries = nullptr;
    std::size_t count = 0;
    std::size_t capacity = 0;

    std::size_t Position(std::uintptr_t index) const noexcept {
        if (count == 0) return 0;
        const auto* found = std::lower_bound(entries, entries + count, index,
            [](const Entry& entry, std::uintptr_t key) { return entry.index < key; });
        return static_cast<std::size_t>(found - entries);
    }

public:
    ThreadInstances() = default;
    ThreadInstances(const ThreadInstances&) = delete;
    ThreadInstances& operator=(const ThreadInstances&) = delete;

    ~ThreadInstances() {
        for (std::size_t i = 0; i < count; ++i) AlignedDelete{}(entries[i].block);
        std::free(entries);
    }

    void* Find(std::uintptr_t index) const noexcept {
        const auto position = Position(index);
        return position < count && entries[position].index == index ? entries[position].block : nullptr;
    }

    bool Insert(std::uintptr_t index, Allocation& block) noexcept {
        if (count == capacity) {
            if (capacity > std::numeric_limits<std::size_t>::max() / sizeof(Entry) / 2)
                return false;
            const auto newCapacity = capacity == 0 ? 8 : capacity * 2;
            auto* grown = static_cast<Entry*>(std::realloc(entries, newCapacity * sizeof(Entry)));
            if (!grown) return false;
            entries = grown;
            capacity = newCapacity;
        }
        const auto position = Position(index);
        if (position < count)
            std::memmove(entries + position + 1, entries + position, (count - position) * sizeof(Entry));
        entries[position] = {index, block.release()};
        ++count;
        return true;
    }
};

std::mutex controlMutex;
std::uintptr_t nextIndex = 0;
#ifdef _WIN32
// Windows runs the host's thread_local destructor list (which carries the guest's thread_local destructors,
// see __cxa_thread_atexit) after the fiber local storage callbacks, so the table cannot be freed from a
// callback: guest destructors still use the blocks. The table sits in a plain slot and its deletion is
// registered on that same list when the table is made, which is before the guest registers a destructor for a
// block of it, so the guest's destructors run first.
DWORD InstancesSlot() {
    static const DWORD slot = TlsAlloc();
    if (slot == TLS_OUT_OF_INDEXES) throw std::runtime_error("__emutls_get_address: thread slot allocation failed");
    return slot;
}

void APS5_VABI DeleteInstances(void* table) {
    TlsSetValue(InstancesSlot(), nullptr);
    delete static_cast<ThreadInstances*>(table);
}

ThreadInstances& Instances() {
    const auto slot = InstancesSlot();
    if (auto* existing = static_cast<ThreadInstances*>(TlsGetValue(slot))) return *existing;
    auto created = std::make_unique<ThreadInstances>();
    if (__cxa_thread_atexit_impl_nid_postfix(DeleteInstances, created.get(), nullptr) != 0) throw std::bad_alloc{};
    if (!TlsSetValue(slot, created.get())) throw std::runtime_error("__emutls_get_address: thread slot registration failed");
    return *created.release();
}
#else
struct ThreadInstancesStorage {};

ThreadInstances& Instances() {
    return HostThreadLocal<ThreadInstances, ThreadInstancesStorage>();
}
#endif

}

extern "C" void* APS5_VABI __emutls_get_address_nid_postfix(GuestEmutlsControl* control) {
    if (control == nullptr) throw std::invalid_argument("__emutls_get_address: null control");
    const int savedErrno = errno;
    GuestEmutlsControl guest{};
    std::uintptr_t index;
    {
        std::lock_guard lock(controlMutex);
        if (!GuestCopyIn_nid_no_patch(&guest, control, sizeof(guest)))
            throw std::invalid_argument("__emutls_get_address: unreadable control");
        const auto alignment = std::max(guest.alignment, static_cast<std::uintptr_t>(sizeof(void*)));
        if (!std::has_single_bit(alignment))
            throw std::invalid_argument("__emutls_get_address: invalid alignment");
        index = guest.index;
        if (index == 0) {
            if (nextIndex == std::numeric_limits<std::uintptr_t>::max())
                throw std::overflow_error("__emutls_get_address: index overflow");
            index = nextIndex + 1;
            if (!GuestCopyOut_nid_no_patch(&control->index, &index, sizeof(index)))
                throw std::invalid_argument("__emutls_get_address: unwritable index");
            nextIndex = index;
        } else {
            nextIndex = std::max(nextIndex, index);
        }
    }

    const auto alignment = std::max(guest.alignment, static_cast<std::uintptr_t>(sizeof(void*)));

    auto& instances = Instances();
    if (void* found = instances.Find(index)) {
        errno = savedErrno;
        return found;
    }

    Allocation block(AllocateAligned(std::max(guest.size, std::uintptr_t{1}), alignment));
    if (!block) {
        errno = savedErrno;
        throw std::bad_alloc{};
    }
    if (guest.initialValue != nullptr) {
        if (!GuestCopyIn_nid_no_patch(block.get(), guest.initialValue, guest.size))
            throw std::invalid_argument("__emutls_get_address: unreadable template");
    } else {
        std::memset(block.get(), 0, guest.size);
    }
    void* result = block.get();
    if (!instances.Insert(index, block)) {
        errno = savedErrno;
        throw std::bad_alloc{};
    }
    errno = savedErrno;
    return result;
}
