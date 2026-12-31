#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "ProgramSdk.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::URL;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "credential storage: check failed at line %d\n", line);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

template<typename Operation>
bool ThrowsInvalidArgument(Operation operation) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

enum : std::uint32_t { HTTP = 1, HTTPS = 2, FTP = 3, FTPS = 4, ProxyHTTP = 5, ProxySOCKS = 8 };
enum : std::uint32_t { Default = 1, Basic = 2, Digest = 3, ClientCertificate = 7, ServerTrust = 8 };

struct Layout {
    std::uint32_t sdk;
    std::size_t spaceSize;
    std::size_t realm;
    std::size_t port;
    std::size_t serverType;
    std::size_t scheme;
    bool narrowEnums;
    std::size_t credentialSize;
    std::size_t storageSize;
    std::size_t paths;
    std::size_t originSize;
    std::size_t originPort;
    std::size_t originHasPort;
};

constexpr Layout Layout610{ProgramSdk::Sdk300, 64, 16, 8, 12, 24, false, 24, 24, 16, 24, 18, 16};
constexpr Layout Layout400{0x04000000, 88, 16, 8, 12, 24, false, 88, 24, 16, 24, 18, 16};
constexpr Layout Layout613{ProgramSdk::Sdk800, 72, 8, 16, 20, 21, true, 24, 24, 16, 24, 16, 18};
constexpr Layout Layout616{ProgramSdk::Sdk900, 72, 8, 16, 20, 21, true, 24, 40, 32, 32, 16, 18};

struct Memory {
    alignas(16) std::array<std::byte, 128> bytes{};

    template<typename T>
    T& At(std::size_t offset) {
        return *reinterpret_cast<T*>(bytes.data() + offset);
    }
    operator void*() {
        return bytes.data();
    }
};

String Text(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

std::string Chars(const StringImpl* string) {
    if (!string) return "(null)";
    std::string text;
    const auto view = NKWebKit::WtfAbi::ViewOf(string);
    for (unsigned index = 0; index < view.length; ++index) text.push_back(static_cast<char>(NKWebKit::WtfAbi::CodeUnitAt(view, index)));
    return text;
}

struct Address {
    String text;
    URL url{};

    explicit Address(std::string_view address) : text(Text(address)) {
        const URL base{};
        _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url, &base, &text, nullptr);
    }
    Address(const Address&) = delete;
    Address& operator=(const Address&) = delete;
    ~Address() {
        String owned;
        owned.impl = url.impl;
    }
};

struct Space {
    std::string host = "host.example";
    std::uint32_t port = 80;
    std::uint32_t serverType = HTTP;
    std::string realm = "realm";
    std::uint32_t scheme = Basic;
};

struct GuestSpace {
    String host;
    String realm;
    Memory memory;

    GuestSpace(const Layout& layout, const Space& space) : host(Text(space.host)), realm(Text(space.realm)) {
        memory.At<const StringImpl*>(0) = host.impl;
        memory.At<const StringImpl*>(layout.realm) = realm.impl;
        memory.At<std::uint32_t>(layout.port) = space.port;
        if (layout.narrowEnums) {
            memory.At<std::uint8_t>(layout.serverType) = static_cast<std::uint8_t>(space.serverType);
            memory.At<std::uint8_t>(layout.scheme) = static_cast<std::uint8_t>(space.scheme);
        } else {
            memory.At<std::uint32_t>(layout.serverType) = space.serverType;
            memory.At<std::uint32_t>(layout.scheme) = space.scheme;
        }
    }
};

struct GuestCredential {
    String user;
    String password;
    Memory memory;

    GuestCredential(std::string_view name, std::string_view secret, int persistence) : user(Text(name)), password(Text(secret)) {
        memory.At<const StringImpl*>(0) = user.impl;
        memory.At<const StringImpl*>(8) = password.impl;
        memory.At<int>(16) = persistence;
    }
};

struct GuestOrigin {
    String protocol;
    String host;
    Memory memory;

    GuestOrigin(const Layout& layout, std::string_view protocolText, std::string_view hostText, int port) : protocol(Text(protocolText)), host(Text(hostText)) {
        memory.At<const StringImpl*>(0) = protocol.impl;
        memory.At<const StringImpl*>(8) = host.impl;
        if (port < 0) return;
        memory.At<bool>(layout.originHasPort) = true;
        memory.At<std::uint16_t>(layout.originPort) = static_cast<std::uint16_t>(port);
    }
};

constexpr auto SetForSpace = _ZN7WebCore17CredentialStorage3setERKN3WTF6StringERKNS_10CredentialERKNS_15ProtectionSpaceERKNS1_3URLE;
constexpr auto SetForAddress = _ZN7WebCore17CredentialStorage3setERKN3WTF6StringERKNS_10CredentialERKNS1_3URLE;
constexpr auto GetForSpace = _ZN7WebCore17CredentialStorage3getERKN3WTF6StringERKNS_15ProtectionSpaceE;
constexpr auto GetForAddress = _ZN7WebCore17CredentialStorage3getERKN3WTF6StringERKNS1_3URLE;
constexpr auto RemoveForSpace = _ZN7WebCore17CredentialStorage6removeERKN3WTF6StringERKNS_15ProtectionSpaceE;
constexpr auto RemoveWithOrigin = _ZN7WebCore17CredentialStorage27removeCredentialsWithOriginERKNS_18SecurityOriginDataE;
constexpr auto Origins = _ZNK7WebCore17CredentialStorage22originsWithCredentialsEv;
constexpr auto GetPersistent = _ZN7WebCore17CredentialStorage24getFromPersistentStorageERKNS_15ProtectionSpaceE;
constexpr auto Clear = _ZN7WebCore17CredentialStorage16clearCredentialsEv;

struct Storage {
    const Layout& layout;
    Memory memory;

    explicit Storage(const Layout& used) : layout(used) {
        ProgramSdk::Use(layout.sdk);
    }
    Storage(const Storage&) = delete;
    Storage& operator=(const Storage&) = delete;
    ~Storage() {
        Clear(memory);
    }

    void Set(std::string_view partition, std::string_view user, const Space& space, std::string_view address) {
        const auto name = Text(partition);
        GuestCredential credential(user, "secret of " + std::string(user), 2);
        GuestSpace guest(layout, space);
        const Address url(address);
        SetForSpace(memory, &name, credential.memory, guest.memory, &url.url);
    }
    bool Set(std::string_view partition, std::string_view user, std::string_view address) {
        const auto name = Text(partition);
        GuestCredential credential(user, "secret of " + std::string(user), 1);
        const Address url(address);
        return SetForAddress(memory, &name, credential.memory, &url.url);
    }
    template<typename Operation>
    std::string Read(Operation operation) {
        Memory result;
        result.bytes.fill(std::byte{0xa5});
        Require(operation(result) == result.bytes.data());
        for (std::size_t offset = layout.credentialSize; offset < result.bytes.size(); ++offset) Require(result.bytes[offset] == std::byte{0xa5});
        if (layout.credentialSize > 24) Require(!result.At<bool>(24));
        const auto user = Chars(result.At<const StringImpl*>(0));
        const auto password = Chars(result.At<const StringImpl*>(8));
        const int persistence = result.At<int>(16);
        std::destroy_at(&result.At<String>(0));
        std::destroy_at(&result.At<String>(8));
        Require(user.empty() ? password.empty() && !persistence : password == "secret of " + user && persistence);
        return user;
    }
    std::string Get(std::string_view partition, const Space& space) {
        const auto name = Text(partition);
        GuestSpace guest(layout, space);
        return Read([&](void* result) { return GetForSpace(result, memory, &name, guest.memory); });
    }
    std::string Get(std::string_view partition, std::string_view address) {
        const auto name = Text(partition);
        const Address url(address);
        return Read([&](void* result) { return GetForAddress(result, memory, &name, &url.url); });
    }
    void Remove(std::string_view partition, const Space& space) {
        const auto name = Text(partition);
        GuestSpace guest(layout, space);
        RemoveForSpace(memory, &name, guest.memory);
    }
    void RemoveOrigin(std::string_view protocol, std::string_view host, int port) {
        GuestOrigin origin(layout, protocol, host, port);
        RemoveWithOrigin(memory, origin.memory);
    }
    unsigned KeyCount(std::size_t offset) {
        const auto* const table = memory.At<const unsigned*>(offset);
        return table ? table[-3] : 0;
    }
    unsigned OriginCount() {
        return layout.sdk == ProgramSdk::Sdk900 ? memory.At<unsigned>(8 + 12) : KeyCount(8);
    }
    std::vector<std::string> StoredOrigins() {
        auto* const table = memory.At<StringImpl* const*>(8);
        const unsigned size = layout.sdk == ProgramSdk::Sdk900 ? memory.At<unsigned>(16) : reinterpret_cast<const unsigned*>(table)[-1];
        std::vector<std::string> origins;
        for (unsigned index = 0; index < size; ++index) {
            if (table[index]) origins.push_back(Chars(table[index]));
        }
        std::sort(origins.begin(), origins.end());
        return origins;
    }
    std::map<unsigned, std::string> OriginSlots() {
        void* table = memory;
        Require(Origins(&table, memory) == &table);
        std::map<unsigned, std::string> origins;
        if (!table) return origins;
        auto* const header = static_cast<unsigned*>(table) - 4;
        auto* const entries = static_cast<std::byte*>(table);
        for (unsigned index = 0; index < header[3]; ++index) {
            std::byte* const entry = entries + index * layout.originSize;
            auto* const strings = reinterpret_cast<String*>(entry);
            if (!strings[0].impl) continue;
            Require(*reinterpret_cast<bool*>(entry + layout.originHasPort));
            if (layout.originSize == 32) Require(!*reinterpret_cast<std::uint32_t*>(entry + 24));
            origins[index] = Chars(strings[0].impl) + "://" + Chars(strings[1].impl) + ":" + std::to_string(*reinterpret_cast<std::uint16_t*>(entry + layout.originPort));
            std::destroy_at(strings);
            std::destroy_at(strings + 1);
        }
        Require(origins.size() == header[1]);
        _ZN3WTF8fastFreeEPv(header);
        return origins;
    }
    std::vector<std::string> ReadOrigins() {
        std::vector<std::string> origins;
        for (const auto& [slot, origin] : OriginSlots()) origins.push_back(origin);
        std::sort(origins.begin(), origins.end());
        return origins;
    }
};

using Strings = std::vector<std::string>;

void TestSpaces(const Layout& layout) {
    Storage storage(layout);
    Require(storage.Get("", Space{}).empty() && storage.ReadOrigins().empty());
    storage.Remove("", Space{});
    storage.Set("", "first", {}, "http://host.example/");
    storage.Set("part", "second", {}, "http://host.example/");
    Require(storage.Get("", Space{}) == "first" && storage.Get("part", Space{}) == "second" && storage.Get("Part", Space{}).empty());
    const Space others[] = {{.host = "other.example"}, {.port = 81}, {.serverType = HTTPS}, {.realm = "other"}, {.scheme = Digest}};
    for (const auto& other : others) Require(storage.Get("", other).empty());
    for (const auto& other : others) storage.Set("", other.host + other.realm + std::to_string(other.port * 100 + other.serverType * 10 + other.scheme), other, "http://host.example/");
    for (const auto& other : others) Require(storage.Get("", other) == other.host + other.realm + std::to_string(other.port * 100 + other.serverType * 10 + other.scheme));
    Require(storage.KeyCount(0) == 7);

    storage.Set("", "replaced", {}, "http://host.example/");
    Require(storage.Get("", Space{}) == "replaced" && storage.Get("part", Space{}) == "second" && storage.KeyCount(0) == 7);
    storage.Remove("", Space{});
    Require(storage.Get("", Space{}).empty() && storage.Get("part", Space{}) == "second" && storage.KeyCount(0) == 6);
    storage.Remove("", Space{});
    Require(storage.KeyCount(0) == 6);

    const Space proxy{.serverType = ProxyHTTP, .realm = "one"};
    const Space sameProxy{.serverType = ProxyHTTP, .realm = "two"};
    storage.Set("", "proxy", proxy, "http://host.example/");
    Require(storage.Get("", sameProxy) == "proxy");
    storage.Set("", "proxy again", sameProxy, "http://host.example/");
    Require(storage.Get("", proxy) == "proxy again" && storage.KeyCount(0) == 7);
}

void TestPlaces(const Layout& layout) {
    const auto pathCount = [&](std::uint32_t serverType, std::uint32_t scheme) {
        Storage storage(layout);
        storage.Set("", "user", {.serverType = serverType, .scheme = scheme}, "http://host.example/dir/page");
        Require(storage.KeyCount(0) == 1);
        return storage.OriginCount() * 10 + storage.KeyCount(layout.paths);
    };
    for (const auto scheme : {Default, Basic}) Require(pathCount(HTTP, scheme) == 11 && pathCount(FTPS, scheme) == 11);
    for (const std::uint32_t scheme : {3u, 4u, 5u, 6u, 8u, 9u, 100u}) Require(pathCount(HTTP, scheme) == 10);
    Require(!pathCount(HTTP, ClientCertificate));
    for (std::uint32_t serverType = ProxyHTTP; serverType <= ProxySOCKS; ++serverType) Require(!pathCount(serverType, Basic));
}

void TestAddresses(const Layout& layout) {
    Storage storage(layout);
    const Space inner{.realm = "inner"};
    const Space outer{.realm = "outer"};
    Require(!storage.Set("", "nobody", "http://host.example/") && storage.Get("", "http://host.example/").empty());
    storage.Set("", "inner", inner, "http://host.example/a/b/page?query=/x/y#/z");
    for (const std::string_view address : {"http://host.example/a/b/", "http://host.example/a/b/other", "http://host.example/a/b/c/d/e", "http://HOST.example:80/a/b/?x"}) Require(storage.Get("", address) == "inner");
    for (const std::string_view address : {"http://host.example/a/b", "http://host.example/a/", "http://host.example/", "http://host.example/a/bc/d", "https://host.example/a/b/", "http://host.example:81/a/b/", "http://other.example/a/b/"}) Require(storage.Get("", address).empty());
    Require(storage.Get("part", "http://host.example/a/b/").empty());

    storage.Set("", "outer", outer, "http://host.example/page");
    Require(storage.Get("", "http://host.example/") == "outer" && storage.Get("", "http://host.example") == "outer");
    Require(storage.Get("", "http://host.example/a/page") == "outer" && storage.Get("", "http://host.example/a/b/page") == "inner");
    Require(storage.OriginCount() == 1 && storage.KeyCount(layout.paths) == 2);

    Require(storage.Set("", "new inner", "http://host.example/a/b/c/") && storage.Get("", inner) == "new inner" && storage.Get("", outer) == "outer");
    Require(storage.Set("part", "partition", "http://host.example/x/y/z"));
    Require(storage.Get("part", outer) == "partition" && storage.Get("part", "http://host.example/") == "partition" && storage.Get("", outer) == "outer");
    Require(!storage.Set("", "nobody", "http://host.example:8080/") && storage.KeyCount(0) == 3);

    storage.Remove("", outer);
    Require(storage.Get("", "http://host.example/").empty() && storage.KeyCount(layout.paths) == 2);
    storage.Set("", "moved", outer, "http://host.example/a/b/");
    Require(storage.Get("", "http://host.example/a/b/") == "moved" && storage.Get("", inner) == "new inner" && storage.KeyCount(layout.paths) == 2);

    storage.Set("", "port", {.port = 8080}, "http://host.example:8080/dir/");
    Require(storage.Get("", "http://host.example:8080/dir/page") == "port" && storage.Get("", "http://host.example:8080/").empty());
    Require((storage.OriginCount() == 2 && storage.StoredOrigins() == Strings{"http://host.example/", "http://host.example:8080/"}));
}

void TestUnusualAddresses(const Layout& layout) {
    Storage storage(layout);
    Require(storage.Get("", "about:blank").empty());
    storage.Set("", "directory", {.realm = "directory"}, "http://host.example/a/x");
    Require(storage.Get("", "http://host.example/a/b//") == "directory" && storage.Get("", "http://host.example/a//b").empty());
    storage.Set("", "first", {.realm = "one"}, "foo://one.example");
    storage.Set("", "second", {.realm = "two"}, "foo://two.example");
    Require(storage.Get("", "foo://one.example") == "first" && storage.Get("", "foo://two.example") == "second" && storage.Get("", "foo://one.example/").empty());
    storage.Set("", "blank", {.realm = "blank"}, "about:blank");
    Require(storage.Get("", "about:blank") == "blank" && ThrowsInvalidArgument([&] { storage.Get("", "about:other"); }));
}

void TestOrigins(const Layout& layout) {
    Storage storage(layout);
    const auto put = [&](const Space& space) { storage.Set("", "user" + std::to_string(space.port), space, "http://host.example/"); };
    put({});
    put({.port = 8080});
    put({.realm = "other"});
    put({.port = 443, .serverType = HTTPS});
    put({.port = 21, .serverType = FTP});
    put({.port = 990, .serverType = FTPS});
    put({.port = 3128, .serverType = ProxyHTTP});
    put({.host = "second.example", .port = 65536 + 80});
    storage.Set("part", "user", {}, "http://host.example/");
    Require((storage.ReadOrigins() == Strings{"ftp://host.example:21", "ftps://host.example:990", "http://host.example:80", "http://host.example:8080", "http://second.example:80", "https://host.example:443"}));
    Require(storage.KeyCount(0) == 9);

    storage.RemoveOrigin("http", "host.example", 81);
    storage.RemoveOrigin("HTTP", "host.example", 80);
    storage.RemoveOrigin("http", "Host.example", 80);
    storage.RemoveOrigin("ftp", "host.example", 21);
    storage.RemoveOrigin("http", "host.example", 443);
    storage.RemoveOrigin("http", "host.example", 3128);
    storage.RemoveOrigin("https", "host.example", 80);
    storage.RemoveOrigin("http", "second.example", 80);
    storage.RemoveOrigin("http", "second.example", -1);
    Require(storage.KeyCount(0) == 9);
    storage.RemoveOrigin("http", "host.example", 8080);
    Require(storage.KeyCount(0) == 8 && storage.Get("", {.port = 8080}).empty());
    storage.RemoveOrigin("http", "host.example", -1);
    Require(storage.KeyCount(0) == 5 && storage.Get("", Space{}).empty() && storage.Get("part", Space{}).empty() && storage.Get("", {.realm = "other"}).empty());
    storage.RemoveOrigin("https", "host.example", -1);
    Require(storage.KeyCount(0) == 5);
    if (layout.originSize == 32) {
        GuestOrigin opaque(layout, "https", "host.example", 443);
        opaque.memory.At<std::uint32_t>(24) = 1;
        RemoveWithOrigin(storage.memory, opaque.memory);
        Require(storage.KeyCount(0) == 5);
    }
    storage.RemoveOrigin("https", "host.example", 443);
    Require(storage.KeyCount(0) == 4);
    Require((storage.ReadOrigins() == Strings{"ftp://host.example:21", "ftps://host.example:990", "http://second.example:80"}));
    Require(storage.OriginCount() == 1);
}

void TestSlotsOfOrigins(const Layout& layout) {
    Storage storage(layout);
    storage.Set("", "proxy", {.host = "", .port = 443, .serverType = ProxyHTTP, .realm = "r"}, "http://host.example/");
    storage.Set("", "second", {.host = "www.a.example", .realm = "", .scheme = Digest}, "http://host.example/");
    storage.Set("part", "third", {.host = "b.example", .realm = "r", .scheme = 9}, "http://host.example/");
    storage.Set("", "first", {.host = "A.example", .scheme = 100}, "http://host.example/");
    const std::string first = "http://A.example:80", second = "http://www.a.example:80", third = "http://b.example:80";
    using Slots = std::map<unsigned, std::string>;
    if (layout.originSize == 32) Require((storage.OriginSlots() == Slots{{1, first}, {6, second}, {7, third}}));
    else if (layout.narrowEnums) Require((storage.OriginSlots() == Slots{{4, first}, {6, third}, {7, second}}));
    else Require((storage.OriginSlots() == Slots{{1, third}, {6, second}, {7, first}}));
}

void TestManyEntries(const Layout& layout) {
    Storage storage(layout);
    std::map<unsigned, std::string> expected;
    unsigned state = 12345;
    const auto next = [&] { return state = state * 1103515245 + 12345, state >> 16; };
    const auto space = [](unsigned key) { return Space{.host = "h" + std::to_string(key % 7), .port = 80 + key / 7, .realm = "r" + std::to_string(key % 3)}; };
    const auto address = [](unsigned key) { return "http://h" + std::to_string(key) + ".example/d" + std::to_string(key) + "/"; };
    constexpr unsigned keys = 200;
    for (unsigned step = 0; step < 1500; ++step) {
        const unsigned key = next() % keys;
        if (next() % 3) {
            expected[key] = "u" + std::to_string(step);
            storage.Set("", expected[key], space(key), address(key));
        } else {
            expected.erase(key);
            storage.Remove("", space(key));
        }
        Require(storage.KeyCount(0) == expected.size());
    }
    for (unsigned key = 0; key < keys; ++key) {
        const auto found = expected.find(key);
        const std::string user = found == expected.end() ? "" : found->second;
        Require(storage.Get("", space(key)) == user && storage.Get("", address(key)) == user);
    }
    Clear(storage.memory);
    Require(storage.memory.bytes == Memory{}.bytes);
    Require(storage.Get("", space(0)).empty() && storage.Get("", address(0)).empty() && storage.ReadOrigins().empty());
}

void TestReferences(const Layout& layout) {
    const auto name = Text("partition");
    GuestCredential credential("user", "secret of user", 1);
    GuestSpace space(layout, {});
    const Address url("http://host.example/dir/page");
    {
        Storage storage(layout);
        for (unsigned repeat = 0; repeat < 3; ++repeat) SetForSpace(storage.memory, &name, credential.memory, space.memory, &url.url);
        Require(name.impl->refCount == 4 && credential.user.impl->refCount == 4 && credential.password.impl->refCount == 4);
        Require(space.host.impl->refCount == 6 && space.realm.impl->refCount == 6 && url.url.impl->refCount == 2 + 2 * (url.url.impl == url.text.impl));
        Memory result;
        GetForAddress(result, storage.memory, &name, &url.url);
        Require(result.At<StringImpl*>(0) == credential.user.impl && credential.user.impl->refCount == 6);
        std::destroy_at(&result.At<String>(0));
        std::destroy_at(&result.At<String>(8));
        for (auto& origin : storage.ReadOrigins()) Require(origin == "http://host.example:80");
        Require(space.host.impl->refCount == 6);
        RemoveForSpace(storage.memory, &name, space.memory);
        Require(name.impl->refCount == 2 && credential.user.impl->refCount == 2 && space.host.impl->refCount == 4);
    }
    Require(space.host.impl->refCount == 2 && space.realm.impl->refCount == 2);
}

void TestCertificates() {
    ProgramSdk::Use(Layout400.sdk);
    Storage storage(Layout400);
    const auto name = Text("");
    const auto password = Text("key password");
    GuestCredential credential("user", "secret of user", 1);
    credential.memory.At<bool>(24) = true;
    credential.memory.At<int>(32) = 7;
    credential.memory.At<const StringImpl*>(80) = password.impl;
    GuestSpace space(Layout400, {});
    const Address url("http://host.example/");
    SetForSpace(storage.memory, &name, credential.memory, space.memory, &url.url);
    Memory result;
    GetForAddress(result, storage.memory, &name, &url.url);
    Require(result.At<bool>(24) && result.At<int>(32) == 7 && result.At<StringImpl*>(80) == password.impl && password.impl->refCount == 6);
    for (const std::size_t offset : {0, 8, 40, 80}) std::destroy_at(&result.At<String>(offset));
    Clear(storage.memory);
    Require(password.impl->refCount == 2);
}

void TestPersistentStorage(const Layout& layout) {
    Storage storage(layout);
    GuestSpace space(layout, {});
    Require(storage.Read([&](void* result) { return GetPersistent(result, space.memory); }).empty());
}

void TestInvalidArguments() {
    Storage storage(Layout613);
    const auto name = Text("");
    const String none;
    GuestCredential credential("user", "secret of user", 1);
    GuestSpace space(Layout613, {});
    const Address url("http://host.example/");
    Memory result;
    void* origins = nullptr;
    Require(ThrowsInvalidArgument([&] { SetForSpace(nullptr, &name, credential.memory, space.memory, &url.url); }));
    Require(ThrowsInvalidArgument([&] { SetForSpace(storage.memory, nullptr, credential.memory, space.memory, &url.url); }));
    Require(ThrowsInvalidArgument([&] { SetForSpace(storage.memory, &none, credential.memory, space.memory, &url.url); }));
    Require(ThrowsInvalidArgument([&] { SetForSpace(storage.memory, &name, nullptr, space.memory, &url.url); }));
    Require(ThrowsInvalidArgument([&] { SetForSpace(storage.memory, &name, credential.memory, nullptr, &url.url); }));
    Require(ThrowsInvalidArgument([&] { SetForSpace(storage.memory, &name, credential.memory, space.memory, nullptr); }));
    Require(!storage.memory.At<void*>(0));
    Require(ThrowsInvalidArgument([&] { SetForAddress(storage.memory, &name, credential.memory, nullptr); }));
    Require(ThrowsInvalidArgument([&] { GetForSpace(nullptr, storage.memory, &name, space.memory); }));
    Require(ThrowsInvalidArgument([&] { GetForSpace(result, storage.memory, &name, nullptr); }));
    Require(ThrowsInvalidArgument([&] { GetForAddress(result, nullptr, &name, &url.url); }));
    Require(ThrowsInvalidArgument([&] { GetForAddress(result, storage.memory, &name, nullptr); }));
    Require(ThrowsInvalidArgument([&] { RemoveForSpace(storage.memory, &name, nullptr); }));
    Require(ThrowsInvalidArgument([&] { RemoveWithOrigin(storage.memory, nullptr); }));
    Require(ThrowsInvalidArgument([&] { Origins(nullptr, storage.memory); }));
    Require(ThrowsInvalidArgument([&] { Origins(&origins, nullptr); }));
    Require(ThrowsInvalidArgument([&] { GetPersistent(nullptr, space.memory); }));
}

}  // namespace

int main() {
    ProgramSdk::Install();
    for (const auto* layout : {&Layout610, &Layout400, &Layout613, &Layout616}) {
        TestSpaces(*layout);
        TestPlaces(*layout);
        TestAddresses(*layout);
        TestUnusualAddresses(*layout);
        TestOrigins(*layout);
        TestSlotsOfOrigins(*layout);
        TestManyEntries(*layout);
        TestReferences(*layout);
        TestPersistentStorage(*layout);
    }
    TestCertificates();
    TestInvalidArguments();
    std::puts("credential storage: ok");
    return 0;
}
