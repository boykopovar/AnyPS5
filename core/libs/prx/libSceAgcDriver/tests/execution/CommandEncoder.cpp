#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Graphics/include/CommandEncoder.hpp"
#include "prx/libSceAgcDriver/tests/AllocationFailure.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <csignal>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <new>
#include <optional>
#include <memory>
#include <mutex>
#include <random>
#include <source_location>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <type_traits>
#include <vector>

namespace {

using AgcDriver::Graphics::CommandEncoder;
using AgcDriver::Graphics::DeviceFunctions;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::mutex logMutex;
std::map<VkCommandBuffer, std::vector<std::string>> recorded;

void Log(VkCommandBuffer commands, std::string text) {
    std::lock_guard lock(logMutex);
    recorded[commands].push_back(std::move(text));
}

template<typename T>
std::uint64_t Raw(T handle) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(handle));
}

template<typename T>
T Handle(std::uint64_t value) {
    if constexpr (std::is_pointer_v<T>) return reinterpret_cast<T>(static_cast<std::uintptr_t>(value));
    else return static_cast<T>(value);
}

VKAPI_ATTR void VKAPI_CALL FakeDraw(VkCommandBuffer commands, std::uint32_t vertices, std::uint32_t instances, std::uint32_t firstVertex, std::uint32_t firstInstance) {
    Log(commands, "draw " + std::to_string(vertices) + " " + std::to_string(instances) + " " + std::to_string(firstVertex) + " " + std::to_string(firstInstance));
}

VKAPI_ATTR void VKAPI_CALL FakeBindPipeline(VkCommandBuffer commands, VkPipelineBindPoint point, VkPipeline pipeline) {
    Log(commands, "pipeline " + std::to_string(point) + " " + std::to_string(Raw(pipeline)));
}

VKAPI_ATTR void VKAPI_CALL FakeSetViewport(VkCommandBuffer commands, std::uint32_t first, std::uint32_t count, const VkViewport* viewports) {
    std::string text = "viewport " + std::to_string(first);
    for (std::uint32_t index = 0; index < count; ++index) text += " " + std::to_string(viewports[index].x) + "," + std::to_string(viewports[index].width);
    Log(commands, text);
}

VKAPI_ATTR void VKAPI_CALL FakeSetColorWriteMask(VkCommandBuffer commands, std::uint32_t first, std::uint32_t count, const VkColorComponentFlags* masks) {
    std::string text = "mask " + std::to_string(first);
    for (std::uint32_t index = 0; index < count; ++index) text += " " + std::to_string(masks[index]);
    Log(commands, text);
}

VKAPI_ATTR void VKAPI_CALL FakeSetDepthBias2(VkCommandBuffer commands, const VkDepthBiasInfoEXT* info) {
    std::string text = "bias " + std::to_string(static_cast<int>(info->depthBiasConstantFactor)) + " " + std::to_string(static_cast<int>(info->depthBiasClamp)) + " " + std::to_string(static_cast<int>(info->depthBiasSlopeFactor));
    if (const auto* representation = static_cast<const VkDepthBiasRepresentationInfoEXT*>(info->pNext); representation != nullptr) text += " as " + std::to_string(representation->depthBiasRepresentation) + " exact " + std::to_string(representation->depthBiasExact);
    Log(commands, text);
}

VKAPI_ATTR void VKAPI_CALL FakePushConstants(VkCommandBuffer commands, VkPipelineLayout layout, VkShaderStageFlags stages, std::uint32_t offset, std::uint32_t size, const void* values) {
    std::string text = "push " + std::to_string(Raw(layout)) + " " + std::to_string(stages) + " " + std::to_string(offset);
    for (std::uint32_t index = 0; index < size; ++index) text += " " + std::to_string(static_cast<const std::uint8_t*>(values)[index]);
    Log(commands, text);
}

VKAPI_ATTR void VKAPI_CALL FakeBindDescriptorSets(VkCommandBuffer commands, VkPipelineBindPoint point, VkPipelineLayout layout, std::uint32_t first, std::uint32_t count, const VkDescriptorSet* sets, std::uint32_t offsets, const std::uint32_t* dynamicOffsets) {
    std::string text = "sets " + std::to_string(point) + " " + std::to_string(Raw(layout)) + " " + std::to_string(first);
    for (std::uint32_t index = 0; index < count; ++index) text += " " + std::to_string(Raw(sets[index]));
    for (std::uint32_t index = 0; index < offsets; ++index) text += " +" + std::to_string(dynamicOffsets[index]);
    Log(commands, text);
}

VKAPI_ATTR void VKAPI_CALL FakePipelineBarrier(VkCommandBuffer commands, VkPipelineStageFlags source, VkPipelineStageFlags destination, VkDependencyFlags, std::uint32_t memory, const VkMemoryBarrier* barriers, std::uint32_t, const VkBufferMemoryBarrier*, std::uint32_t, const VkImageMemoryBarrier*) {
    std::string text = "barrier " + std::to_string(source) + " " + std::to_string(destination);
    for (std::uint32_t index = 0; index < memory; ++index) text += " " + std::to_string(barriers[index].srcAccessMask) + (barriers[index].pNext != nullptr ? "+chain" : "");
    Log(commands, text);
}

VKAPI_ATTR void VKAPI_CALL FakeUpdateBuffer(VkCommandBuffer commands, VkBuffer buffer, VkDeviceSize offset, VkDeviceSize size, const void* data) {
    std::string text = "update " + std::to_string(Raw(buffer)) + " " + std::to_string(offset);
    for (VkDeviceSize index = 0; index < size; ++index) text += " " + std::to_string(static_cast<const std::uint8_t*>(data)[index]);
    Log(commands, text);
}

VKAPI_ATTR void VKAPI_CALL FakeBeginRenderPass(VkCommandBuffer commands, const VkRenderPassBeginInfo* info, VkSubpassContents contents) {
    std::string text = "begin " + std::to_string(Raw(info->renderPass)) + " " + std::to_string(contents);
    for (std::uint32_t index = 0; index < info->clearValueCount; ++index) text += " " + std::to_string(info->pClearValues[index].color.uint32[0]);
    Log(commands, text);
}

VKAPI_ATTR void VKAPI_CALL FakeEndRenderPass(VkCommandBuffer commands) {
    Log(commands, "end");
}

VKAPI_ATTR void VKAPI_CALL FakeCopyBuffer(VkCommandBuffer commands, VkBuffer source, VkBuffer destination, std::uint32_t count, const VkBufferCopy* regions) {
    std::string text = "copy " + std::to_string(Raw(source)) + " " + std::to_string(Raw(destination));
    for (std::uint32_t index = 0; index < count; ++index) text += " " + std::to_string(regions[index].srcOffset) + ">" + std::to_string(regions[index].dstOffset) + ":" + std::to_string(regions[index].size);
    Log(commands, text);
}

std::string ImageCopies(std::uint32_t count, const VkBufferImageCopy* regions) {
    std::string text;
    for (std::uint32_t index = 0; index < count; ++index) text += " " + std::to_string(regions[index].bufferOffset) + "@" + std::to_string(regions[index].imageExtent.width) + "x" + std::to_string(regions[index].imageExtent.height);
    return text;
}

VKAPI_ATTR void VKAPI_CALL FakeCopyBufferToImage(VkCommandBuffer commands, VkBuffer source, VkImage destination, VkImageLayout layout, std::uint32_t count, const VkBufferImageCopy* regions) {
    Log(commands, "to-image " + std::to_string(Raw(source)) + " " + std::to_string(Raw(destination)) + " " + std::to_string(layout) + ImageCopies(count, regions));
}

VKAPI_ATTR void VKAPI_CALL FakeCopyImageToBuffer(VkCommandBuffer commands, VkImage source, VkImageLayout layout, VkBuffer destination, std::uint32_t count, const VkBufferImageCopy* regions) {
    Log(commands, "to-buffer " + std::to_string(Raw(source)) + " " + std::to_string(layout) + " " + std::to_string(Raw(destination)) + ImageCopies(count, regions));
}

VKAPI_ATTR void VKAPI_CALL FakeClearColorImage(VkCommandBuffer commands, VkImage image, VkImageLayout layout, const VkClearColorValue* color, std::uint32_t count, const VkImageSubresourceRange* ranges) {
    std::string text = "clear " + std::to_string(Raw(image)) + " " + std::to_string(layout) + " " + std::to_string(color->uint32[0]) + "," + std::to_string(color->uint32[3]);
    for (std::uint32_t index = 0; index < count; ++index) text += " " + std::to_string(ranges[index].baseMipLevel) + "+" + std::to_string(ranges[index].levelCount);
    Log(commands, text);
}

VKAPI_ATTR void VKAPI_CALL FakeBeginQuery(VkCommandBuffer commands, VkQueryPool pool, std::uint32_t query, VkQueryControlFlags flags) {
    Log(commands, "begin-query " + std::to_string(Raw(pool)) + " " + std::to_string(query) + " " + std::to_string(flags));
}

VKAPI_ATTR void VKAPI_CALL FakeEndQuery(VkCommandBuffer commands, VkQueryPool pool, std::uint32_t query) {
    Log(commands, "end-query " + std::to_string(Raw(pool)) + " " + std::to_string(query));
}

VKAPI_ATTR void VKAPI_CALL FakeExecuteCommands(VkCommandBuffer commands, std::uint32_t count, const VkCommandBuffer* buffers) {
    std::string text = "execute";
    for (std::uint32_t index = 0; index < count; ++index) text += " " + std::to_string(Raw(buffers[index]));
    Log(commands, text);
}

DeviceFunctions FakeTable() {
    DeviceFunctions table{};
    table.cmdDraw = &FakeDraw;
    table.cmdBindPipeline = &FakeBindPipeline;
    table.cmdSetViewport = &FakeSetViewport;
    table.cmdSetColorWriteMask = &FakeSetColorWriteMask;
    table.cmdSetDepthBias2 = &FakeSetDepthBias2;
    table.cmdPushConstants = &FakePushConstants;
    table.cmdBindDescriptorSets = &FakeBindDescriptorSets;
    table.cmdPipelineBarrier = &FakePipelineBarrier;
    table.cmdUpdateBuffer = &FakeUpdateBuffer;
    table.cmdBeginRenderPass = &FakeBeginRenderPass;
    table.cmdEndRenderPass = &FakeEndRenderPass;
    table.cmdCopyBuffer = &FakeCopyBuffer;
    table.cmdCopyBufferToImage = &FakeCopyBufferToImage;
    table.cmdCopyImageToBuffer = &FakeCopyImageToBuffer;
    table.cmdClearColorImage = &FakeClearColorImage;
    table.cmdBeginQuery = &FakeBeginQuery;
    table.cmdEndQuery = &FakeEndQuery;
    table.cmdExecuteCommands = &FakeExecuteCommands;
    return table;
}

struct Oracle {
    DeviceFunctions& table;
    std::map<VkCommandBuffer, std::vector<std::string>> expected;

    void call(std::mt19937& random, VkCommandBuffer commands) {
        const auto value = static_cast<std::uint32_t>(random() % 251);
        switch (random() % 10) {
        case 0:
            table.cmdDraw(commands, value, 1, value / 2, 0);
            FakeExpect(commands, "draw " + std::to_string(value) + " 1 " + std::to_string(value / 2) + " 0");
            break;
        case 1:
            CommandEncoder::Unwrap(table.cmdBindPipeline)(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, Handle<VkPipeline>(value + 1));
            FakeExpect(commands, "pipeline 0 " + std::to_string(value + 1));
            break;
        case 2: {
            std::vector<VkViewport> viewports(1 + value % 3);
            std::string text = "viewport 0";
            for (std::size_t index = 0; index < viewports.size(); ++index) {
                viewports[index] = VkViewport{static_cast<float>(value + index), 0.0f, static_cast<float>(index), 1.0f, 0.0f, 1.0f};
                text += " " + std::to_string(viewports[index].x) + "," + std::to_string(viewports[index].width);
            }
            CommandEncoder::Unwrap(table.cmdSetViewport)(commands, 0, static_cast<std::uint32_t>(viewports.size()), viewports.data());
            std::fill(viewports.begin(), viewports.end(), VkViewport{});
            FakeExpect(commands, text);
            break;
        }
        case 3: {
            std::vector<std::uint8_t> bytes(4 * (1 + value % 8));
            std::string text = "push 7 1 0";
            for (std::size_t index = 0; index < bytes.size(); ++index) {
                bytes[index] = static_cast<std::uint8_t>(value + index);
                text += " " + std::to_string(bytes[index]);
            }
            table.cmdPushConstants(commands, Handle<VkPipelineLayout>(7), VK_SHADER_STAGE_VERTEX_BIT, 0, static_cast<std::uint32_t>(bytes.size()), bytes.data());
            std::fill(bytes.begin(), bytes.end(), 0);
            FakeExpect(commands, text);
            break;
        }
        case 4: {
            VkDescriptorSet sets[2]{Handle<VkDescriptorSet>(value + 3), Handle<VkDescriptorSet>(value + 4)};
            std::uint32_t offsets[1]{value * 16};
            const std::uint32_t count = 1 + value % 2;
            const std::uint32_t dynamic = value % 2;
            std::string text = "sets 0 9 1";
            for (std::uint32_t index = 0; index < count; ++index) text += " " + std::to_string(Raw(sets[index]));
            for (std::uint32_t index = 0; index < dynamic; ++index) text += " +" + std::to_string(offsets[index]);
            table.cmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, Handle<VkPipelineLayout>(9), 1, count, sets, dynamic, offsets);
            sets[0] = VK_NULL_HANDLE;
            offsets[0] = 0;
            FakeExpect(commands, text);
            break;
        }
        case 5: {
            VkBaseInStructure link{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr};
            VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER, value % 5 == 0 ? &link : nullptr, value, value + 1};
            table.cmdPipelineBarrier(commands, 1, 2, 0, 1, &barrier, 0, nullptr, 0, nullptr);
            FakeExpect(commands, "barrier 1 2 " + std::to_string(value) + (value % 5 == 0 ? "+chain" : ""));
            break;
        }
        case 6: {
            std::uint8_t bytes[4]{static_cast<std::uint8_t>(value), 1, 2, 3};
            table.cmdUpdateBuffer(commands, Handle<VkBuffer>(5), value * 4, 4, bytes);
            FakeExpect(commands, "update 5 " + std::to_string(value * 4) + " " + std::to_string(bytes[0]) + " 1 2 3");
            break;
        }
        case 7: {
            VkClearValue clears[2]{};
            clears[0].color.uint32[0] = value;
            clears[1].color.uint32[0] = value + 1;
            VkRenderPassBeginInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            info.renderPass = Handle<VkRenderPass>(value + 11);
            info.clearValueCount = value % 3;
            info.pClearValues = clears;
            std::string text = "begin " + std::to_string(value + 11) + " 0";
            for (std::uint32_t index = 0; index < info.clearValueCount; ++index) text += " " + std::to_string(clears[index].color.uint32[0]);
            table.cmdBeginRenderPass(commands, &info, VK_SUBPASS_CONTENTS_INLINE);
            clears[0].color.uint32[0] = 0;
            FakeExpect(commands, text);
            break;
        }
        case 8: {
            VkColorComponentFlags masks[3]{value & 0xfu, (value >> 1) & 0xfu, (value >> 2) & 0xfu};
            const std::uint32_t first = value % 2;
            const std::uint32_t count = 1 + value % 3;
            std::string text = "mask " + std::to_string(first);
            for (std::uint32_t index = 0; index < count; ++index) text += " " + std::to_string(masks[index]);
            CommandEncoder::Unwrap(table.cmdSetColorWriteMask)(commands, first, count, masks);
            std::fill(std::begin(masks), std::end(masks), 0u);
            FakeExpect(commands, text);
            break;
        }
        default:
            table.cmdEndRenderPass(commands);
            FakeExpect(commands, "end");
            break;
        }
    }

    void FakeExpect(VkCommandBuffer commands, std::string text) {
        expected[commands].push_back(std::move(text));
    }
};

void Compare(const std::map<VkCommandBuffer, std::vector<std::string>>& expected, const char* scenario) {
    std::lock_guard lock(logMutex);
    for (const auto& [commands, sequence] : expected) {
        const auto& actual = recorded[commands];
        Require(actual.size() == sequence.size(), std::string(scenario) + ": command buffer " + std::to_string(Raw(commands)) + " recorded " + std::to_string(actual.size()) + " commands, inline records " + std::to_string(sequence.size()));
        for (std::size_t index = 0; index < sequence.size(); ++index) Require(actual[index] == sequence[index], std::string(scenario) + ": command " + std::to_string(index) + " on command buffer " + std::to_string(Raw(commands)) + " is '" + actual[index] + "', inline records '" + sequence[index] + "'");
    }
    for (const auto& [commands, actual] : recorded) Require(expected.contains(commands) || actual.empty(), std::string(scenario) + ": command buffer " + std::to_string(Raw(commands)) + " recorded " + std::to_string(actual.size()) + " commands, inline records none");
}

std::map<VkCommandBuffer, CommandEncoder::Recording>& Recordings() {
    static std::map<VkCommandBuffer, CommandEncoder::Recording> value;
    return value;
}

CommandEncoder::Recording& RecordingOf(VkCommandBuffer commands) {
    return Recordings()[commands];
}

void Reset() {
    std::lock_guard lock(logMutex);
    recorded.clear();
    Recordings().clear();
}

std::size_t Recorded(VkCommandBuffer commands) {
    std::lock_guard lock(logMutex);
    return recorded[commands].size();
}

void CompareRejectsDrawsOnOtherBuffers() {
    const auto expected = Handle<VkCommandBuffer>(0x1c00);
    const auto stray = Handle<VkCommandBuffer>(0x1c80);
    Reset();
    Log(expected, "draw 1 1 0 0");
    Log(stray, "draw 2 1 0 0");
    bool rejected = false;
    try {
        Compare({{expected, {"draw 1 1 0 0"}}}, "a stray draw");
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Require(rejected, "the comparison accepted a draw recorded on a command buffer the program never used");
    Reset();
    Log(expected, "draw 1 1 0 0");
    Recorded(stray);
    Compare({{expected, {"draw 1 1 0 0"}}}, "a command buffer that was only looked up");
}

std::unique_ptr<CommandEncoder> Attached(VkDevice device, DeviceFunctions& table) {
    auto encoder = CommandEncoder::Attach(device, table);
    Require(encoder != nullptr, "no command encoder slot was free");
    return encoder;
}

void RandomProgramRecordsWhatInlineRecords(std::uint32_t seed, bool delays) {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x40);
    std::mt19937 random(seed);
    if (delays) {
        CommandEncoder::SetDelayForTesting([seed]() mutable {
            thread_local std::mt19937 delay(seed * 7 + 1);
            const auto pause = delay() % 4;
            if (pause == 1) std::this_thread::yield();
            if (pause == 2) std::this_thread::sleep_for(std::chrono::microseconds(delay() % 200));
        });
    }
    {
        const auto attached = Attached(device, table);
        auto& encoder = *attached;
        Oracle oracle{table, {}};
        const VkCommandBuffer buffers[2]{Handle<VkCommandBuffer>(0x100), Handle<VkCommandBuffer>(0x200)};
        std::uint32_t depth = 0;
        VkCommandBuffer open = VK_NULL_HANDLE;
        for (std::uint32_t step = 0; step < 20000; ++step) {
            const auto choice = random() % 20;
            if (choice == 0 && depth < 3) {
                if (depth == 0) open = buffers[random() % 2];
                encoder.Open(open, RecordingOf(open));
                ++depth;
            } else if (choice == 1 && depth != 0) {
                encoder.Close();
                --depth;
            } else if (choice == 2) {
                encoder.Quiesce();
            } else if (choice == 3) {
                AgcDriver::Graphics::BeforeCommandLookup(device);
            } else if (choice == 4) {
                encoder.Quiesce();
                const auto commands = buffers[random() % 2];
                encoder.Real().cmdDraw(commands, 1000 + step, 1, 0, 0);
                oracle.FakeExpect(commands, "draw " + std::to_string(1000 + step) + " 1 0 0");
            } else {
                oracle.call(random, buffers[random() % 2]);
            }
        }
        while (depth != 0) {
            encoder.Close();
            --depth;
        }
        encoder.Quiesce();
        Compare(oracle.expected, delays ? "random program with encoder delays" : "random program");
        const auto counts = encoder.Counts();
        Require(counts.commands != 0, "the encoder recorded no command: the windows deferred nothing");
    }
    CommandEncoder::SetDelayForTesting({});
    Require(table.cmdDraw == &FakeDraw, "the device table kept an encoder entry after the encoder was destroyed");
}

// A command the encoder does not interpose runs on the producing thread at once, ahead of everything
// queued before it: a state it sets lands on the wrong draws and races the encoder's own recording.
// Every command of the device table must therefore be replaced, so the next command added to the
// table without an encoder entry fails here instead of in a draw. The three listed members are the
// table's non-command entry points.
void EveryCommandOfTheTableIsInterposed() {
    static_assert(std::is_standard_layout_v<DeviceFunctions> && sizeof(DeviceFunctions) % sizeof(void*) == 0, "the table must be a plain array of entry points");
    constexpr std::size_t entries = sizeof(DeviceFunctions) / sizeof(void*);
    const std::size_t notCommands[]{offsetof(DeviceFunctions, updateDescriptorSets) / sizeof(void*), offsetof(DeviceFunctions, allocateDescriptorSets) / sizeof(void*), offsetof(DeviceFunctions, getFenceStatus) / sizeof(void*), offsetof(DeviceFunctions, createBuffer) / sizeof(void*), offsetof(DeviceFunctions, destroyBuffer) / sizeof(void*), offsetof(DeviceFunctions, getBufferMemoryRequirements) / sizeof(void*), offsetof(DeviceFunctions, bindBufferMemory) / sizeof(void*), offsetof(DeviceFunctions, allocateMemory) / sizeof(void*), offsetof(DeviceFunctions, freeMemory) / sizeof(void*), offsetof(DeviceFunctions, mapMemory) / sizeof(void*), offsetof(DeviceFunctions, unmapMemory) / sizeof(void*)};
    DeviceFunctions table{};
    void* before[entries];
    for (std::size_t index = 0; index < entries; ++index) before[index] = reinterpret_cast<void*>(&FakeDraw);
    std::memcpy(&table, before, sizeof(table));
    {
        const auto attached = Attached(Handle<VkDevice>(0x4f), table);
        void* after[entries];
        std::memcpy(after, &table, sizeof(table));
        for (std::size_t index = 0; index < entries; ++index) {
            const bool command = std::find(std::begin(notCommands), std::end(notCommands), index) == std::end(notCommands);
            Require(!command || after[index] != before[index], "entry " + std::to_string(index) + " of the device table is a command the encoder does not interpose; add it to install() in CommandEncoder.cpp, or list it as a non-command here");
            Require(command || after[index] == before[index], "entry " + std::to_string(index) + " of the device table is not a command but the encoder replaced it");
        }
    }
    Require(std::memcmp(&table, before, sizeof(table)) == 0, "destroying the encoder did not restore the device table");
}

void OtherThreadsRecordDirectlyWhileAWindowIsOpen() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x41);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    const auto mine = Handle<VkCommandBuffer>(0x300);
    const auto theirs = Handle<VkCommandBuffer>(0x400);
    std::map<VkCommandBuffer, std::vector<std::string>> expected;
    std::thread other([&] {
        for (std::uint32_t index = 0; index < 5000; ++index) table.cmdDraw(theirs, index, 2, 0, 0);
    });
    encoder.Open(mine, RecordingOf(mine));
    for (std::uint32_t index = 0; index < 5000; ++index) {
        table.cmdDraw(mine, index, 1, 0, 0);
        expected[mine].push_back("draw " + std::to_string(index) + " 1 0 0");
        expected[theirs].push_back("draw " + std::to_string(index) + " 2 0 0");
    }
    encoder.Close();
    other.join();
    encoder.Quiesce();
    Compare(expected, "another thread's command buffer");
}

void HookDuringUnencodedOpsWaits() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x42);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    const auto commands = Handle<VkCommandBuffer>(0x500);
    std::atomic<bool> release{false};
    CommandEncoder::SetDelayForTesting([&] {
        while (!release.load()) std::this_thread::yield();
    });
    encoder.Open(commands, RecordingOf(commands));
    table.cmdDraw(commands, 1, 1, 0, 0);
    encoder.Close();
    std::thread releaser([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        release.store(true);
    });
    table.cmdDraw(commands, 2, 1, 0, 0);
    releaser.join();
    CommandEncoder::SetDelayForTesting({});
    encoder.Quiesce();
    Compare({{commands, {"draw 1 1 0 0", "draw 2 1 0 0"}}}, "a direct call after a closed window");
}

void NestedWindowKeepsOrder() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x43);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    const auto outer = Handle<VkCommandBuffer>(0x600);
    const auto inner = Handle<VkCommandBuffer>(0x700);
    encoder.Open(outer, RecordingOf(outer));
    table.cmdDraw(outer, 1, 1, 0, 0);
    encoder.Open(outer, RecordingOf(outer));
    table.cmdDraw(outer, 2, 1, 0, 0);
    encoder.Close();
    table.cmdDraw(outer, 3, 1, 0, 0);
    encoder.Open(inner, RecordingOf(inner));
    table.cmdDraw(inner, 4, 1, 0, 0);
    table.cmdDraw(outer, 5, 1, 0, 0);
    encoder.Close();
    table.cmdDraw(outer, 6, 1, 0, 0);
    encoder.Close();
    table.cmdDraw(outer, 7, 1, 0, 0);
    encoder.Quiesce();
    Compare({{outer, {"draw 1 1 0 0", "draw 2 1 0 0", "draw 3 1 0 0", "draw 5 1 0 0", "draw 6 1 0 0", "draw 7 1 0 0"}}, {inner, {"draw 4 1 0 0"}}}, "nested windows");
}

// A pass begun for secondary contents runs its pooled recordings through vkCmdExecuteCommands on the
// batch's primary: the call must queue behind the pass's begin and ahead of the draws after it, and copy
// the secondary handles it was given.
void ExecuteCommandsKeepsOrder() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x45);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    const auto primary = Handle<VkCommandBuffer>(0x800);
    VkCommandBuffer secondary[2]{Handle<VkCommandBuffer>(0x810), Handle<VkCommandBuffer>(0x820)};
    encoder.Open(primary, RecordingOf(primary));
    table.cmdDraw(primary, 1, 1, 0, 0);
    CommandEncoder::Unwrap(table.cmdExecuteCommands)(primary, 2, secondary);
    secondary[0] = VK_NULL_HANDLE;
    secondary[1] = VK_NULL_HANDLE;
    table.cmdDraw(primary, 2, 1, 0, 0);
    encoder.Close();
    encoder.Quiesce();
    Compare({{primary, {"draw 1 1 0 0", "execute " + std::to_string(0x810) + " " + std::to_string(0x820), "draw 2 1 0 0"}}}, "execute commands");
}

void DepthBiasCarriesItsRepresentation() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x50);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    const auto commands = Handle<VkCommandBuffer>(0x830);
    VkDepthBiasRepresentationInfoEXT representation{VK_STRUCTURE_TYPE_DEPTH_BIAS_REPRESENTATION_INFO_EXT, nullptr, VK_DEPTH_BIAS_REPRESENTATION_FLOAT_EXT, VK_TRUE};
    VkDepthBiasInfoEXT represented{VK_STRUCTURE_TYPE_DEPTH_BIAS_INFO_EXT, &representation, 1.0f, 2.0f, 3.0f};
    VkDepthBiasInfoEXT plain{VK_STRUCTURE_TYPE_DEPTH_BIAS_INFO_EXT, nullptr, 4.0f, 5.0f, 6.0f};
    encoder.Open(commands, RecordingOf(commands));
    table.cmdDraw(commands, 1, 1, 0, 0);
    CommandEncoder::Unwrap(table.cmdSetDepthBias2)(commands, &represented);
    CommandEncoder::Unwrap(table.cmdSetDepthBias2)(commands, &plain);
    table.cmdDraw(commands, 2, 1, 0, 0);
    representation = {};
    represented = {};
    plain = {};
    encoder.Close();
    encoder.Quiesce();
    Compare({{commands, {"draw 1 1 0 0", "bias 1 2 3 as " + std::to_string(VK_DEPTH_BIAS_REPRESENTATION_FLOAT_EXT) + " exact 1", "bias 4 5 6", "draw 2 1 0 0"}}}, "depth bias with a representation");
}

void LargeRecordsSpanChunks() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x44);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    const auto commands = Handle<VkCommandBuffer>(0x800);
    std::map<VkCommandBuffer, std::vector<std::string>> expected;
    encoder.Open(commands, RecordingOf(commands));
    for (std::uint32_t round = 0; round < 64; ++round) {
        std::vector<std::uint8_t> bytes(4096 + round);
        std::string text = "push 1 1 0";
        for (std::size_t index = 0; index < bytes.size(); ++index) {
            bytes[index] = static_cast<std::uint8_t>(round + index);
            text += " " + std::to_string(bytes[index]);
        }
        table.cmdPushConstants(commands, Handle<VkPipelineLayout>(1), VK_SHADER_STAGE_VERTEX_BIT, 0, static_cast<std::uint32_t>(bytes.size()), bytes.data());
        expected[commands].push_back(text);
    }
    std::vector<std::uint8_t> huge(256 * 1024, 7);
    table.cmdPushConstants(commands, Handle<VkPipelineLayout>(1), VK_SHADER_STAGE_VERTEX_BIT, 0, static_cast<std::uint32_t>(huge.size()), huge.data());
    std::string text = "push 1 1 0";
    for (const auto byte : huge) text += " " + std::to_string(byte);
    expected[commands].push_back(text);
    encoder.Close();
    encoder.Quiesce();
    Compare(expected, "records larger than a chunk");
}

void RecordEveryPacked(DeviceFunctions& table, VkCommandBuffer commands, std::uint32_t round, std::vector<std::string>& expected) {
    VkBufferCopy copies[2]{{round, 16 + round, 4}, {32, 48, 8 + round}};
    table.cmdCopyBuffer(commands, Handle<VkBuffer>(1), Handle<VkBuffer>(2), 2, copies);
    expected.push_back("copy 1 2 " + std::to_string(round) + ">" + std::to_string(16 + round) + ":4 32>48:" + std::to_string(8 + round));
    std::uint8_t bytes[3]{static_cast<std::uint8_t>(round), 9, 8};
    table.cmdUpdateBuffer(commands, Handle<VkBuffer>(3), 4 * round, 3, bytes);
    expected.push_back("update 3 " + std::to_string(4 * round) + " " + std::to_string(round) + " 9 8");
    VkBufferImageCopy regions[1]{};
    regions[0].bufferOffset = 256 * round;
    regions[0].imageExtent = {8 + round, 4, 1};
    table.cmdCopyBufferToImage(commands, Handle<VkBuffer>(4), Handle<VkImage>(5), VK_IMAGE_LAYOUT_GENERAL, 1, regions);
    expected.push_back("to-image 4 5 1 " + std::to_string(256 * round) + "@" + std::to_string(8 + round) + "x4");
    table.cmdCopyImageToBuffer(commands, Handle<VkImage>(5), VK_IMAGE_LAYOUT_GENERAL, Handle<VkBuffer>(6), 1, regions);
    expected.push_back("to-buffer 5 1 6 " + std::to_string(256 * round) + "@" + std::to_string(8 + round) + "x4");
    VkClearColorValue color{};
    color.uint32[0] = round;
    color.uint32[3] = 7;
    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, round, 1, 0, 1};
    table.cmdClearColorImage(commands, Handle<VkImage>(7), VK_IMAGE_LAYOUT_GENERAL, &color, 1, &range);
    expected.push_back("clear 7 1 " + std::to_string(round) + ",7 " + std::to_string(round) + "+1");
    table.cmdBeginQuery(commands, Handle<VkQueryPool>(8), round, 1);
    expected.push_back("begin-query 8 " + std::to_string(round) + " 1");
    table.cmdEndQuery(commands, Handle<VkQueryPool>(8), round);
    expected.push_back("end-query 8 " + std::to_string(round));
    copies[0] = {};
    bytes[0] = 0;
    regions[0] = {};
    color = {};
}

void TransfersAndQueriesInAWindowNeverWait() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x46);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    const auto commands = Handle<VkCommandBuffer>(0xa00);
    CommandEncoder::SetDelayForTesting([] { std::this_thread::sleep_for(std::chrono::milliseconds(5)); });
    std::vector<std::string> expected;
    for (std::uint32_t round = 0; round < 4; ++round) {
        encoder.Open(commands, RecordingOf(commands));
        table.cmdDraw(commands, round, 1, 0, 0);
        expected.push_back("draw " + std::to_string(round) + " 1 0 0");
        RecordEveryPacked(table, commands, round, expected);
        Require(encoder.Counts().waits == 0, "a transfer or query command in a window waited for the encoder");
        encoder.Close();
    }
    encoder.Quiesce();
    CommandEncoder::SetDelayForTesting({});
    Compare({{commands, expected}}, "transfers and queries in a window");
}

void UnwindingSettlesQueuedRecording() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x45);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    const auto commands = Handle<VkCommandBuffer>(0x900);
    CommandEncoder::SetDelayForTesting([] { std::this_thread::sleep_for(std::chrono::milliseconds(30)); });
    std::size_t recordedAtCatch = 0;
    try {
        encoder.Open(commands, RecordingOf(commands));
        const CommandEncoder::UnwindQuiesce guard(attached.get());
        table.cmdDraw(commands, 1, 1, 0, 0);
        table.cmdDraw(commands, 2, 1, 0, 0);
        encoder.Close();
        throw std::runtime_error("injected failure after the window closed");
    } catch (const std::runtime_error&) {
        std::lock_guard lock(logMutex);
        recordedAtCatch = recorded[commands].size();
    }
    CommandEncoder::SetDelayForTesting({});
    Require(recordedAtCatch == 2, "unwinding released the owners of a queued draw while the encoder had recorded " + std::to_string(recordedAtCatch) + " of 2 commands");
    encoder.Quiesce();
}

struct RecordedAtDestruction {
    VkCommandBuffer commands;
    std::size_t& seen;
    ~RecordedAtDestruction() {
        std::lock_guard lock(logMutex);
        seen = recorded[commands].size();
    }
};

void OwnersOutliveTheUnwindDrain() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x46);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    const auto commands = Handle<VkCommandBuffer>(0xa00);
    CommandEncoder::SetDelayForTesting([] { std::this_thread::sleep_for(std::chrono::milliseconds(30)); });
    std::size_t recordedAtRelease = 0;
    try {
        encoder.Open(commands, RecordingOf(commands));
        RecordedAtDestruction owner{commands, recordedAtRelease};
        const CommandEncoder::UnwindQuiesce guard(attached.get());
        table.cmdDraw(commands, 1, 1, 0, 0);
        table.cmdDraw(commands, 2, 1, 0, 0);
        encoder.Close();
        throw std::runtime_error("injected failure after the window closed");
    } catch (const std::runtime_error&) {
    }
    CommandEncoder::SetDelayForTesting({});
    Require(recordedAtRelease == 2, "an owner of a queued draw was released while the encoder had recorded " + std::to_string(recordedAtRelease) + " of 2 commands");
    encoder.Quiesce();
}

void ForeignThreadCannotProduceIntoAnOpenWindow() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x47);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    const auto commands = Handle<VkCommandBuffer>(0xb00);
    encoder.Open(commands, RecordingOf(commands));
    table.cmdDraw(commands, 1, 1, 0, 0);
    std::atomic<bool> refused{false};
    std::thread other([&] {
        try {
            table.cmdDraw(commands, 9, 1, 0, 0);
        } catch (const std::logic_error&) {
            refused.store(true);
        }
    });
    other.join();
    Require(refused.load(), "a call on a command buffer with an open window from another thread was not refused");
    table.cmdDraw(commands, 2, 1, 0, 0);
    encoder.Close();
    std::thread later([&] { table.cmdDraw(commands, 3, 1, 0, 0); });
    later.join();
    encoder.Quiesce();
    Compare({{commands, {"draw 1 1 0 0", "draw 2 1 0 0", "draw 3 1 0 0"}}}, "a foreign producer");
}

void ForeignLookupWhileAWindowIsOpenProceeds() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x48);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    const auto commands = Handle<VkCommandBuffer>(0xc00);
    const auto own = Handle<VkCommandBuffer>(0xc80);
    encoder.Open(commands, RecordingOf(commands));
    table.cmdDraw(commands, 1, 1, 0, 0);
    std::atomic<bool> refused{false};
    std::thread other([&] {
        try {
            AgcDriver::Graphics::BeforeCommandLookup(device);
            table.cmdDraw(own, 7, 1, 0, 0);
        } catch (const std::logic_error&) {
            refused.store(true);
        }
    });
    other.join();
    Require(!refused.load(), "a command lookup from another thread for its own command buffer was refused while a window was open");
    table.cmdDraw(commands, 2, 1, 0, 0);
    encoder.Close();
    encoder.Quiesce();
    Compare({{commands, {"draw 1 1 0 0", "draw 2 1 0 0"}}, {own, {"draw 7 1 0 0"}}}, "a foreign lookup");
}

bool WaitFor(const std::function<bool()>& done) {
    const auto giveUp = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!done()) {
        if (std::chrono::steady_clock::now() >= giveUp) return false;
        std::this_thread::yield();
    }
    return true;
}

void RetirementWaitsForALookupInFlight() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x5c);
    auto encoder = Attached(device, table);
    const auto commands = Handle<VkCommandBuffer>(0x1d00);
    struct Handshake {
        std::thread::id retiring = std::this_thread::get_id();
        std::atomic<bool> held{true};
        std::atomic<bool> pinned{false};
        std::atomic<bool> proceed{false};
        std::atomic<bool> destroying{false};
        std::atomic<bool> waitedForTheLookup{false};

        void Proceed() {
            proceed.store(true, std::memory_order_release);
            proceed.notify_all();
        }
    };
    const auto handshake = std::make_shared<Handshake>();
    CommandEncoder::SetDelayForTesting([handshake] { handshake->held.wait(true, std::memory_order_acquire); });
    CommandEncoder::SetBlockedHookForTesting([handshake] {
        if (std::this_thread::get_id() != handshake->retiring) {
            handshake->pinned.store(true, std::memory_order_release);
            handshake->proceed.wait(false, std::memory_order_acquire);
            return;
        }
        if (!handshake->destroying.load(std::memory_order_acquire)) return;
        if (!handshake->proceed.load(std::memory_order_acquire)) handshake->waitedForTheLookup.store(true, std::memory_order_release);
        handshake->Proceed();
    });
    encoder->Open(commands, RecordingOf(commands));
    table.cmdDraw(commands, 1, 1, 0, 0);
    encoder->Close();
    std::thread lookup([device] { AgcDriver::Graphics::BeforeCommandLookup(device); });
    const bool inFlight = WaitFor([&] { return handshake->pinned.load(std::memory_order_acquire); });
    handshake->held.store(false, std::memory_order_release);
    handshake->held.notify_all();
    encoder->Quiesce();
    handshake->destroying.store(true, std::memory_order_release);
    if (inFlight) encoder.reset();
    if (inFlight && !handshake->waitedForTheLookup.load(std::memory_order_acquire)) {
        lookup.detach();
        Require(false, "a slot was retired while a lookup that pinned it was still in flight");
    }
    handshake->Proceed();
    lookup.join();
    CommandEncoder::SetBlockedHookForTesting({});
    CommandEncoder::SetDelayForTesting({});
    Require(inFlight, "a lookup on another thread did not wait for the queued replay");
}

void LookupsSurviveSlotChurn() {
    Reset();
    auto table = FakeTable();
    const auto steady = Handle<VkDevice>(0x4a);
    const auto churned = Handle<VkDevice>(0x4b);
    const auto attached = Attached(steady, table);
    constexpr int Rounds = 100;
    std::atomic<bool> held{true};
    std::atomic<int> requested{0};
    std::atomic<int> pinned{0};
    const auto churner = std::this_thread::get_id();
    CommandEncoder::SetDelayForTesting([&] { held.wait(true, std::memory_order_acquire); });
    CommandEncoder::SetBlockedHookForTesting([&] {
        if (std::this_thread::get_id() == churner) return;
        pinned.fetch_add(1, std::memory_order_release);
    });
    std::thread lookups([&] {
        for (int round = 1; round <= Rounds; ++round) {
            for (auto seen = requested.load(std::memory_order_acquire); seen < round; seen = requested.load(std::memory_order_acquire)) requested.wait(seen, std::memory_order_acquire);
            AgcDriver::Graphics::BeforeCommandLookup(steady);
            AgcDriver::Graphics::BeforeCommandLookup(churned);
        }
    });
    bool overlapped = true;
    for (int round = 1; round <= Rounds && overlapped; ++round) {
        auto other = FakeTable();
        const auto encoder = Attached(churned, other);
        const auto commands = Handle<VkCommandBuffer>(0xd00);
        held.store(true, std::memory_order_release);
        encoder->Open(commands, RecordingOf(commands));
        other.cmdDraw(commands, 1, 1, 0, 0);
        encoder->Close();
        requested.store(round, std::memory_order_release);
        requested.notify_all();
        overlapped = WaitFor([&] { return pinned.load(std::memory_order_acquire) == round; });
        held.store(false, std::memory_order_release);
        held.notify_all();
    }
    if (!overlapped) {
        requested.store(Rounds, std::memory_order_release);
        requested.notify_all();
    }
    lookups.join();
    CommandEncoder::SetBlockedHookForTesting({});
    CommandEncoder::SetDelayForTesting({});
    Require(overlapped, "a lookup on another thread did not pin a churned encoder while it still had a queued replay");
}

void RawCallAfterLookupKeepsOrder() {
    Reset();
    auto table = FakeTable();
    const auto raw = table;
    const auto device = Handle<VkDevice>(0x49);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    const auto commands = Handle<VkCommandBuffer>(0xd00);
    CommandEncoder::SetDelayForTesting([] { std::this_thread::sleep_for(std::chrono::milliseconds(5)); });
    encoder.Open(commands, RecordingOf(commands));
    table.cmdDraw(commands, 1, 1, 0, 0);
    table.cmdDraw(commands, 2, 1, 0, 0);
    AgcDriver::Graphics::BeforeCommandLookup(device);
    raw.cmdDraw(commands, 3, 1, 0, 0);
    table.cmdDraw(commands, 4, 1, 0, 0);
    encoder.Close();
    encoder.Quiesce();
    CommandEncoder::SetDelayForTesting({});
    Compare({{commands, {"draw 1 1 0 0", "draw 2 1 0 0", "draw 3 1 0 0", "draw 4 1 0 0"}}}, "a raw call after a lookup inside a window");
}

class StalledReplay {
public:
    StalledReplay() {
        CommandEncoder::SetDelayForTesting([this] { closed.wait(true, std::memory_order_acquire); });
        CommandEncoder::SetBlockedHookForTesting([this] {
            closed.store(false, std::memory_order_release);
            closed.notify_all();
        });
    }

    StalledReplay(const StalledReplay&) = delete;
    StalledReplay& operator=(const StalledReplay&) = delete;

    ~StalledReplay() {
        closed.store(false, std::memory_order_release);
        closed.notify_all();
        CommandEncoder::SetBlockedHookForTesting({});
        CommandEncoder::SetDelayForTesting({});
    }

    void StallNextPost() { closed.store(true, std::memory_order_release); }

private:
    std::atomic<bool> closed{false};
};

const CommandEncoder::SiteWaits* SiteOf(const std::vector<CommandEncoder::SiteWaits>& sites, const CommandEncoder::WaitSite& site) {
    const auto wanted = CommandEncoder::Describe(site);
    const CommandEncoder::SiteWaits* found = nullptr;
    for (const auto& entry : sites) {
        if (CommandEncoder::Describe(entry.site) != wanted) continue;
        Require(found == nullptr, "the wait site " + wanted + " was reported twice");
        found = &entry;
    }
    return found;
}

void RequireSite(const std::vector<CommandEncoder::SiteWaits>& sites, const CommandEncoder::WaitSite& site, std::uint64_t waits, std::uint64_t flushes) {
    const auto* entry = SiteOf(sites, site);
    const auto name = CommandEncoder::Describe(site);
    Require(entry != nullptr, "no waits were attributed to " + name + "; sites:" + CommandEncoder::Report(sites, sites.size()));
    Require(entry->waits == waits, name + " waited " + std::to_string(entry->waits) + " times, expected " + std::to_string(waits));
    Require(entry->flushes == flushes, name + " flushed " + std::to_string(entry->flushes) + " chunks, expected " + std::to_string(flushes));
}

void SetEnvironment(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

void SitesAreCountedOnlyWhenProfiled() {
    SetEnvironment("APS5_PROFILE_ENCODER", "0");
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x55);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    const auto commands = Handle<VkCommandBuffer>(0x1800);
    StalledReplay replay;
    encoder.Open(commands, RecordingOf(commands));
    table.cmdDraw(commands, 1, 1, 0, 0);
    replay.StallNextPost();
    encoder.Quiesce();
    encoder.Close();
    Require(!encoder.ProfilesSites(), "the encoder profiles its wait sites with APS5_PROFILE_ENCODER=0");
    Require(encoder.Counts().waits == 1, "the encoder's wait total is not kept without APS5_PROFILE_ENCODER");
    Require(encoder.WaitsBySite().empty(), "wait sites were counted without APS5_PROFILE_ENCODER:" + CommandEncoder::Report(encoder.WaitsBySite(), CommandEncoder::TrackedSites));
}

void WaitsAreAttributedToTheirCallSites() {
    using Wait = CommandEncoder::Wait;
    using Site = CommandEncoder::WaitSite;
    SetEnvironment("APS5_PROFILE_ENCODER", "1");
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x53);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    Require(encoder.ProfilesSites(), "the encoder does not profile its wait sites with APS5_PROFILE_ENCODER=1");
    const auto first = Handle<VkCommandBuffer>(0x1500);
    const auto second = Handle<VkCommandBuffer>(0x1580);
    const VkMemoryBarrier link{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    const VkMemoryBarrier chainedBarrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER, &link, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT};
    StalledReplay replay;
    const auto repeated = std::source_location::current();
    const auto once = std::source_location::current();
    const auto lookup = std::source_location::current();
    const auto opened = std::source_location::current();
    const auto idle = std::source_location::current();
    encoder.Open(first, RecordingOf(first));
    for (int round = 0; round < 2; ++round) {
        table.cmdDraw(first, 1, 1, 0, 0);
        replay.StallNextPost();
        encoder.Quiesce(repeated);
    }
    table.cmdDraw(first, 2, 1, 0, 0);
    replay.StallNextPost();
    encoder.Quiesce(once);
    table.cmdDraw(first, 3, 1, 0, 0);
    replay.StallNextPost();
    table.cmdPipelineBarrier(first, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &chainedBarrier, 0, nullptr, 0, nullptr);
    table.cmdDraw(first, 4, 1, 0, 0);
    replay.StallNextPost();
    AgcDriver::Graphics::BeforeCommandLookup(device, lookup);
    table.cmdDraw(first, 5, 1, 0, 0);
    replay.StallNextPost();
    encoder.Close();
    table.cmdDraw(first, 6, 1, 0, 0);
    encoder.Open(first, RecordingOf(first));
    table.cmdDraw(first, 7, 1, 0, 0);
    replay.StallNextPost();
    encoder.Close();
    encoder.Open(second, RecordingOf(second), opened);
    encoder.Close();
    encoder.Quiesce(idle);
    const auto sites = encoder.WaitsBySite();
    RequireSite(sites, Site::At(Wait::Quiesce, repeated), 2, 2);
    RequireSite(sites, Site::At(Wait::Quiesce, once), 1, 1);
    RequireSite(sites, Site{Wait::Direct, "cmdPipelineBarrier", 0}, 1, 1);
    RequireSite(sites, Site::At(Wait::Lookup, lookup), 1, 1);
    RequireSite(sites, Site{Wait::Behind, "cmdDraw", 0}, 1, 0);
    RequireSite(sites, Site::At(Wait::Open, opened), 1, 0);
    Require(SiteOf(sites, Site::At(Wait::Quiesce, idle)) == nullptr, "a quiesce with nothing posted and nothing to flush was attributed a wait");
    std::uint64_t waits = 0;
    for (const auto& entry : sites) waits += entry.waits;
    Require(waits == encoder.Counts().waits, "the waits by site do not add up to the encoder's waits");
    Require(sites.size() == 6, "expected six wait sites, got:" + CommandEncoder::Report(sites, sites.size()));
    const auto report = CommandEncoder::Report(sites, 2);
    Require(report.find("4 more sites") != std::string::npos && report.find(CommandEncoder::Describe(sites.front().site)) != std::string::npos, "the site report does not name the costliest site and the rest:" + report);
    Require(CommandEncoder::Describe(Site::At(Wait::Lookup, lookup)).find("WaitsAreAttributedToTheirCallSites:" + std::to_string(lookup.line())) != std::string::npos, "a call site is not described by its function and line: " + CommandEncoder::Describe(Site::At(Wait::Lookup, lookup)));
}

PFN_vkVoidFunction VKAPI_CALL ResolveEverything(VkDevice, const char*) {
    return reinterpret_cast<PFN_vkVoidFunction>(&FakeDraw);
}

void ResolvedLookupsKeepTheirCallSites() {
    using Wait = CommandEncoder::Wait;
    using Site = CommandEncoder::WaitSite;
    SetEnvironment("APS5_PROFILE_ENCODER", "1");
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x5a);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    AgcDriver::Graphics::Context context{};
    context.device = device;
    context.deviceProc = &ResolveEverything;
    const auto commands = Handle<VkCommandBuffer>(0x1a00);
    StalledReplay replay;
    encoder.Open(commands, RecordingOf(commands));
    const auto stalled = [&](std::uint32_t draw) {
        table.cmdDraw(commands, draw, 1, 0, 0);
        replay.StallNextPost();
    };
    stalled(1);
    context.Resolved(&DeviceFunctions::cmdDraw, "vkCmdDraw"); const auto first = std::source_location::current();
    stalled(2);
    context.Resolved(&DeviceFunctions::cmdDraw, "vkCmdDraw"); const auto second = std::source_location::current();
    stalled(3);
    context.ComputeBinding(); const auto binding = std::source_location::current();
    encoder.Close();
    encoder.Quiesce();
    const auto sites = encoder.WaitsBySite();
    RequireSite(sites, Site::At(Wait::Lookup, first), 1, 1);
    RequireSite(sites, Site::At(Wait::Lookup, second), 1, 1);
    RequireSite(sites, Site::At(Wait::Lookup, binding), 1, 1);
    Require(sites.size() == 3, "a lookup through the table fallback was attributed to a site other than its caller:" + CommandEncoder::Report(sites, sites.size()));
}

}

void WaitOnTheEncoderThread() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x54);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    const auto commands = Handle<VkCommandBuffer>(0x1700);
    CommandEncoder::SetDelayForTesting([device] { AgcDriver::Graphics::BeforeCommandLookup(device); });
    encoder.Open(commands, RecordingOf(commands));
    table.cmdDraw(commands, 1, 1, 0, 0);
    encoder.Close();
    encoder.Quiesce();
    CommandEncoder::SetDelayForTesting({});
}

bool Reports(const std::function<void()>& settle) {
    try {
        settle();
        return false;
    } catch (const std::runtime_error& error) {
        Require(std::string(error.what()) == "injected replay failure", std::string("the encoder reported '") + error.what() + "' for a failed replay");
        return true;
    }
}

bool Refuses(const std::function<void()>& finish) {
    try {
        finish();
        return false;
    } catch (const std::runtime_error& error) {
        return std::string(error.what()) != "injected replay failure";
    }
}

void FailedReplayStaysWithItsRecording() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x4a);
    const auto failing = Handle<VkCommandBuffer>(0xe00);
    const auto healthy = Handle<VkCommandBuffer>(0xe80);
    {
        const auto attached = Attached(device, table);
        auto& encoder = *attached;
        std::atomic<int> failures{1};
        CommandEncoder::SetDelayForTesting([&] {
            if (failures.fetch_sub(1) > 0) throw std::runtime_error("injected replay failure");
        });
        std::thread producer([&] {
            encoder.Open(failing, RecordingOf(failing));
            table.cmdDraw(failing, 1, 1, 0, 0);
            encoder.Close();
            encoder.Quiesce();
        });
        producer.join();
        std::thread other([&] {
            encoder.Settle();
            AgcDriver::Graphics::BeforeCommandLookup(device);
        });
        other.join();
        encoder.Open(healthy, RecordingOf(healthy));
        table.cmdDraw(healthy, 2, 1, 0, 0);
        encoder.Close();
        encoder.Open(failing, RecordingOf(failing));
        table.cmdDraw(failing, 3, 1, 0, 0);
        encoder.Close();
        encoder.Quiesce();
        CommandEncoder::SetDelayForTesting({});
    }
    Require(RecordingOf(failing).Failed() && !RecordingOf(healthy).Failed(), "a replay failure was not kept with the recording it happened in");
    Require(Reports([&] { RecordingOf(failing).Report(); }), "a failed replay recorded by a thread that has exited was not reported to the next settle of its recording");
    Require(Refuses([&] { RecordingOf(failing).Report(); }), "a recording whose replay failure was already reported did not refuse the next settle, or reported the failure again");
    Require(Refuses([&] { RecordingOf(failing).Finish(); }), "finishing a recording whose reported replay failure was not refused, or reported it again");
    Require(!Reports([&] { RecordingOf(healthy).Finish(); }), "finishing a healthy recording reported another recording's failed replay");
    Require(Recorded(failing) == 0, "the encoder recorded " + std::to_string(Recorded(failing)) + " commands into a recording after a replay into it failed");
    Compare({{healthy, {"draw 2 1 0 0"}}}, "another recording after a failed replay");
}

void FinishCarriesAnUnreportedFailure() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x4b);
    const auto failing = Handle<VkCommandBuffer>(0xf00);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    std::atomic<int> failures{1};
    CommandEncoder::SetDelayForTesting([&] {
        if (failures.fetch_sub(1) > 0) throw std::runtime_error("injected replay failure");
    });
    encoder.Open(failing, RecordingOf(failing));
    table.cmdDraw(failing, 1, 1, 0, 0);
    encoder.Close();
    encoder.Quiesce();
    CommandEncoder::SetDelayForTesting({});
    std::atomic<bool> carried{false};
    std::thread submitter([&] { carried.store(Reports([&] { RecordingOf(failing).Finish(); })); });
    submitter.join();
    Require(carried.load(), "finishing a recording on another thread did not carry its unreported replay failure");
    Require(Refuses([&] { RecordingOf(failing).Report(); }), "a recording whose failure was carried by finishing it did not refuse the next settle, or reported the failure again");
}

void DirectCallsSkipAFailedRecording() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x4e);
    const auto failing = Handle<VkCommandBuffer>(0x1200);
    const auto healthy = Handle<VkCommandBuffer>(0x1280);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    std::atomic<int> failures{1};
    CommandEncoder::SetDelayForTesting([&] {
        if (failures.fetch_sub(1) > 0) throw std::runtime_error("injected replay failure");
    });
    const std::uint8_t bytes[] = {7};
    const VkMemoryBarrier chainedLink{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    const VkMemoryBarrier chained{VK_STRUCTURE_TYPE_MEMORY_BARRIER, &chainedLink, 1, 2};
    encoder.Open(failing, RecordingOf(failing));
    table.cmdDraw(failing, 1, 1, 0, 0);
    table.cmdUpdateBuffer(failing, Handle<VkBuffer>(0x30), 0, 1, bytes);
    table.cmdPipelineBarrier(failing, 1, 2, 0, 1, &chained, 0, nullptr, 0, nullptr);
    encoder.Close();
    encoder.Open(healthy, RecordingOf(healthy));
    table.cmdUpdateBuffer(healthy, Handle<VkBuffer>(0x31), 0, 1, bytes);
    encoder.Close();
    encoder.Quiesce();
    CommandEncoder::SetDelayForTesting({});
    Require(Recorded(failing) == 0, "a window recorded " + std::to_string(Recorded(failing)) + " direct calls into a recording after a replay into it failed");
    Require(Reports([&] { RecordingOf(failing).Report(); }), "a failed replay followed by direct calls was not reported");
    Compare({{healthy, {"update 49 0 7"}}}, "a direct call into another recording after a failed replay");
}

void AppendFailureKeepsTheWindow() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x4f);
    const auto commands = Handle<VkCommandBuffer>(0x1300);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    encoder.Open(commands, RecordingOf(commands));
    table.cmdDraw(commands, 1, 1, 0, 0);
    const std::vector<std::byte> oversized(128 * 1024);
    bool refused = false;
    try {
        AgcDriver::Tests::SetAllocationFailureCountdown(0);
        encoder.Emplace([](const std::byte*, VkCommandBuffer, const DeviceFunctions&) {}, std::uint32_t{0}, std::span<const std::byte>(oversized));
    } catch (const std::bad_alloc&) {
        refused = true;
    }
    AgcDriver::Tests::SetAllocationFailureCountdown(-1);
    table.cmdDraw(commands, 2, 1, 0, 0);
    encoder.Close();
    encoder.Quiesce();
    Require(refused, "a record too large to allocate was appended");
    Compare({{commands, {"draw 1 1 0 0", "draw 2 1 0 0"}}}, "a window after a record failed to allocate");
}

void FailedWorkerStartFreesItsPoolAndSlot() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x48);
    const auto live = CommandEncoder::LiveChunks();
    for (std::size_t attempt = 0; attempt <= CommandEncoder::Slots; ++attempt) {
        CommandEncoder::FailNextWorkerStartsForTest(1);
        bool refused = false;
        try {
            static_cast<void>(CommandEncoder::Attach(device, table));
        } catch (const std::system_error&) {
            refused = true;
        }
        CommandEncoder::FailNextWorkerStartsForTest(0);
        Require(refused, "an encoder started past an injected worker start failure");
        Require(CommandEncoder::LiveChunks() == live, "a failed encoder start kept " + std::to_string(CommandEncoder::LiveChunks() - live) + " pooled chunks");
    }
    Require(table.cmdDraw == &FakeDraw, "a failed encoder start left its entries in the device table");
    {
        const auto attached = Attached(device, table);
        Require(CommandEncoder::LiveChunks() > live, "an encoder started after failed starts pooled no chunks");
    }
    Require(CommandEncoder::LiveChunks() == live, "a destroyed encoder kept " + std::to_string(CommandEncoder::LiveChunks() - live) + " chunks");
}

void DevicesPastTheSlotsRecordInline() {
    Reset();
    std::vector<DeviceFunctions> tables(CommandEncoder::Slots + 1, FakeTable());
    std::vector<std::unique_ptr<CommandEncoder>> encoders;
    for (std::size_t index = 0; index < tables.size(); ++index) encoders.push_back(CommandEncoder::Attach(Handle<VkDevice>(0x60 + index), tables[index]));
    Require(encoders.back() == nullptr, "a device past the encoder slots got an encoder");
    Require(std::all_of(encoders.begin(), encoders.end() - 1, [](const auto& encoder) { return encoder != nullptr; }), "a device within the encoder slots got no encoder");
    Require(tables.back().cmdDraw == &FakeDraw, "a device without an encoder had its table patched");
    encoders.front().reset();
    Require(CommandEncoder::Attach(Handle<VkDevice>(0x70), tables.back()) != nullptr, "a slot freed by a destroyed encoder was not reused");
    Require(tables.back().cmdDraw == &FakeDraw, "the reused slot's encoder left its table patched");
}

void PostingNeverAllocates() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x4c);
    const auto commands = Handle<VkCommandBuffer>(0x1000);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    std::atomic<bool> release{false};
    CommandEncoder::SetDelayForTesting([&] {
        while (!release.load()) std::this_thread::yield();
    });
    for (std::uint32_t index = 0; index < 12; ++index) {
        encoder.Open(commands, RecordingOf(commands));
        table.cmdDraw(commands, index, 1, 0, 0);
        bool allocated = false;
        AgcDriver::Tests::SetAllocationFailureCountdown(0);
        try {
            encoder.Close();
        } catch (const std::bad_alloc&) {
            allocated = true;
        }
        AgcDriver::Tests::SetAllocationFailureCountdown(-1);
        Require(!allocated, "posting chunk " + std::to_string(index) + " allocated memory");
    }
    encoder.Open(commands, RecordingOf(commands));
    table.cmdDraw(commands, 12, 1, 0, 0);
    release.store(true);
    AgcDriver::Tests::SetAllocationFailureCountdown(0);
    encoder.Quiesce();
    AgcDriver::Tests::SetAllocationFailureCountdown(-1);
    encoder.Close();
    CommandEncoder::SetDelayForTesting({});
    Require(Recorded(commands) == 13, "the encoder recorded " + std::to_string(Recorded(commands)) + " of 13 commands posted without allocating");
}

void PostOne(CommandEncoder& encoder, DeviceFunctions& table, VkCommandBuffer commands, std::uint32_t index) {
    encoder.Open(commands, RecordingOf(commands));
    table.cmdDraw(commands, index, 1, 0, 0);
    encoder.Close();
}

void BusyFor(std::chrono::nanoseconds span) {
    const auto until = std::chrono::steady_clock::now() + span;
    while (std::chrono::steady_clock::now() < until) {}
}

void EncoderParksBetweenSpacedPosts() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x52);
    const auto commands = Handle<VkCommandBuffer>(0x1500);
    constexpr std::uint32_t Posts = 400;
    CommandEncoder::Statistics counts{};
    {
        const auto attached = Attached(device, table);
        auto& encoder = *attached;
        for (std::uint32_t index = 0; index < Posts; ++index) {
            PostOne(encoder, table, commands, index);
            encoder.Quiesce();
            BusyFor(std::chrono::microseconds(30));
        }
        counts = encoder.Counts();
    }
    Require(Recorded(commands) == Posts, "the encoder recorded " + std::to_string(Recorded(commands)) + " of " + std::to_string(Posts) + " spaced posts");
    Require(counts.parks * 2 >= Posts, "the encoder parked " + std::to_string(counts.parks) + " times between " + std::to_string(Posts) + " posts 30 us apart instead of after each one");
}

void ProducerAheadOfTheChunkPoolWaits() {
    SetEnvironment("APS5_PROFILE_ENCODER", "1");
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x4e);
    const auto commands = Handle<VkCommandBuffer>(0x1400);
    constexpr std::uint32_t Windows = 64;
    std::atomic<bool> held{true};
    CommandEncoder::Statistics counts{};
    std::vector<CommandEncoder::SiteWaits> sites;
    CommandEncoder::SetDelayForTesting([&] { held.wait(true, std::memory_order_acquire); });
    CommandEncoder::SetBlockedHookForTesting([&] {
        held.store(false, std::memory_order_release);
        held.notify_all();
    });
    {
        const auto attached = Attached(device, table);
        auto& encoder = *attached;
        for (std::uint32_t index = 0; index < Windows; ++index) {
            encoder.Open(commands, RecordingOf(commands));
            table.cmdDraw(commands, index, 1, 0, 0);
            encoder.Close();
        }
        encoder.Quiesce();
        counts = encoder.Counts();
        sites = encoder.WaitsBySite();
    }
    CommandEncoder::SetBlockedHookForTesting({});
    CommandEncoder::SetDelayForTesting({});
    SetEnvironment("APS5_PROFILE_ENCODER", "0");
    const auto* pool = SiteOf(sites, CommandEncoder::WaitSite{CommandEncoder::Wait::ChunkPool, nullptr, 0});
    Require(pool != nullptr && pool->waits != 0, "a producer posted " + std::to_string(Windows) + " windows ahead of a held encoder without waiting for its chunk pool; sites:" + CommandEncoder::Report(sites, sites.size()));
    Require(Recorded(commands) == Windows && counts.waits != 0, "a producer that waited for the chunk pool recorded " + std::to_string(Recorded(commands)) + " of " + std::to_string(Windows) + " commands after " + std::to_string(counts.waits) + " waits");
}

std::pair<std::uint64_t, std::uint64_t> TracedEncoderWaits() {
    const auto threads = AgcDriver::PerformanceTrace::ThreadTotals();
    Require(threads.has_value(), "the trace thread totals were busy");
    std::pair<std::uint64_t, std::uint64_t> traced{0, 0};
    for (const auto& thread : *threads) {
        for (const auto& total : thread.totals) {
            if (total.stage != nullptr || std::string_view(total.scope) != AgcDriver::TraceFormat::EncoderWaitScope) continue;
            traced.first += total.count;
            traced.second += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(total.length).count());
        }
    }
    return traced;
}

void ChunkPoolWaitsReachTheTrace() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x53);
    const auto commands = Handle<VkCommandBuffer>(0x1600);
    constexpr std::uint32_t Windows = 64;
    std::atomic<bool> release{false};
    CommandEncoder::Statistics counts{};
    AgcDriver::PerformanceTrace::SetOverlayTotals(true);
    if (!AgcDriver::PerformanceTrace::OverlayTotals()) {
        std::cout << "a configured trace owns the totals: chunk pool wait tracing not tested\n";
        return;
    }
    AgcDriver::PerformanceTrace::BindThread("encoder test");
    const auto before = TracedEncoderWaits();
    CommandEncoder::SetDelayForTesting([&] {
        while (!release.load()) std::this_thread::yield();
    });
    {
        const auto attached = Attached(device, table);
        auto& encoder = *attached;
        std::thread producer([&] {
            AgcDriver::PerformanceTrace::BindThread("encoder test producer");
            for (std::uint32_t index = 0; index < Windows; ++index) {
                encoder.Open(commands, RecordingOf(commands));
                table.cmdDraw(commands, index, 1, 0, 0);
                encoder.Close();
            }
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        release.store(true);
        producer.join();
        encoder.Quiesce();
        counts = encoder.Counts();
    }
    CommandEncoder::SetDelayForTesting({});
    const auto after = TracedEncoderWaits();
    AgcDriver::PerformanceTrace::SetOverlayTotals(false);
    const auto tracedWaits = after.first - before.first;
    const auto tracedNs = after.second - before.second;
    Require(Recorded(commands) == Windows && counts.waits != 0, "a producer held on the chunk pool recorded " + std::to_string(Recorded(commands)) + " of " + std::to_string(Windows) + " commands after " + std::to_string(counts.waits) + " waits");
    Require(tracedWaits == counts.waits && tracedNs == counts.waitNs, "the trace holds " + std::to_string(tracedWaits) + " encoder waits over " + std::to_string(tracedNs) + " ns, but the encoder counted " + std::to_string(counts.waits) + " over " + std::to_string(counts.waitNs) + " ns");
}

void ReplayFailureNeedsNoAllocation() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x4d);
    const auto failing = Handle<VkCommandBuffer>(0x1100);
    const auto healthy = Handle<VkCommandBuffer>(0x1180);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    const std::runtime_error injected("injected replay failure");
    std::atomic<int> calls{0};
    CommandEncoder::SetDelayForTesting([&] {
        if (calls.fetch_add(1) == 0) {
            AgcDriver::Tests::SetAllocationFailureCountdown(0);
            throw injected;
        }
        AgcDriver::Tests::SetAllocationFailureCountdown(-1);
    });
    encoder.Open(failing, RecordingOf(failing));
    table.cmdDraw(failing, 1, 1, 0, 0);
    encoder.Close();
    encoder.Quiesce();
    encoder.Open(healthy, RecordingOf(healthy));
    table.cmdDraw(healthy, 2, 1, 0, 0);
    encoder.Close();
    encoder.Quiesce();
    CommandEncoder::SetDelayForTesting({});
    Require(Reports([&] { RecordingOf(failing).Finish(); }), "a failed replay was not kept after its failure was stored without allocating");
    Compare({{healthy, {"draw 2 1 0 0"}}}, "a replay after a failure stored without allocating");
}

void PackedRecordsSkipAFailedRecording() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x50);
    const auto failing = Handle<VkCommandBuffer>(0x1400);
    const auto healthy = Handle<VkCommandBuffer>(0x1480);
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    std::atomic<int> failures{1};
    CommandEncoder::SetDelayForTesting([&] {
        if (failures.fetch_sub(1) > 0) throw std::runtime_error("injected replay failure");
    });
    encoder.Open(failing, RecordingOf(failing));
    table.cmdDraw(failing, 1, 1, 0, 0);
    encoder.Close();
    encoder.Quiesce();
    Require(RecordingOf(failing).Failed(), "the injected replay failure was not stored in its recording");
    std::vector<std::string> expected;
    std::vector<std::string> dropped;
    for (std::uint32_t round = 0; round < 3; ++round) {
        encoder.Open(failing, RecordingOf(failing));
        RecordEveryPacked(table, failing, round, dropped);
        encoder.Open(healthy, RecordingOf(healthy));
        RecordEveryPacked(table, healthy, round, expected);
        encoder.Close();
        RecordEveryPacked(table, failing, round + 8, dropped);
        encoder.Close();
    }
    encoder.Quiesce();
    CommandEncoder::SetDelayForTesting({});
    Require(Recorded(failing) == 0, "the encoder recorded " + std::to_string(Recorded(failing)) + " of " + std::to_string(dropped.size()) + " packed transfer and query commands into a recording after a replay into it failed");
    Require(Reports([&] { RecordingOf(failing).Report(); }), "a failed replay followed by packed records was not reported");
    Require(!RecordingOf(healthy).Failed(), "another recording's failed replay marked a healthy recording failed");
    Compare({{healthy, expected}}, "packed records in another recording after a failed replay");
}

void QueriesKeepOrderWithTheirRecording() {
    Reset();
    auto table = FakeTable();
    const auto device = Handle<VkDevice>(0x51);
    const auto first = Handle<VkCommandBuffer>(0x1500);
    const auto second = Handle<VkCommandBuffer>(0x1580);
    CommandEncoder::SetDelayForTesting([] {
        thread_local std::mt19937 delay(17);
        const auto pause = delay() % 4;
        if (pause == 1) std::this_thread::yield();
        if (pause == 2) std::this_thread::sleep_for(std::chrono::microseconds(delay() % 300));
    });
    std::map<VkCommandBuffer, std::vector<std::string>> expected;
    {
        const auto attached = Attached(device, table);
        auto& encoder = *attached;
        const auto query = [&](VkCommandBuffer commands, std::uint32_t slot) {
            table.cmdBeginQuery(commands, Handle<VkQueryPool>(9), slot, 0);
            expected[commands].push_back("begin-query 9 " + std::to_string(slot) + " 0");
            table.cmdDraw(commands, slot, 1, 0, 0);
            expected[commands].push_back("draw " + std::to_string(slot) + " 1 0 0");
            table.cmdEndQuery(commands, Handle<VkQueryPool>(9), slot);
            expected[commands].push_back("end-query 9 " + std::to_string(slot));
        };
        for (std::uint32_t round = 0; round < 200; ++round) {
            const auto outer = round % 2 == 0 ? first : second;
            const auto inner = round % 2 == 0 ? second : first;
            encoder.Open(outer, RecordingOf(outer));
            table.cmdBeginQuery(outer, Handle<VkQueryPool>(8), round, 1);
            expected[outer].push_back("begin-query 8 " + std::to_string(round) + " 1");
            table.cmdDraw(outer, 1000 + round, 1, 0, 0);
            expected[outer].push_back("draw " + std::to_string(1000 + round) + " 1 0 0");
            encoder.Open(inner, RecordingOf(inner));
            query(inner, 2 * round);
            encoder.Close();
            table.cmdEndQuery(outer, Handle<VkQueryPool>(8), round);
            expected[outer].push_back("end-query 8 " + std::to_string(round));
            encoder.Close();
            query(outer, 2 * round + 1);
        }
        encoder.Quiesce();
        Require(!RecordingOf(first).Failed() && !RecordingOf(second).Failed(), "a recording with queries was marked failed");
    }
    CommandEncoder::SetDelayForTesting({});
    Compare(expected, "queries around nested windows of two recordings");
}

double NanosecondsSince(std::chrono::steady_clock::time_point start) {
    return static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
}

std::atomic<bool> simulated{false};
std::atomic<std::uint64_t> simulatedNs{0};

std::uint64_t SimulatedNow() {
    return simulatedNs.load(std::memory_order_acquire);
}

void Spend(std::uint64_t ns) {
    if (simulated.load(std::memory_order_acquire)) simulatedNs.fetch_add(ns, std::memory_order_acq_rel);
    else BusyFor(std::chrono::nanoseconds(ns));
}

class SimulatedTime {
public:
    SimulatedTime(const CommandEncoder& encoder, VkCommandBuffer commands, std::uint64_t handoffNs, std::uint64_t replayDelayNs = 0) : encoder(encoder), commands(commands), handoffNs(handoffNs), replayDelayNs(replayDelayNs) {
        simulatedNs.store(0, std::memory_order_release);
        simulated.store(true, std::memory_order_release);
        CommandEncoder::SetClockForTesting(&SimulatedNow);
        CommandEncoder::SetDelayForTesting([this] { replay(); });
        CommandEncoder::SetBlockedHookForTesting([this] { blocked(); });
    }

    SimulatedTime(const SimulatedTime&) = delete;
    SimulatedTime& operator=(const SimulatedTime&) = delete;

    ~SimulatedTime() {
        CommandEncoder::SetBlockedHookForTesting({});
        CommandEncoder::SetDelayForTesting({});
        CommandEncoder::SetClockForTesting(nullptr);
        simulated.store(false, std::memory_order_release);
    }

    void RequireReleased() const {
        std::lock_guard lock(mutex);
        Require(!stuck, "the encoder thread replayed a chunk that no wait released, or a wait was not met within 10 s");
    }

    std::uint64_t ForeignWaits() const {
        std::lock_guard lock(mutex);
        return foreignWaits;
    }

private:
    static constexpr auto GiveUp = std::chrono::seconds(10);

    void replay() {
        {
            std::unique_lock lock(mutex);
            if (!release.wait_for(lock, GiveUp, [&] { return started < releasedPosts; })) stuck = true;
            ++started;
        }
        Spend(replayDelayNs);
    }

    void blocked() {
        const auto posted = encoder.Counts().posts;
        {
            std::lock_guard lock(mutex);
            if (std::this_thread::get_id() != producer) ++foreignWaits;
            if (posted > releasedPosts) {
                releasedPosts = posted;
                Spend(handoffNs);
            }
        }
        release.notify_all();
        const auto giveUp = std::chrono::steady_clock::now() + GiveUp;
        while (encoder.Behind(commands)) {
            if (std::chrono::steady_clock::now() >= giveUp) {
                std::lock_guard lock(mutex);
                stuck = true;
                return;
            }
            std::this_thread::yield();
        }
    }

    const CommandEncoder& encoder;
    const VkCommandBuffer commands;
    const std::uint64_t handoffNs;
    const std::uint64_t replayDelayNs;
    const std::thread::id producer = std::this_thread::get_id();
    mutable std::mutex mutex;
    std::condition_variable release;
    std::uint64_t releasedPosts = 0;
    std::uint64_t started = 0;
    std::uint64_t foreignWaits = 0;
    bool stuck = false;
};

std::atomic<std::uint64_t> replayNs{0};

VKAPI_ATTR void VKAPI_CALL BurnDraw(VkCommandBuffer, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t) {
    Spend(replayNs.load(std::memory_order_relaxed));
}

DeviceFunctions BurnTable() {
    DeviceFunctions table{};
    table.cmdDraw = &BurnDraw;
    return table;
}

struct Pattern {
    const char* name;
    std::uint32_t batch;
    std::uint64_t workNs;
    std::uint64_t encodeNs;
    bool waitsInWindow = false;
    std::uint64_t replayDelayNs = 0;
    std::uint64_t handoffNs = 0;
};

double RunPattern(const Pattern& pattern, CommandEncoder::Handoff handoff, std::uint32_t draws, CommandEncoder::Statistics& counts, bool simulate = false) {
    const auto commands = Handle<VkCommandBuffer>(0x1700);
    auto table = BurnTable();
    replayNs.store(pattern.encodeNs, std::memory_order_relaxed);
    if (!simulate && pattern.replayDelayNs != 0) CommandEncoder::SetDelayForTesting([delay = pattern.replayDelayNs] { BusyFor(std::chrono::nanoseconds(delay)); });
    const auto attached = Attached(Handle<VkDevice>(0x57), table);
    auto& encoder = *attached;
    std::optional<SimulatedTime> time;
    if (simulate) time.emplace(encoder, commands, pattern.handoffNs, pattern.replayDelayNs);
    const auto start = std::chrono::steady_clock::now();
    for (std::uint32_t index = 0; index < draws; ++index) {
        Spend(pattern.workNs);
        const bool encoded = encoder.Admit(handoff);
        if (encoded) encoder.Open(commands, RecordingOf(commands));
        table.cmdDraw(commands, 3, 1, 0, 0);
        if (pattern.waitsInWindow) encoder.Quiesce();
        if (encoded) encoder.Close();
        else encoder.EndInline();
        if ((index + 1) % pattern.batch == 0) encoder.Quiesce();
    }
    encoder.Quiesce();
    const double ns = NanosecondsSince(start) / draws;
    if (time) time->RequireReleased();
    time.reset();
    CommandEncoder::SetDelayForTesting({});
    counts = encoder.Counts();
    return ns;
}

int HandoffBench() {
    const Pattern patterns[] = {
        {"few-draws-per-batch", 3, 1000, 3300},
        {"few-draws-heavy-encode", 3, 1000, 20000},
        {"many-draws-per-batch", 512, 4000, 3300},
        {"wait-in-window-slow-replay", 1000000, 1000, 300, true, 20000},
    };
    constexpr std::uint32_t Draws = 40000;
    for (const auto& pattern : patterns) {
        for (const auto handoff : {CommandEncoder::Handoff::Never, CommandEncoder::Handoff::Always, CommandEncoder::Handoff::Adaptive}) {
            const char* name = handoff == CommandEncoder::Handoff::Never ? "inline" : handoff == CommandEncoder::Handoff::Always ? "always" : "adaptive";
            double best = 0;
            CommandEncoder::Statistics counts{};
            for (std::uint32_t round = 0; round < 3; ++round) {
                Reset();
                const double ns = RunPattern(pattern, handoff, Draws, counts);
                if (round == 0 || ns < best) best = ns;
            }
            std::cout << "bench " << pattern.name << " " << name << " ns_per_draw=" << best << " inlined_share=" << static_cast<double>(counts.inlined) / Draws << " parks_per_draw=" << static_cast<double>(counts.parks) / Draws << " wait_ns_per_draw=" << static_cast<double>(counts.waitNs) / Draws << "\n";
        }
    }
    return 0;
}

VKAPI_ATTR void VKAPI_CALL BurnInstanceDraw(VkCommandBuffer, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t microseconds) {
    Spend(std::uint64_t{microseconds} * 1000);
}

void HandoffChargesTheLastProbeBlocksBacklog() {
    Reset();
    const auto commands = Handle<VkCommandBuffer>(0x1780);
    DeviceFunctions table{};
    table.cmdDraw = &BurnInstanceDraw;
    const auto attached = Attached(Handle<VkDevice>(0x58), table);
    auto& encoder = *attached;
    constexpr std::uint64_t Backlogged = 12;
    constexpr std::uint64_t Windows = 2 * CommandEncoder::ProbeWindows + CommandEncoder::SettledSpanMin + 256;
    std::uint64_t inlined = 0;
    {
        const SimulatedTime time(encoder, commands, 0);
        for (std::uint64_t index = 0; index < Windows; ++index) {
            const bool encoded = encoder.Admit(CommandEncoder::Handoff::Adaptive);
            const bool backlogged = index % CommandEncoder::ProbeBlock >= CommandEncoder::ProbeBlock - Backlogged;
            if (encoded) encoder.Open(commands, RecordingOf(commands));
            table.cmdDraw(commands, 3, 1, 0, encoded ? (backlogged ? 2000u : 0u) : 50u);
            if (encoded) {
                encoder.Close();
            } else {
                encoder.EndInline();
                ++inlined;
            }
        }
        encoder.Quiesce();
        time.RequireReleased();
    }
    Require(inlined == Windows - CommandEncoder::ProbeWindows, "the adaptive hand-off recorded " + std::to_string(inlined) + " of " + std::to_string(Windows) + " windows inline, not the " + std::to_string(Windows - CommandEncoder::ProbeWindows) + " outside its encoded probe blocks, so the backlog left by a probe's last encoded block was not charged to it");
}

void HandoffPolicyFollowsItsMeasuredCost() {
    constexpr std::uint32_t Draws = 6000;
    constexpr std::uint64_t Encoded = 3 * CommandEncoder::ProbeWindows / 2;
    CommandEncoder::Statistics counts{};
    Reset();
    RunPattern({"never", 2, 1000, 0}, CommandEncoder::Handoff::Never, Draws, counts);
    Require(counts.posts == 0 && counts.inlined == Draws, "a draw went through the encoder with the hand-off refused");
    Reset();
    RunPattern({"always", 2, 1000, 0}, CommandEncoder::Handoff::Always, Draws, counts);
    Require(counts.inlined == 0 && counts.posts == Draws, "an always-handoff draw was recorded inline");
    Reset();
    RunPattern({"short batches", 2, 1000, 0, false, 0, 5000}, CommandEncoder::Handoff::Adaptive, Draws, counts, true);
    Require(counts.inlined == Draws - Encoded, "the adaptive hand-off kept " + std::to_string(Draws - counts.inlined) + " of " + std::to_string(Draws) + " draws on the encoder, not the " + std::to_string(Encoded) + " of its three probes, although each batch cost more to wait for than to record");
    Reset();
    RunPattern({"waits in every window", 1000000, 0, 0, true, 20000}, CommandEncoder::Handoff::Adaptive, Draws, counts, true);
    Require(counts.inlined == Draws - Encoded, "the adaptive hand-off kept " + std::to_string(Draws - counts.inlined) + " of " + std::to_string(Draws) + " draws on the encoder, not the " + std::to_string(Encoded) + " of its three probes, although every window waited for the encoder thread's own time");
    Reset();
    RunPattern({"first block", 64, 0, 0}, CommandEncoder::Handoff::Adaptive, CommandEncoder::ProbeBlock, counts);
    Require(counts.inlined == 0, "the adaptive hand-off recorded " + std::to_string(counts.inlined) + " draws of its first probe block inline");
}

struct PolicyRun {
    CommandEncoder::HandoffPolicy policy;
    std::uint64_t encoded = 0;
    std::uint64_t inlined = 0;
    std::uint64_t outside = 0;
    std::vector<CommandEncoder::HandoffDecision> decisions;

    void Windows(std::uint64_t count, std::uint64_t encodedNs, std::uint64_t inlineNs, std::uint64_t outsideAfterEncodedNs = 0) {
        for (std::uint64_t window = 0; window < count; ++window) {
            const auto choice = policy.Next();
            if (choice.timed) {
                policy.ChargeOutside(outside);
                policy.Charge(choice.encode ? encodedNs : inlineNs);
            }
            outside = choice.encode ? outsideAfterEncodedNs : 0;
            ++(choice.encode ? encoded : inlined);
            if (policy.Complete()) {
                policy.ChargeOutside(outside);
                outside = 0;
                decisions.push_back(policy.Decide());
            }
        }
    }
};

void HandoffPolicyDecidesFromTheCostItIsGiven() {
    constexpr auto Probe = CommandEncoder::ProbeWindows;
    constexpr auto Half = Probe / 2;
    constexpr auto Min = CommandEncoder::SettledSpanMin;
    constexpr auto Max = CommandEncoder::SettledSpanMax;
    for (const bool encodedWins : {true, false}) {
        const std::string mode = encodedWins ? "encoded" : "inline";
        PolicyRun run;
        const std::uint64_t cheap = 1000;
        const std::uint64_t dear = 5000;
        run.Windows(CommandEncoder::ProbeBlock, encodedWins ? cheap : dear, encodedWins ? dear : cheap);
        Require(run.inlined == 0, "the first probe block of a " + mode + " run was not encoded");
        run.Windows(Probe - CommandEncoder::ProbeBlock, encodedWins ? cheap : dear, encodedWins ? dear : cheap);
        Require(run.encoded == Half && run.inlined == Half, "the first probe of a " + mode + " run did not split its windows evenly");
        Require(run.decisions.size() == 1, "the first probe of a " + mode + " run made " + std::to_string(run.decisions.size()) + " decisions");
        const auto& first = run.decisions.front();
        Require(first.encode == encodedWins && first.windows == CommandEncoder::ProbeBlock && first.encodedNs == CommandEncoder::ProbeBlock * (encodedWins ? cheap : dear) && first.inlineNs == CommandEncoder::ProbeBlock * (encodedWins ? dear : cheap) && first.span == Min, "the first decision of a " + mode + " run reported the wrong choice, costs or span");
        std::uint64_t span = Min;
        for (std::uint32_t probe = 2; probe <= 8; ++probe) {
            const auto before = encodedWins ? run.inlined : run.encoded;
            run.Windows(span + Probe, encodedWins ? cheap : dear, encodedWins ? dear : cheap);
            Require((encodedWins ? run.inlined : run.encoded) - before == Half, "a settled " + mode + " span and its probe ran the losing mode for " + std::to_string((encodedWins ? run.inlined : run.encoded) - before) + " windows, not one probe's half");
            span = std::min(Max, span * 2);
            Require(run.decisions.size() == probe && run.decisions.back().encode == encodedWins && run.decisions.back().span == span, "probe " + std::to_string(probe) + " of a " + mode + " run did not keep its choice and double its span to " + std::to_string(span));
        }
        Require(Half * 1000 / (Max + Probe) < 8, "a settled hand-off spends more than 0.8 percent of its windows in the losing mode");
    }
    {
        constexpr std::uint64_t Batch = 512;
        constexpr std::uint64_t Batches = 12;
        PolicyRun run;
        for (std::uint64_t batch = 0; batch < Batches; ++batch) {
            run.Windows(Batch - 1, 500, 3300);
            run.Windows(1, 500, 3300, 3300);
        }
        const auto windows = Batch * Batches;
        Require(!run.decisions.empty() && std::ranges::all_of(run.decisions, [](const auto& decision) { return decision.encode; }), "a long-batch run whose encoded windows and batch-end drains cost less than recording inline did not keep the encoder");
        Require(run.inlined * 100 <= windows * 15, "a long-batch run recorded " + std::to_string(run.inlined) + " of " + std::to_string(windows) + " windows inline although the encoder took each draw's recording off the producer");
    }
    {
        PolicyRun run;
        run.Windows(Probe, 1000, 1500, 1000);
        Require(run.decisions.size() == 1 && !run.decisions.back().encode, "waits outside the windows that follow encoded windows were not charged to the encoder");
        Require(run.decisions.back().encodedNs == CommandEncoder::ProbeBlock * 2000, "an encoded probe block with its outside waits cost " + std::to_string(run.decisions.back().encodedNs) + " ns, not " + std::to_string(CommandEncoder::ProbeBlock * 2000));
    }
    {
        PolicyRun preempted;
        preempted.Windows(CommandEncoder::ProbeBlock - 1, 1000, 1500);
        preempted.Windows(1, 4000000, 1500);
        preempted.Windows(Probe - CommandEncoder::ProbeBlock, 1000, 1500);
        Require(preempted.decisions.size() == 1 && preempted.decisions.back().encode, "one preempted window in one encoded probe block made the hand-off go inline");
        PolicyRun everyBlock;
        for (std::uint64_t block = 0; block < CommandEncoder::ProbeWindows / CommandEncoder::ProbeBlock; ++block) {
            everyBlock.Windows(CommandEncoder::ProbeBlock - 1, 1000, 1500);
            everyBlock.Windows(1, block % 2 == 0 ? 100000 : 1500, 1500);
        }
        Require(everyBlock.decisions.size() == 1 && !everyBlock.decisions.back().encode, "a wait in every encoded probe block was not charged to the encoder");
    }
    {
        PolicyRun run;
        run.Windows(Probe, 5000, 1000);
        run.Windows(Min, 5000, 1000);
        Require(run.decisions.size() == 1 && !run.decisions.back().encode, "the setup for a final encoded probe block did not settle inline");
        auto& policy = run.policy;
        constexpr std::uint64_t Drain = 100000;
        std::uint64_t outside = 0;
        for (std::uint64_t window = 0; window < Probe; ++window) {
            const auto choice = policy.Next();
            Require(choice.timed, "a probe window was not timed");
            policy.ChargeOutside(outside);
            policy.Charge(choice.encode ? 1000 : 1500);
            outside = choice.encode && window % CommandEncoder::ProbeBlock == CommandEncoder::ProbeBlock - 1 ? Drain : 0;
        }
        Require(policy.Complete() && policy.LastEncoded(), "the probe after an inline span did not end with an encoded block");
        policy.ChargeOutside(outside);
        const auto decision = policy.Decide();
        Require(!decision.encode && decision.encodedNs == CommandEncoder::ProbeBlock * 1000 + Drain, "the drain after the final encoded probe block was not charged to it (encoded block " + std::to_string(decision.encodedNs) + " ns)");
    }
    {
        PolicyRun run;
        run.Windows(Probe, 2000, 2000);
        Require(run.decisions.size() == 1 && run.decisions.back().encode, "a hand-off that costs exactly what inline recording costs was not kept");
    }
    {
        PolicyRun run;
        run.Windows(Probe, 1000, 5000);
        run.Windows(Min + 2048 + 4096 + 8192 + 2 * Max + 6 * Probe, 1000, 5000);
        Require(run.decisions.back().encode && run.decisions.back().span == Max, "a long encoded run did not settle at the longest span");
        const auto decided = run.decisions.size();
        run.Windows(Max + Probe, 5000, 1000);
        Require(run.decisions.size() == decided + 1 && !run.decisions.back().encode && run.decisions.back().span == Min, "a hand-off that started losing was not dropped within one settled span and probe, with the span reset");
    }
}

void HandoffIgnoresAnotherThreadsWaits() {
    Reset();
    const auto device = Handle<VkDevice>(0x5b);
    const auto commands = Handle<VkCommandBuffer>(0x1b00);
    DeviceFunctions table{};
    table.cmdDraw = &BurnInstanceDraw;
    const auto attached = Attached(device, table);
    auto& encoder = *attached;
    constexpr std::uint32_t ForeignWaitUs = 30000;
    constexpr std::uint64_t Windows = CommandEncoder::ProbeWindows + 600;
    constexpr std::uint64_t EncodedProbeBlocks = CommandEncoder::ProbeWindows / CommandEncoder::ProbeBlock / 2;
    std::uint64_t inlined = 0;
    {
        const SimulatedTime time(encoder, commands, 0);
        for (std::uint64_t window = 0; window < Windows; ++window) {
            const bool encoded = encoder.Admit(CommandEncoder::Handoff::Adaptive);
            const bool lastOfEncodedBlock = window < CommandEncoder::ProbeWindows && encoded && window % CommandEncoder::ProbeBlock == CommandEncoder::ProbeBlock - 1;
            if (encoded) encoder.Open(commands, RecordingOf(commands));
            table.cmdDraw(commands, 3, 1, 0, encoded ? (lastOfEncodedBlock ? ForeignWaitUs : 0u) : 50u);
            if (encoded) {
                encoder.Close();
            } else {
                encoder.EndInline();
                ++inlined;
            }
            if (lastOfEncodedBlock) std::thread([&] { AgcDriver::Graphics::BeforeCommandLookup(device); }).join();
        }
        encoder.Quiesce();
        time.RequireReleased();
        Require(time.ForeignWaits() == EncodedProbeBlocks, "lookups on another thread waited " + std::to_string(time.ForeignWaits()) + " times for the replay of the " + std::to_string(EncodedProbeBlocks) + " encoded probe blocks");
    }
    Require(inlined == CommandEncoder::ProbeWindows / 2, "the adaptive hand-off recorded " + std::to_string(inlined) + " of " + std::to_string(Windows) + " windows inline, not the " + std::to_string(CommandEncoder::ProbeWindows / 2) + " of its probe's inline blocks, because another thread's wait for the encoder was charged to the producer's encoded windows");
}

void InlineSpansRunOnTheOriginalTable() {
    Reset();
    auto table = FakeTable();
    AgcDriver::Graphics::DeviceDispatch dispatch{&table};
    const auto device = Handle<VkDevice>(0x46);
    std::mt19937 random(23);
    CommandEncoder::SetDelayForTesting([] {
        thread_local std::mt19937 delay(5);
        if (delay() % 3 == 0) std::this_thread::sleep_for(std::chrono::microseconds(delay() % 120));
    });
    {
        auto attached = CommandEncoder::Attach(device, table, &dispatch);
        Require(attached != nullptr, "no command encoder slot was free");
        auto& encoder = *attached;
        DeviceFunctions current{};
        Oracle oracle{current, {}};
        const auto buffer = Handle<VkCommandBuffer>(0x300);
        auto& recording = RecordingOf(buffer);
        std::uint64_t inlineWindows = 0;
        for (int block = 0; block < 120; ++block) {
            const bool encoded = block % 2 == 0;
            const auto windows = 1 + random() % 12;
            if (!encoded) {
                Require(!encoder.Admit(CommandEncoder::Handoff::Never), "a window was handed off with hand-off off");
                Require(dispatch.active.load() == &dispatch.original, "an inline window ran on the encoder's table");
                current = *dispatch.active.load();
                for (std::uint32_t step = 0, steps = random() % 6; step < steps; ++step) oracle.call(random, buffer);
                encoder.StartSpan();
                encoder.EndInline();
                Require(encoder.Quiet(), "an inline span did not start quiet");
                for (std::uint32_t window = 1; window < windows; ++window) {
                    Require(encoder.SpanWindow(), "window " + std::to_string(window) + " of an inline span was not granted");
                    ++inlineWindows;
                    current = *dispatch.active.load();
                    Require(current.cmdDraw == &FakeDraw, "a window in an inline span reached the encoder's entry points");
                    for (std::uint32_t step = 0, steps = 1 + random() % 6; step < steps; ++step) oracle.call(random, buffer);
                }
                continue;
            }
            const auto before = encoder.Counts().commands;
            for (std::uint32_t window = 0; window < windows; ++window) {
                Require(encoder.Admit(CommandEncoder::Handoff::Always), "a window was not handed off with hand-off forced");
                encoder.Open(buffer, recording);
                Require(!encoder.Quiet() && dispatch.active.load() == &table, "an encoded window ran on the original table");
                current = *dispatch.active.load();
                for (std::uint32_t step = 0, steps = 1 + random() % 6; step < steps; ++step) oracle.call(random, buffer);
                encoder.Close();
            }
            if (block % 4 == 2) continue;
            encoder.Quiesce();
            Require(encoder.Counts().commands > before, "the encoded windows after an inline span deferred nothing");
        }
        encoder.Quiesce();
        Compare(oracle.expected, "inline spans between encoded windows");
        const auto counts = encoder.Counts();
        Require(counts.spans == 60 && counts.spanWindows == inlineWindows, "60 inline spans of " + std::to_string(inlineWindows) + " windows were counted as " + std::to_string(counts.spans) + " spans of " + std::to_string(counts.spanWindows));
        Require(counts.swaps == 119, "119 changes between inline and encoded windows swapped the device table " + std::to_string(counts.swaps) + " times");
    }
    CommandEncoder::SetDelayForTesting({});
    Require(dispatch.active.load() == &table, "the device kept the original table after its encoder was destroyed");
}

void SwitchFlipEndsTheInlineSpan() {
    Reset();
    auto table = FakeTable();
    AgcDriver::Graphics::DeviceDispatch dispatch{&table};
    const auto attached = CommandEncoder::Attach(Handle<VkDevice>(0x47), table, &dispatch);
    Require(attached != nullptr, "no command encoder slot was free");
    auto& encoder = *attached;
    Require(!encoder.Admit(CommandEncoder::Handoff::Never), "a window was handed off with hand-off off");
    encoder.StartSpan();
    encoder.EndInline();
    Require(encoder.SpanWindow() && encoder.SpanWindow(), "an inline span granted no window");
    const auto id = AgcDriver::Graphics::RuntimeSwitch::NoAdaptiveEncoder;
    const bool initial = AgcDriver::Graphics::RuntimeSwitches::Set(id);
    AgcDriver::Graphics::RuntimeSwitches::Assign(id, !initial);
    const bool granted = encoder.SpanWindow();
    const bool quiet = encoder.Quiet();
    AgcDriver::Graphics::RuntimeSwitches::Assign(id, initial);
    Require(!granted, "an inline span outlived a runtime switch flip, so an APS5_AB phase would keep the previous arm");
    Require(!quiet, "an inline span ended by a switch flip still reported nothing posted");
    AgcDriver::Graphics::RuntimeSwitches::Assign(id, initial);
    Require(!encoder.SpanWindow(), "a switch assigned its current value restarted an ended span");
}

void UnwindAfterASpanStillSettles() {
    Reset();
    auto table = FakeTable();
    AgcDriver::Graphics::DeviceDispatch dispatch{&table};
    const auto attached = CommandEncoder::Attach(Handle<VkDevice>(0x48), table, &dispatch);
    Require(attached != nullptr, "no command encoder slot was free");
    auto& encoder = *attached;
    const auto commands = Handle<VkCommandBuffer>(0x910);
    Require(!encoder.Admit(CommandEncoder::Handoff::Never), "a window was handed off with hand-off off");
    encoder.StartSpan();
    encoder.EndInline();
    CommandEncoder::SetDelayForTesting([] { std::this_thread::sleep_for(std::chrono::milliseconds(30)); });
    std::size_t recordedAtCatch = 0;
    try {
        const CommandEncoder::UnwindQuiesce guard(attached.get());
        Require(encoder.Admit(CommandEncoder::Handoff::Always), "a window was not handed off with hand-off forced");
        encoder.Open(commands, RecordingOf(commands));
        dispatch.active.load()->cmdDraw(commands, 1, 1, 0, 0);
        dispatch.active.load()->cmdDraw(commands, 2, 1, 0, 0);
        encoder.Close();
        throw std::runtime_error("injected failure after the window closed");
    } catch (const std::runtime_error&) {
        std::lock_guard lock(logMutex);
        recordedAtCatch = recorded[commands].size();
    }
    CommandEncoder::SetDelayForTesting({});
    Require(recordedAtCatch == 2, "a guard made during an inline span skipped the unwind drain after an encoded window: " + std::to_string(recordedAtCatch) + " of 2 commands recorded");
}

void SecondEncoderOnATableIsRefused() {
    Reset();
    auto table = FakeTable();
    AgcDriver::Graphics::DeviceDispatch dispatch{&table};
    auto first = CommandEncoder::Attach(Handle<VkDevice>(0x49), table, &dispatch);
    Require(first != nullptr, "no command encoder slot was free");
    const auto patched = table.cmdDraw;
    bool refused = false;
    try {
        static_cast<void>(CommandEncoder::Attach(Handle<VkDevice>(0x49), table, &dispatch));
    } catch (const std::logic_error&) {
        refused = true;
    }
    Require(refused, "a second encoder was attached to a device table another encoder already patches");
    Require(table.cmdDraw == patched && dispatch.original.cmdDraw == &FakeDraw, "a refused attach changed the device table or its original entries");
    Require(!first->Admit(CommandEncoder::Handoff::Never), "a window was handed off with hand-off off");
    first->EndInline();
    Require(dispatch.active.load() == &dispatch.original, "the table's encoder did not swap it for an inline window after a refused attach");
    first.reset();
    Require(table.cmdDraw == &FakeDraw && dispatch.active.load() == &table, "the table's encoder did not restore it after a refused attach");
    Require(CommandEncoder::Attach(Handle<VkDevice>(0x49), table, &dispatch) != nullptr, "a device table whose encoder was destroyed did not take a new one");
}

void ForeignCallsDuringSwaps() {
    Reset();
    auto table = FakeTable();
    AgcDriver::Graphics::DeviceDispatch dispatch{&table};
    const auto attached = CommandEncoder::Attach(Handle<VkDevice>(0x4a), table, &dispatch);
    Require(attached != nullptr, "no command encoder slot was free");
    auto& encoder = *attached;
    const auto own = Handle<VkCommandBuffer>(0x920);
    const auto foreign = Handle<VkCommandBuffer>(0x930);
    constexpr std::uint32_t Calls = 20000;
    std::atomic<bool> started{false};
    std::thread other([&] {
        started.store(true);
        for (std::uint32_t call = 0; call < Calls; ++call) dispatch.active.load(std::memory_order_acquire)->cmdDraw(foreign, call, 1, 0, 0);
    });
    while (!started.load()) std::this_thread::yield();
    std::uint32_t drawn = 0;
    for (int round = 0; round < 400; ++round) {
        if (round % 2 == 0) {
            static_cast<void>(encoder.Admit(CommandEncoder::Handoff::Never));
            encoder.StartSpan();
            dispatch.active.load()->cmdDraw(own, drawn++, 1, 0, 0);
            encoder.EndInline();
            continue;
        }
        static_cast<void>(encoder.Admit(CommandEncoder::Handoff::Always));
        encoder.Open(own, RecordingOf(own));
        dispatch.active.load()->cmdDraw(own, drawn++, 1, 0, 0);
        encoder.Close();
    }
    other.join();
    encoder.Quiesce();
    std::lock_guard lock(logMutex);
    const auto& calls = recorded[foreign];
    Require(calls.size() == Calls, "a thread recording its own command buffer while the device table swapped recorded " + std::to_string(calls.size()) + " of " + std::to_string(Calls) + " draws");
    for (std::uint32_t call = 0; call < Calls; ++call) Require(calls[call] == "draw " + std::to_string(call) + " 1 0 0", "a draw on another thread's command buffer was reordered while the device table swapped");
    const auto& mine = recorded[own];
    Require(mine.size() == drawn, "the producer recorded " + std::to_string(mine.size()) + " of " + std::to_string(drawn) + " draws across swaps");
    for (std::uint32_t call = 0; call < drawn; ++call) Require(mine[call] == "draw " + std::to_string(call) + " 1 0 0", "the producer's draws were reordered across table swaps");
}

int main(int argc, char** argv) {
    try {
        if (argc > 1 && std::string(argv[1]) == "--bench") return HandoffBench();
        if (argc > 1 && std::string(argv[1]) == "--wait-on-the-encoder-thread") {
            std::signal(SIGABRT, [](int) { std::_Exit(0); });
            WaitOnTheEncoderThread();
            std::cerr << "a wait on the encoder thread returned instead of stopping the process\n";
            return 1;
        }
#ifdef _WIN32
        _putenv_s("APS5_HANDOFF_SPIN_US", "150");
#else
        setenv("APS5_HANDOFF_SPIN_US", "150", 1);
#endif
        for (std::uint32_t seed = 1; seed <= 6; ++seed) RandomProgramRecordsWhatInlineRecords(seed, seed % 2 == 0);
        CompareRejectsDrawsOnOtherBuffers();
        OtherThreadsRecordDirectlyWhileAWindowIsOpen();
        HookDuringUnencodedOpsWaits();
        EveryCommandOfTheTableIsInterposed();
        NestedWindowKeepsOrder();
        ExecuteCommandsKeepsOrder();
        DepthBiasCarriesItsRepresentation();
        LargeRecordsSpanChunks();
        TransfersAndQueriesInAWindowNeverWait();
        PackedRecordsSkipAFailedRecording();
        QueriesKeepOrderWithTheirRecording();
        UnwindingSettlesQueuedRecording();
        OwnersOutliveTheUnwindDrain();
        ForeignThreadCannotProduceIntoAnOpenWindow();
        ForeignLookupWhileAWindowIsOpenProceeds();
        RetirementWaitsForALookupInFlight();
        LookupsSurviveSlotChurn();
        RawCallAfterLookupKeepsOrder();
        FailedReplayStaysWithItsRecording();
        FinishCarriesAnUnreportedFailure();
        DirectCallsSkipAFailedRecording();
        AppendFailureKeepsTheWindow();
        DevicesPastTheSlotsRecordInline();
        FailedWorkerStartFreesItsPoolAndSlot();
        PostingNeverAllocates();
        ProducerAheadOfTheChunkPoolWaits();
        ChunkPoolWaitsReachTheTrace();
        EncoderParksBetweenSpacedPosts();
        ReplayFailureNeedsNoAllocation();
        WaitsAreAttributedToTheirCallSites();
        ResolvedLookupsKeepTheirCallSites();
        SitesAreCountedOnlyWhenProfiled();
        HandoffPolicyFollowsItsMeasuredCost();
        HandoffChargesTheLastProbeBlocksBacklog();
        HandoffPolicyDecidesFromTheCostItIsGiven();
        HandoffIgnoresAnotherThreadsWaits();
        InlineSpansRunOnTheOriginalTable();
        SwitchFlipEndsTheInlineSpan();
        UnwindAfterASpanStillSettles();
        SecondEncoderOnATableIsRefused();
        ForeignCallsDuringSwaps();
        std::cout << "command encoder tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
