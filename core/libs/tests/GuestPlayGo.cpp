#include "prx/libScePlayGo/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "tests/AppArchiveFixture.hpp"
#include "tests/CommandLineArgument.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <source_location>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

static void ClobberErrno(std::uintptr_t, std::size_t) {
    errno = 99;
}

static void Require(bool value, const std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "requirement failed at line %u\n", location.line());
    std::abort();
}

template <typename Operation>
static void RequireMissingChunkMetadata(Operation&& operation) {
    bool threw = false;
    try {
        operation();
    } catch (const std::runtime_error& error) {
        const std::string_view message(error.what());
        threw = message.find("playgo-chunk.dat") != std::string_view::npos &&
            message.find("playgo-scenario.json") != std::string_view::npos &&
            message.find("chunk ID") != std::string_view::npos &&
            message.find("APS5_PLAYGO_UNLISTED_CHUNKS") != std::string_view::npos;
    }
    Require(threw);
}

static int CheckPackageChunkTable(const std::filesystem::path& root) {
    constexpr int badChunkId = static_cast<int>(0x80B2000C);
    std::filesystem::current_path(root);
    PlayGoInitParams init{};
    int handle = 0;
    Require(scePlayGoInitialize(&init) == 0);
    Require(scePlayGoOpen(&handle, nullptr) == 0);
    const std::uint16_t known[3] = {0, 1, 2};
    std::int8_t loci[3] = {0, 0, 0};
    Require(scePlayGoGetLocus(handle, known, 3, loci) == 0 && loci[0] == 3 && loci[1] == 3 && loci[2] == 3);
    const std::uint16_t outside[2] = {1, 3};
    Require(scePlayGoGetLocus(handle, outside, 2, loci) == badChunkId);
    std::uint32_t chunkCount = 0;
    Require(scePlayGoGetChunkId(handle, nullptr, 0, &chunkCount) == 0 && chunkCount == 3);
    std::uint32_t installCount = 0;
    Require(scePlayGoGetInstallChunkId(handle, nullptr, 0, &installCount) == 0 && installCount == 3);
    PlayGoProgress progress{};
    Require(scePlayGoGetProgress(handle, known, 3, &progress) == 0 && progress.progress_size == 1 && progress.total_size == 1);
    Require(scePlayGoGetProgress(handle, outside, 2, &progress) == badChunkId);
    Require(scePlayGoGetProgress(handle, known, 0, &progress) == static_cast<int>(0x80B2000B));
    Require(scePlayGoGetProgress(handle, nullptr, 3, &progress) == static_cast<int>(0x80B2000A));
    Require(scePlayGoGetProgress(handle, known, 3, nullptr) == static_cast<int>(0x80B2000A));
    Require(scePlayGoGetProgress(-1, known, 3, &progress) == static_cast<int>(0x80B20009));
    Require(scePlayGoClose(handle) == 0);
    return 0;
}

static int CheckScenarioWithoutChunkTable(const std::filesystem::path& root) {
    std::filesystem::current_path(root);
    PlayGoInitParams init{};
    int handle = 0;
    Require(scePlayGoInitialize(&init) == 0);
    Require(scePlayGoOpen(&handle, nullptr) == 0);
    const std::uint16_t listedIds[3] = {1, 10, 999};
    std::int8_t loci[3] = {0, 0, 0};
    Require(scePlayGoGetLocus(handle, listedIds, 3, loci) == 0 && loci[0] == 3 && loci[1] == 3 && loci[2] == 3);
    const PlayGoToDo todo[2] = {{0, 3, 0}, {999, 3, 0}};
    Require(scePlayGoSetToDoList(handle, todo, 2) == 0);
    for (const std::uint16_t unlisted : {std::uint16_t{1000}, std::uint16_t{0xFFFF}}) {
        std::int8_t locus = 0;
        RequireMissingChunkMetadata([&] { scePlayGoGetLocus(handle, &unlisted, 1, &locus); });
    }
    std::uint32_t chunkCount = 0;
    Require(scePlayGoGetChunkId(handle, nullptr, 0, &chunkCount) == 0 && chunkCount == 1000);
    std::vector<std::uint16_t> ids(chunkCount + 1, 0xFFFF);
    Require(scePlayGoGetChunkId(handle, ids.data(), chunkCount, &chunkCount) == 0 && chunkCount == 1000);
    for (std::uint32_t index = 0; index < chunkCount; ++index) Require(ids[index] == index);
    Require(ids.back() == 0xFFFF);
    std::vector<std::int8_t> listedLoci(chunkCount, 0);
    Require(scePlayGoGetLocus(handle, ids.data(), chunkCount, listedLoci.data()) == 0);
    for (const auto locus : listedLoci) Require(locus == 3);
    std::uint16_t firstTwo[2] = {0xFFFF, 0xFFFF};
    Require(scePlayGoGetChunkId(handle, firstTwo, 2, &chunkCount) == 0 && chunkCount == 2 && firstTwo[0] == 0 && firstTwo[1] == 1);
    Require(scePlayGoClose(handle) == 0);
    return 0;
}

static int CheckNoPlayGoFile(const std::filesystem::path& root) {
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
    std::filesystem::current_path(root);
    constexpr int badHandle = static_cast<int>(0x80B20009);
    constexpr int badPointer = static_cast<int>(0x80B2000A);
    constexpr int badSize = static_cast<int>(0x80B2000B);
    constexpr int badLocus = static_cast<int>(0x80B20010);
    constexpr int invalidArgument = static_cast<int>(0x80B20004);
    constexpr int notInitialized = static_cast<int>(0x80B20005);
    constexpr int badSpeed = static_cast<int>(0x80B2000D);
    constexpr int notPermitted = static_cast<int>(0x80B2000F);
    constexpr int badOptionalType = static_cast<int>(0x80B20024);
    constexpr int badScenarioConfiguration = static_cast<int>(0x80B20026);
    constexpr int badChunkId = static_cast<int>(0x80B2000C);

    PlayGoInitParams init{};
    int handle = 0;
    Require(scePlayGoSetInstallSpeed2(0, 2) == notInitialized);
    Require(scePlayGoInitialize(nullptr) == badPointer);
    Require(scePlayGoSetInstallSpeed2(0, 2) == notInitialized);
    Require(scePlayGoInitialize(&init) == 0);
    Require(scePlayGoOpen(nullptr, nullptr) == badPointer);
    errno = 71;
    Require(scePlayGoOpen(reinterpret_cast<int*>(0x10), nullptr) == badPointer);
    Require(errno == 71);
    errno = 71;
    Require(scePlayGoOpen(&handle, nullptr) == 0);
    Require(errno == 71);

    std::uint64_t mask = 0;
    Require(scePlayGoGetLanguageMask(handle + 1, &mask) == badHandle);
    Require(scePlayGoGetLanguageMask(handle, nullptr) == badPointer);
    errno = 71;
    Require(scePlayGoGetLanguageMask(handle, reinterpret_cast<std::uint64_t*>(0x10)) == badPointer);
    Require(errno == 71);
    errno = 71;
    Require(scePlayGoGetLanguageMask(handle, &mask) == 0 && mask == ~0ull);
    Require(errno == 71);
    Require(scePlayGoSetLanguageMask(handle + 1, 0x5) == badHandle);
    Require(scePlayGoGetLanguageMask(handle, &mask) == 0 && mask == ~0ull);
    Require(scePlayGoSetLanguageMask(handle, 0x5) == 0);
    Require(scePlayGoGetLanguageMask(handle, &mask) == 0 && mask == 0x5);
    Require(scePlayGoSetLanguageMask(handle, ~0ull) == 0);
    Require(scePlayGoGetLanguageMask(handle, &mask) == 0 && mask == ~0ull);

    std::uint32_t requiredDisc = 0;
    for (const auto getOptionalChunk : {scePlayGoGetSupportedOptionalChunk, scePlayGoGetOptionalChunk}) {
        PlayGoOptionalChunk option{};
        Require(getOptionalChunk(handle + 1, 0, &option) == badHandle);
        Require(getOptionalChunk(handle, 0, nullptr) == badPointer);
        for (const std::uint32_t type : {0u, 1u, 2u}) {
            errno = 71;
            Require(getOptionalChunk(handle, type, reinterpret_cast<PlayGoOptionalChunk*>(0x10)) == badPointer);
            Require(errno == 71);
        }
        errno = 71;
        Require(getOptionalChunk(handle, 0, &option) == 0 && option.bitmask == ~0ull);
        Require(errno == 71);
        Require(getOptionalChunk(handle, 1, &option) == 0 && option.bitmask == 0x1F);
        Require(getOptionalChunk(handle, 2, &option) == 0 && option.bitmask == ~0ull);
        for (const std::uint32_t type : {0u, 1u, 2u}) {
            Require(getOptionalChunk(handle, type, &option) == 0);
            Require(scePlayGoRequestOptionalChunk(handle, type, &option) == 0);
            errno = 71;
            Require(scePlayGoGetRequiredDisc(handle, type, &option, &requiredDisc) == 0);
            Require(errno == 71);
        }
        Require(getOptionalChunk(handle, 3, &option) == static_cast<int>(0x80B20024));
        Require(getOptionalChunk(handle, 0xFFFFFFFF, &option) == static_cast<int>(0x80B20024));
        Require(getOptionalChunk(handle, 3, nullptr) == badPointer);
    }

    PlayGoToDo todo[2] = {{0, 3, 0}, {0, 0, 0}};
    Require(scePlayGoSetToDoList(handle + 1, todo, 2) == badHandle);
    Require(scePlayGoSetToDoList(handle, nullptr, 2) == badPointer);
    errno = 71;
    Require(scePlayGoSetToDoList(handle, reinterpret_cast<const PlayGoToDo*>(0x10), 2) == badPointer);
    Require(errno == 71);
    Require(scePlayGoSetToDoList(handle, todo, 0) == badSize);
    Require(scePlayGoSetToDoList(handle, todo, 2) == 0);
    todo[1].locus = 1;
    Require(scePlayGoSetToDoList(handle, todo, 2) == badLocus);
    todo[1] = {1, 3, 0};
    Require(scePlayGoSetToDoList(handle, todo, 2) == 0);
    todo[1] = {999, 3, 0};
    Require(scePlayGoSetToDoList(handle, todo, 2) == 0);
    todo[1] = {1000, 3, 0};
    Require(scePlayGoSetToDoList(handle, todo, 2) == badChunkId);
    todo[1] = {0xFFFF, 3, 0};
    Require(scePlayGoSetToDoList(handle, todo, 2) == badChunkId);

    std::uint32_t entries = 1;
    errno = 71;
    Require(scePlayGoGetToDoList(handle, todo, 2, &entries) == 0 && entries == 0);
    Require(errno == 71);
    errno = 71;
    Require(scePlayGoGetToDoList(handle, todo, 2, reinterpret_cast<std::uint32_t*>(0x10)) == badPointer);
    Require(errno == 71);
    const std::uint16_t chunk = 0;
    std::int8_t locus = 0;
    Require(scePlayGoGetLocus(handle, &chunk, 0, &locus) == badSize);
    Require(scePlayGoGetLocus(handle, &chunk, 1001, &locus) == badSize);
    std::uint32_t invalidListCount = 42;
    std::uint16_t invalidListOutput = 0;
    Require(scePlayGoGetChunkId(handle, &invalidListOutput, 0, &invalidListCount) == badSize);
    Require(scePlayGoGetChunkId(handle, &invalidListOutput, 1001, &invalidListCount) == badSize);
    Require(invalidListCount == 42);
    errno = 71;
    Require(scePlayGoGetLocus(handle, &chunk, 1, &locus) == 0 && locus == 3);
    Require(errno == 71);
    errno = 71;
    Require(scePlayGoGetLocus(handle, &chunk, 1, reinterpret_cast<std::int8_t*>(0x10)) == badPointer);
    Require(errno == 71);
    errno = 71;
    Require(scePlayGoGetLocus(handle, reinterpret_cast<const std::uint16_t*>(0x10), 1, &locus) == badPointer);
    Require(errno == 71);
    const std::uint16_t undeclared[2] = {1, 10};
    std::int8_t loci[2] = {0, 0};
    Require(scePlayGoGetLocus(handle, undeclared, 2, loci) == 0 && loci[0] == 3 && loci[1] == 3);
    for (std::uint16_t id = 0; id < 1000; ++id) {
        std::int8_t each = 0;
        Require(scePlayGoGetLocus(handle, &id, 1, &each) == 0 && each == 3);
    }
    for (const std::uint16_t beyond : {std::uint16_t{1000}, std::uint16_t{0xFFFF}}) {
        std::int8_t each = 0;
        Require(scePlayGoGetLocus(handle, &beyond, 1, &each) == badChunkId);
    }
    const std::uint16_t lastAndBeyond[2] = {999, 1000};
    Require(scePlayGoGetLocus(handle, lastAndBeyond, 2, loci) == badChunkId);
    const std::uint16_t onlyDeclared[2] = {0, 0};
    Require(scePlayGoGetLocus(handle, onlyDeclared, 2, loci) == 0 && loci[0] == 3 && loci[1] == 3);
    std::uint32_t chunkCount = 0;
    errno = 71;
    Require(scePlayGoGetChunkId(handle, nullptr, 0, &chunkCount) == 0 && chunkCount == 1000);
    Require(errno == 71);
    std::vector<std::uint16_t> installed(chunkCount, 0xFFFF);
    Require(scePlayGoGetInstallChunkId(handle, installed.data(), chunkCount, &chunkCount) == 0 && chunkCount == installed.size());
    for (std::size_t index = 0; index < installed.size(); ++index) Require(installed[index] == index);
    errno = 71;
    Require(scePlayGoGetChunkId(handle, nullptr, 0, reinterpret_cast<std::uint32_t*>(0x10)) == badPointer);
    Require(errno == 71);
    errno = 71;
    Require(scePlayGoGetInstallChunkId(handle, nullptr, 0, reinterpret_cast<std::uint32_t*>(0x10)) == badPointer);
    Require(errno == 71);
    std::uint32_t unwritableListCount = 42;
    errno = 71;
    Require(scePlayGoGetChunkId(handle, reinterpret_cast<std::uint16_t*>(0x10), 1, &unwritableListCount) == badPointer && unwritableListCount == 42);
    Require(errno == 71);
    PlayGoProgress progress{};
    Require(scePlayGoGetProgress(handle + 1, &chunk, 1, &progress) == badHandle);
    Require(scePlayGoGetProgress(handle, &chunk, 1, nullptr) == badPointer);
    errno = 71;
    Require(scePlayGoGetProgress(handle, &chunk, 1, reinterpret_cast<PlayGoProgress*>(0x10)) == badPointer);
    Require(errno == 71);
    Require(scePlayGoGetProgress(handle, nullptr, 1, &progress) == badPointer);
    errno = 71;
    Require(scePlayGoGetProgress(handle, reinterpret_cast<const std::uint16_t*>(0x10), 1, &progress) == badPointer);
    Require(errno == 71);
    Require(scePlayGoGetProgress(handle, &chunk, 0, &progress) == badSize);
    errno = 71;
    Require(scePlayGoGetProgress(handle, &chunk, 1, &progress) == 0 && progress.progress_size == 1 && progress.total_size == 1);
    Require(errno == 71);
    Require(scePlayGoSetInstallSpeed(handle + 1, 2) == badHandle);
    Require(scePlayGoSetInstallSpeed(handle, 2) == 0);
    std::int32_t speed = 0;
    Require(scePlayGoGetInstallSpeed(handle + 1, &speed) == badHandle);
    Require(scePlayGoGetInstallSpeed(handle, nullptr) == badPointer);
    errno = 71;
    Require(scePlayGoGetInstallSpeed(handle, reinterpret_cast<std::int32_t*>(0x10)) == badPointer);
    Require(errno == 71);
    errno = 71;
    Require(scePlayGoGetInstallSpeed(handle, &speed) == 0 && speed == 2);
    Require(errno == 71);
    for (const std::int32_t invalidSpeed : {-1, 3}) {
        Require(scePlayGoSetInstallSpeed(handle + 1, invalidSpeed) == badHandle);
        Require(scePlayGoSetInstallSpeed(handle, invalidSpeed) == badSpeed);
        Require(scePlayGoGetInstallSpeed(handle, &speed) == 0 && speed == 2);
    }
    for (const std::int32_t validSpeed : {0, 1, 2}) {
        Require(scePlayGoSetInstallSpeed(handle, validSpeed) == 0);
        Require(scePlayGoGetInstallSpeed(handle, &speed) == 0 && speed == validSpeed);
    }
    Require(scePlayGoSetInstallSpeed2(1, 1) == invalidArgument);
    Require(scePlayGoSetInstallSpeed2(-1, 3) == invalidArgument);
    Require(scePlayGoSetInstallSpeed2(0, 3) == badSpeed);
    Require(scePlayGoSetInstallSpeed2(0, 0xFFFFFFFF) == badSpeed);
    Require(scePlayGoSetInstallSpeed2(0, 0) == notPermitted);
    Require(scePlayGoGetInstallSpeed(handle, &speed) == 0 && speed == 2);
    Require(scePlayGoSetInstallSpeed2(0, 1) == 0);
    Require(scePlayGoGetInstallSpeed(handle, &speed) == 0 && speed == 1);
    Require(scePlayGoSetInstallSpeed2(0, 2) == 0);
    Require(scePlayGoGetInstallSpeed(handle, &speed) == 0 && speed == 2);
    Require(scePlayGoRequestNextChunk(handle + 1, nullptr) == badHandle);
    Require(scePlayGoRequestNextChunk(handle + 1, &speed) == badHandle);
    Require(scePlayGoRequestNextChunk(handle, &speed) == invalidArgument);
    Require(scePlayGoRequestNextChunk(handle, nullptr) == 0);
    PlayGoOptionalChunk request{};
    request.bitmask = ~0ull;
    Require(scePlayGoRequestOptionalChunk(handle + 1, 0, &request) == badHandle);
    Require(scePlayGoRequestOptionalChunk(handle + 1, 3, nullptr) == badHandle);
    Require(scePlayGoRequestOptionalChunk(handle, 0, nullptr) == badPointer);
    errno = 71;
    Require(scePlayGoRequestOptionalChunk(handle, 0, reinterpret_cast<const PlayGoOptionalChunk*>(0x10)) == badPointer);
    Require(errno == 71);
    Require(scePlayGoRequestOptionalChunk(handle, 3, nullptr) == badPointer);
    Require(scePlayGoRequestOptionalChunk(handle, 3, &request) == badOptionalType);
    Require(scePlayGoRequestOptionalChunk(handle, 0xFFFFFFFF, &request) == badOptionalType);
    Require(scePlayGoRequestOptionalChunk(handle, 0, &request) == 0);
    Require(scePlayGoRequestOptionalChunk(handle, 2, &request) == 0);
    Require(scePlayGoRequestOptionalChunk(handle, 1, &request) == badScenarioConfiguration);
    request.scenarios = 0x20;
    Require(scePlayGoRequestOptionalChunk(handle, 1, &request) == badScenarioConfiguration);
    request.scenarios = 0x1F;
    Require(scePlayGoRequestOptionalChunk(handle, 1, &request) == 0);
    request.scenarios = 0;
    Require(scePlayGoRequestOptionalChunk(handle, 1, &request) == 0);
    std::uint32_t disc = 7;
    Require(scePlayGoGetRequiredDisc(handle + 1, 0, &request, &disc) == badHandle && disc == 7);
    Require(scePlayGoGetRequiredDisc(handle, 0, &request, nullptr) == badPointer);
    errno = 71;
    Require(scePlayGoGetRequiredDisc(handle, 0, &request, reinterpret_cast<std::uint32_t*>(0x10)) == badPointer);
    Require(errno == 71);
    Require(scePlayGoGetRequiredDisc(handle, 0, nullptr, &disc) == badPointer && disc == 7);
    Require(scePlayGoGetRequiredDisc(handle, 3, nullptr, &disc) == badPointer && disc == 7);
    Require(scePlayGoGetRequiredDisc(handle, 3, &request, &disc) == badOptionalType && disc == 7);
    request.scenarios = 0x21;
    Require(scePlayGoGetRequiredDisc(handle, 1, &request, &disc) == badScenarioConfiguration && disc == 7);
    Require(scePlayGoGetRequiredDisc(handle, 0, &request, &disc) == 0 && disc == 0);
    disc = 7;
    request.scenarios = 0x1F;
    Require(scePlayGoGetRequiredDisc(handle, 1, &request, &disc) == 0 && disc == 0);
    int64_t eta = -1;
    Require(scePlayGoGetEta(handle + 1, &chunk, 1, &eta) == badHandle);
    Require(scePlayGoGetEta(handle, &chunk, 1, nullptr) == badPointer);
    errno = 71;
    Require(scePlayGoGetEta(handle, &chunk, 1, reinterpret_cast<std::int64_t*>(0x10)) == badPointer);
    Require(errno == 71);
    Require(scePlayGoGetEta(handle, nullptr, 1, &eta) == badPointer);
    errno = 71;
    Require(scePlayGoGetEta(handle, reinterpret_cast<const std::uint16_t*>(0x10), 1, &eta) == badPointer);
    Require(errno == 71);
    errno = 71;
    Require(scePlayGoPrefetch(handle, reinterpret_cast<const std::uint16_t*>(0x10), 1, 0) == badPointer);
    Require(errno == 71);
    for (const std::int8_t validLocus : {std::int8_t{0}, std::int8_t{2}, std::int8_t{3}}) Require(scePlayGoPrefetch(handle, &chunk, 1, validLocus) == 0);
    const std::uint16_t unknownChunk = 1000;
    for (const std::int8_t invalidLocus : {std::int8_t{-1}, std::int8_t{1}, std::int8_t{4}}) {
        Require(scePlayGoPrefetch(handle + 1, &chunk, 1, invalidLocus) == badHandle);
        Require(scePlayGoPrefetch(handle, nullptr, 1, invalidLocus) == badPointer);
        Require(scePlayGoPrefetch(handle, &chunk, 0, invalidLocus) == badSize);
        Require(scePlayGoPrefetch(handle, &unknownChunk, 1, invalidLocus) == badChunkId);
        Require(scePlayGoPrefetch(handle, &chunk, 1, invalidLocus) == badLocus);
    }
    Require(scePlayGoGetEta(handle, &chunk, 0, &eta) == badSize);
    errno = 71;
    Require(scePlayGoGetEta(handle, &chunk, 1, &eta) == 0 && eta == 0);
    Require(errno == 71);
    Require(scePlayGoPrefetchOptionalChunk(handle + 1, 0, nullptr) == badHandle);
    Require(scePlayGoPrefetchOptionalChunk(handle, 0, nullptr) == badPointer);
    Require(scePlayGoPrefetchOptionalChunk(handle, 3, &request) == badOptionalType);
    Require(scePlayGoPrefetchOptionalChunk(handle, 0, &request) == 0);
    Require(scePlayGoPrefetchOptionalChunk(handle, 1, &request) == 0);
    request.scenarios = 0x20;
    Require(scePlayGoPrefetchOptionalChunk(handle, 1, &request) == badScenarioConfiguration);
    request.scenarios = 0x1F;
    Require(scePlayGoPrefetchOptionalChunk(handle, 1, &request) == 0);
    Require(scePlayGoClose(handle + 1) == badHandle);
    Require(scePlayGoClose(handle) == 0);
    Require(scePlayGoTerminate() == 0);
    Require(scePlayGoSetInstallSpeed2(0, 2) == notInitialized);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    return 0;
}

static int CheckRejectedLayout(const std::filesystem::path& root, const char* fileName) {
    std::filesystem::current_path(root);
    PlayGoInitParams init{};
    int handle = 0;
    Require(scePlayGoInitialize(&init) == 0);
    Require(scePlayGoOpen(&handle, nullptr) == 0);
    const std::uint16_t chunk = 0;
    std::int8_t locus = 0;
    bool threw = false;
    try {
        scePlayGoGetLocus(handle, &chunk, 1, &locus);

    } catch (const std::runtime_error& error) {
        threw = std::string_view(error.what()).find(fileName) != std::string_view::npos;
    }
    Require(threw);
    return 0;
}

static void SetUnlistedChunks(const char* value) {
#ifdef _WIN32
    Require(_putenv_s("APS5_PLAYGO_UNLISTED_CHUNKS", value) == 0);
#else
    Require(setenv("APS5_PLAYGO_UNLISTED_CHUNKS", value, 1) == 0);
#endif
}

static int CheckNoPlayGoFileAnswered(const std::filesystem::path& root, const char* answer) {
    constexpr int badChunkId = static_cast<int>(0x80B2000C);
    SetUnlistedChunks(answer);
    std::filesystem::current_path(root);
    PlayGoInitParams init{};
    int handle = 0;
    Require(scePlayGoInitialize(&init) == 0);
    Require(scePlayGoOpen(&handle, nullptr) == 0);
    const std::uint16_t unlisted[3] = {0, 1, 999};
    std::int8_t loci[3] = {0, 0, 0};
    const int result = scePlayGoGetLocus(handle, unlisted, 3, loci);
    if (std::string_view(answer) == "installed") Require(result == 0 && loci[0] == 3 && loci[1] == 3 && loci[2] == 3);
    else Require(result == badChunkId);
    const std::uint16_t first = 0;
    Require(scePlayGoGetLocus(handle, &first, 1, loci) == 0 && loci[0] == 3);
    Require(scePlayGoClose(handle) == 0);
    return 0;
}

static int CheckNoPlayGoFileExplicit(const std::filesystem::path& root, const char* value) {
    constexpr int badChunkId = static_cast<int>(0x80B2000C);
    SetUnlistedChunks(value);
    std::filesystem::current_path(root);
    PlayGoInitParams init{};
    int handle = 0;
    Require(scePlayGoInitialize(&init) == 0);
    Require(scePlayGoOpen(&handle, nullptr) == 0);
    const std::uint16_t listed[2] = {0, 1};
    std::int8_t loci[2] = {0, 0};
    Require(scePlayGoGetLocus(handle, listed, 2, loci) == 0 && loci[0] == 3 && loci[1] == 3);
    const std::uint16_t unlisted[2] = {2, 999};
    Require(scePlayGoGetLocus(handle, unlisted, 2, loci) == badChunkId);
    std::uint32_t chunkCount = 0;
    Require(scePlayGoGetChunkId(handle, nullptr, 0, &chunkCount) == 0 && chunkCount == 2);
    std::uint16_t ids[2] = {0xFFFF, 0xFFFF};
    Require(scePlayGoGetChunkId(handle, ids, 2, &chunkCount) == 0 && chunkCount == 2 && ids[0] == 0 && ids[1] == 1);
    PlayGoProgress progress{};
    Require(scePlayGoGetProgress(handle, listed, 2, &progress) == 0 && progress.progress_size == 1 && progress.total_size == 1);
    Require(scePlayGoGetProgress(handle, unlisted, 2, &progress) == badChunkId);
    Require(scePlayGoClose(handle) == 0);
    return 0;
}

static int CheckNoPlayGoFileExplicitInvalid(const std::filesystem::path& root, const char* value) {
    SetUnlistedChunks(value);
    std::filesystem::current_path(root);
    PlayGoInitParams init{};
    int handle = 0;
    Require(scePlayGoInitialize(&init) == 0);
    Require(scePlayGoOpen(&handle, nullptr) == 0);
    const std::uint16_t chunk = 0;
    std::int8_t locus = 0;
    bool threw = false;
    try {
        scePlayGoGetLocus(handle, &chunk, 1, &locus);
    } catch (const std::runtime_error& error) {
        threw = std::string_view(error.what()).find("APS5_PLAYGO_UNLISTED_CHUNKS must be installed, absent, or a comma-separated list") != std::string_view::npos;
    }
    Require(threw);
    return 0;
}

static int CheckPackageChunkTableExplicit(const std::filesystem::path& root) {
    SetUnlistedChunks("0,1");
    return CheckPackageChunkTable(root);
}

static int CheckScenarioWithoutChunkTableExplicit(const std::filesystem::path& root) {
    constexpr int badChunkId = static_cast<int>(0x80B2000C);
    SetUnlistedChunks("1,1000");
    std::filesystem::current_path(root);
    PlayGoInitParams init{};
    int handle = 0;
    Require(scePlayGoInitialize(&init) == 0);
    Require(scePlayGoOpen(&handle, nullptr) == 0);
    const std::uint16_t listed[3] = {0, 1, 1000};
    std::int8_t loci[3] = {};
    Require(scePlayGoGetLocus(handle, listed, 3, loci) == 0 && loci[0] == 3 && loci[1] == 3 && loci[2] == 3);
    std::uint32_t chunkCount = 0;
    Require(scePlayGoGetChunkId(handle, nullptr, 0, &chunkCount) == 0 && chunkCount == 3);
    std::uint16_t ids[3] = {};
    Require(scePlayGoGetChunkId(handle, ids, 3, &chunkCount) == 0 && chunkCount == 3);
    for (std::size_t i = 0; i < 3; ++i) Require(ids[i] == listed[i]);
    for (const std::uint16_t unlisted : {999, 1001}) {
        Require(scePlayGoGetLocus(handle, &unlisted, 1, loci) == badChunkId);
    }
    Require(scePlayGoClose(handle) == 0);
    return 0;
}

static int CheckScenarioWithoutChunkTableAnswered(const std::filesystem::path& root, const char* answer) {
    constexpr int badChunkId = static_cast<int>(0x80B2000C);
    SetUnlistedChunks(answer);
    std::filesystem::current_path(root);
    PlayGoInitParams init{};
    int handle = 0;
    Require(scePlayGoInitialize(&init) == 0);
    Require(scePlayGoOpen(&handle, nullptr) == 0);
    const std::uint16_t unlisted[2] = {1000, 0xFFFF};
    std::int8_t loci[2] = {0, 0};
    const int result = scePlayGoGetLocus(handle, unlisted, 2, loci);
    if (std::string_view(answer) == "installed") Require(result == 0 && loci[0] == 3 && loci[1] == 3);
    else Require(result == badChunkId);
    const std::uint16_t listed[2] = {0, 999};
    Require(scePlayGoGetLocus(handle, listed, 2, loci) == 0 && loci[0] == 3 && loci[1] == 3);
    std::uint32_t chunkCount = 0;
    Require(scePlayGoGetChunkId(handle, nullptr, 0, &chunkCount) == 0 && chunkCount == 1000);
    Require(scePlayGoClose(handle) == 0);
    return 0;
}

static int CheckUnknownUnlistedChunkAnswer(const std::filesystem::path& root) {
    SetUnlistedChunks("maybe");
    std::filesystem::current_path(root);
    PlayGoInitParams init{};
    int handle = 0;
    Require(scePlayGoInitialize(&init) == 0);
    Require(scePlayGoOpen(&handle, nullptr) == 0);
    const std::uint16_t unlisted = 1;
    std::int8_t locus = 0;
    bool threw = false;
    try {
        scePlayGoGetLocus(handle, &unlisted, 1, &locus);

    } catch (const std::runtime_error& error) {
        threw = std::string_view(error.what()).find("APS5_PLAYGO_UNLISTED_CHUNKS must be installed, absent, or a comma-separated list") != std::string_view::npos;
    }
    Require(threw);
    return 0;
}

static int CheckChunkdefs(const std::filesystem::path& root) {
    std::filesystem::current_path(root);
    PlayGoInitParams init{};
    int handle = -1;
    Require(scePlayGoInitialize(&init) == 0);
    Require(scePlayGoOpen(&handle, nullptr) == 0);
    std::uint32_t count = 0;
    Require(scePlayGoGetChunkId(handle, nullptr, 0, &count) == 0 && count == 5);
    std::uint16_t ids[5]{};
    Require(scePlayGoGetChunkId(handle, ids, 5, &count) == 0 && count == 5);
    Require(ids[0] == 0 && ids[1] == 1 && ids[2] == 2 && ids[3] == 7 && ids[4] == 11);
    std::int8_t locus = 0;
    const std::uint16_t ignoredChunk = 65535;
    Require(scePlayGoGetLocus(handle, &ids[3], 1, &locus) == 0 && locus == 3);
    Require(scePlayGoGetLocus(handle, &ignoredChunk, 1, &locus) == static_cast<int>(0x80B2000C));
    Require(scePlayGoClose(handle) == 0);
    return 0;
}

static int CheckChunkdefsRejected(const std::filesystem::path& root) {
    std::filesystem::current_path(root);
    PlayGoInitParams init{};
    int handle = -1;
    Require(scePlayGoInitialize(&init) == 0);
    Require(scePlayGoOpen(&handle, nullptr) == 0);
    const uint16_t chunk = 1;
    int8_t locus = 0;
    bool threw = false;
    try {
        scePlayGoGetLocus(handle, &chunk, 1, &locus);
    } catch (const std::exception& error) {
        threw = std::string_view(error.what()).find("playgo-chunkdefs.xml") != std::string_view::npos;
    }
    Require(threw);
    Require(scePlayGoClose(handle) == 0);
    return 0;
}

static void RunLayout(const std::filesystem::path& self, const char* mode,
    std::initializer_list<std::pair<const char*, std::string>> files, std::string_view archivedData = {},
    const char* archivedName = "playgo-chunkdefs.xml") {
    auto root = std::filesystem::temp_directory_path() / ("guest_playgo_" + std::to_string(std::random_device{}()));
    root += u8"_\u00e9\u6e2c";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(files.size() == 0 && !archivedData.empty() ? root : root / "app0" / "sce_sys");
    for (const auto& [name, content] : files) {
        const auto directory = std::string_view(name) == "playgo-chunkdefs.xml" ? root / "app0" : root / "app0" / "sce_sys";
        std::ofstream(directory / name, std::ios::binary).write(content.data(), static_cast<std::streamsize>(content.size()));
    }
    if (!archivedData.empty()) {
        AppArchiveFixture::WriteArchive(root / "app0.zar",
            {{archivedName, {archivedData.begin(), archivedData.end()}}});
    }
#ifdef _WIN32
    const std::wstring arguments = L"\"" + self.native() + L"\" " + std::filesystem::path(mode).native() + L" \"" + root.native() + L"\"";
    const int status = _wsystem((L"\"" + arguments + L"\"").c_str());
#else
    const int status = std::system(("\"" + self.string() + "\" " + mode + " \"" + root.string() + "\"").c_str());
#endif
    std::filesystem::remove_all(root);
    Require(status == 0);
}

static std::string ChunkTableFile(const char* magic = "plgx", char chunks = 3) {
    std::string header(0x100, '\0');
    header.replace(0, 4, magic);
    header[0x0A] = chunks;
    return header;
}

int main(int argc, char** argv) {
    if (argc == 3) {
        const std::string_view mode = argv[1];
        if (mode == "--no-file") return CheckNoPlayGoFile(ArgumentPath(argv, 2));
        if (mode == "--no-file-installed") return CheckNoPlayGoFileAnswered(ArgumentPath(argv, 2), "installed");
        if (mode == "--no-file-absent") return CheckNoPlayGoFileAnswered(ArgumentPath(argv, 2), "absent");
        if (mode == "--no-file-unknown-answer") return CheckUnknownUnlistedChunkAnswer(ArgumentPath(argv, 2));
        if (mode == "--no-file-explicit") return CheckNoPlayGoFileExplicit(ArgumentPath(argv, 2), "0,1");
        if (mode == "--no-file-explicit-one") return CheckNoPlayGoFileExplicit(ArgumentPath(argv, 2), "1");
        if (mode == "--no-file-explicit-empty") return CheckNoPlayGoFileExplicitInvalid(ArgumentPath(argv, 2), "0,");
        if (mode == "--no-file-explicit-range") return CheckNoPlayGoFileExplicitInvalid(ArgumentPath(argv, 2), "65536");
        if (mode == "--no-file-explicit-text") return CheckNoPlayGoFileExplicitInvalid(ArgumentPath(argv, 2), "0,x");
        if (mode == "--package-chunk-table" || mode == "--scenario-with-chunk-table") return CheckPackageChunkTable(ArgumentPath(argv, 2));
        if (mode == "--package-chunk-table-explicit") return CheckPackageChunkTableExplicit(ArgumentPath(argv, 2));
        if (mode == "--scenario-only-explicit") return CheckScenarioWithoutChunkTableExplicit(ArgumentPath(argv, 2));
        if (mode == "--scenario-only") return CheckScenarioWithoutChunkTable(ArgumentPath(argv, 2));
        if (mode == "--scenario-only-installed") return CheckScenarioWithoutChunkTableAnswered(ArgumentPath(argv, 2), "installed");
        if (mode == "--scenario-only-absent") return CheckScenarioWithoutChunkTableAnswered(ArgumentPath(argv, 2), "absent");
        if (mode == "--ficm-only") return CheckRejectedLayout(ArgumentPath(argv, 2), "playgo-ficm.dat");
        if (mode == "--hash-table-only") return CheckRejectedLayout(ArgumentPath(argv, 2), "playgo-hash-table.dat");
        if (mode == "--invalid-chunk-table") return CheckRejectedLayout(ArgumentPath(argv, 2), "playgo-chunk.dat");
        if (mode == "--chunkdefs") return CheckChunkdefs(ArgumentPath(argv, 2));
        if (mode == "--chunkdefs-range" || mode == "--chunkdefs-overflow" || mode == "--chunkdefs-malformed") return CheckChunkdefsRejected(ArgumentPath(argv, 2));
    }
    RunLayout(ArgumentPath(argv, 0), "--no-file", {});
    RunLayout(ArgumentPath(argv, 0), "--no-file-installed", {});
    RunLayout(ArgumentPath(argv, 0), "--no-file-absent", {});
    RunLayout(ArgumentPath(argv, 0), "--no-file-unknown-answer", {});
    RunLayout(ArgumentPath(argv, 0), "--no-file-explicit", {});
    RunLayout(ArgumentPath(argv, 0), "--no-file-explicit-one", {});
    RunLayout(ArgumentPath(argv, 0), "--no-file-explicit-empty", {});
    RunLayout(ArgumentPath(argv, 0), "--no-file-explicit-range", {});
    RunLayout(ArgumentPath(argv, 0), "--no-file-explicit-text", {});
    RunLayout(ArgumentPath(argv, 0), "--package-chunk-table", {}, ChunkTableFile(), "sce_sys/playgo-chunk.dat");
    RunLayout(ArgumentPath(argv, 0), "--package-chunk-table", {{"playgo-chunk.dat", ChunkTableFile()}}, ChunkTableFile("plgo", 7), "sce_sys/playgo-chunk.dat");
    RunLayout(ArgumentPath(argv, 0), "--invalid-chunk-table", {}, "short", "sce_sys/playgo-chunk.dat");
    RunLayout(ArgumentPath(argv, 0), "--scenario-only", {}, "{}", "sce_sys/playgo-scenario.json");
    RunLayout(ArgumentPath(argv, 0), "--ficm-only", {}, "x", "sce_sys/playgo-ficm.dat");
    RunLayout(ArgumentPath(argv, 0), "--ficm-only", {{"param.json", "{}"}}, "x", "sce_sys/playgo-ficm.dat");
    RunLayout(ArgumentPath(argv, 0), "--no-file", {}, "{}", "sce_sys/param.json");
    RunLayout(ArgumentPath(argv, 0), "--package-chunk-table", {{"playgo-chunk.dat", ChunkTableFile()}});
    RunLayout(ArgumentPath(argv, 0), "--package-chunk-table-explicit", {{"playgo-chunk.dat", ChunkTableFile()}});
    RunLayout(ArgumentPath(argv, 0), "--scenario-only-explicit", {{"playgo-scenario.json", "{}"}});
    RunLayout(ArgumentPath(argv, 0), "--package-chunk-table", {{"playgo-chunk.dat", ChunkTableFile("plgo")}});
    RunLayout(ArgumentPath(argv, 0), "--scenario-with-chunk-table", {{"playgo-chunk.dat", ChunkTableFile()}, {"playgo-scenario.json", "{}"}});
    const std::string chunkdefs = R"xml(
<chunkdefs default_chunk = '2'>
    <!-- <chunk id="65535"/> -->
    <chunk label="second" id = '7'/>
    <chunk
        id="11"/>
</chunkdefs>)xml";
    RunLayout(ArgumentPath(argv, 0), "--chunkdefs", {{"playgo-chunkdefs.xml", chunkdefs}});
    RunLayout(ArgumentPath(argv, 0), "--chunkdefs", {}, chunkdefs);
    constexpr char16_t wide[] = u"\uFEFF<chunkdefs default_chunk='2'><chunk label='\u041A' id='7'/><chunk id='11'/></chunkdefs>";
    const std::string utf16(reinterpret_cast<const char*>(wide), sizeof(wide) - sizeof(char16_t));
    RunLayout(ArgumentPath(argv, 0), "--chunkdefs", {}, utf16);
    RunLayout(ArgumentPath(argv, 0), "--chunkdefs", {{"playgo-chunkdefs.xml", utf16}});
    RunLayout(ArgumentPath(argv, 0), "--chunkdefs", {{"playgo-chunkdefs.xml", chunkdefs}}, "<chunkdefs><chunk id='1'/></chunkdefs>");
    std::int64_t eta = -1;
    std::int32_t speed = -1;
    PlayGoInitParams fixtureInit{};
    int validHandle = -1;
    Require(scePlayGoInitialize(&fixtureInit) == 0);
    Require(scePlayGoOpen(&validHandle, nullptr) == 0);
    constexpr int badHandleError = static_cast<int>(0x80B20009);
    constexpr int badPointerError = static_cast<int>(0x80B2000A);
    Require(scePlayGoGetEta(-1, nullptr, 0, &eta) == badHandleError);
    Require(scePlayGoGetEta(validHandle, nullptr, 0, nullptr) == badPointerError);
    Require(scePlayGoGetInstallSpeed(-1, &speed) == badHandleError);
    Require(scePlayGoGetInstallSpeed(0x506C476F, &speed) == badHandleError && speed == -1);
    Require(scePlayGoGetInstallSpeed(validHandle, nullptr) == badPointerError);
    Require(scePlayGoGetInstallSpeed(validHandle, &speed) == 0 && speed == 2);
    Require(scePlayGoSetInstallSpeed(-1, 0) == badHandleError);
    Require(scePlayGoSetInstallSpeed(0x506C476F, 0) == badHandleError);
    Require(scePlayGoGetInstallSpeed(validHandle, &speed) == 0 && speed == 2);
    Require(scePlayGoSetInstallSpeed(validHandle, 0) == 0);
    Require(scePlayGoGetInstallSpeed(validHandle, &speed) == 0 && speed == 0);
    Require(scePlayGoSetInstallSpeed(validHandle, 2) == 0);
    Require(scePlayGoGetInstallSpeed(validHandle, &speed) == 0 && speed == 2);
    Require(scePlayGoPrefetch(-1, nullptr, 0, 0) == badHandleError);
    Require(scePlayGoClose(validHandle) == 0);
    RunLayout(ArgumentPath(argv, 0), "--scenario-only", {{"playgo-scenario.json", "{}"}});
    RunLayout(ArgumentPath(argv, 0), "--scenario-only-installed", {{"playgo-scenario.json", "{}"}});
    RunLayout(ArgumentPath(argv, 0), "--scenario-only-absent", {{"playgo-scenario.json", "{}"}});
    RunLayout(ArgumentPath(argv, 0), "--ficm-only", {{"playgo-ficm.dat", "x"}});
    RunLayout(ArgumentPath(argv, 0), "--hash-table-only", {{"playgo-hash-table.dat", "x"}});
    RunLayout(ArgumentPath(argv, 0), "--invalid-chunk-table", {{"playgo-chunk.dat", "not a chunk table"}});
    RunLayout(ArgumentPath(argv, 0), "--invalid-chunk-table", {{"playgo-chunk.dat", ChunkTableFile("plgo", 0)}});
    RunLayout(ArgumentPath(argv, 0), "--chunkdefs-range", {{"playgo-chunkdefs.xml", "<chunkdefs><chunk id=\"65537\"/></chunkdefs>"}});
    RunLayout(ArgumentPath(argv, 0), "--chunkdefs-overflow", {{"playgo-chunkdefs.xml", "<chunkdefs><chunk id=\"4294967296\"/></chunkdefs>"}});
    RunLayout(ArgumentPath(argv, 0), "--chunkdefs-malformed", {{"playgo-chunkdefs.xml", "<chunkdefs><chunk id='1'></chunkdefs>"}});
    return 0;
}
