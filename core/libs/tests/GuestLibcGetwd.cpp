#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestHeap.hpp"
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>

static void Require(bool condition) {
    if (!condition) {
        std::fprintf(stderr, "getwd check failed\n");
        std::abort();
    }
}

static int allocations = 0;
static int releases = 0;
static void* APS5_VABI Allocate(std::size_t bytes) { ++allocations; return GuestHeap::GuestHeapAllocate_nid_postfix(bytes); }
static void APS5_VABI Release(void* pointer) { ++releases; GuestHeap::GuestHeapFree_nid_postfix(pointer); }
static void* APS5_VABI Unused() { std::abort(); }

int main() {
    const std::array<void*, 10> api{reinterpret_cast<void*>(&Allocate), reinterpret_cast<void*>(&Release), reinterpret_cast<void*>(&Unused),
        reinterpret_cast<void*>(&Unused), reinterpret_cast<void*>(&Unused), reinterpret_cast<void*>(&Unused), reinterpret_cast<void*>(&Unused)};
    ApplicationHeapRegister_nid_no_patch(api.data());
    char expected[1024];
    Require(getcwd_nid_postfix(expected, sizeof(expected)) == expected);

    char buffer[1024];
    std::memset(buffer, 'x', sizeof(buffer));
    Require(getwd_nid_postfix(buffer) == buffer);
    Require(std::strcmp(buffer, expected) == 0);

    *__error_nid_postfix() = 0;
    char* allocated = getwd_nid_postfix(nullptr);
    Require(allocated != nullptr && std::strcmp(allocated, expected) == 0 && *__error_nid_postfix() == 0 && allocations == 1);
    ApplicationHeapFree_nid_no_patch(allocated);
    Require(releases == 1);

    const auto host = std::filesystem::canonical(std::filesystem::current_path());
    const auto name = "anyps5-getwd-vanished-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    Require(std::filesystem::create_directory(host / name));
    Require(chdir_nid_postfix(name.c_str()) == 0);
    Require(std::filesystem::remove(host / name));
    std::memset(buffer, 'x', sizeof(buffer));
    Require(getwd_nid_postfix(buffer) == nullptr && *__error_nid_postfix() == 2);
    char message[1024];
    Require(strerror_r_nid_postfix(2, message, sizeof(message)) == 0);
    Require(std::strcmp(buffer, message) == 0);
    bool faulted = false;
    try {
        getwd_nid_postfix(nullptr);
    } catch (const std::runtime_error& error) {
        faulted = std::strstr(error.what(), "getwd_nid_postfix called with an input the console module faults on") != nullptr;
    }
    Require(faulted);
    Require(chdir_nid_postfix("/") == 0);
    return 0;
}
