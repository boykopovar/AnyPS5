#if defined(_WIN32) && defined(__x86_64__) && defined(__GNUC__) && !defined(__clang__)

#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstdint>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace {

struct EmulatedObject {
    std::size_t size;
    std::size_t align;
    std::atomic<std::uintptr_t> offset;
    const void* initial;
};

struct ThreadArray {
    std::size_t size;
    void* data[1];
};

constexpr DWORD DirectSlots = 64;
constexpr std::uintptr_t DirectSlotsOffset = 0x1480;
constexpr std::uintptr_t ExpansionSlotsOffset = 0x1780;

SRWLOCK registryLock = SRWLOCK_INIT;
std::uintptr_t registered = 0;
std::atomic<DWORD> arraySlot{TLS_OUT_OF_INDEXES};

using Resolver = void* (*)(void*);
std::atomic<Resolver> foreignResolver{nullptr};

[[noreturn]] void failStorage() {
    __builtin_trap();
}

void copyBytes(unsigned char* to, const unsigned char* from, std::size_t bytes) {
    auto* target = static_cast<volatile unsigned char*>(to);
    for (std::size_t index = 0; index < bytes; ++index) target[index] = from[index];
}

void* allocateZeroed(std::size_t bytes) {
    auto* memory = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, bytes);
    if (memory == nullptr) failStorage();
    return memory;
}

std::uintptr_t readTeb(std::uintptr_t offset) {
    std::uintptr_t value;
    __asm__ __volatile__("movq %%gs:(%1), %0" : "=r"(value) : "r"(offset));
    return value;
}

bool ownObject(const void* handle) {
    const auto base = reinterpret_cast<std::uintptr_t>(&__ImageBase);
    const auto* headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + __ImageBase.e_lfanew);
    return reinterpret_cast<std::uintptr_t>(handle) - base < headers->OptionalHeader.SizeOfImage;
}

Resolver foreign() {
    auto resolver = foreignResolver.load(std::memory_order_acquire);
    if (resolver != nullptr) return resolver;
    const auto module = GetModuleHandleW(L"libgcc_s_seh-1.dll");
    if (module == nullptr) failStorage();
    resolver = reinterpret_cast<Resolver>(reinterpret_cast<void*>(GetProcAddress(module, "__emutls_get_address")));
    if (resolver == nullptr) failStorage();
    foreignResolver.store(resolver, std::memory_order_release);
    return resolver;
}

DWORD slotIndex() {
    const auto slot = arraySlot.load(std::memory_order_acquire);
    if (slot != TLS_OUT_OF_INDEXES) return slot;
    AcquireSRWLockExclusive(&registryLock);
    auto current = arraySlot.load(std::memory_order_relaxed);
    if (current == TLS_OUT_OF_INDEXES) {
        current = TlsAlloc();
        if (current == TLS_OUT_OF_INDEXES) failStorage();
        arraySlot.store(current, std::memory_order_release);
    }
    ReleaseSRWLockExclusive(&registryLock);
    return current;
}

ThreadArray* threadArray(DWORD slot) {
    if (slot < DirectSlots) return reinterpret_cast<ThreadArray*>(readTeb(DirectSlotsOffset + slot * sizeof(void*)));
    const auto* expansion = reinterpret_cast<void* const*>(readTeb(ExpansionSlotsOffset));
    return expansion != nullptr ? static_cast<ThreadArray*>(expansion[slot - DirectSlots]) : nullptr;
}

ThreadArray* grow(DWORD slot, ThreadArray* array, std::uintptr_t offset) {
    std::size_t size = array != nullptr ? array->size * 2 : 0;
    if (size < offset) size = offset + 32;
    auto* fresh = static_cast<ThreadArray*>(allocateZeroed(sizeof(std::size_t) + size * sizeof(void*)));
    fresh->size = size;
    if (array != nullptr) {
        copyBytes(reinterpret_cast<unsigned char*>(fresh->data), reinterpret_cast<const unsigned char*>(array->data), array->size * sizeof(void*));
        HeapFree(GetProcessHeap(), 0, array);
    }
    if (!TlsSetValue(slot, fresh)) failStorage();
    return fresh;
}

void NTAPI releaseThread(PVOID, DWORD reason, PVOID) {
    if (reason != DLL_THREAD_DETACH) return;
    const auto slot = arraySlot.load(std::memory_order_acquire);
    if (slot == TLS_OUT_OF_INDEXES) return;
    auto* array = threadArray(slot);
    if (array == nullptr) return;
    TlsSetValue(slot, nullptr);
    for (std::size_t index = 0; index < array->size; ++index) {
        if (array->data[index] != nullptr) HeapFree(GetProcessHeap(), 0, static_cast<void**>(array->data[index])[-1]);
    }
    HeapFree(GetProcessHeap(), 0, array);
}

void* allocate(const EmulatedObject& object) {
    const std::size_t align = object.align < sizeof(void*) ? sizeof(void*) : object.align;
    auto* raw = static_cast<unsigned char*>(allocateZeroed(object.size + align - 1 + sizeof(void*)));
    const auto at = (reinterpret_cast<std::uintptr_t>(raw) + sizeof(void*) + align - 1) & ~static_cast<std::uintptr_t>(align - 1);
    reinterpret_cast<void**>(at)[-1] = raw;
    auto* value = reinterpret_cast<void*>(at);
    if (object.initial != nullptr) copyBytes(static_cast<unsigned char*>(value), static_cast<const unsigned char*>(object.initial), object.size);
    return value;
}

}

extern "C" const IMAGE_TLS_DIRECTORY _tls_used;

extern "C" {
[[gnu::section(".CRT$XLY"), gnu::used]] extern const PIMAGE_TLS_CALLBACK anyps5ThreadStorageRelease = releaseThread;
[[gnu::used]] extern const void* const anyps5ThreadStorageTlsDirectory = &_tls_used;
}

extern "C" void* __emutls_get_address(void* handle) {
    if (!ownObject(handle)) [[unlikely]] return foreign()(handle);
    auto& object = *static_cast<EmulatedObject*>(handle);
    auto offset = object.offset.load(std::memory_order_acquire);
    if (offset == 0) [[unlikely]] {
        AcquireSRWLockExclusive(&registryLock);
        offset = object.offset.load(std::memory_order_relaxed);
        if (offset == 0) {
            offset = ++registered;
            object.offset.store(offset, std::memory_order_release);
        }
        ReleaseSRWLockExclusive(&registryLock);
    }
    const auto slot = slotIndex();
    auto* array = threadArray(slot);
    if (array == nullptr || offset > array->size) [[unlikely]] array = grow(slot, array, offset);
    auto*& value = array->data[offset - 1];
    if (value == nullptr) [[unlikely]] value = allocate(object);
    return value;
}

#endif
