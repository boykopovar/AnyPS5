#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

static_assert(sizeof(LibreSslX509StoreContext) == 240);
static_assert(offsetof(LibreSslX509StoreContext, chain) == 160);
static_assert(offsetof(LibreSslX509StoreContext, errorDepth) == 180);
static_assert(offsetof(LibreSslX509StoreContext, error) == 184);
static_assert(offsetof(LibreSslX509StoreContext, currentCert) == 192);
static_assert(offsetof(LibreSslX509StoreContext, exData) == 232);
static_assert(offsetof(LibreSslX509, references) == 28);

namespace {

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() { errno = saved; }
};

struct FaultErrnoGuard {
    int saved = errno;
    bool active = true;
    ~FaultErrnoGuard() {
        if (active) errno = saved;
    }
};

std::uintptr_t FieldAddress(const void* base, std::size_t offset, std::size_t bytes, const char* function) {
    constexpr std::uintptr_t maxAddress = std::numeric_limits<std::uintptr_t>::max();
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    if (address == 0 || offset > maxAddress - address) GuestFault_nid_no_patch(function);
    const auto field = address + offset;
    if (bytes > maxAddress - field) GuestFault_nid_no_patch(function);
    return field;
}

template <typename TValue>
TValue ReadGuest(const TValue* source, const char* function) {
    TValue value{};
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(TValue))) GuestFault_nid_no_patch(function);
    return value;
}

template <typename TValue>
TValue ReadGuestField(const void* base, std::size_t offset, const char* function) {
    const auto address = FieldAddress(base, offset, sizeof(TValue), function);
    return ReadGuest(reinterpret_cast<const TValue*>(address), function);
}

template <typename TValue>
void WriteGuestField(void* base, std::size_t offset, const TValue& value, const char* function) {
    const auto address = FieldAddress(base, offset, sizeof(TValue), function);
    auto* const target = reinterpret_cast<void*>(address);
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(target, sizeof(TValue));
    if (!write.Open() || !GuestWritable_nid_no_patch(target, sizeof(TValue)) || !GuestCopyOut_nid_no_patch(target, &value, sizeof(TValue))) {
        GuestFault_nid_no_patch(function);
    }
}

constexpr int MinimumNodes = 4;
constexpr std::size_t ChainCopyChunkEntries = 256;

void FreeStack(LibreSslStack* stack) {
    free_nid_postfix(stack->data);
    free_nid_postfix(stack);
}

struct StackGuard {
    LibreSslStack* stack;
    ~StackGuard() {
        if (stack) FreeStack(stack);
    }
};

LibreSslStack* Duplicate(const LibreSslStack& source, const std::vector<char*>& entries) {
    auto* const stack = static_cast<LibreSslStack*>(malloc_nid_postfix(sizeof(LibreSslStack)));
    if (!stack) return nullptr;
    stack->data = static_cast<char**>(malloc_nid_postfix(MinimumNodes * sizeof(char*)));
    if (!stack->data) {
        free_nid_postfix(stack);
        return nullptr;
    }
    for (int index = 0; index < MinimumNodes; ++index) stack->data[index] = nullptr;
    stack->comp = source.comp;
    stack->numAlloc = MinimumNodes;
    stack->num = 0;
    stack->sorted = 0;
    if (source.numAlloc > 0) {
        const auto allocCount = static_cast<std::size_t>(source.numAlloc);
        if (allocCount > std::numeric_limits<std::size_t>::max() / sizeof(char*)) {
            FreeStack(stack);
            return nullptr;
        }
        auto* const data = static_cast<char**>(realloc_nid_postfix(stack->data, allocCount * sizeof(char*)));
        if (!data) {
            FreeStack(stack);
            return nullptr;
        }
        stack->data = data;
    }
    stack->num = source.num;
    if (!entries.empty()) std::memcpy(stack->data, entries.data(), sizeof(char*) * entries.size());
    stack->sorted = source.sorted;
    stack->numAlloc = source.numAlloc;
    stack->comp = source.comp;
    return stack;
}

}

extern "C" {

int APS5_VABI X509_STORE_CTX_get_error_nid_postfix(LibreSslX509StoreContext* context) {
    return ReadGuestField<int>(context, offsetof(LibreSslX509StoreContext, error), __func__);
}

void APS5_VABI X509_STORE_CTX_set_error_nid_postfix(LibreSslX509StoreContext* context, int error) {
    WriteGuestField<int>(context, offsetof(LibreSslX509StoreContext, error), error, __func__);
}

int APS5_VABI X509_STORE_CTX_get_error_depth_nid_postfix(LibreSslX509StoreContext* context) {
    return ReadGuestField<int>(context, offsetof(LibreSslX509StoreContext, errorDepth), __func__);
}

void* APS5_VABI X509_STORE_CTX_get_current_cert_nid_postfix(LibreSslX509StoreContext* context) {
    return ReadGuestField<void*>(context, offsetof(LibreSslX509StoreContext, currentCert), __func__);
}

void* APS5_VABI X509_STORE_CTX_get_chain_nid_postfix(LibreSslX509StoreContext* context) {
    return ReadGuestField<void*>(context, offsetof(LibreSslX509StoreContext, chain), __func__);
}

void* APS5_VABI X509_STORE_CTX_get_ex_data_nid_postfix(LibreSslX509StoreContext* context, int index) {
    const char* const function = __func__;
    const auto* const data = static_cast<const LibreSslStack*>(ReadGuestField<void*>(context, offsetof(LibreSslX509StoreContext, exData), function));
    if (!data) return nullptr;
    const LibreSslStack localData = ReadGuest(data, function);
    if (index < 0 || index >= localData.num) return nullptr;
    if (!localData.data) throw std::invalid_argument(std::string(function) + ": null element array");
    const auto slotIndex = static_cast<std::size_t>(index);
    if (slotIndex > std::numeric_limits<std::size_t>::max() / sizeof(char*)) GuestFault_nid_no_patch(function);
    return ReadGuestField<void*>(localData.data, slotIndex * sizeof(char*), function);
}

LibreSslStack* APS5_VABI X509_STORE_CTX_get1_chain_nid_postfix(LibreSslX509StoreContext* context) {
    const char* const function = __func__;
    const auto* const chain = static_cast<const LibreSslStack*>(ReadGuestField<void*>(context, offsetof(LibreSslX509StoreContext, chain), function));
    if (!chain) return nullptr;
    const LibreSslStack localChain = ReadGuest(chain, function);
    if (localChain.num < 0 || localChain.num > localChain.numAlloc || (localChain.num > 0 && !localChain.data)) {
        throw std::invalid_argument(std::string(function) + ": malformed chain stack");
    }
    std::vector<char*> entries;
    std::vector<std::int32_t*> referencePointers;
    try {
        if (localChain.num > 0) {
            const auto count = static_cast<std::size_t>(localChain.num);
            if (count > std::numeric_limits<std::size_t>::max() / sizeof(char*)) GuestFault_nid_no_patch(function);
            const auto dataAddress = FieldAddress(localChain.data, 0, count * sizeof(char*), function);
            for (std::size_t copied = 0; copied < count;) {
                const std::size_t batch = std::min(ChainCopyChunkEntries, count - copied);
                const std::size_t oldSize = entries.size();
                entries.resize(oldSize + batch);
                const auto* const source = reinterpret_cast<const void*>(dataAddress + copied * sizeof(char*));
                if (!GuestCopyIn_nid_no_patch(entries.data() + oldSize, source, batch * sizeof(char*))) GuestFault_nid_no_patch(function);
                copied += batch;
            }
        }
        referencePointers.reserve(entries.size());
        for (char* entry : entries) {
            if (!entry) throw std::invalid_argument(std::string(function) + ": null certificate in the chain");
            const auto refAddress = FieldAddress(entry, offsetof(LibreSslX509, references), sizeof(std::int32_t), function);
            if ((refAddress % std::atomic_ref<std::int32_t>::required_alignment) != 0) GuestFault_nid_no_patch(function);
            auto* const references = reinterpret_cast<std::int32_t*>(refAddress);
            std::int32_t current = 0;
            if (!GuestCopyIn_nid_no_patch(&current, references, sizeof(current)) || !GuestWritable_nid_no_patch(references, sizeof(*references))) {
                GuestFault_nid_no_patch(function);
            }
            referencePointers.push_back(references);
        }
    } catch (const std::bad_alloc&) {
        return nullptr;
    }
    FaultErrnoGuard faultErrno;
    StackGuard copy{Duplicate(localChain, entries)};
    if (!copy.stack) {
        faultErrno.active = false;
        return nullptr;
    }
    for (std::int32_t* references : referencePointers) {
        const ErrnoGuard savedErrno;
        const GuestArena::HostWrite write(references, sizeof(*references));
        if (!write.Open() || !GuestWritable_nid_no_patch(references, sizeof(*references))) GuestFault_nid_no_patch(function);
        std::atomic_ref<std::int32_t>(*references).fetch_add(1);
    }
    faultErrno.active = false;
    auto* const result = copy.stack;
    copy.stack = nullptr;
    return result;
}

}
