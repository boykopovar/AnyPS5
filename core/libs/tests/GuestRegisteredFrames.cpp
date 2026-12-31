#include "GuardedBuffer.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/exceptions/Unwind.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <source_location>
#include <thread>
#include <vector>

#ifdef __linux__
#include <sys/mman.h>
#endif

namespace {

constexpr std::size_t CodeSize = 64;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "registered frame check failed at line %u\n", location.line());
    std::exit(1);
}

class FrameSection {
public:
    FrameSection(const void* code, std::size_t size) {
        Append({20, 0, 0, 0, 0, 0, 0, 0, 1, 'z', 'R', 0, 1, 0x78, 16, 1, 0, 0x0c, 7, 8, 0x90, 1, 0, 0});
        fde = used;
        Append({28, 0, 0, 0, static_cast<unsigned char>(fde + 4), 0, 0, 0});
        const auto start = reinterpret_cast<std::uint64_t>(code);
        const std::uint64_t length = size;
        std::memcpy(bytes.data() + used, &start, sizeof(start));
        std::memcpy(bytes.data() + used + 8, &length, sizeof(length));
        used += 16;
        Append({0, 0x44, 0x0e, 16, 0, 0, 0, 0});
    }

    const void* Cie() const { return bytes.data(); }
    const void* Fde() const { return bytes.data() + fde; }
    std::size_t FdeOffset() const { return fde; }
    std::size_t Size() const { return used; }

private:
    void Append(std::initializer_list<unsigned char> values) {
        for (const auto value : values) bytes[used++] = value;
    }

    alignas(8) std::array<unsigned char, 96> bytes{};
    std::size_t used = 0;
    std::size_t fde = 0;
};

std::uintptr_t FunctionAt(const unsigned char* address) {
    return _Unwind_FindEnclosingFunction_nid_postfix(const_cast<unsigned char*>(address) + 1);
}

void TestLookup() {
    static std::array<unsigned char, CodeSize * 2> code{};
    const auto start = reinterpret_cast<std::uintptr_t>(code.data());
    const FrameSection section(code.data(), CodeSize);
    const FrameSection duplicate(code.data(), CodeSize);

    __deregister_frame_nid_postfix(section.Fde());
    __register_frame_nid_postfix(section.Cie());
    Require(FunctionAt(code.data()) == 0);

    __register_frame_nid_postfix(section.Fde());
    Require(FunctionAt(code.data()) == start && FunctionAt(code.data() + CodeSize - 1) == start);
    Require(FunctionAt(code.data() - 1) != start && FunctionAt(code.data() + CodeSize) == 0);

    __register_frame_nid_postfix(duplicate.Fde());
    __register_frame_nid_postfix(section.Fde());
    __deregister_frame_nid_postfix(section.Fde());
    Require(FunctionAt(code.data()) == start);
    __deregister_frame_nid_postfix(duplicate.Fde());
    Require(FunctionAt(code.data()) == 0);

    bool faulted = false;
    try {
        __register_frame_nid_postfix(nullptr);
    } catch (const std::exception&) {
        faulted = true;
    }
    Require(faulted);
}

void RequireFault(const void* fde, std::source_location location = std::source_location::current()) {
    bool faulted = false;
    try {
        __register_frame_nid_postfix(fde);
    } catch (const GuestFaultError&) {
        faulted = true;
    }
    Require(faulted, location);
}

void TestRecordBounds() {
    static std::array<unsigned char, CodeSize> code{};
    const auto start = reinterpret_cast<std::uintptr_t>(code.data());
    const FrameSection section(code.data(), CodeSize);
    const std::size_t size = section.Size();
    const std::size_t fde = section.FdeOffset();
    const std::size_t fdeSize = size - fde;

    GuardedBuffer whole;
    auto* const records = whole.At(size);
    std::memcpy(records, section.Cie(), size);
    __register_frame_nid_postfix(records + fde);
    Require(FunctionAt(code.data()) == start);
    __deregister_frame_nid_postfix(records + fde);
    Require(FunctionAt(code.data()) == 0);

    auto* const augmentationSize = records + fde + 24;
    *augmentationSize = 0x7f;
    __register_frame_nid_postfix(records + fde);
    Require(FunctionAt(code.data()) == 0);
    __register_frame_nid_postfix(section.Fde());
    Require(FunctionAt(code.data()) == start);
    __deregister_frame_nid_postfix(section.Fde());
    Require(FunctionAt(code.data()) == 0);

    GuardedBuffer cut;
    auto* const partial = cut.At(size - 8);
    std::memcpy(partial, section.Cie(), size - 8);
    RequireFault(partial + fde);

    GuardedBuffer alone;
    std::memcpy(alone.Front(), section.Fde(), fdeSize);
    RequireFault(alone.Front());

    GuardedBuffer end;
    std::memset(end.At(4), 0, 4);
    __register_frame_nid_postfix(end.At(4));
    RequireFault(end.At(2));
    Require(FunctionAt(code.data()) == 0);
}

void TestIndirect() {
    static std::array<unsigned char, CodeSize> code{};
    const auto start = reinterpret_cast<std::uintptr_t>(code.data());
    auto slot = start;
    const FrameSection section(&slot, CodeSize);
    alignas(8) std::array<unsigned char, 96> records{};
    std::memcpy(records.data(), section.Cie(), section.Size());
    records[16] = 0x80;
    auto* const fde = records.data() + section.FdeOffset();
    __register_frame_nid_postfix(fde);
    Require(FunctionAt(code.data()) == start);
    __deregister_frame_nid_postfix(fde);
    const std::uintptr_t unreadable = 0x10;
    std::memcpy(fde + 8, &unreadable, sizeof(unreadable));
    RequireFault(fde);
}

void TestStep() {
    static std::array<unsigned char, CodeSize> code{};
    const FrameSection section(code.data(), CodeSize);
    __register_frame_nid_postfix(section.Fde());
    using Step = int (APS5_VABI*)(_Unwind_Context*, bool);
    for (const std::size_t offset : {std::size_t{1}, std::size_t{6}}) {
        const std::size_t slots = offset > 4 ? 2 : 1;
        std::array<std::uintptr_t, 3> stack{};
        stack[slots - 1] = reinterpret_cast<std::uintptr_t>(code.data()) + 9;
        _Unwind_Context context;
        context.registers[7] = reinterpret_cast<std::uintptr_t>(stack.data());
        context.registers[16] = reinterpret_cast<std::uintptr_t>(code.data()) + offset;
        Require(LibcUnwindHasFrame_nid_no_patch(context.registers));
        Require(reinterpret_cast<Step>(context.cursor[8])(&context, false) == 1);
        Require(context.registers[16] == stack[slots - 1]);
        Require(context.registers[7] == reinterpret_cast<std::uintptr_t>(stack.data() + slots));
    }
    __deregister_frame_nid_postfix(section.Fde());
}

void TestThreads() {
    std::vector<std::thread> threads;
    for (int thread = 0; thread < 4; ++thread) {
        threads.emplace_back([] {
            for (int round = 0; round < 500; ++round) {
                const std::vector<unsigned char> code(CodeSize);
                const FrameSection section(code.data(), code.size());
                __register_frame_nid_postfix(section.Fde());
                Require(FunctionAt(code.data()) == reinterpret_cast<std::uintptr_t>(code.data()));
                __deregister_frame_nid_postfix(section.Fde());
            }
        });
    }
    for (auto& thread : threads) thread.join();
}

#ifdef __linux__
void APS5_VABI ThrowValue() {
    throw 42;
}

void TestThrow() {
    constexpr std::array<unsigned char, 11> call{0x48, 0x83, 0xec, 0x08, 0xff, 0xd7, 0x48, 0x83, 0xc4, 0x08, 0xc3};
    void* const memory = mmap(nullptr, CodeSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(memory != MAP_FAILED);
    std::memcpy(memory, call.data(), call.size());
    Require(mprotect(memory, CodeSize, PROT_READ | PROT_EXEC) == 0);
    const FrameSection section(memory, call.size());
    __register_frame_nid_postfix(section.Fde());
    int caught = 0;
    try {
        reinterpret_cast<void (APS5_VABI*)(void (APS5_VABI*)())>(memory)(ThrowValue);
    } catch (int value) {
        caught = value;
    }
    Require(caught == 42);
    __deregister_frame_nid_postfix(section.Fde());
    Require(munmap(memory, CodeSize) == 0);
}
#endif

}

int main() {
    TestLookup();
    TestRecordBounds();
    TestIndirect();
    TestStep();
    TestThreads();
#ifdef __linux__
    TestThrow();
#endif
    std::puts("registered frame tests passed");
    return 0;
}
