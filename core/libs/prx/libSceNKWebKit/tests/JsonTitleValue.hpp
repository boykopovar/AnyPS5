#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonTypes.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

namespace JsonTitle {

using NKWebKit::JsonAbi::Value;
using NKWebKit::WtfAbi::StringBuilder;
using NKWebKit::WtfAbi::StringImpl;

struct Program {
    std::uint32_t version;
    bool is610;

    std::size_t AsArraySlot() const { return is610 ? 3 : 4; }
    std::size_t WriteJSONSlot() const { return is610 ? 4 : 5; }
    std::size_t MemoryCostSlot() const { return is610 ? 5 : 6; }
};

inline constexpr std::size_t DeleteSlot = 1;
inline constexpr std::size_t AsObjectSlot = 2;
inline constexpr Program Programs[] = {
    {ProgramSdk::Sdk300, true}, {0x04500000, true}, {0x05FFFFFF, true}, {0, false}, {0x06000000, false}, {ProgramSdk::Sdk800, false}, {ProgramSdk::Sdk900, false},
};

template<typename TFunction>
TFunction Slot(const Value* value, std::size_t index) {
    const unsigned char* table;
    std::memcpy(&table, value, sizeof(table));
    TFunction function;
    std::memcpy(&function, table + index * sizeof(function), sizeof(function));
    return function;
}

class GuestBuilder {
public:
    explicit GuestBuilder(const Program& program) : is610(program.is610) {
        std::memset(bytes, 0, Size());
        std::memset(bytes + Size(), Guard, sizeof(bytes) - Size());
        bytes[is610 ? 25 : 20] = 1;
        if (is610) bytes[32] = 1;
    }

    ~GuestBuilder() {
        NKWebKit::WtfAbi::Release(Get<StringImpl*>(8));
        NKWebKit::WtfAbi::Release(Get<StringImpl*>(0));
    }

    GuestBuilder(const GuestBuilder&) = delete;
    GuestBuilder& operator=(const GuestBuilder&) = delete;

    StringBuilder& Builder() { return reinterpret_cast<StringBuilder&>(bytes); }

    std::string Text() const {
        for (std::size_t i = Size(); i < sizeof(bytes); ++i) {
            if (bytes[i] != Guard) return "bytes behind the builder changed";
        }
        const auto* text = Get<StringImpl*>(0) ? Get<StringImpl*>(0) : Get<StringImpl*>(8);
        return text ? std::string(static_cast<const char*>(text->data), Get<unsigned>(is610 ? 28 : 16)) : std::string();
    }

private:
    static constexpr unsigned char Guard = 0xA5;

    std::size_t Size() const { return is610 ? 40 : 24; }

    template<typename T>
    T Get(std::size_t offset) const {
        T value;
        std::memcpy(&value, bytes + offset, sizeof(value));
        return value;
    }

    alignas(8) unsigned char bytes[80];
    bool is610;
};

class TitleValue {
public:
    explicit TitleValue(const Program& program) {
        table.fill(reinterpret_cast<void*>(&Unexpected));
        table[DeleteSlot] = reinterpret_cast<void*>(&Delete);
        table[program.WriteJSONSlot()] = program.is610 ? reinterpret_cast<void*>(&Write<610>) : reinterpret_cast<void*>(&Write<613>);
        table[program.MemoryCostSlot()] = reinterpret_cast<void*>(&MemoryCost);
        value.vptr = table.data();
    }

    std::array<void*, 7> table;
    Value value{nullptr, 1, NKWebKit::JsonAbi::ValueType::Null, {}};

    static inline unsigned deleted = 0;
    static inline const StringBuilder* lastBuilder = nullptr;

private:
    static void APS5_VABI Unexpected() {
        std::fprintf(stderr, "a virtual function of another WebKit version was called\n");
        std::abort();
    }

    static void APS5_VABI Delete(Value*) { ++deleted; }
    static std::size_t APS5_VABI MemoryCost(const Value*) { return 1000; }

    template<unsigned Version>
    static void APS5_VABI Write(const Value*, StringBuilder& output) {
        lastBuilder = &output;
        auto* builder = reinterpret_cast<unsigned char*>(&output);
        if (!builder[Version == 610 ? 25 : 20]) throw std::runtime_error("the builder of the title's value is not 8 bit");
        if (Version == 610 && !builder[32]) throw std::runtime_error("the builder of the title's value does not crash on overflow");
        StringImpl* buffer;
        std::memcpy(&buffer, builder + 8, sizeof(buffer));
        unsigned length;
        std::memcpy(&length, builder + (Version == 610 ? 28 : 16), sizeof(length));
        if (!buffer || length + 5 > buffer->length) throw std::runtime_error("no room for the text of the title's value");
        unsigned char* characters;
        if (Version == 610) std::memcpy(&characters, builder + 16, sizeof(characters));
        else characters = static_cast<unsigned char*>(const_cast<void*>(buffer->data));
        std::memcpy(characters + length, "title", 5);
        length += 5;
        std::memcpy(builder + (Version == 610 ? 28 : 16), &length, sizeof(length));
    }
};

}  // namespace JsonTitle
