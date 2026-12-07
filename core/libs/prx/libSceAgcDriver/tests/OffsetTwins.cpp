#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/OffsetTwins.hpp"
#include <cstdint>
#include <exception>
#include <iostream>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::DriverDetail::MaskImmediateOffsets;
using AgcDriver::DriverDetail::MaskedOffset;
using AgcDriver::DriverDetail::OffsetTwinTable;

constexpr std::uint32_t NullOffset = 0x7du;
constexpr std::uint32_t SEndpgm = 0xbf810000u;
constexpr std::uint32_t SWaitcntLgkm = 0xbf8cc07fu;

void Check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

std::uint32_t SmemWord0(std::uint32_t opcode, std::uint32_t destination) {
    return 0xf4000000u | (opcode << 18u) | (destination << 6u) | 2u;
}

std::uint32_t SmemWord1(std::uint32_t scalarOffset, std::int32_t offset) {
    return (scalarOffset << 25u) | (static_cast<std::uint32_t>(offset) & 0x1fffffu);
}

std::uint32_t BufferLoadDword(std::uint32_t offset) {
    return 0xe0300000u | offset;
}

constexpr std::uint32_t BufferLoadDwordWord1 = 0x80010100u;

std::uint32_t SMovB32(std::uint32_t destination, std::uint32_t source) {
    return 0xbe800300u | (destination << 16u) | source;
}

std::uint32_t SAluSop2(std::uint32_t opcode, std::uint32_t destination, std::uint32_t source0, std::uint32_t source1) {
    return 0x80000000u | (opcode << 23u) | (destination << 16u) | (source1 << 8u) | source0;
}

struct Program {
    std::int32_t dwordOffset = 0xf0;
    std::int32_t pairOffset = 0xe8;
    std::uint32_t bufferOffset = 0x10;
    std::int32_t wideOffset = 0x40;
    std::int32_t constantOffset = 0x20;
    std::int32_t pointerOffset = 0x30;
    std::uint32_t aluOpcode = 0;
    std::uint32_t moveDestination = 0;
    std::uint32_t footerHash = 0x803b94feu;

    std::vector<std::uint32_t> Words() const {
        return {
            SmemWord0(8, 10), SmemWord1(6, dwordOffset),
            SmemWord0(9, 12), SmemWord1(6, pairOffset),
            SmemWord0(11, 16), SmemWord1(6, wideOffset),
            SmemWord0(8, 24), SmemWord1(NullOffset, constantOffset),
            SmemWord0(0, 26), SmemWord1(7, pointerOffset),
            SmemWord0(10, 28), SmemWord1(6, 0x50),
            SWaitcntLgkm,
            BufferLoadDword(bufferOffset), BufferLoadDwordWord1,
            SAluSop2(aluOpcode, 3, 1, 2),
            SMovB32(moveDestination, 1),
            SEndpgm,
            0x65726162u, 0x746f6f66u, footerHash, 0u, 1u, 0x4cu, 0u,
        };
    }
};

constexpr std::size_t FooterStart = 18;

std::set<std::pair<std::size_t, int>> MaskedBits() {
    std::set<std::pair<std::size_t, int>> bits;
    for (int bit = 0; bit < 21; ++bit) {
        bits.insert({1, bit});
        bits.insert({3, bit});
    }
    for (int bit = 0; bit < 12; ++bit) bits.insert({13, bit});
    return bits;
}

std::optional<std::uint64_t> HashOf(const std::vector<std::uint32_t>& words) {
    try {
        return MaskImmediateOffsets(words).hash;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

void MaskCoversExactlyTheOffsetFields() {
    const auto words = Program{}.Words();
    const auto base = MaskImmediateOffsets(words);
    Check(base.words == FooterStart, "the footer was hashed as code");
    const std::vector<MaskedOffset> expected{{0x0, 0xf0}, {0x8, 0xe8}, {0x34, 0x10}};
    Check(base.offsets == expected, "masked offsets are not the two s_buffer_load offsets with an SGPR offset and the MUBUF offset");
    const auto masked = MaskedBits();
    for (std::size_t word = 0; word < words.size(); ++word) {
        for (int bit = 0; bit < 32; ++bit) {
            auto flipped = words;
            flipped[word] ^= 1u << bit;
            const auto hash = HashOf(flipped);
            const bool ignored = masked.contains({word, bit}) || word >= FooterStart + 2;
            if (ignored && hash != base.hash) {
                std::cerr << "word " << word << " bit " << bit << '\n';
                throw std::runtime_error("a bit inside a masked offset field or after the footer magic changed the hash");
            }
            if (!ignored && hash == base.hash) {
                std::cerr << "word " << word << " bit " << bit << '\n';
                throw std::runtime_error("a bit outside the masked offset fields did not change the hash");
            }
        }
    }
}

void NegativeOffsetsAreSignExtended() {
    Program program;
    program.dwordOffset = -4;
    const auto masked = MaskImmediateOffsets(program.Words());
    Check(masked.offsets.front().value == -4, "a negative SMEM offset was not sign-extended");
}

void OffsetOnlyCopiesAreReported() {
    OffsetTwinTable table;
    Program first;
    Program second;
    second.dwordOffset = 0xf4;
    second.pairOffset = 0xec;
    second.bufferOffset = 0x14;
    second.footerHash = 0x41bf17bcu;
    Program third;
    third.dwordOffset = -8;
    Check(!table.Note(0x10743bde00, first.Words()), "the first program of its code was reported");
    const auto line = table.Note(0x107442da00, second.Words());
    Check(line.has_value(), "a copy that differs only in offsets was not reported");
    Check(*line == "[offset-twins] 0x107442da00: same code as 0x10743bde00 except 3 offsets (pc 0x0 0xf0->0xf4, pc 0x8 0xe8->0xec, pc 0x34 0x10->0x14); copies of this code: 2; families so far: 1 with 1 extra copies",
        "the twin line changed shape");
    Check(!table.Note(0x107442da00, second.Words()), "a twin was reported twice");
    Check(!table.Note(0x10745aa000, second.Words()), "a second address with the code of an earlier copy was counted as a new copy");
    const auto other = table.Note(0x10744aa000, third.Words());
    Check(other == std::optional<std::string>("[offset-twins] 0x10744aa000: same code as 0x10743bde00 except 1 offset (pc 0x0 0xf0->-0x8); copies of this code: 3; families so far: 1 with 2 extra copies"),
        "a third copy was not compared with the first address or not counted");
}

void FamiliesAreCountedApart() {
    OffsetTwinTable table;
    Program a;
    Program aTwin;
    aTwin.bufferOffset = 0x20;
    Program b;
    b.aluOpcode = 1;
    Program bTwin;
    bTwin.aluOpcode = 1;
    bTwin.pairOffset = 0x100;
    Check(!table.Note(0x1000, a.Words()), "the first program of a family was reported");
    Check(!table.Note(0x2000, b.Words()), "the first program of another family was reported");
    const auto first = table.Note(0x3000, aTwin.Words());
    Check(first.has_value() && first->ends_with("copies of this code: 2; families so far: 1 with 1 extra copies"), "the first family was not counted");
    const auto second = table.Note(0x4000, bTwin.Words());
    Check(second == std::optional<std::string>("[offset-twins] 0x4000: same code as 0x2000 except 1 offset (pc 0x8 0xe8->0x100); copies of this code: 2; families so far: 2 with 2 extra copies"),
        "a second family was not counted apart from the first");
}

void OtherDifferencesAreNotReported() {
    Program opcode;
    opcode.aluOpcode = 1;
    Program registerChange;
    registerChange.moveDestination = 2;
    Program wideLoad;
    wideLoad.wideOffset = 0x60;
    Program constantLoad;
    constantLoad.constantOffset = 0x24;
    Program pointerLoad;
    pointerLoad.pointerOffset = 0x38;
    Program footer;
    footer.footerHash = 0x12345678u;
    const std::pair<const char*, Program> cases[]{
        {"an opcode difference was reported as an offset twin", opcode},
        {"a register difference was reported as an offset twin", registerChange},
        {"an s_buffer_load_dwordx8 offset, which can select a descriptor, was masked", wideLoad},
        {"an s_buffer_load_dword offset without an SGPR offset was masked", constantLoad},
        {"an s_load_dword offset, which can chase a pointer, was masked", pointerLoad},
        {"a copy that differs only in the footer was reported", footer},
    };
    for (const auto& [message, program] : cases) {
        OffsetTwinTable table;
        Check(!table.Note(0x1000, Program{}.Words()), "the first program of its code was reported");
        Check(!table.Note(0x2000, program.Words()), message);
    }
}

void SameAddressIsNotATwin() {
    OffsetTwinTable table;
    Program changed;
    changed.dwordOffset = 0xf4;
    Check(!table.Note(0x1000, Program{}.Words()), "the first program of its code was reported");
    Check(!table.Note(0x1000, changed.Words()), "new code at the same address was reported as its own twin");
}

void AddressWithNewOffsetsIsCountedOnce() {
    OffsetTwinTable table;
    Program second;
    second.dwordOffset = 0xf4;
    Program third;
    third.dwordOffset = 0xf8;
    Check(!table.Note(0x1000, Program{}.Words()), "the first program of its code was reported");
    Check(table.Note(0x2000, second.Words()).has_value(), "the second copy was not reported");
    Check(!table.Note(0x2000, third.Words()), "an address was reported twice");
    const auto line = table.Note(0x3000, third.Words());
    Check(line.has_value(), "a third set of offsets at a new address was not reported");
    Check(line->ends_with("copies of this code: 3; families so far: 1 with 2 extra copies"), "the third set of offsets was not counted once");
    Check(!table.Note(0x4000, third.Words()), "a known set of offsets at a new address was reported");
}

void UndecodableCodeIsNotReportedAndDoesNotThrow() {
    const auto words = Program{}.Words();
    std::optional<std::vector<std::uint32_t>> undecodable;
    for (std::size_t word = 0; word < FooterStart && !undecodable; ++word) {
        for (int bit = 0; bit < 32 && !undecodable; ++bit) {
            auto flipped = words;
            flipped[word] ^= 1u << bit;
            if (!HashOf(flipped)) undecodable = flipped;
        }
    }
    Check(undecodable.has_value(), "no single-bit change made the test program undecodable");
    OffsetTwinTable table;
    Check(!table.Note(0x1000, words), "the first program of its code was reported");
    Check(!table.Note(0x2000, *undecodable), "undecodable code was reported");
}

}

int main() {
    try {
        MaskCoversExactlyTheOffsetFields();
        NegativeOffsetsAreSignExtended();
        OffsetOnlyCopiesAreReported();
        FamiliesAreCountedApart();
        OtherDifferencesAreNotReported();
        SameAddressIsNotATwin();
        AddressWithNewOffsetsIsCountedOnce();
        UndecodableCodeIsNotReportedAndDoesNotThrow();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
