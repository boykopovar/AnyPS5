#include <codegen/CodegenException.hpp>
#include <codegen/IAmd64OnlyConverter.hpp>
#include <codegen/x86/Amd64OnlySubstitutionTable.hpp>
#include <codegen/x86/RedZoneFramer.hpp>
#include <algorithm>
#include <codegen/x86/StubBodyBuilder.hpp>
#include <algorithm>
#include <cstdint>
#include <span>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void require(const bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

constexpr std::uint64_t Base = 0x1000;

std::vector<std::uint8_t> padTo(std::vector<std::uint8_t> bytes, const std::size_t size) {
    bytes.resize(size, 0xcc);
    return bytes;
}

void append(std::vector<std::uint8_t>& bytes, const std::vector<std::uint8_t>& more) {
    bytes.insert(bytes.end(), more.begin(), more.end());
}

std::vector<std::uint8_t> callTo(const std::size_t from, const std::size_t target) {
    const auto displacement = static_cast<std::int32_t>(target) - static_cast<std::int32_t>(from + 5);
    return {0xe8, static_cast<std::uint8_t>(displacement), static_cast<std::uint8_t>(displacement >> 8), static_cast<std::uint8_t>(displacement >> 16), static_cast<std::uint8_t>(displacement >> 24)};
}

const std::vector<std::uint8_t> Prologue{0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x53};
const std::vector<std::uint8_t> Exit{0x5b, 0x41, 0x5f, 0x5d, 0xc3};
const std::vector<std::uint8_t> StoreBelowPushes{0x48, 0x89, 0x7d, 0xe8};
const std::vector<std::uint8_t> LoadBelowPushes{0x48, 0x8b, 0x45, 0xe8};
const std::vector<std::uint8_t> LoadAbovePushes{0x48, 0x8b, 0x45, 0x08};

std::vector<std::uint8_t> leaf(const std::vector<std::uint8_t>& body) {
    std::vector<std::uint8_t> bytes = Prologue;
    append(bytes, body);
    append(bytes, Exit);
    return bytes;
}

struct Image {
    std::vector<std::uint8_t> bytes;
    std::vector<Domain::ProgramHeader> segments;
    std::vector<Codegen::RedZoneFunction> functions;
};

Image image(const std::vector<std::vector<std::uint8_t>>& functions) {
    Image result;
    std::vector<std::size_t> starts;
    std::size_t at = 0x40;
    for (const auto& function : functions) {
        starts.push_back(at);
        at += (function.size() + 15) / 16 * 16 + 16;
    }
    std::vector<std::uint8_t> caller;
    for (const auto start : starts) append(caller, callTo(caller.size(), start));
    caller.push_back(0xc3);
    result.bytes = padTo(caller, 0x40);
    for (std::size_t index = 0; index < functions.size(); ++index) {
        result.bytes = padTo(result.bytes, starts[index]);
        append(result.bytes, functions[index]);
        result.functions.push_back({Base + starts[index], Base + starts[index] + functions[index].size()});
    }
    result.bytes = padTo(result.bytes, (result.bytes.size() + 15) / 16 * 16 + 16);
    result.segments.push_back({1, 5, 0, Base, Base, result.bytes.size(), result.bytes.size(), 16});
    return result;
}

void framesRedZoneLeaf() {
    std::vector<std::uint8_t> body = StoreBelowPushes;
    append(body, LoadBelowPushes);
    const auto input = image({leaf(body)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.RedZoneFunctions == 1 && report.Framed == 1 && report.Exits == 1, "a red-zone leaf was not framed");
    require(sites.size() == 2, "a framed leaf needs one prologue and one exit site");
    require(displacements.empty() && report.FramedWithoutFramePointer == 0, "a leaf with a frame pointer had rsp operands moved");

    const auto& entry = sites[0];
    require(entry.Address == Base + 0x40 && entry.Length == Prologue.size(), "the prologue site does not cover the pushes");
    require(entry.OriginalBytes == Prologue, "the prologue site lost its bytes");
    std::vector<std::uint8_t> entryBody = Prologue;
    append(entryBody, {0x48, 0x8d, 0x64, 0x24, 0x80, 0xe9, 0, 0, 0, 0});
    require(entry.Body == entryBody && entry.ReturnBranchOffset == Prologue.size() + 5, "the prologue stub does not lower rsp after the pushes");

    const auto& exit = sites[1];
    require(exit.Address == Base + 0x40 + Prologue.size() + body.size() && exit.Length == Exit.size(), "the exit site does not cover the pops and ret");
    std::vector<std::uint8_t> exitBody{0x48, 0x8d, 0xa4, 0x24, 0x80, 0, 0, 0};
    append(exitBody, Exit);
    append(exitBody, {0xe9, 0, 0, 0, 0});
    require(exit.Body == exitBody && exit.ReturnBranchOffset == 8 + Exit.size(), "the exit stub does not raise rsp before the pops");
}

const std::vector<std::uint8_t> FramelessPrologue{0x53, 0x41, 0x56, 0x41, 0x57};
const std::vector<std::uint8_t> FramelessExit{0x41, 0x5f, 0x41, 0x5e, 0x5b, 0xc3};
const std::vector<std::uint8_t> StoreBelowRsp{0x48, 0x89, 0x7c, 0x24, 0xf0};
const std::vector<std::uint8_t> LoadBelowRsp{0x48, 0x8b, 0x44, 0x24, 0xf0};
const std::vector<std::uint8_t> LoadAboveRsp{0x48, 0x8b, 0x44, 0x24, 0x08};
const std::vector<std::uint8_t> LoadFarAboveRsp{0x48, 0x8b, 0x44, 0x24, 0x78};
const std::vector<std::uint8_t> LoadAtRsp{0x48, 0x8b, 0x04, 0x24};
const std::vector<std::uint8_t> StoreDeepBelowRsp{0x48, 0x89, 0x74, 0x24, 0xd8};
const std::vector<std::uint8_t> LoadDeepBelowRsp{0x48, 0x8b, 0x44, 0x24, 0xd8};
const std::vector<std::uint8_t> AddressBelowRsp{0x48, 0x8d, 0x44, 0x24, 0xe0};
const std::vector<std::uint8_t> AddressAboveRsp{0x48, 0x8d, 0x44, 0x24, 0x08};
const std::vector<std::uint8_t> StoreIndexedBelowRsp{0x48, 0x89, 0x7c, 0xcc, 0xf0};
const std::vector<std::uint8_t> StoreImmediateFarAboveRsp{0xc7, 0x44, 0x24, 0x7c, 0x78, 0x56, 0x34, 0x12};
const std::vector<std::uint8_t> LoadIndexedAtRsp{0x48, 0x8b, 0x04, 0xcc};
const std::vector<std::uint8_t> AddRdxToRax{0x48, 0x01, 0xd0};
const std::vector<std::uint8_t> VexStoreAtRsp{0xc5, 0xf8, 0x11, 0x04, 0x24};
const std::vector<std::uint8_t> EvexStoreBelowRsp{0x62, 0xf1, 0x7c, 0x48, 0x11, 0x44, 0x24, 0xff};
const std::vector<std::uint8_t> LoadRipRelative{0x48, 0x8b, 0x05, 0x00, 0x00, 0x00, 0x00};

std::vector<std::uint8_t> stubBody(std::vector<std::uint8_t> code) {
    append(code, {0xe9, 0, 0, 0, 0});
    return code;
}

std::vector<std::uint8_t> framelessLeaf(const std::vector<std::uint8_t>& prologue, const std::vector<std::uint8_t>& body, const std::vector<std::uint8_t>& exit) {
    std::vector<std::uint8_t> bytes = prologue;
    append(bytes, body);
    append(bytes, exit);
    return bytes;
}

void framesLeafWithoutFramePointer() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, LoadBelowRsp);
    const auto input = image({framelessLeaf(FramelessPrologue, body, FramelessExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.RedZoneFunctions == 1 && report.Framed == 1 && report.FramedWithoutFramePointer == 1 && report.MovedOperands == 2, "a leaf that only pushes was not framed");
    require(sites.size() == 2, "a framed leaf needs one prologue and one exit site");
    const auto& entry = sites[0];
    require(entry.Address == Base + 0x40 && entry.Length == FramelessPrologue.size(), "the prologue site does not cover the pushes");
    std::vector<std::uint8_t> entryBody = FramelessPrologue;
    append(entryBody, {0x48, 0x8d, 0x64, 0x24, 0xf0, 0xe9, 0, 0, 0, 0});
    require(entry.Body == entryBody, "the prologue stub does not lower rsp by the leaf's depth below rsp after the pushes");
    const auto& exit = sites[1];
    require(exit.Address == Base + 0x40 + FramelessPrologue.size() + body.size() && exit.OriginalBytes == FramelessExit, "the exit site does not cover the pops and ret");
    std::vector<std::uint8_t> exitBody{0x48, 0x8d, 0xa4, 0x24, 0x10, 0, 0, 0};
    append(exitBody, FramelessExit);
    append(exitBody, {0xe9, 0, 0, 0, 0});
    require(exit.Body == exitBody, "the exit stub does not raise rsp by the leaf's depth below rsp before the pops");
    const auto storeDisplacement = 0x40 + FramelessPrologue.size() + 4;
    const auto loadDisplacement = storeDisplacement + StoreBelowRsp.size();
    require(displacements.size() == 2, "both rsp operands must move");
    require(displacements[0].Offset == storeDisplacement && displacements[0].Bytes == std::vector<std::uint8_t>{0x00}, "the store below rsp was not moved to the lowered rsp");
    require(displacements[1].Offset == loadDisplacement && displacements[1].Bytes == std::vector<std::uint8_t>{0x00}, "the load below rsp was not moved to the lowered rsp");
}

void shiftsByTheDeepestOperandBelowRsp() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, StoreDeepBelowRsp);
    append(body, LoadDeepBelowRsp);
    const auto input = image({framelessLeaf(FramelessPrologue, body, FramelessExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && sites.size() == 2 && displacements.size() == 3, "a leaf reaching 0x28 bytes below rsp was not framed");
    std::vector<std::uint8_t> entryBody = FramelessPrologue;
    append(entryBody, {0x48, 0x8d, 0x64, 0x24, 0xd0, 0xe9, 0, 0, 0, 0});
    require(sites[0].Body == entryBody, "rsp is not lowered by the deepest displacement rounded up to 16");
    require(std::vector<std::uint8_t>(sites[1].Body.begin(), sites[1].Body.begin() + 8) == std::vector<std::uint8_t>{0x48, 0x8d, 0xa4, 0x24, 0x30, 0, 0, 0}, "rsp is not raised by the shift it was lowered by");
    require(displacements[0].Bytes == std::vector<std::uint8_t>{0x20} && displacements[1].Bytes == std::vector<std::uint8_t>{0x08} && displacements[2].Bytes == std::vector<std::uint8_t>{0x08}, "the operands below rsp were not moved by the shift");
}

void movesPositiveOperandsThatFitAfterTheShift() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, LoadAboveRsp);
    const auto input = image({framelessLeaf(FramelessPrologue, body, FramelessExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && report.MovedOperands == 2 && sites.size() == 2, "a leaf with an 8-bit displacement above rsp that fits after the shift was not framed");
    const auto loadDisplacement = 0x40 + FramelessPrologue.size() + StoreBelowRsp.size() + 4;
    require(displacements.size() == 2 && displacements[1].Offset == loadDisplacement && displacements[1].Bytes == std::vector<std::uint8_t>{0x18}, "the load above rsp was not moved in place by the shift");
}

void shiftsByTheWholeRedZoneForAddressesBelowRsp() {
    std::vector<std::uint8_t> below = StoreBelowRsp;
    append(below, AddressBelowRsp);
    std::vector<std::uint8_t> above = StoreBelowRsp;
    append(above, AddressAboveRsp);
    const auto input = image({framelessLeaf(FramelessPrologue, below, FramelessExit), framelessLeaf(FramelessPrologue, above, FramelessExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 2 && sites.size() == 4 && displacements.size() == 4, "leaves that take the address of a stack slot were not framed");
    require(sites[0].Body[FramelessPrologue.size() + 4] == 0x80 && displacements[0].Bytes == std::vector<std::uint8_t>{0x70} && displacements[1].Bytes == std::vector<std::uint8_t>{0x60}, "a leaf that takes the address of a slot below rsp was not shifted by the whole red zone");
    require(sites[2].Body[FramelessPrologue.size() + 4] == 0xf0 && displacements[2].Bytes == std::vector<std::uint8_t>{0x00} && displacements[3].Bytes == std::vector<std::uint8_t>{0x18}, "a leaf that only takes the address of a slot above rsp was shifted by more than its depth");
}

void shiftsByTheWholeRedZoneForIndexedOperands() {
    std::vector<std::uint8_t> body = StoreIndexedBelowRsp;
    append(body, LoadBelowRsp);
    const auto input = image({framelessLeaf(FramelessPrologue, body, FramelessExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && sites.size() == 2 && displacements.size() == 2, "a leaf with an indexed operand below rsp was not framed");
    require(sites[0].Body[FramelessPrologue.size() + 4] == 0x80 && displacements[0].Bytes == std::vector<std::uint8_t>{0x70} && displacements[1].Bytes == std::vector<std::uint8_t>{0x70}, "a leaf whose indexed operand can reach deeper than its displacement was not shifted by the whole red zone");
}

void stubsOperandsWhoseDisplacementOverflows() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, LoadFarAboveRsp);
    append(body, StoreImmediateFarAboveRsp);
    const auto input = image({framelessLeaf(FramelessPrologue, body, FramelessExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && report.MovedOperands == 1 && report.OperandStubs == 2 && report.StubbedOperands == 2 && sites.size() == 4, "a leaf whose 8-bit displacements above rsp overflow after the shift was not framed with operand stubs");
    const auto load = Base + 0x40 + FramelessPrologue.size() + StoreBelowRsp.size();
    require(sites[2].Address == load && sites[2].Length == LoadFarAboveRsp.size() && sites[2].OriginalBytes == LoadFarAboveRsp, "the stub site does not cover the load that cannot move in place");
    require(sites[2].Body == stubBody({0x48, 0x8b, 0x84, 0x24, 0x88, 0x00, 0x00, 0x00}) && sites[2].ReturnBranchOffset == 8, "the load was not re-encoded with a 32-bit displacement moved by the shift");
    require(sites[3].Address == load + LoadFarAboveRsp.size() && sites[3].OriginalBytes == StoreImmediateFarAboveRsp, "the stub site does not cover the store of an immediate that cannot move in place");
    require(sites[3].Body == stubBody({0xc7, 0x84, 0x24, 0x8c, 0x00, 0x00, 0x00, 0x78, 0x56, 0x34, 0x12}), "the store lost its immediate when its displacement was widened");
    require(displacements.size() == 1 && displacements[0].Bytes == std::vector<std::uint8_t>{0x00}, "the store below rsp was not moved in place");
}

void stubsOperandsAtRspWithTheInstructionsAfterThem() {
    std::vector<std::uint8_t> atRsp = StoreBelowRsp;
    append(atRsp, LoadAtRsp);
    append(atRsp, LoadAboveRsp);
    std::vector<std::uint8_t> indexed = StoreBelowRsp;
    append(indexed, LoadIndexedAtRsp);
    append(indexed, AddRdxToRax);
    const auto input = image({framelessLeaf(FramelessPrologue, atRsp, FramelessExit), framelessLeaf(FramelessPrologue, indexed, FramelessExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 2 && report.MovedOperands == 2 && report.OperandStubs == 2 && report.StubbedOperands == 3 && sites.size() == 6, "leaves with operands at rsp were not framed with operand stubs");
    const auto first = 0x40 + FramelessPrologue.size() + StoreBelowRsp.size();
    require(sites[2].Address == Base + first && sites[2].Length == LoadAtRsp.size() + LoadAboveRsp.size(), "the stub site does not run on to the next instruction to make room for its jump");
    require(sites[2].Body == stubBody({0x48, 0x8b, 0x44, 0x24, 0x10, 0x48, 0x8b, 0x44, 0x24, 0x18}), "the load at rsp and the load the stub covers after it were not both moved by the shift");
    for (const auto& displacement : displacements) require(displacement.Offset < first || displacement.Offset >= first + sites[2].Length, "an rsp operand inside a stub site was also moved in place");
    require(sites[3].Body[FramelessPrologue.size() + 4] == 0x80, "a leaf with an indexed operand at rsp was not shifted by the whole red zone");
    require(sites[5].OriginalBytes.size() == LoadIndexedAtRsp.size() + AddRdxToRax.size() && sites[5].Body == stubBody({0x48, 0x8b, 0x84, 0xcc, 0x80, 0x00, 0x00, 0x00, 0x48, 0x01, 0xd0}), "the indexed load at rsp was not re-encoded with a 32-bit displacement of 0x80 ahead of the add it covers");
}

void stubsVexOperandsAtRsp() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, VexStoreAtRsp);
    const auto input = image({framelessLeaf(FramelessPrologue, body, FramelessExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && report.OperandStubs == 1 && report.StubbedOperands == 1 && sites.size() == 3, "a leaf with a VEX store at rsp was not framed with an operand stub");
    require(sites[2].OriginalBytes == VexStoreAtRsp && sites[2].Body == stubBody({0xc5, 0xf8, 0x11, 0x44, 0x24, 0x10}), "the VEX store at rsp was not re-encoded with an 8-bit displacement moved by the shift");
}

void stubsOperandsAtRspWithTheInstructionsBeforeThem() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, LoadAtRsp);
    append(body, LoadRipRelative);
    const auto input = image({framelessLeaf(FramelessPrologue, body, FramelessExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && report.MovedOperands == 0 && report.OperandStubs == 1 && report.StubbedOperands == 2 && sites.size() == 3 && displacements.empty(), "a leaf whose short operand at rsp sits before a rip-relative instruction was not framed with a stub over the instruction before it");
    const auto store = Base + 0x40 + FramelessPrologue.size();
    require(sites[2].Address == store && sites[2].Length == StoreBelowRsp.size() + LoadAtRsp.size(), "the stub site does not start at the store before the operand at rsp");
    require(sites[2].Body == stubBody({0x48, 0x89, 0x7c, 0x24, 0x00, 0x48, 0x8b, 0x44, 0x24, 0x10}), "the store before the operand and the operand at rsp were not both moved by the shift");
}

void stubsOperandsAtRspBetweenRipRelativeInstructions() {
    const std::vector<std::uint8_t> loadRipRelative{0x48, 0x8b, 0x05, 0x34, 0x12, 0x00, 0x00};
    const std::vector<std::uint8_t> otherRipRelative{0x8b, 0x05, 0x78, 0x56, 0x00, 0x00};
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, otherRipRelative);
    append(body, LoadAtRsp);
    append(body, loadRipRelative);
    const auto input = image({framelessLeaf(FramelessPrologue, body, FramelessExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && report.OperandStubs == 1 && report.StubbedOperands == 1 && sites.size() == 3 && report.Skipped.empty(), "a leaf whose operand at rsp sits between rip-relative instructions was not framed with an operand stub");
    const auto operand = Base + 0x40 + FramelessPrologue.size() + StoreBelowRsp.size() + otherRipRelative.size();
    const auto& stub = sites[2];
    require(stub.Address == operand && stub.Length == LoadAtRsp.size() + loadRipRelative.size(), "the stub site does not run from the operand at rsp over the rip-relative load after it");
    std::vector<std::uint8_t> expected{0x48, 0x8b, 0x44, 0x24, 0x10};
    append(expected, loadRipRelative);
    require(stub.Body == stubBody(expected) && stub.ReturnBranchOffset == expected.size(), "the operand at rsp was not moved by the shift ahead of the rip-relative load");
    require(stub.Relocations.size() == 1, "the rip-relative load in the stub has no relocation");
    const auto& relocation = stub.Relocations[0];
    require(relocation.DisplacementOffset == 8 && relocation.InstructionEnd == 12 && !relocation.AddressSize32, "the relocation does not cover the displacement of the rip-relative load");
    require(relocation.SiteTarget == static_cast<std::int64_t>(LoadAtRsp.size() + loadRipRelative.size()) + 0x1234, "the relocation does not keep the rip-relative load's original target");
    auto relocated = stub.Body;
    const std::uint64_t stubAddress = 0x200000;
    Codegen::ApplyStubRelocations(std::span<std::uint8_t>(relocated.data(), stub.ReturnBranchOffset), stub.Relocations, stub.Address, stubAddress, 0);
    const auto displacement = static_cast<std::int32_t>(static_cast<std::uint32_t>(relocated[8]) | static_cast<std::uint32_t>(relocated[9]) << 8 | static_cast<std::uint32_t>(relocated[10]) << 16 | static_cast<std::uint32_t>(relocated[11]) << 24);
    require(stubAddress + 12 + static_cast<std::int64_t>(displacement) == stub.Address + stub.Length + 0x1234, "the relocated load in the stub does not read the address the original load read");
}

void skipsLeavesWithOperandsThatCannotMove() {
    std::vector<std::uint8_t> evex = StoreBelowRsp;
    append(evex, EvexStoreBelowRsp);
    std::vector<std::uint8_t> beforeExit = StoreBelowRsp;
    append(beforeExit, LoadAtRsp);
    std::vector<std::uint8_t> beforeTarget = StoreBelowRsp;
    append(beforeTarget, LoadAtRsp);
    append(beforeTarget, {0xff, 0xc0, 0x3b, 0x44, 0x24, 0xf0, 0x72, 0xf8});
    const auto input = image({framelessLeaf(FramelessPrologue, evex, FramelessExit), framelessLeaf(FramelessPrologue, beforeExit, FramelessExit), framelessLeaf(FramelessPrologue, beforeTarget, FramelessExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(sites.empty() && displacements.empty() && report.RedZoneFunctions == 3, "a leaf whose rsp operands can neither move nor be stubbed was framed");
    require(report.Skipped.at("rsp operand that cannot move with rsp") == 1, "an EVEX operand, whose 8-bit displacement is scaled, was not refused");
    require(report.Skipped.at("rsp operand that cannot move and has no room for a stub") == 2, "an operand at rsp followed by an exit or a branch target was not refused for want of room");
}

void widensShortProloguesOverRipRelativeInstructions() {
    std::vector<std::uint8_t> body = LoadRipRelative;
    append(body, StoreBelowRsp);
    const std::vector<std::uint8_t> prologue{0x41, 0x56, 0x41, 0x57};
    const auto input = image({framelessLeaf(prologue, body, {0x41, 0x5f, 0x41, 0x5e, 0xc3})});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && report.WidenedPrologues == 1 && !sites.empty(), "a leaf whose short prologue is followed by a rip-relative load was not framed");
    const auto& entry = sites[0];
    require(entry.Address == Base + 0x40 && entry.Length == prologue.size() + LoadRipRelative.size(), "the prologue site does not take in the rip-relative load");
    require(entry.Relocations.size() == 1, "the rip-relative load carried into the prologue stub has no relocation");
    const auto& relocation = entry.Relocations[0];
    require(relocation.DisplacementOffset == prologue.size() + 5 + 3 && relocation.InstructionEnd == prologue.size() + 5 + LoadRipRelative.size(), "the relocation does not cover the carried load's displacement");
    require(relocation.SiteTarget == static_cast<std::int64_t>(prologue.size() + LoadRipRelative.size()), "the relocation does not keep the carried load's original target");
}

void framesTailJumpExits() {
    std::vector<std::uint8_t> code{0x53};
    append(code, StoreBelowRsp);
    append(code, LoadBelowRsp);
    append(code, {0x5b, 0xe9, 0x00, 0x01, 0x00, 0x00});
    const auto input = image({code});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && report.Exits == 1 && sites.size() == 2, "a leaf that leaves through a jump to another function was not framed");
    const auto& exit = sites[1];
    const auto jumpEnd = code.size();
    require(exit.Address == Base + 0x40 + jumpEnd - 6 && exit.Length == 6, "the tail jump exit does not cover the pop and the jump");
    std::vector<std::uint8_t> expected{0x48, 0x8d, 0xa4, 0x24, 0x10, 0, 0, 0, 0x5b, 0xe9, 0, 0, 0, 0};
    require(std::equal(expected.begin(), expected.end(), exit.Body.begin()) && exit.ReturnBranchOffset == expected.size(), "the tail jump exit stub does not raise rsp, pop and jump");
    require(exit.Relocations.size() == 1 && exit.Relocations[0].DisplacementOffset == 10 && exit.Relocations[0].InstructionEnd == 14, "the jump in the exit stub has no relocation");
    require(exit.Relocations[0].SiteTarget == 6 + 0x100, "the jump in the exit stub does not keep its original target");
}

void widensExitsOverConditionalBranches() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x7c, 0x24, 0xf0, 0x31, 0xc0, 0xb9, 0x08, 0x00, 0x00, 0x00,
        0x48, 0x03, 0x44, 0x24, 0xf0, 0xff, 0xc9, 0x75, 0xf7, 0xc3,
    };
    const auto input = image({code});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && report.WidenedExits == 1 && sites.size() == 2, "a leaf whose ret follows a loop branch was not framed");
    const auto& exit = sites[1];
    require(exit.Address == Base + 0x40 + 17 && exit.Length == 5, "the exit does not take in the dec and the loop branch before the ret");
    const std::vector<std::uint8_t> expected{0xff, 0xc9, 0x0f, 0x85, 0, 0, 0, 0, 0x48, 0x8d, 0xa4, 0x24, 0x10, 0, 0, 0, 0xc3};
    require(std::equal(expected.begin(), expected.end(), exit.Body.begin()) && exit.ReturnBranchOffset == expected.size(), "the loop branch was not re-encoded with a 32-bit displacement ahead of the raise");
    require(exit.Relocations.size() == 1 && exit.Relocations[0].DisplacementOffset == 4 && exit.Relocations[0].InstructionEnd == 8 && exit.Relocations[0].SiteTarget == -5, "the loop branch in the exit stub does not keep its target");
}

const std::vector<std::uint8_t> PushRbx{0x53};
const std::vector<std::uint8_t> PopRbxExit{0x5b, 0xc3};
const std::vector<std::uint8_t> Ret{0xc3};

void widensShortProloguesAndExits() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, LoadBelowRsp);
    append(body, AddRdxToRax);
    const auto input = image({framelessLeaf(PushRbx, body, PopRbxExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && report.WidenedPrologues == 1 && report.WidenedExits == 1 && report.WidenedOperands == 1 && report.MovedOperands == 1 && sites.size() == 2 && report.Skipped.empty(), "a leaf with a 1-byte push and a 2-byte exit was not framed by widening both sites");
    const auto& entry = sites[0];
    require(entry.Address == Base + 0x40 && entry.Length == PushRbx.size() + StoreBelowRsp.size(), "the prologue site does not run on over the store after the push");
    require(entry.Body == stubBody({0x53, 0x48, 0x8d, 0x64, 0x24, 0xf0, 0x48, 0x89, 0x7c, 0x24, 0x00}) && entry.ReturnBranchOffset == 11, "the store after the push was not moved by the shift after rsp is lowered");
    const auto& exit = sites[1];
    const auto add = Base + 0x40 + PushRbx.size() + StoreBelowRsp.size() + LoadBelowRsp.size();
    require(exit.Address == add && exit.Length == AddRdxToRax.size() + PopRbxExit.size(), "the exit site does not start at the add before the pop");
    std::vector<std::uint8_t> exitBody = AddRdxToRax;
    append(exitBody, {0x48, 0x8d, 0xa4, 0x24, 0x10, 0x00, 0x00, 0x00});
    append(exitBody, PopRbxExit);
    require(exit.Body == stubBody(exitBody), "the add was not copied ahead of raising rsp and the pop");
    require(displacements.size() == 1 && displacements[0].Offset == 0x40 + PushRbx.size() + StoreBelowRsp.size() + 4 && displacements[0].Bytes == std::vector<std::uint8_t>{0x00}, "the load between the widened sites was not moved in place");
}

void widensAShortFramePointerPrologue() {
    const std::vector<std::uint8_t> framePrologue{0x55, 0x48, 0x89, 0xe5};
    const std::vector<std::uint8_t> popRbpExit{0x5d, 0xc3};
    std::vector<std::uint8_t> body = StoreBelowPushes;
    append(body, LoadBelowPushes);
    const auto input = image({framelessLeaf(framePrologue, body, popRbpExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && report.FramedWithoutFramePointer == 0 && report.WidenedPrologues == 1 && report.WidenedExits == 1 && report.WidenedOperands == 0 && sites.size() == 2 && displacements.empty(), "a frame-pointer leaf without other pushes was not framed by widening its 4-byte prologue and 2-byte exit");
    std::vector<std::uint8_t> entryBody = framePrologue;
    append(entryBody, {0x48, 0x8d, 0x64, 0x24, 0x80});
    append(entryBody, StoreBelowPushes);
    require(sites[0].OriginalBytes.size() == framePrologue.size() + StoreBelowPushes.size() && sites[0].Body == stubBody(entryBody), "the store through rbp was not copied unchanged after rsp is lowered by the whole red zone");
    std::vector<std::uint8_t> exitBody = LoadBelowPushes;
    append(exitBody, {0x48, 0x8d, 0xa4, 0x24, 0x80, 0x00, 0x00, 0x00});
    append(exitBody, popRbpExit);
    require(sites[1].OriginalBytes.size() == LoadBelowPushes.size() + popRbpExit.size() && sites[1].Body == stubBody(exitBody), "the load through rbp was not copied unchanged ahead of raising rsp and popping rbp");
}

void framesLeavesWithoutPushes() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, LoadBelowRsp);
    const auto input = image({framelessLeaf({}, body, Ret)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && report.WidenedPrologues == 1 && report.WidenedExits == 1 && report.WidenedOperands == 2 && sites.size() == 2 && displacements.empty(), "a leaf that only spills below rsp and returns was not framed");
    require(sites[0].Address == Base + 0x40 && sites[0].OriginalBytes == StoreBelowRsp, "the entry site of a leaf without pushes does not cover its first instruction");
    require(sites[0].Body == stubBody({0x48, 0x8d, 0x64, 0x24, 0xf0, 0x48, 0x89, 0x7c, 0x24, 0x00}), "the entry stub does not lower rsp before the store moved by the shift");
    std::vector<std::uint8_t> exitBody{0x48, 0x8b, 0x44, 0x24, 0x00, 0x48, 0x8d, 0xa4, 0x24, 0x10, 0x00, 0x00, 0x00};
    append(exitBody, Ret);
    require(sites[1].OriginalBytes.size() == LoadBelowRsp.size() + Ret.size() && sites[1].Body == stubBody(exitBody), "the exit stub does not run the load moved by the shift, raise rsp and return");
}

void refusesFramingThroughTheEntryALeafThatFallsThrough() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x7c, 0x24, 0xf0, 0x48, 0x89, 0xf0, 0x48, 0x85, 0xf6, 0x74, 0x05,
        0x48, 0x8b, 0x44, 0x24, 0xf0, 0xc3, 0x48, 0x8b, 0x44, 0x24, 0xf0,
    };
    const auto input = image({code});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.RedZoneFunctions == 1 && report.FramedByCall == 0, "a leaf that falls through into the code after it was framed through its entry, so that code would run with rsp lowered");
}

void framesLeavesThroughTheirEntryWhenExitsCannotWiden() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x7c, 0x24, 0xf0, 0x48, 0x89, 0xf0, 0x48, 0x85, 0xf6, 0x74, 0x05,
        0x48, 0x8b, 0x44, 0x24, 0xf0, 0xc3,
    };
    const auto input = image({code});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && report.FramedByCall == 1 && report.Exits == 0 && sites.size() == 1 && report.Skipped.empty(), "a leaf whose ret a je targets was not framed through its entry");
    require(sites[0].Address == Base + 0x40 && sites[0].OriginalBytes == StoreBelowRsp, "the entry site of the leaf framed through a call does not cover its store");
    const std::vector<std::uint8_t> entry{
        0x48, 0x8d, 0x64, 0x24, 0xf0, 0xe8, 0x09, 0x00, 0x00, 0x00,
        0x48, 0x8d, 0xa4, 0x24, 0x10, 0x00, 0x00, 0x00, 0xc3,
        0x48, 0x89, 0x7c, 0x24, 0x08,
    };
    require(sites[0].Body == stubBody(entry) && sites[0].ReturnBranchOffset == entry.size(), "the entry stub does not lower rsp, call the leaf, raise rsp and return, with the store moved by the shift and the return address");
    require(displacements.size() == 1 && displacements[0].Offset == 0x40 + 17 && displacements[0].Bytes == std::vector<std::uint8_t>{0x08}, "the load after the je was not moved by the shift and the return address");
}

void countsLeavesTooShortToFrame() {
    const auto input = image({{0x48, 0x89, 0x7c, 0x24, 0xf8, 0xc3}, {0x48, 0x8b, 0x44, 0x24, 0x08, 0xc3}});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.RedZoneFunctions == 1 && report.Framed == 0 && sites.empty() && report.Skipped.at("leaf too short to frame") == 1, "a two-instruction leaf storing below rsp was not counted as a red-zone leaf left unframed");
}

void leavesInstructionsAShortTlsAccessTakesInPlace() {
    const auto input = image({
        {0x48, 0x89, 0x7c, 0x24, 0xf8, 0x64, 0x48, 0x8b, 0x00, 0x48, 0x8b, 0x44, 0x24, 0xf8, 0xc3},
        {0x48, 0x89, 0x7c, 0x24, 0xf8, 0x64, 0x48, 0x8b, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00, 0x48, 0x8b, 0x44, 0x24, 0xf8, 0xc3},
    });
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.RedZoneFunctions == 2 && report.Framed == 1 && report.Skipped.at("overlaps another stub") == 1, "a leaf whose exit a short TLS access widens over was framed, or a leaf with a full-length TLS access was not");
    for (const auto& site : sites) {
        const auto at = site.Address - Base - 0x40;
        require(at + site.Length <= 5 || at >= 14, "a red-zone site covers bytes a short TLS access takes in");
    }
}

void leavesSegmentRelativeAccessesInPlace() {
    const std::vector<std::uint8_t> loadFsZero{0x64, 0x48, 0x8b, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00};
    const std::vector<std::uint8_t> loadGsZero{0x65, 0x48, 0x8b, 0x04, 0x25, 0x10, 0x00, 0x00, 0x00};
    const std::vector<std::uint8_t> loadFsRsp{0x64, 0x48, 0x8b, 0x04, 0x24};

    std::vector<std::uint8_t> entryBody = loadFsZero;
    append(entryBody, StoreBelowRsp);
    append(entryBody, LoadBelowRsp);

    std::vector<std::uint8_t> exitBody = StoreBelowRsp;
    append(exitBody, loadGsZero);

    std::vector<std::uint8_t> operandBody = StoreBelowRsp;
    append(operandBody, loadFsZero);
    append(operandBody, LoadAtRsp);
    append(operandBody, loadGsZero);

    std::vector<std::uint8_t> rspSegmentBody = StoreBelowRsp;
    append(rspSegmentBody, loadFsRsp);
    append(rspSegmentBody, LoadBelowRsp);

    const auto input = image({
        framelessLeaf({}, entryBody, Ret),
        framelessLeaf(PushRbx, exitBody, PopRbxExit),
        framelessLeaf(FramelessPrologue, operandBody, FramelessExit),
        framelessLeaf(FramelessPrologue, rspSegmentBody, FramelessExit),
    });
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.RedZoneFunctions == 4 && report.Framed == 0 && sites.empty() && displacements.empty(), "segment-relative accesses were moved into a red-zone stub");
    require(report.Skipped.at("prologue shorter than a jump") == 1, "segment-relative entry guard did not prevent prologue widening");
    require(report.Skipped.at("exit shorter than a jump") == 1, "segment-relative exit guard did not prevent exit widening");
    require(report.Skipped.at("rsp operand that cannot move and has no room for a stub") == 2, "segment-relative operand guard did not prevent operand stubbing or drop seedless backward stub");
}

void leavesSegmentStackDisplacementsInPlace() {
    for (const std::uint8_t prefix : {0x64, 0x65}) {
        auto body = StoreBelowRsp;
        const std::vector<std::uint8_t> segmentLoad{prefix, 0x48, 0x8b, 0x44, 0x24, 0x08};
        append(body, segmentLoad);
        append(body, LoadBelowRsp);
        const auto input = image({framelessLeaf(FramelessPrologue, body, FramelessExit)});
        Codegen::RedZoneFrameReport report;
        std::vector<Codegen::RedZoneDisplacement> displacements;
        const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
        require(report.RedZoneFunctions == 1 && report.Framed == 0 && sites.empty() && displacements.empty(),
                "segment-relative stack displacements must stay unchanged");
        const auto skipped = report.Skipped.find("overlaps an FS/GS memory access");
        require(skipped != report.Skipped.end() && skipped->second == 1,
                "the in-place displacement guard did not report the segment access");
    }
}

void skipsFragmentsThatPopWithoutPushing() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, LoadBelowRsp);
    const auto input = image({framelessLeaf({}, body, PopRbxExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(sites.empty() && displacements.empty() && report.Skipped.at("push or pop in a leaf without pushes") == 1, "a fragment without pushes that pops a register its caller pushed was framed");
    Codegen::RedZoneFrameReport relocated;
    std::vector<Codegen::RedZoneDisplacement> relocatedDisplacements;
    const auto relocatedSites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, relocated, relocatedDisplacements, {}, true);
    require(relocatedSites.empty() && relocated.Relocated == 0 && relocated.NotRelocated.at("pops a value its caller pushed") == 1, "a fragment that pops a register its caller pushed was relocated");
}

void refusesRelocatingPopsIntoRsp() {
    for (const auto& popRsp : {std::vector<std::uint8_t>{0x5c}, std::vector<std::uint8_t>{0x8f, 0xc4}}) {
        std::vector<std::uint8_t> body = StoreBelowRsp;
        append(body, {0x53});
        append(body, popRsp);
        append(body, LoadBelowRsp);
        const auto input = image({framelessLeaf({}, body, Ret)});
        Codegen::RedZoneFrameReport report;
        std::vector<Codegen::RedZoneDisplacement> displacements;
        const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, true);
        require(sites.empty() && report.Relocated == 0 && report.NotRelocated.at("pops into rsp") == 1, "a leaf that pops into rsp was relocated as an ordinary pop");
    }
}

void refusesRelocatingAllocationsOfRunTimeSize() {
    std::vector<std::uint8_t> body{0x55, 0x48, 0x89, 0xe5, 0x48, 0x89, 0xe0, 0x48, 0x2d, 0x00, 0x01, 0x00, 0x00, 0x48, 0x89, 0xc4};
    append(body, StoreBelowRsp);
    append(body, LoadBelowRsp);
    const auto input = image({framelessLeaf({}, body, {0x48, 0x89, 0xec, 0x5d, 0xc3})});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, true);
    require(sites.empty() && report.Relocated == 0 && report.NotRelocated.at("rsp set from a register below a pushed register") == 1, "a leaf whose allocation covers its relocated saved rbp was relocated");
}

void refusesRelocatingSegmentOperands() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, {0x64, 0x48, 0x8b, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00});
    append(body, {0x53, 0x5b});
    append(body, LoadBelowRsp);
    const auto input = image({framelessLeaf({}, body, Ret)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, true);
    require(sites.empty() && report.Relocated == 0 && report.NotRelocated.at("segment-prefixed operand, which a later pass rewrites in the original code") == 1, "a leaf reading fs:0, which the TLS pass rewrites in place, was relocated");
}

void relocatesLeavesEndingInTheSdkAssertTrap() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, {0x53, 0x5b});
    append(body, LoadBelowRsp);
    append(body, {0x48, 0x85, 0xc0, 0x74, 0x01, 0xc3});
    const auto input = image({framelessLeaf({}, body, {0xcd, 0x41, 0x0f, 0x0b})});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, true);
    require(sites.size() == 1 && report.Relocated == 1, "a leaf whose failure path ends in int 0x41 and ud2 was not relocated");
}

void relocatesLeavesTailJumpingThroughARegister() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, {0x53, 0x5b});
    append(body, LoadBelowRsp);
    const std::vector<std::uint8_t> jumpThroughRdi{0xff, 0xe7};
    const auto input = image({framelessLeaf({}, body, jumpThroughRdi)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, true);
    require(sites.size() == 1 && report.Relocated == 1, "a leaf tail-jumping through rdi at depth 0 was not relocated");
    const auto& stub = sites[0].Body;
    const std::vector<std::uint8_t> raiseThenJump{0x48, 0x8d, 0xa4, 0x24, 0x90, 0x00, 0x00, 0x00, 0xff, 0xe7};
    require(std::search(stub.begin(), stub.end(), raiseThenJump.begin(), raiseThenJump.end()) != stub.end(), "the relocated leaf does not raise rsp back before its indirect jump");
}

void relocatesIndirectJumpsWithPushedRegisters() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, {0x53});
    append(body, LoadBelowRsp);
    const auto input = image({framelessLeaf({}, body, {0xff, 0xe7})});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, true);
    require(sites.size() == 1 && report.Relocated == 1, "a leaf jumping through rdi with rbx pushed was not relocated");
    const auto& stub = sites[0].Body;
    const std::vector<std::uint8_t> pushThenStore{0x53, 0xff, 0x34, 0x24, 0x8f, 0x84, 0x24, 0x90, 0x00, 0x00, 0x00};
    require(std::search(stub.begin(), stub.end(), pushThenStore.begin(), pushThenStore.end()) != stub.end(), "the relocated leaf does not store its pushed rbx at the slot the original code expects");
    const std::vector<std::uint8_t> loadThenRaiseJump{0x48, 0x8b, 0x84, 0x24, 0x80, 0x00, 0x00, 0x00, 0x48, 0x8d, 0xa4, 0x24, 0x90, 0x00, 0x00, 0x00, 0xff, 0xe7};
    require(std::search(stub.begin(), stub.end(), loadThenRaiseJump.begin(), loadThenRaiseJump.end()) != stub.end(), "the relocated leaf does not raise rsp right before its indirect jump");
}

void storesPushedRegistersWhereExplicitOperandsReadThem() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, {0x53, 0x48, 0x8b, 0x04, 0x24, 0x48, 0x83, 0xc4, 0x08});
    append(body, LoadBelowRsp);
    const auto input = image({framelessLeaf({}, body, {0xc3})});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, true);
    require(sites.size() == 1 && report.Relocated == 1, "a leaf reading its pushed rbx through [rsp] and freeing it with add was not relocated");
    const auto& stub = sites[0].Body;
    const std::vector<std::uint8_t> pushThenStore{0x53, 0xff, 0x34, 0x24, 0x8f, 0x84, 0x24, 0x90, 0x00, 0x00, 0x00, 0x48, 0x8b, 0x84, 0x24, 0x90, 0x00, 0x00, 0x00};
    require(std::search(stub.begin(), stub.end(), pushThenStore.begin(), pushThenStore.end()) != stub.end(), "the relocated leaf reads [rsp] one shift above its push without storing the pushed rbx there");
}

void refusesRelocatingIndirectJumpsAfterPushesAndAllocations() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, {0x53, 0x48, 0x83, 0xec, 0x10});
    append(body, LoadBelowRsp);
    const auto input = image({framelessLeaf({}, body, {0xff, 0xe7})});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, true);
    require(sites.empty() && report.Relocated == 0, "a leaf jumping through rdi after a push and a sub was relocated");
}

void refusesRelocatingSwitchDispatches() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, {0x48, 0x8d, 0x15, 0x00, 0x00, 0x00, 0x00, 0x48, 0x63, 0x0c, 0xb2, 0x48, 0x01, 0xd1});
    append(body, LoadBelowRsp);
    const auto relative = image({framelessLeaf({}, body, {0xff, 0xe1})});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    auto sites = Codegen::FrameRedZoneFunctions(relative.bytes, relative.segments, relative.functions, {}, report, displacements, {}, true);
    require(sites.empty() && report.Relocated == 0 && report.NotRelocated.at("switch dispatch, whose cases would run in the original code unframed") == 1, "a leaf dispatching through a relative jump table was relocated, leaving its cases in the original code");
    body = StoreBelowRsp;
    append(body, {0x48, 0x8d, 0x15, 0x00, 0x00, 0x00, 0x00});
    append(body, LoadBelowRsp);
    const auto absolute = image({framelessLeaf({}, body, {0xff, 0x24, 0xf2})});
    report = {};
    sites = Codegen::FrameRedZoneFunctions(absolute.bytes, absolute.segments, absolute.functions, {}, report, displacements, {}, true);
    require(sites.empty() && report.Relocated == 0, "a leaf jumping through an indexed table was relocated, leaving its cases in the original code");
}

void refusesRelocatingLeavesWithCodeAfterData() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, LoadBelowRsp);
    append(body, {0xc3, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    append(body, LoadBelowRsp);
    const auto input = image({framelessLeaf({}, body, {0xc3})});
    const auto dataBegin = input.functions[0].Begin + StoreBelowRsp.size() + LoadBelowRsp.size() + 1;
    const std::vector<Domain::CodeRange> data{{dataBegin, dataBegin + 8}};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, data, true);
    require(sites.empty() && report.Relocated == 0 && report.NotRelocated.at("data inside the function, whose code after the data would run unframed") == 1, "a leaf with code after data inside it was relocated, leaving that code in the original image");
}

void readsAhAsAByteRegisterNotRsp() {
    for (const bool spl : {false, true}) {
        std::vector<std::uint8_t> body = StoreBelowRsp;
        if (spl) append(body, {0x40});
        append(body, {0x0f, 0xb6, 0xf4});
        append(body, {0x88, 0x64, 0x24, 0x08});
        append(body, LoadBelowRsp);
        const auto input = image({framelessLeaf({}, body, Ret)});
        Codegen::RedZoneFrameReport report;
        std::vector<Codegen::RedZoneDisplacement> displacements;
        Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, true);
        const auto handled = report.Framed + report.Relocated;
        if (spl) require(handled == 0, "a leaf reading spl through movzbl with a REX prefix was framed, although it uses rsp as a register");
        else require(handled == 1, "a leaf reading ah through movzbl and storing ah to the stack was refused as a register use of rsp");
    }
}

void refusesRelocatingSegmentJumps() {
    for (const auto& jump : std::vector<std::vector<std::uint8_t>>{{0x64, 0xff, 0x20}, {0x65, 0xff, 0x67, 0x10}}) {
        std::vector<std::uint8_t> body = StoreBelowRsp;
        append(body, LoadBelowRsp);
        const auto input = image({framelessLeaf({}, body, jump)});
        Codegen::RedZoneFrameReport report;
        std::vector<Codegen::RedZoneDisplacement> displacements;
        const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, true);
        require(sites.empty() && report.Relocated == 0 && report.NotRelocated.at("segment-prefixed operand, which a later pass rewrites in the original code") == 1, "a leaf jumping through an fs or gs pointer was relocated out of reach of the pass that rewrites it");
    }
}

void refusesRelocatingRipRelativeBranches() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, LoadBelowRsp);
    const std::vector<std::uint8_t> jumpThroughMemory{0xff, 0x25, 0x00, 0x00, 0x00, 0x00};
    const auto input = image({framelessLeaf({}, body, jumpThroughMemory)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, true);
    require(sites.empty() && report.Relocated == 0 && report.NotRelocated.at("rip-relative indirect branch") == 1, "a leaf tail-jumping through a rip-relative pointer was relocated as a direct jump to the pointer");
}

void relocatesFrameLocalsBelowTheSavedRegisterWithADeeperShift() {
    const std::vector<std::uint8_t> framePrologue{0x55, 0x48, 0x89, 0xe5};
    const std::vector<std::uint8_t> leaveRet{0xc9, 0xc3};
    const std::vector<std::uint8_t> storeAtRbpMinus80{0x48, 0x89, 0x7d, 0x80};
    const std::vector<std::uint8_t> loadAtRbpMinus80{0x48, 0x8b, 0x45, 0x80};
    std::vector<std::uint8_t> body = storeAtRbpMinus80;
    append(body, loadAtRbpMinus80);
    const auto input = image({framelessLeaf(framePrologue, body, leaveRet)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, true);
    require(sites.size() == 1 && report.Relocated == 1, "a frame-pointer leaf touching [rbp-0x80] was not relocated");
    const std::vector<std::uint8_t> lowerBy0x90{0x48, 0x8d, 0xa4, 0x24, 0x70, 0xff, 0xff, 0xff};
    require(sites[0].Body.size() >= lowerBy0x90.size() && std::equal(lowerBy0x90.begin(), lowerBy0x90.end(), sites[0].Body.begin()), "the relocated frame leaf does not lower rsp by 0x90, below its saved rbp and the red zone under it");
}

void refusesRelocatingStackReadsOfAPushedRegister() {
    const std::vector<std::uint8_t> framePrologue{0x55, 0x48, 0x89, 0xe5};
    const std::vector<std::uint8_t> leaveRet{0xc9, 0xc3};
    const std::vector<std::uint8_t> spillBelowRbp{0x48, 0x89, 0x7d, 0xf0};
    const std::vector<std::uint8_t> loadSavedRbp{0x48, 0x8b, 0x45, 0x00};
    std::vector<std::uint8_t> body = spillBelowRbp;
    append(body, loadSavedRbp);
    const auto input = image({framelessLeaf(framePrologue, body, leaveRet)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, true);
    require(report.Relocated == 0 && report.NotRelocated.contains("stack operand reaching a pushed register"), "a frame-pointer leaf reading its saved rbp through [rbp] was relocated, where the copy keeps that register one shift lower");
}

void skipsWideningOverBranchTargets() {
    const std::vector<std::uint8_t> loopToStart{0x48, 0x89, 0x7c, 0x24, 0xf0, 0xff, 0xc9, 0x75, 0xf7, 0x48, 0x8b, 0x44, 0x24, 0xf0, 0xc3};
    std::vector<std::uint8_t> jumpToPop = StoreBelowRsp;
    append(jumpToPop, {0x85, 0xff, 0x74, 0x03});
    append(jumpToPop, AddRdxToRax);
    const auto input = image({loopToStart, framelessLeaf(PushRbx, jumpToPop, PopRbxExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(sites.empty() && displacements.empty() && report.RedZoneFunctions == 2, "a leaf with a branch into a widened site was framed");
    require(report.Skipped.at("branch to the start of a widened prologue") == 1, "a leaf without pushes whose loop branches back to its first instruction was not refused");
    require(report.Skipped.at("branch into the instructions before a short exit") == 1, "a short exit that a branch reaches past the add before it was not refused");
}

void skipsBranchesIntoTheInstructionsAfterAShortPrologue() {
    std::vector<std::uint8_t> loopToStore = StoreBelowRsp;
    append(loopToStore, {0xff, 0xc9, 0x75, 0xf7});
    append(loopToStore, LoadBelowRsp);
    const auto input = image({framelessLeaf(PushRbx, loopToStore, PopRbxExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(sites.empty() && displacements.empty() && report.RedZoneFunctions == 1, "a leaf whose loop branches to the store the widened prologue borrows was framed");
    require(report.Skipped.at("branch into the instructions after a short prologue") == 1, "a loop to the instruction after a 1-byte push was not refused with its reason");
}

void widensAShortPrologueThatAllocates() {
    const std::vector<std::uint8_t> allocate{0x48, 0x83, 0xec, 0x08};
    const std::vector<std::uint8_t> freeExit{0x48, 0x83, 0xc4, 0x08, 0xc3};
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, {0x31, 0xc0, 0x48, 0x03, 0x44, 0x24, 0xf0});
    const auto input = image({framelessLeaf(allocate, body, freeExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && report.FramedWithoutFramePointer == 1 && report.WidenedPrologues == 1 && report.WidenedExits == 0 && report.WidenedOperands == 1 && report.MovedOperands == 1 && sites.size() == 2 && report.Skipped.empty(), "a leaf whose 4-byte sub is its whole prologue was not framed by widening the prologue over the store after it");
    std::vector<std::uint8_t> entryBody = allocate;
    append(entryBody, {0x48, 0x8d, 0x64, 0x24, 0xf0, 0x48, 0x89, 0x7c, 0x24, 0x00});
    require(sites[0].Address == Base + 0x40 && sites[0].OriginalBytes.size() == allocate.size() + StoreBelowRsp.size() && sites[0].Body == stubBody(entryBody), "the store after the sub was not moved by the shift after the sub and the lowering lea");
    std::vector<std::uint8_t> exitBody{0x48, 0x8d, 0xa4, 0x24, 0x10, 0x00, 0x00, 0x00};
    append(exitBody, freeExit);
    require(sites[1].OriginalBytes == freeExit && sites[1].Body == stubBody(exitBody), "rsp is not raised by the shift before the add that frees the allocation");
    require(displacements.size() == 1 && displacements[0].Offset == 0x40 + allocate.size() + StoreBelowRsp.size() + 2 + 4 && displacements[0].Bytes == std::vector<std::uint8_t>{0x00}, "the load between the widened prologue and the exit was not moved in place");
}

void widensBothExitsOfALeafWithoutPushes() {
    const auto twoExits = [](const std::uint8_t branch) {
        std::vector<std::uint8_t> bytes = StoreBelowRsp;
        append(bytes, {0x48, 0x89, 0x74, 0x24, 0xf8, 0x48, 0x39, 0xf7, branch, 0x06});
        append(bytes, LoadBelowRsp);
        append(bytes, Ret);
        append(bytes, {0x48, 0x8b, 0x44, 0x24, 0xf8});
        append(bytes, Ret);
        return bytes;
    };
    const auto input = image({twoExits(0x74), twoExits(0x75)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 2 && report.Exits == 4 && report.WidenedPrologues == 2 && report.WidenedExits == 4 && report.WidenedOperands == 6 && report.MovedOperands == 2 && sites.size() == 6 && report.Skipped.empty(), "leaves without pushes that return from two places were not framed with a widened prologue and two widened exits");
    require(sites[0].Body == stubBody({0x48, 0x8d, 0x64, 0x24, 0xf0, 0x48, 0x89, 0x7c, 0x24, 0x00}), "the entry stub does not lower rsp before the store moved by the shift");
    std::vector<std::uint8_t> firstExit{0x48, 0x8b, 0x44, 0x24, 0x00, 0x48, 0x8d, 0xa4, 0x24, 0x10, 0x00, 0x00, 0x00};
    append(firstExit, Ret);
    std::vector<std::uint8_t> secondExit{0x48, 0x8b, 0x44, 0x24, 0x08, 0x48, 0x8d, 0xa4, 0x24, 0x10, 0x00, 0x00, 0x00};
    append(secondExit, Ret);
    require(sites[1].Address == Base + 0x40 + 15 && sites[1].Body == stubBody(firstExit), "the first ret was not widened over the load before it, moved by the shift");
    require(sites[2].Address == Base + 0x40 + 21 && sites[2].Body == stubBody(secondExit), "the ret a branch reaches at its load was not widened over that load, moved by the shift");
    require(displacements[0].Offset == 0x40 + 9 && displacements[0].Bytes == std::vector<std::uint8_t>{0x08}, "the second spill was not moved in place");
}

void widensExitsOverVexOperandsAtRsp() {
    const std::vector<std::uint8_t> andnBelowRsp{0xc4, 0xe2, 0xf0, 0xf2, 0x44, 0x24, 0xf8};
    std::vector<std::uint8_t> body{0x48, 0x89, 0x7c, 0x24, 0xf8};
    append(body, andnBelowRsp);
    const auto input = image({framelessLeaf({}, body, Ret)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && report.WidenedPrologues == 1 && report.WidenedExits == 1 && report.WidenedOperands == 2 && sites.size() == 2 && displacements.empty(), "a leaf whose ret follows a VEX andn below rsp was not framed by widening its exit over the andn");
    require(sites[0].Body == stubBody({0x48, 0x8d, 0x64, 0x24, 0xf0, 0x48, 0x89, 0x7c, 0x24, 0x08}), "the spill was not moved by the shift after rsp is lowered");
    std::vector<std::uint8_t> exitBody{0xc4, 0xe2, 0xf0, 0xf2, 0x44, 0x24, 0x08, 0x48, 0x8d, 0xa4, 0x24, 0x10, 0x00, 0x00, 0x00};
    append(exitBody, Ret);
    require(sites[1].OriginalBytes.size() == andnBelowRsp.size() + Ret.size() && sites[1].Body == stubBody(exitBody), "the VEX andn was not re-encoded with its displacement moved by the shift ahead of raising rsp");
}

void framesFramePointerLeavesThatPushInTheirBody() {
    const std::vector<std::uint8_t> framePrologue{0x55, 0x48, 0x89, 0xe5};
    std::vector<std::uint8_t> body = StoreBelowPushes;
    append(body, {0x53, 0x48, 0x89, 0xf3});
    append(body, LoadBelowPushes);
    append(body, {0x48, 0x01, 0xd8, 0x5b, 0x48, 0x01, 0xd0});
    const auto input = image({framelessLeaf(framePrologue, body, {0x5d, 0xc3})});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && report.FramedWithoutFramePointer == 0 && report.WidenedPrologues == 1 && report.WidenedExits == 1 && report.WidenedOperands == 0 && sites.size() == 2 && displacements.empty() && report.Skipped.empty(), "a frame-pointer leaf that pushes and pops rbx in its body was not framed");
    std::vector<std::uint8_t> entryBody = framePrologue;
    append(entryBody, {0x48, 0x8d, 0x64, 0x24, 0x80});
    append(entryBody, StoreBelowPushes);
    require(sites[0].Body == stubBody(entryBody), "the store through rbp was not copied unchanged after rsp is lowered by the whole red zone");
    require(sites[1].Body == stubBody({0x48, 0x01, 0xd0, 0x48, 0x8d, 0xa4, 0x24, 0x80, 0x00, 0x00, 0x00, 0x5d, 0xc3}), "the add before pop rbp was not copied ahead of raising rsp");
}

void framesAFramePointerLeafPastAnInterruptInTheMiddle() {
    const std::vector<std::uint8_t> framePrologue{0x55, 0x48, 0x89, 0xe5};
    const std::vector<std::uint8_t> popRbpExit{0x5d, 0xc3};
    for (const auto& interrupt : {std::vector<std::uint8_t>{0xcc}, std::vector<std::uint8_t>{0xcd, 0x41}}) {
        std::vector<std::uint8_t> body = StoreBelowPushes;
        append(body, interrupt);
        append(body, LoadBelowPushes);
        const auto input = image({framelessLeaf(framePrologue, body, popRbpExit)});
        Codegen::RedZoneFrameReport report;
        std::vector<Codegen::RedZoneDisplacement> displacements;
        const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
        require(report.Framed == 1 && report.Exits == 1 && sites.size() == 2, "a frame-pointer leaf with an interrupt in the middle was not framed up to its ret");
        std::vector<std::uint8_t> exitBody = LoadBelowPushes;
        append(exitBody, {0x48, 0x8d, 0xa4, 0x24, 0x80, 0x00, 0x00, 0x00});
        append(exitBody, popRbpExit);
        require(sites[1].Body == stubBody(exitBody), "the exit after the interrupt does not raise rsp before popping rbp");
    }
}

void skipsOpcodeEncodedRspUses() {
    const std::vector<std::vector<std::uint8_t>> uses{
        {0x48, 0x0f, 0xcc, 0x48, 0x0f, 0xcc},
        {0x0f, 0xcc, 0x0f, 0xcc},
        {0x4c, 0x0f, 0xcc, 0x4c, 0x0f, 0xcc},
        {0x54, 0x58},
        {0x66, 0x54, 0x66, 0x58},
        {0x40, 0xb4, 0x10},
        {0x66, 0xbc, 0x00, 0x10},
        {0x54, 0x5c},
        {0x48, 0x94, 0x48, 0x94},
        {0xbc, 0x00, 0x10, 0x00, 0x00},
        {0x48, 0xbc, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
    };
    for (const auto& use : uses) {
        auto body = StoreBelowRsp;
        append(body, use);
        const auto input = image({framelessLeaf(FramelessPrologue, body, FramelessExit)});
        Codegen::RedZoneFrameReport report;
        std::vector<Codegen::RedZoneDisplacement> displacements;
        const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
        require(sites.empty() && displacements.empty() && report.Skipped.at("other use of rsp") == 1,
                "an opcode-encoded rsp use was framed");
    }
}

void framesOpcodeEncodedNonStackRegisters() {
    for (const auto& use : std::vector<std::vector<std::uint8_t>>{
             {0x49, 0x0f, 0xcc, 0x49, 0x0f, 0xcc}, {0x41, 0x0f, 0xcc, 0x41, 0x0f, 0xcc},
             {0x49, 0x94, 0x49, 0x94}, {0x41, 0xbc, 0x00, 0x10, 0x00, 0x00}, {0xb4, 0x10}}) {
        auto body = StoreBelowRsp;
        append(body, use);
        const auto input = image({framelessLeaf(FramelessPrologue, body, FramelessExit)});
        Codegen::RedZoneFrameReport report;
        std::vector<Codegen::RedZoneDisplacement> displacements;
        const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
        require(report.Framed == 1 && sites.size() == 2, "an opcode-encoded non-stack register prevented framing");
    }
}

void skipsLeavesThatCopyRsp() {
    std::vector<std::uint8_t> withCmov = StoreBelowRsp;
    append(withCmov, {0x48, 0x0f, 0x45, 0xc4});
    std::vector<std::uint8_t> withShlx = StoreBelowRsp;
    append(withShlx, {0xc4, 0xe2, 0xf1, 0xf7, 0xc4});
    const auto input = image({framelessLeaf(FramelessPrologue, withCmov, FramelessExit), framelessLeaf(FramelessPrologue, withShlx, FramelessExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(sites.empty() && displacements.empty() && report.Skipped.at("other use of rsp") == 2, "a leaf that copies rsp into another register was framed");
}

void tellsPopsWithoutRexFromXop() {
    std::vector<std::uint8_t> popBelowRsp = StoreBelowPushes;
    append(popBelowRsp, {0x52, 0x8f, 0x44, 0x24, 0xf0});
    std::vector<std::uint8_t> popRspWithFramePointer = StoreBelowPushes;
    append(popRspWithFramePointer, {0x52, 0x8f, 0xc4});
    std::vector<std::uint8_t> popRsp = StoreBelowRsp;
    append(popRsp, {0x8f, 0xc4});
    const auto pops = image({leaf(popBelowRsp), leaf(popRspWithFramePointer), framelessLeaf(FramelessPrologue, popRsp, FramelessExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(pops.bytes, pops.segments, pops.functions, {}, report, displacements);
    require(sites.empty() && displacements.empty() && report.RedZoneFunctions == 3, "a pop without REX to an rsp operand or into rsp, read as an XOP prefix, was framed");
    require(report.Skipped.at("other use of rsp") == 3, "a pop without REX to an rsp operand or into rsp was not reported as another use of rsp");

    std::vector<std::uint8_t> xopAtR12 = StoreBelowRsp;
    append(xopAtR12, {0x8f, 0xc8, 0x78, 0xc0, 0x04, 0x24, 0x01});
    std::vector<std::uint8_t> xopBelowRsp = StoreBelowRsp;
    append(xopBelowRsp, {0x8f, 0xe8, 0x78, 0xc0, 0x44, 0x24, 0xf0, 0x01});
    const auto xops = image({framelessLeaf(FramelessPrologue, xopAtR12, FramelessExit), framelessLeaf(FramelessPrologue, xopBelowRsp, FramelessExit)});
    Codegen::RedZoneFrameReport xopReport;
    std::vector<Codegen::RedZoneDisplacement> xopDisplacements;
    const auto xopSites = Codegen::FrameRedZoneFunctions(xops.bytes, xops.segments, xops.functions, {}, xopReport, xopDisplacements);
    require(xopReport.Framed == 2 && xopReport.MovedOperands == 3 && xopReport.OperandStubs == 0 && xopSites.size() == 4, "an XOP operand was not read with the base register extension of its XOP prefix");
}

const std::vector<std::uint8_t> InflatePrologue{0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53, 0x48, 0x83, 0xec, 0x40};
const std::vector<std::uint8_t> InflatePops{0x5b, 0x41, 0x5c, 0x41, 0x5d, 0x41, 0x5e, 0x41, 0x5f, 0x5d, 0xc3};
const std::vector<std::uint8_t> InflateFree{0x48, 0x83, 0xc4, 0x40};

std::vector<std::uint8_t> inflateExit() {
    std::vector<std::uint8_t> bytes = InflateFree;
    append(bytes, InflatePops);
    return bytes;
}

std::vector<std::uint8_t> inflateBody() {
    return {
        0x48, 0x89, 0x7c, 0x24, 0xe0,
        0x48, 0x89, 0x7c, 0x24, 0x00,
        0x48, 0x89, 0x74, 0x24, 0x08,
        0x48, 0x89, 0x54, 0x24, 0x38,
        0xb9, 0x04, 0x00, 0x00, 0x00,
        0x31, 0xc0,
        0x48, 0x03, 0x44, 0x24, 0x08,
        0x48, 0x03, 0x44, 0x24, 0xe0,
        0x48, 0x03, 0x44, 0x24, 0x00,
        0xff, 0xc9,
        0x75, 0xed,
        0x48, 0x8b, 0x54, 0x24, 0x38,
    };
}

std::vector<std::uint8_t> inflateCompareBody(const std::vector<std::uint8_t>& prior, const std::uint8_t back) {
    std::vector<std::uint8_t> bytes{
        0x48, 0x89, 0x7c, 0x24, 0xe0,
        0x48, 0x89, 0x7c, 0x24, 0x00,
        0xb9, 0x04, 0x00, 0x00, 0x00,
        0x31, 0xc0,
        0x48, 0x03, 0x44, 0x24, 0xe0,
    };
    append(bytes, prior);
    append(bytes, {0x48, 0x39, 0x3c, 0x24, 0x75, 0x03, 0x48, 0x01, 0xf0, 0xff, 0xc9, 0x75, back});
    return bytes;
}

const std::vector<std::uint8_t> AddRdiToR8{0x49, 0x01, 0xf8};
const std::vector<std::uint8_t> CompareRdiAtRspShifted{0x48, 0x39, 0x7c, 0x24, 0x20};

void stubsShortOperandsAtRspBeforeABranchWithTheInstructionsBeforeThem() {
    const auto withAdd = inflateCompareBody(AddRdiToR8, 0xeb);
    std::vector<std::uint8_t> withLoad{
        0x48, 0x89, 0x7c, 0x24, 0xe0,
        0x48, 0x89, 0x7c, 0x24, 0x00,
        0xb9, 0x04, 0x00, 0x00, 0x00,
        0x31, 0xc0,
        0x48, 0x03, 0x44, 0x24, 0xe0,
        0x48, 0x39, 0x3c, 0x24, 0x75, 0x03, 0x48, 0x01, 0xf0, 0xff, 0xc9, 0x75, 0xee,
    };
    const auto input = image({framelessLeaf(InflatePrologue, withAdd, inflateExit()), framelessLeaf(InflatePrologue, withLoad, inflateExit())});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 2 && report.OperandStubs == 2 && report.StubbedOperands == 3 && report.MovedOperands == 5 && sites.size() == 6 && report.Skipped.empty(), "inflate_fast's 4-byte cmp at rsp between an instruction and a branch was not framed with a stub over the instruction before it");
    const auto add = input.functions[0].Begin + InflatePrologue.size() + 22;
    require(sites[2].Address == add && sites[2].Length == AddRdiToR8.size() + 4, "the stub site does not start at the add before the cmp at rsp");
    std::vector<std::uint8_t> addBody = AddRdiToR8;
    append(addBody, CompareRdiAtRspShifted);
    require(sites[2].Body == stubBody(addBody), "the add was not copied ahead of the cmp re-encoded with a displacement of the shift");
    const auto load = input.functions[1].Begin + InflatePrologue.size() + 17;
    require(sites[5].Address == load && sites[5].Length == 9, "the stub site does not start at the load before the cmp at rsp");
    std::vector<std::uint8_t> loadBody{0x48, 0x03, 0x44, 0x24, 0x00};
    append(loadBody, CompareRdiAtRspShifted);
    require(sites[5].Body == stubBody(loadBody), "the load before the cmp, itself an rsp operand, was not moved by the shift in the stub");
    for (const auto& displacement : displacements) {
        const auto at = Base + displacement.Offset;
        require((at < sites[2].Address || at >= sites[2].Address + sites[2].Length) && (at < sites[5].Address || at >= sites[5].Address + sites[5].Length), "an rsp operand inside a stub site was also moved in place");
    }
}

void skipsShortOperandsAtRspWhoseWidenedStubCoversABranchTarget() {
    std::vector<std::uint8_t> body{
        0x48, 0x89, 0x7c, 0x24, 0xe0,
        0x48, 0x89, 0x7c, 0x24, 0x00,
        0xb9, 0x04, 0x00, 0x00, 0x00,
        0x31, 0xc0,
    };
    append(body, AddRdiToR8);
    append(body, {0x48, 0x39, 0x3c, 0x24, 0x75, 0x03, 0x48, 0x01, 0xf0, 0xff, 0xc9, 0x75, 0xf3});
    const auto input = image({framelessLeaf(InflatePrologue, body, inflateExit())});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(sites.empty() && displacements.empty() && report.RedZoneFunctions == 1 && report.Skipped.at("rsp operand that cannot move and has no room for a stub") == 1, "a cmp at rsp whose loop branches back to it was framed with a stub that starts at the add before it");
}

void framesLeavesThatAllocateBelowTheirPushes() {
    const auto body = inflateBody();
    const auto input = image({framelessLeaf(InflatePrologue, body, inflateExit())});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.RedZoneFunctions == 1 && report.Framed == 1 && report.FramedWithoutFramePointer == 1 && report.Exits == 1 && sites.size() == 2, "a leaf that allocates with sub after its pushes and spills below its allocation was not framed");
    const auto& entry = sites[0];
    require(entry.Address == Base + 0x40 && entry.OriginalBytes == InflatePrologue, "the prologue site does not cover the pushes and the sub");
    std::vector<std::uint8_t> entryBody = InflatePrologue;
    append(entryBody, {0x48, 0x8d, 0x64, 0x24, 0xe0, 0xe9, 0, 0, 0, 0});
    require(entry.Body == entryBody, "the prologue stub does not lower rsp by 0x20 after the sub");
    const auto& exit = sites[1];
    require(exit.Address == Base + 0x40 + InflatePrologue.size() + body.size() && exit.OriginalBytes == inflateExit(), "the exit site does not cover the add, the pops and the ret");
    std::vector<std::uint8_t> exitBody{0x48, 0x8d, 0xa4, 0x24, 0x20, 0, 0, 0};
    append(exitBody, inflateExit());
    append(exitBody, {0xe9, 0, 0, 0, 0});
    require(exit.Body == exitBody, "the exit stub does not raise rsp by 0x20 before the add");
    const std::vector<std::uint8_t> moved{0x00, 0x20, 0x28, 0x58, 0x28, 0x00, 0x20, 0x58};
    require(displacements.size() == moved.size() && report.MovedOperands == moved.size(), "not every rsp operand of the allocating leaf was moved");
    for (std::size_t index = 0; index < moved.size(); ++index)
        require(displacements[index].Bytes == std::vector<std::uint8_t>{moved[index]}, "an rsp operand of the allocating leaf was not moved by 0x20 from the post-sub rsp");
    require(displacements[0].Offset == 0x40 + InflatePrologue.size() + 4, "the spill below the allocation was not the first operand moved");
}

void framesLeavesThatAllocateWithLeaOrALargeSub() {
    const std::vector<std::uint8_t> leaPrologue{0x53, 0x41, 0x56, 0x48, 0x8d, 0x64, 0x24, 0xc0};
    const std::vector<std::uint8_t> leaExit{0x48, 0x8d, 0x64, 0x24, 0x40, 0x41, 0x5e, 0x5b, 0xc3};
    const std::vector<std::uint8_t> largePrologue{0x53, 0x48, 0x81, 0xec, 0x00, 0x01, 0x00, 0x00};
    const std::vector<std::uint8_t> largeExit{0x48, 0x81, 0xc4, 0x00, 0x01, 0x00, 0x00, 0x5b, 0xc3};
    std::vector<std::uint8_t> largeBody = StoreBelowRsp;
    append(largeBody, {0x48, 0x8b, 0x84, 0x24, 0x80, 0x00, 0x00, 0x00});
    const auto input = image({framelessLeaf(leaPrologue, StoreBelowRsp, leaExit), framelessLeaf(largePrologue, largeBody, largeExit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 2 && sites.size() == 4 && displacements.size() == 3, "leaves that allocate with lea or a 32-bit sub were not framed");
    require(sites[0].OriginalBytes == leaPrologue && sites[1].OriginalBytes == leaExit, "the lea allocation and free are not part of the prologue and exit sites");
    require(sites[2].OriginalBytes == largePrologue && sites[3].OriginalBytes == largeExit, "the 32-bit sub and add are not part of the prologue and exit sites");
    require(displacements[2].Bytes == std::vector<std::uint8_t>{0x90, 0x00, 0x00, 0x00}, "the 32-bit displacement into the allocation was not moved by the shift");
}

void skipsAllocatingLeavesWithoutAMatchingFree() {
    const std::vector<std::uint8_t> otherFree{0x48, 0x83, 0xc4, 0x30};
    std::vector<std::uint8_t> wrongFree = otherFree;
    append(wrongFree, InflatePops);
    std::vector<std::uint8_t> moreRsp = StoreBelowRsp;
    append(moreRsp, {0x48, 0x83, 0xec, 0x08});
    const auto input = image({framelessLeaf(InflatePrologue, StoreBelowRsp, InflatePops), framelessLeaf(InflatePrologue, StoreBelowRsp, wrongFree), framelessLeaf(InflatePrologue, moreRsp, inflateExit())});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(sites.empty() && displacements.empty() && report.RedZoneFunctions == 3, "an allocating leaf without a matching free, or with more rsp arithmetic, was framed");
    require(report.Skipped.at("exit does not free the prologue's allocation") == 1, "an exit that does not free the allocation was not reported with its own reason");
    require(report.Skipped.at("other use of rsp") == 2, "an add of another size before the pops, or more rsp arithmetic in the body, was not reported as another use of rsp");
}

void skipsLeavesWithoutFramePointerThatPushOrPop() {
    const std::vector<std::vector<std::uint8_t>> moves{
        {0x50, 0x48, 0x8b, 0x1c, 0x24, 0x58},
        {0x9c, 0x48, 0x83, 0x24, 0x24, 0xfe, 0x9d},
        {0x6a, 0x01, 0x48, 0x8b, 0x44, 0x24, 0x00, 0x58},
        {0xff, 0x74, 0x24, 0x08, 0x8f, 0x04, 0x24},
        {0x41, 0x50, 0x41, 0x58},
        {0x66, 0x50, 0x66, 0x58},
        {0x0f, 0xa8, 0x0f, 0xa9},
    };
    std::vector<std::vector<std::uint8_t>> functions;
    for (const auto& move : moves) {
        auto body = StoreBelowRsp;
        append(body, move);
        functions.push_back(framelessLeaf(FramelessPrologue, body, FramelessExit));
    }
    auto withFramePointer = StoreBelowPushes;
    append(withFramePointer, {0x52, 0x58});
    functions.push_back(leaf(withFramePointer));
    const auto input = image(functions);
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.RedZoneFunctions == functions.size() && report.FramedWithoutFramePointer == 0 && displacements.empty(), "a leaf without a frame pointer that pushes or pops between its prologue and its exits was framed, so its rsp operands after a push were moved past the pushed slot");
    require(report.Skipped.at("push or pop inside the body") == moves.size(), "a leaf without a frame pointer that pushes or pops between its prologue and its exits was not reported with its reason");
    require(report.Framed == 1 && sites.size() == 2, "a leaf with a frame pointer, whose rsp operands are refused anyway, was not framed because it pushes and pops");
}

Image calledThenUncalled(const std::vector<std::uint8_t>& called, const std::vector<std::uint8_t>& uncalled) {
    Image result;
    result.bytes = callTo(0, 0x40);
    result.bytes.push_back(0xc3);
    result.bytes = padTo(result.bytes, 0x40);
    append(result.bytes, called);
    result.bytes.resize(0x60, 0x90);
    append(result.bytes, uncalled);
    result.bytes = padTo(result.bytes, 0x80);
    result.segments.push_back({1, 5, 0, Base, Base, result.bytes.size(), result.bytes.size(), 16});
    result.functions.push_back({Base + 0x40, Base + 0x40 + called.size()});
    result.functions.push_back({Base + 0x60, Base + 0x60 + uncalled.size()});
    return result;
}

void refusesRelocatingLeavesEnteredMidwayFromElsewhere() {
    std::vector<std::uint8_t> straight = StoreBelowRsp;
    append(straight, {0x50, 0x59});
    append(straight, LoadBelowRsp);
    std::vector<std::uint8_t> loop = straight;
    append(loop, {0x75, 0xf9});
    for (const auto& body : {straight, loop}) {
        const auto alone = image({framelessLeaf({}, body, Ret)});
        Codegen::RedZoneFrameReport report;
        std::vector<Codegen::RedZoneDisplacement> displacements;
        Codegen::FrameRedZoneFunctions(alone.bytes, alone.segments, alone.functions, {}, report, displacements, {}, true);
        require(report.Relocated == 1, "the leaf was not relocated without a jump or call into its body");
        for (const std::uint8_t opcode : {std::uint8_t{0xe8}, std::uint8_t{0xe9}}) {
            const auto input = calledThenUncalled({0x31, 0xc0, opcode, 0x20, 0x00, 0x00, 0x00, 0xc3}, framelessLeaf({}, body, Ret));
            report = {};
            const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, true);
            require(sites.empty() && report.Relocated == 0, "a leaf another function jumps or calls into past its entry was relocated, so that entry still ran the original code unframed");
            require(report.NotRelocated.at("branch or call from elsewhere into the body") == 1, "the jump or call into the leaf's body was not reported as the reason relocation was refused");
        }
    }
}

void refusesRelocatingSixteenBitPushesAndPops() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, {0x66, 0x50, 0x66, 0x58});
    append(body, LoadBelowRsp);
    const auto input = image({framelessLeaf({}, body, Ret)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, true);
    require(sites.empty() && report.Relocated == 0 && report.NotRelocated.at("pushes or pops 16 bits") == 1, "a leaf pushing and popping 16 bits was relocated with 8-byte slots");
}

void framesEachFunctionFromItsOwnFde() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, LoadBelowRsp);
    const auto input = calledThenUncalled(framelessLeaf(FramelessPrologue, body, FramelessExit), framelessLeaf(FramelessPrologue, StoreBelowRsp, FramelessExit));
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Functions == 2 && report.Framed == 2 && report.Exits == 2 && sites.size() == 4 && displacements.size() == 3, "two adjacent functions were not framed each by its own FDE");
    require(sites[0].Address < Base + 0x60 && sites[1].Address + sites[1].Length <= Base + 0x60 && displacements[0].Offset < 0x60 && displacements[1].Offset < 0x60, "the first function's frame runs past its FDE end");
    require(sites[2].Address == Base + 0x60 && sites[2].OriginalBytes == FramelessPrologue && displacements[2].Offset > 0x60, "the function reached without a call was not framed from its own FDE start");
}

void framesATailCallPastTheFdeEndAsAnExit() {
    std::vector<std::uint8_t> called = FramelessPrologue;
    append(called, StoreBelowRsp);
    append(called, {0x85, 0xff, 0x75, 0x06});
    append(called, FramelessExit);
    append(called, {0x41, 0x5f, 0x41, 0x5e, 0x5b, 0xe9, 0x02, 0x00, 0x00, 0x00});
    const auto input = calledThenUncalled(called, framelessLeaf(FramelessPrologue, StoreBelowRsp, FramelessExit));
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Skipped.empty() && report.Framed == 2 && report.Exits == 3, "the tail call past the FDE end was not framed as an exit of its function");
    require(std::any_of(sites.begin(), sites.end(), [](const Codegen::TrampolineSite& site) { return site.Address == Base + 0x60 && site.Relocations.empty(); }), "the tail-called function was not framed from its own FDE start");
    require(std::any_of(sites.begin(), sites.end(), [](const Codegen::TrampolineSite& site) { return site.Relocations.size() == 1 && site.Address + static_cast<std::uint64_t>(site.Relocations[0].SiteTarget) == Base + 0x60; }), "the tail call exit stub does not jump to the tail-called function");
}

void skipsLeavesEnteredMidwayFromAnotherFunction() {
    std::vector<std::uint8_t> body = StoreBelowRsp;
    append(body, LoadBelowRsp);
    const auto input = calledThenUncalled({0x31, 0xc0, 0xe9, 0x23, 0x00, 0x00, 0x00}, framelessLeaf(FramelessPrologue, body, FramelessExit));
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(sites.empty() && displacements.empty() && report.Framed == 0, "a leaf another function jumps into past its prologue was framed");
    require(report.Skipped.at("branch from another function into the body") == 1, "the jump from another function into the leaf's body was not reported");
}

void rejectsAShortFdeWhoseTailJmpIsCut() {
    std::vector<std::uint8_t> called = FramelessPrologue;
    append(called, StoreBelowRsp);
    append(called, {0x85, 0xff, 0x75, 0x06});
    append(called, FramelessExit);
    append(called, {0x41, 0x5f, 0x41, 0x5e, 0x5b, 0xe9});
    const auto disp = static_cast<std::uint32_t>(0x60 - static_cast<std::int32_t>(0x40 + called.size() + 4));
    for (int index = 0; index < 4; ++index) called.push_back(static_cast<std::uint8_t>(disp >> (index * 8)));
    auto input = calledThenUncalled(called, framelessLeaf(FramelessPrologue, StoreBelowRsp, FramelessExit));
    input.functions[0].End -= 3;
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    try {
        static_cast<void>(Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements));
    } catch (const std::exception& error) {
        require(std::string(error.what()).find("Cannot decode instruction") != std::string::npos, std::string("an FDE ending inside its tail jmp failed with another error: ") + error.what());
        return;
    }
    throw std::runtime_error("an FDE ending inside its tail jmp decoded past its declared range");
}

void rejectsAnInstructionThatOverrunsTheNextFunction() {
    auto input = image({std::vector<std::uint8_t>(0x20, 0x90), {0xc3}});
    std::copy(FramelessPrologue.begin(), FramelessPrologue.end(), input.bytes.begin() + 0x40);
    std::copy(StoreBelowRsp.begin(), StoreBelowRsp.end(), input.bytes.begin() + 0x45);
    std::copy(FramelessExit.begin(), FramelessExit.end(), input.bytes.begin() + 0x4a);
    std::fill(input.bytes.begin() + 0x60, input.bytes.begin() + 0x6e, std::uint8_t{0x90});
    const std::vector<std::uint8_t> jump{0xe9, 0, 0, 0, 0};
    std::copy(jump.begin(), jump.end(), input.bytes.begin() + 0x6e);
    input.bytes[0x73] = 0xc3;
    input.functions[0].End = Base + 0x70;
    input.functions[1] = {Base + 0x70, Base + 0x74};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    try {
        static_cast<void>(Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements));
    } catch (const std::exception& error) {
        require(std::string(error.what()).find("Cannot decode instruction") != std::string::npos, std::string("an instruction overrunning the next function failed with another error: ") + error.what());
        return;
    }
    throw std::runtime_error("an instruction overrunning the next function decoded past its declared range");
}

void rejectsAFunctionWithANonTerminatorCrossing() {
    auto input = image({std::vector<std::uint8_t>(0x10, 0x90), {0xc3}});
    std::copy(FramelessPrologue.begin(), FramelessPrologue.end(), input.bytes.begin() + 0x40);
    std::copy(StoreBelowRsp.begin(), StoreBelowRsp.end(), input.bytes.begin() + 0x45);
    const std::vector<std::uint8_t> nopBody{0x31, 0xc0, 0x90};
    std::copy(nopBody.begin(), nopBody.end(), input.bytes.begin() + 0x4a);
    std::copy(LoadBelowRsp.begin(), LoadBelowRsp.end(), input.bytes.begin() + 0x4d);
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    try {
        static_cast<void>(Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements));
    } catch (const std::exception& error) {
        require(std::string(error.what()).find("Cannot decode instruction") != std::string::npos, std::string("a crossing non-terminator failed with another error: ") + error.what());
        return;
    }
    throw std::runtime_error("a function with a crossing non-terminator decoded past its declared range");
}

void skipsATerminatorThatNeedsBytesPastTheSegmentEnd() {
    const std::vector<std::uint8_t> function{0x48, 0x89, 0x7c, 0x24, 0xb0, 0xeb};
    auto input = image({function});
    input.bytes[0x3f] = 0xe8;
    input.functions[0] = {Base + 0x40, Base + 0x46};
    input.segments[0].FileSize = 0x46;
    input.segments[0].MemorySize = 0x46;
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 0, "a function whose last instruction needs bytes past the segment was framed");
    require(report.Skipped.size() == 1 && report.Skipped.at("instruction crosses the segment end") == 1, "the truncated terminator was not skipped as past the segment");
    require(sites.empty(), "the truncated terminator produced frame sites");
}

void framesALeafAfterAJumpWithoutInt3FromItsOwnFde() {
    std::vector<std::uint8_t> first = FramelessPrologue;
    append(first, StoreBelowRsp);
    append(first, {0x31, 0xc0, 0xeb, 0x06});
    append(first, FramelessExit);
    append(first, {0x48, 0x3b, 0x44, 0x24, 0xf0, 0x73, 0xf3, 0x48, 0xff, 0xc0, 0xeb, 0xf4});
    require(first.size() == 0x20, "the first leaf must end where the second starts");
    std::vector<std::uint8_t> second = StoreBelowRsp;
    append(second, LoadBelowRsp);
    const auto input = calledThenUncalled(first, framelessLeaf(FramelessPrologue, second, FramelessExit));
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 2 && report.Exits == 2 && sites.size() == 4 && displacements.size() == 4, "a leaf right after a jmp without int3 padding was not framed on its own");
    require(sites[1].Address + sites[1].Length <= Base + 0x60 && displacements[1].Offset < 0x60, "the leaf ending in a jmp took the next leaf into its body");
    require(sites[2].Address == Base + 0x60 && sites[2].OriginalBytes == FramelessPrologue && displacements[2].Offset > 0x60, "the leaf after the jmp was not framed from its own FDE start");
}

void keepsColdBlocksAfterARetInsideTheFde() {
    std::vector<std::uint8_t> leaf = FramelessPrologue;
    append(leaf, StoreBelowRsp);
    append(leaf, {0x85, 0xff, 0x74, 0x12});
    append(leaf, LoadBelowRsp);
    append(leaf, FramelessExit);
    append(leaf, {0x0f, 0x1f, 0x80, 0x00, 0x00, 0x00, 0x00});
    append(leaf, {0x48, 0x8b, 0x54, 0x24, 0xf0});
    append(leaf, FramelessExit);
    const auto input = image({leaf});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && report.Exits == 2 && sites.size() == 3, "the exit of a cold block after the ret inside the FDE was not framed");
    require(displacements.size() == 3 && displacements[2].Offset == 0x40 + 0x20 + 4 && displacements[2].Bytes == std::vector<std::uint8_t>{0x00}, "the rsp operand of a cold block after the ret inside the FDE was not moved");
}

void keepsLoopsAlignedAfterAJump() {
    std::vector<std::uint8_t> loop = FramelessPrologue;
    append(loop, StoreBelowRsp);
    append(loop, {0x31, 0xc0, 0xeb, 0x04, 0x66, 0x90, 0xff, 0xc0, 0x3b, 0x44, 0x24, 0xf0, 0x72, 0xf8});
    append(loop, FramelessExit);
    const auto input = image({loop});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && sites.size() == 2 && displacements.size() == 2, "a leaf whose loop header is aligned after a jump was not framed");
}

void leavesOtherFunctions() {
    std::vector<std::uint8_t> afterCall = Prologue;
    append(afterCall, {0xff, 0xd0});
    append(afterCall, StoreBelowPushes);
    append(afterCall, Exit);
    const auto input = image({leaf(LoadAbovePushes), afterCall});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(sites.empty() && report.RedZoneFunctions == 0, "a leaf without red-zone use, or a function using the red zone only after a call, was framed");

    std::vector<std::uint8_t> beforeCall = Prologue;
    append(beforeCall, StoreBelowPushes);
    append(beforeCall, LoadBelowPushes);
    append(beforeCall, {0xff, 0xd0});
    append(beforeCall, Exit);
    const auto framed = image({beforeCall});
    Codegen::RedZoneFrameReport framedReport;
    std::vector<Codegen::RedZoneDisplacement> framedDisplacements;
    const auto framedSites = Codegen::FrameRedZoneFunctions(framed.bytes, framed.segments, framed.functions, {}, framedReport, framedDisplacements);
    require(framedReport.RedZoneFunctions == 1 && framedReport.Framed == 1 && framedReport.FramedWithCalls == 1 && framedSites.size() == 2 && framedReport.Skipped.empty(),
            "a frame-pointer function using the red zone before its first call was not framed");

    std::vector<std::uint8_t> leaBeforeCall = Prologue;
    append(leaBeforeCall, {0x48, 0x8d, 0x45, 0xe0, 0xff, 0xd0});
    append(leaBeforeCall, Exit);
    const auto addressed = image({leaBeforeCall});
    Codegen::RedZoneFrameReport addressedReport;
    std::vector<Codegen::RedZoneDisplacement> addressedDisplacements;
    const auto addressedSites = Codegen::FrameRedZoneFunctions(addressed.bytes, addressed.segments, addressed.functions, {}, addressedReport, addressedDisplacements);
    require(addressedSites.empty() && addressedReport.RedZoneFunctions == 0, "a function taking an address below its frame before a call was framed");

    std::vector<std::uint8_t> framelessBeforeCall = FramelessPrologue;
    append(framelessBeforeCall, StoreBelowRsp);
    append(framelessBeforeCall, LoadBelowRsp);
    append(framelessBeforeCall, {0xff, 0xd0});
    append(framelessBeforeCall, FramelessExit);
    const auto frameless = image({framelessBeforeCall});
    Codegen::RedZoneFrameReport framelessReport;
    std::vector<Codegen::RedZoneDisplacement> framelessDisplacements;
    const auto framelessSites = Codegen::FrameRedZoneFunctions(frameless.bytes, frameless.segments, frameless.functions, {}, framelessReport, framelessDisplacements);
    require(framelessSites.empty() && framelessReport.RedZoneFunctions == 1 && framelessReport.Framed == 0 && framelessReport.Skipped.at("function with calls keeps values below rsp without a frame pointer") == 1,
            "a frameless function using the red zone before a call was not skipped");
}

void ignoresFramePointerLeavesInsideTheirAllocation() {
    const std::vector<std::uint8_t> prologue{0x55, 0x48, 0x89, 0xe5, 0x53, 0x48, 0x83, 0xec, 0x10};
    const std::vector<std::uint8_t> body{0x89, 0x7d, 0xec, 0x8b, 0x45, 0xec, 0x85, 0xc0, 0x75, 0x0b};
    const std::vector<std::uint8_t> tailCall{0x48, 0x83, 0xc4, 0x10, 0x5b, 0x5d, 0xe9, 0x00, 0x01, 0x00, 0x00};
    const std::vector<std::uint8_t> exit{0x48, 0x83, 0xc4, 0x10, 0x5b, 0x5d, 0xc3};
    std::vector<std::uint8_t> inside = body;
    append(inside, tailCall);
    std::vector<std::uint8_t> early{0x89, 0x7d, 0xec, 0x48, 0x83, 0xc4, 0x10, 0x8b, 0x45, 0xec, 0x48, 0x83, 0xec, 0x10};
    const auto input = image({framelessLeaf(prologue, inside, exit), framelessLeaf(prologue, early, exit)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.RedZoneFunctions == 1, "a frame-pointer leaf whose slots lie in its allocation was counted as using the red zone, or one freeing it early was not");
}

const std::vector<std::uint8_t> ReciprocalPackedSingles{0xc5, 0xf8, 0x53, 0xc1};
const std::vector<std::uint8_t> VexStoreBelowRsp{0xc5, 0xf8, 0x11, 0x44, 0x24, 0xe0};
const std::vector<std::uint8_t> VexLoadFarAboveRsp{0xc5, 0xf8, 0x10, 0x54, 0x24, 0x50};
const std::vector<std::uint8_t> StoreDeeperBelowRsp{0x48, 0x89, 0x7c, 0x24, 0xc0};

struct Converted {
    Image input;
    Codegen::ConvertResult result;
};

Converted convertedImage(const std::vector<std::vector<std::uint8_t>>& functions) {
    Converted converted;
    converted.input = image(functions);
    converted.result = Codegen::MakeAmd64OnlyConverter()->Convert(converted.input.bytes, converted.input.segments);
    require(converted.result.Bytes == converted.input.bytes, "the Intel conversion changed the image before its stubs were patched");
    return converted;
}

void framesLeavesWhoseOperandsAStubTookFromTheInstructionsAfterALoweredOne() {
    std::vector<std::uint8_t> body = ReciprocalPackedSingles;
    append(body, VexStoreBelowRsp);
    append(body, LoadBelowRsp);
    const auto converted = convertedImage({framelessLeaf(FramelessPrologue, body, FramelessExit)});
    require(converted.result.Trampolines.size() == 1 && converted.result.Trampolines[0].Length == ReciprocalPackedSingles.size() + VexStoreBelowRsp.size(),
            "the reciprocal did not take in the store after it");
    const auto lowered = converted.result.Trampolines[0];
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(converted.input.bytes, converted.input.segments, converted.input.functions, converted.result.Trampolines, report, displacements);
    require(report.Skipped.empty() && report.Framed == 1 && report.RedZoneFunctions == 1, "a leaf whose operand a stub took in was not framed");
    require(sites.size() == 2 && report.EditedStubs == 1 && report.SiteEdits.size() == 1, "the framed leaf did not edit the stub that took its operand in");
    const auto& edit = report.SiteEdits[0];
    require(edit.Site == 0 && edit.Bytes == std::vector<std::uint8_t>{0x00} && edit.BodyOffset + 1 == lowered.ReturnBranchOffset,
            "the edit does not move the displacement of the store inside the stub");
    auto sitesAfter = converted.result.Trampolines;
    Codegen::ApplyRedZoneSiteEdits(sitesAfter, report.SiteEdits);
    auto expected = lowered.Body;
    expected[edit.BodyOffset] = 0x00;
    require(sitesAfter[0].Body == expected && sitesAfter[0].Body != lowered.Body, "applying the edit changed more than the displacement");
    require(displacements.size() == 1 && displacements[0].Bytes == std::vector<std::uint8_t>{0x10}, "the load outside the stub was not moved in place");
    for (const auto& site : sites)
        for (const auto& taken : converted.result.Trampolines)
            require(site.Address + site.Length <= taken.Address || taken.Address + taken.Length <= site.Address, "a framed site overlaps the stub");
}

void widensTheLastOperandInAStubWithoutMovingItsLiterals() {
    std::vector<std::uint8_t> body = StoreDeeperBelowRsp;
    append(body, ReciprocalPackedSingles);
    append(body, VexLoadFarAboveRsp);
    append(body, LoadBelowRsp);
    const auto function = framelessLeaf(FramelessPrologue, body, FramelessExit);
    auto converted = convertedImage({leaf(StoreBelowPushes), function});
    require(converted.result.Trampolines.size() == 1, "the reciprocal was not lowered into a stub");
    const auto lowered = converted.result.Trampolines[0];
    const auto instructionStart = lowered.ReturnBranchOffset - VexLoadFarAboveRsp.size();
    const auto padding = lowered.ReturnBranchOffset + 5;
    const std::vector<std::uint8_t> widenedLoad{0xc5, 0xf8, 0x10, 0x94, 0x24, 0x90, 0x00, 0x00, 0x00};
    const auto growth = widenedLoad.size() - VexLoadFarAboveRsp.size();

    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(converted.input.bytes, converted.input.segments, converted.input.functions, converted.result.Trampolines, report, displacements);
    require(report.Framed == 2 && report.RedZoneFunctions == 2 && report.Skipped.empty(), "the leaf with the widened stub operand was not framed");
    require(sites.size() == 4 && report.SiteEdits.size() == 1 && report.EditedStubs == 1, "the two leaves did not produce the expected set of stubs and edits");
    const auto& edit = report.SiteEdits[0];
    require(edit.Site == 0 && edit.BodyOffset == instructionStart && edit.ReplacedLength == VexLoadFarAboveRsp.size() && edit.Bytes == widenedLoad,
            "the stub edit did not widen the copied load correctly");
    auto sitesAfter = converted.result.Trampolines;
    Codegen::ApplyRedZoneSiteEdits(sitesAfter, report.SiteEdits);
    auto expected = lowered.Body;
    if (padding == expected.size()) expected.resize(expected.size() + growth, 0);
    std::copy(widenedLoad.begin(), widenedLoad.end(), expected.begin() + static_cast<std::ptrdiff_t>(instructionStart));
    std::copy_n(lowered.Body.begin() + static_cast<std::ptrdiff_t>(lowered.ReturnBranchOffset), 5,
                expected.begin() + static_cast<std::ptrdiff_t>(lowered.ReturnBranchOffset + growth));
    require(sitesAfter[0].Body == expected && sitesAfter[0].ReturnBranchOffset == lowered.ReturnBranchOffset + growth,
            "the widened load did not advance the return jump cleanly");

    const auto rejectsWithoutEditing = [&](const std::vector<Codegen::RedZoneSiteEdit>& invalid) {
        auto original = converted.result.Trampolines;
        try {
            Codegen::ApplyRedZoneSiteEdits(original, invalid);
        } catch (const Codegen::CodegenException&) {
            require(original[0].Body == lowered.Body && original[0].ReturnBranchOffset == lowered.ReturnBranchOffset, "a rejected edit batch changed the stub");
            return;
        }
        throw std::runtime_error("an invalid stub edit batch was accepted");
    };
    rejectsWithoutEditing({edit, {1, 0, {0x90}}});
    rejectsWithoutEditing({edit, {0, instructionStart + 1, {0x90}}});

    auto withLiterals = converted.result.Trampolines;
    if (padding == withLiterals[0].Body.size()) {
        const auto align = Codegen::Amd64OnlySubstitutionTable::kStubAlignment;
        const auto targetRem = align - std::max<std::size_t>(growth, 4);
        const auto curRem = (withLiterals[0].ReturnBranchOffset + 5) % align;
        const auto shift = (targetRem + align - curRem) % align;
        if (shift != 0) {
            withLiterals[0].Body.insert(withLiterals[0].Body.begin(), shift, std::uint8_t{0x90});
            withLiterals[0].ReturnBranchOffset += shift;
            for (auto& reloc : withLiterals[0].Relocations) {
                reloc.DisplacementOffset += shift;
                reloc.InstructionEnd += shift;
            }
        }
        const auto padBytes = (align - (withLiterals[0].ReturnBranchOffset + 5) % align) % align;
        withLiterals[0].Body.insert(withLiterals[0].Body.end(), padBytes, Codegen::Amd64OnlySubstitutionTable::kTrapFill);
        withLiterals[0].Body.insert(withLiterals[0].Body.end(), 16, std::uint8_t{0x5a});
    }
    const auto literalPadding = withLiterals[0].ReturnBranchOffset + 5;
    const auto literalStart = withLiterals[0].Body.size() - 16;
    Codegen::RedZoneFrameReport literalReport;
    displacements.clear();
    const auto literalSites = Codegen::FrameRedZoneFunctions(converted.input.bytes, converted.input.segments, converted.input.functions, withLiterals, literalReport, displacements);
    require(literalReport.Framed == 2 && literalReport.SiteEdits.size() == 1 && literalSites.size() == 4, "a stub with enough padding before literals was not widened");
    auto literalsAfter = withLiterals;
    Codegen::ApplyRedZoneSiteEdits(literalsAfter, literalReport.SiteEdits);
    require(literalsAfter[0].Body.size() == withLiterals[0].Body.size() &&
            std::equal(withLiterals[0].Body.begin() + static_cast<std::ptrdiff_t>(literalStart), withLiterals[0].Body.end(),
                       literalsAfter[0].Body.begin() + static_cast<std::ptrdiff_t>(literalStart)),
            "widening into stub padding moved the trailing literal pool");

    withLiterals[0].Body[literalPadding] = 0x90;
    Codegen::RedZoneFrameReport blocked;
    displacements.clear();
    const auto blockedSites = Codegen::FrameRedZoneFunctions(converted.input.bytes, converted.input.segments, converted.input.functions, withLiterals, blocked, displacements);
    require(blocked.Framed == 1 && blocked.RedZoneFunctions == 2 && blockedSites.size() == 2, "a stub without enough padding was treated as framed");
    require(blocked.SiteEdits.empty() && blocked.EditedStubs == 0, "a stub edit was committed without enough padding");
    require(blocked.Skipped.at("rsp operand in another stub that cannot move") == 1, "the unframed leaf did not report the blocked stub operand");
}

void relocatesLeavesWithRelativeAndAbsoluteJumpTables() {
    const std::vector<std::uint8_t> relativeLoop{
        0x48, 0x39, 0xd6, 0x74, 0x25, 0x48, 0x89, 0x7c, 0x24, 0xf8, 0x48, 0x89, 0xd6, 0x83, 0xe7, 0x01,
        0x48, 0x8d, 0x0d, 0x1a, 0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0,
        0xe9, 0xdb, 0xff, 0xff, 0xff, 0xe9, 0xd6, 0xff, 0xff, 0xff,
        0x48, 0x8b, 0x44, 0x24, 0xf8, 0xc3, 0xcc,
    };
    const std::vector<std::uint8_t> relativeTable{0xef, 0xff, 0xff, 0xff, 0xf4, 0xff, 0xff, 0xff};
    auto relativeImage = image({relativeLoop});
    const auto relTableAt = static_cast<std::size_t>(relativeImage.functions[0].End - Base);
    std::copy(relativeTable.begin(), relativeTable.end(), relativeImage.bytes.begin() + static_cast<std::ptrdiff_t>(relTableAt));
    Codegen::RedZoneFrameReport relReport;
    std::vector<Codegen::RedZoneDisplacement> relDisplacements;
    const auto relSites = Codegen::FrameRedZoneFunctions(relativeImage.bytes, relativeImage.segments, relativeImage.functions, {}, relReport, relDisplacements, {}, true);
    require(relReport.Relocated == 1 && relReport.RelocatedCases == 2 && relReport.Skipped.empty() && relReport.NotRelocated.empty(),
            "a leaf looping through a relative jump table was not relocated with its two case pads");
    require(relSites.size() == 3 && relSites[0].JoinBack == 0 && relSites[1].JoinBack == 1 && relSites[2].JoinBack == 2,
            "the relocated relative jump-table leaf did not emit one stub followed by two join sites");
    require(relSites[1].Address == Base + 0x40 + 0x20 && relSites[2].Address == Base + 0x40 + 0x25 && relSites[1].Body.empty() && relSites[2].Body.empty() && relSites[1].JoinOffset != 0 && relSites[2].JoinOffset != 0,
            "the join sites of the relative jump-table leaf do not target the two case offsets");

    const std::vector<std::uint8_t> absoluteLoop{
        0x48, 0x39, 0xd6, 0x74, 0x20, 0x48, 0x89, 0x7c, 0x24, 0xf8, 0x48, 0x89, 0xd6, 0x83, 0xe7, 0x01,
        0x48, 0x8d, 0x0d, 0x19, 0x00, 0x00, 0x00, 0xff, 0x24, 0xf9, 0x90,
        0xe9, 0xe0, 0xff, 0xff, 0xff, 0xe9, 0xdb, 0xff, 0xff, 0xff,
        0x48, 0x8b, 0x44, 0x24, 0xf8, 0xc3, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc,
    };
    auto absoluteImage = image({absoluteLoop});
    const auto absTableAddr = absoluteImage.functions[0].End;
    const auto absCase0 = absoluteImage.functions[0].Begin + 0x1b;
    const auto absCase1 = absoluteImage.functions[0].Begin + 0x20;
    const auto absTableOff = static_cast<std::size_t>(absTableAddr - Base);
    std::fill_n(absoluteImage.bytes.begin() + static_cast<std::ptrdiff_t>(absTableOff), 16, std::uint8_t{0});
    const std::map<std::uint64_t, std::uint64_t> addends{{absTableAddr, absCase0}, {absTableAddr + 8, absCase1}};
    Codegen::RedZoneFrameReport addendReport;
    std::vector<Codegen::RedZoneDisplacement> addendDisplacements;
    const auto addendSites = Codegen::FrameRedZoneFunctions(absoluteImage.bytes, absoluteImage.segments, absoluteImage.functions, {}, addendReport, addendDisplacements, {}, true, {}, nullptr, addends);
    require(addendReport.Relocated == 1 && addendReport.RelocatedCases == 2 && addendSites.size() == 3 && addendSites[1].Address == absCase0 && addendSites[2].Address == absCase1,
            "an absolute jump-table leaf backed by R_X86_64_RELATIVE addends was not relocated");

    for (std::size_t b = 0; b < 8; ++b) {
        absoluteImage.bytes[absTableOff + b] = static_cast<std::uint8_t>(absCase0 >> (8 * b));
        absoluteImage.bytes[absTableOff + 8 + b] = static_cast<std::uint8_t>(absCase1 >> (8 * b));
    }
    Codegen::RedZoneFrameReport rawReport;
    std::vector<Codegen::RedZoneDisplacement> rawDisplacements;
    const auto rawSites = Codegen::FrameRedZoneFunctions(absoluteImage.bytes, absoluteImage.segments, absoluteImage.functions, {}, rawReport, rawDisplacements, {}, true);
    require(rawReport.Relocated == 1 && rawReport.RelocatedCases == 2 && rawSites.size() == 3 && rawSites[1].JoinBack == 1 && rawSites[2].JoinBack == 2,
            "an absolute jump-table leaf backed by 64-bit guest table entries was not relocated");

    const std::vector<std::uint8_t> tightCases{
        0x48, 0x39, 0xd6, 0x74, 0x1f, 0x48, 0x89, 0x7c, 0x24, 0xf8, 0x48, 0x89, 0xd6, 0x83, 0xe7, 0x01,
        0x48, 0x8d, 0x0d, 0x15, 0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0,
        0xeb, 0xde, 0xeb, 0xdc,
        0x48, 0x8b, 0x44, 0x24, 0xf8, 0xc3, 0xcc, 0xcc,
    };
    auto tightImage = image({tightCases});
    const auto tightTableAt = static_cast<std::size_t>(tightImage.functions[0].End - Base);
    const std::vector<std::uint8_t> tightTable{0xf4, 0xff, 0xff, 0xff, 0xf6, 0xff, 0xff, 0xff};
    std::copy(tightTable.begin(), tightTable.end(), tightImage.bytes.begin() + static_cast<std::ptrdiff_t>(tightTableAt));
    Codegen::RedZoneFrameReport tightReport;
    std::vector<Codegen::RedZoneDisplacement> tightDisplacements;
    const auto tightSites = Codegen::FrameRedZoneFunctions(tightImage.bytes, tightImage.segments, tightImage.functions, {}, tightReport, tightDisplacements, {}, true);
    require(tightSites.empty() && tightReport.Relocated == 0 && tightReport.NotRelocated.at("jump table cases closer than a jump") == 1,
            "a jump-table leaf whose cases are closer than 5 bytes was relocated");
}

void reportsUncoveredCodeBelowRsp() {
    auto input = image({leaf(LoadAbovePushes)});
    const auto pltOffset = input.bytes.size();
    append(input.bytes, {0xff, 0x25, 0x00, 0x10, 0x00, 0x00});
    input.bytes = padTo(input.bytes, pltOffset + 0x10);
    const auto rspGapOffset = input.bytes.size();
    append(input.bytes, StoreBelowRsp);
    append(input.bytes, LoadBelowRsp);
    append(input.bytes, Ret);
    input.bytes = padTo(input.bytes, rspGapOffset + 0x20);
    const auto rbpGapOffset = input.bytes.size();
    append(input.bytes, {0x55, 0x48, 0x89, 0xe5, 0x48, 0x89, 0x7d, 0xf8, 0x48, 0x8b, 0x45, 0xf8, 0x5d, 0xc3});
    input.bytes = padTo(input.bytes, rbpGapOffset + 0x20);
    const auto rbpAllocGapOffset = input.bytes.size();
    append(input.bytes, {0x55, 0x48, 0x89, 0xe5, 0x48, 0x83, 0xec, 0x10, 0x48, 0x89, 0x7d, 0xf0, 0x48, 0x8b, 0x45, 0xf0, 0x48, 0x83, 0xc4, 0x10, 0x5d, 0xc3});
    input.bytes = padTo(input.bytes, rbpAllocGapOffset + 0x20);
    const auto dataGapOffset = input.bytes.size();
    append(input.bytes, StoreBelowRsp);
    input.bytes = padTo(input.bytes, dataGapOffset + 0x10);
    input.segments = {{1, 5, 0, Base, Base, input.bytes.size(), input.bytes.size(), 16}};
    const std::vector<Domain::CodeRange> data{{Base + dataGapOffset, Base + dataGapOffset + StoreBelowRsp.size()}};
    input.functions.push_back({Base + pltOffset + 0x10, Base + pltOffset + 0x10});
    input.functions.pop_back();
    input.functions.push_back({Base + rspGapOffset - 1, Base + rspGapOffset});
    input.functions.push_back({Base + rbpGapOffset - 1, Base + rbpGapOffset});
    input.functions.push_back({Base + rbpAllocGapOffset - 1, Base + rbpAllocGapOffset});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, data);
    require(sites.empty() && report.UncoveredPltRanges == 1 && report.UncoveredBelowRsp == 2,
            "uncovered PLT, below-rsp, or unallocated below-rbp gaps were not reported cleanly");
    require(report.UncoveredBelowRspAddresses == std::vector<std::uint64_t>({Base + rspGapOffset, Base + rbpGapOffset}),
            "uncovered below-rsp addresses did not match the rsp and unallocated rbp gaps while excluding data and allocated rbp");
    require(report.Unframed.size() == 2 && report.Unframed[0].Begin == Base + rspGapOffset && report.Unframed[1].Begin == Base + rbpGapOffset,
            "uncovered below-rsp and unallocated below-rbp gaps were not listed in report.Unframed");
}

const std::vector<std::uint8_t> LoadFsZero{0x64, 0x48, 0x8b, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00};
const std::vector<std::uint8_t> SetByteAtRdi{0xc6, 0x87, 0x61, 0x04, 0x00, 0x00, 0x01};

Codegen::RedZoneFrameReport frameOne(const std::vector<std::uint8_t>& function) {
    const auto input = image({function});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    return report;
}

void marksOnlyTheInstructionsThatReachAValueBelowRsp() {
    std::vector<std::uint8_t> body = LoadFsZero;
    append(body, {0x48, 0x85, 0xc0, 0x74, static_cast<std::uint8_t>(StoreBelowRsp.size() + LoadBelowRsp.size())});
    append(body, StoreBelowRsp);
    append(body, LoadBelowRsp);
    append(body, SetByteAtRdi);
    const auto report = frameOne(framelessLeaf({}, body, Ret));
    require(report.Framed == 0 && report.Unframed.size() == 1 && report.Unframed[0].Live, "a skipped leaf with plain control flow got no live spans");
    const auto& live = *report.Unframed[0].Live;
    const auto begin = Base + 0x40;
    const auto lastRead = begin + LoadFsZero.size() + 5 + StoreBelowRsp.size() + LoadBelowRsp.size();
    require(live.size() == 1 && live[0].Begin == begin && live[0].End == lastRead, "the live span does not end at the last read below rsp");
}

void keepsTheBranchesThatLeaveALeafLive() {
    std::vector<std::uint8_t> body = LoadFsZero;
    append(body, StoreBelowRsp);
    append(body, LoadBelowRsp);
    const auto branch = 0x40 + body.size();
    const auto displacement = static_cast<std::int32_t>(0) - static_cast<std::int32_t>(branch + 6);
    append(body, {0x0f, 0x85, static_cast<std::uint8_t>(displacement), static_cast<std::uint8_t>(displacement >> 8), static_cast<std::uint8_t>(displacement >> 16), static_cast<std::uint8_t>(displacement >> 24)});
    append(body, SetByteAtRdi);
    const auto report = frameOne(framelessLeaf({}, body, Ret));
    require(report.Unframed.size() == 1 && report.Unframed[0].Live, "a skipped leaf that branches out got no live spans");
    const auto& live = *report.Unframed[0].Live;
    require(live.size() == 1 && live[0].Begin == Base + 0x40 && live[0].End == Base + branch + 6, "a branch out of the leaf, after which its caller may still read below rsp, was left out of the live span");
}

void keepsTheWholeLeafWhenItsFlowIsUnknown() {
    std::vector<std::uint8_t> body = LoadFsZero;
    append(body, StoreBelowRsp);
    append(body, LoadBelowRsp);
    append(body, SetByteAtRdi);
    const auto indirect = frameOne(framelessLeaf({}, body, {0xff, 0xe0}));
    require(indirect.Unframed.size() == 1 && !indirect.Unframed[0].Live, "a skipped leaf with an indirect jump was narrowed");
    std::vector<std::uint8_t> copied = body;
    append(copied, {0x48, 0x89, 0xe0});
    const auto copiesRsp = frameOne(framelessLeaf({}, copied, Ret));
    require(copiesRsp.Unframed.size() == 1 && !copiesRsp.Unframed[0].Live, "a skipped leaf that copies rsp was narrowed");
    std::vector<std::uint8_t> trapped = body;
    trapped.push_back(0xcc);
    append(trapped, LoadBelowRsp);
    const auto afterTrap = frameOne(framelessLeaf({}, trapped, Ret));
    const auto& range = afterTrap.Unframed.at(0);
    require(range.Live && range.Live->size() == 1 && range.Live->front().Begin == range.Begin && range.Live->front().End == range.End, "code after an int3 that the scan did not reach was left out of the live spans");
}

void listsEverySkippedLeafWithItsRange() {
    const auto input = image({leaf(StoreBelowPushes), leaf(StoreBelowPushes)});
    Codegen::TrampolineSite first{};
    first.Address = Base + 0x40;
    first.Length = 5;
    Codegen::TrampolineSite second{};
    second.Address = input.functions[1].Begin;
    second.Length = 5;
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {first, second}, report, displacements);
    require(sites.empty() && report.Skipped.at("overlaps another stub") == 2 && report.Unframed.size() == 2, "skipped leaves were not listed");
    for (std::size_t index = 0; index < 2; ++index)
        require(report.Unframed[index].Begin == input.functions[index].Begin && report.Unframed[index].End == input.functions[index].End, "a skipped leaf was listed with the wrong range");
}

void splitsCodeOutsideFunctionBounds() {
    std::vector<std::uint8_t> bytes = padTo({0xc3}, 0x10);
    append(bytes, callTo(0x10, 0x30));
    append(bytes, callTo(0x15, 0x3e));
    bytes.push_back(0xc3);
    bytes = padTo(bytes, 0x20);
    append(bytes, {0x0f, 0x1f, 0x44, 0x00, 0x00, 0x66, 0x90});
    bytes = padTo(bytes, 0x30);
    append(bytes, {0x48, 0x89, 0x7c, 0x24, 0xf8, 0x0f, 0x1f, 0x00, 0x48, 0x8b, 0x44, 0x24, 0xf8, 0xc3});
    append(bytes, {0x31, 0xc0, 0xc3});
    bytes = padTo(bytes, 0x50);
    const std::vector<Domain::ProgramHeader> segments{{1, 5, 0, Base, Base, bytes.size(), bytes.size(), 16}};
    const auto pieces = Codegen::SplitUncoveredCode(bytes, segments, {{Base, Base + 1}});
    require(pieces.size() == 3, "code outside function bounds split into " + std::to_string(pieces.size()) + " functions, not 3");
    require(pieces[0].Begin == Base + 0x10 && pieces[0].End == Base + 0x1b, "the caller outside function bounds was not split at its int3 padding");
    require(pieces[1].Begin == Base + 0x30 && pieces[1].End == Base + 0x3e, "a function with a nop inside was split at the nop, or nop padding made a function");
    require(pieces[2].Begin == Base + 0x3e && pieces[2].End == Base + 0x41, "a call target right after a ret was not split off");
    bytes.resize(0x50);
    append(bytes, {0x85, 0xc0, 0x74, 0x01, 0xc3, 0x31, 0xc0, 0xc3, 0x8b, 0x07, 0x85, 0xc0, 0xc3});
    bytes = padTo(bytes, 0x70);
    const std::vector<Domain::ProgramHeader> longer{{1, 5, 0, Base, Base, bytes.size(), bytes.size(), 16}};
    const auto split = Codegen::SplitUncoveredCode(bytes, longer, {{Base, Base + 1}});
    require(split.size() == 5, "code after a ret split into " + std::to_string(split.size() - 3) + " functions, not 2");
    require(split[3].Begin == Base + 0x50 && split[3].End == Base + 0x58, "a cold block after a ret was split off its function");
    require(split[4].Begin == Base + 0x58 && split[4].End == Base + 0x5d, "code no branch reaches after a ret did not start a function");
    const auto excludingData = Codegen::SplitUncoveredCode(bytes, longer, {{Base, Base + 1}}, {{Base + 0x50, Base + 0x5d}});
    require(excludingData.size() == 3, "data ranges were not excluded when splitting uncovered code");
}

void skipsSitesTakenByOtherStubs() {
    const auto input = image({leaf(StoreBelowPushes)});
    Codegen::TrampolineSite other{};
    other.Address = Base + 0x40;
    other.Length = 5;
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {other}, report, displacements);
    require(sites.empty() && report.Skipped.at("overlaps another stub") == 1, "a site over another stub was framed");
}

void framesAPointerOnlyFunctionByItsOwnBounds() {
    const auto first = leaf(StoreBelowPushes);
    std::vector<std::uint8_t> secondBody = StoreBelowPushes;
    append(secondBody, LoadBelowPushes);
    const auto second = leaf(secondBody);
    std::vector<std::uint8_t> bytes = callTo(0, 0x40);
    bytes.push_back(0xc3);
    bytes = padTo(bytes, 0x40);
    append(bytes, first);
    const auto secondStart = bytes.size();
    append(bytes, second);
    bytes = padTo(bytes, (bytes.size() + 15) / 16 * 16 + 16);
    const std::vector<Domain::ProgramHeader> segments{{1, 5, 0, Base, Base, bytes.size(), bytes.size(), 16}};
    const std::vector<Codegen::RedZoneFunction> functions{{Base + 0x40, Base + 0x40 + first.size()}, {Base + secondStart, Base + secondStart + second.size()}};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(bytes, segments, functions, {}, report, displacements);
    require(report.Functions == 2 && report.Framed == 2 && report.Exits == 2, "a function reached only through a pointer was not framed by its own bounds");
    require(sites.size() == 4, "two framed leaves need two prologue and two exit sites");
    require(sites[2].Address == Base + secondStart && sites[2].OriginalBytes == Prologue, "the second function's prologue site is not at its own start");
    require(sites[1].Address + sites[1].Length == Base + 0x40 + first.size(), "the first function's exit runs past its end");
}

void leavesCodeWithoutAFunctionRange() {
    const auto input = image({leaf(StoreBelowPushes)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, {}, {}, report, displacements);
    require(sites.empty() && report.Functions == 0, "code without a function range was framed");
}

void skipsModRmAndVectorRspOperands() {
    const std::vector<std::vector<std::uint8_t>> uses{
        {0x48, 0x63, 0x27},
        {0x48, 0x6b, 0x27, 0x02},
        {0x48, 0x69, 0x27, 0x34, 0x12, 0x00, 0x00},
        {0xf3, 0x48, 0x0f, 0x2a, 0xc4},
        {0xf2, 0x48, 0x0f, 0x2a, 0xc4},
        {0xf3, 0x48, 0x0f, 0x2c, 0xe0},
        {0xf2, 0x48, 0x0f, 0x2d, 0x27},
        {0x0f, 0x50, 0xe0},
        {0x66, 0x0f, 0x50, 0xe0},
        {0x40, 0x0f, 0x94, 0xc4},
        {0xf3, 0x48, 0x0f, 0xae, 0xc4},
        {0xf3, 0x48, 0x0f, 0xae, 0xdc},
        {0x66, 0x0f, 0xc4, 0xc4, 0x01},
        {0x66, 0x0f, 0xc5, 0xe0, 0x01},
        {0x48, 0x0f, 0xc7, 0xf4},
        {0x48, 0x0f, 0xc7, 0xfc},
        {0xf3, 0x0f, 0xc7, 0xfc},
        {0x66, 0x0f, 0xd7, 0xe0},
        {0x48, 0x0f, 0x02, 0x27},
        {0x48, 0x0f, 0x03, 0xc4},
        {0x0f, 0x00, 0xc4},
        {0x0f, 0x01, 0xe4},
        {0x48, 0x0f, 0x38, 0xf0, 0x27},
        {0x48, 0x0f, 0x38, 0xf1, 0x27},
        {0xf2, 0x0f, 0x38, 0xf0, 0x27},
        {0xf2, 0x40, 0x0f, 0x38, 0xf0, 0xc4},
        {0xf2, 0x48, 0x0f, 0x38, 0xf1, 0xc4},
        {0x66, 0x48, 0x0f, 0x38, 0xf6, 0xc4},
        {0xf3, 0x48, 0x0f, 0x38, 0xf6, 0x27},
        {0x66, 0x0f, 0x3a, 0x14, 0xc4, 0x00},
        {0x66, 0x0f, 0x3a, 0x15, 0xc4, 0x00},
        {0x66, 0x48, 0x0f, 0x3a, 0x16, 0xc4, 0x00},
        {0x66, 0x0f, 0x3a, 0x17, 0xc4, 0x00},
        {0x66, 0x0f, 0x3a, 0x20, 0xc4, 0x00},
        {0x66, 0x48, 0x0f, 0x3a, 0x22, 0xc4, 0x00},
        {0xc5, 0xf9, 0x6e, 0xc4},
        {0xc4, 0xe1, 0xf9, 0x6e, 0xc4},
        {0xc5, 0xf9, 0x7e, 0xc4},
        {0xc4, 0xe1, 0xf9, 0x7e, 0xc4},
        {0xc4, 0xe1, 0xfb, 0x2a, 0xc4},
        {0xc4, 0xe1, 0xfb, 0x2c, 0xe0},
        {0xc5, 0xfc, 0x50, 0xe0},
        {0xc5, 0xfd, 0xd7, 0xe0},
        {0xc5, 0xf9, 0xc4, 0xc4, 0x01},
        {0xc5, 0xf9, 0xc5, 0xe0, 0x01},
        {0xc4, 0xe3, 0xf9, 0x16, 0xc4, 0x01},
        {0xc4, 0xe3, 0xf9, 0x22, 0xc4, 0x01},
        {0xc4, 0xe3, 0x79, 0x17, 0xc4, 0x01},
        {0x62, 0xf1, 0xfd, 0x08, 0x6e, 0xc4},
        {0x62, 0xf1, 0xfd, 0x08, 0x7e, 0xc4},
        {0x62, 0xf3, 0xfd, 0x08, 0x16, 0xc4, 0x01},
        {0x62, 0xf3, 0xfd, 0x08, 0x22, 0xc4, 0x01},
        {0x62, 0xf1, 0xff, 0x08, 0x2a, 0xc4},
        {0x62, 0xf1, 0xff, 0x08, 0x2c, 0xe0},
        {0x62, 0xf1, 0x7d, 0x08, 0xc4, 0xc4, 0x01},
        {0x62, 0xf1, 0x7d, 0x08, 0xc5, 0xe0, 0x01},
        {0x62, 0xf3, 0x7d, 0x08, 0x17, 0xc4, 0x01},
        {0x8f, 0xe9, 0x58, 0x01, 0xc8},
        {0x8f, 0xe9, 0x78, 0x01, 0xcc},
        {0x8f, 0xea, 0x78, 0x10, 0xe0, 0x01, 0x00, 0x00, 0x00},
    };
    for (std::size_t index = 0; index < uses.size(); ++index) {
        auto framelessBody = StoreBelowRsp;
        append(framelessBody, uses[index]);
        auto framePointerBody = StoreBelowPushes;
        append(framePointerBody, uses[index]);
        const auto input = image({framelessLeaf(FramelessPrologue, framelessBody, FramelessExit), leaf(framePointerBody)});
        Codegen::RedZoneFrameReport report;
        std::vector<Codegen::RedZoneDisplacement> displacements;
        const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
        require(sites.empty() && displacements.empty() && report.RedZoneFunctions == 2 && report.Framed == 0 && report.Skipped.at("other use of rsp") == 2,
                "direct rsp operand case " + std::to_string(index) + " was framed");
    }
}

void framesModRmAndVectorNonStackOperands() {
    const std::vector<std::vector<std::uint8_t>> uses{
        {0x4c, 0x63, 0x27},
        {0x4c, 0x6b, 0x27, 0x02},
        {0x0f, 0x2a, 0xc4},
        {0x0f, 0x2c, 0xe0},
        {0x0f, 0x94, 0xc4},
        {0xf3, 0x0f, 0x7e, 0xc4},
        {0x66, 0x0f, 0xc5, 0xc4, 0x01},
        {0x66, 0x0f, 0xd7, 0xc4},
        {0x4c, 0x0f, 0x38, 0xf0, 0x27},
        {0xf2, 0x0f, 0x38, 0xf0, 0xc4},
        {0x66, 0x0f, 0x3a, 0x21, 0xc4, 0x00},
        {0xc4, 0xc1, 0xf9, 0x6e, 0xc4},
        {0xc5, 0xfa, 0x7e, 0xc4},
        {0xc4, 0xe3, 0xd9, 0x22, 0xc0, 0x01},
        {0x62, 0xd1, 0xfd, 0x08, 0x6e, 0xc4},
        {0x62, 0xf1, 0xfe, 0x08, 0x7e, 0xc4},
    };
    for (std::size_t index = 0; index < uses.size(); ++index) {
        auto body = StoreBelowRsp;
        append(body, uses[index]);
        const auto input = image({framelessLeaf(FramelessPrologue, body, FramelessExit)});
        Codegen::RedZoneFrameReport report;
        std::vector<Codegen::RedZoneDisplacement> displacements;
        const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
        require(report.Framed == 1 && sites.size() == 2 && report.Skipped.empty(),
                "non-stack register case " + std::to_string(index) + " prevented framing");
    }
}

const std::vector<std::uint8_t> OverlongInstruction{0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x90};
const std::vector<std::uint8_t> SwitchWithTable{0x48, 0x8d, 0x0d, 0x15, 0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0, 0x31, 0xc0, 0xc3, 0xb8, 0x01, 0x00, 0x00, 0x00, 0xc3, 0x90, 0x90, 0x90, 0xf4, 0xff, 0xff, 0xff, 0xf7, 0xff, 0xff, 0xff};
constexpr std::size_t SwitchTable = 0x1c;

Image withBytes(Image input, const std::size_t at, const std::vector<std::uint8_t>& bytes) {
    if (input.bytes.size() < at + bytes.size()) input.bytes.resize(at + bytes.size(), 0xcc);
    std::copy(bytes.begin(), bytes.end(), input.bytes.begin() + static_cast<std::ptrdiff_t>(at));
    input.segments = {{1, 5, 0, Base, Base, input.bytes.size(), input.bytes.size(), 16}};
    return input;
}

bool sameFraming(const std::vector<Codegen::TrampolineSite>& left, const std::vector<Codegen::TrampolineSite>& right) {
    return std::equal(left.begin(), left.end(), right.begin(), right.end(), [](const Codegen::TrampolineSite& one, const Codegen::TrampolineSite& other) {
        return one.Offset == other.Offset && one.Address == other.Address && one.Length == other.Length && one.OriginalBytes == other.OriginalBytes && one.Body == other.Body && one.ReturnBranchOffset == other.ReturnBranchOffset && one.Relocations.empty() && other.Relocations.empty();
    });
}

bool sameDisplacements(const std::vector<Codegen::RedZoneDisplacement>& left, const std::vector<Codegen::RedZoneDisplacement>& right) {
    return std::equal(left.begin(), left.end(), right.begin(), right.end(), [](const Codegen::RedZoneDisplacement& one, const Codegen::RedZoneDisplacement& other) { return one.Offset == other.Offset && one.Bytes == other.Bytes; });
}

void framesLeavesPastUndecodableBytesOutsideTheFdes() {
    std::vector<std::uint8_t> body = StoreBelowPushes;
    append(body, LoadBelowPushes);
    const auto plain = image({leaf(body), framelessLeaf(FramelessPrologue, StoreBelowRsp, FramelessExit)});
    const auto input = withBytes(withBytes(plain, 0x58, OverlongInstruction), plain.bytes.size(), OverlongInstruction);
    Codegen::RedZoneFrameReport expectedReport;
    std::vector<Codegen::RedZoneDisplacement> expectedDisplacements;
    const auto expected = Codegen::FrameRedZoneFunctions(plain.bytes, plain.segments, plain.functions, {}, expectedReport, expectedDisplacements);
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(expectedReport.Framed == 2 && report.Framed == 2 && report.Exits == 2 && report.Skipped.empty(), "leaves next to undecodable bytes outside every FDE were not framed");
    require(sameFraming(sites, expected) && sameDisplacements(displacements, expectedDisplacements), "undecodable bytes outside every FDE changed the framing of the leaves");
}

void framesALeafNextToAFunctionEndingInAJumpTable() {
    std::vector<std::uint8_t> body = StoreBelowPushes;
    append(body, LoadBelowPushes);
    const auto input = image({SwitchWithTable, leaf(body)});
    const std::vector<Domain::CodeRange> tables{{input.functions[0].Begin + SwitchTable, input.functions[0].End}};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, tables);
    require(report.Functions == 2 && report.RedZoneFunctions == 1 && report.Framed == 1 && sites.size() == 2 && report.Skipped.empty(), "a leaf next to a function whose FDE ends in a relative jump table was not framed");
    require(sites[0].Address == input.functions[1].Begin && sites[0].OriginalBytes == Prologue, "the leaf after the jump table was not framed from its own start");
    for (const auto& site : sites)
        require(std::equal(site.OriginalBytes.begin(), site.OriginalBytes.end(), input.bytes.begin() + static_cast<std::ptrdiff_t>(site.Offset)), "a site's bytes do not come from the image");
}

void rejectsUndecodableBytesInsideAnFde() {
    std::vector<std::uint8_t> body = StoreBelowPushes;
    append(body, LoadBelowPushes);
    const auto input = image({SwitchWithTable, leaf(body)});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    try {
        static_cast<void>(Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements));
    } catch (const std::exception& error) {
        require(std::string(error.what()).find("Cannot decode instruction") != std::string::npos, std::string("undecodable bytes inside an FDE failed with another error: ") + error.what());
        return;
    }
    throw std::runtime_error("a jump table inside an FDE that is not given as data was decoded as code");
}

void skipsLeavesWhoseFdeHoldsData() {
    std::vector<std::uint8_t> body = StoreBelowPushes;
    append(body, LoadBelowPushes);
    const auto code = leaf(body);
    auto input = withBytes(image({code}), 0x40 + code.size(), {0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66});
    input.functions[0].End += 16;
    const std::vector<Domain::CodeRange> data{{input.functions[0].End - 16, input.functions[0].End}};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, data);
    require(sites.empty() && displacements.empty() && report.RedZoneFunctions == 1 && report.Skipped.at("data inside the function") == 1, "a leaf whose FDE range holds data was framed");
}

void skipsLeavesThatCodeAfterUndecodableBytesBranchesInto() {
    std::vector<std::uint8_t> body = StoreBelowPushes;
    append(body, LoadBelowPushes);
    const auto plain = image({leaf(body)});
    const auto exitPop = plain.functions[0].Begin + Prologue.size() + body.size() + 1 - Base;
    const auto jumpEnd = plain.bytes.size() + 7;
    const auto displacement = static_cast<std::uint32_t>(static_cast<std::int32_t>(exitPop) - static_cast<std::int32_t>(jumpEnd));
    const std::vector<std::uint8_t> gap{0x0f, 0x78, 0xe9, static_cast<std::uint8_t>(displacement), static_cast<std::uint8_t>(displacement >> 8), static_cast<std::uint8_t>(displacement >> 16), static_cast<std::uint8_t>(displacement >> 24), 0xc3};
    const auto input = withBytes(plain, plain.bytes.size(), gap);
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(sites.empty() && displacements.empty() && report.RedZoneFunctions == 1 && report.Skipped.at("branch into an exit") == 1, "a leaf whose exit a jmp right after undecodable bytes reaches was framed");
}

void skipsLeavesThatCodeBeforeUndecodableBytesBranchesInto() {
    std::vector<std::uint8_t> body = StoreBelowPushes;
    append(body, LoadBelowPushes);
    const auto code = leaf(body);
    const auto gapStart = 0x40 + code.size();
    const auto displacement = static_cast<std::uint32_t>(static_cast<std::int32_t>(0x40 + Prologue.size() + body.size() + 1) - static_cast<std::int32_t>(gapStart + 6));
    const std::vector<std::uint8_t> gap{0xb0, 0xe9, static_cast<std::uint8_t>(displacement), static_cast<std::uint8_t>(displacement >> 8), static_cast<std::uint8_t>(displacement >> 16), static_cast<std::uint8_t>(displacement >> 24), 0x0f, 0x78};
    const auto input = withBytes(image({code}), gapStart, gap);
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(sites.empty() && displacements.empty() && report.Skipped.at("branch into an exit") == 1, "a leaf whose exit a jmp that the decoding before undecodable bytes runs over reaches was framed");
}

void skipsLeavesThatCodeInADataRangeInsideAnFdeBranchesInto() {
    std::vector<std::uint8_t> body = StoreBelowPushes;
    append(body, LoadBelowPushes);
    const auto exitPop = 0x60 + Prologue.size() + body.size() + 1;
    const auto displacement = static_cast<std::uint32_t>(static_cast<std::int32_t>(exitPop) - static_cast<std::int32_t>(0x47));
    const std::vector<std::uint8_t> claimed{0xc3, 0xb0, 0xe9, static_cast<std::uint8_t>(displacement), static_cast<std::uint8_t>(displacement >> 8), static_cast<std::uint8_t>(displacement >> 16), static_cast<std::uint8_t>(displacement >> 24), 0xc3};
    const auto input = image({claimed, leaf(body)});
    require(input.functions[1].Begin == Base + 0x60, "the leaf must start at 0x60");
    const std::vector<Domain::CodeRange> data{{Base + 0x41, Base + 0x48}};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, data);
    require(sites.empty() && displacements.empty() && report.Skipped.at("branch into an exit") == 1, "a leaf whose exit a jmp that a data range inside another FDE hides reaches was framed");
}

Image atTopOfTheAddressSpace(Image input, const std::uint64_t base) {
    input.bytes.resize(0x90, 0xcc);
    input.segments = {{1, 5, 0, base, base, input.bytes.size(), input.bytes.size(), 16}};
    for (auto& function : input.functions) function = {function.Begin - Base + base, function.End - Base + base};
    return input;
}

void framesLeavesInASegmentWhoseEndWrapsTheAddressSpace() {
    std::vector<std::uint8_t> body = StoreBelowPushes;
    append(body, LoadBelowPushes);
    constexpr std::uint64_t top = std::uint64_t{0} - 0x80;
    const auto input = atTopOfTheAddressSpace(image({leaf(body)}), top);
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && sites.size() == 2 && sites[0].Address == top + 0x40, "a leaf in a segment whose end wraps the address space was not framed");
    Codegen::TrampolineSite other{};
    other.Address = top + 0x40;
    other.Length = 5;
    Codegen::RedZoneFrameReport taken;
    std::vector<Codegen::RedZoneDisplacement> takenDisplacements;
    const auto refused = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {other}, taken, takenDisplacements);
    require(refused.empty() && taken.Skipped.at("overlaps another stub") == 1, "a site over another stub in a segment whose end wraps the address space was framed");
}

void framesNextToAnExecutableSegmentWithoutFdes() {
    std::vector<std::uint8_t> body = StoreBelowPushes;
    append(body, LoadBelowPushes);
    auto input = image({leaf(body)});
    const auto dataStart = input.bytes.size();
    append(input.bytes, OverlongInstruction);
    input.segments.push_back({1, 5, dataStart, Base + dataStart, Base + dataStart, OverlongInstruction.size(), OverlongInstruction.size(), 16});
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    require(report.Framed == 1 && sites.size() == 2, "a leaf next to an executable segment without FDEs was not framed");
}

void skipsLeavesThatCodeInADataRangeBranchesInto() {
    std::vector<std::uint8_t> body = StoreBelowPushes;
    append(body, LoadBelowPushes);
    const auto code = leaf(body);
    const auto jump = 0x40 + code.size() + 4;
    const auto displacement = static_cast<std::uint32_t>(static_cast<std::int32_t>(0x40 + Prologue.size() + body.size() + 1) - static_cast<std::int32_t>(jump + 5));
    const auto input = withBytes(image({code}), jump, {0xe9, static_cast<std::uint8_t>(displacement), static_cast<std::uint8_t>(displacement >> 8), static_cast<std::uint8_t>(displacement >> 16), static_cast<std::uint8_t>(displacement >> 24)});
    const std::vector<Domain::CodeRange> data{{Base + 0x40 + code.size(), Base + jump + 8}};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, data);
    require(sites.empty() && displacements.empty() && report.Skipped.at("branch into an exit") == 1, "a leaf whose exit a jmp inside a data range reaches was framed");
}

}

const std::vector<std::uint8_t> ShrinkWrappedStore{
    0x48, 0x89, 0x74, 0x24, 0xe0, 0x48, 0x85, 0xff, 0x74, 0x08, 0x53, 0x48, 0x89, 0xd3, 0x48, 0x89,
    0x1f, 0x5b, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3,
};

void guardsStoresOfLeavesThatCannotBeFramed() {
    const auto input = image({ShrinkWrappedStore});
    Codegen::RedZoneFrameReport plain;
    std::vector<Codegen::RedZoneDisplacement> untouched;
    const auto unguarded = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, plain, untouched);
    require(unguarded.empty() && plain.Skipped.at("push or pop in a leaf without pushes") == 1, "a leaf that pushes after an early exit was framed or not reported without store guards");
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    require(report.Skipped.empty() && report.Guarded == 1 && report.GuardStubs == 1 && report.GuardedStores == 1 && sites.size() == 1 && displacements.empty(), "the store of a leaf that cannot be framed was not guarded by one stub");
    const auto& site = sites.front();
    const std::vector<std::uint8_t> expected{0x48, 0x89, 0xd3, 0x48, 0x8d, 0x64, 0x24, 0x80, 0x48, 0x89, 0x1f, 0x48, 0x8d, 0xa4, 0x24, 0x80, 0x00, 0x00, 0x00, 0x5b};
    require(site.Address == input.functions.front().Begin + 11 && site.Length == 7 && site.ReturnBranchOffset == expected.size() && std::equal(expected.begin(), expected.end(), site.Body.begin()),
            "the guard did not lower rsp past the red zone around the store alone, with the move before it and the pop after it carried as they were");
}

void guardsLeavesWithoutStoresWithoutStubs() {
    const std::vector<std::uint8_t> code{0x48, 0x89, 0x74, 0x24, 0xe0, 0x48, 0x85, 0xff, 0x74, 0x02, 0x53, 0x5b, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3};
    const auto input = image({code});
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    require(report.Skipped.empty() && report.Guarded == 1 && report.GuardStubs == 0 && sites.empty() && displacements.empty(), "a leaf that writes no memory outside its stack was not counted as guarded without stubs");
}

void keepsTheEncodingOfRspOperandsCarriedAfterAGuardedStore() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x48, 0x85, 0xff, 0x74, 0x0f, 0x53, 0x89, 0x37,
        0x62, 0xf1, 0x7e, 0x48, 0x6f, 0x84, 0x24, 0x20, 0x00, 0x00, 0x00, 0x5b,
        0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3,
    };
    const auto input = image({code});
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    require(report.Skipped.empty() && report.Guarded == 1 && report.GuardStubs == 1 && sites.size() == 1, "the 2-byte store before an EVEX load was not guarded");
    const std::vector<std::uint8_t> load(code.begin() + 13, code.begin() + 24);
    const auto& body = sites.front().Body;
    require(std::search(body.begin(), body.end(), load.begin(), load.end()) != body.end(), "the EVEX load carried after the guarded store does not keep its original encoding");
}

void guardsLeavesTooShortToFrame() {
    const auto input = image({{0x48, 0x89, 0x7c, 0x24, 0xf8, 0xc3}});
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    require(report.RedZoneFunctions == 1 && report.Skipped.empty() && report.Guarded == 1 && report.GuardStubs == 0 && sites.empty(), "a two-instruction leaf that writes only below rsp was not counted as guarded");
}

const std::vector<std::uint8_t> SwitchWithShortStores{
    0x48, 0x89, 0x74, 0x24, 0xe0, 0x48, 0xbf, 0, 0, 0, 0, 0, 0, 0, 0,
    0x89, 0xd0, 0x83, 0xe0, 0x01, 0x83, 0xf8, 0x01, 0x77, 0x16,
    0x48, 0x8d, 0x0d, 0x1a, 0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0x81, 0x48, 0x01, 0xc8, 0xff, 0xe0,
    0x89, 0x37, 0xeb, 0x02, 0x89, 0x17,
    0x48, 0x8b, 0x44, 0x24, 0xe0, 0x8b, 0x0f, 0x48, 0x01, 0xc8, 0xc3,
};

const std::vector<std::uint8_t> JumpTableEntries{0xef, 0xff, 0xff, 0xff, 0xf3, 0xff, 0xff, 0xff};

void readsJumpTablesAndReachesShortStoresThroughPadding() {
    auto code = SwitchWithShortStores;
    append(code, JumpTableEntries);
    auto input = image({code});
    input.functions.front().End -= JumpTableEntries.size();
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    require(report.Skipped.empty() && report.Guarded == 1 && report.ResolvedJumpTables == 1 && report.IslandStubs == 2 && report.GuardedStores == 2 && sites.size() == 2 && displacements.size() == 2,
            "the 2-byte stores of a switch were not reached through padding after reading its jump table");
    const auto start = input.functions.front().Begin;
    const auto end = input.functions.front().End + JumpTableEntries.size();
    for (std::size_t index = 0; index < 2; ++index) {
        const auto store = std::vector<std::size_t>{41, 45}[index];
        const auto& moved = displacements[index];
        require(moved.Offset == start - Base + store && moved.Bytes.size() == 2 && moved.Bytes[0] == 0xeb, "a short store was not replaced by a 2-byte jump");
        const auto island = start + store + 2 + static_cast<std::int8_t>(moved.Bytes[1]);
        require((island + 5 <= start || island >= end) && sites[index].Address == island && sites[index].Length == 5 && sites[index].OriginalBytes == std::vector<std::uint8_t>(5, 0xcc), "a short store did not jump to its stub through the padding around the function");
    }
}

void leavesSwitchesWhoseIndexChangesAfterItsBoundsCheckUnresolved() {
    auto code = SwitchWithShortStores;
    const std::vector<std::uint8_t> checkThenMask{0x89, 0xd0, 0x83, 0xf8, 0x01, 0x77, 0x19, 0x83, 0xe0, 0x01};
    std::copy(checkThenMask.begin(), checkThenMask.end(), code.begin() + 15);
    append(code, JumpTableEntries);
    auto input = image({code});
    input.functions.front().End -= JumpTableEntries.size();
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    require(report.ResolvedJumpTables == 0, "a jump table was read with the bound of an index that changes between its bounds check and the table load");
}

void keepsJumpsThroughLoadedPointersUnresolved() {
    auto code = SwitchWithShortStores;
    code[36] = 0x48;
    code[37] = 0x8b;
    code[38] = 0x07;
    code[43] = 0x90;
    code[44] = 0x90;
    append(code, {0xef, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x80});
    auto input = image({code});
    input.functions.front().End -= 8;
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    require(report.Guarded == 1 && report.ResolvedJumpTables == 0 && report.GuardedStores == 2 && report.GuardStubs == 2, "a jump through a loaded pointer let data the leaf addresses for something else allow a guard to widen over its second store");
}

void keepsJumpsUnresolvedWhenOnlyAnotherRegisterAddressesATable() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x48, 0xbf, 0, 0, 0, 0, 0, 0, 0, 0,
        0x89, 0xd0, 0x83, 0xe0, 0x01, 0x83, 0xf8, 0x01, 0x77, 0x1e,
        0x48, 0x8d, 0x15, 0x22, 0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0x81, 0x48, 0x01, 0xc8, 0xff, 0xe0,
        0x48, 0x89, 0xb7, 0x00, 0x01, 0x00, 0x00, 0x48, 0x89, 0x97, 0x00, 0x01, 0x00, 0x00,
        0x48, 0x8b, 0x44, 0x24, 0xe0, 0x8b, 0x0f, 0x48, 0x01, 0xc8, 0xc3,
        0xe7, 0xff, 0xff, 0xff, 0xe7, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    input.functions.front().End -= 8;
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    require(report.Guarded == 1 && report.ResolvedJumpTables == 0 && report.GuardedStores == 2 && report.GuardStubs == 2, "data a register outside the dispatch addresses was taken as the jump's table, so a guard widened over a store the jump may reach");
}

void keepsIslandsOffCasesOfATableReachedThroughACopiedRegister() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x48, 0xbf, 0, 0, 0, 0, 0, 0, 0, 0,
        0x89, 0xd0, 0x83, 0xe0, 0x01,
        0x48, 0x8d, 0x15, 0x1c, 0x00, 0x00, 0x00, 0x48, 0x89, 0xd1, 0x48, 0x63, 0x04, 0x81, 0x48, 0x01, 0xc8, 0xff, 0xe0,
        0x89, 0x37, 0xc3,
        0x0f, 0x1f, 0x44, 0x00, 0x00, 0x89, 0x17,
        0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3,
        0xf0, 0xff, 0xff, 0xff, 0xf3, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    input.functions.front().End -= 8;
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto nopCase = input.functions.front().Begin + 42;
    require(report.Guarded == 1, "the switch reached through a copied table register was not guarded");
    for (const auto& site : sites) require(site.Address + site.Length <= nopCase || site.Address >= nopCase + 5, "a guard island took the nops a switch case starts with, because the table's cases were dropped when another register held its address");
}

void keepsIslandsOffNopsWhileAJumpStaysOpaque() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x48, 0xbf, 0, 0, 0, 0, 0, 0, 0, 0,
        0x89, 0xd0, 0x83, 0xe0, 0x01,
        0x48, 0x8d, 0x15, 0x22, 0x00, 0x00, 0x00, 0x48, 0x89, 0xd1, 0x48, 0x63, 0x04, 0x81, 0x48, 0x01, 0xc8,
        0x89, 0xf1, 0x89, 0xf1, 0x89, 0xf1, 0xff, 0xe0,
        0x89, 0x37, 0xc3,
        0x0f, 0x1f, 0x44, 0x00, 0x00, 0x89, 0x17,
        0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3,
        0xf0, 0xff, 0xff, 0xff, 0xf3, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    input.functions.front().End -= 8;
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto nopCase = input.functions.front().Begin + 48;
    for (const auto& site : sites) require(site.Address + site.Length <= nopCase || site.Address >= nopCase + 5, "a guard island took the nops after an exit while a jump of the leaf stayed opaque, so a case starting there could be overwritten");
}

void keepsIslandsOffCasesInsideANopRun() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x48, 0xbf, 0, 0, 0, 0, 0, 0, 0, 0,
        0x89, 0xd0, 0x83, 0xe0, 0x01, 0x83, 0xf8, 0x01, 0x77, 0x1c,
        0x48, 0x8d, 0x0d, 0x1b, 0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0x81, 0x48, 0x01, 0xc8, 0xff, 0xe0,
        0x89, 0x37, 0xc3,
        0x90, 0x90, 0x0f, 0x1f, 0x44, 0x00, 0x00, 0x89, 0x17,
        0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3,
        0xee, 0xff, 0xff, 0xff, 0xf3, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    input.functions.front().End -= 8;
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    require(report.ResolvedJumpTables == 1, "the switch whose second case starts inside a nop run did not have its table read");
    const auto nopCase = input.functions.front().Begin + 46;
    for (const auto& site : sites) require(site.Address >= nopCase || site.Address + site.Length <= nopCase, "a guard island's jump covered a switch case that starts inside the nop run it borrowed");
}

void keepsGuardsOffCasesOfASwitchThatPopsBeforeItsJump() {
    const std::vector<std::uint8_t> code{
        0x53, 0x48, 0x89, 0x74, 0x24, 0xe0, 0x83, 0xe7, 0x01, 0x48, 0x8d, 0x0d, 0x15, 0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0x5b, 0xff, 0xe0,
        0x89, 0x32, 0x89, 0x72, 0x04, 0x48, 0x8b, 0x44, 0x24, 0xd8, 0xc3,
        0xf5, 0xff, 0xff, 0xff, 0xf7, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    input.functions.front().End -= 8;
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto secondCase = input.functions.front().Begin + 28;
    for (const auto& site : sites) require(site.Address >= secondCase || site.Address + site.Length <= secondCase, "a guard covered a switch case because the jump after popping the pushed register was taken as a tail call");
}

void keepsGuardsOffCasesOfASwitchThatCopiesItsTargetBeforePopping() {
    const std::vector<std::uint8_t> code{
        0x53, 0x48, 0x89, 0x74, 0x24, 0xe0, 0x83, 0xe7, 0x01, 0x48, 0x8d, 0x0d, 0x18, 0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0x48, 0x89, 0xc2, 0x5b, 0xff, 0xe2,
        0x89, 0x32, 0x89, 0x72, 0x04, 0x48, 0x8b, 0x44, 0x24, 0xd8, 0xc3,
        0xf5, 0xff, 0xff, 0xff, 0xf7, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    input.functions.front().End -= 8;
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto secondCase = input.functions.front().Begin + 31;
    for (const auto& site : sites) require(site.Address >= secondCase || site.Address + site.Length <= secondCase, "a guard covered a switch case because the jump through a copy of the target after a pop was taken as a tail call");
}

void keepsGuardsOffCasesAfterATableEntryThatLeavesTheLeaf() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x83, 0xe7, 0x03, 0x48, 0x8d, 0x0d, 0x14, 0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0,
        0x89, 0x32, 0x89, 0x72, 0x04, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3,
        0xf5, 0xff, 0xff, 0xff, 0xf5, 0xff, 0xff, 0xff, 0x10, 0x00, 0x00, 0x00, 0xf7, 0xff, 0xff, 0xff,
        0xc3,
    };
    auto input = image({code});
    input.functions.front().End -= 17;
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto lastCase = input.functions.front().Begin + 26;
    for (const auto& site : sites) require(site.Address >= lastCase || site.Address + site.Length <= lastCase, "a guard covered a switch case listed after a table entry that leaves the leaf");
}

void keepsIslandsOffTheEntriesOfOtherFunctions() {
    const std::vector<std::uint8_t> leafCode{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0x48, 0x85, 0xff, 0x74, 0x02, 0x53, 0x5b,
        0x89, 0x37, 0xc3,
    };
    const std::vector<std::uint8_t> nextCode{0x0f, 0x1f, 0x44, 0x00, 0x00, 0xc3};
    const std::size_t leafAt = 0x40;
    const auto nextAt = leafAt + leafCode.size();
    auto caller = callTo(0, leafAt);
    append(caller, callTo(caller.size(), nextAt));
    caller.push_back(0xc3);
    caller.resize(leafAt, 0x00);
    append(caller, leafCode);
    append(caller, nextCode);
    caller.resize(0x80, 0x00);
    const std::vector<Domain::ProgramHeader> segments{{1, 5, 0, Base, Base, caller.size(), caller.size(), 16}};
    const std::vector<Codegen::RedZoneFunction> functions{{Base + leafAt, Base + nextAt}, {Base + nextAt, Base + nextAt + nextCode.size()}};
    const Codegen::RedZoneStoreGuards guards{segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(caller, segments, functions, {}, report, displacements, {}, false, {}, &guards);
    for (const auto& site : sites) require(site.Address + site.Length <= Base + nextAt || site.Address >= Base + nextAt + nextCode.size(), "a guard put its island over the nop at the entry of the next function");
    require(report.RedZoneFunctions == 1 && report.Guarded == 0 && report.Skipped.size() == 1, "the leaf whose short store has no room except the next function's entry was not left unframed");
}

void keepsGuardsOffCasesOfASecondSwitchLoadedThroughACopy() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x85, 0xd2, 0x75, 0x15, 0x83, 0xff, 0x01, 0x77, 0x28,
        0x48, 0x8d, 0x0d, 0x27, 0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0,
        0x4c, 0x8d, 0x05, 0x1f, 0x00, 0x00, 0x00, 0x4c, 0x89, 0xc1, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0,
        0x89, 0x32, 0x89, 0x72, 0x04, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3,
        0xfa, 0xff, 0xff, 0xff, 0xfa, 0xff, 0xff, 0xff,
        0xed, 0xff, 0xff, 0xff, 0xed, 0xff, 0xff, 0xff, 0x10, 0x00, 0x00, 0x00, 0xef, 0xff, 0xff, 0xff,
        0xc3,
    };
    auto input = image({code});
    input.functions.front().End = input.functions.front().Begin + 60;
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto lastCase = input.functions.front().Begin + 51;
    for (const auto& site : sites) require(site.Address >= lastCase || site.Address + site.Length <= lastCase, "a guard covered a case of a second switch whose table is loaded through a copy and ends at the first switch's bound");
}

void keepsGuardsOffCasesOfASecondSwitchWhoseFirstEntryLeavesTheLeaf() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x85, 0xd2, 0x75, 0x15, 0x83, 0xff, 0x01, 0x77, 0x28,
        0x48, 0x8d, 0x0d, 0x27, 0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0,
        0x4c, 0x8d, 0x05, 0x1f, 0x00, 0x00, 0x00, 0x4c, 0x89, 0xc1, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0,
        0x89, 0x32, 0x89, 0x72, 0x04, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3,
        0xfa, 0xff, 0xff, 0xff, 0xfa, 0xff, 0xff, 0xff,
        0x10, 0x00, 0x00, 0x00, 0xed, 0xff, 0xff, 0xff, 0xed, 0xff, 0xff, 0xff, 0xef, 0xff, 0xff, 0xff,
        0xc3,
    };
    auto input = image({code});
    input.functions.front().End = input.functions.front().Begin + 60;
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto lastCase = input.functions.front().Begin + 51;
    for (const auto& site : sites) require(site.Address >= lastCase || site.Address + site.Length <= lastCase, "a guard covered a case of a second switch whose table starts with an entry outside the leaf");
}

void keepsGuardsOffCasesOfTwoSwitchesSharingOneDispatch() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x85, 0xd2, 0x75, 0x0e,
        0x83, 0xff, 0x01, 0x77, 0x23, 0x48, 0x8d, 0x0d, 0x22, 0x00, 0x00, 0x00, 0xeb, 0x0c,
        0x83, 0xff, 0x01, 0x77, 0x15, 0x48, 0x8d, 0x0d, 0x1c, 0x00, 0x00, 0x00,
        0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0,
        0x89, 0x32, 0x89, 0x72, 0x04, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3,
        0xfa, 0xff, 0xff, 0xff, 0xf7, 0xff, 0xff, 0xff, 0xf2, 0xff, 0xff, 0xff, 0xed, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    input.functions.front().End = input.functions.front().Begin + 55;
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto secondCase = input.functions.front().Begin + 46;
    for (const auto& site : sites) require(site.Address >= secondCase || site.Address + site.Length <= secondCase, "a guard covered a case of the first of two switches that share one dispatch");
}

void keepsGuardsOnTheirOwnStoresInPartsAJumpTableEnters() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x48, 0x89, 0x54, 0x24, 0xe8, 0x48, 0x8d, 0x0d, 0x25, 0x00, 0x00, 0x00, 0x83, 0xe7, 0x03, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0, 0x48, 0x8b, 0x44,
        0x24, 0xe0, 0xc3, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0x48, 0x01, 0xf0, 0x89, 0x32, 0x89, 0x72, 0x04, 0x48, 0x8b, 0x44, 0x24, 0xe8, 0xc3, 0xe7, 0xff, 0xff, 0xff, 0xf5, 0xff, 0xff, 0xff, 0xf7, 0xff,
        0xff, 0xff, 0xe7, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 35}, {begin + 35, begin + 54}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto secondCase = begin + 45;
    for (const auto& site : sites) require(site.Address >= secondCase || site.Address + site.Length <= secondCase, "a guard in a part that a jump table enters covered a case it had not read");
}

void keepsGuardsOffCasesWhenTheBoundComparesAnotherRegister() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x83, 0xfa, 0x01, 0x77, 0x18, 0x83, 0xe7, 0x03, 0x48, 0x8d, 0x0d, 0x14, 0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0, 0x89, 0x32, 0x89,
        0x72, 0x04, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3, 0xf5, 0xff, 0xff, 0xff, 0xf5, 0xff, 0xff, 0xff, 0x10, 0x00, 0x00, 0x00, 0xf7, 0xff, 0xff, 0xff, 0xc3,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 40}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto laterCase = begin + 31;
    for (const auto& site : sites) require(site.Address >= laterCase || site.Address + site.Length <= laterCase, "a guard covered a case past the bound of a compare on another register");
}

void keepsIslandsOffCasesOfANeighbouringSwitch() {
    const std::vector<std::uint8_t> leafCode{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0x48, 0x85, 0xff, 0x74, 0x02, 0x53, 0x5b,
        0x89, 0x37, 0xc3,
    };
    const std::vector<std::uint8_t> switchCode{
        0x48, 0x8d, 0x0d, 0x15, 0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0,
        0x0f, 0x1f, 0x44, 0x00, 0x00, 0x0f, 0x1f, 0x00, 0x31, 0xc0, 0xc3,
        0x00, 0xf4, 0xff, 0xff, 0xff,
    };
    const std::size_t leafAt = 0x40;
    const auto switchAt = leafAt + leafCode.size();
    const std::size_t switchEnd = switchAt + 27;
    auto caller = callTo(0, leafAt);
    append(caller, callTo(caller.size(), switchAt));
    caller.push_back(0xc3);
    caller.resize(leafAt, 0x00);
    append(caller, leafCode);
    append(caller, switchCode);
    caller.resize(0xa0, 0x00);
    const std::vector<Domain::ProgramHeader> segments{{1, 5, 0, Base, Base, caller.size(), caller.size(), 16}};
    const std::vector<Codegen::RedZoneFunction> functions{{Base + leafAt, Base + switchAt}, {Base + switchAt, Base + switchEnd}};
    const Codegen::RedZoneStoreGuards guards{segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(caller, segments, functions, {}, report, displacements, {}, false, {}, &guards);
    for (const auto& site : sites) require(site.Address + site.Length <= Base + switchAt || site.Address >= Base + switchEnd, "a guard put its island over the nops that start a case of the next function's switch");
}

void skipsSwitchesWhoseTableIsUnknownForWidening() {
    auto code = SwitchWithShortStores;
    code[25] = 0x90;
    code[26] = 0x90;
    code[27] = 0x48;
    code[28] = 0x8b;
    code[29] = 0x0e;
    code[30] = 0x90;
    code[31] = 0x90;
    auto input = image({code});
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    require(report.Guarded == 1 && report.ResolvedJumpTables == 0 && report.IslandStubs == 2 && report.MovedBlocks == 0 && sites.size() == 2, "a switch whose table address is loaded from memory was widened or had a block moved");
}

void lowersRspAroundStubsOfOtherPatches() {
    Codegen::TrampolineSite site;
    site.Address = Base;
    site.Length = 5;
    site.OriginalBytes.assign(5, 0x90);
    site.Body = {0x0f, 0x28, 0x05, 0x05, 0x00, 0x00, 0x00, 0xe9, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x3f};
    site.ReturnBranchOffset = 7;
    require(Codegen::StubKeepsRedZone(site), "a stub reading a constant after its jump back was not accepted");
    Codegen::LowerRspAroundStub(site);
    const std::vector<std::uint8_t> expected{0x48, 0x8d, 0x64, 0x24, 0x80, 0x0f, 0x28, 0x05, 0x0d, 0x00, 0x00, 0x00, 0x48, 0x8d, 0xa4, 0x24, 0x80, 0x00, 0x00, 0x00, 0xe9, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x3f};
    require(site.Body == expected && site.ReturnBranchOffset == 20, "the stub was not wrapped with rsp lowered, or its constant moved away from its load");
    Codegen::TrampolineSite spilling = site;
    spilling.Body = {0x48, 0x8d, 0xa4, 0x24, 0x70, 0xff, 0xff, 0xff, 0xf3, 0x0f, 0x7f, 0x04, 0x24, 0x48, 0x8d, 0xa4, 0x24, 0x90, 0x00, 0x00, 0x00, 0xe9, 0x00, 0x00, 0x00, 0x00};
    spilling.ReturnBranchOffset = 21;
    require(Codegen::StubKeepsRedZone(spilling), "a stub that moves rsp below what it writes was refused");
    spilling.Body = {0x48, 0x8b, 0x44, 0x24, 0x08, 0xe9, 0x00, 0x00, 0x00, 0x00};
    spilling.ReturnBranchOffset = 5;
    require(!Codegen::StubKeepsRedZone(spilling), "a stub that reads its caller's frame above rsp was accepted, though lowering rsp would move what it reads");
    spilling.Body = {0x48, 0x8d, 0x64, 0x24, 0xe0, 0x48, 0x8b, 0x44, 0x24, 0x28, 0x48, 0x8d, 0x64, 0x24, 0x20, 0xe9, 0x00, 0x00, 0x00, 0x00};
    spilling.ReturnBranchOffset = 15;
    require(!Codegen::StubKeepsRedZone(spilling), "a stub that reads above its own allocation was accepted");
    spilling.Body = {0x48, 0x8d, 0xa4, 0x24, 0x70, 0xff, 0xff, 0xff, 0x48, 0x8b, 0x04, 0x24, 0x48, 0x8d, 0xa4, 0x24, 0x90, 0x00, 0x00, 0x00, 0xe9, 0x00, 0x00, 0x00, 0x00};
    spilling.ReturnBranchOffset = 20;
    require(Codegen::StubKeepsRedZone(spilling), "a stub reading inside its own allocation was refused");
    spilling.Body[11] = 0x0c;
    require(!Codegen::StubKeepsRedZone(spilling), "a stub reading rsp plus an index was accepted, though the index may reach past its own allocation");
    spilling.Body = {0x50, 0x58, 0xe9, 0x00, 0x00, 0x00, 0x00};
    spilling.ReturnBranchOffset = 2;
    require(!Codegen::StubKeepsRedZone(spilling), "a stub that pushes was accepted");
    spilling.Body = {0x48, 0x89, 0x44, 0x24, 0xf8, 0xe9, 0x00, 0x00, 0x00, 0x00};
    spilling.ReturnBranchOffset = 5;
    require(!Codegen::StubKeepsRedZone(spilling), "a stub that writes below rsp was accepted");
}

void skipsPartsOfSplitFunctionsThatAJumpTableEntersMidway() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x48, 0x89, 0x54, 0x24, 0xe8, 0x48, 0x8d, 0x0d, 0x26, 0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3,
        0x48, 0x8b, 0x44, 0x24, 0xe0, 0x48, 0x01, 0xf0, 0xe9, 0xf2, 0xff, 0xff, 0xff, 0x48, 0x8b, 0x44, 0x24, 0xe8, 0xe9, 0xe8, 0xff, 0xff, 0xff,
        0xe3, 0xff, 0xff, 0xff, 0xe9, 0xff, 0xff, 0xff, 0xf6, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 32}, {begin + 32, begin + 55}};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    for (const auto& site : sites) require(site.Address >= begin + 55 || site.Address + site.Length <= begin + 32, "a part of a split function that a jump table enters midway was framed");
}

void readsAWholeJumpTableWhenTheBoundComparesAnotherRegister() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x48, 0x89, 0x54, 0x24, 0xe8, 0x83, 0xfa, 0x03, 0x77, 0x18, 0x48, 0x8d, 0x0d, 0x29, 0x00, 0x00, 0x00, 0x83, 0xe7, 0x07, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8,
        0xff, 0xe0, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0x48, 0x01, 0xf0, 0xe9, 0xf2, 0xff, 0xff, 0xff, 0x48, 0x8b, 0x44, 0x24, 0xe8, 0xe9, 0xe8, 0xff, 0xff, 0xff, 0xe3,
        0xff, 0xff, 0xff, 0xe3, 0xff, 0xff, 0xff, 0xe3, 0xff, 0xff, 0xff, 0xe3, 0xff, 0xff, 0xff, 0xf6, 0xff, 0xff, 0xff, 0xf6, 0xff, 0xff, 0xff, 0xe9, 0xff, 0xff, 0xff, 0xe3, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 40}, {begin + 40, begin + 63}};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    for (const auto& site : sites) require(site.Address >= begin + 63 || site.Address + site.Length <= begin + 40, "a jump table was cut at the bound of a compare on another register");
}

void readsAWholeJumpTableWhenTheComparedIndexIsOverwritten() {
    const std::vector<std::pair<std::vector<std::uint8_t>, std::uint64_t>> leaves{
        {{
            0x48, 0x89, 0x74, 0x24, 0xe0, 0x48, 0x89, 0x54, 0x24, 0xe8, 0x83, 0xff, 0x03, 0x77, 0x18, 0x48, 0x8d, 0x0d, 0x29, 0x00, 0x00, 0x00, 0x6b, 0xff, 0x05, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8,
            0xff, 0xe0, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0x48, 0x01, 0xf0, 0xe9, 0xf2, 0xff, 0xff, 0xff, 0x48, 0x8b, 0x44, 0x24, 0xe8, 0xe9, 0xe8, 0xff, 0xff, 0xff, 0xe3,
            0xff, 0xff, 0xff, 0xe3, 0xff, 0xff, 0xff, 0xe3, 0xff, 0xff, 0xff, 0xe3, 0xff, 0xff, 0xff, 0xf6, 0xff, 0xff, 0xff, 0xf6, 0xff, 0xff, 0xff, 0xe9, 0xff, 0xff, 0xff, 0xe3, 0xff, 0xff, 0xff,
        }, 40},
        {{
            0x48, 0x89, 0x74, 0x24, 0xe0, 0x48, 0x89, 0x54, 0x24, 0xe8, 0x83, 0xff, 0x03, 0x77, 0x1c, 0x48, 0x8d, 0x0d, 0x2d, 0x00, 0x00, 0x00, 0xf3, 0x0f, 0x2c, 0xf8, 0x83, 0xe7, 0x07, 0x48, 0x63, 0x04,
            0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0x48, 0x01, 0xf0, 0xe9, 0xf2, 0xff, 0xff, 0xff, 0x48, 0x8b, 0x44, 0x24, 0xe8, 0xe9, 0xe8,
            0xff, 0xff, 0xff, 0xe3, 0xff, 0xff, 0xff, 0xe3, 0xff, 0xff, 0xff, 0xe3, 0xff, 0xff, 0xff, 0xe3, 0xff, 0xff, 0xff, 0xf6, 0xff, 0xff, 0xff, 0xf6, 0xff, 0xff, 0xff, 0xe9, 0xff, 0xff, 0xff, 0xe3,
            0xff, 0xff, 0xff,
        }, 44},
    };
    for (const auto& [code, split] : leaves) {
        auto input = image({code});
        const auto begin = input.functions.front().Begin;
        const auto end = begin + code.size() - 32;
        input.functions = {{begin, begin + split}, {begin + split, end}};
        Codegen::RedZoneFrameReport report;
        std::vector<Codegen::RedZoneDisplacement> displacements;
        const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
        for (const auto& site : sites) require(site.Address >= end || site.Address + site.Length <= begin + split, "a jump table was cut at the bound of a compare whose register was overwritten before the table read");
    }
}

void readsPastAJumpTableEntryIntoAPartThatJumpsBack() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x48, 0x89, 0x54, 0x24, 0xe8, 0x48, 0x8d, 0x0d, 0x40, 0x00, 0x00, 0x00, 0x83, 0xe7, 0x03, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0, 0x48, 0x8b, 0x44,
        0x24, 0xe0, 0xc3, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0x48, 0x01, 0xf0, 0xe9, 0xf2, 0xff, 0xff, 0xff, 0x48, 0x8b, 0x44, 0x24, 0xe8, 0xe9, 0xe8, 0xff, 0xff, 0xff, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0x48,
        0x29, 0xf0, 0xe9, 0xdb, 0xff, 0xff, 0xff, 0x48, 0x8b, 0x44, 0x24, 0xe8, 0xe9, 0xd1, 0xff, 0xff, 0xff, 0xcc, 0xff, 0xff, 0xff, 0xdf, 0xff, 0xff, 0xff, 0xf6, 0xff, 0xff, 0xff, 0xe9, 0xff, 0xff,
        0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 35}, {begin + 35, begin + 58}, {begin + 58, begin + 81}};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements);
    for (const auto& site : sites) require(site.Address >= begin + 81 || site.Address + site.Length <= begin + 35, "a part of a split function that a later jump table entry enters was framed");
}

void skipsLeavesEnteredFromAnotherExecutableSegment() {
    std::vector<std::uint8_t> bytes{0x48, 0x89, 0x7c, 0x24, 0xf8, 0x48, 0x8b, 0x44, 0x24, 0xf8, 0xc3};
    bytes.resize(0x20, 0xcc);
    const std::vector<std::uint8_t> other{0x48, 0x89, 0x7c, 0x24, 0xf8, 0xe9, 0xfb, 0xef, 0xff, 0xff};
    append(bytes, other);
    bytes.resize(0x40, 0xcc);
    const std::vector<Domain::ProgramHeader> segments{{1, 5, 0, Base, Base, 0x20, 0x20, 16}, {1, 5, 0x20, Base + 0x1000, Base + 0x1000, 0x20, 0x20, 16}};
    const std::vector<Codegen::RedZoneFunction> functions{{Base, Base + 11}, {Base + 0x1000, Base + 0x1000 + other.size()}};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(bytes, segments, functions, {}, report, displacements);
    for (const auto& site : sites) require(site.Address >= Base + 11, "a leaf that code in another executable segment jumps into midway was framed");
}

void keepsJumpsFromAnotherExecutableSegmentToANestedFdeOutOfPatches() {
    constexpr std::uint64_t Nested = 4;
    std::vector<std::uint8_t> bytes{0x55, 0x48, 0x89, 0xe5, 0x48, 0x89, 0x7d, 0xf8, 0x48, 0x8b, 0x45, 0xf8, 0x5d, 0xc3};
    const auto leafEnd = Base + bytes.size();
    bytes.resize(0x20, 0xcc);
    const std::vector<std::uint8_t> other{0x48, 0x89, 0x7c, 0x24, 0xf8, 0xe9, 0xfa, 0xef, 0xff, 0xff};
    append(bytes, other);
    bytes.resize(0x40, 0xcc);
    const std::vector<Domain::ProgramHeader> segments{{1, 5, 0, Base, Base, 0x20, 0x20, 16}, {1, 5, 0x20, Base + 0x1000, Base + 0x1000, 0x20, 0x20, 16}};
    const std::vector<Codegen::RedZoneFunction> functions{{Base, leafEnd}, {Base + Nested, leafEnd}, {Base + 0x1000, Base + 0x1000 + other.size()}};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(bytes, segments, functions, {}, report, displacements);
    for (const auto& site : sites) require(site.Address >= Base + Nested || site.Address + site.Length <= Base + Nested, "a patch covers a nested function that code in another executable segment jumps to");
}

void guardsStoresWithAdjacentPackedJumpTablesAndHoistedLea() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x85, 0xf6, 0x74, 0x09, 0x45, 0x31, 0xc9, 0xb8, 0x63, 0x00, 0x00, 0x00, 0xc3,
        0x4c, 0x8d, 0x0d, 0x2b, 0x00, 0x00, 0x00, 0xeb, 0x05, 0x49, 0x83, 0xc1, 0x08, 0xc3,
        0x89, 0xf8, 0x83, 0xe0, 0x01, 0x83, 0xf8, 0x01, 0x77, 0x0f,
        0x49, 0x63, 0x0c, 0x81, 0x4c, 0x01, 0xc9, 0xff, 0xe1,
        0x89, 0x3a, 0xeb, 0x02, 0x89, 0x1a,
        0x48, 0x8b, 0x44, 0x24, 0xe0, 0x8b, 0x0a, 0x48, 0x01, 0xc8, 0xc3,
        0xef, 0xff, 0xff, 0xff, 0xf3, 0xff, 0xff, 0xff, 0xe7, 0xff, 0xff, 0xff, 0xeb, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 68}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    require(report.Guarded == 1 && report.Skipped.empty() && !sites.empty(),
            "a switch with adjacent packed jump tables and a hoisted lea past a separate clobber block was not guarded");
}

void guardsSwitchSavingBaseRegisterAcrossDispatch() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0,
        0x89, 0xf8, 0x83, 0xe0, 0x01, 0x83, 0xf8, 0x01, 0x77, 0x1f,
        0x4d, 0x89, 0xd7, 0x4c, 0x8d, 0x15, 0x20, 0x00, 0x00, 0x00,
        0x49, 0x63, 0x1c, 0x82, 0x4c, 0x01, 0xd3,
        0x4d, 0x89, 0xfa, 0x49, 0x89, 0xef, 0xff, 0xe3,
        0x89, 0x3a, 0xeb, 0x02, 0x89, 0x1a,
        0x48, 0x8b, 0x44, 0x24, 0xe0, 0x8b, 0x0a, 0x48, 0x01, 0xc8, 0xc3,
        0xef, 0xff, 0xff, 0xff, 0xf3, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 57}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    require(report.Guarded == 1 && report.Skipped.empty() && !sites.empty(),
            "a switch that restores its base register between add and jmp was not guarded");
}

void refusesSwitchWithNonLeaWriteReachingBase() {
    std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0,
        0x85, 0xf6, 0x74, 0x05, 0x49, 0x89, 0xd1, 0xeb, 0x0a,
        0x4c, 0x8d, 0x0d, 0x22, 0x00, 0x00, 0x00, 0xeb, 0x01, 0x90,
        0x89, 0xf8, 0x83, 0xe0, 0x01, 0x83, 0xf8, 0x01, 0x77, 0x0f,
        0x49, 0x63, 0x0c, 0x81, 0x4c, 0x01, 0xc9, 0xff, 0xe1,
        0x89, 0x3a, 0xeb, 0x02, 0x89, 0x1a,
        0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3,
        0xf4, 0xff, 0xff, 0xff, 0xf8, 0xff, 0xff, 0xff,
    };
    const auto storeAt = 43;
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 55}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    for (const auto& site : sites)
        require(site.Address > begin + storeAt || site.Address + site.Length <= begin + storeAt,
                "a switch reachable from a non-lea write to its base register had its store widened in place");
}

void guardsSwitchWhoseIndexSpillsToTheRedZoneAcrossCompare() {
    const std::vector<std::uint8_t> code{
        0x4c, 0x89, 0x44, 0x24, 0xe0,
        0x41, 0x83, 0xf8, 0x01, 0x77, 0x1a,
        0x8b, 0x44, 0x24, 0xe0,
        0x48, 0x8d, 0x0d, 0x15, 0x00, 0x00, 0x00,
        0x48, 0x63, 0x04, 0x81, 0x48, 0x01, 0xc8, 0xff, 0xe0,
        0x89, 0x37, 0xeb, 0x02, 0x89, 0x17,
        0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3,
        0xf4, 0xff, 0xff, 0xff, 0xf8, 0xff, 0xff, 0xff,
        0xec, 0xff, 0xff, 0xff, 0xf0, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 43}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    require(report.Guarded == 1 && report.Skipped.empty() && !sites.empty(),
            "a switch whose index spilled to the red zone before its compare was not guarded");
}

void keepsBoundAcrossVexSimdBetweenCompareAndTableLoad() {
    const std::vector<std::uint8_t> code{
        0x83, 0xfa, 0x01,
        0x77, 0x18,
        0xc5, 0xf4, 0x59, 0xc0,
        0x48, 0x8d, 0x0d, 0x1f, 0x00, 0x00, 0x00,
        0x48, 0x63, 0x04, 0x91,
        0x48, 0x01, 0xc8,
        0xff, 0xe0,
        0xc3,
        0x31, 0xc0,
        0xc3,
        0xc3,
        0x48, 0x89, 0x74, 0x24, 0xe0,
        0x89, 0x37, 0x89, 0xf0, 0x01, 0xd0,
        0x48, 0x8b, 0x4c, 0x24, 0xe0,
        0xc3,
        0xea, 0xff, 0xff, 0xff,
        0xeb, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 30}, {begin + 30, begin + 47}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    require(report.Framed == 1 && report.Guarded == 0 && report.Skipped.empty(),
            "a VEX SIMD instruction between a switch compare and its table load dropped the bound");
}

void refusesDirectForeignEntryLoadingOwnTable() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x48, 0x8d, 0x0d, 0x25, 0x00, 0x00, 0x00, 0x83, 0xff, 0x01, 0x77,
        0x0e, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0, 0x89, 0x32, 0x89, 0x72, 0x04, 0x48,
        0x8b, 0x44, 0x24, 0xe0, 0xc3, 0x48, 0x8d, 0x0d, 0x0d, 0x00, 0x00, 0x00, 0xe9, 0xdb, 0xff, 0xff,
        0xff, 0xe9, 0xff, 0xff, 0xff, 0xee, 0xff, 0xff, 0xff, 0xe3, 0xff, 0xff, 0xff, 0xe6, 0xff, 0xff,
        0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 37}, {begin + 37, begin + 49}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto caseAddr = begin + 28;
    for (const auto& site : sites)
        require(site.Address > caseAddr || site.Address + site.Length <= caseAddr,
                "a guard covered a case reached via a foreign function loading its own table (1a)");
}

void refusesDirectForeignEntryAfterOpaqueLea() {
    const std::vector<std::uint8_t> code{
        0x48, 0x8d, 0x0d, 0x25, 0x00, 0x00, 0x00, 0xeb, 0x01, 0xc3, 0x83, 0xff, 0x02, 0x0f, 0x87, 0x13,
        0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0, 0x48, 0x89, 0x74, 0x24,
        0xe0, 0x89, 0x32, 0x89, 0x72, 0x04, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3, 0xf0, 0xff, 0xff, 0xff,
        0xf5, 0xff, 0xff, 0xff, 0xf7, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 28}, {begin + 28, begin + 44}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto caseAddr = begin + 35;
    for (const auto& site : sites)
        require(site.Address > caseAddr || site.Address + site.Length <= caseAddr,
                "a guard covered a case reached via a foreign lea followed by jmp (1b)");
}

void refusesBoundFromUnrelatedArrayMovsxd() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x83, 0xff, 0x01, 0x77, 0x1c, 0x4c, 0x63, 0x04, 0xbe, 0x83, 0xe2,
        0x03, 0x48, 0x8d, 0x0d, 0x14, 0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0x91, 0x48, 0x01, 0xc8, 0xff,
        0xe0, 0x89, 0x3e, 0x89, 0x7e, 0x04, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3, 0xf5, 0xff, 0xff, 0xff,
        0xf5, 0xff, 0xff, 0xff, 0xf7, 0xff, 0xff, 0xff, 0xfa, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 44}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto caseAddr = begin + 35;
    for (const auto& site : sites)
        require(site.Address > caseAddr || site.Address + site.Length <= caseAddr,
                "a guard took its bound from an unrelated array movsxd (2)");
}

void refusesSpillBoundWhenRegisterModifiedByAddImm() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x89, 0xf8, 0x89, 0x44, 0x24, 0xd8, 0x05, 0x12, 0xfc, 0xff, 0xff,
        0x83, 0xf8, 0x01, 0x77, 0x1c, 0x8b, 0x44, 0x24, 0xd8, 0x83, 0xe0, 0x03, 0x48, 0x8d, 0x0d, 0x14,
        0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0x81, 0x48, 0x01, 0xc8, 0xff, 0xe0, 0x89, 0x3a, 0x89, 0x7a,
        0x04, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3, 0xf5, 0xff, 0xff, 0xff, 0xf5, 0xff, 0xff, 0xff, 0xf7,
        0xff, 0xff, 0xff, 0xfa, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 55}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto caseAddr = begin + 46;
    for (const auto& site : sites)
        require(site.Address > caseAddr || site.Address + site.Length <= caseAddr,
                "a guard trusted a spilled index modified by add eax, imm32 before cmp (3)");
}

void refusesBoundClobberedByVexVpcmpistri() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0, 0x83, 0xf9, 0x01, 0x77, 0x1e, 0xc4, 0xe3, 0x79, 0x63, 0x06, 0x0c,
        0x83, 0xe1, 0x03, 0x48, 0x8d, 0x05, 0x14, 0x00, 0x00, 0x00, 0x48, 0x63, 0x14, 0x88, 0x48, 0x01,
        0xc2, 0xff, 0xe2, 0x89, 0x3e, 0x89, 0x7e, 0x04, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3, 0xf5, 0xff,
        0xff, 0xff, 0xf5, 0xff, 0xff, 0xff, 0xf7, 0xff, 0xff, 0xff, 0xfa, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 46}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto caseAddr = begin + 37;
    for (const auto& site : sites)
        require(site.Address > caseAddr || site.Address + site.Length <= caseAddr,
                "a guard kept a bound across VEX vpcmpistri overwriting ecx (4)");
}

void refusesSpillBoundWhenOverlappingStoreWritesSlot() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x7c, 0x24, 0xe0, 0x83, 0xff, 0x01, 0x77, 0x1e, 0x48, 0x89, 0x54, 0x24, 0xdc, 0x8b,
        0x44, 0x24, 0xe0, 0x48, 0x8d, 0x0d, 0x14, 0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0x81, 0x48, 0x01,
        0xc8, 0xff, 0xe0, 0x89, 0x32, 0x89, 0x72, 0x04, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3, 0xf5, 0xff,
        0xff, 0xff, 0xf5, 0xff, 0xff, 0xff, 0xf7, 0xff, 0xff, 0xff, 0xfa, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 46}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto caseAddr = begin + 37;
    for (const auto& site : sites)
        require(site.Address > caseAddr || site.Address + site.Length <= caseAddr,
                "a guard trusted a spilled index after an overlapping store (5)");
}

void refusesTableBaseOverwrittenAfterLea() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0,
        0x83, 0xf8, 0x01,
        0x77, 0x18,
        0x48, 0x8d, 0x0d, 0x17, 0x00, 0x00, 0x00,
        0x48, 0x89, 0xd1,
        0x48, 0x63, 0x04, 0x81,
        0x48, 0x01, 0xc8,
        0xff, 0xe0,
        0x89, 0x37,
        0x89, 0x77, 0x04,
        0x48, 0x8b, 0x44, 0x24, 0xe0,
        0xc3,
        0xf5, 0xff, 0xff, 0xff,
        0xf5, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 40}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto secondStore = begin + 31;
    for (const auto& site : sites)
        require(site.Address > secondStore || site.Address + site.Length <= secondStore,
                "a guard resolved a jump table whose base register was overwritten after lea");
}

void refusesSpillBoundWhenNarrowedByMovzxBeforeCompare() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0,
        0x89, 0xf8,
        0x89, 0x44, 0x24, 0xd8,
        0x0f, 0xb6, 0xc0,
        0x83, 0xf8, 0x01,
        0x77, 0x1c,
        0x8b, 0x44, 0x24, 0xd8,
        0x83, 0xe0, 0x03,
        0x48, 0x8d, 0x0d, 0x14, 0x00, 0x00, 0x00,
        0x48, 0x63, 0x04, 0x81,
        0x48, 0x01, 0xc8,
        0xff, 0xe0,
        0x89, 0x32,
        0x89, 0x72, 0x04,
        0x48, 0x8b, 0x44, 0x24, 0xe0,
        0xc3,
        0xf5, 0xff, 0xff, 0xff,
        0xf5, 0xff, 0xff, 0xff,
        0xf7, 0xff, 0xff, 0xff,
        0xfa, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 53}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto caseAddr = begin + 44;
    for (const auto& site : sites)
        require(site.Address > caseAddr || site.Address + site.Length <= caseAddr,
                "a guard trusted a spilled index after movzx narrowed the compared register");
}

void refusesSpillBoundOnSixteenBitReload() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x7c, 0x24, 0xe0,
        0x83, 0xff, 0x01,
        0x77, 0x1a,
        0x66, 0x8b, 0x44, 0x24, 0xe0,
        0x48, 0x8d, 0x0d, 0x14, 0x00, 0x00, 0x00,
        0x48, 0x63, 0x04, 0x81,
        0x48, 0x01, 0xc8,
        0xff, 0xe0,
        0x89, 0x32,
        0x89, 0x72, 0x04,
        0x48, 0x8b, 0x44, 0x24, 0xe0,
        0xc3,
        0xf5, 0xff, 0xff, 0xff,
        0xf5, 0xff, 0xff, 0xff,
        0xf7, 0xff, 0xff, 0xff,
        0xfa, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 42}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto caseAddr = begin + 33;
    for (const auto& site : sites)
        require(site.Address > caseAddr || site.Address + site.Length <= caseAddr,
                "a guard trusted a 16-bit reload as a bounded full-register copy");
}

void refusesNarrowCompareBoundForFullIndex() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0,
        0x3c, 0x01,
        0x77, 0x15,
        0x48, 0x8d, 0x0d, 0x14, 0x00, 0x00, 0x00,
        0x48, 0x63, 0x04, 0x81,
        0x48, 0x01, 0xc8,
        0xff, 0xe0,
        0x89, 0x32,
        0x89, 0x72, 0x04,
        0x48, 0x8b, 0x44, 0x24, 0xe0,
        0xc3,
        0xf5, 0xff, 0xff, 0xff,
        0xf5, 0xff, 0xff, 0xff,
        0xf7, 0xff, 0xff, 0xff,
        0xfa, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 36}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto caseAddr = begin + 27;
    for (const auto& site : sites)
        require(site.Address > caseAddr || site.Address + site.Length <= caseAddr,
                "a guard bounded a full-width index with an 8-bit compare");
}

void refusesBoundFromOverwrittenIndexRegister() {
    std::vector<std::uint8_t> code{
        0x4c, 0x89, 0x44, 0x24, 0xe0, 0x83, 0xfe, 0x01, 0x77, 0x1d, 0x89, 0xd6, 0x48, 0x8d, 0x0d, 0x5d,
        0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0xb1, 0x48, 0x01, 0xc8, 0xff, 0xe0, 0x89, 0x37, 0x89, 0x77,
        0x04, 0x48, 0x8b, 0x44, 0x24, 0xe0, 0xc3, 0xc3,
    };
    code.resize(0x70, 0xcc);
    append(code, {0xac, 0xff, 0xff, 0xff, 0xac, 0xff, 0xff, 0xff, 0xae, 0xff, 0xff, 0xff, 0xb1, 0xff, 0xff, 0xff});
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 40}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto caseAddr = begin + 0x1e;
    for (const auto& site : sites)
        require(site.Address > caseAddr || site.Address + site.Length <= caseAddr,
                "a guard bounded a switch using a register overwritten by mov idx, src");
}

void refusesBoundWhenBranchTargetsConditionalJump() {
    std::vector<std::uint8_t> code{
        0x4c, 0x89, 0x44, 0x24, 0xe0, 0x45, 0x85, 0xc9, 0x74, 0x06, 0x41, 0x83, 0xf9, 0x01, 0xeb, 0x05,
        0x89, 0xd0, 0x83, 0xf8, 0x01, 0x77, 0x1e, 0x83, 0xe0, 0x03, 0x48, 0x8d, 0x0d, 0x5f, 0x00, 0x00,
        0x00, 0x48, 0x63, 0x04, 0x81, 0x48, 0x01, 0xc8, 0xff, 0xe0, 0x89, 0x37, 0x89, 0x77, 0x04, 0x48,
        0x8b, 0x44, 0x24, 0xe0, 0xc3, 0xc3,
    };
    code.resize(0x80, 0xcc);
    append(code, {0xaa, 0xff, 0xff, 0xff, 0xaa, 0xff, 0xff, 0xff, 0xac, 0xff, 0xff, 0xff, 0xaf, 0xff, 0xff, 0xff});
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 54}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto caseAddr = begin + 0x2c;
    for (const auto& site : sites)
        require(site.Address > caseAddr || site.Address + site.Length <= caseAddr,
                "a guard trusted a conditional jump that another branch targets directly");
}

void refusesSixteenBitMovzxAsFullZeroExtension() {
    const std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0,
        0x3c, 0x01,
        0x77, 0x19,
        0x66, 0x0f, 0xb6, 0xc0,
        0x48, 0x8d, 0x0d, 0x14, 0x00, 0x00, 0x00,
        0x48, 0x63, 0x04, 0x81,
        0x48, 0x01, 0xc8,
        0xff, 0xe0,
        0x89, 0x32,
        0x89, 0x72, 0x04,
        0x48, 0x8b, 0x44, 0x24, 0xe0,
        0xc3,
        0xf5, 0xff, 0xff, 0xff,
        0xf5, 0xff, 0xff, 0xff,
        0xf7, 0xff, 0xff, 0xff,
        0xfa, 0xff, 0xff, 0xff,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 40}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto caseAddr = begin + 31;
    for (const auto& site : sites)
        require(site.Address > caseAddr || site.Address + site.Length <= caseAddr,
                "a guard treated 16-bit movzx ax, al as a full-register zero extension");
}

void refusesBoundFromHighByteMovzx() {
    std::vector<std::uint8_t> code{
        0x89, 0x4c, 0x24, 0xf8, 0x31, 0xc0, 0x83, 0xfe, 0x01, 0x77, 0x2a, 0x0f, 0xb6, 0xc6, 0x48, 0x8d,
        0x15, 0xd4, 0x01, 0x00, 0x00, 0x48, 0x63, 0x04, 0x82, 0x48, 0x01, 0xd0, 0xff, 0xe0, 0xb8, 0x08,
        0x00, 0x00, 0x00, 0x89, 0xce, 0xeb, 0x07, 0x89, 0x37, 0xb8, 0x04, 0x00, 0x00, 0x00, 0x89, 0x34,
        0x07, 0x8b, 0x44, 0x24, 0xf8, 0xc3, 0x89, 0x4f, 0x14, 0x89, 0xc8, 0xc3,
    };
    code.resize(0x1e9, 0xcc);
    append(code, {0x35, 0xfe, 0xff, 0xff, 0x4d, 0xfe, 0xff, 0xff, 0x3e, 0xfe, 0xff, 0xff, 0x40, 0xfe, 0xff, 0xff});
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 60}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto caseAddr = begin + 0x29;
    for (const auto& site : sites)
        require(site.Address > caseAddr || site.Address + site.Length <= caseAddr,
                "a guard trusted a bound copied through movzx from a high-byte register");
}

void refusesStaleLoadWhenDispatchRegisterIsOverwritten() {
    std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0,
        0x83, 0xf8, 0x01,
        0x77, 0x1e,
        0x48, 0x8d, 0x0d, 0x25, 0x00, 0x00, 0x00,
        0x48, 0x63, 0x04, 0x81,
        0x48, 0x89, 0xd0,
        0x48, 0x01, 0xc8,
        0xff, 0xe0,
        0x89, 0x37,
        0x89, 0x77, 0x04,
        0x48, 0x8b, 0x44, 0x24, 0xe0,
        0xc3,
    };
    code.resize(0x36, 0xcc);
    append(code, {0xe7, 0xff, 0xff, 0xff, 0xe7, 0xff, 0xff, 0xff});
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 40}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto caseAddr = begin + 31;
    for (const auto& site : sites)
        require(site.Address > caseAddr || site.Address + site.Length <= caseAddr,
                "a guard accepted a stale movsxd after mov rax, rdx overwrote the dispatch register");
}

void refusesImplicitAndPopIndexWritesInTableTargets() {
    struct Case {
        const char* label;
        std::uint8_t cmpRm;
        std::vector<std::uint8_t> writer;
    };
    for (const auto& [label, cmpRm, writer] : std::vector<Case>{
             {"lodsb", 0xf8, {0xac}},
             {"pop rax", 0xf8, {0x58}},
             {"mov ax, dx", 0xfa, {0x66, 0x89, 0xd0}},
         }) {
        std::vector<std::uint8_t> code{
            0x48, 0x89, 0x74, 0x24, 0xe0,
            0x83, cmpRm, 0x01,
            0x77, static_cast<std::uint8_t>(0x1b + writer.size()),
        };
        append(code, writer);
        const auto leaPos = code.size();
        append(code, {
            0x48, 0x8d, 0x0d, 0x20, 0x00, 0x00, 0x00,
            0x48, 0x63, 0x04, 0x81,
            0x48, 0x01, 0xc8,
            0xff, 0xe0,
            0x89, 0x37,
            0x89, 0x77, 0x04,
            0x48, 0x8b, 0x44, 0x24, 0xe0,
            0xc3,
        });
        const auto fnSize = code.size();
        const auto tableOffset = leaPos + 7 + 0x20;
        code.resize(tableOffset, 0xcc);
        const auto caseOffset = fnSize - 9;
        const auto rel = static_cast<std::int32_t>(caseOffset - tableOffset);
        for (int i = 0; i < 2; ++i)
            for (int b = 0; b < 4; ++b)
                code.push_back(static_cast<std::uint8_t>((rel >> (b * 8)) & 0xff));
        auto input = image({code});
        const auto begin = input.functions.front().Begin;
        input.functions = {{begin, begin + fnSize}};
        const Codegen::RedZoneStoreGuards guards{input.segments};
        Codegen::RedZoneFrameReport report;
        std::vector<Codegen::RedZoneDisplacement> displacements;
        const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
        const auto caseAddr = begin + caseOffset + 2;
        for (const auto& site : sites)
            require(site.Address > caseAddr || site.Address + site.Length <= caseAddr,
                    std::string{"a guard ignored index modification: "} + label);
    }
}

void keepsIslandsOffOutOfFunctionJumpTargets() {
    std::vector<std::uint8_t> seg(0x50, 0xc3);
    seg[0] = 0xeb;
    seg[1] = 0x00;
    std::fill_n(seg.begin() + 0x02, 5, std::uint8_t{0xcc});
    std::fill_n(seg.begin() + 0x0a, 5, std::uint8_t{0xcc});
    const std::vector<std::uint8_t> leaf{
        0x48, 0x89, 0x74, 0x24, 0xe0,
        0x89, 0x37,
        0xff, 0x24, 0xd1,
    };
    std::copy(leaf.begin(), leaf.end(), seg.begin() + 0x40);
    auto input = image({seg});
    const auto base = input.functions.front().Begin;
    input.functions = {{base + 0x40, base + 0x40 + leaf.size()}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    require(!sites.empty(), "expected a store guard island to be installed in fallback padding");
    for (const auto& site : sites)
        require(site.Address + site.Length <= base + 0x02 || site.Address >= base + 0x07,
                "a store guard placed an island over an out-of-function jmp target");
}

void refusesHighByteImmediateWriteToIndex() {
    std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0,
        0x83, 0xf8, 0x01,
        0x77, 0x1e,
        0xb4, 0x01,
        0x48, 0x8d, 0x0d, 0x20, 0x00, 0x00, 0x00,
        0x48, 0x63, 0x04, 0x81,
        0x48, 0x01, 0xc8,
        0xff, 0xe0,
        0x89, 0x37,
        0x89, 0x77, 0x04,
        0x48, 0x8b, 0x44, 0x24, 0xe0,
        0xc3,
    };
    const auto tableOffset = 0x13 + 0x20;
    code.resize(tableOffset, 0xcc);
    append(code, {0xe9, 0xff, 0xff, 0xff, 0xe9, 0xff, 0xff, 0xff});
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + 39}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto caseAddr = begin + 30;
    for (const auto& site : sites)
        require(site.Address > caseAddr || site.Address + site.Length <= caseAddr,
                "a guard trusted a bound after mov ah, 1 changed rax");
}

void refusesRipRelativeIndirectJumpWidening() {
    std::vector<std::uint8_t> code{
        0x48, 0x89, 0x74, 0x24, 0xe0,
        0xff, 0x25, 0x20, 0x00, 0x00, 0x00,
        0x89, 0x37,
        0x89, 0x77, 0x04,
        0x48, 0x8b, 0x44, 0x24, 0xe0,
        0xc3,
    };
    auto input = image({code});
    const auto begin = input.functions.front().Begin;
    input.functions = {{begin, begin + code.size()}};
    const Codegen::RedZoneStoreGuards guards{input.segments};
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    const auto sites = Codegen::FrameRedZoneFunctions(input.bytes, input.segments, input.functions, {}, report, displacements, {}, false, {}, &guards);
    const auto secondStore = begin + 13;
    for (const auto& site : sites)
        require(site.Address > secondStore || site.Address + site.Length <= secondStore,
                "a guard widened across a RIP-relative indirect jump");
}

int main() {
    try {
        framesRedZoneLeaf();
        leavesOtherFunctions();
        ignoresFramePointerLeavesInsideTheirAllocation();
        framesLeavesWhoseOperandsAStubTookFromTheInstructionsAfterALoweredOne();
        widensTheLastOperandInAStubWithoutMovingItsLiterals();
        relocatesLeavesWithRelativeAndAbsoluteJumpTables();
        reportsUncoveredCodeBelowRsp();
        marksOnlyTheInstructionsThatReachAValueBelowRsp();
        keepsTheBranchesThatLeaveALeafLive();
        keepsTheWholeLeafWhenItsFlowIsUnknown();
        listsEverySkippedLeafWithItsRange();
        splitsCodeOutsideFunctionBounds();
        skipsSitesTakenByOtherStubs();
        framesLeafWithoutFramePointer();
        shiftsByTheDeepestOperandBelowRsp();
        movesPositiveOperandsThatFitAfterTheShift();
        shiftsByTheWholeRedZoneForAddressesBelowRsp();
        shiftsByTheWholeRedZoneForIndexedOperands();
        framesLeavesThatAllocateBelowTheirPushes();
        framesLeavesThatAllocateWithLeaOrALargeSub();
        skipsAllocatingLeavesWithoutAMatchingFree();
        skipsLeavesWithoutFramePointerThatPushOrPop();
        stubsOperandsWhoseDisplacementOverflows();
        stubsOperandsAtRspWithTheInstructionsAfterThem();
        stubsVexOperandsAtRsp();
        stubsOperandsAtRspWithTheInstructionsBeforeThem();
        stubsOperandsAtRspBetweenRipRelativeInstructions();
        stubsShortOperandsAtRspBeforeABranchWithTheInstructionsBeforeThem();
        skipsShortOperandsAtRspWhoseWidenedStubCoversABranchTarget();
        skipsLeavesWithOperandsThatCannotMove();
        widensShortProloguesOverRipRelativeInstructions();
        framesTailJumpExits();
        widensExitsOverConditionalBranches();
        widensShortProloguesAndExits();
        widensAShortFramePointerPrologue();
        framesLeavesWithoutPushes();
        framesLeavesThroughTheirEntryWhenExitsCannotWiden();
        refusesFramingThroughTheEntryALeafThatFallsThrough();
        countsLeavesTooShortToFrame();
        leavesInstructionsAShortTlsAccessTakesInPlace();
        leavesSegmentRelativeAccessesInPlace();
        leavesSegmentStackDisplacementsInPlace();
        skipsFragmentsThatPopWithoutPushing();
        refusesRelocatingPopsIntoRsp();
        refusesRelocatingAllocationsOfRunTimeSize();
        refusesRelocatingSegmentOperands();
        refusesRelocatingSegmentJumps();
        refusesRelocatingRipRelativeBranches();
        relocatesLeavesEndingInTheSdkAssertTrap();
        relocatesLeavesTailJumpingThroughARegister();
        relocatesIndirectJumpsWithPushedRegisters();
        storesPushedRegistersWhereExplicitOperandsReadThem();
        readsAhAsAByteRegisterNotRsp();
        refusesRelocatingIndirectJumpsAfterPushesAndAllocations();
        refusesRelocatingSwitchDispatches();
        refusesRelocatingLeavesWithCodeAfterData();
        refusesRelocatingLeavesEnteredMidwayFromElsewhere();
        refusesRelocatingSixteenBitPushesAndPops();
        relocatesFrameLocalsBelowTheSavedRegisterWithADeeperShift();
        refusesRelocatingStackReadsOfAPushedRegister();
        skipsWideningOverBranchTargets();
        skipsBranchesIntoTheInstructionsAfterAShortPrologue();
        widensAShortPrologueThatAllocates();
        widensBothExitsOfALeafWithoutPushes();
        widensExitsOverVexOperandsAtRsp();
        framesFramePointerLeavesThatPushInTheirBody();
        framesAFramePointerLeafPastAnInterruptInTheMiddle();
        skipsLeavesThatCopyRsp();
        skipsOpcodeEncodedRspUses();
        framesOpcodeEncodedNonStackRegisters();
        framesEachFunctionFromItsOwnFde();
        framesATailCallPastTheFdeEndAsAnExit();
        skipsLeavesEnteredMidwayFromAnotherFunction();
        rejectsAShortFdeWhoseTailJmpIsCut();
        rejectsAnInstructionThatOverrunsTheNextFunction();
        rejectsAFunctionWithANonTerminatorCrossing();
        skipsATerminatorThatNeedsBytesPastTheSegmentEnd();
        framesALeafAfterAJumpWithoutInt3FromItsOwnFde();
        keepsColdBlocksAfterARetInsideTheFde();
        keepsLoopsAlignedAfterAJump();
        framesAPointerOnlyFunctionByItsOwnBounds();
        leavesCodeWithoutAFunctionRange();
        tellsPopsWithoutRexFromXop();
        skipsModRmAndVectorRspOperands();
        framesModRmAndVectorNonStackOperands();
        framesLeavesPastUndecodableBytesOutsideTheFdes();
        framesALeafNextToAFunctionEndingInAJumpTable();
        rejectsUndecodableBytesInsideAnFde();
        skipsLeavesWhoseFdeHoldsData();
        skipsLeavesThatCodeAfterUndecodableBytesBranchesInto();
        skipsLeavesThatCodeBeforeUndecodableBytesBranchesInto();
        skipsLeavesThatCodeInADataRangeBranchesInto();
        framesNextToAnExecutableSegmentWithoutFdes();
        skipsLeavesThatCodeInADataRangeInsideAnFdeBranchesInto();
        framesLeavesInASegmentWhoseEndWrapsTheAddressSpace();
        guardsStoresOfLeavesThatCannotBeFramed();
        guardsLeavesWithoutStoresWithoutStubs();
        guardsLeavesTooShortToFrame();
        keepsTheEncodingOfRspOperandsCarriedAfterAGuardedStore();
        readsJumpTablesAndReachesShortStoresThroughPadding();
        skipsSwitchesWhoseTableIsUnknownForWidening();
        keepsJumpsThroughLoadedPointersUnresolved();
        keepsJumpsUnresolvedWhenOnlyAnotherRegisterAddressesATable();
        keepsIslandsOffCasesOfATableReachedThroughACopiedRegister();
        keepsIslandsOffNopsWhileAJumpStaysOpaque();
        keepsIslandsOffCasesInsideANopRun();
        keepsGuardsOffCasesOfASwitchThatPopsBeforeItsJump();
        keepsGuardsOffCasesOfASwitchThatCopiesItsTargetBeforePopping();
        keepsGuardsOffCasesAfterATableEntryThatLeavesTheLeaf();
        keepsIslandsOffCasesOfANeighbouringSwitch();
        keepsGuardsOffCasesOfASecondSwitchLoadedThroughACopy();
        keepsGuardsOffCasesOfASecondSwitchWhoseFirstEntryLeavesTheLeaf();
        keepsGuardsOffCasesOfTwoSwitchesSharingOneDispatch();
        keepsGuardsOnTheirOwnStoresInPartsAJumpTableEnters();
        keepsGuardsOffCasesWhenTheBoundComparesAnotherRegister();
        keepsIslandsOffTheEntriesOfOtherFunctions();
        leavesSwitchesWhoseIndexChangesAfterItsBoundsCheckUnresolved();
        lowersRspAroundStubsOfOtherPatches();
        skipsLeavesEnteredFromAnotherExecutableSegment();
        keepsJumpsFromAnotherExecutableSegmentToANestedFdeOutOfPatches();
        skipsPartsOfSplitFunctionsThatAJumpTableEntersMidway();
        readsAWholeJumpTableWhenTheBoundComparesAnotherRegister();
        readsPastAJumpTableEntryIntoAPartThatJumpsBack();
        readsAWholeJumpTableWhenTheComparedIndexIsOverwritten();
        guardsStoresWithAdjacentPackedJumpTablesAndHoistedLea();
        guardsSwitchSavingBaseRegisterAcrossDispatch();
        refusesSwitchWithNonLeaWriteReachingBase();
        guardsSwitchWhoseIndexSpillsToTheRedZoneAcrossCompare();
        keepsBoundAcrossVexSimdBetweenCompareAndTableLoad();
        refusesDirectForeignEntryLoadingOwnTable();
        refusesDirectForeignEntryAfterOpaqueLea();
        refusesBoundFromUnrelatedArrayMovsxd();
        refusesSpillBoundWhenRegisterModifiedByAddImm();
        refusesBoundClobberedByVexVpcmpistri();
        refusesSpillBoundWhenOverlappingStoreWritesSlot();
        refusesTableBaseOverwrittenAfterLea();
        refusesSpillBoundWhenNarrowedByMovzxBeforeCompare();
        refusesSpillBoundOnSixteenBitReload();
        refusesNarrowCompareBoundForFullIndex();
        refusesBoundFromOverwrittenIndexRegister();
        refusesBoundWhenBranchTargetsConditionalJump();
        refusesSixteenBitMovzxAsFullZeroExtension();
        refusesBoundFromHighByteMovzx();
        refusesStaleLoadWhenDispatchRegisterIsOverwritten();
        refusesImplicitAndPopIndexWritesInTableTargets();
        keepsIslandsOffOutOfFunctionJumpTargets();
        refusesHighByteImmediateWriteToIndex();
        refusesRipRelativeIndirectJumpWidening();
        std::cout << "red-zone framer tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "red-zone framer tests failed: " << error.what() << '\n';
        return 1;
    }
}
