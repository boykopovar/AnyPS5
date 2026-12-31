#include "prx/libSceSaveData/include/Api.hpp"
#include "prx/libSceSaveData.native/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "SceTypes.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string>

static constexpr int Parameter = static_cast<int>(0x809F0000);
static constexpr int NotMounted = static_cast<int>(0x809F0004);
static constexpr int NotFound = static_cast<int>(0x809F0008);
static constexpr int Internal = static_cast<int>(0x809F000B);
static constexpr std::uint32_t ReadOnly = 1;
static constexpr std::uint32_t ReadWrite = 2;
static constexpr std::uint32_t Create = 32;

static void Require(bool value, const std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "save icon requirement failed at %s:%u\n", location.file_name(), location.line());
    throw std::runtime_error("savedata icon requirement failed");
}

static SaveDataMountPoint Mount(const char* name, std::uint32_t mode = ReadWrite | Create) {
    SceSaveDataDirName directory{};
    Require(std::strlen(name) < sizeof(directory.data));
    std::memcpy(directory.data, name, std::strlen(name) + 1);
    SaveDataMount3 request{};
    request.dir_name = &directory;
    request.mount_mode = mode;
    SaveDataMountResult result{};
    Require(sceSaveDataMount3(&request, &result) == 0);
    return result.mount_point;
}

static void Unmount(const SaveDataMountPoint& point) {
    Require(sceSaveDataUmount2(0, &point) == 0);
}

static std::array<unsigned char, 97> Payload() {
    std::array<unsigned char, 97> bytes{};
    for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<unsigned char>(i * 43);
    return bytes;
}

static void Save(const SaveDataMountPoint& point, void* data, std::size_t capacity, std::size_t size) {
    SaveDataIcon icon{};
    icon.buf = data;
    icon.buf_size = capacity;
    icon.data_size = size;
    std::fill(std::begin(icon.reserved), std::end(icon.reserved), 0x5A);
    const auto before = icon;
    Require(sceSaveDataSaveIcon(&point, &icon) == 0);
    Require(std::memcmp(&icon, &before, sizeof(icon)) == 0);
}

static void Load(const SaveDataMountPoint& point, const unsigned char* expected, std::size_t size,
                 std::size_t capacity = 101) {
    std::array<unsigned char, 113> bytes{};
    bytes.fill(0xCD);
    Require(capacity <= bytes.size() - 8);
    SaveDataIcon icon{};
    icon.buf = bytes.data() + 4;
    icon.buf_size = capacity;
    icon.data_size = 0x123456;
    std::fill(std::begin(icon.reserved), std::end(icon.reserved), 0x5A);
    Require(sceSaveDataLoadIcon(&point, &icon) == 0);
    Require(icon.buf == bytes.data() + 4 && icon.buf_size == capacity && icon.data_size == size);
    Require(std::all_of(std::begin(icon.reserved), std::end(icon.reserved), [](auto byte) { return byte == 0x5A; }));
    const auto copied = std::min(capacity, size);
    Require(std::equal(expected, expected + copied, bytes.begin() + 4));
    Require(std::all_of(bytes.begin(), bytes.begin() + 4, [](auto byte) { return byte == 0xCD; }));
    Require(std::all_of(bytes.begin() + 4 + copied, bytes.end(), [](auto byte) { return byte == 0xCD; }));
}

static void CheckRoundTrip() {
    auto payload = Payload();
    const auto first = Mount("first");
    Save(first, payload.data(), payload.size(), payload.size() - 3);
    const auto iconPath = std::filesystem::path("_sd") / "first" / "sce_sys" / "icon0.png";
    Require(std::filesystem::is_regular_file(iconPath));
    Require(std::filesystem::file_size(iconPath) == payload.size() - 3);
    Load(first, payload.data(), payload.size() - 3);
    const auto directory = std::filesystem::current_path();
    Require(std::filesystem::create_directory("changed-cwd"));
    std::filesystem::current_path(directory / "changed-cwd");
    Load(first, payload.data(), payload.size() - 3);
    std::filesystem::current_path(directory);
    const auto second = Mount("second");
    auto other = payload;
    std::reverse(other.begin(), other.end());
    Save(second, other.data(), other.size(), other.size());
    Load(first, payload.data(), payload.size() - 3);
    Load(second, other.data(), other.size());
    Require(std::filesystem::create_directory("app0"));
    {
        std::ofstream source("app0/source-icon.png", std::ios::binary);
        Require(static_cast<bool>(source.write(reinterpret_cast<const char*>(other.data()), other.size())));
    }
    Require(sceSaveDataSaveIconByPath(&first, "/app0/source-icon.png") == 0);
    Load(first, other.data(), other.size());
    Require(sceSaveDataSaveIconByPath(&first, "/app0/missing.png") == NotFound);
    Load(first, other.data(), other.size());
    Unmount(first);
    const auto remounted = Mount("first", ReadWrite);
    Load(remounted, other.data(), other.size());
    Unmount(remounted);
    Unmount(second);
}

static void CheckBounds() {
    auto payload = Payload();
    const auto point = Mount("bounds");
    Save(point, payload.data(), payload.size(), payload.size());
    Load(point, payload.data(), payload.size(), 13);
    Load(point, payload.data(), payload.size(), 0);
    Save(point, payload.data(), 7, payload.size());
    Load(point, payload.data(), 7);
    Save(point, payload.data(), payload.size(), 0);
    Load(point, payload.data(), 0);
    Save(point, payload.data(), 0, payload.size());
    Load(point, payload.data(), 0);
    Unmount(point);
}

static void WriteTitleMetadata() {
    const auto paramJson = ResolvePath_nid_no_patch("/app0/sce_sys/param.json");
    std::filesystem::create_directories(paramJson.parent_path());
    std::ofstream stream(paramJson, std::ios::binary | std::ios::trunc);
    stream << "{\"titleId\":\"PPSA00000\",\"localizedParameters\":{\"en-US\":{\"titleName\":\"Example\"}}}";
    Require(static_cast<bool>(stream));
}

static void CheckBackupIcon() {
    WriteTitleMetadata();
    SceSaveDataDirName directory{};
    std::memcpy(directory.data, "backup", sizeof("backup"));
    const auto backUp = [](const SaveDataMountPoint& point) {
        Require(sceSaveDataUmountWithBackup(&point) == 0);
        SaveDataEvent event{};
        Require(sceSaveDataGetEventResult(nullptr, &event) == 0);
        Require(event.error_code == 0);
    };
    auto point = Mount(directory.data);
    backUp(point);

    std::array<unsigned char, 15> bytes{};
    bytes.fill(0xCD);
    SaveDataIcon icon{};
    icon.buf = bytes.data() + 1;
    icon.buf_size = bytes.size() - 2;
    icon.data_size = 0x123456;
    const auto untouched = icon;
    SaveDataCheckBackupData request{};
    request.dir_name = &directory;
    request.icon = &icon;
    Require(sceSaveDataCheckBackupData(&request) == 0);
    Require(std::memcmp(&icon, &untouched, sizeof(icon)) == 0);
    Require(std::all_of(bytes.begin(), bytes.end(), [](auto byte) { return byte == 0xCD; }));

    auto payload = Payload();
    point = Mount(directory.data, ReadWrite);
    Save(point, payload.data(), payload.size(), payload.size());
    backUp(point);
    point = Mount(directory.data, ReadWrite);
    auto changed = payload;
    std::reverse(changed.begin(), changed.end());
    Save(point, changed.data(), changed.size(), changed.size());
    Unmount(point);

    Require(sceSaveDataCheckBackupData(&request) == 0);
    Require(icon.buf == untouched.buf && icon.buf_size == untouched.buf_size && icon.data_size == payload.size());
    Require(std::equal(bytes.begin() + 1, bytes.end() - 1, payload.begin()));
    Require(bytes.front() == 0xCD && bytes.back() == 0xCD);
}

static void CheckReadOnly() {
    auto payload = Payload();
    auto point = Mount("readonly");
    Save(point, payload.data(), payload.size(), payload.size());
    Require(sceSaveDataSetParam(&point, 1, "original", sizeof("original")) == 0);
    Unmount(point);
    point = Mount("readonly", ReadOnly);
    Load(point, payload.data(), payload.size());
    Require(std::filesystem::create_directory("app0"));
    std::ofstream("app0/replacement.png", std::ios::binary) << "replacement";
    SaveDataIcon icon{};
    icon.buf = payload.data();
    icon.buf_size = payload.size();
    icon.data_size = 7;
    constexpr int BadMounted = static_cast<int>(0x809F000D);
    const int buffer = sceSaveDataSaveIcon(&point, &icon);
    const int path = sceSaveDataSaveIconByPath(&point, "/app0/replacement.png");
    const int metadata = sceSaveDataSetParam(&point, 1, "changed", sizeof("changed"));
    Require(buffer == BadMounted && path == BadMounted && metadata == BadMounted);
    Load(point, payload.data(), payload.size());
    Require(sceSaveDataPrepare(&point, nullptr) == 0);
    Require(sceSaveDataSaveIcon(&point, &icon) == 0);
    Load(point, payload.data(), 7);
    Require(sceSaveDataSaveIconByPath(&point, "/app0/replacement.png") == 0);
    Require(sceSaveDataSetParam(&point, 1, "staged", sizeof("staged")) == 0);
    Require(sceSaveDataUmount2(2, &point) == 0);
    point = Mount("readonly", ReadWrite);
    Load(point, payload.data(), payload.size());
    SaveDataParam saved{};
    Require(sceSaveDataGetParam(&point, 0, &saved, sizeof(saved), nullptr) == 0);
    Require(std::strcmp(saved.title, "original") == 0);
    Save(point, payload.data(), payload.size(), 7);
    Load(point, payload.data(), 7);
    Unmount(point);
}

static void CheckPreparedCreate2() {
    WriteTitleMetadata();
    const int resource = sceSaveDataCreateTransactionResource(0);
    Require(resource > 0);
    SceSaveDataDirName directory{};
    std::memcpy(directory.data, "prepared", sizeof("prepared"));
    SaveDataMount3 request{};
    request.dir_name = &directory;
    request.blocks = 48;
    request.mount_mode = ReadOnly | 0x10 | Create;
    request.resource = resource;
    auto payload = Payload();
    for (unsigned round = 0; round != 2; ++round) {
        SaveDataMountResult result{};
        Require(sceSaveDataMount3(&request, &result) == 0);
        Require(result.mount_status == (round == 0 ? 1u : 0u));
        SaveDataPrepareParam prepare{};
        prepare.resource = resource;
        Require(sceSaveDataPrepare(&result.mount_point, &prepare) == 0);
        SaveDataParam param{};
        std::memcpy(param.title, "prepared save", sizeof("prepared save"));
        Require(sceSaveDataSetParam(&result.mount_point, 0, &param, sizeof(param)) == 0);
        const auto size = payload.size() - round;
        Save(result.mount_point, payload.data(), payload.size(), size);
        Load(result.mount_point, payload.data(), size);
        SaveDataCommitParam commit{};
        commit.resource = resource;
        Require(sceSaveDataCommit(&commit) == 0);
        Require(sceSaveDataUmount2(0x10001, &result.mount_point) == 0);
        const auto reopened = Mount("prepared", ReadOnly);
        Load(reopened, payload.data(), size);
        Unmount(reopened);
        std::reverse(payload.begin(), payload.end());
    }
    Require(sceSaveDataDeleteTransactionResource(resource) == 0);
}

static void CheckArguments() {
    auto payload = Payload();
    const auto point = Mount("arguments");
    SaveDataIcon icon{};
    icon.buf = payload.data();
    icon.buf_size = payload.size();
    icon.data_size = 0x123456;
    Require(sceSaveDataLoadIcon(nullptr, &icon) == Parameter);
    Require(sceSaveDataSaveIcon(nullptr, &icon) == Parameter);
    Require(sceSaveDataLoadIcon(&point, nullptr) == Parameter);
    Require(sceSaveDataSaveIcon(&point, nullptr) == Parameter);
    Require(sceSaveDataLoadIcon(&point, reinterpret_cast<SaveDataIcon*>(0x10)) == Parameter);
    Require(sceSaveDataSaveIcon(&point, reinterpret_cast<const SaveDataIcon*>(0x10)) == Parameter);
    {
        SaveDataMountPoint unmounted{};
        std::memcpy(unmounted.data, "/absent0", sizeof("/absent0"));
        Require(sceSaveDataLoadIcon(&unmounted, reinterpret_cast<SaveDataIcon*>(0x10)) == Parameter);
        Require(sceSaveDataSaveIcon(&unmounted, reinterpret_cast<const SaveDataIcon*>(0x10)) == Parameter);
        const auto target = Mount("unmapped");
        auto payload = Payload();
        Save(target, payload.data(), payload.size(), 16);
        SaveDataIcon badBuf{};
        badBuf.buf = reinterpret_cast<void*>(0x10);
        badBuf.buf_size = 16;
        badBuf.data_size = 0x123456;
        Require(sceSaveDataLoadIcon(&target, &badBuf) == Parameter);
        Require(badBuf.data_size == 0x123456);
        badBuf.data_size = 16;
        Require(sceSaveDataSaveIcon(&target, &badBuf) == Parameter);
        badBuf.buf_size = std::numeric_limits<std::size_t>::max();
        badBuf.data_size = std::numeric_limits<std::size_t>::max();
        Require(sceSaveDataSaveIcon(&target, &badBuf) == Parameter);
        Load(target, payload.data(), 16);
        static unsigned char sentinelBuf[16]{};
        std::fill(std::begin(sentinelBuf), std::end(sentinelBuf), static_cast<unsigned char>(0xA5));
        static const SaveDataIcon readOnlyIcon{sentinelBuf, sizeof(sentinelBuf), 7, {}};
        Require(sceSaveDataLoadIcon(&target, const_cast<SaveDataIcon*>(&readOnlyIcon)) == Parameter);
        Require(std::all_of(std::begin(sentinelBuf), std::end(sentinelBuf),
            [](unsigned char byte) { return byte == 0xA5; }));
        Unmount(target);
    }
    SaveDataIcon empty{};
    empty.data_size = 0x123456;
    Require(sceSaveDataLoadIcon(&point, &empty) == Parameter);
    Require(sceSaveDataSaveIcon(&point, &empty) == Parameter);
    Require(empty.data_size == 0x123456);
    SaveDataMountPoint unterminated{};
    std::memset(unterminated.data, 'X', sizeof(unterminated.data));
    Require(sceSaveDataLoadIcon(&unterminated, &icon) == Parameter);
    Require(sceSaveDataSaveIcon(&unterminated, &icon) == Parameter);
    Require(sceSaveDataSaveIconByPath(nullptr, nullptr) == Parameter);
    Require(sceSaveDataSaveIconByPath(&unterminated, nullptr) == Parameter);
    Require(sceSaveDataSaveIconByPath(&point, nullptr) == Parameter);
    Require(sceSaveDataSaveIconByPath(&point, "icon.png") == NotFound);
    Require(sceSaveDataLoadIcon(&point, &icon) == NotFound);
    Require(icon.data_size == 0x123456);
    SaveDataMountPoint absent{};
    std::memcpy(absent.data, "absent", sizeof("absent"));
    Require(sceSaveDataLoadIcon(&absent, &icon) == NotMounted);
    Require(sceSaveDataSaveIcon(&absent, &icon) == NotMounted);
    Unmount(point);
    Require(sceSaveDataLoadIcon(&point, &icon) == NotMounted);
    Require(sceSaveDataSaveIcon(&point, &icon) == NotMounted);
}

static void CheckIoFailure() {
    auto payload = Payload();
    const auto point = Mount("failure");
    const auto iconPath = std::filesystem::path("_sd") / "failure" / "sce_sys" / "icon0.png";
    Require(std::filesystem::create_directories(iconPath));
    SaveDataIcon icon{};
    icon.buf = payload.data();
    icon.buf_size = payload.size();
    icon.data_size = 19;
    Require(sceSaveDataSaveIcon(&point, &icon) == Internal);
    Require(sceSaveDataLoadIcon(&point, &icon) == Internal);
    Require(icon.data_size == 19);
    Require(std::filesystem::is_directory(iconPath));
    Require(std::distance(std::filesystem::directory_iterator(iconPath.parent_path()), std::filesystem::directory_iterator{}) == 1);
    Unmount(point);
}

int main(int argc, char** argv) {
    Require(argc == 2);
    const auto previous = std::filesystem::current_path();
    const auto parent = std::filesystem::temp_directory_path();
    std::filesystem::path root;
    for (unsigned attempt = 0; attempt != 16; ++attempt) {
        const auto candidate = parent / ("anyps5-savedata-icon-" + std::to_string(std::random_device{}()));
        if (std::filesystem::create_directory(candidate)) { root = candidate; break; }
    }
    Require(!root.empty());
    const std::string operation(argv[1]);
    int status = 0;
    try {
        std::filesystem::current_path(root);
        Require(sceSaveDataInitialize3(nullptr) == 0);
        if (operation == "roundtrip") CheckRoundTrip();
        else if (operation == "bounds") CheckBounds();
        else if (operation == "backup") CheckBackupIcon();
        else if (operation == "readonly") CheckReadOnly();
        else if (operation == "prepared_create2") CheckPreparedCreate2();
        else if (operation == "arguments") CheckArguments();
        else { Require(operation == "io"); CheckIoFailure(); }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        status = 1;
    }
    std::filesystem::current_path(previous);
    Require(std::filesystem::weakly_canonical(root).parent_path() == std::filesystem::weakly_canonical(parent));
    std::error_code error;
    std::filesystem::remove_all(root, error);
    Require(!error);
    if (status == 0) std::printf("savedata icon %s passed\n", argv[1]);
    return status;
}
