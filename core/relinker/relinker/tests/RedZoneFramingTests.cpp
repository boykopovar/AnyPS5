#include <elfpatcher/windows/WindowsLoadImage.hpp>
#include <elfpatcher/windows/WindowsTlsBuilder.hpp>
#include <elfpatcher/windows/WindowsTrampolineBuilder.hpp>
#include <io/BufferUtils.hpp>
#include <relinker/pipeline/RedZoneFraming.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr std::size_t FileAt = 0x1000;
constexpr std::size_t CodeAt = 0x4000;
constexpr std::size_t CodeSize = 0x400;
constexpr std::size_t First = 0x40;
constexpr std::size_t AliasAt = 0x11000;

void require(const bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

void append(Bytes& bytes, const Bytes& more) {
    bytes.insert(bytes.end(), more.begin(), more.end());
}

struct Program {
    Bytes Code;
    std::vector<std::pair<std::size_t, std::size_t>> Functions;
    std::optional<std::uint32_t> Alias = std::nullopt;
};

struct Converted {
    Bytes Code;
    Bytes Alias;
    std::vector<bool> Written;
    std::vector<Codegen::TrampolineSite> Sites;
    Relinker::RedZoneCoverage Coverage;
};

Bytes elf(const Program& program) {
    Bytes bytes(0x3000);
    const Bytes ident{0x7f, 'E', 'L', 'F', 2, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 62, 0, 1};
    std::copy(ident.begin(), ident.end(), bytes.begin());
    Io::WriteU64(bytes, 24, CodeAt);
    std::fill_n(bytes.begin() + FileAt, CodeSize, std::uint8_t{0xcc});
    std::size_t caller = FileAt;
    for (const auto& function : program.Functions) {
        bytes[caller] = 0xe8;
        Io::WriteU32(bytes, caller + 1, static_cast<std::uint32_t>(FileAt + First + function.first - caller - 5));
        caller += 5;
    }
    bytes[caller] = 0xc3;
    std::copy(program.Code.begin(), program.Code.end(), bytes.begin() + FileAt + First);
    const Bytes cie{9, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0x78, 16};
    std::copy(cie.begin(), cie.end(), bytes.begin() + 0x2400);
    bytes[0x2800] = 1;
    bytes[0x2802] = 3;
    Io::WriteU64(bytes, 0x2804, 0x2400);
    Io::WriteU32(bytes, 0x280c, static_cast<std::uint32_t>(program.Functions.size()));
    for (std::size_t index = 0; index < program.Functions.size(); ++index) {
        const auto [begin, end] = program.Functions[index];
        const auto fde = 0x2440 + 0x20 * index;
        Io::WriteU32(bytes, fde, 20);
        Io::WriteU32(bytes, fde + 4, static_cast<std::uint32_t>(fde + 4 - 0x2400));
        Io::WriteU64(bytes, fde + 8, CodeAt + First + begin);
        Io::WriteU64(bytes, fde + 16, end - begin);
        Io::WriteU64(bytes, 0x2810 + 16 * index, CodeAt + First + begin);
        Io::WriteU64(bytes, 0x2818 + 16 * index, fde);
    }
    return bytes;
}

Converted convert(const Program& program, const bool frame) {
    const auto source = elf(program);
    auto bytes = source;
    const auto unwind = 16 + 16 * program.Functions.size();
    std::vector<Domain::ProgramHeader> headers{
        {1, 5, FileAt, CodeAt, CodeAt, CodeSize, CodeSize, 0x1000},
        {1, 4, 0x2000, 0x2000, 0x2000, 0x1000, 0x1000, 0x1000},
        {7, 4, 0x2c00, 0x2c00, 0x2c00, 0x10, 0x10, 0x10},
        {0x6474e550, 4, 0x2800, 0x2800, 0x2800, unwind, unwind, 4},
    };
    if (program.Alias) headers.push_back({1, *program.Alias, FileAt, AliasAt, AliasAt, CodeSize, CodeSize, 0x1000});
    Converted result;
    if (frame) Relinker::FrameImageRedZone(bytes, headers, {}, result.Sites, result.Coverage, [](std::string_view) {}, "test", true);
    for (std::size_t at = FileAt; at < FileAt + CodeSize; ++at) result.Written.push_back(bytes[at] != source[at]);
    for (const auto& site : result.Sites) std::fill_n(result.Written.begin() + static_cast<std::ptrdiff_t>(site.Address - CodeAt), site.Length, true);
    Elfpatcher::Windows::WindowsLoadImage image(bytes, headers);
    auto sections = Elfpatcher::Windows::WindowsLoadImage(image).TakeSections();
    auto nextRva = image.GetEndRva();
    std::vector<std::uint32_t> relocations;
    Elfpatcher::Windows::WindowsTrampolineBuilder().Build(result.Sites, image, sections, nextRva);
    (void)Elfpatcher::Windows::WindowsTlsBuilder().Build(bytes, headers, image, sections, relocations, nextRva);
    const auto tlsCode = std::find_if(sections.begin(), sections.end(), [](const auto& section) { return section.Name == ".gtcode"; });
    const auto mapped = [&](const std::uint64_t address) {
        const auto rva = image.GetRva(address, CodeSize);
        const auto section = std::find_if(sections.begin(), sections.end(), [&](const auto& candidate) { return rva >= candidate.Rva && rva - candidate.Rva < candidate.Data.size(); });
        require(section != sections.end(), "the converted image lost a segment");
        const auto begin = section->Data.begin() + (rva - section->Rva);
        Bytes code(begin, begin + CodeSize);
        for (std::size_t at = 0; tlsCode != sections.end() && at + 5 <= code.size(); ++at) {
            const auto stubOffset = static_cast<std::int64_t>(rva + at + 5) + static_cast<std::int32_t>(Io::ReadU32(code, at + 1)) - static_cast<std::int64_t>(tlsCode->Rva);
            if (code[at] != 0xe9 || stubOffset < 0 || stubOffset >= static_cast<std::int64_t>(tlsCode->Data.size())) continue;
            Io::WriteU32(code, at + 1, static_cast<std::uint32_t>(stubOffset));
            at += 4;
        }
        return code;
    };
    result.Code = mapped(CodeAt);
    if (program.Alias) result.Alias = mapped(AliasAt);
    return result;
}

Converted requireOnlySitesChange(const Program& program, const std::string& what) {
    const auto plain = convert(program, false);
    auto framed = convert(program, true);
    for (std::size_t at = 0; at < CodeSize; ++at)
        require(framed.Written[at] || framed.Code[at] == plain.Code[at], what + ": framing changed a byte that it does not write, at " + std::to_string(at));
    if (program.Alias) {
        const auto source = elf(program);
        require(std::equal(framed.Alias.begin(), framed.Alias.end(), source.begin() + FileAt), what + ": framing changed the bytes of another segment that maps the same file range");
    }
    return framed;
}

void requireGuarded(const Converted& framed, const std::size_t store, const std::string& what) {
    require(framed.Coverage.Leaves != 0 && framed.Coverage.Unframed == 0, what + ": a store was not guarded");
    const auto at = First + store;
    require(framed.Code[at] == 0xeb, what + ": the short store was not replaced by a short jump");
    const auto island = static_cast<std::size_t>(static_cast<std::int64_t>(at) + 2 + static_cast<std::int8_t>(framed.Code[at + 1]));
    require(framed.Code[island] == 0xe9 && std::any_of(framed.Sites.begin(), framed.Sites.end(), [&](const auto& site) { return site.Address == CodeAt + island; }), what + ": the short jump does not lead to an island");
}

Bytes withCases(Bytes code, const std::size_t leaEnd, const std::initializer_list<std::size_t> cases) {
    const auto table = code.size();
    Io::WriteU32(code, leaEnd - 4, static_cast<std::uint32_t>(table - leaEnd));
    for (const auto entry : cases) {
        code.resize(code.size() + 4);
        Io::WriteU32(code, code.size() - 4, static_cast<std::uint32_t>(entry - table));
    }
    return code;
}

Bytes switchWithShortStore(const std::uint8_t last, const Bytes& behind = {}) {
    Bytes code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x48, 0xbf, 0, 0, 0, 0, 0, 0, 0, 0,
        0x89, 0xd0, 0x83, 0xe0, 0x01, 0x83, 0xf8, 0x01, 0x77, 0x18,
        0x48, 0x8d, 0x0d, 0, 0, 0, 0, 0x48, 0x63, 0x04, 0x81, 0x48, 0x01, 0xc8, 0xff, 0xe0,
        0x89, 0x77, last, 0xeb, 0x03, 0x89, 0x57, last,
    };
    append(code, behind);
    append(code, {0x48, 0x8b, 0x44, 0x24, 0xe0, 0x8b, 0x0f, 0x48, 0x01, 0xc8, 0xc3});
    return code;
}

const Bytes LongNop{0x66, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00};

Program leafWithTable(Bytes code, const std::size_t leaEnd, const std::initializer_list<std::size_t> cases) {
    const auto end = code.size();
    return {withCases(std::move(code), leaEnd, cases), {{0, end}}};
}

void readsNoPrefixInTheRestOfAShortStore() {
    for (const auto last : {std::uint8_t{0x64}, std::uint8_t{0x65}}) {
        const auto what = last == 0x64 ? "a store that ends in 0x64" : "a store that ends in 0x65";
        requireGuarded(requireOnlySitesChange(leafWithTable(switchWithShortStore(last), 32, {41, 46}), what), 46, what);
    }
}

Program switchBeforeAMovedBlock(const Bytes& first) {
    const Bytes load{0x48, 0xb9, 0, 0, 0, 0, 0, 0, 0, 0};
    Bytes code;
    for (int index = 0; index < 13; ++index) append(code, load);
    auto block = first;
    for (int index = 0; index < 13; ++index) append(block, load);
    append(code, switchWithShortStore(0x08, block));
    return leafWithTable(std::move(code), 162, {171, 176});
}

void readsNoInstructionFromTheMiddleOfAnIsland() {
    const std::string what = "a block moved for an island";
    requireGuarded(requireOnlySitesChange(switchBeforeAMovedBlock({0x48, 0x8d, 0x49, 0x01, 0x66, 0x0f, 0x78, 0xc1, 0x08, 0x08}), what), 176, what);
}

void leavesOtherMappingsOfTheSameBytes() {
    for (const auto flags : {4u, 5u}) {
        auto program = leafWithTable(switchWithShortStore(0x08), 32, {41, 46});
        program.Alias = flags;
        const auto what = flags == 4 ? "a read-only alias" : "an executable alias";
        requireGuarded(requireOnlySitesChange(program, what), 46, what);
    }
}

void leavesABranchTargetThatReachesIntoACutNop() {
    Bytes code{0x84, 0xc0, 0x74, 0x04, 0xeb, 0x0b, 0xc2, 0x00, 0xeb, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00};
    for (int index = 0; index < 6; ++index) append(code, {0x48, 0xb9, 0, 0, 0, 0, 0, 0, 0, 0});
    code[25] = 0xc3;
    append(code, LongNop);
    append(code, {0x0f, 0x1f, 0x44, 0x00, 0x00});
    const auto shift = code.size();
    append(code, switchWithShortStore(0x08));
    const std::string what = "a branch target whose instruction reaches into a cut nop";
    const auto framed = requireOnlySitesChange(leafWithTable(std::move(code), shift + 32, {shift + 41, shift + 46}), what);
    requireGuarded(framed, shift + 46, what);
    require(framed.Written[First + 11] && !framed.Written[First + 8] && !framed.Written[First + 9], what + ": the island does not lie behind its operand");
}

void leavesAFunctionInsideACutInstruction() {
    auto program = switchBeforeAMovedBlock({0x48, 0x89, 0xf1});
    constexpr std::size_t Inside = 179 + 11;
    program.Code[Inside] = 0xc3;
    program.Functions.push_back({Inside, Inside + 1});
    const std::string what = "a function that starts in an instruction cut by an island";
    const auto framed = requireOnlySitesChange(program, what);
    requireGuarded(framed, 176, what);
    require(framed.Written[First + 179 + 9] && !framed.Written[First + Inside], what + ": the island does not lie in front of it");
}

void keepsSegmentAccessesBesideGuardedStores() {
    for (const auto& access : {Bytes{0x64, 0x48, 0x8b, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00}, Bytes{0x64, 0x48, 0x8b, 0x01}, Bytes{0x65, 0x48, 0x8b, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00}, Bytes{0x65, 0x48, 0x8b, 0x01}}) {
        const auto what = std::string(access[0] == 0x64 ? "an fs" : "a gs") + " access of " + std::to_string(access.size()) + " bytes behind a guarded store";
        const auto program = leafWithTable(switchWithShortStore(0x08, access), 32, {41, 46});
        const auto framed = requireOnlySitesChange(program, what);
        requireGuarded(framed, 46, what);
        require(framed.Code[First + 49] == (access[0] == 0x64 ? 0xe9 : 0x0f), what + ": the access was not rewritten");
        require(std::none_of(framed.Written.begin() + First + 49, framed.Written.begin() + First + 49 + static_cast<std::ptrdiff_t>(access.size()), [](const bool written) { return written; }), what + ": a guard took the access");

        Bytes leaf{0x48, 0x89, 0x7c, 0x24, 0xf8};
        append(leaf, access);
        append(leaf, {0x48, 0x8b, 0x4c, 0x24, 0xf8, 0x48, 0x01, 0xc8, 0xc3});
        const auto end = leaf.size();
        (void)requireOnlySitesChange({leaf, {{0, end}}}, what + " in a leaf without a switch");
    }
}

void movesOperandsOfAFramedLeaf() {
    const Bytes leaf{0x48, 0x83, 0xec, 0x18, 0x48, 0x89, 0x7c, 0x24, 0xf0, 0x48, 0x8b, 0x44, 0x24, 0xf0, 0x48, 0x8b, 0x4c, 0x24, 0xf0, 0x48, 0x01, 0xc8, 0x48, 0x83, 0xc4, 0x18, 0xc3};
    const std::string what = "a framed leaf";
    const auto framed = requireOnlySitesChange({leaf, {{0, leaf.size()}}, 4u}, what);
    require(framed.Coverage.Leaves == 1 && framed.Coverage.Unframed == 0, what + ": it was not framed");
    require(framed.Code[First + 13] != 0xf0 && framed.Code[First + 12] == 0x24, what + ": its load below rsp was not moved in place");
}

void keepsIslandsAndGuardsApartInOneRunOfNops() {
    for (std::size_t nops = 5; nops <= 18; ++nops) {
        auto code = switchWithShortStore(0x08);
        append(code, Bytes(nops, 0x90));
        append(code, {0x89, 0x17, 0xc3});
        const auto what = "an island and a guard in " + std::to_string(nops) + " nops";
        const auto framed = requireOnlySitesChange(leafWithTable(std::move(code), 32, {41, 46}), what);
        if (nops >= 7) requireGuarded(framed, 46, what);
    }
}

void keepsIslandsOutOfNopsThatAFunctionReadsAsOtherInstructions() {
    const Bytes code{0xb8, 0x89, 0x07, 0xc3, 0xb8, 0xc3, 0x0f, 0x1f, 0x84, 0xc3, 0x89, 0x17, 0x8b, 0x44, 0x24, 0xf8, 0x64, 0x48, 0x8b, 0x0c, 0x25, 0x00, 0x00, 0x00, 0x00, 0xc3};
    const std::string what = "nops that the guarded function reads as other instructions";
    const auto framed = requireOnlySitesChange({code, {{0, 5}, {1, code.size()}}}, what);
    require(framed.Coverage.Unframed == 0, what + ": a store was not guarded");
}

}

int main() {
    int failed = 0;
    const std::pair<const char*, void (*)()> tests[]{
        {"readsNoPrefixInTheRestOfAShortStore", readsNoPrefixInTheRestOfAShortStore},
        {"readsNoInstructionFromTheMiddleOfAnIsland", readsNoInstructionFromTheMiddleOfAnIsland},
        {"leavesOtherMappingsOfTheSameBytes", leavesOtherMappingsOfTheSameBytes},
        {"leavesABranchTargetThatReachesIntoACutNop", leavesABranchTargetThatReachesIntoACutNop},
        {"leavesAFunctionInsideACutInstruction", leavesAFunctionInsideACutInstruction},
        {"keepsSegmentAccessesBesideGuardedStores", keepsSegmentAccessesBesideGuardedStores},
        {"movesOperandsOfAFramedLeaf", movesOperandsOfAFramedLeaf},
        {"keepsIslandsAndGuardsApartInOneRunOfNops", keepsIslandsAndGuardsApartInOneRunOfNops},
        {"keepsIslandsOutOfNopsThatAFunctionReadsAsOtherInstructions", keepsIslandsOutOfNopsThatAFunctionReadsAsOtherInstructions},
    };
    for (const auto& [name, test] : tests) {
        try {
            test();
        } catch (const std::exception& error) {
            ++failed;
            std::cerr << name << ": " << error.what() << '\n';
        }
    }
    std::cout << std::size(tests) - static_cast<std::size_t>(failed) << " of " << std::size(tests) << " red-zone framing tests passed\n";
    return failed == 0 ? 0 : 1;
}
