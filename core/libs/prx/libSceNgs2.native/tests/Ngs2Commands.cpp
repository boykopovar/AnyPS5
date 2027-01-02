#include "Ngs2Test.hpp"
#include "prx/libSceNgs2.native/include/Api.hpp"
#include "prx/libSceNgs2.native/include/Ngs2Types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <vector>

#if defined(__linux__)
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#if defined(__linux__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_LEAK__) && !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
extern "C" bool GuestReadable_nid_no_patch(const void*, std::size_t);
#endif

namespace {

struct CommandRecord {
    std::uint32_t id;
    std::uint8_t flags;
    std::uint8_t type;
    std::uint16_t count;
    union {
        std::uint64_t u64;
        std::uint32_t u32;
        std::int32_t i32;
        float f;
        const void* ptr;
    } value;
};

struct ModuleQueueRecord {
    const void* buffer;
    std::uint64_t reserved;
    std::uint64_t count;
    std::uint64_t first;
};

struct ModuleQueue {
    const void* reservedPointer;
    ModuleQueueRecord rings[2];
    std::uint32_t lock;
    std::uint8_t currentRing;
    std::uint8_t padding[3];
    std::uint32_t itemSize;
    std::uint32_t ringLength;
};
static_assert(sizeof(ModuleQueueRecord) == 0x20);
static_assert(sizeof(ModuleQueue) == 0x58);
static_assert(offsetof(ModuleQueue, rings) == 8);
static_assert(offsetof(ModuleQueue, lock) == 0x48);

struct StreamOption {
    std::uint64_t size;
    char name[64];
    std::uint32_t flags;
    std::uint32_t num_blocks;
    std::uint32_t buffer_size_1;
    std::uint32_t reserved1;
    std::uint32_t buffer_size_2;
    std::uint32_t reserved2;
    std::uint32_t buffer_size_3;
    std::uint32_t reserved3;
    float default_param;
    std::uint32_t reserved4;
    std::uint8_t reserved_tail[24];
};

constexpr int InvalidOutAddress = static_cast<int>(0x804a8010u);
constexpr int InvalidOutSize = static_cast<int>(0x804a8011u);
constexpr int InvalidOptionSize = static_cast<int>(0x804a8013u);
constexpr int InvalidBufferInfo = static_cast<int>(0x804a8020u);
constexpr int InvalidBufferSize = static_cast<int>(0x804a8021u);
constexpr int InvalidBufferAllocator = static_cast<int>(0x804a8023u);
constexpr int InvalidStreamCommands = static_cast<int>(0x804a8030u);
constexpr int InvalidStreamQueryId = static_cast<int>(0x804a8031u);
constexpr int InvalidSampleRate = static_cast<int>(0x804a8051u);
constexpr int InvalidNumBlocks = static_cast<int>(0x804a8053u);
constexpr int NullStreamBlockPtr = static_cast<int>(0x804a8055u);
constexpr int InvalidSystemHandle = static_cast<int>(0x804a8201u);
constexpr int InvalidRackHandle = static_cast<int>(0x804a8202u);
constexpr int InvalidStreamHandle = static_cast<int>(0x804a8204u);
constexpr int InvalidRackModuleIndex = static_cast<int>(0x804a8256u);
constexpr int InvalidRackQueryId = static_cast<int>(0x804a8304u);
constexpr int InvalidNumGrainSamples = static_cast<int>(0x804a8310u);
constexpr int InvalidParamId = static_cast<int>(0x804a835au);
constexpr int InvalidSystemQueryId = static_cast<int>(0x804a835bu);
constexpr int InvalidStreamStateCmd = static_cast<int>(0x804a8400u);
constexpr int InvalidStreamCmdId = static_cast<int>(0x804a8401u);
constexpr int StreamBufSize3Zero = static_cast<int>(0x804a8402u);
constexpr int StreamBufSize1Zero = static_cast<int>(0x804a8403u);
constexpr int StreamBufSize2Zero = static_cast<int>(0x804a8404u);
constexpr int SystemIndexRange = static_cast<int>(0x804a8410u);

static int APS5_VABI TestBufferAllocHandler(Ngs2ContextBufferInfo*) {
    return 0;
}

void AssertThrows(auto&& func) {
    bool threw = false;
    try {
        func();
    } catch (const std::exception&) {
        threw = true;
    }
    Require(threw);
}

void TestSystemCommandsAndQueries() {
    Require(sceNgs2SystemRunCommands(0xdead, nullptr, 0) == InvalidSystemHandle);
    Require(sceNgs2SystemQueryInfo(0xdead, 0xf04000, nullptr, 0) == InvalidSystemHandle);

    const auto system = CreateSystem();

    Require(sceNgs2SystemRunCommands(system, nullptr, 0) == SCE_NGS2_OK);
    Require(sceNgs2SystemRunCommands(system, reinterpret_cast<const void*>(0x10), 1) == InvalidOutAddress);
    CommandRecord hugeCmd{};
    hugeCmd.id = 0xf00000;
    Require(sceNgs2SystemRunCommands(system, &hugeCmd, 0x1000000000000000ULL) == InvalidOutAddress);
    Require(sceNgs2SystemRunCommands(system, &hugeCmd, 0x100000000000ULL) == InvalidOutAddress);

    CommandRecord badCmd{};
    badCmd.id = 0x123456;
    Require(sceNgs2SystemRunCommands(system, &badCmd, 1) == InvalidParamId);

    CommandRecord badRateCmd{};
    badRateCmd.id = 0xf00004;
    badRateCmd.value.u32 = 47999;
    Require(sceNgs2SystemRunCommands(system, &badRateCmd, 1) == InvalidSampleRate);

    CommandRecord badGrainCmd{};
    badGrainCmd.id = 0xf00005;
    badGrainCmd.value.u32 = 63;
    Require(sceNgs2SystemRunCommands(system, &badGrainCmd, 1) == InvalidNumGrainSamples);

    CommandRecord badSlotCmd{};
    badSlotCmd.id = (32u << 24) | 0xf00003;
    Require(sceNgs2SystemRunCommands(system, &badSlotCmd, 1) == SystemIndexRange);

    CommandRecord badPtrCmd{};
    badPtrCmd.id = (3u << 24) | 0xf00003;
    badPtrCmd.value.ptr = reinterpret_cast<const void*>(0x10);
    Require(sceNgs2SystemRunCommands(system, &badPtrCmd, 1) == InvalidOutAddress);

    std::array<CommandRecord, 2> atomicBatch{};
    atomicBatch[0].id = 0xf00002;
    atomicBatch[0].value.u64 = 0xbeef;
    atomicBatch[1].id = 0xf00004;
    atomicBatch[1].value.u32 = 99999;
    Require(sceNgs2SystemRunCommands(system, atomicBatch.data(), atomicBatch.size()) == InvalidSampleRate);

    std::uint64_t queriedUserData = 0;
    Require(sceNgs2SystemQueryInfo(system, 0xf04001, &queriedUserData, sizeof(queriedUserData)) == SCE_NGS2_OK);
    Require(queriedUserData == 0);
    Require(sceNgs2SystemQueryInfo(system, 0xf04001, reinterpret_cast<void*>(0x10), sizeof(queriedUserData)) == InvalidOutAddress);

    std::array<CommandRecord, 4> goodBatch{};
    goodBatch[0].id = 0xf00000;
    goodBatch[1].id = 0xf00001;
    goodBatch[2].id = 0xf00002;
    goodBatch[2].value.u64 = 0x1234567890abcdefULL;
    goodBatch[3].id = 0xf00004;
    goodBatch[3].value.u32 = 48000;
    Require(sceNgs2SystemRunCommands(system, goodBatch.data(), goodBatch.size()) == SCE_NGS2_OK);

    queriedUserData = 0;
    Require(sceNgs2SystemQueryInfo(system, 0xf04001, &queriedUserData, 4) == InvalidOutSize);
    Require(sceNgs2SystemQueryInfo(system, 0xf04001, nullptr, sizeof(queriedUserData)) == InvalidOutAddress);
    Require(sceNgs2SystemQueryInfo(system, 0xf04001, &queriedUserData, sizeof(queriedUserData)) == SCE_NGS2_OK);
    Require(queriedUserData == 0x1234567890abcdefULL);

    Ngs2SystemInfo sysInfo{};
    Require(sceNgs2SystemQueryInfo(system, 0xf04000, nullptr, sizeof(sysInfo)) == InvalidOutAddress);
    Require(sceNgs2SystemQueryInfo(system, 0xf04000, &sysInfo, 0x50) == InvalidOutSize);
    Require(sceNgs2SystemQueryInfo(system, 0xf04000, &sysInfo, sizeof(sysInfo)) == SCE_NGS2_OK);
    Require(sysInfo.system_handle == system);
    Require(sysInfo.sample_rate == 48000);

    alignas(8) std::array<std::uint8_t, 24> slotPayload{};
    for (std::size_t i = 0; i < slotPayload.size(); ++i) {
        slotPayload[i] = static_cast<std::uint8_t>(i + 1);
    }
    CommandRecord slotCmd{};
    slotCmd.id = (3u << 24) | 0xf00003;
    slotCmd.value.ptr = slotPayload.data();
    Require(sceNgs2SystemRunCommands(system, &slotCmd, 1) == SCE_NGS2_OK);

    std::array<std::uint8_t, 24> slotReadback{};
    Require(sceNgs2SystemQueryInfo(system, (35u << 24) | 0xf04002, slotReadback.data(), sizeof(slotReadback)) == SystemIndexRange);
    Require(sceNgs2SystemQueryInfo(system, (3u << 24) | 0xf04002, nullptr, sizeof(slotReadback)) == InvalidOutAddress);
    Require(sceNgs2SystemQueryInfo(system, (3u << 24) | 0xf04002, slotReadback.data(), 16) == InvalidOutSize);
    Require(sceNgs2SystemQueryInfo(system, (3u << 24) | 0xf04002, reinterpret_cast<void*>(0x10), sizeof(slotReadback)) == InvalidOutAddress);
    Require(sceNgs2SystemQueryInfo(system, (3u << 24) | 0xf04002, slotReadback.data(), sizeof(slotReadback)) == SCE_NGS2_OK);
    Require(std::memcmp(slotReadback.data(), slotPayload.data(), sizeof(slotReadback)) == 0);

    CommandRecord clearNullCmd{};
    clearNullCmd.id = (3u << 24) | 0xf00003;
    clearNullCmd.value.ptr = nullptr;
    Require(sceNgs2SystemRunCommands(system, &clearNullCmd, 1) == SCE_NGS2_OK);
    Require(sceNgs2SystemQueryInfo(system, (3u << 24) | 0xf04002, slotReadback.data(), sizeof(slotReadback)) == SCE_NGS2_OK);
    std::array<std::uint8_t, 24> zeroSlot{};
    Require(std::memcmp(slotReadback.data(), zeroSlot.data(), sizeof(slotReadback)) == 0);

    Require(sceNgs2SystemRunCommands(system, &slotCmd, 1) == SCE_NGS2_OK);
    Require(sceNgs2SystemQueryInfo(system, (3u << 24) | 0xf04002, slotReadback.data(), sizeof(slotReadback)) == SCE_NGS2_OK);
    Require(std::memcmp(slotReadback.data(), slotPayload.data(), sizeof(slotReadback)) == 0);

    alignas(8) std::array<std::uint8_t, 24> zeroPayload{};
    CommandRecord clearZeroCmd{};
    clearZeroCmd.id = (3u << 24) | 0xf00003;
    clearZeroCmd.value.ptr = zeroPayload.data();
    Require(sceNgs2SystemRunCommands(system, &clearZeroCmd, 1) == SCE_NGS2_OK);
    Require(sceNgs2SystemQueryInfo(system, (3u << 24) | 0xf04002, slotReadback.data(), sizeof(slotReadback)) == SCE_NGS2_OK);
    Require(std::memcmp(slotReadback.data(), zeroSlot.data(), sizeof(slotReadback)) == 0);

    CommandRecord paramCmd{};
    paramCmd.id = 0xf00006;
    paramCmd.value.f = 3.14159f;
    Require(sceNgs2SystemRunCommands(system, &paramCmd, 1) == SCE_NGS2_OK);

    const auto otherSystem = CreateSystem();
    std::array<std::uint8_t, 24> otherSlotReadback{};
    Require(sceNgs2SystemQueryInfo(otherSystem, (3u << 24) | 0xf04002, otherSlotReadback.data(), sizeof(otherSlotReadback)) == SCE_NGS2_OK);
    Require(std::memcmp(otherSlotReadback.data(), zeroSlot.data(), sizeof(otherSlotReadback)) == 0);
    Require(sceNgs2SystemDestroy(otherSystem, nullptr) == SCE_NGS2_OK);

    const auto rack = CreateRack(system, SCE_NGS2_RACK_ID_REVERB);
    uintptr_t rackHandles[4] = {};
    Require(sceNgs2SystemQueryInfo(system, 0xf04003, nullptr, 8) == InvalidOutAddress);
    Require(sceNgs2SystemQueryInfo(system, 0xf04003, reinterpret_cast<void*>(0x10), 8) == InvalidOutAddress);
    const int rackCount = sceNgs2SystemQueryInfo(system, 0xf04003, rackHandles, sizeof(rackHandles));
    Require(rackCount == 1);
    Require(rackHandles[0] == rack);

    AssertThrows([&] { sceNgs2SystemQueryInfo(system, 0xf04004, nullptr, 0); });
    AssertThrows([&] { sceNgs2SystemQueryInfo(system, 0xf04070, nullptr, 0); });
    Require(sceNgs2SystemQueryInfo(system, 0xdeadbeef, nullptr, 0) == InvalidSystemQueryId);

    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

void TestRackCommandsAndQueries() {
    Require(sceNgs2RackRunCommands(0xdead, nullptr, 0) == InvalidRackHandle);
    Require(sceNgs2RackQueryInfo(0xdead, 0xf14000, nullptr, 0) == InvalidRackHandle);

    const auto system = CreateSystem();
    const auto rack = CreateRack(system, SCE_NGS2_RACK_ID_REVERB);

    Require(sceNgs2RackRunCommands(rack, nullptr, 0) == SCE_NGS2_OK);
    Require(sceNgs2RackRunCommands(rack, reinterpret_cast<const void*>(0x10), 1) == InvalidOutAddress);
    CommandRecord hugeRackCmd{};
    hugeRackCmd.id = 0xf10000;
    Require(sceNgs2RackRunCommands(rack, &hugeRackCmd, 0x1000000000000000ULL) == InvalidOutAddress);
    Require(sceNgs2RackRunCommands(rack, &hugeRackCmd, 0x100000000000ULL) == InvalidOutAddress);

    CommandRecord badRackCmd{};
    badRackCmd.id = 0xf00000;
    Require(sceNgs2RackRunCommands(rack, &badRackCmd, 1) == InvalidParamId);

    std::array<CommandRecord, 3> goodRackBatch{};
    goodRackBatch[0].id = 0xf10000;
    goodRackBatch[1].id = 0xf10001;
    goodRackBatch[2].id = 0xf10002;
    goodRackBatch[2].value.u64 = 0xcafebabeULL;
    Require(sceNgs2RackRunCommands(rack, goodRackBatch.data(), goodRackBatch.size()) == SCE_NGS2_OK);

    std::uint64_t rackUserData = 0;
    Require(sceNgs2RackQueryInfo(rack, 0xf14001, &rackUserData, 4) == InvalidOutSize);
    Require(sceNgs2RackQueryInfo(rack, 0xf14001, nullptr, sizeof(rackUserData)) == InvalidOutAddress);
    Require(sceNgs2RackQueryInfo(rack, 0xf14001, reinterpret_cast<void*>(0x10), sizeof(rackUserData)) == InvalidOutAddress);
    Require(sceNgs2RackQueryInfo(rack, 0xf14001, &rackUserData, sizeof(rackUserData)) == SCE_NGS2_OK);
    Require(rackUserData == 0xcafebabeULL);

    Ngs2RackInfo rackInfo{};
    Require(sceNgs2RackQueryInfo(rack, 0xf14000, nullptr, sizeof(rackInfo)) == InvalidOutAddress);
    Require(sceNgs2RackQueryInfo(rack, 0xf14000, &rackInfo, 0x20) == InvalidOutSize);
    Require(sceNgs2RackQueryInfo(rack, 0xf14000, &rackInfo, sizeof(rackInfo)) == SCE_NGS2_OK);

    std::array<std::uint8_t, 32> modRecord{};
    Require(sceNgs2RackQueryInfo(rack, (5u << 24) | 0xf14002, modRecord.data(), sizeof(modRecord)) == InvalidRackModuleIndex);
    AssertThrows([&] { sceNgs2RackQueryInfo(rack, 0xf14070, nullptr, 0); });
    Require(sceNgs2RackQueryInfo(rack, 0x99999999, nullptr, 0) == InvalidRackQueryId);

    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

void TestStreamExports() {
    Require(sceNgs2StreamResetOption(nullptr) == InvalidOutAddress);
    Require(sceNgs2StreamResetOption(reinterpret_cast<void*>(0x10)) == InvalidOutAddress);
    StreamOption opt{};
    Require(sceNgs2StreamResetOption(&opt) == SCE_NGS2_OK);
    Require(opt.size == sizeof(StreamOption));
    Require(opt.num_blocks == 4);
    Require(opt.buffer_size_1 == 0x100);
    Require(opt.buffer_size_2 == 0x10);
    Require(opt.buffer_size_3 == 0x10000);
    Require(opt.default_param == 0.5f);

    Require(sceNgs2StreamQueryBufferSize(&opt, nullptr) == InvalidOutAddress);
    Require(sceNgs2StreamQueryBufferSize(&opt, reinterpret_cast<void*>(0x10)) == InvalidOutAddress);

    Ngs2ContextBufferInfo bufInfo{};
    Require(sceNgs2StreamQueryBufferSize(nullptr, &bufInfo) == SCE_NGS2_OK);
    Require(bufInfo.host_buffer_size == 0x106c0ULL);
    Require(sceNgs2StreamQueryBufferSize(reinterpret_cast<const void*>(0x10), &bufInfo) == InvalidOptionSize);

    StreamOption badBlocks = opt;
    badBlocks.num_blocks = 0;
    Require(sceNgs2StreamQueryBufferSize(&badBlocks, &bufInfo) == InvalidNumBlocks);
    badBlocks.num_blocks = 33;
    Require(sceNgs2StreamQueryBufferSize(&badBlocks, &bufInfo) == InvalidNumBlocks);

    StreamOption badSize3 = opt;
    badSize3.buffer_size_3 = 0;
    Require(sceNgs2StreamQueryBufferSize(&badSize3, &bufInfo) == StreamBufSize3Zero);

    StreamOption badSize1 = opt;
    badSize1.buffer_size_1 = 0;
    Require(sceNgs2StreamQueryBufferSize(&badSize1, &bufInfo) == StreamBufSize1Zero);

    StreamOption badSize2 = opt;
    badSize2.buffer_size_2 = 0;
    Require(sceNgs2StreamQueryBufferSize(&badSize2, &bufInfo) == StreamBufSize2Zero);

    StreamOption badOptSize = opt;
    badOptSize.size = 0x80;
    Require(sceNgs2StreamQueryBufferSize(&badOptSize, &bufInfo) == InvalidOptionSize);

    const auto system = CreateSystem();
    uintptr_t streamHandle = 0;

    Require(sceNgs2StreamCreate(system, &opt, nullptr, &streamHandle) == InvalidBufferInfo);
    Require(sceNgs2StreamCreate(system, &opt, reinterpret_cast<const void*>(0x10), &streamHandle) == InvalidBufferInfo);
    Ngs2ContextBufferInfo emptyHost{};
    Require(sceNgs2StreamCreate(system, &opt, &emptyHost, &streamHandle) == InvalidBufferInfo);
    bufInfo.host_buffer = reinterpret_cast<void*>(0x1000);
    bufInfo.host_buffer_size = 0x106c0;
    Require(sceNgs2StreamCreate(system, reinterpret_cast<const void*>(0x10), &bufInfo, &streamHandle) == InvalidOptionSize);
    Require(sceNgs2StreamCreate(system, &opt, &bufInfo, nullptr) == InvalidOutAddress);
    Ngs2ContextBufferInfo shortBuffer = bufInfo;
    shortBuffer.host_buffer_size = 0x106bf;
    Require(sceNgs2StreamCreate(0xdead, &opt, &shortBuffer, &streamHandle) == InvalidBufferSize);
    Require(sceNgs2StreamCreate(system, &badBlocks, &shortBuffer, &streamHandle) == InvalidNumBlocks);
    StreamOption guarded = opt;
    guarded.flags = 0x80000000u;
    Require(sceNgs2StreamCreate(system, &guarded, &bufInfo, &streamHandle) == InvalidBufferSize);
    Require(sceNgs2StreamCreate(0xdead, &opt, &bufInfo, &streamHandle) == InvalidSystemHandle);
    AssertThrows([&] { sceNgs2StreamCreate(system, &opt, &bufInfo, &streamHandle); });

    Ngs2BufferAllocator alloc{};
    Require(sceNgs2StreamCreateWithAllocator(system, &opt, nullptr, &streamHandle) == InvalidBufferAllocator);
    Require(sceNgs2StreamCreateWithAllocator(system, &opt, reinterpret_cast<const void*>(0x10), &streamHandle) == InvalidBufferAllocator);
    Require(sceNgs2StreamCreateWithAllocator(system, &opt, &alloc, &streamHandle) == InvalidBufferAllocator);
    alloc.alloc_handler = &TestBufferAllocHandler;
    Require(sceNgs2StreamCreateWithAllocator(system, reinterpret_cast<const void*>(0x10), &alloc, &streamHandle) == InvalidOptionSize);
    Require(sceNgs2StreamCreateWithAllocator(system, &opt, &alloc, nullptr) == InvalidOutAddress);
    Require(sceNgs2StreamCreateWithAllocator(0xdead, &opt, &alloc, &streamHandle) == InvalidSystemHandle);
    AssertThrows([&] { sceNgs2StreamCreateWithAllocator(system, &opt, &alloc, &streamHandle); });

    Require(sceNgs2StreamDestroy(0, nullptr) == InvalidStreamHandle);
    Require(sceNgs2StreamDestroy(0x100, nullptr) == InvalidStreamHandle);
    Require(sceNgs2StreamDestroy(0, reinterpret_cast<void*>(0x10)) == InvalidStreamHandle);
    Require(sceNgs2StreamDestroy(system, nullptr) == InvalidStreamHandle);
    const auto reverbRack = CreateRack(system, SCE_NGS2_RACK_ID_REVERB);
    Require(sceNgs2StreamDestroy(reverbRack, nullptr) == InvalidStreamHandle);
    Require(sceNgs2RackDestroy(reverbRack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2StreamRunCommands(0, nullptr, 0) == InvalidStreamHandle);
    Require(sceNgs2StreamRunCommands(0x100, nullptr, 0) == InvalidStreamHandle);
    Require(sceNgs2StreamRunCommands(0x100, reinterpret_cast<const void*>(0x10), 1) == InvalidStreamHandle);
    Require(sceNgs2StreamQueryInfo(0, 0xf24001, nullptr, 0) == InvalidStreamHandle);
    Require(sceNgs2StreamQueryInfo(0x100, 0x99999999, nullptr, 0) == InvalidStreamHandle);

    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

void TestModuleEnumerations() {
    void* configTable[4] = {};
    AssertThrows([&] { sceNgs2ModuleEnumConfigs(configTable, 4); });
    Require(sceNgs2ModuleArrayEnumItems(nullptr, nullptr, 0) == 0);
    Require(sceNgs2ModuleArrayEnumItems(reinterpret_cast<const void*>(0x10), nullptr, 0) == 0);
    Require(sceNgs2ModuleQueueEnumItems(nullptr, nullptr, 0) == 0);
    Require(sceNgs2ModuleQueueEnumItems(reinterpret_cast<const void*>(0x10), nullptr, 0) == 0);

    ModuleQueue queue{};
    const std::uint32_t queueItems[] = {0x11111111, 0x22222222, 0x33333333, 0x44444444};
    queue.rings[0].buffer = queueItems;
    queue.rings[0].count = 3;
    queue.rings[0].first = 3;
    queue.itemSize = sizeof(queueItems[0]);
    queue.ringLength = 4;
    std::uint32_t queueOutput[4] = {};
    Require(sceNgs2ModuleQueueEnumItems(&queue, queueOutput, 3) == 3);
    Require(queueOutput[0] == queueItems[3]);
    Require(queueOutput[1] == queueItems[0]);
    Require(queueOutput[2] == queueItems[1]);
    Require(queueOutput[3] == 0);
    Require(queue.lock == 0);
    queueOutput[0] = queueOutput[1] = queueOutput[2] = queueOutput[3] = 0;
    Require(sceNgs2ModuleQueueEnumItems(&queue, queueOutput, 2) == 3);
    Require(queueOutput[0] == queueItems[3]);
    Require(queueOutput[1] == queueItems[0]);
    Require(queueOutput[2] == 0);
    Require(queueOutput[3] == 0);
    queue.currentRing = 1;
    queue.rings[1] = queue.rings[0];
    queueOutput[0] = queueOutput[1] = queueOutput[2] = 0;
    Require(sceNgs2ModuleQueueEnumItems(&queue, queueOutput, 0) == 3);
    Require(queueOutput[0] == 0);
    Require(sceNgs2ModuleQueueEnumItems(&queue, queueOutput, 3) == 3);
    Require(queueOutput[0] == queueItems[3]);
    Require(queueOutput[1] == queueItems[0]);
    Require(queueOutput[2] == queueItems[1]);
    Require(sceNgs2ModuleQueueEnumItems(&queue, reinterpret_cast<void*>(0x10), 1) == 3);
    Require(queue.lock == 0);

    alignas(8) std::uint8_t arrayData[64] = {};
    const std::uint32_t itemSize = 4;
    const std::uint32_t count = 3;
    const std::uint8_t flag = 1;
    arrayData[8] = flag;
    std::memcpy(arrayData + 0xc, &itemSize, sizeof(itemSize));
    std::memcpy(arrayData + 0x14 + 4 * flag, &count, sizeof(count));
    const std::uint32_t sampleVal1 = 0x11111111;
    const std::uint32_t sampleVal2 = 0x22222222;
    const std::uint32_t sampleVal3 = 0x33333333;
    std::memcpy(arrayData + 0x20, &sampleVal1, 4);
    std::memcpy(arrayData + 0x24, &sampleVal2, 4);
    std::memcpy(arrayData + 0x28, &sampleVal3, 4);

    std::uint32_t outputItems[4] = {};
    const int enumerated = sceNgs2ModuleArrayEnumItems(arrayData, outputItems, 2);
    Require(enumerated == 3);
    Require(outputItems[0] == sampleVal1);
    Require(outputItems[1] == sampleVal2);
    Require(outputItems[2] == 0);

    alignas(8) std::uint8_t oversizedArrayData[64] = {};
    const std::uint32_t oversizedItemSize = 0xFFFFFFFFu;
    const std::uint32_t oversizedCount = 0xFFFFFFFFu;
    oversizedArrayData[8] = 1;
    std::memcpy(oversizedArrayData + 0xc, &oversizedItemSize, sizeof(oversizedItemSize));
    std::memcpy(oversizedArrayData + 0x14 + 4, &oversizedCount, sizeof(oversizedCount));
    std::uint32_t oversizedOutput[4] = {};
    Require(sceNgs2ModuleArrayEnumItems(oversizedArrayData, oversizedOutput, 0xFFFFFFFFu) ==
            static_cast<int>(oversizedCount));
    Require(oversizedOutput[0] == 0);
}

#if defined(__linux__)
int ExhaustFileDescriptors() {
    std::vector<int> open;
    DIR* dir = opendir("/proc/self/fd");
    if (dir == nullptr) return 1;
    const int self = dirfd(dir);
    while (const dirent* entry = readdir(dir)) {
        if (entry->d_name[0] == '.') continue;
        const int fd = std::atoi(entry->d_name);
        if (fd >= 0 && fd != self) open.push_back(fd);
    }
    closedir(dir);
    int maxFd = 0;
    for (const int fd : open) {
        if (fd > maxFd) maxFd = fd;
    }
    for (int fd = 0; fd <= maxFd; ++fd) {
        bool present = false;
        for (const int used : open) {
            if (used == fd) {
                present = true;
                break;
            }
        }
        if (!present) {
            const int duped = dup(0);
            if (duped < 0 || duped != fd) return 2;
        }
    }
    struct rlimit limit {};
    limit.rlim_cur = static_cast<rlim_t>(maxFd + 1);
    limit.rlim_max = static_cast<rlim_t>(maxFd + 1);
    if (setrlimit(RLIMIT_NOFILE, &limit) != 0) return 3;
    errno = 0;
    const int probe = ::open("/proc/self/maps", O_RDONLY);
    if (probe >= 0) {
        close(probe);
        return 4;
    }
    return 0;
}

void TestRunCommandsContainLookupFailure() {
    const auto system = CreateSystem();
    const auto rack = CreateRack(system, SCE_NGS2_RACK_ID_REVERB);

    std::fflush(nullptr);
    const pid_t child = fork();
    Require(child >= 0);
    if (child == 0) {
        const void* const inaccessible = mmap(nullptr, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (inaccessible == MAP_FAILED) _exit(13);
        if (ExhaustFileDescriptors() != 0) _exit(10);
        if (sceNgs2SystemRunCommands(system, inaccessible, 1) != InvalidOutAddress) _exit(11);
        if (sceNgs2RackRunCommands(rack, inaccessible, 1) != InvalidOutAddress) _exit(12);
        _exit(0);
    }

    int status = 0;
    Require(waitpid(child, &status, 0) == child);
    Require(WIFEXITED(status));
    Require(WEXITSTATUS(status) == 0);
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}
#endif

#if defined(__linux__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_LEAK__) && !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
unsigned long VmSizeBytes() {
    std::FILE* file = std::fopen("/proc/self/status", "r");
    if (file == nullptr) return 0;
    char line[256];
    unsigned long kb = 0;
    while (std::fgets(line, sizeof(line), file) != nullptr) {
        if (std::strncmp(line, "VmSize:", 7) == 0) {
            kb = std::strtoul(line + 7, nullptr, 10);
            break;
        }
    }
    std::fclose(file);
    return kb * 1024UL;
}

void TestRunCommandsContainAllocationFailure() {
    const auto system = CreateSystem();
    const auto rack = CreateRack(system, SCE_NGS2_RACK_ID_REVERB);

    std::fflush(nullptr);
    const pid_t child = fork();
    Require(child >= 0);
    if (child == 0) {
        constexpr std::size_t Span = static_cast<std::size_t>(1) << 30;
        void* region = mmap(nullptr, Span, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (region == MAP_FAILED) _exit(10);
        if (!GuestReadable_nid_no_patch(region, Span)) _exit(14);
        struct rlimit limit {};
        limit.rlim_cur = static_cast<rlim_t>(VmSizeBytes() + (32UL << 20));
        limit.rlim_max = limit.rlim_cur;
        if (setrlimit(RLIMIT_AS, &limit) != 0) _exit(11);
        const std::size_t count = Span / sizeof(CommandRecord);
        if (sceNgs2SystemRunCommands(system, region, count) != InvalidOutAddress) _exit(12);
        if (sceNgs2RackRunCommands(rack, region, count) != InvalidOutAddress) _exit(13);
        _exit(0);
    }

    int status = 0;
    Require(waitpid(child, &status, 0) == child);
    Require(WIFEXITED(status));
    Require(WEXITSTATUS(status) == 0);
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}
#endif

}

int main() {
    TestSystemCommandsAndQueries();
    TestRackCommandsAndQueries();
    TestStreamExports();
    TestModuleEnumerations();
#if defined(__linux__)
    TestRunCommandsContainLookupFailure();
#if defined(__linux__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_LEAK__) && !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
    TestRunCommandsContainAllocationFailure();
#endif
#endif
    return 0;
}
