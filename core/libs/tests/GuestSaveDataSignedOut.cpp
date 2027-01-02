#include "prx/libSceSaveData/include/Api.hpp"
#include "prx/libSceSaveData.native/include/Api.hpp"
#include "SceTypes.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdlib>

namespace {

constexpr int SaveDataOk = 0;
constexpr int SaveDataErrorNotInitialized = -2137063423;
constexpr int SaveDataErrorNotSignedIn = -2137030654;
constexpr std::uint32_t MountedCanary = 0xdeadbeefu;
constexpr float ProgressCanary = 0.5f;

void Require(bool condition) {
    if (!condition) {
        std::abort();
    }
}

void CheckSignedOutQueries() {
    errno = 71;
    Require(sceSaveDataCheckPremiumMember() == SaveDataErrorNotSignedIn);
    Require(errno == 71);
    Require(sceSaveDataCheckSyncStatus() == SaveDataErrorNotSignedIn);
    Require(errno == 71);
    Require(sceSaveDataGetAutoSyncInfo() == SaveDataErrorNotSignedIn);
    Require(errno == 71);
}

void CheckNotInitializedState() {
    std::uint32_t mounted = MountedCanary;
    Require(sceSaveDataIsMounted(0, &mounted) == SaveDataErrorNotInitialized);
    Require(mounted == MountedCanary);
    float progress = ProgressCanary;
    Require(sceSaveDataGetProgress(&progress) == SaveDataErrorNotInitialized);
    Require(progress == ProgressCanary);
}

void CheckInitializedState() {
    std::uint32_t mounted = MountedCanary;
    Require(sceSaveDataIsMounted(0, &mounted) == SaveDataOk);
    Require(mounted == 0);
    float progress = ProgressCanary;
    Require(sceSaveDataGetProgress(&progress) == SaveDataOk);
    Require(progress == 0.0f);
}

} // namespace

int main() {
    CheckNotInitializedState();
    CheckSignedOutQueries();
    CheckNotInitializedState();
    Require(sceSaveDataInitialize3(nullptr) == SaveDataOk);
    CheckInitializedState();
    CheckSignedOutQueries();
    CheckInitializedState();
    Require(sceSaveDataTerminate() == SaveDataOk);
    CheckSignedOutQueries();
    CheckNotInitializedState();
    Require(sceSaveDataTerminate() == SaveDataErrorNotInitialized);
    return 0;
}
