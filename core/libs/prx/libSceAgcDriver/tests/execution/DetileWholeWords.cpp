#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

namespace Graphics {

struct TextureDetilerTestAccess {
    static bool WordModules(const TextureDetiler& detiler) { return detiler.wordModule != VK_NULL_HANDLE || detiler.imageWordModule != VK_NULL_HANDLE; }
};

}

}

namespace {

using namespace AgcDriver::Graphics;

std::uint32_t parity(std::uint32_t mask, std::uint32_t x, std::uint32_t y) {
    return static_cast<std::uint32_t>(std::popcount((x & mask & 0xfffu) ^ ((y << 12u) & mask & 0xfff000u))) & 1u;
}

std::uint8_t elementByte(std::uint32_t x, std::uint32_t y, std::uint32_t byte) {
    return static_cast<std::uint8_t>(x * 7u + y * 13u + byte * 101u + (x >> 4u) * 3u + (y >> 3u) * 5u);
}

void submit(const Context& context, CommandBatch& batch) {
    const VkMemoryBarrier toHost{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &toHost, 0, nullptr, 0, nullptr);
    batch.SubmitAndWait();
}

void detile(const Context& context, TextureDetiler& detiler, TextureTileMode mode, std::uint32_t bytes) {
    constexpr std::array<std::uint32_t, 2> formats{1u, 7u};
    const auto geometry = GcnTiling(mode, bytes);
    const auto width = geometry.blockWidth * 2u;
    const auto height = geometry.blockHeight * 2u;
    const auto mip = ComputeGcnMipLayout(mode, formats[std::countr_zero(bytes)], width, height, width, false, 1u).front();
    const auto what = "PS4 tile mode " + std::to_string(static_cast<int>(mode)) + " at " + std::to_string(bytes) + " bytes";
    Buffer tiled(context, static_cast<std::size_t>(mip.tiledSize), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer linear(context, static_cast<std::size_t>(mip.linearSize), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    std::memset(tiled.Bytes().data(), 0, tiled.Bytes().size());
    std::memset(linear.Bytes().data(), 0xcd, linear.Bytes().size());
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            std::uint32_t inBlock = 0, split = 0;
            for (std::uint32_t bit = 0; bit < 16u; ++bit) inBlock |= parity(geometry.equation[bit], x, y) << bit;
            for (std::uint32_t bit = 0; bit < 4u; ++bit) split |= parity(geometry.splitMasks[bit], x, y) << bit;
            const auto block = static_cast<std::uint64_t>(y / geometry.blockHeight) * mip.blocksPerRow + x / geometry.blockWidth;
            const auto offset = block * geometry.blockBytes + inBlock + static_cast<std::uint64_t>(split) * mip.gcnSplitStride;
            Require(offset + bytes <= tiled.Bytes().size(), what + ": an element lies outside the tiled surface");
            for (std::uint32_t byte = 0; byte < bytes; ++byte) tiled.Bytes()[offset + byte] = static_cast<std::byte>(elementByte(x, y, byte));
        }
    }
    CommandBatch batch(context);
    detiler.BeginBatch();
    detiler.Dispatch(batch.Handle(), mode, bytes, tiled.Handle(), 0, linear.Handle(), 0, mip);
    submit(context, batch);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            for (std::uint32_t byte = 0; byte < bytes; ++byte) {
                const auto got = static_cast<std::uint8_t>(linear.Bytes()[static_cast<std::size_t>(y) * mip.pitchBytes + static_cast<std::size_t>(x) * bytes + byte]);
                if (got != elementByte(x, y, byte)) Require(false, what + ": element " + std::to_string(x) + "," + std::to_string(y) + " byte " + std::to_string(byte) + " detiled as " + std::to_string(got) + ", expected " + std::to_string(elementByte(x, y, byte)));
            }
        }
    }
}

void retile(const Context& context, TextureDetiler& detiler, std::uint32_t bytes) {
    constexpr auto mode = TextureTileMode::kStandard4KB;
    const auto block = ThinBlockLayout(mode, bytes);
    const auto width = block[1] * 2u;
    const auto height = block[2] * 2u;
    const auto mip = ComputeElementMipLayout(mode, bytes, width, height, 1u).front();
    const auto what = "SW_4KB_S at " + std::to_string(bytes) + " bytes";
    Buffer linear(context, static_cast<std::size_t>(mip.linearSize), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer tiled(context, static_cast<std::size_t>(mip.tiledSize), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer back(context, static_cast<std::size_t>(mip.linearSize), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    std::memset(linear.Bytes().data(), 0, linear.Bytes().size());
    std::memset(tiled.Bytes().data(), 0, tiled.Bytes().size());
    std::memset(back.Bytes().data(), 0xcd, back.Bytes().size());
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            for (std::uint32_t byte = 0; byte < bytes; ++byte) linear.Bytes()[static_cast<std::size_t>(y) * mip.pitchBytes + static_cast<std::size_t>(x) * bytes + byte] = static_cast<std::byte>(elementByte(x, y, byte));
        }
    }
    {
        CommandBatch batch(context);
        detiler.BeginBatch();
        detiler.Dispatch(batch.Handle(), mode, bytes, linear.Handle(), 0, tiled.Handle(), 0, mip, true);
        submit(context, batch);
    }
    {
        CommandBatch batch(context);
        detiler.BeginBatch();
        detiler.Dispatch(batch.Handle(), mode, bytes, tiled.Handle(), 0, back.Handle(), 0, mip);
        submit(context, batch);
    }
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            for (std::uint32_t byte = 0; byte < bytes; ++byte) {
                const auto got = static_cast<std::uint8_t>(back.Bytes()[static_cast<std::size_t>(y) * mip.pitchBytes + static_cast<std::size_t>(x) * bytes + byte]);
                if (got != elementByte(x, y, byte)) Require(false, what + ": element " + std::to_string(x) + "," + std::to_string(y) + " byte " + std::to_string(byte) + " came back as " + std::to_string(got) + ", expected " + std::to_string(elementByte(x, y, byte)));
            }
        }
    }
}

void linearWindow(const Context& context, TextureDetiler& detiler, std::uint32_t bytes, std::uint32_t width, const DetileWindow& window, const std::string& what) {
    constexpr std::uint32_t height = 11u;
    TileMipLayout layout{};
    layout.width = width;
    layout.height = height;
    layout.pitchBytes = width * bytes + (bytes == 1u ? 3u : 2u);
    layout.linearSize = static_cast<std::uint64_t>(layout.pitchBytes) * height;
    layout.tiledSize = layout.linearSize;
    const auto size = static_cast<std::size_t>(layout.linearSize);
    Buffer source(context, (size + 3u) / 4u * 4u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer destination(context, (size + 3u) / 4u * 4u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    for (std::size_t index = 0; index < source.Bytes().size(); ++index) source.Bytes()[index] = static_cast<std::byte>(index * 37u + 11u);
    std::memset(destination.Bytes().data(), 0xcd, destination.Bytes().size());
    CommandBatch batch(context);
    detiler.BeginBatch();
    detiler.Dispatch(batch.Handle(), TextureTileMode::kLinear, bytes, source.Handle(), 0, destination.Handle(), 0, layout, false, 0, false, window);
    submit(context, batch);
    std::vector<bool> moved(destination.Bytes().size());
    const auto gridEnd = window.columnEnd == 0u ? width : std::min(width, window.columnBegin + (window.columnEnd - window.columnBegin + 7u) / 8u * 8u);
    for (std::uint32_t y = window.rowBegin; y < height; ++y) {
        for (std::uint32_t x = window.columnBegin; x < gridEnd; ++x) {
            const auto offset = y * layout.pitchBytes + x * bytes;
            if (offset < window.rangeBegin || offset >= window.rangeEnd) continue;
            for (std::uint32_t byte = 0; byte < bytes; ++byte) moved[offset + byte] = true;
        }
    }
    for (std::size_t index = 0; index < moved.size(); ++index) {
        const auto expected = moved[index] ? source.Bytes()[index] : std::byte{0xcd};
        if (destination.Bytes()[index] != expected) Require(false, what + ": byte " + std::to_string(index) + " is " + std::to_string(std::to_integer<int>(destination.Bytes()[index])) + ", expected " + std::to_string(std::to_integer<int>(expected)));
    }
}

void partialWords(const Context& context) {
    TextureDetiler detiler(context);
    for (const auto bytes : {1u, 2u}) {
        for (const auto width : {1u, 2u, 3u, 5u, 31u, 32u, 33u, 67u}) {
            const auto what = std::to_string(bytes) + "-byte linear move, width " + std::to_string(width);
            linearWindow(context, detiler, bytes, width, {}, what);
            DetileWindow range{};
            range.rangeBegin = 3u * bytes;
            range.rangeEnd = (width * 4u + 5u) * bytes;
            linearWindow(context, detiler, bytes, width, range, what + ", range");
            if (width < 5u) continue;
            DetileWindow columns{};
            columns.columnBegin = 3u;
            columns.rowBegin = 2u;
            linearWindow(context, detiler, bytes, width, columns, what + ", from column 3");
            columns.columnEnd = 5u;
            linearWindow(context, detiler, bytes, width, columns, what + ", columns 3 to 5");
        }
    }
}

void movesAfterIdle(const Context& context) {
    constexpr std::uint32_t extent = 1024u;
    constexpr std::uint32_t rounds = 24u;
    TextureDetiler detiler(context);
    for (const auto bytes : {1u, 2u}) {
        TileMipLayout layout{};
        layout.width = extent;
        layout.height = extent;
        layout.pitchBytes = extent * bytes;
        layout.linearSize = static_cast<std::uint64_t>(layout.pitchBytes) * extent;
        layout.tiledSize = layout.linearSize;
        const auto size = static_cast<std::size_t>(layout.linearSize);
        Buffer source(context, size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        Buffer destination(context, size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        std::vector<std::byte> expected(size);
        std::uint32_t state = 0x9e3779b9u;
        for (auto& value : expected) {
            state = state * 1664525u + 1013904223u;
            value = static_cast<std::byte>(state >> 24u);
        }
        std::memcpy(source.Bytes().data(), expected.data(), size);
        for (std::uint32_t round = 0; round < rounds; ++round) {
            std::memset(destination.Bytes().data(), round % 2u == 0u ? 0x00 : 0xff, size);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            CommandBatch batch(context);
            detiler.BeginBatch();
            detiler.Dispatch(batch.Handle(), TextureTileMode::kLinear, bytes, source.Handle(), 0, destination.Handle(), 0, layout);
            submit(context, batch);
            if (std::memcmp(destination.Bytes().data(), expected.data(), size) != 0) {
                std::vector<std::byte> got(destination.Bytes().begin(), destination.Bytes().begin() + static_cast<std::ptrdiff_t>(size));
                std::size_t wrong = 0;
                for (std::size_t index = 0; index < size; ++index) wrong += got[index] != expected[index] ? 1u : 0u;
                Require(false, std::to_string(bytes) + "-byte elements after an idle GPU: " + std::to_string(wrong) + " of " + std::to_string(size) + " bytes wrong in round " + std::to_string(round));
            }
        }
    }
}

void moveSmallElements(const Context& context) {
    TextureDetiler detiler(context);
    using enum TextureTileMode;
    for (const auto bytes : {1u, 2u}) {
        for (const auto mode : {kGcnThin1D, kGcnDisplay2D, kGcnThin2D, kGcnDepth2D64}) detile(context, detiler, mode, bytes);
        retile(context, detiler, bytes);
    }
    Require(AgcDriver::Graphics::TextureDetilerTestAccess::WordModules(detiler), "1- and 2-byte elements did not use the whole-word shader");
}

void selection() {
    for (const auto bytes : {1u, 2u, 4u, 8u, 16u}) {
        for (const bool equation : {false, true}) {
            for (const bool retile : {false, true}) {
                for (const bool image : {false, true}) {
                    const bool expected = bytes < 4u && (image ? retile && !equation : !retile || !equation);
                    Require(TextureDetiler::MovesWholeWords(bytes, equation, retile, image) == expected, "wrong shader choice for " + std::to_string(bytes) + " bytes, equation " + std::to_string(equation) + ", retile " + std::to_string(retile) + ", image " + std::to_string(image));
                }
            }
        }
    }
}

}

int main() {
    try {
        selection();
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        {
            const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
            moveSmallElements(context);
            partialWords(context);
            movesAfterIdle(context);
            device->WaitIdle();
        }
        device.reset();
        std::puts("detile whole-word tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
