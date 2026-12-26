#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

namespace {

void* APS5_VABI Allocate(std::size_t bytes) { return std::malloc(bytes ? bytes : 1); }
void APS5_VABI Release(void* block) { std::free(block); }
void* APS5_VABI AllocateZeroed(std::size_t count, std::size_t bytes) { return std::calloc(count ? count : 1, bytes ? bytes : 1); }
void* APS5_VABI Reallocate(void* block, std::size_t bytes) { return std::realloc(block, bytes ? bytes : 1); }
void* APS5_VABI Align(std::size_t, std::size_t) { return nullptr; }
void* APS5_VABI Realign(void*, std::size_t, std::size_t) { return nullptr; }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { return 12; }

void InitializeHeap() {
    void* const api[10]{
        reinterpret_cast<void*>(&Allocate), reinterpret_cast<void*>(&Release), reinterpret_cast<void*>(&AllocateZeroed),
        reinterpret_cast<void*>(&Reallocate), reinterpret_cast<void*>(&Align), reinterpret_cast<void*>(&Realign),
        reinterpret_cast<void*>(&PosixAlign),
    };
    ApplicationHeapRegister_nid_no_patch(api);
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 sk_value check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction>
void RequireInvalidArgument(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, location);
}

int APS5_VABI Compare(const void*, const void*) { return 0; }

std::array<int, 4> items{};

void TestStackValue() {
    auto* stack = sk_new_nid_postfix(Compare);
    Require(stack != nullptr);
    Require(sk_push_nid_postfix(stack, &items[0]) == 1);
    Require(sk_push_nid_postfix(stack, &items[1]) == 2);
    Require(sk_push_nid_postfix(stack, nullptr) == 3);
    errno = 71;
    Require(sk_value_nid_disambig1_nid_postfix(stack, 0) == &items[0]);
    Require(errno == 71);
    Require(sk_value_nid_disambig1_nid_postfix(stack, 1) == &items[1]);
    Require(sk_value_nid_disambig1_nid_postfix(stack, 2) == nullptr);
    Require(sk_value_nid_disambig1_nid_postfix(stack, 3) == nullptr);
    Require(sk_value_nid_disambig1_nid_postfix(stack, -1) == nullptr);
    Require(stack->num == 3 && stack->data[1] == reinterpret_cast<char*>(&items[1]));
    auto** const elements = stack->data;
    stack->data = nullptr;
    RequireInvalidArgument([&] { sk_value_nid_disambig1_nid_postfix(stack, 0); });
    Require(sk_value_nid_disambig1_nid_postfix(stack, 3) == nullptr);
    stack->data = elements;
    sk_free_nid_postfix(stack);
}

void TestGuestPointers() {
    Require(sk_value_nid_disambig1_nid_postfix(nullptr, 0) == nullptr);
    auto* bad = reinterpret_cast<const LibreSslStack*>(std::uintptr_t{0x10});
    RequireInvalidArgument([&] { sk_value_nid_disambig1_nid_postfix(bad, 0); });
}

}

int main() {
    InitializeHeap();
    TestStackValue();
    TestGuestPointers();
    std::puts("LibreSSL3 sk_value tests passed");
}
