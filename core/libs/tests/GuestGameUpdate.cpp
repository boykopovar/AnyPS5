#include "prx/libSceGameUpdate/include/Api.hpp"
#include <cerrno>
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <algorithm>
#include <array>
#include <latch>
#include <thread>
#include <stdexcept>

#if defined(__linux__) || defined(__APPLE__)
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool value) { if (!value) std::abort(); }

template <typename TFunction>
static void RequireThrows(TFunction function) {
    try {
        function();
    } catch (const std::runtime_error&) {
        return;
    }
    std::abort();
}

static void TestRequestArguments(int notInitialized, int invalidArgument, int invalidSize, int notFound) {
    GameUpdateCheckParam param{};
    param.size = sizeof(param);
    GameUpdateCheckResult result{};
    result.size = sizeof(result);
    constexpr int requestId = 0x20000000;

    for (int id : {0, -1}) {
        Require(sceGameUpdateCheck(id, nullptr, nullptr) == notFound);
        Require(sceGameUpdateAbortRequest(id) == notFound);
        Require(sceGameUpdateDeleteRequest(id) == notFound);
    }
    for (int id : {-1, -2, -100, -0x20000000}) {
        Require(sceGameUpdateCheck(id, &param, &result) == notFound);
        Require(sceGameUpdateAbortRequest(id) == notFound);
        Require(sceGameUpdateDeleteRequest(id) == notFound);
    }
    Require(sceGameUpdateCheck(requestId, nullptr, &result) == invalidArgument);
    Require(sceGameUpdateCheck(requestId, &param, nullptr) == invalidArgument);
    param.size = sizeof(param) - 1;
    Require(sceGameUpdateCheck(requestId, &param, &result) == invalidSize);
    Require(sceGameUpdateCheck(-1, &param, &result) == notFound);
    param.size = sizeof(param);
    result.size = sizeof(result) + 8;
    Require(sceGameUpdateCheck(requestId, &param, &result) == invalidSize);
    Require(sceGameUpdateCheck(-1, &param, &result) == notFound);
    result.size = sizeof(result);
    param.option = 1;
    Require(sceGameUpdateCheck(requestId, &param, &result) == invalidArgument);
    Require(sceGameUpdateCheck(-1, &param, &result) == notFound);
    param.option = 0;
    param.reserved[8] = 1;
    Require(sceGameUpdateCheck(requestId, &param, &result) == invalidArgument);
    Require(sceGameUpdateCheck(-1, &param, &result) == notFound);
    param.reserved[8] = 0;

    for (int id : {0, -1}) {
        Require(sceGameUpdateCheckTitle(id, -1, nullptr) == notFound);
    }
    Require(sceGameUpdateCheckTitle(requestId, -1, &result) == invalidArgument);
    Require(sceGameUpdateCheckTitle(requestId, 0, nullptr) == invalidArgument);
    result.size = sizeof(result) - 1;
    Require(sceGameUpdateCheckTitle(requestId, 0, &result) == invalidSize);
    Require(sceGameUpdateCheckTitle(-1, 0, &result) == notFound);
    result.size = sizeof(result);
    Require(sceGameUpdateCheckTitle(requestId, 0, &result) == notInitialized);

    Require(sceGameUpdateCreateRequest() == notInitialized);
    Require(sceGameUpdateCheck(requestId, &param, &result) == notInitialized);
    Require(sceGameUpdateAbortRequest(requestId) == notInitialized);
    Require(sceGameUpdateDeleteRequest(requestId) == notInitialized);

    Require(sceGameUpdateInitialize() == 0);
    Require(sceGameUpdateCheck(requestId, &param, &result) == notFound);
    Require(sceGameUpdateCheckTitle(requestId, 0, &result) == notFound);
    Require(sceGameUpdateAbortRequest(requestId) == notFound);
    Require(sceGameUpdateDeleteRequest(requestId) == notFound);
    for (int id : {-1, -2, -100, -0x20000000}) {
        Require(sceGameUpdateCheck(id, &param, &result) == notFound);
        Require(sceGameUpdateAbortRequest(id) == notFound);
        Require(sceGameUpdateDeleteRequest(id) == notFound);
    }
    Require(sceGameUpdateTerminate() == 0);
}

static void TestConcurrentRequestCapacity() {
    constexpr int tooManyRequests = static_cast<int>(0x80412806);
    std::array<int, 9> results{};
    std::latch ready(static_cast<std::ptrdiff_t>(results.size()));
    std::latch start(1);
    {
        std::array<std::jthread, results.size()> callers;
        for (std::size_t index = 0; index < callers.size(); ++index) {
            callers[index] = std::jthread([&, index](std::stop_token stop) {
                ready.count_down();
                while (!start.try_wait()) {
                    if (stop.stop_requested()) return;
                    std::this_thread::yield();
                }
                results[index] = sceGameUpdateCreateRequest();
            });
        }
        ready.wait();
        start.count_down();
        for (auto& caller : callers) caller.join();
    }
    std::ranges::sort(results);
    Require(results.front() == tooManyRequests);
    for (std::size_t index = 1; index < results.size(); ++index) {
        Require(results[index] >= 0x20000000 && results[index] <= 0x2FFFFFFF);
        Require(sceGameUpdateDeleteRequest(results[index]) == 0);
    }
}

static void TestRequestLifecycle(int notFound) {
    constexpr int invalidArgument = static_cast<int>(0x80412803);
    constexpr int tooManyRequests = static_cast<int>(0x80412806);
    constexpr int aborted = static_cast<int>(0x80412807);
    GameUpdateCheckParam param{};
    param.size = sizeof(param);
    GameUpdateCheckResult result{};
    std::memset(&result, 0xAB, sizeof(result));
    result.size = sizeof(result);
    const auto original = result;

    int ids[8];
    for (int& id : ids) {
        id = sceGameUpdateCreateRequest();
        Require(id >= 0x20000000 && id <= 0x2FFFFFFF);
    }
    Require(ids[0] != ids[1]);
    Require(sceGameUpdateCreateRequest() == tooManyRequests);

    errno = 71;
    Require(sceGameUpdateCheck(ids[0], reinterpret_cast<const GameUpdateCheckParam*>(std::uintptr_t{0x10}), &result) == invalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceGameUpdateCheck(ids[0], &param, reinterpret_cast<GameUpdateCheckResult*>(0x10)) == invalidArgument);
    Require(errno == 71);

#if defined(__linux__) || defined(__APPLE__)
    const long page = sysconf(_SC_PAGESIZE);
    Require(page > 0);
    const auto pageSize = static_cast<std::size_t>(page);
    auto* const pages = static_cast<char*>(mmap(nullptr, 2 * pageSize, PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(pages != MAP_FAILED);
    auto* const boundary = pages + pageSize;
    auto* const crossing = boundary - 16;
    GameUpdateCheckResult expected{};
    expected.size = sizeof(expected);
    expected.found = true;
    expected.addcont_found = true;
    std::memcpy(crossing, &expected, sizeof(expected));
    Require(mprotect(boundary, pageSize, PROT_READ) == 0);
    errno = 71;
    Require(sceGameUpdateCheck(ids[0], &param, reinterpret_cast<GameUpdateCheckResult*>(crossing)) == invalidArgument);
    Require(errno == 71);
    Require(std::memcmp(crossing, &expected, sizeof(expected)) == 0);
    Require(munmap(pages, 2 * pageSize) == 0);
#endif

    Require(sceGameUpdateCheck(ids[0], &param, &result) == 0);
    Require(!result.found && !result.addcont_found);
    Require(std::memcmp(&result, &original, 8) == 0);
    Require(std::memcmp(reinterpret_cast<const char*>(&result) + 10, reinterpret_cast<const char*>(&original) + 10, sizeof(result) - 10) == 0);

    Require(sceGameUpdateAbortRequest(ids[1]) == 0);
    Require(sceGameUpdateCheck(ids[1], &param, &result) == aborted);

    Require(sceGameUpdateDeleteRequest(ids[3]) == 0);
    Require(sceGameUpdateDeleteRequest(ids[3]) == notFound);
    Require(sceGameUpdateCheck(ids[3], &param, &result) == notFound);
    Require(sceGameUpdateCheckTitle(ids[3], 0, &result) == notFound);
    Require(sceGameUpdateCheckTitle(ids[2], -1, &result) == invalidArgument);
    Require(sceGameUpdateCreateRequest() >= 0x20000000);
    for (int id : {-1, -2, -0x20000000}) {
        Require(sceGameUpdateCheck(id, &param, &result) == notFound);
        Require(sceGameUpdateAbortRequest(id) == notFound);
        Require(sceGameUpdateDeleteRequest(id) == notFound);
    }

    Require(sceGameUpdateTerminate() == 0);
    Require(sceGameUpdateInitialize() == 0);
    Require(sceGameUpdateCheck(ids[0], &param, &result) == notFound);
}

int main() {
    constexpr int notInitialized = static_cast<int>(0x80412801);
    constexpr int invalidArgument = static_cast<int>(0x80412803);
    constexpr int invalidSize = static_cast<int>(0x80412804);

    static_assert(sizeof(GameUpdateAddcontVersionInfo) == 0x30);
    const NpUnifiedEntitlementLabel label{};
    GameUpdateAddcontVersionInfo info{};
    info.size = sizeof(info);

    constexpr int alreadyInitialized = static_cast<int>(0x80412802);
    constexpr int notFound = static_cast<int>(0x80412805);

    Require(sceGameUpdateTerminate() == notInitialized);
    TestRequestArguments(notInitialized, invalidArgument, invalidSize, notFound);

    Require(sceGameUpdateGetAddcontLatestVersion(0, &label, &info) == notInitialized);
    Require(sceGameUpdateGetAddcontLatestVersion(0, &label, reinterpret_cast<GameUpdateAddcontVersionInfo*>(std::uintptr_t{0x10})) == notInitialized);
    Require(sceGameUpdateGetAddcontLatestVersion(0, reinterpret_cast<const NpUnifiedEntitlementLabel*>(std::uintptr_t{0x10}), &info) == notInitialized);
    Require(sceGameUpdateGetAddcontLatestVersion(0, &label, nullptr) == invalidArgument);
    Require(sceGameUpdateGetAddcontLatestVersion(0, nullptr, &info) == invalidArgument);
    Require(sceGameUpdateGetAddcontLatestVersion(0, nullptr, nullptr) == invalidArgument);
    Require(sceGameUpdateInitialize() == 0);
    Require(sceGameUpdateInitialize() == alreadyInitialized);
    Require(sceGameUpdateGetAddcontLatestVersion(0, &label, nullptr) == invalidArgument);

    Require(sceGameUpdateGetAddcontLatestVersion(0, nullptr, &info) == invalidArgument);

    errno = 71;
    Require(sceGameUpdateGetAddcontLatestVersion(0, reinterpret_cast<const NpUnifiedEntitlementLabel*>(std::uintptr_t{0x10}), &info) == invalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceGameUpdateGetAddcontLatestVersion(0, &label, reinterpret_cast<GameUpdateAddcontVersionInfo*>(std::uintptr_t{0x10})) == invalidArgument);
    Require(errno == 71);

    info.size = sizeof(info);
    info.found = true;
    info.content_version[0] = 'X';
    info.reserved[0] = 0x12345678;
    Require(sceGameUpdateGetAddcontLatestVersion(0, &label, &info) == 0);
    Require(!info.found);
    Require(info.content_version[0] == 'X' && info.reserved[0] == 0x12345678);
    TestConcurrentRequestCapacity();
    TestRequestLifecycle(notFound);

    Require(sceGameUpdateTerminate() == 0);
    Require(sceGameUpdateTerminate() == notInitialized);
    info.size = sizeof(info);
    Require(sceGameUpdateGetAddcontLatestVersion(0, &label, &info) == notInitialized);
    Require(sceGameUpdateGetAddcontLatestVersion(0, &label, nullptr) == invalidArgument);
    Require(sceGameUpdateGetAddcontLatestVersion(0, nullptr, &info) == invalidArgument);
    Require(sceGameUpdateGetAddcontLatestVersion(0, nullptr, nullptr) == invalidArgument);
    Require(sceGameUpdateCreateRequest() == notInitialized);
    GameUpdateCheckParam postParam{};
    postParam.size = sizeof(postParam);
    GameUpdateCheckResult postResult{};
    postResult.size = sizeof(postResult);
    Require(sceGameUpdateCheck(0x20000000, &postParam, &postResult) == notInitialized);
    Require(sceGameUpdateAbortRequest(0x20000000) == notInitialized);
    Require(sceGameUpdateDeleteRequest(0x20000000) == notInitialized);
    for (int id : {-1, -2, -0x20000000}) {
        Require(sceGameUpdateCheck(id, &postParam, &postResult) == notFound);
        Require(sceGameUpdateAbortRequest(id) == notFound);
        Require(sceGameUpdateDeleteRequest(id) == notFound);
    }
}
