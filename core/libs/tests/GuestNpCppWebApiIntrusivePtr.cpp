#include "prx/libSceNpCppWebApi/include/Api.hpp"
#include "prx/libSceNpCppWebApi/include/Internal.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "tests/GuardedBuffer.hpp"
#include "NpCppWebApiFixture.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>
#include <cstdio>
#include <source_location>
#include <string>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using Deleter = void (APS5_VABI*)(void*);

using Construct = void (APS5_VABI*)(IntrusivePtr*);
using Copy = void (APS5_VABI*)(IntrusivePtr*, const IntrusivePtr*);
using Assign = void (APS5_VABI*)(IntrusivePtr*, const IntrusivePtr*);
using Destroy = void (APS5_VABI*)(IntrusivePtr*);
using Access = void* (APS5_VABI*)(const IntrusivePtr*);

static void Require(const bool value, const std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "%s:%u: requirement failed\n", location.file_name(), static_cast<unsigned>(location.line()));
    std::abort();
}

static constexpr std::size_t ObjectSize = 0x40;
static constexpr int ExpectedAlreadyInitialized = static_cast<int>(0x80553511);
static constexpr int ExpectedNotInitialized = static_cast<int>(0x80553502);
static constexpr int ExpectedInvalidArgument = static_cast<int>(0x80553503);
static constexpr std::size_t VectorReferenceCountOffset = 0x30;
static constexpr std::size_t StringVectorReferenceCountOffset = 0x38;
static constexpr std::size_t ScalarVectorReferenceCountOffset = 0x20;

struct VectorHandleStorage {
    alignas(8) unsigned char bytes[0x48 + 0x10] {};
};

struct DestroyCase {
    Destroy destroy;
    std::size_t referenceCountOffset;
};

struct AssignCase {
    Assign assign;
    std::size_t referenceCountOffset;
};

static void* deletedObject = nullptr;
static int deleterCalls = 0;

static void APS5_VABI RecordDelete(void* object) {
    deletedObject = object;
    ++deleterCalls;
}

static std::int32_t ReadCount(const unsigned char* object, const std::size_t offset) {
    std::int32_t value;
    std::memcpy(&value, object + offset, sizeof(value));
    return value;
}

static void WriteCount(unsigned char* object, const std::size_t offset, const std::int32_t value) {
    std::memcpy(object + offset, &value, sizeof(value));
}

static std::int32_t deletedCount = -1;

static void APS5_VABI RecordFree(void* object) {
    deletedObject = object;
    deletedCount = ReadCount(static_cast<const unsigned char*>(object), 0);
    ++deleterCalls;
    std::free(object);
}

static bool OnlyCountChanged(const unsigned char* object, const std::size_t offset) {
    for (std::size_t index = 0; index < ObjectSize; ++index) {
        if (index >= offset && index < offset + sizeof(std::int32_t)) continue;
        if (object[index] != 0x5a) return false;
    }
    return true;
}

static void TestConstruct(const Construct construct) {
    IntrusivePtr pointer;
    std::memset(&pointer, 0xa5, sizeof(pointer));
    construct(&pointer);
    Require(pointer.object == nullptr);
    Require(pointer.deleter == nullptr);
    Require(pointer.libContext == nullptr);
}

static void TestAccess(const Access access) {
    int object = 0;
    std::uint64_t context = 0;
    const IntrusivePtr empty{nullptr, RecordDelete, &context};
    Require(access(&empty) == nullptr);
    const IntrusivePtr filled{&object, nullptr, nullptr};
    Require(access(&filled) == &object);
}

static bool AccessFaults(const Access access, const IntrusivePtr* self) {
    try {
        access(self);
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

static void TestAccessFaultsOnUnreadableHandle() {
    const Access accessors[] = {
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_10Activities2V114UserActivities14UserActivitiesEEEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_10Activities2V114UserActivities14UserActivitiesEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_10Activities2V114UserActivities8ActivityEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V121GetRankingRequestBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122GetRankingResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122RecordScoreRequestBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V123RecordScoreResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V130GetBoardDefinitionResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V14UserEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V15EntryEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V19RecordApi26RecordScoreResponseHeadersEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6BinaryEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_12Leaderboards2V15EntryEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V120RequestPlayerSessionEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V113PlayerSessionEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V136UsersPlayerSessionsInvitationForReadEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V110FromMemberEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V113PlayerSessionEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V154GetUsersAccountIdPlayerSessionsInvitationsResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V130PostPlayerSessionsResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V136UsersPlayerSessionsInvitationForReadEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V59ContainerEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V59ContainerEEEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V57ProductEEEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V53SkuEEEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_17TitleCloudStorage2V110DataStatusEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_13InGameCatalog2V59ContainerEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_13InGameCatalog2V57ProductEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V110DataStatusEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V132GetMultiDataStatusesResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V15OwnerEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V118LeaderWithOnlineIdEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V129GetPlayerSessionsResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V120PlayerSessionForReadEEEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V113BasicPresenceEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V118GetFriendsResponseEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V124GetBlockingUsersResponseEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V125GetBasicPresencesResponseEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_15ProfanityFilter2V223FilterProfanityResponseEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_30CommunicationRestrictionStatus2V338CommunicationRestrictionStatusResponseEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_18ResponseHeaderBaseEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6StringEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V113BasicPresenceEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V113BasicPresenceEEEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorImEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorImEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V127ResponsePlayerSessionPlayerEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V149PostPlayerSessionsSessionIdInvitationsRequestBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V139PatchPlayerSessionsSessionIdRequestBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V133ResponsePlayerSessionMemberPlayerEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V120PlayerSessionForReadEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V57ProductEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_13InGameCatalog2V53SkuEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V53SkuEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V112BasicProfileEEEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V114PersonalDetailEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V125GetPublicProfilesResponseEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V112BasicProfileEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V121PlayerForTicketCreateEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V123SubmitTicketRequestBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V124SubmitTicketResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V111GameSessionEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V114RepresentativeEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V118GameSessionForReadEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V118GameSessionForReadEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V118MatchmakingForReadEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V118RequestGameSessionEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V120PlayerSessionForReadEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V124RequestGameSessionPlayerEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V127GetGameSessionsResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V128PostGameSessionsResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V128RequestJoinGameSessionPlayerEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V137PatchGameSessionsSessionIdRequestBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V17DataApi25UploadDataResponseHeadersEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V111AddedPlayerEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V113RemovedPlayerEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V116JoinMatchRequestEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V116RequestMatchTeamEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V117LeaveMatchRequestEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V118CreateMatchRequestEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V118RequestMatchPlayerEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V118RequestTeamResultsEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V119CreateMatchResponseEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V119RequestInGameRosterEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V119RequestMatchResultsEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V120ReportResultsRequestEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V120RequestPlayerResultsEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V120RequestTeamStatisticEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V122GetMatchDetailResponseEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V122RequestMatchStatisticsEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V124RequestCompetitiveResultEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V124UpdateMatchDetailRequestEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V124UpdateMatchStatusRequestEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_12Leaderboards2V15EntryEEEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V111GameSessionEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V118GameSessionForReadEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V118GameSessionForReadEEEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V120PlayerSessionForReadEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V124GetPublicProfileResponseEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V16AvatarEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V112BasicProfileEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V16AvatarEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V136GetFriendsPlayerSessionsResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V16FriendEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V125FriendJoinedPlayerSessionEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V16FriendEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V125FriendJoinedPlayerSessionEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V17DataApi26SetDataInfoResponseHeadersEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V17DataApi27DownloadDataResponseHeadersEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V119PlayerSessionPlayerEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V122PlayerSessionSpectatorEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V126PlayerSessionMemberForReadEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V131JoinedPlayerSessionWithPlatformEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V132RequestCreatePlayerSessionPlayerEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V143GetUsersAccountIdPlayerSessionsResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V155PatchPlayerSessionsSessionIdMembersAccountIdRequestBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V119PlayerSessionPlayerEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V122PlayerSessionSpectatorEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V131JoinedPlayerSessionWithPlatformEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V131JoinedPlayerSessionWithPlatformEEEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V113PlayerForReadEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V118PlayerForOfferReadEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V120GetOfferResponseBodyEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V120GetOfferResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V121GetTicketResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V18LocationEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V19AttributeEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V19SubmitterEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11Matchmaking2V113PlayerForReadEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11Matchmaking2V118PlayerForOfferReadEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11Matchmaking2V19AttributeEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V117GameSessionPlayerEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V124GameSessionMemberForReadEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V131ResponsePlayerSessionInvitationEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V150PostPlayerSessionsSessionIdInvitationsResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V111GameSessionEEEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V113PlayerSessionEEEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V117GameSessionPlayerEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V131ResponsePlayerSessionInvitationEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V131ResponsePlayerSessionInvitationEEEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V112BasicProfileEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V16AvatarEEEEEEptEv,
    };
    int object = 0;
    const IntrusivePtr filled{&object, nullptr, nullptr};
    const auto* unmapped = reinterpret_cast<const IntrusivePtr*>(static_cast<std::uintptr_t>(0x10));
    for (const auto access : accessors) {
        errno = EINVAL;
        Require(access(&filled) == &object);
        Require(errno == EINVAL);
        Require(AccessFaults(access, nullptr));
        Require(AccessFaults(access, unmapped));
    }
}

static void TestCopy(const Copy copy) {
    alignas(8) unsigned char object[ObjectSize];
    std::memset(object, 0x5a, sizeof(object));
    WriteCount(object, 0, 1);
    std::uint64_t context = 0;

    const IntrusivePtr source{object, RecordDelete, &context};
    IntrusivePtr target;
    std::memset(&target, 0xa5, sizeof(target));
    copy(&target, &source);
    Require(target.object == object);
    Require(target.deleter == RecordDelete);
    Require(target.libContext == &context);
    Require(source.object == object);
    Require(ReadCount(object, 0) == 2);
    Require(OnlyCountChanged(object, 0));

    const IntrusivePtr empty{nullptr, RecordDelete, &context};
    std::memset(&target, 0xa5, sizeof(target));
    copy(&target, &empty);
    Require(target.object == nullptr);
    Require(target.deleter == RecordDelete);
    Require(target.libContext == &context);
}

static void TestAssign(const AssignCase& testCase) {
    const std::size_t offset = testCase.referenceCountOffset;
    alignas(8) unsigned char first[ObjectSize];
    alignas(8) unsigned char second[ObjectSize];
    std::memset(first, 0x5a, sizeof(first));
    std::memset(second, 0x5a, sizeof(second));
    WriteCount(first, offset, 1);
    WriteCount(second, offset, 1);
    std::uint64_t context = 0;
    deleterCalls = 0;
    deletedObject = nullptr;

    IntrusivePtr pointer{first, RecordDelete, &context};
    testCase.assign(&pointer, &pointer);
    Require(pointer.object == first && pointer.deleter == RecordDelete && pointer.libContext == &context);
    Require(ReadCount(first, offset) == 1);
    Require(deleterCalls == 0);

    const IntrusivePtr alias{first, nullptr, nullptr};
    testCase.assign(&pointer, &alias);
    Require(pointer.object == first && pointer.deleter == RecordDelete && pointer.libContext == &context);
    Require(ReadCount(first, offset) == 1);
    Require(deleterCalls == 0);

    const IntrusivePtr other{second, RecordDelete, &context};
    testCase.assign(&pointer, &other);
    Require(pointer.object == second);
    Require(ReadCount(second, offset) == 2);
    Require(ReadCount(first, offset) == 0);
    Require(deleterCalls == 1 && deletedObject == first);
    Require(OnlyCountChanged(first, offset) && OnlyCountChanged(second, offset));

    const IntrusivePtr empty{nullptr, RecordDelete, &context};
    testCase.assign(&pointer, &empty);
    Require(pointer.object == nullptr);
    Require(ReadCount(second, offset) == 1);
    Require(deleterCalls == 1);

    pointer = {second, RecordDelete, &context};
    testCase.assign(&pointer, &empty);
    Require(pointer.object == nullptr);
    Require(ReadCount(second, offset) == 0);
    Require(deleterCalls == 2 && deletedObject == second);

    IntrusivePtr emptyTarget{};
    testCase.assign(&emptyTarget, &empty);
    Require(emptyTarget.object == nullptr);
    Require(deleterCalls == 2);
}

static void TestDestroy(const DestroyCase& testCase) {
    alignas(8) unsigned char object[ObjectSize];
    std::memset(object, 0x5a, sizeof(object));
    std::uint64_t context = 0;
    const std::size_t offset = testCase.referenceCountOffset;

    deleterCalls = 0;
    deletedObject = nullptr;

    IntrusivePtr empty{nullptr, RecordDelete, &context};
    testCase.destroy(&empty);
    Require(empty.object == nullptr);
    Require(empty.deleter == RecordDelete);
    Require(empty.libContext == &context);
    Require(deleterCalls == 0);

    WriteCount(object, offset, 2);
    IntrusivePtr shared{object, RecordDelete, &context};
    testCase.destroy(&shared);
    Require(ReadCount(object, offset) == 1);
    Require(shared.object == object);
    Require(shared.deleter == RecordDelete);
    Require(shared.libContext == &context);
    Require(deleterCalls == 0);

    IntrusivePtr last{object, RecordDelete, &context};
    testCase.destroy(&last);
    Require(ReadCount(object, offset) == 0);
    Require(OnlyCountChanged(object, offset));
    Require(deleterCalls == 1);
    Require(deletedObject == object);
    Require(last.object == nullptr);
    Require(last.deleter == nullptr);
    Require(last.libContext == &context);

    // A deleterless pointer with no live LibContext is left alone, as the module does.
    WriteCount(object, offset, 1);
    IntrusivePtr pooled{object, nullptr, &context};
    testCase.destroy(&pooled);
    Require(ReadCount(object, offset) == 0);
    Require(OnlyCountChanged(object, offset));
    Require(pooled.object == nullptr);
    Require(pooled.deleter == nullptr);
    Require(pooled.libContext == &context);
    Require(deleterCalls == 1);
}

static void TestSharedOwnership() {
    alignas(8) unsigned char object[ObjectSize];
    std::memset(object, 0x5a, sizeof(object));
    WriteCount(object, 0, 1);
    deleterCalls = 0;
    deletedObject = nullptr;

    IntrusivePtr owner;
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122RecordScoreRequestBodyEEC1Ev(&owner);

    owner.object = object;
    owner.deleter = RecordDelete;

    IntrusivePtr argument;
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122RecordScoreRequestBodyEEC1ERS7_(&argument, &owner);

    Require(_ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122RecordScoreRequestBodyEEptEv(&argument) == object);
    Require(ReadCount(object, 0) == 2);

    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122RecordScoreRequestBodyEED1Ev(&argument);
    Require(ReadCount(object, 0) == 1);
    Require(deleterCalls == 0);

    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122RecordScoreRequestBodyEED1Ev(&owner);
    Require(ReadCount(object, 0) == 0);
    Require(deleterCalls == 1);
    Require(deletedObject == object);
    Require(_ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122RecordScoreRequestBodyEEptEv(&owner) == nullptr);
}

static void TestMatchmakingSharedOwnership() {
    alignas(8) unsigned char object[ObjectSize];
    std::memset(object, 0x5a, sizeof(object));
    WriteCount(object, 0, 1);
    deleterCalls = 0;
    deletedObject = nullptr;

    IntrusivePtr owner;
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V123SubmitTicketRequestBodyEEC1Ev(&owner);

    owner.object = object;
    owner.deleter = RecordDelete;

    IntrusivePtr argument;
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V123SubmitTicketRequestBodyEEC1ERS7_(&argument, &owner);

    Require(_ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V123SubmitTicketRequestBodyEEptEv(&argument) == object);
    Require(ReadCount(object, 0) == 2);

    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V123SubmitTicketRequestBodyEED1Ev(&argument);
    Require(ReadCount(object, 0) == 1);
    Require(deleterCalls == 0);

    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V123SubmitTicketRequestBodyEED1Ev(&owner);
    Require(ReadCount(object, 0) == 0);
    Require(deleterCalls == 1);
    Require(deletedObject == object);
    Require(_ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V123SubmitTicketRequestBodyEEptEv(&owner) == nullptr);
}

static void TestMatchTeamVectorSize() {
    NpCppWebApiTest::LibContext context;
    alignas(8) unsigned char object[ObjectSize];
    std::memset(object, 0x5a, sizeof(object));
    WriteCount(object, 0, 1);
    deleterCalls = 0;
    deletedObject = nullptr;

    VectorHandleStorage vectorStorage;
    IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(vectorStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V116RequestMatchTeamEEEEC1EPNS2_10LibContextE(&vector, context.value());
    Require(_ZNK3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V116RequestMatchTeamEEEE4sizeEv(&vector) == 0);

    IntrusivePtr filled{object, RecordDelete, context.value()};
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V116RequestMatchTeamEEEE8pushBackERKS8_(&vector, &filled) == 0);
    Require(ReadCount(object, 0) == 2);
    Require(_ZNK3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V116RequestMatchTeamEEEE4sizeEv(&vector) == 1);

    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V116RequestMatchTeamEEEED1Ev(&vector);
    Require(ReadCount(object, 0) == 1 && deleterCalls == 0);

    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V116RequestMatchTeamEED1Ev(&filled);
    Require(ReadCount(object, 0) == 0);
    Require(deleterCalls == 1);
    Require(deletedObject == object);
}

static void TestVectorPushBackReleasesElements() {
    NpCppWebApiTest::LibContext context;
    alignas(8) unsigned char object[ObjectSize];
    std::memset(object, 0x5a, sizeof(object));
    WriteCount(object, 0, 1);
    deleterCalls = 0;
    deletedObject = nullptr;

    VectorHandleStorage vectorStorage;
    IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(vectorStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEEC1EPNS2_10LibContextE(&vector, context.value());

    Require(vector.object == nullptr);
    Require(vector.deleter == nullptr);
    Require(vector.libContext == context.value());

    const IntrusivePtr empty{nullptr, nullptr, context.value()};
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEE8pushBackERKS8_(&vector, &empty) == 0);
    Require(vector.object != nullptr);
    Require(vector.deleter != nullptr);

    IntrusivePtr filled{object, RecordDelete, context.value()};
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEE8pushBackERKS8_(&vector, &filled) == 0);
    Require(ReadCount(object, 0) == 2);

    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEED1Ev(&vector);
    Require(vector.object == nullptr);
    Require(vector.deleter == nullptr);
    Require(ReadCount(object, 0) == 1);
    Require(deleterCalls == 0);

    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEED1Ev(&filled);
    Require(ReadCount(object, 0) == 0);
    Require(deleterCalls == 1);
    Require(deletedObject == object);
}

static void TestVectorCopyFromSelfPreservesElements() {
    std::uint64_t context = 0;
    alignas(8) unsigned char objectA[ObjectSize];
    alignas(8) unsigned char objectB[ObjectSize];
    std::memset(objectA, 0x5a, sizeof(objectA));
    std::memset(objectB, 0x5a, sizeof(objectB));
    WriteCount(objectA, 0, 1);
    WriteCount(objectB, 0, 1);
    deleterCalls = 0;
    deletedObject = nullptr;

    auto* sourceElements = static_cast<IntrusivePtr*>(std::calloc(2, sizeof(IntrusivePtr)));
    Require(sourceElements != nullptr);
    sourceElements[0] = IntrusivePtr{objectA, RecordDelete, &context};
    sourceElements[1] = IntrusivePtr{objectB, RecordDelete, &context};
    alignas(8) unsigned char sourceBody[0x50];
    std::memset(sourceBody, 0, sizeof(sourceBody));
    const std::uint64_t magic = 0x434e507056656342ULL;
    const std::uint64_t two = 2;
    std::memcpy(sourceBody, &magic, sizeof(magic));
    WriteCount(sourceBody, VectorReferenceCountOffset, 1);
    WriteCount(sourceBody, 0x34, 1);
    std::memcpy(sourceBody + 0x38, &sourceElements, sizeof(sourceElements));
    std::memcpy(sourceBody + 0x40, &two, sizeof(two));
    std::memcpy(sourceBody + 0x48, &two, sizeof(two));
    IntrusivePtr source{sourceBody, RecordDelete, &context};

    NpCppWebApiTest::LibContext ownerContext;
    VectorHandleStorage vectorStorage;
    IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(vectorStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V127ResponsePlayerSessionPlayerEEEEC1EPNS2_10LibContextE(&vector, ownerContext.value());
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V127ResponsePlayerSessionPlayerEEEE8copyFromERKS9_(&vector, &source) == 0);
    Require(_ZNK3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V127ResponsePlayerSessionPlayerEEEE4sizeEv(&vector) == 2);
    Require(ReadCount(objectA, 0) == 2 && ReadCount(objectB, 0) == 2);

    IntrusivePtr* elements = nullptr;
    std::memcpy(&elements, static_cast<const unsigned char*>(vector.object) + 0x38, sizeof(elements));
    Require(elements != nullptr && elements != sourceElements);
    Require(elements[0].object == objectA && elements[0].deleter == RecordDelete && elements[0].libContext == &context);
    Require(elements[1].object == objectB && elements[1].deleter == RecordDelete && elements[1].libContext == &context);

    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V127ResponsePlayerSessionPlayerEEEE8copyFromERKS9_(&vector, &vector) == 0);
    Require(_ZNK3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V127ResponsePlayerSessionPlayerEEEE4sizeEv(&vector) == 2);
    IntrusivePtr* elementsAfter = nullptr;
    std::memcpy(&elementsAfter, static_cast<const unsigned char*>(vector.object) + 0x38, sizeof(elementsAfter));
    Require(elementsAfter == elements);
    Require(elements[0].object == objectA && elements[1].object == objectB);
    Require(ReadCount(objectA, 0) == 2 && ReadCount(objectB, 0) == 2);
    Require(deleterCalls == 0);

    IntrusivePtr alias{vector.object, vector.deleter, vector.libContext};
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V127ResponsePlayerSessionPlayerEEEE8copyFromERKS9_(&alias, &vector) == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V127ResponsePlayerSessionPlayerEEEE8copyFromERKS9_(&vector, &alias) == 0);
    Require(_ZNK3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V127ResponsePlayerSessionPlayerEEEE4sizeEv(&vector) == 2);
    std::memcpy(&elementsAfter, static_cast<const unsigned char*>(vector.object) + 0x38, sizeof(elementsAfter));
    Require(elementsAfter == elements);
    Require(elements[0].object == objectA && elements[1].object == objectB);
    Require(ReadCount(objectA, 0) == 2 && ReadCount(objectB, 0) == 2);
    Require(deleterCalls == 0);

    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V127ResponsePlayerSessionPlayerEEEED1Ev(&vector);
    Require(ReadCount(objectA, 0) == 1 && ReadCount(objectB, 0) == 1);
    Require(deleterCalls == 0);
    std::free(sourceElements);
}

static void TestVectorCopyFromIntoUnresolvedContext() {
    NpCppWebApiTest::LibContext context;
    alignas(8) unsigned char object[ObjectSize];
    std::memset(object, 0x5a, sizeof(object));
    WriteCount(object, 0, 1);
    deleterCalls = 0;
    deletedObject = nullptr;

    auto* sourceElements = static_cast<IntrusivePtr*>(std::calloc(1, sizeof(IntrusivePtr)));
    Require(sourceElements != nullptr);
    sourceElements[0] = IntrusivePtr{object, RecordDelete, context.value()};
    alignas(8) unsigned char sourceBody[0x50];
    std::memset(sourceBody, 0, sizeof(sourceBody));
    const std::uint64_t magic = 0x434e507056656342ULL;
    const std::uint64_t one = 1;
    std::memcpy(sourceBody, &magic, sizeof(magic));
    WriteCount(sourceBody, VectorReferenceCountOffset, 1);
    WriteCount(sourceBody, 0x34, 1);
    std::memcpy(sourceBody + 0x38, &sourceElements, sizeof(sourceElements));
    std::memcpy(sourceBody + 0x40, &one, sizeof(one));
    std::memcpy(sourceBody + 0x48, &one, sizeof(one));
    const IntrusivePtr source{sourceBody, RecordDelete, context.value()};

    IntrusivePtr target;
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V127ResponsePlayerSessionPlayerEEEEC1EPNS2_10LibContextE(&target, nullptr);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V127ResponsePlayerSessionPlayerEEEE8copyFromERKS9_(&target, &source) == 0);
    Require(target.object != nullptr);
    void* bodyContext = nullptr;
    std::memcpy(&bodyContext, static_cast<const unsigned char*>(target.object) + 0x08, sizeof(bodyContext));
    Require(bodyContext == nullptr);
    Require(target.libContext == context.value());
    Require(ReadCount(object, 0) == 2);
    Require(_ZNK3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V127ResponsePlayerSessionPlayerEEEE4sizeEv(&target) == 1);

    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V127ResponsePlayerSessionPlayerEEEE8copyFromERKS9_(target.object, &source) == 0);
    std::memcpy(&bodyContext, static_cast<const unsigned char*>(target.object) + 0x08, sizeof(bodyContext));
    Require(bodyContext == nullptr);
    Require(target.libContext == context.value());
    Require(_ZNK3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V127ResponsePlayerSessionPlayerEEEE4sizeEv(target.object) == 1);

    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEE8pushBackERKS8_(static_cast<IntrusivePtr*>(target.object), sourceElements) == 0);
    std::memcpy(&bodyContext, static_cast<const unsigned char*>(target.object) + 0x08, sizeof(bodyContext));
    Require(bodyContext == nullptr);
    Require(_ZNK3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V127ResponsePlayerSessionPlayerEEEE4sizeEv(target.object) == 2);

    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V127ResponsePlayerSessionPlayerEEEED1Ev(&target);
    Require(target.object == nullptr);
    Require(ReadCount(object, 0) == 1);
    Require(deleterCalls == 0);
    std::free(sourceElements);
}

static void TestAdoptedStringVectorCountsReferences() {
    std::uint64_t context = 0;
    alignas(8) unsigned char body[ObjectSize];
    std::memset(body, 0x5a, sizeof(body));
    WriteCount(body, StringVectorReferenceCountOffset, 0);
    deleterCalls = 0;
    deletedObject = nullptr;

    VectorHandleStorage vectorStorage;
    IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(vectorStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEEC1EPS6_PFvS8_EPNS2_10LibContextE(&vector, body, RecordDelete, &context);

    Require(vector.object == body);
    Require(vector.deleter == RecordDelete);
    Require(vector.libContext == &context);
    Require(ReadCount(body, StringVectorReferenceCountOffset) == 1);
    Require(OnlyCountChanged(body, StringVectorReferenceCountOffset));

    IntrusivePtr copy;
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEEC1ERS7_(&copy, &vector);
    Require(copy.object == body);
    Require(ReadCount(body, StringVectorReferenceCountOffset) == 2);

    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEED1Ev(&copy);
    Require(ReadCount(body, StringVectorReferenceCountOffset) == 1);
    Require(deleterCalls == 0);

    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEED1Ev(&vector);
    Require(ReadCount(body, StringVectorReferenceCountOffset) == 0);
    Require(OnlyCountChanged(body, StringVectorReferenceCountOffset));
    Require(deleterCalls == 1);
    Require(deletedObject == body);
    Require(vector.object == nullptr);

    IntrusivePtr empty;
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEEC1EPS6_PFvS8_EPNS2_10LibContextE(&empty, nullptr, RecordDelete, &context);
    Require(empty.object == nullptr);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEED1Ev(&empty);
    Require(deleterCalls == 1);
}

static void TestScalarVectorAssignment() {
    std::uint64_t context = 0;
    alignas(8) unsigned char first[ObjectSize];
    alignas(8) unsigned char second[ObjectSize];
    std::memset(first, 0x5a, sizeof(first));
    std::memset(second, 0x5a, sizeof(second));
    WriteCount(first, ScalarVectorReferenceCountOffset, 2);
    WriteCount(second, ScalarVectorReferenceCountOffset, 1);
    deleterCalls = 0;

    IntrusivePtr target{first, RecordDelete, &context};
    const IntrusivePtr source{second, RecordDelete, &context};
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorImEEEaSERS6_(&target, &source);

    Require(target.object == second);
    Require(ReadCount(first, ScalarVectorReferenceCountOffset) == 1);
    Require(ReadCount(second, ScalarVectorReferenceCountOffset) == 2);
    Require(OnlyCountChanged(first, ScalarVectorReferenceCountOffset));
    Require(OnlyCountChanged(second, ScalarVectorReferenceCountOffset));
    Require(deleterCalls == 0);
}

static void TestVectorFunctionsAcceptTheHandleObject() {
    NpCppWebApiTest::LibContext context;

    VectorHandleStorage vectorStorage;
    IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(vectorStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V116RequestMatchTeamEEEEC1EPNS2_10LibContextE(&vector, context.value());
    unsigned char object[ObjectSize];
    std::memset(object, 0x5a, sizeof(object));
    WriteCount(object, 0, 1);
    IntrusivePtr filled{object, RecordDelete, context.value()};
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V116RequestMatchTeamEEEE8pushBackERKS8_(&vector, &filled) == 0);
    Require(_ZNK3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V116RequestMatchTeamEEEE4sizeEv(&vector) == 1);
    Require(_ZNK3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V116RequestMatchTeamEEEE4sizeEv(vector.object) == 1);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_7Matches2V116RequestMatchTeamEEEED1Ev(&vector);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V116RequestMatchTeamEED1Ev(&filled);

    alignas(8) unsigned char body[0x50] = {};
    const std::uint64_t magic = 0x434e507056656342ULL;
    std::memcpy(body, &magic, sizeof(magic));
    WriteCount(body, VectorReferenceCountOffset, 1);
    *reinterpret_cast<std::int32_t*>(body + 0x34) = 1;
    IntrusivePtr elements[2] = {};
    *reinterpret_cast<IntrusivePtr**>(body + 0x38) = elements;
    *reinterpret_cast<std::uint64_t*>(body + 0x40) = 2;
    *reinterpret_cast<std::uint64_t*>(body + 0x48) = 2;
    IntrusivePtr handle{body, nullptr, context.value()};

    const auto presenceBegin = reinterpret_cast<void* (APS5_VABI*)(void*, void*)>(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_11UserProfile2V113BasicPresenceEEEE5beginEv);
    const auto presenceEnd = reinterpret_cast<void* (APS5_VABI*)(void*, void*)>(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_11UserProfile2V113BasicPresenceEEEE3endEv);
    const auto presenceNext = reinterpret_cast<void* (APS5_VABI*)(void*)>(_ZN3sce2Np9CppWebApi6Common8IteratorINS2_12IntrusivePtrINS1_11UserProfile2V113BasicPresenceEEEEppEv);
    const auto presenceNotEqual = reinterpret_cast<bool (APS5_VABI*)(const void*, const void*)>(_ZNK3sce2Np9CppWebApi6Common8IteratorINS2_12IntrusivePtrINS1_11UserProfile2V113BasicPresenceEEEEneERKS9_);

    unsigned char first[0x10] = {}, last[0x10] = {};
    Require(presenceBegin(first, body) == first);
    Require(presenceEnd(last, body) == last);
    Require(presenceNotEqual(first, last));
    Require(presenceNext(first) == first);
    Require(presenceNotEqual(first, last));
    Require(presenceNext(first) == first);
    Require(!presenceNotEqual(first, last));

    Require(presenceBegin(first, &handle) == first);
    Require(presenceEnd(last, &handle) == last);
    Require(presenceNext(first) == first);
    Require(presenceNext(first) == first);
    Require(!presenceNotEqual(first, last));
}

static void TestVectorAliasedGrowth() {
    unsigned cases = 0, moves = 0;
    for (unsigned sourceIndex = 0; sourceIndex < 4; ++sourceIndex) {
        NpCppWebApiTest::LibContext context;
        alignas(8) unsigned char object[ObjectSize];
        std::memset(object, 0x5a, sizeof(object));
        WriteCount(object, 0, 1);
        deleterCalls = 0;
        deletedObject = nullptr;
        VectorHandleStorage vectorStorage;
        IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(vectorStorage.bytes);
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEEC1EPNS2_10LibContextE(&vector, context.value());
        IntrusivePtr owner{object, RecordDelete, context.value()};
        for (unsigned index = 0; index < 4; ++index)
            Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEE8pushBackERKS8_(&vector, &owner) == 0);
        for (unsigned size = 4; size < 129; ++size) {
            IntrusivePtr* before = nullptr;
            std::memcpy(&before, static_cast<const unsigned char*>(vector.object) + 0x38, sizeof(before));
            const auto oldAddress = reinterpret_cast<std::uintptr_t>(before);
            Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEE8pushBackERKS8_(&vector, &before[sourceIndex]) == 0);
            IntrusivePtr* after = nullptr;
            std::memcpy(&after, static_cast<const unsigned char*>(vector.object) + 0x38, sizeof(after));
            moves += reinterpret_cast<std::uintptr_t>(after) != oldAddress;
            Require(after[size].object == object && after[size].deleter == RecordDelete && after[size].libContext == context.value());
            Require(ReadCount(object, 0) == static_cast<std::int32_t>(size + 2));
            Require(OnlyCountChanged(object, 0));
            ++cases;
        }
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEED1Ev(&vector);
        Require(ReadCount(object, 0) == 1 && deleterCalls == 0);
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEED1Ev(&owner);
        Require(ReadCount(object, 0) == 0 && deleterCalls == 1 && deletedObject == object);
    }
    std::printf("aliased intrusive vector: %u insertions, %u moved growths\n", cases, moves);
}

static void TestUserProfileVectorAssign() {
    std::uint64_t context = 0;
    alignas(8) unsigned char first[ObjectSize];
    alignas(8) unsigned char second[ObjectSize];
    std::memset(first, 0x5a, sizeof(first));
    std::memset(second, 0x5a, sizeof(second));
    WriteCount(first, VectorReferenceCountOffset, 1);
    WriteCount(second, VectorReferenceCountOffset, 7);
    deleterCalls = 0;
    deletedObject = nullptr;

    IntrusivePtr target{first, RecordDelete, &context};
    const IntrusivePtr source{second, RecordDelete, &context};
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V112BasicProfileEEEEEEaSERKSA_(&target, &source);
    Require(target.object == second && target.deleter == RecordDelete && target.libContext == &context);
    Require(ReadCount(first, VectorReferenceCountOffset) == 0 && ReadCount(second, VectorReferenceCountOffset) == 8);
    Require(deleterCalls == 1 && deletedObject == first);

    IntrusivePtr empty{nullptr, RecordDelete, &context};
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V112BasicProfileEEEEEEaSERKSA_(&empty, &source);
    Require(empty.object == second && ReadCount(second, VectorReferenceCountOffset) == 9);
    Require(OnlyCountChanged(second, VectorReferenceCountOffset));

    IntrusivePtr presenceTarget{nullptr, RecordDelete, &context};
    const IntrusivePtr presenceSource{second, RecordDelete, &context};
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V113BasicPresenceEEEEEEaSERKSA_(&presenceTarget, &presenceSource);
    Require(presenceTarget.object == second && presenceTarget.deleter == RecordDelete && presenceTarget.libContext == &context);
    Require(ReadCount(second, VectorReferenceCountOffset) == 10);
    Require(deleterCalls == 1);
}

static MallocManagedSize MspaceStats(NpCppWebApiTest::LibContext& context) {
    MallocManagedSize stats{};
    stats.size = sizeof(MallocManagedSize);
    stats.version = 1;
    Require(sceLibcMspaceMallocStats_nid_postfix(NpCppWebApiContextMspace(context.value()), &stats) == 0);
    return stats;
}

static void TestDeleterlessWithContext() {
    NpCppWebApiTest::LibContext context;
    const MallocManagedSize baseline = MspaceStats(context);
    auto* object = static_cast<unsigned char*>(NpCppWebApiContextAllocate(context.value(), ObjectSize));
    Require(object != nullptr);
    std::memset(object, 0x5a, ObjectSize);
    WriteCount(object, 0, 1);
    Require(MspaceStats(context).currentInuseSize > baseline.currentInuseSize);

    IntrusivePtr pointer{object, nullptr, context.value()};
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V121GetRankingRequestBodyEED1Ev(&pointer);
    Require(pointer.object == nullptr);
    Require(pointer.deleter == nullptr);
    Require(pointer.libContext == context.value());
    Require(MspaceStats(context).currentInuseSize == baseline.currentInuseSize);
}

static void TestDeleterlessStringDestroysAndFrees() {
    NpCppWebApiTest::LibContext context;
    const MallocManagedSize baseline = MspaceStats(context);
    auto* object = static_cast<CommonString*>(NpCppWebApiContextAllocate(context.value(), sizeof(CommonString)));
    Require(object != nullptr);
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(object, context.value());
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(object, "context") == 0);
    WriteCount(reinterpret_cast<unsigned char*>(object), 0, 1);
    Require(MspaceStats(context).currentInuseSize > baseline.currentInuseSize);

    IntrusivePtr pointer{object, nullptr, context.value()};
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6StringEED1Ev(&pointer);
    Require(pointer.object == nullptr);
    Require(pointer.deleter == nullptr);
    Require(pointer.libContext == context.value());
    Require(MspaceStats(context).currentInuseSize == baseline.currentInuseSize);
}

static void TestDeleterlessStringVector() {
    NpCppWebApiTest::LibContext context;
    const MallocManagedSize baseline = MspaceStats(context);
    auto* body = static_cast<unsigned char*>(NpCppWebApiContextAllocate(context.value(), ObjectSize));
    Require(body != nullptr);
    std::memset(body, 0, ObjectSize);

    IntrusivePtr pointer;
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEEC1EPS6_PNS2_10LibContextE(
        &pointer, body, context.value());
    Require(ReadCount(body, StringVectorReferenceCountOffset) == 1);

    IntrusivePtr copy;
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEEC1ERS7_(&copy, &pointer);
    Require(ReadCount(body, StringVectorReferenceCountOffset) == 2);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEED2Ev(&copy);
    Require(ReadCount(body, StringVectorReferenceCountOffset) == 1);

    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEED1Ev(&pointer);
    Require(pointer.object == nullptr);
    Require(pointer.deleter == nullptr);
    Require(pointer.libContext == context.value());
    Require(MspaceStats(context).currentInuseSize == baseline.currentInuseSize);
}

static void TestLibContextLifecycle() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0xa5, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::int32_t value = 0;
    std::uint64_t storage = 0;
    std::memcpy(&value, params + 0x10, sizeof(value));
    Require(value == 0x2bc);
    std::memcpy(&storage, params + 0x18, sizeof(storage));
    Require(storage == 0x8000);
    std::memcpy(&value, params + 0x20, sizeof(value));
    Require(value == 0x80000);

    std::uint64_t context = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    Require(context == 0);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(nullptr, &context) == ExpectedInvalidArgument);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, nullptr) == ExpectedInvalidArgument);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
    Require(context != 0);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == ExpectedAlreadyInitialized);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
    Require(context == 0);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == ExpectedNotInitialized);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(nullptr) == ExpectedNotInitialized);
}

static void TestTerminateReleasesArena() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);

    std::uint64_t slots[8] = {};
    for (std::size_t index = 0; index < 8; ++index) {
        Require(_ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&slots[index]) == 0);
        Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &slots[index]) == 0);
        std::size_t mapped = 0;
        Require(sceKernelAvailableFlexibleMemorySize(&mapped) == 0);
        Require(mapped == baseline - 0x80000);
        Require(NpCppWebApiContextMspace(&slots[index]) != nullptr);
        Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&slots[index]) == 0);
        Require(slots[index] == 0);
        Require(NpCppWebApiContextMspace(&slots[index]) == nullptr);
        Require(NpCppWebApiContextReference(&slots[index]) == nullptr);
        Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&slots[index]) == ExpectedNotInitialized);
        std::size_t available = 0;
        Require(sceKernelAvailableFlexibleMemorySize(&available) == 0);
        Require(available == baseline);
    }

    std::uint64_t context = 0;
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
    void* firstMspace = NpCppWebApiContextMspace(&context);
    Require(firstMspace != nullptr);
    auto* string = static_cast<CommonString*>(NpCppWebApiContextAllocate(&context, sizeof(CommonString)));
    Require(string != nullptr);
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(string, &context);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(string, "terminate") == 0);
    WriteCount(reinterpret_cast<unsigned char*>(string), 0, 1);
    IntrusivePtr stringPointer{string, nullptr, &context};
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6StringEED1Ev(&stringPointer);
    Require(stringPointer.object == nullptr);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
    Require(NpCppWebApiContextMspace(&context) == nullptr);

    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
    void* secondMspace = NpCppWebApiContextMspace(&context);
    Require(secondMspace != nullptr);
    MallocManagedSize fresh{};
    fresh.size = sizeof(fresh);
    fresh.version = 1;
    Require(sceLibcMspaceMallocStats_nid_postfix(secondMspace, &fresh) == 0);
    Require(fresh.currentInuseSize == 0);
    auto* reused = static_cast<unsigned char*>(NpCppWebApiContextAllocate(&context, ObjectSize));
    Require(reused != nullptr);
    NpCppWebApiContextDeallocate(&context, reused);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
}

static void TestReinitializationWaitsForOperations() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::uint64_t context = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
    void* reference = NpCppWebApiContextReference(&context);
    Require(reference != nullptr);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
    std::atomic<bool> finished {false};
    std::thread worker([&] {
        finished.store(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    Require(!finished.load());
    NpCppWebApiContextDereference(reference);
    worker.join();
    Require(finished.load());
    Require(context != 0);
    auto* block = static_cast<unsigned char*>(NpCppWebApiContextAllocate(&context, 16));
    Require(block != nullptr);
    NpCppWebApiContextDeallocate(&context, block);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
}

static std::atomic<int> g_stringCopyPhase{0};

static void PauseStringCopyBeforeMemcpy() {
    g_stringCopyPhase.store(1, std::memory_order_release);
    while (g_stringCopyPhase.load(std::memory_order_acquire) != 2) std::this_thread::yield();
}

static std::atomic<bool> g_pauseCopyFired{false};

static void PauseCopyOnce() {
    if (g_pauseCopyFired.exchange(true, std::memory_order_acq_rel)) return;
    g_stringCopyPhase.store(1, std::memory_order_release);
    while (g_stringCopyPhase.load(std::memory_order_acquire) != 2) std::this_thread::yield();
}

template <typename Operation>
static bool TerminateOnPausedCopy(std::uint64_t* context, Operation operation) {
    g_stringCopyPhase.store(0, std::memory_order_release);
    g_pauseCopyFired.store(false, std::memory_order_release);
    NpCppWebApiSetStringCopyStartForTests_nid_no_patch(&PauseCopyOnce);
    std::atomic<bool> paused{false};
    std::atomic<bool> terminated{false};
    std::thread terminator([&] {
        while (g_stringCopyPhase.load(std::memory_order_acquire) == 0) std::this_thread::yield();
        if (g_stringCopyPhase.load(std::memory_order_acquire) != 1) return;
        paused.store(true, std::memory_order_release);
        terminated.store(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(context) == 0,
                         std::memory_order_release);
        g_stringCopyPhase.store(2, std::memory_order_release);
    });
    operation();
    if (g_stringCopyPhase.load(std::memory_order_acquire) == 0) {
        g_stringCopyPhase.store(3, std::memory_order_release);
    }
    terminator.join();
    NpCppWebApiSetStringCopyStartForTests_nid_no_patch(nullptr);
    return paused.load(std::memory_order_acquire) && terminated.load(std::memory_order_acquire);
}

static void TestTerminateDuringStringCopyKeepsArena() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t context = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);

    CommonString string {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&string, &context);
    g_stringCopyPhase.store(0, std::memory_order_release);
    NpCppWebApiSetStringCopyStartForTests_nid_no_patch(&PauseStringCopyBeforeMemcpy);
    bool terminated = false;
    std::thread terminator([&] {
        while (g_stringCopyPhase.load(std::memory_order_acquire) != 1) std::this_thread::yield();
        terminated = _ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0;
        g_stringCopyPhase.store(2, std::memory_order_release);
    });
    const int result = _ZN3sce2Np9CppWebApi6Common6String8copyFromEPKc(&string, "arena-lifetime");
    terminator.join();
    NpCppWebApiSetStringCopyStartForTests_nid_no_patch(nullptr);
    Require(result == 0);
    Require(terminated);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0);
    Require(available == baseline);
}

static void TestReinitializationDrainKeepsLiveState() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t context = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
    void* reference = NpCppWebApiContextReference(&context);
    Require(reference != nullptr);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);

    std::atomic<int> entered {0};
    std::atomic<int> finished {0};
    std::atomic<int> successes {0};
    std::atomic<int> already {0};
    const auto initializer = [&] {
        entered.fetch_add(1, std::memory_order_acq_rel);
        const int result = _ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context);
        if (result == 0) successes.fetch_add(1, std::memory_order_acq_rel);
        else if (result == ExpectedAlreadyInitialized) already.fetch_add(1, std::memory_order_acq_rel);
        finished.fetch_add(1, std::memory_order_acq_rel);
    };
    std::thread first(initializer);
    std::thread second(initializer);
    while (entered.load(std::memory_order_acquire) != 2) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    Require(finished.load(std::memory_order_acquire) == 0);
    std::size_t mapped = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&mapped) == 0);
    Require(mapped == baseline - 0x80000);

    NpCppWebApiContextDereference(reference);
    first.join();
    second.join();
    Require(finished.load(std::memory_order_acquire) == 2);
    Require(successes.load(std::memory_order_acquire) == 1);
    Require(already.load(std::memory_order_acquire) == 1);
    Require(context != 0);
    Require(sceKernelAvailableFlexibleMemorySize(&mapped) == 0);
    Require(mapped == baseline - 0x80000);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0);
    Require(available == baseline);
}

static void TestStringSetContextMigratesBuffer() {
    NpCppWebApiTest::LibContext first;
    NpCppWebApiTest::LibContext second;
    const auto firstBaseline = MspaceStats(first);
    const auto secondBaseline = MspaceStats(second);
    auto* string = static_cast<CommonString*>(NpCppWebApiContextAllocate(first.value(), sizeof(CommonString)));
    Require(string != nullptr);
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(string, first.value());
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(string, "payload") == 0);
    const auto firstPopulated = MspaceStats(first);
    Require(firstPopulated.currentInuseSize > firstBaseline.currentInuseSize);
    _ZN3sce2Np9CppWebApi6Common6String10setContextEPNS2_10LibContextE(string, second.value());
    Require(string->libContext == second.value());
    Require(std::strcmp(string->buffer, "payload") == 0);
    Require(MspaceStats(first).currentInuseSize < firstPopulated.currentInuseSize);
    Require(MspaceStats(second).currentInuseSize > secondBaseline.currentInuseSize);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(string);
    NpCppWebApiContextDeallocate(first.value(), string);
    Require(MspaceStats(first).currentInuseSize == firstBaseline.currentInuseSize);
    Require(MspaceStats(second).currentInuseSize == secondBaseline.currentInuseSize);
}

static void TestVectorReserveUsesContext() {
    NpCppWebApiTest::LibContext context;
    const auto baseline = MspaceStats(context);
    VectorHandleStorage vectorStorage;
    IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(vectorStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&vector, context.value());
    CommonString element {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&element, context.value());
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&element, "x") == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&vector, &element) == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE7reserveEi(&vector, 8) == 0);
    for (int index = 0; index < 10; ++index) {
        Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&vector, &element) == 0);
    }
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&vector);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&element);
    Require(MspaceStats(context).currentInuseSize == baseline.currentInuseSize);
}

static void TestVectorCopyFromKeepsHostStorage() {
    NpCppWebApiTest::LibContext source;
    VectorHandleStorage targetStorage;
    IntrusivePtr& target = *reinterpret_cast<IntrusivePtr*>(targetStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&target, nullptr);
    CommonString host {};
    _ZN3sce2Np9CppWebApi6Common6StringC1Ev(&host);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&host, "host") == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&target, &host) == 0);
    VectorHandleStorage fromStorage;
    IntrusivePtr& from = *reinterpret_cast<IntrusivePtr*>(fromStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&from, source.value());
    CommonString remote {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&remote, source.value());
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&remote, "remote") == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&from, &remote) == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8copyFromERKS5_(&target, &from) == 0);
    void* bodyContext = nullptr;
    std::memcpy(&bodyContext, static_cast<unsigned char*>(target.object) + 0x08, sizeof(bodyContext));
    Require(bodyContext == nullptr);
    for (int index = 0; index < 10; ++index) {
        Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&target, &host) == 0);
    }
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&target);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&from);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&host);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&remote);
}

static void TestTaggedStringVectorRelease() {
    NpCppWebApiTest::LibContext context;
    const auto baseline = MspaceStats(context);
    VectorHandleStorage vectorStorage;
    IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(vectorStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&vector, context.value());
    CommonString element {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&element, context.value());
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&element, "tag") == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&vector, &element) == 0);
    void* taggedBody = vector.object;
    VectorHandleStorage wrapperStorage;
    IntrusivePtr& wrapper = *reinterpret_cast<IntrusivePtr*>(wrapperStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEEC1EPS6_PNS2_10LibContextE(&wrapper, taggedBody, context.value());
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&vector);
    Require(wrapper.object == taggedBody);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEED1Ev(&wrapper);
    Require(wrapper.object == nullptr);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&element);
    Require(MspaceStats(context).currentInuseSize == baseline.currentInuseSize);
}

static CommonString FirstVectorString(const IntrusivePtr& vector) {
    const auto* body = static_cast<const unsigned char*>(vector.object);
    Require(body != nullptr);
    std::uint64_t elements = 0;
    std::uint64_t count = 0;
    std::memcpy(&elements, body + 0x38, sizeof(elements));
    std::memcpy(&count, body + 0x40, sizeof(count));
    Require(count >= 1 && elements != 0);
    CommonString first {};
    std::memcpy(&first, reinterpret_cast<const void*>(static_cast<std::uintptr_t>(elements)), sizeof(first));
    return first;
}

static void TestObjectsOutlivingContext() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t context = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);

    auto* string = static_cast<CommonString*>(NpCppWebApiContextAllocate(&context, sizeof(CommonString)));
    Require(string != nullptr);
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(string, &context);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(string, "terminate") == 0);
    WriteCount(reinterpret_cast<unsigned char*>(string), 0, 1);
    IntrusivePtr stringPointer{string, nullptr, &context};

    auto* body = static_cast<unsigned char*>(NpCppWebApiContextAllocate(&context, ObjectSize));
    Require(body != nullptr);
    std::memset(body, 0, ObjectSize);
    VectorHandleStorage vectorPointerStorage;
    IntrusivePtr& vectorPointer = *reinterpret_cast<IntrusivePtr*>(vectorPointerStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEEC1EPS6_PNS2_10LibContextE(
        &vectorPointer, body, &context);

    std::size_t mapped = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&mapped) == 0 && mapped == baseline - 0x80000);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
    Require(context == 0);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == ExpectedNotInitialized);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);

    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6StringEED1Ev(&stringPointer);
    Require(stringPointer.object == nullptr && stringPointer.deleter == nullptr);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEED1Ev(&vectorPointer);
    Require(vectorPointer.object == nullptr && vectorPointer.deleter == nullptr);

    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
    auto* reused = static_cast<unsigned char*>(NpCppWebApiContextAllocate(&context, ObjectSize));
    Require(reused != nullptr);
    NpCppWebApiContextDeallocate(&context, reused);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
}

static void TestVectorHandlesDestroyedAfterTerminate() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);

    {
        std::uint64_t context = 0;
        _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
        Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
        VectorHandleStorage storage;
        IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(storage.bytes);
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&vector, &context);
        Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE7reserveEi(&vector, 4) == 0);
        Require(vector.object != nullptr);
        Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
        Require(context == 0);
        std::size_t available = 0;
        Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&vector);
        Require(vector.object == nullptr && vector.deleter == nullptr);
    }

    {
        std::uint64_t context = 0;
        _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
        Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
        VectorHandleStorage storage;
        IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(storage.bytes);
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&vector, &context);
        CommonString element {};
        _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&element, &context);
        Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&element, "element") == 0);
        Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE7reserveEi(&vector, 4) == 0);
        Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&vector, &element) == 0);
        Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&vector, &element) == 0);
        Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&vector);
        Require(vector.object == nullptr && vector.deleter == nullptr);
        std::size_t available = 0;
        Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
    }

    {
        std::uint64_t context = 0;
        _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
        Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
        VectorHandleStorage storage;
        IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(storage.bytes);
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEEC1EPNS2_10LibContextE(
            &vector, &context);
        auto* object = static_cast<unsigned char*>(NpCppWebApiContextAllocate(&context, ObjectSize));
        Require(object != nullptr);
        std::memset(object, 0x5a, ObjectSize);
        WriteCount(object, 0, 1);
        IntrusivePtr element{object, nullptr, &context};
        Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEE8pushBackERKS8_(
                    &vector, &element) == 0);
        Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEED1Ev(&vector);
        Require(vector.object == nullptr && vector.deleter == nullptr);
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEED1Ev(&element);
        Require(element.object == nullptr && element.deleter == nullptr);
        std::size_t available = 0;
        Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
    }
}

static void TestSetContextKeepsSourceArena() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t context = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
    CommonString string {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&string, &context);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&string, "payload") == 0);

    const bool paused = TerminateOnPausedCopy(&context, [&] {
        _ZN3sce2Np9CppWebApi6Common6String10setContextEPNS2_10LibContextE(&string, nullptr);
    });
    Require(paused);
    Require(string.libContext == nullptr);
    Require(string.buffer != nullptr && std::strcmp(string.buffer, "payload") == 0);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&string);
}

static void TestCopyFromKeepsSourceArena() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t sourceContext = 0;
    std::uint64_t destinationContext = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&sourceContext);
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&destinationContext);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &sourceContext) == 0);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &destinationContext) == 0);

    CommonString source {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&source, &sourceContext);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&source, "source-value") == 0);
    CommonString destination {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&destination, &destinationContext);

    bool copyResult = false;
    const bool paused = TerminateOnPausedCopy(&sourceContext, [&] {
        copyResult = _ZN3sce2Np9CppWebApi6Common6String8copyFromERKS3_(&destination, &source) == 0;
    });
    Require(paused && copyResult);
    Require(destination.libContext == &destinationContext);
    Require(destination.buffer != nullptr && std::strcmp(destination.buffer, "source-value") == 0);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline - 0x80000);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&destination);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&destinationContext) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
}

static void TestAppendKeepsSourceArena() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t sourceContext = 0;
    std::uint64_t destinationContext = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&sourceContext);
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&destinationContext);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &sourceContext) == 0);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &destinationContext) == 0);

    CommonString source {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&source, &sourceContext);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&source, "suffix") == 0);
    CommonString destination {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&destination, &destinationContext);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&destination, "prefix") == 0);

    bool appendResult = false;
    const bool paused = TerminateOnPausedCopy(&sourceContext, [&] {
        appendResult = _ZN3sce2Np9CppWebApi6Common6String6appendERKS3_(&destination, &source) == 0;
    });
    Require(paused && appendResult);
    Require(destination.libContext == &destinationContext);
    Require(destination.buffer != nullptr && std::strcmp(destination.buffer, "prefixsuffix") == 0);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline - 0x80000);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&destination);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&destinationContext) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
}

static void TestVectorPushBackStringKeepsSourceArena() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t sourceContext = 0;
    std::uint64_t destinationContext = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&sourceContext);
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&destinationContext);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &sourceContext) == 0);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &destinationContext) == 0);

    CommonString element {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&element, &sourceContext);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&element, "remote-element") == 0);
    VectorHandleStorage storage;
    IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(storage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&vector, &destinationContext);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE7reserveEi(&vector, 4) == 0);

    bool pushResult = false;
    const bool paused = TerminateOnPausedCopy(&sourceContext, [&] {
        pushResult = _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&vector, &element) == 0;
    });
    Require(paused && pushResult);
    const CommonString copied = FirstVectorString(vector);
    Require(copied.buffer != nullptr && std::strcmp(copied.buffer, "remote-element") == 0);
    Require(copied.libContext == &destinationContext);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline - 0x80000);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&vector);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&destinationContext) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
}

static void TestVectorCopyFromKeepsSourceArena() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t sourceContext = 0;
    std::uint64_t destinationContext = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&sourceContext);
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&destinationContext);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &sourceContext) == 0);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &destinationContext) == 0);

    VectorHandleStorage fromStorage;
    IntrusivePtr& from = *reinterpret_cast<IntrusivePtr*>(fromStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&from, &sourceContext);
    CommonString remote {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&remote, &sourceContext);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&remote, "remote") == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&from, &remote) == 0);
    VectorHandleStorage targetStorage;
    IntrusivePtr& target = *reinterpret_cast<IntrusivePtr*>(targetStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&target, &destinationContext);

    bool copyResult = false;
    const bool paused = TerminateOnPausedCopy(&sourceContext, [&] {
        copyResult = _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8copyFromERKS5_(&target, &from) == 0;
    });
    Require(paused && copyResult);
    const CommonString copied = FirstVectorString(target);
    Require(copied.buffer != nullptr && std::strcmp(copied.buffer, "remote") == 0);
    Require(copied.libContext == &destinationContext);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline - 0x80000);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&target);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&from);
    Require(target.object == nullptr && target.deleter == nullptr);
    Require(from.object == nullptr && from.deleter == nullptr);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&destinationContext) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
}

static void TestNonGrowingVectorPushBackHoldsArena() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);

    {
        std::uint64_t context = 0;
        _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
        Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
        VectorHandleStorage storage;
        IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(storage.bytes);
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&vector, &context);
        Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE7reserveEi(&vector, 4) == 0);
        CommonString empty {};
        Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&vector, &empty) == 0);

        bool pushResult = false;
        const bool paused = TerminateOnPausedCopy(&context, [&] {
            pushResult = _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&vector, &empty) == 0;
        });
        Require(paused && pushResult);
        std::size_t available = 0;
        Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&vector);
        Require(vector.object == nullptr && vector.deleter == nullptr);
    }

    {
        std::uint64_t context = 0;
        _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
        Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
        VectorHandleStorage storage;
        IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(storage.bytes);
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEEC1EPNS2_10LibContextE(
            &vector, &context);
        IntrusivePtr element{nullptr, nullptr, nullptr};
        Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEE8pushBackERKS8_(
                    &vector, &element) == 0);

        bool pushResult = false;
        const bool paused = TerminateOnPausedCopy(&context, [&] {
            pushResult = _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEE8pushBackERKS8_(
                &vector, &element) == 0;
        });
        Require(paused && pushResult);
        std::size_t available = 0;
        Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEED1Ev(&vector);
        Require(vector.object == nullptr && vector.deleter == nullptr);
    }
}

static void TestUserProfileModelAndTransaction() {
    std::uint8_t profile[0xd0];
    std::memset(profile, 0xa5, sizeof(profile));
    std::uint64_t context = 0;
    Require(_ZN3sce2Np9CppWebApi11UserProfile2V112BasicProfileC1EPNS1_6Common10LibContextE(profile, &context) == 0);
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V112BasicProfile13onlineIdIsSetEv(profile) == false);
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V112BasicProfile19personalDetailIsSetEv(profile) == false);
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V112BasicProfile25isOfficiallyVerifiedIsSetEv(profile) == false);
    const bool verified = true;
    Require(_ZN3sce2Np9CppWebApi11UserProfile2V112BasicProfile23setIsOfficiallyVerifiedERKb(profile, &verified) == 0);
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V112BasicProfile25isOfficiallyVerifiedIsSetEv(profile));
    unsigned char onlineId[0x14];
    std::memset(onlineId, 0x61, sizeof(onlineId));
    Require(_ZN3sce2Np9CppWebApi11UserProfile2V112BasicProfile11setOnlineIdERK13SceNpOnlineId(profile, onlineId) == 0);
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V112BasicProfile13onlineIdIsSetEv(profile));
    unsigned char onlineIdOut[0x14];
    std::memset(onlineIdOut, 0, sizeof(onlineIdOut));
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V112BasicProfile11getOnlineIdEv(onlineIdOut, profile) == onlineIdOut);
    Require(std::memcmp(onlineIdOut, onlineId, sizeof(onlineId)) == 0);
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V112BasicProfile23getIsOfficiallyVerifiedEv(profile));
    IntrusivePtr personalDetail{reinterpret_cast<void*>(0xfeed), RecordDelete, &context};
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V112BasicProfile17getPersonalDetailEv(&personalDetail, profile) == &personalDetail);
    Require(personalDetail.object == nullptr && personalDetail.deleter == nullptr && personalDetail.libContext == nullptr);
    Require(_ZN3sce2Np9CppWebApi11UserProfile2V112BasicProfileD1Ev(profile) == profile);

    alignas(8) std::uint8_t presence[0x28];
    std::memset(presence, 0xa5, sizeof(presence));
    Require(_ZN3sce2Np9CppWebApi11UserProfile2V113BasicPresenceC1EPNS1_6Common10LibContextE(presence, &context) == 0);
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V113BasicPresence17onlineStatusIsSetEv(presence) == false);
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V113BasicPresence14inContextIsSetEv(presence) == false);
    const std::uint64_t accountId = 0x1234;
    Require(_ZN3sce2Np9CppWebApi11UserProfile2V113BasicPresence12setAccountIdERKm(presence, &accountId) == 0);
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V113BasicPresence12getAccountIdEv(presence) == 0x1234);
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V113BasicPresence14accountIdIsSetEv(presence));
    const bool inContext = true;
    Require(_ZN3sce2Np9CppWebApi11UserProfile2V113BasicPresence12setInContextERKb(presence, &inContext) == 0);
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V113BasicPresence12getInContextEv(presence));
    const std::uint32_t status = 2;
    Require(_ZN3sce2Np9CppWebApi11UserProfile2V113BasicPresence15setOnlineStatusERKNS3_12OnlineStatusE(presence, &status) == 0);
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V113BasicPresence17onlineStatusIsSetEv(presence));
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V113BasicPresence15getOnlineStatusEv(presence) == 2);
    Require(_ZN3sce2Np9CppWebApi11UserProfile2V113BasicPresenceD1Ev(presence) == presence);

    std::uint64_t transaction[0x20];
    std::memset(transaction, 0xa5, sizeof(transaction));
    Require(_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11UserProfile2V125GetPublicProfilesResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev(transaction) == 0);
    Require(_ZNK3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11UserProfile2V125GetPublicProfilesResponseEEENS4_INS2_18ResponseHeaderBaseEEEE11hasResponseEv() == 0);
    Require(_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11UserProfile2V125GetPublicProfilesResponseEEENS4_INS2_18ResponseHeaderBaseEEEED1Ev(transaction) == 0);
}

static void TestUserProfilePublicProfileRequest() {
    constexpr int NotSignedIn = static_cast<int>(0x80552907);
    Require(_ZN3sce2Np9CppWebApi11UserProfile2V115BasicProfileApi27ParameterToGetPublicProfileC1Ev() == 0);
    Require(_ZN3sce2Np9CppWebApi11UserProfile2V115BasicProfileApi27ParameterToGetPublicProfile10initializeEPNS1_6Common10LibContextEPKc() == 0);

    std::uint64_t transaction[0x20];
    std::memset(transaction, 0xa5, sizeof(transaction));
    Require(_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11UserProfile2V124GetPublicProfileResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev(transaction) == 0);
    std::memset(transaction, 0, 0x10);
    Require(_ZN3sce2Np9CppWebApi11UserProfile2V115BasicProfileApi16getPublicProfileEiRKNS4_27ParameterToGetPublicProfileERNS1_6Common11TransactionINS8_12IntrusivePtrINS3_24GetPublicProfileResponseEEENSA_INS8_18ResponseHeaderBaseEEEEE() == NotSignedIn);
    Require(_ZN3sce2Np9CppWebApi6Common15TransactionBaseINS2_12IntrusivePtrINS1_11UserProfile2V124GetPublicProfileResponseEEENS4_INS2_18ResponseHeaderBaseEEEE5startEPNS2_10LibContextE() == NotSignedIn);
    Require(_ZNK3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11UserProfile2V124GetPublicProfileResponseEEENS4_INS2_18ResponseHeaderBaseEEEE11getResponseERS8_() == NotSignedIn);
    Require(_ZN3sce2Np9CppWebApi6Common15TransactionBaseINS2_12IntrusivePtrINS1_11UserProfile2V125GetPublicProfilesResponseEEENS4_INS2_18ResponseHeaderBaseEEEE28setResponseInformationOptionEP37SceNpWebApi2ResponseInformationOption(transaction, nullptr) == static_cast<int>(0x80553508));
    Require(_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11UserProfile2V124GetPublicProfileResponseEEENS4_INS2_18ResponseHeaderBaseEEEED1Ev(transaction) == 0);

    Require(_ZN3sce2Np9CppWebApi11UserProfile2V115BasicProfileApi27ParameterToGetPublicProfile9terminateEv() == 0);
    Require(_ZN3sce2Np9CppWebApi11UserProfile2V115BasicProfileApi27ParameterToGetPublicProfileD1Ev() == 0);
}

static void TestUserProfileBoolAndSize() {
    int object = 0;
    const IntrusivePtr empty{nullptr, RecordDelete, nullptr};
    const IntrusivePtr filled{&object, nullptr, nullptr};
    Require(!_ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V112BasicProfileEEcvbEv(&empty));
    Require(_ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V112BasicProfileEEcvbEv(&filled));
    Require(!_ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V113BasicPresenceEEcvbEv(&empty));
    Require(_ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V113BasicPresenceEEcvbEv(&filled));
    Require(!_ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_15ProfanityFilter2V223FilterProfanityResponseEEcvbEv(&empty));
    Require(_ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_15ProfanityFilter2V223FilterProfanityResponseEEcvbEv(&filled));

    Require(_ZNK3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_11UserProfile2V112BasicProfileEEEE4sizeEv(&empty) == 0);
    Require(_ZNK3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_11UserProfile2V113BasicPresenceEEEE4sizeEv(&empty) == 0);

    // a body created by pushBack is host-side, so size reads it
    NpCppWebApiTest::LibContext context;
    VectorHandleStorage vectorStorage;
    IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(vectorStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEEC1EPNS2_10LibContextE(&vector, context.value());
    const IntrusivePtr element{nullptr, nullptr, context.value()};
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEE8pushBackERKS8_(&vector, &element) == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEE8pushBackERKS8_(&vector, &element) == 0);
    Require(_ZNK3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_11UserProfile2V112BasicProfileEEEE4sizeEv(&vector) == 2);
    Require(_ZNK3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_11UserProfile2V113BasicPresenceEEEE4sizeEv(&vector) == 2);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEED1Ev(&vector);
}

static void TestResidualAccessors() {
    std::uint64_t context = 0;
    alignas(8) unsigned char object[ObjectSize];
    deleterCalls = 0;
    deletedObject = nullptr;

    alignas(8) unsigned char response[0x210];
    std::memset(object, 0x5a, sizeof(object));
    WriteCount(object, VectorReferenceCountOffset, 6);
    std::memset(response, 0, sizeof(response));
    IntrusivePtr member{object, RecordDelete, &context};
    std::memcpy(response + 0x30, &member, sizeof(member));
    IntrusivePtr out{reinterpret_cast<void*>(0xfeed), RecordDelete, &context};
    Require(_ZN3sce2Np9CppWebApi11UserProfile2V125GetBasicPresencesResponse17getBasicPresencesEv(&out, response) == &out);
    Require(out.object == object && out.deleter == RecordDelete && out.libContext == &context);
    Require(ReadCount(object, VectorReferenceCountOffset) == 7);
    Require(OnlyCountChanged(object, VectorReferenceCountOffset));

    out = {nullptr, nullptr, nullptr};
    Require(_ZN3sce2Np9CppWebApi14SessionManager2V129GetPlayerSessionsResponseBody17getPlayerSessionsEv(&out, response) == &out);
    Require(out.object == object && ReadCount(object, VectorReferenceCountOffset) == 8);

    std::memset(response + 0x30, 0, sizeof(member));
    std::memcpy(response + 0x10, &member, sizeof(member));
    out = {nullptr, nullptr, nullptr};
    Require(_ZN3sce2Np9CppWebApi14SessionManager2V133ResponsePlayerSessionMemberPlayer10getPlayersEv(&out, response) == &out);
    Require(out.object == object && ReadCount(object, VectorReferenceCountOffset) == 9);

    std::memset(object, 0x5a, sizeof(object));
    WriteCount(object, 0, 4);
    std::memset(response, 0, sizeof(response));
    std::memcpy(response + 0x30, &member, sizeof(member));
    out = {nullptr, nullptr, nullptr};
    Require(_ZNK3sce2Np9CppWebApi14SessionManager2V113PlayerSession9getMemberEv(&out, response) == &out);
    Require(out.object == object && ReadCount(object, 0) == 5);
    Require(OnlyCountChanged(object, 0));

    std::memset(response, 0, sizeof(response));
    std::memcpy(response + 0xf8, &member, sizeof(member));
    out = {nullptr, nullptr, nullptr};
    Require(_ZNK3sce2Np9CppWebApi14SessionManager2V120PlayerSessionForRead9getLeaderEv(&out, response) == &out);
    Require(out.object == object && ReadCount(object, 0) == 6);

    std::memset(object, 0x5a, sizeof(object));
    WriteCount(object, StringVectorReferenceCountOffset, 2);
    std::memset(response, 0, sizeof(response));
    std::memcpy(response + 0x188, &member, sizeof(member));
    out = {nullptr, nullptr, nullptr};
    Require(_ZN3sce2Np9CppWebApi14SessionManager2V120PlayerSessionForRead28getExclusiveLeaderPrivilegesEv(&out, response) == &out);
    Require(out.object == object && ReadCount(object, StringVectorReferenceCountOffset) == 3);
    Require(OnlyCountChanged(object, StringVectorReferenceCountOffset));

    std::memset(response, 0x11, sizeof(response));
    Require(_ZN3sce2Np9CppWebApi11UserProfile2V118GetFriendsResponse10getFriendsEv(response) == response + 0x30);
    Require(_ZN3sce2Np9CppWebApi11UserProfile2V124GetBlockingUsersResponse9getBlocksEv(response) == response + 0x30);
    Require(_ZNK3sce2Np9CppWebApi14SessionManager2V120PlayerSessionForRead14getCustomData1Ev(response) == response + 0x1c8);
    Require(_ZNK3sce2Np9CppWebApi14SessionManager2V120PlayerSessionForRead14getCustomData2Ev(response) == response + 0x1e8);
    Require(_ZNK3sce2Np9CppWebApi14SessionManager2V120PlayerSessionForRead16customData1IsSetEv(response));
    Require(_ZNK3sce2Np9CppWebApi14SessionManager2V120PlayerSessionForRead16customData2IsSetEv(response));
    response[0x1e0] = 0;
    Require(!_ZNK3sce2Np9CppWebApi14SessionManager2V120PlayerSessionForRead16customData1IsSetEv(response));
    response[0x1e0] = 0x11;
    Require(_ZNK3sce2Np9CppWebApi14SessionManager2V127ResponsePlayerSessionPlayer11getPlatformEv(response) == response + 0x18);
    Require(_ZNK3sce2Np9CppWebApi15ProfanityFilter2V223FilterProfanityResponse10getMessageEv(response) == response + 0x38);
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V114PersonalDetail14getDisplayNameEv(response) == response + 0x88);
    const std::uint64_t playerAccount = 0xfeed1234;
    std::memcpy(response + 0x10, &playerAccount, sizeof(playerAccount));
    Require(_ZNK3sce2Np9CppWebApi14SessionManager2V127ResponsePlayerSessionPlayer12getAccountIdEv(response) == playerAccount);
    Require(_ZNK3sce2Np9CppWebApi14SessionManager2V118LeaderWithOnlineId12getAccountIdEv(response) == playerAccount);

    std::memset(response, 0, sizeof(response));
    IntrusivePtr headerOut{};
    Require(_ZN3sce2Np9CppWebApi6Common18ResponseHeaderBase14getHeaderValueEPKcRNS2_12IntrusivePtrINS2_6StringEEE(reinterpret_cast<const CommonResponseHeaderBase*>(response), "Content-Type", &headerOut) == static_cast<int>(0x80553512));
    Require(_ZN3sce2Np9CppWebApi17TitleCloudStorage2V17DataApi26getMultiDataStatusesByUserEiRKNS4_37ParameterToGetMultiDataStatusesByUserERNS1_6Common11TransactionINS8_12IntrusivePtrINS3_32GetMultiDataStatusesResponseBodyEEENSA_INS8_18ResponseHeaderBaseEEEEE() == static_cast<int>(0x80552907));

    std::uint64_t transactionSource[2] = {0xdeadbeefcafe, 0x0123456789ab};
    std::uint64_t transactionTarget[2] = {0, 0};
    Require(_ZN3sce2Np9CppWebApi6Common15TransactionBaseINS2_12IntrusivePtrINS1_30CommunicationRestrictionStatus2V338CommunicationRestrictionStatusResponseEEENS4_INS2_18ResponseHeaderBaseEEEEaSERKSB_(transactionTarget, transactionSource) == transactionTarget);
    Require(transactionTarget[0] == transactionSource[0] && transactionTarget[1] == transactionSource[1]);

    alignas(8) unsigned char element[ObjectSize];
    std::memset(element, 0x5a, sizeof(element));
    WriteCount(element, 0, 1);
    NpCppWebApiTest::LibContext vectorContext;
    VectorHandleStorage vectorStorage;
    IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(vectorStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEEC1EPNS2_10LibContextE(&vector, vectorContext.value());
    IntrusivePtr owner{element, RecordDelete, &context};
    for (unsigned index = 0; index < 3; ++index)
        Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEE8pushBackERKS8_(&vector, &owner) == 0);
    IntrusivePtr begin{};
    IntrusivePtr end{};
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_11UserProfile2V112BasicProfileEEEE5beginEv(&begin, &vector) == &begin);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_11UserProfile2V112BasicProfileEEEE3endEv(&end, &vector) == &end);
    IntrusivePtr wrapper{&vector, nullptr, &context};
    auto* dereferenced = _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V53SkuEEEEEEptEv(&wrapper);
    Require(dereferenced == &vector);
    Require(_ZNK3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_13InGameCatalog2V53SkuEEEE4sizeEv(dereferenced) == 3);
    IntrusivePtr step = begin;
    unsigned visited = 0;
    while (_ZNK3sce2Np9CppWebApi6Common8IteratorINS2_12IntrusivePtrINS1_11UserProfile2V112BasicProfileEEEEneERKS9_(&step, &end)) {
        Require(_ZN3sce2Np9CppWebApi6Common8IteratorINS2_12IntrusivePtrINS1_11UserProfile2V112BasicProfileEEEEppEv(&step) == &step);
        ++visited;
    }
    Require(visited == 3);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEED1Ev(&vector);
    Require(ReadCount(element, 0) == 1 && deleterCalls == 0);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEED1Ev(&owner);
}

static void TestAuditedModelAccessors() {
    std::uint64_t context = 0;
    deleterCalls = 0;
    deletedObject = nullptr;

    alignas(8) unsigned char entry[0xa0];
    std::memset(entry, 0, sizeof(entry));
    const std::uint32_t rank = 7;
    const std::int64_t score = -9000000;
    std::memcpy(entry + 0x88, &rank, sizeof(rank));
    std::memcpy(entry + 0x90, &score, sizeof(score));
    for (std::size_t index = 0; index < 0x14; ++index) entry[0x69 + index] = static_cast<unsigned char>(index + 1);
    Require(_ZNK3sce2Np9CppWebApi12Leaderboards2V15Entry7getRankEv(entry) == rank);
    Require(_ZNK3sce2Np9CppWebApi12Leaderboards2V15Entry8getScoreEv(entry) == score);
    alignas(8) unsigned char onlineId[0x14];
    std::memset(onlineId, 0, sizeof(onlineId));
    Require(_ZNK3sce2Np9CppWebApi12Leaderboards2V15Entry11getOnlineIdEv(onlineId, entry) == onlineId);
    Require(std::memcmp(onlineId, entry + 0x69, sizeof(onlineId)) == 0);

    alignas(8) unsigned char representative[0x30];
    std::memset(representative, 0, sizeof(representative));
    const std::uint64_t account = 0xfeed1234;
    std::memcpy(representative + 0x10, &account, sizeof(account));
    for (std::size_t index = 0; index < 0x14; ++index) representative[0x18 + index] = static_cast<unsigned char>(0xf0 - index);
    Require(_ZNK3sce2Np9CppWebApi14SessionManager2V114Representative12getAccountIdEv(representative) == account);
    std::memset(onlineId, 0, sizeof(onlineId));
    Require(_ZNK3sce2Np9CppWebApi14SessionManager2V114Representative11getOnlineIdEv(onlineId, representative) == onlineId);
    Require(std::memcmp(onlineId, representative + 0x18, sizeof(onlineId)) == 0);

    alignas(8) unsigned char session[0x130];
    std::memset(session, 0, sizeof(session));
    Require(_ZNK3sce2Np9CppWebApi14SessionManager2V111GameSession12getSessionIdEv(session) == session + 0x10);
    Require(_ZNK3sce2Np9CppWebApi14SessionManager2V118GameSessionForRead14getCustomData1Ev(session) == session + 0xd0);
    Require(_ZNK3sce2Np9CppWebApi14SessionManager2V118GameSessionForRead14getCustomData2Ev(session) == session + 0xf0);
    Require(!_ZNK3sce2Np9CppWebApi14SessionManager2V118GameSessionForRead16matchmakingIsSetEv(session));
    session[0x128] = 1;
    Require(_ZNK3sce2Np9CppWebApi14SessionManager2V118GameSessionForRead16matchmakingIsSetEv(session));
    Require(_ZNK3sce2Np9CppWebApi11Matchmaking2V124SubmitTicketResponseBody11getTicketIdEv(session) == session + 0x30);
    alignas(8) unsigned char detail[0x90];
    std::memset(detail, 0, sizeof(detail));
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V114PersonalDetail12getFirstNameEv(detail) == detail + 0x10);
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V114PersonalDetail11getLastNameEv(detail) == detail + 0x60);
    Require(!_ZNK3sce2Np9CppWebApi11UserProfile2V114PersonalDetail14firstNameIsSetEv(detail));
    detail[0x30] = 1;
    Require(_ZNK3sce2Np9CppWebApi11UserProfile2V114PersonalDetail14firstNameIsSetEv(detail));

    alignas(8) unsigned char nestedObject[ObjectSize];
    std::memset(nestedObject, 0x5a, sizeof(nestedObject));
    WriteCount(nestedObject, 0, 3);
    IntrusivePtr member{nestedObject, RecordDelete, &context};
    std::memset(session + 0x110, 0, sizeof(member));
    std::memcpy(session + 0xb0, &member, sizeof(member));
    IntrusivePtr out{nullptr, nullptr, nullptr};
    Require(_ZNK3sce2Np9CppWebApi14SessionManager2V118GameSessionForRead17getRepresentativeEv(&out, session) == &out);
    Require(out.object == nestedObject && out.deleter == RecordDelete && out.libContext == &context);
    Require(ReadCount(nestedObject, 0) == 4);
    std::memcpy(session + 0x110, &member, sizeof(member));
    out = {nullptr, nullptr, nullptr};
    Require(_ZNK3sce2Np9CppWebApi14SessionManager2V118GameSessionForRead14getMatchmakingEv(&out, session) == &out);
    Require(out.object == nestedObject && ReadCount(nestedObject, 0) == 5);

    alignas(8) unsigned char headers[0x18];
    std::memset(headers, 0, sizeof(headers));
    Require(std::strcmp(_ZNK3sce2Np9CppWebApi17TitleCloudStorage2V17DataApi25UploadDataResponseHeaders24getXPsnAtomicOperationIdEv(headers), "") == 0);
    Require(!_ZNK3sce2Np9CppWebApi17TitleCloudStorage2V17DataApi25UploadDataResponseHeaders24hasXPsnAtomicOperationIdEv(headers));
    alignas(8) unsigned char operationId[0x28];
    std::memset(operationId, 0, sizeof(operationId));
    std::memcpy(operationId, "op-1", 5);
    operationId[0x20] = 1;
    *reinterpret_cast<unsigned char**>(headers + 0x10) = operationId;
    Require(_ZNK3sce2Np9CppWebApi17TitleCloudStorage2V17DataApi25UploadDataResponseHeaders24getXPsnAtomicOperationIdEv(headers) == reinterpret_cast<const char*>(operationId));
    Require(_ZNK3sce2Np9CppWebApi17TitleCloudStorage2V17DataApi25UploadDataResponseHeaders24hasXPsnAtomicOperationIdEv(headers));

    alignas(8) unsigned char status[0xb8];
    std::memset(status, 0, sizeof(status));
    const std::uint64_t dataSize = 0x4000;
    const std::uint64_t updated = 0x6600000000abcdefULL;
    const std::uint32_t slotId = 12;
    std::memcpy(status + 0x10, &dataSize, sizeof(dataSize));
    std::memcpy(status + 0x40, &updated, sizeof(updated));
    for (std::size_t index = 0; index < 0x18; ++index) status[0x20 + index] = static_cast<unsigned char>(0x30 + index);
    std::memcpy(status + 0x70, "obj-9", 6);
    std::memcpy(status + 0xb4, &slotId, sizeof(slotId));
    Require(_ZNK3sce2Np9CppWebApi17TitleCloudStorage2V110DataStatus11getDataSizeEv(status) == dataSize);
    Require(_ZNK3sce2Np9CppWebApi17TitleCloudStorage2V110DataStatus22getLastUpdatedDateTimeEv(status) == updated);
    Require(_ZNK3sce2Np9CppWebApi17TitleCloudStorage2V110DataStatus7getInfoEv(status) == status + 0x20);
    Require(_ZNK3sce2Np9CppWebApi17TitleCloudStorage2V110DataStatus11getObjectIdEv(status) == reinterpret_cast<const char*>(status + 0x70));
    Require(_ZNK3sce2Np9CppWebApi17TitleCloudStorage2V110DataStatus9getSlotIdEv(status) == slotId);

    alignas(8) unsigned char body[0x50];
    std::memset(body, 0, sizeof(body));
    const std::uint64_t magic = 0x434e507056656342ULL;
    const std::uint64_t two = 2;
    std::memcpy(body, &magic, sizeof(magic));
    WriteCount(body, VectorReferenceCountOffset, 1);
    WriteCount(body, 0x34, 1);
    IntrusivePtr elements[2] = {};
    *reinterpret_cast<IntrusivePtr**>(body + 0x38) = elements;
    std::memcpy(body + 0x40, &two, sizeof(two));
    std::memcpy(body + 0x48, &two, sizeof(two));
    IntrusivePtr memberVector{body, nullptr, &context};

    alignas(8) unsigned char response[0x60];
    std::memset(response, 0, sizeof(response));
    std::memcpy(response + 0x30, &memberVector, sizeof(memberVector));
    const std::uint32_t dataCount = 9;
    std::memcpy(response + 0x5c, &dataCount, sizeof(dataCount));
    Require(_ZNK3sce2Np9CppWebApi17TitleCloudStorage2V132GetMultiDataStatusesResponseBody23getTotalDataStatusCountEv(response) == dataCount);
    IntrusivePtr copied{};
    Require(_ZN3sce2Np9CppWebApi12Leaderboards2V122GetRankingResponseBody10getEntriesEv(&copied, response) == &copied);
    Require(copied.object == body && copied.libContext == &context);
    Require(ReadCount(body, VectorReferenceCountOffset) == 2);

    auto* entryBody = _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_12Leaderboards2V15EntryEEEEEEptEv(&copied);
    Require(entryBody == body);
    Require(_ZNK3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_12Leaderboards2V15EntryEEEE4sizeEv(entryBody) == 2);
    unsigned char first[0x10] = {}, last[0x10] = {};
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_12Leaderboards2V15EntryEEEE5beginEv(first, entryBody) == first);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_12Leaderboards2V15EntryEEEE3endEv(last, entryBody) == last);
    unsigned visited = 0;
    while (_ZNK3sce2Np9CppWebApi6Common8IteratorINS2_12IntrusivePtrINS1_12Leaderboards2V15EntryEEEEneERKS9_(first, last)) {
        Require(_ZNK3sce2Np9CppWebApi6Common8IteratorINS2_12IntrusivePtrINS1_12Leaderboards2V15EntryEEEEdeEv(first) == &elements[visited]);
        Require(_ZN3sce2Np9CppWebApi6Common8IteratorINS2_12IntrusivePtrINS1_12Leaderboards2V15EntryEEEEppEv(first) == first);
        ++visited;
    }
    Require(visited == 2);

    alignas(8) unsigned char transaction[0x10];
    std::memset(transaction, 0, sizeof(transaction));
    alignas(8) unsigned char transactionOut[0x18];
    std::memset(transactionOut, 0xa5, sizeof(transactionOut));
    Require(_ZNK3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS2_6VectorINS4_INS1_13InGameCatalog2V59ContainerEEEEEEENS4_INS2_18ResponseHeaderBaseEEEE11getResponseERSB_(transaction, transactionOut) == static_cast<int>(0x80553508));
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V114RepresentativeEED1Ev(&member);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V114RepresentativeEED1Ev(&out);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_12Leaderboards2V15EntryEEEEEED1Ev(&copied);
    Require(ReadCount(nestedObject, 0) == 3 && ReadCount(body, VectorReferenceCountOffset) == 1);
    Require(deleterCalls == 0);
}

static void TestEntryGetOnlineIdCopiesAllBytes() {
    alignas(8) unsigned char entry[0x90];
    std::memset(entry, 0, sizeof(entry));
    unsigned char expected[0x14];
    for (std::size_t index = 0; index < sizeof(expected); ++index) {
        expected[index] = static_cast<unsigned char>(0x30 + index);
    }
    std::memcpy(entry + 0x69, expected, sizeof(expected));
    alignas(8) unsigned char out[0x18];
    std::memset(out, 0xa5, sizeof(out));
    Require(_ZNK3sce2Np9CppWebApi12Leaderboards2V15Entry11getOnlineIdEv(out, entry) == out);
    Require(std::memcmp(out, expected, sizeof(expected)) == 0);
    Require(out[0x14] == 0xa5);
}

static std::atomic<int> g_intrusiveReleasePhase {0};
static std::atomic<bool> g_intrusiveReleaseFired {false};

static void PauseIntrusivePtrReleaseOnce() {
    if (g_intrusiveReleaseFired.exchange(true, std::memory_order_acq_rel)) return;
    g_intrusiveReleasePhase.store(1, std::memory_order_release);
    while (g_intrusiveReleasePhase.load(std::memory_order_acquire) != 2) std::this_thread::yield();
}

static void TestReleaseHoldsArenaAcrossTerminate() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t context = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);

    auto* object = static_cast<unsigned char*>(NpCppWebApiContextAllocate(&context, ObjectSize));
    Require(object != nullptr);
    std::memset(object, 0x5a, ObjectSize);
    WriteCount(object, 0, 2);
    deleterCalls = 0;
    deletedObject = nullptr;
    IntrusivePtr first{object, RecordDelete, &context};
    IntrusivePtr second{object, RecordDelete, &context};

    g_intrusiveReleasePhase.store(0, std::memory_order_release);
    g_intrusiveReleaseFired.store(false, std::memory_order_release);
    NpCppWebApiSetIntrusivePtrReleasePauseForTests_nid_no_patch(&PauseIntrusivePtrReleaseOnce);
    std::atomic<bool> paused {false};
    std::atomic<bool> terminated {false};
    std::thread terminator([&] {
        while (g_intrusiveReleasePhase.load(std::memory_order_acquire) == 0) std::this_thread::yield();
        if (g_intrusiveReleasePhase.load(std::memory_order_acquire) != 1) return;
        paused.store(true, std::memory_order_release);
        terminated.store(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0,
                         std::memory_order_release);
        g_intrusiveReleasePhase.store(2, std::memory_order_release);
    });
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6StringEED1Ev(&first);
    if (g_intrusiveReleasePhase.load(std::memory_order_acquire) == 0) {
        g_intrusiveReleasePhase.store(3, std::memory_order_release);
    }
    terminator.join();
    NpCppWebApiSetIntrusivePtrReleasePauseForTests_nid_no_patch(nullptr);
    Require(paused.load(std::memory_order_acquire) && terminated.load(std::memory_order_acquire));
    Require(first.object == object && first.deleter == RecordDelete);
    Require(deleterCalls == 0);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6StringEED1Ev(&second);
    Require(second.object == nullptr && second.deleter == nullptr);
    Require(deleterCalls == 0);
}

static void TestTerminateReleasesExternalVectorElements() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t context = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);

    VectorHandleStorage storage;
    IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(storage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEEC1EPNS2_10LibContextE(
        &vector, &context);
    auto* object = static_cast<unsigned char*>(std::calloc(1, ObjectSize));
    Require(object != nullptr);
    std::memset(object, 0x5a, ObjectSize);
    WriteCount(object, 0, 1);
    deleterCalls = 0;
    deletedObject = nullptr;
    deletedCount = -1;
    IntrusivePtr element{object, RecordFree, &context};
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEE8pushBackERKS8_(
                &vector, &element) == 0);
    Require(ReadCount(object, 0) == 2);

    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
    Require(ReadCount(object, 0) == 1);
    Require(deleterCalls == 0);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEED1Ev(&element);
    Require(deleterCalls == 1 && deletedObject == object && deletedCount == 0);
    Require(element.object == nullptr && element.deleter == nullptr);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEED1Ev(&vector);
    Require(vector.object == nullptr && vector.deleter == nullptr);
}

static std::atomic<bool> g_snapshotFailureArmed {false};
static std::atomic<int> g_snapshotFailureFired {0};

static void ThrowSnapshotAllocationFailure() {
    if (!g_snapshotFailureArmed.load(std::memory_order_acquire)) return;
    g_snapshotFailureFired.fetch_add(1, std::memory_order_acq_rel);
    g_snapshotFailureArmed.store(false, std::memory_order_release);
    throw std::bad_alloc();
}

static unsigned char* g_snapshotReusedObject = nullptr;
static unsigned char* g_snapshotReusedReplacement = nullptr;
static void* g_snapshotReusedMapping = nullptr;
static int g_snapshotReusedCalls = 0;

static void APS5_VABI MapReusedArenaForSnapshotPointer(void* object) {
    ++g_snapshotReusedCalls;
    std::free(object);
    void* mapping = nullptr;
    Require(sceKernelMapNamedFlexibleMemory(&mapping, 0x80000, 3, 0, "SnapshotReuseMapping") == 0);
    Require(mapping != nullptr);
    g_snapshotReusedMapping = mapping;
    const auto address = reinterpret_cast<std::uintptr_t>(g_snapshotReusedObject);
    const auto base = reinterpret_cast<std::uintptr_t>(mapping);
    Require(address >= base && address - base <= 0x80000 - ObjectSize);
    auto* replacement = static_cast<unsigned char*>(mapping) + (address - base);
    g_snapshotReusedReplacement = replacement;
    std::memset(replacement, 0x5a, ObjectSize);
    WriteCount(replacement, 0, 1);
}

static std::uint64_t* g_snapshotReinitContext = nullptr;
static int g_snapshotReinitCalls = 0;
static int g_snapshotReinitStatus = -1;
static char* g_snapshotOldStringBuffer = nullptr;
static char* g_snapshotLiveStringBuffer = nullptr;
static std::size_t g_snapshotReinitInuse = 0;
static VectorHandleStorage g_snapshotReinitPointerStorage{};
static VectorHandleStorage g_snapshotReinitStringStorage{};
static unsigned char* g_snapshotReinitDummy = nullptr;

static void APS5_VABI ReinitSameContextForSnapshotString(void* object) {
    ++g_snapshotReinitCalls;
    std::free(object);
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    g_snapshotReinitStatus = _ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(
        params, g_snapshotReinitContext);
    if (g_snapshotReinitStatus != 0) return;

    IntrusivePtr& ptrVec = *reinterpret_cast<IntrusivePtr*>(g_snapshotReinitPointerStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEEC1EPNS2_10LibContextE(
        &ptrVec, g_snapshotReinitContext);
    g_snapshotReinitDummy = static_cast<unsigned char*>(std::calloc(1, ObjectSize));
    Require(g_snapshotReinitDummy != nullptr);
    WriteCount(g_snapshotReinitDummy, 0, 0);
    IntrusivePtr dummyElement{g_snapshotReinitDummy, RecordFree, g_snapshotReinitContext};
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEE8pushBackERKS8_(
                &ptrVec, &dummyElement) == 0);

    IntrusivePtr& strVec = *reinterpret_cast<IntrusivePtr*>(g_snapshotReinitStringStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&strVec, g_snapshotReinitContext);
    CommonString replacement{};
    _ZN3sce2Np9CppWebApi6Common6StringC1Ev(&replacement);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&replacement, "keep-me-alive-01234567") == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&strVec, &replacement) == 0);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&replacement);

    void* body = strVec.object;
    void* elements = nullptr;
    std::memcpy(&elements, static_cast<const unsigned char*>(body) + 0x38, sizeof(elements));
    g_snapshotLiveStringBuffer = static_cast<const CommonString*>(elements)->buffer;
    Require(g_snapshotLiveStringBuffer == g_snapshotOldStringBuffer);

    MallocManagedSize stats{};
    stats.size = sizeof(MallocManagedSize);
    stats.version = 1;
    Require(sceLibcMspaceMallocStats_nid_postfix(NpCppWebApiContextMspace(g_snapshotReinitContext), &stats) == 0);
    g_snapshotReinitInuse = stats.currentInuseSize;
}

static void TestSnapshotSkipsArenaInternalPointerAfterReuse() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t context = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);

    VectorHandleStorage pointerStorage;
    IntrusivePtr& pointerVector = *reinterpret_cast<IntrusivePtr*>(pointerStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEEC1EPNS2_10LibContextE(
        &pointerVector, &context);
    auto* external = static_cast<unsigned char*>(std::calloc(1, ObjectSize));
    Require(external != nullptr);
    std::memset(external, 0x5a, ObjectSize);
    WriteCount(external, 0, 0);
    auto* internal = static_cast<unsigned char*>(NpCppWebApiContextAllocate(&context, ObjectSize));
    Require(internal != nullptr);
    std::memset(internal, 0x5a, ObjectSize);
    WriteCount(internal, 0, 0);

    g_snapshotReusedObject = internal;
    g_snapshotReusedReplacement = nullptr;
    g_snapshotReusedMapping = nullptr;
    g_snapshotReusedCalls = 0;
    deleterCalls = 0;
    deletedObject = nullptr;
    IntrusivePtr externalElement{external, MapReusedArenaForSnapshotPointer, &context};
    IntrusivePtr internalElement{internal, RecordDelete, &context};
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEE8pushBackERKS8_(
                &pointerVector, &externalElement) == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEE8pushBackERKS8_(
                &pointerVector, &internalElement) == 0);
    Require(ReadCount(external, 0) == 1 && ReadCount(internal, 0) == 1);

    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
    Require(g_snapshotReusedCalls == 1 && g_snapshotReusedMapping != nullptr && g_snapshotReusedReplacement != nullptr);
    Require(ReadCount(g_snapshotReusedReplacement, 0) == 1);
    Require(deleterCalls == 0 && deletedObject == nullptr);
    g_snapshotReusedReplacement = nullptr;
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(g_snapshotReusedMapping), 0x80000) == 0);
    g_snapshotReusedMapping = nullptr;
    g_snapshotReusedObject = nullptr;
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);

    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEED1Ev(&pointerVector);
    Require(pointerVector.object == nullptr && pointerVector.deleter == nullptr);
}

static void TestSnapshotSkipsArenaInternalStringAfterReinit() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t context = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);

    VectorHandleStorage pointerStorage;
    IntrusivePtr& pointerVector = *reinterpret_cast<IntrusivePtr*>(pointerStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEEC1EPNS2_10LibContextE(
        &pointerVector, &context);
    auto* external = static_cast<unsigned char*>(std::calloc(1, ObjectSize));
    Require(external != nullptr);
    std::memset(external, 0x5a, ObjectSize);
    WriteCount(external, 0, 0);
    IntrusivePtr externalElement{external, ReinitSameContextForSnapshotString, &context};
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEE8pushBackERKS8_(
                &pointerVector, &externalElement) == 0);

    VectorHandleStorage stringStorage;
    IntrusivePtr& stringVector = *reinterpret_cast<IntrusivePtr*>(stringStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&stringVector, &context);
    CommonString text{};
    _ZN3sce2Np9CppWebApi6Common6StringC1Ev(&text);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&text, "reinit-snapshot-string") == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&stringVector, &text) == 0);

    void* stringBody = stringVector.object;
    Require(stringBody != nullptr);
    void* stringElements = nullptr;
    std::memcpy(&stringElements, static_cast<const unsigned char*>(stringBody) + 0x38, sizeof(stringElements));
    Require(stringElements != nullptr);
    auto* storedString = static_cast<const CommonString*>(stringElements);
    char* const oldStringBuffer = storedString->buffer;
    Require(oldStringBuffer != nullptr);

    g_snapshotOldStringBuffer = oldStringBuffer;
    g_snapshotLiveStringBuffer = nullptr;
    g_snapshotReinitInuse = 0;
    g_snapshotReinitDummy = nullptr;
    std::memset(g_snapshotReinitPointerStorage.bytes, 0, sizeof(g_snapshotReinitPointerStorage.bytes));
    std::memset(g_snapshotReinitStringStorage.bytes, 0, sizeof(g_snapshotReinitStringStorage.bytes));
    g_snapshotReinitContext = &context;
    g_snapshotReinitCalls = 0;
    g_snapshotReinitStatus = -1;
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
    g_snapshotReinitContext = nullptr;
    Require(g_snapshotReinitCalls == 1 && g_snapshotReinitStatus == 0 && context != 0);

    MallocManagedSize stats{};
    stats.size = sizeof(MallocManagedSize);
    stats.version = 1;
    Require(sceLibcMspaceMallocStats_nid_postfix(NpCppWebApiContextMspace(&context), &stats) == 0);
    Require(stats.currentInuseSize == g_snapshotReinitInuse);
    Require(std::strcmp(g_snapshotLiveStringBuffer, "keep-me-alive-01234567") == 0);
    deleterCalls = 0;
    deletedObject = nullptr;
    deletedCount = -1;
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
    Require(deleterCalls == 1 && deletedObject == g_snapshotReinitDummy && deletedCount == 0);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);

    auto& reusedStringVector = *reinterpret_cast<IntrusivePtr*>(g_snapshotReinitStringStorage.bytes);
    auto& reusedPointerVector = *reinterpret_cast<IntrusivePtr*>(g_snapshotReinitPointerStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEED1Ev(&reusedStringVector);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEED1Ev(&reusedPointerVector);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEED1Ev(&stringVector);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEED1Ev(&pointerVector);
    Require(reusedStringVector.object == nullptr && reusedStringVector.deleter == nullptr);
    Require(reusedPointerVector.object == nullptr && reusedPointerVector.deleter == nullptr);
    Require(stringVector.object == nullptr && stringVector.deleter == nullptr);
    Require(pointerVector.object == nullptr && pointerVector.deleter == nullptr);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&text);
    g_snapshotOldStringBuffer = nullptr;
    g_snapshotLiveStringBuffer = nullptr;
    g_snapshotReinitDummy = nullptr;
    deleterCalls = 0;
    deletedObject = nullptr;
    deletedCount = -1;
}

static void TestUnregisteredCopyInReusedMapping() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t context = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
    auto* allocation = static_cast<unsigned char*>(NpCppWebApiContextAllocate(&context, ObjectSize));
    Require(allocation != nullptr);
    NpCppWebApiContextDeallocate(&context, allocation);
    std::uint64_t staleContext = context;
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);

    void* mapping = nullptr;
    Require(sceKernelMapNamedFlexibleMemory(&mapping, 0x80000, 3, 0, "UnregisteredMapping") == 0);
    Require(mapping != nullptr);
    const auto address = reinterpret_cast<std::uintptr_t>(allocation);
    const auto base = reinterpret_cast<std::uintptr_t>(mapping);
    Require(address >= base && address - base < 0x80000);
    auto* object = static_cast<unsigned char*>(mapping) + (address - base);
    std::memset(object, 0x5a, ObjectSize);
    WriteCount(object, 0, 1);
    deleterCalls = 0;
    deletedObject = nullptr;

    alignas(8) unsigned char parameter[0x10];
    std::memset(parameter, 0, sizeof(parameter));
    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi22ParameterToCreateMatchC1Ev(parameter) == 0);
    IntrusivePtr body{object, RecordDelete, &staleContext};
    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi22ParameterToCreateMatch10initializeEPNS1_6Common10LibContextENS6_12IntrusivePtrINS3_18CreateMatchRequestEEE(
                parameter, &staleContext, &body) == 0);
    Require(ReadCount(object, 0) == 2);
    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi22ParameterToCreateMatch9terminateEv(parameter) == 0);
    Require(ReadCount(object, 0) == 1);
    Require(deleterCalls == 0 && deletedObject == nullptr);

    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V121GetRankingRequestBodyEED1Ev(&body);
    Require(body.object == nullptr && body.deleter == nullptr);
    Require(ReadCount(object, 0) == 0);
    Require(deleterCalls == 1 && deletedObject == object);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), 0x80000) == 0);
}

static void TestUnregisteredArenaCopyStaysInvalid() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t context = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
    std::uint64_t staleContext = context;
    auto* object = static_cast<unsigned char*>(NpCppWebApiContextAllocate(&context, ObjectSize));
    Require(object != nullptr);
    std::memset(object, 0x5a, ObjectSize);
    WriteCount(object, 0, 1);
    deleterCalls = 0;
    deletedObject = nullptr;

    alignas(8) unsigned char parameter[0x10];
    std::memset(parameter, 0, sizeof(parameter));
    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi22ParameterToCreateMatchC1Ev(parameter) == 0);
    IntrusivePtr body{object, RecordDelete, &staleContext};
    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi22ParameterToCreateMatch10initializeEPNS1_6Common10LibContextENS6_12IntrusivePtrINS3_18CreateMatchRequestEEE(
                parameter, &staleContext, &body) == 0);
    Require(ReadCount(object, 0) == 2);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);

    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi22ParameterToCreateMatch9terminateEv(parameter) == 0);
    Require(deleterCalls == 0 && deletedObject == nullptr);
    Require(body.object == object && body.deleter == RecordDelete);
}

static void TestUnregisteredArenaCopyStaysInvalidAfterAddressReuse() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t context = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
    std::uint64_t staleContext = context;
    auto* object = static_cast<unsigned char*>(NpCppWebApiContextAllocate(&context, ObjectSize));
    Require(object != nullptr);
    std::memset(object, 0x5a, ObjectSize);
    WriteCount(object, 0, 1);
    deleterCalls = 0;
    deletedObject = nullptr;

    alignas(8) unsigned char parameter[0x10];
    std::memset(parameter, 0, sizeof(parameter));
    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi22ParameterToCreateMatchC1Ev(parameter) == 0);
    IntrusivePtr body{object, RecordDelete, &staleContext};
    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi22ParameterToCreateMatch10initializeEPNS1_6Common10LibContextENS6_12IntrusivePtrINS3_18CreateMatchRequestEEE(
                parameter, &staleContext, &body) == 0);
    Require(ReadCount(object, 0) == 2);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);

    NpCppWebApiTest::LibContext reused;
    auto* replacement = static_cast<unsigned char*>(NpCppWebApiContextAllocate(reused.value(), ObjectSize));
    Require(replacement != nullptr);
    Require(replacement == object);
    std::memset(replacement, 0x5a, ObjectSize);
    WriteCount(replacement, 0, 1);
    const auto populated = MspaceStats(reused);

    Require(_ZN3sce2Np9CppWebApi7Matches2V18MatchApi22ParameterToCreateMatch9terminateEv(parameter) == 0);
    Require(ReadCount(replacement, 0) == 1);
    Require(deleterCalls == 0 && deletedObject == nullptr);
    Require(MspaceStats(reused).currentInuseSize == populated.currentInuseSize);
    Require(body.object == object && body.deleter == RecordDelete);
    WriteCount(replacement, 0, 0);
    NpCppWebApiContextDeallocate(reused.value(), replacement);
}

static void TestSnapshotFailureReleasesVectorElements() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t context = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);

    VectorHandleStorage pointerStorage;
    IntrusivePtr& pointerVector = *reinterpret_cast<IntrusivePtr*>(pointerStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEEC1EPNS2_10LibContextE(
        &pointerVector, &context);
    auto* object = static_cast<unsigned char*>(std::calloc(1, ObjectSize));
    Require(object != nullptr);
    std::memset(object, 0x5a, ObjectSize);
    WriteCount(object, 0, 1);
    deleterCalls = 0;
    deletedObject = nullptr;
    deletedCount = -1;
    IntrusivePtr element{object, RecordFree, &context};
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEEE8pushBackERKS8_(
                &pointerVector, &element) == 0);
    Require(ReadCount(object, 0) == 2);

    VectorHandleStorage stringStorage;
    IntrusivePtr& stringVector = *reinterpret_cast<IntrusivePtr*>(stringStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&stringVector, &context);
    CommonString text {};
    _ZN3sce2Np9CppWebApi6Common6StringC1Ev(&text);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&text, "snapshot") == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&stringVector, &text) == 0);

    g_snapshotFailureFired.store(0, std::memory_order_release);
    g_snapshotFailureArmed.store(true, std::memory_order_release);
    NpCppWebApiSetStringCopyStartForTests_nid_no_patch(&ThrowSnapshotAllocationFailure);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
    NpCppWebApiSetStringCopyStartForTests_nid_no_patch(nullptr);
    Require(g_snapshotFailureFired.load(std::memory_order_acquire) == 1);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
    Require(ReadCount(object, 0) == 1);
    Require(deleterCalls == 0 && deletedObject == nullptr);

    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEED1Ev(&element);
    Require(deleterCalls == 1 && deletedObject == object && deletedCount == 0);
    Require(element.object == nullptr && element.deleter == nullptr);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEED1Ev(&stringVector);
    Require(stringVector.object == nullptr && stringVector.deleter == nullptr);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEED1Ev(&pointerVector);
    Require(pointerVector.object == nullptr && pointerVector.deleter == nullptr);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&text);
}

static void TestReusedGuestMappingReleasesAdoptedObject() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t context = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
    auto* allocation = static_cast<unsigned char*>(NpCppWebApiContextAllocate(&context, ObjectSize));
    Require(allocation != nullptr);
    NpCppWebApiContextDeallocate(&context, allocation);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);

    void* mapping = nullptr;
    Require(sceKernelMapNamedFlexibleMemory(&mapping, 0x80000, 2, 0, "AdoptedMapping") == 0);
    Require(mapping != nullptr);
    const auto inside = [&] {
        const auto address = reinterpret_cast<std::uintptr_t>(allocation);
        const auto base = reinterpret_cast<std::uintptr_t>(mapping);
        return address >= base && address - base < 0x80000;
    };
    Require(inside());

    auto* object = static_cast<unsigned char*>(mapping) + (reinterpret_cast<std::uintptr_t>(allocation) -
                                                          reinterpret_cast<std::uintptr_t>(mapping));
    std::memset(object, 0x5a, ObjectSize);
    WriteCount(object, StringVectorReferenceCountOffset, 0);
    deleterCalls = 0;
    deletedObject = nullptr;
    VectorHandleStorage storage;
    IntrusivePtr& handle = *reinterpret_cast<IntrusivePtr*>(storage.bytes);
    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEEC1EPS6_PFvS8_EPNS2_10LibContextE(
        &handle, object, RecordDelete, &context);
    Require(handle.object == object && handle.deleter == RecordDelete && handle.libContext == &context);
    Require(ReadCount(object, StringVectorReferenceCountOffset) == 1);

    _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEED1Ev(&handle);
    Require(handle.object == nullptr && handle.deleter == nullptr);
    Require(ReadCount(object, StringVectorReferenceCountOffset) == 0);
    Require(deleterCalls == 1 && deletedObject == object);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), 0x80000) == 0);
}

static void TestHostBackedBodySurvivesSourceTerminate() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t source = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&source);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &source) == 0);

    VectorHandleStorage targetStorage;
    IntrusivePtr& target = *reinterpret_cast<IntrusivePtr*>(targetStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&target, nullptr);
    CommonString host {};
    _ZN3sce2Np9CppWebApi6Common6StringC1Ev(&host);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&host, "host") == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&target, &host) == 0);

    VectorHandleStorage fromStorage;
    IntrusivePtr& from = *reinterpret_cast<IntrusivePtr*>(fromStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&from, &source);
    CommonString remote {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&remote, &source);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&remote, "remote") == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&from, &remote) == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8copyFromERKS5_(&target, &from) == 0);
    void* bodyContext = nullptr;
    std::memcpy(&bodyContext, static_cast<const unsigned char*>(target.object) + 0x08, sizeof(bodyContext));
    Require(bodyContext == nullptr);

    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&from);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&remote);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&source) == 0);

    CommonString empty {};
    _ZN3sce2Np9CppWebApi6Common6StringC1Ev(&empty);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&target, &empty) == 0);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&target);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&host);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&empty);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
}

static void TestArenaReuseKeepsOldVectorInvalid() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);

    VectorHandleStorage storageA;
    IntrusivePtr& handleA = *reinterpret_cast<IntrusivePtr*>(storageA.bytes);
    void* bodyA = nullptr;
    {
        std::uint64_t contextA = 0;
        _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&contextA);
        Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &contextA) == 0);
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&handleA, &contextA);
        Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE7reserveEi(&handleA, 4) == 0);
        bodyA = handleA.object;
        Require(bodyA != nullptr);
        Require(ReadCount(static_cast<unsigned char*>(bodyA), VectorReferenceCountOffset) == 1);
        Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&contextA) == 0);
        std::size_t available = 0;
        Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
    }

    NpCppWebApiTest::LibContext contextB;
    VectorHandleStorage storageB;
    IntrusivePtr& handleB = *reinterpret_cast<IntrusivePtr*>(storageB.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&handleB, contextB.value());
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE7reserveEi(&handleB, 4) == 0);
    Require(handleB.object != nullptr);
    Require(handleB.object == bodyA);
    const auto populated = MspaceStats(contextB);

    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&handleA);
    Require(handleA.object == nullptr && handleA.deleter == nullptr);
    Require(MspaceStats(contextB).currentInuseSize == populated.currentInuseSize);
    Require(handleB.object != nullptr);

    CommonString element {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&element, contextB.value());
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&element, "reused") == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&handleB, &element) == 0);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&element);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&handleB);
    Require(handleB.object == nullptr && handleB.deleter == nullptr);
}

static void TestStaleVectorReleaseKeepsReusedBodyAlive() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);

    VectorHandleStorage staleStorage;
    IntrusivePtr& stale = *reinterpret_cast<IntrusivePtr*>(staleStorage.bytes);
    void* bodyA = nullptr;
    {
        std::uint64_t contextA = 0;
        _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&contextA);
        Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &contextA) == 0);
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&stale, &contextA);
        Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE7reserveEi(&stale, 4) == 0);
        bodyA = stale.object;
        Require(bodyA != nullptr);
        Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&contextA) == 0);
        std::size_t available = 0;
        Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
    }

    NpCppWebApiTest::LibContext contextB;
    VectorHandleStorage transientStorage;
    IntrusivePtr& transient = *reinterpret_cast<IntrusivePtr*>(transientStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&transient, contextB.value());
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE7reserveEi(&transient, 4) == 0);
    Require(transient.object == bodyA);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&transient);
    Require(transient.object == nullptr && transient.deleter == nullptr);

    VectorHandleStorage liveStorage;
    IntrusivePtr& live = *reinterpret_cast<IntrusivePtr*>(liveStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&live, contextB.value());
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE7reserveEi(&live, 4) == 0);
    Require(live.object == bodyA);
    const auto populated = MspaceStats(contextB);

    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&stale);
    Require(stale.object == nullptr && stale.deleter == nullptr);
    Require(live.object == bodyA);
    Require(ReadCount(static_cast<unsigned char*>(live.object), VectorReferenceCountOffset) == 1);
    Require(MspaceStats(contextB).currentInuseSize == populated.currentInuseSize);

    CommonString element {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&element, contextB.value());
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&element, "live") == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(&live, &element) == 0);
    const CommonString pushed = FirstVectorString(live);
    Require(pushed.buffer != nullptr && std::strcmp(pushed.buffer, "live") == 0);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&element);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&live);
    Require(live.object == nullptr && live.deleter == nullptr);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline - 0x80000);
}

static void TestNewVectorHandleAtRetiredBodyAddress() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);

    VectorHandleStorage retiredStorage;
    IntrusivePtr& retired = *reinterpret_cast<IntrusivePtr*>(retiredStorage.bytes);
    void* bodyA = nullptr;
    {
        std::uint64_t contextA = 0;
        _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&contextA);
        Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &contextA) == 0);
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&retired, &contextA);
        Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE7reserveEi(&retired, 4) == 0);
        bodyA = retired.object;
        Require(bodyA != nullptr);
        Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&contextA) == 0);
        std::size_t available = 0;
        Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
    }

    NpCppWebApiTest::LibContext contextB;
    auto* handle = static_cast<IntrusivePtr*>(NpCppWebApiContextAllocate(contextB.value(), 0x50));
    Require(handle != nullptr);
    Require(static_cast<void*>(handle) == bodyA);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(handle, contextB.value());
    bool reserveThrew = false;
    try {
        Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE7reserveEi(handle, 4) == 0);
    } catch (...) {
        reserveThrew = true;
    }
    Require(!reserveThrew);
    Require(handle->object != nullptr);
    CommonString element {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&element, contextB.value());
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&element, "fresh") == 0);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(handle, &element) == 0);
    const CommonString pushed = FirstVectorString(*handle);
    Require(pushed.buffer != nullptr && std::strcmp(pushed.buffer, "fresh") == 0);

    VectorHandleStorage copyStorage;
    IntrusivePtr& copy = *reinterpret_cast<IntrusivePtr*>(copyStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&copy, contextB.value());
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8copyFromERKS5_(&copy, handle) == 0);
    const CommonString copied = FirstVectorString(copy);
    Require(copied.buffer != nullptr && std::strcmp(copied.buffer, "fresh") == 0);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&copy);

    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&element);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(handle);
    Require(handle->object == nullptr && handle->deleter == nullptr);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&retired);
    Require(retired.object == nullptr && retired.deleter == nullptr);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline - 0x80000);
}

static void TestFailedSourceHoldStopsCopy() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t sourceContext = 0;
    std::uint64_t destinationContext = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&sourceContext);
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&destinationContext);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &sourceContext) == 0);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &destinationContext) == 0);

    CommonString source {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&source, &sourceContext);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&source, "source-value") == 0);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&sourceContext) == 0);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline - 0x80000);

    CommonString destination {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&destination, &destinationContext);
    bool copyThrew = false;
    try {
        _ZN3sce2Np9CppWebApi6Common6String8copyFromERKS3_(&destination, &source);
    } catch (...) {
        copyThrew = true;
    }
    Require(copyThrew);
    Require(destination.buffer == nullptr && destination.bufferSize == 0 &&
            destination.libContext == &destinationContext);

    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&destination, "prefix") == 0);
    bool appendThrew = false;
    try {
        _ZN3sce2Np9CppWebApi6Common6String6appendERKS3_(&destination, &source);
    } catch (...) {
        appendThrew = true;
    }
    Require(appendThrew);
    Require(destination.buffer != nullptr && std::strcmp(destination.buffer, "prefix") == 0);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&destination);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&source);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&destinationContext) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
}

static void TestDirectBodyTerminatedRejectsAccess() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t context = 0;
    std::uint64_t other = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&other);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &other) == 0);

    VectorHandleStorage storage;
    IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(storage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&vector, &context);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE7reserveEi(&vector, 4) == 0);
    auto* body = static_cast<IntrusivePtr*>(vector.object);
    Require(body != nullptr);

    CommonString element {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&element, &context);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&element, "value") == 0);
    VectorHandleStorage targetStorage;
    IntrusivePtr& target = *reinterpret_cast<IntrusivePtr*>(targetStorage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&target, &other);

    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&context) == 0);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline - 0x80000);

    bool pushThrew = false;
    try {
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(body, &element);
    } catch (...) {
        pushThrew = true;
    }
    Require(pushThrew);

    bool copyThrew = false;
    try {
        _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8copyFromERKS5_(&target,
                                                                       static_cast<const IntrusivePtr*>(body));
    } catch (...) {
        copyThrew = true;
    }
    Require(copyThrew);

    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&target);
    Require(target.object == nullptr && target.deleter == nullptr);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&vector);
    Require(vector.object == nullptr && vector.deleter == nullptr);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&element);
    Require(_ZN3sce2Np9CppWebApi6Common9terminateERNS2_10LibContextE(&other) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);
}

static void TestDirectBodyHoldsArenaAcrossTerminate() {
    alignas(8) unsigned char params[0x28];
    std::memset(params, 0, sizeof(params));
    _ZN3sce2Np9CppWebApi6Common10InitParamsC1Ev(params);
    std::size_t baseline = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&baseline) == 0);
    std::uint64_t context = 0;
    _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev(&context);
    Require(_ZN3sce2Np9CppWebApi6Common10initializeERKNS2_10InitParamsERNS2_10LibContextE(params, &context) == 0);

    VectorHandleStorage storage;
    IntrusivePtr& vector = *reinterpret_cast<IntrusivePtr*>(storage.bytes);
    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEEC1EPNS2_10LibContextE(&vector, &context);
    Require(_ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE7reserveEi(&vector, 4) == 0);
    auto* body = static_cast<IntrusivePtr*>(vector.object);
    Require(body != nullptr);
    CommonString element {};
    _ZN3sce2Np9CppWebApi6Common6StringC1EPNS2_10LibContextE(&element, &context);
    Require(_ZN3sce2Np9CppWebApi6Common6String6appendEPKc(&element, "value") == 0);

    int pushResult = -1;
    const bool paused = TerminateOnPausedCopy(&context, [&] {
        pushResult = _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEE8pushBackERKS4_(body, &element);
    });
    Require(paused);
    Require(pushResult == 0);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == baseline);

    _ZN3sce2Np9CppWebApi6Common6VectorINS2_6StringEED1Ev(&vector);
    Require(vector.object == nullptr && vector.deleter == nullptr);
    _ZN3sce2Np9CppWebApi6Common6StringD1Ev(&element);
}


static constexpr unsigned char CtorFillByte = 0xA5;
static constexpr auto CtorUnmappedAddress = static_cast<std::uintptr_t>(0x10);
static constexpr std::size_t TransactionBytes = 0x10;
static constexpr std::size_t LibContextBytes = sizeof(std::uint64_t);

using TransactionVoidConstruct = void (APS5_VABI*)(void*);
using TransactionIntConstruct = int (APS5_VABI*)(void*);
using LibContextConstruct = int (APS5_VABI*)(std::uint64_t*);

struct CopyConstructCase {
    Copy copy;
    std::size_t referenceCountOffset;
    const char* name;
};

static std::size_t CtorPageBytes() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

static std::uint8_t* MapCtorPages(std::size_t bytes) {
#ifdef _WIN32
    return static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
    void* memory = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return memory == MAP_FAILED ? nullptr : static_cast<std::uint8_t*>(memory);
#endif
}

static void UnmapCtorPages(std::uint8_t* memory, std::size_t bytes) {
#ifdef _WIN32
    (void)bytes;
    VirtualFree(memory, 0, MEM_RELEASE);
#else
    munmap(memory, bytes);
#endif
}

static bool ProtectCtorNone(std::uint8_t* memory, std::size_t bytes) {
#ifdef _WIN32
    DWORD previous = 0;
    return VirtualProtect(memory, bytes, PAGE_NOACCESS, &previous) != 0;
#else
    return mprotect(memory, bytes, PROT_NONE) == 0;
#endif
}

static unsigned char* MakeStraddle(std::uint8_t* memory, std::size_t page, std::size_t bytes) {
    unsigned char* straddling = memory + page - bytes / 2;
    return straddling;
}

static bool FaultsAs(void (*action)(void*), void* argument, const char* function) {
    try {
        action(argument);
    } catch (const GuestFaultError& error) {
        return std::string(error.what()).find(function) != std::string::npos;
    }
    return false;
}

static void RequireUnchangedBytes(const void* object, std::size_t bytes, unsigned char expected) {
    const auto* values = static_cast<const unsigned char*>(object);
    for (std::size_t index = 0; index < bytes; ++index) {
        Require(values[index] == expected);
    }
}

static void RequireZeroedBytes(const void* object, std::size_t bytes) {
    RequireUnchangedBytes(object, bytes, 0);
}

static void CheckZeroConstructValid(void (*construct)(void*), std::size_t bytes) {
    alignas(8) unsigned char storage[0x28];
    std::memset(storage, CtorFillByte, sizeof(storage));
    errno = 71;
    construct(storage);
    Require(errno == 71);
    RequireZeroedBytes(storage, bytes);
    for (std::size_t index = bytes; index < sizeof(storage); ++index) {
        Require(storage[index] == CtorFillByte);
    }
}

static void CheckZeroConstructFaults(void (*construct)(void*), const char* name, std::size_t bytes) {
    errno = 71;
    Require(FaultsAs(construct, nullptr, name));
    Require(errno == 71);

    auto* unmapped = reinterpret_cast<void*>(CtorUnmappedAddress);
    errno = 71;
    Require(FaultsAs(construct, unmapped, name));
    Require(errno == 71);

    {
        GuardedBuffer memory;
        std::memset(memory.Front(), CtorFillByte, bytes);
        memory.ReadOnly();
        errno = 71;
        Require(FaultsAs(construct, memory.Front(), name));
        Require(errno == 71);
        RequireUnchangedBytes(memory.Front(), bytes, CtorFillByte);
    }

    {
        const std::size_t page = CtorPageBytes();
        std::uint8_t* memory = MapCtorPages(page * 2);
        Require(memory != nullptr);
        Require(ProtectCtorNone(memory + page, page));
        unsigned char* straddling = MakeStraddle(memory, page, bytes);
        std::memset(straddling, CtorFillByte, bytes / 2);
        errno = 71;
        Require(FaultsAs(construct, straddling, name));
        Require(errno == 71);
        RequireUnchangedBytes(straddling, bytes / 2, CtorFillByte);
        UnmapCtorPages(memory, page * 2);
    }
}

static Construct currentIntrusiveConstruct = nullptr;

static void CallIntrusiveConstruct(void* self) {
    currentIntrusiveConstruct(static_cast<IntrusivePtr*>(self));
}

static void CheckIntrusiveDefault(Construct construct, const char* name) {
    currentIntrusiveConstruct = construct;
    CheckZeroConstructValid(CallIntrusiveConstruct, sizeof(IntrusivePtr));
    CheckZeroConstructFaults(CallIntrusiveConstruct, name, sizeof(IntrusivePtr));
}

static TransactionVoidConstruct currentTransactionVoid = nullptr;
static void CallTransactionVoid(void* self) {
    currentTransactionVoid(self);
}

static TransactionIntConstruct currentTransactionInt = nullptr;
static void CallTransactionInt(void* self) {
    Require(currentTransactionInt(self) == 0);
}

static LibContextConstruct currentLibContext = nullptr;
static void CallLibContext(void* self) {
    Require(currentLibContext(static_cast<std::uint64_t*>(self)) == 0);
}

static void CheckCopyConstructValid(const CopyConstructCase& testCase) {
    alignas(8) unsigned char object[ObjectSize];
    std::memset(object, 0x5a, sizeof(object));
    WriteCount(object, testCase.referenceCountOffset, 1);
    std::uint64_t context = 0;
    const IntrusivePtr source{object, RecordDelete, &context};
    IntrusivePtr target;
    std::memset(&target, CtorFillByte, sizeof(target));
    errno = 71;
    testCase.copy(&target, &source);
    Require(errno == 71);
    Require(target.object == object);
    Require(target.deleter == RecordDelete);
    Require(target.libContext == &context);
    Require(ReadCount(object, testCase.referenceCountOffset) == 2);
}

static void CheckCopyConstructFaults(const CopyConstructCase& testCase) {
    alignas(8) unsigned char object[ObjectSize];
    std::memset(object, 0x5a, sizeof(object));
    WriteCount(object, testCase.referenceCountOffset, 1);
    std::uint64_t context = 0;
    IntrusivePtr source{object, RecordDelete, &context};
    IntrusivePtr target;
    std::memset(&target, CtorFillByte, sizeof(target));

    errno = 71;
    try {
        testCase.copy(nullptr, &source);
        Require(false);
    } catch (const GuestFaultError& error) {
        Require(std::string(error.what()).find(testCase.name) != std::string::npos);
    }
    Require(errno == 71);
    Require(ReadCount(object, testCase.referenceCountOffset) == 1);

    errno = 71;
    try {
        testCase.copy(&target, nullptr);
        Require(false);
    } catch (const GuestFaultError& error) {
        Require(std::string(error.what()).find(testCase.name) != std::string::npos);
    }
    Require(errno == 71);
    RequireUnchangedBytes(&target, sizeof(target), CtorFillByte);
    Require(ReadCount(object, testCase.referenceCountOffset) == 1);

    auto* unmapped = reinterpret_cast<IntrusivePtr*>(CtorUnmappedAddress);
    errno = 71;
    try {
        testCase.copy(unmapped, &source);
        Require(false);
    } catch (const GuestFaultError& error) {
        Require(std::string(error.what()).find(testCase.name) != std::string::npos);
    }
    Require(errno == 71);
    Require(ReadCount(object, testCase.referenceCountOffset) == 1);

    errno = 71;
    try {
        testCase.copy(&target, unmapped);
        Require(false);
    } catch (const GuestFaultError& error) {
        Require(std::string(error.what()).find(testCase.name) != std::string::npos);
    }
    Require(errno == 71);
    RequireUnchangedBytes(&target, sizeof(target), CtorFillByte);
    Require(ReadCount(object, testCase.referenceCountOffset) == 1);

    {
        GuardedBuffer memory;
        std::memcpy(memory.Front(), &target, sizeof(target));
        memory.ReadOnly();
        errno = 71;
        try {
            testCase.copy(reinterpret_cast<IntrusivePtr*>(memory.Front()), &source);
            Require(false);
        } catch (const GuestFaultError& error) {
            Require(std::string(error.what()).find(testCase.name) != std::string::npos);
        }
        Require(errno == 71);
        RequireUnchangedBytes(memory.Front(), sizeof(target), CtorFillByte);
        Require(ReadCount(object, testCase.referenceCountOffset) == 1);
    }

    {
        GuardedBuffer memory;
        IntrusivePtr readableSource = source;
        std::memcpy(memory.Front(), &readableSource, sizeof(readableSource));
        memory.ReadOnly();
        IntrusivePtr copied;
        std::memset(&copied, CtorFillByte, sizeof(copied));
        errno = 71;
        testCase.copy(&copied, reinterpret_cast<const IntrusivePtr*>(memory.Front()));
        Require(errno == 71);
        Require(copied.object == object);
        Require(ReadCount(object, testCase.referenceCountOffset) == 2);
        WriteCount(object, testCase.referenceCountOffset, 1);
    }

    {
        const std::size_t page = CtorPageBytes();
        std::uint8_t* memory = MapCtorPages(page * 2);
        Require(memory != nullptr);
        Require(ProtectCtorNone(memory + page, page));
        unsigned char* straddling = MakeStraddle(memory, page, sizeof(IntrusivePtr));
        std::memset(straddling, CtorFillByte, sizeof(IntrusivePtr) / 2);
        errno = 71;
        try {
            testCase.copy(reinterpret_cast<IntrusivePtr*>(straddling), &source);
            Require(false);
        } catch (const GuestFaultError& error) {
            Require(std::string(error.what()).find(testCase.name) != std::string::npos);
        }
        Require(errno == 71);
        RequireUnchangedBytes(straddling, sizeof(IntrusivePtr) / 2, CtorFillByte);
        Require(ReadCount(object, testCase.referenceCountOffset) == 1);
        UnmapCtorPages(memory, page * 2);
    }

    {
        const std::size_t page = CtorPageBytes();
        std::uint8_t* memory = MapCtorPages(page * 2);
        Require(memory != nullptr);
        Require(ProtectCtorNone(memory + page, page));
        unsigned char* straddling = MakeStraddle(memory, page, sizeof(IntrusivePtr));
        std::memcpy(straddling, &source, sizeof(IntrusivePtr) / 2);
        errno = 71;
        try {
            testCase.copy(&target, reinterpret_cast<const IntrusivePtr*>(straddling));
            Require(false);
        } catch (const GuestFaultError& error) {
            Require(std::string(error.what()).find(testCase.name) != std::string::npos);
        }
        Require(errno == 71);
        RequireUnchangedBytes(&target, sizeof(target), CtorFillByte);
        Require(ReadCount(object, testCase.referenceCountOffset) == 1);
        UnmapCtorPages(memory, page * 2);
    }
}

struct NamedConstruct {
    Construct construct;
    const char* name;
};

struct NamedTransactionVoid {
    TransactionVoidConstruct construct;
    const char* name;
};

struct NamedTransactionInt {
    TransactionIntConstruct construct;
    const char* name;
};

static void TestConstructorGuestPointers() {
    const NamedConstruct defaults[] = {
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V121GetRankingRequestBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V121GetRankingRequestBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122GetRankingResponseBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122GetRankingResponseBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122RecordScoreRequestBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122RecordScoreRequestBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V123RecordScoreResponseBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V123RecordScoreResponseBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V130GetBoardDefinitionResponseBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V130GetBoardDefinitionResponseBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V14UserEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V14UserEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V19RecordApi26RecordScoreResponseHeadersEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V19RecordApi26RecordScoreResponseHeadersEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V120RequestPlayerSessionEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V120RequestPlayerSessionEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V151PostPlayerSessionsSessionIdMemberPlayersRequestBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V151PostPlayerSessionsSessionIdMemberPlayersRequestBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V129PostPlayerSessionsRequestBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V129PostPlayerSessionsRequestBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V115LocalizedStringEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V115LocalizedStringEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V126RequestPlayerSessionPlayerEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V132RequestPlayerSessionMemberPlayerEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V132RequestPlayerSessionMemberPlayerEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V124PlayerSessionPushContextEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V124PlayerSessionPushContextEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V130PostPlayerSessionsResponseBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V130PostPlayerSessionsResponseBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V154GetUsersAccountIdPlayerSessionsInvitationsResponseBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V154GetUsersAccountIdPlayerSessionsInvitationsResponseBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V132RequestCreatePlayerSessionPlayerEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V132RequestCreatePlayerSessionPlayerEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V152PostPlayerSessionsSessionIdMemberPlayersResponseBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V152PostPlayerSessionsSessionIdMemberPlayersResponseBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V59ContainerEEEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V59ContainerEEEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V132GetMultiDataStatusesResponseBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V132GetMultiDataStatusesResponseBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_15ProfanityFilter2V219WebApiFilterRequestEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_15ProfanityFilter2V219WebApiFilterRequestEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_18ResponseHeaderBaseEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_18ResponseHeaderBaseEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6StringEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6StringEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V112JoinableUserEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V112JoinableUserEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V149PostPlayerSessionsSessionIdInvitationsRequestBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V149PostPlayerSessionsSessionIdInvitationsRequestBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V12ToEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V12ToEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V150PostPlayerSessionsSessionIdInvitationsResponseBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V150PostPlayerSessionsSessionIdInvitationsResponseBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V129GetPlayerSessionsResponseBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V129GetPlayerSessionsResponseBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V160PostPlayerSessionsSessionIdJoinableSpecifiedUsersRequestBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V160PostPlayerSessionsSessionIdJoinableSpecifiedUsersRequestBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V143PutPlayerSessionsSessionIdLeaderRequestBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V143PutPlayerSessionsSessionIdLeaderRequestBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V139PatchPlayerSessionsSessionIdRequestBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V139PatchPlayerSessionsSessionIdRequestBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V130RequestPlayerSessionInvitationEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V130RequestPlayerSessionInvitationEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V113PlayerSessionEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V113PlayerSessionEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V113PlayerSessionEEEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V113PlayerSessionEEEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorImEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorImEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V118GetFriendsResponseEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V118GetFriendsResponseEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V112BasicProfileEEEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V112BasicProfileEEEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V125GetBasicPresencesResponseEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V125GetBasicPresencesResponseEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V125GetPublicProfilesResponseEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V125GetPublicProfilesResponseEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V113BasicPresenceEEEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V113BasicPresenceEEEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_30CommunicationRestrictionStatus2V338CommunicationRestrictionStatusResponseEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_30CommunicationRestrictionStatus2V338CommunicationRestrictionStatusResponseEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V124GetBlockingUsersResponseEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V124GetBlockingUsersResponseEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V121PlayerForTicketCreateEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V121PlayerForTicketCreateEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V123SubmitTicketRequestBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V123SubmitTicketRequestBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V19AttributeEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V19AttributeEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V118RequestGameSessionEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V118RequestGameSessionEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V122GameSessionPushContextEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V122GameSessionPushContextEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V124RequestGameSessionPlayerEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V124RequestGameSessionPlayerEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V127PostGameSessionsRequestBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V127PostGameSessionsRequestBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V128RequestJoinGameSessionPlayerEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V128RequestJoinGameSessionPlayerEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V130RequestGameSessionMemberPlayerEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V130RequestGameSessionMemberPlayerEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V137PatchGameSessionsSessionIdRequestBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V137PatchGameSessionsSessionIdRequestBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V149PostGameSessionsSessionIdMemberPlayersRequestBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V149PostGameSessionsSessionIdMemberPlayersRequestBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_15ProfanityFilter2V223FilterProfanityResponseEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_15ProfanityFilter2V223FilterProfanityResponseEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V122SetDataInfoRequestBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V122SetDataInfoRequestBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V17DataApi25UploadDataResponseHeadersEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V17DataApi25UploadDataResponseHeadersEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V111AddedPlayerEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V111AddedPlayerEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V113RemovedPlayerEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V113RemovedPlayerEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V113RequestMemberEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V113RequestMemberEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V116JoinMatchRequestEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V116JoinMatchRequestEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V116RequestMatchTeamEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V116RequestMatchTeamEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V117LeaveMatchRequestEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V117LeaveMatchRequestEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V118CreateMatchRequestEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V118CreateMatchRequestEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V118RequestMatchPlayerEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V118RequestMatchPlayerEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V118RequestTeamResultsEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V118RequestTeamResultsEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V119AdditionalStatisticEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V119AdditionalStatisticEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V119CreateMatchResponseEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V119CreateMatchResponseEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V119RequestInGameRosterEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V119RequestInGameRosterEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V119RequestMatchResultsEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V119RequestMatchResultsEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V120ReportResultsRequestEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V120ReportResultsRequestEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V120RequestPlayerResultsEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V120RequestPlayerResultsEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V120RequestTeamStatisticEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V120RequestTeamStatisticEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V122GetMatchDetailResponseEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V122GetMatchDetailResponseEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V122RequestMatchStatisticsEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V122RequestMatchStatisticsEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V122RequestPlayerStatisticEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V122RequestPlayerStatisticEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V123RequestTeamMemberResultEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V123RequestTeamMemberResultEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V124RequestCompetitiveResultEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V124RequestCompetitiveResultEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V124UpdateMatchDetailRequestEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V124UpdateMatchDetailRequestEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V124UpdateMatchStatusRequestEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V124UpdateMatchStatusRequestEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V126RequestTeamMemberStatisticEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V126RequestTeamMemberStatisticEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V114PersonalDetailEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V114PersonalDetailEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V124GetPublicProfileResponseEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V124GetPublicProfileResponseEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V136GetFriendsPlayerSessionsResponseBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V136GetFriendsPlayerSessionsResponseBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V17DataApi26SetDataInfoResponseHeadersEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V17DataApi26SetDataInfoResponseHeadersEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V17DataApi27DownloadDataResponseHeadersEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V17DataApi27DownloadDataResponseHeadersEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V120GetOfferResponseBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V120GetOfferResponseBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V121GetTicketResponseBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V121GetTicketResponseBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V124SubmitTicketResponseBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V124SubmitTicketResponseBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V18LocationEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V18LocationEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V155PatchPlayerSessionsSessionIdMembersAccountIdRequestBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V155PatchPlayerSessionsSessionIdMembersAccountIdRequestBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V155PostPlayerSessionsSessionIdMemberSpectatorsResponseBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V155PostPlayerSessionsSessionIdMemberSpectatorsResponseBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V123MemberWithMultiPlatformEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V123MemberWithMultiPlatformEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V127GetGameSessionsResponseBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V127GetGameSessionsResponseBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V128PostGameSessionsResponseBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V128PostGameSessionsResponseBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V150PostGameSessionsSessionIdMemberPlayersResponseBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V150PostGameSessionsSessionIdMemberPlayersResponseBodyEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V150PostGameSessionsSessionIdSessionMessageRequestBodyEEC1Ev, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V150PostGameSessionsSessionIdSessionMessageRequestBodyEEC1Ev"},
    };
    for (const auto& testCase : defaults) CheckIntrusiveDefault(testCase.construct, testCase.name);

    const CopyConstructCase copies[] = {
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V121GetRankingRequestBodyEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V121GetRankingRequestBodyEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122RecordScoreRequestBodyEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122RecordScoreRequestBodyEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V115LocalizedStringEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V115LocalizedStringEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V151PostPlayerSessionsSessionIdMemberPlayersRequestBodyEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V151PostPlayerSessionsSessionIdMemberPlayersRequestBodyEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V129PostPlayerSessionsRequestBodyEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V129PostPlayerSessionsRequestBodyEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V132RequestPlayerSessionMemberPlayerEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V132RequestPlayerSessionMemberPlayerEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_13InGameCatalog2V59ContainerEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_13InGameCatalog2V59ContainerEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_13InGameCatalog2V57ProductEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_13InGameCatalog2V57ProductEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_15ProfanityFilter2V219WebApiFilterRequestEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_15ProfanityFilter2V219WebApiFilterRequestEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V149PostPlayerSessionsSessionIdInvitationsRequestBodyEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V149PostPlayerSessionsSessionIdInvitationsRequestBodyEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V160PostPlayerSessionsSessionIdJoinableSpecifiedUsersRequestBodyEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V160PostPlayerSessionsSessionIdJoinableSpecifiedUsersRequestBodyEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V143PutPlayerSessionsSessionIdLeaderRequestBodyEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V143PutPlayerSessionsSessionIdLeaderRequestBodyEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V139PatchPlayerSessionsSessionIdRequestBodyEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V139PatchPlayerSessionsSessionIdRequestBodyEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V12ToEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V12ToEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V59ContainerEEEEEEC1ERKSA_, VectorReferenceCountOffset, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V59ContainerEEEEEEC1ERKSA_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_30CommunicationRestrictionStatus2V338CommunicationRestrictionStatusResponseEEC1ERKS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_30CommunicationRestrictionStatus2V338CommunicationRestrictionStatusResponseEEC1ERKS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V113BasicPresenceEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V113BasicPresenceEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V112BasicProfileEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V112BasicProfileEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V123SubmitTicketRequestBodyEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11Matchmaking2V123SubmitTicketRequestBodyEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V122GameSessionPushContextEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V122GameSessionPushContextEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V124PlayerSessionPushContextEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V124PlayerSessionPushContextEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V127PostGameSessionsRequestBodyEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V127PostGameSessionsRequestBodyEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V130RequestGameSessionMemberPlayerEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V130RequestGameSessionMemberPlayerEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V137PatchGameSessionsSessionIdRequestBodyEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V137PatchGameSessionsSessionIdRequestBodyEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V149PostGameSessionsSessionIdMemberPlayersRequestBodyEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V149PostGameSessionsSessionIdMemberPlayersRequestBodyEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V122SetDataInfoRequestBodyEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V122SetDataInfoRequestBodyEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V116JoinMatchRequestEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V116JoinMatchRequestEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V117LeaveMatchRequestEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V117LeaveMatchRequestEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V118CreateMatchRequestEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V118CreateMatchRequestEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V119RequestMatchResultsEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V119RequestMatchResultsEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V120ReportResultsRequestEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V120ReportResultsRequestEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V124UpdateMatchDetailRequestEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V124UpdateMatchDetailRequestEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V124UpdateMatchStatusRequestEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_7Matches2V124UpdateMatchStatusRequestEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V59ContainerEEEEEEC1ERSA_, VectorReferenceCountOffset, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V59ContainerEEEEEEC1ERSA_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEEC1ERS7_, StringVectorReferenceCountOffset, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V16FriendEEC1ERKS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V16FriendEEC1ERKS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V125FriendJoinedPlayerSessionEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V125FriendJoinedPlayerSessionEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V155PatchPlayerSessionsSessionIdMembersAccountIdRequestBodyEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V155PatchPlayerSessionsSessionIdMembersAccountIdRequestBodyEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6BinaryEEC1ERKS5_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6BinaryEEC1ERKS5_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V118GameSessionForReadEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V118GameSessionForReadEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V120PlayerSessionForReadEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V120PlayerSessionForReadEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V150PostGameSessionsSessionIdSessionMessageRequestBodyEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V150PostGameSessionsSessionIdSessionMessageRequestBodyEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V16AvatarEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V16AvatarEEC1ERS7_"},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V15EntryEEC1ERS7_, 0, "_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V15EntryEEC1ERS7_"},
    };
    for (const auto& testCase : copies) {
        CheckCopyConstructValid(testCase);
        CheckCopyConstructFaults(testCase);
    }

    currentLibContext = _ZN3sce2Np9CppWebApi6Common10LibContextC1Ev;
    CheckZeroConstructValid(CallLibContext, LibContextBytes);
    CheckZeroConstructFaults(CallLibContext, "_ZN3sce2Np9CppWebApi6Common10LibContextC1Ev", LibContextBytes);

    const NamedTransactionVoid voidTransactions[] = {
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_10Activities2V114UserActivities26GetUsersActivitiesResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_10Activities2V114UserActivities26GetUsersActivitiesResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS2_6VectorINS4_INS1_13InGameCatalog2V59ContainerEEEEEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS2_6VectorINS4_INS1_13InGameCatalog2V59ContainerEEEEEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_17TitleCloudStorage2V132GetMultiDataStatusesResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_17TitleCloudStorage2V132GetMultiDataStatusesResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_17TitleCloudStorage2V122UploadDataResponseBodyEEENS4_INS6_7DataApi25UploadDataResponseHeadersEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_17TitleCloudStorage2V122UploadDataResponseBodyEEENS4_INS6_7DataApi25UploadDataResponseHeadersEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS2_6BinaryEEENS4_INS1_17TitleCloudStorage2V17DataApi27DownloadDataResponseHeadersEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS2_6BinaryEEENS4_INS1_17TitleCloudStorage2V17DataApi27DownloadDataResponseHeadersEEEEC1Ev"},
    };
    for (const auto& testCase : voidTransactions) {
        currentTransactionVoid = testCase.construct;
        CheckZeroConstructValid(CallTransactionVoid, TransactionBytes);
        CheckZeroConstructFaults(CallTransactionVoid, testCase.name, TransactionBytes);
    }

    const NamedTransactionInt intTransactions[] = {
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_12Leaderboards2V122GetRankingResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_12Leaderboards2V122GetRankingResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_12Leaderboards2V123RecordScoreResponseBodyEEENS4_INS6_9RecordApi26RecordScoreResponseHeadersEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_12Leaderboards2V123RecordScoreResponseBodyEEENS4_INS6_9RecordApi26RecordScoreResponseHeadersEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_12Leaderboards2V130GetBoardDefinitionResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_12Leaderboards2V130GetBoardDefinitionResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_15DefaultResponseENS2_12IntrusivePtrINS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_15DefaultResponseENS2_12IntrusivePtrINS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V154GetUsersAccountIdPlayerSessionsInvitationsResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V154GetUsersAccountIdPlayerSessionsInvitationsResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V130PostPlayerSessionsResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V130PostPlayerSessionsResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V152PostPlayerSessionsSessionIdMemberPlayersResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V152PostPlayerSessionsSessionIdMemberPlayersResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V129GetPlayerSessionsResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V129GetPlayerSessionsResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11UserProfile2V118GetFriendsResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11UserProfile2V118GetFriendsResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11UserProfile2V124GetBlockingUsersResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11UserProfile2V124GetBlockingUsersResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11UserProfile2V125GetBasicPresencesResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11UserProfile2V125GetBasicPresencesResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_15ProfanityFilter2V223FilterProfanityResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_15ProfanityFilter2V223FilterProfanityResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_30CommunicationRestrictionStatus2V338CommunicationRestrictionStatusResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_30CommunicationRestrictionStatus2V338CommunicationRestrictionStatusResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V161PostPlayerSessionsSessionIdJoinableSpecifiedUsersResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V161PostPlayerSessionsSessionIdJoinableSpecifiedUsersResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V150PostPlayerSessionsSessionIdInvitationsResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V150PostPlayerSessionsSessionIdInvitationsResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11UserProfile2V125GetPublicProfilesResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11UserProfile2V125GetPublicProfilesResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11Matchmaking2V120GetOfferResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11Matchmaking2V120GetOfferResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11Matchmaking2V124SubmitTicketResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11Matchmaking2V124SubmitTicketResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V127GetGameSessionsResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V127GetGameSessionsResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V128PostGameSessionsResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V128PostGameSessionsResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V150PostGameSessionsSessionIdMemberPlayersResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V150PostGameSessionsSessionIdMemberPlayersResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_7Matches2V119CreateMatchResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_7Matches2V119CreateMatchResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_15DefaultResponseENS2_12IntrusivePtrINS1_17TitleCloudStorage2V17DataApi26SetDataInfoResponseHeadersEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_15DefaultResponseENS2_12IntrusivePtrINS1_17TitleCloudStorage2V17DataApi26SetDataInfoResponseHeadersEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11UserProfile2V124GetPublicProfileResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_11UserProfile2V124GetPublicProfileResponseEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
        {_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V136GetFriendsPlayerSessionsResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev, "_ZN3sce2Np9CppWebApi6Common11TransactionINS2_12IntrusivePtrINS1_14SessionManager2V136GetFriendsPlayerSessionsResponseBodyEEENS4_INS2_18ResponseHeaderBaseEEEEC1Ev"},
    };
    for (const auto& testCase : intTransactions) {
        currentTransactionInt = testCase.construct;
        CheckZeroConstructValid(CallTransactionInt, TransactionBytes);
        CheckZeroConstructFaults(CallTransactionInt, testCase.name, TransactionBytes);
    }
}

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "alias-vector") == 0) { TestVectorAliasedGrowth(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "outliving") == 0) { TestObjectsOutlivingContext(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "vector-destroy") == 0) { TestVectorHandlesDestroyedAfterTerminate(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "source-setcontext") == 0) { TestSetContextKeepsSourceArena(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "source-copyfrom") == 0) { TestCopyFromKeepsSourceArena(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "source-append") == 0) { TestAppendKeepsSourceArena(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "source-pushback") == 0) { TestVectorPushBackStringKeepsSourceArena(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "source-vectorcopy") == 0) { TestVectorCopyFromKeepsSourceArena(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "non-growing") == 0) { TestNonGrowingVectorPushBackHoldsArena(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "release-hold") == 0) { TestReleaseHoldsArenaAcrossTerminate(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "external-elements") == 0) { TestTerminateReleasesExternalVectorElements(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "unregistered-reuse") == 0) { TestUnregisteredCopyInReusedMapping(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "arena-copy-invalid") == 0) { TestUnregisteredArenaCopyStaysInvalid(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "arena-copy-reused") == 0) { TestUnregisteredArenaCopyStaysInvalidAfterAddressReuse(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "snapshot-failure") == 0) { TestSnapshotFailureReleasesVectorElements(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "snapshot-pointer-reuse") == 0) { TestSnapshotSkipsArenaInternalPointerAfterReuse(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "snapshot-string-reinit") == 0) { TestSnapshotSkipsArenaInternalStringAfterReinit(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "reused-mapping") == 0) { TestReusedGuestMappingReleasesAdoptedObject(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "host-body") == 0) { TestHostBackedBodySurvivesSourceTerminate(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "arena-reuse") == 0) { TestArenaReuseKeepsOldVectorInvalid(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "stale-release") == 0) { TestStaleVectorReleaseKeepsReusedBodyAlive(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "retired-record") == 0) { TestNewVectorHandleAtRetiredBodyAddress(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "failed-source") == 0) { TestFailedSourceHoldStopsCopy(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "reinit-drain") == 0) { TestReinitializationDrainKeepsLiveState(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "direct-terminated") == 0) { TestDirectBodyTerminatedRejectsAccess(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "direct-hold") == 0) { TestDirectBodyHoldsArenaAcrossTerminate(); return 0; }
    Require(sizeof(IntrusivePtr) == 0x18);

    const Construct constructors[] = {
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V121GetRankingRequestBodyEEC1Ev,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122GetRankingResponseBodyEEC1Ev,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122RecordScoreRequestBodyEEC1Ev,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V123RecordScoreResponseBodyEEC1Ev,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V130GetBoardDefinitionResponseBodyEEC1Ev,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V14UserEEC1Ev,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V19RecordApi26RecordScoreResponseHeadersEEC1Ev,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_15ProfanityFilter2V219WebApiFilterRequestEEC1Ev,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_18ResponseHeaderBaseEEC1Ev,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6StringEEC1Ev,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V132GetMultiDataStatusesResponseBodyEEC1Ev,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V59ContainerEEEEEEC1Ev,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V125GetPublicProfilesResponseEEC1Ev,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_30CommunicationRestrictionStatus2V338CommunicationRestrictionStatusResponseEEC1Ev,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V124GetPublicProfileResponseEEC1Ev,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V114PersonalDetailEEC1Ev,
    };
    for (const auto construct : constructors) TestConstruct(construct);

    const Access accessors[] = {
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V121GetRankingRequestBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122GetRankingResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122RecordScoreRequestBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V123RecordScoreResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V130GetBoardDefinitionResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V14UserEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V15EntryEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V19RecordApi26RecordScoreResponseHeadersEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6BinaryEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_12Leaderboards2V15EntryEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V113BasicPresenceEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V118GetFriendsResponseEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V124GetBlockingUsersResponseEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V125GetBasicPresencesResponseEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_15ProfanityFilter2V223FilterProfanityResponseEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_30CommunicationRestrictionStatus2V338CommunicationRestrictionStatusResponseEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_18ResponseHeaderBaseEE3getEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_18ResponseHeaderBaseEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6StringEE3getEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6StringEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V113BasicPresenceEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V113BasicPresenceEEEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorImEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorImEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_13InGameCatalog2V57ProductEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_13InGameCatalog2V59ContainerEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V110DataStatusEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V132GetMultiDataStatusesResponseBodyEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V15OwnerEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V53SkuEEEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V57ProductEEEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V59ContainerEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V59ContainerEEEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_17TitleCloudStorage2V110DataStatusEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V112BasicProfileEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V125GetPublicProfilesResponseEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V112BasicProfileEEEEEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V112BasicProfileEEEEEEdeEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V124GetPublicProfileResponseEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V16AvatarEEptEv,
        _ZNK3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V16AvatarEEEEEEdeEv,
    };
    for (const auto access : accessors) TestAccess(access);

    const Copy copies[] = {
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V121GetRankingRequestBodyEEC1ERS7_,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122RecordScoreRequestBodyEEC1ERS7_,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_15ProfanityFilter2V219WebApiFilterRequestEEC1ERS7_,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_13InGameCatalog2V57ProductEEC1ERS7_,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_13InGameCatalog2V59ContainerEEC1ERS7_,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V112BasicProfileEEC1ERS7_,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V113BasicPresenceEEC1ERS7_,
        _ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_30CommunicationRestrictionStatus2V338CommunicationRestrictionStatusResponseEEC1ERKS7_,
    };
    for (const auto copy : copies) TestCopy(copy);

    const AssignCase assignments[] = {
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_14SessionManager2V113PlayerSessionEEaSERS7_, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_14SessionManager2V113PlayerSessionEEEEEEaSERKSA_, VectorReferenceCountOffset},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V59ContainerEEEEEEaSERKSA_, VectorReferenceCountOffset},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorImEEEaSERS6_, ScalarVectorReferenceCountOffset},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V113BasicPresenceEEEEEEaSERKSA_, VectorReferenceCountOffset},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V112BasicProfileEEEEEEaSERKSA_, VectorReferenceCountOffset},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_30CommunicationRestrictionStatus2V338CommunicationRestrictionStatusResponseEEaSERKS7_, 0},
    };
    for (const auto& testCase : assignments) TestAssign(testCase);

    const DestroyCase destructors[] = {
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V121GetRankingRequestBodyEED1Ev, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122GetRankingResponseBodyEED1Ev, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V122RecordScoreRequestBodyEED1Ev, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V123RecordScoreResponseBodyEED1Ev, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V130GetBoardDefinitionResponseBodyEED1Ev, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V14UserEED1Ev, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_12Leaderboards2V19RecordApi26RecordScoreResponseHeadersEED1Ev, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_12Leaderboards2V15EntryEEEEEED1Ev, VectorReferenceCountOffset},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_15ProfanityFilter2V219WebApiFilterRequestEED1Ev, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_18ResponseHeaderBaseEED1Ev, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6StringEED1Ev, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEED1Ev, StringVectorReferenceCountOffset},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorImEEED1Ev, ScalarVectorReferenceCountOffset},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V113BasicPresenceEEEEEED1Ev, VectorReferenceCountOffset},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_13InGameCatalog2V57ProductEED1Ev, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_13InGameCatalog2V59ContainerEED1Ev, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V132GetMultiDataStatusesResponseBodyEED1Ev, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_17TitleCloudStorage2V15OwnerEED1Ev, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V53SkuEEEEEED1Ev, VectorReferenceCountOffset},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V57ProductEEEEEED1Ev, VectorReferenceCountOffset},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_13InGameCatalog2V59ContainerEEEEEED1Ev, VectorReferenceCountOffset},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_17TitleCloudStorage2V110DataStatusEEEEEED1Ev, VectorReferenceCountOffset},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V112BasicProfileEED1Ev, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V113BasicPresenceEED1Ev, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_30CommunicationRestrictionStatus2V338CommunicationRestrictionStatusResponseEED1Ev, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V112BasicProfileEEEEEED1Ev, VectorReferenceCountOffset},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS1_11UserProfile2V124GetPublicProfileResponseEED1Ev, 0},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS3_INS1_11UserProfile2V16AvatarEEEEEED1Ev, VectorReferenceCountOffset},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorINS2_6StringEEEED1Ev, StringVectorReferenceCountOffset},
        {_ZN3sce2Np9CppWebApi6Common12IntrusivePtrINS2_6VectorImEEED1Ev, ScalarVectorReferenceCountOffset},
    };
    for (const auto& testCase : destructors) TestDestroy(testCase);

    TestSharedOwnership();
    TestMatchmakingSharedOwnership();
    TestMatchTeamVectorSize();
    TestVectorPushBackReleasesElements();
    TestVectorCopyFromSelfPreservesElements();
    TestVectorCopyFromIntoUnresolvedContext();
    TestAdoptedStringVectorCountsReferences();
    TestScalarVectorAssignment();
    TestVectorFunctionsAcceptTheHandleObject();
    TestUserProfileVectorAssign();
    TestUserProfileModelAndTransaction();
    TestDeleterlessWithContext();
    TestDeleterlessStringDestroysAndFrees();
    TestDeleterlessStringVector();
    TestLibContextLifecycle();
    TestTerminateReleasesArena();
    TestReinitializationWaitsForOperations();
    TestTerminateDuringStringCopyKeepsArena();
    TestReinitializationDrainKeepsLiveState();
    TestStringSetContextMigratesBuffer();
    TestVectorReserveUsesContext();
    TestVectorCopyFromKeepsHostStorage();
    TestTaggedStringVectorRelease();
    TestObjectsOutlivingContext();
    TestVectorHandlesDestroyedAfterTerminate();
    TestSetContextKeepsSourceArena();
    TestCopyFromKeepsSourceArena();
    TestAppendKeepsSourceArena();
    TestVectorPushBackStringKeepsSourceArena();
    TestVectorCopyFromKeepsSourceArena();
    TestNonGrowingVectorPushBackHoldsArena();
    TestReleaseHoldsArenaAcrossTerminate();
    TestTerminateReleasesExternalVectorElements();
    TestUnregisteredCopyInReusedMapping();
    TestUnregisteredArenaCopyStaysInvalid();
    TestUnregisteredArenaCopyStaysInvalidAfterAddressReuse();
    TestSnapshotFailureReleasesVectorElements();
    TestSnapshotSkipsArenaInternalPointerAfterReuse();
    TestSnapshotSkipsArenaInternalStringAfterReinit();
    TestReusedGuestMappingReleasesAdoptedObject();
    TestHostBackedBodySurvivesSourceTerminate();
    TestArenaReuseKeepsOldVectorInvalid();
    TestStaleVectorReleaseKeepsReusedBodyAlive();
    TestNewVectorHandleAtRetiredBodyAddress();
    TestFailedSourceHoldStopsCopy();
    TestDirectBodyTerminatedRejectsAccess();
    TestDirectBodyHoldsArenaAcrossTerminate();
    TestUserProfilePublicProfileRequest();
    TestUserProfileBoolAndSize();
    TestResidualAccessors();
    TestAuditedModelAccessors();
    TestEntryGetOnlineIdCopiesAllBytes();
    TestConstructorGuestPointers();
    TestAccessFaultsOnUnreadableHandle();
    return 0;
}
