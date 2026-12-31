#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <source_location>
#include <thread>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace {

constexpr int SigUsr1 = 30;
using Spin = void (*)(std::atomic<int>*, const std::atomic<int>*);

struct Run {
    Spin spin;
    int delivered;
    std::atomic<int> entered = 0;
    std::atomic<int> stop = 0;
};

std::atomic<int> deliveries{0};

void Require(bool value, const std::source_location& location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "reused image base check failed at line %u\n", location.line());
    std::abort();
}

void APS5_VABI Handler(int, void*) { ++deliveries; }

void* APS5_VABI Execute(void* argument) {
    auto& run = *static_cast<Run*>(argument);
    run.spin(&run.entered, &run.stop);
    while (deliveries.load() == run.delivered) {}
    return nullptr;
}

bool DeliveredInside(HMODULE module, std::chrono::milliseconds limit) {
    Run run{reinterpret_cast<Spin>(GetProcAddress(module, "SpinUntil")), deliveries.load()};
    Require(run.spin != nullptr);
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Execute, &run, "spinner") == 0);
    while (run.entered == 0) std::this_thread::yield();
    const int before = run.delivered;
    Require(sceKernelRaiseException(thread, SigUsr1) == 0);
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (deliveries == before && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool inside = deliveries != before;
    run.stop = 1;
    Require(scePthreadJoin(thread, nullptr) == 0);
    Require(deliveries == before + 1);
    return inside;
}

HMODULE LoadHost(const wchar_t* path) {
    const auto module = LoadLibraryExW(path, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    Require(module != nullptr);
    return module;
}

void CheckReuse(const std::filesystem::path& hostPath, const char* guestPath) {
    const auto host = LoadHost(hostPath.c_str());
    Require(!DeliveredInside(host, std::chrono::milliseconds(200)));
    Require(FreeLibrary(host) && GetModuleHandleW(hostPath.filename().c_str()) == nullptr);

    void* guest = dlopen_nid_postfix(guestPath, 2);
    Require(guest != nullptr);
    const auto image = GetModuleHandleW(std::filesystem::path(guestPath).filename().c_str());
    Require(image == host);
    Require(DeliveredInside(image, std::chrono::seconds(3)));
    Require(dlclose_nid_postfix(guest) == 0);

    const auto again = LoadHost(hostPath.c_str());
    Require(again == host);
    Require(!DeliveredInside(again, std::chrono::milliseconds(200)));
    Require(FreeLibrary(again));
}

}

int main(int argc, char** argv) {
    Require(argc == 3);
    Require(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0);
    for (int round = 0; round < 3; ++round) CheckReuse(argv[1], argv[2]);
    Require(sceKernelRemoveExceptionHandler(SigUsr1) == 0);
    std::puts("raises follow the module at a reused image base");
}
