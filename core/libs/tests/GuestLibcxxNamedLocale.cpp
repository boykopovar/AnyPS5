#include "GuardedBuffer.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/HostStandardStreams.hpp"
#include "prx/libc/include/LibcxxStreambufTransfer.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using GuestLocale::LibcxxFacet;
using GuestLocale::LibcxxLocale;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", location.line());
    std::abort();
}

template <typename TError, typename TAction>
void RequireThrows(TAction&& action, std::string_view message = {}, std::source_location location = std::source_location::current()) {
    bool thrown = false;
    try {
        action();
    } catch (const TError& error) {
        thrown = message.empty() || message == _ZNKSt13runtime_error4whatEv_nid_postfix(reinterpret_cast<const LibcException::ExceptionObject*>(&error));
    }
    Require(thrown, location);
}

struct Locale {
    LibcxxLocale value{};

    Locale() { _ZNSt3__16localeC1Ev_nid_postfix(&value); }
    explicit Locale(const char* name) { _ZNSt3__16localeC1EPKc_nid_postfix(&value, name); }
    explicit Locale(LibcxxLocale value) : value(value) {}
    Locale(const Locale&) = delete;
    Locale& operator=(const Locale&) = delete;
    ~Locale() { _ZNSt3__16localeD1Ev_nid_postfix(&value); }
};

struct String {
    std::array<unsigned char, 24> bytes{};

    explicit String(std::string_view text) {
        if (text.size() <= 22) {
            bytes[0] = static_cast<unsigned char>(text.size() << 1);
            std::memcpy(bytes.data() + 1, text.data(), text.size());
            return;
        }
        const std::array<std::uint64_t, 3> header{text.size() + 1 | 1, text.size(), reinterpret_cast<std::uint64_t>(text.data())};
        std::memcpy(bytes.data(), header.data(), sizeof(header));
    }
};

LibcxxLocale FromString(const void* name) {
    LibcxxLocale result{};
    _ZNSt3__16localeC1ERKNS_12basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix(&result, name);
    return result;
}

LibcxxLocale Copy(const LibcxxLocale& locale) {
    LibcxxLocale result{};
    _ZNSt3__16localeC1ERKS0__nid_postfix(&result, &locale);
    return result;
}

LibcxxLocale SetGlobal(const LibcxxLocale& locale) {
    LibcxxLocale previous{};
    Require(_ZNSt3__16locale6globalERKS0__nid_postfix(&previous, &locale) == &previous);
    return previous;
}

const LibcxxLocale& Classic() {
    return *_ZNSt3__16locale7classicEv_nid_postfix();
}

std::string Name(const LibcxxLocale& locale) {
    std::array<char, 24> name{};
    Require(_ZNKSt3__16locale4nameEv_nid_postfix(&name, &locale) == &name);
    if ((name[0] & 1) == 0) return {name.data() + 1, static_cast<std::size_t>(name[0] >> 1)};
    std::array<std::uint64_t, 3> header{};
    std::memcpy(header.data(), name.data(), sizeof(header));
    auto* const data = reinterpret_cast<char*>(header[2]);
    Require(header[1] > 22 && header[0] == ((header[1] + 16) / 16 * 16 | 1) && data[header[1]] == '\0');
    std::string text(data, header[1]);
    _ZdlPv_nid_postfix(data);
    return text;
}

bool Equal(const LibcxxLocale& left, const LibcxxLocale& right) {
    return _ZNKSt3__16localeeqERKS0__nid_postfix(&left, &right);
}

LibcxxFacet* Use(const LibcxxLocale& locale, GuestLocale::LibcxxLocaleId& id) {
    return _ZNKSt3__16locale9use_facetERNS0_2idE_nid_postfix(&locale, &id);
}

void TestNames() {
    const Locale c("C");
    const Locale empty("");
    Require(Name(c.value) == "C" && Name(empty.value).empty());
    Require(Equal(c.value, Classic()) && Equal(c.value, c.value) && !Equal(empty.value, Classic()));
    const Locale again(FromString(String("C").bytes.data()));
    const Locale emptyAgain(FromString(String("").bytes.data()));
    Require(Equal(again.value, c.value) && Equal(emptyAgain.value, empty.value));

    RequireThrows<std::runtime_error>([] { const Locale locale(static_cast<const char*>(nullptr)); }, "locale constructed with null");
    RequireThrows<std::runtime_error>([] { const Locale locale("en_US.UTF-8"); }, "collate_byname<char>::collate_byname failed to construct for en_US.UTF-8");
    for (const std::size_t length : {5000u, 65535u, 65536u, 200000u}) {
        const std::string longName(length, 'x');
        const String longString(longName);
        const auto message = "collate_byname<char>::collate_byname failed to construct for " + longName;
        RequireThrows<std::runtime_error>([&] { FromString(&longString); }, message);
        RequireThrows<std::runtime_error>([&] { const Locale locale(longName.c_str()); }, message);
    }
    RequireThrows<std::runtime_error>([] { FromString(String("POSIX").bytes.data()); });
    RequireThrows<std::runtime_error>([] { FromString(String(std::string_view("ab\0c", 4)).bytes.data()); },
        "collate_byname<char>::collate_byname failed to construct for ab");
    for (const std::size_t tail : {0u, 1u, 20u, 21u, 30u, 31u, 5000u}) {
        for (const std::string start : {"C", ""}) {
            const std::string text = start + '\0' + std::string(tail, 'x');
            const Locale embedded(FromString(&static_cast<const String&>(String(text))));
            const Locale same(FromString(&static_cast<const String&>(String(text))));
            Require(Name(embedded.value) == text && Equal(embedded.value, same.value));
            Require(!Equal(embedded.value, c.value) && !Equal(embedded.value, empty.value) && !Equal(c.value, embedded.value));
            Require(Use(embedded.value, _ZNSt3__17collateIcE2idE_nid_postfix) == Use(c.value, _ZNSt3__17collateIcE2idE_nid_postfix));
            const Locale copy(Copy(embedded.value));
            Require(Name(copy.value) == text);
        }
    }
    GuardedBuffer unwritable;
    RequireThrows<std::invalid_argument>([&] { _ZNKSt3__16locale4nameEv_nid_postfix(nullptr, &c.value); });
    RequireThrows<std::invalid_argument>([&] { _ZNKSt3__16locale4nameEv_nid_postfix(unwritable.At<char>(1), &c.value); });
    const Locale longName(FromString(&static_cast<const String&>(String(std::string("C\0", 2) + std::string(40, 'x')))));
    RequireThrows<std::invalid_argument>([&] { _ZNKSt3__16locale4nameEv_nid_postfix(unwritable.At<char>(1), &longName.value); });

    RequireThrows<std::invalid_argument>([] { _ZNSt3__16localeC1EPKc_nid_postfix(nullptr, "C"); });
    RequireThrows<std::invalid_argument>([] { FromString(nullptr); });
    String invalid("");
    invalid.bytes[0] = 46;
    RequireThrows<std::invalid_argument>([&] { FromString(&invalid); });
    GuardedBuffer guarded;
    auto* const last = guarded.At<char>(1);
    *last = 'C';
    RequireThrows<std::invalid_argument>([&] { const Locale locale(last); });
}

struct CollateVtable {
    GuestLocale::LibcxxFacetVtable base;
    int (APS5_VABI *compare)(const LibcxxFacet*, const char*, const char*, const char*, const char*);
    void* (APS5_VABI *transform)(void*, const LibcxxFacet*, const char*, const char*);
    std::int64_t (APS5_VABI *hash)(const LibcxxFacet*, const char*, const char*);
};

void TestFacets() {
    const Locale named("C");
    for (auto* const id : {&_ZNSt3__15ctypeIcE2idE_nid_postfix, &_ZNSt3__18numpunctIcE2idE_nid_postfix, &_ZNSt3__18numpunctIwE2idE_nid_postfix,
                           &_ZNSt3__17codecvtIcc11__mbstate_tE2idE_nid_postfix,
                           &_ZNSt3__17num_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEE2idE_nid_postfix})
        Require(Use(named.value, *id) == Use(Classic(), *id));
    GuestLocale::LibcxxLocaleId unused{};
    Require(!_ZNKSt3__16locale9has_facetERNS0_2idE_nid_postfix(&named.value, &unused));

    auto& id = _ZNSt3__17collateIcE2idE_nid_postfix;
    const auto* const collate = Use(named.value, id);
    const auto* const classic = Use(Classic(), id);
    const auto type = [](const LibcxxFacet* facet) { return reinterpret_cast<const LibcException::TypeRecord* const*>(facet->vtable)[-1]; };
    Require(collate != classic && std::strcmp(type(collate)->name, "NSt3__114collate_bynameIcEE") == 0 && type(collate)->base == type(classic));

    const auto& methods = *reinterpret_cast<const CollateVtable*>(collate->vtable);
    const auto compare = [&](std::string_view left, std::string_view right) {
        return methods.compare(collate, left.data(), left.data() + left.size(), right.data(), right.data() + right.size());
    };
    Require(compare("", "") == 0 && compare("ab", "ab") == 0 && compare("ab", "abc") == -1 && compare("b", "abc") == 1);
    Require(compare("\x80", "a") == 1 && compare("a", "\xff") == -1);
    Require(compare(std::string_view("a\0b", 3), std::string_view("a\0c", 3)) == 0);
    const std::string large(9000, 'q');
    Require(compare(large, large) == 0 && compare(large + "a", large + "b") == -1);

    const std::string_view text("ab\0cd", 5);
    Require(methods.hash(collate, text.data(), text.data()) == 0 && methods.hash(collate, text.data(), text.data() + 2) == 0x672);
    std::array<char, 24> transformed{};
    Require(methods.transform(&transformed, collate, text.data(), text.data() + text.size()) == &transformed);
    Require(transformed[0] == 4 && std::string_view(transformed.data() + 1) == "ab");
    std::array<std::uint64_t, 3> longResult{};
    methods.transform(&longResult, collate, large.data(), large.data() + large.size());
    auto* const data = reinterpret_cast<char*>(longResult[2]);
    Require(longResult[1] == large.size() && std::string_view(data) == large);
    _ZdlPv_nid_postfix(data);
    RequireThrows<std::invalid_argument>([&] { compare(std::string_view(), {nullptr, 1}); });

    GuardedBuffer guarded;
    const std::string_view unreadable(guarded.At<char>(2), 2);
    guarded.NoAccess();
    RequireThrows<GuestFaultError>([&] { compare(unreadable, "ab"); });
    RequireThrows<GuestFaultError>([&] { compare("ab", unreadable); });
    RequireThrows<GuestFaultError>([&] { methods.transform(&transformed, collate, unreadable.data(), unreadable.data() + unreadable.size()); });
}

int released = 0;

void APS5_VABI FailFacetCall(LibcxxFacet*) { std::abort(); }
void APS5_VABI CountReleased(LibcxxFacet*) { ++released; }

const GuestLocale::LibcxxFacetVtable facetVtable{FailFacetCall, FailFacetCall, CountReleased};

LibcxxLocale Install(const LibcxxLocale& base, LibcxxFacet& facet, GuestLocale::LibcxxLocaleId& id) {
    LibcxxLocale result{};
    _ZNSt3__16locale14__install_ctorERKS0_PNS0_5facetEl_nid_postfix(&result, &base, &facet, _ZNSt3__16locale2id5__getEv_nid_postfix(&id));
    return result;
}

void TestGlobal() {
    LibcxxFacet facet{&facetVtable, -1};
    GuestLocale::LibcxxLocaleId id{};
    {
        const Locale initial;
        Require(initial.value.imp == Classic().imp);
        const Locale combined(Install(Classic(), facet, id));
        const Locale previous(SetGlobal(combined.value));
        Require(previous.value.imp == Classic().imp);
        const Locale current;
        Require(current.value.imp == combined.value.imp && Name(current.value) == "*" && Use(current.value, id) == &facet);
        Require(initial.value.imp == Classic().imp && Name(Classic()) == "C");
    }
    Require(released == 0);
    {
        const Locale named("");
        const Locale previous(SetGlobal(named.value));
        Require(Use(previous.value, id) == &facet && released == 0);
        LibcxxStreambuf stream{};
        _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEEC2Ev_nid_postfix(&stream);
        Require(stream.locale.imp == named.value.imp);
        _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEED2Ev_nid_postfix(&stream);
    }
    Require(released == 1);
    {
        const Locale previous(SetGlobal(Classic()));
        Require(Name(previous.value).empty());
        const Locale current;
        Require(current.value.imp == Classic().imp);
    }
    {
        const Locale embedded(FromString(String(std::string_view("C\0x", 3)).bytes.data()));
        const Locale previous(SetGlobal(embedded.value));
        const Locale current;
        Require(current.value.imp == embedded.value.imp && std::strcmp(setlocale_nid_postfix(0, nullptr), "C") == 0);
        const Locale restored(SetGlobal(Classic()));
        Require(Name(restored.value) == std::string_view("C\0x", 3));
    }
    const LibcxxLocale empty{};
    RequireThrows<std::invalid_argument>([&] { SetGlobal(empty); });
    RequireThrows<std::invalid_argument>([] { _ZNSt3__16locale6globalERKS0__nid_postfix(nullptr, &Classic()); });
    const Locale current;
    Require(current.value.imp == Classic().imp);
}

void TestStandardOutput() {
    auto* const ios = reinterpret_cast<const GuestLocale::LibcxxIosBase*>(reinterpret_cast<const std::byte*>(&_ZNSt3__14coutE_nid_postfix) + 8);
    auto* const buffer = static_cast<LibcxxStreambuf*>(ios->buffer);
    const Locale named("");
    buffer->vtable->imbue(buffer, &named.value);
    LibcxxFacet facet{&facetVtable, 0};
    const Locale combined(Install(Classic(), facet, _ZNSt3__17codecvtIcc11__mbstate_tE2idE_nid_postfix));
    RequireThrows<std::runtime_error>([&] { buffer->vtable->imbue(buffer, &combined.value); });
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestNames();
    TestFacets();
    TestGlobal();
    TestStandardOutput();
    std::puts("libc++ named locale tests passed");
    return 0;
}
