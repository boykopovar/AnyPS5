#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <array>
#include <bit>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

alignas(64) std::array<std::byte, 64> storage{};
unsigned allocations = 0;
unsigned releases = 0;
void* lastReleased = nullptr;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libc internal C++ runtime forwards: %s\n", message);
    std::abort();
}

void* APS5_VABI allocate(std::size_t bytes) {
    Require(bytes <= storage.size(), "allocation fits the test block");
    ++allocations;
    return storage.data();
}

void APS5_VABI release(void* pointer) {
    ++releases;
    lastReleased = pointer;
}

void* APS5_VABI allocateZeroed(std::size_t, std::size_t) { return storage.data(); }
void* APS5_VABI reallocate(void*, std::size_t) { return storage.data(); }
void* APS5_VABI align(std::size_t, std::size_t) { return storage.data(); }
void* APS5_VABI realign(void*, std::size_t, std::size_t) { return storage.data(); }
int APS5_VABI posixAlign(void** pointer, std::size_t, std::size_t) {
    *pointer = storage.data();
    return 0;
}

void Reset() {
    allocations = 0;
    releases = 0;
    lastReleased = nullptr;
}

using Category = LibcException::CategoryObject;
using Name = const char* (APS5_VABI *)(const Category*);
using Message = GuestLocale::String* (APS5_VABI *)(GuestLocale::String*, const Category*, int);
using Condition = LibcException::ErrorCode (APS5_VABI *)(const Category*, int);

void CheckMessage(Message message, const Category* category, int value, const char* expected) {
    Reset();
    GuestLocale::String result{};
    result.reserved = 1;
    Require(message(&result, category, value) == &result, "message returns the guest result buffer");
    const auto length = std::strlen(expected);
    Require(result.reserved == 0 && result.size == length, "message sets guest string fields");
    Require(result.capacity >= length && (result.capacity <= 15) == (length <= 15), "message uses guest string storage");
    const char* text = result.capacity <= 15 ? result.buffer : result.pointer;
    Require(text && std::memcmp(text, expected, length + 1) == 0, "message text and terminator match");
    Require(allocations == (length > 15 ? 1u : 0u) && releases == 0, "message hands its storage to the caller");
    if (result.capacity > 15) {
        Require(static_cast<void*>(result.pointer) == storage.data(), "message uses the registered guest heap");
        _ZdlPv_nid_postfix(result.pointer);
        Require(releases == 1 && lastReleased == storage.data(), "caller releases the guest message once");
    }
}

}

int main() {
    std::array<void*, 10> api{};
    api[0] = reinterpret_cast<void*>(&allocate);
    api[1] = reinterpret_cast<void*>(&release);
    api[2] = reinterpret_cast<void*>(&allocateZeroed);
    api[3] = reinterpret_cast<void*>(&reallocate);
    api[4] = reinterpret_cast<void*>(&align);
    api[5] = reinterpret_cast<void*>(&realign);
    api[6] = reinterpret_cast<void*>(&posixAlign);
    ApplicationHeapRegister_nid_no_patch(api.data());

    const int nothrowTag = 0;
    Reset();
    sceLibcInternalSizedNothrowDelete_nid_no_patch(storage.data(), 24, &nothrowTag);
    Require(releases == 1 && lastReleased == storage.data(), "the sized nothrow delete releases the block");

    Reset();
    sceLibcInternalSizedNothrowArrayDelete_nid_no_patch(storage.data(), 64, nullptr);
    Require(releases == 1 && lastReleased == storage.data(), "the sized nothrow array delete releases the block");

    Reset();
    sceLibcInternalSizedNothrowDelete_nid_no_patch(nullptr, 24, &nothrowTag);
    sceLibcInternalSizedNothrowArrayDelete_nid_no_patch(nullptr, 64, &nothrowTag);
    Require(releases == 0, "deleting null releases nothing");

    const Category* const category = sceLibcInternalIostreamCategory_nid_no_patch();
    Require(category != nullptr, "the iostream category exists");
    Require(category == _ZSt17iostream_categoryv_nid_postfix(), "the iostream category is the libc object");
    Require(category == IostreamCategory_nid_no_patch(), "the forward and the libc export share one body");
    Require(category == sceLibcInternalIostreamCategory_nid_no_patch(), "the iostream category is a singleton");
    const auto* table = static_cast<const void* const*>(category->vtable);
    Require(table != nullptr, "the category has a guest vtable");
    const auto name = std::bit_cast<Name>(table[2])(category);
    Require(name && std::strcmp(name, "iostream") == 0, "the category is named iostream");
    const auto message = std::bit_cast<Message>(table[3]);
    CheckMessage(message, category, 1, "iostream stream error");
    CheckMessage(message, category, 22, "invalid argument");
    CheckMessage(message, category, -1, "unknown error");

    const auto condition = std::bit_cast<Condition>(table[4])(category, 22);
    Require(condition.reserved == 0 && condition.value == 22 && condition.category == category,
            "generic message fallback preserves the iostream condition");

    const LibcException::ErrorCode code{0, 1, category};
    LibcException::SystemErrorObject failure{};
    Reset();
    _ZNSt8ios_base7failureC1EPKcRKSt10error_code_nid_postfix(&failure, "read", &code);
    Require(allocations == 1 && releases == 1 && lastReleased == storage.data(), "ios_base::failure releases its temporary guest message");
    storage.fill(std::byte{0x5a});
    Require(failure.code.reserved == 0 && failure.code.value == 1 && failure.code.category == category,
            "ios_base::failure retains the guest error code");
    const auto* what = _ZNKSt8ios_base7failure4whatEv_nid_postfix(&failure.base);
    Require(what && std::strcmp(what, "read: iostream stream error") == 0, "ios_base::failure uses the guest message");
    _ZNSt8ios_base7failureD1Ev_nid_postfix(&failure.base);
    Require(releases == 1, "destroying ios_base::failure does not release the temporary message again");

    std::puts("libc internal C++ runtime forward checks passed");
    return 0;
}
