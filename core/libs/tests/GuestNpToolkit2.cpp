#include "prx/libSceNpToolkit2/include/Api.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestErrno.hpp"

namespace {

constexpr int kErrorLockedResponse = static_cast<int>(0x80552e02);
constexpr int kErrorAlreadyInitialized = static_cast<int>(0x80552e03);
constexpr int kErrorNotInitialized = static_cast<int>(0x80552e04);
constexpr int kErrorIncorrectArguments = static_cast<int>(0x80552e05);
constexpr int kNpErrorSignedOut = static_cast<int>(0x80550006);

void RequireAt(const bool value, const int line) {
    if (!value) {
        std::fprintf(stderr, "GuestNpToolkit2 check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) RequireAt((value), __LINE__)

void ClobberErrno(std::uintptr_t, std::size_t) {
    errno = 99;
    *__error_nid_postfix() = 88;
}

template <typename TCallable>
void RequireThrows(TCallable&& callable) {
    bool threw = false;
    try {
        callable();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw);
}

} // namespace

int main() {
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);

    std::uint8_t initParams[160] = {};
    std::uint8_t termParams[16] = {};
    std::uint8_t requestBuf[64] = {};
    std::uint8_t responseBuf[64] = {};
    std::uint8_t statsBuf[64] = {};
    std::uint8_t stringifyBuf[64] = {};
    std::uint8_t serverErrorBuf[16] = {};

    _ZN3sce7Toolkit2NP2V24Core7Request10InitParamsC1Ev(initParams);
    _ZN3sce7Toolkit2NP2V24Core7Request10TermParamsC1Ev(termParams);
    _ZN3sce7Toolkit2NP2V24Core7Request11AddCallbackC1Ev(requestBuf);
    _ZN3sce7Toolkit2NP2V24Core7Request14RemoveCallbackC1Ev(requestBuf);
    _ZN3sce7Toolkit2NP2V24Core7Request16TerminateServiceC1Ev(requestBuf);
    _ZN3sce7Toolkit2NP2V24Core8ResponseINS3_5EmptyEEC1Ev(responseBuf);

    Require(_ZN3sce7Toolkit2NP2V24Core4termERKNS3_7Request10TermParamsE(termParams) == kErrorNotInitialized);
    Require(_ZN3sce7Toolkit2NP2V24Core12abortRequestEi(1) == kErrorNotInitialized);
    Require(_ZN3sce7Toolkit2NP2V24Core11addCallbackERKNS3_7Request11AddCallbackE(requestBuf) == kErrorNotInitialized);
    Require(_ZN3sce7Toolkit2NP2V24Core14removeCallbackERKNS3_7Request14RemoveCallbackE(requestBuf) == kErrorNotInitialized);
    Require(_ZN3sce7Toolkit2NP2V24Core18getMemoryPoolStatsERNS3_15MemoryPoolStatsE(statsBuf) == kErrorNotInitialized);
    Require(_ZN3sce7Toolkit2NP2V24Core16terminateServiceERKNS3_7Request16TerminateServiceEPNS3_8ResponseINS3_5EmptyEEE(requestBuf, responseBuf) == kErrorNotInitialized);
    Require(_ZN3sce7Toolkit2NP2V27NpUtils17checkAvailabilityERKNS3_7Request17CheckAvailabilityEPNS2_4Core8ResponseINS8_5EmptyEEE(requestBuf, responseBuf) == kErrorNotInitialized);
    Require(_ZN3sce7Toolkit2NP2V211UserProfile13getNpProfilesERKNS3_7Request13GetNpProfilesEPNS2_4Core8ResponseINS3_10NpProfilesEEE(requestBuf, responseBuf) == kErrorNotInitialized);
    Require(_ZN3sce7Toolkit2NP2V27Session6createERKNS3_7Request6CreateEPNS2_4Core8ResponseINS3_9SessionIdEEE(requestBuf, responseBuf) == kErrorNotInitialized);
    Require(_ZN3sce7Toolkit2NP2V26Trophy18registerTrophyPackERKNS3_7Request18RegisterTrophyPackEPNS2_4Core8ResponseINS8_5EmptyEEE(requestBuf, responseBuf) == kErrorNotInitialized);

    errno = 71;
    Require(_ZN3sce7Toolkit2NP2V24Core4initERKNS3_7Request10InitParamsE(nullptr) == kErrorIncorrectArguments);
    Require(errno == 71 && *__error_nid_postfix() == 71);
    Require(_ZN3sce7Toolkit2NP2V24Core4initERKNS3_7Request10InitParamsE(reinterpret_cast<const void*>(0x10)) == kErrorIncorrectArguments);
    Require(errno == 71 && *__error_nid_postfix() == 71);
    Require(_ZN3sce7Toolkit2NP2V24Core4termERKNS3_7Request10TermParamsE(nullptr) == kErrorIncorrectArguments);
    Require(_ZN3sce7Toolkit2NP2V24Core4termERKNS3_7Request10TermParamsE(reinterpret_cast<const void*>(0x10)) == kErrorIncorrectArguments);
    Require(errno == 71 && *__error_nid_postfix() == 71);

    Require(_ZN3sce7Toolkit2NP2V24Core4initERKNS3_7Request10InitParamsE(initParams) == 0);
    Require(errno == 71 && *__error_nid_postfix() == 71);
    Require(_ZN3sce7Toolkit2NP2V24Core4initERKNS3_7Request10InitParamsE(initParams) == kErrorAlreadyInitialized);
    Require(_ZN3sce7Toolkit2NP2V24Core12abortRequestEi(0) == kErrorIncorrectArguments);
    Require(_ZN3sce7Toolkit2NP2V24Core12abortRequestEi(-5) == kErrorIncorrectArguments);
    Require(_ZN3sce7Toolkit2NP2V24Core12abortRequestEi(12) == kErrorIncorrectArguments);

    NpToolkit2RequestBase reqA{};
    NpToolkit2RequestBase reqB{};
    NpToolkit2RequestBase reqC{};
    _ZN3sce7Toolkit2NP2V24Core11RequestBaseC1ENS3_11ServiceTypeENS3_12FunctionTypeE(&reqA, 3u, 17u);
    Require(_ZNK3sce7Toolkit2NP2V24Core11RequestBase14getServiceTypeEv(&reqA) == 3u);
    Require(_ZNK3sce7Toolkit2NP2V24Core11RequestBase15getFunctionTypeEv(&reqA) == 17u);
    _ZN3sce7Toolkit2NP2V24Core11RequestBaseC1ERKS4_(&reqB, &reqA);
    Require(_ZNK3sce7Toolkit2NP2V24Core11RequestBase14getServiceTypeEv(&reqB) == 3u);
    Require(_ZNK3sce7Toolkit2NP2V24Core11RequestBase15getFunctionTypeEv(&reqB) == 17u);
    Require(_ZN3sce7Toolkit2NP2V24Core11RequestBaseaSERKS4_(&reqC, &reqB) == &reqC);
    Require(_ZNK3sce7Toolkit2NP2V24Core11RequestBase14getServiceTypeEv(&reqC) == 3u);
    Require(_ZNK3sce7Toolkit2NP2V24Core11RequestBase15getFunctionTypeEv(&reqC) == 17u);
    Require(_ZNK3sce7Toolkit2NP2V24Core11RequestBase14getServiceTypeEv(nullptr) == 0u);
    Require(_ZNK3sce7Toolkit2NP2V24Core11RequestBase15getFunctionTypeEv(reinterpret_cast<const NpToolkit2RequestBase*>(0x10)) == 0u);
    Require(errno == 71 && *__error_nid_postfix() == 71);
    _ZN3sce7Toolkit2NP2V24Core11RequestBaseD1Ev(&reqA);
    _ZN3sce7Toolkit2NP2V24Core11RequestBaseD1Ev(&reqB);
    _ZN3sce7Toolkit2NP2V24Core11RequestBaseD1Ev(&reqC);

    Require(_ZN3sce7Toolkit2NP2V24Core12ResponseBase13getReturnCodeEv(responseBuf) == 0);
    Require(!_ZN3sce7Toolkit2NP2V24Core12ResponseBase8isLockedEv(responseBuf));
    Require(_ZN3sce7Toolkit2NP2V24Core12ResponseBase14getServerErrorEv(responseBuf) == nullptr);
    _ZN3sce7Toolkit2NP2V24Core12ResponseBase13setReturnCodeEi(responseBuf, 123);
    _ZN3sce7Toolkit2NP2V24Core12ResponseBase9setLockedEb(responseBuf, true);
    _ZN3sce7Toolkit2NP2V24Core12ResponseBase14setServerErrorEPNS3_11ServerErrorE(responseBuf, serverErrorBuf);
    Require(_ZN3sce7Toolkit2NP2V24Core12ResponseBase13getReturnCodeEv(responseBuf) == 123);
    Require(_ZN3sce7Toolkit2NP2V24Core12ResponseBase8isLockedEv(responseBuf));
    Require(_ZN3sce7Toolkit2NP2V24Core12ResponseBase14getServerErrorEv(responseBuf) == serverErrorBuf);
    Require(_ZN3sce7Toolkit2NP2V24Core8ResponseINS3_5EmptyEE5resetEv(responseBuf) == kErrorLockedResponse);
    Require(_ZN3sce7Toolkit2NP2V27NpUtils17checkAvailabilityERKNS3_7Request17CheckAvailabilityEPNS2_4Core8ResponseINS8_5EmptyEEE(requestBuf, responseBuf) == kErrorLockedResponse);
    _ZN3sce7Toolkit2NP2V24Core12ResponseBase9setLockedEb(responseBuf, false);
    Require(_ZN3sce7Toolkit2NP2V24Core8ResponseINS3_5EmptyEE5resetEv(responseBuf) == 0);
    Require(_ZN3sce7Toolkit2NP2V24Core12ResponseBase13getReturnCodeEv(responseBuf) == 0);
    Require(_ZN3sce7Toolkit2NP2V24Core12ResponseBase14getServerErrorEv(responseBuf) == nullptr);
    Require(_ZN3sce7Toolkit2NP2V24Core8ResponseINS3_5EmptyEE5resetEv(nullptr) == kErrorIncorrectArguments);
    Require(_ZN3sce7Toolkit2NP2V24Core8ResponseINS3_5EmptyEE5resetEv(reinterpret_cast<void*>(0x10)) == kErrorIncorrectArguments);
    std::uint8_t unregisteredBuf[16] = {};
    _ZN3sce7Toolkit2NP2V24Core12ResponseBase13setReturnCodeEi(unregisteredBuf, 456);
    _ZN3sce7Toolkit2NP2V24Core12ResponseBase9setLockedEb(unregisteredBuf, true);
    Require(_ZN3sce7Toolkit2NP2V24Core12ResponseBase13getReturnCodeEv(unregisteredBuf) == 0);
    Require(!_ZN3sce7Toolkit2NP2V24Core12ResponseBase8isLockedEv(unregisteredBuf));
    Require(_ZN3sce7Toolkit2NP2V24Core8ResponseINS3_5EmptyEE5resetEv(unregisteredBuf) == 0);
    Require(errno == 71 && *__error_nid_postfix() == 71);

    Require(_ZN3sce7Toolkit2NP2V27NpUtils17checkAvailabilityERKNS3_7Request17CheckAvailabilityEPNS2_4Core8ResponseINS8_5EmptyEEE(nullptr, responseBuf) == kErrorIncorrectArguments);
    Require(_ZN3sce7Toolkit2NP2V27NpUtils17checkAvailabilityERKNS3_7Request17CheckAvailabilityEPNS2_4Core8ResponseINS8_5EmptyEEE(requestBuf, nullptr) == kErrorIncorrectArguments);
    Require(_ZN3sce7Toolkit2NP2V27NpUtils17checkAvailabilityERKNS3_7Request17CheckAvailabilityEPNS2_4Core8ResponseINS8_5EmptyEEE(reinterpret_cast<const void*>(0x10), responseBuf) == kErrorIncorrectArguments);
    Require(_ZN3sce7Toolkit2NP2V27NpUtils17checkAvailabilityERKNS3_7Request17CheckAvailabilityEPNS2_4Core8ResponseINS8_5EmptyEEE(requestBuf, reinterpret_cast<void*>(0x10)) == kErrorIncorrectArguments);
    Require(errno == 71 && *__error_nid_postfix() == 71);

    Require(_ZN3sce7Toolkit2NP2V24Core16terminateServiceERKNS3_7Request16TerminateServiceEPNS3_8ResponseINS3_5EmptyEEE(requestBuf, responseBuf) == kNpErrorSignedOut);
    Require(_ZN3sce7Toolkit2NP2V24Core12ResponseBase13getReturnCodeEv(responseBuf) == kNpErrorSignedOut);
    Require(_ZN3sce7Toolkit2NP2V27NpUtils17checkAvailabilityERKNS3_7Request17CheckAvailabilityEPNS2_4Core8ResponseINS8_5EmptyEEE(requestBuf, responseBuf) == kNpErrorSignedOut);
    Require(_ZN3sce7Toolkit2NP2V27NpUtils17checkPsPlusAccessERKNS3_7Request17CheckPsPlusAccessEPNS2_4Core8ResponseINS8_5EmptyEEE(requestBuf, responseBuf) == kNpErrorSignedOut);
    Require(_ZN3sce7Toolkit2NP2V211UserProfile13getNpProfilesERKNS3_7Request13GetNpProfilesEPNS2_4Core8ResponseINS3_10NpProfilesEEE(requestBuf, responseBuf) == kNpErrorSignedOut);
    Require(_ZN3sce7Toolkit2NP2V27Session6createERKNS3_7Request6CreateEPNS2_4Core8ResponseINS3_9SessionIdEEE(requestBuf, responseBuf) == kNpErrorSignedOut);
    Require(_ZN3sce7Toolkit2NP2V27Session4joinERKNS3_7Request4JoinEPNS2_4Core8ResponseINS8_5EmptyEEE(requestBuf, responseBuf) == kNpErrorSignedOut);

    Require(_ZN3sce7Toolkit2NP2V24Core20getErrorCodeAsStringEiRNS3_15StringifyResultE(0, nullptr) == kErrorIncorrectArguments);
    Require(_ZN3sce7Toolkit2NP2V24Core20getErrorCodeAsStringEiRNS3_15StringifyResultE(0, reinterpret_cast<void*>(0x10)) == kErrorIncorrectArguments);
    Require(errno == 71 && *__error_nid_postfix() == 71);

    RequireThrows([&]() { _ZN3sce7Toolkit2NP2V24Core11addCallbackERKNS3_7Request11AddCallbackE(requestBuf); });
    RequireThrows([&]() { _ZN3sce7Toolkit2NP2V24Core14removeCallbackERKNS3_7Request14RemoveCallbackE(requestBuf); });
    RequireThrows([&]() { _ZN3sce7Toolkit2NP2V24Core18getMemoryPoolStatsERNS3_15MemoryPoolStatsE(statsBuf); });
    RequireThrows([&]() { _ZN3sce7Toolkit2NP2V24Core20getErrorCodeAsStringEiRNS3_15StringifyResultE(0, stringifyBuf); });
    RequireThrows([&]() { _ZN3sce7Toolkit2NP2V24Core22getServiceTypeAsStringENS3_11ServiceTypeERNS3_15StringifyResultE(0, stringifyBuf); });
    RequireThrows([&]() { _ZN3sce7Toolkit2NP2V24Core23getFunctionTypeAsStringENS3_12FunctionTypeERNS3_15StringifyResultE(0, stringifyBuf); });
    RequireThrows([&]() { _ZN3sce7Toolkit2NP2V26Trophy18registerTrophyPackERKNS3_7Request18RegisterTrophyPackEPNS2_4Core8ResponseINS8_5EmptyEEE(requestBuf, responseBuf); });
    RequireThrows([&]() { _ZN3sce7Toolkit2NP2V26Trophy6unlockERKNS3_7Request6UnlockEPNS2_4Core8ResponseINS8_5EmptyEEE(requestBuf, responseBuf); });

    Require(_ZN3sce7Toolkit2NP2V24Core4termERKNS3_7Request10TermParamsE(termParams) == 0);
    Require(_ZN3sce7Toolkit2NP2V24Core4termERKNS3_7Request10TermParamsE(termParams) == kErrorNotInitialized);
    Require(_ZN3sce7Toolkit2NP2V24Core4initERKNS3_7Request10InitParamsE(initParams) == 0);
    Require(_ZN3sce7Toolkit2NP2V24Core4termERKNS3_7Request10TermParamsE(termParams) == 0);

    _ZN3sce7Toolkit2NP2V24Core8ResponseINS3_5EmptyEED1Ev(responseBuf);
    _ZN3sce7Toolkit2NP2V24Core7Request16TerminateServiceD1Ev(requestBuf);
    _ZN3sce7Toolkit2NP2V24Core7Request14RemoveCallbackD1Ev(requestBuf);
    _ZN3sce7Toolkit2NP2V24Core7Request11AddCallbackD1Ev(requestBuf);
    _ZN3sce7Toolkit2NP2V24Core7Request10TermParamsD1Ev(termParams);
    _ZN3sce7Toolkit2NP2V24Core7Request10InitParamsD1Ev(initParams);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    return 0;
}
