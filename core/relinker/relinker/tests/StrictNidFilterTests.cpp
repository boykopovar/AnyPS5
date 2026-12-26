#include "TestProgress.hpp"
#include <relinker/analysis/UnusedNidFilter.hpp>
#include <relinker/analysis/UnusedNidFilter/StrictReachability.hpp>
#include <relinker/output/SysVDynamicSectionBuilder.hpp>
#include <relinker/analysis/UnusedNidFilter/EhFrameReader.hpp>
#include <relinker/analysis/UnusedNidFilter/PltCompactor.hpp>
#include <relinker/analysis/UnusedNidFilter/IRelativeRelocationIndex.hpp>
#include <codegen/x86/X64InstructionDecoder.hpp>
#include <algorithm>
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

using Relinker::UnusedNidFilter::AnalyzeStrictReachability;
using Relinker::UnusedNidFilter::StrictReachabilityInput;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void requireFailure(const std::function<void()>& operation, const char* message) {
    try {
        operation();
    } catch (const Relinker::RelinkerException&) {
        return;
    }
    throw std::runtime_error(message);
}

void requireFailureMessage(const std::function<void()>& operation, const std::string& expectedSubstring, const char* message) {
    try {
        operation();
    } catch (const Relinker::RelinkerException& ex) {
        if (std::string(ex.what()).find(expectedSubstring) != std::string::npos) {
            return;
        }
        throw std::runtime_error(std::string("Wrong exception message: ") + ex.what() + ", expected: " + expectedSubstring);
    }
    throw std::runtime_error(message);
}

template<typename TValue>
void write(std::vector<std::uint8_t>& bytes, std::size_t offset, TValue value) {
    if (offset > bytes.size() || sizeof(value) > bytes.size() - offset) throw std::runtime_error("Test fixture write is out of bounds");
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

StrictReachabilityInput fixture() {
    StrictReachabilityInput input;
    input.Text.assign(128, 0xCC);
    input.TextVaddr = 0x1000;
    input.Entries = {0x1000};
    input.ImportSlots = {0x2000, 0x2008};
    return input;
}

void emit(StrictReachabilityInput& input, std::size_t offset, std::initializer_list<std::uint8_t> bytes) {
    for (const auto byte : bytes) input.Text.at(offset++) = byte;
}

void ripOperand(StrictReachabilityInput& input, std::size_t offset, std::initializer_list<std::uint8_t> opcode, std::uint64_t target) {
    emit(input, offset, opcode);
    const auto next = input.TextVaddr + offset + opcode.size() + 4;
    write(input.Text, offset + opcode.size(), static_cast<std::int32_t>(target - next));
}

void importThunk(StrictReachabilityInput& input, std::size_t offset, std::uint64_t slot) {
    ripOperand(input, offset, {0xFF, 0x25}, slot);
}

void deadTailAndExplicitEntry() {
    auto input = fixture();
    emit(input, 0, {0x0F, 0x0B});
    importThunk(input, 16, 0x2000);
    const auto dead = AnalyzeStrictReachability(input);
    require(dead.ImportSlots.empty(), "UD2 fallthrough retained a dead import");
    input.Entries.push_back(0x1010);
    const auto live = AnalyzeStrictReachability(input);
    require(live.ImportSlots == std::set<std::uint64_t>{0x2000}, "Explicit entry after UD2 lost its import");
}

void ud1DeadTail() {
    auto input = fixture();
    emit(input, 0, {0x0F, 0xB9, 0xC0});
    importThunk(input, 16, 0x2000);
    require(AnalyzeStrictReachability(input).ImportSlots.empty(), "UD1 fallthrough retained a dead import");
    input = fixture();
    ripOperand(input, 0, {0x0F, 0xB9, 0x05}, 0x3000);
    importThunk(input, 16, 0x2000);
    require(AnalyzeStrictReachability(input).ImportSlots.empty(), "UD1 with a RIP-relative operand retained a dead import");
}

void conditionalTailCall() {
    auto input = fixture();
    emit(input, 0, {0x75, 0x0E, 0xC3});
    importThunk(input, 16, 0x2000);
    require(AnalyzeStrictReachability(input).ImportSlots.contains(0x2000), "Conditional tail call was removed");
}

void fallthroughAfterZeroPadding() {
    auto input = fixture();
    ripOperand(input, 0, {0xE9}, 0x1000);
    std::fill(input.Text.begin() + 5, input.Text.begin() + 16, 0);
    importThunk(input, 16, 0x2000);
    input.Functions = {{0x1000, 0x1010, {}}, {0x1010, 0x1018, {}}};
    require(AnalyzeStrictReachability(input).ImportSlots.contains(0x2000), "Zero padding after a region's last jump dropped its fall-through edge");
}

void addressSizeOverrideImport() {
    auto input = fixture();
    input.Text.assign(32, 0);
    input.TextVaddr = 0x100001000ull;
    input.Entries = {input.TextVaddr};
    input.ImportSlots = {0x2000, 0x100002000ull};
    emit(input, 0, {0x67, 0xFF, 0x15, 0xF9, 0x0F, 0x00, 0x00, 0xC3});
    require(AnalyzeStrictReachability(input).ImportSlots == std::set<std::uint64_t>{0x2000}, "EIP-relative import was not resolved with 32-bit address wrapping");
    input.Text.assign(32, 0);
    emit(input, 0, {0x67, 0x48, 0x8B, 0x05, 0xF8, 0x0F, 0x00, 0x00, 0xC3});
    require(AnalyzeStrictReachability(input).ImportSlots == std::set<std::uint64_t>{0x2000}, "REX.W EIP-relative load did not resolve its import");
    input.Text.assign(32, 0);
    emit(input, 0, {0xFF, 0x15, 0xFA, 0x0F, 0x00, 0x00, 0xC3});
    require(AnalyzeStrictReachability(input).ImportSlots == std::set<std::uint64_t>{0x100002000ull}, "RIP-relative import lost its full 64-bit address");
}

std::vector<std::uint8_t> elfFixture(const StrictReachabilityInput& input);

void ripDisplacementOverflowUnderflowBounds() {
    constexpr auto maxVaddr = std::numeric_limits<std::uint64_t>::max();

    auto input = fixture();
    input.Text.assign(32, 0);
    input.TextVaddr = 0x1000;
    input.Entries = {input.TextVaddr};
    emit(input, 0, {0xFF, 0x15});
    write(input.Text, 2, static_cast<std::int32_t>(-0x2000));
    emit(input, 6, {0xC3});
    const auto callUnderflow = static_cast<std::uint64_t>(input.TextVaddr + 6 + static_cast<std::uint64_t>(static_cast<std::int64_t>(-0x2000)));
    input.ImportSlots = {callUnderflow};
    const std::vector<Relinker::NidReference> callUnderflowRefs = {{"live", {}, 7, 0x300, callUnderflow, 0}};
    require(AnalyzeStrictReachability(input).ImportSlots == std::set<std::uint64_t>{callUnderflow}, "Call RIP-relative displacement underflow did not retain its import");
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(callUnderflowRefs, elfFixture(input), input.Text, input.TextVaddr).size() == 1,
            "Strict filter removed call RIP-relative displacement underflow import");

    input.Text.assign(32, 0);
    input.TextVaddr = maxVaddr - 32;
    input.Entries = {input.TextVaddr};
    emit(input, 0, {0xFF, 0x15});
    write(input.Text, 2, static_cast<std::int32_t>(0x1000));
    emit(input, 6, {0xC3});
    const auto callOverflow = static_cast<std::uint64_t>(input.TextVaddr + 6 + static_cast<std::uint64_t>(static_cast<std::int64_t>(0x1000)));
    input.ImportSlots = {callOverflow};
    const std::vector<Relinker::NidReference> callOverflowRefs = {{"live", {}, 7, 0x300, callOverflow, 0}};
    require(AnalyzeStrictReachability(input).ImportSlots == std::set<std::uint64_t>{callOverflow}, "Call RIP-relative displacement overflow did not retain its import");
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(callOverflowRefs, elfFixture(input), input.Text, input.TextVaddr).size() == 1,
            "Strict filter removed call RIP-relative displacement overflow import");

    input.Text.assign(32, 0);
    input.TextVaddr = 0x1000;
    input.Entries = {input.TextVaddr};
    emit(input, 0, {0xFF, 0x25});
    write(input.Text, 2, static_cast<std::int32_t>(-0x2000));
    emit(input, 6, {0xC3});
    const auto jmpUnderflow = static_cast<std::uint64_t>(input.TextVaddr + 6 + static_cast<std::uint64_t>(static_cast<std::int64_t>(-0x2000)));
    input.ImportSlots = {jmpUnderflow};
    const std::vector<Relinker::NidReference> jmpUnderflowRefs = {{"live", {}, 7, 0x300, jmpUnderflow, 0}};
    require(AnalyzeStrictReachability(input).ImportSlots == std::set<std::uint64_t>{jmpUnderflow}, "Jump RIP-relative displacement underflow did not retain its import");
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(jmpUnderflowRefs, elfFixture(input), input.Text, input.TextVaddr).size() == 1,
            "Strict filter removed jump RIP-relative displacement underflow import");

    input.Text.assign(32, 0);
    input.TextVaddr = maxVaddr - 32;
    input.Entries = {input.TextVaddr};
    emit(input, 0, {0xFF, 0x25});
    write(input.Text, 2, static_cast<std::int32_t>(0x1000));
    emit(input, 6, {0xC3});
    const auto jmpOverflow = static_cast<std::uint64_t>(input.TextVaddr + 6 + static_cast<std::uint64_t>(static_cast<std::int64_t>(0x1000)));
    input.ImportSlots = {jmpOverflow};
    const std::vector<Relinker::NidReference> jmpOverflowRefs = {{"live", {}, 7, 0x300, jmpOverflow, 0}};
    require(AnalyzeStrictReachability(input).ImportSlots == std::set<std::uint64_t>{jmpOverflow}, "Jump RIP-relative displacement overflow did not retain its import");
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(jmpOverflowRefs, elfFixture(input), input.Text, input.TextVaddr).size() == 1,
            "Strict filter removed jump RIP-relative displacement overflow import");

    input.Text.assign(32, 0);
    input.TextVaddr = 0x1000;
    input.Entries = {input.TextVaddr};
    emit(input, 0, {0x48, 0x8D, 0x05});
    write(input.Text, 3, static_cast<std::int32_t>(-0x2000));
    emit(input, 7, {0xC3});
    const auto leaUnderflow = static_cast<std::uint64_t>(input.TextVaddr + 7 + static_cast<std::uint64_t>(static_cast<std::int64_t>(-0x2000)));
    input.ImportSlots = {leaUnderflow};
    const std::vector<Relinker::NidReference> leaUnderflowRefs = {{"live", {}, 7, 0x300, leaUnderflow, 0}};
    const auto leaUnderflowResult = AnalyzeStrictReachability(input);
    require(leaUnderflowResult.ImportSlots == std::set<std::uint64_t>{leaUnderflow}, "LEA RIP-relative displacement underflow did not retain its import");
    require(leaUnderflowResult.AddressTakenRoots == 1, "LEA RIP-relative displacement underflow did not add an address-taken root");
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(leaUnderflowRefs, elfFixture(input), input.Text, input.TextVaddr).size() == 1,
            "Strict filter removed LEA RIP-relative displacement underflow import");

    input.Text.assign(32, 0);
    input.TextVaddr = maxVaddr - 32;
    input.Entries = {input.TextVaddr};
    emit(input, 0, {0x48, 0x8D, 0x05});
    write(input.Text, 3, static_cast<std::int32_t>(0x1000));
    emit(input, 7, {0xC3});
    const auto leaOverflow = static_cast<std::uint64_t>(input.TextVaddr + 7 + static_cast<std::uint64_t>(static_cast<std::int64_t>(0x1000)));
    input.ImportSlots = {leaOverflow};
    const std::vector<Relinker::NidReference> leaOverflowRefs = {{"live", {}, 7, 0x300, leaOverflow, 0}};
    const auto leaOverflowResult = AnalyzeStrictReachability(input);
    require(leaOverflowResult.ImportSlots == std::set<std::uint64_t>{leaOverflow}, "LEA RIP-relative displacement overflow did not retain its import");
    require(leaOverflowResult.AddressTakenRoots == 1, "LEA RIP-relative displacement overflow did not add an address-taken root");
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(leaOverflowRefs, elfFixture(input), input.Text, input.TextVaddr).size() == 1,
            "Strict filter removed LEA RIP-relative displacement overflow import");

    input.Text.assign(32, 0);
    input.TextVaddr = 0x1000;
    input.Entries = {input.TextVaddr};
    emit(input, 0, {0xFF, 0x15});
    write(input.Text, 2, static_cast<std::int32_t>(-0x1006));
    emit(input, 6, {0xC3});
    input.ImportSlots = {0};
    require(AnalyzeStrictReachability(input).ImportSlots == std::set<std::uint64_t>{0}, "RIP-relative displacement to address 0 was not resolved");

    constexpr auto maxTarget = std::numeric_limits<std::uint64_t>::max();
    input.Text.assign(32, 0);
    input.TextVaddr = maxTarget - 32;
    input.Entries = {input.TextVaddr};
    emit(input, 0, {0xFF, 0x15});
    write(input.Text, 2, static_cast<std::int32_t>(26));
    emit(input, 6, {0xC3});
    input.ImportSlots = {maxTarget};
    require(AnalyzeStrictReachability(input).ImportSlots == std::set<std::uint64_t>{maxTarget}, "RIP-relative displacement to maximum address was not resolved");

    input.Text.assign(32, 0);
    input.TextVaddr = 0x1000;
    input.Entries = {input.TextVaddr};
    emit(input, 0, {0x67, 0xFF, 0x15});
    write(input.Text, 3, static_cast<std::int32_t>(-0x2000));
    emit(input, 7, {0xC3});
    const auto eipWrappedTarget = static_cast<std::uint32_t>(input.TextVaddr + 7 + static_cast<std::uint64_t>(static_cast<std::int64_t>(-0x2000)));
    input.ImportSlots = {eipWrappedTarget};
    require(AnalyzeStrictReachability(input).ImportSlots == std::set<std::uint64_t>{eipWrappedTarget}, "EIP-relative displacement underflow did not wrap modulo 2^32");
}

void callbackAndRelocationRoots() {
    auto input = fixture();
    ripOperand(input, 0, {0x48, 0x8D, 0x3D}, 0x1020);
    emit(input, 7, {0xC3});
    importThunk(input, 32, 0x2000);
    importThunk(input, 48, 0x2008);
    input.Pointers.emplace(0x3000, 0x1030);
    require(AnalyzeStrictReachability(input).ImportSlots == input.ImportSlots, "Address-taken callback or relocation root was removed");
}

void registerImportCall() {
    auto input = fixture();
    ripOperand(input, 0, {0x48, 0x8B, 0x05}, 0x2000);
    emit(input, 7, {0xFF, 0xD0, 0xC3});
    const auto result = AnalyzeStrictReachability(input);
    require(result.ImportSlots.contains(0x2000) && result.IndirectTransfers == 1, "Imported register call was not resolved");

}

void mergedJumpTable() {
    auto input = fixture();
    emit(input, 0, {0x75, 0x07, 0xB9, 0, 0, 0, 0, 0xEB, 0x05, 0xB9, 1, 0, 0, 0});
    ripOperand(input, 14, {0x48, 0x8D, 0x05}, 0x3000);
    emit(input, 21, {0xFF, 0x24, 0xC8});
    importThunk(input, 48, 0x2000);
    importThunk(input, 64, 0x2008);
    input.Pointers = {{0x3000, 0x1030}, {0x3008, 0x1040}};
    require(AnalyzeStrictReachability(input).ImportSlots == input.ImportSlots, "Merged indexed jump table lost a target");
}

void conservativeIndirectTargets() {
    auto input = fixture();
    emit(input, 0, {0xFF, 0xE0});
    importThunk(input, 32, 0x2000);
    importThunk(input, 64, 0x2008);
    input.Pointers.emplace(0x3000, 0x1020);
    const auto result = AnalyzeStrictReachability(input);
    require(result.ImportSlots == std::set<std::uint64_t>{0x2000}, "Unknown indirect transfer lost its address-taken target");
    input.Functions = {{0x1000, 0x1040, {}}, {0x1020, 0x1050, {}}};
    requireFailure([&] { AnalyzeStrictReachability(input); }, "Overlapping unwind functions were accepted");
}

void isolatedFunctionCycle() {
    auto input = fixture();
    emit(input, 0, {0xC3});
    ripOperand(input, 32, {0xE8}, 0x1030);
    emit(input, 37, {0xC3});
    ripOperand(input, 48, {0xE8}, 0x1020);
    importThunk(input, 53, 0x2000);
    input.Functions = {{0x1000, 0x1001, {}}, {0x1020, 0x1026, {}}, {0x1030, 0x103B, {}}};
    require(AnalyzeStrictReachability(input).ImportSlots.empty(), "Unrooted function cycle kept its import");
    input.Pointers.emplace(0x3000, 0x1020);
    require(AnalyzeStrictReachability(input).ImportSlots.contains(0x2000), "Rooted function cycle lost its import");
}

void relativeTableAndWholeFunction() {
    auto input = fixture();
    ripOperand(input, 0, {0x48, 0x8D, 0x05}, 0x3000);
    emit(input, 7, {0xFF, 0xE0});
    importThunk(input, 32, 0x2000);
    importThunk(input, 64, 0x2008);
    Relinker::UnusedNidFilter::StrictDataRegion data{0x3000, std::vector<std::uint8_t>(8)};
    write<std::int32_t>(data.Bytes, 0, 0x1020 - 0x3000);
    input.Data.push_back(data);
    require(AnalyzeStrictReachability(input).ImportSlots == std::set<std::uint64_t>{0x2000}, "Relative jump-table target was removed");
    input = fixture();
    ripOperand(input, 0, {0x48, 0x8D, 0x05}, 0x1060);
    emit(input, 7, {0xFF, 0xE0});
    importThunk(input, 32, 0x2000);
    importThunk(input, 64, 0x2008);
    write<std::int32_t>(input.Text, 96, 0x1020 - 0x1060);
    write<std::int32_t>(input.Text, 100, 0);
    write<std::int32_t>(input.Text, 104, 0x1040 - 0x1060);
    const auto codeTable = AnalyzeStrictReachability(input).ImportSlots;
    require(codeTable.contains(0x2000), "Relative jump-table target in the code segment was removed");
    require(!codeTable.contains(0x2008), "Relative jump table in the code segment was read past an entry pointing into itself");
    input = fixture();
    emit(input, 0, {0xFF, 0xE0});
    importThunk(input, 32, 0x2000);
    input.Functions = {{0x1000, 0x1026, {}}};
    require(AnalyzeStrictReachability(input).ImportSlots.contains(0x2000), "Unknown switch target inside a live function was removed");
}

void indexedTableImports() {
    auto input = fixture();
    ripOperand(input, 0, {0x48, 0x8D, 0x05}, 0x2000);
    emit(input, 7, {0xFF, 0x14, 0xF8, 0xC3});
    input.Data.push_back({0x2000, std::vector<std::uint8_t>(16)});
    require(AnalyzeStrictReachability(input).ImportSlots == std::set<std::uint64_t>{0x2000, 0x2008}, "Import slot reached by indexing a live table base was removed");
}

void exceptionLeb128Bounds() {
    const auto check = [](const std::vector<std::uint8_t>& codeAlignment, const std::vector<std::uint8_t>& dataAlignment, bool overflowing) {
        std::vector<std::uint8_t> bytes(0x400);
        std::vector<std::uint8_t> cie{1, 0};
        cie.insert(cie.end(), codeAlignment.begin(), codeAlignment.end());
        cie.insert(cie.end(), dataAlignment.begin(), dataAlignment.end());
        cie.push_back(16);
        write<std::uint32_t>(bytes, 0x200, static_cast<std::uint32_t>(4 + cie.size()));
        std::copy(cie.begin(), cie.end(), bytes.begin() + 0x208);
        write<std::uint32_t>(bytes, 0x240, 20);
        write<std::uint32_t>(bytes, 0x244, 0x44);
        write<std::uint64_t>(bytes, 0x248, 0x1000);
        write<std::uint64_t>(bytes, 0x250, 0x20);
        write<std::uint8_t>(bytes, 0x300, 1);
        write<std::uint8_t>(bytes, 0x302, 3);
        write<std::uint64_t>(bytes, 0x304, 0x200);
        write<std::uint32_t>(bytes, 0x30C, 1);
        write<std::uint64_t>(bytes, 0x310, 0x1000);
        write<std::uint64_t>(bytes, 0x318, 0x240);
        const std::vector<Relinker::ProgramHeader> headers = {{1, 4, 0, 0, 0, bytes.size(), bytes.size(), 8}, {0x6474E550, 4, 0x300, 0x300, 0, 32, 32, 4}};
        try {
            const auto functions = Relinker::UnusedNidFilter::ReadExceptionFunctions(bytes, headers, {}, {});
            require(!overflowing, "Overflowing CIE LEB128 value was accepted");
            require(functions.size() == 1 && functions[0].Begin == 0x1000 && functions[0].End == 0x1020 && functions[0].ExtraTargets.empty(), "Valid CIE LEB128 changed the function range");
        } catch (const Relinker::RelinkerException& error) {
            require(overflowing && std::string(error.what()).find("overflowing LEB128 value") != std::string::npos, "CIE LEB128 was rejected for an unexpected reason");
        }
    };
    check({1}, {0x78}, false);
    for (const std::uint8_t prefix : {0x80, 0xFF}) {
        for (unsigned terminal = 0; terminal < 0x80; ++terminal) {
            std::vector<std::uint8_t> encoded(10, prefix);
            encoded.back() = static_cast<std::uint8_t>(terminal);
            check({1}, encoded, terminal != 0 && terminal != 0x7F);
            check(encoded, {0x78}, terminal != 0 && terminal != 1);
        }
    }
}

void vectorInstructionLengths() {
    const Codegen::X64InstructionDecoder decoder;
    const std::vector<std::vector<std::uint8_t>> instructions = {
        {0xC5, 0xD9, 0x73, 0xD4, 0x20},
        {0xC4, 0xE1, 0x79, 0x70, 0xC0, 0x1B},
        {0xC4, 0xE1, 0x78, 0x77},
        {0x62, 0xF1, 0x7D, 0x48, 0x72, 0xD0, 0x04},
        {0xF3, 0x0F, 0xB8, 0xC0},
        {0xCD, 0x41}
    };
    for (const auto& instruction : instructions)
        require(decoder.Decode(instruction.data(), instruction.size()) == instruction.size(), "Vector immediate, VZEROUPPER, POPCNT or INT was decoded with the wrong length");
}

void exceptionLandingPads() {
    std::vector<std::uint8_t> bytes(0x400);
    write<std::uint32_t>(bytes, 0x200, 25);
    write<std::uint8_t>(bytes, 0x208, 1);
    const std::vector<std::uint8_t> augmentation = {'z', 'P', 'L', 'R', 0, 1, 0x78, 16, 11, 0};
    std::copy(augmentation.begin(), augmentation.end(), bytes.begin() + 0x209);
    write<std::uint64_t>(bytes, 0x213, 0x1000);
    write<std::uint8_t>(bytes, 0x21B, 0);
    write<std::uint8_t>(bytes, 0x21C, 0);
    write<std::uint32_t>(bytes, 0x220, 29);
    write<std::uint32_t>(bytes, 0x224, 0x24);
    write<std::uint64_t>(bytes, 0x228, 0x1000);
    write<std::uint64_t>(bytes, 0x230, 0x20);
    write<std::uint8_t>(bytes, 0x238, 8);
    write<std::uint64_t>(bytes, 0x239, 0x280);
    const std::vector<std::uint8_t> lsda = {0xFF, 0xFF, 1, 4, 0, 1, 0x40, 0};
    std::copy(lsda.begin(), lsda.end(), bytes.begin() + 0x280);
    write<std::uint8_t>(bytes, 0x300, 1);
    write<std::uint8_t>(bytes, 0x302, 3);
    write<std::uint64_t>(bytes, 0x304, 0x200);
    write<std::uint32_t>(bytes, 0x30C, 1);
    write<std::uint64_t>(bytes, 0x310, 0x1000);
    write<std::uint64_t>(bytes, 0x318, 0x220);
    const std::vector<Relinker::ProgramHeader> headers = {{1, 4, 0, 0, 0, bytes.size(), bytes.size(), 8}, {0x6474E550, 4, 0x300, 0x300, 0, 32, 32, 4}};
    auto input = fixture();
    input.Functions = Relinker::UnusedNidFilter::ReadExceptionFunctions(bytes, headers, {}, {});
    require(input.Functions.size() == 1 && input.Functions[0].ExtraTargets == std::vector<std::uint64_t>{0x1000, 0x1040}, "LSDA landing pad outside the function was not recovered");
    emit(input, 0, {0x0F, 0x0B});
    emit(input, 31, {0xC3});
    importThunk(input, 64, 0x2000);
    require(AnalyzeStrictReachability(input).ImportSlots.contains(0x2000), "Exception-only import was removed");
    const auto checkLanding = [&](std::uint64_t base, std::uint64_t offset, bool signedOffset, bool rejected) {
        auto data = bytes;
        write<std::uint8_t>(data, 0x280, 0);
        write<std::uint64_t>(data, 0x281, base);
        write<std::uint8_t>(data, 0x289, 0xFF);
        write<std::uint8_t>(data, 0x28A, signedOffset ? 12 : 4);
        write<std::uint8_t>(data, 0x28B, 25);
        write<std::uint64_t>(data, 0x28C, 0);
        write<std::uint64_t>(data, 0x294, 1);
        write<std::uint64_t>(data, 0x29C, offset);
        write<std::uint8_t>(data, 0x2A4, 0);
        try {
            const auto functions = Relinker::UnusedNidFilter::ReadExceptionFunctions(data, headers, {}, {});
            require(!rejected, "Overflowing LSDA landing pad address was accepted");
            const auto expected = offset == 0 ? std::vector<std::uint64_t>{0x1000} :
                std::vector<std::uint64_t>{0x1000, base + offset};
            require(functions.size() == 1 && functions[0].ExtraTargets == expected,
                    "Valid LSDA landing pad address changed");
        } catch (const Relinker::RelinkerException& error) {
            require(rejected && std::string(error.what()).find("LSDA landing pad address overflowed") != std::string::npos,
                    "LSDA landing pad rejected for an unexpected reason");
        }
    };
    const auto maximum = std::numeric_limits<std::uint64_t>::max();
    for (const std::uint64_t base : {std::uint64_t{0x1000}, maximum - 16}) {
        checkLanding(base, 0, false, false);
        checkLanding(base, maximum - base, false, false);
        checkLanding(base, maximum - base + 1, false, true);
        checkLanding(base, maximum, false, true);
    }
    checkLanding(0x1000, maximum, true, false);
    checkLanding(0x1000, std::uint64_t{0} - 0x1000, true, false);
    checkLanding(0x1000, std::uint64_t{0} - 0x1001, true, true);
    checkLanding(maximum - 16, 16, true, false);
    checkLanding(maximum - 16, 17, true, true);
    checkLanding(0, 0, true, false);
    checkLanding(0, maximum, false, false);
    checkLanding(std::uint64_t{1} << 63, std::uint64_t{1} << 63, true, false);
    checkLanding((std::uint64_t{1} << 63) - 1, std::uint64_t{1} << 63, true, true);
    write<std::uint8_t>(bytes, 0x282, 0xFF);
    requireFailure([&] { Relinker::UnusedNidFilter::ReadExceptionFunctions(bytes, headers, {}, {}); }, "Malformed LSDA was accepted");
}

void exceptionDataWithoutPersonality() {
    std::vector<std::uint8_t> bytes(0x400);
    write<std::uint32_t>(bytes, 0x200, 15);
    write<std::uint8_t>(bytes, 0x208, 1);
    const std::vector<std::uint8_t> augmentation = {'z', 'L', 'R', 0, 1, 0x78, 16, 2, 0, 0};
    std::copy(augmentation.begin(), augmentation.end(), bytes.begin() + 0x209);
    write<std::uint32_t>(bytes, 0x220, 29);
    write<std::uint32_t>(bytes, 0x224, 0x24);
    write<std::uint64_t>(bytes, 0x228, 0x1000);
    write<std::uint64_t>(bytes, 0x230, 0x20);
    write<std::uint8_t>(bytes, 0x238, 8);
    write<std::uint64_t>(bytes, 0x239, 0x280);
    const std::vector<std::uint8_t> lsda = {0xFF, 0xFF, 1, 3, 0, 1, 0x40, 0};
    std::copy(lsda.begin(), lsda.end(), bytes.begin() + 0x280);
    write<std::uint8_t>(bytes, 0x300, 1);
    write<std::uint8_t>(bytes, 0x302, 3);
    write<std::uint64_t>(bytes, 0x304, 0x200);
    write<std::uint32_t>(bytes, 0x30C, 1);
    write<std::uint64_t>(bytes, 0x310, 0x1000);
    write<std::uint64_t>(bytes, 0x318, 0x220);
    const std::vector<Relinker::ProgramHeader> headers = {{1, 4, 0, 0, 0, bytes.size(), bytes.size(), 8}, {0x6474E550, 4, 0x300, 0x300, 0, 32, 32, 4}};
    const auto functions = Relinker::UnusedNidFilter::ReadExceptionFunctions(bytes, headers, {}, {});
    require(functions.size() == 1 && functions[0].Begin == 0x1000 && functions[0].End == 0x1020 && functions[0].ExtraTargets.empty(), "LSDA without a personality routine was read as a C++ call-site table");
}

std::vector<std::uint8_t> elfFixture(const StrictReachabilityInput& input) {
    std::vector<std::uint8_t> bytes(0x400);
    bytes[0] = 0x7F;
    bytes[1] = 'E';
    bytes[2] = 'L';
    bytes[3] = 'F';
    bytes[4] = 2;
    bytes[5] = 1;
    bytes[6] = 1;
    write<std::uint16_t>(bytes, 16, 3);
    write<std::uint16_t>(bytes, 18, 62);
    write<std::uint32_t>(bytes, 20, 1);
    write<std::uint64_t>(bytes, 24, input.Entries.at(0));
    write<std::uint64_t>(bytes, 32, 64);
    write<std::uint16_t>(bytes, 52, 64);
    write<std::uint16_t>(bytes, 54, 56);
    write<std::uint16_t>(bytes, 56, 2);
    write<std::uint32_t>(bytes, 64, 1);
    write<std::uint32_t>(bytes, 68, 5);
    write<std::uint64_t>(bytes, 72, 0x200);
    write<std::uint64_t>(bytes, 80, input.TextVaddr);
    write<std::uint64_t>(bytes, 96, input.Text.size());
    write<std::uint64_t>(bytes, 104, input.Text.size());
    write<std::uint32_t>(bytes, 120, 1);
    write<std::uint32_t>(bytes, 124, 6);
    write<std::uint64_t>(bytes, 128, 0x300);
    write<std::uint64_t>(bytes, 136, 0x2000);
    write<std::uint64_t>(bytes, 152, 0x100);
    write<std::uint64_t>(bytes, 160, 0x100);
    std::copy(input.Text.begin(), input.Text.end(), bytes.begin() + 0x200);
    return bytes;
}

void filterSegmentRelativeImports() {
    for (const std::uint8_t segment : {0x00, 0x26, 0x2e, 0x36, 0x3e, 0x64, 0x65}) {
        for (const bool address32 : {false, true}) {
            for (const std::uint8_t operation : {0x15, 0x25, 0x8b, 0x8d}) {
                auto input = fixture();
                input.Text.assign(32, 0);
                input.TextVaddr = 0x100001000ull;
                input.Entries = {input.TextVaddr};
                input.ImportSlots = {0x2000, 0x100002000ull};
                input.TlsModeled = true;
                std::vector<std::uint8_t> instruction;
                instruction.reserve(15);
                if (segment != 0) instruction.push_back(segment);
                if (address32) instruction.push_back(0x67);
                if (operation == 0x8b || operation == 0x8d)
                    instruction.insert(instruction.end(), {0x48, operation, 0x05});
                else
                    instruction.insert(instruction.end(), {0xff, operation});
                const auto displacementOffset = instruction.size();
                instruction.resize(displacementOffset + 4);
                const auto next = instruction.size();
                write(instruction, displacementOffset, static_cast<std::int32_t>(0x100002000ull - input.TextVaddr - next));
                std::copy(instruction.begin(), instruction.end(), input.Text.begin());
                input.Text[next] = 0xc3;
                const auto target = address32 ? 0x2000ull : 0x100002000ull;
                std::set<std::uint64_t> expected{target};
                if (operation != 0x8d) {
                    if (segment == 0x64) expected.clear();
                    else if (segment == 0x65) expected = input.ImportSlots;
                }
                require(AnalyzeStrictReachability(input).ImportSlots == expected,
                        "Strict filter lost a possible segment-relative import");
                auto bytes = elfFixture(input);
                write<std::uint16_t>(bytes, 56, 3);
                write<std::uint32_t>(bytes, 176, 1);
                write<std::uint32_t>(bytes, 180, 6);
                write<std::uint64_t>(bytes, 184, 0x380);
                write<std::uint64_t>(bytes, 192, 0x100002000ull);
                write<std::uint64_t>(bytes, 208, 0x80);
                write<std::uint64_t>(bytes, 216, 0x80);
                const std::vector<Relinker::NidReference> references = {
                    {"low", {}, 6, 0x300, 0x2000, 0}, {"high", {}, 6, 0x318, 0x100002000ull, 0}};
                for (const auto filter : {Relinker::MakeUnusedNidFilter(), Relinker::MakeStrictUnusedNidFilter(testProgress)}) {
                    const auto kept = filter->Filter(references, bytes, input.Text, input.TextVaddr);
                    std::set<std::uint64_t> keptSlots;
                    for (const auto& reference : kept) keptSlots.insert(reference.RelocationAddress);
                    require(keptSlots == expected, "ELF filter lost a possible segment-relative import");
                }
            }
        }
    }
}

std::vector<std::uint8_t> elfFixtureWithTls(const StrictReachabilityInput& input, std::uint64_t tlsVaddr, std::uint64_t tlsSize, std::uint64_t tlsMemSize = 0) {
    auto bytes = elfFixture(input);
    write<std::uint16_t>(bytes, 56, 3);
    constexpr std::size_t tlsHeader = 64 + 2 * 56;
    write<std::uint32_t>(bytes, tlsHeader, 7);
    write<std::uint32_t>(bytes, tlsHeader + 4, 4);
    write<std::uint64_t>(bytes, tlsHeader + 8, 0x300 + tlsVaddr - 0x2000);
    write<std::uint64_t>(bytes, tlsHeader + 16, tlsVaddr);
    write<std::uint64_t>(bytes, tlsHeader + 24, tlsVaddr);
    write<std::uint64_t>(bytes, tlsHeader + 32, tlsSize);
    write<std::uint64_t>(bytes, tlsHeader + 40, tlsMemSize == 0 ? tlsSize : tlsMemSize);
    write<std::uint64_t>(bytes, tlsHeader + 48, 8);
    return bytes;
}

void fsTlsReadsIgnoreUnrelatedImports() {
    auto input = fixture();
    input.TlsModeled = true;
    input.TlsImages = {{0x3000, 0x3020}};
    emit(input, 0, {0x64, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00});
    emit(input, 9, {0x64, 0x8B, 0x04, 0x25, 0xF0, 0xFF, 0xFF, 0xFF});
    emit(input, 17, {0xC3});
    const auto reachable = AnalyzeStrictReachability(input);
    require(reachable.InstructionCount == 3, "FS TLS reads were not decoded as live instructions");
    require(reachable.ImportSlots.empty(), "Reachable FS TLS read retained every import");

    auto dead = fixture();
    dead.TlsModeled = true;
    dead.TlsImages = {{0x3000, 0x3020}};
    emit(dead, 0, {0xC3});
    emit(dead, 16, {0x64, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00});
    emit(dead, 25, {0xC3});
    require(AnalyzeStrictReachability(dead).ImportSlots.empty(), "Dead FS TLS read retained imports");
}

void fsTlsReadsRetainResidentImports() {
    auto input = fixture();
    input.ImportSlots = {0x2000, 0x2008, 0x2020};
    input.TlsModeled = true;
    input.TlsImages = {{0x2000, 0x2010}};
    emit(input, 0, {0x64, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00});
    emit(input, 9, {0xC3});
    require(AnalyzeStrictReachability(input).ImportSlots == std::set<std::uint64_t>{0x2000, 0x2008},
            "FS TLS read lost an import resident in the TLS image");

    auto unmodeled = fixture();
    unmodeled.TlsImages = {{0x2000, 0x2010}};
    emit(unmodeled, 0, {0x64, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00});
    emit(unmodeled, 9, {0xC3});
    require(AnalyzeStrictReachability(unmodeled).ImportSlots == unmodeled.ImportSlots,
            "FS access without a TLS layout no longer retains every import");
}

void gsMemoryOperandRetainsEveryImport() {
    auto input = fixture();
    input.TlsModeled = true;
    input.TlsImages = {{0x3000, 0x3020}};
    emit(input, 0, {0x65, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00});
    emit(input, 9, {0xC3});
    require(AnalyzeStrictReachability(input).ImportSlots == input.ImportSlots, "GS memory operand no longer retains every import");
}

void fsOperandKeepsReferencedGotImport() {
    auto input = fixture();
    input.TlsModeled = true;
    input.TlsImages = {{0x3000, 0x3020}};
    emit(input, 0, {0x64, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00});
    ripOperand(input, 9, {0x48, 0x8B, 0x05}, 0x2000);
    emit(input, 16, {0xC3});
    require(AnalyzeStrictReachability(input).ImportSlots == std::set<std::uint64_t>{0x2000},
            "FS operand dropped or widened the referenced GOT import");
}

void filterTlsImagesThroughElf() {
    auto input = fixture();
    emit(input, 0, {0x64, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00});
    emit(input, 9, {0xC3});
    const std::vector<Relinker::NidReference> references = {
        {"unused", {}, 6, 0x300, 0x2000, 0}, {"alsoUnused", {}, 6, 0x318, 0x2008, 0}};
    const auto bytes = elfFixtureWithTls(input, 0x2060, 0x20);
    for (const auto filter : {Relinker::MakeUnusedNidFilter(), Relinker::MakeStrictUnusedNidFilter(testProgress)}) {
        require(filter->Filter(references, bytes, input.Text, input.TextVaddr).empty(),
                "ELF filter retained an unused import for a TLS read");
    }
}

void filterResidentImportsThroughElf() {
    auto input = fixture();
    emit(input, 0, {0x64, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00});
    emit(input, 9, {0xC3});
    const std::vector<Relinker::NidReference> references = {
        {"tlsFirst", {}, 6, 0x300, 0x2000, 0}, {"tlsSecond", {}, 6, 0x318, 0x2008, 0}, {"unused", {}, 6, 0x330, 0x2050, 0}};
    const auto bytes = elfFixtureWithTls(input, 0x2000, 0x20);
    for (const auto filter : {Relinker::MakeUnusedNidFilter(), Relinker::MakeStrictUnusedNidFilter(testProgress)}) {
        const auto kept = filter->Filter(references, bytes, input.Text, input.TextVaddr);
        std::set<std::uint64_t> keptSlots;
        for (const auto& reference : kept) keptSlots.insert(reference.RelocationAddress);
        require(keptSlots == std::set<std::uint64_t>{0x2000, 0x2008},
                "ELF filter mishandled imports resident in the TLS image");
    }
}

void tlsRangeOverflowThrows() {
    auto input = fixture();
    emit(input, 0, {0x64, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00});
    emit(input, 9, {0xC3});
    const std::vector<Relinker::NidReference> references = {{"resident", {}, 6, 0x300, 0x2000, 0}};
    const auto bytes = elfFixtureWithTls(input, 0x2000, 0x20, std::numeric_limits<std::uint64_t>::max() - 0x2000 + 1);
    requireFailureMessage([&] {
        Relinker::MakeUnusedNidFilter()->Filter(references, bytes, input.Text, input.TextVaddr);
    }, "segment address overflow", "Default filter accepted a wrapping PT_TLS range");
    requireFailureMessage([&] {
        Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr);
    }, "segment address overflow", "Strict filter accepted a wrapping PT_TLS range");
}

void tlsZeroFillTailRetained() {
    auto input = fixture();
    emit(input, 0, {0x64, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00});
    emit(input, 9, {0xC3});
    const std::vector<Relinker::NidReference> references = {
        {"init", {}, 6, 0x300, 0x2000, 0}, {"tail", {}, 6, 0x318, 0x2018, 0}, {"outside", {}, 6, 0x330, 0x2040, 0}};
    const auto bytes = elfFixtureWithTls(input, 0x2000, 0x10, 0x30);
    for (const auto filter : {Relinker::MakeUnusedNidFilter(), Relinker::MakeStrictUnusedNidFilter(testProgress)}) {
        const auto kept = filter->Filter(references, bytes, input.Text, input.TextVaddr);
        std::set<std::uint64_t> keptSlots;
        for (const auto& reference : kept) keptSlots.insert(reference.RelocationAddress);
        require(keptSlots == std::set<std::uint64_t>{0x2000, 0x2018},
                "FS TLS read dropped an import in the zero-filled TLS tail");
    }
}

void tlsSlotStraddlingImageRetained() {
    auto input = fixture();
    input.ImportSlots = {0x1ffc, 0x2000, 0x2020};
    input.TlsModeled = true;
    input.TlsImages = {{0x2000, 0x2010}};
    emit(input, 0, {0x64, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00});
    emit(input, 9, {0xC3});
    require(AnalyzeStrictReachability(input).ImportSlots == std::set<std::uint64_t>{0x1ffc, 0x2000},
            "FS TLS read dropped an import whose slot straddles the TLS image start");
}

void tlsSlotOverlapThroughElf() {
    auto input = fixture();
    emit(input, 0, {0x64, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00});
    emit(input, 9, {0xC3});
    const std::vector<Relinker::NidReference> references = {
        {"straddle", {}, 6, 0x300, 0x2004, 0}, {"resident", {}, 6, 0x318, 0x2008, 0}, {"outside", {}, 6, 0x330, 0x2020, 0}};
    const auto bytes = elfFixtureWithTls(input, 0x2008, 0x10);
    for (const auto filter : {Relinker::MakeUnusedNidFilter(), Relinker::MakeStrictUnusedNidFilter(testProgress)}) {
        const auto kept = filter->Filter(references, bytes, input.Text, input.TextVaddr);
        std::set<std::uint64_t> keptSlots;
        for (const auto& reference : kept) keptSlots.insert(reference.RelocationAddress);
        require(keptSlots == std::set<std::uint64_t>{0x2004, 0x2008},
                "ELF filter dropped an import whose slot straddles the TLS image start");
    }
}

void segmentRelativeBaseAndReachability() {
    for (const std::uint8_t segment : {0x64, 0x65}) {
        for (const bool address32 : {false, true}) {
            for (const bool relative : {false, true}) {
                auto input = fixture();
                input.TlsModeled = true;
                std::vector<std::uint8_t> instruction{segment};
                instruction.reserve(15);
                if (address32) instruction.push_back(0x67);
                instruction.insert(instruction.end(), {0x48, 0x8b});
                if (relative) {
                    instruction.push_back(0x05);
                    const auto displacementOffset = instruction.size();
                    instruction.resize(displacementOffset + 4);
                    write(instruction, displacementOffset, static_cast<std::int32_t>(0x2000 - input.TextVaddr - 16 - instruction.size()));
                } else {
                    instruction.push_back(0x00);
                }
                std::copy(instruction.begin(), instruction.end(), input.Text.begin() + 16);
                input.Text[16 + instruction.size()] = 0xc3;
                input.Text[0] = 0xc3;
                const std::vector<Relinker::NidReference> references = {
                    {"zeroBase", {}, 6, 0x300, 0x2000, 0}, {"nonzeroBase", {}, 6, 0x318, 0x2008, 0}};
                for (const bool reachable : {false, true}) {
                    if (reachable) input.Entries[0] = input.TextVaddr + 16;
                    const auto expected = reachable && segment == 0x65 ? input.ImportSlots : std::set<std::uint64_t>{};
                    const auto analysis = AnalyzeStrictReachability(input);
                    require(analysis.ImportSlots == expected, "Strict filter lost unknown-base imports or treated dead access as live");
                    const auto bytes = elfFixture(input);
                    for (const auto filter : {Relinker::MakeUnusedNidFilter(), Relinker::MakeStrictUnusedNidFilter(testProgress)}) {
                        const auto kept = filter->Filter(references, bytes, input.Text, input.TextVaddr);
                        std::set<std::uint64_t> keptSlots;
                        for (const auto& reference : kept) keptSlots.insert(reference.RelocationAddress);
                        require(keptSlots == expected, "ELF filter lost unknown-base imports or treated dead access as live");
                        if (reachable && segment == 0x65) {
                            for (const std::uint64_t segmentBase : {0, 8}) {
                                const auto linearAddress = segmentBase + 0x2000;
                                require(keptSlots.contains(linearAddress), "Valid zero/nonzero-base import access was removed");
                            }
                        }
                    }
                }
            }
        }
    }
    for (const auto opcode : {std::vector<std::uint8_t>{0x48, 0x8b, 0xc0}, std::vector<std::uint8_t>{0x0f, 0x1f, 0x00}}) {
        for (const std::uint8_t segment : {0x64, 0x65}) {
            auto input = fixture();
            input.Text[0] = segment;
            std::copy(opcode.begin(), opcode.end(), input.Text.begin() + 1);
            input.Text[opcode.size() + 1] = 0xc3;
            require(AnalyzeStrictReachability(input).ImportSlots.empty(), "Non-memory segment prefix disabled strict filtering");
            const auto bytes = elfFixture(input);
            const std::vector<Relinker::NidReference> references = {{"dead", {}, 6, 0x300, 0x2000, 0}};
            require(Relinker::MakeUnusedNidFilter()->Filter(references, bytes, input.Text, input.TextVaddr).empty(),
                    "Non-memory segment prefix disabled CFG filtering");
        }
    }
}

void filterCallbackDataImports() {
    auto input = fixture();
    ripOperand(input, 0, {0x48, 0x8D, 0x3D}, 0x1020);
    emit(input, 7, {0xC3});
    ripOperand(input, 32, {0x48, 0x8B, 0x05}, 0x2000);
    emit(input, 39, {0xC3});
    ripOperand(input, 48, {0x48, 0x8B, 0x05}, 0x2008);
    emit(input, 55, {0xC3});
    const auto bytes = elfFixture(input);
    for (const std::uint32_t relocationType : {1, 6}) {
        const std::vector<Relinker::NidReference> references = {{"callbackData", {}, relocationType, 0x300, 0x2000, 0}, {"deadData", {}, relocationType, 0x318, 0x2008, 0}};
        const auto filtered = Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr);
        require(filtered.size() == 1 && filtered[0].Nid == references[0].Nid, "Strict ELF filter lost callback data or retained unreachable data");
    }
}

void filterIndirectDataImports() {
    auto input = fixture();
    ripOperand(input, 0, {0x48, 0x8D, 0x05}, 0x2010);
    emit(input, 7, {0xFF, 0x50, 0x08, 0xC3});
    const std::vector<Relinker::NidReference> references = {{"structureField", {}, 1, 0x300, 0x2018, 0}, {"unusedGot", {}, 6, 0x318, 0x2008, 0}};
    const auto filtered = Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, elfFixture(input), input.Text, input.TextVaddr);
    require(filtered.size() == 1 && filtered[0].Nid == references[0].Nid, "Strict ELF filter lost an import behind a non-pointer structure field or retained an unused GOT import");
}

void filterAndPltCompaction() {
    auto input = fixture();
    importThunk(input, 0, 0x2000);
    importThunk(input, 16, 0x2008);
    const auto bytes = elfFixture(input);
    const std::vector<Relinker::NidReference> references = {{"live", {}, 7, 0x300, 0x2000, 0}, {"dead", {}, 7, 0x318, 0x2008, 0}};
    const auto filtered = Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr);
    require(filtered.size() == 1 && filtered[0].Nid == references[0].Nid, "Strict ELF filter did not remove only the dead PLT import");
    for (std::size_t index = 0; index < references.size(); ++index) {
        const auto offset = index * 16;
        emit(input, offset + 6, {0x68, 0, 0, 0, 0, 0xE9, 0, 0, 0, 0});
        write<std::uint32_t>(input.Text, offset + 7, static_cast<std::uint32_t>(index));
    }
    const std::vector<Relinker::NidReference> kept = {references[1]};
    auto compacted = Relinker::UnusedNidFilter::CompactPlt(references, kept, input.Text, input.TextVaddr, 0, 0x300);
    require(compacted.SlotCount == 1 && compacted.References[0].RelocationTableOffset == 0x300, "PLT relocation indices were not compacted");
    auto invalidThunks = input.Text;
    write<std::uint32_t>(invalidThunks, 23, 99);
    requireFailure([&] { Relinker::UnusedNidFilter::CompactPlt(references, kept, invalidThunks, input.TextVaddr, 0, 0x300); }, "Mismatched original PLT index was accepted");
    for (const auto& patch : compacted.Patches)
        std::copy(patch.Bytes.begin(), patch.Bytes.end(), input.Text.begin() + static_cast<std::ptrdiff_t>(patch.Offset));
    std::uint32_t newIndex;
    std::memcpy(&newIndex, input.Text.data() + 23, sizeof(newIndex));
    require(newIndex == 0 && input.Text[0] == 0x0F && input.Text[1] == 0x0B && input.Text[6] == 0x0F && input.Text[7] == 0x0B, "PLT thunk index or removed thunk traps are incorrect");
    Relinker::SysVDynamicSectionBuilder builder;
    const auto section = builder.BuildDynamicSection(compacted.References, {}, 0x300, compacted.SlotCount);
    require(section.RelaPltData.size() == 24 && section.DynSymData.size() == 48, "Compacted PLT retained a dead dynamic symbol");
    auto truncated = bytes;
    truncated.resize(70);
    requireFailure([&] { Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, truncated, input.Text, input.TextVaddr); }, "Truncated ELF was accepted");
    auto exceptional = bytes;
    write<std::uint16_t>(exceptional, 56, 3);
    write<std::uint32_t>(exceptional, 176, 0x6474E550);
    write<std::uint64_t>(exceptional, 184, 0x380);
    write<std::uint64_t>(exceptional, 208, 8);
    requireFailure([&] { Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, exceptional, input.Text, input.TextVaddr); }, "Exception metadata was ignored");
}

void relativeTableTargetsBounds() {
    using Relinker::UnusedNidFilter::StrictDataRegion;
    using Relinker::UnusedNidFilter::ReadRelativeTableTargets;

    std::vector<std::uint8_t> tableBytes(16);
    write<std::int32_t>(tableBytes, 0, 0x100);
    write<std::int32_t>(tableBytes, 4, -0x80);
    write<std::int32_t>(tableBytes, 8, 0x500);
    write<std::int32_t>(tableBytes, 12, 0x20);

    const std::vector<StrictDataRegion> data = {
        {0x2000, tableBytes}
    };

    const auto targets = ReadRelativeTableTargets(data, 0x2000, 0x1000, 0x2000);
    require(targets == std::vector<std::uint64_t>{0x2100, 0x1F80, 0x2500, 0x2020},
            "Valid relative table targets were not read");

    const auto bounded = ReadRelativeTableTargets(data, 0x2000, 0x1000, 0x1200);
    require(bounded == std::vector<std::uint64_t>{0x2100, 0x1F80},
            "Relative table reading did not terminate when target fell outside the text section");

    requireFailure([&] {
        ReadRelativeTableTargets(data, 0x2000, 0x1000, 0);
    }, "Zero text size was accepted by relative table reader");

    requireFailure([&] {
        ReadRelativeTableTargets(data, 0x2000, std::numeric_limits<std::uint64_t>::max() - 0x10, 0x100);
    }, "Wrapping text range was accepted by relative table reader");

    std::vector<std::uint8_t> discBytes(4);
    write<std::int32_t>(discBytes, 0, 0x8);
    const std::vector<StrictDataRegion> discData = {
        {std::numeric_limits<std::uint64_t>::max() - 0x20, discBytes}
    };
    requireFailure([&] {
        ReadRelativeTableTargets(discData, std::numeric_limits<std::uint64_t>::max() - 0x20, std::numeric_limits<std::uint64_t>::max() - 0x30, 0x100);
    }, "Wrapping text range was accepted by relative table reader");

    const auto missingBase = ReadRelativeTableTargets(data, 0x3000, 0x1000, 0x2000);
    require(missingBase.empty(), "Table base outside data regions returned targets");

    const auto unalignedEnd = ReadRelativeTableTargets(data, 0x200D, 0x1000, 0x2000);
    require(unalignedEnd.empty(), "Table base with fewer than four bytes remaining returned targets");

    std::vector<std::uint8_t> wrapBytes(8);
    write<std::int32_t>(wrapBytes, 0, 0x1080);
    write<std::int32_t>(wrapBytes, 4, -0x200);
    const std::vector<StrictDataRegion> wrapData = {
        {std::numeric_limits<std::uint64_t>::max() - 0x7F, wrapBytes}
    };
    const auto modularWrap = ReadRelativeTableTargets(wrapData, std::numeric_limits<std::uint64_t>::max() - 0x7F, 0x1000, 0x200);
    require(modularWrap == std::vector<std::uint64_t>{0x1000},
            "Modular two's-complement displacement wrapping across the address boundary was lost");

    std::vector<std::uint8_t> code(0x20, 0xCC);
    write<std::int32_t>(code, 0x10, -0x10);
    write<std::int32_t>(code, 0x14, 0);
    write<std::int32_t>(code, 0x18, -0x8);
    require(ReadRelativeTableTargets(code, 0x1010, 0x1000) == std::vector<std::uint64_t>{0x1000},
            "Relative table reading in the code did not terminate at an entry pointing into the table");

    requireFailure([&] {
        ReadRelativeTableTargets(std::vector<std::uint8_t>{}, 0x1000, 0x1000);
    }, "Empty code was accepted by relative table reader");

    requireFailure([&] {
        ReadRelativeTableTargets(code, std::numeric_limits<std::uint64_t>::max() - 0x10, std::numeric_limits<std::uint64_t>::max() - 0x10);
    }, "Wrapping code range was accepted by relative table reader");
}

void pltCompactorBounds() {
    const std::vector<std::uint8_t> text(64, 0x90);
    const std::vector<Relinker::NidReference> emptyReferences;

    requireFailure([&] {
        Relinker::UnusedNidFilter::CompactPlt(emptyReferences, emptyReferences, text, std::numeric_limits<std::uint64_t>::max() - 10, 0, 0x300);
    }, "Wrapping text section virtual address range was accepted by PLT compactor");

    requireFailure([&] {
        Relinker::UnusedNidFilter::CompactPlt(emptyReferences, emptyReferences, text, 0x1000, std::numeric_limits<std::uint64_t>::max() - 10, 0x300);
    }, "Overflowing text section file byte offset was accepted by PLT compactor");
}

void relativeRelocationTableBounds() {
    std::vector<std::uint8_t> bytes(0x400, 0);
    bytes[0] = 0x7F;
    bytes[1] = 'E';
    bytes[2] = 'L';
    bytes[3] = 'F';
    bytes[4] = 2;
    bytes[5] = 1;
    bytes[6] = 1;
    write<std::uint16_t>(bytes, 16, 3);
    write<std::uint16_t>(bytes, 18, 62);
    write<std::uint32_t>(bytes, 20, 1);
    write<std::uint64_t>(bytes, 32, 64);
    write<std::uint16_t>(bytes, 52, 64);
    write<std::uint16_t>(bytes, 54, 56);
    write<std::uint16_t>(bytes, 56, 2);

    write<std::uint32_t>(bytes, 64, 1);
    write<std::uint32_t>(bytes, 68, 7);
    write<std::uint64_t>(bytes, 72, 0x200);
    write<std::uint64_t>(bytes, 80, 0x1000);
    write<std::uint64_t>(bytes, 96, 0x100);
    write<std::uint64_t>(bytes, 104, 0x100);

    write<std::uint32_t>(bytes, 120, 2);
    write<std::uint32_t>(bytes, 124, 6);
    write<std::uint64_t>(bytes, 128, 0x100);
    write<std::uint64_t>(bytes, 136, 0x2000);
    write<std::uint64_t>(bytes, 152, 0x80);
    write<std::uint64_t>(bytes, 160, 0x80);

    write<std::int64_t>(bytes, 0x100, 7);
    write<std::uint64_t>(bytes, 0x108, 0x10E8);
    write<std::int64_t>(bytes, 0x110, 8);
    write<std::uint64_t>(bytes, 0x118, 24);
    write<std::int64_t>(bytes, 0x120, 0);
    write<std::uint64_t>(bytes, 0x128, 0);

    write<std::uint64_t>(bytes, 0x2E8, 0x5000);
    write<std::uint64_t>(bytes, 0x2F0, 8);
    write<std::int64_t>(bytes, 0x2F8, 0x6000);

    write<std::uint64_t>(bytes, 0x300, 0x7000);
    write<std::uint64_t>(bytes, 0x308, 8);
    write<std::int64_t>(bytes, 0x310, 0x8000);

    auto valid = Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(bytes);
    require(valid->TargetOfSlot(0x5000) == 0x6000, "Valid relative relocation was not indexed");
    require(!valid->TargetOfSlot(0x7000).has_value(), "Out of segment relocation was indexed in valid table");

    auto emptyRelocationTable = bytes;
    write<std::uint64_t>(emptyRelocationTable, 0x108, ~std::uint64_t{0});
    write<std::uint64_t>(emptyRelocationTable, 0x118, 0);
    auto emptyIndex = Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(emptyRelocationTable);
    require(!emptyIndex->TargetOfSlot(0x5000).has_value(),
            "Empty relocation table was unexpectedly parsed");

    auto overextended = bytes;
    write<std::uint64_t>(overextended, 0x118, 48);
    requireFailure([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(overextended); }, "Relocation table extending beyond PT_LOAD was accepted");

    auto badSize = bytes;
    write<std::uint64_t>(badSize, 0x118, 25);
    requireFailure([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(badSize); }, "Unaligned relocation table size was accepted");

    auto validRelaEnt = bytes;
    write<std::int64_t>(validRelaEnt, 0x120, 9);
    write<std::uint64_t>(validRelaEnt, 0x128, 24);
    write<std::int64_t>(validRelaEnt, 0x130, 0);
    write<std::uint64_t>(validRelaEnt, 0x138, 0);
    auto indexRelaEnt = Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(validRelaEnt);
    require(indexRelaEnt->TargetOfSlot(0x5000) == 0x6000, "Valid DT_RELAENT = 24 was not accepted");

    auto badRelaEnt = bytes;
    write<std::int64_t>(badRelaEnt, 0x120, 9);
    write<std::uint64_t>(badRelaEnt, 0x128, 16);
    write<std::int64_t>(badRelaEnt, 0x130, 0);
    write<std::uint64_t>(badRelaEnt, 0x138, 0);
    requireFailureMessage([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(badRelaEnt); }, "Unsupported DT_RELAENT value: 16", "Invalid DT_RELAENT was accepted");

    auto conflictingRelaEnt = bytes;
    write<std::int64_t>(conflictingRelaEnt, 0x120, 9);
    write<std::uint64_t>(conflictingRelaEnt, 0x128, 24);
    write<std::int64_t>(conflictingRelaEnt, 0x130, 9);
    write<std::uint64_t>(conflictingRelaEnt, 0x138, 32);
    write<std::int64_t>(conflictingRelaEnt, 0x140, 0);
    write<std::uint64_t>(conflictingRelaEnt, 0x148, 0);
    requireFailureMessage([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(conflictingRelaEnt); }, "Conflicting duplicate DT_RELAENT tags", "Conflicting DT_RELAENT was accepted");

    auto relaEntConflictLastValid = bytes;
    write<std::int64_t>(relaEntConflictLastValid, 0x100, 0x9);
    write<std::uint64_t>(relaEntConflictLastValid, 0x108, 32);
    write<std::int64_t>(relaEntConflictLastValid, 0x110, 0x9);
    write<std::uint64_t>(relaEntConflictLastValid, 0x118, 24);
    write<std::int64_t>(relaEntConflictLastValid, 0x120, 0x0);
    write<std::uint64_t>(relaEntConflictLastValid, 0x128, 0);
    requireFailureMessage([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(relaEntConflictLastValid); }, "Conflicting duplicate DT_RELAENT tags", "Conflicting DT_RELAENT ending in 24 was accepted");

    auto osRelaEntConflictLastValid = bytes;
    write<std::int64_t>(osRelaEntConflictLastValid, 0x100, 0x61000033);
    write<std::uint64_t>(osRelaEntConflictLastValid, 0x108, 32);
    write<std::int64_t>(osRelaEntConflictLastValid, 0x110, 0x61000033);
    write<std::uint64_t>(osRelaEntConflictLastValid, 0x118, 24);
    write<std::int64_t>(osRelaEntConflictLastValid, 0x120, 0x0);
    write<std::uint64_t>(osRelaEntConflictLastValid, 0x128, 0);
    requireFailureMessage([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(osRelaEntConflictLastValid); }, "Conflicting duplicate DT_OS_RELAENT tags", "Conflicting DT_OS_RELAENT ending in 24 was accepted");

    auto bothRelaEntVariants = bytes;
    write<std::int64_t>(bothRelaEntVariants, 0x120, 9);
    write<std::uint64_t>(bothRelaEntVariants, 0x128, 24);
    write<std::int64_t>(bothRelaEntVariants, 0x130, 0x61000033);
    write<std::uint64_t>(bothRelaEntVariants, 0x138, 24);
    write<std::int64_t>(bothRelaEntVariants, 0x140, 0);
    write<std::uint64_t>(bothRelaEntVariants, 0x148, 0);
    requireFailureMessage([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(bothRelaEntVariants); }, "Both DT_OS_ and DT_ variants present for DT_RELAENT", "Both DT_OS_ and DT_ variants for DT_RELAENT was accepted");

    auto relaEntBothVariantsWithoutTable = bytes;
    write<std::int64_t>(relaEntBothVariantsWithoutTable, 0x100, 0x9);
    write<std::uint64_t>(relaEntBothVariantsWithoutTable, 0x108, 24);
    write<std::int64_t>(relaEntBothVariantsWithoutTable, 0x110, 0x61000033);
    write<std::uint64_t>(relaEntBothVariantsWithoutTable, 0x118, 24);
    write<std::int64_t>(relaEntBothVariantsWithoutTable, 0x120, 0x0);
    write<std::uint64_t>(relaEntBothVariantsWithoutTable, 0x128, 0);
    requireFailureMessage([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(relaEntBothVariantsWithoutTable); }, "Both DT_OS_ and DT_ variants present for DT_RELAENT", "Both DT_RELAENT variants without a RELA table were accepted");

    auto mismatchedRelaEnt = bytes;
    write<std::int64_t>(mismatchedRelaEnt, 0x120, 0x61000033);
    write<std::uint64_t>(mismatchedRelaEnt, 0x128, 24);
    write<std::int64_t>(mismatchedRelaEnt, 0x130, 0);
    write<std::uint64_t>(mismatchedRelaEnt, 0x138, 0);
    requireFailureMessage([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(mismatchedRelaEnt); }, "Mismatched DT_RELA and DT_RELAENT tag variants", "Mismatched DT_RELA and DT_RELAENT was accepted");

    auto validPltRel = bytes;
    write<std::int64_t>(validPltRel, 0x100, 23);
    write<std::uint64_t>(validPltRel, 0x108, 0x10E8);
    write<std::int64_t>(validPltRel, 0x110, 2);
    write<std::uint64_t>(validPltRel, 0x118, 24);
    write<std::int64_t>(validPltRel, 0x120, 20);
    write<std::uint64_t>(validPltRel, 0x128, 7);
    write<std::int64_t>(validPltRel, 0x130, 0);
    write<std::uint64_t>(validPltRel, 0x138, 0);
    auto indexPltRel = Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(validPltRel);
    require(indexPltRel->TargetOfSlot(0x5000) == 0x6000, "Valid DT_PLTREL = 7 was not accepted");

    auto badPltRel = bytes;
    write<std::int64_t>(badPltRel, 0x100, 23);
    write<std::uint64_t>(badPltRel, 0x108, 0x10E8);
    write<std::int64_t>(badPltRel, 0x110, 2);
    write<std::uint64_t>(badPltRel, 0x118, 24);
    write<std::int64_t>(badPltRel, 0x120, 20);
    write<std::uint64_t>(badPltRel, 0x128, 17);
    write<std::int64_t>(badPltRel, 0x130, 0);
    write<std::uint64_t>(badPltRel, 0x138, 0);
    requireFailureMessage([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(badPltRel); }, "Unsupported DT_PLTREL type: 17; expected DT_RELA (7)", "Unsupported DT_PLTREL type was accepted");

    auto pltRelConflictLastValid = bytes;
    write<std::int64_t>(pltRelConflictLastValid, 0x100, 0x14);
    write<std::uint64_t>(pltRelConflictLastValid, 0x108, 17);
    write<std::int64_t>(pltRelConflictLastValid, 0x110, 0x14);
    write<std::uint64_t>(pltRelConflictLastValid, 0x118, 7);
    write<std::int64_t>(pltRelConflictLastValid, 0x120, 0x0);
    write<std::uint64_t>(pltRelConflictLastValid, 0x128, 0);
    requireFailureMessage([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(pltRelConflictLastValid); }, "Conflicting duplicate DT_PLTREL tags", "Conflicting DT_PLTREL ending in DT_RELA was accepted");

    auto osPltRelConflictLastValid = bytes;
    write<std::int64_t>(osPltRelConflictLastValid, 0x100, 0x6100002B);
    write<std::uint64_t>(osPltRelConflictLastValid, 0x108, 17);
    write<std::int64_t>(osPltRelConflictLastValid, 0x110, 0x6100002B);
    write<std::uint64_t>(osPltRelConflictLastValid, 0x118, 7);
    write<std::int64_t>(osPltRelConflictLastValid, 0x120, 0x0);
    write<std::uint64_t>(osPltRelConflictLastValid, 0x128, 0);
    requireFailureMessage([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(osPltRelConflictLastValid); }, "Conflicting duplicate DT_OS_PLTREL tags", "Conflicting DT_OS_PLTREL ending in DT_RELA was accepted");

    auto pltRelBothVariantsWithoutTable = bytes;
    write<std::int64_t>(pltRelBothVariantsWithoutTable, 0x100, 0x14);
    write<std::uint64_t>(pltRelBothVariantsWithoutTable, 0x108, 7);
    write<std::int64_t>(pltRelBothVariantsWithoutTable, 0x110, 0x6100002B);
    write<std::uint64_t>(pltRelBothVariantsWithoutTable, 0x118, 7);
    write<std::int64_t>(pltRelBothVariantsWithoutTable, 0x120, 0x0);
    write<std::uint64_t>(pltRelBothVariantsWithoutTable, 0x128, 0);
    requireFailureMessage([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(pltRelBothVariantsWithoutTable); }, "Both DT_OS_ and DT_ variants present for DT_PLTREL", "Both DT_PLTREL variants without a PLT table were accepted");

    auto jmprelWithOsPltRel = bytes;
    write<std::int64_t>(jmprelWithOsPltRel, 0x100, 0x17);
    write<std::uint64_t>(jmprelWithOsPltRel, 0x108, 0x10E8);
    write<std::int64_t>(jmprelWithOsPltRel, 0x110, 0x2);
    write<std::uint64_t>(jmprelWithOsPltRel, 0x118, 24);
    write<std::int64_t>(jmprelWithOsPltRel, 0x120, 0x6100002B);
    write<std::uint64_t>(jmprelWithOsPltRel, 0x128, 7);
    write<std::int64_t>(jmprelWithOsPltRel, 0x130, 0x0);
    write<std::uint64_t>(jmprelWithOsPltRel, 0x138, 0);
    requireFailureMessage([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(jmprelWithOsPltRel); }, "Mismatched DT_JMPREL and DT_PLTREL tag variants", "Mismatched DT_JMPREL and DT_PLTREL variants were accepted");

    auto consistentEntryTagsWithoutTables = bytes;
    write<std::int64_t>(consistentEntryTagsWithoutTables, 0x100, 0x9);
    write<std::uint64_t>(consistentEntryTagsWithoutTables, 0x108, 24);
    write<std::int64_t>(consistentEntryTagsWithoutTables, 0x110, 0x9);
    write<std::uint64_t>(consistentEntryTagsWithoutTables, 0x118, 24);
    write<std::int64_t>(consistentEntryTagsWithoutTables, 0x120, 0x14);
    write<std::uint64_t>(consistentEntryTagsWithoutTables, 0x128, 7);
    write<std::int64_t>(consistentEntryTagsWithoutTables, 0x130, 0x14);
    write<std::uint64_t>(consistentEntryTagsWithoutTables, 0x138, 7);
    write<std::int64_t>(consistentEntryTagsWithoutTables, 0x140, 0x0);
    write<std::uint64_t>(consistentEntryTagsWithoutTables, 0x148, 0);
    (void)Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(consistentEntryTagsWithoutTables);

    auto unsupportedRel = bytes;
    write<std::int64_t>(unsupportedRel, 0x120, 17);
    write<std::uint64_t>(unsupportedRel, 0x128, 0x10E8);
    write<std::int64_t>(unsupportedRel, 0x130, 0);
    write<std::uint64_t>(unsupportedRel, 0x138, 0);
    requireFailureMessage([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(unsupportedRel); }, "DT_REL relocations are not supported", "DT_REL relocations were accepted");

    auto pltOverextended = bytes;
    write<std::int64_t>(pltOverextended, 0x100, 23);
    write<std::uint64_t>(pltOverextended, 0x108, 0x10E8);
    write<std::int64_t>(pltOverextended, 0x110, 2);
    write<std::uint64_t>(pltOverextended, 0x118, 48);
    requireFailure([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(pltOverextended); }, "PLT relocation table extending beyond PT_LOAD was accepted");

    auto pltBadSize = bytes;
    write<std::int64_t>(pltBadSize, 0x100, 23);
    write<std::uint64_t>(pltBadSize, 0x108, 0x10E8);
    write<std::int64_t>(pltBadSize, 0x110, 2);
    write<std::uint64_t>(pltBadSize, 0x118, 1);
    requireFailure([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(pltBadSize); }, "Unaligned PLT relocation table size was accepted");

    auto overflowSize = bytes;
    write<std::uint64_t>(overflowSize, 0x118, (~std::uint64_t{0} / 24) * 24);
    requireFailure([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(overflowSize); }, "Relocation table size near UINT64_MAX was accepted");

    auto overflowRelaVa = bytes;
    write<std::uint64_t>(overflowRelaVa, 0x108, ~std::uint64_t{0} - 15);
    requireFailure([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(overflowRelaVa); }, "Relocation table vaddr near UINT64_MAX was accepted");

    auto overflowLoadOffset = bytes;
    write<std::uint64_t>(overflowLoadOffset, 72, ~std::uint64_t{0} - 16);
    requireFailure([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(overflowLoadOffset); }, "PT_LOAD file offset near UINT64_MAX was accepted");

    auto overflowLoadSize = bytes;
    write<std::uint64_t>(overflowLoadSize, 96, ~std::uint64_t{0} - 16);
    write<std::uint64_t>(overflowLoadSize, 0x118, 0x300);
    requireFailure([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(overflowLoadSize); }, "Relocation table beyond file with fileSize near UINT64_MAX was accepted");

    auto overflowDynamicOffset = bytes;
    write<std::uint64_t>(overflowDynamicOffset, 128, ~std::uint64_t{0} - 16);
    requireFailure([&] { Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(overflowDynamicOffset); }, "PT_DYNAMIC offset near UINT64_MAX was accepted");
}

void sceDynlibDataOffsets() {
    auto input = fixture();
    emit(input, 0, {0xC3});
    importThunk(input, 16, 0x2000);
    auto bytes = elfFixture(input);
    bytes.resize(0xA00);
    write<std::uint16_t>(bytes, 56, 4);
    write<std::uint32_t>(bytes, 176, 2);
    write<std::uint32_t>(bytes, 180, 6);
    write<std::uint64_t>(bytes, 184, 0x300);
    write<std::uint64_t>(bytes, 192, 0x2000);
    write<std::uint64_t>(bytes, 208, 0x40);
    write<std::uint64_t>(bytes, 216, 0x40);
    write<std::uint64_t>(bytes, 224, 8);
    write<std::uint32_t>(bytes, 232, 0x61000000);
    write<std::uint32_t>(bytes, 236, 4);
    write<std::uint64_t>(bytes, 240, 0x500);
    write<std::uint64_t>(bytes, 264, 0x500);
    write<std::uint64_t>(bytes, 272, 0x500);
    write<std::uint64_t>(bytes, 280, 0x10);
    write<std::int64_t>(bytes, 0x300, 0x6100002F);
    write<std::uint64_t>(bytes, 0x308, 0x400);
    write<std::int64_t>(bytes, 0x310, 0x61000031);
    write<std::uint64_t>(bytes, 0x318, 24);
    write<std::int64_t>(bytes, 0x320, 0x61000033);
    write<std::uint64_t>(bytes, 0x328, 24);
    write<std::uint64_t>(bytes, 0x900, 0x2040);
    write<std::uint64_t>(bytes, 0x908, 8);
    write<std::uint64_t>(bytes, 0x910, 0x1010);

    std::string failures;
    try {
        const auto index = Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(bytes);
        if (index->TargetOfSlot(0x2040) != 0x1010) failures += "SCE relative relocation was not indexed; ";
    } catch (const std::exception& error) {
        failures += std::string("SCE relative relocation index: ") + error.what() + "; ";
    }
    try {
        const std::vector<Relinker::NidReference> references = {{"live", {}, 6, 0x900, 0x2000, 0}};
        const auto filtered = Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr);
        if (filtered.size() != 1) failures += "SCE relocation target did not keep its import";
    } catch (const std::exception& error) {
        failures += std::string("SCE strict filter: ") + error.what();
    }
    require(failures.empty(), failures.c_str());

    auto noSegment = bytes;
    write<std::uint32_t>(noSegment, 232, 0x6FFFFF01);
    write<std::uint64_t>(noSegment, 0x308, 0x900);
    require(Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(noSegment)->TargetOfSlot(0x2040) == 0x1010,
            "SCE relocation without PT_SCE_DYNLIBDATA was not read at its absolute file offset");
    const std::vector<Relinker::NidReference> references = {{"live", {}, 6, 0x900, 0x2000, 0}};
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, noSegment, input.Text, input.TextVaddr).size() == 1,
            "Strict filter lost an SCE relocation without PT_SCE_DYNLIBDATA");

    auto jmprel = bytes;
    write<std::uint64_t>(jmprel, 208, 0x60);
    write<std::uint64_t>(jmprel, 216, 0x60);
    write<std::uint64_t>(jmprel, 0x318, 0);
    write<std::int64_t>(jmprel, 0x330, 0x61000029);
    write<std::uint64_t>(jmprel, 0x338, 0x430);
    write<std::int64_t>(jmprel, 0x340, 0x6100002D);
    write<std::uint64_t>(jmprel, 0x348, 24);
    write<std::uint64_t>(jmprel, 0x930, 0x2050);
    write<std::uint64_t>(jmprel, 0x938, 8);
    write<std::uint64_t>(jmprel, 0x940, 0x1010);
    require(Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(jmprel)->TargetOfSlot(0x2050) == 0x1010,
            "SCE JMPREL table was not read at its segment-relative file offset");
    write<std::uint64_t>(jmprel, 0x338, 0x4F0);
    requireFailure([&] { (void)Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(jmprel); },
                   "SCE JMPREL table past the end of the file was accepted");

    auto emptyJmprel = jmprel;
    write<std::uint64_t>(emptyJmprel, 0x338, 0x430);
    write<std::uint64_t>(emptyJmprel, 0x348, 0);
    require(!Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(emptyJmprel)->TargetOfSlot(0x2050),
            "Valid empty SCE JMPREL table was rejected or parsed");
    write<std::uint64_t>(emptyJmprel, 0x338, 0x501);
    requireFailure([&] { (void)Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(emptyJmprel); },
                   "Empty SCE JMPREL table past the file was accepted");
    write<std::uint64_t>(emptyJmprel, 0x338, std::numeric_limits<std::uint64_t>::max());
    requireFailure([&] { (void)Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(emptyJmprel); },
                   "Empty SCE JMPREL table with overflowing offset was accepted");

    auto validOsPltRel = jmprel;
    write<std::uint64_t>(validOsPltRel, 0x338, 0x430);
    write<std::uint64_t>(validOsPltRel, 208, 0x80);
    write<std::uint64_t>(validOsPltRel, 216, 0x80);
    write<std::int64_t>(validOsPltRel, 0x350, 0x6100002B);
    write<std::uint64_t>(validOsPltRel, 0x358, 7);
    write<std::int64_t>(validOsPltRel, 0x360, 0);
    write<std::uint64_t>(validOsPltRel, 0x368, 0);
    require(Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(validOsPltRel)->TargetOfSlot(0x2050) == 0x1010,
            "Valid DT_OS_PLTREL = 7 was not accepted");

    auto emptyRela = bytes;
    write<std::uint64_t>(emptyRela, 0x318, 0);
    require(!Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(emptyRela)->TargetOfSlot(0x2040),
            "Valid empty SCE RELA table was rejected or parsed");
    write<std::uint64_t>(emptyRela, 0x308, 0x501);
    requireFailure([&] { (void)Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(emptyRela); },
                   "Empty SCE RELA table past the file was accepted");
    write<std::uint64_t>(emptyRela, 0x308, std::numeric_limits<std::uint64_t>::max());
    requireFailure([&] { (void)Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(emptyRela); },
                   "Empty SCE RELA table with overflowing offset was accepted");

    auto overflow = bytes;
    write<std::uint64_t>(overflow, 0x308, std::numeric_limits<std::uint64_t>::max());
    requireFailure([&] { (void)Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(overflow); },
                   "SCE relocation file offset overflow was accepted");
    requireFailure([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, overflow, input.Text, input.TextVaddr); },
                   "Strict filter accepted an overflowing SCE table offset");

    auto duplicate = bytes;
    write<std::uint16_t>(duplicate, 56, 5);
    write<std::uint32_t>(duplicate, 288, 0x61000000);
    requireFailure([&] { (void)Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(duplicate); },
                   "Duplicate PT_SCE_DYNLIBDATA segments were accepted");
    requireFailure([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, duplicate, input.Text, input.TextVaddr); },
                   "Strict filter accepted duplicate PT_SCE_DYNLIBDATA segments");

    auto overflowSce = bytes;
    write<std::uint64_t>(overflowSce, 240, ~std::uint64_t{0} - 16);
    requireFailure([&] { (void)Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(overflowSce); },
                   "PT_SCE_DYNLIBDATA offset near UINT64_MAX was accepted");

    auto sceOverextended = bytes;
    write<std::uint64_t>(sceOverextended, 0x318, 0);
    write<std::uint64_t>(sceOverextended, 264, sceOverextended.size() - 0x500 + 1);
    requireFailureMessage([&] { (void)Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(sceOverextended); },
                          "PT_SCE_DYNLIBDATA segment out of bounds",
                          "PT_SCE_DYNLIBDATA extending beyond file was accepted");

    auto relaAtSceEnd = bytes;
    write<std::uint64_t>(relaAtSceEnd, 264, 0x418);
    write<std::uint64_t>(relaAtSceEnd, 272, 0x418);
    require(Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(relaAtSceEnd)->TargetOfSlot(0x2040) == 0x1010,
            "SCE RELA ending exactly at PT_SCE_DYNLIBDATA end was rejected");

    auto relaPastSceEnd = bytes;
    write<std::uint64_t>(relaPastSceEnd, 264, 0x417);
    write<std::uint64_t>(relaPastSceEnd, 272, 0x417);
    requireFailureMessage([&] { (void)Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(relaPastSceEnd); },
                          "Relocation table is outside PT_SCE_DYNLIBDATA",
                          "SCE RELA extending past PT_SCE_DYNLIBDATA into file bytes was accepted");

    auto emptyRelaAtSceEnd = bytes;
    write<std::uint64_t>(emptyRelaAtSceEnd, 264, 0x400);
    write<std::uint64_t>(emptyRelaAtSceEnd, 272, 0x400);
    write<std::uint64_t>(emptyRelaAtSceEnd, 0x318, 0);
    require(!Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(emptyRelaAtSceEnd)->TargetOfSlot(0x2040),
            "Empty SCE RELA at PT_SCE_DYNLIBDATA end was rejected");

    auto emptyRelaPastSceEnd = emptyRelaAtSceEnd;
    write<std::uint64_t>(emptyRelaPastSceEnd, 0x308, 0x401);
    requireFailureMessage([&] { (void)Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(emptyRelaPastSceEnd); },
                          "Relocation table is outside PT_SCE_DYNLIBDATA",
                          "Empty SCE RELA past PT_SCE_DYNLIBDATA inside file was accepted");

    auto jmprelAtSceEnd = jmprel;
    write<std::uint64_t>(jmprelAtSceEnd, 0x338, 0x430);
    write<std::uint64_t>(jmprelAtSceEnd, 264, 0x448);
    write<std::uint64_t>(jmprelAtSceEnd, 272, 0x448);
    require(Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(jmprelAtSceEnd)->TargetOfSlot(0x2050) == 0x1010,
            "SCE JMPREL ending exactly at PT_SCE_DYNLIBDATA end was rejected");

    auto jmprelPastSceEnd = jmprelAtSceEnd;
    write<std::uint64_t>(jmprelPastSceEnd, 264, 0x447);
    write<std::uint64_t>(jmprelPastSceEnd, 272, 0x447);
    requireFailureMessage([&] { (void)Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(jmprelPastSceEnd); },
                          "Relocation table is outside PT_SCE_DYNLIBDATA",
                          "SCE JMPREL extending past PT_SCE_DYNLIBDATA into file bytes was accepted");

    auto emptyJmprelAtSceEnd = jmprelAtSceEnd;
    write<std::uint64_t>(emptyJmprelAtSceEnd, 264, 0x430);
    write<std::uint64_t>(emptyJmprelAtSceEnd, 272, 0x430);
    write<std::uint64_t>(emptyJmprelAtSceEnd, 0x348, 0);
    require(!Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(emptyJmprelAtSceEnd)->TargetOfSlot(0x2050),
            "Empty SCE JMPREL at PT_SCE_DYNLIBDATA end was rejected");

    auto emptyJmprelPastSceEnd = emptyJmprelAtSceEnd;
    write<std::uint64_t>(emptyJmprelPastSceEnd, 0x338, 0x431);
    requireFailureMessage([&] { (void)Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(emptyJmprelPastSceEnd); },
                          "Relocation table is outside PT_SCE_DYNLIBDATA",
                          "Empty SCE JMPREL past PT_SCE_DYNLIBDATA inside file was accepted");

    auto strictRel = bytes;
    write<std::int64_t>(strictRel, 0x320, 17);
    write<std::uint64_t>(strictRel, 0x328, 0);
    requireFailureMessage([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, strictRel, input.Text, input.TextVaddr); },
                          "Strict filter: DT_REL relocations are not supported",
                          "Strict filter accepted DT_REL dynamic tag");

    auto strictBadRelaEnt = bytes;
    write<std::int64_t>(strictBadRelaEnt, 0x300, 0x61000021);
    write<std::int64_t>(strictBadRelaEnt, 0x310, 0x61000021);
    write<std::uint64_t>(strictBadRelaEnt, 0x328, 16);
    requireFailureMessage([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, strictBadRelaEnt, input.Text, input.TextVaddr); },
                          "Strict filter: invalid RELA entry size",
                          "Strict filter accepted invalid DT_OS_RELAENT value");

    auto strictValidRelaEntNoTable = bytes;
    write<std::int64_t>(strictValidRelaEntNoTable, 0x300, 0x61000021);
    write<std::int64_t>(strictValidRelaEntNoTable, 0x310, 0x61000021);
    write<std::uint64_t>(strictValidRelaEntNoTable, 0x328, 24);
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, strictValidRelaEntNoTable, input.Text, input.TextVaddr).empty(),
            "Strict filter failed to filter without relocations");

    auto sectionRelative = bytes;
    write<std::uint64_t>(sectionRelative, 208, 0x70);
    write<std::uint64_t>(sectionRelative, 216, 0x70);
    write<std::int64_t>(sectionRelative, 0x330, 0x61000039);
    write<std::uint64_t>(sectionRelative, 0x338, 0x100);
    write<std::int64_t>(sectionRelative, 0x340, 0x6100003B);
    write<std::uint64_t>(sectionRelative, 0x348, 24);
    write<std::int64_t>(sectionRelative, 0x350, 0x6100003F);
    write<std::uint64_t>(sectionRelative, 0x358, 48);
    write<std::uint8_t>(sectionRelative, 0x61C, 3);
    write<std::uint64_t>(sectionRelative, 0x908, (std::uint64_t{1} << 32) | 8);
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, sectionRelative, input.Text, input.TextVaddr).size() == 1,
            "Strict filter rejected a RELATIVE relocation against a zero-value section symbol");
    auto valuedSection = sectionRelative;
    write<std::uint64_t>(valuedSection, 0x620, 0x10);
    requireFailure([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, valuedSection, input.Text, input.TextVaddr); },
                   "Strict filter accepted a RELATIVE relocation against a section symbol with a value");
    auto untyped = sectionRelative;
    write<std::uint8_t>(untyped, 0x61C, 0);
    requireFailure([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, untyped, input.Text, input.TextVaddr); },
                   "Strict filter accepted a RELATIVE relocation against a non-section symbol");
    auto outside = sectionRelative;
    write<std::uint64_t>(outside, 0x908, (std::uint64_t{2} << 32) | 8);
    requireFailure([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, outside, input.Text, input.TextVaddr); },
                   "Strict filter accepted a RELATIVE relocation symbol outside the symbol table");
}

void strictFilterTableBounds() {
    auto input = fixture();
    emit(input, 0, {0xC3});
    importThunk(input, 16, 0x2000);
    const std::vector<Relinker::NidReference> references = {{"live", {}, 6, 0x900, 0x2000, 0}};

    auto sceBytes = elfFixture(input);
    sceBytes.resize(0xA00);
    write<std::uint16_t>(sceBytes, 56, 4);
    write<std::uint32_t>(sceBytes, 176, 2);
    write<std::uint32_t>(sceBytes, 180, 6);
    write<std::uint64_t>(sceBytes, 184, 0x300);
    write<std::uint64_t>(sceBytes, 192, 0x2000);
    write<std::uint64_t>(sceBytes, 208, 0x80);
    write<std::uint64_t>(sceBytes, 216, 0x80);
    write<std::uint64_t>(sceBytes, 224, 8);
    write<std::uint32_t>(sceBytes, 232, 0x61000000);
    write<std::uint32_t>(sceBytes, 236, 4);
    write<std::uint64_t>(sceBytes, 240, 0x500);
    write<std::uint64_t>(sceBytes, 264, 0x500);
    write<std::uint64_t>(sceBytes, 272, 0x500);
    write<std::uint64_t>(sceBytes, 280, 0x10);
    write<std::int64_t>(sceBytes, 0x300, 0x6100002F);
    write<std::uint64_t>(sceBytes, 0x308, 0x400);
    write<std::int64_t>(sceBytes, 0x310, 0x61000031);
    write<std::uint64_t>(sceBytes, 0x318, 24);
    write<std::int64_t>(sceBytes, 0x320, 0x61000033);
    write<std::uint64_t>(sceBytes, 0x328, 24);
    write<std::uint64_t>(sceBytes, 0x900, 0x2040);
    write<std::uint64_t>(sceBytes, 0x908, 8);
    write<std::uint64_t>(sceBytes, 0x910, 0x1010);

    auto relaAtSceEnd = sceBytes;
    write<std::uint64_t>(relaAtSceEnd, 264, 0x418);
    write<std::uint64_t>(relaAtSceEnd, 272, 0x418);
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, relaAtSceEnd, input.Text, input.TextVaddr).size() == 1,
            "Strict filter rejected SCE RELA ending exactly at PT_SCE_DYNLIBDATA end");

    auto relaPastSceEnd = sceBytes;
    write<std::uint64_t>(relaPastSceEnd, 264, 0x417);
    write<std::uint64_t>(relaPastSceEnd, 272, 0x417);
    requireFailureMessage([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, relaPastSceEnd, input.Text, input.TextVaddr); },
                          "Strict filter: SCE table is outside PT_SCE_DYNLIBDATA",
                          "Strict filter accepted SCE RELA extending past PT_SCE_DYNLIBDATA into file bytes");

    auto emptyRelaAtSceEnd = sceBytes;
    write<std::uint64_t>(emptyRelaAtSceEnd, 264, 0x400);
    write<std::uint64_t>(emptyRelaAtSceEnd, 272, 0x400);
    write<std::uint64_t>(emptyRelaAtSceEnd, 0x318, 0);
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, emptyRelaAtSceEnd, input.Text, input.TextVaddr).empty(),
            "Strict filter rejected empty SCE RELA at PT_SCE_DYNLIBDATA end");

    auto emptyRelaPastSceEnd = emptyRelaAtSceEnd;
    write<std::uint64_t>(emptyRelaPastSceEnd, 0x308, 0x401);
    requireFailureMessage([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, emptyRelaPastSceEnd, input.Text, input.TextVaddr); },
                          "Strict filter: SCE table is outside PT_SCE_DYNLIBDATA",
                          "Strict filter accepted empty SCE RELA past PT_SCE_DYNLIBDATA");

    auto sectionRel = sceBytes;
    write<std::int64_t>(sectionRel, 0x330, 0x61000039);
    write<std::uint64_t>(sectionRel, 0x338, 0x100);
    write<std::int64_t>(sectionRel, 0x340, 0x6100003B);
    write<std::uint64_t>(sectionRel, 0x348, 24);
    write<std::int64_t>(sectionRel, 0x350, 0x6100003F);
    write<std::uint64_t>(sectionRel, 0x358, 48);
    write<std::uint8_t>(sectionRel, 0x61C, 3);
    write<std::uint64_t>(sectionRel, 0x908, (std::uint64_t{1} << 32) | 8);

    auto sectionRelPastSce = sectionRel;
    write<std::uint64_t>(sectionRelPastSce, 0x338, 0x4E0);
    write<std::uint8_t>(sectionRelPastSce, 0x9FC, 3);
    write<std::uint64_t>(sectionRelPastSce, 264, 0x4F8);
    write<std::uint64_t>(sectionRelPastSce, 272, 0x4F8);
    requireFailureMessage([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, sectionRelPastSce, input.Text, input.TextVaddr); },
                          "Strict filter: SCE table is outside PT_SCE_DYNLIBDATA",
                          "Strict filter accepted section-symbol RELATIVE lookup past PT_SCE_DYNLIBDATA");

    auto sceSymtab = elfFixture(input);
    sceSymtab.resize(0xA00);
    write<std::uint16_t>(sceSymtab, 56, 4);
    write<std::uint32_t>(sceSymtab, 176, 2);
    write<std::uint32_t>(sceSymtab, 180, 6);
    write<std::uint64_t>(sceSymtab, 184, 0x300);
    write<std::uint64_t>(sceSymtab, 192, 0x2000);
    write<std::uint64_t>(sceSymtab, 208, 0x60);
    write<std::uint64_t>(sceSymtab, 216, 0x60);
    write<std::uint64_t>(sceSymtab, 224, 8);
    write<std::uint32_t>(sceSymtab, 232, 0x61000000);
    write<std::uint32_t>(sceSymtab, 236, 4);
    write<std::uint64_t>(sceSymtab, 240, 0x500);
    write<std::uint64_t>(sceSymtab, 264, 0x130);
    write<std::uint64_t>(sceSymtab, 272, 0x130);
    write<std::uint64_t>(sceSymtab, 280, 0x10);
    write<std::int64_t>(sceSymtab, 0x300, 0x61000039);
    write<std::uint64_t>(sceSymtab, 0x308, 0x100);
    write<std::int64_t>(sceSymtab, 0x310, 0x6100003B);
    write<std::uint64_t>(sceSymtab, 0x318, 24);
    write<std::int64_t>(sceSymtab, 0x320, 0x6100003F);
    write<std::uint64_t>(sceSymtab, 0x328, 48);
    write<std::uint8_t>(sceSymtab, 0x61C, 0x12);
    write<std::uint16_t>(sceSymtab, 0x61E, 1);
    write<std::uint64_t>(sceSymtab, 0x620, 0x1010);
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, sceSymtab, input.Text, input.TextVaddr).size() == 1,
            "Strict filter rejected SCE SYMTAB ending exactly at PT_SCE_DYNLIBDATA end");

    auto sceSymtabPastEnd = sceSymtab;
    write<std::uint64_t>(sceSymtabPastEnd, 264, 0x12F);
    write<std::uint64_t>(sceSymtabPastEnd, 272, 0x12F);
    requireFailureMessage([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, sceSymtabPastEnd, input.Text, input.TextVaddr); },
                          "Strict filter: SCE table is outside PT_SCE_DYNLIBDATA",
                          "Strict filter accepted SCE SYMTAB extending past PT_SCE_DYNLIBDATA into file bytes");

    auto sceSymtabHashPastEnd = sceSymtabPastEnd;
    write<std::int64_t>(sceSymtabHashPastEnd, 0x320, 4);
    write<std::uint64_t>(sceSymtabHashPastEnd, 0x328, 0x2060);
    write<std::uint32_t>(sceSymtabHashPastEnd, 0x360, 1);
    write<std::uint32_t>(sceSymtabHashPastEnd, 0x364, 2);
    write<std::uint32_t>(sceSymtabHashPastEnd, 0x368, 1);
    write<std::uint32_t>(sceSymtabHashPastEnd, 0x36C, 0);
    write<std::uint32_t>(sceSymtabHashPastEnd, 0x370, 0);
    requireFailureMessage([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, sceSymtabHashPastEnd, input.Text, input.TextVaddr); },
                          "Strict filter: SCE table is outside PT_SCE_DYNLIBDATA",
                          "Strict filter accepted hash-bounded SCE SYMTAB extending past PT_SCE_DYNLIBDATA");

    auto stdRela = elfFixture(input);
    stdRela.resize(0x600);
    write<std::uint16_t>(stdRela, 56, 3);
    write<std::uint32_t>(stdRela, 176, 2);
    write<std::uint32_t>(stdRela, 180, 6);
    write<std::uint64_t>(stdRela, 184, 0x300);
    write<std::uint64_t>(stdRela, 192, 0x2000);
    write<std::uint64_t>(stdRela, 208, 0x60);
    write<std::uint64_t>(stdRela, 216, 0x60);
    write<std::uint64_t>(stdRela, 224, 8);
    write<std::int64_t>(stdRela, 0x300, 7);
    write<std::uint64_t>(stdRela, 0x308, 0x20E8);
    write<std::int64_t>(stdRela, 0x310, 8);
    write<std::uint64_t>(stdRela, 0x318, 24);
    write<std::int64_t>(stdRela, 0x320, 9);
    write<std::uint64_t>(stdRela, 0x328, 24);
    write<std::uint64_t>(stdRela, 0x3E8, 0x2080);
    write<std::uint64_t>(stdRela, 0x3F0, 8);
    write<std::uint64_t>(stdRela, 0x3F8, 0x1010);
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, stdRela, input.Text, input.TextVaddr).size() == 1,
            "Strict filter rejected DT_RELA ending exactly at PT_LOAD file end");

    auto stdRelaPastLoad = stdRela;
    write<std::uint64_t>(stdRelaPastLoad, 0x308, 0x20F0);
    write<std::uint64_t>(stdRelaPastLoad, 0x3F0, 0x2080);
    write<std::uint64_t>(stdRelaPastLoad, 0x3F8, 8);
    write<std::uint64_t>(stdRelaPastLoad, 0x400, 0x1010);
    requireFailureMessage([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, stdRelaPastLoad, input.Text, input.TextVaddr); },
                          "Strict filter: virtual range is not file-backed",
                          "Strict filter accepted DT_RELA extending past PT_LOAD file end into trailing file bytes");

    auto sectionRelPastLoad = stdRela;
    write<std::uint64_t>(sectionRelPastLoad, 208, 0x70);
    write<std::uint64_t>(sectionRelPastLoad, 216, 0x70);
    write<std::uint64_t>(sectionRelPastLoad, 0x308, 0x2090);
    write<std::int64_t>(sectionRelPastLoad, 0x330, 6);
    write<std::uint64_t>(sectionRelPastLoad, 0x338, 0x20D8);
    write<std::int64_t>(sectionRelPastLoad, 0x340, 11);
    write<std::uint64_t>(sectionRelPastLoad, 0x348, 24);
    write<std::int64_t>(sectionRelPastLoad, 0x350, 0x6100003F);
    write<std::uint64_t>(sectionRelPastLoad, 0x358, 48);
    write<std::uint64_t>(sectionRelPastLoad, 0x390, 0x2080);
    write<std::uint64_t>(sectionRelPastLoad, 0x398, (std::uint64_t{1} << 32) | 8);
    write<std::uint64_t>(sectionRelPastLoad, 0x3A0, 0x1010);
    write<std::uint64_t>(sectionRelPastLoad, 0x3E8, 0);
    write<std::uint64_t>(sectionRelPastLoad, 0x3F0, 0);
    write<std::uint64_t>(sectionRelPastLoad, 0x3F8, 0);
    write<std::uint8_t>(sectionRelPastLoad, 0x3F4, 3);
    requireFailureMessage([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, sectionRelPastLoad, input.Text, input.TextVaddr); },
                          "Strict filter: virtual range is not file-backed",
                          "Strict filter accepted section-symbol RELATIVE lookup past PT_LOAD file end");

    auto stdSymtab = elfFixture(input);
    stdSymtab.resize(0x600);
    write<std::uint16_t>(stdSymtab, 56, 3);
    write<std::uint32_t>(stdSymtab, 176, 2);
    write<std::uint32_t>(stdSymtab, 180, 6);
    write<std::uint64_t>(stdSymtab, 184, 0x300);
    write<std::uint64_t>(stdSymtab, 192, 0x2000);
    write<std::uint64_t>(stdSymtab, 208, 0x60);
    write<std::uint64_t>(stdSymtab, 216, 0x60);
    write<std::uint64_t>(stdSymtab, 224, 8);
    write<std::int64_t>(stdSymtab, 0x300, 6);
    write<std::uint64_t>(stdSymtab, 0x308, 0x20D0);
    write<std::int64_t>(stdSymtab, 0x310, 11);
    write<std::uint64_t>(stdSymtab, 0x318, 24);
    write<std::int64_t>(stdSymtab, 0x320, 4);
    write<std::uint64_t>(stdSymtab, 0x328, 0x2060);
    write<std::uint32_t>(stdSymtab, 0x360, 1);
    write<std::uint32_t>(stdSymtab, 0x364, 2);
    write<std::uint32_t>(stdSymtab, 0x368, 1);
    write<std::uint32_t>(stdSymtab, 0x36C, 0);
    write<std::uint32_t>(stdSymtab, 0x370, 0);
    write<std::uint8_t>(stdSymtab, 0x3EC, 0x12);
    write<std::uint16_t>(stdSymtab, 0x3EE, 1);
    write<std::uint64_t>(stdSymtab, 0x3F0, 0x1010);
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, stdSymtab, input.Text, input.TextVaddr).size() == 1,
            "Strict filter rejected DT_SYMTAB ending exactly at PT_LOAD file end");

    auto stdSymtabPastLoad = stdSymtab;
    write<std::uint64_t>(stdSymtabPastLoad, 0x308, 0x20D8);
    write<std::uint8_t>(stdSymtabPastLoad, 0x3F4, 0x12);
    write<std::uint16_t>(stdSymtabPastLoad, 0x3F6, 1);
    write<std::uint64_t>(stdSymtabPastLoad, 0x3F8, 0x1010);
    requireFailureMessage([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, stdSymtabPastLoad, input.Text, input.TextVaddr); },
                          "Strict filter: virtual range is not file-backed",
                          "Strict filter accepted DT_SYMTAB extending past PT_LOAD file end into trailing file bytes");

    auto emptyGnuBoundary = elfFixture(input);
    emptyGnuBoundary.resize(0xA00);
    write<std::uint16_t>(emptyGnuBoundary, 56, 4);
    write<std::uint32_t>(emptyGnuBoundary, 176, 2);
    write<std::uint32_t>(emptyGnuBoundary, 180, 6);
    write<std::uint64_t>(emptyGnuBoundary, 184, 0x300);
    write<std::uint64_t>(emptyGnuBoundary, 192, 0x2000);
    write<std::uint64_t>(emptyGnuBoundary, 208, 0x60);
    write<std::uint64_t>(emptyGnuBoundary, 216, 0x60);
    write<std::uint64_t>(emptyGnuBoundary, 224, 8);
    write<std::uint32_t>(emptyGnuBoundary, 232, 1);
    write<std::uint32_t>(emptyGnuBoundary, 236, 6);
    write<std::uint64_t>(emptyGnuBoundary, 240, 0x500);
    write<std::uint64_t>(emptyGnuBoundary, 248, 0x2100);
    write<std::uint64_t>(emptyGnuBoundary, 264, 48);
    write<std::uint64_t>(emptyGnuBoundary, 272, 48);
    write<std::uint64_t>(emptyGnuBoundary, 280, 0x10);
    write<std::int64_t>(emptyGnuBoundary, 0x300, 6);
    write<std::uint64_t>(emptyGnuBoundary, 0x308, 0x2100);
    write<std::int64_t>(emptyGnuBoundary, 0x310, 11);
    write<std::uint64_t>(emptyGnuBoundary, 0x318, 24);
    write<std::int64_t>(emptyGnuBoundary, 0x320, 0x6ffffef5);
    write<std::uint64_t>(emptyGnuBoundary, 0x328, 0x2060);
    write<std::uint32_t>(emptyGnuBoundary, 0x360, 1);
    write<std::uint32_t>(emptyGnuBoundary, 0x364, 1);
    write<std::uint32_t>(emptyGnuBoundary, 0x368, 1);
    write<std::uint32_t>(emptyGnuBoundary, 0x36C, 6);
    write<std::uint64_t>(emptyGnuBoundary, 0x370, 0);
    write<std::uint32_t>(emptyGnuBoundary, 0x378, 0);
    write<std::uint8_t>(emptyGnuBoundary, 0x51C, 0x1A);
    write<std::uint16_t>(emptyGnuBoundary, 0x51E, 1);
    write<std::uint64_t>(emptyGnuBoundary, 0x520, 0x1010);
    write<std::uint64_t>(emptyGnuBoundary, 40, 0x800);
    write<std::uint16_t>(emptyGnuBoundary, 58, 64);
    write<std::uint16_t>(emptyGnuBoundary, 60, 4);
    write<std::uint32_t>(emptyGnuBoundary, 0x844, 1);
    write<std::uint64_t>(emptyGnuBoundary, 0x858, 0x200);
    write<std::uint64_t>(emptyGnuBoundary, 0x860, input.Text.size());
    write<std::uint32_t>(emptyGnuBoundary, 0x884, 11);
    write<std::uint64_t>(emptyGnuBoundary, 0x898, 0x500);
    write<std::uint64_t>(emptyGnuBoundary, 0x8A0, 48);
    write<std::uint32_t>(emptyGnuBoundary, 0x8A8, 3);
    write<std::uint32_t>(emptyGnuBoundary, 0x8AC, 1);
    write<std::uint64_t>(emptyGnuBoundary, 0x8B8, 24);
    write<std::uint32_t>(emptyGnuBoundary, 0x8C4, 3);
    write<std::uint64_t>(emptyGnuBoundary, 0x8D8, 0x530);
    write<std::uint64_t>(emptyGnuBoundary, 0x8E0, 1);
    requireFailureMessage([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, emptyGnuBoundary, input.Text, input.TextVaddr); },
                          "Strict filter: IFUNC resolver is not modeled",
                          "Empty GNU hash with DT_SYMTAB at PT_LOAD boundary resolved the wrong file offset for symbol count inference");

    auto emptyGnuBoundaryValid = emptyGnuBoundary;
    write<std::uint8_t>(emptyGnuBoundaryValid, 0x51C, 0x12);
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, emptyGnuBoundaryValid, input.Text, input.TextVaddr).size() == 1,
            "Empty GNU hash with valid DT_SYMTAB at PT_LOAD boundary was rejected");

    auto emptyGnuOverlap = emptyGnuBoundaryValid;
    write<std::uint16_t>(emptyGnuOverlap, 56, 5);
    write<std::uint64_t>(emptyGnuOverlap, 264, 24);
    write<std::uint64_t>(emptyGnuOverlap, 272, 24);
    write<std::uint32_t>(emptyGnuOverlap, 288, 1);
    write<std::uint32_t>(emptyGnuOverlap, 292, 6);
    write<std::uint64_t>(emptyGnuOverlap, 296, 0x540);
    write<std::uint64_t>(emptyGnuOverlap, 304, 0x2100);
    write<std::uint64_t>(emptyGnuOverlap, 320, 48);
    write<std::uint64_t>(emptyGnuOverlap, 328, 48);
    write<std::uint64_t>(emptyGnuOverlap, 336, 0x10);
    write<std::uint8_t>(emptyGnuOverlap, 0x55C, 0x12);
    write<std::uint16_t>(emptyGnuOverlap, 0x55E, 1);
    write<std::uint64_t>(emptyGnuOverlap, 0x560, 0x1010);
    requireFailureMessage([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, emptyGnuOverlap, input.Text, input.TextVaddr); },
                          "Strict filter: virtual range is not file-backed",
                          "Empty GNU hash switched PT_LOAD mappings between symbol count inference and reading");

    auto duplicateDynamic = elfFixture(input);
    duplicateDynamic.resize(0x600);
    write<std::uint16_t>(duplicateDynamic, 56, 4);
    write<std::uint32_t>(duplicateDynamic, 176, 2);
    write<std::uint32_t>(duplicateDynamic, 180, 6);
    write<std::uint64_t>(duplicateDynamic, 184, 0x300);
    write<std::uint64_t>(duplicateDynamic, 192, 0x2000);
    write<std::uint64_t>(duplicateDynamic, 208, 0x20);
    write<std::uint64_t>(duplicateDynamic, 216, 0x20);
    write<std::uint64_t>(duplicateDynamic, 224, 8);
    write<std::uint32_t>(duplicateDynamic, 232, 2);
    write<std::uint32_t>(duplicateDynamic, 236, 6);
    write<std::uint64_t>(duplicateDynamic, 240, 0x340);
    write<std::uint64_t>(duplicateDynamic, 248, 0x2040);
    write<std::uint64_t>(duplicateDynamic, 264, 0x20);
    write<std::uint64_t>(duplicateDynamic, 272, 0x20);
    write<std::uint64_t>(duplicateDynamic, 280, 8);
    requireFailureMessage([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, duplicateDynamic, input.Text, input.TextVaddr); },
                          "Strict filter: multiple dynamic segments",
                          "Strict filter accepted a second PT_DYNAMIC segment after an empty first PT_DYNAMIC");
}

void duplicatePointerRelocations() {
    auto input = fixture();
    emit(input, 0, {0xC3});
    importThunk(input, 16, 0x2000);
    auto bytes = elfFixture(input);
    bytes.resize(0xA00);
    write<std::uint16_t>(bytes, 56, 4);
    write<std::uint32_t>(bytes, 176, 2);
    write<std::uint32_t>(bytes, 180, 6);
    write<std::uint64_t>(bytes, 184, 0x300);
    write<std::uint64_t>(bytes, 192, 0x2000);
    write<std::uint64_t>(bytes, 208, 0x40);
    write<std::uint64_t>(bytes, 216, 0x40);
    write<std::uint64_t>(bytes, 224, 8);
    write<std::uint32_t>(bytes, 232, 0x61000000);
    write<std::uint32_t>(bytes, 236, 4);
    write<std::uint64_t>(bytes, 240, 0x500);
    write<std::uint64_t>(bytes, 264, 0x500);
    write<std::uint64_t>(bytes, 272, 0x500);
    write<std::uint64_t>(bytes, 280, 0x10);
    write<std::int64_t>(bytes, 0x300, 0x6100002F);
    write<std::uint64_t>(bytes, 0x308, 0x400);
    write<std::int64_t>(bytes, 0x310, 0x61000031);
    write<std::uint64_t>(bytes, 0x318, 48);
    write<std::int64_t>(bytes, 0x320, 0x61000033);
    write<std::uint64_t>(bytes, 0x328, 24);
    write<std::uint64_t>(bytes, 0x900, 0x2040);
    write<std::uint64_t>(bytes, 0x908, 8);
    write<std::uint64_t>(bytes, 0x910, 0x1010);
    write<std::uint64_t>(bytes, 0x918, 0x2040);
    write<std::uint64_t>(bytes, 0x920, 8);
    write<std::uint64_t>(bytes, 0x928, 0x1010);
    const std::vector<Relinker::NidReference> references = {{"live", {}, 6, 0x900, 0x2000, 0}};
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr).size() == 1,
            "Strict filter rejected an identical duplicate pointer relocation");
    write<std::uint64_t>(bytes, 0x928, 0x1020);
    requireFailure([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr); },
                   "Strict filter accepted a conflicting duplicate pointer relocation");
    write<std::uint64_t>(bytes, 0x928, 0x1010);
    write<std::uint64_t>(bytes, 0x918, 0x2000);
    requireFailure([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr); },
                   "Strict filter accepted a pointer relocation overlapping an import slot");
}

void constructorArrayBounds() {
    auto input = fixture();
    emit(input, 0, {0xC3});
    auto bytes = elfFixture(input);
    bytes.resize(0xA00);
    write<std::uint16_t>(bytes, 56, 4);
    write<std::uint32_t>(bytes, 176, 2);
    write<std::uint32_t>(bytes, 180, 6);
    write<std::uint64_t>(bytes, 184, 0x300);
    write<std::uint64_t>(bytes, 192, 0x2000);
    write<std::uint64_t>(bytes, 208, 0x80);
    write<std::uint64_t>(bytes, 216, 0x80);
    write<std::uint64_t>(bytes, 224, 8);
    write<std::uint32_t>(bytes, 232, 0x61000000);
    write<std::uint32_t>(bytes, 236, 4);
    write<std::uint64_t>(bytes, 240, 0x500);
    write<std::uint64_t>(bytes, 264, 0x500);
    write<std::uint64_t>(bytes, 272, 0x500);
    write<std::uint64_t>(bytes, 280, 0x10);
    write<std::int64_t>(bytes, 0x300, 25);
    write<std::uint64_t>(bytes, 0x308, 0x2060);
    write<std::int64_t>(bytes, 0x310, 27);
    write<std::uint64_t>(bytes, 0x318, 8);
    write<std::uint64_t>(bytes, 0x360, 0x1000);
    const std::vector<Relinker::NidReference> references = {{"live", {}, 6, 0x2040, 0x2000, 0}};
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr).empty(),
            "Strict filter retained uncalled import");

    auto outsideCode = bytes;
    write<std::uint64_t>(outsideCode, 0x360, 0x5000);
    requireFailure([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, outsideCode, input.Text, input.TextVaddr); },
                   "Strict filter accepted constructor entry outside code");

    auto missingSize = outsideCode;
    write<std::int64_t>(missingSize, 0x310, 0);
    write<std::uint64_t>(missingSize, 0x318, 0);
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, missingSize, input.Text, input.TextVaddr).empty(),
            "Strict filter inspected constructor array when size was omitted");

    auto missingArray = bytes;
    write<std::int64_t>(missingArray, 0x300, 0x6100003F);
    write<std::uint64_t>(missingArray, 0x308, 0);
    try {
        (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, missingArray, input.Text, input.TextVaddr);
        require(false, "Strict filter accepted constructor size without an array pointer");
    } catch (const Relinker::RelinkerException& error) {
        require(std::string(error.what()).find("incomplete constructor array metadata") != std::string::npos,
                "Constructor size without array was rejected for an unexpected reason");
    }

    auto invalidSize = bytes;
    write<std::uint64_t>(invalidSize, 0x318, 12);
    try {
        (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, invalidSize, input.Text, input.TextVaddr);
        require(false, "Strict filter accepted constructor size not divisible by 8");
    } catch (const Relinker::RelinkerException& error) {
        require(std::string(error.what()).find("invalid constructor array size") != std::string::npos,
                "Invalid constructor array size was rejected for an unexpected reason");
        require(error.FailureOffset == 0x2060, "Invalid constructor array size failure offset was incorrect");
    }

    auto overflow = bytes;
    write<std::int64_t>(overflow, 0x300, 0x6100002F);
    write<std::uint64_t>(overflow, 0x308, 0x400);
    write<std::int64_t>(overflow, 0x310, 0x61000031);
    write<std::uint64_t>(overflow, 0x318, 48);
    write<std::int64_t>(overflow, 0x320, 0x61000033);
    write<std::uint64_t>(overflow, 0x328, 24);
    write<std::int64_t>(overflow, 0x330, 25);
    write<std::uint64_t>(overflow, 0x338, std::numeric_limits<std::uint64_t>::max() - 7);
    write<std::int64_t>(overflow, 0x340, 27);
    write<std::uint64_t>(overflow, 0x348, 16);
    write<std::uint64_t>(overflow, 0x900, std::numeric_limits<std::uint64_t>::max() - 7);
    write<std::uint64_t>(overflow, 0x908, 8);
    write<std::uint64_t>(overflow, 0x910, 0x1000);
    write<std::uint64_t>(overflow, 0x918, 0);
    write<std::uint64_t>(overflow, 0x920, 8);
    write<std::uint64_t>(overflow, 0x928, 0x1000);
    try {
        (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, overflow, input.Text, input.TextVaddr);
        require(false, "Strict filter accepted an overflowing constructor array address");
    } catch (const Relinker::RelinkerException& error) {
        require(std::string(error.what()).find("constructor array address overflow") != std::string::npos,
                "Constructor array address overflow was rejected for an unexpected reason");
        require(error.FailureOffset == std::numeric_limits<std::uint64_t>::max() - 7,
                "Constructor array address overflow failure offset was incorrect");
    }

    auto finiOverflow = overflow;
    write<std::int64_t>(finiOverflow, 0x330, 26);
    write<std::int64_t>(finiOverflow, 0x340, 28);
    try {
        (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, finiOverflow, input.Text, input.TextVaddr);
        require(false, "Strict filter accepted an overflowing destructor array address");
    } catch (const Relinker::RelinkerException& error) {
        require(std::string(error.what()).find("constructor array address overflow") != std::string::npos,
                "Destructor array address overflow was rejected for an unexpected reason");
        require(error.FailureOffset == std::numeric_limits<std::uint64_t>::max() - 7,
                "Destructor array address overflow failure offset was incorrect");
    }

    auto preinitOverflow = overflow;
    write<std::int64_t>(preinitOverflow, 0x330, 32);
    write<std::int64_t>(preinitOverflow, 0x340, 33);
    try {
        (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, preinitOverflow, input.Text, input.TextVaddr);
        require(false, "Strict filter accepted an overflowing preinit array address");
    } catch (const Relinker::RelinkerException& error) {
        require(std::string(error.what()).find("constructor array address overflow") != std::string::npos,
                "Preinit array address overflow was rejected for an unexpected reason");
        require(error.FailureOffset == std::numeric_limits<std::uint64_t>::max() - 7,
                "Preinit array address overflow failure offset was incorrect");
    }

    auto sceOverflow = overflow;
    write<std::int64_t>(sceOverflow, 0x330, 0x60000019);
    write<std::int64_t>(sceOverflow, 0x340, 0x6000001B);
    try {
        (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, sceOverflow, input.Text, input.TextVaddr);
        require(false, "Strict filter accepted an overflowing SCE constructor array address");
    } catch (const Relinker::RelinkerException& error) {
        require(std::string(error.what()).find("constructor array address overflow") != std::string::npos,
                "SCE constructor array address overflow was rejected for an unexpected reason");
        require(error.FailureOffset == std::numeric_limits<std::uint64_t>::max() - 7,
                "SCE constructor array address overflow failure offset was incorrect");
    }
}

void negativeRelativeRelocationTarget() {
    auto input = fixture();
    emit(input, 0, {0xC3});
    importThunk(input, 16, 0x2000);
    auto bytes = elfFixture(input);
    bytes.resize(0xA00);
    write<std::uint16_t>(bytes, 56, 4);
    write<std::uint32_t>(bytes, 176, 2);
    write<std::uint32_t>(bytes, 180, 6);
    write<std::uint64_t>(bytes, 184, 0x300);
    write<std::uint64_t>(bytes, 192, 0x2000);
    write<std::uint64_t>(bytes, 208, 0x40);
    write<std::uint64_t>(bytes, 216, 0x40);
    write<std::uint64_t>(bytes, 224, 8);
    write<std::uint32_t>(bytes, 232, 0x61000000);
    write<std::uint32_t>(bytes, 236, 4);
    write<std::uint64_t>(bytes, 240, 0x500);
    write<std::uint64_t>(bytes, 264, 0x500);
    write<std::uint64_t>(bytes, 272, 0x500);
    write<std::uint64_t>(bytes, 280, 0x10);
    write<std::int64_t>(bytes, 0x300, 0x6100002F);
    write<std::uint64_t>(bytes, 0x308, 0x400);
    write<std::int64_t>(bytes, 0x310, 0x61000031);
    write<std::uint64_t>(bytes, 0x318, 24);
    write<std::int64_t>(bytes, 0x320, 0x61000033);
    write<std::uint64_t>(bytes, 0x328, 24);
    write<std::uint64_t>(bytes, 0x900, 0x2040);
    write<std::uint64_t>(bytes, 0x908, 8);
    write<std::uint64_t>(bytes, 0x910, static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) + 1);
    const std::vector<Relinker::NidReference> references = {{"live", {}, 6, 0x900, 0x2000, 0}};
    try {
        (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr);
        require(false, "Strict filter accepted a negative relative relocation target address");
    } catch (const Relinker::RelinkerException& error) {
        require(std::string(error.what()).find("relative relocation target address is negative") != std::string::npos,
                "Unexpected error message for negative relative relocation target");
        require(error.FailureOffset == 0x2040, "Unexpected failure offset for negative relative relocation target");
    }
    write<std::uint64_t>(bytes, 0x910, std::numeric_limits<std::uint64_t>::max());
    requireFailure([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr); },
                   "Strict filter accepted UINT64_MAX as relative relocation target address");
    write<std::uint64_t>(bytes, 0x910, static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()));
    (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr);
    write<std::uint64_t>(bytes, 0x910, 0x1010);
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr).size() == 1,
            "Strict filter rejected a valid relative relocation target address");
}

void absoluteFunctionSymbols() {
    auto input = fixture();
    emit(input, 0, {0xC3});
    importThunk(input, 16, 0x2000);
    auto bytes = elfFixture(input);
    bytes.resize(0xA00);
    write<std::uint16_t>(bytes, 56, 4);
    write<std::uint32_t>(bytes, 176, 2);
    write<std::uint32_t>(bytes, 180, 6);
    write<std::uint64_t>(bytes, 184, 0x300);
    write<std::uint64_t>(bytes, 192, 0x2000);
    write<std::uint64_t>(bytes, 208, 0x40);
    write<std::uint64_t>(bytes, 216, 0x40);
    write<std::uint64_t>(bytes, 224, 8);
    write<std::uint32_t>(bytes, 232, 0x61000000);
    write<std::uint32_t>(bytes, 236, 4);
    write<std::uint64_t>(bytes, 240, 0x500);
    write<std::uint64_t>(bytes, 264, 0x500);
    write<std::uint64_t>(bytes, 272, 0x500);
    write<std::uint64_t>(bytes, 280, 0x10);
    write<std::int64_t>(bytes, 0x300, 0x61000039);
    write<std::uint64_t>(bytes, 0x308, 0x100);
    write<std::int64_t>(bytes, 0x310, 0x6100003B);
    write<std::uint64_t>(bytes, 0x318, 24);
    write<std::int64_t>(bytes, 0x320, 0x6100003F);
    write<std::uint64_t>(bytes, 0x328, 48);
    const std::vector<Relinker::NidReference> references = {{"dead", {}, 6, 0x900, 0x2000, 0}};

    write<std::uint8_t>(bytes, 0x61C, 0x12);
    write<std::uint16_t>(bytes, 0x61E, 1);
    write<std::uint64_t>(bytes, 0x620, 0x1010);
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr).size() == 1,
            "Strict filter dropped an import used by a regular exported function");

    for (const std::uint8_t binding : {std::uint8_t{1}, std::uint8_t{2}}) {
        for (const std::uint64_t constant : {std::uint64_t{0x123456789}, std::uint64_t{0x1010}, std::uint64_t{0}}) {
            write<std::uint8_t>(bytes, 0x61C, static_cast<std::uint8_t>((binding << 4) | 2));
            write<std::uint16_t>(bytes, 0x61E, 0xFFF1);
            write<std::uint64_t>(bytes, 0x620, constant);
            require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr).empty(),
                    "Strict filter treated an SHN_ABS function symbol as a code entry point");
        }
    }

    write<std::uint8_t>(bytes, 0x61C, 0x1A);
    write<std::uint16_t>(bytes, 0x61E, 0xFFF1);
    write<std::uint64_t>(bytes, 0x620, 0x123456789);
    requireFailure([&] { (void)Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr); },
                   "Strict filter accepted an SHN_ABS IFUNC symbol");
}

void sysvHashSymbolBounds() {
    auto input = fixture();
    emit(input, 0, {0xC3});
    importThunk(input, 16, 0x2000);
    auto bytes = elfFixture(input);
    bytes.resize(0xA00);
    write<std::uint16_t>(bytes, 56, 4);
    write<std::uint32_t>(bytes, 176, 2);
    write<std::uint32_t>(bytes, 180, 6);
    write<std::uint64_t>(bytes, 184, 0x300);
    write<std::uint64_t>(bytes, 192, 0x2000);
    write<std::uint64_t>(bytes, 208, 0x60);
    write<std::uint64_t>(bytes, 216, 0x60);
    write<std::uint64_t>(bytes, 224, 8);
    write<std::uint32_t>(bytes, 232, 0x61000000);
    write<std::uint32_t>(bytes, 236, 4);
    write<std::uint64_t>(bytes, 240, 0x500);
    write<std::uint64_t>(bytes, 264, 0x500);
    write<std::uint64_t>(bytes, 272, 0x500);
    write<std::uint64_t>(bytes, 280, 0x10);

    write<std::int64_t>(bytes, 0x300, 0x61000039);
    write<std::uint64_t>(bytes, 0x308, 0x100);
    write<std::int64_t>(bytes, 0x310, 0x6100003B);
    write<std::uint64_t>(bytes, 0x318, 24);
    write<std::int64_t>(bytes, 0x320, 4);
    write<std::uint64_t>(bytes, 0x328, 0x2060);
    write<std::int64_t>(bytes, 0x330, 0);
    write<std::uint64_t>(bytes, 0x338, 0);

    write<std::uint8_t>(bytes, 0x61C, 0x12);
    write<std::uint16_t>(bytes, 0x61E, 1);
    write<std::uint64_t>(bytes, 0x620, 0x1010);

    write<std::uint32_t>(bytes, 0x360, 1);
    write<std::uint32_t>(bytes, 0x364, 2);
    write<std::uint32_t>(bytes, 0x368, 1);
    write<std::uint32_t>(bytes, 0x36C, 0);
    write<std::uint32_t>(bytes, 0x370, 0);

    const std::vector<Relinker::NidReference> references = {{"dead", {}, 6, 0x900, 0x2000, 0}};
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr).size() == 1,
            "Valid SysV hash table was rejected by strict filter");

    auto badHeader = bytes;
    write<std::uint32_t>(badHeader, 0x360, 0);
    requireFailureMessage([&] {
        Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, badHeader, input.Text, input.TextVaddr);
    }, "Strict filter: invalid SysV hash header", "SysV hash with zero bucket count was accepted");

    auto badBucket = bytes;
    write<std::uint32_t>(badBucket, 0x368, 2);
    requireFailureMessage([&] {
        Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, badBucket, input.Text, input.TextVaddr);
    }, "Strict filter: invalid SysV hash bucket index", "SysV hash with out of bounds bucket was accepted");

    auto badChain = bytes;
    write<std::uint32_t>(badChain, 0x370, 2);
    requireFailureMessage([&] {
        Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, badChain, input.Text, input.TextVaddr);
    }, "Strict filter: invalid SysV hash chain index", "SysV hash with out of bounds chain was accepted");

    auto badGeometry = bytes;
    write<std::uint32_t>(badGeometry, 0x360, 0x40000000);
    requireFailureMessage([&] {
        Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, badGeometry, input.Text, input.TextVaddr);
    }, "Strict filter: invalid SysV hash geometry", "SysV hash with overflowing geometry was accepted");
}

void gnuHashSymbolBounds() {
    auto input = fixture();
    emit(input, 0, {0xC3});
    importThunk(input, 16, 0x2000);
    auto bytes = elfFixture(input);
    bytes.resize(0xA00);
    write<std::uint16_t>(bytes, 56, 4);
    write<std::uint32_t>(bytes, 176, 2);
    write<std::uint32_t>(bytes, 180, 6);
    write<std::uint64_t>(bytes, 184, 0x300);
    write<std::uint64_t>(bytes, 192, 0x2000);
    write<std::uint64_t>(bytes, 208, 0x60);
    write<std::uint64_t>(bytes, 216, 0x60);
    write<std::uint64_t>(bytes, 224, 8);
    write<std::uint32_t>(bytes, 232, 0x61000000);
    write<std::uint32_t>(bytes, 236, 4);
    write<std::uint64_t>(bytes, 240, 0x500);
    write<std::uint64_t>(bytes, 264, 0x500);
    write<std::uint64_t>(bytes, 272, 0x500);
    write<std::uint64_t>(bytes, 280, 0x10);

    write<std::int64_t>(bytes, 0x300, 0x61000039);
    write<std::uint64_t>(bytes, 0x308, 0x100);
    write<std::int64_t>(bytes, 0x310, 0x6100003B);
    write<std::uint64_t>(bytes, 0x318, 24);
    write<std::int64_t>(bytes, 0x320, 0x6ffffef5);
    write<std::uint64_t>(bytes, 0x328, 0x2060);
    write<std::int64_t>(bytes, 0x330, 0);
    write<std::uint64_t>(bytes, 0x338, 0);

    write<std::uint8_t>(bytes, 0x61C, 0x12);
    write<std::uint16_t>(bytes, 0x61E, 1);
    write<std::uint64_t>(bytes, 0x620, 0x1010);

    write<std::uint32_t>(bytes, 0x360, 1);
    write<std::uint32_t>(bytes, 0x364, 1);
    write<std::uint32_t>(bytes, 0x368, 1);
    write<std::uint32_t>(bytes, 0x36C, 6);
    write<std::uint64_t>(bytes, 0x370, 0);
    write<std::uint32_t>(bytes, 0x378, 1);
    write<std::uint32_t>(bytes, 0x37C, 1);

    const std::vector<Relinker::NidReference> references = {{"dead", {}, 6, 0x900, 0x2000, 0}};
    require(Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr).size() == 1,
            "Valid GNU hash table was rejected by strict filter");

    auto emptyHash = bytes;
    write<std::uint32_t>(emptyHash, 0x378, 0);
    write<std::uint64_t>(emptyHash, 40, 0x800);
    write<std::uint16_t>(emptyHash, 58, 64);
    write<std::uint16_t>(emptyHash, 60, 4);
    write<std::uint32_t>(emptyHash, 0x844, 1);
    write<std::uint64_t>(emptyHash, 0x858, 0x200);
    write<std::uint64_t>(emptyHash, 0x860, input.Text.size());
    write<std::uint32_t>(emptyHash, 0x884, 11);
    write<std::uint64_t>(emptyHash, 0x898, 0x600);
    write<std::uint64_t>(emptyHash, 0x8A0, 48);
    write<std::uint32_t>(emptyHash, 0x8A8, 3);
    write<std::uint32_t>(emptyHash, 0x8AC, 1);
    write<std::uint64_t>(emptyHash, 0x8B8, 24);
    write<std::uint32_t>(emptyHash, 0x8C4, 3);
    write<std::uint64_t>(emptyHash, 0x8D8, 0x630);
    write<std::uint64_t>(emptyHash, 0x8E0, 1);
    const auto filter = Relinker::MakeStrictUnusedNidFilter(testProgress);
    require(filter->Filter(references, emptyHash, input.Text, input.TextVaddr).size() == 1,
            "Empty GNU hash lost the import reached through a dynamic symbol");

    write<std::uint64_t>(emptyHash, 40, emptyHash.size());
    requireFailureMessage([&] {
        filter->Filter(references, emptyHash, input.Text, input.TextVaddr);
    }, "Section header table out of bounds", "Empty GNU hash accepted a truncated section table");

    auto badHeader = bytes;
    write<std::uint32_t>(badHeader, 0x360, 0);
    requireFailureMessage([&] {
        Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, badHeader, input.Text, input.TextVaddr);
    }, "Strict filter: invalid GNU hash header", "GNU hash with zero bucket count was accepted");

    auto badFirstSym = bytes;
    write<std::uint32_t>(badFirstSym, 0x364, 0);
    requireFailureMessage([&] {
        Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, badFirstSym, input.Text, input.TextVaddr);
    }, "Strict filter: invalid GNU hash header", "GNU hash with zero firstSymbol was accepted");

    auto badBucket = bytes;
    write<std::uint32_t>(badBucket, 0x364, 2);
    write<std::uint32_t>(badBucket, 0x378, 1);
    requireFailureMessage([&] {
        Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, badBucket, input.Text, input.TextVaddr);
    }, "Strict filter: invalid GNU hash bucket", "GNU hash with bucket index below firstSymbol was accepted");

    auto badGeometry = bytes;
    write<std::uint32_t>(badGeometry, 0x368, 0x20000000);
    requireFailureMessage([&] {
        Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, badGeometry, input.Text, input.TextVaddr);
    }, "Strict filter: invalid GNU hash geometry", "GNU hash with overflowing bloom geometry was accepted");
}

void importedSlotOverflow() {
    auto input = fixture();
    emit(input, 0, {0xC3});
    auto bytes = elfFixture(input);
    const std::vector<Relinker::NidReference> references = {
        {"live", {}, 6, 0x300, std::numeric_limits<std::uint64_t>::max() - 4, 0}
    };
    requireFailureMessage([&] {
        Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr);
    }, "Strict filter: imported slot address overflow", "Overflowing imported slot address was accepted");
}

void unusedNidFilterTextRangeBounds() {
    const std::vector<std::uint8_t> emptyText;
    const std::vector<Relinker::NidReference> references = {
        {"live", {}, 6, 0x300, 0x2000, 0}
    };
    auto filter = Relinker::MakeUnusedNidFilter();
    requireFailureMessage([&] {
        filter->Filter(references, {}, emptyText, 0x1000);
    }, "Cannot filter NIDs: text section is empty", "Empty text section was accepted by MakeUnusedNidFilter");

    const std::vector<std::uint8_t> text(64, 0x90);
    requireFailureMessage([&] {
        filter->Filter(references, {}, text, std::numeric_limits<std::uint64_t>::max() - 10);
    }, "Cannot filter NIDs: text section range exceeds the address space", "Overflowing text section address was accepted by MakeUnusedNidFilter");

    const std::vector<Relinker::NidReference> overflowRefs = {
        {"live", {}, 6, 0x300, std::numeric_limits<std::uint64_t>::max() - 4, 0}
    };
    requireFailureMessage([&] {
        filter->Filter(overflowRefs, {}, text, 0x1000);
    }, "Cannot filter NIDs: relocation slot address overflow", "Overflowing relocation slot was accepted by MakeUnusedNidFilter");
}

void pltCompactorSlotOverflow() {
    const std::vector<std::uint8_t> text(64, 0x90);
    const std::vector<Relinker::NidReference> references = {
        {"live", {}, 7, 0x300, std::numeric_limits<std::uint64_t>::max() - 4, 0}
    };
    requireFailureMessage([&] {
        Relinker::UnusedNidFilter::CompactPlt(references, references, text, 0x1000, 0, 0x300);
    }, "Strict filter: PLT relocation slot address overflow", "Overflowing PLT relocation slot address was accepted");
}

void symbolCountApproachingUint32MaxBounds() {
    auto input = fixture();
    emit(input, 0, {0xC3});
    importThunk(input, 16, 0x2000);
    auto bytes = elfFixture(input);
    bytes.resize(0xA00);
    write<std::uint16_t>(bytes, 56, 3);
    write<std::uint32_t>(bytes, 176, 2);
    write<std::uint32_t>(bytes, 180, 6);
    write<std::uint64_t>(bytes, 184, 0x300);
    write<std::uint64_t>(bytes, 192, 0x2000);
    write<std::uint64_t>(bytes, 208, 0x40);
    write<std::uint64_t>(bytes, 216, 0x40);
    write<std::uint64_t>(bytes, 224, 8);

    write<std::int64_t>(bytes, 0x300, 0x61000039);
    write<std::uint64_t>(bytes, 0x308, 0x100);
    write<std::int64_t>(bytes, 0x310, 0x6100003B);
    write<std::uint64_t>(bytes, 0x318, 24);
    write<std::int64_t>(bytes, 0x320, 0x6100003F);
    write<std::uint64_t>(bytes, 0x328, static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()) * 24);
    write<std::int64_t>(bytes, 0x330, 0);
    write<std::uint64_t>(bytes, 0x338, 0);

    const std::vector<Relinker::NidReference> references = {{"dead", {}, 6, 0x900, 0x2000, 0}};
    requireFailureMessage([&] {
        Relinker::MakeStrictUnusedNidFilter(testProgress)->Filter(references, bytes, input.Text, input.TextVaddr);
    }, "Strict filter: symbol count exceeds image size", "Symbol count approaching UINT32_MAX without overflow was incorrectly accepted");
}

void defaultFilterExtraLandingPadRoots() {
    auto input = fixture();
    emit(input, 0, {0x0F, 0x0B});
    importThunk(input, 64, 0x2000);
    const auto bytes = elfFixture(input);
    const std::vector<Relinker::NidReference> references = {{"target", {}, 6, 0x300, 0x2000, 0}};
    const auto filter = Relinker::MakeUnusedNidFilter();
    const auto pruned = filter->Filter(references, bytes, input.Text, input.TextVaddr, {});
    require(pruned.empty(), "Default filter kept import in unreachable landing pad without extra root");
    const auto kept = filter->Filter(references, bytes, input.Text, input.TextVaddr, {input.TextVaddr + 64});
    require(kept.size() == 1, "Default filter dropped import in landing pad added as extra root");
}

}

int main() {
    try {
        defaultFilterExtraLandingPadRoots();
        deadTailAndExplicitEntry();
        ud1DeadTail();
        conditionalTailCall();
        fallthroughAfterZeroPadding();
        addressSizeOverrideImport();
        ripDisplacementOverflowUnderflowBounds();
        callbackAndRelocationRoots();
        registerImportCall();
        mergedJumpTable();
        conservativeIndirectTargets();
        isolatedFunctionCycle();
        relativeTableAndWholeFunction();
        indexedTableImports();
        exceptionLeb128Bounds();
        vectorInstructionLengths();
        exceptionLandingPads();
        exceptionDataWithoutPersonality();
        filterSegmentRelativeImports();
        segmentRelativeBaseAndReachability();
        filterCallbackDataImports();
        filterIndirectDataImports();
        filterAndPltCompaction();
        relativeTableTargetsBounds();
        pltCompactorBounds();
        relativeRelocationTableBounds();
        sceDynlibDataOffsets();
        strictFilterTableBounds();
        duplicatePointerRelocations();
        constructorArrayBounds();
        negativeRelativeRelocationTarget();
        absoluteFunctionSymbols();
        sysvHashSymbolBounds();
        gnuHashSymbolBounds();
        importedSlotOverflow();
        unusedNidFilterTextRangeBounds();
        pltCompactorSlotOverflow();
        symbolCountApproachingUint32MaxBounds();
        fsTlsReadsIgnoreUnrelatedImports();
        fsTlsReadsRetainResidentImports();
        gsMemoryOperandRetainsEveryImport();
        fsOperandKeepsReferencedGotImport();
        filterTlsImagesThroughElf();
        filterResidentImportsThroughElf();
        tlsRangeOverflowThrows();
        tlsZeroFillTailRetained();
        tlsSlotStraddlingImageRetained();
        tlsSlotOverlapThroughElf();
        std::cout << "Strict NID filter tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
