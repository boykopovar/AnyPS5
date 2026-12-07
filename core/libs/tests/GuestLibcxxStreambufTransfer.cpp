#include "GuardedBuffer.hpp"
#include "prx/libc/include/LibcxxStreambufTransfer.hpp"
#include <array>
#include <cstdlib>
#include <new>

namespace {

struct Fixture {
    LibcxxStreambuf stream{};
    std::array<char, 2> refillInput{static_cast<char>(0xff), 'r'};
    std::array<char, 2> refillOutput{};
    std::array<int, 2> overflowValues{};
    std::size_t underflowCalls{};
    std::size_t uflowCalls{};
    std::size_t overflowCalls{};
};

void Require(bool condition) {
    if (!condition)
        std::abort();
}

int APS5_VABI Underflow(void* self) {
    auto* const stream = static_cast<LibcxxStreambuf*>(self);
    auto& fixture = *reinterpret_cast<Fixture*>(stream);
    if (++fixture.underflowCalls != 1)
        return -1;
    stream->getStart = stream->getCurrent = fixture.refillInput.data();
    stream->getEnd = stream->getStart + fixture.refillInput.size();
    return 'x';
}

int APS5_VABI Uflow(LibcxxStreambuf* stream) {
    auto& fixture = *reinterpret_cast<Fixture*>(stream);
    if (++fixture.uflowCalls != 1)
        return -1;
    stream->getStart = fixture.refillInput.data();
    stream->getCurrent = stream->getStart + 1;
    stream->getEnd = stream->getStart + fixture.refillInput.size();
    return static_cast<unsigned char>(fixture.refillInput.front());
}

int APS5_VABI Overflow(void* self, int value) {
    auto* const stream = static_cast<LibcxxStreambuf*>(self);
    auto& fixture = *reinterpret_cast<Fixture*>(stream);
    Require(fixture.overflowCalls < fixture.overflowValues.size());
    fixture.overflowValues[fixture.overflowCalls++] = value;
    if (fixture.overflowCalls != 1)
        return -1;
    stream->putStart = stream->putCurrent = fixture.refillOutput.data();
    stream->putEnd = stream->putStart + fixture.refillOutput.size();
    return value;
}

const LibcxxStreambufVtable Methods = [] {
    LibcxxStreambufVtable methods{};
    methods.underflow = Underflow;
    methods.uflow = Uflow;
    methods.overflow = Overflow;
    return methods;
}();

void TestUflow() {
    Fixture fixture{};
    fixture.stream.vtable = &Methods;
    auto& stream = fixture.stream;
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE5uflowEv_nid_postfix(&stream) == 0xff);
    Require(stream.getCurrent == fixture.refillInput.data() + 1);
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE5uflowEv_nid_postfix(&stream) == -1);
    Require(stream.getCurrent == fixture.refillInput.data() + 1);
    Require(fixture.underflowCalls == 2);
}

void TestRead() {
    Fixture fixture{};
    fixture.stream.vtable = &Methods;
    std::array<char, 2> initial{'q', static_cast<char>(0x80)};
    auto& stream = fixture.stream;
    stream.getStart = stream.getCurrent = initial.data();
    stream.getEnd = stream.getStart + initial.size();
    std::array<char, 6> out{'.', '.', '.', '.', '.', '.'};
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsgetnEPcl_nid_postfix(&stream, out.data(), 1) == 1);
    Require(out[0] == 'q' && out[1] == '.' && fixture.uflowCalls == 0);
    Require(stream.getCurrent == initial.data() + 1);
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsgetnEPcl_nid_postfix(&stream, out.data() + 1, out.size() - 1) == 3);
    Require(out == std::array<char, 6>{'q', static_cast<char>(0x80), static_cast<char>(0xff), 'r', '.', '.'});
    Require(fixture.uflowCalls == 2 && fixture.underflowCalls == 0);
    Require(stream.getCurrent == fixture.refillInput.data() + fixture.refillInput.size());
}

void TestWrite() {
    Fixture fixture{};
    fixture.stream.vtable = &Methods;
    std::array<char, 1> initial{};
    auto& stream = fixture.stream;
    stream.putStart = stream.putCurrent = initial.data();
    stream.putEnd = stream.putStart + initial.size();
    const std::array<char, 6> input{'w', static_cast<char>(0xff), 'a', 'b', static_cast<char>(0xfe), 'z'};
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsputnEPKcl_nid_postfix(&stream, input.data(), input.size()) == 4);
    Require(initial[0] == 'w');
    Require(fixture.refillOutput == std::array<char, 2>{'a', 'b'});
    Require(fixture.overflowCalls == 2 && fixture.overflowValues == std::array<int, 2>{0xff, 0xfe});
    Require(stream.putCurrent == fixture.refillOutput.data() + fixture.refillOutput.size());
}

void TestOverlappingBuffers() {
    Fixture fixture{};
    fixture.stream.vtable = &Methods;
    auto& stream = fixture.stream;
    std::array<char, 4> bytes{'a', 'b', 'c', 'd'};
    stream.getStart = stream.getCurrent = bytes.data();
    stream.getEnd = bytes.data() + bytes.size();
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsgetnEPcl_nid_postfix(&stream, bytes.data() + 1, 2) == 2);
    Require(bytes == std::array<char, 4>{'a', 'a', 'b', 'd'});
    Require(stream.getCurrent == bytes.data() + 2);

    bytes = {'a', 'b', 'c', 'd'};
    stream.putStart = stream.putCurrent = bytes.data() + 1;
    stream.putEnd = bytes.data() + bytes.size();
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsputnEPKcl_nid_postfix(&stream, bytes.data(), 2) == 2);
    Require(bytes == std::array<char, 4>{'a', 'a', 'b', 'd'});
    Require(stream.putCurrent == bytes.data() + 3);
}

int APS5_VABI UnderflowWithoutBuffer(void*) {
    return 0xfe;
}

void TestUflowWithoutReadableBuffer() {
    auto methods = Methods;
    methods.underflow = UnderflowWithoutBuffer;
    LibcxxStreambuf stream{};
    stream.vtable = &methods;
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE5uflowEv_nid_postfix(&stream) == 0xfe);
    Require(stream.getCurrent == nullptr);

    char sentinel = 'z';
    stream.getStart = stream.getCurrent = stream.getEnd = &sentinel;
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE5uflowEv_nid_postfix(&stream) == 0xfe);
    Require(stream.getCurrent == &sentinel);

    GuardedBuffer buffer;
    auto* const unreadable = buffer.At<char>(1) + 1;
    stream.getCurrent = unreadable;
    stream.getEnd = unreadable + 1;
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE5uflowEv_nid_postfix(&stream) == 0xfe);
    Require(stream.getCurrent == unreadable);
}

void TestPartialTransferAtGuardPage() {
    GuardedBuffer buffer;
    auto* const byte = buffer.At<char>(1);
    Fixture fixture{};
    auto& stream = fixture.stream;
    stream.vtable = &Methods;
    char input = 'r';
    char output = '.';
    stream.getStart = stream.getCurrent = &input;
    stream.getEnd = &input + 1;
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsgetnEPcl_nid_postfix(&stream, byte, 2) == 1);
    Require(*byte == input && stream.getCurrent == stream.getEnd && fixture.uflowCalls == 0);

    stream.putStart = stream.putCurrent = &output;
    stream.putEnd = &output + 1;
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsputnEPKcl_nid_postfix(&stream, byte, 2) == 1);
    Require(output == input && stream.putCurrent == stream.putEnd && fixture.overflowCalls == 0);
}

void TestBufferedCopyRequiresWritableCursor() {
    GuardedBuffer buffer;
    auto* const stream = new (buffer.At<LibcxxStreambuf>(1)) LibcxxStreambuf{};
    char input = 'r';
    char output = '.';
    char destination = '.';
    auto methods = Methods;
    methods.underflow = UnderflowWithoutBuffer;
    stream->vtable = &methods;
    stream->getStart = stream->getCurrent = &input;
    stream->getEnd = &input + 1;
    stream->putStart = stream->putCurrent = &output;
    stream->putEnd = &output + 1;
    buffer.ReadOnly();
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE5uflowEv_nid_postfix(stream) == -1);
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsgetnEPcl_nid_postfix(stream, &destination, 1) == 0);
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsputnEPKcl_nid_postfix(stream, &input, 1) == 0);
    Require(destination == '.' && output == '.');
    Require(stream->getCurrent == &input && stream->putCurrent == &output);
}

void TestPartialTransferWithMissingVirtual() {
    const LibcxxStreambufVtable methods{};
    LibcxxStreambuf stream{};
    stream.vtable = &methods;
    char readBuffer[] = "r";
    char destination[] = "..";
    stream.getCurrent = readBuffer;
    stream.getEnd = readBuffer + 1;
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsgetnEPcl_nid_postfix(&stream, destination, 2) == 1);
    Require(destination[0] == 'r' && destination[1] == '.' && stream.getCurrent == stream.getEnd);

    char writeBuffer[] = ".";
    stream.putCurrent = writeBuffer;
    stream.putEnd = writeBuffer + 1;
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsputnEPKcl_nid_postfix(&stream, "wx", 2) == 1);
    Require(writeBuffer[0] == 'w' && stream.putCurrent == stream.putEnd);
}

struct ProtectedOutput {
    LibcxxStreambuf stream{};
    GuardedBuffer buffer;
    bool called = false;
};

int APS5_VABI ProtectOutput(LibcxxStreambuf* stream) {
    auto& fixture = *reinterpret_cast<ProtectedOutput*>(stream);
    fixture.called = true;
    fixture.buffer.ReadOnly();
    return 'r';
}

void TestOutputProtectedByUflow() {
    LibcxxStreambufVtable methods{};
    methods.uflow = ProtectOutput;
    ProtectedOutput fixture;
    fixture.stream.vtable = &methods;
    auto* const destination = fixture.buffer.At<char>(1);
    *destination = '.';
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsgetnEPcl_nid_postfix(&fixture.stream, destination, 1) == 0);
    Require(fixture.called && *destination == '.');
}

}

int main() {
    TestUflow();
    TestRead();
    TestWrite();
    TestOverlappingBuffers();
    TestUflowWithoutReadableBuffer();
    TestPartialTransferAtGuardPage();
    TestBufferedCopyRequiresWritableCursor();
    TestPartialTransferWithMissingVirtual();
    TestOutputProtectedByUflow();
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsgetnEPcl_nid_postfix(nullptr, nullptr, 0) == 0);
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsgetnEPcl_nid_postfix(nullptr, nullptr, -1) == 0);
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsputnEPKcl_nid_postfix(nullptr, nullptr, 0) == 0);
    Require(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsputnEPKcl_nid_postfix(nullptr, nullptr, -1) == 0);
}
