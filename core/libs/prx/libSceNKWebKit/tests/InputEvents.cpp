#include "prx/libSceNKWebKit/include/InputEventExports.hpp"
#include "prx/libSceNKWebKit/src/InputEvents.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string_view>

namespace {

constexpr std::byte kUntouched{0xa5};
constexpr std::uint32_t kModifiers = 0x80000005;

using Memory = std::array<std::byte, 96>;
using MakeKeyboardEventBeforeSdk700 = void* (APS5_VABI *)(void*, int, std::uint32_t, const char*, std::uint32_t, const char*, int, int, std::uint32_t, std::uint32_t);
using MakeKeyboardEvent = void* (APS5_VABI *)(void*, int, std::uint32_t, const char*, std::uint32_t, const char*, int, const char*, const char*, int, std::uint32_t, std::uint32_t);
using MakeMouseEvent = void* (APS5_VABI *)(void*, int, int, NKWebKit::PointValue, std::uint32_t);
using MakeWheelEvent = void* (APS5_VABI *)(void*, int, NKWebKit::PointValue, NKWebKit::SizeValue, NKWebKit::SizeValue, std::uint32_t);

std::uint32_t programVersion;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Input event check failed at line %u for version %08x\n", static_cast<unsigned>(location.line()), programVersion);
    std::abort();
}

class Checker {
public:
    explicit Checker(const Memory& memory) : memory(memory) {}

    template <typename TValue>
    Checker& Holds(std::size_t offset, TValue expected, std::source_location location = std::source_location::current()) {
        TValue value;
        std::memcpy(&value, memory.data() + offset, sizeof(value));
        Require(value == expected, location);
        std::fill_n(isWritten.begin() + static_cast<std::ptrdiff_t>(offset), sizeof(value), true);
        return *this;
    }

    void LeavesTheRestAlone(std::source_location location = std::source_location::current()) const {
        for (std::size_t index = 0; index < memory.size(); ++index) Require(isWritten[index] || memory[index] == kUntouched, location);
    }

private:
    const Memory& memory;
    std::array<bool, std::tuple_size_v<Memory>> isWritten{};
};

Memory UntouchedMemory() {
    Memory memory;
    memory.fill(kUntouched);
    return memory;
}

const char* IdentifierIn(const Memory& memory) {
    const char* identifier;
    std::memcpy(&identifier, memory.data() + 24, sizeof(identifier));
    return identifier;
}

void TestKeyboardEvents(bool hasKeyAndCode) {
    static constexpr char kText[] = "text";
    static constexpr char kIdentifier[] = "U+0041";
    static constexpr char kKey[] = "a";
    static constexpr char kCode[] = "KeyA";
    static constexpr const char* kIdentifiers[] = {nullptr, "Convert", "Accept", "Cancel", nullptr, nullptr};
    for (std::uint32_t inputType = 0; inputType < std::size(kIdentifiers); ++inputType) {
        for (const std::uint32_t length : {0u, 1u, 4u, 0x80000000u, 0xffffffffu}) {
            alignas(8) auto memory = UntouchedMemory();
            const int type = static_cast<int>(inputType) - 1;
            const std::uint32_t inputTypeWithUpperBits = 0x7700 | inputType;
            void* const result = hasKeyAndCode
                ? reinterpret_cast<MakeKeyboardEvent>(&WKKeyboardEventMake)(memory.data(), type, inputTypeWithUpperBits, kText, length, kIdentifier, -41, kKey, kCode, -3, 0x1111, kModifiers)
                : reinterpret_cast<MakeKeyboardEventBeforeSdk700>(&WKKeyboardEventMake)(memory.data(), type, inputTypeWithUpperBits, kText, length, kIdentifier, -41, -3, 0x1111, kModifiers);
            Require(result == memory.data());
            const auto* identifier = IdentifierIn(memory);
            Require(kIdentifiers[inputType] ? std::string_view(identifier) == kIdentifiers[inputType] : identifier == kIdentifier);
            Checker checker(memory);
            checker.Holds<std::int32_t>(0, type).Holds<const char*>(8, length ? kText : nullptr).Holds<std::uint32_t>(16, length).Holds<const char*>(24, identifier);
            if (hasKeyAndCode) checker.Holds<const char*>(32, kKey).Holds<const char*>(40, kCode).Holds<std::uint32_t>(48, kModifiers).Holds<std::int32_t>(52, -41).Holds<std::int32_t>(56, -3);
            else checker.Holds<std::uint32_t>(32, kModifiers).Holds<std::int32_t>(36, -41).Holds<std::int32_t>(40, -3);
            checker.LeavesTheRestAlone();
        }
    }
    bool threw = false;
    try {
        WKKeyboardEventMake(nullptr, 0, 0, kText, 1, kIdentifier, 0, 0, 0, 0, 0, 0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

void TestMouseEvents() {
    for (const int button : {-2, 0, 1, 2, 77}) {
        alignas(8) auto memory = UntouchedMemory();
        Require(reinterpret_cast<MakeMouseEvent>(&WKMouseEventMake)(memory.data(), button - 1, button, {1.5, -2.25}, kModifiers) == memory.data());
        Checker(memory).Holds<std::int32_t>(0, button - 1).Holds<std::int32_t>(4, button).Holds(8, 1.5).Holds(16, -2.25).Holds<std::uint32_t>(24, kModifiers).LeavesTheRestAlone();
    }
}

void TestWheelEvents() {
    for (const int type : {-1, 6, 100}) {
        alignas(8) auto memory = UntouchedMemory();
        Require(reinterpret_cast<MakeWheelEvent>(&WKWheelEventMake)(memory.data(), type, {1, 2}, {3, -4}, {0.5, -0.25}, kModifiers) == memory.data());
        Checker(memory).Holds<std::int32_t>(0, type).Holds(8, 1.0).Holds(16, 2.0).Holds(24, 3.0).Holds(32, -4.0).Holds(40, 0.5).Holds(48, -0.25).Holds<std::uint32_t>(56, kModifiers).LeavesTheRestAlone();
    }
}

}  // namespace

int main() {
    struct Program {
        std::uint32_t version;
        bool hasKeyAndCode;
    };
    constexpr Program kPrograms[] = {{0, true}, {0x01000000, false}, {0x03000000, false}, {0x05500000, false}, {0x06000000, false}, {0x06ffffff, false}, {0x07000000, true}, {0x08600000, true}, {0x09000000, true}, {0x13400000, true}, {0, true}, {0x03000000, false}};
    for (const auto& [version, hasKeyAndCode] : kPrograms) {
        programVersion = version;
        ProgramSdkVersion::Set(version);
        TestKeyboardEvents(hasKeyAndCode);
        TestMouseEvents();
        TestWheelEvents();
    }
    return 0;
}
