#pragma once

#include "prx/libSceNKWebKit/src/ResourceErrorAbi.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ResourceErrorForms {

struct Field {
    std::size_t offset;
    std::size_t size;
};

struct Form {
    std::uint32_t sdk;
    std::size_t size;
    std::array<Field, 4> platformFields;
};

constexpr std::array<Form, 5> Forms{{
    {0x03000000, 88, {{{64, 4}, {72, 8}, {80, 4}}}},
    {0x04000000, 88, {{{64, 4}, {72, 8}, {80, 4}, {84, 2}}}},
    {0x05500000, 88, {{{64, 4}, {72, 8}, {80, 4}, {84, 2}}}},
    {0x08000000, 80, {{{61, 1}, {64, 8}, {72, 8}}}},
    {0x09000000, 80, {{{61, 1}, {64, 4}, {72, 8}}}},
}};

constexpr std::size_t FailingUrlOffset = 8;
constexpr std::size_t DescriptionOffset = 48;
constexpr std::size_t CodeOffset = 56;
constexpr std::size_t TypeOffset = 60;

class Memory {
public:
    Memory() {
        m_bytes.fill(filler);
    }
    void* Get() {
        return m_bytes.data();
    }
    template<typename Value>
    Value Read(std::size_t offset) const {
        Value value;
        std::memcpy(&value, m_bytes.data() + offset, sizeof(value));
        return value;
    }
    bool IsZero(Field field) const {
        return AllAre(field.offset, field.offset + field.size, std::byte{0});
    }
    bool HasUnsetPlatformFields(const Form& form) const {
        return std::all_of(form.platformFields.begin(), form.platformFields.end(), [&](Field field) { return IsZero(field); })
            && AllAre(form.size, m_bytes.size(), filler);
    }

private:
    static constexpr std::byte filler{0xaa};

    bool AllAre(std::size_t begin, std::size_t end, std::byte value) const {
        return std::all_of(m_bytes.begin() + begin, m_bytes.begin() + end, [=](std::byte byte) { return byte == value; });
    }

    alignas(8) std::array<std::byte, 128> m_bytes;
};

}  // namespace ResourceErrorForms
