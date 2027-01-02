#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/DrawWriteRanges.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libSceAgcDriver/Graphics/include/VertexInput.hpp"
#include "Optimization/ShaderStageInputInfo.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace AgcDriver::DriverDetail {

namespace {

template<typename TVisit>
void visitWrittenBuffers(const ShaderRecompiler::RecompileResult& compiled, TVisit&& visit) {
    for (const auto& binding : compiled.bindings) {
        if (binding.role != ShaderRecompiler::DescriptorRole::GuestBuffers) continue;
        for (std::uint32_t element = 0; element < binding.count; ++element) {
            const bool written = element >= binding.bufferWritten.size() || binding.bufferWritten[element];
            if (!written || binding.guestDescriptor.size() < (static_cast<std::size_t>(element) + 1) * 4) continue;
            const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 4, 4);
            const ShaderRecompiler::ShaderBufferResource descriptor{{words[0], words[1], words[2], words[3]}};
            const auto base = descriptor.Base48();
            const auto size = descriptor.Type() == 3u ? static_cast<std::uint64_t>(descriptor.NumRecords()) : descriptor.BoundBytes();
            if (base == 0 || size == 0) continue;
            visit(element, base & ~std::uint64_t{3}, (base + size + 3) & ~std::uint64_t{3}, element < binding.bufferAtomic.size() && binding.bufferAtomic[element]);
        }
    }
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> dispatchWrites(const ShaderRecompiler::RecompileResult& compiled, bool& bounded, bool skipUndecodable) {
    bounded = true;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    constexpr std::uint64_t UnknownImageBytes = 64ull * 1024 * 1024;
    for (const auto& binding : compiled.bindings) {
        if (binding.role == ShaderRecompiler::DescriptorRole::BdaPagetable && Graphics::ProgramStoresThroughAddresses(compiled)) bounded = false;
        if (binding.role == ShaderRecompiler::DescriptorRole::Gds) ranges.emplace_back(Pm4::GdsAddress(), Pm4::GdsAddress() + Pm4::GdsBytes);
        if (binding.role != ShaderRecompiler::DescriptorRole::GuestImages || binding.kind != ShaderRecompiler::DescriptorKind::StorageImage) continue;
        for (std::uint32_t element = 0; element < binding.count; ++element) {
            const bool written = element >= binding.imageWritten.size() || binding.imageWritten[element];
            if (!written) continue;
            if (binding.guestDescriptor.size() < (static_cast<std::size_t>(element) + 1) * 8) {
                bounded = false;
                continue;
            }
            const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 8, 8);
            if (Graphics::IsNullTextureResource(words)) continue;
            try {
                const auto resource = Graphics::DecodeTextureResource(words);
                const auto surfaceBytes = Graphics::SurfaceGuestBytes(resource);
                ranges.emplace_back(resource.baseAddress, resource.baseAddress + (surfaceBytes != 0 ? surfaceBytes : UnknownImageBytes));
                if (resource.dccAddress != 0) ranges.emplace_back(resource.dccAddress, resource.dccAddress + (surfaceBytes != 0 ? surfaceBytes / 256 + 1 : UnknownImageBytes));
            } catch (const std::runtime_error&) {
                if (!skipUndecodable) throw;
                bounded = false;
            }
        }
    }
    visitWrittenBuffers(compiled, [&](std::uint32_t, std::uint64_t begin, std::uint64_t end, bool) { ranges.emplace_back(begin, end); });
    return ranges;
}

bool overlaps(const SkippedWrites::Ranges& ranges, const SkippedWrites::Range& range) {
    return std::ranges::any_of(ranges, [&](const auto& entry) { return entry.first < range.second && range.first < entry.second; });
}

}

template<typename TVisit>
void Driver::forEachWrittenBuffer(const ShaderRecompiler::RecompileResult& compiled, TVisit&& visit) {
    visitWrittenBuffers(compiled, std::forward<TVisit>(visit));
}

void Driver::appendWrittenRanges(const ShaderRecompiler::RecompileResult& compiled, std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges) {
    forEachWrittenBuffer(compiled, [&](std::uint32_t, std::uint64_t begin, std::uint64_t end, bool) { ranges.emplace_back(begin, end); });
}

void Driver::noteWrittenBuffers(std::uint64_t program, std::uint32_t queue, const ShaderRecompiler::RecompileResult& compiled) {
    std::lock_guard lock(writtenBuffersMutex);
    const auto serial = ++writtenBufferSerial;
    forEachWrittenBuffer(compiled, [&](std::uint32_t, std::uint64_t begin, std::uint64_t end, bool atomic) {
        writtenBuffers.Push({program, begin, end, serial, queue, atomic});
    });
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> DispatchWriteRanges(const ShaderRecompiler::RecompileResult& compiled, bool& bounded) {
    return dispatchWrites(compiled, bounded, false);
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> LocatedDispatchWriteRanges(const ShaderRecompiler::RecompileResult& compiled) {
    bool bounded = true;
    return dispatchWrites(compiled, bounded, true);
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> DispatchReadRanges(const ShaderRecompiler::RecompileResult& compiled) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    for (const auto& binding : compiled.bindings) {
        for (std::uint32_t element = 0; element < binding.count; ++element) {
            if (binding.role == ShaderRecompiler::DescriptorRole::GuestBuffers) {
                if (binding.guestDescriptor.size() < (static_cast<std::size_t>(element) + 1) * 4) break;
                const auto* words = binding.guestDescriptor.data() + static_cast<std::size_t>(element) * 4;
                const ShaderRecompiler::ShaderBufferResource descriptor{{words[0], words[1], words[2], words[3]}};
                const auto bytes = Graphics::ShaderResources::GuestBufferBytes(binding, element);
                if (descriptor.Base48() != 0 && bytes != 0) ranges.emplace_back(descriptor.Base48(), descriptor.Base48() + bytes);
            } else if (binding.role == ShaderRecompiler::DescriptorRole::GuestImages) {
                if (binding.guestDescriptor.size() < (static_cast<std::size_t>(element) + 1) * 8) break;
                const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 8, 8);
                const bool sampled = binding.kind == ShaderRecompiler::DescriptorKind::SampledImage;
                if (sampled ? Graphics::IsNullSampledTextureResource(words) : Graphics::IsNullTextureResource(words)) continue;
                try {
                    const auto resource = Graphics::DecodeTextureResource(words);
                    ranges.emplace_back(resource.baseAddress, resource.baseAddress + std::max<std::uint64_t>(Graphics::SurfaceGuestBytes(resource), 1u));
                } catch (const std::runtime_error&) {
                }
            }
        }
    }
    return ranges;
}

void SkippedWrites::expire(std::uint64_t frame) {
    std::erase_if(writes, [&](const auto& entry) { return entry.second.frame < frame; });
}

void SkippedWrites::Note(std::uint64_t program, const Ranges& ranges, std::uint64_t frame, const std::optional<Missing>& missing) {
    if (ranges.empty()) return;
    std::lock_guard lock(mutex);
    expire(frame);
    ++noted;
    for (const auto& range : ranges) {
        auto& skipped = writes.try_emplace({program, range}, Skipped{noted, frame, std::nullopt, false}).first->second;
        skipped.frame = frame;
        skipped.awaited = missing ? std::optional(missing->output) : std::nullopt;
        skipped.waited = missing && !missing->building;
    }
    any.store(true, std::memory_order_release);
}

void SkippedWrites::Forget(std::uint64_t program, const Ranges& written) {
    if (Empty()) return;
    std::lock_guard lock(mutex);
    std::erase_if(writes, [&](const auto& entry) {
        const auto& [writer, output] = entry.first;
        return writer == program && std::ranges::any_of(written, [&](const auto& range) { return range.first <= output.first && output.second <= range.second; });
    });
    any.store(!writes.empty(), std::memory_order_release);
}

SkippedWrites::Hold SkippedWrites::holds(const Output& output, std::uint64_t reader, const Ranges& written) const {
    const auto own = [&](const Output& candidate) { return candidate.first == reader && overlaps(written, candidate.second); };
    if (own(output)) return Hold::None;
    auto entry = writes.find(output);
    auto oldest = entry->second.order;
    for (auto steps = writes.size(); steps != 0; --steps) {
        if (!entry->second.awaited) return Hold::Building;
        entry = writes.find(*entry->second.awaited);
        if (entry == writes.end()) return Hold::Turn;
        if (own(entry->first)) return oldest < entry->second.order ? Hold::Turn : Hold::None;
        oldest = std::min(oldest, entry->second.order);
    }
    return Hold::Turn;
}

std::optional<SkippedWrites::Missing> SkippedWrites::Writer(std::uint64_t reader, const Ranges& reads, const Ranges& written, std::uint64_t frame) {
    if (Empty()) return std::nullopt;
    std::lock_guard lock(mutex);
    expire(frame);
    any.store(!writes.empty(), std::memory_order_release);
    const bool waited = std::ranges::any_of(writes, [&](const auto& entry) { return entry.second.waited && entry.first.first == reader && overlaps(written, entry.first.second); });
    for (const auto& [output, skipped] : writes) {
        if (!overlaps(reads, output.second)) continue;
        const auto hold = holds(output, reader, written);
        if (hold == Hold::Building || (hold == Hold::Turn && !waited)) return Missing{output, skipped.frame, hold == Hold::Building};
    }
    return std::nullopt;
}

void Driver::noteForeignWriter(std::uint64_t begin, std::uint64_t end, std::uint32_t queue) {
    if (!foreignWriters() || !(writeEvidenceEnabled() || traceCapSync()) || end <= begin) return;
    std::lock_guard lock(writtenBuffersMutex);
    writtenBuffers.Push({0, begin, end, ++writtenBufferSerial, queue, false});
}

void Driver::noteDrawWriters(std::span<const Graphics::CompiledShader> stages, std::uint32_t queue) {
    for (const auto& stage : stages) {
        forEachWrittenBuffer(*stage.program, [&](std::uint32_t, std::uint64_t begin, std::uint64_t end, bool) { noteForeignWriter(begin, end, queue); });
    }
}

bool ExactDrawWrites() {
    static const bool exact = [] { const char* text = std::getenv("APS5_EXACT_DRAW_WRITES"); return text == nullptr || std::strcmp(text, "0") != 0; }();
    return exact;
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> DrawWriteRanges(const Graphics::State& graphics, std::span<const Graphics::CompiledShader> stages, bool exact) {
    constexpr std::uint64_t Slack = 64 * 1024;
    constexpr std::uint64_t UnknownBytes = 64ull * 1024 * 1024;
    constexpr std::pair<std::uint64_t, std::uint64_t> AnyAddress{0, std::numeric_limits<std::uint64_t>::max()};
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    const auto add = [&](std::uint64_t begin, std::uint64_t bytes) {
        if (begin != 0) ranges.emplace_back(begin, begin + bytes);
    };
    for (const auto& stage : stages) {
        if (stage.program == nullptr) continue;
        visitWrittenBuffers(*stage.program, [&](std::uint32_t, std::uint64_t begin, std::uint64_t end, bool) { ranges.emplace_back(begin, end); });
        for (const auto& binding : stage.program->bindings) {
            if (binding.role == ShaderRecompiler::DescriptorRole::BdaPagetable && Graphics::ProgramStoresThroughAddresses(*stage.program)) return {AnyAddress};
            if (binding.role == ShaderRecompiler::DescriptorRole::Gds) add(Pm4::GdsAddress(), Pm4::GdsBytes);
            if (binding.role != ShaderRecompiler::DescriptorRole::GuestImages || binding.kind != ShaderRecompiler::DescriptorKind::StorageImage) continue;
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                const bool written = element >= binding.imageWritten.size() || binding.imageWritten[element];
                if (!written) continue;
                if (binding.guestDescriptor.size() < (static_cast<std::size_t>(element) + 1) * 8) return {AnyAddress};
                const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 8, 8);
                if (Graphics::IsNullTextureResource(words)) continue;
                const auto resource = Graphics::DecodeTextureResource(words);
                if (resource.baseAddress == 0) continue;
                const auto surfaceBytes = Graphics::SurfaceGuestBytes(resource);
                add(resource.baseAddress, surfaceBytes != 0 ? surfaceBytes : UnknownBytes);
                add(resource.dccAddress, surfaceBytes != 0 ? surfaceBytes / 256 + 1 : UnknownBytes);
            }
        }
    }
    const auto addColor = [&](const Graphics::ColorTarget& color) {
        if (exact && color.bytes != 0) {
            const auto slices = static_cast<std::uint64_t>(std::max({color.depth, color.layers, 1u}));
            const bool mipmappedLayers = color.layers > 1u && color.mipCount > 1u && !color.volume && !Graphics::ColorTileModeIsGcn(color.tileMode);
            const std::uint64_t sliceStride = mipmappedLayers ? Graphics::ComputeSurfaceSize(Graphics::ComputeElementMipLayout(Graphics::ColorTextureTileMode(color.tileMode), color.elementBytes, color.surfaceExtent.width, color.surfaceExtent.height, color.mipCount), 1) : color.bytes;
            const auto bytes = sliceStride * (slices - 1u) + color.bytes;
            add(color.address, bytes);
            add(color.dccAddress, (bytes + 255) / 256);
            add(color.cmaskAddress, static_cast<std::uint64_t>(color.cmaskBytes) * slices);
            return;
        }
        const std::uint64_t bytes = color.bytes != 0 ? static_cast<std::uint64_t>(color.bytes) : UnknownBytes;
        const auto base = color.surfaceAddress != 0 ? std::min(color.surfaceAddress, color.address) : color.address;
        if (base != 0) ranges.emplace_back(base, color.address + 2 * bytes + Slack);
        add(color.dccAddress, bytes / 16 + Slack);
        add(color.cmaskAddress, static_cast<std::uint64_t>(color.cmaskBytes) * std::max({color.depth, color.layers, 1u}));
    };
    if (graphics.hasColorTarget) addColor(graphics.color);
    for (const auto& color : graphics.colors) addColor(color);
    if (graphics.depth) {
        const auto& depth = *graphics.depth;
        const auto htileBytes = Graphics::HtileMetadataBytes(depth.extent);
        add(depth.htileAddress, std::max(depth.htileSlicePitch, htileBytes) * (depth.layers - 1u) + htileBytes);
        if (exact && depth.extent.width != 0 && depth.extent.height != 0) {
            const bool d16 = depth.format == VK_FORMAT_D16_UNORM || depth.format == VK_FORMAT_D16_UNORM_S8_UINT;
            const auto addPlane = [&](std::uint64_t address, std::uint32_t bytesPerTexel, std::uint64_t slicePitch) {
                const auto bytes = Graphics::DepthPlaneBytes(depth, bytesPerTexel);
                add(address, (slicePitch != 0 ? slicePitch : bytes) * (depth.layers - 1u) + bytes);
            };
            addPlane(depth.address, d16 ? 2u : 4u, depth.depthSlicePitch);
            addPlane(depth.stencilAddress, 1u, depth.stencilSlicePitch);
        } else {
            const auto align = [](std::uint64_t value) { return (value + 255) & ~255ull; };
            const auto pixels = align(depth.extent.width) * align(depth.extent.height);
            const auto bytes = pixels != 0 ? pixels * 8 * depth.samples + Slack : UnknownBytes;
            add(depth.address, std::max<std::uint64_t>(bytes, depth.depthSlicePitch) * (depth.layers - 1u) + bytes);
            add(depth.stencilAddress, std::max<std::uint64_t>(bytes, depth.stencilSlicePitch) * (depth.layers - 1u) + bytes);
        }
    }
    return ranges;
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> Driver::drawWriteRanges(const Graphics::State& graphics, std::span<const Graphics::CompiledShader> stages) {
    return DrawWriteRanges(graphics, stages, ExactDrawWrites());
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> QueuedDrawReadRanges(const Pm4::DrawParameters& draw, std::span<const Graphics::CompiledShader> stages) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    const auto add = [&](std::uint64_t begin, std::uint64_t bytes) {
        if (begin == 0 || bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - begin) return;
        ranges.emplace_back(begin, begin + bytes);
    };
    if (draw.indexed && draw.indexSize != 0 && draw.indexCount != 0) add(draw.indexAddress, static_cast<std::uint64_t>(draw.GuestIndexCount()) * draw.indexSize);
    if (draw.indirect) {
        add(draw.indirect->arguments, std::max<std::uint64_t>(draw.indirect->RangeBytes(), draw.indirect->recordBytes));
        if (draw.indirect->countIndirect) add(draw.indirect->countAddress, 4);
    }
    if (stages.empty()) return ranges;
    for (const auto& stage : stages) {
        if (stage.program == nullptr) continue;
        for (const auto& binding : stage.program->bindings) {
            if (binding.role != ShaderRecompiler::DescriptorRole::GuestBuffers || binding.guestDescriptor.size() < static_cast<std::size_t>(binding.count) * 4u) continue;
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                const auto* words = binding.guestDescriptor.data() + static_cast<std::size_t>(element) * 4u;
                const ShaderRecompiler::ShaderBufferResource descriptor{{words[0], words[1], words[2], words[3]}};
                const auto base = descriptor.Base48();
                const auto bytes = Graphics::ShaderResources::GuestBufferBytes(binding, element);
                if (bytes != 0) add(base & ~std::uint64_t{3}, (base % 4 + bytes + 3) & ~std::uint64_t{3});
            }
        }
    }
    if (stages.empty() || stages.front().program == nullptr) return ranges;
    for (const auto& attribute : stages.front().program->vertexAttributes) {
        if (Graphics::NullVertexDescriptor(attribute)) continue;
        const auto address = attribute.resource.fields[0] | (static_cast<std::uint64_t>(attribute.resource.fields[1] & 0xffffu) << 32u);
        std::uint64_t bytes = 0;
        try {
            if (Graphics::VertexFetchOutOfRange(attribute)) continue;
            bytes = Graphics::VertexBufferExtent(attribute);
        } catch (const std::runtime_error&) {
            continue;
        }
        add(address, bytes);
    }
    return ranges;
}

std::optional<WrittenBuffer> Driver::newestWriterLocked(std::uint64_t begin, std::uint64_t end) const {
    return writtenBuffers.Newest(begin, end);
}

std::optional<WrittenBuffer> Driver::newestWriter(std::uint64_t begin, std::uint64_t end) {
    std::lock_guard lock(writtenBuffersMutex);
    return newestWriterLocked(begin, end);
}

std::string Driver::describeWriters(std::uint64_t begin, std::uint64_t end) {
    std::string text;
    std::lock_guard lock(writtenBuffersMutex);
    int shown = 0;
    for (auto it = writtenBuffers.Entries().rbegin(); it != writtenBuffers.Entries().rend() && shown < 3; ++it) {
        if (begin >= it->end || it->begin >= end) continue;
        char item[128];
        if (it->program == 0) std::snprintf(item, sizeof(item), " [foreign q0x%x 0x%llx+0x%llx age %llu]", it->queue, static_cast<unsigned long long>(it->begin), static_cast<unsigned long long>(it->end - it->begin), static_cast<unsigned long long>(writtenBufferSerial - it->serial));
        else std::snprintf(item, sizeof(item), " [0x%llx q0x%x 0x%llx+0x%llx%s%s age %llu]", static_cast<unsigned long long>(it->program), it->queue, static_cast<unsigned long long>(it->begin), static_cast<unsigned long long>(it->end - it->begin), it->atomic ? " atomic" : "", it->value ? " known" : "", static_cast<unsigned long long>(writtenBufferSerial - it->serial));
        text += item;
        ++shown;
    }
    if (shown == 0) return " none";
    std::uint32_t streakMin = 0xffffffffu, streakMax = 0, changed = 0, unseen = 0;
    for (std::uint64_t dword = begin & ~3ull; dword < end; dword += 4) {
        const auto found = dwordEvidence.find(dword);
        if (found == dwordEvidence.end()) {
            ++unseen;
            continue;
        }
        streakMin = std::min(streakMin, found->second.streak);
        streakMax = std::max(streakMax, found->second.streak);
        changed += found->second.changed;
    }
    char item[96];
    std::snprintf(item, sizeof(item), " dwords: streak %u..%u changed %u unseen %u", streakMin == 0xffffffffu ? 0u : streakMin, streakMax, changed, unseen);
    return text + item;
}

std::string Driver::describeSelf(const ShaderRecompiler::RecompileResult& compiled, std::uint64_t begin, std::uint64_t end) {
    std::string text;
    forEachWrittenBuffer(compiled, [&](std::uint32_t element, std::uint64_t base, std::uint64_t limit, bool atomic) {
        if (begin >= limit || base >= end) return;
        char item[96];
        std::snprintf(item, sizeof(item), " own element %u 0x%llx+0x%llx%s", element, static_cast<unsigned long long>(base), static_cast<unsigned long long>(limit - base), atomic ? " atomic" : "");
        text += item;
    });
    return text;
}

}
