#include "prx/libSceNpToolkit2/include/Api.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <unordered_map>

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestErrno.hpp"

namespace {

constexpr int kErrorLockedResponse = static_cast<int>(0x80552e02);
constexpr int kErrorAlreadyInitialized = static_cast<int>(0x80552e03);
constexpr int kErrorNotInitialized = static_cast<int>(0x80552e04);
constexpr int kErrorIncorrectArguments = static_cast<int>(0x80552e05);
constexpr int kNpErrorSignedOut = static_cast<int>(0x80550006);

struct ErrnoGuard {
    int hostErrno;
    int guestErrno;

    ErrnoGuard() : hostErrno(errno), guestErrno(*__error_nid_postfix()) {}

    ~ErrnoGuard() {
        errno = hostErrno;
        *__error_nid_postfix() = guestErrno;
    }
};

struct ResponseState {
    int returnCode = 0;
    bool locked = false;
    void* serverError = nullptr;
};

std::mutex g_stateMutex;
bool g_initialized = false;
std::unordered_map<const void*, ResponseState> g_responses;

bool CopyIn(void* destination, const void* source, const std::size_t bytes) {
    if (source == nullptr) return false;
    const ErrnoGuard guard;
    return GuestCopyIn_nid_no_patch(destination, source, bytes);
}

bool CopyOut(void* destination, const void* source, const std::size_t bytes) {
    if (destination == nullptr) return false;
    const ErrnoGuard guard;
    return GuestCopyOut_nid_no_patch(destination, source, bytes);
}

bool ProbeReadable(const void* source) {
    std::uint8_t byte = 0;
    return CopyIn(&byte, source, sizeof(byte));
}

bool ProbeWritable(void* destination) {
    std::uint8_t byte = 0;
    if (!CopyIn(&byte, destination, sizeof(byte))) return false;
    return CopyOut(destination, &byte, sizeof(byte));
}

void RegisterResponse(void* self) {
    if (!ProbeReadable(self)) return;
    std::lock_guard lock(g_stateMutex);
    g_responses[self] = ResponseState{};
}

void UnregisterResponse(void* self) {
    if (self == nullptr) return;
    std::lock_guard lock(g_stateMutex);
    g_responses.erase(self);
}

int SubmitOfflineRequest(const void* request, void* response) {
    {
        std::lock_guard lock(g_stateMutex);
        if (!g_initialized) return kErrorNotInitialized;
    }
    if (!ProbeReadable(request) || !ProbeReadable(response)) return kErrorIncorrectArguments;
    std::lock_guard lock(g_stateMutex);
    if (!g_initialized) return kErrorNotInitialized;
    const auto it = g_responses.find(response);
    if (it != g_responses.end()) {
        if (it->second.locked) return kErrorLockedResponse;
        it->second.returnCode = kNpErrorSignedOut;
    }
    return kNpErrorSignedOut;
}

int SubmitUnimplementedTrophyRequest(const void* request, void* response, const char* funcName) {
    {
        std::lock_guard lock(g_stateMutex);
        if (!g_initialized) return kErrorNotInitialized;
    }
    if (!ProbeReadable(request) || !ProbeReadable(response)) return kErrorIncorrectArguments;
    {
        std::lock_guard lock(g_stateMutex);
        if (!g_initialized) return kErrorNotInitialized;
        const auto it = g_responses.find(response);
        if (it != g_responses.end() && it->second.locked) return kErrorLockedResponse;
    }
    NotImplemented_nid_no_patch(funcName);
}

} // namespace

extern "C" {

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request10InitParamsC1Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request10InitParamsC2Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request10InitParamsD1Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request10InitParamsD2Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request10TermParamsC1Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request10TermParamsC2Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request10TermParamsD1Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request10TermParamsD2Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request11AddCallbackC1Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request11AddCallbackC2Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request11AddCallbackD1Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request11AddCallbackD2Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request14RemoveCallbackC1Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request14RemoveCallbackC2Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request14RemoveCallbackD1Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request14RemoveCallbackD2Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request16TerminateServiceC1Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request16TerminateServiceC2Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request16TerminateServiceD1Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core7Request16TerminateServiceD2Ev(void* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core11RequestBaseC1ENS3_11ServiceTypeENS3_12FunctionTypeE(NpToolkit2RequestBase* self, const std::uint32_t serviceType, const std::uint32_t functionType) {
    const NpToolkit2RequestBase value{serviceType, functionType};
    CopyOut(self, &value, sizeof(value));
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core11RequestBaseC2ENS3_11ServiceTypeENS3_12FunctionTypeE(NpToolkit2RequestBase* self, const std::uint32_t serviceType, const std::uint32_t functionType) {
    _ZN3sce7Toolkit2NP2V24Core11RequestBaseC1ENS3_11ServiceTypeENS3_12FunctionTypeE(self, serviceType, functionType);
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core11RequestBaseC1ERKS4_(NpToolkit2RequestBase* self, const NpToolkit2RequestBase* other) {
    NpToolkit2RequestBase value{};
    if (!CopyIn(&value, other, sizeof(value))) return;
    CopyOut(self, &value, sizeof(value));
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core11RequestBaseC2ERKS4_(NpToolkit2RequestBase* self, const NpToolkit2RequestBase* other) {
    _ZN3sce7Toolkit2NP2V24Core11RequestBaseC1ERKS4_(self, other);
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core11RequestBaseD1Ev(NpToolkit2RequestBase* self) {
    (void)self;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core11RequestBaseD2Ev(NpToolkit2RequestBase* self) {
    (void)self;
}

NpToolkit2RequestBase* APS5_VABI _ZN3sce7Toolkit2NP2V24Core11RequestBaseaSERKS4_(NpToolkit2RequestBase* self, const NpToolkit2RequestBase* other) {
    if (self != other) {
        NpToolkit2RequestBase value{};
        if (CopyIn(&value, other, sizeof(value))) CopyOut(self, &value, sizeof(value));
    }
    return self;
}

std::uint32_t APS5_VABI _ZNK3sce7Toolkit2NP2V24Core11RequestBase14getServiceTypeEv(const NpToolkit2RequestBase* self) {
    NpToolkit2RequestBase value{};
    if (!CopyIn(&value, self, sizeof(value))) return 0;
    return value.serviceType;
}

std::uint32_t APS5_VABI _ZNK3sce7Toolkit2NP2V24Core11RequestBase15getFunctionTypeEv(const NpToolkit2RequestBase* self) {
    NpToolkit2RequestBase value{};
    if (!CopyIn(&value, self, sizeof(value))) return 0;
    return value.functionType;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core12ResponseBaseC1Ev(void* self) {
    RegisterResponse(self);
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core12ResponseBaseC2Ev(void* self) {
    RegisterResponse(self);
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core12ResponseBaseD1Ev(void* self) {
    UnregisterResponse(self);
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core12ResponseBaseD2Ev(void* self) {
    UnregisterResponse(self);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V24Core12ResponseBase13getReturnCodeEv(const void* self) {
    if (!ProbeReadable(self)) return kErrorIncorrectArguments;
    std::lock_guard lock(g_stateMutex);
    const auto it = g_responses.find(self);
    return it != g_responses.end() ? it->second.returnCode : 0;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core12ResponseBase13setReturnCodeEi(void* self, const int returnCode) {
    if (!ProbeReadable(self)) return;
    std::lock_guard lock(g_stateMutex);
    const auto it = g_responses.find(self);
    if (it != g_responses.end()) it->second.returnCode = returnCode;
}

bool APS5_VABI _ZN3sce7Toolkit2NP2V24Core12ResponseBase8isLockedEv(const void* self) {
    if (!ProbeReadable(self)) return false;
    std::lock_guard lock(g_stateMutex);
    const auto it = g_responses.find(self);
    return it != g_responses.end() && it->second.locked;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core12ResponseBase9setLockedEb(void* self, const bool locked) {
    if (!ProbeReadable(self)) return;
    std::lock_guard lock(g_stateMutex);
    const auto it = g_responses.find(self);
    if (it != g_responses.end()) it->second.locked = locked;
}

void* APS5_VABI _ZN3sce7Toolkit2NP2V24Core12ResponseBase14getServerErrorEv(const void* self) {
    if (!ProbeReadable(self)) return nullptr;
    std::lock_guard lock(g_stateMutex);
    const auto it = g_responses.find(self);
    return it != g_responses.end() ? it->second.serverError : nullptr;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core12ResponseBase14setServerErrorEPNS3_11ServerErrorE(void* self, void* serverError) {
    if (!ProbeReadable(self)) return;
    std::lock_guard lock(g_stateMutex);
    const auto it = g_responses.find(self);
    if (it != g_responses.end()) it->second.serverError = serverError;
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core12ResponseBase11resetValuesEv(void* self) {
    if (!ProbeReadable(self)) return;
    std::lock_guard lock(g_stateMutex);
    const auto it = g_responses.find(self);
    if (it != g_responses.end()) it->second = ResponseState{};
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core8ResponseINS3_5EmptyEEC1Ev(void* self) {
    RegisterResponse(self);
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core8ResponseINS3_5EmptyEEC2Ev(void* self) {
    RegisterResponse(self);
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core8ResponseINS3_5EmptyEED1Ev(void* self) {
    UnregisterResponse(self);
}

void APS5_VABI _ZN3sce7Toolkit2NP2V24Core8ResponseINS3_5EmptyEED2Ev(void* self) {
    UnregisterResponse(self);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V24Core8ResponseINS3_5EmptyEE5resetEv(void* self) {
    if (!ProbeReadable(self)) return kErrorIncorrectArguments;
    std::lock_guard lock(g_stateMutex);
    const auto it = g_responses.find(self);
    if (it == g_responses.end()) return 0;
    if (it->second.locked) return kErrorLockedResponse;
    it->second = ResponseState{};
    return 0;
}

int APS5_VABI _ZN3sce7Toolkit2NP2V24Core4initERKNS3_7Request10InitParamsE(const void* params) {
    if (!ProbeReadable(params)) return kErrorIncorrectArguments;
    std::lock_guard lock(g_stateMutex);
    if (g_initialized) return kErrorAlreadyInitialized;
    g_initialized = true;
    return 0;
}

int APS5_VABI _ZN3sce7Toolkit2NP2V24Core4termERKNS3_7Request10TermParamsE(const void* params) {
    if (!ProbeReadable(params)) return kErrorIncorrectArguments;
    std::lock_guard lock(g_stateMutex);
    if (!g_initialized) return kErrorNotInitialized;
    g_initialized = false;
    return 0;
}

int APS5_VABI _ZN3sce7Toolkit2NP2V24Core12abortRequestEi(const int requestId) {
    std::lock_guard lock(g_stateMutex);
    if (!g_initialized) return kErrorNotInitialized;
    if (requestId <= 0) return kErrorIncorrectArguments;
    return kErrorIncorrectArguments;
}

int APS5_VABI _ZN3sce7Toolkit2NP2V24Core11addCallbackERKNS3_7Request11AddCallbackE(const void* request) {
    {
        std::lock_guard lock(g_stateMutex);
        if (!g_initialized) return kErrorNotInitialized;
    }
    if (!ProbeReadable(request)) return kErrorIncorrectArguments;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V24Core14removeCallbackERKNS3_7Request14RemoveCallbackE(const void* request) {
    {
        std::lock_guard lock(g_stateMutex);
        if (!g_initialized) return kErrorNotInitialized;
    }
    if (!ProbeReadable(request)) return kErrorIncorrectArguments;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V24Core16terminateServiceERKNS3_7Request16TerminateServiceEPNS3_8ResponseINS3_5EmptyEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V24Core18getMemoryPoolStatsERNS3_15MemoryPoolStatsE(void* stats) {
    {
        std::lock_guard lock(g_stateMutex);
        if (!g_initialized) return kErrorNotInitialized;
    }
    if (!ProbeWritable(stats)) return kErrorIncorrectArguments;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V24Core20getErrorCodeAsStringEiRNS3_15StringifyResultE(const int errorCode, void* result) {
    (void)errorCode;
    if (!ProbeWritable(result)) return kErrorIncorrectArguments;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V24Core22getServiceTypeAsStringENS3_11ServiceTypeERNS3_15StringifyResultE(const std::uint32_t serviceType, void* result) {
    (void)serviceType;
    if (!ProbeWritable(result)) return kErrorIncorrectArguments;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V24Core23getFunctionTypeAsStringENS3_12FunctionTypeERNS3_15StringifyResultE(const std::uint32_t functionType, void* result) {
    (void)functionType;
    if (!ProbeWritable(result)) return kErrorIncorrectArguments;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V27NpUtils17checkAvailabilityERKNS3_7Request17CheckAvailabilityEPNS2_4Core8ResponseINS8_5EmptyEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V27NpUtils17checkPsPlusAccessERKNS3_7Request17CheckPsPlusAccessEPNS2_4Core8ResponseINS8_5EmptyEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V27NpUtils19displaySigninDialogERKNS3_7Request19DisplaySigninDialogEPNS2_4Core8ResponseINS8_5EmptyEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V27NpUtils22getAccountIdByOnlineIdERKNS3_7Request22GetAccountIdByOnlineIdEPNS2_4Core8ResponseINS3_5IdMapEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V27NpUtils22getOnlineIdByAccountIdERKNS3_7Request22GetOnlineIdByAccountIdEPNS2_4Core8ResponseINS3_5IdMapEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V27NpUtils24setTitleIdForDevelopmentERKNS3_7Request24SetTitleIdForDevelopmentEPNS2_4Core8ResponseINS8_5EmptyEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V211UserProfile13getNpProfilesERKNS3_7Request13GetNpProfilesEPNS2_4Core8ResponseINS3_10NpProfilesEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V211UserProfile24displayUserProfileDialogERKNS3_7Request24DisplayUserProfileDialogEPNS2_4Core8ResponseINS8_5EmptyEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V211UserProfile27displayGriefReportingDialogERKNS3_7Request27DisplayGriefReportingDialogEPNS2_4Core8ResponseINS8_5EmptyEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V211UserProfile27getVerifiedAccountsForTitleERKNS3_7Request27GetVerifiedAccountsForTitleEPNS2_4Core8ResponseINS3_10NpProfilesEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V26Trophy18registerTrophyPackERKNS3_7Request18RegisterTrophyPackEPNS2_4Core8ResponseINS8_5EmptyEEE(const void* request, void* response) {
    return SubmitUnimplementedTrophyRequest(request, response, __func__);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V26Trophy6unlockERKNS3_7Request6UnlockEPNS2_4Core8ResponseINS8_5EmptyEEE(const void* request, void* response) {
    return SubmitUnimplementedTrophyRequest(request, response, __func__);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V26Trophy19getUnlockedTrophiesERKNS3_7Request19GetUnlockedTrophiesEPNS2_4Core8ResponseINS3_16UnlockedTrophiesEEE(const void* request, void* response) {
    return SubmitUnimplementedTrophyRequest(request, response, __func__);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V26Trophy20getTrophyPackSummaryERKNS3_7Request20GetTrophyPackSummaryEPNS2_4Core8ResponseINS3_17TrophyPackSummaryEEE(const void* request, void* response) {
    return SubmitUnimplementedTrophyRequest(request, response, __func__);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V26Trophy18getTrophyPackGroupERKNS3_7Request18GetTrophyPackGroupEPNS2_4Core8ResponseINS3_15TrophyPackGroupEEE(const void* request, void* response) {
    return SubmitUnimplementedTrophyRequest(request, response, __func__);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V26Trophy19getTrophyPackTrophyERKNS3_7Request19GetTrophyPackTrophyEPNS2_4Core8ResponseINS3_16TrophyPackTrophyEEE(const void* request, void* response) {
    return SubmitUnimplementedTrophyRequest(request, response, __func__);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V26Trophy13setScreenshotERKNS3_7Request13SetScreenshotEPNS2_4Core8ResponseINS8_5EmptyEEE(const void* request, void* response) {
    return SubmitUnimplementedTrophyRequest(request, response, __func__);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V26Trophy23displayTrophyListDialogERKNS3_7Request23DisplayTrophyListDialogEPNS2_4Core8ResponseINS8_5EmptyEEE(const void* request, void* response) {
    return SubmitUnimplementedTrophyRequest(request, response, __func__);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V27Session6createERKNS3_7Request6CreateEPNS2_4Core8ResponseINS3_9SessionIdEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V27Session4joinERKNS3_7Request4JoinEPNS2_4Core8ResponseINS8_5EmptyEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V27Session5leaveERKNS3_7Request5LeaveEPNS2_4Core8ResponseINS8_5EmptyEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V27Session6searchERKNS3_7Request6SearchEPNS2_4Core8ResponseINS3_8SessionsEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V27Session6updateERKNS3_7Request6UpdateEPNS2_4Core8ResponseINS8_5EmptyEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V27Session7getInfoERKNS3_7Request7GetInfoEPNS2_4Core8ResponseINS3_7SessionEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V27Session7getDataERKNS3_7Request7GetDataEPNS2_4Core8ResponseINS3_11SessionDataEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V27Session14sendInvitationERKNS3_7Request14SendInvitationEPNS2_4Core8ResponseINS8_5EmptyEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V27Session17consumeInvitationERKNS3_7Request17ConsumeInvitationEPNS2_4Core8ResponseINS8_5EmptyEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V27Session17getInvitationDataERKNS3_7Request17GetInvitationDataEPNS2_4Core8ResponseINS3_14InvitationDataEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V27Session22getReceivedInvitationsERKNS3_7Request22GetReceivedInvitationsEPNS2_4Core8ResponseINS3_11InvitationsEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

int APS5_VABI _ZN3sce7Toolkit2NP2V27Session32displayReceivedInvitationsDialogERKNS3_7Request32DisplayReceivedInvitationsDialogEPNS2_4Core8ResponseINS8_5EmptyEEE(const void* request, void* response) {
    return SubmitOfflineRequest(request, response);
}

}
