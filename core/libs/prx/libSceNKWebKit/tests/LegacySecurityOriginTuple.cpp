#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#endif

using NKWebKit::WebCoreAbi::LegacyOptionalSecurityOriginTuple;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::StringView;

struct Form {
    std::size_t engaged;
    std::size_t protocol;
    std::size_t host;
    std::size_t portEngaged;
    std::size_t portValue;
    std::size_t writtenBytes;
};

constexpr Form form610{0, 8, 16, 24, 26, 32};
constexpr Form form613{24, 0, 8, 18, 16, 25};

struct Program {
    std::uint32_t sdkVersion;
    const Form* form;
};

constexpr Program programs[] = {
    {0, &form613},          {1, &form610},          {0x03200001, &form610}, {0x05ffffff, &form610}, {0x06000000, &form613},
    {0x08ffffff, &form613}, {0x09000000, &form610}, {0x13400000, &form610}, {0xffffffff, &form610},
};

static Program program = programs[0];

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "legacy security origin tuple check failed at line %d for SDK version %08x\n", line, program.sdkVersion);
        std::fflush(stderr);
        std::_Exit(1);
    }
}
#define Require(value) Check((value), __LINE__)

constexpr auto fromDatabaseIdentifier = &_ZN7WebCore18SecurityOriginData22fromDatabaseIdentifierERKN3WTF6StringE;

template<typename TFunction>
static bool ThrowsInvalidArgument(TFunction&& function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

static String Text(const std::string& text) {
    return _ZN3WTF6String8fromUTF8EPKh(reinterpret_cast<const unsigned char*>(text.c_str()));
}

static std::u16string Units(const StringImpl* impl) {
    const StringView view = NKWebKit::WtfAbi::ViewOf(impl);
    std::u16string text;
    for (unsigned index = 0; index < view.length; ++index) text.push_back(NKWebKit::WtfAbi::CodeUnitAt(view, index));
    return text;
}

static StringImpl* Empty() {
    static StringImpl* const impl = NKWebKit::WtfAbi::EmptyStringImpl();
    return impl;
}

static bool Is8Bit(const StringImpl* impl) {
    return (impl->hashAndFlags & 4) != 0;
}

struct Parsed {
    alignas(8) unsigned char bytes[40];

    explicit Parsed(const String& identifier) {
        std::memset(bytes, 0xA5, sizeof(bytes));
        Require(fromDatabaseIdentifier(get(), &identifier) == get());
        Require(bytes[program.form->engaged] <= 1);
        RequireUntouched(Engaged() ? program.form->writtenBytes : sizeof(LegacyOptionalSecurityOriginTuple));
    }

    ~Parsed() {
        if (!Engaged()) return;
        NKWebKit::WtfAbi::Release(Protocol());
        NKWebKit::WtfAbi::Release(Host());
    }

    template<typename TValue>
    TValue Read(std::size_t offset) const {
        TValue value;
        std::memcpy(&value, bytes + offset, sizeof(value));
        return value;
    }

    void RequireUntouched(std::size_t first) const {
        for (std::size_t index = first; index < sizeof(bytes); ++index) Require(bytes[index] == 0xA5);
    }

    bool Engaged() const { return bytes[program.form->engaged] == 1; }
    StringImpl* Protocol() const { return Read<StringImpl*>(program.form->protocol); }
    StringImpl* Host() const { return Read<StringImpl*>(program.form->host); }
    bool PortEngaged() const { return bytes[program.form->portEngaged] == 1; }
    std::uint16_t PortValue() const { return Read<std::uint16_t>(program.form->portValue); }

    LegacyOptionalSecurityOriginTuple* get() {
        return reinterpret_cast<LegacyOptionalSecurityOriginTuple*>(bytes);
    }
};

static void RequireOrigin(const std::string& identifier, const std::u16string& protocol, const std::u16string& host, int port, int line) {
    const String text = Text(identifier);
    const unsigned before = text.impl->refCount;
    const unsigned emptyBefore = Empty()->refCount;
    Parsed parsed(text);
    Check(parsed.Engaged(), line);
    Check(parsed.Protocol() && parsed.Host(), line);
    Check(Units(parsed.Protocol()) == protocol && Units(parsed.Host()) == host, line);
    Check(parsed.PortEngaged() == (port != 0), line);
    Check(parsed.PortValue() == port, line);
    Check(text.impl->refCount == before, line);
    const unsigned emptyParts = (protocol.empty() ? 1U : 0U) + (host.empty() ? 1U : 0U);
    Check(Empty()->refCount == emptyBefore + 2 * emptyParts, line);
    for (const StringImpl* impl : {parsed.Protocol(), parsed.Host()}) {
        if (NKWebKit::WtfAbi::ViewOf(impl).length) {
            Check(impl->refCount == 2 && impl != text.impl, line);
            Check(Is8Bit(impl) == Is8Bit(text.impl), line);
        } else {
            Check(impl == Empty(), line);
        }
    }
}

static void RequireNothing(const std::string& identifier, int line) {
    const String text = Text(identifier);
    Parsed parsed(text);
    Check(!parsed.Engaged(), line);
    for (std::size_t index = 0; index < sizeof(parsed.bytes); ++index) Check(parsed.bytes[index] == (index == program.form->engaged ? 0 : 0xA5), line);
}

#define Origin(identifier, protocol, host, port) RequireOrigin((identifier), (protocol), (host), (port), __LINE__)
#define Nothing(identifier) RequireNothing((identifier), __LINE__)

static void TestTheBytes() {
    const Parsed parsed(Text("https_a.example_8443"));
    Require(Units(parsed.Protocol()) == u"https" && Units(parsed.Host()) == u"a.example");
    if (program.form == &form613) {
        constexpr unsigned char port[] = {0xfb, 0x20, 1};
        constexpr unsigned char engaged[] = {1, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5};
        Require(std::memcmp(parsed.bytes + 16, port, sizeof(port)) == 0);
        Require(std::memcmp(parsed.bytes + 24, engaged, sizeof(engaged)) == 0);
    } else {
        constexpr unsigned char port[] = {0xfb, 0x20};
        Require(parsed.bytes[0] == 1 && parsed.bytes[24] == 1);
        Require(std::memcmp(parsed.bytes + 26, port, sizeof(port)) == 0);
    }
}

static void TestTheSeparators() {
    Origin("http_example.com_80", u"http", u"example.com", 80);
    Origin("https_example.com_0", u"https", u"example.com", 0);
    Origin("https_example.com_", u"https", u"example.com", 0);
    Origin("file__0", u"file", u"", 0);
    Origin("_host_8080", u"", u"host", 8080);
    Origin("__", u"", u"", 0);
    Origin("___", u"", u"_", 0);
    Origin("http_my_intranet_host_443", u"http", u"my_intranet_host", 443);
    Origin("http_host%5Fname_1", u"http", u"host%5Fname", 1);
    Nothing("_");
    Nothing("");
    Nothing("nounderscore");
    Nothing("http_example.com");
    Nothing("example.com_80");
    {
        const String null;
        Parsed parsed(null);
        Require(!parsed.Engaged());
    }
}

static void TestThePort() {
    Origin("http_host_65535", u"http", u"host", 65535);
    Origin("http_host_0080", u"http", u"host", 80);
    Origin("http_host_00", u"http", u"host", 0);
    Origin("http_host_+80", u"http", u"host", 80);
    if (program.form == &form613) Nothing("http_host_-0");
    else Origin("http_host_-0", u"http", u"host", 0);
    Origin("http_host_ 80", u"http", u"host", 80);
    Origin("http_host_\t\n\r 80", u"http", u"host", 80);
    Origin("http_host_\v\f80", u"http", u"host", 80);
    Origin("http_host_80abc", u"http", u"host", 80);
    Origin("http_host_80 ", u"http", u"host", 80);
    Origin("http_host_80+1", u"http", u"host", 80);
    Origin("http_host_8 0", u"http", u"host", 8);
    Nothing("http_host_65536");
    Nothing("http_host_-1");
    Nothing("http_host_abc");
    Nothing("http_host_ ");
    Nothing("http_host_+");
    Nothing("http_host_-");
    Nothing("http_host_+-80");
    Nothing("http_host_+ 80");
    Nothing("http_host_++80");
    Nothing("http_host_\x1c""80");
    Nothing("http_host_ +");
    Nothing("http_host_x80");
    Nothing("http_host_2147483647");
    Nothing("http_host_2147483648");
    Nothing("http_host_4294967376");
    Nothing("http_host_42949672960080");
    Nothing("http_host_-2147483648");
    Nothing("http_host_-4294967216");
    Nothing("http_host_99999999999999999999");
}

static void TestWideStrings() {
    Origin("http_\xe4\xb8\xad\xe6\x96\x87_8080", u"http", u"中文", 8080);
    Origin("\xe4\xb8\xad_host_", u"中", u"host", 0);
    Origin("http_host_80\xe4\xb8\xad", u"http", u"host", 80);
    if (program.form == &form613) {
        Nothing("http_host_\xe2\x80\x83""80\xe4\xb8\xad");
        Nothing("http_host_\xe3\x80\x80+443\xe4\xb8\xad");
    } else {
        Origin("http_host_\xe2\x80\x83""80\xe4\xb8\xad", u"http", u"host", 80);
        Origin("http_host_\xe3\x80\x80+443\xe4\xb8\xad", u"http", u"host", 443);
    }
    Nothing("http_host_\xe4\xb8\xad""80");
    Nothing("http_\xe4\xb8\xad");
    const String wide = Text("http_host_\xe2\x80\x83""80\xe4\xb8\xad");
    Require(!Is8Bit(wide.impl));
    const String narrow = Text("http_host_\xc2\xa0""80");
    Parsed parsed(narrow);
    Require(!parsed.Engaged());
}

std::uintptr_t g_rangeStart = 0;
std::size_t g_rangeBytes = 0;
std::size_t g_rangeTotal = 0;

void CountRangeHook(std::uintptr_t address, std::size_t bytes) {
    if (address >= g_rangeStart && address < g_rangeStart + g_rangeBytes) g_rangeTotal += bytes;
}

static void TestChunkBoundary() {
    std::string identifier(5000, 'p');
    identifier += "_host_80";
    Origin(identifier, std::u16string(5000, u'p'), u"host", 80);
}

static void TestIdentifierReadBudget() {
    const std::string identifier(1000, 'a');
    const String text = Text(identifier);
    alignas(8) unsigned char bytes[32]{};
    auto* const parsed = reinterpret_cast<LegacyOptionalSecurityOriginTuple*>(bytes);
    g_rangeStart = reinterpret_cast<std::uintptr_t>(text.impl->data);
    g_rangeBytes = text.impl->length;
    g_rangeTotal = 0;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&CountRangeHook);
    Require(fromDatabaseIdentifier(parsed, &text) == parsed);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    Require(bytes[program.form->engaged] == 0);
    Require(g_rangeTotal == 2 * identifier.size());
}

static void TestInvalidArguments() {
    const String text = Text("http_host_80");
    LegacyOptionalSecurityOriginTuple parsed{};
    Require(ThrowsInvalidArgument([&] { fromDatabaseIdentifier(nullptr, &text); }));
    Require(ThrowsInvalidArgument([&] { fromDatabaseIdentifier(&parsed, nullptr); }));
    Require(!parsed.engaged && text.impl->refCount == 2);
    Require(ThrowsInvalidArgument([&] { fromDatabaseIdentifier(&parsed, reinterpret_cast<const String*>(std::uintptr_t{0x10})); }));
    StringImpl* const badImpl = reinterpret_cast<StringImpl*>(std::uintptr_t{0x10});
    alignas(String) unsigned char rawString[sizeof(String)]{};
    std::memcpy(rawString, &badImpl, sizeof(badImpl));
    Require(ThrowsInvalidArgument([&] { fromDatabaseIdentifier(&parsed, reinterpret_cast<const String*>(rawString)); }));
    StringImpl badChars{4, 3, reinterpret_cast<const void*>(std::uintptr_t{0x10}), 4};
    String badString{&badChars};
    Require(ThrowsInvalidArgument([&] { fromDatabaseIdentifier(&parsed, &badString); }));
    Require(badChars.refCount == 4);
#ifdef _WIN32
    auto* page = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(page != nullptr);
    std::memset(page, 0xA5, 4096);
    DWORD previous = 0;
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &previous) != 0);
#else
    void* mapped = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* page = static_cast<unsigned char*>(mapped);
    std::memset(page, 0xA5, 4096);
    Require(mprotect(page, 4096, PROT_READ) == 0);
#endif
    Require(ThrowsInvalidArgument([&] { fromDatabaseIdentifier(reinterpret_cast<LegacyOptionalSecurityOriginTuple*>(page), &text); }));
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0);
    auto* split = static_cast<unsigned char*>(VirtualAlloc(nullptr, 8192, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(split != nullptr);
    std::memset(split, 0xA5, 8192);
    DWORD splitPrevious = 0;
    Require(VirtualProtect(split + 4096, 4096, PAGE_READONLY, &splitPrevious) != 0);
#else
    Require(munmap(page, 4096) == 0);
    void* splitMapped = mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(splitMapped != MAP_FAILED);
    auto* split = static_cast<unsigned char*>(splitMapped);
    std::memset(split, 0xA5, 8192);
    Require(mprotect(split + 4096, 4096, PROT_READ) == 0);
#endif
    Require(ThrowsInvalidArgument([&] { fromDatabaseIdentifier(reinterpret_cast<LegacyOptionalSecurityOriginTuple*>(split + 4095), &text); }));
    Require(split[4095] == 0xA5);
#ifdef _WIN32
    Require(VirtualFree(split, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(split, 8192) == 0);
#endif
}

int main() {
    for (const Program& tested : programs) {
        program = tested;
        ProgramSdkVersion::Set(program.sdkVersion);
        TestTheBytes();
        TestTheSeparators();
        TestThePort();
        TestWideStrings();
        TestChunkBoundary();
        TestIdentifierReadBudget();
        TestInvalidArguments();
    }
    std::puts("libSceNKWebKit legacy security origin tuple tests passed");
    return 0;
}
