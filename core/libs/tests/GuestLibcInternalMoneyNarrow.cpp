#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/PendingExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/SonyCrt.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "tests/GuardedBuffer.hpp"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

extern "C" {
extern std::uint64_t _ZNSt5ctypeIcE2idE_nid_postfix;
}

namespace {

constexpr std::int32_t IosShowBase = 0x80;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libc internal narrow money facets: %s\n", message);
    std::abort();
}

template<typename Function>
bool ThrowsGuestFault(Function function) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), "called with an input the console module faults on") != nullptr;
    }
    return false;
}

void* APS5_VABI TestAllocate(std::size_t size) { return std::malloc(size); }
void APS5_VABI TestFree(void* pointer) { std::free(pointer); }
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return std::malloc(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

struct InputVtable {
    const void* reserved[7];
    int (APS5_VABI *underflow)(GuestLocale::Streambuf* self);
    int (APS5_VABI *uflow)(GuestLocale::Streambuf* self);
};

struct Input {
    GuestLocale::Streambuf buffer;
    std::string text;
    std::size_t position;
    char* next;
    char* end;
};

int APS5_VABI Underflow(GuestLocale::Streambuf* self) {
    auto* input = reinterpret_cast<Input*>(self);
    return input->position < input->text.size() ? static_cast<unsigned char>(input->text[input->position]) : -1;
}

int APS5_VABI Uflow(GuestLocale::Streambuf* self) {
    auto* input = reinterpret_cast<Input*>(self);
    return input->position < input->text.size() ? static_cast<unsigned char>(input->text[input->position++]) : -1;
}

const InputVtable g_inputVtable{{}, Underflow, Uflow};

struct IteratorLayout {
    GuestLocale::Streambuf* buffer;
    bool got;
    char value;
};

GuestLocale::InputIterator Iterator(GuestLocale::Streambuf* buffer) {
    const IteratorLayout state{buffer, buffer == nullptr, 0};
    GuestLocale::InputIterator iterator{};
    std::memcpy(&iterator, &state, sizeof(state));
    return iterator;
}

void Feed(Input& input, const std::string& text, bool buffered) {
    input = Input{};
    input.text = text;
    input.buffer.vtable = reinterpret_cast<const GuestLocale::StreambufVtable*>(&g_inputVtable);
    if (!buffered) return;
    input.position = input.text.size();
    input.next = input.text.data();
    input.end = input.text.data() + input.text.size();
    input.buffer.reserved[6] = &input.next;
    input.buffer.reservedCounts[2] = &input.end;
}

struct Output {
    GuestLocale::Streambuf buffer;
    std::string overflowed;
    int limit;
};

int APS5_VABI Overflow(GuestLocale::Streambuf* self, int character) {
    auto* output = reinterpret_cast<Output*>(self);
    if (output->limit == 0) return -1;
    --output->limit;
    Require(character >= 0 && character <= 0xff, "overflow receives the character as an unsigned value");
    output->overflowed.push_back(static_cast<char>(character));
    return character;
}

const GuestLocale::StreambufVtable g_outputVtable{{}, Overflow};

void Open(Output& output, int limit = 1000) {
    output = Output{};
    output.limit = limit;
    output.buffer.vtable = &g_outputVtable;
}

std::string Read(const GuestLocale::String& value) {
    return std::string(value.capacity > GuestLocale::StringInlineCapacity ? value.pointer : value.buffer, value.size);
}

GuestLocale::String EmptyString() {
    GuestLocale::String value{};
    value.capacity = GuestLocale::StringInlineCapacity;
    return value;
}

struct Conventions {
    SonyLconv* target = localeconv_nid_postfix();
    SonyLconv saved = *target;
    ~Conventions() { *target = saved; }
};

struct Facets {
    GuestLocale::Facet get{};
    GuestLocale::Facet put{};

    Facets() {
        _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1Em_nid_postfix(&get, 1);
        _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC1Em_nid_postfix(&put, 1);
    }
};

long double Parse(const GuestLocale::Facet& facet, const std::string& text, GuestLocale::IosBase& stream, std::int32_t& state, bool buffered) {
    Input input{};
    Feed(input, text, buffered);
    long double value = 99.0L;
    state = 0;
    _ZNKSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE3getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(&facet, Iterator(&input.buffer), Iterator(nullptr), false, &stream, &state, &value);
    return value;
}

std::string Format(const GuestLocale::Facet& facet, long double value, GuestLocale::IosBase& stream, char fill) {
    Output output{};
    Open(output);
    const GuestLocale::OutputIterator result = _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE3putES3_bRSt8ios_basece_nid_postfix(&facet, {false, &output.buffer}, false, &stream, fill, value);
    Require(!result.failed, "put does not fail");
    return output.overflowed;
}

void CheckConstruction() {
    const auto* info = reinterpret_cast<const GuestLocale::LocinfoStorage*>(std::uintptr_t{0x1000});
    using Located = void (APS5_VABI*)(GuestLocale::Facet*, const GuestLocale::LocinfoStorage*, std::size_t);
    using Plain = void (APS5_VABI*)(GuestLocale::Facet*, std::size_t);
    const Located located[] = {
        _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1ERKSt8_Locinfom_nid_postfix,
        _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2ERKSt8_Locinfom_nid_postfix,
        _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC1ERKSt8_Locinfom_nid_postfix,
        _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC2ERKSt8_Locinfom_nid_postfix,
    };
    const Plain plain[] = {
        _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1Em_nid_postfix,
        _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2Em_nid_postfix,
        _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC1Em_nid_postfix,
        _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC2Em_nid_postfix,
    };
    for (int index = 0; index < 4; ++index) {
        GuestLocale::Facet first{};
        GuestLocale::Facet second{};
        located[index](&first, info, 0x200000003ull);
        plain[index](&second, 7);
        Require(first.references == 3 && first.reserved == 2 && second.references == 7 && second.reserved == 0, "constructors store the reference count");
        Require(first.vtable != nullptr && first.vtable == second.vtable, "constructors install the same vtable");
        Require(ThrowsGuestFault([&] { located[index](nullptr, info, 0); }), "constructor faults on a null object");
        Require(ThrowsGuestFault([&] { located[index](&first, nullptr, 0); }), "constructor faults on a null _Locinfo");
        Require(ThrowsGuestFault([&] { plain[index](nullptr, 0); }), "default constructor faults on a null object");
        GuardedBuffer page;
        page.ReadOnly();
        Require(ThrowsGuestFault([&] { plain[index](page.Front<GuestLocale::Facet>(), 7); }), "default constructor faults on a read-only object");
    }

    using Getcat = std::size_t (APS5_VABI*)(GuestLocale::Facet**, const GuestLocale::Implementation* const*);
    const Getcat getcats[] = {
        _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix,
        _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix,
    };
    for (const Getcat getcat : getcats) {
        Require(getcat(nullptr, nullptr) == 3, "_Getcat reports the monetary category without a slot");
        GuestLocale::Facet* created = nullptr;
        Require(getcat(&created, nullptr) == 3 && created != nullptr && created->references == 0, "_Getcat creates a facet");
        GuestLocale::Facet* const kept = created;
        Require(getcat(&created, nullptr) == 3 && created == kept, "_Getcat keeps an existing facet");
        const auto& vtable = *created->vtable;
        vtable.retain(created);
        Require(created->references == 1 && vtable.release(created) == created, "the facet counts references");
        Require(ThrowsGuestFault([&] { vtable.retain(nullptr); }), "retaining a null facet faults");
        Require(ThrowsGuestFault([&] { vtable.release(nullptr); }), "releasing a null facet faults");
        Require(ThrowsGuestFault([&] { vtable.deleteObject(nullptr); }), "deleting a null facet faults");
        vtable.deleteObject(created);
        GuardedBuffer page;
        auto** const slot = page.Front<GuestLocale::Facet*>();
        *slot = nullptr;
        page.ReadOnly();
        Require(ThrowsGuestFault([&] { getcat(slot, nullptr); }), "_Getcat faults on an empty read-only slot");
    }
}

void CheckParsing() {
    Facets facets;
    GuestLocale::IosBase stream{};
    std::int32_t state = 0;
    for (const bool buffered : {false, true}) {
        Require(Parse(facets.get, "- \t 42", stream, state, buffered) == -42.0L && state == 1, "classic conventions parse a negative value");
        for (const char* bad : {"", "-", "xyz"}) {
            Require(Parse(facets.get, bad, stream, state, buffered) == 99.0L && (state & 2) != 0, "invalid input sets failbit and keeps the value");
        }
    }

    Input input{};
    Feed(input, "-12345678901234567890x", false);
    GuestLocale::String digits = EmptyString();
    state = 4;
    const GuestLocale::InputIterator rest = _ZNKSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSs_nid_postfix(&facets.get, Iterator(&input.buffer), Iterator(nullptr), false, &stream, &state, &digits);
    IteratorLayout after{};
    std::memcpy(&after, &rest, sizeof(after));
    Require(state == 4 && Read(digits) == "-12345678901234567890" && after.value == 'x', "do_get(string) assigns a heap string and stops at the trailing character");
    GuestLocale::ReleaseStringStorage(digits);

    Feed(input, "-7rest", true);
    GuestLocale::InputIterator first = Iterator(&input.buffer);
    GuestLocale::InputIterator last = Iterator(nullptr);
    char units[11]{};
    GuestLocale::String result{};
    _ZNKSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE8_GetmfldERS3_S5_bRSt8ios_basePc_nid_postfix(&result, &facets.get, &first, &last, false, &stream, units);
    Require(Read(result) == "-7" && std::memcmp(units, "0123456789-", sizeof(units)) == 0, "_Getmfld returns the digits and the atoms");
    GuestLocale::ReleaseStringStorage(result);
}

void CheckConventionsRoundTrip() {
    Conventions guard;
    static char dollar[] = "$";
    static char international[] = "USD ";
    static char point[] = ".";
    static char grouping[] = "\3";
    static char comma[] = ",";
    static char minus[] = "-";
    static char none[] = "";
    char* const monetary[] = {dollar, international, point, grouping, comma, minus, none};
    for (int index = 0; index < 7; ++index) guard.target->monetary[index] = monetary[index];
    const char values[] = {2, 1, 0, 1, 1, 0, 1, 2};
    std::memcpy(guard.target->chars, values, sizeof(values));

    Facets facets;
    GuestLocale::IosBase plain{};
    GuestLocale::IosBase based{};
    based.flags = IosShowBase;
    std::int32_t state = 0;
    Require(Parse(facets.get, "-$1,234.56", based, state, true) == -123456.0L && state == 1, "grouped value with symbol parses to units");
    Require(Parse(facets.get, "1,23.00", plain, state, true) == 99.0L && (state & 2) != 0, "wrong grouping fails");
    Require(Format(facets.put, -123456.0L, based, ' ') == "-$1,234.56", "put writes sign, symbol and grouping");
    Require(Format(facets.put, 5.0L, plain, ' ') == "0.05", "put pads the fraction digits");
    plain.width = 12;
    Require(Format(facets.put, -123456.0L, plain, '*') == "***-1,234.56" && plain.width == 0, "put fills to the width and clears it");

    Output output{};
    Open(output);
    GuestLocale::String text = EmptyString();
    _ZNSs6assignEPKcm_nid_postfix(&text, "-123456xyz", 10);
    _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE3putES3_bRSt8ios_basecRKSs_nid_postfix(&facets.put, {false, &output.buffer}, false, &plain, ' ', &text);
    Require(output.overflowed == "-1,234.56", "put(string) formats the leading digits");

    Open(output, 3);
    const GuestLocale::OutputIterator cut = _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE6do_putES3_bRSt8ios_basece_nid_postfix(&facets.put, {false, &output.buffer}, false, &plain, ' ', 123456.0L);
    Require(cut.failed && output.overflowed == "1,2", "a failing overflow fails the iterator");
}

const char* APS5_VABI LetterWiden(const GuestLocale::Facet*, const char* first, const char* last, char* destination) {
    for (; first != last; ++first, ++destination) *destination = *first == '-' ? '~' : static_cast<char>('a' + (*first - '0'));
    return last;
}

void CheckCustomCtype() {
    const std::uint64_t saved = _ZNSt5ctypeIcE2idE_nid_postfix;
    if (saved == 0) _ZNSt5ctypeIcE2idE_nid_postfix = 1;
    const std::uint64_t id = _ZNSt5ctypeIcE2idE_nid_postfix;
    GuestLocale::FacetVtable base{};
    GuestLocale::CtypeVtable vtable{base, {}, nullptr, LetterWiden, nullptr, nullptr};
    std::array<std::int16_t, 256> table{};
    table['_'] = 0x40;
    GuestLocale::CtypeFacet ctype{{&vtable.facet, 1, 0}, table.data(), nullptr, nullptr, 0, 0};
    std::vector<GuestLocale::Facet*> slots(id + 1, nullptr);
    slots[id] = &ctype.base;
    GuestLocale::Implementation implementation{{&base, 1, 0}, slots.data(), slots.size(), 0x3f, false, "C"};
    GuestLocale::Implementation* pointer = &implementation;
    GuestLocale::IosBase stream{};
    stream.locale = &pointer;

    Facets facets;
    std::int32_t state = 0;
    Require(Parse(facets.get, "-__cb", stream, state, true) == -21.0L && state == 1, "do_get uses the ctype atoms and space table");
    Require(Format(facets.put, -21.0L, stream, ' ') == "-cb", "do_put widens the digits through ctype");

    GuardedBuffer unreadable;
    unreadable.NoAccess();
    ctype.classification = unreadable.Front<std::int16_t>();
    Require(ThrowsGuestFault([&] { Parse(facets.get, "-_b", stream, state, true); }), "do_get faults on an unreadable space table");
    GuardedBuffer truncated;
    auto* const header = reinterpret_cast<GuestLocale::Facet*>(truncated.At<unsigned char>(sizeof(GuestLocale::Facet)));
    *header = ctype.base;
    slots[id] = header;
    Require(ThrowsGuestFault([&] { Parse(facets.get, "-_b", stream, state, true); }), "do_get faults on a ctype facet whose space table pointer is unreadable");
    _ZNSt5ctypeIcE2idE_nid_postfix = saved;
}

void CheckHelpers() {
    Output output{};
    Open(output);
    char area[3]{};
    char* next = area;
    char* end = area + sizeof(area);
    output.buffer.putNext = &next;
    output.buffer.putEnd = &end;
    _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE4_PutES3_St22_String_const_iteratorISt11_String_valISt13_Simple_typesIcEEEm_nid_postfix({false, &output.buffer}, "abcde", 5);
    Require(std::memcmp(area, "abc", 3) == 0 && output.overflowed == "de", "_Put fills the put area, then overflows");
    _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE4_RepES3_cm_nid_postfix({false, &output.buffer}, '\xe9', 2);
    Require(output.overflowed == "de\xe9\xe9", "_Rep repeats the character");
    const GuestLocale::OutputIterator none = _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE4_RepES3_cm_nid_postfix({false, nullptr}, 'a', 1);
    Require(none.failed, "a null stream buffer fails the iterator");
    Require(ThrowsGuestFault([&] { _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE4_PutES3_St22_String_const_iteratorISt11_String_valISt13_Simple_typesIcEEEm_nid_postfix({false, &output.buffer}, nullptr, 1); }), "_Put faults on a null source");

    Facets facets;
    std::int32_t state = 0;
    long double value = 0.0L;
    Require(ThrowsGuestFault([&] { _ZNKSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(&facets.get, Iterator(nullptr), Iterator(nullptr), false, nullptr, &state, &value); }), "do_get faults on a null stream");
    Require(ThrowsGuestFault([&] { _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE6do_putES3_bRSt8ios_basece_nid_postfix(&facets.put, {false, &output.buffer}, false, nullptr, ' ', 1.0L); }), "do_put faults on a null stream");
}

}

int main() {
    const std::array<void*, 10> api{
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());

    CheckConstruction();
    CheckParsing();
    CheckConventionsRoundTrip();
    CheckCustomCtype();
    CheckHelpers();

    std::puts("libc internal narrow money facet checks passed");
    return 0;
}
