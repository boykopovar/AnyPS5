#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <new>
#include <stdexcept>
#include <string_view>
#include <utility>
#ifdef __GLIBC__
#include "prx/libc/include/FileStream.hpp"
#include <algorithm>
#include <cstring>
#endif

namespace {

constexpr int In = 0x08, Out = 0x10;
using ConversionState = std::array<std::byte, 0x80>;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct Filebuf;

struct FilebufMethods {
    void* beforeSync[6]{};
    int (APS5_VABI* sync)(void*){};
    void* beforeOverflow[6]{};
    int (APS5_VABI* overflow)(void*, int){};
};

struct CodecvtMethods {
    GuestLocale::LibcxxFacetVtable facet{};
    int (APS5_VABI* out)(const void*, ConversionState*, const char*, const char*, const char**,
                        char*, char*, char**){};
    int (APS5_VABI* in)(const void*, ConversionState*, const char*, const char*, const char**,
                       char*, char*, char**){};
    int (APS5_VABI* unshift)(const void*, ConversionState*, char*, char*, char**){};
    int (APS5_VABI* encoding)(const void*){};
    bool (APS5_VABI* alwaysNoconv)(const void*){};
    int (APS5_VABI* length)(const void*, ConversionState*, const char*, const char*, std::size_t){};
};

enum class OutputConversion { Partial, Noconv, Prefix, NoProgress, PartialError };

struct Codecvt {
    const CodecvtMethods* methods{};
    int width{};
    bool fail{};
    bool stateOnly{};
    int* unshiftCalls{};
    OutputConversion output = OutputConversion::Partial;
    int* outCalls{};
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
    char* internal{};
    std::size_t internalSize{};
    FileStream* file{};
    const Codecvt* codecvt{};
    ConversionState conversion{};
    ConversionState previousConversion{};
    std::uint32_t openMode{};
    std::uint32_t currentMode{};
    std::uint8_t ownsExternal{}, ownsInternal{}, noConversion{};
};

static_assert(offsetof(FilebufMethods, sync) == 0x30);
static_assert(offsetof(FilebufMethods, overflow) == 0x68);
static_assert(offsetof(CodecvtMethods, out) == 0x18);
static_assert(offsetof(CodecvtMethods, unshift) == 0x28);
static_assert(offsetof(CodecvtMethods, length) == 0x40);
static_assert(offsetof(Filebuf, file) == 0x78);
static_assert(offsetof(Filebuf, currentMode) == 0x18c);
static_assert(offsetof(Filebuf, noConversion) == 0x192);

int APS5_VABI Overflow(void* self, int character) {
    auto* const buffer = static_cast<Filebuf*>(self);
    Require(character == EOF, "sync must request an EOF overflow");
    Require(buffer->conversion.back() == std::byte{}, "pending output must precede unshift");
    const auto bytes = static_cast<std::size_t>(buffer->putCurrent - buffer->putBegin);
    if (fwrite_nid_postfix(buffer->putBegin, 1, bytes, buffer->file) != bytes) return EOF;
    buffer->putCurrent = buffer->putBegin;
    return 0;
}

int APS5_VABI OverflowFailure(void*, int) {
    return EOF;
}

int APS5_VABI ConvertOut(const void* self, ConversionState* state, const char* first, const char* last,
                         const char** next, char* target, char* limit, char** targetNext) {
    const auto* const facet = static_cast<const Codecvt*>(self);
    const auto mode = facet->output;
    if (facet->outCalls != nullptr) ++*facet->outCalls;
    *targetNext = target;
    if (mode == OutputConversion::Noconv) {
        *next = first;
        return 3;
    }
    if (mode == OutputConversion::NoProgress) {
        *next = first;
        return 1;
    }
    Require(first != last, "output conversion must receive pending bytes");
    if (state->front() == std::byte{}) {
        Require(target != limit, "output conversion must receive an external buffer");
        const bool prefix = mode == OutputConversion::Prefix;
        *target = prefix ? '^' : static_cast<char>(*first - 'a' + 'A');
        *next = prefix ? first : first + 1;
        *targetNext = target + 1;
        state->front() = std::byte{1};
        return 1;
    }
    if (mode == OutputConversion::PartialError) {
        *next = first + 1;
        return 2;
    }
    Require(limit - target >= last - first, "output conversion buffer must fit the remainder");
    for (; first != last; ++first) *target++ = static_cast<char>(*first - 'a' + 'A');
    *next = last;
    *targetNext = target;
    return 0;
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
constexpr auto WriteOverflow = _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE8overflowEi_nid_postfix;
constexpr auto Setbuf = _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE6setbufEPcl_nid_postfix;
const FilebufMethods Methods{.overflow = Overflow};
const CodecvtMethods ConversionMethods{.out = ConvertOut, .unshift = Unshift, .encoding = Encoding, .length = Length};

int APS5_VABI ActualOverflow(void* buffer, int character) {
    return WriteOverflow(buffer, character);
}

void RequireBytes(FileStream* file, std::string_view expected) {
    Require(fseeko_nid_postfix(file, 0, SEEK_SET) == 0, "rewind filebuf output");
    char bytes[8]{};
    const auto count = fread_nid_postfix(bytes, 1, sizeof(bytes), file);
    Require(std::string_view(bytes, count) == expected, "write the expected filebuf output");
    Require(fclose_nid_postfix(file) == 0, "close filebuf output");
}

int ReadUnderflow(Filebuf* buffer) {
    return _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE9underflowEv_nid_postfix(buffer);
}

FileStream* MakeInput(const char* path, std::string_view data) {
    auto* const file = fopen_nid_postfix(path, "w+b");
    Require(file != nullptr, "open the input fixture");
    Require(fwrite_nid_postfix(data.data(), 1, data.size(), file) == data.size() &&
            fseeko_nid_postfix(file, 0, SEEK_SET) == 0, "prepare the input fixture");
    return file;
}

constexpr auto Seekoff = _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE7seekoffExNS_8ios_base7seekdirEj_nid_postfix;
constexpr auto Seekpos = _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE7seekposENS_4fposI11__mbstate_tEEj_nid_postfix;
constexpr auto PutBack = _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE9pbackfailEi_nid_postfix;

void CheckPutback(const char* path) {
    char data[]{'a', 'b', 'c'};
    Filebuf buffer{.getBegin = data, .getCurrent = data + 2, .getEnd = data + 3};
    Require(PutBack(&buffer, EOF) == EOF && buffer.getCurrent == data + 2,
            "a closed stream has no putback position");

    auto* const file = MakeInput(path, "abc");
    buffer.file = file;
    buffer.openMode = In;
    Require(PutBack(&buffer, 'x') == EOF && buffer.getCurrent == data + 2 && data[1] == 'b',
            "read-only putback rejects a different byte without changing the get area");
    Require(PutBack(&buffer, 'b') == 'b' && buffer.getCurrent == data + 1 && data[1] == 'b',
            "read-only putback accepts the matching byte");
    Require(PutBack(&buffer, EOF) == 0 && buffer.getCurrent == data && data[0] == 'a',
            "unget moves back one byte without writing a character");
    Require(PutBack(&buffer, EOF) == EOF && buffer.getCurrent == data,
            "putback fails at the start of the get area");

    buffer.openMode = In | Out;
    buffer.getCurrent = data + 2;
    Require(PutBack(&buffer, 0x1e2) == 0x1e2 && buffer.getCurrent == data + 1 &&
            static_cast<unsigned char>(data[1]) == 0xe2 && buffer.getEnd == data + 3 && ftello_nid_postfix(file) == 0,
            "update-mode putback replaces one byte and leaves the underlying file position alone");
    Require(fclose_nid_postfix(file) == 0, "close the putback fixture");
}

void CheckPutbackAfterRefill(const char* path) {
    auto* const file = MakeInput(path, "abcdefghij");
    char external[8]{};
    Filebuf input{.external = external, .externalSize = sizeof(external), .file = file,
                  .openMode = In, .noConversion = 1};
    Require(ReadUnderflow(&input) == 'a', "fill the first get area");
    input.getCurrent = input.getEnd;
    Require(ReadUnderflow(&input) == 'i', "refill the get area across the buffer boundary");
    Require(PutBack(&input, EOF) == 0 && ReadUnderflow(&input) == 'h' && ftello_nid_postfix(file) == 10,
            "unget reads the retained byte across the refill boundary without seeking the file");
    Require(fclose_nid_postfix(file) == 0, "close the refill putback fixture");
}

int APS5_VABI SyncSeek(void* self) {
    auto* const buffer = static_cast<Filebuf*>(self);
    buffer->conversion.back() = std::byte{0x51};
    return 0;
}

int APS5_VABI FailSeekSync(void*) {
    return -1;
}

int APS5_VABI SyncSeekFromInput(void* buffer) {
    return Sync(buffer);
}

void CheckFilePositions(const char* path) {
    const CodecvtMethods encoding{.encoding = Encoding};
    const Codecvt fixed{.methods = &encoding, .width = 2};
    const Codecvt variable{.methods = &encoding, .width = 0};
    const FilebufMethods methods{.sync = SyncSeek};
    const FilebufMethods failed{.sync = FailSeekSync};
    auto* const file = MakeInput(path, "abcdefghij");
    Filebuf buffer{.methods = &methods, .file = file, .codecvt = &fixed};
    const auto start = Seekoff(&buffer, 2, 0, In);
    Require(start.offset == 4 && start.conversion.back() == std::byte{0x51} &&
            ftello_nid_postfix(file) == 4, "scale a fixed-width seek and return the synchronized conversion state");
    Require(Seekoff(&buffer, -1, 2, In).offset == 8, "scale a negative offset from the end of the file");

    auto saved = start;
    saved.conversion.front() = std::byte{0x18};
    saved.conversion.back() = std::byte{0x29};
    const auto restored = Seekpos(&buffer, saved, In);
    Require(restored.offset == start.offset && restored.conversion == saved.conversion &&
            buffer.conversion == saved.conversion && fgetc_nid_postfix(file) == 'e',
            "restore the absolute saved offset and all conversion bytes");

    buffer.codecvt = &variable;
    buffer.conversion.back() = std::byte{0x39};
    const auto rejected = Seekoff(&buffer, 1, 1, In);
    Require(rejected.offset == -1 && rejected.conversion == ConversionState{} &&
            ftello_nid_postfix(file) == 5 && buffer.conversion.back() == std::byte{0x39},
            "reject nonzero relative offsets for variable-width streams before sync");
    Require(Seekoff(&buffer, 0, 1, In).offset == 5 && buffer.conversion.back() == std::byte{0x51},
            "allow a zero-offset query for variable-width streams");

    buffer.methods = &failed;
    const auto failedPosition = Seekpos(&buffer, saved, In);
    Require(failedPosition.offset == -1 && failedPosition.conversion == ConversionState{} &&
            ftello_nid_postfix(file) == 5 && buffer.conversion.back() == std::byte{0x51},
            "a failed sync keeps the offset and existing conversion state");
    Require(Seekoff(&buffer, 0, 0, In).offset == -1 && ftello_nid_postfix(file) == 5,
            "seekoff also honors a failed virtual sync");

    buffer.methods = &methods;
    buffer.conversion.back() = std::byte{0x38};
    Require(Seekoff(&buffer, 0, 3, In).offset == -1 && ftello_nid_postfix(file) == 5 &&
            buffer.conversion.back() == std::byte{0x51},
            "an invalid direction fails after the virtual sync");
    Require(fclose_nid_postfix(file) == 0, "close the position fixture");
    buffer.file = nullptr;
    Require(Seekoff(&buffer, 0, 0, In).offset == -1 && Seekpos(&buffer, saved, In).offset == -1,
            "positioning a closed file returns the failed position");
}

void CheckSeekAfterBufferedInput(const char* path) {
    auto* const file = MakeInput(path, "abcdefghij");
    char external[8]{};
    const CodecvtMethods encoding{.encoding = Encoding};
    const Codecvt raw{.methods = &encoding, .width = 1};
    const FilebufMethods methods{.sync = SyncSeekFromInput};
    Filebuf input{.methods = &methods, .external = external, .externalSize = sizeof(external),
                  .file = file, .codecvt = &raw, .noConversion = 1};
    Require(ReadUnderflow(&input) == 'a' && ftello_nid_postfix(file) == 8, "fill the read buffer");
    input.getCurrent += 2;
    const auto relative = Seekoff(&input, 1, 1, In);
    Require(relative.offset == 3 && fgetc_nid_postfix(file) == 'd',
            "measure a relative seek from the logical input position before the unread bytes");
    Require(fclose_nid_postfix(file) == 0, "close the buffered position fixture");
}

int APS5_VABI NarrowPairs(const void*, ConversionState* state, const char* first, const char* last,
                         const char** next, char* target, char* limit, char** targetNext) {
    while (last - first >= 2 && target != limit) {
        *target++ = *first;
        first += 2;
    }
    *next = first;
    *targetNext = target;
    state->front() = std::byte{7};
    return first == last ? 0 : 1;
}

int APS5_VABI NoInputConversion(const void*, ConversionState*, const char* first, const char*,
                               const char** next, char* target, char*, char** targetNext) {
    *next = first;
    *targetNext = target;
    return 3;
}

void CheckRawUnderflow(const char* path) {
    Filebuf closed;
    Require(ReadUnderflow(&closed) == EOF, "underflow detects a closed file");
    char storage[8]{};
    char put[4]{};
    const char data[]{static_cast<char>(0xff), 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j'};
    auto* const file = MakeInput(path, {data, sizeof(data)});
    Filebuf input{.putBegin = put, .putCurrent = put, .putEnd = put + 3,
                  .external = storage, .externalSize = sizeof(storage),
                  .file = file, .currentMode = Out, .noConversion = 1};
    Require(ReadUnderflow(&input) == 255 && ReadUnderflow(&input) == 255,
            "peek the first byte as an unsigned char without consuming it");
    Require(input.currentMode == In && input.putBegin == nullptr && input.getCurrent == storage &&
            input.getEnd == storage + 8, "enter read mode and fill an empty get area");
    input.getCurrent = input.getEnd;
    Require(ReadUnderflow(&input) == 'i' && input.getCurrent == storage + 4 &&
            input.getEnd == storage + 6 && std::string_view(storage, 6) == "efghij",
            "keep four bytes of lookbehind and refill the remaining get area");
    input.getCurrent = input.getEnd;
    Require(ReadUnderflow(&input) == EOF, "return EOF after consuming the remaining input");
    Require(fclose_nid_postfix(file) == 0, "close buffered input");

    auto* const tiny = MakeInput(path, "pq");
    Filebuf oneByte{.file = tiny, .noConversion = 1};
    Require(ReadUnderflow(&oneByte) == 'p' && ReadUnderflow(&oneByte) == 'q' &&
            ReadUnderflow(&oneByte) == EOF, "read an unbuffered input a byte at a time");
    Require(oneByte.getBegin == nullptr && oneByte.getCurrent == nullptr && oneByte.getEnd == nullptr,
            "do not keep a temporary read buffer");
    Require(fclose_nid_postfix(tiny) == 0, "close unbuffered input");
}

void CheckConvertedUnderflow(const char* path) {
    auto* const file = MakeInput(path, "AaBbCcDdEeFfGg");
    const CodecvtMethods converting{.in = NarrowPairs};
    const Codecvt facet{.methods = &converting};
    char external[8]{};
    char decoded[6]{};
    Filebuf input{.external = external, .externalSize = sizeof(external), .internal = decoded,
                  .internalSize = sizeof(decoded), .file = file, .codecvt = &facet};
    Require(ReadUnderflow(&input) == 'A' && std::string_view(input.getCurrent, 3) == "ABC" &&
            input.getEnd == decoded + 3, "convert external input into the internal get area");
    Require(input.previousConversion.front() == std::byte{} && input.conversion.front() == std::byte{7},
            "save the conversion state from before the refill");
    input.getCurrent = input.getEnd;
    Require(ReadUnderflow(&input) == 'D' && std::string_view(decoded, 3) == "CDE" &&
            input.externalEnd - input.externalCurrent == 1 && *input.externalCurrent == 'F',
            "retain a trailing external byte when conversion is partial");
    input.getCurrent = input.getEnd;
    Require(ReadUnderflow(&input) == 'F' && std::string_view(decoded, 3) == "EFG" &&
            input.externalCurrent == input.externalEnd, "prepend pending input to the next refill");
    Require(input.previousConversion.front() == std::byte{7}, "save the post-conversion state for the next refill");
    Require(fclose_nid_postfix(file) == 0, "close converted input");

    const CodecvtMethods direct{.in = NoInputConversion};
    const Codecvt fallbackFacet{.methods = &direct};
    auto* const fallbackFile = MakeInput(path, "raw");
    Filebuf fallback{.external = external, .externalSize = sizeof(external), .internal = decoded,
                     .internalSize = sizeof(decoded), .file = fallbackFile, .codecvt = &fallbackFacet};
    Require(ReadUnderflow(&fallback) == 'r' && fallback.getCurrent == external &&
            fallback.getEnd == external + 3, "use the external window for codecvt noconv");
    Require(fclose_nid_postfix(fallbackFile) == 0, "close the noconv input");
}

int APS5_VABI DoubleBytes(const void*, ConversionState*, const char* first, const char* last,
                         const char** next, char* target, char* limit, char** output) {
    while (first != last && limit - target >= 2) {
        *target++ = *first;
        *target++ = *first++;
    }
    *next = first;
    *output = target;
    return first == last ? 0 : 1;
}

void CheckNoconvInputOwnership(const char* path) {
    auto* const file = MakeInput(path, "abcdefghi");
    char external[8]{};
    char internal[8]{};
    const CodecvtMethods methods{.in = NoInputConversion};
    const Codecvt facet{.methods = &methods};
    Filebuf input{.external = external, .externalSize = sizeof(external), .internal = internal,
                  .internalSize = sizeof(internal), .file = file, .codecvt = &facet};
    Require(ReadUnderflow(&input) == 'a' && input.getBegin == external && input.getEnd == external + 8 &&
            input.externalCurrent == input.externalEnd, "expose noconv input only through the get area");
    input.getCurrent = input.getEnd;
    Require(ReadUnderflow(&input) == 'i' && input.getEnd - input.getCurrent == 1,
            "read the byte after a consumed noconv get area");
    input.getCurrent = input.getEnd;
    Require(ReadUnderflow(&input) == EOF, "report EOF after the last noconv byte");
    Require(fclose_nid_postfix(file) == 0, "close the noconv ownership fixture");
}

void CheckPendingInputAtEnd(const char* path) {
    auto* const file = MakeInput(path, "abcdefgh");
    char external[8]{};
    char internal[8]{};
    const CodecvtMethods methods{.in = DoubleBytes};
    const Codecvt facet{.methods = &methods};
    Filebuf input{.external = external, .externalSize = sizeof(external), .internal = internal,
                  .internalSize = sizeof(internal), .file = file, .codecvt = &facet};
    Require(ReadUnderflow(&input) == 'a' && ftello_nid_postfix(file) == 8 &&
            input.externalEnd - input.externalCurrent == 4, "leave four external bytes pending at native EOF");
    input.getCurrent = input.getEnd;
    Require(ReadUnderflow(&input) == 'e' && std::string_view(input.getCurrent, 4) == "eeff",
            "convert the pending bytes after a zero-byte native read");
    input.getCurrent = input.getEnd;
    Require(ReadUnderflow(&input) == 'g' && std::string_view(input.getCurrent, 4) == "gghh",
            "drain the last pending bytes before returning EOF");
    input.getCurrent = input.getEnd;
    Require(ReadUnderflow(&input) == EOF, "report EOF once all external bytes have been converted");
    Require(fclose_nid_postfix(file) == 0, "close the pending-input fixture");
}

void CheckRawOverflow(const char* path) {
    char external[16]{};
    char input[2]{};
    auto* const file = fopen_nid_postfix(path, "w+b");
    Require(file != nullptr, "open buffered output");
    Filebuf buffer{.file = file, .currentMode = In, .noConversion = 1};
    Require(Setbuf(&buffer, external, sizeof(external)) == &buffer, "configure the borrowed output buffer");
    buffer.getBegin = input;
    buffer.getCurrent = input + 2;
    buffer.getEnd = input + 2;
    Require(WriteOverflow(&buffer, 0x141) == 0x141, "return the input int and write its character value");
    Require(buffer.currentMode == Out && buffer.getBegin == nullptr && buffer.getCurrent == nullptr &&
            buffer.getEnd == nullptr, "enter output mode and discard the get area");
    Require(buffer.putBegin == external && buffer.putCurrent == external && buffer.putEnd == external + 15,
            "use the external put area and reserve room for overflow");
    external[0] = 'b';
    external[1] = 'c';
    buffer.putCurrent += 2;
    Require(WriteOverflow(&buffer, EOF) == 0 && buffer.putCurrent == external,
            "flush pending bytes when overflow receives EOF");
    Require(WriteOverflow(&buffer, EOF) == 0, "empty overflow is successful");
    RequireBytes(file, "Abc");

    auto* const smallFile = fopen_nid_postfix(path, "w+b");
    Require(smallFile != nullptr, "open unbuffered output");
    Filebuf small{.external = external, .externalSize = 8, .file = smallFile, .noConversion = 1};
    Require(WriteOverflow(&small, 'q') == 'q', "write a character without a put area");
    Require(small.putBegin == nullptr && small.putCurrent == nullptr && small.putEnd == nullptr,
            "leave the unbuffered put area empty");
    RequireBytes(smallFile, "q");

    auto* const fullFile = fopen_nid_postfix(path, "w+b");
    Require(fullFile != nullptr, "open output for a full put area");
    Filebuf full{.external = external, .externalSize = sizeof(external), .file = fullFile, .noConversion = 1};
    Require(WriteOverflow(&full, EOF) == 0, "initialize the full-buffer fixture");
    constexpr std::string_view payload = "abcdefghijklmno!";
    for (const char byte : payload.substr(0, payload.size() - 1)) *full.putCurrent++ = byte;
    Require(WriteOverflow(&full, payload.back()) == payload.back(), "flush a full put area and the new character");
    Require(full.putCurrent == external && full.putEnd == external + 15, "restore the full put area after flushing");
    Require(fseeko_nid_postfix(fullFile, 0, SEEK_SET) == 0, "rewind full-buffer output");
    char actual[sizeof(external)]{};
    Require(fread_nid_postfix(actual, 1, sizeof(actual), fullFile) == payload.size() &&
            std::string_view(actual, sizeof(actual)) == payload, "write all bytes in order across the buffer boundary");
    Require(fclose_nid_postfix(fullFile) == 0, "close full-buffer output");
}

#ifdef __GLIBC__
struct ShortOutput {
    char bytes[16]{};
    std::size_t used = 0;
    bool firstWrite = true;
    int refusedWrite = 0;
    int writes = 0;
};

ssize_t ShortWrite(void* cookie, const char* source, std::size_t size) {
    auto& output = *static_cast<ShortOutput*>(cookie);
    if (++output.writes == output.refusedWrite) return 0;
    const auto available = sizeof(output.bytes) - output.used;
    const auto accepted = std::min(size, output.firstWrite ? std::min(available, std::size_t{1}) : available);
    output.firstWrite = false;
    std::memcpy(output.bytes + output.used, source, accepted);
    output.used += accepted;
    return static_cast<ssize_t>(accepted);
}

void CheckShortOutput(bool converts) {
    ShortOutput output;
    cookie_io_functions_t callbacks{};
    callbacks.write = ShortWrite;
    auto* const native = fopencookie(&output, "w", callbacks);
    Require(native != nullptr, "open the short-output fixture");
    Require(std::setvbuf(native, nullptr, _IONBF, 0) == 0, "make the output sink unbuffered");
    FileStream file(native);
    char external[16]{};
    char internal[16]{};
    int conversions = 0;
    const Codecvt codecvt{.methods = &ConversionMethods, .outCalls = &conversions};
    Filebuf buffer{.external = external, .externalSize = sizeof(external), .internal = internal,
                   .internalSize = sizeof(internal), .file = &file, .codecvt = &codecvt,
                   .noConversion = static_cast<std::uint8_t>(!converts)};
    if (converts) buffer.conversion.front() = std::byte{1};
    Require(WriteOverflow(&buffer, EOF) == 0, "initialize the short-output put area");
    for (char byte : std::string_view("abcd")) *buffer.putCurrent++ = byte;
    Require(WriteOverflow(&buffer, EOF) == EOF, "report a short output attempt");
    Require(output.used == 1, "the sink accepted the prefix");
    Require(WriteOverflow(&buffer, EOF) == 0, "retry the pending output");
    Require(std::string_view(output.bytes, output.used) == (converts ? "ABCD" : "abcd"),
            "preserve output order without repeating any accepted bytes");
    Require(conversions == static_cast<int>(converts), "retain the converted bytes through the retry");
    Require(buffer.putCurrent == buffer.putBegin, "leave an empty put area after retry");
    Require(fclose_nid_postfix(&file) == 0, "close the short-output sink");
}

FILE* OpenShortOutput(ShortOutput& output) {
    cookie_io_functions_t callbacks{};
    callbacks.write = ShortWrite;
    auto* const native = fopencookie(&output, "w", callbacks);
    Require(native != nullptr && std::setvbuf(native, nullptr, _IONBF, 0) == 0, "open an unbuffered output sink");
    return native;
}

void CheckRefusedTrigger(bool full) {
    ShortOutput output{.firstWrite = false, .refusedWrite = full ? 2 : 1};
    FileStream file(OpenShortOutput(output));
    char external[16]{};
    Filebuf buffer{.external = external, .externalSize = sizeof(external), .file = &file, .noConversion = 1};
    Require(WriteOverflow(&buffer, EOF) == 0, "initialize the refused-trigger put area");
    const std::string_view filled = full ? "abcdefghijklmno" : "";
    for (const char byte : filled) *buffer.putCurrent++ = byte;
    Require(WriteOverflow(&buffer, '!') == EOF, "report a refused trigger character");
    Require(buffer.putBegin == buffer.putCurrent, "drop a trigger character that was not written");
    Require(WriteOverflow(&buffer, '!') == '!', "accept the trigger character on retry");
    Require(std::string_view(output.bytes, output.used) == (full ? "abcdefghijklmno!" : "!"),
            "write the trigger character once");
    Require(fclose_nid_postfix(&file) == 0, "close the refused-trigger sink");
}

void CheckShortUnshift() {
    ShortOutput output{.firstWrite = false, .refusedWrite = 2};
    FileStream file(OpenShortOutput(output));
    char external[16]{};
    char internal[16]{};
    const FilebufMethods methods{.overflow = ActualOverflow};
    const Codecvt codecvt{.methods = &ConversionMethods};
    Filebuf buffer{.methods = &methods, .external = external, .externalSize = sizeof(external), .internal = internal,
                   .internalSize = sizeof(internal), .file = &file, .codecvt = &codecvt, .currentMode = Out};
    Require(Sync(&buffer) == -1, "report a short write of the unshift sequence");
    Require(Sync(&buffer) == 0, "write the pending unshift bytes on the next sync");
    Require(std::string_view(output.bytes, output.used) == "xy", "write each unshift byte once");
    Require(fclose_nid_postfix(&file) == 0, "close the short-unshift sink");
}

void CheckShortOutputFromFullArea() {
    ShortOutput output;
    cookie_io_functions_t callbacks{};
    callbacks.write = ShortWrite;
    auto* const native = fopencookie(&output, "w", callbacks);
    Require(native != nullptr, "open the full-area short-output fixture");
    Require(std::setvbuf(native, nullptr, _IONBF, 0) == 0, "make the full-area sink unbuffered");
    FileStream file(native);
    char external[16]{};
    Filebuf buffer{.external = external, .externalSize = sizeof(external), .file = &file, .noConversion = 1};
    Require(WriteOverflow(&buffer, EOF) == 0, "initialize the full-area put area");
    constexpr std::string_view filled = "abcdefghijklmno";
    for (const char byte : filled) *buffer.putCurrent++ = byte;
    Require(buffer.putCurrent == buffer.putEnd, "fill the put area to its end");
    Require(WriteOverflow(&buffer, '!') == EOF, "report a short write of a full put area");
    Require(buffer.putCurrent == buffer.putEnd, "a failed flush leaves the put cursor at the end of its area");
    Require(buffer.putBegin == external + 1 && buffer.putEnd == external + filled.size(), "keep the unwritten bytes pending");
    Require(WriteOverflow(&buffer, '!') == '!', "retry the full put area with the new character");
    Require(std::string_view(output.bytes, output.used) == "abcdefghijklmno!",
            "write the pending bytes once and the new character after them");
    Require(buffer.putBegin == external && buffer.putCurrent == external && buffer.putEnd == external + 15,
            "restore the whole put area after the retry");
    Require(fclose_nid_postfix(&file) == 0, "close the full-area sink");
}
#endif

void CheckConvertedOverflow(const char* path, OutputConversion mode, std::string_view expected) {
    char external[16]{};
    char internal[16]{'a', 'b'};
    const Codecvt codecvt{.methods = &ConversionMethods, .output = mode};
    auto* const file = fopen_nid_postfix(path, "w+b");
    Require(file != nullptr, "open converting output");
    Filebuf buffer{.external = external, .externalSize = sizeof(external), .internal = internal,
                   .internalSize = sizeof(internal), .file = file, .codecvt = &codecvt};
    Require(WriteOverflow(&buffer, EOF) == 0 && buffer.putBegin == internal && buffer.putEnd == internal + 15,
            "set up the internal put area without converting an empty buffer");
    buffer.putCurrent = internal + 2;
    const bool success = mode == OutputConversion::Partial || mode == OutputConversion::Noconv ||
                         mode == OutputConversion::Prefix;
    Require(WriteOverflow(&buffer, 'c') == (success ? 'c' : EOF), "honor output conversion result");
    if (success) {
        Require(buffer.putBegin == internal && buffer.putCurrent == internal && buffer.putEnd == internal + 15,
                "restore the internal put area after all output is written");
    } else {
        const bool partial = mode == OutputConversion::PartialError;
        Require(buffer.putBegin == internal + (partial ? 1 : 0) && buffer.putCurrent == internal + 2 &&
                buffer.putEnd == internal + (partial ? 3 : 15), "retain the remaining put area after conversion fails");
    }
    RequireBytes(file, expected);
}

int APS5_VABI ForwardOverflow(void* buffer, int character) {
    return WriteOverflow(buffer, character);
}

void CheckMixedInputOutput(const char* path) {
    const FilebufMethods realMethods{.overflow = ForwardOverflow};
    const FilebufMethods failingMethods{.overflow = OverflowFailure};

    auto* const writeThenRead = fopen_nid_postfix(path, "w+b");
    Require(writeThenRead != nullptr, "open file for mixed write-then-read");
    Require(fwrite_nid_postfix("123456", 1, 6, writeThenRead) == 6, "seed mixed write-then-read file");
    Require(fseeko_nid_postfix(writeThenRead, 0, SEEK_SET) == 0, "rewind mixed write-then-read file");
    char storage[16]{};
    Filebuf outToIn{.methods = &failingMethods, .putBegin = storage, .putCurrent = storage, .putEnd = storage + 15,
                    .external = storage, .externalSize = sizeof(storage),
                    .file = writeThenRead, .currentMode = Out, .noConversion = 1};
    storage[0] = 'a';
    storage[1] = 'b';
    outToIn.putCurrent = storage + 2;
    Require(ReadUnderflow(&outToIn) == EOF, "underflow fails when output sync fails");
    Require(outToIn.currentMode == Out && outToIn.putBegin == storage && outToIn.putCurrent == storage + 2 &&
            outToIn.putEnd == storage + 15 && outToIn.getBegin == nullptr,
            "failed output sync preserves prior output state");
    outToIn.methods = &realMethods;
    Require(ReadUnderflow(&outToIn) == '3', "underflow flushes buffered output and reads the next logical byte");
    Require(outToIn.currentMode == In && outToIn.putBegin == nullptr && outToIn.getCurrent == storage &&
            outToIn.getEnd == storage + 4 && std::string_view(storage, 4) == "3456",
            "underflow switches to input mode at the flushed file position");
    RequireBytes(writeThenRead, "ab3456");

    auto* const readThenWrite = fopen_nid_postfix(path, "w+b");
    Require(readThenWrite != nullptr, "open file for mixed read-then-write");
    Require(fwrite_nid_postfix("abcdef", 1, 6, readThenWrite) == 6, "seed mixed read-then-write file");
    Require(fseeko_nid_postfix(readThenWrite, 0, SEEK_SET) == 0, "rewind mixed read-then-write file");
    char readStorage[16]{};
    Filebuf inToOut{.methods = &realMethods, .external = readStorage, .externalSize = sizeof(readStorage),
                    .file = readThenWrite, .noConversion = 1};
    Require(ReadUnderflow(&inToOut) == 'a' && inToOut.currentMode == In && inToOut.getEnd == readStorage + 6,
            "fill get area before switching to output");
    inToOut.getCurrent += 2;
    Require(WriteOverflow(&inToOut, 'X') == 'X', "overflow rewinds unread input before writing");
    Require(inToOut.currentMode == Out && inToOut.getBegin == nullptr && inToOut.getCurrent == nullptr &&
            inToOut.getEnd == nullptr, "overflow clears get area after synchronizing input");
    RequireBytes(readThenWrite, "abXdef");

    auto* const failedRewind = fopen_nid_postfix(path, "w+b");
    Require(failedRewind != nullptr, "open file for failed input-to-output sync");
    char fakeGet[2]{};
    Filebuf stuckIn{.methods = &realMethods, .getBegin = fakeGet, .getCurrent = fakeGet, .getEnd = fakeGet + 2,
                    .external = readStorage, .externalSize = sizeof(readStorage),
                    .file = failedRewind, .currentMode = In, .noConversion = 1};
    Require(WriteOverflow(&stuckIn, 'Y') == EOF, "overflow fails when input rewind fails");
    Require(stuckIn.currentMode == In && stuckIn.getBegin == fakeGet && stuckIn.getCurrent == fakeGet &&
            stuckIn.getEnd == fakeGet + 2 && stuckIn.putBegin == nullptr,
            "failed input sync preserves prior input state");
    Require(fclose_nid_postfix(failedRewind) == 0, "close failed input-to-output fixture");
}

void CheckSyncWithOverflow(const char* path) {
    char external[16]{};
    char internal[16]{'a', 'b'};
    const FilebufMethods methods{.overflow = ActualOverflow};
    const Codecvt codecvt{.methods = &ConversionMethods};
    auto* const file = fopen_nid_postfix(path, "w+b");
    Require(file != nullptr, "open output for filebuf sync");
    Filebuf buffer{.methods = &methods, .putBegin = internal, .putCurrent = internal + 2, .putEnd = internal + 15,
                   .external = external, .externalSize = sizeof(external), .internal = internal,
                   .internalSize = sizeof(internal), .file = file, .codecvt = &codecvt, .currentMode = Out};
    Require(Sync(&buffer) == 0 && buffer.putCurrent == internal, "synchronize through concrete overflow");
    RequireBytes(file, "ABxy");
}

const Codecvt* FailedImbueCodecvt = nullptr;

int APS5_VABI FailedImbueSync(void* self) {
    auto* const buffer = static_cast<Filebuf*>(self);
    FailedImbueCodecvt = buffer->codecvt;
    buffer->conversion.back() = std::byte{0x64};
    return -1;
}

bool APS5_VABI UsesConversion(const void*) { return false; }

void APS5_VABI RetainImbueFixture(GuestLocale::LibcxxFacet*) {}

void MarkAreas(Filebuf& buffer, char* bytes) {
    buffer.getBegin = buffer.putBegin = bytes;
    buffer.getCurrent = buffer.putCurrent = bytes + 1;
    buffer.getEnd = buffer.putEnd = bytes + 2;
}

bool EmptyAreas(const Filebuf& buffer) {
    return !buffer.getBegin && !buffer.getCurrent && !buffer.getEnd &&
           !buffer.putBegin && !buffer.putCurrent && !buffer.putEnd;
}

void CheckImbue() {
    const FilebufMethods methods{.sync = FailedImbueSync};
    const CodecvtMethods conversion{.facet = {nullptr, nullptr, RetainImbueFixture}, .alwaysNoconv = UsesConversion};
    GuestLocale::LibcxxFacet facet{&conversion.facet, 0};
    const auto* const classic = _ZNSt3__16locale7classicEv_nid_postfix();
    auto* const id = &_ZNSt3__17codecvtIcc11__mbstate_tE2idE_nid_postfix;
    const auto* const classicFacet = _ZNKSt3__16locale9use_facetERNS0_2idE_nid_postfix(classic, id);
    GuestLocale::LibcxxLocale converted{};
    _ZNSt3__16locale14__install_ctorERKS0_PNS0_5facetEl_nid_postfix(
        &converted, classic, &facet, _ZNSt3__16locale2id5__getEv_nid_postfix(id));
    const auto imbue = _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE5imbueERKNS_6localeE_nid_postfix;

    char borrowed[16]{};
    Filebuf buffer{.methods = &methods, .external = borrowed, .externalSize = sizeof(borrowed), .noConversion = 1};
    MarkAreas(buffer, borrowed);
    FailedImbueCodecvt = reinterpret_cast<const Codecvt*>(classicFacet);
    imbue(&buffer, classic);
    Require(FailedImbueCodecvt == nullptr &&
            buffer.codecvt == reinterpret_cast<const Codecvt*>(classicFacet) && buffer.noConversion &&
            buffer.getCurrent == borrowed + 1 && buffer.putCurrent == borrowed + 1 &&
            buffer.conversion.back() == std::byte{0x64},
            "synchronize before installing the real classic facet and preserve areas with the same conversion mode");

    imbue(&buffer, &converted);
    Require(FailedImbueCodecvt == reinterpret_cast<const Codecvt*>(classicFacet) &&
            buffer.codecvt == reinterpret_cast<const Codecvt*>(&facet) && !buffer.noConversion && EmptyAreas(buffer) &&
            buffer.internal == borrowed && buffer.internalSize == sizeof(borrowed) && !buffer.ownsInternal &&
            buffer.external && buffer.external != borrowed && buffer.externalSize == sizeof(borrowed) &&
            buffer.ownsExternal, "move borrowed raw storage to the internal side when conversion begins");
    MarkAreas(buffer, borrowed);
    buffer.externalCurrent = buffer.external;
    buffer.externalEnd = buffer.external + 1;
    imbue(&buffer, classic);
    Require(buffer.noConversion && EmptyAreas(buffer) && buffer.external == borrowed &&
            buffer.externalSize == sizeof(borrowed) && !buffer.ownsExternal &&
            !buffer.internal && !buffer.internalSize && !buffer.ownsInternal &&
            !buffer.externalCurrent && !buffer.externalEnd,
            "restore borrowed raw storage and drop pointers into the released conversion buffer");

    for (bool embedded : {false, true}) {
        Filebuf owned{.methods = &methods, .noConversion = 1};
        Setbuf(&owned, nullptr, embedded ? 0 : 24);
        auto* const original = owned.external;
        imbue(&owned, &converted);
        Require(owned.external == original && owned.internal && owned.internal != original &&
                owned.internalSize == owned.externalSize && owned.ownsInternal && owned.ownsExternal == !embedded,
                "keep the existing external buffer and allocate a separate internal buffer");
        auto* const internal = owned.internal;
        imbue(&owned, classic);
        Require(owned.external == internal && owned.ownsExternal && !owned.internal && !owned.ownsInternal,
                "transfer owned internal storage to the raw side");
        Setbuf(&owned, nullptr, 0);
    }

    const auto failedCapacity = std::numeric_limits<std::size_t>::max();
    buffer.externalSize = failedCapacity;
    bool failed = false;
    try {
        imbue(&buffer, &converted);
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    Require(failed && buffer.external == borrowed && buffer.externalSize == failedCapacity &&
            !buffer.internal && !buffer.ownsExternal &&
            buffer.noConversion && buffer.codecvt == reinterpret_cast<const Codecvt*>(classicFacet),
            "allocation failure keeps the previous buffers and facet");
    _ZNSt3__16localeD1Ev_nid_postfix(&converted);
}

void CheckSetbuf() {
    char caller[32]{};
    Filebuf buffer{.getBegin = caller, .getCurrent = caller + 1, .getEnd = caller + 5,
                   .putBegin = caller, .putCurrent = caller + 1, .putEnd = caller + 5,
                   .externalCurrent = caller + 2, .externalEnd = caller + 3,
                   .openMode = In | Out, .currentMode = In, .noConversion = 1};
    auto* const small = reinterpret_cast<char*>(buffer.smallBuffer);

    Require(Setbuf(&buffer, caller, 8) == &buffer, "setbuf returns the original streambuf");
    Require(buffer.getBegin == nullptr && buffer.getCurrent == nullptr && buffer.getEnd == nullptr &&
            buffer.putBegin == nullptr && buffer.putCurrent == nullptr && buffer.putEnd == nullptr,
            "setbuf clears the get and put areas");
    Require(buffer.openMode == (In | Out) && buffer.currentMode == In &&
            buffer.externalCurrent == nullptr && buffer.externalEnd == nullptr,
            "retain the mode and clear pending input when the external storage changes");
    buffer.externalCurrent = small + 2;
    buffer.externalEnd = small + 3;
    Require(Setbuf(&buffer, nullptr, 8) == &buffer && buffer.externalCurrent == small + 2 &&
            buffer.externalEnd == small + 3, "retain pending input when the external storage is unchanged");
    Filebuf writing{.externalCurrent = caller + 2, .externalEnd = caller + 3, .openMode = Out, .currentMode = Out,
                    .noConversion = 1};
    Require(Setbuf(&writing, caller, 8) == &writing && writing.externalCurrent == nullptr &&
                writing.externalEnd == nullptr && writing.currentMode == Out,
            "drop pending converted output that pointed into the replaced write buffer");
    Require(buffer.external == small && buffer.externalSize == 8 && !buffer.ownsExternal &&
            buffer.internal == nullptr && buffer.internalSize == 0 && !buffer.ownsInternal,
            "use embedded storage for small nonconverting buffers");

    Require(Setbuf(&buffer, caller, 24) == &buffer && buffer.external == caller &&
            buffer.externalSize == 24 && !buffer.ownsExternal && buffer.internal == nullptr,
            "borrow a large caller buffer for nonconverting I/O");
    Require(Setbuf(&buffer, nullptr, 24) == &buffer && buffer.external != nullptr && buffer.external != caller &&
            buffer.externalSize == 24 && buffer.ownsExternal && buffer.internal == nullptr,
            "allocate external storage when the caller gives no buffer");

    buffer.noConversion = 0;
    Require(Setbuf(&buffer, caller, 24) == &buffer && buffer.external != nullptr && buffer.external != caller &&
            buffer.externalSize == 24 && buffer.ownsExternal && buffer.internal == caller &&
            buffer.internalSize == 24 && !buffer.ownsInternal,
            "keep conversion output separate from borrowed internal storage");
    Require(Setbuf(&buffer, caller, 2) == &buffer && buffer.external == small && buffer.externalSize == 8 &&
            !buffer.ownsExternal && buffer.internal != nullptr && buffer.internal != caller &&
            buffer.internalSize == 8 && buffer.ownsInternal,
            "allocate an eight-byte internal buffer for small converting I/O");
    Require(Setbuf(&buffer, nullptr, 24) == &buffer && buffer.external != nullptr && buffer.internal != nullptr &&
            buffer.external != buffer.internal && buffer.externalSize == 24 && buffer.internalSize == 24 &&
            buffer.ownsExternal && buffer.ownsInternal,
            "allocate independent external and internal buffers for converting I/O");
    buffer.noConversion = 1;
    Require(Setbuf(&buffer, nullptr, 0) == &buffer && buffer.external == small && buffer.internal == nullptr &&
            !buffer.ownsExternal && !buffer.ownsInternal, "return from two owned allocations to embedded storage");
}

void CheckSetbufOwnership() {
    Filebuf buffer{.noConversion = 1};
    Require(Setbuf(&buffer, nullptr, 32) == &buffer && buffer.ownsExternal, "allocate a reusable buffer");
    auto* const owned = buffer.external;
    Require(Setbuf(&buffer, owned, 32) == &buffer && buffer.external == owned &&
            buffer.externalSize == 32 && buffer.ownsExternal, "retain ownership when reusing a complete allocation");
    for (const auto& [offset, size] : {std::pair{0, 24}, std::pair{24, 16}, std::pair{8, 16}}) {
        bool aliased = false;
        try {
            Setbuf(&buffer, owned + offset, size);
        } catch (const std::invalid_argument&) {
            aliased = true;
        }
        Require(aliased && buffer.external == owned && buffer.externalSize == 32 && buffer.ownsExternal,
                "reject a partial alias of an owned allocation");
    }

    bool rejected = false;
    try {
        Setbuf(&buffer, nullptr, -1);
    } catch (const std::bad_alloc&) {
        rejected = true;
    }
    Require(rejected && buffer.external == owned && buffer.externalSize == 32 && buffer.ownsExternal,
            "preserve the owned buffer when the requested capacity cannot be allocated");
    Require(Setbuf(&buffer, nullptr, 0) == &buffer && !buffer.ownsExternal, "release the retained allocation");
}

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
    if (argc == 2 && std::string_view(argv[1]) == "--imbue") {
        ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
        CheckImbue();
        std::puts("PASS: libc++ filebuf imbue");
        return 0;
    }
    if (argc == 3 && std::string_view(argv[2]) == "--putback") {
        CheckPutback(argv[1]);
        CheckPutbackAfterRefill(argv[1]);
        Require(std::remove(argv[1]) == 0, "remove the putback temporary file");
        std::puts("PASS: libc++ filebuf putback");
        return 0;
    }
    if (argc == 3 && std::string_view(argv[2]) == "--position") {
        CheckFilePositions(argv[1]);
        CheckSeekAfterBufferedInput(argv[1]);
        Require(std::remove(argv[1]) == 0, "remove the positioning temporary file");
        std::puts("PASS: libc++ filebuf stream positioning");
        return 0;
    }
    if (argc == 3 && std::string_view(argv[2]) == "--underflow") {
        CheckRawUnderflow(argv[1]);
        CheckConvertedUnderflow(argv[1]);
        CheckPendingInputAtEnd(argv[1]);
        CheckNoconvInputOwnership(argv[1]);
        CheckMixedInputOutput(argv[1]);
        Require(std::remove(argv[1]) == 0, "remove the underflow temporary file");
        std::puts("PASS: libc++ filebuf input refill and conversion");
        return 0;
    }
    if (argc == 2 && (std::string_view(argv[1]) == "--setbuf" || std::string_view(argv[1]) == "--setbuf-ownership")) {
        ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
        if (std::string_view(argv[1]) == "--setbuf") CheckSetbuf();
        else CheckSetbufOwnership();
        std::puts("PASS: libc++ filebuf setbuf storage and ownership");
        return 0;
    }
    if (argc == 3 && std::string_view(argv[2]) == "--overflow") {
        Filebuf closed;
        Require(WriteOverflow(&closed, 'x') == EOF && WriteOverflow(&closed, EOF) == EOF,
                "overflow fails on a closed filebuf");
        CheckRawOverflow(argv[1]);
        CheckConvertedOverflow(argv[1], OutputConversion::Partial, "ABC");
        CheckConvertedOverflow(argv[1], OutputConversion::Noconv, "abc");
        CheckConvertedOverflow(argv[1], OutputConversion::Prefix, "^ABC");
        CheckConvertedOverflow(argv[1], OutputConversion::NoProgress, "");
        CheckConvertedOverflow(argv[1], OutputConversion::PartialError, "A");
        CheckSyncWithOverflow(argv[1]);
#ifdef __GLIBC__
        CheckShortOutput(false);
        CheckShortOutput(true);
        CheckShortOutputFromFullArea();
        CheckRefusedTrigger(true);
        CheckRefusedTrigger(false);
        CheckShortUnshift();
#endif
        Require(std::remove(argv[1]) == 0, "remove the overflow temporary file");
        std::puts("PASS: libc++ filebuf overflow output and synchronization");
        return 0;
    }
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
