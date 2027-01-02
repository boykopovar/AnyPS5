#include <codegen/IAmd64OnlyConverter.hpp>
#include <codegen/CodegenException.hpp>
#include <codegen/x86/IAmd64OnlyInstructionMatcher.hpp>
#include <codegen/x86/Sse4aLowering.hpp>
#include <codegen/x86/Sse4aOperands.hpp>
#include <codegen/x86/Sha256Operands.hpp>
#include <codegen/x86/Sha1Operands.hpp>
#include <codegen/x86/ClzeroOperands.hpp>
#include <codegen/x86/ClzeroLowering.hpp>
#include <codegen/x86/ReciprocalOperands.hpp>
#include <codegen/x86/WideStoreOperands.hpp>
#include <codegen/x86/StubBodyBuilder.hpp>
#include <codegen/x86/DecodedInstruction.hpp>
#include <codegen/x86/X64InstructionDecoder.hpp>
#include <codegen/x86/X64InstructionRewriter.hpp>
#include <codegen/IInstructionScanner.hpp>
#include "LoweringExecution.hpp"
#include <elfpatcher/general/EntryStubBuilder.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <elfpatcher/general/ProgramHeaderLayoutBuilder.hpp>
#include <elfpatcher/general/SectionHeaderTableBuilder.hpp>
#include <elfpatcher/general/SegmentFilter.hpp>
#include <elfpatcher/linux/LinuxElfPatcher.hpp>
#include <io/ByteWriter.hpp>
#include <algorithm>
#include <iterator>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <cstdint>
#if defined(__linux__) || defined(__APPLE__)
#include <sys/mman.h>
#endif
#include <functional>
#include <optional>
#include <span>
#include <vector>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

using Bytes = std::vector<std::uint8_t>;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void requireFailure(const std::function<void()>& operation, const char* message) {
    try {
        operation();
    } catch (const Codegen::CodegenException&) {
        return;
    } catch (const Domain::RelinkerException&) {
        return;
    }
    throw std::runtime_error(message);
}

Domain::FileByteOffset failureOffset(const std::function<void()>& operation, const char* message) {
    try {
        operation();
    } catch (const Codegen::CodegenException& error) {
        return error.FailureOffset;
    }
    throw std::runtime_error(message);
}

template<typename TValue>
void write(Bytes& bytes, std::size_t offset, TValue value) {
    if (offset > bytes.size() || sizeof(value) > bytes.size() - offset) throw std::runtime_error("Test fixture write is out of bounds");
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

template<typename TValue>
TValue read(const Bytes& bytes, std::size_t offset) {
    TValue value;
    if (offset > bytes.size() || sizeof(value) > bytes.size() - offset) throw std::runtime_error("Test fixture read is out of bounds");
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}

Bytes withReturn(Bytes body, const std::size_t returnBranchOffset) {
    body.at(returnBranchOffset) = 0xE9;
    for (std::size_t index = 1; index <= 4; ++index) body.at(returnBranchOffset + index) = 0;
    return body;
}

const Bytes kExtrqSite = {0x66, 0x0F, 0x78, 0xC3, 0x08, 0x28};
const Bytes kInsertqSelfSite = {0xF2, 0x0F, 0x78, 0xDB, 0x08, 0x08};
const Bytes kInsertqCrossSite = {0xF2, 0x0F, 0x78, 0xC8, 0x08, 0x00};
const Bytes kInsertqHighSite = {0xF2, 0x44, 0x0F, 0x78, 0xCC, 0x10, 0x10};
const Bytes kInsertqWordSite = {0xF2, 0x0F, 0x78, 0xDC, 0x10, 0x10};

const Bytes kExtrqBody = {
    0x66, 0x0F, 0x38, 0x00, 0x1D, 0x07, 0x00, 0x00, 0x00, 0xE9, 0x00, 0x00, 0x00, 0x00, 0xCC, 0xCC,
    0x05, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80};
const Bytes kInsertqSelfBody = {
    0x66, 0x0F, 0x38, 0x00, 0x1D, 0x07, 0x00, 0x00, 0x00, 0xE9, 0x00, 0x00, 0x00, 0x00, 0xCC, 0xCC,
    0x00, 0x00, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80};
const Bytes kInsertqCrossBody = {
    0x66, 0x0F, 0x6C, 0xC8, 0x66, 0x0F, 0x38, 0x00, 0x0D, 0x13, 0x00, 0x00, 0x00, 0xE9, 0x00, 0x00,
    0x00, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC,
    0x08, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80};
const Bytes kInsertqHighBody = {
    0x66, 0x44, 0x0F, 0x6C, 0xCC, 0x66, 0x44, 0x0F, 0x38, 0x00, 0x0D, 0x11, 0x00, 0x00, 0x00, 0xE9,
    0x00, 0x00, 0x00, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC,
    0x00, 0x01, 0x08, 0x09, 0x04, 0x05, 0x06, 0x07, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80};
const Bytes kInsertqWordBody = {
    0x66, 0x0F, 0x6C, 0xDC, 0x66, 0x0F, 0x38, 0x00, 0x1D, 0x13, 0x00, 0x00, 0x00, 0xE9, 0x00, 0x00,
    0x00, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC,
    0x00, 0x01, 0x08, 0x09, 0x04, 0x05, 0x06, 0x07, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80};

const Bytes kClzeroBody = {
    0x48, 0x8D, 0xA4, 0x24, 0x70, 0xFF, 0xFF, 0xFF, 0xF3, 0x0F, 0x7F, 0x04, 0x24, 0x51, 0x66, 0x48,
    0x0F, 0x6E, 0xC0, 0x66, 0x0F, 0xDB, 0x05, 0x35, 0x00, 0x00, 0x00, 0x66, 0x48, 0x0F, 0x7E, 0xC1,
    0x66, 0x0F, 0xEF, 0xC0, 0x66, 0x0F, 0xE7, 0x01, 0x66, 0x0F, 0xE7, 0x41, 0x10, 0x66, 0x0F, 0xE7,
    0x41, 0x20, 0x66, 0x0F, 0xE7, 0x41, 0x30, 0x59, 0xF3, 0x0F, 0x6F, 0x04, 0x24, 0x48, 0x8D, 0xA4,
    0x24, 0x90, 0x00, 0x00, 0x00, 0xE9, 0x00, 0x00, 0x00, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC,
    0xC0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

void decoderLengths() {
    const Codegen::X64InstructionDecoder decoder;
    const std::vector<Bytes> instructions = {
        kExtrqSite, kInsertqSelfSite, kInsertqCrossSite, kInsertqHighSite, kInsertqWordSite,
        {0x66, 0x0F, 0x79, 0xCA}, {0xF2, 0x0F, 0x79, 0xCA}, {0x66, 0x45, 0x0F, 0x79, 0xCA},
        {0xF3, 0x0F, 0xB8, 0xC0}, {0xCD, 0x41}, {0x0F, 0x0D, 0x08}, {0x0F, 0xC0, 0xC1}, {0x0F, 0xC3, 0x07},
        {0x66, 0x0F, 0xC4, 0xC0, 0x01}, {0xC2, 0x08, 0x00}, {0xC8, 0x10, 0x00, 0x00}, {0xF3, 0x0F, 0x2B, 0x07},
        {0xF2, 0x44, 0x0F, 0x2B, 0x4C, 0x24, 0x10}, {0x0F, 0x01, 0xFA}, {0x0F, 0xB9, 0x00},
        {0x41, 0x0F, 0xBB, 0xF7}, {0x0F, 0xBB, 0x47, 0x08},
        {0xA0, 1, 2, 3, 4, 5, 6, 7, 8}, {0x48, 0xA1, 1, 2, 3, 4, 5, 6, 7, 8}, {0xA2, 1, 2, 3, 4, 5, 6, 7, 8},
        {0x64, 0x48, 0xA3, 1, 2, 3, 4, 5, 6, 7, 8}, {0x67, 0xA1, 1, 2, 3, 4}, {0x48, 0x67, 0xA3, 1, 2, 3, 4},
        {0x0F, 0x38, 0xCB, 0xCA}, {0x45, 0x0F, 0x38, 0xCC, 0xE1}, {0x0F, 0x38, 0xCD, 0x08}, {0x0F, 0x38, 0xCB, 0x0D, 0x10, 0x00, 0x00, 0x00},
        {0x62, 0xF1, 0x75, 0x48, 0xF6, 0xC2}, {0x62, 0xF1, 0x7D, 0x48, 0xF6, 0x05, 0x10, 0x00, 0x00, 0x00}, {0x62, 0xF1, 0x6D, 0x48, 0xF6, 0x4C, 0x24, 0x01},
        {0x0F, 0x3A, 0xCC, 0xD5, 0x03}, {0x45, 0x0F, 0x3A, 0xCC, 0xE1, 0x00}, {0x0F, 0x3A, 0xCC, 0x08, 0x01}, {0x0F, 0x38, 0xC8, 0xCA}, {0x0F, 0x38, 0xC9, 0xCA}, {0x0F, 0x38, 0xCA, 0x08},
        {0x48, 0x66, 0xB8, 0x34, 0x12}, {0x66, 0x48, 0xB8, 1, 2, 3, 4, 5, 6, 7, 8}, {0x41, 0x48, 0xB8, 1, 2, 3, 4, 5, 6, 7, 8},
        {0x66, 0x48, 0x81, 0xC0, 1, 2, 3, 4}, {0x66, 0x48, 0x05, 1, 2, 3, 4}, {0x66, 0x48, 0xC7, 0xC0, 1, 2, 3, 4},
        {0x66, 0x48, 0x69, 0xC0, 1, 2, 3, 4}, {0x66, 0x48, 0x68, 1, 2, 3, 4}, {0x66, 0x48, 0xA9, 1, 2, 3, 4},
        {0x66, 0x48, 0xF7, 0xC0, 1, 2, 3, 4}, {0x66, 0x81, 0xC0, 0x34, 0x12}, {0x48, 0x66, 0x81, 0xC0, 0x34, 0x12},
        {0x66, 0x41, 0x81, 0xC0, 0x34, 0x12}, {0x66, 0xF7, 0xC0, 0x34, 0x12},
        {0x48, 0x64, 0x8B, 0x00}, {0x48, 0xF3, 0x0F, 0x2B, 0x00}, {0x48, 0x67, 0x0F, 0x01, 0xFC}, {0x48, 0x48, 0x0F, 0x01, 0xFC},
        {0x8F, 0xE8, 0x40, 0xA3, 0xC1, 0x70}, {0x8F, 0xE8, 0xF8, 0xA3, 0x4A, 0x10, 0x60}, {0x8F, 0xE8, 0xC0, 0xA3, 0xBA, 0x70, 0xFF, 0xFF, 0xFF, 0x30},
        {0x8F, 0xE9, 0x78, 0x90, 0xC1}, {0x8F, 0xEA, 0x78, 0x10, 0xC0, 1, 2, 3, 4},
        {0x8F, 0xC0}, {0x41, 0x8F, 0x07}, {0x8F, 0x05, 1, 2, 3, 4}};
    Bytes padded;
    for (const auto& instruction : instructions) {
        padded = instruction;
        padded.insert(padded.end(), 8, 0x90);
        require(decoder.Decode(padded.data(), padded.size()) == instruction.size(), "AMD-only or repaired two-byte opcode was decoded with the wrong length");
    }
    requireFailure([&] { const Bytes bare = {0x0F, 0x78, 0xC3, 0x08, 0x28}; (void)decoder.Decode(bare.data(), bare.size()); }, "0F 78 without an SSE4a prefix was accepted");
    const Bytes strayRex = {0x48, 0x64, 0x8B, 0x00, 0x90};
    const auto stray = decoder.DecodeInstruction(strayRex.data(), strayRex.size());
    require(stray.Length == 4 && stray.OpcodeOffset == 2 && stray.RexPrefix == 0 && stray.SegmentPrefix == 0x64, "A REX before a legacy prefix was kept");
    const Bytes lastRex = {0x41, 0x48, 0x8B, 0x00, 0x90};
    const auto last = decoder.DecodeInstruction(lastRex.data(), lastRex.size());
    require(last.Length == 4 && last.OpcodeOffset == 2 && last.RexPrefix == 0x48, "The REX before the opcode was not the one kept");
}

const std::vector<Bytes> kRipRelativeVectorLoads = {
    {0xC5, 0xF9, 0x6F, 0x05, 0x10, 0x00, 0x00, 0x00},
    {0xC4, 0xE2, 0x79, 0x00, 0x05, 0x10, 0x00, 0x00, 0x00},
    {0x62, 0xF1, 0xFD, 0x08, 0x6F, 0x05, 0x10, 0x00, 0x00, 0x00},
    {0x66, 0x0F, 0x38, 0x00, 0x05, 0x10, 0x00, 0x00, 0x00},
    {0x66, 0x0F, 0x3A, 0x0F, 0x05, 0x10, 0x00, 0x00, 0x00, 0x08},
    {0x8F, 0xE8, 0x78, 0xA3, 0x05, 0x10, 0x00, 0x00, 0x00, 0x30}};
const std::vector<Bytes> kRegisterVectorOperations = {
    {0xC5, 0xF9, 0x6F, 0xC1}, {0x66, 0x0F, 0x38, 0x00, 0xC1}, {0xC5, 0xF8, 0x77}, {0xC4, 0xE2, 0x79, 0x00, 0x00}};

void decoderRipRelative() {
    const Codegen::X64InstructionDecoder decoder;
    for (const auto& instruction : kRipRelativeVectorLoads) {
        const auto info = decoder.DecodeInstruction(instruction.data(), instruction.size());
        require(info.Length == instruction.size() && info.HasRipRelativeDisp && read<std::int32_t>(instruction, info.RipRelativeDispOffset) == 0x10, "VEX, EVEX, XOP or three-byte RIP-relative operand was not reported");
    }
    for (const auto& instruction : kRegisterVectorOperations)
        require(!decoder.DecodeInstruction(instruction.data(), instruction.size()).HasRipRelativeDisp, "Vector instruction without a RIP-relative operand was reported as RIP-relative");
    const Bytes ud1 = {0x0F, 0xB9, 0x05, 0x10, 0x00, 0x00, 0x00};
    const auto trap = decoder.DecodeInstruction(ud1.data(), ud1.size());
    require(trap.Length == ud1.size() && trap.FlowKind == Codegen::ControlFlowKind::Trap && trap.HasRipRelativeDisp && read<std::int32_t>(ud1, trap.RipRelativeDispOffset) == 0x10, "UD1 was not decoded as a trap with its RIP-relative operand");
}

void decoderTwoByteOpcodeLengths() {
    const Codegen::X64InstructionDecoder decoder;
    const std::vector<Bytes> instructions = {
        {0x0F, 0xA8}, {0x0F, 0xA9}, {0x0F, 0xAA}, {0x66, 0x0F, 0xA8}, {0x41, 0x0F, 0xA9},
        {0x0F, 0xAB, 0xC8}, {0x0F, 0xAB, 0x05, 0x10, 0x00, 0x00, 0x00}, {0x48, 0x0F, 0xAB, 0x44, 0x24, 0x08},
        {0x0F, 0x20, 0xC0}, {0x0F, 0x20, 0x05}, {0x0F, 0x22, 0x04}, {0x0F, 0x21, 0x45}, {0x0F, 0x23, 0x85},
        {0x66, 0x0F, 0x38, 0x20, 0x05, 0x10, 0x00, 0x00, 0x00}, {0x66, 0x0F, 0x38, 0x23, 0x44, 0x24, 0x08}};
    Bytes padded;
    for (const auto& instruction : instructions) {
        padded = instruction;
        padded.insert(padded.end(), 8, 0x90);
        require(decoder.Decode(padded.data(), padded.size()) == instruction.size(), "Two-byte opcode was decoded with operand bytes it does not have");
        require(decoder.DecodeInstruction(padded.data(), padded.size()).Length == instruction.size(), "Two-byte opcode was described with operand bytes it does not have");
    }
    const Bytes controlRegister = {0x0F, 0x20, 0x05, 0x90, 0x90, 0x90, 0x90};
    const auto control = decoder.DecodeInstruction(controlRegister.data(), controlRegister.size());
    require(control.Length == 3 && control.HasModRm && control.ModRmByte == 0x05 && !control.HasRipRelativeDisp, "MOV from a control register was reported as RIP-relative");
    const Bytes debugRegister = {0x0F, 0x23, 0x05, 0x90, 0x90, 0x90, 0x90};
    require(!decoder.DecodeInstruction(debugRegister.data(), debugRegister.size()).HasRipRelativeDisp, "MOV to a debug register was reported as RIP-relative");
    const Bytes extend = {0x66, 0x0F, 0x38, 0x20, 0x05, 0x10, 0x00, 0x00, 0x00};
    const auto extended = decoder.DecodeInstruction(extend.data(), extend.size());
    require(extended.HasRipRelativeDisp && read<std::int32_t>(extend, extended.RipRelativeDispOffset) == 0x10, "PMOVSXBW lost its RIP-relative operand");
    const Bytes bitTest = {0x0F, 0xAB, 0x05, 0x10, 0x00, 0x00, 0x00};
    const auto bts = decoder.DecodeInstruction(bitTest.data(), bitTest.size());
    require(bts.HasRipRelativeDisp && read<std::int32_t>(bitTest, bts.RipRelativeDispOffset) == 0x10, "BTS lost its RIP-relative operand");
}

void sse4aOperands() {
    requireFailure([] { const Bytes bytes = {0xF0, 0x66, 0x0F, 0x78, 0xC0, 0x08, 0x00}; (void)Codegen::DecodeSse4a(bytes.data(), bytes.size()); }, "LOCK EXTRQ was accepted");
    requireFailure([] { const Bytes bytes = {0xF2, 0xF0, 0x0F, 0x79, 0xC1}; (void)Codegen::DecodeSse4a(bytes.data(), bytes.size()); }, "LOCK INSERTQ was accepted");
    const auto check = [](const Bytes& site, const bool insertq, const int dst, const int src, const int length, const int index) {
        const auto operands = Codegen::DecodeSse4a(site.data(), site.size());
        require(operands.Insertq == insertq && !operands.RegisterForm && operands.Destination == dst && operands.Source == src && operands.Length == length && operands.Index == index, "SSE4a operands were decoded incorrectly");
    };
    check(kExtrqSite, false, 3, 3, 8, 40);
    check(kInsertqSelfSite, true, 3, 3, 8, 8);
    check(kInsertqCrossSite, true, 1, 0, 8, 0);
    check(kInsertqHighSite, true, 9, 4, 16, 16);
    check(kInsertqWordSite, true, 3, 4, 16, 16);
    const Bytes fullField = {0xF2, 0x0F, 0x78, 0xC8, 0x00, 0x00};
    require(Codegen::DecodeSse4a(fullField.data(), fullField.size()).Length == 64, "Zero length does not mean 64");
    const Bytes registerForm = {0x66, 0x45, 0x0F, 0x79, 0xCA};
    const auto decoded = Codegen::DecodeSse4a(registerForm.data(), registerForm.size());
    require(decoded.RegisterForm && !decoded.Insertq && decoded.Destination == 9 && decoded.Source == 10, "Register form operands were decoded incorrectly");
    const Bytes strayRex = {0x41, 0xF2, 0x0F, 0x79, 0xCA};
    const auto ignored = Codegen::DecodeSse4a(strayRex.data(), strayRex.size());
    require(ignored.RegisterForm && ignored.Insertq && ignored.Destination == 1 && ignored.Source == 2, "A REX before a legacy prefix was applied");
    requireFailure([] { const Bytes bytes = {0x66, 0x0F, 0x78, 0xCB, 0x08, 0x28}; (void)Codegen::DecodeSse4a(bytes.data(), bytes.size()); }, "EXTRQ with a non-zero reg field was accepted");
    requireFailure([] { const Bytes bytes = {0xF2, 0x0F, 0x78, 0x1B, 0x08, 0x08}; (void)Codegen::DecodeSse4a(bytes.data(), bytes.size()); }, "SSE4a memory operand was accepted");
    requireFailure([] { const Bytes bytes = {0xF2, 0x0F, 0x78, 0xC8, 0x20, 0x30}; (void)Codegen::DecodeSse4a(bytes.data(), bytes.size()); }, "Field beyond bit 64 was accepted");
}

void sha256Operands() {
    requireFailure([] { const Bytes bytes = {0xF0, 0x0F, 0x38, 0xCB, 0xCA}; (void)Codegen::DecodeSha256(bytes.data(), bytes.size()); }, "LOCK SHA256RNDS2 was accepted");
    requireFailure([] { const Bytes bytes = {0x2E, 0xF0, 0x0F, 0x38, 0xCC, 0x08}; (void)Codegen::DecodeSha256(bytes.data(), bytes.size()); }, "LOCK SHA256MSG1 memory form was accepted");
    const auto check = [](const Bytes& site, const Codegen::Sha256Operation operation, const int dst, const int src) {
        const auto operands = Codegen::DecodeSha256(site.data(), site.size());
        require(operands.Operation == operation && operands.Destination == dst && operands.Source == src, "SHA-256 operands were decoded incorrectly");
    };
    check({0x0F, 0x38, 0xCB, 0xCA}, Codegen::Sha256Operation::Rnds2, 1, 2);
    check({0x45, 0x0F, 0x38, 0xCC, 0xE1}, Codegen::Sha256Operation::Msg1, 12, 9);
    check({0x44, 0x0F, 0x38, 0xCD, 0xC0}, Codegen::Sha256Operation::Msg2, 8, 0);
    const Bytes memory = {0x65, 0x67, 0x44, 0x0F, 0x38, 0xCD, 0x54, 0x8C, 0xF0};
    const auto decoded = Codegen::DecodeSha256(memory.data(), memory.size());
    require(decoded.Operation == Codegen::Sha256Operation::Msg2 && decoded.Destination == 10 && decoded.Memory && decoded.Memory->Prefixes == Bytes{0x65, 0x67} && decoded.Memory->Mod == 1 && decoded.Memory->Rm == 4 && decoded.Memory->Sib == 0x8C && decoded.Memory->Displacement == -16 && decoded.Memory->StackBase, "SHA-256 memory operand was decoded incorrectly");
    const Bytes r12Base = {0x41, 0x0F, 0x38, 0xCC, 0x14, 0x24};
    require(!Codegen::DecodeSha256(r12Base.data(), r12Base.size()).Memory->StackBase, "R12 base was decoded as RSP");
    const Bytes absolute = {0x0F, 0x38, 0xCC, 0x14, 0x25, 0x78, 0x56, 0x34, 0x12};
    const auto noBase = Codegen::DecodeSha256(absolute.data(), absolute.size());
    require(!noBase.Memory->StackBase && noBase.Memory->Displacement == 0x12345678, "SIB without a base was decoded incorrectly");
    const Bytes ripRelative = {0x0F, 0x38, 0xCC, 0x15, 0x78, 0x56, 0x34, 0x12};
    const auto rip = Codegen::DecodeSha256(ripRelative.data(), ripRelative.size());
    require(rip.Destination == 2 && rip.Memory && rip.Memory->RipRelative && rip.Memory->Displacement == 0x12345678 && rip.Memory->EncodedSize == 5 && rip.Memory->InstructionLength == 8 && !noBase.Memory->RipRelative, "SHA-256 RIP-relative operand was decoded incorrectly");
    requireFailure([] { const Bytes bytes = {0x0F, 0x38, 0xCC, 0x15, 0, 0, 0, 0, 0x90}; (void)Codegen::DecodeSha256(bytes.data(), bytes.size()); }, "SHA-256 RIP-relative operand that does not end the instruction was accepted");
    requireFailure([] { const Bytes bytes = {0x0F, 0x38, 0xCC, 0x15, 0, 0, 0}; (void)Codegen::DecodeSha256(bytes.data(), bytes.size()); }, "Truncated SHA-256 RIP-relative operand was accepted");
    requireFailure([] { const Bytes bytes = {0x0F, 0x38, 0xCC, 0x54, 0x24}; (void)Codegen::DecodeSha256(bytes.data(), bytes.size()); }, "Truncated SHA-256 memory operand was accepted");
    requireFailure([] { const Bytes bytes = {0x66, 0x0F, 0x38, 0xCB, 0xCA}; (void)Codegen::DecodeSha256(bytes.data(), bytes.size()); }, "Prefixed 0F 38 CB was decoded as SHA-256");
    requireFailure([] { const Bytes bytes = {0x0F, 0x38, 0xC9, 0xCA}; (void)Codegen::DecodeSha256(bytes.data(), bytes.size()); }, "SHA-1 was decoded as SHA-256");
    check({0x41, 0x2E, 0x0F, 0x38, 0xCC, 0xCA}, Codegen::Sha256Operation::Msg1, 1, 2);
    check({0x2E, 0x41, 0x0F, 0x38, 0xCC, 0xCA}, Codegen::Sha256Operation::Msg1, 1, 10);
    const Bytes rounds = {0x0F, 0x38, 0xCB, 0xCA};
    require(Codegen::DecodedInstruction{rounds.data(), rounds.size()}.IsShaNi(), "SHA256RNDS2 is not recognised as SHA-NI");
}

void sha1Operands() {
    requireFailure([] { const Bytes bytes = {0xF0, 0x0F, 0x3A, 0xCC, 0xCA, 0x00}; (void)Codegen::DecodeSha1(bytes.data(), bytes.size()); }, "LOCK SHA1RNDS4 was accepted");
    requireFailure([] { const Bytes bytes = {0x2E, 0xF0, 0x0F, 0x38, 0xC9, 0x08}; (void)Codegen::DecodeSha1(bytes.data(), bytes.size()); }, "LOCK SHA1MSG1 memory form was accepted");
    const auto check = [](const Bytes& site, const Codegen::Sha1Operation operation, const int dst, const int src, const int function) {
        const auto operands = Codegen::DecodeSha1(site.data(), site.size());
        require(operands.Operation == operation && operands.Destination == dst && operands.Source == src && operands.Function == function, "SHA-1 operands were decoded incorrectly");
    };
    check({0x0F, 0x3A, 0xCC, 0xCA, 0x02}, Codegen::Sha1Operation::Rnds4, 1, 2, 2);
    check({0x45, 0x0F, 0x3A, 0xCC, 0xE1, 0xFF}, Codegen::Sha1Operation::Rnds4, 12, 9, 3);
    check({0x44, 0x0F, 0x38, 0xC8, 0xC0}, Codegen::Sha1Operation::Nexte, 8, 0, 0);
    check({0x0F, 0x38, 0xC9, 0xD5}, Codegen::Sha1Operation::Msg1, 2, 5, 0);
    check({0x2E, 0x41, 0x0F, 0x38, 0xCA, 0xCA}, Codegen::Sha1Operation::Msg2, 1, 10, 0);
    const Bytes memory = {0x65, 0x67, 0x44, 0x0F, 0x3A, 0xCC, 0x54, 0x8C, 0xF0, 0xFE};
    const auto decoded = Codegen::DecodeSha1(memory.data(), memory.size());
    require(decoded.Operation == Codegen::Sha1Operation::Rnds4 && decoded.Destination == 10 && decoded.Function == 2 && decoded.Memory && decoded.Memory->Prefixes == Bytes{0x65, 0x67} && decoded.Memory->Mod == 1 && decoded.Memory->Rm == 4 && decoded.Memory->Sib == 0x8C && decoded.Memory->Displacement == -16 && decoded.Memory->StackBase, "SHA-1 memory operand was decoded incorrectly");
    const auto memoryFunction = [](const Bytes& site, const int dst, const std::int32_t displacement, const int function) {
        const auto operands = Codegen::DecodeSha1(site.data(), site.size());
        require(operands.Operation == Codegen::Sha1Operation::Rnds4 && operands.Destination == dst && operands.Memory && !operands.Memory->StackBase && operands.Memory->Displacement == displacement && operands.Function == function, "SHA1RNDS4 immediate was not read after its memory operand");
    };
    memoryFunction({0x0F, 0x3A, 0xCC, 0x08, 0x03}, 1, 0, 3);
    memoryFunction({0x0F, 0x3A, 0xCC, 0x50, 0x02, 0x01}, 2, 2, 1);
    memoryFunction({0x0F, 0x3A, 0xCC, 0x91, 0x78, 0x56, 0x34, 0x12, 0x01}, 2, 0x12345678, 1);
    memoryFunction({0x41, 0x0F, 0x3A, 0xCC, 0x14, 0x24, 0x02}, 2, 0, 2);
    memoryFunction({0x0F, 0x3A, 0xCC, 0x14, 0x25, 0x78, 0x56, 0x34, 0x12, 0x03}, 2, 0x12345678, 3);
    const Bytes message = {0x0F, 0x38, 0xC9, 0x08};
    const auto decodedMessage = Codegen::DecodeSha1(message.data(), message.size());
    require(decodedMessage.Operation == Codegen::Sha1Operation::Msg1 && decodedMessage.Destination == 1 && decodedMessage.Memory && decodedMessage.Memory->Mod == 0 && decodedMessage.Memory->Rm == 0, "SHA1MSG1 memory operand was decoded incorrectly");
    const Bytes ripMessage = {0x0F, 0x38, 0xC9, 0x15, 0x10, 0x00, 0x00, 0x00};
    const auto ripDecoded = Codegen::DecodeSha1(ripMessage.data(), ripMessage.size());
    require(ripDecoded.Operation == Codegen::Sha1Operation::Msg1 && ripDecoded.Destination == 2 && ripDecoded.Memory && ripDecoded.Memory->RipRelative && ripDecoded.Memory->Displacement == 0x10 && ripDecoded.Memory->InstructionLength == 8, "SHA-1 RIP-relative operand was decoded incorrectly");
    const Bytes ripRounds = {0x0F, 0x3A, 0xCC, 0x15, 0xF0, 0xFF, 0xFF, 0xFF, 0x03};
    const auto ripRoundsDecoded = Codegen::DecodeSha1(ripRounds.data(), ripRounds.size());
    require(ripRoundsDecoded.Operation == Codegen::Sha1Operation::Rnds4 && ripRoundsDecoded.Function == 3 && ripRoundsDecoded.Memory && ripRoundsDecoded.Memory->RipRelative && ripRoundsDecoded.Memory->Displacement == -16 && ripRoundsDecoded.Memory->InstructionLength == 9, "SHA1RNDS4 RIP-relative operand was decoded incorrectly");
    requireFailure([] { const Bytes bytes = {0x0F, 0x38, 0xC9, 0x15, 0, 0, 0, 0, 0x90}; (void)Codegen::DecodeSha1(bytes.data(), bytes.size()); }, "SHA-1 RIP-relative operand that does not end the instruction was accepted");
    requireFailure([] { const Bytes bytes = {0x0F, 0x3A, 0xCC, 0x15, 0, 0, 0, 0, 0x00, 0x90}; (void)Codegen::DecodeSha1(bytes.data(), bytes.size()); }, "SHA1RNDS4 RIP-relative operand that does not end the instruction was accepted");
    requireFailure([] { const Bytes bytes = {0x0F, 0x38, 0xC9, 0x54, 0x24}; (void)Codegen::DecodeSha1(bytes.data(), bytes.size()); }, "Truncated SHA-1 memory operand was accepted");
    requireFailure([] { const Bytes bytes = {0x0F, 0x3A, 0xCC, 0xCA}; (void)Codegen::DecodeSha1(bytes.data(), bytes.size()); }, "SHA1RNDS4 without its immediate was accepted");
    requireFailure([] { const Bytes bytes = {0x0F, 0x3A, 0xCC, 0x50, 0x02}; (void)Codegen::DecodeSha1(bytes.data(), bytes.size()); }, "SHA1RNDS4 memory form without its immediate was accepted");
    requireFailure([] { const Bytes bytes = {0x66, 0x0F, 0x38, 0xC8, 0xCA}; (void)Codegen::DecodeSha1(bytes.data(), bytes.size()); }, "Prefixed 0F 38 C8 was decoded as SHA-1");
    requireFailure([] { const Bytes bytes = {0x0F, 0x38, 0xCC, 0xCA}; (void)Codegen::DecodeSha1(bytes.data(), bytes.size()); }, "SHA-256 was decoded as SHA-1");
    const Bytes prefixedRounds = {0x66, 0x0F, 0x3A, 0xCC, 0xCA, 0x00};
    require(!Codegen::DecodedInstruction{prefixedRounds.data(), prefixedRounds.size()}.IsSha1(), "66-prefixed 0F 3A CC was recognised as SHA-1");
}

void clzeroOperands() {
    const auto decode = [](const Bytes& bytes) { return Codegen::DecodeClzero(bytes.data(), bytes.size()); };
    require(!decode({0x0F, 0x01, 0xFC}).AddressSize32 && decode({0x67, 0x0F, 0x01, 0xFC}).AddressSize32, "CLZERO address size was decoded incorrectly");
    require(!decode({0x3E, 0x48, 0x0F, 0x01, 0xFC}).AddressSize32, "CLZERO with a DS override and REX was not decoded");
    requireFailure([&] { (void)decode({0xF0, 0x0F, 0x01, 0xFC}); }, "LOCK CLZERO was accepted");
    requireFailure([&] { (void)decode({0x64, 0x0F, 0x01, 0xFC}); }, "FS-relative CLZERO was accepted");
    requireFailure([&] { (void)decode({0x65, 0x0F, 0x01, 0xFC}); }, "GS-relative CLZERO was accepted");
    Bytes overlong(13, 0x2E);
    overlong.insert(overlong.end(), {0x0F, 0x01, 0xFC});
    requireFailure([&] { (void)decode(overlong); }, "CLZERO longer than 15 bytes was accepted");
}

void matcherSubstitutions() {
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher();
    const auto match = [&](const Bytes& bytes) { return matcher->Match(bytes.data(), bytes.size()); };
    const auto movntss = match({0xF3, 0x0F, 0x2B, 0x07});
    require(movntss && movntss->Lowering == Codegen::Amd64OnlyLowering::InPlace && movntss->ReplacementBytes == Bytes{0xF3, 0x0F, 0x11, 0x07} && movntss->InstructionName == "MOVNTSS", "MOVNTSS was not rewritten to MOVSS");
    const auto movntsd = match({0xF2, 0x44, 0x0F, 0x2B, 0x4C, 0x24, 0x10});
    require(movntsd && movntsd->Lowering == Codegen::Amd64OnlyLowering::InPlace && movntsd->ReplacementBytes == Bytes{0xF2, 0x44, 0x0F, 0x11, 0x4C, 0x24, 0x10} && movntsd->InstructionName == "MOVNTSD", "MOVNTSD was not rewritten to MOVSD");
    requireFailure([&] { (void)match({0xF3, 0x0F, 0x2B, 0xC1}); }, "MOVNTSS with a register operand was accepted");
    const auto movntssDisplacement = match({0xF3, 0x0F, 0x2B, 0x47, 0xF0});
    require(movntssDisplacement && movntssDisplacement->ReplacementBytes == Bytes{0xF3, 0x0F, 0x11, 0x47, 0xF0}, "MOVNTSS displacement byte was treated as a LOCK prefix");
    const auto monitorx = match({0x0F, 0x01, 0xFA});
    require(monitorx && monitorx->Lowering == Codegen::Amd64OnlyLowering::InPlace && monitorx->ReplacementBytes == Bytes{0x0F, 0x1F, 0x00} && monitorx->InstructionName == "MONITORX", "MONITORX was not replaced by a NOP");
    const auto mwaitx = match({0x0F, 0x01, 0xFB});
    require(mwaitx && mwaitx->Lowering == Codegen::Amd64OnlyLowering::InPlace && mwaitx->ReplacementBytes == Bytes{0xF3, 0x90, 0x90} && mwaitx->InstructionName == "MWAITX", "MWAITX was not replaced by PAUSE");
    const auto prefixedMonitorx = match({0x67, 0x0F, 0x01, 0xFA});
    require(prefixedMonitorx && prefixedMonitorx->ReplacementBytes == Bytes{0x0F, 0x1F, 0x40, 0x00}, "Prefixed MONITORX was not padded to its length");
    const auto prefixedMwaitx = match({0x2E, 0x41, 0x0F, 0x01, 0xFB});
    require(prefixedMwaitx && prefixedMwaitx->ReplacementBytes == Bytes{0xF3, 0x90, 0x0F, 0x1F, 0x00}, "Prefixed MWAITX was not padded to its length");
    Bytes longMonitorx(5, 0x2E);
    longMonitorx.insert(longMonitorx.end(), {0x0F, 0x01, 0xFA});
    const auto paddedMonitorx = match(longMonitorx);
    require(paddedMonitorx && paddedMonitorx->ReplacementBytes == Bytes{0x0F, 0x1F, 0x80, 0x00, 0x00, 0x00, 0x00, 0x90}, "8-byte MONITORX was not padded with two NOPs");
    Bytes longestMwaitx(12, 0x2E);
    longestMwaitx.insert(longestMwaitx.end(), {0x0F, 0x01, 0xFB});
    const auto paddedMwaitx = match(longestMwaitx);
    require(paddedMwaitx && paddedMwaitx->ReplacementBytes == Bytes{0xF3, 0x90, 0x0F, 0x1F, 0x80, 0x00, 0x00, 0x00, 0x00, 0x66, 0x0F, 0x1F, 0x44, 0x00, 0x00}, "15-byte MWAITX was not padded to its length");
    const auto lockedMwaitx = match({0xF0, 0x0F, 0x01, 0xFB});
    require(lockedMwaitx && lockedMwaitx->Lowering == Codegen::Amd64OnlyLowering::Unsupported, "LOCK MWAITX was replaced instead of failing");
    Bytes overlongMonitorx(13, 0x2E);
    overlongMonitorx.insert(overlongMonitorx.end(), {0x0F, 0x01, 0xFA});
    const auto overlong = match(overlongMonitorx);
    require(overlong && overlong->Lowering == Codegen::Amd64OnlyLowering::Unsupported, "MONITORX longer than 15 bytes was replaced instead of failing");
    const auto clzero = match({0x0F, 0x01, 0xFC});
    require(clzero && clzero->Lowering == Codegen::Amd64OnlyLowering::Trampoline && clzero->InstructionName == "CLZERO", "CLZERO was not lowered through a stub");
    for (const std::uint8_t prefix : {std::uint8_t{0x66}, std::uint8_t{0xF2}, std::uint8_t{0xF3}}) {
        const auto prefixedClzero = match({prefix, 0x0F, 0x01, 0xFC});
        require(prefixedClzero && prefixedClzero->Lowering == Codegen::Amd64OnlyLowering::Unsupported, "CLZERO with a 66, F2 or F3 prefix was not reported as unsupported");
    }
    const auto rdpru = match({0x0F, 0x01, 0xFD});
    require(rdpru && rdpru->Lowering == Codegen::Amd64OnlyLowering::Trampoline && rdpru->InstructionName == "RDPRU" && rdpru->StubBody.size() == 40 && rdpru->ReturnBranchOffset == 35 && rdpru->Relocations.empty(), "RDPRU was not lowered through a runtime-checked stub");
    require(Bytes(rdpru->StubBody.begin(), rdpru->StubBody.begin() + 35) == Bytes{0x48, 0x8D, 0xA4, 0x24, 0x70, 0xFF, 0xFF, 0xFF, 0x9C, 0x85, 0xC9, 0x74, 0x0B, 0x83, 0xF9, 0x01, 0x74, 0x06, 0x31, 0xC0, 0x31, 0xD2, 0xEB, 0x02, 0x0F, 0x31, 0x9D, 0x48, 0x8D, 0xA4, 0x24, 0x90, 0x00, 0x00, 0x00}, "RDPRU stub does not frame the red zone or dispatch ECX to TSC or zero");
    const auto mcommit = match({0xF3, 0x0F, 0x01, 0xFA});
    require(mcommit && mcommit->Lowering == Codegen::Amd64OnlyLowering::InPlace && mcommit->InstructionName == "MCOMMIT" && mcommit->ReplacementBytes == Bytes{0xF9, 0x0F, 0x1F, 0x00}, "MCOMMIT was not replaced by STC plus NOP");
    const auto prefixedMcommit = match({0x2E, 0xF3, 0x0F, 0x01, 0xFA});
    require(prefixedMcommit && prefixedMcommit->Lowering == Codegen::Amd64OnlyLowering::InPlace && prefixedMcommit->ReplacementBytes == Bytes{0xF9, 0x0F, 0x1F, 0x40, 0x00}, "Prefixed MCOMMIT was not padded to its length");
    const auto lockedMcommit = match({0xF0, 0xF3, 0x0F, 0x01, 0xFA});
    require(lockedMcommit && lockedMcommit->Lowering == Codegen::Amd64OnlyLowering::Unsupported, "LOCK MCOMMIT was replaced instead of failing");
    const auto lockedRdpru = match({0xF0, 0x0F, 0x01, 0xFD});
    require(lockedRdpru && lockedRdpru->Lowering == Codegen::Amd64OnlyLowering::Unsupported, "LOCK RDPRU was replaced instead of failing");
    const auto registerForm = match({0x66, 0x0F, 0x79, 0xCA});
    require(registerForm && registerForm->Lowering == Codegen::Amd64OnlyLowering::Trampoline && registerForm->InstructionName == "EXTRQ register form", "EXTRQ register form was not lowered through a stub");
    const auto insertqRegisterForm = match({0xF2, 0x0F, 0x79, 0xCA});
    require(insertqRegisterForm && insertqRegisterForm->Lowering == Codegen::Amd64OnlyLowering::Trampoline && insertqRegisterForm->InstructionName == "INSERTQ register form", "INSERTQ register form was not lowered through a stub");
    require(!match({0x66, 0x0F, 0x2B, 0x07}) && !match({0x0F, 0x2B, 0x07}) && !match({0x48, 0x8B, 0x05, 0, 0, 0, 0}), "Ordinary instruction was matched");
    for (const auto& [bytes, name] : {std::pair{Bytes{0x0F, 0x38, 0xCB, 0xCA}, "SHA256RNDS2"}, {Bytes{0x0F, 0x38, 0xCC, 0xCA}, "SHA256MSG1"}, {Bytes{0x45, 0x0F, 0x38, 0xCD, 0xE1}, "SHA256MSG2"}}) {
        const auto sha256 = match(bytes);
        require(sha256 && sha256->Lowering == Codegen::Amd64OnlyLowering::Trampoline && sha256->InstructionName == name, "SHA-256 instruction was not lowered through a stub");
    }
    for (const auto& [bytes, name] : {std::pair{Bytes{0x0F, 0x3A, 0xCC, 0xCA, 0x01}, "SHA1RNDS4"}, {Bytes{0x0F, 0x38, 0xC8, 0xCA}, "SHA1NEXTE"}, {Bytes{0x0F, 0x38, 0xC9, 0xCA}, "SHA1MSG1"}, {Bytes{0x45, 0x0F, 0x38, 0xCA, 0xE1}, "SHA1MSG2"}}) {
        const auto sha1 = match(bytes);
        require(sha1 && sha1->Lowering == Codegen::Amd64OnlyLowering::Trampoline && sha1->InstructionName == name, "SHA-1 instruction was not lowered through a stub");
    }
    for (const auto& [bytes, name] : {std::pair{Bytes{0x0F, 0x3A, 0xCC, 0x08, 0x01}, "SHA1RNDS4"}, {Bytes{0x0F, 0x38, 0xC8, 0x48, 0x10}, "SHA1NEXTE"}, {Bytes{0x0F, 0x38, 0xC9, 0x4C, 0x24, 0x18}, "SHA1MSG1"}, {Bytes{0x45, 0x0F, 0x38, 0xCA, 0x21}, "SHA1MSG2"}}) {
        const auto sha1 = match(bytes);
        require(sha1 && sha1->Lowering == Codegen::Amd64OnlyLowering::Trampoline && sha1->InstructionName == name, "SHA-1 memory form was not lowered through a stub");
    }
    const auto stackMessage = match({0x0F, 0x38, 0xC9, 0x4C, 0x24, 0x18});
    require(stackMessage && stackMessage->StubBody.size() > 22 && Bytes(stackMessage->StubBody.begin() + 13, stackMessage->StubBody.begin() + 22) == Bytes{0xF3, 0x0F, 0x6F, 0x84, 0x24, 0xA8, 0x00, 0x00, 0x00}, "SHA-1 stack operand was not loaded past the spilled scratch register");
    const auto stub = match(kInsertqHighSite);
    require(stub && stub->Lowering == Codegen::Amd64OnlyLowering::Trampoline && stub->StubBody == kInsertqHighBody && stub->ReturnBranchOffset == 15 && stub->InstructionName == "INSERTQ", "INSERTQ was not lowered through a stub");
    const auto topAligned = match({0x66, 0x0F, 0x78, 0xC3, 0x18, 0x28});
    require(topAligned && topAligned->Lowering == Codegen::Amd64OnlyLowering::Trampoline && topAligned->InstructionName == "EXTRQ", "Top-aligned EXTRQ was not lowered through a stub");
}

void goldenBodies() {
    const Codegen::Sse4aLowering lowering;
    const auto outOfLine = [&](const Bytes& site, const Bytes& expected, const std::size_t returnBranchOffset) {
        const auto operands = Codegen::DecodeSse4a(site.data(), site.size());
        require(!lowering.LowerInPlace(operands, site.size()).has_value(), "Demon's Souls site unexpectedly qualified for an in-place lowering");
        const auto body = lowering.LowerOutOfLine(operands);
        require(body.ReturnBranchOffset == returnBranchOffset, "Stub return branch is at the wrong offset");
        require(body.Bytes == expected, "Stub body differs from the golden encoding");
    };
    outOfLine(kExtrqSite, kExtrqBody, 9);
    outOfLine(kInsertqSelfSite, kInsertqSelfBody, 9);
    outOfLine(kInsertqCrossSite, kInsertqCrossBody, 13);
    outOfLine(kInsertqHighSite, kInsertqHighBody, 15);
    outOfLine(kInsertqWordSite, kInsertqWordBody, 13);
    const auto inPlace = [&](const Bytes& site, const Bytes& expected) {
        const auto operands = Codegen::DecodeSse4a(site.data(), site.size());
        const auto sequence = lowering.LowerInPlace(operands, site.size());
        require(sequence.has_value() && *sequence == expected, "In-place lowering differs from the golden encoding");
    };
    inPlace({0xF2, 0x0F, 0x78, 0xC8, 0x00, 0x00}, {0xF3, 0x0F, 0x7E, 0xC8, 0x66, 0x90});
    inPlace({0xF2, 0x0F, 0x78, 0xDB, 0x08, 0x00}, {0xF3, 0x0F, 0x7E, 0xDB, 0x66, 0x90});
    inPlace({0x66, 0x0F, 0x78, 0xC3, 0x00, 0x00}, {0xF3, 0x0F, 0x7E, 0xDB, 0x66, 0x90});
    for (const auto& site : {Bytes{0x66, 0x0F, 0x78, 0xC3, 0x18, 0x28}, Bytes{0x66, 0x0F, 0x78, 0xC3, 0x08, 0x00}, Bytes{0xF2, 0x0F, 0x78, 0xC8, 0x20, 0x00}, Bytes{0xF2, 0x45, 0x0F, 0x78, 0xC8, 0x10, 0x00}}) {
        const auto operands = Codegen::DecodeSse4a(site.data(), site.size());
        require(!lowering.LowerInPlace(operands, site.size()).has_value(), "SSE4a site was lowered in place without zeroing dst[127:64]");
    }
    const Bytes clzeroSite = {0x0F, 0x01, 0xFC};
    const auto clzero = Codegen::ClzeroLowering{}.LowerOutOfLine(Codegen::DecodeClzero(clzeroSite.data(), clzeroSite.size()));
    require(clzero.Bytes == kClzeroBody && clzero.ReturnBranchOffset == 69, "CLZERO stub differs from the golden encoding");
    const auto highRegisters = Codegen::DecodeSse4a(kInsertqHighSite.data(), kInsertqHighSite.size());
    const auto generic = lowering.LowerOutOfLine(Codegen::Sse4aOperands{true, false, 9, 4, 5, 3});
    require(generic.Bytes[0] == 0x48 && generic.Bytes.size() % 16 == 0 && generic.ReturnBranchOffset < generic.Bytes.size(), "Generic INSERTQ body does not start with the red-zone skip");
    (void)highRegisters;
    const auto insertqRegisterForm = lowering.LowerOutOfLine(Codegen::Sse4aOperands{true, true, 1, 2, 0, 0});
    require(insertqRegisterForm.Bytes[0] == 0x48 && insertqRegisterForm.Bytes.size() % 16 == 0 && insertqRegisterForm.ReturnBranchOffset < insertqRegisterForm.Bytes.size(), "INSERTQ register form body does not start with the red-zone skip");
}

void ripRelativeBodies() {
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher();
    const auto relocated = [](const Codegen::Amd64OnlyMatch& match, const std::size_t displacementOffset, const std::size_t instructionEnd, const std::int64_t siteTarget) {
        return match.Relocations.size() == 1 && match.Relocations[0].DisplacementOffset == displacementOffset && match.Relocations[0].InstructionEnd == instructionEnd && match.Relocations[0].SiteTarget == siteTarget;
    };
    const Bytes message = {0x0F, 0x38, 0xCC, 0x15, 0x78, 0x56, 0x34, 0x12};
    const auto sha256 = matcher->Match(message.data(), message.size());
    require(sha256 && sha256->StubBody.size() > 21 && Bytes(sha256->StubBody.begin() + 13, sha256->StubBody.begin() + 21) == Bytes{0xF3, 0x0F, 0x6F, 0x0D, 0x00, 0x00, 0x00, 0x00}, "SHA-256 RIP-relative operand was not reloaded through a RIP-relative MOVDQU");
    require(relocated(*sha256, 17, 21, 8 + 0x12345678), "SHA-256 RIP-relative operand has the wrong relocation");
    const Bytes prefixed = {0x65, 0x67, 0x0F, 0x38, 0xCC, 0x15, 0x78, 0x56, 0x34, 0x12};
    const auto segmentOverride = matcher->Match(prefixed.data(), prefixed.size());
    require(segmentOverride && segmentOverride->StubBody.size() > 23 && Bytes(segmentOverride->StubBody.begin() + 13, segmentOverride->StubBody.begin() + 23) == Bytes{0x65, 0x67, 0xF3, 0x0F, 0x6F, 0x0D, 0x00, 0x00, 0x00, 0x00}, "RIP-relative reload lost the segment or address-size prefix");
    require(relocated(*segmentOverride, 19, 23, 10 + 0x12345678), "Prefixed RIP-relative operand has the wrong relocation");
    const Bytes rounds = {0x0F, 0x3A, 0xCC, 0x15, 0xF0, 0xFF, 0xFF, 0xFF, 0x03};
    const auto sha1 = matcher->Match(rounds.data(), rounds.size());
    require(sha1 && sha1->StubBody.size() > 21 && Bytes(sha1->StubBody.begin() + 13, sha1->StubBody.begin() + 21) == Bytes{0xF3, 0x0F, 0x6F, 0x05, 0x00, 0x00, 0x00, 0x00}, "SHA1RNDS4 RIP-relative operand was not reloaded through a RIP-relative MOVDQU");
    require(relocated(*sha1, 17, 21, 9 - 16), "SHA1RNDS4 RIP-relative operand does not count its immediate");
    const Bytes extrq = {0x66, 0x0F, 0x79, 0xCA};
    const Bytes followers = {0x90, 0x48, 0x8D, 0x05, 0x10, 0x00, 0x00, 0x00};
    const auto moved = matcher->Match(extrq.data(), extrq.size(), followers);
    require(moved && moved->ReturnBranchOffset >= followers.size(), "EXTRQ with followers was not lowered through a stub");
    const auto start = moved->ReturnBranchOffset - followers.size();
    require(Bytes(moved->StubBody.begin() + static_cast<std::ptrdiff_t>(start), moved->StubBody.begin() + static_cast<std::ptrdiff_t>(moved->ReturnBranchOffset)) == Bytes{0x90, 0x48, 0x8D, 0x05, 0x00, 0x00, 0x00, 0x00}, "Moved RIP-relative LEA was not copied with a cleared displacement");
    require(relocated(*moved, start + 4, start + 8, 4 + 8 + 0x10), "Moved RIP-relative LEA has the wrong relocation");
    const std::vector<std::span<const std::uint8_t>> sequence = {extrq, message};
    const auto pair = matcher->MatchSequence(sequence, {});
    require(pair && pair->Relocations.size() == 1 && pair->Relocations[0].SiteTarget == 4 + 8 + 0x12345678, "RIP-relative operand in a sequence is not relative to the site start");
}

void stubRelocations() {
    Bytes body(8, 0xCC);
    const std::vector<Codegen::StubRelocation> relocations = {{2, 6, 0x1040}};
    Codegen::ApplyStubRelocations(body, relocations, 0x401000, 0x400F00, 0);
    require(read<std::int32_t>(body, 2) == 0x401000 + 0x1040 - (0x400F00 + 6) && body[0] == 0xCC && body[6] == 0xCC, "Stub relocation was not resolved against the site address");
    Codegen::ApplyStubRelocations(body, relocations, 0x1000, 0x7FFF0000, 0);
    require(read<std::int32_t>(body, 2) == 0x1000 + 0x1040 - (0x7FFF0000 + 6), "Stub placed above its site was not relocated backwards");
    requireFailure([&] { Codegen::ApplyStubRelocations(body, relocations, 0x1000, 0x1000 + 0x90000000ull, 0); }, "RIP-relative operand beyond rel32 range was accepted");
    const std::vector<Codegen::StubRelocation> outside = {{6, 10, 0}};
    requireFailure([&] { Codegen::ApplyStubRelocations(body, outside, 0x1000, 0x2000, 0); }, "Stub relocation outside the body was accepted");
    const std::vector<Codegen::StubRelocation> narrow = {{4, 6, 0}};
    requireFailure([&] { Codegen::ApplyStubRelocations(body, narrow, 0x1000, 0x2000, 0); }, "Stub relocation narrower than a displacement was accepted");
}

void eipRelativeStubRelocations() {
    const Bytes lea = {0x67, 0x48, 0x8D, 0x05, 0x00, 0x00, 0x00, 0x80};
    const Bytes sha = {0x65, 0x67, 0x0F, 0x38, 0xCC, 0x15, 0x00, 0x00, 0x00, 0x80};
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher();
    auto loweredSha = matcher->Match(sha.data(), sha.size());
    require(loweredSha && loweredSha->Relocations.size() == 1, "EIP-relative SHA operand has no relocation");
    Codegen::StubBodyBuilder moved;
    moved.Move(lea, 4);
    auto movedBody = moved.Finish();
    Codegen::StubBodyBuilder rewritten;
    rewritten.RipRelative(lea, 4, static_cast<std::int64_t>(lea.size()) - 0x80000000ll);
    auto rewrittenBody = rewritten.Finish();
    const auto check = [](Bytes body, const std::vector<Codegen::StubRelocation>& relocations, const std::size_t originalLength) {
        for (const std::uint64_t site : {0x1000ull, 0x100000000ull, 0x7FFF00000000ull}) {
            for (const std::uint64_t distance : {0x100ull, 0x90000000ull}) {
                const auto stub = site + distance;
                Codegen::ApplyStubRelocations(body, relocations, site, stub, 0);
                const auto& relocation = relocations.front();
                const auto actual = static_cast<std::uint32_t>(stub + relocation.InstructionEnd + read<std::int32_t>(body, relocation.DisplacementOffset));
                const auto expected = static_cast<std::uint32_t>(site + originalLength - 0x80000000ull);
                require(actual == expected, "EIP-relative relocation changed the effective address");
            }
        }
    };
    check(loweredSha->StubBody, loweredSha->Relocations, sha.size());
    check(movedBody.Bytes, movedBody.Relocations, lea.size());
    check(rewrittenBody.Bytes, rewrittenBody.Relocations, lea.size());
    const Bytes ripLea = {0x48, 0x8D, 0x05, 0x67, 0x00, 0x00, 0x80};
    Codegen::StubBodyBuilder rip;
    rip.Move(ripLea, 3);
    auto ripBody = rip.Finish();
    requireFailure([&] { Codegen::ApplyStubRelocations(ripBody.Bytes, ripBody.Relocations, 0x100000000ull, 0x100000100ull, 0); }, "A displacement byte was mistaken for an address-size prefix");
    Codegen::StubBodyBuilder ripRewritten;
    ripRewritten.RipRelative(ripLea, 3, static_cast<std::int64_t>(ripLea.size()) - 0x80000000ll);
    auto ripRewrittenBody = ripRewritten.Finish();
    requireFailure([&] { Codegen::ApplyStubRelocations(ripRewrittenBody.Bytes, ripRewrittenBody.Relocations, 0x100000000ull, 0x100000100ull, 0); }, "A rewritten RIP-relative operand wrapped at 32 bits");
    const Bytes ripSha = {0x65, 0x0F, 0x38, 0xCC, 0x15, 0x00, 0x00, 0x00, 0x80};
    auto loweredRipSha = matcher->Match(ripSha.data(), ripSha.size());
    require(loweredRipSha && loweredRipSha->Relocations.size() == 1, "RIP-relative SHA operand has no relocation");
    requireFailure([&] { Codegen::ApplyStubRelocations(loweredRipSha->StubBody, loweredRipSha->Relocations, 0x100000000ull, 0x100000100ull, 0); }, "A reloaded RIP-relative SHA operand wrapped at 32 bits");
    const Bytes branch = {0x67, 0xE9, 0x00, 0x00, 0x00, 0x80};
    const Codegen::X64InstructionDecoder decoder;
    Codegen::StubBodyBuilder jumped;
    jumped.MoveControlFlow(branch, decoder.DecodeInstruction(branch.data(), branch.size()));
    auto jumpBody = jumped.Finish();
    requireFailure([&] { Codegen::ApplyStubRelocations(jumpBody.Bytes, jumpBody.Relocations, 0x100000000ull, 0x100000100ull, 0); }, "Address-size prefix incorrectly allowed a direct branch to wrap at 32 bits");
}

Bytes segmentFixture() {
    Bytes file(0x300, 0xCC);
    const Bytes text = {
        0xF3, 0x0F, 0xB8, 0xC0,
        0xCD, 0x41,
        0xEB, 0x07,
        0xF2, 0x44, 0x0F, 0x78, 0xCC, 0x10, 0x10,
        0xF3, 0x0F, 0x2B, 0x07,
        0xC3};
    std::copy(text.begin(), text.end(), file.begin() + 0x200);
    return file;
}

Domain::ProgramHeader segmentHeader(const std::uint64_t size) {
    return {1, 5, 0x200, 0x1000, 0, size, size, 16};
}

void converterSegment() {
    const auto converter = Codegen::MakeAmd64OnlyConverter();
    const auto file = segmentFixture();
    const auto result = converter->Convert(file, {segmentHeader(20)});
    require(result.ReplacedCount == 1 && result.Reports.size() == 2 && result.Trampolines.size() == 1, "Converter did not classify the segment's AMD-only instructions");
    const auto& site = result.Trampolines[0];
    require(site.Offset == 0x208 && site.Address == 0x1008 && site.Length == 7 && site.OriginalBytes == kInsertqHighSite && site.Body == kInsertqHighBody && site.ReturnBranchOffset == 15, "Trampoline site was recorded incorrectly");
    require(result.Reports[0].InstructionName == "INSERTQ" && result.Reports[0].Offset == 0x208 && result.Reports[0].Lowering == Codegen::Amd64OnlyLowering::Trampoline && result.Reports[0].ReplacementLength == 48, "Trampoline report is wrong");
    require(result.Reports[1].InstructionName == "MOVNTSS" && result.Reports[1].Offset == 0x20F && result.Reports[1].Lowering == Codegen::Amd64OnlyLowering::InPlace && result.Reports[1].ReplacementLength == 4, "In-place report is wrong");
    auto expected = file;
    expected[0x211] = 0x11;
    require(result.Bytes == expected, "Converter changed bytes other than the MOVNTSS opcode");
    const auto untouched = converter->Convert(Bytes(0x300, 0x90), {segmentHeader(0x100)});
    require(untouched.ReplacedCount == 0 && untouched.Trampolines.empty() && untouched.Reports.empty() && untouched.Bytes == Bytes(0x300, 0x90), "Segment without AMD-only instructions was changed");
    auto branchInside = file;
    branchInside[0x207] = 0x02;
    requireFailure([&] { (void)converter->Convert(branchInside, {segmentHeader(20)}); }, "Branch into an AMD-only instruction was accepted");
    auto lockedRdpru = file;
    lockedRdpru[0x20F] = 0xF0;
    lockedRdpru[0x210] = 0x0F;
    lockedRdpru[0x211] = 0x01;
    lockedRdpru[0x212] = 0xFD;
    requireFailure([&] { (void)converter->Convert(lockedRdpru, {segmentHeader(20)}); }, "LOCK RDPRU was accepted");
    for (const Bytes& instruction : {Bytes{0xF0, 0xF3, 0x0F, 0x2B, 0x07}, Bytes{0xF3, 0xF0, 0x0F, 0x2B, 0x07},
                                     Bytes{0xF0, 0xF2, 0x0F, 0x2B, 0x07}, Bytes{0xF2, 0xF0, 0x0F, 0x2B, 0x07}}) {
        auto lockedMovnts = file;
        std::copy(instruction.begin(), instruction.end(), lockedMovnts.begin() + 0x20F);
        lockedMovnts[0x214] = 0xC3;
        require(failureOffset([&] { (void)converter->Convert(lockedMovnts, {segmentHeader(21)}); }, "LOCK MOVNTSS/MOVNTSD was accepted") == 0x20F, "LOCK MOVNTSS/MOVNTSD failure does not carry the file offset");
    }
    auto registerForm = file;
    const Bytes extrqRegister = {0x66, 0x0F, 0x79, 0xCA};
    std::copy(extrqRegister.begin(), extrqRegister.end(), registerForm.begin() + 0x20F);
    const auto returned = converter->Convert(registerForm, {segmentHeader(20)});
    require(returned.Trampolines.size() == 2 && returned.Trampolines[1].Offset == 0x20F && returned.Trampolines[1].Length == 5, "Short EXTRQ followed by a return did not take the return");
    require(returned.Trampolines[1].Body[returned.Trampolines[1].ReturnBranchOffset - 1] == 0xC3, "Short EXTRQ followed by a return did not end its stub with the return");
    registerForm[0x213] = 0x90;
    const auto relocated = converter->Convert(registerForm, {segmentHeader(20)});
    require(relocated.Trampolines.size() == 2, "Short EXTRQ register form was not lowered through a stub");
    const auto& shortSite = relocated.Trampolines[1];
    const Bytes shortOriginal = {0x66, 0x0F, 0x79, 0xCA, 0x90};
    require(shortSite.Offset == 0x20F && shortSite.Length == 5 && shortSite.OriginalBytes == shortOriginal, "Short EXTRQ site did not absorb the following instruction");
    require(shortSite.Body[shortSite.ReturnBranchOffset - 1] == 0x90 && shortSite.Body[shortSite.ReturnBranchOffset] == 0xE9, "Absorbed instruction does not run before the return jump");
    requireFailure([&] { (void)converter->Convert(file, {segmentHeader(0x200)}); }, "Segment exceeding the file was accepted");
}

void converterSegmentMappedAtInt64Max() {
    const auto converter = Codegen::MakeAmd64OnlyConverter();
    const auto file = segmentFixture();
    const Domain::ProgramHeader mappedAtInt64Max{1, 5, 0x200, 0x8000000000000000, 0, 20, 20, 16};
    const auto converted = converter->Convert(file, {mappedAtInt64Max});
    require(converted.ReplacedCount == 1 && converted.Trampolines.size() == 1, "Converter misclassified a segment mapped at 2^63");
    auto branchInto = file;
    branchInto[0x207] = 0x02;
    requireFailure([&] { (void)converter->Convert(branchInto, {mappedAtInt64Max}); }, "A branch into an AMD-only instruction was accepted in a segment mapped at 2^63");
    branchInto[0x207] = 0x80;
    const auto backward = converter->Convert(branchInto, {mappedAtInt64Max});
    require(backward.ReplacedCount == 1 && backward.Trampolines.size() == 1, "A backward branch from a segment mapped at 2^63 changed the conversion");
}

void converterRipRelativeFollower() {
    const auto converter = Codegen::MakeAmd64OnlyConverter();
    const auto withFollower = [](const Bytes& following) {
        Bytes file(0x300, 0xCC);
        Bytes text = {0x66, 0x0F, 0x79, 0xCA};
        text.insert(text.end(), following.begin(), following.end());
        text.push_back(0xC3);
        std::copy(text.begin(), text.end(), file.begin() + 0x200);
        return std::pair{file, segmentHeader(text.size())};
    };
    for (const auto& following : kRipRelativeVectorLoads) {
        const auto [file, header] = withFollower(following);
        const auto result = converter->Convert(file, {header});
        require(result.Trampolines.size() == 1 && result.Trampolines[0].Length == 4 + following.size(), "RIP-relative vector load was not moved into the EXTRQ stub");
        const auto& site = result.Trampolines[0];
        const auto info = Codegen::X64InstructionDecoder{}.DecodeInstruction(following.data(), following.size());
        const auto start = site.ReturnBranchOffset - following.size();
        require(site.Relocations.size() == 1 && site.Relocations[0].DisplacementOffset == start + info.RipRelativeDispOffset && site.Relocations[0].InstructionEnd == site.ReturnBranchOffset && site.Relocations[0].SiteTarget == static_cast<std::int64_t>(4 + following.size()) + 0x10, "Moved RIP-relative vector load has the wrong relocation");
    }
    for (const Bytes& following : {Bytes{0xFF, 0x15, 0x10, 0x00, 0x00, 0x00}, Bytes{0xFF, 0x25, 0x10, 0x00, 0x00, 0x00}}) {
        const auto [file, header] = withFollower(following);
        const auto result = converter->Convert(file, {header});
        require(result.Trampolines.size() == 1 && result.Trampolines[0].Length == 10, "RIP-relative indirect branch was not moved into the EXTRQ stub");
        const auto& site = result.Trampolines[0];
        const auto start = static_cast<std::ptrdiff_t>(site.ReturnBranchOffset) - 6;
        require(Bytes(site.Body.begin() + start, site.Body.begin() + start + 6) == Bytes{0xFF, 0x25, 0x00, 0x00, 0x00, 0x00}, "Moved RIP-relative indirect branch does not end the EXTRQ stub as a jump");
        require(!site.Relocations.empty() && site.Relocations.back().InstructionEnd == site.ReturnBranchOffset && site.Relocations.back().SiteTarget == 10 + 0x10, "Moved RIP-relative indirect branch has the wrong relocation");
        require(site.Relocations.size() == (following[1] == 0x15 ? std::size_t{2} : std::size_t{1}) && (following[1] != 0x15 || site.Relocations.front().SiteTarget == 10), "Moved RIP-relative call does not return after its site");
    }
    for (const auto& following : kRegisterVectorOperations) {
        const auto [file, header] = withFollower(following);
        const auto result = converter->Convert(file, {header});
        require(result.Trampolines.size() == 1 && result.Trampolines[0].Length == 4 + following.size(), "Vector instruction without a RIP-relative operand was not moved into the EXTRQ stub");
    }
}

void converterSha256() {
    const auto converter = Codegen::MakeAmd64OnlyConverter();
    Bytes file(0x300, 0xCC);
    const Bytes text = {
        0x0F, 0x38, 0xCB, 0xCA,
        0x0F, 0x38, 0xCC, 0xD3,
        0x66, 0x0F, 0xFE, 0xC1,
        0x0F, 0x38, 0xCD, 0xE5,
        0x90,
        0xC3};
    std::copy(text.begin(), text.end(), file.begin() + 0x200);
    auto locked = file;
    locked.insert(locked.begin() + 0x200, 0xF0);
    require(failureOffset([&] { (void)converter->Convert(locked, {segmentHeader(text.size() + 1)}); }, "LOCK SHA-256 was accepted") == 0x200, "LOCK SHA-256 failure does not carry the file offset");
    const auto result = converter->Convert(file, {segmentHeader(text.size())});
    require(result.Trampolines.size() == 2 && result.Reports.size() == 2 && result.Bytes == file, "SHA-256 sites were not lowered through stubs");
    const auto& rounds = result.Trampolines[0];
    require(rounds.Offset == 0x200 && rounds.Length == 8 && result.Reports[0].InstructionName == "SHA256RNDS2", "SHA256RNDS2 did not absorb the following SHA256MSG1");
    const auto& message = result.Trampolines[1];
    require(message.Offset == 0x20C && message.Length == 5 && result.Reports[1].InstructionName == "SHA256MSG2", "SHA256MSG2 did not absorb the following instruction");
    require(message.Body[message.ReturnBranchOffset - 1] == 0x90 && message.Body[message.ReturnBranchOffset] == 0xE9, "Absorbed instruction does not run before the return jump");
    auto beforeReturn = file;
    beforeReturn[0x210] = 0xC3;
    const auto returned = converter->Convert(beforeReturn, {segmentHeader(text.size())});
    require(returned.Trampolines.size() == 2 && returned.Trampolines[1].Offset == 0x20C && returned.Trampolines[1].Length == 5, "Short SHA-256 instruction followed by a return did not take the return");
    require(returned.Trampolines[1].Body[returned.Trampolines[1].ReturnBranchOffset - 1] == 0xC3, "Short SHA-256 instruction followed by a return did not end its stub with the return");
    Bytes entered(0x300, 0xCC);
    const Bytes loop = {
        0xC5, 0xF9, 0xFE, 0xC7,
        0x0F, 0x38, 0xCD, 0xC6,
        0xC4, 0xC1, 0x79, 0x7F, 0x01,
        0xC3,
        0xEB, 0xF8};
    std::copy(loop.begin(), loop.end(), entered.begin() + 0x200);
    const auto window = converter->Convert(entered, {segmentHeader(loop.size())});
    require(window.Trampolines.size() == 1 && window.Reports.size() == 1 && window.Reports[0].InstructionName == "SHA256MSG2", "SHA256MSG2 before a branch target was not lowered through a stub");
    const auto& moved = window.Trampolines[0];
    require(moved.Offset == 0x200 && moved.Length == 8 && Bytes(moved.Body.begin(), moved.Body.begin() + 4) == Bytes(loop.begin(), loop.begin() + 4), "SHA256MSG2 before a branch target did not take room from the instruction before it");
    auto memoryForm = file;
    memoryForm[0x20F] = 0x28;
    const auto memoryResult = converter->Convert(memoryForm, {segmentHeader(text.size())});
    require(memoryResult.Trampolines.size() == 2 && memoryResult.Reports[1].InstructionName == "SHA256MSG2", "SHA-256 memory form was not lowered through a stub");
    auto ripRelative = file;
    const Bytes ripMessage = {0x0F, 0x38, 0xCD, 0x2D, 0x40, 0x00, 0x00, 0x00, 0xC3};
    std::copy(ripMessage.begin(), ripMessage.end(), ripRelative.begin() + 0x20C);
    const auto ripResult = converter->Convert(ripRelative, {segmentHeader(text.size() + 3)});
    require(ripResult.Trampolines.size() == 2 && ripResult.Bytes == ripRelative && ripResult.Reports[1].InstructionName == "SHA256MSG2", "SHA-256 RIP-relative form was not lowered through a stub");
    const auto& ripSite = ripResult.Trampolines[1];
    require(ripSite.Offset == 0x20C && ripSite.Length == 8 && ripSite.Relocations.size() == 1 && ripSite.Relocations[0].SiteTarget == 8 + 0x40 && ripSite.Relocations[0].InstructionEnd <= ripSite.ReturnBranchOffset, "SHA-256 RIP-relative site was recorded without its relocation");
}

void converterSha1() {
    const auto converter = Codegen::MakeAmd64OnlyConverter();
    Bytes file(0x300, 0xCC);
    const Bytes text = {
        0x0F, 0x3A, 0xCC, 0xCA, 0x00,
        0x0F, 0x38, 0xC8, 0xD3,
        0x0F, 0x38, 0xC9, 0xE5,
        0x66, 0x0F, 0xFE, 0xC1,
        0x0F, 0x38, 0xCA, 0xE5,
        0x90,
        0xC3};
    std::copy(text.begin(), text.end(), file.begin() + 0x200);
    auto locked = file;
    locked.insert(locked.begin() + 0x200, 0xF0);
    require(failureOffset([&] { (void)converter->Convert(locked, {segmentHeader(text.size() + 1)}); }, "LOCK SHA-1 was accepted") == 0x200, "LOCK SHA-1 failure does not carry the file offset");
    const auto result = converter->Convert(file, {segmentHeader(text.size())});
    require(result.Trampolines.size() == 3 && result.Reports.size() == 3 && result.Bytes == file, "SHA-1 sites were not lowered through stubs");
    require(result.Trampolines[0].Offset == 0x200 && result.Trampolines[0].Length == 5 && result.Reports[0].InstructionName == "SHA1RNDS4", "SHA1RNDS4 was not lowered as one site");
    require(result.Trampolines[1].Offset == 0x205 && result.Trampolines[1].Length == 8 && result.Reports[1].InstructionName == "SHA1NEXTE", "SHA1NEXTE did not absorb the following SHA1MSG1");
    const auto& message = result.Trampolines[2];
    require(message.Offset == 0x211 && message.Length == 5 && result.Reports[2].InstructionName == "SHA1MSG2", "SHA1MSG2 did not absorb the following instruction");
    require(message.Body[message.ReturnBranchOffset - 1] == 0x90 && message.Body[message.ReturnBranchOffset] == 0xE9, "Absorbed instruction does not run before the return jump");
    auto beforeReturn = file;
    beforeReturn[0x215] = 0xC3;
    const auto returned = converter->Convert(beforeReturn, {segmentHeader(text.size())});
    require(returned.Trampolines.size() == 3 && returned.Trampolines[2].Offset == 0x211 && returned.Trampolines[2].Length == 5, "Short SHA-1 instruction followed by a return did not take the return");
    require(returned.Trampolines[2].Body[returned.Trampolines[2].ReturnBranchOffset - 1] == 0xC3, "Short SHA-1 instruction followed by a return did not end its stub with the return");
    Bytes entered(0x300, 0xCC);
    const Bytes loop = {
        0xC5, 0xF9, 0xFE, 0xC7,
        0x0F, 0x38, 0xCA, 0xC6,
        0xC4, 0xC1, 0x79, 0x7F, 0x01,
        0xC3,
        0xEB, 0xF8};
    std::copy(loop.begin(), loop.end(), entered.begin() + 0x200);
    const auto window = converter->Convert(entered, {segmentHeader(loop.size())});
    require(window.Trampolines.size() == 1 && window.Reports.size() == 1 && window.Reports[0].InstructionName == "SHA1MSG2", "SHA1MSG2 before a branch target was not lowered through a stub");
    const auto& moved = window.Trampolines[0];
    require(moved.Offset == 0x200 && moved.Length == 8 && Bytes(moved.Body.begin(), moved.Body.begin() + 4) == Bytes(loop.begin(), loop.begin() + 4), "SHA1MSG2 before a branch target did not take room from the instruction before it");
    auto memoryForm = file;
    memoryForm[0x214] = 0x28;
    const auto memoryResult = converter->Convert(memoryForm, {segmentHeader(text.size())});
    require(memoryResult.Trampolines.size() == 3 && memoryResult.Reports[2].InstructionName == "SHA1MSG2", "SHA-1 memory form was not lowered through a stub");
    auto ripRelative = file;
    const Bytes ripMessage = {0x0F, 0x38, 0xCA, 0x2D, 0xF0, 0xFF, 0xFF, 0xFF, 0xC3};
    std::copy(ripMessage.begin(), ripMessage.end(), ripRelative.begin() + 0x211);
    const auto ripResult = converter->Convert(ripRelative, {segmentHeader(text.size() + 3)});
    require(ripResult.Trampolines.size() == 3 && ripResult.Bytes == ripRelative && ripResult.Reports[2].InstructionName == "SHA1MSG2", "SHA-1 RIP-relative form was not lowered through a stub");
    const auto& ripSite = ripResult.Trampolines[2];
    require(ripSite.Offset == 0x211 && ripSite.Length == 8 && ripSite.Relocations.size() == 1 && ripSite.Relocations[0].SiteTarget == 8 - 16 && ripSite.Relocations[0].InstructionEnd <= ripSite.ReturnBranchOffset, "SHA-1 RIP-relative site was recorded without its relocation");
}

void converterMonitorWait() {
    const auto converter = Codegen::MakeAmd64OnlyConverter();
    Bytes file(0x300, 0xCC);
    const Bytes text = {0x0F, 0x01, 0xFA, 0x0F, 0x01, 0xFB, 0x2E, 0x0F, 0x01, 0xFB, 0xF3, 0x0F, 0x01, 0xFA, 0xC3};
    std::copy(text.begin(), text.end(), file.begin() + 0x200);
    const auto result = converter->Convert(file, {segmentHeader(text.size())});
    require(result.ReplacedCount == 4 && result.Trampolines.empty() && result.Reports.size() == 4, "MONITORX/MWAITX/MCOMMIT were not replaced in place");
    require(result.Reports[0].InstructionName == "MONITORX" && result.Reports[1].InstructionName == "MWAITX" && result.Reports[2].Offset == 0x206 && result.Reports[2].ReplacementLength == 4 && result.Reports[2].Lowering == Codegen::Amd64OnlyLowering::InPlace, "MONITORX/MWAITX reports are wrong");
    require(result.Reports[3].InstructionName == "MCOMMIT" && result.Reports[3].Offset == 0x20A && result.Reports[3].ReplacementLength == 4 && result.Reports[3].Lowering == Codegen::Amd64OnlyLowering::InPlace, "MCOMMIT report is wrong");
    auto expected = file;
    const Bytes replaced = {0x0F, 0x1F, 0x00, 0xF3, 0x90, 0x90, 0xF3, 0x90, 0x66, 0x90, 0xF9, 0x0F, 0x1F, 0x00, 0xC3};
    std::copy(replaced.begin(), replaced.end(), expected.begin() + 0x200);
    require(result.Bytes == expected, "MONITORX/MWAITX/MCOMMIT were replaced with the wrong bytes");
}

void converterInPlaceFollower() {
    const auto converter = Codegen::MakeAmd64OnlyConverter();
    const auto convert = [&](const Bytes& following) {
        Bytes file(0x300, 0xCC);
        Bytes text = {0x66, 0x0F, 0x79, 0xCA};
        text.insert(text.end(), following.begin(), following.end());
        text.push_back(0xC3);
        std::copy(text.begin(), text.end(), file.begin() + 0x200);
        return converter->Convert(file, {segmentHeader(text.size())});
    };
    const auto tail = [](const Codegen::TrampolineSite& site, const std::size_t length) {
        return Bytes(site.Body.begin() + static_cast<std::ptrdiff_t>(site.ReturnBranchOffset - length), site.Body.begin() + static_cast<std::ptrdiff_t>(site.ReturnBranchOffset));
    };
    const auto store = convert({0xF3, 0x0F, 0x2B, 0x07});
    require(store.Trampolines.size() == 1 && store.Trampolines[0].Length == 8 && tail(store.Trampolines[0], 4) == Bytes{0xF3, 0x0F, 0x11, 0x07}, "MOVNTSS after a short EXTRQ was not moved into its stub as MOVSS");
    const auto ripStore = convert({0xF2, 0x0F, 0x2B, 0x05, 0x40, 0x00, 0x00, 0x00});
    require(ripStore.Trampolines.size() == 1 && ripStore.Trampolines[0].Length == 12, "RIP-relative MOVNTSD after a short EXTRQ was not moved into its stub");
    const auto& ripSite = ripStore.Trampolines[0];
    require(tail(ripSite, 8) == Bytes{0xF2, 0x0F, 0x11, 0x05, 0x00, 0x00, 0x00, 0x00} && ripSite.Relocations.size() == 1 && ripSite.Relocations[0].SiteTarget == 12 + 0x40 && ripSite.Relocations[0].InstructionEnd == ripSite.ReturnBranchOffset, "Moved MOVNTSD has the wrong bytes or relocation");
    const auto monitor = convert({0x0F, 0x01, 0xFA});
    require(monitor.Trampolines.size() == 1 && monitor.Trampolines[0].Length == 7 && tail(monitor.Trampolines[0], 3) == Bytes{0x0F, 0x1F, 0x00}, "MONITORX after a short EXTRQ was not moved into its stub as a NOP");
    const auto intelXsaveopt = convert({0x0F, 0xAE, 0x37});
    require(intelXsaveopt.Trampolines.size() == 1 && intelXsaveopt.Trampolines[0].Length == 7 && tail(intelXsaveopt.Trampolines[0], 3) == Bytes{0x0F, 0xAE, 0x37}, "XSAVEOPT after a short EXTRQ was rewritten for an Intel host");

    const auto rosetta = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta);
    const auto rosettaKeepSegment = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta, {}, true);
    const auto convertWith = [&](const auto& lowering, const Bytes& leading, const Bytes& following) {
        Bytes file(0x300, 0xCC);
        Bytes text = leading;
        text.insert(text.end(), following.begin(), following.end());
        text.push_back(0xC3);
        std::copy(text.begin(), text.end(), file.begin() + 0x200);
        return lowering->Convert(file, {segmentHeader(text.size())});
    };
    const auto xsaveopt = convertWith(rosetta, {0x66, 0x0F, 0x79, 0xCA}, {0x0F, 0xAE, 0x37});
    require(xsaveopt.Trampolines.size() == 1 && xsaveopt.Trampolines[0].Length == 7 && tail(xsaveopt.Trampolines[0], 3) == Bytes{0x0F, 0xAE, 0x27}, "XSAVEOPT after a short EXTRQ was not moved into its stub as XSAVE");
    const auto ripXsaveopt = convertWith(rosetta, {0x66, 0x0F, 0x79, 0xCA}, {0x0F, 0xAE, 0x35, 0x40, 0x00, 0x00, 0x00});
    require(ripXsaveopt.Trampolines.size() == 1 && ripXsaveopt.Trampolines[0].Length == 11, "RIP-relative XSAVEOPT after a short EXTRQ was not moved into its stub");
    const auto& ripXsaveSite = ripXsaveopt.Trampolines[0];
    require(tail(ripXsaveSite, 7) == Bytes{0x0F, 0xAE, 0x25, 0x00, 0x00, 0x00, 0x00} && ripXsaveSite.Relocations.size() == 1 && ripXsaveSite.Relocations[0].SiteTarget == 11 + 0x40 && ripXsaveSite.Relocations[0].InstructionEnd == ripXsaveSite.ReturnBranchOffset, "Moved RIP-relative XSAVEOPT has the wrong bytes or relocation");
    const auto rdtscpXsaveopt = convertWith(rosetta, {0x0F, 0x01, 0xF9}, {0x0F, 0xAE, 0x37});
    require(rdtscpXsaveopt.KeptCount == 0 && rdtscpXsaveopt.Trampolines.size() == 1 && rdtscpXsaveopt.Trampolines[0].Length == 6 && tail(rdtscpXsaveopt.Trampolines[0], 3) == Bytes{0x0F, 0xAE, 0x27}, "RDTSCP followed by XSAVEOPT was not lowered together in one stub");
    const auto rdtscpXsaveoptKeepSegment = convertWith(rosettaKeepSegment, {0x0F, 0x01, 0xF9}, {0x0F, 0xAE, 0x37});
    require(rdtscpXsaveoptKeepSegment.KeptCount == 0 && rdtscpXsaveoptKeepSegment.Trampolines.size() == 1 && rdtscpXsaveoptKeepSegment.Trampolines[0].Length == 6 && tail(rdtscpXsaveoptKeepSegment.Trampolines[0], 3) == Bytes{0x0F, 0xAE, 0x27}, "Unprefixed XSAVEOPT after RDTSCP was not lowered together when segment accesses must stay in place");
    for (const auto& [prefixed, rewritten] : {
        std::pair{Bytes{0x65, 0x0F, 0xAE, 0x37}, Bytes{0x65, 0x0F, 0xAE, 0x27}},
        std::pair{Bytes{0x64, 0x0F, 0xAE, 0x34, 0x25, 0x40, 0x00, 0x00, 0x00}, Bytes{0x64, 0x0F, 0xAE, 0x24, 0x25, 0x40, 0x00, 0x00, 0x00}}
    }) {
        const auto kept = convertWith(rosettaKeepSegment, {0x0F, 0x01, 0xF9}, prefixed);
        require(kept.KeptCount == 1 && kept.ReplacedCount == 1 && kept.Trampolines.empty(), "RDTSCP before a segment-prefixed XSAVEOPT moved the segment access instead of falling back to in-place XSAVE");
        require(Bytes(kept.Bytes.begin() + 0x203, kept.Bytes.begin() + 0x203 + static_cast<std::ptrdiff_t>(rewritten.size())) == rewritten, "Segment-prefixed XSAVEOPT after kept RDTSCP was not rewritten in place to XSAVE");
        requireFailure([&] { (void)convertWith(rosettaKeepSegment, {0x66, 0x0F, 0x79, 0xCA}, prefixed); }, "Short EXTRQ moved a segment-prefixed XSAVEOPT when segment accesses must stay in place");
        const auto moved = convertWith(rosetta, {0x0F, 0x01, 0xF9}, prefixed);
        require(moved.KeptCount == 0 && moved.Trampolines.size() == 1 && moved.Trampolines[0].Length == 3 + prefixed.size() && tail(moved.Trampolines[0], rewritten.size()) == rewritten, "Without keepSegmentAccesses, RDTSCP followed by segment-prefixed XSAVEOPT was not lowered together in one stub");
    }
}

void converterClzero() {
    const auto converter = Codegen::MakeAmd64OnlyConverter();
    Bytes file(0x300, 0xCC);
    const Bytes text = {
        0x0F, 0x01, 0xFC,
        0x48, 0x83, 0xC0, 0x40,
        0x0F, 0x01, 0xFC,
        0x0F, 0x01, 0xFC,
        0x90,
        0xC3};
    std::copy(text.begin(), text.end(), file.begin() + 0x200);
    const auto result = converter->Convert(file, {segmentHeader(text.size())});
    require(result.Trampolines.size() == 2 && result.Reports.size() == 2 && result.Bytes == file, "CLZERO sites were not lowered through stubs");
    const auto& advance = result.Trampolines[0];
    require(advance.Offset == 0x200 && advance.Length == 7 && result.Reports[0].InstructionName == "CLZERO", "CLZERO did not absorb the following instruction");
    const Bytes add = {0x48, 0x83, 0xC0, 0x40};
    require(Bytes(advance.Body.begin() + static_cast<std::ptrdiff_t>(advance.ReturnBranchOffset - add.size()), advance.Body.begin() + static_cast<std::ptrdiff_t>(advance.ReturnBranchOffset)) == add, "Absorbed instruction does not run before the return jump");
    const auto& pair = result.Trampolines[1];
    require(pair.Offset == 0x207 && pair.Length == 6 && result.Reports[1].InstructionName == "CLZERO", "Consecutive CLZERO sites were not lowered into one stub");
    auto beforeReturn = file;
    beforeReturn[0x203] = 0xC3;
    requireFailure([&] { (void)converter->Convert(beforeReturn, {segmentHeader(text.size())}); }, "Short CLZERO followed by a return was relocated into a site shorter than a jump");
    Bytes entered(0x300, 0xCC);
    const Bytes loop = {
        0x48, 0x83, 0xC0, 0x40,
        0x0F, 0x01, 0xFC,
        0x48, 0x39, 0xD0,
        0xC3,
        0xEB, 0xFA};
    std::copy(loop.begin(), loop.end(), entered.begin() + 0x200);
    const auto window = converter->Convert(entered, {segmentHeader(loop.size())});
    require(window.Trampolines.size() == 1 && window.Reports.size() == 1 && window.Reports[0].InstructionName == "CLZERO", "CLZERO before a branch target was not lowered through a stub");
    const auto& moved = window.Trampolines[0];
    require(moved.Offset == 0x200 && moved.Length == 7 && Bytes(moved.Body.begin(), moved.Body.begin() + 4) == add, "CLZERO before a branch target did not take room from the instruction before it");
    Bytes padded(0x300, 0xCC);
    const Bytes nops = {0x0F, 0x01, 0xFC, 0x90, 0x90, 0xC3};
    std::copy(nops.begin(), nops.end(), padded.begin() + 0x200);
    const auto extended = converter->Convert(padded, {segmentHeader(nops.size())});
    require(extended.Trampolines.size() == 1 && extended.Trampolines[0].Offset == 0x200 && extended.Trampolines[0].Length == 5, "CLZERO followed by one-byte instructions did not take enough of them for a jump");
    Bytes pushed(0x300, 0xCC);
    const Bytes before = {
        0x50, 0x51,
        0x0F, 0x01, 0xFC,
        0x48, 0x39, 0xD0,
        0xC3,
        0xEB, 0xFA};
    std::copy(before.begin(), before.end(), pushed.begin() + 0x200);
    const auto backward = converter->Convert(pushed, {segmentHeader(before.size())});
    require(backward.Trampolines.size() == 1 && backward.Trampolines[0].Offset == 0x200 && backward.Trampolines[0].Length == 5 && Bytes(backward.Trampolines[0].Body.begin(), backward.Trampolines[0].Body.begin() + 2) == Bytes{0x50, 0x51}, "CLZERO before a branch target did not take enough one-byte instructions before it for a jump");
    auto segmentRelative = file;
    const Bytes fsClzero = {0x64, 0x0F, 0x01, 0xFC};
    std::copy(fsClzero.begin(), fsClzero.end(), segmentRelative.begin() + 0x20A);
    require(failureOffset([&] { (void)converter->Convert(segmentRelative, {segmentHeader(text.size())}); }, "FS-relative CLZERO was accepted") == 0x20A, "CLZERO operand failure does not carry the file offset");
}

void converterShortSiteNeighbours() {
    const auto converter = Codegen::MakeAmd64OnlyConverter();
    const auto convert = [&](const Bytes& text) {
        Bytes file(0x300, 0xCC);
        std::copy(text.begin(), text.end(), file.begin() + 0x200);
        return converter->Convert(file, {segmentHeader(text.size())});
    };
    const auto join = [](std::initializer_list<Bytes> parts) {
        Bytes text;
        for (const auto& part : parts) text.insert(text.end(), part.begin(), part.end());
        return text;
    };
    const Bytes addPacked = {0xC5, 0xF9, 0xD4, 0xC1};
    const Bytes ret = {0xC3};
    for (const auto& [name, instruction] : {
        std::pair{"EXTRQ register form", Bytes{0x66, 0x0F, 0x79, 0xC1}},
        std::pair{"INSERTQ register form", Bytes{0xF2, 0x0F, 0x79, 0xC1}},
        std::pair{"RDPRU", Bytes{0x0F, 0x01, 0xFD}}
    }) {
        const auto size = instruction.size();
        const auto loop = convert(join({addPacked, instruction, addPacked, ret, {0xEB, 0xF9}}));
        require(loop.Trampolines.size() == 1 && loop.Reports.size() == 1 && loop.Reports[0].InstructionName == name, "A short instruction before a branch target was not lowered through a stub");
        const auto& moved = loop.Trampolines[0];
        require(moved.Offset == 0x200 && moved.Length == 4 + size && Bytes(moved.Body.begin(), moved.Body.begin() + 4) == addPacked, "A short instruction before a branch target did not take room from the instruction before it");

        const auto skip = convert(join({{0x85, 0xFF}, {0x74, static_cast<std::uint8_t>(size)}, instruction, addPacked, ret}));
        require(skip.Trampolines.size() == 1 && skip.Reports.size() == 1, "A short instruction that a branch skips was not lowered through a stub");
        const auto& skipped = skip.Trampolines[0];
        require(skipped.Offset == 0x202 && skipped.Length == 2 + size && skipped.Body[0] == 0x0F && skipped.Body[1] == 0x84, "The branch that skips a short instruction did not move into its stub");
        require(!skipped.Relocations.empty() && skipped.Relocations[0].DisplacementOffset == 2 && skipped.Relocations[0].SiteTarget == static_cast<std::int64_t>(2 + size), "The branch that skips a short instruction does not reach its target from the stub");

        const auto call = convert(join({instruction, {0xE8, 0x00, 0x00, 0x00, 0x00}, ret}));
        require(call.Trampolines.size() == 1 && call.Trampolines[0].Offset == 0x200 && call.Trampolines[0].Length == size + 5, "A short instruction before a call did not take the call into its stub");

        const auto island = convert(join({instruction, addPacked, addPacked, addPacked, addPacked, ret, {0xEB, 0xED}}));
        require(island.Trampolines.size() == 3 && island.Reports.size() == 1 && island.Reports[0].InstructionName == name, "A short instruction between branch targets was not lowered through an island");
        require(Bytes(island.Bytes.begin() + 0x200, island.Bytes.begin() + 0x200 + static_cast<std::ptrdiff_t>(size)) == instruction && Bytes(island.Bytes.begin() + 0x200 + static_cast<std::ptrdiff_t>(size), island.Bytes.begin() + 0x204 + static_cast<std::ptrdiff_t>(size)) == addPacked, "A short instruction between branch targets changed the source bytes before patching");
        const auto islandOffset = 0x200 + size + 2 * addPacked.size();
        const auto& shortJump = island.Trampolines[2];
        require(shortJump.InPlace && shortJump.Offset == 0x200 && shortJump.Length == size && shortJump.OriginalBytes == instruction && shortJump.Body[0] == 0xEB && shortJump.Body[1] == islandOffset - 0x202 && island.Trampolines[1].Offset == islandOffset, "The short jump does not reach the island's stub");
    }
}

void rosettaHostFeatureReporting() {
    using Codegen::Amd64OnlyLowering;
    const auto rosetta = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const auto features = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta, true);
    const Bytes cpuid{0x0F, 0xA2};
    require(!rosetta->Match(cpuid.data(), cpuid.size()).has_value(), "CPUID was converted without --rosetta-report-host-features");
    const auto match = features->Match(cpuid.data(), cpuid.size());
    require(match.has_value() && match->Lowering == Amd64OnlyLowering::Trampoline, "CPUID was not moved to a feature-reporting stub");
    const auto& body = match->StubBody;
    const auto has = [&](const Bytes& bytes) { return std::search(body.begin(), body.end(), bytes.begin(), bytes.end()) != body.end(); };
    require(has(Bytes{0x0F, 0xA2}), "the CPUID stub does not run CPUID");
    require(has(Bytes{0x81, 0xC9, 0x00, 0x10, 0x40, 0x7C}), "the CPUID stub does not set the leaf 1 features");
    require(has(Bytes{0x81, 0xCB, 0x28, 0x01, 0x00, 0x00}), "the CPUID stub does not set the leaf 7 features");
    require(has(Bytes{0x83, 0xC9, 0x20}), "the CPUID stub does not set LZCNT");
    require(has(Bytes{0x9C}) && has(Bytes{0x9D}), "the CPUID stub does not preserve the flags");
    const Bytes rex{0x48, 0x0F, 0xA2};
    require(features->Match(rex.data(), rex.size()).has_value(), "a REX-prefixed CPUID was not converted");
    const Bytes segment{0x65, 0x0F, 0xA2};
    require(!features->Match(segment.data(), segment.size()).has_value(), "a segment-prefixed CPUID was converted");
}

void rosettaSubstitutions() {
    using Codegen::Amd64OnlyLowering;
    const auto intel = Codegen::MakeAmd64OnlyInstructionMatcher();
    const auto rosetta = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const auto match = [](const auto& matcher, const Bytes& bytes) { return matcher->Match(bytes.data(), bytes.size()); };
    for (const auto& bytes : {Bytes{0x0F, 0xC7, 0xF8}, Bytes{0xF3, 0x0F, 0xC7, 0xF8}, Bytes{0x0F, 0x01, 0xF9}, Bytes{0x0F, 0xAE, 0x37}})
        require(!match(intel, bytes).has_value(), "RDSEED, RDPID, RDTSCP or XSAVEOPT was converted for an Intel host");
    const auto rdseed = match(rosetta, {0x48, 0x0F, 0xC7, 0xF9});
    require(rdseed && rdseed->Lowering == Amd64OnlyLowering::InPlace && rdseed->ReplacementBytes == Bytes{0x48, 0x0F, 0xC7, 0xF1} && rdseed->InstructionName == "RDSEED", "RDSEED was not rewritten to RDRAND");
    const auto rdseed16 = match(rosetta, {0x66, 0x41, 0x0F, 0xC7, 0xFA});
    require(rdseed16 && rdseed16->ReplacementBytes == Bytes{0x66, 0x41, 0x0F, 0xC7, 0xF2}, "16-bit RDSEED was not rewritten to RDRAND");
    require(!match(rosetta, {0x0F, 0xC7, 0x38}).has_value(), "VMPTRST (the memory form of 0F C7 /7) was taken for RDSEED");
    const auto clwb = match(rosetta, {0x66, 0x0F, 0xAE, 0x74, 0x24, 0x08});
    require(clwb && clwb->Lowering == Amd64OnlyLowering::InPlace && clwb->ReplacementBytes == Bytes{0x66, 0x0F, 0x1F, 0x44, 0x00, 0x00} && clwb->InstructionName == "CLWB", "CLWB was not replaced by a NOP");
    require(!match(rosetta, {0x66, 0x0F, 0xAE, 0xF1}).has_value(), "TPAUSE (the register form of 66 0F AE /6) was taken for CLWB");
    const auto clflushopt = match(rosetta, {0x66, 0x0F, 0xAE, 0x38});
    require(clflushopt && clflushopt->InstructionName == "CLFLUSHOPT", "CLFLUSHOPT was taken for CLWB");
    const auto xsaveopt = match(rosetta, {0x0F, 0xAE, 0x37});
    require(xsaveopt && xsaveopt->Lowering == Amd64OnlyLowering::InPlace && xsaveopt->ReplacementBytes == Bytes{0x0F, 0xAE, 0x27} && xsaveopt->InstructionName == "XSAVEOPT", "XSAVEOPT was not rewritten to XSAVE");
    const auto xsaveopt64 = match(rosetta, {0x48, 0x0F, 0xAE, 0x74, 0x24, 0x40});
    require(xsaveopt64 && xsaveopt64->ReplacementBytes == Bytes{0x48, 0x0F, 0xAE, 0x64, 0x24, 0x40}, "XSAVEOPT64 with an RSP-relative operand was not rewritten to XSAVE64");
    const auto xsaveoptR12 = match(rosetta, {0x41, 0x0F, 0xAE, 0x34, 0x24});
    require(xsaveoptR12 && xsaveoptR12->ReplacementBytes == Bytes{0x41, 0x0F, 0xAE, 0x24, 0x24}, "XSAVEOPT with an extended base register was not rewritten to XSAVE");
    const auto xsaveoptRip = match(rosetta, {0x0F, 0xAE, 0x35, 0x00, 0x01, 0x00, 0x00});
    require(xsaveoptRip && xsaveoptRip->ReplacementBytes == Bytes{0x0F, 0xAE, 0x25, 0x00, 0x01, 0x00, 0x00}, "RIP-relative XSAVEOPT was not rewritten to XSAVE with the same displacement");
    const auto xsaveoptFs = match(rosetta, {0x64, 0x0F, 0xAE, 0x34, 0x25, 0x40, 0x00, 0x00, 0x00});
    require(xsaveoptFs && xsaveoptFs->ReplacementBytes == Bytes{0x64, 0x0F, 0xAE, 0x24, 0x25, 0x40, 0x00, 0x00, 0x00}, "FS-relative XSAVEOPT was not rewritten to XSAVE");
    for (const auto& other : {Bytes{0x0F, 0xAE, 0x27}, Bytes{0x0F, 0xAE, 0x2F}, Bytes{0x0F, 0xAE, 0xF0}, Bytes{0xF3, 0x0F, 0xAE, 0xF0}, Bytes{0xF2, 0x0F, 0xAE, 0xF1}, Bytes{0xF3, 0x0F, 0xAE, 0x37}})
        require(!match(rosetta, other).has_value(), "XSAVE, XRSTOR, MFENCE, UMONITOR, UMWAIT or a prefixed 0F AE /6 was taken for XSAVEOPT");
    const auto clflush = match(rosetta, {0x0F, 0xAE, 0x3F});
    require(clflush && clflush->InstructionName == std::string("CLFLUSH"), "CLFLUSH was taken for XSAVEOPT");
    const auto rdpid = match(rosetta, {0xF3, 0x41, 0x0F, 0xC7, 0xFB});
    require(rdpid && rdpid->Lowering == Amd64OnlyLowering::Trampoline && rdpid->Optional && rdpid->InstructionName == "RDPID", "RDPID was not lowered through an optional stub");
    require(rdpid->ReturnBranchOffset == 6 && Bytes(rdpid->StubBody.begin(), rdpid->StubBody.begin() + 7) == Bytes{0x41, 0xBB, 0, 0, 0, 0, 0xE9}, "RDPID r11 stub does not load 0 before returning");
    const auto rdtscp = match(rosetta, {0x0F, 0x01, 0xF9});
    require(rdtscp && rdtscp->Lowering == Amd64OnlyLowering::Trampoline && rdtscp->Optional && rdtscp->InstructionName == "RDTSCP", "RDTSCP was not lowered through an optional stub");
    require(rdtscp->ReturnBranchOffset == 8 && Bytes(rdtscp->StubBody.begin(), rdtscp->StubBody.begin() + 9) == Bytes{0x0F, 0x01, 0xF9, 0xB9, 0, 0, 0, 0, 0xE9}, "RDTSCP stub does not load 0 into ECX after reading the counter");
    require(!match(rosetta, {0x0F, 0x01, 0xF8}).has_value(), "SWAPGS (0F 01 F8) was taken for RDTSCP");
    require(!match(rosetta, {0x66, 0x0F, 0x01, 0xF9}).has_value(), "RDTSCP with an operand size prefix was lowered");
}

void wideStoreSplit() {
    struct Case {
        Bytes Original;
        Bytes Low;
        Bytes High;
        const char* Name;
    };
    const std::vector<Case> cases = {
        {{0xC5, 0xFC, 0x11, 0x07}, {0xC5, 0xF8, 0x11, 0x07}, {0xC4, 0xE3, 0x7D, 0x19, 0x47, 0x10, 0x01}, "vmovups (%rdi)"},
        {{0xC4, 0x41, 0x7E, 0x7F, 0x4C, 0x87, 0x70}, {0xC4, 0x41, 0x7A, 0x7F, 0x4C, 0x87, 0x70}, {0xC4, 0x43, 0x7D, 0x19, 0x8C, 0x87, 0x80, 0x00, 0x00, 0x00, 0x01}, "vmovdqu 0x70(%r15,%rax,4)"},
        {{0xC5, 0xFC, 0x11, 0x4C, 0x24, 0xF8}, {0xC5, 0xF8, 0x11, 0x4C, 0x24, 0xF8}, {0xC4, 0xE3, 0x7D, 0x19, 0x4C, 0x24, 0x08, 0x01}, "vmovups -8(%rsp)"},
        {{0xC5, 0xFE, 0x7F, 0x93, 0x78, 0x56, 0x34, 0x12}, {0xC5, 0xFA, 0x7F, 0x93, 0x78, 0x56, 0x34, 0x12}, {0xC4, 0xE3, 0x7D, 0x19, 0x93, 0x88, 0x56, 0x34, 0x12, 0x01}, "vmovdqu 0x12345678(%rbx)"},
        {{0x64, 0xC5, 0xFC, 0x11, 0x04, 0x25, 0x40, 0x00, 0x00, 0x00}, {0x64, 0xC5, 0xF8, 0x11, 0x04, 0x25, 0x40, 0x00, 0x00, 0x00}, {0x64, 0xC4, 0xE3, 0x7D, 0x19, 0x04, 0x25, 0x50, 0x00, 0x00, 0x00, 0x01}, "vmovups %fs:0x40"},
        {{0xC4, 0x41, 0x7C, 0x11, 0x65, 0x00}, {0xC4, 0x41, 0x78, 0x11, 0x65, 0x00}, {0xC4, 0x43, 0x7D, 0x19, 0x65, 0x10, 0x01}, "vmovups (%r13)"},
        {{0xC4, 0xC1, 0x7C, 0x11, 0x47, 0x68}, {0xC4, 0xC1, 0x78, 0x11, 0x47, 0x68}, {0xC4, 0xC3, 0x7D, 0x19, 0x47, 0x78, 0x01}, "vmovups 0x68(%r15)"}};
    for (const auto& item : cases) {
        const auto split = Codegen::DecodeVexWideStore(item.Original.data(), item.Original.size());
        require(split && split->Low.Bytes == item.Low && split->High.Bytes == item.High && !split->Low.RipDisplacementOffset && !split->High.RipDisplacementOffset, (std::string("256-bit store was not split into its 128-bit halves: ") + item.Name).c_str());
    }
    const Bytes rip = {0xC5, 0xFD, 0x11, 0x1D, 0x00, 0x01, 0x00, 0x00};
    const auto ripSplit = Codegen::DecodeVexWideStore(rip.data(), rip.size());
    require(ripSplit && ripSplit->Low.Bytes == Bytes{0xC5, 0xF9, 0x11, 0x1D, 0x00, 0x01, 0x00, 0x00} && ripSplit->High.Bytes == Bytes{0xC4, 0xE3, 0x7D, 0x19, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x01}, "RIP-relative 256-bit store was not split");
    require(ripSplit->Low.RipDisplacementOffset == 4 && ripSplit->Low.RipTarget == 8 + 0x100 && ripSplit->High.RipDisplacementOffset == 5 && ripSplit->High.RipTarget == 8 + 0x110, "RIP-relative halves do not address the original operand and the one 16 bytes above it");
    for (const auto& other : {Bytes{0xC5, 0xF8, 0x11, 0x07}, Bytes{0xC5, 0xFC, 0x11, 0xC1}, Bytes{0xC5, 0xFC, 0x10, 0x07}, Bytes{0xC4, 0xE2, 0x75, 0x2E, 0x07}, Bytes{0xC5, 0xF4, 0x11, 0x07}, Bytes{0xC4, 0xE3, 0x7D, 0x19, 0x07, 0x01}, Bytes{0xC5, 0xFC, 0x11, 0x04}, Bytes{0xC5, 0xFC, 0x11, 0x47}})
        require(!Codegen::DecodeVexWideStore(other.data(), other.size()).has_value(), "An instruction other than a plain 256-bit store was split");
    for (const auto& aligned : {Bytes{0xC5, 0xFC, 0x29, 0x4C, 0x24, 0xF8}, Bytes{0xC5, 0xFD, 0xE7, 0x93, 0x78, 0x56, 0x34, 0x12}, Bytes{0xC5, 0xFD, 0x7F, 0x1F}, Bytes{0xC5, 0xFC, 0x2B, 0x27}})
        require(!Codegen::DecodeVexWideStore(aligned.data(), aligned.size()).has_value(), "An aligned 256-bit store, which cannot cross a page, was split");
    const Bytes farRip = {0xC5, 0xFC, 0x11, 0x05, 0xF8, 0xFF, 0xFF, 0x7F};
    const auto farRipSplit = Codegen::DecodeVexWideStore(farRip.data(), farRip.size());
    require(farRipSplit && farRipSplit->High.RipTarget == std::int64_t{8} + 0x7FFFFFF8 + 0x10, "A RIP-relative 256-bit store near the end of its displacement range was not split");
    const Bytes farBase = {0xC5, 0xFC, 0x11, 0x80, 0xF8, 0xFF, 0xFF, 0x7F};
    requireFailure([&] { (void)Codegen::DecodeVexWideStore(farBase.data(), farBase.size()); }, "A 256-bit store whose upper half has no 32-bit displacement was kept");
    const Bytes absolute32 = {0x67, 0xC5, 0xFC, 0x11, 0x04, 0x25, 0xF8, 0xFF, 0xFF, 0x7F};
    const auto absolute32Split = Codegen::DecodeVexWideStore(absolute32.data(), absolute32.size());
    require(absolute32Split && absolute32Split->Low.Bytes == Bytes{0x67, 0xC5, 0xF8, 0x11, 0x04, 0x25, 0xF8, 0xFF, 0xFF, 0x7F} && absolute32Split->High.Bytes == Bytes{0x67, 0xC4, 0xE3, 0x7D, 0x19, 0x04, 0x25, 0x08, 0x00, 0x00, 0x80, 0x01}, "A 32-bit absolute 256-bit store was not split across the signed displacement boundary");
    const auto intel = Codegen::MakeAmd64OnlyInstructionMatcher();
    const auto rosetta32 = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const std::vector<Case> dynamicAddressCases = {
        {{0xC5, 0xFE, 0x7F, 0x01}, {0xC5, 0xFA, 0x7F, 0x01}, {0xC4, 0xE3, 0x7D, 0x19, 0x41, 0x10, 0x01}, "vmovdqu (%rcx)"},
        {{0xC5, 0xFC, 0x11, 0x41, 0xF8}, {0xC5, 0xF8, 0x11, 0x41, 0xF8}, {0xC4, 0xE3, 0x7D, 0x19, 0x41, 0x08, 0x01}, "vmovups -8(%rcx)"},
        {{0xC5, 0xFD, 0x11, 0x81, 0x00, 0x01, 0x00, 0x00}, {0xC5, 0xF9, 0x11, 0x81, 0x00, 0x01, 0x00, 0x00}, {0xC4, 0xE3, 0x7D, 0x19, 0x81, 0x10, 0x01, 0x00, 0x00, 0x01}, "vmovupd 256(%rcx)"},
        {{0xC5, 0xFE, 0x7F, 0x81, 0x00, 0xFF, 0xFF, 0xFF}, {0xC5, 0xFA, 0x7F, 0x81, 0x00, 0xFF, 0xFF, 0xFF}, {0xC4, 0xE3, 0x7D, 0x19, 0x81, 0x10, 0xFF, 0xFF, 0xFF, 0x01}, "vmovdqu -256(%rcx)"},
        {{0xC5, 0xFC, 0x11, 0x04, 0x0D, 0x00, 0x00, 0x00, 0x00}, {0xC5, 0xF8, 0x11, 0x04, 0x0D, 0x00, 0x00, 0x00, 0x00}, {0xC4, 0xE3, 0x7D, 0x19, 0x04, 0x0D, 0x10, 0x00, 0x00, 0x00, 0x01}, "vmovups (,%rcx)"},
        {{0xC5, 0xFE, 0x7F, 0x04, 0x89}, {0xC5, 0xFA, 0x7F, 0x04, 0x89}, {0xC4, 0xE3, 0x7D, 0x19, 0x44, 0x89, 0x10, 0x01}, "vmovdqu (%rcx,%rcx,4)"},
        {{0xC4, 0xA1, 0x7C, 0x11, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00}, {0xC4, 0xA1, 0x78, 0x11, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00}, {0xC4, 0xA3, 0x7D, 0x19, 0x04, 0x25, 0x10, 0x00, 0x00, 0x00, 0x01}, "vmovups (,%r12)"},
        {{0xC4, 0xC1, 0x7C, 0x11, 0x45, 0x00}, {0xC4, 0xC1, 0x78, 0x11, 0x45, 0x00}, {0xC4, 0xC3, 0x7D, 0x19, 0x45, 0x10, 0x01}, "vmovups (%r13)"}};
    for (const auto& item : dynamicAddressCases) {
        const auto split = Codegen::DecodeVexWideStore(item.Original.data(), item.Original.size());
        require(split && split->Low.Bytes == item.Low && split->High.Bytes == item.High && !split->Low.RipDisplacementOffset && !split->High.RipDisplacementOffset, (std::string("A 64-bit addressed wide store lost its supported split: ") + item.Name).c_str());
        auto dynamic32 = item.Original;
        dynamic32.insert(dynamic32.begin(), 0x67);
        const auto materialized = Codegen::DecodeVexWideStore(dynamic32.data(), dynamic32.size());
        require(materialized && materialized->Materialized && !materialized->Materialized->Memory.RipRelative, (std::string("A 32-bit addressed wide store with a base or index was not recognized as materialized: ") + item.Name).c_str());
        const auto dynamicMatch = rosetta32->Match(dynamic32.data(), dynamic32.size());
        require(dynamicMatch && dynamicMatch->Lowering == Codegen::Amd64OnlyLowering::Trampoline && dynamicMatch->InstructionName == "256-bit store", (std::string("Rosetta conversion rejected a 32-bit addressed wide store: ") + item.Name).c_str());
        require(!intel->Match(dynamic32.data(), dynamic32.size()), "Intel conversion changed a native 32-bit addressed wide store");
    }
    for (const auto& unchanged32 : {
             Bytes{0x67, 0xC5, 0xF8, 0x11, 0x01}, Bytes{0x67, 0xC5, 0xF9, 0x11, 0x01}, Bytes{0x67, 0xC5, 0xFA, 0x7F, 0x01},
             Bytes{0x67, 0xC5, 0xFC, 0x29, 0x01}, Bytes{0x67, 0xC5, 0xFD, 0x29, 0x01}, Bytes{0x67, 0xC5, 0xFD, 0x7F, 0x01}}) {
        require(!Codegen::DecodeVexWideStore(unchanged32.data(), unchanged32.size()), "A 128-bit or aligned 256-bit store entered the unsafe wide-store check");
        require(!rosetta32->Match(unchanged32.data(), unchanged32.size()), "Rosetta conversion changed a native 128-bit or aligned 256-bit store");
    }
    const Bytes lastAbsolute32 = {0x67, 0xC5, 0xFC, 0x11, 0x04, 0x25, 0xEF, 0xFF, 0xFF, 0xFF};
    const auto lastAbsolute32Split = Codegen::DecodeVexWideStore(lastAbsolute32.data(), lastAbsolute32.size());
    require(lastAbsolute32Split && lastAbsolute32Split->High.Bytes == Bytes{0x67, 0xC4, 0xE3, 0x7D, 0x19, 0x04, 0x25, 0xFF, 0xFF, 0xFF, 0xFF, 0x01}, "The last representable 32-bit absolute upper-half address was rejected");
    const Bytes firstWrappedAbsolute32 = {0x67, 0xC5, 0xFC, 0x11, 0x04, 0x25, 0xF0, 0xFF, 0xFF, 0xFF};
    requireFailure([&] { (void)Codegen::DecodeVexWideStore(firstWrappedAbsolute32.data(), firstWrappedAbsolute32.size()); }, "A 32-bit absolute upper-half address wrapped to zero");
    const Bytes eip = {0x67, 0xC5, 0xFC, 0x11, 0x05, 0x00, 0x01, 0x00, 0x00};
    const auto eipSplit = Codegen::DecodeVexWideStore(eip.data(), eip.size());
    require(eipSplit && eipSplit->Low.RipTarget == 9 + 0x100 && eipSplit->High.RipTarget == 9 + 0x110, "EIP-relative wide-store target metadata changed");
    for (const auto segment : {std::uint8_t{0x64}, std::uint8_t{0x65}}) {
        auto segmentAbsolute = absolute32;
        segmentAbsolute.insert(segmentAbsolute.begin(), segment);
        auto expectedLow = absolute32Split->Low.Bytes;
        auto expectedHigh = absolute32Split->High.Bytes;
        expectedLow.insert(expectedLow.begin(), segment);
        expectedHigh.insert(expectedHigh.begin(), segment);
        const auto absoluteSplit = Codegen::DecodeVexWideStore(segmentAbsolute.data(), segmentAbsolute.size());
        require(absoluteSplit && absoluteSplit->Low.Bytes == expectedLow && absoluteSplit->High.Bytes == expectedHigh && !absoluteSplit->Low.RipDisplacementOffset && !absoluteSplit->High.RipDisplacementOffset, "A segment-prefixed 32-bit absolute store lost its prefixes or split");
        auto segmentEip = eip;
        segmentEip.insert(segmentEip.begin(), segment);
        const auto segmentEipSplit = Codegen::DecodeVexWideStore(segmentEip.data(), segmentEip.size());
        require(segmentEipSplit && segmentEipSplit->Low.Bytes == Bytes{segment, 0x67, 0xC5, 0xF8, 0x11, 0x05, 0x00, 0x01, 0x00, 0x00} && segmentEipSplit->High.Bytes == Bytes{segment, 0x67, 0xC4, 0xE3, 0x7D, 0x19, 0x05, 0, 0, 0, 0, 0x01}, "A segment-prefixed EIP-relative store lost its prefixes or split");
        require(segmentEipSplit->Low.RipDisplacementOffset == 6 && segmentEipSplit->High.RipDisplacementOffset == 7 && segmentEipSplit->Low.RipTarget == 10 + 0x100 && segmentEipSplit->High.RipTarget == 10 + 0x110, "A segment-prefixed EIP-relative store changed its relocation metadata");
        const auto segmentEipMatch = rosetta32->Match(segmentEip.data(), segmentEip.size());
        require(segmentEipMatch && segmentEipMatch->Relocations.size() == 2 && segmentEipMatch->Relocations[0].AddressSize32 && segmentEipMatch->Relocations[1].AddressSize32 && segmentEipMatch->Relocations[0].SiteTarget == 10 + 0x100 && segmentEipMatch->Relocations[1].SiteTarget == 10 + 0x110, "Rosetta conversion lost a segment-prefixed EIP-relative relocation's address size or target");
    }
    const Bytes disp32 = {0x67, 0xC5, 0xFC, 0x11, 0x80, 0xF8, 0xFF, 0xFF, 0x7F};
    const auto disp32Materialized = Codegen::DecodeVexWideStore(disp32.data(), disp32.size());
    require(disp32Materialized && disp32Materialized->Materialized && disp32Materialized->Materialized->Memory.Mod == 2 && disp32Materialized->Materialized->Memory.Rm == 0 && disp32Materialized->Materialized->Memory.Displacement == 2147483640, "A 32-bit base-relative 256-bit store whose upper half can wrap was not recognized as materialized");
    const Bytes indexed32 = {0x67, 0xC5, 0xFC, 0x11, 0x04, 0x0D, 0xF8, 0xFF, 0xFF, 0x7F};
    const auto indexed32Materialized = Codegen::DecodeVexWideStore(indexed32.data(), indexed32.size());
    require(indexed32Materialized && indexed32Materialized->Materialized && indexed32Materialized->Materialized->Memory.Rm == 4 && indexed32Materialized->Materialized->Memory.Sib == 0x0D, "A 32-bit indexed 256-bit store whose upper half can wrap was rejected");
    const Bytes extendedIndex32 = {0x67, 0xC4, 0xA1, 0x7C, 0x11, 0x04, 0x25, 0xF8, 0xFF, 0xFF, 0x7F};
    const auto extendedIndex32Materialized = Codegen::DecodeVexWideStore(extendedIndex32.data(), extendedIndex32.size());
    require(extendedIndex32Materialized && extendedIndex32Materialized->Materialized && extendedIndex32Materialized->Materialized->Memory.RexIndexBase == 2, "A 32-bit store indexed by an extended register through VEX.X was rejected as absolute");
    const Bytes extendedSource32 = {0x67, 0xC4, 0x41, 0x7E, 0x7F, 0x45, 0x00};
    const auto extendedSource32Materialized = Codegen::DecodeVexWideStore(extendedSource32.data(), extendedSource32.size());
    require(extendedSource32Materialized && extendedSource32Materialized->Materialized && extendedSource32Materialized->Materialized->Source == 8 && extendedSource32Materialized->Materialized->Memory.Prefixes == Bytes{0x67}, "A 32-bit wide store from an extended register lost its source or prefixes");
    const Bytes segmentSource32 = {0x65, 0x67, 0xC5, 0xFE, 0x7F, 0x07};
    const auto segmentSource32Materialized = Codegen::DecodeVexWideStore(segmentSource32.data(), segmentSource32.size());
    require(segmentSource32Materialized && segmentSource32Materialized->Materialized && segmentSource32Materialized->Materialized->Source == 0 && segmentSource32Materialized->Materialized->Memory.Prefixes == Bytes{0x65, 0x67}, "A segment-prefixed 32-bit wide store lost its prefixes");
    const Bytes address32Base = {0x67, 0xC5, 0xFC, 0x11, 0x47, 0x68};
    const auto address32Match = rosetta32->Match(address32Base.data(), address32Base.size());
    require(address32Match && address32Match->Lowering == Codegen::Amd64OnlyLowering::Trampoline && Bytes(address32Match->StubBody.begin(), address32Match->StubBody.begin() + static_cast<std::ptrdiff_t>(address32Match->ReturnBranchOffset)) == Bytes{0x48, 0x8D, 0x64, 0x24, 0x80, 0x9C, 0x50, 0x51, 0x67, 0x48, 0x8D, 0x47, 0x68, 0xC4, 0xE3, 0x7D, 0x19, 0x00, 0x00, 0xC4, 0xE3, 0x7D, 0x19, 0x40, 0x10, 0x01, 0x59, 0x58, 0x9D, 0x48, 0x8D, 0xA4, 0x24, 0x80, 0x00, 0x00, 0x00}, "A 32-bit addressed wide store did not lower through the spill scaffold with an effective address and two 128-bit halves");
    const Bytes absolute32Overflow = {0x67, 0xC5, 0xFC, 0x11, 0x04, 0x25, 0xF8, 0xFF, 0xFF, 0xFF};
    requireFailure([&] { (void)Codegen::DecodeVexWideStore(absolute32Overflow.data(), absolute32Overflow.size()); }, "A 32-bit absolute 256-bit store whose upper half crosses the address boundary was split");
    const Bytes absolute64 = {0xC5, 0xFC, 0x11, 0x04, 0x25, 0xF8, 0xFF, 0xFF, 0x7F};
    requireFailure([&] { (void)Codegen::DecodeVexWideStore(absolute64.data(), absolute64.size()); }, "A 64-bit absolute 256-bit store whose upper half has no signed displacement was kept");
    requireFailure([] { Codegen::StubBodyBuilder body; body.RipRelative(Bytes{0x90}, 0, 0); }, "A RIP-relative displacement outside its instruction was relocated");
    const auto rosetta = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const Bytes store = {0xC4, 0xC1, 0x7C, 0x11, 0x47, 0x68};
    const auto lowered = rosetta->Match(store.data(), store.size());
    require(lowered && lowered->Lowering == Codegen::Amd64OnlyLowering::Trampoline && !lowered->Optional && lowered->RelocatableWindow && lowered->InstructionName == "256-bit store", "A 256-bit store was not lowered through a required stub that may move its neighbours for Rosetta");
    Bytes expectedBody = cases.back().Low;
    expectedBody.insert(expectedBody.end(), cases.back().High.begin(), cases.back().High.end());
    require(Bytes(lowered->StubBody.begin(), lowered->StubBody.begin() + static_cast<std::ptrdiff_t>(lowered->ReturnBranchOffset)) == expectedBody, "The 256-bit store stub is not the two halves");
    const std::vector<std::span<const std::uint8_t>> pair = {std::span<const std::uint8_t>(cases[0].Original), std::span<const std::uint8_t>(rip)};
    const auto sequence = rosetta->MatchSequence(pair, {});
    require(sequence && sequence->Relocations.size() == 2 && sequence->Relocations[0].SiteTarget == 4 + 8 + 0x100 && sequence->Relocations[1].SiteTarget == 4 + 8 + 0x110, "A RIP-relative 256-bit store after another is not relocated from its place in the site");
    require(!Codegen::MakeAmd64OnlyInstructionMatcher()->Match(store.data(), store.size()).has_value(), "A 256-bit store was split for an Intel host");
    const std::vector<std::span<const std::uint8_t>> single = {std::span<const std::uint8_t>(store)};
    require(!Codegen::MakeAmd64OnlyInstructionMatcher()->MatchSequence(single, {}).has_value(), "A 256-bit store was split in a sequence for an Intel host");
}

void converterWideStoreWindows() {
    const auto converter = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta);
    const Bytes store = {0xC5, 0xFC, 0x11, 0x07};
    Bytes halves = {0xC5, 0xF8, 0x11, 0x07, 0xC4, 0xE3, 0x7D, 0x19, 0x47, 0x10, 0x01};
    const auto convert = [&](const Bytes& text) {
        Bytes file(0x300 + text.size(), 0xCC);
        std::copy(text.begin(), text.end(), file.begin() + 0x200);
        return converter->Convert(file, {segmentHeader(text.size())});
    };
    const auto body = [](const Codegen::TrampolineSite& site) {
        return Bytes(site.Body.begin(), site.Body.begin() + static_cast<std::ptrdiff_t>(site.ReturnBranchOffset));
    };
    const auto withStore = [&](Bytes before, const Bytes& after) {
        before.insert(before.end(), store.begin(), store.end());
        before.insert(before.end(), after.begin(), after.end());
        return before;
    };

    const auto returned = convert(withStore({}, {0xC3}));
    Bytes expected = halves;
    expected.push_back(0xC3);
    require(returned.Trampolines.size() == 1 && returned.KeptCount == 0 && returned.Reports.size() == 1 && returned.Reports[0].InstructionName == "256-bit store", "A 256-bit store followed by a return was not moved");
    require(returned.Trampolines[0].Offset == 0x200 && returned.Trampolines[0].Length == 5 && body(returned.Trampolines[0]) == expected, "A 256-bit store followed by a return did not end its stub with the return");

    const auto called = convert(withStore({}, {0xE8, 0x10, 0x00, 0x00, 0x00}));
    require(called.Trampolines.size() == 1 && called.Trampolines[0].Offset == 0x200 && called.Trampolines[0].Length == 9, "A 256-bit store followed by a call did not take the call");
    const auto& call = called.Trampolines[0];
    expected = halves;
    expected.insert(expected.end(), {0x48, 0x8D, 0x64, 0x24, 0xF8, 0x50, 0x48, 0x8D, 0x05, 0, 0, 0, 0, 0x48, 0x89, 0x44, 0x24, 0x08, 0x58, 0xE9, 0, 0, 0, 0});
    require(body(call) == expected, "A moved call does not push its original return address and jump");
    require(call.Relocations.size() == 2 && call.Relocations[0].DisplacementOffset == halves.size() + 9 && call.Relocations[0].SiteTarget == 9 && call.Relocations[1].DisplacementOffset == halves.size() + 20 && call.Relocations[1].SiteTarget == 9 + 0x10, "A moved call returns to or calls the wrong address");

    const auto branched = convert(withStore({}, {0x75, 0x10, 0x90}));
    require(branched.Trampolines.size() == 1 && branched.Trampolines[0].Length == 6, "A 256-bit store followed by a short conditional branch did not take the branch");
    const auto& jcc = branched.Trampolines[0];
    expected = halves;
    expected.insert(expected.end(), {0x0F, 0x85, 0, 0, 0, 0});
    require(body(jcc) == expected && jcc.Relocations.size() == 1 && jcc.Relocations[0].SiteTarget == 6 + 0x10, "A moved short conditional branch was not re-encoded with a 32-bit displacement to its target");

    const auto jumped = convert(withStore({}, {0xEB, 0x10, 0x90}));
    expected = halves;
    expected.insert(expected.end(), {0xE9, 0, 0, 0, 0});
    require(jumped.Trampolines.size() == 1 && body(jumped.Trampolines[0]) == expected && jumped.Trampolines[0].Relocations.size() == 1 && jumped.Trampolines[0].Relocations[0].SiteTarget == 6 + 0x10, "A moved short jump was not re-encoded with a 32-bit displacement to its target");

    const auto longBranched = convert(withStore({}, {0x0F, 0x85, 0x10, 0x00, 0x00, 0x00}));
    expected = halves;
    expected.insert(expected.end(), {0x0F, 0x85, 0, 0, 0, 0});
    require(longBranched.Trampolines.size() == 1 && longBranched.Trampolines[0].Length == 10 && body(longBranched.Trampolines[0]) == expected && longBranched.Trampolines[0].Relocations.size() == 1 && longBranched.Trampolines[0].Relocations[0].SiteTarget == 10 + 0x10, "A moved conditional branch with a 32-bit displacement does not reach its target");

    const auto entered = convert(withStore({0x48, 0x83, 0xC1, 0x01}, {0xC3, 0xEB, 0xFD}));
    expected = {0x48, 0x83, 0xC1, 0x01};
    expected.insert(expected.end(), halves.begin(), halves.end());
    require(entered.Trampolines.size() == 1 && entered.Trampolines[0].Offset == 0x200 && entered.Trampolines[0].Length == 8 && body(entered.Trampolines[0]) == expected, "A 256-bit store before a branch target did not take room from the instruction before it");

    Bytes adds;
    for (int index = 0; index < 4; ++index)
        adds.insert(adds.end(), {0x48, 0x83, 0xC1, 0x01});
    Bytes after = {0xC3, 0xEB, 0xFD};
    after.insert(after.end(), adds.begin(), adds.end());
    const auto island = convert(withStore({0xE8, 0x00, 0x00, 0x00, 0x00}, after));
    require(island.Trampolines.size() == 3 && island.KeptCount == 0, "A 256-bit store with no movable neighbours was not lowered through an island");
    const auto& moved = island.Trampolines[0];
    const auto& lowered = island.Trampolines[1];
    const auto& shortJump = island.Trampolines[2];
    expected = adds;
    expected.insert(expected.end(), {0xE9, 0, 0, 0, 0});
    require(moved.Offset == 0x20C && moved.Length == 8 && body(moved) == expected && moved.Relocations.size() == 1 && moved.Relocations[0].SiteTarget == 16, "The instructions under the island were not moved and continued after it");
    expected = halves;
    expected.insert(expected.end(), {0xE9, 0, 0, 0, 0});
    require(lowered.Offset == 0x214 && lowered.Length == 5 && body(lowered) == expected && lowered.Relocations.size() == 1 && lowered.Relocations[0].SiteTarget == -11, "The island does not store both halves and return after the original store");
    require(Bytes(island.Bytes.begin() + 0x205, island.Bytes.begin() + 0x209) == store && shortJump.InPlace && shortJump.Offset == 0x205 && shortJump.Length == 4 && shortJump.OriginalBytes == store && shortJump.Body == Bytes{0xEB, 0x0D, 0xCC, 0xCC}, "The 256-bit store was not replaced by an in-place short jump to its island");

    requireFailure([&] { (void)convert(withStore({0xE8, 0x00, 0x00, 0x00, 0x00}, {0xC3, 0xEB, 0xFD})); }, "A 256-bit store with no room for a stub jump was kept");

    const auto paired = convert(withStore({}, {0xC5, 0xFC, 0x11, 0x0E, 0xC3}));
    expected = halves;
    expected.insert(expected.end(), {0xC5, 0xF8, 0x11, 0x0E, 0xC4, 0xE3, 0x7D, 0x19, 0x4E, 0x10, 0x01});
    require(paired.Trampolines.size() == 1 && paired.Trampolines[0].Length == 8 && body(paired.Trampolines[0]) == expected && paired.Reports.size() == 1, "A 256-bit store followed by another was not lowered with it in one stub");

    const auto withRdseed = convert(withStore({}, {0x0F, 0xC7, 0xF8, 0xC3}));
    expected = halves;
    expected.insert(expected.end(), {0x0F, 0xC7, 0xF0});
    require(withRdseed.Trampolines.size() == 1 && withRdseed.Trampolines[0].Length == 7 && body(withRdseed.Trampolines[0]) == expected && withRdseed.Reports.size() == 1, "A 256-bit store followed by an in-place site did not move its replacement into the stub");

    const auto withXsaveopt = convert(withStore({}, {0x0F, 0xAE, 0x37, 0xC3}));
    expected = halves;
    expected.insert(expected.end(), {0x0F, 0xAE, 0x27});
    require(withXsaveopt.Trampolines.size() == 1 && withXsaveopt.Trampolines[0].Length == 7 && body(withXsaveopt.Trampolines[0]) == expected && withXsaveopt.Reports.size() == 1, "A 256-bit store followed by XSAVEOPT did not move its XSAVE replacement into the stub");

    const auto withRipXsaveopt = convert(withStore({}, {0x0F, 0xAE, 0x35, 0x40, 0x00, 0x00, 0x00, 0xC3}));
    expected = halves;
    expected.insert(expected.end(), {0x0F, 0xAE, 0x25, 0x00, 0x00, 0x00, 0x00});
    require(withRipXsaveopt.Trampolines.size() == 1 && withRipXsaveopt.Trampolines[0].Length == 11 && body(withRipXsaveopt.Trampolines[0]) == expected && withRipXsaveopt.Trampolines[0].Relocations.size() == 1 && withRipXsaveopt.Trampolines[0].Relocations[0].SiteTarget == 0x4B && withRipXsaveopt.Trampolines[0].Relocations[0].InstructionEnd == 18, "A 256-bit store followed by a RIP-relative XSAVEOPT did not relocate its XSAVE replacement");

    const auto withClwb = convert(withStore({}, {0x66, 0x0F, 0xAE, 0x37, 0xC3}));
    expected = halves;
    expected.insert(expected.end(), {0x0F, 0x1F, 0x40, 0x00});
    require(withClwb.Trampolines.size() == 1 && withClwb.Trampolines[0].Length == 8 && body(withClwb.Trampolines[0]) == expected, "A 256-bit store followed by CLWB did not move its replacement into the stub");

    const auto withRipStore = convert(withStore({}, {0xF3, 0x0F, 0x2B, 0x05, 0x40, 0x00, 0x00, 0x00, 0xC3}));
    expected = halves;
    expected.insert(expected.end(), {0xF3, 0x0F, 0x11, 0x05, 0x00, 0x00, 0x00, 0x00});
    require(withRipStore.Trampolines.size() == 1 && withRipStore.Trampolines[0].Length == 12 && body(withRipStore.Trampolines[0]) == expected && withRipStore.Trampolines[0].Relocations.size() == 1 && withRipStore.Trampolines[0].Relocations[0].SiteTarget == 0x4C && withRipStore.Trampolines[0].Relocations[0].InstructionEnd == 19, "A 256-bit store followed by a RIP-relative in-place site did not relocate its replacement");

    const Bytes push = {0x48, 0x8D, 0x64, 0x24, 0xF8, 0x50, 0x48, 0x8D, 0x05, 0, 0, 0, 0, 0x48, 0x89, 0x44, 0x24, 0x08, 0x58};
    const auto ripCalled = convert(withStore({}, {0xFF, 0x15, 0x10, 0x00, 0x00, 0x00}));
    expected = halves;
    expected.insert(expected.end(), push.begin(), push.end());
    expected.insert(expected.end(), {0xFF, 0x25, 0, 0, 0, 0});
    const auto& ripCall = ripCalled.Trampolines[0];
    require(ripCalled.Trampolines.size() == 1 && ripCall.Length == 10 && body(ripCall) == expected, "A moved call through a RIP-relative pointer does not push its original return address and jump through the pointer");
    require(ripCall.Relocations.size() == 2 && ripCall.Relocations[0].SiteTarget == 10 && ripCall.Relocations[1].DisplacementOffset == halves.size() + 21 && ripCall.Relocations[1].SiteTarget == 10 + 0x10, "A moved call through a RIP-relative pointer returns to or reads the wrong address");

    const auto ripJumped = convert(withStore({}, {0xFF, 0x25, 0x10, 0x00, 0x00, 0x00}));
    expected = halves;
    expected.insert(expected.end(), {0xFF, 0x25, 0, 0, 0, 0});
    require(ripJumped.Trampolines.size() == 1 && body(ripJumped.Trampolines[0]) == expected && ripJumped.Trampolines[0].Relocations.size() == 1 && ripJumped.Trampolines[0].Relocations[0].SiteTarget == 10 + 0x10, "A moved jump through a RIP-relative pointer reads the wrong address");

    const auto relaxed = convert(withStore({}, {0x67, 0xE8, 0x10, 0x00, 0x00, 0x00}));
    expected = halves;
    expected.insert(expected.end(), push.begin(), push.end());
    expected.insert(expected.end(), {0xE9, 0, 0, 0, 0});
    require(relaxed.Trampolines.size() == 1 && relaxed.Trampolines[0].Length == 10 && body(relaxed.Trampolines[0]) == expected && relaxed.Trampolines[0].Relocations.size() == 2 && relaxed.Trampolines[0].Relocations[1].SiteTarget == 10 + 0x10, "A call with an address-size prefix was not moved like a call");

    const Bytes add = {0x48, 0x83, 0xC1, 0x01};
    for (const auto& follower : {Bytes{0xFF, 0xD0}, Bytes{0xE3, 0x10}, Bytes{0x66, 0x75, 0x10}}) {
        const auto preceded = convert(withStore(add, follower));
        expected = add;
        expected.insert(expected.end(), halves.begin(), halves.end());
        require(!preceded.Trampolines.empty() && preceded.Trampolines[0].Offset == 0x200 && preceded.Trampolines[0].Length == 8 && body(preceded.Trampolines[0]) == expected, "A 256-bit store moved a following instruction that cannot leave its place instead of the one before it");
    }
    const auto flushed = convert(withStore(add, {0x66, 0x0F, 0xAE, 0x37}));
    expected = halves;
    expected.insert(expected.end(), {0x0F, 0x1F, 0x40, 0x00});
    require(flushed.Trampolines.size() == 1 && flushed.ReplacedCount == 1 && flushed.Trampolines[0].Offset == 0x204 &&
            flushed.Trampolines[0].Length == 8 && body(flushed.Trampolines[0]) == expected,
            "A 256-bit store did not move its following CLWB as a NOP");

    const Bytes fsRead = {0x66, 0x66, 0x66, 0x64, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00};
    const Bytes gsRead = {0x65, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00};
    for (const auto& segmentRead : {fsRead, gsRead}) {
        const auto beforeSegment = convert(withStore(add, segmentRead));
        expected = add;
        expected.insert(expected.end(), halves.begin(), halves.end());
        require(beforeSegment.Trampolines.size() == 1 && beforeSegment.Trampolines[0].Offset == 0x200 && beforeSegment.Trampolines[0].Length == 8 && body(beforeSegment.Trampolines[0]) == expected, "A 256-bit store moved a following FS or GS access, which the macOS writer cannot rewrite in a stub, instead of the instruction before it");
        const auto onlySegment = convert(withStore({}, segmentRead));
        expected = halves;
        expected.insert(expected.end(), segmentRead.begin(), segmentRead.end());
        require(onlySegment.Trampolines.size() == 1 && onlySegment.Trampolines[0].Offset == 0x200 && onlySegment.Trampolines[0].Length == store.size() + segmentRead.size() && body(onlySegment.Trampolines[0]) == expected, "A 256-bit store with no other movable neighbour did not fall back to the following FS or GS access");
    }

    Bytes throwing = {0xC3, 0xEB, 0xFD};
    for (int index = 0; index < 3; ++index)
        throwing.insert(throwing.end(), add.begin(), add.end());
    throwing.insert(throwing.end(), {0xFF, 0xD0});
    throwing.insert(throwing.end(), adds.begin(), adds.end());
    const auto farther = convert(withStore({0xE8, 0x00, 0x00, 0x00, 0x00}, throwing));
    require(farther.Trampolines.size() == 3 && farther.Trampolines[0].Offset == 0x21A && farther.Trampolines[1].Offset == 0x222, "An island that would move a register call was not passed over for the next one");
    require(farther.Trampolines[2].InPlace && farther.Trampolines[2].Offset == 0x205 && Bytes(farther.Trampolines[2].Body.begin(), farther.Trampolines[2].Body.begin() + 2) == Bytes{0xEB, 0x1B}, "The 256-bit store does not jump to the island after the register call");

    Bytes reentered = {0xFF, 0xD0, 0xEB, 0xF8};
    reentered.insert(reentered.end(), adds.begin(), adds.end());
    const auto beyondStore = convert(withStore(Bytes(adds.begin(), adds.begin() + 8), reentered));
    require(beyondStore.Trampolines.size() == 3 && beyondStore.Trampolines[0].Offset == 0x210 && beyondStore.Trampolines[1].Offset == 0x218, "An island before a 256-bit store that is a branch target took the store with it");
    require(beyondStore.Trampolines[2].InPlace && beyondStore.Trampolines[2].Offset == 0x208 && Bytes(beyondStore.Trampolines[2].Body.begin(), beyondStore.Trampolines[2].Body.begin() + 2) == Bytes{0xEB, 0x0E}, "The 256-bit store that is a branch target does not jump to the island after it");

    const Bytes farCall = {0xE8, 0x40, 0x00, 0x00, 0x00};
    Bytes claimedFirst = {0xFF, 0xD0};
    claimedFirst.insert(claimedFirst.end(), adds.begin(), adds.end());
    const auto afterSequence = convert(withStore({0xC5, 0xF8, 0x53, 0xC1, 0x48, 0x83, 0xC1, 0x01}, claimedFirst));
    require(afterSequence.Trampolines.size() == 4 && afterSequence.Trampolines[0].Offset == 0x200 && afterSequence.Trampolines[0].Length == 8 && afterSequence.Trampolines[1].Offset == 0x20E && afterSequence.Trampolines[2].Offset == 0x216 && afterSequence.Trampolines[3].InPlace && afterSequence.Trampolines[3].Offset == 0x208, "A 256-bit store moved an instruction already moved into the stub of the instruction before it");

    Bytes pendingRun = {0xFF, 0xD0, 0x48, 0x83, 0xC1, 0x01, 0xC5, 0xFC, 0x11, 0x47, 0x10};
    pendingRun.insert(pendingRun.end(), adds.begin(), adds.end());
    const auto pendingIsland = convert(withStore(farCall, pendingRun));
    require(pendingIsland.Trampolines.size() == 4 && pendingIsland.Trampolines[0].Offset == 0x214 && pendingIsland.Trampolines[1].Offset == 0x21C && pendingIsland.Trampolines[2].InPlace && pendingIsland.Trampolines[2].Offset == 0x205 && pendingIsland.Trampolines[3].Offset == 0x20F && pendingIsland.Trampolines[3].Length == 5, "An island moved the call before a 256-bit store or another store that still needs its own stub");

    Bytes enteredRun = {0xFF, 0xD0};
    for (int index = 0; index < 6; ++index)
        enteredRun.insert(enteredRun.end(), add.begin(), add.end());
    enteredRun.insert(enteredRun.end(), {0xEB, 0xEE});
    const auto enteredIsland = convert(withStore(farCall, enteredRun));
    require(enteredIsland.Trampolines.size() == 3 && enteredIsland.Trampolines[0].Offset == 0x213 && enteredIsland.Trampolines[1].Offset == 0x21B && enteredIsland.Trampolines[2].InPlace && enteredIsland.Trampolines[2].Offset == 0x205, "An island was placed over a branch target");

    Bytes returning = {0xFF, 0xD0};
    for (int index = 0; index < 3; ++index)
        returning.insert(returning.end(), add.begin(), add.end());
    returning.push_back(0xC3);
    const auto returnIsland = convert(withStore(farCall, returning));
    expected = Bytes(adds.begin(), adds.begin() + 12);
    expected.push_back(0xC3);
    require(returnIsland.Trampolines.size() == 3 && returnIsland.Trampolines[0].Offset == 0x20B && body(returnIsland.Trampolines[0]) == expected && returnIsland.Trampolines[2].InPlace && returnIsland.Trampolines[2].Offset == 0x205, "Instructions moved for an island that end in a return jump back after it");

    const auto intoStore = convert(withStore({0x73, 0x01}, {0xC3}));
    expected = halves;
    expected.push_back(0xC3);
    require(intoStore.Trampolines.size() == 1 && intoStore.Trampolines[0].Offset == 0x202 && intoStore.Trampolines[0].Length == 5 && body(intoStore.Trampolines[0]) == expected, "A branch into the middle of a 256-bit store, where no scanned instruction starts, kept the store");

    const auto intoFollower = convert(withStore({0x73, 0x06}, {0x48, 0x83, 0xC1, 0x01, 0xC3}));
    require(intoFollower.Trampolines.size() == 1 && intoFollower.Trampolines[0].Offset == 0x202 && intoFollower.Trampolines[0].Length == 8, "A branch into the middle of an instruction moved with a 256-bit store kept the store");

    const auto afterBranch = convert(withStore({0x75, 0x10}, {0xFF, 0xD0}));
    expected = {0x0F, 0x85, 0, 0, 0, 0};
    expected.insert(expected.end(), halves.begin(), halves.end());
    require(afterBranch.Trampolines.size() == 1 && afterBranch.Trampolines[0].Offset == 0x200 && afterBranch.Trampolines[0].Length == 6 && body(afterBranch.Trampolines[0]) == expected && afterBranch.Trampolines[0].Relocations[0].SiteTarget == 2 + 0x10, "A 256-bit store after a conditional branch did not take the branch");

    Bytes far = adds;
    far.resize(8);
    for (int index = 0; index < 60; ++index)
        far.insert(far.end(), {0xFF, 0xD0});
    far.insert(far.end(), adds.begin(), adds.end());
    for (int index = 0; index < 70; ++index)
        far.insert(far.end(), {0xFF, 0xD0});
    Bytes tail;
    for (int index = 0; index < 11; ++index)
        tail.insert(tail.end(), {0xFF, 0xD0});
    tail.insert(tail.end(), {0x90, 0x90});
    requireFailure([&] { (void)convert(withStore(far, tail)); }, "A 256-bit store whose movable neighbours are all beyond a short jump was kept");
}

void converterWideStoreKeepsSegmentAccesses() {
    const auto converter = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta, {}, true);
    const auto fallback = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta);
    const Bytes store = {0xC5, 0xFC, 0x11, 0x07};
    const Bytes fsRead = {0x66, 0x66, 0x66, 0x64, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00};
    const Bytes gsRead = {0x65, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00};
    const Bytes add = {0x48, 0x83, 0xC1, 0x01};
    const auto convert = [](const auto& lowering, const Bytes& text) {
        Bytes file(0x300 + text.size(), 0xCC);
        std::copy(text.begin(), text.end(), file.begin() + 0x200);
        return lowering->Convert(file, {segmentHeader(text.size())});
    };
    const auto covers = [](const Codegen::ConvertResult& result, const std::uint64_t begin, const std::uint64_t end) {
        return std::ranges::any_of(result.Trampolines, [&](const Codegen::TrampolineSite& site) { return site.Offset < 0x200 + end && 0x200 + begin < site.Offset + site.Length; });
    };
    for (const auto& segmentRead : {fsRead, gsRead}) {
        Bytes text = {0xE8, 0x00, 0x00, 0x00, 0x00};
        text.insert(text.end(), store.begin(), store.end());
        text.insert(text.end(), segmentRead.begin(), segmentRead.end());
        for (int index = 0; index < 4; ++index)
            text.insert(text.end(), add.begin(), add.end());
        const auto access = 5 + store.size();
        const auto kept = convert(converter, text);
        require(kept.KeptCount == 0 && kept.Trampolines.size() == 3, "A 256-bit store before an FS or GS access was not lowered through an island when segment accesses must stay in place");
        require(!covers(kept, access, access + segmentRead.size()), "A 256-bit store moved an FS or GS access that must stay in place for the macOS writer");
        const auto moved = convert(fallback, text);
        require(covers(moved, access, access + segmentRead.size()), "Without the option, a 256-bit store with no other movable neighbour no longer falls back to the following FS or GS access");
        Bytes alone = store;
        alone.insert(alone.end(), segmentRead.begin(), segmentRead.end());
        bool refused = false;
        try {
            static_cast<void>(convert(converter, alone));
        } catch (const Codegen::CodegenException&) {
            refused = true;
        }
        require(refused, "A 256-bit store whose only room is an FS or GS access did not fail when segment accesses must stay in place");
    }
    for (const auto& [prefixedXsaveopt, rewrittenXsave] : {
        std::pair{Bytes{0x65, 0x0F, 0xAE, 0x37}, Bytes{0x65, 0x0F, 0xAE, 0x27}},
        std::pair{Bytes{0x64, 0x0F, 0xAE, 0x34, 0x25, 0x40, 0x00, 0x00, 0x00}, Bytes{0x64, 0x0F, 0xAE, 0x24, 0x25, 0x40, 0x00, 0x00, 0x00}}
    }) {
        Bytes text = {0xE8, 0x00, 0x00, 0x00, 0x00};
        text.insert(text.end(), store.begin(), store.end());
        text.insert(text.end(), prefixedXsaveopt.begin(), prefixedXsaveopt.end());
        for (int index = 0; index < 4; ++index)
            text.insert(text.end(), add.begin(), add.end());
        const auto access = 5 + store.size();
        const auto kept = convert(converter, text);
        require(kept.KeptCount == 0 && kept.ReplacedCount == 1 && kept.Trampolines.size() == 3, "A 256-bit store before a segment-prefixed XSAVEOPT did not use an island and rewrite XSAVEOPT in place");
        require(!covers(kept, access, access + prefixedXsaveopt.size()), "A 256-bit store moved a segment-prefixed XSAVEOPT that must stay in place");
        require(Bytes(kept.Bytes.begin() + 0x200 + static_cast<std::ptrdiff_t>(access), kept.Bytes.begin() + 0x200 + static_cast<std::ptrdiff_t>(access + rewrittenXsave.size())) == rewrittenXsave, "Kept segment-prefixed XSAVEOPT after a 256-bit store was not rewritten to XSAVE in place");
        const auto moved = convert(fallback, text);
        require(covers(moved, access, access + prefixedXsaveopt.size()), "Without keepSegmentAccesses, a 256-bit store did not fall back to a following segment-prefixed XSAVEOPT");
        Bytes alone = store;
        alone.insert(alone.end(), prefixedXsaveopt.begin(), prefixedXsaveopt.end());
        requireFailure([&] { (void)convert(converter, alone); }, "A 256-bit store whose only room is a segment-prefixed XSAVEOPT did not fail when segment accesses must stay in place");
    }
}

void converterIslandIndirectEntries() {
    const auto converter = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta);
    const Bytes prologue = {0x55, 0x48, 0x89, 0xE5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53, 0xC3};
    for (const auto& padding : {Bytes{0xCC, 0xCC}, Bytes{0x66, 0x90}, Bytes{0x0F, 0x1F, 0x00}, Bytes{}}) {
        Bytes text = {0xE8, 0x40, 0x00, 0x00, 0x00, 0xC5, 0xFC, 0x11, 0x07, 0xC3, 0xEB, 0xFD};
        text.insert(text.end(), padding.begin(), padding.end());
        const auto entry = static_cast<Domain::FileByteOffset>(0x200 + text.size());
        text.insert(text.end(), prologue.begin(), prologue.end());
        Bytes file(0x300 + text.size(), 0xCC);
        std::copy(text.begin(), text.end(), file.begin() + 0x200);
        const auto result = converter->Convert(file, {segmentHeader(text.size())});
        require(result.Trampolines.size() == 3 && result.KeptCount == 0, "A 256-bit store before a function that only a pointer reaches was not lowered through an island");
        for (const auto& site : result.Trampolines)
            require(site.Offset >= entry || site.Offset + site.Length <= entry, "An island covered the entry of a function that follows a jump and its padding");
        require(result.Trampolines[0].Offset == entry, "An island next to a function that follows a jump and its padding did not start at its entry");
    }
}

void converterIslandInTrapPadding() {
    const auto converter = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta);
    Bytes text = {0xE8, 0x40, 0x00, 0x00, 0x00, 0xC5, 0xFC, 0x11, 0x07, 0xC3, 0xEB, 0xFD};
    const Bytes padding(15, 0xCC);
    text.insert(text.end(), padding.begin(), padding.end());
    const auto entry = static_cast<Domain::FileByteOffset>(0x200 + text.size());
    text.insert(text.end(), {0xE9, 0x00, 0x01, 0x00, 0x00});
    Bytes file(0x300 + text.size(), 0xCC);
    std::copy(text.begin(), text.end(), file.begin() + 0x200);
    const auto result = converter->Convert(file, {segmentHeader(text.size())});
    require(result.Trampolines.size() == 3 && result.KeptCount == 0, "A 256-bit store before int3 padding and a function that cannot move was not lowered through an island");
    for (const auto& site : result.Trampolines)
        require(site.Offset + site.Length <= entry, "An island in the int3 padding after a jump ran into the next function");
}

void converterIslandAfterTargetedReturn() {
    const auto converter = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta, {}, true);
    const auto convert = [&](bool entryIntoPadding, bool regularIsland = false) {
        Bytes text = {
            0x75, 0x14,
            0x74, 0x09,
            0xC5, 0xFC, 0x11, 0x47, 0x10,
            0xC5, 0xFC, 0x11, 0x07,
            0xC3
        };
        if (entryIntoPadding)
            text[1] = 0x0D;
        text.insert(text.end(), 8, 0xCC);
        text.push_back(0xC3);
        if (regularIsland)
            text.insert(text.end(), {0x55, 0x48, 0x89, 0xE5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53, 0xC3});
        Bytes file(0x200 + text.size());
        std::copy(text.begin(), text.end(), file.begin() + 0x200);
        return converter->Convert(file, {segmentHeader(text.size())});
    };
    const auto result = convert(false);
    require(result.Trampolines.size() == 3 && result.KeptCount == 0, "A short store next to a targeted return did not use the trap padding");
    const auto& shortJump = result.Trampolines[2];
    require(result.Bytes[0x209] == 0xC5 && shortJump.InPlace && shortJump.Offset == 0x209 && shortJump.Length == 4 && shortJump.Body == Bytes{0xEB, 0x04, 0xCC, 0xCC}, "The short jump did not land in the trap padding");
    require(result.Bytes[0x20D] == 0xC3, "The targeted return was changed");
    require(result.Bytes[0x20E] == 0xCC, "The first trap after the return was changed");
    const auto& island = result.Trampolines[1];
    require(island.Offset == 0x20F && island.Length == 5, "The island was not confined to the trap padding");
    require(!island.Relocations.empty() && island.Relocations.back().SiteTarget == -2, "The island did not return to the original return instruction");
    requireFailure([&] { (void)convert(true); }, "The island replaced a branch target in the trap padding");

    const auto regular = convert(false, true);
    require(regular.KeptCount == 0 && regular.Trampolines.size() == 4 && regular.Trampolines[2].Offset >= 0x217 && regular.Trampolines[3].InPlace && regular.Trampolines[3].Offset == 0x209, "The return padding took precedence over a regular island");
    require(regular.Bytes[0x20F] == 0xCC, "The return padding was used when a regular island was available");
}

void converterClaimedFollower() {
    const auto converter = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta);
    for (const auto& [shortInstruction, name] : {std::pair{Bytes{0x0F, 0x53, 0xCA}, "RCPPS"}, std::pair{Bytes{0xF3, 0x0F, 0xC7, 0xF8}, "RDPID"}}) {
        Bytes file(0x300, 0xCC);
        Bytes text = {0x74, 0x06, 0xEB, 0x00, 0xC5, 0xFC, 0x11, 0x07};
        text.insert(text.end(), shortInstruction.begin(), shortInstruction.end());
        for (int index = 0; index < 4; ++index)
            text.insert(text.end(), {0x48, 0x01, 0xC8});
        text.insert(text.end(), 8, 0x90);
        text.push_back(0xC3);
        std::copy(text.begin(), text.end(), file.begin() + 0x200);
        const auto result = converter->Convert(file, {segmentHeader(text.size())});
        for (std::size_t left = 0; left < result.Trampolines.size(); ++left) {
            for (std::size_t right = left + 1; right < result.Trampolines.size(); ++right) {
                const auto& a = result.Trampolines[left];
                const auto& b = result.Trampolines[right];
                require(a.Offset + a.Length <= b.Offset || b.Offset + b.Length <= a.Offset, "A short instruction's site overlaps instructions another stub already moved");
            }
        }
        bool kept = false;
        for (const auto& report : result.Reports)
            kept = kept || (report.InstructionName == name && report.Lowering == Codegen::Amd64OnlyLowering::Kept);
        require(result.KeptCount == 1 && kept, "An optional short instruction followed by moved instructions was not kept");
    }
}

void converterWideStoreIslandAcrossInt64Max() {
    const auto converter = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta);
    Bytes text = {0xE8, 0x00, 0x00, 0x00, 0x00, 0xC5, 0xFC, 0x11, 0x07, 0xC3, 0xEB, 0xFD};
    for (int index = 0; index < 4; ++index)
        text.insert(text.end(), {0x48, 0x83, 0xC1, 0x01});
    const auto convertAt = [&](const std::uint64_t base) {
        Bytes file(0x300 + text.size(), 0xCC);
        std::copy(text.begin(), text.end(), file.begin() + 0x200);
        return converter->Convert(file, {{1, 5, 0x200, base, 0, text.size(), text.size(), 16}});
    };
    const auto low = convertAt(0x1000);
    const auto high = convertAt(0x8000000000000000 - 0x10);
    require(high.Trampolines.size() == 3 && high.KeptCount == 0, "A 256-bit store just below 2^63 was not lowered through an island above it");
    require(high.Bytes == low.Bytes, "An island across 2^63 changed the segment bytes");
    for (std::size_t index = 0; index < 3; ++index) {
        const auto& site = high.Trampolines[index];
        const auto& reference = low.Trampolines[index];
        require(site.Offset == reference.Offset && site.Length == reference.Length && site.Body == reference.Body && site.InPlace == reference.InPlace, "An island across 2^63 changed a trampoline");
        require(site.Relocations.size() == reference.Relocations.size(), "An island across 2^63 changed the number of relocations");
        for (std::size_t relocation = 0; relocation < site.Relocations.size(); ++relocation)
            require(site.Relocations[relocation].DisplacementOffset == reference.Relocations[relocation].DisplacementOffset &&
                    site.Relocations[relocation].SiteTarget == reference.Relocations[relocation].SiteTarget, "An island across 2^63 changed where a stub jumps");
    }
    require(high.Trampolines[2].InPlace && high.Trampolines[2].Offset == 0x205 && high.Trampolines[2].Body == Bytes{0xEB, 0x0D, 0xCC, 0xCC}, "The short jump to an island across 2^63 has the wrong displacement");
}

void converterAddressSizeJumpTableTargets() {
    const auto converter = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta);
    const Bytes dispatch = {0x48, 0x63, 0x04, 0x81, 0x48, 0x01, 0xC8, 0xFF, 0xE0, 0x48, 0x83, 0xC1, 0x01, 0xC5, 0xFC, 0x11, 0x07, 0x48, 0x83, 0xC2, 0x01, 0xC3};
    for (const bool addressSize32 : {false, true}) {
        for (const std::uint8_t segment : {0x00, 0x64, 0x65}) {
            for (const auto& operand : {Bytes{}, Bytes{0x48}, Bytes{0x66, 0x48}}) {
                for (const std::uint64_t table : {0x3000ull, 0x8000100Eull}) {
                    Bytes first;
                    first.reserve(10);
                    if (segment != 0) first.push_back(segment);
                    if (addressSize32) first.push_back(0x67);
                    first.insert(first.end(), operand.begin(), operand.end());
                    first.insert(first.end(), {0x8D, 0x0D, 0, 0, 0, 0});
                    write<std::uint32_t>(first, first.size() - 4, static_cast<std::uint32_t>(table - (0x1000 + first.size())));
                    Bytes file(0x400, 0xCC);
                    std::copy(first.begin(), first.end(), file.begin() + 0x200);
                    std::copy(dispatch.begin(), dispatch.end(), file.begin() + static_cast<std::ptrdiff_t>(0x200 + first.size()));
                    write<std::uint32_t>(file, 0x300, static_cast<std::uint32_t>(0x1000 + first.size() + 9 - table));
                    write<std::uint32_t>(file, 0x304, static_cast<std::uint32_t>(0x1000 + first.size() + 17 - table));
                    const auto size = first.size() + dispatch.size();
                    const auto result = converter->Convert(file, {{1, 5, 0x200, 0x1000, 0, size, size, 16}, {1, 4, 0x300, table, 0, 8, 8, 16}});
                    const bool reachableTable = addressSize32 || operand.empty() || table == 0x3000;
                    const auto expectedOffset = 0x200 + first.size() + (reachableTable ? 9 : 13);
                    require(result.Trampolines.size() == 1 && result.Trampolines[0].Offset == expectedOffset && result.Trampolines[0].Length == 8,
                            "A jump table's address or operand size did not protect the instruction after a 256-bit store");
                    if (reachableTable) {
                        const auto target = 0x200 + first.size() + 17;
                        require(std::equal(file.begin() + static_cast<std::ptrdiff_t>(target), file.begin() + static_cast<std::ptrdiff_t>(target + 4), result.Bytes.begin() + static_cast<std::ptrdiff_t>(target)),
                                "Conversion overwrote a jump-table destination");
                    }
                }
            }
        }
    }
}

void converterJumpTableTargets() {
    const auto converter = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta);
    const Bytes leaTable = {0x48, 0x8D, 0x0D, 0xF9, 0x1F, 0x00, 0x00};
    const Bytes dispatch = {0x48, 0x63, 0x04, 0x81, 0x48, 0x01, 0xC8, 0xFF, 0xE0, 0x48, 0x83, 0xC1, 0x01, 0xC5, 0xFC, 0x11, 0x07, 0x48, 0x83, 0xC2, 0x01, 0xC3};
    const Bytes store = {0xC5, 0xFC, 0x11, 0x07};
    const Domain::ProgramHeader code{1, 5, 0x200, 0x1000, 0, 29, 29, 16};
    const Domain::ProgramHeader data{1, 4, 0x300, 0x3000, 0, 0x40, 0x40, 16};
    const auto table = [](const std::uint64_t base, const std::vector<std::uint64_t>& targets) {
        Bytes bytes;
        for (const auto target : targets) {
            const auto relative = static_cast<std::uint32_t>(target - base);
            for (std::size_t byte = 0; byte < 4; ++byte)
                bytes.push_back(static_cast<std::uint8_t>(relative >> (byte * 8)));
        }
        return bytes;
    };
    const auto convert = [&](const Bytes& first, const std::vector<std::pair<std::size_t, Bytes>>& placed, const std::vector<Domain::ProgramHeader>& headers) {
        Bytes file(0x400, 0xCC);
        std::copy(first.begin(), first.end(), file.begin() + 0x200);
        std::copy(dispatch.begin(), dispatch.end(), file.begin() + 0x207);
        for (const auto& [offset, bytes] : placed)
            std::copy(bytes.begin(), bytes.end(), file.begin() + static_cast<std::ptrdiff_t>(offset));
        return converter->Convert(file, headers);
    };
    const auto placedAt = [](const Codegen::ConvertResult& result, const Domain::FileByteOffset offset) {
        return result.Trampolines.size() == 1 && result.Trampolines[0].Offset == offset && result.Trampolines[0].Length == 8;
    };

    require(placedAt(convert(leaTable, {{0x300, table(0x3000, {0x1010, 0x1018})}, {0x330, store}}, {code, data}), 0x210), "A 256-bit store moved the instruction after it although a jump table enters that instruction");
    require(placedAt(convert(leaTable, {{0x300, table(0x3000, {0x1010, 0x1019, 0x1018})}}, {code, data}), 0x214), "A jump table was read past an entry that does not start an instruction");
    require(placedAt(convert({0x48, 0x8B, 0x0D, 0xF9, 0x1F, 0x00, 0x00}, {{0x300, table(0x3000, {0x1010, 0x1018})}}, {code, data}), 0x214), "A jump table was read at an address loaded rather than formed by LEA");
    require(placedAt(convert({0x48, 0x8D, 0x0D, 0xF7, 0x1F, 0x00, 0x00}, {{0x2FE, table(0x2FFE, {0x1018})}}, {code, data}), 0x214), "A jump table was read at an address outside every segment");
    require(placedAt(convert(leaTable, {{0x300, table(0x3000, {0x1010})}, {0x380, table(0x3000, {0x1018})}}, {code, data, {0x61000000, 4, 0x380, 0x3000, 0, 0x10, 0x10, 16}}), 0x214), "A jump table was read from a segment that is not loaded");
    require(placedAt(convert(leaTable, {{0x300, table(0x3000, {0x1010, 0x1018})}, {0x3A0, store}}, {code, data, {2, 5, 0x3A0, 0x2000, 0, 4, 4, 16}}), 0x210), "A segment that is not loaded was converted");
    requireFailure([&] { (void)convert(leaTable, {{0x300, table(0x3000, {0x1010, 0x1018})}}, {code, {1, 4, 0x300, 0x3000, 0, 0x1000, 0x1000, 16}}); }, "A jump table was read from a segment that exceeds the file");
}

void converterDataRanges() {
    const auto convert = [](const Codegen::Amd64OnlyTarget target, const Bytes& text, const std::vector<Domain::CodeRange>& dataRanges) {
        Bytes file(0x300 + text.size(), 0xCC);
        std::copy(text.begin(), text.end(), file.begin() + 0x200);
        return std::pair{file, Codegen::MakeAmd64OnlyConverter(target)->Convert(file, {segmentHeader(text.size())}, dataRanges)};
    };
    const Bytes storeBeforeTable = {0x48, 0x89, 0xD8, 0xC5, 0xFC, 0x11, 0x07, 0x0F, 0x78, 0x33, 0x1E, 0x0F, 0x78, 0x33, 0x1E, 0xC3};
    requireFailure([&] { (void)convert(Codegen::Amd64OnlyTarget::Rosetta, storeBeforeTable, {}); }, "Undecodable bytes outside every data range were converted");
    const auto [file, result] = convert(Codegen::Amd64OnlyTarget::Rosetta, storeBeforeTable, {{0x1007, 0x100F}});
    require(result.Trampolines.size() == 1 && result.KeptCount == 0 && result.Bytes == file, "A 256-bit store before a data range was not lowered, or the range was changed");
    require(result.Trampolines[0].Offset == 0x200 && result.Trampolines[0].Length == 7, "A stub site covers a data range");
    const auto [insertqFile, insertq] = convert(Codegen::Amd64OnlyTarget::Intel, {0xF2, 0x44, 0x0F, 0x78, 0xCC, 0x10, 0x10, 0x90, 0x90, 0xC3}, {{0x1003, 0x1007}});
    require(insertq.Reports.empty() && insertq.Trampolines.empty() && insertq.Bytes == insertqFile, "An instruction that runs into a data range was converted");
    const Bytes floatConstant = {0x00, 0x00, 0x0F, 0xAE, 0x38};
    const auto [unmaskedFile, unmasked] = convert(Codegen::Amd64OnlyTarget::FlushOnly, floatConstant, {});
    require(unmasked.ReplacedCount == 1 && unmasked.Bytes != unmaskedFile, "A FlushOnly conversion left a float constant whose middle bytes decode as CLFLUSH alone");
    const auto [maskedFile, masked] = convert(Codegen::Amd64OnlyTarget::FlushOnly, floatConstant, {{0x1002, 0x1005}});
    require(masked.ReplacedCount == 0 && masked.Reports.empty() && masked.Bytes == maskedFile, "A FlushOnly conversion substituted a CLFLUSH-shaped float inside a data range");
}

void converterAvxShortSites() {
    const auto avx = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Avx);
    const auto convert = [](const std::unique_ptr<Codegen::IAmd64OnlyConverter>& converter, const Bytes& text) {
        Bytes file(0x300 + text.size(), 0xCC);
        std::copy(text.begin(), text.end(), file.begin() + 0x200);
        return converter->Convert(file, {segmentHeader(text.size())});
    };
    const Bytes count = {0xF3, 0x0F, 0xBC, 0xC1, 0x72, 0x10, 0x90, 0xC3};
    const auto branched = convert(avx, count);
    require(branched.Trampolines.size() == 1 && branched.KeptCount == 0 && branched.Reports.size() == 1 && branched.Reports[0].InstructionName == "TZCNT", "A 4-byte TZCNT before a conditional branch was not lowered");
    require(branched.Trampolines[0].Offset == 0x200 && branched.Trampolines[0].Length == 6, "A 4-byte TZCNT did not take the following conditional branch into its stub");
    const Bytes movbe = {0x0F, 0x38, 0xF0, 0x07, 0xC3};
    const auto returned = convert(avx, movbe);
    require(returned.Trampolines.size() == 1 && returned.Reports.size() == 1 && returned.Reports[0].InstructionName == "MOVBE" && returned.Trampolines[0].Length == 5, "A 4-byte MOVBE before a return was not lowered with the return");
    const auto rosetta = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta);
    require(convert(rosetta, count).Reports.empty() && convert(rosetta, movbe).Reports.empty(), "The Rosetta target lowered TZCNT or MOVBE");
    const Bytes rosettaOnly = {0xC5, 0xFC, 0x11, 0x07, 0x0F, 0xC7, 0xF8, 0x0F, 0xAE, 0x37, 0xC3};
    require(convert(avx, rosettaOnly).Reports.empty(), "The AVX target applied a Rosetta workaround to a 256-bit store, RDSEED or XSAVEOPT");
    const Bytes rdpid = {0xF3, 0x0F, 0xC7, 0xF9, 0x48, 0x83, 0xC1, 0x01, 0xC3};
    const auto processor = convert(avx, rdpid);
    require(processor.Reports.size() == 1 && processor.Reports[0].InstructionName == "RDPID", "The AVX target did not lower RDPID");
}

void converterRosetta() {
    const auto converter = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta);
    Bytes file(0x300, 0xCC);
    const Bytes text = {
        0x0F, 0xC7, 0xF8,
        0xF3, 0x0F, 0xC7, 0xF9,
        0x48, 0x83, 0xC1, 0x01,
        0x66, 0x0F, 0xAE, 0x37,
        0xC3};
    std::copy(text.begin(), text.end(), file.begin() + 0x200);
    const auto result = converter->Convert(file, {segmentHeader(text.size())});
    require(result.ReplacedCount == 2 && result.Trampolines.size() == 1 && result.KeptCount == 0 && result.Reports.size() == 3, "RDSEED, RDPID and CLWB were not converted for Rosetta");
    const auto& site = result.Trampolines[0];
    require(site.Offset == 0x203 && site.Length == 8 && result.Reports[1].InstructionName == "RDPID", "RDPID did not absorb the following instruction");
    const Bytes add = {0x48, 0x83, 0xC1, 0x01};
    require(Bytes(site.Body.begin(), site.Body.begin() + 5) == Bytes{0xB9, 0, 0, 0, 0} && Bytes(site.Body.begin() + static_cast<std::ptrdiff_t>(site.ReturnBranchOffset - add.size()), site.Body.begin() + static_cast<std::ptrdiff_t>(site.ReturnBranchOffset)) == add, "RDPID stub does not load 0 and then run the absorbed instruction");
    auto expected = file;
    expected[0x202] = 0xF0;
    const Bytes nop = {0x0F, 0x1F, 0x40, 0x00};
    std::copy(nop.begin(), nop.end(), expected.begin() + 0x20B);
    require(result.Bytes == expected, "RDSEED or CLWB was replaced with the wrong bytes");
    auto beforeReturn = file;
    beforeReturn[0x207] = 0xC3;
    const auto kept = converter->Convert(beforeReturn, {segmentHeader(text.size())});
    require(kept.KeptCount == 1 && kept.Trampolines.empty() && kept.ReplacedCount == 2, "RDPID without room for a jump was not kept");
    const auto intel = Codegen::MakeAmd64OnlyConverter()->Convert(file, {segmentHeader(text.size())});
    auto clwbOnly = file;
    std::copy(nop.begin(), nop.end(), clwbOnly.begin() + 0x20B);
    require(intel.Reports.size() == 1 && intel.Reports[0].InstructionName == "CLWB" && intel.Bytes == clwbOnly, "The Intel target converted RDSEED or RDPID, or left CLWB");
}

void cacheFlushSubstitutions() {
    using Codegen::Amd64OnlyLowering;
    const auto match = [](const auto& matcher, const Bytes& bytes) { return matcher->Match(bytes.data(), bytes.size()); };
    for (const auto target : {Codegen::Amd64OnlyTarget::Intel, Codegen::Amd64OnlyTarget::Rosetta, Codegen::Amd64OnlyTarget::Avx}) {
        const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher(target);
        const auto expect = [&](const Bytes& bytes, const char* name, const Bytes& replacement) {
            const auto found = match(matcher, bytes);
            require(found && found->Lowering == Amd64OnlyLowering::InPlace && found->InstructionName == std::string(name) && found->ReplacementBytes == replacement, (std::string(name) + " was not replaced by a NOP of the same length").c_str());
        };
        expect({0x0F, 0xAE, 0x38}, "CLFLUSH", {0x0F, 0x1F, 0x00});
        expect({0x0F, 0xAE, 0x7C, 0x24, 0x08}, "CLFLUSH", {0x0F, 0x1F, 0x44, 0x00, 0x00});
        expect({0x66, 0x0F, 0xAE, 0x38}, "CLFLUSHOPT", {0x0F, 0x1F, 0x40, 0x00});
        expect({0x66, 0x41, 0x0F, 0xAE, 0xBC, 0x24, 0x00, 0x01, 0x00, 0x00}, "CLFLUSHOPT", {0x0F, 0x1F, 0x80, 0x00, 0x00, 0x00, 0x00, 0x0F, 0x1F, 0x00});
        expect({0x66, 0x0F, 0xAE, 0x30}, "CLWB", {0x0F, 0x1F, 0x40, 0x00});
        requireFailure([&] { (void)match(matcher, {0xF0, 0x0F, 0xAE, 0x3F}); }, "LOCK CLFLUSH was replaced by a NOP");
        requireFailure([&] { (void)match(matcher, {0x66, 0xF0, 0x0F, 0xAE, 0x38}); }, "LOCK CLFLUSHOPT was replaced by a NOP");
        requireFailure([&] { (void)match(matcher, {0xF0, 0x66, 0x0F, 0xAE, 0x30}); }, "LOCK CLWB was replaced by a NOP");
        require(!match(matcher, {0x0F, 0xAE, 0xF8}).has_value(), "SFENCE (the register form of 0F AE /7) was taken for CLFLUSH");
        require(!match(matcher, {0x66, 0x0F, 0xAE, 0xF8}).has_value(), "the register form of 66 0F AE /7 was taken for CLFLUSHOPT");
        const auto xsaveopt = match(matcher, {0x0F, 0xAE, 0x37});
        require(!xsaveopt || xsaveopt->InstructionName == std::string("XSAVEOPT"), "XSAVEOPT was taken for CLFLUSH");
    }
}

void flushOnlySubstitutions() {
    using Codegen::Amd64OnlyLowering;
    Bytes file(0x200, 0xCC);
    file.insert(file.end(), {0x0F, 0xAE, 0x38, 0x0F, 0xAE, 0x38, 0x66, 0x0F, 0xAE, 0x38, 0xC3});
    auto expected = file;
    expected[0x201] = 0x1F;
    expected[0x202] = 0;
    const Bytes nop{0x0F, 0x1F, 0x40, 0};
    std::copy(nop.begin(), nop.end(), expected.begin() + 0x206);
    for (auto target : {Codegen::Amd64OnlyTarget::FlushOnly, Codegen::Amd64OnlyTarget::Intel}) {
        const auto result = Codegen::MakeAmd64OnlyConverter(target)->Convert(file, {segmentHeader(11)}, {{0x1003, 0x1006}});
        require(result.Bytes == expected && result.ReplacedCount == 2, "Cache flush conversion changed embedded data");
        require(result.Reports.size() == 2 && result.Reports[0].Offset == 0x200 && result.Reports[1].Offset == 0x206,
                "Cache flush reports lost file offsets across embedded data");
    }
    const auto match = [](const auto& matcher, const Bytes& bytes) { return matcher->Match(bytes.data(), bytes.size()); };
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::FlushOnly);
    const auto expect = [&](const Bytes& bytes, const char* name, const Bytes& replacement) {
        const auto found = match(matcher, bytes);
        require(found && found->Lowering == Amd64OnlyLowering::InPlace && found->InstructionName == std::string(name) && found->ReplacementBytes == replacement, (std::string(name) + " was not replaced by a NOP of the same length in the flush-only lowering").c_str());
    };
    expect({0x0F, 0xAE, 0x38}, "CLFLUSH", {0x0F, 0x1F, 0x00});
    expect({0x0F, 0xAE, 0x7C, 0x24, 0x08}, "CLFLUSH", {0x0F, 0x1F, 0x44, 0x00, 0x00});
    expect({0x66, 0x0F, 0xAE, 0x38}, "CLFLUSHOPT", {0x0F, 0x1F, 0x40, 0x00});
    expect({0x66, 0x0F, 0xAE, 0x30}, "CLWB", {0x0F, 0x1F, 0x40, 0x00});
    expect({0x66, 0x0F, 0xAE, 0x74, 0x24, 0x08}, "CLWB", {0x66, 0x0F, 0x1F, 0x44, 0x00, 0x00});
    require(!match(matcher, {0xF0, 0x0F, 0xAE, 0x3F}).has_value(), "LOCK CLFLUSH was not left unchanged in the flush-only lowering");
    require(!match(matcher, {0x66, 0xF0, 0x0F, 0xAE, 0x38}).has_value(), "LOCK CLFLUSHOPT was not left unchanged in the flush-only lowering");
    require(!match(matcher, {0xF0, 0x66, 0x0F, 0xAE, 0x30}).has_value(), "LOCK CLWB was not left unchanged in the flush-only lowering");
    require(!match(matcher, {0x0F, 0xAE, 0xF8}).has_value(), "SFENCE (the register form of 0F AE /7) was taken for CLFLUSH in the flush-only lowering");
    require(!match(matcher, {0x66, 0x0F, 0xAE, 0xF1}).has_value(), "TPAUSE (the register form of 66 0F AE /6) was taken for CLWB in the flush-only lowering");
    require(!match(matcher, {0x0F, 0x01, 0xFC}).has_value(), "CLZERO was lowered in the flush-only lowering");
    require(!match(matcher, {0xF3, 0x0F, 0x2B, 0x07}).has_value(), "MOVNTSS was lowered in the flush-only lowering");
    require(!match(matcher, {0x48, 0x0F, 0xAE, 0x37}).has_value(), "XSAVEOPT was lowered in the flush-only lowering");
    require(!match(matcher, {0x0F, 0xC7, 0xF8}).has_value(), "RDSEED was lowered in the flush-only lowering");
}

void cacheFlushTrampolineNeighbours() {
    const auto convert = [](Codegen::Amd64OnlyTarget target, const Bytes& text) {
        Bytes file(0x200, 0xCC);
        file.insert(file.end(), text.begin(), text.end());
        return Codegen::MakeAmd64OnlyConverter(target)->Convert(file, {segmentHeader(text.size())});
    };
    const auto intel = convert(Codegen::Amd64OnlyTarget::Intel,
                               {0x0F, 0x01, 0xFD, 0x50, 0x0F, 0xAE, 0x38, 0xC3});
    require(intel.Trampolines.size() == 1 && intel.ReplacedCount == 1, "A short RDPRU cannot move a cache flush after a trailing instruction");
    const auto& shortSite = intel.Trampolines.front();
    require(shortSite.ReturnBranchOffset >= 4 && shortSite.ReturnBranchOffset < shortSite.Body.size(),
            "The RDPRU trampoline has an invalid return branch offset");
    const auto shortReturn = shortSite.Body.begin() + static_cast<std::ptrdiff_t>(shortSite.ReturnBranchOffset);
    require(shortSite.OriginalBytes == Bytes{0x0F, 0x01, 0xFD, 0x50, 0x0F, 0x1F, 0x00} &&
            Bytes(shortReturn - 4, shortReturn) == Bytes{0x50, 0x0F, 0x1F, 0x00},
            "The RDPRU trampoline did not move the PUSH and cache-flush NOP in order");

    const auto avx = convert(Codegen::Amd64OnlyTarget::Avx,
                             {0x66, 0x0F, 0xAE, 0x38, 0xF3, 0x0F, 0xBC, 0xC1, 0xC3, 0xEB, 0xFD});
    require(avx.Trampolines.size() == 1 && avx.ReplacedCount == 1, "A short TZCNT cannot move the preceding cache flush");
    const auto& window = avx.Trampolines.front();
    require(window.Offset == 0x200 && window.Length == 8 && window.Body.size() >= 4 &&
            Bytes(window.Body.begin(), window.Body.begin() + 4) == Bytes{0x0F, 0x1F, 0x40, 0x00},
            "The TZCNT trampoline did not begin with the cache-flush NOP");

    const auto rosetta = convert(Codegen::Amd64OnlyTarget::Rosetta,
        {0xE8, 0, 0, 0, 0, 0xC5, 0xFC, 0x11, 0x07, 0xC3, 0xEB, 0xFD,
         0x0F, 0xAE, 0x3D, 0, 0, 0, 0, 0x66, 0x0F, 0xAE, 0x35, 0, 0, 0, 0});
    require(rosetta.Trampolines.size() == 3 && rosetta.ReplacedCount == 2, "Cache flushes cannot make room for a nearby branch island");
    const auto& moved = rosetta.Trampolines.front();
    const Bytes nops = {0x0F, 0x1F, 0x80, 0, 0, 0, 0, 0x0F, 0x1F, 0x80, 0, 0, 0, 0, 0x90};
    require(moved.Offset == 0x20C && moved.Length == 7 && moved.Relocations.size() == 1 && moved.Body.size() >= nops.size() &&
            moved.Relocations.front().SiteTarget == static_cast<std::int64_t>(nops.size()) &&
            Bytes(moved.Body.begin(), moved.Body.begin() + static_cast<std::ptrdiff_t>(nops.size())) == nops,
            "The branch island did not move whole NOPs and discard the cache flushes' RIP displacements");
}

void rosettaScalarCompares() {
    const auto rosetta = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const auto match = [&](const Bytes& bytes) { return rosetta->Match(bytes.data(), bytes.size()); };
    const Bytes compare = {0xC5, 0xEA, 0xC2, 0xCA, 0x03};
    const auto lowered = match(compare);
    require(lowered && lowered->Lowering == Codegen::Amd64OnlyLowering::Trampoline && lowered->Optional && !lowered->RelocatableWindow && lowered->InstructionName == "scalar compare", "A Rosetta-hazard scalar compare was not lowered through an optional stub");
    require(lowered->ReturnBranchOffset == 5 && lowered->StubBody.size() == 10 && Bytes(lowered->StubBody.begin(), lowered->StubBody.begin() + 5) == compare && lowered->StubBody[5] == 0xE9 && lowered->Relocations.empty(), "The scalar compare stub does not run the compare unchanged before its return jump");
    const auto unaligned = match(Bytes{0xC5, 0xEA, 0xC2, 0x47, 0x68, 0x03});
    require(unaligned && Bytes(unaligned->StubBody.begin(), unaligned->StubBody.begin() + 6) == Bytes{0xC5, 0xEA, 0xC2, 0x47, 0x68, 0x03} && unaligned->Relocations.empty(), "A memory-form scalar compare does not move unchanged");
    const Bytes rip = {0xC5, 0xEA, 0xC2, 0x0D, 0x00, 0x01, 0x00, 0x00, 0x03};
    const auto ripLowered = match(rip);
    require(ripLowered && ripLowered->Relocations.size() == 1 && ripLowered->Relocations[0].DisplacementOffset == 4 && ripLowered->Relocations[0].InstructionEnd == 9 && ripLowered->Relocations[0].SiteTarget == 9 + 0x100, "A RIP-relative scalar compare was not relocated from its place in the site");
    require(Bytes(ripLowered->StubBody.begin() + 4, ripLowered->StubBody.begin() + 8) == Bytes(4, 0), "The RIP-relative scalar compare keeps its displacement in the stub");
    const auto vex3 = match(Bytes{0xC4, 0xE1, 0xEB, 0xC2, 0xCB, 0x03});
    require(vex3 && Bytes(vex3->StubBody.begin(), vex3->StubBody.begin() + 6) == Bytes{0xC4, 0xE1, 0xEB, 0xC2, 0xCB, 0x03}, "A VEX3 VCMPSD with a hazard predicate does not move unchanged");
    for (const Bytes& kept : {Bytes{0xC5, 0xEA, 0xC2, 0xCA, 0x00}, Bytes{0xC5, 0xEA, 0xC2, 0xCA, 0x01}, Bytes{0xC5, 0xEA, 0xC2, 0xCA, 0x02}, Bytes{0xC4, 0xE1, 0xEB, 0xC2, 0xCB, 0x01}})
        require(!match(kept).has_value(), "An EQ_OQ, LT_OS or LE_OS scalar compare must stay inline");
    for (const Bytes& other : {Bytes{0xC5, 0xE9, 0xC2, 0xCA, 0x03}, Bytes{0xC5, 0xE8, 0xC2, 0xCA, 0x03}, Bytes{0xC5, 0xEA, 0x2E, 0xC8}, Bytes{0xC5, 0xEA, 0xC2, 0xCA}, Bytes{0xC4, 0xE2, 0xEB, 0xC2, 0xCB, 0x03}, Bytes{0x62, 0xD1, 0x76, 0x08, 0xC2, 0xCB, 0x03}})
        require(!match(other).has_value(), "An instruction other than a Rosetta-hazard scalar compare was moved");
    require(!Codegen::MakeAmd64OnlyInstructionMatcher()->Match(compare.data(), compare.size()).has_value(), "A scalar compare was moved for an Intel host");
    const std::vector<std::span<const std::uint8_t>> pair = {std::span<const std::uint8_t>(compare), std::span<const std::uint8_t>(rip)};
    const auto sequence = rosetta->MatchSequence(pair, {});
    require(sequence && sequence->InstructionName == "scalar compare" && sequence->ReturnBranchOffset == 14 && sequence->Relocations.size() == 1 && sequence->Relocations[0].SiteTarget == 5 + 9 + 0x100, "A scalar compare after another is not emitted out of line in one stub");
}

void rosettaLegacyScalarCompares() {
    const auto rosetta = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const auto match = [&](const Bytes& bytes) { return rosetta->Match(bytes.data(), bytes.size()); };
    for (const Bytes& moved : {Bytes{0xF3, 0x0F, 0xC2, 0xCA, 0x03}, Bytes{0xF2, 0x0F, 0xC2, 0xCA, 0x04}, Bytes{0xF2, 0x41, 0x0F, 0xC2, 0xC9, 0x05},
                               Bytes{0x64, 0xF3, 0x0F, 0xC2, 0x4F, 0x68, 0x06}, Bytes{0xF3, 0x2E, 0x0F, 0xC2, 0x44, 0x24, 0x08, 0x07}, Bytes{0xF3, 0x0F, 0xC2, 0xCA, 0x08}}) {
        const auto lowered = match(moved);
        require(lowered && lowered->Lowering == Codegen::Amd64OnlyLowering::Trampoline && lowered->Optional && lowered->InstructionName == "scalar compare", "A legacy Rosetta-hazard scalar compare was not lowered through an optional stub");
        require(lowered->ReturnBranchOffset == moved.size() && lowered->StubBody.size() == moved.size() + 5 && Bytes(lowered->StubBody.begin(), lowered->StubBody.begin() + static_cast<std::ptrdiff_t>(moved.size())) == moved && lowered->StubBody[moved.size()] == 0xE9 && lowered->Relocations.empty(), "A legacy scalar compare does not run unchanged before its return jump");
    }
    const auto rip = match(Bytes{0xF3, 0x0F, 0xC2, 0x0D, 0x00, 0x01, 0x00, 0x00, 0x06});
    require(rip && rip->Relocations.size() == 1 && rip->Relocations[0].DisplacementOffset == 4 && rip->Relocations[0].InstructionEnd == 9 && rip->Relocations[0].SiteTarget == 9 + 0x100, "A RIP-relative legacy CMPSS was not relocated from its place in the site");
    const auto ripRex = match(Bytes{0xF2, 0x48, 0x0F, 0xC2, 0x05, 0x00, 0x01, 0x00, 0x00, 0x07});
    require(ripRex && ripRex->Relocations.size() == 1 && ripRex->Relocations[0].DisplacementOffset == 5 && ripRex->Relocations[0].InstructionEnd == 10 && ripRex->Relocations[0].SiteTarget == 10 + 0x100, "A RIP-relative legacy CMPSD with REX was not relocated");
    for (const Bytes& kept : {Bytes{0xF3, 0x0F, 0xC2, 0xCA, 0x00}, Bytes{0xF3, 0x0F, 0xC2, 0xCA, 0x01}, Bytes{0xF2, 0x0F, 0xC2, 0xCA, 0x02}})
        require(!match(kept).has_value(), "A legacy EQ_OQ, LT_OS or LE_OS scalar compare must stay inline");
    for (const Bytes& other : {Bytes{0x0F, 0xC2, 0xCA, 0x03}, Bytes{0x66, 0x0F, 0xC2, 0xCA, 0x03}, Bytes{0x66, 0xF3, 0x0F, 0xC2, 0xCA, 0x03}, Bytes{0xF2, 0xF3, 0x0F, 0xC2, 0xCA, 0x03},
                               Bytes{0x67, 0xF3, 0x0F, 0xC2, 0x0D, 0x00, 0x01, 0x00, 0x00, 0x03}, Bytes{0xF0, 0xF3, 0x0F, 0xC2, 0xCA, 0x03}, Bytes{0x48, 0xF3, 0x0F, 0xC2, 0xCA, 0x03},
                               Bytes{0xF3, 0x0F, 0xC2, 0xCA}, Bytes{0xF3, 0x0F, 0xC3, 0xCA, 0x03}, Bytes{0xF3, 0x0F, 0x10, 0xCA}})
        require(!match(other).has_value(), "An instruction other than a legacy Rosetta-hazard scalar compare was moved");
    const Bytes compare = {0xF3, 0x0F, 0xC2, 0xCA, 0x03};
    require(!Codegen::MakeAmd64OnlyInstructionMatcher()->Match(compare.data(), compare.size()).has_value(), "A legacy scalar compare was moved for an Intel host");
}

void converterRosettaLegacyScalarCompare() {
    const auto converter = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta);
    Bytes file(0x300, 0xCC);
    const Bytes text = {
        0xF3, 0x0F, 0x10, 0x15, 0x10, 0x00, 0x00, 0x00,
        0x0F, 0x28, 0xC2,
        0xF3, 0x0F, 0xC2, 0xCA, 0x03,
        0xC5, 0xF8, 0x28, 0x0D, 0x20, 0x00, 0x00, 0x00,
        0xC5, 0xF8, 0x2E, 0xC8,
        0xC3};
    std::copy(text.begin(), text.end(), file.begin() + 0x200);
    const auto result = converter->Convert(file, {segmentHeader(text.size())});
    require(result.Trampolines.size() == 1 && result.Reports.size() == 1 && result.Reports[0].InstructionName == "scalar compare" && result.Reports[0].Offset == 0x20B && result.Reports[0].Lowering == Codegen::Amd64OnlyLowering::Trampoline, "The legacy compare in the fmax shape was not the only moved instruction");
    const auto& site = result.Trampolines[0];
    require(site.Offset == 0x20B && site.Length == 5 && Bytes(site.Body.begin(), site.Body.begin() + 5) == Bytes(text.begin() + 11, text.begin() + 16) && site.Relocations.empty(), "The legacy compare stub does not run the compare unchanged");
    const auto intel = Codegen::MakeAmd64OnlyConverter()->Convert(file, {segmentHeader(text.size())});
    require(intel.Reports.empty() && intel.Bytes == file, "The Intel target moved a legacy scalar compare");
}

void converterRosettaScalarCompare() {
    const auto converter = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta);
    Bytes file(0x300, 0xCC);
    const Bytes text = {
        0xC5, 0xFA, 0x10, 0x15, 0x10, 0x00, 0x00, 0x00,
        0xC5, 0xF8, 0x28, 0xC2,
        0xC5, 0xEA, 0xC2, 0xCA, 0x03,
        0xC5, 0xF8, 0x28, 0x0D, 0x20, 0x00, 0x00, 0x00,
        0xC5, 0xF8, 0x2E, 0xC8,
        0xC3};
    std::copy(text.begin(), text.end(), file.begin() + 0x200);
    const auto result = converter->Convert(file, {segmentHeader(text.size())});
    require(result.ReplacedCount == 0 && result.KeptCount == 0 && result.Trampolines.size() == 1 && result.Reports.size() == 1 && result.Reports[0].InstructionName == "scalar compare" && result.Reports[0].Offset == 0x20C && result.Reports[0].Lowering == Codegen::Amd64OnlyLowering::Trampoline, "The Rosetta-hazard compare in the fmax shape was not the only moved instruction");
    const auto& site = result.Trampolines[0];
    require(site.Offset == 0x20C && site.Length == 5 && site.ReturnBranchOffset == 5 && Bytes(site.Body.begin(), site.Body.begin() + 5) == Bytes(text.begin() + 12, text.begin() + 17) && Bytes(site.Body.begin() + 5, site.Body.begin() + 10) == Bytes{0xE9, 0, 0, 0, 0} && site.Relocations.empty(), "The compare stub does not run the compare unchanged and return");
    require(result.Bytes == file, "Moving the compare changed the file image");
    auto branchInside = file;
    const Bytes jumped = {0xEB, 0x01, 0xF3, 0x0F, 0xC2, 0xCA, 0x03, 0xC3};
    std::copy(jumped.begin(), jumped.end(), branchInside.begin() + 0x200);
    const auto kept = converter->Convert(branchInside, {segmentHeader(jumped.size())});
    require(kept.Trampolines.empty() && kept.KeptCount == 1 && kept.Reports.size() == 1 && kept.Reports[0].Lowering == Codegen::Amd64OnlyLowering::Kept && kept.Bytes == branchInside, "A branch past the prefix of the compare did not keep it native");
    auto branchIntoVex = file;
    const Bytes vexJumped = {0xEB, 0x02, 0xC5, 0xEA, 0xC2, 0xCA, 0x03, 0xC3};
    std::copy(vexJumped.begin(), vexJumped.end(), branchIntoVex.begin() + 0x200);
    const auto moved = converter->Convert(branchIntoVex, {segmentHeader(vexJumped.size())});
    require(moved.Trampolines.size() == 1 && moved.Trampolines[0].Offset == 0x202 && moved.KeptCount == 0, "A branch past the VEX prefix of the compare, where no instruction starts, kept the compare native");
    auto ripSource = file;
    const Bytes ripText = {0xC5, 0xEA, 0xC2, 0x0D, 0x00, 0x01, 0x00, 0x00, 0x03, 0xC3};
    std::copy(ripText.begin(), ripText.end(), ripSource.begin() + 0x200);
    const auto ripMoved = converter->Convert(ripSource, {segmentHeader(ripText.size())});
    require(ripMoved.Trampolines.size() == 1 && ripMoved.Trampolines[0].Relocations.size() == 1 && ripMoved.Trampolines[0].Relocations[0].SiteTarget == 9 + 0x100, "A RIP-relative compare source was not relocated");
    const auto intel = Codegen::MakeAmd64OnlyConverter()->Convert(file, {segmentHeader(text.size())});
    require(intel.Reports.empty() && intel.Bytes == file, "The Intel target moved a scalar compare");
}

void rosettaScalarResults() {
    const auto rosetta = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const auto match = [&](const Bytes& bytes, const Bytes& following) { return rosetta->Match(bytes.data(), bytes.size(), {}, following); };
    const auto join = [](Bytes first, const Bytes& second) { first.insert(first.end(), second.begin(), second.end()); return first; };
    const Bytes reload = {0xC5, 0xF8, 0x28, 0x07};
    const Bytes root = {0xC5, 0xF2, 0x51, 0xC1};
    for (const Bytes& result : {root, Bytes{0xC5, 0xF3, 0x51, 0xC1}, Bytes{0xC5, 0xF2, 0x5A, 0xC1}, Bytes{0xC5, 0xF3, 0x5A, 0xC1}, Bytes{0xC4, 0xE3, 0x71, 0x0A, 0xC1, 0x09}, Bytes{0xC4, 0xE3, 0x71, 0x0B, 0xC1, 0x09},
                                Bytes{0xF3, 0x0F, 0x51, 0xC1}, Bytes{0xF2, 0x0F, 0x51, 0xC1}, Bytes{0xF3, 0x0F, 0x5A, 0xC1}, Bytes{0xF2, 0x0F, 0x5A, 0xC1}, Bytes{0x66, 0x0F, 0x3A, 0x0A, 0xC1, 0x09}, Bytes{0x66, 0x0F, 0x3A, 0x0B, 0xC1, 0x09}}) {
        const auto moved = match(result, reload);
        require(moved && moved->Lowering == Codegen::Amd64OnlyLowering::Trampoline && moved->Optional && moved->PlacedLast && moved->InstructionName == "scalar result", "A scalar result before a load of its register was not lowered through an optional stub");
        require(moved->ReturnBranchOffset == result.size() && std::equal(result.begin(), result.end(), moved->StubBody.begin()) && moved->Relocations.empty(), "The scalar result stub does not run the instruction unchanged");
        require(!match(result, {}) && !match(result, Bytes{0xC3}), "A scalar result without a load after it was moved");
        require(!Codegen::MakeAmd64OnlyInstructionMatcher()->Match(result.data(), result.size(), {}, reload), "A scalar result was moved for an Intel host");
    }
    const Bytes store = {0xC5, 0xFA, 0x11, 0x07};
    for (const Bytes& missed : {Bytes{0xC5, 0xFC, 0x10, 0x07}, Bytes{0xC5, 0xF9, 0x28, 0x07}, Bytes{0xC5, 0xF9, 0x6F, 0x07}, Bytes{0xC5, 0xFA, 0x6F, 0x07}, Bytes{0xC5, 0xFB, 0xF0, 0x07}, Bytes{0xC4, 0xE2, 0x79, 0x2A, 0x07},
                                Bytes{0x0F, 0x12, 0xC1}, Bytes{0xC5, 0xF0, 0x12, 0xC1}, Bytes{0xC4, 0xE3, 0x79, 0x1D, 0xC8, 0x00}, Bytes{0x0F, 0xAE, 0x0F}, Bytes{0x0F, 0xAE, 0x2F}})
        require(match(root, join(join(store, missed), {0xC3})).has_value(), "A write that Rosetta does not see left the scalar result before it in place");
    for (const Bytes& harmless : {Bytes{0xC5, 0xF8, 0x28, 0x0F}, Bytes{0x0F, 0x28, 0x07}, join({0xC5, 0xFA, 0x10, 0x07}, reload), join({0xC5, 0xF2, 0x58, 0xC1}, reload), join({0xEB, 0x00}, reload), join({0x74, 0x00}, reload), join({0xE8, 0x00, 0x00, 0x00, 0x00}, reload)})
        require(!match(root, join(join(store, harmless), {0xC3})), "A scalar result that no later load can hide was moved");
    require(match(root, Bytes(128, 0x90)).has_value(), "A scalar result with an undecided block was left in place");
    require(match({0xC5, 0x72, 0x51, 0xE1}, {0xC5, 0x78, 0x28, 0x27}) && !match({0xC5, 0x72, 0x51, 0xE1}, {0xC5, 0xF8, 0x28, 0x27, 0xC3}), "The load after a scalar result in XMM12 was not matched by its whole register number");
    require(!match({0x65, 0xC5, 0xF2, 0x51, 0x07}, reload), "A scalar result read through GS was moved away from the macOS writer");
    const auto rip = match({0xC5, 0xF2, 0x51, 0x05, 0x00, 0x01, 0x00, 0x00}, reload);
    require(rip && rip->Relocations.size() == 1 && rip->Relocations[0].DisplacementOffset == 4 && rip->Relocations[0].InstructionEnd == 8 && rip->Relocations[0].SiteTarget == 8 + 0x100, "A RIP-relative scalar result was not relocated from its place in the site");
}

void converterRosettaScalarResults() {
    const auto converter = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta);
    const auto convert = [&](const Bytes& text) {
        Bytes file(0x300, 0xCC);
        std::copy(text.begin(), text.end(), file.begin() + 0x200);
        return converter->Convert(file, {segmentHeader(text.size())});
    };
    const Bytes text = {0xC5, 0xF2, 0x51, 0xC1, 0xC5, 0xFA, 0x11, 0x07, 0xC5, 0xF8, 0x28, 0x47, 0x10, 0xC5, 0xEA, 0x59, 0xC0, 0xC3};
    const auto moved = convert(text);
    require(moved.KeptCount == 0 && moved.Trampolines.size() == 1 && moved.Trampolines[0].Offset == 0x200 && moved.Trampolines[0].Length == 8 && std::equal(text.begin(), text.begin() + 8, moved.Trampolines[0].Body.begin()), "A four-byte scalar result did not move with its neighbour");
    const auto shared = convert({0x75, 0x0C, 0xC5, 0xF2, 0x51, 0xC9, 0xC5, 0xF2, 0x51, 0xC1, 0xC5, 0xFC, 0x11, 0x17, 0xC5, 0xF8, 0x28, 0x07, 0xC5, 0xF8, 0x28, 0x0F, 0xC3});
    require(shared.Trampolines.size() == 1 && shared.Trampolines[0].Offset == 0x206 && shared.Trampolines[0].Length == 8, "A scalar result took the neighbour that a 256-bit store needs for its jump");
    const auto absorbed = convert({0xC5, 0xFC, 0x11, 0x0F, 0xC4, 0xE3, 0x71, 0x0A, 0xC1, 0x09, 0xC5, 0xF8, 0x28, 0x07, 0xC3});
    require(absorbed.Trampolines.size() == 1 && absorbed.Trampolines[0].Offset == 0x200 && absorbed.Trampolines[0].Length == 10, "A scalar result that already moved into the stub of a 256-bit store got a second stub");
    Bytes file(0x300, 0xCC);
    std::copy(text.begin(), text.end(), file.begin() + 0x200);
    const auto address = moved.Trampolines[0].Address;
    for (const Domain::CodeRange& patch : {Domain::CodeRange{address + 4, address + 8}, Domain::CodeRange{address + 7, address + 9}, Domain::CodeRange{address - 1, address + 1}}) {
        const auto patched = converter->Convert(file, {segmentHeader(text.size())}, {}, {}, {patch});
        require(patched.Trampolines.empty() && patched.KeptCount == 1 && patched.Bytes == file && patched.Reports.size() == 1 && patched.Reports[0].CoveredByPatch, "A scalar result took bytes that a patch covers");
        require(Codegen::DescribeKept(patched.Reports[0], "sce_module/a.prx") == "Intel substitution: sce_module/a.prx: scalar result at 0x200 (4 bytes) kept: a patch covers its site\n", "A scalar result kept for a patch does not name the patch");
    }
    require(converter->Convert(file, {segmentHeader(text.size())}, {}, {}, {{address - 4, address}, {address + 8, address + 12}}).Trampolines.size() == 1, "A patch beside the site of a scalar result kept it in place");
    const auto taken = convert({0xF3, 0x0F, 0x51, 0xC1, 0x0F, 0x01, 0xF9});
    require(taken.Trampolines.size() == 1 && taken.Trampolines[0].Length == 7 && taken.KeptCount == 0 && taken.Reports.size() == 1 && taken.Reports[0].InstructionName == "scalar result", "An RDTSCP that moved with a scalar result is still reported as kept");
    const auto several = convert({0x75, 0x07, 0xF3, 0x0F, 0x51, 0xC1, 0x0F, 0x01, 0xF9, 0xC5, 0xF8, 0x28, 0x07, 0x75, 0x07, 0xF3, 0x0F, 0x51, 0xC1, 0x0F, 0x01, 0xF9, 0xC5, 0xF8, 0x28, 0x07, 0x75, 0x03, 0x0F, 0x01, 0xF9, 0xC3});
    require(several.Trampolines.size() == 2 && several.KeptCount == 1 && several.Reports.size() == 3 && several.Reports[0].Lowering == Codegen::Amd64OnlyLowering::Kept && several.Reports[0].Offset == 0x21C && !several.Reports[0].CoveredByPatch, "Only the RDTSCP that stays in place must be reported as kept");
    require(Codegen::DescribeKept(several.Reports[0]) == "Intel substitution: RDTSCP at 0x21c (3 bytes) kept: no room for a jump\n", "A kept RDTSCP is not explained by the missing room");

    const Bytes wideStore = {0xC5, 0xFC, 0x11, 0x0F, 0xC5, 0xF9, 0x6F, 0xD3};
    Bytes both = wideStore;
    both.insert(both.end(), text.begin(), text.end());
    Bytes image(0x400, 0xCC);
    std::copy(both.begin(), both.end(), image.begin() + 0x200);
    std::copy(both.begin(), both.end(), image.begin() + 0x300);
    const auto size = static_cast<std::uint64_t>(both.size());
    const auto segments = converter->Convert(image, {segmentHeader(size), {1, 5, 0x300, 0x2000, 0, size, size, 16}});
    std::vector<std::uint64_t> order;
    for (const auto& site : segments.Trampolines) order.push_back(site.Offset);
    require(order == std::vector<std::uint64_t>{0x200, 0x300, 0x208, 0x308}, "A scalar result stub was placed before a stub of a later segment");
}

void reciprocalOperands() {
    const auto vex2 = Codegen::DecodeReciprocal(Bytes{0xC5, 0xF8, 0x52, 0xD5}.data(), 4);
    require(vex2 && vex2->Operation == Codegen::ReciprocalOperation::ReciprocalSquareRoot && vex2->Destination == 2 && vex2->Source == 5, "VEX2 VRSQRTPS was not decoded");
    const auto vex2High = Codegen::DecodeReciprocal(Bytes{0xC5, 0x78, 0x53, 0xC1}.data(), 4);
    require(vex2High && vex2High->Operation == Codegen::ReciprocalOperation::Reciprocal && vex2High->Destination == 8 && vex2High->Source == 1, "VEX2 VRCPPS with a high destination was not decoded");
    const auto vex3 = Codegen::DecodeReciprocal(Bytes{0xC4, 0x41, 0x78, 0x52, 0xC9}.data(), 5);
    require(vex3 && vex3->Destination == 9 && vex3->Source == 9, "VEX3 VRSQRTPS with high registers was not decoded");
    const auto wide = Codegen::DecodeReciprocal(Bytes{0xC5, 0xFC, 0x52, 0xD5}.data(), 4);
    require(wide && wide->Wide && !wide->Scalar && !wide->Memory && wide->Destination == 2 && wide->Source == 5, "256-bit VRSQRTPS was not decoded");
    const auto memory = Codegen::DecodeReciprocal(Bytes{0xC5, 0xF8, 0x52, 0x10}.data(), 4);
    require(memory && !memory->Wide && memory->Memory && memory->Memory->Rm == 0 && memory->Memory->Mod == 0 && memory->Destination == 2, "VEX memory VRSQRTPS was not decoded");
    const auto prefixed = Codegen::DecodeReciprocal(Bytes{0x3E, 0x67, 0xF3, 0x41, 0x0F, 0x53, 0x44, 0x88, 0x10}.data(), 9);
    require(prefixed && prefixed->Scalar && !prefixed->Vex && prefixed->Destination == 0 && prefixed->Memory && prefixed->Memory->RexIndexBase == 1 && prefixed->Memory->Sib == 0x88 && prefixed->Memory->Displacement == 0x10 && prefixed->Memory->Prefixes == Bytes{0x3E, 0x67}, "Prefixed memory RCPSS lost its prefixes or operand");
    for (const std::uint8_t segment : {std::uint8_t{0x64}, std::uint8_t{0x65}})
        require(!Codegen::DecodeReciprocal(Bytes{segment, 0x0F, 0x53, 0x00}.data(), 4), "An FS or GS memory reciprocal must stay native for the guest TLS and GS handling");
    const auto rip = Codegen::DecodeReciprocal(Bytes{0xC4, 0x61, 0x7C, 0x53, 0x0D, 0x10, 0x00, 0x00, 0x00}.data(), 9);
    require(rip && rip->Wide && rip->Destination == 9 && rip->Memory && rip->Memory->RipRelative && rip->Memory->Displacement == 0x10, "RIP-relative 256-bit VRCPPS was not decoded");
    require(!Codegen::DecodeReciprocal(Bytes{0xC5, 0xF8, 0x52, 0x10, 0x00}.data(), 5), "A reciprocal with trailing bytes was accepted");
    require(!Codegen::DecodeReciprocal(Bytes{0x66, 0x0F, 0x53, 0xD5}.data(), 4), "An operand-size prefixed reciprocal was accepted");
    require(!Codegen::DecodeReciprocal(Bytes{0xC5, 0xF8, 0x51, 0xD5}.data(), 4), "VSQRTPS is not a reciprocal");
    require(vex2->Vex && vex2High->Vex && vex3->Vex, "VEX reciprocals must clear the upper vector bits");
    const auto legacy = Codegen::DecodeReciprocal(Bytes{0x0F, 0x52, 0xD5}.data(), 3);
    require(legacy && !legacy->Vex && legacy->Operation == Codegen::ReciprocalOperation::ReciprocalSquareRoot && legacy->Destination == 2 && legacy->Source == 5, "Legacy RSQRTPS was not decoded");
    const auto legacyHigh = Codegen::DecodeReciprocal(Bytes{0x45, 0x0F, 0x53, 0xC9}.data(), 4);
    require(legacyHigh && !legacyHigh->Vex && legacyHigh->Operation == Codegen::ReciprocalOperation::Reciprocal && legacyHigh->Destination == 9 && legacyHigh->Source == 9, "Legacy RCPPS with high registers was not decoded");
    for (const Bytes& unsupported : {Bytes{0x0F, 0x51, 0xD5}, Bytes{0x0F, 0x52}, Bytes{0x45, 0x0F, 0x53}, Bytes{0xF3, 0x0F, 0x52}, Bytes{0xF3, 0xC5, 0xFA, 0x52, 0xD5}})
        require(!Codegen::DecodeReciprocal(unsupported.data(), unsupported.size()), "An unsupported legacy reciprocal encoding was accepted");
    require(legacy->Scalar == false && vex2->Scalar == false, "Packed reciprocals were decoded as scalar");
    const auto vrsqrtss = Codegen::DecodeReciprocal(Bytes{0xC5, 0xEA, 0x52, 0xD5}.data(), 4);
    require(vrsqrtss && vrsqrtss->Vex && vrsqrtss->Scalar && vrsqrtss->Operation == Codegen::ReciprocalOperation::ReciprocalSquareRoot && vrsqrtss->Destination == 2 && vrsqrtss->Upper == 2 && vrsqrtss->Source == 5, "VEX2 VRSQRTSS was not decoded");
    const auto vrcpss = Codegen::DecodeReciprocal(Bytes{0xC4, 0x41, 0x52, 0x53, 0xC9}.data(), 5);
    require(vrcpss && vrcpss->Vex && vrcpss->Scalar && vrcpss->Operation == Codegen::ReciprocalOperation::Reciprocal && vrcpss->Destination == 9 && vrcpss->Upper == 5 && vrcpss->Source == 9, "VEX3 VRCPSS with high registers was not decoded");
    require(Codegen::DecodeReciprocal(Bytes{0xC5, 0xFE, 0x52, 0xD5}.data(), 4).has_value(), "VRSQRTSS ignores VEX.L");
    for (const Bytes& lig : {Bytes{0xC5, 0xE6, 0x53, 0xD5}, Bytes{0xC4, 0xE1, 0xE6, 0x53, 0xD5}, Bytes{0xC4, 0x41, 0x06, 0x52, 0x10}}) {
        const auto scalar = Codegen::DecodeReciprocal(lig.data(), lig.size());
        require(scalar && scalar->Scalar && !scalar->Wide, "A VEX.LIG scalar reciprocal with VEX.L or VEX.W set was not decoded as scalar");
    }
    for (const Bytes& unsupported : {Bytes{0xC5, 0xF9, 0x52, 0xD5}, Bytes{0xC5, 0xFB, 0x53, 0xD5}})
        require(!Codegen::DecodeReciprocal(unsupported.data(), unsupported.size()), "An unsupported VEX reciprocal encoding was accepted");
    const auto rsqrtss = Codegen::DecodeReciprocal(Bytes{0xF3, 0x0F, 0x52, 0xD5}.data(), 4);
    require(rsqrtss && !rsqrtss->Vex && rsqrtss->Scalar && rsqrtss->Operation == Codegen::ReciprocalOperation::ReciprocalSquareRoot && rsqrtss->Destination == 2 && rsqrtss->Upper == 2 && rsqrtss->Source == 5, "Legacy RSQRTSS was not decoded");
    const auto rcpss = Codegen::DecodeReciprocal(Bytes{0xF3, 0x45, 0x0F, 0x53, 0xC9}.data(), 5);
    require(rcpss && !rcpss->Vex && rcpss->Scalar && rcpss->Operation == Codegen::ReciprocalOperation::Reciprocal && rcpss->Destination == 9 && rcpss->Upper == 9 && rcpss->Source == 9, "Legacy RCPSS with high registers was not decoded");
}

void converterReciprocal() {
    const auto converter = Codegen::MakeAmd64OnlyConverter();
    Bytes file(0x300, 0xCC);
    const Bytes text = {
        0xC5, 0xF8, 0x52, 0xD5,
        0xC5, 0xE8, 0x59, 0xD1,
        0xC5, 0xF8, 0x53, 0xC1,
        0xC3};
    std::copy(text.begin(), text.end(), file.begin() + 0x200);
    const auto result = converter->Convert(file, {segmentHeader(text.size())});
    require(result.Trampolines.size() == 1 && result.KeptCount == 1 && result.Bytes == file, "VRSQRTPS was not lowered or the unmovable VRCPPS was not kept");
    const auto& site = result.Trampolines[0];
    require(site.Offset == 0x200 && site.Length == 8 && result.Reports[0].InstructionName == "VRSQRTPS", "VRSQRTPS did not absorb the following VMULPS");
    require(site.Body[site.ReturnBranchOffset - 4] == 0xC5 && site.Body[site.ReturnBranchOffset - 1] == 0xD1, "Absorbed VMULPS does not run before the return jump");
    require(result.Reports[1].InstructionName == "VRCPPS" && result.Reports[1].Lowering == Codegen::Amd64OnlyLowering::Kept && result.Reports[1].Offset == 0x208, "VRCPPS before a return was not reported as kept");
    auto branchInto = file;
    const Bytes jump = {0xEB, 0x00, 0xC5, 0xF8, 0x52, 0xD5, 0xC5, 0xE8, 0x59, 0xD1, 0xC3};
    std::copy(jump.begin(), jump.end(), branchInto.begin() + 0x200);
    const auto branched = converter->Convert(branchInto, {segmentHeader(jump.size())});
    require(branched.Trampolines.size() == 1 && branched.KeptCount == 0, "A branch to the reciprocal itself must still allow a stub");
    const Bytes jumpInside = {0xEB, 0x04, 0xC5, 0xF8, 0x52, 0xD5, 0xC5, 0xE8, 0x59, 0xD1, 0xC3};
    std::copy(jumpInside.begin(), jumpInside.end(), branchInto.begin() + 0x200);
    const auto inside = converter->Convert(branchInto, {segmentHeader(jumpInside.size())});
    require(inside.Trampolines.empty() && inside.KeptCount == 1 && inside.Bytes == branchInto, "A branch into the absorbed instruction must keep the reciprocal native");
    auto ripRelative = file;
    const Bytes load = {0xC5, 0xF8, 0x52, 0xD5, 0x8B, 0x05, 0x10, 0x00, 0x00, 0x00, 0xC3};
    std::copy(load.begin(), load.end(), ripRelative.begin() + 0x200);
    const auto moved = converter->Convert(ripRelative, {segmentHeader(load.size())});
    require(moved.Trampolines.size() == 1 && moved.KeptCount == 0 && moved.Bytes == ripRelative && moved.Trampolines[0].Length == 10, "VRSQRTPS did not absorb the following RIP-relative load");
    std::vector<Codegen::StubRelocation> siteRelocations;
    std::copy_if(moved.Trampolines[0].Relocations.begin(), moved.Trampolines[0].Relocations.end(), std::back_inserter(siteRelocations), [](const Codegen::StubRelocation& relocation) { return !relocation.SharedData; });
    const auto returnBranch = moved.Trampolines[0].ReturnBranchOffset;
    require(siteRelocations.size() == 1 && siteRelocations[0].DisplacementOffset == returnBranch - 4 && siteRelocations[0].InstructionEnd == returnBranch && siteRelocations[0].SiteTarget == 10 + 0x10, "Absorbed RIP-relative load has the wrong relocation");
    for (const std::uint8_t opcode : {std::uint8_t{0x52}, std::uint8_t{0x53}}) {
        const std::string name = opcode == 0x52 ? "RSQRTPS" : "RCPPS";
        for (const Bytes& instruction : {Bytes{0x0F, opcode, 0xD5}, Bytes{0x45, 0x0F, opcode, 0xC9}}) {
            auto legacyFile = file;
            Bytes legacyText = instruction;
            legacyText.insert(legacyText.end(), {0x90, 0x90, 0xC3});
            std::copy(legacyText.begin(), legacyText.end(), legacyFile.begin() + 0x200);
            const auto legacy = converter->Convert(legacyFile, {segmentHeader(legacyText.size())});
            require(legacy.Trampolines.size() == 1 && legacy.KeptCount == 0 && legacy.Reports[0].InstructionName == name && legacy.Trampolines[0].Length == 5, "Legacy reciprocal did not absorb enough instructions for a jump");
            legacyText = instruction;
            legacyText.push_back(0xC3);
            std::copy(legacyText.begin(), legacyText.end(), legacyFile.begin() + 0x200);
            const auto kept = converter->Convert(legacyFile, {segmentHeader(legacyText.size())});
            require(kept.Trampolines.empty() && kept.KeptCount == 1 && kept.Bytes == legacyFile && kept.Reports[0].InstructionName == name, "Legacy reciprocal before a return must stay native");
        }
    }
    auto sequenceFile = file;
    const Bytes sequenceText = {0x0F, 0x52, 0xD5, 0xC5, 0xF8, 0x53, 0xC1, 0xC3};
    std::copy(sequenceText.begin(), sequenceText.end(), sequenceFile.begin() + 0x200);
    const auto sequence = converter->Convert(sequenceFile, {segmentHeader(sequenceText.size())});
    require(sequence.Trampolines.size() == 1 && sequence.KeptCount == 0 && sequence.Trampolines[0].Length == 7 && sequence.Reports[0].InstructionName == "RSQRTPS", "Mixed legacy and VEX reciprocals were not lowered together");
    for (const auto& [instruction, name] : {std::pair<Bytes, std::string>{{0xC5, 0xEA, 0x52, 0xD5}, "VRSQRTSS"}, {{0xC5, 0xEA, 0x53, 0xD5}, "VRCPSS"}, {{0xF3, 0x0F, 0x52, 0xD5}, "RSQRTSS"}, {{0xF3, 0x0F, 0x53, 0xD5}, "RCPSS"}}) {
        auto scalarFile = file;
        Bytes scalarText = instruction;
        scalarText.insert(scalarText.end(), {0x90, 0xC3});
        std::copy(scalarText.begin(), scalarText.end(), scalarFile.begin() + 0x200);
        const auto scalar = converter->Convert(scalarFile, {segmentHeader(scalarText.size())});
        require(scalar.Trampolines.size() == 1 && scalar.KeptCount == 0 && scalar.Reports[0].InstructionName == name && scalar.Trampolines[0].Length == 5, "Scalar reciprocal was not lowered");
    }
}

void converterStrayRex() {
    const auto converter = Codegen::MakeAmd64OnlyConverter();
    const auto convert = [&](const Bytes& text) {
        Bytes file(0x300 + text.size(), 0xCC);
        std::copy(text.begin(), text.end(), file.begin() + 0x200);
        return std::pair{file, converter->Convert(file, {segmentHeader(text.size())})};
    };
    for (const Bytes& instruction : {Bytes{0x48, 0x64, 0x0F, 0x01, 0xFC, 0x90, 0x90, 0xC3}, Bytes{0x48, 0xF0, 0x0F, 0x01, 0xFC, 0x90, 0x90, 0xC3}})
        require(failureOffset([&] { (void)convert(instruction); }, "CLZERO with a FS or LOCK prefix after a stray REX was accepted") == 0x200, "Stray REX failure does not carry the file offset");
    const auto [addressFile, addressSize32] = convert({0x48, 0x67, 0x0F, 0x01, 0xFC, 0xC3});
    require(addressSize32.Trampolines.size() == 1 && addressSize32.Trampolines[0].Length == 5 && addressSize32.Reports[0].InstructionName == "CLZERO", "67h CLZERO after a stray REX was not lowered as one instruction");
    const auto [movntsFile, movnts] = convert({0x48, 0xF3, 0x0F, 0x2B, 0x00, 0xC3});
    auto expected = movntsFile;
    expected[0x203] = 0x11;
    require(movnts.ReplacedCount == 1 && movnts.Reports[0].InstructionName == "MOVNTSS" && movnts.Bytes == expected, "MOVNTSS after a stray REX was not rewritten");
    for (const Bytes& following : {Bytes{0x48, 0x64, 0x8B, 0x00}, Bytes{0x48, 0x67, 0x8B, 0x00}, Bytes{0x48, 0xF0, 0x01, 0x00}}) {
        Bytes text = {0x0F, 0x01, 0xFC};
        text.insert(text.end(), following.begin(), following.end());
        text.push_back(0xC3);
        const auto [file, result] = convert(text);
        require(result.Trampolines.size() == 1 && result.Trampolines[0].Length == 7, "Instruction with a stray REX was not absorbed whole");
        const auto& body = result.Trampolines[0].Body;
        const auto returnBranch = result.Trampolines[0].ReturnBranchOffset;
        require(Bytes(body.begin() + static_cast<std::ptrdiff_t>(returnBranch - following.size()), body.begin() + static_cast<std::ptrdiff_t>(returnBranch)) == following, "Absorbed instruction lost its prefixes");
    }
}

void rewriterStrayRex() {
    const Bytes code = {0x48, 0x2E, 0xE9, 0x01, 0x00, 0x00, 0x00, 0x90, 0xC3};
    const auto rewritten = Codegen::X64InstructionRewriter{}.Rewrite(code, {7, {0x66, 0x90}});
    const Bytes expected = {0x48, 0x2E, 0xE9, 0x02, 0x00, 0x00, 0x00, 0x66, 0x90, 0xC3};
    require(rewritten.Bytes == expected, "Branch with a stray REX was not adjusted by a length-changing rewrite");
}

void rewriterReferenceSites() {
    const std::vector<std::tuple<Bytes, std::uint64_t, Bytes>> cases = {
        {{0x90, 0x48, 0xB8, 0x05, 0xF0, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0xC3}, 0,
         {0x66, 0x90, 0x48, 0xB8, 0x05, 0xF0, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0xC3}},
        {{0xC5, 0xF9, 0x6F, 0x05, 0x01, 0x00, 0x00, 0x00, 0x90, 0xC3}, 8,
         {0xC5, 0xF9, 0x6F, 0x05, 0x02, 0x00, 0x00, 0x00, 0x66, 0x90, 0xC3}},
        {{0x66, 0x0F, 0x38, 0x00, 0x05, 0x01, 0x00, 0x00, 0x00, 0x90, 0xC3}, 9,
         {0x66, 0x0F, 0x38, 0x00, 0x05, 0x02, 0x00, 0x00, 0x00, 0x66, 0x90, 0xC3}},
        {{0xE2, 0x01, 0x90, 0xC3}, 2, {0xE2, 0x02, 0x66, 0x90, 0xC3}}};
    for (const auto& [code, offset, expected] : cases)
        require(Codegen::X64InstructionRewriter{}.Rewrite(code, {offset, {0x66, 0x90}}).Bytes == expected, "Length-changing rewrite adjusted an immediate or missed a VEX, three-byte or LOOP reference");
}

void converterFailureOffsets() {
    const auto converter = Codegen::MakeAmd64OnlyConverter();
    const auto file = segmentFixture();
    auto undecodable = file;
    const Bytes bareSse4a = {0x0F, 0x78, 0xC0, 0x00};
    std::copy(bareSse4a.begin(), bareSse4a.end(), undecodable.begin() + 0x20F);
    require(failureOffset([&] { (void)converter->Convert(undecodable, {segmentHeader(20)}); }, "Undecodable instruction was accepted") == 0x20F, "Decoder failure does not carry the file offset");
    auto memoryForm = file;
    memoryForm[0x20C] = 0x08;
    require(failureOffset([&] { (void)converter->Convert(memoryForm, {segmentHeader(20)}); }, "INSERTQ memory form was accepted") == 0x208, "SSE4a operand failure does not carry the file offset");
    auto movntsRegister = file;
    movntsRegister[0x212] = 0xC1;
    require(failureOffset([&] { (void)converter->Convert(movntsRegister, {segmentHeader(20)}); }, "MOVNTSS register form was accepted") == 0x20F, "MOVNTSS failure does not carry the file offset");
    auto lockedWait = file;
    const Bytes lockedWaitBytes = {0xF0, 0x0F, 0x01, 0xFB};
    std::copy(lockedWaitBytes.begin(), lockedWaitBytes.end(), lockedWait.begin() + 0x20F);
    require(failureOffset([&] { (void)converter->Convert(lockedWait, {segmentHeader(20)}); }, "LOCK MWAITX was accepted") == 0x20F, "Unsupported instruction failure does not carry the file offset");
}

Bytes elfFixture(const Bytes& text) {
    Bytes bytes(0x400);
    bytes[0] = 0x7F;
    bytes[1] = 'E';
    bytes[2] = 'L';
    bytes[3] = 'F';
    bytes[4] = 2;
    bytes[5] = 1;
    bytes[6] = 1;
    write<std::uint16_t>(bytes, 16, 3);
    write<std::uint16_t>(bytes, 18, 62);
    write<std::uint64_t>(bytes, 24, 0x1000);
    write<std::uint64_t>(bytes, 32, 64);
    write<std::uint16_t>(bytes, 54, 56);
    write<std::uint16_t>(bytes, 56, 7);
    write<std::uint32_t>(bytes, 64, 1);
    write<std::uint32_t>(bytes, 68, 5);
    write<std::uint64_t>(bytes, 72, 0x200);
    write<std::uint64_t>(bytes, 80, 0x1000);
    write<std::uint64_t>(bytes, 96, 0x100);
    write<std::uint64_t>(bytes, 104, 0x100);
    write<std::uint64_t>(bytes, 112, 0x1000);
    write<std::uint32_t>(bytes, 120, 1);
    write<std::uint32_t>(bytes, 124, 6);
    write<std::uint64_t>(bytes, 128, 0x300);
    write<std::uint64_t>(bytes, 136, 0x2000);
    write<std::uint64_t>(bytes, 152, 0x100);
    write<std::uint64_t>(bytes, 160, 0x100);
    write<std::uint64_t>(bytes, 168, 0x1000);
    std::fill(bytes.begin() + 0x200, bytes.begin() + 0x300, 0xCC);
    std::copy(text.begin(), text.end(), bytes.begin() + 0x200);
    return bytes;
}

std::vector<Domain::ProgramHeader> elfHeaders() {
    return {{1, 5, 0x200, 0x1000, 0, 0x100, 0x100, 0x1000}, {1, 6, 0x300, 0x2000, 0, 0x100, 0x100, 0x1000}};
}

Elfpatcher::Linux::LinuxElfPatcher linuxPatcher() {
    const auto byteWriter = std::make_shared<Io::ByteWriter>();
    return Elfpatcher::Linux::LinuxElfPatcher(
        std::make_shared<Elfpatcher::EntryStubBuilder>(),
        std::make_shared<Elfpatcher::ProgramHeaderLayoutBuilder>(std::make_shared<Elfpatcher::SegmentFilter>(), byteWriter),
        std::make_shared<Elfpatcher::SectionHeaderTableBuilder>(byteWriter),
        byteWriter);
}

std::uint64_t executableFileOffset(const Bytes& output, const std::uint64_t address) {
    const auto phOff = read<std::uint64_t>(output, 32);
    const auto phNum = read<std::uint16_t>(output, 56);
    for (std::uint16_t index = 0; index < phNum; ++index) {
        const auto header = phOff + index * 56;
        if (read<std::uint32_t>(output, header) != 1) continue;
        const auto vaddr = read<std::uint64_t>(output, header + 16);
        const auto memSize = read<std::uint64_t>(output, header + 40);
        if (address < vaddr || address >= vaddr + memSize) continue;
        require((read<std::uint32_t>(output, header + 4) & 1) != 0, "Linux stub segment is not executable");
        return read<std::uint64_t>(output, header + 8) + (address - vaddr);
    }
    throw std::runtime_error("Linux stub is not inside a PT_LOAD segment");
}

void linuxPlacement() {
    const auto source = elfFixture({0xEB, 0x06, 0xF2, 0x0F, 0x78, 0xDB, 0x08, 0x08, 0xC3});
    const auto headers = elfHeaders();
    const auto converted = Codegen::MakeAmd64OnlyConverter()->Convert(source, {headers[0]});
    require(converted.Trampolines.size() == 1 && converted.Bytes == source, "Linux fixture conversion produced unexpected results");
    auto patcher = linuxPatcher();
    const auto output = patcher.Patch(converted.Bytes, headers, {}, 0, "$ORIGIN/libs", true, false, converted.Trampolines);
    require(output[0x202] == 0xE9 && output[0x207] == 0x90, "Linux site was not replaced by a jump");
    const auto target = 0x1002 + 5 + static_cast<std::int64_t>(read<std::int32_t>(output, 0x203));
    require(target % 16 == 0 && target > 0x2100, "Linux stub is misaligned or inside the original image");
    const auto bodyOffset = executableFileOffset(output, static_cast<std::uint64_t>(target));
    auto expectedBody = kInsertqSelfBody;
    write<std::int32_t>(expectedBody, 10, static_cast<std::int32_t>(0x1008 - (target + 9 + 5)));
    const Bytes actualBody(output.begin() + static_cast<std::ptrdiff_t>(bodyOffset), output.begin() + static_cast<std::ptrdiff_t>(bodyOffset + expectedBody.size()));
    require(actualBody == expectedBody, "Linux stub body or return branch is wrong");
    auto altered = converted.Bytes;
    altered[0x205] = 0xDC;
    requireFailure([&] { (void)patcher.Patch(altered, headers, {}, 0, "$ORIGIN/libs", true, false, converted.Trampolines); }, "Changed Linux site bytes were accepted");

    const auto islandSource = elfFixture({0x0F, 0x01, 0xFC, 0xC5, 0xF9, 0xD4, 0xC1, 0xC5, 0xF9, 0xD4, 0xC1, 0xC5, 0xF9, 0xD4, 0xC1, 0xC5, 0xF9, 0xD4, 0xC1, 0xC3, 0xEB, 0xED});
    const auto islandConverted = Codegen::MakeAmd64OnlyConverter()->Convert(islandSource, {headers[0]});
    require(islandConverted.Trampolines.size() == 3 && islandConverted.Trampolines[2].InPlace && islandConverted.Bytes == islandSource, "Linux island conversion mutated source bytes before patching");
    const auto islandOutput = patcher.Patch(islandConverted.Bytes, headers, {}, 0, "$ORIGIN/libs", true, false, islandConverted.Trampolines);
    require(Bytes(islandOutput.begin() + 0x200, islandOutput.begin() + 0x203) == Bytes{0xEB, 0x09, 0xCC} && islandOutput[0x203] == 0xE9 && islandOutput[0x20B] == 0xE9, "Linux patcher did not write the in-place island short jump");
}

void linuxRipRelativePlacement() {
    Bytes text = {0x0F, 0x38, 0xCC, 0x15, 0x00, 0x00, 0x00, 0x00, 0xC3};
    write<std::int32_t>(text, 4, 0x2040 - 0x1008);
    const auto source = elfFixture(text);
    const auto headers = elfHeaders();
    const auto converted = Codegen::MakeAmd64OnlyConverter()->Convert(source, {headers[0]});
    require(converted.Trampolines.size() == 1 && converted.Trampolines[0].Relocations.size() == 1, "RIP-relative Linux fixture was not lowered with a relocation");
    auto patcher = linuxPatcher();
    const auto output = patcher.Patch(converted.Bytes, headers, {}, 0, "$ORIGIN/libs", true, false, converted.Trampolines);
    require(output[0x200] == 0xE9, "RIP-relative Linux site was not replaced by a jump");
    const auto stub = 0x1000 + 5 + static_cast<std::int64_t>(read<std::int32_t>(output, 0x201));
    const auto& relocation = converted.Trampolines[0].Relocations[0];
    const auto bodyOffset = executableFileOffset(output, static_cast<std::uint64_t>(stub));
    const auto operand = stub + static_cast<std::int64_t>(relocation.InstructionEnd) + read<std::int32_t>(output, bodyOffset + relocation.DisplacementOffset);
    require(operand == 0x2040, "Relocated RIP-relative operand does not reach the original address");
}

std::vector<std::array<std::uint64_t, 8>> stackHeaders(const Bytes& output) {
    const auto phOff = read<std::uint64_t>(output, 32);
    const auto phNum = read<std::uint16_t>(output, 56);
    std::vector<std::array<std::uint64_t, 8>> found;
    for (std::uint16_t index = 0; index < phNum; ++index) {
        const auto header = static_cast<std::size_t>(phOff) + index * 56;
        if (read<std::uint32_t>(output, header) != Elfpatcher::PT_GNU_STACK) continue;
        found.push_back({read<std::uint32_t>(output, header), read<std::uint32_t>(output, header + 4),
            read<std::uint64_t>(output, header + 8), read<std::uint64_t>(output, header + 16),
            read<std::uint64_t>(output, header + 24), read<std::uint64_t>(output, header + 32),
            read<std::uint64_t>(output, header + 40), read<std::uint64_t>(output, header + 48)});
    }
    return found;
}

void linuxStackSynthesis() {
    const auto patchOutput = [](std::uint16_t slots, std::vector<Domain::ProgramHeader> headers) {
        auto elf = elfFixture({0xC3});
        write<std::uint16_t>(elf, 56, slots);
        auto patcher = linuxPatcher();
        return patcher.Patch(std::move(elf), std::move(headers), {}, 0, "$ORIGIN/libs", true, false, {});
    };
    const Domain::ProgramHeader inputStack{Elfpatcher::PT_GNU_STACK, 6, 0, 0, 0, 0, 0x20000, 16};
    const std::vector<std::array<std::uint64_t, 8>> synthetic = {{Elfpatcher::PT_GNU_STACK, 6, 0, 0, 0, 0, 0, 16}};
    const std::vector<std::array<std::uint64_t, 8>> preserved = {{Elfpatcher::PT_GNU_STACK, 6, 0, 0, 0, 0, 0x20000, 16}};

    const auto exactFit = patchOutput(8, elfHeaders());
    require(read<std::uint64_t>(exactFit, 32) >= 0x400, "a full input table must move to make room for the synthetic stack");
    require(read<std::uint16_t>(exactFit, 56) == 9, "the output must use the reserved synthetic stack slot");
    require(stackHeaders(exactFit) == synthetic, "the synthetic stack must be PT_GNU_STACK with PF_R|PF_W and alignment 16");

    const auto spareSlot = patchOutput(9, elfHeaders());
    require(read<std::uint64_t>(spareSlot, 32) == 64, "the required count must not move a table that has a free slot");
    require(read<std::uint16_t>(spareSlot, 56) == 9, "the free slot must be filled by the synthetic stack");
    require(stackHeaders(spareSlot) == synthetic, "the synthetic stack must be PT_GNU_STACK with PF_R|PF_W and alignment 16");

    const auto roomyTable = patchOutput(10, elfHeaders());
    require(read<std::uint64_t>(roomyTable, 32) == 64, "the required count must not move a table with spare slots");
    require(read<std::uint16_t>(roomyTable, 56) == 9, "the output count must match the required count");
    require(stackHeaders(roomyTable) == synthetic, "the synthetic stack must be PT_GNU_STACK with PF_R|PF_W and alignment 16");

    const auto keptStackExact = patchOutput(9, {elfHeaders()[0], elfHeaders()[1], inputStack});
    require(read<std::uint64_t>(keptStackExact, 32) == 64, "an input stack must not over-reserve a header slot");
    require(read<std::uint16_t>(keptStackExact, 56) == 9, "an input stack must not grow the output count");
    require(stackHeaders(keptStackExact) == preserved, "a kept PT_GNU_STACK must stay unchanged");

    const auto keptStackShort = patchOutput(8, {elfHeaders()[0], elfHeaders()[1], inputStack});
    require(read<std::uint64_t>(keptStackShort, 32) >= 0x400, "a full input table must move when the kept stack does not fit");
    require(read<std::uint16_t>(keptStackShort, 56) == 9, "the moved table must carry the kept stack");
    require(stackHeaders(keptStackShort) == preserved, "a kept PT_GNU_STACK must stay unchanged");
}

}

#if (defined(__linux__) || defined(__APPLE__)) && defined(__x86_64__)
bool hostExecutes(const Bytes& instruction, const char* skipped) {
    if (LoweringExecution::HostExecutes(instruction)) return true;
    std::cout << "skipped: " << skipped << '\n';
    return false;
}

bool hostExecutesAvx(const char* skipped) {
    return hostExecutes({0xC5, 0xFC, 0x57, 0xC0}, skipped);
}

std::uint64_t extrqReference(std::uint64_t value, std::uint64_t control) {
    const auto length = static_cast<unsigned>(control & 0x3f);
    const auto index = static_cast<unsigned>((control >> 8) & 0x3f);
    const auto shifted = value >> index;
    return length == 0 ? shifted : shifted & ((std::uint64_t{1} << length) - 1);
}

std::uint64_t insertqReference(std::uint64_t destination, std::uint64_t value, std::uint64_t control) {
    const auto length = static_cast<unsigned>(control & 0x3f);
    const auto index = static_cast<unsigned>((control >> 8) & 0x3f);
    const auto mask = length == 0 ? ~std::uint64_t{0} : ((std::uint64_t{1} << length) - 1);
    return (destination & ~(mask << index)) | ((value & mask) << index);
}

constexpr std::uint64_t kStubScratch[2] = {0x0123456789abcdefull, 0xfedcba9876543210ull};

std::uint32_t rotr(const std::uint32_t value, const unsigned count) {
    return (value >> count) | (value << (32 - count));
}

std::array<std::uint64_t, 2> sha256Reference(const std::uint8_t opcode, const std::uint64_t (&first)[2], const std::uint64_t (&second)[2], const std::uint64_t (&keys)[2]) {
    std::uint32_t a[4];
    std::uint32_t b[4];
    std::uint32_t k[4];
    std::uint32_t r[4];
    std::memcpy(a, first, sizeof(a));
    std::memcpy(b, second, sizeof(b));
    std::memcpy(k, keys, sizeof(k));
    const auto sigma0 = [](const std::uint32_t w) { return rotr(w, 7) ^ rotr(w, 18) ^ (w >> 3); };
    const auto sigma1 = [](const std::uint32_t w) { return rotr(w, 17) ^ rotr(w, 19) ^ (w >> 10); };
    if (opcode == 0xCC) {
        for (int lane = 0; lane < 3; ++lane) r[lane] = a[lane] + sigma0(a[lane + 1]);
        r[3] = a[3] + sigma0(b[0]);
    } else if (opcode == 0xCD) {
        r[0] = a[0] + sigma1(b[2]);
        r[1] = a[1] + sigma1(b[3]);
        r[2] = a[2] + sigma1(r[0]);
        r[3] = a[3] + sigma1(r[1]);
    } else {
        std::uint32_t sa = b[3], sb = b[2], sc = a[3], sd = a[2], se = b[1], sf = b[0], sg = a[1], sh = a[0];
        for (int round = 0; round < 2; ++round) {
            const auto t1 = sh + (rotr(se, 6) ^ rotr(se, 11) ^ rotr(se, 25)) + ((se & sf) ^ (~se & sg)) + k[round];
            const auto t2 = (rotr(sa, 2) ^ rotr(sa, 13) ^ rotr(sa, 22)) + ((sa & sb) ^ (sa & sc) ^ (sb & sc));
            sh = sg; sg = sf; sf = se; se = sd + t1; sd = sc; sc = sb; sb = sa; sa = t1 + t2;
        }
        r[0] = sf;
        r[1] = se;
        r[2] = sb;
        r[3] = sa;
    }
    std::array<std::uint64_t, 2> result{};
    std::memcpy(result.data(), r, sizeof(r));
    return result;
}

std::array<std::uint64_t, 2> runRegisterFormStub(const Bytes& site, const std::uint64_t (&destination)[2], const std::uint64_t (&source)[2]) {
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher();
    const auto match = matcher->Match(site.data(), site.size());
    require(match && match->Lowering != Codegen::Amd64OnlyLowering::Unsupported, "Register form stub was not produced");
    auto body = match->Lowering == Codegen::Amd64OnlyLowering::InPlace ? match->ReplacementBytes : match->StubBody;
    const auto ret = body.size();
    body.push_back(0xC3);
    if (match->Lowering == Codegen::Amd64OnlyLowering::Trampoline) {
        const auto displacement = static_cast<std::int32_t>(ret - (match->ReturnBranchOffset + 5));
        std::memcpy(body.data() + match->ReturnBranchOffset + 1, &displacement, sizeof(displacement));
    }
    void* code = mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    require(code != MAP_FAILED, "cannot map executable memory for the stub");
    std::memcpy(code, body.data(), body.size());
    alignas(16) std::uint64_t destinationIn[2] = {destination[0], destination[1]};
    alignas(16) std::uint64_t sourceIn[2] = {source[0], source[1]};
    alignas(16) std::uint64_t out[2] = {};
    alignas(16) std::uint64_t scratchIn[2] = {kStubScratch[0], kStubScratch[1]};
    alignas(16) std::uint64_t scratchOut[2] = {};
    alignas(16) std::uint64_t spareIn[2] = {kStubScratch[1], kStubScratch[0]};
    alignas(16) std::uint64_t spareOut[2] = {};
    asm volatile(
        "movdqu (%[scratch]), %%xmm0\n\t"
        "movdqu (%[spare]), %%xmm1\n\t"
        "movdqu (%[dst]), %%xmm2\n\t"
        "movdqu (%[ctl]), %%xmm5\n\t"
        "mov %[ctl], %%rcx\n\t"
        "mov %[ctl], %%r12\n\t"
        "mov $16, %%eax\n\t"
        "sub $128, %%rsp\n\t"
        "movdqu %%xmm5, 0x10(%%rsp)\n\t"
        "call *%[code]\n\t"
        "add $128, %%rsp\n\t"
        "movdqu %%xmm2, (%[out])\n\t"
        "movdqu %%xmm0, (%[scratchOut])\n\t"
        "movdqu %%xmm1, (%[spareOut])\n\t"
        :
        : [scratch] "r"(scratchIn), [spare] "r"(spareIn), [dst] "r"(destinationIn), [ctl] "r"(sourceIn), [code] "r"(code), [out] "r"(out), [scratchOut] "r"(scratchOut), [spareOut] "r"(spareOut)
        : "rax", "rcx", "r12", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "memory", "cc");
    munmap(code, 4096);
    require(scratchOut[0] == scratchIn[0] && scratchOut[1] == scratchIn[1], "Register form stub clobbered a scratch register");
    require(spareOut[0] == spareIn[0] && spareOut[1] == spareIn[1], "Stub clobbered xmm1");
    return {out[0], out[1]};
}

void registerFormExecution() {
    const Bytes extrqDistinct = {0x66, 0x0F, 0x79, 0xD5};
    const Bytes extrqSame = {0x66, 0x0F, 0x79, 0xD2};
    const Bytes insertqDistinct = {0xF2, 0x0F, 0x79, 0xD5};
    const Bytes insertqSame = {0xF2, 0x0F, 0x79, 0xD2};
    const std::uint64_t value = 0x9e3779b97f4a7c15ull;
    const std::uint64_t destination = 0x0f1e2d3c4b5a6978ull;
    for (const auto [length, index] : {std::pair{8u, 4u}, {0u, 0u}, {40u, 20u}, {63u, 1u}, {1u, 63u}, {16u, 48u}, {1u, 0u}, {32u, 32u}}) {
        const auto control = static_cast<std::uint64_t>(length) | (static_cast<std::uint64_t>(index) << 8) | 0xffffc000ull;
        require(runRegisterFormStub(extrqDistinct, {value, 0x1122334455667788ull}, {control, 0}) == std::array<std::uint64_t, 2>{extrqReference(value, control), 0}, "EXTRQ register form stub computed the wrong field");
        require(runRegisterFormStub(extrqSame, {control, 0x1122334455667788ull}, {control, 0x1122334455667788ull}) == std::array<std::uint64_t, 2>{extrqReference(control, control), 0}, "EXTRQ register form stub with equal operands computed the wrong field");
        const auto insertqControl = control | 0xC0ull;
        require(runRegisterFormStub(insertqDistinct, {destination, 0x1122334455667788ull}, {value, insertqControl})[0] == insertqReference(destination, value, insertqControl), "INSERTQ register form stub computed the wrong field");
        require(runRegisterFormStub(insertqSame, {value, insertqControl}, {value, insertqControl})[0] == insertqReference(value, value, insertqControl), "INSERTQ register form stub with equal operands computed the wrong field");
    }
}

void immediateFormExecution() {
    const std::uint64_t value = 0x9e3779b97f4a7c15ull;
    const std::uint64_t destination = 0x0f1e2d3c4b5a6978ull;
    const std::uint64_t high = 0x1122334455667788ull;
    for (const auto [length, index] : {std::pair{0u, 0u}, {24u, 40u}, {8u, 0u}, {16u, 0u}, {32u, 0u}, {8u, 40u}, {5u, 3u}, {63u, 1u}, {1u, 63u}}) {
        const auto control = static_cast<std::uint64_t>(length) | (static_cast<std::uint64_t>(index) << 8);
        const auto length8 = static_cast<std::uint8_t>(length);
        const auto index8 = static_cast<std::uint8_t>(index);
        require(runRegisterFormStub({0x66, 0x0F, 0x78, 0xC2, length8, index8}, {value, high}, {0, 0}) == std::array<std::uint64_t, 2>{extrqReference(value, control), 0}, "EXTRQ immediate form computed the wrong result");
        require(runRegisterFormStub({0xF2, 0x0F, 0x78, 0xD5, length8, index8}, {destination, high}, {value, high}) == std::array<std::uint64_t, 2>{insertqReference(destination, value, control), 0}, "INSERTQ immediate form computed the wrong result");
        require(runRegisterFormStub({0xF2, 0x0F, 0x78, 0xD2, length8, index8}, {value, high}, {value, high}) == std::array<std::uint64_t, 2>{insertqReference(value, value, control), 0}, "INSERTQ immediate form with equal operands computed the wrong result");
    }
}

void sha256Execution() {
    const std::uint64_t state[2] = {0x6a09e667bb67ae85ull, 0x3c6ef372a54ff53aull};
    const std::uint64_t words[2] = {0x510e527f9b05688cull, 0x1f83d9ab5be0cd19ull};
    for (const std::uint8_t opcode : {std::uint8_t{0xCB}, std::uint8_t{0xCC}, std::uint8_t{0xCD}}) {
        const Bytes distinct = {0x0F, 0x38, opcode, 0xD5};
        const Bytes same = {0x0F, 0x38, opcode, 0xD2};
        require(runRegisterFormStub(distinct, state, words) == sha256Reference(opcode, state, words, kStubScratch), "SHA-256 stub computed the wrong result");
        require(runRegisterFormStub(same, state, state) == sha256Reference(opcode, state, state, kStubScratch), "SHA-256 stub with equal operands computed the wrong result");
        for (const auto& memory : {Bytes{0x0F, 0x38, opcode, 0x11}, Bytes{0x0F, 0x38, opcode, 0x54, 0x24, 0x18}, Bytes{0x0F, 0x38, opcode, 0x54, 0x04, 0x08}, Bytes{0x2E, 0x41, 0x0F, 0x38, opcode, 0x14, 0x24}, Bytes{0x0F, 0x38, opcode, 0x91, 0x00, 0x00, 0x00, 0x00}})
            require(runRegisterFormStub(memory, state, words) == sha256Reference(opcode, state, words, kStubScratch), "SHA-256 memory form stub computed the wrong result");
    }
}

struct StubRun {
    std::uint64_t Rax;
    std::uint64_t Rcx;
    std::uint64_t Flags;
    std::uint64_t Xmm[16][2];
    std::uint64_t SiteAddress;
};

StubRun runStubBody(const Codegen::Amd64OnlyMatch& match, const std::uint64_t rax, const std::uint64_t (&xmmIn)[16][2], const Bytes& data = {}) {
    require(match.Lowering == Codegen::Amd64OnlyLowering::Trampoline, "Stub was not produced");
    auto body = match.StubBody;
    const auto ret = body.size();
    body.push_back(0xC3);
    const auto displacement = static_cast<std::int32_t>(ret - (match.ReturnBranchOffset + 5));
    std::memcpy(body.data() + match.ReturnBranchOffset + 1, &displacement, sizeof(displacement));
    require(body.size() <= 4096 && data.size() <= 4096, "Stub or its data does not fit in a page");
    auto* code = static_cast<std::uint8_t*>(mmap(nullptr, 3 * 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    require(code != MAP_FAILED, "cannot map executable memory for the stub");
    StubRun run{};
    run.SiteAddress = reinterpret_cast<std::uint64_t>(code) + 4096;
    Codegen::ApplyStubRelocations(std::span<std::uint8_t>(body).first(match.ReturnBranchOffset), match.Relocations, run.SiteAddress, reinterpret_cast<std::uint64_t>(code), 0);
    std::memcpy(code, body.data(), body.size());
    std::copy(data.begin(), data.end(), code + 2 * 4096);
    asm volatile(
        "movdqu 0x00(%[xmmIn]), %%xmm0\n\t"
        "movdqu 0x10(%[xmmIn]), %%xmm1\n\t"
        "movdqu 0x20(%[xmmIn]), %%xmm2\n\t"
        "movdqu 0x30(%[xmmIn]), %%xmm3\n\t"
        "movdqu 0x40(%[xmmIn]), %%xmm4\n\t"
        "movdqu 0x50(%[xmmIn]), %%xmm5\n\t"
        "movdqu 0x60(%[xmmIn]), %%xmm6\n\t"
        "movdqu 0x70(%[xmmIn]), %%xmm7\n\t"
        "movdqu 0x80(%[xmmIn]), %%xmm8\n\t"
        "movdqu 0x90(%[xmmIn]), %%xmm9\n\t"
        "movdqu 0xa0(%[xmmIn]), %%xmm10\n\t"
        "movdqu 0xb0(%[xmmIn]), %%xmm11\n\t"
        "movdqu 0xc0(%[xmmIn]), %%xmm12\n\t"
        "movdqu 0xd0(%[xmmIn]), %%xmm13\n\t"
        "movdqu 0xe0(%[xmmIn]), %%xmm14\n\t"
        "movdqu 0xf0(%[xmmIn]), %%xmm15\n\t"
        "mov %[raxIn], %%rax\n\t"
        "movabs $0x1122334455667788, %%rcx\n\t"
        "sub $128, %%rsp\n\t"
        "pushq $0x8D7\n\t"
        "popfq\n\t"
        "call *%[code]\n\t"
        "pushfq\n\t"
        "popq %[flags]\n\t"
        "add $128, %%rsp\n\t"
        "mov %%rax, %[raxOut]\n\t"
        "mov %%rcx, %[rcxOut]\n\t"
        "movdqu %%xmm0, 0x00(%[xmmOut])\n\t"
        "movdqu %%xmm1, 0x10(%[xmmOut])\n\t"
        "movdqu %%xmm2, 0x20(%[xmmOut])\n\t"
        "movdqu %%xmm3, 0x30(%[xmmOut])\n\t"
        "movdqu %%xmm4, 0x40(%[xmmOut])\n\t"
        "movdqu %%xmm5, 0x50(%[xmmOut])\n\t"
        "movdqu %%xmm6, 0x60(%[xmmOut])\n\t"
        "movdqu %%xmm7, 0x70(%[xmmOut])\n\t"
        "movdqu %%xmm8, 0x80(%[xmmOut])\n\t"
        "movdqu %%xmm9, 0x90(%[xmmOut])\n\t"
        "movdqu %%xmm10, 0xa0(%[xmmOut])\n\t"
        "movdqu %%xmm11, 0xb0(%[xmmOut])\n\t"
        "movdqu %%xmm12, 0xc0(%[xmmOut])\n\t"
        "movdqu %%xmm13, 0xd0(%[xmmOut])\n\t"
        "movdqu %%xmm14, 0xe0(%[xmmOut])\n\t"
        "movdqu %%xmm15, 0xf0(%[xmmOut])\n\t"
        : [flags] "=&r"(run.Flags), [raxOut] "=&r"(run.Rax), [rcxOut] "=&r"(run.Rcx)
        : [xmmIn] "r"(xmmIn), [xmmOut] "r"(run.Xmm), [raxIn] "r"(rax), [code] "r"(code)
        : "rax", "rcx", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15", "memory", "cc");
    munmap(code, 3 * 4096);
    return run;
}

void clzeroExecution() {
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher();
    const Bytes plain = {0x0F, 0x01, 0xFC};
    const Bytes addressSize32 = {0x67, 0x0F, 0x01, 0xFC};
    const Bytes add = {0x48, 0x83, 0xC0, 0x40};
    const std::vector<std::span<const std::uint8_t>> pair = {plain, plain};
    struct Case {
        std::optional<Codegen::Amd64OnlyMatch> Match;
        bool Low;
        std::uint64_t Junk;
        std::uint64_t Advance;
        const char* Name;
    };
    const std::vector<Case> cases = {
        {matcher->Match(plain.data(), plain.size()), false, 0, 0, "CLZERO stub"},
        {matcher->Match(addressSize32.data(), addressSize32.size()), true, 0x5A5A5A5A00000000ull, 0, "67h CLZERO stub"},
        {matcher->Match(plain.data(), plain.size(), add), false, 0, 64, "CLZERO stub with a trailing add"},
        {matcher->MatchSequence(pair, {}), false, 0, 0, "CLZERO sequence stub"}};
    std::uint64_t xmmIn[16][2];
    for (unsigned reg = 0; reg < 16; ++reg) {
        xmmIn[reg][0] = 0x0101010101010101ull * (reg + 1);
        xmmIn[reg][1] = ~xmmIn[reg][0];
    }
    for (const auto& item : cases) {
        require(item.Match.has_value(), item.Name);
        auto* buffer = static_cast<std::uint8_t*>(mmap(item.Low ? reinterpret_cast<void*>(std::uintptr_t{0x40000000}) : nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | (item.Low ? MAP_32BIT : 0), -1, 0));
        require(buffer != MAP_FAILED, "cannot map the CLZERO buffer");
        require(!item.Low || reinterpret_cast<std::uintptr_t>(buffer) + 4096 <= (std::uintptr_t{1} << 32), "the CLZERO buffer for the 32-bit address form is not below 4 GiB");
        for (const std::size_t offset : {std::size_t{0x80}, std::size_t{0xAD}, std::size_t{0xFF}}) {
            std::memset(buffer, 0xA5, 4096);
            const auto address = reinterpret_cast<std::uint64_t>(buffer + offset);
            const auto run = runStubBody(*item.Match, address | item.Junk, xmmIn);
            const auto line = offset & ~std::size_t{63};
            for (std::size_t index = 0; index < 4096; ++index)
                require(buffer[index] == (index >= line && index < line + 64 ? 0x00 : 0xA5), "CLZERO stub did not clear exactly the addressed line");
            require(run.Rax == (address | item.Junk) + item.Advance && run.Rcx == 0x1122334455667788ull, "CLZERO stub changed rax or rcx");
            for (unsigned reg = 0; reg < 16; ++reg)
                require(run.Xmm[reg][0] == xmmIn[reg][0] && run.Xmm[reg][1] == xmmIn[reg][1], "CLZERO stub clobbered an xmm register");
            if (item.Advance == 0)
                require((run.Flags & 0x8D5) == (0x8D7 & 0x8D5), "CLZERO stub changed RFLAGS");
        }
        munmap(buffer, 4096);
    }
}

std::uint32_t rotl(const std::uint32_t value, const unsigned count) {
    return (value << count) | (value >> (32 - count));
}

std::array<std::uint32_t, 4> sha1Reference(const Codegen::Sha1Operands& operands, const std::uint32_t (&x)[4], const std::uint32_t (&y)[4]) {
    switch (operands.Operation) {
    case Codegen::Sha1Operation::Nexte:
        return {y[0], y[1], y[2], y[3] + rotl(x[3], 30)};
    case Codegen::Sha1Operation::Msg1:
        return {x[0] ^ y[2], x[1] ^ y[3], x[2] ^ x[0], x[3] ^ x[1]};
    case Codegen::Sha1Operation::Msg2: {
        const auto w16 = rotl(x[3] ^ y[2], 1);
        return {rotl(x[0] ^ w16, 1), rotl(x[1] ^ y[0], 1), rotl(x[2] ^ y[1], 1), w16};
    }
    case Codegen::Sha1Operation::Rnds4:
        break;
    }
    constexpr std::uint32_t keys[4] = {0x5A827999, 0x6ED9EBA1, 0x8F1BBCDC, 0xCA62C1D6};
    std::uint32_t a = x[3], b = x[2], c = x[1], d = x[0], e = 0;
    for (int round = 0; round < 4; ++round) {
        std::uint32_t f = b ^ c ^ d;
        if (operands.Function == 0) f = (b & c) ^ (~b & d);
        if (operands.Function == 2) f = (b & c) ^ (b & d) ^ (c & d);
        const auto next = f + rotl(a, 5) + y[3 - round] + e + keys[operands.Function];
        e = d; d = c; c = rotl(b, 30); b = a; a = next;
    }
    return {d, c, b, a};
}

void sha1Execution() {
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher();
    std::uint64_t seed = 0x9e3779b97f4a7c15ull;
    const auto random = [&] { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; };
    const std::vector<Bytes> sites = {
        {0x0F, 0x3A, 0xCC, 0xD5, 0x00}, {0x0F, 0x3A, 0xCC, 0xD5, 0x01}, {0x0F, 0x3A, 0xCC, 0xD5, 0x02}, {0x0F, 0x3A, 0xCC, 0xD5, 0xFF},
        {0x0F, 0x3A, 0xCC, 0xD2, 0x02}, {0x45, 0x0F, 0x3A, 0xCC, 0xCE, 0x00}, {0x41, 0x0F, 0x3A, 0xCC, 0xC0, 0x01},
        {0x0F, 0x38, 0xC8, 0xD5}, {0x0F, 0x38, 0xC8, 0xD2}, {0x44, 0x0F, 0x38, 0xC8, 0xC7},
        {0x0F, 0x38, 0xC9, 0xD5}, {0x0F, 0x38, 0xC9, 0xD2}, {0x41, 0x0F, 0x38, 0xC9, 0xC7},
        {0x0F, 0x38, 0xCA, 0xD5}, {0x0F, 0x38, 0xCA, 0xD2}, {0x45, 0x0F, 0x38, 0xCA, 0xFF},
        {0x0F, 0x3A, 0xCC, 0x10, 0x02}, {0x44, 0x0F, 0x3A, 0xCC, 0x40, 0x10, 0x01}, {0x0F, 0x3A, 0xCC, 0x80, 0x10, 0x00, 0x00, 0x00, 0x00}, {0x0F, 0x3A, 0xCC, 0x44, 0x20, 0x10, 0xFF},
        {0x0F, 0x38, 0xC8, 0x00}, {0x0F, 0x38, 0xC9, 0x48, 0x10}, {0x44, 0x0F, 0x38, 0xCA, 0xB8, 0x10, 0x00, 0x00, 0x00}};
    for (const auto& site : sites) {
        const auto operands = Codegen::DecodeSha1(site.data(), site.size());
        const auto match = matcher->Match(site.data(), site.size());
        require(match.has_value(), "SHA-1 stub was not produced");
        for (int sample = 0; sample < 64; ++sample) {
            std::uint64_t xmmIn[16][2];
            for (auto& reg : xmmIn) {
                reg[0] = random();
                reg[1] = random();
            }
            alignas(16) const std::uint64_t memory[4] = {random(), random(), random(), random()};
            const auto rax = operands.Memory ? reinterpret_cast<std::uint64_t>(memory) : 0x5A5A5A5A5A5A5A5Aull;
            std::uint32_t x[4];
            std::uint32_t y[4];
            std::memcpy(x, xmmIn[operands.Destination], sizeof(x));
            if (operands.Memory)
                std::memcpy(y, reinterpret_cast<const std::uint8_t*>(memory) + operands.Memory->Displacement, sizeof(y));
            else
                std::memcpy(y, xmmIn[operands.Source], sizeof(y));
            const auto expected = sha1Reference(operands, x, y);
            const auto run = runStubBody(*match, rax, xmmIn);
            for (unsigned reg = 0; reg < 16; ++reg) {
                if (reg == operands.Destination)
                    require(std::memcmp(run.Xmm[reg], expected.data(), 16) == 0, "SHA-1 stub computed the wrong result");
                else
                    require(run.Xmm[reg][0] == xmmIn[reg][0] && run.Xmm[reg][1] == xmmIn[reg][1], "SHA-1 stub clobbered an xmm register");
            }
            if (run.Rax != rax || run.Rcx != 0x1122334455667788ull || (run.Flags & 0x8D5) != (0x8D7 & 0x8D5)) {
                std::cerr << "SHA-1 sample=" << sample << " site=" << std::hex;
                for (const auto byte : site)
                    std::cerr << static_cast<unsigned>(byte) << ' ';
                std::cerr << "rax=" << run.Rax << " expected=" << rax << " rcx=" << run.Rcx << " flags=" << run.Flags << std::dec << '\n';
                throw std::runtime_error("SHA-1 stub changed a general register or RFLAGS");
            }
        }
    }
}

void ripRelativeExecution() {
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher();
    std::uint64_t xmmIn[16][2];
    for (unsigned reg = 0; reg < 16; ++reg) {
        xmmIn[reg][0] = 0x9e3779b97f4a7c15ull * (reg + 1);
        xmmIn[reg][1] = 0xc2b2ae3d27d4eb4full * (reg + 3);
    }
    const std::uint64_t words[2] = {0x510e527f9b05688cull, 0x1f83d9ab5be0cd19ull};
    Bytes data(0x40, 0xA5);
    std::memcpy(data.data() + 0x20, words, sizeof(words));
    const std::uint64_t rax = 0x5A5A5A5A5A5A5A5Aull;
    const auto unchanged = [&](const StubRun& run, const std::uint32_t changed, const char* message) {
        for (unsigned reg = 0; reg < 16; ++reg)
            if ((changed & (1u << reg)) == 0)
                require(run.Xmm[reg][0] == xmmIn[reg][0] && run.Xmm[reg][1] == xmmIn[reg][1], message);
        require(run.Rcx == 0x1122334455667788ull && (run.Flags & 0x8D5) == (0x8D7 & 0x8D5), message);
    };
    for (const std::uint8_t opcode : {std::uint8_t{0xCB}, std::uint8_t{0xCC}, std::uint8_t{0xCD}}) {
        Bytes site = {0x0F, 0x38, opcode, 0x15, 0x00, 0x00, 0x00, 0x00};
        write<std::int32_t>(site, 4, 4096 + 0x20 - 8);
        const auto match = matcher->Match(site.data(), site.size());
        require(match && match->Relocations.size() == 1, "SHA-256 RIP-relative stub was not produced");
        const auto run = runStubBody(*match, rax, xmmIn, data);
        require(std::array<std::uint64_t, 2>{run.Xmm[2][0], run.Xmm[2][1]} == sha256Reference(opcode, xmmIn[2], words, xmmIn[0]), "SHA-256 RIP-relative stub did not read the original operand");
        require(run.Rax == rax, "SHA-256 RIP-relative stub changed rax");
        unchanged(run, 1u << 2, "SHA-256 RIP-relative stub clobbered a register or RFLAGS");
    }
    Bytes rounds = {0x0F, 0x3A, 0xCC, 0x15, 0x00, 0x00, 0x00, 0x00, 0x02};
    write<std::int32_t>(rounds, 4, 4096 + 0x20 - 9);
    const auto roundsMatch = matcher->Match(rounds.data(), rounds.size());
    require(roundsMatch && roundsMatch->Relocations.size() == 1, "SHA1RNDS4 RIP-relative stub was not produced");
    std::uint32_t x[4];
    std::uint32_t y[4];
    std::memcpy(x, xmmIn[2], sizeof(x));
    std::memcpy(y, words, sizeof(y));
    const auto expected = sha1Reference(Codegen::DecodeSha1(rounds.data(), rounds.size()), x, y);
    const auto roundsRun = runStubBody(*roundsMatch, rax, xmmIn, data);
    require(std::memcmp(roundsRun.Xmm[2], expected.data(), 16) == 0, "SHA1RNDS4 RIP-relative stub did not read the original operand");
    unchanged(roundsRun, 1u << 2, "SHA1RNDS4 RIP-relative stub clobbered a register or RFLAGS");
    const Bytes extrq = {0x66, 0x0F, 0x79, 0xCA};
    Bytes followers = {0xF3, 0x0F, 0x6F, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x48, 0x8D, 0x05, 0x00, 0x00, 0x00, 0x00};
    write<std::int32_t>(followers, 4, 4096 + 0x20 - 12);
    write<std::int32_t>(followers, 11, 4096 + 0x30 - 19);
    const auto moved = matcher->Match(extrq.data(), extrq.size(), followers);
    require(moved && moved->Relocations.size() == 2, "EXTRQ with RIP-relative followers was not lowered with two relocations");
    const auto movedRun = runStubBody(*moved, rax, xmmIn, data);
    require(movedRun.Xmm[3][0] == words[0] && movedRun.Xmm[3][1] == words[1], "Moved RIP-relative MOVDQU did not load from the original address");
    require(movedRun.Rax == movedRun.SiteAddress + 4096 + 0x30, "Moved RIP-relative LEA did not compute the original address");
    unchanged(movedRun, (1u << 1) | (1u << 3), "Stub with moved RIP-relative instructions clobbered a register or RFLAGS");
}

void rdpruExecution() {
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher();
    const Bytes site = {0x0F, 0x01, 0xFD};
    const auto match = matcher->Match(site.data(), site.size());
    require(match && match->Lowering == Codegen::Amd64OnlyLowering::Trampoline, "RDPRU stub was not produced");
    auto body = match->StubBody;
    const auto ret = body.size();
    body.push_back(0xC3);
    const auto displacement = static_cast<std::int32_t>(ret - (match->ReturnBranchOffset + 5));
    std::memcpy(body.data() + match->ReturnBranchOffset + 1, &displacement, sizeof(displacement));
    void* code = mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    require(code != MAP_FAILED, "cannot map executable memory for the RDPRU stub");
    std::memcpy(code, body.data(), body.size());
    for (const std::uint32_t selector : {0u, 1u, 2u, 0xFFFFFFFFu}) {
        std::uint64_t raxOut = 0;
        std::uint64_t rdxOut = 0;
        std::uint64_t rcxOut = 0;
        std::uint64_t flagsOut = 0;
        std::uint64_t canaryOut = 0;
        asm volatile(
            "sub $128, %%rsp\n\t"
            "movabs $0xA5A5A5A5A5A5A5A5, %%rax\n\t"
            "lea -136(%%rsp), %%rdi\n\t"
            "mov $16, %%ecx\n\t"
            "rep stosq\n\t"
            "movl %[selector], %%ecx\n\t"
            "pushq $0x8D7\n\t"
            "popfq\n\t"
            "call *%[code]\n\t"
            "mov %%rax, %[rax]\n\t"
            "mov %%rdx, %[rdx]\n\t"
            "mov %%rcx, %[rcx]\n\t"
            "pushfq\n\t"
            "popq %[flags]\n\t"
            "xor %%r8, %%r8\n\t"
            "lea -136(%%rsp), %%rsi\n\t"
            "mov $16, %%ecx\n\t"
            "1:\n\t"
            "xor (%%rsi), %%r8\n\t"
            "add $8, %%rsi\n\t"
            "dec %%ecx\n\t"
            "jnz 1b\n\t"
            "mov %%r8, %[canary]\n\t"
            "add $128, %%rsp\n\t"
            : [rax] "=r"(raxOut), [rdx] "=r"(rdxOut), [rcx] "=r"(rcxOut), [flags] "=r"(flagsOut), [canary] "=r"(canaryOut)
            : [selector] "r"(selector), [code] "r"(code)
            : "rax", "rcx", "rdx", "rsi", "rdi", "r8", "memory", "cc");
        require(canaryOut == 0, "RDPRU stub clobbered the red zone");
        require(rcxOut == selector, "RDPRU stub changed ecx");
        require((flagsOut & 0x8D5) == (0x8D7 & 0x8D5), "RDPRU stub changed RFLAGS");
        if (selector <= 1)
            require((raxOut | rdxOut) != 0, "RDPRU MPERF/APERF selector did not yield the TSC approximation");
        else
            require(raxOut == 0 && rdxOut == 0, "RDPRU with an undefined selector did not yield zero");
    }
    munmap(code, 4096);
}

void mcommitExecution() {
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher();
    const Bytes site = {0xF3, 0x0F, 0x01, 0xFA};
    const auto match = matcher->Match(site.data(), site.size());
    require(match && match->Lowering == Codegen::Amd64OnlyLowering::InPlace, "MCOMMIT lowering was not produced");
    auto body = match->ReplacementBytes;
    body.push_back(0xC3);
    void* code = mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    require(code != MAP_FAILED, "cannot map executable memory for the MCOMMIT lowering");
    std::memcpy(code, body.data(), body.size());
    for (const std::uint64_t flagsIn : {std::uint64_t{0x8D6}, std::uint64_t{0x8D7}}) {
        std::uint64_t flagsOut = 0;
        asm volatile(
            "mov %[in], %%rax\n\t"
            "pushq %%rax\n\t"
            "popfq\n\t"
            "call *%[code]\n\t"
            "pushfq\n\t"
            "popq %[out]\n\t"
            : [out] "=r"(flagsOut)
            : [in] "r"(flagsIn), [code] "r"(code)
            : "rax", "memory", "cc");
        require((flagsOut & 1) == 1, "MCOMMIT lowering did not report committed");
        require((flagsOut & 0x8D4) == (flagsIn & 0x8D4), "MCOMMIT lowering changed flags other than CF");
    }
    munmap(code, 4096);
}

void wideStoreExecution() {
    if (!hostExecutesAvx("256-bit store stub execution, the host does not execute AVX")) return;
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const Bytes site = {0xC5, 0xFC, 0x11, 0x00};
    const auto match = matcher->Match(site.data(), site.size());
    require(match && match->Lowering == Codegen::Amd64OnlyLowering::Trampoline, "256-bit store stub was not produced");
    auto body = match->StubBody;
    body[match->ReturnBranchOffset] = 0xC3;
    void* code = mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    require(code != MAP_FAILED, "cannot map executable memory for the stub");
    std::memcpy(code, body.data(), body.size());
    alignas(32) std::uint8_t source[32];
    for (std::size_t index = 0; index < sizeof(source); ++index) source[index] = static_cast<std::uint8_t>(index + 1);
    auto* pages = static_cast<std::uint8_t*>(mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    require(pages != MAP_FAILED, "cannot map the destination pages");
    for (const std::size_t offset : {std::size_t{0}, std::size_t{1}, std::size_t{4080}}) {
        std::memset(pages, 0, 8192);
        auto* destination = pages + offset;
        asm volatile(
            "vmovups (%[source]), %%ymm0\n\t"
            "sub $128, %%rsp\n\t"
            "call *%[code]\n\t"
            "add $128, %%rsp\n\t"
            :
            : [source] "r"(source), [code] "r"(code), "a"(destination)
            : "memory", "ymm0");
        require(std::memcmp(destination, source, sizeof(source)) == 0, "256-bit store stub did not write both halves");
        require(std::all_of(pages, destination, [](const std::uint8_t value) { return value == 0; }), "256-bit store stub wrote before its operand");
        require(std::all_of(destination + sizeof(source), pages + 8192, [](const std::uint8_t value) { return value == 0; }),
                "256-bit store stub wrote past its operand");
    }
    munmap(pages, 8192);
    munmap(code, 4096);
}

void wideStoreMaterializedExecution() {
    if (!hostExecutesAvx("materialized 256-bit store stub execution, the host does not execute AVX")) return;
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const std::vector<Bytes> sites = {
        Bytes{0x67, 0xC5, 0xFC, 0x11, 0x00},
        Bytes{0x67, 0xC5, 0xFE, 0x7F, 0x00}};
    std::vector<Bytes> bodies;
    for (const auto& site : sites) {
        const auto match = matcher->Match(site.data(), site.size());
        require(match && match->Lowering == Codegen::Amd64OnlyLowering::Trampoline, "materialized 256-bit store stub was not produced");
        auto body = match->StubBody;
        body[match->ReturnBranchOffset] = 0xC3;
        bodies.push_back(std::move(body));
    }
    auto* pages = static_cast<std::uint8_t*>(mmap(reinterpret_cast<void*>(0x10000000), 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0));
    if (pages == MAP_FAILED) {
        std::cout << "skipped: materialized 256-bit store execution, 0x10000000 is unavailable\n";
        return;
    }
    void* code = mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    require(code != MAP_FAILED, "cannot map executable memory for the materialized stub");
    alignas(32) std::uint8_t source[32];
    for (std::size_t index = 0; index < sizeof(source); ++index) source[index] = static_cast<std::uint8_t>(index + 1);
    for (const auto& body : bodies) {
        std::memcpy(code, body.data(), body.size());
        for (const std::size_t offset : {std::size_t{0}, std::size_t{1}, std::size_t{4080}}) {
            std::memset(pages, 0, 8192);
            auto* destination = pages + offset;
            const std::uint64_t truncatedAddress = reinterpret_cast<std::uint64_t>(destination) + (std::uint64_t{1} << 32);
            asm volatile(
                "vmovups (%[source]), %%ymm0\n\t"
                "sub $128, %%rsp\n\t"
                "call *%[code]\n\t"
                "add $128, %%rsp\n\t"
                :
                : [source] "r"(source), [code] "r"(code), "a"(truncatedAddress)
                : "memory", "ymm0");
            require(std::memcmp(destination, source, sizeof(source)) == 0, "materialized 256-bit store stub did not write both halves at the truncated address");
            require(std::all_of(pages, destination, [](const std::uint8_t value) { return value == 0; }), "materialized 256-bit store stub wrote before its operand");
            require(std::all_of(destination + sizeof(source), pages + 8192, [](const std::uint8_t value) { return value == 0; }),
                    "materialized 256-bit store stub wrote past its operand");
        }
    }
    munmap(code, 4096);
    munmap(pages, 8192);
}

void xsaveoptExecution() {
    if (!hostExecutesAvx("XSAVEOPT replacement execution, the host does not execute AVX")) return;
    const Bytes site = {0x48, 0x0F, 0xAE, 0x37};
    const auto match = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta)->Match(site.data(), site.size());
    require(match && match->Lowering == Codegen::Amd64OnlyLowering::InPlace, "XSAVEOPT64 was not rewritten in place");
    auto body = match->ReplacementBytes;
    body.push_back(0xC3);
    void* code = mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    require(code != MAP_FAILED, "cannot map executable memory for the XSAVEOPT replacement");
    std::memcpy(code, body.data(), body.size());
    alignas(64) std::uint8_t area[1024] = {};
    alignas(32) std::uint8_t pattern[32];
    alignas(32) std::uint8_t restored[32] = {};
    for (std::size_t i = 0; i < sizeof(pattern); ++i)
        pattern[i] = static_cast<std::uint8_t>(0xA0 + i);
    asm volatile(
        "vmovdqu (%[pattern]), %%ymm3\n\t"
        "mov %[area], %%rdi\n\t"
        "mov $7, %%eax\n\t"
        "xor %%edx, %%edx\n\t"
        "sub $128, %%rsp\n\t"
        "call *%[code]\n\t"
        "add $128, %%rsp\n\t"
        "vxorps %%ymm3, %%ymm3, %%ymm3\n\t"
        "mov $7, %%eax\n\t"
        "xor %%edx, %%edx\n\t"
        "xrstor64 (%%rdi)\n\t"
        "vmovdqu %%ymm3, (%[restored])\n\t"
        "vzeroupper\n\t"
        :
        : [pattern] "r"(pattern), [area] "r"(area), [code] "r"(code), [restored] "r"(restored)
        : "rax", "rdx", "rdi", "xmm3", "memory");
    munmap(code, 4096);
    std::uint64_t components = 0;
    std::memcpy(&components, area + 512, sizeof(components));
    require((components & 6) == 6, "XSAVE did not mark the SSE and AVX state as saved");
    require(std::memcmp(area + 160 + 3 * 16, pattern, 16) == 0 && std::memcmp(area + 576 + 3 * 16, pattern + 16, 16) == 0, "XSAVE did not store YMM3 in the standard format");
    require(std::memcmp(restored, pattern, sizeof(pattern)) == 0, "XRSTOR did not restore YMM3 from the area XSAVE wrote");
}

void scalarCompareExecution() {
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const Bytes site = {0xF3, 0x0F, 0xC2, 0xC1, 0x05};
    const auto match = matcher->Match(site.data(), site.size());
    require(match && match->Lowering == Codegen::Amd64OnlyLowering::Trampoline, "scalar compare stub was not produced");
    auto body = match->StubBody;
    body[match->ReturnBranchOffset] = 0xC3;
    void* code = mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    require(code != MAP_FAILED, "cannot map executable memory for the stub");
    std::memcpy(code, body.data(), body.size());
    struct Case {
        float left;
        float right;
        std::uint32_t mask;
        const char* name;
    };
    for (const auto& item : std::vector<Case>{{309.0f, 309.0f, 0xFFFFFFFFu, "309 is not less than 309"},
                                              {309.0f, 310.0f, 0u, "309 is less than 310"}}) {
        alignas(16) float left[4] = {item.left, 1.0f, 2.0f, 3.0f};
        alignas(16) float right[4] = {item.right, 0.0f, 0.0f, 0.0f};
        alignas(16) std::uint32_t result[4] = {};
        asm volatile(
            "movaps (%[left]), %%xmm0\n\t"
            "movaps (%[right]), %%xmm1\n\t"
            "sub $128, %%rsp\n\t"
            "call *%[code]\n\t"
            "add $128, %%rsp\n\t"
            "movaps %%xmm0, (%[result])\n\t"
            :
            : [left] "r"(left), [right] "r"(right), [result] "r"(result), [code] "r"(code)
            : "memory", "xmm0", "xmm1");
        require(result[0] == item.mask, item.name);
        require(result[1] == std::bit_cast<std::uint32_t>(1.0f) && result[2] == std::bit_cast<std::uint32_t>(2.0f)
                    && result[3] == std::bit_cast<std::uint32_t>(3.0f),
                "scalar compare stub changed the upper lanes of its destination");
    }
    munmap(code, 4096);
}

void scalarResultExecution() {
    const Bytes text = {0xC5, 0xF2, 0x51, 0xC1, 0xC5, 0xFA, 0x11, 0x07, 0xC5, 0xF8, 0x28, 0x47, 0x10, 0xC5, 0xEA, 0x59, 0xC0, 0xC3};
    if (!hostExecutesAvx("scalar result execution, the host does not execute AVX")) return;
    Bytes file(0x300, 0xCC);
    std::copy(text.begin(), text.end(), file.begin() + 0x200);
    const auto result = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta)->Convert(file, {segmentHeader(text.size())});
    Bytes image(result.Bytes.begin() + 0x200, result.Bytes.end());
    for (const auto& site : result.Trampolines) {
        const auto at = static_cast<std::size_t>(site.Offset - 0x200);
        const auto stub = image.size();
        image.insert(image.end(), site.Body.begin(), site.Body.end());
        image[at] = 0xE9;
        write(image, at + 1, static_cast<std::int32_t>(stub - at - 5));
        write(image, stub + site.ReturnBranchOffset + 1, static_cast<std::int32_t>(at + site.Length - stub - site.ReturnBranchOffset - 5));
    }
    void* code = mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    require(code != MAP_FAILED, "cannot map executable memory for the stub");
    std::memcpy(code, image.data(), image.size());
    alignas(16) float memory[8] = {0.0f, 0.0f, 0.0f, 0.0f, 100.0f, 1.0f, 2.0f, 3.0f};
    const float squared = 9.0f;
    const float scale = 4.0f;
    float product = 0.0f;
    asm volatile(
        "movss %[squared], %%xmm1\n\t"
        "movss %[scale], %%xmm2\n\t"
        "sub $128, %%rsp\n\t"
        "call *%[code]\n\t"
        "add $128, %%rsp\n\t"
        "movss %%xmm0, %[product]\n\t"
        : [product] "=m"(product)
        : [squared] "m"(squared), [scale] "m"(scale), [code] "r"(code), "D"(memory)
        : "memory", "cc", "xmm0", "xmm1", "xmm2");
    munmap(code, 4096);
    require(product == 400.0f, "A scalar read after a full load saw the square root that the load replaced");
}

void rdpidExecution() {
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const Bytes site = {0xF3, 0x0F, 0xC7, 0xF8};
    const auto match = matcher->Match(site.data(), site.size());
    require(match && match->Lowering == Codegen::Amd64OnlyLowering::Trampoline, "RDPID stub was not produced");
    auto body = match->StubBody;
    body[match->ReturnBranchOffset] = 0xC3;
    void* code = mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    require(code != MAP_FAILED, "cannot map executable memory for the stub");
    std::memcpy(code, body.data(), body.size());
    std::uint64_t processor = ~std::uint64_t{0};
    std::uint8_t carry = 0;
    asm volatile(
        "sub $128, %%rsp\n\t"
        "stc\n\t"
        "call *%[code]\n\t"
        "setc %[carry]\n\t"
        "add $128, %%rsp\n\t"
        : "=&a"(processor), [carry] "=&q"(carry)
        : [code] "r"(code)
        : "memory", "cc");
    munmap(code, 4096);
    require(processor == 0, "RDPID stub left a value other than processor 0 in RAX");
    require(carry == 1, "RDPID stub changed the flags");
}

void rdseedExecution() {
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const Bytes site = {0x0F, 0xC7, 0xF8};
    const auto match = matcher->Match(site.data(), site.size());
    require(match && match->Lowering == Codegen::Amd64OnlyLowering::InPlace, "RDSEED replacement was not produced");
    require(match->ReplacementBytes.size() == site.size(), "RDSEED replacement changed the instruction length");
    if (!hostExecutes(match->ReplacementBytes, "RDSEED replacement execution, the host does not execute RDRAND")) return;
    auto body = match->ReplacementBytes;
    body.push_back(0xC3);
    void* code = mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    require(code != MAP_FAILED, "cannot map executable memory for the replacement");
    std::memcpy(code, body.data(), body.size());
    bool produced = false;
    for (unsigned attempt = 0; attempt < 16 && !produced; ++attempt) {
        std::uint64_t value = 0;
        std::uint8_t carry = 0;
        asm volatile(
            "sub $128, %%rsp\n\t"
            "call *%[code]\n\t"
            "setc %[carry]\n\t"
            "add $128, %%rsp\n\t"
            : "=&a"(value), [carry] "=&q"(carry)
            : [code] "r"(code)
            : "memory", "cc");
        produced = carry == 1;
    }
    munmap(code, 4096);
    require(produced, "RDSEED replacement never reported a random value");
}

void clwbExecution() {
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const Bytes site = {0x66, 0x0F, 0xAE, 0x30};
    const auto match = matcher->Match(site.data(), site.size());
    require(match && match->Lowering == Codegen::Amd64OnlyLowering::InPlace, "CLWB replacement was not produced");
    require(match->ReplacementBytes.size() == site.size(), "CLWB replacement changed the instruction length");
    auto body = match->ReplacementBytes;
    body.push_back(0xC3);
    void* code = mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    require(code != MAP_FAILED, "cannot map executable memory for the replacement");
    std::memcpy(code, body.data(), body.size());
    std::uint8_t line[64] = {};
    std::uint64_t address = reinterpret_cast<std::uint64_t>(line);
    std::uint64_t kept = 0x5A5A5A5A5A5A5A5Aull;
    std::uint8_t carry = 0;
    asm volatile(
        "sub $128, %%rsp\n\t"
        "stc\n\t"
        "call *%[code]\n\t"
        "setc %[carry]\n\t"
        "add $128, %%rsp\n\t"
        : "+a"(address), "+b"(kept), [carry] "=&q"(carry)
        : [code] "r"(code)
        : "memory", "cc");
    munmap(code, 4096);
    require(address == reinterpret_cast<std::uint64_t>(line), "CLWB replacement changed its address register");
    require(kept == 0x5A5A5A5A5A5A5A5Aull, "CLWB replacement changed an unrelated register");
    require(carry == 1, "CLWB replacement changed the flags");
}
#else
void registerFormExecution() {}
void sha1Execution() {}
void sha256Execution() {}
void clzeroExecution() {}
void immediateFormExecution() {}
void ripRelativeExecution() {}
void rdpruExecution() {}
void mcommitExecution() {}
void xsaveoptExecution() {}
#endif

#if defined(__x86_64__) && (defined(__linux__) || defined(__APPLE__))
void rdtscpExecution() {
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const Bytes site = {0x0F, 0x01, 0xF9};
    const auto match = matcher->Match(site.data(), site.size());
    require(match && match->Lowering == Codegen::Amd64OnlyLowering::Trampoline, "RDTSCP stub was not produced");
    auto body = match->StubBody;
    body[match->ReturnBranchOffset] = 0xC3;
    void* code = mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    require(code != MAP_FAILED, "cannot map executable memory for the stub");
    std::memcpy(code, body.data(), body.size());
    std::uint64_t low = 0;
    std::uint64_t high = 0;
    std::uint64_t processor = 0;
    std::uint8_t carry = 0;
    asm volatile(
        "mov $-1, %%rcx\n\t"
        "sub $128, %%rsp\n\t"
        "stc\n\t"
        "call *%[code]\n\t"
        "setc %[carry]\n\t"
        "add $128, %%rsp\n\t"
        : "=&a"(low), "=&d"(high), "=&c"(processor), [carry] "=&q"(carry)
        : [code] "r"(code)
        : "memory", "cc");
    munmap(code, 4096);
    require(((high << 32) | low) != 0, "RDTSCP stub did not read the time stamp counter");
    require(processor == 0, "RDTSCP stub left a value other than processor 0 in RCX");
    require(carry == 1, "RDTSCP stub changed the flags");
}
#else
void rdtscpExecution() {}
void wideStoreExecution() {}
void wideStoreMaterializedExecution() {}
void scalarCompareExecution() {}
void scalarResultExecution() {}
void rdpidExecution() {}
void rdseedExecution() {}
void clwbExecution() {}
#endif

void scannerZeroTail() {
    const auto scanner = Codegen::MakeInstructionScanner();
    const Bytes code{0xC3, 0x00, 0x00, 0x00};
    require(scanner->ScanCodeSection(code, 0, code.size()).size() == 2, "Odd zero padding at segment tail must end the scan");
    const Bytes truncated{0xC3, 0x0F};
    requireFailure([&] { (void)scanner->ScanCodeSection(truncated, 0, truncated.size()); }, "Truncated non-zero tail must still fail");
}

void scannerUnwindRanges() {
    const Bytes slot{0x48, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x2E, 0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC3};
    const auto gap = Codegen::MakeInstructionScanner({}, {{16, 17}})->ScanCodeSection(slot, 0x1000, slot.size());
    require(gap.size() == 2 && gap[0].Offset == 0x1001 && gap[0].Length == 15 && gap[1].Offset == 0x1010 && gap[1].Length == 1, "An undecodable byte outside every unwind range must resume the scan at the next byte");
    requireFailure([&] { (void)Codegen::MakeInstructionScanner({}, {{0, 17}})->ScanCodeSection(slot, 0, slot.size()); }, "An undecodable byte inside an unwind range must still fail");
    requireFailure([&] { (void)Codegen::MakeInstructionScanner()->ScanCodeSection(slot, 0, slot.size()); }, "An undecodable byte without unwind ranges must still fail");
    const Bytes crossing{0xB8, 0x0F, 0x05, 0xC3, 0x90};
    const auto cut = Codegen::MakeInstructionScanner({}, {{3, 4}, {1, 3}})->ScanCodeSection(crossing, 0, crossing.size());
    require(cut.size() == 3 && cut[0].Offset == 1 && cut[0].Length == 2 && cut[1].Offset == 3 && cut[2].Offset == 4, "A gap instruction that crosses into an unwind range must end at the range");
    require(Codegen::MakeInstructionScanner()->ScanCodeSection(crossing, 0, crossing.size()).front().Length == 5, "Without unwind ranges the crossing instruction must decode whole");
}

void converterUnwindRanges() {
    const Bytes text{
        0xC3,
        0x48, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x2E, 0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00,
        0xF3, 0x0F, 0x2B, 0x07, 0xC3
    };
    Bytes file(0x200, 0);
    file.insert(file.end(), text.begin(), text.end());
    const auto header = segmentHeader(text.size());
    const auto converter = Codegen::MakeAmd64OnlyConverter();
    const auto result = converter->Convert(file, {header}, {}, {{0x1000, 0x1001}, {0x1011, 0x1016}});
    require(result.ReplacedCount == 1 && result.Reports.size() == 1 && result.Reports[0].InstructionName == "MOVNTSS" && result.Reports[0].Offset == 0x211, "Converter must skip undecodable inter-function gap bytes and lower instructions inside unwind ranges");
    require(result.Bytes[0x213] == 0x11, "Converter did not lower MOVNTSS after an undecodable gap");
    requireFailure([&] { (void)converter->Convert(file, {header}, {}, {{0x1000, 0x1016}}); }, "Converter must still fail on undecodable bytes inside an unwind range");
    requireFailure([&] { (void)converter->Convert(file, {header}); }, "Converter must still fail on undecodable bytes when no unwind ranges are given");
}

void converterLongPaddingWindowBoundary() {
    const auto rosetta = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta);
    const auto build = [](const Bytes& lead) {
        Bytes text = lead;
        text.insert(text.end(), 640, 0x90);
        const Bytes tail = {0xC5, 0xFC, 0x11, 0x07, 0xEB, 0xFE};
        text.insert(text.end(), tail.begin(), tail.end());
        Bytes file(0x300 + text.size(), 0xCC);
        std::copy(text.begin(), text.end(), file.begin() + 0x200);
        return std::pair{std::move(file), text.size()};
    };
    const auto [nonEntryFile, nonEntrySize] = build({0x31, 0xC0});
    const auto nonEntry = rosetta->Convert(nonEntryFile, {segmentHeader(nonEntrySize)});
    require(nonEntry.Trampolines.size() == 1 && nonEntry.Trampolines[0].Offset == 0x200 + 2 + 639 && nonEntry.Trampolines[0].Length == 5,
        "A short wide store after a non-blocking instruction and >512 bytes of NOP padding did not relocate backward");

    const auto [entryFile, entrySize] = build({0xC3});
    requireFailure([&] { (void)rosetta->Convert(entryFile, {segmentHeader(entrySize)}); },
        "A short wide store after RET and >512 bytes of NOP padding must treat the store as a potential entry");

    const auto [rewrittenMonitorxFile, rewrittenMonitorxSize] = build({0xC3, 0x0F, 0x01, 0xFA});
    requireFailure([&] { (void)rosetta->Convert(rewrittenMonitorxFile, {segmentHeader(rewrittenMonitorxSize)}); },
        "A short wide store after RET, MONITORX rewritten to NOP, and >512 bytes of NOP padding must treat the store as a potential entry");

    const auto [multiNopEntryFile, multiNopEntrySize] = build({0xC3, 0x2E, 0x2E, 0x2E, 0x2E, 0x2E, 0x0F, 0x01, 0xFA});
    requireFailure([&] { (void)rosetta->Convert(multiNopEntryFile, {segmentHeader(multiNopEntrySize)}); },
        "A short wide store after RET, 8-byte MONITORX rewritten to multi-NOP padding, and >512 bytes of NOP padding must treat the store as a potential entry");

    const auto [multiNopNonEntryFile, multiNopNonEntrySize] = build({0x31, 0xC0, 0x2E, 0x2E, 0x2E, 0x2E, 0x2E, 0x0F, 0x01, 0xFA});
    const auto multiNopNonEntry = rosetta->Convert(multiNopNonEntryFile, {segmentHeader(multiNopNonEntrySize)});
    require(multiNopNonEntry.Trampolines.size() == 1 && multiNopNonEntry.Trampolines[0].Offset == 0x200 + 10 + 639 && multiNopNonEntry.Trampolines[0].Length == 5,
        "A short wide store after XOR, 8-byte MONITORX rewritten to multi-NOP padding, and >512 bytes of NOP padding did not relocate backward");

    const auto buildRaw = [](const Bytes& text) {
        Bytes file(0x300 + text.size(), 0xCC);
        std::copy(text.begin(), text.end(), file.begin() + 0x200);
        return std::pair{std::move(file), text.size()};
    };
    const auto [contiguousFile, contiguousSize] = buildRaw({0x31, 0xC0, 0x90, 0xC5, 0xFC, 0x11, 0x07, 0xEB, 0xFE});
    const auto contiguous = rosetta->Convert(contiguousFile, {segmentHeader(contiguousSize)});
    require(contiguous.Trampolines.size() == 1 && contiguous.Trampolines[0].Offset == 0x202 && contiguous.Trampolines[0].Length == 5,
        "A short wide store after contiguous XOR and NOP did not relocate backward");

    const auto [dataGapFile, dataGapSize] = buildRaw({0x31, 0xC0, 0x00, 0x90, 0xC5, 0xFC, 0x11, 0x07, 0xEB, 0xFE});
    requireFailure([&] { (void)rosetta->Convert(dataGapFile, {segmentHeader(dataGapSize)}, {{0x1002, 0x1003}}); },
        "A short wide store after XOR, a marked data gap, and NOP must treat the store as a potential entry");

    const auto [liveDataGapFile, liveDataGapSize] = buildRaw({0x0F, 0x01, 0xFA, 0x31, 0xC0, 0x00, 0x90, 0xC5, 0xFC, 0x11, 0x07, 0xEB, 0xFE});
    requireFailure([&] { (void)rosetta->Convert(liveDataGapFile, {segmentHeader(liveDataGapSize)}, {{0x1005, 0x1006}}); },
        "A short wide store after MONITORX, XOR, a marked data gap, and NOP must stop the live predecessor walk at the data gap");

    const auto [unwindGapFile, unwindGapSize] = build({0x0F, 0x01, 0xFA, 0x31, 0xC0, 0xB8});
    requireFailure([&] { (void)rosetta->Convert(unwindGapFile, {segmentHeader(unwindGapSize)}, {}, {{0x1000, 0x1005}, {0x1006, 0x1000 + unwindGapSize}}); },
        "A short wide store after MONITORX, XOR, a gap instruction cut by an unwind range boundary, and >512 NOPs must stop the live predecessor walk at the gap");

    const auto [unwindDecodeGapFile, unwindDecodeGapSize] = build({
        0x0F, 0x01, 0xFA, 0x31, 0xC0,
        0x48, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x2E, 0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00
    });
    requireFailure([&] { (void)rosetta->Convert(unwindDecodeGapFile, {segmentHeader(unwindDecodeGapSize)}, {}, {{0x1000, 0x1005}, {0x1015, 0x1000 + unwindDecodeGapSize}}); },
        "A short wide store after MONITORX, XOR, an undecodable inter-function gap outside unwind ranges, and >512 NOPs must stop the live predecessor walk at the gap");

    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const Bytes rexBeforeVex2 = {0x48, 0xC5, 0xFC, 0x11, 0x07};
    const Bytes rexBeforeVex3 = {0x48, 0xC4, 0xE2, 0x70, 0xF2, 0xC1};
    require(!matcher->Match(rexBeforeVex2.data(), rexBeforeVex2.size()).has_value(), "REX before 2-byte VEX must not match");
    require(!matcher->Match(rexBeforeVex3.data(), rexBeforeVex3.size()).has_value(), "REX before 3-byte VEX must not match");
}

void converterShortNonWindowTrampoline() {
    const auto build = [](const Bytes& text) {
        Bytes file(0x300 + text.size(), 0xCC);
        std::copy(text.begin(), text.end(), file.begin() + 0x200);
        return std::pair{std::move(file), text.size()};
    };
    const auto intel = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Intel);
    const auto [rdpruFile, rdpruSize] = build({0x0F, 0x01, 0xFD, 0x90, 0x90, 0xC3});
    const auto rdpru = intel->Convert(rdpruFile, {segmentHeader(rdpruSize)});
    const Bytes expectedRdpru = {0x0F, 0x01, 0xFD, 0x90, 0x90};
    require(rdpru.Trampolines.size() == 1 && rdpru.Trampolines[0].Offset == 0x200 && rdpru.Trampolines[0].Length == 5 && rdpru.Trampolines[0].OriginalBytes == expectedRdpru,
        "Standalone 3-byte RDPRU short trampoline without a RelocatableWindow site was not lowered");
    require(rdpru.Reports.size() == 1 && rdpru.Reports[0].InstructionName == "RDPRU" && rdpru.Reports[0].Lowering == Codegen::Amd64OnlyLowering::Trampoline,
        "Standalone RDPRU report was recorded incorrectly");

    const auto [extrqFile, extrqSize] = build({0x66, 0x0F, 0x79, 0xCA, 0x90, 0xC3});
    const auto extrq = intel->Convert(extrqFile, {segmentHeader(extrqSize)});
    const Bytes expectedExtrq = {0x66, 0x0F, 0x79, 0xCA, 0x90};
    require(extrq.Trampolines.size() == 1 && extrq.Trampolines[0].Offset == 0x200 && extrq.Trampolines[0].Length == 5 && extrq.Trampolines[0].OriginalBytes == expectedExtrq,
        "Standalone 4-byte EXTRQ short trampoline without a RelocatableWindow site was not lowered");

    const auto flushOnly = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::FlushOnly);
    const auto [flushFile, flushSize] = build({0x06, 0x0F, 0xAE, 0x38, 0xC3});
    const auto flushed = flushOnly->Convert(flushFile, {segmentHeader(flushSize)});
    require(flushed.ReplacedCount == 1 && flushed.Reports.size() == 1 && flushed.Reports[0].InstructionName == "CLFLUSH",
        "FlushOnly tolerant scan did not skip undecodable bytes before CLFLUSH");
}

constexpr std::array<std::uint8_t, 8> kWideStoreScaffoldHead{0x48, 0x8D, 0x64, 0x24, 0x80, 0x9C, 0x50, 0x51};
constexpr std::array<std::uint8_t, 11> kWideStoreScaffoldTail{0x59, 0x58, 0x9D, 0x48, 0x8D, 0xA4, 0x24, 0x80, 0x00, 0x00, 0x00};

Bytes wideStoreSlice(const Bytes& bytes, const std::size_t begin, const std::size_t end) {
    return Bytes(bytes.begin() + static_cast<std::ptrdiff_t>(begin), bytes.begin() + static_cast<std::ptrdiff_t>(end));
}

Bytes wideStoreExtractHeader(const std::uint8_t source) {
    return {0xC4, static_cast<std::uint8_t>((source & 8) != 0 ? 0x63 : 0xE3), 0x7D};
}

Bytes wideStoreLowHalf(const std::uint8_t source) {
    auto bytes = wideStoreExtractHeader(source);
    bytes.insert(bytes.end(), {0x19, 0x00, 0x00});
    return bytes;
}

Bytes wideStoreHighHalf(const std::uint8_t source) {
    auto bytes = wideStoreExtractHeader(source);
    bytes.insert(bytes.end(), {0x19, 0x40, 0x10, 0x01});
    return bytes;
}

Codegen::Amd64OnlyMatch wideStoreLoweredStub(const Bytes& site) {
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const auto match = matcher->Match(site.data(), site.size());
    require(match && match->Lowering == Codegen::Amd64OnlyLowering::Trampoline && match->InstructionName == "256-bit store" && !match->Optional,
        "A 32-bit addressed wide store did not lower through a required stub");
    require(match->Relocations.empty(), "A materialized wide store stub carries a relocation");
    return *match;
}

Bytes wideStoreStubBody(const Bytes& site) {
    const auto match = wideStoreLoweredStub(site);
    const auto body = wideStoreSlice(match.StubBody, 0, match.ReturnBranchOffset);
    require(body.size() > kWideStoreScaffoldHead.size() + kWideStoreScaffoldTail.size(), "The wide-store stub is shorter than its scaffold");
    require(std::equal(kWideStoreScaffoldHead.begin(), kWideStoreScaffoldHead.end(), body.begin()), "The wide-store stub does not open with the shared spill scaffold");
    require(std::equal(kWideStoreScaffoldTail.begin(), kWideStoreScaffoldTail.end(), body.end() - static_cast<std::ptrdiff_t>(kWideStoreScaffoldTail.size())),
        "The wide-store stub does not restore its spill slots and its stack");
    return body;
}

void wideStoreMaterializedBodies() {
    struct Case {
        Bytes Site;
        Bytes Address;
        Bytes StorePrefix;
        std::uint8_t Source;
        const char* Name;
    };
    const std::vector<Case> cases = {
        {{0x67, 0xC5, 0xFC, 0x11, 0x47, 0x68}, {0x67, 0x48, 0x8D, 0x47, 0x68}, {}, 0, "vmovups 0x68(%edi)"},
        {{0x67, 0xC5, 0xFD, 0x11, 0x01}, {0x67, 0x48, 0x8D, 0x01}, {}, 0, "vmovupd (%ecx)"},
        {{0x67, 0xC5, 0xFE, 0x7F, 0x04, 0x0D, 0x00, 0x00, 0x00, 0x00}, {0x67, 0x48, 0x8D, 0x04, 0x0D, 0x00, 0x00, 0x00, 0x00}, {}, 0, "vmovdqu (%ecx)"},
        {{0x67, 0xC5, 0xFC, 0x11, 0x44, 0x8A, 0xF8}, {0x67, 0x48, 0x8D, 0x44, 0x8A, 0xF8}, {}, 0, "vmovups -8(%edx,%ecx,4)"},
        {{0x67, 0xC5, 0xFC, 0x11, 0x87, 0xF8, 0xFF, 0xFF, 0x7F}, {0x67, 0x48, 0x8D, 0x87, 0xF8, 0xFF, 0xFF, 0x7F}, {}, 0, "vmovups 0x7ffffff8(%edi)"},
        {{0x67, 0xC5, 0xFC, 0x11, 0x84, 0x24, 0x00, 0x01, 0x00, 0x00}, {0x67, 0x48, 0x8D, 0x84, 0x24, 0x98, 0x01, 0x00, 0x00}, {}, 0, "vmovups 0x100(%esp)"},
        {{0x67, 0xC5, 0xFC, 0x11, 0x84, 0x24, 0xFF, 0xFF, 0xFF, 0x7F}, {0x67, 0x48, 0x8D, 0x84, 0x24, 0x97, 0x00, 0x00, 0x80}, {}, 0, "vmovups 0x7fffffff(%esp)"},
        {{0x64, 0x67, 0xC5, 0xFC, 0x11, 0x07}, {0x64, 0x67, 0x48, 0x8D, 0x07}, {0x64}, 0, "vmovups %fs:(%edi)"},
        {{0x67, 0xC4, 0x01, 0x7C, 0x11, 0x84, 0x91, 0x10, 0x00, 0x00, 0x00}, {0x67, 0x4B, 0x8D, 0x84, 0x91, 0x10, 0x00, 0x00, 0x00}, {}, 8, "vmovups 0x10(%r9,%r10,4)"},
        {{0x67, 0xC5, 0xFC, 0x11, 0x00}, {0x67, 0x48, 0x8D, 0x00}, {}, 0, "vmovups (%eax)"}};
    for (const auto& item : cases) {
        const auto body = wideStoreStubBody(item.Site);
        auto low = item.StorePrefix;
        const auto lowHalfBytes = wideStoreLowHalf(item.Source);
        low.insert(low.end(), lowHalfBytes.begin(), lowHalfBytes.end());
        auto high = item.StorePrefix;
        const auto highHalfBytes = wideStoreHighHalf(item.Source);
        high.insert(high.end(), highHalfBytes.begin(), highHalfBytes.end());
        Bytes expected(kWideStoreScaffoldHead.begin(), kWideStoreScaffoldHead.end());
        expected.insert(expected.end(), item.Address.begin(), item.Address.end());
        expected.insert(expected.end(), low.begin(), low.end());
        expected.insert(expected.end(), high.begin(), high.end());
        expected.insert(expected.end(), kWideStoreScaffoldTail.begin(), kWideStoreScaffoldTail.end());
        require(body == expected, (std::string("A 32-bit addressed wide store did not materialize its effective address once: ") + item.Name).c_str());
        const auto addressEnd = kWideStoreScaffoldHead.size() + item.Address.size() + item.StorePrefix.size();
        require(body[addressEnd] == 0xC4 && body[addressEnd + 4] == 0x00 && body[addressEnd + 5] == 0x00,
            "The lower half is not a 64-bit addressed store from the materialized register");
        const auto highStart = addressEnd + item.StorePrefix.size() + lowHalfBytes.size();
        require(body[highStart] == 0xC4 && body[highStart + 4] == 0x40 && body[highStart + 5] == 0x10 && body[highStart + 6] == 0x01,
            "The upper half is not a 64-bit addressed store 16 bytes above the materialized register");
    }
    const Bytes nearBoundary = {0x67, 0xC5, 0xFC, 0x11, 0x87, 0xF8, 0xFF, 0xFF, 0x7F};
    const auto nearBody = wideStoreStubBody(nearBoundary);
    const auto upper = wideStoreHighHalf(0);
    require(std::search(nearBody.begin(), nearBody.end(), upper.begin(), upper.end()) != nearBody.end(),
        "The upper half of a store whose displacement ends at 4 GiB is not addressed from the materialized register");
    const Bytes upperDisplacement = {0x87, 0x08, 0x00, 0x00, 0x80};
    require(std::search(nearBody.begin(), nearBody.end(), upperDisplacement.begin(), upperDisplacement.end()) == nearBody.end(),
        "The upper half of a store whose displacement ends at 4 GiB adds 16 to its displacement");
}

void wideStoreSpillFrame() {
    const auto rejects = [](const std::int32_t displacement) {
        Bytes site{0x67, 0xC5, 0xFC, 0x11, 0x84, 0x24};
        for (unsigned shift = 0; shift < 32; shift += 8)
            site.push_back(static_cast<std::uint8_t>(static_cast<std::uint32_t>(displacement) >> shift));
        try {
            (void)wideStoreStubBody(site);
        } catch (const Codegen::CodegenException&) {
            return true;
        }
        return false;
    };
    for (const auto displacement : {-160, -153, -152, -129})
        require(rejects(displacement), "A 32-bit stack operand inside the wide-store spill frame was accepted");
    for (const auto displacement : {-184, -185, -128, -120, -96, 0, 256})
        require(!rejects(displacement), "A 32-bit stack operand outside the wide-store spill frame was rejected");
    const Bytes indexed = {0x67, 0xC5, 0xFC, 0x11, 0x04, 0x0C};
    require(!wideStoreStubBody(indexed).empty(), "A 32-bit stack operand with an index was rejected");
}

#if LOWERING_EXECUTION_AVAILABLE

constexpr std::uintptr_t kWideStoreBoundaryBase = 0xFFFF0000;
constexpr std::size_t kWideStoreBoundaryBytes = 0x20000;
constexpr std::uint64_t kWideStoreFlagMask = 0x8D5;

alignas(32) std::array<std::uint8_t, 32> wideStoreBoundarySource{};

struct WideStoreRegisters {
    std::uint64_t Rax = 0;
    std::uint64_t Rcx = 0;
    std::uint64_t Rdx = 0;
    std::uint64_t Rsi = 0;
    std::uint64_t Rdi = 0;
    std::uint64_t Flags = 0;
};

WideStoreRegisters wideStoreObserved{};

std::uint8_t* wideStoreBoundaryPages() {
#if defined(_WIN32)
    auto* const pages = static_cast<std::uint8_t*>(VirtualAlloc(reinterpret_cast<void*>(kWideStoreBoundaryBase), kWideStoreBoundaryBytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    return pages;
#else
#if defined(MAP_FIXED_NOREPLACE)
    constexpr int flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE;
#else
    constexpr int flags = MAP_PRIVATE | MAP_ANONYMOUS;
#endif
    void* const pages = mmap(reinterpret_cast<void*>(kWideStoreBoundaryBase), kWideStoreBoundaryBytes, PROT_READ | PROT_WRITE, flags, -1, 0);
    if (pages == MAP_FAILED)
        return nullptr;
    if (reinterpret_cast<std::uintptr_t>(pages) != kWideStoreBoundaryBase) {
        munmap(pages, kWideStoreBoundaryBytes);
        return nullptr;
    }
    return static_cast<std::uint8_t*>(pages);
#endif
}

void wideStoreRun(const std::uint8_t* code, const WideStoreRegisters& input) {
    asm volatile(
        "vmovdqu %[source], %%ymm0\n\t"
        "mov %[inRax], %%rax\n\t"
        "mov %[inRcx], %%rcx\n\t"
        "mov %[inRdx], %%rdx\n\t"
        "mov %[inRsi], %%rsi\n\t"
        "mov %[inRdi], %%rdi\n\t"
        "sub $128, %%rsp\n\t"
        "push %[inFlags]\n\t"
        "popfq\n\t"
        "call *%[code]\n\t"
        "pushfq\n\t"
        "pop %[outFlags]\n\t"
        "mov %%rax, %[outRax]\n\t"
        "mov %%rcx, %[outRcx]\n\t"
        "mov %%rdx, %[outRdx]\n\t"
        "mov %%rsi, %[outRsi]\n\t"
        "mov %%rdi, %[outRdi]\n\t"
        "add $128, %%rsp\n\t"
        "vzeroupper\n\t"
        : [outRax] "=m" (wideStoreObserved.Rax), [outRcx] "=m" (wideStoreObserved.Rcx), [outRdx] "=m" (wideStoreObserved.Rdx),
          [outRsi] "=m" (wideStoreObserved.Rsi), [outRdi] "=m" (wideStoreObserved.Rdi), [outFlags] "=m" (wideStoreObserved.Flags)
        : [source] "m" (wideStoreBoundarySource), [inRax] "r" (input.Rax), [inRcx] "r" (input.Rcx), [inRdx] "r" (input.Rdx),
          [inRsi] "r" (input.Rsi), [inRdi] "r" (input.Rdi), [inFlags] "r" (input.Flags), [code] "r" (code)
        : "rax", "rcx", "rdx", "rsi", "rdi", "cc", "memory", "xmm0");
}

void wideStoreBoundaryExecution() {
    if (!LoweringExecution::HostExecutes(Bytes{0xC5, 0xFC, 0x11, 0x07})) {
        std::cout << "skipped: wide store execution, the host does not execute a 32-byte store\n";
        return;
    }
    auto* const region = wideStoreBoundaryPages();
    if (region == nullptr) {
        std::cout << "skipped: wide store execution, the 4 GiB boundary page is not available\n";
        return;
    }
    for (std::size_t index = 0; index < wideStoreBoundarySource.size(); ++index)
        wideStoreBoundarySource[index] = static_cast<std::uint8_t>(0x80 + index * 3);
    struct Scenario {
        Bytes Site;
        WideStoreRegisters Input;
        std::uint64_t Address;
        const char* Name;
    };
    const std::vector<Scenario> scenarios = {
        {{0x67, 0xC5, 0xFC, 0x11, 0x07}, {0x11, 0x22, 0x33, 0x44, 0xFFFFFFF8, kWideStoreFlagMask}, 0xFFFFFFF8, "vmovups (%edi)"},
        {{0x67, 0xC5, 0xFC, 0x11, 0x07}, {0x11, 0x22, 0x33, 0x44, 0xFFFFFFFFFFFFFFF8, 0x002}, 0xFFFFFFF8, "vmovups (%edi) beyond 4 GiB"},
        {{0x67, 0xC5, 0xFC, 0x11, 0x07}, {0x11, 0x22, 0x33, 0x44, 0xFFFFFFF0, kWideStoreFlagMask}, 0xFFFFFFF0, "vmovups (%edi) at the boundary"},
        {{0x67, 0xC5, 0xFC, 0x11, 0x07}, {0x11, 0x22, 0x33, 0x44, 0xFFFFFFE8, kWideStoreFlagMask}, 0xFFFFFFE8, "vmovups (%edi) below the boundary"},
        {{0x67, 0xC5, 0xFD, 0x11, 0x87, 0xF8, 0xFF, 0xFF, 0x7F}, {0x11, 0x22, 0x33, 0x44, 0x80000000, kWideStoreFlagMask}, 0xFFFFFFF8, "vmovupd 0x7ffffff8(%edi)"},
        {{0x67, 0xC5, 0xFE, 0x7F, 0x04, 0x0D, 0x00, 0x00, 0x00, 0x00}, {0x11, 0xFFFFFFF8, 0x33, 0x44, 0x55, 0x002}, 0xFFFFFFF8, "vmovdqu (%ecx)"},
        {{0x67, 0xC5, 0xFC, 0x11, 0x44, 0x8A, 0xF8}, {0x11, 0x40, 0xFFFFFF00, 0x44, 0x55, kWideStoreFlagMask}, 0xFFFFFFF8, "vmovups -8(%edx,%ecx,4)"},
        {{0x67, 0xC5, 0xFC, 0x11, 0x00}, {0xFFFFFFF8, 0x22, 0x33, 0x44, 0x55, kWideStoreFlagMask}, 0xFFFFFFF8, "vmovups (%eax)"},
        {{0x67, 0xC5, 0xFC, 0x11, 0x04, 0x05, 0x00, 0x00, 0x00, 0x00}, {0xFFFFFFF0, 0x22, 0x33, 0x44, 0x55, 0x002}, 0xFFFFFFF0, "vmovups (,%eax)"}};
    auto* const code = LoweringExecution::AllocatePages(4096);
    require(code != nullptr, "Cannot allocate the wide store execution page");
    std::vector<std::pair<const std::uint8_t*, const Scenario*>> placements;
    std::size_t offset = 0;
    for (const auto& scenario : scenarios) {
        auto match = wideStoreLoweredStub(scenario.Site);
        match.StubBody.at(match.ReturnBranchOffset) = 0xC3;
        const auto length = match.ReturnBranchOffset + 1;
        require(offset + length <= 4096, "The wide store stubs exceed their code page");
        std::memcpy(code + offset, match.StubBody.data(), length);
        placements.emplace_back(code + offset, &scenario);
        offset = (offset + length + 31) & ~std::size_t{31};
    }
    require(LoweringExecution::ProtectPages(code, 4096, true, false), "Cannot make the wide store stubs executable");
    std::uint64_t runs = 0;
    for (const auto& [entry, scenario] : placements) {
        std::memset(region, 0x5A, kWideStoreBoundaryBytes);
        wideStoreRun(entry, scenario->Input);
        ++runs;
        require(wideStoreObserved.Rax == scenario->Input.Rax && wideStoreObserved.Rcx == scenario->Input.Rcx && wideStoreObserved.Rdx == scenario->Input.Rdx &&
            wideStoreObserved.Rsi == scenario->Input.Rsi && wideStoreObserved.Rdi == scenario->Input.Rdi,
            (std::string("A wide store stub changed a general register: ") + scenario->Name).c_str());
        require((wideStoreObserved.Flags & kWideStoreFlagMask) == (scenario->Input.Flags & kWideStoreFlagMask),
            (std::string("A wide store stub changed the arithmetic flags: ") + scenario->Name).c_str());
        const auto at = scenario->Address - kWideStoreBoundaryBase;
        for (std::size_t index = 0; index < 16; ++index) {
            require(region[at + index] == wideStoreBoundarySource[index], (std::string("A wide store stub lost the lower half: ") + scenario->Name).c_str());
            require(region[at + 16 + index] == wideStoreBoundarySource[16 + index], (std::string("A wide store stub lost the upper half above 4 GiB: ") + scenario->Name).c_str());
            require(region[at - 16 + index] == 0x5A, (std::string("A wide store stub wrote before its operand: ") + scenario->Name).c_str());
            require(region[at + 32 + index] == 0x5A, (std::string("A wide store stub wrote past its operand: ") + scenario->Name).c_str());
        }
    }
    std::cout << runs << " wide store executions across the 4 GiB boundary\n";
    LoweringExecution::FreePages(code, 4096);
    LoweringExecution::FreePages(region, kWideStoreBoundaryBytes);
}

#else

void wideStoreBoundaryExecution() { std::cout << "Wide store execution checks require an x86-64 build\n"; }

#endif

int main() {
    try {
        decoderLengths();
        decoderRipRelative();
        decoderTwoByteOpcodeLengths();
        sse4aOperands();
        sha256Operands();
        sha1Operands();
        clzeroOperands();
        reciprocalOperands();
        matcherSubstitutions();
        goldenBodies();
        ripRelativeBodies();
        stubRelocations();
        eipRelativeStubRelocations();
        registerFormExecution();
        immediateFormExecution();
        sha256Execution();
        sha1Execution();
        clzeroExecution();
        ripRelativeExecution();
        rdpruExecution();
        mcommitExecution();
        converterSegment();
        converterSegmentMappedAtInt64Max();
        converterRipRelativeFollower();
        converterSha256();
        converterSha1();
        converterMonitorWait();
        converterInPlaceFollower();
        converterClzero();
        converterShortSiteNeighbours();
        rosettaSubstitutions();
        rosettaHostFeatureReporting();
        xsaveoptExecution();
        converterRosetta();
        cacheFlushSubstitutions();
        flushOnlySubstitutions();
        cacheFlushTrampolineNeighbours();
        converterAvxShortSites();
        rosettaScalarCompares();
        converterRosettaScalarCompare();
        rosettaLegacyScalarCompares();
        converterRosettaLegacyScalarCompare();
        rosettaScalarResults();
        converterRosettaScalarResults();
        rdtscpExecution();
        wideStoreExecution();
        wideStoreMaterializedExecution();
        scalarCompareExecution();
        scalarResultExecution();
        rdpidExecution();
        rdseedExecution();
        clwbExecution();
        converterAddressSizeJumpTableTargets();
        wideStoreSplit();
        wideStoreMaterializedBodies();
        wideStoreSpillFrame();
        wideStoreBoundaryExecution();
        converterWideStoreWindows();
        converterWideStoreKeepsSegmentAccesses();
        converterWideStoreIslandAcrossInt64Max();
        converterIslandIndirectEntries();
        converterIslandInTrapPadding();
        converterIslandAfterTargetedReturn();
        converterClaimedFollower();
        converterJumpTableTargets();
        converterDataRanges();
        converterReciprocal();
        converterStrayRex();
        rewriterStrayRex();
    rewriterReferenceSites();
        converterFailureOffsets();
        linuxPlacement();
        linuxRipRelativePlacement();
        linuxStackSynthesis();
        scannerZeroTail();
        scannerUnwindRanges();
        converterUnwindRanges();
        converterLongPaddingWindowBoundary();
        converterShortNonWindowTrampoline();
        std::cout << "AMD64-only converter tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
