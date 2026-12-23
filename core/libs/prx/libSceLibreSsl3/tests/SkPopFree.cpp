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

std::array<void*, 8> freedBlocks{};
int freedCount = 0;

void* APS5_VABI Allocate(std::size_t bytes) { return std::malloc(bytes ? bytes : 1); }
void APS5_VABI Release(void* block) {
    if (freedCount < static_cast<int>(freedBlocks.size())) freedBlocks[static_cast<std::size_t>(freedCount)] = block;
    ++freedCount;
    std::free(block);
}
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
    std::fprintf(stderr, "LibreSSL3 sk_pop_free check failed at line %u\n", location.line());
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

template<typename TAction>
void RequireInvalidArgumentPreservingErrno(TAction action, std::source_location location = std::source_location::current()) {
    errno = 71;
    RequireInvalidArgument(action, location);
    Require(errno == 71, location);
}

int APS5_VABI Compare(const void*, const void*) { return 0; }

std::array<int, 4> items{};
std::array<void*, 8> releasedElements{};
int releasedCount = 0;

void APS5_VABI ReleaseElement(void* element) {
    if (releasedCount < static_cast<int>(releasedElements.size())) {
        releasedElements[static_cast<std::size_t>(releasedCount)] = element;
    }
    ++releasedCount;
}

void Reset() {
    freedCount = 0;
    releasedCount = 0;
}

void TestStackPopFree() {
    auto* stack = sk_new_nid_postfix(Compare);
    Require(stack != nullptr);
    Require(sk_push_nid_postfix(stack, &items[0]) == 1);
    Require(sk_push_nid_postfix(stack, nullptr) == 2);
    Require(sk_push_nid_postfix(stack, &items[1]) == 3);
    auto** const elements = stack->data;
    Reset();
    sk_pop_free_nid_disambig1_nid_postfix(stack, ReleaseElement);
    Require(releasedCount == 2);
    Require(releasedElements[0] == &items[0]);
    Require(releasedElements[1] == &items[1]);
    Require(freedCount == 2);
    Require(freedBlocks[0] == elements);
    Require(freedBlocks[1] == stack);
}

void TestEmptyAndNegative() {
    auto* stack = sk_new_nid_postfix(Compare);
    Require(stack != nullptr);
    auto** const elements = stack->data;
    Reset();
    sk_pop_free_nid_disambig1_nid_postfix(stack, ReleaseElement);
    Require(releasedCount == 0);
    Require(freedCount == 2);
    Require(freedBlocks[0] == elements);

    stack = sk_new_nid_postfix(Compare);
    Require(stack != nullptr);
    Require(sk_push_nid_postfix(stack, &items[0]) == 1);
    stack->num = -2;
    Reset();
    sk_pop_free_nid_disambig1_nid_postfix(stack, ReleaseElement);
    Require(releasedCount == 0);
    Require(freedCount == 2);
}

void TestNullFreeFunction() {
    auto* stack = sk_new_nid_postfix(Compare);
    Require(stack != nullptr);
    Require(sk_push_nid_postfix(stack, &items[0]) == 1);
    Reset();
    RequireInvalidArgumentPreservingErrno([&] { sk_pop_free_nid_disambig1_nid_postfix(stack, nullptr); });
    Require(releasedCount == 0 && freedCount == 0);
    Require(stack->num == 1);
    stack->data[0] = nullptr;
    sk_pop_free_nid_disambig1_nid_postfix(stack, nullptr);
    Require(freedCount == 2);
}

void TestGuestPointers() {
    Reset();
    sk_pop_free_nid_disambig1_nid_postfix(nullptr, ReleaseElement);
    sk_pop_free_nid_disambig1_nid_postfix(nullptr, nullptr);
    Require(freedCount == 0 && releasedCount == 0);

    auto* bad = reinterpret_cast<LibreSslStack*>(std::uintptr_t{0x10});
    RequireInvalidArgumentPreservingErrno([&] { sk_pop_free_nid_disambig1_nid_postfix(bad, ReleaseElement); });

    auto* stack = sk_new_nid_postfix(Compare);
    Require(stack != nullptr);
    Require(sk_push_nid_postfix(stack, &items[0]) == 1);
    auto** const elements = stack->data;
    stack->data = nullptr;
    Reset();
    RequireInvalidArgumentPreservingErrno([&] { sk_pop_free_nid_disambig1_nid_postfix(stack, ReleaseElement); });
    Require(freedCount == 0 && releasedCount == 0);
    stack->data = elements;
    sk_pop_free_nid_disambig1_nid_postfix(stack, ReleaseElement);
    Require(releasedCount == 1);
    Require(freedCount == 2);
}

}

int main() {
    InitializeHeap();
    TestStackPopFree();
    TestEmptyAndNegative();
    TestNullFreeFunction();
    TestGuestPointers();
    std::puts("LibreSSL3 sk_pop_free tests passed");
}
