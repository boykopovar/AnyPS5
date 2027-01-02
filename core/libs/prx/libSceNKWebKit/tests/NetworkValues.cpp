#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "tests/ProcessParametersFixture.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using NKWebKit::HttpAbi::HTTPHeaderMap;
using NKWebKit::HttpAbi::HTTPHeaderName;
using NKWebKit::NetworkAbi::AuthenticationClient;
using NKWebKit::WebCoreAbi::ResourceErrorType;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::URL;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "network values: check failed at line %d\n", line);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

constexpr std::uint32_t Sdk300 = 0x03000000;
constexpr std::uint32_t Sdk400 = 0x04000000;
constexpr std::uint32_t Sdk550 = 0x05500000;
constexpr std::uint32_t Sdk800 = 0x08000000;
constexpr std::uint32_t Sdk900 = 0x09000000;

std::array<std::byte, 0x60> processParameters{};

void UseSdk(std::uint32_t version) {
    std::memcpy(processParameters.data() + 0x14, &version, sizeof(version));
}

template<typename Operation>
bool ThrowsInvalidArgument(Operation operation) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

struct Memory {
    static constexpr unsigned char Untouched = 0xa5;
    alignas(16) std::array<unsigned char, 640> bytes;

    Memory() {
        bytes.fill(Untouched);
    }

    void* Get() {
        return bytes.data();
    }

    template<typename T>
    T At(std::size_t offset) const {
        T value;
        std::memcpy(&value, bytes.data() + offset, sizeof(value));
        return value;
    }

    template<typename T>
    void Put(std::size_t offset, T value) {
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    }

    String& StringAt(std::size_t offset) {
        return *reinterpret_cast<String*>(bytes.data() + offset);
    }

    bool IsUntouchedFrom(std::size_t offset) const {
        for (; offset < bytes.size(); ++offset)
            if (bytes[offset] != Untouched) return false;
        return true;
    }
};

String Text(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

bool Equals(const StringImpl* string, std::string_view text) {
    return string && string->length == text.size() && (string->hashAndFlags & 4) && !std::memcmp(string->data, text.data(), text.size());
}

bool Equals(const StringImpl* string, std::u16string_view text) {
    return string && string->length == text.size() && !(string->hashAndFlags & 4) && !std::memcmp(string->data, text.data(), text.size() * sizeof(char16_t));
}

bool IsAtom(const StringImpl* string, std::string_view text) {
    return Equals(string, text) && (string->hashAndFlags & 16);
}

URL MakeURL(const String& text) {
    return URL{text.impl, 0x123, 1, 2, 3, 4, 5, 6, 7};
}

bool SameURL(const Memory& memory, std::size_t offset, const URL& url) {
    return !std::memcmp(memory.bytes.data() + offset, &url, sizeof(url));
}

bool IsNaN(const Memory& memory, std::size_t offset) {
    return memory.At<std::uint64_t>(offset) == 0x7ff8000000000000;
}

constexpr std::size_t Absent = 1000;

struct CertificateOffsets {
    std::size_t description;
    std::size_t chain;
    std::size_t key;
    std::size_t password;
    std::size_t size;
};

constexpr CertificateOffsets Certificate610{8, 16, Absent, Absent, 32};
constexpr CertificateOffsets Certificate400{8, 16, 32, 48, 56};
constexpr CertificateOffsets Certificate613{Absent, 8, 24, 40, 48};

struct ResponseOffsets {
    std::uint32_t sdk;
    std::size_t certificateFlag;
    std::size_t certificateValue;
    const CertificateOffsets& certificate;
    std::size_t dates;
    std::size_t size;
    std::size_t status;
    std::size_t nullFlag;
    std::size_t type;
    std::array<unsigned char, 3> defaults;

    std::size_t Range() const { return dates + 32; }
    std::size_t CacheControl() const { return dates + 56; }
    std::size_t Flags() const { return dates + 88; }
};

constexpr ResponseOffsets Response610{Sdk300, 120, 128, Certificate610, 160, 256, 252, 249, 250, {0, 0, 0x20}};
constexpr ResponseOffsets Response400{Sdk400, 120, 128, Certificate400, 184, 280, 276, 273, 274, {0, 0, 0x20}};
constexpr ResponseOffsets Response550{Sdk550, 120, 128, Certificate400, 184, 280, 276, 273, 274, {0, 0, 0x20}};
constexpr ResponseOffsets Response613{Sdk800, 168, 120, Certificate613, 176, 272, 268, 265, 266, {0, 0, 0x20}};
constexpr ResponseOffsets Response616{Sdk900, 168, 120, Certificate613, 184, 280, 176, 178, 274, {0, 0, 0x02}};

HTTPHeaderMap& HeadersAt(Memory& memory, std::size_t offset) {
    return *reinterpret_cast<HTTPHeaderMap*>(memory.bytes.data() + offset);
}

void DestroyHeaders(HTTPHeaderMap& headers) {
    for (unsigned index = 0; index < headers.common.size; ++index) std::destroy_at(headers.common.buffer + index);
    for (unsigned index = 0; index < headers.uncommon.size; ++index) std::destroy_at(headers.uncommon.buffer + index);
    _ZN3WTF8fastFreeEPv(headers.common.buffer);
    _ZN3WTF8fastFreeEPv(headers.uncommon.buffer);
    headers = {};
}

void DestroyResponse(Memory& memory) {
    for (const std::size_t offset : {0, 40, 56, 64, 72}) std::destroy_at(&memory.StringAt(offset));
    DestroyHeaders(HeadersAt(memory, 80));
}

void CheckResponseFlags(const Memory& memory, std::size_t base, const ResponseOffsets& offsets, unsigned char nullFlag) {
    Require(memory.At<unsigned char>(base + offsets.nullFlag) == nullFlag);
    for (std::size_t index = 0; index < offsets.defaults.size(); ++index) {
        const auto offset = offsets.Flags() + index;
        Require(offset == offsets.nullFlag || memory.At<unsigned char>(base + offset) == offsets.defaults[index]);
    }
}

void CheckResponseDefaults(const Memory& memory, std::size_t base, const ResponseOffsets& offsets, unsigned char nullFlag) {
    for (const std::size_t offset : {56, 64, 72, 80, 88, 96, 104, 112}) Require(!memory.At<std::uint64_t>(base + offset) || (offset == 56 && !nullFlag));
    for (std::size_t offset = offsets.dates; offset < offsets.Range(); offset += 8) Require(IsNaN(memory, base + offset));
    Require(!memory.At<std::int64_t>(base + offsets.Range()) && !memory.At<std::int64_t>(base + offsets.Range() + 8));
    Require(memory.At<std::int64_t>(base + offsets.Range() + 16) == std::numeric_limits<std::int64_t>::min());
    for (std::size_t offset = offsets.CacheControl(); offset < offsets.CacheControl() + 24; offset += 8) Require(IsNaN(memory, base + offset));
    Require(!(memory.At<unsigned char>(base + offsets.CacheControl() + 24) & 0x0f));
    CheckResponseFlags(memory, base, offsets, nullFlag);
    Require(!memory.At<std::int16_t>(base + offsets.status));
}

void CheckEmptyCertificate(const Memory& memory, std::size_t offset, std::size_t size) {
    Require(!memory.At<int>(offset));
    for (std::size_t end = offset + size; (offset += 8) < end;) Require(!memory.At<std::uint64_t>(offset));
}

void TestProgramVersions() {
    const auto size = [](std::uint32_t version) {
        UseSdk(version);
        Memory memory;
        _ZN7WebCore20ResourceResponseBaseC1Ev(memory.Get());
        return memory.IsUntouchedFrom(256) ? 256 : memory.IsUntouchedFrom(272) ? 272 : 280;
    };
    for (const std::uint32_t version : {0x01000000u, 0x03200001u, 0x03ffffffu}) Require(size(version) == 256);
    for (const std::uint32_t version : {0u, 0x06000000u, 0x08000041u, 0x08ffffffu}) Require(size(version) == 272);
    for (const std::uint32_t version : {0x04000000u, 0x05500000u, 0x05ffffffu, 0x09000000u, 0x11600005u, 0x13400000u, 0x90000000u}) Require(size(version) == 280);
}

template<typename Construct>
void TestDefaultResponse(const ResponseOffsets& offsets, Construct construct) {
    UseSdk(offsets.sdk);
    Memory memory;
    construct(memory.Get());
    Require(memory.IsUntouchedFrom(offsets.size));
    for (std::size_t offset = 0; offset < 56; offset += 8) Require(!memory.At<std::uint64_t>(offset));
    CheckResponseDefaults(memory, 0, offsets, 1);
    Require(!memory.At<unsigned char>(offsets.certificateFlag));
}

template<typename Construct>
void TestResponseWithValues(const ResponseOffsets& offsets, Construct construct) {
    UseSdk(offsets.sdk);
    const String address = Text("https://example.com/");
    const String mimeType = Text("text/html");
    const String encoding = Text("utf-8");
    const URL url = MakeURL(address);
    const unsigned references = address.impl->refCount;
    Memory memory;
    construct(memory.Get(), &url, &mimeType, 0x123456789ll, &encoding);
    Require(memory.IsUntouchedFrom(offsets.size));
    Require(SameURL(memory, 0, url) && address.impl->refCount == references + 2);
    Require(IsAtom(memory.At<StringImpl*>(40), "text/html") && IsAtom(memory.At<StringImpl*>(56), "utf-8"));
    Require(memory.At<long long>(48) == 0x123456789ll);
    CheckResponseDefaults(memory, 0, offsets, 0);
    Require(memory.At<unsigned char>(offsets.certificateFlag) == 1);
    CheckEmptyCertificate(memory, offsets.certificateValue, offsets.certificate.size);
    DestroyResponse(memory);
    Require(address.impl->refCount == references);

    Require(ThrowsInvalidArgument([&] { construct(nullptr, &url, &mimeType, 0, &encoding); }));
    Require(ThrowsInvalidArgument([&] { construct(memory.Get(), nullptr, &mimeType, 0, &encoding); }));
    Require(ThrowsInvalidArgument([&] { construct(memory.Get(), &url, nullptr, 0, &encoding); }));
    Require(ThrowsInvalidArgument([&] { construct(memory.Get(), &url, &mimeType, 0, nullptr); }));
}

void TestResponseState(const ResponseOffsets& offsets) {
    UseSdk(offsets.sdk);
    Memory memory;
    void* const self = memory.Get();
    _ZN7WebCore20ResourceResponseBaseC2Ev(self);
    const auto flags = offsets.Flags();
    const auto resetFlags = [&] {
        memory.Put<unsigned char>(flags, 0xff);
        memory.Put<unsigned char>(offsets.nullFlag, 0x7f);
    };
    const auto onlyNullWasCleared = [&] {
        return memory.At<unsigned char>(flags) == 0xff && memory.At<unsigned char>(offsets.nullFlag) == 0x7e;
    };
    const bool sharesByte = offsets.sdk != Sdk900;
    const auto putSourceAndType = [&](unsigned source, unsigned type) {
        if (sharesByte) {
            memory.Put(offsets.type, static_cast<unsigned char>(0x80 | (type << 4) | source));
        } else {
            memory.Put(flags + 1, static_cast<unsigned char>(0xc3 | (source << 2)));
            memory.Put(offsets.type, static_cast<unsigned char>(0xf8 | type));
        }
    };
    const auto hasSourceAndType = [&](unsigned source, unsigned type) {
        if (sharesByte) return memory.At<unsigned char>(offsets.type) == (0x80 | (type << 4) | source);
        return memory.At<unsigned char>(flags + 1) == (0xc3 | (source << 2)) && memory.At<unsigned char>(offsets.type) == (0xf8 | type);
    };

    for (int code = -70000; code <= 70000; code += code >= 180 && code < 320 ? 1 : 10) {
        resetFlags();
        _ZN7WebCore20ResourceResponseBase17setHTTPStatusCodeEi(self, code);
        const int expected = static_cast<std::int16_t>(code);
        Require(onlyNullWasCleared() && memory.At<std::int16_t>(offsets.status) == expected);
        Require(_ZNK7WebCore20ResourceResponseBase14httpStatusCodeEv(self) == expected);
        Require(_ZNK7WebCore20ResourceResponseBase12isSuccessfulEv(self) == (expected / 100 == 2));
        const bool redirects = (expected >= 301 && expected <= 303) || expected == 307 || expected == 308;
        Require(_ZNK7WebCore20ResourceResponseBase13isRedirectionEv(self) == redirects);
    }

    for (unsigned source = 0; source < 16; ++source) {
        for (unsigned type = 0; type < 8; ++type) {
            resetFlags();
            putSourceAndType(source, 7 - type);
            _ZN7WebCore20ResourceResponseBase7setTypeENS0_4TypeE(self, static_cast<std::uint8_t>(type));
            Require(onlyNullWasCleared() && hasSourceAndType(source, type));
            Require(_ZNK7WebCore20ResourceResponseBase6sourceEv(self) == source);
        }
    }

    resetFlags();
    memory.Put(offsets.type, static_cast<unsigned char>(0));
    _ZN7WebCore20ResourceResponseBase7setTypeENS0_4TypeE(self, 0xff);
    Require(memory.At<unsigned char>(offsets.type) == (sharesByte ? 0x70 : 0x07));

    resetFlags();
    _ZN7WebCore20ResourceResponseBase24setExpectedContentLengthEx(self, -5);
    Require(onlyNullWasCleared() && memory.At<long long>(48) == -5);

    const String first = Text("http://a/");
    const String second = Text("http://b/");
    const unsigned references = first.impl->refCount;
    resetFlags();
    for (const auto* text : {&first, &second}) {
        const URL url = MakeURL(*text);
        _ZN7WebCore20ResourceResponseBase6setURLERKN3WTF3URLE(self, &url);
        Require(onlyNullWasCleared() && SameURL(memory, 0, url));
    }
    Require(first.impl->refCount == references && second.impl->refCount == references + 2);
    _ZN7WebCore20ResourceResponseBase6setURLERKN3WTF3URLE(self, static_cast<const URL*>(self));
    Require(memory.At<StringImpl*>(0) == second.impl && second.impl->refCount == references + 2);
    Require(memory.IsUntouchedFrom(offsets.size));
    DestroyResponse(memory);

    const URL url{};
    Require(ThrowsInvalidArgument([&] { _ZN7WebCore20ResourceResponseBase6setURLERKN3WTF3URLE(nullptr, &url); }));
    Require(ThrowsInvalidArgument([&] { _ZN7WebCore20ResourceResponseBase6setURLERKN3WTF3URLE(self, nullptr); }));
    Require(ThrowsInvalidArgument([] { _ZN7WebCore20ResourceResponseBase24setExpectedContentLengthEx(nullptr, 0); }));
    Require(ThrowsInvalidArgument([] { _ZN7WebCore20ResourceResponseBase17setHTTPStatusCodeEi(nullptr, 0); }));
    Require(ThrowsInvalidArgument([] { _ZN7WebCore20ResourceResponseBase7setTypeENS0_4TypeE(nullptr, 0); }));
    Require(ThrowsInvalidArgument([] { _ZNK7WebCore20ResourceResponseBase14httpStatusCodeEv(nullptr); }));
    Require(ThrowsInvalidArgument([] { _ZNK7WebCore20ResourceResponseBase12isSuccessfulEv(nullptr); }));
    Require(ThrowsInvalidArgument([] { _ZNK7WebCore20ResourceResponseBase13isRedirectionEv(nullptr); }));
    Require(ThrowsInvalidArgument([] { _ZNK7WebCore20ResourceResponseBase6sourceEv(nullptr); }));
}

void TestSyntheticRedirect(const ResponseOffsets& offsets) {
    UseSdk(offsets.sdk);
    const String from = Text("http://a/");
    const String to = Text("https://a/");
    const URL fromURL = MakeURL(from);
    const URL toURL = MakeURL(to);
    const unsigned references = from.impl->refCount;
    Memory memory;
    Require(_ZN7WebCore20ResourceResponseBase25syntheticRedirectResponseERKN3WTF3URLES4_(memory.Get(), &fromURL, &toURL) == memory.Get());
    Require(memory.IsUntouchedFrom(offsets.size));
    Require(SameURL(memory, 0, fromURL) && from.impl->refCount == references + 2 && to.impl->refCount == references + 2);
    Require(!memory.At<std::uint64_t>(40) && !memory.At<std::uint64_t>(48) && !memory.At<std::uint64_t>(56) && !memory.At<std::uint64_t>(64));
    Require(IsAtom(memory.At<StringImpl*>(72), "HTTP/1.1"));
    const auto& headers = HeadersAt(memory, 80);
    Require(headers.common.size == 2 && !headers.uncommon.size);
    Require(headers.common.buffer[0].key == HTTPHeaderName::Location && headers.common.buffer[0].value.impl == to.impl);
    Require(headers.common.buffer[1].key == HTTPHeaderName::CacheControl && Equals(headers.common.buffer[1].value.impl, "no-store"));
    Require(memory.At<std::int16_t>(offsets.status) == 302);
    CheckResponseFlags(memory, 0, offsets, 0);
    Require(!memory.At<unsigned char>(offsets.certificateFlag) && !memory.At<std::uint64_t>(112));
    DestroyResponse(memory);
    Require(from.impl->refCount == references && to.impl->refCount == references);

    Require(ThrowsInvalidArgument([&] { _ZN7WebCore20ResourceResponseBase25syntheticRedirectResponseERKN3WTF3URLES4_(nullptr, &fromURL, &toURL); }));
    Require(ThrowsInvalidArgument([&] { _ZN7WebCore20ResourceResponseBase25syntheticRedirectResponseERKN3WTF3URLES4_(memory.Get(), nullptr, &toURL); }));
    Require(ThrowsInvalidArgument([&] { _ZN7WebCore20ResourceResponseBase25syntheticRedirectResponseERKN3WTF3URLES4_(memory.Get(), &fromURL, nullptr); }));
}

void TestSetters(const ResponseOffsets& offsets) {
    UseSdk(offsets.sdk);
    const String empty(NKWebKit::WtfAbi::EmptyStringImpl());
    const String null;
    const struct {
        void(APS5_VABI* set)(void*, const String*);
        std::string_view text;
        std::size_t offset;
        bool clearsNull;
    } setters[] = {
        {_ZN7WebCore20ResourceResponseBase11setMimeTypeERKN3WTF6StringE, "Mime", 40, true},
        {_ZN7WebCore20ResourceResponseBase19setTextEncodingNameERKN3WTF6StringE, "Encoding", 56, true},
        {_ZN7WebCore20ResourceResponseBase17setHTTPStatusTextERKN3WTF6StringE, "Status", 64, false},
        {_ZN7WebCore20ResourceResponseBase14setHTTPVersionERKN3WTF6StringE, "Version", 72, false},
    };
    for (const auto& setter : setters) {
        const String value = Text(setter.text);
        Memory memory;
        _ZN7WebCore16ResourceResponseC1Ev(memory.Get());
        memory.Put<unsigned char>(offsets.nullFlag, 0xff);
        setter.set(memory.Get(), &value);
        Require(IsAtom(memory.At<StringImpl*>(setter.offset), setter.text));
        Require(memory.At<unsigned char>(offsets.nullFlag) == (setter.clearsNull ? 0xfe : 0xff));
        for (const auto& other : setters) Require(other.offset == setter.offset || !memory.At<std::uint64_t>(other.offset));
        setter.set(memory.Get(), &empty);
        Require(memory.At<StringImpl*>(setter.offset) && !memory.At<StringImpl*>(setter.offset)->length);
        setter.set(memory.Get(), &null);
        Require(!memory.At<std::uint64_t>(setter.offset) && memory.IsUntouchedFrom(offsets.size));
        Require(ThrowsInvalidArgument([&] { setter.set(nullptr, &value); }));
        Require(ThrowsInvalidArgument([&] { setter.set(memory.Get(), nullptr); }));
    }

    Memory memory;
    void* const self = memory.Get();
    _ZN7WebCore16ResourceResponseC2Ev(self);
    _ZNK7WebCore20ResourceResponseBase22includeCertificateInfoEv(self);
    Require(memory.At<unsigned char>(offsets.certificateFlag) == 1 && memory.At<unsigned char>(offsets.nullFlag) == 1);
    CheckEmptyCertificate(memory, offsets.certificateValue, offsets.certificate.size);
    memory.Put(offsets.certificateValue, 17);
    _ZNK7WebCore20ResourceResponseBase22includeCertificateInfoEv(self);
    Require(memory.At<int>(offsets.certificateValue) == 17);
    Require(ThrowsInvalidArgument([] { _ZNK7WebCore20ResourceResponseBase22includeCertificateInfoEv(nullptr); }));

    Require(!_ZNK7WebCore16ResourceResponse13cfURLResponseEv(self));
    Require(ThrowsInvalidArgument([] { _ZNK7WebCore16ResourceResponse13cfURLResponseEv(nullptr); }));
    Require(!_ZNK7WebCore16ResourceResponse25platformSuggestedFilenameEv(self).impl);
    UpdateCommonHeader_nid_no_patch(HeadersAt(memory, 80), HTTPHeaderName::ContentDisposition, Text("attachment; filename=\"a b.txt\""), false);
    Require(Equals(_ZNK7WebCore16ResourceResponse25platformSuggestedFilenameEv(self).impl, "a b.txt"));
    UpdateCommonHeader_nid_no_patch(HeadersAt(memory, 80), HTTPHeaderName::ContentDisposition, Text("attachment; filename=\xc3\xa9"), false);
    const String filename = _ZNK7WebCore16ResourceResponse25platformSuggestedFilenameEv(self);
    Require(offsets.sdk == Sdk900 ? Equals(filename.impl, u"\u00e9") : Equals(filename.impl, "\xc3\xa9"));
    Require(memory.IsUntouchedFrom(offsets.size));
    _ZN7WebCore16ResourceResponseD1Ev(self);
}

struct Bytes {
    unsigned char* buffer;
    unsigned capacity;
    unsigned size;
};

Bytes MakeBytes(std::string_view text, unsigned capacity) {
    Bytes bytes{static_cast<unsigned char*>(_ZN3WTF10fastMallocEm(capacity)), capacity, static_cast<unsigned>(text.size())};
    std::memcpy(bytes.buffer, text.data(), text.size());
    return bytes;
}

struct Chain {
    Bytes* buffer;
    unsigned capacity;
    unsigned size;
};

Chain MakeChain(std::initializer_list<std::string_view> certificates, unsigned capacity) {
    Chain chain{static_cast<Bytes*>(_ZN3WTF10fastMallocEm(capacity * sizeof(Bytes))), capacity, static_cast<unsigned>(certificates.size())};
    auto* target = chain.buffer;
    for (const auto certificate : certificates) *target++ = MakeBytes(certificate, static_cast<unsigned>(certificate.size()) + 5);
    return chain;
}

void DestroyChain(Chain chain) {
    for (unsigned index = 0; index < chain.size; ++index) _ZN3WTF8fastFreeEPv(chain.buffer[index].buffer);
    _ZN3WTF8fastFreeEPv(chain.buffer);
}

bool Contains(const Bytes& bytes, std::string_view text) {
    return bytes.size == text.size() && (text.empty() || !std::memcmp(bytes.buffer, text.data(), text.size()));
}

bool KeepsCapacity(std::uint32_t sdk) {
    return sdk < 0x06000000;
}

unsigned char* Allocate(std::size_t size) {
    auto* const memory = static_cast<unsigned char*>(_ZN3WTF10fastMallocEm(size));
    std::memset(memory, 0, size);
    return memory;
}

struct Metrics {
    static constexpr unsigned StringCount = 6;
    unsigned char* data;

    Metrics(std::uint32_t sdk, const String& text) {
        const bool legacy = KeepsCapacity(sdk);
        const std::size_t inspector = sdk == Sdk900 ? 128 : 120;
        data = Allocate(legacy ? 208 : inspector + 8);
        std::construct_at(reinterpret_cast<std::atomic<unsigned>*>(data), 1u);
        auto* details = data;
        if (legacy) {
            for (const std::size_t offset : {80, 96, 104, 112, 120}) std::construct_at(reinterpret_cast<String*>(data + offset), text);
        } else {
            std::construct_at(reinterpret_cast<String*>(data + inspector - 32), text);
            details = Allocate(sdk == Sdk900 ? 104 : 96);
            std::memcpy(data + inspector, &details, sizeof(details));
            std::construct_at(reinterpret_cast<unsigned*>(details), 1u);
            for (const std::size_t offset : {8, 16, 24, 32}) std::construct_at(reinterpret_cast<String*>(details + offset), text);
        }
        UpdateCommonHeader_nid_no_patch(*reinterpret_cast<HTTPHeaderMap*>(details + (legacy ? 136 : 40)), HTTPHeaderName::Accept, text, false);
    }

    unsigned References() const {
        return reinterpret_cast<const std::atomic<unsigned>*>(data)->load();
    }
};

struct FilledCertificate {
    static void Fill(Memory& memory, std::size_t base, const CertificateOffsets& offsets, const String& text) {
        memory.Put(base, 20);
        if (offsets.description != Absent) memory.StringAt(base + offsets.description) = text;
        memory.Put(base + offsets.chain, MakeChain({"first", "", "third"}, 7));
        if (offsets.key == Absent) return;
        memory.Put(base + offsets.key, MakeBytes("key", 6));
        memory.StringAt(base + offsets.password) = text;
    }

    static unsigned StringCount(const CertificateOffsets& offsets) {
        return (offsets.description != Absent) + (offsets.password != Absent);
    }

    static void CheckEqual(const Memory& memory, std::size_t base, const Memory& original, std::size_t originalBase, const CertificateOffsets& offsets, const String& text, bool constructed, bool keepsCapacity) {
        const auto capacity = [&](unsigned size, unsigned full) { return constructed && keepsCapacity ? full : size; };
        Require(memory.At<int>(base) == 20);
        if (offsets.description != Absent) Require(memory.At<StringImpl*>(base + offsets.description) == text.impl);
        const auto chain = memory.At<Chain>(base + offsets.chain);
        const auto from = original.At<Chain>(originalBase + offsets.chain);
        Require(chain.buffer != from.buffer && chain.size == 3 && chain.buffer[0].buffer != from.buffer[0].buffer);
        Require(Contains(chain.buffer[0], "first") && Contains(chain.buffer[1], "") && Contains(chain.buffer[2], "third"));
        if (constructed) Require(chain.capacity == capacity(3, 7) && chain.buffer[0].capacity == capacity(5, 10) && chain.buffer[1].capacity == capacity(0, 5));
        if (offsets.key == Absent) return;
        const auto key = memory.At<Bytes>(base + offsets.key);
        Require(Contains(key, "key") && key.buffer != original.At<Bytes>(originalBase + offsets.key).buffer);
        if (constructed) Require(key.capacity == capacity(3, 6));
        Require(memory.At<StringImpl*>(base + offsets.password) == text.impl);
    }
};

struct FilledResponse {
    const ResponseOffsets& offsets;
    String text = Text("shared");
    unsigned references = text.impl->refCount;
    Metrics metrics{offsets.sdk, text};
    unsigned char* metricsData = metrics.data;

    explicit FilledResponse(const ResponseOffsets& response) : offsets(response) {}

    unsigned StringCount() const {
        return 4 + FilledCertificate::StringCount(offsets.certificate);
    }

    void Fill(Memory& memory, std::size_t base) const {
        memory.StringAt(base) = text;
        memory.Put<std::array<unsigned, 8>>(base + 8, {11, 12, 13, 14, 15, 16, 17, 18});
        memory.Put(base + 48, 4711ll);
        memory.StringAt(base + 56) = text;
        auto& headers = HeadersAt(memory, base + 80);
        UpdateCommonHeader_nid_no_patch(headers, HTTPHeaderName::Accept, text, false);
        const String name = Text("X-Uncommon");
        _ZN7WebCore13HTTPHeaderMap3setERKN3WTF6StringES4_(&headers, name, text);
        ++*reinterpret_cast<std::atomic<unsigned>*>(metricsData);
        memory.Put(base + 112, metricsData);
        memory.Put<unsigned char>(base + offsets.certificateFlag, 1);
        std::memset(memory.bytes.data() + base + offsets.certificateValue, 0, offsets.certificate.size);
        FilledCertificate::Fill(memory, base + offsets.certificateValue, offsets.certificate, text);
        for (std::size_t offset = offsets.dates; offset < offsets.CacheControl() + 24; offset += 8) memory.Put(base + offset, static_cast<double>(offset));
        memory.Put<unsigned char>(base + offsets.CacheControl() + 24, 0x05);
        memory.Put<std::array<unsigned char, 3>>(base + offsets.Flags(), {0x81, 0x70, 0x43});
        memory.Put<unsigned char>(base + offsets.nullFlag, 0x70);
        memory.Put<std::int16_t>(base + offsets.status, 404);
    }

    void CheckEqual(Memory& memory, std::size_t base, Memory& original, std::size_t originalBase, bool constructed) const {
        for (const std::size_t offset : {0, 8, 16, 24, 32, 40, 48, 56, 64, 72, 112}) Require(memory.At<std::uint64_t>(base + offset) == original.At<std::uint64_t>(originalBase + offset));
        const auto& headers = HeadersAt(memory, base + 80);
        const auto& from = HeadersAt(original, originalBase + 80);
        Require(headers.common.size == 1 && headers.common.buffer != from.common.buffer && headers.common.buffer[0].key == HTTPHeaderName::Accept && headers.common.buffer[0].value.impl == text.impl);
        Require(headers.uncommon.size == 1 && headers.uncommon.buffer != from.uncommon.buffer && headers.uncommon.buffer[0].key.impl == from.uncommon.buffer[0].key.impl && headers.uncommon.buffer[0].value.impl == text.impl);
        const bool keepsCapacity = KeepsCapacity(offsets.sdk);
        if (constructed) Require(headers.common.capacity == (keepsCapacity ? from.common.capacity : 1) && headers.uncommon.capacity == (keepsCapacity ? from.uncommon.capacity : 1));
        Require(memory.At<unsigned char>(base + offsets.certificateFlag) == 1);
        FilledCertificate::CheckEqual(memory, base + offsets.certificateValue, original, originalBase + offsets.certificateValue, offsets.certificate, text, constructed, keepsCapacity);
        Require(!std::memcmp(memory.bytes.data() + base + offsets.dates, original.bytes.data() + originalBase + offsets.dates, 88));
        Require((memory.At<unsigned char>(base + offsets.CacheControl() + 24) & 0x0f) == 0x05);
        for (const std::size_t offset : {offsets.Flags(), offsets.Flags() + 1, offsets.Flags() + 2, offsets.nullFlag, offsets.type})
            Require(memory.At<unsigned char>(base + offset) == original.At<unsigned char>(originalBase + offset));
        Require(memory.At<std::int16_t>(base + offsets.status) == 404);
    }

    void CheckReleased() {
        Require(metrics.References() == 1);
        Require(text.impl->refCount == references + 2 * Metrics::StringCount);
        Memory memory;
        _ZN7WebCore16ResourceResponseC1Ev(memory.Get());
        memory.Put(112, metricsData);
        _ZN7WebCore16ResourceResponseD2Ev(memory.Get());
        Require(text.impl->refCount == references);
    }
};

void TestCopies(const ResponseOffsets& offsets) {
    UseSdk(offsets.sdk);
    const std::size_t chainOffset = offsets.certificateValue + offsets.certificate.chain;
    const bool keepsCapacity = KeepsCapacity(offsets.sdk);
    FilledResponse filled(offsets);
    const unsigned stringCount = 2 * filled.StringCount();
    Memory original;
    _ZN7WebCore16ResourceResponseC1Ev(original.Get());
    filled.Fill(original, 0);
    for (const auto copyConstruct : {_ZN7WebCore16ResourceResponseC1ERKS0_, _ZN7WebCore16ResourceResponseC2ERKS0_}) {
        const unsigned before = filled.text.impl->refCount;
        Memory copy;
        copyConstruct(copy.Get(), original.Get());
        Require(copy.IsUntouchedFrom(offsets.size));
        filled.CheckEqual(copy, 0, original, 0, true);
        Require(filled.metrics.References() == 3 && filled.text.impl->refCount == before + stringCount);
        _ZN7WebCore16ResourceResponseD1Ev(copy.Get());
        Require(filled.metrics.References() == 2 && filled.text.impl->refCount == before);
    }

    Memory assigned;
    _ZN7WebCore16ResourceResponseC1Ev(assigned.Get());
    const unsigned before = filled.text.impl->refCount;
    Require(_ZN7WebCore16ResourceResponseaSERKS0_(assigned.Get(), original.Get()) == assigned.Get());
    filled.CheckEqual(assigned, 0, original, 0, false);
    const auto chain = assigned.At<Chain>(chainOffset);
    Require(chain.capacity == (keepsCapacity ? 7 : 3));
    Require(HeadersAt(assigned, 80).common.capacity == 1);

    _ZN7WebCore16ResourceResponseaSERKS0_(assigned.Get(), assigned.Get());
    filled.CheckEqual(assigned, 0, original, 0, false);
    Require(filled.metrics.References() == 3 && filled.text.impl->refCount == before + stringCount);

    DestroyChain(original.At<Chain>(chainOffset));
    original.Put(chainOffset, MakeChain({"1", "22"}, 2));
    _ZN7WebCore16ResourceResponseaSERKS0_(assigned.Get(), original.Get());
    auto reused = assigned.At<Chain>(chainOffset);
    Require(reused.buffer == chain.buffer && reused.capacity == chain.capacity && reused.size == 2);
    Require(Contains(reused.buffer[0], "1") && reused.buffer[0].capacity == (keepsCapacity ? 10 : 5));
    Require(Contains(reused.buffer[1], "22") && reused.buffer[1].capacity == (keepsCapacity ? 5 : 2));

    DestroyChain(original.At<Chain>(chainOffset));
    original.Put(chainOffset, MakeChain({"1", "22", "3", "4", "5", "6", "7", "a longer certificate"}, 12));
    _ZN7WebCore16ResourceResponseaSERKS0_(assigned.Get(), original.Get());
    reused = assigned.At<Chain>(chainOffset);
    Require(reused.capacity == 8 && reused.size == 8 && Contains(reused.buffer[7], "a longer certificate"));

    Memory empty;
    _ZN7WebCore16ResourceResponseC1Ev(empty.Get());
    _ZN7WebCore16ResourceResponseaSERKS0_(assigned.Get(), empty.Get());
    Require(HeadersAt(assigned, 80).common.capacity == 1 && !HeadersAt(assigned, 80).common.size && !HeadersAt(assigned, 80).uncommon.size);
    DestroyHeaders(HeadersAt(assigned, 80));
    CheckResponseDefaults(assigned, 0, offsets, 1);
    Require(!assigned.At<unsigned char>(offsets.certificateFlag) && filled.text.impl->refCount == before && filled.metrics.References() == 2);

    original.Put(chainOffset + 12, 13u);
    Require(ThrowsInvalidArgument([&] { _ZN7WebCore16ResourceResponseC1ERKS0_(assigned.Get(), original.Get()); }));
    original.Put(chainOffset + 12, 8u);
    Require(filled.text.impl->refCount == before && filled.metrics.References() == 2);
    _ZN7WebCore16ResourceResponseD1Ev(original.Get());
    filled.CheckReleased();

    Require(ThrowsInvalidArgument([] { _ZN7WebCore16ResourceResponseC1Ev(nullptr); }));
    Require(ThrowsInvalidArgument([] { _ZN7WebCore16ResourceResponseD1Ev(nullptr); }));
    Require(ThrowsInvalidArgument([&] { _ZN7WebCore16ResourceResponseC1ERKS0_(nullptr, empty.Get()); }));
    Require(ThrowsInvalidArgument([&] { _ZN7WebCore16ResourceResponseC1ERKS0_(assigned.Get(), nullptr); }));
    Require(ThrowsInvalidArgument([&] { _ZN7WebCore16ResourceResponseaSERKS0_(nullptr, empty.Get()); }));
    Require(ThrowsInvalidArgument([&] { _ZN7WebCore16ResourceResponseaSERKS0_(empty.Get(), nullptr); }));
}

struct ErrorOffsets {
    std::uint32_t sdk;
    std::size_t sslErrors;
    std::size_t tlsError;
    std::size_t tlsDescription;
    std::size_t flags;
    std::size_t size;
};

constexpr ErrorOffsets Error610{Sdk300, 80, 64, 72, Absent, 88};
constexpr ErrorOffsets Error400{Sdk400, 80, 64, 72, 84, 88};
constexpr ErrorOffsets Error613{Sdk800, 64, 68, 72, Absent, 80};
constexpr ErrorOffsets Error616{Sdk900, Absent, 64, 72, Absent, 80};

void DestroyError(Memory& memory, const ErrorOffsets& offsets) {
    for (const std::size_t offset : {std::size_t{0}, std::size_t{8}, std::size_t{48}, offsets.tlsDescription}) std::destroy_at(&memory.StringAt(offset));
}

void TestErrors(const ErrorOffsets& offsets) {
    UseSdk(offsets.sdk);
    const bool hasSslErrors = offsets.sslErrors != Absent;
    const bool hasFlags = offsets.flags != Absent;
    Memory source;
    source.bytes.fill(0);
    const String domain = Text("domain");
    const String address = Text("http://address/");
    const String description = Text("description");
    const String tlsDescription = Text("certificate");
    source.StringAt(0) = domain;
    source.StringAt(8) = address;
    source.Put<std::array<unsigned, 8>>(16, {1, 2, 3, 4, 5, 6, 7, 8});
    source.StringAt(48) = description;
    source.Put(56, -7);
    source.Put(60, ResourceErrorType::Timeout);
    source.Put<unsigned char>(61, 1);
    if (hasSslErrors) source.Put(offsets.sslErrors, 0x80000001u);
    if (hasFlags) source.Put<std::array<unsigned char, 2>>(offsets.flags, {1, 0});
    source.Put(offsets.tlsError, 19);
    source.StringAt(offsets.tlsDescription) = tlsDescription;

    Memory copy;
    Require(_ZNK7WebCore17ResourceErrorBase12isolatedCopyEv(copy.Get(), source.Get()) == copy.Get());
    Require(copy.IsUntouchedFrom(offsets.size));
    const std::pair<std::size_t, std::string_view> strings[] = {{0, "domain"}, {8, "http://address/"}, {48, "description"}, {offsets.tlsDescription, "certificate"}};
    for (const auto& [offset, text] : strings) {
        const auto* impl = copy.At<StringImpl*>(offset);
        Require(Equals(impl, text) && impl != source.At<StringImpl*>(offset) && impl->refCount == 2);
    }
    Require((copy.At<std::array<unsigned, 8>>(16) == std::array<unsigned, 8>{1, 2, 3, 4, 5, 6, 7, 8}));
    Require(copy.At<int>(56) == -7 && copy.At<ResourceErrorType>(60) == ResourceErrorType::Timeout);
    Require((!hasSslErrors || copy.At<unsigned>(offsets.sslErrors) == 0x80000001u) && copy.At<int>(offsets.tlsError) == 19);
    if (offsets.size == 80) Require(!copy.At<unsigned char>(61));
    if (hasFlags) {
        Require((copy.At<std::array<unsigned char, 2>>(offsets.flags) == std::array<unsigned char, 2>{1, 0}));
        source.Put<std::array<unsigned char, 2>>(offsets.flags, {0, 1});
        DestroyError(copy, offsets);
        _ZNK7WebCore17ResourceErrorBase12isolatedCopyEv(copy.Get(), source.Get());
        Require((copy.At<std::array<unsigned char, 2>>(offsets.flags) == std::array<unsigned char, 2>{0, 1}));
    }

    copy.Put<unsigned char>(61, 1);
    _ZN7WebCore17ResourceErrorBase7setTypeENS0_4TypeE(static_cast<NKWebKit::NetworkAbi::ResourceError*>(copy.Get()), ResourceErrorType::AccessControl);
    Require(copy.At<int>(56) == -7 && copy.At<unsigned char>(60) == 2 && copy.At<unsigned char>(61) == 1 && copy.At<int>(offsets.tlsError) == 19);
    DestroyError(copy, offsets);
    DestroyError(source, offsets);

    Memory badResponse;
    Require(_ZN7WebCore23SynchronousLoaderClient24platformBadResponseErrorEv(badResponse.Get()) == badResponse.Get());
    Require(badResponse.IsUntouchedFrom(offsets.size));
    const bool isEmpty = offsets.sdk == Sdk900;
    Require(isEmpty ? !badResponse.At<StringImpl*>(0) && !badResponse.At<StringImpl*>(48) : Equals(badResponse.At<StringImpl*>(0), "CURL") && Equals(badResponse.At<StringImpl*>(48), "Bad Server Response"));
    for (std::size_t offset = 8; offset < 48; offset += 8) Require(!badResponse.At<std::uint64_t>(offset));
    Require(!badResponse.At<int>(56) && badResponse.At<ResourceErrorType>(60) == (isEmpty ? ResourceErrorType::Null : ResourceErrorType::General));
    Require((!hasSslErrors || !badResponse.At<int>(offsets.sslErrors)) && !badResponse.At<int>(offsets.tlsError) && !badResponse.At<std::uint64_t>(offsets.tlsDescription));
    if (offsets.size == 80) Require(!badResponse.At<unsigned char>(61));
    if (hasFlags) Require(!badResponse.At<std::uint16_t>(offsets.flags));
    DestroyError(badResponse, offsets);

    Require(ThrowsInvalidArgument([&] { _ZNK7WebCore17ResourceErrorBase12isolatedCopyEv(copy.Get(), nullptr); }));
    Require(ThrowsInvalidArgument([&] { _ZNK7WebCore17ResourceErrorBase12isolatedCopyEv(nullptr, badResponse.Get()); }));
    Require(ThrowsInvalidArgument([] { _ZN7WebCore17ResourceErrorBase7setTypeENS0_4TypeE(nullptr, ResourceErrorType::Null); }));
    Require(ThrowsInvalidArgument([] { _ZN7WebCore23SynchronousLoaderClient24platformBadResponseErrorEv(nullptr); }));
}

void CheckIsolatedChain(const Memory& copy, std::size_t offset, const Chain& source) {
    const auto chain = copy.At<Chain>(offset);
    Require(chain.size == 3 && chain.capacity == 3 && chain.buffer != source.buffer);
    Require(Contains(chain.buffer[0], "one") && chain.buffer[0].capacity == 3 && chain.buffer[0].buffer != source.buffer[0].buffer);
    Require(!chain.buffer[1].size && !chain.buffer[1].capacity && !chain.buffer[1].buffer);
    Require(Contains(chain.buffer[2], "three") && chain.buffer[2].capacity == 5);
    DestroyChain(chain);
}

void TestCertificates() {
    const Chain source = MakeChain({"one", "", "three"}, 4);

    UseSdk(Sdk300);
    const std::pair<int, std::string_view> errors[] = {{0, "ok"}, {10, "certificate has expired"}, {19, "self signed certificate in certificate chain"}, {100, "unmatched common name"}, {12345, "error number 12345"}};
    for (const auto& [error, text] : errors) {
        Memory info;
        info.Put(0, error);
        info.Put<StringImpl*>(8, nullptr);
        info.Put(16, source);
        Memory copy;
        Require(_ZNK7WebCore15CertificateInfo12isolatedCopyEv(copy.Get(), info.Get()) == copy.Get());
        Require(copy.IsUntouchedFrom(32) && copy.At<int>(0) == error && Equals(copy.At<StringImpl*>(8), text));
        CheckIsolatedChain(copy, 16, source);
        std::destroy_at(&copy.StringAt(8));
    }

    const String password = Text("password");
    const String emptyPassword(NKWebKit::WtfAbi::EmptyStringImpl());
    for (const auto& [sdk, hasKey] : {std::pair{Sdk400, false}, std::pair{Sdk400, true}, std::pair{Sdk800, false}, std::pair{Sdk800, true}, std::pair{Sdk900, false}, std::pair{Sdk900, true}}) {
        UseSdk(sdk);
        const auto& offsets = sdk == Sdk400 ? Certificate400 : Certificate613;
        for (const auto* privateKeyPassword : {static_cast<const String*>(nullptr), &emptyPassword, &password}) {
            const Bytes key = hasKey ? MakeBytes("key", 9) : Bytes{};
            Memory info;
            info.Put(0, 10);
            info.Put(8, password.impl);
            info.Put(offsets.chain, source);
            info.Put(offsets.key, key);
            info.Put(offsets.password, privateKeyPassword ? privateKeyPassword->impl : nullptr);
            Memory copy;
            Require(_ZNK7WebCore15CertificateInfo12isolatedCopyEv(copy.Get(), info.Get()) == copy.Get());
            Require(copy.IsUntouchedFrom(offsets.size));
            const bool copiesKey = hasKey || (sdk != Sdk900 && privateKeyPassword == &password);
            Require(copy.At<int>(0) == (copiesKey && sdk != Sdk900 ? 0 : 10));
            if (offsets.description != Absent) {
                const auto* const description = copy.At<StringImpl*>(offsets.description);
                Require(copiesKey ? !description : Equals(description, "certificate has expired"));
                std::destroy_at(&copy.StringAt(offsets.description));
            }
            CheckIsolatedChain(copy, offsets.chain, source);
            const auto copiedKey = copy.At<Bytes>(offsets.key);
            Require(hasKey ? Contains(copiedKey, "key") && copiedKey.capacity == 3 && copiedKey.buffer != key.buffer : !copiedKey.buffer && !copiedKey.capacity && !copiedKey.size);
            const auto* copiedPassword = copy.At<StringImpl*>(offsets.password);
            if (copiesKey && privateKeyPassword == &password)
                Require(Equals(copiedPassword, "password") && copiedPassword != password.impl);
            else
                Require(!copiedPassword || (copiesKey && privateKeyPassword && !copiedPassword->length));
            std::destroy_at(&copy.StringAt(offsets.password));
            _ZN3WTF8fastFreeEPv(copiedKey.buffer);
            _ZN3WTF8fastFreeEPv(key.buffer);
        }
    }
    DestroyChain(source);

    Memory memory;
    memory.bytes.fill(0);
    for (const auto sdk : {Sdk300, Sdk400, Sdk800, Sdk900}) {
        UseSdk(sdk);
        Require(ThrowsInvalidArgument([&] { _ZNK7WebCore15CertificateInfo12isolatedCopyEv(nullptr, memory.Get()); }));
        Require(ThrowsInvalidArgument([&] { _ZNK7WebCore15CertificateInfo12isolatedCopyEv(memory.Get(), nullptr); }));
    }
}

struct SpaceOffsets {
    std::size_t port;
    std::size_t serverType;
    std::size_t realm;
    std::size_t scheme;
    std::size_t deletedFlag;
    std::size_t certificate;
};

constexpr SpaceOffsets LegacySpace{16, 20, 24, 32, 36, 40};
constexpr SpaceOffsets Space613{24, 28, 16, 29, 30, 32};

struct ChallengeOffsets {
    const ResponseOffsets& response;
    const ErrorOffsets& error;
    const SpaceOffsets& space;
    std::size_t credential;
    std::size_t failureCount;
    std::size_t failureResponse;
    std::size_t errorOffset;
    std::size_t baseSize;
    std::size_t client;
    std::size_t flags;
    std::size_t requestURL;
    std::size_t size;

    bool CredentialHasCertificate() const { return failureCount - credential > 24; }
};

constexpr ChallengeOffsets Challenge610{Response610, Error610, LegacySpace, 72, 96, 104, 360, 448, 448, 456, 464, 504};
constexpr ChallengeOffsets Challenge400{Response400, Error400, LegacySpace, 96, 184, 192, 472, 560, 560, 568, 576, 616};
constexpr ChallengeOffsets Challenge613{Response613, Error613, Space613, 80, 104, 112, 384, 464, 464, 472, 480, 520};
constexpr ChallengeOffsets Challenge616{Response616, Error616, Space613, 80, 104, 112, 392, 472, Absent, 472, 480, 520};

void CheckChallengeDefaults(Memory& memory, const ChallengeOffsets& offsets) {
    const auto& response = offsets.response;
    const auto isEmptyString = [&](std::size_t offset) {
        const auto* string = memory.At<StringImpl*>(offset);
        return string && !string->length;
    };
    Require(memory.At<unsigned char>(0) == 1);
    Require(isEmptyString(8) && isEmptyString(offsets.space.realm));
    Require(!memory.At<int>(offsets.space.port) && memory.At<unsigned char>(offsets.space.serverType) == 1);
    Require(memory.At<unsigned char>(offsets.space.scheme) == 1 && !memory.At<unsigned char>(offsets.space.deletedFlag));
    if (KeepsCapacity(response.sdk)) Require(memory.At<unsigned>(offsets.space.serverType) == 1 && memory.At<unsigned>(offsets.space.scheme) == 1);
    CheckEmptyCertificate(memory, offsets.space.certificate, response.certificate.size);
    Require(isEmptyString(offsets.credential) && isEmptyString(offsets.credential + 8) && !memory.At<unsigned>(offsets.credential + 16));
    Require(!offsets.CredentialHasCertificate() || !memory.At<unsigned char>(offsets.credential + 24));
    Require(!memory.At<unsigned>(offsets.failureCount));
    for (std::size_t offset = 0; offset < 56; offset += 8) Require(!memory.At<std::uint64_t>(offsets.failureResponse + offset));
    CheckResponseDefaults(memory, offsets.failureResponse, response, 1);
    Require(!memory.At<unsigned char>(offsets.failureResponse + response.certificateFlag));
    const std::size_t error = offsets.errorOffset;
    for (std::size_t offset = 0; offset < 56; offset += 8) Require(!memory.At<std::uint64_t>(error + offset));
    Require(!memory.At<int>(error + 56) && !memory.At<unsigned char>(error + 60) && !memory.At<int>(error + offsets.error.tlsError) && !memory.At<std::uint64_t>(error + offsets.error.tlsDescription));
    if (offsets.error.sslErrors != Absent) Require(!memory.At<int>(error + offsets.error.sslErrors));
    if (offsets.error.flags != Absent) Require(!memory.At<std::uint16_t>(error + offsets.error.flags));
    if (!KeepsCapacity(response.sdk)) Require(!memory.At<unsigned char>(error + 61));
}

void CheckChallengeGetters(Memory& memory, const ChallengeOffsets& offsets) {
    const auto isAt = [&](const void* member, std::size_t offset) { return member == memory.bytes.data() + offset; };
    memory.Put(offsets.failureCount, 0x12345678u);
    Require(_ZNK7WebCore27AuthenticationChallengeBase20previousFailureCountEv(memory.Get()) == 0x12345678);
    Require(isAt(_ZNK7WebCore27AuthenticationChallengeBase15protectionSpaceEv(memory.Get()), 8));
    Require(isAt(_ZNK7WebCore27AuthenticationChallengeBase18proposedCredentialEv(memory.Get()), offsets.credential));
    Require(isAt(_ZNK7WebCore27AuthenticationChallengeBase15failureResponseEv(memory.Get()), offsets.failureResponse));
    Require(isAt(_ZNK7WebCore27AuthenticationChallengeBase5errorEv(memory.Get()), offsets.errorOffset));
}

struct Client {
    AuthenticationClient base;
    int references = 1;
};

void APS5_VABI RefClient(AuthenticationClient* client) {
    ++reinterpret_cast<Client*>(client)->references;
}

void APS5_VABI DerefClient(AuthenticationClient* client) {
    --reinterpret_cast<Client*>(client)->references;
}

struct FilledChallenge {
    const ChallengeOffsets& offsets;
    FilledResponse response{offsets.response};
    const String& text = response.text;

    explicit FilledChallenge(const ChallengeOffsets& challenge) : offsets(challenge) {}

    std::vector<std::size_t> Strings() const {
        const std::size_t error = offsets.errorOffset;
        return {8, offsets.space.realm, offsets.credential, offsets.credential + 8, error, error + 8, error + 48, error + offsets.error.tlsDescription, offsets.requestURL};
    }

    std::vector<std::size_t> Certificates() const {
        if (offsets.CredentialHasCertificate()) return {offsets.space.certificate, offsets.credential + 32};
        return {offsets.space.certificate};
    }

    unsigned StringCount() const {
        return static_cast<unsigned>(Strings().size() + Certificates().size() * FilledCertificate::StringCount(offsets.response.certificate)) + response.StringCount();
    }

    void Fill(Memory& memory, Client* client) const {
        memory.Put<unsigned char>(0, 0);
        for (const auto offset : Strings()) memory.StringAt(offset) = text;
        memory.Put(offsets.space.port, 8080);
        memory.Put<unsigned char>(offsets.space.serverType, 5);
        memory.Put<unsigned char>(offsets.space.scheme, 8);
        memory.Put<unsigned char>(offsets.space.deletedFlag, 1);
        memory.Put(offsets.credential + 16, 2u);
        if (offsets.CredentialHasCertificate()) {
            memory.Put<unsigned char>(offsets.credential + 24, 1);
            std::memset(memory.bytes.data() + offsets.credential + 32, 0, offsets.response.certificate.size);
        }
        for (const auto offset : Certificates()) FilledCertificate::Fill(memory, offset, offsets.response.certificate, text);
        memory.Put(offsets.failureCount, 3u);
        response.Fill(memory, offsets.failureResponse);
        const std::size_t error = offsets.errorOffset;
        memory.Put<std::array<unsigned, 8>>(error + 16, {1, 2, 3, 4, 5, 6, 7, 8});
        memory.Put(error + 56, 60);
        memory.Put<unsigned char>(error + 60, 3);
        memory.Put(error + offsets.error.tlsError, 33);
        if (offsets.error.sslErrors != Absent) memory.Put(error + offsets.error.sslErrors, 44u);
        if (offsets.error.flags != Absent) memory.Put<std::uint16_t>(error + offsets.error.flags, 0x0101);
        if (offsets.client != Absent) memory.Put(offsets.client, client);
        memory.Put<std::uint16_t>(offsets.flags, 0x0101);
        memory.Put<std::array<unsigned, 8>>(offsets.requestURL + 8, {8, 7, 6, 5, 4, 3, 2, 1});
    }

    void CheckEqual(Memory& copy, Memory& original, bool constructed) const {
        const auto same = [&]<typename T>(T, std::size_t offset) { return copy.At<T>(offset) == original.At<T>(offset); };
        const std::size_t error = offsets.errorOffset;
        for (const auto offset : Strings()) Require(copy.At<StringImpl*>(offset) == text.impl);
        for (const std::size_t offset : {error + 16, error + 24, error + 32, error + 40, offsets.requestURL + 8, offsets.requestURL + 16, offsets.requestURL + 24, offsets.requestURL + 32}) Require(same(std::uint64_t{}, offset));
        for (const std::size_t offset : {offsets.space.port, offsets.credential + 16, offsets.failureCount, error + 56, error + offsets.error.tlsError}) Require(same(unsigned{}, offset));
        for (const std::size_t offset : {std::size_t{0}, offsets.space.serverType, offsets.space.scheme, offsets.space.deletedFlag, error + 60, offsets.flags, offsets.flags + 1}) Require(same(static_cast<unsigned char>(0), offset));
        if (offsets.error.sslErrors != Absent) Require(same(unsigned{}, error + offsets.error.sslErrors));
        if (offsets.error.flags != Absent) Require(same(std::uint16_t{}, error + offsets.error.flags));
        if (offsets.client != Absent) Require(same(std::uint64_t{}, offsets.client));
        if (offsets.CredentialHasCertificate()) Require(copy.At<unsigned char>(offsets.credential + 24) == 1);
        for (const auto offset : Certificates()) FilledCertificate::CheckEqual(copy, offset, original, offset, offsets.response.certificate, text, constructed, KeepsCapacity(offsets.response.sdk));
        response.CheckEqual(copy, offsets.failureResponse, original, offsets.failureResponse, constructed);
    }
};

void TestChallenges(const ChallengeOffsets& offsets) {
    UseSdk(offsets.response.sdk);
    for (const auto construct : {_ZN7WebCore27AuthenticationChallengeBaseC1Ev, _ZN7WebCore27AuthenticationChallengeBaseC2Ev}) {
        Memory memory;
        construct(memory.Get());
        Require(memory.IsUntouchedFrom(offsets.baseSize));
        CheckChallengeDefaults(memory, offsets);
        CheckChallengeGetters(memory, offsets);
        Require(ThrowsInvalidArgument([&] { construct(nullptr); }));
    }

    for (const auto construct : {_ZN7WebCore23AuthenticationChallengeC1Ev, _ZN7WebCore23AuthenticationChallengeC2Ev}) {
        Memory memory;
        construct(memory.Get());
        Require(memory.IsUntouchedFrom(offsets.size));
        CheckChallengeDefaults(memory, offsets);
        Require(offsets.client == Absent || !memory.At<std::uint64_t>(offsets.client));
        Require(!memory.At<std::uint16_t>(offsets.flags));
        for (std::size_t offset = offsets.requestURL; offset < offsets.size; offset += 8) Require(!memory.At<std::uint64_t>(offset));
        _ZN7WebCore23AuthenticationChallengeD1Ev(memory.Get());
        Require(ThrowsInvalidArgument([&] { construct(nullptr); }));
    }

    const AuthenticationClient::VTable vtable{nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, RefClient, DerefClient};
    Client client{{&vtable}};
    const int clientReferences = offsets.client != Absent;
    FilledChallenge filled(offsets);
    const auto& text = filled.text;
    const unsigned stringCount = 2 * filled.StringCount();
    Memory original;
    _ZN7WebCore23AuthenticationChallengeC1Ev(original.Get());
    filled.Fill(original, &client);

    const unsigned before = text.impl->refCount;
    for (const auto copyConstruct : {_ZN7WebCore23AuthenticationChallengeC1ERKS0_, _ZN7WebCore23AuthenticationChallengeC2ERKS0_}) {
        Memory copy;
        copyConstruct(copy.Get(), original.Get());
        Require(copy.IsUntouchedFrom(offsets.size) && client.references == 1 + clientReferences);
        filled.CheckEqual(copy, original, true);
        Require(text.impl->refCount == before + stringCount);
        _ZN7WebCore23AuthenticationChallengeD2Ev(copy.Get());
        Require(client.references == 1 && text.impl->refCount == before);
        Require(ThrowsInvalidArgument([&] { copyConstruct(nullptr, original.Get()); }));
        Require(ThrowsInvalidArgument([&] { copyConstruct(copy.Get(), nullptr); }));
    }

    Memory assigned;
    _ZN7WebCore23AuthenticationChallengeC1Ev(assigned.Get());
    for (int repeat = 0; repeat < 2; ++repeat) {
        assigned.Put(offsets.failureResponse + offsets.response.certificateValue, 7);
        Require(_ZN7WebCore23AuthenticationChallengeaSERKS0_(assigned.Get(), original.Get()) == assigned.Get());
        filled.CheckEqual(assigned, original, false);
        Require(client.references == 1 + clientReferences && text.impl->refCount == before + stringCount);
    }

    Require(_ZNK7WebCore23AuthenticationChallenge20authenticationClientEv(original.Get()) == (clientReferences ? &client : nullptr));
    Require(_ZN7WebCore23AuthenticationChallenge15platformCompareERKS0_S2_(assigned.Get(), original.Get()));
    for (const std::size_t offset : {offsets.flags, offsets.flags + 1}) {
        assigned.Put<unsigned char>(offset, 0);
        Require(!_ZN7WebCore23AuthenticationChallenge15platformCompareERKS0_S2_(assigned.Get(), original.Get()));
        assigned.Put<unsigned char>(offset, 1);
    }
    const String sameText = Text("shared");
    const String otherText = Text("sharee");
    assigned.StringAt(offsets.requestURL) = sameText;
    Require(_ZN7WebCore23AuthenticationChallenge15platformCompareERKS0_S2_(assigned.Get(), original.Get()));
    assigned.StringAt(offsets.requestURL) = otherText;
    Require(!_ZN7WebCore23AuthenticationChallenge15platformCompareERKS0_S2_(assigned.Get(), original.Get()));

    Require(ThrowsInvalidArgument([&] { _ZN7WebCore23AuthenticationChallengeaSERKS0_(nullptr, original.Get()); }));
    Require(ThrowsInvalidArgument([&] { _ZN7WebCore23AuthenticationChallengeaSERKS0_(assigned.Get(), nullptr); }));
    Require(ThrowsInvalidArgument([] { _ZN7WebCore23AuthenticationChallengeD1Ev(nullptr); }));
    _ZN7WebCore23AuthenticationChallengeD1Ev(assigned.Get());
    _ZN7WebCore23AuthenticationChallengeD1Ev(original.Get());
    Require(client.references == 1 - clientReferences);
    filled.response.CheckReleased();
}

void TestConditionalRequests() {
    const HTTPHeaderName conditional[] = {HTTPHeaderName::IfMatch, HTTPHeaderName::IfModifiedSince, HTTPHeaderName::IfNoneMatch, HTTPHeaderName::IfRange, HTTPHeaderName::IfUnmodifiedSince};
    const String value = Text("x");
    for (const auto& [sdk, headersOffset] : {std::pair<std::uint32_t, std::size_t>{Sdk300, 112}, std::pair<std::uint32_t, std::size_t>{Sdk400, 112}, std::pair<std::uint32_t, std::size_t>{Sdk800, 112}, std::pair<std::uint32_t, std::size_t>{Sdk900, 96}}) {
        UseSdk(sdk);
        const auto useEmptyRequest = [&](Memory& memory) {
            memory.bytes.fill(0);
            if (sdk == Sdk900) static_cast<NKWebKit::WebCoreAbi::ResourceRequestBase*>(memory.Get())->resourceRequestUpdated = true;
            else static_cast<NKWebKit::WebCoreAbi::LegacyResourceRequestBase*>(memory.Get())->resourceRequestUpdated = true;
        };
        for (unsigned index = 0; index < NKWebKit::HttpAbi::headerNames.size(); ++index) {
            const auto name = static_cast<HTTPHeaderName>(index);
            Memory memory;
            useEmptyRequest(memory);
            const String text = Text(NKWebKit::HttpAbi::headerNames[index]);
            _ZN7WebCore13HTTPHeaderMap3setERKN3WTF6StringES4_(&HeadersAt(memory, headersOffset), text, value);
            Require(_ZNK7WebCore19ResourceRequestBase13isConditionalEv(memory.Get()) == (std::ranges::find(conditional, name) != std::end(conditional)));
            DestroyHeaders(HeadersAt(memory, headersOffset));
            Require(!_ZNK7WebCore19ResourceRequestBase13isConditionalEv(memory.Get()));
        }
        Memory memory;
        useEmptyRequest(memory);
        const String name = Text("X-If-Match");
        _ZN7WebCore13HTTPHeaderMap3setERKN3WTF6StringES4_(&HeadersAt(memory, headersOffset), name, value);
        Require(!_ZNK7WebCore19ResourceRequestBase13isConditionalEv(memory.Get()));
        DestroyHeaders(HeadersAt(memory, headersOffset));
        for (const HTTPHeaderName header : conditional) {
            Memory request;
            useEmptyRequest(request);
            _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(request.Get(), header, &value);
            Require(_ZNK7WebCore19ResourceRequestBase13isConditionalEv(request.Get()));
            DestroyHeaders(HeadersAt(request, headersOffset));
        }
    }
    Require(ThrowsInvalidArgument([] { _ZNK7WebCore19ResourceRequestBase13isConditionalEv(nullptr); }));
}

}  // namespace

int main() {
    Require(ProcessParametersFixture::Install(processParameters.data(), processParameters.size()));
    TestProgramVersions();
    for (const auto* offsets : {&Response610, &Response400, &Response550, &Response613, &Response616}) {
        TestDefaultResponse(*offsets, _ZN7WebCore20ResourceResponseBaseC1Ev);
        TestDefaultResponse(*offsets, _ZN7WebCore20ResourceResponseBaseC2Ev);
        TestDefaultResponse(*offsets, _ZN7WebCore16ResourceResponseC1Ev);
        TestDefaultResponse(*offsets, _ZN7WebCore16ResourceResponseC2Ev);
        TestResponseWithValues(*offsets, _ZN7WebCore20ResourceResponseBaseC1ERKN3WTF3URLERKNS1_6StringExS7_);
        TestResponseWithValues(*offsets, _ZN7WebCore20ResourceResponseBaseC2ERKN3WTF3URLERKNS1_6StringExS7_);
        TestResponseWithValues(*offsets, _ZN7WebCore16ResourceResponseC1ERKN3WTF3URLERKNS1_6StringExS7_);
        TestResponseWithValues(*offsets, _ZN7WebCore16ResourceResponseC2ERKN3WTF3URLERKNS1_6StringExS7_);
        TestResponseState(*offsets);
        TestSyntheticRedirect(*offsets);
        TestSetters(*offsets);
        TestCopies(*offsets);
    }
    for (const auto* offsets : {&Error610, &Error400, &Error613, &Error616}) TestErrors(*offsets);
    TestCertificates();
    for (const auto* offsets : {&Challenge610, &Challenge400, &Challenge613, &Challenge616}) TestChallenges(*offsets);
    TestConditionalRequests();
    UseSdk(0x01000000u);
    std::puts("network values: ok");
    return 0;
}
