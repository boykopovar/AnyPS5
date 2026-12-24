#include <codegen/x86/AdxLowering.hpp>
#include <codegen/x86/IAmd64OnlyInstructionMatcher.hpp>
#include <codegen/IAmd64OnlyConverter.hpp>
#include <codegen/CodegenException.hpp>
#include <array>
#include <algorithm>
#include <cstring>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>
#if (defined(__linux__) || defined(__APPLE__)) && defined(__x86_64__)
#include <cpuid.h>
#include <sys/mman.h>
#endif

namespace {

using Bytes = std::vector<std::uint8_t>;

void require(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

void decoding() {
    const Bytes adcx32{0x66, 0x0F, 0x38, 0xF6, 0xC1};
    const Bytes adcx64{0x66, 0x4C, 0x0F, 0x38, 0xF6, 0xC1};
    const Bytes adox64{0xF3, 0x4C, 0x0F, 0x38, 0xF6, 0xC2};
    const Bytes adcxStack{0x66, 0x48, 0x0F, 0x38, 0xF6, 0x44, 0x24, 0x08};
    const Bytes adcxRip{0x66, 0x48, 0x0F, 0x38, 0xF6, 0x05, 0x10, 0x00, 0x00, 0x00};
    const Bytes adcxAddress32{0x67, 0x66, 0x0F, 0x38, 0xF6, 0x05, 0x10, 0x00, 0x00, 0x00};
    const auto first = Codegen::DecodeAdx(adcx32.data(), adcx32.size());
    const auto second = Codegen::DecodeAdx(adcx64.data(), adcx64.size());
    const auto third = Codegen::DecodeAdx(adox64.data(), adox64.size());
    const auto fourth = Codegen::DecodeAdx(adcxStack.data(), adcxStack.size());
    const auto fifth = Codegen::DecodeAdx(adcxRip.data(), adcxRip.size());
    const auto sixth = Codegen::DecodeAdx(adcxAddress32.data(), adcxAddress32.size());
    require(first && !first->Overflow && !first->Wide && first->Destination == 0 && first->Source == 1, "ADCX 32-bit registers decoded incorrectly");
    require(second && !second->Overflow && second->Wide && second->Destination == 8 && second->Source == 1, "ADCX REX extensions decoded incorrectly");
    require(third && third->Overflow && third->Wide && third->Destination == 8 && third->Source == 2, "ADOX REX extensions decoded incorrectly");
    require(fourth && fourth->Memory && fourth->Memory->StackBase && fourth->Memory->Displacement == 8, "ADCX stack operand decoded incorrectly");
    require(fifth && fifth->Memory && fifth->Memory->RipRelative, "ADCX RIP-relative source was not identified");
    require(sixth && sixth->Memory && sixth->Memory->RipRelative, "ADCX address-size RIP-relative source was not identified");
    for (const auto& bytes : {Bytes{0x0F, 0x38, 0xF6, 0xC1}, Bytes{0xF2, 0x0F, 0x38, 0xF6, 0xC1}, Bytes{0x66, 0xF3, 0x0F, 0x38, 0xF6, 0xC1}})
        require(!Codegen::DecodeAdx(bytes.data(), bytes.size()), "An instruction without the mandatory ADX prefix matched");
    const auto rosetta = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const auto intel = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Intel);
    require(rosetta->Match(adcx32.data(), adcx32.size()).has_value(), "Rosetta mode did not lower ADCX");
    require(rosetta->Match(adox64.data(), adox64.size()).has_value(), "Rosetta mode did not lower ADOX");
    require(rosetta->Match(adcxRip.data(), adcxRip.size())->Relocations.size() == 1, "ADCX RIP-relative source has no relocation");
    require(!intel->Match(adcx32.data(), adcx32.size()), "Intel mode rewrote ADCX");
}

void conversion() {
    const auto converter = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Rosetta);
    const std::array<std::uint8_t, 3> adxOpcode{0x0F, 0x38, 0xF6};
    for (const auto& instruction : {Bytes{0x66, 0x0F, 0x38, 0xF6, 0xC1}, Bytes{0xF3, 0x0F, 0x38, 0xF6, 0xC1}}) {
        Bytes file(0x300, 0xCC);
        std::copy(instruction.begin(), instruction.end(), file.begin() + 0x200);
        const auto trailing = instruction.size() == 4 ? std::uint8_t{0x90} : std::uint8_t{0xC3};
        file[0x200 + instruction.size()] = trailing;
        file[0x200 + instruction.size() + 1] = 0xC3;
        const Domain::ProgramHeader segment{1, 5, 0x200, 0x1000, 0, instruction.size() + (trailing == 0x90 ? 2 : 1), instruction.size() + (trailing == 0x90 ? 2 : 1), 16};
        const auto result = converter->Convert(file, {segment});
        require(result.Trampolines.size() == 1 && result.Reports.size() == 1, "The converter did not lower an ADX instruction");
        const auto& trampoline = result.Trampolines.front();
        require(result.Reports.front().InstructionName == (instruction.front() == 0x66 ? "ADCX" : "ADOX"), "The converter reported the wrong ADX instruction");
        require(std::search(trampoline.Body.begin(), trampoline.Body.begin() + static_cast<std::ptrdiff_t>(trampoline.ReturnBranchOffset), adxOpcode.begin(), adxOpcode.end()) == trampoline.Body.begin() + static_cast<std::ptrdiff_t>(trampoline.ReturnBranchOffset), "The converter left an unsupported ADX opcode in the trampoline");
    }
}

#if (defined(__linux__) || defined(__APPLE__)) && defined(__x86_64__)

struct Run {
    std::uint64_t Value;
    std::uint64_t Flags;
    std::uint64_t Stack;
};

Run callCode(const std::uint8_t* code, const std::uint64_t destination, const std::uint64_t source, const std::uint64_t initialFlags, const std::uint64_t memorySource) {
    Run result{};
    asm volatile(
        "mov %[destination], %%rax\n\t"
        "mov %[source], %%rcx\n\t"
        "mov %[source], %%r9\n\t"
        "sub $128, %%rsp\n\t"
        "mov %[memorySource], (%%rsp)\n\t"
        "lea -8(%%rsp), %[stack]\n\t"
        "mov %[initialFlags], %%r11\n\t"
        "push %%r11\n\t"
        "popfq\n\t"
        "call *%[code]\n\t"
        "pushfq\n\t"
        "pop %[flags]\n\t"
        "add $128, %%rsp\n\t"
        "mov %%rax, %[value]\n\t"
        : [value] "=&r"(result.Value), [flags] "=&r"(result.Flags), [stack] "=&r"(result.Stack)
        : [destination] "r"(destination), [source] "r"(source), [initialFlags] "r"(initialFlags), [memorySource] "r"(memorySource), [code] "r"(code)
        : "rax", "rcx", "r9", "r11", "memory", "cc");
    return result;
}

Run executeCode(Bytes codeBytes, const std::uint64_t destination, const std::uint64_t source, const std::uint64_t initialFlags, const std::uint64_t memorySource = 0, const std::optional<std::size_t> returnBranchOffset = std::nullopt) {
    const auto ret = codeBytes.size();
    if (returnBranchOffset) {
        const auto displacement = static_cast<std::int32_t>(ret - (*returnBranchOffset + 5));
        std::memcpy(codeBytes.data() + *returnBranchOffset + 1, &displacement, sizeof(displacement));
    }
    codeBytes.push_back(0xC3);
    auto* code = static_cast<std::uint8_t*>(mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    require(code != MAP_FAILED, "Cannot allocate executable memory for an ADX stub");
    std::memcpy(code, codeBytes.data(), codeBytes.size());
    const auto result = callCode(code, destination, source, initialFlags, memorySource);
    munmap(code, 4096);
    return result;
}


Run execute(const Bytes& site, const std::uint64_t destination, const std::uint64_t source, const std::uint64_t initialFlags, const std::uint64_t memorySource = 0) {
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const auto match = matcher->Match(site.data(), site.size());
    require(match && match->Lowering == Codegen::Amd64OnlyLowering::Trampoline, "An ADX trampoline was not produced");
    return executeCode(match->StubBody, destination, source, initialFlags, memorySource, match->ReturnBranchOffset);
}

std::optional<Run> executeMoved(const Bytes& site, const std::uint64_t destination, const std::uint64_t initialFlags, const std::uint64_t memoryValue) {
    constexpr std::size_t kSiteOffset = 0x400;
    constexpr std::size_t kStubOffset = 0x100;
    constexpr std::size_t kDataOffset = 0x800;
    auto* page = static_cast<std::uint8_t*>(mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0));
#ifdef __APPLE__
    // A 64-bit macOS executable's zero page covers the low 4 GiB, so there is no memory a 32-bit address can reach.
    if (page == MAP_FAILED) return std::nullopt;
#else
    require(page != MAP_FAILED, "Cannot allocate low executable memory for an ADX stub");
#endif
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const auto match = matcher->Match(site.data(), site.size());
    require(match && match->Lowering == Codegen::Amd64OnlyLowering::Trampoline, "An ADX trampoline was not produced for a moved site");
    require(match->Relocations.size() == 1 && match->Relocations[0].AddressSize32, "The address-size RIP-relative source was not relocated");
    auto body = match->StubBody;
    Codegen::ApplyStubRelocations(body, match->Relocations, reinterpret_cast<std::uint64_t>(page) + kSiteOffset, reinterpret_cast<std::uint64_t>(page) + kStubOffset, 0);
    const auto ret = body.size();
    const auto branch = static_cast<std::int32_t>(ret - (match->ReturnBranchOffset + 5));
    std::memcpy(body.data() + match->ReturnBranchOffset + 1, &branch, sizeof(branch));
    body.push_back(0xC3);
    std::memcpy(page + kStubOffset, body.data(), body.size());
    std::memcpy(page + kDataOffset, &memoryValue, sizeof(memoryValue));
    const auto run = callCode(page + kStubOffset, destination, 0, initialFlags, 0);
    munmap(page, 4096);
    return run;
}

constexpr std::uint64_t preservationSentinel = 0xBADC0FFEE0DDF00Dull;

struct PreservationState {
    std::array<std::uint64_t, 16> Input{};
    std::array<std::uint64_t, 16> Output{};
    std::uint64_t InputFlags = 0;
    std::uint64_t Flags = 0;
    std::array<std::uint64_t, 16> RedZone{};
    std::uint64_t EntryRsp = 0;
};

class PreservationExecution {
public:
    explicit PreservationExecution(const Bytes& site) {
        const auto operands = Codegen::DecodeAdx(site.data(), site.size());
        require(operands.has_value(), "Preservation site was not ADCX/ADOX");
        push(0);
        for (const auto reg : {3, 5, 12, 13, 14, 15}) push(static_cast<std::uint8_t>(reg));
        rspToCell(48);
        statePtrToCell(0);
        loadCellTo(0, 256);
        push(0);
        bytes.push_back(0x9D);
        bytes.insert(bytes.end(), {0x48, 0x8D, 0xA4, 0x24});
        append32(-128);
        bytes.insert(bytes.end(), {0x48, 0xB8});
        append64(preservationSentinel);
        for (int slot = 0; slot < 16; ++slot) storeAtStack(0, -128 + slot * 8);
        rspToCell(72);
        for (std::uint8_t reg = 15; reg >= 1 && reg < 16; --reg) {
            if (reg == 4 || reg == 7) continue;
            load(reg, reg * 8);
        }
        load(0, 0);
        load(7, 7 * 8);
        Codegen::StubBodyBuilder builder;
        Codegen::EmitAdx(builder, *operands);
        const auto body = builder.Finish();
        require(body.Relocations.empty(), "Register preservation sites must not need relocations");
        bytes.insert(bytes.end(), body.Bytes.begin(), body.Bytes.begin() + static_cast<std::ptrdiff_t>(body.ReturnBranchOffset));
        rspToCell(24);
        raxToCell(80);
        for (int slot = 0; slot < 16; ++slot) {
            stackLoad(0, -128 + slot * 8);
            raxToCell(96 + slot * 8);
        }
        loadCellTo(0, 80);
        rspFromCell(72);
        for (std::uint8_t reg = 0; reg < 16; ++reg) {
            if (reg == 4) continue;
            push(reg);
        }
        bytes.push_back(0x9C);
        statePtrFromCell(0);
        popToState(33 * 8);
        for (int reg = 15; reg >= 0; --reg) {
            if (reg == 4) continue;
            popToState((16 + reg) * 8);
        }
        loadCellTo(0, 24);
        store(0, 20 * 8);
        for (int slot = 0; slot < 16; ++slot) {
            loadCellTo(0, 96 + slot * 8);
            store(0, (34 + slot) * 8);
        }
        rspFromCell(48);
        for (const auto reg : {15, 14, 13, 12, 5, 3}) pop(static_cast<std::uint8_t>(reg));
        pop(0);
        bytes.push_back(0xC3);
        require(bytes.size() < 4096, "Preservation wrapper exceeded its code page");
        code = static_cast<std::uint8_t*>(mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        require(code != MAP_FAILED, "Cannot allocate preservation test pages");
        std::memcpy(code, bytes.data(), bytes.size());
        require(mprotect(code, 4096, PROT_READ | PROT_EXEC) == 0, "Cannot make preservation wrapper executable");
    }

    ~PreservationExecution() { if (code != MAP_FAILED) munmap(code, 8192); }

    void Run(PreservationState& state) const {
        std::memcpy(code + 4096 + 256, &state.InputFlags, sizeof(state.InputFlags));
        reinterpret_cast<void (*)(PreservationState*)>(code)(&state);
        std::memcpy(&state.EntryRsp, code + 4096 + 72, sizeof(state.EntryRsp));
    }

private:
    Bytes bytes;
    std::uint8_t* code = reinterpret_cast<std::uint8_t*>(MAP_FAILED);

    void append32(const std::int32_t value) {
        for (unsigned shift = 0; shift < 32; shift += 8) bytes.push_back(static_cast<std::uint8_t>(static_cast<std::uint32_t>(value) >> shift));
    }
    void append64(const std::uint64_t value) {
        for (unsigned shift = 0; shift < 64; shift += 8) bytes.push_back(static_cast<std::uint8_t>(value >> shift));
    }
    void push(const std::uint8_t reg) {
        if (reg >= 8) bytes.push_back(0x41);
        bytes.push_back(static_cast<std::uint8_t>(0x50 | (reg & 7)));
    }
    void pop(const std::uint8_t reg) {
        if (reg >= 8) bytes.push_back(0x41);
        bytes.push_back(static_cast<std::uint8_t>(0x58 | (reg & 7)));
    }
    void load(const std::uint8_t reg, const int displacement) {
        bytes.push_back(static_cast<std::uint8_t>(0x48 | ((reg & 8) >> 1)));
        bytes.push_back(0x8B);
        bytes.push_back(static_cast<std::uint8_t>(0x80 | ((reg & 7) << 3) | 7));
        append32(displacement);
    }
    void store(const std::uint8_t reg, const int displacement) {
        bytes.push_back(static_cast<std::uint8_t>(0x48 | ((reg & 8) >> 1)));
        bytes.push_back(0x89);
        bytes.push_back(static_cast<std::uint8_t>(0x80 | ((reg & 7) << 3) | 7));
        append32(displacement);
    }
    void stackLoad(const std::uint8_t reg, const int displacement) {
        bytes.push_back(static_cast<std::uint8_t>(0x48 | ((reg & 8) >> 1)));
        bytes.push_back(0x8B);
        bytes.push_back(static_cast<std::uint8_t>(0x80 | ((reg & 7) << 3) | 4));
        bytes.push_back(0x24);
        append32(displacement);
    }
    void storeAtStack(const std::uint8_t reg, const int displacement) {
        bytes.push_back(static_cast<std::uint8_t>(0x48 | ((reg & 8) >> 1)));
        bytes.push_back(0x89);
        bytes.push_back(static_cast<std::uint8_t>(0x80 | ((reg & 7) << 3) | 4));
        bytes.push_back(0x24);
        append32(displacement);
    }
    void popToState(const int displacement) {
        pop(0);
        store(0, displacement);
    }
    void rspToCell(const int slot) {
        bytes.insert(bytes.end(), {0x48, 0x89, 0x25});
        append32(static_cast<std::int32_t>(4096 + slot - (bytes.size() + 4)));
    }
    void rspFromCell(const int slot) {
        bytes.insert(bytes.end(), {0x48, 0x8B, 0x25});
        append32(static_cast<std::int32_t>(4096 + slot - (bytes.size() + 4)));
    }
    void raxToCell(const int slot) {
        bytes.insert(bytes.end(), {0x48, 0x89, 0x05});
        append32(static_cast<std::int32_t>(4096 + slot - (bytes.size() + 4)));
    }
    void statePtrToCell(const int slot) {
        bytes.insert(bytes.end(), {0x48, 0x89, 0x3D});
        append32(static_cast<std::int32_t>(4096 + slot - (bytes.size() + 4)));
    }
    void statePtrFromCell(const int slot) {
        bytes.insert(bytes.end(), {0x48, 0x8B, 0x3D});
        append32(static_cast<std::int32_t>(4096 + slot - (bytes.size() + 4)));
    }
    void loadCellTo(const std::uint8_t reg, const int slot) {
        bytes.push_back(static_cast<std::uint8_t>(0x48 | ((reg & 8) >> 1)));
        bytes.push_back(0x8B);
        bytes.push_back(static_cast<std::uint8_t>(0x05 | ((reg & 7) << 3)));
        append32(static_cast<std::int32_t>(4096 + slot - (bytes.size() + 4)));
    }
};

Bytes registerSite(const bool wide, const bool overflow, const std::uint8_t destination, const std::uint8_t source) {
    const auto rex = static_cast<std::uint8_t>((wide ? 8 : 0) | ((destination & 8) >> 1) | ((source & 8) >> 3));
    Bytes bytes{static_cast<std::uint8_t>(overflow ? 0xF3 : 0x66)};
    if (rex != 0) bytes.push_back(static_cast<std::uint8_t>(0x40 | rex));
    bytes.insert(bytes.end(), {0x0F, 0x38, 0xF6, static_cast<std::uint8_t>(0xC0 | ((destination & 7) << 3) | (source & 7))});
    return bytes;
}

void checkPreservation(const PreservationState& state, const Codegen::AdxOperands& operands) {
    const auto mask = operands.Wide ? ~std::uint64_t{0} : std::uint64_t{0xFFFFFFFF};
    const auto flagMask = operands.Overflow ? std::uint64_t{0x800} : std::uint64_t{1};
    const auto carryIn = operands.Overflow ? (state.InputFlags >> 11) & 1 : state.InputFlags & 1;
    const auto destination = state.Input[operands.Destination] & mask;
    const auto source = operands.Source == 4 ? state.EntryRsp : state.Input[operands.Source];
    const unsigned __int128 sum = static_cast<unsigned __int128>(destination) + (source & mask) + carryIn;
    const auto expected = static_cast<std::uint64_t>(sum) & mask;
    for (std::size_t reg = 0; reg < 16; ++reg) {
        if (reg == 4) require(state.Output[reg] == state.EntryRsp, "ADX changed the guest stack pointer");
        else require(state.Output[reg] == (reg == operands.Destination ? expected : state.Input[reg]), "ADX changed an unrelated guest register or produced the wrong destination");
    }
    const auto expectedFlags = (state.InputFlags & ~flagMask) | ((sum >> (operands.Wide ? 64 : 32)) != 0 ? flagMask : 0);
    require((state.Flags & 0x8D5) == (expectedFlags & 0x8D5), "ADX changed unrelated arithmetic flags");
    for (const auto value : state.RedZone) require(value == preservationSentinel, "ADX changed the caller red zone");
}

PreservationState initialPreservationState() {
    PreservationState state;
    for (std::size_t reg = 0; reg < 16; ++reg) state.Input[reg] = 0xABCD123456789000ull + reg * 0x1234567ull;
    state.Input[4] = 0;
    return state;
}

void preservationExecution() {
    const std::array<std::uint64_t, 4> flags{0x2, 0x8D7, 0x3, 0x802};
    const std::array<std::uint64_t, 3> variants{0x123456789ABCDEFull, 0, ~std::uint64_t{0}};
    for (const bool wide : {false, true}) {
        for (const bool overflow : {false, true}) {
            for (std::uint8_t destination = 0; destination < 16; ++destination) {
                if (destination == 4) continue;
                for (std::uint8_t source = 0; source < 16; ++source) {
                    const auto site = registerSite(wide, overflow, destination, source);
                    PreservationExecution executable(site);
                    const auto operands = Codegen::DecodeAdx(site.data(), site.size());
                    require(operands.has_value(), "Generated ADX register site did not decode");
                    for (const auto initialFlags : flags) {
                        for (const auto variant : variants) {
                            auto state = initialPreservationState();
                            state.InputFlags = initialFlags;
                            if (variant == 0) state.Input.fill(0);
                            if (variant == ~std::uint64_t{0}) state.Input.fill(~std::uint64_t{0});
                            state.Input[4] = 0;
                            state.Output.fill(preservationSentinel);
                            executable.Run(state);
                            checkPreservation(state, *operands);
                        }
                    }
                }
            }
        }
    }
}

Run executeNative(const bool wide, const bool adox, const std::uint64_t destination, const std::uint64_t source, const std::uint64_t initialFlags) {
    Bytes instruction{static_cast<std::uint8_t>(adox ? 0xF3 : 0x66)};
    if (wide)
        instruction.push_back(0x48);
    instruction.insert(instruction.end(), {0x0F, 0x38, 0xF6, 0xC1, 0xC3});
    return executeCode(std::move(instruction), destination, source, initialFlags);
}

std::uint64_t expectedResult(const bool wide, const std::uint64_t destination, const std::uint64_t source, const std::uint64_t carry) {
    if (wide)
        return destination + source + carry;
    return static_cast<std::uint32_t>(destination) + static_cast<std::uint32_t>(source) + static_cast<std::uint32_t>(carry);
}

void execution() {
    for (const bool wide : {false, true}) {
        for (const bool adox : {false, true}) {
            Bytes site{static_cast<std::uint8_t>(adox ? 0xF3 : 0x66)};
            if (wide)
                site.push_back(0x48);
            site.insert(site.end(), {0x0F, 0x38, 0xF6, 0xC1});
            const auto mask = wide ? std::numeric_limits<std::uint64_t>::max() : std::uint64_t{0xFFFFFFFF};
            const auto high = wide ? std::numeric_limits<std::uint64_t>::max() : std::uint64_t{0xFFFFFFFF};
            const auto upperBits = wide ? std::uint64_t{2} : std::uint64_t{0xDEADBEEF00000001};
            const std::array<std::uint64_t, 5> values{0, 1, wide ? 0x7FFFFFFFFFFFFFFFull : 0x7FFFFFFFull, high, upperBits};
            for (const auto destination : values) {
                for (const auto source : values) {
                    for (const auto inputFlag : {std::uint64_t{0}, std::uint64_t{1}}) {
                        const auto flagMask = adox ? std::uint64_t{0x800} : std::uint64_t{1};
                        const auto initial = (std::uint64_t{0x8D7} & ~flagMask) | (inputFlag ? flagMask : 0);
                        const auto run = execute(site, destination, source, initial);
                        const auto expected = expectedResult(wide, destination, source, inputFlag) & mask;
                        require(run.Value == expected, "ADX register lowering produced the wrong sum");
                        const bool carry = wide
                            ? (expected < destination || (inputFlag != 0 && expected == destination))
                            : ((static_cast<std::uint64_t>(static_cast<std::uint32_t>(destination)) + static_cast<std::uint32_t>(source) + inputFlag) >> 32) != 0;
                        const auto expectedFlags = (initial & ~flagMask) | (carry ? flagMask : 0);
                        require((run.Flags & 0x8D5) == (expectedFlags & 0x8D5), "ADX lowering produced the wrong carry flag or changed an unrelated arithmetic flag");
                    }
                }
            }
        }
    }
    unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
    const bool hasAdx = __get_cpuid_count(7, 0, &eax, &ebx, &ecx, &edx) != 0 && (ebx & (1u << 19)) != 0;
    if (hasAdx) {
        for (const bool wide : {false, true}) {
            for (const bool adox : {false, true}) {
                const auto high = wide ? std::numeric_limits<std::uint64_t>::max() : std::uint64_t{0xFFFFFFFF};
                const auto upperBits = wide ? std::uint64_t{2} : std::uint64_t{0xDEADBEEF00000001};
                const std::array<std::uint64_t, 5> values{0, 1, wide ? 0x7FFFFFFFFFFFFFFFull : 0x7FFFFFFFull, high, upperBits};
                for (const auto destination : values) {
                    for (const auto source : values) {
                        for (const auto inputFlag : {std::uint64_t{0}, std::uint64_t{1}}) {
                            const auto flagMask = adox ? std::uint64_t{0x800} : std::uint64_t{1};
                            const auto initial = (std::uint64_t{0x8D7} & ~flagMask) | (inputFlag ? flagMask : 0);
                            Bytes site{static_cast<std::uint8_t>(adox ? 0xF3 : 0x66)};
                            if (wide)
                                site.push_back(0x48);
                            site.insert(site.end(), {0x0F, 0x38, 0xF6, 0xC1});
                            const auto lowered = execute(site, destination, source, initial);
                            const auto native = executeNative(wide, adox, destination, source, initial);
                            require(lowered.Value == native.Value && (lowered.Flags & 0x8D5) == (native.Flags & 0x8D5), "ADX lowering differs from native ADX");
                        }
                    }
                }
            }
        }
    }
    const Bytes stackSource{0x66, 0x48, 0x0F, 0x38, 0xF6, 0x44, 0x24, 0x08};
    const auto stackRun = execute(stackSource, 5, 0, 0x202, 7);
    require(stackRun.Value == 12 && (stackRun.Flags & 1) == 0, "ADX lowering did not compensate an RSP-relative memory source");
    const Bytes rspSource{0x66, 0x48, 0x0F, 0x38, 0xF6, 0xC4};
    const auto rspRun = execute(rspSource, 5, 0, 0xA03);
    require(rspRun.Value == rspRun.Stack + 6, "ADX lowering did not preserve the original RSP source value and carry-in");
    require(((rspRun.Flags ^ 0xA03) & 0x8D4) == 0, "ADX lowering did not preserve unrelated flags with RSP as the source");
    const Bytes highSource{0x66, 0x49, 0x0F, 0x38, 0xF6, 0xC1};
    const auto highRun = execute(highSource, 3, 5, 0x202);
    require(highRun.Value == 8, "ADX lowering did not preserve the high source-register extension");
    for (const bool adox : {false, true}) {
        const auto flag = adox ? std::uint64_t{0x800} : std::uint64_t{1};
        Bytes moved{static_cast<std::uint8_t>(0x67), static_cast<std::uint8_t>(adox ? 0xF3 : 0x66), 0x0F, 0x38, 0xF6, 0x05};
        const auto displacement = static_cast<std::int32_t>(0x800 - (0x400 + moved.size() + 4));
        for (std::size_t index = 0; index < 4; ++index)
            moved.push_back(static_cast<std::uint8_t>(static_cast<std::uint32_t>(displacement) >> (index * 8)));
        const auto clear = executeMoved(moved, 5, 0x202, 7);
        if (!clear) {
            std::cout << "ADX lowering: no executable memory below 4 GiB on this host, the moved address-size RIP-relative case was not run\n";
            break;
        }
        require(clear->Value == 12 && (clear->Flags & flag) == 0, "A moved address-size RIP-relative ADX source read the wrong memory");
        const auto carried = executeMoved(moved, 5, 0x202 | flag, 7);
        require(carried && carried->Value == 13 && (carried->Flags & flag) == 0, "A moved address-size RIP-relative ADX source lost the carry-in");
    }
    preservationExecution();
}

#else

void execution() {}

#endif

}

int main() {
    try {
        decoding();
        conversion();
        execution();
        std::cout << "ADX lowering tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
