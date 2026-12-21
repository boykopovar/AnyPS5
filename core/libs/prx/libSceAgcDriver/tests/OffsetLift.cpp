#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/OffsetLift.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/OffsetTwins.hpp"
#include "IntermediateRepresentation/IrMetadata/DescriptorBinding.hpp"
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::DriverDetail::FormatOffsetLiftRecord;
using AgcDriver::DriverDetail::LoadOffsetLiftRecord;
using AgcDriver::DriverDetail::MaskImmediateOffsets;
using AgcDriver::DriverDetail::OffsetLiftPlanner;
using AgcDriver::DriverDetail::OffsetLiftRecord;
using AgcDriver::DriverDetail::OffsetLiftRegistry;
using AgcDriver::DriverDetail::ParseOffsetLiftRecord;
using AgcDriver::DriverDetail::SaveOffsetLiftRecord;
using Plan = std::vector<std::uint32_t>;

constexpr std::uint32_t NullOffset = 0x7du;
constexpr std::uint32_t SEndpgm = 0xbf810000u;
constexpr std::uint32_t SWaitcntLgkm = 0xbf8cc07fu;

void Check(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::uint32_t SmemWord0(std::uint32_t opcode, std::uint32_t destination) {
    return 0xf4000000u | (opcode << 18u) | (destination << 6u) | 2u;
}

std::uint32_t SmemWord1(std::uint32_t scalarOffset, std::int32_t offset) {
    return (scalarOffset << 25u) | (static_cast<std::uint32_t>(offset) & 0x1fffffu);
}

struct Program {
    std::int32_t dwordOffset = 0xf0;
    std::int32_t pairOffset = 0xe8;
    std::int32_t wideOffset = 0x40;
    std::int32_t constantOffset = 0x20;
    std::uint32_t bufferOffset = 0x10;
    std::uint32_t moveSource = 1;

    std::vector<std::uint32_t> Words() const {
        return {
            SmemWord0(8, 10), SmemWord1(6, dwordOffset),
            SmemWord0(9, 12), SmemWord1(6, pairOffset),
            SmemWord0(11, 16), SmemWord1(6, wideOffset),
            SmemWord0(8, 24), SmemWord1(NullOffset, constantOffset),
            0xe0300000u | bufferOffset, 0x80010100u,
            SWaitcntLgkm,
            0xbe800300u | (3u << 16u) | moveSource,
            SEndpgm,
            0x65726162u, 0x746f6f66u, 0x803b94feu, 0u, 1u, 0x4cu, 0u,
        };
    }
};

Program With(std::int32_t dword, std::int32_t pair) {
    Program program;
    program.dwordOffset = dword;
    program.pairOffset = pair;
    return program;
}

std::string Text(const Plan& plan) {
    std::string text = "{";
    for (const auto programCounter : plan) text += " " + std::to_string(programCounter);
    return text + " }";
}

void Expect(const Plan& actual, const Plan& expected, const std::string& what) {
    Check(actual == expected, what + ": plan " + Text(actual) + ", expected " + Text(expected));
}

void VerifyFirstRun() {
    OffsetLiftRegistry registry;
    Expect(registry.Plan(0x1000, Program{}.Words()), {}, "first copy");
    Expect(registry.Plan(0x2000, With(0xf4, 0xe8).Words()), {0x0}, "second copy");
    Expect(registry.Plan(0x3000, With(0xf8, 0xe8).Words()), {0x0}, "third copy");
    Expect(registry.Plan(0x1000, Program{}.Words()), {}, "first copy again");
    Expect(registry.Plan(0x4000, Program{}.Words()), {0x0}, "an unchanged copy at another address");
    const auto totals = registry.Totals();
    Check(totals.families == 1u && totals.liftedPlans == 3u && totals.widenings == 0u && totals.fromRecord == 0u, "first run counts");
    Check(registry.TakeChanged() && !registry.TakeChanged(), "a new family changes the record once");
    const auto record = registry.Record();
    Check(record.size() == 1u && record.begin()->first == MaskImmediateOffsets(Program{}.Words()).hash && record.begin()->second == Plan{0x0}, "the record holds the family by its masked hash");
}

void VerifyWidening() {
    OffsetLiftRegistry registry;
    static_cast<void>(registry.Plan(0x1000, Program{}.Words()));
    Expect(registry.Plan(0x2000, With(0xf4, 0xe8).Words()), {0x0}, "second copy");
    Expect(registry.Plan(0x3000, With(0xf4, 0xec).Words()), {0x0, 0x8}, "a copy that differs further");
    Expect(registry.Plan(0x5000, With(0xf0, 0xf0).Words()), {0x0, 0x8}, "a copy after the widening");
    Expect(registry.Plan(0x2000, With(0xf4, 0xe8).Words()), {0x0}, "the earlier lifted copy");
    Check(registry.Totals().widenings == 1u, "one widening");
    Check(registry.Record().begin()->second == Plan{0x0, 0x8}, "the record holds the widened set");
}

void VerifyUnliftableFamily() {
    OffsetLiftRegistry registry;
    Program first;
    Program buffer;
    buffer.bufferOffset = 0x14;
    static_cast<void>(registry.Plan(0x1000, first.Words()));
    Expect(registry.Plan(0x2000, buffer.Words()), {}, "a copy that differs at a MUBUF offset");
    Expect(registry.Plan(0x3000, With(0xf4, 0xe8).Words()), {}, "a later copy of that family");
    Check(registry.Record().empty() && registry.Totals().liftedPlans == 0u, "nothing recorded or lifted");
}

void VerifyRecordedRun() {
    OffsetLiftRegistry learn;
    static_cast<void>(learn.Plan(0x1000, Program{}.Words()));
    static_cast<void>(learn.Plan(0x2000, With(0xf4, 0xec).Words()));
    const auto text = FormatOffsetLiftRecord(learn.Record());
    OffsetLiftRegistry next(ParseOffsetLiftRecord(text));
    Expect(next.Plan(0x1000, Program{}.Words()), {0x0, 0x8}, "the first copy with a record");
    Expect(next.Plan(0x2000, With(0xf4, 0xec).Words()), {0x0, 0x8}, "the second copy with a record");
    Check(next.Totals().fromRecord == 1u && !next.TakeChanged(), "a recorded family that does not widen leaves the record alone");
    Program other;
    other.moveSource = 2;
    Expect(next.Plan(0x6000, other.Words()), {}, "other code (negative control)");
}

void VerifyWrongRecords() {
    const auto hash = MaskImmediateOffsets(Program{}.Words()).hash;
    for (const auto& wrong : {Plan{0x18}, Plan{0x10}, Plan{0x20}, Plan{0x4}, Plan{0x0, 0x40}}) {
        OffsetLiftRegistry registry(OffsetLiftRecord{{hash, wrong}});
        Expect(registry.Plan(0x1000, Program{}.Words()), {}, "a record naming " + Text(wrong));
        Expect(registry.Plan(0x2000, With(0xf4, 0xe8).Words()), {0x0}, "the second copy after a wrong record " + Text(wrong));
    }
    OffsetLiftRegistry registry(OffsetLiftRecord{{hash, Plan{0x8}}});
    Expect(registry.Plan(0x1000, Program{}.Words()), {0x8}, "a recorded site that does not vary");
    Expect(registry.Plan(0x2000, With(0xf4, 0xe8).Words()), {0x0, 0x8}, "a copy that differs elsewhere");
    OffsetLiftRegistry foreign(OffsetLiftRecord{{hash ^ 1u, Plan{0x0}}});
    Expect(foreign.Plan(0x1000, Program{}.Words()), {}, "a record of another family");
}

void VerifyCapacity() {
    const auto words = [](std::int32_t delta) {
        std::vector<std::uint32_t> code;
        for (std::uint32_t site = 0; site < 17u; ++site) {
            code.push_back(SmemWord0(8, 10));
            code.push_back(SmemWord1(6, static_cast<std::int32_t>(site * 4u) + delta));
        }
        code.push_back(SEndpgm);
        return code;
    };
    OffsetLiftRegistry registry;
    static_cast<void>(registry.Plan(0x1000, words(0)));
    Expect(registry.Plan(0x2000, words(0x100)), {}, "17 differing sites");
}

void VerifyRefuse() {
    OffsetLiftRegistry registry;
    static_cast<void>(registry.Plan(0x1000, Program{}.Words()));
    Expect(registry.Plan(0x2000, With(0xf4, 0xe8).Words()), {0x0}, "second copy");
    static_cast<void>(registry.TakeChanged());
    registry.Refuse(With(0xf4, 0xe8).Words(), true);
    Check(registry.Record().empty() && registry.TakeChanged(), "a refused family leaves the record");
    Expect(registry.Plan(0x3000, With(0xf8, 0xe8).Words()), {}, "a copy of a refused family");
    Check(registry.Totals().refused == 1u, "one refusal");
    OffsetLiftRegistry kept;
    static_cast<void>(kept.Plan(0x1000, Program{}.Words()));
    Expect(kept.Plan(0x2000, With(0xf4, 0xe8).Words()), {0x0}, "second copy (kept record)");
    static_cast<void>(kept.TakeChanged());
    kept.Refuse(With(0xf4, 0xe8).Words(), false);
    Check(kept.Record().size() == 1u && !kept.TakeChanged(), "a family refused for another reason keeps its record entry");
    Expect(kept.Plan(0x3000, With(0xf8, 0xe8).Words()), {}, "a copy of a family refused for another reason stays literal in this run");
    OffsetLiftRegistry next{kept.Record()};
    Expect(next.Plan(0x1000, Program{}.Words()), {0x0}, "the next run lifts it from the kept record");
}

void VerifyFailureKind() {
    const auto rethrown = [](const std::exception& error, const std::string& text) -> bool {
        try {
            ShaderRecompiler::RethrowWithText(error, text);
        } catch (const std::exception& wrapped) {
            Check(std::string(wrapped.what()) == text, "the rethrown error carries the new text");
            return AgcDriver::DriverDetail::IsLiftedOffsetFailure(wrapped);
        }
        return false;
    };
    const ShaderRecompiler::LiftedOffsetError lifted("lifted load offsets do not match their layout");
    const std::runtime_error other("a request whose dump happens to read lift");
    Check(AgcDriver::DriverDetail::IsLiftedOffsetFailure(lifted), "a LiftedOffsetError is a lift failure");
    Check(!AgcDriver::DriverDetail::IsLiftedOffsetFailure(other), "another error is not one, whatever its text says");
    Check(rethrown(lifted, "ShaderRecompiler::Recompile: wrapped"), "a lift failure stays one through a wrapper that adds text");
    Check(!rethrown(other, "shader 0x1000 stage 7: lifted load offsets"), "another error rethrown with text about lifting stays another error");
    Check(rethrown(ShaderRecompiler::LiftedOffsetError("x"), "once") && rethrown(ShaderRecompiler::LiftedOffsetError("once"), "twice"), "a lift failure stays one through two wrappers");
}

void VerifyPlannerFailure() {
    const std::vector<std::uint32_t> unsupported{0xd7ff0000u, 0u, SEndpgm};
    bool threw = false;
    try {
        OffsetLiftRegistry registry;
        static_cast<void>(registry.Plan(0x1000, unsupported));
    } catch (const std::exception&) {
        threw = true;
    }
    Check(threw, "the registry did not refuse to decode an unsupported instruction");
    OffsetLiftPlanner planner;
    const auto owner = std::make_shared<int>(0);
    auto result = planner.Plan(0x1000, owner, 0, unsupported);
    Check(result.plan.empty() && result.failure.has_value() && !result.announce, "a program that cannot be decoded is not planned literal with its failure");
    result = planner.Plan(0x1000, owner, 0, unsupported);
    Check(result.plan.empty() && !result.failure.has_value(), "a failed plan stays literal for its address");
    Expect(planner.Plan(0x2000, owner, 0, Program{}.Words()).plan, {}, "first copy after a failed plan");
    const auto second = planner.Plan(0x3000, owner, 0, With(0xf4, 0xe8).Words());
    Check(second.plan == Plan{0x0} && second.announce && !second.failure.has_value(), "second copy after a failed plan");
}

void VerifyPlannerRefusal() {
    OffsetLiftPlanner planner;
    const auto owner = std::make_shared<int>(0);
    Program other;
    other.moveSource = 2;
    auto otherCopy = other;
    otherCopy.dwordOffset = 0xf4;
    Expect(planner.Plan(0x1000, owner, 0, Program{}.Words()).plan, {}, "first copy");
    Expect(planner.Plan(0x2000, owner, 0, With(0xf4, 0xe8).Words()).plan, {0x0}, "second copy");
    Expect(planner.Plan(0x3000, owner, 0, With(0xf8, 0xe8).Words()).plan, {0x0}, "third copy");
    Expect(planner.Plan(0x5000, owner, 0, other.Words()).plan, {}, "first copy of another family");
    Expect(planner.Plan(0x6000, owner, 0, otherCopy.Words()).plan, {0x0}, "second copy of another family");
    planner.Refuse(0x3000, With(0xf8, 0xe8).Words(), false);
    Expect(planner.Plan(0x2000, owner, 0, With(0xf4, 0xe8).Words()).plan, {}, "a new build at an address planned lifted before its family was refused");
    Expect(planner.Plan(0x3000, owner, 0, With(0xf8, 0xe8).Words()).plan, {}, "the refused address");
    Expect(planner.Plan(0x1000, owner, 0, Program{}.Words()).plan, {}, "the literal first copy");
    Expect(planner.Plan(0x6000, owner, 0, otherCopy.Words()).plan, {0x0}, "a copy of a family that was not refused");
    const auto fresh = std::make_shared<int>(1);
    Expect(planner.Plan(0x6000, fresh, 0, otherCopy.Words()).plan, {0x0}, "the copy of the family that was not refused, from a new snapshot");
}

void VerifyRecordText() {
    const OffsetLiftRecord record{{0x0123456789abcdefull, {0x1e8c, 0x1ea4, 0x1fe0}}, {0x42ull, {0x8}}};
    const auto text = FormatOffsetLiftRecord(record);
    Check(text == "aps5-offset-lift-families 1\n0000000000000042 8\n0123456789abcdef 1e8c 1ea4 1fe0\n", "record text: " + text);
    Check(ParseOffsetLiftRecord(text) == record, "record round trip");
    std::string crlf;
    for (const char symbol : text) {
        if (symbol == '\n') crlf += '\r';
        crlf += symbol;
    }
    Check(ParseOffsetLiftRecord(crlf) == record, "record with CRLF line ends");
    Check(ParseOffsetLiftRecord("aps5-offset-lift-families 2\n42 8\n").empty(), "another record version is ignored");
    Check(ParseOffsetLiftRecord("").empty() && ParseOffsetLiftRecord("aps5-offset-lift-families 1").empty(), "an empty record");
    const auto partial = ParseOffsetLiftRecord("aps5-offset-lift-families 1\n42\nzz 8\n43 8 4\n44 6\n45 8 c\n46 1 2 3 4 5 6 7 8 9 a b c d e f 10 11\n47  10   14 \n");
    Check(partial == OffsetLiftRecord{{0x45ull, {0x8, 0xc}}, {0x47ull, {0x10, 0x14}}}, "malformed lines are skipped");
    const auto path = std::filesystem::temp_directory_path() / ("aps5-offset-lift-test-" + std::to_string(reinterpret_cast<std::uintptr_t>(&record)) + ".txt");
    Check(SaveOffsetLiftRecord(path, record), "record saved");
    Check(LoadOffsetLiftRecord(path) == record, "record loaded");
    std::filesystem::remove(path);
    Check(LoadOffsetLiftRecord(path).empty(), "a missing record is empty");
}

}

int main() {
    try {
        VerifyFirstRun();
        VerifyWidening();
        VerifyUnliftableFamily();
        VerifyRecordedRun();
        VerifyWrongRecords();
        VerifyCapacity();
        VerifyRefuse();
        VerifyFailureKind();
        VerifyPlannerFailure();
        VerifyPlannerRefusal();
        VerifyRecordText();
        std::puts("offset lift tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
