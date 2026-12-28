#include "prx/libSceNet/include/Net.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <pthread.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace {
using CreateThreadCall = int (*)(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*);
using DetachThreadCall = int (*)(pthread_t);
using LockLoader = LONG(NTAPI*)(ULONG, ULONG*, ULONG_PTR*);
using UnlockLoader = LONG(NTAPI*)(ULONG, ULONG_PTR);

constexpr DWORD StepLimit = 5000;
constexpr int NotFound = static_cast<int>(0x80410102u);

CreateThreadCall createThread;
DetachThreadCall detachThread;
UnlockLoader unlockLoader;
ULONG_PTR loaderCookie;
bool loaderHeld = false;
DWORD exitSlot = FLS_OUT_OF_INDEXES;
HANDLE firstEnding;
HANDLE loaderTaken;
std::atomic<int> lookups{0};
std::atomic<bool> finished{false};
NetResolverConnection* waiting = nullptr;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "guest net resolver thread reuse: %s\n", message);
    std::fflush(stderr);
    std::_Exit(1);
}

void WINAPI FirstThreadEnds(void* value) {
    if (value == nullptr) return;
    SetEvent(firstEnding);
    WaitForSingleObject(loaderTaken, StepLimit);
}

void ReleaseLoader() {
    if (!std::exchange(loaderHeld, false)) return;
    unlockLoader(0, loaderCookie);
}

int WSAAPI Lookup(const char*, const char*, const addrinfo*, addrinfo** list) {
    if (lookups.fetch_add(1) == 0) FlsSetValue(exitSlot, &lookups);
    *list = nullptr;
    return EAI_NONAME;
}

int CreateThreadHook(pthread_t* thread, const pthread_attr_t* attributes, void* (*function)(void*), void* argument) {
    const int result = createThread(thread, attributes, function, argument);
    int state = PTHREAD_CREATE_JOINABLE;
    if (attributes != nullptr) pthread_attr_getdetachstate(attributes, &state);
    if (state == PTHREAD_CREATE_DETACHED) ReleaseLoader();
    return result;
}

int DetachThreadHook(pthread_t thread) {
    if (!loaderHeld) Require(WaitForSingleObject(firstEnding, StepLimit) == WAIT_OBJECT_0, "the first resolver thread did not end before its detach");
    const int result = detachThread(thread);
    ReleaseLoader();
    return result;
}

int Redirect(HMODULE module, const char* name, void* replacement) {
    auto* base = reinterpret_cast<std::uint8_t*>(module);
    const auto* headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto imports = headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (imports == 0) return 0;
    int redirected = 0;
    for (auto* library = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + imports); library->Name != 0; ++library) {
        if (library->OriginalFirstThunk == 0) continue;
        const auto* names = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + library->OriginalFirstThunk);
        auto* addresses = reinterpret_cast<IMAGE_THUNK_DATA*>(base + library->FirstThunk);
        for (; names->u1.AddressOfData != 0; ++names, ++addresses) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            if (std::strcmp(reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData)->Name, name) != 0) continue;
            DWORD protection = 0;
            Require(VirtualProtect(&addresses->u1.Function, sizeof(addresses->u1.Function), PAGE_READWRITE, &protection) != 0, "an import could not be made writable");
            addresses->u1.Function = reinterpret_cast<ULONG_PTR>(replacement);
            VirtualProtect(&addresses->u1.Function, sizeof(addresses->u1.Function), protection, &protection);
            ++redirected;
        }
    }
    return redirected;
}

void* Stay(void*) {
    Sleep(INFINITE);
    return nullptr;
}

DWORD WINAPI AbortLateConnect(void*) {
    Sleep(2 * StepLimit);
    if (!finished.load()) sceNetResolverConnectAbort(waiting, 0);
    return 0;
}
}

int main() {
    Require(sceNetInit_nid_postfix() == 0, "net init failed");
    alignas(16) std::array<std::uint8_t, 0x1E0> storage{};
    waiting = reinterpret_cast<NetResolverConnection*>(storage.data());
    Require(sceNetResolverConnectCreate("thread-reuse", 1, waiting, 0) == 0, "connection create failed");

    const auto net = GetModuleHandleW(L"libSceNet.prx");
    const auto threads = GetModuleHandleW(L"libwinpthread-1.dll");
    const auto standard = GetModuleHandleW(L"libstdc++-6.dll");
    const auto system = GetModuleHandleW(L"ntdll.dll");
    Require(net != nullptr && threads != nullptr && standard != nullptr, "a shared library is not loaded");
    createThread = reinterpret_cast<CreateThreadCall>(reinterpret_cast<void*>(GetProcAddress(threads, "pthread_create")));
    detachThread = reinterpret_cast<DetachThreadCall>(reinterpret_cast<void*>(GetProcAddress(threads, "pthread_detach")));
    const auto lockLoader = reinterpret_cast<LockLoader>(reinterpret_cast<void*>(GetProcAddress(system, "LdrLockLoaderLock")));
    unlockLoader = reinterpret_cast<UnlockLoader>(reinterpret_cast<void*>(GetProcAddress(system, "LdrUnlockLoaderLock")));
    Require(createThread != nullptr && detachThread != nullptr && lockLoader != nullptr && unlockLoader != nullptr, "a runtime function is missing");

    firstEnding = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    loaderTaken = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    exitSlot = FlsAlloc(FirstThreadEnds);
    Require(firstEnding != nullptr && loaderTaken != nullptr && exitSlot != FLS_OUT_OF_INDEXES, "test setup failed");
    for (int index = 0; index < 32; ++index) {
        pthread_t thread;
        Require(createThread(&thread, nullptr, Stay, nullptr) == 0, "a waiting thread did not start");
    }
    Require(CreateThread(nullptr, 0, AbortLateConnect, nullptr, 0, nullptr) != nullptr, "the watchdog did not start");

    Require(Redirect(net, "getaddrinfo", reinterpret_cast<void*>(&Lookup)) == 1, "libSceNet does not import getaddrinfo");
    Redirect(net, "pthread_create", reinterpret_cast<void*>(&CreateThreadHook));
    Redirect(standard, "pthread_create", reinterpret_cast<void*>(&CreateThreadHook));
    Redirect(standard, "pthread_detach", reinterpret_cast<void*>(&DetachThreadHook));

    Require(sceNetResolverConnect(waiting, "first.invalid", 80, nullptr) == NotFound && lookups.load() == 1, "the first lookup changed");
    Require(WaitForSingleObject(firstEnding, StepLimit) == WAIT_OBJECT_0, "the first resolver thread did not end");
    Require(lockLoader(0, nullptr, &loaderCookie) == 0, "the loader lock was not taken");
    loaderHeld = true;
    SetEvent(loaderTaken);
    Sleep(200);
    const int second = sceNetResolverConnect(waiting, "second.invalid", 80, nullptr);
    finished.store(true);
    Require(!loaderHeld, "the second resolver thread was not started by a redirected call");
    Require(lookups.load() == 2, "the second resolver thread never ran");
    Require(second == NotFound, "the second lookup changed");
    std::fflush(stdout);
    std::_Exit(0);
}
