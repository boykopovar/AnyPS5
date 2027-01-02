#ifndef CORE_SHADER_RECOMPILER_CONTROLFLOW_INCLUDE_CONTROLFLOW_REQUESTFIELDS_HPP
#define CORE_SHADER_RECOMPILER_CONTROLFLOW_INCLUDE_CONTROLFLOW_REQUESTFIELDS_HPP

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include "ControlFlow/RequestSerializer.hpp"

namespace ShaderRecompiler {

class RequestWriter {
public:
    explicit RequestWriter(std::string& buffer) : m_buffer(buffer) {}

    void WriteU8(std::uint8_t value) { m_buffer.push_back(static_cast<char>(value)); }
    void WriteBool(bool value) { WriteU8(value ? 1u : 0u); }

    void WriteU32(std::uint32_t value) {
        for (std::uint32_t i = 0; i < 4u; i++) {
            WriteU8(static_cast<std::uint8_t>(value >> (i * 8u)));
        }
    }

    void WriteI32(std::int32_t value) { WriteU32(static_cast<std::uint32_t>(value)); }

    void WriteU64(std::uint64_t value) {
        for (std::uint32_t i = 0; i < 8u; i++) {
            WriteU8(static_cast<std::uint8_t>(value >> (i * 8u)));
        }
    }

    void WriteBytes(std::span<const std::byte> bytes) {
        WriteU64(bytes.size());
        for (const std::byte b : bytes) {
            WriteU8(static_cast<std::uint8_t>(b));
        }
    }

    void WriteU32Span(std::span<const std::uint32_t> values) {
        WriteU64(values.size());
        for (const std::uint32_t value : values) {
            WriteU32(value);
        }
    }

    void WriteString(std::string_view text) {
        WriteU64(text.size());
        m_buffer.append(text);
    }

private:
    std::string& m_buffer;
};

class RequestReader {
public:
    explicit RequestReader(std::string_view data) : m_data(data) {}

    std::uint8_t ReadU8() {
        Require(1u);
        return static_cast<std::uint8_t>(m_data[m_offset++]);
    }

    bool ReadBool() { return ReadU8() != 0u; }

    std::uint64_t Remaining() const { return m_data.size() - m_offset; }

    std::uint32_t ReadU32() {
        std::uint32_t value = 0u;
        for (std::uint32_t i = 0; i < 4u; i++) {
            value |= static_cast<std::uint32_t>(ReadU8()) << (i * 8u);
        }
        return value;
    }

    std::int32_t ReadI32() { return static_cast<std::int32_t>(ReadU32()); }

    std::uint64_t ReadU64() {
        std::uint64_t value = 0u;
        for (std::uint32_t i = 0; i < 8u; i++) {
            value |= static_cast<std::uint64_t>(ReadU8()) << (i * 8u);
        }
        return value;
    }

    std::vector<std::byte> ReadBytes() {
        const auto count = ReadU64();
        Require(count);
        std::vector<std::byte> result(count);
        for (std::uint64_t i = 0; i < count; i++) {
            result[i] = static_cast<std::byte>(ReadU8());
        }
        return result;
    }

    std::vector<std::uint32_t> ReadU32Vector() {
        const auto count = ReadU64();
        Require(count, 4u);
        std::vector<std::uint32_t> result;
        result.reserve(count);
        for (std::uint64_t i = 0; i < count; i++) {
            result.push_back(ReadU32());
        }
        return result;
    }

    std::string ReadString() {
        const auto count = ReadU64();
        Require(count);
        std::string result(m_data.substr(m_offset, count));
        m_offset += count;
        return result;
    }

    void Require(std::uint64_t count, std::uint64_t elementSize = 1u) const {
        if (count > (m_data.size() - m_offset) / elementSize) {
            throw std::runtime_error("RequestSerializer: truncated data");
        }
    }

private:
    std::string_view m_data;
    std::uint64_t m_offset = 0u;
};

struct RequestField {
    bool (*present)(const RecompileRequest& request);
    void (*write)(RequestWriter& writer, const RecompileRequest& request);
    void (*read)(RequestReader& reader, DeserializedRequest& result);
};

struct RequestFieldEntry {
    std::uint32_t id;
    const RequestField* field;
};

[[nodiscard]] std::span<const RequestFieldEntry> RequestFields();

}

#endif
