#include "prx/libSceSaveData/include/Api.hpp"
#include "prx/libSceSaveData.native/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "SceTypes.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

static_assert(offsetof(SaveDataMount2, dir_name) == 8 && offsetof(SaveDataMount2, blocks) == 16 && offsetof(SaveDataMount2, mount_mode) == 24 && sizeof(SaveDataMount2) == 64, "SaveDataMount2 has the PS4 layout");

namespace {

constexpr int SaveDataErrorParameter = -2137063424;
constexpr int SaveDataErrorNotInitialized = -2137063423;
constexpr int SaveDataErrorNotFound = -2137063416;
constexpr int SaveDataErrorNotMounted = -2137063420;
constexpr int SaveDataErrorBusy = -2137063421;
constexpr int SaveDataErrorInternal = -2137063413;
constexpr int SaveDataErrorInvalidLoginUser = -2137063407;
constexpr int SaveDataErrorMountFull = -2137063412;
constexpr std::uint32_t MountReadWrite = 2;
constexpr std::uint32_t MountCreate = 4;
constexpr std::uint32_t MountCreate2 = 32;

int failures = 0;

void Check(bool condition, const std::string& what) {
    if (condition) return;
    std::fprintf(stderr, "savedata ps4 check failed: %s\n", what.c_str());
    ++failures;
}

void TestTransferringMountPs4() {
    SceSaveDataTitleId title{};
    std::strcpy(title.data, "CUSA00001");
    SceSaveDataDirName dir{};
    std::strcpy(dir.data, "kept");
    SaveDataTransferringMount mount{};
    mount.user_id = 1;
    mount.title_id = &title;
    mount.dir_name = &dir;
    SaveDataMountResult result{};
    std::memset(&result, 0xAA, sizeof(result));
    Check(sceSaveDataTransferringMountPs4(&mount, &result) == SaveDataErrorNotFound, "TransferringMountPs4 returns NOT_FOUND");
    Check(result.mount_point.data[0] == '\0', "TransferringMountPs4 reports no mount point");
    std::memset(&result, 0xAA, sizeof(result));
    Check(sceSaveDataTransferringMount(&mount, &result) == SaveDataErrorNotFound, "TransferringMount returns NOT_FOUND");
    Check(result.mount_point.data[0] == '\0', "TransferringMount reports no mount point");
    Check(sceSaveDataTransferringMount(nullptr, nullptr) == SaveDataErrorNotFound, "TransferringMount handles null arguments");
    Check(sceSaveDataTransferringMountPs4(nullptr, nullptr) == SaveDataErrorNotFound, "TransferringMountPs4 handles null arguments");
    errno = 71;
    Check(sceSaveDataTransferringMount(&mount, reinterpret_cast<SaveDataMountResult*>(0x10)) == SaveDataErrorParameter, "TransferringMount handles unmapped result pointer");
    Check(errno == 71, "TransferringMount preserves errno");
    errno = 71;
    Check(sceSaveDataTransferringMountPs4(&mount, reinterpret_cast<SaveDataMountResult*>(0x10)) == SaveDataErrorParameter, "TransferringMountPs4 handles unmapped result pointer");
    Check(errno == 71, "TransferringMountPs4 preserves errno");
}

void TestDirNameSearchPs4() {
    SceSaveDataDirName names[4]{};
    std::memset(names, 0x5A, sizeof(names));
    SaveDataDirNameSearchCond cond{};
    cond.user_id = 1;
    SaveDataDirNameSearchResult result{};
    result.hit_num = 7;
    result.set_num = 7;
    result.dir_names = names;
    result.dir_names_num = 4;

    Check(sceSaveDataInitialize3(nullptr) == 0, "SaveData initializes for the PS5 search");
    Check(sceSaveDataDirNameSearch(&cond, &result) == 0 && result.hit_num == 1 && result.set_num == 1, "the PS5 search finds the PS5 save");
    Check(sceSaveDataTerminate() == 0, "Terminate after the PS5 search");

    std::memset(names, 0x5A, sizeof(names));
    result.hit_num = 7;
    result.set_num = 7;
    Check(sceSaveDataDirNameSearchPs4(&cond, &result) == 0, "DirNameSearchPs4 succeeds");
    Check(result.hit_num == 0, "DirNameSearchPs4 writes zero hits");
    Check(result.set_num == 0, "DirNameSearchPs4 writes zero set entries");
    Check(static_cast<unsigned char>(names[0].data[0]) == 0x5A, "DirNameSearchPs4 leaves the name buffer untouched");

    Check(sceSaveDataDirNameSearchPs4(nullptr, &result) == SaveDataErrorParameter, "null cond returns PARAMETER in sceSaveDataDirNameSearchPs4");
    Check(sceSaveDataDirNameSearchPs4(&cond, nullptr) == SaveDataErrorParameter, "null result returns PARAMETER in sceSaveDataDirNameSearchPs4");
    errno = 71;
    Check(sceSaveDataDirNameSearchPs4(reinterpret_cast<const SaveDataDirNameSearchCond*>(0x10), &result) == SaveDataErrorParameter, "unmapped cond returns PARAMETER in sceSaveDataDirNameSearchPs4");
    Check(sceSaveDataDirNameSearchPs4(&cond, reinterpret_cast<SaveDataDirNameSearchResult*>(0x10)) == SaveDataErrorParameter, "unmapped result returns PARAMETER in sceSaveDataDirNameSearchPs4");
    Check(errno == 71, "sceSaveDataDirNameSearchPs4 preserves errno");
}

void TestMount2() {
    SceSaveDataDirName created{};
    std::strcpy(created.data, "mount2-new");
    SaveDataMount2 mount{};
    mount.user_id = 1;
    mount.dir_name = &created;
    mount.blocks = 96;
    mount.mount_mode = MountReadWrite | MountCreate2;
    SaveDataMountResult result{};
    Check(sceSaveDataMount2(&mount, &result) == SaveDataErrorNotInitialized, "Mount2 before initialization is NOT_INITIALIZED");
    Check(sceSaveDataInitialize3(nullptr) == 0, "SaveData initializes");
    Check(sceSaveDataMount2(&mount, &result) == 0, "Mount2 creates a missing save");
    Check(result.mount_status == 1u, "Mount2 reports the save as created");
    Check(result.mount_point.data[0] != '\0', "Mount2 reports a mount point");
    Check(std::filesystem::is_directory(std::filesystem::path("_sd") / "mount2-new"), "Mount2 creates the save directory");
    SaveDataMountResult busy{};
    Check(sceSaveDataMount2(&mount, &busy) == SaveDataErrorBusy, "Mount2 of a mounted save is BUSY");
    Check(sceSaveDataUmount2(0, &result.mount_point) == 0, "the Mount2 mount point unmounts");

    SceSaveDataDirName kept{};
    std::strcpy(kept.data, "kept");
    mount.dir_name = &kept;
    mount.mount_mode = MountReadWrite;
    Check(sceSaveDataMount2(&mount, &result) == 0, "Mount2 opens an existing save");
    Check(result.mount_status == 0u, "Mount2 reports the existing save as opened");
    Check(sceSaveDataUmount2(0, &result.mount_point) == 0, "the opened save unmounts");
    mount.blocks = 0;
    mount.mount_mode = MountReadWrite | MountCreate2;
    Check(sceSaveDataMount2(&mount, &result) == 0, "Mount2 CREATE2 with 0 blocks opens an existing save");
    Check(result.mount_status == 0u, "Mount2 CREATE2 reports the existing save as opened");
    Check(sceSaveDataUmount2(0, &result.mount_point) == 0, "the CREATE2 mount point unmounts");
    mount.blocks = 96;
    mount.mount_mode = MountReadWrite;

    SceSaveDataDirName absent{};
    std::strcpy(absent.data, "absent");
    mount.dir_name = &absent;
    Check(sceSaveDataMount2(&mount, &result) == SaveDataErrorNotFound, "Mount2 open of a missing save is NOT_FOUND");
    Check(sceSaveDataMount2(nullptr, &result) == SaveDataErrorParameter, "Mount2 with a null mount is PARAMETER");
    Check(sceSaveDataMount2(&mount, nullptr) == SaveDataErrorParameter, "Mount2 with a null result is PARAMETER");

    SceSaveDataDirName small{};
    std::strcpy(small.data, "mount2-small");
    mount.dir_name = &small;
    mount.mount_mode = 0;
    Check(sceSaveDataMount2(&mount, &result) == SaveDataErrorParameter, "Mount2 with mount mode 0 is PARAMETER");
    mount.blocks = 1;
    mount.mount_mode = MountReadWrite | MountCreate;
    Check(sceSaveDataMount2(&mount, &result) == SaveDataErrorParameter, "Mount2 creating a save of fewer than 96 blocks is PARAMETER");
    Check(!std::filesystem::exists(std::filesystem::path("_sd") / "mount2-small"), "a refused Mount2 creates no directory");

    mount.blocks = 96;
    for (const char* name : {"survey_test", "SURVEY_TEST"}) {
        SceSaveDataDirName underscored{};
        std::strcpy(underscored.data, name);
        mount.dir_name = &underscored;
        Check(sceSaveDataMount2(&mount, &result) == SaveDataErrorParameter, std::string("Mount2 of ") + name + " is PARAMETER");
        Check(!std::filesystem::exists(std::filesystem::path("_sd") / name), std::string("a refused Mount2 of ") + name + " creates no directory");
    }
    SceSaveDataDirName mixed{};
    std::strcpy(mixed.data, "surveyTestAuto0");
    mount.dir_name = &mixed;
    Check(sceSaveDataMount2(&mount, &result) == 0, "Mount2 creates a mixed-case save");
    Check(sceSaveDataUmount2(0, &result.mount_point) == 0, "the mixed-case save unmounts");
    for (const int user : {-1, 0}) {
        mount.user_id = user;
        Check(sceSaveDataMount2(&mount, &result) == SaveDataErrorInvalidLoginUser, "Mount2 of user " + std::to_string(user) + " is INVALID_LOGIN_USER");
    }
}

void TestSaveDataMemoryV1() {
    Check(sceSaveDataSetupSaveDataMemory(7, 0x1000, nullptr) == SaveDataErrorNotInitialized, "v1 SetupSaveDataMemory before v1 Initialize");
    Check(sceSaveDataGetSaveDataMemory(7, nullptr, 0, 0) == SaveDataErrorNotInitialized, "v1 GetSaveDataMemory before v1 Initialize");
    Check(sceSaveDataSetSaveDataMemory(7, nullptr, 0, 0) == SaveDataErrorNotInitialized, "v1 SetSaveDataMemory before v1 Initialize");
    Check(sceSaveDataGetSaveDataMemory2(reinterpret_cast<SaveDataMemoryGet2*>(0x10)) == SaveDataErrorNotInitialized, "unmapped get_param before Initialize returns NOT_INITIALIZED");
    Check(sceSaveDataInitialize(nullptr) == 0, "v1 Initialize");
    Check(sceSaveDataSetupSaveDataMemory(7, 0x1000, nullptr) == 0, "v1 SetupSaveDataMemory");
    Check(sceSaveDataGetSaveDataMemory2(reinterpret_cast<SaveDataMemoryGet2*>(0x10)) == SaveDataErrorParameter, "unmapped get_param returns PARAMETER");
    char written[16] = "settings-v1";
    Check(sceSaveDataSetSaveDataMemory(7, written, sizeof(written), 0x100) == 0, "v1 SetSaveDataMemory at an offset");
    char read[16] = {};
    Check(sceSaveDataGetSaveDataMemory(7, read, sizeof(read), 0x100) == 0, "v1 GetSaveDataMemory");
    Check(std::memcmp(read, written, sizeof(read)) == 0, "v1 GetSaveDataMemory returns the bytes v1 set");
    Check(sceSaveDataGetSaveDataMemory(7, read, sizeof(read), -1) == SaveDataErrorParameter, "v1 GetSaveDataMemory negative offset returns PARAMETER");
    Check(sceSaveDataSetSaveDataMemory(7, written, sizeof(written), -1) == SaveDataErrorParameter, "v1 SetSaveDataMemory negative offset returns PARAMETER");
    Check(sceSaveDataGetSaveDataMemory(7, read, sizeof(read), 0x1001) == SaveDataErrorParameter, "v1 GetSaveDataMemory offset beyond size returns PARAMETER");
    Check(sceSaveDataSetSaveDataMemory(7, written, sizeof(written), 0x1001) == SaveDataErrorParameter, "v1 SetSaveDataMemory offset beyond size returns PARAMETER");
    Check(sceSaveDataGetSaveDataMemory(7, nullptr, sizeof(read), 0x100) == SaveDataErrorParameter, "v1 GetSaveDataMemory null buffer returns PARAMETER");
    Check(sceSaveDataSetSaveDataMemory(7, nullptr, sizeof(written), 0x100) == SaveDataErrorParameter, "v1 SetSaveDataMemory null buffer returns PARAMETER");
    Check(sceSaveDataGetSaveDataMemory(7, nullptr, 0, 0x100) == 0, "v1 GetSaveDataMemory zero length is a no-op");
    Check(sceSaveDataSetSaveDataMemory(7, nullptr, 0, 0x100) == 0, "v1 SetSaveDataMemory zero length is a no-op");
    std::ifstream slot("_sd_mem/u7/slot0.bin", std::ios::binary);
    slot.seekg(0x100);
    char stored[16] = {};
    Check(static_cast<bool>(slot.read(stored, sizeof(stored))) && std::memcmp(stored, written, sizeof(stored)) == 0, "v1 SetSaveDataMemory stores into slot 0 of the user");
    Check(sceSaveDataTerminate() == 0, "Terminate after v1 Initialize");
}

void TestLegacySaveDataMemory() {
    constexpr std::array<char, 8> legacyBytes{'o', 'l', 'd', '\0', 's', 'a', 'v', 'e'};
    constexpr std::array<char, 8> currentBytes{'n', 'e', 'w', '\0', 's', 'a', 'v', 'e'};
    constexpr std::array<char, 16> grownBytes{'o', 'l', 'd', '\0', 's', 'a', 'v', 'e'};
    const auto writeFixture = [&](const std::filesystem::path& path, const std::array<char, 8>& bytes) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream file(path, std::ios::binary);
        file.write(bytes.data(), bytes.size());
        file.close();
        Check(static_cast<bool>(file), "write save-data fixture " + path.string());
    };
    const auto legacySlot0 = std::filesystem::path("_sd/sce_sdmemory/17/memory.dat");
    const auto legacySlot2 = std::filesystem::path("_sd/sce_sdmemory2/17/memory.dat");
    const auto legacySlot3 = std::filesystem::path("_sd/sce_sdmemory3/17/memory.dat");
    const auto legacyRetry = std::filesystem::path("_sd/sce_sdmemory/18/memory.dat");
    const auto blockedSlotDirectory = std::filesystem::path("_sd_mem/u18");
    writeFixture(legacySlot0, legacyBytes);
    writeFixture(legacySlot2, legacyBytes);
    writeFixture(legacySlot3, legacyBytes);
    writeFixture("_sd_mem/u17/slot3.bin", currentBytes);
    writeFixture(legacyRetry, legacyBytes);
    writeFixture(blockedSlotDirectory, currentBytes);

    Check(sceSaveDataInitialize(nullptr) == 0, "Initialize before legacy memory setup");
    SaveDataMemorySetup2 setup{};
    setup.user_id = 17;
    setup.memory_size = grownBytes.size();
    SaveDataMemorySetupResult result{};
    Check(sceSaveDataSetupSaveDataMemory2(&setup, &result) == 0, "setup legacy slot 0");
    Check(result.existed_memory_size == legacyBytes.size(), "legacy slot 0 reports its existing size");
    std::array<char, 16> read{};
    Check(sceSaveDataGetSaveDataMemory(17, read.data(), read.size(), 0) == 0 && read == grownBytes,
          "legacy slot 0 preserves bytes and zero-fills growth");

    SaveDataMemoryData data{};
    data.buf = read.data();
    SaveDataMemoryGet2 get{};
    get.user_id = 17;
    get.data = &data;
    setup.slot_id = 2;
    setup.memory_size = 4;
    result = {};
    Check(sceSaveDataSetupSaveDataMemory2(&setup, &result) == 0, "setup legacy slot 2");
    Check(result.existed_memory_size == legacyBytes.size(), "legacy slot 2 reports its existing size");
    get.slot_id = 2;
    data.buf_size = legacyBytes.size();
    read = {};
    Check(sceSaveDataGetSaveDataMemory2(&get) == 0 && read == grownBytes,
          "legacy slot 2 preserves bytes beyond a smaller setup size");

    setup.slot_id = 3;
    setup.memory_size = currentBytes.size();
    result = {};
    Check(sceSaveDataSetupSaveDataMemory2(&setup, &result) == 0 && result.existed_memory_size == currentBytes.size(),
          "setup slot 3 uses its current file");
    get.slot_id = 3;
    std::array<char, 8> current{};
    data.buf = current.data();
    Check(sceSaveDataGetSaveDataMemory2(&get) == 0 && current == currentBytes,
          "legacy memory does not replace existing current memory");

    setup.user_id = 18;
    setup.slot_id = 0;
    setup.memory_size = legacyBytes.size();
    result = {};
    Check(sceSaveDataSetupSaveDataMemory2(&setup, &result) == SaveDataErrorInternal,
          "legacy import reports a blocked destination");
    Check(std::filesystem::is_regular_file(blockedSlotDirectory), "legacy import does not replace the obstruction");
    std::filesystem::remove(blockedSlotDirectory);
    Check(sceSaveDataSetupSaveDataMemory2(&setup, &result) == 0 && result.existed_memory_size == legacyBytes.size(),
          "legacy import retry reports the original size");
    current = {};
    Check(sceSaveDataGetSaveDataMemory(18, current.data(), current.size(), 0) == 0 && current == legacyBytes,
          "legacy import retry recovers the original data");

    for (const auto& path : {legacySlot0, legacySlot2, legacySlot3, legacyRetry}) {
        std::array<char, 8> stored{};
        std::ifstream file(path, std::ios::binary);
        Check(static_cast<bool>(file.read(stored.data(), stored.size())) && stored == legacyBytes &&
                  file.peek() == std::char_traits<char>::eof(),
              "legacy fixture is left intact " + path.string());
    }
    Check(sceSaveDataTerminate() == 0, "Terminate after legacy memory setup");
}

void TestInitialize2() {
    using Initialize2 = int (APS5_VABI*)(const void*);
#ifdef _WIN32
    void* symbol = reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA("libSceSaveData.native.prx"), "sceSaveDataInitialize2"));
#else
    void* symbol = dlsym(RTLD_DEFAULT, "sceSaveDataInitialize2");
#endif
    if (!symbol) {
        std::fprintf(stderr, "sceSaveDataInitialize2 is not exported by libSceSaveData.native\n");
        std::abort();
    }
    const auto initialize2 = reinterpret_cast<Initialize2>(symbol);
    Check(sceSaveDataSetupSaveDataMemory(8, 0x1000, nullptr) == SaveDataErrorNotInitialized, "SetupSaveDataMemory before Initialize2");
    Check(initialize2(nullptr) == 0, "Initialize2");
    Check(sceSaveDataSetupSaveDataMemory(8, 0x1000, nullptr) == 0, "SetupSaveDataMemory after Initialize2");
    Check(sceSaveDataTerminate() == 0, "Terminate after Initialize2");
    Check(sceSaveDataSetupSaveDataMemory(8, 0x1000, nullptr) == SaveDataErrorNotInitialized, "SetupSaveDataMemory after the Initialize2 session ended");
}

void TestMountPs4() {
    Check(sceSaveDataInitialize(nullptr) == 0, "v1 Initialize before the PS4 mounts");
    SaveDataMountResult result{};
    Check(sceSaveDataMount(nullptr, &result) == SaveDataErrorParameter, "null mount is PARAMETER");
    SaveDataMountPs4 mount{};
    Check(sceSaveDataMount(&mount, &result) == SaveDataErrorParameter, "null dir_name is PARAMETER");
    Check(sceSaveDataUmount(nullptr) == SaveDataErrorParameter, "umount null point is PARAMETER");
    SceSaveDataDirName dir{};
    std::strcpy(dir.data, "kept");
    mount.dir_name = &dir;
    mount.mount_mode = MountReadWrite;
    Check(sceSaveDataMount(&mount, nullptr) == SaveDataErrorParameter, "null mount_result is PARAMETER");
    Check(sceSaveDataMount(&mount, &result) == 0, "mount existing save directory succeeds");
    Check(result.mount_point.data[0] != '\0', "mount writes mount point");
    Check(sceSaveDataUmount(&result.mount_point) == 0, "umount mounted point succeeds");
    Check(sceSaveDataUmount(&result.mount_point) == SaveDataErrorNotMounted, "umount unmounted point is NOT_MOUNTED");

    for (const char* invalid : {"", ".", "..", "a/b", "a\\b", "c:d"}) {
        SceSaveDataDirName badDir{};
        std::strcpy(badDir.data, invalid);
        SaveDataMountPs4 badMount{};
        badMount.dir_name = &badDir;
        badMount.mount_mode = MountReadWrite;
        Check(sceSaveDataMount(&badMount, &result) == SaveDataErrorParameter, std::string("sceSaveDataMount rejects ") + invalid);
    }
    std::array<SceSaveDataDirName, 17> ps4Names{};
    std::array<SaveDataMountResult, 16> ps4Mounted{};
    for (std::size_t i = 0; i < 16; ++i) {
        std::snprintf(ps4Names[i].data, sizeof(ps4Names[i].data), "ps4-cap-%zu", i);
        std::filesystem::create_directories(std::filesystem::path("_sd") / ps4Names[i].data);
        SaveDataMountPs4 capMount{};
        capMount.dir_name = &ps4Names[i];
        capMount.mount_mode = MountReadWrite;
        Check(sceSaveDataMount(&capMount, &ps4Mounted[i]) == 0, "sceSaveDataMount slot " + std::to_string(i));
    }
    std::strcpy(ps4Names.back().data, "ps4-cap-overflow");
    std::filesystem::create_directories(std::filesystem::path("_sd") / ps4Names.back().data);
    SaveDataMountPs4 overflowMount{};
    overflowMount.dir_name = &ps4Names.back();
    overflowMount.mount_mode = MountReadWrite;
    SaveDataMountResult overflowResult{};
    Check(sceSaveDataMount(&overflowMount, &overflowResult) == SaveDataErrorMountFull, "sceSaveDataMount beyond 16 slots is MOUNT_FULL");
    Check(sceSaveDataUmount(&ps4Mounted[4].mount_point) == 0, "sceSaveDataUmount slot 4 succeeds");
    SceSaveDataDirName reclaimedPs4{};
    std::strcpy(reclaimedPs4.data, "ps4-cap-reclaimed");
    std::filesystem::create_directories(std::filesystem::path("_sd") / reclaimedPs4.data);
    SaveDataMountPs4 reclaimedMount{};
    reclaimedMount.dir_name = &reclaimedPs4;
    reclaimedMount.mount_mode = MountReadWrite;
    SaveDataMountResult reclaimedResult{};
    Check(sceSaveDataMount(&reclaimedMount, &reclaimedResult) == 0, "sceSaveDataMount after slot release succeeds");
    Check(sceSaveDataMount(&overflowMount, &overflowResult) == SaveDataErrorMountFull, "sceSaveDataMount beyond capacity after refill is MOUNT_FULL");
    Check(sceSaveDataUmount(&reclaimedResult.mount_point) == 0, "sceSaveDataUmount reclaimed slot succeeds");
    for (std::size_t i = 0; i < ps4Mounted.size(); ++i) {
        if (i == 4) continue;
        Check(sceSaveDataUmount(&ps4Mounted[i].mount_point) == 0, "sceSaveDataUmount remaining slots succeed");
    }
    Check(sceSaveDataTerminate() == 0, "Terminate after the PS4 mounts");
}

}

int main() {
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-savedata-ps4-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(root / "_sd" / "kept");
    const auto previous = std::filesystem::current_path();
    std::filesystem::current_path(root);

    TestTransferringMountPs4();
    TestDirNameSearchPs4();
    TestSaveDataMemoryV1();
    TestLegacySaveDataMemory();
    TestInitialize2();
    TestMountPs4();
    TestMount2();

    std::filesystem::current_path(previous);
    std::error_code error;
    std::filesystem::remove_all(root, error);
    if (failures != 0) return 1;
    std::printf("savedata ps4 tests passed\n");
    return 0;
}
