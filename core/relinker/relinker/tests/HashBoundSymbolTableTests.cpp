#include "ElfFixture.hpp"
#include "RelinkerProcess.hpp"
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace RelinkerTests;

void require(const bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

const Bytes kCode = {0xC3};

constexpr std::size_t kTagStride = 16;
constexpr std::size_t kTagBase = kCodeOffset + kDynamicVaddr;
constexpr std::size_t kEntryPointOffset = 24;

constexpr std::uint64_t kDataVaddr = 0x1000;
constexpr std::uint64_t kDataSize = 0x1000;

constexpr std::size_t kStrTab = kCodeOffset + kDataVaddr;
constexpr std::size_t kSymTab = kStrTab + 0x100;
constexpr std::size_t kHash = kSymTab + 0x80;
constexpr std::size_t kGnuHash = kHash + 0x100;

constexpr std::int64_t kDtNull = 0;
constexpr std::int64_t kDtNeeded = 1;
constexpr std::int64_t kDtHash = 4;
constexpr std::int64_t kDtStrTab = 5;
constexpr std::int64_t kDtSymTab = 6;
constexpr std::int64_t kDtStrSz = 10;
constexpr std::int64_t kDtSymEnt = 11;
constexpr std::int64_t kDtGnuHash = 0x6ffffef5;

constexpr std::uint32_t kPtSceDynlibData = 0x61000000;
constexpr std::uint16_t kStbGlobal = 1;
constexpr std::uint8_t kSttObject = 1;
constexpr std::uint64_t kExportValue = 0x8;
constexpr std::uint64_t kExportSize = 8;

struct Layout {
    bool Sce = false;
    std::int64_t HashTag = kDtGnuHash;
    std::uint64_t BucketCount = 4;
    std::uint64_t FirstSymbol = 1;
    std::uint64_t BloomCount = 1;
    std::vector<std::uint32_t> Buckets = {1, 0, 0, 0};
    std::vector<std::uint32_t> Chains = {1};
    bool TableFits = true;
    bool BothHashTags = false;
};

std::vector<std::pair<std::int64_t, std::uint64_t>> Tags(const Layout& layout) {
    std::vector<std::pair<std::int64_t, std::uint64_t>> tags;
    tags.emplace_back(kDtStrTab, kStrTab - kCodeOffset);
    tags.emplace_back(kDtStrSz, 0x100);
    tags.emplace_back(kDtSymTab, kSymTab - kCodeOffset);
    tags.emplace_back(kDtSymEnt, 24);
    if (layout.BothHashTags) {
        tags.emplace_back(kDtHash, kHash - kCodeOffset);
        tags.emplace_back(kDtGnuHash, kGnuHash - kCodeOffset);
    } else {
        tags.emplace_back(layout.HashTag, kHash - kCodeOffset);
    }
    tags.emplace_back(kDtNeeded, 1);
    tags.emplace_back(kDtNull, 0);
    return tags;
}

void WriteTag(Bytes& image, const std::size_t index, const std::int64_t tag, const std::uint64_t value) {
    Write<std::int64_t>(image, kTagBase + index * kTagStride, tag);
    Write<std::uint64_t>(image, kTagBase + index * kTagStride + 8, value);
}

void WriteSymbol(Bytes& image, const std::size_t index, const std::uint32_t name, const std::uint8_t binding,
                 const std::uint8_t type, const std::uint16_t section, const std::uint64_t value, const std::uint64_t size) {
    const std::size_t base = kSymTab + index * 24;
    Write<std::uint32_t>(image, base, name);
    Write<std::uint8_t>(image, base + 4, static_cast<std::uint8_t>((binding << 4) | type));
    Write<std::uint8_t>(image, base + 5, 0);
    Write<std::uint16_t>(image, base + 6, section);
    Write<std::uint64_t>(image, base + 8, value);
    Write<std::uint64_t>(image, base + 16, size);
}

void WriteExports(Bytes& image) {
    const std::string names("\0export_nid_c_a\0export_nid_c_b\0", 29);
    std::memcpy(image.data() + kStrTab, names.data(), names.size());
}

Bytes MakeImage(const Layout& layout) {
    Bytes image = MakeExecutable(kCode);
    Write<std::uint64_t>(image, kEntryPointOffset, 0);
    WriteProgramHeader(image, 0, 1, 5, kCodeOffset, 0, kCodeSize, 0x4000);
    WriteProgramHeader(image, 2, 1, 6, kCodeOffset + kDataVaddr, kDataVaddr, kDataSize, 8);
    if (layout.Sce) {
        WriteProgramHeader(image, 3, kPtSceDynlibData, 0, kCodeOffset + kDataVaddr, kDataVaddr, kDataSize, 8);
        require(Read<std::uint32_t>(image, 64 + 3 * 56) == std::uint32_t{0x61000000},
                "SCE program header type was truncated");
    }

    const auto tags = Tags(layout);
    for (std::size_t index = 0; index < tags.size(); ++index)
        WriteTag(image, index, tags[index].first, tags[index].second);

    WriteSymbol(image, 0, 0, 0, 0, 0, 0, 0);
    WriteSymbol(image, 1, 1, kStbGlobal, kSttObject, 1, kExportValue, kExportSize);
    WriteSymbol(image, 2, 16, kStbGlobal, kSttObject, 1, kExportValue + 8, kExportSize);
    WriteExports(image);

    if (layout.TableFits) {
        if (layout.BothHashTags) {
            Write<std::uint32_t>(image, kHash, 1);
            Write<std::uint32_t>(image, kHash + 4, 3);
            Write<std::uint32_t>(image, kHash + 8, 1);
            Write<std::uint32_t>(image, kHash + 12, 0);
            Write<std::uint32_t>(image, kHash + 16, 0);
            Write<std::uint32_t>(image, kHash + 20, 0);

            Write<std::uint32_t>(image, kGnuHash, 0);
            Write<std::uint32_t>(image, kGnuHash + 4, 1);
            Write<std::uint32_t>(image, kGnuHash + 8, 1);
            Write<std::uint32_t>(image, kGnuHash + 12, 6);
        } else if (layout.HashTag == kDtHash) {
            Write<std::uint32_t>(image, kHash, static_cast<std::uint32_t>(layout.BucketCount));
            Write<std::uint32_t>(image, kHash + 4, 3);
            for (std::size_t index = 0; index < layout.Buckets.size(); ++index)
                Write<std::uint32_t>(image, kHash + 8 + index * 4, layout.Buckets[index]);
            for (std::size_t index = 0; index < layout.Chains.size(); ++index)
                Write<std::uint32_t>(image, kHash + 8 + layout.Buckets.size() * 4 + index * 4, layout.Chains[index]);
        } else {
            Write<std::uint32_t>(image, kHash, static_cast<std::uint32_t>(layout.BucketCount));
            Write<std::uint32_t>(image, kHash + 4, static_cast<std::uint32_t>(layout.FirstSymbol));
            Write<std::uint32_t>(image, kHash + 8, static_cast<std::uint32_t>(layout.BloomCount));
            Write<std::uint32_t>(image, kHash + 12, 6);
            std::size_t cursor = kHash + 16 + static_cast<std::size_t>(layout.BloomCount) * 8;
            for (const auto bucket : layout.Buckets) {
                Write<std::uint32_t>(image, cursor, bucket);
                cursor += 4;
            }
            for (const auto chain : layout.Chains) {
                Write<std::uint32_t>(image, cursor, chain);
                cursor += 4;
            }
        }
    } else {
        Write<std::uint32_t>(image, kHash, static_cast<std::uint32_t>(layout.BucketCount));
        Write<std::uint32_t>(image, kHash + 4, static_cast<std::uint32_t>(layout.FirstSymbol));
        Write<std::uint32_t>(image, kHash + 8, static_cast<std::uint32_t>(layout.BloomCount));
        Write<std::uint32_t>(image, kHash + 12, 6);
    }

    return image;
}

struct RunResult {
    int ExitCode;
    std::string Output;
};

RunResult Run(const std::string& binary, const TempDirectory& logs, const TempDirectory& scratch, const Bytes& image) {
    const auto input = scratch.Path() / "input.elf";
    const auto output = scratch.Path() / "output.elf";
    std::filesystem::remove(output);
    WriteFile(input, image);
    const auto result = RunRelinker(binary, {"--skip-sce-module", "--to-intel", input.string(), output.string()},
                                    logs.Path() / "relinker.log");
    const bool produced = std::filesystem::exists(output);
    return RunResult{result.ExitCode, result.Output + (produced ? "\n[output written]" : "\n[no output]")};
}

void RequireAccepted(const std::string& binary, const TempDirectory& logs, const Bytes& image, const std::string& what) {
    const TempDirectory scratch;
    const auto run = Run(binary, logs, scratch, image);
    require(run.ExitCode == 0, "Relinker rejected " + what + ":\n" + run.Output);
}

void RequireRejected(const std::string& binary, const TempDirectory& logs, const Bytes& image, const std::string& what,
                     const std::string& expected) {
    const TempDirectory scratch;
    const auto run = Run(binary, logs, scratch, image);
    require(run.ExitCode != 0, "Relinker accepted " + what + " and wrote an output:\n" + run.Output);
    require(run.Output.find(expected) != std::string::npos,
            "Relinker did not report \"" + expected + "\" for " + what + ":\n" + run.Output);
}

}

int main(const int argc, char** argv) {
    try {
        require(argc == 2, "usage: hash_bound_symbol_table_tests <relinker>");
        const std::string binary = RelinkerArgument(argv);
        const TempDirectory logs;

        for (const bool sce : {false, true}) {
            const std::string suffix = sce ? " in a SCE executable" : "";
            Layout gnu;
            gnu.Sce = sce;
            RequireAccepted(binary, logs, MakeImage(gnu), "a GNU hash table that bounds the symbol table" + suffix);

            Layout sysv;
            sysv.Sce = sce;
            sysv.HashTag = kDtHash;
            RequireAccepted(binary, logs, MakeImage(sysv), "a SysV hash table that bounds the symbol table" + suffix);

            Layout both;
            both.Sce = sce;
            both.BothHashTags = true;
            RequireAccepted(binary, logs, MakeImage(both),
                            "both hash tags with DT_HASH preferred over DT_GNU_HASH" + suffix);

            const auto limit = [&](Layout layout, const std::string& what, const std::string& expected) {
                layout.Sce = sce;
                layout.TableFits = false;
                RequireRejected(binary, logs, MakeImage(layout), what + suffix, expected);
            };
            limit(Layout{false, kDtGnuHash, 0, 1, 1, {}, {1}}, "a GNU hash header with no buckets", "invalid GNU hash header");
            limit(Layout{false, kDtGnuHash, 4, 0, 1, {1, 0, 0, 0}, {1}}, "a GNU hash header that starts at the null symbol", "invalid GNU hash header");
            limit(Layout{false, kDtGnuHash, 4, 1, 3, {1, 0, 0, 0}, {1}}, "a GNU hash bloom filter that is not a power of two", "not a power of two");
            limit(Layout{false, kDtGnuHash, 0x40000000, 1, 1, {1, 0, 0, 0}, {1}}, "a GNU hash bucket count that overflows its table", "runs past the mapped, file-backed range");
            limit(Layout{false, kDtGnuHash, 4, 1, 0x20000000, {1, 0, 0, 0}, {1}}, "a GNU hash bloom count that overflows its table", "runs past the mapped, file-backed range");
            {
                Layout layout{false, kDtGnuHash, 4, 1, 1, {1, 0, 0, 0}, {0}};
                layout.Sce = sce;
                RequireRejected(binary, logs, MakeImage(layout), "a GNU hash chain that is never terminated" + suffix,
                                "not terminated inside the mapped, file-backed range");
            }
            limit(Layout{false, kDtHash, 0, 1, 1, {}, {1}}, "a SysV hash header with no buckets", "invalid SysV hash header");
            limit(Layout{false, kDtHash, 0x40000000, 1, 1, {}, {1}}, "a SysV hash bucket count that overflows its table", "runs past the mapped, file-backed range");
        }

        return 0;
    } catch (const std::exception& error) {
        std::cerr << "hash_bound_symbol_table_tests: " << error.what() << '\n';
        return 1;
    }
}
