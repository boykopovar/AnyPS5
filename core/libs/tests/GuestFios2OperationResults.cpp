#include "prx/libSceFios2/include/Api.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

static void Require(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "guest_fios2_operation_results check failed at line %d\n", line);
    std::_Exit(1);
}
#define REQUIRE(condition) Require((condition), __LINE__)

static std::string g_fixture;
static constexpr SceFiosSize FixtureBytes = 10;

static void CheckSyncWaitReturnsTheError() {
    char buffer[16]{};
    const SceFiosOp read = sceFiosFileRead(nullptr, g_fixture.c_str(), buffer, 4, 2);
    const int result = sceFiosOpSyncWait(read);
    std::fprintf(stderr, "sceFiosOpSyncWait after a 4 byte read: 0x%08x\n", static_cast<unsigned>(result));
    REQUIRE(result == SCE_FIOS_OK && std::memcmp(buffer, "2345", 4) == 0 && !sceFiosIsValidHandle(read));
    REQUIRE(sceFiosOpSyncWaitForIO(sceFiosFileRead(nullptr, g_fixture.c_str(), buffer, 4, 2)) == 4);

    const std::string copy = g_fixture + ".copy";
    REQUIRE(sceFiosOpSyncWait(sceFiosFileWrite(nullptr, copy.c_str(), "abc", 3, 0)) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpSyncWaitForIO(sceFiosFileWrite(nullptr, copy.c_str(), "abc", 3, 0)) == 3);

    bool exists = false;
    REQUIRE(sceFiosOpSyncWait(sceFiosFileExists(nullptr, copy.c_str(), &exists)) == SCE_FIOS_OK && exists);
    REQUIRE(sceFiosOpSyncWait(sceFiosFileDelete(nullptr, copy.c_str())) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpSyncWait(sceFiosFileExists(nullptr, copy.c_str(), &exists)) == SCE_FIOS_OK && !exists);
    REQUIRE(sceFiosOpSyncWait(sceFiosFileRead(nullptr, copy.c_str(), buffer, 4, 0)) == SCE_FIOS_ERROR_BAD_PATH);
    REQUIRE(sceFiosOpSyncWait(0) == SCE_FIOS_ERROR_CANT_ALLOCATE_OP);
    REQUIRE(sceFiosOpSyncWait(read) == SCE_FIOS_ERROR_BAD_OP && sceFiosOpSyncWaitForIO(0) == SCE_FIOS_ERROR_BAD_OP);
}

static void CheckUnknownOperationIsDone() {
    const SceFiosOp prefetch = sceFiosCachePrefetchFile(nullptr, g_fixture.c_str());
    std::fprintf(stderr, "prefetch operation %d done=%d\n", prefetch, sceFiosOpIsDone(prefetch));
    REQUIRE(prefetch == 0 && sceFiosOpIsDone(prefetch));
    sceFiosSuspend();
    const SceFiosOp op = sceFiosFileGetSize(nullptr, g_fixture.c_str());
    REQUIRE(!sceFiosOpIsDone(op));
    sceFiosResume();
    REQUIRE(sceFiosOpWait(op) == SCE_FIOS_OK && sceFiosOpIsDone(op));
    sceFiosOpDelete(op);
    REQUIRE(sceFiosOpIsDone(op) && sceFiosOpIsDone(-1));
    REQUIRE(sceFiosOpGetActualCount(prefetch) == 0 && sceFiosOpGetRequestCount(prefetch) == 0 && sceFiosOpGetOffset(prefetch) == 0);
}

static void CheckEndOfFile() {
    char buffer[16]{};
    SceFiosFH fh = 0;
    REQUIRE(sceFiosFHOpenSync(nullptr, &fh, g_fixture.c_str(), nullptr) == SCE_FIOS_OK);
    SceFiosSize total = 0;
    int error = SCE_FIOS_OK;
    int reads = 0;
    while (error == SCE_FIOS_OK && reads < 8) {
        const SceFiosOp op = sceFiosFHRead(nullptr, fh, buffer, 4);
        error = sceFiosOpWait(op);
        total += sceFiosOpGetActualCount(op);
        sceFiosOpDelete(op);
        ++reads;
    }
    std::fprintf(stderr, "read until an error: %d reads, %lld bytes, 0x%08x\n", reads, static_cast<long long>(total), static_cast<unsigned>(error));
    REQUIRE(error == SCE_FIOS_ERROR_EOF && total == FixtureBytes && reads == 4);

    REQUIRE(sceFiosFHReadSync(nullptr, fh, buffer, 4) == 0 && sceFiosFHTell(fh) == FixtureBytes);
    REQUIRE(sceFiosFHPreadSync(nullptr, fh, buffer, 4, FixtureBytes + 90) == 0);
    REQUIRE(sceFiosFileReadSync(nullptr, g_fixture.c_str(), buffer, 4, FixtureBytes) == 0);
    REQUIRE(sceFiosOpSyncWaitForIO(sceFiosFHPread(nullptr, fh, buffer, 4, FixtureBytes)) == 0);
    REQUIRE(sceFiosOpSyncWait(sceFiosFHPread(nullptr, fh, buffer, 4, FixtureBytes)) == SCE_FIOS_ERROR_EOF);
    REQUIRE(sceFiosOpSyncWait(sceFiosFileRead(nullptr, g_fixture.c_str(), buffer, 4, FixtureBytes)) == SCE_FIOS_ERROR_EOF);

    const SceFiosBuffer vectors[2] = {{buffer, 4}, {buffer + 4, 4}};
    REQUIRE(sceFiosOpSyncWait(sceFiosFHPreadv(nullptr, fh, vectors, 2, FixtureBytes)) == SCE_FIOS_ERROR_EOF);
    REQUIRE(sceFiosFHPreadvSync(nullptr, fh, vectors, 2, FixtureBytes) == 0);
    const SceFiosOp partial = sceFiosFHPreadv(nullptr, fh, vectors, 2, FixtureBytes - 2);
    REQUIRE(sceFiosOpWait(partial) == SCE_FIOS_OK && sceFiosOpGetActualCount(partial) == 2);
    sceFiosOpDelete(partial);

    REQUIRE(sceFiosOpSyncWait(sceFiosFHPread(nullptr, fh, buffer, 0, FixtureBytes)) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpSyncWait(sceFiosFHPread(nullptr, fh, buffer, 4, FixtureBytes - 1)) == SCE_FIOS_OK);
    REQUIRE(sceFiosFHCloseSync(nullptr, fh) == SCE_FIOS_OK);
}

int main(int argc, char** argv) {
    REQUIRE(argc == 2);
    const std::string mode = argv[1];
    const std::string directory = "fios2_results_" + mode;
    std::filesystem::create_directories(directory);
    g_fixture = directory + "/data.bin";
    std::ofstream(g_fixture, std::ios::binary) << "0123456789";
    std::uint32_t params[16] = {sizeof(params) << 1};
    REQUIRE(sceFiosInitialize(reinterpret_cast<const SceFiosParams*>(params)) == SCE_FIOS_OK);
    if (mode == "sync-wait") CheckSyncWaitReturnsTheError();
    else if (mode == "unknown") CheckUnknownOperationIsDone();
    else if (mode == "end-of-file") CheckEndOfFile();
    else REQUIRE(false);
    REQUIRE(sceFiosIsIdle() && sceFiosGetAllOps(nullptr, 0) == 0);
    sceFiosTerminate();
    std::printf("guest_fios2_operation_results %s passed\n", mode.c_str());
    return 0;
}
