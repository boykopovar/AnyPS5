#include <codegen/x86/MaskedStoreLowering.hpp>
#include <codegen/x86/IAmd64OnlyInstructionMatcher.hpp>
#include <codegen/CodegenException.hpp>
#include "LoweringExecution.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>
#if (defined(__linux__) || defined(__APPLE__)) && defined(__x86_64__)
#include <setjmp.h>
#include <signal.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

using Bytes = std::vector<std::uint8_t>;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct Form {
    std::uint8_t Opcode;
    bool W;
    const char* Name;
    std::uint8_t ElementSize;
};

constexpr std::array kForms{
    Form{0x2E, false, "VMASKMOVPS", 4},
    Form{0x2F, false, "VMASKMOVPD", 8},
    Form{0x8E, false, "VPMASKMOVD", 4},
    Form{0x8E, true, "VPMASKMOVQ", 8},
};

Bytes maskedStore(const Form& form, bool wide, std::uint8_t mask, std::uint8_t source, std::uint8_t rexIndexBase, Bytes memory, const Bytes& prefixes = {}) {
    Bytes bytes = prefixes;
    bytes.insert(bytes.end(), {0xC4,
        static_cast<std::uint8_t>(((source & 8) != 0 ? 0 : 0x80) | ((rexIndexBase & 2) != 0 ? 0 : 0x40) | ((rexIndexBase & 1) != 0 ? 0 : 0x20) | 0x02),
        static_cast<std::uint8_t>((form.W ? 0x80 : 0) | ((~mask & 15) << 3) | (wide ? 4 : 0) | 0x01), form.Opcode});
    memory.at(0) = static_cast<std::uint8_t>(memory[0] | ((source & 7) << 3));
    bytes.insert(bytes.end(), memory.begin(), memory.end());
    return bytes;
}

bool rejected(const Bytes& bytes) {
    try {
        (void)Codegen::DecodeMaskedStore(bytes.data(), bytes.size());
    } catch (const Codegen::CodegenException&) {
        return true;
    }
    return false;
}

void decoding() {
    for (const auto& form : kForms) {
        for (const bool wide : {false, true}) {
            for (std::uint8_t mask = 0; mask < 16; ++mask) {
                for (std::uint8_t source = 0; source < 16; ++source) {
                    const auto bytes = maskedStore(form, wide, mask, source, 0, {0x07});
                    const auto operands = Codegen::DecodeMaskedStore(bytes.data(), bytes.size());
                    require(operands && std::string(operands->Name) == form.Name && operands->ElementSize == form.ElementSize && operands->Wide == wide && operands->Mask == mask, "Masked store decoding changed the form, width or mask register");
                    require(operands->Memory.Rm == 7 && operands->Memory.Mod == 0 && operands->Memory.RexIndexBase == 0 && operands->Instruction == bytes, "Masked store decoding changed the memory operand");
                }
            }
        }
    }
    const auto extended = maskedStore(kForms[0], true, 3, 4, 3, {0x84, 0xD1, 0x78, 0x56, 0x34, 0x12}, {0x64, 0x67});
    const auto operands = Codegen::DecodeMaskedStore(extended.data(), extended.size());
    require(operands && operands->Memory.RexIndexBase == 3 && operands->Memory.Sib == 0xD1 && operands->Memory.Displacement == 0x12345678 && operands->Memory.Prefixes == Bytes{0x64, 0x67}, "Masked store extensions, SIB or prefixes were lost");
    const auto rip = maskedStore(kForms[1], false, 1, 2, 0, {0x05, 0x10, 0x00, 0x00, 0x00});
    const auto ripOperands = Codegen::DecodeMaskedStore(rip.data(), rip.size());
    require(ripOperands && ripOperands->Memory.RipRelative && ripOperands->DisplacementOffset == 5 && ripOperands->Memory.Displacement == 0x10, "RIP-relative masked store was not recognised");
    const auto stack = maskedStore(kForms[2], false, 1, 2, 0, {0x44, 0x24, 0x08});
    const auto stackOperands = Codegen::DecodeMaskedStore(stack.data(), stack.size());
    require(stackOperands && stackOperands->Memory.StackBase && stackOperands->DisplacementOffset == 6, "RSP-based masked store was not recognised");
    for (const auto& form : {
             Form{0x2C, false, "VMASKMOVPS", 4},
             Form{0x2D, false, "VMASKMOVPD", 8},
             Form{0x8C, false, "VPMASKMOVD", 4},
             Form{0x8C, true, "VPMASKMOVQ", 8}}) {
        const auto load = maskedStore(form, true, 1, 2, 0, {0x07});
        const auto loadOperands = Codegen::DecodeMaskedStore(load.data(), load.size());
        require(loadOperands && loadOperands->Load && std::string(loadOperands->Name) == form.Name && loadOperands->ElementSize == form.ElementSize, "Masked load decoding failed");
    }
    for (const auto& bytes : {
             Bytes{0xC4, 0xE2, 0xF5, 0x2E, 0x07}, Bytes{0xC4, 0xE2, 0xF5, 0x2F, 0x07}, Bytes{0xC4, 0xE2, 0x75, 0x2E, 0xC7},
             Bytes{0xC4, 0xE1, 0x75, 0x2E, 0x07}, Bytes{0xC4, 0xE2, 0x74, 0x2E, 0x07}, Bytes{0xC5, 0xF5, 0x2E, 0x07},
             Bytes{0xC4, 0xE2, 0x75, 0x2E}, Bytes{0x66, 0xC4, 0xE2, 0x75, 0x2E, 0x07}})
        require(!Codegen::DecodeMaskedStore(bytes.data(), bytes.size()), "A register form, other map or prefix matched a masked store or load");
    require(rejected(Bytes{0xC4, 0xE2, 0x75, 0x2E, 0x07, 0x00}), "A masked store with trailing bytes was accepted");
    require(rejected(Bytes{0xC4, 0xE2, 0x75, 0x2E, 0x47}), "A truncated masked store was accepted");
}

Bytes halfFloatStore(bool wide, std::uint8_t source, std::uint8_t rexIndexBase, Bytes memory, std::uint8_t rounding, const Bytes& prefixes = {}) {
    Bytes bytes = prefixes;
    bytes.insert(bytes.end(), {0xC4,
        static_cast<std::uint8_t>(((source & 8) != 0 ? 0 : 0x80) | ((rexIndexBase & 2) != 0 ? 0 : 0x40) | ((rexIndexBase & 1) != 0 ? 0 : 0x20) | 0x03),
        static_cast<std::uint8_t>(0x79 | (wide ? 4 : 0)), 0x1D});
    memory.at(0) = static_cast<std::uint8_t>(memory[0] | ((source & 7) << 3));
    bytes.insert(bytes.end(), memory.begin(), memory.end());
    bytes.push_back(rounding);
    return bytes;
}

void halfFloatDecoding() {
    for (const bool wide : {false, true}) {
        for (std::uint8_t source = 0; source < 16; ++source) {
            const auto bytes = halfFloatStore(wide, source, 0, {0x07}, 3);
            const auto operands = Codegen::DecodeHalfFloatStore(bytes.data(), bytes.size());
            require(operands && std::string(operands->Name) == "VCVTPS2PH" && operands->Bytes == (wide ? 16 : 8) && operands->Instruction == bytes, "VCVTPS2PH store decoding changed the width or the instruction");
            require(operands->Memory.Rm == 7 && operands->Memory.Mod == 0 && operands->Memory.RexIndexBase == 0, "VCVTPS2PH store decoding changed the memory operand");
        }
    }
    const auto extended = halfFloatStore(true, 9, 3, {0x84, 0xD1, 0x78, 0x56, 0x34, 0x12}, 0, {0x64});
    const auto operands = Codegen::DecodeHalfFloatStore(extended.data(), extended.size());
    require(operands && operands->Memory.RexIndexBase == 3 && operands->Memory.Sib == 0xD1 && operands->Memory.Displacement == 0x12345678 && operands->Memory.Prefixes == Bytes{0x64}, "VCVTPS2PH store extensions, SIB or prefixes were lost");
    const auto rip = halfFloatStore(false, 2, 0, {0x05, 0x10, 0x00, 0x00, 0x00}, 4);
    const auto ripOperands = Codegen::DecodeHalfFloatStore(rip.data(), rip.size());
    require(ripOperands && ripOperands->Memory.RipRelative && ripOperands->DisplacementOffset == 5 && ripOperands->Memory.Displacement == 0x10, "RIP-relative VCVTPS2PH store was not recognised");
    for (const auto& bytes : {
             Bytes{0xC4, 0xE3, 0x79, 0x1D, 0xC7, 0x03}, Bytes{0xC4, 0xE3, 0xF9, 0x1D, 0x07, 0x03}, Bytes{0xC4, 0xE3, 0x78, 0x1D, 0x07, 0x03},
             Bytes{0xC4, 0xE2, 0x79, 0x1D, 0x07, 0x03}, Bytes{0xC4, 0xE3, 0x79, 0x1C, 0x07, 0x03}, Bytes{0xC4, 0xE2, 0x79, 0x13, 0x07},
             Bytes{0xC4, 0xE3, 0x71, 0x1D, 0x07, 0x03}, Bytes{0xC4, 0xE3, 0x05, 0x1D, 0x07, 0x03}})
        require(!Codegen::DecodeHalfFloatStore(bytes.data(), bytes.size()), "A register form, VEX.W1, VEX.vvvv other than 1111b, another prefix, map or opcode matched a VCVTPS2PH store");
    bool thrown = false;
    try {
        const Bytes trailing{0xC4, 0xE3, 0x79, 0x1D, 0x07, 0x03, 0x00};
        (void)Codegen::DecodeHalfFloatStore(trailing.data(), trailing.size());
    } catch (const Codegen::CodegenException&) {
        thrown = true;
    }
    require(thrown, "A VCVTPS2PH store with trailing bytes was accepted");
}

void halfFloatBody() {
    const auto site = halfFloatStore(true, 9, 0, {0x07}, 3);
    Codegen::StubBodyBuilder builder;
    Codegen::EmitProbedStore(builder, *Codegen::DecodeHalfFloatStore(site.data(), site.size()));
    const auto lowered = builder.Finish();
    Bytes expected{0x48, 0x8D, 0x64, 0x24, 0x80, 0x9C, 0x50, 0x51, 0x48, 0x8D, 0x07, 0xF0, 0x80, 0x48, 0x00, 0x00, 0xF0, 0x80, 0x48, 0x0F, 0x00,
        0x59, 0x58, 0x9D, 0x48, 0x8D, 0xA4, 0x24, 0x80, 0x00, 0x00, 0x00};
    expected.insert(expected.end(), site.begin(), site.end());
    require(Bytes(lowered.Bytes.begin(), lowered.Bytes.begin() + static_cast<std::ptrdiff_t>(lowered.ReturnBranchOffset)) == expected, "VCVTPS2PH stub does not probe the first and last byte before the store");
    const auto address32 = halfFloatStore(false, 1, 0, {0x07}, 3, {0x64, 0x67});
    Codegen::StubBodyBuilder address32Builder;
    Codegen::EmitProbedStore(address32Builder, *Codegen::DecodeHalfFloatStore(address32.data(), address32.size()));
    const auto address32Lowered = address32Builder.Finish();
    Bytes address32Expected{0x48, 0x8D, 0x64, 0x24, 0x80, 0x9C, 0x50, 0x51, 0x64, 0x67, 0x48, 0x8D, 0x07, 0x64, 0xF0, 0x80, 0x48, 0x00, 0x00, 0x64, 0xF0, 0x80, 0x48, 0x07, 0x00,
        0x59, 0x58, 0x9D, 0x48, 0x8D, 0xA4, 0x24, 0x80, 0x00, 0x00, 0x00};
    address32Expected.insert(address32Expected.end(), address32.begin(), address32.end());
    require(Bytes(address32Lowered.Bytes.begin(), address32Lowered.Bytes.begin() + static_cast<std::ptrdiff_t>(address32Lowered.ReturnBranchOffset)) == address32Expected, "VCVTPS2PH probes kept the address-size prefix or dropped the segment override");
    const auto intel = Codegen::MakeAmd64OnlyInstructionMatcher();
    const auto rosetta = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    require(!intel->Match(site.data(), site.size()), "Intel mode lowered a VCVTPS2PH store");
    const auto match = rosetta->Match(site.data(), site.size());
    require(match && match->InstructionName == std::string("VCVTPS2PH") && match->Lowering == Codegen::Amd64OnlyLowering::Trampoline, "Rosetta mode did not move a VCVTPS2PH store to a stub");
    const Bytes registerForm{0xC4, 0xE3, 0x7D, 0x1D, 0xC8, 0x03};
    require(!rosetta->Match(registerForm.data(), registerForm.size()), "Rosetta mode lowered a register VCVTPS2PH");
}

void body() {
    const auto site = maskedStore(kForms[1], false, 1, 2, 0, {0x07});
    Codegen::StubBodyBuilder builder;
    Codegen::EmitMaskedStore(builder, *Codegen::DecodeMaskedStore(site.data(), site.size()));
    const auto lowered = builder.Finish();
    const Bytes expected{
        0x48, 0x8D, 0x64, 0x24, 0x80, 0x9C, 0x50, 0x51, 0x48, 0x8D, 0x07, 0xC4, 0xE1, 0x79, 0x50, 0xC9,
        0xF6, 0xC1, 0x01, 0x74, 0x0A, 0xF0, 0x80, 0x48, 0x00, 0x00, 0xF0, 0x80, 0x48, 0x07, 0x00,
        0xF6, 0xC1, 0x02, 0x74, 0x0A, 0xF0, 0x80, 0x48, 0x08, 0x00, 0xF0, 0x80, 0x48, 0x0F, 0x00,
        0x59, 0x58, 0x9D, 0x48, 0x8D, 0xA4, 0x24, 0x80, 0x00, 0x00, 0x00, 0xC4, 0xE2, 0x71, 0x2F, 0x17};
    require(Bytes(lowered.Bytes.begin(), lowered.Bytes.begin() + static_cast<std::ptrdiff_t>(lowered.ReturnBranchOffset)) == expected, "VMASKMOVPD stub does not probe its elements before the store");
    const auto loadSite = maskedStore(Form{0x2D, false, "VMASKMOVPD", 8}, false, 1, 2, 0, {0x07});
    Codegen::StubBodyBuilder loadBuilder;
    Codegen::EmitMaskedStore(loadBuilder, *Codegen::DecodeMaskedStore(loadSite.data(), loadSite.size()));
    const auto loadLowered = loadBuilder.Finish();
    const Bytes expectedLoad{
        0x48, 0x8D, 0x64, 0x24, 0x80, 0x9C, 0x50, 0x51, 0x48, 0x8D, 0x07, 0xC4, 0xE1, 0x79, 0x50, 0xC9,
        0xF6, 0xC1, 0x01, 0x74, 0x08, 0x80, 0x78, 0x00, 0x00, 0x80, 0x78, 0x07, 0x00,
        0xF6, 0xC1, 0x02, 0x74, 0x08, 0x80, 0x78, 0x08, 0x00, 0x80, 0x78, 0x0F, 0x00,
        0x59, 0x58, 0x9D, 0x48, 0x8D, 0xA4, 0x24, 0x80, 0x00, 0x00, 0x00, 0xC4, 0xE2, 0x71, 0x2D, 0x17};
    require(Bytes(loadLowered.Bytes.begin(), loadLowered.Bytes.begin() + static_cast<std::ptrdiff_t>(loadLowered.ReturnBranchOffset)) == expectedLoad, "VMASKMOVPD load stub does not read-probe its elements before the load");
    const auto segment = maskedStore(kForms[0], true, 9, 2, 0, {0x44, 0x24, 0x08}, {0x64});
    Codegen::StubBodyBuilder segmentBuilder;
    Codegen::EmitMaskedStore(segmentBuilder, *Codegen::DecodeMaskedStore(segment.data(), segment.size()));
    const auto segmentBody = segmentBuilder.Finish().Bytes;
    const Bytes lea{0x64, 0x48, 0x8D, 0x84, 0x24, 0xA0, 0x00, 0x00, 0x00, 0xC4, 0xC1, 0x7C, 0x50, 0xC9};
    require(std::search(segmentBody.begin(), segmentBody.end(), lea.begin(), lea.end()) == segmentBody.begin() + 8, "RSP-based masked store address does not skip the spill frame");
    const Bytes probe{0x64, 0xF0, 0x80, 0x48, 0x1F, 0x00};
    require(std::search(segmentBody.begin(), segmentBody.end(), probe.begin(), probe.end()) != segmentBody.end(), "Masked store probes lost the segment prefix");
    const Bytes wrappedProbe{0x67, 0xF0, 0x80, 0x48};
    const auto address32 = maskedStore(kForms[0], true, 1, 2, 0, {0x03}, {0x67});
    Codegen::StubBodyBuilder address32Builder;
    Codegen::EmitMaskedStore(address32Builder, *Codegen::DecodeMaskedStore(address32.data(), address32.size()));
    const auto address32Lowered = address32Builder.Finish();
    const Bytes address32Body(address32Lowered.Bytes.begin(), address32Lowered.Bytes.begin() + static_cast<std::ptrdiff_t>(address32Lowered.ReturnBranchOffset));
    const Bytes lea32{0x67, 0x48, 0x8D, 0x03};
    require(std::search(address32Body.begin(), address32Body.end(), lea32.begin(), lea32.end()) == address32Body.begin() + 8, "32-bit masked store address calculation lost the 0x67 prefix");
    const Bytes probe32{0xF6, 0xC1, 0x10, 0x74, 0x0A, 0xF0, 0x80, 0x48, 0x10, 0x00, 0xF0, 0x80, 0x48, 0x13, 0x00};
    require(std::search(address32Body.begin(), address32Body.end(), probe32.begin(), probe32.end()) != address32Body.end(), "32-bit masked store probes did not use 64-bit addressing");
    require(std::search(address32Body.begin(), address32Body.end(), wrappedProbe.begin(), wrappedProbe.end()) == address32Body.end(), "32-bit masked store probes kept the 0x67 address-size prefix");
    require(address32Body.size() >= address32.size() && std::equal(address32.begin(), address32.end(), address32Body.end() - static_cast<std::ptrdiff_t>(address32.size())), "32-bit masked store stub altered the final store instruction");
    const auto segmentAndAddress32 = maskedStore(kForms[0], true, 9, 2, 0, {0x44, 0x24, 0x08}, {0x64, 0x67});
    Codegen::StubBodyBuilder segmentAndAddress32Builder;
    Codegen::EmitMaskedStore(segmentAndAddress32Builder, *Codegen::DecodeMaskedStore(segmentAndAddress32.data(), segmentAndAddress32.size()));
    const auto segmentAndAddress32Lowered = segmentAndAddress32Builder.Finish();
    const Bytes segmentAndAddress32Body(segmentAndAddress32Lowered.Bytes.begin(), segmentAndAddress32Lowered.Bytes.begin() + static_cast<std::ptrdiff_t>(segmentAndAddress32Lowered.ReturnBranchOffset));
    const Bytes leaSeg32{0x64, 0x67, 0x48, 0x8D, 0x84, 0x24, 0xA0, 0x00, 0x00, 0x00};
    require(std::search(segmentAndAddress32Body.begin(), segmentAndAddress32Body.end(), leaSeg32.begin(), leaSeg32.end()) == segmentAndAddress32Body.begin() + 8, "Segmented 32-bit masked store address calculation lost a prefix or stack displacement");
    const Bytes probeSeg{0xF6, 0xC1, 0x80, 0x74, 0x0C, 0x64, 0xF0, 0x80, 0x48, 0x1C, 0x00, 0x64, 0xF0, 0x80, 0x48, 0x1F, 0x00};
    require(std::search(segmentAndAddress32Body.begin(), segmentAndAddress32Body.end(), probeSeg.begin(), probeSeg.end()) != segmentAndAddress32Body.end(), "Segmented 32-bit masked store probes did not preserve the segment prefix without 0x67");
    require(std::search(segmentAndAddress32Body.begin(), segmentAndAddress32Body.end(), wrappedProbe.begin(), wrappedProbe.end()) == segmentAndAddress32Body.end(), "Segmented 32-bit masked store probes kept the 0x67 address-size prefix");
    require(segmentAndAddress32Body.size() >= segmentAndAddress32.size() && std::equal(segmentAndAddress32.begin(), segmentAndAddress32.end(), segmentAndAddress32Body.end() - static_cast<std::ptrdiff_t>(segmentAndAddress32.size())), "Segmented 32-bit masked store stub altered the final store instruction");
    const auto rip32 = maskedStore(kForms[1], false, 1, 2, 0, {0x05, 0x10, 0x00, 0x00, 0x00}, {0x67});
    Codegen::StubBodyBuilder rip32Builder;
    Codegen::EmitMaskedStore(rip32Builder, *Codegen::DecodeMaskedStore(rip32.data(), rip32.size()));
    const auto rip32Lowered = rip32Builder.Finish();
    const Bytes rip32Body(rip32Lowered.Bytes.begin(), rip32Lowered.Bytes.begin() + static_cast<std::ptrdiff_t>(rip32Lowered.ReturnBranchOffset));
    const Bytes probeRip32{0xF6, 0xC1, 0x02, 0x74, 0x0A, 0xF0, 0x80, 0x48, 0x08, 0x00, 0xF0, 0x80, 0x48, 0x0F, 0x00};
    require(rip32Lowered.Relocations.size() == 2 && rip32Lowered.Relocations[0].AddressSize32 && rip32Lowered.Relocations[1].AddressSize32, "32-bit EIP-relative masked store lost an AddressSize32 relocation");
    require(std::search(rip32Body.begin(), rip32Body.end(), probeRip32.begin(), probeRip32.end()) != rip32Body.end(), "32-bit EIP-relative masked store probes did not use 64-bit addressing");
    require(std::search(rip32Body.begin(), rip32Body.end(), wrappedProbe.begin(), wrappedProbe.end()) == rip32Body.end(), "32-bit EIP-relative masked store probes kept the 0x67 address-size prefix");
    const auto overflow = maskedStore(kForms[0], false, 1, 2, 0, {0x84, 0x24, 0xFF, 0xFF, 0xFF, 0x7F});
    bool thrown = false;
    try {
        Codegen::StubBodyBuilder overflowBuilder;
        Codegen::EmitMaskedStore(overflowBuilder, *Codegen::DecodeMaskedStore(overflow.data(), overflow.size()));
    } catch (const Codegen::CodegenException&) {
        thrown = true;
    }
    require(thrown, "An overflowing stack displacement was silently wrapped");
}

void matching() {
    const auto intel = Codegen::MakeAmd64OnlyInstructionMatcher();
    const auto rosetta = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    for (const auto& form : kForms) {
        const auto bytes = maskedStore(form, true, 1, 0, 0, {0x00});
        require(!intel->Match(bytes.data(), bytes.size()), "Intel mode lowered a masked store");
        const auto match = rosetta->Match(bytes.data(), bytes.size());
        require(match && match->InstructionName == form.Name && match->Lowering == Codegen::Amd64OnlyLowering::Trampoline && !match->Optional, "Rosetta mode did not require a masked store trampoline");
        const std::array<std::span<const std::uint8_t>, 2> sequence{bytes, bytes};
        require(rosetta->MatchSequence(sequence, {}).has_value(), "A masked store sequence could not move out of line");
    }
    const Bytes load{0xC4, 0xE2, 0x75, 0x2C, 0x00};
    require(!intel->Match(load.data(), load.size()), "Intel mode lowered a masked load");
    const auto loadMatch = rosetta->Match(load.data(), load.size());
    require(loadMatch && loadMatch->InstructionName == "VMASKMOVPS" && loadMatch->Lowering == Codegen::Amd64OnlyLowering::Trampoline && !loadMatch->Optional, "Rosetta mode did not lower a masked load");
}

#if (defined(__linux__) || defined(__APPLE__)) && defined(__x86_64__)

constexpr std::size_t kPage = 4096;
constexpr std::size_t kDataPages = 16;
constexpr std::uint8_t kFill = 0xA5;
constexpr std::uint8_t kSentinel = 0x5A;

std::uint8_t* protectedPage = nullptr;
volatile sig_atomic_t faults = 0;

sigjmp_buf boundaryReturn;
volatile sig_atomic_t checkingBoundary = 0;

void onFault(int number, siginfo_t* info, void*) {
    const auto* address = static_cast<const std::uint8_t*>(info->si_addr);
    const auto offset = reinterpret_cast<std::uintptr_t>(address);
    if (checkingBoundary && offset < 32u) siglongjmp(boundaryReturn, static_cast<int>(offset) + 1);
    if (address < protectedPage || address >= protectedPage + kPage) {
        signal(number, SIG_DFL);
        return;
    }
    faults = faults + 1;
    mprotect(protectedPage, kPage, PROT_READ | PROT_WRITE);
}

struct alignas(32) Machine {
    std::uint8_t Ymm[16][32];
    std::uint64_t Gpr[7];
    std::uint64_t Flags;
    std::uint64_t Stack;
    std::uint64_t Code;
};

static_assert(offsetof(Machine, Gpr) == 512 && offsetof(Machine, Flags) == 568 && offsetof(Machine, Stack) == 576 && offsetof(Machine, Code) == 584);

void run(Machine& machine) {
    asm volatile(
        "mov %%rsp, %%r12\n\t"
        "mov %[machine], %%r13\n\t"
        "vmovdqu 0(%%r13), %%ymm0\n\t"
        "vmovdqu 32(%%r13), %%ymm1\n\t"
        "vmovdqu 64(%%r13), %%ymm2\n\t"
        "vmovdqu 96(%%r13), %%ymm3\n\t"
        "vmovdqu 128(%%r13), %%ymm4\n\t"
        "vmovdqu 160(%%r13), %%ymm5\n\t"
        "vmovdqu 192(%%r13), %%ymm6\n\t"
        "vmovdqu 224(%%r13), %%ymm7\n\t"
        "vmovdqu 256(%%r13), %%ymm8\n\t"
        "vmovdqu 288(%%r13), %%ymm9\n\t"
        "vmovdqu 320(%%r13), %%ymm10\n\t"
        "vmovdqu 352(%%r13), %%ymm11\n\t"
        "vmovdqu 384(%%r13), %%ymm12\n\t"
        "vmovdqu 416(%%r13), %%ymm13\n\t"
        "vmovdqu 448(%%r13), %%ymm14\n\t"
        "vmovdqu 480(%%r13), %%ymm15\n\t"
        "mov 512(%%r13), %%rax\n\t"
        "mov 520(%%r13), %%rcx\n\t"
        "mov 528(%%r13), %%rbx\n\t"
        "mov 536(%%r13), %%rsi\n\t"
        "mov 544(%%r13), %%rdi\n\t"
        "mov 552(%%r13), %%r9\n\t"
        "mov 560(%%r13), %%r10\n\t"
        "mov 576(%%r13), %%rsp\n\t"
        "pushq 568(%%r13)\n\t"
        "popfq\n\t"
        "call *584(%%r13)\n\t"
        "pushfq\n\t"
        "popq 568(%%r13)\n\t"
        "mov %%rsp, 576(%%r13)\n\t"
        "mov %%r12, %%rsp\n\t"
        "mov %%rax, 512(%%r13)\n\t"
        "mov %%rcx, 520(%%r13)\n\t"
        "mov %%rbx, 528(%%r13)\n\t"
        "mov %%rsi, 536(%%r13)\n\t"
        "mov %%rdi, 544(%%r13)\n\t"
        "mov %%r9, 552(%%r13)\n\t"
        "mov %%r10, 560(%%r13)\n\t"
        "vmovdqu %%ymm0, 0(%%r13)\n\t"
        "vmovdqu %%ymm1, 32(%%r13)\n\t"
        "vmovdqu %%ymm2, 64(%%r13)\n\t"
        "vmovdqu %%ymm3, 96(%%r13)\n\t"
        "vmovdqu %%ymm4, 128(%%r13)\n\t"
        "vmovdqu %%ymm5, 160(%%r13)\n\t"
        "vmovdqu %%ymm6, 192(%%r13)\n\t"
        "vmovdqu %%ymm7, 224(%%r13)\n\t"
        "vmovdqu %%ymm8, 256(%%r13)\n\t"
        "vmovdqu %%ymm9, 288(%%r13)\n\t"
        "vmovdqu %%ymm10, 320(%%r13)\n\t"
        "vmovdqu %%ymm11, 352(%%r13)\n\t"
        "vmovdqu %%ymm12, 384(%%r13)\n\t"
        "vmovdqu %%ymm13, 416(%%r13)\n\t"
        "vmovdqu %%ymm14, 448(%%r13)\n\t"
        "vmovdqu %%ymm15, 480(%%r13)\n\t"
        "vzeroupper\n\t"
        :
        : [machine] "r"(&machine)
        : "rax", "rcx", "rbx", "rsi", "rdi", "r9", "r10", "r12", "r13",
          "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7",
          "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15", "memory", "cc");
}

int runBoundary(Machine& machine) {
    const int fault = sigsetjmp(boundaryReturn, 1);
    if (fault == 0) {
        checkingBoundary = 1;
        run(machine);
    }
    checkingBoundary = 0;
    return fault;
}

struct Addressing {
    Bytes Memory;
    std::uint8_t RexIndexBase;
    std::uint8_t Mask;
    std::uint8_t Source;
};

enum Register { Rax, Rcx, Rbx, Rsi, Rdi, R9, R10 };

const std::array kAddressings{
    Addressing{{0x07}, 0, 1, 2},
    Addressing{{0x44, 0x5E, 0x7F}, 0, 9, 14},
    Addressing{{0x84, 0x88, 0x00, 0xF0, 0xFF, 0xFF}, 0, 15, 0},
    Addressing{{0x04, 0xD1}, 3, 3, 8},
    Addressing{{0x44, 0x24, 0x40}, 0, 12, 5},
    Addressing{{0x05, 0x00, 0x00, 0x00, 0x00}, 0, 6, 11},
};

void boundaryExecution() {
    const bool checkFlags = !LoweringExecution::HostTranslatedByRosetta();
    constexpr std::uintptr_t kBoundaryBase = 0xFFFF0000;
    constexpr std::size_t kBoundaryBytes = 0x20000;
#if defined(MAP_FIXED_NOREPLACE)
    constexpr int flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE;
#else
    constexpr int flags = MAP_PRIVATE | MAP_ANONYMOUS;
#endif
    void* const mapped = mmap(reinterpret_cast<void*>(kBoundaryBase), kBoundaryBytes, PROT_READ | PROT_WRITE, flags, -1, 0);
    if (mapped == MAP_FAILED) {
        std::cout << "skipped: 4 GiB boundary masked store execution, the 4 GiB boundary page is not available\n";
        return;
    }
    if (reinterpret_cast<std::uintptr_t>(mapped) != kBoundaryBase) {
        munmap(mapped, kBoundaryBytes);
        std::cout << "skipped: 4 GiB boundary masked store execution, the 4 GiB boundary page is not available\n";
        return;
    }
    auto* const boundary = static_cast<std::uint8_t*>(mapped);
    auto* const code = static_cast<std::uint8_t*>(mmap(nullptr, 2 * kPage, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    require(code != MAP_FAILED, "Cannot map boundary masked store code page");
    auto* const stack = code + 2 * kPage - 128;
    if (!checkFlags)
        std::cout << "skipped: 4 GiB boundary masked store RFLAGS preservation check, the host is translated by Rosetta 2\n";
    protectedPage = boundary + 0x10000;
    struct sigaction action {};
    action.sa_sigaction = onFault;
    action.sa_flags = SA_SIGINFO;
    sigemptyset(&action.sa_mask);
    struct sigaction previousSegv {};
    struct sigaction previousBus {};
    sigaction(SIGSEGV, &action, &previousSegv);
    sigaction(SIGBUS, &action, &previousBus);
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    std::uint64_t runs = 0;
    for (const auto& form : {kForms[0], kForms[1]}) {
        if (!LoweringExecution::HostExecutes(maskedStore(form, true, 1, 2, 0, {0x07}))) {
            std::cout << "skipped: 4 GiB boundary 256-bit " << form.Name << " execution, the host does not execute it\n";
            continue;
        }
        const auto elements = 32u / form.ElementSize;
        const auto site = maskedStore(form, true, 1, 2, 0, {0x03}, {0x67});
        const auto match = matcher->Match(site.data(), site.size());
        require(match && match->Lowering == Codegen::Amd64OnlyLowering::Trampoline, "32-bit masked store stub was not produced");
        auto body = match->StubBody;
        body.at(match->ReturnBranchOffset) = 0xC3;
        require(body.size() <= kPage, "32-bit masked store stub exceeds its code page");
        std::memcpy(code, body.data(), body.size());
        auto* const native = code + kPage;
        std::memcpy(native, site.data(), site.size());
        native[site.size()] = 0xC3;
        const auto halfMask = static_cast<std::uint8_t>((1u << (elements / 2)) - 1u);
        const auto firstUpper = static_cast<std::uint8_t>(1u << (elements / 2));
        const auto allMask = static_cast<std::uint8_t>((1u << elements) - 1u);
        for (const auto pattern : {std::uint8_t{0x00}, halfMask, firstUpper, allMask}) {
            auto* const target = protectedPage - 16;
            Machine machine{};
            for (unsigned reg = 0; reg < 16; ++reg)
                for (unsigned byte = 0; byte < 32; ++byte)
                    machine.Ymm[reg][byte] = static_cast<std::uint8_t>(reg * 37 + byte * 11 + 1);
            for (unsigned element = 0; element < elements; ++element) {
                const bool active = ((pattern >> element) & 1) != 0;
                auto* lane = machine.Ymm[1] + element * form.ElementSize;
                std::memset(lane, active ? 0x00 : 0xFF, form.ElementSize);
                lane[0] = 0x01;
                lane[form.ElementSize - 1] = active ? 0x80 : 0x7F;
            }
            machine.Gpr[Rax] = 0x1111111111111111ull;
            machine.Gpr[Rcx] = 0x2222222222222222ull;
            machine.Gpr[Rbx] = 0xFFFFFFFFFFFFFFF0ull;
            machine.Gpr[Rsi] = 0x3333333333333333ull;
            machine.Gpr[Rdi] = 0x4444444444444444ull;
            machine.Gpr[R9] = 0x5555555555555555ull;
            machine.Gpr[R10] = 0x6666666666666666ull;
            machine.Flags = (runs & 1) != 0 ? 0x8D7 : 0x002;
            machine.Stack = reinterpret_cast<std::uint64_t>(stack);
            machine.Code = reinterpret_cast<std::uint64_t>(code);
            const auto input = machine;
            require(mprotect(protectedPage, kPage, PROT_READ | PROT_WRITE) == 0, "Cannot unprotect the 4 GiB boundary page");
            auto reference = input;
            reference.Code = reinterpret_cast<std::uint64_t>(native);
            const int nativeFault = runBoundary(reference);
            std::memset(target - 16, kFill, 64);
            std::memset(stack - 8 - 128, kSentinel, 128);
            require(mprotect(protectedPage, kPage, PROT_READ) == 0, "Cannot protect the 4 GiB boundary page");
            faults = 0;
            const int loweredFault = runBoundary(machine);
            ++runs;
            require(loweredFault == nativeFault, "4 GiB boundary masked store fault differs from the native instruction");
            if (nativeFault != 0) {
                require(faults == 1, "Masked store did not probe the upper page before the native address wrapped");
                continue;
            }
            bool touchesProtected = false;
            for (unsigned element = 0; element < elements; ++element) {
                const bool active = ((pattern >> element) & 1) != 0;
                for (unsigned byte = 0; byte < form.ElementSize; ++byte) {
                    const auto at = element * form.ElementSize + byte;
                    require(target[at] == (active ? input.Ymm[2][at] : kFill), "4 GiB boundary masked store wrote an inactive element or lost an active one");
                    touchesProtected = touchesProtected || (active && target + at >= protectedPage);
                }
            }
            for (int at = -16; at < 0; ++at)
                require(target[at] == kFill, "4 GiB boundary masked store wrote before its operand");
            for (unsigned at = 32; at < 48; ++at)
                require(target[at] == kFill, "4 GiB boundary masked store wrote past its operand");
            require(faults == (touchesProtected ? 1 : 0), "4 GiB boundary masked store stub did not fault exactly once on the 4 GiB page");
            for (unsigned at = 0; at < 128; ++at)
                require(stack[-8 - 128 + static_cast<int>(at)] == kSentinel, "4 GiB boundary masked store stub wrote into the red zone");
            require(std::memcmp(machine.Ymm, input.Ymm, sizeof(input.Ymm)) == 0, "4 GiB boundary masked store stub changed a vector register");
            require(std::memcmp(machine.Gpr, input.Gpr, sizeof(input.Gpr)) == 0, "4 GiB boundary masked store stub changed a general register");
            if (checkFlags)
                require((machine.Flags & 0x8D5) == (input.Flags & 0x8D5), "4 GiB boundary masked store stub changed the flags");
            require(machine.Stack == input.Stack, "4 GiB boundary masked store stub did not restore RSP");
        }
    }
    sigaction(SIGSEGV, &previousSegv, nullptr);
    sigaction(SIGBUS, &previousBus, nullptr);
    munmap(code, 2 * kPage);
    munmap(boundary, kBoundaryBytes);
    std::cout << runs << " 4 GiB boundary masked store executions\n";
}

void execution() {
    boundaryExecution();
    const bool checkFlags = !LoweringExecution::HostTranslatedByRosetta();
    const auto region = static_cast<std::uint8_t*>(mmap(nullptr, (kDataPages + 2) * kPage, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    require(region != MAP_FAILED, "Cannot map masked store test pages");
    auto* const code = region;
    auto* const data = region + kPage;
    protectedPage = data + kDataPages * kPage;
    struct sigaction action {};
    action.sa_sigaction = onFault;
    action.sa_flags = SA_SIGINFO;
    sigemptyset(&action.sa_mask);
    struct sigaction previousSegv {};
    struct sigaction previousBus {};
    sigaction(SIGSEGV, &action, &previousSegv);
    sigaction(SIGBUS, &action, &previousBus);
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const std::array<std::uint8_t, 6> patterns{0xFF, 0x00, 0x01, 0x80, 0x55, 0xFE};
    if (!checkFlags)
        std::cout << "skipped: masked store RFLAGS preservation check, the host is translated by Rosetta 2\n";
    std::uint64_t runs = 0;
    for (const auto& form : kForms) {
        for (const bool wide : {false, true}) {
            if (!LoweringExecution::HostExecutes(maskedStore(form, wide, 1, 2, 0, {0x07}))) {
                std::cout << "skipped: " << (wide ? "256-bit " : "128-bit ") << form.Name << " execution, the host does not execute it\n";
                continue;
            }
            const auto elements = (wide ? 32u : 16u) / form.ElementSize;
            for (std::size_t mode = 0; mode < kAddressings.size(); ++mode) {
                const auto& addressing = kAddressings[mode];
                const auto site = maskedStore(form, wide, addressing.Mask, addressing.Source, addressing.RexIndexBase, addressing.Memory);
                const auto match = matcher->Match(site.data(), site.size());
                require(match && match->Lowering == Codegen::Amd64OnlyLowering::Trampoline, "Masked store stub was not produced");
                for (const int offset : {-40, -16, -4, -2, 0, 8}) {
                    auto* const target = protectedPage + offset;
                    const bool stackBased = mode == 4;
                    auto* const stack = stackBased ? target + 8 - 0x40 : data + kDataPages / 2 * kPage;
                    auto body = match->StubBody;
                    const auto siteAddress = mode == 5 ? reinterpret_cast<std::uint64_t>(target) - site.size() : reinterpret_cast<std::uint64_t>(code);
                    Codegen::ApplyStubRelocations(body, match->Relocations, siteAddress, reinterpret_cast<std::uint64_t>(code), 0);
                    body.at(match->ReturnBranchOffset) = 0xC3;
                    require(body.size() <= kPage, "Masked store stub exceeds its code page");
                    std::memcpy(code, body.data(), body.size());
                    for (const auto pattern : patterns) {
                        Machine machine{};
                        for (unsigned reg = 0; reg < 16; ++reg)
                            for (unsigned byte = 0; byte < 32; ++byte)
                                machine.Ymm[reg][byte] = static_cast<std::uint8_t>(reg * 37 + byte * 11 + 1);
                        for (unsigned element = 0; element < 32u / form.ElementSize; ++element) {
                            const bool active = element >= elements || (pattern >> element & 1) != 0;
                            auto* lane = machine.Ymm[addressing.Mask] + element * form.ElementSize;
                            std::memset(lane, active ? 0x00 : 0xFF, form.ElementSize);
                            lane[0] = 0x01;
                            lane[form.ElementSize - 1] = active ? 0x80 : 0x7F;
                        }
                        machine.Gpr[Rax] = 0x1111111111111111ull;
                        machine.Gpr[Rcx] = 0x2222222222222222ull;
                        machine.Gpr[Rbx] = 8;
                        machine.Gpr[Rsi] = reinterpret_cast<std::uint64_t>(target) - 0x7F - 16;
                        machine.Gpr[Rdi] = reinterpret_cast<std::uint64_t>(target);
                        machine.Gpr[R9] = reinterpret_cast<std::uint64_t>(target) - 5 * 8;
                        machine.Gpr[R10] = 5;
                        if (mode == 2) {
                            machine.Gpr[Rcx] = 3;
                            machine.Gpr[Rax] = reinterpret_cast<std::uint64_t>(target) + 0x1000 - 12;
                        }
                        machine.Flags = (runs & 1) != 0 ? 0x8D7 : 0x002;
                        machine.Stack = reinterpret_cast<std::uint64_t>(stack);
                        machine.Code = reinterpret_cast<std::uint64_t>(code);
                        const auto input = machine;
                        require(mprotect(protectedPage, kPage, PROT_READ | PROT_WRITE) == 0, "Cannot unprotect the watched page");
                        std::memset(target - 16, kFill, 64);
                        std::memset(stack - 8 - 128, kSentinel, 128);
                        require(mprotect(protectedPage, kPage, PROT_READ) == 0, "Cannot protect the watched page");
                        faults = 0;
                        run(machine);
                        ++runs;
                        bool touchesProtected = false;
                        for (unsigned element = 0; element < elements; ++element) {
                            const bool active = (pattern >> element & 1) != 0;
                            for (unsigned byte = 0; byte < form.ElementSize; ++byte) {
                                const auto at = element * form.ElementSize + byte;
                                require(target[at] == (active ? input.Ymm[addressing.Source][at] : kFill), "Masked store wrote an inactive element or lost an active one");
                                touchesProtected = touchesProtected || (active && target + at >= protectedPage);
                            }
                        }
                        for (int at = -16; at < 0; ++at)
                            require(target[at] == kFill, "Masked store wrote before its operand");
                        for (unsigned at = elements * form.ElementSize; at < 48; ++at)
                            require(target[at] == kFill, "Masked store wrote past its operand");
                        require(faults == (touchesProtected ? 1 : 0), "Masked store stub did not fault exactly once on the protected page");
                        for (unsigned at = 0; at < 128; ++at)
                            require(stack[-8 - 128 + static_cast<int>(at)] == kSentinel, "Masked store stub wrote into the red zone");
                        require(std::memcmp(machine.Ymm, input.Ymm, sizeof(input.Ymm)) == 0, "Masked store stub changed a vector register");
                        require(std::memcmp(machine.Gpr, input.Gpr, sizeof(input.Gpr)) == 0, "Masked store stub changed a general register");
                        if (checkFlags && (machine.Flags & 0x8D5) != (input.Flags & 0x8D5)) {
                            char detail[256];
                            std::snprintf(detail, sizeof(detail), "Masked store stub changed the flags: %s %s, addressing %zu, offset %d, mask pattern 0x%02X, %d fault(s), flags 0x%03llX in, 0x%03llX out",
                                form.Name, wide ? "256-bit" : "128-bit", mode, offset, static_cast<unsigned>(pattern), static_cast<int>(faults),
                                static_cast<unsigned long long>(input.Flags & 0x8D5), static_cast<unsigned long long>(machine.Flags & 0x8D5));
                            throw std::runtime_error(detail);
                        }
                        require(machine.Stack == input.Stack, "Masked store stub did not restore RSP");
                    }
                }
            }
        }
    }
    sigaction(SIGSEGV, &previousSegv, nullptr);
    sigaction(SIGBUS, &previousBus, nullptr);
    munmap(region, (kDataPages + 2) * kPage);
    std::cout << runs << " masked store executions\n";
}

void halfFloatExecution() {
    const auto region = static_cast<std::uint8_t*>(mmap(nullptr, (kDataPages + 2) * kPage, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    require(region != MAP_FAILED, "Cannot map VCVTPS2PH test pages");
    auto* const code = region;
    auto* const data = region + kPage;
    protectedPage = data + kDataPages * kPage;
    struct sigaction action {};
    action.sa_sigaction = onFault;
    action.sa_flags = SA_SIGINFO;
    sigemptyset(&action.sa_mask);
    struct sigaction previousSegv {};
    struct sigaction previousBus {};
    sigaction(SIGSEGV, &action, &previousSegv);
    sigaction(SIGBUS, &action, &previousBus);
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    std::uint64_t runs = 0;
    for (const bool wide : {false, true}) {
        const auto site = halfFloatStore(wide, 10, 0, {0x07}, 0);
        if (!LoweringExecution::HostExecutes(site)) {
            std::cout << "skipped: " << (wide ? "256-bit" : "128-bit") << " VCVTPS2PH execution, the host does not execute it\n";
            continue;
        }
        const auto bytes = wide ? 16 : 8;
        const auto match = matcher->Match(site.data(), site.size());
        require(match && match->Lowering == Codegen::Amd64OnlyLowering::Trampoline, "VCVTPS2PH stub was not produced");
        for (const int offset : {-40, -bytes, -bytes + 1, -2, 0, 8}) {
            auto* const target = protectedPage + offset;
            auto* const stack = data + kDataPages / 2 * kPage;
            Machine expected{};
            for (unsigned reg = 0; reg < 16; ++reg)
                for (unsigned lane = 0; lane < 8; ++lane) {
                    const float value = static_cast<float>(reg) * 1.25f + static_cast<float>(lane) * -0.375f + 0.1f;
                    std::memcpy(expected.Ymm[reg] + lane * sizeof(value), &value, sizeof(value));
                }
            expected.Gpr[Rdi] = reinterpret_cast<std::uint64_t>(target);
            expected.Flags = (runs & 1) != 0 ? 0x8D7 : 0x002;
            expected.Stack = reinterpret_cast<std::uint64_t>(stack);
            expected.Code = reinterpret_cast<std::uint64_t>(code);
            auto machine = expected;
            require(mprotect(protectedPage, kPage, PROT_READ | PROT_WRITE) == 0, "Cannot unprotect the watched page");
            std::memset(target - 16, kFill, 64);
            auto direct = site;
            direct.push_back(0xC3);
            std::memcpy(code, direct.data(), direct.size());
            run(expected);
            std::array<std::uint8_t, 64> reference{};
            std::memcpy(reference.data(), target - 16, reference.size());
            std::memset(target - 16, kFill, 64);
            std::memset(stack - 8 - 128, kSentinel, 128);
            require(mprotect(protectedPage, kPage, PROT_READ) == 0, "Cannot protect the watched page");
            auto body = match->StubBody;
            Codegen::ApplyStubRelocations(body, match->Relocations, reinterpret_cast<std::uint64_t>(code), reinterpret_cast<std::uint64_t>(code), 0);
            body.at(match->ReturnBranchOffset) = 0xC3;
            std::memcpy(code, body.data(), body.size());
            faults = 0;
            const auto input = machine;
            run(machine);
            ++runs;
            const bool touchesProtected = target + bytes > protectedPage;
            require(std::memcmp(reference.data(), target - 16, reference.size()) == 0, "VCVTPS2PH stub stored other bytes than the instruction");
            require(faults == (touchesProtected ? 1 : 0), "VCVTPS2PH stub did not fault exactly once on the protected page");
            for (unsigned at = 0; at < 128; ++at)
                require(stack[-8 - 128 + static_cast<int>(at)] == kSentinel, "VCVTPS2PH stub wrote into the red zone");
            require(std::memcmp(machine.Ymm, input.Ymm, sizeof(input.Ymm)) == 0, "VCVTPS2PH stub changed a vector register");
            require(std::memcmp(machine.Gpr, input.Gpr, sizeof(input.Gpr)) == 0, "VCVTPS2PH stub changed a general register");
            require((machine.Flags & 0x8D5) == (input.Flags & 0x8D5), "VCVTPS2PH stub changed the flags");
            require(machine.Stack == input.Stack, "VCVTPS2PH stub did not restore RSP");
        }
    }
    sigaction(SIGSEGV, &previousSegv, nullptr);
    sigaction(SIGBUS, &previousBus, nullptr);
    munmap(region, (kDataPages + 2) * kPage);
    std::cout << runs << " VCVTPS2PH store executions\n";
}
#else
void execution() { std::cout << "Masked store execution checks require a Linux/macOS x86-64 build\n"; }
void halfFloatExecution() { std::cout << "VCVTPS2PH execution checks require a Linux/macOS x86-64 build\n"; }
#endif

}

int main() {
    try {
        decoding();
        body();
        matching();
        execution();
        halfFloatDecoding();
        halfFloatBody();
        halfFloatExecution();
        std::cout << "Masked store lowering checks passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
