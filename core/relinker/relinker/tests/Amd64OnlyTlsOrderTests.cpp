#include <codegen/IAmd64OnlyConverter.hpp>
#include <elfpatcher/windows/WindowsLoadImage.hpp>
#include <elfpatcher/windows/WindowsTlsBuilder.hpp>
#include <elfpatcher/windows/WindowsTrampolineBuilder.hpp>
#include <io/BufferUtils.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr std::size_t FileAt = 0x1000;
constexpr std::size_t CodeAt = 0x4000;
constexpr std::size_t CodeSize = 0x200;
constexpr std::size_t First = 0x20;
constexpr std::size_t TargetOffset = 6;

const Bytes FsLoad{0x64, 0x48, 0x8b, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00};
const Bytes ShortFsLoad{0x64, 0x48, 0x8b, 0x00};
const Bytes AddRax{0x48, 0x83, 0xc0, 0x01};
const Bytes Clzero{0x0f, 0x01, 0xfc};
const Bytes ExtrqRegister{0x66, 0x0f, 0x79, 0xc1};

void require(const bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

void append(Bytes& bytes, const Bytes& more) {
    bytes.insert(bytes.end(), more.begin(), more.end());
}

Bytes functionWithShortTarget(const Bytes& instruction) {
    Bytes code{0x85, 0xff, 0x74, 0x02, 0x31, 0xc0};
    append(code, instruction);
    append(code, FsLoad);
    for (int index = 0; index < 4; ++index) append(code, AddRax);
    code.push_back(0xc3);
    return code;
}

Bytes functionWithShortAccess(const Bytes& instruction) {
    Bytes code{0x85, 0xff, 0x74, static_cast<std::uint8_t>(ShortFsLoad.size() + instruction.size())};
    append(code, ShortFsLoad);
    append(code, instruction);
    for (int index = 0; index < 4; ++index) append(code, AddRax);
    code.push_back(0xc3);
    return code;
}

Bytes elf(const Bytes& function, const bool withUnwind) {
    Bytes bytes(0x3000);
    const Bytes ident{0x7f, 'E', 'L', 'F', 2, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 62, 0, 1};
    std::copy(ident.begin(), ident.end(), bytes.begin());
    Io::WriteU64(bytes, 24, CodeAt);
    std::fill_n(bytes.begin() + FileAt, CodeSize, std::uint8_t{0x90});
    bytes[FileAt] = 0xe8;
    Io::WriteU32(bytes, FileAt + 1, static_cast<std::uint32_t>(First - 5));
    bytes[FileAt + 5] = 0xc3;
    std::copy(function.begin(), function.end(), bytes.begin() + FileAt + First);
    if (withUnwind) {
        const Bytes cie{9, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0x78, 16};
        std::copy(cie.begin(), cie.end(), bytes.begin() + 0x2400);
        bytes[0x2800] = 1;
        bytes[0x2802] = 3;
        Io::WriteU64(bytes, 0x2804, 0x2400);
        Io::WriteU32(bytes, 0x280c, 1);
        const std::size_t fde = 0x2440;
        Io::WriteU32(bytes, fde, 20);
        Io::WriteU32(bytes, fde + 4, static_cast<std::uint32_t>(fde + 4 - 0x2400));
        Io::WriteU64(bytes, fde + 8, CodeAt + First);
        Io::WriteU64(bytes, fde + 16, function.size());
        Io::WriteU64(bytes, 0x2810, CodeAt + First);
        Io::WriteU64(bytes, 0x2818, fde);
    }
    return bytes;
}

struct Converted {
    Bytes Code;
    std::uint32_t CodeRva = 0;
    std::uint32_t GtCodeRva = 0;
    std::size_t GtCodeSize = 0;
    Bytes GtCode;
};

Converted convert(const Bytes& function, const bool withUnwind, const bool toIntel) {
    auto bytes = elf(function, withUnwind);
    std::vector<Domain::ProgramHeader> headers{
        {1, 5, FileAt, CodeAt, CodeAt, CodeSize, CodeSize, 0x1000},
        {1, 4, 0x2000, 0x2000, 0x2000, 0x1000, 0x1000, 0x1000},
        {7, 4, 0x2c00, 0x2c00, 0x2c00, 0x10, 0x10, 0x10},
    };
    if (withUnwind) headers.push_back({0x6474e550, 4, 0x2800, 0x2800, 0x2800, 32, 32, 4});
    std::vector<Codegen::TrampolineSite> sites;
    if (toIntel) {
        auto lowered = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Intel, {}, true)->Convert(std::move(bytes), headers);
        bytes = std::move(lowered.Bytes);
        sites = std::move(lowered.Trampolines);
    }
    Elfpatcher::Windows::WindowsLoadImage image(bytes, headers);
    auto sections = Elfpatcher::Windows::WindowsLoadImage(image).TakeSections();
    auto nextRva = image.GetEndRva();
    std::vector<std::uint32_t> relocations;
    Elfpatcher::Windows::WindowsTrampolineBuilder().Build(sites, image, sections, nextRva);
    (void)Elfpatcher::Windows::WindowsTlsBuilder().Build(bytes, headers, image, sections, relocations, nextRva);

    Converted result;
    result.CodeRva = image.GetRva(CodeAt, CodeSize);
    const auto codeSection = std::find_if(sections.begin(), sections.end(), [&](const auto& candidate) {
        return result.CodeRva >= candidate.Rva && result.CodeRva - candidate.Rva < candidate.Data.size();
    });
    require(codeSection != sections.end(), "the converted image lost its code segment");
    const auto begin = codeSection->Data.begin() + static_cast<std::ptrdiff_t>(result.CodeRva - codeSection->Rva);
    result.Code.assign(begin, begin + static_cast<std::ptrdiff_t>(CodeSize));
    const auto gtcode = std::find_if(sections.begin(), sections.end(), [](const auto& candidate) { return candidate.Name == ".gtcode"; });
    if (gtcode != sections.end()) {
        result.GtCodeRva = gtcode->Rva;
        result.GtCodeSize = gtcode->Data.size();
        result.GtCode = gtcode->Data;
    }
    return result;
}

void verifyCase(const std::string& label, const Bytes& instruction, const bool withUnwind) {
    const auto function = functionWithShortTarget(instruction);
    const auto plain = convert(function, withUnwind, false);
    const auto intel = convert(function, withUnwind, true);
    const auto siteAt = First + TargetOffset;
    const auto accessAt = siteAt + instruction.size();
    const auto islandAt = accessAt + FsLoad.size() + 2 * AddRax.size();

    require(intel.Code[siteAt] == 0xeb, label + ": the short instruction was not replaced by a short jump");
    const auto jumpTarget = static_cast<std::size_t>(static_cast<std::int64_t>(siteAt) + 2 + static_cast<std::int8_t>(intel.Code[siteAt + 1]));
    require(jumpTarget == islandAt && intel.Code[islandAt] == 0xe9, label + ": the short jump does not target the island stub");
    for (std::size_t pad = 2; pad < instruction.size(); ++pad)
        require(intel.Code[siteAt + pad] == 0xcc, label + ": the short jump tail is not trap padding");

    const Bytes accessBytes(intel.Code.begin() + static_cast<std::ptrdiff_t>(accessAt), intel.Code.begin() + static_cast<std::ptrdiff_t>(accessAt + FsLoad.size()));
    const Bytes plainAccessBytes(plain.Code.begin() + static_cast<std::ptrdiff_t>(accessAt), plain.Code.begin() + static_cast<std::ptrdiff_t>(accessAt + FsLoad.size()));
    require(plainAccessBytes[0] == 0xe9 && plain.GtCodeSize != 0, label + ": without --to-intel the fs: access was not rewritten");
    require(accessBytes != FsLoad && accessBytes[0] == 0xe9 && intel.GtCodeSize != 0, label + ": the fs: access behind the short instruction was not rewritten");
    for (std::size_t pad = 5; pad < FsLoad.size(); ++pad)
        require(accessBytes[pad] == 0x90, label + ": the rewritten fs: access tail is not NOP-padded");
    const auto stubOffset = [&](const Converted& converted) {
        const auto disp = static_cast<std::int32_t>(Io::ReadU32(converted.Code, accessAt + 1));
        return static_cast<std::int64_t>(converted.CodeRva + accessAt + 5) + disp - static_cast<std::int64_t>(converted.GtCodeRva);
    };
    require(stubOffset(intel) >= 0 && stubOffset(intel) < static_cast<std::int64_t>(intel.GtCodeSize),
            label + ": the rewritten fs: access does not jump into .gtcode");
    require(stubOffset(intel) == stubOffset(plain), label + ": the rewritten fs: access jumps to another stub than without --to-intel");
}

void verifyShortAccess(const std::string& label, const Bytes& instruction, const bool withUnwind) {
    const auto intel = convert(functionWithShortAccess(instruction), withUnwind, true);
    const auto accessAt = First + 4;
    const auto islandAt = accessAt + ShortFsLoad.size() + instruction.size() + 2 * AddRax.size();
    require(intel.Code[accessAt] == 0xe9 && intel.GtCodeSize != 0, label + ": the short fs: access in front of it was not rewritten");
    require(intel.Code[islandAt] == 0xe9, label + ": it got no island behind a short fs: access");
    const auto stubAt = static_cast<std::int64_t>(intel.CodeRva + accessAt + 5) + static_cast<std::int32_t>(Io::ReadU32(intel.Code, accessAt + 1)) - static_cast<std::int64_t>(intel.GtCodeRva);
    require(stubAt >= 0 && stubAt < static_cast<std::int64_t>(intel.GtCodeSize), label + ": the short fs: access does not jump into .gtcode");
    bool reachesIsland = false;
    for (auto at = static_cast<std::size_t>(stubAt); at + 5 <= intel.GtCode.size(); ++at)
        reachesIsland |= intel.GtCode[at] == 0xe9 && static_cast<std::int64_t>(intel.GtCodeRva + at + 5) + static_cast<std::int32_t>(Io::ReadU32(intel.GtCode, at + 1)) == static_cast<std::int64_t>(intel.CodeRva + islandAt);
    require(reachesIsland, label + ": the stub of the short fs: access does not lead to the island");
}

void movesShortJumpBehindShortFsAccessWithoutUnwind() {
    verifyShortAccess("3-byte CLZERO without unwind data", Clzero, false);
    verifyShortAccess("4-byte EXTRQ without unwind data", ExtrqRegister, false);
}

void movesShortJumpBehindShortFsAccessWithUnwind() {
    verifyShortAccess("3-byte CLZERO with unwind data", Clzero, true);
    verifyShortAccess("4-byte EXTRQ with unwind data", ExtrqRegister, true);
}

void rewritesFsAccessBehindThreeByteIslandWithoutUnwind() {
    verifyCase("3-byte CLZERO without unwind data", Clzero, false);
}

void rewritesFsAccessBehindFourByteIslandWithoutUnwind() {
    verifyCase("4-byte EXTRQ without unwind data", ExtrqRegister, false);
}

void rewritesFsAccessBehindThreeByteIslandWithUnwindControl() {
    verifyCase("3-byte CLZERO with unwind data", Clzero, true);
}

void rewritesFsAccessBehindFourByteIslandWithUnwindControl() {
    verifyCase("4-byte EXTRQ with unwind data", ExtrqRegister, true);
}

}

int main() {
    int failed = 0;
    const std::pair<const char*, void (*)()> tests[]{
        {"movesShortJumpBehindShortFsAccessWithoutUnwind", movesShortJumpBehindShortFsAccessWithoutUnwind},
        {"movesShortJumpBehindShortFsAccessWithUnwind", movesShortJumpBehindShortFsAccessWithUnwind},
        {"rewritesFsAccessBehindThreeByteIslandWithoutUnwind", rewritesFsAccessBehindThreeByteIslandWithoutUnwind},
        {"rewritesFsAccessBehindFourByteIslandWithoutUnwind", rewritesFsAccessBehindFourByteIslandWithoutUnwind},
        {"rewritesFsAccessBehindThreeByteIslandWithUnwindControl", rewritesFsAccessBehindThreeByteIslandWithUnwindControl},
        {"rewritesFsAccessBehindFourByteIslandWithUnwindControl", rewritesFsAccessBehindFourByteIslandWithUnwindControl},
    };
    for (const auto& [name, test] : tests) {
        try {
            test();
        } catch (const std::exception& error) {
            ++failed;
            std::cerr << name << ": " << error.what() << '\n';
        }
    }
    std::cout << std::size(tests) - static_cast<std::size_t>(failed) << " of " << std::size(tests) << " AMD-only TLS order tests passed\n";
    return failed == 0 ? 0 : 1;
}
