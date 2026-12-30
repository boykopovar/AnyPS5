#pragma once

#include "prx/libSceNKWebKit/include/ProtectionSpaceCompareExports.hpp"
#include "prx/libSceNKWebKit/src/NetworkValueAbi.hpp"
#include "prx/libSceNKWebKit/src/ReturnedPair.hpp"
#include "prx/libSceNKWebKit/src/SecurityOriginAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfHasher.hpp"
#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"
#include "prx/libSceNKWebKit/src/WtfRobinHoodTable.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace NKWebKit::NetworkAbi {

inline WtfAbi::StringImpl* DeletedString() {
    return reinterpret_cast<WtfAbi::StringImpl*>(~std::uintptr_t{0});
}

inline const WtfAbi::StringImpl* CheckedKey(const WtfAbi::StringImpl* key) {
    if (!key) throw std::invalid_argument("null WTF::String or WebCore::RegistrableDomain as the key of a hash table");
    return key;
}

inline bool SameText(const WtfAbi::String& left, const WtfAbi::String& right) {
    return _ZN3WTF5equalEPKNS_10StringImplES2_(left.impl, right.impl);
}

struct StringKey {
    using Storage = WtfAbi::String;
    using Key = const WtfAbi::StringImpl*;

    static unsigned Hash(Key key) {
        const unsigned cached = CheckedKey(key)->hashAndFlags >> 8;
        return cached ? cached : _ZNK3WTF10StringImpl12hashSlowCaseEv(key);
    }
    static bool Equal(Key left, Key right) {
        return _ZN3WTF5equalEPKNS_10StringImplES2_(left, right);
    }
    static bool IsEmpty(const Storage& storage) {
        return !storage.impl;
    }
    static bool IsDeleted(const Storage& storage) {
        return storage.impl == DeletedString();
    }
    static Key KeyOf(const Storage& storage) {
        return storage.impl;
    }
    static void Store(Storage& storage, Key key) {
        auto* const impl = const_cast<WtfAbi::StringImpl*>(key);
        impl->refCount += 2;
        storage.impl = impl;
    }
    static void MarkDeleted(Storage& storage) {
        storage.impl = DeletedString();
    }
};

struct CaseInsensitiveDomainKey : StringKey {
    static unsigned Hash(Key key) {
        const auto lowercase = _ZN3WTF10StringImpl23convertToASCIILowercaseEv(CheckedKey(key));
        return StringKey::Hash(lowercase.impl);
    }
    static bool Equal(Key left, Key right) {
        return _ZN3WTF22equalIgnoringASCIICaseEPKNS_10StringImplES2_(left, right);
    }
};

struct IdentifierKey {
    using Storage = std::uint64_t;
    using Key = std::uint64_t;

    static unsigned Hash(Key key) {
        return WtfAbi::HashPointer(reinterpret_cast<const void*>(key));
    }
    static bool Equal(Key left, Key right) {
        return left == right;
    }
    static bool IsEmpty(Storage storage) {
        return !storage;
    }
    static bool IsDeleted(Storage storage) {
        return storage == ~Storage{0};
    }
    static Key KeyOf(Storage storage) {
        return storage;
    }
    static void Store(Storage& storage, Key key) {
        storage = key;
    }
    static void MarkDeleted(Storage& storage) {
        storage = ~Storage{0};
    }
};

struct ProcessIdentifierKey {
    struct Storage {
        std::uint64_t object;
        std::uint64_t process;
    };
    using Key = Storage;

    static bool IsEmpty(const Storage& storage) {
        return !storage.object && !storage.process;
    }
    static bool IsDeleted(const Storage& storage) {
        return storage.process == ~std::uint64_t{0};
    }
};

template<typename TSpace>
bool IsProxy(const TSpace& space) {
    return space.serverType >= ProtectionSpace::ServerProxyHTTP && space.serverType <= ProtectionSpace::ServerProxySOCKS;
}

inline unsigned HashOf(const ProtectionSpace& space) {
    WtfAbi::Hasher hasher;
    hasher.Add(space.host);
    hasher.Add(static_cast<std::uint32_t>(space.port));
    hasher.Add(std::uint32_t{space.serverType});
    hasher.Add(std::uint32_t{space.authenticationScheme});
    if (!IsProxy(space)) hasher.Add(space.realm);
    return hasher.Hash();
}

inline std::uint32_t HashOrZero(const WtfAbi::String& string) {
    return string.impl ? StringKey::Hash(string.impl) : 0;
}

template<typename TCertificateInfo>
unsigned HashOf(const LegacyProtectionSpaceWith<TCertificateInfo>& space) {
    WtfAbi::Hasher hasher;
    hasher.Add(HashOrZero(space.host));
    hasher.Add(static_cast<std::uint32_t>(space.port));
    hasher.Add(space.serverType);
    hasher.Add(space.authenticationScheme);
    if (!IsProxy(space)) hasher.Add(HashOrZero(space.realm));
    return hasher.Hash();
}

template<typename TSpace>
struct CredentialKey {
    struct Storage {
        WtfAbi::String partition;
        TSpace space;
    };
    struct Key {
        const WtfAbi::StringImpl* partition;
        const TSpace* space;
    };

    static unsigned Hash(const Key& key) {
        return WtfAbi::PairHash(StringKey::Hash(key.partition), HashOf(*key.space));
    }
    static bool Equal(const Key& left, const Key& right) {
        return StringKey::Equal(left.partition, right.partition)
            && _ZN7WebCore19ProtectionSpaceBase7compareERKNS_15ProtectionSpaceES3_(
                reinterpret_cast<const WebCoreAbi::ProtectionSpace*>(left.space), reinterpret_cast<const WebCoreAbi::ProtectionSpace*>(right.space));
    }
    static bool IsEmpty(const Storage& storage) {
        return !storage.partition.impl && !storage.space.host.impl && !storage.space.realm.impl;
    }
    static bool IsDeleted(const Storage& storage) {
        return storage.partition.impl == DeletedString();
    }
    static Key KeyOf(const Storage& storage) {
        return {storage.partition.impl, &storage.space};
    }
    static void Store(Storage& storage, const Key& key) {
        StringKey::Store(storage.partition, key.partition);
        storage.space = *key.space;
    }
    static void MarkDeleted(Storage& storage) {
        StringKey::MarkDeleted(storage.partition);
    }
};

template<typename TPort>
struct OriginWith {
    WtfAbi::String protocol;
    WtfAbi::String host;
    TPort port;
};

struct LegacyOptionalPort {
    bool hasValue;
    std::uint16_t value;
};

using LegacyOrigin = OriginWith<LegacyOptionalPort>;
using Origin = OriginWith<WebCoreAbi::OptionalPort>;

struct Origin616 {
    Origin tuple;
    std::uint32_t index;
};

template<typename TOrigin>
auto& TupleOf(TOrigin& origin) {
    if constexpr (requires { origin.tuple; }) return origin.tuple;
    else return origin;
}

template<typename TPort>
unsigned HashOf(const OriginWith<TPort>& origin) {
    WtfAbi::Hasher hasher;
    hasher.Add(HashOrZero(origin.protocol));
    hasher.Add(HashOrZero(origin.host));
    hasher.Add(std::uint32_t{origin.port.hasValue ? origin.port.value : std::uint16_t{}});
    return hasher.Hash();
}

inline unsigned HashOf(const Origin616& origin) {
    WtfAbi::Hasher hasher;
    hasher.Add(origin.index);
    hasher.Add(std::uint32_t{0});
    hasher.Add(origin.tuple.protocol);
    hasher.Add(origin.tuple.host);
    hasher.Add(std::uint32_t{origin.tuple.port.hasValue});
    if (origin.tuple.port.hasValue) hasher.Add(std::uint32_t{origin.tuple.port.value});
    return hasher.Hash();
}

template<typename TOrigin>
struct OriginKey {
    using Storage = TOrigin;
    using Key = const TOrigin*;

    static unsigned Hash(Key key) {
        return HashOf(*key);
    }
    static bool Equal(Key left, Key right) {
        const auto& a = TupleOf(*left);
        const auto& b = TupleOf(*right);
        return SameText(a.protocol, b.protocol) && SameText(a.host, b.host)
            && a.port.hasValue == b.port.hasValue && (!a.port.hasValue || a.port.value == b.port.value);
    }
    static bool IsEmpty(const Storage& storage) {
        const auto& tuple = TupleOf(storage);
        return !tuple.protocol.impl && !tuple.host.impl && !tuple.port.hasValue;
    }
    static bool IsDeleted(const Storage& storage) {
        return TupleOf(storage).protocol.impl == DeletedString();
    }
    static Key KeyOf(const Storage& storage) {
        return &storage;
    }
    static void Store(Storage& storage, Key key) {
        storage = *key;
    }
};

struct NoValue {};

template<typename TKey, typename TValue = NoValue>
struct TableTraits {
    struct Entry {
        typename TKey::Storage key{};
        [[no_unique_address]] TValue value{};
    };
    using Key = typename TKey::Key;

    static unsigned Hash(Key key) {
        return TKey::Hash(key);
    }
    static bool IsEmpty(const Entry& entry) {
        return TKey::IsEmpty(entry.key);
    }
    static bool IsDeleted(const Entry& entry) {
        return TKey::IsDeleted(entry.key);
    }
    static bool Matches(const Entry& entry, Key key) {
        return TKey::Equal(TKey::KeyOf(entry.key), key);
    }
    static Key KeyOf(const Entry& entry) {
        return TKey::KeyOf(entry.key);
    }
    static void Store(Entry& entry, Key key) {
        TKey::Store(entry.key, key);
    }
    static void MarkDeleted(Entry& entry) {
        TKey::MarkDeleted(entry.key);
    }
};

struct QuadraticHashProbe {
    unsigned step{0};

    explicit QuadraticHashProbe(unsigned) {}
    unsigned Next() {
        return ++step;
    }
};

template<typename TKey, typename TValue, typename TProbe>
struct OwnedTable : WtfAbi::HashTable<TableTraits<TKey, TValue>, TProbe> {
    using Base = WtfAbi::HashTable<TableTraits<TKey, TValue>, TProbe>;

    OwnedTable() = default;
    OwnedTable(OwnedTable&& other) noexcept : Base{std::exchange(other.table, nullptr)} {}
    OwnedTable& operator=(OwnedTable other) noexcept {
        std::swap(this->table, other.table);
        return *this;
    }
    ~OwnedTable() {
        this->Destroy();
    }
};

using CompactStringSet = WtfAbi::RobinHoodTable<TableTraits<StringKey>>;

template<typename TProbe>
using StringSet = OwnedTable<StringKey, NoValue, TProbe>;

template<typename TSpace, typename TCredential, typename TOrigin, typename TOrigins, typename TProbe>
struct CredentialStorageBase {
    using Space = TSpace;
    using Credential = TCredential;
    using SecurityOrigin = TOrigin;
    using SecurityOrigins = OwnedTable<OriginKey<TOrigin>, NoValue, TProbe>;

    OwnedTable<CredentialKey<TSpace>, TCredential, TProbe> protectionSpaceToCredential;
    TOrigins originsWithCredentials;
    OwnedTable<StringKey, TSpace, TProbe> pathToDefaultProtectionSpace;
};

using LegacyCredentialStorage = CredentialStorageBase<LegacyProtectionSpace, Credential, LegacyOrigin, StringSet<WtfAbi::DoubleHashProbe>, WtfAbi::DoubleHashProbe>;
using CredentialStorageSdk400 = CredentialStorageBase<ProtectionSpaceSdk400, CredentialSdk400, LegacyOrigin, StringSet<WtfAbi::DoubleHashProbe>, WtfAbi::DoubleHashProbe>;
using CredentialStorage = CredentialStorageBase<ProtectionSpace, Credential, Origin, StringSet<WtfAbi::DoubleHashProbe>, WtfAbi::DoubleHashProbe>;
using CredentialStorage616 = CredentialStorageBase<ProtectionSpace, Credential, Origin616, CompactStringSet, QuadraticHashProbe>;

struct LegacyOptionalSeconds {
    bool hasValue;
    double value;
};

struct OptionalSeconds {
    double value;
    bool hasValue;
};

template<typename TDomainKey, typename TFrameKey, typename TProbe>
struct StorageAccessTables {
    using DomainKey = TDomainKey;
    using Domains = OwnedTable<TDomainKey, NoValue, TProbe>;
    using DomainsByFrame = OwnedTable<TFrameKey, WtfAbi::String, TProbe>;
    using DomainsByDomain = OwnedTable<TDomainKey, WtfAbi::String, TProbe>;
    using FramesByPage = OwnedTable<IdentifierKey, DomainsByFrame, TProbe>;
    using DomainsByPage = OwnedTable<IdentifierKey, DomainsByDomain, TProbe>;
    using DomainPairs = OwnedTable<TDomainKey, Domains, TProbe>;
    using PageDomains = OwnedTable<IdentifierKey, WtfAbi::String, TProbe>;
};

enum class ThirdPartyCookieBlockingMode : std::uint8_t {
    All,
    AllExceptBetweenAppBoundDomains,
    AllOnSitesWithoutUserInteraction,
    OnlyAccordingToPerDomainPolicy
};

using LegacyStorageAccessTables = StorageAccessTables<StringKey, IdentifierKey, WtfAbi::DoubleHashProbe>;

template<typename TCredentialStorage>
struct LegacyNetworkStorageSessionWith : LegacyStorageAccessTables {
    std::uint64_t sessionID;
    void* cookieDatabase;
    TCredentialStorage credentialStorage;
    bool isResourceLoadStatisticsEnabled;
    bool isResourceLoadStatisticsDebugLoggingEnabled;
    Domains domainsToBlockAndDeleteCookiesFor;
    Domains domainsToBlockButKeepCookiesFor;
    Domains domainsWithUserInteractionAsFirstParty;
    FramesByPage framesGrantedStorageAccess;
    DomainsByPage pagesGrantedStorageAccess;
    LegacyOptionalSeconds cacheMaxAgeCapForPrevalentResources;
    LegacyOptionalSeconds ageCapForClientSideCookies;
    LegacyOptionalSeconds ageCapForClientSideCookiesShort;
    PageDomains navigatedToWithLinkDecoration;
    bool navigationWithLinkDecorationTestMode;
    ThirdPartyCookieBlockingMode thirdPartyCookieBlockingMode;
    Domains appBoundDomains;
};

using LegacyNetworkStorageSession = LegacyNetworkStorageSessionWith<LegacyCredentialStorage>;
using NetworkStorageSessionSdk400 = LegacyNetworkStorageSessionWith<CredentialStorageSdk400>;

struct NetworkStorageSession : StorageAccessTables<CaseInsensitiveDomainKey, IdentifierKey, WtfAbi::DoubleHashProbe> {
    std::uint64_t weakPtrFactory;
    std::uint64_t sessionID;
    void* cookieDatabase;
    CredentialStorage credentialStorage;
    bool isResourceLoadStatisticsEnabled;
    bool isResourceLoadStatisticsDebugLoggingEnabled;
    Domains domainsToBlockAndDeleteCookiesFor;
    Domains domainsToBlockButKeepCookiesFor;
    Domains domainsWithUserInteractionAsFirstParty;
    FramesByPage framesGrantedStorageAccess;
    DomainsByPage pagesGrantedStorageAccess;
    DomainPairs pairsGrantedCrossPageStorageAccess;
    OptionalSeconds cacheMaxAgeCapForPrevalentResources;
    OptionalSeconds ageCapForClientSideCookies;
    OptionalSeconds ageCapForClientSideCookiesShort;
    PageDomains navigatedToWithLinkDecoration;
    bool navigationWithLinkDecorationTestMode;
    ThirdPartyCookieBlockingMode thirdPartyCookieBlockingMode;
    Domains appBoundDomains;
};

struct NetworkStorageSession616 : StorageAccessTables<CaseInsensitiveDomainKey, ProcessIdentifierKey, QuadraticHashProbe> {
    std::uint64_t weakPtrFactory;
    std::uint64_t sessionID;
    void* cookieDatabase;
    CredentialStorage616 credentialStorage;
    bool isResourceLoadStatisticsEnabled;
    bool isResourceLoadStatisticsDebugLoggingEnabled;
    Domains domainsToBlockAndDeleteCookiesFor;
    Domains domainsToBlockButKeepCookiesFor;
    Domains domainsWithUserInteractionAsFirstParty;
    FramesByPage framesGrantedStorageAccess;
    DomainsByPage pagesGrantedStorageAccess;
    DomainPairs pairsGrantedCrossPageStorageAccess;
    OptionalSeconds cacheMaxAgeCapForPrevalentResources;
    OptionalSeconds ageCapForClientSideCookies;
    OptionalSeconds ageCapForClientSideCookiesShort;
    PageDomains navigatedToWithLinkDecoration;
    bool navigationWithLinkDecorationTestMode;
    std::uint8_t thirdPartyCookieBlockingMode;
    Domains appBoundDomains;
    Domains managedDomains;
};

std::optional<double> ClientSideCookieCap(const void* session, const WtfAbi::URL& firstParty, std::optional<std::uint64_t> page);

static_assert(sizeof(LegacyOrigin) == 24);
static_assert(offsetof(LegacyOrigin, port) == 16);
static_assert(offsetof(LegacyOptionalPort, value) == 2);
static_assert(sizeof(Origin) == 24);
static_assert(offsetof(Origin, port) == 16);
static_assert(sizeof(Origin616) == 32);
static_assert(offsetof(Origin616, index) == 24);
static_assert(sizeof(LegacyCredentialStorage) == 24);
static_assert(sizeof(CredentialStorageSdk400) == 24);
static_assert(sizeof(CredentialStorage) == 24);
static_assert(sizeof(CredentialStorage616) == 40);
static_assert(sizeof(decltype(LegacyCredentialStorage::protectionSpaceToCredential)::Entry) == 96);
static_assert(sizeof(decltype(CredentialStorageSdk400::protectionSpaceToCredential)::Entry) == 184);
static_assert(sizeof(decltype(CredentialStorage::protectionSpaceToCredential)::Entry) == 104);
static_assert(sizeof(decltype(LegacyCredentialStorage::pathToDefaultProtectionSpace)::Entry) == 72);
static_assert(sizeof(decltype(CredentialStorageSdk400::pathToDefaultProtectionSpace)::Entry) == 96);
static_assert(sizeof(decltype(CredentialStorage::pathToDefaultProtectionSpace)::Entry) == 80);
static_assert(sizeof(LegacyNetworkStorageSession::Domains::Entry) == 8);
static_assert(sizeof(LegacyNetworkStorageSession::DomainsByFrame::Entry) == 16);
static_assert(sizeof(NetworkStorageSession616::DomainsByFrame::Entry) == 24);
static_assert(sizeof(LegacyNetworkStorageSession::FramesByPage::Entry) == 16);
static_assert(sizeof(LegacyOptionalSeconds) == 16);
static_assert(offsetof(LegacyOptionalSeconds, value) == 8);
static_assert(sizeof(OptionalSeconds) == 16);
static_assert(offsetof(OptionalSeconds, hasValue) == 8);
static_assert(sizeof(LegacyNetworkStorageSession) == 160);
static_assert(sizeof(NetworkStorageSessionSdk400) == 160);
static_assert(sizeof(NetworkStorageSession) == 176);
static_assert(sizeof(NetworkStorageSession616) == 200);

}  // namespace NKWebKit::NetworkAbi
