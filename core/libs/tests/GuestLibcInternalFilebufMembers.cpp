#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "tests/TemporaryFile.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

struct Filebuf {
    const void* vtable;
    char* getFirst;
    char* putFirst;
    char** getFirstSlot;
    char** putFirstSlot;
    char* getNext;
    char* putNext;
    char** getNextSlot;
    char** putNextSlot;
    char* getEnd;
    char* putEnd;
    char** getEndSlot;
    char** putEndSlot;
    const void* locale;
    char* savedGetFirst;
    char* savedGetEnd;
    GuestLocale::Facet* codecvt;
    char putback;
    unsigned char wroteSome;
    std::uint64_t state[2];
    unsigned char closeFile;
    FileStream* file;
};

static_assert(offsetof(Filebuf, putback) == 0x88);
static_assert(offsetof(Filebuf, wroteSome) == 0x89);
static_assert(offsetof(Filebuf, state) == 0x90);
static_assert(offsetof(Filebuf, file) == 0xa8);

void Require(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "filebuf members check failed at line %d\n", line);
    std::exit(1);
}
#define REQUIRE(value) Require((value), __LINE__)

int overflowResult = 0;
int overflowArgument = 0;
int overflowCalls = 0;

int APS5_VABI OverflowProbe(GuestLocale::Streambuf*, int character) {
    ++overflowCalls;
    overflowArgument = character;
    return overflowResult;
}

std::uintptr_t streamVtable[9] {0, 0, 0, 0, reinterpret_cast<std::uintptr_t>(&OverflowProbe)};

int APS5_VABI PairIn(GuestLocale::Facet*, std::uint64_t*, const char* first, const char* last, const char** firstNext, char* to, char*, char** toNext) {
    *firstNext = first;
    *toNext = to;
    if (*first == '!') return 2;
    if (*first == '=') return 3;
    if (last - first < 2) return 1;
    *to = static_cast<char>(first[0] + 1);
    *firstNext = first + 2;
    *toNext = to + 1;
    return 0;
}

int APS5_VABI DoubleOut(GuestLocale::Facet*, std::uint64_t*, const char* first, const char*, const char** firstNext, char* to, char*, char** toNext) {
    *firstNext = first;
    *toNext = to;
    if (*first == '!') return 2;
    if (*first == '=') return 3;
    to[0] = *first;
    to[1] = *first;
    *firstNext = first + 1;
    *toNext = to + 2;
    return 0;
}

GuestLocale::CodecvtVtable facetVtable{};
GuestLocale::Facet facet{};

void Bind(Filebuf& object, FileStream* file) {
    object = {};
    object.vtable = streamVtable;
    object.getFirstSlot = &object.getFirst;
    object.putFirstSlot = &object.putFirst;
    object.getNextSlot = &object.getNext;
    object.putNextSlot = &object.putNext;
    object.getEndSlot = &object.getEnd;
    object.putEndSlot = &object.putEnd;
    object.file = file;
}

const auto Uflow = _ZNSt13basic_filebufIcSt11char_traitsIcEE5uflowEv_nid_postfix;
const auto Overflow = _ZNSt13basic_filebufIcSt11char_traitsIcEE8overflowEi_nid_postfix;
const auto Pbackfail = _ZNSt13basic_filebufIcSt11char_traitsIcEE9pbackfailEi_nid_postfix;
const auto Sync = _ZNSt13basic_filebufIcSt11char_traitsIcEE4syncEv_nid_postfix;

void Fill(FileStream& stream, const char* text) {
    REQUIRE(fwrite_nid_postfix(text, 1, std::strlen(text), &stream) == std::strlen(text));
    REQUIRE(fseek_nid_postfix(&stream, 0, SEEK_SET) == 0);
}

void CheckContents(FileStream& stream, const char* expected) {
    char text[32]{};
    REQUIRE(fseek_nid_postfix(&stream, 0, SEEK_SET) == 0);
    const auto length = fread_nid_postfix(text, 1, sizeof(text) - 1, &stream);
    REQUIRE(length == std::strlen(expected) && std::memcmp(text, expected, length) == 0);
}

void CheckUflow() {
    Filebuf object;
    char buffer[] = {'\xfe', 'b'};
    Bind(object, nullptr);
    object.getFirst = object.getNext = buffer;
    object.getEnd = buffer + 2;
    REQUIRE(Uflow(&object) == 0xfe && object.getNext == buffer + 1);
    REQUIRE(Uflow(&object) == 'b' && object.getNext == buffer + 2);
    REQUIRE(Uflow(&object) == -1);

    FileStream plain(TemporaryFile::Open());
    Fill(plain, "xy");
    Bind(object, &plain);
    REQUIRE(Uflow(&object) == 'x' && Uflow(&object) == 'y' && Uflow(&object) == -1);

    FileStream converted(TemporaryFile::Open());
    Fill(converted, "a.c.!=q");
    Bind(object, &converted);
    object.codecvt = &facet;
    REQUIRE(Uflow(&object) == 'b');
    REQUIRE(Uflow(&object) == 'd');
    REQUIRE(Uflow(&object) == -1);
    REQUIRE(Uflow(&object) == '=');
    REQUIRE(Uflow(&object) == -1);
}

void CheckPutback() {
    Filebuf object;
    char buffer[] = {'a', 'b'};
    Bind(object, nullptr);
    object.getFirst = buffer;
    object.getNext = buffer + 2;
    object.getEnd = buffer + 2;
    REQUIRE(Pbackfail(&object, 'b') == 'b' && object.getNext == buffer + 1);
    REQUIRE(Pbackfail(&object, -1) == 0 && object.getNext == buffer);
    REQUIRE(Pbackfail(&object, -1) == -1 && Pbackfail(&object, 'z') == -1);

    FileStream plain(TemporaryFile::Open());
    Fill(plain, "k");
    Bind(object, &plain);
    REQUIRE(Uflow(&object) == 'k' && Pbackfail(&object, 'm') == 'm');
    REQUIRE(object.getNext == nullptr && Uflow(&object) == 'm');
    REQUIRE(Pbackfail(&object, -1) == -1);

    FileStream converted(TemporaryFile::Open());
    Bind(object, &converted);
    object.codecvt = &facet;
    object.getFirst = object.getNext = buffer;
    object.getEnd = buffer + 2;
    REQUIRE(Pbackfail(&object, 'z') == 'z');
    REQUIRE(object.getFirst == &object.putback && object.getNext == &object.putback && object.getEnd == &object.putback + 1);
    REQUIRE(object.savedGetFirst == buffer && object.savedGetEnd == buffer + 2);
    REQUIRE(Pbackfail(&object, 'w') == -1);
    REQUIRE(Uflow(&object) == 'z');
    REQUIRE(Uflow(&object) == -1);
    REQUIRE(object.getFirst == buffer && object.getNext == buffer && object.getEnd == buffer + 2);
}

void CheckOverflow() {
    Filebuf object;
    char buffer[1] {};
    Bind(object, nullptr);
    object.putNext = buffer;
    object.putEnd = buffer + 1;
    REQUIRE(Overflow(&object, -1) == 0 && object.putNext == buffer);
    REQUIRE(Overflow(&object, 'p') == 'p' && buffer[0] == 'p' && object.putNext == buffer + 1);
    REQUIRE(Overflow(&object, 'q') == -1);

    FileStream plain(TemporaryFile::Open());
    Bind(object, &plain);
    REQUIRE(Overflow(&object, 'q') == 'q' && Overflow(&object, 0xe9) == 0xe9 && object.wroteSome == 0);
    CheckContents(plain, "q\xe9");

    FileStream converted(TemporaryFile::Open());
    Bind(object, &converted);
    object.codecvt = &facet;
    REQUIRE(Overflow(&object, '!') == -1 && object.wroteSome == 0);
    REQUIRE(Overflow(&object, 'r') == 'r' && object.wroteSome == 1);
    REQUIRE(Overflow(&object, '=') == '=');
    CheckContents(converted, "rr=");
}

void CheckSync() {
    Filebuf object;
    Bind(object, nullptr);
    overflowCalls = 0;
    REQUIRE(Sync(&object) == 0 && overflowCalls == 0);

    FileStream stream(TemporaryFile::Open());
    Bind(object, &stream);
    overflowResult = 0;
    REQUIRE(fputc_nid_postfix('s', &stream) == 's');
    REQUIRE(Sync(&object) == 0 && overflowCalls == 1 && overflowArgument == -1);
    overflowResult = -1;
    REQUIRE(Sync(&object) == 0 && overflowCalls == 2);
    CheckContents(stream, "s");
}

}

int main() {
    facetVtable.in = PairIn;
    facetVtable.out = DoubleOut;
    facet.vtable = &facetVtable.facet;
    CheckUflow();
    CheckPutback();
    CheckOverflow();
    CheckSync();
    std::puts("filebuf members checks passed");
    return 0;
}
