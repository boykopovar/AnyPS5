#include "prx/libSceDepth2/libSceDepth2.hpp"

#include <array>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace {

void Require(bool value) {
    if (!value) std::abort();
}

constexpr int invalidValue = static_cast<int>(0x80BB0000u);
constexpr int invalidOutputProperty = static_cast<int>(0x80BB0002u);
constexpr int invalidInputProperty = static_cast<int>(0x80BB0003u);
constexpr int nonZeroArgument = static_cast<int>(0x80BB0004u);
constexpr int invalidHandle = static_cast<int>(0x80BB0005u);
constexpr int unaligned = static_cast<int>(0x80BB0006u);
constexpr int roiNotSquare = static_cast<int>(0x80BB0007u);
constexpr int invalidSize = static_cast<int>(0x80BB0008u);
constexpr int reservedNotEmpty = static_cast<int>(0x80BB0009u);
constexpr int nullPointer = static_cast<int>(0x80BB000Au);
constexpr int invalidMode = static_cast<int>(0x80BB000Bu);
constexpr int invalidInputResolutionMode1 = static_cast<int>(0x80BB000Cu);
constexpr int roiOutOfRange = static_cast<int>(0x80BB000Du);
constexpr int invalidType = static_cast<int>(0x80BB0012u);
constexpr int memoryTooSmall = static_cast<int>(0x80BB0100u);

void TestQueryMemory() {
    SceDepth2Memory mem{};
    Require(sceDepth2QueryMemory(nullptr, &mem) == nullPointer);

    SceDepth2Param param{};
    Require(sceDepth2QueryMemory(&param, nullptr) == nullPointer);

    SceDepth2Param valid{};
    valid.size = 0x40;
    valid.inputWidth = 320;
    valid.inputHeight = 200;
    valid.outputWidth = 320;
    valid.outputHeight = 200;
    Require(sceDepth2QueryMemory(reinterpret_cast<const SceDepth2Param*>(static_cast<std::uintptr_t>(0x10)), &mem) == nullPointer);
    Require(sceDepth2QueryMemory(&valid, reinterpret_cast<SceDepth2Memory*>(static_cast<std::uintptr_t>(0x10))) == nullPointer);

    param.size = 0x30;
    Require(sceDepth2QueryMemory(&param, &mem) == invalidSize);

    param.size = 0x40;
    param.type = 1;
    Require(sceDepth2QueryMemory(&param, &mem) == invalidType);

    param.type = 0;
    param.mode = 2;
    Require(sceDepth2QueryMemory(&param, &mem) == invalidMode);

    param.mode = 0;
    param.inputWidth = 100;
    param.inputHeight = 100;
    Require(sceDepth2QueryMemory(&param, &mem) == invalidMode);

    param.inputWidth = 1280;
    param.inputHeight = 800;
    Require(sceDepth2QueryMemory(&param, &mem) == invalidMode);

    param.mode = 1;
    Require(sceDepth2QueryMemory(&param, &mem) == invalidInputResolutionMode1);

    param.mode = 0;
    param.type = 3;
    param.inputWidth = 1280;
    param.inputHeight = 800;
    param.unknown0c = 2;
    Require(sceDepth2QueryMemory(&param, &mem) == invalidInputProperty);

    param.unknown0c = 0;
    param.outputWidth = 100;
    param.outputHeight = 100;
    Require(sceDepth2QueryMemory(&param, &mem) == invalidMode);

    param.outputWidth = 320;
    param.outputHeight = 200;
    param.unknown18 = 2;
    Require(sceDepth2QueryMemory(&param, &mem) == invalidOutputProperty);

    param.unknown18 = 1;
    param.reserved20 = 1;
    Require(sceDepth2QueryMemory(&param, &mem) == reservedNotEmpty);

    param.reserved20 = 0;
    param.reserved24 = 1;
    Require(sceDepth2QueryMemory(&param, &mem) == reservedNotEmpty);

    param.reserved24 = 0;
    param.unknown30 = 7;
    Require(sceDepth2QueryMemory(&param, &mem) == invalidValue);

    param.unknown30 = 6;
    param.unknown34 = 8;
    Require(sceDepth2QueryMemory(&param, &mem) == invalidValue);

    param.unknown34 = 0;
    mem.size = 0xdeadbeef;
    mem.alignment = 0xdeadbeef;
    Require(sceDepth2QueryMemory(&param, &mem) == 0);
    Require(mem.size == 0x8000000);
    Require(mem.alignment == 0x40000);

    param.type = 0;
    param.inputWidth = 320;
    param.inputHeight = 200;
    param.outputWidth = 320;
    param.outputHeight = 200;
    Require(sceDepth2QueryMemory(&param, &mem) == 0);
    Require(mem.size == 0xc00000);
    Require(mem.alignment == 0x40000);

    param.type = 2;
    param.inputWidth = 640;
    param.inputHeight = 400;
    param.outputWidth = 640;
    param.outputHeight = 400;
    Require(sceDepth2QueryMemory(&param, &mem) == 0);
    Require(mem.size == 0x2000000);
    Require(mem.alignment == 0x40000);

    param.mode = 1;
    param.type = 0;
    param.inputWidth = 480;
    param.inputHeight = 270;
    param.outputWidth = 480;
    param.outputHeight = 270;
    Require(sceDepth2QueryMemory(&param, &mem) == 0);
    Require(mem.size == 0xc00000);
    Require(mem.alignment == 0x40000);

    param.type = 2;
    param.inputWidth = 960;
    param.inputHeight = 540;
    param.outputWidth = 960;
    param.outputHeight = 540;
    Require(sceDepth2QueryMemory(&param, &mem) == 0);
    Require(mem.size == 0x2000000);
    Require(mem.alignment == 0x40000);

    param.type = 4;
    param.inputWidth = 1920;
    param.inputHeight = 1080;
    param.outputWidth = 1920;
    param.outputHeight = 1080;
    Require(sceDepth2QueryMemory(&param, &mem) == 0);
    Require(mem.size == 0x8000000);
    Require(mem.alignment == 0x40000);
}

}

SceDepth2Param ValidParam() {
    SceDepth2Param param{};
    param.size = 0x40;
    param.inputWidth = 320;
    param.inputHeight = 200;
    param.outputWidth = 320;
    param.outputHeight = 200;
    return param;
}

void TestInitialize() {
    const SceDepth2Param valid = ValidParam();
    SceDepth2MemoryBlock block{reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x40000)), 0xc00000};
    Require(sceDepth2Initialize(nullptr, &block) == nullPointer);
    Require(sceDepth2Initialize(reinterpret_cast<const SceDepth2Param*>(static_cast<std::uintptr_t>(0x10)), &block) == nullPointer);
    SceDepth2Param param = valid;
    param.size = 0x3c;
    Require(sceDepth2Initialize(&param, nullptr) == invalidSize);
    param = valid;
    param.type = 1;
    Require(sceDepth2Initialize(&param, &block) == invalidType);
    Require(sceDepth2Initialize(&valid, nullptr) == nullPointer);
    Require(sceDepth2Initialize(&valid, reinterpret_cast<const SceDepth2MemoryBlock*>(static_cast<std::uintptr_t>(0x10))) == nullPointer);
    block.size = 0xbfffff;
    Require(sceDepth2Initialize(&valid, &block) == memoryTooSmall);
    block.base = reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x40100));
    Require(sceDepth2Initialize(&valid, &block) == memoryTooSmall);
    block.size = 0xc00000;
    Require(sceDepth2Initialize(&valid, &block) == unaligned);
    param = valid;
    param.inputWidth = 640;
    param.inputHeight = 400;
    block.base = reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x80000));
    Require(sceDepth2Initialize(&param, &block) == memoryTooSmall);
}

void TestSetRoi() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    for (const std::int32_t handle : std::array<std::int32_t, 6>{-2147483647 - 1, -1, 0, 3, 4, 2147483647}) {
        Require(sceDepth2SetRoi(handle, 0.0f, 0.0f, 0.5f, 0.5f) == invalidHandle);
        Require(sceDepth2SetRoi(handle, 0.0f, 0.0f, 1.0f, 1.0f) == invalidHandle);
        Require(sceDepth2SetRoi(handle, 0.25f, 0.5f, 0.75f, 1.0f) == invalidHandle);
        Require(sceDepth2SetRoi(handle, -0.01f, 0.0f, 0.5f, 0.5f) == roiOutOfRange);
        Require(sceDepth2SetRoi(handle, 0.0f, 0.0f, 0.5f, 1.01f) == roiOutOfRange);
        Require(sceDepth2SetRoi(handle, 0.5f, 0.5f, 0.25f, 0.25f) == roiOutOfRange);
        Require(sceDepth2SetRoi(handle, 0.0f, 0.0f, 0.5f, 0.4f) == roiNotSquare);
        Require(sceDepth2SetRoi(handle, nan, 0.0f, 0.5f, 0.5f) == roiNotSquare);
        Require(sceDepth2SetRoi(handle, 0.0f, 0.0f, 0.5f, nan) == roiNotSquare);
    }
}

void TestSetCommand() {
    std::array<std::uint8_t, 0x138> command{};
    const auto put = [&command](std::size_t offset, const auto value) { std::memcpy(command.data() + offset, &value, sizeof(value)); };
    const auto reset = [&] {
        command.fill(0);
        put(0x00, std::uint32_t{0x138});
        put(0x08, std::uint64_t{0x10000});
        put(0x10, std::uint64_t{0x20000});
    };
    for (const std::int32_t handle : std::array<std::int32_t, 5>{-1, 0, 3, 4, 2147483647}) {
        Require(sceDepth2SetCommand(handle, nullptr) == nullPointer);
        Require(sceDepth2SetCommand(handle, reinterpret_cast<const void*>(static_cast<std::uintptr_t>(0x10))) == nullPointer);
        reset();
        put(0x00, std::uint32_t{0x130});
        Require(sceDepth2SetCommand(handle, command.data()) == invalidSize);
        reset();
        Require(sceDepth2SetCommand(handle, command.data()) == invalidHandle);
        put(0x08, std::uint64_t{0});
        Require(sceDepth2SetCommand(handle, command.data()) == nullPointer);
        reset();
        put(0x10, std::uint64_t{0});
        Require(sceDepth2SetCommand(handle, command.data()) == nullPointer);
        reset();
        put(0x10, std::uint64_t{0x20080});
        Require(sceDepth2SetCommand(handle, command.data()) == unaligned);
        reset();
        put(0x28, std::uint32_t{2});
        Require(sceDepth2SetCommand(handle, command.data()) == invalidValue);
        reset();
        put(0x28, std::uint32_t{1});
        Require(sceDepth2SetCommand(handle, command.data()) == invalidHandle);
        reset();
        put(0x128, 1.0f);
        Require(sceDepth2SetCommand(handle, command.data()) == reservedNotEmpty);
        reset();
        put(0x12c, std::numeric_limits<float>::quiet_NaN());
        Require(sceDepth2SetCommand(handle, command.data()) == reservedNotEmpty);
        reset();
        put(0x128, -0.0f);
        Require(sceDepth2SetCommand(handle, command.data()) == invalidHandle);
        reset();
        put(0x134, std::uint32_t{1});
        Require(sceDepth2SetCommand(handle, command.data()) == reservedNotEmpty);
        reset();
        put(0x20, std::uint64_t{1});
        Require(sceDepth2SetCommand(handle, command.data()) == reservedNotEmpty);
        reset();
        put(0x28, std::uint32_t{2});
        put(0x20, std::uint64_t{1});
        Require(sceDepth2SetCommand(handle, command.data()) == invalidValue);
    }
}

int main() {
    TestQueryMemory();
    TestInitialize();
    TestSetRoi();
    TestSetCommand();
    std::array<std::uint8_t, 64> buffer{};
    for (const std::int32_t handle : std::array<std::int32_t, 7>{-2147483647 - 1, -1, 0, 1, 3, 4, 2147483647}) {
        Require(sceDepth2Submit(handle) == invalidHandle);
        Require(sceDepth2Terminate(handle) == invalidHandle);
        Require(sceDepth2SaveInternalBuffers(handle) == invalidHandle);
        Require(sceDepth2SetCameraFactoryCalibrationData(handle) == invalidHandle);
        Require(sceDepth2WaitAndExecutePostProcess(handle) == invalidHandle);
        Require(sceDepth2GetImage(handle, 0, buffer.data(), 0) == invalidHandle);
        Require(sceDepth2GetImage(handle, 1, nullptr, 0) == nonZeroArgument);
        Require(sceDepth2GetImage(handle, 0, nullptr, 0) == nullPointer);
        Require(libSceDepth2Unknown_tLM3AwtzaHs_nid_no_patch(handle, buffer.data(), 0) == invalidHandle);
        Require(libSceDepth2Unknown_tLM3AwtzaHs_nid_no_patch(handle, nullptr, -1) == nullPointer);
        Require(libSceDepth2Unknown_tLM3AwtzaHs_nid_no_patch(handle, buffer.data(), -1) == invalidValue);
    }
    return 0;
}
