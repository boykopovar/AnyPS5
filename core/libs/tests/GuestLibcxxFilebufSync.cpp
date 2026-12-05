#include "prx/libc/include/Api.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string_view>

namespace {

constexpr int In = 0x08, Out = 0x10;
using ConversionState = std::array<std::byte, 0x80>;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct Filebuf;

struct FilebufMethods {
    void* reserved[13]{};
    int (APS5_VABI* overflow)(Filebuf*, int){};
};

struct CodecvtMethods {
    void* beforeUnshift[5]{};
    int (APS5_VABI* unshift)(const void*, ConversionState*, char*, char*, char**){};
    int (APS5_VABI* encoding)(const void*){};
    void* alwaysNoconv{};
    int (APS5_VABI* length)(const void*, ConversionState*, const char*, const char*, std::size_t){};
};

struct Codecvt {
    const CodecvtMethods* methods{};
    int width{};
    bool fail{};
    bool stateOnly{};
    int* unshiftCalls{};
};

struct Filebuf {
    const FilebufMethods* methods{};
    void* locale{};
    char* getBegin{};
    char* getCurrent{};
    char* getEnd{};
    char* putBegin{};
    char* putCurrent{};
    char* putEnd{};
    char* external{};
    char* externalCurrent{};
    char* externalEnd{};
    std::byte smallBuffer[8]{};
    std::size_t externalSize{};
    std::byte otherBuffers[0x10]{};
    FileStream* file{};
    const Codecvt* codecvt{};
    ConversionState conversion{};
    ConversionState previousConversion{};
    std::uint32_t openMode{};
    std::uint32_t currentMode{};
    std::uint8_t ownsExternal{}, ownsInternal{}, noConversion{};
};

static_assert(offsetof(FilebufMethods, overflow) == 0x68);
static_assert(offsetof(CodecvtMethods, unshift) == 0x28);
static_assert(offsetof(CodecvtMethods, length) == 0x40);
static_assert(offsetof(Filebuf, file) == 0x78);
static_assert(offsetof(Filebuf, currentMode) == 0x18c);
static_assert(offsetof(Filebuf, noConversion) == 0x192);

int APS5_VABI Overflow(Filebuf* buffer, int character) {
    Require(character == EOF, "sync must request an EOF overflow");
    Require(buffer->conversion.back() == std::byte{}, "pending output must precede unshift");
    const auto bytes = static_cast<std::size_t>(buffer->putCurrent - buffer->putBegin);
    if (fwrite_nid_postfix(buffer->putBegin, 1, bytes, buffer->file) != bytes) return EOF;
    buffer->putCurrent = buffer->putBegin;
    return 0;
}

int APS5_VABI OverflowFailure(Filebuf*, int) {
    return EOF;
}

int APS5_VABI Unshift(const void* self, ConversionState* state, char* first, char* last, char** next) {
    Require(first != last, "unshift must receive the external buffer");
    const auto* const facet = static_cast<const Codecvt*>(self);
    if (facet->fail) {
        *next = first;
        return 2;
    }
    if (facet->stateOnly && state->front() == std::byte{}) {
        *next = first;
        state->front() = std::byte{1};
        return 1;
    }
    auto& steps = state->back();
    switch (steps) {
    case std::byte{0}:
        *first = 'x';
        *next = first + 1;
        steps = std::byte{1};
        return 1;
    case std::byte{1}:
        *first = 'y';
        *next = first + 1;
        steps = std::byte{2};
        return 0;
    default:
        *next = first;
        return 3;
    }
}

int APS5_VABI Encoding(const void* self) {
    return static_cast<const Codecvt*>(self)->width;
}

int APS5_VABI Length(const void*, ConversionState* state, const char* first, const char* last, std::size_t consumed) {
    Require(reinterpret_cast<std::uintptr_t>(state) % alignof(std::uint64_t) == 0, "conversion state must be aligned");
    Require(state->back() == std::byte{0x25}, "length must start with the complete previous conversion state");
    Require(last - first == 6 && consumed == 2, "length must stop at the external conversion cursor");
    state->back() = std::byte{0x42};
    return 3;
}

constexpr auto Sync = _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE4syncEv_nid_postfix;
const FilebufMethods Methods{.overflow = Overflow};
const CodecvtMethods ConversionMethods{.unshift = Unshift, .encoding = Encoding, .length = Length};

void CheckOutput(const char* path) {
    char output[2]{'w', 'z'};
    char external[8]{};
    const Codecvt codecvt{.methods = &ConversionMethods, .stateOnly = true};
    auto* const file = fopen_nid_postfix(path, "w+b");
    Require(file != nullptr, "open output");
    Filebuf buffer{.methods = &Methods, .putBegin = output, .putCurrent = output + 2, .putEnd = output + 2,
                   .external = external, .externalSize = sizeof(external), .file = file, .codecvt = &codecvt,
                   .currentMode = Out};
    const FilebufMethods failingMethods{.overflow = OverflowFailure};
    buffer.methods = &failingMethods;
    Require(Sync(&buffer) == -1 && buffer.conversion.back() == std::byte{}, "stop before unshift if overflow fails");
    buffer.methods = &Methods;
    Require(Sync(&buffer) == 0 && buffer.conversion.back() == std::byte{2}, "write partial and final shift bytes");
    Require(buffer.conversion.front() == std::byte{1}, "keep an unshift step that advanced only the conversion state");
    Require(Sync(&buffer) == 0 && ftello_nid_postfix(file) == 4, "a no-conversion unshift adds no bytes");
    const Codecvt errorCodecvt{&ConversionMethods, 0, true};
    buffer.codecvt = &errorCodecvt;
    Require(Sync(&buffer) == -1 && ftello_nid_postfix(file) == 4, "propagate codecvt error");
    Require(fseeko_nid_postfix(file, 0, SEEK_SET) == 0, "rewind output");
    char actual[4]{};
    Require(fread_nid_postfix(actual, 1, sizeof(actual), file) == sizeof(actual) &&
            std::string_view(actual, sizeof(actual)) == "wzxy", "write overflow before both conversion fragments");
    Require(fclose_nid_postfix(file) == 0, "close output");
}

int APS5_VABI UnshiftShortBuffer(const void* self, ConversionState*, char* first, char* last, char** next) {
    Require(last - first == 8, "use the small external buffer");
    *next = first;
    auto& calls = *static_cast<const Codecvt*>(self)->unshiftCalls;
    return ++calls == 1 ? 1 : 2;
}

void CheckUnshiftProgress(const char* path) {
    char external[8]{};
    const CodecvtMethods methods{.unshift = UnshiftShortBuffer};
    int calls = 0;
    const Codecvt shortBuffer{.methods = &methods, .unshiftCalls = &calls};
    auto* const file = fopen_nid_postfix(path, "w+b");
    Require(file != nullptr, "open output with the short conversion buffer");
    Filebuf buffer{.external = external, .externalSize = sizeof(external), .file = file,
                   .codecvt = &shortBuffer, .currentMode = Out};
    Require(Sync(&buffer) == -1 && calls == 1 && ftello_nid_postfix(file) == 0,
            "stop when the same buffer and conversion state cannot make progress");
    Require(fclose_nid_postfix(file) == 0, "close output with the short conversion buffer");
    Require(std::remove(path) == 0, "remove the short conversion buffer output");
}

struct InputCase {
    int width{};
    int consumed{};
    int expectedPosition{};
    bool noConversion{};
    bool seekFails{};
    bool updateState{};
};

void CheckInput(const char* path, const InputCase& fixture) {
    constexpr char data[] = "abcdefghij";
    char decoded[4]{};
    char external[8]{};
    const Codecvt codecvt{&ConversionMethods, fixture.width};
    auto* const file = fopen_nid_postfix(path, "w+b");
    Require(file != nullptr, "open input");
    Require(fwrite_nid_postfix(data, 1, sizeof(data) - 1, file) == sizeof(data) - 1, "initialize input");
    Require(fseeko_nid_postfix(file, fixture.seekFails ? 1 : 10, SEEK_SET) == 0, "initialize input position");
    Filebuf buffer{.getBegin = decoded, .getCurrent = decoded + fixture.consumed, .getEnd = decoded + 4,
                   .external = external, .externalCurrent = external + 6, .externalEnd = external + 7,
                   .file = file, .codecvt = &codecvt, .currentMode = In,
                   .noConversion = static_cast<std::uint8_t>(fixture.noConversion)};
    buffer.conversion.back() = std::byte{0x19};
    buffer.previousConversion.back() = std::byte{0x25};
    Require(Sync(&buffer) == (fixture.seekFails ? -1 : 0), "result must match the relative seek");
    if (fixture.seekFails) {
        Require(ftello_nid_postfix(file) == fixture.expectedPosition && buffer.currentMode == In &&
                buffer.getCurrent == decoded + fixture.consumed && buffer.externalCurrent == external + 6 &&
                buffer.conversion.back() == std::byte{0x19}, "a failed seek must preserve the input and conversion state");
    } else {
        Require(ftello_nid_postfix(file) == fixture.expectedPosition &&
                fgetc_nid_postfix(file) == data[fixture.expectedPosition],
                "rewind exactly the unread external bytes");
        Require(buffer.currentMode == 0 && buffer.getBegin == nullptr && buffer.getCurrent == nullptr &&
                buffer.getEnd == nullptr && buffer.externalCurrent == external && buffer.externalEnd == external,
                "clear both input windows after a successful seek");
        const auto expectedState = fixture.updateState ? std::byte{0x42} : std::byte{0x19};
        Require(buffer.conversion.back() == expectedState, "commit the conversion state only for variable encoding");
    }
    Require(fclose_nid_postfix(file) == 0, "close input");
}

}

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[2]) == "--progress-guard") {
        CheckUnshiftProgress(argv[1]);
        std::puts("PASS: libc++ filebuf unshift progress check");
        return 0;
    }
    Require(argc == 2, "supply a temporary file path");
    Filebuf closed;
    Require(Sync(&closed) == 0, "a closed buffer needs no synchronization");
    CheckOutput(argv[1]);
    CheckInput(argv[1], {.consumed = 1, .expectedPosition = 7, .noConversion = true});
    CheckInput(argv[1], {.width = 2, .consumed = 2, .expectedPosition = 5});
    CheckInput(argv[1], {.consumed = 2, .expectedPosition = 6, .updateState = true});
    CheckInput(argv[1], {.consumed = 4, .expectedPosition = 9});
    CheckInput(argv[1], {.consumed = 2, .expectedPosition = 1, .seekFails = true});
    Require(std::remove(argv[1]) == 0, "remove the temporary file");
    std::puts("PASS: libc++ filebuf sync output, input and failed seek");
}
