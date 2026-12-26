#include "prx/libSceNpCppWebApi/include/Api.hpp"
#include "NpCppWebApiFixture.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#elif defined(__GLIBC__)
#include <malloc.h>
#endif

namespace {

void Require(bool value, std::source_location at = std::source_location::current()) {
    if (!value) {
        std::fprintf(stderr, "requirement failed at %s:%u\n", at.file_name(), at.line());
        std::abort();
    }
}

template <typename T>
T Read(const std::uint8_t* object, const std::size_t offset) {
    T value;
    std::memcpy(&value, object + offset, sizeof(value));
    return value;
}

std::int64_t AllocatedBytes() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    Require(K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)) != 0);
    return static_cast<std::int64_t>(counters.PrivateUsage);
#elif defined(__GLIBC__)
    return static_cast<std::int64_t>(mallinfo2().uordblks);
#else
    return 0;
#endif
}

template <typename Create, typename SetCustomData>
void RequireCustomDataOwned(const std::size_t offset, void* context, const Create& create, const SetCustomData& setCustomData) {
    const std::string text(64 * 1024, 'x');
    const auto cycle = [&] {
        IntrusivePtr request{};
        Require(create(&request) == 0);
        auto* const object = static_cast<std::uint8_t*>(request.object);
        Require(setCustomData(object, text.c_str()) == 0);
        Require(text == Read<const char*>(object, offset + 0x08));
        request.deleter(request.object);
    };
    cycle();
    const std::int64_t before = AllocatedBytes();
    for (int i = 0; i < 512; ++i) cycle();
    Require(AllocatedBytes() - before < 8 * 1024 * 1024);
    IntrusivePtr request{};
    Require(create(&request) == 0);
    Require(Read<const void*>(static_cast<const std::uint8_t*>(request.object), offset + 0x18) == context);
    request.deleter(request.object);
}

template <typename T>
void Write(std::uint8_t* object, const std::size_t offset, const T value) {
    std::memcpy(object + offset, &value, sizeof(value));
}

constexpr auto CreateRemovedPlayer = _ZN3sce2Np9CppWebApi7Matches2V120RemovedPlayerFactory6createEPNS1_6Common10LibContextEPKcPNS5_12IntrusivePtrINS3_13RemovedPlayerEEE;
constexpr auto ReleaseRemovedPlayer = _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V113RemovedPlayerEED1Ev;
constexpr auto ConstructRemovedPlayers = _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V113RemovedPlayerEEEEC1EPNS2_10LibContextE;
constexpr auto PushRemovedPlayer = _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V113RemovedPlayerEEEE8pushBackERKS8_;
constexpr auto DestroyRemovedPlayers = _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V113RemovedPlayerEEEED1Ev;
constexpr auto CreateMember = _ZN3sce2Np9CppWebApi7Matches2V120RequestMemberFactory6createEPNS1_6Common10LibContextEPKcPNS5_12IntrusivePtrINS3_13RequestMemberEEE;
constexpr auto ReleaseMember = _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V113RequestMemberEED1Ev;
constexpr auto ConstructMembers = _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V113RequestMemberEEEEC1EPNS2_10LibContextE;
constexpr auto PushMember = _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V113RequestMemberEEEE8pushBackERKS8_;
constexpr auto DestroyMembers = _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V113RequestMemberEEEED1Ev;
constexpr auto CreateTeam = _ZN3sce2Np9CppWebApi7Matches2V123RequestMatchTeamFactory6createEPNS1_6Common10LibContextEPKcPNS5_12IntrusivePtrINS3_16RequestMatchTeamEEE;
constexpr auto SetTeamMembers = _ZN3sce2Np9CppWebApi7Matches2V116RequestMatchTeam10setMembersERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_13RequestMemberEEEEE;
constexpr auto ReleaseTeam = _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V116RequestMatchTeamEED1Ev;

void (APS5_VABI* originalDeleter)(void*);
void* trackedObject;
void* trackedContext;
IntrusivePtr* observedOutput;
int deletionCount;

void APS5_VABI TrackDeletion(void* object) {
    Require(object == trackedObject);
    if (observedOutput != nullptr) {
        Require(observedOutput->object == object);
        Require(observedOutput->libContext == trackedContext);
    }
    ++deletionCount;
    originalDeleter(object);
}

void ObserveDeletion(IntrusivePtr* handle, bool observeOutput = false) {
    Require(handle->object != nullptr && handle->deleter != nullptr);
    originalDeleter = handle->deleter;
    trackedObject = handle->object;
    trackedContext = handle->libContext;
    observedOutput = observeOutput ? handle : nullptr;
    deletionCount = 0;
    handle->deleter = &TrackDeletion;
}

void TestOwnedFactoryOutput() {
    NpCppWebApiTest::LibContext firstContext;
    NpCppWebApiTest::LibContext nextContext;
    IntrusivePtr output{};
    Require(CreateRemovedPlayer(firstContext.value(), "first", &output) == 0);
    ObserveDeletion(&output, true);
    Require(CreateRemovedPlayer(nextContext.value(), "second", &output) == 0);
    Require(deletionCount == 1);
    Require(output.object != nullptr && output.object != trackedObject);
    Require(output.deleter != &TrackDeletion && output.libContext == nextContext.value());
    Require(Read<std::int32_t>(static_cast<std::uint8_t*>(output.object), 0) == 1);
    Require(std::strcmp(Read<const char*>(static_cast<std::uint8_t*>(output.object), 24), "second") == 0);
    ReleaseRemovedPlayer(&output);
    Require(output.object == nullptr);
}

void TestSharedFactoryOutput() {
    NpCppWebApiTest::LibContext context;
    IntrusivePtr output{};
    IntrusivePtr owners{};
    Require(CreateRemovedPlayer(context.value(), "shared", &output) == 0);
    ObserveDeletion(&output);
    ConstructRemovedPlayers(&owners, context.value());
    Require(PushRemovedPlayer(&owners, &output) == 0);
    Require(CreateRemovedPlayer(context.value(), "replacement", &output) == 0);
    Require(deletionCount == 0);
    Require(Read<std::int32_t>(static_cast<std::uint8_t*>(trackedObject), 0) == 1);
    ReleaseRemovedPlayer(&output);
    DestroyRemovedPlayers(&owners);
    Require(deletionCount == 1);
}

void TestRejectedFactoryArguments() {
    NpCppWebApiTest::LibContext context;
    IntrusivePtr output{};
    Require(CreateRemovedPlayer(context.value(), "kept", &output) == 0);
    ObserveDeletion(&output, true);
    const IntrusivePtr before = output;
    Require(CreateRemovedPlayer(nullptr, "unused", &output) == static_cast<int>(0x80553503));
    Require(CreateRemovedPlayer(context.value(), "unused", nullptr) == static_cast<int>(0x80553503));
    Require(output.object == before.object && output.deleter == before.deleter && output.libContext == before.libContext);
    Require(deletionCount == 0);
    Require(Read<std::int32_t>(static_cast<std::uint8_t*>(output.object), 0) == 1);
    ReleaseRemovedPlayer(&output);
    Require(deletionCount == 1);
    IntrusivePtr memberOutput{};
    Require(CreateMember(nullptr, "member", &memberOutput) == static_cast<int>(0x80553503));
    Require(CreateMember(&context, "member", nullptr) == static_cast<int>(0x80553503));
    IntrusivePtr teamOutput{};
    Require(CreateTeam(nullptr, "team", &teamOutput) == static_cast<int>(0x80553503));
    Require(CreateTeam(&context, "team", nullptr) == static_cast<int>(0x80553503));
}

void TestFailedFactoryPayload() {
    NpCppWebApiTest::LibContext context;
    IntrusivePtr output{};
    Require(CreateRemovedPlayer(context.value(), "previous", &output) == 0);
    ObserveDeletion(&output, true);
    Require(CreateRemovedPlayer(context.value(), nullptr, &output) == static_cast<int>(0x80553503));
    Require(deletionCount == 1);
    Require(output.object != nullptr && output.object != trackedObject);
    Require(Read<std::int32_t>(static_cast<std::uint8_t*>(output.object), 0) == 1);
    Require(Read<const char*>(static_cast<std::uint8_t*>(output.object), 24) == nullptr);
    ReleaseRemovedPlayer(&output);
}

void TestFactoryReleasesMembers() {
    NpCppWebApiTest::LibContext context;
    IntrusivePtr member{};
    IntrusivePtr members{};
    IntrusivePtr team{};
    Require(CreateMember(context.value(), "member", &member) == 0);
    ConstructMembers(&members, context.value());
    Require(PushMember(&members, &member) == 0);
    ObserveDeletion(&members);
    Require(CreateTeam(context.value(), "first team", &team) == 0);
    Require(SetTeamMembers(team.object, &members) == 0);
    Require(CreateTeam(context.value(), "next team", &team) == 0);
    Require(deletionCount == 0);
    DestroyMembers(&members);
    Require(deletionCount == 1);
    Require(Read<std::int32_t>(static_cast<std::uint8_t*>(member.object), 0) == 1);
    ReleaseMember(&member);
    ReleaseTeam(&team);
}

void RunFactoryOwnershipChecks() {
    TestOwnedFactoryOutput();
    TestSharedFactoryOutput();
    TestRejectedFactoryArguments();
    TestFailedFactoryPayload();
    TestFactoryReleasesMembers();
}

}

void TestBookkeepingSurface() {
    std::uint64_t context = 1;
    IntrusivePtr response{};
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V119CreateMatchResponseEEC1Ev(&response);
    Require(response.object == nullptr && response.deleter == nullptr && response.libContext == nullptr);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V119CreateMatchResponseEED1Ev(&response);

    alignas(8) std::array<std::uint8_t, 0x50> vectorBody{};
    Write<std::uint64_t>(vectorBody.data(), 0x00, 0x434e507056656342ULL);
    Write<std::uint64_t>(vectorBody.data(), 0x40, 3);
    IntrusivePtr statistics{};
    statistics.object = vectorBody.data();
    statistics.libContext = &context;
    Require(_ZNK3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V119AdditionalStatisticEEEE4sizeEv(&statistics) == 3);
    Require(_ZNK3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V122RequestPlayerStatisticEEEE4sizeEv(&statistics) == 3);

    Require(_ZNK3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_7Matches2V119CreateMatchResponseEEENS4_INS2_18ResponseHeaderBaseEEEE11hasResponseEv(nullptr) == 0);
    Require(_ZNK3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_7Matches2V119CreateMatchResponseEEENS4_INS2_18ResponseHeaderBaseEEEE11getResponseERS8_(nullptr, nullptr) == static_cast<int>(0x80552907u));
}

int main(int argc, char** argv) {
    RunFactoryOwnershipChecks();
    TestBookkeepingSurface();
    if (argc == 2 && std::strcmp(argv[1], "factory-ownership") == 0) return 0;
    alignas(8) std::array<std::uint8_t, 0x200> request{};
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V111AddedPlayer12setAccountIdEPKc(request.data(), "value") == 0);
    Require(Read<const char*>(request.data(), 96 + 0x08) != nullptr && std::strcmp(Read<const char*>(request.data(), 96 + 0x08), "value") == 0);
    Require(request[128] == 1);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V111AddedPlayer13setPlayerNameEPKc(request.data(), "value") == 0);
    Require(Read<const char*>(request.data(), 56 + 0x08) != nullptr && std::strcmp(Read<const char*>(request.data(), 56 + 0x08), "value") == 0);
    Require(request[88] == 1);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V111AddedPlayer9setTeamIdEPKc(request.data(), "value") == 0);
    Require(Read<const char*>(request.data(), 136 + 0x08) != nullptr && std::strcmp(Read<const char*>(request.data(), 136 + 0x08), "value") == 0);
    Require(request[168] == 1);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V116RequestMatchTeam11setTeamNameEPKc(request.data(), "value") == 0);
    Require(Read<const char*>(request.data(), 48 + 0x08) != nullptr && std::strcmp(Read<const char*>(request.data(), 48 + 0x08), "value") == 0);
    Require(request[80] == 1);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V118CreateMatchRequest9setZoneIdEPKc(request.data(), "value") == 0);
    Require(Read<const char*>(request.data(), 56 + 0x08) != nullptr && std::strcmp(Read<const char*>(request.data(), 56 + 0x08), "value") == 0);
    Require(request[88] == 1);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V118RequestMatchPlayer12setAccountIdEPKc(request.data(), "value") == 0);
    Require(Read<const char*>(request.data(), 96 + 0x08) != nullptr && std::strcmp(Read<const char*>(request.data(), 96 + 0x08), "value") == 0);
    Require(request[128] == 1);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V118RequestMatchPlayer13setPlayerNameEPKc(request.data(), "value") == 0);
    Require(Read<const char*>(request.data(), 56 + 0x08) != nullptr && std::strcmp(Read<const char*>(request.data(), 56 + 0x08), "value") == 0);
    Require(request[88] == 1);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V124UpdateMatchDetailRequest9setZoneIdEPKc(request.data(), "value") == 0);
    Require(Read<const char*>(request.data(), 24 + 0x08) != nullptr && std::strcmp(Read<const char*>(request.data(), 24 + 0x08), "value") == 0);
    Require(request[56] == 1);
    std::memset(request.data(), 0, request.size());
    const int intValue = 0x1234;
    Require(_ZN3sce2Np9CppWebApi7Matches2V113RemovedPlayer9setReasonERKNS3_11LeaveReasonE(request.data(), &intValue) == 0);
    Require(Read<std::int32_t>(request.data(), 48) == intValue && request[52] == 1);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V116JoinMatchRequest17setNpServiceLabelERKi(request.data(), &intValue) == 0);
    Require(Read<std::int32_t>(request.data(), 16) == intValue && request[20] == 1);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V117LeaveMatchRequest17setNpServiceLabelERKi(request.data(), &intValue) == 0);
    Require(Read<std::int32_t>(request.data(), 16) == intValue && request[20] == 1);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V118CreateMatchRequest17setExpirationTimeERKi(request.data(), &intValue) == 0);
    Require(Read<std::int32_t>(request.data(), 92) == intValue && request[96] == 1);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V118CreateMatchRequest17setNpServiceLabelERKi(request.data(), &intValue) == 0);
    Require(Read<std::int32_t>(request.data(), 16) == intValue && request[20] == 1);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V119RequestMatchResults20setCooperativeResultERKNS3_24RequestCooperativeResultE(request.data(), &intValue) == 0);
    Require(Read<std::int32_t>(request.data(), 20) == intValue && request[24] == 1);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V120ReportResultsRequest17setNpServiceLabelERKi(request.data(), &intValue) == 0);
    Require(Read<std::int32_t>(request.data(), 16) == intValue && request[20] == 1);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V124UpdateMatchDetailRequest17setExpirationTimeERKi(request.data(), &intValue) == 0);
    Require(Read<std::int32_t>(request.data(), 60) == intValue && request[64] == 1);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V124UpdateMatchDetailRequest17setNpServiceLabelERKi(request.data(), &intValue) == 0);
    Require(Read<std::int32_t>(request.data(), 16) == intValue && request[20] == 1);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V124UpdateMatchStatusRequest17setNpServiceLabelERKi(request.data(), &intValue) == 0);
    Require(Read<std::int32_t>(request.data(), 16) == intValue && request[20] == 1);
    std::memset(request.data(), 0, request.size());
    const double doubleValue = 1.5;
    Require(_ZN3sce2Np9CppWebApi7Matches2V118RequestTeamResults8setScoreERKd(request.data(), &doubleValue) == 0);
    Require(Read<double>(request.data(), 56) == doubleValue && request[64] == 1);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V120RequestPlayerResults8setScoreERKd(request.data(), &doubleValue) == 0);
    Require(Read<double>(request.data(), 56) == doubleValue && request[64] == 1);
    alignas(8) std::array<std::uint8_t, 0x40> objectBody{};
    Write<std::int32_t>(objectBody.data(), 0x00, 1);
    const IntrusivePtr objectValue{objectBody.data(), nullptr, nullptr};
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V118CreateMatchRequest15setInGameRosterERKNS1_6Common12IntrusivePtrINS3_19RequestInGameRosterEEE(request.data(), &objectValue) == 0);
    Require(Read<void*>(request.data(), 152) == objectBody.data() && request[176] == 1);
    Require(Read<std::int32_t>(objectBody.data(), 0x00) >= 2);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V119RequestMatchResults20setCompetitiveResultERKNS1_6Common12IntrusivePtrINS3_24RequestCompetitiveResultEEE(request.data(), &objectValue) == 0);
    Require(Read<void*>(request.data(), 32) == objectBody.data() && request[56] == 1);
    Require(Read<std::int32_t>(objectBody.data(), 0x00) >= 2);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V120ReportResultsRequest18setMatchStatisticsERKNS1_6Common12IntrusivePtrINS3_22RequestMatchStatisticsEEE(request.data(), &objectValue) == 0);
    Require(Read<void*>(request.data(), 48) == objectBody.data() && request[72] == 1);
    Require(Read<std::int32_t>(objectBody.data(), 0x00) >= 2);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V124UpdateMatchDetailRequest15setInGameRosterERKNS1_6Common12IntrusivePtrINS3_19RequestInGameRosterEEE(request.data(), &objectValue) == 0);
    Require(Read<void*>(request.data(), 112) == objectBody.data() && request[136] == 1);
    Require(Read<std::int32_t>(objectBody.data(), 0x00) >= 2);
    alignas(8) std::array<std::uint8_t, 0x40> vectorBody{};
    Write<std::int32_t>(vectorBody.data(), 0x30, 1);
    const IntrusivePtr vectorValue{vectorBody.data(), nullptr, nullptr};
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V116RequestMatchTeam10setMembersERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_13RequestMemberEEEEE(request.data(), &vectorValue) == 0);
    Require(Read<void*>(request.data(), 88) == vectorBody.data() && request[112] == 1);
    Require(Read<std::int32_t>(vectorBody.data(), 0x30) >= 2);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V118RequestTeamResults20setTeamMemberResultsERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_23RequestTeamMemberResultEEEEE(request.data(), &vectorValue) == 0);
    Require(Read<void*>(request.data(), 72) == vectorBody.data() && request[96] == 1);
    Require(Read<std::int32_t>(vectorBody.data(), 0x30) >= 2);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V119RequestInGameRoster10setPlayersERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_18RequestMatchPlayerEEEEE(request.data(), &vectorValue) == 0);
    Require(Read<void*>(request.data(), 16) == vectorBody.data() && request[40] == 1);
    Require(Read<std::int32_t>(vectorBody.data(), 0x30) >= 2);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V119RequestInGameRoster8setTeamsERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_16RequestMatchTeamEEEEE(request.data(), &vectorValue) == 0);
    Require(Read<void*>(request.data(), 48) == vectorBody.data() && request[72] == 1);
    Require(Read<std::int32_t>(vectorBody.data(), 0x30) >= 2);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V120RequestTeamStatistic23setTeamMemberStatisticsERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_26RequestTeamMemberStatisticEEEEE(request.data(), &vectorValue) == 0);
    Require(Read<void*>(request.data(), 80) == vectorBody.data() && request[104] == 1);
    Require(Read<std::int32_t>(vectorBody.data(), 0x30) >= 2);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V120RequestTeamStatistic8setStatsERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_19AdditionalStatisticEEEEE(request.data(), &vectorValue) == 0);
    Require(Read<void*>(request.data(), 48) == vectorBody.data() && request[72] == 1);
    Require(Read<std::int32_t>(vectorBody.data(), 0x30) >= 2);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V122RequestMatchStatistics17setTeamStatisticsERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_20RequestTeamStatisticEEEEE(request.data(), &vectorValue) == 0);
    Require(Read<void*>(request.data(), 48) == vectorBody.data() && request[72] == 1);
    Require(Read<std::int32_t>(vectorBody.data(), 0x30) >= 2);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V122RequestMatchStatistics19setPlayerStatisticsERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_22RequestPlayerStatisticEEEEE(request.data(), &vectorValue) == 0);
    Require(Read<void*>(request.data(), 16) == vectorBody.data() && request[40] == 1);
    Require(Read<std::int32_t>(vectorBody.data(), 0x30) >= 2);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V124RequestCompetitiveResult14setTeamResultsERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_18RequestTeamResultsEEEEE(request.data(), &vectorValue) == 0);
    Require(Read<void*>(request.data(), 48) == vectorBody.data() && request[72] == 1);
    Require(Read<std::int32_t>(vectorBody.data(), 0x30) >= 2);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V124RequestCompetitiveResult16setPlayerResultsERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_20RequestPlayerResultsEEEEE(request.data(), &vectorValue) == 0);
    Require(Read<void*>(request.data(), 16) == vectorBody.data() && request[40] == 1);
    Require(Read<std::int32_t>(vectorBody.data(), 0x30) >= 2);
    std::uint64_t vectorContext = 9;
    alignas(8) IntrusivePtr emptyMembers{};
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V113RequestMemberEEEEC1EPNS2_10LibContextE(&emptyMembers, &vectorContext);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V116RequestMatchTeam10setMembersERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_13RequestMemberEEEEE(request.data(), &emptyMembers) == 0);
    Require(Read<void*>(request.data(), 88) == nullptr && request[112] == 1);
    alignas(8) IntrusivePtr emptyTeamMemberResults{};
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V123RequestTeamMemberResultEEEEC1EPNS2_10LibContextE(&emptyTeamMemberResults, &vectorContext);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V118RequestTeamResults20setTeamMemberResultsERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_23RequestTeamMemberResultEEEEE(request.data(), &emptyTeamMemberResults) == 0);
    Require(Read<void*>(request.data(), 72) == nullptr && request[96] == 1);
    alignas(8) IntrusivePtr emptyPlayers{};
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V118RequestMatchPlayerEEEEC1EPNS2_10LibContextE(&emptyPlayers, &vectorContext);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V119RequestInGameRoster10setPlayersERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_18RequestMatchPlayerEEEEE(request.data(), &emptyPlayers) == 0);
    Require(Read<void*>(request.data(), 16) == nullptr && request[40] == 1);
    alignas(8) IntrusivePtr emptyTeams{};
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V116RequestMatchTeamEEEEC1EPNS2_10LibContextE(&emptyTeams, &vectorContext);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V119RequestInGameRoster8setTeamsERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_16RequestMatchTeamEEEEE(request.data(), &emptyTeams) == 0);
    Require(Read<void*>(request.data(), 48) == nullptr && request[72] == 1);
    alignas(8) IntrusivePtr emptyTeamMemberStatistics{};
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V126RequestTeamMemberStatisticEEEEC1EPNS2_10LibContextE(&emptyTeamMemberStatistics, &vectorContext);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V120RequestTeamStatistic23setTeamMemberStatisticsERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_26RequestTeamMemberStatisticEEEEE(request.data(), &emptyTeamMemberStatistics) == 0);
    Require(Read<void*>(request.data(), 80) == nullptr && request[104] == 1);
    alignas(8) IntrusivePtr emptyStats{};
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V119AdditionalStatisticEEEEC1EPNS2_10LibContextE(&emptyStats, &vectorContext);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V120RequestTeamStatistic8setStatsERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_19AdditionalStatisticEEEEE(request.data(), &emptyStats) == 0);
    Require(Read<void*>(request.data(), 48) == nullptr && request[72] == 1);
    alignas(8) IntrusivePtr emptyTeamStatistics{};
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V120RequestTeamStatisticEEEEC1EPNS2_10LibContextE(&emptyTeamStatistics, &vectorContext);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V122RequestMatchStatistics17setTeamStatisticsERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_20RequestTeamStatisticEEEEE(request.data(), &emptyTeamStatistics) == 0);
    Require(Read<void*>(request.data(), 48) == nullptr && request[72] == 1);
    alignas(8) IntrusivePtr emptyPlayerStatistics{};
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V122RequestPlayerStatisticEEEEC1EPNS2_10LibContextE(&emptyPlayerStatistics, &vectorContext);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V122RequestMatchStatistics19setPlayerStatisticsERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_22RequestPlayerStatisticEEEEE(request.data(), &emptyPlayerStatistics) == 0);
    Require(Read<void*>(request.data(), 16) == nullptr && request[40] == 1);
    alignas(8) IntrusivePtr emptyTeamResults{};
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V118RequestTeamResultsEEEEC1EPNS2_10LibContextE(&emptyTeamResults, &vectorContext);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V124RequestCompetitiveResult14setTeamResultsERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_18RequestTeamResultsEEEEE(request.data(), &emptyTeamResults) == 0);
    Require(Read<void*>(request.data(), 48) == nullptr && request[72] == 1);
    alignas(8) IntrusivePtr emptyPlayerResults{};
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V120RequestPlayerResultsEEEEC1EPNS2_10LibContextE(&emptyPlayerResults, &vectorContext);
    std::memset(request.data(), 0, request.size());
    Require(_ZN3sce2Np9CppWebApi7Matches2V124RequestCompetitiveResult16setPlayerResultsERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_20RequestPlayerResultsEEEEE(request.data(), &emptyPlayerResults) == 0);
    Require(Read<void*>(request.data(), 16) == nullptr && request[40] == 1);
    std::memset(request.data(), 0, request.size());
    Write<std::uint8_t>(request.data(), 0x48, 1);
    Require(_ZNK3sce2Np9CppWebApi7Matches2V119RequestInGameRoster10teamsIsSetEv(request.data()));
    Write<std::uint8_t>(request.data(), 0x28, 1);
    Require(_ZNK3sce2Np9CppWebApi7Matches2V119RequestInGameRoster12playersIsSetEv(request.data()));
    Require(_ZNK3sce2Np9CppWebApi7Matches2V119CreateMatchResponse10getMatchIdEv(request.data()) == request.data() + 0x30);
    alignas(8) std::array<std::uint8_t, 0x10> joinParameter{};
    alignas(8) std::array<std::uint8_t, 0x40> joinBodyObject{};
    Write<std::int32_t>(joinBodyObject.data(), 0x00, 1);
    const IntrusivePtr joinBody{joinBodyObject.data(), nullptr, nullptr};
    NpCppWebApiTest::LibContext context;
    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi20ParameterToJoinMatch10initializeEPNS1_6Common10LibContextEPKcNS6_12IntrusivePtrINS3_16JoinMatchRequestEEE(joinParameter.data(), context.value(), "room", &joinBody) == 0);
    Require(Read<void*>(joinParameter.data(), 0x08) != nullptr);
    Require(Read<std::int32_t>(joinBodyObject.data(), 0x00) == 2);
    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi20ParameterToJoinMatch10initializeEPNS1_6Common10LibContextEPKcNS6_12IntrusivePtrINS3_16JoinMatchRequestEEE(joinParameter.data(), context.value(), "room", &joinBody) == static_cast<int>(0x8055350f));
    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi20ParameterToJoinMatch9terminateEv(joinParameter.data()) == 0);
    Require(Read<std::int32_t>(joinBodyObject.data(), 0x00) == 1);
    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi20ParameterToJoinMatch9terminateEv(joinParameter.data()) == static_cast<int>(0x80553510));

    alignas(8) std::array<std::uint8_t, 0x10> emptyParameter{};
    const IntrusivePtr emptyBody{nullptr, nullptr, nullptr};
    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi20ParameterToJoinMatch10initializeEPNS1_6Common10LibContextEPKcNS6_12IntrusivePtrINS3_16JoinMatchRequestEEE(emptyParameter.data(), context.value(), "room", &emptyBody) == static_cast<int>(0x80553512));
    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi20ParameterToJoinMatch10initializeEPNS1_6Common10LibContextEPKcNS6_12IntrusivePtrINS3_16JoinMatchRequestEEE(emptyParameter.data(), nullptr, "room", &joinBody) == static_cast<int>(0x80553503));
    std::uint64_t zero = 0;
    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi20ParameterToJoinMatch10initializeEPNS1_6Common10LibContextEPKcNS6_12IntrusivePtrINS3_16JoinMatchRequestEEE(emptyParameter.data(), &zero, "room", &joinBody) == static_cast<int>(0x80553502));
    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi20ParameterToJoinMatch10initializeEPNS1_6Common10LibContextEPKcNS6_12IntrusivePtrINS3_16JoinMatchRequestEEE(emptyParameter.data(), context.value(), nullptr, &joinBody) == static_cast<int>(0x80553503));

    alignas(8) std::array<std::uint8_t, 0x10> createParameter{};
    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi22ParameterToCreateMatch10initializeEPNS1_6Common10LibContextENS6_12IntrusivePtrINS3_18CreateMatchRequestEEE(createParameter.data(), context.value(), &joinBody) == 0);
    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi22ParameterToCreateMatch9terminateEv(createParameter.data()) == 0);

    IntrusivePtr created{};
    Require(_ZN3sce2Np9CppWebApi7Matches2V125CreateMatchRequestFactory6createEPNS1_6Common10LibContextEPKcPNS5_12IntrusivePtrINS3_18CreateMatchRequestEEE(nullptr, "room", &created) == static_cast<int>(0x80553503));
    Require(created.object == nullptr);
    Require(_ZN3sce2Np9CppWebApi7Matches2V125CreateMatchRequestFactory6createEPNS1_6Common10LibContextEPKcPNS5_12IntrusivePtrINS3_18CreateMatchRequestEEE(context.value(), "room", nullptr) == static_cast<int>(0x80553503));
    Require(_ZN3sce2Np9CppWebApi7Matches2V125CreateMatchRequestFactory6createEPNS1_6Common10LibContextEPKcPNS5_12IntrusivePtrINS3_18CreateMatchRequestEEE(context.value(), nullptr, &created) == static_cast<int>(0x80553503));
    Require(_ZN3sce2Np9CppWebApi7Matches2V125CreateMatchRequestFactory6createEPNS1_6Common10LibContextEPKcPNS5_12IntrusivePtrINS3_18CreateMatchRequestEEE(context.value(), "room", &created) == 0);
    Require(Read<const void*>(static_cast<const std::uint8_t*>(created.object), 0x08) == context.value());
    Require(created.object != nullptr && created.deleter != nullptr && created.libContext == context.value());
    Require(Read<std::int32_t>(static_cast<std::uint8_t*>(created.object), 0) == 1);
    Require(Read<const char*>(static_cast<std::uint8_t*>(created.object), 24 + 0x08) != nullptr && std::strcmp(Read<const char*>(static_cast<std::uint8_t*>(created.object), 24 + 0x08), "room") == 0);
    created.deleter(created.object);
    created = {};

    Require(_ZN3sce2Np9CppWebApi7Matches2V120RemovedPlayerFactory6createEPNS1_6Common10LibContextEPKcPNS5_12IntrusivePtrINS3_13RemovedPlayerEEE(context.value(), "player", &created) == 0);
    Require(Read<const void*>(static_cast<const std::uint8_t*>(created.object), 0x08) == context.value());
    Require(created.object != nullptr && created.libContext == context.value());
    Require(Read<const char*>(static_cast<std::uint8_t*>(created.object), 16 + 0x08) != nullptr && std::strcmp(Read<const char*>(static_cast<std::uint8_t*>(created.object), 16 + 0x08), "player") == 0);
    created.deleter(created.object);
    created = {};

    Require(_ZN3sce2Np9CppWebApi7Matches2V118AddedPlayerFactory6createEPNS1_6Common10LibContextEPKcNS3_10PlayerTypeEPNS5_12IntrusivePtrINS3_11AddedPlayerEEE(context.value(), "player", 7, &created) == 0);
    Require(Read<const void*>(static_cast<const std::uint8_t*>(created.object), 0x08) == context.value());
    Require(created.object != nullptr);
    Require(Read<const char*>(static_cast<std::uint8_t*>(created.object), 16 + 0x08) != nullptr && std::strcmp(Read<const char*>(static_cast<std::uint8_t*>(created.object), 16 + 0x08), "player") == 0);
    Require(Read<std::int32_t>(static_cast<std::uint8_t*>(created.object), 0x30) == 7);
    created.deleter(created.object);
    created = {};

    Require(_ZN3sce2Np9CppWebApi7Matches2V126RequestMatchResultsFactory6createEPNS1_6Common10LibContextENS3_14ResultsVersionEPNS5_12IntrusivePtrINS3_19RequestMatchResultsEEE(context.value(), 3, &created) == 0);
    Require(Read<const void*>(static_cast<const std::uint8_t*>(created.object), 0x08) == context.value());
    Require(created.object != nullptr);
    Require(Read<std::int32_t>(static_cast<std::uint8_t*>(created.object), 0x10) == 3);
    created.deleter(created.object);
    created = {};

    Require(_ZN3sce2Np9CppWebApi7Matches2V131UpdateMatchStatusRequestFactory6createEPNS1_6Common10LibContextENS3_12UpdateStatusEPNS5_12IntrusivePtrINS3_24UpdateMatchStatusRequestEEE(context.value(), 2, &created) == 0);
    Require(Read<const void*>(static_cast<const std::uint8_t*>(created.object), 0x08) == context.value());
    Require(Read<std::int32_t>(static_cast<std::uint8_t*>(created.object), 0x18) == 2);
    created.deleter(created.object);
    created = {};

    Require(_ZN3sce2Np9CppWebApi7Matches2V126RequestInGameRosterFactory6createEPNS1_6Common10LibContextEPNS5_12IntrusivePtrINS3_19RequestInGameRosterEEE(context.value(), &created) == 0);
    Require(Read<const void*>(static_cast<const std::uint8_t*>(created.object), 0x08) == context.value());
    Require(created.object != nullptr && created.deleter != nullptr && created.libContext == context.value());
    created.deleter(created.object);
    created = {};

    Require(_ZN3sce2Np9CppWebApi7Matches2V120RequestMemberFactory6createEPNS1_6Common10LibContextEPKcPNS5_12IntrusivePtrINS3_13RequestMemberEEE(context.value(), "member", &created) == 0);
    Require(created.object != nullptr && created.deleter != nullptr && created.libContext == context.value());
    Require(Read<const void*>(static_cast<const std::uint8_t*>(created.object), 0x08) == context.value());
    created.deleter(created.object);
    created = {};

    Require(_ZN3sce2Np9CppWebApi7Matches2V127RequestTeamStatisticFactory6createEPNS1_6Common10LibContextEPKcPNS5_12IntrusivePtrINS3_20RequestTeamStatisticEEE(context.value(), "member", &created) == 0);
    Require(created.object != nullptr && created.deleter != nullptr && created.libContext == context.value());
    Require(Read<const void*>(static_cast<const std::uint8_t*>(created.object), 0x08) == context.value());
    created.deleter(created.object);
    created = {};

    Require(_ZN3sce2Np9CppWebApi7Matches2V129RequestMatchStatisticsFactory6createEPNS1_6Common10LibContextEPNS5_12IntrusivePtrINS3_22RequestMatchStatisticsEEE(context.value(), &created) == 0);
    Require(created.object != nullptr && created.deleter != nullptr && created.libContext == context.value());
    Require(Read<const void*>(static_cast<const std::uint8_t*>(created.object), 0x08) == context.value());
    created.deleter(created.object);
    created = {};

    Require(_ZN3sce2Np9CppWebApi7Matches2V131RequestCompetitiveResultFactory6createEPNS1_6Common10LibContextEPNS5_12IntrusivePtrINS3_24RequestCompetitiveResultEEE(context.value(), &created) == 0);
    Require(created.object != nullptr && created.deleter != nullptr && created.libContext == context.value());
    Require(Read<const void*>(static_cast<const std::uint8_t*>(created.object), 0x08) == context.value());
    created.deleter(created.object);
    created = {};

    Require(_ZN3sce2Np9CppWebApi7Matches2V131UpdateMatchDetailRequestFactory6createEPNS1_6Common10LibContextEPNS5_12IntrusivePtrINS3_24UpdateMatchDetailRequestEEE(context.value(), &created) == 0);
    Require(created.object != nullptr && created.deleter != nullptr && created.libContext == context.value());
    Require(Read<const void*>(static_cast<const std::uint8_t*>(created.object), 0x08) == context.value());
    created.deleter(created.object);
    created = {};

    alignas(8) std::array<std::uint8_t, 0x50> membersBody{};
    Write<std::uint64_t>(membersBody.data(), 0x00, 0x434e507056656342ULL);
    Write<std::int32_t>(membersBody.data(), 0x30, 1);
    IntrusivePtr membersVector{};
    membersVector.object = membersBody.data();
    membersVector.libContext = context.value();
    Require(_ZN3sce2Np9CppWebApi7Matches2V123RequestMatchTeamFactory6createEPNS1_6Common10LibContextEPKcPNS5_12IntrusivePtrINS3_16RequestMatchTeamEEE(context.value(), "team", &created) == 0);
    Require(Read<const void*>(static_cast<const std::uint8_t*>(created.object), 0x08) == context.value());
    Require(_ZN3sce2Np9CppWebApi7Matches2V116RequestMatchTeam10setMembersERKNS1_6Common6VectorINS5_12IntrusivePtrINS3_13RequestMemberEEEEE(created.object, &membersVector) == 0);
    Require(Read<std::int32_t>(membersBody.data(), 0x30) == 2);
    created.deleter(created.object);
    Require(Read<std::int32_t>(membersBody.data(), 0x30) == 1);
    created = {};

    alignas(8) std::array<std::uint8_t, 0x50> rosterObject{};
    Write<std::int32_t>(rosterObject.data(), 0, 1);
    IntrusivePtr rosterHandle{};
    rosterHandle.object = rosterObject.data();
    rosterHandle.libContext = context.value();
    Require(_ZN3sce2Np9CppWebApi7Matches2V125CreateMatchRequestFactory6createEPNS1_6Common10LibContextEPKcPNS5_12IntrusivePtrINS3_18CreateMatchRequestEEE(context.value(), "room", &created) == 0);
    Require(Read<const void*>(static_cast<const std::uint8_t*>(created.object), 0x08) == context.value());
    Require(_ZN3sce2Np9CppWebApi7Matches2V118CreateMatchRequest15setInGameRosterERKNS1_6Common12IntrusivePtrINS3_19RequestInGameRosterEEE(created.object, &rosterHandle) == 0);
    Require(Read<std::int32_t>(rosterObject.data(), 0) == 2);
    created.deleter(created.object);
    Require(Read<std::int32_t>(rosterObject.data(), 0) == 1);
    created = {};

    Require(_ZN3sce2Np9CppWebApi7Matches2V126AdditionalStatisticFactory6createEPNS1_6Common10LibContextEPKcS9_PNS5_12IntrusivePtrINS3_19AdditionalStatisticEEE(context.value(), "wins", "42", &created) == 0);
    Require(created.object != nullptr);
    Require(std::strcmp(Read<const char*>(static_cast<std::uint8_t*>(created.object), 16 + 0x08), "wins") == 0);
    Require(std::strcmp(Read<const char*>(static_cast<std::uint8_t*>(created.object), 48 + 0x08), "42") == 0);
    created.deleter(created.object);
    created = {};

    Require(_ZN3sce2Np9CppWebApi7Matches2V130RequestTeamMemberResultFactory6createEPNS1_6Common10LibContextEPKcdPNS5_12IntrusivePtrINS3_23RequestTeamMemberResultEEE(context.value(), "member", 3.5, &created) == 0);
    Require(Read<const char*>(static_cast<std::uint8_t*>(created.object), 16 + 0x08) != nullptr && std::strcmp(Read<const char*>(static_cast<std::uint8_t*>(created.object), 16 + 0x08), "member") == 0);
    Require(Read<double>(static_cast<std::uint8_t*>(created.object), 0x30) == 3.5);
    created.deleter(created.object);
    created = {};

    Require(_ZN3sce2Np9CppWebApi7Matches2V127RequestPlayerResultsFactory6createEPNS1_6Common10LibContextEPKciPNS5_12IntrusivePtrINS3_20RequestPlayerResultsEEE(context.value(), "player", 11, &created) == 0);
    Require(Read<std::int32_t>(static_cast<std::uint8_t*>(created.object), 0x30) == 11);
    created.deleter(created.object);
    created = {};

    Require(_ZN3sce2Np9CppWebApi7Matches2V125RequestMatchPlayerFactory6createEPNS1_6Common10LibContextEPKcNS3_10PlayerTypeEPNS5_12IntrusivePtrINS3_18RequestMatchPlayerEEE(context.value(), "player", 4, &created) == 0);
    Require(Read<const char*>(static_cast<std::uint8_t*>(created.object), 16 + 0x08) != nullptr && std::strcmp(Read<const char*>(static_cast<std::uint8_t*>(created.object), 16 + 0x08), "player") == 0);
    Require(Read<std::int32_t>(static_cast<std::uint8_t*>(created.object), 0x30) == 4);
    Require(_ZN3sce2Np9CppWebApi7Matches2V118RequestMatchPlayer13setPlayerNameEPKc(created.object, "name") == 0);
    Require(std::strcmp(Read<const char*>(static_cast<std::uint8_t*>(created.object), 56 + 0x08), "name") == 0);
    created.deleter(created.object);
    created = {};

    Require(_ZN3sce2Np9CppWebApi7Matches2V125RequestTeamResultsFactory6createEPNS1_6Common10LibContextEPKciPNS5_12IntrusivePtrINS3_18RequestTeamResultsEEE(context.value(), "team", 9, &created) == 0);
    Require(Read<std::int32_t>(static_cast<std::uint8_t*>(created.object), 0x30) == 9);
    created.deleter(created.object);
    created = {};

    alignas(8) std::array<std::uint8_t, 0x50> statsBody{};
    Write<std::uint64_t>(statsBody.data(), 0x00, 0x434e507056656342ULL);
    Write<std::int32_t>(statsBody.data(), 0x30, 1);
    Write<std::int32_t>(statsBody.data(), 0x34, 1);
    alignas(8) std::array<std::uint8_t, 0x10> statisticObject{};
    Write<std::int32_t>(statisticObject.data(), 0, 1);
    std::array<IntrusivePtr, 1> statisticElements{};
    statisticElements[0].object = statisticObject.data();
    statisticElements[0].libContext = context.value();
    Write<void*>(statsBody.data(), 0x38, statisticElements.data());
    Write<std::uint64_t>(statsBody.data(), 0x40, 1);
    IntrusivePtr statsVector{};
    statsVector.object = statsBody.data();
    statsVector.libContext = context.value();
    Require(_ZN3sce2Np9CppWebApi7Matches2V129RequestPlayerStatisticFactory6createEPNS1_6Common10LibContextEPKcRKNS5_6VectorINS5_12IntrusivePtrINS3_19AdditionalStatisticEEEEEPNSB_INS3_22RequestPlayerStatisticEEE(context.value(), "player", &statsVector, &created) == 0);
    auto* copiedVector = reinterpret_cast<IntrusivePtr*>(static_cast<std::uint8_t*>(created.object) + 48);
    Require(copiedVector->object != nullptr && copiedVector->object != statsBody.data());
    Require(Read<std::int32_t>(statisticObject.data(), 0) == 2);
    created.deleter(created.object);
    Require(Read<std::int32_t>(statisticObject.data(), 0) == 1);
    created = {};

    Require(_ZN3sce2Np9CppWebApi7Matches2V133RequestTeamMemberStatisticFactory6createEPNS1_6Common10LibContextEPKcRKNS5_6VectorINS5_12IntrusivePtrINS3_19AdditionalStatisticEEEEEPNSB_INS3_26RequestTeamMemberStatisticEEE(context.value(), "member", &statsVector, &created) == 0);
    Require(Read<std::int32_t>(statisticObject.data(), 0) == 2);
    created.deleter(created.object);
    Require(Read<std::int32_t>(statisticObject.data(), 0) == 1);
    created = {};

    std::array<IntrusivePtr, 1> nullElements{};
    Write<void*>(statsBody.data(), 0x38, nullElements.data());
    Require(_ZN3sce2Np9CppWebApi7Matches2V129RequestPlayerStatisticFactory6createEPNS1_6Common10LibContextEPKcRKNS5_6VectorINS5_12IntrusivePtrINS3_19AdditionalStatisticEEEEEPNSB_INS3_22RequestPlayerStatisticEEE(context.value(), "player", &statsVector, &created) == static_cast<int>(0x80553503));
    created.deleter(created.object);
    created = {};
    Write<void*>(statsBody.data(), 0x38, statisticElements.data());

    alignas(8) std::array<std::uint8_t, 0x40> foreignVector{};
    alignas(8) std::array<std::uint8_t, 0x10> foreignStorage{};
    Write<void*>(foreignVector.data(), 0x00, foreignStorage.data());
    Write<void*>(foreignVector.data(), 0x18, statisticElements.data());
    Write<void*>(foreignVector.data(), 0x28, statisticElements.data() + 1);
    Require(_ZN3sce2Np9CppWebApi7Matches2V123JoinMatchRequestFactory6createEPNS1_6Common10LibContextERKNS5_6VectorINS5_12IntrusivePtrINS3_11AddedPlayerEEEEEPNS9_INS3_16JoinMatchRequestEEE(context.value(), reinterpret_cast<IntrusivePtr*>(foreignVector.data()), &created) == 0);
    Require(Read<std::int32_t>(statisticObject.data(), 0) == 2);
    created.deleter(created.object);
    Require(Read<std::int32_t>(statisticObject.data(), 0) == 1);
    created = {};

    Require(_ZN3sce2Np9CppWebApi7Matches2V124LeaveMatchRequestFactory6createEPNS1_6Common10LibContextERKNS5_6VectorINS5_12IntrusivePtrINS3_13RemovedPlayerEEEEEPNS9_INS3_17LeaveMatchRequestEEE(context.value(), &statsVector, &created) == 0);
    Require(Read<std::int32_t>(statisticObject.data(), 0) == 2);
    created.deleter(created.object);
    Require(Read<std::int32_t>(statisticObject.data(), 0) == 1);
    created = {};

    IntrusivePtr emptyResults{};
    Require(_ZN3sce2Np9CppWebApi7Matches2V127ReportResultsRequestFactory6createEPNS1_6Common10LibContextENS5_12IntrusivePtrINS3_19RequestMatchResultsEEEPNS8_INS3_20ReportResultsRequestEEE(context.value(), &emptyResults, &created) == static_cast<int>(0x80553512));
    created.deleter(created.object);
    created = {};

    Write<std::int32_t>(rosterObject.data(), 0, 1);
    Require(_ZN3sce2Np9CppWebApi7Matches2V127ReportResultsRequestFactory6createEPNS1_6Common10LibContextENS5_12IntrusivePtrINS3_19RequestMatchResultsEEEPNS8_INS3_20ReportResultsRequestEEE(context.value(), &rosterHandle, &created) == 0);
    Require(Read<std::int32_t>(rosterObject.data(), 0) == 2);
    created.deleter(created.object);
    Require(Read<std::int32_t>(rosterObject.data(), 0) == 1);
    created = {};

    alignas(8) std::array<std::uint8_t, 0x50> updateRosterObject{};
    Write<std::int32_t>(updateRosterObject.data(), 0, 1);
    IntrusivePtr updateRosterHandle{};
    updateRosterHandle.object = updateRosterObject.data();
    updateRosterHandle.libContext = &context;
    Require(_ZN3sce2Np9CppWebApi7Matches2V131UpdateMatchDetailRequestFactory6createEPNS1_6Common10LibContextEPNS5_12IntrusivePtrINS3_24UpdateMatchDetailRequestEEE(&context, &created) == 0);
    Require(Read<const void*>(static_cast<const std::uint8_t*>(created.object), 0x08) == &context);
    Require(_ZN3sce2Np9CppWebApi7Matches2V124UpdateMatchDetailRequest15setInGameRosterERKNS1_6Common12IntrusivePtrINS3_19RequestInGameRosterEEE(created.object, &updateRosterHandle) == 0);
    Require(Read<std::int32_t>(updateRosterObject.data(), 0) == 2);
    created.deleter(created.object);
    Require(Read<std::int32_t>(updateRosterObject.data(), 0) == 1);
    created = {};

    RequireCustomDataOwned(0x70, context.value(), [&](IntrusivePtr* out) {
        return _ZN3sce2Np9CppWebApi7Matches2V125CreateMatchRequestFactory6createEPNS1_6Common10LibContextEPKcPNS5_12IntrusivePtrINS3_18CreateMatchRequestEEE(context.value(), "room", out);
    }, _ZN3sce2Np9CppWebApi7Matches2V118CreateMatchRequest13setCustomDataEPKc);
    RequireCustomDataOwned(0x48, context.value(), [&](IntrusivePtr* out) {
        return _ZN3sce2Np9CppWebApi7Matches2V131UpdateMatchDetailRequestFactory6createEPNS1_6Common10LibContextEPNS5_12IntrusivePtrINS3_24UpdateMatchDetailRequestEEE(context.value(), out);
    }, _ZN3sce2Np9CppWebApi7Matches2V124UpdateMatchDetailRequest13setCustomDataEPKc);

    return 0;
}
