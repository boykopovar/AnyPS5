#include "ElfFixture.hpp"
#include "RelinkerProcess.hpp"
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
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
constexpr std::uint64_t kSlotVaddr = kDataVaddr + 0x40;

constexpr std::size_t kStrTab = kCodeOffset + kDataVaddr;
constexpr std::size_t kSymTab = kStrTab + 0x100;
constexpr std::size_t kRela = kSymTab + 0x80;

constexpr std::int64_t kDtNull = 0;
constexpr std::int64_t kDtStrTab = 5;
constexpr std::int64_t kDtSymTab = 6;
constexpr std::int64_t kDtRela = 7;
constexpr std::int64_t kDtRelaSz = 8;
constexpr std::int64_t kDtRelaEnt = 9;
constexpr std::int64_t kDtStrSz = 10;
constexpr std::int64_t kDtSymEnt = 11;

constexpr std::uint16_t kShnUndef = 0;
constexpr std::uint16_t kShnAbs = 0xFFF1;
constexpr std::uint16_t kShnText = 1;
constexpr std::uint8_t kStbLocal = 0;
constexpr std::uint8_t kStbGlobal = 1;
constexpr std::uint8_t kSttObject = 1;

constexpr std::uint32_t kRela64 = 1;
constexpr std::uint32_t kPc32 = 2;
constexpr std::uint32_t kGlobDat = 6;
constexpr std::uint32_t kRela32 = 10;

struct Layout {
    std::uint32_t Type = kPc32;
    std::uint16_t Section = kShnText;
    std::uint8_t Binding = kStbLocal;
    std::int64_t Addend = 0;
    std::uint64_t SymbolValue = 0x1008;
    std::uint64_t Slot = kSlotVaddr;
    bool SecondRelocation = false;
};

std::vector<std::pair<std::int64_t, std::uint64_t>> Tags(const std::size_t relocationBytes) {
    return {
        {kDtStrTab, kStrTab - kCodeOffset}, {kDtStrSz, 0x40}, {kDtSymTab, kSymTab - kCodeOffset}, {kDtSymEnt, 24},
        {kDtRela, kRela - kCodeOffset}, {kDtRelaSz, relocationBytes}, {kDtRelaEnt, 24}, {kDtNull, 0},
    };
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

void WriteRelocation(Bytes& image, const std::size_t index, const std::uint64_t slot, const std::uint32_t type,
                     const std::int64_t addend) {
    const std::size_t base = kRela + index * 24;
    Write<std::uint64_t>(image, base, slot);
    Write<std::uint64_t>(image, base + 8, (1ull << 32) | type);
    Write<std::int64_t>(image, base + 16, addend);
}

Bytes MakeImage(const Layout& layout) {
    Bytes image = MakeExecutable(kCode);
    Write<std::uint64_t>(image, kEntryPointOffset, 0);
    WriteProgramHeader(image, 0, 1, 5, kCodeOffset, 0, kCodeSize, 0x4000);
    WriteProgramHeader(image, 2, 1, 6, kCodeOffset + kDataVaddr, kDataVaddr, kDataSize, 8);

    const auto tags = Tags(layout.SecondRelocation ? 48 : 24);
    for (std::size_t index = 0; index < tags.size(); ++index)
        WriteTag(image, index, tags[index].first, tags[index].second);

    const std::string names(std::string("\0defined_symbol\0", 16));
    std::memcpy(image.data() + kStrTab, names.data(), names.size());

    WriteSymbol(image, 0, 0, 0, 0, kShnUndef, 0, 0);
    WriteSymbol(image, 1, 1, layout.Binding, kSttObject, layout.Section, layout.SymbolValue, 8);

    WriteRelocation(image, 0, layout.Slot, layout.Type, layout.Addend);
    if (layout.SecondRelocation)
        WriteRelocation(image, 1, layout.Slot, layout.Type, layout.Addend);
    return image;
}

struct RunResult {
    int ExitCode;
    std::string Output;
    std::filesystem::path OutputPath;
};

RunResult Run(const std::string& binary, const TempDirectory& logs, const TempDirectory& scratch, const Bytes& image) {
    const auto input = scratch.Path() / "input.elf";
    const auto output = scratch.Path() / "output.elf";
    std::filesystem::remove(output);
    WriteFile(input, image);
    const auto result = RunRelinker(binary, {"--skip-sce-module", "--to-intel", input.string(), output.string()},
                                    logs.Path() / "relinker.log");
    return RunResult{result.ExitCode, result.Output, output};
}

std::uint32_t ReadWord(const std::filesystem::path& path, const std::uint64_t fileOffset) {
    std::ifstream stream(path, std::ios::binary);
    require(stream.good(), "Cannot open the relinker output for reading");
    const std::vector<char> bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    require(bytes.size() >= 64, "Relinker output is too small to hold an ELF header");
    std::uint64_t phoff = 0;
    std::uint16_t phentsize = 0;
    std::uint16_t phnum = 0;
    std::memcpy(&phoff, bytes.data() + 32, sizeof(phoff));
    std::memcpy(&phentsize, bytes.data() + 54, sizeof(phentsize));
    std::memcpy(&phnum, bytes.data() + 56, sizeof(phnum));
    for (std::uint16_t index = 0; index < phnum; ++index) {
        const auto base = static_cast<std::size_t>(phoff) + static_cast<std::size_t>(index) * phentsize;
        require(base + 56 <= bytes.size(), "Relinker output has a truncated program header table");
        std::uint32_t type = 0;
        std::uint64_t offset = 0;
        std::uint64_t size = 0;
        std::memcpy(&type, bytes.data() + base, sizeof(type));
        std::memcpy(&offset, bytes.data() + base + 8, sizeof(offset));
        std::memcpy(&size, bytes.data() + base + 32, sizeof(size));
        if (type != 1 || fileOffset < offset || fileOffset - offset >= size) continue;
        require(fileOffset + 4 <= bytes.size(), "Relinker output is truncated at the relocation target");
        std::uint32_t word = 0;
        std::memcpy(&word, bytes.data() + fileOffset, sizeof(word));
        return word;
    }
    throw std::runtime_error("Relinker output does not file-map the relocation target");
}

void RequireAccepted(const std::string& binary, const TempDirectory& logs, const Bytes& image, const std::string& what,
                     const std::int64_t expectedWord) {
    const TempDirectory scratch;
    const auto run = Run(binary, logs, scratch, image);
    require(run.ExitCode == 0, "Relinker rejected " + what + ":\n" + run.Output);
    const auto actual = static_cast<std::int32_t>(ReadWord(run.OutputPath, kCodeOffset + kSlotVaddr));
    require(actual == static_cast<std::int32_t>(expectedWord),
            "Relinker resolved " + what + " to " + std::to_string(actual) + " instead of " + std::to_string(expectedWord));
}

void RequireRejected(const std::string& binary, const TempDirectory& logs, const Bytes& image, const std::string& what,
                     const std::string& expected) {
    const TempDirectory scratch;
    const auto run = Run(binary, logs, scratch, image);
    require(run.ExitCode != 0, "Relinker accepted " + what + ":\n" + run.Output);
    require(!std::filesystem::exists(run.OutputPath), "Relinker wrote an output for rejected input " + what + ":\n" + run.Output);
    require(run.Output.find(expected) != std::string::npos,
            "Relinker did not report \"" + expected + "\" for " + what + ":\n" + run.Output);
}

}

int main(const int argc, char** argv) {
    try {
        require(argc == 2, "usage: local_relocation_tests <relinker>");
        const std::string binary = RelinkerArgument(argv);
        const TempDirectory logs;

        {
            Layout layout;
            layout.Type = kPc32;
            RequireAccepted(binary, logs, MakeImage(layout), "an R_X86_64_PC32 relocation against a defined local symbol",
                            0x1008 - static_cast<std::int64_t>(kSlotVaddr));
        }

        {
            Layout layout;
            layout.Type = kPc32;
            layout.Addend = 8;
            RequireAccepted(binary, logs, MakeImage(layout), "an R_X86_64_PC32 relocation with a positive addend",
                            0x1008 - static_cast<std::int64_t>(kSlotVaddr) + 8);
        }

        {
            Layout layout;
            layout.Type = kPc32;
            layout.Addend = -4;
            RequireAccepted(binary, logs, MakeImage(layout), "an R_X86_64_PC32 relocation with a negative addend",
                            0x1008 - static_cast<std::int64_t>(kSlotVaddr) - 4);
        }

        {
            Layout layout;
            layout.Type = kPc32;
            layout.SymbolValue = kSlotVaddr;
            RequireAccepted(binary, logs, MakeImage(layout), "an R_X86_64_PC32 relocation against the slot itself", 0);
        }

        {
            Layout layout;
            layout.Type = kPc32;
            layout.Section = kShnAbs;
            RequireRejected(binary, logs, MakeImage(layout), "an R_X86_64_PC32 relocation against an SHN_ABS symbol",
                            "R_X86_64_PC32 against an absolute defined local, hidden or internal symbol");
        }

        {
            Layout layout;
            layout.Type = kPc32;
            layout.SymbolValue = 0x5000;
            RequireRejected(binary, logs, MakeImage(layout), "an R_X86_64_PC32 relocation against an unmapped symbol",
                            "Defined local, hidden or internal symbol is not inside a matching PT_LOAD segment");
        }

        {
            Layout layout;
            layout.Type = kPc32;
            layout.SymbolValue = kSlotVaddr + 0x80000001ull;
            RequireRejected(binary, logs, MakeImage(layout), "an R_X86_64_PC32 relocation outside the signed 32-bit range",
                            "exceeds the signed 32-bit range");
        }

        {
            Layout layout;
            layout.Type = kPc32;
            layout.Slot = 0xFFFFFFFCull;
            RequireRejected(binary, logs, MakeImage(layout), "an R_X86_64_PC32 relocation whose slot is not file-backed",
                            "writable file-backed PT_LOAD segment");
        }

        {
            Layout layout;
            layout.Type = kRela32;
            RequireRejected(binary, logs, MakeImage(layout), "an R_X86_64_32 relocation against a defined local symbol",
                            "R_X86_64_32 against a defined local, hidden or internal symbol: S + A is a 32-bit absolute address");
        }

        {
            Layout layout;
            layout.Type = kRela32;
            layout.Section = kShnAbs;
            RequireRejected(binary, logs, MakeImage(layout), "an R_X86_64_32 relocation against an SHN_ABS symbol",
                            "R_X86_64_32 against a defined local, hidden or internal symbol");
        }

        {
            Layout layout;
            layout.Type = kPc32;
            layout.SecondRelocation = true;
            RequireRejected(binary, logs, MakeImage(layout), "two R_X86_64_PC32 relocations for the same slot",
                            "Overlapping relocation target for a 32-bit local relocation");
        }

        return 0;
    } catch (const std::exception& error) {
        std::cerr << "local_relocation_tests: " << error.what() << '\n';
        return 1;
    }
}
