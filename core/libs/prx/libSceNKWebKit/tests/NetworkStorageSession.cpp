#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "ProgramSdkVersion.hpp"
#include "ResourceRequestPrograms.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using NKWebKit::NetworkAbi::LegacyOptionalSeconds;
using NKWebKit::WebCoreAbi::LegacyOptionalIdentifier;
using NKWebKit::WebCoreAbi::LegacyResourceRequestBase;
using NKWebKit::WtfAbi::CompletionHandler;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::StringVector;
using NKWebKit::WtfAbi::URL;

constexpr std::uint32_t Sdk300 = 0x03000000;
constexpr std::uint32_t Sdk800 = 0x08000000;
constexpr std::uint32_t Sdk900 = 0x09000000;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "network storage session: check failed at line %d\n", line);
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

template<typename Operation>
bool StopsByName(Operation operation, std::string_view name) {
    try {
        operation();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find(name) != std::string_view::npos;
    }
    return false;
}

struct Layout {
    std::uint32_t sdk;
    std::size_t size;
    std::size_t weakPtrFactory;
    std::size_t credentialMap;
    std::size_t origins;
    std::size_t paths;
    std::size_t spaceSize;
    std::size_t realm;
    std::size_t certificateString;
    std::size_t credentialSize;
    std::size_t statisticsEnabled;
    std::size_t blockAndDelete;
    std::size_t blockButKeep;
    std::size_t withInteraction;
    std::size_t frames;
    std::size_t frameKeySize;
    std::size_t pages;
    std::size_t pairs;
    std::size_t cap;
    std::size_t capHasValue;
    std::size_t capValue;
    std::size_t navigatedTo;
    std::size_t testMode;
    std::size_t blockingMode;
    std::size_t appBound;
    std::size_t managed;
};

constexpr std::size_t Absent = ~std::size_t{0};
constexpr Layout Layout610{Sdk300, 160, Absent, 16, 24, 32, 64, 16, 40, 24, 40, 48, 56, 64, 72, 8, 80, Absent, 88, 0, 8, 136, 144, 145, 152, Absent};
constexpr Layout Layout400{0x04000000, 160, Absent, 16, 24, 32, 88, 16, 80, 88, 40, 48, 56, 64, 72, 8, 80, Absent, 88, 0, 8, 136, 144, 145, 152, Absent};
constexpr Layout Layout550{0x05500000, 160, Absent, 16, 24, 32, 88, 16, 40, 88, 40, 48, 56, 64, 72, 8, 80, Absent, 88, 0, 8, 136, 144, 145, 152, Absent};
constexpr Layout Layout613{Sdk800, 176, 0, 24, 32, 40, 72, 8, 64, 24, 48, 56, 64, 72, 80, 8, 88, 96, 104, 8, 0, 152, 160, 161, 168, Absent};
constexpr Layout Layout616{Sdk900, 200, 0, 24, 32, 56, 72, 8, 64, 24, 64, 72, 80, 88, 96, 16, 104, 112, 120, 8, 0, 168, 176, 177, 184, 192};

String Text(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

String WideText(std::u16string_view text) {
    return _ZN3WTF10StringImpl6createEPKDsj(text.data(), static_cast<unsigned>(text.size()));
}

std::string Chars(const String& string) {
    if (!string.impl) return "(null)";
    std::string text;
    const auto view = NKWebKit::WtfAbi::ViewOf(string.impl);
    for (unsigned index = 0; index < view.length; ++index) text.push_back(static_cast<char>(NKWebKit::WtfAbi::CodeUnitAt(view, index)));
    return text;
}

struct Memory {
    alignas(16) std::array<std::byte, 216> bytes{};

    template<typename T>
    T& At(std::size_t offset) {
        return *reinterpret_cast<T*>(bytes.data() + offset);
    }
    unsigned KeyCount(std::size_t offset) {
        const auto* const table = At<unsigned*>(offset);
        return table ? table[-3] : 0;
    }
    operator void*() {
        return bytes.data();
    }
};

struct Domains {
    std::vector<String> strings;

    Domains(std::initializer_list<std::string_view> names) {
        for (const auto name : names) strings.push_back(Text(name));
    }
    void Pass(void (APS5_VABI* setter)(void*, const StringVector*), void* session) {
        alignas(StringVector) std::array<std::byte, sizeof(StringVector)> storage{};
        auto* const vector = reinterpret_cast<StringVector*>(storage.data());
        vector->buffer = strings.data();
        vector->capacity = static_cast<unsigned>(strings.size());
        vector->size = vector->capacity;
        setter(session, vector);
    }
};

constexpr auto SetBlockAndDelete = _ZN7WebCore21NetworkStorageSession45setPrevalentDomainsToBlockAndDeleteCookiesForERKN3WTF6VectorINS_17RegistrableDomainELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE;
constexpr auto SetBlockButKeep = _ZN7WebCore21NetworkStorageSession43setPrevalentDomainsToBlockButKeepCookiesForERKN3WTF6VectorINS_17RegistrableDomainELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE;
constexpr auto SetWithInteraction = _ZN7WebCore21NetworkStorageSession41setDomainsWithUserInteractionAsFirstPartyERKN3WTF6VectorINS_17RegistrableDomainELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE;
constexpr auto Blocks = _ZNK7WebCore21NetworkStorageSession28shouldBlockThirdPartyCookiesERKNS_17RegistrableDomainE;
constexpr auto BlocksButKeeps = _ZNK7WebCore21NetworkStorageSession55shouldBlockThirdPartyCookiesButKeepFirstPartyCookiesForERKNS_17RegistrableDomainE;
constexpr auto HadInteraction = _ZNK7WebCore21NetworkStorageSession33hasHadUserInteractionAsFirstPartyERKNS_17RegistrableDomainE;
constexpr auto SetCap = _ZN7WebCore21NetworkStorageSession38setCacheMaxAgeCapForPrevalentResourcesEN3WTF7SecondsE;
constexpr auto ResetCap = _ZN7WebCore21NetworkStorageSession40resetCacheMaxAgeCapForPrevalentResourcesEv;
constexpr auto SetBlockingMode = _ZN7WebCore21NetworkStorageSession31setThirdPartyCookieBlockingModeENS_28ThirdPartyCookieBlockingModeE;
constexpr auto RemoveAllAccess = _ZN7WebCore21NetworkStorageSession22removeAllStorageAccessEv;
constexpr auto AccessEntries = _ZNK7WebCore21NetworkStorageSession26getAllStorageAccessEntriesEv;
constexpr auto ResetCrossSiteLoads = _ZN7WebCore21NetworkStorageSession47resetCrossSiteLoadsWithLinkDecorationForTestingEv;
constexpr auto DestroySession = _ZN7WebCore21NetworkStorageSessionD1Ev;
constexpr auto DestroySessionBase = _ZN7WebCore21NetworkStorageSessionD2Ev;

constexpr std::uint64_t EphemeralSession = 0x8000000000000001;

struct LegacySession : Memory {
    LegacySession() {
        bytes.fill(std::byte{0xa5});
        _ZN7WebCore21NetworkStorageSessionC1EN3PAL9SessionIDE(Get(), EphemeralSession);
    }
    ~LegacySession() {
        DestroySession(*this);
    }
    void* Get() {
        return bytes.data();
    }
};

template<typename Query>
bool Ask(Query query, void* session, std::string_view domain) {
    const auto text = Text(domain);
    return query(session, &text);
}

struct Table {
    std::byte* entries;
    std::size_t entrySize;

    Table(std::size_t size, unsigned keyCount) : entrySize(size) {
        constexpr unsigned slots = 8;
        auto* const storage = static_cast<unsigned*>(_ZN3WTF10fastMallocEm(16 + slots * size));
        std::memset(storage, 0, 16 + slots * size);
        storage[1] = keyCount;
        storage[2] = slots - 1;
        storage[3] = slots;
        entries = reinterpret_cast<std::byte*>(storage + 4);
    }
    template<typename T>
    T& At(unsigned slot, std::size_t offset) {
        return *reinterpret_cast<T*>(entries + slot * entrySize + offset);
    }
    void Put(unsigned slot, std::size_t offset, const String& string) {
        string.impl->refCount += 2;
        At<StringImpl*>(slot, offset) = string.impl;
    }
    void MarkDeleted(unsigned slot, std::size_t offset) {
        At<std::uint64_t>(slot, offset) = ~std::uint64_t{0};
    }
};

void TestConstruction(const Layout& layout) {
    ProgramSdkVersion::Set(layout.sdk);
    for (const auto construct : {_ZN7WebCore21NetworkStorageSessionC1EN3PAL9SessionIDE, _ZN7WebCore21NetworkStorageSessionC2EN3PAL9SessionIDE}) {
        Memory memory;
        memory.bytes.fill(std::byte{0xa5});
        construct(memory, 0x1234);
        const std::size_t sessionID = layout.weakPtrFactory == Absent ? 0 : 8;
        Require(memory.At<std::uint64_t>(sessionID) == 0x1234 && memory.At<void*>(sessionID + 8));
        for (const auto offset : {layout.weakPtrFactory, layout.credentialMap, layout.origins, layout.paths, layout.blockAndDelete, layout.blockButKeep, layout.withInteraction, layout.frames, layout.pages, layout.pairs, layout.navigatedTo, layout.appBound, layout.managed})
            Require(offset == Absent || !memory.At<void*>(offset));
        Require(!memory.At<std::uint16_t>(layout.statisticsEnabled) && !memory.At<std::uint16_t>(layout.testMode));
        for (std::size_t index = 0; index < 3; ++index) Require(memory.bytes[layout.cap + 16 * index + layout.capHasValue] == std::byte{});
        for (std::size_t offset = layout.size; offset < memory.bytes.size(); ++offset) Require(memory.bytes[offset] == std::byte{0xa5});
        DestroySessionBase(memory);
    }
    Require(ThrowsInvalidArgument([] { _ZN7WebCore21NetworkStorageSessionC1EN3PAL9SessionIDE(nullptr, 1); }));
    Require(ThrowsInvalidArgument([] { DestroySession(nullptr); }));
}

void TestStatisticsFlags(const Layout& layout) {
    ProgramSdkVersion::Set(layout.sdk);
    constexpr std::byte filling{0xa5};
    const std::size_t offset = layout.statisticsEnabled;
    for (const bool enabled : {true, false}) {
        Memory session;
        session.bytes.fill(filling);
        _ZN7WebCore21NetworkStorageSession32setResourceLoadStatisticsEnabledEb(session, enabled);
        Require(session.bytes[offset] == std::byte{enabled} && session.bytes[offset + 1] == filling);
        Require(_ZNK7WebCore21NetworkStorageSession29resourceLoadStatisticsEnabledEv(session) == enabled);
        session.bytes[offset] = filling;
        _ZN7WebCore21NetworkStorageSession44setResourceLoadStatisticsDebugLoggingEnabledEb(session, enabled);
        Require(session.bytes[offset + 1] == std::byte{enabled} && session.bytes[offset] == filling);
        Require(_ZNK7WebCore21NetworkStorageSession41resourceLoadStatisticsDebugLoggingEnabledEv(session) == enabled);
    }
    for (const auto set : {_ZN7WebCore21NetworkStorageSession32setResourceLoadStatisticsEnabledEb, _ZN7WebCore21NetworkStorageSession44setResourceLoadStatisticsDebugLoggingEnabledEb})
        Require(ThrowsInvalidArgument([&] { set(nullptr, true); }));
}

void TestPageData(const Layout& layout) {
    ProgramSdkVersion::Set(layout.sdk);
    const auto commit = _ZN7WebCore21NetworkStorageSession59didCommitCrossSiteLoadWithDataTransferFromPrevalentResourceERKNS_17RegistrableDomainEN3WTF16ObjectIdentifierINS_18PageIdentifierTypeEEE;
    const auto clearPage = _ZN7WebCore21NetworkStorageSession46clearPageSpecificDataForResourceLoadStatisticsEN3WTF16ObjectIdentifierINS_18PageIdentifierTypeEEE;
    const auto removeFrame = _ZN7WebCore21NetworkStorageSession27removeStorageAccessForFrameEN3WTF16ObjectIdentifierINS_19FrameIdentifierTypeEEENS2_INS_18PageIdentifierTypeEEE;
    const auto domain = Text("later.example");
    Memory session;
    commit(session, &domain, 4);
    commit(session, &domain, 5);
    Require(session.KeyCount(layout.navigatedTo) == 2 && domain.impl->refCount == 6);
    session.bytes[layout.testMode] = std::byte{1};
    clearPage(session, 4);
    Require(session.KeyCount(layout.navigatedTo) == 2);
    session.bytes[layout.testMode] = std::byte{};
    clearPage(session, 4);
    Require(session.KeyCount(layout.navigatedTo) == 1 && domain.impl->refCount == 4);
    clearPage(session, 5);
    Require(domain.impl->refCount == 2);

    if (layout.sdk == Sdk900) {
        Require(StopsByName([&] { removeFrame(session, 1, 2); }, "removeStorageAccessForFrame"));
        return;
    }
    Table granted(16, 8);
    Table pages(16, 8);
    for (unsigned slot = 0; slot < 8; ++slot) {
        granted.At<std::uint64_t>(slot, 0) = 20 + slot;
        granted.Put(slot, 8, domain);
        pages.At<std::uint64_t>(slot, 0) = 40 + slot;
    }
    pages.At<void*>(3, 8) = granted.entries;
    session.At<void*>(layout.frames) = pages.entries;
    removeFrame(session, 22, 43);
    Require(session.KeyCount(layout.frames) == 8 && domain.impl->refCount == 2 + 2 * 7);
    Require(granted.At<std::uint64_t>(2, 0) == ~std::uint64_t{0} && granted.At<std::uint64_t>(1, 0) == 21);
    RemoveAllAccess(session);
    Require(!session.At<void*>(layout.frames) && domain.impl->refCount == 2);
}

void TestDomainLists(const Layout& layout) {
    ProgramSdkVersion::Set(layout.sdk);
    Memory session;
    const bool ignoresCase = layout.sdk >= Sdk800;
    Domains first{"ads.example", "Tracker.Example", "ads.example"};
    first.Pass(SetBlockAndDelete, session);
    Require(session.KeyCount(layout.blockAndDelete) == 2 && !session.At<void*>(layout.blockButKeep) && !session.At<void*>(layout.withInteraction));
    Require(!Ask(Blocks, session, "ads.example"));
    session.bytes[layout.statisticsEnabled] = std::byte{1};
    Require(Ask(Blocks, session, "ads.example") && !Ask(BlocksButKeeps, session, "ads.example"));
    Require(Ask(Blocks, session, "Tracker.Example") && Ask(Blocks, session, "tracker.example") == ignoresCase && Ask(Blocks, session, "ADS.example") == ignoresCase);
    const auto wide = WideText(u"ads.example");
    Require(Blocks(session, &wide));
    Require(!Ask(Blocks, session, "") && !Ask(Blocks, session, "other.example"));
    const String null;
    Require(!Blocks(session, &null) && !BlocksButKeeps(session, &null) && !HadInteraction(session, &null));

    Domains kept{"keep.example", "nullOrigin"};
    kept.Pass(SetBlockButKeep, session);
    Require(session.KeyCount(layout.blockButKeep) == 2);
    Require(Ask(Blocks, session, "keep.example") && Ask(BlocksButKeeps, session, "keep.example"));
    Require(!Ask(Blocks, session, "nullOrigin") && !Ask(BlocksButKeeps, session, "nullOrigin"));
    session.bytes[layout.statisticsEnabled] = std::byte{};
    Require(!Ask(BlocksButKeeps, session, "keep.example"));

    Domains visited{"visited.example"};
    visited.Pass(SetWithInteraction, session);
    Require(Ask(HadInteraction, session, "visited.example") && !Ask(HadInteraction, session, "ads.example") && !Ask(HadInteraction, session, "nullOrigin"));

    Domains many{};
    for (unsigned index = 0; index < 100; ++index) many.strings.push_back(Text("site" + std::to_string(index) + ".example"));
    many.Pass(SetBlockAndDelete, session);
    Require(session.KeyCount(layout.blockAndDelete) == 100 && first.strings[0].impl->refCount == 2);
    session.bytes[layout.statisticsEnabled] = std::byte{1};
    for (unsigned index = 0; index < 100; ++index) Require(Ask(Blocks, session, "site" + std::to_string(index) + ".example"));
    Require(!Ask(Blocks, session, "ads.example") && !Ask(Blocks, session, "site100.example"));

    Domains none{};
    for (const auto setter : {SetBlockAndDelete, SetBlockButKeep, SetWithInteraction}) none.Pass(setter, session);
    Require(!session.At<void*>(layout.blockAndDelete) && !session.At<void*>(layout.blockButKeep) && !session.At<void*>(layout.withInteraction));
    for (const auto& string : many.strings) Require(string.impl->refCount == 2);

    Domains withNull{};
    withNull.strings.emplace_back();
    Require(ThrowsInvalidArgument([&] { withNull.Pass(SetBlockAndDelete, session); }));
    Require(ThrowsInvalidArgument([&] { SetBlockAndDelete(session, nullptr); }));
    Require(ThrowsInvalidArgument([&] { Blocks(session, nullptr); }));
}

void TestSharedState(const Layout& layout) {
    ProgramSdkVersion::Set(layout.sdk);
    Memory session;
    session.bytes.fill(std::byte{0xa5});
    SetCap(session, 12.5);
    Require(session.At<double>(layout.cap + layout.capValue) == 12.5 && session.bytes[layout.cap + layout.capHasValue] == std::byte{1});
    ResetCap(session);
    Require(session.bytes[layout.cap + layout.capHasValue] == std::byte{});
    SetBlockingMode(session, 3);
    Require(session.bytes[layout.blockingMode] == std::byte{3} && session.bytes[layout.blockingMode + 1] == std::byte{0xa5});
    session.At<void*>(layout.navigatedTo) = nullptr;
    ResetCrossSiteLoads(session);
    Require(!session.At<void*>(layout.navigatedTo) && session.bytes[layout.testMode] == std::byte{1} && session.bytes[layout.testMode - 1] == std::byte{});

    const auto domain = Text("granted.example");
    const auto other = Text("other.example");
    session.bytes.fill(std::byte{});
    Table navigated(16, 1);
    navigated.At<std::uint64_t>(2, 0) = 7;
    navigated.Put(2, 8, domain);
    navigated.MarkDeleted(5, 0);
    session.At<void*>(layout.navigatedTo) = navigated.entries;
    ResetCrossSiteLoads(session);
    Require(!session.At<void*>(layout.navigatedTo) && domain.impl->refCount == 2);

    const auto fillAccess = [&] {
        Table inner(layout.frameKeySize + 8, 2);
        inner.At<std::uint64_t>(1, 0) = 3;
        inner.Put(1, layout.frameKeySize, domain);
        inner.At<std::uint64_t>(4, 0) = 9;
        inner.Put(4, layout.frameKeySize, other);
        inner.MarkDeleted(6, layout.frameKeySize - 8);
        Table second(layout.frameKeySize + 8, 1);
        second.At<std::uint64_t>(0, layout.frameKeySize - 8) = 5;
        second.Put(0, layout.frameKeySize, domain);
        Table frames(16, 3);
        frames.At<std::uint64_t>(3, 0) = 1;
        frames.At<void*>(3, 8) = inner.entries;
        frames.At<std::uint64_t>(4, 0) = 2;
        frames.At<void*>(4, 8) = nullptr;
        frames.At<std::uint64_t>(6, 0) = 3;
        frames.At<void*>(6, 8) = second.entries;
        frames.MarkDeleted(7, 0);
        session.At<void*>(layout.frames) = frames.entries;
        Table byDomain(16, 1);
        byDomain.Put(5, 0, domain);
        byDomain.Put(5, 8, other);
        byDomain.MarkDeleted(1, 0);
        Table pages(16, 1);
        pages.At<std::uint64_t>(0, 0) = 1;
        pages.At<void*>(0, 8) = byDomain.entries;
        session.At<void*>(layout.pages) = pages.entries;
        if (layout.pairs == Absent) return;
        Table set(8, 1);
        set.Put(3, 0, other);
        Table pairs(16, 1);
        pairs.Put(2, 0, domain);
        pairs.At<void*>(2, 8) = set.entries;
        session.At<void*>(layout.pairs) = pairs.entries;
    };
    Require(!AccessEntries(session).size);
    fillAccess();
    {
        const auto entries = AccessEntries(session);
        Require(entries.size == 3 && entries.capacity >= 3);
        Require(entries.buffer[0].impl == domain.impl && entries.buffer[1].impl == other.impl && entries.buffer[2].impl == domain.impl);
    }
    RemoveAllAccess(session);
    Require(!session.At<void*>(layout.frames) && !session.At<void*>(layout.pages) && (layout.pairs == Absent || !session.At<void*>(layout.pairs)));
    Require(domain.impl->refCount == 2 && other.impl->refCount == 2);

    for (const auto destroy : {DestroySession, DestroySessionBase}) {
        fillAccess();
        for (const auto offset : {layout.blockAndDelete, layout.blockButKeep, layout.withInteraction, layout.appBound, layout.managed}) {
            if (offset == Absent) continue;
            Table set(8, 1);
            set.Put(6, 0, domain);
            set.MarkDeleted(2, 0);
            session.At<void*>(offset) = set.entries;
        }
        Table last(16, 1);
        last.At<std::uint64_t>(1, 0) = 1;
        last.Put(1, 8, other);
        session.At<void*>(layout.navigatedTo) = last.entries;
        struct WeakImpl {
            unsigned references;
            void* pointer;
        } shared{2, session.bytes.data()};
        if (layout.weakPtrFactory != Absent) session.At<std::uint64_t>(layout.weakPtrFactory) = reinterpret_cast<std::uintptr_t>(&shared) | (layout.sdk == Sdk900 ? std::uint64_t{0x1234} << 48 : 0);
        Require(domain.impl->refCount > 10 && other.impl->refCount >= 6);
        destroy(session);
        Require(domain.impl->refCount == 2 && other.impl->refCount == 2);
        Require(layout.weakPtrFactory == Absent ? shared.references == 2 && shared.pointer : shared.references == 1 && !shared.pointer);
        session.bytes.fill(std::byte{});
    }
}

void TestCredentialStorage(const Layout& layout) {
    ProgramSdkVersion::Set(layout.sdk);
    const auto text = Text("credential");
    const bool hasCredentialCertificate = layout.credentialSize > 24;
    const auto fill = [&](Memory& session) {
        Table credentials(8 + layout.spaceSize + layout.credentialSize, 1);
        credentials.Put(3, 0, text);
        credentials.Put(3, 8, text);
        credentials.Put(3, 8 + layout.realm, text);
        credentials.Put(3, 8 + layout.certificateString, text);
        credentials.Put(3, 8 + layout.spaceSize, text);
        credentials.Put(3, 8 + layout.spaceSize + 8, text);
        if (hasCredentialCertificate) {
            credentials.At<bool>(3, 8 + layout.spaceSize + 24) = true;
            credentials.Put(3, 8 + layout.spaceSize + 40, text);
            credentials.Put(3, 8 + layout.spaceSize + 80, text);
        }
        credentials.MarkDeleted(4, 0);
        session.At<void*>(layout.credentialMap) = credentials.entries;
        Table paths(8 + layout.spaceSize, 1);
        paths.Put(7, 0, text);
        paths.Put(7, 8, text);
        paths.MarkDeleted(0, 0);
        session.At<void*>(layout.paths) = paths.entries;
        if (layout.sdk != Sdk900) {
            Table origins(8, 1);
            origins.Put(1, 0, text);
            session.At<void*>(layout.origins) = origins.entries;
            return;
        }
        auto** const slots = static_cast<StringImpl**>(_ZN3WTF10fastMallocEm(4 * sizeof(StringImpl*)));
        slots[0] = slots[1] = slots[3] = nullptr;
        slots[2] = text.impl;
        text.impl->refCount += 2;
        session.At<StringImpl**>(layout.origins) = slots;
        session.At<unsigned>(layout.origins + 8) = 4;
        session.At<unsigned>(layout.origins + 12) = 1;
    };
    Memory session;
    fill(session);
    Require(text.impl->refCount == 2 + 2 * (hasCredentialCertificate ? 11 : 9));
    _ZN7WebCore17CredentialStorage16clearCredentialsEv(session.bytes.data() + layout.credentialMap);
    Require(text.impl->refCount == 2);
    Require(!session.At<void*>(layout.credentialMap) && !session.At<void*>(layout.origins) && !session.At<void*>(layout.paths));
    if (layout.sdk == Sdk900) Require(!session.At<std::uint64_t>(layout.origins + 8));
    _ZN7WebCore17CredentialStorage16clearCredentialsEv(session.bytes.data() + layout.credentialMap);
    fill(session);
    DestroySession(session);
    Require(text.impl->refCount == 2);
    void* origins = &session;
    Require(_ZN7WebCore17CredentialStorage29originsWithSessionCredentialsEv(&origins) == &origins && !origins);
    Require(ThrowsInvalidArgument([] { _ZN7WebCore17CredentialStorage16clearCredentialsEv(nullptr); }));
}

constexpr LegacyOptionalIdentifier None{false, 0};

bool HasAccess(LegacySession& session, std::string_view resource, std::string_view firstParty, LegacyOptionalIdentifier frame, std::uint64_t page) {
    const auto resourceDomain = Text(resource);
    const auto firstPartyDomain = Text(firstParty);
    return _ZNK7WebCore21NetworkStorageSession16hasStorageAccessERKNS_17RegistrableDomainES3_N3WTF8OptionalINS4_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS6_INS_18PageIdentifierTypeEEE(session, &resourceDomain, &firstPartyDomain, &frame, page);
}

void Grant(LegacySession& session, std::string_view resource, std::string_view firstParty, LegacyOptionalIdentifier frame, std::uint64_t page) {
    const auto resourceDomain = Text(resource);
    const auto firstPartyDomain = Text(firstParty);
    _ZN7WebCore21NetworkStorageSession18grantStorageAccessERKNS_17RegistrableDomainES3_N3WTF8OptionalINS4_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS6_INS_18PageIdentifierTypeEEE(session, &resourceDomain, &firstPartyDomain, &frame, page);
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
        NKWebKit::WtfAbi::Release(url.impl);
    }
};

void TestCacheAgeCap() {
    using RegisterPair = NKWebKit::WebCoreAbi::ReturnedPair (APS5_VABI*)(const void*, const void*);
    const auto maxAgeCap = _ZN7WebCore21NetworkStorageSession14maxAgeCacheCapERKNS_15ResourceRequestE;
    const Address site("https://www.site.example/page");
    const Address tracker("https://cdn.tracker.example/pixel");
    for (const auto* layout : {&Layout610, &Layout400, &Layout613}) {
        ProgramSdkVersion::Set(layout->sdk);
        Memory session;
        alignas(8) std::array<std::byte, sizeof(LegacyResourceRequestBase)> memory{};
        auto* const request = reinterpret_cast<LegacyResourceRequestBase*>(memory.data());
        request->url = tracker.url;
        request->firstPartyForCookies = site.url;
        const auto cap = [&]() -> std::pair<bool, double> {
            if (layout != &Layout613) {
                LegacyOptionalSeconds result{true, 77};
                const auto returned = maxAgeCap(&result, session, request);
                Require(returned.first == reinterpret_cast<std::uint64_t>(&result) && (result.hasValue || result.value == 77));
                return {result.hasValue, result.value};
            }
            const auto returned = reinterpret_cast<RegisterPair>(maxAgeCap)(session, request);
            return {static_cast<unsigned char>(returned.second) != 0, std::bit_cast<double>(returned.first)};
        };
        Require(!cap().first && !request->resourceRequestUpdated);
        SetCap(session, 5.25);
        Require(!cap().first);
        session.bytes[layout->statisticsEnabled] = std::byte{1};
        Require((cap() == std::pair{true, 5.25}) && request->resourceRequestUpdated);
        request->url = site.url;
        Require(!cap().first);
        request->url = tracker.url;
        SetBlockingMode(session, 3);
        Require(!cap().first);
        Domains prevalent{"tracker.example"};
        prevalent.Pass(SetBlockAndDelete, session);
        Require(cap().first);
        ResetCap(session);
        Require(!cap().first);
        Domains none{};
        none.Pass(SetBlockAndDelete, session);
        if (layout != &Layout613) {
            LegacyOptionalSeconds result{};
            Require(ThrowsInvalidArgument([&] { maxAgeCap(nullptr, session, request); }) && ThrowsInvalidArgument([&] { maxAgeCap(&result, nullptr, request); }));
            SetCap(session, 1);
            Require(ThrowsInvalidArgument([&] { maxAgeCap(&result, session, nullptr); }));
        } else {
            Require(ThrowsInvalidArgument([&] { maxAgeCap(nullptr, request, nullptr); }));
            SetCap(session, 1);
            Require(ThrowsInvalidArgument([&] { maxAgeCap(session, nullptr, nullptr); }));
        }
    }
    ProgramSdkVersion::Set(Sdk900);
    Memory session;
    Require(StopsByName([&] { maxAgeCap(session, session, session); }, "maxAgeCacheCap"));
}

void TestStorageAccess() {
    ProgramSdkVersion::Set(Sdk300);
    LegacySession session;
    constexpr LegacyOptionalIdentifier frame{true, 11};
    constexpr LegacyOptionalIdentifier otherFrame{true, 12};
    Require(!HasAccess(session, "r.example", "f.example", frame, 1));
    Grant(session, "r.example", "f.example", frame, 1);
    Require(session.KeyCount(72) == 1 && !session.At<void*>(80));
    Require(HasAccess(session, "r.example", "f.example", frame, 1) && HasAccess(session, "r.example", "", frame, 1));
    Require(!HasAccess(session, "r.example", "f.example", otherFrame, 1) && !HasAccess(session, "r.example", "f.example", frame, 2));
    Require(!HasAccess(session, "R.example", "f.example", frame, 1) && !HasAccess(session, "r.example", "f.example", None, 1));
    Grant(session, "s.example", "f.example", frame, 1);
    Require(!HasAccess(session, "r.example", "f.example", frame, 1) && HasAccess(session, "s.example", "f.example", frame, 1));

    Grant(session, "p.example", "f.example", None, 1);
    Require(session.KeyCount(80) == 1);
    Require(HasAccess(session, "p.example", "f.example", None, 1) && HasAccess(session, "p.example", "f.example", frame, 1));
    Require(!HasAccess(session, "p.example", "g.example", None, 1) && !HasAccess(session, "p.example", "F.example", None, 1) && !HasAccess(session, "p.example", "f.example", None, 2));
    Grant(session, "q.example", "f.example", None, 1);
    Require(!HasAccess(session, "p.example", "f.example", None, 1) && HasAccess(session, "q.example", "f.example", None, 1));
    Grant(session, "q.example", "", None, 5);
    Grant(session, "q.example", "nullOrigin", None, 5);
    Require(session.KeyCount(80) == 1 && !HasAccess(session, "q.example", "nullOrigin", None, 5));
    const auto clearPage = _ZN7WebCore21NetworkStorageSession46clearPageSpecificDataForResourceLoadStatisticsEN3WTF16ObjectIdentifierINS_18PageIdentifierTypeEEE;
    Grant(session, "q.example", "nullOrigins", None, 5);
    Require(session.KeyCount(80) == 2 && HasAccess(session, "q.example", "nullOrigins", None, 5));
    const auto grantedDomain = Text("q.example");
    const NKWebKit::WtfAbi::String noDomain{};
    Require(!_ZNK7WebCore21NetworkStorageSession16hasStorageAccessERKNS_17RegistrableDomainES3_N3WTF8OptionalINS4_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS6_INS_18PageIdentifierTypeEEE(session, &grantedDomain, &noDomain, &None, 5));
    clearPage(session, 5);
    Require(session.KeyCount(80) == 1);

    for (std::uint64_t number = 1; number <= 40; ++number) Grant(session, "many.example", "", {true, number + 100}, 3);
    for (std::uint64_t number = 1; number <= 40; ++number) Require(HasAccess(session, "many.example", "", {true, number + 100}, 3));
    Require(AccessEntries(session).size == 41 && !HasAccess(session, "many.example", "", {true, 141}, 3));
    const auto removeFrame = _ZN7WebCore21NetworkStorageSession27removeStorageAccessForFrameEN3WTF16ObjectIdentifierINS_19FrameIdentifierTypeEEENS2_INS_18PageIdentifierTypeEEE;
    removeFrame(session, 101, 9);
    removeFrame(session, 101, 3);
    removeFrame(session, 101, 3);
    Require(!HasAccess(session, "many.example", "", {true, 101}, 3) && HasAccess(session, "many.example", "", {true, 102}, 3) && AccessEntries(session).size == 40);

    const auto toDomain = Text("to.example");
    const auto laterDomain = Text("later.example");
    const auto commit = _ZN7WebCore21NetworkStorageSession59didCommitCrossSiteLoadWithDataTransferFromPrevalentResourceERKNS_17RegistrableDomainEN3WTF16ObjectIdentifierINS_18PageIdentifierTypeEEE;
    commit(session, &toDomain, 1);
    commit(session, &laterDomain, 1);
    commit(session, &laterDomain, 2);
    Require(session.KeyCount(136) == 2 && toDomain.impl->refCount == 4 && laterDomain.impl->refCount == 4);
    clearPage(session, 1);
    Require(!session.KeyCount(80) && session.KeyCount(72) == 1 && session.KeyCount(136) == 1 && toDomain.impl->refCount == 2);
    Require(!HasAccess(session, "s.example", "f.example", frame, 1) && !HasAccess(session, "q.example", "f.example", None, 1));
    session.bytes[144] = std::byte{1};
    clearPage(session, 2);
    clearPage(session, 3);
    Require(session.KeyCount(136) == 1 && laterDomain.impl->refCount == 4 && !session.KeyCount(72));
    RemoveAllAccess(session);
    ResetCrossSiteLoads(session);
    Require(!session.At<void*>(72) && !session.At<void*>(80) && !session.At<void*>(136) && laterDomain.impl->refCount == 2);
}

bool BlocksCookies(LegacySession& session, std::string_view firstParty, std::string_view resource, LegacyOptionalIdentifier frame = None, LegacyOptionalIdentifier page = None, bool relax = false) {
    const Address firstPartyUrl(firstParty);
    const Address resourceUrl(resource);
    const bool blocks = _ZNK7WebCore21NetworkStorageSession18shouldBlockCookiesERKN3WTF3URLES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS5_INS6_INS_18PageIdentifierTypeEEEEENS_35ShouldRelaxThirdPartyCookieBlockingE(session, &firstPartyUrl.url, &resourceUrl.url, &frame, &page, relax);
    alignas(8) std::array<std::byte, sizeof(LegacyResourceRequestBase)> memory{};
    auto* const request = reinterpret_cast<LegacyResourceRequestBase*>(memory.data());
    request->url = resourceUrl.url;
    request->firstPartyForCookies = firstPartyUrl.url;
    Require(blocks == _ZNK7WebCore21NetworkStorageSession18shouldBlockCookiesERKNS_15ResourceRequestEN3WTF8OptionalINS4_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS5_INS6_INS_18PageIdentifierTypeEEEEENS_35ShouldRelaxThirdPartyCookieBlockingE(session, request, &frame, &page, relax));
    Require(request->resourceRequestUpdated);
    if (relax || page.engaged) return blocks;
    LegacyOptionalSeconds cap{true, 77};
    const auto maxAgeCap = _ZN7WebCore21NetworkStorageSession14maxAgeCacheCapERKNS_15ResourceRequestE;
    ResetCap(session);
    Require(maxAgeCap(&cap, session, request).first == reinterpret_cast<std::uint64_t>(&cap) && !cap.hasValue);
    SetCap(session, 5.25);
    maxAgeCap(&cap, session, request);
    Require(cap.hasValue == blocks && (!blocks || cap.value == 5.25));
    return blocks;
}

void SetAppBound(LegacySession& session, std::initializer_list<std::string_view> names) {
    Table set(8, static_cast<unsigned>(names.size()));
    for (const auto name : names) {
        const auto domain = Text(name);
        unsigned slot = _ZNK3WTF10StringImpl12hashSlowCaseEv(domain.impl) & 7;
        const unsigned step = NKWebKit::WtfAbi::DoubleHash(_ZNK3WTF10StringImpl12hashSlowCaseEv(domain.impl)) | 1;
        while (set.At<void*>(slot, 0)) slot = (slot + step) & 7;
        set.Put(slot, 0, domain);
    }
    void* table = set.entries;
    _ZN7WebCore21NetworkStorageSession18setAppBoundDomainsEON3WTF7HashSetINS_17RegistrableDomainENS1_11DefaultHashIS3_EENS1_10HashTraitsIS3_EEEE(session, &table);
    Require(!table && session.At<void*>(152) == set.entries);
}

void TestCookieBlocking() {
    ProgramSdkVersion::Set(Sdk300);
    LegacySession session;
    constexpr std::string_view site = "https://www.site.example/page";
    constexpr std::string_view tracker = "https://cdn.tracker.example/pixel";
    Require(!BlocksCookies(session, site, tracker));
    const auto* const marked = ResourceRequestPrograms::MarkedRequest<LegacyResourceRequestBase>();
    Require(!_ZNK7WebCore21NetworkStorageSession18shouldBlockCookiesERKNS_15ResourceRequestEN3WTF8OptionalINS4_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS5_INS6_INS_18PageIdentifierTypeEEEEENS_35ShouldRelaxThirdPartyCookieBlockingE(session, marked, &None, &None, false));
    session.bytes[40] = std::byte{1};
    Require(BlocksCookies(session, site, tracker) && !BlocksCookies(session, site, tracker, None, None, true));
    Require(!BlocksCookies(session, site, "https://static.site.example/") && !BlocksCookies(session, "about:blank", tracker) && !BlocksCookies(session, site, "data:,x"));
    Grant(session, "tracker.example", "site.example", {true, 4}, 6);
    Require(!BlocksCookies(session, site, tracker, {true, 4}, {true, 6}) && BlocksCookies(session, site, tracker, {true, 4}) && BlocksCookies(session, site, tracker, {true, 5}, {true, 6}));
    Require(BlocksCookies(session, site, tracker, None, {true, 6}) && BlocksCookies(session, site, tracker, {true, 4}, {false, 6}));

    SetBlockingMode(session, 1);
    Require(BlocksCookies(session, site, tracker));
    SetAppBound(session, {"site.example"});
    Require(BlocksCookies(session, site, tracker) && BlocksCookies(session, tracker, site));
    SetAppBound(session, {"site.example", "tracker.example"});
    Require(!BlocksCookies(session, site, tracker));
    _ZN7WebCore21NetworkStorageSession20resetAppBoundDomainsEv(session);
    Require(!session.At<void*>(152) && BlocksCookies(session, site, tracker));

    SetBlockingMode(session, 2);
    Require(BlocksCookies(session, site, tracker));
    Domains visited{"site.example"};
    visited.Pass(SetWithInteraction, session);
    Require(!BlocksCookies(session, site, tracker) && BlocksCookies(session, tracker, site));
    Domains prevalent{"tracker.example"};
    prevalent.Pass(SetBlockAndDelete, session);
    Require(BlocksCookies(session, site, tracker));

    SetBlockingMode(session, 3);
    Require(BlocksCookies(session, site, tracker) && !BlocksCookies(session, tracker, site));
    Domains none{};
    none.Pass(SetBlockAndDelete, session);
    Require(!BlocksCookies(session, site, tracker));
    prevalent.Pass(SetBlockButKeep, session);
    Require(BlocksCookies(session, site, tracker));
    SetBlockingMode(session, 4);
    Require(!BlocksCookies(session, site, tracker));

    const LegacyOptionalSeconds cap{true, 70};
    const LegacyOptionalSeconds noCap{false, 0};
    const auto setAgeCap = _ZN7WebCore21NetworkStorageSession29setAgeCapForClientSideCookiesEN3WTF8OptionalINS1_7SecondsEEE;
    setAgeCap(session, &cap);
    Require(session.bytes[104] == std::byte{1} && session.At<double>(112) == 70 && session.bytes[120] == std::byte{1} && session.At<double>(128) == 10);
    setAgeCap(session, &noCap);
    Require(session.bytes[104] == std::byte{} && session.bytes[120] == std::byte{});
}

struct Recorded {
    static inline std::string events;

    template<typename... Arguments>
    struct Handler {
        using Callable = typename CompletionHandler<Arguments...>::Callable;

        static void APS5_VABI Complete(Callable*) {
            events += "complete;";
        }
        static void APS5_VABI Delete(Callable*) {
            events += "delete;";
        }
        static void APS5_VABI Call(Callable*, Arguments... arguments) {
            events += "call";
            ((events += arguments ? " true" : " false"), ...);
            events += ';';
        }
        static constexpr typename CompletionHandler<Arguments...>::Vtable Functions{Complete, Delete, Call};
    };
};

void TestCompletionHandlers() {
    const auto domain = Text("a.example");
    Recorded::Handler<>::Callable plain{&Recorded::Handler<>::Functions};
    CompletionHandler<> handler{&plain};
    const auto setStrict = _ZN7WebCore21NetworkStorageSession29setAllCookiesToSameSiteStrictERKNS_17RegistrableDomainEON3WTF17CompletionHandlerIFvvEEE;
    setStrict(nullptr, &domain, &handler);
    Require(Recorded::events == "call;delete;" && !handler.callable);
    Require(ThrowsInvalidArgument([&] { setStrict(nullptr, &domain, &handler); }) && ThrowsInvalidArgument([&] { setStrict(nullptr, &domain, nullptr); }));
    Recorded::events.clear();
    Recorded::Handler<bool>::Callable withAnswer{&Recorded::Handler<bool>::Functions};
    CompletionHandler<bool> answer{&withAnswer};
    _ZNK7WebCore21NetworkStorageSession10hasCookiesERKNS_17RegistrableDomainEON3WTF17CompletionHandlerIFvbEEE(nullptr, &domain, &answer);
    Require(Recorded::events == "call false;delete;" && !answer.callable);
}

}  // namespace

int main() {
    ProgramSdkVersion::Set(Sdk300);
    for (const auto* layout : {&Layout610, &Layout400, &Layout550, &Layout613, &Layout616}) {
        TestConstruction(*layout);
        TestStatisticsFlags(*layout);
        TestPageData(*layout);
        TestDomainLists(*layout);
        TestSharedState(*layout);
        TestCredentialStorage(*layout);
    }
    TestCacheAgeCap();
    TestStorageAccess();
    TestCookieBlocking();
    TestCompletionHandlers();
    std::puts("network storage session: ok");
    return 0;
}
