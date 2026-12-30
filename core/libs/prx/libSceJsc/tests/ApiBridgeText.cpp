#include "prx/libSceJsc/include/ApiBridgeExports.hpp"

#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string_view>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace Jsc::WtfAbi;

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Jsc text bridge check failed at line %d\n", line);
        std::exit(1);
    }
}

#define Require(value) Check((value), __LINE__)

unsigned urlCalls = 0;
unsigned indentCalls = 0;
unsigned numberCalls = 0;
unsigned constructCalls = 0;
unsigned passwordCalls = 0;
URL* lastUrl = nullptr;
TextStream* lastStream = nullptr;
int lastIndent = 0;
double lastValue = 0;
URL* lastConstructed = nullptr;
const URL* lastBase = nullptr;
const String* lastRelative = nullptr;
const void* lastEncoding = nullptr;
URL* lastPasswordUrl = nullptr;
StringView lastPassword{};

void RecordUrl(URL* url) {
    ++urlCalls;
    lastUrl = url;
}

void RecordIndent(TextStream* stream, int indent) {
    ++indentCalls;
    lastStream = stream;
    lastIndent = indent;
}

void RecordNumber(TextStream* stream, double value) {
    ++numberCalls;
    lastStream = stream;
    lastValue = value;
}

void RecordConstruct(URL* url, const URL* base, const String* relative, const void* encoding) {
    ++constructCalls;
    lastConstructed = url;
    lastBase = base;
    lastRelative = relative;
    lastEncoding = encoding;
}

void RecordPassword(URL* url, StringView password) {
    ++passwordCalls;
    lastPasswordUrl = url;
    lastPassword = password;
}

template<typename Exception, typename Function>
bool Throws(Function function) {
    try {
        function();
    } catch (const Exception&) {
        return true;
    }
    return false;
}

bool SameUrl(const URL& url, const URL& reference) {
    return std::memcmp(&url, &reference, sizeof(URL)) == 0;
}

struct alignas(8) StreamStorage {
    unsigned char bytes[64];
};

TextStream* Handle(StreamStorage& storage) {
    return reinterpret_cast<TextStream*>(&storage);
}

bool SameStream(const StreamStorage& stream, const StreamStorage& reference) {
    return std::memcmp(&stream, &reference, sizeof(StreamStorage)) == 0;
}

struct alignas(8) StringStorage {
    unsigned char bytes[8];
};

const String* Handle(const StringStorage& storage) {
    return reinterpret_cast<const String*>(&storage);
}

struct Calls {
    unsigned url = urlCalls;
    unsigned indent = indentCalls;
    unsigned number = numberCalls;
    unsigned construct = constructCalls;
    unsigned password = passwordCalls;

    bool Unchanged() const {
        return url == urlCalls && indent == indentCalls && number == numberCalls && construct == constructCalls
            && password == passwordCalls;
    }
};

void RequireUnbridged() {
    URL url{};
    url.bits = URLValidBit;
    url.queryEnd = 3;
    const URL urlBefore = url;
    StreamStorage stream{};
    stream.bytes[44] = 4;
    const StreamStorage streamBefore = stream;
    const FormatNumberRespectingIntegers number{1.5};
    URL constructed{};
    constructed.queryEnd = 9;
    const URL constructedBefore = constructed;
    const StringStorage relative{};
    const char password[] = "pw";
    const Calls calls{};

    Require(Throws<std::runtime_error>([&] { _ZN3WTF3URL24removeFragmentIdentifierEv(&url); }));
    Require(Throws<std::runtime_error>([&] { _ZN3WTF11writeIndentERNS_10TextStreamEi(Handle(stream), 2); }));
    Require(Throws<std::runtime_error>([&] { _ZN3WTF10TextStreamlsERKNS0_30FormatNumberRespectingIntegersE(Handle(stream), &number); }));
    Require(Throws<std::runtime_error>([&] {
        _ZN3WTF3URLC1ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&constructed, &url, Handle(relative), nullptr);
    }));
    Require(Throws<std::runtime_error>([&] { _ZN3WTF3URL11setPasswordENS_10StringViewE(&url, StringView{password, 2, true}); }));
    Require(SameUrl(url, urlBefore) && SameStream(stream, streamBefore) && SameUrl(constructed, constructedBefore));
    Require(calls.Unchanged());
}

void RequireNullArgumentsThrow() {
    StreamStorage stream{};
    const FormatNumberRespectingIntegers number{1.5};
    URL url{};
    const URL base{};
    const StringStorage relative{};
    const Calls calls{};
    Require(Throws<std::invalid_argument>([] { _ZN3WTF3URL24removeFragmentIdentifierEv(nullptr); }));
    Require(Throws<std::invalid_argument>([] { _ZN3WTF11writeIndentERNS_10TextStreamEi(nullptr, 1); }));
    Require(Throws<std::invalid_argument>([&] { _ZN3WTF10TextStreamlsERKNS0_30FormatNumberRespectingIntegersE(nullptr, &number); }));
    Require(Throws<std::invalid_argument>([&] { _ZN3WTF10TextStreamlsERKNS0_30FormatNumberRespectingIntegersE(Handle(stream), nullptr); }));
    Require(Throws<std::invalid_argument>([&] {
        _ZN3WTF3URLC1ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(nullptr, &base, Handle(relative), nullptr);
    }));
    Require(Throws<std::invalid_argument>([&] {
        _ZN3WTF3URLC1ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url, nullptr, Handle(relative), nullptr);
    }));
    Require(Throws<std::invalid_argument>([&] { _ZN3WTF3URLC1ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url, &base, nullptr, nullptr); }));
    Require(Throws<std::invalid_argument>([] { _ZN3WTF3URL11setPasswordENS_10StringViewE(nullptr, StringView{nullptr, 0, true}); }));
    Require(calls.Unchanged());
}

void TestForwarding() {
    URL url{};
    StreamStorage firstStorage{};
    StreamStorage secondStorage{};
    TextStream* const first = Handle(firstStorage);
    TextStream* const second = Handle(secondStorage);

    _ZN3WTF3URL24removeFragmentIdentifierEv(&url);
    Require(urlCalls == 1 && lastUrl == &url && indentCalls == 0 && numberCalls == 0);

    _ZN3WTF11writeIndentERNS_10TextStreamEi(first, 7);
    Require(indentCalls == 1 && lastStream == first && lastIndent == 7);
    _ZN3WTF11writeIndentERNS_10TextStreamEi(second, -3);
    Require(indentCalls == 2 && lastStream == second && lastIndent == -3);
    Require(urlCalls == 1 && numberCalls == 0);

    const FormatNumberRespectingIntegers fraction{2.25};
    Require(_ZN3WTF10TextStreamlsERKNS0_30FormatNumberRespectingIntegersE(first, &fraction) == first);
    Require(numberCalls == 1 && lastStream == first && lastValue == 2.25);
    const FormatNumberRespectingIntegers negativeZero{-0.0};
    Require(_ZN3WTF10TextStreamlsERKNS0_30FormatNumberRespectingIntegersE(second, &negativeZero) == second);
    Require(numberCalls == 2 && lastStream == second && lastValue == 0.0 && std::signbit(lastValue));
    Require(urlCalls == 1 && indentCalls == 2);
}

void TestUrlForwarding() {
    const Calls calls{};
    URL target{};
    target.queryEnd = 77;
    const URL targetBefore = target;
    const URL base{};
    const StringStorage relative{};
    const int encoding = 0;

    _ZN3WTF3URLC1ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&target, &base, Handle(relative), &encoding);
    Require(constructCalls == calls.construct + 1);
    Require(lastConstructed == &target && lastBase == &base && lastRelative == Handle(relative) && lastEncoding == &encoding);
    Require(SameUrl(target, targetBefore));
    _ZN3WTF3URLC1ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&target, &base, Handle(relative), nullptr);
    Require(constructCalls == calls.construct + 2 && lastEncoding == nullptr);

    const char narrow[] = "secret";
    _ZN3WTF3URL11setPasswordENS_10StringViewE(&target, StringView{narrow, 6, true});
    Require(passwordCalls == calls.password + 1 && lastPasswordUrl == &target);
    Require(lastPassword.characters == narrow && lastPassword.length == 6 && lastPassword.is8Bit);
    const char16_t wide[] = {u'p', 0x3b1};
    URL other{};
    _ZN3WTF3URL11setPasswordENS_10StringViewE(&other, StringView{wide, 2, false});
    Require(passwordCalls == calls.password + 2 && lastPasswordUrl == &other);
    Require(lastPassword.characters == wide && lastPassword.length == 2 && !lastPassword.is8Bit);
    _ZN3WTF3URL11setPasswordENS_10StringViewE(&other, StringView{nullptr, 0, true});
    Require(passwordCalls == calls.password + 3 && lastPassword.characters == nullptr && lastPassword.length == 0);
    Require(SameUrl(target, targetBefore));
    Require(urlCalls == calls.url && indentCalls == calls.indent && numberCalls == calls.number);
    Require(constructCalls == calls.construct + 2);
}

template<typename Function>
bool GuestFaults(Function function) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        const std::string_view message = error.what();
        return message.find("faults on") != std::string_view::npos;
    }
    return false;
}

void TestNumberGuestPointerGuards() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t pageSize = info.dwPageSize;
    auto* const pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
    const std::size_t pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* const mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* const pages = static_cast<unsigned char*>(mapped);
    Require(mprotect(pages + pageSize, pageSize, PROT_NONE) == 0);
#endif
    StreamStorage stream{};
    const Calls calls{};
    const auto* const unmapped = reinterpret_cast<const FormatNumberRespectingIntegers*>(static_cast<std::uintptr_t>(0x10));
    errno = 73;
    Require(GuestFaults([&] { _ZN3WTF10TextStreamlsERKNS0_30FormatNumberRespectingIntegersE(Handle(stream), unmapped); }) && errno == 73);
    Require(calls.Unchanged());

    const auto* const straddling = reinterpret_cast<const FormatNumberRespectingIntegers*>(pages + pageSize - 4);
    errno = 73;
    Require(GuestFaults([&] { _ZN3WTF10TextStreamlsERKNS0_30FormatNumberRespectingIntegersE(Handle(stream), straddling); }) && errno == 73);
    Require(calls.Unchanged());

    const FormatNumberRespectingIntegers boundary{6.5};
    std::memcpy(pages + pageSize - sizeof(boundary), &boundary, sizeof(boundary));
    const auto* const exact = reinterpret_cast<const FormatNumberRespectingIntegers*>(pages + pageSize - sizeof(boundary));
    errno = 73;
    Require(_ZN3WTF10TextStreamlsERKNS0_30FormatNumberRespectingIntegersE(Handle(stream), exact) == Handle(stream));
    Require(errno == 73 && numberCalls == calls.number + 1 && lastStream == Handle(stream) && lastValue == 6.5);

#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(mapped, pageSize * 2) == 0);
#endif
}

}

int main() {
    RequireUnbridged();
    RequireNullArgumentsThrow();

    const Jsc::ApiBridge partial{nullptr, nullptr, nullptr};
    RegisterApiBridge_nid_no_patch(&partial);
    RequireUnbridged();
    RequireNullArgumentsThrow();

    const Jsc::ApiBridge full{nullptr, nullptr, nullptr, &RecordUrl, &RecordIndent, &RecordNumber, &RecordConstruct,
        &RecordPassword};
    RegisterApiBridge_nid_no_patch(&full);
    RequireNullArgumentsThrow();
    TestForwarding();
    TestUrlForwarding();
    TestNumberGuestPointerGuards();

    RegisterApiBridge_nid_no_patch(nullptr);
    RequireUnbridged();
    return 0;
}
