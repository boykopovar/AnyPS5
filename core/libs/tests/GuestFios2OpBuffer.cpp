#include "prx/libSceFios2/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

static void Require(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "guest_fios2_op_buffer check failed at line %d\n", line);
        std::abort();
    }
}
#define REQUIRE(condition) Require((condition), __LINE__)

static void CheckBufferStateTransitions(const std::string& file) {
    std::uint8_t bufferA[8] = {};
    std::uint8_t bufferB[8] = {};

    REQUIRE(sceFiosOpSetBuffer(0, bufferB) == SCE_FIOS_ERROR_BAD_OP);
    REQUIRE(sceFiosOpSetBuffer(-1, bufferB) == SCE_FIOS_ERROR_BAD_OP);
    REQUIRE(sceFiosOpSetBuffer(999999, bufferB) == SCE_FIOS_ERROR_BAD_OP);
    REQUIRE(sceFiosOpGetBuffer(0) == nullptr);
    REQUIRE(sceFiosOpGetBuffer(-1) == nullptr);

    sceFiosSuspend();
    REQUIRE(sceFiosIsSuspended());
    const SceFiosOp queued = sceFiosFileRead(nullptr, file.c_str(), bufferA, 4, 0);
    REQUIRE(queued > 0);
    REQUIRE(!sceFiosOpIsDone(queued));
    REQUIRE(sceFiosOpGetBuffer(queued) == bufferA);
    REQUIRE(sceFiosOpSetBuffer(queued, bufferB) == SCE_FIOS_ERROR_BUSY);
    REQUIRE(sceFiosOpGetBuffer(queued) == bufferA);

    sceFiosResume();
    REQUIRE(!sceFiosIsSuspended());
    REQUIRE(sceFiosOpWait(queued) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpIsDone(queued));
    REQUIRE(std::memcmp(bufferA, "data", 4) == 0);
    REQUIRE(sceFiosOpSetBuffer(queued, bufferB) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetBuffer(queued) == bufferB);
    REQUIRE(sceFiosOpSetBuffer(queued, nullptr) == SCE_FIOS_OK);
    REQUIRE(sceFiosOpGetBuffer(queued) == nullptr);

    sceFiosOpDelete(queued);
    REQUIRE(sceFiosOpSetBuffer(queued, bufferB) == SCE_FIOS_ERROR_BAD_OP);
    REQUIRE(sceFiosOpGetBuffer(queued) == nullptr);
}

int main() {
    const std::filesystem::path directory = "fios2_op_buffer_probe";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);
    const std::string file = (directory / "op_buffer.bin").generic_string();

    std::uint32_t params[16] = {};
    params[0] = (sizeof(params) << 1) | 0u;
    params[3] = 0x80000;
    REQUIRE(sceFiosInitialize(reinterpret_cast<const SceFiosParams*>(params)) == SCE_FIOS_OK);
    REQUIRE(sceFiosIsInitialized(nullptr));
    REQUIRE(sceFiosFileWriteSync(nullptr, file.c_str(), "data", 4, 0) == 4);

    CheckBufferStateTransitions(file);

    REQUIRE(!sceFiosIsSuspended());
    sceFiosTerminate();
    REQUIRE(!sceFiosIsInitialized(nullptr));
    std::filesystem::remove_all(directory);
    std::puts("guest_fios2_op_buffer ok");
    return 0;
}
