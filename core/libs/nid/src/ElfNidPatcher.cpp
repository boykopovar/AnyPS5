#include <nid/ElfPatcher.hpp>
#include <nid/NidResolver.hpp>
#include <nid/NidPatcherUtils.hpp>
#include <nid/NidCompute.hpp>
#include <algorithm>
#include <unordered_map>
#include <utility>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace Nid {

namespace {


void RequireElfRange(const std::vector<std::uint8_t>& elf, std::uint64_t offset, std::uint64_t size, const char* table) {
    if (offset > elf.size() || size > elf.size() - offset)
        throw std::runtime_error(std::string("invalid ELF ") + table + " range");
}

void RequireSeparateStringTable(
    const std::vector<std::uint8_t>& elf,
    const Elf64_Ehdr& ehdr,
    std::uint32_t stringSection,
    std::uint64_t offset,
    std::uint64_t size
) {
    using namespace Internal;
    for (std::uint16_t index = 0u; index < ehdr.e_shnum; ++index) {
        const auto section = Read<Elf64_Shdr>(elf, static_cast<std::size_t>(ehdr.e_shoff) + index * sizeof(Elf64_Shdr));
        if (index == stringSection || section.sh_type == kShtNobits || !(section.sh_flags & kShfAlloc) || !section.sh_size)
            continue;
        if (section.sh_offset < offset + size &&
            (section.sh_offset >= offset || section.sh_size > offset - section.sh_offset))
            throw std::runtime_error("ELF dynstr overlaps another loaded section");
    }
}

std::uint32_t GnuHash(const std::string& name) {
    std::uint32_t h = 5381u;
    for (const unsigned char c : name)
        h = h * 33u + c;
    return h;
}

std::uint32_t SysvHash(const std::string& name) {
    std::uint32_t hash = 0u;
    for (const unsigned char byte : name) {
        hash = (hash << 4u) + byte;
        const auto high = hash & 0xf0000000u;
        hash ^= high >> 24u;
        hash &= ~high;
    }
    return hash;
}

void ValidateSysvHash(const std::vector<std::uint8_t>& elf, std::size_t offset, std::size_t size, std::size_t symCount) {
    using namespace Internal;
    RequireElfRange(elf, offset, size, "hash");
    if (size < 8u) throw std::runtime_error("invalid ELF hash header");
    const auto buckets = Read<std::uint32_t>(elf, offset);
    const auto chains = Read<std::uint32_t>(elf, offset + 4u);
    if (!buckets || chains != symCount || 8u + (std::uint64_t{buckets} + chains) * 4u > size)
        throw std::runtime_error("invalid ELF hash geometry");
}

void RebuildSysvHash(std::vector<std::uint8_t>& elf, std::size_t offset, const std::vector<std::string>& symbolNames) {
    using namespace Internal;
    const auto bucketCount = Read<std::uint32_t>(elf, offset);
    std::vector<std::uint32_t> buckets(bucketCount, 0u);
    std::vector<std::uint32_t> chains(symbolNames.size(), 0u);
    for (std::size_t index = 1u; index < symbolNames.size(); ++index) {
        if (symbolNames[index].empty()) continue;
        const auto bucket = SysvHash(symbolNames[index]) % bucketCount;
        chains[index] = buckets[bucket];
        buckets[bucket] = static_cast<std::uint32_t>(index);
    }
    for (std::size_t index = 0u; index < buckets.size(); ++index)
        Write(elf, offset + 8u + index * 4u, buckets[index]);
    for (std::size_t index = 0u; index < chains.size(); ++index)
        Write(elf, offset + 8u + buckets.size() * 4u + index * 4u, chains[index]);
}


GnuHashLayout ReadGnuHashLayout(const std::vector<std::uint8_t>& elf, std::size_t sectionOffset) {
    using namespace Internal;
    GnuHashLayout layout{};
    layout.NBuckets = Read<std::uint32_t>(elf, sectionOffset + 0u);
    layout.SymOffset = Read<std::uint32_t>(elf, sectionOffset + 4u);
    layout.BloomSize = Read<std::uint32_t>(elf, sectionOffset + 8u);
    layout.BloomShift = Read<std::uint32_t>(elf, sectionOffset + 12u);
    layout.BloomOffset = sectionOffset + 16u;
    layout.BucketsOffset = layout.BloomOffset + static_cast<std::size_t>(layout.BloomSize) * 8u;
    layout.ChainOffset = layout.BucketsOffset + static_cast<std::size_t>(layout.NBuckets) * 4u;
    return layout;
}

void ValidateGnuHash(const std::vector<std::uint8_t>& elf, std::size_t offset, std::size_t size, std::size_t symCount) {
    if (offset > elf.size() || size > elf.size() - offset || size < 16u)
        throw std::runtime_error("invalid gnu.hash section range");
    const auto layout = ReadGnuHashLayout(elf, offset);
    if (layout.SymOffset > symCount || !layout.BloomSize || (layout.BloomSize & (layout.BloomSize - 1u)) ||
        layout.BloomShift >= 32u || (!layout.NBuckets && layout.SymOffset != symCount))
        throw std::runtime_error("invalid gnu.hash geometry");
    const std::uint64_t required = 16u + std::uint64_t{layout.BloomSize} * 8u +
        std::uint64_t{layout.NBuckets} * 4u + (symCount - layout.SymOffset) * 4u;
    if (required > size) throw std::runtime_error("gnu.hash section too small to rebuild in place");
}

void ReorderDynSymForGnuHash(
    std::vector<std::uint8_t>& elf,
    std::size_t dynSymOffset,
    std::size_t symCount,
    std::uint32_t symOffset,
    std::uint32_t bucketCount,
    std::vector<std::string>& symbolNames,
    std::vector<std::uint32_t>& oldToNewIndex,
    std::size_t versymOffset
) {
    using namespace Internal;

    std::vector<std::uint16_t> oldVersions;
    std::vector<std::uint16_t> reorderedVersions;
    if (versymOffset != 0u) {
        oldVersions.resize(symCount);
        reorderedVersions.resize(symCount);
        for (std::size_t i = 0u; i < symCount; ++i)
            oldVersions[i] = Read<std::uint16_t>(elf, versymOffset + i * sizeof(std::uint16_t));
    }

    std::vector<std::uint32_t> movableIndices;
    for (std::uint32_t i = symOffset; i < symCount; ++i)
        movableIndices.push_back(i);

    std::stable_sort(
        movableIndices.begin(), movableIndices.end(),
        [&](const std::uint32_t lhs, const std::uint32_t rhs) {
            return GnuHash(symbolNames[lhs]) % bucketCount < GnuHash(symbolNames[rhs]) % bucketCount;
        }
    );

    std::vector<Elf64_Sym> reorderedSyms(symCount);
    std::vector<std::string> reorderedNames(symCount);

    for (std::uint32_t i = 0u; i < symOffset; ++i) {
        reorderedSyms[i] = Read<Elf64_Sym>(elf, dynSymOffset + i * sizeof(Elf64_Sym));
        reorderedNames[i] = symbolNames[i];
        oldToNewIndex[i] = i;
        if (versymOffset != 0u) reorderedVersions[i] = oldVersions[i];
    }

    for (std::size_t position = 0u; position < movableIndices.size(); ++position) {
        const std::uint32_t oldIndex = movableIndices[position];
        const std::uint32_t newIndex = symOffset + static_cast<std::uint32_t>(position);
        reorderedSyms[newIndex] = Read<Elf64_Sym>(elf, dynSymOffset + oldIndex * sizeof(Elf64_Sym));
        reorderedNames[newIndex] = symbolNames[oldIndex];
        oldToNewIndex[oldIndex] = newIndex;
        if (versymOffset != 0u) reorderedVersions[newIndex] = oldVersions[oldIndex];
    }

    for (std::size_t i = 0u; i < symCount; ++i)
        Write(elf, dynSymOffset + i * sizeof(Elf64_Sym), reorderedSyms[i]);
    for (std::size_t i = 0u; versymOffset != 0u && i < symCount; ++i)
        Write(elf, versymOffset + i * sizeof(std::uint16_t), reorderedVersions[i]);

    symbolNames = std::move(reorderedNames);
}

void FixupRelocationSymbolIndices(
    std::vector<std::uint8_t>& elf,
    const Elf64_Ehdr& ehdr,
    std::uint32_t dynSymSectionIndex,
    const std::vector<std::uint32_t>& oldToNewIndex
) {
    using namespace Internal;

    for (std::uint16_t i = 0u; i < ehdr.e_shnum; ++i) {
        const std::size_t shOffset = static_cast<std::size_t>(ehdr.e_shoff) + i * sizeof(Elf64_Shdr);
        const auto shdr = Read<Elf64_Shdr>(elf, shOffset);
        if (shdr.sh_type != kShtRela) continue;
        if (shdr.sh_link != dynSymSectionIndex) continue;
        if (shdr.sh_entsize != sizeof(Elf64_Rela) || shdr.sh_size % sizeof(Elf64_Rela))
            throw std::runtime_error("invalid ELF relocation section layout");
        RequireElfRange(elf, shdr.sh_offset, shdr.sh_size, "relocation");

        const std::size_t relaOffset = static_cast<std::size_t>(shdr.sh_offset);
        const std::size_t relaCount = static_cast<std::size_t>(shdr.sh_size) / sizeof(Elf64_Rela);

        for (std::size_t r = 0u; r < relaCount; ++r) {
            const std::size_t entryOffset = relaOffset + r * sizeof(Elf64_Rela);
            const auto rela = Read<Elf64_Rela>(elf, entryOffset);

            const auto oldSymIndex = static_cast<std::uint32_t>(rela.r_info >> 32u);
            if (oldSymIndex >= oldToNewIndex.size()) continue;

            const std::uint32_t newSymIndex = oldToNewIndex[oldSymIndex];
            const auto relType = static_cast<std::uint32_t>(rela.r_info & 0xffffffffu);
            const std::uint64_t newInfo = (static_cast<std::uint64_t>(newSymIndex) << 32u) | relType;

            Write(elf, entryOffset + offsetof(Elf64_Rela, r_info), newInfo);
        }
    }
}

void RebuildGnuHash(
    std::vector<std::uint8_t>& elf,
    std::size_t sectionOffset,
    std::size_t sectionSize,
    std::size_t symCount,
    const std::vector<std::string>& symbolNames
) {
    using namespace Internal;

    const GnuHashLayout layout = ReadGnuHashLayout(elf, sectionOffset);

    const std::size_t chainCount = symCount - layout.SymOffset;
    const std::size_t requiredSize = layout.ChainOffset - sectionOffset + chainCount * 4u;
    if (requiredSize > sectionSize)
        throw std::runtime_error("gnu.hash section too small to rebuild in place");

    std::vector<std::uint32_t> hashes(symCount, 0u);
    for (std::size_t i = layout.SymOffset; i < symCount; ++i)
        hashes[i] = GnuHash(symbolNames[i]);

    std::vector<std::uint64_t> bloom(layout.BloomSize, 0u);
    for (std::size_t i = layout.SymOffset; i < symCount; ++i) {
        const std::uint32_t h = hashes[i];
        const std::uint32_t wordIndex = (h / 64u) % layout.BloomSize;
        const std::uint32_t bit1 = h % 64u;
        const std::uint32_t bit2 = (h >> layout.BloomShift) % 64u;
        bloom[wordIndex] |= (std::uint64_t{1} << bit1);
        bloom[wordIndex] |= (std::uint64_t{1} << bit2);
    }

    std::vector<std::uint32_t> buckets(layout.NBuckets, 0u);
    std::vector<std::uint32_t> chain(chainCount, 0u);

    for (std::size_t i = layout.SymOffset; i < symCount; ++i) {
        const std::uint32_t bucketIndex = hashes[i] % layout.NBuckets;
        if (buckets[bucketIndex] == 0u)
            buckets[bucketIndex] = static_cast<std::uint32_t>(i);
    }

    for (std::size_t i = layout.SymOffset; i < symCount; ++i) {
        const std::uint32_t bucketIndex = hashes[i] % layout.NBuckets;
        const bool isLastInBucket = (i + 1u == symCount) || (hashes[i + 1u] % layout.NBuckets != bucketIndex);
        chain[i - layout.SymOffset] = isLastInBucket ? (hashes[i] | 1u) : (hashes[i] & ~std::uint32_t{1});
    }

    for (std::uint32_t bloomIndex = 0u; bloomIndex < layout.BloomSize; ++bloomIndex)
        Write(elf, layout.BloomOffset + bloomIndex * 8u, bloom[bloomIndex]);

    for (std::uint32_t bucketIndex = 0u; bucketIndex < layout.NBuckets; ++bucketIndex)
        Write(elf, layout.BucketsOffset + bucketIndex * 4u, buckets[bucketIndex]);

    for (std::size_t i = 0u; i < chainCount; ++i)
        Write(elf, layout.ChainOffset + i * 4u, chain[i]);

    if (requiredSize < sectionSize)
        std::memset(elf.data() + sectionOffset + requiredSize, 0, sectionSize - requiredSize);
}

std::vector<std::size_t> DynamicEntryOffsets(const std::vector<std::uint8_t>& elf, const Elf64_Ehdr& ehdr) {
    using namespace Internal;

    const auto readEntries = [&](std::uint64_t offset, std::uint64_t size, const char* table) {
        if (size % sizeof(Elf64_Dyn) != 0u)
            throw std::runtime_error(std::string("invalid ELF ") + table + " size");
        RequireElfRange(elf, offset, size, table);

        std::vector<std::size_t> entries;
        const auto count = static_cast<std::size_t>(size / sizeof(Elf64_Dyn));
        for (std::size_t index = 0u; index < count; ++index) {
            const auto entryOffset = static_cast<std::size_t>(offset) + index * sizeof(Elf64_Dyn);
            if (Read<Elf64_Dyn>(elf, entryOffset).d_tag == kDtNull) break;
            entries.push_back(entryOffset);
        }
        return entries;
    };

    if (ehdr.e_phnum != 0u) {
        if (ehdr.e_phoff == 0u || ehdr.e_phentsize != sizeof(Elf64_Phdr))
            throw std::runtime_error("invalid ELF program header table for PT_DYNAMIC lookup");
        RequireElfRange(elf, ehdr.e_phoff, std::uint64_t{ehdr.e_phnum} * sizeof(Elf64_Phdr), "program headers");

        bool foundDynamicSegment = false;
        std::vector<std::size_t> offsets;
        for (std::uint16_t i = 0u; i < ehdr.e_phnum; ++i) {
            const auto phdr = Read<Elf64_Phdr>(elf, static_cast<std::size_t>(ehdr.e_phoff) + i * sizeof(Elf64_Phdr));
            if (phdr.p_type != 2u) continue;
            if (foundDynamicSegment) throw std::runtime_error("multiple PT_DYNAMIC segments");
            foundDynamicSegment = true;
            offsets = readEntries(phdr.p_offset, phdr.p_filesz, "dynamic segment");
        }
        if (foundDynamicSegment) return offsets;
    }

    std::vector<std::size_t> offsets;
    for (std::uint16_t i = 0u; i < ehdr.e_shnum; ++i) {
        const auto shdr = Read<Elf64_Shdr>(elf, static_cast<std::size_t>(ehdr.e_shoff) + i * sizeof(Elf64_Shdr));
        if (shdr.sh_type != kShtDynamic) continue;
        if (shdr.sh_entsize != sizeof(Elf64_Dyn))
            throw std::runtime_error("invalid ELF dynamic section layout");
        auto entries = readEntries(shdr.sh_offset, shdr.sh_size, "dynamic section");
        offsets.insert(offsets.end(), entries.begin(), entries.end());
    }
    return offsets;
}

void ValidateExecutableDynamicStringTable(
    const std::vector<std::uint8_t>& elf,
    const Elf64_Ehdr& ehdr,
    std::uint64_t dynStrOffset,
    std::uint64_t dynStrSize
) {
    using namespace Internal;

    std::size_t standardAddressCount = 0u;
    std::size_t standardSizeCount = 0u;
    std::size_t sceAddressCount = 0u;
    std::size_t sceSizeCount = 0u;
    std::uint64_t standardAddress = 0u;
    std::uint64_t standardSize = 0u;
    std::uint64_t sceAddress = 0u;
    std::uint64_t sceSize = 0u;
    const auto dynamicEntries = DynamicEntryOffsets(elf, ehdr);
    for (const auto entryOffset : dynamicEntries) {
        const auto entry = Read<Elf64_Dyn>(elf, entryOffset);
        if (entry.d_tag == 5) {
            ++standardAddressCount;
            standardAddress = entry.d_val;
        }
        if (entry.d_tag == 10) {
            ++standardSizeCount;
            standardSize = entry.d_val;
        }
        if (entry.d_tag == kDtOsStrtab) {
            ++sceAddressCount;
            sceAddress = entry.d_val;
        }
        if (entry.d_tag == kDtOsStrsz) {
            ++sceSizeCount;
            sceSize = entry.d_val;
        }
    }

    const bool hasStandardPair = standardAddressCount == 1u && standardSizeCount == 1u;
    const bool hasScePair = sceAddressCount == 1u && sceSizeCount == 1u;
    const bool hasAnyStandardTag = standardAddressCount != 0u || standardSizeCount != 0u;
    const bool hasAnySceTag = sceAddressCount != 0u || sceSizeCount != 0u;
    if (!hasAnyStandardTag && !hasAnySceTag) return;
    if (!hasStandardPair && hasAnyStandardTag)
        throw std::runtime_error("ELF executable requires exactly one complete DT_STRTAB/DT_STRSZ pair");
    if (!hasScePair && hasAnySceTag)
        throw std::runtime_error("ELF executable requires exactly one complete DT_OS_STRTAB/DT_OS_STRSZ pair");
    if (hasStandardPair && hasScePair)
        throw std::runtime_error("ELF executable has ambiguous dynamic string table tags");

    if (ehdr.e_phoff == 0u || ehdr.e_phentsize != sizeof(Elf64_Phdr) || ehdr.e_phnum == 0u) {
        throw std::runtime_error("ELF executable dynamic string table has no valid program header table");
    }
    RequireElfRange(elf, ehdr.e_phoff, std::uint64_t{ehdr.e_phnum} * sizeof(Elf64_Phdr), "program headers");
    std::vector<Elf64_Phdr> segments;
    segments.reserve(ehdr.e_phnum);
    for (std::uint16_t index = 0u; index < ehdr.e_phnum; ++index) {
        segments.push_back(Read<Elf64_Phdr>(elf, static_cast<std::size_t>(ehdr.e_phoff) + index * sizeof(Elf64_Phdr)));
    }

    if (hasScePair) {
        constexpr std::uint32_t kPtSceDynlibData = 0x61000000u;
        const Elf64_Phdr* sceDynlib = nullptr;
        for (const auto& segment : segments) {
            if (segment.p_type != kPtSceDynlibData) continue;
            if (sceDynlib) throw std::runtime_error("multiple PT_SCE_DYNLIBDATA segments for executable string table");
            sceDynlib = &segment;
        }
        if (!sceDynlib) throw std::runtime_error("missing PT_SCE_DYNLIBDATA for SCE executable string table");
        RequireElfRange(elf, sceDynlib->p_offset, sceDynlib->p_filesz, "SCE dynamic data");
        if (sceAddress > sceDynlib->p_filesz || sceSize > sceDynlib->p_filesz - sceAddress ||
            sceSize != dynStrSize || sceDynlib->p_offset > UINT64_MAX - sceAddress ||
            sceDynlib->p_offset + sceAddress != dynStrOffset) {
            throw std::runtime_error("DT_OS_STRTAB does not match .dynstr section");
        }
        RequireElfRange(elf, sceDynlib->p_offset + sceAddress, sceSize, "SCE dynamic string table");
        return;
    }

    if (standardSize != dynStrSize)
        throw std::runtime_error("DT_STRTAB does not match .dynstr section");

    bool mapped = false;
    std::uint64_t mappedOffset = 0u;
    for (const auto& segment : segments) {
        if (segment.p_type != 1u || (segment.p_flags & 4u) == 0u || standardAddress < segment.p_vaddr)
            continue;
        const auto relativeOffset = standardAddress - segment.p_vaddr;
        if (relativeOffset >= segment.p_filesz || standardSize > segment.p_filesz - relativeOffset)
            continue;
        if (segment.p_offset > UINT64_MAX - relativeOffset)
            throw std::runtime_error("DT_STRTAB file offset overflow");
        const auto candidateOffset = segment.p_offset + relativeOffset;
        if (mapped && candidateOffset != mappedOffset)
            throw std::runtime_error("DT_STRTAB maps to ambiguous file ranges");
        mapped = true;
        mappedOffset = candidateOffset;
    }
    if (!mapped || mappedOffset != dynStrOffset)
        throw std::runtime_error("DT_STRTAB does not match .dynstr section");
    RequireElfRange(elf, mappedOffset, standardSize, "dynamic string table");
}

void RemapDynamicNameOffsets(
    std::vector<std::uint8_t>& elf,
    const Elf64_Ehdr& ehdr,
    const std::vector<std::pair<std::uint32_t, std::uint32_t>>& oldToNewOffset
) {
    using namespace Internal;

    for (const auto entryOffset : DynamicEntryOffsets(elf, ehdr)) {
        const auto dyn = Read<Elf64_Dyn>(elf, entryOffset);
        if (!IsDynamicNameTag(dyn.d_tag)) continue;

        const auto oldNameOffset = static_cast<std::uint32_t>(dyn.d_val);
        const auto mapped = std::find_if(
            oldToNewOffset.begin(), oldToNewOffset.end(),
            [&](const auto& entry) { return entry.first == oldNameOffset; }
        );
        if (mapped == oldToNewOffset.end()) continue;

        const auto value = IsPackedDynamicNameTag(dyn.d_tag)
            ? (dyn.d_val & 0xffffffff00000000ull) | mapped->second
            : static_cast<std::uint64_t>(mapped->second);
        Write(elf, entryOffset + offsetof(Elf64_Dyn, d_val), value);
    }
}

struct VersionNameField {
    std::size_t Offset;
    std::uint32_t Name;
};

std::vector<VersionNameField> ReadVersionNameFields(const std::vector<std::uint8_t>& elf, const Elf64_Ehdr& ehdr) {
    using namespace Internal;
    std::vector<VersionNameField> fields;
    for (std::uint16_t i = 0u; i < ehdr.e_shnum; ++i) {
        const auto section = Read<Elf64_Shdr>(elf, static_cast<std::size_t>(ehdr.e_shoff) + i * sizeof(Elf64_Shdr));
        if (section.sh_type != kShtGnuVerneed || section.sh_size == 0u) continue;
        if (section.sh_offset > elf.size() || section.sh_size > elf.size() - section.sh_offset)
            throw std::runtime_error("invalid .gnu.version_r section range");
        const auto location = [&](std::uint64_t relative, std::size_t size) {
            if (relative > section.sh_size || size > section.sh_size - relative)
                throw std::runtime_error(".gnu.version_r record outside section");
            return static_cast<std::size_t>(section.sh_offset + relative);
        };
        const auto advance = [&](std::uint64_t current, std::uint32_t step, std::size_t size) {
            if (step < size || step > section.sh_size - current)
                throw std::runtime_error("invalid .gnu.version_r record link");
            return current + step;
        };
        std::uint64_t current = 0u;
        while (true) {
            const auto offset = location(current, sizeof(Elf64_Verneed));
            const auto need = Read<Elf64_Verneed>(elf, offset);
            if (need.vn_version != 1u) throw std::runtime_error("unsupported .gnu.version_r structure version");
            fields.push_back({offset + offsetof(Elf64_Verneed, vn_file), need.vn_file});
            if (need.vn_cnt != 0u) {
                auto auxiliary = advance(current, need.vn_aux, sizeof(Elf64_Verneed));
                for (std::uint16_t index = 0u; index < need.vn_cnt; ++index) {
                    const auto auxOffset = location(auxiliary, sizeof(Elf64_Vernaux));
                    const auto aux = Read<Elf64_Vernaux>(elf, auxOffset);
                    fields.push_back({auxOffset + offsetof(Elf64_Vernaux, vna_name), aux.vna_name});
                    if (index + 1u == need.vn_cnt) {
                        if (aux.vna_next != 0u) throw std::runtime_error(".gnu.version_r auxiliary count mismatch");
                    } else {
                        auxiliary = advance(auxiliary, aux.vna_next, sizeof(Elf64_Vernaux));
                    }
                }
            }
            if (need.vn_next == 0u) break;
            current = advance(current, need.vn_next, sizeof(Elf64_Verneed));
        }
    }
    return fields;
}

void RemapVerneedOffsets(
    std::vector<std::uint8_t>& elf,
    const Elf64_Ehdr& ehdr,
    const std::vector<std::pair<std::uint32_t, std::uint32_t>>& oldToNewOffset
) {
    using namespace Internal;
    for (const auto& field : ReadVersionNameFields(elf, ehdr)) {
        const auto mapped = std::find_if(oldToNewOffset.begin(), oldToNewOffset.end(),
            [&](const auto& entry) { return entry.first == field.Name; });
        if (mapped != oldToNewOffset.end()) Write(elf, field.Offset, mapped->second);
    }
}

std::vector<std::uint32_t> CollectDynamicNameOffsets(const std::vector<std::uint8_t>& elf, const Elf64_Ehdr& ehdr) {
    using namespace Internal;

    std::vector<std::uint32_t> offsets;
    for (const auto entryOffset : DynamicEntryOffsets(elf, ehdr)) {
        const auto dyn = Read<Elf64_Dyn>(elf, entryOffset);
        if (IsDynamicNameTag(dyn.d_tag))
            offsets.push_back(static_cast<std::uint32_t>(dyn.d_val));
    }
    return offsets;
}

std::vector<std::uint32_t> CollectVerneedNameOffsets(const std::vector<std::uint8_t>& elf, const Elf64_Ehdr& ehdr) {
    std::vector<std::uint32_t> offsets;
    for (const auto& field : ReadVersionNameFields(elf, ehdr)) offsets.push_back(field.Name);
    return offsets;
}

}

void ElfNidPatcher::PatchNids(std::vector<std::uint8_t>& elf, const std::string& libraryName, const std::unordered_set<std::string>& excludedExports, const PatchOptions& options) const {
    using namespace Internal;

    if (elf.size() < sizeof(Elf64_Ehdr)) throw std::runtime_error("file too small");
    if (elf[4] != 2) throw std::runtime_error("not ELF64");

    const auto ehdr = Read<Elf64_Ehdr>(elf, 0u);
    if (ehdr.e_ident[5] != 1 || ehdr.e_shentsize != sizeof(Elf64_Shdr))
        throw std::runtime_error("unsupported ELF byte order or section header size");
    RequireElfRange(elf, ehdr.e_shoff, std::uint64_t{ehdr.e_shnum} * sizeof(Elf64_Shdr), "section table");

    std::size_t dynSymOffset = 0u, dynSymSize = 0u;
    std::size_t gnuHashOffset = 0u, gnuHashSize = 0u;
    std::uint32_t gnuHashLink = 0u;
    std::size_t sysvHashOffset = 0u, sysvHashSize = 0u;
    std::uint32_t sysvHashLink = 0u;
    std::size_t versymOffset = 0u, versymSize = 0u;
    std::uint32_t versymLink = 0u;
    bool hasDynamic = false;
    std::uint32_t dynSymSectionIndex = 0u;
    std::uint32_t dynSymSectionLink = 0u;
    bool hasDynSym = false;
    std::vector<std::uint32_t> verneedLinks;
    std::uint32_t gnuHashSymOffset = 0u;
    for (std::uint16_t i = 0u; i < ehdr.e_shnum; ++i) {
        const std::size_t shOffset = static_cast<std::size_t>(ehdr.e_shoff) + i * sizeof(Elf64_Shdr);
        const auto shdr = Read<Elf64_Shdr>(elf, shOffset);
        if (shdr.sh_type == kShtDynamic) hasDynamic = true;
        if (shdr.sh_type == kShtDynsym) {
            if (shdr.sh_entsize != sizeof(Elf64_Sym) || shdr.sh_size % sizeof(Elf64_Sym) || shdr.sh_link >= ehdr.e_shnum)
                throw std::runtime_error("invalid ELF dynsym layout");
            if (hasDynSym) throw std::runtime_error("multiple ELF dynsym sections");
            RequireElfRange(elf, shdr.sh_offset, shdr.sh_size, "dynsym");
            dynSymOffset = static_cast<std::size_t>(shdr.sh_offset);
            dynSymSize = static_cast<std::size_t>(shdr.sh_size);
            dynSymSectionIndex = i;
            dynSymSectionLink = shdr.sh_link;
            hasDynSym = true;
        }
        if (shdr.sh_type == kShtGnuHash) {
            gnuHashOffset = static_cast<std::size_t>(shdr.sh_offset);
            gnuHashSize = static_cast<std::size_t>(shdr.sh_size);
            gnuHashLink = shdr.sh_link;
        }
        if (shdr.sh_type == kShtHash) {
            sysvHashOffset = static_cast<std::size_t>(shdr.sh_offset);
            sysvHashSize = static_cast<std::size_t>(shdr.sh_size);
            sysvHashLink = shdr.sh_link;
        }
        if (shdr.sh_type == kShtGnuVersym) {
            versymOffset = static_cast<std::size_t>(shdr.sh_offset);
            versymSize = static_cast<std::size_t>(shdr.sh_size);
            versymLink = shdr.sh_link;
        }
        if (shdr.sh_type == kShtGnuVerneed && shdr.sh_size != 0u) verneedLinks.push_back(shdr.sh_link);
        if (shdr.sh_type == kShtGnuVerdef)
            throw std::runtime_error("unsupported .gnu.version_d section: symbol version definitions cannot be preserved");
    }

    if (options.executable && dynSymOffset == 0u && !hasDynamic) {
        if (ehdr.e_phnum) {
            if (!ehdr.e_phoff || ehdr.e_phentsize != sizeof(Elf64_Phdr) || ehdr.e_phnum == 0xffffu)
                throw std::runtime_error("unsupported ELF program header layout");
            RequireElfRange(elf, ehdr.e_phoff, std::uint64_t{ehdr.e_phnum} * sizeof(Elf64_Phdr), "program headers");
            for (std::uint16_t index = 0u; index < ehdr.e_phnum; ++index) {
                const auto segment = Read<Elf64_Phdr>(elf, ehdr.e_phoff + index * sizeof(Elf64_Phdr));
                if (segment.p_type == 2u)
                    throw std::runtime_error("unsupported ELF PT_DYNAMIC without a .dynsym section");
            }
        }
        return;
    }
    if (dynSymOffset == 0u) throw std::runtime_error("no .dynsym section");
    if (std::any_of(verneedLinks.begin(), verneedLinks.end(), [&](std::uint32_t link) { return link != dynSymSectionLink; }))
        throw std::runtime_error("invalid .gnu.version_r string table link");

    const std::size_t symCount = dynSymSize / sizeof(Elf64_Sym);
    if (symCount == 0u) throw std::runtime_error(".dynsym is empty");
    if (versymOffset != 0u) {
        if (versymLink != dynSymSectionIndex)
            throw std::runtime_error("invalid ELF version symbol table link");
        RequireElfRange(elf, versymOffset, versymSize, "versym");
        if (versymSize < symCount * sizeof(std::uint16_t))
            throw std::runtime_error("invalid ELF version symbol table size");
    }
    if (sysvHashOffset != 0u) {
        if (sysvHashLink != dynSymSectionIndex) throw std::runtime_error("invalid ELF hash symbol table link");
        ValidateSysvHash(elf, sysvHashOffset, sysvHashSize, symCount);
    }
    if (gnuHashOffset != 0u) {
        if (gnuHashLink != dynSymSectionIndex) throw std::runtime_error("invalid gnu.hash symbol table link");
        ValidateGnuHash(elf, gnuHashOffset, gnuHashSize, symCount);
        gnuHashSymOffset = Read<std::uint32_t>(elf, gnuHashOffset + 4u);
    }

    std::size_t dynStrOffset = 0u, dynStrSize = 0u;
    {
        const std::size_t shOffset = static_cast<std::size_t>(ehdr.e_shoff) + dynSymSectionLink * sizeof(Elf64_Shdr);
        const auto shdr = Read<Elf64_Shdr>(elf, shOffset);
        if (shdr.sh_type != 3) throw std::runtime_error("invalid ELF dynstr section type");
        RequireElfRange(elf, shdr.sh_offset, shdr.sh_size, "dynstr");
        dynStrOffset = static_cast<std::size_t>(shdr.sh_offset);
        dynStrSize = static_cast<std::size_t>(shdr.sh_size);
    }

    if (dynStrOffset == 0u) throw std::runtime_error("no .dynstr section");
    if (options.executable) ValidateExecutableDynamicStringTable(elf, ehdr, dynStrOffset, dynStrSize);

    const std::vector<std::uint8_t> origDynStr(
        elf.begin() + static_cast<std::ptrdiff_t>(dynStrOffset),
        elf.begin() + static_cast<std::ptrdiff_t>(dynStrOffset + dynStrSize)
    );

    std::vector<std::string> importedNames;
    std::vector<std::string> exportedNames;
    for (std::size_t i = 1u; i < symCount; ++i) {
        const std::size_t symOffset = dynSymOffset + i * sizeof(Elf64_Sym);
        const auto sym = Read<Elf64_Sym>(elf, symOffset);
        if (sym.st_name == 0u) continue;
        const std::uint8_t binding = sym.st_info >> 4u;
        if (binding == kStbLocal) continue;
        if (sym.st_shndx == kShnUndef) {
            const auto name = ReadCStr(origDynStr, sym.st_name);
            if (!name.empty()) importedNames.push_back(name);
            continue;
        }
        const std::string symName = ReadCStr(origDynStr, sym.st_name);
        if (symName.empty()) continue;
        exportedNames.push_back(symName);
    }

    const auto nidMap = options.executable ? std::unordered_map<std::string, std::string>{} : ResolveNids(exportedNames, libraryName, excludedExports);
    const auto importMap = ResolveImportNids(importedNames, excludedExports, options);

    struct SymbolNameUse {
        std::size_t symIndex;
        std::uint32_t oldNameOffset;
        std::string newValue;
    };

    std::vector<SymbolNameUse> uses;
    std::vector<std::size_t> versymOffsetsToReset;
    std::unordered_map<std::string, std::pair<std::uint64_t, std::uint16_t>> patchedExports;
    for (std::size_t i = 1u; i < symCount; ++i) {
        const std::size_t symOffset = dynSymOffset + i * sizeof(Elf64_Sym);
        const auto sym = Read<Elf64_Sym>(elf, symOffset);
        if (sym.st_name == 0u) continue;

        const std::uint8_t binding = sym.st_info >> 4u;
        const bool isPatchable = binding != kStbLocal && sym.st_shndx != kShnUndef;

        const std::string symName = ReadCStr(origDynStr, sym.st_name);
        if (symName.empty()) continue;

        std::string newValue = symName;
        if (isPatchable) {
            const auto it = nidMap.find(symName);
            if (it != nidMap.end())
                newValue = it->second;
            const auto [existing, inserted] = patchedExports.try_emplace(newValue, sym.st_value, sym.st_shndx);
            if (!inserted && existing->second != std::pair{sym.st_value, sym.st_shndx})
                throw std::runtime_error("duplicate patched export name: " + newValue);
        } else if (binding != kStbLocal && sym.st_shndx == kShnUndef) {
            const bool isUnversioned = versymOffset == 0u ||
                (Read<std::uint16_t>(elf, versymOffset + i * sizeof(std::uint16_t)) <= 1u);
            if (options.executable || isUnversioned) {
                newValue = importMap.at(symName);
                if (options.executable && newValue != symName && versymOffset != 0u)
                    versymOffsetsToReset.push_back(versymOffset + i * sizeof(std::uint16_t));
            }
        }

        uses.push_back(SymbolNameUse{i, sym.st_name, newValue});
    }

    std::vector<std::pair<std::uint32_t, std::string>> names;
    const auto addName = [&](std::uint32_t oldOffset, std::string value) {
        const auto existing = std::find_if(
            names.begin(), names.end(),
            [&](const auto& entry) { return entry.first == oldOffset && entry.second == value; }
        );
        if (existing == names.end()) names.emplace_back(oldOffset, std::move(value));
    };
    for (const auto& use : uses) addName(use.oldNameOffset, use.newValue);

    std::vector<std::uint32_t> preservedOffsets = CollectDynamicNameOffsets(elf, ehdr);
    const std::vector<std::uint32_t> verneedOffsets = CollectVerneedNameOffsets(elf, ehdr);
    preservedOffsets.insert(preservedOffsets.end(), verneedOffsets.begin(), verneedOffsets.end());
    for (const auto oldOffset : preservedOffsets) addName(oldOffset, ReadCStr(origDynStr, oldOffset));

    std::vector<std::string> values;
    for (const auto& name : names) values.push_back(name.second);
    std::sort(values.begin(), values.end(), [](const std::string& left, const std::string& right) {
        return std::lexicographical_compare(right.rbegin(), right.rend(), left.rbegin(), left.rend());
    });
    values.erase(std::unique(values.begin(), values.end()), values.end());

    std::vector<std::uint8_t> newDynStr;
    newDynStr.push_back(0u);
    std::unordered_map<std::string, std::uint32_t> valueOffsets;
    const std::string* previous = nullptr;
    std::uint32_t previousOffset = 0u;
    for (const auto& value : values) {
        if (previous && previous->size() >= value.size() &&
            previous->compare(previous->size() - value.size(), value.size(), value) == 0) {
            valueOffsets.emplace(value, previousOffset + static_cast<std::uint32_t>(previous->size() - value.size()));
            continue;
        }
        previousOffset = static_cast<std::uint32_t>(newDynStr.size());
        previous = &value;
        valueOffsets.emplace(value, previousOffset);
        newDynStr.insert(newDynStr.end(), value.begin(), value.end());
        newDynStr.push_back(0u);
    }

    std::vector<std::pair<std::uint32_t, std::uint32_t>> preservedToNewOffset;
    for (const auto offset : preservedOffsets)
        preservedToNewOffset.emplace_back(offset, valueOffsets.at(ReadCStr(origDynStr, offset)));

    std::uint64_t relocatedSceDynlibSourceOffset = 0;
    std::uint64_t relocatedSceDynlibOffset = 0;
    std::uint64_t relocatedSceDynlibSize = 0;
    bool relocatedSceDynlib = false;
    std::uint64_t relocatedDynamicSourceOffset = 0;
    std::uint64_t relocatedDynamicOffset = 0;
    std::uint64_t relocatedDynamicAddress = 0;
    std::uint64_t relocatedDynamicSize = 0;
    bool relocatedDynamic = false;

    if (newDynStr.size() > dynStrSize && options.executable) {
        if (ehdr.e_phentsize != sizeof(Elf64_Phdr) || ehdr.e_phnum == 0 || ehdr.e_phnum >= 0xfffdu)
            throw std::runtime_error("invalid ELF program header table for string growth");
        RequireElfRange(elf, ehdr.e_phoff, std::uint64_t{ehdr.e_phnum} * sizeof(Elf64_Phdr), "program headers");
        const auto align = [](std::uint64_t value) {
            if (value > UINT64_MAX - 4095u) throw std::runtime_error("ELF address overflow");
            return (value + 4095u) & ~std::uint64_t{4095u};
        };
        std::vector<Elf64_Phdr> segments;
        std::uint64_t virtualEnd = 0;
        bool hasPhdr = false;
        for (std::size_t index = 0; index < ehdr.e_phnum; ++index) {
            const auto segment = Read<Elf64_Phdr>(elf, ehdr.e_phoff + index * sizeof(Elf64_Phdr));
            segments.push_back(segment);
            hasPhdr |= segment.p_type == 6;
            if (segment.p_type != 1) continue;
            if (segment.p_memsz > UINT64_MAX - segment.p_vaddr) throw std::runtime_error("ELF segment address overflow");
            virtualEnd = std::max(virtualEnd, segment.p_vaddr + segment.p_memsz);
        }
        if (!virtualEnd) throw std::runtime_error("ELF executable has no load segment");
        if (!hasPhdr) segments.insert(segments.begin(), Elf64_Phdr{6, 4, 0, 0, 0, 0, 0, 8});
        const auto fileOffset = align(elf.size());
        const auto address = align(virtualEnd);
        const auto newDynStrSize = static_cast<std::uint64_t>(newDynStr.size());
        const auto inputSize = static_cast<std::uint64_t>(elf.size());
        if (newDynStrSize > UINT64_MAX - inputSize)
            throw std::runtime_error("ELF string segment overflow");
        const auto maximumAlignmentPadding = std::max<std::uint64_t>(0x100000u, inputSize + newDynStrSize);
        const auto tableSize = (segments.size() + 1u) * sizeof(Elf64_Phdr);
        if (tableSize > UINT64_MAX - fileOffset)
            throw std::runtime_error("ELF program header table overflow");
        const auto minimumDataOffset = fileOffset + tableSize;

        for (auto& segment : segments) {
            if (segment.p_type != 6) continue;
            segment = {6, 4, fileOffset, address, address, tableSize, tableSize, 8};
        }

        const auto dynamicEntries = DynamicEntryOffsets(elf, ehdr);
        std::size_t standardAddressCount = 0;
        std::size_t standardSizeCount = 0;
        std::size_t sceAddressCount = 0;
        std::size_t sceSizeCount = 0;
        for (const auto entryOffset : dynamicEntries) {
            const auto entry = Read<Elf64_Dyn>(elf, entryOffset);
            if (entry.d_tag == 5) ++standardAddressCount;
            if (entry.d_tag == 10) ++standardSizeCount;
            if (entry.d_tag == kDtOsStrtab) ++sceAddressCount;
            if (entry.d_tag == kDtOsStrsz) ++sceSizeCount;
        }
        const bool hasStandardPair = standardAddressCount == 1 && standardSizeCount == 1;
        const bool hasScePair = sceAddressCount == 1 && sceSizeCount == 1;
        if ((!hasStandardPair && !hasScePair) ||
            (standardAddressCount != 0 && !hasStandardPair) ||
            (standardSizeCount != 0 && !hasStandardPair) ||
            (sceAddressCount != 0 && !hasScePair) ||
            (sceSizeCount != 0 && !hasScePair) ||
            (hasStandardPair && hasScePair))
            throw std::runtime_error("ELF executable requires exactly one complete DT_STRTAB/DT_STRSZ pair");

        std::size_t sceDynlibIndex = segments.size();
        std::uint64_t sceDynlibSourceOffset = 0;
        std::uint64_t sceDynlibSize = 0;
        std::uint64_t sceDynlibOffset = minimumDataOffset;
        if (hasScePair) {
            constexpr std::uint32_t kPtSceDynlibData = 0x61000000u;
            for (std::size_t index = 0; index < segments.size(); ++index) {
                if (segments[index].p_type != kPtSceDynlibData) continue;
                if (sceDynlibIndex != segments.size())
                    throw std::runtime_error("multiple PT_SCE_DYNLIBDATA segments for executable string growth");
                sceDynlibIndex = index;
            }
            if (sceDynlibIndex == segments.size())
                throw std::runtime_error("missing PT_SCE_DYNLIBDATA for SCE executable string growth");
            const auto& sceDynlib = segments[sceDynlibIndex];
            RequireElfRange(elf, sceDynlib.p_offset, sceDynlib.p_filesz, "SCE dynamic data");
            sceDynlibSourceOffset = sceDynlib.p_offset;
            sceDynlibSize = sceDynlib.p_filesz;

            const auto alignToSegment = [](std::uint64_t value, std::uint64_t alignment, std::uint64_t segmentAddress) {
                if (alignment <= 1u) return value;
                if ((alignment & (alignment - 1u)) != 0u)
                    throw std::runtime_error("invalid PT_SCE_DYNLIBDATA alignment");
                const auto mask = alignment - 1u;
                const auto current = value & mask;
                const auto target = segmentAddress & mask;
                const auto delta = (target - current) & mask;
                if (delta > UINT64_MAX - value)
                    throw std::runtime_error("ELF SCE dynamic data offset overflow");
                return value + delta;
            };
            if (sceDynlib.p_align > 1u) {
                const auto mask = sceDynlib.p_align - 1u;
                if ((sceDynlib.p_align & mask) != 0u ||
                    (sceDynlib.p_offset & mask) != (sceDynlib.p_vaddr & mask))
                    throw std::runtime_error("invalid PT_SCE_DYNLIBDATA alignment");
            }
            sceDynlibOffset = alignToSegment(minimumDataOffset, sceDynlib.p_align, sceDynlib.p_vaddr);
            if (sceDynlibOffset - minimumDataOffset > maximumAlignmentPadding)
                throw std::runtime_error("PT_SCE_DYNLIBDATA alignment padding exceeds safety limit");
        }

        const auto dataPrefixSize = sceDynlibOffset - fileOffset;
        if (sceDynlibSize > UINT64_MAX - dataPrefixSize ||
            newDynStrSize > UINT64_MAX - dataPrefixSize - sceDynlibSize)
            throw std::runtime_error("ELF string segment overflow");
        const auto segmentSize = dataPrefixSize + sceDynlibSize + newDynStrSize;
        if (segmentSize > UINT64_MAX - address || segmentSize > SIZE_MAX - fileOffset)
            throw std::runtime_error("ELF string segment overflow");
        const auto newDynStrOffset = sceDynlibOffset + sceDynlibSize;

        if (hasScePair) {
            auto& sceDynlib = segments[sceDynlibIndex];
            sceDynlib.p_offset = sceDynlibOffset;
            sceDynlib.p_filesz = sceDynlibSize + newDynStrSize;
            sceDynlib.p_memsz = std::max(sceDynlib.p_memsz, sceDynlib.p_filesz);
            relocatedSceDynlibSourceOffset = sceDynlibSourceOffset;
            relocatedSceDynlibOffset = sceDynlibOffset;
            relocatedSceDynlibSize = sceDynlibSize;
            relocatedSceDynlib = true;

            for (auto& segment : segments) {
                if (segment.p_type != 2u || segment.p_offset < sceDynlibSourceOffset) continue;
                const auto relativeOffset = segment.p_offset - sceDynlibSourceOffset;
                if (relativeOffset > sceDynlibSize || segment.p_filesz > sceDynlibSize - relativeOffset) continue;
                const auto oldVirtualAddress = segment.p_vaddr;
                const auto oldPhysicalAddress = segment.p_paddr;
                segment.p_offset = sceDynlibOffset + relativeOffset;
                segment.p_vaddr = address + (segment.p_offset - fileOffset);
                if (oldPhysicalAddress == oldVirtualAddress) segment.p_paddr = segment.p_vaddr;
                if (segment.p_align > 1u && segment.p_offset % segment.p_align != segment.p_vaddr % segment.p_align)
                    throw std::runtime_error("invalid relocated PT_DYNAMIC alignment");
                relocatedDynamicSourceOffset = sceDynlibSourceOffset + relativeOffset;
                relocatedDynamicOffset = segment.p_offset;
                relocatedDynamicAddress = segment.p_vaddr;
                relocatedDynamicSize = segment.p_filesz;
                relocatedDynamic = true;
            }
        }
        segments.push_back({1, 4, fileOffset, address, address, segmentSize, segmentSize, 4096});
        elf.resize(static_cast<std::size_t>(fileOffset + segmentSize), 0);
        for (std::size_t index = 0; index < segments.size(); ++index)
            Write(elf, fileOffset + index * sizeof(Elf64_Phdr), segments[index]);
        Write(elf, offsetof(Elf64_Ehdr, e_phoff), fileOffset);
        Write(elf, offsetof(Elf64_Ehdr, e_phnum), static_cast<std::uint16_t>(segments.size()));
        dynStrOffset = static_cast<std::size_t>(newDynStrOffset);
        dynStrSize = newDynStr.size();
        const auto stringAddress = address + (newDynStrOffset - fileOffset);
        const auto sectionOffset = ehdr.e_shoff + dynSymSectionLink * sizeof(Elf64_Shdr);
        auto strings = Read<Elf64_Shdr>(elf, sectionOffset);
        strings.sh_offset = dynStrOffset;
        strings.sh_addr = stringAddress;
        strings.sh_size = dynStrSize;
        Write(elf, sectionOffset, strings);

        for (const auto entryOffset : dynamicEntries) {
            auto entry = Read<Elf64_Dyn>(elf, entryOffset);
            if (entry.d_tag == 5) entry.d_val = stringAddress;
            if (entry.d_tag == 10) entry.d_val = dynStrSize;
            if (entry.d_tag == kDtOsStrtab) entry.d_val = newDynStrOffset - sceDynlibOffset;
            if (entry.d_tag == kDtOsStrsz) entry.d_val = dynStrSize;
            Write(elf, entryOffset, entry);
        }
    }
    if (newDynStr.size() > dynStrSize) {
        throw std::runtime_error("rebuilt .dynstr exceeds original section size; relinking with a larger section is required");
    }
    RequireSeparateStringTable(elf, ehdr, dynSymSectionLink, dynStrOffset, dynStrSize);
    for (const auto offset : versymOffsetsToReset) Write(elf, offset, std::uint16_t{1});
    newDynStr.resize(dynStrSize, 0u);

    std::vector<std::string> newSymbolNames(symCount);
    for (const auto& use : uses) {
        newSymbolNames[use.symIndex] = use.newValue;
        Write(elf, dynSymOffset + use.symIndex * sizeof(Elf64_Sym) + offsetof(Elf64_Sym, st_name), valueOffsets.at(use.newValue));
    }

    std::memcpy(elf.data() + dynStrOffset, newDynStr.data(), newDynStr.size());

    RemapDynamicNameOffsets(elf, ehdr, preservedToNewOffset);
    RemapVerneedOffsets(elf, ehdr, preservedToNewOffset);

    if (gnuHashOffset != 0u) {
        const auto bucketCount = Read<std::uint32_t>(elf, gnuHashOffset);
        std::vector<std::uint32_t> oldToNewIndex(symCount);
        ReorderDynSymForGnuHash(elf, dynSymOffset, symCount, gnuHashSymOffset, bucketCount, newSymbolNames, oldToNewIndex, versymOffset);
        FixupRelocationSymbolIndices(elf, ehdr, dynSymSectionIndex, oldToNewIndex);
        RebuildGnuHash(elf, gnuHashOffset, gnuHashSize, symCount, newSymbolNames);
    }
    if (sysvHashOffset != 0u) RebuildSysvHash(elf, sysvHashOffset, newSymbolNames);
    if (relocatedSceDynlib) {
        std::copy_n(
            elf.begin() + static_cast<std::size_t>(relocatedSceDynlibSourceOffset),
            static_cast<std::size_t>(relocatedSceDynlibSize),
            elf.begin() + static_cast<std::size_t>(relocatedSceDynlibOffset)
        );
    }
    if (relocatedDynamic) {
        for (std::uint16_t index = 0; index < ehdr.e_shnum; ++index) {
            const auto sectionOffset = static_cast<std::size_t>(ehdr.e_shoff) + index * sizeof(Elf64_Shdr);
            auto section = Read<Elf64_Shdr>(elf, sectionOffset);
            if (section.sh_type != kShtDynamic ||
                section.sh_offset != relocatedDynamicSourceOffset ||
                section.sh_size != relocatedDynamicSize)
                continue;
            section.sh_offset = relocatedDynamicOffset;
            section.sh_addr = relocatedDynamicAddress;
            Write(elf, sectionOffset, section);
        }
    }
}

}
