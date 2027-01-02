#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/DrawWriteRanges.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "BdaAbi.hpp"
#include "Recompiler.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using Range = std::pair<std::uint64_t, std::uint64_t>;
using Ranges = std::vector<Range>;

void Require(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("draw write ranges: " + what);
}

bool Contains(const Ranges& ranges, std::uint64_t begin, std::uint64_t end) {
    return std::any_of(ranges.begin(), ranges.end(), [&](const Range& range) { return range.first <= begin && end <= range.second; });
}

bool Touches(const Ranges& ranges, std::uint64_t begin, std::uint64_t end) {
    return std::any_of(ranges.begin(), ranges.end(), [&](const Range& range) { return range.first < end && begin < range.second; });
}

std::array<std::uint32_t, 8> ImageWords(std::uint64_t base, std::uint32_t width, std::uint32_t height) {
    std::array<std::uint32_t, 8> words{};
    const auto base40 = base >> 8u;
    words[0] = static_cast<std::uint32_t>(base40);
    words[1] = static_cast<std::uint32_t>((base40 >> 32u) & 0xffu) | (56u << 20u) | (((width - 1u) & 0x3u) << 30u);
    words[2] = ((width - 1u) >> 2u) | ((height - 1u) << 14u);
    words[3] = 4u | (5u << 3u) | (6u << 6u) | (7u << 9u) | (9u << 28u);
    return words;
}

}

int main() {
    try {
        using AgcDriver::DriverDetail::DrawWriteRanges;
        constexpr std::uint64_t written = 0x100000000ull;
        constexpr std::uint64_t readOnly = 0x200000000ull;
        ShaderRecompiler::RecompileResult program;
        ShaderRecompiler::DescriptorBinding images;
        images.kind = ShaderRecompiler::DescriptorKind::StorageImage;
        images.role = ShaderRecompiler::DescriptorRole::GuestImages;
        images.count = 2;
        for (const auto base : {written, readOnly}) {
            const auto words = ImageWords(base, 256, 128);
            images.guestDescriptor.insert(images.guestDescriptor.end(), words.begin(), words.end());
        }
        images.imageWritten = {true, false};
        program.bindings.push_back(images);
        const std::array<AgcDriver::Graphics::CompiledShader, 1> stages{{{ShaderRecompiler::ShaderStage::Fragment, &program, 0}}};
        AgcDriver::Graphics::State state{};
        const auto resource = AgcDriver::Graphics::DecodeTextureResource(std::span<const std::uint32_t>(images.guestDescriptor).subspan(0, 8));
        const auto surfaceBytes = AgcDriver::Graphics::DescribeSurface(resource).guestBytes;
        Require(resource.baseAddress == written && surfaceBytes >= 256u * 128u * 4u, "the test T# does not decode as meant");
        for (const bool exact : {false, true}) {
            const auto ranges = DrawWriteRanges(state, stages, exact);
            Require(Contains(ranges, written, written + surfaceBytes), "a storage image the draw stores to is not a write range");
            Require(!Touches(ranges, readOnly, readOnly + surfaceBytes), "a storage image the draw only reads is a write range");
        }
        program.bindings[0].imageWritten.clear();
        Require(Contains(DrawWriteRanges(state, stages, true), readOnly, readOnly + surfaceBytes), "an image without written flags is not a write range");
        auto nullImage = ImageWords(0, 256, 128);
        nullImage[0] = 0;
        nullImage[1] &= ~0xffu;
        std::copy(nullImage.begin(), nullImage.end(), program.bindings[0].guestDescriptor.begin() + 8);
        program.bindings[0].imageWritten = {true, true};
        for (const bool exact : {false, true}) {
            const auto ranges = DrawWriteRanges(state, stages, exact);
            Require(Contains(ranges, written, written + surfaceBytes), "a written image next to a null one is not a write range");
            Require(!Touches(ranges, 0, surfaceBytes), "a null storage image is a write range");
        }
        bool bounded = false;
        const auto dispatchRanges = AgcDriver::DriverDetail::DispatchWriteRanges(program, bounded);
        Require(bounded, "a dispatch whose written images are a real one and a null one is not bounded");
        Require(Contains(dispatchRanges, written, written + surfaceBytes), "a written image next to a null one is not a dispatch write range");
        Require(!Touches(dispatchRanges, 0, surfaceBytes), "a null storage image is a dispatch write range");
        auto typeZero = ImageWords(0x500000000ull, 256, 128);
        typeZero[3] &= 0x0fffffffu;
        auto typeOne = typeZero;
        typeOne[3] |= 1u << 28u;
        const std::array<std::uint32_t, 8> reported{0x04efd000u, 0x00040011u, 0x00017a00u, 0x00005204u, 0x0af00000u, 0u, 0x00000612u, 0x00fff000u};
        for (const auto& [words, base] : {std::pair{typeZero, 0x500000000ull}, std::pair{typeOne, 0x500000000ull}, std::pair{reported, 0x1104efd00000ull}}) {
            std::copy(words.begin(), words.end(), program.bindings[0].guestDescriptor.begin() + 8);
            for (const bool exact : {false, true}) {
                const auto ranges = DrawWriteRanges(state, stages, exact);
                Require(Contains(ranges, written, written + surfaceBytes), "a written image next to a TYPE 0 or 1 one is not a write range");
                Require(!Touches(ranges, base, base + surfaceBytes), "a TYPE 0 or 1 storage image is a write range");
            }
            bool typedBounded = false;
            const auto typedRanges = AgcDriver::DriverDetail::DispatchWriteRanges(program, typedBounded);
            Require(typedBounded && Contains(typedRanges, written, written + surfaceBytes), "a dispatch whose written images are a real one and a TYPE 0 or 1 one lost the real one");
            Require(!Touches(typedRanges, base, base + surfaceBytes), "a TYPE 0 or 1 storage image is a dispatch write range");
        }
        const auto withBinding = [&](ShaderRecompiler::DescriptorRole role) {
            auto result = program;
            result.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
            ShaderRecompiler::DescriptorBinding binding;
            binding.kind = ShaderRecompiler::DescriptorKind::StorageBuffer;
            binding.role = role;
            binding.count = 1;
            result.bindings.push_back(binding);
            return result;
        };
        auto faultOnly = withBinding(ShaderRecompiler::DescriptorRole::FaultBuffer);
        const auto faultRanges = AgcDriver::DriverDetail::DispatchWriteRanges(faultOnly, bounded);
        Require(bounded, "a dispatch with a fault buffer and no address table is not bounded");
        Require(Contains(faultRanges, written, written + surfaceBytes), "a fault-buffer dispatch lost its written image");
        auto readingTable = withBinding(ShaderRecompiler::DescriptorRole::FaultBuffer);
        readingTable.bindings.push_back(withBinding(ShaderRecompiler::DescriptorRole::BdaPagetable).bindings.back());
        readingTable.bdaWrites = false;
        readingTable.spirv = std::vector<std::uint32_t>{0x07230203u, 0x00010300u, 0u, 1u, 0u};
        static_cast<void>(AgcDriver::DriverDetail::DispatchWriteRanges(readingTable, bounded));
        Require(bounded, "a dispatch that only reads through its address table is not bounded");
        auto storingTable = readingTable;
        storingTable.bdaWrites = true;
        static_cast<void>(AgcDriver::DriverDetail::DispatchWriteRanges(storingTable, bounded));
        Require(!bounded, "a dispatch that stores through its address table is bounded");
        auto gds = program;
        ShaderRecompiler::DescriptorBinding gdsBinding;
        gdsBinding.kind = ShaderRecompiler::DescriptorKind::StorageBuffer;
        gdsBinding.role = ShaderRecompiler::DescriptorRole::Gds;
        gdsBinding.count = 1;
        gds.bindings.push_back(gdsBinding);
        const auto gdsRanges = AgcDriver::DriverDetail::DispatchWriteRanges(gds, bounded);
        Require(bounded && Contains(gdsRanges, AgcDriver::Pm4::GdsAddress(), AgcDriver::Pm4::GdsAddress() + AgcDriver::Pm4::GdsBytes), "a GDS dispatch is unbounded or misses the GDS range");
        struct Buffer {
            std::uint64_t base;
            std::uint32_t bytes;
            Range whole;
        };
        constexpr std::uint64_t stored = 0x600000000ull;
        for (const auto& buffer : {Buffer{stored, 5u, {stored, stored + 8u}}, Buffer{stored + 2u, 5u, {stored, stored + 8u}}, Buffer{stored + 4u, 8u, {stored + 4u, stored + 12u}}}) {
            const auto name = std::to_string(buffer.bytes) + " bytes at +" + std::to_string(buffer.base - stored);
            ShaderRecompiler::DescriptorBinding bufferBinding;
            bufferBinding.kind = ShaderRecompiler::DescriptorKind::StorageBuffer;
            bufferBinding.role = ShaderRecompiler::DescriptorRole::GuestBuffers;
            bufferBinding.count = 1;
            bufferBinding.guestDescriptor = {static_cast<std::uint32_t>(buffer.base), static_cast<std::uint32_t>(buffer.base >> 32u), buffer.bytes, 0u};
            bufferBinding.bufferWritten = {true};
            ShaderRecompiler::RecompileResult buffers;
            buffers.bindings.push_back(bufferBinding);
            const std::array<AgcDriver::Graphics::CompiledShader, 1> users{{{ShaderRecompiler::ShaderStage::Fragment, &buffers, 0}}};
            const Ranges expected{buffer.whole};
            Require(DrawWriteRanges(state, users, true) == expected, "a draw storing to a buffer of " + name + " does not write its whole DWORDs");
            Require(AgcDriver::DriverDetail::DispatchWriteRanges(buffers, bounded) == expected && bounded, "a dispatch storing to a buffer of " + name + " does not write its whole DWORDs");
            buffers.bindings[0].bufferWritten = {false};
            Require(DrawWriteRanges(state, users, true).empty(), "a draw reading a buffer of " + name + " writes it");
            Require(AgcDriver::DriverDetail::QueuedDrawReadRanges({}, users) == expected, "a queued draw reading a buffer of " + name + " does not read its whole DWORDs");
        }
        AgcDriver::Graphics::State targets{};
        targets.hasColorTarget = true;
        auto& color = targets.color;
        color.address = 0x300000000ull;
        color.surfaceAddress = color.address;
        color.extent = {1920, 1080};
        color.tileMode = AgcDriver::Graphics::ColorTileMode::RenderTarget;
        color.elementBytes = 4;
        const AgcDriver::Graphics::ColorTargetLayout layout(1920, 1080, color.tileMode, 4);
        color.bytes = layout.Bytes();
        color.dccAddress = 0x380000000ull;
        color.cmaskAddress = 0x3c0000000ull;
        color.cmaskBytes = AgcDriver::Graphics::CmaskBytes(1920, 1080);
        AgcDriver::Graphics::DepthTarget depth{};
        depth.address = 0x400000000ull;
        depth.stencilAddress = 0x480000000ull;
        depth.extent = {1920, 1080};
        depth.format = VK_FORMAT_D32_SFLOAT_S8_UINT;
        targets.depth = depth;
        const std::span<const AgcDriver::Graphics::CompiledShader> none;
        const auto exact = DrawWriteRanges(targets, none, true);
        const auto estimated = DrawWriteRanges(targets, none, false);
        std::size_t last = 0;
        for (std::uint32_t y = 0; y < 1080; y += 7) {
            for (std::uint32_t x = 0; x < 1920; x += 5) last = std::max(last, layout.Offset(x, y));
        }
        last = std::max(last, layout.Offset(1919, 1079));
        Require(last + 4 <= color.bytes, "the color layout addresses past its bytes");
        Require(Contains(exact, color.address, color.address + color.bytes), "the exact color range misses the layout");
        Require(!Touches(exact, color.address + color.bytes, color.address + color.bytes + 1), "the exact color range runs past the layout");
        Require(Contains(exact, color.dccAddress, color.dccAddress + color.bytes / 256) && !Touches(exact, color.dccAddress + (color.bytes + 255) / 256, color.dccAddress + (color.bytes + 255) / 256 + 1), "the exact DCC range is not one key byte per 256 surface bytes");
        for (const auto& ranges : {exact, estimated}) {
            Require(Contains(ranges, color.cmaskAddress, color.cmaskAddress + color.cmaskBytes), "the CMASK of the color target is not a write range");
        }
        Require(!Touches(exact, color.cmaskAddress + color.cmaskBytes, color.cmaskAddress + color.cmaskBytes + 1), "the exact CMASK range runs past CmaskBytes");
        const auto depthBytes = AgcDriver::Graphics::DepthSliceBytes(depth.extent, 4);
        const auto stencilBytes = AgcDriver::Graphics::DepthSliceBytes(depth.extent, 1);
        Require(Contains(exact, depth.address, depth.address + depthBytes) && !Touches(exact, depth.address + depthBytes, depth.address + depthBytes + 1), "the exact depth range is not DepthSliceBytes");
        Require(Contains(exact, depth.stencilAddress, depth.stencilAddress + stencilBytes) && !Touches(exact, depth.stencilAddress + stencilBytes, depth.stencilAddress + stencilBytes + 1), "the exact stencil range is not DepthSliceBytes");
        for (const auto& [begin, end] : exact) Require(Contains(estimated, begin, end), "an exact range is not inside the estimates");
        for (const std::uint32_t samples : {1u, 2u, 4u, 8u}) {
            for (const std::uint32_t layers : {1u, 3u}) {
                for (const bool pitched : {false, true}) {
                    auto planeTargets = targets;
                    auto& planes = *planeTargets.depth;
                    planes.samples = samples;
                    planes.layers = layers;
                    const auto depthPlane = AgcDriver::Graphics::DepthPlaneBytes(planes, 4);
                    const auto stencilPlane = AgcDriver::Graphics::DepthPlaneBytes(planes, 1);
                    if (pitched) {
                        planes.depthSlicePitch = static_cast<std::uint32_t>(depthPlane + 0x10000u);
                        planes.stencilSlicePitch = static_cast<std::uint32_t>(stencilPlane + 0x20000u);
                    }
                    const auto depthEnd = planes.address + (pitched ? planes.depthSlicePitch : depthPlane) * (layers - 1u) + depthPlane;
                    const auto stencilEnd = planes.stencilAddress + (pitched ? planes.stencilSlicePitch : stencilPlane) * (layers - 1u) + stencilPlane;
                    const auto planeExact = DrawWriteRanges(planeTargets, none, true);
                    const auto planeEstimated = DrawWriteRanges(planeTargets, none, false);
                    const auto where = " of a " + std::to_string(samples) + "-sample depth target with " + std::to_string(layers) + (pitched ? " pitched" : "") + " layers";
                    Require(Contains(planeExact, planes.address, depthEnd) && !Touches(planeExact, depthEnd, depthEnd + 1), "the exact depth range" + where + " does not end with its last plane");
                    Require(Contains(planeExact, planes.stencilAddress, stencilEnd) && !Touches(planeExact, stencilEnd, stencilEnd + 1), "the exact stencil range" + where + " does not end with its last plane");
                    for (const auto& [begin, end] : planeExact) Require(Contains(planeEstimated, begin, end), "an exact range" + where + " is not inside the estimates");
                }
            }
        }
        auto layeredTargets = targets;
        auto& layered = layeredTargets.color;
        layered.surfaceExtent = {1920, 1080};
        layered.mipCount = 5;
        layered.layers = 3;
        layered.dccAddress = 0;
        layered.cmaskAddress = 0;
        const auto chainBytes = AgcDriver::Graphics::ComputeSurfaceSize(AgcDriver::Graphics::ComputeElementMipLayout(AgcDriver::Graphics::ColorTextureTileMode(layered.tileMode), 4, 1920, 1080, 5), 1);
        const auto layeredEnd = layered.address + 2u * chainBytes + layered.bytes;
        const auto layeredExact = DrawWriteRanges(layeredTargets, none, true);
        Require(chainBytes > layered.bytes && Contains(layeredExact, layered.address, layeredEnd) && !Touches(layeredExact, layeredEnd, layeredEnd + 1), "the exact color range of a layered view of a mipmapped array does not step layers by the whole mip chain");
        const auto htileBytes = AgcDriver::Graphics::HtileMetadataBytes(depth.extent);
        for (const std::uint32_t layers : {1u, 4u}) {
            for (const std::uint64_t slicePitch : {std::uint64_t{0}, htileBytes * 2u}) {
                auto depthTargets = targets;
                auto& compressed = *depthTargets.depth;
                compressed.htileAddress = 0x500000000ull;
                compressed.htileSlicePitch = slicePitch;
                compressed.lastSlice = layers - 1u;
                compressed.layers = layers;
                const auto htileEnd = compressed.htileAddress + (layers - 1u) * std::max(slicePitch, htileBytes) + htileBytes;
                const auto htileExact = DrawWriteRanges(depthTargets, none, true);
                Require(Contains(htileExact, compressed.htileAddress, htileEnd) && !Touches(htileExact, htileEnd, htileEnd + 1), "the exact HTILE range of a draw into " + std::to_string(layers) + " slices is not the metadata of every slice");
                Require(Contains(DrawWriteRanges(depthTargets, none, false), compressed.htileAddress, htileEnd), "the estimated HTILE range of a draw into " + std::to_string(layers) + " slices is not the metadata of every slice");
            }
        }
        const auto drawRanges = [&](const ShaderRecompiler::RecompileResult& result, bool exactWrites) {
            const std::array<AgcDriver::Graphics::CompiledShader, 1> only{{{ShaderRecompiler::ShaderStage::Fragment, &result, 0}}};
            return DrawWriteRanges(state, only, exactWrites);
        };
        const auto anyAddress = [](const Ranges& ranges) { return Contains(ranges, 0, std::numeric_limits<std::uint64_t>::max()); };
        const auto bound = [](ShaderRecompiler::DescriptorRole role) {
            ShaderRecompiler::DescriptorBinding binding;
            binding.kind = ShaderRecompiler::DescriptorKind::StorageBuffer;
            binding.role = role;
            binding.count = 1;
            return binding;
        };
        ShaderRecompiler::RecompileResult imageWriter;
        imageWriter.bindings.push_back(images);
        auto drawReadingTable = imageWriter;
        drawReadingTable.bindings.push_back(bound(ShaderRecompiler::DescriptorRole::BdaPagetable));
        drawReadingTable.bdaWrites = false;
        drawReadingTable.spirv = std::vector<std::uint32_t>{0x07230203u, 0x00010300u, 0u, 1u, 0u};
        auto drawStoringTable = drawReadingTable;
        drawStoringTable.bdaWrites = true;
        auto unreadableTable = drawReadingTable;
        unreadableTable.spirv = ShaderRecompiler::SharedSpirv{};
        auto drawGds = imageWriter;
        drawGds.bindings.push_back(bound(ShaderRecompiler::DescriptorRole::Gds));
        auto missingWords = imageWriter;
        missingWords.bindings[0].count = 3;
        const auto dispatchReads = AgcDriver::DriverDetail::DispatchReadRanges(program);
        Require(Contains(dispatchReads, written, written + surfaceBytes), "an image a dispatch binds is not a dispatch read range");
        for (const std::uint32_t format : {0u, 0x1ffu}) {
            for (const auto kind : {ShaderRecompiler::DescriptorKind::SampledImage, ShaderRecompiler::DescriptorKind::StorageImage}) {
                auto empty = program;
                empty.bindings[0].kind = kind;
                empty.bindings[0].count = 1;
                empty.bindings[0].guestDescriptor[1] = (empty.bindings[0].guestDescriptor[1] & ~(0x1ffu << 20u)) | format << 20u;
                Require(AgcDriver::DriverDetail::DispatchReadRanges(empty).empty(), "an image without a usable format is a dispatch read range");
            }
        }
        auto partly = program;
        partly.bindings[0].count = 1;
        partly.bindings[0].guestDescriptor[1] &= ~(0x1ffu << 20u);
        partly.bindings.push_back(bound(ShaderRecompiler::DescriptorRole::Gds));
        const auto located = AgcDriver::DriverDetail::LocatedDispatchWriteRanges(partly);
        Require(!Contains(located, written, written + surfaceBytes), "a written image without a usable format has a write range");
        Require(Contains(located, AgcDriver::Pm4::GdsAddress(), AgcDriver::Pm4::GdsAddress() + AgcDriver::Pm4::GdsBytes), "a written image without a usable format hides the other writes of its dispatch");
        AgcDriver::DriverDetail::SkippedWrites skipped;
        constexpr std::uint64_t writer = 0x3000;
        constexpr std::uint64_t reader = 0x2000;
        constexpr std::uint64_t other = 0x1000;
        constexpr std::uint64_t later = 0x4000;
        using Reads = AgcDriver::DriverDetail::SkippedWrites::Ranges;
        const auto holder = [&](std::uint64_t program, const Reads& reads, std::uint64_t frame) -> std::uint64_t {
            const auto missing = skipped.Writer(program, reads, reads, frame);
            return missing ? missing->output.first : 0u;
        };
        const auto attempt = [&](std::uint64_t program, const Reads& reads, const Reads& writes) {
            const auto missing = skipped.Writer(program, reads, writes, 5);
            if (missing) skipped.Note(program, writes, missing->frame, missing);
            return missing.has_value();
        };
        const auto hold = [&](std::uint64_t program, const Reads& ranges) { return attempt(program, ranges, ranges); };
        skipped.Note(writer, {{0x100, 0x200}}, 5);
        Require(holder(reader, {{0x1ff, 0x300}}, 5) == writer, "a reader of a skipped dispatch's output is not held");
        Require(holder(reader, {{0x200, 0x300}}, 5) == 0u, "a reader next to a skipped dispatch's output is held");
        Require(holder(writer, {{0x100, 0x200}}, 5) == 0u, "a dispatch is held by its own skipped output");
        Require(holder(reader, {{0x100, 0x200}}, 6) == 0u && skipped.Empty(), "a reader that comes before the skipped dispatch in the next frame is held");
        skipped.Note(writer, {{0x100, 0x200}}, 5);
        skipped.Note(writer, {{0x400, 0x500}}, 5);
        skipped.Forget(writer, {{0x100, 0x200}});
        Require(holder(reader, {{0x400, 0x500}}, 5) == writer, "running a dispatch releases an output it did not write");
        Require(holder(reader, {{0x100, 0x200}}, 5) == 0u, "a reader stays held once the skipped dispatch ran");
        skipped.Forget(writer, {{0x480, 0x600}});
        Require(holder(reader, {{0x400, 0x500}}, 5) == writer, "a write over a part of a missing output releases all of it");
        skipped.Forget(writer, {{0x300, 0x600}});
        Require(holder(reader, {{0x400, 0x500}}, 5) == 0u && skipped.Empty(), "a write that covers a missing output does not release it");

        const Reads shared{{0x100, 0x200}};
        skipped.Note(writer, shared, 5);
        Require(hold(reader, shared) && hold(other, shared), "dispatches that read a skipped dispatch's output are not held");
        Require(!hold(writer, shared), "a dispatch whose pipeline is ready is held by the dispatches that wait for it");
        Require(hold(later, shared), "a dispatch runs before the held dispatches it reads");
        skipped.Forget(writer, shared);
        Require(hold(other, shared) && !hold(reader, shared), "the dispatches held by one that ran are not released in the order they were held");
        skipped.Forget(reader, shared);
        Require(!hold(other, shared), "a dispatch stays held once every dispatch before it ran");
        skipped.Forget(other, shared);
        skipped.Forget(later, shared);
        Require(skipped.Empty(), "a missing output outlives the dispatches that missed it");

        skipped.Note(reader, {{0x100, 0x200}, {0x600, 0x700}}, 5);
        skipped.Note(writer, {{0x400, 0x500}}, 5);
        Require(hold(other, {{0x100, 0x200}, {0x400, 0x500}}), "a dispatch that reads two skipped dispatches is not held");
        skipped.Forget(reader, shared);
        Require(hold(other, {{0x100, 0x200}, {0x400, 0x500}}) && holder(reader, shared, 5) == other, "a dispatch reads the missing output of one that waits for another pipeline");
        skipped.Forget(writer, {{0x400, 0x500}});
        Require(hold(reader, shared), "a dispatch reads the missing output of a held one once the dispatch it waited for ran");
        Require(!hold(other, {{0x100, 0x200}, {0x400, 0x500}}), "a held dispatch stays held once every output it reads is written");
        skipped.Forget(other, {{0x100, 0x200}, {0x400, 0x500}});
        skipped.Forget(reader, {{0x100, 0x200}, {0x600, 0x700}});
        Require(skipped.Empty(), "a missing output outlives the dispatches that missed it");

        skipped.Note(writer, shared, 5);
        skipped.Note(reader, shared, 5);
        Require(hold(writer, shared), "a dispatch runs before the later skipped dispatch it reads had a chance to");
        Require(hold(reader, shared), "a dispatch runs before the earlier skipped dispatch it reads");
        Require(!hold(writer, shared), "two dispatches that wait for each other both stay held");
        skipped.Forget(writer, shared);
        Require(!hold(reader, shared), "the later of two dispatches that waited for each other stays held");
        skipped.Forget(reader, shared);

        const Reads first{{0x100, 0x200}};
        const Reads second{{0x300, 0x400}};
        const Reads third{{0x500, 0x600}};
        skipped.Note(writer, first, 5);
        skipped.Note(reader, first, 5);
        Require(attempt(other, first, second), "a dispatch that reads two skipped dispatches is not held");
        Require(attempt(writer, second, first), "a dispatch reads the missing output of a held dispatch");
        Require(attempt(reader, first, first), "a dispatch runs before an earlier one that waits for it through a third");
        skipped.Forget(writer, first);
        skipped.Forget(reader, first);
        skipped.Forget(other, second);
        Require(skipped.Empty(), "a missing output outlives the dispatches that missed it");

        skipped.Note(writer, first, 5);
        skipped.Note(reader, second, 5);
        Require(attempt(writer, second, third), "a dispatch reads the missing output of a skipped one");
        Require(attempt(reader, first, second), "another output of a skipped dispatch hides the one it still has to write");
        Require(!attempt(writer, {}, first), "a dispatch that reads nothing is held");
        skipped.Forget(writer, first);
        Require(!attempt(reader, first, second), "a dispatch is held by an output that was written");
        skipped.Forget(reader, second);
        Require(!attempt(writer, second, third), "a dispatch is held by an output that was written");
        skipped.Forget(writer, third);

        skipped.Note(writer, first, 5);
        Require(attempt(reader, first, second) && attempt(writer, second, third), "a dispatch reads the output of one held by another dispatch of its own shader");
        skipped.Forget(writer, {{0x100, 0x600}});
        skipped.Forget(reader, second);

        skipped.Note(writer, first, 5);
        Require(attempt(reader, first, second), "a reader of a skipped dispatch's output is not held");
        skipped.Forget(writer, first);
        Require(attempt(other, second, third), "a dispatch reads the missing output of a held one once the dispatch it waited for ran");
        Require(!attempt(other, second, third), "a dispatch waits more than one turn for a dispatch that nothing builds");
        skipped.Forget(other, third);
        skipped.Forget(reader, second);
        Require(skipped.Empty(), "a missing output outlives the dispatches that missed it");
        missingWords.bindings[0].imageWritten = {true, false, true};
        auto missingReadOnly = missingWords;
        missingReadOnly.bindings[0].imageWritten = {true, false, false};
        const auto gdsBase = AgcDriver::Pm4::GdsAddress();
        for (const bool exactWrites : {false, true}) {
            const auto reading = drawRanges(drawReadingTable, exactWrites);
            Require(!anyAddress(reading) && Contains(reading, written, written + surfaceBytes) && !Touches(reading, readOnly, readOnly + surfaceBytes), "a draw that only reads through its address table lost its bounds");
            Require(anyAddress(drawRanges(drawStoringTable, exactWrites)), "a draw that stores through its address table has bounded writes");
            Require(anyAddress(drawRanges(unreadableTable, exactWrites)), "a draw with an address table and an unreadable module has bounded writes");
            const auto gdsRanges = drawRanges(drawGds, exactWrites);
            Require(!anyAddress(gdsRanges) && Contains(gdsRanges, gdsBase, gdsBase + AgcDriver::Pm4::GdsBytes), "a draw that binds GDS misses the GDS range");
            Require(Contains(gdsRanges, written, written + surfaceBytes), "a draw that binds GDS lost its written image");
            Require(anyAddress(drawRanges(missingWords, exactWrites)), "a written storage image without descriptor words has bounded draw writes");
            Require(!anyAddress(drawRanges(missingReadOnly, exactWrites)), "a read-only storage image without descriptor words made draw writes unbounded");
        }
        const std::array<AgcDriver::Graphics::CompiledShader, 2> mixed{{{ShaderRecompiler::ShaderStage::Vertex, &drawReadingTable, 0}, {ShaderRecompiler::ShaderStage::Fragment, &drawStoringTable, 0}}};
        Require(anyAddress(DrawWriteRanges(targets, mixed, true)), "a draw whose second stage stores through its address table has bounded writes");
        std::printf("draw write ranges: color %zu bytes (estimate %llu), depth %llu, stencil %llu\n", color.bytes, static_cast<unsigned long long>(2 * color.bytes + 65536), static_cast<unsigned long long>(depthBytes), static_cast<unsigned long long>(stencilBytes));
        std::puts("draw write ranges tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
