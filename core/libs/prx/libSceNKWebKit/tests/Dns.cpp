#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "DNS check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

using NKWebKit::WtfAbi::String;

constexpr std::uint32_t noSdk = 0;

int calls = 0;
int deletions = 0;
bool throwsInCall = false;

const void* expectedCallable = nullptr;

void APS5_VABI Complete(void*) {
    std::abort();
}

void APS5_VABI Delete(void* callable) {
    Require(callable == expectedCallable);
    ++deletions;
}

void APS5_VABI Call(void* callable, const std::byte* result) {
    constexpr std::size_t hasAddresses = 16;
    constexpr int cannotResolve = 1;
    int error;
    std::memcpy(&error, result, sizeof(error));
    Require(callable == expectedCallable && deletions == 0 && error == cannotResolve && result[hasAddresses] == std::byte{0});
    ++calls;
    if (throwsInCall) throw std::runtime_error("callback");
}

struct ProgramHandler {
    void* functions[3] = {reinterpret_cast<void*>(Complete), reinterpret_cast<void*>(Delete), reinterpret_cast<void*>(Call)};
    void* callable[1] = {functions};
    void* callableAddress = callable;
};

void ResolveHost(const String* hostname, void* handler) {
    _ZN7WebCore10resolveDNSERKN3WTF6StringEmONS0_17CompletionHandlerIFvONSt12experimental15fundamentals_v38expectedINS0_6VectorINS_9IPAddressELm0ENS0_15CrashOnOverflowELm16ENS0_10FastMallocEEENS_8DNSErrorEEEEEE(
        hostname, 7, static_cast<NKWebKit::NetworkAbi::DNSCompletionHandler*>(handler));
}

void Resolve(std::uint32_t sdk, const String& hostname, bool answered) {
    ProgramSdk::Use(sdk);
    calls = 0;
    deletions = 0;
    ProgramHandler handler;
    expectedCallable = handler.callable;
    bool caught = false;
    try {
        ResolveHost(&hostname, &handler.callableAddress);
    } catch (const std::runtime_error&) {
        caught = true;
    }
    Require(caught == (answered && throwsInCall));
    Require(calls == answered && deletions == answered && handler.callableAddress == (answered ? nullptr : handler.callable));
}

template<typename Operation>
bool ThrowsInvalidArgument(Operation operation) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

void TestResolve() {
    const String missing;
    const String empty = _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(""), 0);
    const String host = _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>("a.example"), 9);
    for (const bool throwing : {false, true}) {
        throwsInCall = throwing;
        for (const auto sdk : {ProgramSdk::Sdk300, ProgramSdk::Sdk800, ProgramSdk::Sdk900, noSdk}) {
            Resolve(sdk, host, false);
            Resolve(sdk, missing, sdk == ProgramSdk::Sdk900);
            Resolve(sdk, empty, sdk == ProgramSdk::Sdk900);
        }
    }
    ProgramSdk::Use(ProgramSdk::Sdk900);
    void* unset = nullptr;
    Require(ThrowsInvalidArgument([&] { ResolveHost(&empty, nullptr); }));
    Require(ThrowsInvalidArgument([&] { ResolveHost(nullptr, &unset); }));
    Require(ThrowsInvalidArgument([&] { ResolveHost(&empty, &unset); }));
    ProgramSdk::Use(ProgramSdk::Sdk300);
}

}  // namespace

int main() {
    alignas(8) unsigned char nullString[8] = {};
    alignas(8) unsigned char before[8] = {};
    _ZN7WebCore11prefetchDNSERKN3WTF6StringE(nullString);
    Require(std::memcmp(nullString, before, sizeof(before)) == 0);

    alignas(8) unsigned char hostString[8];
    std::memset(hostString, 0x7c, sizeof(hostString));
    _ZN7WebCore11prefetchDNSERKN3WTF6StringE(hostString);
    for (unsigned char byte : hostString) Require(byte == 0x7c);

    _ZN7WebCore14stopResolveDNSEm(0);
    _ZN7WebCore14stopResolveDNSEm(1);
    _ZN7WebCore14stopResolveDNSEm(UINT64_MAX);
    ProgramSdk::Install();
    TestResolve();
    return 0;
}
