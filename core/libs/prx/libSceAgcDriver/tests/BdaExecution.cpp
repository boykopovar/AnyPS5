#include "BdaShader.hpp"
#include "BdaAbi.hpp"
#include "PipelineSpecialization.hpp"
#include "IntermediateRepresentation/IrMetadata/ShaderStage.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BdaResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/shaders/StorePageGather_spv.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

std::string Hex(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(value));
    return text;
}

using namespace AgcDriver::Graphics;

class Pipeline {
public:
    Pipeline(const Context& context, std::span<const std::uint32_t> code, const std::array<Buffer*, 3>& buffers) : Pipeline(context, code, std::array<VkDescriptorBufferInfo, 3>{whole(*buffers[0]), whole(*buffers[1]), whole(*buffers[2])}) {}

    Pipeline(const Context& context, std::span<const std::uint32_t> code, const std::array<VkDescriptorBufferInfo, 3>& buffers) : context(context) {
        try {
            std::array<VkDescriptorSetLayoutBinding, 3> bindings{};
            for (std::uint32_t i = 0; i < bindings.size(); ++i) bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
            VkDescriptorSetLayoutCreateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
            setInfo.bindingCount = bindings.size();
            setInfo.pBindings = bindings.data();
            Check(context.Function<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(context.device, &setInfo, nullptr, &setLayout), "vkCreateDescriptorSetLayout");
            const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3};
            VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            poolInfo.maxSets = 1;
            poolInfo.poolSizeCount = 1;
            poolInfo.pPoolSizes = &size;
            Check(context.Function<PFN_vkCreateDescriptorPool>("vkCreateDescriptorPool")(context.device, &poolInfo, nullptr, &pool), "vkCreateDescriptorPool");
            VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool, 1, &setLayout};
            Check(context.Function<PFN_vkAllocateDescriptorSets>("vkAllocateDescriptorSets")(context.device, &allocation, &set), "vkAllocateDescriptorSets");
            for (std::uint32_t i = 0; i < buffers.size(); ++i) {
                VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                write.dstSet = set;
                write.dstBinding = i;
                write.descriptorCount = 1;
                write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                write.pBufferInfo = &buffers[i];
                context.Function<PFN_vkUpdateDescriptorSets>("vkUpdateDescriptorSets")(context.device, 1, &write, 0, nullptr);
            }
            VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            layoutInfo.setLayoutCount = 1;
            layoutInfo.pSetLayouts = &setLayout;
            Check(context.Function<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(context.device, &layoutInfo, nullptr, &layout), "vkCreatePipelineLayout");
            VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            moduleInfo.codeSize = code.size_bytes();
            moduleInfo.pCode = code.data();
            Check(context.Function<PFN_vkCreateShaderModule>("vkCreateShaderModule")(context.device, &moduleInfo, nullptr, &module), "vkCreateShaderModule");
            const std::uint32_t storePages = 1u;
            const VkSpecializationMapEntry entry{ShaderRecompiler::PipelineSpecialization::StorePages, 0u, sizeof(storePages)};
            const VkSpecializationInfo specialization{1u, &entry, sizeof(storePages), &storePages};
            VkComputePipelineCreateInfo pipelineInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
            pipelineInfo.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", &specialization};
            pipelineInfo.layout = layout;
            Check(context.Function<PFN_vkCreateComputePipelines>("vkCreateComputePipelines")(context.device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipeline), "vkCreateComputePipelines");
        } catch (...) { release(); throw; }
    }

    ~Pipeline() { release(); }

    void Run(std::uint32_t groups) { RunTogether(context, {this}, groups); }

    static void RunTogether(const Context& context, std::initializer_list<Pipeline*> pipelines, std::uint32_t groups = 1) {
        CommandBatch batch(context);
        const auto commands = batch.Handle();
        VkMemoryBarrier upload{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &upload, 0, nullptr, 0, nullptr);
        for (const auto* pipeline : pipelines) {
            context.BindComputePipeline(commands, pipeline->pipeline);
            context.Function<PFN_vkCmdBindDescriptorSets>("vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline->layout, 0, 1, &pipeline->set, 0, nullptr);
            context.Function<PFN_vkCmdDispatch>("vkCmdDispatch")(commands, groups, 1, 1);
        }
        VkMemoryBarrier download{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &download, 0, nullptr, 0, nullptr);
        batch.SubmitAndWait();
    }

private:
    static VkDescriptorBufferInfo whole(Buffer& buffer) { return {buffer.Handle(), 0, buffer.Bytes().size()}; }

    void release() noexcept {
        if (pipeline) context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline")(context.device, pipeline, nullptr);
        if (module) context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, module, nullptr);
        if (layout) context.Function<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout")(context.device, layout, nullptr);
        if (pool) context.Function<PFN_vkDestroyDescriptorPool>("vkDestroyDescriptorPool")(context.device, pool, nullptr);
        if (setLayout) context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(context.device, setLayout, nullptr);
    }

    const Context& context;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkShaderModule module = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
};

}

void RunWrittenRangeDecodeTests() {
    namespace Abi = ShaderRecompiler::BdaAbi;
    using Marks = std::vector<std::pair<std::uint64_t, std::size_t>>;
    std::vector<std::uint32_t> words(Abi::FaultBufferBytes / sizeof(std::uint32_t));
    Marks marked;
    const auto decode = [&](const Abi::Range& range) {
        marked.clear();
        return Abi::ForEachWrittenRange(words.data(), words.size(), range, [&](std::uint64_t address, std::size_t bytes) { marked.emplace_back(address, bytes); });
    };
    const auto set = [&](const Abi::Range& range, std::uint64_t granule) {
        const auto block = Abi::DecodeWrittenBlock(range);
        const auto bit = block.bit + granule;
        words[block.word + bit / 32u] |= 1u << (bit % 32u);
    };
    constexpr std::uint64_t page = std::uint64_t{1} << Abi::WrittenPageShift;
    constexpr std::uint64_t top = 0x7ffffffe0000ULL;
    Abi::Range fine{top, top + 64 * page, 0x1000, Abi::Read | Abi::Write, 0};
    Require(Abi::AssignWrittenBlocks(&fine, 1) && fine.written == Abi::WrittenPoolWord && Abi::DecodeWrittenBlock(fine).bit == 0, "a small writable range was not given 4 KiB granules at the start of the pool");
    Require(decode(fine) && marked.empty(), "an empty written-page block marked pages");
    set(fine, 0);
    set(fine, 1);
    set(fine, 3);
    set(fine, 63);
    Require(decode(fine) && marked == Marks{{top, 2 * page}, {top + 3 * page, page}, {top + 63 * page, page}}, "written pages near the top of the address space were not decoded exactly");
    std::fill(words.begin(), words.end(), 0u);
    Abi::Range ragged{top + 0x800, top + 4 * page + 0x10, 0x1000, Abi::Write, 0};
    Require(Abi::AssignWrittenBlocks(&ragged, 1), "an unaligned writable range was not assigned");
    words[Abi::DecodeWrittenBlock(ragged).word] = 0xffffffffu;
    Require(decode(ragged) && marked == Marks{{top + 0x800, 4 * page + 0x10 - 0x800}}, "granules past an unaligned range were marked, or its ends were not clipped");
    std::fill(words.begin(), words.end(), 0u);
    Abi::Range readOnly{top, top + page, 0x1000, Abi::Read, 0};
    Require(Abi::AssignWrittenBlocks(&readOnly, 1) && readOnly.written == 0 && decode(readOnly) && marked.empty(), "a read-only range was given a written-page block");
    auto bad = fine;
    bad.written = Abi::SrtGuardWord;
    Require(!decode(bad), "a block over the SRT guard word was accepted");
    bad.written = Abi::WrittenDirtyWord;
    Require(!decode(bad), "a block over the dirty word was accepted");
    bad.written = static_cast<std::uint32_t>(words.size() - 1);
    Require(!decode(bad), "a block crossing the descriptor boundary was accepted");
    Abi::Range overflow{0, ~std::uint64_t{0}, 0x1000, Abi::Write, 0};
    Require(!Abi::AssignWrittenBlocks(&overflow, 1), "an unrepresentable written-page buffer size wrapped");

    std::vector<Abi::Range> mixed;
    for (std::uint64_t index = 0; index < 64; ++index) mixed.push_back({0x100000000ULL + index * 0x100000ULL, 0x100000000ULL + index * 0x100000ULL + 0x40000ULL, 0x1000, Abi::Read | Abi::Write, 0});
    mixed.push_back({0x10000000000ULL, 0x20000000000ULL, 0x1000, Abi::Read | Abi::Write, 0});
    mixed.push_back({0x30000000000ULL, 0x30000001000ULL, 0x1000, Abi::Read, 0});
    Abi::WrittenAssignment used{};
    Require(Abi::AssignWrittenBlocks(mixed.data(), mixed.size(), &used), "64 small ranges and one 1 TiB range did not fit the pool");
    Require(used.writable == 65 && used.words == (1u << 23) + 128u && used.largestPages == (std::uint64_t{1} << 28) && mixed.back().written == 0, "the pool assignment counts are wrong");
    std::uint64_t next = 0;
    for (const auto& range : mixed) {
        if (range.written == 0) continue;
        const auto block = Abi::DecodeWrittenBlock(range);
        Require(std::uint64_t{block.word - Abi::WrittenPoolWord} * 32u + block.bit == next, "written-page blocks overlap or leave gaps");
        next += Abi::WrittenPageCount(range);
    }
    Require((next + 31u) / 32u == used.words, "the 1 TiB range did not keep 4 KiB pages");
    auto again = mixed;
    Require(Abi::AssignWrittenBlocks(again.data(), again.size()) && std::equal(again.begin(), again.end(), mixed.begin(), [](const Abi::Range& left, const Abi::Range& right) { return left.written == right.written; }), "the pool assignment depends on more than the ranges");

    std::fill(words.begin(), words.end(), 0u);
    std::array<Abi::Range, 3> packed{{
        {0x100000000ULL, 0x100000000ULL + 30 * page, 0x1000, Abi::Write, 0},
        {0x100100000ULL, 0x100100000ULL + 4 * page, 0x1000, Abi::Write, 0},
        {0x100200000ULL, 0x100200000ULL + page, 0x1000, Abi::Write, 0},
    }};
    Require(Abi::AssignWrittenBlocks(packed.data(), packed.size(), &used) && used.words == 2, "three small ranges were not packed into two pool words");
    const auto straddling = Abi::DecodeWrittenBlock(packed[1]);
    Require(straddling.word == Abi::WrittenPoolWord && straddling.bit == 30 && Abi::DecodeWrittenBlock(packed[2]).bit == 2, "a range was not packed after the previous range's last granule");
    set(packed[1], 1);
    set(packed[1], 2);
    Require(decode(packed[1]) && marked == Marks{{packed[1].begin + page, 2 * page}}, "granules across a pool word boundary were not decoded");
    Require(decode(packed[0]) && marked.empty() && decode(packed[2]) && marked.empty(), "a neighbour's granules marked a range packed in the same pool word");
    set(packed[0], 29);
    set(packed[2], 0);
    Require(decode(packed[0]) && marked == Marks{{packed[0].begin + 29 * page, page}} && decode(packed[2]) && marked == Marks{{packed[2].begin, page}}, "the granules next to a packed range were not its own");

    std::vector<Abi::Range> many;
    for (std::uint64_t index = 0; index <= Abi::WrittenPoolWords; ++index) many.push_back({0x100000000ULL + index * 0x10000ULL, 0x100000000ULL + index * 0x10000ULL + 0x8000ULL, 0x1000, Abi::Write, 0});
    Require(Abi::AssignWrittenBlocks(many.data(), many.size(), &used) && used.writable == Abi::WrittenPoolWords + 1, "more writable ranges than pool words did not keep 4 KiB granules");
    many.clear();
    for (std::uint64_t index = 0; index < Abi::WrittenPoolBits; ++index) many.push_back({0x100000000ULL + index * 0x2000ULL, 0x100000000ULL + index * 0x2000ULL + 0x1000ULL, 0x1000, Abi::Write, 0});
    Require(Abi::AssignWrittenBlocks(many.data(), many.size(), &used) && used.words == Abi::WrittenPoolWords, "one granule per writable range did not fill the pool exactly");
    many.push_back({0x900000000ULL, 0x900001000ULL, 0x1000, Abi::Write, 0});
    many.push_back({0x900002000ULL, 0x900003000ULL, 0x1000, Abi::Read, 0});
    many.push_back({0x900004000ULL, 0x900005000ULL, 0x1000, Abi::Write, 0});
    Require(Abi::AssignWrittenBlocks(many.data(), many.size(), &used), "more writable ranges than pool bits were refused");
    Require(used.writable == Abi::WrittenPoolBits + 2 && used.words == Abi::WrittenPoolWords + 1, "the pool did not grow by one word");
    Require(many[many.size() - 2].written == 0, "a read-only range received a written-page bit");
    Require(!decode(many.back()), "a record with the old capacity accepted the last range");
    words.assign(Abi::WrittenBufferBytes(used.words) / sizeof(std::uint32_t), 0u);
    set(many.back(), 0);
    for (const auto& range : many) {
        Require(decode(range), "invalid extended written-page block");
        if (&range == &many.back()) Require(marked == Marks{{range.begin, page}}, "the last page was not marked");
        else Require(marked.empty(), "a page in another range was marked");
    }

    std::vector<Abi::Range> aliases;
    constexpr auto period = Abi::WrittenPageMapBits * page;
    for (std::uint64_t i = 0; i < 11600; ++i) {
        const auto address = i == 0 ? top - period : top + (i - 1) * 32 * page;
        aliases.push_back({address, address + 32 * page, 0x1000, Abi::Write, 0});
    }
    Require(Abi::AssignWrittenBlocks(aliases.data(), aliases.size(), &used) && used.words == aliases.size(), "a dense table lost page precision");
    words.assign(Abi::WrittenBufferBytes(used.words) / sizeof(std::uint32_t), 0u);
    set(aliases[0], 0);
    set(aliases[1], 1);
    const auto setPage = [&](std::uint64_t address) { words[Abi::WrittenPageMapWordOf(address >> Abi::WrittenPageShift)] |= Abi::WrittenPageMapMaskOf(address >> Abi::WrittenPageShift); };
    setPage(aliases[0].begin);
    setPage(aliases[1].begin + page);
    Require(decode(aliases[0]) && marked == Marks{{aliases[0].begin, page}}, "the first range included a page-map alias");
    Require(decode(aliases[1]) && marked == Marks{{aliases[1].begin + page, page}}, "the second range included a page-map alias");

    constexpr std::uint64_t lastByte = ~std::uint64_t{0};
    std::fill(words.begin(), words.end(), 0u);
    Abi::Range last{lastByte - 7, lastByte, 0x1000, Abi::Write, Abi::WrittenPoolWord};
    words[Abi::WrittenPoolWord] = 1u;
    setPage(lastByte - 7);
    Require(decode(last) && marked == Marks{{lastByte - 7, 7}}, "a store on the last addressable page was not marked as the range's last seven bytes");
    std::fill(words.begin(), words.end(), 0u);
    const auto lastByteGiB = lastByte - (std::uint64_t{1} << 30) + 1;
    Abi::Range lastWide{lastByteGiB, lastByte, 0x1000, Abi::Write, Abi::WrittenPoolWord};
    set(lastWide, Abi::WrittenPageCount(lastWide) - 1);
    Require(decode(lastWide) && marked.size() == 1 && marked.back() == std::pair<std::uint64_t, std::size_t>{lastByte & ~(page - 1), page - 1}, "the last page was not clipped at the range end");
}

static void RunBdaDwordWriteTests(const Context& context) {
    namespace Abi = ShaderRecompiler::BdaAbi;
    constexpr std::uint64_t guest = 0x7fff12340f80ULL;
    constexpr std::size_t firstBytes = 160;
    Buffer first(context, firstBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    Buffer second(context, 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    Buffer readOnly(context, 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    std::array<Abi::Range, 3> ranges{{
        {guest, guest + firstBytes, first.DeviceAddress(), Abi::Read | Abi::Write, 0},
        {guest + firstBytes, guest + firstBytes + 16, second.DeviceAddress(), Abi::Read | Abi::Write, 0},
        {guest + firstBytes + 16, guest + firstBytes + 32, readOnly.DeviceAddress(), Abi::Read, 0},
    }};
    Require(Abi::AssignWrittenBlocks(ranges.data(), ranges.size()), "the dword-write ranges did not fit the written-page pool");
    Buffer table(context, sizeof(Abi::Header) + sizeof(ranges), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer fault(context, Abi::FaultBufferBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer output(context, 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const std::array<std::uint32_t, 4> values{0x11223344u, 0x55667788u, 0x99aabbccu, 0xddeeff00u};
    const auto bytesAt = [&](std::uint64_t address) -> std::byte* {
        for (std::size_t index = 0; index < ranges.size(); ++index) {
            if (address < ranges[index].begin || address >= ranges[index].end) continue;
            auto& buffer = index == 0 ? first : index == 1 ? second : readOnly;
            return buffer.Bytes().data() + (address - ranges[index].begin);
        }
        return nullptr;
    };
    const auto notedBytes = [&](std::uint64_t first, std::uint64_t last) {
        std::uint64_t covered = 0, total = 0;
        const auto* faultWords = reinterpret_cast<const std::uint32_t*>(fault.Bytes().data());
        for (const auto& range : ranges) {
            Require(Abi::ForEachWrittenPage(faultWords, Abi::FaultBufferBytes / sizeof(std::uint32_t), range, [&](std::uint64_t begin, std::size_t bytes) {
                total += bytes;
                for (const auto address : {first, last}) covered += address >= begin && address < begin + bytes ? 1u : 0u;
            }, [](std::uint64_t, std::size_t) {}), "a BDA dword write left an invalid written-page record");
        }
        return std::pair{covered, total};
    };
    const auto write = [&](std::uint64_t address, std::uint32_t dwords, std::uint32_t storedBytes, Abi::FaultReason reason, std::uint32_t groups = 1) {
        const Abi::Header header{Abi::Version, static_cast<std::uint32_t>(ranges.size()), sizeof(Abi::Range), 0};
        std::memcpy(table.Bytes().data(), &header, sizeof(header));
        std::memcpy(table.Bytes().data() + sizeof(header), ranges.data(), sizeof(ranges));
        std::memset(fault.Bytes().data(), 0, fault.Bytes().size());
        for (auto* buffer : {&first, &second, &readOnly}) std::memset(buffer->Bytes().data(), 0xa5, buffer->Bytes().size());
        Pipeline pipeline(context, MakeBdaDwordWriteTestShader(address, dwords, values.data()), {&table, &fault, &output});
        pipeline.Run(groups);
        Abi::Fault report{};
        std::memcpy(&report, fault.Bytes().data(), sizeof(report));
        for (std::uint32_t byte = 0; byte < dwords * 4u; ++byte) {
            const auto* stored = bytesAt(address + byte);
            const auto expected = byte < storedBytes ? static_cast<std::byte>(values[byte / 4u] >> ((byte % 4u) * 8u)) : std::byte{0xa5};
            Require(stored != nullptr && *stored == expected, "BDA dword write stored incorrect bytes at offset " + std::to_string(byte) + " of guest + " + std::to_string(address - guest));
        }
        Require(*bytesAt(address - 1) == std::byte{0xa5}, "BDA dword write touched the byte before it");
        if (address + dwords * 4u < guest + firstBytes + 32) Require(*bytesAt(address + dwords * 4u) == std::byte{0xa5}, "BDA dword write touched the byte after it");
        if (static_cast<std::uint32_t>(reason) == 0) {
            Require(report.state == Abi::FaultState::Empty, "a mapped BDA dword write published a fault");
        } else {
            Require(report.state == Abi::FaultState::Ready && report.reason == reason && report.instruction == 0x1234, "a BDA dword write did not publish its fault");
        }
        const auto [covered, total] = notedBytes(address, address + (storedBytes != 0 ? storedBytes - 1u : 0u));
        std::uint32_t dirty = 0;
        std::memcpy(&dirty, fault.Bytes().data() + Abi::WrittenDirtyWord * sizeof(std::uint32_t), sizeof(dirty));
        if (storedBytes == 0) {
            Require(total == 0 && dirty == 0, "a BDA dword write that stored nothing noted pages");
        } else {
            std::uint64_t expected = 0;
            for (const auto& range : ranges) {
                if (range.written == 0) continue;
                const auto low = std::max(range.begin, address);
                const auto high = std::min(range.end, address + storedBytes);
                if (low >= high) continue;
                const auto pageLow = std::max(range.begin, low & ~((std::uint64_t{1} << Abi::WrittenPageShift) - 1u));
                const auto pageHigh = std::min(range.end, ((high - 1u) | ((std::uint64_t{1} << Abi::WrittenPageShift) - 1u)) + 1u);
                expected += pageHigh - pageLow;
            }
            Require(covered == 2 && total == expected && dirty == 1, "a BDA dword write did not note exactly its written pages");
        }
    };
    write(guest + 16, 4, 16, static_cast<Abi::FaultReason>(0));
    write(guest + 20, 4, 16, static_cast<Abi::FaultReason>(0));
    write(guest + 8, 2, 8, static_cast<Abi::FaultReason>(0));
    write(guest + 12, 2, 8, static_cast<Abi::FaultReason>(0));
    write(guest + 32, 3, 12, static_cast<Abi::FaultReason>(0));
    write(guest + 0x78, 4, 16, static_cast<Abi::FaultReason>(0));
    write(guest + 0x7c, 2, 8, static_cast<Abi::FaultReason>(0));
    write(guest + 41, 4, 16, static_cast<Abi::FaultReason>(0));
    write(guest + firstBytes - 8, 4, 16, static_cast<Abi::FaultReason>(0));
    write(guest + firstBytes + 12, 4, 4, Abi::FaultReason::Permission);
    write(guest + 0x7c, 2, 8, static_cast<Abi::FaultReason>(0), 64);
}

static void RunBdaAnchorTests(const Context& context) {
    namespace Abi = ShaderRecompiler::BdaAbi;
    constexpr std::uint64_t guest = 0x7fff12340001ULL;
    constexpr std::uint64_t limit = 0xffffffff00000000ULL;
    constexpr std::uint64_t highest = 0xffffffffffffff00ULL;
    constexpr std::uint32_t lanes = 64;
    const auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    Buffer first(context, 3, usage);
    Buffer second(context, 2, usage);
    Buffer words(context, 16, usage);
    Buffer shifted(context, 20, usage);
    Buffer large(context, 1024, usage);
    Buffer top(context, 16, usage);
    Buffer above(context, 16, usage);
    Buffer overlap(context, 0x200, usage);
    std::uint32_t seed = 0x11;
    for (auto* buffer : {&first, &second, &words, &shifted, &large, &top, &above, &overlap}) {
        for (std::size_t index = 0; index < buffer->Bytes().size(); ++index) buffer->Bytes()[index] = std::byte(static_cast<std::uint8_t>(seed + index * 7u));
        seed += 0x33;
    }
    for (std::uint32_t index = 0; index < 16u; ++index) words.Bytes()[index] = std::byte(static_cast<std::uint8_t>(0xa0u + index));
    for (std::uint32_t index = 0; index < 20u; ++index) shifted.Bytes()[index] = std::byte(static_cast<std::uint8_t>(0xc0u + index));
    std::vector<Abi::Range> ranges{{guest, guest + 3, first.DeviceAddress(), Abi::Read, 0},
        {guest + 3, guest + 5, second.DeviceAddress(), Abi::Read, 0},
        {guest + 0x100, guest + 0x110, words.DeviceAddress(), Abi::Read, 0},
        {guest + 0x200, guest + 0x210, shifted.DeviceAddress() + 1u, Abi::Read, 0},
        {guest + 0x400, guest + 0x800, large.DeviceAddress(), Abi::Read, 0},
        {guest + 0x700, guest + 0x900, overlap.DeviceAddress(), Abi::Read, 0},
        {limit - 0x10, limit, top.DeviceAddress(), Abi::Read, 0},
        {highest, highest + 0x10, above.DeviceAddress(), Abi::Read, 0}};
    Require(Abi::RangesOrdered(ranges.data(), ranges.size()), "the BDA anchor test table does not ascend by begin");
    Buffer table(context, sizeof(Abi::Header) + ranges.size() * sizeof(Abi::Range), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer fault(context, sizeof(Abi::Fault), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer output(context, (BdaAnchoredReadInputWord + 3u + lanes) * sizeof(std::uint32_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    struct Outcome {
        Abi::Fault fault{};
        std::array<std::uint32_t, BdaAnchoredReadInputWord> values{};
    };
    std::uint32_t count = static_cast<std::uint32_t>(ranges.size());
    std::uint32_t permissions = Abi::Read;
    const auto run = [&](Pipeline& pipeline, std::uint32_t read, std::uint64_t anchor, const std::vector<std::uint32_t>& lows) {
        auto copy = ranges;
        if (copy.size() > 2u) copy[2].permissions = permissions;
        const Abi::Header header{Abi::Version, count, sizeof(Abi::Range), 0};
        std::memcpy(table.Bytes().data(), &header, sizeof(header));
        std::memcpy(table.Bytes().data() + sizeof(header), copy.data(), copy.size() * sizeof(Abi::Range));
        std::memset(fault.Bytes().data(), 0, fault.Bytes().size());
        std::memset(output.Bytes().data(), 0xa5, BdaAnchoredReadInputWord * sizeof(std::uint32_t));
        std::vector<std::uint32_t> inputs{static_cast<std::uint32_t>(anchor), static_cast<std::uint32_t>(anchor >> 32u), read};
        inputs.insert(inputs.end(), lows.begin(), lows.end());
        std::memcpy(output.Bytes().data() + BdaAnchoredReadInputWord * sizeof(std::uint32_t), inputs.data(), inputs.size() * sizeof(std::uint32_t));
        pipeline.Run(1);
        Outcome outcome;
        std::memcpy(&outcome.fault, fault.Bytes().data(), sizeof(outcome.fault));
        std::memcpy(outcome.values.data(), output.Bytes().data(), sizeof(outcome.values));
        return outcome;
    };
    struct Programs {
        Programs(const Context& context, const BdaAnchoredReadProgram& reads, const std::array<Buffer*, 3>& buffers) : reads(reads), plain(context, MakeBdaAnchoredReadTestShader(reads, false), buffers), anchored(context, MakeBdaAnchoredReadTestShader(reads, true), buffers) {}
        BdaAnchoredReadProgram reads;
        Pipeline plain;
        Pipeline anchored;
    };
    const auto build = [&](const BdaAnchoredReadProgram& reads) { return std::make_unique<Programs>(context, reads, std::array<Buffer*, 3>{&table, &fault, &output}); };
    const auto compare = [&](Programs& programs, std::initializer_list<std::uint64_t> anchors, const std::vector<std::uint32_t>& lows) {
        std::vector<std::vector<std::uint32_t>> batches;
        if (programs.reads.lanes == 1u) {
            for (const auto low : lows) batches.push_back({low});
        } else {
            batches.push_back(lows);
            batches.back().resize(programs.reads.lanes, lows.back());
        }
        for (std::uint32_t index = 0; index < programs.reads.reads.size(); ++index) {
            const auto& read = programs.reads.reads[index];
            for (const auto anchor : anchors) {
                for (const auto& batch : batches) {
                    const auto expected = run(programs.plain, index, anchor, batch);
                    const auto actual = run(programs.anchored, index, anchor, batch);
                    const bool faultsMatch = programs.reads.lanes == 1u ? std::memcmp(&expected.fault, &actual.fault, sizeof(expected.fault)) == 0 : expected.fault.state == actual.fault.state;
                    Require(faultsMatch && expected.values == actual.values, "an anchored BDA read differs from the same read through the lookups at anchor " + Hex(anchor) + " + " + std::to_string(batch[0]) + " + (" + std::to_string(read.immediate) + "), " + std::to_string(read.bits) + " bits, " + std::to_string(read.dwords) + " dwords");
                }
            }
        }
    };
    std::vector<BdaAnchoredRead> reads;
    for (const std::int32_t immediate : {0, 4, -1, -8, 0x7ffffff0, std::numeric_limits<std::int32_t>::min()}) {
        for (const auto& [bits, dwords, used] : std::initializer_list<std::array<std::uint32_t, 3>>{{8, 1, 1}, {16, 1, 1}, {32, 1, 1}, {32, 4, 15}, {32, 4, 10}, {32, 3, 4}}) reads.push_back({immediate, bits, dwords, used});
    }
    const auto anchors = {guest + 0x100, guest + 0x108, guest, guest + 3, guest + 0x200, guest - 1, guest + 0x110, guest + 0x400, guest + 0x6f0, guest + 0x700, guest + 0x800, limit - 0x10, limit - 4, highest, highest + 8, std::numeric_limits<std::uint64_t>::max() - 2};
    std::vector<std::uint32_t> lows{0u, 1u, 2u, 3u, 4u, 8u, 0xcu, 0xdu, 0xeu, 0xfu, 0x10u, 0x14u, 0x100u, 0x108u, 0x10cu, 0x1fcu, 0x200u, 0x20eu, 0x3f0u, 0x3fcu, 0x400u, 0x7fffu, 0x7fffffffu, 0x80000000u, 0xfffffff0u, 0xfffffffcu, 0xffffffffu};
    for (std::uint32_t lane = 0; lane < 32u; ++lane) lows.push_back(lane * 0x24u);
    std::vector<std::uint32_t> strided;
    for (std::uint32_t lane = 0; lane < lanes; ++lane) strided.push_back(lane * 16u);
    auto halfword = build({{{-1, 16, 1, 1}}, false, false, false, lanes});
    compare(*halfword, {guest + 0x100}, {1u});
    compare(*halfword, {guest + 0x100}, {0u, 1u});
    auto continuing = build({reads, false, false, false, lanes});
    compare(*continuing, anchors, lows);
    compare(*continuing, {guest + 0x400}, strided);
    auto elected = build({reads, false, true, false, lanes});
    compare(*elected, anchors, lows);
    compare(*elected, {guest + 0x400}, strided);
    auto coherent = build({{reads[0], reads[2], reads[9], reads[16], reads[22]}, false, false, true, lanes});
    compare(*coherent, anchors, lows);
    auto stopping = build({reads, true, true, false, 1});
    compare(*stopping, anchors, {0u, 0x80000000u, 0xfffffffcu});
    const auto check = [&](std::uint32_t read, std::uint64_t anchor, std::uint32_t low) { return run(stopping->anchored, read, anchor, {low}); };
    auto direct = std::make_unique<Pipeline>(context, MakeBdaAnchoredReadTestShader({reads, true, false, false, 1, true}, true), std::array<Buffer*, 3>{&table, &fault, &output});
    const auto dword = [](Buffer& buffer, std::size_t offset) {
        std::uint32_t value = 0;
        std::memcpy(&value, buffer.Bytes().data() + offset, sizeof(value));
        return value;
    };
    const auto loads = [&](std::uint32_t read, std::uint64_t anchor, std::uint32_t low, std::initializer_list<std::uint32_t> values) {
        const auto outcome = run(*direct, read, anchor, {low});
        Require(outcome.fault.state == Abi::FaultState::Empty && std::equal(values.begin(), values.end(), outcome.values.begin()), "a read the anchor holds did not load directly at anchor " + Hex(anchor) + " + " + std::to_string(low) + ", read " + std::to_string(read));
    };
    const auto misses = [&](std::uint32_t read, std::uint64_t anchor, std::uint32_t low) {
        const auto outcome = run(*direct, read, anchor, {low});
        Require(outcome.fault.state == Abi::FaultState::Empty && outcome.values[0] == BdaAnchoredReadSentinel, "a read the anchor does not hold did not take the lookup path at anchor " + Hex(anchor) + " + " + std::to_string(low) + ", read " + std::to_string(read));
    };
    loads(2, guest + 0x100, 0, {dword(words, 0)});
    loads(2, guest + 0x100, 0xc, {dword(words, 0xc)});
    loads(3, guest + 0x100, 0, {dword(words, 0), dword(words, 4), dword(words, 8), dword(words, 0xc)});
    loads(0, guest + 0x200, 0xd, {0xceu});
    loads(0, guest + 3, 1, {static_cast<std::uint32_t>(second.Bytes()[1])});
    loads(1, guest, 1, {static_cast<std::uint32_t>(first.Bytes()[1]) | static_cast<std::uint32_t>(first.Bytes()[2]) << 8u});
    loads(2, guest + 0x400, 0x2fc, {dword(large, 0x2fc)});
    loads(2, guest + 0x700, 0x1fc, {dword(overlap, 0x1fc)});
    loads(2, limit - 0x10, 0xc, {dword(top, 0xc)});
    misses(2, guest + 0x100, 0xd);
    misses(3, guest + 0x100, 4);
    misses(2, guest + 0x200, 0);
    misses(1, guest + 2, 0);
    misses(0, guest + 3, 2);
    misses(2, guest + 0x400, 0x300);
    misses(2, guest + 0x400, 0x2fd);
    misses(2, limit - 0x10, 0xd);
    misses(2, highest, 0);
    misses(2, guest - 1, 1);
    const auto wide = check(3, guest + 0x100, 0);
    Require(wide.fault.state == Abi::FaultState::Empty && wide.values[0] == 0xa3a2a1a0u && wide.values[1] == 0xa7a6a5a4u && wide.values[2] == 0xabaaa9a8u && wide.values[3] == 0xafaeadacu, "an anchored span read returned wrong data");
    const auto some = check(4, guest + 0x100, 0);
    Require(some.fault.state == Abi::FaultState::Empty && some.values[0] == 0u && some.values[1] == 0xa7a6a5a4u && some.values[2] == 0u && some.values[3] == 0xafaeadacu, "an anchored read of some dwords returned wrong data");
    const auto odd = check(2, guest + 0x200, 0);
    Require(odd.fault.state == Abi::FaultState::Empty && odd.values[0] == 0xc4c3c2c1u, "an anchored read of an odd device address returned wrong data");
    const auto byte = check(0, guest + 0x200, 0xd);
    Require(byte.fault.state == Abi::FaultState::Empty && byte.values[0] == 0xceu, "an anchored byte read returned wrong data");
    const auto below = check(20, guest + 0x108, 4);
    Require(below.fault.state == Abi::FaultState::Empty && below.values[0] == 0xa7a6a5a4u, "an anchored read below its base returned wrong data");
    const auto unmapped = check(2, guest + 0x100, 0x10);
    Require(unmapped.fault.state == Abi::FaultState::Ready && unmapped.fault.reason == Abi::FaultReason::Unmapped && unmapped.fault.address == guest + 0x110 && unmapped.fault.instruction == 0x1234 && unmapped.values[0] == 0xa5a5a5a5u, "an anchored read past its range did not fault");
    permissions = 0;
    misses(2, guest + 0x100, 0);
    compare(*stopping, {guest + 0x100}, {0u, 4u});
    compare(*elected, {guest + 0x100}, lows);
    permissions = Abi::Read;
    count = 3;
    misses(2, guest + 0x100, 0);
    misses(0, guest, 0);
    compare(*stopping, {guest + 0x100, guest}, {0u, 4u});
    compare(*elected, {guest + 0x100, guest}, lows);
    ranges = {{0, limit, large.DeviceAddress(), Abi::Read, 0}};
    count = 1;
    compare(*stopping, {limit - 1}, {0xffffffffu});
    ranges = {{0x100000, 0x100010, top.DeviceAddress(), Abi::Read, 0}};
    for (std::uint64_t index = 1; index < 8u; ++index) ranges.push_back({0x10000000 + index * 0x1000, 0x10000010 + index * 0x1000, above.DeviceAddress(), Abi::Read, 0});
    count = static_cast<std::uint32_t>(ranges.size());
    std::vector<std::uint32_t> mixed(lanes, 0x100u);
    mixed[26] = 0x1u;
    mixed[31] = 0x110u;
    mixed[40] = 0x10cu;
    const auto divergent = run(continuing->plain, 2, 0xfff00, mixed);
    Require(divergent.fault.state == Abi::FaultState::Ready && divergent.fault.reason == Abi::FaultReason::Unmapped, "a subgroup reading below the first range, past a range's end and inside it did not record the unmapped read");
    for (std::uint32_t lane = 0; lane < lanes; ++lane) {
        const auto expected = lane == 26u || lane == 31u ? 0u : dword(top, lane == 40u ? 0xcu : 0u);
        Require(divergent.values[lane * 4u] == expected, "a subgroup reading below the first range, past a range's end and inside it returned a wrong value in lane " + std::to_string(lane));
    }
    compare(*continuing, {0xfff00}, mixed);
}

static void RunBdaRangeTailTests(const Context& context, bool store) {
    namespace Abi = ShaderRecompiler::BdaAbi;
    constexpr std::uint64_t guest = 0x7fff12350000ULL;
    constexpr std::size_t wholeWords = 8;
    Buffer table(context, sizeof(Abi::Header) + sizeof(Abi::Range), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer fault(context, Abi::FaultBufferBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer output(context, 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    for (const std::size_t bytes : {5, 6, 7}) {
        for (const bool coherent : {false, true}) {
            if (!store && coherent) continue;
            const std::string label = std::string(store ? "BDA store" : "BDA read") + (coherent ? " (coherent)" : "") + " of the last byte of a " + std::to_string(bytes) + "-byte range ";
            Buffer data(context, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
            auto* mapped = data.Bytes().data();
            std::array<std::uint8_t, wholeWords> expected{};
            for (std::size_t index = 0; index < wholeWords; ++index) expected[index] = static_cast<std::uint8_t>(0x10 + index);
            std::memcpy(mapped, expected.data(), expected.size());
            const Abi::Header header{Abi::Version, 1, sizeof(Abi::Range), 0};
            std::array<Abi::Range, 1> range{{{guest, guest + bytes, data.DeviceAddress(), store ? Abi::Read | Abi::Write : Abi::Read, 0}}};
            if (store) Require(Abi::AssignWrittenBlocks(range.data(), range.size()), label + "did not fit the written-page pool");
            std::memcpy(table.Bytes().data(), &header, sizeof(header));
            std::memcpy(table.Bytes().data() + sizeof(header), range.data(), sizeof(range));
            std::memset(fault.Bytes().data(), 0, fault.Bytes().size());
            std::memset(output.Bytes().data(), 0, output.Bytes().size());
            const auto last = guest + bytes - 1;
            Pipeline pipeline(context, store ? MakeBdaStoreTestShader(last, 0xa1b2c3d4u, 8, coherent) : MakeBdaTestShader(last, 8), {&table, &fault, &output});
            pipeline.Run(1);
            Abi::Fault report{};
            std::memcpy(&report, fault.Bytes().data(), sizeof(report));
            Require(report.state == Abi::FaultState::Empty, label + "published a fault");
            std::uint32_t result = 0;
            std::memcpy(&result, output.Bytes().data(), sizeof(result));
            Require(result == (store ? 1u : std::uint32_t{expected[bytes - 1]}), label + (store ? "did not finish" : "returned the wrong value"));
            if (store) expected[bytes - 1] = 0xd4;
            Require(std::memcmp(mapped, expected.data(), expected.size()) == 0, label + "changed another byte or missed its own");
        }
    }
}

void RunBdaExecutionTests(const Context& context) {
    namespace Abi = ShaderRecompiler::BdaAbi;
    RunBdaRangeTailTests(context, false);
    Buffer first(context, 3, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    Buffer second(context, 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    first.Bytes()[0] = std::byte{0x11};
    first.Bytes()[1] = std::byte{0x22};
    first.Bytes()[2] = std::byte{0x33};
    second.Bytes()[0] = std::byte{0x44};
    second.Bytes()[1] = std::byte{0x55};
    constexpr std::uint64_t guest = 0x7fff12340001ULL;
    std::array<Abi::Range, 2> ranges{{{guest, guest + 3, first.DeviceAddress(), Abi::Read, 0}, {guest + 3, guest + 5, second.DeviceAddress(), Abi::Read, 0}}};
    Buffer table(context, sizeof(Abi::Header) + sizeof(ranges), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer fault(context, sizeof(Abi::Fault), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer output(context, 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const auto run = [&](std::uint64_t address, std::uint32_t bits, std::uint32_t expected, Abi::FaultReason reason, std::uint32_t count = 2, std::uint32_t groups = 1, std::int64_t offset = 0) {
        const Abi::Header header{Abi::Version, count, sizeof(Abi::Range), 0};
        std::memcpy(table.Bytes().data(), &header, sizeof(header));
        std::memcpy(table.Bytes().data() + sizeof(header), ranges.data(), sizeof(ranges));
        std::memset(fault.Bytes().data(), 0, fault.Bytes().size());
        const std::uint32_t sentinel = 0xdeadbeef;
        std::memcpy(output.Bytes().data(), &sentinel, sizeof(sentinel));
        Pipeline pipeline(context, MakeBdaTestShader(address, bits, offset), {&table, &fault, &output});
        pipeline.Run(groups);
        Abi::Fault report{};
        std::uint32_t result = 0;
        std::memcpy(&report, fault.Bytes().data(), sizeof(report));
        std::memcpy(&result, output.Bytes().data(), sizeof(result));
        if (static_cast<std::uint32_t>(reason) == 0) {
            Require(report.state == Abi::FaultState::Empty && result == expected, "BDA GPU read produced incorrect data or a fault");
        } else {
            Require(report.state == Abi::FaultState::Ready && report.reason == reason && report.instruction == 0x1234, "BDA GPU fault was not published correctly");
            Require(result == sentinel, "faulting BDA shader continued to output a substitute value");
        }
    };
    run(guest, 8, 0x11, static_cast<Abi::FaultReason>(0));
    run(guest + 1, 16, 0x3322, static_cast<Abi::FaultReason>(0));
    run(guest + 1, 32, 0x55443322, static_cast<Abi::FaultReason>(0));
    run(guest + 5, 8, 0, Abi::FaultReason::Unmapped, 2, 64);
    run(guest - 1, 8, 0, Abi::FaultReason::Unmapped);
    run(std::numeric_limits<std::uint64_t>::max() - 1, 32, 0, Abi::FaultReason::Overflow);
    run(guest, 8, 0, Abi::FaultReason::InvalidTable, 3);
    run(std::numeric_limits<std::uint64_t>::max() - 2, 8, 0, Abi::FaultReason::Overflow, 2, 1, 4);
    run(1, 8, 0, Abi::FaultReason::Overflow, 2, 1, -4);
    Buffer words(context, 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const auto read = [&](std::uint64_t address, std::uint32_t dwords, bool coherent, bool stops, std::uint32_t value, bool faults) {
        const Abi::Header header{Abi::Version, 2, sizeof(Abi::Range), 0};
        std::memcpy(table.Bytes().data(), &header, sizeof(header));
        std::memcpy(table.Bytes().data() + sizeof(header), ranges.data(), sizeof(ranges));
        std::memset(fault.Bytes().data(), 0, fault.Bytes().size());
        const std::array<std::uint32_t, 4> sentinel{0xdeadbeef, 0xdeadbeef, 0xdeadbeef, 0xdeadbeef};
        std::memcpy(words.Bytes().data(), sentinel.data(), sizeof(sentinel));
        Pipeline pipeline(context, MakeBdaDwordReadTestShader(address, dwords, coherent, stops), {&table, &fault, &words});
        pipeline.Run(1);
        Abi::Fault report{};
        std::array<std::uint32_t, 4> result{};
        std::memcpy(&report, fault.Bytes().data(), sizeof(report));
        std::memcpy(result.data(), words.Bytes().data(), sizeof(result));
        auto expected = sentinel;
        if (!faults || !stops) {
            expected[0] = value;
            for (std::uint32_t dword = 1; dword < dwords; ++dword) expected[dword] = 0;
        }
        if (faults) {
            Require(report.state == Abi::FaultState::Ready && report.reason == Abi::FaultReason::Unmapped && report.address == guest + 5 && report.bytes == 1 && report.instruction == 0x1234, "BDA dword read did not publish its first fault");
        } else {
            Require(report.state == Abi::FaultState::Empty, "mapped BDA dword read published a fault");
        }
        Require(result == expected, faults && stops ? "faulting BDA dword read continued to output a substitute value" : "BDA dword read produced incorrect data");
    };
    for (const bool stops : {true, false}) {
        for (const bool coherent : {false, true}) {
            read(guest + 1, 1, coherent, stops, 0x55443322, false);
            read(guest + 3, 1, coherent, stops, 0x5544, true);
            read(guest + 1, 4, coherent, stops, 0x55443322, true);
        }
    }
    Buffer wide(context, 32, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    for (std::uint32_t dword = 0; dword < 8u; ++dword) {
        const std::uint32_t value = 0xa0b0c000u + dword;
        std::memcpy(wide.Bytes().data() + dword * 4u, &value, sizeof(value));
    }
    constexpr std::uint64_t spanGuest = 0x7fff56780000ULL;
    const std::array<Abi::Range, 3> spanRanges{{ranges[0], ranges[1], {spanGuest, spanGuest + 32, wide.DeviceAddress(), Abi::Read, 0}}};
    Buffer spanTable(context, sizeof(Abi::Header) + sizeof(spanRanges), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const auto span = [&](std::uint64_t address, std::int32_t offset, std::uint32_t extracted, bool coherent, bool stops, std::array<std::uint32_t, 4> values, Abi::FaultReason reason = {}, std::uint64_t faultAddress = 0, std::uint32_t faultBytes = 0) {
        const Abi::Header header{Abi::Version, 3, sizeof(Abi::Range), 0};
        std::memcpy(spanTable.Bytes().data(), &header, sizeof(header));
        std::memcpy(spanTable.Bytes().data() + sizeof(header), spanRanges.data(), sizeof(spanRanges));
        std::memset(fault.Bytes().data(), 0, fault.Bytes().size());
        const std::array<std::uint32_t, 4> sentinel{0xdeadbeef, 0xdeadbeef, 0xdeadbeef, 0xdeadbeef};
        std::memcpy(words.Bytes().data(), sentinel.data(), sizeof(sentinel));
        Pipeline pipeline(context, MakeBdaSpanReadTestShader(address, static_cast<std::uint32_t>(offset), extracted, coherent, stops), {&spanTable, &fault, &words});
        pipeline.Run(1);
        Abi::Fault report{};
        std::array<std::uint32_t, 4> result{};
        std::memcpy(&report, fault.Bytes().data(), sizeof(report));
        std::memcpy(result.data(), words.Bytes().data(), sizeof(result));
        const bool faults = static_cast<std::uint32_t>(reason) != 0u;
        if (faults) {
            Require(report.state == Abi::FaultState::Ready && report.reason == reason && report.address == faultAddress && report.bytes == faultBytes && report.instruction == 0x1234, "BDA span read did not publish its first fault");
        } else {
            Require(report.state == Abi::FaultState::Empty, "mapped BDA span read published a fault");
        }
        Require(result == (faults && stops ? sentinel : values), faults && stops ? "faulting BDA span read continued to output a substitute value" : "BDA span read produced incorrect data");
    };
    const auto at = [&](std::uint32_t dword) { return 0xa0b0c000u + dword; };
    for (const bool stops : {true, false}) {
        for (const bool coherent : {false, true}) {
            span(spanGuest + 16, -12, 0b1010u, coherent, stops, {0, at(2), 0, at(4)});
            span(spanGuest, 4, 0b0101u, coherent, stops, {at(1), 0, at(3), 0});
            span(spanGuest + 24, 0, 0b0011u, coherent, stops, {at(6), at(7), 0, 0});
            span(spanGuest + 20, 8, 0b0001u, coherent, stops, {at(7), 0, 0, 0});
            span(spanGuest + 28, 0, 0b0101u, coherent, stops, {at(7), 0, 0, 0}, Abi::FaultReason::Unmapped, spanGuest + 36, 1);
            span(guest, 1, 0b1001u, coherent, stops, {0x55443322, 0, 0, 0}, Abi::FaultReason::Unmapped, guest + 13, 1);
            span(4, -8, 0b0001u, coherent, stops, {0, 0, 0, 0}, Abi::FaultReason::Overflow, 4, 0);
        }
    }
    ranges[0].permissions = 0;
    run(guest, 8, 0, Abi::FaultReason::Permission);
    const auto sequence = [&](std::initializer_list<Abi::FaultReason> reasons, Abi::FaultReason recorded, std::uint32_t otherFaults) {
        const Abi::Header header{Abi::Version, 2, sizeof(Abi::Range), 0};
        std::memcpy(table.Bytes().data(), &header, sizeof(header));
        std::memcpy(table.Bytes().data() + sizeof(header), ranges.data(), sizeof(ranges));
        std::memset(fault.Bytes().data(), 0, fault.Bytes().size());
        Pipeline pipeline(context, MakeBdaFaultSequenceTestShader(reasons), {&table, &fault, &output});
        pipeline.Run(1);
        Abi::Fault report{};
        std::memcpy(&report, fault.Bytes().data(), sizeof(report));
        Require(report.state == Abi::FaultState::Ready && report.reason == recorded && Abi::OtherFaults(report) == otherFaults, "BDA faults of one dispatch were not recorded with the first reason and the sticky other-fault flag");
    };
    sequence({Abi::FaultReason::Unaligned, Abi::FaultReason::Unaligned}, Abi::FaultReason::Unaligned, 0);
    sequence({Abi::FaultReason::Unaligned, Abi::FaultReason::Unmapped}, Abi::FaultReason::Unaligned, 1);
    sequence({Abi::FaultReason::Unmapped, Abi::FaultReason::Unaligned}, Abi::FaultReason::Unmapped, 1);
    RunBdaDwordWriteTests(context);
    RunBdaAnchorTests(context);
}

static void RunBdaPackedStoreTests(const Context& context) {
    namespace Abi = ShaderRecompiler::BdaAbi;
    constexpr std::uint64_t page = std::uint64_t{1} << Abi::WrittenPageShift;
    constexpr std::uint64_t firstBytes = std::uint64_t{8} << 20;
    constexpr std::uint64_t secondBytes = std::uint64_t{4} << 20;
    constexpr std::uint64_t firstGuest = 0x7f0000000000ULL;
    constexpr std::uint64_t secondGuest = firstGuest + (Abi::WrittenPageMapBits << Abi::WrittenPageShift);
    Buffer first(context, firstBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    Buffer second(context, secondBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    Buffer table(context, sizeof(Abi::Header) + 2 * sizeof(Abi::Range), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer fault(context, Abi::FaultBufferBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer output(context, 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    std::array<Abi::Range, 2> ranges{{
        {firstGuest, firstGuest + firstBytes, first.DeviceAddress(), Abi::Read | Abi::Write, 0},
        {secondGuest, secondGuest + secondBytes, second.DeviceAddress(), Abi::Read | Abi::Write, 0},
    }};
    Require(Abi::AssignWrittenBlocks(ranges.data(), ranges.size()), "the packed store ranges did not fit");
    const Abi::Header header{Abi::Version, 2, sizeof(Abi::Range), 0};
    std::memcpy(table.Bytes().data(), &header, sizeof(header));
    std::memcpy(table.Bytes().data() + sizeof(header), ranges.data(), sizeof(ranges));
    constexpr std::uint64_t wide = std::uint64_t{1} << 63;
    const std::array<std::uint32_t, 4> values{0x11223344u, 0x55667788u, 0x99aabbccu, 0xddeeff00u};
    const auto check = [&](const std::string& name, const std::vector<std::uint64_t>& addresses) {
        std::memset(fault.Bytes().data(), 0, fault.Bytes().size());
        std::set<std::uint64_t> stored;
        for (const auto entry : addresses) {
            const auto address = entry & ~wide;
            const auto bytes = (entry & wide) != 0 ? 16u : 4u;
            Pipeline pipeline(context, (entry & wide) != 0 ? MakeBdaDwordWriteTestShader(address, 4, values.data()) : MakeBdaStoreTestShader(address, 0xa1b2c3d4u, 32, false), {&table, &fault, &output});
            pipeline.Run(1);
            for (auto at = address; at < address + bytes; ++at) stored.insert(at >> Abi::WrittenPageShift);
        }
        Abi::Fault report{};
        std::memcpy(&report, fault.Bytes().data(), sizeof(report));
        Require(report.state == Abi::FaultState::Empty, "BDA packed store " + name + ": a mapped store published a fault");
        std::vector<std::uint32_t> words(Abi::FaultBufferBytes / sizeof(std::uint32_t));
        std::memcpy(words.data(), fault.Bytes().data(), words.size() * sizeof(std::uint32_t));
        std::set<std::uint64_t> marked;
        std::set<std::uint64_t> granted;
        for (const auto& range : ranges) {
            Require(Abi::ForEachWrittenPage(words.data(), words.size(), range, [&](std::uint64_t address, std::size_t bytes) {
                for (auto at = address >> Abi::WrittenPageShift; at <= (address + bytes - 1u) >> Abi::WrittenPageShift; ++at) marked.insert(at);
            }, [&](std::uint64_t address, std::size_t bytes) {
                for (auto at = address >> Abi::WrittenPageShift; at <= (address + bytes - 1u) >> Abi::WrittenPageShift; ++at) granted.insert(at);
            }), "BDA packed store " + name + ": invalid written-page record");
        }
        Require(granted == stored && marked == stored, "BDA packed store " + name + ": recorded pages differ from stored pages");
        return std::vector<std::uint64_t>(marked.begin(), marked.end());
    };
    const auto pageOf = [](std::uint64_t address) { return address >> Abi::WrittenPageShift; };

    const auto exact = check("scattered", {firstGuest, firstGuest + page + 8, firstGuest + 37 * page, firstGuest + 511 * page + 4,
        firstGuest + 101 * page - 2, firstGuest + 1029 * page + 100, firstGuest + firstBytes - 4, wide | (firstGuest + 512 * page - 8)});
    Require(exact == std::vector<std::uint64_t>{pageOf(firstGuest), pageOf(firstGuest) + 1, pageOf(firstGuest) + 37, pageOf(firstGuest) + 100, pageOf(firstGuest) + 101,
        pageOf(firstGuest) + 511, pageOf(firstGuest) + 512, pageOf(firstGuest) + 1029, pageOf(firstGuest + firstBytes) - 1}, "BDA packed store scattered: the marked pages are not exactly the stored pages");

    const auto alias = check("alias", {firstGuest + 3 * page, secondGuest + 5 * page});
    Require(alias == std::vector<std::uint64_t>{pageOf(firstGuest) + 3, pageOf(secondGuest) + 5}, "BDA packed store alias: a store marked an alias in another range");

    std::vector<std::uint64_t> addresses;
    std::uint64_t state = 0x9e3779b97f4a7c15ULL;
    for (int index = 0; index < 48; ++index) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        const bool inSecond = (state >> 63) != 0;
        const auto span = inSecond ? secondBytes : firstBytes;
        const auto offset = ((state >> 20) % (span / 4)) * 4;
        addresses.push_back((inSecond ? secondGuest : firstGuest) + offset);
        if (index % 8 == 0) addresses.push_back((inSecond ? firstGuest : secondGuest) + (offset % (inSecond ? firstBytes : secondBytes)));
    }
    check("random", addresses);
}

static void RunBdaStorePageTests(const Context& context) {
    namespace Abi = ShaderRecompiler::BdaAbi;
    constexpr std::uint32_t slots = 64;
    constexpr std::uint64_t page = Abi::StorePageBytes;
    constexpr std::uint64_t guest = 0x7fff12400000ULL;
    Buffer unbound(context, 2 * page, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    Buffer masked(context, page, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    Buffer pool(context, Abi::StorePagePoolBytes(slots), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    std::array<Abi::Range, 2> ranges{{
        {guest, guest + 2 * page, unbound.DeviceAddress(), Abi::Read | Abi::Write | Abi::Spill, 0},
        {guest + 2 * page, guest + 3 * page, masked.DeviceAddress(), Abi::Read | Abi::Write | Abi::Masked, 0},
    }};
    Require(Abi::AssignWrittenBlocks(ranges.data(), ranges.size()), "the store page test ranges did not get written-page blocks");
    Buffer table(context, sizeof(Abi::Header) + sizeof(ranges), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer fault(context, Abi::FaultBufferBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer output(context, 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const Abi::Header header{Abi::Version, static_cast<std::uint32_t>(ranges.size()), sizeof(Abi::Range), 0};
    std::memcpy(table.Bytes().data(), &header, sizeof(header));
    std::memcpy(table.Bytes().data() + sizeof(header), ranges.data(), sizeof(ranges));
    const auto words = [&](Buffer& buffer) { return reinterpret_cast<std::uint32_t*>(buffer.Bytes().data()); };
    const auto reset = [&](bool attached) {
        std::memset(unbound.Bytes().data(), 0x77, unbound.Bytes().size());
        std::memset(masked.Bytes().data(), 0xcd, masked.Bytes().size());
        std::memset(pool.Bytes().data(), 0, pool.Bytes().size());
        std::memset(fault.Bytes().data(), 0, fault.Bytes().size());
        std::memset(output.Bytes().data(), 0, output.Bytes().size());
        if (!attached) return;
        const auto address = pool.DeviceAddress();
        auto* faultWords = words(fault);
        faultWords[Abi::StorePagesWord] = static_cast<std::uint32_t>(address);
        faultWords[Abi::StorePagesWord + 1] = static_cast<std::uint32_t>(address >> 32u);
        faultWords[Abi::StorePageBaseWord] = static_cast<std::uint32_t>(guest);
        faultWords[Abi::StorePageBaseWord + 1] = static_cast<std::uint32_t>(guest >> 32u);
        faultWords[Abi::StorePageSlotsWord] = slots;
    };
    const auto slotOf = [&](std::uint64_t address) -> std::optional<std::uint32_t> {
        const auto key = Abi::StorePageKey(guest, address);
        for (std::uint32_t probe = 0; probe < Abi::StorePageProbes; ++probe) {
            const auto slot = (Abi::StorePageHash(key, slots) + probe) & (slots - 1u);
            if (words(pool)[slot] == key) return slot;
        }
        return std::nullopt;
    };
    const auto pageBytes = [&](std::uint32_t slot) { return pool.Bytes().data() + Abi::StorePageWord(slots, slot) * sizeof(std::uint32_t); };
    const auto run = [&](std::vector<std::uint32_t> shader) {
        Pipeline pipeline(context, shader, {&table, &fault, &output});
        pipeline.Run(1);
        Abi::Fault result{};
        std::memcpy(&result, fault.Bytes().data(), sizeof(result));
        std::uint32_t loaded = 0;
        std::memcpy(&loaded, output.Bytes().data(), sizeof(loaded));
        return std::pair{result, loaded};
    };
    const auto untouched = [&](Buffer& buffer, std::byte fill) {
        const auto bytes = buffer.Bytes();
        return std::all_of(bytes.begin(), bytes.end(), [&](std::byte value) { return value == fill; });
    };
    reset(true);
    auto [stored, loaded] = run(MakeBdaStoreLoadTestShader(guest + 0x104, guest + 0x104, 0xa1b2c3d4u, 32));
    Require(stored.state == Abi::FaultState::Empty, "a store into an unbound heap mirror block published a fault");
    Require(loaded == 0xa1b2c3d4u, "a read after a store into an unbound heap mirror block in the same dispatch returned " + Hex(loaded));
    Require(untouched(unbound, std::byte{0x77}), "a store into an unbound heap mirror block reached the block's zero memory");
    const auto first = slotOf(guest + 0x104);
    Require(first.has_value(), "a store into an unbound heap mirror block claimed no store page");
    std::uint32_t paged = 0;
    std::memcpy(&paged, pageBytes(*first) + 0x104, sizeof(paged));
    Require(paged == 0xa1b2c3d4u, "the store page of an unbound heap mirror block holds " + Hex(paged));
    Require(std::all_of(pageBytes(*first), pageBytes(*first) + 0x104, [](std::byte value) { return value == std::byte{0}; }), "a store page holds bytes no store wrote");
    Require(words(fault)[Abi::StorePageOverflowWord] == 0, "one store page overflowed the store page table");
    reset(true);
    std::tie(stored, loaded) = run(MakeBdaStoreLoadTestShader(guest + 0x10, guest + page + 0x20, 0x11223344u, 32));
    Require(stored.state == Abi::FaultState::Empty && loaded == 0x77777777u, "a read of an unbound block no store reached did not read its memory (got " + Hex(loaded) + ")");
    Require(slotOf(guest + 0x10).has_value() && !slotOf(guest + page).has_value(), "a read claimed a store page");
    reset(true);
    std::tie(stored, loaded) = run(MakeBdaStoreLoadTestShader(guest + page - 2, guest + page - 4, 0xa1b2c3d4u, 32));
    Require(stored.state == Abi::FaultState::Empty, "an unaligned store across two unbound pages published a fault");
    Require(loaded == 0xc3d40000u, "a read beside an unaligned store across two unbound pages returned " + Hex(loaded));
    const auto low = slotOf(guest + page - 2);
    const auto high = slotOf(guest + page);
    Require(low.has_value() && high.has_value() && *low != *high, "an unaligned store across two unbound pages did not claim a store page each");
    Require(pageBytes(*low)[page - 2] == std::byte{0xd4} && pageBytes(*low)[page - 1] == std::byte{0xc3} && pageBytes(*high)[0] == std::byte{0xb2} && pageBytes(*high)[1] == std::byte{0xa1}, "an unaligned store across two unbound pages split its bytes wrongly");
    reset(true);
    std::tie(stored, loaded) = run(MakeBdaStoreLoadTestShader(guest + 2 * page + 0x13, guest + 2 * page + 0x10, 0x5au, 8));
    Require(stored.state == Abi::FaultState::Empty && loaded == 0x5acdcdcdu, "a byte store into a copy-backed heap mirror did not reach its memory (read " + Hex(loaded) + ")");
    const auto maskSlot = slotOf(guest + 2 * page);
    Require(maskSlot.has_value(), "a store into a copy-backed heap mirror claimed no store page");
    const auto* mask = words(pool) + Abi::StoreMaskWord(slots, *maskSlot);
    Require(mask[0] == (1u << 0x13) && std::all_of(mask + 1, mask + Abi::StoreMaskWords, [](std::uint32_t word) { return word == 0; }), "the store mask of a byte store holds " + Hex(mask[0]));
    Require(std::all_of(pageBytes(*maskSlot), pageBytes(*maskSlot) + page, [](std::byte value) { return value == std::byte{0}; }), "a store into a copy-backed heap mirror wrote its store page");
    reset(true);
    std::tie(stored, loaded) = run(MakeBdaStoreLoadTestShader(guest + 2 * page + 0x1e, guest + 2 * page + 0x1c, 0xa1b2c3d4u, 32));
    Require(stored.state == Abi::FaultState::Empty && loaded == 0xc3d4cdcdu, "an unaligned dword store into a copy-backed heap mirror read back " + Hex(loaded));
    const auto* split = words(pool) + Abi::StoreMaskWord(slots, *slotOf(guest + 2 * page));
    Require(split[0] == 0xc0000000u && split[1] == 0x3u, "the store mask of an unaligned dword store holds " + Hex(split[0]) + " " + Hex(split[1]));
    reset(true);
    const std::array<std::uint32_t, 4> values{0x01020304u, 0x05060708u, 0x090a0b0cu, 0x0d0e0f10u};
    std::tie(stored, loaded) = run(MakeBdaDwordWriteTestShader(guest + 2 * page + 0x18, 4, values.data()));
    Require(stored.state == Abi::FaultState::Empty && std::memcmp(masked.Bytes().data() + 0x18, values.data(), sizeof(values)) == 0, "a four-dword store into a copy-backed heap mirror did not reach its memory");
    const auto* wide = words(pool) + Abi::StoreMaskWord(slots, *slotOf(guest + 2 * page));
    Require(wide[0] == 0xff000000u && wide[1] == 0xffu && wide[2] == 0, "the store mask of a four-dword store across two mask words holds " + Hex(wide[0]) + " " + Hex(wide[1]));
    const auto noWrites = [&] {
        const auto* data = words(fault);
        const auto zero = [](std::uint32_t word) { return word == 0; };
        return data[Abi::WrittenDirtyWord] == 0 && std::all_of(data + Abi::WrittenPageMapWord, data + Abi::SrtGuardWord, zero)
            && std::all_of(data + Abi::WrittenPoolWord, data + Abi::FaultBufferBytes / sizeof(std::uint32_t), zero);
    };
    reset(true);
    const auto key = Abi::StorePageKey(guest, guest);
    for (std::uint32_t probe = 0; probe < Abi::StorePageProbes; ++probe) words(pool)[(Abi::StorePageHash(key, slots) + probe) & (slots - 1u)] = key + 1000u + probe;
    std::tie(stored, loaded) = run(MakeBdaStoreLoadTestShader(guest + 8, guest + 8, 0xa1b2c3d4u, 32));
    Require(stored.state == Abi::FaultState::Ready && stored.reason == Abi::FaultReason::StorePages && stored.address == guest + 8 && stored.bytes == 4, "a store finding no free store page did not fault");
    Require(words(fault)[Abi::StorePageOverflowWord] == 1, "a store finding no free store page did not mark the overflow");
    Require(noWrites(), "a store refused for want of a store page was recorded as written");
    Require(untouched(unbound, std::byte{0x77}), "a refused store reached the unbound block's memory");
    reset(false);
    std::tie(stored, loaded) = run(MakeBdaStoreLoadTestShader(guest + 8, guest + 8, 0xa1b2c3d4u, 32));
    Require(stored.state == Abi::FaultState::Ready && stored.reason == Abi::FaultReason::StorePages, "a store into an unbound block without a store page table did not fault");
    Require(untouched(unbound, std::byte{0x77}), "a store without a store page table reached the unbound block's memory");
    Require(noWrites(), "a store refused without a store page table was recorded as written");
}

static void RunStorePageGatherTests(const Context& context) {
    namespace Abi = ShaderRecompiler::BdaAbi;
    constexpr std::uint32_t slots = 64;
    constexpr std::uint64_t page = Abi::StorePageBytes;
    constexpr std::uint64_t guest = 0x7f4000000000ULL;
    constexpr std::uint64_t alias = std::uint64_t{Abi::WrittenPageMapBits} << Abi::WrittenPageShift;
    constexpr std::uint32_t shift = Abi::WrittenPageShift;
    Buffer fault(context, Abi::FaultBufferBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    Buffer pool(context, Abi::StorePagePoolBytes(slots), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    Buffer low(context, 4 * page, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    Buffer high(context, 4 * page, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    Buffer targets(context, 16 * sizeof(std::uint64_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    const auto written = Abi::WrittenPoolWord;
    constexpr std::uint32_t offset = 31;
    const std::array<std::uint64_t, 16> pieces{guest, guest + 4 * page, low.DeviceAddress(), guest, written, offset, 0, 0, guest + alias, guest + alias + 4 * page, high.DeviceAddress(), guest, written, offset, 0, 0};
    std::memcpy(targets.Bytes().data(), pieces.data(), sizeof(pieces));
    struct Parameters {
        VkDeviceAddress fault;
        VkDeviceAddress pages;
        VkDeviceAddress targets;
        std::uint64_t base;
        std::uint32_t count;
        std::uint32_t slots;
        std::uint32_t writtenDirtyWord;
        std::uint32_t writtenPageMapWord;
        std::uint32_t writtenPageMapWords;
        std::uint32_t overflowWord;
        std::uint32_t reserved;
        std::uint32_t padding;
    } parameters{fault.DeviceAddress(), pool.DeviceAddress(), targets.DeviceAddress(), guest, 2, slots, Abi::WrittenDirtyWord, Abi::WrittenPageMapWord, Abi::WrittenPageMapWords, Abi::StorePageOverflowWord, 0, 0};
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkShaderModule module = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    const auto release = [&] {
        if (pipeline) context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline")(context.device, pipeline, nullptr);
        if (module) context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, module, nullptr);
        if (layout) context.Function<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout")(context.device, layout, nullptr);
    };
    const auto words = [](Buffer& buffer) { return reinterpret_cast<std::uint32_t*>(buffer.Bytes().data()); };
    const auto claimed = [&] {
        std::set<std::uint64_t> pages;
        for (std::uint32_t slot = 0; slot < slots; ++slot) {
            const auto key = words(pool)[slot];
            if (key != 0) pages.insert(guest + std::uint64_t{key - 1u} * page);
        }
        return pages;
    };
    try {
        const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Parameters)};
        VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layoutInfo.pushConstantRangeCount = 1;
        layoutInfo.pPushConstantRanges = &push;
        Check(context.Function<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(context.device, &layoutInfo, nullptr, &layout), "vkCreatePipelineLayout");
        VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        moduleInfo.codeSize = sizeof(STORE_PAGE_GATHER_SPV);
        moduleInfo.pCode = reinterpret_cast<const std::uint32_t*>(STORE_PAGE_GATHER_SPV);
        Check(context.Function<PFN_vkCreateShaderModule>("vkCreateShaderModule")(context.device, &moduleInfo, nullptr, &module), "vkCreateShaderModule");
        VkComputePipelineCreateInfo pipelineInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        pipelineInfo.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
        pipelineInfo.layout = layout;
        Check(context.Function<PFN_vkCreateComputePipelines>("vkCreateComputePipelines")(context.device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipeline), "vkCreateComputePipelines");
        const auto run = [&](bool aliasGranule) {
            std::memset(fault.Bytes().data(), 0, fault.Bytes().size());
            std::memset(pool.Bytes().data(), 0, pool.Bytes().size());
            std::memset(low.Bytes().data(), 0x11, low.Bytes().size());
            std::memset(high.Bytes().data(), 0x22, high.Bytes().size());
            auto* faultWords = words(fault);
            faultWords[Abi::WrittenDirtyWord] = 1;
            const auto stored = (guest + 2 * page) >> Abi::WrittenPageShift;
            faultWords[Abi::WrittenPageMapWordOf(stored)] |= Abi::WrittenPageMapMaskOf(stored);
            faultWords[written + (offset + 2u) / 32u] |= 1u << ((offset + 2u) % 32u);
            if (aliasGranule) {
                const auto granule = offset + (alias >> shift) + 2;
                faultWords[Abi::WrittenPoolWord + granule / 32u] |= 1u << (granule % 32u);
            }
            CommandBatch batch(context);
            const auto commands = batch.Handle();
            VkMemoryBarrier upload{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
            context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &upload, 0, nullptr, 0, nullptr);
            context.BindComputePipeline(commands, pipeline);
            context.Function<PFN_vkCmdPushConstants>("vkCmdPushConstants")(commands, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(parameters), &parameters);
            context.Function<PFN_vkCmdDispatch>("vkCmdDispatch")(commands, 64, 1, 1);
            VkMemoryBarrier download{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
            context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &download, 0, nullptr, 0, nullptr);
            batch.SubmitAndWait();
            return claimed();
        };
        const auto alone = run(false);
        Require(alone == std::set<std::uint64_t>{guest + 2 * page}, "the store page gather took a page-map alias 512 MiB away whose granule was not written (" + std::to_string(alone.size()) + " pages gathered)");
        const auto both = run(true);
        Require(both == std::set<std::uint64_t>{guest + 2 * page, guest + alias + 2 * page}, "the store page gather skipped a page whose granule and page-map bits were both set (" + std::to_string(both.size()) + " pages gathered)");
    } catch (...) {
        release();
        throw;
    }
    release();
}

static void RunBdaExtendedStoreTests(const Context& context) {
    namespace Abi = ShaderRecompiler::BdaAbi;
    constexpr std::uint64_t base = 0x100000000ULL;
    constexpr std::uint64_t stride = 0x10000ULL;
    const auto count = Abi::WrittenPoolBits + 2u;
    constexpr std::uint32_t pagesPerRange = 9;
    Buffer target(context, pagesPerRange * Abi::StorePageBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    std::vector<Abi::Range> ranges;
    ranges.reserve(count);
    for (std::uint64_t index = 0; index < count; ++index) ranges.push_back({base + index * stride, base + index * stride + pagesPerRange * Abi::StorePageBytes, target.DeviceAddress(), Abi::Read | Abi::Write, 0});
    Abi::WrittenAssignment used{};
    Require(Abi::AssignWrittenBlocks(ranges.data(), ranges.size(), &used) && used.words == (count * pagesPerRange + 31) / 32, "the extended table did not grow");
    const auto stored = ranges.back();
    Require(stored.written > 0xffffu && Abi::DecodeWrittenBlock(stored).bit == pagesPerRange, "the last store must exercise a wide word index and a nonzero offset");
    Buffer table(context, sizeof(Abi::Header) + ranges.size() * sizeof(Abi::Range), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer fault(context, Abi::WrittenBufferBytes(used.words), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer output(context, 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const Abi::Header header{Abi::Version, static_cast<std::uint32_t>(ranges.size()), sizeof(Abi::Range), 0};
    std::memcpy(table.Bytes().data(), &header, sizeof(header));
    std::memcpy(table.Bytes().data() + sizeof(header), ranges.data(), ranges.size() * sizeof(Abi::Range));
    std::memset(fault.Bytes().data(), 0, fault.Bytes().size());
    std::memset(output.Bytes().data(), 0, output.Bytes().size());
    std::memset(target.Bytes().data(), 0xcd, target.Bytes().size());
    Pipeline pipeline(context, MakeBdaStoreTestShader(stored.begin + 1u, 0xa1b2c3d4u, 8, false), {&table, &fault, &output});
    pipeline.Run(1);
    Require(target.Bytes()[1] == std::byte{0xd4} && target.Bytes()[0] == std::byte{0xcd} && target.Bytes()[2] == std::byte{0xcd}, "BDA store past the initial pool: the byte was not stored through the last range");
    Abi::Fault report{};
    std::memcpy(&report, fault.Bytes().data(), sizeof(report));
    Require(report.state == Abi::FaultState::Empty, "BDA store past the initial pool: a mapped store published a fault");
    std::vector<std::uint32_t> words(Abi::WrittenBufferBytes(used.words) / sizeof(std::uint32_t));
    std::memcpy(words.data(), fault.Bytes().data(), words.size() * sizeof(std::uint32_t));
    std::set<std::uint64_t> recorded;
    std::set<std::uint64_t> granted;
    for (const auto& range : ranges) {
        Require(Abi::ForEachWrittenPage(words.data(), words.size(), range, [&](std::uint64_t address, std::size_t bytes) {
            for (auto page = address >> Abi::WrittenPageShift; page <= (address + bytes - 1u) >> Abi::WrittenPageShift; ++page) recorded.insert(page);
        }, [&](std::uint64_t address, std::size_t) { granted.insert(address); }), "BDA store past the initial pool: invalid written-page record");
    }
    Require(granted == std::set<std::uint64_t>{stored.begin}, "BDA store past the initial pool: another range was granted the store");
    Require(recorded == std::set<std::uint64_t>{stored.begin >> Abi::WrittenPageShift}, "BDA store past the initial pool: the page map did not identify only the stored page (" + std::to_string(recorded.size()) + " pages)");
}

static void RunBdaAnchoredWriteTests(const Context& context) {
    namespace Abi = ShaderRecompiler::BdaAbi;
    constexpr std::uint32_t lanes = 64u;
    constexpr std::uint64_t guest = 0x7fff20000000ULL;
    const auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    Buffer primary(context, 0x4000, usage);
    Buffer secondary(context, 0x4000, usage);
    Buffer control(context, (16u + lanes) * sizeof(std::uint32_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer fault(context, Abi::FaultBufferBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const auto shader = MakeBdaAnchoredWriteTestShader(lanes, true);
    const auto singleLaneShader = MakeBdaAnchoredWriteTestShader(1u, false);
    const std::string_view text(reinterpret_cast<const char*>(shader.data()), shader.size() * sizeof(std::uint32_t));
    Require(text.find("bda_anchor_range") != std::string_view::npos && text.find("bda_last_marked_bit") != std::string_view::npos, "anchored write test shader is missing bda_anchor_range or bda_last_marked_bit");
    const auto run = [&](const std::vector<Abi::Range>& ranges, std::uint64_t base, std::uint32_t mode, std::uint32_t value, std::uint32_t stride, std::uint32_t secondOffset = 0u, bool singleLane = false) {
        auto annotated = ranges;
        Require(Abi::AssignWrittenBlocks(annotated.data(), annotated.size()), "anchored write ranges did not fit written-page pool");
        Buffer table(context, sizeof(Abi::Header) + annotated.size() * sizeof(Abi::Range), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        const Abi::Header header{Abi::Version, static_cast<std::uint32_t>(annotated.size()), sizeof(Abi::Range), 0};
        std::memcpy(table.Bytes().data(), &header, sizeof(header));
        std::memcpy(table.Bytes().data() + sizeof(header), annotated.data(), annotated.size() * sizeof(Abi::Range));
        std::memset(fault.Bytes().data(), 0, fault.Bytes().size());
        std::memset(primary.Bytes().data(), 0, primary.Bytes().size());
        std::memset(secondary.Bytes().data(), 0, secondary.Bytes().size());
        std::vector<std::uint32_t> words(16u + lanes, 0u);
        words[0] = static_cast<std::uint32_t>(base);
        words[1] = static_cast<std::uint32_t>(base >> 32u);
        words[2] = mode;
        words[3] = value;
        words[4] = stride;
        words[5] = secondOffset;
        std::memcpy(control.Bytes().data(), words.data(), words.size() * sizeof(std::uint32_t));
        Pipeline pipeline(context, singleLane ? singleLaneShader : shader, {&table, &fault, &control});
        pipeline.Run(1);
        std::vector<std::uint32_t> faultWords(Abi::FaultBufferBytes / sizeof(std::uint32_t));
        std::memcpy(faultWords.data(), fault.Bytes().data(), faultWords.size() * sizeof(std::uint32_t));
        return std::pair{annotated, faultWords};
    };
    const auto readFault = [](const std::vector<std::uint32_t>& faultWords) {
        Abi::Fault report{};
        std::memcpy(&report, faultWords.data(), sizeof(report));
        return report;
    };
    const auto writtenPages = [](const std::vector<Abi::Range>& annotated, const std::vector<std::uint32_t>& faultWords) {
        std::set<std::uint64_t> pages;
        for (const auto& range : annotated) {
            Require(Abi::ForEachWrittenPage(faultWords.data(), faultWords.size(), range, [&](std::uint64_t address, std::size_t bytes) {
                for (auto page = address >> Abi::WrittenPageShift; page <= (address + bytes - 1u) >> Abi::WrittenPageShift; ++page) pages.insert(page);
            }, [](std::uint64_t, std::size_t) {}), "anchored write produced invalid written-page record");
        }
        return pages;
    };
    const auto checkMapBits = [](const std::vector<std::uint32_t>& faultWords, const std::set<std::uint64_t>& pages) {
        for (const auto page : pages) {
            const auto word = Abi::WrittenPageMapWordOf(page);
            const auto mask = Abi::WrittenPageMapMaskOf(page);
            Require((faultWords[word] & mask) == mask, "anchored write missed WrittenPageMapWord bit for page " + std::to_string(page));
        }
    };
    const auto rw = Abi::Read | Abi::Write;
    const std::vector<Abi::Range> single{{guest, guest + 0x4000, primary.DeviceAddress(), rw, 0}};
    for (const auto& [mode, bytes] : std::initializer_list<std::pair<std::uint32_t, std::uint32_t>>{{0u, 1u}, {1u, 2u}, {2u, 4u}, {3u, 8u}, {4u, 12u}, {5u, 16u}}) {
        const auto [annotated, faultWords] = run(single, guest, mode, 0xa1b2c3d4u, 16u);
        Require(readFault(faultWords).state == Abi::FaultState::Empty, "anchored store mode " + std::to_string(mode) + " faulted");
        Require(faultWords[Abi::WrittenDirtyWord] == 1u, "anchored store missed WrittenDirtyWord");
        const auto pages = writtenPages(annotated, faultWords);
        Require(pages == std::set<std::uint64_t>{guest >> Abi::WrittenPageShift}, "anchored store recorded wrong written page set");
        checkMapBits(faultWords, pages);
        std::uint32_t expected = 0xa1b2c3d4u;
        for (std::uint32_t lane = 0; lane < lanes; ++lane) {
            const auto offset = lane * 16u;
            for (std::uint32_t dword = 0; dword < (bytes + 3u) / 4u; ++dword) {
                const auto width = std::min<std::uint32_t>(4u, bytes - dword * 4u);
                const auto want = expected + dword;
                Require(std::memcmp(primary.Bytes().data() + offset + dword * 4u, &want, width) == 0, "anchored store mode " + std::to_string(mode) + " wrote wrong bytes at lane " + std::to_string(lane));
            }
        }
    }
    {
        const auto [annotated, faultWords] = run(single, guest + 1u, 2u, 0x11223344u, 4u);
        Require(readFault(faultWords).state == Abi::FaultState::Empty && faultWords[Abi::WrittenDirtyWord] == 1u, "anchored unaligned 32-bit store faulted");
        std::uint32_t got = 0;
        std::memcpy(&got, primary.Bytes().data() + 1u, 4u);
        Require(got == 0x11223344u, "anchored unaligned 32-bit store wrote wrong bytes");
        const auto pages = writtenPages(annotated, faultWords);
        Require(pages == std::set<std::uint64_t>{guest >> Abi::WrittenPageShift}, "anchored unaligned store recorded wrong pages");
        checkMapBits(faultWords, pages);
    }
    {
        const auto [annotated, faultWords] = run(single, guest, 2u, 0x55667788u, 128u);
        Require(readFault(faultWords).state == Abi::FaultState::Empty && faultWords[Abi::WrittenDirtyWord] == 1u, "anchored multi-page store faulted");
        const auto pages = writtenPages(annotated, faultWords);
        Require(pages == (std::set<std::uint64_t>{guest >> Abi::WrittenPageShift, (guest + 0x1000u) >> Abi::WrittenPageShift}), "anchored multi-page store did not mark both pages");
        checkMapBits(faultWords, pages);
    }
    {
        const auto [annotated, faultWords] = run(single, guest + 0xffeu, 2u, 0xdeadbeefu, 0u, 0u, true);
        Require(readFault(faultWords).state == Abi::FaultState::Empty && faultWords[Abi::WrittenDirtyWord] == 1u, "anchored straddling store faulted");
        const auto pages = writtenPages(annotated, faultWords);
        Require(pages == (std::set<std::uint64_t>{guest >> Abi::WrittenPageShift, (guest + 0x1000u) >> Abi::WrittenPageShift}), "anchored straddling store did not mark both pages");
        checkMapBits(faultWords, pages);
        std::uint32_t got = 0;
        std::memcpy(&got, primary.Bytes().data() + 0xffeu, 4u);
        Require(got == 0xdeadbeefu, "anchored straddling store wrote wrong bytes");
    }
    {
        const auto [annotated, faultWords] = run(single, guest, 6u, 3u, 0u);
        Require(readFault(faultWords).state == Abi::FaultState::Empty && faultWords[Abi::WrittenDirtyWord] == 1u, "anchored 32-bit atomic faulted");
        std::uint32_t total = 0;
        std::memcpy(&total, primary.Bytes().data(), 4u);
        Require(total == lanes * 3u, "anchored 32-bit atomic produced wrong sum: " + std::to_string(total));
        std::vector<std::uint32_t> controlWords(16u + lanes, 0u);
        std::memcpy(controlWords.data(), control.Bytes().data(), controlWords.size() * sizeof(std::uint32_t));
        std::multiset<std::uint32_t> returned(controlWords.begin() + 16, controlWords.end());
        std::multiset<std::uint32_t> expected;
        for (std::uint32_t lane = 0; lane < lanes; ++lane) expected.insert(lane * 3u);
        Require(returned == expected, "anchored 32-bit atomic returned wrong old values");
        const auto pages = writtenPages(annotated, faultWords);
        Require(pages == std::set<std::uint64_t>{guest >> Abi::WrittenPageShift}, "anchored atomic recorded wrong written page");
        checkMapBits(faultWords, pages);
    }
    {
        const std::vector<Abi::Range> sharedPage{
            {guest, guest + 256u, primary.DeviceAddress(), rw, 0},
            {guest + 256u, guest + 512u, secondary.DeviceAddress(), rw, 0},
        };
        const auto [annotated, faultWords] = run(sharedPage, guest, 7u, 0x22334455u, 4u, 256u);
        Require(readFault(faultWords).state == Abi::FaultState::Empty && faultWords[Abi::WrittenDirtyWord] == 1u, "shared-page two-range store faulted");
        for (std::uint32_t lane = 0; lane < lanes; ++lane) {
            std::uint32_t firstWord = 0;
            std::uint32_t secondWord = 0;
            std::memcpy(&firstWord, primary.Bytes().data() + lane * 4u, 4u);
            std::memcpy(&secondWord, secondary.Bytes().data() + lane * 4u, 4u);
            Require(firstWord == 0x22334455u && secondWord == 0x22335566u, "shared-page two-range store wrote wrong values at lane " + std::to_string(lane));
        }
        for (const auto& range : annotated) {
            std::set<std::uint64_t> rangePages;
            Require(Abi::ForEachWrittenPage(faultWords.data(), faultWords.size(), range, [&](std::uint64_t address, std::size_t bytes) {
                for (auto page = address >> Abi::WrittenPageShift; page <= (address + bytes - 1u) >> Abi::WrittenPageShift; ++page) rangePages.insert(page);
            }, [](std::uint64_t, std::size_t) {}), "shared-page range record invalid");
            Require(rangePages == std::set<std::uint64_t>{guest >> Abi::WrittenPageShift}, "bda_last_marked_bit collapsed two ranges sharing one 4 KiB page");
        }
    }
    {
        const std::vector<Abi::Range> readOnly{{guest, guest + 0x1000, primary.DeviceAddress(), Abi::Read, 0}};
        const auto [annotated, faultWords] = run(readOnly, guest, 2u, 0x99887766u, 4u);
        const auto report = readFault(faultWords);
        Require(report.state == Abi::FaultState::Ready && report.reason == Abi::FaultReason::Permission, "anchored write to read-only range did not fault with Permission");
        Require(faultWords[Abi::WrittenDirtyWord] == 0u, "failed anchored write marked WrittenDirtyWord");
        Require(std::all_of(primary.Bytes().begin(), primary.Bytes().end(), [](std::byte byte) { return byte == std::byte{0}; }), "rejected anchored write modified read-only destination");
    }
    {
        const std::vector<Abi::Range> writeOnly{{guest, guest + 0x1000, primary.DeviceAddress(), Abi::Write, 0}};
        const auto [annotated, faultWords] = run(writeOnly, guest, 6u, 3u, 0u);
        const auto report = readFault(faultWords);
        Require(report.state == Abi::FaultState::Ready && report.reason == Abi::FaultReason::Permission, "anchored atomic to write-only range did not fault with Permission");
        Require(faultWords[Abi::WrittenDirtyWord] == 0u, "failed anchored atomic marked WrittenDirtyWord");
        Require(std::all_of(primary.Bytes().begin(), primary.Bytes().end(), [](std::byte byte) { return byte == std::byte{0}; }), "rejected anchored atomic modified write-only destination");
    }
    {
        for (const auto flags : {Abi::Spill, Abi::Masked}) {
            const std::vector<Abi::Range> paged{{guest, guest + 0x1000, primary.DeviceAddress(), rw | flags, 0}};
            const auto [annotated, faultWords] = run(paged, guest, 2u, 0x44556677u, 4u);
            const auto report = readFault(faultWords);
            Require(report.state == Abi::FaultState::Ready && report.reason == Abi::FaultReason::StorePages, "anchored write to Spill/Masked range bypassed store-page check");
        }
    }
    {
        const std::vector<Abi::Range> overlapping{
            {guest, guest + 0x200, primary.DeviceAddress(), rw, 0},
            {guest + 0x100, guest + 0x300, secondary.DeviceAddress(), rw, 0},
        };
        const auto [annotated, faultWords] = run(overlapping, guest, 2u, 0x31415926u, 8u);
        Require(readFault(faultWords).state == Abi::FaultState::Empty, "anchored write to overlapping ranges faulted");
        std::uint32_t secondGot = 0;
        std::memcpy(&secondGot, secondary.Bytes().data(), 4u);
        Require(secondGot == 0x31415926u, "anchored write crossed overlap boundary into wrong range");
        std::uint32_t firstTail = 0;
        std::memcpy(&firstTail, primary.Bytes().data() + 0x100, 4u);
        Require(firstTail == 0u, "anchored write wrote into shadowed prefix of first overlapping range");
        const auto [straddleAnnotated, straddleFaults] = run(overlapping, guest + 0xfeu, 2u, 0x11223344u, 0u, 0u, true);
        Require(readFault(straddleFaults).state == Abi::FaultState::Empty, "store straddling overlap boundary faulted");
        Require(primary.Bytes()[0xfeu] == std::byte{0x44} && primary.Bytes()[0xffu] == std::byte{0x33}, "store straddling overlap boundary wrote wrong bytes in first range");
        Require(primary.Bytes()[0x100u] == std::byte{0x00} && primary.Bytes()[0x101u] == std::byte{0x00}, "store straddling overlap boundary modified shadowed bytes in first range");
        Require(secondary.Bytes()[0x00u] == std::byte{0x22} && secondary.Bytes()[0x01u] == std::byte{0x11}, "store straddling overlap boundary wrote wrong bytes in second range");
        for (const auto& range : straddleAnnotated) {
            std::set<std::uint64_t> rangePages;
            Require(Abi::ForEachWrittenPage(straddleFaults.data(), straddleFaults.size(), range, [&](std::uint64_t address, std::size_t bytes) {
                for (auto page = address >> Abi::WrittenPageShift; page <= (address + bytes - 1u) >> Abi::WrittenPageShift; ++page) rangePages.insert(page);
            }, [](std::uint64_t, std::size_t) {}), "overlap-straddling range record invalid");
            Require(rangePages == std::set<std::uint64_t>{guest >> Abi::WrittenPageShift}, "overlap-straddling store did not mark both ranges written");
        }
    }
}

void RunBdaStoreExecutionTests(const Context& context) {
    RunBdaStorePageTests(context);
    RunStorePageGatherTests(context);
    RunBdaAnchoredWriteTests(context);
    RunBdaRangeTailTests(context, true);
    namespace Abi = ShaderRecompiler::BdaAbi;
    Buffer first(context, 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    Buffer second(context, 3, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    Buffer table(context, sizeof(Abi::Header) + 2 * sizeof(Abi::Range), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer fault(context, Abi::FaultBufferBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer output(context, 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    constexpr std::uint64_t guest = 0x7fff1235fffdULL;
    constexpr std::uint32_t writable = Abi::Read | Abi::Write;
    const Abi::Header header{Abi::Version, 2, sizeof(Abi::Range), 0};
    std::array<Abi::Range, 2> ranges{};
    bool runtime = false;
    const auto run = [&](const char* name, std::uint64_t address, std::uint32_t bits, bool coherent, const std::array<std::uint8_t, 5>& expected, std::initializer_list<std::uint64_t> writtenAddresses, Abi::FaultReason reason = {}, std::uint64_t faultAddress = 0, std::uint32_t faultBytes = 0) {
        const std::string label = std::string(runtime ? "BDA runtime write " : "BDA store ") + name + (coherent ? " coherent: " : ": ");
        std::memset(first.Bytes().data(), 0xcd, first.Bytes().size());
        std::memset(second.Bytes().data(), 0xcd, second.Bytes().size());
        auto annotated = ranges;
        Require(Abi::AssignWrittenBlocks(annotated.data(), annotated.size()), label + "ranges did not fit the written-page pool");
        std::memcpy(table.Bytes().data(), &header, sizeof(header));
        std::memcpy(table.Bytes().data() + sizeof(header), annotated.data(), sizeof(annotated));
        std::memset(fault.Bytes().data(), 0, fault.Bytes().size());
        std::memset(output.Bytes().data(), 0, output.Bytes().size());
        Pipeline pipeline(context, runtime ? MakeBdaWriteTestShader(address, 0xa1b2c3d4u, bits, coherent) : MakeBdaStoreTestShader(address, 0xa1b2c3d4u, bits, coherent), {&table, &fault, &output});
        pipeline.Run(1);
        std::array<std::uint8_t, 5> actual{};
        std::memcpy(actual.data(), first.Bytes().data(), 2);
        std::memcpy(actual.data() + 2, second.Bytes().data(), 3);
        Require(actual == expected, label + "incorrect stored bytes or writes outside the mapped span");
        Abi::Fault report{};
        std::memcpy(&report, fault.Bytes().data(), sizeof(report));
        if (reason == Abi::FaultReason{}) {
            Require(report.state == Abi::FaultState::Empty && report.reason == Abi::FaultReason{} && report.address == 0 && report.bytes == 0 && report.stage == 0 && report.instruction == 0 && report.claim == 0, label + "mapped store published a fault");
        } else {
            Require(report.state == Abi::FaultState::Ready && report.reason == reason && report.address == faultAddress && report.bytes == faultBytes && report.stage == static_cast<std::uint32_t>(ShaderRecompiler::IrShaderStage::Compute) && report.instruction == 0x1234 && Abi::OtherFaults(report) == 1, label + "incorrect first fault metadata");
        }
        std::vector<std::uint32_t> words(Abi::FaultBufferBytes / sizeof(std::uint32_t));
        std::memcpy(words.data(), fault.Bytes().data(), words.size() * sizeof(std::uint32_t));
        std::set<std::uint64_t> recordedPages;
        for (const auto& range : annotated) {
            Require(Abi::ForEachWrittenPage(words.data(), words.size(), range, [&](std::uint64_t address, std::size_t bytes) {
                for (auto page = address >> Abi::WrittenPageShift; page <= (address + bytes - 1u) >> Abi::WrittenPageShift; ++page) recordedPages.insert(page);
            }, [](std::uint64_t, std::size_t) {}), label + "invalid written-page record");
        }
        std::set<std::uint64_t> expectedPages;
        for (const auto writtenAddress : writtenAddresses) expectedPages.insert(writtenAddress >> Abi::WrittenPageShift);
        Require(recordedPages == expectedPages, label + "incorrect written-page set");
        Require(words[Abi::WrittenDirtyWord] == (expectedPages.empty() ? 0u : 1u), label + "the dirty word does not match the written pages");
        std::uint32_t completed = 0;
        std::memcpy(&completed, output.Bytes().data(), sizeof(completed));
        Require(completed == 1, label + "store did not finish its per-byte accesses");
    };
    for (const auto& [coherent, writes] : std::initializer_list<std::pair<bool, bool>>{{false, false}, {false, true}, {true, false}, {true, true}}) {
        runtime = writes;
        ranges = {{{guest, guest + 2, first.DeviceAddress(), writable, 0}, {guest + 2, guest + 5, second.DeviceAddress(), writable, 0}}};
        run("byte", guest + 1, 8, coherent, {0xcd, 0xd4, 0xcd, 0xcd, 0xcd}, {guest + 1});
        run("split short", guest + 1, 16, coherent, {0xcd, 0xd4, 0xc3, 0xcd, 0xcd}, {guest + 1, guest + 2});
        run("split unaligned dword", guest, 32, coherent, {0xd4, 0xc3, 0xb2, 0xa1, 0xcd}, {guest, guest + 3});
        ranges[1].permissions = Abi::Read;
        run("read-only byte", guest + 2, 8, coherent, {0xcd, 0xcd, 0xcd, 0xcd, 0xcd}, {}, Abi::FaultReason::Permission, guest + 2, 1);
        run("read-only short suffix", guest + 1, 16, coherent, {0xcd, 0xd4, 0xcd, 0xcd, 0xcd}, {guest + 1}, Abi::FaultReason::Permission, guest + 2, 1);
        run("read-only suffix", guest, 32, coherent, {0xd4, 0xc3, 0xcd, 0xcd, 0xcd}, {guest}, Abi::FaultReason::Permission, guest + 2, 1);
        ranges[0].end = guest + 1;
        ranges[1].permissions = writable;
        run("unmapped middle byte", guest, 32, coherent, {0xd4, 0xcd, 0xb2, 0xa1, 0xcd}, {guest, guest + 3}, Abi::FaultReason::Unmapped, guest + 1, 1);
        ranges = {{{guest + 3, guest + 5, first.DeviceAddress(), writable, 0}, {guest + 5, guest + 8, second.DeviceAddress(), writable, 0}}};
        run("split aligned dword", guest + 3, 32, coherent, {0xcd, 0xcd, 0xcd, 0xcd, 0xcd}, {}, Abi::FaultReason::Unmapped, guest + 3, 4);
    }
    RunBdaPackedStoreTests(context);
    RunBdaExtendedStoreTests(context);
}

void RunBdaFaultSlotExecutionTests(const Context& context) {
    namespace Abi = ShaderRecompiler::BdaAbi;
    Buffer table(context, sizeof(Abi::Header), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const Abi::Header header{Abi::Version, 0, sizeof(Abi::Range), 0};
    std::memcpy(table.Bytes().data(), &header, sizeof(header));
    Buffer output(context, 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const VkDescriptorBufferInfo tableInfo{table.Handle(), 0, table.Bytes().size()};
    const VkDescriptorBufferInfo outputInfo{output.Handle(), 0, output.Bytes().size()};
    BdaResources first(context, true);
    BdaResources second(context, true);
    const auto firstSlot = first.Fault();
    const auto secondSlot = second.Fault();
    Require(firstSlot.buffer == secondSlot.buffer && firstSlot.range == sizeof(Abi::Fault) && secondSlot.range == sizeof(Abi::Fault) && firstSlot.offset != secondSlot.offset, "two report-only BdaResources did not take 32-byte slots of one fault chunk");
    Pipeline firstPipeline(context, MakeBdaFaultSequenceTestShader({Abi::FaultReason::Unmapped}, 0x7fff11110000ULL), {tableInfo, firstSlot, outputInfo});
    Pipeline secondPipeline(context, MakeBdaFaultSequenceTestShader({Abi::FaultReason::Unmapped}, 0x7fff22220000ULL), {tableInfo, secondSlot, outputInfo});
    Pipeline::RunTogether(context, {&firstPipeline, &secondPipeline});
    const auto reports = [](const BdaResources& resources, const char* address) {
        try {
            resources.CheckFault();
        } catch (const std::runtime_error& error) {
            return std::string(error.what()).find(address) != std::string::npos;
        }
        return false;
    };
    Require(reports(first, "address=0x7fff11110000") && reports(second, "address=0x7fff22220000"), "two dispatches of one batch faulting into neighbouring report-only fault slots did not each report their own address");
}
