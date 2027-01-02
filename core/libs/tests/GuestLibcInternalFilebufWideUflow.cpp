#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "tests/TemporaryFile.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace {

constexpr auto Uflow = &_ZNSt13basic_filebufIwSt11char_traitsIwEE5uflowEv_nid_postfix;
static_assert(std::is_same_v<decltype(Uflow), int (APS5_VABI* const)(void*)>);

struct WideFilebuf {
    const void* vtable;
    std::uint16_t* getFirst;
    std::uint16_t* putFirst;
    std::uint16_t** getFirstSlot;
    std::uint16_t** putFirstSlot;
    std::uint16_t* getNext;
    std::uint16_t* putNext;
    std::uint16_t** getNextSlot;
    std::uint16_t** putNextSlot;
    std::uint16_t* getEnd;
    std::uint16_t* putEnd;
    std::uint16_t** getEndSlot;
    std::uint16_t** putEndSlot;
    const void* locale;
    std::uint16_t* savedGetFirst;
    std::uint16_t* savedGetEnd;
    const void* codecvt;
    std::uint16_t putback;
    unsigned char wroteSome;
    std::uint64_t state[2];
    unsigned char closeFile;
    FileStream* file;
};

static_assert(offsetof(WideFilebuf, getFirstSlot) == 0x18);
static_assert(offsetof(WideFilebuf, getNextSlot) == 0x38);
static_assert(offsetof(WideFilebuf, getEndSlot) == 0x58);
static_assert(offsetof(WideFilebuf, savedGetFirst) == 0x70);
static_assert(offsetof(WideFilebuf, codecvt) == 0x80);
static_assert(offsetof(WideFilebuf, putback) == 0x88);
static_assert(offsetof(WideFilebuf, state) == 0x90);
static_assert(offsetof(WideFilebuf, file) == 0xa8);

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "filebuf wide uflow: %s\n", message);
    std::abort();
}

template <typename TException, typename TCall>
void RequireThrow(TCall call, const char* text, const char* message) {
    try {
        call();
    } catch (const TException& error) {
        Require(std::string(error.what()).find(text) != std::string::npos, message);
        return;
    }
    Require(false, message);
}

struct Step {
    int result;
    std::ptrdiff_t consumed;
    std::ptrdiff_t produced;
    std::uint16_t element;
};

std::vector<Step> steps;
std::vector<std::string> inputs;
const void* expectedFacet = nullptr;
std::uint64_t* expectedState = nullptr;

int APS5_VABI InProbe(GuestLocale::Facet* self, std::uint64_t* state, const char* first, const char* last, const char** next,
    std::uint16_t* outputFirst, std::uint16_t* outputLast, std::uint16_t** outputNext) {
    Require(self == expectedFacet && state == expectedState, "do_in received the facet and the conversion state");
    Require(outputLast - outputFirst == 1, "do_in received room for one element");
    Require(inputs.size() < steps.size(), "do_in was called only as often as scripted");
    const Step& step = steps[inputs.size()];
    inputs.emplace_back(first, last);
    ++state[0];
    *next = reinterpret_cast<const char*>(reinterpret_cast<std::uintptr_t>(first) + static_cast<std::uintptr_t>(step.consumed));
    if (step.produced != 0) *outputFirst = step.element;
    *outputNext = outputFirst + step.produced;
    return step.result;
}

struct Object {
    WideFilebuf buffer{};
    std::array<std::uintptr_t, 11> vtable{};
    const void* facet = vtable.data();

    explicit Object(FileStream* file, bool converts) {
        buffer.getFirstSlot = &buffer.getFirst;
        buffer.getNextSlot = &buffer.getNext;
        buffer.getEndSlot = &buffer.getEnd;
        buffer.file = file;
        vtable[7] = reinterpret_cast<std::uintptr_t>(&InProbe);
        if (converts) buffer.codecvt = &facet;
    }
    Object(const Object&) = delete;
    Object& operator=(const Object&) = delete;

    int Convert(std::vector<Step> script) {
        steps = std::move(script);
        inputs.clear();
        expectedFacet = &facet;
        expectedState = buffer.state;
        return Uflow(&buffer);
    }
};

void Fill(FileStream& stream, const std::string& bytes) {
    Require(fwrite_nid_postfix(bytes.data(), 1, bytes.size(), &stream) == bytes.size(), "file filled");
    rewind_nid_postfix(&stream);
}

void CheckBufferedElements() {
    std::array<std::uint16_t, 2> elements{0xffff, 0x20ac};
    Object object(nullptr, false);
    object.buffer.getFirst = object.buffer.getNext = elements.data();
    object.buffer.getEnd = elements.data() + elements.size();
    Require(Uflow(&object.buffer) == 0xffff, "a buffered 0xffff is not end of file");
    Require(object.buffer.getNext == elements.data() + 1, "the get pointer advances by one element");
    Require(Uflow(&object.buffer) == 0x20ac, "the second buffered element is returned");
    Require(Uflow(&object.buffer) == -1, "an exhausted buffer without a file is end of file");
    Require(object.buffer.getNext == object.buffer.getEnd, "end of file leaves the get pointer");
}

void CheckReadsWithoutCodecvt() {
    FileStream stream(TemporaryFile::Open());
    Fill(stream, "A\xe2\x82\xac");
    Object object(&stream, false);
    Require(Uflow(&object.buffer) == 'A', "a one-byte character is read from the file");
    Require(Uflow(&object.buffer) == 0x20ac, "a multibyte character is read from the file");
    Require(Uflow(&object.buffer) == -1, "the end of the file is reported");
}

void CheckLeavesPutbackArea() {
    FileStream stream(TemporaryFile::Open());
    Fill(stream, "B");
    std::array<std::uint16_t, 3> elements{1, 2, 3};
    Object object(&stream, false);
    object.buffer.putback = 'p';
    object.buffer.getFirst = object.buffer.getNext = &object.buffer.putback;
    object.buffer.getEnd = &object.buffer.putback + 1;
    object.buffer.savedGetFirst = elements.data();
    object.buffer.savedGetEnd = elements.data() + elements.size();
    Require(Uflow(&object.buffer) == 'p', "the put back element comes first");
    Require(object.buffer.getFirst == &object.buffer.putback, "reading the put back element keeps its area");
    Require(Uflow(&object.buffer) == 'B', "the file is read after the put back element");
    Require(object.buffer.getFirst == elements.data() && object.buffer.getNext == elements.data() &&
        object.buffer.getEnd == elements.data() + elements.size(), "the saved get area is restored");
}

void CheckConversion() {
    FileStream stream(TemporaryFile::Open());
    Fill(stream, "abcdefg");
    Object object(&stream, true);
    Require(object.Convert({{1, 0, 0, 0}, {0, 2, 1, 0x1234}}) == 0x1234, "two bytes make one element");
    Require(inputs == std::vector<std::string>({"a", "ab"}), "unused bytes are offered again");
    Require(object.buffer.state[0] == 2, "the object's conversion state is updated");
    Require(object.Convert({{1, 1, 0, 0}, {0, 1, 1, 0xffff}}) == 0xffff, "a converted 0xffff is not end of file");
    Require(inputs == std::vector<std::string>({"c", "d"}), "used bytes are dropped");
    Require(object.Convert({{1, 0, 0, 0}, {1, 0, 0, 0}, {0, 1, 1, 'e'}}) == 'e', "an element that leaves bytes over is returned");
    Require(fgetc_nid_postfix(&stream) == 'f' && fgetc_nid_postfix(&stream) == 'g', "left over bytes go back in order");
}

void CheckConversionFailures() {
    FileStream stream(TemporaryFile::Open());
    Fill(stream, "abcd");
    Object object(&stream, true);
    Require(object.Convert({{2, 0, 0, 0}}) == -1, "a conversion error is end of file");
    RequireThrow<std::invalid_argument>([&] { object.Convert({{0, 2, 1, 'b'}}); }, "outside the buffer", "input end past the buffer is rejected");
    RequireThrow<std::invalid_argument>([&] { object.Convert({{1, -1, 0, 0}}); }, "outside the buffer", "input end before the buffer is rejected");
    RequireThrow<std::runtime_error>([&] { object.Convert({{3, 0, 0, 0}}); }, "uflow", "noconv is not implemented for wide elements");
    Fill(stream, "x");
    fseek_nid_postfix(&stream, -1, SEEK_END);
    Require(object.Convert({{1, 0, 0, 0}}) == -1 && inputs.size() == 1, "end of file inside a character is end of file");
}

void CheckFaults() {
    FileStream stream(TemporaryFile::Open());
    Fill(stream, "abc");
    RequireThrow<std::runtime_error>([] { Uflow(nullptr); }, "faults on", "a null object faults");
    Object noSlot(&stream, false);
    noSlot.buffer.getNextSlot = nullptr;
    RequireThrow<std::runtime_error>([&] { Uflow(&noSlot.buffer); }, "faults on", "a null get-next slot faults");
    Object noFirst(&stream, false);
    noFirst.buffer.getFirstSlot = nullptr;
    RequireThrow<std::runtime_error>([&] { Uflow(&noFirst.buffer); }, "faults on", "a null get-first slot faults");
    Object noMethod(&stream, true);
    noMethod.vtable[7] = 0;
    RequireThrow<std::runtime_error>([&] { Uflow(&noMethod.buffer); }, "faults on", "a null do_in faults");
}

}

int main() {
    CheckBufferedElements();
    CheckReadsWithoutCodecvt();
    CheckLeavesPutbackArea();
    CheckConversion();
    CheckConversionFailures();
    CheckFaults();
    std::puts("filebuf wide uflow: all checks passed");
    return 0;
}
